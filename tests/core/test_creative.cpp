// Creative mode (docs/ARCHITECTURE.md "Creative mode").
#include "doctest.h"

#include "game.h"

using namespace dp;

namespace {

void run(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f) && !g.game_over; ++i) {
		g.step(1.0f / 30.0f);
	}
}

} // namespace

TEST_CASE("creative: everything researched, stocks stay full, beds for a squad; a new game ends it") {
	Game g;
	g.new_game(42);
	const size_t ev = g.events.size();
	g.set_creative(true);
	CHECK(g.events.size() == ev);
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		CHECK(g.research_done(i));
	}
	CHECK(g.unlimited_points());
	g.ammo = 0;
	g.fuel = g.food = g.water = 0.0f;
	g.materials = 0;
	run(g, 0.1f);
	CHECK(g.ammo == g.ammo_cap());
	CHECK(g.fuel == doctest::Approx(g.fuel_cap()).epsilon(0.01));
	CHECK(g.food == doctest::Approx(g.food_cap()).epsilon(0.01));
	CHECK(g.water == doctest::Approx(g.water_cap()).epsilon(0.01));
	CHECK(g.materials == UNLIMITED_MATERIALS);
	CHECK(g.free_beds() > 500);
	g.new_game(42);
	CHECK_FALSE(g.creative());
	CHECK(g.hordes_on());
	CHECK_FALSE(g.research_done(Research::OutpostKit));
	CHECK(g.free_beds() < 50);
}

TEST_CASE("creative: people turn up for every job, up to a limit") {
	Game g;
	g.new_game(42);
	g.set_creative(true);
	const CellPos cp = g.command_post_cell();
	int nests = 0;
	for (int r = 8; r < 20 && nests < 20; r += 3) {
		for (int x = -18; x <= 18 && nests < 20; x += 3) {
			nests += g.place("mg_nest", CellPos{ cp.x + x, cp.y - r }, 0) ? 1 : 0;
		}
	}
	REQUIRE(nests == 20);
	run(g, 0.2f);
	for (const Structure &s : g.structures) {
		if (s.alive() && s.kind == Kind::MgNest) {
			CHECK(s.jobs_filled == g.jobs_of(s));
		}
	}
	CHECK(static_cast<int>(g.survivors.size()) >= nests);
	CHECK(static_cast<int>(g.survivors.size()) <= CREATIVE_PEOPLE_MAX);
}

TEST_CASE("creative: no hordes until switched on, day and night skip") {
	Game g;
	g.new_game(42);
	g.set_creative(true);
	CHECK(g.next_horde_estimate() == 0);
	run(g, 1.0f);
	g.skip_to_day(); // it is day: nothing happens
	CHECK(g.clock.day == 1);
	g.skip_to_night();
	run(g, 3.0f);
	REQUIRE(g.clock.is_night());
	CHECK(g.horde.alive_count == 0);
	CHECK(g.pending_horde() == 0);
	g.skip_to_day();
	run(g, 1.0f);
	CHECK_FALSE(g.clock.is_night());
	CHECK(g.clock.day == 2);
	g.set_creative_hordes(true);
	CHECK(g.next_horde_estimate() > 0);
	g.skip_to_night();
	run(g, 1.0f);
	CHECK(g.horde.alive_count + g.pending_horde() > 0);
}

TEST_CASE("creative: a horde on order, capped, and gone again without a trace") {
	Game g;
	g.new_game(42);
	CHECK(g.creative_horde(100) == 0); // only in Creative
	CHECK(g.creative_clear_dead() == 0);
	g.set_creative(true);
	CHECK(g.creative_horde(0) == 0);
	CHECK(g.creative_horde(-5) == 0);
	CHECK(g.creative_horde(500) == 500);
	run(g, 2.0f);
	CHECK(g.horde.alive_count > 0);
	CHECK(g.horde.alive_count + g.pending_horde() == 500);
	CHECK(g.creative_horde(1 << 30) == CREATIVE_HORDE_MAX - 500);
	CHECK(g.creative_horde(1) == 0);
	const int killed = g.zombies_killed;
	CHECK(g.creative_clear_dead() == CREATIVE_HORDE_MAX);
	CHECK(g.horde.alive_count == 0);
	CHECK(g.pending_horde() == 0);
	run(g, 2.0f);
	CHECK(g.horde.alive_count == 0);
	CHECK(g.zombies_killed == killed);
	CHECK(g.body_count() == 0);
}

TEST_CASE("creative: the command post cannot fall") {
	Game g;
	g.new_game(42);
	g.set_creative(true);
	const CellPos cp = g.command_post_cell();
	const int idx = g.struct_at[static_cast<size_t>(cp.y * g.terrain.w + cp.x)];
	REQUIRE(idx >= 0);
	g.damage_structure(idx, 1e6f);
	CHECK_FALSE(g.game_over);
	CHECK(g.structures[static_cast<size_t>(idx)].hp == g.structures[static_cast<size_t>(idx)].max_hp);
	g.set_creative(false);
	g.damage_structure(idx, 1e6f);
	CHECK(g.game_over);
}
