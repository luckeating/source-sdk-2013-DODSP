// Host tests for src/Grid.h (the pack grid). Build: g++ -std=c++20 -O1 tests/test_grid.cpp -o /tmp/tg && /tmp/tg
#include "../src/Grid.h"

#include <cstdio>
#include <random>

using namespace Ashan::Grid;

static int g_fail = 0, g_pass = 0;
#define CHECK(c, ...)                                     \
	do {                                                  \
		if (c) {                                          \
			++g_pass;                                     \
		} else {                                          \
			++g_fail;                                     \
			std::printf("FAIL %s:%d ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);                     \
			std::printf("\n");                            \
		}                                                 \
	} while (0)

static std::string V(const Pack& p, const std::vector<Need>& n) { return p.Validate(n); }

int main()
{
	// 1. Basic auto-place: a 2x4 greatsword and nine 1x1 potions in a 13x7 pack.
	{
		Pack              p(13, 7);
		std::vector<Need> n{ { "A:0", 2, 4, 1 }, { "B:0", 1, 1, 9 } };
		p.Rebuild(n);
		CHECK(V(p, n).empty(), "basic: %s", V(p, n).c_str());
		CHECK(p.Overflow().empty(), "basic: overflow");
		CHECK(p.PlacedUnits().size() == 10, "basic: placed %zu", p.PlacedUnits().size());
		// Largest first: the greatsword gets the top-left corner.
		const auto& a = *std::find_if(p.PlacedUnits().begin(), p.PlacedUnits().end(), [](auto& x) { return x.id.key == "A:0"; });
		CHECK(a.x == 0 && a.y == 0, "basic: greatsword at %d,%d", a.x, a.y);
	}
	// 2. Full pack: exactly 91 1x1 fit, the 92nd overflows; CanFit agrees before.
	{
		Pack              p(13, 7);
		std::vector<Need> n{ { "P:0", 1, 1, 91 } };
		p.Rebuild(n);
		CHECK(p.Overflow().empty() && !p.Overfull(), "full: 91 fit");
		CHECK(!p.CanFit(1, 1, 1), "full: CanFit says no room");
		n[0].units = 92;
		p.Rebuild(n);
		CHECK(p.Overflow().size() == 1 && p.Overfull(), "full: 92nd overflows");
		CHECK(V(p, n).empty(), "full: %s", V(p, n).c_str());
	}
	// 3. Remembered spots survive a rebuild; a unit the game dropped is forgotten (G0).
	{
		Pack              p(13, 7);
		std::vector<Need> n{ { "S:0", 1, 3, 1 }, { "R:0", 1, 1, 1 } };
		p.Rebuild(n);
		p.Lift({ "R:0", 0 });
		CHECK(p.Place({ "R:0", 0 }, 12, 6) == PlaceResult::kPlaced, "move: placed");
		p.Rebuild(n);
		const auto& r = *std::find_if(p.PlacedUnits().begin(), p.PlacedUnits().end(), [](auto& x) { return x.id.key == "R:0"; });
		CHECK(r.x == 12 && r.y == 6, "move: remembered after rebuild (%d,%d)", r.x, r.y);
		n.pop_back();
		p.Rebuild(n);
		CHECK(!p.Remembered().contains({ "R:0", 0 }), "forget: dropped unit not remembered");
		CHECK(V(p, n).empty(), "forget: %s", V(p, n).c_str());
	}
	// 4. Swap: placing onto exactly one unit picks it up; onto two is refused; out of bounds refused.
	{
		Pack              p(4, 4);
		std::vector<Need> n{ { "A:0", 1, 1, 1 }, { "B:0", 1, 1, 1 }, { "C:0", 2, 2, 1 } };
		p.Rebuild(n);
		// C (2x2) at 0,0; A at 0,2? first fit column-major: C(0,0), A(0,2), B(0,3).
		p.Lift({ "C:0", 0 });
		UnitId     out;
		const auto r = p.Place({ "C:0", 0 }, 0, 2, &out);
		CHECK(r == PlaceResult::kBlocked, "swap: covering two refused (%d)", (int)r);
		const auto r2 = p.Place({ "C:0", 0 }, 0, 1, &out);  // covers A only (rows 1-2)
		CHECK(r2 == PlaceResult::kSwapped && out.key == "A:0", "swap: picked up A (%d %s)", (int)r2, out.key.c_str());
		CHECK(p.IsFloating({ "A:0", 0 }), "swap: A in hand");
		CHECK(V(p, n).empty(), "swap: %s", V(p, n).c_str());
		CHECK(p.Place({ "A:0", 0 }, 3, 3) == PlaceResult::kPlaced, "swap: A down");
		CHECK(p.Place({ "A:0", 0 }, 4, 0) == PlaceResult::kOutOfBounds, "bounds");
		CHECK(V(p, n).empty(), "swap2: %s", V(p, n).c_str());
	}
	// 5. Settle: a held unit goes back to its last spot, or first fit, or overflow - never lost.
	{
		Pack              p(2, 2);
		std::vector<Need> n{ { "A:0", 1, 1, 4 } };
		p.Rebuild(n);
		p.Lift({ "A:0", 3 });
		p.Settle({ "A:0", 3 });
		CHECK(V(p, n).empty() && p.Overflow().empty(), "settle back: %s", V(p, n).c_str());
		p.Lift({ "A:0", 0 });
		UnitId out;
		p.Place({ "A:0", 0 }, 1, 1, &out);  // swap with whoever is at 1,1
		CHECK(p.Floating().size() == 1, "settle: one in hand");
		p.SettleAll();
		CHECK(V(p, n).empty() && p.Floating().empty() && p.Overflow().empty(), "settle all: %s", V(p, n).c_str());
	}
	// 6. A shape bigger than the pack is clamped, not lost.
	{
		Pack              p(3, 3);
		std::vector<Need> n{ { "Huge:0", 5, 9, 1 } };
		p.Rebuild(n);
		CHECK(V(p, n).empty() && p.Overflow().empty(), "clamp: %s", V(p, n).c_str());
	}
	// 7. Renumber: dropping unit 0 of 3 keeps the other two where they were.
	{
		Pack              p(13, 7);
		std::vector<Need> n{ { "Q:0", 1, 3, 3 } };
		p.Rebuild(n);
		std::map<int, std::pair<int, int>> before;
		for (auto& u : p.PlacedUnits()) {
			before[u.id.idx] = { u.x, u.y };
		}
		p.Renumber("Q:0", 0, 3);
		n[0].units = 2;
		p.Rebuild(n);
		std::map<int, std::pair<int, int>> after;
		for (auto& u : p.PlacedUnits()) {
			after[u.id.idx] = { u.x, u.y };
		}
		CHECK(after[0] == before[2] && after[1] == before[1], "renumber: (%d,%d) (%d,%d)", after[0].first, after[0].second, after[1].first,
			after[1].second);
		CHECK(V(p, n).empty(), "renumber: %s", V(p, n).c_str());
	}
	// 8. CanFit counts units waiting in hand / overflow first.
	{
		Pack              p(2, 1);
		std::vector<Need> n{ { "A:0", 1, 1, 2 } };
		p.Rebuild(n);
		p.Lift({ "A:0", 0 });
		CHECK(!p.CanFit(1, 1, 1), "canfit: held unit keeps its claim");
		p.Settle({ "A:0", 0 });
		CHECK(!p.CanFit(1, 1, 1), "canfit: still full");
	}
	// 9. Fuzz: random needs, rebuilds, lifts, places, settles, renumbers - G1..G3 must always hold.
	{
		std::mt19937 rng(12345);
		int          worst = 0;
		for (int run = 0; run < 400; ++run) {
			Pack              p(4 + rng() % 12, 3 + rng() % 7);
			std::vector<Need> n;
			const int         kinds = 1 + rng() % 12;
			for (int k = 0; k < kinds; ++k) {
				n.push_back({ "K" + std::to_string(k) + ":0", 1 + (int)(rng() % 3), 1 + (int)(rng() % 4), 1 + (int)(rng() % 5) });
			}
			p.Rebuild(n);
			for (int step = 0; step < 120; ++step) {
				const int op = rng() % 7;
				if (op == 0 && !n.empty()) {  // game count change
					auto& x = n[rng() % n.size()];
					const int before = x.units;
					const int after = (std::max)(0, before + (int)(rng() % 5) - 2);
					if (after == before - 1 && before > 0) {
						p.Renumber(x.key, rng() % before, before);
					}
					x.units = after;
					p.Rebuild(n);
				} else if (op == 1) {
					p.Rebuild(n);
				} else if (op == 2 && !p.PlacedUnits().empty()) {
					p.Lift(p.PlacedUnits()[rng() % p.PlacedUnits().size()].id);
				} else if (op == 3 && !p.Floating().empty()) {
					p.Place(p.Floating()[rng() % p.Floating().size()], rng() % (p.W() + 1) - 1, rng() % (p.H() + 1) - 1);
				} else if (op == 4 && !p.Floating().empty()) {
					p.Settle(p.Floating()[rng() % p.Floating().size()]);
				} else if (op == 5 && !p.Overflow().empty()) {
					p.Lift(p.Overflow()[rng() % p.Overflow().size()]);
				} else if (op == 6) {
					p.SettleAll();
				}
				const auto v = V(p, n);
				if (!v.empty()) {
					CHECK(false, "fuzz run %d step %d op %d: %s", run, step, op, v.c_str());
					run = 1 << 20;
					break;
				}
				worst = (std::max)(worst, (int)p.Overflow().size());
			}
		}
		CHECK(true, "fuzz done");
		std::printf("fuzz: 400 runs x 120 steps, largest overflow %d\n", worst);
	}
	// 10. Unit id round trip.
	{
		auto id = UnitId::Parse("0001397E:a1b2c3#12");
		CHECK(id && id->key == "0001397E:a1b2c3" && id->idx == 12, "parse");
		CHECK(!UnitId::Parse("nohash"), "parse reject");
	}

	std::printf("%d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
