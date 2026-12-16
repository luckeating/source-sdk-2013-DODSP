#pragma once

// What an item is for the pack: its type, its Diablo 2 shape (w x h cells), how many stack in one cell-block, and
// its icon. One owner for these facts: everything that needs an item's size or icon asks here.
//
// Defaults are by type (table in ItemRules.cpp). Data\SKSE\Plugins\AshanCore_ItemSizes.ini overrides them:
//   [Types]     sword = 1x3          potion = 1x1 x5        (x5 = stack of 5)
//   [Keywords]  VendorItemGem = 1x1 x10
//   [Forms]     Skyrim.esm|0001397E = 2x4        Ashan.esp|000D62 = none    (none = takes no room)
//   [Icons]     sword = sword_silver              (a file in AshanUI\art\items, without .png)
// Order: [Forms] beats [Keywords] beats [Types] beats the built-in table.
namespace Ashan::ItemRules
{
	struct Rule
	{
		std::string type;       // "sword", "potion_health", ...
		std::string typeLabel;  // "One-handed sword"
		int         w{ 1 }, h{ 1 };
		int         stack{ 1 };
		bool        noSpace{ false };  // gold, keys: carried but take no room
		std::string icon;              // page-relative url, e.g. "../art/items/sword_long.png"
		// Where it goes when worn: "main", "off", "head", "body", "hands", "feet", "amulet", "ring", "ammo",
		// "use" (consumed when used), "" (cannot be equipped or used).
		std::string slot;
		bool        twoHanded{ false };
		// What a worn item is made of, for everything that cares (armour skills, item sounds): "cloth", "light",
		// "chain" or "heavy"; "" for anything that is not armour. Skyrim has no chain type: an item is chain when it
		// has the keyword AshanArmorChain, or its name says chain / mail / scale (light or heavy armour only).
		std::string material;
	};

	void Load();  // kDataLoaded: reads the override file and the rendered-icon index
	Rule Get(RE::TESBoundObject* a_obj);
	std::string MaterialOf(RE::TESBoundObject* a_obj);  // the same fact on its own (no lock, no cache)
}
