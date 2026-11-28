// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

struct IDXGISwapChain;

// The ImGui layer drawn over the game (Present hook), and the mouse and keys while the table is open (the same
// plumbing as SkyrimYacht): input arrives as the game's own events, is queued here and handed to ImGui. While a box
// or frame is being set down, the clicks and the wheel are ours and the rest goes on to the game. The screenshot key
// grabs the frame the game drew (without its HUD).
namespace Overlay
{
	void SetOpen(bool a_open);  // the table opened or closed: the pointer and the keys are ours
	bool IsOpen();

	std::vector<int> TakeKeys();  // DirectInput scan codes pressed while open (render thread)

	// The picture to play with, as a texture with mipmaps (render thread); free it with ReleaseTexture
	void* CreatePictureTexture(int a_w, int a_h, const void* a_rgba);
	void  ReleaseTexture(void* a_srv);
	void* Device();   // ID3D11Device* (the game's), or null before the first frame
	void* Context();  // ID3D11DeviceContext*

	void PlaySoundFile(const char* a_name);  // "snap": Data\SKSE\Plugins\Hearthpuzzle\Sounds\snap.wav

	bool InstallInputSink();
	void OnPresent(IDXGISwapChain* a_swapChain);
	// The table's menu, in the game's UI pass (its PostDisplay): the table drawn there, as the game's menus are
	void OnMenuDisplay();
	bool UsingPad();                       // the controller was the last thing touched: its buttons in the prompts
	void RightStick(float& a_x, float& a_y);  // -1..1
	int  SehFilter(EXCEPTION_POINTERS* a_info, const char* a_where);
}
