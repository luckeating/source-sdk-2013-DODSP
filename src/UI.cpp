#include "UI.h"

#include "Character.h"
#include "Hud.h"
#include "Sounds.h"
#include "Inventory.h"
#include "Magic.h"
#include "Overlay.h"
#include "SelfTest.h"
#include "Settings.h"

#include <atomic>

namespace Ashan::UI
{
	namespace
	{
		std::atomic<bool> g_open{ false };
		std::atomic<bool> g_gameLoaded{ false };  // been in the world at least once (log line only)
		bool              g_inWorld = false;      // this frame: player in the world, no main menu / loading screen
		float             g_cx = 0, g_cy = 0;  // cursor, view pixels
		std::string       g_hovered;           // unit under the cursor (the page reports it)
		bool              g_gameHeld[3]{};     // mouse buttons the game saw go down (it must also see them go up)
		bool              g_problemShown = false;
		constexpr std::uint32_t kBookKey = 0x30;  // B: hold to raise the spell book (Magic)

		// In a game: the player is in the world and neither the main menu nor a loading screen is up. (Not "a save was
		// loaded": coc from the main menu sends no load/new-game message - 0.3.1 waited for one and never started.)
		bool InWorld()
		{
			auto* ui = RE::UI::GetSingleton();
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!ui || !player || !player->Is3DLoaded()) {
				return false;
			}
			if (ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				return false;
			}
			if (!g_gameLoaded.exchange(true)) {
				SKSE::log::info("ui: in the world - the pack and HUD start");
			}
			return true;
		}

		// The game is being played: no vanilla menu that pauses, owns the cursor or is modal, player in the world.
		bool GameplayContext()
		{
			auto* ui = RE::UI::GetSingleton();
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!g_inWorld || !ui || !player || ui->GameIsPaused()) {
				return false;
			}
			for (const auto& m : ui->menuStack) {
				if (m && (m->PausesGame() || m->UsesCursor() || m->Modal())) {
					return false;
				}
			}
			return true;
		}

		std::vector<std::string> Split(const std::string& a_s)
		{
			std::vector<std::string> out;
			size_t                   start = 0;
			while (true) {
				const auto p = a_s.find('|', start);
				out.push_back(a_s.substr(start, p == std::string::npos ? std::string::npos : p - start));
				if (p == std::string::npos) {
					break;
				}
				start = p + 1;
			}
			return out;
		}

		void PushConfig()
		{
			const auto& u = Settings::GetUI();
			Overlay::PostScript(std::format("window.AshanUI && AshanUI.config({{\"gridW\":{},\"gridH\":{},\"open\":{},\"version\":\"{}\",\"tipDelay\":{},\"cmpDelay\":{}}});",
				u.gridWidth, u.gridHeight, g_open.load() ? "true" : "false", std::format("{}", SKSE::GetPluginVersion()),
				static_cast<int>(u.tooltipDelay * 1000.0f), static_cast<int>(u.compareDelay * 1000.0f)), "config");
		}

		void RunPageCommands()
		{
			for (const auto& c : Overlay::TakeCommands()) {
				const auto p = Split(c);
				const auto& verb = p[0];
				if (verb == "ready") {
					SKSE::log::info("ui: page says ready");
					PushConfig();
					Hud::ForcePush();
					Inv::RequestPush();
					Char::OnPageReady();
					Magic::OnPageReady();
					// Mouse check: put the pointer at the middle of the screen and ask the page where it landed.
					Overlay::MouseMove(Overlay::ViewWidth() / 2, Overlay::ViewHeight() / 2);
					Overlay::PostScript("window.AshanUI && AshanUI.calib();", "calib");
				} else if (verb == "calib" && p.size() > 2) {
					// calib|clientX|innerWidth: 0.5 = right. Otherwise the view wants screen pixels, not CSS pixels.
					try {
						const double f = std::stod(p[1]) / (std::max)(1.0, std::stod(p[2]));
						const bool   css = Overlay::MouseInCssPixels();
						static int tries = 0;  // one switch at most (a page that can't be calibrated stays as is)
						if (std::abs(f - 0.5) > 0.04 && tries++ == 0) {
							Overlay::SetMouseInCssPixels(!css);
							SKSE::log::info("ui: mouse check {:.3f} of the width (want 0.5) - switching to {} pixels", f, css ? "screen" : "CSS");
							Overlay::MouseMove(Overlay::ViewWidth() / 2, Overlay::ViewHeight() / 2);
							Overlay::PostScript("window.AshanUI && AshanUI.calib();", "calib");
						} else {
							SKSE::log::info("ui: mouse check ok ({:.3f}, {} pixels)", f, css ? "CSS" : "screen");
						}
					} catch (...) {
					}
				} else if (verb == "close") {
					SetInventoryOpen(false);
				} else if (verb == "hover") {
					g_hovered = p.size() > 1 ? p[1] : "";
				} else if (verb == "log") {
					SKSE::log::info("ui page: {}", c.substr(4));
				} else if (verb == "test") {
					SelfTest::OnPageReport(c);
				} else if (verb == "char") {
					Char::Command(p);
				} else if (verb == "mag") {
					Magic::Command(p);
					Inv::RequestPush();
				} else {
					Inv::Command(p);
				}
			}
		}

		void MainTick()
		{
			g_inWorld = InWorld();
			const bool ctx = GameplayContext();
			if (g_open && !ctx) {
				SetInventoryOpen(false);  // a vanilla menu (dialogue, container, console...) took over
			}
			Overlay::SetVisible(ctx);
			if (!Overlay::Ready() && !g_problemShown) {
				const auto p = Overlay::Problem();
				if (p.starts_with("UI off")) {
					g_problemShown = true;
					Hud::RestoreVanilla();
					if (auto* con = RE::ConsoleLog::GetSingleton()) {
						con->Print("AshanCore: %s", p.c_str());
					}
				}
			}
			RunPageCommands();
			if (!g_inWorld) {
				return;  // main menu / loading: the player and the HUD movie are not ours to touch yet
			}
			static bool first = true;
			if (first) {
				first = false;
				SKSE::log::info("ui: first in-game tick");
			}
			Inv::Tick();
			Char::Tick();
			Magic::Tick();
			Sounds::Tick();
			Hud::Tick(ctx);
			SelfTest::Tick();
		}

		bool IsPassThroughWhileOpen(const RE::ButtonEvent* a_b)
		{
			auto*       ue = RE::UserEvents::GetSingleton();
			const auto& e = a_b->QUserEvent();
			if (e == ue->console || e == ue->screenshot || e == ue->quicksave || e == ue->quickload) {
				return true;
			}
			if (Settings::GetUI().standStillInInventory) {
				return false;
			}
			return e == ue->forward || e == ue->back || e == ue->strafeLeft || e == ue->strafeRight || e == ue->jump || e == ue->sneak ||
			       e == ue->sprint || e == ue->run || e == ue->toggleRun;
		}

		// Returns true when the event is kept for the game.
		bool Filter(RE::InputEvent* a_e)
		{
			if (!Overlay::Ready() || (!g_open && !GameplayContext())) {
				return true;  // no UI, or not playing (menus, main menu, loading): the vanilla game, untouched
			}
			auto* ue = RE::UserEvents::GetSingleton();
			const auto type = a_e->GetEventType();
			if (type == RE::INPUT_EVENT_TYPE::kButton) {
				auto*      b = a_e->AsButtonEvent();
				const auto dev = b->GetDevice();
				const auto code = b->GetIDCode();
				if (!g_open) {
					// ---- magic (Magic.h): the wheel steps the active pages, B raises the book, the attack buttons
					// read a lit scroll and wait out the recovery. Downs only: an up the game expects always passes.
					const auto qe = b->QUserEvent();
					const bool castBtn = qe == ue->leftAttack;
					const bool attackBtn = castBtn || qe == ue->rightAttack;
					if (dev == RE::INPUT_DEVICE::kMouse && (code == 8 || code == 9)) {
						if (b->IsDown() && Magic::Wheel(code == 8 ? -1 : 1)) {
							return false;
						}
						return true;
					}
					if (dev == RE::INPUT_DEVICE::kKeyboard && code == kBookKey) {
						if (b->IsDown()) {
							Magic::BookKey(true);
						} else if (b->IsUp()) {
							Magic::BookKey(false);
						}
						return false;
					}
					if (attackBtn && b->IsDown()) {
						if (Magic::ScrollAttack() || Magic::BookUp() || (castBtn && Magic::AttackBlocked())) {
							return false;  // taken: never marked as seen by the game
						}
					}
					if (castBtn) {
						if (b->IsDown()) {
							Magic::CastHeld(true);
						} else if (b->IsUp()) {
							Magic::CastHeld(false);
						}
					}
					if (dev == RE::INPUT_DEVICE::kMouse && code < 3) {
						if (b->IsDown()) {
							g_gameHeld[code] = true;
						} else if (b->IsUp()) {
							g_gameHeld[code] = false;
						}
					}
					if (dev == RE::INPUT_DEVICE::kKeyboard && b->IsDown()) {
						if (code == Settings::GetUI().selfTestKey && code != 0) {
							SelfTest::Toggle();
							return false;
						}
						if (b->QUserEvent() == ue->tweenMenu || b->QUserEvent() == ue->quickInventory) {
							SetInventoryOpen(true);
							return false;
						}
						if (code >= 0x02 && code <= 0x0A) {  // 1..9
							Inv::UseBelt(static_cast<int>(code) - 0x02);
							return false;
						}
					}
					if (dev == RE::INPUT_DEVICE::kKeyboard && code >= 0x02 && code <= 0x0A) {
						return false;  // the vanilla hotkeys (favourites) never see the belt keys
					}
					return true;
				}
				// --- inventory open ---
				if (dev == RE::INPUT_DEVICE::kMouse) {
					if (code < 3) {
						if (b->IsDown()) {
							Overlay::MouseButton(static_cast<int>(g_cx), static_cast<int>(g_cy), static_cast<int>(code), true);
						} else if (b->IsUp()) {
							Overlay::MouseButton(static_cast<int>(g_cx), static_cast<int>(g_cy), static_cast<int>(code), false);
							if (g_gameHeld[code]) {
								g_gameHeld[code] = false;
								return true;  // the game saw this button go down before the menu opened
							}
						}
					} else if (code == 8 || code == 9) {
						if (b->IsDown()) {
							Overlay::MouseWheel(code == 8 ? 120 : -120);
						}
					}
					return false;
				}
				if (dev == RE::INPUT_DEVICE::kKeyboard) {
					if ((code == 0x2A || code == 0x36) && (b->IsDown() || b->IsUp())) {
						// Shift shows the worn item's box at once (the page's comparison); the game still gets it.
						Overlay::PostScript(b->IsDown() ? "window.AshanUI && AshanUI.shift(true);" : "window.AshanUI && AshanUI.shift(false);", "shift");
					}
					if (b->IsDown()) {
						if (code == 0x01 || b->QUserEvent() == ue->tweenMenu || b->QUserEvent() == ue->quickInventory) {
							SetInventoryOpen(false);
							return false;
						}
						if (code >= 0x02 && code <= 0x0A) {
							if (!g_hovered.empty()) {
								Inv::AssignBelt(static_cast<int>(code) - 0x02, g_hovered);
							}
							return false;
						}
					}
					return IsPassThroughWhileOpen(b) || b->IsUp();  // ups pass so no key sticks down in the game
				}
				return false;
			}
			if (!g_open) {
				return true;
			}
			if (type == RE::INPUT_EVENT_TYPE::kMouseMove) {
				auto*       m = static_cast<RE::MouseMoveEvent*>(a_e);
				const float s = Settings::GetUI().cursorSpeed;
				const float w = static_cast<float>((std::max)(1, Overlay::ViewWidth()));
				const float h = static_cast<float>((std::max)(1, Overlay::ViewHeight()));
				g_cx = (std::clamp)(g_cx + m->mouseInputX * s, 0.0f, w - 1.0f);
				g_cy = (std::clamp)(g_cy + m->mouseInputY * s, 0.0f, h - 1.0f);
				Overlay::MouseMove(static_cast<int>(g_cx), static_cast<int>(g_cy));
				return false;
			}
			if (type == RE::INPUT_EVENT_TYPE::kThumbstick) {
				return a_e->QUserEvent() != ue->look && !Settings::GetUI().standStillInInventory;
			}
			return false;  // char events and the rest belong to the page while it is open
		}

		struct InputHook
		{
			static void thunk(RE::BSTEventSource<RE::InputEvent*>* a_dispatcher, RE::InputEvent* const* a_events)
			{
				MainTick();
				RE::InputEvent* head = a_events ? *a_events : nullptr;
				if (head && Settings::GetUI().enable) {
					// Rebuild the chain without the events the page took.
					RE::InputEvent*  newHead = nullptr;
					RE::InputEvent** tail = &newHead;
					for (auto* e = head; e;) {
						auto* next = e->next;
						if (Filter(e)) {
							*tail = e;
							tail = &e->next;
						}
						e = next;
					}
					*tail = nullptr;
					RE::InputEvent* const filtered = newHead;
					func(a_dispatcher, &filtered);
					return;
				}
				func(a_dispatcher, a_events);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Install()
	{
		if (!Settings::GetUI().enable) {
			SKSE::log::info("ui: [UI] bEnable = 0, vanilla menus and HUD");
			return;
		}
		Overlay::Install();
		// BSInputDeviceManager poll (68617) -> its event dispatch at +0x7B (the per-frame call that hands the frame's
		// input to every sink; Wheeler / SmoothCam-style input interception sits here).
		const REL::Relocation<std::uintptr_t> site{ REL::ID(68617), 0x7B };
		InputHook::func = SKSE::GetTrampoline().write_call<5>(site.address(), InputHook::thunk);
		SKSE::log::info("ui: input hook installed");
	}

	void OnDataLoaded()
	{
		if (!Settings::GetUI().enable) {
			return;
		}
		Magic::OnDataLoaded();
		Inv::OnDataLoaded();
		Char::OnDataLoaded();
		Sounds::Load();
	}

	void OnGameLoaded()
	{
		SKSE::log::info("ui: game loaded");
	}

	bool InventoryOpen() { return g_open.load(); }

	void SetInventoryOpen(bool a_open)
	{
		if (a_open == g_open.load()) {
			return;
		}
		if (a_open && !Overlay::Ready()) {
			return;
		}
		g_open = a_open;
		if (a_open) {
			// The cursor starts over the pack, on the right half (the left half is the running game).
			g_cx = Overlay::ViewWidth() * 0.72f;
			g_cy = Overlay::ViewHeight() * 0.5f;
			Overlay::MouseMove(static_cast<int>(g_cx), static_cast<int>(g_cy));
			Inv::OnMenuOpened();
			Char::OnMenuOpened();
		} else {
			g_hovered.clear();
			Inv::OnMenuClosed();
		}
		Overlay::PostScript(std::string("window.AshanUI && AshanUI.setOpen(") + (a_open ? "true" : "false") + ");", "open");
		SKSE::log::info("ui: inventory {}", a_open ? "opened" : "closed");
	}
}
