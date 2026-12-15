#pragma once

// 0.2.0: the special Source / Dark Messiah moves, each one the single owner of the player's velocity while it runs:
//   ladder (Source LadderMove), rope, mantle (DM), crouch slide, Source swimming (WaterMove).
// The state-handler hooks (SlideFix) call in AFTER the game's own handler ran, so Skyrim's state machine, animations
// and landing logic still run; a move that owns the step overwrites the velocity the handler wrote.
//
// Invariants (each protected by the named guard, see MOVEMENT_FINDINGS "0.2.0"):
//   I1 one owner: at most one move owns a step (Owner()); the ground / air rules are skipped while one does.
//   I2 no loops: a move that ends or fails can't restart at once - every start has a cooldown and a failed start is
//      remembered until the player lands (refusal memory), every running move has a timeout and a no-progress check.
//   I3 no conjured motion: moves only set velocity; nothing is spawned and the player is never teleported (the one
//      position edit is the duck-jump's hull shift, which keeps the head where it was - Source FinishDuck).
namespace Ashan::Moves
{
	enum class Owner
	{
		kNone,
		kLadder,
		kRope,
		kMantle,
		kCrouchSlide
	};

	// Player on foot, after the game's on-ground handler. a_groundN: the walkable ground normal from the ray probe
	// (nullptr if none). True = a move owns this step's velocity.
	bool OnGround(RE::bhkCharacterController* a_c, const float* a_groundN);
	// Player on foot, after the game's in-air handler (still in the air). True = a move owns this step's velocity.
	bool InAir(RE::bhkCharacterController* a_c);

	Owner       Current();
	const char* Name(Owner a_o);

	// The pace (u/s) of the player's current movement mode - SlideFix owns the table; Moves only reads it.
	void SetPaceSource(float (*a_fn)());

	// Hooks the swimming state handler (Source WaterMove). Call once at plugin load.
	void Install();
}
