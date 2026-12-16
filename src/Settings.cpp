#include "Settings.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>

namespace Ashan::Settings
{
	namespace
	{
		Movement  g_movement;
		UI        g_ui;
		Character g_char;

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
				{ "bSourceStepRule", flag(m.sourceStepRule) },
				{ "fStepHeight", num(m.stepHeight) },
				{ "fGroundFriction", num(m.groundFriction) },
				{ "fGroundAccel", num(m.groundAccel) },
				{ "fStopSpeed", num(m.stopSpeed) },
				{ "fSpeedRun", num(m.speedRun) },
				{ "fSpeedWalk", num(m.speedWalk) },
				{ "fSpeedSprint", num(m.speedSprint) },
				{ "fSpeedSneak", num(m.speedSneak) },
				{ "fBackSpeedMult", num(m.backSpeedMult) },
				{ "fBhopCap", num(m.bhopCap) },
				{ "bDuckJump", flag(m.duckJump) },
				{ "bCrouchSlide", flag(m.crouchSlide) },
				{ "fCrouchSlideEnter", num(m.crouchSlideEnter) },
				{ "fCrouchSlideFriction", num(m.crouchSlideFriction) },
				{ "bMantle", flag(m.mantle) },
				{ "fMantleMinHeight", num(m.mantleMinHeight) },
				{ "fMantleMaxHeight", num(m.mantleMaxHeight) },
				{ "fMantleRiseSpeed", num(m.mantleRiseSpeed) },
				{ "fMantleForwardSpeed", num(m.mantleForwardSpeed) },
				{ "bClimb", flag(m.climb) },
				{ "fClimbSpeed", num(m.climbSpeed) },
				{ "fLadderJumpSpeed", num(m.ladderJumpSpeed) },
				{ "bSourceSwim", flag(m.sourceSwim) },
				{ "bLandingDip", flag(m.landingDip) },
				{ "bStairSmooth", flag(m.stairSmooth) },
				{ "iAutopilotKey", [&m](const std::string& a_value) {
					 try {
						 m.autopilotKey = static_cast<std::uint32_t>(std::stoul(a_value, nullptr, 0));
					 } catch (...) {
						 SKSE::log::info("settings: '{}' is not a key code", a_value);
					 }
				 } },
			};
		}

		std::map<std::string, std::function<void(const std::string&)>> UiKeys()
		{
			auto& u = g_ui;
			auto  num = [](float& a_field) {
				return [&a_field](const std::string& a_value) {
					try {
						a_field = std::stof(a_value);
					} catch (...) {
						SKSE::log::info("settings: '{}' is not a number, keeping {}", a_value, a_field);
					}
				};
			};
			auto inum = [](int& a_field) {
				return [&a_field](const std::string& a_value) {
					try {
						a_field = std::stoi(a_value, nullptr, 0);
					} catch (...) {
						SKSE::log::info("settings: '{}' is not a whole number, keeping {}", a_value, a_field);
					}
				};
			};
			auto flag = [](bool& a_field) { return [&a_field](const std::string& a_value) { a_field = ParseBool(a_value); }; };
			return {
				{ "bEnable", flag(u.enable) },
				{ "iGridWidth", inum(u.gridWidth) },
				{ "iGridHeight", inum(u.gridHeight) },
				{ "bGridCarryRule", flag(u.gridCarryRule) },
				{ "bKeysTakeSpace", flag(u.keysTakeSpace) },
				{ "bStandStillInInventory", flag(u.standStillInInventory) },
				{ "fCursorSpeed", num(u.cursorSpeed) },
				{ "bHideVanillaHud", flag(u.hideVanillaHud) },
				{ "fTooltipDelay", num(u.tooltipDelay) },
				{ "fCompareDelay", num(u.compareDelay) },
				{ "iSelfTestKey", [&u](const std::string& a_value) {
					 try {
						 u.selfTestKey = static_cast<std::uint32_t>(std::stoul(a_value, nullptr, 0));
					 } catch (...) {
						 SKSE::log::info("settings: '{}' is not a key code", a_value);
					 }
				 } },
			};
		}

		std::map<std::string, std::function<void(const std::string&)>> CharKeys()
		{
			auto& c = g_char;
			auto  num = [](float& a_field) {
				return [&a_field](const std::string& a_value) {
					try {
						a_field = std::stof(a_value);
					} catch (...) {
						SKSE::log::info("settings: '{}' is not a number, keeping {}", a_value, a_field);
					}
				};
			};
			auto inum = [](int& a_field) {
				return [&a_field](const std::string& a_value) {
					try {
						a_field = std::stoi(a_value, nullptr, 0);
					} catch (...) {
						SKSE::log::info("settings: '{}' is not a whole number, keeping {}", a_value, a_field);
					}
				};
			};
			auto flag = [](bool& a_field) { return [&a_field](const std::string& a_value) { a_field = ParseBool(a_value); }; };
			return {
				{ "bEnable", flag(c.enable) },
				{ "bOffHandRules", flag(c.offHandRules) },
				{ "bSyncVanillaLevel", flag(c.syncVanillaLevel) },
				{ "bXPMessages", flag(c.xpMessages) },
				{ "fHealthScale", num(c.healthScale) },
				{ "fMagickaScale", num(c.magickaScale) },
				{ "fStaminaBase", num(c.staminaBase) },
				{ "fStaminaPerLevel", num(c.staminaPerLevel) },
				{ "fStaminaPerEndurance", num(c.staminaPerEndurance) },
				{ "fVanillaBase", num(c.vanillaBase) },
				{ "fVanillaPerPoint", num(c.vanillaPerPoint) },
				{ "fVanillaPerAccuracy", num(c.vanillaPerAccuracy) },
				{ "fArmourPerPoint", num(c.armourPerPoint) },
				{ "fDamagePerPoint", num(c.damagePerPoint) },
				{ "fMightDamage", num(c.mightDamage) },
				{ "fRecoveryPerPoint", num(c.recoveryPerPoint) },
				{ "fSpeedRecovery", num(c.speedRecovery) },
				{ "fRecoveryCap", num(c.recoveryCap) },
				{ "fLuckResist", num(c.luckResist) },
				{ "fXPKillScale", num(c.xpKillScale) },
				{ "fXPKillExponent", num(c.xpKillExponent) },
				{ "fXPQuest", num(c.xpQuest) },
				{ "fXPDiscover", num(c.xpDiscover) },
				{ "iCreationBudget", inum(c.creationBudget) },
				{ "iStartSkillPoints", inum(c.startSkillPoints) },
				{ "iLearnGold", inum(c.learnGold) },
				{ "iExpertGold", inum(c.expertGold) },
				{ "iMasterGold", inum(c.masterGold) },
				{ "iGrandmasterGold", inum(c.grandGold) },
				{ "iTrainGoldPerLevel", inum(c.trainGoldPerLevel) },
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
			const auto  uiKeys = UiKeys();
			const auto  charKeys = CharKeys();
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
				if (eq == std::string::npos || (section != "Movement" && section != "UI" && section != "Character")) {
					continue;
				}
				const auto  key = Trim(line.substr(0, eq));
				const auto& table = section == "UI" ? uiKeys : section == "Character" ? charKeys : keys;
				if (const auto it = table.find(key); it != table.end()) {
					it->second(Trim(line.substr(eq + 1)));
				} else {
					SKSE::log::info("settings: unknown key [{}] {} ignored", section, key);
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
		m.bhopCap = (std::clamp)(m.bhopCap, 0.0f, 10.0f);
		m.stepHeight = (std::clamp)(m.stepHeight, 0.0f, 64.0f);
		m.crouchSlideEnter = (std::clamp)(m.crouchSlideEnter, 50.0f, 2000.0f);
		m.crouchSlideFriction = (std::clamp)(m.crouchSlideFriction, 0.0f, 20.0f);
		m.mantleMinHeight = (std::clamp)(m.mantleMinHeight, 0.0f, 100.0f);
		m.mantleMaxHeight = (std::clamp)(m.mantleMaxHeight, m.mantleMinHeight + 1.0f, 400.0f);
		m.mantleRiseSpeed = (std::clamp)(m.mantleRiseSpeed, 50.0f, 2000.0f);
		m.mantleForwardSpeed = (std::clamp)(m.mantleForwardSpeed, 50.0f, 1000.0f);
		m.climbSpeed = (std::clamp)(m.climbSpeed, 20.0f, 2000.0f);
		m.ladderJumpSpeed = (std::clamp)(m.ladderJumpSpeed, 0.0f, 2000.0f);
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
		SKSE::log::info("settings: [Movement] bDirectInput = {}, bSourceStepRule = {}", m.directInput ? 1 : 0, m.sourceStepRule ? 1 : 0);
		SKSE::log::info("settings: [Movement] bSourceGroundMove = {}, friction {:.1f}, accel {:.1f}, stop speed {:.0f}; speeds run {:.0f} walk {:.0f} sprint {:.0f} sneak {:.0f} back x{:.2f}",
			m.sourceGroundMove ? 1 : 0, m.groundFriction, m.groundAccel, m.stopSpeed, m.speedRun, m.speedWalk, m.speedSprint, m.speedSneak,
			m.backSpeedMult);
		SKSE::log::info("settings: [Movement] fBhopCap = {:.2f}, bDuckJump = {}, bCrouchSlide = {} (enter {:.0f}, friction {:.2f}), bMantle = {} ({:.0f}..{:.0f} u)",
			m.bhopCap, m.duckJump ? 1 : 0, m.crouchSlide ? 1 : 0, m.crouchSlideEnter, m.crouchSlideFriction, m.mantle ? 1 : 0, m.mantleMinHeight,
			m.mantleMaxHeight);
		SKSE::log::info("settings: [Movement] bClimb = {} (speed {:.0f}, jump-off {:.0f}), bSourceSwim = {}, bLandingDip = {}, bStairSmooth = {}, iAutopilotKey = 0x{:X}",
			m.climb ? 1 : 0, m.climbSpeed, m.ladderJumpSpeed, m.sourceSwim ? 1 : 0, m.landingDip ? 1 : 0, m.stairSmooth ? 1 : 0, m.autopilotKey);

		auto& u = g_ui;
		u.gridWidth = (std::clamp)(u.gridWidth, 4, 30);
		u.gridHeight = (std::clamp)(u.gridHeight, 3, 20);
		u.cursorSpeed = (std::clamp)(u.cursorSpeed, 0.1f, 10.0f);
		u.tooltipDelay = (std::clamp)(u.tooltipDelay, 0.0f, 3.0f);
		u.compareDelay = (std::clamp)(u.compareDelay, 0.0f, 10.0f);
		SKSE::log::info("settings: [UI] bEnable = {}, grid {} x {}, bGridCarryRule = {}, bKeysTakeSpace = {}, bStandStillInInventory = {}, fCursorSpeed = {:.2f}, bHideVanillaHud = {}, iSelfTestKey = 0x{:X}, fTooltipDelay = {:.2f}, fCompareDelay = {:.2f}",
			u.enable ? 1 : 0, u.gridWidth, u.gridHeight, u.gridCarryRule ? 1 : 0, u.keysTakeSpace ? 1 : 0, u.standStillInInventory ? 1 : 0,
			u.cursorSpeed, u.hideVanillaHud ? 1 : 0, u.selfTestKey, u.tooltipDelay, u.compareDelay);

		auto& c = g_char;
		if (!u.enable && c.enable) {
			c.enable = false;  // the character lives in the UI's pages; no UI, no character system
			SKSE::log::info("settings: [Character] needs [UI] bEnable = 1 - character system off");
		}
		c.healthScale = (std::clamp)(c.healthScale, 0.1f, 50.0f);
		c.magickaScale = (std::clamp)(c.magickaScale, 0.1f, 50.0f);
		c.vanillaBase = (std::clamp)(c.vanillaBase, 0.0f, 100.0f);
		c.vanillaPerPoint = (std::clamp)(c.vanillaPerPoint, 0.0f, 20.0f);
		c.recoveryCap = (std::clamp)(c.recoveryCap, 1.0f, 3.0f);
		c.xpKillExponent = (std::clamp)(c.xpKillExponent, 0.5f, 3.0f);
		c.creationBudget = (std::clamp)(c.creationBudget, 0, 200);
		c.startSkillPoints = (std::clamp)(c.startSkillPoints, 0, 200);
		SKSE::log::info("settings: [Character] bEnable = {}, bOffHandRules = {}, bSyncVanillaLevel = {}, health x{:.2f}, magicka x{:.2f}, vanilla skills {:.0f} + {:.1f}/pt, armour {:.1f}/pt, xp kill {:.0f} x L^{:.2f}, quest {:.0f}, discover {:.0f}, budget {}, gold learn {} / {} / {} / {}, training {}/level",
			c.enable ? 1 : 0, c.offHandRules ? 1 : 0, c.syncVanillaLevel ? 1 : 0, c.healthScale, c.magickaScale, c.vanillaBase, c.vanillaPerPoint,
			c.armourPerPoint, c.xpKillScale, c.xpKillExponent, c.xpQuest, c.xpDiscover, c.creationBudget, c.learnGold, c.expertGold, c.masterGold,
			c.grandGold, c.trainGoldPerLevel);
	}

	const Movement&  GetMovement() { return g_movement; }
	const UI&        GetUI() { return g_ui; }
	const Character& GetCharacter() { return g_char; }
}
