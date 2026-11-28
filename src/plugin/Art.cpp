// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt). The texture swap is SkyrimPainter's (same author).
#include "Art.h"

namespace fs = std::filesystem;

namespace Art
{
	namespace
	{
		constexpr const char* kFlatNormal = "textures\\Hearthpuzzle\\flat_n.dds";

		struct Shown
		{
			std::string dds;
			std::string shape;
		};
		std::mutex                             g_mtx;
		std::unordered_map<RE::FormID, Shown>  g_shown;    // reference -> what it shows, where
		std::unordered_map<RE::FormID, int>    g_pending;  // (main thread) waiting for their 3D: ticks left

		void QueueApply(RE::FormID a_id, int a_ticks = 600)
		{
			auto& left = g_pending[a_id];
			left = (std::max)(left, a_ticks);
		}

		RE::BSGeometry* Shape(RE::TESObjectREFR* a_ref, const char* a_shape)
		{
			auto* root = a_ref ? a_ref->Get3D() : nullptr;
			auto* obj = root ? root->GetObjectByName(RE::BSFixedString(a_shape)) : nullptr;
			return obj ? obj->AsGeometry() : nullptr;
		}

		std::string CurrentTexture(RE::TESObjectREFR* a_ref, const char* a_shape)
		{
			auto* geom = Shape(a_ref, a_shape);
			auto* shader = geom ? netimmerse_cast<RE::BSLightingShaderProperty*>(geom->GetGeometryRuntimeData().shaderProperty.get()) : nullptr;
			auto* material = shader ? static_cast<RE::BSLightingShaderMaterialBase*>(shader->material) : nullptr;
			if (!material || !material->textureSet) {
				return {};
			}
			const char* p = material->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
			return p ? p : "";
		}

		bool Exists(const std::string& a_dds)
		{
			std::error_code ec;
			return fs::exists(DataPath(a_dds), ec);
		}

		// true when done (applied, or nothing to apply), false to try again later
		bool ApplyToRef(RE::FormID a_id)
		{
			Shown s;
			{
				std::lock_guard lk(g_mtx);
				const auto      it = g_shown.find(a_id);
				if (it == g_shown.end()) {
					return true;
				}
				s = it->second;
			}
			if (!Exists(s.dds)) {
				return false;  // (still being written)
			}
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id);
			if (!ref || ref->IsDisabled()) {
				return true;
			}
			if (!ref->Get3D()) {
				return false;
			}
			ApplyNow(ref, s.dds, s.shape.c_str());
			return true;
		}

		void ProcessPending()
		{
			for (auto it = g_pending.begin(); it != g_pending.end();) {
				if (ApplyToRef(it->first) || --it->second <= 0) {
					it = g_pending.erase(it);
				} else {
					++it;
				}
			}
		}

		// The game rebuilds a reference's 3D from the mesh when it moves or reloads, dropping our texture: a few
		// references are looked at each time
		void Watchdog()
		{
			constexpr std::size_t                kPerCall = 24;
			static std::size_t                   cursor = 0;
			std::vector<std::pair<RE::FormID, Shown>> refs;
			{
				std::lock_guard   lk(g_mtx);
				const std::size_t n = g_shown.size();
				if (n == 0) {
					return;
				}
				cursor %= n;
				auto it = g_shown.begin();
				std::advance(it, cursor);
				for (std::size_t k = 0; k < (std::min)(kPerCall, n); ++k) {
					refs.emplace_back(it->first, it->second);
					if (++it == g_shown.end()) {
						it = g_shown.begin();
					}
				}
				cursor = (cursor + (std::min)(kPerCall, n)) % n;
			}
			for (const auto& [id, s] : refs) {
				auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
				if (!ref || ref->IsDisabled() || !ref->Get3D() || !Exists(s.dds)) {
					continue;
				}
				if (_stricmp(CurrentTexture(ref, s.shape.c_str()).c_str(), s.dds.c_str()) != 0) {
					ApplyNow(ref, s.dds, s.shape.c_str());
				}
			}
		}

		bool IsShown(RE::FormID a_id)
		{
			std::lock_guard lk(g_mtx);
			return g_shown.contains(a_id);
		}

		class EventSink final :
			public RE::BSTEventSink<RE::TESCellAttachDetachEvent>,
			public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (a_event && a_event->loaded && IsShown(a_event->formID)) {
					const auto id = a_event->formID;
					SKSE::GetTaskInterface()->AddTask([id] { QueueApply(id, 120); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESCellAttachDetachEvent* a_event, RE::BSTEventSource<RE::TESCellAttachDetachEvent>*) override
			{
				if (a_event && a_event->attached && a_event->reference && IsShown(a_event->reference->GetFormID())) {
					const auto id = a_event->reference->GetFormID();
					SKSE::GetTaskInterface()->AddTask([id] { QueueApply(id, 300); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		EventSink g_sink;
	}

	std::string ToUtf8(const fs::path& a_path)
	{
		const auto s = a_path.u8string();
		return std::string(s.begin(), s.end());
	}

	fs::path FromUtf8(const std::string& a_text) { return fs::path(std::u8string(a_text.begin(), a_text.end())); }

	fs::path DataPath(const std::string& a_gamePath)
	{
		std::error_code ec;
		return fs::absolute(fs::path(L"Data") / FromUtf8(a_gamePath), ec);
	}

	void Notify(const std::string& a_msg)
	{
		spdlog::info("Notice: {}", a_msg);
		SKSE::GetTaskInterface()->AddTask([a_msg] { RE::SendHUDMessage::ShowHUDMessage(a_msg.c_str()); });
	}

	std::string NormalPath(const std::string& a_dds)
	{
		if (a_dds.size() > 4 && _stricmp(a_dds.c_str() + a_dds.size() - 4, ".dds") == 0) {
			return a_dds.substr(0, a_dds.size() - 4) + "_n.dds";
		}
		return a_dds + "_n.dds";
	}

	bool ApplyNow(RE::TESObjectREFR* a_ref, const std::string& a_dds, const char* a_shape)
	{
		auto* root = a_ref ? a_ref->Get3D() : nullptr;
		return root && ApplyTo(root, a_dds, a_shape);
	}

	bool ApplyTo(RE::NiAVObject* a_root, const std::string& a_dds, const char* a_shape)
	{
		auto* obj = a_root ? a_root->GetObjectByName(RE::BSFixedString(a_shape)) : nullptr;
		auto* geom = obj ? obj->AsGeometry() : nullptr;
		if (!geom) {
			return false;
		}
		auto* shader = netimmerse_cast<RE::BSLightingShaderProperty*>(geom->GetGeometryRuntimeData().shaderProperty.get());
		if (!shader || !shader->material) {
			spdlog::warn("{}: {} has no lighting shader", a_root->name.c_str(), a_shape);
			return false;
		}
		auto* material = static_cast<RE::BSLightingShaderMaterialBase*>(shader->material);
		auto* textures = RE::BSShaderTextureSet::Create();
		if (!textures) {
			return false;
		}
		textures->SetTexturePath(RE::BSTextureSet::Texture::kDiffuse, a_dds.c_str());
		const auto normal = NormalPath(a_dds);
		textures->SetTexturePath(RE::BSTextureSet::Texture::kNormal, Exists(normal) ? normal.c_str() : kFlatNormal);
		// the game's own pattern for a texture set swap: copy the material, give the copy the new textures, hand it to
		// the shader (which keeps its own copy), free ours
		auto* copy = static_cast<RE::BSLightingShaderMaterialBase*>(material->Create());
		if (!copy) {
			return false;
		}
		copy->CopyMembers(material);
		copy->ClearTextures();
		copy->OnLoadTextureSet(0, textures);
		shader->SetMaterial(copy, true);
		shader->SetupGeometry(geom);
		shader->FinishSetupGeometry(geom);
		copy->~BSLightingShaderMaterialBase();
		RE::free(copy);
		return true;
	}

	void Show(RE::FormID a_ref, const std::string& a_dds, const char* a_shape)
	{
		if (!a_ref || a_dds.empty()) {
			return;
		}
		{
			std::lock_guard lk(g_mtx);
			g_shown[a_ref] = Shown{ a_dds, a_shape };
		}
		QueueApply(a_ref);
	}

	void Forget(RE::FormID a_ref)
	{
		std::lock_guard lk(g_mtx);
		g_shown.erase(a_ref);
	}

	void ForgetAll()
	{
		std::lock_guard lk(g_mtx);
		g_shown.clear();
	}

	void Refresh(const std::string& a_dds)
	{
		std::vector<RE::FormID> ids;
		{
			std::lock_guard lk(g_mtx);
			for (const auto& [id, s] : g_shown) {
				if (_stricmp(s.dds.c_str(), a_dds.c_str()) == 0) {
					ids.push_back(id);
				}
			}
		}
		SKSE::GetTaskInterface()->AddTask([ids] {
			for (const auto id : ids) {
				QueueApply(id);
			}
		});
	}

	namespace
	{
		InventoryLookup                g_invLookup;
		// the picture each of the inventory's models was last given ("" = not ours). Every puzzle shares one inventory
		// model, and the game keeps it (or the same address) from one puzzle to the next, so a model is painted again
		// whenever the item it shows wants another picture, not just once
		struct InvShown
		{
			std::string dds;          // the picture the item shown wants
			bool        painted = false;  // false: its file wasn't there yet (the blank one is on)
			int         retry = 0;        // ticks till the file is looked for again
		};
		std::unordered_map<void*, InvShown> g_invShown;
	}

	void SetInventoryLookup(InventoryLookup a_fn) { g_invLookup = std::move(a_fn); }

	namespace
	{
		// a form from this plugin (for the log: only our items' previews are written down)
		bool IsOurs(const RE::TESForm* a_f)
		{
			auto* file = a_f ? a_f->GetFile(0) : nullptr;
			return file && _stricmp(std::string(file->GetFilename()).c_str(), "Hearthpuzzle.esp") == 0;
		}
	}

	// The inventory's 3D preview is its own copy of the item's model: a puzzle shown there gets its picture too
	void TickInventory()
	{
		auto* inv = RE::Inventory3DManager::GetSingleton();
		if (!inv || !g_invLookup) {
			return;
		}
		auto& models = inv->GetRuntimeData().loadedModels;
		if (models.empty()) {
			g_invShown.clear();
			return;
		}
		for (auto& m : models) {
			auto* model = m.spModel.get();
			if (!model || !m.itemBase) {
				continue;
			}
			// which puzzle it is: a puzzle's inventory art (one model for all of them) may come as the item, so the
			// model's own object and the reference the inventory made for the item are asked too
			std::string dds;
			const char* shape = nullptr;
			auto*       ref = inv->tempRef;
			const RE::TESForm* asked[3] = { m.itemBase, m.modelObj, ref ? ref->GetBaseObject() : nullptr };
			const RE::TESForm* found = nullptr;
			for (const auto* f : asked) {
				if (f && g_invLookup(f, dds, shape) && shape) {
					found = f;
					break;
				}
			}
			if (!found) {
				dds.clear();  // (not ours, or nothing to show yet)
			}
			static std::array<RE::FormID, 3> s_last{};
			const std::array<RE::FormID, 3>  ids{ asked[0] ? asked[0]->GetFormID() : 0, asked[1] ? asked[1]->GetFormID() : 0, asked[2] ? asked[2]->GetFormID() : 0 };
			if (ids != s_last && (found || IsOurs(asked[0]) || IsOurs(asked[1]) || IsOurs(asked[2]))) {
				s_last = ids;
				spdlog::info("Inventory preview: item {:08X}, model object {:08X}, its reference's base {:08X}: {}", ids[0], ids[1], ids[2],
					found ? dds : std::string("no puzzle picture"));
			}
			auto& shown = g_invShown[model];
			if (shown.dds == dds && (shown.painted || --shown.retry > 0)) {
				continue;
			}
			const bool changed = shown.dds != dds;
			shown.dds = dds;
			shown.painted = false;
			shown.retry = 60;  // (about a second)
			if (dds.empty()) {
				continue;
			}
			if (Exists(dds)) {
				shown.painted = ApplyTo(model, dds, shape);
			} else if (changed) {
				// its picture isn't written yet: the blank one, not the last puzzle's left on the shared model
				const bool frame = std::strcmp(shape, kLidShape) != 0;
				ApplyTo(model, frame ? "textures\\Hearthpuzzle\\picture_blank.dds" : "textures\\Hearthpuzzle\\lid_blank.dds", shape);
				spdlog::info("Inventory preview: {} isn't there yet", dds);
			}
		}
	}

	void Tick()
	{
		ProcessPending();
		TickInventory();
		static int ticks = 0;
		if (++ticks % 30 == 0) {
			Watchdog();
		}
	}

	void RegisterEvents()
	{
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESObjectLoadedEvent>(&g_sink);
			events->AddEventSink<RE::TESCellAttachDetachEvent>(&g_sink);
		}
	}
}
