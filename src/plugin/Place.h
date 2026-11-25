// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Setting things down with a preview that follows your aim (as SkyrimPainter does, same author): a puzzle box on a
// floor or a table, a framed puzzle on a wall. Left-click puts it there, right-click or Esc cancels, the wheel turns
// the box (or sizes the frame), Up / Down move a frame nearer the wall or off it.
namespace Place
{
	void BeginBox(int a_slot);
	void BeginFrame(int a_slot, RE::ObjectRefHandle a_moving = {}, float a_scale = 1.0f);
	bool IsPlacing();

	// Input (any thread)
	void RequestPlace();
	void Cancel(bool a_notify);
	void Wheel(int a_dir, bool a_fine);
	void Nudge(int a_steps);

	void Tick();  // each frame (the work is queued to the main thread)

	// What the hint panel shows (any thread)
	struct Hint
	{
		std::string title;
		std::string why;  // why it can't go where you aim, if it can't
		bool        frame = false;
	};
	bool GetHint(Hint& a_out);

	void Save(SKSE::SerializationInterface* a_intfc);
	bool Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_type, std::uint32_t a_version);
	void Revert();
}
