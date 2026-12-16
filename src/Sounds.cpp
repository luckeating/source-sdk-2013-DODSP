#include "Sounds.h"

#include "ItemRules.h"

// Windows / XAudio2 after CommonLib (their macros clash with CommonLib names; see Overlay.cpp).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
// XAudio2 2.9 ships with Windows 10 (the only Windows Skyrim SE 1.7 runs on); the build targets an older Windows by
// default, which the header refuses ("available only in Windows 8 or later").
#ifdef _WIN32_WINNT
#	undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0A00
#include <xaudio2.h>

#include <chrono>
#include <cstring>
#include <set>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace Ashan::Sounds
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		constexpr auto kPath = "Data/SKSE/Plugins/AshanCore_Sounds.ini";

		// ---- settings and the table --------------------------------------------------------------------------------
		bool                               g_enable = true;
		bool                               g_muteVanilla = true;
		float                              g_volume = 0.7f;
		float                              g_dropDelay = 0.48f;
		std::filesystem::path              g_folder;
		std::string                        g_dropWhoosh;
		std::map<std::string, std::string> g_types;     // "head.heavy" -> "helm.wav"
		std::map<std::string, std::string> g_keywords;  // keyword editor id -> file
		std::map<RE::FormID, std::string>  g_forms;     // resolved form id -> file
		std::vector<std::pair<std::string, std::string>> g_formLines;  // as written, resolved after data load

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}
		std::string Trim(const std::string& a_t)
		{
			const auto a = a_t.find_first_not_of(" \t\r\n");
			if (a == std::string::npos) {
				return {};
			}
			return a_t.substr(a, a_t.find_last_not_of(" \t\r\n") - a + 1);
		}

		// ---- wav files --------------------------------------------------------------------------------------------------
		struct Wav
		{
			WAVEFORMATEX         fmt{};
			std::vector<uint8_t> data;
		};
		std::map<std::string, std::shared_ptr<Wav>> g_wavs;  // by full path; nullptr = could not be read (logged once)

		std::filesystem::path PathOf(const std::string& a_file)
		{
			std::filesystem::path p(a_file);
			return p.is_absolute() ? p : g_folder / p;
		}

		// Plain RIFF/WAVE, PCM 8/16/24/32-bit or 32-bit float, any rate, mono or stereo. Anything else is refused by
		// name in the log (XAudio2 would refuse it later anyway, without saying which file).
		std::shared_ptr<Wav> ReadWav(const std::filesystem::path& a_p, std::string& a_why)
		{
			std::ifstream f(a_p, std::ios::binary);
			if (!f) {
				a_why = "not found";
				return nullptr;
			}
			std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) {
				a_why = "not a .wav file";
				return nullptr;
			}
			auto       w = std::make_shared<Wav>();
			bool       haveFmt = false;
			size_t     i = 12;
			while (i + 8 <= b.size()) {
				uint32_t n = 0;
				std::memcpy(&n, b.data() + i + 4, 4);
				const uint8_t* body = b.data() + i + 8;
				const size_t   avail = b.size() - (i + 8);
				if (std::memcmp(b.data() + i, "fmt ", 4) == 0 && n >= 16 && avail >= 16) {
					uint16_t tag = 0;
					std::memcpy(&tag, body, 2);
					std::memcpy(&w->fmt.nChannels, body + 2, 2);
					std::memcpy(&w->fmt.nSamplesPerSec, body + 4, 4);
					std::memcpy(&w->fmt.nAvgBytesPerSec, body + 8, 4);
					std::memcpy(&w->fmt.nBlockAlign, body + 12, 2);
					std::memcpy(&w->fmt.wBitsPerSample, body + 14, 2);
					if (tag == 0xFFFE && n >= 40 && avail >= 40) {  // WAVE_FORMAT_EXTENSIBLE: the real tag is in the GUID
						std::memcpy(&tag, body + 24, 2);
					}
					w->fmt.wFormatTag = tag;
					w->fmt.cbSize = 0;
					haveFmt = true;
				} else if (std::memcmp(b.data() + i, "data", 4) == 0) {
					w->data.assign(body, body + (std::min)(static_cast<size_t>(n), avail));
				}
				i += 8 + n + (n & 1);
			}
			const bool pcm = w->fmt.wFormatTag == WAVE_FORMAT_PCM &&
			                 (w->fmt.wBitsPerSample == 8 || w->fmt.wBitsPerSample == 16 || w->fmt.wBitsPerSample == 24 || w->fmt.wBitsPerSample == 32);
			const bool flt = w->fmt.wFormatTag == 3 && w->fmt.wBitsPerSample == 32;  // WAVE_FORMAT_IEEE_FLOAT
			if (!haveFmt || w->data.empty()) {
				a_why = "no sound data in the file";
				return nullptr;
			}
			if (!(pcm || flt) || w->fmt.nChannels < 1 || w->fmt.nChannels > 2) {
				a_why = std::format("format {} / {} bit / {} channels: save it as PCM (16-bit) mono or stereo", w->fmt.wFormatTag, w->fmt.wBitsPerSample, w->fmt.nChannels);
				return nullptr;
			}
			return w;
		}

		std::shared_ptr<Wav> GetWav(const std::string& a_file)
		{
			const auto p = PathOf(a_file);
			const auto key = Lower(p.string());
			if (const auto it = g_wavs.find(key); it != g_wavs.end()) {
				return it->second;
			}
			std::string why;
			auto        w = ReadWav(p, why);
			if (!w) {
				SKSE::log::info("sounds: {} - {}", p.string(), why);
			}
			g_wavs[key] = w;
			return w;
		}

		// ---- XAudio2 -------------------------------------------------------------------------------------------------------
		IXAudio2*               g_xa = nullptr;
		IXAudio2MasteringVoice* g_master = nullptr;
		bool                    g_audioFailed = false;
		struct Voice
		{
			IXAudio2SourceVoice* v{ nullptr };
			WAVEFORMATEX         fmt{};
			std::shared_ptr<Wav> holding;  // keeps the samples alive while they play
		};
		std::vector<Voice> g_voices;
		constexpr size_t   kMaxVoices = 24;

		bool AudioUp()
		{
			if (g_xa) {
				return true;
			}
			if (g_audioFailed) {
				return false;
			}
			HRESULT hr = XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
			if (SUCCEEDED(hr)) {
				hr = g_xa->CreateMasteringVoice(&g_master);
			}
			if (FAILED(hr)) {
				SKSE::log::info("sounds: XAudio2 would not start (0x{:08X}) - item sounds are off", static_cast<uint32_t>(hr));
				if (g_xa) {
					g_xa->Release();
					g_xa = nullptr;
				}
				g_audioFailed = true;
				return false;
			}
			SKSE::log::info("sounds: XAudio2 started");
			return true;
		}

		bool SameFormat(const WAVEFORMATEX& a, const WAVEFORMATEX& b)
		{
			return a.wFormatTag == b.wFormatTag && a.nChannels == b.nChannels && a.nSamplesPerSec == b.nSamplesPerSec && a.wBitsPerSample == b.wBitsPerSample;
		}

		void PlayFile(const std::string& a_file)
		{
			if (!g_enable || a_file.empty() || !AudioUp()) {
				return;
			}
			auto w = GetWav(a_file);
			if (!w) {
				return;
			}
			Voice* slot = nullptr;
			for (auto& v : g_voices) {
				XAUDIO2_VOICE_STATE st{};
				v.v->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
				if (st.BuffersQueued == 0) {
					v.holding.reset();
					if (!slot && SameFormat(v.fmt, w->fmt)) {
						slot = &v;
					}
				}
			}
			if (!slot) {
				if (g_voices.size() >= kMaxVoices) {
					return;  // 24 sounds at once is plenty; a 25th is not missed
				}
				Voice nv;
				nv.fmt = w->fmt;
				if (FAILED(g_xa->CreateSourceVoice(&nv.v, &nv.fmt))) {
					SKSE::log::info("sounds: could not open a voice for {}", a_file);
					return;
				}
				g_voices.push_back(nv);
				slot = &g_voices.back();
			}
			XAUDIO2_BUFFER buf{};
			const size_t align = w->fmt.nBlockAlign ? static_cast<size_t>(w->fmt.nBlockAlign) : 1;
			buf.AudioBytes = static_cast<UINT32>(w->data.size() - w->data.size() % align);
			buf.pAudioData = w->data.data();
			buf.Flags = XAUDIO2_END_OF_STREAM;
			slot->holding = w;
			slot->v->SetVolume(g_volume);
			if (SUCCEEDED(slot->v->SubmitSourceBuffer(&buf))) {
				slot->v->Start(0);
			}
		}

		struct Later
		{
			Clock::time_point at;
			std::string       file;
		};
		std::vector<Later> g_later;
		std::mutex         g_lock;

		// ---- which file -----------------------------------------------------------------------------------------------------
		std::string Resolve(RE::TESBoundObject* a_obj)
		{
			if (!a_obj) {
				return "";
			}
			if (const auto f = g_forms.find(a_obj->GetFormID()); f != g_forms.end()) {
				return f->second;
			}
			if (auto* kf = a_obj->As<RE::BGSKeywordForm>()) {
				for (const auto& [kw, file] : g_keywords) {
					if (kf->HasKeywordString(kw)) {
						return file;
					}
				}
			}
			const auto r = ItemRules::Get(a_obj);
			if (!r.material.empty()) {
				if (const auto t = g_types.find(r.type + "." + r.material); t != g_types.end()) {
					return t->second;
				}
			}
			if (const auto t = g_types.find(r.type); t != g_types.end()) {
				return t->second;
			}
			const auto m = g_types.find("misc");
			return m != g_types.end() ? m->second : "";
		}
	}

	void Load()
	{
		std::scoped_lock l(g_lock);
		g_types.clear();
		g_keywords.clear();
		g_forms.clear();
		g_formLines.clear();
		g_wavs.clear();
		g_dropWhoosh.clear();
		g_folder = "Data";
		std::ifstream f(kPath);
		if (!f) {
			SKSE::log::info("sounds: {} not found - item sounds are off", kPath);
			g_enable = false;
			return;
		}
		std::string line, sec;
		while (std::getline(f, line)) {
			line = Trim(line.substr(0, line.find(';')));
			if (line.empty()) {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				sec = Lower(Trim(line.substr(1, line.size() - 2)));
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
			const auto kl = Lower(k);
			if (sec == "sounds") {
				if (kl == "benable") {
					g_enable = v != "0";
				} else if (kl == "folder") {
					const std::filesystem::path p(v);
					g_folder = p.is_absolute() ? p : std::filesystem::path("Data") / p;
				} else if (kl == "fvolume") {
					try { g_volume = std::clamp(std::stof(v), 0.0f, 2.0f); } catch (...) {}
				} else if (kl == "bmutevanillaequip") {
					g_muteVanilla = v != "0";
				} else if (kl == "fdropdelay") {
					try { g_dropDelay = std::clamp(std::stof(v), 0.0f, 3.0f); } catch (...) {}
				}
			} else if (sec == "events") {
				if (kl == "drop") {
					g_dropWhoosh = v;
				}
			} else if (sec == "types") {
				g_types[kl] = v;
			} else if (sec == "keywords") {
				g_keywords[k] = v;
			} else if (sec == "forms") {
				g_formLines.push_back({ k, v });
			}
		}
		// Forms: Plugin.esp|0x00ABCD (the plugin's own id).
		for (const auto& [k, v] : g_formLines) {
			const auto bar = k.find('|');
			RE::TESForm* form = nullptr;
			if (bar != std::string::npos) {
				try {
					const auto id = static_cast<RE::FormID>(std::stoul(Trim(k.substr(bar + 1)), nullptr, 16));
					if (auto* dh = RE::TESDataHandler::GetSingleton()) {
						form = dh->LookupForm(id, Trim(k.substr(0, bar)));
					}
				} catch (...) {
				}
			}
			if (form) {
				g_forms[form->GetFormID()] = v;
			} else {
				SKSE::log::info("sounds: [Forms] {} not found", k);
			}
		}
		// Read every file now: a missing or unplayable one is named in the log at start, not discovered mid-game.
		std::set<std::string> files;
		for (const auto& [k, v] : g_types) files.insert(v);
		for (const auto& [k, v] : g_keywords) files.insert(v);
		for (const auto& [k, v] : g_forms) files.insert(v);
		if (!g_dropWhoosh.empty()) files.insert(g_dropWhoosh);
		int ok = 0;
		for (const auto& file : files) {
			ok += GetWav(file) ? 1 : 0;
		}
		SKSE::log::info("sounds: {} types, {} keywords, {} forms - {} of {} files load (folder {}){}", g_types.size(), g_keywords.size(), g_forms.size(), ok,
			files.size(), g_folder.string(), g_enable ? "" : " - bEnable = 0");
	}

	void Tick()
	{
		std::scoped_lock l(g_lock);
		if (g_later.empty()) {
			return;
		}
		const auto now = Clock::now();
		for (auto it = g_later.begin(); it != g_later.end();) {
			if (it->at <= now) {
				PlayFile(it->file);
				it = g_later.erase(it);
			} else {
				++it;
			}
		}
	}

	void Item(RE::TESBoundObject* a_obj, Event a_event)
	{
		std::scoped_lock l(g_lock);
		if (!g_enable || !a_obj) {
			return;
		}
		const auto file = Resolve(a_obj);
		if (a_event == Event::kDrop) {
			PlayFile(g_dropWhoosh);
			if (!file.empty()) {
				g_later.push_back({ Clock::now() + std::chrono::milliseconds(static_cast<int>(g_dropDelay * 1000)), file });
			}
			return;
		}
		PlayFile(file);
	}

	bool MuteVanillaEquip()
	{
		return g_enable && g_muteVanilla;
	}

	std::string KeyFor(RE::TESBoundObject* a_obj)
	{
		const auto r = ItemRules::Get(a_obj);
		return r.material.empty() ? r.type : r.type + "." + r.material;
	}

	std::string FileFor(RE::TESBoundObject* a_obj)
	{
		std::scoped_lock l(g_lock);
		return Resolve(a_obj);
	}

	std::string Check()
	{
		std::scoped_lock l(g_lock);
		std::string bad;
		auto        test = [&](const std::string& a_what, const std::string& a_file) {
            if (!a_file.empty() && !GetWav(a_file)) {
                bad += (bad.empty() ? "" : ", ") + a_what + " = " + a_file;
            }
		};
		for (const auto& [k, v] : g_types) test(k, v);
		for (const auto& [k, v] : g_keywords) test(k, v);
		test("Drop", g_dropWhoosh);
		if (!g_types.contains("misc")) {
			bad += (bad.empty() ? "" : ", ") + std::string("no [Types] misc (the sound for anything unlisted)");
		}
		return bad;
	}
}
