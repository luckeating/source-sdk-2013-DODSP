// AshanCore - stage 0: proves the build pipeline. Logs on load and prints to the console
// once game data has loaded. No game behaviour is changed.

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
