#pragma once

// Stage 1c/1d: the player's state-handler hooks (on-ground, in-air, jumping; vtable slot 8).
//  - slide fix: a face steeper than the limit is not ground (Source); the player slides under gravity.
//  - air control: Source AirAccelerate in the air (a jump is a commitment).
//  - jump height: Source's 21 HU jump at player scale.
// Original slide-fix notes:
// Skyrim's on-ground state ignores Havok's "sliding" verdict: it keeps you on the ground (no gravity)
// while its own Support flag is set, or while a short ray down hits anything - including the steep face
// you're standing on. This hooks the on-ground and in-air state handlers (vtable slot 8) and, while
// Havok says the player is sliding, clears Support/CanJump and switches to in-air the way the game does,
// so the game's own gravity carries the player down the slope.
namespace Ashan::SlideFix
{
	void Install();

	// The single owner of the player's slope numbers: Bethesda's walkable threshold (controller zNormal),
	// Havok's proxy slope limit and contact refresh. Cheap; called every physics step and by the probe.
	void EnforceLimits(RE::bhkCharacterController* a_controller);

	// 0.1.17: watch the Jump key so each jump logs its takeoff delay. Call once game data has loaded.
	void InstallInputWatch();
}
