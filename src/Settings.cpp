#include "Settings.h"

#include <algorithm>
#include <fstream>

namespace Ashan::Settings
{
	namespace
	{
		Movement g_movement;

		std::string Trim(std::string a_text)
		{
			const auto first = a_text.find_first_not_of(" \t\r\n");
			if (first == std::string::npos) {
				return {};
			}
			const auto last = a_text.find_last_not_of(" \t\r\n");
			return a_text.substr(first, last - first + 1);
		}
	}

	void Load()
	{
		constexpr auto path = "Data/SKSE/Plugins/AshanCore.ini";
		std::ifstream  file(path);
		if (!file) {
			SKSE::log::info("settings: {} not found, using defaults", path);
		} else {
			std::string section, line;
			while (std::getline(file, line)) {
				line = Trim(line.substr(0, line.find_first_of(";#")));
				if (line.empty()) {
					continue;
				}
				if (line.front() == '[' && line.back() == ']') {
					section = line.substr(1, line.size() - 2);
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				const auto key = Trim(line.substr(0, eq));
				const auto value = Trim(line.substr(eq + 1));
				if (section == "Movement" && key == "fHavokMaxSlopeDeg") {
					try { g_movement.havokMaxSlopeDeg = std::stof(value); } catch (...) {}
				} else if (section == "Movement" && key == "bRefreshContacts") {
					g_movement.refreshContacts = value == "1" || value == "true" || value == "True";
				} else if (section == "Movement" && key == "fSlideAirWishCap") {
					try { g_movement.slideAirWishCap = std::stof(value); } catch (...) {}
				} else if (section == "Movement" && key == "fSlideAirAccel") {
					try { g_movement.slideAirAccel = std::stof(value); } catch (...) {}
				} else if (section == "Movement" && key == "bSlideFix") {
					g_movement.slideFix = value == "1" || value == "true" || value == "True";
				} else if (section == "Movement" && key == "fMaxSlopeDeg") {
					try {
						g_movement.maxSlopeDeg = std::stof(value);
					} catch (...) {
						SKSE::log::info("settings: fMaxSlopeDeg '{}' is not a number, keeping {}", value, g_movement.maxSlopeDeg);
					}
				}
			}
		}

		g_movement.maxSlopeDeg = (std::clamp)(g_movement.maxSlopeDeg, 1.0f, 90.0f);
		SKSE::log::info("settings: [Movement] fMaxSlopeDeg = {:.2f}{}", g_movement.maxSlopeDeg,
			g_movement.maxSlopeDeg >= 90.0f ? " (vanilla, slope fix off)" : "");
		g_movement.havokMaxSlopeDeg = (std::clamp)(g_movement.havokMaxSlopeDeg, 1.0f, 90.0f);
		SKSE::log::info("settings: [Movement] fHavokMaxSlopeDeg = {:.2f}", g_movement.havokMaxSlopeDeg);
		g_movement.slideAirWishCap = (std::max)(g_movement.slideAirWishCap, 0.0f);
		g_movement.slideAirAccel = (std::max)(g_movement.slideAirAccel, 0.0f);
		SKSE::log::info("settings: [Movement] bSlideFix = {}, bRefreshContacts = {}, fSlideAirWishCap = {:.1f}, fSlideAirAccel = {:.1f}",
			g_movement.slideFix ? 1 : 0, g_movement.refreshContacts ? 1 : 0, g_movement.slideAirWishCap, g_movement.slideAirAccel);
	}

	const Movement& GetMovement() { return g_movement; }
}
