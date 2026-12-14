#pragma once

// Stage 1a: read-only movement probe.
// Logs the player's live character controller (collision hull vertices, Havok proxy
// slope limit, support state while moving). Changes nothing in the game.
namespace Ashan::MovementProbe
{
	// Starts the sampler once; safe to call on every game load.
	void Start();
}

namespace Ashan
{
	// True while TCL (noclip) is on. Address library 400334, from the ToggleCollision console command.
	bool IsNoclipOn();
}
