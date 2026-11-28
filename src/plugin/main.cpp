// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
// even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
// General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with this program (LICENSE.txt).
// If not, see <https://www.gnu.org/licenses/>.

#include "Art.h"
#include "Config.h"
#include "Menu.h"
#include "Overlay.h"
#include "Place.h"
#include "Puzzles.h"
#include "Table.h"

// One DLL for every version: CommonLibSSE-NG built for SE and AE, every game address taken from Address Library by
// ID, and the plugin declared version-independent, so it loads on 1.5.97 and every 1.6 release, Steam and GOG.
namespace
{
	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= "Hearthpuzzle.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
	}

	// ------------------------------------------------------------------ Present hook (and Present1, as SkyrimPainter)
	using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
	using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
	PresentFn                  g_originalPresent = nullptr;
	Present1Fn                 g_originalPresent1 = nullptr;
	std::atomic<bool>          g_presentDisabled{ false };
	std::atomic<bool>          g_tickDisabled{ false };
	std::atomic<std::uint64_t> g_presents{ 0 };
	thread_local int           t_inPresent = 0;  // Present1 may call Present (or the other way round): once a frame
	IDXGISwapChain*            g_hookedSc = nullptr;

	void SafeOnPresent(IDXGISwapChain* a_sc)
	{
		__try {
			Overlay::OnPresent(a_sc);
		} __except (Overlay::SehFilter(GetExceptionInformation(), "OnPresent")) {
			g_presentDisabled = true;
		}
	}

	void SafeTick()
	{
		__try {
			Place::Tick();
		} __except (Overlay::SehFilter(GetExceptionInformation(), "Tick")) {
			g_tickDisabled = true;
		}
	}

	void OnFrame(IDXGISwapChain* a_sc)
	{
		++g_presents;
		if (!g_tickDisabled) {
			SafeTick();
		}
		if (!g_presentDisabled) {
			SafeOnPresent(a_sc);
		}
	}

	HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* a_sc, UINT a_sync, UINT a_flags)
	{
		if (t_inPresent++ == 0) {
			OnFrame(a_sc);
		}
		const HRESULT hr = g_originalPresent(a_sc, a_sync, a_flags);
		--t_inPresent;
		return hr;
	}

	HRESULT STDMETHODCALLTYPE HookedPresent1(IDXGISwapChain1* a_sc, UINT a_sync, UINT a_flags, const DXGI_PRESENT_PARAMETERS* a_params)
	{
		if (t_inPresent++ == 0) {
			OnFrame(a_sc);
		}
		const HRESULT hr = g_originalPresent1(a_sc, a_sync, a_flags, a_params);
		--t_inPresent;
		return hr;
	}

	bool PatchSlot(void** a_vtable, int a_slot, void* a_hook, void** a_original)
	{
		if (a_vtable[a_slot] == a_hook) {
			return true;
		}
		DWORD old = 0;
		if (!::VirtualProtect(&a_vtable[a_slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) {
			spdlog::error("VirtualProtect failed ({})", ::GetLastError());
			return false;
		}
		*a_original = a_vtable[a_slot];
		a_vtable[a_slot] = a_hook;
		::VirtualProtect(&a_vtable[a_slot], sizeof(void*), old, &old);
		return true;
	}

	bool PatchPresentSlot(IDXGISwapChain* a_sc)
	{
		auto** vtable = *reinterpret_cast<void***>(a_sc);
		if (!PatchSlot(vtable, 8, reinterpret_cast<void*>(&HookedPresent), reinterpret_cast<void**>(&g_originalPresent))) {
			return false;
		}
		IDXGISwapChain1* sc1 = nullptr;
		if (SUCCEEDED(a_sc->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&sc1))) && sc1) {
			auto** vt1 = *reinterpret_cast<void***>(sc1);
			PatchSlot(vt1, 22, reinterpret_cast<void*>(&HookedPresent1), reinterpret_cast<void**>(&g_originalPresent1));
			sc1->Release();
		}
		g_hookedSc = a_sc;
		return true;
	}

	// The game's swap chain (whatever a graphics mod has put there: ENB's, ReShade's, a frame generator's), checked
	// to really be one before anything is done with it
	IDXGISwapChain* GameSwapChain()
	{
		__try {
			auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
			auto* sc = renderer ? reinterpret_cast<IDXGISwapChain*>(renderer->GetRuntimeData().renderWindows[0].swapChain) : nullptr;
			if (!sc) {
				return nullptr;
			}
			IDXGISwapChain* probe = nullptr;
			if (FAILED(sc->QueryInterface(__uuidof(IDXGISwapChain), reinterpret_cast<void**>(&probe))) || !probe) {
				return nullptr;
			}
			probe->Release();
			return sc;
		} __except (Overlay::SehFilter(GetExceptionInformation(), "GameSwapChain")) {
			return nullptr;
		}
	}

	bool InstallPresentHook()
	{
		auto* sc = GameSwapChain();
		if (!sc || !PatchPresentSlot(sc)) {
			return false;
		}
		// another mod may put its own swap chain in later (frame generation, upscalers): if frames stop coming through
		// the hook, the game's swap chain is hooked again
		std::thread([] {
			int tries = 0;
			for (std::uint64_t last = g_presents; tries < 20;) {
				std::this_thread::sleep_for(std::chrono::seconds(3));
				const std::uint64_t now = g_presents;
				if (now != last) {
					last = now;
					continue;
				}
				++tries;
				SKSE::GetTaskInterface()->AddTask([] {
					auto* sc = GameSwapChain();
					if (sc && (sc != g_hookedSc || (*reinterpret_cast<void***>(sc))[8] != reinterpret_cast<void*>(&HookedPresent))) {
						spdlog::info("No frames through the Present hook - hooking the game's swap chain again");
						PatchPresentSlot(sc);
					}
				});
			}
		}).detach();
		return true;
	}

	// ------------------------------------------------------------------ the co-save
	void SaveCb(SKSE::SerializationInterface* a_i) { Puzzles::Save(a_i); }
	void LoadCb(SKSE::SerializationInterface* a_i) { Puzzles::Load(a_i); }
	void RevertCb(SKSE::SerializationInterface* a_i) { Puzzles::Revert(a_i); }

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			Menu::Register();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			if (!Puzzles::Init()) {
				spdlog::error("Some records are missing - is Hearthpuzzle.esp enabled?");
			}
			Table::Register();
			Art::RegisterEvents();
			spdlog::info(InstallPresentHook() ? "Present hook installed" : "Could not install the Present hook - the table will not appear");
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			{
				static bool s_input = false;
				if (!s_input) {
					s_input = true;  // (after every plugin that hooks input at the main menu)
					if (!Overlay::InstallInputSink()) {
						spdlog::error("Could not register for input events");
					}
				}
				Place::Cancel(false);
				Puzzles::OnGameLoaded();
				Table::RepairSound();
				break;
			}
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();
	const auto ver = REL::Module::get().version();
	spdlog::info("Hearthpuzzle {} loaded - game {} ({})", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."sv), ver.string("."sv),
		REL::Module::IsAE() ? "AE" : "SE");
	SKSE::AllocTrampoline(64);
	Config::Load();
	if (auto* ser = SKSE::GetSerializationInterface()) {
		ser->SetUniqueID('HPZL');
		ser->SetSaveCallback(SaveCb);
		ser->SetLoadCallback(LoadCb);
		ser->SetRevertCallback(RevertCb);
	}
	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		spdlog::error("Could not register with the SKSE messaging interface");
		return false;
	}
	return true;
}
