#include "ItemRules.h"

#include "Settings.h"

#include <fstream>
#include <map>
#include <mutex>

namespace Ashan::ItemRules
{
	namespace
	{
		struct Shape
		{
			int  w{ 1 }, h{ 1 }, stack{ 1 };
			bool none{ false };
		};

		struct TypeDef
		{
			const char* type;
			const char* label;
			Shape       shape;
			const char* icon;  // file in AshanUI\art\items (lower case, no extension)
		};

		// The built-in table. Shapes follow Diablo 2 (sword 1x3, two-handers 2x4, body armour 2x3, rings 1x1...).
		// Stacks: things Skyrim hands out by the dozen stack so a pack can hold them; weapons and armour never stack.
		constexpr TypeDef kTypes[] = {
			{ "dagger", "Dagger", { 1, 2, 1 }, "daggers" },
			{ "sword", "One-handed sword", { 1, 3, 1 }, "sword_long" },
			{ "waraxe", "War axe", { 1, 3, 1 }, "axe" },
			{ "mace", "Mace", { 1, 3, 1 }, "club" },
			{ "greatsword", "Two-handed sword", { 2, 4, 1 }, "sword_collector" },
			{ "battleaxe", "Battle axe", { 2, 4, 1 }, "axe" },
			{ "warhammer", "Warhammer", { 2, 4, 1 }, "bl_hammer" },
			{ "bow", "Bow", { 2, 4, 1 }, "bow_long" },
			{ "crossbow", "Crossbow", { 2, 3, 1 }, "bow_sniper" },
			{ "staff", "Staff", { 1, 4, 1 }, "staff_wood" },
			{ "fist", "Hand-to-hand", { 2, 2, 1 }, "bracesilver" },
			{ "shield_light", "Light shield", { 2, 2, 1 }, "shield_gob" },
			{ "shield_heavy", "Heavy shield", { 2, 3, 1 }, "shield_guard" },
			{ "body_heavy", "Heavy armour", { 2, 3, 1 }, "player_armor_plate" },
			{ "body_light", "Light armour", { 2, 3, 1 }, "player_armor_chainmail" },
			{ "body_cloth", "Clothing", { 2, 3, 1 }, "player_armor_wizard" },
			{ "head", "Helmet", { 2, 2, 1 }, "type_head" },
			{ "hood", "Hood", { 2, 2, 1 }, "type_head" },
			{ "circlet", "Circlet", { 2, 1, 1 }, "jewel01a" },
			{ "hands", "Gloves", { 2, 2, 1 }, "type_hands" },
			{ "feet", "Boots", { 2, 2, 1 }, "type_feet" },
			{ "ring", "Ring", { 1, 1, 1 }, "ring_gold" },
			{ "amulet", "Amulet", { 1, 1, 1 }, "necklace01a" },
			{ "wearable", "Worn item", { 2, 2, 1 }, "player_armor_thief" },
			{ "arrow", "Arrows", { 1, 3, 100 }, "quiver_infinity" },
			{ "bolt", "Bolts", { 1, 3, 100 }, "quiver_infinity" },
			{ "potion_health", "Potion of health", { 1, 1, 5 }, "life_potion" },
			{ "potion_magicka", "Potion of magicka", { 1, 1, 5 }, "mana_potion" },
			{ "potion_stamina", "Potion of stamina", { 1, 1, 5 }, "stone_potion" },
			{ "potion_cure", "Cure", { 1, 1, 5 }, "cure_poison_potion" },
			{ "potion", "Potion", { 1, 1, 5 }, "full_life_potion" },
			{ "poison", "Poison", { 1, 1, 5 }, "potion_empty" },
			{ "food", "Food", { 1, 1, 5 }, "pie" },
			{ "drink", "Drink", { 1, 2, 3 }, "gobletgold" },
			{ "ingredient", "Ingredient", { 1, 1, 10 }, "mushroom" },
			{ "scroll", "Scroll", { 1, 1, 5 }, "scroll_rolled" },
			{ "book", "Book", { 1, 2, 1 }, "book01" },
			{ "note", "Note", { 1, 1, 1 }, "scroll_open" },
			{ "spellscroll", "Spell scroll", { 1, 1, 5 }, "scroll_rolled" },
			{ "spellbook", "Spell book", { 2, 2, 1 }, "magic_book01" },
			{ "spelltome", "Spell tome", { 1, 2, 1 }, "magic_book01" },
			{ "soulgem", "Soul gem", { 1, 1, 1 }, "cr_cristal_purple" },
			{ "gem", "Gem", { 1, 1, 10 }, "cr_ruby" },
			{ "ore", "Ore", { 1, 1, 10 }, "silver_bar" },
			{ "ingot", "Ingot", { 1, 1, 10 }, "gold_bar" },
			{ "hide", "Hide", { 2, 2, 5 }, "big_purse" },
			{ "lockpick", "Lockpick", { 1, 1, 25 }, "lockpick_01" },
			{ "torch", "Torch", { 1, 2, 1 }, "candlestick_02" },
			{ "key", "Key", { 1, 1, 1 }, "key_standard" },
			{ "gold", "Gold", { 0, 0, 1, true }, "little_purse" },
			{ "misc", "Item", { 1, 1, 1 }, "gobletsilver" },
		};

		const TypeDef* FindType(std::string_view a_type)
		{
			for (const auto& t : kTypes) {
				if (a_type == t.type) {
					return &t;
				}
			}
			return nullptr;
		}

		std::mutex                                      g_lock;
		std::map<std::string, Shape>                    g_typeOverride;
		std::map<std::string, Shape>                    g_keywordOverride;
		std::map<RE::FormID, Shape>                     g_formOverride;
		std::map<std::string, std::string>              g_iconOverride;   // type -> icon file
		std::map<std::string, std::string>              g_modelIcons;     // lower-case model path -> icon file
		std::map<RE::FormID, std::pair<std::string, Shape>> g_cache;      // form -> (type, shape)  (rules never change at run time)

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

		// "1x3", "1x1 x5", "none"
		std::optional<Shape> ParseShape(std::string a_v)
		{
			a_v = Lower(Trim(a_v));
			if (a_v == "none" || a_v == "0" || a_v == "0x0") {
				return Shape{ 0, 0, 1, true };
			}
			Shape s;
			int   w = 0, h = 0, st = 1;
			if (std::sscanf(a_v.c_str(), "%dx%d x%d", &w, &h, &st) >= 2 || std::sscanf(a_v.c_str(), "%d x %d x %d", &w, &h, &st) >= 2) {
				s.w = (std::clamp)(w, 1, 8);
				s.h = (std::clamp)(h, 1, 8);
				s.stack = (std::clamp)(st, 1, 100000);
				return s;
			}
			return std::nullopt;
		}

		std::string ModelOf(RE::TESBoundObject* a_obj)
		{
			if (auto* armo = a_obj->As<RE::TESObjectARMO>()) {
				return armo->worldModels[0].GetModel() ? armo->worldModels[0].GetModel() : "";
			}
			if (auto* m = a_obj->As<RE::TESModel>()) {
				return m->GetModel() ? m->GetModel() : "";
			}
			return {};
		}

		bool HasKw(RE::TESForm* a_f, std::string_view a_kw)
		{
			auto* k = a_f->As<RE::BGSKeywordForm>();
			return k && k->HasKeywordString(a_kw);
		}

		// The game's own type for an item, as one of the kTypes names.
		std::string TypeOf(RE::TESBoundObject* a_obj)
		{
			using FT = RE::FormType;
			const auto ft = a_obj->GetFormType();
			if (a_obj->GetFormID() == 0x0000000F) {
				return "gold";
			}
			if (ft == FT::Weapon) {
				auto* w = a_obj->As<RE::TESObjectWEAP>();
				switch (w->GetWeaponType()) {
				case RE::WEAPON_TYPE::kOneHandDagger:
					return "dagger";
				case RE::WEAPON_TYPE::kOneHandSword:
					return "sword";
				case RE::WEAPON_TYPE::kOneHandAxe:
					return "waraxe";
				case RE::WEAPON_TYPE::kOneHandMace:
					return "mace";
				case RE::WEAPON_TYPE::kTwoHandSword:
					return "greatsword";
				case RE::WEAPON_TYPE::kTwoHandAxe:
					return HasKw(w, "WeapTypeWarhammer") ? "warhammer" : "battleaxe";
				case RE::WEAPON_TYPE::kBow:
					return "bow";
				case RE::WEAPON_TYPE::kCrossbow:
					return "crossbow";
				case RE::WEAPON_TYPE::kStaff:
					return "staff";
				default:
					return "fist";
				}
			}
			if (ft == FT::Armor) {
				auto* a = a_obj->As<RE::TESObjectARMO>();
				using S = RE::BGSBipedObjectForm::BipedObjectSlot;
				if (a->IsShield()) {
					return a->IsHeavyArmor() ? "shield_heavy" : "shield_light";
				}
				if (a->HasPartOf(S::kBody)) {
					return a->IsHeavyArmor() ? "body_heavy" : a->IsLightArmor() ? "body_light" : "body_cloth";
				}
				if (a->HasPartOf(S::kHead) || a->HasPartOf(S::kHair)) {
					return a->IsClothing() ? "hood" : "head";
				}
				if (a->HasPartOf(S::kCirclet)) {
					return "circlet";
				}
				if (a->HasPartOf(S::kHands) || a->HasPartOf(S::kForearms)) {
					return "hands";
				}
				if (a->HasPartOf(S::kFeet) || a->HasPartOf(S::kCalves)) {
					return "feet";
				}
				if (a->HasPartOf(S::kAmulet)) {
					return "amulet";
				}
				if (a->HasPartOf(S::kRing)) {
					return "ring";
				}
				return "wearable";
			}
			if (ft == FT::Ammo) {
				auto* am = a_obj->As<RE::TESAmmo>();
				return am && am->IsBolt() ? "bolt" : "arrow";
			}
			if (ft == FT::AlchemyItem) {
				auto* al = a_obj->As<RE::AlchemyItem>();
				if (al->IsPoison()) {
					return "poison";
				}
				if (al->IsFood()) {
					return HasKw(al, "VendorItemFoodRaw") || !HasKw(al, "VendorItemDrink") ? "food" : "drink";
				}
				if (auto* e = al->GetCostliestEffectItem(); e && e->baseEffect) {
					switch (e->baseEffect->data.primaryAV) {
					case RE::ActorValue::kHealth:
						return "potion_health";
					case RE::ActorValue::kMagicka:
						return "potion_magicka";
					case RE::ActorValue::kStamina:
						return "potion_stamina";
					default:
						break;
					}
					if (e->baseEffect->HasArchetype(RE::EffectSetting::Archetype::kCureDisease) ||
						e->baseEffect->HasArchetype(RE::EffectSetting::Archetype::kCurePoison)) {
						return "potion_cure";
					}
				}
				return "potion";
			}
			if (ft == FT::Ingredient) {
				return "ingredient";
			}
			if (ft == FT::Scroll) {
				return "scroll";
			}
			if (ft == FT::Book) {
				auto* b = a_obj->As<RE::TESObjectBOOK>();
				if (b->TeachesSpell()) {
					return "spelltome";
				}
				if (b->IsNoteScroll()) {
					return "note";
				}
				return "book";
			}
			if (ft == FT::SoulGem) {
				return "soulgem";
			}
			if (ft == FT::KeyMaster) {
				return "key";
			}
			if (ft == FT::Light) {
				return "torch";
			}
			if (ft == FT::Misc) {
				if (a_obj->GetFormID() == 0x0000000A) {
					return "lockpick";
				}
				if (HasKw(a_obj, "AshanSpellbook")) {
					return "spellbook";  // Magic: worn in the Book slot, pages bound into it
				}
				if (HasKw(a_obj, "AshanScroll")) {
					return "spellscroll";  // Magic: binds into a book, reads from the belt
				}
				if (HasKw(a_obj, "VendorItemGem")) {
					return "gem";
				}
				if (HasKw(a_obj, "VendorItemOreIngot")) {
					const auto n = Lower(a_obj->GetName() ? a_obj->GetName() : "");
					return n.find("ore") != std::string::npos ? "ore" : "ingot";
				}
				if (HasKw(a_obj, "VendorItemAnimalHide")) {
					return "hide";
				}
				return "misc";
			}
			return "misc";
		}

		// Misc clutter: shape from the model's bounds (about 30 units a cell), 1x1 up to 2x3.
		Shape BoundsShape(RE::TESBoundObject* a_obj, Shape a_def)
		{
			const auto& bd = a_obj->boundData;
			int         d[3] = { std::abs(bd.boundMax.x - bd.boundMin.x), std::abs(bd.boundMax.y - bd.boundMin.y),
                std::abs(bd.boundMax.z - bd.boundMin.z) };
			std::sort(d, d + 3);
			if (d[2] <= 0) {
				return a_def;
			}
			a_def.h = (std::clamp)((d[2] + 29) / 30, 1, 3);
			a_def.w = (std::clamp)((d[1] + 29) / 30, 1, 2);
			return a_def;
		}

		void ReadOverrides()
		{
			constexpr auto path = "Data/SKSE/Plugins/AshanCore_ItemSizes.ini";
			std::ifstream  f(path);
			if (!f) {
				SKSE::log::info("items: {} not found, using the built-in sizes", path);
				return;
			}
			auto*       dh = RE::TESDataHandler::GetSingleton();
			std::string section, line;
			int         n = 0;
			while (std::getline(f, line)) {
				line = Trim(line.substr(0, line.find_first_of(";#")));
				if (line.empty()) {
					continue;
				}
				if (line.front() == '[' && line.back() == ']') {
					section = Lower(line.substr(1, line.size() - 2));
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				const auto key = Trim(line.substr(0, eq));
				const auto val = Trim(line.substr(eq + 1));
				if (section == "icons") {
					g_iconOverride[Lower(key)] = Lower(val);
					++n;
					continue;
				}
				const auto shape = ParseShape(val);
				if (!shape) {
					SKSE::log::info("items: '{} = {}' - size must look like 1x3, 1x1 x5 or none", key, val);
					continue;
				}
				if (section == "types") {
					if (!FindType(Lower(key))) {
						SKSE::log::info("items: unknown type '{}' in [Types]", key);
						continue;
					}
					g_typeOverride[Lower(key)] = *shape;
				} else if (section == "keywords") {
					g_keywordOverride[key] = *shape;
				} else if (section == "forms") {
					const auto bar = key.find('|');
					RE::FormID id = 0;
					try {
						id = static_cast<RE::FormID>(std::stoul(key.substr(bar + 1), nullptr, 16));
					} catch (...) {
					}
					auto* form = (bar != std::string::npos && dh) ? dh->LookupForm(id & 0x00FFFFFF, key.substr(0, bar)) : nullptr;
					if (!form) {
						SKSE::log::info("items: [Forms] {} not found (plugin|hex id)", key);
						continue;
					}
					g_formOverride[form->GetFormID()] = *shape;
				} else {
					continue;
				}
				++n;
			}
			SKSE::log::info("items: {} overrides read from {}", n, path);
		}

		void ReadIconIndex()
		{
			// Written by the offline icon renderer: "meshes\path\model.nif=file.png" per line.
			constexpr auto path = "Data/SKSE/Plugins/AshanUI/icons/models.txt";
			std::ifstream  f(path);
			std::string    line;
			while (std::getline(f, line)) {
				const auto eq = line.find('=');
				if (eq != std::string::npos && !line.starts_with("#")) {
					auto model = Lower(Trim(line.substr(0, eq)));
					if (model.starts_with("meshes\\")) {
						model = model.substr(7);
					}
					g_modelIcons[model] = Trim(line.substr(eq + 1));
				}
			}
			SKSE::log::info("items: {} rendered model icons", g_modelIcons.size());
		}
	}

	std::string MaterialOf(RE::TESBoundObject* a_obj)
	{
		auto* a = a_obj ? a_obj->As<RE::TESObjectARMO>() : nullptr;
		if (!a) {
			return "";
		}
		const bool heavy = a->IsHeavyArmor(), light = a->IsLightArmor();
		if (!heavy && !light) {
			return "cloth";
		}
		bool chain = a->HasKeywordString("AshanArmorChain");
		if (!chain) {
			std::string n = a->GetName() ? a->GetName() : "";
			for (auto& c : n) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			chain = n.find("chain") != std::string::npos || n.find("mail") != std::string::npos || n.find("scale") != std::string::npos;
		}
		return chain ? "chain" : heavy ? "heavy" : "light";
	}

	void Load()
	{
		std::scoped_lock l(g_lock);
		g_cache.clear();
		ReadOverrides();
		ReadIconIndex();
	}

	Rule Get(RE::TESBoundObject* a_obj)
	{
		Rule r;
		if (!a_obj) {
			r.type = "misc";
			return r;
		}
		std::scoped_lock l(g_lock);
		std::string      type;
		Shape            shape;
		if (const auto c = g_cache.find(a_obj->GetFormID()); c != g_cache.end()) {
			type = c->second.first;
			shape = c->second.second;
		} else {
			type = TypeOf(a_obj);
			const auto* def = FindType(type);
			shape = def ? def->shape : Shape{};
			if (type == "misc") {
				shape = BoundsShape(a_obj, shape);
			}
			if (type == "key" && !Settings::GetUI().keysTakeSpace) {
				shape.none = true;
			}
			if (const auto t = g_typeOverride.find(type); t != g_typeOverride.end()) {
				shape = t->second;
			}
			if (auto* kf = a_obj->As<RE::BGSKeywordForm>()) {
				for (const auto& [kw, s] : g_keywordOverride) {
					if (kf->HasKeywordString(kw)) {
						shape = s;
						break;
					}
				}
			}
			if (const auto fo = g_formOverride.find(a_obj->GetFormID()); fo != g_formOverride.end()) {
				shape = fo->second;
			}
			g_cache[a_obj->GetFormID()] = { type, shape };
		}
		const auto* def = FindType(type);
		r.type = type;
		r.material = MaterialOf(a_obj);
		r.typeLabel = def ? def->label : "Item";
		r.w = shape.w;
		r.h = shape.h;
		r.stack = (std::max)(1, shape.stack);
		r.noSpace = shape.none;

		// Icon: the item's own rendered model first, then the type's icon.
		std::string icon;
		if (const auto model = Lower(ModelOf(a_obj)); !model.empty()) {
			if (const auto m = g_modelIcons.find(model); m != g_modelIcons.end()) {
				r.icon = "../icons/" + m->second;
			}
		}
		if (r.icon.empty()) {
			if (const auto io = g_iconOverride.find(type); io != g_iconOverride.end()) {
				icon = io->second;
			} else {
				icon = def ? def->icon : "gobletsilver";
			}
			r.icon = "../art/items/" + icon + ".png";
		}

		// Where it equips.
		static const std::map<std::string, std::string> kSlot = {
			{ "dagger", "main" }, { "sword", "main" }, { "waraxe", "main" }, { "mace", "main" }, { "greatsword", "main" },
			{ "battleaxe", "main" }, { "warhammer", "main" }, { "bow", "main" }, { "crossbow", "main" }, { "staff", "main" },
			{ "fist", "main" }, { "shield_light", "off" }, { "shield_heavy", "off" }, { "torch", "off" }, { "body_heavy", "body" },
			{ "body_light", "body" }, { "body_cloth", "body" }, { "head", "head" }, { "hood", "head" }, { "circlet", "head" },
			{ "hands", "hands" }, { "feet", "feet" }, { "ring", "ring" }, { "amulet", "amulet" }, { "wearable", "other" },
			{ "arrow", "ammo" }, { "bolt", "ammo" }, { "potion_health", "use" }, { "potion_magicka", "use" },
			{ "potion_stamina", "use" }, { "potion_cure", "use" }, { "potion", "use" }, { "poison", "use" }, { "food", "use" },
			{ "drink", "use" }, { "ingredient", "use" }, { "scroll", "use" }, { "book", "use" }, { "note", "use" },
			{ "spelltome", "use" }, { "spellscroll", "belt" }, { "spellbook", "book" }
		};
		if (const auto s = kSlot.find(type); s != kSlot.end()) {
			r.slot = s->second;
		}
		r.twoHanded = type == "greatsword" || type == "battleaxe" || type == "warhammer" || type == "bow" || type == "crossbow" ||
		              type == "staff_2h";
		return r;
	}
}
