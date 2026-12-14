#pragma once

// AshanCore settings, read once from Data/SKSE/Plugins/AshanCore.ini.
// Missing file or key = the default below. Source numbers are scaled to Skyrim by player height:
// 128 / 72 = 1.778 game units per Hammer unit.
namespace Ashan::Settings
{
	struct Movement
	{
		// Steepest surface the player counts as ground, in degrees. Owns Bethesda's walkable threshold
		// (controller zNormal, vanilla 47) and the slide verdict. 45.6 = Source. 90 = vanilla (all off).
		float maxSlopeDeg{ 45.6f };

		// Havok proxy's own slope limit. 90 = vanilla: Havok adds no walls of its own, so Bethesda's
		// step-up (which flattens stair edges) keeps working. Lower values broke stairs (0.0.4 lab run).
		float havokMaxSlopeDeg{ 90.0f };

		// Hand the player to in-air (gravity) while on ground steeper than the limit. Needs maxSlopeDeg < 90.
		bool slideFix{ true };

		// Havok re-queries the player's contacts on every support check (Bethesda: off).
		bool refreshContacts{ false };

		// Source air control everywhere in the air (jump commitment). Off = vanilla full air control,
		// except while sliding, which always uses Source rules.
		bool airControl{ true };

		// Source AirAccelerate: wish speed capped at 30 HU/s = 53 u/s, sv_airaccelerate 10.
		// (ini keys fAirWishCap / fAirAccel; 0.1.1's fSlideAirWishCap / fSlideAirAccel still read.)
		float airWishCap{ 53.0f };
		float airAccel{ 10.0f };

		// Player jump apex, game units. Source 21 HU = 37.3 u. 0 = vanilla (fJumpHeightMin, 76).
		float jumpHeight{ 37.3f };

		// Source fall damage for the player (impact speed). Off = vanilla height-based fall damage.
		// Thresholds are Source's drop heights at player scale: safe 20 ft (231 HU = 411 u),
		// fatal 60 ft (709 HU = 1261 u) = fFallFatalDamage, linear in impact speed between.
		bool  sourceFallDamage{ true };
		float fallSafeHeight{ 411.0f };
		float fallFatalHeight{ 1261.0f };
		float fallFatalDamage{ 100.0f };
	};

	void Load();
	const Movement& GetMovement();
}
