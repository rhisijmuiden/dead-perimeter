#include "doctest.h"

#include "game.h"
#include "terrain.h"

using namespace dp;

TEST_CASE("terrain generation is deterministic per seed") {
	TerrainMap a, b, c;
	generate_terrain(a, 1234);
	generate_terrain(b, 1234);
	generate_terrain(c, 99);
	CHECK(a.cells == b.cells);
	CHECK(a.corner_h == b.corner_h);
	CHECK(a.trees.size() == b.trees.size());
	CHECK(a.houses.size() == b.houses.size());
	CHECK(a.cells != c.cells);
	int water = 0, forest = 0, road = 0;
	for (Terrain t : a.cells) {
		water += t == Terrain::Water ? 1 : 0;
		forest += t == Terrain::Forest ? 1 : 0;
		road += t == Terrain::Road ? 1 : 0;
	}
	CHECK(water > 200);
	CHECK(forest > 1000);
	CHECK(road > 300);
}

TEST_CASE("game: build ring, night horde attacks walls and the MG kills") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // runs out of the old 600 start materials on purpose
	g.materials = 600;
	const CellPos cp = g.command_post_cell();
	CHECK(g.structure_at(cp)->kind == Kind::CommandPost);
	const int x0 = cp.x - 6, x1 = cp.x + 7, y0 = cp.y - 6, y1 = cp.y + 7;
	int built = 0;
	built += g.build_wall_line({ x0, y0 }, { x1, y0 });
	built += g.build_wall_line({ x1, y0 }, { x1, y1 });
	built += g.build_wall_line({ x1, y1 }, { x0, y1 });
	built += g.build_wall_line({ x0, y1 }, { x0, y0 });
	CHECK(built == 52);
	CHECK(g.place("gate", { cp.x, y0 }, 0));
	CHECK(g.can_place("gate", { cp.x + 3, cp.y + 3 }, 0).reason == "ERR_GATE_NEEDS_WALL");
	CHECK(g.place("generator", { cp.x - 2, cp.y + 3 }, 0));
	CHECK(g.place("pole", { cp.x + 2, cp.y + 2 }, 0));
	CHECK(g.place("mg_nest", { cp.x, cp.y + 4 }, 4));
	CHECK(g.place("mg_nest", { cp.x - 4, cp.y }, 6));
	CHECK(g.place("mg_nest", { cp.x + 4, cp.y }, 2));
	CHECK(g.can_place("mg_nest", { cp.x, cp.y - 4 }, 0).reason == "ERR_NO_MATERIALS");
	const int mats = g.materials;
	CHECK(mats < START_MATERIALS);
	g.skip_to_night();
	g.step(0.1f);
	CHECK(g.clock.is_night());
	// The night horde is released in groups over HORDE_RELEASE_SPREAD seconds.
	CHECK(g.horde.alive_count >= 1);
	CHECK(g.horde.alive_count + g.pending_horde() >= 8);
	for (int i = 0; i < 120 * 10 && !g.game_over; ++i) {
		g.step(0.1f);
	}
	CHECK(g.structure_at({ cp.x + 4, cp.y })->powered);
	CHECK(g.zombies_killed > 0);
	CHECK(g.ammo < START_AMMO);
	CHECK(g.noise.level > 0.0f);
}
