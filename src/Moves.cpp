#include "Moves.h"

#include "FallDamage.h"
#include "Hull.h"
#include "Input.h"
#include "MoveMath.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <numbers>
#include <string>
#include <unordered_map>

namespace Ashan::Moves
{
	namespace
	{
		namespace MM = MoveMath;
		using Handler_t = void (*)(void*, RE::bhkCharacterController*);

		constexpr float         kH = 69.99124f;  // havok -> game units
		constexpr std::uint32_t kNoFriction = 1u << 3;
		constexpr std::uint32_t kSupport = 1u << 8;
		constexpr std::uint32_t kCanJump = 1u << 10;
		constexpr std::uint32_t kStateSwimming = 5;

		Handler_t         g_origSwim{ nullptr };
		std::atomic<int>  g_ownerPub{ 0 };
		Owner             g_owner{ Owner::kNone };
		std::int64_t      g_cooldownUntil{ 0 };  // I2: no move restarts until this time
		float (*g_paceFn)() = nullptr;

		std::uintptr_t Base(RE::bhkCharacterController* a_c) { return reinterpret_cast<std::uintptr_t>(a_c); }
		std::uint32_t& Flags(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x218); }
		std::uint32_t  CurrentState(RE::bhkCharacterController* a_c) { return *reinterpret_cast<std::uint32_t*>(Base(a_c) + 0x200); }

		float StepTime(RE::bhkCharacterController* a_c)
		{
			const float dt = a_c->stepInfo.deltaTime;
			return (dt > 0.0f && dt < 0.1f) ? dt : 1.0f / 60.0f;
		}
		float Radius(RE::bhkCharacterController* a_c) { return a_c->radius > 0.0f ? a_c->radius * kH : 18.0f; }
		float Pace() { return g_paceFn ? g_paceFn() : Settings::GetMovement().speedRun; }

		void SetOwner(Owner a_o, const char* a_why)
		{
			if (g_owner != a_o) {
				SKSE::log::info("move: {} -> {} ({})", Name(g_owner), Name(a_o), a_why);
			}
			g_owner = a_o;
			g_ownerPub = static_cast<int>(a_o);
		}

		MM::V3 Velocity(RE::bhkCharacterController* a_c)
		{
			RE::hkVector4 v;
			a_c->GetLinearVelocityImpl(v);
			const auto& q = v.quad.m128_f32;
			return { q[0] * kH, q[1] * kH, q[2] * kH };
		}
		void SetOut(RE::bhkCharacterController* a_c, const MM::V3& a_v)
		{
			auto& o = a_c->outVelocity.quad.m128_f32;
			o[0] = a_v.x / kH;
			o[1] = a_v.y / kH;
			o[2] = a_v.z / kH;
		}
		// While a move holds the player up, the game must not count it as a fall (fall animation, fall damage height).
		void NotFalling(RE::bhkCharacterController* a_c, float a_feetZ)
		{
			a_c->fallStartHeight = a_feetZ;
			a_c->fallTime = 0.0f;
		}

		struct Hit
		{
			bool                hit{ false };
			float               frac{ 1.0f };
			MM::V3              p{}, n{};
			RE::TESObjectREFR*  ref{ nullptr };
		};
		Hit Ray(RE::bhkCharacterController* a_c, const MM::V3& a_from, const MM::V3& a_to, bool a_wantRef)
		{
			Hit   h;
			auto* world = a_c->GetHavokWorld();
			if (!world) {
				return h;
			}
			RE::CFilter filter;
			a_c->GetCollisionFilterInfo(filter);
			constexpr float k = 1.0f / kH;
			RE::bhkPickData pick{};
			pick.rayInput.from = RE::hkVector4(a_from.x * k, a_from.y * k, a_from.z * k, 0.0f);
			pick.rayInput.to = RE::hkVector4(a_to.x * k, a_to.y * k, a_to.z * k, 0.0f);
			pick.rayInput.filterInfo = filter;
			world->PickObject(pick);
			if (pick.pickFailed || !pick.rayOutput.HasHit()) {
				return h;
			}
			h.hit = true;
			h.frac = pick.rayOutput.hitFraction;
			h.p = a_from + (a_to - a_from) * h.frac;
			const auto& n = pick.rayOutput.normal.quad.m128_f32;
			h.n = { n[0], n[1], n[2] };
			if (a_wantRef && pick.rayOutput.rootCollidable) {
				h.ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
			}
			return h;
		}

		MM::V3 Feet()
		{
			const auto p = RE::PlayerCharacter::GetSingleton()->GetPosition();
			return { p.x, p.y, p.z };
		}

		// ---- climbables -----------------------------------------------------------------------------------------------
		// One owner for "is this climbable": the base object's model path. "\climb\" (our folder, Might and Magic\Climb\)
		// or "ladder" anywhere = climbable; "rope" in a \climb\ model = rope, else ladder. Cached per base object.
		enum Kind
		{
			kNotClimbable = 0,
			kLadderKind = 1,
			kRopeKind = 2
		};
		std::unordered_map<RE::FormID, int> g_kindCache;

		int ClimbKind(RE::TESObjectREFR* a_ref)
		{
			auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			if (!base) {
				return kNotClimbable;
			}
			if (const auto it = g_kindCache.find(base->GetFormID()); it != g_kindCache.end()) {
				return it->second;
			}
			int         kind = kNotClimbable;
			std::string path;
			if (auto* model = skyrim_cast<RE::TESModel*>(base); model && model->GetModel()) {
				path = model->GetModel();
				for (auto& ch : path) {
					ch = ch == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
				}
				const bool climbFolder = path.find("\\climb\\") != std::string::npos;
				if (climbFolder && path.find("rope") != std::string::npos) {
					kind = kRopeKind;
				} else if (climbFolder || path.find("ladder") != std::string::npos) {
					kind = kLadderKind;
				}
			}
			g_kindCache[base->GetFormID()] = kind;
			if (kind != kNotClimbable) {
				SKSE::log::info("climb: base {:08X} '{}' is a {}", base->GetFormID(), path, kind == kRopeKind ? "rope" : "ladder");
			}
			return kind;
		}

		struct Climb
		{
			RE::FormID ref{ 0 };
			bool       rope{ false };
			float      nx{ 0 }, ny{ 0 };              // ladder: out of the ladder (toward the player)
			float      axisX{ 0 }, axisY{ 0 };        // rope axis
			float      bottom{ 0 }, top{ 0 };         // rope ends (world z)
			float      lastVz{ 0 };
			std::int64_t since{ 0 };
		};
		Climb g_climb;

		void ReleaseClimb(const char* a_why, int a_cooldownMs)
		{
			g_cooldownUntil = Input::NowMs() + a_cooldownMs;
			SetOwner(Owner::kNone, a_why);
		}

		// Ladder/rope candidates: rays from the body axis outward. a_dirs: horizontal unit directions.
		bool FindClimbable(RE::bhkCharacterController* a_c, const MM::V3& a_feet, const float (*a_dirs)[2], int a_nDirs, float a_len,
			const float* a_heights, int a_nHeights, Hit& a_out, int& a_kind)
		{
			for (int h = 0; h < a_nHeights; ++h) {
				for (int d = 0; d < a_nDirs; ++d) {
					const MM::V3 from{ a_feet.x, a_feet.y, a_feet.z + a_heights[h] };
					const MM::V3 to{ from.x + a_dirs[d][0] * a_len, from.y + a_dirs[d][1] * a_len, from.z };
					const Hit    hit = Ray(a_c, from, to, true);
					if (!hit.hit || hit.frac < 1e-4f) {
						continue;
					}
					const int kind = ClimbKind(hit.ref);
					if (kind != kNotClimbable) {
						a_out = hit;
						a_kind = kind;
						return true;
					}
				}
			}
			return false;
		}

		bool TryGrab(RE::bhkCharacterController* a_c, bool a_onGround, float a_fwd, float a_side)
		{
			const auto& s = Settings::GetMovement();
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const auto  feet = Feet();
			const float r = Radius(a_c);
			const float yaw = player->GetAngleZ();
			const float sn = std::sin(yaw), cs = std::cos(yaw);
			const float inLen = std::sqrt(a_fwd * a_fwd + a_side * a_side);
			Hit         hit;
			int         kind = kNotClimbable;
			if (inLen > 0.1f) {
				// Moving: look along the wish (Source: walking into a ladder).
				const float wx = (sn * a_fwd + cs * a_side) / inLen, wy = (cs * a_fwd - sn * a_side) / inLen;
				const float dirs[1][2] = { { wx, wy } };
				const float heights[4] = { 10.0f, 50.0f, 90.0f, 115.0f };  // 115: a rope hanging above head height
				if (FindClimbable(a_c, feet, dirs, 1, r + 12.0f, heights, 4, hit, kind) && kind == kLadderKind) {
					const float hl = std::sqrt(hit.n.x * hit.n.x + hit.n.y * hit.n.y);
					if (hl > 0.5f && (hit.n.x * wx + hit.n.y * wy) / hl > -0.4f) {
						kind = kNotClimbable;  // not walking INTO it
					}
				}
			}
			if (kind == kNotClimbable && !a_onGround) {
				// In the air: anything climbable touching the body (Source: the ladder volume grabs you as you pass).
				static const float dirs[8][2] = { { 1, 0 }, { 0.7071f, 0.7071f }, { 0, 1 }, { -0.7071f, 0.7071f }, { -1, 0 },
					{ -0.7071f, -0.7071f }, { 0, -1 }, { 0.7071f, -0.7071f } };
				// Reach r + 24: walking off a ladder's top, the flat bottom's rim keeps the player up until the centre is
				// ~33 u past the ladder's face (0.2.0 autopilot: r + 10 missed, the player fell past it).
				const float heights[4] = { -20.0f, 20.0f, 70.0f, 115.0f };
				FindClimbable(a_c, feet, dirs, 8, r + 24.0f, heights, 4, hit, kind);
			}
			if (kind == kNotClimbable || !hit.ref) {
				return false;
			}
			Climb c{};
			c.ref = hit.ref->GetFormID();
			c.rope = kind == kRopeKind;
			c.since = Input::NowMs();
			if (c.rope) {
				const auto pos = hit.ref->GetPosition();
				c.axisX = pos.x;
				c.axisY = pos.y;
				c.bottom = pos.z;
				float height = 424.0f;
				if (auto* bo = hit.ref->GetBaseObject()) {
					height = (std::max)(16.0f, static_cast<float>(bo->boundData.boundMax.z) * hit.ref->GetScale());
				}
				c.top = pos.z + height;
				if (feet.z > c.top - 60.0f || feet.z + 120.0f < c.bottom) {
					return false;  // above the rope's top or below its end
				}
			} else {
				float nx = hit.n.x, ny = hit.n.y;
				const float hl = std::sqrt(nx * nx + ny * ny);
				if (hl < 0.7f) {
					return false;  // a ladder's top or underside, not its face
				}
				nx /= hl;
				ny /= hl;
				if (nx * (feet.x - hit.p.x) + ny * (feet.y - hit.p.y) < 0.0f) {
					nx = -nx;
					ny = -ny;
				}
				c.nx = nx;
				c.ny = ny;
				c.bottom = hit.ref->GetPosition().z;  // the ladder's foot (for "on the floor at the bottom")
			}
			g_climb = c;
			SetOwner(c.rope ? Owner::kRope : Owner::kLadder, a_onGround ? "walked into it" : "touched it in the air");
			(void)s;
			return true;
		}

		// Touching = a ray toward the ladder hits it within reach; a_dist = how far its face is from the body axis.
		bool LadderStillTouching(RE::bhkCharacterController* a_c, const MM::V3& a_feet, float& a_dist)
		{
			const float len = Radius(a_c) + 30.0f;
			for (const float hgt : { 2.0f, 50.0f, 94.0f }) {  // 2: hold on until the feet are just below the top
				const MM::V3 from{ a_feet.x, a_feet.y, a_feet.z + hgt };
				const MM::V3 to{ from.x - g_climb.nx * len, from.y - g_climb.ny * len, from.z };
				const Hit    h = Ray(a_c, from, to, true);
				if (h.hit && h.ref && ClimbKind(h.ref) == kLadderKind) {
					a_dist = h.frac * len;
					return true;
				}
			}
			return false;
		}

		bool ClimbStep(RE::bhkCharacterController* a_c, bool a_onGround)
		{
			const auto& s = Settings::GetMovement();
			const bool  climbing = g_owner == Owner::kLadder || g_owner == Owner::kRope;
			if (!s.climb) {
				if (climbing) {
					ReleaseClimb("climbing off", 0);
				}
				return false;
			}
			if (g_owner != Owner::kNone && !climbing) {
				return false;  // I1: another move owns the player
			}
			float fwd = 0.0f, side = 0.0f;
			Input::Move(fwd, side);
			if (!climbing) {
				if (Input::NowMs() < g_cooldownUntil || !TryGrab(a_c, a_onGround, fwd, side)) {
					return false;
				}
			}
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const auto  feet = Feet();
			const float yaw = player->GetAngleZ();
			const float pitch = player->GetAngleX();
			const MM::V3 F = MM::Forward(yaw, pitch), R = MM::Right(yaw);
			const float  dt = StepTime(a_c);
			MM::V3       v{};

			if (!g_climb.rope) {
				float faceDist = 0.0f;
				if (!LadderStillTouching(a_c, feet, faceDist)) {
					if (g_climb.lastVz > 30.0f) {
						// Climbed past the top: carry on up and over onto the top (Source: the ladder ends, you walk off).
						v = { -g_climb.nx * 150.0f, -g_climb.ny * 150.0f, (std::max)(g_climb.lastVz, 180.0f) };
						SetOut(a_c, v);
						ReleaseClimb("ladder: over the top", 300);
						return true;
					}
					ReleaseClimb("ladder: let go", 250);
					return false;
				}
				if (Input::TakeJumpPress()) {
					// Source: Jump on a ladder pushes you straight off it, 270 HU/s along its normal.
					Input::ClearJumpTiming();
					v = { g_climb.nx * s.ladderJumpSpeed, g_climb.ny * s.ladderJumpSpeed, 0.0f };
					SetOut(a_c, v);
					ReleaseClimb("ladder: jumped off", 500);
					return true;
				}
				// "On the floor" (Source: step off by moving away) only at the ladder's foot, not standing on a tower top.
				const bool onFloor = a_onGround && feet.z < g_climb.bottom + 16.0f;
				v = MM::LadderVelocity(F, R, fwd, side, { g_climb.nx, g_climb.ny, 0.0f }, s.climbSpeed, onFloor);
				// Hold the body against the ladder (a grab from up to r + 24 away pulls in), unless stepping off it.
				const float want = Radius(a_c) + 4.0f;
				if (faceDist > want + 1.0f && !(onFloor && v.x * g_climb.nx + v.y * g_climb.ny > 0.0f)) {
					const float pull = (std::min)((faceDist - want) * 8.0f, 200.0f);
					v.x -= g_climb.nx * pull;
					v.y -= g_climb.ny * pull;
				}
			} else {
				const float dx = feet.x - g_climb.axisX, dy = feet.y - g_climb.axisY;
				const float dist = std::sqrt(dx * dx + dy * dy);
				const float r = Radius(a_c);
				if (dist > r + 40.0f || feet.z > g_climb.top || feet.z + 140.0f < g_climb.bottom) {
					ReleaseClimb("rope: let go", 300);
					return false;
				}
				if (Input::TakeJumpPress()) {
					Input::ClearJumpTiming();
					const float hl = std::sqrt(F.x * F.x + F.y * F.y);
					const float fx = hl > 1e-3f ? F.x / hl : 0.0f, fy = hl > 1e-3f ? F.y / hl : 0.0f;
					v = { fx * 300.0f, fy * 300.0f, 220.0f };
					SetOut(a_c, v);
					ReleaseClimb("rope: jumped off", 500);
					return true;
				}
				const bool slide = Input::CrouchWanted();
				if (a_onGround && (fwd < -0.1f || (slide && g_climb.lastVz < 0.0f))) {
					ReleaseClimb("rope: stepped off at the bottom", 700);
					return false;
				}
				v = MM::RopeVelocity(F, fwd, s.climbSpeed, slide);
				if (feet.z + 110.0f > g_climb.top && v.z > 0.0f) {
					v.z = 0.0f;  // hands at the top of the rope
				}
				// Hang at arm's length from the rope.
				const float want = r + 8.0f;
				if (dist > 1e-3f) {
					const float pull = (want - dist) * 8.0f;
					v.x += dx / dist * pull;
					v.y += dy / dist * pull;
				}
				if (a_onGround && v.z < 0.0f) {
					v.z = 0.0f;
				}
			}
			g_climb.lastVz = v.z;
			(void)dt;
			SetOut(a_c, v);
			NotFalling(a_c, feet.z);
			Flags(a_c) |= kNoFriction;
			Flags(a_c) &= ~kCanJump;  // the Jump key belongs to the ladder now (push off), not the game's jump
			return true;
		}

		// ---- mantle (Dark Messiah) ------------------------------------------------------------------------------------
		struct Mantle
		{
			float        topZ{ 0 }, dx{ 0 }, dy{ 0 }, startX{ 0 }, startY{ 0 }, need{ 0 };
			int          phase{ 0 };
			bool         crouch{ false };
			std::int64_t start{ 0 }, progressAt{ 0 };
			float        progress{ 0 };
		};
		Mantle g_mantle;
		bool   g_mantleRefused{ false };  // I2: a failed mantle isn't retried until the player lands

		void EndMantle(const char* a_why, bool a_failed)
		{
			Input::ForceCrouch(0, false);
			if (a_failed) {
				g_mantleRefused = true;
			}
			g_cooldownUntil = Input::NowMs() + 300;
			SetOwner(Owner::kNone, a_why);
		}

		bool TryMantle(RE::bhkCharacterController* a_c)
		{
			const auto& s = Settings::GetMovement();
			float       fwd = 0.0f, side = 0.0f;
			Input::Move(fwd, side);
			if (!s.mantle || g_mantleRefused || !Input::JumpHeld() || fwd < 0.3f || Input::NowMs() < g_cooldownUntil) {
				return false;
			}
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const auto  feet = Feet();
			const float r = Radius(a_c);
			const float yaw = player->GetAngleZ();
			const float dx = std::sin(yaw), dy = std::cos(yaw);
			// The ledge top: a ray down just past the face, from above the highest ledge we'd take.
			const float  ahead = r + 16.0f;
			const MM::V3 p{ feet.x + dx * ahead, feet.y + dy * ahead, 0.0f };
			const Hit    top = Ray(a_c, { p.x, p.y, feet.z + s.mantleMaxHeight + 8.0f }, { p.x, p.y, feet.z + s.mantleMinHeight - 2.0f }, false);
			if (!top.hit || top.frac < 1e-3f || top.n.z < a_c->zNormal) {
				return false;
			}
			const float h = top.p.z - feet.z;
			if (h < s.mantleMinHeight || h > s.mantleMaxHeight) {
				return false;
			}
			// A face in front (a ledge, not open ground or a walkable slope).
			const float  faceZ = feet.z + (std::clamp)(h - 6.0f, 4.0f, 120.0f);
			const float  faceLen = r + 24.0f;
			const Hit    face = Ray(a_c, { feet.x, feet.y, faceZ }, { feet.x + dx * faceLen, feet.y + dy * faceLen, faceZ }, false);
			if (!face.hit || std::abs(face.n.z) > 0.5f) {
				return false;
			}
			const float faceDist = face.frac * faceLen;
			const float need = faceDist + r + 12.0f;  // the centre ends this far along: the whole hull on the top
			// Room on top where we will stand: rays up at the destination centre and 4 points of the rim.
			const MM::V3 dest{ feet.x + dx * need, feet.y + dy * need, top.p.z };
			float        room = 1e9f;
			const float  ring[5][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
			for (const auto& o : ring) {
				const MM::V3 a{ dest.x + o[0] * r, dest.y + o[1] * r, top.p.z + 2.0f };
				const Hit    up = Ray(a_c, a, { a.x, a.y, a.z + 136.0f }, false);
				if (up.hit) {
					room = (std::min)(room, up.frac * 136.0f);
				}
			}
			const float crouchH = s.crouchHeight;
			if (room < crouchH + 4.0f) {
				g_mantleRefused = true;
				SKSE::log::info("mantle: refused - ledge {:.0f} u up, only {:.0f} u of room on top", h, room);
				return false;
			}
			const bool crouch = room < 132.0f;
			// The way up: from the top of the head to the height the hull needs above the ledge must be clear.
			const float headTop = feet.z + (Hull::IsCrouched() ? crouchH : 128.0f);
			const float needTop = top.p.z + (crouch ? crouchH : 128.0f) + 2.0f;
			if (needTop > headTop) {
				const Hit up = Ray(a_c, { feet.x, feet.y, headTop - 2.0f }, { feet.x, feet.y, needTop }, false);
				if (up.hit) {
					g_mantleRefused = true;
					SKSE::log::info("mantle: refused - no room to rise ({:.0f} u needed above the head)", needTop - headTop);
					return false;
				}
			}
			g_mantle = Mantle{};
			g_mantle.topZ = top.p.z;
			g_mantle.dx = dx;
			g_mantle.dy = dy;
			g_mantle.startX = feet.x;
			g_mantle.startY = feet.y;
			g_mantle.need = need;
			g_mantle.crouch = crouch;
			g_mantle.start = g_mantle.progressAt = Input::NowMs();
			g_mantle.progress = feet.z;
			if (crouch) {
				Input::ForceCrouch(0, true);
			}
			SetOwner(Owner::kMantle, crouch ? "ledge with a low roof: crouch mantle" : "ledge in reach");
			SKSE::log::info("mantle: ledge {:.0f} u above the feet, face {:.0f} u ahead, {:.0f} u of room on top{}", h, faceDist, room,
				crouch ? " (crouched)" : "");
			return true;
		}

		bool MantleStep(RE::bhkCharacterController* a_c, bool a_onGround)
		{
			const auto& s = Settings::GetMovement();
			if (g_owner != Owner::kMantle) {
				if (a_onGround) {
					g_mantleRefused = false;
					return false;
				}
				if (g_owner != Owner::kNone || !TryMantle(a_c)) {
					return false;
				}
			}
			const auto         feet = Feet();
			const std::int64_t now = Input::NowMs();
			if (now - g_mantle.start > 1500) {
				EndMantle("mantle: timed out", true);
				return false;
			}
			const float dt = StepTime(a_c);
			MM::V3      v{};
			if (g_mantle.phase == 0) {
				if (feet.z >= g_mantle.topZ + 2.0f) {
					g_mantle.phase = 1;
					g_mantle.progressAt = now;
					g_mantle.progress = 0.0f;
				} else {
					if (feet.z > g_mantle.progress + 1.0f) {
						g_mantle.progress = feet.z;
						g_mantle.progressAt = now;
					} else if (now - g_mantle.progressAt > 200) {
						EndMantle("mantle: blocked while rising", true);
						return false;
					}
					const float vz = (std::clamp)((g_mantle.topZ + 4.0f - feet.z) / dt, 60.0f, s.mantleRiseSpeed);
					v = { g_mantle.dx * 15.0f, g_mantle.dy * 15.0f, vz };  // lean on the face while rising
				}
			}
			if (g_mantle.phase == 1) {
				const float along = (feet.x - g_mantle.startX) * g_mantle.dx + (feet.y - g_mantle.startY) * g_mantle.dy;
				if (along >= g_mantle.need) {
					v = { g_mantle.dx * 100.0f, g_mantle.dy * 100.0f, 0.0f };
					SetOut(a_c, v);
					NotFalling(a_c, feet.z);
					EndMantle("mantle: up", false);
					return true;
				}
				if (along > g_mantle.progress + 1.0f) {
					g_mantle.progress = along;
					g_mantle.progressAt = now;
				} else if (now - g_mantle.progressAt > 250) {
					EndMantle("mantle: blocked on top", true);
					return false;
				}
				v = { g_mantle.dx * s.mantleForwardSpeed, g_mantle.dy * s.mantleForwardSpeed, a_onGround ? 0.0f : 30.0f };
			}
			SetOut(a_c, v);
			NotFalling(a_c, feet.z);
			Flags(a_c) |= kNoFriction;
			Flags(a_c) &= ~kCanJump;
			return true;
		}

		// ---- crouch slide ---------------------------------------------------------------------------------------------
		bool g_wasCrouched{ false };
		bool g_landing{ false };  // first on-ground step after the air

		bool CrouchSlideStep(RE::bhkCharacterController* a_c, const float* a_groundN)
		{
			const auto& s = Settings::GetMovement();
			const bool  crouched = Hull::IsCrouched();
			// Start on the crouch press, or on landing already crouched (0.2.1: a crouch pressed over a crest or in a
			// jump never slid - the 0.2.0 slide-lane test crouched in the air and landed walking).
			const bool  edge = crouched && (!g_wasCrouched || g_landing);
			g_wasCrouched = crouched;
			g_landing = false;
			if (g_owner != Owner::kNone && g_owner != Owner::kCrouchSlide) {
				return false;
			}
			const MM::V3 cur = Velocity(a_c);
			float        vx = cur.x, vy = cur.y;
			const float  hs = std::sqrt(vx * vx + vy * vy);
			if (g_owner != Owner::kCrouchSlide) {
				if (!s.crouchSlide || !edge || hs < s.crouchSlideEnter) {
					return false;
				}
				SetOwner(Owner::kCrouchSlide, "crouched at speed");
				SKSE::log::info("crouch slide: start at {:.0f} u/s", hs);
			}
			if (!crouched || hs < s.speedSneak) {
				SKSE::log::info("crouch slide: end at {:.0f} u/s ({})", hs, crouched ? "slowed to crouch pace" : "stood up");
				SetOwner(Owner::kNone, "slide over");
				return false;
			}
			const float  dt = StepTime(a_c);
			const MM::V3 n = a_groundN ? MM::V3{ a_groundN[0], a_groundN[1], a_groundN[2] } : MM::V3{ 0, 0, 1 };
			MM::CrouchSlide(vx, vy, n, FallDamage::PlayerGravity(a_c, false), s.crouchSlideFriction, dt);
			// Steering only (Source air-control sized): the slide can be bent, not pushed.
			float fwd = 0.0f, side = 0.0f;
			Input::Move(fwd, side);
			const float inLen = std::sqrt(fwd * fwd + side * side);
			if (inLen > 0.1f) {
				const float yaw = RE::PlayerCharacter::GetSingleton()->GetAngleZ();
				const float sn = std::sin(yaw), cs = std::cos(yaw);
				const float wx = (sn * fwd + cs * side) / inLen, wy = (cs * fwd - sn * side) / inLen;
				MM::AirAccelerate(vx, vy, wx, wy, Pace(), s.airWishCap, s.airAccel, dt);
			}
			MM::V3 v{ vx, vy, cur.z };
			if (n.z > 0.3f) {
				v.z = -(n.x * vx + n.y * vy) / n.z;
			}
			SetOut(a_c, v);
			Flags(a_c) |= kNoFriction;
			return true;
		}

		// ---- swimming (Source WaterMove) ------------------------------------------------------------------------------
		void SwimHook(void* a_state, RE::bhkCharacterController* a_c)
		{
			g_origSwim(a_state, a_c);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_c || !player || player->GetCharController() != a_c || player->IsOnMount() || !Settings::GetMovement().sourceSwim ||
				CurrentState(a_c) != kStateSwimming) {
				return;
			}
			if (g_owner == Owner::kMantle || g_owner == Owner::kCrouchSlide) {
				SetOwner(Owner::kNone, "in the water");
				Input::ForceCrouch(0, false);
			}
			// Ladders and ropes work in water too (the pool ladder): swim into one and it takes over.
			if (ClimbStep(a_c, false)) {
				return;
			}
			const float  dt = StepTime(a_c);
			const MM::V3 cur = Velocity(a_c);
			const float  origVz = a_c->outVelocity.quad.m128_f32[2] * kH;
			float        fwd = 0.0f, side = 0.0f;
			Input::Move(fwd, side);
			const float  yaw = player->GetAngleZ();
			const float  pitch = player->GetAngleX();
			const bool   jump = Input::JumpHeld();
			MM::V3       v = MM::WaterVelocity(cur, MM::Forward(yaw, pitch), MM::Right(yaw), fwd, side, jump, Pace(), 4.0f, 10.0f, dt);
			// At the surface Skyrim floats the player (and starts jumps out); Source's upward wish there would bob the
			// player out of the water and back. Near the top, never rise faster than Skyrim's own float.
			const auto  feet = Feet();
			float       water = a_c->waterHeight * kH;  // controller copy (havok units), used if the cell has none
			if (auto* cell = player->GetParentCell()) {
				float wh = 0.0f;
				if (cell->GetWaterHeight(player->GetPosition(), wh) && wh > -1e6f && wh < 1e6f) {
					water = wh;
				}
			}
			const float depth = water - feet.z;
			const bool  surface = depth < 100.0f;
			if (surface && v.z > origVz) {
				v.z = (std::max)(origVz, 0.0f) > 0.0f ? origVz : (std::min)(v.z, 0.0f);
			}
			SetOut(a_c, v);
			static std::int64_t s_last = 0;
			const auto          now = Input::NowMs();
			if (now - s_last > 1000) {
				s_last = now;
				SKSE::log::info("swim: depth {:.0f} u (feet below the surface), speed {:.0f} u/s, vz {:+.0f} (Skyrim's {:+.0f}){}", depth,
					std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), v.z, origVz, surface ? ", at the surface" : "");
			}
		}
	}

	bool OnGround(RE::bhkCharacterController* a_c, const float* a_groundN)
	{
		if (MantleStep(a_c, true)) {
			return true;
		}
		if (ClimbStep(a_c, true)) {
			return true;
		}
		return CrouchSlideStep(a_c, a_groundN);
	}

	bool InAir(RE::bhkCharacterController* a_c)
	{
		if (g_owner == Owner::kCrouchSlide) {
			SetOwner(Owner::kNone, "left the ground");
		}
		g_wasCrouched = Hull::IsCrouched();
		g_landing = true;
		if (ClimbStep(a_c, false)) {
			return true;
		}
		return MantleStep(a_c, false);
	}

	Owner Current() { return static_cast<Owner>(g_ownerPub.load()); }

	const char* Name(Owner a_o)
	{
		switch (a_o) {
		case Owner::kLadder:
			return "ladder";
		case Owner::kRope:
			return "rope";
		case Owner::kMantle:
			return "mantle";
		case Owner::kCrouchSlide:
			return "crouch slide";
		default:
			return "none";
		}
	}

	void SetPaceSource(float (*a_fn)()) { g_paceFn = a_fn; }

	void Install()
	{
		if (!Settings::GetMovement().sourceSwim) {
			SKSE::log::info("swim: vanilla (bSourceSwim = 0)");
			return;
		}
		REL::Relocation<std::uintptr_t> swim{ RE::VTABLE_bhkCharacterStateSwimming[0] };
		g_origSwim = reinterpret_cast<Handler_t>(swim.write_vfunc(8, SwimHook));
		SKSE::log::info("swim: Source WaterMove on the swimming state handler ({:p})", reinterpret_cast<void*>(g_origSwim));
	}
}
