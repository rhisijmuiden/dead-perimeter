#include "doctest.h"

#include "game.h"

using namespace dp;

namespace {

// A short wall line 16 cells (32 m) north of the command post, consumed so the step is clean.
Structure &damaged_wall(Game &g, float hp) {
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 2, cp.y - 16 }, { cp.x + 2, cp.y - 16 }) == 5);
	Structure &w = g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ cp.x, cp.y - 16 }))])];
	w.hp = hp;
	return w;
}

void run(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
}

} // namespace

TEST_CASE("repair: damaged wall heals at 10 HP/s and costs 5 materials per 100 HP when no zombie is near") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // counts materials exactly
	Structure &w = damaged_wall(g, 50.0f);
	const int m0 = g.materials;
	run(g, 2.0f);
	CHECK(g.repairing() == 1);
	CHECK(w.hp == doctest::Approx(70.0f).epsilon(0.05));
	run(g, 5.0f);
	CHECK(w.hp == doctest::Approx(100.0f));
	CHECK(g.repairing() == 0);
	CHECK(m0 - g.materials == 3); // 50 HP * 0.05 = 2.5, rounded up per cell
}

TEST_CASE("repair: stops while a zombie is within 15 m, and can be switched off") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // counts materials exactly
	Structure &w = damaged_wall(g, 50.0f);
	const CellPos cp = g.command_post_cell();
	const Vec2 c = cell_center(cp.x, cp.y - 20); // 8 m north of the wall
	const int z = g.horde.spawn(c.x, c.y, 0.0f, 1u); // speed 0: stays put
	run(g, 3.0f);
	CHECK(w.hp == doctest::Approx(50.0f));
	CHECK(g.repairing() == 0);
	g.horde.kill(z);
	run(g, 1.0f);
	CHECK(w.hp > 50.0f);

	g.set_auto_repair(false);
	const float hp = w.hp;
	run(g, 1.0f);
	CHECK(w.hp == doctest::Approx(hp));
	CHECK(g.repairing() == 0);
}

TEST_CASE("repair: stops when materials run out") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // counts materials exactly
	Structure &w = damaged_wall(g, 50.0f);
	g.materials = 0;
	run(g, 2.0f);
	CHECK(w.hp == doctest::Approx(50.0f));
	CHECK(g.repairing() == 0);
	g.materials = 1; // pays for 20 HP
	run(g, 4.0f);
	CHECK(g.materials == 0);
	CHECK(w.hp == doctest::Approx(70.0f).epsilon(0.01));
}

TEST_CASE("repair: destroyed cells (rubble) are not rebuilt, at most 4 cells at once") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // counts materials exactly
	const CellPos cp = g.command_post_cell();
	// Long line so the zombie below breaks through instead of walking around it.
	g.materials = 1000;
	REQUIRE(g.build_wall_line({ cp.x - 30, cp.y - 16 }, { cp.x + 30, cp.y - 16 }) == 61);
	for (int x = cp.x - 2; x <= cp.x + 2; ++x) {
		g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ x, cp.y - 16 }))])].hp = 20.0f;
	}
	run(g, 1.0f);
	CHECK(g.repairing() == REPAIR_CREW_SLOTS); // 6 survivors, no other jobs: a full crew of 4

	// Destroy one cell through the normal damage path (a zombie finishes it): it becomes rubble.
	const CellPos dead{ cp.x, cp.y - 16 };
	for (int x = cp.x - 2; x <= cp.x + 2; ++x) {
		Structure &w = g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ x, cp.y - 16 }))])];
		w.hp = x == dead.x ? 0.5f : w.max_hp;
	}
	const int mats = g.materials;
	g.materials = 0; // no repair while the zombie works
	g.rebuild_flow();
	const Vec2 c = cell_center(dead.x, dead.y - 1);
	const int z = g.horde.spawn(c.x, c.y, 1.0f, 2u);
	for (int i = 0; i < 30 * 10 && g.structure_at(dead) != nullptr; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.structure_at(dead) == nullptr);
	CHECK(g.rubble.size() == 1);
	g.horde.kill(z);
	g.materials = mats;
	run(g, 15.0f);
	CHECK(g.structure_at(dead) == nullptr);
	CHECK(g.rubble.size() == 1);
	CHECK(g.repairing() == 0);
}
