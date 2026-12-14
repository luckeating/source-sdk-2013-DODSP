// AshanCore - stage 1a: read-only movement probe (see MovementProbe.cpp).
// Logs on load, prints to the console once game data has loaded, and logs the player's
// character controller once a save is loaded. No game behaviour is changed.

#include "MovementProbe.h"

namespace
{
	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			SKSE::log::info("Game data loaded.");
			if (auto* console = RE::ConsoleLog::GetSingleton()) {
				console->Print("AshanCore %s loaded.", std::format("{}", SKSE::GetPluginVersion()).c_str());
			}
		}

		if (a_msg && (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame)) {
			Ashan::MovementProbe::Start();
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);

	SKSE::log::info("Skyrim runtime {}", REL::Module::get().version());

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	}

	return true;
}
