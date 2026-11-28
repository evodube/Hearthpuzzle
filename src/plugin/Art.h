// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Pictures on our meshes in the world (SkyrimPainter's way, same author): a box's lid shows its puzzle's picture, a
// frame shows the finished puzzle. The texture goes on as soon as a reference's 3D exists, and back on whenever the
// game rebuilds the 3D (cell loads, moves). Main thread unless it says otherwise.
namespace Art
{
	inline constexpr const char* kLidShape = "HPLid";  // (no longer on the box: it's plain wood)
	inline constexpr const char* kPictureShape = "SGPicture";  // (Hearthframe's frames)

	std::string           ToUtf8(const std::filesystem::path& a_path);
	std::filesystem::path FromUtf8(const std::string& a_text);
	std::filesystem::path DataPath(const std::string& a_gamePath);  // "textures\\x.dds" -> <game>\Data\textures\x.dds

	void Notify(const std::string& a_msg);  // top-left game notification (any thread)

	// a_ref's a_shape shows a_dds (and keeps showing it)
	void Show(RE::FormID a_ref, const std::string& a_dds, const char* a_shape);
	void Forget(RE::FormID a_ref);
	void ForgetAll();
	// Puts it on right now (the placement preview); false if the 3D isn't there yet
	bool ApplyNow(RE::TESObjectREFR* a_ref, const std::string& a_dds, const char* a_shape);
	bool ApplyTo(RE::NiAVObject* a_root, const std::string& a_dds, const char* a_shape);

	// What an item shows in the inventory's 3D preview: its picture's texture, and on which shape (false: not ours)
	using InventoryLookup = std::function<bool(const RE::TESForm* a_item, std::string& a_dds, const char*& a_shape)>;
	void SetInventoryLookup(InventoryLookup a_fn);
	// A texture file was (re)written: everything showing it gets it again (any thread)
	void Refresh(const std::string& a_dds);
	// "x.dds" -> "x_n.dds": used as the normal map when it exists
	std::string NormalPath(const std::string& a_dds);

	void Tick();
	void RegisterEvents();
}
