#include "Autopilot.h"

#include "Hull.h"
#include "Input.h"
#include "Moves.h"
#include "Settings.h"

#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <tuple>
#include <vector>

// Lab coordinates come from the course builder (ck/movelab2/layout.json): floor z 0, start (0,-400).
//   A ramps: toe y 256, x = -1344 (30) -960 (40) -576 (44) -192 (46) 192 (50) 576 (60) 960 (70) 1344 (80), 320 high
//   B stairs: y 1250, 6 steps x 48 deep, x = -1344..1344 for risers 8 12 16 18 20 24 32 48
//   F tunnels: y 4780..5164, x -900 (144) -300 (120) 300 (100) 900 (80)
//   G mantle blocks: face y 5600, x -1500 (40) -1000 (64) -500 (96) 0 (128) 500 (151) 1000 (170) 1500 (112 + roof)
//   H ladder: tower x -800, face y 6250 (ladder in front, y 6240..6250), top 448; rope axis (400, 6302), 96..520
//   I pool: x -320..320, y 7000..7640, water -48, floor -400
//   J slide lane: deck y 8050..8210 z 160, 20-degree ramp down to y 8650, flat after
namespace Ashan::Autopilot
{
	namespace
	{
		constexpr float kH = 69.99124f;
		constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
		constexpr float kDeg = 3.14159265f / 180.0f;

		struct Phase
		{
			float dur{ 1.0f };
			float fwd{ 0 }, side{ 0 };
			int   pace{ 2 };  // 0 sprint, 1 sneak, 2 run, 3 walk
			bool  jumpHeld{ false };
			bool  jumpTap{ false };
			bool  crouch{ false };
			float pitchDeg{ kNaN };  // NaN: keep the scenario's
		};

		struct Sample
		{
			float t, x, y, z, vx, vy, vz;
			int   phase;
			int   owner;
			bool  crouched;
			int   state;
		};

		struct Scenario
		{
			std::string                                                       name;
			float                                                             x, y, z, yawDeg, pitchDeg;
			std::vector<Phase>                                                phases;
			std::function<bool(const std::vector<Sample>&, std::string&)>    check;
		};

		// ---- metrics over the samples ----
		float HS(const Sample& s) { return std::sqrt(s.vx * s.vx + s.vy * s.vy); }
		float MaxOf(const std::vector<Sample>& a, int ph0, float (*f)(const Sample&), int ph1 = 99)
		{
			float m = -1e9f;
			for (const auto& s : a) {
				if (s.phase >= ph0 && s.phase <= ph1) {
					m = (std::max)(m, f(s));
				}
			}
			return m;
		}
		float MinOf(const std::vector<Sample>& a, int ph0, float (*f)(const Sample&), int ph1 = 99)
		{
			float m = 1e9f;
			for (const auto& s : a) {
				if (s.phase >= ph0 && s.phase <= ph1) {
					m = (std::min)(m, f(s));
				}
			}
			return m;
		}
		float Z(const Sample& s) { return s.z; }
		float VZ(const Sample& s) { return s.vz; }
		const Sample* LastOf(const std::vector<Sample>& a, int ph)
		{
			const Sample* r = nullptr;
			for (const auto& s : a) {
				if (s.phase == ph) {
					r = &s;
				}
			}
			return r;
		}
		const Sample* FirstOf(const std::vector<Sample>& a, int ph)
		{
			for (const auto& s : a) {
				if (s.phase == ph) {
					return &s;
				}
			}
			return nullptr;
		}
		bool Saw(const std::vector<Sample>& a, Moves::Owner o)
		{
			for (const auto& s : a) {
				if (s.owner == static_cast<int>(o)) {
					return true;
				}
			}
			return false;
		}
		const Sample& Last(const std::vector<Sample>& a) { return a.back(); }

		Phase Idle(float d) { return Phase{ .dur = d }; }
		Phase Run(float d, int pace = 2) { return Phase{ .dur = d, .fwd = 1.0f, .pace = pace }; }

		std::vector<Scenario> Build()
		{
			const auto&           m = Settings::GetMovement();
			std::vector<Scenario> v;
			const float           run = m.speedRun, sprint = m.speedSprint, jump = m.jumpHeight;

			// 1. Ground pace and stop (Source friction / accelerate).
			v.push_back({ "run: reaches run pace, stops firmly", -1500, -300, 0, 90, 0, { Idle(0.5f), Run(1.5f), Idle(1.0f) },
				[run](const auto& a, std::string& o) {
					const auto* e = LastOf(a, 1);
					const auto* s0 = FirstOf(a, 2);
					float       stop = 99.0f;
					for (const auto& s : a) {
						if (s.phase == 2 && HS(s) < 5.0f && s0) {
							stop = s.t - s0->t;
							break;
						}
					}
					const float pace = e ? HS(*e) : 0.0f;
					o = std::format("pace {:.0f} u/s (want {:.0f}), stopped in {:.2f} s", pace, run, stop);
					return pace > run * 0.95f && pace < run * 1.03f && stop < 0.6f;
				} });
			v.push_back({ "sprint: reaches sprint pace", -1500, -450, 0, 90, 0, { Idle(0.5f), Run(1.5f, 0) },
				[sprint](const auto& a, std::string& o) {
					const auto* e = LastOf(a, 1);
					const float pace = e ? HS(*e) : 0.0f;
					o = std::format("pace {:.0f} u/s (want {:.0f})", pace, sprint);
					return pace > sprint * 0.95f && pace < sprint * 1.03f;
				} });
			// 2. Jump height.
			v.push_back({ "jump: Source apex", 0, -300, 0, 0, 0, { Idle(0.5f), Phase{ .dur = 1.2f, .jumpTap = true } },
				[jump](const auto& a, std::string& o) {
					const float z0 = a.front().z;
					const float apex = MaxOf(a, 1, Z) - z0;
					o = std::format("apex {:.1f} u (want {:.1f})", apex, jump);
					return std::abs(apex - jump) < 4.0f;
				} });
			// 3. Bunny-hop cap: repeated sprint jumps never pass 1.1 x sprint pace and don't collapse.
			{
				Scenario s{ "bhop: speed held to the cap", -1800, -550, 0, 90, 0, { Idle(0.4f), Run(1.0f, 0) }, nullptr };
				for (int i = 0; i < 6; ++i) {
					s.phases.push_back(Phase{ .dur = 0.6f, .fwd = 1.0f, .pace = 0, .jumpTap = true });
				}
				const float cap = (std::max)(m.bhopCap, 1.0f) * sprint;
				s.check = [cap, sprint](const auto& a, std::string& o) {
					const float mx = MaxOf(a, 2, HS), mn = MinOf(a, 2, HS);
					o = std::format("speed {:.0f}..{:.0f} u/s over 6 jumps (cap {:.0f})", mn, mx, cap);
					return mx <= cap + 10.0f && mn > sprint * 0.6f;
				};
				v.push_back(std::move(s));
			}
			// 4. Steep ramp toes: running in never climbs, jumping at the toe never launches.
			for (const auto& dx : std::vector<std::pair<int, float>>{ { 46, -192 }, { 50, 192 }, { 60, 576 }, { 70, 960 }, { 80, 1344 } }) {
				const int   deg = dx.first;
				const float x = dx.second;
				v.push_back({ std::format("steep {}: running into the toe doesn't climb", deg), x + 80.0f, 120, 0, 0, 0, { Idle(0.4f), Run(2.0f) },
					[](const auto& a, std::string& o) {
						const float mz = MaxOf(a, 1, Z);
						o = std::format("highest feet {:.1f} u", mz);
						return mz < 8.0f;
					} });
				v.push_back({ std::format("steep {}: a jump at the toe doesn't launch", deg), x, 200, 0, 0, 0,
					{ Idle(0.4f), Run(0.3f), Phase{ .dur = 1.4f, .fwd = 1.0f, .jumpTap = true } },
					[jump](const auto& a, std::string& o) {
						const float mz = MaxOf(a, 2, Z);
						o = std::format("highest feet {:.1f} u (jump apex {:.1f})", mz, jump);
						return mz < jump + 14.0f;
					} });
			}
			// 5. Walkable ramps are walked up.
			for (const auto& dx : std::vector<std::pair<int, float>>{ { 30, -1344 }, { 40, -960 }, { 44, -576 } }) {
				const int   deg = dx.first;
				const float x = dx.second;
				v.push_back({ std::format("ramp {}: walks to the top", deg), x + 80.0f, 120, 0, 0, 0, { Idle(0.4f), Run(3.5f) },
					[](const auto& a, std::string& o) {
						const float mz = MaxOf(a, 1, Z);
						o = std::format("highest feet {:.0f} u (top 320)", mz);
						return mz > 300.0f;
					} });
			}
			// 6. Walking off a steep ramp's top: slide down, no hang.
			v.push_back({ "steep 60: walking off the top slides to the floor", 576, 256.0f + 320.0f / std::tan(60.0f * kDeg) + 32.0f, 322, 180, 0,
				{ Idle(0.4f), Run(0.6f), Idle(3.0f) },
				[](const auto& a, std::string& o) {
					const float z = Last(a).z;
					o = std::format("ended at z {:.0f}", z);
					return z < 20.0f;
				} });
			// 6b. Jumping along a ramp-top lip keeps A/D control (0.2.0: the lip's face took it over).
			for (const float side : { 1.0f, -1.0f }) {
				// 60-degree ramp top: x 448..704, lip (top of the face) at y 440.75; run east along it, jump, strafe.
				v.push_back({ std::format("lip jump: strafe {} works", side > 0 ? "off the lip (D)" : "onto the top (A)"), 470, 460, 322, 90, 0,
					{ Idle(0.4f), Run(0.35f), Phase{ .dur = 0.45f, .fwd = 1.0f, .side = side, .jumpTap = true } },
					[side](const auto& a, std::string& o) {
						const auto* j = FirstOf(a, 2);
						const auto* e = LastOf(a, 2);
						const float dy = (j && e) ? e->y - j->y : 0.0f;  // D (+1, right of east = south = -y)
						o = std::format("sideways drift {:+.0f} u during the jump", dy);
						return side > 0 ? dy < -12.0f : dy > 12.0f;
					} });
			}
			// 7. Stairs (Source step 18 HU = 32 u): risers up to 32 climb, 48 does not.
			{
				const float xs[8] = { -1344, -960, -576, -192, 192, 576, 960, 1344 };
				const int   rs[8] = { 8, 12, 16, 18, 20, 24, 32, 48 };
				for (int i = 0; i < 8; ++i) {
					const int r = rs[i];
					v.push_back({ std::format("stairs riser {}: {}", r, r <= 32 ? "walks up" : "blocked"), xs[i], 1150, 0, 0, 0, { Idle(0.4f), Run(3.0f) },
						[r](const auto& a, std::string& o) {
							const float mz = MaxOf(a, 1, Z);
							o = std::format("highest feet {:.0f} u (top {})", mz, 6 * r);
							return r <= 32 ? mz > 6.0f * r - 3.0f : mz < r - 4.0f;
						} });
				}
			}
			// 8. Crouch: the 80 tunnel crouched, the 144 tunnel standing.
			v.push_back({ "tunnel 80: crouch through", 900, 4650, 0, 0, 0,
				{ Phase{ .dur = 0.8f, .crouch = true }, Phase{ .dur = 6.0f, .fwd = 1.0f, .crouch = true }, Phase{ .dur = 0.4f, .crouch = true } },
				[](const auto& a, std::string& o) {
					const auto& e = Last(a);
					o = std::format("reached y {:.0f} (tunnel ends 5164), highest feet {:.1f}", e.y, MaxOf(a, 0, Z));
					return e.y > 5170.0f && MaxOf(a, 0, Z) < 6.0f;
				} });
			v.push_back({ "tunnel 80: standing up inside stays crouched", 900, 4650, 0, 0, 0,
				{ Phase{ .dur = 0.8f, .crouch = true }, Phase{ .dur = 2.6f, .fwd = 1.0f, .crouch = true }, Idle(1.0f) },
				[](const auto& a, std::string& o) {
					const auto& e = Last(a);
					o = std::format("at y {:.0f}, crouched {}", e.y, e.crouched);
					return e.crouched;
				} });
			v.push_back({ "tunnel 144: walk through standing", -900, 4650, 0, 0, 0, { Idle(0.4f), Run(3.0f) },
				[](const auto& a, std::string& o) {
					o = std::format("reached y {:.0f}", Last(a).y);
					return Last(a).y > 5170.0f;
				} });
			// 9. Duck-jump: onto 96 (jump 37 + feet pulled up 64), not onto 128.
			for (const auto& hx : std::vector<std::tuple<int, float, bool>>{ { 96, -500, true }, { 128, 0, false } }) {
				const int   h = std::get<0>(hx);
				const float x = std::get<1>(hx);
				const bool  ok = std::get<2>(hx);
				v.push_back({ std::format("duck-jump onto {}: {}", h, ok ? "makes it" : "too high"), x + 80.0f, 5420, 0, 0, 0,
					{ Idle(0.4f), Run(0.45f), Phase{ .dur = 0.18f, .fwd = 1.0f, .jumpTap = true }, Phase{ .dur = 1.3f, .fwd = 1.0f, .crouch = true },
						Phase{ .dur = 0.3f, .crouch = true } },
					[h, ok](const auto& a, std::string& o) {
						const float z = Last(a).z;
						o = std::format("ended at z {:.0f}", z);
						return ok ? std::abs(z - h) < 6.0f : z < 10.0f;
					} });
			}
			// 10. Mantle (hold Jump + forward): 40..151 make it, 170 doesn't; the low-roof block is a crouch mantle.
			for (const auto& hx : std::vector<std::pair<int, float>>{ { 40, -1500 }, { 64, -1000 }, { 96, -500 }, { 128, 0 }, { 151, 500 }, { 170, 1000 } }) {
				const int   h = hx.first;
				const float x = hx.second;
				// With a jump the feet are ~37 up when the ledge comes in reach, so 151 above the feet reaches 188.
				v.push_back({ std::format("mantle {}: climbs up", h), x + 80.0f, 5480, 0, 0, 0,
					{ Idle(0.4f), Run(0.35f), Phase{ .dur = 1.8f, .fwd = 1.0f, .jumpHeld = true, .jumpTap = true }, Idle(0.4f) },
					[h](const auto& a, std::string& o) {
						const float z = Last(a).z;
						const bool  mantled = Saw(a, Moves::Owner::kMantle);
						o = std::format("ended at z {:.0f}, mantle {}", z, mantled ? "used" : "not used");
						return std::abs(z - h) < 6.0f;
					} });
			}
			v.push_back({ "mantle 112 under an 80 roof: crouch mantle", 1580, 5480, 0, 0, 0,
				{ Idle(0.4f), Run(0.35f), Phase{ .dur = 1.8f, .fwd = 1.0f, .jumpHeld = true, .jumpTap = true }, Idle(0.6f) },
				[](const auto& a, std::string& o) {
					const auto& e = Last(a);
					o = std::format("ended at z {:.0f}, crouched {}", e.z, e.crouched);
					return std::abs(e.z - 112.0f) < 6.0f && e.crouched;
				} });
			// 11. Ladder.
			v.push_back({ "ladder: climb to the top and step off", -800, 6170, 0, 0, -30, { Idle(0.4f), Phase{ .dur = 2.1f, .fwd = 1.0f }, Idle(1.0f) },
				[](const auto& a, std::string& o) {
					const auto& e = Last(a);
					o = std::format("ended at z {:.0f} (top 448), ladder {}", e.z, Saw(a, Moves::Owner::kLadder) ? "used" : "not used");
					return e.z > 440.0f && e.owner == 0;
				} });
			v.push_back({ "ladder: back off the top, grab, climb down", -800, 6330, 450, 0, 0,
				{ Idle(0.5f), Phase{ .dur = 5.0f, .fwd = -1.0f } },
				[](const auto& a, std::string& o) {
					const auto& e = Last(a);
					const float mn = MinOf(a, 1, VZ);
					o = std::format("ended at z {:.0f}, fastest descent {:.0f} u/s, ladder {}", e.z, mn, Saw(a, Moves::Owner::kLadder) ? "used" : "not used");
					return e.z < 10.0f && mn > -420.0f && Saw(a, Moves::Owner::kLadder);
				} });
			v.push_back({ "ladder: Jump pushes off", -800, 6170, 0, 0, -30,
				{ Idle(0.4f), Phase{ .dur = 1.3f, .fwd = 1.0f }, Phase{ .dur = 0.15f, .jumpTap = true }, Idle(0.6f) },
				[js = m.ladderJumpSpeed](const auto& a, std::string& o) {
					const float mx = MaxOf(a, 2, HS, 3);
					float       vy = 0.0f;
					for (const auto& s : a) {
						if (s.phase >= 2 && HS(s) >= mx - 1.0f) {
							vy = s.vy;
						}
					}
					o = std::format("push-off {:.0f} u/s (want {:.0f}), vy {:+.0f}", mx, js, vy);
					return mx > js * 0.8f && vy < 0.0f;
				} });
			// 12. Rope: climb, then crouch slides down.
			v.push_back({ "rope: climb up, crouch slides down", 400, 6230, 0, 0, -30,
				{ Idle(0.4f), Phase{ .dur = 2.5f, .fwd = 1.0f }, Phase{ .dur = 2.0f, .crouch = true }, Idle(0.3f) },
				[](const auto& a, std::string& o) {
					const float top = MaxOf(a, 1, Z);
					const float end = Last(a).z;
					o = std::format("climbed to z {:.0f}, ended at z {:.0f}, rope {}", top, end, Saw(a, Moves::Owner::kRope) ? "used" : "not used");
					return top > 250.0f && end < 40.0f;
				} });
			// 13. Swimming: fall in, dive looking down, idle sinks slowly, Jump swims back up.
			v.push_back({ "swim: dive, sink, swim up", 0, 7320, 40, 0, 0,
				{ Idle(2.0f), Phase{ .dur = 1.5f, .fwd = 1.0f, .pitchDeg = 60 }, Phase{ .dur = 1.0f, .pitchDeg = 0 },
					Phase{ .dur = 3.0f, .jumpHeld = true, .pitchDeg = 0 } },
				[](const auto& a, std::string& o) {
					const float low = MinOf(a, 1, Z, 2);
					const auto* sinkA = FirstOf(a, 2);
					const auto* sinkB = LastOf(a, 2);
					const float sink = (sinkA && sinkB) ? (sinkA->z - sinkB->z) / (std::max)(sinkB->t - sinkA->t, 0.01f) : 0.0f;
					const float end = Last(a).z;
					o = std::format("dived to z {:.0f}, idle sink {:.0f} u/s, ended at z {:.0f}", low, sink, end);
					return low < -200.0f && end > low + 100.0f;
				} });
			// 14. Crouch slide: sprint down the slide lane, crouch on the flat.
			v.push_back({ "crouch slide: slides on, no boost", 0, 8130, 162, 0, 0,
				{ Idle(0.4f), Run(1.6f, 0), Phase{ .dur = 3.0f, .pace = 0, .crouch = true } },
				[sprint](const auto& a, std::string& o) {
					const auto* a0 = FirstOf(a, 2);
					const auto& e = Last(a);
					const float dist = a0 ? std::hypot(e.x - a0->x, e.y - a0->y) : 0.0f;
					const float top = MaxOf(a, 2, HS);
					o = std::format("slid {:.0f} u, top speed {:.0f} u/s, slide {}", dist, top, Saw(a, Moves::Owner::kCrouchSlide) ? "used" : "not used");
					return Saw(a, Moves::Owner::kCrouchSlide) && dist > 200.0f && top < sprint * 1.25f;
				} });
			return v;
		}

		enum class Stage
		{
			kOff,
			kSettle,
			kRun
		};
		std::atomic<bool>      g_toggle{ false };
		Stage                  g_stage{ Stage::kOff };
		std::vector<Scenario>  g_list;
		std::size_t            g_index{ 0 };
		std::size_t            g_phase{ 0 };
		float                  g_t{ 0 }, g_phaseT{ 0 };
		std::vector<Sample>    g_samples;
		int                    g_pass{ 0 };
		std::vector<std::string> g_failed;

		void Print(const std::string& a_text)
		{
			SKSE::log::info("autopilot: {}", a_text);
			if (auto* console = RE::ConsoleLog::GetSingleton()) {
				console->Print(("AshanCore autopilot: " + a_text).c_str());
			}
		}

		void Stop(const char* a_why)
		{
			Input::SetOverride(false);
			Input::ForceCrouch(1, false);
			g_stage = Stage::kOff;
			Print(std::format("stopped ({}) - {} of {} run, {} passed", a_why, g_index, g_list.size(), g_pass));
		}

		void Teleport(const Scenario& a_s)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* ctrl = player->GetCharController();
			const auto oldFeet = player->GetPosition();
			RE::hkVector4 cpos;
			if (ctrl) {
				ctrl->GetPositionImpl(cpos, false);
			}
			const RE::NiPoint3 to{ a_s.x, a_s.y, a_s.z + 2.0f };
			player->SetPosition(to, true);  // Actor::SetPosition, also moves the character controller
			if (ctrl) {
				// Whatever SetPosition did to the controller, put it at its old place + the same move (no centre-offset guess).
				cpos.quad.m128_f32[0] += (to.x - oldFeet.x) / kH;
				cpos.quad.m128_f32[1] += (to.y - oldFeet.y) / kH;
				cpos.quad.m128_f32[2] += (to.z - oldFeet.z) / kH;
				ctrl->SetPositionImpl(cpos, false, true);
				ctrl->SetLinearVelocityImpl(RE::hkVector4(0.0f, 0.0f, 0.0f, 0.0f));
				ctrl->fallStartHeight = to.z;
				ctrl->fallTime = 0.0f;
			}
			player->data.angle.z = a_s.yawDeg * kDeg;
			player->data.angle.x = a_s.pitchDeg * kDeg;
		}

		void StartScenario()
		{
			const auto& s = g_list[g_index];
			Input::ForceCrouch(1, false);
			Input::SetOverride(true, {});
			Teleport(s);
			g_stage = Stage::kSettle;
			g_t = 0.0f;
			g_samples.clear();
		}

		void ApplyPhase(const Scenario& a_s, const Phase& a_p, bool a_start)
		{
			Input::Override o;
			o.fwd = a_p.fwd;
			o.side = a_p.side;
			o.jumpHeld = a_p.jumpHeld;
			o.pace = a_p.pace;
			Input::SetOverride(true, o);
			Input::ForceCrouch(1, a_p.crouch);
			auto* player = RE::PlayerCharacter::GetSingleton();
			player->data.angle.z = a_s.yawDeg * kDeg;
			player->data.angle.x = (std::isnan(a_p.pitchDeg) ? a_s.pitchDeg : a_p.pitchDeg) * kDeg;
			if (a_start && a_p.jumpTap) {
				Input::PressJump();
			}
		}

		void Finish()
		{
			const auto& s = g_list[g_index];
			std::string detail;
			const bool  ok = !g_samples.empty() && s.check && s.check(g_samples, detail);
			if (ok) {
				++g_pass;
			} else {
				g_failed.push_back(s.name);
			}
			Print(std::format("{} {:2}/{} {} - {}", ok ? "PASS" : "FAIL", g_index + 1, g_list.size(), s.name, detail));
			++g_index;
			if (g_index >= g_list.size()) {
				Input::SetOverride(false);
				Input::ForceCrouch(1, false);
				g_stage = Stage::kOff;
				Print(std::format("done: {} of {} passed", g_pass, g_list.size()));
				for (const auto& f : g_failed) {
					SKSE::log::info("autopilot: failed - {}", f);
				}
				return;
			}
			StartScenario();
		}

		void OnHotkey() { g_toggle = true; }
	}

	void Install()
	{
		Input::SetHotkey(Settings::GetMovement().autopilotKey, OnHotkey);
		SKSE::log::info("autopilot: key 0x{:X} runs the movement tests in AshanMoveLab", Settings::GetMovement().autopilotKey);
	}

	bool Running() { return g_stage != Stage::kOff; }

	void Tick()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		if (g_toggle.exchange(false)) {
			if (g_stage != Stage::kOff) {
				Stop("key pressed");
				return;
			}
			auto*       cell = player->GetParentCell();
			const char* edid = cell ? cell->GetFormEditorID() : nullptr;
			if (!edid || std::string_view(edid) != "AshanMoveLab") {
				Print(std::format("only runs in the movement lab (coc AshanMoveLab) - this cell is '{}'", edid ? edid : "?"));
				return;
			}
			g_list = Build();
			g_index = 0;
			g_pass = 0;
			g_failed.clear();
			Print(std::format("starting {} tests - hands off the keys and mouse; press the key again to stop", g_list.size()));
			StartScenario();
			return;
		}
		if (g_stage == Stage::kOff) {
			return;
		}
		auto* cell = player->GetParentCell();
		const char* edid = cell ? cell->GetFormEditorID() : nullptr;
		if (!edid || std::string_view(edid) != "AshanMoveLab" || player->IsDead()) {
			Stop("left the lab");
			return;
		}
		const float dt = (std::clamp)(RE::GetSecondsSinceLastFrame(), 0.0f, 0.1f);
		const auto& s = g_list[g_index];
		g_t += dt;
		if (g_stage == Stage::kSettle) {
			auto* pl = RE::PlayerCharacter::GetSingleton();
			pl->data.angle.z = s.yawDeg * kDeg;
			pl->data.angle.x = s.pitchDeg * kDeg;
			if (g_t > 0.6f) {
				const auto p = pl->GetPosition();
				if (std::hypot(p.x - s.x, p.y - s.y) > 64.0f) {
					Print(std::format("teleport didn't take for '{}' (at {:.0f},{:.0f}) - skipping", s.name, p.x, p.y));
					g_failed.push_back(s.name + " (teleport)");
					++g_index;
					if (g_index >= g_list.size()) {
						Stop("end");
					} else {
						StartScenario();
					}
					return;
				}
				g_stage = Stage::kRun;
				g_phase = 0;
				g_phaseT = 0.0f;
				g_t = 0.0f;
				ApplyPhase(s, s.phases[0], true);
			}
			return;
		}
		// Running.
		g_phaseT += dt;
		if (g_phaseT >= s.phases[g_phase].dur) {
			++g_phase;
			g_phaseT = 0.0f;
			if (g_phase >= s.phases.size()) {
				Finish();
				return;
			}
			ApplyPhase(s, s.phases[g_phase], true);
		} else {
			ApplyPhase(s, s.phases[g_phase], false);
		}
		const auto p = player->GetPosition();
		Sample     smp{ g_t, p.x, p.y, p.z, 0, 0, 0, static_cast<int>(g_phase), static_cast<int>(Moves::Current()), Hull::IsCrouched(), -1 };
		if (auto* ctrl = player->GetCharController()) {
			RE::hkVector4 vel;
			ctrl->GetLinearVelocityImpl(vel);
			smp.vx = vel.quad.m128_f32[0] * kH;
			smp.vy = vel.quad.m128_f32[1] * kH;
			smp.vz = vel.quad.m128_f32[2] * kH;
			smp.state = static_cast<int>(ctrl->context.currentState);
		}
		g_samples.push_back(smp);
	}
}
