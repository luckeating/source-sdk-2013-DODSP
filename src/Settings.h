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

	// The character system (0.5.0): Might and Magic VII's classes, attributes, skills, ranks, experience and training.
	// AshanCore owns the character; Skyrim's own skills, health, magicka, armour and so on are set from it.
	struct Character
	{
		// 0 = vanilla Skyrim levelling and skills (nothing below is touched).
		bool enable{ true };
		// Off-hand weapons need the rank Might and Magic VII asked for: a dagger needs Expert Dagger, a sword Master Sword;
		// other weapons never go in the left hand. 0 = Skyrim's rule (anything one-handed).
		bool offHandRules{ true };
		// Keep Skyrim's own player level equal to the Ashan level (levelled lists, encounter zones and NPC level
		// checks read it). 0 = leave Skyrim's level where it is.
		bool syncVanillaLevel{ true };
		// A corner message for experience and "level ready".
		bool xpMessages{ true };

		// Health, magicka and stamina. Might and Magic VII's class numbers are multiplied up to Skyrim's scale.
		float healthScale{ 2.5f };
		float magickaScale{ 5.0f };
		float staminaBase{ 100.0f };
		float staminaPerLevel{ 5.0f };
		float staminaPerEndurance{ 10.0f };  // per point of Endurance bonus (the bonus curve, not the raw number)

		// Skyrim's skill values (0-100) from Ashan skill points: base + perPoint x "attack" points, +perAccuracy x the
		// Accuracy bonus for weapons. Untrained = base.
		float vanillaBase{ 15.0f };
		float vanillaPerPoint{ 4.0f };
		float vanillaPerAccuracy{ 2.0f };

		// Rank effects and attributes in Skyrim units.
		float armourPerPoint{ 3.0f };      // Might and Magic's "+1 armour class" = this much Skyrim armour rating
		float damagePerPoint{ 0.01f };     // "+1 damage per point" = +1% weapon damage
		float mightDamage{ 0.03f };        // per point of Might bonus
		float recoveryPerPoint{ 0.01f };   // "bonus to recovery per point" = +1% weapon speed
		float speedRecovery{ 0.01f };      // per point of Speed bonus
		float recoveryCap{ 1.5f };         // weapon speed never above x1.5
		float luckResist{ 1.0f };          // % to every resistance per point of Luck bonus

		// Experience: a kill is worth killScale x victimLevel ^ killExponent; a finished quest questXP; a discovered
		// place discoverXP x your level. Learning adds its percent.
		float xpKillScale{ 20.0f };
		float xpKillExponent{ 1.5f };
		float xpQuest{ 500.0f };
		float xpDiscover{ 50.0f };

		// Character creation (Might and Magic VII: 50 points to share out) and skill points given at level 1.
		int creationBudget{ 50 };
		int startSkillPoints{ 0 };

		// Gold a teacher asks: learning a skill (Normal) and each rank; training a level costs level x trainGoldPerLevel.
		int learnGold{ 500 };
		int expertGold{ 2000 };
		int masterGold{ 5000 };
		int grandGold{ 8000 };
		int trainGoldPerLevel{ 100 };
	};

	void Load();
	const Movement&  GetMovement();
	const UI&        GetUI();
	const Character& GetCharacter();
}
