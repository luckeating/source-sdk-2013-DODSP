#include "Character.h"

#include "ItemRules.h"
#include "Overlay.h"
#include "Settings.h"

#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

namespace Ashan::Char
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// ---- the model's fixed parts ---------------------------------------------------------------------------------
		enum Attr
		{
			kMight,
			kIntellect,
			kPersonality,
			kEndurance,
			kAccuracy,
			kSpeed,
			kLuck,
			kAttrCount
		};
		constexpr const char* kAttrId[kAttrCount] = { "might", "intellect", "personality", "endurance", "accuracy", "speed", "luck" };
		constexpr const char* kAttrName[kAttrCount] = { "Might", "Intellect", "Personality", "Endurance", "Accuracy", "Speed", "Luck" };
		// Might and Magic VII's human: starting value, lowest and highest at creation.
		constexpr int kStart[kAttrCount] = { 11, 11, 11, 9, 11, 11, 9 };
		constexpr int kMin[kAttrCount] = { 9, 9, 9, 7, 9, 9, 7 };
		constexpr int kMax[kAttrCount] = { 25, 25, 25, 25, 25, 25, 25 };

		// Might and Magic VI-VIII's attribute bonus: the highest step the value reaches (GrayFace's mechanics notes).
		int Bonus(int a_v)
		{
			static constexpr std::pair<int, int> steps[] = { { 500, 30 }, { 400, 25 }, { 350, 20 }, { 300, 19 }, { 275, 18 }, { 250, 17 },
				{ 225, 16 }, { 200, 15 }, { 175, 14 }, { 150, 13 }, { 125, 12 }, { 100, 11 }, { 75, 10 }, { 50, 9 }, { 40, 8 }, { 35, 7 },
				{ 30, 6 }, { 25, 5 }, { 21, 4 }, { 19, 3 }, { 17, 2 }, { 15, 1 }, { 13, 0 }, { 11, -1 }, { 9, -2 }, { 7, -3 }, { 5, -4 },
				{ 3, -5 } };
			for (const auto& [at, b] : steps) {
				if (a_v >= at) {
					return b;
				}
			}
			return -6;
		}

		enum Group
		{
			kWeapons,
			kArmour,
			kMagic,
			kOther
		};
		constexpr const char* kGroupId[4] = { "weapons", "armour", "magic", "other" };

		enum Skill
		{
			kSword, kAxe, kMace, kDagger, kSpear, kStaff, kBow, kCrossbow, kUnarmed, kArmsmaster,
			kLeather, kChain, kPlate, kShield, kDodging,
			kFire, kWater, kEarth, kAir, kPrime, kLight, kDark, kMeditation, kScholarship,
			kPerception, kDisarm, kLockpicking, kStealth, kStealing, kMerchant, kSmithing, kAlchemy, kIdItem, kIdMonster, kBodyBuilding,
			kLearning, kAthletics,
			kSkillCount
		};

		// Rank effects are Might and Magic VII's (Might and Magic Wiki, each skill's page). "live" says whether this
		// build already plays the effect; the others wait for the system they need (combat, spells, traps, affixes)
		// and the page shows them as "later".
		struct SkillDef
		{
			const char* id;
			const char* name;
			Group       group;
			Attr        attr;
			const char* icon;  // art/skills/<icon>_on.png and _off.png; null = a lettered socket
			const char* eff[4];
			bool        live[4];
		};
		// clang-format off
		constexpr SkillDef kSkills[kSkillCount] = {
			{ "sword", "Sword", kWeapons, kMight, "sword", { "+1 attack per skill point", "Faster recovery per skill point", "A sword in the off hand", "+1 armour per skill point" }, { true, true, true, true } },
			{ "axe", "Axe", kWeapons, kMight, nullptr, { "+1 attack per skill point", "Faster recovery per skill point", "+1 damage per skill point", "Chance per skill point to halve the target's armour" }, { true, true, true, false } },
			{ "mace", "Mace", kWeapons, kMight, nullptr, { "+1 attack per skill point", "+1 damage per skill point", "+1% chance to stun per skill point", "+1% chance to paralyse per skill point" }, { true, true, false, false } },
			{ "dagger", "Dagger", kWeapons, kAccuracy, nullptr, { "+1 attack per skill point", "A dagger in the off hand", "+1% chance of triple damage per skill point", "+1 damage per skill point" }, { true, true, false, true } },
			{ "spear", "Spear", kWeapons, kMight, nullptr, { "+1 attack per skill point", "+1 damage per skill point", "A spear in one hand", "+1 armour per skill point" }, { false, false, false, false } },
			{ "staff", "Staff", kWeapons, kMight, nullptr, { "+1 attack per skill point", "+1 armour per skill point", "+1% chance to stun per skill point", "A staff fights with the Unarmed skill" }, { false, false, false, false } },
			{ "bow", "Bow", kWeapons, kAccuracy, "bow", { "+1 attack per skill point", "Faster recovery", "Two arrows a shot", "+1 damage per skill point" }, { true, true, false, true } },
			{ "crossbow", "Crossbow", kWeapons, kAccuracy, "crosshair", { "+1 attack per skill point", "Faster reload per skill point", "+1 damage per skill point", "Bolts pierce armour" }, { true, true, true, false } },
			{ "unarmed", "Unarmed", kWeapons, kSpeed, "arm", { "+1 attack per skill point", "+1 damage per skill point", "+1 attack and damage per skill point", "+1% chance to evade per skill point" }, { true, true, true, false } },
			{ "armsmaster", "Armsmaster", kWeapons, kMight, "crossed", { "Faster recovery with every melee weapon", "+1 attack per skill point, every melee weapon", "+1 damage per skill point, every melee weapon", "Doubles all of it" }, { true, true, true, true } },
			{ "leather", "Leather", kArmour, kSpeed, nullptr, { "+1 armour per skill point", "No recovery penalty", "+1 armour per skill point", "+1% elemental resistance per skill point" }, { true, false, true, true } },
			{ "chain", "Chain", kArmour, kEndurance, nullptr, { "+1 armour per skill point", "Recovery penalty halved", "No recovery penalty", "Take two-thirds of physical damage" }, { true, false, false, false } },
			{ "plate", "Plate", kArmour, kEndurance, nullptr, { "+1 armour per skill point", "Recovery penalty halved", "Take half of physical damage", "No recovery penalty" }, { true, false, false, false } },
			{ "shield", "Shield", kArmour, kEndurance, "stoneshield", { "+1 armour per skill point", "No recovery penalty", "+1 armour per skill point", "A constant Shield spell" }, { true, false, true, false } },
			{ "dodging", "Dodging", kArmour, kSpeed, "figure", { "+1 armour per skill point, unarmoured", "+1 armour per skill point, unarmoured", "+1 armour per skill point, unarmoured", "Dodging works in leather" }, { true, true, true, true } },
			{ "fire", "Fire Magic", kMagic, kIntellect, "burst", { "Normal fire spells", "Expert fire spells", "Master fire spells", "Grandmaster fire spells" }, { false, false, false, false } },
			{ "water", "Water Magic", kMagic, kIntellect, "shard", { "Normal water spells", "Expert water spells", "Master water spells", "Grandmaster water spells" }, { false, false, false, false } },
			{ "earth", "Earth Magic", kMagic, kIntellect, nullptr, { "Normal earth spells", "Expert earth spells", "Master earth spells", "Grandmaster earth spells" }, { false, false, false, false } },
			{ "air", "Air Magic", kMagic, kIntellect, "lightning", { "Normal air spells", "Expert air spells", "Master air spells", "Grandmaster air spells" }, { false, false, false, false } },
			{ "prime", "Prime Magic", kMagic, kIntellect, "hand", { "Normal prime spells", "Expert prime spells", "Master prime spells", "Grandmaster prime spells" }, { false, false, false, false } },
			{ "light", "Light Magic", kMagic, kPersonality, "glowheart", { "Normal light spells", "Expert light spells", "Master light spells", "Grandmaster light spells" }, { false, false, false, false } },
			{ "dark", "Dark Magic", kMagic, kPersonality, "face", { "Normal dark spells", "Expert dark spells", "Master dark spells", "Grandmaster dark spells" }, { false, false, false, false } },
			{ "meditation", "Meditation", kMagic, kPersonality, "crystalcross", { "+mana per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "scholarship", "Scholarship", kMagic, kIntellect, nullptr, { "Bind scrolls into a book", "More pages per book", "One more active page", "Cast from a loose scroll without burning it" }, { false, false, false, false } },
			{ "perception", "Perception", kOther, kAccuracy, "eye", { "Chance per skill point to notice traps and treasure", "Double the effect", "Triple the effect", "Always notice" }, { false, false, false, false } },
			{ "disarm", "Disarm Trap", kOther, kSpeed, "chest", { "Chance per skill point to disarm traps", "Double the effect", "Triple the effect", "Always disarm" }, { false, false, false, false } },
			{ "lockpicking", "Lockpicking", kOther, kAccuracy, "eyekey", { "Easier locks per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "stealth", "Stealth", kOther, kSpeed, nullptr, { "Quieter per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "stealing", "Stealing", kOther, kSpeed, nullptr, { "Chance per skill point to steal", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "merchant", "Merchant", kOther, kPersonality, nullptr, { "Better prices per skill point", "Double the effect", "Triple the effect", "Buy and sell at true value" }, { true, true, true, true } },
			{ "smithing", "Smithing", kOther, kMight, nullptr, { "Repair and improve gear, per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "alchemy", "Alchemy", kOther, kIntellect, nullptr, { "Simple potions to complex ones", "Complex to compound", "Compound to white", "White to black" }, { true, true, true, true } },
			{ "identifyitem", "Identify Item", kOther, kIntellect, "crystal", { "Identify items, per skill point", "Double the effect", "Triple the effect", "Always identify" }, { false, false, false, false } },
			{ "identifymonster", "Identify Monster", kOther, kIntellect, "eye2", { "See a creature's health", "See its level", "See its spells", "See its resistances" }, { true, true, false, true } },
			{ "bodybuilding", "Body Building", kOther, kEndurance, "heart", { "+health per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
			{ "learning", "Learning", kOther, kIntellect, nullptr, { "+1% experience per skill point", "+2% per skill point", "+3% per skill point", "+5% per skill point" }, { true, true, true, true } },
			{ "athletics", "Athletics", kOther, kSpeed, "boot", { "+stamina per skill point", "Double the effect", "Triple the effect", "Five times the effect" }, { true, true, true, true } },
		};
		// clang-format on
		// What each skill is, in a line (the skill card). Same order as kSkills.
		constexpr const char* kSkillDesc[kSkillCount] = {
			"Long blades, one hand or two. The weapon of knights.",
			"Axes of every size, from the woodsman's hatchet to the battleaxe.",
			"Maces, clubs and warhammers: blunt weight that cares little for armour.",
			"Short blades. Quick, quiet, and the only weapon a novice may carry in the off hand.",
			"Spears and polearms: reach that keeps an enemy at a distance. (No spears in the game yet.)",
			"The fighting staff, a traveller's weapon and a wizard's last defence.",
			"Bows. The longest reach of any weapon.",
			"Crossbows: slower to load than a bow, harder to resist.",
			"Fists, feet and elbows, trained until they are weapons.",
			"Mastery of melee itself: every hand-held weapon becomes quicker and deadlier.",
			"Leather and hide armour, and the art of moving freely in it.",
			"Chain and scale mail: the soldier's armour.",
			"Plate armour: the heaviest protection there is, for those trained to bear it.",
			"Shields, from bucklers to tower shields.",
			"Not being where the blow lands. Works without armour; at Grandmaster, in leather too.",
			"Fire magic: destruction, heat and light. Spells arrive with the magic rework.",
			"Water magic: ice, healing waters and the tides. Spells arrive with the magic rework.",
			"Earth magic: stone, strength and slowing. Spells arrive with the magic rework.",
			"Air magic: lightning, wind and flight. Spells arrive with the magic rework.",
			"Prime magic: the raw stuff of spells, dispelling and shaping. Spells arrive with the magic rework.",
			"Light magic: healing, blessing and protection. Spells arrive with the magic rework.",
			"Dark magic: curses, fear and the drain of life. Spells arrive with the magic rework.",
			"Calm, practised breathing that deepens your well of mana.",
			"The study of written magic: copying scrolls into books and reading them aloud.",
			"An eye for what others miss: traps, hidden doors and treasure.",
			"Finding and disarming the traps that guard chests and doors.",
			"Opening locks without the key.",
			"Moving unseen and unheard.",
			"Taking what is not yours without being noticed.",
			"Haggling. Better prices when buying and selling.",
			"Working metal: repairing and improving weapons and armour.",
			"Brewing potions from herbs and reagents.",
			"Knowing what an item is, and what it can do, without paying a sage.",
			"Knowing an enemy at a glance: its health, its level, its weaknesses.",
			"Hard training that toughens the body. More health.",
			"A quick mind that learns from everything. More experience from all sources.",
			"Running, climbing and swimming. More stamina.",
		};
		constexpr const char* kRankName[4] = { "Normal", "Expert", "Master", "Grandmaster" };
		constexpr int         kRankNeeds[4] = { 1, 4, 7, 10 };  // skill value a rank needs (C4)
		constexpr int         kRankMult[4] = { 1, 2, 3, 5 };    // "double / triple / five times the effect"

		int SkillIndex(std::string_view a_id)
		{
			for (int i = 0; i < kSkillCount; ++i) {
				if (a_id == kSkills[i].id) {
					return i;
				}
			}
			return -1;
		}

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}
		std::string Trim(std::string a_text)
		{
			const auto first = a_text.find_first_not_of(" \t\r\n");
			if (first == std::string::npos) {
				return {};
			}
			const auto last = a_text.find_last_not_of(" \t\r\n");
			return a_text.substr(first, last - first + 1);
		}
		std::vector<std::string> SplitList(const std::string& a_s, char a_sep = ',')
		{
			std::vector<std::string> out;
			size_t                   start = 0;
			while (start <= a_s.size()) {
				const auto p = a_s.find(a_sep, start);
				auto       t = Trim(a_s.substr(start, p == std::string::npos ? std::string::npos : p - start));
				if (!t.empty()) {
					out.push_back(t);
				}
				if (p == std::string::npos) {
					break;
				}
				start = p + 1;
			}
			return out;
		}
		int RankFromWord(std::string a_w)
		{
			a_w = Lower(Trim(a_w));
			if (a_w == "n" || a_w == "normal") return 0;
			if (a_w == "e" || a_w == "expert") return 1;
			if (a_w == "m" || a_w == "master") return 2;
			if (a_w == "g" || a_w == "gm" || a_w == "grandmaster") return 3;
			return -1;
		}

		// ---- data files ------------------------------------------------------------------------------------------------
		enum class ManaStat
		{
			kNone,
			kIntellect,
			kPersonality,
			kBoth
		};
		struct ClassDef
		{
			std::string                  id, name, desc, epithet, emblem;  // emblem: a skill icon name (art/skills)
			std::vector<std::string>     lineup;  // the creation screen's heroes, front first (art/classes/<Class>/<file>)
			int                          hp0{ 30 }, hpLvl{ 4 }, sp0{ 0 }, spLvl{ 0 };
			ManaStat                     manaStat{ ManaStat::kNone };
			std::array<int, kSkillCount> ceiling{};  // -1 none .. 3 Grandmaster
			std::vector<int>             start;      // the class's two default skills
		};
		std::vector<ClassDef> g_classes;

		struct Hall
		{
			std::string                  id, name, cell;  // cell: editor id or name, lower case ("" = not by cell)
			RE::FormID                   ref{ 0 };         // or a reference (a marker, an NPC) and a radius
			float                        radius{ 600.0f };
			int                          trainsTo{ 0 };
			std::array<int, kSkillCount> teach{};  // highest rank taught, -1 none
			bool                         free{ false };  // Free = 1: teaches and trains for nothing (test halls)
		};
		std::vector<Hall> g_halls;

		const ClassDef* FindClass(std::string_view a_id)
		{
			for (const auto& c : g_classes) {
				if (c.id == a_id) {
					return &c;
				}
			}
			return nullptr;
		}

		// INI-style reader shared by both files: [Section] then Key = Value lines.
		std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> ReadSections(const char* a_path)
		{
			std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> out;
			std::ifstream                                                                          f(a_path);
			if (!f) {
				return out;
			}
			std::string line;
			while (std::getline(f, line)) {
				line = Trim(line.substr(0, line.find_first_of(";#")));
				if (line.empty()) {
					continue;
				}
				if (line.front() == '[' && line.back() == ']') {
					out.push_back({ Trim(line.substr(1, line.size() - 2)), {} });
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos || out.empty()) {
					continue;
				}
				out.back().second.push_back({ Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)) });
			}
			return out;
		}

		std::pair<int, int> TwoInts(const std::string& a_v)
		{
			const auto p = SplitList(a_v);
			std::pair<int, int> r{ 0, 0 };
			try {
				if (!p.empty()) r.first = std::stoi(p[0]);
				if (p.size() > 1) r.second = std::stoi(p[1]);
			} catch (...) {
			}
			return r;
		}

		void ReadClasses()
		{
			g_classes.clear();
			constexpr auto path = "Data/SKSE/Plugins/AshanCore_Classes.ini";
			for (auto& [sec, kv] : ReadSections(path)) {
				ClassDef c;
				c.id = Lower(sec);
				c.name = sec;
				c.ceiling.fill(-1);
				for (auto& [k, v] : kv) {
					const auto key = Lower(k);
					if (key == "name") {
						c.name = v;
					} else if (key == "description") {
						c.desc = v;
					} else if (key == "epithet") {
						c.epithet = v;
					} else if (key == "emblem") {
						c.emblem = v;
					} else if (key == "lineup") {
						c.lineup = SplitList(v);
					} else if (key == "health") {
						std::tie(c.hp0, c.hpLvl) = TwoInts(v);
					} else if (key == "mana") {
						const auto p = SplitList(v);
						std::tie(c.sp0, c.spLvl) = TwoInts(v);
						const auto st = p.size() > 2 ? Lower(p[2]) : std::string("none");
						c.manaStat = st == "intellect" ? ManaStat::kIntellect : st == "personality" ? ManaStat::kPersonality : st == "both" ? ManaStat::kBoth : ManaStat::kNone;
					} else if (key == "start") {
						for (const auto& s : SplitList(v)) {
							if (const int i = SkillIndex(Lower(s)); i >= 0) {
								c.start.push_back(i);
							} else {
								SKSE::log::info("character: [{}] Start: no skill '{}'", sec, s);
							}
						}
					} else if (const int i = SkillIndex(key); i >= 0) {
						c.ceiling[i] = RankFromWord(v);
					} else {
						SKSE::log::info("character: [{}] unknown key '{}'", sec, k);
					}
				}
				for (const int s : c.start) {
					if (c.ceiling[s] < 0) {
						c.ceiling[s] = 0;  // a starting skill is always learnable
					}
				}
				g_classes.push_back(std::move(c));
			}
			SKSE::log::info("character: {} classes from {}", g_classes.size(), path);
		}

		void ReadHalls()
		{
			g_halls.clear();
			constexpr auto path = "Data/SKSE/Plugins/AshanCore_Trainers.ini";
			for (auto& [sec, kv] : ReadSections(path)) {
				Hall h;
				h.id = sec;
				h.name = sec;
				h.teach.fill(-1);
				for (auto& [k, v] : kv) {
					const auto key = Lower(k);
					if (key == "name") {
						h.name = v;
					} else if (key == "cell") {
						h.cell = Lower(v);
					} else if (key == "ref") {
						// Plugin.esp|0x123456 (the id as the plugin's own, without the load-order byte)
						const auto bar = v.find('|');
						if (bar != std::string::npos) {
							try {
								const auto local = static_cast<RE::FormID>(std::stoul(Trim(v.substr(bar + 1)), nullptr, 16));
								if (auto* dh = RE::TESDataHandler::GetSingleton()) {
									if (auto* form = dh->LookupForm(local, Trim(v.substr(0, bar)))) {
										h.ref = form->GetFormID();
									}
								}
							} catch (...) {
							}
						}
						if (!h.ref) {
							SKSE::log::info("character: hall [{}] Ref '{}' not found", sec, v);
						}
					} else if (key == "radius") {
						try {
							h.radius = std::stof(v);
						} catch (...) {
						}
					} else if (key == "free") {
						h.free = v == "1" || Lower(v) == "true" || Lower(v) == "yes";
					} else if (key == "trainsto") {
						try {
							h.trainsTo = std::stoi(v);
						} catch (...) {
						}
					} else if (key == "teaches") {
						for (const auto& item : SplitList(v)) {
							const auto colon = item.find(':');
							if (colon == std::string::npos) {
								continue;
							}
							const auto what = Lower(Trim(item.substr(0, colon)));
							const int  r = RankFromWord(item.substr(colon + 1));
							for (int i = 0; i < kSkillCount; ++i) {
								if (what == "all" || what == kGroupId[kSkills[i].group] || what == kSkills[i].id) {
									h.teach[i] = (std::max)(h.teach[i], r);
								}
							}
						}
					}
				}
				g_halls.push_back(std::move(h));
			}
			SKSE::log::info("character: {} training halls from {}", g_halls.size(), path);
		}

		// ---- the character -------------------------------------------------------------------------------------------
		struct State
		{
			bool                           created{ false };
			std::string                    cls;
			int                            level{ 1 };
			long long                      xp{ 0 };
			int                            bonusPoints{ 0 };  // points given by the world (quests, books), not by level
			std::array<int, kAttrCount>    attrBase{};        // as created
			std::array<int, kAttrCount>    attrWorld{};       // fountains, shrines, curses
			std::array<int, kSkillCount>   value{};           // 0 = not learned
			std::array<int, kSkillCount>   rank{};            // -1 none, 0..3
			std::set<RE::FormID>           questsPaid;        // finished quests already given experience
		};
		std::recursive_mutex g_lock;
		State                g_s;
		State                g_backup;  // the real character while the self-test plays one
		std::map<RE::ActorValue, float> g_avBackup;  // the player's values before the self-test (for a player with no character)
		std::uint16_t        g_levelBackup = 0;
		std::map<RE::ActorValue, float> g_backupAdded;  // the real character's shares while the test plays
		bool                 g_hasBackup = false;
		bool                 g_dirty = true;       // effects and page need refreshing
		bool                 g_defsSent = false;
		std::string          g_lastPush;
		std::string          g_lastResult;
		int                  g_hall = -1;          // the hall the player stands in
		Clock::time_point    g_lastApply{}, g_lastHall{}, g_lastCheck{};
		std::vector<std::pair<RE::FormID, int>> g_questChecks;  // quests whose stage moved: check for completion
		std::set<std::string>                    g_reported;    // invariant lines already logged

		void ResetState(State& a_s)
		{
			a_s = State{};
			a_s.rank.fill(-1);
			for (int i = 0; i < kAttrCount; ++i) {
				a_s.attrBase[i] = kStart[i];
			}
		}

		const ClassDef* Cls() { return FindClass(g_s.cls); }
		int             AttrValue(int a) { return g_s.attrBase[a] + g_s.attrWorld[a]; }
		int             AB(int a) { return Bonus(AttrValue(a)); }
		bool            Learned(int s) { return g_s.value[s] > 0; }
		int             V(int s) { return g_s.value[s]; }
		int             R(int s) { return g_s.rank[s]; }
		bool            RankAtLeast(int s, int r) { return Learned(s) && g_s.rank[s] >= r; }
		int             SkillPts(int s) { return Learned(s) ? g_s.value[s] * kRankMult[(std::max)(0, g_s.rank[s])] : 0; }

		long long TotalXP(int a_level) { return static_cast<long long>(a_level) * (a_level - 1) * 500; }  // GrayFace
		int       PointsAtLevel(int a_l) { return a_l <= 1 ? 0 : 5 + a_l / 10; }
		int       Earned()
		{
			int n = Settings::GetCharacter().startSkillPoints;
			for (int l = 2; l <= g_s.level; ++l) {
				n += PointsAtLevel(l);
			}
			return n;
		}
		int CostTo(int a_value) { return a_value <= 1 ? 0 : a_value * (a_value + 1) / 2 - 1; }  // raising n to n+1 costs n+1
		int Spent()
		{
			int n = 0;
			for (int i = 0; i < kSkillCount; ++i) {
				n += CostTo(g_s.value[i]);
			}
			return n;
		}
		int  Unspent() { return Earned() + g_s.bonusPoints - Spent(); }
		bool LevelReady() { return g_s.created && g_s.xp >= TotalXP(g_s.level + 1); }

		bool HallIsFree() { return g_hall >= 0 && g_hall < static_cast<int>(g_halls.size()) && g_halls[static_cast<size_t>(g_hall)].free; }
		int GoldFor(int a_rank)
		{
			if (HallIsFree()) {
				return 0;
			}
			const auto& c = Settings::GetCharacter();
			switch (a_rank) {
			case 0: return c.learnGold;
			case 1: return c.expertGold;
			case 2: return c.masterGold;
			default: return c.grandGold;
			}
		}

		void Notify(const std::string& a_text)
		{
			using func_t = void (*)(const char*, const char*, bool);
			static REL::Relocation<func_t> func{ REL::ID(52933) };
			func(a_text.c_str(), nullptr, true);
		}

		RE::TESBoundObject* Gold() { return RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F); }
		int                 GoldHeld()
		{
			auto* p = RE::PlayerCharacter::GetSingleton();
			return p ? p->GetGoldAmount() : 0;
		}
		bool Pay(int a_n)
		{
			auto* p = RE::PlayerCharacter::GetSingleton();
			auto* g = Gold();
			if (HallIsFree()) {
				return p != nullptr;
			}
			if (!p || !g || GoldHeld() < a_n) {
				return false;
			}
			if (a_n > 0) {
				p->RemoveItem(g, a_n, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			}
			return true;
		}

		// ---- Skyrim's skill experience off while a character exists ---------------------------------------------------
		constexpr RE::ActorValue kVanillaSkills[] = { RE::ActorValue::kOneHanded, RE::ActorValue::kTwoHanded, RE::ActorValue::kArchery,
			RE::ActorValue::kBlock, RE::ActorValue::kSmithing, RE::ActorValue::kHeavyArmor, RE::ActorValue::kLightArmor,
			RE::ActorValue::kPickpocket, RE::ActorValue::kLockpicking, RE::ActorValue::kSneak, RE::ActorValue::kAlchemy,
			RE::ActorValue::kSpeech, RE::ActorValue::kAlteration, RE::ActorValue::kConjuration, RE::ActorValue::kDestruction,
			RE::ActorValue::kIllusion, RE::ActorValue::kRestoration, RE::ActorValue::kEnchanting };
		std::map<RE::ActorValue, float> g_useMult;  // the game's own values, to give back
		bool                            g_xpOff = false;

		void SetSkillXPOff(bool a_off)
		{
			if (a_off == g_xpOff) {
				return;
			}
			for (const auto av : kVanillaSkills) {
				auto* info = RE::ActorValueList::GetActorValueInfo(av);
				if (!info || !info->skill) {
					continue;
				}
				if (a_off) {
					g_useMult[av] = info->skill->useMult;
					info->skill->useMult = 0.0f;
				} else if (const auto it = g_useMult.find(av); it != g_useMult.end()) {
					info->skill->useMult = it->second;
				}
			}
			g_xpOff = a_off;
			SKSE::log::info("character: Skyrim's skill experience {}", a_off ? "off (the character owns levelling)" : "back on");
		}

		// ---- Effects: the one writer of the Skyrim values the character owns (C6) -------------------------------------
		// Two kinds of value. Most are the character's outright: Effects sets their base. A few the game recomputes
		// itself every update (armour: the sum of the worn gear), so a base written there is overwritten at once
		// (uitest 0.5.0 build 57: "C6 actor value 39 is 65.0, the character says 0.0"). For those Effects owns only
		// its own share, added on top as a permanent modifier, remembered (and saved) so it is never added twice.
		// That is also Might and Magic's rule: armour class = the gear's + the skill's.
		constexpr RE::ActorValue kAdditive[] = { RE::ActorValue::kDamageResist };
		bool IsAdditive(RE::ActorValue a_av)
		{
			for (const auto av : kAdditive) {
				if (av == a_av) return true;
			}
			return false;
		}
		std::map<RE::ActorValue, float> g_added;  // our share of each additive value, as applied now

		void AddShare(RE::PlayerCharacter* a_p, RE::ActorValue a_av, float a_want)
		{
			const float now = g_added.contains(a_av) ? g_added[a_av] : 0.0f;
			if (std::abs(a_want - now) > 0.01f) {
				a_p->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, a_av, a_want - now);
			}
			g_added[a_av] = a_want;
		}
		void RemoveShares(RE::PlayerCharacter* a_p)
		{
			for (const auto& [av, v] : g_added) {
				if (a_p && std::abs(v) > 0.01f) {
					a_p->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, av, -v);
				}
			}
			g_added.clear();
		}

		struct Targets
		{
			std::map<RE::ActorValue, float> base;
			int                             level{ 1 };
		};

		int WeaponSkill(const RE::TESObjectWEAP* a_w)
		{
			if (!a_w) {
				return kUnarmed;
			}
			switch (a_w->GetWeaponType()) {
			case RE::WEAPON_TYPE::kHandToHandMelee: return kUnarmed;
			case RE::WEAPON_TYPE::kOneHandSword:
			case RE::WEAPON_TYPE::kTwoHandSword: return kSword;
			case RE::WEAPON_TYPE::kOneHandDagger: return kDagger;
			case RE::WEAPON_TYPE::kOneHandAxe: return kAxe;
			case RE::WEAPON_TYPE::kOneHandMace: return kMace;
			case RE::WEAPON_TYPE::kTwoHandAxe: return a_w->HasKeywordString("WeapTypeWarhammer") ? kMace : kAxe;
			case RE::WEAPON_TYPE::kBow: return kBow;
			case RE::WEAPON_TYPE::kCrossbow: return kCrossbow;
			default: return -1;  // magic staves: no weapon skill
			}
		}
		bool IsMelee(int s) { return s == kSword || s == kAxe || s == kMace || s == kDagger || s == kSpear || s == kStaff || s == kUnarmed; }

		RE::TESObjectWEAP* HandWeapon(RE::PlayerCharacter* a_p, bool a_left)
		{
			auto* f = a_p->GetEquippedObject(a_left);
			return f ? f->As<RE::TESObjectWEAP>() : nullptr;
		}

		struct Worn
		{
			int  leather{ 0 }, chain{ 0 }, plate{ 0 };
			bool shield{ false };
		};
		Worn WornArmour(RE::PlayerCharacter* a_p)
		{
			using S = RE::BGSBipedObjectForm::BipedObjectSlot;
			Worn                  w;
			std::set<RE::FormID>  seen;
			for (const auto slot : { S::kHead, S::kBody, S::kHands, S::kFeet, S::kShield }) {
				auto* a = a_p->GetWornArmor(slot);
				if (!a || !seen.insert(a->GetFormID()).second) {
					continue;
				}
				if (a->IsShield()) {
					w.shield = true;
				} else if (ItemRules::MaterialOf(a) == "chain") {  // one owner for "what is it made of": ItemRules
					++w.chain;
				} else if (a->IsHeavyArmor()) {
					++w.plate;
				} else if (a->IsLightArmor()) {
					++w.leather;
				}
			}
			return w;
		}

		// ---- Vitals: the one place health, mana and stamina are worked out. Effects (Compute), the creation preview
		// and the sheet's "now" lines all call these, so a number shown can never differ from the number applied.
		int ManaBonus(const ClassDef* a_c, int a_intB, int a_perB)
		{
			if (!a_c) return 0;
			switch (a_c->manaStat) {
			case ManaStat::kIntellect: return a_intB;
			case ManaStat::kPersonality: return a_perB;
			case ManaStat::kBoth: return (std::max)(a_intB, a_perB);
			default: return 0;
			}
		}
		bool  Caster(const ClassDef* a_c) { return a_c && (a_c->sp0 > 0 || a_c->spLvl > 0); }
		float HealthPerLevel(const ClassDef* a_c) { return (a_c ? a_c->hpLvl : 4) * Settings::GetCharacter().healthScale; }
		float ManaPerLevel(const ClassDef* a_c) { return Caster(a_c) ? a_c->spLvl * Settings::GetCharacter().magickaScale : 0.0f; }
		float BodyBuildingHealth(const ClassDef* a_c, int a_pts) { return a_pts * HealthPerLevel(a_c); }  // points x rank multiple
		float MeditationMana(const ClassDef* a_c, int a_pts) { return Caster(a_c) ? a_pts * (std::max)(1, a_c->spLvl) * Settings::GetCharacter().magickaScale : 0.0f; }
		float AthleticsStamina(int a_pts) { return 5.0f * a_pts; }
		float HealthOf(const ClassDef* a_c, int a_level, int a_endB, int a_bbPts)
		{
			const int hp0 = a_c ? a_c->hp0 : 30;
			return (std::max)(10.0f, hp0 * Settings::GetCharacter().healthScale + HealthPerLevel(a_c) * (a_level + a_endB) + BodyBuildingHealth(a_c, a_bbPts));
		}
		float ManaOf(const ClassDef* a_c, int a_level, int a_intB, int a_perB, int a_medPts)
		{
			if (!Caster(a_c)) return 0.0f;
			return (std::max)(0.0f, a_c->sp0 * Settings::GetCharacter().magickaScale + ManaPerLevel(a_c) * (a_level + ManaBonus(a_c, a_intB, a_perB)) + MeditationMana(a_c, a_medPts));
		}
		float StaminaOf(int a_level, int a_endB, int a_athPts)
		{
			const auto& cfg = Settings::GetCharacter();
			return (std::max)(10.0f, cfg.staminaBase + cfg.staminaPerLevel * a_level + cfg.staminaPerEndurance * a_endB + AthleticsStamina(a_athPts));
		}

		float Vanilla(float a_points);
		constexpr float kSpeechPerPersonality = 2.0f;  // Skyrim's Speech (prices) per Personality bonus point

		// Attack with a weapon skill (Might and Magic's attack bonus), and the Skyrim weapon skill it becomes. One owner:
		// Compute uses these for the weapon skills Skyrim reads, the sheet's "now" line shows them.
		int ArmsmasterBonus() { return Learned(kArmsmaster) ? V(kArmsmaster) * (R(kArmsmaster) >= 3 ? 2 : 1) : 0; }
		int AttackOf(int s)
		{
			int a = (s >= 0 && Learned(s)) ? V(s) : 0;
			if (s >= 0 && IsMelee(s) && RankAtLeast(kArmsmaster, 1)) a += ArmsmasterBonus();
			if (s == kUnarmed && RankAtLeast(kUnarmed, 2)) a += V(kUnarmed);
			return a;
		}
		float WeaponAV(int s)
		{
			const auto& cfg = Settings::GetCharacter();
			return Vanilla(static_cast<float>(AttackOf(s)) + cfg.vanillaPerAccuracy / (std::max)(0.01f, cfg.vanillaPerPoint) * AB(kAccuracy));
		}

		// Armour class one skill gives right now (0 if it does not apply to what is worn). The one owner of these rules:
		// Compute adds them up, the sheet's "now" line shows each.
		int SkillArmour(int a_s, const Worn& a_w, int a_rightSkill)
		{
			if (!Learned(a_s)) return 0;
			const bool unarmoured = a_w.leather + a_w.chain + a_w.plate == 0;
			const bool leatherOnly = a_w.chain + a_w.plate == 0;
			switch (a_s) {
			case kLeather: return a_w.leather > 0 ? V(kLeather) * (RankAtLeast(kLeather, 2) ? 2 : 1) : 0;
			case kChain: return a_w.chain > 0 ? V(kChain) : 0;
			case kPlate: return a_w.plate > 0 ? V(kPlate) : 0;
			case kShield: return a_w.shield ? V(kShield) * (RankAtLeast(kShield, 2) ? 2 : 1) : 0;
			case kDodging: return (unarmoured || (leatherOnly && R(kDodging) >= 3)) ? V(kDodging) * ((std::min)(R(kDodging), 2) + 1) : 0;
			case kSword: return a_rightSkill == kSword && RankAtLeast(kSword, 3) ? V(kSword) : 0;
			default: return 0;
			}
		}

		float Vanilla(float a_points)
		{
			const auto& c = Settings::GetCharacter();
			return (std::clamp)(c.vanillaBase + c.vanillaPerPoint * a_points, 0.0f, 100.0f);
		}

		Targets Compute(RE::PlayerCharacter* a_p)
		{
			const auto& cfg = Settings::GetCharacter();
			Targets     t;
			t.level = g_s.level;
			const auto* cls = Cls();
			const int   lvl = g_s.level;

			// Health, mana, stamina: the shared vitals formulas (class numbers, level, attribute bonus, skill shares).
			t.base[RE::ActorValue::kHealth] = HealthOf(cls, lvl, AB(kEndurance), SkillPts(kBodyBuilding));
			t.base[RE::ActorValue::kMagicka] = ManaOf(cls, lvl, AB(kIntellect), AB(kPersonality), SkillPts(kMeditation));
			t.base[RE::ActorValue::kStamina] = StaminaOf(lvl, AB(kEndurance), SkillPts(kAthletics));
			// Might and Magic VII: mana never comes back by itself - rest, potions and wells refill it (Magic, M4).
			t.base[RE::ActorValue::kMagickaRate] = 0.0f;

			// Weapons in hand.
			auto*     right = HandWeapon(a_p, false);
			auto*     left = HandWeapon(a_p, true);
			const int rs = WeaponSkill(right);
			const int ls = left ? WeaponSkill(left) : -1;
			const int arms = ArmsmasterBonus();
			auto      attackOf = [](int s) { return AttackOf(s); };
			auto      weaponAV = [](int s) { return WeaponAV(s); };
			auto bestOf = [&](std::initializer_list<int> a_list) {
				int best = kSword;
				for (const int s : a_list) {
					if (attackOf(s) > attackOf(best)) best = s;
				}
				return best;
			};
			// Skyrim reads One-Handed for every one-handed weapon: the skill of the weapon in hand decides, else the best one.
			auto isTwo = [](const RE::TESObjectWEAP* w) { return w && (w->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandSword || w->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe); };
			auto isRanged = [](int s) { return s == kBow || s == kCrossbow; };
			const int one = (right && rs >= 0 && !isTwo(right) && !isRanged(rs) && rs != kUnarmed) ? rs : bestOf({ kSword, kAxe, kMace, kDagger });
			const int two = (right && isTwo(right)) ? rs : bestOf({ kSword, kAxe, kMace });
			const int rng = (right && isRanged(rs)) ? rs : (attackOf(kCrossbow) > attackOf(kBow) ? kCrossbow : kBow);
			t.base[RE::ActorValue::kOneHanded] = weaponAV(one);
			t.base[RE::ActorValue::kTwoHanded] = weaponAV(two);
			t.base[RE::ActorValue::kArchery] = weaponAV(rng);

			// Damage and recovery from the weapon in the right hand (none = unarmed).
			const int ws = right ? rs : kUnarmed;
			auto      dmgOf = [&](int s) {
                if (s < 0 || !Learned(s)) return 0;
                int d = 0;
                if (s == kAxe && RankAtLeast(s, 2)) d += V(s);
                if (s == kMace && RankAtLeast(s, 1)) d += V(s);
                if (s == kDagger && RankAtLeast(s, 3)) d += V(s);
                if (s == kBow && RankAtLeast(s, 3)) d += V(s);
                if (s == kCrossbow && RankAtLeast(s, 2)) d += V(s);
                if (s == kUnarmed && RankAtLeast(s, 1)) d += V(s);
                if (s == kUnarmed && RankAtLeast(s, 2)) d += V(s);
                return d;
			};
			auto recOf = [&](int s) {
				if (s < 0) return 0;
				int r = 0;
				if (Learned(s) && (s == kSword || s == kAxe || s == kBow || s == kCrossbow) && RankAtLeast(s, 1)) r += V(s);
				if (IsMelee(s) && Learned(kArmsmaster)) r += arms;
				return r;
			};
			int dmg = dmgOf(ws);
			if (IsMelee(ws) && RankAtLeast(kArmsmaster, 2)) dmg += arms;
			const float mightPart = IsMelee(ws) ? cfg.mightDamage * AB(kMight) : 0.0f;  // Might is melee damage
			t.base[RE::ActorValue::kAttackDamageMult] = (std::max)(0.1f, 1.0f + cfg.damagePerPoint * dmg + mightPart);
			auto speed = [&](int s) { return (std::clamp)(1.0f + cfg.recoveryPerPoint * recOf(s) + cfg.speedRecovery * AB(kSpeed), 0.5f, cfg.recoveryCap); };
			t.base[RE::ActorValue::kWeaponSpeedMult] = speed(ws);
			t.base[RE::ActorValue::kLeftWeaponSpeedMultiply] = speed(left ? ls : ws);
			if (auto* race = a_p->GetRace()) {
				float u = race->data.unarmedDamage;
				if (RankAtLeast(kUnarmed, 1)) u += V(kUnarmed);
				if (RankAtLeast(kUnarmed, 2)) u += V(kUnarmed);
				t.base[RE::ActorValue::kUnarmedDamage] = u;
			}

			// Armour: Might and Magic's armour class per point, in Skyrim armour rating, on top of the gear's own.
			const auto w = WornArmour(a_p);
			int        ac = 0;
			for (const int s : { kLeather, kChain, kPlate, kShield, kDodging, kSword }) {
				ac += SkillArmour(s, w, right ? rs : -1);
			}
			t.base[RE::ActorValue::kDamageResist] = ac * cfg.armourPerPoint;

			// Skyrim's other skills.
			auto pts = [&](int s) { return Learned(s) ? static_cast<float>(V(s) * kRankMult[R(s)]) : 0.0f; };
			t.base[RE::ActorValue::kBlock] = Vanilla(Learned(kShield) ? static_cast<float>(V(kShield)) : 0.0f);
			t.base[RE::ActorValue::kLightArmor] = Vanilla(Learned(kLeather) ? static_cast<float>(V(kLeather)) : 0.0f);
			t.base[RE::ActorValue::kHeavyArmor] = Vanilla(static_cast<float>((std::max)(Learned(kPlate) ? V(kPlate) : 0, Learned(kChain) ? V(kChain) : 0)));
			t.base[RE::ActorValue::kPickpocket] = Vanilla(pts(kStealing));
			t.base[RE::ActorValue::kLockpicking] = Vanilla(pts(kLockpicking));
			t.base[RE::ActorValue::kSneak] = Vanilla(pts(kStealth));
			t.base[RE::ActorValue::kAlchemy] = Vanilla(pts(kAlchemy));
			t.base[RE::ActorValue::kSmithing] = Vanilla(pts(kSmithing));
			t.base[RE::ActorValue::kSpeech] = RankAtLeast(kMerchant, 3) ? 100.0f : (std::clamp)(Vanilla(pts(kMerchant)) + kSpeechPerPersonality * AB(kPersonality), 0.0f, 100.0f);
			auto best = [&](std::initializer_list<int> l) {
				int m = 0;
				for (const int s : l) m = (std::max)(m, Learned(s) ? V(s) : 0);
				return static_cast<float>(m);
			};
			t.base[RE::ActorValue::kDestruction] = Vanilla(best({ kFire, kWater, kAir }));
			t.base[RE::ActorValue::kAlteration] = Vanilla(best({ kEarth, kAir, kPrime }));
			t.base[RE::ActorValue::kConjuration] = Vanilla(best({ kPrime, kDark }));
			t.base[RE::ActorValue::kRestoration] = Vanilla(best({ kLight }));
			t.base[RE::ActorValue::kIllusion] = Vanilla(best({ kDark }));

			// Resistances: Luck to every one; Grandmaster Leather adds its points to the elemental three.
			const float luck = cfg.luckResist * (std::max)(0, AB(kLuck));
			const float leatherGM = RankAtLeast(kLeather, 3) && w.leather > 0 ? static_cast<float>(V(kLeather)) : 0.0f;
			t.base[RE::ActorValue::kResistFire] = luck + leatherGM;
			t.base[RE::ActorValue::kResistFrost] = luck + leatherGM;
			t.base[RE::ActorValue::kResistShock] = luck + leatherGM;
			t.base[RE::ActorValue::kResistMagic] = luck;
			t.base[RE::ActorValue::kPoisonResist] = luck;
			t.base[RE::ActorValue::kResistDisease] = luck;
			return t;
		}

		int g_applies = 0;
		void Apply(bool a_log)
		{
			auto* p = RE::PlayerCharacter::GetSingleton();
			if (!p || !p->Is3DLoaded() || !g_s.created || !Cls()) {
				return;
			}
			auto*      o = p->AsActorValueOwner();
			const auto t = Compute(p);
			int        changed = 0;
			for (const auto& [av, v] : t.base) {
				if (IsAdditive(av)) {
					if (!g_added.contains(av) || std::abs(g_added[av] - v) > 0.01f) {
						AddShare(p, av, v);
						++changed;
					}
				} else if (std::abs(o->GetBaseActorValue(av) - v) > 0.01f) {
					o->SetBaseActorValue(av, v);
					++changed;
				}
			}
			if (Settings::GetCharacter().syncVanillaLevel) {
				if (auto* npc = p->GetActorBase(); npc && npc->actorData.level != t.level) {
					npc->actorData.level = static_cast<std::uint16_t>(t.level);
					++changed;
				}
			}
			// Skyrim's own level experience stays empty: its skills no longer feed it (useMult 0), books and trainers still could.
			if (auto* sk = p->GetInfoRuntimeData().skills; sk && sk->data && sk->data->xp > 0.0f) {
				sk->data->xp = 0.0f;
			}
			++g_applies;
			if (a_log || (changed && g_applies < 4)) {
				SKSE::log::info("character: effects applied ({} values changed) - health {:.0f}, magicka {:.0f}, stamina {:.0f}, armour +{:.0f} over the gear, one-handed {:.0f}, damage x{:.2f}, speed x{:.2f}",
					changed, t.base.at(RE::ActorValue::kHealth), t.base.at(RE::ActorValue::kMagicka), t.base.at(RE::ActorValue::kStamina),
					t.base.at(RE::ActorValue::kDamageResist), t.base.at(RE::ActorValue::kOneHanded), t.base.at(RE::ActorValue::kAttackDamageMult),
					t.base.at(RE::ActorValue::kWeaponSpeedMult));
			}
		}

		// ---- Watchdog -------------------------------------------------------------------------------------------------
		std::string ValidateImpl()
		{
			std::string out;
			auto        add = [&](const std::string& a_s) { out += (out.empty() ? "" : "; ") + a_s; };
			if (!g_s.created) {
				return out;
			}
			const auto* cls = Cls();
			if (!cls) {
				add("C2 class '" + g_s.cls + "' is not in AshanCore_Classes.ini");
				return out;
			}
			for (int i = 0; i < kSkillCount; ++i) {
				const int v = g_s.value[i], r = g_s.rank[i];
				if ((v > 0) != (r >= 0)) {
					add(std::format("C1 {} value {} rank {}", kSkills[i].id, v, r));
				}
				if (r > cls->ceiling[i]) {
					add(std::format("C2 {} rank {} above the {} ceiling {}", kSkills[i].id, r, cls->name, cls->ceiling[i]));
				}
				if (r >= 0 && v < kRankNeeds[r]) {
					add(std::format("C4 {} rank {} needs {}, value {}", kSkills[i].id, kRankName[r], kRankNeeds[r], v));
				}
			}
			if (Unspent() < 0) {
				add(std::format("C3 points: earned {} + bonus {} - spent {} < 0", Earned(), g_s.bonusPoints, Spent()));
			}
			for (int a = 0; a < kAttrCount; ++a) {
				if (g_s.attrBase[a] < kMin[a] || g_s.attrBase[a] > kMax[a]) {
					add(std::format("C5 {} {} outside {}..{}", kAttrId[a], g_s.attrBase[a], kMin[a], kMax[a]));
				}
			}
			if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Is3DLoaded() && g_applies > 0) {
				const auto t = Compute(p);
				auto*      o = p->AsActorValueOwner();
				for (const auto& [av, v] : t.base) {
					if (IsAdditive(av)) {
						const float mine = g_added.contains(av) ? g_added.at(av) : 0.0f;
						if (std::abs(mine - v) > 0.5f) {
							add(std::format("C6 our share of actor value {} is {:.1f}, the character says {:.1f}", static_cast<int>(av), mine, v));
							break;
						}
						continue;
					}
					if (std::abs(o->GetBaseActorValue(av) - v) > 0.5f) {
						add(std::format("C6 actor value {} is {:.1f}, the character says {:.1f}", static_cast<int>(av), o->GetBaseActorValue(av), v));
						break;
					}
				}
			}
			return out;
		}

		void Watchdog()
		{
			const auto v = ValidateImpl();
			if (v.empty()) {
				return;
			}
			if (g_reported.insert(v).second && g_reported.size() < 50) {
				SKSE::log::info("INVARIANT {}", v);
			}
		}

		// ---- experience ------------------------------------------------------------------------------------------------
		void GiveXP(long long a_xp, const char* a_why)
		{
			if (!g_s.created || a_xp <= 0) {
				return;
			}
			const bool wasReady = LevelReady();
			if (Learned(kLearning)) {
				static constexpr int per[4] = { 1, 2, 3, 5 };
				a_xp += a_xp * V(kLearning) * per[R(kLearning)] / 100;
			}
			g_s.xp += a_xp;
			g_dirty = true;
			SKSE::log::info("character: +{} experience ({}), total {}", a_xp, a_why, g_s.xp);
			if (Settings::GetCharacter().xpMessages) {
				Notify(std::format("+{} experience", a_xp));
				if (!wasReady && LevelReady()) {
					Notify(std::format("Level {} is ready. Train at a guild hall.", g_s.level + 1));
				}
			}
		}

		struct DeathSink : RE::BSTEventSink<RE::TESDeathEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_e, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				if (!a_e || !a_e->dead || !a_e->actorDying || !a_e->actorKiller) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* killer = a_e->actorKiller->As<RE::Actor>();
				auto* victim = a_e->actorDying->As<RE::Actor>();
				if (!victim || !killer || victim == player || (killer != player && !killer->IsPlayerTeammate())) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto& c = Settings::GetCharacter();
				const float L = static_cast<float>((std::max)(1, static_cast<int>(victim->GetLevel())));
				std::scoped_lock l(g_lock);
				GiveXP(static_cast<long long>(std::lround(c.xpKillScale * std::pow(L, c.xpKillExponent))), "kill");
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		struct QuestSink : RE::BSTEventSink<RE::TESQuestStageEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStageEvent* a_e, RE::BSTEventSource<RE::TESQuestStageEvent>*) override
			{
				if (a_e) {
					std::scoped_lock l(g_lock);
					g_questChecks.push_back({ a_e->formID, 0 });  // completion is set after the stage runs: look on the next ticks
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		struct DiscoverSink : RE::BSTEventSink<RE::LocationDiscovery::Event>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::LocationDiscovery::Event*, RE::BSTEventSource<RE::LocationDiscovery::Event>*) override
			{
				std::scoped_lock l(g_lock);
				GiveXP(static_cast<long long>(Settings::GetCharacter().xpDiscover * g_s.level), "discovery");
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		// Off-hand rule (Might and Magic VII): Expert Dagger for a dagger, Master Sword for a sword, nothing else.
		struct EquipSink : RE::BSTEventSink<RE::TESEquipEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_e, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				auto* player = RE::PlayerCharacter::GetSingleton();
				if (!a_e || !a_e->actor || a_e->actor.get() != player) {
					return RE::BSEventNotifyControl::kContinue;
				}
				{
					std::scoped_lock l(g_lock);
					g_dirty = true;  // weapons and armour change the effects
				}
				if (!a_e->equipped || !Settings::GetCharacter().offHandRules) {
					return RE::BSEventNotifyControl::kContinue;
				}
				SKSE::GetTaskInterface()->AddTask([] {
					auto* p = RE::PlayerCharacter::GetSingleton();
					std::scoped_lock l(g_lock);
					if (!p || !g_s.created) {
						return;
					}
					auto* left = HandWeapon(p, true);
					if (!left || left->IsTwoHandedSword() || left->IsTwoHandedAxe() || left->IsBow() || left->IsCrossbow() || left->IsStaff()) {
						return;
					}
					const int s = WeaponSkill(left);
					const bool ok = (s == kDagger && RankAtLeast(kDagger, 1)) || (s == kSword && RankAtLeast(kSword, 2));
					if (ok) {
						return;
					}
					RE::ActorEquipManager::GetSingleton()->UnequipObject(p, left, nullptr, 1, nullptr, true, false, true, false, nullptr);
					const char* why = s == kDagger ? "A dagger in the off hand needs Expert Dagger." : s == kSword ? "A sword in the off hand needs Master Sword." : "Only daggers and swords go in the off hand.";
					Notify(why);
					SKSE::log::info("character: off-hand {} taken off - {}", left->GetName() ? left->GetName() : "?", why);
				});
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		DeathSink    g_deathSink;
		QuestSink    g_questSink;
		DiscoverSink g_discoverSink;
		EquipSink    g_equipSink;

		void CheckQuests()
		{
			if (g_questChecks.empty()) {
				return;
			}
			std::vector<std::pair<RE::FormID, int>> keep;
			for (auto [id, tries] : g_questChecks) {
				auto* q = RE::TESForm::LookupByID<RE::TESQuest>(id);
				if (!q) {
					continue;
				}
				if (q->IsCompleted()) {
					const char* nm = q->GetName();
					const bool  named = nm && *nm;
					const bool  real = q->GetType() != RE::QUEST_DATA::Type::kNone;
					if (named && real && g_s.questsPaid.insert(id).second) {
						GiveXP(static_cast<long long>(Settings::GetCharacter().xpQuest * (1.0f + g_s.level / 10.0f)), nm);
					}
					continue;
				}
				if (++tries < 30) {
					keep.push_back({ id, tries });
				}
			}
			g_questChecks.swap(keep);
		}

		// ---- halls --------------------------------------------------------------------------------------------------------
		int FindHall()
		{
			auto* p = RE::PlayerCharacter::GetSingleton();
			auto* cell = p ? p->GetParentCell() : nullptr;
			if (!p || !cell) {
				return -1;
			}
			const char* ed = cell->GetFormEditorID();
			const char* nm = cell->GetName();
			const auto  edl = Lower(ed ? ed : ""), nml = Lower(nm ? nm : "");
			for (int i = 0; i < static_cast<int>(g_halls.size()); ++i) {
				const auto& h = g_halls[i];
				if (!h.cell.empty() && (h.cell == edl || h.cell == nml)) {
					return i;
				}
				if (h.ref) {
					auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(h.ref);
					if (r && r->GetParentCell() == cell && r->GetPosition().GetDistance(p->GetPosition()) <= h.radius) {
						return i;
					}
				}
			}
			return -1;
		}

		// ---- what the page draws ------------------------------------------------------------------------------------------
		// The attribute cards. Every number comes from the settings Effects uses, and the class lists from the
		// classes file, so a card can never describe a rule the game does not apply.
		std::pair<std::string, std::string> AttrText(int a)
		{
			const auto& c = Settings::GetCharacter();
			auto manaFrom = [](ManaStat a_st) {
				std::string out;
				for (const auto& k : g_classes) {
					if (!Caster(&k)) continue;
					const bool both = k.manaStat == ManaStat::kBoth;
					if (k.manaStat == a_st || both) {
						out += (out.empty() ? "" : ", ") + k.name + (both ? " (whichever of Intellect and Personality is higher)" : "");
					}
				}
				return out.empty() ? std::string("no class yet") : out;
			};
			switch (a) {
			case kMight: return { "Strength behind a blow.", std::format("Each bonus point adds {:g}% to the damage of every melee weapon and of your fists. Bows and crossbows are not affected.", c.mightDamage * 100) };
			case kIntellect: return { "A trained mind.", "Mana for: " + manaFrom(ManaStat::kIntellect) + ". Each bonus point counts as one more level of mana for your class." };
			case kPersonality: return { "Force of will and of character.", "Mana for: " + manaFrom(ManaStat::kPersonality) + std::format(". Each bonus point counts as one more level of mana for your class, and adds {:g} to Skyrim's Speech (better prices).", kSpeechPerPersonality) };
			case kEndurance: return { "Toughness.", std::format("Each bonus point is worth one more level of your class's health, and adds {:g} stamina.", c.staminaPerEndurance) };
			case kAccuracy: return { "A steady hand.", std::format("Each bonus point adds {:g} to every weapon skill, which raises weapon damage. When combat is rebuilt, Accuracy becomes your chance to hit.", c.vanillaPerAccuracy) };
			case kSpeed: return { "Quickness.", std::format("Each bonus point makes every attack {:g}% faster, up to {:g}% faster in all.", c.speedRecovery * 100, (c.recoveryCap - 1.0f) * 100) };
			case kLuck: return { "Fortune's favour.", std::format("Each bonus point adds {:g}% to every resistance: fire, frost, shock, magic, poison and disease. A negative bonus costs nothing.", c.luckResist) };
			default: return { "", "" };
			}
		}
		// "0 at 13, +1 at 15, ..." read off Bonus() itself.
		std::string BonusSteps()
		{
			std::string out;
			int last = Bonus(12);
			for (int v = 13; v <= 30; ++v) {
				const int b = Bonus(v);
				if (b != last || v == 13) {
					out += (out.empty() ? "" : ", ") + std::format("{}{} at {}", b > 0 ? "+" : "", b, v);
					last = b;
				}
			}
			return out;
		}

		std::string DefsJson()
		{
			const auto& cfg = Settings::GetCharacter();
			Json::Arr   skills;
			for (int i = 0; i < kSkillCount; ++i) {
				const auto& d = kSkills[i];
				Json::Arr   eff, live;
				for (int r = 0; r < 4; ++r) {
					std::string e;
					Json::Esc(e, d.eff[r]);
					eff.raw(e);
					live.raw(d.live[r] ? "true" : "false");
				}
				skills.raw(Json::Obj().s("id", d.id).s("name", d.name).s("group", kGroupId[d.group]).s("attr", kAttrName[d.attr]).s("icon", d.icon ? d.icon : "").s("desc", kSkillDesc[i]).raw("eff", eff.str()).raw("live", live.str()).str());
			}
			Json::Arr classes;
			for (const auto& c : g_classes) {
				Json::Arr ceil, start;
				for (int i = 0; i < kSkillCount; ++i) {
					ceil.raw(std::to_string(c.ceiling[i]));
				}
				for (const int s : c.start) {
					std::string e;
					Json::Esc(e, kSkills[s].id);
					start.raw(e);
				}
				Json::Arr lineup;
				for (const auto& f : c.lineup) {
					std::string e;
					Json::Esc(e, f);
					lineup.raw(e);
				}
				const char* stat = c.manaStat == ManaStat::kIntellect ? "Intellect" : c.manaStat == ManaStat::kPersonality ? "Personality" : c.manaStat == ManaStat::kBoth ? "Intellect or Personality" : "";
				classes.raw(Json::Obj().s("id", c.id).s("name", c.name).s("desc", c.desc).s("epithet", c.epithet).s("emblem", c.emblem).s("manaStat", Caster(&c) ? stat : "")
								.n("hpLvl", HealthPerLevel(&c)).n("spLvl", ManaPerLevel(&c)).raw("ceil", ceil.str()).raw("start", start.str()).raw("lineup", lineup.str()).str());
			}
			Json::Arr attrs;
			for (int a = 0; a < kAttrCount; ++a) {
				const auto [quip, body] = AttrText(a);
				attrs.raw(Json::Obj().s("id", kAttrId[a]).s("name", kAttrName[a]).n("start", kStart[a]).n("min", kMin[a]).n("max", kMax[a]).s("quip", quip).s("desc", body).str());
			}
			Json::Arr bonus;
			for (int v = 0; v <= 30; ++v) {
				bonus.raw(std::to_string(Bonus(v)));
			}
			Json::Arr gold;
			for (int r = 0; r < 4; ++r) {
				gold.raw(std::to_string(GoldFor(r)));
			}
			return Json::Obj().raw("skills", skills.str()).raw("classes", classes.str()).raw("attrs", attrs.str()).raw("bonus", bonus.str()).n("budget", cfg.creationBudget).n("extraSkills", 2).raw("gold", gold.str()).raw("needs", "[1,4,7,10]").s("bonusSteps", BonusSteps()).str();
		}

		// The sheet's "now" line: what this skill does for you at this moment, from the same helpers Effects applies.
		std::string NowText(RE::PlayerCharacter* a_p, int s)
		{
			if (!Learned(s)) {
				return "";
			}
			const auto& cfg = Settings::GetCharacter();
			const auto* cls = Cls();
			auto*       o = a_p->AsActorValueOwner();
			auto        av = [o](RE::ActorValue v) { return static_cast<int>(std::lround(o->GetBaseActorValue(v))); };
			auto*       right = HandWeapon(a_p, false);
			const int   rs = right ? WeaponSkill(right) : -1;
			const auto  w = WornArmour(a_p);
			auto armour = [&](const char* a_where) {
				const int now = SkillArmour(s, w, rs);
				if (now > 0) return std::format("+{:g} armour", now * cfg.armourPerPoint);
				const int pts = s == kLeather || s == kShield ? V(s) * (RankAtLeast(s, 2) ? 2 : 1) : s == kDodging ? V(s) * ((std::min)(R(s), 2) + 1) : V(s);
				return std::format("+{:g} armour {}", pts * cfg.armourPerPoint, a_where);
			};
			switch (s) {
			case kSword: case kAxe: case kMace: case kDagger: case kBow: case kCrossbow: case kUnarmed:
				return std::format("Attack {}, Skyrim weapon skill {:.0f}", AttackOf(s), WeaponAV(s));
			case kSpear: return std::format("Attack {} (no spears in the game yet)", AttackOf(s));
			case kStaff: return std::format("Attack {} (fighting staves arrive with combat)", AttackOf(s));
			case kArmsmaster: return std::format("+{} attack with every melee weapon", ArmsmasterBonus());
			case kLeather: return armour("in leather");
			case kChain: return armour("in chain");
			case kPlate: return armour("in plate");
			case kShield: return armour("with a shield");
			case kDodging: return armour(R(s) >= 3 ? "unarmoured or in leather" : "unarmoured");
			case kFire: case kWater: case kAir: return std::format("Skyrim's Destruction {} until Ashan's spells arrive", av(RE::ActorValue::kDestruction));
			case kEarth: case kPrime: return std::format("Skyrim's Alteration {} until Ashan's spells arrive", av(RE::ActorValue::kAlteration));
			case kLight: return std::format("Skyrim's Restoration {} until Ashan's spells arrive", av(RE::ActorValue::kRestoration));
			case kDark: return std::format("Skyrim's Illusion {} until Ashan's spells arrive", av(RE::ActorValue::kIllusion));
			case kMeditation: return Caster(cls) ? std::format("+{:.0f} mana", MeditationMana(cls, SkillPts(s))) : "Your class has no mana";
			case kBodyBuilding: return std::format("+{:.0f} health", BodyBuildingHealth(cls, SkillPts(s)));
			case kAthletics: return std::format("+{:.0f} stamina", AthleticsStamina(SkillPts(s)));
			case kLearning: { static constexpr int per[4] = { 1, 2, 3, 5 }; return std::format("+{}% experience", V(s) * per[R(s)]); }
			case kLockpicking: return std::format("Skyrim's Lockpicking {}", av(RE::ActorValue::kLockpicking));
			case kStealth: return std::format("Skyrim's Sneak {}", av(RE::ActorValue::kSneak));
			case kStealing: return std::format("Skyrim's Pickpocket {}", av(RE::ActorValue::kPickpocket));
			case kMerchant: return std::format("Skyrim's Speech {}", av(RE::ActorValue::kSpeech));
			case kSmithing: return std::format("Skyrim's Smithing {}", av(RE::ActorValue::kSmithing));
			case kAlchemy: return std::format("Skyrim's Alchemy {}", av(RE::ActorValue::kAlchemy));
			case kIdMonster: return R(s) >= 3 ? "Enemy bar: health, level and resistances" : R(s) >= 1 ? "Enemy bar: health and level" : "Enemy bar: health";
			case kScholarship: return "Arrives with the spellbook";
			case kPerception: case kDisarm: return "Arrives with traps";
			case kIdItem: return "Arrives with item affixes";
			default: return "";
			}
		}

		std::string StateJson()
		{
			auto*       p = RE::PlayerCharacter::GetSingleton();
			const auto& cfg = Settings::GetCharacter();
			Json::Obj   o;
			o.b("created", g_s.created);
			if (!g_s.created) {
				return o.str();
			}
			const auto* cls = Cls();
			o.s("cls", g_s.cls).s("clsName", cls ? cls->name : g_s.cls).n("level", g_s.level).n("xp", static_cast<double>(g_s.xp));
			o.n("xpPrev", static_cast<double>(TotalXP(g_s.level))).n("xpNext", static_cast<double>(TotalXP(g_s.level + 1))).b("ready", LevelReady());
			o.n("pts", Unspent()).n("gold", GoldHeld());
			Json::Arr attrs;
			for (int a = 0; a < kAttrCount; ++a) {
				attrs.raw(Json::Obj().s("id", kAttrId[a]).n("val", AttrValue(a)).n("base", g_s.attrBase[a]).n("world", g_s.attrWorld[a]).n("bonus", AB(a)).str());
			}
			o.raw("attrs", attrs.str());
			Json::Arr sk;
			for (int i = 0; i < kSkillCount; ++i) {
				sk.raw(Json::Obj().n("v", g_s.value[i]).n("r", g_s.rank[i]).n("c", cls ? cls->ceiling[i] : -1).s("now", p ? NowText(p, i) : std::string()).str());
			}
			o.raw("skills", sk.str());
			if (g_hall >= 0 && g_hall < static_cast<int>(g_halls.size())) {
				const auto& h = g_halls[g_hall];
				Json::Arr   teach;
				for (int i = 0; i < kSkillCount; ++i) {
					teach.raw(std::to_string(h.teach[i]));
				}
				const int next = g_s.level + 1;
				o.raw("hall", Json::Obj().s("name", h.name).n("cap", h.trainsTo).n("cost", g_s.level * cfg.trainGoldPerLevel).b("canTrain", LevelReady() && next <= h.trainsTo).raw("teach", teach.str()).str());
			}
			if (p) {
				auto* ov = p->AsActorValueOwner();
				auto  av = [ov](RE::ActorValue v) { return static_cast<int>(std::lround(ov->GetActorValue(v))); };
				auto  mx = [p](RE::ActorValue v) { return static_cast<int>(std::lround(p->GetActorValueMax(v))); };
				o.raw("vit", Json::Obj().n("hp", av(RE::ActorValue::kHealth)).n("hpm", mx(RE::ActorValue::kHealth)).n("st", av(RE::ActorValue::kStamina)).n("stm", mx(RE::ActorValue::kStamina)).n("mp", av(RE::ActorValue::kMagicka)).n("mpm", mx(RE::ActorValue::kMagicka)).n("ar", av(RE::ActorValue::kDamageResist)).str());
				o.raw("res", Json::Obj().n("fire", av(RE::ActorValue::kResistFire)).n("frost", av(RE::ActorValue::kResistFrost)).n("shock", av(RE::ActorValue::kResistShock)).n("magic", av(RE::ActorValue::kResistMagic)).n("poison", av(RE::ActorValue::kPoisonResist)).n("disease", av(RE::ActorValue::kResistDisease)).str());
			}
			return o.str();
		}

		void Push(bool a_force)
		{
			if (!Overlay::Ready()) {
				return;
			}
			if (!g_defsSent) {
				Overlay::PostScript("window.AshanUI && AshanUI.charDefs(" + DefsJson() + ");", "chardefs");
				g_defsSent = true;
			}
			auto j = StateJson();
			if (a_force || j != g_lastPush) {
				g_lastPush = j;
				Overlay::PostScript("window.AshanUI && AshanUI.charState(" + j + ");", "charstate");
			}
		}

		void Answer(bool a_ok, const std::string& a_text)
		{
			g_lastResult = std::string(a_ok ? "ok: " : "no: ") + a_text;
			SKSE::log::info("character: {}", g_lastResult);
			std::string e;
			Json::Esc(e, a_text);
			Overlay::PostScript(std::format("window.AshanUI && AshanUI.charMsg({},{});", e, a_ok ? "true" : "false"), "charmsg");
		}

		// ---- commands ------------------------------------------------------------------------------------------------------
		// Creation's live numbers: what this class with these attributes would start with, from the shared vitals
		// formulas (the page never works them out itself).
		void Preview(const std::vector<std::string>& p)
		{
			const auto* cls = p.size() > 2 ? FindClass(p[2]) : nullptr;
			const auto  vals = SplitList(p.size() > 3 ? p[3] : "");
			std::array<int, kAttrCount> a{};
			for (int i = 0; i < kAttrCount; ++i) {
				try { a[i] = i < static_cast<int>(vals.size()) ? std::stoi(vals[i]) : kStart[i]; } catch (...) { a[i] = kStart[i]; }
			}
			if (!cls) {
				return;
			}
			const int  endB = Bonus(a[kEndurance]), intB = Bonus(a[kIntellect]), perB = Bonus(a[kPersonality]);
			const auto j = Json::Obj().s("cls", cls->id).n("hp", static_cast<int>(std::lround(HealthOf(cls, 1, endB, 0)))).n("hpLvl", HealthPerLevel(cls))
			                   .n("mp", static_cast<int>(std::lround(ManaOf(cls, 1, intB, perB, 0)))).n("mpLvl", ManaPerLevel(cls))
			                   .n("st", static_cast<int>(std::lround(StaminaOf(1, endB, 0)))).n("stLvl", Settings::GetCharacter().staminaPerLevel).str();
			Overlay::PostScript("window.AshanUI && AshanUI.charPreview(" + j + ");", "charpreview");
		}

		void Create(const std::vector<std::string>& p)
		{
			// char|create|class|m,i,p,e,a,s,l|skillA|skillB
			if (g_s.created) {
				Answer(false, "This character already exists.");
				return;
			}
			const auto* cls = p.size() > 2 ? FindClass(p[2]) : nullptr;
			if (!cls) {
				Answer(false, "Choose a class.");
				return;
			}
			const auto vals = SplitList(p.size() > 3 ? p[3] : "");
			if (vals.size() != kAttrCount) {
				Answer(false, "Set all seven attributes.");
				return;
			}
			std::array<int, kAttrCount> a{};
			int                         spent = 0;
			for (int i = 0; i < kAttrCount; ++i) {
				try {
					a[i] = std::stoi(vals[i]);
				} catch (...) {
					Answer(false, "Attributes must be numbers.");
					return;
				}
				if (a[i] < kMin[i] || a[i] > kMax[i]) {
					Answer(false, std::format("{} must be {} to {}.", kAttrName[i], kMin[i], kMax[i]));
					return;
				}
				spent += a[i] - kStart[i];
			}
			const int budget = Settings::GetCharacter().creationBudget;
			if (spent != budget) {
				Answer(false, std::format("Spend exactly {} points ({} spent).", budget, spent));
				return;
			}
			std::vector<int> extra;
			for (size_t i = 4; i < p.size() && i < 6; ++i) {
				const int s = SkillIndex(p[i]);
				if (s < 0 || cls->ceiling[s] < 0 || std::find(cls->start.begin(), cls->start.end(), s) != cls->start.end() ||
					std::find(extra.begin(), extra.end(), s) != extra.end()) {
					Answer(false, "Pick two more skills your class can learn.");
					return;
				}
				extra.push_back(s);
			}
			if (extra.size() != 2) {
				Answer(false, "Pick two more skills.");
				return;
			}
			ResetState(g_s);
			g_s.created = true;
			g_s.cls = cls->id;
			g_s.attrBase = a;
			for (const int s : cls->start) {
				g_s.value[s] = 1;
				g_s.rank[s] = 0;
			}
			for (const int s : extra) {
				g_s.value[s] = 1;
				g_s.rank[s] = 0;
			}
			g_dirty = true;
			SetSkillXPOff(true);
			Answer(true, std::format("{} created.", cls->name));
			Apply(true);
		}

		void Raise(int s)
		{
			if (!Learned(s)) {
				Answer(false, std::format("{} is not learned yet: a guild teaches it.", kSkills[s].name));
				return;
			}
			const int cost = V(s) + 1;
			if (Unspent() < cost && HallIsFree()) {
				// a test hall (Free = 1) gives the points it takes, as world points (the ledger stays whole, C3)
				g_s.bonusPoints += cost - Unspent();
			}
			if (Unspent() < cost) {
				Answer(false, std::format("{} {} costs {} points; you have {}.", kSkills[s].name, V(s) + 1, cost, Unspent()));
				return;
			}
			g_s.value[s] += 1;
			g_dirty = true;
			Answer(true, std::format("{} is now {}.", kSkills[s].name, V(s)));
		}

		void Learn(int s)
		{
			const auto* cls = Cls();
			if (Learned(s)) {
				Answer(false, std::format("{} is already learned.", kSkills[s].name));
				return;
			}
			if (!cls || cls->ceiling[s] < 0) {
				Answer(false, std::format("A {} cannot learn {}.", cls ? cls->name : "character", kSkills[s].name));
				return;
			}
			if (g_hall < 0 || g_halls[g_hall].teach[s] < 0) {
				Answer(false, std::format("No one here teaches {}.", kSkills[s].name));
				return;
			}
			const int gold = GoldFor(0);
			if (!Pay(gold)) {
				Answer(false, std::format("Learning {} costs {} gold.", kSkills[s].name, gold));
				return;
			}
			g_s.value[s] = 1;
			g_s.rank[s] = 0;
			g_dirty = true;
			Answer(true, std::format("You learned {} ({} gold).", kSkills[s].name, gold));
		}

		void BuyRank(int s)
		{
			const auto* cls = Cls();
			if (!Learned(s)) {
				Answer(false, std::format("Learn {} first.", kSkills[s].name));
				return;
			}
			const int r = R(s) + 1;
			if (r > 3) {
				Answer(false, std::format("{} is already Grandmaster.", kSkills[s].name));
				return;
			}
			if (!cls || cls->ceiling[s] < r) {
				Answer(false, std::format("A {} can never reach {} {}.", cls ? cls->name : "character", kRankName[r], kSkills[s].name));
				return;
			}
			if (V(s) < kRankNeeds[r]) {
				Answer(false, std::format("{} {} needs skill {} (you have {}).", kRankName[r], kSkills[s].name, kRankNeeds[r], V(s)));
				return;
			}
			if (g_hall < 0 || g_halls[g_hall].teach[s] < r) {
				Answer(false, std::format("No one here teaches {} {}.", kRankName[r], kSkills[s].name));
				return;
			}
			const int gold = GoldFor(r);
			if (!Pay(gold)) {
				Answer(false, std::format("{} {} costs {} gold.", kRankName[r], kSkills[s].name, gold));
				return;
			}
			g_s.rank[s] = r;
			g_dirty = true;
			Answer(true, std::format("You are now {} in {} ({} gold).", kRankName[r], kSkills[s].name, gold));
		}

		void Train()
		{
			if (!LevelReady()) {
				Answer(false, std::format("Level {} needs {} experience.", g_s.level + 1, TotalXP(g_s.level + 1)));
				return;
			}
			if (g_hall < 0) {
				Answer(false, "Training needs a guild hall.");
				return;
			}
			const auto& h = g_halls[g_hall];
			if (g_s.level + 1 > h.trainsTo) {
				Answer(false, std::format("{} trains only to level {}. Seek a greater hall.", h.name, h.trainsTo));
				return;
			}
			const int gold = HallIsFree() ? 0 : g_s.level * Settings::GetCharacter().trainGoldPerLevel;
			if (!Pay(gold)) {
				Answer(false, std::format("Training to level {} costs {} gold.", g_s.level + 1, gold));
				return;
			}
			g_s.level += 1;
			g_dirty = true;
			Answer(true, std::format("You trained to level {} ({} gold) and gained {} skill points.", g_s.level, gold, PointsAtLevel(g_s.level)));
			if (auto* p = RE::PlayerCharacter::GetSingleton()) {
				Apply(true);
				// Might and Magic heals a character who trains.
				p->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kHealth, 100000.0f);
			}
		}
	}

	// ===================================================================================================================
	void OnDataLoaded()
	{
		if (!Settings::GetCharacter().enable) {
			SKSE::log::info("character: [Character] bEnable = 0 - vanilla levelling");
			return;
		}
		ReadClasses();
		ReadHalls();
		if (g_classes.empty()) {
			SKSE::log::info("character: no classes (AshanCore_Classes.ini missing or empty) - character creation unavailable");
		}
		if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
			src->AddEventSink<RE::TESDeathEvent>(&g_deathSink);
			src->AddEventSink<RE::TESQuestStageEvent>(&g_questSink);
			src->AddEventSink<RE::TESEquipEvent>(&g_equipSink);
		}
		if (auto* d = RE::LocationDiscovery::GetEventSource()) {
			d->AddEventSink(&g_discoverSink);
		}
		std::scoped_lock l(g_lock);
		ResetState(g_s);
	}

	void Tick()
	{
		if (!Settings::GetCharacter().enable) {
			return;
		}
		std::scoped_lock l(g_lock);
		const auto       now = Clock::now();
		CheckQuests();
		if (now - g_lastHall > std::chrono::milliseconds(500)) {
			g_lastHall = now;
			const int h = FindHall();
			if (h != g_hall) {
				g_hall = h;
				g_dirty = true;
				if (h >= 0) {
					SKSE::log::info("character: in hall '{}' (trains to {})", g_halls[h].name, g_halls[h].trainsTo);
				}
			}
		}
		if (g_s.created && (g_dirty || now - g_lastApply > std::chrono::seconds(2))) {
			g_lastApply = now;
			Apply(false);
		}
		if (now - g_lastCheck > std::chrono::seconds(3)) {
			g_lastCheck = now;
			Watchdog();
		}
		static Clock::time_point lastPush{};
		if (g_dirty || now - lastPush > std::chrono::seconds(1)) {  // changes at once; vitals and gold move on their own
			lastPush = now;
			Push(false);
		}
		g_dirty = false;
	}

	void OnPageReady()
	{
		std::scoped_lock l(g_lock);
		g_defsSent = false;
		g_lastPush.clear();
		Push(true);
	}

	void OnMenuOpened()
	{
		std::scoped_lock l(g_lock);
		g_hall = FindHall();
		Push(true);
	}

	void Command(const std::vector<std::string>& a_parts)
	{
		if (!Settings::GetCharacter().enable || a_parts.size() < 2) {
			return;
		}
		std::scoped_lock l(g_lock);
		const auto&      verb = a_parts[1];
		const int        s = a_parts.size() > 2 ? SkillIndex(a_parts[2]) : -1;
		if (verb == "preview") {
			Preview(a_parts);
			return;  // nothing changed: no apply, no push
		}
		if (verb == "create") {
			Create(a_parts);
		} else if (!g_s.created) {
			Answer(false, "Create your character first.");
		} else if (verb == "raise" && s >= 0) {
			Raise(s);
		} else if (verb == "learn" && s >= 0) {
			Learn(s);
		} else if (verb == "rank" && s >= 0) {
			BuyRank(s);
		} else if (verb == "train") {
			Train();
		} else {
			Answer(false, "Unknown request '" + verb + "'.");
		}
		g_dirty = true;
		Apply(false);
		Push(true);
	}

	bool Created()
	{
		std::scoped_lock l(g_lock);
		return g_s.created;
	}

	int IdentifyMonsterRank()
	{
		std::scoped_lock l(g_lock);
		return g_s.created && Learned(kIdMonster) ? R(kIdMonster) : -1;
	}

	void AddHudFields(Json::Obj& a_o)
	{
		std::scoped_lock l(g_lock);
		if (!Settings::GetCharacter().enable) {
			return;
		}
		if (!g_s.created) {
			a_o.b("create", true);
			return;
		}
		a_o.n("lvl", g_s.level).n("xp", static_cast<double>(g_s.xp - TotalXP(g_s.level))).n("xpMax", static_cast<double>(TotalXP(g_s.level + 1) - TotalXP(g_s.level)));
		a_o.n("pts", Unspent()).b("up", LevelReady()).b("create", false);
	}

	// ---- co-save -----------------------------------------------------------------------------------------------------------
	namespace
	{
		constexpr std::uint32_t kRec = 'CHR1';
		constexpr std::uint32_t kRecVersion = 2;  // 2: + the shares added to game-owned values (g_added)
	}

	bool OwnsRecord(std::uint32_t a_type) { return a_type == kRec; }

	void Save(SKSE::SerializationInterface* a_s)
	{
		std::scoped_lock l(g_lock);
		const State&     s = g_hasBackup ? g_backup : g_s;  // never save the self-test's character
		if (!a_s->OpenRecord(kRec, kRecVersion)) {
			return;
		}
		const std::uint8_t created = s.created ? 1 : 0;
		a_s->WriteRecordData(created);
		const std::uint32_t n = static_cast<std::uint32_t>(s.cls.size());
		a_s->WriteRecordData(n);
		if (n) {
			a_s->WriteRecordData(s.cls.data(), n);
		}
		const std::int32_t level = s.level, bonus = s.bonusPoints;
		a_s->WriteRecordData(level);
		a_s->WriteRecordData(s.xp);
		a_s->WriteRecordData(bonus);
		for (int i = 0; i < kAttrCount; ++i) {
			const std::int32_t b = s.attrBase[i], w = s.attrWorld[i];
			a_s->WriteRecordData(b);
			a_s->WriteRecordData(w);
		}
		const std::uint32_t ns = kSkillCount;
		a_s->WriteRecordData(ns);
		for (int i = 0; i < kSkillCount; ++i) {
			const std::int32_t v = s.value[i], r = s.rank[i];
			a_s->WriteRecordData(v);
			a_s->WriteRecordData(r);
		}
		const std::uint32_t nq = static_cast<std::uint32_t>(s.questsPaid.size());
		a_s->WriteRecordData(nq);
		for (const auto id : s.questsPaid) {
			a_s->WriteRecordData(id);
		}
		// The shares live in the game's own save (permanent modifiers); remember them so a load never adds them twice.
		const auto& shares = g_hasBackup ? g_backupAdded : g_added;
		const std::uint32_t na = static_cast<std::uint32_t>(shares.size());
		a_s->WriteRecordData(na);
		for (const auto& [av, v] : shares) {
			const std::uint32_t id = static_cast<std::uint32_t>(av);
			a_s->WriteRecordData(id);
			a_s->WriteRecordData(v);
		}
	}

	void BeginLoad()
	{
		std::scoped_lock l(g_lock);
		ResetState(g_s);
		g_hasBackup = false;
		g_added.clear();
	}

	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t a_type, std::uint32_t a_version, std::uint32_t)
	{
		std::scoped_lock l(g_lock);
		if (a_type != kRec || a_version < 1 || a_version > kRecVersion) {
			return;
		}
		State         s;
		ResetState(s);
		std::uint8_t  created = 0;
		std::uint32_t n = 0;
		a_s->ReadRecordData(created);
		a_s->ReadRecordData(n);
		if (n > 64) {
			SKSE::log::info("character: co-save record damaged (class name {} bytes) - ignored", n);
			return;
		}
		s.cls.resize(n);
		if (n) {
			a_s->ReadRecordData(s.cls.data(), n);
		}
		std::int32_t level = 1, bonus = 0;
		a_s->ReadRecordData(level);
		a_s->ReadRecordData(s.xp);
		a_s->ReadRecordData(bonus);
		s.level = (std::max)(1, level);
		s.bonusPoints = bonus;
		for (int i = 0; i < kAttrCount; ++i) {
			std::int32_t b = 0, w = 0;
			a_s->ReadRecordData(b);
			a_s->ReadRecordData(w);
			s.attrBase[i] = b;
			s.attrWorld[i] = w;
		}
		std::uint32_t ns = 0;
		a_s->ReadRecordData(ns);
		for (std::uint32_t i = 0; i < ns && i < 256; ++i) {
			std::int32_t v = 0, r = -1;
			a_s->ReadRecordData(v);
			a_s->ReadRecordData(r);
			if (i < kSkillCount) {
				s.value[i] = (std::max)(0, v);
				s.rank[i] = (std::clamp)(r, -1, 3);
			}
		}
		std::uint32_t nq = 0;
		a_s->ReadRecordData(nq);
		for (std::uint32_t i = 0; i < nq && i < 100000; ++i) {
			RE::FormID id = 0, nid = 0;
			a_s->ReadRecordData(id);
			if (a_s->ResolveFormID(id, nid)) {
				s.questsPaid.insert(nid);
			}
		}
		g_added.clear();
		if (a_version >= 2) {
			std::uint32_t na = 0;
			a_s->ReadRecordData(na);
			for (std::uint32_t i = 0; i < na && i < 64; ++i) {
				std::uint32_t id = 0;
				float         v = 0.0f;
				a_s->ReadRecordData(id);
				a_s->ReadRecordData(v);
				g_added[static_cast<RE::ActorValue>(id)] = v;
			}
		}
		s.created = created != 0;
		g_s = std::move(s);
	}

	void EndLoad()
	{
		std::scoped_lock l(g_lock);
		g_dirty = true;
		g_reported.clear();
		g_applies = 0;
		SetSkillXPOff(g_s.created);
		SKSE::log::info("character: co-save loaded - {}", g_s.created ? std::format("{} level {}, {} experience, {} points unspent", g_s.cls, g_s.level, g_s.xp, Unspent()) : std::string("no character yet (creation waits in the Character tab)"));
	}

	void Revert()
	{
		std::scoped_lock l(g_lock);
		ResetState(g_s);
		g_hasBackup = false;
		g_added.clear();  // the actor is reset by the game; a load brings the shares back from CHR1
		g_questChecks.clear();
		g_dirty = true;
		SetSkillXPOff(false);
	}

	// ---- self-test helpers ------------------------------------------------------------------------------------------------
	std::string Validate()
	{
		std::scoped_lock l(g_lock);
		return ValidateImpl();
	}

	Snapshot Snap(const std::string& a_skill)
	{
		std::scoped_lock l(g_lock);
		Snapshot         s;
		s.created = g_s.created;
		s.cls = g_s.cls;
		s.level = g_s.level;
		s.xp = g_s.xp;
		s.unspent = Unspent();
		if (const int i = SkillIndex(a_skill); i >= 0) {
			s.value = g_s.value[i];
			s.rank = g_s.rank[i];
		}
		return s;
	}

	std::string TestCreate(const std::string& a_cls)
	{
		std::scoped_lock l(g_lock);
		const auto*      cls = FindClass(a_cls);
		if (!cls) {
			return "no class '" + a_cls + "'";
		}
		// Spend the budget the way the page's "suggested" button does: into the class's main attribute, then Endurance.
		std::array<int, kAttrCount> a{};
		for (int i = 0; i < kAttrCount; ++i) a[i] = kStart[i];
		int left = Settings::GetCharacter().creationBudget;
		const int main = cls->manaStat == ManaStat::kPersonality ? kPersonality : cls->manaStat == ManaStat::kNone ? kMight : kIntellect;
		for (const int at : std::initializer_list<int>{ main, kEndurance, kAccuracy, kSpeed, kLuck, kMight, kIntellect, kPersonality }) {
			const int put = (std::min)(left, kMax[at] - a[at]);
			a[at] += put;
			left -= put;
		}
		std::vector<std::string> p = { "char", "create", cls->id, "" };
		for (int i = 0; i < kAttrCount; ++i) p[3] += (i ? "," : "") + std::to_string(a[i]);
		int added = 0;
		for (int s = 0; s < kSkillCount && added < 2; ++s) {
			if (cls->ceiling[s] >= 0 && std::find(cls->start.begin(), cls->start.end(), s) == cls->start.end()) {
				p.push_back(kSkills[s].id);
				++added;
			}
		}
		g_s.created = false;
		Create(p);
		return g_s.created ? "" : g_lastResult;
	}

	void TestAddXP(long long a_xp)
	{
		std::scoped_lock l(g_lock);
		GiveXP(a_xp, "self-test");
	}

	std::string LastResult()
	{
		std::scoped_lock l(g_lock);
		return g_lastResult;
	}

	std::string InHall()
	{
		std::scoped_lock l(g_lock);
		g_hall = FindHall();
		return g_hall >= 0 ? g_halls[g_hall].name : "";
	}

	float VanillaSkillFor(const std::string& a_skill)
	{
		auto* p = RE::PlayerCharacter::GetSingleton();
		if (!p) {
			return -1.0f;
		}
		const auto  s = SkillIndex(a_skill);
		auto*       o = p->AsActorValueOwner();
		switch (s) {
		case kShield: return o->GetBaseActorValue(RE::ActorValue::kBlock);
		case kStealth: return o->GetBaseActorValue(RE::ActorValue::kSneak);
		case kMerchant: return o->GetBaseActorValue(RE::ActorValue::kSpeech);
		case kBodyBuilding: return o->GetBaseActorValue(RE::ActorValue::kHealth);
		default: return o->GetBaseActorValue(RE::ActorValue::kOneHanded);
		}
	}

	void TestBackup()
	{
		std::scoped_lock l(g_lock);
		g_backup = g_s;
		g_hasBackup = true;
		g_avBackup.clear();
		if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Is3DLoaded()) {
			for (const auto& [av, v] : Compute(p).base) {
				if (!IsAdditive(av)) {  // the game rebuilds those itself
					g_avBackup[av] = p->AsActorValueOwner()->GetBaseActorValue(av);
				}
			}
			if (auto* npc = p->GetActorBase()) {
				g_levelBackup = npc->actorData.level;
			}
		}
		g_backupAdded = g_added;  // the shares stay applied; the test character's Apply adjusts them from here
		ResetState(g_s);
		g_dirty = true;
	}

	void TestRestore()
	{
		std::scoped_lock l(g_lock);
		if (!g_hasBackup) {
			return;
		}
		g_s = g_backup;
		g_hasBackup = false;
		g_dirty = true;
		g_reported.clear();
		SetSkillXPOff(g_s.created);
		if (g_s.created) {
			Apply(true);  // moves each share from the test character's back to the real one's
		} else if (auto* p = RE::PlayerCharacter::GetSingleton()) {
			RemoveShares(p);  // no character of their own: take the test character's shares off again
			// No character of their own yet: give back exactly the values the player had before the test.
			for (const auto& [av, v] : g_avBackup) {
				p->AsActorValueOwner()->SetBaseActorValue(av, v);
			}
			if (auto* npc = p->GetActorBase(); npc && g_levelBackup) {
				npc->actorData.level = g_levelBackup;
			}
			SKSE::log::info("character: self-test over - {} values given back", g_avBackup.size());
		}
		g_avBackup.clear();
	}
}
