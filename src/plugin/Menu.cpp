// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The settings page in SKSE Menu Framework (if it's installed): how often each size of puzzle comes out, and the
// rest of the INI. Changes apply at once and can be saved to the INI.
#include "Menu.h"
#include "Config.h"

#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace UI = ImGuiMCP;

		bool g_dirty = false;

		void Hint(const char* a_text)
		{
			UI::TextDisabled("%s", a_text);
			UI::Spacing();
		}
		void Changed(bool a_changed) { g_dirty |= a_changed; }

		void SaveRow()
		{
			UI::Spacing();
			UI::Separator();
			if (UI::Button("Save to Hearthpuzzle.ini")) {
				Config::Save();
				g_dirty = false;
			}
			UI::SameLine();
			if (UI::Button("Undo changes")) {
				Config::Load();
				g_dirty = false;
			}
			if (g_dirty) {
				UI::SameLine();
				UI::TextDisabled("(not saved yet: changes last until you quit)");
			}
		}

		// One size's chance set to a_value: the other three share what's left, keeping their proportions (all at 0:
		// evenly), so the four always add up to 100
		void SetChance(int a_size, int a_value)
		{
			auto&     ch = Config::Edit().chance;
			const int left = 100 - std::clamp(a_value, 0, 100);
			ch[a_size] = 100 - left;
			int others = 0;
			for (int k = 0; k < 4; ++k) {
				if (k != a_size) {
					others += ch[k];
				}
			}
			int given = 0, biggest = -1;
			for (int k = 0; k < 4; ++k) {
				if (k == a_size) {
					continue;
				}
				ch[k] = others > 0 ? static_cast<int>(std::lround(static_cast<double>(ch[k]) * left / others)) : left / 3;
				given += ch[k];
				if (biggest < 0 || ch[k] > ch[biggest]) {
					biggest = k;
				}
			}
			if (biggest >= 0) {
				ch[biggest] = (std::max)(0, ch[biggest] + left - given);  // (what rounding left over)
			}
		}

		void Preset(const char* a_label, std::array<int, 4> a_c)
		{
			if (UI::Button(a_label)) {
				for (int k = 0; k < 4; ++k) {
					Config::Edit().chance[k] = a_c[k];
				}
				g_dirty = true;
			}
		}

		void __stdcall Difficulty()
		{
			auto& v = Config::Edit();
			UI::SeparatorText("How often each size comes out");
			Hint("For the puzzles shops and loot make from now on (ones already made keep their size).\n"
			     "Set one to 100% for only that size: the others go to 0. Moving one shares what's left among the rest.");
			for (int k = 0; k < 4; ++k) {
				int  c = v.chance[k];
				char label[64];
				std::snprintf(label, sizeof label, "%s (%d pieces)", Config::SizeName(k), v.pieces[k]);
				if (UI::SliderInt(label, &c, 0, 100, "%d%%")) {
					SetChance(k, c);
					g_dirty = true;
				}
			}
			UI::Spacing();
			Preset("Small only", { 100, 0, 0, 0 });
			UI::SameLine();
			Preset("Easy", { 50, 40, 10, 0 });
			UI::SameLine();
			Preset("Mixed (default)", { 25, 37, 25, 13 });
			UI::SameLine();
			Preset("Hard", { 0, 10, 45, 45 });
			UI::SameLine();
			Preset("Extra large only", { 0, 0, 0, 100 });

			UI::SeparatorText("Pieces in each size");
			Hint("About how many: the grid fits the picture, so 500 may come out as 494. For puzzles not started yet.");
			for (int k = 0; k < 4; ++k) {
				Changed(UI::SliderInt(Config::SizeName(k), &v.pieces[k], 6, 1500, "%d pieces"));
			}
			SaveRow();
		}

		void __stdcall Finding()
		{
			auto& v = Config::Edit();
			UI::SeparatorText("Shops");
			Changed(UI::Checkbox("Screenshots first", &v.screenshotsFirst));
			Hint("New puzzles use your screenshots first, the newest one that isn't a puzzle yet; then your other pictures.");
			Changed(UI::Checkbox("General goods merchants sell puzzles", &v.shops));
			Changed(UI::SliderInt("At most, each", &v.perShop, 0, 6, "%d at a time"));
			Changed(UI::SliderFloat("New lot every", &v.restockDays, 0.0f, 30.0f, "%.1f days"));
			Hint("Each picture becomes a puzzle only once: fewer, less often, makes your pictures last longer.");
			UI::SeparatorText("Loot");
			float pct = v.lootChance * 100.0f;
			if (UI::SliderFloat("Someone killed carries one", &pct, 0.0f, 100.0f, "%.1f%%")) {
				v.lootChance = pct / 100.0f;
				g_dirty = true;
			}
			SaveRow();
		}

		// The keys the screenshot can be on: DirectInput scan codes, by name
		struct Key
		{
			const char* name;
			int         code;
		};
		constexpr Key kKeys[] = {
			{ "None (no screenshots)", 0 }, { "F1", 0x3B }, { "F2", 0x3C }, { "F3", 0x3D }, { "F4", 0x3E }, { "F5", 0x3F }, { "F6", 0x40 }, { "F7", 0x41 },
			{ "F8", 0x42 }, { "F9", 0x43 }, { "F10", 0x44 }, { "F11", 0x57 }, { "F12", 0x58 }, { "Insert", 0xD2 }, { "Delete", 0xD3 }, { "Home", 0xC7 },
			{ "End", 0xCF }, { "Page Up", 0xC9 }, { "Page Down", 0xD1 }, { "Pause", 0xC5 }, { "Scroll Lock", 0x46 }, { "` (grave)", 0x29 },
			{ "Num 0", 0x52 }, { "Num 1", 0x4F }, { "Num 2", 0x50 }, { "Num 3", 0x51 }, { "Num 4", 0x4B }, { "Num 5", 0x4C }, { "Num 6", 0x4D },
			{ "Num 7", 0x47 }, { "Num 8", 0x48 }, { "Num 9", 0x49 }, { "Num /", 0xB5 }, { "Num *", 0x37 }, { "Num -", 0x4A }, { "Num +", 0x4E },
			{ "Num .", 0x53 }, { "Num Enter", 0x9C }, { "1", 0x02 }, { "2", 0x03 }, { "3", 0x04 }, { "4", 0x05 }, { "5", 0x06 }, { "6", 0x07 },
			{ "7", 0x08 }, { "8", 0x09 }, { "9", 0x0A }, { "0", 0x0B }, { "-", 0x0C }, { "=", 0x0D }, { "[", 0x1A }, { "]", 0x1B }, { "\\", 0x2B },
			{ ";", 0x27 }, { "'", 0x28 }, { ",", 0x33 }, { ".", 0x34 }, { "/", 0x35 }, { "A", 0x1E }, { "B", 0x30 }, { "C", 0x2E }, { "D", 0x20 },
			{ "E", 0x12 }, { "F", 0x21 }, { "G", 0x22 }, { "H", 0x23 }, { "I", 0x17 }, { "J", 0x24 }, { "K", 0x25 }, { "L", 0x26 }, { "M", 0x32 },
			{ "N", 0x31 }, { "O", 0x18 }, { "P", 0x19 }, { "Q", 0x10 }, { "R", 0x13 }, { "S", 0x1F }, { "T", 0x14 }, { "U", 0x16 }, { "V", 0x2F },
			{ "W", 0x11 }, { "X", 0x2D }, { "Y", 0x15 }, { "Z", 0x2C },
		};

		void __stdcall Hotkeys()
		{
			auto& v = Config::Edit();
			UI::SeparatorText("Screenshot");
			char current[48];
			const char* name = nullptr;
			for (const auto& k : kKeys) {
				if (k.code == v.screenshotKey) {
					name = k.name;
				}
			}
			if (name) {
				std::snprintf(current, sizeof current, "%s", name);
			} else {
				std::snprintf(current, sizeof current, "Key 0x%02X", v.screenshotKey);  // (set by hand in the INI)
			}
			if (UI::BeginCombo("Screenshot key", current)) {
				for (const auto& k : kKeys) {
					const bool on = k.code == v.screenshotKey;
					if (UI::Selectable(k.name, on)) {
						v.screenshotKey = k.code;
						g_dirty = true;
					}
					if (on) {
						UI::SetItemDefaultFocus();
					}
				}
				UI::EndCombo();
			}
			Hint("Takes a screenshot without the HUD for your puzzles (Images\\Screenshots). Works at once.\n"
			     "Pick a key nothing else uses: other mods' keys aren't checked, and a key the game uses still does its own thing too.");
			SaveRow();
		}

		void __stdcall Table()
		{
			auto& v = Config::Edit();
			UI::SeparatorText("The puzzle table");
			Changed(UI::SliderFloat("Sound volume", &v.soundVolume, 0.0f, 1.0f, "%.2f"));
			Hint("Pieces joining, the lid, finishing (0 for none).");
			static constexpr const char* kBg[6] = { "Linen", "Parchment", "Stone", "Slate", "Green baize", "Charcoal" };
			Changed(UI::SliderInt("Background", &v.background, 0, 5, kBg[std::clamp(v.background, 0, 5)]));
			Hint("What the pieces lie on, inside the frame (B at the table).");
			Changed(UI::SliderFloat("Table tilt", &v.tableTilt, 25.0f, 89.0f, "%.0f degrees"));
			Hint("How far the table tips toward you: 89 looks straight down (T at the table).");
			Changed(UI::Checkbox("Quiet the world while puzzling", &v.muteWorld));
			Hint("Fires, wind and voices hush at the table and come back when you close it. Your audio settings aren't changed.");
			Changed(UI::SliderFloat("Music volume", &v.musicVolume, 0.0f, 1.0f, "%.2f"));
			Hint("The tavern music while you puzzle (0 for none). Changes at once; tracks are the .ogg files in Hearthpuzzle\\Music.");
			Changed(UI::SliderFloat("Mouse speed", &v.mouseSpeed, 0.1f, 4.0f, "%.2f"));
			Changed(UI::SliderFloat("Interface size", &v.uiScale, 0.5f, 2.0f, "%.2f"));
			Hint("The table's buttons and text: from the next time the game starts.");
			SaveRow();
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			spdlog::info("SKSE Menu Framework not installed: settings are in Hearthpuzzle.ini");
			return;
		}
		SKSEMenuFramework::SetSection("Hearthpuzzle");
		SKSEMenuFramework::AddSectionItem("Difficulty", Difficulty);
		SKSEMenuFramework::AddSectionItem("Shops and loot", Finding);
		SKSEMenuFramework::AddSectionItem("Table", Table);
		SKSEMenuFramework::AddSectionItem("Hotkeys", Hotkeys);
		spdlog::info("Settings page added to SKSE Menu Framework");
	}
}
