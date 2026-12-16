#pragma once

// The UI host: owns "is the inventory open", the cursor, and which input the game still gets.
//
// It hooks the game's input dispatch (the one call every frame that hands keyboard/mouse events to the game), so it
// is also the main-thread tick for the UI: page commands are run, the HUD and inventory pushed, the vanilla HUD
// pieces we replace kept hidden.
//
// While the inventory is open (the game keeps running - Diablo 2 / S.T.A.L.K.E.R.):
//   - the mouse belongs to the page (no look, no attacks); movement keys still reach the game (WASD, jump, sneak,
//     sprint) unless bStandStillInInventory = 1,
//   - Tab / I / Escape close it, 1-9 put the hovered item on the belt.
// While it is closed: Tab or I opens it (the vanilla inventory and tween menus are not opened), 1-9 use the belt.
namespace Ashan::UI
{
	void Install();       // at plugin load (hooks)
	void OnDataLoaded();  // kDataLoaded (sinks, settings that need forms)
	void OnGameLoaded();  // kPostLoadGame / kNewGame: a save is in play (nothing touches the player before this)

	bool InventoryOpen();
	void SetInventoryOpen(bool a_open);
}
