// Building levels (power-grid pass): windmills upgraded in place, one level at a time, each level
// behind its own research node, paid in materials.
#include "doctest.h"

#include <cstdlib>
#include <string>

#include "game.h"

using namespace dp;

namespace {

// A free 1-cell spot with margin, `n` cells apart from the last one, near the command post.
CellPos free_cell(const Game &g, int min_dist) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= 1 && ok; ++oy) {
					for (int ox = -1; ox <= 1 && ok; ++ox) {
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

} // namespace

TEST_CASE("levels: windmill goes up two levels, each behind research, paid in materials") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos c = free_cell(g, 6);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("windmill", c, 0));
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	CHECK(s->level == 0);
	CHECK(building_max_level(Kind::Windmill) == 2);
	CHECK(building_max_level(Kind::Wall) == 0);

	PlaceCheck r = g.can_upgrade_building(c);
	CHECK_FALSE(r.valid);
	CHECK(r.reason == "ERR_NOT_RESEARCHED");
	CHECK(r.required == "large_windmills");
	CHECK(r.cost == WINDMILL_LEVEL_COST[1]);
	CHECK_FALSE(g.upgrade_building(c));

	g.complete_research_now("large_windmills");
	g.materials = WINDMILL_LEVEL_COST[1] - 1;
	CHECK(g.can_upgrade_building(c).reason == "ERR_NO_MATERIALS");
	g.materials = 1000;
	const uint32_t ver = g.structures_version;
	const float hp_before = s->hp;
	REQUIRE(g.upgrade_building(c));
	CHECK(g.materials == 1000 - WINDMILL_LEVEL_COST[1]);
	CHECK(s->level == 1);
	CHECK(s->max_hp == doctest::Approx(WINDMILL_LEVEL_HP[1]));
	CHECK(s->hp == doctest::Approx(hp_before + WINDMILL_LEVEL_HP[1] - WINDMILL_LEVEL_HP[0]));
	CHECK(g.structures_version != ver);

	// Level 2 needs wind_turbines (which needs battery_banks too).
	r = g.can_upgrade_building(c);
	CHECK(r.reason == "ERR_NOT_RESEARCHED");
	CHECK(r.required == "wind_turbines");
	g.complete_research_now("wind_turbines");
	REQUIRE(g.upgrade_building(c));
	CHECK(s->level == 2);
	CHECK(g.can_upgrade_building(c).reason == "ERR_MAX_LEVEL");

	// Not a levelled building / off the map.
	CHECK(g.can_upgrade_building(g.command_post_cell()).reason == "ERR_NO_LEVELS");
	CHECK(g.can_upgrade_building({ -5, 3 }).reason == "ERR_OFF_MAP");
	CHECK(g.can_upgrade_building({ MAP_W, MAP_H }).reason == "ERR_OFF_MAP");
}

TEST_CASE("levels: a bigger windmill gives its level's share of the wind, noise per level") {
	Game g;
	g.new_game(7);
	g.materials = 1000;
	const CellPos a = free_cell(g, 6);
	REQUIRE(g.place("windmill", a, 0));
	const CellPos b{ a.x + 2, a.y };
	REQUIRE(g.cell_buildable(b));
	REQUIRE(g.place("windmill", b, 0));
	g.complete_research_now("large_windmills");
	g.complete_research_now("wind_turbines");
	REQUIRE(g.upgrade_building(b));
	REQUIRE(g.upgrade_building(b));
	// Step until there is wind (the wind drifts; it is rarely calm for long).
	for (int i = 0; i < 30 * 600 && g.structure_at(a)->production <= 0.01f; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
	}
	const float pa = g.structure_at(a)->production, pb = g.structure_at(b)->production;
	REQUIRE(pa > 0.01f);
	CHECK(pb == doctest::Approx(pa * WINDMILL_LEVEL_KW[2] / WINDMILL_LEVEL_KW[0]));
	CHECK(g.wind_generated_kw() == doctest::Approx(pa + pb));
	float wind = 0.0f;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		wind += std::string(n.kind) == "windmill" ? n.amount : 0.0f;
	}
	CHECK(wind == doctest::Approx(WINDMILL_LEVEL_NOISE[0] + WINDMILL_LEVEL_NOISE[2]));
}

TEST_CASE("levels: upgrade all raises every windmill one level, lowest first, while materials last") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	CellPos cells[3];
	cells[0] = free_cell(g, 6);
	REQUIRE(cells[0].x >= 0);
	for (int i = 1; i < 3; ++i) {
		cells[i] = { cells[0].x + 2 * i, cells[0].y };
		REQUIRE(g.cell_buildable(cells[i]));
	}
	for (const CellPos &c : cells) {
		REQUIRE(g.place("windmill", c, 0));
	}
	// Nothing researched: nothing to do.
	Game::LevelPreview p = g.preview_upgrade_all(Kind::Windmill);
	CHECK(p.upgradable == 0);
	CHECK(g.upgrade_all_buildings(Kind::Windmill) == 0);

	g.complete_research_now("large_windmills");
	g.materials = 2 * WINDMILL_LEVEL_COST[1] + 10; // enough for two of the three
	p = g.preview_upgrade_all(Kind::Windmill);
	CHECK(p.upgradable == 3);
	CHECK(p.upgradable_cost == 3 * WINDMILL_LEVEL_COST[1]);
	CHECK(p.count == 2);
	CHECK(p.cost == 2 * WINDMILL_LEVEL_COST[1]);
	CHECK(g.upgrade_all_buildings(Kind::Windmill) == 2);
	CHECK(g.materials == 10);
	int at1 = 0;
	for (const CellPos &c : cells) {
		at1 += g.structure_at(c)->level == 1 ? 1 : 0;
	}
	CHECK(at1 == 2);

	// With turbines researched, the level-0 mill goes to 1 and the level-1 mills to 2: one step each.
	g.complete_research_now("wind_turbines");
	g.materials = 5000;
	CHECK(g.upgrade_all_buildings(Kind::Windmill) == 3);
	int at2 = 0;
	for (const CellPos &c : cells) {
		at2 += g.structure_at(c)->level == 2 ? 1 : 0;
	}
	CHECK(at2 == 2);
	CHECK(g.upgrade_all_buildings(Kind::Wall) == 0);
	CHECK(g.upgrade_all_buildings(Kind::None) == 0);
}

TEST_CASE("levels: pole -> power pylon -> HV pylon spans further and rebuilds the grid") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos p = free_cell(g, 8);
	REQUIRE(g.place("pole", p, 0));
	const Structure *s = g.structure_at(p);
	REQUIRE(s);
	CHECK(g.can_upgrade_building(p).required == "power_pylons");
	g.complete_research_now("power_pylons");
	REQUIRE(g.upgrade_building(p));
	CHECK(s->level == 1);
	CHECK(s->max_hp == doctest::Approx(POLE_LEVEL_HP[1]));
	CHECK(g.can_upgrade_building(p).required == "hv_lines");
	g.complete_research_now("hv_lines");
	REQUIRE(g.upgrade_building(p));
	CHECK(s->level == 2);
	// The next step rebuilds the power nodes with the pylon's reach.
	g.step(1.0f / 30.0f);
	bool found = false;
	for (size_t k = 0; k < g.power_nodes.size(); ++k) {
		if (g.power_node_struct[k] < 0) {
			continue; // the coal plant or a pylon of the old line
		}
		if (g.structures[static_cast<size_t>(g.power_node_struct[k])].x == p.x && g.structures[static_cast<size_t>(g.power_node_struct[k])].y == p.y) {
			found = true;
			CHECK(g.power_nodes[k].reach == doctest::Approx(POLE_LEVEL_REACH[2]));
			CHECK(g.power_nodes[k].feed == doctest::Approx(POLE_LEVEL_FEED[2]));
		}
	}
	CHECK(found);
}

TEST_CASE("levels: radar tower range, sweep and power by level") {
	Game g;
	g.new_game(42);
	g.materials = 2000;
	g.complete_research_now("radar");
	g.complete_research_now("radar_range");
	CellPos c = g.command_post_cell();
	bool placed = false;
	for (int r = 6; r < 30 && !placed; ++r) {
		for (int d = -r; d <= r && !placed; ++d) {
			const CellPos p{ c.x + d, c.y - r };
			if (g.can_place("radar_tower", p, 0).valid) {
				placed = g.place("radar_tower", p, 0);
				c = p;
			}
		}
	}
	REQUIRE(placed);
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	CHECK(g.radar_range(*s) == doctest::Approx(RADAR_RANGE * RADAR_RANGE_MULT));
	CHECK(g.can_upgrade_building(c).required == "heavy_radar");
	g.complete_research_now("heavy_radar");
	REQUIRE(g.upgrade_building(c));
	CHECK(g.radar_range(*s) == doctest::Approx(RADAR_RANGE * RADAR_RANGE_MULT * RADAR_LEVEL_RANGE[1]));
	g.complete_research_now("phased_array");
	REQUIRE(g.upgrade_building(c));
	CHECK(s->level == 2);
	CHECK(g.radar_range(*s) == doctest::Approx(RADAR_RANGE * RADAR_RANGE_MULT * 2.2f));
	CHECK(s->max_hp == doctest::Approx(RADAR_LEVEL_HP[2]));
	// Its sweep time drives the dish: one full turn in RADAR_LEVEL_SWEEP_S[2] when powered.
	CHECK(RADAR_LEVEL_SWEEP_S[2] < RADAR_LEVEL_SWEEP_S[0]);
}

TEST_CASE("levels: tent -> large tent -> prefab hut adds beds") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	CellPos c = g.command_post_cell();
	bool placed = false;
	for (int r = 5; r < 30 && !placed; ++r) {
		for (int d = -r; d <= r && !placed; ++d) {
			const CellPos p{ c.x + d, c.y + r };
			if (g.can_place("tent", p, 0).valid) {
				placed = g.place("tent", p, 0);
				c = p;
			}
		}
	}
	REQUIRE(placed);
	const int before = g.housing();
	CHECK(g.housing_parts().tents == TENT_LEVEL_BEDS[0]);
	CHECK(g.can_upgrade_building(c).required == "large_tents");
	g.complete_research_now("large_tents");
	REQUIRE(g.upgrade_building(c));
	CHECK(g.housing() == before + TENT_LEVEL_BEDS[1] - TENT_LEVEL_BEDS[0]);
	g.complete_research_now("prefab_huts");
	REQUIRE(g.upgrade_building(c));
	const Game::HousingParts h = g.housing_parts();
	CHECK(h.tents == TENT_LEVEL_BEDS[2]);
	CHECK(h.tent_count == 1);
	CHECK(g.housing() == before + TENT_LEVEL_BEDS[2] - TENT_LEVEL_BEDS[0]);
	// Survivors move in on the next step (jobs and beds are re-assigned).
	g.step(1.0f / 30.0f);
	int home_here = 0;
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	for (const Survivor &sv : g.survivors) {
		home_here += sv.home == si ? 1 : 0;
	}
	CHECK(home_here <= TENT_LEVEL_BEDS[2]);
	CHECK(home_here > 0);
}
