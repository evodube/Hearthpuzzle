// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Jigsaw.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace jig
{
	namespace
	{
		V2    Add(V2 a, V2 b) { return { a.x + b.x, a.y + b.y }; }
		V2    Sub(V2 a, V2 b) { return { a.x - b.x, a.y - b.y }; }
		float Cross(V2 a, V2 b, V2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
		float Dist(V2 a, V2 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }

		V2 Bezier(V2 p0, V2 p1, V2 p2, V2 p3, float t)
		{
			const float u = 1.0f - t;
			const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
			return { a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y };
		}

		// The classic tab along an edge from (0, 0) to (1, 0), bulging toward +v (three cubic curves; after
		// Draradech's jigsaw generator). Returned in (u, v): u along the edge, v across it in cell sizes.
		std::vector<V2> TabProfile(Rng& a_rng)
		{
			const float t = a_rng.Uniform(0.085f, 0.105f);  // the tab's size
			const float j = 0.045f;                          // how far its curves wander
			const float a = a_rng.Uniform(-j, j), b = a_rng.Uniform(-j, j), c = a_rng.Uniform(-j, j), d = a_rng.Uniform(-j, j),
						e = a_rng.Uniform(-j, j);
			const V2 p0{ 0.0f, 0.0f }, p1{ 0.2f, a }, p2{ 0.5f + b + d, -t + c }, p3{ 0.5f - t + b, t + c }, p4{ 0.5f - 2 * t + b - d, 3 * t + c },
				p5{ 0.5f + 2 * t + b - d, 3 * t + c }, p6{ 0.5f + t + b, t + c }, p7{ 0.5f + b + d, -t + c }, p8{ 0.8f, e }, p9{ 1.0f, 0.0f };
			constexpr int   kSteps = 7;
			std::vector<V2> out;
			out.reserve(kSteps * 3 + 1);
			out.push_back(p0);
			const V2 curves[3][4] = { { p0, p1, p2, p3 }, { p3, p4, p5, p6 }, { p6, p7, p8, p9 } };
			for (const auto& cv : curves) {
				for (int k = 1; k <= kSteps; ++k) {
					out.push_back(Bezier(cv[0], cv[1], cv[2], cv[3], static_cast<float>(k) / kSteps));
				}
			}
			return out;
		}

		bool PointInTri(V2 p, V2 a, V2 b, V2 c, float a_sign)
		{
			// inside or on the edges, for a triangle wound the polygon's way
			const float e = -1e-6f;
			return Cross(a, b, p) * a_sign >= e && Cross(b, c, p) * a_sign >= e && Cross(c, a, p) * a_sign >= e;
		}
	}

	void GridFor(int a_target, float a_aspect, int& a_cols, int& a_rows)
	{
		a_target = (std::max)(4, a_target);
		a_aspect = a_aspect > 0.05f ? a_aspect : 1.0f;
		a_cols = (std::max)(2, static_cast<int>(std::lround(std::sqrt(a_target * a_aspect))));
		a_rows = (std::max)(2, static_cast<int>(std::lround(static_cast<float>(a_target) / a_cols)));
	}

	std::vector<std::uint16_t> Triangulate(const std::vector<V2>& a_poly)
	{
		std::vector<std::uint16_t> out;
		const int                  n = static_cast<int>(a_poly.size());
		if (n < 3 || n > 65535) {
			return out;
		}
		float area = 0.0f;
		for (int i = 0; i < n; ++i) {
			const V2& p = a_poly[i];
			const V2& q = a_poly[(i + 1) % n];
			area += p.x * q.y - q.x * p.y;
		}
		const float sign = area >= 0.0f ? 1.0f : -1.0f;
		std::vector<int> v(n);
		std::iota(v.begin(), v.end(), 0);
		out.reserve(static_cast<std::size_t>(n - 2) * 3);
		int i = 0;
		int stall = 0;
		while (v.size() > 3) {
			const int m = static_cast<int>(v.size());
			const int ip = v[(i + m - 1) % m], ic = v[i % m], in = v[(i + 1) % m];
			const V2  a = a_poly[ip], b = a_poly[ic], c = a_poly[in];
			bool      ear = Cross(a, b, c) * sign > 1e-7f;
			if (ear) {
				for (int k = 0; k < m && ear; ++k) {
					const int q = v[k];
					if (q == ip || q == ic || q == in) {
						continue;
					}
					const V2 p = a_poly[q];
					if ((p.x == a.x && p.y == a.y) || (p.x == b.x && p.y == b.y) || (p.x == c.x && p.y == c.y)) {
						continue;
					}
					if (PointInTri(p, a, b, c, sign)) {
						ear = false;
					}
				}
			}
			if (ear) {
				out.push_back(static_cast<std::uint16_t>(ip));
				out.push_back(static_cast<std::uint16_t>(ic));
				out.push_back(static_cast<std::uint16_t>(in));
				v.erase(v.begin() + (i % m));
				stall = 0;
				if (i >= static_cast<int>(v.size())) {
					i = 0;
				}
			} else {
				i = (i + 1) % m;
				if (++stall > m) {
					// nothing clips cleanly (a sliver, rounding): the rest as a fan
					for (int k = 1; k + 1 < m; ++k) {
						out.push_back(static_cast<std::uint16_t>(v[0]));
						out.push_back(static_cast<std::uint16_t>(v[k]));
						out.push_back(static_cast<std::uint16_t>(v[k + 1]));
					}
					return out;
				}
			}
		}
		out.push_back(static_cast<std::uint16_t>(v[0]));
		out.push_back(static_cast<std::uint16_t>(v[1]));
		out.push_back(static_cast<std::uint16_t>(v[2]));
		return out;
	}

	bool Inside(const std::vector<V2>& a_poly, V2 a_p)
	{
		bool         in = false;
		const size_t n = a_poly.size();
		for (size_t i = 0, j = n - 1; i < n; j = i++) {
			const V2& a = a_poly[i];
			const V2& b = a_poly[j];
			if ((a.y > a_p.y) != (b.y > a_p.y) && a_p.x < (b.x - a.x) * (a_p.y - a.y) / (b.y - a.y) + a.x) {
				in = !in;
			}
		}
		return in;
	}

	// ------------------------------------------------------------------ the cut
	void Puzzle::BuildEdges(std::uint32_t a_seed)
	{
		Rng         rng(a_seed);
		const float across = (std::min)(cellW_, cellH_);
		hEdges_.assign(static_cast<std::size_t>(rows_ + 1) * cols_, {});
		vEdges_.assign(static_cast<std::size_t>(rows_) * (cols_ + 1), {});
		// horizontal: along x, the tab toward +y or -y
		for (int r = 0; r <= rows_; ++r) {
			for (int c = 0; c < cols_; ++c) {
				auto&    e = hEdges_[static_cast<std::size_t>(r) * cols_ + c];
				const V2 s{ c * cellW_, r * cellH_ };
				if (r == 0 || r == rows_) {
					e = { s, { s.x + cellW_, s.y } };
					continue;
				}
				const float flip = (rng.Next() & 1) ? 1.0f : -1.0f;
				for (const V2 uv : TabProfile(rng)) {
					e.push_back({ s.x + uv.x * cellW_, s.y + uv.y * across * flip });
				}
			}
		}
		// vertical: along y, the tab toward +x or -x
		for (int r = 0; r < rows_; ++r) {
			for (int c = 0; c <= cols_; ++c) {
				auto&    e = vEdges_[static_cast<std::size_t>(r) * (cols_ + 1) + c];
				const V2 s{ c * cellW_, r * cellH_ };
				if (c == 0 || c == cols_) {
					e = { s, { s.x, s.y + cellH_ } };
					continue;
				}
				const float flip = (rng.Next() & 1) ? 1.0f : -1.0f;
				for (const V2 uv : TabProfile(rng)) {
					e.push_back({ s.x + uv.y * across * flip, s.y + uv.x * cellH_ });
				}
			}
		}
	}

	void Puzzle::BuildPiece(int a_c, int a_r)
	{
		Piece p;
		p.col = a_c;
		p.row = a_r;
		p.home = { a_c * cellW_, a_r * cellH_ };
		p.edge = a_c == 0 || a_r == 0 || a_c == cols_ - 1 || a_r == rows_ - 1;
		const auto& top = hEdges_[static_cast<std::size_t>(a_r) * cols_ + a_c];
		const auto& bottom = hEdges_[static_cast<std::size_t>(a_r + 1) * cols_ + a_c];
		const auto& left = vEdges_[static_cast<std::size_t>(a_r) * (cols_ + 1) + a_c];
		const auto& right = vEdges_[static_cast<std::size_t>(a_r) * (cols_ + 1) + a_c + 1];
		std::vector<V2> o;
		o.reserve(top.size() + bottom.size() + left.size() + right.size());
		// round the piece: along the top, down the right, back along the bottom, up the left (each edge's last
		// point is the next one's first)
		for (std::size_t k = 0; k + 1 < top.size(); ++k) o.push_back(top[k]);
		for (std::size_t k = 0; k + 1 < right.size(); ++k) o.push_back(right[k]);
		for (std::size_t k = bottom.size() - 1; k > 0; --k) o.push_back(bottom[k]);
		for (std::size_t k = left.size() - 1; k > 0; --k) o.push_back(left[k]);
		p.bmin = { 1e30f, 1e30f };
		p.bmax = { -1e30f, -1e30f };
		for (auto& v : o) {
			v = Sub(v, p.home);
			p.bmin.x = (std::min)(p.bmin.x, v.x);
			p.bmin.y = (std::min)(p.bmin.y, v.y);
			p.bmax.x = (std::max)(p.bmax.x, v.x);
			p.bmax.y = (std::max)(p.bmax.y, v.y);
		}
		p.outline = std::move(o);
		p.tris = Triangulate(p.outline);
		pieces_.push_back(std::move(p));
	}

	void Puzzle::Cut(int a_cols, int a_rows, float a_boardW, float a_boardH, std::uint32_t a_seed)
	{
		cols_ = (std::max)(2, a_cols);
		rows_ = (std::max)(2, a_rows);
		boardW_ = a_boardW;
		boardH_ = a_boardH;
		cellW_ = boardW_ / cols_;
		cellH_ = boardH_ / rows_;
		seed_ = a_seed;
		pieces_.clear();
		groups_.clear();
		topZ_ = 0;
		BuildEdges(a_seed);
		pieces_.reserve(static_cast<std::size_t>(cols_) * rows_);
		for (int r = 0; r < rows_; ++r) {
			for (int c = 0; c < cols_; ++c) {
				BuildPiece(c, r);
			}
		}
		hEdges_.clear();
		vEdges_.clear();
		// every piece on its own, at home, until scattered or loaded
		groups_.resize(pieces_.size());
		for (std::size_t i = 0; i < pieces_.size(); ++i) {
			pieces_[i].group = static_cast<int>(i);
			groups_[i].pieces = { static_cast<int>(i) };
			groups_[i].z = static_cast<int>(i);
		}
		topZ_ = static_cast<int>(pieces_.size());
		FitTable();
	}

	void Puzzle::FitTable()
	{
		// room round the board for every piece with space between them
		const float big = (std::max)(cellW_, cellH_);
		const float spacing = big * 1.3f;
		const float need = static_cast<float>(pieces_.size()) * 1.15f * spacing * spacing;
		float       grow = 0.6f;
		for (int k = 0; k < 40; ++k) {
			const float w = boardW_ + 2 * grow * boardW_, h = boardH_ + 2 * grow * boardH_;
			if (w * h - (boardW_ + spacing) * (boardH_ + spacing) >= need) {
				break;
			}
			grow += 0.08f;
		}
		tmin_ = { -grow * boardW_, -grow * boardH_ };
		tmax_ = { boardW_ + grow * boardW_, boardH_ + grow * boardH_ };
	}

	float Puzzle::SnapReach() const { return 0.28f * (std::min)(cellW_, cellH_); }

	void Puzzle::Scatter(std::uint32_t a_seed)
	{
		Rng         rng(a_seed ^ 0xA5A5F00Du);
		const float big = (std::max)(cellW_, cellH_);
		float       spacing = big * 1.3f;
		std::vector<V2> slots;
		for (int attempt = 0; attempt < 8; ++attempt) {
			slots.clear();
			const float margin = 0.35f * big;
			for (float y = tmin_.y + spacing * 0.5f; y < tmax_.y - spacing * 0.25f; y += spacing) {
				for (float x = tmin_.x + spacing * 0.5f; x < tmax_.x - spacing * 0.25f; x += spacing) {
					const bool overBoard = x > -margin - spacing * 0.5f && x < boardW_ + margin + spacing * 0.5f && y > -margin - spacing * 0.5f &&
					                       y < boardH_ + margin + spacing * 0.5f;
					if (!overBoard) {
						slots.push_back({ x, y });
					}
				}
			}
			if (slots.size() >= pieces_.size()) {
				break;
			}
			spacing *= 0.9f;  // (a tighter spread)
		}
		// a random order, so neighbours aren't laid out together
		for (std::size_t i = slots.size(); i > 1; --i) {
			std::swap(slots[i - 1], slots[static_cast<std::size_t>(rng.Below(static_cast<int>(i)))]);
		}
		std::vector<int> order(pieces_.size());
		std::iota(order.begin(), order.end(), 0);
		for (std::size_t i = order.size(); i > 1; --i) {
			std::swap(order[i - 1], order[static_cast<std::size_t>(rng.Below(static_cast<int>(i)))]);
		}
		groups_.assign(pieces_.size(), Group{});
		for (std::size_t k = 0; k < order.size(); ++k) {
			const int i = order[k];
			auto&     p = pieces_[i];
			V2        at = k < slots.size() ? slots[k] : V2{ rng.Uniform(tmin_.x, tmax_.x), rng.Uniform(tmin_.y, tmax_.y) };
			at.x += rng.Uniform(-0.12f, 0.12f) * spacing;
			at.y += rng.Uniform(-0.12f, 0.12f) * spacing;
			// the piece's middle at the slot
			const V2 origin{ at.x - cellW_ * 0.5f, at.y - cellH_ * 0.5f };
			p.group = i;
			groups_[i].pieces = { i };
			groups_[i].pos = Sub(origin, p.home);
			groups_[i].z = static_cast<int>(k);
			groups_[i].alive = true;
		}
		topZ_ = static_cast<int>(order.size());
	}

	// ------------------------------------------------------------------ on the table
	std::vector<int> Puzzle::DrawOrder() const
	{
		std::vector<int> out;
		out.reserve(groups_.size());
		for (std::size_t g = 0; g < groups_.size(); ++g) {
			if (groups_[g].alive) {
				out.push_back(static_cast<int>(g));
			}
		}
		std::sort(out.begin(), out.end(), [this](int a, int b) { return groups_[a].z < groups_[b].z; });
		return out;
	}

	V2 Puzzle::PieceOrigin(int a_piece) const
	{
		const auto& p = pieces_[a_piece];
		return Add(groups_[p.group].pos, p.home);
	}

	int Puzzle::PieceAt(V2 a_p) const
	{
		const auto order = DrawOrder();
		for (auto it = order.rbegin(); it != order.rend(); ++it) {
			const auto& g = groups_[*it];
			for (const int i : g.pieces) {
				const auto& p = pieces_[i];
				const V2    l = Sub(a_p, Add(g.pos, p.home));
				if (l.x < p.bmin.x || l.y < p.bmin.y || l.x > p.bmax.x || l.y > p.bmax.y) {
					continue;
				}
				if (Inside(p.outline, l)) {
					return i;
				}
			}
		}
		return -1;
	}

	bool Puzzle::IsHome(int a_group) const
	{
		if (a_group < 0 || a_group >= static_cast<int>(groups_.size()) || !groups_[a_group].alive) {
			return false;
		}
		const auto& p = groups_[a_group].pos;
		return p.x == 0.0f && p.y == 0.0f;  // (Drop puts it exactly there)
	}

	int Puzzle::LoosePieceAt(V2 a_p) const
	{
		const auto order = DrawOrder();
		for (auto it = order.rbegin(); it != order.rend(); ++it) {
			if (IsHome(*it)) {
				continue;  // (in place: it stays; what's under the pointer may be a loose one lying on it)
			}
			const auto& g = groups_[*it];
			for (const int i : g.pieces) {
				const auto& p = pieces_[i];
				const V2    l = Sub(a_p, Add(g.pos, p.home));
				if (l.x < p.bmin.x || l.y < p.bmin.y || l.x > p.bmax.x || l.y > p.bmax.y) {
					continue;
				}
				if (Inside(p.outline, l)) {
					return i;
				}
			}
		}
		return -1;
	}

	void Puzzle::Raise(int a_group)
	{
		if (a_group >= 0 && a_group < static_cast<int>(groups_.size())) {
			groups_[a_group].z = ++topZ_;
		}
	}

	void Puzzle::MoveGroup(int a_group, V2 a_delta)
	{
		if (a_group < 0 || a_group >= static_cast<int>(groups_.size())) {
			return;
		}
		auto& g = groups_[a_group];
		g.pos = Add(g.pos, a_delta);
		// kept on the table: the group's middle can't leave it
		V2 lo{ 1e30f, 1e30f }, hi{ -1e30f, -1e30f };
		for (const int i : g.pieces) {
			const V2 o = PieceOrigin(i);
			lo.x = (std::min)(lo.x, o.x);
			lo.y = (std::min)(lo.y, o.y);
			hi.x = (std::max)(hi.x, o.x + cellW_);
			hi.y = (std::max)(hi.y, o.y + cellH_);
		}
		const V2 mid{ (lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f };
		const V2 fix{ std::clamp(mid.x, tmin_.x, tmax_.x) - mid.x, std::clamp(mid.y, tmin_.y, tmax_.y) - mid.y };
		g.pos = Add(g.pos, fix);
	}

	void Puzzle::Merge(int a_into, int a_from)
	{
		auto& into = groups_[a_into];
		auto& from = groups_[a_from];
		for (const int i : from.pieces) {
			pieces_[i].group = a_into;
			into.pieces.push_back(i);
		}
		from.pieces.clear();
		from.alive = false;
	}

	int Puzzle::Drop(int a_group)
	{
		if (a_group < 0 || a_group >= static_cast<int>(groups_.size()) || !groups_[a_group].alive) {
			return 0;
		}
		const float reach = SnapReach();
		int         joins = 0;
		int         g = a_group;
		for (bool again = true; again;) {
			again = false;
			for (const int i : groups_[g].pieces) {
				const auto& p = pieces_[i];
				const int   nb[4][2] = { { p.col - 1, p.row }, { p.col + 1, p.row }, { p.col, p.row - 1 }, { p.col, p.row + 1 } };
				for (const auto& n : nb) {
					if (n[0] < 0 || n[1] < 0 || n[0] >= cols_ || n[1] >= rows_) {
						continue;
					}
					const int other = pieces_[static_cast<std::size_t>(n[1]) * cols_ + n[0]].group;
					if (other == g || Dist(groups_[other].pos, groups_[g].pos) > reach) {
						continue;
					}
					// fits: the dropped group goes onto the one it fits (which stays where it is)
					groups_[g].pos = groups_[other].pos;
					const bool bigger = groups_[g].pieces.size() > groups_[other].pieces.size();
					const int  keep = bigger ? g : other, gone = bigger ? other : g;
					groups_[keep].pos = groups_[other].pos;
					Merge(keep, gone);
					groups_[keep].z = ++topZ_;
					g = keep;
					++joins;
					again = true;
					break;
				}
				if (again) {
					break;
				}
			}
		}
		// on the board, where it belongs
		auto& grp = groups_[g];
		if ((grp.pos.x != 0.0f || grp.pos.y != 0.0f) && Dist(grp.pos, V2{}) <= reach) {
			grp.pos = {};
			++joins;
		}
		return joins;
	}

	// The loose edge pieces in rows under the board (then over it), shuffled. A loose piece already where one's going
	// swaps into the place that edge piece came from (or, if that's in the rows too, the nearest free gap), so nothing
	// ends up on top of anything. Joined groups stay where they are.
	void Puzzle::GatherEdges()
	{
		const float big = (std::max)(cellW_, cellH_);
		const float spacing = big * 1.25f;
		auto        centre = [&](int a_g) {
            const auto& p = pieces_[groups_[a_g].pieces[0]];
            return Add(Add(groups_[a_g].pos, p.home), V2{ cellW_ * 0.5f, cellH_ * 0.5f });
		};
		auto near = [&](V2 a, V2 b) { return std::fabs(a.x - b.x) < cellW_ * 1.12f && std::fabs(a.y - b.y) < cellH_ * 1.12f; };
		auto put = [&](int a_g, V2 a_centre) {
			const auto& p = pieces_[groups_[a_g].pieces[0]];
			groups_[a_g].pos = Sub(V2{ a_centre.x - cellW_ * 0.5f, a_centre.y - cellH_ * 0.5f }, p.home);
			groups_[a_g].z = ++topZ_;
		};
		std::vector<int> edges;
		for (std::size_t g = 0; g < groups_.size(); ++g) {
			if (groups_[g].alive && groups_[g].pieces.size() == 1 && pieces_[groups_[g].pieces[0]].edge && !IsHome(static_cast<int>(g))) {
				edges.push_back(static_cast<int>(g));
			}
		}
		// shuffled (as cut they'd come out in order, the border all but laid out for you): a fresh order each time
		Rng rng(static_cast<std::uint64_t>(seed_) * 31u + static_cast<std::uint64_t>(topZ_) + 0xED6Eu);
		for (int i = static_cast<int>(edges.size()) - 1; i > 0; --i) {
			std::swap(edges[i], edges[rng.Below(i + 1)]);
		}
		// the spots, in rows under the board, then over it
		std::vector<V2> spots;
		{
			float x = tmin_.x + spacing * 0.5f;
			float y = boardH_ + 0.4f * big + spacing * 0.5f;
			bool  above = false;
			for (std::size_t k = 0; k < edges.size(); ++k) {
				if (x > tmax_.x - spacing * 0.5f) {
					x = tmin_.x + spacing * 0.5f;
					y += above ? -spacing : spacing;
					if (!above && y > tmax_.y - spacing * 0.5f) {
						above = true;
						y = -0.4f * big - spacing * 0.5f;
					}
				}
				spots.push_back({ x, y });
				x += spacing;
			}
		}
		auto onSpot = [&](V2 a_c) { return std::any_of(spots.begin(), spots.end(), [&](V2 t) { return near(a_c, t); }); };
		// what's in the way (loose pieces that aren't edges), and the places the edge pieces leave that aren't in the rows
		std::vector<int> inWay;
		std::vector<V2>  holes;
		for (std::size_t g = 0; g < groups_.size(); ++g) {
			const bool edge = std::find(edges.begin(), edges.end(), static_cast<int>(g)) != edges.end();
			if (groups_[g].alive && groups_[g].pieces.size() == 1 && !edge && !IsHome(static_cast<int>(g)) && onSpot(centre(static_cast<int>(g)))) {
				inWay.push_back(static_cast<int>(g));
			}
		}
		for (const int g : edges) {
			if (const V2 c = centre(g); !onSpot(c)) {
				holes.push_back(c);
			}
		}
		for (std::size_t k = 0; k < edges.size(); ++k) {
			put(edges[k], spots[k]);
		}
		std::vector<char> moved(groups_.size(), 0);
		for (const int g : inWay) {
			V2 to{};
			if (!holes.empty()) {
				to = holes.front();
				holes.erase(holes.begin());
			} else {
				// the nearest gap on the table clear of the board and of everything else
				std::vector<V2> busy(spots);
				for (std::size_t h = 0; h < groups_.size(); ++h) {
					const bool waiting = !moved[h] && std::find(inWay.begin(), inWay.end(), static_cast<int>(h)) != inWay.end();
					if (groups_[h].alive && !waiting) {
						for (const int i : groups_[h].pieces) {
							busy.push_back(Add(Add(groups_[h].pos, pieces_[i].home), V2{ cellW_ * 0.5f, cellH_ * 0.5f }));
						}
					}
				}
				const V2    here = centre(g);
				const float step = big * 1.3f, margin = 0.35f * big;
				float       best = 1e30f;
				to = here;
				for (float y = tmin_.y + step * 0.5f; y < tmax_.y - step * 0.25f; y += step) {
					for (float x = tmin_.x + step * 0.5f; x < tmax_.x - step * 0.25f; x += step) {
						const bool overBoard = x > -margin - step * 0.5f && x < boardW_ + margin + step * 0.5f && y > -margin - step * 0.5f && y < boardH_ + margin + step * 0.5f;
						const V2   q{ x, y };
						if (overBoard || std::any_of(busy.begin(), busy.end(), [&](V2 b) { return near(q, b); })) {
							continue;
						}
						const float d = (x - here.x) * (x - here.x) + (y - here.y) * (y - here.y);
						if (d < best) {
							best = d;
							to = q;
						}
					}
				}
			}
			put(g, to);
			moved[g] = 1;
		}
	}

	int Puzzle::GroupCount() const
	{
		int n = 0;
		for (const auto& g : groups_) {
			n += g.alive ? 1 : 0;
		}
		return n;
	}

	int Puzzle::Placed() const
	{
		int n = 0;
		for (const auto& g : groups_) {
			if (g.alive && g.pieces.size() > 1) {
				n += static_cast<int>(g.pieces.size());
			}
		}
		return n;
	}

	// ------------------------------------------------------------------ saving
	namespace
	{
		template <class T>
		void Put(std::vector<std::uint8_t>& a_out, T a_v)
		{
			const auto* b = reinterpret_cast<const std::uint8_t*>(&a_v);
			a_out.insert(a_out.end(), b, b + sizeof(T));
		}

		template <class T>
		bool Get(const std::vector<std::uint8_t>& a_in, std::size_t& a_at, T& a_v)
		{
			if (a_at + sizeof(T) > a_in.size()) {
				return false;
			}
			std::memcpy(&a_v, a_in.data() + a_at, sizeof(T));
			a_at += sizeof(T);
			return true;
		}

		constexpr std::uint32_t kMagic = 0x315A5048;  // "HPZ1"
	}

	std::vector<std::uint8_t> Puzzle::SaveState() const
	{
		std::vector<std::uint8_t> out;
		// live groups, numbered afresh
		std::vector<int> number(groups_.size(), -1);
		std::vector<int> live;
		for (std::size_t g = 0; g < groups_.size(); ++g) {
			if (groups_[g].alive) {
				number[g] = static_cast<int>(live.size());
				live.push_back(static_cast<int>(g));
			}
		}
		Put(out, kMagic);
		Put(out, static_cast<std::uint16_t>(cols_));
		Put(out, static_cast<std::uint16_t>(rows_));
		Put(out, static_cast<std::uint32_t>(live.size()));
		for (const int g : live) {
			Put(out, groups_[g].pos.x);
			Put(out, groups_[g].pos.y);
			Put(out, static_cast<std::int32_t>(groups_[g].z));
		}
		for (const auto& p : pieces_) {
			Put(out, static_cast<std::uint16_t>(number[p.group]));
		}
		return out;
	}

	bool Puzzle::LoadState(const std::vector<std::uint8_t>& a_bytes)
	{
		std::size_t   at = 0;
		std::uint32_t magic = 0, count = 0;
		std::uint16_t c = 0, r = 0;
		if (!Get(a_bytes, at, magic) || magic != kMagic || !Get(a_bytes, at, c) || !Get(a_bytes, at, r) || c != cols_ || r != rows_ ||
			!Get(a_bytes, at, count) || count == 0 || count > pieces_.size()) {
			return false;
		}
		std::vector<Group> groups(count);
		int                topZ = 0;
		for (auto& g : groups) {
			std::int32_t z = 0;
			if (!Get(a_bytes, at, g.pos.x) || !Get(a_bytes, at, g.pos.y) || !Get(a_bytes, at, z) || !std::isfinite(g.pos.x) || !std::isfinite(g.pos.y)) {
				return false;
			}
			g.z = z;
			topZ = (std::max)(topZ, z);
		}
		std::vector<int> owner(pieces_.size());
		for (std::size_t i = 0; i < pieces_.size(); ++i) {
			std::uint16_t g = 0;
			if (!Get(a_bytes, at, g) || g >= count) {
				return false;
			}
			owner[i] = g;
			groups[g].pieces.push_back(static_cast<int>(i));
		}
		for (const auto& g : groups) {
			if (g.pieces.empty()) {
				return false;
			}
		}
		groups_ = std::move(groups);
		for (std::size_t i = 0; i < pieces_.size(); ++i) {
			pieces_[i].group = owner[i];
		}
		topZ_ = topZ;
		return true;
	}
}
