#pragma once

#include "Json.h"

// The character (0.5.0): Might and Magic VII's model, owned by AshanCore.
//   - a class (AshanCore_Classes.ini) with a ceiling per skill: None, Normal, Expert, Master, Grandmaster
//   - seven attributes set at creation (50 points) and changed afterwards only by the world (fountains, curses)
//   - 37 skills, each a value (skill points) and a rank (bought from a teacher)
//   - experience from kills, finished quests and discoveries; a level is gained only by training at a guild hall
//     (AshanCore_Trainers.ini), which also teaches skills and ranks for gold
// Skyrim's own skills, level, health, magicka, stamina, armour, weapon damage and speed and resistances are set from
// it (Effects), and Skyrim's skill experience is switched off while a character exists.
//
// Invariants (the Watchdog logs "INVARIANT Cx" lines; each fix names the one it protects):
//   C1  a skill is learned exactly when its value is > 0, and a learned skill has a rank (Normal at least)
//   C2  no rank is above the class's ceiling for that skill
//   C3  skill points: earned (by level) + bonus - spent (by values) >= 0; the unspent count is derived, never stored
//   C4  a rank above Normal needs the value Might and Magic VII asked for (Expert 4, Master 7, Grandmaster 10)
//   C5  creation attributes stay within the race's minimum and maximum
//   C6  Skyrim's values equal what the character says they should be (one owner: Effects writes them, nobody else)
namespace Ashan::Char
{
	void OnDataLoaded();  // read the class and hall files, event sinks
	void Tick();          // main thread, every frame (effects, halls, pushes; throttled inside)
	void OnPageReady();   // the page (re)loaded: send the definitions and the state again
	void OnMenuOpened();  // inventory opened: hall check now, fresh state
	// "char|verb|args" from the page. Main thread.
	void Command(const std::vector<std::string>& a_parts);

	bool Created();
	int  IdentifyMonsterRank();  // -1 not learned, 0..3 Normal..Grandmaster (the HUD's enemy bar reads it)
	// Strip fields for the HUD feed (level, experience toward the next level, ready, points, create).
	void AddHudFields(Json::Obj& a_o);

	// Co-save (records CHR1); called by the hub in CoSave.cpp.
	bool OwnsRecord(std::uint32_t a_type);
	void Save(SKSE::SerializationInterface* a_s);
	void BeginLoad();
	void LoadRecord(SKSE::SerializationInterface* a_s, std::uint32_t a_type, std::uint32_t a_version, std::uint32_t a_length);
	void EndLoad();
	void Revert();

	// ---- for the self-test (movement lab only) ----
	std::string Validate();                 // empty = C1..C6 hold
	struct Snapshot
	{
		bool        created{ false };
		std::string cls;
		int         level{ 1 }, unspent{ 0 };
		long long   xp{ 0 };
		int         value{ 0 }, rank{ -1 };  // of the skill asked for
	};
	Snapshot    Snap(const std::string& a_skill = "");
	std::string TestCreate(const std::string& a_cls);  // creates with the class defaults ("" = ok, else why not)
	void        TestAddXP(long long a_xp);
	std::string LastResult();                         // the last command's answer ("ok: ..." / "no: ...")
	std::string InHall();                             // the hall the player stands in ("" none)
	float       VanillaSkillFor(const std::string& a_skill);  // what Effects set Skyrim's matching skill to
	void        TestBackup();                         // keep the real character aside while the test plays
	void        TestRestore();                        // and put it back
}
