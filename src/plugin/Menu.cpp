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
		spdlog::info("Settings page added to SKSE Menu Framework");
	}
}
