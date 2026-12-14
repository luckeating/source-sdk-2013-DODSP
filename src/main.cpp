// AshanCore - stage 1c: movement probe + player slope limit + slide fix (MovementProbe, Settings, SlideFix).
// Logs on load, prints to the console once game data has loaded, and logs the player's
// character controller from the moment game data loads, however the player enters the world
// (save, new game, or coc from the main menu). No game behaviour is changed.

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
	SKSE::Init(a_skse);

	SKSE::log::info("Skyrim runtime {}", REL::Module::get().version());
	Ashan::Settings::Load();
	Ashan::SlideFix::Install();

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	}

	return true;
}
