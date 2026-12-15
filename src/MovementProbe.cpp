#include "MovementProbe.h"

#include "Moves.h"

#include "CrouchCam.h"
#include "Hull.h"

#include "FallDamage.h"
#include "Settings.h"
#include "SlideFix.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <thread>
#include <vector>

// Probe + stage 1 slope fix. The ONLY value written to the game is the player's
// hkpCharacterProxy::maxSlopeCosine (from [Movement] fMaxSlopeDeg; 90 = vanilla).
// Findings it is meant to confirm (from the 1.7.104 decompile):
//   - hkpCharacterProxy::maxSlopeCosine ~ 0 (Skyrim passes maxSlope = pi/2)
//   - controller hull = 18 points: ring + cap at the top, ring + single tip at the bottom (cone)

namespace Ashan
{
	bool IsNoclipOn()
	{
		static REL::Relocation<std::uint8_t*> tcl{ REL::ID(400334) };
		return *tcl.get() != 0;
	}
}

namespace Ashan::MovementProbe
{
	namespace
	{
		// hkpConvexVerticesShape::getOriginalVertices (SE 64067 / AE 65093), same entry DCA uses.
		using GetOriginalVertices_t = void (*)(const RE::hkpConvexVerticesShape*, RE::hkArray<RE::hkVector4>&);

		constexpr float kHavokToGame = 69.99124f;  // 1 / 0.0142875

		std::atomic<bool>             g_started{ false };
		RE::bhkCharacterController*   g_lastController{ nullptr };
		float                         g_lastSlopeCos{ 2.0f };
		std::string                   g_lastLine;
		std::uint32_t                 g_samplesSinceLog{ 0 };
		std::uint64_t                 g_sampleIndex{ 0 };
		bool                          g_waitingLogged{ false };
		RE::TESObjectCELL*            g_lastCell{ nullptr };

		float X(const RE::hkVector4& v) { return v.quad.m128_f32[0]; }
		float Y(const RE::hkVector4& v) { return v.quad.m128_f32[1]; }
		float Z(const RE::hkVector4& v) { return v.quad.m128_f32[2]; }

		float AngleFromCos(float c)
		{
			c = std::clamp(c, -1.0f, 1.0f);
			return std::acos(c) * 180.0f / std::numbers::pi_v<float>;
		}

		template <class T>
		std::uint32_t Raw32(const T& a_value)
		{
			static_assert(sizeof(T) >= sizeof(std::uint32_t));
			return *reinterpret_cast<const std::uint32_t*>(&a_value);
		}

		const char* StateName(std::uint32_t a_state)
		{
			switch (a_state) {
			case 0:
				return "OnGround";
			case 1:
				return "Jumping";
			case 2:
				return "InAir";
			case 3:
				return "Climbing";
			case 4:
				return "Flying";
			case 5:
				return "Swimming";
			default:
				return "Other";
			}
		}

		const char* SupportName(std::uint32_t a_state)
		{
			switch (a_state) {
			case 0:
				return "Unsupported";
			case 1:
				return "Sliding";
			case 2:
				return "Supported";
			default:
				return "?";
			}
		}

		// TCL flips one byte (address library 400334, found in the ToggleCollision console command):
		// non-zero = collision off. Samples taken in noclip are tagged so they can't pass for real movement.

		void Console(const std::string& a_text)
		{
			if (auto* console = RE::ConsoleLog::GetSingleton()) {
				console->Print("%s", a_text.c_str());
			}
		}

		RE::hkpCharacterProxy* GetProxy(RE::bhkCharacterController* a_controller)
		{
			auto* proxyController = skyrim_cast<RE::bhkCharProxyController*>(a_controller);
			if (!proxyController) {
				return nullptr;
			}
			return static_cast<RE::hkpCharacterProxy*>(proxyController->proxy.referencedObject.get());
		}

		void DumpHull(RE::PlayerCharacter* a_player, RE::hkpCharacterProxy* a_proxy)
		{
			if (!a_proxy->shapePhantom) {
				SKSE::log::info("hull: proxy has no shape phantom");
				return;
			}

			const RE::hkpShape* shape = a_proxy->shapePhantom->collidable.shape;
			auto*               list = skyrim_cast<RE::hkpListShape*>(const_cast<RE::hkpShape*>(shape));
			if (list) {
				SKSE::log::info("hull: list shape with {} children", list->childInfo.size());
				// Crouch-hull groundwork (0.1.11): what is every piece of the player's collision?
				for (std::uint32_t i = 0; i < list->childInfo.size(); ++i) {
					const RE::hkpShape* child = list->childInfo[i].shape;
					if (!child) {
						SKSE::log::info("hull: child {} = none", i);
						continue;
					}
					const char* type = typeid(*child).name();
					if (auto* cvs = skyrim_cast<RE::hkpConvexVerticesShape*>(const_cast<RE::hkpShape*>(child))) {
						const auto& c = cvs->aabbCenter.quad.m128_f32;
						const auto& h = cvs->aabbHalfExtents.quad.m128_f32;
						SKSE::log::info("hull: child {} = {} : {} vertices, {} planes, z {:.1f}..{:.1f}, half-width {:.1f} (game units)", i, type,
							cvs->numVertices, cvs->planeEquations.size(), (c[2] - h[2]) * kHavokToGame, (c[2] + h[2]) * kHavokToGame,
							h[0] * kHavokToGame);
					} else if (auto* cap = skyrim_cast<RE::hkpCapsuleShape*>(const_cast<RE::hkpShape*>(child))) {
						SKSE::log::info("hull: child {} = {} : z {:.1f}..{:.1f}, radius {:.1f} (game units)", i, type,
							cap->vertexA.quad.m128_f32[2] * kHavokToGame, cap->vertexB.quad.m128_f32[2] * kHavokToGame, cap->radius * kHavokToGame);
					} else {
						SKSE::log::info("hull: child {} = {}", i, type);
					}
				}
				shape = list->childInfo.size() > 0 ? list->childInfo[0].shape : nullptr;
			}

			auto* convex = skyrim_cast<RE::hkpConvexVerticesShape*>(const_cast<RE::hkpShape*>(shape));
			if (!convex) {
				SKSE::log::info("hull: first shape is not a convex vertices shape");
				return;
			}

			auto* cell = a_player->GetParentCell();
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world) {
				SKSE::log::info("hull: no havok world yet");
				return;
			}

			static REL::Relocation<GetOriginalVertices_t> getOriginalVertices{ RELOCATION_ID(64067, 65093) };

			std::vector<RE::hkVector4> verts;
			{
				RE::BSReadLockGuard lock(world->worldLock);
				// Small one-off Havok allocation per controller; the probe runs once per controller.
				RE::hkArray<RE::hkVector4> raw{};
				getOriginalVertices(convex, raw);
				for (std::int32_t i = 0; i < raw.size(); ++i) {
					verts.push_back(raw[i]);
				}
			}

			if (verts.empty()) {
				SKSE::log::info("hull: no vertices");
				return;
			}

			// Centre in X/Y so ring radii are measured from the hull's axis.
			float cx = 0.0f, cy = 0.0f;
			for (auto& v : verts) {
				cx += X(v);
				cy += Y(v);
			}
			cx /= verts.size();
			cy /= verts.size();

			float minZ = Z(verts[0]), maxZ = Z(verts[0]), maxR = 0.0f;
			SKSE::log::info("hull: {} vertices (havok units -> game units, r = distance from axis)", verts.size());
			for (std::size_t i = 0; i < verts.size(); ++i) {
				const auto& v = verts[i];
				const float r = std::hypot(X(v) - cx, Y(v) - cy);
				minZ = (std::min)(minZ, Z(v));
				maxZ = (std::max)(maxZ, Z(v));
				maxR = (std::max)(maxR, r);
				SKSE::log::info("  v{:02}  ({:+.4f}, {:+.4f}, {:+.4f})  game ({:+7.2f}, {:+7.2f}, {:+7.2f})  r {:6.2f}",
					i, X(v), Y(v), Z(v), X(v) * kHavokToGame, Y(v) * kHavokToGame, Z(v) * kHavokToGame, r * kHavokToGame);
			}

			// Bottom: lowest point vs the lowest "wide" ring (points at least half the max radius out).
			float bottomRingZ = maxZ, topRingZ = minZ, bottomTipR = maxR, topCapR = maxR;
			for (auto& v : verts) {
				const float r = std::hypot(X(v) - cx, Y(v) - cy);
				if (r >= 0.5f * maxR) {
					bottomRingZ = (std::min)(bottomRingZ, Z(v));
					topRingZ = (std::max)(topRingZ, Z(v));
				}
				if (Z(v) == minZ) {
					bottomTipR = (std::min)(bottomTipR, r);
				}
				if (Z(v) == maxZ) {
					topCapR = (std::min)(topCapR, r);
				}
			}

			const float coneH = (bottomRingZ - minZ) * kHavokToGame;
			const float capH = (maxZ - topRingZ) * kHavokToGame;
			const float ringR = maxR * kHavokToGame;
			const float wallDeg = std::atan2(coneH, ringR) * 180.0f / std::numbers::pi_v<float>;

			SKSE::log::info("hull: total height {:.1f}, ring radius {:.1f} (game units)", (maxZ - minZ) * kHavokToGame, ringR);
			SKSE::log::info("hull: bottom tip r {:.2f}, sits {:.1f} below the bottom ring -> cone wall {:.1f} deg from horizontal",
				bottomTipR * kHavokToGame, coneH, wallDeg);
			SKSE::log::info("hull: top cap r {:.2f}, sits {:.1f} above the top ring", topCapR * kHavokToGame, capH);

			Console(std::format("AshanCore probe: hull {} pts, radius {:.1f}, bottom cone {:.1f} tall ({:.0f} deg walls)",
				verts.size(), ringR, coneH, wallDeg));
		}

		void DumpController(RE::PlayerCharacter* a_player, RE::bhkCharacterController* a_controller)
		{
			SKSE::log::info("=== player controller {:p} ===", static_cast<void*>(a_controller));
			SKSE::log::info("controller: radius {:.4f} height {:.4f} scale {:.3f} actorHeight {:.3f} center {:.4f}",
				a_controller->radius, a_controller->height, a_controller->scale, a_controller->actorHeight, a_controller->center);
			SKSE::log::info("controller: zNormal {:.4f} ({:.1f} deg)  gravity {:.3f}  jumpHeight {:.3f}  flags 0x{:08X}",
				a_controller->zNormal, AngleFromCos(a_controller->zNormal), a_controller->gravity, a_controller->jumpHeight,
				Raw32(a_controller->flags));
			// Research pass 4: the ctor (78257) copies the step height from the construction info (+0x50, the
			// same number that sizes the bottom cone) to +0x30C, and step reach = height x cos47/sin47 to +0x310.
			SKSE::log::info("step: height {:.1f} u (step test passes below ~1/3 of it without the extra check), reach {:.1f} u",
				a_controller->unk30C * kHavokToGame, a_controller->unk310 * kHavokToGame);
			SKSE::log::info("gravity: world {:.0f} u/s^2 (controller scale {:.3f}); player moves under {:.0f} rising, {:.0f} falling",
				FallDamage::GravityUnits(a_controller), a_controller->gravity, FallDamage::PlayerGravity(a_controller, false),
				FallDamage::PlayerGravity(a_controller, true));

			auto* proxy = GetProxy(a_controller);
			if (!proxy) {
				SKSE::log::info("controller is not a proxy controller (rigid-body controller?)");
				Console("AshanCore probe: player uses a non-proxy controller, see log");
				return;
			}

			g_lastSlopeCos = proxy->maxSlopeCosine;
			SKSE::log::info("proxy: maxSlopeCosine {:.6f} -> walkable up to {:.2f} deg", proxy->maxSlopeCosine, AngleFromCos(proxy->maxSlopeCosine));
			SKSE::log::info("proxy: dynFriction {:.3f} staticFriction {:.3f} extraUp/Down {:.3f}/{:.3f} keepDistance {:.4f} keepContactTol {:.4f}",
				proxy->dynamicFriction, proxy->staticFriction, proxy->extraUpStaticFriction, proxy->extraDownStaticFriction,
				proxy->keepDistance, proxy->keepContactTolerance);
			SKSE::log::info("proxy: contactAngleSens {:.2f} userPlanes {} maxSpeedForSolver {:.2f} strength {:.3g} mass {:.2f} penRecovery {:.2f} maxCastIter {} refreshManifold {}",
				proxy->contactAngleSensitivity, proxy->userPlanes, proxy->maxCharacterSpeedForSolver, proxy->characterStrength,
				proxy->characterMass, proxy->penetrationRecoverySpeed, proxy->maxCastIterations, proxy->refreshManifoldInCheckSupport);

			Console(std::format("AshanCore probe: walkable slope limit {:.1f} deg (cos {:.4f})",
				AngleFromCos(proxy->maxSlopeCosine), proxy->maxSlopeCosine));

			DumpHull(a_player, proxy);
		}

		// Invariant: the player's proxy slope limit equals the setting. Checked every sample, so a controller
		// rebuilt by the game (load, cell change, race change) is corrected within half a second, and any
		// game-side reset shows in the log as a re-apply.
		void Sample()
		{
			++g_sampleIndex;

			// Every way the probe can be idle is logged once, so a log can never go silent without a reason.
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* controller = player ? player->GetCharController() : nullptr;
			if (!controller) {
				if (!g_waitingLogged) {
					SKSE::log::info("waiting for the player's character controller (main menu or loading)");
					g_waitingLogged = true;
				}
				g_lastController = nullptr;
				g_lastCell = nullptr;
				return;
			}
			g_waitingLogged = false;

			if (auto* cell = player->GetParentCell(); cell != g_lastCell) {
				g_lastCell = cell;
				const char* edid = cell ? cell->GetFormEditorID() : nullptr;
				SKSE::log::info("--- cell {:08X} {} ---", cell ? cell->GetFormID() : 0u, edid && *edid ? edid : "(no editor id)");
			}

			if (controller != g_lastController) {
				g_lastController = controller;
				g_lastLine.clear();
				DumpController(player, controller);
			}

			SlideFix::EnforceLimits(controller);

			const auto  pos = player->GetPosition();
			const auto  state = static_cast<std::uint32_t>(controller->context.currentState);
			const auto  support = Raw32(controller->surfaceInfo.supportedState);
			const float surfZ = Z(controller->surfaceInfo.surfaceNormal);
			const float suppZ = Z(controller->supportNorm);

			// Whole-unit position so standing still doesn't spam; heartbeat every ~10 s.
			RE::hkVector4 vel;
			controller->GetLinearVelocityImpl(vel);
			const float hSpeed = std::hypot(X(vel), Y(vel)) * kHavokToGame;
			// Crouch groundwork: first-person camera height above the feet, and whether the player is sneaking.
			std::string eye = "";
			if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot && cam->IsInFirstPerson()) {
				const auto* st = player->AsActorState();
				eye = std::format(" eye {:.0f}{}{}{}", cam->cameraRoot->world.translate.z - pos.z, st && st->IsSneaking() ? " SNEAK" : "",
					st && st->IsWeaponDrawn() ? " DRAWN" : "", Hull::IsCrouched() ? " HULL-CROUCH" : "");
				// Crouch camera (0.1.14): eye above = what the camera uses; anim = the animation's own eye; offset = how far
				// we lowered the 1st-person skeleton; root = skeleton root vs the feet (should read -offset).
				const float off = CrouchCam::GetOffset();
				if (off > 0.05f || Hull::IsCrouched()) {
					eye += std::format(" (anim {:.0f}, base {:.0f}, cam offset {:.1f}", CrouchCam::GetAnimEye(), CrouchCam::GetSneakEye(), off);
					if (auto* fp = player->GetInfoRuntimeData().firstPerson3D.get()) {
						eye += std::format(", 1P root {:+.1f}", fp->world.translate.z - pos.z);
					}
					eye += ")";
				}
			}
			auto line = std::format("pos ({:.0f},{:.0f},{:.0f}){} speed {:.0f} u/s state {} support {} surface {:.1f} deg (n.z {:.3f}) supportNorm {:.1f} deg flags 0x{:08X} contacts {}{} fallTime {:.2f}{}",
				pos.x, pos.y, pos.z, eye, hSpeed, StateName(state), SupportName(support), AngleFromCos(surfZ), surfZ, AngleFromCos(suppZ),
				Raw32(controller->flags), controller->supportCount, controller->unk31C ? " all-steep" : "", controller->fallTime, IsNoclipOn() ? " NOCLIP(tcl)" : "");
			if (const auto mv = Moves::Current(); mv != Moves::Owner::kNone) {
				line += std::format(" MOVE {}", Moves::Name(mv));
			}
			if (const float ex = CrouchCam::GetExtraOffset(); std::abs(ex) > 0.5f) {
				line += std::format(" view-fx {:.1f}", ex);
			}

			if (line != g_lastLine || ++g_samplesSinceLog >= 20) {
				SKSE::log::info("[{:>6}] {}", g_sampleIndex, line);
				g_lastLine = std::move(line);
				g_samplesSinceLog = 0;
			}
		}
	}

	void Start()
	{
		if (g_started.exchange(true)) {
			return;
		}

		SKSE::log::info("movement probe: sampling the player controller twice a second; slope limit {:.2f} deg", Settings::GetMovement().maxSlopeDeg);

		std::thread([] {
			for (;;) {
				std::this_thread::sleep_for(std::chrono::milliseconds(500));
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([] { Sample(); });
				}
			}
		}).detach();
	}
}
