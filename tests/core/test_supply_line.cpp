// Balance pass 1 (playtest 2026-12-15): steady materials income from High Command's supply line,
// command rating (nights held, no breach, kills) and supply depots.
#include "doctest.h"

#include <vector>

#include "game.h"

using namespace dp;

namespace {

void run_clear(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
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

TEST_CASE("supply line: start stock and cap, steady income day and night") {
	Game g;
	g.new_game(42);
	CHECK(g.materials == START_MATERIALS);
	CHECK(g.materials_cap() == BASE_MATERIALS_CAP);
	CHECK(g.command_rating() == 0);
	CHECK(g.materials_per_min() == doctest::Approx(SUPPLY_LINE_PER_MIN));

	g.materials = 0;
	run_clear(g, 60.0f); // one minute at x1, by day
	CHECK(g.materials >= static_cast<int>(SUPPLY_LINE_PER_MIN) - 1);
	CHECK(g.materials <= static_cast<int>(SUPPLY_LINE_PER_MIN) + 1);

	g.skip_to_night();
	run_clear(g, 0.2f); // over the dusk boundary
	REQUIRE(g.clock.is_night());
	g.materials = 0;
	run_clear(g, 30.0f);
	CHECK(g.materials >= static_cast<int>(SUPPLY_LINE_PER_MIN / 2.0f) - 1); // still coming in at night
}

TEST_CASE("supply line: a full store loses the delivery, no hidden backlog") {
	Game g;
	g.new_game(7);
	g.materials = g.materials_cap();
	run_clear(g, 60.0f);
	CHECK(g.materials == g.materials_cap());
	g.materials -= 10;
	run_clear(g, 1.0f); // ~1 material a second: no stored-up flood after being full
	CHECK(g.materials <= g.materials_cap() - 8);
}

TEST_CASE("supply line: rating rises at dawn and with kills, capped") {
	Game g;
	g.new_game(42);
	g.walls_breached = 0;
	g.skip_to_night();
	run_clear(g, 0.2f);
	REQUIRE(g.clock.is_night());
	g.clock.minutes = DAY_START_MIN - 0.01f; // just before dawn
	g.walls_breached = 0;
	g.events.clear();
	g.step(0.1f);
	CHECK(g.command_rating() == 2); // night held + no breach
	int ups = 0;
	for (const GameEvent &e : g.events) {
		ups += e.type == GameEvent::SupplyRatingUp ? 1 : 0;
	}
	CHECK(ups == 2);
	CHECK(g.materials_per_min() == doctest::Approx(SUPPLY_LINE_PER_MIN + 2.0f * RATING_PER_LEVEL_PER_MIN));

	g.debug_add_kills(RATING_KILLS_PER_LEVEL * 2 + 10);
	CHECK(g.command_rating() == 4);
	CHECK(g.rating_kills() == 10);
	g.debug_add_kills(RATING_KILLS_PER_LEVEL * 100);
	CHECK(g.command_rating() == RATING_MAX);
}

TEST_CASE("supply line: depots add income, max three, demolish refunds and stops it") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	std::vector<CellPos> cells;
	for (int i = 0; i < DEPOT_MAX; ++i) {
		const CellPos c = depot_spot(g);
		REQUIRE(c.x >= 0);
		REQUIRE(g.place("supply_depot", c, 0));
		cells.push_back(c);
	}
	CHECK(g.supply_depots() == DEPOT_MAX);
	CHECK(g.materials_per_min() == doctest::Approx(SUPPLY_LINE_PER_MIN + DEPOT_PER_MIN * DEPOT_MAX));
	const CellPos extra = depot_spot(g);
	if (extra.x >= 0) {
		CHECK(g.can_place("supply_depot", extra, 0).reason == "ERR_LIMIT_REACHED");
	}
	CHECK_FALSE(g.can_place("supply_depot", g.command_post_cell(), 0).valid);
	REQUIRE(g.demolish(cells[0]));
	CHECK(g.supply_depots() == DEPOT_MAX - 1);
}

TEST_CASE("supply line: unlimited test option is untouched") {
	Game g;
	g.new_game(42);
	g.set_unlimited_points(true);
	run_clear(g, 2.0f);
	CHECK(g.materials == UNLIMITED_MATERIALS);
}
