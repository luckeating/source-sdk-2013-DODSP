#include "SlideFix.h"

#include "FallDamage.h"
#include "CrouchCam.h"
#include "Hull.h"
#include "Input.h"
#include "MoveMath.h"
#include "MovementProbe.h"
#include "Moves.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>

// Reverse-engineered from SkyrimSE 1.7.104 (notes: MOVEMENT_FINDINGS.md, "Research pass 2").
//   bhkCharacterController +0x1A0  Havok supportedState (0 unsupported, 1 sliding, 2 supported)
//                          +0x1F8  hkpCharacterStateManager*  (states[type] at +0x10 + 8*type)
//                          +0x200  current state type
//                          +0x218  flags  (kSupport 1<<8, kCanJump 1<<10)
//                          +0x21C  wanted state (0xB = none)
//   ID 78280  commit wanted state (current = wanted, wanted = none)
//   On-ground handler ID 80106, in-air handler ID 80098, jumping handler ID 80102 = bhkCharacterState* vtable slot 8.
//   +0x23C jumpHeight (havok units, set by 78262 from fJumpHeightMin x scale [x2 swimming]); the jumping handler
//          turns it into takeoff speed sqrt(2 g h) once, then switches to in-air.
//   +0x2A8 supportCount, +0x31C "all support contacts were steep" (byte) - both written by Bethesda's constraint
//          callback (ID 79130) each step, sorted by OUR limit (zNormal). See "Research pass 4".
// The on-ground -> in-air sequence below mirrors the game's own (0x1410c8549): fall start height,
// wanted state 2, commit, then run the new state's handler in the same frame.

namespace Ashan::SlideFix
{
	namespace
	{
		using Handler_t = void (*)(void*, RE::bhkCharacterController*);

		constexpr std::uint32_t kSupport = 1u << 8;
		constexpr std::uint32_t kCanJump = 1u << 10;
		constexpr std::uint32_t kTryStep = 1u << 2;
		constexpr std::uint32_t kNoFriction = 1u << 3;  // "has movement input": off = Bethesda grips walkable contacts (79130)
		constexpr std::uint32_t kAllowJumpNoContact = 1u << 4;
		constexpr std::uint32_t kStateOnGround = 0;
		constexpr std::uint32_t kStateInAir = 2;
		constexpr std::uint32_t kSliding = 1;
		constexpr float         kHavokToGame = 69.99124f;
		constexpr std::size_t   kHandlerSlot = 8;

		Handler_t         g_origOnGround{ nullptr };
		Handler_t         g_origInAir{ nullptr };
		Handler_t         g_origJumping{ nullptr };
		std::atomic<bool> g_sliding{ false };
		float             g_groundFriction{ -1.0f };  // Bethesda's proxy dynamic friction, captured once
		float             g_stallTime{ 0.0f };        // seconds spent sliding without moving
		float             g_nextStallLog{ 0.0f };

		std::uintptr_t Base(RE::bhkCharacterController* a_c) { return reinterpret_cast<std::uintptr_t>(a_c); }
		std::uint32_t& Flags(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x218); }
		std::uint32_t& WantState(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x21C); }
		std::uint32_t  CurrentState(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x200); }
		std::uint32_t  HavokSupport(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x1A0); }

		float SurfaceDeg(RE::bhkCharacterController* a_c)
		{
			const float z = std::clamp(a_c->surfaceInfo.surfaceNormal.quad.m128_f32[2], -1.0f, 1.0f);
			return std::acos(z) * 180.0f / std::numbers::pi_v<float>;
		}

		// Everything here acts on the player on foot only: not in noclip, not on a horse (the mount's controller).
		bool PlayerOnFoot(RE::bhkCharacterController* a_c)
		{
			if (!a_c || IsNoclipOn()) {
				return false;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetCharController() == a_c && !player->IsOnMount();
		}

		// The slide fix acts with the fix enabled and a real slope limit.
		bool Applies(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			return s.slideFix && s.maxSlopeDeg < 90.0f && PlayerOnFoot(a_c);
		}

		// Invariant: "only steep ground under you" has ONE owner - Bethesda's own constraint callback (ID 79130).
		// Each step it sorts every contact by OUR limit (controller zNormal), runs its step test on the steep
		// ones, and at the end writes controller+0x31C = (every support contact was steep and not a step).
		// Its own jump-landing code reads the same byte. supportCount is NOT a walkable count (steep non-step
		// contacts are counted too - the 0.1.1 regression), so it only says "touching something".
		//   sliding (contact)  = Havok touching something, support contacts > 0, all of them steep, no step.
		//   sliding (hover)    = on-ground, nothing touching, but Bethesda's ground ray hit a face steeper than
		//                        the limit (kAllowJumpNoContact) - checked after the game's handler ran its ray.
		bool IsSlidingByContacts(RE::bhkCharacterController* a_c)
		{
			if (Flags(a_c) & kTryStep) {
				return false;
			}
			if (HavokSupport(a_c) == 0) {
				return false;
			}
			return a_c->supportCount > 0 && a_c->unk31C;
		}

		// ---- Source-style ground check (0.1.6) -------------------------------------------------------------------
		// Invariant: "what is under the player's feet" has ONE owner for the player - this probe. Source decides ground
		// by tracing the hull down 2 units and reading the hit FACE's normal (CategorizePosition). Havok contact normals
		// at convex corners are blends of the two faces (a 0/50-degree ramp lip read 37.5 = "walkable", the 0.1.5
		// lip hang), so contacts can't own this. Rays can: a ray hit returns the real face normal.
		// 17 rays straight down (foot centre + 16 around the footprint's edge, see kRadius), from 12 u above the feet,
		// with the controller's own collision filter (sees what the player collides with, not the player).
		// How deep a hit may be and still be "under the feet" depends on its slope: a flat bottom resting on a face
		// tilted by t touches it with one rim point, so the rest of the footprint stands up to 2r tan(t) above it
		// (60 deg: 62 u). 0.1.6 used a flat 6 u for every slope, so on steep faces most rays missed and the verdict
		// was "nothing" - the player walked up the 60-degree ramp on its rim contact (0.1.6 lab, 11:27:38).
		//   walkable hit (n.z >= limit)    -> GROUND   (any part of the footprint on walkable ground = standing; DM ledges)
		//   only steep hits                -> STEEP    (slide)
		//   nothing                        -> NONE     (the game's own fall / step-down logic decides)
		enum class Ground
		{
			kUnknown,
			kWalkable,
			kSteep,
			kNone
		};

		struct GroundProbe
		{
			Ground verdict{ Ground::kUnknown };
			int    walkable{ 0 };
			int    steep{ 0 };
			float  steepNormal[3]{ 0.0f, 0.0f, 1.0f };     // averaged steep face normal (slide clip, ground wall clip)
			float  walkableNormal[3]{ 0.0f, 0.0f, 1.0f };  // averaged walkable face normal (the ground plane we walk on)
			float  walkDepth{ 1e9f };                       // nearest walkable hit below the feet (game units)
			float  steepDepth{ 1e9f };                      // nearest steep hit below the feet
		};

		std::atomic<int> g_lastGround{ 0 };
		std::atomic<bool> g_probeFailLogged{ false };

		RE::hkpCharacterProxy* GetProxy(RE::bhkCharacterController* a_c);

		GroundProbe ProbeGround(RE::bhkCharacterController* a_c)
		{
			GroundProbe r;
			auto*       player = RE::PlayerCharacter::GetSingleton();
			auto*       world = a_c ? a_c->GetHavokWorld() : nullptr;
			if (!player || !world) {
				return r;
			}
			RE::CFilter filter;
			a_c->GetCollisionFilterInfo(filter);
			const auto      feet = player->GetPosition();
			// Rays start 12 u above the feet: a flat bottom resting its rim on a corner hangs its centre (the "feet")
			// up to 2 u (bottom cone) + 3.5 u (keep distance) BELOW the surface it stands on. 0.1.9 started at +4,
			// so on a lip the rays alternately began inside the platform (feet 314, top 321: no hit) and above it
			// (feet 320: hit) - the verdict flipped steep/walkable every frame, 690 slide starts in 2 minutes
			// (0.1.9 lab, 12:02:01).
			constexpr float kAbove = 12.0f, kBelow = 130.0f, kSlack = 6.0f;
			constexpr int   kRing = 16;
			// The footprint Havok actually stands on: hull radius + the proxy's keep distance (it holds the hull that
			// far off every surface, so a corner up to ~3.5 u beyond the rim still supports it). 0.1.8 cast at 16 u
			// (inside the 18 u rim, 45 deg apart): on a ramp lip the corner held the player while every ray already
			// saw the face below - "steep", in the air, yet not falling; air control then drifted the player
			// sideways along the lip at the 53 u/s cap until they fell off its end (0.1.8 lab, 11:51:59, 11:52:46).
			const float hullRadius = (a_c->radius > 0.0f ? a_c->radius * kHavokToGame : 18.0f);
			const auto* proxy = GetProxy(a_c);
			const float keep = proxy ? (std::clamp)(proxy->keepDistance * kHavokToGame, 0.0f, 8.0f) : 3.5f;
			const float kRadius = hullRadius + keep;
			const float kHullRadius = hullRadius;
			constexpr float k = 1.0f / kHavokToGame;
			float           sx = 0.0f, sy = 0.0f, sz = 0.0f, wx = 0.0f, wy = 0.0f, wz = 0.0f;
			int             answered = 0;
			// Source StayOnGround: while already on the ground, walkable ground up to one step height below still
			// counts (the player is snapped down to it). 0.1.7 used 6 u everywhere, so at the toe of a steep ramp
			// the floor under 8 of 9 rays dropped out after riding up 4 u, the verdict flipped to "steep" and back
			// 15 times a second (0.1.7 lab, 11:39:20).
			const bool  grounded = g_lastGround.load() == static_cast<int>(Ground::kWalkable);
			const float walkSlack = grounded ? (std::max)(kSlack, a_c->unk30C * kHavokToGame) : kSlack;
			for (int i = 0; i <= kRing; ++i) {
				float ox = 0.0f, oy = 0.0f;
				if (i > 0) {
					const float a = (i - 1) * (2.0f * std::numbers::pi_v<float> / kRing);
					ox = kRadius * std::cos(a);
					oy = kRadius * std::sin(a);
				}
				RE::bhkPickData pick{};
				pick.rayInput.from = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z + kAbove) * k, 0.0f);
				pick.rayInput.to = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z - kBelow) * k, 0.0f);
				pick.rayInput.filterInfo = filter;
				world->PickObject(pick);
				if (pick.pickFailed) {
					continue;
				}
				++answered;
				if (!pick.rayOutput.HasHit()) {
					continue;
				}
				const auto& n = pick.rayOutput.normal.quad.m128_f32;
				if (n[2] < 0.2f) {
					continue;  // a wall, not something to stand or slide on
				}
				const float depth = (kAbove + kBelow) * pick.rayOutput.hitFraction - kAbove;  // below the feet, game units
				const float tanT = std::sqrt((std::max)(1.0f - n[2] * n[2], 0.0f)) / n[2];
				const bool  walkable = n[2] >= a_c->zNormal;
				if (depth > (walkable ? walkSlack : kSlack) + 2.0f * kHullRadius * tanT) {
					continue;  // too far below to be what the player stands on (a lower step, the ground past a ledge)
				}
				if (walkable) {
					++r.walkable;
					wx += n[0], wy += n[1], wz += n[2];
					r.walkDepth = (std::min)(r.walkDepth, depth);
				} else {
					++r.steep;
					sx += n[0], sy += n[1], sz += n[2];
					r.steepDepth = (std::min)(r.steepDepth, depth);
				}
			}
			if (answered == 0) {
				if (!g_probeFailLogged.exchange(true)) {
					SKSE::log::info("ground probe: Havok answered no rays - using the contact-based verdict instead");
				}
				return r;
			}
			if (r.walkable > 0) {
				const float len = std::sqrt(wx * wx + wy * wy + wz * wz);
				if (len > 1e-4f) {
					r.walkableNormal[0] = wx / len, r.walkableNormal[1] = wy / len, r.walkableNormal[2] = wz / len;
				}
			}
			if (r.steep > 0) {
				const float len = std::sqrt(sx * sx + sy * sy + sz * sz);
				if (len > 1e-4f) {
					r.steepNormal[0] = sx / len, r.steepNormal[1] = sy / len, r.steepNormal[2] = sz / len;
				}
			}
			r.verdict = r.walkable > 0 ? Ground::kWalkable : (r.steep > 0 ? Ground::kSteep : Ground::kNone);
			const int v = static_cast<int>(r.verdict);
			if (g_lastGround.exchange(v) != v && r.verdict != Ground::kNone) {
				SKSE::log::info("ground: {} (rays: {} walkable, {} steep)", r.verdict == Ground::kWalkable ? "walkable" : "steep only",
					r.walkable, r.steep);
			}
			return r;
		}

		// Jump refused (0.1.18 probe): the Jump key went down on the ground but no takeoff followed within 150 ms. Logs
		// where the player was and what the game's jump gate saw. 0.2.0: the key itself is Input's (one owner).
		const char* VerdictName(int a_v) { return a_v == 0 ? "unknown" : a_v == 1 ? "walkable" : a_v == 2 ? "steep" : "none"; }
		void CheckJumpRefused(RE::bhkCharacterController* a_c, const char* a_where, const GroundProbe& a_probe)
		{
			const std::int64_t key = Input::PeekJumpTimingMs();
			if (key <= 0 || Input::NowMs() - key < 150) {
				return;
			}
			Input::ClearJumpTiming();
			SKSE::log::info("jump refused: Jump key {} ms ago, no takeoff. Player {} (state {}), can-jump flag {}, support contacts {}, rays: {} ({} walkable, {} steep), surface {:.1f} deg, move {}",
				Input::NowMs() - key, a_where, CurrentState(a_c), (Flags(a_c) & kCanJump) ? "set" : "clear", a_c->supportCount,
				VerdictName(static_cast<int>(a_probe.verdict)), a_probe.walkable, a_probe.steep, SurfaceDeg(a_c), Moves::Name(Moves::Current()));
		}

		bool IsSliding(RE::bhkCharacterController* a_c, GroundProbe* a_out = nullptr)
		{
			const auto r = ProbeGround(a_c);
			if (a_out) {
				*a_out = r;
			}
			if (r.verdict == Ground::kUnknown) {
				return IsSlidingByContacts(a_c);
			}
			return r.verdict == Ground::kSteep;
		}

		bool IsHoveringOverSteep(RE::bhkCharacterController* a_c)
		{
			return HavokSupport(a_c) == 0 && (Flags(a_c) & kAllowJumpNoContact) && CurrentState(a_c) == 0 &&
			       !(Flags(a_c) & kTryStep);
		}

		void NoteSliding(bool a_now, RE::bhkCharacterController* a_c, const char* a_why = "")
		{
			if (g_sliding.exchange(a_now) != a_now) {
				if (a_now) {
					SKSE::log::info("slide: started ({}) on a {:.1f} deg surface, support contacts {} all steep -> in-air (gravity on)",
						a_why, SurfaceDeg(a_c), a_c->supportCount);
				} else {
					SKSE::log::info("slide: ended (havok support {}, state {})", HavokSupport(a_c), CurrentState(a_c));
				}
			}
		}

		RE::hkpCharacterProxy* GetProxy(RE::bhkCharacterController* a_c)
		{
			auto* proxyController = skyrim_cast<RE::bhkCharProxyController*>(a_c);
			return proxyController ? static_cast<RE::hkpCharacterProxy*>(proxyController->proxy.referencedObject.get()) : nullptr;
		}

		// Source has no surface friction while airborne/sliding; friction only exists on walkable ground.
		// Bethesda's proxy friction (1.0) holds a body on anything up to ~45 deg, so a face just past the
		// limit (46 deg, 0.0.7 lab run) held the player still even with gravity on. Zero it while sliding,
		// restore it the moment the player is not.
		void SetSlideFriction(RE::bhkCharacterController* a_c, bool a_sliding)
		{
			auto* proxy = GetProxy(a_c);
			if (!proxy) {
				return;
			}
			if (g_groundFriction < 0.0f) {
				g_groundFriction = proxy->dynamicFriction;
				SKSE::log::info("slide fix: ground friction {:.3f} (restored after every slide)", g_groundFriction);
			}
			const float want = a_sliding ? 0.0f : g_groundFriction;
			if (proxy->dynamicFriction != want) {
				proxy->dynamicFriction = want;
			}
		}

		void RunCurrentStateHandler(RE::bhkCharacterController* a_c)
		{
			const auto manager = *reinterpret_cast<std::uintptr_t*>(Base(a_c) + 0x1F8);
			const auto state = CurrentState(a_c);
			if (!manager || state >= 16) {
				return;
			}
			auto* stateObj = *reinterpret_cast<void**>(manager + 0x10 + 8 * state);
			if (!stateObj) {
				return;
			}
			auto** vtbl = *reinterpret_cast<Handler_t**>(stateObj);
			vtbl[kHandlerSlot](stateObj, a_c);
		}

		void SwitchToInAir(RE::bhkCharacterController* a_c, const char* a_why)
		{
			static REL::Relocation<void (*)(RE::bhkCharacterController*)> commitState{ REL::ID(78280) };
			Flags(a_c) &= ~(kSupport | kCanJump);
			SetSlideFriction(a_c, true);
			RE::hkVector4 pos;
			a_c->GetPosition(pos, true);
			a_c->fallStartHeight = pos.quad.m128_f32[2] * kHavokToGame;
			WantState(a_c) = kStateInAir;
			commitState(a_c);
			NoteSliding(true, a_c, a_why);
		}

		float StepTime(RE::bhkCharacterController* a_c)
		{
			const float dt = a_c->stepInfo.deltaTime;
			return (dt > 0.0f && dt < 0.1f) ? dt : 1.0f / 60.0f;
		}

		// Direct input (0.1.17): the wish straight from the movement keys / stick, turned by the player's heading, the
		// way Source builds wishdir from forwardmove/sidemove. The game's own desired velocity comes out of Skyrim's
		// locomotion graph, which ramps starts, stops and turns - with it as the wish, releasing W kept accelerating for a
		// moment and A->D swung round through the blend. Returns false (use the game's wish) when direct input is off or
		// the game isn't taking player movement right now (scripted control locks, menus). a_mag = stick deflection 0..1.
		bool DirectWish(RE::PlayerCharacter* a_player, float& a_x, float& a_y, float& a_mag)
		{
			if (!a_player || (!Settings::GetMovement().directInput && !Input::Overridden())) {
				return false;
			}
			float iy = 0.0f, ix = 0.0f;  // forward, strafe right
			if (!Input::Move(iy, ix)) {
				return false;
			}
			const float mag = std::sqrt(ix * ix + iy * iy);
			if (mag < 0.05f) {
				a_x = a_y = a_mag = 0.0f;
				return true;
			}
			ix /= mag;
			iy /= mag;
			// Skyrim yaw: 0 = +Y, clockwise. forward = (sin, cos), right = (cos, -sin).
			const float yaw = a_player->GetAngleZ();
			const float sn = std::sin(yaw), cs = std::cos(yaw);
			const float wx = sn * iy + cs * ix;
			const float wy = cs * iy - sn * ix;
			const float wl = std::sqrt(wx * wx + wy * wy);
			a_x = wl > 1e-4f ? wx / wl : 0.0f;
			a_y = wl > 1e-4f ? wy / wl : 0.0f;
			a_mag = (std::min)(mag, 1.0f);
			static bool logged = false;
			if (!logged) {
				logged = true;
				SKSE::log::info("direct input: first move - keys (fwd {:+.2f}, side {:+.2f}), heading {:.0f} deg -> wish ({:+.2f}, {:+.2f})", iy * mag,
					ix * mag, yaw * 57.29578f, a_x, a_y);
			}
			return true;
		}

		// Dark Messiah pace for the player's current Skyrim movement mode (sprint > sneak > run > walk), times the
		// player's SpeedMult so slows (frost, encumbrance spells) still work.
		const char* PaceName(int a_mode) { return a_mode == 0 ? "sprint" : a_mode == 1 ? "sneak" : a_mode == 2 ? "run (DM default pace)" : "walk"; }

		float WishSpeedFor(RE::PlayerCharacter* a_player, int& a_mode)
		{
			const auto& s = Settings::GetMovement();
			const auto* st = a_player->AsActorState();
			float       speed = s.speedWalk;
			a_mode = 3;
			if (const int ov = Input::PaceOverride(); ov >= 0 && !Hull::IsCrouched()) {
				a_mode = ov;
				speed = ov == 0 ? s.speedSprint : ov == 1 ? s.speedSneak : ov == 2 ? s.speedRun : s.speedWalk;
			} else if (st && st->IsSprinting()) {
				speed = s.speedSprint, a_mode = 0;
			} else if ((st && st->IsSneaking()) || Hull::IsCrouched()) {
				speed = s.speedSneak, a_mode = 1;  // also while kept crouched under a low ceiling
			} else if (st && st->IsRunning()) {
				speed = s.speedRun, a_mode = 2;
			}
			// Over-encumbered (0.3.0: a full pack - Inventory I3) walks, as vanilla does with too much weight.
			if (a_player->IsOverEncumbered() && a_mode != 1) {
				speed = (std::min)(speed, s.speedWalk);
				a_mode = 3;
			}
			float mult = 1.0f;
			if (auto* av = a_player->AsActorValueOwner()) {
				mult = (std::clamp)(av->GetActorValue(RE::ActorValue::kSpeedMult) / 100.0f, 0.1f, 3.0f);
			}
			return speed * mult;
		}

		float PlayerPace()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			int   mode = 3;
			return player ? WishSpeedFor(player, mode) : Settings::GetMovement().speedRun;
		}

		// ---- 0.2.1: Source StepMove / StayOnGround -------------------------------------------------------------------
		// Bethesda's step only takes risers below ~1/3 of its step height cleanly (31 u: 24-u stairs stopped dead at every
		// riser, 32 refused - 0.2.0 autopilot), and nothing keeps a player on the ground over a crest (sprinting off the
		// slide-lane deck flew 80 u down the ramp). Source moves the origin for both: StepMove lifts onto a tread up to
		// sv_stepsize (18 HU = 32 u), StayOnGround puts a player who just walked off something back on ground up to that
		// far below. Invariant: step-ups and step-downs land on walkable ground only, never higher than fStepHeight.
		struct DownHit
		{
			bool  hit{ false };
			float z{ 0 }, nz{ 0 }, frac{ 1 };
			float nx{ 0 }, ny{ 0 };
		};
		DownHit CastRay(RE::bhkCharacterController* a_c, float ax, float ay, float az, float bx, float by, float bz)
		{
			DownHit h;
			auto*   world = a_c->GetHavokWorld();
			if (!world) {
				return h;
			}
			RE::CFilter filter;
			a_c->GetCollisionFilterInfo(filter);
			constexpr float k = 1.0f / kHavokToGame;
			RE::bhkPickData pick{};
			pick.rayInput.from = RE::hkVector4(ax * k, ay * k, az * k, 0.0f);
			pick.rayInput.to = RE::hkVector4(bx * k, by * k, bz * k, 0.0f);
			pick.rayInput.filterInfo = filter;
			world->PickObject(pick);
			if (pick.pickFailed || !pick.rayOutput.HasHit()) {
				return h;
			}
			h.hit = true;
			h.frac = pick.rayOutput.hitFraction;
			h.z = az + (bz - az) * h.frac;
			h.nx = pick.rayOutput.normal.quad.m128_f32[0];
			h.ny = pick.rayOutput.normal.quad.m128_f32[1];
			h.nz = pick.rayOutput.normal.quad.m128_f32[2];
			return h;
		}
		void ShiftPlayer(RE::bhkCharacterController* a_c, float a_dz)
		{
			RE::hkVector4 pos;
			a_c->GetPositionImpl(pos, false);
			pos.quad.m128_f32[2] += a_dz / kHavokToGame;
			a_c->SetPositionImpl(pos, false, true);
		}
		float StepHeight() { return Settings::GetMovement().stepHeight; }

		// StepMove: moving on the ground toward a riser whose tread is walkable and at most a step up -> lift onto it.
		void StepUp(RE::bhkCharacterController* a_c, float a_vx, float a_vy)
		{
			if (StepHeight() <= 0.0f) {
				return;
			}
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const float speed = std::sqrt(a_vx * a_vx + a_vy * a_vy);
			if (!player || speed < 20.0f) {
				return;
			}
			const float dx = a_vx / speed, dy = a_vy / speed;
			const auto  feet = player->GetPosition();
			const float r = a_c->radius > 0.0f ? a_c->radius * kHavokToGame : 18.0f;
			const float look = r + 4.0f + speed * StepTime(a_c) + 4.0f;
			const DownHit riser = CastRay(a_c, feet.x, feet.y, feet.z + 2.0f, feet.x + dx * look, feet.y + dy * look, feet.z + 2.0f);
			if (!riser.hit || riser.nz > 0.7f || riser.frac < 1e-3f) {
				return;  // nothing at the feet, or a walkable slope (walked normally)
			}
			const float dist = riser.frac * look;
			const float tx = feet.x + dx * (dist + 6.0f), ty = feet.y + dy * (dist + 6.0f);
			const float stepH = StepHeight();
			const DownHit tread = CastRay(a_c, tx, ty, feet.z + stepH + 2.0f, tx, ty, feet.z + 1.0f);
			if (!tread.hit || tread.frac < 1e-3f || tread.nz < a_c->zNormal) {
				return;  // too high, or the "tread" is a steep face (a ramp toe: never a step)
			}
			const float h = tread.z - feet.z;
			if (h < 1.5f || h > stepH) {
				return;
			}
			// Room for the whole hull one step up: over the head here, and above the tread.
			const float height = Hull::IsCrouched() ? Settings::GetMovement().crouchHeight : 128.0f;
			if (CastRay(a_c, feet.x, feet.y, feet.z + height - 2.0f, feet.x, feet.y, feet.z + height + h + 2.0f).hit ||
				CastRay(a_c, tx, ty, tread.z + 2.0f, tx, ty, tread.z + height + 2.0f).hit) {
				return;
			}
			ShiftPlayer(a_c, h + 0.5f);
			static int s_logged = 0;
			if (s_logged < 5) {
				++s_logged;
				SKSE::log::info("step: Source step-up {:.1f} u (riser {:.0f} u ahead){}", h, dist, s_logged == 5 ? " - logging no more" : "");
			}
		}

		// StayOnGround: the first in-air steps after walking off something (no jump), walkable ground up to a step below
		// the feet -> back down onto it.
		bool g_jumped{ false };
		int  g_airSteps{ 0 };
		void StayOnGround(RE::bhkCharacterController* a_c)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || g_jumped || g_airSteps > 2 || StepHeight() <= 0.0f) {
				return;
			}
			RE::hkVector4 v;
			a_c->GetLinearVelocityImpl(v);
			if (v.quad.m128_f32[2] * kHavokToGame > 30.0f) {
				return;  // going up (ladder top, mantle end): not a walk off
			}
			const auto    feet = player->GetPosition();
			const DownHit g = CastRay(a_c, feet.x, feet.y, feet.z + 2.0f, feet.x, feet.y, feet.z - StepHeight() - 2.0f);
			if (!g.hit || g.nz < a_c->zNormal) {
				return;
			}
			const float depth = feet.z - g.z;
			if (depth > 1.0f && depth <= StepHeight()) {
				ShiftPlayer(a_c, -(depth - 0.5f));
				static int s_logged = 0;
				if (s_logged < 5) {
					++s_logged;
					SKSE::log::info("step: Source stay-on-ground {:.1f} u down{}", depth, s_logged == 5 ? " - logging no more" : "");
				}
			}
		}

		// 0.2.0 landing dip / camera: the last in-air vertical speed, read on the first on-ground step.
		float g_lastAirVz{ 0.0f };
		bool  g_wasInAir{ false };

		// Source ground movement (gamemovement.cpp Friction + Accelerate, DM values), the single owner of the
		// player's horizontal velocity on walkable ground. The game's on-ground handler (80106) has just asked
		// Havok's movement util for "desired velocity, gain 1.0" (instant) and projected it onto the slope; only its
		// DIRECTION is kept, as the wish. Speed comes from DM's table; the player keeps their real velocity and
		// friction / acceleration move it toward the wish, like Source: quick starts, firm stops, no instant snap.
		void GroundMoveImpl(RE::bhkCharacterController* a_c, const float* a_groundN, const float* a_steepN)
		{
			const auto& s = Settings::GetMovement();
			auto*       player = RE::PlayerCharacter::GetSingleton();
			if (!s.sourceGroundMove || !player) {
				return;
			}
			const float dt = StepTime(a_c);
			auto&       out = a_c->outVelocity.quad.m128_f32;
			const auto& surf = a_c->surfaceInfo.surfaceVelocity.quad.m128_f32;

			// Wish direction (horizontal, relative to whatever the player stands on): the keys themselves (direct input),
			// else the direction of the game's desired velocity.
			float wx = out[0] - surf[0];
			float wy = out[1] - surf[1];
			float wLen = std::sqrt(wx * wx + wy * wy);
			float stick = 1.0f;
			if (float dx, dy, dm; DirectWish(player, dx, dy, dm)) {
				wx = dx, wy = dy, stick = dm;
				wLen = dm > 0.0f ? 1.0f : 0.0f;
			} else if (wLen > 1e-3f) {
				wx /= wLen;
				wy /= wLen;
			}
			int   mode = 3;
			float wishSpeed = 0.0f;
			if (wLen > 1e-3f) {
				wishSpeed = WishSpeedFor(player, mode) * stick / kHavokToGame;
				// Facing from the player's heading (Skyrim yaw: 0 = +Y, clockwise). 0.1.4 used controller forwardVec,
				// which points the other way, so every direction got the backwards multiplier (run read 107 = 178 x 0.6).
				const float yaw = player->GetAngleZ();
				const float d = wx * std::sin(yaw) + wy * std::cos(yaw);  // 1 forward, -1 straight back
				if (d < 0.0f) {
					wishSpeed *= 1.0f - (1.0f - s.backSpeedMult) * -d;  // sv_backspeed
				}
			}
			static int s_lastMode = -1;
			if (wishSpeed > 0.0f && mode != s_lastMode) {
				s_lastMode = mode;
				SKSE::log::info("ground: {} -> {:.0f} u/s forward", PaceName(mode), WishSpeedFor(player, mode));
			}

			// Real velocity, relative to the surface.
			RE::hkVector4 current;
			a_c->GetLinearVelocityImpl(current);
			float vx = current.quad.m128_f32[0] - surf[0];
			float vy = current.quad.m128_f32[1] - surf[1];

			// Friction: control = max(speed, stopspeed); drop = control * friction * dt.
			const float speed = std::sqrt(vx * vx + vy * vy);
			if (speed > 1e-4f) {
				const float control = (std::max)(speed, s.stopSpeed / kHavokToGame);
				const float newSpeed = (std::max)(speed - control * s.groundFriction * dt, 0.0f);
				vx *= newSpeed / speed;
				vy *= newSpeed / speed;
			}
			// Accelerate: add up to accel * dt * wishspeed along the wish, never past wishspeed.
			if (wishSpeed > 0.0f) {
				const float add = wishSpeed - (vx * wx + vy * wy);
				if (add > 0.0f) {
					const float acc = (std::min)(s.groundAccel * dt * wishSpeed, add);
					vx += acc * wx;
					vy += acc * wy;
				}
			}

			// Steep faces are walls to ground movement (Source: a non-ground plane only clips the move). Without this,
			// pushing into a steep face from the floor rode up it on the flat bottom's rim. Only the part of the
			// velocity going INTO the face is removed; walking along it or away from it is untouched.
			if (a_steepN) {
				const float hx = a_steepN[0], hy = a_steepN[1];
				const float hLen = std::sqrt(hx * hx + hy * hy);
				if (hLen > 1e-4f) {
					const float into = (vx * hx + vy * hy) / hLen;
					if (into < 0.0f) {
						vx -= into * hx / hLen;
						vy -= into * hy / hLen;
					}
				}
			}

			// Back onto the ground plane (horizontal speed kept, as Source moves along the ground) - the plane the
			// rays found under the feet when we have it (Havok's supportNorm averages in steep contacts), and only
			// when something is really underneath. With no contact the game leaves supportNorm at (0,0,1); 0.1.4 projected
			// onto that anyway, zeroing the handler's gravity, so the player hovered (spawned 18 u up, never touched
			// down, no contact = no jump). Invariant: vertical velocity is the game's unless we stand on a contact.
			out[0] = vx + surf[0];
			out[1] = vy + surf[1];
			const float* n = a_groundN ? a_groundN : a_c->supportNorm.quad.m128_f32;
			if (a_c->supportCount > 0 && HavokSupport(a_c) != 0 && n[2] > 0.3f) {
				out[2] = surf[2] - (n[0] * vx + n[1] * vy) / n[2];
			}

			// Momentum: Bethesda's constraint callback (79130) grips any walkable contact with extraDownStaticFriction
			// 5.77 whenever the "moving" flag (0x8, set from movement input) is clear - the stuck landing of 0.0.6,
			// and why a slide ended in a dead stop the moment the keys were released (0.1.10 lab: speed 0 within
			// 0.2 s of every ramp landing). Invariant: on the ground, Source friction above is the ONLY thing that
			// slows the player; the game's grip only holds a player who has actually stopped.
			if (std::sqrt(vx * vx + vy * vy) * kHavokToGame > 5.0f) {
				Flags(a_c) |= kNoFriction;
			}
			StepUp(a_c, vx * kHavokToGame, vy * kHavokToGame);
		}

		void GroundMove(RE::bhkCharacterController* a_c, const GroundProbe* a_probe)
		{
			const bool rays = a_probe && a_probe->verdict != Ground::kUnknown;
			GroundMoveImpl(a_c, rays && a_probe->walkable > 0 ? a_probe->walkableNormal : nullptr,
				rays && a_probe->steep > 0 ? a_probe->steepNormal : nullptr);
		}

		// Vanilla in-air gravity this step, havok units/s^2: world x controller scale, x fInAirFallingCharGravityMult
		// once below the fall start (exactly the in-air handler's test at 0x10c7ee3, read BEFORE it runs).
		float VanillaAirGravity(RE::bhkCharacterController* a_c)
		{
			static REL::Relocation<float*> fallingMult{ REL::ID(389444) };
			RE::hkVector4 pos;
			a_c->GetPosition(pos, true);
			const bool rising = pos.quad.m128_f32[2] * kHavokToGame > a_c->fallStartHeight;
			return FallDamage::GravityUnits(a_c) / kHavokToGame * (rising ? 1.0f : *fallingMult.get());
		}

		void OnGroundHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			const bool player = PlayerOnFoot(a_c);
			if (player) {
				EnforceLimits(a_c);
				Hull::UpdateCrouch(a_c);
			}
			GroundProbe probe;
			if (a_c && Applies(a_c) && IsSliding(a_c, &probe)) {
				SwitchToInAir(a_c, probe.verdict == Ground::kSteep ? "rays: only steep ground under the feet" : "contact");
				RunCurrentStateHandler(a_c);  // in-air handler (through our hook), same frame, as the game does
				return;
			}
			if (a_c && Applies(a_c)) {
				SetSlideFriction(a_c, false);
				if (g_sliding.load()) {
					NoteSliding(false, a_c);
				}
			}
			g_origOnGround(a_state, a_c);
			// 0.1.20: on our ground, a jump is allowed (Source: on ground = can jump). The game only allows it when its
			// own support contact is walkable, so standing on the floor with the hull's rim against a steep ramp's toe
			// refused every jump (0.1.19 lab: "can-jump flag clear ... rays: walkable (15 walkable, 2 steep)").
			if (player && probe.verdict == Ground::kWalkable && probe.walkDepth <= 6.0f && CurrentState(a_c) == kStateOnGround) {
				Flags(a_c) |= kCanJump;
			}
			if (player) {
				CheckJumpRefused(a_c, "on the ground", probe);
				// Landing dip (Source fall punch): hard landings kick the view down; a spring brings it back.
				if (g_wasInAir) {
					g_wasInAir = false;
					if (Settings::GetMovement().landingDip) {
						if (const float kick = MoveMath::LandingKick(-g_lastAirVz, 0.35f, 420.0f); kick > 0.0f) {
							CrouchCam::Kick(kick);
						}
					}
				}
				// A special move (mantle, ladder, rope, crouch slide) owns this step's velocity: the game's handler has
				// run (state machine, animation), the ground rules below are skipped (I1: one owner).
				if (CurrentState(a_c) == kStateOnGround &&
					Moves::OnGround(a_c, probe.verdict != Ground::kUnknown && probe.walkable > 0 ? probe.walkableNormal : nullptr)) {
					FallDamage::NoteOnGround(a_c);
					return;
				}
			}

			// Hover case: the game's ray (fired inside the handler above) found only steep ground under a
			// player Havok says is touching nothing. Hand over to in-air; the in-air handler runs next step.
			if (a_c && Applies(a_c) && probe.verdict == Ground::kUnknown && IsHoveringOverSteep(a_c)) {
				SwitchToInAir(a_c, "hover");
				return;
			}
			// Really on the ground this step (both steep cases above leave the player falling).
			if (player) {
				g_jumped = false;
				g_airSteps = 0;
				GroundMove(a_c, &probe);
				FallDamage::NoteOnGround(a_c);
			}
		}

		// Source AirAccelerate (gamemovement.cpp), the single owner of the player's horizontal velocity in the
		// air: the game's in-air handler has just written what the stick asks for (full run speed, vanilla) into
		// outVelocity; that becomes the WISH. The player keeps the velocity they actually have and input may only
		// add speed up to a tiny cap (30 HU/s = 53 u/s) - a jump is a commitment, as in Source / Dark Messiah.
		// Vertical velocity (the game's gravity / jump) is left alone.
		// What AirAccelerate added this step (havok units/s): the keys' push, kept apart from momentum so a slide can
		// stop the keys pushing into a face without deleting the speed the player arrived with (0.1.19).
		float g_airInput[2]{ 0.0f, 0.0f };

		void AirAccelerate(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			g_airInput[0] = g_airInput[1] = 0.0f;
			float       dt = a_c->stepInfo.deltaTime;
			if (!(dt > 0.0f && dt < 0.1f)) {
				dt = 1.0f / 60.0f;
			}

			RE::hkVector4 current;
			a_c->GetLinearVelocityImpl(current);  // what the character is actually doing (havok units/s)
			auto& out = a_c->outVelocity;  // what the game wants this frame (input + gravity)
			float wishX = out.quad.m128_f32[0];
			float wishY = out.quad.m128_f32[1];
			float vx = current.quad.m128_f32[0];
			float vy = current.quad.m128_f32[1];

			// Direct input: the keys' direction at the player's pace (Source wishspeed), else the game's wish.
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (float dx, dy, dm; DirectWish(player, dx, dy, dm)) {
				int         mode = 3;
				const float pace = dm > 0.0f ? WishSpeedFor(player, mode) * dm / kHavokToGame : 0.0f;
				wishX = dx * pace;
				wishY = dy * pace;
			}

			const float wishSpeed = std::sqrt(wishX * wishX + wishY * wishY);
			if (wishSpeed > 1e-4f) {
				const float dirX = wishX / wishSpeed;
				const float dirY = wishY / wishSpeed;
				const float cap = s.airWishCap / kHavokToGame;
				const float wishSpd = (std::min)(wishSpeed, cap);
				const float addSpeed = wishSpd - (vx * dirX + vy * dirY);
				if (addSpeed > 0.0f) {
					const float accel = (std::min)(s.airAccel * wishSpeed * dt, addSpeed);
					vx += accel * dirX;
					vy += accel * dirY;
					g_airInput[0] = accel * dirX;
					g_airInput[1] = accel * dirY;
				}
			}
			out.quad.m128_f32[0] = vx;
			out.quad.m128_f32[1] = vy;
		}

		// Extra Source rules while on a face steeper than the limit (runs after AirAccelerate):
		//  Clip: whatever horizontal velocity still points INTO the face is removed, so pushing into the slope
		//  gains nothing; sliding down and strafing along the face are kept. No surfing: speed across the face
		//  is capped at the air cap. Havok then slides the player down the face.
		// Guard: a slide must go DOWN. If the rays see only steep ground but something (a corner inside Havok's keep
		// distance) has held the player from descending for 0.3 s, nudge them off it down the face (60 u/s) - in
		// Source nothing can hold a player the ground trace says is unsupported.
		std::chrono::steady_clock::time_point g_heldSince{};

		void SlipOffEdge(RE::bhkCharacterController* a_c, const float* a_n)
		{
			RE::hkVector4 v;
			a_c->GetLinearVelocityImpl(v);
			const auto now = std::chrono::steady_clock::now();
			const float vz = v.quad.m128_f32[2] * kHavokToGame;
			if (vz < -20.0f || vz > 10.0f) {  // descending = not held; rising (a jump) = not held either (0.2.1)
				g_heldSince = {};
				return;
			}
			if (g_heldSince == std::chrono::steady_clock::time_point{}) {
				g_heldSince = now;
				return;
			}
			if (now - g_heldSince < std::chrono::milliseconds(300)) {
				return;
			}
			const float hx = a_n[0], hy = a_n[1];
			const float hLen = std::sqrt(hx * hx + hy * hy);
			if (hLen < 1e-4f) {
				return;
			}
			auto&       out = a_c->outVelocity.quad.m128_f32;
			const float want = 60.0f / kHavokToGame;
			const float along = (out[0] * hx + out[1] * hy) / hLen;
			if (along < want) {
				out[0] += (want - along) * hx / hLen;
				out[1] += (want - along) * hy / hLen;
			}
			static auto s_lastLog = std::chrono::steady_clock::time_point{};
			if (now - s_lastLog > std::chrono::seconds(1)) {
				s_lastLog = now;
				SKSE::log::info("slide: held by an edge for {} ms - nudging off down the face",
					std::chrono::duration_cast<std::chrono::milliseconds>(now - g_heldSince).count());
			}
		}

		// 0.1.19: momentum is kept on contact. 0.1.1-0.1.18 removed ALL horizontal speed into the face and cut speed
		// across it to 53 u/s at once, so landing on a steep ramp at 592 u/s left 57 (0.1.18 lab 11:35:15) and the slide
		// started from rest - the "tiny elevator". Source keeps the speed and only bends it along the plane
		// (ClipVelocity); Havok's proxy does that bend itself when it meets the face (maxSlope 90), so we leave momentum
		// alone and only:
		//  1. stop the KEYS pushing into the face: the into-face part of this step's air-control push is removed
		//     (holding W at a slope still can't climb it, the 0.0.x "hold W to cheat Havok"),
		//  2. no surfing (design decision): speed ACROSS the face above the air cap bleeds off at Source's ground
		//     friction rate instead of vanishing, so a diagonal landing carries on briefly but can't be held.
		void SlideClip(RE::bhkCharacterController* a_c, const float* a_faceNormal)
		{
			const auto& s = Settings::GetMovement();
			auto&       out = a_c->outVelocity;
			float       vx = out.quad.m128_f32[0];
			float       vy = out.quad.m128_f32[1];

			// The face we slide on: the ray's real face normal when we have one, else Havok's surface normal.
			const float* n = a_faceNormal ? a_faceNormal : a_c->surfaceInfo.surfaceNormal.quad.m128_f32;
			const float nLen = std::sqrt(n[0] * n[0] + n[1] * n[1]);
			if (nLen > 1e-4f) {
				const float nx = n[0] / nLen;  // horizontal, pointing down the face (out of it)
				const float ny = n[1] / nLen;
				// 0.2.1: rising (a jump taking off from a lip or a toe) only the no-climb rule below applies. 0.2.0 also bled
				// speed along the lip and removed the keys' push while the hull's rim still grazed the lip corner after
				// takeoff: the jump went where the lip's face pointed, with no A/D control (0.2.0 lab, ramp tops). A rising
				// player isn't sliding on anything, so jump commitment is the only air rule then, as on flat ground.
				const bool rising = out.quad.m128_f32[2] * kHavokToGame > 10.0f;
				const float inputInto = g_airInput[0] * nx + g_airInput[1] * ny;  // < 0 = keys pushing into the face
				if (inputInto < 0.0f && !rising) {
					vx -= inputInto * nx;
					vy -= inputInto * ny;
				}
				// 0.1.21: a steep face never adds height. Havok bends speed into the face along it, which also turns
				// running speed into climb: a jump at the toe of the 60-degree ramp went 66-89 u up (apex 38; 0.1.20 lab
				// 12:17:04-09, the "catapult"). Coming DOWN onto a face the bend is kept (a fast slide, no elevator); level
				// or rising, the horizontal speed into the face is removed, so the face is a wall, not a launch ramp.
				if (out.quad.m128_f32[2] >= 0.0f) {
					const float into = vx * nx + vy * ny;
					if (into < 0.0f) {
						vx -= into * nx;
						vy -= into * ny;
					}
				}
				const float tx = -ny;
				const float ty = nx;
				const float across = vx * tx + vy * ty;
				const float cap = s.airWishCap / kHavokToGame;
				const float mag = std::abs(across);
				if (mag > cap && !rising) {
					const float control = (std::max)(mag, s.stopSpeed / kHavokToGame);
					const float newMag = (std::max)(mag - control * s.groundFriction * StepTime(a_c), cap);
					const float delta = std::copysign(newMag, across) - across;
					vx += delta * tx;
					vy += delta * ty;
				}
			}
			g_airInput[0] = g_airInput[1] = 0.0f;

			out.quad.m128_f32[0] = vx;
			out.quad.m128_f32[1] = vy;
		}

		// A slide is not a fall: keep the game's fall start at the current height while sliding. With Source
		// fall damage on, damage comes from impact speed (FallDamage) and this only keeps the game's own
		// fall-height users (landing animations, NPC-style checks) from seeing a slide as a long drop.
		void KeepFallStart(RE::bhkCharacterController* a_c)
		{
			RE::hkVector4 pos;
			a_c->GetPosition(pos, true);
			a_c->fallStartHeight = pos.quad.m128_f32[2] * kHavokToGame;
		}

		// Diagnostics: a player who should be sliding but isn't moving. Logs what Havok is holding (every
		// cached contact) and the velocity the game asked for vs what the character actually does.
		void WatchForStall(RE::bhkCharacterController* a_c, bool a_sliding)
		{
			float dt = a_c->stepInfo.deltaTime;
			if (!(dt > 0.0f && dt < 0.1f)) {
				dt = 1.0f / 60.0f;
			}
			RE::hkVector4 v;
			a_c->GetLinearVelocityImpl(v);
			const auto& q = v.quad.m128_f32;
			const float speed = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) * kHavokToGame;
			if (!a_sliding || speed > 3.0f) {
				if (g_stallTime > 0.25f) {
					SKSE::log::info("stall: ended after {:.2f} s (speed {:.1f} u/s)", g_stallTime, speed);
				}
				g_stallTime = 0.0f;
				g_nextStallLog = 0.0f;
				return;
			}
			g_stallTime += dt;
			if (g_stallTime < 0.25f || g_stallTime < g_nextStallLog) {
				return;
			}
			g_nextStallLog = g_stallTime + 1.0f;

			const auto& o = a_c->outVelocity.quad.m128_f32;
			SKSE::log::info("stall: {:.2f} s sliding without moving. asked ({:+.1f},{:+.1f},{:+.1f}) got ({:+.1f},{:+.1f},{:+.1f}) u/s, havok support {}, surface {:.1f} deg, flags 0x{:08X}",
				g_stallTime, o[0] * kHavokToGame, o[1] * kHavokToGame, o[2] * kHavokToGame, q[0] * kHavokToGame, q[1] * kHavokToGame,
				q[2] * kHavokToGame, HavokSupport(a_c), SurfaceDeg(a_c), Flags(a_c));
			if (auto* proxy = GetProxy(a_c)) {
				const auto count = proxy->manifold.size();
				SKSE::log::info("stall: {} cached contacts, friction {:.2f}, refresh {}", count, proxy->dynamicFriction,
					proxy->refreshManifoldInCheckSupport ? "on" : "off");
				for (std::int32_t i = 0; i < count && i < 12; ++i) {
					const auto& cp = proxy->manifold[i].contact;
					const auto& n = cp.separatingNormal.quad.m128_f32;
					const auto& p = cp.position.quad.m128_f32;
					const float ang = std::acos(std::clamp(n[2], -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
					SKSE::log::info("stall:   #{} normal ({:+.3f},{:+.3f},{:+.3f}) = {:.1f} deg, distance {:+.2f} u, at ({:.0f},{:.0f},{:.0f})",
						i, n[0], n[1], n[2], ang, n[3] * kHavokToGame, p[0] * kHavokToGame, p[1] * kHavokToGame, p[2] * kHavokToGame);
				}
			}
		}

		void InAirHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			const bool player = PlayerOnFoot(a_c);
			if (player) {
				EnforceLimits(a_c);
				Hull::UpdateCrouch(a_c);
				FallDamage::NoteInAir(a_c);  // velocity before this step: the speed we are falling at
			}
			const bool  applies = a_c && Applies(a_c);
			GroundProbe probe;
			// 0.1.18: in the air, a slide needs the hull to actually touch something (Havok support contact). The rays
			// accept steep hits deep enough to cover a flat bottom resting on a face (60 deg: 68 u), so a jump arc that
			// only PASSED OVER a steep ramp counted as sliding and the across-face cap cut the player to 53 u/s in mid-air
			// (0.1.17 lab 10:48:43, 10:49:01, 10:49:33: 338 -> 83/53/86 u/s, then a straight drop - the "invisible wall"
			// and "won't even let me try to jump onto it"). Source clips only against planes the hull really hits.
			const bool  touching = a_c && a_c->supportCount > 0;
			const bool  sliding = applies && IsSliding(a_c, &probe) && (!player || touching);
			if (applies) {
				SetSlideFriction(a_c, sliding);
			}
			if (player && Input::PeekJumpTimingMs() > 0 && Input::NowMs() - Input::PeekJumpTimingMs() > 150) {
				Input::ClearJumpTiming();  // a press in the air is not a jump attempt (mantle, ladder) - nothing to report
			}
			// The in-air handler snaps back to on-ground whenever Support is set; keep it (and jump) clear.
			if (sliding) {
				Flags(a_c) &= ~(kSupport | kCanJump);
			}
			const bool  ownGravity = player && Settings::GetMovement().sourceGravity;
			const float vanillaG = ownGravity ? VanillaAirGravity(a_c) : 0.0f;
			g_origInAir(a_state, a_c);
			// The handler hands over to on-ground itself on landing (and runs that handler, which owns this step's
			// velocity then): the air rules below only apply while the player is still in the air.
			const bool stillInAir = a_c && CurrentState(a_c) == kStateInAir;
			if (player && stillInAir) {
				RE::hkVector4 vNow;
				a_c->GetLinearVelocityImpl(vNow);
				g_lastAirVz = vNow.quad.m128_f32[2] * kHavokToGame;
				g_wasInAir = true;
				if (Moves::InAir(a_c)) {
					return;  // I1: a special move owns this step (ladder, rope, mantle)
				}
				++g_airSteps;
				if (!sliding && Settings::GetMovement().sourceGroundMove) {
					StayOnGround(a_c);
				}
			}
			// Source gravity: swap the handler's gravity term for ours (one value, rising and falling alike);
			// everything else the handler did to the vertical velocity is kept.
			if (ownGravity && stillInAir) {
				const float ours = FallDamage::PlayerGravity(a_c, true) / kHavokToGame;
				a_c->outVelocity.quad.m128_f32[2] += (vanillaG - ours) * StepTime(a_c);
			}
			if (player && stillInAir && (sliding || Settings::GetMovement().airControl)) {
				AirAccelerate(a_c);
			}
			// Momentum through the landing: the landing happens inside the in-air step (the handler sees Support and
			// hands over), and Bethesda's grip (extraDownStaticFriction 5.77 when the "moving" flag is clear) acts on that
			// very contact - 0.1.11 only cleared it on the ground, one step late (0.1.11 lab: 0 u/s on every landing).
			if (player) {
				const auto& o = a_c->outVelocity.quad.m128_f32;
				if (std::sqrt(o[0] * o[0] + o[1] * o[1]) * kHavokToGame > 5.0f) {
					Flags(a_c) |= kNoFriction;
				}
			}
			if (sliding) {
				SlideClip(a_c, probe.verdict == Ground::kSteep ? probe.steepNormal : nullptr);
				if (probe.verdict == Ground::kSteep) {
					SlipOffEdge(a_c, probe.steepNormal);
				}
				KeepFallStart(a_c);
			} else {
				g_heldSince = {};
			}
			if (applies) {
				WatchForStall(a_c, sliding);
			}
		}

		// Source step rule (0.1.21). Bethesda's step test (78310, called from the proxy's constraint callback 79130 for
		// every steep contact) lets the hull step onto anything about step height (31 u) high - including the toe of a
		// steep ramp, which it flattens into a step. That was the "invisible step up" on the ramp lips and the perch
		// 17-23 u up the 60/70-degree faces (0.1.19 lab). Source's StepMove only keeps a step whose landing surface is
		// walkable (normal.z >= 0.7). Invariant: the player steps up only onto walkable ground. The step is kept when
		// a ray dropped just past the contact, from step height above the feet, lands on walkable ground (a stair
		// tread, a ledge top); a steep landing (a ramp face) refuses it, and the game treats the contact as a wall.
		using StepTest_t = bool (*)(RE::bhkCharacterController*, const RE::hkContactPoint*);
		StepTest_t g_origStepTest{ nullptr };
		std::atomic<int> g_stepsRefused{ 0 };

		bool StepTestHook(RE::bhkCharacterController* a_c, const RE::hkContactPoint* a_cp)
		{
			const bool step = g_origStepTest(a_c, a_cp);
			if (!step || !a_cp || !Settings::GetMovement().sourceStepRule) {
				return step;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || player->GetCharController() != a_c) {
				return step;
			}
			auto* world = a_c->GetHavokWorld();
			if (!world) {
				return step;
			}
			const auto& p = a_cp->position.quad.m128_f32;          // havok units
			const auto& n = a_cp->separatingNormal.quad.m128_f32;  // out of the obstacle, toward the player
			const float hl = std::sqrt(n[0] * n[0] + n[1] * n[1]);
			if (hl < 1e-4f) {
				return step;
			}
			constexpr float k = 1.0f / kHavokToGame;
			const float     ix = -n[0] / hl, iy = -n[1] / hl;  // horizontal, into the obstacle
			const float     x = p[0] + ix * 4.0f * k, y = p[1] + iy * 4.0f * k;
			const float     feet = player->GetPositionZ() * k;
			const float     top = feet + a_c->unk30C + 2.0f * k;
			RE::CFilter     filter;
			a_c->GetCollisionFilterInfo(filter);
			RE::bhkPickData pick{};
			pick.rayInput.from = RE::hkVector4(x, y, top, 0.0f);
			pick.rayInput.to = RE::hkVector4(x, y, feet - 2.0f * k, 0.0f);
			pick.rayInput.filterInfo = filter;
			world->PickObject(pick);
			if (pick.pickFailed || !pick.rayOutput.HasHit()) {
				return step;
			}
			const float nz = pick.rayOutput.normal.quad.m128_f32[2];
			if (nz >= a_c->zNormal) {
				return step;  // walkable landing: a real step
			}
			const int count = g_stepsRefused.fetch_add(1) + 1;
			if (count <= 5 || count % 50 == 0) {
				SKSE::log::info("step: refused onto a {:.0f}-degree face (Source: steps land on walkable ground only), {} refused so far",
					std::acos((std::clamp)(nz, -1.0f, 1.0f)) * 57.29578f, count);
			}
			return false;
		}

		// Sprint jump: the player's JumpHandler::ProcessButton (ID 42423) refuses to jump while the sprinting bit
		// (actorState1 0x100) is set, via ID 38986 at +0xFD. That call site is only used for this check.
		using StateBits_t = bool (*)(void*, std::uint16_t);
		StateBits_t g_origStateBits{ nullptr };

		// The same handler also asks ID 37949 (at +0xE1) and bails if it says yes; SprintJumpSSE (aers) skips both
		// checks. 37949 is only bypassed while the player is sprinting, so whatever else it guards stays vanilla.
		using ActorCheck_t = bool (*)(RE::Actor*);
		ActorCheck_t g_origSprintGate{ nullptr };

		bool SprintGateCheck(RE::Actor* a_actor)
		{
			if (Settings::GetMovement().sprintJump && a_actor && a_actor == RE::PlayerCharacter::GetSingleton()) {
				const auto* st = a_actor->AsActorState();
				if (st && st->IsSprinting()) {
					return false;
				}
			}
			return g_origSprintGate(a_actor);
		}

		bool SprintJumpCheck(void* a_state, std::uint16_t a_mask)
		{
			if (a_mask == 0x100 && Settings::GetMovement().sprintJump) {
				return false;  // "not sprinting" as far as the jump is concerned
			}
			return g_origStateBits(a_state, a_mask);
		}

		// Jump height owner for the player: the jumping handler is the one place the game turns jumpHeight into
		// takeoff speed (every jump path - 37257, 37888, 0x7cf218 - only sets jumpHeight and asks for this state).
		// Source: 21 HU = 37.3 u at player scale. Skyrim's own multipliers (actor scale, x2 swimming) are kept by
		// scaling, not replacing: height x (ours / fJumpHeightMin). Restored after, so nothing compounds.
		void JumpingHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			const float want = Settings::GetMovement().jumpHeight;
			const auto  wanted = a_c ? WantState(a_c) : 0u;
			const bool  jumpsNow = a_c && wanted != 0 && wanted != 3;  // the handler's own early-out (80102)
			if (!jumpsNow || !PlayerOnFoot(a_c)) {
				g_origJumping(a_state, a_c);
				return;
			}
			g_jumped = true;
			static RE::Setting* gmst = RE::GameSettingCollection::GetSingleton()->GetSetting("fJumpHeightMin");
			const float vanilla = gmst ? gmst->GetFloat() : 0.0f;
			const float heightScale = (want > 0.0f && vanilla > 0.0f) ? want / vanilla : 1.0f;
			// The handler takes off at sqrt(2 g h) with WORLD gravity; the player rises under PlayerGravity, so h is
			// scaled by their ratio to keep the apex where it should be.
			const float gWorld = FallDamage::GravityUnits(a_c);
			const float gRise = FallDamage::PlayerGravity(a_c, false);
			const float gravityScale = (gWorld > 1.0f && gRise > 1.0f) ? gRise / gWorld : 1.0f;
			const float saved = a_c->jumpHeight;
			a_c->jumpHeight = saved * heightScale * gravityScale;
			const std::int64_t key = Input::TakeJumpTimingMs();
			const std::int64_t lag = key > 0 ? Input::NowMs() - key : -1;
			SKSE::log::info("jump: apex {:.1f} u (vanilla {:.1f}), takeoff {:.0f} u/s, rising gravity {:.0f} u/s^2, {}",
				saved * heightScale * kHavokToGame, saved * kHavokToGame,
				std::sqrt(2.0f * gWorld * std::abs(a_c->jumpHeight) * kHavokToGame), gRise,
				lag >= 0 && lag < 2000 ? std::format("takeoff {} ms after the Jump key", lag) : std::string("no recent Jump key"));
			g_origJumping(a_state, a_c);
			a_c->jumpHeight = saved;
			// Bunny-hop cap (HL2-family PreventBunnyJumping): takeoff horizontal speed held to fBhopCap x the pace (never
			// below run pace). No-surf rule: chained jumps can't build speed.
			const auto& m = Settings::GetMovement();
			if (m.bhopCap > 0.0f) {
				const float pace = (std::max)(PlayerPace(), m.speedRun);
				auto&       o = a_c->outVelocity.quad.m128_f32;
				float       vx = o[0] * kHavokToGame, vy = o[1] * kHavokToGame;
				const float before = std::sqrt(vx * vx + vy * vy);
				MoveMath::BhopCap(vx, vy, pace, m.bhopCap);
				if (std::sqrt(vx * vx + vy * vy) < before - 0.5f) {
					SKSE::log::info("jump: bunny-hop cap {:.0f} -> {:.0f} u/s", before, std::sqrt(vx * vx + vy * vy));
				}
				o[0] = vx / kHavokToGame;
				o[1] = vy / kHavokToGame;
			}
		}
	}

	void EnforceLimits(RE::bhkCharacterController* a_c)
	{
		if (!a_c) {
			return;
		}
		const auto& s = Settings::GetMovement();
		constexpr float deg2rad = std::numbers::pi_v<float> / 180.0f;

		// Bethesda's walkable threshold: vanilla 47 deg (cos 0.682). Only replaced when a limit is set.
		if (s.maxSlopeDeg < 90.0f) {
			const float want = std::cos(s.maxSlopeDeg * deg2rad);
			if (std::abs(a_c->zNormal - want) > 1e-5f) {
				SKSE::log::info("walkable threshold: {:.2f} deg -> {:.2f} deg (controller zNormal {:.4f} -> {:.4f})",
					std::acos(std::clamp(a_c->zNormal, -1.0f, 1.0f)) / deg2rad, s.maxSlopeDeg, a_c->zNormal, want);
				a_c->zNormal = want;
			}
		}

		// 0.2.1: Bethesda's step height (controller +0x30C, havok units; vanilla 31 u) = Source sv_stepsize at player scale,
		// so its own step test agrees with StepUp (which owns step-ups for the player). 0 = leave it.
		if (s.stepHeight > 0.0f && PlayerOnFoot(a_c)) {
			const float want = s.stepHeight / kHavokToGame;
			if (std::abs(a_c->unk30C - want) > 1e-5f) {
				SKSE::log::info("step height: {:.1f} u -> {:.1f} u", a_c->unk30C * kHavokToGame, s.stepHeight);
				a_c->unk30C = want;
			}
		}
		if (auto* proxy = GetProxy(a_c)) {
			const float wantHavok = std::cos(s.havokMaxSlopeDeg * deg2rad);
			if (std::abs(proxy->maxSlopeCosine - wantHavok) > 1e-5f) {
				SKSE::log::info("havok slope limit: {:.2f} deg -> {:.2f} deg",
					std::acos(std::clamp(proxy->maxSlopeCosine, -1.0f, 1.0f)) / deg2rad, s.havokMaxSlopeDeg);
				proxy->maxSlopeCosine = wantHavok;
			}
			if (proxy->refreshManifoldInCheckSupport != s.refreshContacts) {
				proxy->refreshManifoldInCheckSupport = s.refreshContacts;
				SKSE::log::info("contact refresh on every support check: {}", s.refreshContacts ? "on" : "off");
			}
		}
	}

	void Install()
	{
		Moves::SetPaceSource(PlayerPace);
		REL::Relocation<std::uintptr_t> onGround{ RE::VTABLE_bhkCharacterStateOnGround[0] };
		REL::Relocation<std::uintptr_t> inAir{ RE::VTABLE_bhkCharacterStateInAir[0] };
		REL::Relocation<std::uintptr_t> jumping{ RE::VTABLE_bhkCharacterStateJumping[0] };
		g_origOnGround = reinterpret_cast<Handler_t>(onGround.write_vfunc(kHandlerSlot, OnGroundHook));
		g_origInAir = reinterpret_cast<Handler_t>(inAir.write_vfunc(kHandlerSlot, InAirHook));
		g_origJumping = reinterpret_cast<Handler_t>(jumping.write_vfunc(kHandlerSlot, JumpingHook));
		if (Settings::GetMovement().sourceStepRule) {
			const REL::Relocation<std::uintptr_t> stepSite{ REL::ID(79130), 0x545 };
			const REL::Relocation<std::uintptr_t> stepFn{ REL::ID(78310) };
			const auto* sb = reinterpret_cast<const std::uint8_t*>(stepSite.address());
			const bool  okStep = sb[0] == 0xE8 && stepSite.address() + 5 + *reinterpret_cast<const std::int32_t*>(stepSite.address() + 1) == stepFn.address();
			if (okStep) {
				g_origStepTest = reinterpret_cast<StepTest_t>(SKSE::GetTrampoline().write_call<5>(stepSite.address(), StepTestHook));
				SKSE::log::info("step rule: Source (steps only onto walkable ground)");
			} else {
				SKSE::log::info("step rule: call site not as expected - left vanilla");
			}
		}
		if (Settings::GetMovement().sprintJump) {
			const REL::Relocation<std::uintptr_t> site{ REL::ID(42423), 0xFD };
			const REL::Relocation<std::uintptr_t> stateBits{ REL::ID(38986) };
			const auto* b = reinterpret_cast<const std::uint8_t*>(site.address());
			const REL::Relocation<std::uintptr_t> gateSite{ REL::ID(42423), 0xE1 };
			const REL::Relocation<std::uintptr_t> gateFn{ REL::ID(37949) };
			const auto* g = reinterpret_cast<const std::uint8_t*>(gateSite.address());
			const bool  okBits = b[0] == 0xE8 && site.address() + 5 + *reinterpret_cast<const std::int32_t*>(site.address() + 1) == stateBits.address();
			const bool  okGate = g[0] == 0xE8 && gateSite.address() + 5 + *reinterpret_cast<const std::int32_t*>(gateSite.address() + 1) == gateFn.address();
			if (okBits && okGate) {
				g_origStateBits = reinterpret_cast<StateBits_t>(SKSE::GetTrampoline().write_call<5>(site.address(), SprintJumpCheck));
				g_origSprintGate = reinterpret_cast<ActorCheck_t>(SKSE::GetTrampoline().write_call<5>(gateSite.address(), SprintGateCheck));
				SKSE::log::info("sprint jump: enabled (both of the jump handler's sprint checks bypassed while sprinting)");
			} else {
				SKSE::log::info("sprint jump: call sites not as expected ({} / {}) - left vanilla", okBits, okGate);
			}
		}
		const auto& s = Settings::GetMovement();
		SKSE::log::info("state hooks: on-ground {:p}, in-air {:p}, jumping {:p}; slide fix {}, air control {}, jump height {}",
			reinterpret_cast<void*>(g_origOnGround), reinterpret_cast<void*>(g_origInAir), reinterpret_cast<void*>(g_origJumping),
			s.slideFix ? "on" : "off", s.airControl ? "Source (jump commitment)" : "vanilla outside slides",
			s.jumpHeight > 0.0f ? std::format("{:.1f} u (Source)", s.jumpHeight) : std::string("vanilla"));
	}

	void InstallInputWatch()
	{
		Input::Install();
	}
}
