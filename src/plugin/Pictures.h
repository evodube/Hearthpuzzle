// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The pictures puzzles are made from: Data\SKSE\Plugins\Hearthpuzzle\Images (your own: png, jpg) and its
// Screenshots folder (the screenshot key). A puzzle's picture is centre-cropped to the shape of the Hearthframe frame
// it'll hang in: Landscape, Square or Portrait, whichever the picture is closest to.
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
	// A name that's no name (a download's hash, "IMG_20261125_101503"): "Untitled"
	std::string CleanTitle(std::string a_title);
	std::filesystem::path PathOf(const std::string& a_file);  // the full path of an Entry's file

	// A picture's fingerprint, from what's in it rather than its name ("" if it can't be read): its size and a hash of
	// its first and last 64 KB. A renamed (or moved) picture keeps it, so a puzzle can find its picture again.
	// Remembered per file until the file changes. Any thread.
	std::string Print(const std::string& a_file);
	// The picture with that fingerprint, wherever it is now and whatever it's called ("" if none)
	std::string Find(const std::string& a_print);

	// The frame shape (Frames::kShapes) closest to a picture of a_w x a_h
	int AutoShape(int a_w, int a_h);
	// A shape's picture in pixels, its long side a_long (both multiples of 4)
	std::pair<int, int> SizeFor(int a_shape, int a_long);

	struct Loaded
	{
		int                       w = 0, h = 0;
		int                       shape = 0;
		std::vector<std::uint8_t> rgba;
	};
	// Decodes and crops a picture to a frame shape (a_shape < 0: the one it's closest to), its long side a_long
	// pixels. Any thread (it's slow: a worker thread).
	bool Load(const std::string& a_file, int a_long, int a_shape, Loaded& a_out, std::string& a_error);
}
