// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Setting things down with a preview that follows your aim (as SkyrimPainter does, same author): a puzzle box on a
// floor or a table, a framed puzzle on a wall. Left-click puts it there, right-click or Esc cancels, the wheel turns
// the box. A frame hangs as Hearthframe hangs its pictures, with Hearthframe's controls: the wheel or Left / Right size
// it, Shift with them picks the frame, Up / Down move it off the wall or into it (Shift: further).
namespace Place
{
	void BeginBox(int a_slot);
	void BeginFrame(int a_slot, RE::ObjectRefHandle a_moving = {}, float a_scale = 1.0f);
	bool IsPlacing();
	bool IsPlacingFrame();

	// Input (any thread)
	void RequestPlace();
	void Cancel(bool a_notify);
	void Wheel(int a_dir, bool a_fine);   // the box: turned (a_fine: a little). A frame: sized
	void CycleFrame(int a_dir);          // the next or last frame of the shape
	void Nudge(int a_steps);

	void Tick();  // each frame (the work is queued to the main thread)

	// What the hint panel shows (any thread)
	struct Hint
	{
		std::string title;
		std::string why;  // why it can't go where you aim, if it can't
		bool        frame = false;
		std::string frameName;  // (a frame) which one, of how many
		int         frameNo = 0, frameCount = 0;
		float       scale = 1.0f;
		float       distance = 0.0f;  // from where it'd sit on the wall
	};
	bool GetHint(Hint& a_out);

	void Save(SKSE::SerializationInterface* a_intfc);
	bool Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_type, std::uint32_t a_version);
	void Revert();
}
