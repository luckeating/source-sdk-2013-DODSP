// AshanCore 0.5.0 - the character: Might and Magic VII's classes, attributes, skills and ranks, experience and
// training halls (Character, CoSave), the Character tab and creation page, Dark Messiah's iron-and-ice colours.
// AshanCore 0.4.0 - engraved band tabs (Pack / Character; Spells, Journal, Map later), character strip and sheet,
// item box pinned to the hovered item with a worn-item comparison (Shift or a short dwell).
// AshanCore 0.3.0 - the UI rebuild: our own inventory (Diablo 2 grid, live, Dark Messiah art) and HUD, drawn by
// Ultralight (Overlay, UI, Inventory, Hud, ItemRules, SelfTest).
// 0.2.0 - stage 2: the full Source / Dark Messiah movement set (ladders, ropes, mantle, swimming, crouch
// slide, duck-jump, bunny-hop cap, view effects) plus the in-game autopilot test suite. Stage 1e: Source/Dark Messiah movement for the player: slope limit + slides, air control, jump, gravity,
// ground friction/acceleration and DM speeds (SlideFix = state-handler hooks), fall damage (FallDamage), flat-bottom
// hull and crouch hull (Hull), crouch camera (CrouchCam), and the movement probe (MovementProbe).
// Logs on load, prints to the console once game data has loaded, and logs the player's
// character controller from the moment game data loads, however the player enters the world
// (save, new game, or coc from the main menu).

#include "Autopilot.h"
#include "CoSave.h"
#include "CrouchCam.h"
#include "FallDamage.h"
#include "CrashLog.h"
#include "Hull.h"
#include "Inventory.h"
#include "MovementProbe.h"
#include "Moves.h"
#include "Settings.h"
#include "SlideFix.h"
#include "UI.h"

namespace
{
	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame)) {
			Ashan::UI::OnGameLoaded();
		}
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			SKSE::log::info("Game data loaded.");
			if (auto* console = RE::ConsoleLog::GetSingleton()) {
				console->Print("AshanCore %s loaded.", std::format("{}", SKSE::GetPluginVersion()).c_str());
			}
			// Start here, not on load-game/new-game: coc from the main menu sends neither (0.0.2 never sampled).
			Ashan::MovementProbe::Start();
			Ashan::SlideFix::InstallInputWatch();
			Ashan::Autopilot::Install();
			Ashan::UI::OnDataLoaded();
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// Trampoline: 5-byte call/branch patches, 14 bytes each (fall damage x2, hull x2, slide fix x3, UI: D3D init,
	// frame end, input dispatch, IsOverEncumbered) - 11 x 14 = 154; room to spare.
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 256 });

	SKSE::log::info("Skyrim runtime {}", REL::Module::get().version());
	Ashan::CrashLog::Install();
	Ashan::Settings::Load();
	Ashan::SlideFix::Install();
	Ashan::FallDamage::Install();
	Ashan::Hull::Install();
	Ashan::CrouchCam::Install();
	Ashan::Moves::Install();
	Ashan::UI::Install();
	Ashan::Inv::Install();
	Ashan::CoSave::Install();

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	}

	return true;
}
