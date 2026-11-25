// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Table.h"

#include "Art.h"
#include "Config.h"
#include "Dds.h"
#include "Frames.h"
#include "Overlay.h"
#include "Pictures.h"
#include "Place.h"
#include "Puzzles.h"
#include "../sim/Jigsaw.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

namespace Table
{
	namespace
	{
		constexpr const char* kMenuName = "HearthpuzzleTable";
		constexpr int         kEsc = 0x01, kTab = 0x0F, kSpace = 0x39, kE = 0x12, kF = 0x21;

		enum class Mode
		{
			None,
			Puzzle,
			Frame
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

		// the frame menu: Hearthframe's pictures of the frames (its FramePreviews), for changing the frame
		struct Preview
		{
			std::vector<std::uint8_t> px;
			int                       w = 0, h = 0;
			void*                     tex = nullptr;
		};
		std::map<int, Preview> g_previews;  // frame index -> picture
		int                    g_frameIndex = -1;  // the frame it hangs in now
		bool                   g_choosing = false;  // the frame list open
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
		int   g_flash = -1;  // a group that just snapped: it glows a moment
		float g_flashT = 0.0f;
		bool  g_ghost = false;  // the picture faintly on the board
		bool  g_lid = true;     // the box's picture in a corner
		bool  g_complete = false;
		float g_completeT = 0.0f;
		float g_time = 0.0f;
		std::atomic<bool> g_closing{ false };

		ImFont* g_fontTitle = nullptr;
		ImFont* g_fontUi = nullptr;
		ImFont* g_fontBold = nullptr;

		// ------------------------------------------------------------------ the menu: pauses the game, blurs it
		bool g_blurred = false, g_hidHud = false;

		class TableMenu : public RE::IMenu
		{
		public:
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
					if (!g_blurred) {
						g_blurred = true;
						if (auto* blur = RE::UIBlurManager::GetSingleton()) {
							blur->IncrementBlurCount();
						}
					}
					if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsShowingMenus()) {
						ui->ShowMenus(false);  // the HUD steps aside
						g_hidHud = true;
					}
					break;
				case RE::UI_MESSAGE_TYPE::kHide:
				case RE::UI_MESSAGE_TYPE::kForceHide:
					if (g_hidHud) {
						g_hidHud = false;
						if (auto* ui = RE::UI::GetSingleton()) {
							ui->ShowMenus(true);
						}
					}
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
				g_choosing = false;
				g_drag = -1;
				g_panning = false;
				++g_token;
			}
			if (keep) {
				Puzzles::SaveProgress(slot, std::move(state), cols, rows, shape);
			}
			Overlay::SetOpen(false);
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
		void Load(std::uint32_t a_token, Puzzles::View a_v, bool a_frame)
		{
			std::thread([a_token, v = std::move(a_v), a_frame] {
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
				}
				// the frame menu: Hearthframe's pictures of the frames of this shape
				std::map<int, Preview> previews;
				if (a_frame) {
					std::error_code ec;
					const auto      dir = std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthframe\\FramePreviews"), ec);
					const auto&     sh = Frames::kShapes[Frames::ClampShape(v.shape)];
					for (int i = sh.first; i < sh.first + sh.count; ++i) {
						int         w = 0, h = 0;
						bool        nf = false;
						std::string e2;
						auto*       px = Dds::DecodePicture(dir / (std::string(Frames::kStems[i]) + ".png"), w, h, e2, nf);
						if (px) {
							Preview pv;
							pv.w = w;
							pv.h = h;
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
					g_error = fmt::format("The picture for this puzzle couldn't be read:\n{}\n({})", v.picture, err);
					spdlog::error("Table: {} {}", v.picture, err);
					return;
				}
				g_pixels = std::move(pic.rgba);
				g_pw = pic.w;
				g_ph = pic.h;
				g_shape = pic.shape;
				if (!a_frame) {
					g_puzzle = std::move(pz);
					g_started = started;
					g_complete = g_puzzle.Complete();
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
				Art::Notify("It's empty");
				return false;
			}
			std::uint32_t token = 0;
			{
				std::lock_guard lk(g_mtx);
				g_mode = a_mode;
				g_slot = a_slot;
				g_ref = a_ref;
				g_title = v.title;
				g_error.clear();
				g_ready = false;
				g_complete = false;
				g_started = false;
				g_drag = -1;
				g_flash = -1;
				g_ghost = false;
				g_open = true;
				g_closing = false;
				token = ++g_token;
				g_frameScale = 1.0f;
				g_frameIndex = -1;
				g_choosing = false;
				if (auto ref = a_ref.get()) {
					g_frameScale = ref->GetReferenceRuntimeData().refScale / 100.0f;
					g_frameIndex = Puzzles::FrameIndexOf(ref->GetBaseObject());
				}
			}
			Overlay::SetOpen(true);
			ShowMenu(true);
			Load(token, std::move(v), a_mode == Mode::Frame);
			return true;
		}

		// ------------------------------------------------------------------ drawing (render thread, g_mtx held)
		ImVec2 ToScreen(jig::V2 a_b)
		{
			const auto& io = ImGui::GetIO();
			return { (a_b.x - g_cx) * g_zoom + io.DisplaySize.x * 0.5f, (a_b.y - g_cy) * g_zoom + io.DisplaySize.y * 0.5f };
		}

		jig::V2 ToBoard(ImVec2 a_s)
		{
			const auto& io = ImGui::GetIO();
			return { (a_s.x - io.DisplaySize.x * 0.5f) / g_zoom + g_cx, (a_s.y - io.DisplaySize.y * 0.5f) / g_zoom + g_cy };
		}

		void FitView()
		{
			const auto& io = ImGui::GetIO();
			const auto  tmin = g_puzzle.TableMin(), tmax = g_puzzle.TableMax();
			const float top = 70.0f * (std::max)(1.0f, io.DisplaySize.y / 1080.0f) * Config::Get().uiScale;
			const float w = tmax.x - tmin.x, h = tmax.y - tmin.y;
			g_fitZoom = (std::min)(io.DisplaySize.x * 0.97f / w, (io.DisplaySize.y - top) * 0.96f / h);
			g_zoom = g_fitZoom;
			g_cx = (tmin.x + tmax.x) * 0.5f;
			g_cy = (tmin.y + tmax.y) * 0.5f - top * 0.5f / g_zoom;
		}

		std::uint32_t PieceTint(int a_i)
		{
			// each piece a hair lighter or darker, as card is
			std::uint32_t h = static_cast<std::uint32_t>(a_i) * 2654435761u;
			h ^= h >> 15;
			const int v = 244 + static_cast<int>(h % 12);
			return IM_COL32(v, v, v, 255);
		}

		void DrawTable(ImDrawList* a_dl)
		{
			const auto& io = ImGui::GetIO();
			// the room dimmed behind the table
			a_dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(8, 6, 4, 120));
			const auto  tmin = g_puzzle.TableMin(), tmax = g_puzzle.TableMax();
			const float pad = 0.02f * (tmax.x - tmin.x);
			const ImVec2 a = ToScreen({ tmin.x - pad, tmin.y - pad }), b = ToScreen({ tmax.x + pad, tmax.y + pad });
			const float  round = 18.0f * g_zoom / g_fitZoom;
			// the wooden edge, then the felt
			a_dl->AddRectFilled(a - ImVec2(10, 10), b + ImVec2(10, 10), IM_COL32(58, 36, 20, 255), round + 6.0f);
			a_dl->AddRect(a - ImVec2(10, 10), b + ImVec2(10, 10), IM_COL32(120, 84, 46, 255), round + 6.0f, 0, 2.0f);
			a_dl->AddRectFilledMultiColor(a, b, IM_COL32(34, 66, 54, 255), IM_COL32(30, 60, 50, 255), IM_COL32(22, 46, 38, 255), IM_COL32(26, 52, 43, 255));
			// the board where the picture goes
			const ImVec2 b0 = ToScreen({ 0.0f, 0.0f }), b1 = ToScreen({ g_puzzle.BoardW(), g_puzzle.BoardH() });
			a_dl->AddRectFilled(b0, b1, IM_COL32(18, 36, 30, 255));
			if (g_ghost && g_tex) {
				a_dl->AddImage(TexId(g_tex), b0, b1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 60));
			}
			a_dl->AddRect(b0 - ImVec2(2, 2), b1 + ImVec2(2, 2), IM_COL32(200, 170, 110, 90), 0.0f, 0, 1.5f);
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
					a_dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(20, 14, 8, 150), ImDrawFlags_Closed, 1.0f);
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

		void TopBar()
		{
			const auto& io = ImGui::GetIO();
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 10.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
			ImGui::SetNextWindowBgAlpha(0.82f);
			ImGui::Begin("##top", nullptr,
				ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
					ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
			if (g_fontTitle) {
				ImGui::PushFont(g_fontTitle);
			}
			ImGui::TextColored(ImVec4(0.95f, 0.84f, 0.58f, 1.0f), "%s", g_title.c_str());
			if (g_fontTitle) {
				ImGui::PopFont();
			}
			const int total = static_cast<int>(g_puzzle.Pieces().size());
			ImGui::SameLine();
			ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().ItemSpacing.y);
			ImGui::TextDisabled("  %d of %d pieces joined", g_puzzle.Placed(), total);
			if (ImGui::Button(g_ghost ? "Hide picture (Space)" : "Show picture (Space)")) {
				g_ghost = !g_ghost;
			}
			ImGui::SameLine();
			if (ImGui::Button(g_lid ? "Hide box lid" : "Box lid")) {
				g_lid = !g_lid;
			}
			ImGui::SameLine();
			if (ImGui::Button("Gather edges (E)")) {
				g_puzzle.GatherEdges();
				g_started = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Whole table (F)")) {
				FitView();
			}
			ImGui::SameLine();
			ImGui::TextDisabled(" | ");
			ImGui::SameLine();
			if (ImGui::Button("Pack up")) {
				const int  slot = g_slot;
				const auto ref = g_ref;
				RequestClose([slot, ref] { Puzzles::PackUp(slot, ref); });
			}
			ImGui::SameLine();
			if (ImGui::Button("Stop for now (Esc)")) {
				RequestClose();
			}
			ImGui::End();
		}

		void LidCorner()
		{
			if (!g_lid || !g_tex) {
				return;
			}
			const auto& io = ImGui::GetIO();
			const float aspect = Frames::Aspect(g_shape);
			const float h = io.DisplaySize.y * 0.16f;
			const float w = (std::min)(io.DisplaySize.x * 0.16f, h * aspect);
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 14.0f, io.DisplaySize.y - 14.0f), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
			ImGui::SetNextWindowBgAlpha(0.9f);
			ImGui::Begin("##lid", nullptr,
				ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
					ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
			ImGui::Image(TexId(g_tex), ImVec2(w, w / aspect));
			ImGui::End();
		}

		void Finished()
		{
			const auto& io = ImGui::GetIO();
			const float t = std::clamp((g_time - g_completeT) / 0.6f, 0.0f, 1.0f);
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.82f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
			ImGui::SetNextWindowBgAlpha(0.88f * t);
			ImGui::Begin("##done", nullptr,
				ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
					ImGuiWindowFlags_NoNav);
			if (g_fontTitle) {
				ImGui::PushFont(g_fontTitle);
			}
			ImGui::TextColored(ImVec4(0.98f, 0.86f, 0.55f, t), "Finished!");
			if (g_fontTitle) {
				ImGui::PopFont();
			}
			ImGui::Text("All %d pieces of \"%s\" are in place.", static_cast<int>(g_puzzle.Pieces().size()), g_title.c_str());
			if (ImGui::Button("Frame it")) {
				const int  slot = g_slot;
				const auto ref = g_ref;
				RequestClose([slot, ref] { Puzzles::Finish(slot, ref); });
			}
			ImGui::SameLine();
			ImGui::TextDisabled("  (it goes into your pack, ready to hang)");
			ImGui::End();
		}

		void PlayInput()
		{
			auto&      io = ImGui::GetIO();
			const bool overUi = ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsAnyItemHovered() || ImGui::IsAnyItemActive();
			const auto mouse = ToBoard(io.MousePos);
			// zoom about the pointer
			if (!overUi && io.MouseWheel != 0.0f) {
				g_zoom = std::clamp(g_zoom * std::pow(1.15f, io.MouseWheel), g_fitZoom * 0.6f, g_fitZoom * 10.0f);
				const auto after = ToBoard(io.MousePos);
				g_cx += mouse.x - after.x;
				g_cy += mouse.y - after.y;
			}
			// the table moved: the right (or middle) mouse button held
			if (!overUi && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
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
				const int i = g_puzzle.PieceAt(mouse);
				if (i >= 0) {
					g_drag = g_puzzle.Pieces()[i].group;
					g_puzzle.Raise(g_drag);
					const auto pos = g_puzzle.Groups()[g_drag].pos;
					g_grab = { mouse.x - pos.x, mouse.y - pos.y };
					g_started = true;
					Overlay::PlaySoundFile("pick");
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

		void DrawPuzzle()
		{
			auto* dl = ImGui::GetBackgroundDrawList();
			if (!g_ready || !g_tex) {
				const auto& io = ImGui::GetIO();
				dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(8, 6, 4, 140));
				ImGui::SetNextWindowPos(io.DisplaySize * 0.5f, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
				ImGui::Begin("##loading", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
				if (!g_error.empty()) {
					ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.5f, 1.0f), "%s", g_error.c_str());
					if (ImGui::Button("Close")) {
						RequestClose();
					}
				} else {
					ImGui::Text("Tipping the pieces out of the box...");
				}
				ImGui::End();
				return;
			}
			if (g_fit) {
				g_fit = false;
				FitView();
			}
			DrawTable(dl);
			DrawPieces(dl);
			TopBar();
			LidCorner();
			if (g_complete) {
				Finished();
			}
			PlayInput();
		}

		// A framed puzzle on a wall, as Hearthframe's frame menu: change the frame, its size, how far off the wall, move it,
		// take it down
		void DrawFrameMenu()
		{
			const auto& io = ImGui::GetIO();
			ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(8, 6, 4, 110));
			// the pictures of the frames, made textures here
			for (auto& [i, p] : g_previews) {
				if (!p.tex && !p.px.empty()) {
					p.tex = Overlay::CreatePictureTexture(p.w, p.h, p.px.data());
					p.px.clear();
					p.px.shrink_to_fit();
				}
			}
			ImGui::SetNextWindowPos(io.DisplaySize * 0.5f, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
			ImGui::SetNextWindowBgAlpha(0.92f);
			ImGui::Begin("##frame", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
			if (g_fontTitle) {
				ImGui::PushFont(g_fontTitle);
			}
			ImGui::TextColored(ImVec4(0.95f, 0.84f, 0.58f, 1.0f), "%s", g_title.c_str());
			if (g_fontTitle) {
				ImGui::PopFont();
			}
			const int   slot = g_slot;
			const auto  ref = g_ref;
			const int   shape = g_frameIndex >= 0 ? Frames::ShapeOf(g_frameIndex) : g_shape;
			const auto& sh = Frames::kShapes[shape];
			if (g_frameIndex >= 0) {
				ImGui::TextDisabled("In a %s frame (%s)", Frames::kStyleNames[g_frameIndex], sh.name);
			}
			if (!g_choosing) {
				if (g_tex) {
					const float h = io.DisplaySize.y * 0.32f;
					const float w = (std::min)(io.DisplaySize.x * 0.32f, h * Frames::Aspect(shape));
					ImGui::Image(TexId(g_tex), ImVec2(w, w / Frames::Aspect(shape)));
				} else if (!g_error.empty()) {
					ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.5f, 1.0f), "%s", g_error.c_str());
				}
				if (ImGui::Button("Change frame")) {
					g_choosing = true;
				}
				ImGui::SameLine();
				ImGui::TextDisabled("Size %.0f%%", g_frameScale * 100.0f);
				ImGui::SameLine();
				if (ImGui::Button(" - ##size")) {
					g_frameScale = std::clamp(std::round((g_frameScale - 0.1f) * 10.0f) / 10.0f, 0.3f, 3.0f);
					Puzzles::ScaleFrame(ref, g_frameScale);
				}
				ImGui::SameLine();
				if (ImGui::Button(" + ##size")) {
					g_frameScale = std::clamp(std::round((g_frameScale + 0.1f) * 10.0f) / 10.0f, 0.3f, 3.0f);
					Puzzles::ScaleFrame(ref, g_frameScale);
				}
				ImGui::SameLine();
				if (ImGui::Button("Closer")) {
					Puzzles::NudgeFrame(ref, -0.25f);
				}
				ImGui::SameLine();
				if (ImGui::Button("Further")) {
					Puzzles::NudgeFrame(ref, 0.25f);
				}
				const float scale = g_frameScale;
				if (ImGui::Button("Move")) {
					RequestClose([slot, ref, scale] { Place::BeginFrame(slot, ref, scale); });
				}
				ImGui::SameLine();
				if (ImGui::Button("Take down")) {
					RequestClose([slot, ref] { Puzzles::TakeDown(slot, ref); });
				}
				ImGui::SameLine();
				if (ImGui::Button("Close (Esc)")) {
					RequestClose();
				}
			} else {
				// the frames of this shape, Hearthframe's pictures of them
				ImGui::TextUnformatted("Choose a frame:");
				const float cardW = io.DisplaySize.x * (shape == 0 ? 0.085f : 0.065f);
				const int   perRow = shape == 0 ? 6 : 7;
				ImGui::BeginChild("##frames", ImVec2(cardW * perRow + ImGui::GetStyle().ItemSpacing.x * (perRow + 1), io.DisplaySize.y * 0.5f), false);
				for (int k = 0; k < sh.count; ++k) {
					const int i = sh.first + k;
					if (k % perRow != 0) {
						ImGui::SameLine();
					}
					ImGui::BeginGroup();
					ImGui::PushID(i);
					const bool current = i == g_frameIndex;
					const auto it = g_previews.find(i);
					bool       clicked = false;
					if (it != g_previews.end() && it->second.tex) {
						const float ph = cardW * it->second.h / (std::max)(1, it->second.w);
						if (current) {
							ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.49f, 0.28f, 1.0f));
						}
						clicked = ImGui::ImageButton("##pv", TexId(it->second.tex), ImVec2(cardW, ph));
						if (current) {
							ImGui::PopStyleColor();
						}
					} else {
						clicked = ImGui::Button(current ? "(this one)" : "(no picture)", ImVec2(cardW, cardW * 0.7f));
					}
					ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cardW);
					ImGui::TextDisabled("%s", Frames::kStyleNames[i]);
					ImGui::PopTextWrapPos();
					ImGui::PopID();
					ImGui::EndGroup();
					if (clicked && !current) {
						const int style = k;
						Puzzles::ChangeFrame(slot, ref, style, [](RE::ObjectRefHandle a_new) {
							std::lock_guard lk(g_mtx);
							if (g_open && g_mode == Mode::Frame) {
								g_ref = a_new;
								if (auto r = a_new.get()) {
									g_frameIndex = Puzzles::FrameIndexOf(r->GetBaseObject());
								}
							}
						});
						g_choosing = false;
					}
				}
				ImGui::EndChild();
				if (ImGui::Button("Back")) {
					g_choosing = false;
				}
			}
			ImGui::End();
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
		}
	}

	void OpenFrame(int a_slot, RE::ObjectRefHandle a_frame) { Begin(Mode::Frame, a_slot, a_frame); }

	bool IsOpen() { return g_open; }

	void SetupUi(float a_screenH)
	{
		auto&       io = ImGui::GetIO();
		const float scale = (std::max)(1.0f, a_screenH / 1080.0f) * Config::Get().uiScale;
		std::error_code ec;
		const auto  dir = std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\Fonts"), ec);
		auto        font = [&](const wchar_t* a_file, float a_size) -> ImFont* {
			const auto path = dir / a_file;
			if (!std::filesystem::exists(path, ec)) {
				return nullptr;
			}
			return io.Fonts->AddFontFromFileTTF(Art::ToUtf8(path).c_str(), a_size * scale);
		};
		g_fontUi = font(L"BarlowCondensed-Medium.ttf", 22.0f);
		if (!g_fontUi) {
			ImFontConfig cfg;
			cfg.SizePixels = 15.0f * scale;
			g_fontUi = io.Fonts->AddFontDefault(&cfg);
		}
		g_fontBold = font(L"BarlowCondensed-SemiBold.ttf", 22.0f);
		g_fontTitle = font(L"Fondamento-Regular.ttf", 32.0f);
		io.FontDefault = g_fontUi;

		auto& st = ImGui::GetStyle();
		st = ImGuiStyle();
		st.WindowRounding = 8.0f;
		st.FrameRounding = 5.0f;
		st.WindowPadding = ImVec2(14, 10);
		st.FramePadding = ImVec2(10, 5);
		st.ItemSpacing = ImVec2(8, 7);
		st.WindowBorderSize = 1.0f;
		st.ScaleAllSizes(scale);
		auto* c = st.Colors;
		c[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.08f, 0.06f, 0.92f);
		c[ImGuiCol_Border] = ImVec4(0.62f, 0.49f, 0.28f, 0.55f);
		c[ImGuiCol_Text] = ImVec4(0.93f, 0.89f, 0.80f, 1.0f);
		c[ImGuiCol_TextDisabled] = ImVec4(0.66f, 0.60f, 0.50f, 1.0f);
		c[ImGuiCol_Button] = ImVec4(0.30f, 0.22f, 0.13f, 1.0f);
		c[ImGuiCol_ButtonHovered] = ImVec4(0.45f, 0.33f, 0.18f, 1.0f);
		c[ImGuiCol_ButtonActive] = ImVec4(0.58f, 0.43f, 0.22f, 1.0f);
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
				g_error = "The picture couldn't be shown (no texture)";
			}
		}
		for (const int k : Overlay::TakeKeys()) {
			if (k == kEsc || k == kTab) {
				RequestClose();
			} else if (g_mode == Mode::Puzzle && g_ready) {
				if (k == kSpace) {
					g_ghost = !g_ghost;
				} else if (k == kE && !g_complete) {
					g_puzzle.GatherEdges();
					g_started = true;
				} else if (k == kF) {
					FitView();
				}
			}
		}
		if (g_mode == Mode::Puzzle) {
			DrawPuzzle();
		} else if (g_mode == Mode::Frame) {
			DrawFrameMenu();
		}
	}
}
