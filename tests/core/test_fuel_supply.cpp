// Balance pass 6 (playtest 2026-12-22: "no fuel for the air wing"): steady fuel along the supply line,
// faster with the command rating, a share per supply depot, a 10:00 drop that grows by day, bigger cap.
#include "doctest.h"

#include "game.h"

using namespace dp;

namespace {

void run_clear(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
	}
}

CellPos depot_spot(const Game &g) {
	const CellPos cp = g.command_post_cell();
	for (int r = 5; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				const CellPos c{ cp.x + dx, cp.y + dy };
				if (g.can_place("supply_depot", c, 0).valid) {
					return c;
				}
			}
		}
	}
	return CellPos{ -1, -1 };
}

} // namespace

TEST_CASE("fuel supply: steady income at night, grows with the rating, full store loses it") {
	Game g;
	g.new_game(42);
	CHECK(g.fuel == doctest::Approx(START_FUEL));
	CHECK(g.fuel_cap() == doctest::Approx(BASE_FUEL_CAP));
	CHECK(g.fuel_per_min() == doctest::Approx(FUEL_LINE_PER_MIN));
	g.skip_to_night(); // no 10:00 helicopter in the window
	run_clear(g, 0.2f);
	REQUIRE(g.clock.is_night());
	g.fuel = 100.0f;
	run_clear(g, 60.0f);
	CHECK(g.fuel >= 100.0f + FUEL_LINE_PER_MIN - 1.0f);
	CHECK(g.fuel <= 100.0f + FUEL_LINE_PER_MIN + 1.0f);

	g.debug_add_kills(RATING_KILLS_PER_LEVEL * 4);
	REQUIRE(g.command_rating() == 4);
	CHECK(g.fuel_line_per_min() == doctest::Approx(FUEL_LINE_PER_MIN + 4.0f * FUEL_PER_RATING_PER_MIN));
	CHECK(g.fuel_per_min() == doctest::Approx(g.fuel_line_per_min()));

	g.fuel = g.fuel_cap();
	run_clear(g, 30.0f);
	CHECK(g.fuel == doctest::Approx(g.fuel_cap()));
}

TEST_CASE("fuel supply: each depot adds its share, max three") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	for (int i = 0; i < DEPOT_MAX; ++i) {
		const CellPos c = depot_spot(g);
		REQUIRE(c.x >= 0);
		REQUIRE(g.place("supply_depot", c, 0));
		CHECK(g.fuel_depots_per_min() == doctest::Approx(FUEL_DEPOT_PER_MIN * static_cast<float>(i + 1)));
	}
	CHECK(g.fuel_per_min() == doctest::Approx(FUEL_LINE_PER_MIN + FUEL_DEPOT_PER_MIN * DEPOT_MAX));
}

TEST_CASE("fuel supply: an empty stock waits for a restart batch, then the generators run again") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.place("generator", { cp.x - 3, cp.y + 4 }, 0));
	REQUIRE(g.place("mg_nest", { cp.x, cp.y + 6 }, 4)); // searchlight: demand at night
	g.skip_to_night();
	run_clear(g, 0.2f);
	REQUIRE(g.clock.is_night());
	g.fuel = 0.0f;
	run_clear(g, 1.0f);
	CHECK(g.generators_running() == 0);
	// 3 L/min: the first litres are held back, not burnt one by one.
	const float batch_s = FUEL_RESTART_L / FUEL_LINE_PER_MIN * 60.0f;
	run_clear(g, batch_s * 0.8f);
	CHECK(g.fuel == 0.0f);
	CHECK(g.generators_running() == 0);
	run_clear(g, batch_s * 0.2f + 1.0f);
	CHECK(g.fuel > 0.0f);
	CHECK(g.fuel <= FUEL_RESTART_L + 0.01f);
	CHECK(g.generators_running() == 1);
}

TEST_CASE("fuel supply: off with the test switch, and the unlimited option does not stop it") {
	Game g;
	g.new_game(42);
	g.skip_to_night();
	run_clear(g, 0.2f);
	g.set_supply_line(false);
	g.fuel = 100.0f;
	run_clear(g, 30.0f);
	CHECK(g.fuel == doctest::Approx(100.0f));
	g.set_supply_line(true);
	g.set_unlimited_points(true);
	run_clear(g, 30.0f);
	CHECK(g.fuel > 100.0f);
}

TEST_CASE("fuel supply: the 10:00 drop grows by day, capped, and the helicopter brings it") {
	Game g;
	g.new_game(42);
	CHECK(g.supply_fuel_today() == doctest::Approx(SUPPLY_FUEL));
	g.clock.day = 5;
	CHECK(g.supply_fuel_today() == doctest::Approx(SUPPLY_FUEL + 4.0f * SUPPLY_FUEL_PER_DAY));
	g.fuel = 0.0f;
	g.debug_supply_now();
	CHECK(g.fuel == doctest::Approx(SUPPLY_FUEL + 4.0f * SUPPLY_FUEL_PER_DAY));
	g.clock.day = 200;
	CHECK(g.supply_fuel_today() == doctest::Approx(SUPPLY_FUEL_MAX));
}
