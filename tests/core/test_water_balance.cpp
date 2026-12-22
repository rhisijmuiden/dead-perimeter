// Balance pass 8: water (docs/ARCHITECTURE.md "Balance pass 8: water"). An electric water pump stops
// (no water, no power) while the water store is full and starts again below WATER_PUMP_RESTART.
#include "doctest.h"

#include <cstdlib>

#include "game.h"

using namespace dp;

namespace {

void run_safe(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
	}
	REQUIRE_FALSE(g.game_over);
}

CellPos free_spot(const Game &g, int w, int h, int min_dist) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= h && ok; ++oy) {
					for (int ox = -1; ox <= w && ok; ++ox) {
						ok = g.cell_buildable({ c.x + ox, c.y + oy });
					}
				}
				if (ok) {
					return c;
				}
			}
		}
	}
	return CellPos{ -1, -1 };
}

// A generator and a staffed electric water pump on one grid (no other consumers).
CellPos pump_rig(Game &g) {
	g.materials = 100000;
	g.complete_research_now("groundwater_pumps");
	const CellPos c = free_spot(g, 6, 4, 6);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("generator", { c.x + 1, c.y + 1 }, 0));
	const CellPos pump{ c.x + 4, c.y + 1 };
	REQUIRE(g.place("water_pump", pump, 0));
	g.events.clear();
	return pump;
}

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	return *s;
}

} // namespace

TEST_CASE("water balance: a full store stops the electric pump and its power draw, it restarts below 90 %") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos pump = pump_rig(g);
	g.water = 10.0f;
	run_safe(g, 5.0f);
	REQUIRE(at(g, pump).jobs_filled > 0);
	CHECK_FALSE(g.water_pumps_idle());
	CHECK(at(g, pump).production == doctest::Approx(WATER_PUMP_WATER_H));
	CHECK(g.power_demand() >= WATER_PUMP_KW - 1e-3f);

	// Full store: the pump stops pumping and draws nothing.
	g.water = g.water_cap();
	run_safe(g, 2.0f);
	CHECK(g.water_pumps_idle());
	CHECK(at(g, pump).production == doctest::Approx(0.0f));
	CHECK(g.power_demand() < WATER_PUMP_KW - 1e-3f);

	// Just under the cap (people drink) it stays off: hysteresis down to WATER_PUMP_RESTART.
	g.water = g.water_cap() * 0.95f;
	run_safe(g, 2.0f);
	CHECK(g.water_pumps_idle());

	// Below 90 % it pumps again.
	g.water = g.water_cap() * (WATER_PUMP_RESTART - 0.05f);
	run_safe(g, 2.0f);
	CHECK_FALSE(g.water_pumps_idle());
	CHECK(at(g, pump).production == doctest::Approx(WATER_PUMP_WATER_H));
}

TEST_CASE("water balance: hand pumps keep carrying with a full store") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 100000;
	const CellPos c = free_spot(g, 2, 2, 6);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("hand_pump", c, 0));
	g.water = g.water_cap();
	run_safe(g, 5.0f);
	REQUIRE(at(g, c).jobs_filled > 0);
	CHECK(at(g, c).production > 0.0f);
	CHECK(g.water <= g.water_cap() + 1e-3f);
}
