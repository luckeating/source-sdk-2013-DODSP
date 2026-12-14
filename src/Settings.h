#pragma once

// AshanCore settings, read once from Data/SKSE/Plugins/AshanCore.ini.
// Missing file or key = the default below.
namespace Ashan::Settings
{
	struct Movement
	{
		// Steepest surface the player counts as ground, in degrees.
		// 45.6 = Source (ground normal z >= 0.7). 90 = vanilla Skyrim (fix off).
		float maxSlopeDeg{ 45.6f };

		// Hand the player to in-air (gravity) while Havok says they are sliding. Needs maxSlopeDeg < 90.
		bool slideFix{ true };
	};

	void Load();
	const Movement& GetMovement();
}
