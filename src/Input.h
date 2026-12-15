#pragma once

// The player's movement input as the movement code sees it: one owner for "what is the player asking for".
// Keys/stick come from PlayerControls; the Jump key's press/hold from an input-event sink. The in-game autopilot
// (Autopilot.cpp) can take over every value here, so tests drive exactly the code path a player does.
namespace Ashan::Input
{
	// Key axes in the player's frame: fwd + = forward, side + = strafe right, both -1..1 (stick magnitude kept).
	// False when the game isn't taking player movement (menus, scripted locks) and no autopilot drives it.
	bool Move(float& a_fwd, float& a_side);

	// Jump key: held now / a press not yet consumed (each press is consumed once, by whichever move uses it).
	bool JumpHeld();
	bool TakeJumpPress();
	std::int64_t LastJumpPressMs();
	std::int64_t TakeJumpTimingMs();  // for the takeoff-delay log; 0 = none pending
	std::int64_t PeekJumpTimingMs();
	void         ClearJumpTiming();
	std::int64_t NowMs();

	// Crouch wanted: the game's sneak state, or forced (mantle under a low roof, autopilot).
	bool CrouchWanted();
	void ForceCrouch(int a_owner, bool a_on);  // owners: 0 mantle, 1 autopilot

	// Pace override for the autopilot: -1 none, else 0 sprint, 1 sneak, 2 run, 3 walk.
	int PaceOverride();

	// Autopilot control.
	struct Override
	{
		float fwd{ 0 }, side{ 0 };
		bool  jumpHeld{ false };
		int   pace{ -1 };
	};
	void SetOverride(bool a_on, const Override& a_o = {});
	bool Overridden();
	void PressJump();  // a simulated press (also starts the game's jump - main thread only)

	// Registers the Jump key watch. Call once game data has loaded.
	void Install();
	// Keyboard key handler for the autopilot hotkey.
	void SetHotkey(std::uint32_t a_dxScanCode, void (*a_fn)());
}
