#pragma once

#include "Json.h"

// Magic (0.6.0): Might and Magic VII's spells, written in books.
//   - 21 spells (AshanCore_Spells.ini + Ashan_Magic.esp), seven schools, each page needs a rank in its school to cast
//   - a spell book is a pack item worn in the Book slot; its pages are scrolls bound into it (Scholarship) and come
//     back out as scrolls; a few pages are active, and the active one sits in the left hand
//   - the mouse wheel steps through the active pages; holding B raises the book to choose them (time never slows)
//   - scrolls go on the belt; several kinds share a slot and are chosen like Half-Life 2 weapons; reading one burns it
//   - mana never regenerates: sleep in a bed (8 hours fills it), potions, mana wells
//
// Invariants (the Watchdog logs "INVARIANT Mx"; every fix names the one it protects):
//   M0  every spell AshanCore_Spells.ini names has its spell and scroll in Ashan_Magic.esp (loaded but empty = a failure)
//   B1  a worn book's number reads back from an item in the pack (Magic stores it in the item's ExtraHealth)
//   M1  a book holds no more pages than its capacity, and every page is a known spell or empty
//   M2  an active page is a page of the worn book that the player can cast now (rank), with no repeats
//   M3  the left hand holds the current active page's spell, or nothing when there is none (one owner: Magic)
//   M4  the player's magicka never rises by itself (rate 0); only rest, potions, wells and the test restore it
namespace Ashan::Magic
{
	void OnDataLoaded();  // read the spells file, find the plugin's forms, event sinks
	void Tick();          // main thread, every frame
	void OnPageReady();   // the page (re)loaded: send the spell definitions and the book again

	// "mag|verb|args" from the page. Main thread.
	void Command(const std::vector<std::string>& a_parts);

	// ---- input (UI.cpp's filter; main thread). Each returns true when it took the event ----
	bool Wheel(int a_dir);              // the mouse wheel while playing: next / previous active page
	void BookKey(bool a_down);          // B held: the quick book is up
	bool BookUp();                      // while up, the attack buttons do nothing
	bool AttackBlocked();               // recovering, quick book up, or a scroll is readied (it takes the button)
	bool ScrollAttack();                // the attack button read the readied scroll
	void SetGroup(int a_slot, const std::vector<std::string>& a_spellIds);  // a belt key on a slot of scrolls: open / step
	void CastHeld(bool a_down);         // the cast button (left attack) is held: steerable bolts follow the crosshair
	bool FeatherFall();                 // no fall damage now

	// ---- the pack (Inventory) ----
	bool        IsBook(const RE::TESBoundObject* a_obj);
	bool        IsScroll(const RE::TESBoundObject* a_obj);
	int         SchoolOf(const RE::TESBoundObject* a_obj);   // a scroll's school 0..6, -1 none
	const char* SchoolName(int a_school);
	std::string ScrollIdOf(const RE::TESBoundObject* a_obj);  // the spell id a scroll carries ("" none)
	std::uint16_t BookId(const RE::ExtraDataList* a_x);      // a book's own identity (0 = a fresh, empty book)
	bool        IsWornBook(const RE::TESBoundObject* a_obj, const RE::ExtraDataList* a_x);
	std::string WornBookJson();                              // the Book slot for the pack's "eq"

	// ---- the HUD ----
	void AddHudFields(Json::Obj& a_o);

	// ---- co-save (record MAG1) ----
	bool OwnsRecord(std::uint32_t a_type);
	void Save(SKSE::SerializationInterface* a_s);
	void BeginLoad();
	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t a_type, std::uint32_t a_version, std::uint32_t a_length);
	void EndLoad();
	void Revert();

	// ---- self-test ----
	std::string Validate();          // empty = M1..M4 hold
	std::string TestBindAndCast();   // gives a book and scrolls, binds, wears, activates, casts Heal; "" = ok
}
