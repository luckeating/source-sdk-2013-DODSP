#include "SelfTest.h"

#include "Character.h"
#include "Sounds.h"
#include "Inventory.h"
#include "Magic.h"
#include "Overlay.h"
#include "UI.h"

#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <vector>

namespace Ashan::SelfTest
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// Vanilla forms (Skyrim.esm, ids checked against the file): what the test carries in and back out.
		constexpr RE::FormID kDagger = 0x0001397E;      // IronDagger      1x2
		constexpr RE::FormID kSword = 0x00012EB7;       // IronSword       1x3
		constexpr RE::FormID kGreatsword = 0x0001359D;  // IronGreatsword  2x4
		constexpr RE::FormID kArrow = 0x0001397D;       // IronArrow       1x3 x100
		constexpr RE::FormID kHelmet = 0x00012E4D;      // ArmorIronHelmet 2x2
		constexpr RE::FormID kPotion = 0x0003EADD;      // RestoreHealth01 1x1 x5
		constexpr RE::FormID kGold = 0x0000000F;        // Gold001 (the character steps pay halls with it)

		struct Step
		{
			const char*           name;
			std::function<int()>  run;  // 1 done, 0 wait, -1 fail
			float                 timeout{ 4.0f };
		};

		bool                      g_running = false;
		std::vector<Step>         g_steps;
		size_t                    g_i = 0;
		Clock::time_point         g_stepStart{};
		int                       g_pass = 0, g_fail = 0;
		std::map<RE::FormID, int> g_baseline;   // counts before the test
		std::map<RE::FormID, int> g_added;      // what the test put in (taken back out at the end)
		RE::TESForm*              g_baseRight = nullptr;
		std::string               g_note;       // detail for the current step's PASS/FAIL line
		std::string               g_carry;      // a note kept across the ticks of one step
		std::string               g_pageReport;
		std::string               g_uid;
		std::pair<int, int>       g_spot{};
		int                       g_waitCount = 0;

		void Print(const std::string& a_t)
		{
			SKSE::log::info("uitest: {}", a_t);
			if (auto* c = RE::ConsoleLog::GetSingleton()) {
				c->Print(("AshanCore uitest: " + a_t).c_str());
			}
		}

		RE::PlayerCharacter* P() { return RE::PlayerCharacter::GetSingleton(); }
		RE::TESBoundObject*  F(RE::FormID a_id) { return RE::TESForm::LookupByID<RE::TESBoundObject>(a_id); }

		int Count(RE::FormID a_id)
		{
			auto* o = F(a_id);
			if (!o || !P()) {
				return 0;
			}
			const auto counts = P()->GetInventoryCounts();
			const auto it = counts.find(o);
			return it == counts.end() ? 0 : it->second;
		}

		void Add(RE::FormID a_id, int a_n)
		{
			if (auto* o = F(a_id); o && P()) {
				P()->AddObjectToContainer(o, nullptr, a_n, nullptr);
				g_added[a_id] += a_n;
			}
		}

		bool Invariants()
		{
			Inv::RefreshNow();
			const auto v = Inv::Validate();
			if (!v.empty()) {
				g_note = "grid: " + v;
				return false;
			}
			return true;
		}

		bool RightIs(RE::FormID a_id)
		{
			auto* f = P() ? P()->GetEquippedObject(false) : nullptr;
			return f && f->GetFormID() == a_id;
		}

		void Finish(const char* a_why)
		{
			// Take back what the test brought, whatever happened.
			auto* player = P();
			if (player) {
				for (const auto& [id, n] : g_added) {
					auto* o = F(id);
					const int extra = Count(id) - g_baseline[id];
					if (o && extra > 0) {
						player->RemoveItem(o, extra, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
					}
				}
				if (g_baseRight && g_baseRight->As<RE::TESBoundObject>() && !RightIs(g_baseRight->GetFormID())) {
					RE::ActorEquipManager::GetSingleton()->EquipObject(player, g_baseRight->As<RE::TESBoundObject>());
				}
			}
			UI::SetInventoryOpen(false);
			Print(std::format("{} - {} passed, {} failed", a_why, g_pass, g_fail));
			g_running = false;
		}

		void Build()
		{
			g_steps.clear();
			g_steps.push_back({ "fill", [] {
								   Add(kDagger, 2);
								   Add(kSword, 1);
								   Add(kGreatsword, 1);
								   Add(kArrow, 30);
								   Add(kHelmet, 1);
								   Add(kPotion, 3);
								   return 1;
							   } });
			g_steps.push_back({ "sounds: every file named loads, and every test item has a sound", [] {
								   const auto bad = Sounds::Check();
								   if (!bad.empty()) {
									   g_note = "not playable: " + bad;
									   return -1;
								   }
								   std::string list;
								   for (const auto id : { kDagger, kSword, kGreatsword, kArrow, kHelmet, kPotion }) {
									   auto* o = F(id);
									   const auto file = Sounds::FileFor(o);
									   list += std::format("{}{} -> {}", list.empty() ? "" : ", ", Sounds::KeyFor(o), file.empty() ? "(none)" : file);
									   if (file.empty()) {
										   g_note = list;
										   return -1;
									   }
								   }
								   g_note = list;
								   return 1;
							   } });
			g_steps.push_back({ "fill: every unit has exactly one spot", [] {
								   if (!Invariants()) {
									   return -1;
								   }
								   const auto s = Inv::GetStats();
								   g_note = std::format("{} units, {} placed, {} overflow", s.units, s.placed, s.overflow);
								   const bool ok = !Inv::FirstUnitOf(kDagger).empty() && !Inv::FirstUnitOf(kGreatsword).empty() &&
				                                   !Inv::FirstUnitOf(kPotion).empty() && s.placed + s.overflow + s.floating == s.units;
								   return ok ? 1 : -1;
							   } });
			g_steps.push_back({ "page draws what the grid holds", [] {
								   // Only an answer about the state pushed after the fill counts: the page may still be
								   // drawing an older one (uitest run 2: "15 vs 21", the pre-fill pack).
								   static uint32_t target = 0;
								   if (g_waitCount++ == 0) {
									   g_pageReport.clear();
									   target = Inv::PushSeq() + 1;
									   Inv::RequestPush();
									   return 0;
								   }
								   if (g_waitCount % 10 == 0) {
									   Overlay::PostScript("window.AshanUI && AshanUI.selfCheck();");
								   }
								   // "test|page|<items drawn>|<held drawn>|<state seq>|"
								   std::vector<std::string> f;
								   for (std::size_t a = 0, b; a <= g_pageReport.size(); a = b + 1) {
									   b = g_pageReport.find('|', a);
									   if (b == std::string::npos) b = g_pageReport.size();
									   f.push_back(g_pageReport.substr(a, b - a));
								   }
								   if (f.size() < 5 || f[4].empty()) {
									   return 0;
								   }
								   const auto drawn = std::strtoul(f[2].c_str(), nullptr, 10);
								   const auto seq = std::strtoul(f[4].c_str(), nullptr, 10);
								   if (seq < target) {
									   g_pageReport.clear();
									   return 0;
								   }
								   const auto s = Inv::GetStats();
								   g_note = std::format("page drew {} of state {}, grid holds {}", drawn, seq, s.placed);
								   return drawn == static_cast<unsigned long>(s.placed) ? 1 : -1;
							   },
				6.0f });
			g_steps.push_back({ "tabs: Character opens and Pack comes back", [] {
								   // The page reports the open tab only if exactly that page is showing ("mismatch" otherwise).
								   static int phase = 0;
								   if (g_waitCount++ == 0) {
									   phase = 0;
									   g_pageReport.clear();
									   Overlay::PostScript("window.AshanUI && (AshanUI.setTab('char'), AshanUI.selfCheck());");
									   return 0;
								   }
								   std::vector<std::string> f;
								   for (std::size_t a = 0, b; a <= g_pageReport.size(); a = b + 1) {
									   b = g_pageReport.find('|', a);
									   if (b == std::string::npos) b = g_pageReport.size();
									   f.push_back(g_pageReport.substr(a, b - a));
								   }
								   if (f.size() < 6) {
									   if (g_waitCount % 10 == 0) {
										   Overlay::PostScript(phase == 0 ? "window.AshanUI && (AshanUI.setTab('char'), AshanUI.selfCheck());"
																		  : "window.AshanUI && (AshanUI.setTab('pack'), AshanUI.selfCheck());");
									   }
									   return 0;
								   }
								   const auto tab = f[5];
								   g_pageReport.clear();
								   if (phase == 0) {
									   if (tab != "char") {
										   g_note = "Character tab: page shows '" + tab + "'";
										   return -1;
									   }
									   phase = 1;
									   Overlay::PostScript("window.AshanUI && (AshanUI.setTab('pack'), AshanUI.selfCheck());");
									   return 0;
								   }
								   const auto s = Inv::GetStats();
								   const auto drawn = std::strtoul(f[2].c_str(), nullptr, 10);
								   g_note = std::format("back on '{}', page drew {} of {}", tab, drawn, s.placed);
								   return tab == "pack" && drawn == static_cast<unsigned long>(s.placed) ? 1 : -1;
							   },
				6.0f });
			g_steps.push_back({ "lift + place a dagger in the far corner", [] {
								   g_uid = Inv::FirstUnitOf(kDagger);
								   Inv::Command({ "lift", g_uid });
								   if (!Inv::PlaceFromEnd(g_uid)) {
									   g_note = "no free spot";
									   return -1;
								   }
								   const auto s = Inv::SpotOf(g_uid);
								   if (!s) {
									   g_note = "not placed";
									   return -1;
								   }
								   g_spot = *s;
								   g_note = std::format("at {},{}", s->first, s->second);
								   return Invariants() ? 1 : -1;
							   } });
			g_steps.push_back({ "the spot survives a rebuild", [] {
								   Inv::RefreshNow();
								   const auto s = Inv::SpotOf(g_uid);
								   g_note = s ? std::format("at {},{}", s->first, s->second) : "gone";
								   return s && *s == g_spot ? 1 : -1;
							   } });
			g_steps.push_back({ "equip the sword from the pack", [] {
								   // Starts from an empty right hand: equipping a sword over an identical one is a no-op
								   // (uitest run 3: hand already held an Iron Sword, pack 2 -> 2). Finish() re-equips it.
								   // Counted relative to what the player owns (uitest run 1).
								   static int  before = 0, frames = 0;
								   static bool sent = false;
								   auto*       player = P();
								   if (g_waitCount++ == 0) {
									   sent = false;
									   frames = 0;
									   if (auto* f = player ? player->GetEquippedObject(false) : nullptr; f && f->As<RE::TESBoundObject>()) {
										   RE::ActorEquipManager::GetSingleton()->UnequipObject(player, f->As<RE::TESBoundObject>());
									   }
									   return 0;
								   }
								   if (!sent) {
									   if (player && player->GetEquippedObject(false)) {
										   return 0;  // hand not empty yet
									   }
									   Inv::RefreshNow();
									   if (Inv::WornOf(kSword) != 0) {
										   return 0;  // the inventory entries still say worn: the pack has not caught up
									   }
									   before = Inv::PlacedOf(kSword);
									   Inv::Command({ "equip", Inv::FirstUnitOf(kSword) });
									   sent = true;
									   return 0;
								   }
								   if (!RightIs(kSword)) {
									   return 0;
								   }
								   // The hand updates a frame or more before the inventory entry is marked worn
								   // (uitest runs 3-4: judged in that gap, "2 -> 2"). Wait for the pack to settle; the
								   // step's timeout is the failure.
								   ++frames;
								   Inv::RefreshNow();
								   const int now = Inv::PlacedOf(kSword);
								   g_note = std::format("sword in hand, swords in the pack {} -> {} after {} frame(s)", before, now, frames);
								   if (Inv::WornOf(kSword) != 1 || now != before - 1) {
									   return 0;
								   }
								   return Invariants() ? 1 : -1;
							   } });
			g_steps.push_back({ "equip the greatsword: the sword comes back to the cursor", [] {
								   if (g_waitCount++ == 0) {
									   Inv::Command({ "equip", Inv::FirstUnitOf(kGreatsword) });
									   return 0;
								   }
								   Inv::RefreshNow();
								   if (!RightIs(kGreatsword) || Inv::FloatingOf(kSword) == 0) {
									   return 0;
								   }
								   g_note = "greatsword in hand, sword held";
								   Inv::Command({ "settleall" });
								   return Invariants() && Inv::FloatingOf(kSword) == 0 ? 1 : -1;
							   } });
			g_steps.push_back({ "unequip the greatsword to the cursor", [] {
								   if (g_waitCount++ == 0) {
									   Inv::Command({ "unequip", "eq:main:" + Inv::PlainKey(kGreatsword) + ":R" });
									   return 0;
								   }
								   Inv::RefreshNow();
								   if (RightIs(kGreatsword) || Inv::FloatingOf(kGreatsword) == 0) {
									   return 0;
								   }
								   Inv::Command({ "settleall" });
								   g_note = "back in the pack";
								   return Invariants() && !Inv::FirstUnitOf(kGreatsword).empty() ? 1 : -1;
							   } });
			g_steps.push_back({ "drop a dagger on the ground", [] {
								   static int before = 0;
								   if (g_waitCount++ == 0) {
									   before = Count(kDagger);
									   Inv::Command({ "drop", Inv::FirstUnitOf(kDagger) });
									   return 0;
								   }
								   if (Count(kDagger) != before - 1) {
									   return 0;
								   }
								   // Pick the test's dagger back off the floor (deleted, so the lab stays clean).
								   int found = 0;
								   if (auto* tes = RE::TES::GetSingleton()) {
									   tes->ForEachReferenceInRange(P(), 600.0f, [&](RE::TESObjectREFR* a_r) {
										   if (a_r && a_r->GetBaseObject() && a_r->GetBaseObject()->GetFormID() == kDagger && !a_r->IsDisabled()) {
											   a_r->Disable();
											   a_r->SetDelete(true);
											   ++found;
										   }
										   return RE::BSContainer::ForEachResult::kContinue;
									   });
								   }
								   g_added[kDagger] -= 1;
								   g_note = std::format("{} on the floor (removed)", found);
								   return Invariants() ? 1 : -1;
							   } });
			g_steps.push_back({ "use a potion", [] {
								   static int before = 0;
								   if (g_waitCount++ == 0) {
									   before = Count(kPotion);
									   Inv::Command({ "use", Inv::FirstUnitOf(kPotion) });
									   return 0;
								   }
								   if (Count(kPotion) != before - 1) {
									   return 0;
								   }
								   g_added[kPotion] -= 1;
								   g_note = "drunk";
								   return Invariants() ? 1 : -1;
							   } });
			g_steps.push_back({ "overfill: no spot = over-encumbered (I3), pickups refused (I4)", [] {
								   if (g_waitCount++ == 0) {
									   Add(kGreatsword, 12);  // 12 x (2x4) = 96 cells > a 13x7 pack
									   return 0;
								   }
								   Inv::RefreshNow();
								   if (!Inv::Overfull()) {
									   return g_waitCount > 30 ? -1 : 0;
								   }
								   const bool enc = P()->IsOverEncumbered();
								   const bool refuse = !Inv::WouldAcceptPickup(F(kGreatsword), 1);
								   g_note = std::format("over-encumbered {}, greatsword pickup refused {}", enc, refuse);
								   return enc && refuse && Invariants() ? 1 : -1;
							   } });
			g_steps.push_back({ "make room: encumbrance lifts", [] {
								   if (g_waitCount++ == 0) {
									   P()->RemoveItem(F(kGreatsword), 12, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
									   g_added[kGreatsword] -= 12;
									   return 0;
								   }
								   Inv::RefreshNow();
								   if (Inv::Overfull()) {
									   return 0;
								   }
								   g_note = "room again";
								   return !P()->IsOverEncumbered() && Inv::WouldAcceptPickup(F(kPotion), 1) && Invariants() ? 1 : -1;
							   } });
			// ---- the character (0.5.0). The real character is put aside for these steps and comes back in Finish. ----
			g_steps.push_back({ "creation: the screen shows, line-up art loads, a point redraws only what changed, every card sits by its item", [] {
								   if (g_waitCount++ == 0) {
									   Char::TestBackup();  // a fresh, uncreated character: the creation screen
									   g_pageReport.clear();
									   Overlay::PostScript("window.AshanUI && (AshanUI.setTab('char'), AshanUI.selfCheck());");
									   return 0;
								   }
								   std::vector<std::string> f;
								   for (std::size_t a = 0, b; a <= g_pageReport.size(); a = b + 1) {
									   b = g_pageReport.find('|', a);
									   if (b == std::string::npos) b = g_pageReport.size();
									   f.push_back(g_pageReport.substr(a, b - a));
								   }
								   if (f.size() > 8 && f[1] == "page") {
									   if (f[8] != "1") {  // the uncreated state may not have reached the page yet: ask again
										   if (g_waitCount > 60) {
											   g_note = "the creation page is not showing";
											   return -1;
										   }
										   g_pageReport.clear();
										   Overlay::PostScript("window.AshanUI && AshanUI.selfCheck();");
										   return 0;
									   }
									   g_pageReport.clear();
									   Overlay::PostScript("window.AshanUI && AshanUI.artCheck();");
									   return 0;
								   }
								   if (f.size() > 4 && f[1] == "art") {
									   g_note = std::format("{} of {} line-up pictures load{}", f[2], f[3], f[4].empty() ? "" : " - missing: " + f[4]);
									   g_carry = g_note;  // the runner clears g_note every tick: the create answer comes ticks later
									   if (f[2] != f[3] || f[3] == "0") return -1;
									   g_pageReport.clear();
									   Overlay::PostScript("window.AshanUI && AshanUI.createCheck();");
									   return 0;
								   }
								   if (f.size() > 4 && f[1] == "create") {
									   g_note = g_carry + std::format(", {} of {} screen checks{}", f[2], f[3], f[4].empty() ? "" : " - " + f[4]);
									   return f[2] == f[3] && f[3] != "0" ? 1 : -1;
								   }
								   return 0;
							   },
				8.0f });
			g_steps.push_back({ "character: a Warrior is created by the rules (C1-C5)", [] {
								   const auto err = Char::TestCreate("warrior");
								   const auto s = Char::Snap("sword");
								   const auto v = Char::Validate();
								   g_note = std::format("level {}, sword {} rank {}, {} points{}{}", s.level, s.value, s.rank, s.unspent, err.empty() ? "" : " - " + err, v.empty() ? "" : " - " + v);
								   return err.empty() && v.empty() && s.created && s.level == 1 && s.value == 1 && s.rank == 0 && s.unspent == 0 ? 1 : -1;
							   } });
			g_steps.push_back({ "character: Skyrim's values follow the sheet; armour adds to the gear's (C6)", [] {
								   if (g_waitCount++ < 30) return 0;  // two applies
								   const auto v = Char::Validate();
								   g_note = v.empty() ? std::format("one-handed {:.0f}", Char::VanillaSkillFor("sword")) : v;
								   return v.empty() ? 1 : -1;
							   } });
			g_steps.push_back({ "character: the page draws the sheet", [] {
								   if (g_waitCount++ == 0) {
									   g_pageReport.clear();
									   Overlay::PostScript("window.AshanUI && (AshanUI.setTab('char'), AshanUI.selfCheck());");
									   return 0;
								   }
								   std::vector<std::string> f;
								   for (std::size_t a = 0, b; a <= g_pageReport.size(); a = b + 1) {
									   b = g_pageReport.find('|', a);
									   if (b == std::string::npos) b = g_pageReport.size();
									   f.push_back(g_pageReport.substr(a, b - a));
								   }
								   if (f.size() < 9 || f[7] != "1") {
									   if (g_waitCount % 10 == 0) Overlay::PostScript("window.AshanUI && (AshanUI.setTab('char'), AshanUI.selfCheck());");
									   return 0;
								   }
								   g_note = std::format("{} skill rows, level {}, creation page {}", f[6], f[7], f[8] == "1" ? "shown" : "hidden");
								   return f[6] == "37" && f[8] == "0" ? 1 : -1;
							   },
				6.0f });
			g_steps.push_back({ "character: no points, no raise", [] {
								   Char::Command({ "char", "raise", "sword" });
								   g_note = Char::LastResult();
								   return Char::Snap("sword").value == 1 && g_note.starts_with("no:") ? 1 : -1;
							   } });
			g_steps.push_back({ "character: experience readies a level, it does not give one", [] {
								   Char::TestAddXP(1000);
								   const auto s = Char::Snap("sword");
								   g_note = std::format("{} experience, level {}", s.xp, s.level);
								   return s.xp >= 1000 && s.level == 1 ? 1 : -1;
							   } });
			g_steps.push_back({ "character: training at the lab hall gives level 2 and 5 points", [] {
								   const auto hall = Char::InHall();
								   if (hall.empty()) {
									   g_note = "the lab is not a hall (AshanCore_Trainers.ini [MoveLab])";
									   return -1;
								   }
								   Add(kGold, 3000);
								   Char::Command({ "char", "train" });
								   const auto s = Char::Snap("sword");
								   g_note = std::format("{} - level {}, {} points - {}", hall, s.level, s.unspent, Char::LastResult());
								   return s.level == 2 && s.unspent == 5 ? 1 : -1;
							   } });
			g_steps.push_back({ "character: raising costs n+1 (1>2 is 2, 2>3 is 3, then 4 is too dear)", [] {
								   Char::Command({ "char", "raise", "sword" });
								   Char::Command({ "char", "raise", "sword" });
								   Char::Command({ "char", "raise", "sword" });
								   const auto s = Char::Snap("sword");
								   g_note = std::format("sword {}, {} points left - {}", s.value, s.unspent, Char::LastResult());
								   return s.value == 3 && s.unspent == 0 ? 1 : -1;
							   } });
			g_steps.push_back({ "character: Expert waits for skill 4 (C4)", [] {
								   Char::Command({ "char", "rank", "sword" });
								   g_note = Char::LastResult();
								   return Char::Snap("sword").rank == 0 && g_note.starts_with("no:") ? 1 : -1;
							   } });
			g_steps.push_back({ "character: a hall teaches a new skill for gold", [] {
								   // A skill the test Warrior did not pick at creation (it takes the first two it may learn:
								   // Axe and Mace), and the answer must be a yes (uitest build 57 passed on "already learned").
								   const auto before = Char::Snap("dagger");
								   Char::Command({ "char", "learn", "dagger" });
								   const auto s = Char::Snap("dagger");
								   g_note = Char::LastResult();
								   return before.value == 0 && s.value == 1 && s.rank == 0 && g_note.starts_with("ok:") ? 1 : -1;
							   } });
			g_steps.push_back({ "character: a class ceiling holds (Warrior never learns Fire Magic, C2)", [] {
								   Char::Command({ "char", "learn", "fire" });
								   g_note = Char::LastResult();
								   return Char::Snap("fire").value == 0 && g_note.starts_with("no:") ? 1 : -1;
							   } });
			g_steps.push_back({ "magic: a book is worn, a scroll binds to a page, the page goes in the left hand (M1-M3)", [] {
								   const auto err = Magic::TestBindAndCast();
								   g_note = err.empty() ? "Heal bound, active and in the left hand; book and scroll back out" : err;
								   return err.empty() || err.starts_with("skipped") ? 1 : -1;
							   } });
			g_steps.push_back({ "magic: no contradictions (M1-M4)", [] {
								   if (g_waitCount++ < 30) return 0;
								   const auto v = Magic::Validate();
								   g_note = v.empty() ? "no contradictions" : v;
								   return v.empty() ? 1 : -1;
							   } });
			g_steps.push_back({ "character: the ledger is whole (C1-C6)", [] {
								   if (g_waitCount++ < 30) return 0;
								   const auto v = Char::Validate();
								   g_note = v.empty() ? "no contradictions" : v;
								   return v.empty() ? 1 : -1;
							   } });
			g_steps.push_back({ "nothing lost, nothing duplicated", [] {
								   // Every test form is at baseline + what the test still holds (dropped/drunk accounted for).
								   for (const auto& [id, n] : g_added) {
									   if (id == kGold) continue;  // spent at the lab hall on purpose
									   const int expect = g_baseline[id] + n;
									   if (Count(id) != expect) {
										   g_note = std::format("form {:08X}: {} carried, {} expected", id, Count(id), expect);
										   return -1;
									   }
								   }
								   g_note = "counts match";
								   return 1;
							   } });
		}
	}

	void Toggle()
	{
		if (g_running) {
			Finish("stopped by key");
			return;
		}
		auto* player = P();
		auto* cell = player ? player->GetParentCell() : nullptr;
		const char* edid = cell ? cell->GetFormEditorID() : nullptr;
		if (!edid || std::string_view(edid) != "AshanMoveLab") {
			Print(std::format("only runs in the movement lab (coc AshanMoveLab) - this cell is '{}'", edid ? edid : "?"));
			return;
		}
		if (!Overlay::Ready()) {
			Print("the UI is not running: " + Overlay::Problem());
			return;
		}
		g_baseline.clear();
		g_added.clear();
		for (const auto id : { kDagger, kSword, kGreatsword, kArrow, kHelmet, kPotion }) {
			g_baseline[id] = Count(id);
		}
		g_baseRight = player->GetEquippedObject(false);
		Build();
		g_i = 0;
		g_pass = g_fail = 0;
		g_waitCount = 0;
		g_stepStart = Clock::now();
		g_running = true;
		UI::SetInventoryOpen(true);
		Print(std::format("started - {} steps (the inventory opens; press the key again to stop)", g_steps.size()));
	}

	void Tick()
	{
		if (!g_running) {
			return;
		}
		if (g_i >= g_steps.size()) {
			Finish("done");
			return;
		}
		auto& s = g_steps[g_i];
		g_note.clear();
		int r = s.run();
		const float t = std::chrono::duration<float>(Clock::now() - g_stepStart).count();
		if (r == 0 && t > s.timeout) {
			r = -1;
			g_note = "timed out " + g_note;
		}
		if (r != 0) {
			if (r > 0) {
				++g_pass;
			} else {
				++g_fail;
			}
			Print(std::format("{} {} - {}", r > 0 ? "PASS" : "FAIL", s.name, g_note));
			++g_i;
			g_waitCount = 0;
			g_stepStart = Clock::now();
		}
	}

	void OnPageReport(const std::string& a_line)
	{
		g_pageReport = a_line;
	}
}
