#include "FallDamage.h"

#include "Magic.h"

#include "MovementProbe.h"
#include "Settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>

// Reverse-engineered from SkyrimSE 1.7.104 (MOVEMENT_FINDINGS.md, "Research pass 5").
//   ID 38273  float CalcFallDamage(Actor*, float fallHeight, float minHeightMult)
//             player: ((h - fJumpFallHeightMin*mult) * fJumpFallHeightMult) ^ fJumpFallHeightExponent,
//             no damage when >= 70% under water, then perk entry point kModFallingDamage. Computes only.
//   Callers:  ID 37336 +0x35 (mult 0.25)   ID 37998 +0xAB (landing, mult 1.0) -> Actor::DoDamage.
//   ID 78269  fall height = fallStartHeight - z (game units), the input both callers pass.
//   ID 77838  world gravity vector for the controller's havok world (used by the jump handler 80102).
//   ID 389444 fInAirFallingCharGravityMult:Havok (1.35): the in-air handler's gravity multiplier past the apex.

namespace Ashan::FallDamage
{
	namespace
	{
		using CalcFallDamage_t = float (*)(RE::Actor*, float, float);
		using Clock = std::chrono::steady_clock;

		constexpr float kHavokToGame = 69.99124f;

		CalcFallDamage_t g_origCalc37336{ nullptr };
		CalcFallDamage_t g_origCalc37998{ nullptr };

		// Fall speed (game units/s, downward positive) over the last few in-air steps. Havok clips the
		// velocity against the floor on the step it lands, so the landing step itself reads ~0; the peak
		// of the last three steps is the speed the player hit the ground with (Source: m_flFallVelocity).
		std::array<float, 3>          g_fallSpeed{};
		std::size_t                   g_fallIndex{ 0 };
		std::atomic<bool>             g_airborne{ false };
		Clock::time_point             g_lastAir{};

		bool PlayerOwnsFallDamage(RE::Actor* a_actor)
		{
			return Settings::GetMovement().sourceFallDamage && a_actor && a_actor == RE::PlayerCharacter::GetSingleton();
		}

		// Skyrim's height-based formula stays for everyone but the player (one owner per actor).
		float Calc37336(RE::Actor* a_actor, float a_height, float a_mult)
		{
			return PlayerOwnsFallDamage(a_actor) ? 0.0f : g_origCalc37336(a_actor, a_height, a_mult);
		}

		float Calc37998(RE::Actor* a_actor, float a_height, float a_mult)
		{
			return PlayerOwnsFallDamage(a_actor) ? 0.0f : g_origCalc37998(a_actor, a_height, a_mult);
		}

		void ResetFall()
		{
			g_fallSpeed.fill(0.0f);
			g_fallIndex = 0;
			g_airborne = false;
		}

		void Land(RE::bhkCharacterController* a_c, float a_impact)
		{
			const auto& s = Settings::GetMovement();
			// The gravity the player actually falls with (one owner: PlayerGravity). 0.1.2 used world gravity
			// (687) while vanilla falls at 927, which put the safe speed too low (356-unit drops hurt).
			const float g = PlayerGravity(a_c, true);
			if (!(g > 1.0f)) {
				return;
			}
			// Source's thresholds are drop heights (20 ft safe, 60 ft fatal); turned into speeds with the
			// game's own gravity, so "a drop of N units" means the same thing as it does in Source.
			const float vSafe = std::sqrt(2.0f * g * s.fallSafeHeight);
			const float vFatal = std::sqrt(2.0f * g * s.fallFatalHeight);
			if (a_impact < 0.5f * vSafe) {
				return;  // ordinary steps and short hops: nothing to log
			}
			if (a_impact <= vSafe || vFatal <= vSafe) {
				SKSE::log::info("land: impact {:.0f} u/s, safe up to {:.0f} (fatal {:.0f}) -> no damage", a_impact, vSafe, vFatal);
				return;
			}

			if (Magic::FeatherFall()) {
				SKSE::log::info("land: impact {:.0f} u/s -> no damage (Feather Fall)", a_impact);
				return;
			}
			float damage = (a_impact - vSafe) * s.fallFatalDamage / (vFatal - vSafe);
			SKSE::log::info("land: impact {:.0f} u/s, safe up to {:.0f}, fatal {:.0f} -> {:.1f} damage (before perks)", a_impact, vSafe,
				vFatal, damage);

			// Apply on the main thread, the way the game's landing handler (37998) does: perks, then DoDamage.
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([damage]() mutable {
					auto* player = RE::PlayerCharacter::GetSingleton();
					if (!player || player->IsDead()) {
						return;
					}
					RE::BGSEntryPoint::HandleEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kModFallingDamage, player, &damage);
					if (damage > 0.0f) {
						player->DoDamage(damage, nullptr, true);
					}
				});
			}
		}

		bool Hook(std::uintptr_t a_site, CalcFallDamage_t a_hook, CalcFallDamage_t& a_orig, const char* a_name)
		{
			// Guard: only patch a CALL rel32 that really targets the fall-damage formula.
			const REL::Relocation<std::uintptr_t> calc{ REL::ID(38273) };
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(a_site);
			const auto  target = a_site + 5 + *reinterpret_cast<const std::int32_t*>(a_site + 1);
			if (bytes[0] != 0xE8 || target != calc.address()) {
				SKSE::log::info("fall damage: call site {} is not the expected call - left alone (player keeps vanilla there)", a_name);
				return false;
			}
			a_orig = reinterpret_cast<CalcFallDamage_t>(SKSE::GetTrampoline().write_call<5>(a_site, a_hook));
			return true;
		}
	}

	float GravityUnits(RE::bhkCharacterController* a_c)
	{
		static REL::Relocation<const RE::hkVector4* (*)(RE::bhkWorld*)> worldGravity{ REL::ID(77838) };
		auto* world = a_c ? a_c->GetHavokWorld() : nullptr;
		if (!world) {
			return 0.0f;
		}
		const auto* g = worldGravity(world);
		if (!g) {
			return 0.0f;
		}
		const auto& q = g->quad.m128_f32;
		return std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) * std::abs(a_c->gravity) * kHavokToGame;
	}

	float PlayerGravity(RE::bhkCharacterController* a_c, bool a_falling)
	{
		const auto& s = Settings::GetMovement();
		if (s.sourceGravity) {
			return s.gravity;
		}
		static REL::Relocation<float*> fallingMult{ REL::ID(389444) };  // fInAirFallingCharGravityMult:Havok
		return GravityUnits(a_c) * (a_falling ? (std::max)(*fallingMult.get(), 0.0f) : 1.0f);
	}

	void NoteInAir(RE::bhkCharacterController* a_c)
	{
		if (IsNoclipOn()) {
			ResetFall();
			return;
		}
		RE::hkVector4 v;
		a_c->GetLinearVelocityImpl(v);
		g_fallSpeed[g_fallIndex++ % g_fallSpeed.size()] = (std::max)(0.0f, -v.quad.m128_f32[2] * kHavokToGame);
		g_lastAir = Clock::now();
		g_airborne = true;
	}

	void NoteOnGround(RE::bhkCharacterController* a_c)
	{
		if (!g_airborne.exchange(false)) {
			return;
		}
		// Only a landing straight out of the air counts; a stale fall (e.g. fell into water, swam out)
		// is older than this and is dropped.
		const bool fresh = Clock::now() - g_lastAir < std::chrono::milliseconds(250);
		const float impact = *std::max_element(g_fallSpeed.begin(), g_fallSpeed.end());
		ResetFall();
		if (fresh && !IsNoclipOn() && Settings::GetMovement().sourceFallDamage) {
			Land(a_c, impact);
		}
	}

	void Install()
	{
		if (!Settings::GetMovement().sourceFallDamage) {
			SKSE::log::info("fall damage: Source fall damage off in ini (vanilla for the player)");
			return;
		}
		const REL::Relocation<std::uintptr_t> site37336{ REL::ID(37336), 0x35 };
		const REL::Relocation<std::uintptr_t> site37998{ REL::ID(37998), 0xAB };
		const bool a = Hook(site37336.address(), Calc37336, g_origCalc37336, "37336+0x35");
		const bool b = Hook(site37998.address(), Calc37998, g_origCalc37998, "37998+0xAB (landing)");
		const auto& s = Settings::GetMovement();
		SKSE::log::info("fall damage: player uses Source impact speed ({}/2 call sites patched): safe drop {:.0f} u, fatal drop {:.0f} u = {:.0f} damage",
			(a ? 1 : 0) + (b ? 1 : 0), s.fallSafeHeight, s.fallFatalHeight, s.fallFatalDamage);
	}
}
