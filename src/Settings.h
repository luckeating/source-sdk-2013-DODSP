#pragma once

// AshanCore settings, read once from Data/SKSE/Plugins/AshanCore.ini.
// Missing file or key = the default below.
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

		// Hand the player to in-air (gravity) while Havok says they are sliding. Needs maxSlopeDeg < 90.
		bool slideFix{ true };

		// Havok re-queries the player's contacts on every support check (Bethesda: off).
		bool refreshContacts{ false };

		// Source air control while sliding (game units/s). Source: wish speed capped at 30 Hammer units/s
		// = 53 Skyrim units/s at player scale (72 vs 128 tall), sv_airaccelerate 10.
		float slideAirWishCap{ 53.0f };
		float slideAirAccel{ 10.0f };
	};

	void Load();
	const Movement& GetMovement();
}
