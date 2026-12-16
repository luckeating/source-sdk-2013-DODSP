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
		// Source step rule (0.1.21): the player only steps up onto walkable ground (Bethesda steps onto steep
		// ramp toes too - the "invisible step" on ramp lips). 0 = Bethesda's step.
		bool  sourceStepRule{ true };
		// Step height (0.2.1, Source StepMove / StayOnGround): risers up to this climb without a jump, and walking off a
		// drop up to this keeps you on the ground. Source sv_stepsize 18 HU = 32 u; 34 leaves room for a 32 riser. 0 = Bethesda.
		float stepHeight{ 34.0f };
		float groundFriction{ 4.0f };
		float groundAccel{ 10.0f };
		float stopSpeed{ 89.0f };

		// Speeds (0.2.0): halfway between Dark Messiah (x1.778: 178 / 107 / 320 / 89) and Half-Life 2 (338 / 267 / 569 / 113).
		// Skyrim's always-run = default pace, Skyrim walk = slow walk. Backwards x sv_backspeed 0.6.
		float speedRun{ 258.0f };
		float speedWalk{ 187.0f };
		float speedSprint{ 444.0f };
		float speedSneak{ 101.0f };
		float backSpeedMult{ 0.6f };

		// ---- 0.2.0: the rest of Source / Dark Messiah movement ----
		// Bunny-hop cap (HL2-family PreventBunnyJumping): at takeoff horizontal speed is held to this x the pace
		// (never below run pace). 0 = off.
		float bhopCap{ 1.1f };
		// Duck-jump: crouching in the air pulls the feet up (Source FinishDuck: the head stays, the feet rise 64 u);
		// standing up in the air lets the feet down again when there is room below.
		bool duckJump{ true };
		// Crouch slide: crouch at sprint speed on the ground = a low-friction slide (no boost; gravity along slopes).
		bool  crouchSlide{ true };
		float crouchSlideEnter{ 351.0f };   // horizontal speed needed to start one (run/sprint midpoint)
		float crouchSlideFriction{ 0.6f };  // proportional, per second (Source ground friction is 4)
		// Mantle (Dark Messiah): jump at a ledge and hold Jump + forward. Ledges 8..151 u above the feet (DM 85 HU);
		// crouch mantle when there is 64..128 u of room on top.
		bool  mantle{ true };
		float mantleMinHeight{ 8.0f };
		float mantleMaxHeight{ 151.0f };
		float mantleRiseSpeed{ 420.0f };
		float mantleForwardSpeed{ 220.0f };
		// Ladders and ropes (Source LadderMove; climbable = static whose model path has "\climb\" or "ladder";
		// "rope" in the name = rope). MAX_CLIMB_SPEED 200 HU = 356, jump-off 270 HU = 480.
		bool  climb{ true };
		float climbSpeed{ 356.0f };
		float ladderJumpSpeed{ 480.0f };
		// Source swimming (WaterMove) on top of Skyrim's swim state: look where you swim, Jump swims up, idle sinks slowly.
		bool sourceSwim{ true };
		// Camera: landing dip on hard landings (Source fall punch), stair smoothing (step-ups eased, ramps untouched).
		bool landingDip{ true };
		bool stairSmooth{ true };
		// In-game autopilot (movement lab only): this key runs every movement test and logs PASS/FAIL. DirectX scan
		// code; 0xCF = End (F9 is quickload).
		std::uint32_t autopilotKey{ 0xCF };
	};

	// [UI] - the inventory and HUD rebuild (0.3.0).
	struct UI
	{
		// The whole UI (HUD, inventory, grid carry rule). 0 = vanilla menus and HUD.
		bool enable{ true };
		// Pack grid size in cells (Diablo 2 is 10 x 4; Dark Messiah-sized pack 13 x 7).
		int gridWidth{ 13 };
		int gridHeight{ 7 };
		// The pack's grid is the carry limit: weight no longer matters; anything without a spot makes you
		// over-encumbered, and loot that does not fit is refused. 0 = vanilla weight rules.
		bool gridCarryRule{ true };
		// Keys take no room (like gold). 1 = keys are 1x1 items in the pack.
		bool keysTakeSpace{ false };
		// S.T.A.L.K.E.R. style: stand still while the inventory is open. 0 = keep walking (Diablo 2).
		bool standStillInInventory{ false };
		// Cursor speed: view pixels per mouse count.
		float cursorSpeed{ 1.0f };
		// Hide the vanilla health/magicka/stamina bars, compass, crosshair and activate prompt (ours replace them).
		bool hideVanillaHud{ true };
		// UI autopilot (movement lab only): fills the pack with test items, moves/equips/drops them through the same
		// commands the page uses, checks nothing is lost or duplicated, then removes its test items. 0xD2 = Insert.
		std::uint32_t selfTestKey{ 0xD2 };
		// Item box: seconds before the first box opens (then it follows item to item at once), and seconds on one
		// item before the worn item's full box opens beside it for comparison (Shift shows it at once).
		float tooltipDelay{ 0.15f };
		float compareDelay{ 0.8f };
	};

	void Load();
	const Movement& GetMovement();
	const UI&       GetUI();
}
