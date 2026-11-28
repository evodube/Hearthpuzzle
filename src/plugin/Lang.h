// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Every word Hearthpuzzle shows, from a translation file in Skyrim's own format (as SkyUI's and MCM mods'):
//   Data\Interface\Translations\Hearthpuzzle_<LANGUAGE>.txt   UTF-16 LE (or UTF-8), one "$Key<Tab>Text" per line
// <LANGUAGE> is the game's (sLanguage in Skyrim.ini: ENGLISH, RUSSIAN, CHINESE, ...), or sLanguage in
// Hearthpuzzle.ini. Each line missing from it comes from Hearthpuzzle_ENGLISH.txt, and from the English built into
// the DLL if that's missing too, so a partial translation works. {0}, {1} ... in a text are filled in (a title, a
// number), in whatever order the language needs them. "\n" in a text is a new line.
namespace Lang
{
	void Load();  // once, before anything is shown (kDataLoaded)

	const std::string& T(std::string_view a_key);  // "$HP_..." -> its text (the key itself if it's nowhere)
	std::string        F(std::string_view a_key, std::initializer_list<std::string> a_args);  // with {0}, {1} ... filled
	std::string        Fill(std::string a_text, std::initializer_list<std::string> a_args);  // the same, on a text
	std::string        TOr(std::string_view a_key, std::string_view a_fallback);  // a key that may not be there (no log)
	std::string        FrameName(int a_index);  // a frame's name ($HP_Frame_<its stem>)

	const std::string& Language();  // the language in use ("ENGLISH", "RUSSIAN" ...)
	bool               AllCaps();   // titles and buttons in capitals ($HP_AllCaps 0: not, for scripts without them)
	std::string        Upper(const std::string& a_utf8);  // capitals in any script (as-is if AllCaps is off)

	// a font a translation names in place of the mod's own ($HP_FontText, $HP_FontKeys, $HP_FontTitle), a file in
	// Data\SKSE\Plugins\Hearthpuzzle\Fonts: "" = the mod's own
	std::string Font(std::string_view a_role);

	// every character in the texts in use (for the fonts: they hold only what's needed)
	std::u32string AllText();
	std::u32string Decode(std::string_view a_utf8);
}
