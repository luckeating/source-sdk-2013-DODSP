#pragma once

// Item sounds for the pack (0.5.2). AshanCore plays them itself (XAudio2, plain .wav files), so sound files can be
// swapped by editing one file, with no plugin or sound descriptor forms.
//
// Data\SKSE\Plugins\AshanCore_Sounds.ini says which file each item makes. The rule is Diablo 2's: an item has ONE
// sound, chosen by what it is and what it is made of, and it plays whenever the item is handled (lifted onto the
// cursor, put down in the pack, equipped, taken off, put on the belt) and when it lands on the ground. A drop
// plays the "Drop" whoosh first and the item's own sound when it lands (Diablo 2: the flippy, then frame 12).
// Drinking, eating and reading keep the game's own sounds.
//
// Which sound: [Forms] beats [Keywords] beats [Types]. Types are ItemRules' (one owner for what an item is), with
// its material for armour: "head.heavy", then "head", then "misc".
namespace Ashan::Sounds
{
	enum class Event
	{
		kLift,
		kPlace,
		kEquip,
		kUnequip,
		kDrop,
		kBelt
	};

	void Load();  // kDataLoaded: read the file, check every sound it names
	void Tick();  // main thread: sounds waiting for their moment (a dropped item landing)
	void Item(RE::TESBoundObject* a_obj, Event a_event);
	bool MuteVanillaEquip();      // our sound replaces the game's equip / unequip sound in the pack

	std::string KeyFor(RE::TESBoundObject* a_obj);   // "head.heavy"
	std::string FileFor(RE::TESBoundObject* a_obj);  // the file that plays for it ("" = silent)
	std::string Check();                             // self-test: "" = every file named loads, else what does not
}
