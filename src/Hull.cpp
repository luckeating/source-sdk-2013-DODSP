#include "Hull.h"

#include "Settings.h"

#include <cmath>

// Reverse-engineered from SkyrimSE 1.7.104 (MOVEMENT_FINDINGS.md, "Research pass 6").
//   ID 38281  actor -> controller construction info: cinfo+0x5C = (actor != player), then calls 78253 at +0x1EF.
//   ID 78253  shape setup (cinfo in rcx). cinfo+0xA2 set = default dims + ONE shared cached hull (id411557) for
//             every actor using it; clear = a hull of its own. Calls 78360 (two call sites, one per path).
//   ID 78360  builds the 18 points: [0] bottom tip (bottom.z - radius), [1..8] ring at tip + stepHeight + 0.1,
//             [9..16] top ring, [17] top tip; passes the hkArray<hkVector4> to 80115 at +0x30A.
//   ID 80115  points -> convex hull shape.

namespace Ashan::Hull
{
	namespace
	{
		struct hkArrayVec4
		{
			RE::hkVector4* data;
			std::int32_t   size;
			std::int32_t   capacityAndFlags;
		};

		using Setup_t = std::uintptr_t (*)(std::uintptr_t);
		using MakeHull_t = void* (*)(hkArrayVec4*);

		constexpr float kHavokToGame = 69.99124f;

		Setup_t    g_origSetup{ nullptr };
		MakeHull_t g_origMakeHull{ nullptr };

		// Set only while the game builds the PLAYER's own (unshared) hull on this thread.
		thread_local bool t_buildingPlayer = false;

		std::uintptr_t SetupHook(std::uintptr_t a_cinfo)
		{
			const bool isPlayer = *reinterpret_cast<const std::uint32_t*>(a_cinfo + 0x5C) == 0;
			const bool shared = *reinterpret_cast<const std::uint8_t*>(a_cinfo + 0xA2) != 0;
			if (isPlayer && shared) {
				// Invariant: never change a hull other actors share. Logged so a vanilla-shaped player is explained.
				SKSE::log::info("hull: the player uses the shared default hull this time - flat bottom NOT applied");
			}
			t_buildingPlayer = isPlayer && !shared;
			const auto result = g_origSetup(a_cinfo);
			t_buildingPlayer = false;
			return result;
		}

		// Crouch-hull groundwork (0.1.11, no swap yet): build a second hull from the same 18 points with the top
		// lowered to fCrouchHeight above the bottom tip, through the game's own hull builder, and report whether its
		// data could be copied into the standing hull in place (same vertex and plane counts = same array sizes).
		void* g_crouchShape{ nullptr };

		void TestCrouchHull(const RE::hkVector4* a_standingPts, void* a_standingShape)
		{
			const float tipZ = a_standingPts[0].quad.m128_f32[2];
			const float topRingZ = a_standingPts[9].quad.m128_f32[2];
			const float topTipZ = a_standingPts[17].quad.m128_f32[2];
			bool        layout = topTipZ > topRingZ;
			for (int i = 10; i <= 16 && layout; ++i) {
				layout = std::abs(a_standingPts[i].quad.m128_f32[2] - topRingZ) < 1e-4f;
			}
			if (!layout) {
				SKSE::log::info("crouch hull: top points not in the expected order - test skipped");
				return;
			}
			const float newTopTip = tipZ + Settings::GetMovement().crouchHeight / kHavokToGame;
			const float newTopRing = newTopTip - (topTipZ - topRingZ);
			alignas(16) RE::hkVector4 pts[18];
			for (int i = 0; i < 18; ++i) {
				pts[i] = a_standingPts[i];
			}
			for (int i = 9; i <= 16; ++i) {
				pts[i].quad.m128_f32[2] = newTopRing;
			}
			pts[17].quad.m128_f32[2] = newTopTip;
			hkArrayVec4 arr{ pts, 18, static_cast<std::int32_t>(18u | 0x80000000u) };  // DONT_DEALLOCATE: our buffer
			void*       crouch = g_origMakeHull(&arr);
			auto*       a = skyrim_cast<RE::hkpConvexVerticesShape*>(static_cast<RE::hkpShape*>(a_standingShape));
			auto*       b = crouch ? skyrim_cast<RE::hkpConvexVerticesShape*>(static_cast<RE::hkpShape*>(crouch)) : nullptr;
			if (!a || !b) {
				SKSE::log::info("crouch hull: builder did not return two convex-vertices hulls ({} / {}) - swap NOT possible", a != nullptr,
					b != nullptr);
				return;
			}
			g_crouchShape = crouch;  // kept for 0.1.12 (one reference, never added to the world)
			const bool same = a->numVertices == b->numVertices && a->planeEquations.size() == b->planeEquations.size() &&
			                  a->rotatedVertices.size() == b->rotatedVertices.size();
			SKSE::log::info(
				"crouch hull: test build {:.0f} u tall - standing {} verts / {} planes / {} vertex blocks, crouch {} / {} / {}, connectivity {} / {} -> in-place swap {}",
				(newTopTip - tipZ) * kHavokToGame, a->numVertices, a->planeEquations.size(), a->rotatedVertices.size(), b->numVertices,
				b->planeEquations.size(), b->rotatedVertices.size(), static_cast<const void*>(a->connectivity), static_cast<const void*>(b->connectivity),
				same ? "POSSIBLE (same array sizes)" : "NOT possible (sizes differ)");
		}

		void* MakeHullHook(hkArrayVec4* a_points)
		{
			const float cone = Settings::GetMovement().hullBottomCone;
			if (t_buildingPlayer && cone >= 0.0f && a_points && a_points->data && a_points->size == 18) {
				auto*       p = a_points->data;
				const float tipZ = p[0].quad.m128_f32[2];
				const float ringZ = p[1].quad.m128_f32[2];
				bool        layout = ringZ > tipZ;
				for (int i = 2; i <= 8 && layout; ++i) {
					layout = std::abs(p[i].quad.m128_f32[2] - ringZ) < 1e-4f;
				}
				if (!layout) {
					SKSE::log::info("hull: player hull points not in the expected order - left vanilla");
				} else {
					const float newRingZ = tipZ + cone / kHavokToGame;
					if (newRingZ < ringZ) {
						for (int i = 1; i <= 8; ++i) {
							p[i].quad.m128_f32[2] = newRingZ;
						}
						SKSE::log::info("hull: player bottom cone {:.1f} u -> {:.1f} u (flat bottom; step height unchanged)",
							(ringZ - tipZ) * kHavokToGame, cone);
					}
				}
			}
			void* shape = g_origMakeHull(a_points);
			if (t_buildingPlayer && shape && a_points && a_points->data && a_points->size == 18) {
				TestCrouchHull(a_points->data, shape);
			}
			return shape;
		}

		template <class F>
		bool PatchCall(std::uintptr_t a_site, std::uintptr_t a_expectedTarget, F a_hook, F& a_orig, const char* a_name)
		{
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(a_site);
			const auto  target = a_site + 5 + *reinterpret_cast<const std::int32_t*>(a_site + 1);
			if (bytes[0] != 0xE8 || target != a_expectedTarget) {
				SKSE::log::info("hull: call site {} is not the expected call - flat bottom disabled", a_name);
				return false;
			}
			a_orig = reinterpret_cast<F>(SKSE::GetTrampoline().write_call<5>(a_site, a_hook));
			return true;
		}
	}

	void Install()
	{
		const float cone = Settings::GetMovement().hullBottomCone;
		if (cone < 0.0f) {
			SKSE::log::info("hull: fHullBottomCone < 0 - vanilla hull");
			return;
		}
		const REL::Relocation<std::uintptr_t> setupSite{ REL::ID(38281), 0x1EF };
		const REL::Relocation<std::uintptr_t> setupFn{ REL::ID(78253) };
		const REL::Relocation<std::uintptr_t> hullSite{ REL::ID(78360), 0x30A };
		const REL::Relocation<std::uintptr_t> hullFn{ REL::ID(80115) };
		// Both or neither: the point edit is only safe with the player flag in place.
		const auto* b1 = reinterpret_cast<const std::uint8_t*>(setupSite.address());
		const auto* b2 = reinterpret_cast<const std::uint8_t*>(hullSite.address());
		const bool  ok1 = b1[0] == 0xE8 && setupSite.address() + 5 + *reinterpret_cast<const std::int32_t*>(setupSite.address() + 1) == setupFn.address();
		const bool  ok2 = b2[0] == 0xE8 && hullSite.address() + 5 + *reinterpret_cast<const std::int32_t*>(hullSite.address() + 1) == hullFn.address();
		if (!ok1 || !ok2) {
			SKSE::log::info("hull: call sites not as expected ({} / {}) - vanilla hull", ok1, ok2);
			return;
		}
		PatchCall<Setup_t>(setupSite.address(), setupFn.address(), SetupHook, g_origSetup, "38281+0x1EF");
		PatchCall<MakeHull_t>(hullSite.address(), hullFn.address(), MakeHullHook, g_origMakeHull, "78360+0x30A");
		SKSE::log::info("hull: player bottom cone will be {:.1f} u (vanilla = step height, 31 u); applies when the controller is built", cone);
	}
}
