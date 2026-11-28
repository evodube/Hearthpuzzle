// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Config.h"
#include "Lang.h"

namespace Config
{
	namespace
	{
		Values      g_values;
		std::string g_ini;

		float ReadFloat(const char* a_section, const char* a_key, float a_default)
		{
			char buf[64]{};
			::GetPrivateProfileStringA(a_section, a_key, "", buf, sizeof buf, g_ini.c_str());
			if (!buf[0]) {
				return a_default;
			}
			char*       end = nullptr;
			const float v = std::strtof(buf, &end);
			return end != buf && std::isfinite(v) ? v : a_default;
		}

		std::string ReadString(const char* a_section, const char* a_key)
		{
			char buf[128]{};
			::GetPrivateProfileStringA(a_section, a_key, "", buf, sizeof buf, g_ini.c_str());
			std::string s = buf;
			if (const auto c = s.find(';'); c != std::string::npos) {  // (a comment after it)
				s.resize(c);
			}
			while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
				s.pop_back();
			}
			return s;
		}

		int ReadInt(const char* a_section, const char* a_key, int a_default)
		{
			char buf[64]{};
			::GetPrivateProfileStringA(a_section, a_key, "", buf, sizeof buf, g_ini.c_str());
			if (!buf[0]) {
				return a_default;
			}
			char*      end = nullptr;
			const long v = std::strtol(buf, &end, 0);  // (0x57 or 87)
			return end != buf ? static_cast<int>(v) : a_default;
		}
	}

	const Values& Get() { return g_values; }
	Values&       Edit() { return g_values; }
	std::string   IniPath() { return g_ini; }

	const std::string& SizeName(int a_size)
	{
		static constexpr std::string_view kKeys[4] = { "$HP_Small", "$HP_Medium", "$HP_Large", "$HP_ExtraLarge" };
		return Lang::T(kKeys[std::clamp(a_size, 0, 3)]);
	}

	void Load()
	{
		std::error_code ec;
		g_ini = std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle.ini"), ec).string();
		auto& v = g_values;
		v.screenshotKey = std::clamp(ReadInt("General", "iScreenshotKey", v.screenshotKey), 0, 255);
		v.mouseSpeed = std::clamp(ReadFloat("General", "fMouseSpeed", v.mouseSpeed), 0.1f, 10.0f);
		v.uiScale = std::clamp(ReadFloat("General", "fUIScale", v.uiScale), 0.5f, 2.5f);
		v.soundVolume = std::clamp(ReadFloat("General", "fSoundVolume", v.soundVolume), 0.0f, 1.0f);
		v.musicVolume = std::clamp(ReadFloat("General", "fMusicVolume", v.musicVolume), 0.0f, 1.0f);
		v.muteWorld = ReadInt("General", "bMuteWorld", v.muteWorld ? 1 : 0) != 0;
		v.background = std::clamp(ReadInt("General", "iBackground", v.background), 0, 5);
		v.screenshotsFirst = ReadInt("Puzzles", "bScreenshotsFirst", v.screenshotsFirst ? 1 : 0) != 0;
		v.tableTilt = std::clamp(ReadFloat("General", "fTableTilt", v.tableTilt), 25.0f, 89.0f);
		v.pictureSize = std::clamp(ReadInt("General", "iPictureSize", v.pictureSize), 512, 4096);
		v.language = ReadString("General", "sLanguage");
		static constexpr const char* kKeys[4] = { "iSmall", "iMedium", "iLarge", "iExtraLarge" };
		for (int i = 0; i < 4; ++i) {
			v.pieces[i] = std::clamp(ReadInt("Puzzles", kKeys[i], v.pieces[i]), 6, 1500);
		}
		static constexpr const char* kChance[4] = { "iChanceSmall", "iChanceMedium", "iChanceLarge", "iChanceExtraLarge" };
		for (int i = 0; i < 4; ++i) {
			v.chance[i] = std::clamp(ReadInt("Puzzles", kChance[i], v.chance[i]), 0, 100);
		}
		v.resizeWith = std::clamp(ReadInt("Frames", "iResizeWith", v.resizeWith), 0, 2);
		v.defaultFrame = std::clamp(ReadInt("Frames", "iDefaultFrame", v.defaultFrame), 0, 28);
		v.shops = ReadInt("Shops", "bShops", v.shops ? 1 : 0) != 0;
		v.perShop = std::clamp(ReadInt("Shops", "iPerShop", v.perShop), 0, 6);
		v.restockDays = std::clamp(ReadFloat("Shops", "fRestockDays", v.restockDays), 0.0f, 60.0f);
		v.lootChance = std::clamp(ReadFloat("Loot", "fLootChance", v.lootChance), 0.0f, 1.0f);
		v.logInput = ReadInt("Debug", "bLogInput", 0) != 0;
		spdlog::info("Size chances: {}% small, {}% medium, {}% large, {}% extra large", v.chance[0], v.chance[1], v.chance[2], v.chance[3]);
		spdlog::info("INI {} ({}): screenshot key {:X}, pieces {}/{}/{}/{}, shops {} ({} each, every {:.1f} days), loot {:.0f}%", g_ini,
			std::filesystem::exists(g_ini, ec) ? "found" : "not found, defaults", v.screenshotKey, v.pieces[0], v.pieces[1], v.pieces[2], v.pieces[3],
			v.shops, v.perShop, v.restockDays, v.lootChance * 100.0f);
	}

	void Save()
	{
		const auto& v = g_values;
		auto        put = [](const char* a_section, const char* a_key, const std::string& a_value) {
            ::WritePrivateProfileStringA(a_section, a_key, a_value.c_str(), g_ini.c_str());
		};
		auto f = [](float a_v) { return fmt::format("{:.2f}", a_v); };
		put("General", "iScreenshotKey", fmt::format("0x{:02X}", v.screenshotKey));
		put("General", "fMouseSpeed", f(v.mouseSpeed));
		put("General", "fUIScale", f(v.uiScale));
		put("General", "fSoundVolume", f(v.soundVolume));
		put("General", "fMusicVolume", f(v.musicVolume));
		put("General", "bMuteWorld", v.muteWorld ? "1" : "0");
		put("General", "iBackground", std::to_string(v.background));
		put("Puzzles", "bScreenshotsFirst", v.screenshotsFirst ? "1" : "0");
		put("General", "fTableTilt", f(v.tableTilt));
		static constexpr const char* kKeys[4] = { "iSmall", "iMedium", "iLarge", "iExtraLarge" };
		static constexpr const char* kChance[4] = { "iChanceSmall", "iChanceMedium", "iChanceLarge", "iChanceExtraLarge" };
		for (int i = 0; i < 4; ++i) {
			put("Puzzles", kKeys[i], std::to_string(v.pieces[i]));
			put("Puzzles", kChance[i], std::to_string(v.chance[i]));
		}
		put("Shops", "bShops", v.shops ? "1" : "0");
		put("Shops", "iPerShop", std::to_string(v.perShop));
		put("Shops", "fRestockDays", f(v.restockDays));
		put("Loot", "fLootChance", f(v.lootChance));
		spdlog::info("Settings saved to {}", g_ini);
	}
}
