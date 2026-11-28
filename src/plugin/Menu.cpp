// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The settings page in SKSE Menu Framework (if it's installed): how often each size of puzzle comes out, and the
// rest of the INI. Changes apply at once and can be saved to the INI.
#include "Menu.h"
#include "Config.h"
#include "Lang.h"

#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace UI = ImGuiMCP;

		bool g_dirty = false;

		using Lang::T;

		void Hint(const std::string& a_text)
		{
			UI::TextDisabled("%s", a_text.c_str());
			UI::Spacing();
		}

		// A slider's value format from a translation: its own "%" made safe ("%%"), "{0}" where the value goes
		// (a_spec, "%d" or "%.1f"). A translation can never put a printf code of its own in: no crash from a typo.
		std::string Fmt(std::string_view a_key, const char* a_spec)
		{
			std::string s;
			for (const char c : T(a_key)) {
				s += c;
				if (c == '%') {
					s += '%';
				}
			}
			return Lang::Fill(s, { a_spec });
		}
		void Changed(bool a_changed) { g_dirty |= a_changed; }

		void SaveRow()
		{
			UI::Spacing();
			UI::Separator();
			if (UI::Button(T("$HP_MenuSave").c_str())) {
				Config::Save();
				g_dirty = false;
			}
			UI::SameLine();
			if (UI::Button(T("$HP_MenuUndo").c_str())) {
				Config::Load();
				g_dirty = false;
			}
			if (g_dirty) {
				UI::SameLine();
				UI::TextDisabled("%s", T("$HP_MenuNotSaved").c_str());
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

		void Preset(std::string_view a_key, std::array<int, 4> a_c)
		{
			if (UI::Button(T(a_key).c_str())) {
				for (int k = 0; k < 4; ++k) {
					Config::Edit().chance[k] = a_c[k];
				}
				g_dirty = true;
			}
		}

		void __stdcall Difficulty()
		{
			auto& v = Config::Edit();
			UI::SeparatorText(T("$HP_MenuHowOften").c_str());
			Hint(T("$HP_MenuHowOftenHint"));
			for (int k = 0; k < 4; ++k) {
				int        c = v.chance[k];
				const auto label = Lang::F("$HP_MenuSizeChance", { Config::SizeName(k), std::to_string(v.pieces[k]) }) + "##chance" + std::to_string(k);
				if (UI::SliderInt(label.c_str(), &c, 0, 100, "%d%%")) {
					SetChance(k, c);
					g_dirty = true;
				}
			}
			UI::Spacing();
			Preset("$HP_MenuPresetSmall", { 100, 0, 0, 0 });
			UI::SameLine();
			Preset("$HP_MenuPresetEasy", { 50, 40, 10, 0 });
			UI::SameLine();
			Preset("$HP_MenuPresetMixed", { 25, 37, 25, 13 });
			UI::SameLine();
			Preset("$HP_MenuPresetHard", { 0, 10, 45, 45 });
			UI::SameLine();
			Preset("$HP_MenuPresetXL", { 0, 0, 0, 100 });

			UI::SeparatorText(T("$HP_MenuPieces").c_str());
			Hint(T("$HP_MenuPiecesHint"));
			const auto pieces = Fmt("$HP_MenuNPieces", "%d");
			for (int k = 0; k < 4; ++k) {
				const auto label = Config::SizeName(k) + "##pieces" + std::to_string(k);
				Changed(UI::SliderInt(label.c_str(), &v.pieces[k], 6, 1500, pieces.c_str()));
			}
			SaveRow();
		}

		void __stdcall Finding()
		{
			auto& v = Config::Edit();
			UI::SeparatorText(T("$HP_MenuShops").c_str());
			Changed(UI::Checkbox(T("$HP_MenuScreenshotsFirst").c_str(), &v.screenshotsFirst));
			Hint(T("$HP_MenuScreenshotsFirstHint"));
			Changed(UI::Checkbox(T("$HP_MenuMerchants").c_str(), &v.shops));
			Changed(UI::SliderInt(T("$HP_MenuAtMost").c_str(), &v.perShop, 0, 6, Fmt("$HP_MenuAtATime", "%d").c_str()));
			Changed(UI::SliderFloat(T("$HP_MenuNewLot").c_str(), &v.restockDays, 0.0f, 30.0f, Fmt("$HP_MenuDays", "%.1f").c_str()));
			Hint(T("$HP_MenuLastLonger"));
			UI::SeparatorText(T("$HP_MenuLoot").c_str());
			float pct = v.lootChance * 100.0f;
			if (UI::SliderFloat(T("$HP_MenuKilled").c_str(), &pct, 0.0f, 100.0f, "%.1f%%")) {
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
			{ "-", 0 },  // (none: shown as $HP_MenuNoKey) { "F1", 0x3B }, { "F2", 0x3C }, { "F3", 0x3D }, { "F4", 0x3E }, { "F5", 0x3F }, { "F6", 0x40 }, { "F7", 0x41 },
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
			UI::SeparatorText(T("$HP_MenuScreenshot").c_str());
			auto keyName = [](const Key& a_k) { return a_k.code == 0 ? T("$HP_MenuNoKey") : std::string(a_k.name); };
			std::string current;
			for (const auto& k : kKeys) {
				if (k.code == v.screenshotKey) {
					current = keyName(k);
				}
			}
			if (current.empty()) {
				current = Lang::F("$HP_MenuKeyCode", { fmt::format("{:02X}", v.screenshotKey) });  // (set by hand in the INI)
			}
			if (UI::BeginCombo(T("$HP_MenuScreenshotKey").c_str(), current.c_str())) {
				for (const auto& k : kKeys) {
					const bool on = k.code == v.screenshotKey;
					if (UI::Selectable((keyName(k) + "##" + std::to_string(k.code)).c_str(), on)) {
						v.screenshotKey = k.code;
						g_dirty = true;
					}
					if (on) {
						UI::SetItemDefaultFocus();
					}
				}
				UI::EndCombo();
			}
			Hint(T("$HP_MenuScreenshotHint"));
			SaveRow();
		}

		void __stdcall Table()
		{
			auto& v = Config::Edit();
			UI::SeparatorText(T("$HP_MenuTheTable").c_str());
			Changed(UI::SliderFloat(T("$HP_MenuSound").c_str(), &v.soundVolume, 0.0f, 1.0f, "%.2f"));
			Hint(T("$HP_MenuSoundHint"));
			std::string cloth;  // (the cloth's name as the slider's text: its "%" made safe)
			for (const char c : T("$HP_Cloth" + std::to_string(std::clamp(v.background, 0, 5)))) {
				cloth += c;
				if (c == '%') {
					cloth += '%';
				}
			}
			Changed(UI::SliderInt(T("$HP_MenuBackground").c_str(), &v.background, 0, 5, cloth.c_str()));
			Hint(T("$HP_MenuBackgroundHint"));
			Changed(UI::SliderFloat(T("$HP_MenuTilt").c_str(), &v.tableTilt, 25.0f, 89.0f, Fmt("$HP_MenuDegrees", "%.0f").c_str()));
			Hint(T("$HP_MenuTiltHint"));
			Changed(UI::Checkbox(T("$HP_MenuQuiet").c_str(), &v.muteWorld));
			Hint(T("$HP_MenuQuietHint"));
			Changed(UI::SliderFloat(T("$HP_MenuMusic").c_str(), &v.musicVolume, 0.0f, 1.0f, "%.2f"));
			Hint(T("$HP_MenuMusicHint"));
			Changed(UI::SliderFloat(T("$HP_MenuMouse").c_str(), &v.mouseSpeed, 0.1f, 4.0f, "%.2f"));
			Changed(UI::SliderFloat(T("$HP_MenuUiSize").c_str(), &v.uiScale, 0.5f, 2.0f, "%.2f"));
			Hint(T("$HP_MenuUiSizeHint"));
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
		SKSEMenuFramework::AddSectionItem(T("$HP_MenuDifficulty"), Difficulty);
		SKSEMenuFramework::AddSectionItem(T("$HP_MenuShopsLoot"), Finding);
		SKSEMenuFramework::AddSectionItem(T("$HP_MenuTable"), Table);
		SKSEMenuFramework::AddSectionItem(T("$HP_MenuHotkeys"), Hotkeys);
		spdlog::info("Settings page added to SKSE Menu Framework");
	}
}
