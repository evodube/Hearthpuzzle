// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Data\SKSE\Plugins\Hearthpuzzle.ini (read when the game starts)
namespace Config
{
	struct Values
	{
		// [General]
		int   screenshotKey = 0x57;  // F11: a screenshot for a puzzle (DirectInput scan code; 0 = none)
		float mouseSpeed = 1.0f;
		float uiScale = 1.0f;
		float soundVolume = 0.6f;  // the table's sounds, 0 = none
		float musicVolume = 0.35f; // the music at the table, 0 = none
		bool  muteWorld = true;    // the world's own sounds (fires, wind, voices) quiet while you puzzle
		bool  screenshotsFirst = true;  // new puzzles use your screenshots first (the newest one not yet a puzzle), then the rest
		int   background = 0;      // what the pieces lie on (Table3D::kSurfaceNames: Linen, Parchment, Stone, Slate, Green baize, Charcoal)
		float tableTilt = 54.0f;   // how far the table's tipped toward you, degrees (90: straight down)
		int   pictureSize = 2048;    // the picture's long side while you play (pixels)
		std::string language;        // the translation to use (ENGLISH, RUSSIAN ...): "" = the game's own (sLanguage)

		// [Puzzles] how many pieces each size has (about: the grid fits the picture)
		int pieces[4] = { 48, 108, 300, 500 };
		// how often a new puzzle comes out each size, in percent (they add up to 100: 100 for one size and 0 for the
		// rest makes only that size)
		int chance[4] = { 25, 37, 25, 13 };

		// [Frames] hanging a finished puzzle (Hearthframe's frames, Hearthframe's controls)
		int resizeWith = 0;    // 0: wheel and Left / Right size it, 1: Left / Right only (the wheel zooms the camera), 2: the wheel only
		int defaultFrame = 7;  // the frame offered first, in each shape's list (7: Rustic Dark Oak / Smoked Oak)

		// [Shops]
		bool  shops = true;          // general goods merchants sell puzzles
		int   perShop = 2;           // how many they have in at a time (at most)
		float restockDays = 3.0f;    // how often they get new ones

		// [Loot]
		float lootChance = 0.04f;    // that someone killed carries a puzzle (0 = never)

		// [Debug]
		bool logInput = false;
	};

	const Values& Get();
	Values&       Edit();  // (the settings page: changes apply at once)
	void          Load();
	void          Save();  // what's set now, into the INI
	std::string   IniPath();

	// The size names: Small, Medium, Large, Extra Large (in the language in use)
	const std::string& SizeName(int a_size);
}
