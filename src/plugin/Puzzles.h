// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The puzzles of this save. Each is one of the plugin's 64 puzzle items (a slot): its picture, its size, the pieces'
// places when it's been started, whether it's finished (framed). Merchants of general goods get new ones every few
// days, and now and then someone killed carries one. A puzzle set down is a box in the world (the plugin's box
// activator); finished, it's a framed picture you can hang on a wall.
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
		bool                      portrait = false;
		bool                      known = false;  // the picture has been looked at (cols, rows, portrait are set)
		std::uint32_t             seed = 0;
		std::vector<std::uint8_t> state;     // the pieces' places (empty: not started)
		bool                      finished = false;
		std::string               lidDds, frameDds;
		int Pieces() const;
	};

	bool Init();  // kDataLoaded
	void OnGameLoaded();
	void Tick();  // main thread

	bool                Get(int a_slot, View& a_out);
	int                 SlotOf(const RE::TESForm* a_book);
	RE::TESBoundObject* BoxForm();
	RE::TESBoundObject* FrameForm(bool a_portrait);
	bool                IsFrameForm(const RE::TESForm* a_base);

	// From placing (main thread)
	void BoxPlaced(int a_slot, RE::TESObjectREFR* a_ref);
	void FramePlaced(int a_slot, RE::TESObjectREFR* a_ref, RE::ObjectRefHandle a_moved);

	// From the table (any thread: the game's part runs on the main thread)
	void SaveProgress(int a_slot, std::vector<std::uint8_t> a_state, int a_cols, int a_rows, bool a_portrait);
	void PackUp(int a_slot, RE::ObjectRefHandle a_box);
	void Finish(int a_slot, RE::ObjectRefHandle a_box);
	void TakeDown(int a_slot, RE::ObjectRefHandle a_frame);

	// The co-save
	void Save(SKSE::SerializationInterface* a_intfc);
	void Load(SKSE::SerializationInterface* a_intfc);
	void Revert(SKSE::SerializationInterface* a_intfc);
}
