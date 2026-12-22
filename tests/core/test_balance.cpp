// Gameplay rules from docs/ARCHITECTURE.md "Contract changes" (prototype balance pass).
#include "doctest.h"

#include <cmath>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

int find_kind(const Game &g, Kind k) {
	for (size_t i = 0; i < g.structures.size(); ++i) {
		if (g.structures[i].kind == k) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

bool has_event(const Game &g, GameEvent::Type t, Kind k = Kind::None) {
	for (const GameEvent &e : g.events) {
		if (e.type == t && (k == Kind::None || e.kind == k)) {
			return true;
		}
	}
	return false;
}

// The smoke-test base: 14x14 ring, gate, generator, pole, MG nests north and south-east.
void smoke_base(Game &g) {
	const CellPos cp = g.command_post_cell();
	const int x0 = cp.x - 6, x1 = cp.x + 7, y0 = cp.y - 6, y1 = cp.y + 7;
	g.build_wall_line({ x0, y0 }, { x1, y0 });
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	g.place("gate", { cp.x, y0 }, 0);
	g.place("generator", { cp.x - 2, cp.y + 3 }, 0);
	g.place("pole", { cp.x + 2, cp.y - 1 }, 0);
	g.place("mg_nest", { cp.x, cp.y - 4 }, 0);
	g.place("mg_nest", { cp.x + 4, cp.y + 4 }, 3);
}

} // namespace

TEST_CASE("balance: losing the generator is not game over, losing the command post is") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.place("generator", { cp.x + 5, cp.y }, 0));
	const int gen = find_kind(g, Kind::Generator);
	const Vec2 gc = cell_center(cp.x + 5, cp.y);
	// Zombies right next to the generator (east side), nothing else around.
	for (int i = 0; i < 6; ++i) {
		g.horde.spawn(gc.x + CELL, gc.y + static_cast<float>(i % 3 - 1) * 0.3f, 1.0f, static_cast<uint32_t>(i));
	}
	bool gen_lost = false;
	for (int i = 0; i < 30 * 60 && !g.game_over && !gen_lost; ++i) {
		g.step(1.0f / 30.0f);
		gen_lost = has_event(g, GameEvent::StructureDestroyed, Kind::Generator);
		g.events.clear();
	}
	CHECK(gen_lost);
	CHECK_FALSE(g.game_over);
	CHECK_FALSE(g.structures[static_cast<size_t>(gen)].alive());

	// Now they go for the command post; destroying it ends the game.
	bool over = false;
	std::string key;
	for (int i = 0; i < 30 * 400 && !over; ++i) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			if (e.type == GameEvent::GameOver) {
				over = true;
				key = e.key;
			}
		}
		g.events.clear();
	}
	CHECK(over);
	CHECK(g.game_over);
	CHECK(key == "GAME_OVER_COMMAND_POST_LOST");
}

TEST_CASE("balance: one zombie takes a tier-1 wall down at 1.5 HP/s") {
	CHECK(kind_info(Kind::Wall).hp == doctest::Approx(100.0f));
	CHECK(ZOMBIE_ATTACK_DPS == doctest::Approx(1.5f));
	CHECK(MG_HIT_CHANCE == doctest::Approx(0.25f));
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	const int x0 = cp.x - 6, x1 = cp.x + 7, y0 = cp.y - 6, y1 = cp.y + 7;
	REQUIRE(g.build_wall_line({ x0, y0 }, { x1, y0 }) == 14);
	g.materials = 1000;
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	auto wall_hp = [&]() {
		float hp = 0.0f;
		for (const Structure &s : g.structures) {
			hp += s.kind == Kind::Wall ? s.hp : 0.0f;
		}
		return hp;
	};
	const float hp0 = wall_hp();
	const Vec2 c = cell_center(cp.x, y0 - 3);
	g.horde.spawn(c.x, c.y, 1.0f, 1u); // 6 m north of the ring: a few seconds to reach it
	for (int i = 0; i < 30 * 40; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	const float lost = hp0 - wall_hp();
	CHECK(lost > 1.5f * 30.0f);
	CHECK(lost <= 1.5f * 40.0f + 1e-2f);
	CHECK(g.walls_breached == 0); // 100 HP takes > 60 s for one zombie
}

TEST_CASE("balance: the night horde comes in groups from several sides over ~60-90 s") {
	Game g;
	g.new_game(4);
	for (Structure &s : g.structures) {
		if (s.kind == Kind::CommandPost) {
			s.hp = s.max_hp = 1e9f; // survive so we can watch the whole night
		}
	}
	g.noise.level = 30.0f;
	g.clock.day = 2;
	g.skip_to_night();
	g.step(1.0f / 30.0f);
	const int total = g.horde.alive_count + g.pending_horde();
	CHECK(total == horde_size(30.0f, 2));
	CHECK(g.pending_horde() > 0); // not everything at once
	const CellPos cp = g.command_post_cell();
	const Vec2 c = cell_center(cp.x, cp.y);
	std::vector<char> seen(4096, 0);
	std::vector<float> arrive;
	float t = 0.0f;
	while (g.clock.is_night()) {
		g.step(1.0f / 30.0f);
		t += 1.0f / 30.0f;
		for (size_t i = 0; i < g.horde.capacity() && i < seen.size(); ++i) {
			if (g.horde.alive[i] && !seen[i]) {
				const float dx = g.horde.x[i] - c.x, dy = g.horde.y[i] - c.y;
				if (dx * dx + dy * dy < 30.0f * 30.0f) {
					seen[i] = 1;
					arrive.push_back(t);
				}
			}
		}
		g.events.clear();
	}
	CHECK(g.pending_horde() == 0);
	REQUIRE(static_cast<int>(arrive.size()) == total);
	const float window = arrive.back() - arrive.front();
	CHECK(window > 45.0f);
	CHECK(window < 150.0f);
}

TEST_CASE("balance: two MG nests do not wipe out the night-2 horde in seconds") {
	Game g;
	// Balance pass 3: the 384 map moved seed 1234's base next to a river bend where the horde comes
	// in single file and never reaches the wall; seed 42 is an open approach (as 1234 was on 256).
	g.new_game(42);
	smoke_base(g);
	for (Structure &s : g.structures) {
		if (s.kind == Kind::CommandPost) {
			s.hp = s.max_hp = 1e9f;
		}
	}
	g.noise.level = 30.0f;
	g.clock.day = 2;
	g.skip_to_night();
	g.step(1.0f / 30.0f);
	const int total = g.horde.alive_count + g.pending_horde();
	REQUIRE(total > 40);
	float first_kill = -1.0f, t = 0.0f;
	bool wiped_fast = false;
	bool wall_damage = false;
	while (g.clock.is_night() && !g.game_over) {
		g.step(1.0f / 30.0f);
		t += 1.0f / 30.0f;
		if (first_kill < 0.0f && g.zombies_killed > 0) {
			first_kill = t;
		}
		if (first_kill >= 0.0f && t < first_kill + 12.0f && g.horde.alive_count == 0 && g.pending_horde() == 0) {
			wiped_fast = true;
		}
		wall_damage = wall_damage || g.walls_breached > 0 || has_event(g, GameEvent::WallBreached);
		g.events.clear();
	}
	for (const Structure &s : g.structures) {
		wall_damage = wall_damage || (s.kind == Kind::Wall && s.hp < s.max_hp);
	}
	CHECK(first_kill >= 0.0f);
	CHECK_FALSE(wiped_fast);
	CHECK(wall_damage);
}

TEST_CASE("flow field: wall damage only triggers a rebuild when the HP band changes") {
	CHECK(Game::hp_band(100.0f, 100.0f) == 4);
	CHECK(Game::hp_band(76.0f, 100.0f) == 4);
	CHECK(Game::hp_band(75.0f, 100.0f) == 3);
	CHECK(Game::hp_band(0.5f, 100.0f) == 1);
	CHECK(Game::hp_band(0.0f, 100.0f) == 0);
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 3, cp.y - 8 }, { cp.x + 3, cp.y - 8 }) == 7);
	g.step(1.0f / 30.0f); // consume the structure change
	const uint32_t r0 = g.flow_rebuilds;
	Structure &w = g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ cp.x, cp.y - 8 }))])];
	w.hp = 90.0f; // still band 4: direct edits like small hits do not dirty anything
	for (int i = 0; i < 30 * 5; ++i) {
		g.step(1.0f / 30.0f);
	}
	CHECK(g.flow_rebuilds == r0);
}

TEST_CASE("power: fuel burn is shared, one generator still burns 4 L/h under demand") {
	auto burn = [](int generators) {
		Game g;
		g.new_game(42);
		g.set_supply_line(false); // exact litres (balance pass 6: fuel flows in steadily)
		const CellPos cp = g.command_post_cell();
		for (int i = 0; i < generators; ++i) {
			REQUIRE(g.place("generator", { cp.x - 3 + i, cp.y + 4 }, 0));
		}
		REQUIRE(g.place("mg_nest", { cp.x, cp.y + 6 }, 4)); // searchlight 2 kW at night
		g.skip_to_night();
		g.step(1.0f / 30.0f);
		const float f0 = g.fuel;
		for (int i = 0; i < 30 * 24; ++i) { // 24 s real = 1 in-game hour at night
			g.step(1.0f / 30.0f);
			g.events.clear();
		}
		CHECK(g.power_demand() == doctest::Approx(SEARCHLIGHT_KW));
		CHECK(g.power_produced() == doctest::Approx(GENERATOR_KW * static_cast<float>(generators))); // capacity online
		return f0 - g.fuel;
	};
	CHECK(burn(1) == doctest::Approx(GENERATOR_L_PER_HOUR).epsilon(0.02));
	CHECK(burn(3) == doctest::Approx(GENERATOR_L_PER_HOUR).epsilon(0.02)); // 2 kW needs one generator
}

TEST_CASE("rotate_structure: MG nest only, free, barrel swings into the new arc before firing") {
	Game g;
	g.new_game(7);
	g.set_supply_line(false); // counts materials exactly
	const CellPos cp = g.command_post_cell();
	const CellPos mg_cell{ cp.x, cp.y - 8 };
	REQUIRE(g.place("mg_nest", mg_cell, 6)); // facing west
	const int mg = find_kind(g, Kind::MgNest);
	const int materials = g.materials;
	// Non-MG cells are refused.
	CHECK_FALSE(g.rotate_structure({ cp.x, cp.y }, 2));
	CHECK_FALSE(g.rotate_structure({ cp.x + 30, cp.y + 30 }, 2));

	const Vec2 c = cell_center(mg_cell.x, mg_cell.y);
	g.horde.spawn(c.x + 20.0f, c.y, 1.0f, 1); // 20 m east: outside the western arc
	for (int i = 0; i < 30; ++i) {
		g.step(1.0f / 30.0f);
	}
	CHECK(g.zombies_killed == 0);
	g.shots.clear();

	REQUIRE(g.rotate_structure(mg_cell, 2)); // face east
	CHECK(g.materials == materials);
	const Structure &s = g.structures[static_cast<size_t>(mg)];
	CHECK(s.rotation == 2);
	CHECK(std::fabs(wrap_angle(s.mg.yaw_center - rotation_to_yaw(2))) < 1e-4f);
	bool killed = false;
	for (int i = 0; i < 30 * 20 && !killed; ++i) {
		g.step(1.0f / 30.0f);
		killed = g.zombies_killed > 0;
		for (const ShotEvent &shot : g.shots) {
			CHECK(std::fabs(wrap_angle(shot.yaw - s.mg.yaw_center)) <= MG_HALF_ARC + 1e-3f);
		}
		g.shots.clear();
	}
	CHECK(killed);
	CHECK(std::fabs(wrap_angle(s.mg.yaw - s.mg.yaw_center)) <= MG_HALF_ARC + 1e-3f);
}

TEST_CASE("MG tower on a wall: absorbs the wall, keeps blocking, breaches when lost, demolish leaves the wall") {
	Game g;
	g.new_game(7);
	g.materials = 10000;
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b) == 7);
	const CellPos cell{ cp.x, cp.y - 8 };
	const float wall_hp = g.structure_at(cell)->hp;

	// Other kinds still refuse an occupied wall cell; the MG tower accepts it.
	CHECK(g.can_place("generator", cell, 0).reason == "ERR_OCCUPIED");
	CHECK(g.can_place("mg_nest", cell, 0).valid);
	const int materials = g.materials;
	REQUIRE(g.place("mg_nest", cell, 0));
	CHECK(g.materials == materials - kind_info(Kind::MgNest).cost);
	const Structure *s = g.structure_at(cell);
	REQUIRE(s);
	CHECK(s->kind == Kind::MgNest);
	CHECK(s->on_wall);
	CHECK(s->max_hp == doctest::Approx(kind_info(Kind::MgNest).hp + kind_info(Kind::Wall).hp));
	CHECK(s->hp == doctest::Approx(kind_info(Kind::MgNest).hp + wall_hp));
	// A second MG on the same cell is refused; dragging a wall over it is free there.
	CHECK(g.can_place("mg_nest", cell, 0).reason == "ERR_OCCUPIED");
	CHECK(g.preview_wall_line(a, b).cells.empty());

	// Demolish refunds the MG and leaves the wall standing.
	REQUIRE(g.demolish(cell));
	REQUIRE(g.structure_at(cell));
	CHECK(g.structure_at(cell)->kind == Kind::Wall);

	// Destroyed on-wall MG counts as a breach: close the ring, weaken the MG, let a walker at it.
	REQUIRE(g.place("mg_nest", cell, 4));
	REQUIRE(g.rotate_structure(cell, 0)); // R on a wall MG: to the inner face, so it does not shoot the walker
	g.build_wall_line(b, { b.x, cp.y + 4 });
	g.build_wall_line({ b.x, cp.y + 4 }, { a.x, cp.y + 4 });
	g.build_wall_line({ a.x, cp.y + 4 }, a);
	Structure &mg = g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index(cell))])];
	mg.hp = 1.0f;
	const int breached = g.walls_breached;
	const Vec2 c = cell_center(cell.x, cell.y - 3);
	g.horde.spawn(c.x, c.y, 1.0f, 1u);
	bool breach_event = false;
	for (int i = 0; i < 30 * 30 && g.structure_at(cell); ++i) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			breach_event = breach_event || (e.type == GameEvent::WallBreached && e.cell.x == cell.x && e.cell.y == cell.y);
		}
		g.events.clear();
	}
	CHECK(g.structure_at(cell) == nullptr);
	CHECK(g.walls_breached == breached + 1);
	CHECK(breach_event);
}
