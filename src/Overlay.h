#pragma once

// The UI renderer: one transparent Ultralight page (Data\SKSE\Plugins\AshanUI\ui\index.html) drawn over the game
// every frame. Ultralight renders on the CPU into a bitmap; only the changed rectangle is uploaded to a D3D11
// texture, which a full-screen triangle blends onto the back buffer just before the game presents.
//
// Threads: Ultralight is driven from the frame hook (the render path). Game data is read and changed only on the
// main thread (UI::MainTick). The two meet in queues here:
//   main -> page : PostScript (JavaScript, latest-wins per channel) and mouse events
//   page -> main : TakeCommands (strings the page sends with ashanSend(...))
namespace Ashan::Overlay
{
	// Hooks the D3D11 device creation and the frame end. Call at plugin load.
	void Install();

	// True once Ultralight loaded and the page finished loading (DOMReady).
	bool Ready();
	// Why the overlay is off ("" when it is on). Shown in the log and the console.
	std::string Problem();

	// Draw the page this frame? (Hidden in vanilla menus, loading screens and the main menu.)
	void SetVisible(bool a_visible);

	// Queue JavaScript for the page. With a channel, only the newest script per channel runs (state pushes).
	void PostScript(std::string a_js, const char* a_channel = nullptr);

	// Mouse, in view pixels (0..ViewWidth/Height).
	void MouseMove(int a_x, int a_y);
	void MouseButton(int a_x, int a_y, int a_button, bool a_down);  // 0 left, 1 right, 2 middle
	void MouseWheel(int a_dy);
	// Whether views take mouse positions in CSS pixels (screen / scale) or screen pixels. Set by the load-time check.
	void SetMouseInCssPixels(bool a_css);
	bool MouseInCssPixels();

	// Commands the page sent since the last call (main thread drains these).
	std::vector<std::string> TakeCommands();

	// The view's size in pixels (the back buffer size), 0 until the device exists.
	int ViewWidth();
	int ViewHeight();
}
