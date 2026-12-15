#include "Hull.h"

#include "CrouchCam.h"
#include "Input.h"
#include "Moves.h"

#include "Settings.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <cstring>
#include <typeinfo>
#include <vector>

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
		void*                       g_crouchWrapper{ nullptr };
		RE::hkpConvexVerticesShape* g_crouchShape{ nullptr };

		// The hull builder (80115) returns Bethesda's wrapper (a bhk object holding the Havok shape at +0x10), not the
		// Havok shape itself - 0.1.11's test cast the wrapper and found nothing.
		RE::hkpConvexVerticesShape* Unwrap(void* a_obj)
		{
			if (!a_obj) {
				return nullptr;
			}
			const char* name = typeid(*static_cast<RE::NiRefObject*>(a_obj)).name();
			RE::hkpShape* shape = nullptr;
			if (std::strstr(name, "bhk")) {
				auto* ref = static_cast<RE::bhkRefObject*>(static_cast<RE::NiObject*>(static_cast<RE::NiRefObject*>(a_obj)));
				shape = static_cast<RE::hkpShape*>(ref->referencedObject.get());
			} else {
				shape = static_cast<RE::hkpShape*>(a_obj);
			}
			return shape ? skyrim_cast<RE::hkpConvexVerticesShape*>(shape) : nullptr;
		}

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
			auto*       a = Unwrap(a_standingShape);
			auto*       b = Unwrap(crouch);
			if (!a || !b) {
				SKSE::log::info("crouch hull: builder returned {} / {} - not convex-vertices hulls, crouch hull disabled",
					crouch ? typeid(*static_cast<RE::NiRefObject*>(a_standingShape)).name() : "?",
					crouch ? typeid(*static_cast<RE::NiRefObject*>(crouch)).name() : "nothing");
				return;
			}
			g_crouchWrapper = crouch;  // keeps the crouch hull alive (one reference, never added to the world)
			g_crouchShape = b;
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

	namespace
	{
		// ---- live crouch swap (0.1.12) ------------------------------------------------------------------------------
		struct Crouch
		{
			RE::hkpConvexVerticesShape*              live{ nullptr };  // the player's live hull (list child 0)
			RE::hkpCapsuleShape*                     cap{ nullptr };   // the player's capsule (list child 1)
			std::vector<RE::hkFourTransposedPoints> standVerts;
			std::vector<RE::hkVector4>               standPlanes;
			RE::hkVector4                            standHalf, standCenter, standCapA;
			bool                                     crouched{ false };
			bool                                     refused{ false };
		};
		Crouch            g_crouch;
		std::atomic<bool> g_isCrouched{ false };

		void FindLiveShapes(RE::bhkCharacterController* a_c, RE::hkpConvexVerticesShape*& a_hull, RE::hkpCapsuleShape*& a_cap)
		{
			a_hull = nullptr;
			a_cap = nullptr;
			auto* pc = skyrim_cast<RE::bhkCharProxyController*>(a_c);
			auto* proxy = pc ? static_cast<RE::hkpCharacterProxy*>(pc->proxy.referencedObject.get()) : nullptr;
			if (!proxy || !proxy->shapePhantom) {
				return;
			}
			const RE::hkpShape* shape = proxy->shapePhantom->collidable.shape;
			auto*               list = skyrim_cast<RE::hkpListShape*>(const_cast<RE::hkpShape*>(shape));
			if (!list) {
				a_hull = skyrim_cast<RE::hkpConvexVerticesShape*>(const_cast<RE::hkpShape*>(shape));
				return;
			}
			for (std::uint32_t i = 0; i < list->childInfo.size(); ++i) {
				auto* child = const_cast<RE::hkpShape*>(list->childInfo[i].shape);
				if (!child) {
					continue;
				}
				if (!a_hull) {
					if (auto* h = skyrim_cast<RE::hkpConvexVerticesShape*>(child)) {
						a_hull = h;
						continue;
					}
				}
				if (!a_cap) {
					a_cap = skyrim_cast<RE::hkpCapsuleShape*>(child);
				}
			}
		}

		// Copy one hull's geometry into another of the same size, in place (vertex blocks, face planes, bounds).
		void CopyGeometry(RE::hkpConvexVerticesShape* a_dst, const RE::hkFourTransposedPoints* a_verts, const RE::hkVector4* a_planes,
			const RE::hkVector4& a_half, const RE::hkVector4& a_center)
		{
			std::memcpy(a_dst->rotatedVertices.data(), a_verts, sizeof(RE::hkFourTransposedPoints) * a_dst->rotatedVertices.size());
			std::memcpy(a_dst->planeEquations.data(), a_planes, sizeof(RE::hkVector4) * a_dst->planeEquations.size());
			a_dst->aabbHalfExtents = a_half;
			a_dst->aabbCenter = a_center;
		}

		// Source CanUnduck: room to stand? Rays straight up from just under the crouched top to the standing top
		// (+ Havok's keep distance), at the centre and 8 points around the hull rim, with the player's own filter.
		bool HasHeadroom(RE::bhkCharacterController* a_c)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* world = a_c->GetHavokWorld();
			if (!player || !world) {
				return true;
			}
			RE::CFilter filter;
			a_c->GetCollisionFilterInfo(filter);
			const auto      feet = player->GetPosition();
			const float     r = a_c->radius > 0.0f ? a_c->radius * kHavokToGame : 18.0f;
			const float     from = Settings::GetMovement().crouchHeight - 4.0f;
			const float     to = 128.0f + 4.0f;
			constexpr float k = 1.0f / kHavokToGame;
			for (int i = 0; i <= 8; ++i) {
				float ox = 0.0f, oy = 0.0f;
				if (i > 0) {
					const float ang = (i - 1) * (std::numbers::pi_v<float> / 4.0f);
					ox = r * std::cos(ang);
					oy = r * std::sin(ang);
				}
				RE::bhkPickData pick{};
				pick.rayInput.from = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z + from) * k, 0.0f);
				pick.rayInput.to = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z + to) * k, 0.0f);
				pick.rayInput.filterInfo = filter;
				world->PickObject(pick);
				if (!pick.pickFailed && pick.rayOutput.HasHit()) {
					return false;
				}
			}
			return true;
		}

		bool GoCrouched([[maybe_unused]] RE::bhkCharacterController* a_c)
		{
			auto& cr = g_crouch;
			auto* b = g_crouchShape;
			if (!b || !cr.live) {
				return false;
			}
			const bool sameSize = cr.live->rotatedVertices.size() == b->rotatedVertices.size() &&
			                      cr.live->planeEquations.size() == b->planeEquations.size() && cr.live->numVertices == b->numVertices;
			if (!sameSize || cr.live->connectivity || b->connectivity) {
				if (!cr.refused) {
					cr.refused = true;
					SKSE::log::info("crouch hull: refused - standing {} verts / {} planes / conn {}, crouch {} / {} / {} (needs equal sizes, no connectivity)",
						cr.live->numVertices, cr.live->planeEquations.size(), static_cast<const void*>(cr.live->connectivity), b->numVertices,
						b->planeEquations.size(), static_cast<const void*>(b->connectivity));
				}
				return false;
			}
			// Keep the standing geometry (taken from the live hull itself, so it is exactly what was there).
			cr.standVerts.assign(cr.live->rotatedVertices.data(), cr.live->rotatedVertices.data() + cr.live->rotatedVertices.size());
			cr.standPlanes.assign(cr.live->planeEquations.data(), cr.live->planeEquations.data() + cr.live->planeEquations.size());
			cr.standHalf = cr.live->aabbHalfExtents;
			cr.standCenter = cr.live->aabbCenter;
			CopyGeometry(cr.live, b->rotatedVertices.data(), b->planeEquations.data(), b->aabbHalfExtents, b->aabbCenter);
			if (cr.cap) {
				cr.standCapA = cr.cap->vertexA;
				// Capsule top sphere centre = crouched top - capsule radius, never below its bottom sphere centre.
				const float topZ = (b->aabbCenter.quad.m128_f32[2] + b->aabbHalfExtents.quad.m128_f32[2]);
				auto&       az = cr.cap->vertexA.quad.m128_f32[2];
				az = (std::max)(topZ - cr.cap->radius, cr.cap->vertexB.quad.m128_f32[2]);
			}
			cr.crouched = true;
			g_isCrouched = true;
			SKSE::log::info("crouch hull: ON ({:.0f} u tall)", (b->aabbHalfExtents.quad.m128_f32[2] * 2.0f) * kHavokToGame);
			return true;
		}

		void GoStanding()
		{
			auto& cr = g_crouch;
			if (!cr.crouched || !cr.live) {
				return;
			}
			if (cr.standVerts.size() == static_cast<std::size_t>(cr.live->rotatedVertices.size()) &&
				cr.standPlanes.size() == static_cast<std::size_t>(cr.live->planeEquations.size())) {
				CopyGeometry(cr.live, cr.standVerts.data(), cr.standPlanes.data(), cr.standHalf, cr.standCenter);
			}
			if (cr.cap) {
				cr.cap->vertexA = cr.standCapA;
			}
			cr.crouched = false;
			g_isCrouched = false;
			SKSE::log::info("crouch hull: OFF (standing)");
		}
	}

	namespace
	{
		// Move the controller (and so the player) straight up/down by a_dz game units, no sweep (the space is known free).
		void ShiftFeet(RE::bhkCharacterController* a_c, float a_dz)
		{
			RE::hkVector4 pos;
			a_c->GetPositionImpl(pos, false);
			pos.quad.m128_f32[2] += a_dz / kHavokToGame;
			a_c->SetPositionImpl(pos, false, true);
		}

		// Room for the feet to come down a_dz: rays down from the feet at the centre and 8 rim points.
		bool RoomBelow(RE::bhkCharacterController* a_c, float a_dz)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* world = a_c->GetHavokWorld();
			if (!player || !world) {
				return false;
			}
			RE::CFilter filter;
			a_c->GetCollisionFilterInfo(filter);
			const auto      feet = player->GetPosition();
			const float     r = a_c->radius > 0.0f ? a_c->radius * kHavokToGame : 18.0f;
			constexpr float k = 1.0f / kHavokToGame;
			for (int i = 0; i <= 8; ++i) {
				float ox = 0.0f, oy = 0.0f;
				if (i > 0) {
					const float ang = (i - 1) * (std::numbers::pi_v<float> / 4.0f);
					ox = r * std::cos(ang);
					oy = r * std::sin(ang);
				}
				RE::bhkPickData pick{};
				pick.rayInput.from = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z + 2.0f) * k, 0.0f);
				pick.rayInput.to = RE::hkVector4((feet.x + ox) * k, (feet.y + oy) * k, (feet.z - a_dz - 6.0f) * k, 0.0f);
				pick.rayInput.filterInfo = filter;
				world->PickObject(pick);
				if (pick.pickFailed || pick.rayOutput.HasHit()) {
					return false;
				}
			}
			return true;
		}
	}

	void UpdateCrouch(RE::bhkCharacterController* a_c)
	{
		const auto& s = Settings::GetMovement();
		auto*       player = RE::PlayerCharacter::GetSingleton();
		if (!s.crouchHull || !a_c || !player || player->GetCharController() != a_c) {
			return;
		}
		// A rebuilt controller (cell change, load) has fresh standing shapes: start over, standing.
		RE::hkpConvexVerticesShape* hull = nullptr;
		RE::hkpCapsuleShape*        cap = nullptr;
		FindLiveShapes(a_c, hull, cap);
		if (hull != g_crouch.live) {
			g_crouch = Crouch{};
			g_crouch.live = hull;
			g_crouch.cap = cap;
			g_isCrouched = false;
		}
		if (!g_crouch.live) {
			return;
		}
		const bool wantCrouch = Input::CrouchWanted() && !player->IsOnMount();
		// Duck-jump (0.2.0, Source FinishDuck / FinishUnDuck): in the air the HEAD stays put - crouching pulls the feet
		// up by the hull difference (the crouched hull then fills the upper part of the space the standing hull already
		// had, so it always fits), standing up lets the feet down again if there is room below.
		// Not on a ladder or rope: there crouch means "slide down", and the feet must not jump 64 u along the rope.
		const auto mv = Moves::Current();
		const bool inAir = a_c->context.currentState != RE::hkpCharacterStateType::kOnGround &&
		                   a_c->context.currentState != RE::hkpCharacterStateType::kSwimming && mv != Moves::Owner::kLadder &&
		                   mv != Moves::Owner::kRope;
		const float delta = 128.0f - s.crouchHeight;
		// Only a crouch that pulled the feet up lets them down again (a crouch begun on the ground or a rope never moved them).
		static bool s_shifted = false;
		if (!g_crouch.crouched) {
			s_shifted = false;
		}
		if (wantCrouch && !g_crouch.crouched) {
			if (GoCrouched(a_c) && inAir && s.duckJump) {
				ShiftFeet(a_c, delta);
				s_shifted = true;
				CrouchCam::SnapCrouched(true);
				SKSE::log::info("duck-jump: crouched in the air, feet pulled up {:.0f} u", delta);
			}
		} else if (!wantCrouch && g_crouch.crouched) {
			if (inAir && s.duckJump && s_shifted && RoomBelow(a_c, delta)) {
				ShiftFeet(a_c, -delta);
				s_shifted = false;
				GoStanding();
				CrouchCam::SnapCrouched(false);
				SKSE::log::info("duck-jump: stood up in the air, feet let down {:.0f} u", delta);
			} else if (HasHeadroom(a_c)) {
				GoStanding();
			} else {
				static auto s_last = std::chrono::steady_clock::time_point{};
				const auto  now = std::chrono::steady_clock::now();
				if (now - s_last > std::chrono::seconds(2)) {
					s_last = now;
					SKSE::log::info("crouch hull: no room to stand - staying crouched");
				}
			}
		}
	}

	bool IsCrouched() { return g_isCrouched.load(); }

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
