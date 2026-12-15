#pragma once

// MoveMath: the pure maths behind AshanCore's movement (no game types, no Havok). Every rule that can be written as
// numbers in -> numbers out lives here, so it can be unit-tested on Linux (tests/test_movemath.cpp) before a build.
// Units: game units and seconds unless a name says otherwise. Vectors are plain float[3] / float[2].
// Source references: gamemovement.cpp (Source SDK 2013), shareddefs.h. Scale Source -> Skyrim player: x1.778 (128/72).

#include <algorithm>
#include <cmath>

namespace Ashan::MoveMath
{
	constexpr float kSourceScale = 128.0f / 72.0f;

	struct V3
	{
		float x{ 0 }, y{ 0 }, z{ 0 };
	};
	inline V3    operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline V3    operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline V3    operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
	inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline V3    Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline float Len(V3 a) { return std::sqrt(Dot(a, a)); }
	inline V3    Norm(V3 a)
	{
		const float l = Len(a);
		return l > 1e-6f ? a * (1.0f / l) : V3{};
	}
	inline float Len2D(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

	// Skyrim heading (yaw 0 = +Y, clockwise) and pitch (angle.x, + = looking DOWN) -> view basis.
	inline V3 Forward(float a_yaw, float a_pitch)
	{
		const float cp = std::cos(a_pitch);
		return { std::sin(a_yaw) * cp, std::cos(a_yaw) * cp, -std::sin(a_pitch) };
	}
	inline V3 Right(float a_yaw) { return { std::cos(a_yaw), -std::sin(a_yaw), 0.0f }; }

	// Source ClipVelocity (overbounce 1): remove the part of v going into the plane.
	inline V3 ClipVelocity(V3 a_v, V3 a_n, float a_overbounce = 1.0f)
	{
		const float backoff = Dot(a_v, a_n) * a_overbounce;
		return a_v - a_n * backoff;
	}

	// ---- Ground: Source Friction + Accelerate (gamemovement.cpp), horizontal ----
	inline void Friction(float& a_vx, float& a_vy, float a_friction, float a_stopSpeed, float a_dt)
	{
		const float speed = std::sqrt(a_vx * a_vx + a_vy * a_vy);
		if (speed < 1e-4f) {
			return;
		}
		const float control = (std::max)(speed, a_stopSpeed);
		const float ns = (std::max)(speed - control * a_friction * a_dt, 0.0f);
		a_vx *= ns / speed;
		a_vy *= ns / speed;
	}
	inline void Accelerate(float& a_vx, float& a_vy, float a_wx, float a_wy, float a_wishSpeed, float a_accel, float a_dt)
	{
		const float add = a_wishSpeed - (a_vx * a_wx + a_vy * a_wy);
		if (add <= 0.0f) {
			return;
		}
		const float acc = (std::min)(a_accel * a_dt * a_wishSpeed, add);
		a_vx += acc * a_wx;
		a_vy += acc * a_wy;
	}

	// ---- Air: Source AirAccelerate, wish speed capped (30 HU = 53 u), acceleration from the full wish ----
	inline void AirAccelerate(float& a_vx, float& a_vy, float a_wx, float a_wy, float a_wishSpeed, float a_cap, float a_accel,
		float a_dt, float* a_added = nullptr)
	{
		if (a_added) {
			a_added[0] = a_added[1] = 0.0f;
		}
		if (a_wishSpeed <= 1e-4f) {
			return;
		}
		const float wishSpd = (std::min)(a_wishSpeed, a_cap);
		const float add = wishSpd - (a_vx * a_wx + a_vy * a_wy);
		if (add <= 0.0f) {
			return;
		}
		const float acc = (std::min)(a_accel * a_wishSpeed * a_dt, add);
		a_vx += acc * a_wx;
		a_vy += acc * a_wy;
		if (a_added) {
			a_added[0] = acc * a_wx;
			a_added[1] = acc * a_wy;
		}
	}

	// ---- Steep face contact (in the air, touching): ----
	//  1. the keys' push into the face is removed (can't climb by holding W),
	//  2. a steep face never adds height: level or rising, horizontal speed into the face is removed (no ramp launch);
	//     coming down onto it, momentum is kept and Havok bends it down the face (no "elevator"),
	//  3. no surfing: speed ACROSS the face above a cap bleeds off at ground-friction rate.
	// a_nx/a_ny: the face normal's horizontal part (any length). Returns the new horizontal velocity in a_vx/a_vy.
	inline void SteepFaceClip(float& a_vx, float& a_vy, float a_vz, float a_nx, float a_ny, const float* a_input, float a_acrossCap,
		float a_friction, float a_stopSpeed, float a_dt)
	{
		const float nl = std::sqrt(a_nx * a_nx + a_ny * a_ny);
		if (nl < 1e-4f) {
			return;
		}
		const float nx = a_nx / nl, ny = a_ny / nl;  // points down the face (out of it)
		if (a_input) {
			const float in = a_input[0] * nx + a_input[1] * ny;
			if (in < 0.0f) {
				a_vx -= in * nx;
				a_vy -= in * ny;
			}
		}
		if (a_vz >= 0.0f) {
			const float into = a_vx * nx + a_vy * ny;
			if (into < 0.0f) {
				a_vx -= into * nx;
				a_vy -= into * ny;
			}
		}
		const float tx = -ny, ty = nx;
		const float across = a_vx * tx + a_vy * ty;
		const float mag = std::abs(across);
		if (mag > a_acrossCap) {
			const float control = (std::max)(mag, a_stopSpeed);
			const float nm = (std::max)(mag - control * a_friction * a_dt, a_acrossCap);
			const float d = std::copysign(nm, across) - across;
			a_vx += d * tx;
			a_vy += d * ty;
		}
	}

	// ---- Ground verdict from the ray probe ----
	enum class Ground
	{
		kUnknown,
		kWalkable,
		kSteep,
		kNone
	};
	// How deep below the feet a hit may be and still be "under the feet": a flat bottom on a face tilted t rests one rim
	// point on it, the rest of the footprint up to 2 r tan(t) above it.
	inline float AcceptDepth(float a_nz, float a_slack, float a_hullRadius)
	{
		const float nz = (std::max)(a_nz, 1e-3f);
		const float tanT = std::sqrt((std::max)(1.0f - nz * nz, 0.0f)) / nz;
		return a_slack + 2.0f * a_hullRadius * tanT;
	}

	// ---- Source step rule: a step is only taken onto walkable ground ----
	inline bool StepAllowed(float a_landingNz, float a_walkableNz) { return a_landingNz >= a_walkableNz; }

	// ---- Bunny-hop cap (HL2-family PreventBunnyJumping): at takeoff, horizontal speed is limited to factor x pace ----
	inline void BhopCap(float& a_vx, float& a_vy, float a_pace, float a_factor)
	{
		const float maxs = a_pace * a_factor;
		const float s = std::sqrt(a_vx * a_vx + a_vy * a_vy);
		if (maxs > 0.0f && s > maxs) {
			a_vx *= maxs / s;
			a_vy *= maxs / s;
		}
	}

	// ---- Ladder (Source LadderMove). a_n = ladder face normal (out of the ladder, toward the player).
	// fwd/side: -1..1 key input. Returns the full 3D velocity while attached.
	inline V3 LadderVelocity(V3 a_forward, V3 a_right, float a_fwdIn, float a_sideIn, V3 a_n, float a_climbSpeed, bool a_onFloor)
	{
		const float fs = a_fwdIn * a_climbSpeed, rs = a_sideIn * a_climbSpeed;
		if (fs == 0.0f && rs == 0.0f) {
			return {};
		}
		const V3    velocity = a_forward * fs + a_right * rs;
		const V3    perp = Norm(Cross(V3{ 0, 0, 1 }, a_n));
		const float normal = Dot(velocity, a_n);
		const V3    cross = a_n * normal;
		const V3    lateral = velocity - cross;
		const V3    tmp = Cross(a_n, perp);  // up along the ladder
		V3          out = lateral - tmp * normal;
		// Source has no cap here: looking 45 degrees up or down climbs at 1.41x (an HL2 quirk). Capped to the climb speed.
		const float l = Len(out);
		if (l > a_climbSpeed) {
			out = out * (a_climbSpeed / l);
		}
		if (a_onFloor && normal > 0.0f) {
			out = out + a_n * a_climbSpeed;  // on the floor moving away: step off
		}
		return out;
	}

	// ---- Rope: like a ladder whose "face" always faces the player; climb along the rope axis (vertical) only ----
	inline V3 RopeVelocity(V3 a_forward, float a_fwdIn, float a_climbSpeed, bool a_slideDown)
	{
		if (a_slideDown) {
			return { 0, 0, -2.0f * a_climbSpeed };
		}
		if (a_fwdIn == 0.0f) {
			return {};
		}
		// Looking up (forward.z > -0.4) and pressing W climbs; looking well down and pressing W descends; S reverses.
		const float dir = (a_forward.z < -0.4f ? -1.0f : 1.0f) * (a_fwdIn > 0.0f ? 1.0f : -1.0f);
		return { 0, 0, dir * a_climbSpeed * std::abs(a_fwdIn) };
	}

	// ---- Water (Source WaterMove), full 3D ----
	inline V3 WaterVelocity(V3 a_v, V3 a_forward, V3 a_right, float a_fwdIn, float a_sideIn, bool a_jumpHeld, float a_maxSpeed,
		float a_friction, float a_accel, float a_dt)
	{
		V3 wishvel = a_forward * (a_fwdIn * a_maxSpeed) + a_right * (a_sideIn * a_maxSpeed);
		if (a_jumpHeld) {
			wishvel.z += a_maxSpeed;
		} else if (a_fwdIn == 0.0f && a_sideIn == 0.0f) {
			wishvel.z -= 60.0f * kSourceScale;  // drift towards the bottom
		} else {
			const float up = std::clamp(a_fwdIn * a_maxSpeed * a_forward.z * 2.0f, 0.0f, a_maxSpeed);
			wishvel.z += up;
		}
		float wishspeed = Len(wishvel);
		V3    wishdir = Norm(wishvel);
		if (wishspeed > a_maxSpeed) {
			wishspeed = a_maxSpeed;
		}
		wishspeed *= 0.8f;
		V3          v = a_v;
		const float speed = Len(v);
		float       ns = 0.0f;
		if (speed > 1e-4f) {
			ns = speed - a_dt * speed * a_friction;
			if (ns < 0.1f) {
				ns = 0.0f;
			}
			v = v * (ns / speed);
		}
		if (wishspeed >= 0.1f) {
			const float add = wishspeed - ns;
			if (add > 0.0f) {
				const float acc = (std::min)(a_accel * wishspeed * a_dt, add);
				v = v + wishdir * acc;
			}
		}
		return v;
	}

	// ---- Crouch slide: low-friction ground slide, gravity along the slope, no input acceleration ----
	// a_gn: walkable ground normal. Returns new horizontal velocity.
	inline void CrouchSlide(float& a_vx, float& a_vy, V3 a_gn, float a_gravity, float a_friction, float a_dt)
	{
		// gravity along the slope, projected back to horizontal: g * n_z * n_h (downhill)
		a_vx += a_gravity * a_gn.z * a_gn.x * a_dt;
		a_vy += a_gravity * a_gn.z * a_gn.y * a_dt;
		const float speed = std::sqrt(a_vx * a_vx + a_vy * a_vy);
		if (speed < 1e-4f) {
			return;
		}
		const float ns = (std::max)(speed - speed * a_friction * a_dt, 0.0f);  // proportional (no stop-speed floor)
		a_vx *= ns / speed;
		a_vy *= ns / speed;
	}

	// ---- Mantle: is a ledge of height h above the feet one we can climb, and how? ----
	enum class Mantle
	{
		kNo,
		kStand,
		kCrouch
	};
	inline Mantle MantleVerdict(float a_ledgeAboveFeet, float a_topNz, float a_walkableNz, float a_headroom, float a_minH, float a_maxH,
		float a_standH, float a_crouchH)
	{
		if (a_ledgeAboveFeet < a_minH || a_ledgeAboveFeet > a_maxH || a_topNz < a_walkableNz) {
			return Mantle::kNo;
		}
		if (a_headroom >= a_standH) {
			return Mantle::kStand;
		}
		if (a_headroom >= a_crouchH) {
			return Mantle::kCrouch;
		}
		return Mantle::kNo;
	}

	// ---- Camera: a damped spring for the landing dip (o = offset down, w = its speed) ----
	inline void Spring(float& a_o, float& a_w, float a_k, float a_dt)
	{
		const float c = 2.0f * std::sqrt(a_k);  // critically damped
		a_w += (-a_k * a_o - c * a_w) * a_dt;
		a_o += a_w * a_dt;
		if (std::abs(a_o) < 0.01f && std::abs(a_w) < 0.05f) {
			a_o = a_w = 0.0f;
		}
	}
	// Landing dip kick (u/s of the spring) from an impact speed: none below Source's punch threshold (303 HU/s).
	inline float LandingKick(float a_impact, float a_scale, float a_max)
	{
		const float thr = 303.0f * kSourceScale;
		return a_impact <= thr ? 0.0f : (std::min)((a_impact - thr) * a_scale + 60.0f, a_max);
	}
	// Stair smoothing: the view trails a step up and catches up exponentially (time constant a_tau).
	inline float StepSmoothDecay(float a_offset, float a_tau, float a_dt) { return a_offset * std::exp(-a_dt / (std::max)(a_tau, 1e-3f)); }
}
