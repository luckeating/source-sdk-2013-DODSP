// AshanCore - stage 1d: movement probe + slope limit + slide fix + Source air control, jump and fall damage
// (MovementProbe, Settings, SlideFix = state-handler hooks, FallDamage).
// Logs on load, prints to the console once game data has loaded, and logs the player's
// character controller from the moment game data loads, however the player enters the world
// (save, new game, or coc from the main menu).

#include "FallDamage.h"
#include "MovementProbe.h"
#include "Settings.h"
#include "SlideFix.h"

namespace
{
	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			SKSE::log::info("Game data loaded.");
			if (auto* console = RE::ConsoleLog::GetSingleton()) {
				console->Print("AshanCore %s loaded.", std::format("{}", SKSE::GetPluginVersion()).c_str());
			}
			// Start here, not on load-game/new-game: coc from the main menu sends neither (0.0.2 never sampled).
			Ashan::MovementProbe::Start();
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// Trampoline: two 5-byte call patches (fall damage) need 2 x 14 bytes.
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 64 });

	SKSE::log::info("Skyrim runtime {}", REL::Module::get().version());
	Ashan::Settings::Load();
	Ashan::SlideFix::Install();
	Ashan::FallDamage::Install();

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	}

	return true;
}
