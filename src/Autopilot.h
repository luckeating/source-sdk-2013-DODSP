#pragma once

// In-game autopilot (0.2.0): runs the movement test suite in the movement lab cell (AshanMoveLab) and logs PASS/FAIL
// per test with the numbers behind it. Press the autopilot key (iAutopilotKey, default End) to start; press it again
// to stop. It drives the player through Input's override - the same code path as real keys - teleports between
// tests and starts jumps through the game's own jump function.
namespace Ashan::Autopilot
{
	void Install();  // registers the hotkey; call once game data has loaded
	void Tick();     // main thread, every frame (called from the 1st-person camera update)
	bool Running();
}
