// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Puzzles.h"

#include "Art.h"
#include "Config.h"
#include "Dds.h"
#include "EspIds.h"
#include "Frames.h"
#include "Lang.h"
#include "Pictures.h"
#include "Place.h"
#include "Table.h"
#include "../sim/Jigsaw.h"

namespace fs = std::filesystem;

namespace Puzzles
{
	namespace
	{
		// a title as shown: "Untitled" (Pictures' mark for a picture with no name worth showing) in the language in use
		std::string Shown(const std::string& a_title) { return a_title == "Untitled" ? Lang::T("$HP_Untitled") : a_title; }

		constexpr std::uint32_t kRecordSlots = 'SLOT';
		constexpr std::uint32_t kRecordPlaced = 'PLAC';
		constexpr std::uint32_t kRecordStock = 'STOK';
		constexpr std::uint32_t kRecordUsed = 'USED';
		constexpr RE::FormID    kPlayerID = 0x14;
		constexpr RE::FormID    kVendorItemClutter = 0x000914E9;
		constexpr const char*   kBoxItemModel = "Hearthpuzzle\\BoxItem.nif";
		constexpr const char*   kFrameItemModel = "Hearthpuzzle\\FrameItem.nif";

		struct Slot
		{
			bool                      used = false;
			std::string               id, picture, title;
			std::string               print;  // the picture's fingerprint (Pictures::Print): finds it again if it's renamed
			int                       size = 1;
			int                       cols = 0, rows = 0;
			int                       shape = 0, style = -1;
			int                       defaultStyle = -1;  // the frame it was finished in (its "default frame")
			bool                      bare = false;       // hung with no frame (its own, unframed)
			bool                      known = false, finished = false;
			bool                      owned = false;  // the player has had it (it isn't just a merchant's stock)
			std::uint32_t             seed = 0;
			RE::FormID                where = 0;      // the container (or dropped reference) it was last put in
			float                     madeDay = 0.0f;
			std::vector<std::uint8_t> state;
		};

		std::mutex                          g_mtx;  // guards the slots, the placed map and the stock days
		std::array<Slot, EspIds::kSlots>    g_slots;
		std::unordered_map<RE::FormID, int> g_placed;  // box or frame in the world -> slot
		std::unordered_map<RE::FormID, float> g_stocked;  // merchant chest -> the day it last got puzzles
		std::set<std::string>                 g_usedPictures;  // every picture a puzzle was ever made of (lower case): each makes one, once

		std::string PictureKey(std::string a_file)
		{
			for (auto& c : a_file) {
				c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_file;
		}

		std::array<RE::TESObjectBOOK*, EspIds::kSlots> g_books{};
		RE::TESBoundObject*                            g_box = nullptr;
		std::array<RE::TESBoundObject*, Frames::kFrameCount> g_frames{};
		std::array<RE::TESBoundObject*, Frames::kShapeCount> g_bare{};  // a finished puzzle with no frame, per shape
		RE::TESObjectSTAT* g_artBox = nullptr;    // the inventory's picture of a puzzle: its box
		RE::TESObjectSTAT* g_artFrame = nullptr;  // ...framed

		// The mod's meshes, found (loose or in an archive) when the game's data loaded. One missing (a broken install)
		// must not crash the game: the inventory's 3D preview of a puzzle can't draw a model that isn't there, so a
		// puzzle whose meshes are missing shows a plain vanilla book instead, and the player is told to reinstall.
		bool        g_haveBoxItem = true, g_haveBoxInv = true, g_haveFrameItem = true, g_meshesOk = true;
		std::string g_fallbackModel;  // (a vanilla book's)

		bool MeshThere(const char* a_path)
		{
			RE::BSResourceNiBinaryStream stream(std::string("meshes\\") + a_path);
			return stream.good();
		}
		RE::BGSKeyword*                                g_clutter = nullptr;
		RE::BGSKeyword*                                g_npc = nullptr;
		std::mt19937                                   g_rng{ std::random_device{}() };

		// The texture work, one job at a time on a worker thread of its own (a save with many puzzles loaded at
		// once doesn't start a decoder for each)
		class Jobs
		{
		public:
			void Run(std::function<void()> a_job)
			{
				{
					std::lock_guard lk(mtx_);
					jobs_.push_back(std::move(a_job));
					if (!started_) {
						started_ = true;
						std::thread([this] { Loop(); }).detach();
					}
				}
				cv_.notify_one();
			}

		private:
			void Loop()
			{
				for (;;) {
					std::function<void()> job;
					{
						std::unique_lock lk(mtx_);
						cv_.wait(lk, [this] { return !jobs_.empty(); });
						job = std::move(jobs_.front());
						jobs_.pop_front();
					}
					try {
						job();
					} catch (const std::exception& e) {
						spdlog::error("Texture job failed: {}", e.what());
					}
				}
			}

			std::mutex                        mtx_;
			std::condition_variable           cv_;
			std::deque<std::function<void()>> jobs_;
			bool                              started_ = false;
		};
		Jobs g_jobs;

		float Today()
		{
			auto* cal = RE::Calendar::GetSingleton();
			return cal ? cal->GetDaysPassed() : 0.0f;
		}

		std::string NewId()
		{
			static std::atomic<std::uint32_t> counter{ 0 };
			SYSTEMTIME                        st{};
			::GetLocalTime(&st);
			const auto salt = (::GetTickCount() ^ (++counter * 2654435761u)) & 0xFFFF;
			return fmt::format("{:04}{:02}{:02}_{:02}{:02}{:02}_{:04x}", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, salt);
		}

		// box lid pictures from earlier versions (the box is plain wood now): only ever deleted
		std::string LidDds(const std::string& a_id) { return "textures\\Hearthpuzzle\\Made\\" + a_id + "_lidw.dds"; }
		std::string OldLidDds(const std::string& a_id) { return "textures\\Hearthpuzzle\\Made\\" + a_id + "_lid.dds"; }
		std::string FrameDds(const std::string& a_id) { return "textures\\Hearthpuzzle\\Made\\" + a_id + "_frame.dds"; }
		// beside a framed picture made with today's seams: one without it was made with stronger ones, and is made again
		std::string FrameMark(const std::string& a_id) { return "textures\\Hearthpuzzle\\Made\\" + a_id + "_frame.seams2"; }

		int PiecesOf(const Slot& a_s)
		{
			return a_s.known && a_s.cols > 0 ? a_s.cols * a_s.rows : Config::Get().pieces[std::clamp(a_s.size, 0, 3)];
		}

		void Give(RE::TESBoundObject* a_form)
		{
			if (auto* player = RE::PlayerCharacter::GetSingleton(); player && a_form) {
				player->AddObjectToContainer(a_form, nullptr, 1, nullptr);
			}
		}

		std::int32_t CountIn(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_item)
		{
			if (!a_ref || !a_item) {
				return 0;
			}
			const auto counts = a_ref->GetInventoryCounts([a_item](RE::TESBoundObject& a_obj) { return &a_obj == a_item; });
			const auto it = counts.find(a_item);
			return it != counts.end() ? it->second : 0;
		}

		void Take(RE::TESObjectREFR* a_from, RE::TESBoundObject* a_form)
		{
			if (a_from && a_form && CountIn(a_from, a_form) > 0) {
				a_from->RemoveItem(a_form, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			}
		}

		void DeleteRef(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return;
			}
			Art::Forget(a_ref->GetFormID());
			a_ref->Disable();
			a_ref->SetDelete(true);
		}

		// The item carries the puzzle's name, worth and look. Main thread.
		void NameBook(int a_slot)
		{
			auto* book = g_books[a_slot];
			if (!book) {
				return;
			}
			std::string name = Lang::T("$HP_ItemBlank");
			std::uint32_t value = 60;
			bool          finished = false;
			{
				std::lock_guard lk(g_mtx);
				const auto&     s = g_slots[a_slot];
				if (s.used) {
					finished = s.finished;
					static constexpr std::uint32_t kValue[4] = { 30, 60, 120, 220 };
					value = kValue[std::clamp(s.size, 0, 3)] * (finished ? 2 : 1);
					name = finished ? Lang::F("$HP_ItemFramed", { Shown(s.title) }) : Lang::F("$HP_ItemName", { Shown(s.title), std::to_string(PiecesOf(s)) });
				}
			}
			book->fullName = name.c_str();
			book->value = value;
			const bool have = finished ? g_haveFrameItem : g_haveBoxItem;
			if (have || g_fallbackModel.empty()) {
				book->SetModel(finished ? kFrameItemModel : kBoxItemModel);
			} else {
				book->SetModel(g_fallbackModel.c_str());  // (its mesh is missing: a vanilla book, not a crash)
			}
			auto*      art = finished ? g_artFrame : g_artBox;
			const bool artThere = finished ? g_haveFrameItem : g_haveBoxInv;  // (FrameItem.nif; BoxItemInv.nif)
			book->inventoryModel = art && artThere ? art : nullptr;  // (what the inventory shows)
		}

		// A puzzle's picture, found again if it's been renamed or moved: its file is checked against its fingerprint and,
		// if it's gone or isn't the same picture any more, the picture with that fingerprint is looked for. Any thread.
		std::string Resolve(int a_slot)
		{
			std::string pic, print;
			{
				std::lock_guard lk(g_mtx);
				const auto&     s = g_slots[a_slot];
				if (!s.used) {
					return {};
				}
				pic = s.picture;
				print = s.print;
			}
			const std::string now = Pictures::Print(pic);  // ("" when the file's gone)
			if (print.empty()) {
				// (a puzzle from before fingerprints: its picture's is taken now, while it's where it was)
				if (!now.empty()) {
					std::lock_guard lk(g_mtx);
					auto&           s = g_slots[a_slot];
					if (s.used && s.picture == pic) {
						s.print = now;
						g_usedPictures.insert(now);
					}
				}
				return pic;
			}
			if (now == print) {
				return pic;
			}
			const std::string found = Pictures::Find(print);
			if (found.empty()) {
				static std::set<std::string> s_told;
				if (s_told.insert(print).second) {
					spdlog::warn("Puzzle {}: its picture {} is gone (not found under another name either)", a_slot + 1, pic);
				}
				return pic;
			}
			spdlog::info("Puzzle {}: its picture was renamed or moved: {} -> {}", a_slot + 1, pic, found);
			std::lock_guard lk(g_mtx);
			auto&           s = g_slots[a_slot];
			if (s.used && s.print == print) {
				s.picture = found;
			}
			return found;
		}

		// A box lid picture (from before the box was plain wood) isn't needed: it goes
		void DeleteLidLater(std::string a_id)
		{
			if (a_id.empty()) {
				return;
			}
			std::thread([a_id] {
				std::this_thread::sleep_for(std::chrono::seconds(5));  // (the box it was on is gone by then)
				std::error_code ec;
				fs::remove(Art::DataPath(LidDds(a_id)), ec);
				fs::remove(Art::DataPath(OldLidDds(a_id)), ec);
			}).detach();
		}

		void DeleteFilesLater(std::string a_id)
		{
			if (a_id.empty()) {
				return;
			}
			std::thread([a_id] {
				std::this_thread::sleep_for(std::chrono::seconds(5));
				std::error_code ec;
				for (const auto& f : { LidDds(a_id), OldLidDds(a_id), FrameDds(a_id), Art::NormalPath(FrameDds(a_id)), FrameMark(a_id) }) {
					fs::remove(Art::DataPath(f), ec);
				}
			}).detach();
		}

		// ------------------------------------------------------------------ textures (worker threads)
		// A new puzzle's picture is read once to learn its shape (portrait, landscape, square), which sets its grid
		// and its name. (The box is plain wood: no picture goes on it.)
		void LearnShape(int a_slot, std::string a_id, std::string a_file)
		{
			g_jobs.Run([a_slot, a_id, a_file] {
				Pictures::Loaded pic;
				std::string      err;
				if (!Pictures::Load(a_file, 64, -1, pic, err)) {
					spdlog::error("Puzzle {}: can't read its picture {}: {}", a_slot + 1, a_file, err);
					return;
				}
				SKSE::GetTaskInterface()->AddTask([a_slot, a_id, shape = pic.shape] {
					bool rename = false;
					{
						std::lock_guard lk(g_mtx);
						auto&           s = g_slots[a_slot];
						if (!s.used || s.id != a_id) {
							return;
						}
						if (!s.known) {
							s.known = true;
							s.shape = shape;
							jig::GridFor(Config::Get().pieces[std::clamp(s.size, 0, 3)], Frames::Aspect(shape), s.cols, s.rows);
							rename = true;
						}
					}
					if (rename) {
						NameBook(a_slot);
					}
				});
			});
		}

		// The framed puzzle: the picture with its seams pressed in (shaded in the colour, grooves in the normal map), so
		// it still looks like a jigsaw on the wall
		bool MakeFrame(const Slot& a_s, std::string& a_err)
		{
			Pictures::Loaded pic;
			if (!Pictures::Load(a_s.picture, 1024, a_s.known ? a_s.shape : -1, pic, a_err)) {
				return false;
			}
			const int W = pic.w, H = pic.h;
			float     boardW = 1000.0f, boardH = 1000.0f;
			BoardSize(pic.shape, boardW, boardH);
			jig::Puzzle pz;
			int         cols = a_s.cols, rows = a_s.rows;
			if (cols <= 0 || rows <= 0 || !a_s.known || a_s.shape != pic.shape) {
				jig::GridFor(Config::Get().pieces[std::clamp(a_s.size, 0, 3)], boardW / boardH, cols, rows);
			}
			pz.Cut(cols, rows, boardW, boardH, a_s.seed);
			const float sx = W / boardW, sy = H / boardH;
			// the height: 1 on a piece, down to 0 in a seam
			std::vector<float> height(static_cast<std::size_t>(W) * H, 1.0f);
			const float        r = (std::max)(1.3f, W / 700.0f);
			auto               groove = [&](float ax, float ay, float bx, float by) {
				const int   x0 = (std::max)(0, static_cast<int>(std::floor((std::min)(ax, bx) - r - 1)));
				const int   x1 = (std::min)(W - 1, static_cast<int>(std::ceil((std::max)(ax, bx) + r + 1)));
				const int   y0 = (std::max)(0, static_cast<int>(std::floor((std::min)(ay, by) - r - 1)));
				const int   y1 = (std::min)(H - 1, static_cast<int>(std::ceil((std::max)(ay, by) + r + 1)));
				const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
				for (int y = y0; y <= y1; ++y) {
					for (int x = x0; x <= x1; ++x) {
						const float px = x + 0.5f, py = y + 0.5f;
						float       t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
						t = std::clamp(t, 0.0f, 1.0f);
						const float qx = ax + dx * t - px, qy = ay + dy * t - py;
						const float d = std::sqrt(qx * qx + qy * qy) / r;
						if (d < 1.0f) {
							const float v = d * d * (3 - 2 * d);  // smooth
							auto&       h = height[static_cast<std::size_t>(y) * W + x];
							h = (std::min)(h, v);
						}
					}
				}
			};
			for (std::size_t i = 0; i < pz.Pieces().size(); ++i) {
				const auto& p = pz.Pieces()[i];
				const auto& o = p.outline;
				for (std::size_t k = 0; k < o.size(); ++k) {
					const auto& a = o[k];
					const auto& b = o[(k + 1) % o.size()];
					const float ax = (a.x + p.home.x) * sx, ay = (a.y + p.home.y) * sy, bx = (b.x + p.home.x) * sx, by = (b.y + p.home.y) * sy;
					// (the picture's own border isn't cut)
					const bool border = (std::fabs(ax - bx) < 0.01f && (ax < 0.5f || ax > W - 0.5f)) || (std::fabs(ay - by) < 0.01f && (ay < 0.5f || ay > H - 0.5f));
					if (!border) {
						groove(ax, ay, bx, by);
					}
				}
			}
			// each piece a hair lighter or darker than the next, as card pressed into a frame is
			std::vector<std::uint8_t> normal(static_cast<std::size_t>(W) * H * 4);
			std::vector<std::uint8_t> colour = pic.rgba;
			jig::Rng                  rng(a_s.seed ^ 0x5EA5u);
			std::vector<float>        tint(pz.Pieces().size());
			for (auto& t : tint) {
				t = rng.Uniform(-0.025f, 0.025f);
			}
			const float strength = 1.3f;
			for (int y = 0; y < H; ++y) {
				const int row = (std::min)(rows - 1, static_cast<int>(y / (H / static_cast<float>(rows))));
				for (int x = 0; x < W; ++x) {
					const std::size_t i = static_cast<std::size_t>(y) * W + x;
					const float       h = height[i];
					const int         col = (std::min)(cols - 1, static_cast<int>(x / (W / static_cast<float>(cols))));
					const float       shade = (0.84f + 0.16f * h) * (1.0f + tint[static_cast<std::size_t>(row) * cols + col]);
					for (int c = 0; c < 3; ++c) {
						colour[i * 4 + c] = static_cast<std::uint8_t>(std::clamp(colour[i * 4 + c] * shade, 0.0f, 255.0f));
					}
					const float hl = height[static_cast<std::size_t>(y) * W + (std::max)(0, x - 1)];
					const float hr = height[static_cast<std::size_t>(y) * W + (std::min)(W - 1, x + 1)];
					const float hu = height[static_cast<std::size_t>((std::max)(0, y - 1)) * W + x];
					const float hd = height[static_cast<std::size_t>((std::min)(H - 1, y + 1)) * W + x];
					float       nx = -(hr - hl) * strength, ny = (hd - hu) * strength, nz = 1.0f;
					const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
					nx /= l, ny /= l, nz /= l;
					normal[i * 4 + 0] = static_cast<std::uint8_t>((nx * 0.5f + 0.5f) * 255.0f);
					normal[i * 4 + 1] = static_cast<std::uint8_t>((ny * 0.5f + 0.5f) * 255.0f);
					normal[i * 4 + 2] = static_cast<std::uint8_t>((nz * 0.5f + 0.5f) * 255.0f);
					normal[i * 4 + 3] = static_cast<std::uint8_t>(40 + 50 * h);  // a little shine on the card, none in the seams
				}
			}
			const auto dds = FrameDds(a_s.id);
			if (!Dds::ConvertNormalMap(normal.data(), W, H, W, H, Art::DataPath(Art::NormalPath(dds)), a_err) ||
				!Dds::ConvertPixels(colour.data(), W, H, W, H, Art::DataPath(dds), a_err)) {
				return false;
			}
			std::ofstream(Art::DataPath(FrameMark(a_s.id)), std::ios::binary) << "2";
			return true;
		}

		void EnsureTextures(int a_slot)
		{
			Resolve(a_slot);
			Slot s;
			{
				std::lock_guard lk(g_mtx);
				s = g_slots[a_slot];
			}
			if (!s.used) {
				return;
			}
			std::error_code ec;
			if (!s.known) {
				LearnShape(a_slot, s.id, s.picture);
			}
			if (fs::exists(Art::DataPath(LidDds(s.id)), ec) || fs::exists(Art::DataPath(OldLidDds(s.id)), ec)) {
				DeleteLidLater(s.id);  // (a box lid picture from before the box was plain wood)
			}
			if (s.finished && (!fs::exists(Art::DataPath(FrameDds(s.id)), ec) || !fs::exists(Art::DataPath(FrameMark(s.id)), ec))) {
				g_jobs.Run([s] {
					std::string err;
					if (MakeFrame(s, err)) {
						Art::Refresh(FrameDds(s.id));
					} else {
						spdlog::error("Puzzle {}: its framed picture couldn't be made: {}", s.title, err);
					}
				});
			}
		}

		// ------------------------------------------------------------------ new puzzles
		void Free(int a_slot)  // g_mtx held
		{
			auto& s = g_slots[a_slot];
			DeleteFilesLater(s.id);
			s = Slot{};
		}

		// A free slot, or (none free) the oldest puzzle nobody's had, taken back from wherever it is. Main thread.
		int FreeSlot()
		{
			std::lock_guard lk(g_mtx);
			for (int i = 0; i < EspIds::kSlots; ++i) {
				if (!g_slots[i].used && g_books[i]) {
					return i;
				}
			}
			int   oldest = -1;
			float day = 1e30f;
			for (int i = 0; i < EspIds::kSlots; ++i) {
				const auto& s = g_slots[i];
				const bool  placed = std::any_of(g_placed.begin(), g_placed.end(), [i](const auto& e) { return e.second == i; });
				if (s.used && !s.owned && !placed && s.madeDay < day) {
					day = s.madeDay;
					oldest = i;
				}
			}
			if (oldest < 0) {
				return -1;
			}
			auto& s = g_slots[oldest];
			if (auto* holder = s.where ? RE::TESForm::LookupByID<RE::TESObjectREFR>(s.where) : nullptr) {
				if (holder->GetBaseObject() == g_books[oldest]) {
					holder->Disable();  // lying on the ground
					holder->SetDelete(true);
				} else {
					while (CountIn(holder, g_books[oldest]) > 0) {
						holder->RemoveItem(g_books[oldest], CountIn(holder, g_books[oldest]), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
					}
				}
			}
			spdlog::info("Puzzle {} ({}) taken back for a new one", oldest + 1, s.title);
			Free(oldest);
			return oldest;
		}

		// A new puzzle of a picture nobody has yet if there is one. Main thread. -1 if there's no picture or no slot.
		int NewPuzzle(RE::FormID a_where)
		{
			auto pictures = Pictures::List();
			if (pictures.empty()) {
				static bool s_told = false;
				if (!s_told) {
					s_told = true;
					spdlog::warn("No pictures in {}: no puzzles can be made (put some there, or take screenshots with the screenshot key)",
						Art::ToUtf8(Pictures::Folder()));
				}
				return -1;
			}
			const int slot = FreeSlot();
			if (slot < 0) {
				spdlog::info("All {} puzzle slots are in use", EspIds::kSlots);
				return -1;
			}
			// (fingerprints first, outside the lock: a renamed picture, or a copy under another name, is the same picture)
			std::vector<std::string> prints;
			prints.reserve(pictures.size());
			for (const auto& p : pictures) {
				prints.push_back(Pictures::Print(p.file));
			}
			std::vector<const Pictures::Entry*> fresh;
			{
				std::lock_guard lk(g_mtx);
				for (const auto& p : pictures) {
					// once only: a picture that's been a puzzle before (bought, looted, sold off, framed) never is again
					if (!g_usedPictures.contains(PictureKey(p.file)) && !g_usedPictures.contains(prints[&p - pictures.data()])) {
						fresh.push_back(&p);
					}
				}
			}
			if (fresh.empty()) {
				// no repeats: a picture makes one puzzle at a time (in a shop, on the road, in your pack, on a wall)
				static std::size_t s_told = 0;
				if (s_told != pictures.size()) {
					s_told = pictures.size();
					spdlog::info("Every picture ({}) has been made a puzzle once already: no new ones until more are added", pictures.size());
				}
				return -1;
			}
			// Screenshots first, newest first: the one you just took is the next puzzle someone has (picked at random
			// among all the pictures, a new one could wait a long time). Then the rest, at random.
			const Pictures::Entry* chosen = nullptr;
			if (Config::Get().screenshotsFirst) {
				std::error_code ec;
				std::int64_t    newest = 0;
				for (const auto* p : fresh) {
					std::string lower = p->file;
					std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
					if (!lower.starts_with("screenshots\\") && !lower.starts_with("screenshots/")) {
						continue;
					}
					const auto t = std::filesystem::last_write_time(Pictures::PathOf(p->file), ec).time_since_epoch().count();
					if (!ec && (!chosen || t > newest)) {
						chosen = p;
						newest = t;
					}
					ec.clear();
				}
				if (chosen) {
					spdlog::info("New puzzle: the newest screenshot not yet made one, {}", chosen->file);
				}
			}
			const auto& pick = chosen ? *chosen : *fresh[std::uniform_int_distribution<std::size_t>(0, fresh.size() - 1)(g_rng)];
			// the size, by the chances set (Config: 25 / 37 / 25 / 13 unless changed)
			const auto& ch = Config::Get().chance;
			int         total = 0;
			for (const int c : ch) {
				total += (std::max)(0, c);
			}
			int size = 1;
			if (total > 0) {
				int roll = std::uniform_int_distribution<int>(0, total - 1)(g_rng);
				for (int k = 0; k < 4; ++k) {
					if (roll < (std::max)(0, ch[k])) {
						size = k;
						break;
					}
					roll -= (std::max)(0, ch[k]);
				}
			} else {
				size = std::uniform_int_distribution<int>(0, 3)(g_rng);  // (all 0: any)
			}
			Slot      s;
			s.used = true;
			s.id = NewId();
			s.picture = pick.file;
			s.print = prints[&pick - pictures.data()];
			s.title = pick.title;
			s.size = size;
			s.seed = g_rng();
			s.where = a_where;
			s.madeDay = Today();
			{
				std::lock_guard lk(g_mtx);
				g_slots[slot] = s;
				g_usedPictures.insert(PictureKey(s.picture));
				if (!s.print.empty()) {
					g_usedPictures.insert(s.print);
				}
			}
			NameBook(slot);
			LearnShape(slot, s.id, s.picture);
			spdlog::info("New puzzle {}: \"{}\" ({}, {}), in {:08X}", slot + 1, s.title, Config::SizeName(size), s.picture, a_where);
			return slot;
		}

		// ------------------------------------------------------------------ merchants and loot
		bool SellsPuzzles(RE::TESFaction* a_vendor)
		{
			if (!a_vendor || !a_vendor->vendorData.merchantContainer) {
				return false;
			}
			const auto& vd = a_vendor->vendorData;
			const bool  listed = vd.vendorSellBuyList && g_clutter && vd.vendorSellBuyList->HasForm(g_clutter);
			return vd.vendorValues.notBuySell ? !listed : listed;  // "everything not in the list" or "what's in it"
		}

		void Restock(RE::Actor* a_merchant)
		{
			const auto& cfg = Config::Get();
			auto*       faction = a_merchant ? a_merchant->GetVendorFaction() : nullptr;
			if (!cfg.shops || cfg.perShop <= 0 || !SellsPuzzles(faction)) {
				return;
			}
			if (Pictures::List().empty()) {
				NewPuzzle(0);  // (says once in the log that there are no pictures)
				return;
			}
			auto*            chest = faction->vendorData.merchantContainer;
			const RE::FormID chestId = chest->GetFormID();
			const float      today = Today();
			{
				std::lock_guard lk(g_mtx);
				const auto      it = g_stocked.find(chestId);
				if (it != g_stocked.end() && today - it->second < cfg.restockDays) {
					return;
				}
				g_stocked[chestId] = today;
			}
			// what's left of the last lot goes; a new lot comes in
			std::vector<int> old;
			{
				std::lock_guard lk(g_mtx);
				for (int i = 0; i < EspIds::kSlots; ++i) {
					if (g_slots[i].used && !g_slots[i].owned && g_slots[i].where == chestId) {
						old.push_back(i);
					}
				}
			}
			for (const int i : old) {
				while (CountIn(chest, g_books[i]) > 0) {
					chest->RemoveItem(g_books[i], CountIn(chest, g_books[i]), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
				}
				std::lock_guard lk(g_mtx);
				Free(i);
			}
			const int n = std::uniform_int_distribution<int>(1, cfg.perShop)(g_rng);
			int       made = 0;
			for (int k = 0; k < n; ++k) {
				const int slot = NewPuzzle(chestId);
				if (slot < 0) {
					break;
				}
				chest->AddObjectToContainer(g_books[slot], nullptr, 1, nullptr);
				++made;
			}
			spdlog::info("{} has {} new puzzle(s) for sale (chest {:08X})", a_merchant->GetDisplayFullName(), made, chestId);
		}

		void MaybeLoot(RE::Actor* a_dead)
		{
			const float chance = Config::Get().lootChance;
			if (!a_dead || chance <= 0.0f || a_dead == RE::PlayerCharacter::GetSingleton() || a_dead->IsChild() || (g_npc && !a_dead->HasKeyword(g_npc))) {
				return;
			}
			if (std::uniform_real_distribution<float>(0.0f, 1.0f)(g_rng) >= chance) {
				return;
			}
			const int slot = NewPuzzle(a_dead->GetFormID());
			if (slot >= 0) {
				a_dead->AddObjectToContainer(g_books[slot], nullptr, 1, nullptr);
				spdlog::info("{} was carrying puzzle {}", a_dead->GetDisplayFullName(), slot + 1);
			}
		}

		// ------------------------------------------------------------------ "reading" a puzzle
		// Using a puzzle in the inventory: the inventory closes and it's set down (or hung, once it's framed). The book
		// itself never opens: the game's book menu is swapped for an empty one for our items (see HookBookMenu).
		std::atomic<bool> g_bookSkipped{ false };  // our empty book menu stood in this time (its open event is ours)

		// A puzzle lying in the world, activated: the book menu's Take, which it never gets to show. It goes into the
		// player's pack, as a stolen item if it isn't theirs. Main thread.
		void TakePuzzle(RE::ObjectRefHandle a_handle)
		{
			auto  ref = a_handle.get();
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!ref || !player || ref->IsDisabled() || ref->IsMarkedForDeletion()) {
				return;  // (taken already: the activation and the book menu both ask)
			}
			auto*      item = ref->GetBaseObject();
			auto*      owner = ref->GetOwner();
			const bool crime = ref->IsCrimeToActivate();
			const auto before = item ? CountIn(player, item) : 0;
			player->PickUpObject(ref.get(), 1, false, true);
			const auto after = item ? CountIn(player, item) : 0;
			spdlog::info("Puzzle {:08X} picked up from the world: {}{}", ref->GetFormID(), after > before ? "in your pack" : "NOT taken",
				crime ? " (stolen)" : "");
			if (crime && item) {
				auto* worth = item->As<RE::TESValueForm>();
				player->StealAlarm(ref.get(), item, 1, worth ? worth->value : 0, owner, true);
			}
		}

		void ReadPuzzle(int a_slot, RE::ObjectRefHandle a_inWorld)
		{
			if (auto* q = RE::UIMessageQueue::GetSingleton()) {
				q->AddMessage(RE::BookMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
				if (!a_inWorld) {
					q->AddMessage(RE::InventoryMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
					q->AddMessage(RE::FavoritesMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
					q->AddMessage(RE::ContainerMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
					q->AddMessage(RE::TweenMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
				}
			}
			if (a_inWorld) {
				SKSE::GetTaskInterface()->AddTask([a_inWorld] { TakePuzzle(a_inWorld); });
				return;
			}
			SKSE::GetTaskInterface()->AddTask([a_slot] {
				if (Place::IsPlacing()) {
					Place::Cancel(false);
				}
				View v;
				if (!Get(a_slot, v)) {
					Art::Notify(Lang::T("$HP_BoxEmpty"));
					return;
				}
				if (v.finished) {
					Table::OpenHang(a_slot);  // the frames, with the puzzle in them; then placing it
				} else {
					Place::BeginBox(a_slot);
				}
			});
		}

		// An empty menu in the book menu's place: nothing drawn, closed straight away
		class NoBookMenu final : public RE::IMenu
		{
		public:
			RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& a_message) override
			{
				if (a_message.type.get() == RE::UI_MESSAGE_TYPE::kShow) {
					if (auto* q = RE::UIMessageQueue::GetSingleton()) {
						q->AddMessage(RE::BookMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
					}
				}
				return RE::IMenu::ProcessMessage(a_message);
			}
		};

		RE::UI::Create_t* g_bookCreate = nullptr;

		// the puzzle the book menu was opened for, if it's lying in the world (none: from the inventory)
		RE::ObjectRefHandle WorldTarget()
		{
			const auto ref = RE::BookMenu::GetTargetReference();
			return ref ? ref->GetHandle() : RE::ObjectRefHandle{};
		}

		RE::IMenu* CreateBookMenu()
		{
			const int slot = SlotOf(RE::BookMenu::GetTargetForm());
			if (slot < 0) {
				return g_bookCreate();
			}
			g_bookSkipped = true;
			ReadPuzzle(slot, WorldTarget());
			return new NoBookMenu();
		}

		void HookBookMenu()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return;
			}
			const auto it = ui->menuMap.find(RE::BSFixedString(RE::BookMenu::MENU_NAME));
			if (it == ui->menuMap.end() || !it->second.create) {
				spdlog::warn("The book menu isn't registered yet: using a puzzle shows the book for a moment");
				return;
			}
			if (it->second.create != &CreateBookMenu) {
				g_bookCreate = it->second.create;
				it->second.create = &CreateBookMenu;
				spdlog::info("Book menu: puzzles skip it");
			}
		}

		// ------------------------------------------------------------------ events
		class EventSink final :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
			public RE::BSTEventSink<RE::TESActivateEvent>,
			public RE::BSTEventSink<RE::TESContainerChangedEvent>,
			public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!a_event || !a_event->opening) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const std::string_view name(a_event->menuName.c_str());
				if (name == RE::LoadingMenu::MENU_NAME) {
					Place::Cancel(false);
				} else if (name == RE::DialogueMenu::MENU_NAME) {
					// a merchant: puzzles for sale (before the trade's list is made)
					SKSE::GetTaskInterface()->AddTask([] {
						auto* mtm = RE::MenuTopicManager::GetSingleton();
						auto  ref = mtm ? mtm->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
						if (auto* actor = ref ? ref->As<RE::Actor>() : nullptr) {
							Restock(actor);
						}
					});
				} else if (name == RE::BookMenu::MENU_NAME && !g_bookSkipped.exchange(false)) {
					// (only when the book menu couldn't be kept from opening: see ReadPuzzle)
					const int slot = SlotOf(RE::BookMenu::GetTargetForm());
					if (slot >= 0) {
						ReadPuzzle(slot, WorldTarget());
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* a_event, RE::BSTEventSource<RE::TESActivateEvent>*) override
			{
				if (!a_event || !a_event->objectActivated || !a_event->actionRef || a_event->actionRef.get() != RE::PlayerCharacter::GetSingleton()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto  target = a_event->objectActivated;
				auto* base = target->GetBaseObject();
				// a puzzle lying in the world (dropped, or for sale on a counter): taken, as the book menu's Take would,
				// without waiting for the book menu (which a book mod may have replaced)
				if (const int item = SlotOf(base); item >= 0) {
					spdlog::info("Puzzle {} activated in the world ({:08X})", item + 1, target->GetFormID());
					const auto handle = target->GetHandle();
					SKSE::GetTaskInterface()->AddTask([handle] { TakePuzzle(handle); });
					return RE::BSEventNotifyControl::kContinue;
				}
				if (!base || (base != g_box && FrameIndexOf(base) < 0 && BareShapeOf(base) < 0)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				int slot = -1;
				{
					std::lock_guard lk(g_mtx);
					if (const auto it = g_placed.find(target->GetFormID()); it != g_placed.end()) {
						slot = it->second;
					}
				}
				if (slot < 0) {
					Art::Notify(Lang::T(base == g_box ? "$HP_TheBoxIsEmpty" : "$HP_FrameEmpty"));
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto handle = target->GetHandle();
				const bool box = base == g_box;
				SKSE::GetTaskInterface()->AddTask([slot, handle, box] {
					if (Place::IsPlacing()) {
						return;
					}
					if (box) {
						Table::Open(slot, handle);
					} else {
						Table::OpenFrame(slot, handle);
					}
				});
				return RE::BSEventNotifyControl::kContinue;
			}

			// Follows each puzzle item: with the player, in a container, dropped, sold
			RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const int slot = SlotOf(RE::TESForm::LookupByID(a_event->baseObj));
				if (slot < 0) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto*      ui = RE::UI::GetSingleton();
				const bool barter = ui && ui->IsMenuOpen(RE::BarterMenu::MENU_NAME);
				const auto oldC = a_event->oldContainer, newC = a_event->newContainer;
				auto       dropped = newC == 0 ? a_event->reference.get() : RE::NiPointer<RE::TESObjectREFR>{};
				std::lock_guard lk(g_mtx);
				auto&           s = g_slots[slot];
				if (!s.used) {
					return RE::BSEventNotifyControl::kContinue;
				}
				if (newC == kPlayerID) {
					s.owned = true;
					s.where = kPlayerID;
				} else if (oldC == kPlayerID && barter && newC != 0) {
					s.owned = false;  // sold: the merchant's again (a new lot can replace it)
					s.where = newC;
				} else if (newC != 0) {
					s.where = newC;
				} else if (dropped) {
					s.where = dropped->GetFormID();
				} else if (oldC == kPlayerID) {
					s.where = 0;  // (set down: it's a box in the world now)
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				if (!a_event || !a_event->dead || !a_event->actorDying) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto handle = a_event->actorDying->GetHandle();
				SKSE::GetTaskInterface()->AddTask([handle] {
					if (auto ref = handle.get()) {
						MaybeLoot(ref->As<RE::Actor>());
					}
				});
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		EventSink g_sink;

		void WriteString(SKSE::SerializationInterface* a_intfc, const std::string& a_s)
		{
			const auto n = static_cast<std::uint32_t>(a_s.size());
			a_intfc->WriteRecordData(n);
			if (n) {
				a_intfc->WriteRecordData(a_s.data(), n);
			}
		}

		bool ReadString(SKSE::SerializationInterface* a_intfc, std::string& a_s)
		{
			std::uint32_t n = 0;
			if (a_intfc->ReadRecordData(n) != sizeof(n) || n > (1u << 20)) {
				return false;
			}
			a_s.resize(n);
			return n == 0 || a_intfc->ReadRecordData(a_s.data(), n) == n;
		}
	}

	int View::Pieces() const { return known && cols > 0 ? cols * rows : Config::Get().pieces[std::clamp(size, 0, 3)]; }

	bool Init()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			return false;
		}
		g_box = dh->LookupForm<RE::TESObjectACTI>(EspIds::kBox, EspIds::kPlugin);
		int frames = 0;
		for (int i = 0; i < Frames::kFrameCount; ++i) {
			g_frames[i] = dh->LookupForm<RE::TESObjectACTI>(EspIds::kFrameFirst + i, EspIds::kPlugin);
			frames += g_frames[i] ? 1 : 0;
		}
		for (int k = 0; k < Frames::kShapeCount; ++k) {
			g_bare[k] = dh->LookupForm<RE::TESObjectACTI>(EspIds::kBareFirst + k, EspIds::kPlugin);
		}
		g_artBox = dh->LookupForm<RE::TESObjectSTAT>(EspIds::kArtBox, EspIds::kPlugin);
		g_artFrame = dh->LookupForm<RE::TESObjectSTAT>(EspIds::kArtFrame, EspIds::kPlugin);
		int books = 0;
		for (int i = 0; i < EspIds::kSlots; ++i) {
			g_books[i] = dh->LookupForm<RE::TESObjectBOOK>(EspIds::kSlotFirst + i, EspIds::kPlugin);
			books += g_books[i] ? 1 : 0;
		}
		// on 1.5.97 a light plugin may be loaded by Backported ESL Support, whose numbering the lookup above doesn't
		// follow: our forms found by the file they came from instead (as Hearthshop does)
		if (!g_box || books < EspIds::kSlots || frames < Frames::kFrameCount || !g_artBox || !g_artFrame) {
			auto ours = [](RE::TESForm* a_f) {
				auto* file = a_f ? a_f->GetFile(0) : nullptr;
				return file && _stricmp(std::string(file->GetFilename()).c_str(), EspIds::kPlugin) == 0;
			};
			for (auto* f : dh->GetFormArray<RE::TESObjectACTI>()) {
				if (!ours(f)) {
					continue;
				}
				const auto local = f->GetFormID() & 0xFFF;
				if (local == (EspIds::kBox & 0xFFF)) {
					g_box = f;
				}
				const int fi = static_cast<int>(local) - static_cast<int>(EspIds::kFrameFirst & 0xFFF);
				if (fi >= 0 && fi < Frames::kFrameCount) {
					g_frames[fi] = f;
				}
				const int bi = static_cast<int>(local) - static_cast<int>(EspIds::kBareFirst & 0xFFF);
				if (bi >= 0 && bi < Frames::kShapeCount) {
					g_bare[bi] = f;
				}
			}
			for (auto* f : dh->GetFormArray<RE::TESObjectSTAT>()) {
				if (ours(f)) {
					const auto local = f->GetFormID() & 0xFFF;
					if (local == (EspIds::kArtBox & 0xFFF)) {
						g_artBox = f;
					} else if (local == (EspIds::kArtFrame & 0xFFF)) {
						g_artFrame = f;
					}
				}
			}
			books = 0;
			for (auto* f : dh->GetFormArray<RE::TESObjectBOOK>()) {
				if (!ours(f)) {
					continue;
				}
				const int i = static_cast<int>(f->GetFormID() & 0xFFF) - static_cast<int>(EspIds::kSlotFirst & 0xFFF);
				if (i >= 0 && i < EspIds::kSlots) {
					g_books[i] = f;
				}
			}
			for (auto* b : g_books) {
				books += b ? 1 : 0;
			}
			frames = 0;
			for (auto* f : g_frames) {
				frames += f ? 1 : 0;
			}
			spdlog::info("Forms found by their file (the plugin's numbering didn't match): box {}, {} puzzle items, {} frames", g_box != nullptr, books, frames);
		}
		g_clutter = RE::TESForm::LookupByID<RE::BGSKeyword>(kVendorItemClutter);
		for (auto* kw : dh->GetFormArray<RE::BGSKeyword>()) {
			if (kw && _stricmp(kw->GetFormEditorID(), "ActorTypeNPC") == 0) {
				g_npc = kw;
				break;
			}
		}
		if (!g_npc) {
			g_npc = RE::TESForm::LookupByID<RE::BGSKeyword>(0x00013794);
		}
		spdlog::info("Forms: box {}, frames {}/{}, puzzle items {}/{}, inventory art {}/{}, clutter keyword {}, NPC keyword {}", g_box != nullptr,
			frames, Frames::kFrameCount, books, EspIds::kSlots, g_artBox != nullptr, g_artFrame != nullptr, g_clutter != nullptr, g_npc != nullptr);
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_sink);
		}
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESActivateEvent>(&g_sink);
			events->AddEventSink<RE::TESContainerChangedEvent>(&g_sink);
			events->AddEventSink<RE::TESDeathEvent>(&g_sink);
		}
		HookBookMenu();
		// the inventory's preview of a puzzle: its picture on the box's lid, or (framed) in the frame
		Art::SetInventoryLookup([](const RE::TESForm* a_item, std::string& a_dds, const char*& a_shape) {
			const int slot = SlotOf(a_item);
			if (slot < 0) {
				return false;
			}
			std::lock_guard lk(g_mtx);
			const auto&     s = g_slots[slot];
			if (!s.used || s.id.empty()) {
				return false;
			}
			if (!s.finished) {
				return false;  // (a plain wooden box: no picture)
			}
			a_dds = FrameDds(s.id);
			a_shape = "HPPicture";  // (FrameItem.nif's picture)
			return true;
		});
		std::error_code ec;
		fs::create_directories(Pictures::ScreenshotFolder(), ec);
		fs::create_directories(Art::DataPath("textures\\Hearthpuzzle\\Made"), ec);
		spdlog::info("Pictures: {} in {}", Pictures::List().size(), Art::ToUtf8(Pictures::Folder()));
		// the frames' meshes (Hearthframe's, copied in)
		{
			int found = 0;
			for (const auto* stem : Frames::kStems) {
				found += fs::exists(Art::DataPath(std::string("meshes\\Hearthpuzzle\\Frames\\") + stem + ".nif"), ec) ? 1 : 0;
			}
			if (found < Frames::kFrameCount) {
				spdlog::warn("Frame meshes: only {} of {} in Data\\meshes\\Hearthpuzzle\\Frames (reinstall Hearthpuzzle)", found, Frames::kFrameCount);
				g_meshesOk = false;
			}
		}
		// the box's and the items' meshes: a missing one swapped for a vanilla book (see g_haveBoxItem)
		{
			const bool box = MeshThere("Hearthpuzzle\\Box.nif");
			g_haveBoxItem = MeshThere(kBoxItemModel);
			g_haveBoxInv = MeshThere("Hearthpuzzle\\BoxItemInv.nif");
			g_haveFrameItem = MeshThere(kFrameItemModel);
			if (!box || !g_haveBoxItem || !g_haveBoxInv || !g_haveFrameItem) {
				g_meshesOk = false;
				spdlog::error("Meshes missing in Data\\meshes\\Hearthpuzzle:{}{}{}{} - reinstall Hearthpuzzle (puzzles show as a plain book meanwhile)",
					box ? "" : " Box.nif", g_haveBoxItem ? "" : " BoxItem.nif", g_haveBoxInv ? "" : " BoxItemInv.nif", g_haveFrameItem ? "" : " FrameItem.nif");
				for (auto* b : dh->GetFormArray<RE::TESObjectBOOK>()) {  // (a vanilla book's model, to stand in)
					if (b && b->GetFile(0) && b->GetFile(0)->GetFilename() == "Skyrim.esm" && b->GetModel() && *b->GetModel() && MeshThere(b->GetModel())) {
						g_fallbackModel = b->GetModel();
						break;
					}
				}
				for (int i = 0; i < EspIds::kSlots; ++i) {  // (every puzzle item, used or not: the plugin gave them all the box)
					if (auto* book = g_books[i]) {
						if (!g_haveBoxInv || !g_haveFrameItem) {
							book->inventoryModel = nullptr;
						}
						if (!g_haveBoxItem && !g_fallbackModel.empty()) {
							book->SetModel(g_fallbackModel.c_str());
						}
					}
				}
			}
		}
		return g_box && frames == Frames::kFrameCount && books == EspIds::kSlots;
	}

	void OnGameLoaded()
	{
		std::vector<std::pair<RE::FormID, int>> placed;
		{
			std::lock_guard lk(g_mtx);
			placed.assign(g_placed.begin(), g_placed.end());
		}
		for (int i = 0; i < EspIds::kSlots; ++i) {
			NameBook(i);
			EnsureTextures(i);
		}
		for (const auto& [id, slot] : placed) {
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			if (!ref) {
				continue;
			}
			View v;
			if (!Get(slot, v)) {
				continue;
			}
			if (ref->GetBaseObject() != g_box) {  // (the box is plain wood)
				Art::Show(id, v.frameDds, Art::kPictureShape);
			}
		}
		int used = 0;
		for (const auto& s : g_slots) {
			used += s.used ? 1 : 0;
		}
		spdlog::info("Game loaded: {} puzzle(s), {} in the world", used, placed.size());
		if (!g_meshesOk) {
			Art::Notify(Lang::T("$HP_MeshesMissing"));
		}
	}

	void Tick() { Art::Tick(); }

	void SetStyle(int a_slot, int a_style)
	{
		if (a_slot < 0 || a_slot >= EspIds::kSlots) {
			return;
		}
		std::lock_guard lk(g_mtx);
		auto&           s = g_slots[a_slot];
		if (s.used) {
			s.style = Frames::ClampStyle(s.shape, a_style);
			s.bare = false;
		}
	}

	void SetBare(int a_slot)
	{
		if (a_slot < 0 || a_slot >= EspIds::kSlots) {
			return;
		}
		std::lock_guard lk(g_mtx);
		if (g_slots[a_slot].used) {
			g_slots[a_slot].bare = true;
		}
	}

	bool Get(int a_slot, View& a_out)
	{
		if (a_slot < 0 || a_slot >= EspIds::kSlots) {
			return false;
		}
		Resolve(a_slot);  // (renamed since: found again)
		std::lock_guard lk(g_mtx);
		const auto&     s = g_slots[a_slot];
		if (!s.used) {
			return false;
		}
		a_out.slot = a_slot;
		a_out.id = s.id;
		a_out.picture = s.picture;
		a_out.title = Shown(s.title);
		a_out.size = s.size;
		a_out.cols = s.cols;
		a_out.rows = s.rows;
		a_out.shape = s.shape;
		a_out.style = s.style;
		a_out.known = s.known;
		a_out.seed = s.seed;
		a_out.state = s.state;
		a_out.finished = s.finished;
		a_out.bare = s.bare;
		a_out.defaultStyle = s.defaultStyle;
		a_out.frameDds = FrameDds(s.id);
		return true;
	}

	int SlotOf(const RE::TESForm* a_book)
	{
		if (!a_book) {
			return -1;
		}
		for (int i = 0; i < EspIds::kSlots; ++i) {
			if (g_books[i] == a_book) {
				return i;
			}
		}
		return -1;
	}

	RE::TESBoundObject* BoxForm() { return g_box; }
	RE::TESBoundObject* FrameForm(int a_index) { return a_index >= 0 && a_index < Frames::kFrameCount ? g_frames[a_index] : nullptr; }

	RE::TESBoundObject* BareForm(int a_shape) { return a_shape >= 0 && a_shape < Frames::kShapeCount ? g_bare[a_shape] : nullptr; }

	int BareShapeOf(const RE::TESForm* a_base)
	{
		for (int k = 0; a_base && k < Frames::kShapeCount; ++k) {
			if (g_bare[k] == a_base) {
				return k;
			}
		}
		return -1;
	}

	int FrameIndexOf(const RE::TESForm* a_base)
	{
		if (!a_base) {
			return -1;
		}
		for (int i = 0; i < Frames::kFrameCount; ++i) {
			if (g_frames[i] == a_base) {
				return i;
			}
		}
		return -1;
	}

	void BoardSize(int a_shape, float& a_w, float& a_h)
	{
		const float a = Frames::Aspect(a_shape);
		a_w = a >= 1.0f ? 1000.0f : 1000.0f * a;
		a_h = a >= 1.0f ? 1000.0f / a : 1000.0f;
	}

	void BoxPlaced(int a_slot, RE::TESObjectREFR* a_ref)
	{
		if (!a_ref || a_slot < 0) {
			return;
		}
		{
			std::lock_guard lk(g_mtx);
			g_placed[a_ref->GetFormID()] = a_slot;
			g_slots[a_slot].owned = true;
		}
		Take(RE::PlayerCharacter::GetSingleton(), g_books[a_slot]);
		View v;
		if (Get(a_slot, v)) {
			Art::Notify(Lang::F("$HP_SetDown", { v.title }));
		}
	}

	void FramePlaced(int a_slot, RE::TESObjectREFR* a_ref, RE::ObjectRefHandle a_moved)
	{
		if (!a_ref || a_slot < 0) {
			return;
		}
		auto old = a_moved.get();
		{
			std::lock_guard lk(g_mtx);
			g_placed[a_ref->GetFormID()] = a_slot;
			if (old) {
				g_placed.erase(old->GetFormID());
			}
			if (const int fi = FrameIndexOf(a_ref->GetBaseObject()); fi >= 0) {
				g_slots[a_slot].style = Frames::StyleOf(fi);  // (offered first next time)
				g_slots[a_slot].bare = false;
			} else if (BareShapeOf(a_ref->GetBaseObject()) >= 0) {
				g_slots[a_slot].bare = true;
			}
		}
		if (old) {
			DeleteRef(old.get());
		} else {
			Take(RE::PlayerCharacter::GetSingleton(), g_books[a_slot]);
		}
		View v;
		if (Get(a_slot, v)) {
			Art::Show(a_ref->GetFormID(), v.frameDds, Art::kPictureShape);
			Art::Notify(Lang::F("$HP_Hung", { v.title }));
		}
	}

	void ChangeFrame(int a_slot, RE::ObjectRefHandle a_frame, int a_style, std::function<void(RE::ObjectRefHandle)> a_done)
	{
		SKSE::GetTaskInterface()->AddTask([a_slot, a_frame, a_style, done = std::move(a_done)] {
			auto old = a_frame.get();
			auto* player = RE::PlayerCharacter::GetSingleton();
			const int fi = old ? FrameIndexOf(old->GetBaseObject()) : -1;
			const int bareShape = old ? BareShapeOf(old->GetBaseObject()) : -1;
			if (!old || (fi < 0 && bareShape < 0) || !player) {
				return;
			}
			// a_style < 0: no frame at all (the puzzle on its own board)
			const int shape = fi >= 0 ? Frames::ShapeOf(fi) : bareShape;
			const int index = a_style >= 0 ? Frames::Index(shape, a_style) : -1;
			auto*     base = a_style >= 0 ? FrameForm(index) : BareForm(shape);
			if (!base || base == old->GetBaseObject()) {
				if (done) {
					done(a_frame);
				}
				return;
			}
			// a new frame where the old one hangs, the same size, the same picture
			auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(base, old->GetPosition(), old->GetAngle(), old->GetParentCell(),
				old->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), true, true);
			auto ref = handle.get();
			if (!ref) {
				Art::Notify(Lang::T("$HP_CantChangeFrame"));
				return;
			}
			const auto scale = old->GetReferenceRuntimeData().refScale;
			if (scale != 100) {
				ref->GetReferenceRuntimeData().refScale = scale;
				ref->AddChange(1u << 4);  // CHANGE_REFR_SCALE: kept in the save
			}
			{
				std::lock_guard lk(g_mtx);
				g_placed.erase(old->GetFormID());
				g_placed[ref->GetFormID()] = a_slot;
				if (a_style >= 0) {
					g_slots[a_slot].style = Frames::StyleOf(index);
				}
				g_slots[a_slot].bare = a_style < 0;
			}
			DeleteRef(old.get());
			View v;
			if (Get(a_slot, v)) {
				Art::Show(ref->GetFormID(), v.frameDds, Art::kPictureShape);
			}
			if (done) {
				done(handle);
			}
		});
	}

	void ScaleFrame(RE::ObjectRefHandle a_frame, float a_scale)
	{
		SKSE::GetTaskInterface()->AddTask([a_frame, a_scale] {
			auto ref = a_frame.get();
			if (!ref) {
				return;
			}
			const float s = std::clamp(a_scale, 0.3f, 3.0f);
			ref->GetReferenceRuntimeData().refScale = static_cast<std::uint16_t>(std::lround(s * 100.0f));
			ref->AddChange(1u << 4);
			if (auto* root = ref->Get3D()) {
				root->local.scale = s;
				RE::NiUpdateData ud{};
				root->Update(ud);
			}
		});
	}

	void NudgeFrame(RE::ObjectRefHandle a_frame, float a_distance)
	{
		SKSE::GetTaskInterface()->AddTask([a_frame, a_distance] {
			auto ref = a_frame.get();
			if (!ref) {
				return;
			}
			// along its front (local +Y: (sin z, cos z))
			const float z = ref->GetAngleZ();
			auto        p = ref->GetPosition();
			p.x += std::sin(z) * a_distance;
			p.y += std::cos(z) * a_distance;
			ref->SetPosition(p);
			ref->Update3DPosition(true);
		});
	}

	void SaveProgress(int a_slot, std::vector<std::uint8_t> a_state, int a_cols, int a_rows, int a_shape)
	{
		if (a_slot < 0 || a_slot >= EspIds::kSlots) {
			return;
		}
		std::lock_guard lk(g_mtx);
		auto&           s = g_slots[a_slot];
		if (!s.used) {
			return;
		}
		s.state = std::move(a_state);
		s.cols = a_cols;
		s.rows = a_rows;
		s.shape = a_shape;
		s.known = true;
	}

	void SetSize(int a_slot, int a_size, int a_cols, int a_rows)
	{
		if (a_slot < 0 || a_slot >= EspIds::kSlots) {
			return;
		}
		{
			std::lock_guard lk(g_mtx);
			auto&           s = g_slots[a_slot];
			if (!s.used || s.finished) {
				return;
			}
			s.size = std::clamp(a_size, 0, 3);
			s.cols = a_cols;
			s.rows = a_rows;
			s.state.clear();
			spdlog::info("Puzzle {}: re-cut {} ({}x{})", a_slot + 1, Config::SizeName(s.size), a_cols, a_rows);
		}
		SKSE::GetTaskInterface()->AddTask([a_slot] { NameBook(a_slot); });  // ("... (N pieces)", and its worth)
	}

	void PackUp(int a_slot, RE::ObjectRefHandle a_box)
	{
		SKSE::GetTaskInterface()->AddTask([a_slot, a_box] {
			auto ref = a_box.get();
			if (ref) {
				{
					std::lock_guard lk(g_mtx);
					g_placed.erase(ref->GetFormID());
				}
				DeleteRef(ref.get());
			}
			NameBook(a_slot);
			Give(g_books[a_slot]);
			View v;
			if (Get(a_slot, v)) {
				Art::Notify(Lang::F("$HP_PackedAway", { v.title }));
			}
		});
	}

	void Finish(int a_slot, RE::ObjectRefHandle a_box)
	{
		Resolve(a_slot);
		Slot s;
		{
			std::lock_guard lk(g_mtx);
			s = g_slots[a_slot];
		}
		if (!s.used) {
			return;
		}
		Art::Notify(Lang::F("$HP_Finished", { Shown(s.title) }));
		g_jobs.Run([a_slot, a_box, s] {
			std::string err;
			const bool  ok = MakeFrame(s, err);
			if (!ok) {
				spdlog::error("Puzzle {}: the framed picture couldn't be made: {}", s.title, err);
			}
			SKSE::GetTaskInterface()->AddTask([a_slot, a_box, title = s.title, id = s.id] {
				{
					std::lock_guard lk(g_mtx);
					auto&           slot = g_slots[a_slot];
					if (!slot.used || slot.id != id) {
						return;
					}
					slot.finished = true;
					slot.owned = true;
					slot.bare = false;
					slot.style = Frames::ClampStyle(slot.shape, slot.style >= 0 ? slot.style : Config::Get().defaultFrame);
					slot.defaultStyle = slot.style;  // (the frame it was done in: "Default frame" on the wall)
				}
				if (auto ref = a_box.get()) {
					{
						std::lock_guard lk(g_mtx);
						g_placed.erase(ref->GetFormID());
					}
					DeleteRef(ref.get());
				}
				NameBook(a_slot);
				Give(g_books[a_slot]);
				Art::Refresh(FrameDds(id));
				DeleteLidLater(id);
				Art::Notify(Lang::F("$HP_Framed", { Shown(title) }));
			});
		});
	}

	void TakeDown(int a_slot, RE::ObjectRefHandle a_frame)
	{
		SKSE::GetTaskInterface()->AddTask([a_slot, a_frame] {
			if (auto ref = a_frame.get()) {
				{
					std::lock_guard lk(g_mtx);
					g_placed.erase(ref->GetFormID());
				}
				DeleteRef(ref.get());
			}
			NameBook(a_slot);
			Give(g_books[a_slot]);
		});
	}

	// ------------------------------------------------------------------ co-save
	void Save(SKSE::SerializationInterface* a_intfc)
	{
		Place::Save(a_intfc);
		std::lock_guard lk(g_mtx);
		if (a_intfc->OpenRecord(kRecordSlots, 4)) {
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(g_slots.size()));
			for (const auto& s : g_slots) {
				a_intfc->WriteRecordData(static_cast<std::uint8_t>(s.used));
				WriteString(a_intfc, s.id);
				WriteString(a_intfc, s.picture);
				WriteString(a_intfc, s.title);
				WriteString(a_intfc, s.print);
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.size));
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.cols));
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.rows));
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.shape));
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.style));
				a_intfc->WriteRecordData(static_cast<std::int32_t>(s.defaultStyle));
				const std::uint8_t flags = (s.known ? 2 : 0) | (s.finished ? 4 : 0) | (s.owned ? 8 : 0) | (s.bare ? 16 : 0);
				a_intfc->WriteRecordData(flags);
				a_intfc->WriteRecordData(s.seed);
				a_intfc->WriteRecordData(s.where);
				a_intfc->WriteRecordData(s.madeDay);
				a_intfc->WriteRecordData(static_cast<std::uint32_t>(s.state.size()));
				if (!s.state.empty()) {
					a_intfc->WriteRecordData(s.state.data(), static_cast<std::uint32_t>(s.state.size()));
				}
			}
		}
		if (a_intfc->OpenRecord(kRecordPlaced, 1)) {
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(g_placed.size()));
			for (const auto& [id, slot] : g_placed) {
				a_intfc->WriteRecordData(id);
				a_intfc->WriteRecordData(static_cast<std::int32_t>(slot));
			}
		}
		if (a_intfc->OpenRecord(kRecordUsed, 1)) {
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(g_usedPictures.size()));
			for (const auto& f : g_usedPictures) {
				WriteString(a_intfc, f);
			}
		}
		if (a_intfc->OpenRecord(kRecordStock, 1)) {
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(g_stocked.size()));
			for (const auto& [id, day] : g_stocked) {
				a_intfc->WriteRecordData(id);
				a_intfc->WriteRecordData(day);
			}
		}
	}

	void Load(SKSE::SerializationInterface* a_intfc)
	{
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type == kRecordSlots && version >= 2 && version <= 4) {
				std::uint32_t n = 0;
				a_intfc->ReadRecordData(n);
				std::lock_guard lk(g_mtx);
				for (std::uint32_t i = 0; i < n; ++i) {
					Slot          s;
					std::uint8_t  used = 0, flags = 0;
					std::int32_t  size = 1, cols = 0, rows = 0, shape = 0, style = -1, defStyle = -1;
					std::uint32_t stateLen = 0;
					RE::FormID    where = 0;
					if (a_intfc->ReadRecordData(used) != 1 || !ReadString(a_intfc, s.id) || !ReadString(a_intfc, s.picture) || !ReadString(a_intfc, s.title) || (version >= 3 && !ReadString(a_intfc, s.print)) ||
						a_intfc->ReadRecordData(size) != 4 || a_intfc->ReadRecordData(cols) != 4 || a_intfc->ReadRecordData(rows) != 4 ||
						a_intfc->ReadRecordData(shape) != 4 || a_intfc->ReadRecordData(style) != 4 || (version >= 4 && a_intfc->ReadRecordData(defStyle) != 4) ||
						a_intfc->ReadRecordData(flags) != 1 || a_intfc->ReadRecordData(s.seed) != 4 || a_intfc->ReadRecordData(where) != 4 ||
						a_intfc->ReadRecordData(s.madeDay) != 4 || a_intfc->ReadRecordData(stateLen) != 4 || stateLen > (1u << 24)) {
						spdlog::error("Co-save: the puzzles couldn't be read past {}", i);
						break;
					}
					s.state.resize(stateLen);
					if (stateLen && a_intfc->ReadRecordData(s.state.data(), stateLen) != stateLen) {
						break;
					}
					s.used = used != 0;
					s.title = Pictures::CleanTitle(s.title);  // (a name from before titles were cleaned)
					s.size = std::clamp(size, 0, 3);
					s.cols = cols;
					s.rows = rows;
					s.shape = Frames::ClampShape(shape);
					s.style = style;
					s.known = (flags & 2) != 0;
					s.finished = (flags & 4) != 0;
					s.owned = (flags & 8) != 0;
					s.bare = (flags & 16) != 0;
					s.defaultStyle = defStyle >= 0 ? defStyle : (s.finished ? style : -1);  // (finished before there was one: its frame now)
					s.where = 0;
					if (where == kPlayerID) {
						s.where = kPlayerID;
					} else if (where != 0) {
						a_intfc->ResolveFormID(where, s.where);
					}
					if (i < g_slots.size()) {
						g_slots[i] = std::move(s);
					}
				}
			} else if (type == kRecordPlaced && version == 1) {
				std::uint32_t n = 0;
				a_intfc->ReadRecordData(n);
				std::lock_guard lk(g_mtx);
				for (std::uint32_t i = 0; i < n; ++i) {
					RE::FormID   oldID = 0, newID = 0;
					std::int32_t slot = -1;
					if (a_intfc->ReadRecordData(oldID) != 4 || a_intfc->ReadRecordData(slot) != 4) {
						break;
					}
					if (slot >= 0 && slot < EspIds::kSlots && a_intfc->ResolveFormID(oldID, newID)) {
						g_placed[newID] = slot;
					}
				}
			} else if (type == kRecordUsed && version == 1) {
				std::uint32_t n = 0;
				a_intfc->ReadRecordData(n);
				std::lock_guard lk(g_mtx);
				for (std::uint32_t i = 0; i < n; ++i) {
					std::string f;
					if (!ReadString(a_intfc, f)) {
						break;
					}
					g_usedPictures.insert(PictureKey(std::move(f)));
				}
			} else if (type == kRecordStock && version == 1) {
				std::uint32_t n = 0;
				a_intfc->ReadRecordData(n);
				std::lock_guard lk(g_mtx);
				for (std::uint32_t i = 0; i < n; ++i) {
					RE::FormID oldID = 0, newID = 0;
					float      day = 0.0f;
					if (a_intfc->ReadRecordData(oldID) != 4 || a_intfc->ReadRecordData(day) != 4) {
						break;
					}
					if (a_intfc->ResolveFormID(oldID, newID)) {
						g_stocked[newID] = day;
					}
				}
			} else {
				Place::Load(a_intfc, type, version);
			}
		}
		// (a save from before pictures were used once only: what its puzzles are made of counts as used)
		std::lock_guard lk(g_mtx);
		for (const auto& s : g_slots) {
			if (s.used && !s.picture.empty()) {
				g_usedPictures.insert(PictureKey(s.picture));
			}
			if (s.used && !s.print.empty()) {
				g_usedPictures.insert(s.print);
			}
		}
	}

	void Revert(SKSE::SerializationInterface*)
	{
		{
			std::lock_guard lk(g_mtx);
			g_slots = {};
			g_placed.clear();
			g_stocked.clear();
			g_usedPictures.clear();
		}
		Art::ForgetAll();
		Place::Revert();
	}
}
