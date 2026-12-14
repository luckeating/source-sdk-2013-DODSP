#include "SlideFix.h"

#include "MovementProbe.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

// Reverse-engineered from SkyrimSE 1.7.104 (notes: MOVEMENT_FINDINGS.md, "Research pass 2").
//   bhkCharacterController +0x1A0  Havok supportedState (0 unsupported, 1 sliding, 2 supported)
//                          +0x1F8  hkpCharacterStateManager*  (states[type] at +0x10 + 8*type)
//                          +0x200  current state type
//                          +0x218  flags  (kSupport 1<<8, kCanJump 1<<10)
//                          +0x21C  wanted state (0xB = none)
//   ID 78280  commit wanted state (current = wanted, wanted = none)
//   On-ground handler ID 80106, in-air handler ID 80098 = bhkCharacterState* vtable slot 8.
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
		constexpr std::uint32_t kAllowJumpNoContact = 1u << 4;
		constexpr std::uint32_t kStateInAir = 2;
		constexpr std::uint32_t kSliding = 1;
		constexpr float         kHavokToGame = 69.99124f;
		constexpr std::size_t   kHandlerSlot = 8;

		Handler_t         g_origOnGround{ nullptr };
		Handler_t         g_origInAir{ nullptr };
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

		bool IsPlayerController(RE::bhkCharacterController* a_c)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetCharController() == a_c;
		}

		// The fix only ever acts on the player, with the fix enabled and a real slope limit, outside noclip.
		bool Applies(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			if (!s.slideFix || s.maxSlopeDeg >= 90.0f || IsNoclipOn()) {
				return false;
			}
			return IsPlayerController(a_c);
		}

		// Owner of "is there walkable ground under you": Bethesda's own constraint callback (ID 79130),
		// which since 0.1.0 sorts every contact by OUR limit (controller zNormal) and counts the walkable
		// ones each step (supportCount). Replaces 0.0.7-0.1.0's separate angle maths, which disagreed with
		// it on stair edges (cone wall 65 deg -> 33 ms slide flickers, 0.1.0 lab run).
		//   sliding (contact)  = touching something (Havok support != none), no walkable contact,
		//                        and not a contact Bethesda flattened into a step.
		//   sliding (hover)    = on-ground, nothing touching, but Bethesda's ground ray hit a face steeper than
		//                        the limit (kAllowJumpNoContact) - checked after the game's handler ran its ray.
		bool IsSliding(RE::bhkCharacterController* a_c)
		{
			if (Flags(a_c) & kTryStep) {
				return false;
			}
			if (HavokSupport(a_c) == 0) {
				return false;
			}
			return a_c->supportCount <= 0;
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
					SKSE::log::info("slide: started ({}) on a {:.1f} deg surface, walkable contacts {} -> in-air (gravity on)", a_why,
						SurfaceDeg(a_c), a_c->supportCount);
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

		void OnGroundHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			if (a_c && IsPlayerController(a_c)) {
				EnforceLimits(a_c);
			}
			if (a_c && Applies(a_c) && IsSliding(a_c)) {
				SwitchToInAir(a_c, "contact");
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

			// Hover case: the game's ray (fired inside the handler above) found only steep ground under a
			// player Havok says is touching nothing. Hand over to in-air; the in-air handler runs next step.
			if (a_c && Applies(a_c) && IsHoveringOverSteep(a_c)) {
				SwitchToInAir(a_c, "hover");
			}
		}

		// Source rules for an airborne player on a face steeper than the limit (gamemovement.cpp):
		//  1. AirAccelerate: input may only add speed up to a tiny wish cap (30 HU/s), so holding a
		//     direction can't out-push gravity.
		//  2. Clip: whatever horizontal velocity still points INTO the face is removed, so pushing into
		//     the slope gains nothing; sliding down and strafing along the face are kept.
		// Vertical velocity (the game's gravity) is left alone; Havok then slides the player down the face.
		void ApplySourceSlideRules(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			float       dt = a_c->stepInfo.deltaTime;
			if (!(dt > 0.0f && dt < 0.1f)) {
				dt = 1.0f / 60.0f;
			}

			RE::hkVector4 current;
			a_c->GetLinearVelocityImpl(current);  // what the character is actually doing (havok units/s)
			auto&       out = a_c->outVelocity;    // what the game wants this frame (input + gravity)
			const float wishX = out.quad.m128_f32[0];
			const float wishY = out.quad.m128_f32[1];
			float       vx = current.quad.m128_f32[0];
			float       vy = current.quad.m128_f32[1];

			const float wishSpeed = std::sqrt(wishX * wishX + wishY * wishY);
			if (wishSpeed > 1e-4f) {
				const float dirX = wishX / wishSpeed;
				const float dirY = wishY / wishSpeed;
				const float cap = s.slideAirWishCap / kHavokToGame;
				const float wishSpd = (std::min)(wishSpeed, cap);
				const float addSpeed = wishSpd - (vx * dirX + vy * dirY);
				if (addSpeed > 0.0f) {
					const float accel = (std::min)(s.slideAirAccel * wishSpeed * dt, addSpeed);
					vx += accel * dirX;
					vy += accel * dirY;
				}
			}

			const auto& n = a_c->surfaceInfo.surfaceNormal.quad.m128_f32;
			const float nLen = std::sqrt(n[0] * n[0] + n[1] * n[1]);
			if (nLen > 1e-4f) {
				const float nx = n[0] / nLen;
				const float ny = n[1] / nLen;
				const float into = vx * nx + vy * ny;  // < 0 = pushing into the face
				if (into < 0.0f) {
					vx -= into * nx;
					vy -= into * ny;
				}
				// No surfing (design decision): speed ACROSS the face is capped at the air-control cap, so
				// strafing (A/D) can't build momentum; speed down the face comes from gravity alone.
				const float tx = -ny;
				const float ty = nx;
				const float across = vx * tx + vy * ty;
				const float cap = s.slideAirWishCap / kHavokToGame;
				if (std::abs(across) > cap) {
					const float excess = across - std::copysign(cap, across);
					vx -= excess * tx;
					vy -= excess * ty;
				}
			}

			out.quad.m128_f32[0] = vx;
			out.quad.m128_f32[1] = vy;
		}

		// A slide is not a fall: keep the fall start at the current height while sliding, so only a real
		// drop after leaving the face counts toward fall damage.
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
			if (a_c && IsPlayerController(a_c)) {
				EnforceLimits(a_c);
			}
			const bool applies = a_c && Applies(a_c);
			const bool sliding = applies && IsSliding(a_c);
			if (applies) {
				SetSlideFriction(a_c, sliding);
			}
			// The in-air handler snaps back to on-ground whenever Support is set; keep it (and jump) clear.
			if (sliding) {
				Flags(a_c) &= ~(kSupport | kCanJump);
			}
			g_origInAir(a_state, a_c);
			if (sliding) {
				ApplySourceSlideRules(a_c);
				KeepFallStart(a_c);
			}
			if (applies) {
				WatchForStall(a_c, sliding);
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
		REL::Relocation<std::uintptr_t> onGround{ RE::VTABLE_bhkCharacterStateOnGround[0] };
		REL::Relocation<std::uintptr_t> inAir{ RE::VTABLE_bhkCharacterStateInAir[0] };
		g_origOnGround = reinterpret_cast<Handler_t>(onGround.write_vfunc(kHandlerSlot, OnGroundHook));
		g_origInAir = reinterpret_cast<Handler_t>(inAir.write_vfunc(kHandlerSlot, InAirHook));
		SKSE::log::info("slide fix: hooked on-ground handler {:p} and in-air handler {:p} ({})",
			reinterpret_cast<void*>(g_origOnGround), reinterpret_cast<void*>(g_origInAir),
			Settings::GetMovement().slideFix ? "enabled" : "disabled in ini");
	}
}
