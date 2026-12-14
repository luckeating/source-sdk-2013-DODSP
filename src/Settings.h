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

		// Jump while sprinting (vanilla Skyrim refuses: JumpHandler 42423 bails if actorState sprinting). Source/DM allow it.
		bool sprintJump{ true };

		// Player jump apex, game units. Source 21 HU = 37.3 u. 0 = vanilla (fJumpHeightMin, 76).
		float jumpHeight{ 37.3f };

		// Source fall damage for the player (impact speed). Off = vanilla height-based fall damage.
		// Thresholds are Source's drop heights at player scale: safe 20 ft (231 HU = 411 u),
		// fatal 60 ft (709 HU = 1261 u) = fFallFatalDamage, linear in impact speed between.
		bool  sourceFallDamage{ true };
		float fallSafeHeight{ 411.0f };
		float fallFatalHeight{ 1261.0f };
		float fallFatalDamage{ 100.0f };

		// Player hull bottom: height of the cone under the bottom ring, game units. Vanilla = the step height (31).
		// Small = flat bottom (stand on ledges like Source/DM). Below 0 = leave the hull vanilla.
		float hullBottomCone{ 2.0f };

		// Crouch hull height, game units (DM duck hull 36 HU = 64).
		float crouchHeight{ 64.0f };
		// Crouch hull on/off (0.1.12). Off = the hull never changes (kill switch if the in-place swap misbehaves).
		bool crouchHull{ true };

		// Crouch camera (0.1.14): while the crouch hull is in use, lower the whole 1st-person view (camera + arms)
		// so the eye sits this high above the feet (DM duck eye 28 HU = 50; Skyrim's sneak animation alone gives 86,
		// which is above the 64 u hull). Eased in and out over fCrouchCamTime seconds (Source duck view: 0.4).
		bool  crouchCamera{ true };
		float crouchEyeHeight{ 50.0f };
		float crouchCamTime{ 0.4f };

		// Source gravity for the player, game units/s^2, the same rising and falling (sv_gravity 600 HU = 1067).
		// Vanilla: 687 rising, 927 falling (fInAirFallingCharGravityMult 1.35). Jump height is kept by scaling
		// the takeoff speed to this gravity.
		bool  sourceGravity{ true };
		float gravity{ 1067.0f };

		// Source ground movement for the player (gamemovement.cpp Friction + Accelerate, DM values):
		// sv_friction 4, sv_accelerate 10, sv_stopspeed 50 HU = 89 u/s.
		bool  sourceGroundMove{ true };
		// Direct input (0.1.17): ground and air wish taken straight from the movement keys/stick and the player's
		// heading (Source), not from Skyrim's locomotion graph, which smooths starts, stops and turns. 0 = graph wish.
		bool  directInput{ true };
		float groundFriction{ 4.0f };
		float groundAccel{ 10.0f };
		float stopSpeed{ 89.0f };

		// Dark Messiah speeds at player scale (server.dll defaults x 1.778): default pace hl2_walkspeed 100 = 178,
		// slow (ALT) hl2_normspeed 60 = 107, sprint 180 = 320, crouch 50 = 89, backwards sv_backspeed 0.6.
		// Skyrim's always-run = DM default pace, Skyrim walk = DM slow walk.
		float speedRun{ 178.0f };
		float speedWalk{ 107.0f };
		float speedSprint{ 320.0f };
		float speedSneak{ 89.0f };
		float backSpeedMult{ 0.6f };
	};

	void Load();
	const Movement& GetMovement();
}
