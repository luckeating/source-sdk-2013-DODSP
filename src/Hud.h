#pragma once

// The HUD: health / stamina / mana vials, the belt, the Dark Messiah reticle, the activate prompt and the enemy's
// health, pushed to the page ~15 times a second (only when something changed). Also keeps the vanilla pieces ours
// replace hidden: meters, compass (and with it every quest marker), crosshair, activate prompt, enemy bar.
namespace Ashan::Hud
{
	void Tick(bool a_gameplay);  // main thread, every frame
	void ForcePush();            // the page (re)loaded
	void RestoreVanilla();       // the overlay failed: give the vanilla HUD back
}
