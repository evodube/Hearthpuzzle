// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The pictures puzzles are made from: Data\SKSE\Plugins\Hearthpuzzle\Images (your own: png, jpg, bmp, tga) and its
// Screenshots folder (the screenshot key). A puzzle's picture is centre-cropped to 4:3, lying or standing as the
// picture is.
namespace Pictures
{
	std::filesystem::path Folder();
	std::filesystem::path ScreenshotFolder();

	struct Entry
	{
		std::string file;   // relative to Folder(), UTF-8 ("Riverwood.jpg", "Screenshots\\Whiterun (....).png")
		std::string title;  // "Riverwood", "Whiterun"
	};
	std::vector<Entry> List();  // every picture there now (any thread)

	std::string TitleOf(const std::filesystem::path& a_file);
	std::filesystem::path PathOf(const std::string& a_file);  // the full path of an Entry's file

	struct Loaded
	{
		int                       w = 0, h = 0;  // 4:3 or 3:4
		bool                      portrait = false;
		std::vector<std::uint8_t> rgba;
	};
	// Decodes and crops a picture, its long side a_long pixels. Any thread (it's slow: a worker thread).
	bool Load(const std::string& a_file, int a_long, Loaded& a_out, std::string& a_error);
}
