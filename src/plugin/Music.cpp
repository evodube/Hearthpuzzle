// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// SkyrimYacht's tavern music, cut down to the one playlist: XAudio2 (loaded by hand: 2.9 or 2.8), the tracks decoded on
// a thread of their own when the table opens, and let go once it's closed and the music has faded.
#include "Music.h"
#include "Config.h"

// CommonLib targets Windows 7; XAudio2 2.8+ needs 8 or later in its header. The DLL is loaded by hand (Init).
#pragma push_macro("_WIN32_WINNT")
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#include <xaudio2.h>
#pragma pop_macro("_WIN32_WINNT")

extern "C" int stb_vorbis_decode_filename(const char* filename, int* channels, int* sample_rate, short** output);

namespace Music
{
	namespace
	{
		constexpr UINT32 kRate = 44100;

		struct Track
		{
			std::string               name;
			std::vector<std::int16_t> pcm;  // stereo, interleaved
		};

		std::mutex                          g_mtx;
		bool                                g_tried = false, g_ok = false;
		IXAudio2*                           g_xa = nullptr;
		IXAudio2MasteringVoice*             g_master = nullptr;
		IXAudio2SourceVoice*                g_voice = nullptr;
		std::vector<std::shared_ptr<Track>> g_tracks;   // as far as they're decoded
		std::vector<std::shared_ptr<Track>> g_queued;   // (kept alive while XAudio2 plays them)
		std::uint32_t                       g_gen = 0;  // which opening the decoding is for
		bool                                g_on = false, g_loaded = false;
		float                               g_vol = 0.0f;
		std::size_t                         g_next = 0;
		std::chrono::steady_clock::time_point g_last{};

		std::filesystem::path Dir()
		{
			std::error_code ec;
			return std::filesystem::absolute(std::filesystem::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\Music"), ec);
		}

		bool Init()  // g_mtx held
		{
			if (g_tried) {
				return g_ok;
			}
			g_tried = true;
			::CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // (already set up differently on this thread: XAudio2 copes)
			using create_t = HRESULT(__stdcall*)(IXAudio2**, UINT32, UINT32);
			create_t create = nullptr;
			for (const char* dll : { "xaudio2_9.dll", "xaudio2_8.dll" }) {
				if (HMODULE h = ::LoadLibraryA(dll)) {
					create = reinterpret_cast<create_t>(::GetProcAddress(h, "XAudio2Create"));
					if (create) {
						break;
					}
				}
			}
			if (!create || FAILED(create(&g_xa, 0, 0x00000001)) || !g_xa || FAILED(g_xa->CreateMasteringVoice(&g_master)) || !g_master) {
				spdlog::warn("Music: XAudio2 couldn't start (no music at the table)");
				return false;
			}
			WAVEFORMATEX wf{};
			wf.wFormatTag = WAVE_FORMAT_PCM;
			wf.nChannels = 2;
			wf.nSamplesPerSec = kRate;
			wf.wBitsPerSample = 16;
			wf.nBlockAlign = 4;
			wf.nAvgBytesPerSec = kRate * 4;
			if (FAILED(g_xa->CreateSourceVoice(&g_voice, &wf, 0, 2.0f)) || !g_voice) {
				spdlog::warn("Music: no voice for it");
				return false;
			}
			g_voice->SetVolume(0.0f);
			g_voice->Start();
			g_ok = true;
			return true;
		}

		// the tracks, in a random order, decoded one by one (the first is ready in a moment)
		void Decode(std::uint32_t a_gen)
		{
			std::vector<std::filesystem::path> files;
			std::error_code                    ec;
			for (const auto& e : std::filesystem::directory_iterator(Dir(), ec)) {
				auto ext = e.path().extension().wstring();
				std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
				if (e.is_regular_file(ec) && ext == L".ogg") {
					files.push_back(e.path());
				}
			}
			if (files.empty()) {
				spdlog::info("Music: no .ogg tracks in {}", Dir().string());
				return;
			}
			std::shuffle(files.begin(), files.end(), std::mt19937{ std::random_device{}() });
			std::thread([files = std::move(files), a_gen] {
				for (const auto& f : files) {
					int       ch = 0, rate = 0;
					short*    out = nullptr;
					const int frames = stb_vorbis_decode_filename(f.string().c_str(), &ch, &rate, &out);
					if (frames <= 0 || !out || (ch != 1 && ch != 2) || rate != static_cast<int>(kRate)) {
						std::free(out);
						spdlog::warn("Music: {} couldn't be played (it must be a 44.1 kHz .ogg)", f.filename().string());
						continue;
					}
					auto t = std::make_shared<Track>();
					t->name = f.filename().string();
					t->pcm.resize(static_cast<std::size_t>(frames) * 2);
					for (int i = 0; i < frames; ++i) {
						t->pcm[static_cast<std::size_t>(i) * 2] = out[i * ch];
						t->pcm[static_cast<std::size_t>(i) * 2 + 1] = out[i * ch + (ch - 1)];
					}
					std::free(out);
					std::lock_guard lk(g_mtx);
					if (g_gen != a_gen) {
						return;  // (the table closed meanwhile)
					}
					g_tracks.push_back(std::move(t));
				}
			}).detach();
		}
	}

	void SetOn(bool a_on)
	{
		std::lock_guard lk(g_mtx);
		if (a_on && Config::Get().musicVolume <= 0.0f) {
			return;
		}
		if (a_on && !g_on) {
			if (!Init()) {
				return;
			}
			if (!g_loaded) {
				g_loaded = true;
				g_next = 0;
				Decode(++g_gen);
			}
		}
		g_on = a_on;
	}

	void Tick()
	{
		const auto  now = std::chrono::steady_clock::now();
		const float dt = g_last.time_since_epoch().count() ? std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.25f) : 0.0f;
		g_last = now;
		std::lock_guard lk(g_mtx);
		if (!g_ok) {
			return;
		}
		XAUDIO2_VOICE_STATE st{};
		g_voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		// a track queued behind the one playing, each in turn
		if (g_on && !g_tracks.empty() && st.BuffersQueued < 2) {
			const auto t = g_tracks[g_next++ % g_tracks.size()];
			XAUDIO2_BUFFER buf{};
			buf.AudioBytes = static_cast<UINT32>(t->pcm.size() * 2);
			buf.pAudioData = reinterpret_cast<const BYTE*>(t->pcm.data());
			if (SUCCEEDED(g_voice->SubmitSourceBuffer(&buf))) {
				g_queued.push_back(t);
				if (g_queued.size() > 3) {
					g_queued.erase(g_queued.begin());  // (long played: only the last few can still be queued)
				}
			}
		}
		// a slow fade in as the table opens, a quicker one out as it closes; the volume follows the setting live
		const float target = g_on ? Config::Get().musicVolume : 0.0f;
		const float speed = g_on ? 0.4f : 1.0f;  // per second
		g_vol += std::clamp(target - g_vol, -speed * dt, speed * dt);
		g_voice->SetVolume(g_vol);
		// closed and silent: stopped, and the tracks let go (they're big decoded)
		if (!g_on && g_vol <= 0.0001f && g_loaded) {
			g_voice->Stop();
			g_voice->FlushSourceBuffers();
			g_voice->Start();
			XAUDIO2_VOICE_STATE s2{};
			g_voice->GetState(&s2, XAUDIO2_VOICE_NOSAMPLESPLAYED);
			if (s2.BuffersQueued == 0) {
				g_tracks.clear();
				g_queued.clear();
				g_loaded = false;
				++g_gen;
			}
		}
	}
}
