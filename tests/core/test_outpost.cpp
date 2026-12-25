// Quiet outposts (docs/ARCHITECTURE.md "Quiet outposts"): the kit truck drives, unfolds, watches, is found by
// the dead, holds its fire until then, and packs up for any other order.
#include "doctest.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

struct Ev {
	int up = 0, found = 0, lost = 0, moved = 0;
};

Ev run(Game &g, float seconds, bool clear = false) {
	Ev r;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear) {
			g.horde.clear();
		}
		for (const GameEvent &e : g.events) {
			r.up += e.type == GameEvent::OutpostUp ? 1 : 0;
			r.found += e.type == GameEvent::OutpostFound ? 1 : 0;
			r.lost += e.type == GameEvent::VehicleLost ? 1 : 0;
			r.moved += e.type == GameEvent::VehicleOrderDone && e.key == "move" ? 1 : 0;
		}
		g.events.clear();
	}
	return r;
}

// Flat open grass; the spot lies 100 m east of the post, the truck 20 m short of it.
Vec2 setup(Game &g, int &id) {
	g.new_game(42);
	g.terrain.plant = CoalPlant();
	for (int i = 0; i < g.terrain.w * g.terrain.h; ++i) {
		const size_t k = static_cast<size_t>(i);
		if (g.struct_at[k] < 0) {
			g.terrain.cells[k] = Terrain::Grass;
		}
		g.terrain.bridge[k] = 0;
	}
	for (Tree &t : g.terrain.trees) {
		t.alive = false;
	}
	std::fill(g.terrain.corner_h.begin(), g.terrain.corner_h.end(), 0.0f);
	g.rebuild_flow();
	g.fuel = 200.0f;
	const Vec2 c = g.base_center();
	const Vec2 spot{ c.x + 100.0f, c.y };
	id = g.debug_spawn_vehicle(VehicleKind::OutpostKit, spot.x - 20.0f, spot.y);
	g.events.clear();
	return spot;
}

// ... and standing there.
Vec2 setup_up(Game &g, int &id) {
	const Vec2 spot = setup(g, id);
	REQUIRE(g.order_vehicle(id, "deploy", spot, spot));
	const Ev r = run(g, 80.0f, true);
	REQUIRE(r.up == 1);
	REQUIRE(g.vehicle(id)->post.stage == PostStage::Up);
	return Vec2{ g.vehicle(id)->x, g.vehicle(id)->y };
}

int walker(Game &g, float x, float y) { return g.horde.spawn(x, y, 1.0f, 7u); }

float to_post(const Game &g, int id, int w) {
	const Vehicle &v = *g.vehicle(id);
	return std::hypot(g.horde.x[static_cast<size_t>(w)] - v.x, g.horde.y[static_cast<size_t>(w)] - v.y);
}

} // namespace

TEST_CASE("outpost: research, requisition and vehicle data agree") {
	const ResearchInfo &r = research_info(research_from_id("outpost_kit"));
	CHECK(std::string(r.branch) == "intel");
	CHECK(r.prereq == static_cast<int>(Research::Radar));
	CHECK(r.prereq2 == static_cast<int>(Research::MotorPool));
	CHECK(research_info(research_from_id("camouflage_netting")).prereq == static_cast<int>(Research::OutpostKit));
	Game g;
	g.new_game(42);
	const VehicleInfo &vi = vehicle_info(VehicleKind::OutpostKit);
	CHECK(vehicle_kind_from_id("outpost_kit") == static_cast<int>(VehicleKind::OutpostKit));
	CHECK(!veh_wide(VehicleKind::OutpostKit));
	bool found = false;
	for (const RequisitionView &v : g.requisitions()) {
		if (std::string(v.id) == "outpost_kit") {
			found = true;
			CHECK(v.cost == vi.cp);
			CHECK(v.soldiers == vi.crew);
			CHECK(std::string(v.required) == "outpost_kit");
		}
	}
	CHECK(found);
}

TEST_CASE("outpost: order checks") {
	Game g;
	int id = 0;
	const Vec2 spot = setup(g, id);
	const Vec2 c = g.base_center();
	CHECK(g.check_vehicle_order(id, "deploy", spot, spot).ok);
	CHECK(g.check_vehicle_order(id, "deploy", Vec2{ c.x + 40.0f, c.y }, spot).reason == "ERR_NEAR_BASE");
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(g.check_vehicle_order(id, "deploy", Vec2{ nan, spot.y }, spot).reason == "ERR_OFF_MAP");
	CHECK(g.check_vehicle_order(id, "deploy", Vec2{ -500.0f, spot.y }, spot).reason == "ERR_OFF_MAP");
	const int patrol = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, spot.x, spot.y + 20.0f);
	CHECK(g.check_vehicle_order(patrol, "deploy", spot, spot).reason == "ERR_NOT_OUTPOST");
}

TEST_CASE("outpost: drives there, unfolds in a minute, then is dark and silent and sees 60 m") {
	Game g;
	int id = 0;
	const Vec2 spot = setup(g, id);
	g.set_vehicle_lights(id, true);
	REQUIRE(g.order_vehicle(id, "deploy", spot, spot));
	run(g, 15.0f, true);
	const Vehicle &v = *g.vehicle(id);
	CHECK(v.post.stage == PostStage::Unfold);
	CHECK(std::hypot(v.x - spot.x, v.y - spot.y) < 3.0f);
	CHECK(!v.lights);
	CHECK(!g.set_vehicle_lights(id, true));
	const Ev r = run(g, OUTPOST_UNFOLD_S, true);
	CHECK(r.up == 1);
	CHECK(v.post.stage == PostStage::Up);
	CHECK(!g.vehicle_engine_on(v));
	CHECK(g.check_vehicle_order(id, "deploy", spot, spot).reason == "ERR_ALREADY_DEPLOYED");
	const float fuel = g.fuel;
	run(g, 5.0f, true);
	CHECK(g.fuel == fuel);
	CHECK(g.point_seen(v.x + OUTPOST_VIS - 5.0f, v.y));
	CHECK(!g.point_seen(v.x + OUTPOST_VIS + 12.0f, v.y));
}

TEST_CASE("outpost: its radar reports a group within 100 m, not one beyond") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	CHECK(g.outpost_radar_range() == OUTPOST_RADAR);
	auto group = [&](float x, float y) {
		for (int i = 0; i < 12; ++i) {
			g.horde.spawn(x + static_cast<float>(i % 4) * 1.5f, y + static_cast<float>(i / 4) * 1.5f, 0.0f, 7u);
		}
	};
	auto radar_near = [&](float x, float y) {
		for (const Contact &c : g.contacts()) {
			if (c.source == ContactSource::Radar && std::hypot(c.x - x, c.y - y) < 20.0f) {
				return true;
			}
		}
		return false;
	};
	group(p.x + 80.0f, p.y);
	group(p.x, p.y + 130.0f);
	run(g, OUTPOST_SWEEP_S + 3.0f);
	CHECK(radar_near(p.x + 80.0f, p.y));
	CHECK(!radar_near(p.x, p.y + 130.0f));
	g.complete_research_now("radar_range");
	CHECK(g.outpost_radar_range() == OUTPOST_RADAR * RADAR_RANGE_MULT);
	run(g, OUTPOST_SWEEP_S + 3.0f);
	CHECK(radar_near(p.x, p.y + 130.0f));
}

TEST_CASE("outpost: the dead pass by at a distance, up close they find it; netting halves that") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	g.ammo = 0; // nobody shoots
	int w = walker(g, p.x + 40.0f, p.y + 35.0f);
	Ev r = run(g, 2.0f);
	CHECK(r.found == 0);
	CHECK(g.vehicle(id)->post.hunters == 0);
	g.horde.clear();
	w = walker(g, p.x + 24.0f, p.y);
	g.horde.hp[static_cast<size_t>(w)] = 1e6f; // outlives the odd shot
	r = run(g, 2.0f);
	CHECK(r.found == 1);
	CHECK(g.vehicle(id)->post.hunters == 1);
	CHECK(to_post(g, id, w) < 22.0f);
	CHECK(run(g, 30.0f).found == 0); // one report
	CHECK(to_post(g, id, w) < 5.0f);
	CHECK(g.vehicle(id)->hp < g.vehicle(id)->hp_max);
	g.horde.clear();
	run(g, 10.0f, true);
	g.complete_research_now("camouflage_netting");
	CHECK(g.outpost_notice_range(*g.vehicle(id)) == OUTPOST_NOTICE_NET);
	walker(g, p.x + 24.0f, p.y);
	run(g, 1.0f);
	CHECK(g.vehicle(id)->post.hunters == 0);
}

TEST_CASE("outpost: a wall in between and they do not notice it") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	g.ammo = 0;
	const int cx = static_cast<int>((p.x + 14.0f) / CELL), cy = static_cast<int>(p.y / CELL);
	for (int y = cy - 14; y <= cy + 14; ++y) {
		g.terrain.cells[static_cast<size_t>(g.terrain.idx(cx, y))] = Terrain::House;
	}
	g.rebuild_flow();
	walker(g, p.x + 24.0f, p.y);
	run(g, 0.5f);
	CHECK(g.vehicle(id)->post.hunters == 0);
}

TEST_CASE("outpost: holds its fire until it is found, then shoots and is heard further") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	g.ammo = 5000;
	const int far = g.horde.spawn(p.x, p.y + 45.0f, 0.0f, 7u); // in range, in sight, stands still
	run(g, 3.0f);
	CHECK(g.ammo >= 5000);
	CHECK(g.horde.alive[static_cast<size_t>(far)]);
	CHECK(g.vehicle(id)->target < 0);
	for (int i = 0; i < 6; ++i) {
		walker(g, p.x + 26.0f, p.y - 4.0f + static_cast<float>(i));
	}
	run(g, 3.0f);
	CHECK(g.ammo < 5000);
	CHECK(g.outpost_notice_range(*g.vehicle(id)) == OUTPOST_NOTICE_FIRE);
	const Ev r = run(g, 25.0f);
	CHECK(r.lost == 0);
	CHECK(g.zombies_killed >= 6);
	// On the road it has no gun.
	g.horde.clear();
	REQUIRE(g.order_vehicle(id, "return", p, p));
	run(g, OUTPOST_PACK_S + 2.0f, true);
	REQUIRE(g.vehicle(id)->post.stage == PostStage::Folded);
	const int ammo = g.ammo;
	g.horde.spawn(g.vehicle(id)->x + 15.0f, g.vehicle(id)->y, 0.0f, 7u);
	g.step(1.0f / 30.0f);
	run(g, 1.0f);
	CHECK(g.ammo >= ammo);
}

TEST_CASE("outpost: a big group overruns it") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	for (int i = 0; i < 150; ++i) {
		walker(g, p.x + 20.0f + static_cast<float>(i % 10), p.y - 8.0f + static_cast<float>(i / 10));
	}
	const Ev r = run(g, 90.0f);
	CHECK(r.found >= 1);
	CHECK(r.lost == 1);
}

TEST_CASE("outpost: any other order packs up first, a deploy order on the spot undoes that") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	const Vec2 to{ p.x, p.y + 30.0f };
	REQUIRE(g.order_vehicle(id, "move", to, to));
	run(g, OUTPOST_PACK_S * 0.5f, true);
	const Vehicle &v = *g.vehicle(id);
	CHECK(v.post.stage == PostStage::Pack);
	CHECK(v.post.up == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(std::hypot(v.x - p.x, v.y - p.y) < 0.1f);
	REQUIRE(g.order_vehicle(id, "deploy", p, p)); // stays after all
	Ev r = run(g, OUTPOST_UNFOLD_S * 0.5f + 1.0f, true);
	CHECK(r.up == 1);
	REQUIRE(g.order_vehicle(id, "move", to, to));
	r = run(g, OUTPOST_PACK_S + 20.0f, true);
	CHECK(r.moved == 1);
	CHECK(v.post.stage == PostStage::Folded);
	CHECK(std::hypot(v.x - to.x, v.y - to.y) < 4.0f);
}

TEST_CASE("outpost: no fuel left after packing up: it holds, and can go home") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	const Vec2 to{ p.x, p.y + 30.0f };
	REQUIRE(g.order_vehicle(id, "move", to, to));
	g.fuel = 0.0f;
	run(g, OUTPOST_PACK_S + 5.0f, true);
	const Vehicle &v = *g.vehicle(id);
	CHECK(v.post.stage == PostStage::Folded);
	CHECK(v.arrived);
	CHECK(std::hypot(v.x - p.x, v.y - p.y) < 0.5f);
	CHECK(g.order_vehicle(id, "return", p, p));
}

TEST_CASE("outpost: other vehicles do not push it off its spot") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	const int o = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x + 1.0f, p.y);
	run(g, 5.0f, true);
	CHECK(g.vehicle(id)->x == p.x);
	CHECK(g.vehicle(id)->y == p.y);
	CHECK(vehicle_clearance(*g.vehicle(id), *g.vehicle(o)) > -0.3f);
}

TEST_CASE("outpost: a roaming group that finds it keeps its route once the post is gone") {
	Game g;
	int id = 0;
	const Vec2 p = setup_up(g, id);
	g.ammo = 0;
	REQUIRE(g.debug_spawn_roaming(20) > 0);
	int w = -1;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (g.horde.alive[i] && g.horde.roam[i]) {
			g.horde.x[i] = p.x + 22.0f;
			g.horde.y[i] = p.y;
			w = static_cast<int>(i);
		}
	}
	REQUIRE(w >= 0);
	run(g, 3.0f);
	CHECK(g.vehicle(id)->post.hunters > 0);
	CHECK(g.horde.roam[static_cast<size_t>(w)] != 0);
	CHECK(to_post(g, id, w) < 18.0f);
}

TEST_CASE("outpost: walkers that go for it do not get stuck behind the corner of a house") {
	Game g;
	int id = -1;
	const Vec2 at = setup_up(g, id);
	const int cx = static_cast<int>(at.x / CELL), cy = static_cast<int>(at.y / CELL);
	for (int oy = -2; oy <= 2; ++oy) { // loose blocks around the post, 14 m out
		for (int ox = -2; ox <= 2; ++ox) {
			if (std::max(std::abs(ox), std::abs(oy)) == 2) {
				g.terrain.cells[static_cast<size_t>((cy + oy * 4) * g.terrain.w + cx + ox * 4)] = Terrain::House;
			}
		}
	}
	g.rebuild_flow();
	g.set_supply_line(false);
	std::vector<Vec2> last;
	for (int k = 0; k < 40; ++k) {
		const float a = static_cast<float>(k) * 2.0f * PI / 40.0f;
		g.horde.hp[static_cast<size_t>(walker(g, at.x + std::cos(a) * 27.0f, at.y + std::sin(a) * 27.0f))] = 1e6f;
	}
	int stuck = 0;
	for (int t = 0; t < 30; ++t) {
		g.vehicle_mut(id)->hp = 300.0f;
		g.ammo = 0;
		run(g, 1.0f);
		stuck = 0;
		for (size_t i = 0; i < g.horde.capacity(); ++i) {
			const Vec2 p{ g.horde.x[i], g.horde.y[i] };
			if (i < last.size() && g.horde.alive[i] && std::hypot(p.x - last[i].x, p.y - last[i].y) < 0.02f && to_post(g, id, static_cast<int>(i)) > 9.0f) {
				++stuck;
			}
			if (i < last.size()) {
				last[i] = p;
			} else {
				last.push_back(p);
			}
		}
	}
	CHECK(stuck == 0);
}

TEST_CASE("outpost: nothing is built on top of it") {
	Game g;
	int id = -1;
	const Vec2 at = setup_up(g, id);
	g.set_unlimited_points(true);
	const CellPos c{ static_cast<int>(at.x / CELL), static_cast<int>(at.y / CELL) };
	g.complete_research_now("motor_pool");
	CHECK(std::string(g.can_place("generator", c, 0).reason) == "ERR_OUTPOST");
	CHECK(std::string(g.can_place("garage", CellPos{ c.x - 2, c.y - 2 }, 0).reason) == "ERR_OUTPOST");
	CHECK(g.can_place("generator", CellPos{ c.x + 5, c.y }, 0).valid);
	CHECK(std::string(g.preview_wall_line(CellPos{ c.x - 4, c.y }, CellPos{ c.x + 4, c.y }).reason) == "ERR_OUTPOST");
	CHECK(g.build_wall_line(CellPos{ c.x - 4, c.y }, CellPos{ c.x + 4, c.y }) == 0);
	CHECK(std::string(g.can_place("vehicle_gate", c, 0).reason) == "ERR_OUTPOST");
	CHECK(g.build_wall_line(CellPos{ c.x - 4, c.y + 5 }, CellPos{ c.x + 4, c.y + 5 }) == 9);
}

TEST_CASE("outpost: the coal plant's garrison leaves it alone until it is touched") {
	Game g;
	g.new_game(4242);
	REQUIRE(g.terrain.plant.exists());
	const Vec2 y = g.terrain.plant.yard();
	int id = -1;
	for (int k = 0; k < 16 && id < 0; ++k) { // a spot 45 m from the yard
		const float a = static_cast<float>(k) * PI / 8.0f;
		const Vec2 p{ y.x + std::cos(a) * 45.0f, y.y + std::sin(a) * 45.0f };
		const int v = g.debug_spawn_vehicle(VehicleKind::OutpostKit, p.x, p.y);
		if (v >= 0) {
			g.vehicle_mut(v)->order = VehOrder::Deploy;
			g.vehicle_mut(v)->arrived = true;
			g.vehicle_mut(v)->post.stage = PostStage::Up;
			g.vehicle_mut(v)->post.up = 1.0f;
			id = v;
		}
	}
	REQUIRE(id >= 0);
	run(g, 40.0f);
	REQUIRE(g.vehicle(id) != nullptr);
	CHECK(g.plant().slot >= 0); // awake
	CHECK(g.vehicle(id)->contacts == 0);
	CHECK(g.vehicle(id)->hp == doctest::Approx(300.0f));
}
