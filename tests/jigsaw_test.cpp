#include <algorithm>
#include <cstdlib>
// Hearthpuzzle - the puzzle without the game: cut, triangles, snapping, saving.
// g++ -std=c++20 -O2 -Wall -Wextra -Werror -o build/jigsaw_test tests/jigsaw_test.cpp src/sim/Jigsaw.cpp && ./build/jigsaw_test
#include "../src/sim/Jigsaw.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
	int g_failed = 0;

#define CHECK(c)                                                              \
	do {                                                                      \
		if (!(c)) {                                                           \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
			++g_failed;                                                       \
		}                                                                     \
	} while (0)

	float PolyArea(const std::vector<jig::V2>& p)
	{
		double a = 0;
		for (std::size_t i = 0; i < p.size(); ++i) {
			const auto& u = p[i];
			const auto& v = p[(i + 1) % p.size()];
			a += static_cast<double>(u.x) * v.y - static_cast<double>(v.x) * u.y;
		}
		return static_cast<float>(std::fabs(a) * 0.5);
	}

	float TriArea(const jig::Piece& p)
	{
		double a = 0;
		for (std::size_t k = 0; k + 2 < p.tris.size(); k += 3) {
			const auto& A = p.outline[p.tris[k]];
			const auto& B = p.outline[p.tris[k + 1]];
			const auto& C = p.outline[p.tris[k + 2]];
			a += std::fabs((B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x)) * 0.5;
		}
		return static_cast<float>(a);
	}

	void TestGrid()
	{
		int c = 0, r = 0;
		jig::GridFor(48, 4.0f / 3.0f, c, r);
		CHECK(c == 8 && r == 6);
		jig::GridFor(108, 4.0f / 3.0f, c, r);
		CHECK(c == 12 && r == 9);
		jig::GridFor(300, 4.0f / 3.0f, c, r);
		CHECK(c == 20 && r == 15);
		jig::GridFor(500, 4.0f / 3.0f, c, r);
		CHECK(c * r >= 480 && c * r <= 520);
		jig::GridFor(108, 3.0f / 4.0f, c, r);
		CHECK(c == 9 && r == 12);
	}

	void TestCut(int cols, int rows, float w, float h)
	{
		jig::Puzzle pz;
		const auto  t0 = std::chrono::steady_clock::now();
		pz.Cut(cols, rows, w, h, 12345u);
		const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		std::printf("cut %dx%d: %zu pieces in %.1f ms\n", cols, rows, pz.Pieces().size(), ms);
		CHECK(static_cast<int>(pz.Pieces().size()) == cols * rows);
		double total = 0;
		for (const auto& p : pz.Pieces()) {
			const float a = PolyArea(p.outline);
			const float t = TriArea(p);
			total += a;
			CHECK(p.tris.size() == (p.outline.size() - 2) * 3);
			if (std::fabs(a - t) > a * 0.002f + 0.01f) {
				std::printf("  piece %d,%d: outline %.2f vs triangles %.2f\n", p.col, p.row, a, t);
				CHECK(false);
			}
			// its middle is inside it
			CHECK(jig::Inside(p.outline, { pz.CellW() * 0.5f, pz.CellH() * 0.5f }));
		}
		// the pieces cover the board exactly
		CHECK(std::fabs(total - static_cast<double>(w) * h) < w * h * 0.001);
		// the same seed cuts the same pieces
		jig::Puzzle again;
		again.Cut(cols, rows, w, h, 12345u);
		CHECK(again.Pieces()[cols + 1].outline.size() == pz.Pieces()[cols + 1].outline.size());
		CHECK(again.Pieces()[cols + 1].outline[5].x == pz.Pieces()[cols + 1].outline[5].x);
	}

	void TestScatterAndSolve()
	{
		jig::Puzzle pz;
		int         c = 0, r = 0;
		jig::GridFor(300, 4.0f / 3.0f, c, r);
		pz.Cut(c, r, 1000.0f, 750.0f, 777u);
		pz.Scatter(99u);
		CHECK(pz.GroupCount() == c * r);
		CHECK(pz.Placed() == 0);
		CHECK(!pz.Complete());
		// nothing scattered over the board, everything on the table
		for (int i = 0; i < c * r; ++i) {
			const auto o = pz.PieceOrigin(i);
			const float mx = o.x + pz.CellW() * 0.5f, my = o.y + pz.CellH() * 0.5f;
			CHECK(mx >= pz.TableMin().x && mx <= pz.TableMax().x && my >= pz.TableMin().y && my <= pz.TableMax().y);
			const bool onBoard = mx > 0 && mx < 1000.0f && my > 0 && my < 750.0f;
			CHECK(!onBoard);
		}
		// picking: a piece's middle finds it (or one lying over it)
		{
			const auto o = pz.PieceOrigin(5);
			const int  hit = pz.PieceAt({ o.x + pz.CellW() * 0.5f, o.y + pz.CellH() * 0.5f });
			CHECK(hit >= 0);
		}
		// two neighbours brought within reach snap; out of reach they don't
		{
			const int a = 0, b = 1;
			const int ga = pz.Pieces()[a].group, gb = pz.Pieces()[b].group;
			const auto pa = pz.Groups()[ga].pos;
			const auto pb = pz.Groups()[gb].pos;
			pz.MoveGroup(gb, { pa.x - pb.x + pz.SnapReach() * 2.0f, pa.y - pb.y });
			CHECK(pz.Drop(gb) == 0);
			pz.MoveGroup(gb, { -pz.SnapReach() * 1.6f, 0.0f });
			CHECK(pz.Drop(gb) >= 1);
			CHECK(pz.Pieces()[a].group == pz.Pieces()[b].group);
			CHECK(pz.Placed() == 2);
		}
		// save, load, same places
		const auto bytes = pz.SaveState();
		jig::Puzzle back;
		back.Cut(c, r, 1000.0f, 750.0f, 777u);
		CHECK(back.LoadState(bytes));
		CHECK(back.GroupCount() == pz.GroupCount());
		for (int i = 0; i < c * r; i += 17) {
			CHECK(back.PieceOrigin(i).x == pz.PieceOrigin(i).x && back.PieceOrigin(i).y == pz.PieceOrigin(i).y);
		}
		// a different cut won't take it
		jig::Puzzle other;
		other.Cut(c + 1, r, 1000.0f, 750.0f, 777u);
		CHECK(!other.LoadState(bytes));
		CHECK(!back.LoadState({ 1, 2, 3 }));
		// the edges gathered: still all there
		pz.GatherEdges();
		CHECK(pz.GroupCount() == c * r - 1);
		{
			// and not in the order they were cut: laid out in that order, the border's all but done for you. Of the
			// edge pieces next to each other in the rows, few should be neighbours in the picture
			std::vector<std::pair<float, int>> laid;  // (place in the rows, piece)
			for (const auto& g : pz.Groups()) {
				if (g.alive && g.pieces.size() == 1 && pz.Pieces()[g.pieces[0]].edge) {
					const auto o = pz.PieceOrigin(g.pieces[0]);
					laid.push_back({ o.y * 100000.0f + o.x, g.pieces[0] });
				}
			}
			std::sort(laid.begin(), laid.end());
			int next = 0;
			for (std::size_t k = 1; k < laid.size(); ++k) {
				const int a = laid[k - 1].second, b = laid[k].second;
				const int ax = a % c, ay = a / c, bx = b % c, by = b / c;
				next += std::abs(ax - bx) + std::abs(ay - by) == 1 ? 1 : 0;
			}
			CHECK(next * 3 < static_cast<int>(laid.size()));
		}
		{
			// and nothing loose left lying on top of an edge piece: what was in the way moved aside
			int over = 0;
			const auto& gs = pz.Groups();
			for (std::size_t a = 0; a < gs.size(); ++a) {
				if (!gs[a].alive || gs[a].pieces.size() != 1 || !pz.Pieces()[gs[a].pieces[0]].edge) {
					continue;
				}
				const auto oa = pz.PieceOrigin(gs[a].pieces[0]);
				for (std::size_t b = 0; b < gs.size(); ++b) {
					if (b == a || !gs[b].alive || gs[b].pieces.size() != 1) {
						continue;
					}
					const auto ob = pz.PieceOrigin(gs[b].pieces[0]);
					over += std::fabs(oa.x - ob.x) < pz.CellW() * 0.9f && std::fabs(oa.y - ob.y) < pz.CellH() * 0.9f ? 1 : 0;
				}
			}
			CHECK(over == 0);
		}
		// solve it: each group moved onto the board, near enough, and dropped
		for (int guard = 0; guard < 4 && !pz.Complete(); ++guard) {
			for (int g : pz.DrawOrder()) {
				if (!pz.Groups()[g].alive) {
					continue;
				}
				const auto p = pz.Groups()[g].pos;
				pz.Raise(g);
				pz.MoveGroup(g, { -p.x + pz.SnapReach() * 0.5f, -p.y - pz.SnapReach() * 0.3f });
				pz.Drop(g);
			}
		}
		CHECK(pz.Complete());
		CHECK(pz.Placed() == c * r);
		CHECK(pz.Groups()[pz.DrawOrder()[0]].pos.x == 0.0f);
	}

	// A piece put in its place on the board stays there: it can't be picked up (it's still joined onto), and gathering
	// the edges leaves it be
	void TestHomeStays()
	{
		jig::Puzzle pz;
		pz.Cut(8, 6, 1000.0f, 750.0f, 7);
		pz.Scatter(7);
		const auto& ps = pz.Pieces();
		const int   g0 = ps[0].group;
		const auto  p0 = pz.Groups()[g0].pos;
		pz.MoveGroup(g0, { -p0.x + pz.SnapReach() * 0.3f, -p0.y });
		pz.Drop(g0);
		const int h = ps[0].group;
		CHECK(pz.IsHome(h));
		const jig::V2 mid{ ps[0].home.x + pz.CellW() * 0.5f, ps[0].home.y + pz.CellH() * 0.5f };
		CHECK(pz.PieceAt(mid) == 0);
		CHECK(pz.LoosePieceAt(mid) == -1);
		// its neighbour, dropped close by: joins it, and the two stay where they are
		const int g1 = ps[1].group;
		const auto p1 = pz.Groups()[g1].pos;
		pz.MoveGroup(g1, { -p1.x - pz.SnapReach() * 0.4f, -p1.y + pz.SnapReach() * 0.2f });
		pz.Drop(g1);
		CHECK(ps[0].group == ps[1].group);
		CHECK(pz.IsHome(ps[0].group));
		pz.GatherEdges();
		CHECK(pz.IsHome(ps[0].group));
	}
}

int main()
{
	TestGrid();
	TestCut(8, 6, 1000.0f, 750.0f);
	TestCut(12, 9, 1000.0f, 750.0f);
	TestCut(9, 12, 750.0f, 1000.0f);
	TestCut(20, 15, 1000.0f, 750.0f);
	TestCut(26, 19, 1000.0f, 750.0f);
	TestScatterAndSolve();
	TestHomeStays();
	if (g_failed) {
		std::printf("%d check(s) failed\n", g_failed);
		return 1;
	}
	std::printf("all jigsaw tests passed\n");
	return 0;
}
