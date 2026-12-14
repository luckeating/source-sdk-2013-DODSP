#pragma once

// Stage 1e: the player's collision hull, flat-bottomed (Source/DM stand on a flat box, Skyrim on a 31-unit cone).
// Skyrim builds every character hull from 18 points (ID 78360): bottom tip, bottom ring of 8, top ring of 8, top tip.
// The bottom ring sits one "step height" (31 u) above the tip, which is what tipped the player off every ledge
// (the tip passes the edge, the corner then touches a 65-degree cone wall = too steep = slide).
// This moves the player's bottom ring down to just above the tip, so the bottom is (nearly) flat.
// The step height itself (controller +0x30C) is untouched, so Bethesda's step test still uses 31.
namespace Ashan::Hull
{
	// Patches the player's hull build (call sites in IDs 38281 and 78360). Call once at plugin load.
	void Install();
}
