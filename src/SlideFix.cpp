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
		constexpr std::uint32_t kStateInAir = 2;
		constexpr std::uint32_t kSliding = 1;
		constexpr float         kHavokToGame = 69.99124f;
		constexpr std::size_t   kHandlerSlot = 8;

		Handler_t         g_origOnGround{ nullptr };
		Handler_t         g_origInAir{ nullptr };
		std::atomic<bool> g_sliding{ false };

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

		// The fix only ever acts on the player, with the fix enabled and a real slope limit, outside noclip.
		bool Applies(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			if (!s.slideFix || s.maxSlopeDeg >= 90.0f || IsNoclipOn()) {
				return false;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetCharController() == a_c;
		}

		bool IsSliding(RE::bhkCharacterController* a_c) { return HavokSupport(a_c) == kSliding; }

		void NoteSliding(bool a_now, RE::bhkCharacterController* a_c)
		{
			if (g_sliding.exchange(a_now) != a_now) {
				if (a_now) {
					SKSE::log::info("slide: started on a {:.1f} deg surface -> in-air (gravity on)", SurfaceDeg(a_c));
				} else {
					SKSE::log::info("slide: ended (havok support {}, state {})", HavokSupport(a_c), CurrentState(a_c));
				}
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

		void OnGroundHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			if (a_c && Applies(a_c) && IsSliding(a_c)) {
				static REL::Relocation<void (*)(RE::bhkCharacterController*)> commitState{ REL::ID(78280) };

				Flags(a_c) &= ~(kSupport | kCanJump);
				RE::hkVector4 pos;
				a_c->GetPosition(pos, true);
				a_c->fallStartHeight = pos.quad.m128_f32[2] * kHavokToGame;
				WantState(a_c) = kStateInAir;
				commitState(a_c);
				NoteSliding(true, a_c);
				RunCurrentStateHandler(a_c);  // in-air handler (through our hook), same frame, as the game does
				return;
			}
			if (a_c && g_sliding.load() && Applies(a_c)) {
				NoteSliding(false, a_c);
			}
			g_origOnGround(a_state, a_c);
		}

		void InAirHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			// The in-air handler snaps back to on-ground whenever Support is set; keep it clear while sliding.
			if (a_c && Applies(a_c) && IsSliding(a_c)) {
				Flags(a_c) &= ~(kSupport | kCanJump);
			}
			g_origInAir(a_state, a_c);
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
