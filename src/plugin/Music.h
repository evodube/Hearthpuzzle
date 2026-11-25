// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The music at the puzzle table, as SkyrimYacht's: the .ogg tracks in Data\SKSE\Plugins\Hearthpuzzle\Music (44.1 kHz)
// one after another from a random one, fading in as the table opens and out as it closes. fMusicVolume (0 = none).
namespace Music
{
	void SetOn(bool a_on);  // any thread
	void Tick();            // each frame (render thread)
}
