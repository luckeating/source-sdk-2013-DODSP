#pragma once

// Stage 1d: Source fall damage (player only).
// Source hurts you by how fast you hit the ground, not by how far you fell (gamemovement.cpp CheckFalling,
// HL2 numbers): safe below the speed of a 20 ft drop, 100 damage at the speed of a 60 ft drop, linear between.
// Skyrim's own player fall damage (height based, ID 38273) is switched off at its two call sites; NPCs keep it.
namespace Ashan::FallDamage
{
	// Patches the two call sites of Skyrim's fall-damage formula. Call once at plugin load.
	void Install();

	// Called by the state-handler hooks for the player controller only.
	void NoteInAir(RE::bhkCharacterController* a_controller);     // every in-air step: sample the fall speed
	void NoteOnGround(RE::bhkCharacterController* a_controller);  // every on-ground step: landing check

	// The game's gravity for this controller, game units/s^2 (world gravity x controller gravity scale),
	// read the same way the game's jump handler (ID 80102) reads it.
	float GravityUnits(RE::bhkCharacterController* a_controller);
}
