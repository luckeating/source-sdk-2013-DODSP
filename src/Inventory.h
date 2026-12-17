#pragma once

// The pack: the game's inventory seen through the grid (Grid.h), the commands the page sends, the carry rule, and
// the co-save that remembers where things sit.
//
// Invariants (each fix names the one it protects; the Watchdog lines in the log name them too):
//   I1  the game inventory is the one owner of what is carried; the grid only remembers spots (Grid G0..G3)
//   I2  nothing is removed from the inventory by the UI except by a player action the page asked for
//       (drop, use, equip); refused moves leave everything where it was
//   I3  over-encumbered == something carried has no spot (the only encumbrance rule while bGridCarryRule = 1)
//   I4  loot that does not fit is refused before it is taken (world pickups) or handed back to the container it came
//       from (container menu); quest items are never refused (they may overflow instead)
namespace Ashan::Inv
{
	void Install();       // plugin load: IsOverEncumbered and PickUpObject hooks, co-save callbacks
	void OnDataLoaded();  // event sinks, item rules

	// Co-save records GRID and BELT; the hub (CoSave.cpp) owns the callbacks and hands each record to its owner.
	bool OwnsRecord(std::uint32_t a_type);
	void Save(SKSE::SerializationInterface* a_s);
	void BeginLoad();
	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t a_type, std::uint32_t a_version);
	void EndLoad();
	void Revert();

	// Main thread, every frame.
	void Tick();
	// A command from the page ("lift|uid", "place|uid|x|y", ...). Main thread.
	void Command(const std::vector<std::string>& a_parts);

	void OnMenuOpened();
	void OnMenuClosed();

	// Belt key 1-9 (index 0-8) while playing.
	void UseBelt(int a_slot);
	// Belt key while the inventory is open: put the hovered unit on that belt slot.
	void AssignBelt(int a_slot, const std::string& a_uid);

	bool Overfull();       // I3
	void RequestPush();    // send the inventory state to the page on the next tick
	uint32_t PushSeq();     // number of the last state sent to the page (the page reports which one it drew)

	// JSON pieces the HUD shares.
	std::string BeltJson();
	std::string EquippedIconsJson();  // {"weapon": icon} (the spell in hand is Magic's HUD fields)

	// For the UI autopilot: the grid's own check (empty = all invariants hold) and a forced refresh.
	std::string Validate();
	void        RefreshNow();
	struct Stats
	{
		int units{ 0 }, placed{ 0 }, floating{ 0 }, overflow{ 0 };
	};
	Stats GetStats();
	// First placed unit of a base form id (test helper), "" if none.
	std::string FirstUnitOf(RE::FormID a_base);
	// Test helpers: where a unit sits; put a held unit down in the first free spot scanning from the far corner;
	// the pickup verdict for a plain item (I4); how many units are held on the cursor for a variant.
	std::optional<std::pair<int, int>> SpotOf(const std::string& a_uid);
	bool                               PlaceFromEnd(const std::string& a_uid);
	bool                               WouldAcceptPickup(RE::TESBoundObject* a_base, int a_count);
	int                                FloatingOf(RE::FormID a_base);
	int                                PlacedOf(RE::FormID a_base);  // units of this base sitting in the grid
	int                                WornOf(RE::FormID a_base);    // worn per the last snapshot (inventory entries, not the hand)
	std::string                        PlainKey(RE::FormID a_base);
}
