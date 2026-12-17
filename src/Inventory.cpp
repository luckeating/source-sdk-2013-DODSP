#include "Inventory.h"

#include "Grid.h"
#include "ItemRules.h"
#include "Sounds.h"

#include <atomic>
#include "Json.h"
#include "Magic.h"
#include "Overlay.h"
#include "Settings.h"
#include "UI.h"

#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

// Windows.h (pulled in by the SKSE headers) maps GetObject to GetObjectA.
#undef GetObject

namespace Ashan::Inv
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		void Notify(const char* a_text)
		{
			// RE::DebugNotification (the top-left message line).
			using func_t = void (*)(const char*, const char*, bool);
			static REL::Relocation<func_t> func{ REL::ID(52933) };
			func(a_text, nullptr, true);
		}

		// ---- the game's inventory, grouped into variants -------------------------------------------------------------
		struct Variant
		{
			RE::TESBoundObject*                               obj{ nullptr };
			std::uint64_t                                     hash{ 0 };
			std::string                                       key;
			std::string                                       name;
			ItemRules::Rule                                   rule;
			int                                               count{ 0 };
			int                                               plain{ 0 };  // not in any extra list (hash 0 only)
			int                                               wornR{ 0 }, wornL{ 0 };
			int                                               wornB{ 0 };  // the spell book worn in the Book slot (Magic)
			RE::ExtraDataList*                                wornListR{ nullptr };
			RE::ExtraDataList*                                wornListL{ nullptr };
			std::vector<std::pair<RE::ExtraDataList*, int>>   lists;  // not worn, with this hash
			bool                                              quest{ false };
			RE::EnchantmentItem*                              ench{ nullptr };

			int Free() const { return (std::max)(0, count - wornR - wornL - wornB); }
			int Units() const { return rule.noSpace ? 0 : (Free() + rule.stack - 1) / rule.stack; }
			int UnitCount(int a_i) const { return (std::clamp)(Free() - a_i * rule.stack, 0, rule.stack); }
			RE::ExtraDataList* AnyList() const { return lists.empty() ? nullptr : lists.front().first; }
		};

		std::uint64_t Fnv(std::uint64_t a_h, const void* a_p, size_t a_n)
		{
			auto* b = static_cast<const std::uint8_t*>(a_p);
			for (size_t i = 0; i < a_n; ++i) {
				a_h = (a_h ^ b[i]) * 0x100000001B3ull;
			}
			return a_h;
		}

		// What makes two stacks of the same base item different (Skyrim keeps them apart too).
		std::uint64_t HashList(const RE::ExtraDataList* a_x, RE::EnchantmentItem** a_ench = nullptr, bool* a_quest = nullptr)
		{
			if (!a_x) {
				return 0;
			}
			std::uint64_t h = 0xCBF29CE484222325ull;
			bool          any = false;
			if (auto* e = a_x->GetByType<RE::ExtraEnchantment>(); e && e->enchantment) {
				const auto id = e->enchantment->GetFormID();
				h = Fnv(h, &id, sizeof(id));
				any = true;
				if (a_ench) {
					*a_ench = e->enchantment;
				}
			}
			if (auto* e = a_x->GetByType<RE::ExtraHealth>(); e) {
				const auto t = static_cast<std::int32_t>(e->health * 1000.0f);
				h = Fnv(h ^ 1, &t, sizeof(t));
				any = true;
			}
			if (auto* e = a_x->GetByType<RE::ExtraTextDisplayData>(); e && !e->displayName.empty()) {
				h = Fnv(h ^ 2, e->displayName.c_str(), e->displayName.size());
				any = true;
			}
			if (auto* e = a_x->GetByType<RE::ExtraOwnership>(); e && e->owner) {
				const auto id = e->owner->GetFormID();
				h = Fnv(h ^ 3, &id, sizeof(id));
				any = true;
			}
			if (auto* e = a_x->GetByType<RE::ExtraPoison>(); e && e->poison) {
				const auto id = e->poison->GetFormID();
				h = Fnv(h ^ 4, &id, sizeof(id));
				any = true;
			}
			if (auto* e = a_x->GetByType<RE::ExtraSoul>(); e) {
				std::uint8_t s = 0;
				std::memcpy(&s, &e->soul, 1);  // SOUL_LEVEL in a one-byte enum set
				h = Fnv(h ^ 5, &s, sizeof(s));
				any = true;
			}
			// A spell book is its own variant: its pages belong to that one book (Magic, M1). Only books: other items
			// keep stacking whatever unique id the game gives them.
			if (auto* e = a_x->GetByType<RE::ExtraUniqueID>(); e && e->uniqueID && Magic::IsBook(RE::TESForm::LookupByID<RE::TESBoundObject>(e->baseID))) {
				const auto id = e->uniqueID;
				h = Fnv(h ^ 6, &id, sizeof(id));
				any = true;
			}
			if (a_quest && a_x->HasType(RE::ExtraDataType::kAliasInstanceArray)) {
				*a_quest = true;
			}
			return any ? (h == 0 ? 1 : h) : 0;
		}

		std::string KeyOf(RE::FormID a_id, std::uint64_t a_hash) { return std::format("{:08X}:{:x}", a_id, a_hash); }

		struct Snapshot
		{
			std::map<std::string, Variant> vars;
			int                            gold{ 0 };
			int                            keys{ 0 };
		};

		Snapshot Take()
		{
			Snapshot s;
			auto*    player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return s;
			}
			auto inv = player->GetInventory();
			for (auto& [obj, data] : inv) {
				const int total = data.first;
				if (!obj || total <= 0) {
					continue;
				}
				if (obj->GetFormID() == 0x0000000F) {
					s.gold += total;
					continue;
				}
				if (!obj->GetPlayable()) {
					continue;  // skins and other non-playable items: not the player's to carry
				}
				auto get = [&](std::uint64_t a_hash) -> Variant& {
					const auto k = KeyOf(obj->GetFormID(), a_hash);
					auto&      v = s.vars[k];
					if (!v.obj) {
						v.obj = obj;
						v.hash = a_hash;
						v.key = k;
						v.rule = ItemRules::Get(obj);
						v.name = obj->GetName() ? obj->GetName() : "";
					}
					return v;
				};
				int   inLists = 0;
				auto* entry = data.second.get();
				if (entry && entry->extraLists) {
					for (auto* x : *entry->extraLists) {
						if (!x) {
							continue;
						}
						const int            c = (std::max)(1, x->GetCount());
						RE::EnchantmentItem* ench = nullptr;
						bool                 quest = false;
						const auto           h = HashList(x, &ench, &quest);
						auto&                v = get(h);
						v.count += c;
						v.quest = v.quest || quest;
						if (ench) {
							v.ench = ench;
						}
						if (auto* t = x->GetByType<RE::ExtraTextDisplayData>(); t && !t->displayName.empty()) {
							v.name = t->displayName.c_str();
						}
						if (Magic::IsWornBook(obj, x)) {
							v.wornB += c;
						} else if (x->HasType(RE::ExtraDataType::kWorn)) {
							v.wornR += c;
							v.wornListR = x;
						} else if (x->HasType(RE::ExtraDataType::kWornLeft)) {
							v.wornL += c;
							v.wornListL = x;
						} else {
							v.lists.emplace_back(x, c);
						}
						inLists += c;
					}
				}
				if (const int plain = total - inLists; plain > 0) {
					auto& v = get(0);
					v.count += plain;
					v.plain += plain;
				}
			}
			for (auto& [k, v] : s.vars) {
				if (v.rule.type == "key") {
					s.keys += v.count;
				}
			}
			return s;
		}

		// ---- state ---------------------------------------------------------------------------------------------------
		std::recursive_mutex g_lock;  // everything below; main thread in practice, but co-save callbacks run elsewhere
		Grid::Pack           g_pack(13, 7);
		Snapshot             g_snap;
		std::vector<Grid::Need> g_needs;
		bool                 g_dirty = true;
		bool                 g_pushWanted = true;
		std::atomic<uint32_t> g_pushSeq{ 0 };  // numbers every state sent to the page; the page echoes it back
		bool                 g_overfull = false;
		Clock::time_point    g_lastRefresh{};
		std::set<std::string> g_watchdogSeen;

		// Variants that will gain a unit soon (unequipped / displaced by an equip): the new unit goes to the cursor.
		std::map<std::string, std::pair<int, Clock::time_point>> g_pendingFloat;  // key -> (units before, expiry)

		// Loot that arrived from a container while its menu was open: hand back what has no spot (I4).
		struct Arrival
		{
			RE::FormID base{ 0 };
			RE::FormID from{ 0 };
			int        count{ 0 };
		};
		std::vector<Arrival> g_arrivals;  // guarded by g_lock

		// Belt: nine variant keys (stable across saves through the co-save's form id resolution).
		std::array<std::string, 9> g_belt;
		// Scroll groups (Half-Life 2): a slot that holds a scroll can hold more kinds of scroll; the key opens the
		// group above the slot and steps down it, attack reads the lit one (Magic::SetGroup / ScrollAttack).
		std::array<std::vector<std::string>, 9> g_beltMore;
		bool IsScrollKey(const std::string& a_key);

		void NeedsFromSnapshot()
		{
			g_needs.clear();
			for (const auto& [k, v] : g_snap.vars) {
				if (const int u = v.Units(); u > 0) {
					g_needs.push_back({ k, v.rule.w, v.rule.h, u });
				}
			}
		}

		void Watchdog()
		{
			const auto v = g_pack.Validate(g_needs);
			if (!v.empty() && g_watchdogSeen.insert(v).second) {
				SKSE::log::info("INVARIANT I1/{} broken: {} (grid rebuilt from the game's inventory)", v.substr(0, 2), v);
				// The game owns the truth: forget every spot that disagrees and rebuild.
				g_pack.SetRemembered({});
				g_pack.Rebuild(g_needs);
			}
		}

		void ContainerReturns();

		void Refresh()
		{
			std::scoped_lock l(g_lock);
			const auto&      ui = Settings::GetUI();
			if (g_pack.W() != ui.gridWidth || g_pack.H() != ui.gridHeight) {
				g_pack.Resize(ui.gridWidth, ui.gridHeight);
			}
			std::map<std::string, int> unitsBefore;
			for (const auto& n : g_needs) {
				unitsBefore[n.key] = n.units;
			}
			g_snap = Take();
			NeedsFromSnapshot();
			g_pack.Rebuild(g_needs);

			// Units that came back from an equip slot go to the cursor (Diablo 2), only while the menu is open.
			const auto now = Clock::now();
			for (auto it = g_pendingFloat.begin(); it != g_pendingFloat.end();) {
				const auto v = g_snap.vars.find(it->first);
				const int  units = v == g_snap.vars.end() ? 0 : v->second.Units();
				if (units > it->second.first) {
					if (UI::InventoryOpen()) {
						g_pack.Lift({ it->first, units - 1 });
					}
					it = g_pendingFloat.erase(it);
				} else if (now > it->second.second) {
					it = g_pendingFloat.erase(it);
				} else {
					++it;
				}
			}
			Watchdog();
			ContainerReturns();

			const bool over = Settings::GetUI().gridCarryRule && g_pack.Overfull();
			if (over != g_overfull) {
				g_overfull = over;
				SKSE::log::info("pack: {} ({} unit(s) without a spot)", over ? "over-encumbered" : "everything has a spot again", g_pack.Overflow().size());
				if (over) {
					Notify("Your pack is full - you are over-encumbered.");
				}
			}
			g_dirty = false;
			g_pushWanted = true;
			g_lastRefresh = now;
		}

		void RefreshIfDirty()
		{
			std::scoped_lock l(g_lock);
			if (g_dirty) {
				Refresh();
			}
		}

		const Variant* FindVar(const std::string& a_key)
		{
			const auto it = g_snap.vars.find(a_key);
			return it == g_snap.vars.end() ? nullptr : &it->second;
		}

		// A key of one of our spell scrolls (by its base form: the binding outlives the last one carried).
		RE::TESBoundObject* ObjOfKey(const std::string& a_key)
		{
			try {
				return a_key.empty() ? nullptr : RE::TESForm::LookupByID<RE::TESBoundObject>(static_cast<RE::FormID>(std::stoul(a_key.substr(0, a_key.find(':')), nullptr, 16)));
			} catch (...) {
				return nullptr;
			}
		}
		bool IsScrollKey(const std::string& a_key) { return Magic::IsScroll(ObjOfKey(a_key)); }

		// ---- I4: hand back loot that does not fit ---------------------------------------------------------------------
		void ContainerReturns()
		{
			if (g_arrivals.empty()) {
				return;
			}
			auto arrivals = std::move(g_arrivals);
			g_arrivals.clear();
			auto* ui = RE::UI::GetSingleton();
			if (!Settings::GetUI().gridCarryRule || !Overlay::Ready() || !ui || !ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) || !g_pack.Overfull()) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			bool  returned = false;
			// Newest arrivals first: they are the ones that did not fit.
			for (auto a = arrivals.rbegin(); a != arrivals.rend(); ++a) {
				auto* from = RE::TESForm::LookupByID<RE::TESObjectREFR>(a->from);
				if (!from || !player) {
					continue;
				}
				// Overflow units of this base form, per variant.
				std::map<std::string, int> over;
				for (const auto& id : g_pack.Overflow()) {
					if (const auto* v = FindVar(id.key); v && v->obj && v->obj->GetFormID() == a->base && !v->quest) {
						over[id.key] += v->UnitCount(id.idx);
					}
				}
				int left = a->count;
				for (auto& [key, n] : over) {
					auto* v = const_cast<Variant*>(FindVar(key));
					int   give = (std::min)(n, left);
					// From the lists first (they carry the variant), then plain.
					for (auto& [x, c] : v->lists) {
						const int k = (std::min)(give, c);
						if (k > 0) {
							player->RemoveItem(v->obj, k, RE::ITEM_REMOVE_REASON::kStoreInContainer, x, from);
							give -= k;
							left -= k;
							returned = true;
						}
					}
					if (give > 0 && v->plain > 0) {
						const int k = (std::min)(give, v->plain);
						player->RemoveItem(v->obj, k, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, from);
						left -= k;
						returned = true;
					}
					if (left <= 0) {
						break;
					}
				}
			}
			if (returned) {
				SKSE::log::info("pack: loot that did not fit was handed back to the container (I4)");
				Notify("Not enough room in your pack.");
				g_dirty = true;  // the next tick rebuilds with what is really carried now
			}
		}

		// ---- JSON for the page -----------------------------------------------------------------------------------------
		std::string ItemJson(const Variant& a_v, const std::string& a_uid, int a_count, int a_x = -1, int a_y = -1)
		{
			Json::Obj o;
			o.s("u", a_uid).s("k", a_v.key).s("n", a_v.name).s("t", a_v.rule.typeLabel).s("ty", a_v.rule.type).s("ic", a_v.rule.icon);
			o.n("w", a_v.rule.w).n("h", a_v.rule.h).n("c", a_count).s("st", a_v.rule.slot).b("q", a_v.quest).b("th", a_v.rule.twoHanded);
			if (a_x >= 0) {
				o.n("x", a_x).n("y", a_y);
			}
			o.n("val", a_v.obj ? a_v.obj->GetGoldValue() : 0);
			if (const int sch = Magic::SchoolOf(a_v.obj); sch >= 0) {
				o.s("sch", Magic::SchoolName(sch)).s("spell", Magic::ScrollIdOf(a_v.obj));
			}
			if (auto* w = a_v.obj ? a_v.obj->As<RE::TESObjectWEAP>() : nullptr) {
				o.n("dmg", w->GetAttackDamage());
			}
			if (auto* ar = a_v.obj ? a_v.obj->As<RE::TESObjectARMO>() : nullptr) {
				o.n("ar", ar->GetArmorRating());
			}
			auto* ench = a_v.ench;
			if (!ench && a_v.obj) {
				if (auto* ef = a_v.obj->As<RE::TESEnchantableForm>()) {
					ench = ef->formEnchanting;
				}
			}
			if (ench && ench->GetName()) {
				o.s("ench", ench->GetName());
			}
			return o.str();
		}

		// Which equipment slot a worn variant fills.
		std::string WornSlot(const Variant& a_v, bool a_left)
		{
			const auto& s = a_v.rule.slot;
			if (a_v.obj->GetFormType() == RE::FormType::Weapon) {
				return a_left ? "off" : "main";
			}
			if (a_v.obj->GetFormType() == RE::FormType::Light) {
				return "off";
			}
			return s.empty() || s == "use" ? "other" : s;
		}

		std::string StateJson()
		{
			Json::Obj  root;
			Json::Arr  items, held, overflow, other;
			Json::Obj  eq;
			std::set<std::string> usedSlots;
			bool       twoHanded = false;
			root.n("seq", static_cast<int>(g_pushSeq.load())).n("w", g_pack.W()).n("h", g_pack.H()).n("gold", g_snap.gold).n("keys", g_snap.keys).b("over", g_pack.Overfull());
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				const char* pn = player->GetDisplayFullName();
				root.s("pname", pn ? pn : "").n("plevel", player->GetLevel());
			}
			for (const auto& p : g_pack.PlacedUnits()) {
				if (const auto* v = FindVar(p.id.key)) {
					items.raw(ItemJson(*v, p.id.Str(), v->UnitCount(p.id.idx), p.x, p.y));
				}
			}
			for (const auto& id : g_pack.Floating()) {
				if (const auto* v = FindVar(id.key)) {
					held.raw(ItemJson(*v, id.Str(), v->UnitCount(id.idx)));
				}
			}
			for (const auto& id : g_pack.Overflow()) {
				if (const auto* v = FindVar(id.key)) {
					overflow.raw(ItemJson(*v, id.Str(), v->UnitCount(id.idx)));
				}
			}
			for (const auto& [k, v] : g_snap.vars) {
				for (const bool left : { false, true }) {
					const int n = left ? v.wornL : v.wornR;
					if (n <= 0) {
						continue;
					}
					auto slot = WornSlot(v, left);
					if (slot != "other" && !usedSlots.insert(slot).second) {
						slot = "other";
					}
					if (slot == "main" && v.rule.twoHanded) {
						twoHanded = true;
					}
					const auto j = ItemJson(v, "eq:" + slot + ":" + k + (left ? ":L" : ":R"), n);
					if (slot == "other") {
						other.raw(j);
					} else {
						eq.raw(slot, j);
					}
				}
			}
			for (const auto& [k, v] : g_snap.vars) {
				if (v.wornB > 0) {
					eq.raw("book", ItemJson(v, "eq:book:" + k + ":B", v.wornB));
				}
			}
			root.raw("items", items.str()).raw("held", held.str()).raw("overflow", overflow.str()).raw("other", other.str());
			root.raw("eq", eq.str()).b("twoHanded", twoHanded).raw("belt", BeltJson());
			return root.str();
		}

		void Push()
		{
			++g_pushSeq;
			Overlay::PostScript("window.AshanUI && AshanUI.inv(" + StateJson() + ");", "inv");
			g_pushWanted = false;
		}

		// ---- game actions --------------------------------------------------------------------------------------------
		RE::BGSEquipSlot* HandSlot(bool a_left)
		{
			auto* dom = RE::BGSDefaultObjectManager::GetSingleton();
			return dom ? dom->GetObject<RE::BGSEquipSlot>(a_left ? RE::DEFAULT_OBJECT::kLeftHandEquip : RE::DEFAULT_OBJECT::kRightHandEquip) : nullptr;
		}

		// Variants worn in a slot (for "the item there goes to the cursor").
		std::vector<std::string> WornIn(const std::string& a_slot)
		{
			std::vector<std::string> out;
			for (const auto& [k, v] : g_snap.vars) {
				if ((v.wornR > 0 && WornSlot(v, false) == a_slot) || (v.wornL > 0 && WornSlot(v, true) == a_slot)) {
					out.push_back(k);
				}
			}
			return out;
		}

		void ExpectFloat(const std::string& a_key)
		{
			const auto* v = FindVar(a_key);
			g_pendingFloat[a_key] = { v ? v->Units() : 0, Clock::now() + std::chrono::seconds(3) };
		}

		bool Equip(const std::string& a_key, int a_idx, std::string a_slot)
		{
			const auto* v = FindVar(a_key);
			auto*       player = RE::PlayerCharacter::GetSingleton();
			if (!v || !player || v->Free() <= 0) {
				return false;
			}
			const auto& r = v->rule;
			if (Magic::IsBook(v->obj)) {
				// A spell book goes in the Book slot only; the one there comes back to the cursor.
				if (!a_slot.empty() && a_slot != "book") {
					return false;
				}
				for (const auto& [k, w] : g_snap.vars) {
					if (w.wornB > 0) {
						ExpectFloat(k);
					}
				}
				if (a_idx >= 0) {
					g_pack.Renumber(a_key, a_idx, v->Units());
				}
				const auto uid = Magic::BookId(v->AnyList());
				Magic::Command({ "mag", "wear", std::format("{:08X}", v->obj->GetFormID()), std::to_string(uid) });
				Sounds::Item(v->obj, Sounds::Event::kEquip);
				SKSE::log::info("pack: wear the book {} ({})", v->name, a_key);
				return true;
			}
			if (r.slot.empty() || r.slot == "use" || r.slot == "belt") {
				return false;  // "belt": spell scrolls are read from the belt only
			}
			if (a_slot.empty()) {
				a_slot = r.slot;
			}
			// One-handed weapons may go in either hand; everything else only where it belongs.
			const bool oneHander = v->obj->GetFormType() == RE::FormType::Weapon && !r.twoHanded;
			if (a_slot != r.slot && !(oneHander && a_slot == "off") && !(r.slot == "other")) {
				return false;
			}
			// What sits there now comes back to the cursor.
			for (const auto& k : WornIn(a_slot)) {
				ExpectFloat(k);
			}
			if (r.twoHanded) {
				for (const auto& k : WornIn("off")) {
					ExpectFloat(k);
				}
			}
			const bool left = a_slot == "off" && oneHander;
			const int  count = r.slot == "ammo" ? v->Free() : 1;
			auto*      xl = v->AnyList();
			if (a_idx >= 0) {
				g_pack.Renumber(a_key, a_idx, v->Units());
			}
			RE::ActorEquipManager::GetSingleton()->EquipObject(player, v->obj, xl, count,
				v->obj->GetFormType() == RE::FormType::Weapon ? HandSlot(left) : nullptr, true, false, !Sounds::MuteVanillaEquip());
			Sounds::Item(v->obj, Sounds::Event::kEquip);
			SKSE::log::info("pack: equip {} ({}) to {}", v->name, a_key, a_slot);
			return true;
		}

		bool Unequip(const std::string& a_slot, const std::string& a_key, bool a_left)
		{
			const auto* v = FindVar(a_key);
			auto*       player = RE::PlayerCharacter::GetSingleton();
			if (!v || !player) {
				return false;
			}
			if (a_slot == "book") {
				if (v->wornB <= 0) {
					return false;
				}
				ExpectFloat(a_key);
				Magic::Command({ "mag", "unwear" });
				Sounds::Item(v->obj, Sounds::Event::kUnequip);
				return true;
			}
			const int n = a_left ? v->wornL : v->wornR;
			if (n <= 0) {
				return false;
			}
			ExpectFloat(a_key);
			RE::ActorEquipManager::GetSingleton()->UnequipObject(player, v->obj, a_left ? v->wornListL : v->wornListR, n,
				v->obj->GetFormType() == RE::FormType::Weapon ? HandSlot(a_left) : nullptr, true, false, !Sounds::MuteVanillaEquip());
			Sounds::Item(v->obj, Sounds::Event::kUnequip);
			SKSE::log::info("pack: unequip {} from {}", v->name, a_slot);
			return true;
		}

		// Drop `a_n` of a variant on the ground. Never touches worn items (I2).
		// Through RemoveItem(kDropping) - what the game's own DropObject does inside. Not CommonLib's
		// Actor::DropObject: on 1.7 its wrapper passes the arguments shifted (0.3.2 crashed there, 'this' read as junk).
		void Drop(const Variant& a_v, int a_n)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			int   left = a_n;
			if (const int k = (std::min)(left, a_v.plain); k > 0) {
				player->RemoveItem(a_v.obj, k, RE::ITEM_REMOVE_REASON::kDropping, nullptr, nullptr);
				left -= k;
			}
			for (const auto& [x, c] : a_v.lists) {
				if (left <= 0) {
					break;
				}
				const int k = (std::min)(left, c);
				player->RemoveItem(a_v.obj, k, RE::ITEM_REMOVE_REASON::kDropping, x, nullptr);
				left -= k;
			}
		}

		bool Use(const std::string& a_key, int a_idx)
		{
			const auto* v = FindVar(a_key);
			auto*       player = RE::PlayerCharacter::GetSingleton();
			if (!v || !player || v->Free() <= 0) {
				return false;
			}
			if (v->rule.slot == "belt") {
				Notify("Put the scroll on your belt to read it, or bind it into your book.");
				return false;
			}
			if (v->rule.slot != "use") {
				// Weapons and armour: "use" = equip (or take off if already worn and nothing free).
				return Equip(a_key, -1, "");
			}
			if (auto* book = v->obj->As<RE::TESObjectBOOK>()) {
				if (book->TeachesSpell()) {
					// TESObjectBOOK::Read teaches the spell (and says so); the inventory then takes the tome, as vanilla does.
					if (book->Read(player)) {
						player->RemoveItem(book, 1, RE::ITEM_REMOVE_REASON::kRemove, v->AnyList(), nullptr);
					}
				} else {
					RE::BookMenu::OpenMenuFromBaseForm(book);
					book->Read(player);
				}
				return true;
			}
			const int units = v->Units();
			// Potions, food, ingredients, poisons, scrolls: the game's own equip does it (drink, eat, apply, ready).
			RE::ActorEquipManager::GetSingleton()->EquipObject(player, v->obj, v->AnyList(), 1);
			(void)units;
			(void)a_idx;
			SKSE::log::info("pack: use {}", v->name);
			return true;
		}

		// ---- hooks ---------------------------------------------------------------------------------------------------
		// I3: the game's over-encumbered test (every caller - movement, fast travel, the HUD message - asks this).
		bool IsOverEncumberedHook(const RE::Actor* a_actor)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_actor || a_actor != player) {
				return false;  // the original only ever answers for the player too
			}
			if (!Overlay::Ready()) {
				// No UI (missing files): the player can't see the pack, so the vanilla weight rule applies.
				auto* av = player->AsActorValueOwner();
				return av && av->GetActorValue(RE::ActorValue::kInventoryWeight) > av->GetActorValue(RE::ActorValue::kCarryWeight);
			}
			return Overfull();
		}

		bool AllowPickupBase(RE::TESBoundObject* base, int count, const RE::ExtraDataList* a_extra)
		{
			if (!base || !Settings::GetUI().gridCarryRule || !Settings::GetUI().enable || !Overlay::Ready()) {
				return true;
			}
			const auto rule = ItemRules::Get(base);
			if (rule.noSpace || (a_extra && a_extra->HasType(RE::ExtraDataType::kAliasInstanceArray))) {
				return true;  // gold, keys, quest items (I4)
			}
			std::scoped_lock l(g_lock);
			RefreshIfDirty();
			// Fills the partial stack of the same variant first.
			const auto* v = FindVar(KeyOf(base->GetFormID(), HashList(a_extra)));
			const int   freeBefore = v ? v->Free() : 0;
			const int   before = (freeBefore + rule.stack - 1) / rule.stack;
			const int   after = (freeBefore + count + rule.stack - 1) / rule.stack;
			if (g_pack.CanFit(rule.w, rule.h, after - before)) {
				return true;
			}
			SKSE::log::info("pack: refused to pick up {} x{} - no {}x{} spot (I4)", base->GetName(), count, rule.w, rule.h);
			return false;
		}

		bool AllowPickup(RE::TESObjectREFR* a_ref, std::int32_t a_count)
		{
			auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			if (!base) {
				return true;
			}
			const int count = a_count > 0 ? a_count : (std::max)(1, a_ref->extraList.GetCount());
			return AllowPickupBase(base, count, &a_ref->extraList);
		}

		struct PickUpHook
		{
			static void thunk(RE::PlayerCharacter* a_this, RE::TESObjectREFR* a_obj, std::int32_t a_count, bool a_arg3, bool a_playSound)
			{
				if (!AllowPickup(a_obj, a_count)) {
					Notify("Not enough room in your pack.");
					return;
				}
				func(a_this, a_obj, a_count, a_arg3, a_playSound);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		class Sinks :
			public RE::BSTEventSink<RE::TESContainerChangedEvent>,
			public RE::BSTEventSink<RE::TESEquipEvent>
		{
		public:
			static Sinks* Get()
			{
				static Sinks s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				if (a_e && (a_e->newContainer == 0x14 || a_e->oldContainer == 0x14)) {
					std::scoped_lock l(g_lock);
					g_dirty = true;
					if (a_e->newContainer == 0x14 && a_e->oldContainer != 0 && a_e->itemCount > 0) {
						g_arrivals.push_back({ a_e->baseObj, a_e->oldContainer, a_e->itemCount });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_e, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				if (a_e && a_e->actor && a_e->actor.get() == RE::PlayerCharacter::GetSingleton()) {
					std::scoped_lock l(g_lock);
					g_dirty = true;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// ---- co-save ---------------------------------------------------------------------------------------------------
		constexpr std::uint32_t kGrid = 'GRID';
		constexpr std::uint32_t kBelt = 'BELT';
		constexpr std::uint32_t kBeltMore = 'BLT2';  // the extra scrolls of each belt slot (0.6.0)
		constexpr std::uint32_t kVersion = 1;

		bool SplitKey(const std::string& a_key, RE::FormID& a_id, std::uint64_t& a_hash)
		{
			const auto c = a_key.find(':');
			if (c == std::string::npos) {
				return false;
			}
			try {
				a_id = static_cast<RE::FormID>(std::stoul(a_key.substr(0, c), nullptr, 16));
				a_hash = std::stoull(a_key.substr(c + 1), nullptr, 16);
			} catch (...) {
				return false;
			}
			return true;
		}

		void SaveImpl(SKSE::SerializationInterface* a_s)
		{
			std::scoped_lock l(g_lock);
			const auto&      rem = g_pack.Remembered();
			if (a_s->OpenRecord(kGrid, kVersion)) {
				const std::uint32_t n = static_cast<std::uint32_t>(rem.size());
				a_s->WriteRecordData(n);
				for (const auto& [id, spot] : rem) {
					RE::FormID    fid = 0;
					std::uint64_t h = 0;
					SplitKey(id.key, fid, h);
					const std::int32_t vals[3] = { id.idx, spot.x, spot.y };
					a_s->WriteRecordData(fid);
					a_s->WriteRecordData(h);
					a_s->WriteRecordData(vals);
				}
			}
			if (a_s->OpenRecord(kBelt, kVersion)) {
				for (const auto& k : g_belt) {
					RE::FormID    fid = 0;
					std::uint64_t h = 0;
					if (!SplitKey(k, fid, h)) {
						fid = 0;
						h = 0;
					}
					a_s->WriteRecordData(fid);
					a_s->WriteRecordData(h);
				}
			}
			if (a_s->OpenRecord(kBeltMore, kVersion)) {
				for (const auto& more : g_beltMore) {
					a_s->WriteRecordData(static_cast<std::uint32_t>(more.size()));
					for (const auto& k : more) {
						RE::FormID    fid = 0;
						std::uint64_t h = 0;
						SplitKey(k, fid, h);
						a_s->WriteRecordData(fid);
						a_s->WriteRecordData(h);
					}
				}
			}
		}

		// Loading is split so one co-save hub (CoSave.cpp) can hand each record to its owner.
		std::map<Grid::UnitId, Grid::Spot> g_loadRem;
		void LoadRecordImpl(SKSE::SerializationInterface* a_s, std::uint32_t type, std::uint32_t version)
		{
			if (version != kVersion) {
				return;
			}
			if (type == kGrid) {
				std::uint32_t n = 0;
				a_s->ReadRecordData(n);
				for (std::uint32_t i = 0; i < n && i < 100000; ++i) {
					RE::FormID    fid = 0, nid = 0;
					std::uint64_t h = 0;
					std::int32_t  vals[3]{};
					a_s->ReadRecordData(fid);
					a_s->ReadRecordData(h);
					a_s->ReadRecordData(vals);
					if (a_s->ResolveFormID(fid, nid)) {
						g_loadRem[{ KeyOf(nid, h), vals[0] }] = { vals[1], vals[2] };
					}
				}
			} else if (type == kBelt) {
				for (auto& k : g_belt) {
					RE::FormID    fid = 0, nid = 0;
					std::uint64_t h = 0;
					a_s->ReadRecordData(fid);
					a_s->ReadRecordData(h);
					k = (fid && a_s->ResolveFormID(fid, nid)) ? KeyOf(nid, h) : "";
				}
			} else if (type == kBeltMore) {
				for (auto& more : g_beltMore) {
					more.clear();
					std::uint32_t n = 0;
					a_s->ReadRecordData(n);
					for (std::uint32_t i = 0; i < n && i < 64; ++i) {
						RE::FormID    fid = 0, nid = 0;
						std::uint64_t h = 0;
						a_s->ReadRecordData(fid);
						a_s->ReadRecordData(h);
						if (fid && a_s->ResolveFormID(fid, nid)) {
							more.push_back(KeyOf(nid, h));
						}
					}
				}
			}
		}

		void RevertImpl()
		{
			std::scoped_lock l(g_lock);
			g_pack.SetRemembered({});
			g_needs.clear();
			g_belt = {};
			for (auto& m : g_beltMore) m.clear();
			g_pendingFloat.clear();
			g_arrivals.clear();
			g_dirty = true;
		}
	}

	// ---- co-save, called by the hub (CoSave.cpp) ----
	bool OwnsRecord(std::uint32_t a_type) { return a_type == kGrid || a_type == kBelt || a_type == kBeltMore; }
	void Save(SKSE::SerializationInterface* a_s) { SaveImpl(a_s); }
	void BeginLoad()
	{
		std::scoped_lock l(g_lock);
		g_loadRem.clear();
	}
	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t a_type, std::uint32_t a_version)
	{
		std::scoped_lock l(g_lock);
		LoadRecordImpl(a_s, a_type, a_version);
	}
	void EndLoad()
	{
		std::scoped_lock l(g_lock);
		g_pack.SetRemembered(std::move(g_loadRem));
		g_loadRem.clear();
		g_needs.clear();
		g_dirty = true;
		SKSE::log::info("pack: co-save loaded ({} remembered spots)", g_pack.Remembered().size());
	}
	void Revert() { RevertImpl(); }

	void Install()
	{
		const auto& ui = Settings::GetUI();
		if (!ui.enable) {
			return;
		}
		REL::Relocation<std::uintptr_t> pcVtbl{ RE::VTABLE_PlayerCharacter[0] };
		PickUpHook::func = pcVtbl.write_vfunc(0xCC, PickUpHook::thunk);
		if (ui.gridCarryRule) {
			// Actor::IsOverEncumbered (37453): its first 5 bytes are "push rbx; sub rsp,30h" - a whole-instruction
			// branch site. The function only ever answers for the player, so ours replaces it outright.
			const REL::Relocation<std::uintptr_t> overEnc{ REL::ID(37453) };
			SKSE::GetTrampoline().write_branch<5>(overEnc.address(), IsOverEncumberedHook);
			SKSE::log::info("pack: grid carry rule on - weight no longer encumbers; a full pack does (I3)");
		}
	}

	void OnDataLoaded()
	{
		if (!Settings::GetUI().enable) {
			return;
		}
		ItemRules::Load();
		if (auto* h = RE::ScriptEventSourceHolder::GetSingleton()) {
			h->AddEventSink<RE::TESContainerChangedEvent>(Sinks::Get());
			h->AddEventSink<RE::TESEquipEvent>(Sinks::Get());
		}
	}

	void Tick()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return;  // loading: the inventory is read once the player is in the world
		}
		std::scoped_lock l(g_lock);
		const auto       now = Clock::now();
		const bool       open = UI::InventoryOpen();
		// While open, a slow safety refresh catches changes no event reported (scripts editing extra data).
		if (g_dirty || (open && now - g_lastRefresh > std::chrono::seconds(1))) {
			Refresh();
		}
		if (g_pushWanted && open) {
			Push();
		}
	}

	void Command(const std::vector<std::string>& a_p)
	{
		std::scoped_lock l(g_lock);
		if (a_p.empty()) {
			return;
		}
		RefreshIfDirty();
		const auto& verb = a_p[0];
		auto        uid = a_p.size() > 1 ? Grid::UnitId::Parse(a_p[1]) : std::nullopt;
		auto        num = [&](size_t i) {
            try {
                return a_p.size() > i ? std::stoi(a_p[i]) : 0;
            } catch (...) {
                return 0;
            }
		};
		bool changed = true;
		// Item sounds (Sounds.h): every way an item is handled plays its one sound, a drop its whoosh then the landing.
		auto sound = [&](const std::string& a_key, Sounds::Event a_e) {
			if (const auto* sv = FindVar(a_key)) {
				Sounds::Item(sv->obj, a_e);
			}
		};
		if (verb == "lift" && uid) {
			changed = g_pack.Lift(*uid);
			if (changed) {
				sound(uid->key, Sounds::Event::kLift);
			}
		} else if (verb == "place" && uid) {
			Grid::UnitId out;
			const auto   r = g_pack.Place(*uid, num(2), num(3), &out);
			changed = r == Grid::PlaceResult::kPlaced || r == Grid::PlaceResult::kSwapped;
			if (changed) {
				sound(uid->key, Sounds::Event::kPlace);
			}
		} else if (verb == "settle" && uid) {
			g_pack.Settle(*uid);
		} else if (verb == "settleall") {
			g_pack.SettleAll();
		} else if (verb == "drop" && uid) {
			if (const auto* v = FindVar(uid->key)) {
				if (v->quest) {
					Notify("You cannot drop quest items.");
					g_pack.Settle(*uid);
				} else if (Magic::IsBook(v->obj) && Magic::BookId(v->AnyList()) != 0) {
					// The game may not keep a book's own id on the ground: its pages would be lost (M1).
					Notify("Take the pages out of a written book before you drop it.");
					g_pack.Settle(*uid);
				} else {
					const int n = v->UnitCount(uid->idx);
					g_pack.Renumber(uid->key, uid->idx, v->Units());
					SKSE::log::info("pack: drop {} x{}", v->name, n);
					Sounds::Item(v->obj, Sounds::Event::kDrop);
					Drop(*v, n);
				}
			}
			g_dirty = true;
		} else if (verb == "equip" && uid) {
			// equip|uid[|slot]: from the pack or the cursor into a slot.
			if (!Equip(uid->key, uid->idx, a_p.size() > 2 ? a_p[2] : "")) {
				Notify("That does not go there.");
				g_pack.Settle(*uid);
			}
			g_dirty = true;
		} else if (verb == "unequip" && a_p.size() > 1) {
			// unequip|eq:slot:key:R
			const auto& s = a_p[1];
			const auto  p1 = s.find(':'), p2 = s.find(':', p1 + 1), p3 = s.rfind(':');
			if (p1 != std::string::npos && p2 != std::string::npos && p3 > p2) {
				Unequip(s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1, p3 - p2 - 1), s.substr(p3 + 1) == "L");
			}
			g_dirty = true;
		} else if (verb == "use" && uid) {
			Use(uid->key, uid->idx);
			g_pack.Settle(*uid);
			g_dirty = true;
		} else if (verb == "belt" && a_p.size() > 2) {
			// belt|slot|uid-or-key
			const int s = num(1);
			if (s >= 0 && s < 9) {
				const auto u = Grid::UnitId::Parse(a_p[2]);
				const auto key = u ? u->key : a_p[2];
				auto&      slot = g_belt[static_cast<size_t>(s)];
				auto&      more = g_beltMore[static_cast<size_t>(s)];
				if (IsScrollKey(key) && IsScrollKey(slot) && slot != key) {
					// a scroll onto a slot of scrolls joins its group (or leaves it, when already there)
					const auto it = std::find(more.begin(), more.end(), key);
					if (it == more.end()) {
						more.push_back(key);
					} else {
						more.erase(it);
					}
				} else {
					slot = key;
					more.clear();
				}
				sound(u ? u->key : a_p[2], Sounds::Event::kBelt);
				if (u) {
					g_pack.Settle(*u);
				}
			}
		} else if (verb == "beltclear" && a_p.size() > 1) {
			const int s = num(1);
			if (s >= 0 && s < 9) {
				g_belt[static_cast<size_t>(s)].clear();
				g_beltMore[static_cast<size_t>(s)].clear();
			}
		} else if (verb == "beltuse" && a_p.size() > 1) {
			UseBelt(num(1));
		} else {
			changed = false;
		}
		if (changed) {
			g_pushWanted = true;
		}
		// Grid-only moves are checked at once. Verbs that change the game's inventory (equip, unequip, drop,
		// use, beltuse) are checked by the Refresh watchdog instead, against a fresh snapshot: g_needs here
		// is still the list from before the command, so checking now reports units the game already moved
		// (uitest run 1: false "G1 missing" after equip and after drop).
		const bool gridOnly = verb == "lift" || verb == "place" || verb == "settle" || verb == "settleall" ||
		                      verb == "belt" || verb == "beltclear";
		if (gridOnly) {
			const auto v = g_pack.Validate(g_needs);
			if (!v.empty() && g_watchdogSeen.insert(v).second) {
				SKSE::log::info("INVARIANT after '{}': {}", verb, v);
			}
		}
	}

	void OnMenuOpened()
	{
		std::scoped_lock l(g_lock);
		Refresh();
		Push();
	}

	void OnMenuClosed()
	{
		std::scoped_lock l(g_lock);
		// Nothing stays on the cursor: back to its last spot, first fit, or overflow (never lost - I2).
		g_pack.SettleAll();
		g_pushWanted = true;
		g_dirty = true;
	}

	void UseBelt(int a_slot)
	{
		std::scoped_lock l(g_lock);
		if (a_slot < 0 || a_slot >= 9) {
			return;
		}
		RefreshIfDirty();
		const auto& key = g_belt[static_cast<size_t>(a_slot)];
		if (IsScrollKey(key)) {
			// Scrolls: open the group (or step it); the attack button reads the lit one.
			std::vector<std::string> ids;
			auto add = [&](const std::string& k) {
				if (const auto* sv = FindVar(k); sv && sv->Free() > 0) {
					ids.push_back(Magic::ScrollIdOf(sv->obj));
				}
			};
			add(key);
			for (const auto& k : g_beltMore[static_cast<size_t>(a_slot)]) add(k);
			Magic::SetGroup(a_slot, ids);
			return;
		}
		const auto* v = key.empty() ? nullptr : FindVar(key);
		if (!v) {
			return;
		}
		if (v->Free() <= 0) {
			// Already worn: belt weapons switch, so a worn one stays (nothing to do).
			return;
		}
		if (v->rule.slot == "use") {
			Use(key, -1);
		} else {
			Equip(key, -1, "");
		}
		g_dirty = true;
	}

	void AssignBelt(int a_slot, const std::string& a_uid)
	{
		Command({ "belt", std::to_string(a_slot), a_uid });
	}

	bool Overfull() { return g_overfull; }
	uint32_t PushSeq() { return g_pushSeq.load(); }

	void RequestPush()
	{
		std::scoped_lock l(g_lock);
		g_pushWanted = true;
	}

	std::string BeltJson()
	{
		std::scoped_lock l(g_lock);
		Json::Arr        a;
		for (size_t i = 0; i < g_belt.size(); ++i) {
			const auto& k = g_belt[i];
			const auto* v = k.empty() ? nullptr : FindVar(k);
			if (k.empty()) {
				a.raw("null");
				continue;
			}
			if (!v) {
				// Bound but none carried: keep the binding, show it empty (a new potion of the same kind refills it).
				a.raw(Json::Obj().s("k", k).n("c", 0).str());
				continue;
			}
			Json::Obj o;
			o.s("k", k).s("n", v->name).s("ic", v->rule.icon).n("c", v->count).b("worn", v->wornL + v->wornR > 0);
			if (const int sch = Magic::SchoolOf(v->obj); sch >= 0) {
				o.s("sch", Magic::SchoolName(sch)).s("spell", Magic::ScrollIdOf(v->obj));
				Json::Arr more;
				for (const auto& mk : g_beltMore[i]) {
					const auto* mv = FindVar(mk);
					const auto* mo = mv ? mv->obj : ObjOfKey(mk);
					Json::Obj   m;
					m.s("k", mk).s("n", mv ? mv->name : (mo && mo->GetName() ? mo->GetName() : "")).n("c", mv ? mv->count : 0);
					if (const int ms = Magic::SchoolOf(mo); ms >= 0) {
						m.s("sch", Magic::SchoolName(ms)).s("spell", Magic::ScrollIdOf(mo));
					}
					more.raw(m.str());
				}
				o.raw("more", more.str());
			}
			a.raw(o.str());
		}
		return a.str();
	}

	std::string EquippedIconsJson()
	{
		std::scoped_lock l(g_lock);
		Json::Obj        o;
		for (const auto& [k, v] : g_snap.vars) {
			if (v.wornR > 0 && v.obj->GetFormType() == RE::FormType::Weapon) {
				o.s("weapon", v.rule.icon).s("weaponName", v.name);
				break;
			}
		}
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			for (const bool left : { false, true }) {
				if (auto* f = player->GetEquippedObject(left); f && f->GetFormType() == RE::FormType::Spell) {
					o.s("spell", "../art/items/spell_fire.png").s("spellName", f->GetName() ? f->GetName() : "");
					break;
				}
			}
		}
		return o.str();
	}

	std::string Validate()
	{
		std::scoped_lock l(g_lock);
		return g_pack.Validate(g_needs);
	}

	void RefreshNow()
	{
		std::scoped_lock l(g_lock);
		Refresh();
	}

	Stats GetStats()
	{
		std::scoped_lock l(g_lock);
		Stats            s;
		for (const auto& n : g_needs) {
			s.units += n.units;
		}
		s.placed = static_cast<int>(g_pack.PlacedUnits().size());
		s.floating = static_cast<int>(g_pack.Floating().size());
		s.overflow = static_cast<int>(g_pack.Overflow().size());
		return s;
	}

	std::string FirstUnitOf(RE::FormID a_base)
	{
		std::scoped_lock l(g_lock);
		for (const auto& p : g_pack.PlacedUnits()) {
			if (const auto* v = FindVar(p.id.key); v && v->obj && v->obj->GetFormID() == a_base) {
				return p.id.Str();
			}
		}
		return {};
	}

	std::optional<std::pair<int, int>> SpotOf(const std::string& a_uid)
	{
		std::scoped_lock l(g_lock);
		for (const auto& p : g_pack.PlacedUnits()) {
			if (p.id.Str() == a_uid) {
				return std::pair{ p.x, p.y };
			}
		}
		return std::nullopt;
	}

	bool PlaceFromEnd(const std::string& a_uid)
	{
		std::scoped_lock l(g_lock);
		const auto       id = Grid::UnitId::Parse(a_uid);
		if (!id) {
			return false;
		}
		for (int y = g_pack.H() - 1; y >= 0; --y) {
			for (int x = g_pack.W() - 1; x >= 0; --x) {
				// Only a free spot counts here (a swap would lift something else).
				Grid::Pack                probe = g_pack;
				Grid::UnitId              out;
				if (probe.Place(*id, x, y, &out) == Grid::PlaceResult::kPlaced) {
					g_pack.Place(*id, x, y);
					g_pushWanted = true;
					return true;
				}
			}
		}
		return false;
	}

	bool WouldAcceptPickup(RE::TESBoundObject* a_base, int a_count) { return AllowPickupBase(a_base, a_count, nullptr); }

	int WornOf(RE::FormID a_base)
	{
		std::scoped_lock l(g_lock);
		int              n = 0;
		for (const auto& [k, v] : g_snap.vars) {
			if (v.obj && v.obj->GetFormID() == a_base) {
				n += v.wornR + v.wornL;
			}
		}
		return n;
	}

	int PlacedOf(RE::FormID a_base)
	{
		std::scoped_lock l(g_lock);
		int              n = 0;
		for (const auto& p : g_pack.PlacedUnits()) {
			if (const auto* v = FindVar(p.id.key); v && v->obj && v->obj->GetFormID() == a_base) {
				++n;
			}
		}
		return n;
	}

	int FloatingOf(RE::FormID a_base)
	{
		std::scoped_lock l(g_lock);
		int              n = 0;
		for (const auto& id : g_pack.Floating()) {
			if (const auto* v = FindVar(id.key); v && v->obj && v->obj->GetFormID() == a_base) {
				++n;
			}
		}
		return n;
	}

	std::string PlainKey(RE::FormID a_base) { return KeyOf(a_base, 0); }
}
