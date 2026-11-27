// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The puzzle itself, without the game: the cut (classic tabs and blanks, the same every time for a seed), the pieces
// on the table, the groups of pieces snapped together, and saving where everything is. Plain C++ (tested without the
// game, tests/jigsaw_test.cpp).
//
// Board units: the finished picture is boardW x boardH (1000 x 750 lying, 750 x 1000 standing), y down. A piece's
// outline is kept relative to its home cell's top-left corner; a group of pieces has one offset, and every piece in it
// sits at group.pos + its home corner. So two groups fit together exactly when their offsets are equal, and the
// finished picture is one group at offset (0, 0).

#include <cstdint>
#include <string>
#include <vector>

namespace jig
{
	struct V2
	{
		float x = 0.0f, y = 0.0f;
	};

	struct Piece
	{
		int                        col = 0, row = 0;
		V2                         home;       // its cell's top-left on the board
		std::vector<V2>            outline;    // closed, relative to home
		std::vector<std::uint16_t> tris;       // into outline
		V2                         bmin, bmax; // the outline's bounds (relative to home)
		int                        group = 0;
		bool                       edge = false;  // on the picture's border
	};

	struct Group
	{
		V2               pos;            // offset of the whole group (see above)
		int              z = 0;          // drawing order: higher is on top
		std::vector<int> pieces;
		bool             alive = true;   // merged into another: empty
	};

	// The grid for about a_target pieces on a board of this aspect (width / height), cells close to square
	void GridFor(int a_target, float a_aspect, int& a_cols, int& a_rows);

	class Puzzle
	{
	public:
		// Cuts the board. Same seed, same pieces.
		void Cut(int a_cols, int a_rows, float a_boardW, float a_boardH, std::uint32_t a_seed);
		// Every piece on its own, spread round the board (not on it), in a random order
		void Scatter(std::uint32_t a_seed);

		int   Cols() const { return cols_; }
		int   Rows() const { return rows_; }
		float BoardW() const { return boardW_; }
		float BoardH() const { return boardH_; }
		float CellW() const { return cellW_; }
		float CellH() const { return cellH_; }
		std::uint32_t Seed() const { return seed_; }

		const std::vector<Piece>& Pieces() const { return pieces_; }
		const std::vector<Group>& Groups() const { return groups_; }
		std::vector<int>          DrawOrder() const;  // live groups, bottom first

		// The table around the board where pieces are scattered (and kept): min and max corners
		V2 TableMin() const { return tmin_; }
		V2 TableMax() const { return tmax_; }

		// The topmost piece under a point on the table, or -1
		int  PieceAt(V2 a_p) const;
		// ...that can be picked up: one put in its place on the board stays there (it can still be joined)
		int  LoosePieceAt(V2 a_p) const;
		bool IsHome(int a_group) const;  // in its place on the board
		// A group picked up: drawn on top from now on
		void Raise(int a_group);
		void MoveGroup(int a_group, V2 a_delta);
		// A group put down: snaps onto neighbours (and onto the board) within reach. Returns how many joins it made.
		int  Drop(int a_group);
		// Moves the edge pieces (those on their own) together, below the board
		void GatherEdges();

		int  GroupCount() const;              // live groups
		int  Placed() const;                  // pieces in groups of two or more
		bool Complete() const { return GroupCount() == 1 && !pieces_.empty(); }

		// Where a piece is on the table (its home corner moved by its group)
		V2 PieceOrigin(int a_piece) const;

		// The pieces' places (groups and offsets); the cut itself is made again from the seed
		std::vector<std::uint8_t> SaveState() const;
		bool                      LoadState(const std::vector<std::uint8_t>& a_bytes);  // after Cut with the same numbers

		// Snap distance in board units
		float SnapReach() const;

	private:
		void BuildEdges(std::uint32_t a_seed);
		void BuildPiece(int a_c, int a_r);
		void Merge(int a_into, int a_from);
		void FitTable();

		int                cols_ = 0, rows_ = 0;
		float              boardW_ = 0.0f, boardH_ = 0.0f, cellW_ = 0.0f, cellH_ = 0.0f;
		std::uint32_t      seed_ = 0;
		std::vector<Piece> pieces_;
		std::vector<Group> groups_;
		int                topZ_ = 0;
		V2                 tmin_, tmax_;
		// edges as board-space polylines: horizontal ones (rows+1 x cols), vertical ones (rows x cols+1)
		std::vector<std::vector<V2>> hEdges_, vEdges_;
	};

	// Ear clipping for a simple polygon (either winding); indices into a_poly
	std::vector<std::uint16_t> Triangulate(const std::vector<V2>& a_poly);
	bool                       Inside(const std::vector<V2>& a_poly, V2 a_p);

	// A small deterministic random number generator (the same on every compiler, unlike <random>'s distributions)
	struct Rng
	{
		std::uint64_t s;
		explicit Rng(std::uint64_t a_seed) : s(a_seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
		std::uint32_t Next()
		{
			std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			return static_cast<std::uint32_t>((z ^ (z >> 31)) >> 32);
		}
		float Uniform(float a_lo, float a_hi) { return a_lo + (a_hi - a_lo) * (Next() / 4294967296.0f); }
		int   Below(int a_n) { return a_n > 0 ? static_cast<int>(Next() % static_cast<std::uint32_t>(a_n)) : 0; }
	};
}
