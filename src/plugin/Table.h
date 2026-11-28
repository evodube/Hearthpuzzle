// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The puzzle table: opening a box set down in the world pauses the game, blurs it, and lays the pieces out on a table
// (as SkyrimYacht's dice table does). Drag pieces with the left mouse button: near their neighbours they snap
// together, and a group moves as one. The right mouse button moves the table, the wheel zooms. Esc puts the
// puzzle away as it is (it's kept with your save); finished, it's framed.
// A framed puzzle on a wall opens a small window instead: take it down, or move it.
namespace Table
{
	void Register();  // kDataLoaded: the menu
	void Open(int a_slot, RE::ObjectRefHandle a_box);        // main thread
	void OpenFrame(int a_slot, RE::ObjectRefHandle a_frame);  // main thread: the menu of a hung frame
	void OpenHang(int a_slot);                                 // main thread: choose its frame, then hang it
	bool IsOpen();
	void RepairSound();  // main thread, each load: undoes 0.3.1-0.3.2's silenced sound categories

	// Render thread (from the overlay)
	void SetupUi(float a_screenH);
	void NeedGlyphs(const std::string& a_text);  // these letters in the fonts (built again before the next frame if new)
	bool TakeFontRebuild();                      // the fonts need building again (and it's taken: the caller does it)
	void DrawUi();
	void Housekeeping();  // each Present, open or not (frees what the last table drew with)
	void DrawPlaceHint();  // while placing a box or a frame: what it is, and the keys (in the table's look)
	bool RightStickIsCamera();  // a controller's right stick turns the table (not the pointer) now
}
