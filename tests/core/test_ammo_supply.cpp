// Balance pass 4 (playtest 2026-12-16: "ammo is gone by night 5"): steady ammo along the supply line,
// faster with the command rating, a share per supply depot, a 10:00 drop that grows by day, bigger cap.
#include "doctest.h"

#include "game.h"

using namespace dp;

namespace {

void run_clear(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
	}
}

} // namespace

TEST_CASE("ammo supply: steady income at night, grows with the rating, full store loses it") {
	Game g;
	g.new_game(42);
	CHECK(g.ammo == START_AMMO);
	CHECK(g.ammo_cap() == BASE_AMMO_CAP);
	CHECK(g.ammo_per_min() == doctest::Approx(AMMO_LINE_PER_MIN));
	g.skip_to_night(); // no 10:00 helicopter in the window
	run_clear(g, 0.2f);
	REQUIRE(g.clock.is_night());
	g.ammo = 0;
	run_clear(g, 60.0f);
	CHECK(g.ammo >= static_cast<int>(AMMO_LINE_PER_MIN) - 1);
	CHECK(g.ammo <= static_cast<int>(AMMO_LINE_PER_MIN) + 1);

	g.debug_add_kills(RATING_KILLS_PER_LEVEL * 5);
	REQUIRE(g.command_rating() == 5);
	CHECK(g.ammo_per_min() == doctest::Approx(AMMO_LINE_PER_MIN + 5.0f * AMMO_PER_RATING_PER_MIN));

	g.ammo = g.ammo_cap();
	run_clear(g, 30.0f);
	CHECK(g.ammo == g.ammo_cap());
}

TEST_CASE("ammo supply: off with the test switch, and the unlimited option does not stop it") {
	Game g;
	g.new_game(42);
	g.skip_to_night();
	run_clear(g, 0.2f);
	g.set_supply_line(false);
	g.ammo = 100;
	run_clear(g, 30.0f);
	CHECK(g.ammo == 100);
	g.set_supply_line(true);
	g.set_unlimited_points(true);
	run_clear(g, 30.0f);
	CHECK(g.ammo > 100);
}

TEST_CASE("ammo supply: the 10:00 drop grows by day, capped") {
	Game g;
	g.new_game(42);
	CHECK(g.supply_ammo_today() == SUPPLY_AMMO);
	g.clock.day = 5;
	CHECK(g.supply_ammo_today() == SUPPLY_AMMO + 4 * SUPPLY_AMMO_PER_DAY);
	g.clock.day = 200;
	CHECK(g.supply_ammo_today() == SUPPLY_AMMO_MAX);
}
