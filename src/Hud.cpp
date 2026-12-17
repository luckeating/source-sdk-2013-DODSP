#include "Hud.h"

#include "Character.h"

#include "Inventory.h"
#include "Magic.h"
#include "Json.h"
#include "Overlay.h"
#include "Settings.h"
#include "UI.h"

#include <chrono>
#include <cmath>

namespace Ashan::Hud
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		Clock::time_point g_lastBuild{}, g_lastHide{};
		std::string       g_last;
		bool              g_hidden = false;

		// hudmenu.swf (Skyrim - Interface.bsa) children of _root.HUDMovieBaseInstance that ours replace.
		// Found by walking the movie's display list: Health / Magica / Stamina meters, CompassShoutMeterHolder
		// (compass, quest markers, shout meter), Crosshair, the activate prompt (RolloverNameInstance,
		// RolloverInfoInstance, GrayBarInstance, ActivateButton_tf), EnemyHealth_mc, FloatingQuestMarkerInstance.
		// Kept: messages, subtitles, quest updates, sneak eye, location names, tutorials, charge meters, arrow count.
		constexpr const char* kHide[] = { "Health", "Magica", "Stamina", "CompassShoutMeterHolder", "Crosshair", "RolloverNameInstance",
			"RolloverInfoInstance", "GrayBarInstance", "ActivateButton_tf", "EnemyHealth_mc", "FloatingQuestMarkerInstance" };

		void SetVanillaHidden(bool a_hide)
		{
			auto* ui = RE::UI::GetSingleton();
			auto  movie = ui ? ui->GetMovieView("HUD Menu") : nullptr;
			if (!movie) {
				return;
			}
			// Scale, not _visible/_alpha: the HUD's own script rewrites those (HUD modes, meter fades) but never the
			// scale, so a scaled-out piece stays out. Re-applied twice a second anyway.
			const RE::GFxValue s(a_hide ? 0.0 : 100.0);
			for (const char* name : kHide) {
				const auto base = std::string("_root.HUDMovieBaseInstance.") + name;
				movie->SetVariable((base + "._xscale").c_str(), s, RE::GFxMovie::SetVarType::kNormal);
				movie->SetVariable((base + "._yscale").c_str(), s, RE::GFxMovie::SetVarType::kNormal);
			}
			g_hidden = a_hide;
		}

		std::string KeyName(std::uint32_t a_dx)
		{
			static const char* row1 = "QWERTYUIOP";  // 0x10..0x19
			static const char* row2 = "ASDFGHJKL";   // 0x1E..0x26
			static const char* row3 = "ZXCVBNM";     // 0x2C..0x32
			if (a_dx >= 0x10 && a_dx <= 0x19) return std::string(1, row1[a_dx - 0x10]);
			if (a_dx >= 0x1E && a_dx <= 0x26) return std::string(1, row2[a_dx - 0x1E]);
			if (a_dx >= 0x2C && a_dx <= 0x32) return std::string(1, row3[a_dx - 0x2C]);
			if (a_dx >= 0x02 && a_dx <= 0x0B) return std::string(1, "1234567890"[a_dx - 0x02]);
			switch (a_dx) {
			case 0x39:
				return "Space";
			case 0x1C:
				return "Enter";
			case 0x0F:
				return "Tab";
			case 0x2A:
				return "Shift";
			case 0x1D:
				return "Ctrl";
			case 0x38:
				return "Alt";
			default:
				return "E";
			}
		}

		std::string StripTags(const std::string& a_s)
		{
			std::string out;
			bool        tag = false;
			for (const char c : a_s) {
				if (c == '<') {
					tag = true;
				} else if (c == '>') {
					tag = false;
				} else if (!tag) {
					out += c;
				}
			}
			return out;
		}

		float Pct(RE::Actor* a_a, RE::ActorValue a_av, float& a_cur, float& a_max)
		{
			auto* o = a_a->AsActorValueOwner();
			a_cur = o ? o->GetActorValue(a_av) : 0.0f;
			a_max = a_a->GetActorValueMax(a_av);
			return a_max > 0.0f ? (std::clamp)(a_cur / a_max, 0.0f, 1.0f) : 0.0f;
		}

		// Level, XP and the Character tab's numbers. XP is Skyrim's own (until the levelling rework replaces it);
		// "pts" are the perk points waiting to be spent, "up" whether a level-up is waiting (vanilla: sleep).
		std::string CharJson(RE::PlayerCharacter* a_p)
		{
			Json::Obj c;
			float     xp = 0, th = 0;
			if (auto* sk = a_p->GetInfoRuntimeData().skills; sk && sk->data) {
				xp = sk->data->xp;
				th = sk->data->levelThreshold;
			}
			auto* o = a_p->AsActorValueOwner();
			auto av = [o](RE::ActorValue a_v) { return o ? static_cast<int>(std::lround(o->GetActorValue(a_v))) : 0; };
			if (Settings::GetCharacter().enable) {
				Char::AddHudFields(c);  // the character owns level, experience and points
			} else {
				c.n("lvl", a_p->GetLevel()).n("xp", static_cast<int>(xp)).n("xpMax", static_cast<int>(th));
				c.n("pts", a_p->GetPlayerRuntimeData().perkCount).b("up", th > 0.0f && xp >= th);
			}
			c.n("ar", av(RE::ActorValue::kDamageResist));
			c.n("rFire", av(RE::ActorValue::kResistFire)).n("rFrost", av(RE::ActorValue::kResistFrost)).n("rShock", av(RE::ActorValue::kResistShock));
			c.n("rMagic", av(RE::ActorValue::kResistMagic)).n("rPoison", av(RE::ActorValue::kPoisonResist)).n("rDisease", av(RE::ActorValue::kResistDisease));
			return c.str();
		}

		std::string Build()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return {};
			}
			Json::Obj o;
			float     c = 0, m = 0;
			o.n("hp", static_cast<int>(Pct(player, RE::ActorValue::kHealth, c, m) * 1000));
			o.n("hpv", static_cast<int>(c)).n("hpm", static_cast<int>(m));
			o.n("sp", static_cast<int>(Pct(player, RE::ActorValue::kStamina, c, m) * 1000));
			o.n("spv", static_cast<int>(c)).n("spm", static_cast<int>(m));
			o.n("mp", static_cast<int>(Pct(player, RE::ActorValue::kMagicka, c, m) * 1000));
			o.n("mpv", static_cast<int>(c)).n("mpm", static_cast<int>(m));

			// What the reticle is on: an enemy (health bar) or something to use (prompt).
			std::string prompt, enemy;
			if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
				auto ref = pick->GetActiveTarget().get();
				if (ref && ref.get() != player) {
					auto* actor = ref->As<RE::Actor>();
					if (actor && !actor->IsDead() && actor->IsHostileToActor(player)) {
						float ec = 0, em = 0;
						const float p = Pct(actor, RE::ActorValue::kHealth, ec, em);
						Json::Obj eo;
						eo.s("name", actor->GetDisplayFullName() ? actor->GetDisplayFullName() : "").n("pct", static_cast<int>(p * 1000));
						// Identify Monster (Might and Magic VII): Normal health, Expert level, Grandmaster resistances.
						const int idr = Char::IdentifyMonsterRank();
						if (idr >= 0) {
							eo.n("hpv", static_cast<int>(ec)).n("hpm", static_cast<int>(em));
						}
						if (idr >= 1) {
							eo.n("lvl", actor->GetLevel());
						}
						if (idr >= 3) {
							auto* ov = actor->AsActorValueOwner();
							auto  rv = [ov](RE::ActorValue v) { return ov ? static_cast<int>(std::lround(ov->GetActorValue(v))) : 0; };
							eo.s("res", std::format("Fire {}% · Frost {}% · Shock {}% · Magic {}% · Poison {}%", rv(RE::ActorValue::kResistFire),
											rv(RE::ActorValue::kResistFrost), rv(RE::ActorValue::kResistShock), rv(RE::ActorValue::kResistMagic),
											rv(RE::ActorValue::kPoisonResist)));
						}
						enemy = eo.str();
					} else if (auto* base = ref->GetBaseObject()) {
						RE::BSString text;
						if (base->GetActivateText(ref.get(), text) && text.c_str()) {
							auto clean = StripTags(text.c_str());
							std::string verb = clean, name;
							if (const auto nl = clean.find('\n'); nl != std::string::npos) {
								verb = clean.substr(0, nl);
								name = clean.substr(nl + 1);
							} else if (const char* dn = ref->GetDisplayFullName()) {
								name = dn;
								if (verb.size() > name.size() && verb.ends_with(name)) {
									verb = verb.substr(0, verb.size() - name.size());
								}
							}
							auto trim = [](std::string s) {
								while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back();
								while (!s.empty() && (s.front() == ' ' || s.front() == '\n')) s.erase(s.begin());
								return s;
							};
							verb = trim(verb);
							name = trim(name);
							if (!verb.empty() || !name.empty()) {
								auto* cm = RE::ControlMap::GetSingleton();
								const auto key = cm ? cm->GetMappedKey("Activate", RE::INPUT_DEVICE::kKeyboard) : 0x12u;
								prompt = Json::Obj().s("key", KeyName(key)).s("verb", verb).s("name", name).str();
							}
						}
					}
				}
			}
			o.raw("prompt", prompt).raw("enemy", enemy).raw("ch", CharJson(player));
			o.raw("eq", Inv::EquippedIconsJson()).raw("belt", Inv::BeltJson()).b("over", Inv::Overfull());
			Magic::AddHudFields(o);
			return o.str();
		}
	}

	void Tick(bool a_gameplay)
	{
		const auto now = Clock::now();
		const bool overlayOn = Overlay::Ready();
		const bool wantHidden = overlayOn && Settings::GetUI().hideVanillaHud;
		if (now - g_lastHide > std::chrono::milliseconds(500) || wantHidden != g_hidden) {
			g_lastHide = now;
			if (wantHidden || g_hidden) {
				SetVanillaHidden(wantHidden);
			}
		}
		if (!a_gameplay || !overlayOn || now - g_lastBuild < std::chrono::milliseconds(66)) {
			return;
		}
		g_lastBuild = now;
		auto j = Build();
		if (!j.empty() && j != g_last) {
			g_last = j;
			Overlay::PostScript("window.AshanUI && AshanUI.hud(" + j + ");", "hud");
		}
	}

	void ForcePush() { g_last.clear(); }

	void RestoreVanilla()
	{
		if (g_hidden) {
			SetVanillaHidden(false);
		}
	}
}
