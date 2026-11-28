// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The puzzles of this save. Each is one of the plugin's 150 puzzle items (a slot): its picture, its size, the pieces'
// places when it's been started, whether it's finished (framed). Merchants of general goods get new ones every few
// days, and now and then someone killed carries one. A puzzle set down is a box in the world (the plugin's box
// activator); finished, it hangs on a wall in one of Hearthframe's frames (copied in: Hearthframe isn't needed).
namespace Puzzles
{
	struct View
	{
		int                       slot = -1;
		std::string               id;        // unique (the textures' names)
		std::string               picture;   // relative to Pictures::Folder()
		std::string               title;
		int                       size = 1;  // 0 Small .. 3 Extra Large
		int                       cols = 0, rows = 0;
		int                       shape = 0;      // the frame shape it's cut to (Frames::kShapes)
		int                       style = -1;     // the frame it was last hung in (in its shape's list; -1: none yet)
		bool                      known = false;  // the picture has been looked at (cols, rows, shape are set)
		std::uint32_t             seed = 0;
		std::vector<std::uint8_t> state;     // the pieces' places (empty: not started)
		bool                      finished = false;
		bool                      bare = false;      // hung with no frame
		int                       defaultStyle = -1; // the frame it was finished in
		std::string               frameDds;
		int Pieces() const;
	};

	bool Init();  // kDataLoaded
	void OnGameLoaded();
	void Tick();  // main thread

	bool                Get(int a_slot, View& a_out);
	int                 SlotOf(const RE::TESForm* a_book);
	RE::TESBoundObject* BoxForm();
	RE::TESBoundObject* FrameForm(int a_index);              // Frames::Index(shape, style)
	int                 FrameIndexOf(const RE::TESForm* a_base);  // -1: not one of our frames
	RE::TESBoundObject* BareForm(int a_shape);                    // a finished puzzle hung with no frame
	int                 BareShapeOf(const RE::TESForm* a_base);  // -1: not one of those
	// The board in the table's units for a shape: its long side 1000
	void BoardSize(int a_shape, float& a_w, float& a_h);

	// From placing (main thread)
	void BoxPlaced(int a_slot, RE::TESObjectREFR* a_ref);
	void FramePlaced(int a_slot, RE::TESObjectREFR* a_ref, RE::ObjectRefHandle a_moved);

	// A hung frame (any thread: the work runs on the main thread)
	// a_style < 0: no frame (the puzzle on its own board)
	void ChangeFrame(int a_slot, RE::ObjectRefHandle a_frame, int a_style, std::function<void(RE::ObjectRefHandle)> a_done);
	void ScaleFrame(RE::ObjectRefHandle a_frame, float a_scale);
	void SetStyle(int a_slot, int a_style);  // the frame it's offered in next (the hang dialog's choice)
	void SetBare(int a_slot);                // ...or none: hung on its own board next
	void NudgeFrame(RE::ObjectRefHandle a_frame, float a_distance);  // + = away from the wall

	// From the table (any thread: the game's part runs on the main thread)
	void SaveProgress(int a_slot, std::vector<std::uint8_t> a_state, int a_cols, int a_rows, int a_shape);
	// re-cut to another size (0 Small .. 3 Extra Large) and grid: it starts over (its progress goes), renamed to match
	void SetSize(int a_slot, int a_size, int a_cols, int a_rows);
	void PackUp(int a_slot, RE::ObjectRefHandle a_box);
	void Finish(int a_slot, RE::ObjectRefHandle a_box);
	void TakeDown(int a_slot, RE::ObjectRefHandle a_frame);

	// The co-save
	void Save(SKSE::SerializationInterface* a_intfc);
	void Load(SKSE::SerializationInterface* a_intfc);
	void Revert(SKSE::SerializationInterface* a_intfc);
}
