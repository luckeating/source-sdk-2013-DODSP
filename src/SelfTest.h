#pragma once

// The UI autopilot (movement lab only, iSelfTestKey = Insert): drives the pack through the same commands the page
// sends - fill, move, equip, swap-equip to the cursor, unequip, drop, use, overfill, refuse a pickup - checks the
// invariants after every step (nothing lost, nothing duplicated, grid valid, encumbrance follows the grid), asks the
// page to count what it draws, then takes its test items back out and checks the inventory is as it was.
// Lines in the log: "uitest: PASS/FAIL <step> - <detail>".
namespace Ashan::SelfTest
{
	void Toggle();
	void Tick();
	void OnPageReport(const std::string& a_line);
}
