// The coal plant and the old high-voltage line (docs/ARCHITECTURE.md "Coal plant and the old high-voltage
// line"): where they stand, the garrison waking and sleeping, taking, repairing, power home, losing it.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "game.h"

using namespace dp;

namespace {

struct Ev {
	int taken = 0, lost = 0, fixed = 0, territory = 0, left = -1;
};

Ev run(Game &g, float seconds, bool clear = false) {
	Ev r;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f) && !g.game_over; ++i) {
		g.step(1.0f / 30.0f);
		if (clear) {
			for (size_t k = 0; k < g.horde.capacity(); ++k) {
				g.horde.kill(static_cast<int>(k));
			}
		}
		for (const GameEvent &e : g.events) {
			r.taken += e.type == GameEvent::PlantTaken ? 1 : 0;
			r.lost += e.type == GameEvent::PlantLost ? 1 : 0;
			r.territory += e.type == GameEvent::SupplyRatingUp && e.key == "RATING_TERRITORY" ? 1 : 0;
			if (e.type == GameEvent::PylonRepaired) {
				++r.fixed;
				r.left = e.b;
			}
		}
		g.events.clear();
	}
	return r;
}

} // namespace

TEST_CASE("plant: every big map has one, levelled, with a line of short enough spans towards the base") {
	int with = 0;
	for (uint64_t seed = 1; seed <= 24; ++seed) {
		CAPTURE(seed);
		TerrainMap m;
		generate_terrain(m, seed);
		if (!m.plant.exists()) {
			continue;
		}
		++with;
		const Vec2 y = m.plant.yard();
		CHECK(m.at(static_cast<int>(y.x / CELL), static_cast<int>(y.y / CELL)) == Terrain::Road);
		const float mid = static_cast<float>(m.w) * CELL * 0.5f;
		CHECK(std::hypot(y.x - mid, y.y - mid) > 170.0f);
		REQUIRE(!m.pylons.empty());
		CHECK(m.at(static_cast<int>(m.plant.gantry().x / CELL), static_cast<int>(m.plant.gantry().y / CELL)) == Terrain::House);
		{ // the first span does not cross the cooling tower
			const Vec2 a = m.plant.gantry(), b = m.pylons[0].center(), t = m.plant.at(14.0f, 3.0f);
			const float l2 = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
			const float k = std::clamp(((t.x - a.x) * (b.x - a.x) + (t.y - a.y) * (b.y - a.y)) / l2, 0.0f, 1.0f);
			CHECK(std::hypot(t.x - a.x - k * (b.x - a.x), t.y - a.y - k * (b.y - a.y)) > 7.0f);
		}
		Vec2 p = m.plant.gantry();
		int broken = 0;
		for (const OldPylon &o : m.pylons) {
			const Vec2 c = o.center();
			CHECK(std::hypot(c.x - p.x, c.y - p.y) <= PYLON_REACH);
			CHECK(m.at(o.x, o.y) == Terrain::House);
			broken += o.broken ? 1 : 0;
			p = c;
		}
		CHECK(broken >= 1);
		CHECK(std::hypot(p.x - mid, p.y - mid) <= 54.0f); // the last one is in reach of a pole of the base
	}
	CHECK(with >= 22);
	TerrainMap small;
	generate_terrain(small, 7, 192, 192);
	CHECK(!small.plant.exists());
	CHECK(small.pylons.empty());
}

TEST_CASE("plant: the garrison is only on the map while somebody is near") {
	Game g;
	g.new_game(4242);
	REQUIRE(g.terrain.plant.exists());
	const Vec2 y = g.terrain.plant.yard();
	const int before = g.horde.alive_count;
	run(g, 2.0f);
	CHECK(g.plant().garrison == PLANT_DEAD);
	CHECK(g.horde.alive_count == before);
	const int v = g.debug_spawn_vehicle(VehicleKind::Mbt, y.x + 100.0f, y.y);
	REQUIRE(v >= 0);
	run(g, 1.0f);
	CHECK(g.plant().garrison == 0);
	CHECK(g.plant().awake == PLANT_DEAD);
	CHECK(g.horde.alive_count >= before + PLANT_DEAD);
	run(g, 5.0f);
	const int left = g.plant_dead();
	g.vehicle_mut(v)->x = g.base_center().x;
	g.vehicle_mut(v)->y = g.base_center().y + 20.0f;
	run(g, PLANT_SLEEP_S + 2.0f);
	CHECK(g.plant().slot == -1);
	CHECK(g.plant().garrison <= left);
	CHECK(g.plant().garrison > 0);
	CHECK(g.horde.alive_count <= before + 2);
}

TEST_CASE("plant: taken once the dead are gone, then started, powers the base over the repaired line") {
	Game g;
	g.new_game(4242);
	g.materials = 5000;
	const Vec2 y = g.terrain.plant.yard();
	CHECK(std::string(g.check_plant()) == "ERR_NOT_RESEARCHED");
	g.complete_research_now("grid_repair");
	g.complete_research_now("coal_power");
	CHECK(std::string(g.check_plant()) == "ERR_PLANT_NOT_HELD");
	CHECK(!g.set_plant(true));
	REQUIRE(g.debug_spawn_vehicle(VehicleKind::Apc, y.x, y.y) >= 0);
	const float cp0 = g.cp;
	Ev e = run(g, 1.0f);
	CHECK(g.plant().contested);
	e = run(g, PLANT_CLAIM_S + 3.0f, true);
	CHECK(e.taken == 1);
	REQUIRE(g.plant().held);
	CHECK(g.cp >= cp0 + PLANT_CP);
	const int m0 = g.materials;
	REQUIRE(g.set_plant(true));
	CHECK(g.materials == m0 - PLANT_START_COST);
	CHECK(!g.set_plant(true));
	run(g, 1.0f, true);
	CHECK(!g.plant_connected()); // the line is still down
	// Drive along the line.
	int down = 0;
	for (const PylonSite &p : g.pylons()) {
		down += p.standing ? 0 : 1;
	}
	Vehicle &v = *g.vehicle_mut(g.vehicles()[0].id);
	int fixed = 0;
	for (size_t i = 0; i < g.pylons().size(); ++i) {
		if (g.pylons()[i].standing) {
			continue;
		}
		v.x = g.terrain.pylons[i].center().x + 4.0f;
		v.y = g.terrain.pylons[i].center().y;
		e = run(g, PYLON_FIX_S + 2.0f, true);
		fixed += e.fixed;
		CHECK(g.pylons()[i].standing);
	}
	CHECK(fixed == down);
	CHECK(e.left == 0);
	// A row of poles from the base to the end of the line, and something that needs power.
	const Vec2 end = g.terrain.pylons.back().center();
	g.complete_research_now("battery_banks");
	bool placed = false;
	for (int r = 2; r < 16 && !placed; ++r) {
		for (int k = 0; k < 16 && !placed; ++k) {
			const float a = static_cast<float>(k) * PI / 8.0f;
			const CellPos c{ static_cast<int>((end.x + std::cos(a) * static_cast<float>(r) * CELL) / CELL), static_cast<int>((end.y + std::sin(a) * static_cast<float>(r) * CELL) / CELL) };
			placed = g.place("battery", c, 0);
		}
	}
	REQUIRE(placed);
	run(g, 2.0f, true);
	CHECK(g.plant_connected());
	CHECK(g.plant_kw() > 0.0f);
	CHECK(g.power_produced() >= PLANT_KW);
	bool loud = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		loud = loud || std::string(n.kind) == "coal_plant";
	}
	CHECK(loud);
	REQUIRE(g.set_plant(false));
	run(g, 0.5f, true);
	CHECK(g.plant_kw() == 0.0f);
	const int m1 = g.materials;
	REQUIRE(g.set_plant(true)); // free the second time
	CHECK(g.materials >= m1);
}

TEST_CASE("plant: nothing is repaired without the research, and the dead stop the work") {
	Game g;
	g.new_game(4242);
	size_t i = 0;
	while (i < g.pylons().size() && g.pylons()[i].standing) {
		++i;
	}
	REQUIRE(i < g.pylons().size());
	const Vec2 c = g.terrain.pylons[i].center();
	REQUIRE(g.debug_spawn_vehicle(VehicleKind::Mrap, c.x + 5.0f, c.y) >= 0);
	run(g, PYLON_FIX_S + 2.0f, true);
	CHECK(!g.pylons()[i].standing);
	g.complete_research_now("grid_repair");
	g.materials = 0;
	g.set_supply_line(false);
	run(g, PYLON_FIX_S + 2.0f, true);
	CHECK(!g.pylons()[i].standing);
	g.materials = 100;
	run(g, PYLON_FIX_S + 2.0f, true);
	CHECK(g.pylons()[i].standing);
	CHECK(g.materials == 100 - PYLON_FIX_COST);
}

TEST_CASE("plant: a guarded plant stays, an empty one falls to a horde") {
	Game g;
	g.new_game(4242);
	const Vec2 y = g.terrain.plant.yard();
	g.debug_take_plant();
	g.complete_research_now("coal_power");
	g.materials = 1000;
	REQUIRE(g.set_plant(true));
	auto crowd = [&]() {
		for (int k = 0; k < 20; ++k) {
			g.horde.spawn(y.x + static_cast<float>(k % 5) * 2.0f, y.y + static_cast<float>(k % 3), 0.0f, 1u);
		}
	};
	run(g, 5.0f);
	CHECK(g.plant().held);
	crowd();
	const Ev e = run(g, PLANT_LOSE_S + 2.0f);
	CHECK(e.lost == 1);
	CHECK(!g.plant().held);
	CHECK(!g.plant().on);
	CHECK(g.plant().started);
	CHECK(g.plant_dead() == PLANT_DEAD_RETAKEN);
}

TEST_CASE("plant: a blast wakes the garrison and counts") {
	Game g;
	g.new_game(4242);
	const Vec2 y = g.terrain.plant.yard();
	g.complete_research_now("heli_payload");
	g.cp = 100.0f;
	REQUIRE(g.air_support("bomb_run", y.x, y.y));
	for (int i = 0; i < 90 && g.plant().slot < 0; ++i) {
		run(g, 1.0f);
	}
	CHECK(g.plant().slot >= 0);
	run(g, 5.0f);
	CHECK(g.plant_dead() < PLANT_DEAD);
	const int left = g.plant_dead();
	run(g, PLANT_SHELL_AWAKE_S + 5.0f);
	CHECK(g.plant().slot == -1);
	CHECK(g.plant().garrison == left);
}

TEST_CASE("plant: the last of the garrison stay a garrison while they bite") {
	Game g;
	g.new_game(4242);
	REQUIRE(g.terrain.plant.exists());
	const Vec2 y = g.terrain.plant.yard();
	const int id = g.debug_spawn_vehicle(VehicleKind::Mbt, y.x, y.y);
	run(g, 1.0f);
	REQUIRE(g.plant().slot >= 0);
	int left = 0;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (g.horde.alive[i] && g.horde.roam[i] == g.plant().slot + 1 && ++left > 4) {
			g.horde.kill(static_cast<int>(i));
		} else if (g.horde.alive[i]) { // right at the hull
			g.horde.x[i] = y.x + 2.0f;
			g.horde.y[i] = y.y + static_cast<float>(left) - 2.0f;
			g.horde.hp[i] = 1e6f;
		}
	}
	REQUIRE(left > 4);
	bool biting = false;
	for (int k = 0; k < 40; ++k) {
		g.ammo = 0;
		run(g, 0.1f);
		biting = biting || g.vehicle(id)->contacts == 4;
	}
	CHECK(biting);
	CHECK(g.plant().slot >= 0);
	CHECK(g.plant_dead() == 4);
}

TEST_CASE("plant: switched on just before dawn earns no rating, a night of running does") {
	Game g;
	g.new_game(4242);
	REQUIRE(g.terrain.plant.exists());
	g.debug_take_plant();
	g.complete_research_now("coal_power");
	g.materials = 5000;
	const Vec2 end = g.terrain.pylons.back().center();
	g.complete_research_now("battery_banks");
	bool placed = false;
	for (int k = 0; k < 240 && !placed; ++k) {
		const float a = static_cast<float>(k % 16) * PI / 8.0f, r = static_cast<float>(2 + k / 16) * CELL;
		placed = g.place("battery", CellPos{ static_cast<int>((end.x + std::cos(a) * r) / CELL), static_cast<int>((end.y + std::sin(a) * r) / CELL) }, 0);
	}
	REQUIRE(placed);
	auto to_dawn = [&](float minutes) { // the ratings for the plant up to and over the next dawn
		g.clock.minutes = DAY_START_MIN - minutes;
		const int day = g.clock.day;
		int n = 0;
		for (int i = 0; i < 1200 && g.clock.day == day; ++i) {
			n += run(g, 0.5f, true).territory;
		}
		REQUIRE(g.clock.day == day + 1);
		return n;
	};
	REQUIRE(g.set_plant(true));
	CHECK(to_dawn(20.0f) == 0);
	REQUIRE(g.plant_connected());
	CHECK(to_dawn(PLANT_DAWN_MIN + 5.0f) == 1);
	REQUIRE(g.set_plant(false));
	run(g, 0.1f);
	CHECK(g.plant().run_min == 0.0f);
}
