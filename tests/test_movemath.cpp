// Host unit tests for src/MoveMath.h (Linux: g++ -std=c++20 -O1 tests/test_movemath.cpp -o /tmp/t && /tmp/t).
// Each test names the in-game behaviour it protects.
#include "../src/MoveMath.h"

#include <cstdio>
#include <cstdlib>

using namespace Ashan::MoveMath;
static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                     \
	do {                                                     \
		if (cond) {                                          \
			++g_pass;                                        \
		} else {                                             \
			++g_fail;                                        \
			std::printf("FAIL %s:%d  ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);                        \
			std::printf("\n");                               \
		}                                                    \
	} while (0)
static bool Near(float a, float b, float tol) { return std::abs(a - b) <= tol; }

// Simulate ground movement at 60 Hz with Source friction/accel.
static float RunFor(float a_t, float a_wish, float a_v0 = 0.0f)
{
	float vx = 0, vy = a_v0;
	for (float t = 0; t < a_t; t += 1.0f / 60) {
		Friction(vx, vy, 4.0f, 89.0f, 1.0f / 60);
		if (a_wish > 0) {
			Accelerate(vx, vy, 0, 1, a_wish, 10.0f, 1.0f / 60);
		}
	}
	return std::sqrt(vx * vx + vy * vy);
}

int main()
{
	// Ground: reaches run pace quickly and holds it (Source accel 10 / friction 4 settle just under wish speed).
	{
		const float v = RunFor(1.0f, 258.0f);
		CHECK(v > 0.55f * 258 && v <= 258.0f, "run pace after 1 s: %.1f", v);
		const float v2 = RunFor(0.25f, 258.0f);
		CHECK(v2 > 0.3f * 258, "quick start: %.1f after 0.25 s", v2);
	}
	// Ground: release -> firm stop within ~0.5 s (stop speed 89).
	{
		const float v = RunFor(0.5f, 0.0f, 258.0f);
		CHECK(v < 5.0f, "stop from run in 0.5 s: %.1f left", v);
	}
	// Air: input can't push past the 53 u/s air cap along the wish (jump commitment).
	{
		float vx = 0, vy = 0;
		for (int i = 0; i < 120; ++i) {
			AirAccelerate(vx, vy, 1, 0, 258.0f, 53.0f, 10.0f, 1.0f / 60);
		}
		CHECK(Near(vx, 53.0f, 0.5f), "air control settles at the cap: %.2f", vx);
	}
	// Steep face, keys into the face while level: no climb (the push is removed).
	{
		float vx = 0, vy = 0;
		const float input[2] = { 0, 20 };  // pushing +Y into a face whose downhill normal points -Y
		vy += 20;
		SteepFaceClip(vx, vy, 0.0f, 0, -1, input, 53, 4, 89, 1.0f / 60);
		CHECK(vy <= 1e-4f, "keys into a steep face removed: vy %.2f", vy);
	}
	// Steep face while rising: running speed into the face is removed (no ramp launch / catapult).
	{
		float vx = 0, vy = 338;
		SteepFaceClip(vx, vy, 286.0f, 0, -1, nullptr, 53, 4, 89, 1.0f / 60);
		CHECK(vy <= 1e-4f, "rising into a face: into-speed removed, vy %.2f", vy);
	}
	// Steep face while falling: momentum kept (Havok bends it down the face - no elevator).
	{
		float vx = 0, vy = 338;
		SteepFaceClip(vx, vy, -300.0f, 0, -1, nullptr, 53, 4, 89, 1.0f / 60);
		CHECK(Near(vy, 338, 0.01f), "falling onto a face keeps momentum: vy %.2f", vy);
	}
	// No surfing: across-face speed bleeds toward the cap but never vanishes in one step.
	{
		float vx = 400, vy = 0;
		SteepFaceClip(vx, vy, -100.0f, 0, -1, nullptr, 53, 4, 89, 1.0f / 60);
		CHECK(vx < 400 && vx > 300, "across speed bleeds, not cut: %.1f", vx);
		for (int i = 0; i < 240; ++i) {
			SteepFaceClip(vx, vy, -100.0f, 0, -1, nullptr, 53, 4, 89, 1.0f / 60);
		}
		CHECK(Near(vx, 53, 0.5f), "across speed settles at the cap: %.1f", vx);
	}
	// Step rule: stair tread (flat) allowed, 60-degree face refused.
	{
		const float walk = std::cos(45.6f * 3.14159265f / 180);
		CHECK(StepAllowed(1.0f, walk), "flat tread is a step");
		CHECK(!StepAllowed(std::cos(60.0f * 3.14159265f / 180), walk), "60-degree face is not a step");
		CHECK(StepAllowed(std::cos(40.0f * 3.14159265f / 180), walk), "40-degree surface is a step");
	}
	// Ground acceptance depth grows with slope (flat bottom rim on a face).
	{
		CHECK(Near(AcceptDepth(1.0f, 6, 18), 6, 1e-3f), "flat: slack only");
		CHECK(AcceptDepth(0.5f, 6, 18) > 60, "60 deg: deep acceptance %.1f", AcceptDepth(0.5f, 6, 18));
	}
	// Bunny-hop cap: 1.1 x pace.
	{
		float vx = 600, vy = 0;
		BhopCap(vx, vy, 258, 1.1f);
		CHECK(Near(vx, 283.8f, 0.1f), "bhop capped to 1.1 x pace: %.1f", vx);
		float ax = 200, ay = 0;
		BhopCap(ax, ay, 258, 1.1f);
		CHECK(Near(ax, 200, 1e-3f), "below the cap untouched");
	}
	// Ladder: looking level at the ladder, W climbs straight up at climb speed.
	{
		const V3 n{ 0, -1, 0 };  // ladder on a wall facing -Y; player at -Y looking +Y
		const V3 f = Forward(0.0f, 0.0f), r = Right(0.0f);
		const V3 v = LadderVelocity(f, r, 1, 0, n, 356, false);
		CHECK(Near(v.z, 356, 1.0f) && Near(v.y, 0, 1.0f), "ladder W climbs: (%.1f %.1f %.1f)", v.x, v.y, v.z);
		const V3 d = LadderVelocity(f, r, -1, 0, n, 356, false);
		CHECK(Near(d.z, -356, 1.0f), "ladder S descends: %.1f", d.z);
		const V3 s = LadderVelocity(f, r, 0, 1, n, 356, false);
		CHECK(Near(std::abs(s.x), 356, 1.0f) && Near(s.z, 0, 1.0f), "ladder strafe moves along the ladder: (%.1f %.1f)", s.x, s.z);
		const V3 off = LadderVelocity(f, r, -1, 0, n, 356, true);
		CHECK(off.y < -100, "S on the floor steps away from the ladder: vy %.1f", off.y);
		const V3 up45 = LadderVelocity(Forward(0.0f, -0.785f), r, 1, 0, n, 356, false);
		CHECK(Near(Len(up45), 356, 1.0f) && up45.z > 300, "looking 45 up climbs at climb speed, not 1.41x: %.1f", Len(up45));
		const V3 down60 = LadderVelocity(Forward(0.0f, 1.05f), r, 1, 0, n, 356, false);
		CHECK(down60.z < -50, "W looking well down descends: %.1f", down60.z);
		const V3 none = LadderVelocity(f, r, 0, 0, n, 356, false);
		CHECK(Len(none) == 0, "no input: hold still on the ladder");
	}
	// Rope: W looking level climbs; looking down descends; crouch slides fast.
	{
		CHECK(RopeVelocity(Forward(0, 0), 1, 356, false).z > 300, "rope W climbs");
		CHECK(RopeVelocity(Forward(0, 1.2f), 1, 356, false).z < -300, "rope W looking down descends");
		CHECK(RopeVelocity(Forward(0, 0), 0, 356, true).z < -600, "rope crouch slides down");
	}
	// Water: looking down + W dives; nothing pressed sinks slowly; friction slows a fast entry.
	{
		V3 v{};
		for (int i = 0; i < 60; ++i) {
			v = WaterVelocity(v, Forward(0, 1.0f), Right(0), 1, 0, false, 258, 4, 10, 1.0f / 60);
		}
		CHECK(v.z < -100, "dive looking down: vz %.1f", v.z);
		V3 s{};
		for (int i = 0; i < 120; ++i) {
			s = WaterVelocity(s, Forward(0, 0), Right(0), 0, 0, false, 258, 4, 10, 1.0f / 60);
		}
		CHECK(s.z < -5 && s.z > -120, "idle sinks slowly: vz %.1f", s.z);
		V3 j{};
		for (int i = 0; i < 60; ++i) {
			j = WaterVelocity(j, Forward(0, 0), Right(0), 0, 0, true, 258, 4, 10, 1.0f / 60);
		}
		CHECK(j.z > 100, "jump held swims up: vz %.1f", j.z);
		V3 e{ 0, 0, -900 };
		e = WaterVelocity(e, Forward(0, 0), Right(0), 0, 0, false, 258, 4, 10, 0.25f);
		CHECK(e.z > -100, "water friction stops a fall fast: vz %.1f", e.z);
	}
	// Crouch slide: flat ground decays; downhill keeps or gains speed.
	{
		float vx = 0, vy = 444;
		for (int i = 0; i < 60; ++i) {
			CrouchSlide(vx, vy, { 0, 0, 1 }, 1067, 0.6f, 1.0f / 60);
		}
		CHECK(vy < 444 && vy > 200, "flat slide decays gently: %.1f after 1 s", vy);
		const float a = 20.0f * 3.14159265f / 180;
		float dx = 0, dy = 300;
		for (int i = 0; i < 60; ++i) {
			CrouchSlide(dx, dy, { 0, std::sin(a), std::cos(a) }, 1067, 0.6f, 1.0f / 60);  // downhill toward +Y
		}
		CHECK(dy > 300, "20-degree downhill slide gains speed: %.1f", dy);
	}
	// Mantle verdicts.
	{
		const float walk = 0.7f;
		CHECK(MantleVerdict(100, 1, walk, 200, 8, 151, 128, 64) == Mantle::kStand, "100 high, open top: stand");
		CHECK(MantleVerdict(100, 1, walk, 80, 8, 151, 128, 64) == Mantle::kCrouch, "100 high, 80 headroom: crouch");
		CHECK(MantleVerdict(170, 1, walk, 200, 8, 151, 128, 64) == Mantle::kNo, "170 high: too tall");
		CHECK(MantleVerdict(100, 0.5f, walk, 200, 8, 151, 128, 64) == Mantle::kNo, "steep top: no");
		CHECK(MantleVerdict(100, 1, walk, 40, 8, 151, 128, 64) == Mantle::kNo, "40 headroom: no room");
	}
	// Landing dip: none for soft landings, bounded for hard ones, spring returns to rest.
	{
		CHECK(LandingKick(400, 0.3f, 400) == 0, "soft landing: no dip");
		const float k = LandingKick(1200, 0.3f, 400);
		CHECK(k > 100 && k <= 400, "hard landing kick %.1f", k);
		float o = 0, w = k, peak = 0;
		for (int i = 0; i < 120; ++i) {
			Spring(o, w, 150, 1.0f / 60);
			peak = (std::max)(peak, o);
		}
		CHECK(peak > 3 && peak < 20 && std::abs(o) < 0.5f, "dip peak %.1f u, settles (%.2f)", peak, o);
	}
	// Stair smoothing decays to near zero within ~0.3 s.
	{
		float off = 18;
		for (int i = 0; i < 18; ++i) {
			off = StepSmoothDecay(off, 0.08f, 1.0f / 60);
		}
		CHECK(off < 0.5f, "step smoothing catches up: %.2f", off);
	}
	std::printf("%d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
