#include "Settings.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>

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

		bool ParseBool(const std::string& a_value) { return a_value == "1" || a_value == "true" || a_value == "True"; }

		// One table: ini key -> field. Every key in the file is listed here or reported as unknown.
		std::map<std::string, std::function<void(const std::string&)>> Keys()
		{
			auto& m = g_movement;
			auto  num = [](float& a_field) {
				return [&a_field](const std::string& a_value) {
					try {
						a_field = std::stof(a_value);
					} catch (...) {
						SKSE::log::info("settings: '{}' is not a number, keeping {}", a_value, a_field);
					}
				};
			};
			auto flag = [](bool& a_field) { return [&a_field](const std::string& a_value) { a_field = ParseBool(a_value); }; };
			return {
				{ "fMaxSlopeDeg", num(m.maxSlopeDeg) },
				{ "fHavokMaxSlopeDeg", num(m.havokMaxSlopeDeg) },
				{ "bSlideFix", flag(m.slideFix) },
				{ "bRefreshContacts", flag(m.refreshContacts) },
				{ "bAirControl", flag(m.airControl) },
				{ "fAirWishCap", num(m.airWishCap) },
				{ "fAirAccel", num(m.airAccel) },
				{ "fSlideAirWishCap", num(m.airWishCap) },  // 0.1.1 name
				{ "fSlideAirAccel", num(m.airAccel) },      // 0.1.1 name
				{ "fJumpHeight", num(m.jumpHeight) },
				{ "bSprintJump", flag(m.sprintJump) },
				{ "bSourceFallDamage", flag(m.sourceFallDamage) },
				{ "fFallSafeHeight", num(m.fallSafeHeight) },
				{ "fFallFatalHeight", num(m.fallFatalHeight) },
				{ "fFallFatalDamage", num(m.fallFatalDamage) },
				{ "fHullBottomCone", num(m.hullBottomCone) },
				{ "fCrouchHeight", num(m.crouchHeight) },
				{ "bCrouchHull", flag(m.crouchHull) },
				{ "bCrouchCamera", flag(m.crouchCamera) },
				{ "fCrouchEyeHeight", num(m.crouchEyeHeight) },
				{ "fCrouchCamTime", num(m.crouchCamTime) },
				{ "bSourceGravity", flag(m.sourceGravity) },
				{ "fGravity", num(m.gravity) },
				{ "bSourceGroundMove", flag(m.sourceGroundMove) },
				{ "bDirectInput", flag(m.directInput) },
				{ "fGroundFriction", num(m.groundFriction) },
				{ "fGroundAccel", num(m.groundAccel) },
				{ "fStopSpeed", num(m.stopSpeed) },
				{ "fSpeedRun", num(m.speedRun) },
				{ "fSpeedWalk", num(m.speedWalk) },
				{ "fSpeedSprint", num(m.speedSprint) },
				{ "fSpeedSneak", num(m.speedSneak) },
				{ "fBackSpeedMult", num(m.backSpeedMult) },
			};
		}
	}

	void Load()
	{
		constexpr auto path = "Data/SKSE/Plugins/AshanCore.ini";
		std::ifstream  file(path);
		if (!file) {
			SKSE::log::info("settings: {} not found, using defaults", path);
		} else {
			const auto  keys = Keys();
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
				if (eq == std::string::npos || section != "Movement") {
					continue;
				}
				const auto key = Trim(line.substr(0, eq));
				if (const auto it = keys.find(key); it != keys.end()) {
					it->second(Trim(line.substr(eq + 1)));
				} else {
					SKSE::log::info("settings: unknown key [Movement] {} ignored", key);
				}
			}
		}

		auto& m = g_movement;
		m.maxSlopeDeg = (std::clamp)(m.maxSlopeDeg, 1.0f, 90.0f);
		m.havokMaxSlopeDeg = (std::clamp)(m.havokMaxSlopeDeg, 1.0f, 90.0f);
		m.airWishCap = (std::max)(m.airWishCap, 0.0f);
		m.airAccel = (std::max)(m.airAccel, 0.0f);
		m.jumpHeight = (std::clamp)(m.jumpHeight, 0.0f, 1000.0f);
		m.fallSafeHeight = (std::max)(m.fallSafeHeight, 0.0f);
		m.fallFatalHeight = (std::max)(m.fallFatalHeight, m.fallSafeHeight + 1.0f);
		m.fallFatalDamage = (std::max)(m.fallFatalDamage, 0.0f);
		m.hullBottomCone = (std::min)(m.hullBottomCone, 40.0f);
		m.crouchHeight = (std::clamp)(m.crouchHeight, 40.0f, 120.0f);
		m.gravity = (std::clamp)(m.gravity, 100.0f, 5000.0f);
		m.groundFriction = (std::clamp)(m.groundFriction, 0.0f, 50.0f);
		m.groundAccel = (std::clamp)(m.groundAccel, 0.1f, 100.0f);
		m.stopSpeed = (std::max)(m.stopSpeed, 0.0f);
		for (float* v : { &m.speedRun, &m.speedWalk, &m.speedSprint, &m.speedSneak }) {
			*v = (std::clamp)(*v, 1.0f, 2000.0f);
		}
		m.backSpeedMult = (std::clamp)(m.backSpeedMult, 0.1f, 1.0f);
		m.crouchEyeHeight = (std::clamp)(m.crouchEyeHeight, 10.0f, 150.0f);
		m.crouchCamTime = (std::clamp)(m.crouchCamTime, 0.0f, 2.0f);

		SKSE::log::info("settings: [Movement] fMaxSlopeDeg = {:.2f}{}, fHavokMaxSlopeDeg = {:.2f}", m.maxSlopeDeg,
			m.maxSlopeDeg >= 90.0f ? " (vanilla, slope fix off)" : "", m.havokMaxSlopeDeg);
		SKSE::log::info("settings: [Movement] bSlideFix = {}, bRefreshContacts = {}, bAirControl = {}, fAirWishCap = {:.1f}, fAirAccel = {:.1f}",
			m.slideFix ? 1 : 0, m.refreshContacts ? 1 : 0, m.airControl ? 1 : 0, m.airWishCap, m.airAccel);
		SKSE::log::info("settings: [Movement] fJumpHeight = {:.1f}{}, bSourceFallDamage = {}, fFallSafeHeight = {:.0f}, fFallFatalHeight = {:.0f}, fFallFatalDamage = {:.0f}",
			m.jumpHeight, m.jumpHeight > 0.0f ? "" : " (vanilla)", m.sourceFallDamage ? 1 : 0, m.fallSafeHeight, m.fallFatalHeight,
			m.fallFatalDamage);
		SKSE::log::info("settings: [Movement] bSprintJump = {}, bCrouchHull = {}, fCrouchHeight = {:.0f}", m.sprintJump ? 1 : 0, m.crouchHull ? 1 : 0, m.crouchHeight);
		SKSE::log::info("settings: [Movement] bCrouchCamera = {}, fCrouchEyeHeight = {:.0f}, fCrouchCamTime = {:.2f}", m.crouchCamera ? 1 : 0,
			m.crouchEyeHeight, m.crouchCamTime);
		SKSE::log::info("settings: [Movement] fHullBottomCone = {:.1f}{}, bSourceGravity = {}, fGravity = {:.0f}",
			m.hullBottomCone, m.hullBottomCone < 0.0f ? " (vanilla hull)" : "", m.sourceGravity ? 1 : 0, m.gravity);
		SKSE::log::info("settings: [Movement] bDirectInput = {}", m.directInput ? 1 : 0);
		SKSE::log::info("settings: [Movement] bSourceGroundMove = {}, friction {:.1f}, accel {:.1f}, stop speed {:.0f}; speeds run {:.0f} walk {:.0f} sprint {:.0f} sneak {:.0f} back x{:.2f}",
			m.sourceGroundMove ? 1 : 0, m.groundFriction, m.groundAccel, m.stopSpeed, m.speedRun, m.speedWalk, m.speedSprint, m.speedSneak,
			m.backSpeedMult);
	}

	const Movement& GetMovement() { return g_movement; }
}
