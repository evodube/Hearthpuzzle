// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt). The input and ImGui plumbing is SkyrimYacht's (same author).
#include "Overlay.h"

#include "Art.h"
#include "Config.h"
#include "Dds.h"
#include "Lang.h"
#include "Pictures.h"
#include "Place.h"
#include "Table.h"
#include "Music.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <mmsystem.h>

namespace fs = std::filesystem;

namespace Overlay
{
	namespace
	{
		constexpr std::uint32_t kEsc = 0x01, kUp = 0xC8, kDown = 0xD0, kLeft = 0xCB, kRight = 0xCD, kLShift = 0x2A, kRShift = 0x36;

		struct InputMsg
		{
			enum class Kind
			{
				MouseMove,
				MouseButton,
				Wheel
			} kind;
			float x = 0.0f, y = 0.0f;
			int   button = 0;
			bool  down = false;
		};
		std::mutex            g_inputMtx;
		std::vector<InputMsg> g_input;  // for ImGui (drained in Present)
		std::vector<int>      g_keys;

		std::atomic<bool>  g_open{ false };
		std::atomic<bool>  g_inputDisabled{ false };
		std::atomic<bool>  g_shift{ false };
		// a controller: the left stick moves the pointer (the right one turns the table, or finely moves the pointer
		// where there's no table), A is the left button, X / LT the right
		std::atomic<float> g_stickL[2]{}, g_stickR[2]{};
		std::atomic<bool>  g_padHeld{ false };       // A / RT: the left button, held on the pad
		std::atomic<bool>  g_padRightHeld{ false };  // X / LT: the right one
		std::atomic<bool>  g_usingPad{ false };  // the last thing touched was the controller (the prompts show its buttons)
		// the table drawn in the game's own UI pass this frame (its menu's PostDisplay): Present leaves it be
		std::atomic<bool>  g_drewInMenu{ false };
		std::atomic<std::uint64_t> g_menuDraws{ 0 };
		std::atomic<float> g_mx{ 0.0f }, g_my{ 0.0f };
		std::atomic<float> g_screenW{ 1920.0f }, g_screenH{ 1080.0f };
		std::atomic<bool>  g_center{ true };

		bool                                  g_imguiReady = false;
		bool                                  g_imguiFailed = false;
		IDXGISwapChain*                       g_sc = nullptr;
		ID3D11Device*                         g_dev = nullptr;
		ID3D11DeviceContext*                  g_ctx = nullptr;
		std::chrono::steady_clock::time_point g_lastFrame{};

		// the screenshot: the HUD hidden, a few frames waited, the frame grabbed at Present
		std::atomic<int> g_shotFrames{ 0 };
		std::atomic<bool> g_shotBusy{ false };
		bool             g_shotHidHud = false;  // (main thread)
		std::string      g_shotPlace;           // where it was taken (set on the main thread before the grab)

		void Push(const InputMsg& a_m)
		{
			std::lock_guard lk(g_inputMtx);
			if (g_input.size() < 1024) {
				g_input.push_back(a_m);
			}
		}

		bool OtherMenuOpen()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return true;
			}
			if (ui->GameIsPaused()) {
				return true;
			}
			for (const auto& menu : ui->menuStack) {
				if (menu && (menu->PausesGame() || menu->UsesCursor() || menu->Modal())) {
					return true;
				}
			}
			return false;
		}

		// ------------------------------------------------------------------ screenshots
		std::string Sanitize(std::string a_s)
		{
			for (auto& c : a_s) {
				if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
					c = ' ';
				}
			}
			while (!a_s.empty() && (a_s.back() == ' ' || a_s.back() == '.')) {
				a_s.pop_back();
			}
			return a_s.empty() ? "Skyrim" : a_s;
		}

		void RequestScreenshot()
		{
			if (g_shotBusy.exchange(true)) {
				return;
			}
			SKSE::GetTaskInterface()->AddTask([] {
				// where you are: the location's name, or the cell's
				std::string where;
				if (auto* player = RE::PlayerCharacter::GetSingleton()) {
					if (auto* loc = player->GetCurrentLocation(); loc && loc->GetFullName() && *loc->GetFullName()) {
						where = loc->GetFullName();
					} else if (auto* cell = player->GetParentCell(); cell && cell->GetFullName() && *cell->GetFullName()) {
						where = cell->GetFullName();
					}
				}
				g_shotPlace = Sanitize(where.empty() ? "Skyrim" : where);
				auto* ui = RE::UI::GetSingleton();
				g_shotHidHud = ui && ui->IsShowingMenus();
				if (g_shotHidHud) {
					ui->ShowMenus(false);
				}
				g_shotFrames = 3;  // (the HUD gone from what's drawn)
			});
		}

		void ShotDone()
		{
			SKSE::GetTaskInterface()->AddTask([] {
				if (g_shotHidHud) {
					if (auto* ui = RE::UI::GetSingleton()) {
						ui->ShowMenus(true);
					}
					g_shotHidHud = false;
				}
				g_shotBusy = false;
			});
		}

		float Half(std::uint16_t a_h)
		{
			const std::uint32_t s = (a_h >> 15) & 1, e = (a_h >> 10) & 0x1F, m = a_h & 0x3FF;
			float               v = 0.0f;
			if (e == 0) {
				v = std::ldexp(static_cast<float>(m), -24);
			} else if (e == 31) {
				v = m ? 0.0f : 65504.0f;
			} else {
				v = std::ldexp(static_cast<float>(m | 0x400), static_cast<int>(e) - 25);
			}
			return s ? -v : v;
		}

		// The back buffer as RGBA8 (render thread); empty if its format isn't one we read
		bool Grab(IDXGISwapChain* a_sc, std::vector<std::uint8_t>& a_out, int& a_w, int& a_h)
		{
			ID3D11Texture2D* back = nullptr;
			if (FAILED(a_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) {
				return false;
			}
			D3D11_TEXTURE2D_DESC bd{};
			back->GetDesc(&bd);
			DXGI_FORMAT typed = bd.Format;
			switch (bd.Format) {
			case DXGI_FORMAT_R8G8B8A8_TYPELESS: typed = DXGI_FORMAT_R8G8B8A8_UNORM; break;
			case DXGI_FORMAT_B8G8R8A8_TYPELESS: typed = DXGI_FORMAT_B8G8R8A8_UNORM; break;
			case DXGI_FORMAT_R10G10B10A2_TYPELESS: typed = DXGI_FORMAT_R10G10B10A2_UNORM; break;
			case DXGI_FORMAT_R16G16B16A16_TYPELESS: typed = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
			default: break;
			}
			ID3D11Texture2D* src = back;
			ID3D11Texture2D* resolved = nullptr;
			if (bd.SampleDesc.Count > 1) {
				D3D11_TEXTURE2D_DESC rd = bd;
				rd.SampleDesc = { 1, 0 };
				rd.BindFlags = 0;
				rd.MiscFlags = 0;
				rd.Format = typed;
				if (FAILED(g_dev->CreateTexture2D(&rd, nullptr, &resolved)) || !resolved) {
					back->Release();
					return false;
				}
				g_ctx->ResolveSubresource(resolved, 0, back, 0, typed);
				src = resolved;
			}
			D3D11_TEXTURE2D_DESC sd = bd;
			sd.SampleDesc = { 1, 0 };
			sd.Usage = D3D11_USAGE_STAGING;
			sd.BindFlags = 0;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			sd.MiscFlags = 0;
			sd.MipLevels = 1;
			sd.ArraySize = 1;
			if (resolved) {
				sd.Format = typed;
			}
			ID3D11Texture2D* staging = nullptr;
			bool             ok = false;
			if (SUCCEEDED(g_dev->CreateTexture2D(&sd, nullptr, &staging)) && staging) {
				g_ctx->CopyResource(staging, src);
				D3D11_MAPPED_SUBRESOURCE map{};
				if (SUCCEEDED(g_ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
					a_w = static_cast<int>(bd.Width);
					a_h = static_cast<int>(bd.Height);
					a_out.resize(static_cast<std::size_t>(a_w) * a_h * 4);
					ok = true;
					for (int y = 0; y < a_h && ok; ++y) {
						const auto* row = static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch;
						auto*       out = &a_out[static_cast<std::size_t>(y) * a_w * 4];
						for (int x = 0; x < a_w; ++x, out += 4) {
							switch (typed) {
							case DXGI_FORMAT_R8G8B8A8_UNORM:
							case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
								out[0] = row[x * 4], out[1] = row[x * 4 + 1], out[2] = row[x * 4 + 2];
								break;
							case DXGI_FORMAT_B8G8R8A8_UNORM:
							case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
							case DXGI_FORMAT_B8G8R8X8_UNORM:
								out[0] = row[x * 4 + 2], out[1] = row[x * 4 + 1], out[2] = row[x * 4];
								break;
							case DXGI_FORMAT_R10G10B10A2_UNORM:
								{
									std::uint32_t v = 0;
									std::memcpy(&v, row + x * 4, 4);
									out[0] = static_cast<std::uint8_t>((v & 0x3FF) >> 2);
									out[1] = static_cast<std::uint8_t>(((v >> 10) & 0x3FF) >> 2);
									out[2] = static_cast<std::uint8_t>(((v >> 20) & 0x3FF) >> 2);
									break;
								}
							case DXGI_FORMAT_R16G16B16A16_FLOAT:
								{
									std::uint16_t h[4]{};
									std::memcpy(h, row + x * 8, 8);
									for (int c = 0; c < 3; ++c) {
										const float lin = std::clamp(Half(h[c]), 0.0f, 1.0f);
										out[c] = static_cast<std::uint8_t>(std::pow(lin, 1.0f / 2.2f) * 255.0f + 0.5f);
									}
									break;
								}
							default:
								ok = false;
								break;
							}
							out[3] = 255;
						}
					}
					g_ctx->Unmap(staging, 0);
				}
				staging->Release();
			}
			if (!ok) {
				spdlog::error("Screenshot: the back buffer's format ({}) can't be read", static_cast<int>(bd.Format));
			}
			if (resolved) {
				resolved->Release();
			}
			back->Release();
			return ok;
		}

		void TakeShot(IDXGISwapChain* a_sc)
		{
			std::vector<std::uint8_t> px;
			int                       w = 0, h = 0;
			const bool                ok = Grab(a_sc, px, w, h);
			ShotDone();
			if (!ok) {
				Art::Notify(Lang::T("$HP_ShotNotTaken"));
				return;
			}
			std::thread([px = std::move(px), w, h, where = g_shotPlace] {
				SYSTEMTIME st{};
				::GetLocalTime(&st);
				const auto name = fmt::format("{} ({:04}-{:02}-{:02} {:02}.{:02}.{:02}).png", where, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
				const auto path = Pictures::ScreenshotFolder() / Art::FromUtf8(name);
				std::string err;
				if (Dds::WritePng(path, px.data(), w, h, err)) {
					spdlog::info("Screenshot {}x{} saved: {}", w, h, Art::ToUtf8(path));
					Art::Notify(Lang::F("$HP_ScreenshotKept", { where }));
				} else {
					spdlog::error("Screenshot couldn't be saved to {}: {}", Art::ToUtf8(path), err);
					Art::Notify(Lang::T("$HP_ShotNotSaved"));
				}
			}).detach();
		}

		// ------------------------------------------------------------------ input
		// What the hook keeps from the game this frame (set while reading the input)
		bool Swallow(RE::InputEvent* a_e)
		{
			if (g_open) {
				return true;
			}
			if (!Place::IsPlacing()) {
				return false;
			}
			auto* btn = a_e->AsButtonEvent();
			if (!btn) {
				return false;
			}
			const auto code = btn->GetIDCode();
			const int  resize = Config::Get().resizeWith;
			const bool frame = Place::IsPlacingFrame();
			if (a_e->GetDevice() == RE::INPUT_DEVICE::kMouse) {
				using MouseKey = RE::BSWin32MouseDevice::Key;
				if (code == MouseKey::kWheelUp || code == MouseKey::kWheelDown) {
					return !(frame && resize == 1 && !g_shift);  // (Left / Right only: the wheel zooms the camera)
				}
				return true;  // the buttons (the mouse's movement isn't a button: the camera still turns)
			}
			if (a_e->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
				if (code == kLeft || code == kRight) {
					return !(frame && resize == 2 && !g_shift);
				}
				return code == kEsc || code == kUp || code == kDown;
			}
			return false;
		}

		void HandlePlacing(RE::InputEvent* a_e)
		{
			auto* btn = a_e->AsButtonEvent();
			if (!btn || !btn->IsDown()) {
				return;
			}
			const auto code = btn->GetIDCode();
			const int  resize = Config::Get().resizeWith;
			const bool frame = Place::IsPlacingFrame();
			// a frame, as Hearthframe hangs one: the wheel / Left, Right size it, Shift with them picks the frame
			auto step = [&](int a_dir, bool a_allowed) {
				if (frame && g_shift) {
					Place::CycleFrame(a_dir);
				} else if (!frame || a_allowed) {
					Place::Wheel(a_dir, g_shift.load());
				}
			};
			if (a_e->GetDevice() == RE::INPUT_DEVICE::kMouse) {
				using MouseKey = RE::BSWin32MouseDevice::Key;
				if (code == MouseKey::kWheelUp || code == MouseKey::kWheelDown) {
					step(code == MouseKey::kWheelUp ? 1 : -1, resize != 1);
				} else if (code == 0) {
					Place::RequestPlace();
				} else if (code == 1) {
					Place::Cancel(true);
				}
			} else if (a_e->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
				if (code == kEsc) {
					Place::Cancel(true);
				} else if (code == kUp || code == kDown) {
					Place::Nudge((code == kUp ? -1 : 1) * (g_shift ? 8 : 1));
				} else if (code == kLeft || code == kRight) {
					step(code == kRight ? 1 : -1, resize != 2);
				}
			} else if (a_e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
				using Pad = RE::BSWin32GamepadDevice::Key;
				if (code == Pad::kRightTrigger) {
					Place::RequestPlace();
				} else if (code == Pad::kB) {
					Place::Cancel(true);
				} else if (code == Pad::kLeftShoulder || code == Pad::kRightShoulder) {
					Place::Wheel(code == Pad::kRightShoulder ? 1 : -1, false);
				} else if (code == Pad::kLeft || code == Pad::kRight) {
					Place::CycleFrame(code == Pad::kRight ? 1 : -1);
				} else if (code == Pad::kUp || code == Pad::kDown) {
					Place::Nudge(code == Pad::kUp ? -1 : 1);
				}
			}
		}

		void HandleInput(RE::InputEvent* const* a_event)
		{
			if (!a_event) {
				return;
			}
			for (auto* e = *a_event; e; e = e->next) {
				// the controller or the mouse and keys: whichever was touched last (the prompts show its buttons)
				if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kMouseMove) {
					if (auto* mm = static_cast<RE::MouseMoveEvent*>(e); std::abs(mm->mouseInputX) + std::abs(mm->mouseInputY) > 2) {
						g_usingPad = false;
					}
				}
				if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
					if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kThumbstick) {
						g_usingPad = true;
					} else if (auto* ts = static_cast<RE::ThumbstickEvent*>(e); std::abs(ts->xValue) > 0.3f || std::abs(ts->yValue) > 0.3f) {
						g_usingPad = true;
					}
				} else if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kButton) {
					g_usingPad = false;
				}
				if (auto* b = e->AsButtonEvent(); b && e->GetDevice() == RE::INPUT_DEVICE::kKeyboard && (b->GetIDCode() == kLShift || b->GetIDCode() == kRShift)) {
					g_shift = b->IsPressed();
				}
				if (!g_open) {
					if (Place::IsPlacing()) {
						if (!OtherMenuOpen()) {
							HandlePlacing(e);
						}
						continue;
					}
					// the screenshot key, while playing
					auto* b = e->AsButtonEvent();
					const int key = Config::Get().screenshotKey;
					if (b && b->IsDown() && key > 0 && e->GetDevice() == RE::INPUT_DEVICE::kKeyboard && static_cast<int>(b->GetIDCode()) == key) {
						// (said in the log either way: if a screenshot isn't taken, why)
						if (OtherMenuOpen()) {
							spdlog::info("Screenshot key pressed with a menu open: no screenshot");
						} else {
							spdlog::info("Screenshot key pressed");
							RequestScreenshot();
						}
					}
					continue;
				}
				if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kMouseMove) {
					auto*       mm = static_cast<RE::MouseMoveEvent*>(e);
					const float s = Config::Get().mouseSpeed;
					// the pointer itself lives here, so the table and ImGui agree on where it is
					g_mx = std::clamp(g_mx.load() + mm->mouseInputX * s, 0.0f, g_screenW.load() - 1.0f);
					g_my = std::clamp(g_my.load() + mm->mouseInputY * s, 0.0f, g_screenH.load() - 1.0f);
					Push({ InputMsg::Kind::MouseMove, g_mx.load(), g_my.load() });
					continue;
				}
				if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
					auto* ts = static_cast<RE::ThumbstickEvent*>(e);
					auto& st = ts->IsLeft() ? g_stickL : g_stickR;
					st[0] = ts->xValue;
					st[1] = ts->yValue;
					continue;
				}
				auto* btn = e->AsButtonEvent();
				if (!btn) {
					continue;
				}
				const auto code = btn->GetIDCode();
				const bool down = btn->IsDown();
				const bool up = btn->IsUp();
				if (!down && !up) {
					continue;
				}
				if (e->GetDevice() == RE::INPUT_DEVICE::kMouse) {
					using MouseKey = RE::BSWin32MouseDevice::Key;
					if (code == MouseKey::kWheelUp || code == MouseKey::kWheelDown) {
						if (down) {
							Push({ InputMsg::Kind::Wheel, 0.0f, code == MouseKey::kWheelUp ? 1.0f : -1.0f });
						}
					} else if (code <= 2) {
						Push({ InputMsg::Kind::MouseButton, g_mx.load(), g_my.load(), static_cast<int>(code), down });
					}
				} else if (e->GetDevice() == RE::INPUT_DEVICE::kKeyboard && down) {
					std::lock_guard lk(g_inputMtx);
					g_keys.push_back(static_cast<int>(code));
				} else if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
					using Pad = RE::BSWin32GamepadDevice::Key;
					if (code == Pad::kA || code == Pad::kRightTrigger) {  // the left mouse button
						g_padHeld = down;
						Push({ InputMsg::Kind::MouseButton, g_mx.load(), g_my.load(), 0, down });
					} else if (code == Pad::kX || code == Pad::kLeftTrigger) {  // the right one (moves the table)
						g_padRightHeld = down;
						Push({ InputMsg::Kind::MouseButton, g_mx.load(), g_my.load(), 1, down });
					} else if (code == Pad::kLeftShoulder || code == Pad::kRightShoulder) {
						if (down) {
							Push({ InputMsg::Kind::Wheel, 0.0f, code == Pad::kRightShoulder ? 1.0f : -1.0f });
						}
					} else if (down) {
						// the table's keys on the pad (Table.cpp: the same scan codes as the keyboard's)
						int key = 0;
						if (code == Pad::kB) {
							key = kEsc;
						} else if (code == Pad::kStart) {
							key = 0x1C;  // Enter: frame it, hang it
						} else if (code == Pad::kY) {
							key = 0x39;  // Space: the picture
						} else if (code == Pad::kBack) {
							key = 0x12;  // E: the edges
						} else if (code == Pad::kUp) {
							key = 0xC8;  // Up: reset the view (a frame menu: larger)
						} else if (code == Pad::kDown) {
							key = 0xD0;  // Down: straight down (a frame menu: smaller)
						} else if (code == Pad::kLeft) {
							key = 0xCB;  // Left, Right: the frame
						} else if (code == Pad::kRight) {
							key = 0xCD;
						} else if (code == Pad::kLeftThumb) {
							key = 0x20;  // D: the difficulty
						} else if (code == Pad::kRightThumb) {
							key = 0x30;  // B: the cloth under it
						}
						if (key) {
							std::lock_guard lk(g_inputMtx);
							g_keys.push_back(key);
						}
					}
				}
				if (Config::Get().logInput) {
					spdlog::info("[input] device {} code {:X} {}", static_cast<int>(e->GetDevice()), code, down ? "down" : "up");
				}
			}
		}

		void SafeHandleInput(RE::InputEvent* const* a_event)
		{
			__try {
				HandleInput(a_event);
			} __except (SehFilter(GetExceptionInformation(), "HandleInput")) {
				g_inputDisabled = true;
			}
		}

		// Hook on the call that hands each frame's input to the game and every other mod: while the table is open
		// nothing gets through; while something is being set down, the clicks and the wheel don't
		using DispatchFn = void (*)(RE::BSTEventSource<RE::InputEvent*>*, RE::InputEvent* const*);
		DispatchFn g_origDispatch = nullptr;

		std::atomic<std::int64_t> g_hookInputAt{ 0 };
		std::int64_t              NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		void DispatchHook(RE::BSTEventSource<RE::InputEvent*>* a_dispatcher, RE::InputEvent* const* a_events)
		{
			static auto* s_mgr = static_cast<RE::BSTEventSource<RE::InputEvent*>*>(RE::BSInputDeviceManager::GetSingleton());
			if (a_dispatcher != s_mgr) {
				g_origDispatch(a_dispatcher, a_events);
				return;
			}
			if (a_events && *a_events) {
				g_hookInputAt = NowMs();
			}
			if (!g_inputDisabled) {
				SafeHandleInput(a_events);
			}
			if (g_open || Place::IsPlacing()) {
				// what's left for the game, relinked for the call and put back as it was
				std::array<std::pair<RE::InputEvent*, RE::InputEvent*>, 32> saved{};
				std::size_t                                                 n = 0;
				RE::InputEvent*                                             first = nullptr;
				RE::InputEvent*                                             last = nullptr;
				for (auto* e = a_events ? *a_events : nullptr; e && n < saved.size(); e = e->next) {
					saved[n++] = { e, e->next };
				}
				for (std::size_t i = 0; i < n; ++i) {
					auto* e = saved[i].first;
					if (!Swallow(e)) {
						(last ? last->next : first) = e;
						last = e;
					}
				}
				if (last) {
					last->next = nullptr;
				}
				static RE::InputEvent* s_list[1] = { nullptr };
				s_list[0] = first;
				g_origDispatch(a_dispatcher, s_list);
				for (std::size_t i = 0; i < n; ++i) {
					saved[i].first->next = saved[i].second;
				}
				return;
			}
			g_origDispatch(a_dispatcher, a_events);
		}

		bool InstallDispatchHook()
		{
			// BSInputDeviceManager: the call that sends the input events inside the input polling (SE 67315, AE 68617).
			// It's 0x7B in on SE and AE (0x81 on VR); 0x81 is tried after it in case a version has it there. Only a
			// call (E8) is hooked: anything else and input is read through an event sink instead.
			const std::uintptr_t func = REL::Relocation<std::uintptr_t>{ REL::RelocationID(67315, 68617) }.address();
			for (const std::uintptr_t off : { 0x7Bu, 0x81u }) {
				const auto* op = reinterpret_cast<const std::uint8_t*>(func + off);
				if (*op != 0xE8) {
					spdlog::info("Input hook: no call at +{:X} ({:02X})", off, *op);
					continue;
				}
				g_origDispatch = reinterpret_cast<DispatchFn>(SKSE::GetTrampoline().write_call<5>(func + off, &DispatchHook));
				if (g_origDispatch) {
					spdlog::info("Input hook installed (+{:X})", off);
					return true;
				}
			}
			spdlog::warn("Input hook: no call where it was expected");
			return false;
		}

		bool SafeInstallDispatchHook()
		{
			__try {
				return InstallDispatchHook();
			} __except (SehFilter(GetExceptionInformation(), "InstallDispatchHook")) {
				return false;
			}
		}

		class InputSink final : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				// the hook reads the input when it works; this is the fallback
				if (!g_inputDisabled && NowMs() - g_hookInputAt.load() > 500) {
					SafeHandleInput(a_event);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void DrainInput()
		{
			std::vector<InputMsg> msgs;
			{
				std::lock_guard lk(g_inputMtx);
				msgs.swap(g_input);
			}
			auto& io = ImGui::GetIO();
			for (const auto& m : msgs) {
				switch (m.kind) {
				case InputMsg::Kind::MouseMove:
					io.AddMousePosEvent(m.x, m.y);
					break;
				case InputMsg::Kind::MouseButton:
					io.AddMousePosEvent(m.x, m.y);
					io.AddMouseButtonEvent(m.button, m.down);
					break;
				case InputMsg::Kind::Wheel:
					io.AddMouseWheelEvent(0.0f, m.y);
					break;
				default:
					break;
				}
			}
			io.AddKeyEvent(ImGuiMod_Shift, g_shift.load());
			io.AddKeyEvent(ImGuiMod_Ctrl, (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
			// a release the game never saw (alt-tab, the Steam overlay): let go
			static constexpr int kVk[3] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };
			for (int b = 0; b < 3; ++b) {
				if (io.MouseDown[b] && !(b == 0 && g_padHeld) && !(b == 1 && g_padRightHeld) && (::GetAsyncKeyState(kVk[b]) & 0x8000) == 0) {
					io.AddMouseButtonEvent(b, false);
				}
			}
		}

		bool InitImGui()
		{
			IMGUI_CHECKVERSION();
			ImGui::CreateContext();
			auto& io = ImGui::GetIO();
			io.IniFilename = nullptr;
			io.LogFilename = nullptr;
			io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
			io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
			Table::SetupUi(g_screenH.load());
			return ImGui_ImplDX11_Init(g_dev, g_ctx);
		}

		// While something is being set down: what it is and the keys, at the bottom of the screen (no input)
		void DrawHint() { Table::DrawPlaceHint(); }
	}

	void* CreatePictureTexture(int a_w, int a_h, const void* a_rgba)
	{
		if (!g_dev || !g_ctx || a_w <= 0 || a_h <= 0 || a_w > 16384 || a_h > 16384 || !a_rgba) {
			return nullptr;
		}
		D3D11_TEXTURE2D_DESC td{};
		td.Width = static_cast<UINT>(a_w);
		td.Height = static_cast<UINT>(a_h);
		td.MipLevels = 0;  // the full chain, made below
		td.ArraySize = 1;
		td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
		td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
		ID3D11Texture2D* tex = nullptr;
		if (FAILED(g_dev->CreateTexture2D(&td, nullptr, &tex)) || !tex) {
			return nullptr;
		}
		g_ctx->UpdateSubresource(tex, 0, nullptr, a_rgba, static_cast<UINT>(a_w * 4), 0);
		ID3D11ShaderResourceView* srv = nullptr;
		g_dev->CreateShaderResourceView(tex, nullptr, &srv);
		tex->Release();
		if (srv) {
			g_ctx->GenerateMips(srv);
		}
		return srv;
	}

	void* Device() { return g_dev; }
	void* Context() { return g_ctx; }

	void ReleaseTexture(void* a_srv)
	{
		if (a_srv) {
			static_cast<ID3D11ShaderResourceView*>(a_srv)->Release();
		}
	}

	void PlaySoundFile(const char* a_name)
	{
		static const fs::path s_dir = [] {
			std::error_code ec;
			return fs::absolute(fs::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\Sounds"), ec);
		}();
		// read once and scaled to fSoundVolume, played from memory (PlaySound has no volume of its own)
		static std::mutex                                      s_mtx;
		static std::map<std::string, std::vector<std::uint8_t>> s_wavs;
		const float                                            vol = Config::Get().soundVolume;
		if (vol <= 0.0f) {
			return;
		}
		std::lock_guard lk(s_mtx);
		auto            it = s_wavs.find(a_name);
		if (it == s_wavs.end()) {
			std::vector<std::uint8_t> wav;
			if (std::ifstream f(s_dir / (std::string(a_name) + ".wav"), std::ios::binary); f) {
				wav.assign(std::istreambuf_iterator<char>(f), {});
			}
			// a plain 16-bit PCM file (ours): find "data" and scale the samples
			for (std::size_t i = 12; i + 8 <= wav.size();) {
				std::uint32_t len = 0;
				std::memcpy(&len, &wav[i + 4], 4);
				if (std::memcmp(&wav[i], "data", 4) == 0) {
					const std::size_t end = (std::min)(wav.size(), i + 8 + len);
					for (std::size_t k = i + 8; k + 1 < end; k += 2) {
						std::int16_t v = 0;
						std::memcpy(&v, &wav[k], 2);
						v = static_cast<std::int16_t>(std::clamp(static_cast<int>(v * vol), -32768, 32767));
						std::memcpy(&wav[k], &v, 2);
					}
					break;
				}
				i += 8 + len + (len & 1);
			}
			it = s_wavs.emplace(a_name, std::move(wav)).first;
		}
		if (!it->second.empty()) {
			// (the buffer lives on in the map, as SND_MEMORY | SND_ASYNC needs)
			::PlaySoundW(reinterpret_cast<LPCWSTR>(it->second.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
		}
	}

	void SetOpen(bool a_open)
	{
		if (g_open == a_open) {
			return;
		}
		g_open = a_open;
		{
			std::lock_guard lk(g_inputMtx);
			g_input.clear();
			g_keys.clear();
		}
		// (a stick or a trigger left where it was last time isn't still pushed)
		for (auto* st : { &g_stickL, &g_stickR }) {
			(*st)[0] = 0.0f;
			(*st)[1] = 0.0f;
		}
		g_padHeld = false;
		g_padRightHeld = false;
		if (a_open) {
			g_center = true;
		}
	}

	bool IsOpen() { return g_open.load(); }

	std::vector<int> TakeKeys()
	{
		std::lock_guard  lk(g_inputMtx);
		std::vector<int> out;
		out.swap(g_keys);
		return out;
	}

	int SehFilter(EXCEPTION_POINTERS* a_info, const char* a_where)
	{
		const auto* rec = a_info ? a_info->ExceptionRecord : nullptr;
		const auto  addr = rec ? reinterpret_cast<std::uintptr_t>(rec->ExceptionAddress) : 0;
		HMODULE     mod = nullptr;
		wchar_t     modPath[MAX_PATH]{};
		if (addr && ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
						reinterpret_cast<LPCWSTR>(addr), &mod)) {
			::GetModuleFileNameW(mod, modPath, MAX_PATH);
		}
		const auto offset = mod ? addr - reinterpret_cast<std::uintptr_t>(mod) : addr;
		spdlog::critical("CRASH CAUGHT in {}: exception 0x{:08X} at {}+0x{:X} - this part is now switched off so the game keeps running",
			a_where, rec ? static_cast<std::uint32_t>(rec->ExceptionCode) : 0u, Art::ToUtf8(fs::path(modPath).filename()), offset);
		return EXCEPTION_EXECUTE_HANDLER;
	}

	bool InstallInputSink()
	{
		if (SafeInstallDispatchHook()) {
			spdlog::info("Input hook installed: the game gets no input while the table is open");
		} else {
			spdlog::warn("Input hook not installed: reading input through an event sink (the game will see clicks while setting things down)");
		}
		static InputSink sink;
		auto*            mgr = RE::BSInputDeviceManager::GetSingleton();
		if (!mgr) {
			return false;
		}
		mgr->AddEventSink<RE::InputEvent*>(&sink);
		return true;
	}

	namespace
	{
		bool EnsureImGui()
		{
			if (!g_imguiReady && !g_imguiFailed) {
				if (!InitImGui() || !ImGui_ImplDX11_CreateDeviceObjects()) {
					g_imguiFailed = true;
					spdlog::error("ImGui failed to initialise");
					return false;
				}
				g_imguiReady = true;
			}
			return !g_imguiFailed;
		}

		// One frame of the table (or the hint while placing), drawn into the render target bound now, a_w x a_h
		void DrawFrame(float a_w, float a_h)
		{
			g_screenW = a_w;
			g_screenH = a_h;
			auto& io = ImGui::GetIO();
			io.DisplaySize = ImVec2(a_w, a_h);
			const auto  now = std::chrono::steady_clock::now();
			const float dt = g_lastFrame.time_since_epoch().count() ? std::chrono::duration<float>(now - g_lastFrame).count() : 1.0f / 60.0f;
			g_lastFrame = now;
			io.DeltaTime = std::clamp(dt, 1.0f / 1000.0f, 0.5f);
			if (g_open && g_center.exchange(false)) {
				g_mx = io.DisplaySize.x * 0.5f;
				g_my = io.DisplaySize.y * 0.5f;
				io.AddMousePosEvent(g_mx.load(), g_my.load());
			}
			// the sticks move the pointer: faster the further they're pushed (the right one turns the table instead,
			// when there's one to turn)
			if (g_open) {
				const float k = 1500.0f * (io.DisplaySize.y / 1080.0f) * Config::Get().mouseSpeed * io.DeltaTime;
				const bool  camera = Table::RightStickIsCamera();
				float       dx = 0.0f, dy = 0.0f;
				for (auto* st : { &g_stickL, &g_stickR }) {
					if (st == &g_stickR && camera) {
						continue;
					}
					const float x = (*st)[0], y = (*st)[1], m = std::sqrt(x * x + y * y);
					if (m > 0.15f) {
						const float g = (m - 0.15f) / 0.85f * (st == &g_stickL ? 1.0f : 0.3f);
						dx += x / m * g * g * k * 1.4f;
						dy -= y / m * g * g * k * 1.4f;
					}
				}
				if (dx != 0.0f || dy != 0.0f) {
					g_mx = std::clamp(g_mx.load() + dx, 0.0f, io.DisplaySize.x - 1.0f);
					g_my = std::clamp(g_my.load() + dy, 0.0f, io.DisplaySize.y - 1.0f);
					Push({ InputMsg::Kind::MouseMove, g_mx.load(), g_my.load() });
				}
			}
			DrainInput();
			io.MouseDrawCursor = g_open.load();

			// new letters to show (a title in a script not in the fonts yet): the fonts built again, between frames
			if (Table::TakeFontRebuild()) {
				ImGui_ImplDX11_InvalidateDeviceObjects();
				io.Fonts->Clear();
				Table::SetupUi(a_h);
				ImGui_ImplDX11_CreateDeviceObjects();
			}

			ImGui_ImplDX11_NewFrame();
			ImGui::NewFrame();
			if (g_open) {
				Table::DrawUi();
			} else {
				DrawHint();
			}
			ImGui::Render();
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		}

		// a render target's size
		bool TargetSize(ID3D11RenderTargetView* a_rtv, float& a_w, float& a_h)
		{
			ID3D11Resource* res = nullptr;
			a_rtv->GetResource(&res);
			if (!res) {
				return false;
			}
			ID3D11Texture2D* tex = nullptr;
			const bool       ok = SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) && tex;
			res->Release();
			if (!ok) {
				return false;
			}
			D3D11_TEXTURE2D_DESC td{};
			tex->GetDesc(&td);
			tex->Release();
			a_w = static_cast<float>(td.Width);
			a_h = static_cast<float>(td.Height);
			return td.Width > 0 && td.Height > 0;
		}
	}

	// The table drawn where the game draws its own menus (its menu's PostDisplay, in the UI pass). Post-processing
	// (ENB, Community Shaders), upscalers and frame generation all leave the game's menus out of what they do to the
	// picture, and so this too; and it doesn't depend on which swap chain gets presented. Present draws it only if
	// this hasn't (no device yet, nothing bound, or the game didn't ask).
	void OnMenuDisplay()
	{
		if (!g_open || !g_dev || !g_ctx || g_shotFrames.load() > 0 || !EnsureImGui()) {
			return;
		}
		ID3D11RenderTargetView* rtv = nullptr;
		ID3D11DepthStencilView* dsv = nullptr;
		g_ctx->OMGetRenderTargets(1, &rtv, &dsv);
		float w = 0.0f, h = 0.0f;
		if (rtv && TargetSize(rtv, w, h) && w >= 640.0f && h >= 360.0f) {
			g_ctx->OMSetRenderTargets(1, &rtv, nullptr);  // (no depth: the UI's)
			DrawFrame(w, h);
			g_ctx->OMSetRenderTargets(1, &rtv, dsv);
			g_drewInMenu = true;
			if (g_menuDraws.fetch_add(1) == 0) {
				spdlog::info("The table is drawn in the game's UI pass ({}x{})", w, h);
			}
		}
		if (rtv) {
			rtv->Release();
		}
		if (dsv) {
			dsv->Release();
		}
	}

	bool UsingPad() { return g_usingPad.load(); }

	void RightStick(float& a_x, float& a_y)
	{
		a_x = g_stickR[0];
		a_y = g_stickR[1];
	}

	void OnPresent(IDXGISwapChain* sc)
	{
		if (!g_sc) {
			DXGI_SWAP_CHAIN_DESC desc{};
			if (FAILED(sc->GetDesc(&desc)) || !desc.OutputWindow) {
				return;
			}
			if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&g_dev))) || !g_dev) {
				return;
			}
			g_dev->GetImmediateContext(&g_ctx);
			g_sc = sc;
			g_screenW = static_cast<float>(desc.BufferDesc.Width);
			g_screenH = static_cast<float>(desc.BufferDesc.Height);
			spdlog::info("Attached to the game's swap chain ({}x{})", desc.BufferDesc.Width, desc.BufferDesc.Height);
		}
		if (sc != g_sc) {
			return;
		}
		Table::Housekeeping();
		Music::Tick();
		// a screenshot waiting for the HUD to be gone
		if (const int left = g_shotFrames.load(); left > 0) {
			if (g_shotFrames.fetch_sub(1) == 1) {
				TakeShot(sc);
			}
			return;
		}
		if (g_drewInMenu.exchange(false) && g_open) {
			return;  // (drawn in the UI pass this frame)
		}
		const bool hud = !g_open && Place::IsPlacing();
		if (!g_open && !hud) {
			return;
		}
		if (!EnsureImGui()) {
			return;
		}
		if (g_open && g_menuDraws.load() > 0) {
			static bool s_said = false;
			if (!s_said) {
				s_said = true;
				spdlog::info("A frame without the UI pass drawing the table: drawn at Present instead");
			}
		}

		ID3D11Texture2D* back = nullptr;
		if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) {
			return;
		}
		D3D11_TEXTURE2D_DESC bd{};
		back->GetDesc(&bd);
		ID3D11RenderTargetView*       rtv = nullptr;
		D3D11_RENDER_TARGET_VIEW_DESC rvd{};
		switch (bd.Format) {  // a typeless buffer needs its view typed
		case DXGI_FORMAT_R8G8B8A8_TYPELESS: rvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; break;
		case DXGI_FORMAT_B8G8R8A8_TYPELESS: rvd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; break;
		case DXGI_FORMAT_R10G10B10A2_TYPELESS: rvd.Format = DXGI_FORMAT_R10G10B10A2_UNORM; break;
		case DXGI_FORMAT_R16G16B16A16_TYPELESS: rvd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
		default: rvd.Format = bd.Format; break;
		}
		rvd.ViewDimension = bd.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
		g_dev->CreateRenderTargetView(back, &rvd, &rtv);
		back->Release();
		if (rtv) {
			g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
			DrawFrame(static_cast<float>(bd.Width), static_cast<float>(bd.Height));
			rtv->Release();
		}
	}
}
