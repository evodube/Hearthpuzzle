// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include "../sim/Jigsaw.h"

struct ImDrawList;
struct ImVec2;

// The puzzle table in 3D (Direct3D 11), as the browser prototype: card-thick pieces with bevelled edges, lit from
// above with soft shadows, on a canvas inside one of the frames, seen from a camera that tilts, turns and zooms.
// Drawn inside ImGui's background list by a draw callback, so what's drawn before it (the darkened world) is under it
// and the dock is over it. If anything here can't be set up, Ready() is false and the table is drawn flat as before.
//
// Table space: x is the board's x, z the board's y (down the picture), y is up; the canvas is at y = 0.
namespace Table3D
{
	// What to draw this frame (render thread): filled by the table, read by the draw callback
	struct Groups
	{
		std::vector<float> x, z, y;  // each group's offset (board units) and its height (lifted)
	};

	struct Camera
	{
		float yaw = 0.0f, pitch = 0.94f, dist = 2400.0f, tx = 500.0f, tz = 375.0f;
	};

	bool Ready();  // set up (shaders compiled): render thread

	// The puzzle's pieces made into meshes, again only when the cut changes (render thread)
	void SetPuzzle(const jig::Puzzle& a_puzzle);
	// The picture on the pieces (the table's texture), the frame round the canvas (Frames::kStems), what the canvas is
	void SetLook(void* a_pictureSrv, const char* a_frameStem, int a_surface, float a_ghost);

	// The camera and the part of the screen the table's drawn for (the dock's under it): the view and projection
	void SetView(const Camera& a_cam, float a_screenW, float a_screenH, float a_centreY);
	// The distance at which the frame fits the room (a_roomW x a_roomH pixels), for this tilt and turn
	float FitDistance(const jig::Puzzle& a_puzzle, Camera a_cam, float a_screenW, float a_screenH, float a_centreY, float a_roomW, float a_roomH);

	// From the screen to the table (the point under the pointer at height a_y) and back
	bool   ScreenToTable(float a_sx, float a_sy, float a_y, jig::V2& a_out);
	ImVec2 TableToScreen(jig::V2 a_p, float a_y);
	void   CameraPos(float& a_x, float& a_y, float& a_z);

	// Draws the table (into a_dl, at this point in its order) with the groups where they are
	void Draw(ImDrawList* a_dl, const jig::Puzzle& a_puzzle, const Groups& a_groups);

	float PieceHeight(const jig::Puzzle& a_puzzle);  // the top of a piece lying flat

	// The world behind blurred, darkened and a little greyed (as SkyrimYacht's menus), a_amount 0..1: first in a_dl,
	// before anything else is drawn. False if it can't be (then nothing's added).
	bool DrawBlur(ImDrawList* a_dl, float a_amount);

	extern const char* const kSurfaceNames[];
	extern const int         kSurfaceCount;
}
