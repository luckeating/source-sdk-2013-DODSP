#include "Magic.h"

#include "Character.h"
#include "Game.h"
#include "Overlay.h"
#include "Settings.h"

// Windows.h (pulled in by the SKSE headers) maps these to their A versions.
#undef GetObject
#undef PlaySound

#include <chrono>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <sstream>

// See Magic.h for the rules and the invariants. One owner per fact:
//   spell numbers and texts  -> AshanCore_Spells.ini (g_defs)
//   which pages a book holds -> g_books (co-save MAG1); a book's identity is a number we keep in its ExtraHealth
//   (not ExtraUniqueID: the game renumbers those itself - build 68 stamped 16385 and the pack read back 1)
//   which book is worn       -> g_worn (co-save)
//   which page is active     -> g_books[worn].active + g_slot (co-save)
//   what the left hand holds -> Equip(), and only Equip()
namespace Ashan::Magic
{
	namespace
	{
		constexpr std::uint32_t kRecord = 'MAG1';
		constexpr std::uint32_t kVersion = 1;
		constexpr float         kUnits = 69.99124f;  // game units per havok unit
		constexpr float         kIdBase = 2.0f;      // a book's number is stored as health 2 + number (B1)
		const char*             kSchools[7] = { "Fire", "Water", "Earth", "Air", "Prime", "Light", "Dark" };
		const char*             kSkillIds[7] = { "fire", "water", "earth", "air", "prime", "light", "dark" };
		const char*             kRankNames[4] = { "Novice", "Expert", "Master", "Grandmaster" };

		// ---------------------------------------------------------------------------------------------------------
		// spell definitions
		struct Def
		{
			std::string                         id, name, desc;
			int                                 school{ 0 }, rank{ 0 };
			float                               cost{ 1 };
			std::array<std::string, 4>          rankText;
			std::map<std::string, std::vector<float>> num;  // lower-case key -> values
			RE::SpellItem*                      spell{ nullptr };
			RE::TESBoundObject*                 scroll{ nullptr };

			float N(const std::string& a_k, int a_i = 0, float a_def = 0.0f) const
			{
				auto it = num.find(a_k);
				if (it == num.end() || it->second.empty()) {
					return a_def;
				}
				return it->second[(std::min)(static_cast<size_t>((std::max)(0, a_i)), it->second.size() - 1)];
			}
			bool Has(const std::string& a_k) const { return num.contains(a_k); }
		};
		std::vector<Def>                              g_defs;
		std::map<RE::FormID, int>                     g_bySpell, g_byScroll;
		std::map<RE::FormID, int>                     g_bookCap;   // book base form -> pages
		RE::BGSKeyword*                               g_wellKw{ nullptr };
		RE::TESFaction*                               g_thrall{ nullptr };
		RE::SpellItem*                                g_shard{ nullptr };
		int  g_activeBase = 2, g_activeMaster = 3, g_extraExpert = 2, g_scrollSkill = 5;
		float g_restFull = 8.0f, g_groupSecs = 2.5f;
		bool g_ready = false;
		bool g_pluginLoaded = false;  // Ashan_Magic.esp is in the load order
		int  g_skipped = 0;           // spells the file names that the plugin does not have (M0)

		std::string Trim(std::string s)
		{
			const auto a = s.find_first_not_of(" \t\r\n");
			if (a == std::string::npos) {
				return {};
			}
			return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
		}
		std::string Lower(std::string s)
		{
			for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return s;
		}
		std::vector<float> Floats(const std::string& a_v)
		{
			std::vector<float> out;
			std::stringstream  ss(a_v);
			std::string        t;
			while (std::getline(ss, t, ',')) {
				try {
					out.push_back(std::stof(Trim(t)));
				} catch (...) {
				}
			}
			return out;
		}
		std::uint32_t Hex(const std::string& a_v)
		{
			try {
				return static_cast<std::uint32_t>(std::stoul(Trim(a_v), nullptr, 0));
			} catch (...) {
				return 0;
			}
		}
		int RankOf(const std::string& a_v)
		{
			const auto v = Lower(a_v);
			for (int i = 0; i < 4; ++i) {
				if (v == Lower(kRankNames[i])) return i;
			}
			return 0;
		}

		// A form of our plugin by its own id. Not TESDataHandler::LookupForm<T>: that one tests T::FORMTYPE, and an
		// abstract type (TESBoundObject) has none, so every scroll came back null (build 67: "0 spells").
		template <class T>
		T* Find(RE::TESDataHandler* a_dh, std::uint32_t a_id, const std::string& a_plugin)
		{
			auto* f = a_dh ? a_dh->LookupForm(a_id, a_plugin) : nullptr;
			return f ? f->As<T>() : nullptr;
		}

		void ReadDefs()
		{
			g_defs.clear();
			g_bySpell.clear();
			g_byScroll.clear();
			g_bookCap.clear();
			std::ifstream f("Data/SKSE/Plugins/AshanCore_Spells.ini");
			if (!f) {
				SKSE::log::warn("magic: AshanCore_Spells.ini not found - magic off");
				return;
			}
			std::string plugin = "Ashan_Magic.esp", sec, line;
			std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> secs;
			while (std::getline(f, line)) {
				line = Trim(line);
				if (line.empty() || line[0] == ';' || line[0] == '#') continue;  // whole-line comments only: texts may hold ';'
				if (line.front() == '[' && line.back() == ']') {
					secs.push_back({ line.substr(1, line.size() - 2), {} });
					continue;
				}
				const auto eq = line.find('=');
				if (eq != std::string::npos && !secs.empty()) secs.back().second.push_back({ Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)) });
			}
			auto* dh = RE::TESDataHandler::GetSingleton();
			for (auto& [name, kv] : secs) {
				if (Lower(name) != "general") continue;
				for (auto& [k, v] : kv) {
					const auto key = Lower(k);
					if (key == "plugin") plugin = v;
				}
			}
			if (!dh || !dh->LookupModByName(plugin)) {
				SKSE::log::warn("magic: {} is not loaded - magic off", plugin);
				return;
			}
			g_pluginLoaded = true;
			g_skipped = 0;
			for (auto& [name, kv] : secs) {
				if (Lower(name) == "general") {
					for (auto& [k, v] : kv) {
						const auto key = Lower(k);
						if (key == "activepages") g_activeBase = std::atoi(v.c_str());
						else if (key == "activepagesmaster") g_activeMaster = std::atoi(v.c_str());
						else if (key == "extrapagesexpert") g_extraExpert = std::atoi(v.c_str());
						else if (key == "scrollskill") g_scrollSkill = std::atoi(v.c_str());
						else if (key == "resthoursfull") g_restFull = std::stof(v);
						else if (key == "groupopenseconds") g_groupSecs = std::stof(v);
						else if (key == "manawellkeyword") g_wellKw = Find<RE::BGSKeyword>(dh, Hex(v), plugin);
						else if (key == "thrallfaction") g_thrall = Find<RE::TESFaction>(dh, Hex(v), plugin);
						else if (key == "iceshardspell") g_shard = Find<RE::SpellItem>(dh, Hex(v), plugin);
						else if (key == "bookforms") {
							std::stringstream ss(v);
							std::string       t;
							while (std::getline(ss, t, ',')) {
								const auto c = t.find(':');
								if (c == std::string::npos) continue;
								if (auto* b = dh->LookupForm(Hex(t.substr(0, c)), plugin)) g_bookCap[b->GetFormID()] = std::atoi(t.substr(c + 1).c_str());
							}
						}
					}
					continue;
				}
				Def d;
				d.id = name;
				d.name = name;
				for (auto& [k, v] : kv) {
					const auto key = Lower(k);
					if (key == "name") d.name = v;
					else if (key == "desc") d.desc = v;
					else if (key == "school") {
						for (int i = 0; i < 7; ++i) if (Lower(v) == Lower(kSchools[i])) d.school = i;
					} else if (key == "rank") d.rank = RankOf(v);
					else if (key == "cost") d.cost = std::stof(v);
					else if (key == "spell") d.spell = Find<RE::SpellItem>(dh, Hex(v), plugin);
					else if (key == "scroll") d.scroll = Find<RE::TESBoundObject>(dh, Hex(v), plugin);
					else if (key.size() == 5 && key.rfind("rank", 0) == 0 && key[4] >= '0' && key[4] <= '3') d.rankText[key[4] - '0'] = v;
					else d.num[key] = Floats(v);
				}
				if (!d.spell || !d.scroll) {
					SKSE::log::warn("magic: [{}] has no spell or scroll form in {} - skipped", name, plugin);
					++g_skipped;
					continue;
				}
				g_bySpell[d.spell->GetFormID()] = static_cast<int>(g_defs.size());
				g_byScroll[d.scroll->GetFormID()] = static_cast<int>(g_defs.size());
				g_defs.push_back(std::move(d));
			}
			g_ready = !g_defs.empty();
			SKSE::log::info("magic: {} spells, {} books from {}", g_defs.size(), g_bookCap.size(), plugin);
		}

		const Def* DefById(const std::string& a_id)
		{
			for (auto& d : g_defs) if (d.id == a_id) return &d;
			return nullptr;
		}
		int DefIndex(const std::string& a_id)
		{
			for (int i = 0; i < static_cast<int>(g_defs.size()); ++i) if (g_defs[i].id == a_id) return i;
			return -1;
		}

		// ---------------------------------------------------------------------------------------------------------
		// the player's school skills (the character owns them)
		struct School
		{
			int pts{ 0 }, rank{ -1 };
		};
		School SchoolOfPlayer(int a_school)
		{
			const auto s = Char::Snap(kSkillIds[a_school]);
			return { s.value, s.rank };
		}
		bool g_testBypass = false;  // the self-test's mechanics check (a Warrior has no magic)
		int  ScholarshipRank() { return g_testBypass ? 0 : Char::Snap("scholarship").rank; }
		bool CanCast(const Def& a_d) { return g_testBypass || SchoolOfPlayer(a_d.school).rank >= a_d.rank; }

		// ---------------------------------------------------------------------------------------------------------
		// books and pages
		struct Book
		{
			RE::FormID               base{ 0 };
			std::uint16_t            uid{ 0 };
			std::vector<std::string> pages;   // spell id or ""
			std::vector<int>         active;  // page indices
		};
		std::vector<Book>  g_books;
		RE::FormID         g_wornBase = 0;
		std::uint16_t      g_wornUid = 0;
		int                g_slot = 0;          // which active page is in the hand
		bool               g_dirty = true;      // the page needs the book again
		bool               g_equipWanted = true;

		int Capacity(RE::FormID a_base)
		{
			const auto it = g_bookCap.find(a_base);
			int        c = it == g_bookCap.end() ? 0 : it->second;
			if (ScholarshipRank() >= 1) c += g_extraExpert;
			return c;
		}
		int ActiveSlots() { return ScholarshipRank() >= 2 ? g_activeMaster : g_activeBase; }
		Book* FindBook(RE::FormID a_base, std::uint16_t a_uid)
		{
			for (auto& b : g_books) if (b.base == a_base && b.uid == a_uid) return &b;
			return nullptr;
		}
		Book* Worn() { return g_wornBase ? FindBook(g_wornBase, g_wornUid) : nullptr; }
		std::uint16_t NextUid()
		{
			std::uint16_t m = 0x4000;  // well above the low numbers the game hands out itself
			for (auto& b : g_books) m = (std::max)(m, b.uid);
			return static_cast<std::uint16_t>(m + 1);
		}

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		// The ExtraDataList that carries a given book identity in the player's inventory (nullptr = not carried).
		RE::ExtraDataList* ListOf(RE::FormID a_base, std::uint16_t a_uid, RE::TESBoundObject** a_obj = nullptr)
		{
			auto* p = Player();
			if (!p) return nullptr;
			auto inv = p->GetInventory();
			for (auto& [obj, data] : inv) {
				if (!obj || obj->GetFormID() != a_base || !data.second || !data.second->extraLists) continue;
				for (auto* x : *data.second->extraLists) {
					if (x && BookId(x) == a_uid) {
						if (a_obj) *a_obj = obj;
						return x;
					}
				}
			}
			return nullptr;
		}
		int CountOf(RE::TESBoundObject* a_obj)
		{
			auto* p = Player();
			if (!p || !a_obj) return 0;
			auto inv = p->GetInventory();
			const auto it = inv.find(a_obj);
			return it == inv.end() ? 0 : it->second.first;
		}
		// Gives a fresh book (uid 0) an identity: moves one off the stack with an ExtraHealth carrying the number.
		// Health means nothing on a MISC item and the game keeps it as it is (tempered gear keeps it through drops,
		// containers and saves); ExtraUniqueID it renumbers itself.
		std::uint16_t Stamp(RE::TESBoundObject* a_obj)
		{
			auto* p = Player();
			if (!p || !a_obj) return 0;
			// Take an unnumbered copy, never a written one: RemoveItem with no list lets the game pick any copy,
			// and a numbered book taken that way would lose its pages (B1). An unnumbered copy sits either in a list
			// of its own (the game may give it one) or in the plain count.
			RE::ExtraDataList* from = nullptr;
			int                inLists = 0, total = 0;
			{
				auto inv = p->GetInventory();
				if (auto it = inv.find(a_obj); it != inv.end()) {
					total = it->second.first;
					if (it->second.second && it->second.second->extraLists) {
						for (auto* l : *it->second.second->extraLists) {
							if (!l) continue;
							inLists += (std::max)(1, l->GetCount());
							if (!from && BookId(l) == 0 && !l->HasType(RE::ExtraDataType::kWorn) && !l->HasType(RE::ExtraDataType::kWornLeft)) from = l;
						}
					}
				}
			}
			if (!from && total - inLists <= 0) {
				SKSE::log::warn("magic: no unnumbered {:08X} to mark - every copy is a written book", a_obj->GetFormID());
				return 0;
			}
			const auto uid = NextUid();
			p->RemoveItem(a_obj, 1, RE::ITEM_REMOVE_REASON::kRemove, from, nullptr);
			auto* x = new RE::ExtraDataList();
			x->Add(new RE::ExtraHealth(kIdBase + static_cast<float>(uid)));
			p->AddObjectToContainer(a_obj, x, 1, nullptr);
			Book b;
			b.base = a_obj->GetFormID();
			b.uid = uid;
			b.pages.assign(static_cast<size_t>((std::max)(1, Capacity(b.base))), "");
			g_books.push_back(b);
			return uid;
		}

		// A book opened from the pack without wearing it (right-click: "open"). Its pages can be bound and taken
		// out; only the worn book's pages can be active. Viewing nothing = the page shows the worn book.
		RE::FormID    g_viewBase = 0;
		std::uint16_t g_viewUid = 0;
		bool Viewing() { return g_viewBase != 0 && !(g_viewBase == g_wornBase && g_viewUid == g_wornUid); }
		Book* Shown() { return Viewing() ? FindBook(g_viewBase, g_viewUid) : Worn(); }
		// The shown book, made real for a change: a fresh (never written) book gets its number first.
		Book* ShownForWrite()
		{
			if (!Viewing()) return Worn();
			if (auto* b = FindBook(g_viewBase, g_viewUid)) return b;
			if (g_viewUid != 0) {
				Book nb;  // carries a number but no record (its record was pruned while empty)
				nb.base = g_viewBase;
				nb.uid = g_viewUid;
				nb.pages.assign(static_cast<size_t>((std::max)(1, Capacity(nb.base))), "");
				g_books.push_back(nb);
				return &g_books.back();
			}
			auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(g_viewBase);
			if (!obj || CountOf(obj) <= 0) return nullptr;
			const auto uid = Stamp(obj);
			if (uid == 0 || !ListOf(g_viewBase, uid)) return nullptr;  // B1
			g_viewUid = uid;
			return FindBook(g_viewBase, uid);
		}
		// B1: forget empty records of books no longer carried
		void PruneGhosts()
		{
			std::erase_if(g_books, [](const Book& b) {
				return std::all_of(b.pages.begin(), b.pages.end(), [](const std::string& pg) { return pg.empty(); }) && !ListOf(b.base, b.uid);
			});
		}

		// ---------------------------------------------------------------------------------------------------------
		// numbers: game minutes to real seconds, damage dice
		float GameMinutesToSeconds(float a_min)
		{
			auto* cal = RE::Calendar::GetSingleton();
			const float ts = cal && cal->timeScale ? cal->timeScale->value : 20.0f;
			return a_min * 60.0f / (std::max)(1.0f, ts);
		}
		float HealthScale() { return Settings::GetCharacter().healthScale; }
		float Roll(const Def& a_d, const std::string& a_key, int a_pts)
		{
			// base + (count d sides) per point, rolled: MM7's "1-3 per point" is an average of 2 a point.
			const float base = a_d.N(a_key, 0), cnt = a_d.N(a_key, 1), sides = a_d.N(a_key, 2);
			static std::mt19937 rng{ std::random_device{}() };
			float total = base;
			for (int i = 0; i < a_pts; ++i) {
				for (int k = 0; k < static_cast<int>(cnt); ++k) {
					total += static_cast<float>(std::uniform_int_distribution<int>(1, (std::max)(1, static_cast<int>(sides)))(rng));
				}
			}
			return total * HealthScale();
		}

		// Sets a spell's cost and its effects' magnitude/duration for the player's skill now (the plugin's numbers are
		// placeholders; the INI is the one owner of every number).
		void Tune(const Def& a_d, int a_ptsOverride = -1, int a_rankOverride = -1)
		{
			if (!a_d.spell) return;
			const auto sk = SchoolOfPlayer(a_d.school);
			const int  pts = a_ptsOverride >= 0 ? a_ptsOverride : (std::max)(1, sk.pts);
			const int  r = a_rankOverride >= 0 ? a_rankOverride : (std::max)(0, sk.rank);
			auto&      data = a_d.spell->data;
			data.costOverride = static_cast<std::int32_t>(std::lround(a_d.cost * Settings::GetCharacter().magickaScale));
			data.flags.set(RE::SpellItem::SpellFlag::kCostOverride);
			auto  set = [&](int i, float mag, std::uint32_t dur, std::uint32_t area = 0) {
                if (i < static_cast<int>(a_d.spell->effects.size()) && a_d.spell->effects[i]) {
                    auto& e = a_d.spell->effects[i]->effectItem;
                    e.magnitude = mag;
                    e.duration = dur;
                    if (area) e.area = area;
                }
			};
			const auto& id = a_d.id;
			auto        avg = [&](const std::string& k) {  // the expected damage (the cast itself rolls)
                return (a_d.N(k, 0) + pts * a_d.N(k, 1) * (a_d.N(k, 2) + 1.0f) / 2.0f) * HealthScale();
			};
			if (id == "FireBolt" || id == "Fireball" || id == "LightningBolt" || id == "RockBlast") {
				set(0, avg("damage"), 0, id == "Fireball" ? static_cast<std::uint32_t>(a_d.N("radius", r, 15)) : 0);
			} else if (id == "FireTrap") {
				set(0, avg(r >= 3 ? "damagegrand" : r == 2 ? "damagemaster" : "damage"), 0);
			} else if (id == "StoneSkin") {
				const float mins = a_d.N("minutes") + pts * a_d.N("minutesperpoint", r);
				set(0, a_d.N("armor", 0) + pts * a_d.N("armor", 1), static_cast<std::uint32_t>(GameMinutesToSeconds(mins)));
			} else if (id == "WaterWalk") {
				set(0, 1.0f, static_cast<std::uint32_t>(GameMinutesToSeconds(pts * a_d.N("minutes", r))));
			} else if (id == "Heal") {
				set(0, (a_d.N("heal") + pts * a_d.N("perpoint", r)) * HealthScale(), 0);
			} else if (id == "TurnUndead") {
				set(0, 100.0f, static_cast<std::uint32_t>(GameMinutesToSeconds(a_d.N("minutes") + pts * a_d.N("minutesperpoint", r))),
					static_cast<std::uint32_t>(a_d.N("radius", 0, 60)));
			} else if (id == "Reanimate") {
				set(0, 100.0f, 3600 * 24);
				set(1, 0.0f, 3600 * 24);
			}
		}

		// ---------------------------------------------------------------------------------------------------------
		// the left hand (M3: one owner)
		const RE::BGSEquipSlot* LeftSlot()
		{
			auto* dom = RE::BGSDefaultObjectManager::GetSingleton();
			return dom ? dom->GetObject<RE::BGSEquipSlot>(RE::DEFAULT_OBJECT::kLeftHandEquip) : nullptr;
		}
		const Def* CurrentDef()
		{
			auto* b = Worn();
			if (!b || b->active.empty()) return nullptr;
			const int i = b->active[static_cast<size_t>(std::clamp(g_slot, 0, static_cast<int>(b->active.size()) - 1))];
			if (i < 0 || i >= static_cast<int>(b->pages.size())) return nullptr;
			return DefById(b->pages[static_cast<size_t>(i)]);
		}
		bool IsOurSpell(const RE::TESForm* a_f) { return a_f && g_bySpell.contains(a_f->GetFormID()); }
		void Equip()
		{
			auto* p = Player();
			if (!p || !g_ready) return;
			g_equipWanted = false;
			auto*      held = p->GetEquippedObject(true);
			const auto* d = CurrentDef();
			if (d && d->spell && d->id != "Fly") {
				Tune(*d);
				if (held != d->spell) {
					RE::ActorEquipManager::GetSingleton()->EquipSpell(p, d->spell, LeftSlot());
				}
			} else if (IsOurSpell(held)) {
				p->DeselectSpell(static_cast<RE::SpellItem*>(held));
			}
		}

		// ---------------------------------------------------------------------------------------------------------
		// timers and effects our code drives
		using Clock = std::chrono::steady_clock;
		struct Timed
		{
			Clock::time_point until{};
			bool Active() const { return Clock::now() < until; }
			void For(float a_s) { until = Clock::now() + std::chrono::milliseconds(static_cast<int>(a_s * 1000.0f)); }
		};
		RE::FormID                g_scrollSpell = 0;  // a scroll just cast it: its own cast event is not a page cast
		Clock::time_point         g_scrollUntil{};
		Timed                     g_recover, g_featherFall, g_sanctuary, g_catch, g_haste, g_groupOpen, g_flashName;
		float                     g_recoverLen = 1.0f;
		std::string               g_flash;
		bool                      g_bookUp = false;
		int                       g_bookSel = 0;
		struct Slowed
		{
			RE::ActorHandle a;
			float           speed{ 100 }, weap{ 1 };
			Clock::time_point until{};
		};
		std::vector<Slowed>       g_slowed;
		struct Shrunk
		{
			RE::ActorHandle a;
			float           mult{ 1 };
			Clock::time_point until{};
		};
		std::vector<Shrunk>       g_shrunk;
		struct Patch
		{
			RE::NiPoint3      at;
			float             r{ 100 };
			bool              slab{ false };
			float             top{ 0 };
			Clock::time_point until{};
			RE::ObjectRefHandle look;  // the ice you see (a Skyrim.esm floe, placed and scaled)
		};
		std::map<RE::FormID, Clock::time_point> g_slipped;  // an actor slips once, then gets up
		std::set<RE::FormID>      g_caught;     // projectiles already stopped (charged once)
		std::vector<Patch>        g_patches;
		std::vector<RE::ActorHandle> g_raised;   // Reanimate and Control Undead, oldest first
		std::vector<RE::ObjectRefHandle> g_traps;  // Fire Trap runes in the world, oldest first
		struct Steer
		{
			RE::ObjectRefHandle proj;
			Clock::time_point   until{};
		};
		std::vector<Steer>        g_steer;
		bool                      g_castHeld = false;
		// Rock Blast and Ice Blast burst where their missile lands: the newest one is found a moment after the cast
		// and watched until it is gone (its last position is the impact).
		// The newest projectile the player shot with this spell (any of ours when nullptr), within 3000 units.
		RE::Projectile* NewestProjectile(const RE::MagicItem* a_spell);
		struct Watch
		{
			RE::ObjectRefHandle proj;
			int                 def{ -1 }, pts{ 1 }, rank{ 0 };
			RE::NiPoint3        last{};
			bool                found{ false };
			Clock::time_point   findBy{}, until{};
		};
		std::vector<Watch>        g_watch;
		Clock::time_point         g_steerAt{};      // a steerable bolt was cast: find it a moment later
		bool                      g_steerPending = false;
		void                      SteerNewest();  // below
		// belt groups (Half-Life 2): which slot is open and which scroll in it is lit
		int                       g_groupSlot = -1, g_groupIdx = 0;
		std::vector<std::string>  g_groupKeys;   // scroll spell ids in the open slot, in belt order

		// ---- ray from the eye ----
		struct Aim
		{
			bool               hit{ false };
			RE::NiPoint3       p{}, n{ 0, 0, 1 };
			RE::TESObjectREFR* ref{ nullptr };
		};
		RE::NiPoint3 EyePos()
		{
			auto* cam = RE::PlayerCamera::GetSingleton();
			if (cam && cam->cameraRoot) return cam->cameraRoot->world.translate;
			auto p = Player()->GetPosition();
			p.z += 110.0f;
			return p;
		}
		RE::NiPoint3 EyeDir()
		{
			auto* cam = RE::PlayerCamera::GetSingleton();
			if (cam && cam->cameraRoot) {
				const auto& m = cam->cameraRoot->world.rotate;
				return { m.entry[0][1], m.entry[1][1], m.entry[2][1] };
			}
			const float yaw = Player()->GetAngleZ(), pitch = Player()->GetAngleX();
			return { std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), -std::sin(pitch) };
		}
		Aim RayBetween(const RE::NiPoint3& from, const RE::NiPoint3& to)
		{
			Aim   a;
			auto* p = Player();
			auto* cell = p ? p->GetParentCell() : nullptr;
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world) return a;
			RE::bhkPickData pick{};
			pick.rayInput.from = RE::hkVector4(from.x / kUnits, from.y / kUnits, from.z / kUnits, 0.0f);
			pick.rayInput.to = RE::hkVector4(to.x / kUnits, to.y / kUnits, to.z / kUnits, 0.0f);
			RE::CFilter f;
			f.SetCollisionLayer(RE::COL_LAYER::kLOS);
			pick.rayInput.filterInfo = f;
			world->PickObject(pick);
			if (pick.pickFailed || !pick.rayOutput.HasHit()) return a;
			a.hit = true;
			a.p = from + (to - from) * pick.rayOutput.hitFraction;
			const auto& n = pick.rayOutput.normal.quad.m128_f32;
			a.n = { n[0], n[1], n[2] };
			if (pick.rayOutput.rootCollidable) a.ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
			return a;
		}
		Aim Ray(float a_len) { return RayBetween(EyePos(), EyePos() + EyeDir() * a_len); }
		// Water under a point (interior water objects and the cell's water height): the surface z, or nullopt.
		std::optional<float> WaterAt(const RE::NiPoint3& a_p, float a_above = 200.0f)
		{
			auto* p = Player();
			auto* cell = p ? p->GetParentCell() : nullptr;
			if (!cell) return std::nullopt;
			float h = cell->GetExteriorWaterHeight();
			if (cell->IsInteriorCell()) {
				std::optional<float> best;
				cell->ForEachReference([&](RE::TESObjectREFR* r) {
					auto* b = r ? r->GetBaseObject() : nullptr;
					if (b && b->Is(RE::FormType::Activator) && static_cast<RE::TESObjectACTI*>(b)->GetWaterType()) {
						const auto rp = r->GetPosition();
						const float half = 512.0f * r->GetScale();
						if (std::fabs(a_p.x - rp.x) <= half && std::fabs(a_p.y - rp.y) <= half && a_p.z <= rp.z + a_above && a_p.z >= rp.z - 1000.0f) best = rp.z;
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
				return best;
			}
			if (h > -1e6f && a_p.z <= h + a_above && a_p.z >= h - 1000.0f) return h;
			return std::nullopt;
		}

		// The actor on the crosshair line: the nearest one whose middle passes within ~70 units of the line (a cone,
		// not a pick: the line-of-sight layer skips characters, and a crosshair pick only reaches activation range).
		// Nothing in front of it on the line: the wall test is the ray to the world.
		RE::Actor* AimedActor(bool a_dead = false, float a_len = 4000.0f)
		{
			auto*      p = Player();
			const auto eye = EyePos(), dir = EyeDir();
			const auto wall = Ray(a_len);
			const float wallDist = wall.hit ? wall.p.GetDistance(eye) + 60.0f : a_len;
			RE::Actor* best = nullptr;
			float      bestAlong = 1e9f;
			RE::TES::GetSingleton()->ForEachReferenceInRange(p, a_len, [&](RE::TESObjectREFR* o) {
				auto* a = o ? o->As<RE::Actor>() : nullptr;
				if (!a || a == p || a->IsDead() != a_dead || a->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
				auto mid = a->GetPosition();
				mid.z += a_dead ? 15.0f : 70.0f;
				const auto  to = mid - eye;
				const float along = to.x * dir.x + to.y * dir.y + to.z * dir.z;
				if (along <= 0.0f || along > wallDist) return RE::BSContainer::ForEachResult::kContinue;
				const auto  off = to - dir * along;
				if (off.Length() < (a_dead ? 90.0f : 70.0f) && along < bestAlong) {
					best = a;
					bestAlong = along;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return best;
		}
		bool IsUndead(RE::Actor* a_a)
		{
			if (!a_a) return false;
			auto* race = a_a->GetRace();
			return (race && race->HasKeywordString("ActorTypeUndead")) || a_a->HasKeywordString("ActorTypeUndead");
		}
		void Notify(const std::string& a_text) { Game::Notify(a_text); }
		void Flash(const std::string& a_t)
		{
			g_flash = a_t;
			g_flashName.For(1.6f);
		}

		// ---------------------------------------------------------------------------------------------------------
		// what each spell does beyond the engine's own effect (called on the player's cast)
		void FrozenGround(const Def& d, int pts, int r)
		{
			const auto a = Ray(3000.0f);
			if (auto* act = AimedActor(false, 3000.0f)) {
				// frozen: paralysed for a moment (Grandmaster: until hit; the engine's paralysis ends on damage anyway)
				const float secs = d.N("freeze", r, 2.0f);
				// Skyrim.esm PerkBullseyeParalyze (paralysis by contact; the perk itself is off - perks are replaced)
				if (auto* para = RE::TESForm::LookupByID<RE::SpellItem>(0x000CD086); para && !para->effects.empty() && para->effects[0]) {
					para->effects[0]->effectItem.duration = static_cast<std::uint32_t>((std::clamp)(secs, 1.0f, 600.0f));
					if (auto* caster = Player()->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
						caster->CastSpellImmediate(para, false, act, 1.0f, false, 0.0f, Player());
					}
				}
				return;
			}
			if (!a.hit) return;
			Patch pt;
			pt.until = Clock::now() + std::chrono::milliseconds(static_cast<int>((d.N("iceseconds", 0) + pts * d.N("iceseconds", 1)) * 1000.0f));
			// FrozenMarshIceFloeM01 (0xE758E, about 1100 units across its half, 13 thick) for a slab on water;
			// FrozenMarshIceFloeFrostS01 (0xE7594, a thin frost sheet, half 231) for ice on the ground.
			RE::TESBoundObject* look = nullptr;
			float               half = 1.0f;
			if (auto w = WaterAt(a.p)) {
				pt.slab = true;
				pt.r = d.N("slab", r, 100.0f);
				pt.at = { a.p.x, a.p.y, *w };
				look = RE::TESForm::LookupByID<RE::TESBoundObject>(0x000E758E);
				half = 1100.0f;
			} else {
				pt.at = a.p;
				pt.r = d.N("patch", r, 90.0f);
				look = RE::TESForm::LookupByID<RE::TESBoundObject>(0x000E7594);
				half = 231.0f;
			}
			const float scale = pt.r / half;
			pt.top = pt.at.z + (pt.slab ? 8.0f * scale : 2.0f);
			if (look) {
				if (auto ref = Player()->PlaceObjectAtMe(look, false)) {
					ref->SetScale(scale);
					ref->SetPosition(pt.slab ? pt.at : RE::NiPoint3{ pt.at.x, pt.at.y, pt.at.z + 4.0f });
					ref->SetAngle({ 0.0f, 0.0f, Player()->GetAngleZ() });
					pt.look = ref->GetHandle();
				}
			}
			g_patches.push_back(pt);
		}
		void IceBlast(const Def& d, int pts, int r, const RE::NiPoint3& a_at)
		{
			struct
			{
				RE::NiPoint3 p;
			} a{ a_at };
			if (!g_shard) return;
			const int   n = static_cast<int>(d.N("shards", r, 7));
			const float dmg = d.N("sharddamage", 0) + pts * d.N("sharddamage", 1) * (d.N("sharddamage", 2) + 1) / 2.0f;
			if (!g_shard->effects.empty() && g_shard->effects[0]) g_shard->effects[0]->effectItem.magnitude = dmg * HealthScale();
			const auto back = EyeDir();
			static std::mt19937 rng{ 1234 };
			for (int i = 0; i < n; ++i) {
				// shards fly away from the caster, spread over a half sphere
				const float yaw = std::atan2(back.x, back.y) + std::uniform_real_distribution<float>(-1.4f, 1.4f)(rng);
				const float pitch = std::uniform_real_distribution<float>(-0.6f, 0.15f)(rng);
				RE::Projectile::ProjectileRot rot{ pitch, yaw };  // x = pitch, z = yaw
				RE::Projectile::LaunchData    ld(Player(), a.p - back * 20.0f, rot, g_shard);
				RE::ProjectileHandle          h;
				RE::Projectile::Launch(&h, ld);
			}
		}
		void RockBlast(const Def& d, int pts, const RE::NiPoint3& a_at)
		{
			// MM7: bursts on what it hits, hurting everything near - the caster too, if close.
			const float radius = d.N("radius", 0, 300.0f);
			RE::TES::GetSingleton()->ForEachReferenceInRange(Player(), 6000.0f, [&](RE::TESObjectREFR* o) {
				auto* a = o ? o->As<RE::Actor>() : nullptr;
				if (a && !a->IsDead() && a->GetPosition().GetDistance(a_at) <= radius + 30.0f) {
					a->DoDamage(Roll(d, "damage", pts), Player(), false);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		void Burst(const Watch& w)
		{
			if (w.def < 0) return;
			const auto& d = g_defs[static_cast<size_t>(w.def)];
			SKSE::log::info("magic: {} bursts at ({:.0f},{:.0f},{:.0f}){}", d.id, w.last.x, w.last.y, w.last.z, w.found ? "" : " (no missile seen: where the aim met the world)");
			if (d.id == "IceBlast") IceBlast(d, w.pts, w.rank, w.last);
			else RockBlast(d, w.pts, w.last);
		}

		// Where Blink puts your feet: the aimed point pulled back off a wall, then dropped onto the floor below it
		// (within 400 units; further down you arrive in the air and fall). Grandmaster: past a thin wall or bars.
		RE::NiPoint3 BlinkTarget(const Def& d, int pts, int r)
		{
			const float range = d.N("range", 0) + pts * d.N("range", 1);
			const auto  dir = EyeDir();
			auto        a = Ray(range);
			RE::NiPoint3 at = a.hit ? a.p - dir * 40.0f : EyePos() + dir * range;
			if (r >= 3 && a.hit && a.n.z < 0.6f) at = a.p + dir * 64.0f;
			if (a.hit && a.n.z > 0.6f && !(r >= 3)) return { a.p.x - dir.x * 20.0f, a.p.y - dir.y * 20.0f, a.p.z + 2.0f };
			const auto down = RayBetween(at + RE::NiPoint3{ 0, 0, 30.0f }, at - RE::NiPoint3{ 0, 0, 400.0f });
			if (down.hit) return { at.x, at.y, down.p.z + 2.0f };
			return { at.x, at.y, at.z - 60.0f };
		}
		void Blink(const Def& d, int pts, int r)
		{
			const auto to = BlinkTarget(d, pts, r);
			SKSE::log::info("magic: Blink to ({:.0f},{:.0f},{:.0f})", to.x, to.y, to.z);
			Player()->SetPosition(to, true);
		}
		void TimeControl(const Def& d, int pts, int r)
		{
			const float secs = d.N("seconds", 0) + pts * d.N("seconds", 1) + d.N("secondsextra", r);
			if (auto* act = AimedActor(); act && !act->IsDead()) {
				auto*      avo = act->AsActorValueOwner();
				const float mult = d.N("slow", r, 0.5f);
				Slowed     s{ act->GetHandle(), avo->GetActorValue(RE::ActorValue::kSpeedMult), avo->GetActorValue(RE::ActorValue::kWeaponSpeedMult) };
				s.until = Clock::now() + std::chrono::milliseconds(static_cast<int>(secs * 1000.0f));
				avo->SetActorValue(RE::ActorValue::kSpeedMult, s.speed * mult);
				avo->SetActorValue(RE::ActorValue::kWeaponSpeedMult, (std::max)(0.1f, (s.weap > 0 ? s.weap : 1.0f) * mult));
				g_slowed.push_back(s);
			} else {
				g_haste.For(secs);
			}
		}
		void Shrink(RE::Actor* a_a, const Def& d, int pts, int r)
		{
			if (!a_a || a_a->IsDead()) return;
			Shrunk s{ a_a->GetHandle(), d.N("damagemult", r, 0.5f) };
			s.until = Clock::now() + std::chrono::milliseconds(static_cast<int>(GameMinutesToSeconds(pts * d.N("minutesperpoint")) * 1000.0f));
			if (auto* n = a_a->Get3D()) n->local.scale = d.N("scale", 0, 0.35f);
			auto* avo = a_a->AsActorValueOwner();
			avo->SetActorValue(RE::ActorValue::kAttackDamageMult, s.mult);
			g_shrunk.push_back(s);
		}
		void Raise(RE::Actor* a_a, int a_max)
		{
			// keep the raised list to the rank's limit: the oldest falls when a new one rises
			g_raised.erase(std::remove_if(g_raised.begin(), g_raised.end(), [](const RE::ActorHandle& h) { auto a = h.get(); return !a || a->IsDead(); }), g_raised.end());
			g_raised.push_back(a_a->GetHandle());
			while (static_cast<int>(g_raised.size()) > (std::max)(1, a_max)) {
				if (auto a = g_raised.front().get()) a->KillImmediate();
				g_raised.erase(g_raised.begin());
			}
		}

		void OnCast(const Def& d, bool a_fromScroll)
		{
			const auto sk = SchoolOfPlayer(d.school);
			const int  pts = a_fromScroll ? g_scrollSkill : (std::max)(1, sk.pts);
			const int  r = a_fromScroll ? d.rank : (std::max)(0, sk.rank);
			const auto& id = d.id;
			SKSE::log::info("magic: cast {} from a {} - skill {}, {}", id, a_fromScroll ? "scroll" : "page", pts, kRankNames[r]);
			if (id == "FrozenGround") FrozenGround(d, pts, r);
			else if (id == "IceBlast" || id == "RockBlast") {
				Watch w;
				w.def = DefIndex(id);
				w.pts = pts;
				w.rank = r;
				w.findBy = Clock::now() + std::chrono::milliseconds(400);
				w.until = Clock::now() + std::chrono::seconds(6);
				g_watch.push_back(w);
			}
			else if (id == "Blink") Blink(d, pts, r);
			else if (id == "TimeControl") TimeControl(d, pts, r);
			else if (id == "FeatherFall") g_featherFall.For(GameMinutesToSeconds(pts * d.N("minutesperpoint", r)));
			else if (id == "Sanctuary") g_sanctuary.For(d.N("seconds", 0) + pts * d.N("seconds", 1));
			else if (id == "CatchArrows") g_catch.For(d.N("seconds", 0) + pts * d.N("seconds", 1));
			else if (id == "Fly") Notify("Fly arrives with the flight mode.");
			else if (id == "ShrinkingRay") {
				if (auto* a = AimedActor()) {
					Shrink(a, d, pts, r);
					if (d.N("group", r) > 0) {
						RE::TES::GetSingleton()->ForEachReferenceInRange(a, 300.0f, [&](RE::TESObjectREFR* o) {
							if (auto* b = o ? o->As<RE::Actor>() : nullptr; b && b != a && b != Player() && b->IsHostileToActor(Player())) Shrink(b, d, pts, r);
							return RE::BSContainer::ForEachResult::kContinue;
						});
					}
				}
			} else if (id == "ControlUndead") {
				if (auto* a = AimedActor(); a && IsUndead(a) && !a->IsDead()) {
					if (g_thrall) a->AddToFaction(g_thrall, 0);
					a->StopCombat();
					Raise(a, static_cast<int>(DefById("Reanimate") ? DefById("Reanimate")->N("maxraised", r, 1) : 1));
				}
			} else if (id == "Reanimate") {
				if (auto* a = AimedActor(true)) Raise(a, static_cast<int>(d.N("maxraised", r, 1)));
			}
			if ((id == "FireBolt" || id == "Fireball") && d.N("steer", 0) > 0) {
				g_steerPending = true;
				g_steerAt = Clock::now() + std::chrono::milliseconds(60);
			}
			// recovery: MM7's recast time, by rank
			g_recoverLen = d.N("recast", r, 0.8f);
			if (g_recoverLen > 0.05f && !a_fromScroll) g_recover.For(g_recoverLen);
		}

		// ---------------------------------------------------------------------------------------------------------
		// events
		struct Sinks final : RE::BSTEventSink<RE::TESSpellCastEvent>, RE::BSTEventSink<RE::TESSleepStopEvent>,
							 RE::BSTEventSink<RE::TESActivateEvent>, RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* e, RE::BSTEventSource<RE::TESSpellCastEvent>*) override
			{
				if (e && e->object && e->object.get() == Player()) {
					const auto it = g_bySpell.find(e->spell);
					if (it != g_bySpell.end() && !(e->spell == g_scrollSpell && Clock::now() < g_scrollUntil)) {
						const auto& d = g_defs[static_cast<size_t>(it->second)];
						SKSE::GetTaskInterface()->AddTask([i = it->second]() { OnCast(g_defs[static_cast<size_t>(i)], false); });
						(void)d;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSleepStopEvent*, RE::BSTEventSource<RE::TESSleepStopEvent>*) override;
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* e, RE::BSTEventSource<RE::TESActivateEvent>*) override
			{
				if (e && e->objectActivated && e->actionRef && e->actionRef.get() == Player() && g_wellKw) {
					auto* base = e->objectActivated->GetBaseObject();
					if (auto* kw = base ? base->As<RE::BGSKeywordForm>() : nullptr; kw && kw->HasKeyword(g_wellKw)) {
						SKSE::GetTaskInterface()->AddTask([]() {
							auto* p = Player();
							const float lost = -p->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kMagicka);
							if (lost > 0) p->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kMagicka, lost);
							Notify("The well fills your mana.");
						});
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
			{
				// Lightning Bolt: double damage to a target standing in water (the engine applied the first half).
				if (!e || !e->target || !e->caster || e->caster.get() != Player()) return RE::BSEventNotifyControl::kContinue;
				const auto* d = DefById("LightningBolt");
				if (!d || !d->spell || d->spell->effects.empty() || !d->spell->effects[0] || !d->spell->effects[0]->baseEffect) return RE::BSEventNotifyControl::kContinue;
				if (e->magicEffect == d->spell->effects[0]->baseEffect->GetFormID()) {
					auto tgt = e->target;
					SKSE::GetTaskInterface()->AddTask([tgt, d]() {
						auto* a = tgt ? tgt->As<RE::Actor>() : nullptr;
						if (a && !a->IsDead() && a->IsInWater()) {
							const float extra = d->spell->effects[0]->effectItem.magnitude * (d->N("watermult", 0, 2.0f) - 1.0f);
							a->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, extra);
						}
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		Sinks g_sinks;
		double g_lastGameHours = 0.0;
		RE::BSEventNotifyControl Sinks::ProcessEvent(const RE::TESSleepStopEvent*, RE::BSTEventSource<RE::TESSleepStopEvent>*)
		{
			auto* cal = RE::Calendar::GetSingleton();
			const double now = cal ? cal->GetHoursPassed() : 0.0;
			const double slept = now - g_lastGameHours;
			SKSE::GetTaskInterface()->AddTask([slept]() {
				auto* p = Player();
				const float lost = -p->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kMagicka);
				if (lost <= 0) return;
				const float frac = static_cast<float>((std::clamp)(slept / g_restFull, 0.0, 1.0));
				p->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kMagicka, lost * frac);
				SKSE::log::info("magic: slept {:.1f} h, mana +{:.0f}", slept, lost * frac);
			});
			return RE::BSEventNotifyControl::kContinue;
		}

		// ---------------------------------------------------------------------------------------------------------
		// the page
		std::string DefsJson()
		{
			Json::Arr a;
			for (auto& d : g_defs) {
				Json::Arr rt;
				for (auto& t : d.rankText) {
					std::string e;
					Json::Esc(e, t);
					rt.raw(e);
				}
				a.raw(Json::Obj().s("id", d.id).s("name", d.name).s("desc", d.desc).n("school", d.school).s("schoolName", kSchools[d.school]).n("rank", d.rank)
						  .s("rankName", kRankNames[d.rank]).n("cost", d.cost).n("mana", std::lround(d.cost * Settings::GetCharacter().magickaScale)).raw("ranks", rt.str()).str());
			}
			return a.str();
		}
		std::string BookJson()
		{
			Json::Obj o;
			auto*     b = Shown();
			Book      fresh;  // an opened book never written yet: its empty pages
			if (!b && Viewing()) {
				fresh.base = g_viewBase;
				fresh.pages.assign(static_cast<size_t>((std::max)(1, Capacity(g_viewBase))), "");
				b = &fresh;
			}
			o.b("worn", Worn() != nullptr).b("viewing", Viewing()).b("shown", b != nullptr);
			if (b) {
				auto* form = RE::TESForm::LookupByID(b->base);
				o.s("title", form ? form->GetName() : "Spellbook").n("cap", static_cast<double>(b->pages.size())).n("slots", ActiveSlots()).n("slot", g_slot);
				Json::Arr pages;
				for (size_t i = 0; i < b->pages.size(); ++i) {
					const auto* d = DefById(b->pages[i]);
					const auto  act = std::find(b->active.begin(), b->active.end(), static_cast<int>(i));
					Json::Obj   p;
					p.s("id", d ? d->id : "");
					if (d) {
						const auto sk = SchoolOfPlayer(d->school);
						p.b("locked", !CanCast(*d)).n("pts", sk.pts).n("prank", sk.rank);
					}
					p.n("active", act == b->active.end() ? 0 : static_cast<double>(act - b->active.begin()) + 1);
					pages.raw(p.str());
				}
				o.raw("pages", pages.str());
			}
			o.n("scholar", ScholarshipRank());
			Json::Arr sk;
			for (int i = 0; i < 7; ++i) {
				const auto s = SchoolOfPlayer(i);
				sk.raw(Json::Obj().n("pts", s.pts).n("rank", s.rank).str());
			}
			o.raw("schools", sk.str());
			return o.str();
		}
		void PushBook()
		{
			g_dirty = false;
			Overlay::PostScript("window.AshanUI && AshanUI.book && AshanUI.book(" + BookJson() + ");", "book");
		}

		// M2: the active pages are castable pages of the worn book, no repeats, at most ActiveSlots()
		void Sanitize()
		{
			auto* b = Worn();
			if (!b) return;
			const int cap = (std::max)(1, Capacity(b->base));
			if (static_cast<int>(b->pages.size()) < cap) b->pages.resize(static_cast<size_t>(cap));
			std::vector<int> ok;
			for (int i : b->active) {
				if (i >= 0 && i < static_cast<int>(b->pages.size()) && std::find(ok.begin(), ok.end(), i) == ok.end()) {
					const auto* d = DefById(b->pages[static_cast<size_t>(i)]);
					if (d && CanCast(*d)) ok.push_back(i);
				}
			}
			if (static_cast<int>(ok.size()) > ActiveSlots()) ok.resize(static_cast<size_t>(ActiveSlots()));
			if (ok != b->active) {
				b->active = ok;
				g_equipWanted = true;
				g_dirty = true;
			}
			g_slot = ok.empty() ? 0 : std::clamp(g_slot, 0, static_cast<int>(ok.size()) - 1);
		}
	}

	// =================================================================================================================
	void OnDataLoaded()
	{
		ReadDefs();
		if (!g_ready) return;
		for (auto& d : g_defs) Tune(d, 1, d.rank);
		if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
			src->AddEventSink<RE::TESSpellCastEvent>(&g_sinks);
			src->AddEventSink<RE::TESSleepStopEvent>(&g_sinks);
			src->AddEventSink<RE::TESActivateEvent>(&g_sinks);
			src->AddEventSink<RE::TESMagicEffectApplyEvent>(&g_sinks);
		}
	}

	void OnPageReady()
	{
		if (!g_ready) return;
		Overlay::PostScript("window.AshanUI && AshanUI.spellDefs && AshanUI.spellDefs(" + DefsJson() + ");", "spelldefs");
		g_dirty = true;
	}

	bool IsBook(const RE::TESBoundObject* a_obj) { return a_obj && g_bookCap.contains(a_obj->GetFormID()); }
	bool IsScroll(const RE::TESBoundObject* a_obj) { return a_obj && g_byScroll.contains(a_obj->GetFormID()); }
	int  SchoolOf(const RE::TESBoundObject* a_obj)
	{
		if (!a_obj) return -1;
		const auto it = g_byScroll.find(a_obj->GetFormID());
		return it == g_byScroll.end() ? -1 : g_defs[static_cast<size_t>(it->second)].school;
	}
	const char* SchoolName(int a_s) { return a_s >= 0 && a_s < 7 ? kSchools[a_s] : ""; }
	std::uint16_t BookId(const RE::ExtraDataList* a_x)
	{
		if (!a_x) return 0;
		auto* h = a_x->GetByType<RE::ExtraHealth>();
		if (!h || h->health < kIdBase + 0.5f) return 0;
		return static_cast<std::uint16_t>(std::lround(h->health - kIdBase));
	}
	bool IsWornBook(const RE::TESBoundObject* a_obj, const RE::ExtraDataList* a_x)
	{
		return a_obj && g_wornBase && a_obj->GetFormID() == g_wornBase && BookId(a_x) == g_wornUid;
	}

	// ---- the page's verbs ----
	//   mag|wear|<base hex>|<uid>      wear a book (a fresh one is stamped first)
	//   mag|unwear                     the worn book back to the pack
	//   mag|bind|<scroll base hex>|<page>   a scroll from the pack onto a page of the worn book
	//   mag|unbind|<page>              a page back to the pack as a scroll
	//   mag|active|<page>              make a page active (or not)
	void Command(const std::vector<std::string>& a_p)
	{
		if (a_p.size() < 2) return;
		if (!g_ready) {
			SKSE::log::warn("magic: '{}' refused - magic is off (no spells loaded)", a_p[1]);
			return;
		}
		SKSE::log::info("magic: {}{}{}", a_p[1], a_p.size() > 2 ? " " + a_p[2] : "", a_p.size() > 3 ? " " + a_p[3] : "");
		auto*       p = Player();
		const auto& verb = a_p[1];
		auto        msg = [](const std::string& t) {
            std::string e;
            Json::Esc(e, t);
            Overlay::PostScript("window.AshanUI && AshanUI.bookMsg && AshanUI.bookMsg(" + e + ");", "bookmsg");
		};
		if (verb == "wear" && a_p.size() > 2) {
			auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(Hex("0x" + a_p[2]));
			if (!obj || !IsBook(obj)) return;
			std::uint16_t uid = a_p.size() > 3 ? static_cast<std::uint16_t>(std::atoi(a_p[3].c_str())) : 0;
			PruneGhosts();  // build 68 left one per failed wear
			if (uid == 0 || !FindBook(obj->GetFormID(), uid)) {
				if (CountOf(obj) <= 0) return;
				uid = Stamp(obj);
				if (uid == 0) return msg("That book could not be marked as yours (see AshanCore.log).");
			}
			if (!ListOf(obj->GetFormID(), uid)) {
				// B1: the number must read back from the pack, or the book would be worn by no item at all
				SKSE::log::warn("INVARIANT B1 broken: book {:08X} number {} does not read back from the pack - not worn", obj->GetFormID(), uid);
				std::erase_if(g_books, [&](const Book& b) { return b.base == obj->GetFormID() && b.uid == uid; });
				return msg("That book could not be marked as yours (see AshanCore.log).");
			}
			g_wornBase = obj->GetFormID();
			g_wornUid = uid;
			g_slot = 0;
			g_viewBase = 0;  // wearing it shows it
			g_viewUid = 0;
			Sanitize();
			g_equipWanted = true;
			g_dirty = true;
		} else if (verb == "unwear") {
			g_wornBase = 0;
			g_wornUid = 0;
			g_equipWanted = true;
			g_dirty = true;
		} else if (verb == "view") {
			// mag|view|<base hex>|<uid>: open a book from the pack without wearing it; mag|view alone: the worn one
			auto* obj = a_p.size() > 2 && !a_p[2].empty() ? RE::TESForm::LookupByID<RE::TESBoundObject>(Hex("0x" + a_p[2])) : nullptr;
			if (obj && IsBook(obj)) {
				PruneGhosts();
				g_viewBase = obj->GetFormID();
				g_viewUid = a_p.size() > 3 ? static_cast<std::uint16_t>(std::atoi(a_p[3].c_str())) : 0;
				if (auto* vb = FindBook(g_viewBase, g_viewUid); vb && static_cast<int>(vb->pages.size()) < Capacity(vb->base)) vb->pages.resize(static_cast<size_t>(Capacity(vb->base)));
			} else {
				g_viewBase = 0;
				g_viewUid = 0;
			}
			g_dirty = true;
		} else if (verb == "bind" && a_p.size() > 3) {
			auto* scroll = RE::TESForm::LookupByID<RE::TESBoundObject>(Hex("0x" + a_p[2]));
			const int page = std::atoi(a_p[3].c_str());
			if (!Viewing() && !Worn()) return msg("Wear a spell book, or open one from your pack.");
			if (!scroll || !g_byScroll.contains(scroll->GetFormID())) return;
			if (ScholarshipRank() < 0) return msg("Binding scrolls needs the Scholarship skill.");
			auto* b = ShownForWrite();
			if (!b) return msg("That book could not be marked as yours (see AshanCore.log).");
			if (page < 0 || page >= static_cast<int>(b->pages.size()) || !b->pages[static_cast<size_t>(page)].empty()) return msg("That page is taken.");
			if (CountOf(scroll) <= 0) return;
			p->RemoveItem(scroll, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			b->pages[static_cast<size_t>(page)] = g_defs[static_cast<size_t>(g_byScroll[scroll->GetFormID()])].id;
			g_dirty = true;
		} else if (verb == "unbind" && a_p.size() > 2) {
			auto*     b = Shown();
			const int page = std::atoi(a_p[2].c_str());
			if (!b || page < 0 || page >= static_cast<int>(b->pages.size())) return;
			const auto* d = DefById(b->pages[static_cast<size_t>(page)]);
			if (!d) return;
			p->AddObjectToContainer(d->scroll, nullptr, 1, nullptr);
			b->pages[static_cast<size_t>(page)].clear();
			b->active.erase(std::remove(b->active.begin(), b->active.end(), page), b->active.end());
			g_equipWanted = true;
			g_dirty = true;
		} else if (verb == "active" && a_p.size() > 2) {
			if (Viewing()) return msg("Wear this book to make its pages active.");
			auto*     b = Worn();
			const int page = std::atoi(a_p[2].c_str());
			if (!b || page < 0 || page >= static_cast<int>(b->pages.size())) return;
			const auto* d = DefById(b->pages[static_cast<size_t>(page)]);
			if (!d) return;
			auto it = std::find(b->active.begin(), b->active.end(), page);
			if (it != b->active.end()) {
				b->active.erase(it);
			} else if (!CanCast(*d)) {
				return msg(std::format("Needs {} {}.", kRankNames[d->rank], kSchools[d->school]));
			} else if (static_cast<int>(b->active.size()) >= ActiveSlots()) {
				return msg(std::format("Only {} pages can be active.", ActiveSlots()));
			} else {
				b->active.push_back(page);
			}
			g_equipWanted = true;
			g_dirty = true;
		}
		Sanitize();
		PushBook();
		if (Viewing()) SKSE::log::info("magic: open (not worn) {:08X}:{}", g_viewBase, g_viewUid);
		if (auto* b = Worn()) {
			int written = 0;
			for (auto& pg : b->pages) written += pg.empty() ? 0 : 1;
			SKSE::log::info("magic: worn {:08X}:{} - {} of {} pages written, {} active", b->base, b->uid, written, b->pages.size(), b->active.size());
		} else {
			SKSE::log::info("magic: no book worn");
		}
	}

	// ---- input ----
	bool Wheel(int a_dir)
	{
		if (!g_ready) return false;
		auto* b = Worn();
		if (g_bookUp) {
			if (b) g_bookSel = (g_bookSel + a_dir + static_cast<int>(b->pages.size())) % static_cast<int>((std::max)(size_t(1), b->pages.size()));
			return true;
		}
		if (!b || b->active.size() < 2) return b != nullptr;
		g_slot = (g_slot + a_dir + static_cast<int>(b->active.size())) % static_cast<int>(b->active.size());
		g_equipWanted = true;
		if (const auto* d = CurrentDef()) Flash(std::format("{} \u00B7 {}", d->name, static_cast<int>(d->cost)));
		RE::PlaySound("ITMBookPageTurnForwardSD");
		return true;
	}
	void BookKey(bool a_down)
	{
		if (!g_ready) return;
		auto* b = Worn();
		if (a_down && !g_bookUp && b) {
			g_bookUp = true;
			g_bookSel = b->active.empty() ? 0 : b->active[static_cast<size_t>(std::clamp(g_slot, 0, static_cast<int>(b->active.size()) - 1))];
			RE::PlaySound("ITMBookOpenSD");
		} else if (!a_down && g_bookUp) {
			g_bookUp = false;
			// put the chosen page in the current active slot (if it can be cast)
			if (b && g_bookSel >= 0 && g_bookSel < static_cast<int>(b->pages.size())) {
				const auto* d = DefById(b->pages[static_cast<size_t>(g_bookSel)]);
				if (d && CanCast(*d)) {
					auto it = std::find(b->active.begin(), b->active.end(), g_bookSel);
					if (it != b->active.end()) {
						g_slot = static_cast<int>(it - b->active.begin());
					} else if (static_cast<int>(b->active.size()) < ActiveSlots()) {
						b->active.push_back(g_bookSel);
						g_slot = static_cast<int>(b->active.size()) - 1;
					} else if (!b->active.empty()) {
						b->active[static_cast<size_t>(std::clamp(g_slot, 0, static_cast<int>(b->active.size()) - 1))] = g_bookSel;
					}
					Flash(std::format("{} \u00B7 {}", d->name, static_cast<int>(d->cost)));
				} else if (d) {
					Flash(std::format("Needs {} {}", kRankNames[d->rank], kSchools[d->school]));
				}
			}
			Sanitize();
			g_equipWanted = true;
			g_dirty = true;
			RE::PlaySound("ITMBookCloseSD");
		}
	}
	bool BookUp() { return g_bookUp; }
	bool AttackBlocked() { return g_ready && (g_bookUp || g_groupSlot >= 0 || g_recover.Active()); }

	bool ScrollAttack()
	{
		if (g_groupSlot < 0 || g_groupKeys.empty()) return false;
		const auto* d = DefById(g_groupKeys[static_cast<size_t>(std::clamp(g_groupIdx, 0, static_cast<int>(g_groupKeys.size()) - 1))]);
		g_groupSlot = -1;
		if (!d || !d->scroll || CountOf(d->scroll) <= 0) return true;
		// a scroll casts at its own rank with ScrollSkill points; it burns unless Scholarship is Grandmaster
		Tune(*d, g_scrollSkill, d->rank);
		auto* caster = Player()->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
		g_scrollSpell = d->spell->GetFormID();
		g_scrollUntil = Clock::now() + std::chrono::milliseconds(500);
		if (caster) caster->CastSpellImmediate(d->spell, false, nullptr, 1.0f, false, 0.0f, Player());
		OnCast(*d, true);
		if (ScholarshipRank() < 3) Player()->RemoveItem(d->scroll, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		RE::PlaySound("ITMBookPageTurnForwardSD");
		g_equipWanted = true;  // Tune changed the shared spell's numbers: the page in hand gets its own back
		return true;
	}

	// ---- HUD ----
	void AddHudFields(Json::Obj& a_o)
	{
		if (!g_ready) return;
		Json::Obj m;
		const auto* d = CurrentDef();
		if (d) {
			m.s("id", d->id).s("name", d->name).n("school", d->school).n("cost", std::lround(d->cost * Settings::GetCharacter().magickaScale));
		}
		auto* b = Worn();
		m.n("slots", b ? static_cast<double>(b->active.size()) : 0).n("slot", g_slot);
		if (g_recover.Active()) {
			const float left = std::chrono::duration<float>(g_recover.until - Clock::now()).count();
			m.n("recover", std::round(1000.0f * (1.0f - left / (std::max)(0.05f, g_recoverLen))) / 1000.0f);
		}
		if (g_flashName.Active()) m.s("flash", g_flash);
		// the aiming marker while the cast button is held: where the spell will land, or on whom
		if (d && g_castHeld && !g_bookUp) {
			const auto sk = SchoolOfPlayer(d->school);
			const int  pts = (std::max)(1, sk.pts), r = (std::max)(0, sk.rank);
			std::optional<RE::NiPoint3> at;
			std::string                 kind = "point";
			if (d->id == "Blink") {
				at = BlinkTarget(*d, pts, r);
			} else if (d->id == "FireTrap" || d->id == "FrozenGround" || d->id == "Fireball" || d->id == "RockBlast" || d->id == "IceBlast") {
				if (const auto a = Ray(4000.0f); a.hit) at = a.p;
			} else if (d->id == "ShrinkingRay" || d->id == "ControlUndead" || d->id == "TimeControl" || d->id == "Reanimate") {
				kind = "actor";
				auto* act = AimedActor(d->id == "Reanimate");
				if (act && (d->id != "ControlUndead" || IsUndead(act))) {
					auto mid = act->GetPosition();
					mid.z += d->id == "Reanimate" ? 15.0f : 70.0f;
					at = mid;
				} else if (d->id == "TimeControl") {
					kind = "self";  // nothing aimed at: it hastes you
				}
			}
			if (kind == "self") {
				m.raw("mark", Json::Obj().s("k", "self").str());
			} else if (at) {
				float x = 0, y = 0, z = 0;
				if (auto* cam = RE::Main::WorldRootCamera(); cam && cam->WorldPtToScreenPt3(*at, x, y, z, 1e-5f) && z > 0.0f) {
					m.raw("mark", Json::Obj().s("k", kind).n("x", std::round(x * 1000.0f) / 1000.0f).n("y", std::round((1.0f - y) * 1000.0f) / 1000.0f).str());
				}
			}
		}
		if (g_bookUp && b) {
			Json::Arr pg;
			for (auto& id : b->pages) {
				const auto* pd = DefById(id);
				pg.raw(Json::Obj().s("id", id).b("locked", pd && !CanCast(*pd)).str());
			}
			m.raw("quick", Json::Obj().n("sel", g_bookSel).raw("pages", pg.str()).str());
		}
		if (g_groupSlot >= 0) {
			Json::Arr g;
			for (auto& id : g_groupKeys) {
				const auto* gd = DefById(id);
				g.raw(Json::Obj().s("id", id).n("c", gd ? CountOf(gd->scroll) : 0).str());
			}
			m.raw("group", Json::Obj().n("slot", g_groupSlot).n("sel", g_groupIdx).raw("items", g.str()).str());
		}
		Json::Arr fx;
		if (g_featherFall.Active()) fx.raw("\"FeatherFall\"");
		if (g_sanctuary.Active()) fx.raw("\"Sanctuary\"");
		if (g_catch.Active()) fx.raw("\"CatchArrows\"");
		if (g_haste.Active()) fx.raw("\"TimeControl\"");
		m.raw("fx", fx.str());
		a_o.raw("mag", m.str());
	}

	// ---- per frame ----
	void Tick()
	{
		static bool told = false;
		if (!told && g_pluginLoaded && (!g_ready || g_skipped > 0) && Player() && Player()->Is3DLoaded()) {
			told = true;
			Notify(std::format("AshanCore: {} spells are missing from Ashan_Magic.esp - see AshanCore.log (M0)", g_skipped));
		}
		if (!g_ready) return;
		auto* p = Player();
		if (!p || !p->Is3DLoaded()) return;
		auto* cal = RE::Calendar::GetSingleton();
		if (auto* ui = RE::UI::GetSingleton(); cal && ui && !ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME)) g_lastGameHours = cal->GetHoursPassed();

		// M4: the character owns MagickaRate (0); this is only the watchdog side, in Validate().
		// B1: the worn book must still be carried (sold, stored or taken: it comes off, its pages stay with it)
		static int bookCheck = 0;
		if (g_wornBase && ++bookCheck % 30 == 0 && !ListOf(g_wornBase, g_wornUid)) {
			SKSE::log::info("magic: the worn book {:08X}:{} is no longer carried - taken off", g_wornBase, g_wornUid);
			g_wornBase = 0;
			g_wornUid = 0;
			g_equipWanted = true;
			g_dirty = true;
		}
		if (g_equipWanted) Equip();
		if (g_dirty) PushBook();

		const auto now = Clock::now();
		// Time Control: slowed actors come back; haste ends weary
		for (auto it = g_slowed.begin(); it != g_slowed.end();) {
			if (now >= it->until) {
				if (auto a = it->a.get()) {
					a->AsActorValueOwner()->SetActorValue(RE::ActorValue::kSpeedMult, it->speed);
					a->AsActorValueOwner()->SetActorValue(RE::ActorValue::kWeaponSpeedMult, it->weap);
				}
				it = g_slowed.erase(it);
			} else ++it;
		}
		static bool hasted = false;
		if (g_haste.Active() != hasted) {
			hasted = g_haste.Active();
			const auto* d = DefById("TimeControl");
			const float k = d ? d->N("haste", 0, 1.5f) : 1.5f;
			auto*       avo = p->AsActorValueOwner();
			avo->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeedMult, hasted ? 100.0f * (k - 1.0f) : -100.0f * (k - 1.0f));
			if (!hasted) avo->DamageActorValue(RE::ActorValue::kStamina, avo->GetActorValue(RE::ActorValue::kStamina));  // weary
		}
		// Shrinking Ray: tiny enemies under your feet die; time's up -> full size
		for (auto it = g_shrunk.begin(); it != g_shrunk.end();) {
			auto a = it->a.get();
			if (!a || a->IsDead() || now >= it->until) {
				if (a) {
					if (auto* n = a->Get3D()) n->local.scale = 1.0f;
					a->AsActorValueOwner()->SetActorValue(RE::ActorValue::kAttackDamageMult, 1.0f);
				}
				it = g_shrunk.erase(it);
				continue;
			}
			const auto pp = p->GetPosition(), ap = a->GetPosition();
			if (pp.GetDistance(ap) < 40.0f && pp.z >= ap.z - 10.0f) a->KillImmediate();
			++it;
		}
		// Frozen Ground: ice patches make enemies slip; slabs hold the player up
		g_patches.erase(std::remove_if(g_patches.begin(), g_patches.end(), [&](const Patch& pt) {
			if (now < pt.until) return false;
			if (auto ref = pt.look.get()) {
				ref->Disable();
				ref->SetDelete(true);
			}
			return true;
		}), g_patches.end());
		static int frame = 0;
		if (++frame % 15 == 0) {
			for (auto& pt : g_patches) {
				if (pt.slab) continue;
				RE::TES::GetSingleton()->ForEachReferenceInRange(p, 4000.0f, [&](RE::TESObjectREFR* o) {
					auto* a = o ? o->As<RE::Actor>() : nullptr;
					if (a && a != p && !a->IsDead() && a->GetPosition().GetDistance(pt.at) < pt.r && a->IsMoving()) {
						auto& last = g_slipped[a->GetFormID()];
						if (now - last > std::chrono::seconds(3)) {
							last = now;
							a->SetGraphVariableFloat("staggerDirection", 0.5f);
							a->SetGraphVariableFloat("staggerMagnitude", 1.0f);
							a->NotifyAnimationGraph("staggerStart");
						}
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
		}
		for (auto& pt : g_patches) {
			if (!pt.slab) continue;
			auto pp = p->GetPosition();
			// The floe has its own collision; this only catches a player sinking through it (scaled collision).
			if (std::hypot(pp.x - pt.at.x, pp.y - pt.at.y) < pt.r * 0.9f && pp.z < pt.top - 4.0f && pp.z > pt.top - 120.0f) {
				pp.z = pt.top;  // stand on the slab
				p->SetPosition(pp, true);
			}
		}
		// Catch Arrows / Sanctuary: arrows coming at you stop and drop (Catch costs mana per arrow)
		if (!g_catch.Active() && !g_sanctuary.Active()) g_caught.clear();
		if (g_catch.Active() || g_sanctuary.Active()) {
			const auto* cd = DefById("CatchArrows");
			const float r = cd ? cd->N("radius", 0, 260.0f) : 260.0f;
			RE::TES::GetSingleton()->ForEachReferenceInRange(p, r, [&](RE::TESObjectREFR* o) {
				auto* pr = o ? o->As<RE::Projectile>() : nullptr;
				if (!pr) return RE::BSContainer::ForEachResult::kContinue;
				auto& rt = pr->GetProjectileRuntimeData();
				auto  sh = rt.shooter.get();
				if (!sh || sh.get() == p || rt.flags.any(RE::Projectile::Flags::kDestroyed)) return RE::BSContainer::ForEachResult::kContinue;
				// only something in flight and coming this way (stuck arrows are projectiles too), each one once
				auto       to = p->GetPosition() - pr->GetPosition();
				const auto& v = rt.linearVelocity;
				if (v.Length() < 300.0f || v.x * to.x + v.y * to.y + v.z * to.z <= 0.0f || !g_caught.insert(pr->GetFormID()).second) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const bool arrow = rt.ammoSource != nullptr;
				if (!arrow && !g_sanctuary.Active()) {
					g_caught.erase(pr->GetFormID());
					return RE::BSContainer::ForEachResult::kContinue;
				}
				if (g_catch.Active() && arrow && !g_sanctuary.Active()) {
					const float cost = (cd ? cd->N("percatch", 0, 2.0f) : 2.0f) * Settings::GetCharacter().magickaScale;
					auto*       avo = p->AsActorValueOwner();
					if (avo->GetActorValue(RE::ActorValue::kMagicka) < cost) return RE::BSContainer::ForEachResult::kContinue;
					avo->DamageActorValue(RE::ActorValue::kMagicka, cost);
				}
				const auto rank = SchoolOfPlayer(4).rank;
				if (g_catch.Active() && arrow && rank >= 3) {
					rt.linearVelocity = rt.linearVelocity * -1.0f;  // Grandmaster: back at the shooter
					rt.shooter = static_cast<RE::TESObjectREFR*>(p)->GetHandle();
				} else {
					rt.linearVelocity = { 0, 0, -50.0f };  // stops in the air and drops
					rt.flags.set(RE::Projectile::Flags::kDestroyAfterHit);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		// Rock Blast / Ice Blast: find the missile, follow it, burst where it ends
		for (auto it = g_watch.begin(); it != g_watch.end();) {
			auto& w = *it;
			if (!w.found) {
				if (now > w.findBy) {
					auto* best = NewestProjectile(g_defs[static_cast<size_t>(w.def)].spell);
					if (best) {
						w.found = true;
						w.proj = best->GetHandle();
						w.last = best->GetPosition();
					} else {
						// no missile seen (cast at a wall point-blank): burst where the aim meets the world
						const auto a = Ray(4000.0f);
						w.last = a.hit ? a.p : EyePos() + EyeDir() * 600.0f;
						Burst(w);
						it = g_watch.erase(it);
						continue;
					}
				}
				++it;
				continue;
			}
			auto pr = w.proj.get();
			auto* proj = pr ? pr->As<RE::Projectile>() : nullptr;
			const bool gone = !proj || proj->IsDisabled() || proj->GetProjectileRuntimeData().flags.any(RE::Projectile::Flags::kDestroyed) || now > w.until;
			if (gone) {
				Burst(w);
				it = g_watch.erase(it);
				continue;
			}
			w.last = proj->GetPosition();
			++it;
		}
		// Water Walk: 1 spell point every 20 game minutes while you stand on water (none at Grandmaster)
		if (const auto* ww = DefById("WaterWalk"); ww && ww->spell && !ww->spell->effects.empty() && ww->spell->effects[0] && ww->spell->effects[0]->baseEffect) {
			static float acc = 0.0f;
			static auto  lastTick = now;
			const float  dt = std::chrono::duration<float>(now - lastTick).count();
			lastTick = now;
			auto* mt = p->AsMagicTarget();
			const auto pos = p->GetPosition();
			const auto w = WaterAt(pos, 40.0f);
			if (mt && mt->HasMagicEffect(ww->spell->effects[0]->baseEffect) && w && std::fabs(pos.z - *w) < 40.0f && SchoolOfPlayer(ww->school).rank < 3) {
				acc += (std::min)(dt, 0.5f);
				const float every = GameMinutesToSeconds(ww->N("drainminutes", 0, 20.0f));
				if (every > 0.0f && acc >= every) {
					acc -= every;
					p->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kMagicka, Settings::GetCharacter().magickaScale);
				}
			}
		}
		// the scroll group closes by itself
		if (g_groupSlot >= 0 && !g_groupOpen.Active()) g_groupSlot = -1;
		// Fire Bolt / Fireball: steer the player's newest bolt toward the crosshair while the button is held
		if (g_steerPending && now >= g_steerAt) {
			g_steerPending = false;
			SteerNewest();
		}
		// (Skyrim fires on release, so the button is up while the bolt flies: a steerable bolt follows the aim
		// for its flight, up to 3 s, instead of "while held". Casting again lets the old one fly straight.)
		if (g_castHeld && g_steer.size() > 1) g_steer.erase(g_steer.begin(), g_steer.end() - 1);
		if (g_steer.empty() == false) {
			const auto dir = EyeDir();
			for (auto it = g_steer.begin(); it != g_steer.end();) {
				auto pr = it->proj.get();
				auto* proj = pr ? pr->As<RE::Projectile>() : nullptr;
				if (!proj || now >= it->until) {
					it = g_steer.erase(it);
					continue;
				}
				// toward the point on the crosshair line a little past the bolt, turning at most ~6 degrees a frame
				auto&       rt = proj->GetProjectileRuntimeData();
				const float speed = rt.linearVelocity.Length();
				const auto  eye = EyePos();
				const auto  pos = proj->GetPosition();
				auto        want = (eye + dir * (pos.GetDistance(eye) + 300.0f)) - pos;
				want.Unitize();
				auto cur = rt.linearVelocity;
				cur.Unitize();
				auto blend = cur * 0.9f + want * 0.1f;
				blend.Unitize();
				rt.linearVelocity = blend * speed;
				++it;
			}
		}
		// Feather Fall: the fall-damage module asks FeatherFall() (below)
	}

	// ---- co-save ----
	bool OwnsRecord(std::uint32_t a_type) { return a_type == kRecord; }
	void Save(SKSE::SerializationInterface* a_s)
	{
		if (!g_ready || !a_s->OpenRecord(kRecord, kVersion)) return;
		auto wstr = [&](const std::string& s) {
			const auto n = static_cast<std::uint16_t>(s.size());
			a_s->WriteRecordData(n);
			a_s->WriteRecordData(s.data(), n);
		};
		a_s->WriteRecordData(static_cast<std::uint32_t>(g_books.size()));
		for (auto& b : g_books) {
			a_s->WriteRecordData(b.base);
			a_s->WriteRecordData(b.uid);
			a_s->WriteRecordData(static_cast<std::uint16_t>(b.pages.size()));
			for (auto& pg : b.pages) wstr(pg);
			a_s->WriteRecordData(static_cast<std::uint16_t>(b.active.size()));
			for (int i : b.active) a_s->WriteRecordData(static_cast<std::int16_t>(i));
		}
		a_s->WriteRecordData(g_wornBase);
		a_s->WriteRecordData(g_wornUid);
		a_s->WriteRecordData(static_cast<std::int32_t>(g_slot));
	}
	void BeginLoad() { Revert(); }
	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t, std::uint32_t a_version, std::uint32_t)
	{
		if (a_version != kVersion) return;
		auto rstr = [&]() {
			std::uint16_t n = 0;
			a_s->ReadRecordData(n);
			std::string s(n, '\0');
			if (n) a_s->ReadRecordData(s.data(), n);
			return s;
		};
		std::uint32_t nb = 0;
		a_s->ReadRecordData(nb);
		for (std::uint32_t i = 0; i < nb && i < 4096; ++i) {
			Book b;
			RE::FormID base = 0;
			a_s->ReadRecordData(base);
			a_s->ResolveFormID(base, b.base);
			a_s->ReadRecordData(b.uid);
			std::uint16_t np = 0;
			a_s->ReadRecordData(np);
			for (int k = 0; k < np; ++k) b.pages.push_back(rstr());
			std::uint16_t na = 0;
			a_s->ReadRecordData(na);
			for (int k = 0; k < na; ++k) {
				std::int16_t v = 0;
				a_s->ReadRecordData(v);
				b.active.push_back(v);
			}
			g_books.push_back(std::move(b));
		}
		RE::FormID wb = 0;
		a_s->ReadRecordData(wb);
		a_s->ResolveFormID(wb, g_wornBase);
		a_s->ReadRecordData(g_wornUid);
		std::int32_t slot = 0;
		a_s->ReadRecordData(slot);
		g_slot = slot;
	}
	void EndLoad()
	{
		g_equipWanted = true;
		g_dirty = true;
	}
	void Revert()
	{
		g_books.clear();
		g_wornBase = 0;
		g_wornUid = 0;
		g_viewBase = 0;
		g_viewUid = 0;
		g_slot = 0;
		g_scrollSpell = 0;
		g_watch.clear();
		g_patches.clear();  // the placed ice is not saved (PlaceObjectAtMe without persist)
		g_slipped.clear();
		g_raised.clear();
		g_slowed.clear();
		g_shrunk.clear();
		g_groupSlot = -1;
		g_bookUp = false;
	}

	// ---- watchdog ----
	std::string Validate()
	{
		// M0: every spell the file names is in the plugin
		if (g_pluginLoaded && (!g_ready || g_skipped > 0)) return std::format("M0 {} of the spells file's spells are missing from the plugin; ", g_skipped);
		if (!g_ready) return "";
		std::string out;
		for (auto& b : g_books) {
			if (static_cast<int>(b.pages.size()) > Capacity(b.base) + g_extraExpert) out += std::format("M1 book {:X}:{} holds {} pages; ", b.base, b.uid, b.pages.size());
			for (auto& pg : b.pages) if (!pg.empty() && !DefById(pg)) out += std::format("M1 unknown page '{}'; ", pg);
		}
		if (g_wornBase && !ListOf(g_wornBase, g_wornUid)) out += std::format("B1 the worn book {:08X}:{} is not in the pack; ", g_wornBase, g_wornUid);
		if (auto* b = Worn()) {
			std::set<int> seen;
			for (int i : b->active) {
				const auto* d = i >= 0 && i < static_cast<int>(b->pages.size()) ? DefById(b->pages[static_cast<size_t>(i)]) : nullptr;
				if (!d || !CanCast(*d) || !seen.insert(i).second) out += std::format("M2 active page {} not castable or repeated; ", i);
			}
		}
		if (auto* p = Player(); p && !g_equipWanted) {
			auto*       held = p->GetEquippedObject(true);
			const auto* d = CurrentDef();
			if (d && d->id != "Fly" && held != d->spell) out += "M3 the left hand does not hold the active page; ";
			if (!d && IsOurSpell(held)) out += "M3 the left hand holds a page that is not active; ";
			if (Char::Created() && p->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kMagickaRate) > 0.0f) out += "M4 magicka regenerates; ";
		}
		return out;
	}

	std::string TestBindAndCast()
	{
		if (!g_ready) {
			// Loaded but empty is a failure, never a skip (build 67 passed its self-test with no spells at all).
			return g_pluginLoaded ? "Ashan_Magic.esp is loaded but no spell was found (the 'magic:' lines in the log say why)"
			                      : "skipped (Ashan_Magic.esp is not in the load order)";
		}
		// Mechanics only: the self-test's character is a Warrior, so the skill rules are set aside for this step
		// (they have their own checks: CanCast and Sanitize run the same code in play).
		auto*       p = Player();
		const auto* heal = DefById("Heal");
		RE::TESBoundObject* book = nullptr;
		for (auto& [f, c] : g_bookCap) {
			if (c == 6) book = RE::TESForm::LookupByID<RE::TESBoundObject>(f);
		}
		if (!heal || !book) return "no Heal page or no Apprentice book in the plugin";
		const auto savedBooks = g_books;
		const auto savedBase = g_wornBase;
		const auto savedUid = g_wornUid;
		const int  savedSlot = g_slot;
		g_testBypass = true;
		std::string err;
		p->AddObjectToContainer(book, nullptr, 1, nullptr);
		p->AddObjectToContainer(heal->scroll, nullptr, 1, nullptr);
		Command({ "mag", "wear", std::format("{:08X}", book->GetFormID()), "0" });
		auto* b = Worn();
		RE::TESBoundObject* got = nullptr;
		if (!b) err = "the book was not worn";
		else if (!ListOf(b->base, b->uid, &got)) err = "the worn book has no identity in the inventory";
		if (err.empty()) {
			Command({ "mag", "bind", std::format("{:08X}", heal->scroll->GetFormID()), "0" });
			if (Worn()->pages[0] != "Heal") err = "the Heal scroll was not bound";
			else if (CountOf(heal->scroll) != 0) err = "the scroll was copied, not moved";
		}
		if (err.empty()) {
			Command({ "mag", "active", "0" });
			if (Worn()->active.empty()) err = "the Heal page did not become active";
		}
		if (err.empty()) {
			Equip();
			if (p->GetEquippedObject(true) != heal->spell) err = "the left hand does not hold Heal";
		}
		if (err.empty()) {
			Command({ "mag", "unbind", "0" });
			if (CountOf(heal->scroll) != 1) err = "unbinding did not give the scroll back";
		}
		// clean up: the scroll, the book (whatever identity it got), the hand, the records
		Command({ "mag", "unwear" });
		Equip();
		if (const int n = CountOf(heal->scroll); n > 0) p->RemoveItem(heal->scroll, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		{
			auto inv = p->GetInventory();
			if (auto it = inv.find(book); it != inv.end() && it->second.first > 0) {
				RE::ExtraDataList* x = nullptr;
				if (b && it->second.second && it->second.second->extraLists) {
					for (auto* l : *it->second.second->extraLists) {
						if (l && BookId(l) == b->uid) x = l;
					}
				}
				p->RemoveItem(book, 1, RE::ITEM_REMOVE_REASON::kRemove, x, nullptr);
			}
		}
		g_testBypass = false;
		g_books = savedBooks;
		g_wornBase = savedBase;
		g_wornUid = savedUid;
		g_slot = savedSlot;
		g_equipWanted = true;
		g_dirty = true;
		return err;
	}

	// Feather Fall for the fall-damage module
	bool FeatherFall() { return g_featherFall.Active(); }
	// The belt group (Inventory calls this with the scroll ids in a slot, on its key)
	void SetGroup(int a_slot, const std::vector<std::string>& a_ids)
	{
		if (a_ids.empty()) {
			g_groupSlot = -1;
			return;
		}
		if (g_groupSlot == a_slot && g_groupOpen.Active()) {
			g_groupIdx = (g_groupIdx + 1) % static_cast<int>(a_ids.size());  // pressed again: next scroll
		} else {
			g_groupSlot = a_slot;
			g_groupIdx = 0;
		}
		g_groupKeys = a_ids;
		g_groupOpen.For(g_groupSecs);
		RE::PlaySound("UIMenuFocus");
	}
	std::string ScrollIdOf(const RE::TESBoundObject* a_obj)
	{
		if (!a_obj) return "";
		const auto it = g_byScroll.find(a_obj->GetFormID());
		return it == g_byScroll.end() ? "" : g_defs[static_cast<size_t>(it->second)].id;
	}
	void CastHeld(bool a_down) { g_castHeld = a_down; }

	namespace
	{
		RE::Projectile* NewestProjectile(const RE::MagicItem* a_spell)
		{
			auto*           p = Player();
			RE::Projectile* best = nullptr;
			float           life = 1e9f;
			RE::TES::GetSingleton()->ForEachReferenceInRange(p, 3000.0f, [&](RE::TESObjectREFR* o) {
				auto* pr = o ? o->As<RE::Projectile>() : nullptr;
				if (pr) {
					auto& rt = pr->GetProjectileRuntimeData();
					auto  sh = rt.shooter.get();
					const bool ours = a_spell ? rt.spell == a_spell : (rt.spell && IsOurSpell(rt.spell));
					if (sh && sh.get() == p && ours && rt.livingTime < life) {
						best = pr;
						life = rt.livingTime;
					}
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return best;
		}
		void SteerNewest()
		{
			// a moment after a steerable cast: the bolt just shot follows the aim
			if (auto* best = NewestProjectile(nullptr)) g_steer.push_back({ best->GetHandle(), Clock::now() + std::chrono::seconds(3) });
		}
	}
}
