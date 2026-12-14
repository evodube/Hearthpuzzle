// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Table.h"
#include "Table3D.h"

#include "Art.h"
#include "Config.h"
#include "Dds.h"
#include "Frames.h"
#include "Lang.h"
#include "Overlay.h"
#include "Music.h"
#include "Pictures.h"
#include "Place.h"
#include "Puzzles.h"
#include "../sim/Jigsaw.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

#include <sstream>

namespace Table
{
	namespace
	{
		constexpr const char* kMenuName = "HearthpuzzleTable";
		constexpr int kEsc = 0x01, kR = 0x13, kB = 0x30, kT = 0x14, kSpace = 0x39, kE = 0x12, kF = 0x21, kL = 0x26, kEnter = 0x1C, kLeft = 0xCB, kRight = 0xCD, kD = 0x20, k1 = 0x02, kUp = 0xC8, kDown = 0xD0,
		              kMinus = 0x0C, kEquals = 0x0D, kNumMinus = 0x4A, kNumPlus = 0x4E;

		enum class Mode
		{
			None,
			Puzzle,
			Frame,  // a hung frame's menu
			Hang    // choosing the frame for a finished puzzle, before it's placed
		};

		ImTextureID TexId(void* a_p) { return (ImTextureID)(std::uintptr_t)a_p; }

		// ------------------------------------------------------------------ state (g_mtx: the render thread draws it, the
		// main thread opens and closes it, a worker loads the picture)
		std::recursive_mutex g_mtx;
		Mode                 g_mode = Mode::None;
		std::atomic<bool>    g_open{ false };
		int                  g_slot = -1;
		RE::ObjectRefHandle  g_ref;
		std::string          g_title;
		float                g_frameScale = 1.0f;
		std::uint32_t        g_token = 0;  // which opening a loaded picture belongs to

		bool                      g_ready = false;  // picture loaded and puzzle cut
		std::string               g_error;
		std::vector<std::uint8_t> g_pixels;  // waiting to be made a texture (render thread)
		int                       g_pw = 0, g_ph = 0;
		int                       g_shape = 0;  // the frame shape the picture is cut to

		// the frame menu: pictures of the frames (Hearthframe's FramePreviews, copied in), for changing the frame
		struct Preview
		{
			std::vector<std::uint8_t> px;
			int                       w = 0, h = 0;
			void*                     tex = nullptr;
			float hx0 = 0.0f, hy0 = 0.0f, hx1 = 0.0f, hy1 = 0.0f;  // the cut-out (Hearthframe's holes.txt), in its pixels
		};
		std::map<int, Preview> g_previews;  // frame index -> picture
		int                    g_frameIndex = -1;  // the frame it hangs in now
		int                    g_pick = 0;          // the frame (in its shape's list): the table's, or the hang dialog's (count: none)
		bool                   g_slotBare = false;  // the puzzle's hung with no frame
		int                    g_defaultStyle = -1; // the frame it was finished in
		bool                   g_autoFramed = false;
		float                  g_blurA = 0.0f;  // the blur behind, easing in as the table opens
		bool                   g_scrollTo = true;   // bring the chosen frame into view
		bool                   g_changing = false;  // a frame being swapped on the wall
		float                  g_changeT = 0.0f;
		void*                     g_tex = nullptr;
		std::vector<void*>        g_trash;  // textures to free on the render thread
		jig::Puzzle               g_puzzle;
		bool                      g_started = false;  // (the pieces had been played with before)

		// the view: board units at the screen's middle, and pixels per board unit
		float g_cx = 0.0f, g_cy = 0.0f, g_zoom = 1.0f, g_fitZoom = 1.0f;
		bool  g_fit = true;
		int   g_drag = -1;  // the group being dragged
		jig::V2 g_grab;     // (where on it it was taken, from its offset)
		bool  g_panning = false;
		// the table in 3D (Table3D): its camera (and where it's easing to), the pieces lifted, the canvas
		bool                 g_3d = false;
		Table3D::Camera      g_cam, g_camGoal;
		float                g_fitDist = 2400.0f;
		bool                 g_orbit = false, g_slide = false;
		std::vector<float>   g_lift;     // per group: how high it's held up
		std::vector<jig::V2> g_anchor;   // per group: the point under the pointer as it was carried (it lands there)
		jig::V2              g_mouseT;   // the point on the table under the pointer
		float                g_ghostA = 0.0f;
		int   g_flash = -1;  // a group that just snapped: it glows a moment
		float g_flashT = 0.0f;
		bool  g_ghost = false;  // the picture faintly on the board
		bool  g_lid = true;     // the box's picture in a corner
		int   g_size = 1;         // the puzzle's size (0 Small .. 3 Extra Large)
		bool  g_sizeOpen = false; // the difficulty chooser is up
		int   g_sizeFocus = 1;    // (its choice on the D-pad)
		void  OpenSizes();
		bool  g_complete = false;
		float g_completeT = 0.0f;
		float g_time = 0.0f;
		std::atomic<bool> g_closing{ false };


		// ------------------------------------------------------------------ the world's sounds, quiet while you puzzle
		// (the game pausing doesn't stop a fire's or the wind's loops). Only the categories under the audio menu's
		// sliders are turned down: the sliders' own categories (Master, Effects, Voice, Music...) are never touched, as
		// the game keeps those in SkyrimPrefs.ini. Theirs come back as they were when the table closes, and anything
		// left at 0 is put back on the next load (RepairSound). bMuteWorld. Main thread.
		std::vector<std::pair<RE::BGSSoundCategory*, float>> g_hushed;

		void HushWorld(bool a_hush)
		{
			if (a_hush) {
				auto* dh = RE::TESDataHandler::GetSingleton();
				if (!g_hushed.empty() || !dh || !Config::Get().muteWorld) {
					return;
				}
				for (auto* c : dh->GetFormArray<RE::BGSSoundCategory>()) {
					if (!c || c->IsMenuCategory()) {
						continue;  // (a slider in the audio settings: the player's own, saved by the game)
					}
					const float v = c->GetCategoryVolume();
					if (v > 0.0f) {
						g_hushed.emplace_back(c, v);
						c->SetCategoryVolume(0.0f);
					}
				}
				spdlog::info("Table: the world hushed ({} sound categories turned down)", g_hushed.size());
				return;
			}
			if (g_hushed.empty()) {
				return;
			}
			int off = 0;
			for (const auto& [c, v] : g_hushed) {
				c->SetCategoryVolume(v);
				if (c->GetCategoryVolume() <= 0.0001f) {
					++off;
				}
			}
			if (off > 0) {
				spdlog::warn("Table: {} sound categories didn't come back up (they will on the next load)", off);
			}
			g_hushed.clear();
		}

		// ------------------------------------------------------------------ the menu: pauses the game, blurs it
		bool g_blurred = false;
		bool g_menuDisplayOff = false;  // (the UI pass drawing failed once: Present draws the table)

		// The HUD (and any other menu up) out of sight while the table's open: each one's movie hidden, not the game's
		// whole UI (ShowMenus), so the UI pass still runs and the table is drawn in it (Overlay::OnMenuDisplay)
		std::vector<RE::GPtr<RE::GFxMovieView>> g_hiddenMovies;  // (main thread)

		void HideOtherMenus(RE::IMenu* a_self)
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return;
			}
			for (auto& m : ui->menuStack) {
				if (!m || m.get() == a_self || !m->uiMovie || !m->uiMovie->GetVisible()) {
					continue;
				}
				m->uiMovie->SetVisible(false);
				g_hiddenMovies.push_back(m->uiMovie);
			}
		}

		void ShowOtherMenus()
		{
			for (auto& mv : g_hiddenMovies) {
				if (mv) {
					mv->SetVisible(true);
				}
			}
			g_hiddenMovies.clear();
		}

		void SafeMenuDisplay()
		{
			__try {
				Overlay::OnMenuDisplay();
			} __except (Overlay::SehFilter(GetExceptionInformation(), "Table menu display")) {
				g_menuDisplayOff = true;  // (Present draws it from now on)
			}
		}

		class TableMenu : public RE::IMenu
		{
		public:
			// the game's UI pass: the table's drawn here, as the game's menus are
			void PostDisplay() override
			{
				if (!g_menuDisplayOff) {
					SafeMenuDisplay();
				}
			}

			static RE::IMenu* Create()
			{
				using Flag = RE::UI_MENU_FLAGS;
				auto* m = new TableMenu();
				m->menuFlags.set(Flag::kPausesGame, Flag::kDisablePauseMenu, Flag::kUsesMenuContext, Flag::kRequiresUpdate);
				m->depthPriority = 10;
				return m;
			}

			RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& a_message) override
			{
				switch (a_message.type.get()) {
				case RE::UI_MESSAGE_TYPE::kShow:
					if (!g_blurred && g_mode != Mode::Frame) {  // (a hung frame's menu leaves the wall in sight)
						g_blurred = true;
						if (auto* blur = RE::UIBlurManager::GetSingleton()) {
							blur->IncrementBlurCount();
						}
					}
					HideOtherMenus(this);  // the HUD steps aside
					break;
				case RE::UI_MESSAGE_TYPE::kHide:
				case RE::UI_MESSAGE_TYPE::kForceHide:
					ShowOtherMenus();
					if (g_blurred) {
						g_blurred = false;
						if (auto* blur = RE::UIBlurManager::GetSingleton()) {
							blur->DecrementBlurCount();
						}
					}
					if (g_open) {
						// closed by something else (a load): what's done is kept
						SKSE::GetTaskInterface()->AddTask([] { CloseNow(false); });
					}
					break;
				default:
					break;
				}
				return RE::IMenu::ProcessMessage(a_message);
			}

			static void CloseNow(bool a_hide);
		};

		void ShowMenu(bool a_show)
		{
			if (auto* q = RE::UIMessageQueue::GetSingleton()) {
				q->AddMessage(kMenuName, a_show ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide, nullptr);
			}
		}

		// What's on the table goes back into the box (main thread)
		void TableMenu::CloseNow(bool a_hide)
		{
			int                       slot = -1;
			std::vector<std::uint8_t> state;
			int                       cols = 0, rows = 0;
			int                       shape = 0;
			bool                      keep = false;
			{
				std::lock_guard lk(g_mtx);
				if (!g_open) {
					return;
				}
				if (g_mode == Mode::Puzzle && g_ready && g_started) {
					state = g_puzzle.SaveState();
					cols = g_puzzle.Cols();
					rows = g_puzzle.Rows();
					shape = g_shape;
					keep = true;
				}
				slot = g_slot;
				g_open = false;
				g_mode = Mode::None;
				g_ready = false;
				g_pixels.clear();
				if (g_tex) {
					g_trash.push_back(g_tex);
					g_tex = nullptr;
				}
				for (auto& [i, p] : g_previews) {
					if (p.tex) {
						g_trash.push_back(p.tex);
					}
				}
				g_previews.clear();
				g_changing = false;
				g_drag = -1;
				g_panning = false;
				++g_token;
			}
			if (keep) {
				Puzzles::SaveProgress(slot, std::move(state), cols, rows, shape);
			}
			Overlay::SetOpen(false);
			Music::SetOn(false);
			HushWorld(false);
			if (a_hide) {
				ShowMenu(false);
			}
			g_closing = false;
		}

		void RequestClose(std::function<void()> a_then = {})
		{
			if (g_closing.exchange(true)) {
				return;
			}
			SKSE::GetTaskInterface()->AddTask([then = std::move(a_then)] {
				TableMenu::CloseNow(true);
				if (then) {
					then();
				}
			});
		}

		// ------------------------------------------------------------------ loading (a worker)
		void Load(std::uint32_t a_token, Puzzles::View a_v, Mode a_mode)
		{
			std::thread([a_token, v = std::move(a_v), a_mode] {
				const bool       a_frame = a_mode != Mode::Puzzle;
				Pictures::Loaded pic;
				std::string      err;
				const bool       ok = Pictures::Load(v.picture, a_frame ? 1024 : Config::Get().pictureSize, v.known ? v.shape : -1, pic, err);
				jig::Puzzle      pz;
				bool             started = false;
				if (ok && !a_frame) {
					float bw = 1000.0f, bh = 1000.0f;
					Puzzles::BoardSize(pic.shape, bw, bh);
					int         cols = v.cols, rows = v.rows;
					// (a picture changed shape since: the cut follows the picture)
					if (cols <= 0 || rows <= 0 || !v.known || v.shape != pic.shape) {
						jig::GridFor(Config::Get().pieces[std::clamp(v.size, 0, 3)], bw / bh, cols, rows);
					}
					pz.Cut(cols, rows, bw, bh, v.seed);
					started = !v.state.empty() && pz.LoadState(v.state);
					if (!started) {
						pz.Scatter(v.seed);
					}
				} else if (ok && v.cols > 0 && v.rows > 0 && v.known && v.shape == pic.shape) {
					// a framed one: cut as it was (its seams, in the frame menu's big preview)
					float bw = 1000.0f, bh = 1000.0f;
					Puzzles::BoardSize(pic.shape, bw, bh);
					pz.Cut(v.cols, v.rows, bw, bh, v.seed);
				}
				// the pictures of the frames of this shape: the frame round the table's board, and the frame menus
				std::map<int, Preview> previews;
				if (ok) {
					std::error_code ec;
					const auto      dir = std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\FramePreviews"), ec);
					const auto&     sh = Frames::kShapes[Frames::ClampShape(pic.shape)];
					// where the picture goes in each: "<stem> <w> <h> <x0> <y0> <x1> <y1>"
					std::map<std::string, std::array<float, 6>> holes;
					if (std::ifstream in(dir / L"holes.txt"); in) {
						std::string line;
						while (std::getline(in, line)) {
							std::istringstream    ss(line);
							std::string           stem;
							std::array<float, 6> hv{};
							if (ss >> stem >> hv[0] >> hv[1] >> hv[2] >> hv[3] >> hv[4] >> hv[5]) {
								holes[stem] = hv;
							}
						}
					}
					for (int i = sh.first; i < sh.first + sh.count; ++i) {
						int         w = 0, h = 0;
						bool        nf = false;
						std::string e2;
						auto*       px = Dds::DecodePicture(dir / (std::string(Frames::kStems[i]) + ".png"), w, h, e2, nf);
						if (px) {
							Preview pv;
							pv.w = w;
							pv.h = h;
							if (const auto hi = holes.find(Frames::kStems[i]); hi != holes.end() && hi->second[0] > 0.0f) {
								// (in the listed size's pixels: scaled to the file's)
								const float kx = w / hi->second[0], ky = h / hi->second[1];
								pv.hx0 = hi->second[2] * kx;
								pv.hy0 = hi->second[3] * ky;
								pv.hx1 = hi->second[4] * kx;
								pv.hy1 = hi->second[5] * ky;
							} else {
								pv.hx0 = w * 0.13f;
								pv.hy0 = h * 0.16f;
								pv.hx1 = w * 0.87f;
								pv.hy1 = h * 0.84f;
							}
							pv.px.assign(px, px + static_cast<std::size_t>(w) * h * 4);
							Dds::FreePixels(px);
							previews[i] = std::move(pv);
						}
					}
				}
				std::lock_guard lk(g_mtx);
				if (a_token != g_token || !g_open) {
					return;  // (closed meanwhile)
				}
				g_previews = std::move(previews);
				if (!ok) {
					g_error = Lang::F("$HP_CantRead", { v.picture, err });
					spdlog::error("Table: {} {}", v.picture, err);
					return;
				}
				g_pixels = std::move(pic.rgba);
				g_pw = pic.w;
				g_ph = pic.h;
				g_shape = pic.shape;
				g_puzzle = std::move(pz);
				if (!a_frame) {
					g_started = started;
					g_complete = g_puzzle.Complete();
					if (g_complete) {
						g_completeT = g_time;  // (done before, never framed: it will be now)
					}
				}
				if (a_mode != Mode::Hang || g_pick < Frames::StyleCount(pic.shape)) {
					g_pick = Frames::ClampStyle(pic.shape, g_pick);  // (the shape's known now)
				}
				g_fit = true;
				g_ready = true;
				spdlog::info("Table: \"{}\" ready ({}x{} picture{})", v.title, pic.w, pic.h,
					a_frame ? "" : fmt::format(", {} pieces, {}", g_puzzle.Pieces().size(), started ? "carried on" : "new"));
			}).detach();
		}

		bool Begin(Mode a_mode, int a_slot, RE::ObjectRefHandle a_ref)
		{
			if (g_open || Place::IsPlacing()) {
				return false;
			}
			Puzzles::View v;
			if (!Puzzles::Get(a_slot, v)) {
				Art::Notify(Lang::T("$HP_ItsEmpty"));
				return false;
			}
			std::uint32_t token = 0;
			{
				std::lock_guard lk(g_mtx);
				g_mode = a_mode;
				g_slot = a_slot;
				g_ref = a_ref;
				g_title = v.title;
				NeedGlyphs(v.title);  // (its letters in the fonts, if they aren't yet)
				g_error.clear();
				g_ready = false;
				g_complete = false;
				g_started = false;
				g_drag = -1;
				g_flash = -1;
				g_ghost = false;
				g_size = std::clamp(v.size, 0, 3);
				g_sizeOpen = false;
				g_open = true;
				g_closing = false;
				token = ++g_token;
				g_frameScale = 1.0f;
				g_frameIndex = -1;
				g_changing = false;
				g_scrollTo = true;
				g_pick = Frames::ClampStyle(v.shape, v.style >= 0 ? v.style : Config::Get().defaultFrame);
				g_slotBare = v.bare;
				g_defaultStyle = v.defaultStyle >= 0 ? v.defaultStyle : v.style;
				g_autoFramed = false;
				g_blurA = 0.0f;
				if (a_mode == Mode::Hang && v.bare) {
					g_pick = Frames::StyleCount(v.shape);  // (no frame, as it was)
				}
				g_shape = v.shape;
				if (auto ref = a_ref.get()) {
					g_frameScale = ref->GetReferenceRuntimeData().refScale / 100.0f;
					g_frameIndex = Puzzles::FrameIndexOf(ref->GetBaseObject());
				}
			}
			Overlay::SetOpen(true);
			if (a_mode != Mode::Frame) {  // (a hung frame's menu: the world's in sight, and heard)
				HushWorld(true);
			}
			ShowMenu(true);
			Load(token, std::move(v), a_mode);
			return true;
		}

		// ------------------------------------------------------------------ the look: Skyrim's own interface, as SkyrimYacht's.
		// Off-white condensed capitals over smoke-black gradients, thin rules that fade at the ends, key prompts beside the
		// buttons. Laid out at 1080p sizes and scaled with the screen (g_ui).
		struct Fonts
		{
			ImFont *sans = nullptr, *tiny = nullptr, *key = nullptr, *menu = nullptr, *toast = nullptr, *title = nullptr, *titleSm = nullptr;
		} F;
		float g_ui = 1.0f;

		constexpr ImU32 kWhite = IM_COL32(241, 238, 232, 255);
		constexpr ImU32 kGrey = IM_COL32(162, 157, 148, 255);
		constexpr ImU32 kDimC = IM_COL32(102, 98, 91, 255);
		constexpr ImU32 kBlack = IM_COL32(0, 0, 0, 255);

		float S(float a_px) { return a_px * g_ui; }
		ImU32 Alpha(ImU32 a_col, float a_a)
		{
			const int a = static_cast<int>(((a_col >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a_a, 0.0f, 1.0f));
			return (a_col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
		}
		std::string Upper(const std::string& a_s) { return Lang::Upper(a_s); }  // (any script; as written if the language has no capitals)

		// text with letter-spacing (tracking, in em), drawn a character at a time
		float Measure(ImFont* a_f, const std::string& a_s, float a_track)
		{
			if (!a_f) {
				return 0.0f;
			}
			float       w = 0.0f;
			const char* p = a_s.c_str();
			const char* end = p + a_s.size();
			while (p < end) {
				const unsigned char c = static_cast<unsigned char>(*p);
				const int           len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
				w += a_f->CalcTextSizeA(a_f->FontSize, FLT_MAX, 0.0f, p, (std::min)(p + len, end)).x + a_track * a_f->FontSize;
				p += len;
			}
			return w;
		}
		float Text(ImDrawList* a_dl, ImFont* a_f, ImVec2 a_pos, ImU32 a_col, const std::string& a_s, float a_track = 0.0f, float a_shadow = 0.0f)
		{
			if (!a_f) {
				return 0.0f;
			}
			const float size = a_f->FontSize;
			float       x = a_pos.x;
			const char* p = a_s.c_str();
			const char* end = p + a_s.size();
			while (p < end) {
				const unsigned char c = static_cast<unsigned char>(*p);
				const int           len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
				const char*         q = (std::min)(p + len, end);
				if (a_shadow > 0.0f) {
					a_dl->AddText(a_f, size, ImVec2(x + 1, a_pos.y + S(1.5f)), Alpha(kBlack, a_shadow * ((a_col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f), p, q);
				}
				a_dl->AddText(a_f, size, ImVec2(x, a_pos.y), a_col, p, q);
				x += a_f->CalcTextSizeA(size, FLT_MAX, 0.0f, p, q).x + a_track * size;
				p = q;
			}
			return x - a_pos.x;
		}
		float MeasureC(ImFont* a_f, const std::string& a_s, float a_track) { return Measure(a_f, a_s, a_track) - (a_f ? a_track * a_f->FontSize : 0.0f); }
		void  TextC(ImDrawList* a_dl, ImFont* a_f, float a_cx, float a_y, ImU32 a_col, const std::string& a_s, float a_track = 0.0f, float a_shadow = 0.0f)
		{
			Text(a_dl, a_f, ImVec2(a_cx - MeasureC(a_f, a_s, a_track) * 0.5f, a_y), a_col, a_s, a_track, a_shadow);
		}
		void Glow(ImDrawList* a_dl, ImFont* a_f, ImVec2 a_pos, ImU32 a_col, const std::string& a_s, float a_track, float a_r)
		{
			for (int k = 0; k < 8; ++k) {
				const float a = k * 0.785f;
				Text(a_dl, a_f, ImVec2(a_pos.x + std::cos(a) * a_r, a_pos.y + std::sin(a) * a_r), a_col, a_s, a_track);
			}
		}
		// a thin rule that fades at both ends
		void FadeRule(ImDrawList* a_dl, float a_x0, float a_x1, float a_y, float a_alpha = 0.62f)
		{
			const ImU32 c = Alpha(kWhite, a_alpha), t = Alpha(kWhite, 0.0f);
			const float a = a_x0 + (a_x1 - a_x0) * 0.18f, b = a_x0 + (a_x1 - a_x0) * 0.82f;
			a_dl->AddRectFilledMultiColor(ImVec2(a_x0, a_y), ImVec2(a, a_y + 1), t, c, c, t);
			a_dl->AddRectFilled(ImVec2(a, a_y), ImVec2(b, a_y + 1), c);
			a_dl->AddRectFilledMultiColor(ImVec2(b, a_y), ImVec2(a_x1, a_y + 1), c, t, t, c);
		}
		void Diamond(ImDrawList* a_dl, ImVec2 a_c, float a_r, ImU32 a_fill, ImU32 a_line)
		{
			const ImVec2 p[4] = { { a_c.x, a_c.y - a_r }, { a_c.x + a_r, a_c.y }, { a_c.x, a_c.y + a_r }, { a_c.x - a_r, a_c.y } };
			if (a_fill) {
				a_dl->AddQuadFilled(p[0], p[1], p[2], p[3], a_fill);
			}
			if (a_line) {
				a_dl->AddQuad(p[0], p[1], p[2], p[3], a_line, 1.0f);
			}
		}
		void DiamondRule(ImDrawList* a_dl, float a_cx, float a_y, float a_w, float a_alpha = 1.0f)
		{
			FadeRule(a_dl, a_cx - a_w * 0.5f, a_cx + a_w * 0.5f, a_y, 0.62f * a_alpha);
			Diamond(a_dl, ImVec2(a_cx, a_y + 0.5f), S(5), Alpha(kBlack, a_alpha), Alpha(kWhite, a_alpha));
		}
		// a soft shadow under a panel
		void Shadow(ImDrawList* a_dl, ImVec2 a_a, ImVec2 a_b, float a_r, float a_alpha)
		{
			for (int k = 6; k >= 1; --k) {
				const float g = a_r * k / 6.0f;
				a_dl->AddRectFilled(ImVec2(a_a.x - g * 0.4f, a_a.y + g * 0.3f), ImVec2(a_b.x + g * 0.4f, a_b.y + g), Alpha(kBlack, a_alpha / 6.0f), g);
			}
		}
		// a message box: smoke black between two rules, with brackets at the sides
		void MsgBox(ImDrawList* a_dl, ImVec2 a, ImVec2 b)
		{
			Shadow(a_dl, a, b, S(30), 0.7f);
			a_dl->AddRectFilledMultiColor(a, b, IM_COL32(0, 0, 0, 219), IM_COL32(0, 0, 0, 219), IM_COL32(0, 0, 0, 199), IM_COL32(0, 0, 0, 199));
			a_dl->AddLine(a, ImVec2(b.x, a.y), Alpha(kWhite, 0.62f));
			a_dl->AddLine(ImVec2(a.x, b.y), b, Alpha(kWhite, 0.62f));
			const ImU32 br = Alpha(kWhite, 0.45f);
			const float i = S(6), bw = S(10);
			a_dl->AddLine(ImVec2(a.x + i + bw, a.y + i), ImVec2(a.x + i, a.y + i), br);
			a_dl->AddLine(ImVec2(a.x + i, a.y + i), ImVec2(a.x + i, b.y - i), br);
			a_dl->AddLine(ImVec2(a.x + i, b.y - i), ImVec2(a.x + i + bw, b.y - i), br);
			a_dl->AddLine(ImVec2(b.x - i - bw, a.y + i), ImVec2(b.x - i, a.y + i), br);
			a_dl->AddLine(ImVec2(b.x - i, a.y + i), ImVec2(b.x - i, b.y - i), br);
			a_dl->AddLine(ImVec2(b.x - i, b.y - i), ImVec2(b.x - i - bw, b.y - i), br);
		}
		// the world behind a full-screen menu: darker, most at the edges
		// The world behind: blurred and darkened (Table3D, as SkyrimYacht's), then darker toward the edges. Without the
		// blur, darker all over instead.
		void Vignette(ImDrawList* a_dl, float W, float H)
		{
			g_blurA = (std::min)(1.0f, g_blurA + ImGui::GetIO().DeltaTime * 4.0f);
			const bool  blurred = Table3D::DrawBlur(a_dl, g_blurA);
			const ImU32 b = kBlack, t = Alpha(kBlack, 0.0f);
			a_dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), Alpha(b, blurred ? 0.12f : 0.42f));
			a_dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H * 0.14f), Alpha(b, 0.45f), Alpha(b, 0.45f), t, t);
			a_dl->AddRectFilledMultiColor(ImVec2(0, H * 0.72f), ImVec2(W, H), t, t, Alpha(b, 0.7f), Alpha(b, 0.7f));
			a_dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W * 0.3f, H), Alpha(b, 0.45f), t, t, Alpha(b, 0.45f));
			a_dl->AddRectFilledMultiColor(ImVec2(W * 0.7f, 0), ImVec2(W, H), t, Alpha(b, 0.45f), Alpha(b, 0.45f), t);
		}
		void Spinner(ImDrawList* a_dl, ImVec2 a_c, float a_r)
		{
			const float a = g_time * 5.2f;
			a_dl->PathArcTo(a_c, a_r, a, a + 1.4f);
			a_dl->PathStroke(kWhite, 0, 1.5f * g_ui);
			a_dl->PathArcTo(a_c, a_r, a + 3.14f, a + 4.54f);
			a_dl->PathStroke(kWhite, 0, 1.5f * g_ui);
		}
		// a key, as the game shows it beside a prompt
		// (the arrow keys are "LEFT", "RIGHT", "UP", "DOWN": drawn as arrows, the font has none)
		int Arrow(const char* a_k)
		{
			if (!a_k) {
				return -1;
			}
			const std::string_view k(a_k);
			return k == "LEFT" ? 0 : k == "RIGHT" ? 1 : k == "UP" ? 2 : k == "DOWN" ? 3 : -1;
		}
		// a key's name on its cap: ENTER, ESC, SPACE ... in the language ($HP_Key<name>); letters and pad buttons as they are
		std::string KeyName(const char* a_k) { return Lang::TOr(std::string("$HP_Key") + a_k, a_k); }

		float KeyCapW(const char* a_k)
		{
			if (!a_k) {
				return 0.0f;
			}
			return Arrow(a_k) >= 0 ? S(22) : (std::max)(S(22), MeasureC(F.key, KeyName(a_k), 0.06f) + S(12));
		}
		void KeyCap(ImDrawList* a_dl, ImVec2 a_leftMid, const char* a_k, ImU32 a_col)
		{
			const float  w = KeyCapW(a_k), h = S(21);
			const ImVec2 a(a_leftMid.x, a_leftMid.y - h * 0.5f), b(a_leftMid.x + w, a_leftMid.y + h * 0.5f);
			a_dl->AddRectFilled(a, b, Alpha(kBlack, 0.45f), S(3));
			a_dl->AddRect(a, b, Alpha(a_col, 0.75f), S(3), 0, 1.0f);
			const ImVec2 c((a.x + b.x) * 0.5f, a_leftMid.y);
			const float  r = S(4.5f);
			switch (Arrow(a_k)) {
			case 0: a_dl->AddTriangleFilled(ImVec2(c.x - r, c.y), ImVec2(c.x + r * 0.7f, c.y - r), ImVec2(c.x + r * 0.7f, c.y + r), a_col); break;
			case 1: a_dl->AddTriangleFilled(ImVec2(c.x + r, c.y), ImVec2(c.x - r * 0.7f, c.y + r), ImVec2(c.x - r * 0.7f, c.y - r), a_col); break;
			case 2: a_dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y + r * 0.7f), ImVec2(c.x - r, c.y + r * 0.7f), a_col); break;
			case 3: a_dl->AddTriangleFilled(ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y - r * 0.7f), ImVec2(c.x + r, c.y - r * 0.7f), a_col); break;
			default: TextC(a_dl, F.key, c.x, a_leftMid.y - F.key->FontSize * 0.5f - S(0.5f), a_col, KeyName(a_k), 0.06f); break;
			}
		}
		// the mouse: 0 the left button lit, 1 the right, 2 the wheel
		void MouseIcon(ImDrawList* a_dl, ImVec2 a, int a_which, ImU32 a_col)
		{
			const float  iw = S(15), ih = S(22), r = S(7.5f), top = S(9);
			const ImVec2 b(a.x + iw, a.y + ih);
			if (a_which == 0) {
				a_dl->AddRectFilled(a, ImVec2(a.x + iw * 0.5f, a.y + top), a_col, r, ImDrawFlags_RoundCornersTopLeft);
			} else if (a_which == 1) {
				a_dl->AddRectFilled(ImVec2(a.x + iw * 0.5f, a.y), ImVec2(b.x, a.y + top), a_col, r, ImDrawFlags_RoundCornersTopRight);
			} else {
				a_dl->AddRectFilled(ImVec2(a.x + iw * 0.5f - S(1.5f), a.y + S(3)), ImVec2(a.x + iw * 0.5f + S(1.5f), a.y + top - S(1)), a_col, S(1.5f));
			}
			a_dl->AddRect(a, b, a_col, r, 0, 1.3f * g_ui);
			if (a_which != 2) {
				a_dl->AddLine(ImVec2(a.x + iw * 0.5f, a.y), ImVec2(a.x + iw * 0.5f, a.y + top), a_col, 1.0f);
			}
		}

		ImGuiWindowFlags kBare = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
		                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav;
		// an invisible window over a rectangle, so its buttons take the mouse (and the table under it doesn't)
		bool BeginArea(const char* a_id, ImVec2 a_pos, ImVec2 a_size)
		{
			ImGui::SetNextWindowPos(a_pos);
			ImGui::SetNextWindowSize(a_size);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			const bool open = ImGui::Begin(a_id, nullptr, kBare);
			ImGui::PopStyleVar(2);
			return open;
		}
		// an invisible hit area (inside BeginArea). Silent: no ticks on hover, the table's sounds are few on purpose
		bool Clicked(const char* a_id, ImVec2 a_min, ImVec2 a_max, bool* a_hovered = nullptr, bool a_enabled = true)
		{
			ImGui::SetCursorScreenPos(a_min);
			const bool r = ImGui::InvisibleButton(a_id, ImVec2((std::max)(1.0f, a_max.x - a_min.x), (std::max)(1.0f, a_max.y - a_min.y)));
			if (a_hovered) {
				*a_hovered = ImGui::IsItemHovered() && a_enabled;
			}
			return r && a_enabled;
		}

		// Skyrim's menu button: grey capitals that brighten, with a short line either side, on hover; its key beside it
		struct Btn
		{
			std::string label;
			const char* key = nullptr;
			bool        danger = false;
			bool        enabled = true;
			bool        focus = false;  // (picked with the D-pad: drawn as if pointed at)
		};

		// A key cap's text: the keyboard's key, or the controller's button for it when that's what's in use (the same
		// mapping as Overlay's: nullptr = no button for it, only the pointer)
		const char* ShownKey(const char* a_k)
		{
			if (!a_k || !Overlay::UsingPad()) {
				return a_k;
			}
			static constexpr std::pair<std::string_view, const char*> kPad[] = {
				{ "ENTER", "START" }, { "ESC", "B" }, { "SPACE", "Y" }, { "E", "BACK" }, { "F", "UP" }, { "T", "DOWN" },
				{ "R", "RIGHT" }, { "B", "RS" }, { "D", "LS" }, { "+", "UP" }, { "-", "DOWN" }, { "LEFT", "LEFT" }, { "RIGHT", "RIGHT" },
				{ "UP", "UP" }, { "DOWN", "DOWN" },
			};
			for (const auto& [k, pad] : kPad) {
				if (k == a_k) {
					return pad;
				}
			}
			return nullptr;
		}
		constexpr float kTrack = 0.2f;
		float BtnTextW(const Btn& a_b)
		{
			const char* key = ShownKey(a_b.key);
			return MeasureC(F.menu, Upper(a_b.label), kTrack) + (key ? KeyCapW(key) + S(9) : 0.0f);
		}
		float BtnW(const Btn& a_b) { return BtnTextW(a_b) + S(44); }
		float BtnH() { return F.menu->FontSize + S(12); }
		bool  MenuButton(const char* a_id, const Btn& a_b, float a_cx, float a_y)
		{
			auto*       dl = ImGui::GetWindowDrawList();
			const auto  text = Upper(a_b.label);
			const float w = BtnW(a_b), h = BtnH();
			bool        hov = false;
			const bool  r = Clicked(a_id, ImVec2(a_cx - w * 0.5f, a_y), ImVec2(a_cx + w * 0.5f, a_y + h), &hov, a_b.enabled);
			hov = hov || (a_b.focus && a_b.enabled);
			const char* key = ShownKey(a_b.key);
			const ImU32 col = !a_b.enabled ? kDimC : hov ? (a_b.danger ? IM_COL32(244, 185, 169, 255) : IM_COL32(255, 255, 255, 255)) : kGrey;
			float       x = a_cx - BtnTextW(a_b) * 0.5f;
			if (key) {
				KeyCap(dl, ImVec2(x, a_y + h * 0.5f), key, a_b.enabled ? (hov ? kWhite : kGrey) : kDimC);
				x += KeyCapW(key) + S(9);
			}
			if (hov) {
				const ImU32 lc = a_b.danger ? IM_COL32(208, 106, 82, 255) : kWhite;
				Glow(dl, F.menu, ImVec2(x, a_y + S(6)), Alpha(lc, 0.06f), text, kTrack, S(3));
				dl->AddRectFilled(ImVec2(a_cx - w * 0.5f, a_y + h * 0.5f), ImVec2(a_cx - w * 0.5f + S(12), a_y + h * 0.5f + 1), lc);
				dl->AddRectFilled(ImVec2(a_cx + w * 0.5f - S(12), a_y + h * 0.5f), ImVec2(a_cx + w * 0.5f, a_y + h * 0.5f + 1), lc);
			}
			Text(dl, F.menu, ImVec2(x, a_y + S(6)), col, text, kTrack, 0.6f);
			return r;
		}
		float RowW(const std::vector<Btn>& a_items, float a_gap)
		{
			float w = 0.0f;
			for (const auto& b : a_items) {
				w += BtnW(b);
			}
			return w + a_gap * static_cast<float>(a_items.empty() ? 0 : a_items.size() - 1);
		}
		// a row of menu buttons, centred; the one pressed or -1
		int MenuButtons(const char* a_id, const std::vector<Btn>& a_items, float a_cx, float a_y, float a_gap)
		{
			float x = a_cx - RowW(a_items, a_gap) * 0.5f;
			int   hit = -1;
			for (int k = 0; k < static_cast<int>(a_items.size()); ++k) {
				ImGui::PushID(k);
				const float w = BtnW(a_items[k]);
				if (MenuButton(a_id, a_items[k], x + w * 0.5f, a_y)) {
					hit = k;
				}
				ImGui::PopID();
				x += w + a_gap;
			}
			return hit;
		}
		// a row of buttons in its own little window (so it takes the mouse there and nowhere else)
		int ButtonRow(const char* a_id, const std::vector<Btn>& a_items, float a_cx, float a_y, float a_gap)
		{
			const float w = RowW(a_items, a_gap) + S(8);
			int         hit = -1;
			if (BeginArea(a_id, ImVec2(a_cx - w * 0.5f, a_y), ImVec2(w, BtnH()))) {
				hit = MenuButtons(a_id, a_items, a_cx, a_y, a_gap);
			}
			ImGui::End();
			return hit;
		}

		// What the mouse does, along the bottom: the mouse with the button lit, then the words, a few to a line
		void HintLine(ImDrawList* a_dl, float W, float a_y, std::vector<std::pair<int, std::string>> a_items)
		{
			std::erase_if(a_items, [](const auto& a_i) { return a_i.second.empty(); });  // (an entry that doesn't apply)
			const float iw = S(15), gap = S(9), sep = S(34);
			float       total = 0.0f;
			for (const auto& [icon, s] : a_items) {
				total += (icon >= 0 ? iw + gap : 0.0f) + MeasureC(F.sans, s, 0.05f);
			}
			total += sep * static_cast<float>(a_items.empty() ? 0 : a_items.size() - 1);
			float x = W * 0.5f - total * 0.5f;
			for (const auto& [icon, s] : a_items) {
				if (icon >= 0) {
					MouseIcon(a_dl, ImVec2(x, a_y), icon, kGrey);
					x += iw + gap;
				}
				x += Text(a_dl, F.sans, ImVec2(x, a_y + (S(22) - F.sans->FontSize) * 0.5f), kGrey, s, 0.05f, 0.9f) - 0.05f * F.sans->FontSize + sep;
			}
		}

		// ------------------------------------------------------------------ the view: where the table sits on the screen.
		// It keeps to the middle, clear of the edges, with the dock (title, buttons, what the mouse does) under it.
		constexpr float kDockH = 190.0f;  // (1080p) from the bottom of the table's room to the bottom of the screen
		ImVec2 g_roomA, g_roomB;           // the table's room this frame

		void Room()
		{
			const auto& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y;
			g_roomA = ImVec2(W * 0.12f, S(58));
			g_roomB = ImVec2(W * 0.88f, H - S(kDockH));
		}
		ImVec2 Anchor() { return (g_roomA + g_roomB) * 0.5f; }

		ImVec2 ToScreen(jig::V2 a_b)
		{
			const ImVec2 c = Anchor();
			return { (a_b.x - g_cx) * g_zoom + c.x, (a_b.y - g_cy) * g_zoom + c.y };
		}

		jig::V2 ToBoard(ImVec2 a_s)
		{
			if (g_3d) {
				// the point on the pieces' tops under the pointer (it's dragged there, it lands there)
				jig::V2 p = g_mouseT;
				Table3D::ScreenToTable(a_s.x, a_s.y, Table3D::PieceHeight(g_puzzle), p);
				return p;
			}
			const ImVec2 c = Anchor();
			return { (a_s.x - c.x) / g_zoom + g_cx, (a_s.y - c.y) / g_zoom + g_cy };
		}

		float TiltRad() { return Config::Get().tableTilt * 3.14159265f / 180.0f; }

		// The camera to its place: straight on, tipped as set, the frame filling the room above the dock
		void Fit3D()
		{
			Room();
			const auto& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y;
			const auto  tmin = g_puzzle.TableMin(), tmax = g_puzzle.TableMax();
			Table3D::Camera c;
			c.yaw = 0.0f;
			c.pitch = (std::min)(TiltRad(), 1.55f);
			c.tx = (tmin.x + tmax.x) * 0.5f;
			c.tz = (tmin.y + tmax.y) * 0.5f;
			c.dist = Table3D::FitDistance(g_puzzle, c, W, H, (g_roomA.y + g_roomB.y) * 0.5f, g_roomB.x - g_roomA.x, g_roomB.y - g_roomA.y);
			g_fitDist = c.dist;
			g_camGoal = c;
		}

		void FitView()
		{
			if (g_3d) {
				Fit3D();
				return;
			}
			Room();
			const auto  tmin = g_puzzle.TableMin(), tmax = g_puzzle.TableMax();
			const float w = (tmax.x - tmin.x) * 1.04f, h = (tmax.y - tmin.y) * 1.04f;  // (the rim's pad)
			g_fitZoom = (std::min)((g_roomB.x - g_roomA.x - S(24)) / w, (g_roomB.y - g_roomA.y - S(24)) / h);
			g_zoom = g_fitZoom;
			g_cx = (tmin.x + tmax.x) * 0.5f;
			g_cy = (tmin.y + tmax.y) * 0.5f;
		}

		std::uint32_t PieceTint(int a_i)
		{
			// each piece a hair lighter or darker, as card is
			std::uint32_t h = static_cast<std::uint32_t>(a_i) * 2654435761u;
			h ^= h >> 15;
			const int v = 244 + static_cast<int>(h % 12);
			return IM_COL32(v, v, v, 255);
		}

		// The table: a shadow under it, a dark walnut rim lit along its top, worn green baize, and the board where the
		// picture goes marked out with fine corner brackets
		void DrawTable(ImDrawList* a_dl)
		{
			const auto   tmin = g_puzzle.TableMin(), tmax = g_puzzle.TableMax();
			const float  pad = 0.02f * (tmax.x - tmin.x);
			const ImVec2 a = ToScreen({ tmin.x - pad, tmin.y - pad }), b = ToScreen({ tmax.x + pad, tmax.y + pad });
			const float  unit = g_zoom / g_fitZoom;
			const float  rim = S(11) * (std::min)(2.0f, unit), round = S(10) * (std::min)(2.0f, unit);
			const ImVec2 ra = a - ImVec2(rim, rim), rb = b + ImVec2(rim, rim);
			Shadow(a_dl, ra, rb, S(38), 0.85f);
			a_dl->AddRectFilledMultiColor(ra, rb, IM_COL32(64, 42, 26, 255), IM_COL32(58, 38, 23, 255), IM_COL32(34, 22, 13, 255), IM_COL32(40, 26, 15, 255));
			a_dl->AddRect(ra, rb, IM_COL32(0, 0, 0, 200), round, 0, 1.5f);
			a_dl->AddLine(ra + ImVec2(round, 1), ImVec2(rb.x - round, ra.y + 1), IM_COL32(176, 132, 84, 90), 1.0f);  // the lit top edge
			a_dl->AddRectFilledMultiColor(a, b, IM_COL32(37, 58, 49, 255), IM_COL32(33, 53, 45, 255), IM_COL32(21, 35, 30, 255), IM_COL32(25, 40, 34, 255));
			// the baize's edges in the rim's shadow
			const float  e = S(16);
			const ImU32  d = IM_COL32(0, 0, 0, 120), t = IM_COL32(0, 0, 0, 0);
			a_dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + e), d, d, t, t);
			a_dl->AddRectFilledMultiColor(a, ImVec2(a.x + e, b.y), d, t, t, d);
			a_dl->AddRectFilledMultiColor(ImVec2(b.x - e, a.y), b, t, d, d, t);
			a_dl->AddRectFilledMultiColor(ImVec2(a.x, b.y - e * 0.6f), b, t, t, d, d);
			a_dl->AddRect(a, b, IM_COL32(0, 0, 0, 160), 0.0f, 0, 1.0f);
			// the board
			const ImVec2 b0 = ToScreen({ 0.0f, 0.0f }), b1 = ToScreen({ g_puzzle.BoardW(), g_puzzle.BoardH() });
			a_dl->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, 70));
			if (g_ghost && g_tex) {
				a_dl->AddImage(TexId(g_tex), b0, b1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 55));
			}
			// the frame it'll be in when it's done, round the board (its cut-out over the board)
			const auto& shp = Frames::kShapes[Frames::ClampShape(g_shape)];
			if (const auto it = g_previews.find(shp.first + std::clamp(g_pick, 0, shp.count - 1)); it != g_previews.end() && it->second.tex) {
				const auto& f = it->second;
				const float k = (b1.x - b0.x) / (std::max)(1.0f, f.hx1 - f.hx0);  // (across, and down: the cut-out fits the board)
				const float ky = (b1.y - b0.y) / (std::max)(1.0f, f.hy1 - f.hy0);
				const ImVec2 fo(b0.x - f.hx0 * k, b0.y - f.hy0 * ky);
				a_dl->AddImage(TexId(f.tex), fo, fo + ImVec2(f.w * k, f.h * ky));
				return;
			}
			a_dl->AddRect(b0 - ImVec2(1, 1), b1 + ImVec2(1, 1), Alpha(kWhite, 0.10f), 0.0f, 0, 1.0f);
			const ImU32 br = Alpha(kWhite, 0.38f);
			const float l = (std::min)(S(18) * unit, (b1.x - b0.x) * 0.1f), o = S(4);
			const ImVec2 c[4] = { b0 - ImVec2(o, o), ImVec2(b1.x + o, b0.y - o), b1 + ImVec2(o, o), ImVec2(b0.x - o, b1.y + o) };
			const ImVec2 dx[4] = { { 1, 0 }, { -1, 0 }, { -1, 0 }, { 1, 0 } }, dy[4] = { { 0, 1 }, { 0, 1 }, { 0, -1 }, { 0, -1 } };
			for (int k = 0; k < 4; ++k) {
				a_dl->AddLine(c[k], c[k] + dx[k] * l, br, 1.0f);
				a_dl->AddLine(c[k], c[k] + dy[k] * l, br, 1.0f);
			}
		}

		void DrawPieces(ImDrawList* a_dl)
		{
			if (!g_tex) {
				return;
			}
			const auto&       io = ImGui::GetIO();
			const ImTextureID font = io.Fonts->TexID;
			const ImTextureID pic = TexId(g_tex);
			const ImVec2      uvWhite = ImGui::GetDrawListSharedData()->TexUvWhitePixel;
			const float       bw = g_puzzle.BoardW(), bh = g_puzzle.BoardH();
			const auto&       pieces = g_puzzle.Pieces();
			const auto&       groups = g_puzzle.Groups();
			const float       unit = g_zoom / g_fitZoom;  // (1 at the whole-table view)
			std::vector<ImVec2> pts;
			for (const int g : g_puzzle.DrawOrder()) {
				const auto& grp = groups[g];
				const bool  lifted = g == g_drag;
				// on screen at all?
				std::vector<int> visible;
				visible.reserve(grp.pieces.size());
				for (const int i : grp.pieces) {
					const auto&  p = pieces[i];
					const auto   o = g_puzzle.PieceOrigin(i);
					const ImVec2 s0 = ToScreen({ o.x + p.bmin.x, o.y + p.bmin.y }), s1 = ToScreen({ o.x + p.bmax.x, o.y + p.bmax.y });
					if (s1.x < 0 || s1.y < 0 || s0.x > io.DisplaySize.x || s0.y > io.DisplaySize.y) {
						continue;
					}
					visible.push_back(i);
				}
				if (visible.empty()) {
					continue;
				}
				// the shadow under it (further when it's lifted)
				const ImVec2 off = lifted ? ImVec2(7.0f, 10.0f) * (std::min)(2.0f, (std::max)(0.6f, unit)) : ImVec2(1.6f, 2.4f) * (std::min)(2.0f, (std::max)(0.6f, unit));
				a_dl->PushTextureID(font);
				for (const int i : visible) {
					const auto& p = pieces[i];
					const auto  o = g_puzzle.PieceOrigin(i);
					a_dl->PrimReserve(static_cast<int>(p.tris.size()), static_cast<int>(p.outline.size()));
					const auto base = a_dl->_VtxCurrentIdx;
					for (const auto& v : p.outline) {
						a_dl->PrimWriteVtx(ToScreen({ o.x + v.x, o.y + v.y }) + off, uvWhite, IM_COL32(0, 0, 0, lifted ? 70 : 95));
					}
					for (const auto t : p.tris) {
						a_dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + t));
					}
				}
				a_dl->PopTextureID();
				// the pieces, cut from the picture
				a_dl->PushTextureID(pic);
				for (const int i : visible) {
					const auto& p = pieces[i];
					const auto  o = g_puzzle.PieceOrigin(i);
					const auto  col = PieceTint(i);
					a_dl->PrimReserve(static_cast<int>(p.tris.size()), static_cast<int>(p.outline.size()));
					const auto base = a_dl->_VtxCurrentIdx;
					for (const auto& v : p.outline) {
						const ImVec2 uv((p.home.x + v.x) / bw, (p.home.y + v.y) / bh);
						a_dl->PrimWriteVtx(ToScreen({ o.x + v.x, o.y + v.y }), uv, col);
					}
					for (const auto t : p.tris) {
						a_dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + t));
					}
				}
				a_dl->PopTextureID();
				// the cut: a dark line, lit a little on its upper side
				a_dl->PushTextureID(font);
				const bool  glow = g == g_flash && g_time - g_flashT < 0.5f;
				const float ga = glow ? 1.0f - (g_time - g_flashT) / 0.5f : 0.0f;
				for (const int i : visible) {
					const auto& p = pieces[i];
					const auto  o = g_puzzle.PieceOrigin(i);
					pts.clear();
					for (const auto& v : p.outline) {
						pts.push_back(ToScreen({ o.x + v.x, o.y + v.y }));
					}
					// (stronger once it's finished, so the cuts still read on the whole picture)
					a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(20, 14, 8, g_complete ? 235 : 150), ImDrawFlags_Closed, g_complete ? 1.4f : 1.0f);
					if (unit > 1.4f) {
						for (auto& q : pts) {
							q += ImVec2(0.8f, 0.8f);
						}
						a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(255, 245, 220, 40), ImDrawFlags_Closed, 1.0f);
					}
					if (glow) {
						a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(255, 214, 120, static_cast<int>(200 * ga)), ImDrawFlags_Closed, 2.5f);
					}
				}
				a_dl->PopTextureID();
			}
		}
		// ------------------------------------------------------------------ the dock under the table, the lid, the banner
		void Toast(ImDrawList* a_dl, float W, float H)
		{
			if (!g_complete) {
				return;
			}
			const float t = g_time - g_completeT;
			if (t < 0.0f || t > 3.0f) {
				return;
			}
			const float       a = t < 0.35f ? t / 0.35f : t > 2.5f ? (3.0f - t) / 0.5f : 1.0f;
			const std::string text = Upper(Lang::T("$HP_PuzzleComplete"));
			const float       w = MeasureC(F.toast, text, 0.3f) + S(140);
			const float       rise = (std::min)(t / 0.8f, 1.0f) * S(6);
			const float       y = H * 0.30f - F.toast->FontSize * 0.5f - rise;
			// a breath of smoke behind it, so it reads over a bright picture
			const ImU32 s = Alpha(kBlack, 0.5f * a), z = Alpha(kBlack, 0.0f);
			const float y0 = y - S(30), y1 = y + F.toast->FontSize + S(30), x0 = W * 0.5f - w * 0.5f, x1 = W * 0.5f + w * 0.5f, m = w * 0.25f;
			a_dl->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x0 + m, y1), z, s, s, z);
			a_dl->AddRectFilled(ImVec2(x0 + m, y0), ImVec2(x1 - m, y1), s);
			a_dl->AddRectFilledMultiColor(ImVec2(x1 - m, y0), ImVec2(x1, y1), s, z, z, s);
			FadeRule(a_dl, x0, x1, y - S(14), 0.62f * a);
			FadeRule(a_dl, x0, x1, y + F.toast->FontSize + S(12), 0.62f * a);
			TextC(a_dl, F.toast, W * 0.5f, y, Alpha(kWhite, a), text, 0.3f, 0.9f);
		}

		// the picture on the box's lid, bottom right
		void LidCorner(ImDrawList* a_dl, float W, float H)
		{
			if (!g_lid || !g_tex) {
				return;
			}
			const float aspect = Frames::Aspect(g_shape);
			float       h = S(112), w = h * aspect;
			if (w > S(190)) {
				w = S(190);
				h = w / aspect;
			}
			const ImVec2 b(W - S(30), H - S(kDockH) - S(6)), a(b.x - w, b.y - h);  // (above the dock: clear of its buttons)
			Shadow(a_dl, a, b, S(16), 0.85f);
			a_dl->AddImage(TexId(g_tex), a, b);
			a_dl->AddRect(a - ImVec2(1, 1), b + ImVec2(1, 1), Alpha(kWhite, 0.5f), 0.0f, 0, 1.0f);
			TextC(a_dl, F.tiny, (a.x + b.x) * 0.5f, a.y - S(22), kGrey, Upper(Lang::T("$HP_TheLid")), 0.32f, 0.8f);
		}

		void NextBackground()
		{
			auto& v = Config::Edit();
			v.background = (v.background + 1) % Table3D::kSurfaceCount;
		}

		// T: straight down at the table, or back to the tilt set
		void ToggleTopDown()
		{
			g_camGoal.pitch = g_camGoal.pitch < 1.45f ? 1.55f : (std::min)(TiltRad() < 1.45f ? TiltRad() : 0.94f, 1.55f);
		}

		std::string ClothName(int a_i) { return Lang::T("$HP_Cloth" + std::to_string(std::clamp(a_i, 0, Table3D::kSurfaceCount - 1))); }

		std::string TableFrameName()
		{
			const auto& sh = Frames::kShapes[Frames::ClampShape(g_shape)];
			return Lang::FrameName(sh.first + std::clamp(g_pick, 0, sh.count - 1));
		}

		std::vector<Btn> PlayButtons()
		{
			if (g_complete) {
				return { { Lang::T("$HP_FrameItNow"), "ENTER" } };
			}
			return { { Lang::T(g_ghost ? "$HP_HidePicture" : "$HP_ShowPicture"), "SPACE" }, { Lang::T("$HP_GatherEdges"), "E" }, { Lang::T("$HP_ResetView"), "F" },
				{ TableFrameName(), "R" }, { ClothName(Config::Get().background), "B" }, { Config::SizeName(g_size), "D" }, { Lang::T("$HP_PackUp") },
				{ Lang::T("$HP_StopForNow"), "ESC" } };
		}

		// done: framed in the frame round the table (it's that puzzle's frame from then on: "Default frame" on the wall)
		void FrameIt()
		{
			if (g_autoFramed && g_closing) {
				return;
			}
			g_autoFramed = true;
			const int  slot = g_slot, style = g_pick;
			const auto ref = g_ref;
			RequestClose([slot, ref, style] {
				Puzzles::SetStyle(slot, style);
				Puzzles::Finish(slot, ref);
			});
		}

		// the frame round the table: the next one (it's kept: the puzzle's framed in it when it's done)
		void NextTableFrame(int a_d)
		{
			const int n = Frames::StyleCount(Frames::ClampShape(g_shape));
			g_pick = ((g_pick + a_d) % n + n) % n;
			Puzzles::SetStyle(g_slot, g_pick);
		}

		void PackUp()
		{
			const int  slot = g_slot;
			const auto ref = g_ref;
			RequestClose([slot, ref] { Puzzles::PackUp(slot, ref); });
		}

		void ToggleGhost() { g_ghost = !g_ghost; }
		void GatherEdges()
		{
			if (!g_complete) {
				g_puzzle.GatherEdges();
				g_started = true;
			}
		}

		// what's drawn of the dock behind the pieces: the title, the rule, how far along it is, what the mouse does
		void DockBehind(ImDrawList* a_dl, float W, float H)
		{
			const float cx = W * 0.5f, top = H - S(kDockH);
			TextC(a_dl, F.title, cx, top + S(12), kWhite, g_title, 0.01f, 0.9f);
			DiamondRule(a_dl, cx, top + S(54), S(480));
			const int total = static_cast<int>(g_puzzle.Pieces().size());
			const auto line = g_complete ? Lang::F("$HP_AllInPlace", { std::to_string(total) }) : Lang::F("$HP_Joined", { std::to_string(g_puzzle.Placed()), std::to_string(total) });
			TextC(a_dl, F.tiny, cx, top + S(66), g_complete ? kWhite : kGrey, Upper(line), 0.3f, 0.8f);
			if (g_complete) {
				HintLine(a_dl, W, H - S(42), { { -1, Lang::F("$HP_FramingIn", { TableFrameName() }) } });
			} else {
				if (Overlay::UsingPad()) {
					HintLine(a_dl, W, H - S(42), { { -1, Lang::T("$HP_PadDrag") }, { -1, Lang::T(g_3d ? "$HP_PadTurn" : "$HP_PadMove") },
						{ -1, g_3d ? Lang::T("$HP_PadSlide") : std::string{} }, { -1, Lang::T("$HP_PadZoom") }, { -1, g_3d ? Lang::T("$HP_PadTopDown") : std::string{} } });
				} else if (g_3d) {
					HintLine(a_dl, W, H - S(42), { { 0, Lang::T("$HP_HintDrag") }, { 1, Lang::T("$HP_HintTurn") }, { 1, Lang::T("$HP_HintShiftSlide") }, { 2, Lang::T("$HP_HintZoom") }, { -1, Lang::T("$HP_HintTopDown") } });
				} else {
					HintLine(a_dl, W, H - S(42), { { 0, Lang::T("$HP_HintDrag") }, { 1, Lang::T("$HP_HintMoveTable") }, { 2, Lang::T("$HP_HintZoom") } });
				}
			}
		}

		// the buttons, over everything
		void DockButtons(float W, float H)
		{
			const auto items = PlayButtons();
			const int  hit = ButtonRow("##dock", items, W * 0.5f, H - S(kDockH) + S(94), S(30));
			if (hit < 0) {
				return;
			}
			if (g_complete) {
				FrameIt();
				return;
			}
			switch (hit) {
			case 0: ToggleGhost(); break;
			case 1: GatherEdges(); break;
			case 2: FitView(); break;
			case 3: NextTableFrame(1); break;
			case 4: NextBackground(); break;
			case 5: OpenSizes(); break;
			case 6: PackUp(); break;
			default: RequestClose(); break;
			}
		}

		void OpenSizes()
		{
			g_sizeOpen = true;
			g_sizeFocus = g_size == 0 ? 1 : 0;  // (the first one it isn't)
		}

		// Difficulty: cut again into another size's pieces, right here. Anything joined comes apart (it starts over)
		void Recut(int a_size)
		{
			g_sizeOpen = false;
			a_size = std::clamp(a_size, 0, 3);
			if (a_size == g_size || g_complete) {
				return;
			}
			float bw = 1000.0f, bh = 1000.0f;
			Puzzles::BoardSize(g_shape, bw, bh);
			int cols = 0, rows = 0;
			jig::GridFor(Config::Get().pieces[a_size], bw / bh, cols, rows);
			const auto  seed = g_puzzle.Seed();
			jig::Puzzle pz;
			pz.Cut(cols, rows, bw, bh, seed);
			pz.Scatter(seed);
			g_puzzle = std::move(pz);
			g_size = a_size;
			g_started = false;
			g_drag = -1;
			g_flash = -1;
			g_fit = true;
			Puzzles::SetSize(g_slot, a_size, cols, rows);
		}

		// the difficulty chooser: the four sizes, the one it is now marked
		void SizeChooser(float W, float H)
		{
			const bool   joined = g_puzzle.Placed() > 0;
			const float  w = S(600), h = S(joined ? 390 : 350);
			const ImVec2 a(W * 0.5f - w * 0.5f, H * 0.42f - h * 0.5f), b(a.x + w, a.y + h);
			BeginArea("##size", a, ImVec2(w, h));
			auto* dl = ImGui::GetWindowDrawList();
			dl->PushClipRectFullScreen();
			MsgBox(dl, a, b);
			TextC(dl, F.menu, W * 0.5f, a.y + S(24), kWhite, Upper(Lang::T("$HP_Difficulty")), 0.2f, 0.7f);
			float y = a.y + S(64);
			if (joined) {
				TextC(dl, F.tiny, W * 0.5f, y, kGrey, Upper(Lang::T("$HP_StartsOver")), 0.3f, 0.8f);
				y += S(40);
			}
			static constexpr const char* kKeys[4] = { "1", "2", "3", "4" };
			for (int k = 0; k < 4; ++k) {
				ImGui::PushID(k);
				const bool now = k == g_size;
				Btn        btn{ Lang::F(now ? "$HP_SizeChoiceNow" : "$HP_SizeChoice", { Config::SizeName(k), std::to_string(Config::Get().pieces[k]) }), kKeys[k] };
				btn.enabled = !now;
				btn.focus = Overlay::UsingPad() && k == g_sizeFocus;
				if (MenuButton("##sz", btn, W * 0.5f, y)) {
					Recut(k);
				}
				ImGui::PopID();
				y += BtnH() + S(8);
			}
			if (Overlay::UsingPad()) {
				TextC(dl, F.tiny, W * 0.5f, b.y - S(84), kGrey, Upper(Lang::T("$HP_PadSizes")), 0.3f, 0.8f);
			}
			if (MenuButton("##keep", { Lang::T("$HP_KeepIt"), "ESC" }, W * 0.5f, b.y - S(56))) {
				g_sizeOpen = false;
			}
			dl->PopClipRect();
			ImGui::End();
		}

		// waiting for the picture, or it couldn't be read
		void Loading(float W, float H)
		{
			const bool   err = !g_error.empty();
			const float  w = S(560), h = err ? S(230) : S(92);
			const ImVec2 a(W * 0.5f - w * 0.5f, H * 0.45f - h * 0.5f), b(a.x + w, a.y + h);
			BeginArea("##loading", a, ImVec2(w, h));
			auto* dl = ImGui::GetWindowDrawList();
			dl->PushClipRectFullScreen();
			MsgBox(dl, a, b);
			if (err) {
				TextC(dl, F.menu, W * 0.5f, a.y + S(24), kWhite, Upper(Lang::T("$HP_CantReadTitle")), 0.2f, 0.7f);
				dl->AddText(F.sans, F.sans->FontSize, ImVec2(a.x + S(34), a.y + S(68)), kGrey, g_error.c_str(), nullptr, w - S(68));
				if (MenuButton("##close", { Lang::T("$HP_Close"), "ESC" }, W * 0.5f, b.y - S(56))) {
					RequestClose();
				}
			} else {
				const std::string s = Upper(Lang::T("$HP_Tipping"));
				const float       tw = MeasureC(F.sans, s, 0.14f), total = tw + S(30);
				Spinner(dl, ImVec2(W * 0.5f - total * 0.5f + S(8), a.y + h * 0.5f), S(7));
				Text(dl, F.sans, ImVec2(W * 0.5f - total * 0.5f + S(30), a.y + (h - F.sans->FontSize) * 0.5f), kWhite, s, 0.14f, 0.8f);
			}
			dl->PopClipRect();
			ImGui::End();
		}

		// A controller's right stick: turns and tips the table (with LT held, slides it); flat, moves it
		void PadCamera()
		{
			float rx = 0.0f, ry = 0.0f;
			Overlay::RightStick(rx, ry);
			const float m = std::sqrt(rx * rx + ry * ry);
			if (m <= 0.15f || g_sizeOpen) {
				return;
			}
			const auto& io = ImGui::GetIO();
			const float g = (m - 0.15f) / 0.85f, ux = rx / m * g * g, uy = ry / m * g * g, dt = io.DeltaTime;
			if (g_3d) {
				if (io.MouseDown[ImGuiMouseButton_Right]) {
					// as the mouse slides it: pushing the stick moves the view that way
					const float k = g_cam.dist * 1.1f * dt, sn = std::sin(g_cam.yaw), cs = std::cos(g_cam.yaw);
					const float dx = -ux, dy = uy;
					g_cam.tx = g_camGoal.tx -= (dx * cs - dy * sn) * k;
					g_cam.tz = g_camGoal.tz -= (dx * sn + dy * cs) * k;
				} else {
					g_cam.yaw = g_camGoal.yaw -= ux * 2.2f * dt;
					g_cam.pitch = g_camGoal.pitch = std::clamp(g_camGoal.pitch - uy * 1.4f * dt, 0.42f, 1.55f);
				}
			} else {
				const float k = 900.0f * (io.DisplaySize.y / 1080.0f) * dt / g_zoom;
				g_cx += ux * k;
				g_cy -= uy * k;
			}
		}

		void PlayInput()
		{
			auto&      io = ImGui::GetIO();
			const bool overUi = ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsAnyItemHovered() || ImGui::IsAnyItemActive();
			const auto mouse = ToBoard(io.MousePos);
			g_mouseT = mouse;
			PadCamera();
			if (g_3d) {
				// the wheel: closer or further; the right button turns and tips the table, with Shift (or the middle
				// button) slides it
				if (!overUi && io.MouseWheel != 0.0f) {
					g_camGoal.dist = std::clamp(g_camGoal.dist * std::pow(0.87f, io.MouseWheel), g_fitDist * 0.3f, g_fitDist * 2.2f);
				}
				if (!overUi && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
					g_orbit = true;
					g_slide = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
				}
				if (g_orbit) {
					if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
						const float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
						if (g_slide || io.KeyShift) {
							const float k = g_cam.dist / (900.0f * g_ui), sn = std::sin(g_cam.yaw), cs = std::cos(g_cam.yaw);
							g_cam.tx = g_camGoal.tx -= (dx * cs - dy * sn) * k;
							g_cam.tz = g_camGoal.tz -= (dx * sn + dy * cs) * k;
						} else {
							g_cam.yaw = g_camGoal.yaw -= dx * 0.005f;
							g_cam.pitch = g_camGoal.pitch = std::clamp(g_camGoal.pitch + dy * 0.004f, 0.42f, 1.55f);
						}
					} else {
						g_orbit = false;
					}
				}
			}
			// zoom about the pointer
			if (!g_3d && !overUi && io.MouseWheel != 0.0f) {
				g_zoom = std::clamp(g_zoom * std::pow(1.15f, io.MouseWheel), g_fitZoom * 0.6f, g_fitZoom * 10.0f);
				const auto after = ToBoard(io.MousePos);
				g_cx += mouse.x - after.x;
				g_cy += mouse.y - after.y;
			}
			// the table moved: the right (or middle) mouse button held
			if (!g_3d && !overUi && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
				g_panning = true;
			}
			if (g_panning) {
				if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
					g_cx -= io.MouseDelta.x / g_zoom;
					g_cy -= io.MouseDelta.y / g_zoom;
				} else {
					g_panning = false;
				}
			}
			if (g_complete) {
				return;
			}
			// a piece picked up, dragged, put down
			if (!overUi && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
				const int i = g_puzzle.LoosePieceAt(mouse);  // (one in its place stays there)
				if (i >= 0) {
					g_drag = g_puzzle.Pieces()[i].group;
					g_puzzle.Raise(g_drag);
					const auto pos = g_puzzle.Groups()[g_drag].pos;
					g_grab = { mouse.x - pos.x, mouse.y - pos.y };
					g_started = true;
				}
			}
			if (g_drag >= 0) {
				const auto pos = g_puzzle.Groups()[g_drag].pos;
				g_puzzle.MoveGroup(g_drag, { mouse.x - g_grab.x - pos.x, mouse.y - g_grab.y - pos.y });
				if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
					const int joins = g_puzzle.Drop(g_drag);
					if (joins > 0) {
						// (the group it joined may be a different one now)
						int top = -1, z = -1;
						for (const int g : g_puzzle.DrawOrder()) {
							if (g_puzzle.Groups()[g].z > z) {
								z = g_puzzle.Groups()[g].z;
								top = g;
							}
						}
						g_flash = top;
						g_flashT = g_time;
						Overlay::PlaySoundFile("snap");
					}
					g_drag = -1;
					if (g_puzzle.Complete()) {
						g_complete = true;
						g_completeT = g_time;
						g_ghost = false;
						Overlay::PlaySoundFile("done");
						spdlog::info("Table: \"{}\" finished", g_title);
					}
				}
			}
		}
		void MakePreviewTextures();

		// The table in 3D: the camera eased toward where it's going, the groups where they are (one carried held up,
		// drawn on the line from the camera to where it'll land, so it lands where it looks to be), then drawn
		void Draw3D(ImDrawList* a_bg, float W, float H)
		{
			const float dt = ImGui::GetIO().DeltaTime;
			const float k = 1.0f - std::exp(-dt * 9.0f);
			g_cam.yaw += (g_camGoal.yaw - g_cam.yaw) * k;
			g_cam.pitch += (g_camGoal.pitch - g_cam.pitch) * k;
			g_cam.dist += (g_camGoal.dist - g_cam.dist) * k;
			g_cam.tx += (g_camGoal.tx - g_cam.tx) * k;
			g_cam.tz += (g_camGoal.tz - g_cam.tz) * k;
			Table3D::SetView(g_cam, W, H, (g_roomA.y + g_roomB.y) * 0.5f);
			Table3D::SetPuzzle(g_puzzle);
			const auto& sh = Frames::kShapes[Frames::ClampShape(g_shape)];
			g_ghostA += ((g_ghost ? 1.0f : 0.0f) - g_ghostA) * k;
			Table3D::SetLook(g_tex, Frames::kStems[sh.first + std::clamp(g_pick, 0, sh.count - 1)], Config::Get().background, g_ghostA);

			const auto& gs = g_puzzle.Groups();
			g_lift.resize(gs.size(), 0.0f);
			g_anchor.resize(gs.size());
			float cx = 0, cy = 0, cz = 0;
			Table3D::CameraPos(cx, cy, cz);
			const float thick = Table3D::PieceHeight(g_puzzle);
			const float liftH = (std::min)(g_puzzle.CellW(), g_puzzle.CellH()) * 0.55f;
			const float kl = 1.0f - std::exp(-dt * 18.0f);
			Table3D::Groups G;
			G.x.resize(gs.size());
			G.y.resize(gs.size());
			G.z.resize(gs.size());
			for (std::size_t g = 0; g < gs.size(); ++g) {
				const bool held = static_cast<int>(g) == g_drag;
				if (held) {
					g_anchor[g] = g_mouseT;
				}
				g_lift[g] += ((held ? liftH : 0.0f) - g_lift[g]) * kl;
				if (!held && g_lift[g] < 0.01f) {
					g_lift[g] = 0.0f;
				}
				float ox = 0.0f, oz = 0.0f;
				if (g_lift[g] > 0.0f) {
					const float f = g_lift[g] / (std::max)(1.0f, cy - thick);
					ox = (cx - g_anchor[g].x) * f;
					oz = (cz - g_anchor[g].y) * f;
				}
				G.x[g] = gs[g].pos.x + ox;
				G.y[g] = g_lift[g];
				G.z[g] = gs[g].pos.y + oz;
			}
			Table3D::Draw(a_bg, g_puzzle, G);
		}

		void DrawPuzzle()
		{
			auto*       bg = ImGui::GetBackgroundDrawList();
			const auto& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y;
			Vignette(bg, W, H);
			if (!g_ready || !g_tex) {
				Loading(W, H);
				return;
			}
			Room();
			const bool was3d = g_3d;
			g_3d = Table3D::Ready();
			if (g_3d != was3d) {
				g_fit = true;  // (3D now, or flat again)
			}
			if (g_fit) {
				g_fit = false;
				FitView();
				if (g_3d) {
					g_cam = g_camGoal;
					g_cam.dist *= 1.15f;  // (and eases in)
				}
			}
			MakePreviewTextures();
			if (g_3d) {
				Draw3D(bg, W, H);
				DockBehind(bg, W, H);
				LidCorner(bg, W, H);
			} else {
				DrawTable(bg);
				DockBehind(bg, W, H);
				LidCorner(bg, W, H);
				DrawPieces(bg);  // (a piece carried over the dock passes over its words)
			}
			if (g_complete && !g_autoFramed && g_time - g_completeT > 3.0f) {
				FrameIt();  // done: framed by itself once the banner's had its moment
			}
			Toast(ImGui::GetForegroundDrawList(), W, H);
			if (g_sizeOpen && !g_complete) {
				SizeChooser(W, H);  // (the table waits under it)
			} else {
				g_sizeOpen = false;
				DockButtons(W, H);
				PlayInput();
			}
		}

		// ------------------------------------------------------------------ frames: Hearthframe's hang dialog and frame menu
		void MakePreviewTextures()
		{
			for (auto& [i, p] : g_previews) {
				if (!p.tex && !p.px.empty()) {
					p.tex = Overlay::CreatePictureTexture(p.w, p.h, p.px.data());
					p.px.clear();
					p.px.shrink_to_fit();
				}
			}
		}

		// The puzzle inside a frame's preview: the picture cropped to fill the cut-out (with the pieces' seams, big), the
		// frame drawn over it. As Hearthframe's FramedPicture.
		void FramedPicture(ImDrawList* a_dl, const Preview& a_f, ImVec2 a_a, ImVec2 a_b, bool a_seams)
		{
			if (!a_f.tex || a_f.w <= 0 || a_f.h <= 0) {
				return;
			}
			const ImVec2 box = a_b - a_a;
			const float  s = (std::min)(box.x / a_f.w, box.y / a_f.h);
			const ImVec2 sz(a_f.w * s, a_f.h * s);
			const ImVec2 o = a_a + (box - sz) * 0.5f;
			const ImVec2 h0 = o + ImVec2(a_f.hx0, a_f.hy0) * s - ImVec2(1, 1), h1 = o + ImVec2(a_f.hx1, a_f.hy1) * s + ImVec2(1, 1);
			if (g_tex && g_pw > 0 && g_ph > 0) {
				ImVec2      uv0(0, 0), uv1(1, 1);
				const float pa = static_cast<float>(g_pw) / g_ph, ha = (h1.x - h0.x) / (std::max)(1.0f, h1.y - h0.y);
				if (pa > ha) {
					const float k = ha / pa;
					uv0.x = (1 - k) * 0.5f;
					uv1.x = 1 - uv0.x;
				} else {
					const float k = pa / ha;
					uv0.y = (1 - k) * 0.5f;
					uv1.y = 1 - uv0.y;
				}
				a_dl->AddImage(TexId(g_tex), h0, h1, uv0, uv1);
				const auto& pieces = g_puzzle.Pieces();
				if (a_seams && !pieces.empty()) {
					// the whole picture's rectangle (the crop runs off its edges), and the cut drawn into it
					const ImVec2 full((h1.x - h0.x) / (uv1.x - uv0.x), (h1.y - h0.y) / (uv1.y - uv0.y));
					const ImVec2 r0(h0.x - uv0.x * full.x, h0.y - uv0.y * full.y);
					const float  bw = g_puzzle.BoardW(), bh = g_puzzle.BoardH();
					const float  cell = full.x / (std::max)(1, g_puzzle.Cols());
					const int    alpha = static_cast<int>(std::clamp(cell * 3.0f, 30.0f, 90.0f));
					a_dl->PushClipRect(h0, h1, true);
					std::vector<ImVec2> pts;
					for (const auto& p : pieces) {
						pts.clear();
						for (const auto& v : p.outline) {
							pts.emplace_back(r0.x + (p.home.x + v.x) / bw * full.x, r0.y + (p.home.y + v.y) / bh * full.y);
						}
						a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(20, 14, 8, alpha), ImDrawFlags_Closed, 1.0f);
					}
					a_dl->PopClipRect();
				}
			} else {
				a_dl->AddRectFilled(h0, h1, IM_COL32(24, 22, 20, 255));
			}
			a_dl->AddRectFilledMultiColor(h0, ImVec2(h1.x, h0.y + (h1.y - h0.y) * 0.25f), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 0),
				IM_COL32(0, 0, 0, 0));
			a_dl->AddImage(TexId(a_f.tex), o, o + sz);
		}

		std::string FitText(ImFont* a_f, std::string a_s, float a_track, float a_w)
		{
			if (MeasureC(a_f, a_s, a_track) <= a_w) {
				return a_s;
			}
			while (a_s.size() > 1 && MeasureC(a_f, a_s + "...", a_track) > a_w) {
				unsigned char c = 0;
				do {  // (one whole letter: never half of a multi-byte one)
					c = static_cast<unsigned char>(a_s.back());
					a_s.pop_back();
				} while (!a_s.empty() && (c & 0xC0) == 0x80);
			}
			return a_s + "...";
		}

		constexpr float kLabelH = 26.0f;
		// a frame as a tile: the puzzle in it, the frame's name under it. The one chosen is outlined, a diamond on top.
		bool FrameTile(ImDrawList* a_dl, int a_index, ImVec2 a_p, float a_tw, float a_th, bool a_sel, bool a_enabled)
		{
			ImGui::PushID(a_index);
			bool       hov = false;
			const bool clicked = Clicked("##tile", a_p, a_p + ImVec2(a_tw, a_th + S(kLabelH)), &hov, a_enabled);
			ImGui::PopID();
			if (!ImGui::IsRectVisible(a_p, a_p + ImVec2(a_tw, a_th + S(kLabelH)))) {
				return clicked;
			}
			const ImVec2 a = a_p, b = a_p + ImVec2(a_tw, a_th);
			a_dl->AddRectFilledMultiColor(a, b, Alpha(kWhite, a_sel ? 0.08f : hov ? 0.06f : 0.025f), Alpha(kWhite, a_sel ? 0.08f : hov ? 0.06f : 0.025f),
				Alpha(kWhite, 0.0f), Alpha(kWhite, 0.0f));
			if (const auto it = g_previews.find(a_index); it != g_previews.end()) {
				FramedPicture(a_dl, it->second, a + ImVec2(S(10), S(10)), b - ImVec2(S(10), S(10)), false);
			}
			a_dl->AddRect(a, b, a_sel ? kWhite : hov ? Alpha(kWhite, 0.55f) : Alpha(kWhite, 0.12f), 0.0f, 0, a_sel ? 1.5f * g_ui : 1.0f);
			if (a_sel) {
				Diamond(a_dl, ImVec2((a.x + b.x) * 0.5f, a.y), S(5), kBlack, kWhite);
			}
			const auto name = FitText(F.tiny, Upper(Lang::FrameName(a_index)), 0.12f, a_tw - S(4));
			TextC(a_dl, F.tiny, (a.x + b.x) * 0.5f, b.y + S(7), a_sel || hov ? kWhite : kGrey, name, 0.12f, 0.8f);
			return clicked;
		}

		// The puzzle with no frame: the picture on its own board of card (with the seams, big)
		void BarePicture(ImDrawList* a_dl, ImVec2 a_a, ImVec2 a_b, bool a_seams)
		{
			if (!g_tex || g_pw <= 0 || g_ph <= 0) {
				return;
			}
			const ImVec2 box = a_b - a_a;
			const float  pa = static_cast<float>(g_pw) / g_ph;
			ImVec2       sz = box.x / box.y > pa ? ImVec2(box.y * pa, box.y) : ImVec2(box.x, box.x / pa);
			sz = sz * 0.86f;
			const ImVec2 a = a_a + (box - sz) * 0.5f, b = a + sz;
			Shadow(a_dl, a, b, S(10), 0.7f);
			a_dl->AddRectFilled(a - ImVec2(2, 2), b + ImVec2(2, 2), IM_COL32(196, 186, 168, 255));
			a_dl->AddImage(TexId(g_tex), a, b);
			const auto& pieces = g_puzzle.Pieces();
			if (a_seams && !pieces.empty()) {
				const float bw = g_puzzle.BoardW(), bh = g_puzzle.BoardH();
				const int   alpha = static_cast<int>(std::clamp(sz.x / (std::max)(1, g_puzzle.Cols()) * 3.0f, 30.0f, 90.0f));
				std::vector<ImVec2> pts;
				for (const auto& p : pieces) {
					pts.clear();
					for (const auto& v : p.outline) {
						pts.emplace_back(a.x + (p.home.x + v.x) / bw * sz.x, a.y + (p.home.y + v.y) / bh * sz.y);
					}
					a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(20, 14, 8, alpha), ImDrawFlags_Closed, 1.0f);
				}
			}
		}

		bool BareTile(ImDrawList* a_dl, ImVec2 a_p, float a_tw, float a_th, bool a_sel, bool a_enabled)
		{
			ImGui::PushID("bare");
			bool       hov = false;
			const bool clicked = Clicked("##tile", a_p, a_p + ImVec2(a_tw, a_th + S(kLabelH)), &hov, a_enabled);
			ImGui::PopID();
			if (!ImGui::IsRectVisible(a_p, a_p + ImVec2(a_tw, a_th + S(kLabelH)))) {
				return clicked;
			}
			const ImVec2 a = a_p, b = a_p + ImVec2(a_tw, a_th);
			a_dl->AddRectFilledMultiColor(a, b, Alpha(kWhite, a_sel ? 0.08f : hov ? 0.06f : 0.025f), Alpha(kWhite, a_sel ? 0.08f : hov ? 0.06f : 0.025f),
				Alpha(kWhite, 0.0f), Alpha(kWhite, 0.0f));
			BarePicture(a_dl, a + ImVec2(S(10), S(10)), b - ImVec2(S(10), S(10)), false);
			a_dl->AddRect(a, b, a_sel ? kWhite : hov ? Alpha(kWhite, 0.55f) : Alpha(kWhite, 0.12f), 0.0f, 0, a_sel ? 1.5f * g_ui : 1.0f);
			if (a_sel) {
				Diamond(a_dl, ImVec2((a.x + b.x) * 0.5f, a.y), S(5), kBlack, kWhite);
			}
			TextC(a_dl, F.tiny, (a.x + b.x) * 0.5f, b.y + S(7), a_sel || hov ? kWhite : kGrey, Upper(Lang::T("$HP_NoFrame")), 0.12f, 0.8f);
			return clicked;
		}

		// ---- the hang dialog: using the framed puzzle from the pack. A big preview of the chosen frame with the puzzle in
		// it, every frame of its shape as a tile beside it; choosing one shows it straight away. Then it's placed.
		void Hang()
		{
			const int  slot = g_slot, style = g_pick;
			const bool bare = g_pick >= Frames::StyleCount(Frames::ClampShape(g_shape));
			RequestClose([slot, style, bare] {
				bare ? Puzzles::SetBare(slot) : Puzzles::SetStyle(slot, style);
				Place::BeginFrame(slot);
			});
		}

		int HangShape() { return Frames::ClampShape(g_shape); }

		void StepPick(int a_d)
		{
			const int n = Frames::kShapes[HangShape()].count + 1;  // (and no frame, last)
			g_pick = (g_pick + a_d + n) % n;
			g_scrollTo = true;
		}

		void DrawHang()
		{
			auto*       bg = ImGui::GetBackgroundDrawList();
			const auto& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y;
			Vignette(bg, W, H);
			MakePreviewTextures();
			if (!g_ready) {
				Loading(W, H);
				return;
			}
			const auto&  sh = Frames::kShapes[HangShape()];
			const float  w = (std::min)(S(1240), W * 0.94f), h = (std::min)(S(680), H * 0.88f);
			const ImVec2 a((W - w) * 0.5f, (H - h) * 0.5f - S(14)), b(a.x + w, a.y + h);
			const float  cx = a.x + w * 0.5f;
			int          hit = -1;
			BeginArea("##hang", a, ImVec2(w, h));
			{
				auto* dl = ImGui::GetWindowDrawList();
				dl->PushClipRectFullScreen();
				MsgBox(dl, a, b);
				TextC(dl, F.tiny, cx, a.y + S(26), kGrey, Upper(Lang::T("$HP_HangTitle")), 0.32f, 0.8f);
				TextC(dl, F.title, cx, a.y + S(46), kWhite, g_title, 0.01f, 0.9f);
				DiamondRule(dl, cx, a.y + S(90), S(540));
				// the big preview
				const float  pw = S(430), ph = h - S(112) - S(170);
				const ImVec2 p0(a.x + S(40), a.y + S(114)), p1(p0.x + pw, p0.y + ph);
				dl->AddRectFilled(p0, p1, Alpha(kBlack, 0.35f));
				dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + ph * 0.6f), IM_COL32(255, 230, 190, 14), IM_COL32(255, 230, 190, 14), IM_COL32(255, 230, 190, 0),
					IM_COL32(255, 230, 190, 0));
				const bool bare = g_pick >= sh.count;
				const int  index = sh.first + std::clamp(g_pick, 0, sh.count - 1);
				if (bare) {
					BarePicture(dl, p0 + ImVec2(S(26), S(26)), p1 - ImVec2(S(26), S(26)), true);
				} else if (const auto it = g_previews.find(index); it != g_previews.end()) {
					FramedPicture(dl, it->second, p0 + ImVec2(S(26), S(26)), p1 - ImVec2(S(26), S(26)), true);
				}
				TextC(dl, F.sans, p0.x + pw * 0.5f, p1.y + S(14), kWhite, bare ? Upper(Lang::T("$HP_NoFrame")) : FitText(F.sans, Upper(Lang::FrameName(index)), 0.12f, pw), 0.12f, 0.8f);
				TextC(dl, F.tiny, p0.x + pw * 0.5f, p1.y + S(42), kGrey, fmt::format("{} / {}", g_pick + 1, sh.count + 1), 0.2f, 0.8f);
				// the tiles
				const float gx = p1.x + S(30), gw = b.x - S(40) - gx, gh = ph + S(64);
				ImGui::SetCursorScreenPos(ImVec2(gx, p0.y));
				ImGui::BeginChild("##grid", ImVec2(gw, gh), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
				{
					auto*        gdl = ImGui::GetWindowDrawList();
					const ImVec2 origin = ImGui::GetCursorScreenPos() + ImVec2(S(2), S(8));
					const float  gap = S(14), inner = gw - S(16);
					const int    cols = (std::max)(1, static_cast<int>((inner + gap) / (S(150) + gap)));
					const float  tw = (inner - gap * (cols - 1)) / cols, th = tw * 0.80f, cellH = th + S(kLabelH) + gap;
					for (int k = 0; k <= sh.count; ++k) {
						const ImVec2 p = origin + ImVec2((k % cols) * (tw + gap), (k / cols) * cellH);
						if (k < sh.count ? FrameTile(gdl, sh.first + k, p, tw, th, k == g_pick, true) : BareTile(gdl, p, tw, th, g_pick >= sh.count, true)) {
							g_pick = k;
						}
					}
					const int rows = (sh.count + 1 + cols - 1) / cols;
					ImGui::SetCursorScreenPos(origin + ImVec2(0, rows * cellH));
					ImGui::Dummy(ImVec2(1, 1));
					if (g_scrollTo) {
						g_scrollTo = false;
						const float y = (g_pick / cols) * cellH;
						if (y < ImGui::GetScrollY() || y + cellH > ImGui::GetScrollY() + gh) {
							ImGui::SetScrollY((std::max)(0.0f, y - gh * 0.35f));
						}
					}
				}
				ImGui::EndChild();
				hit = MenuButtons("##hb", { { Lang::T("$HP_HangIt"), "ENTER" }, { Lang::T("$HP_Cancel"), "ESC" } }, cx, b.y - S(68), S(50));
				dl->PopClipRect();
			}
			ImGui::End();
			if (b.y + S(60) < H) {
				if (Overlay::UsingPad()) {
					HintLine(bg, W, b.y + S(22), { { -1, Lang::T("$HP_PadFrame") }, { -1, Lang::T("$HP_PadChoose") }, { -1, Lang::T("$HP_PadScroll") } });
				} else {
					HintLine(bg, W, b.y + S(22), { { 0, Lang::T("$HP_ChooseFrame") }, { 2, Lang::T("$HP_ScrollFrames") } });
				}
			}
			if (hit == 0) {
				Hang();
			} else if (hit == 1) {
				RequestClose();
			}
		}

		// ---- a framed puzzle on a wall: the frame menu, docked low so the frame on the wall stays in sight. The world
		// isn't blurred: choosing a frame from the strip changes it on the wall at once. Its size, how far off the wall,
		// moving it, taking it down.
		void ChangeTo(int a_style)
		{
			if (g_changing) {
				return;
			}
			g_changing = true;
			g_changeT = g_time;
			Puzzles::ChangeFrame(g_slot, g_ref, a_style, [](RE::ObjectRefHandle a_new) {
				std::lock_guard lk(g_mtx);
				g_changing = false;
				if (g_open && g_mode == Mode::Frame) {
					g_ref = a_new;
					if (auto r = a_new.get()) {
						g_frameIndex = Puzzles::FrameIndexOf(r->GetBaseObject());
					}
				}
			});
		}

		int WallShape() { return g_frameIndex >= 0 ? Frames::ShapeOf(g_frameIndex) : Frames::ClampShape(g_shape); }

		void StepFrame(int a_d)
		{
			const auto& sh = Frames::kShapes[WallShape()];
			const int   cur = g_frameIndex >= 0 ? Frames::StyleOf(g_frameIndex) : 0;
			ChangeTo((cur + a_d + sh.count) % sh.count);
			g_scrollTo = true;
		}

		void Resize(float a_d)
		{
			g_frameScale = std::clamp(std::round((g_frameScale + a_d) * 10.0f) / 10.0f, 0.3f, 3.0f);
			Puzzles::ScaleFrame(g_ref, g_frameScale);
		}

		void DrawFrameMenu()
		{
			auto*       bg = ImGui::GetBackgroundDrawList();
			const auto& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y, cx = W * 0.5f;
			if (g_changing && g_time - g_changeT > 4.0f) {
				g_changing = false;  // (it couldn't be changed: said so already)
			}
			// smoke along the bottom, the world clear above it
			const ImU32 z = Alpha(kBlack, 0.0f);
			bg->AddRectFilledMultiColor(ImVec2(0, H - S(430)), ImVec2(W, H), z, z, Alpha(kBlack, 0.9f), Alpha(kBlack, 0.9f));
			MakePreviewTextures();
			if (!g_ready && !g_error.empty()) {
				Loading(W, H);
				return;
			}
			const int   shape = WallShape();
			const auto& sh = Frames::kShapes[shape];
			const float top = H - S(352);
			TextC(bg, F.title, cx, top, kWhite, g_title, 0.01f, 0.9f);
			const std::string sub =
				g_frameIndex >= 0 ? Lang::F("$HP_FrameStatus", { Lang::FrameName(g_frameIndex), fmt::format("{:.0f}", g_frameScale * 100.0f) }) :
									Lang::F("$HP_NoFrameStatus", { fmt::format("{:.0f}", g_frameScale * 100.0f) });
			TextC(bg, F.tiny, cx, top + S(40), kGrey, Upper(sub), 0.3f, 0.8f);
			DiamondRule(bg, cx, top + S(64), S(540));
			// the strip of frames, each with this puzzle in it; the wheel scrolls it
			const float  gap = S(14), tw = S(150), th = tw * 0.80f, stripH = th + S(kLabelH) + S(18);
			const float  contentW = (sh.count + 1) * tw + sh.count * gap;
			const float  sw = (std::min)(W * 0.86f, contentW + S(8));
			const ImVec2 sp(cx - sw * 0.5f, top + S(80));
			BeginArea("##strip", sp, ImVec2(sw, stripH));
			ImGui::BeginChild("##s", ImVec2(sw, stripH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_HorizontalScrollbar);
			{
				if (ImGui::IsWindowHovered() && io.MouseWheel != 0.0f) {
					ImGui::SetScrollX(ImGui::GetScrollX() - io.MouseWheel * (tw + gap));
				}
				const int cur = g_frameIndex >= 0 ? Frames::StyleOf(g_frameIndex) : -1;
				if (g_scrollTo && cur >= 0) {
					g_scrollTo = false;
					ImGui::SetScrollX((std::max)(0.0f, cur * (tw + gap) - (sw - tw) * 0.5f));
				}
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 origin = ImGui::GetCursorScreenPos() + ImVec2(S(4), S(6));
				for (int k = 0; k < sh.count; ++k) {
					if (FrameTile(dl, sh.first + k, origin + ImVec2(k * (tw + gap), 0), tw, th, k == cur, !g_changing) && k != cur) {
						ChangeTo(k);
					}
				}
				if (BareTile(dl, origin + ImVec2(sh.count * (tw + gap), 0), tw, th, cur < 0, !g_changing) && cur >= 0) {
					ChangeTo(-1);  // no frame: the puzzle on its own board
				}
				ImGui::SetCursorScreenPos(origin + ImVec2(contentW, 0));
				ImGui::Dummy(ImVec2(1, th + S(kLabelH)));
			}
			ImGui::EndChild();
			ImGui::End();
			if (g_changing) {
				Spinner(bg, ImVec2(sp.x + sw + S(20), sp.y + th * 0.5f), S(7));
			}
			const int  slot = g_slot;
			const auto ref = g_ref;
			// Unframe (the puzzle on its own board), and back to the frame it was finished in
			enum Act { kSmaller, kLarger, kCloser, kFurther, kUnframe, kDefaultFrame, kMove, kTakeDown, kCloseMenu };
			const auto&      shp = Frames::kShapes[WallShape()];
			const int        defStyle = g_defaultStyle >= 0 ? std::clamp(g_defaultStyle, 0, shp.count - 1) : -1;
			const int        cur = g_frameIndex >= 0 ? Frames::StyleOf(g_frameIndex) : -1;
			std::vector<Btn> items{ { Lang::T("$HP_Smaller"), "-" }, { Lang::T("$HP_Larger"), "+" }, { Lang::T("$HP_Closer") }, { Lang::T("$HP_Further") } };
			std::vector<Act> acts{ kSmaller, kLarger, kCloser, kFurther };
			if (cur >= 0) {
				items.push_back({ Lang::T("$HP_Unframe"), nullptr, false, !g_changing });
				acts.push_back(kUnframe);
			}
			if (defStyle >= 0 && cur != defStyle) {
				items.push_back({ Lang::T("$HP_DefaultFrame"), nullptr, false, !g_changing });
				acts.push_back(kDefaultFrame);
			}
			items.push_back({ Lang::T("$HP_Move") });
			acts.push_back(kMove);
			items.push_back({ Lang::T("$HP_TakeDown"), nullptr, true });
			acts.push_back(kTakeDown);
			items.push_back({ Lang::T("$HP_Close"), "ESC" });
			acts.push_back(kCloseMenu);
			const int pressed = ButtonRow("##fb", items, cx, sp.y + stripH + S(10), S(24));
			const int hit = pressed < 0 ? -1 : static_cast<int>(acts[pressed]);
			switch (hit) {
			case kSmaller: Resize(-0.1f); break;
			case kLarger: Resize(0.1f); break;
			case kCloser: Puzzles::NudgeFrame(ref, -0.25f); break;
			case kFurther: Puzzles::NudgeFrame(ref, 0.25f); break;
			case kUnframe: ChangeTo(-1); break;
			case kDefaultFrame: ChangeTo(defStyle); g_scrollTo = true; break;
			case kMove:
				{
					const float scale = g_frameScale;
					RequestClose([slot, ref, scale] { Place::BeginFrame(slot, ref, scale); });
					break;
				}
			case kTakeDown: RequestClose([slot, ref] { Puzzles::TakeDown(slot, ref); }); break;
			case kCloseMenu: RequestClose(); break;
			default: break;
			}
			if (Overlay::UsingPad()) {
				HintLine(bg, W, H - S(42), { { -1, Lang::T("$HP_PadFrameWall") }, { -1, Lang::T("$HP_PadFrameSize") }, { -1, Lang::T("$HP_PadScroll") } });
			} else {
				HintLine(bg, W, H - S(42), { { 0, Lang::T("$HP_ChooseFrameWall") }, { 2, Lang::T("$HP_ScrollFrames") } });
			}
		}
	}

	void Register()
	{
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->Register(kMenuName, TableMenu::Create);
			spdlog::info("Table menu registered");
		}
	}

	void Open(int a_slot, RE::ObjectRefHandle a_box)
	{
		if (Begin(Mode::Puzzle, a_slot, a_box)) {
			Overlay::PlaySoundFile("open");
			Music::SetOn(true);
		}
	}

	void OpenFrame(int a_slot, RE::ObjectRefHandle a_frame) { Begin(Mode::Frame, a_slot, a_frame); }

	void OpenHang(int a_slot) { Begin(Mode::Hang, a_slot, {}); }

	bool IsOpen() { return g_open; }

	// Letters for every language: the mod's fonts (or ones a translation names) hold what they have, and what they
	// lack - Cyrillic, Greek, Chinese, Japanese, Korean ... - comes from Windows' own fonts, merged in. Only the
	// characters needed go into the atlas: the translation's, and the titles of the puzzles shown (a new one with
	// letters not there yet has the fonts built again before the next frame).
	namespace
	{
		std::set<char32_t> g_extraChars;    // beyond the ranges every build has (titles' CJK and the like)
		std::atomic<bool>  g_fontsDirty{ false };
		ImVector<ImWchar>  g_mainRanges, g_westRanges, g_hanRanges, g_kanaRanges, g_hangulRanges;

		bool AlwaysThere(char32_t a_c)
		{
			return a_c < 0x250 || (a_c >= 0x370 && a_c < 0x530) || (a_c >= 0x2000 && a_c < 0x2070) || (a_c >= 0x20A0 && a_c < 0x20C0);
		}

		void Need(const std::string& a_text)
		{
			for (const char32_t c : Lang::Decode(a_text)) {
				if (!AlwaysThere(c) && c < 0x10000 && g_extraChars.insert(c).second) {
					g_fontsDirty = true;
				}
			}
		}

		std::filesystem::path WindowsFonts()
		{
			wchar_t dir[MAX_PATH]{};
			const UINT n = ::GetWindowsDirectoryW(dir, MAX_PATH);
			return n ? std::filesystem::path(dir) / L"Fonts" : std::filesystem::path(L"C:\\Windows\\Fonts");
		}
	}

	void NeedGlyphs(const std::string& a_text) { Need(a_text); }
	bool TakeFontRebuild() { return g_fontsDirty.exchange(false); }

	void SetupUi(float a_screenH)
	{
		auto& io = ImGui::GetIO();
		g_ui = (std::max)(0.6f, a_screenH / 1080.0f) * Config::Get().uiScale;
		std::error_code ec;
		const auto      dir = std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\Fonts"), ec);

		// the characters: Latin (and its extensions), Greek, Cyrillic, punctuation, always; and every one the
		// translation and the titles use
		for (const char32_t c : Lang::AllText()) {
			if (!AlwaysThere(c) && c < 0x10000) {
				g_extraChars.insert(c);
			}
		}
		g_fontsDirty = false;
		static constexpr ImWchar kWest[] = { 0x0020, 0x024F, 0x0370, 0x052F, 0x2000, 0x206F, 0x20A0, 0x20BF, 0 };
		{
			ImFontGlyphRangesBuilder b;
			b.AddRanges(kWest);
			for (const char32_t c : g_extraChars) {
				b.AddChar(static_cast<ImWchar>(c));
			}
			g_mainRanges.clear();
			b.BuildRanges(&g_mainRanges);
			ImFontGlyphRangesBuilder w;
			w.AddRanges(kWest);
			g_westRanges.clear();
			w.BuildRanges(&g_westRanges);
		}
		// the East Asian ones, by script (each from the Windows font made for it)
		ImFontGlyphRangesBuilder han, kana, hangul;
		bool                     anyHan = false, anyKana = false, anyHangul = false;
		for (const char32_t c : g_extraChars) {
			if ((c >= 0x3040 && c < 0x3100) || (c >= 0x31F0 && c < 0x3200) || (c >= 0xFF65 && c < 0xFFA0)) {
				kana.AddChar(static_cast<ImWchar>(c)), anyKana = true;
			} else if ((c >= 0x1100 && c < 0x1200) || (c >= 0x3130 && c < 0x3190) || (c >= 0xAC00 && c < 0xD7B0)) {
				hangul.AddChar(static_cast<ImWchar>(c)), anyHangul = true;
			} else {
				han.AddChar(static_cast<ImWchar>(c)), anyHan = true;  // (CJK ideographs, CJK punctuation, full-width forms, the rest)
			}
		}
		g_hanRanges.clear(), g_kanaRanges.clear(), g_hangulRanges.clear();
		han.BuildRanges(&g_hanRanges);
		kana.BuildRanges(&g_kanaRanges);
		hangul.BuildRanges(&g_hangulRanges);

		const auto win = WindowsFonts();
		auto       firstOf = [&](std::initializer_list<const wchar_t*> a_files) -> std::filesystem::path {
            for (const auto* f : a_files) {
                if (std::filesystem::exists(win / f, ec)) {
                    return win / f;
                }
            }
            return {};
		};
		const auto segoe = firstOf({ L"segoeui.ttf", L"arial.ttf", L"tahoma.ttf" });
		const auto yahei = firstOf({ L"msyh.ttc", L"msyh.ttf", L"simsun.ttc", L"msjh.ttc" });
		const auto yugoth = firstOf({ L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc" });
		const auto malgun = firstOf({ L"malgun.ttf", L"gulim.ttc" });

		// a font from the mod's Fonts folder (or one a translation names), with the Windows fonts merged in under it
		auto font = [&](std::string_view a_role, const wchar_t* a_file, float a_size) -> ImFont* {
			std::filesystem::path path = dir / a_file;
			if (const auto own = Lang::Font(a_role); !own.empty()) {
				if (const auto p = dir / Art::FromUtf8(own); std::filesystem::exists(p, ec)) {
					path = p;
				} else {
					spdlog::warn("Translation font {} isn't in Hearthpuzzle\\Fonts: the mod's own is used", own);
				}
			}
			if (!std::filesystem::exists(path, ec)) {
				return nullptr;
			}
			ImFontConfig fc;
			fc.OversampleH = 2;
			fc.OversampleV = 1;
			ImFont* f = io.Fonts->AddFontFromFileTTF(Art::ToUtf8(path).c_str(), a_size * g_ui, &fc, g_mainRanges.Data);
			auto merge = [&](const std::filesystem::path& a_path, const ImVector<ImWchar>& a_ranges, bool a_any) {
				if (!f || !a_any || a_path.empty() || a_ranges.empty()) {
					return;
				}
				ImFontConfig mc;
				mc.MergeMode = true;
				mc.OversampleH = 1;
				mc.OversampleV = 1;
				io.Fonts->AddFontFromFileTTF(Art::ToUtf8(a_path).c_str(), a_size * g_ui, &mc, a_ranges.Data);
			};
			merge(segoe, g_westRanges, true);  // (the Greek and Cyrillic the mod's fonts don't have)
			merge(yugoth, g_kanaRanges, anyKana);
			merge(malgun, g_hangulRanges, anyHangul);
			merge(yahei, g_hanRanges, anyHan);
			merge(yugoth, g_hanRanges, anyHan && yahei.empty());
			return f;
		};
		F.sans = font("Text", L"BarlowCondensed-Medium.ttf", 19.0f);
		if (!F.sans) {
			ImFontConfig cfg;
			cfg.SizePixels = 15.0f * g_ui;
			F.sans = io.Fonts->AddFontDefault(&cfg);
		}
		F.tiny = font("Text", L"BarlowCondensed-Medium.ttf", 15.0f);
		F.key = font("Keys", L"BarlowCondensed-SemiBold.ttf", 13.0f);
		F.menu = font("Text", L"BarlowCondensed-Medium.ttf", 22.0f);
		F.toast = font("Text", L"BarlowCondensed-Medium.ttf", 44.0f);
		F.title = font("Title", L"IMFellEnglishSC-Regular.ttf", 30.0f);
		spdlog::info("Fonts: {} characters beyond Latin, Greek and Cyrillic ({})", g_extraChars.size(), Lang::Language());
		for (ImFont** f : { &F.tiny, &F.key, &F.menu, &F.toast, &F.title }) {
			if (!*f) {
				*f = F.sans;
			}
		}
		io.FontDefault = F.sans;

		auto& st = ImGui::GetStyle();
		st = ImGuiStyle();
		st.WindowBorderSize = 0.0f;
		st.ChildBorderSize = 0.0f;
		st.ScrollbarSize = 8.0f;
		st.ScrollbarRounding = 4.0f;
		st.ScaleAllSizes(g_ui);
		auto* c = st.Colors;
		c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
		c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
		c[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kWhite);
		c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
		c[ImGuiCol_ScrollbarGrab] = ImVec4(0.95f, 0.93f, 0.91f, 0.18f);
		c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.95f, 0.93f, 0.91f, 0.32f);
		c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.95f, 0.93f, 0.91f, 0.45f);
	}

	// Placing: smoke along the bottom, what's being placed, where it stands, and the keys, as the game's prompts
	bool RightStickIsCamera()
	{
		std::lock_guard lk(g_mtx);
		return g_open && g_mode == Mode::Puzzle && g_ready && !g_sizeOpen && !g_complete;
	}

	void DrawPlaceHint()
	{
		Place::Hint h;
		if (!Place::GetHint(h) || !F.sans) {
			return;
		}
		auto*       dl = ImGui::GetBackgroundDrawList();
		const auto& io = ImGui::GetIO();
		const float W = io.DisplaySize.x, H = io.DisplaySize.y, cx = W * 0.5f;
		const ImU32 z = Alpha(kBlack, 0.0f);
		dl->AddRectFilledMultiColor(ImVec2(0, H - S(230)), ImVec2(W, H), z, z, Alpha(kBlack, 0.75f), Alpha(kBlack, 0.75f));
		const float top = H - S(176);
		TextC(dl, F.tiny, cx, top, kGrey, Upper(Lang::T(h.frame ? "$HP_Hanging" : "$HP_SettingDown")), 0.32f, 0.8f);
		NeedGlyphs(h.title);
		TextC(dl, F.title, cx, top + S(18), kWhite, h.title, 0.01f, 0.9f);
		DiamondRule(dl, cx, top + S(60), S(460));
		if (h.frame) {
			const auto line = Lang::F("$HP_PlaceStatus", { h.frameName, std::to_string(h.frameNo), std::to_string(h.frameCount), fmt::format("{:.0f}", h.scale * 100.0f),
				fmt::format("{:+.2f}", h.distance) });
			TextC(dl, F.tiny, cx, top + S(72), kWhite, Upper(line), 0.24f, 0.8f);
		}
		if (!h.why.empty()) {
			TextC(dl, F.sans, cx, top + S(h.frame ? 96 : 76), IM_COL32(244, 185, 169, 255), h.why, 0.05f, 0.9f);
		}
		// the prompts: a mouse or keys, then what they do
		struct Prompt
		{
			int                      mouse;  // -1 none, 0 left, 1 right, 2 wheel
			std::vector<const char*> keys;
			std::string              what;
		};
		std::vector<Prompt> ps;
		const int           r = Config::Get().resizeWith;
		if (Overlay::UsingPad()) {
			if (h.frame) {
				ps.push_back({ -1, { "RT" }, Lang::T("$HP_HangIt") });
				ps.push_back({ -1, { "LB", "RB" }, Lang::T("$HP_Size") });
				ps.push_back({ -1, { "LEFT", "RIGHT" }, Lang::T("$HP_Frame") });
				ps.push_back({ -1, { "UP", "DOWN" }, Lang::T("$HP_OffWall") });
			} else {
				ps.push_back({ -1, { "RT" }, Lang::T("$HP_PutHere") });
				ps.push_back({ -1, { "LB", "RB" }, Lang::T("$HP_TurnIt") });
			}
			ps.push_back({ -1, { "B" }, Lang::T("$HP_Cancel") });
		} else if (h.frame) {
			ps.push_back({ 0, {}, Lang::T("$HP_HangIt") });
			ps.push_back({ r == 1 ? -1 : 2, r == 2 ? std::vector<const char*>{} : std::vector<const char*>{ "LEFT", "RIGHT" }, Lang::T("$HP_Size") });
			ps.push_back({ r == 1 ? -1 : 2, r == 2 ? std::vector<const char*>{ "SHIFT" } : std::vector<const char*>{ "SHIFT", "LEFT", "RIGHT" }, Lang::T("$HP_Frame") });
			ps.push_back({ -1, { "UP", "DOWN" }, Lang::T("$HP_OffWall") });
		} else {
			ps.push_back({ 0, {}, Lang::T("$HP_PutHere") });
			ps.push_back({ 2, { "LEFT", "RIGHT" }, Lang::T("$HP_TurnIt") });
		}
		if (!Overlay::UsingPad()) {
			ps.push_back({ 1, { "ESC" }, Lang::T("$HP_Cancel") });
		}
		const float iw = S(15), g = S(6), sep = S(34);
		auto        width = [&](const Prompt& p) {
            float w = p.mouse >= 0 ? iw + g : 0.0f;
            for (const char* k : p.keys) {
                w += KeyCapW(k) + g;
            }
            return w + S(3) + MeasureC(F.sans, p.what, 0.05f);
		};
		float total = 0.0f;
		for (const auto& p : ps) {
			total += width(p);
		}
		total += sep * static_cast<float>(ps.size() - 1);
		float       x = cx - total * 0.5f;
		const float y = H - S(46), mid = y + S(11);
		for (const auto& p : ps) {
			if (p.mouse >= 0) {
				MouseIcon(dl, ImVec2(x, y), p.mouse, kGrey);
				x += iw + g;
			}
			for (const char* k : p.keys) {
				KeyCap(dl, ImVec2(x, mid), k, kGrey);
				x += KeyCapW(k) + g;
			}
			x += S(3);
			x += Text(dl, F.sans, ImVec2(x, mid - F.sans->FontSize * 0.5f), kGrey, p.what, 0.05f, 0.9f) - 0.05f * F.sans->FontSize + sep;
		}
	}

	// 0.3.1 and 0.3.2 hushed the world by setting every sound category's volume to 0 while the table was open, and that
	// could leave the game silent. Any category still at 0 that isn't one of the audio menu's sliders goes back to full
	// (theirs are the player's own settings: left as they are, and said in the log). Main thread, on each load.
	void RepairSound()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			return;
		}
		int fixed = 0;
		for (auto* c : dh->GetFormArray<RE::BGSSoundCategory>()) {
			if (!c || c->GetCategoryVolume() > 0.0001f) {
				continue;
			}
			if (c->IsMenuCategory()) {
				spdlog::warn("Sound: the \"{}\" slider ({:08X}) is at 0 in the game's audio settings", c->GetFullName(), c->GetFormID());
				continue;
			}
			c->SetCategoryVolume(1.0f);
			++fixed;
		}
		if (fixed > 0) {
			spdlog::info("Sound: {} sound categories were silent and are back at full volume", fixed);
		}
	}

	void Housekeeping()
	{
		std::vector<void*> trash;
		{
			std::lock_guard lk(g_mtx);
			trash.swap(g_trash);
		}
		for (auto* t : trash) {
			Overlay::ReleaseTexture(t);
		}
	}

	void DrawUi()
	{
		std::lock_guard lk(g_mtx);
		if (!g_open) {
			return;
		}
		g_time += ImGui::GetIO().DeltaTime;
		if (!g_pixels.empty() && !g_tex) {
			g_tex = Overlay::CreatePictureTexture(g_pw, g_ph, g_pixels.data());
			g_pixels.clear();
			g_pixels.shrink_to_fit();
			if (!g_tex) {
				g_error = Lang::T("$HP_NoTexture");
			}
		}
		for (const int k : Overlay::TakeKeys()) {
			if (g_sizeOpen && g_mode == Mode::Puzzle) {  // (the difficulty chooser has the keys)
				if (k == kEsc || k == kD) {
					g_sizeOpen = false;
				} else if (k >= k1 && k < k1 + 4) {
					Recut(k - k1);
				} else if (k == kUp || k == kDown) {
					for (int step = 0; step < 4; ++step) {  // (past the size it is now)
						g_sizeFocus = (g_sizeFocus + (k == kDown ? 1 : 3)) % 4;
						if (g_sizeFocus != g_size) {
							break;
						}
					}
				} else if (k == kEnter && g_sizeFocus != g_size) {
					Recut(g_sizeFocus);
				}
			} else if (k == kEsc) {  // (Esc only: Tab is the game's, and too easy to hit)
				RequestClose();
			} else if (g_mode == Mode::Puzzle && g_ready) {
				if (g_complete) {
					if (k == kEnter) {
						FrameIt();
					}
				} else if (k == kSpace) {
					ToggleGhost();
				} else if (k == kE) {
					GatherEdges();
				} else if (k == kF) {
					FitView();
				} else if (k == kL) {
					g_lid = !g_lid;
				} else if (k == kR) {
					NextTableFrame(1);
				} else if (k == kB) {
					NextBackground();
				} else if (k == kD) {
					OpenSizes();
				} else if (k == kLeft || k == kRight) {
					NextTableFrame(k == kLeft ? -1 : 1);
				} else if (k == kUp) {
					FitView();
				} else if (k == kDown && g_3d) {
					ToggleTopDown();
				} else if (k == kT && g_3d) {
					ToggleTopDown();
				}
			} else if (g_mode == Mode::Hang && g_ready) {
				if (k == kEnter) {
					Hang();
				} else if (k == kLeft || k == kRight) {
					StepPick(k == kLeft ? -1 : 1);
				}
			} else if (g_mode == Mode::Frame && g_ready) {
				if (k == kLeft || k == kRight) {
					StepFrame(k == kLeft ? -1 : 1);
				} else if (k == kMinus || k == kNumMinus || k == kDown) {
					Resize(-0.1f);
				} else if (k == kEquals || k == kNumPlus || k == kUp) {
					Resize(0.1f);
				}
			}
		}
		switch (g_mode) {
		case Mode::Puzzle: DrawPuzzle(); break;
		case Mode::Hang: DrawHang(); break;
		case Mode::Frame: DrawFrameMenu(); break;
		default: break;
		}
	}
}
