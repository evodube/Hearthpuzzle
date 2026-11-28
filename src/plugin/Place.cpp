// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt). The preview follows SkyrimPainter's (same author).
#include "Place.h"

#include "Art.h"
#include "Config.h"
#include "Frames.h"
#include "Puzzles.h"

namespace Place
{
	namespace
	{
		constexpr std::uint32_t kRecordPreview = 'PREV';
		constexpr float         kPi = 3.14159265f;
		constexpr float         kWallReach = 1500.0f;
		constexpr float         kFloorReach = 450.0f;
		constexpr float         kDefaultOffset = 0.3f;
		constexpr float         kMinOffset = -40.0f;  // a wall's collision often sits in front of what you see
		constexpr float         kMaxOffset = 12.0f;
		constexpr float         kMinScale = 0.3f;  // (Hearthframe's: 30% to 300%)
		constexpr float         kMaxScale = 3.0f;

		enum class Mode
		{
			Box,
			Frame
		};

		struct Placement
		{
			Mode                mode = Mode::Box;
			int                 slot = -1;
			RE::ObjectRefHandle moving;  // a frame on a wall, being moved
			float               scale = 1.0f;
			float               offset = kDefaultOffset;
			float               turn = 0.0f;
			int                 shape = 0, style = 0;  // a frame: Hearthframe's frame (Frames.h)
			bool                bare = false;          // ...or none: the puzzle on its own board
			std::string         title, dds;
		};

		std::mutex               g_mtx;
		std::optional<Placement> g_placement;
		std::atomic<bool>        g_placing{ false };
		std::atomic<bool>        g_placeQueued{ false };
		std::atomic<bool>        g_tickQueued{ false };
		std::string              g_why;  // (guarded by g_mtx)

		struct Hit
		{
			RE::NiPoint3       pos;
			RE::NiPoint3       normal;
			RE::TESObjectREFR* ref = nullptr;
		};

		std::optional<Hit> RaycastFromCamera(float a_maxDistance)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* camera = RE::PlayerCamera::GetSingleton();
			auto* cell = player ? player->GetParentCell() : nullptr;
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world || !camera || !camera->cameraRoot) {
				return std::nullopt;
			}
			const auto&        xf = camera->cameraRoot->world;
			const RE::NiPoint3 from = xf.translate;
			RE::NiPoint3       dir{ xf.rotate.entry[0][1], xf.rotate.entry[1][1], xf.rotate.entry[2][1] };
			const float        len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
			if (len < 1e-4f) {
				return std::nullopt;
			}
			dir = { dir.x / len, dir.y / len, dir.z / len };
			const RE::NiPoint3 p = player->GetPosition();
			const float        camToPlayer = std::sqrt((p.x - from.x) * (p.x - from.x) + (p.y - from.y) * (p.y - from.y));
			const float        dist = a_maxDistance + camToPlayer;
			const RE::NiPoint3 to{ from.x + dir.x * dist, from.y + dir.y * dist, from.z + dir.z * dist };
			const float        s = RE::bhkWorld::GetWorldScale();
			RE::bhkPickData    pick{};
			pick.rayInput.from = RE::hkVector4(from.x * s, from.y * s, from.z * s, 0.0f);
			pick.rayInput.to = RE::hkVector4(to.x * s, to.y * s, to.z * s, 0.0f);
			RE::CFilter filter{};
			player->GetCollisionFilterInfo(filter);
			pick.rayInput.filterInfo.filter = (filter.filter & 0xFFFF0000) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
			{
				RE::BSReadLockGuard lock(world->worldLock);
				world->PickObject(pick);
			}
			if (!pick.rayOutput.HasHit()) {
				return std::nullopt;
			}
			alignas(16) float n[4];
			_mm_store_ps(n, pick.rayOutput.normal.quad);
			const float f = pick.rayOutput.hitFraction;
			Hit         out;
			out.pos = { from.x + (to.x - from.x) * f, from.y + (to.y - from.y) * f, from.z + (to.z - from.z) * f };
			out.normal = { n[0], n[1], n[2] };
			if (pick.rayOutput.rootCollidable) {
				out.ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
			}
			return out;
		}

		struct Pose
		{
			RE::NiPoint3 pos;
			float        angleZ = 0.0f;
		};

		std::optional<Pose> ComputePose(const Placement& a_pl, const char*& a_whyNot)
		{
			const bool box = a_pl.mode == Mode::Box;
			const auto hit = RaycastFromCamera(box ? kFloorReach : kWallReach);
			if (!hit) {
				a_whyNot = box ? "Aim at a table or the floor nearer you" : "Nothing in reach - aim at a wall nearer you";
				return std::nullopt;
			}
			if (hit->ref && hit->ref->Is(RE::FormType::ActorCharacter)) {
				a_whyNot = "Not on someone";
				return std::nullopt;
			}
			const auto& n = hit->normal;
			Pose        pose;
			if (box) {
				if (n.z < 0.7f) {
					a_whyNot = "That's not level - aim at a table or the floor";
					return std::nullopt;
				}
				pose.pos = hit->pos;
				auto*      player = RE::PlayerCharacter::GetSingleton();
				const auto pp = player ? player->GetPosition() : hit->pos;
				// the box's front (its -Y side) toward you: its picture the right way up from where you stand
				pose.angleZ = std::atan2(pp.x - hit->pos.x, pp.y - hit->pos.y) + kPi + a_pl.turn;
				return pose;
			}
			const float nlen = std::sqrt(n.x * n.x + n.y * n.y);
			if (std::fabs(n.z) > 0.6f || nlen < 0.3f) {
				a_whyNot = "That's not a wall - aim at something upright";
				return std::nullopt;
			}
			const float nx = n.x / nlen, ny = n.y / nlen;
			pose.pos = { hit->pos.x + nx * a_pl.offset, hit->pos.y + ny * a_pl.offset, hit->pos.z };
			pose.angleZ = std::atan2(nx, ny);  // the frame's front (+Y) out of the wall
			return pose;
		}

		RE::TESBoundObject* BaseFor(const Placement& a_pl)
		{
			if (a_pl.mode == Mode::Box) {
				return Puzzles::BoxForm();
			}
			return a_pl.bare ? Puzzles::BareForm(a_pl.shape) : Puzzles::FrameForm(Frames::Index(a_pl.shape, a_pl.style));
		}

		void SetRefScale(RE::TESObjectREFR* a_ref, float a_scale)
		{
			a_ref->GetReferenceRuntimeData().refScale = static_cast<std::uint16_t>(std::lround(a_scale * 100.0f));
			a_ref->AddChange(1u << 4);  // CHANGE_REFR_SCALE: kept in the save
			if (auto* root = a_ref->Get3D()) {
				root->local.scale = a_scale;
				RE::NiUpdateData ud{};
				root->Update(ud);
			}
		}

		// ------------------------------------------------------------------ the preview (main thread)
		RE::ObjectRefHandle g_preview;
		RE::TESBoundObject* g_previewBase = nullptr;
		bool                g_previewReady = false, g_previewTextured = false, g_previewVisible = false;
		RE::TESObjectCELL*  g_placeCell = nullptr;
		RE::TESWorldSpace*  g_placeWorld = nullptr;
		std::atomic<bool>   g_placeCellReset{ true };
		RE::FormID          g_stalePreview = 0;

		void DeleteRef(RE::TESObjectREFR* a_ref)
		{
			if (a_ref) {
				Art::Forget(a_ref->GetFormID());
				a_ref->Disable();
				a_ref->SetDelete(true);
			}
		}

		void DeletePreview()
		{
			if (auto ref = g_preview.get()) {
				DeleteRef(ref.get());
			}
			g_preview = {};
			g_previewBase = nullptr;
			g_previewReady = g_previewTextured = g_previewVisible = false;
		}

		void CreatePreview(const Placement& a_pl)
		{
			DeletePreview();
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* base = BaseFor(a_pl);
			if (!player || !base) {
				return;
			}
			const float        h = player->GetAngleZ();
			const RE::NiPoint3 p = player->GetPosition();
			const RE::NiPoint3 at{ p.x + std::sin(h) * 120.0f, p.y + std::cos(h) * 120.0f, p.z };
			auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(base, at, { 0.0f, 0.0f, h + kPi }, player->GetParentCell(),
				player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
			if (auto old = a_pl.moving.get(); old && old->Get3D()) {
				old->Get3D()->SetAppCulled(true);
				old->SetCollision(false);  // (the aim goes through it to the wall)
			}
			if (auto ref = handle.get()) {
				ref->SetCollision(false);
				g_preview = handle;
				g_previewBase = base;
			}
		}

		void Finished()
		{
			{
				std::lock_guard lk(g_mtx);
				g_placement.reset();
				g_why.clear();
			}
			g_placing = false;
		}

		void UpdatePreview()
		{
			std::optional<Placement> pl;
			{
				std::lock_guard lk(g_mtx);
				pl = g_placement;
			}
			if (!pl) {
				DeletePreview();
				return;
			}
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				auto* cell = player->GetParentCell();
				auto* world = player->GetWorldspace();
				if (g_placeCellReset.exchange(false) || !g_placeCell) {
					g_placeCell = cell;
					g_placeWorld = world;
				} else if (cell && cell != g_placeCell && (cell->IsInteriorCell() || g_placeCell->IsInteriorCell() || world != g_placeWorld)) {
					DeletePreview();
					Cancel(false);
					Art::Notify("Setting it down cancelled - you left the area");
					return;
				}
			}
			auto ref = g_preview.get();
			if (!ref || g_previewBase != BaseFor(*pl)) {
				CreatePreview(*pl);
				return;
			}
			auto* root = ref->Get3D();
			if (!root) {
				return;
			}
			if (!g_previewReady) {
				root->SetCollisionLayer(RE::COL_LAYER::kNonCollidable);  // the aiming ray mustn't find the preview
				g_previewReady = true;
			}
			if (!g_previewTextured && !pl->dds.empty()) {
				g_previewTextured = Art::ApplyNow(ref.get(), pl->dds, pl->mode == Mode::Box ? Art::kLidShape : Art::kPictureShape);
			}
			const char* why = nullptr;
			const auto  pose = ComputePose(*pl, why);
			{
				std::lock_guard lk(g_mtx);
				g_why = why && !pose ? why : "";
			}
			if (!pose) {
				if (g_previewVisible) {
					root->SetAppCulled(true);
					g_previewVisible = false;
				}
				return;
			}
			ref->data.location = pose->pos;
			ref->data.angle = { 0.0f, 0.0f, pose->angleZ };
			ref->Update3DPosition(true);
			if (std::fabs(root->local.scale - pl->scale) > 0.001f) {
				SetRefScale(ref.get(), pl->scale);
			}
			if (!g_previewVisible) {
				root->SetAppCulled(false);
				g_previewVisible = true;
			}
		}

		void DoPlace()
		{
			g_placeQueued = false;
			std::optional<Placement> pl;
			{
				std::lock_guard lk(g_mtx);
				pl = g_placement;
			}
			if (!pl) {
				return;
			}
			const char* why = nullptr;
			const auto  pose = ComputePose(*pl, why);
			if (!pose) {
				Art::Notify(why ? why : "It can't go here");
				return;
			}
			auto* base = BaseFor(*pl);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!base || !player) {
				Art::Notify("Hearthpuzzle: a record is missing - is Hearthpuzzle.esp enabled?");
				return;
			}
			auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(base, pose->pos, { 0.0f, 0.0f, pose->angleZ },
				player->GetParentCell(), player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), true, true);
			auto ref = handle.get();
			if (!ref) {
				Art::Notify("Hearthpuzzle: it couldn't be put here");
				return;
			}
			if (pl->mode == Mode::Box) {
				if (std::fabs(pl->scale - 1.0f) > 0.001f) {
					SetRefScale(ref.get(), pl->scale);
				}
				Puzzles::BoxPlaced(pl->slot, ref.get());
			} else {
				if (std::fabs(pl->scale - 1.0f) > 0.001f) {
					SetRefScale(ref.get(), pl->scale);
				}
				Puzzles::FramePlaced(pl->slot, ref.get(), pl->moving);
			}
			DeletePreview();
			Finished();
		}

		void Begin(Placement a_pl)
		{
			Puzzles::View v;
			if (!Puzzles::Get(a_pl.slot, v)) {
				Art::Notify("This puzzle is empty");
				return;
			}
			a_pl.title = v.title;
			a_pl.shape = v.shape;
			a_pl.style = Frames::ClampStyle(v.shape, v.style >= 0 ? v.style : Config::Get().defaultFrame);
			a_pl.bare = v.bare;
			if (auto old = a_pl.moving.get()) {
				if (const int fi = Puzzles::FrameIndexOf(old->GetBaseObject()); fi >= 0) {
					a_pl.style = Frames::StyleOf(fi);
					a_pl.bare = false;
				} else if (Puzzles::BareShapeOf(old->GetBaseObject()) >= 0) {
					a_pl.bare = true;
				}
			}
			a_pl.dds = a_pl.mode == Mode::Box ? std::string{} : v.frameDds;  // (the box is plain wood)
			std::error_code ec;
			if (!std::filesystem::exists(Art::DataPath(a_pl.dds), ec)) {
				a_pl.dds.clear();  // (not made yet: the mesh's own picture)
			}
			g_placeCellReset = true;
			{
				std::lock_guard lk(g_mtx);
				g_placement = std::move(a_pl);
				g_why.clear();
			}
			g_placing = true;
		}
	}

	void BeginBox(int a_slot)
	{
		Placement p;
		p.mode = Mode::Box;
		p.slot = a_slot;
		Begin(std::move(p));
	}

	void BeginFrame(int a_slot, RE::ObjectRefHandle a_moving, float a_scale)
	{
		Placement p;
		p.mode = Mode::Frame;
		p.slot = a_slot;
		p.moving = a_moving;
		p.scale = std::clamp(a_scale, kMinScale, kMaxScale);
		Begin(std::move(p));
	}

	bool IsPlacing() { return g_placing; }

	bool IsPlacingFrame()
	{
		std::lock_guard lk(g_mtx);
		return g_placement && g_placement->mode == Mode::Frame;
	}

	bool GetHint(Hint& a_out)
	{
		std::lock_guard lk(g_mtx);
		if (!g_placement) {
			return false;
		}
		a_out.title = g_placement->title;
		a_out.frame = g_placement->mode == Mode::Frame;
		a_out.why = g_why;
		if (a_out.frame) {
			const int sh = g_placement->shape;
			a_out.frameName = g_placement->bare ? "No frame" : Frames::kStyleNames[Frames::Index(sh, g_placement->style)];
			a_out.frameNo = g_placement->bare ? Frames::StyleCount(sh) + 1 : g_placement->style + 1;
			a_out.frameCount = Frames::StyleCount(sh) + 1;
			a_out.scale = g_placement->scale;
			a_out.distance = g_placement->offset - kDefaultOffset;
		}
		return true;
	}

	void Tick()
	{
		if (!g_tickQueued.exchange(true)) {
			SKSE::GetTaskInterface()->AddTask([] {
				g_tickQueued = false;
				if (g_placing || g_preview) {
					UpdatePreview();
				}
				Puzzles::Tick();
			});
		}
	}

	void Wheel(int a_dir, bool a_fine)
	{
		std::lock_guard lk(g_mtx);
		if (!g_placement) {
			return;
		}
		if (g_placement->mode == Mode::Box) {
			g_placement->turn += a_dir * (a_fine ? 3.0f : 15.0f) * kPi / 180.0f;
		} else {
			g_placement->scale = std::clamp(std::round((g_placement->scale + 0.1f * a_dir) * 100.0f) / 100.0f, kMinScale, kMaxScale);
		}
	}

	void CycleFrame(int a_dir)
	{
		std::lock_guard lk(g_mtx);
		if (!g_placement || g_placement->mode != Mode::Frame) {
			return;
		}
		// the frames, then none (the puzzle on its own board), round again
		const int n = Frames::StyleCount(g_placement->shape) + 1;
		const int at = g_placement->bare ? n - 1 : g_placement->style;
		const int to = ((at + a_dir) % n + n) % n;
		g_placement->bare = to == n - 1;
		if (!g_placement->bare) {
			g_placement->style = to;
		}
	}

	void Nudge(int a_steps)
	{
		std::lock_guard lk(g_mtx);
		if (g_placement && g_placement->mode == Mode::Frame) {
			g_placement->offset = std::clamp(g_placement->offset + 0.25f * a_steps, kMinOffset, kMaxOffset);
		}
	}

	void RequestPlace()
	{
		if (g_placing && !g_placeQueued.exchange(true)) {
			SKSE::GetTaskInterface()->AddTask([] { DoPlace(); });
		}
	}

	void Cancel(bool a_notify)
	{
		std::optional<Placement> pl;
		{
			std::lock_guard lk(g_mtx);
			pl = g_placement;
			g_placement.reset();
			g_why.clear();
		}
		if (!g_placing.exchange(false) || !pl) {
			return;
		}
		SKSE::GetTaskInterface()->AddTask([pl, a_notify] {
			DeletePreview();
			if (auto old = pl->moving.get(); old && old->Get3D()) {
				old->Get3D()->SetAppCulled(false);
				old->SetCollision(true);
			}
			if (a_notify) {
				Art::Notify("Cancelled");
			}
		});
	}

	void Save(SKSE::SerializationInterface* a_intfc)
	{
		// a preview saved with the game is deleted when it's loaded again
		if (auto preview = g_preview.get(); preview && a_intfc->OpenRecord(kRecordPreview, 1)) {
			a_intfc->WriteRecordData(preview->GetFormID());
		}
	}

	bool Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_type, std::uint32_t)
	{
		if (a_type != kRecordPreview) {
			return false;
		}
		RE::FormID oldID = 0, newID = 0;
		if (a_intfc->ReadRecordData(oldID) == sizeof(oldID) && a_intfc->ResolveFormID(oldID, newID)) {
			g_stalePreview = newID;
			SKSE::GetTaskInterface()->AddTask([] {
				if (auto* stale = g_stalePreview ? RE::TESForm::LookupByID<RE::TESObjectREFR>(g_stalePreview) : nullptr) {
					stale->Disable();
					stale->SetDelete(true);
				}
				g_stalePreview = 0;
			});
		}
		return true;
	}

	void Revert()
	{
		{
			std::lock_guard lk(g_mtx);
			g_placement.reset();
			g_why.clear();
		}
		g_placing = false;
		g_preview = {};
		g_previewBase = nullptr;
		g_previewReady = g_previewTextured = g_previewVisible = false;
	}
}
