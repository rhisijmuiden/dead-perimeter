// MLRS (docs/ARCHITECTURE.md "Artillery: MLRS"): requisition and research gates, the area salvo from the
// field and out of the hangar bay, precision rockets on a marked point, friendly fire with its warning,
// reloading in the bay only, orders that call a mission off.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run(Game &g, float seconds) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

int count(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

// Flat open grass everywhere, no fog. Returns the post centre.
Vec2 setup(Game &g) {
	g.new_game(42);
	for (int y = 0; y < g.terrain.h; ++y) {
		for (int x = 0; x < g.terrain.w; ++x) {
			const size_t i = static_cast<size_t>(g.terrain.idx(x, y));
			if (g.struct_at[i] < 0) {
				g.terrain.cells[i] = Terrain::Grass;
				g.terrain.clear_trees(x, y);
			}
			g.terrain.bridge[i] = 0;
		}
	}
	std::fill(g.terrain.corner_h.begin(), g.terrain.corner_h.end(), 0.0f);
	g.rebuild_flow();
	g.set_auto_repair(false);
	g.set_fog_of_war(false);
	g.materials = 100000;
	g.ammo = 5000;
	g.fuel = 200.0f;
	g.complete_research_now("mlrs");
	g.complete_research_now("laser_designation");
	g.events.clear();
	const CellPos cp = g.command_post_cell();
	return Vec2{ (static_cast<float>(cp.x) + 1.0f) * CELL, (static_cast<float>(cp.y) + 1.0f) * CELL };
}

const Vehicle &veh(const Game &g, int id) {
	const Vehicle *v = g.vehicle(id);
	REQUIRE(v != nullptr);
	return *v;
}

void pack(Game &g, float x, float y, int n, float r) {
	for (int i = 0; i < n; ++i) {
		const float a = static_cast<float>(i) * 2.399f, rr = r * std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
		g.horde.spawn(x + std::cos(a) * rr, y + std::sin(a) * rr, 0.0f, 300u + static_cast<uint32_t>(i));
	}
}

} // namespace

TEST_CASE("mlrs: research, requisition and vehicle data agree") {
	const ResearchInfo &m = research_info(research_from_id("mlrs"));
	CHECK(std::string(m.branch) == "defence");
	CHECK(m.prereq == static_cast<int>(Research::Howitzer));
	CHECK(m.prereq2 == static_cast<int>(Research::HeavyArmour));
	const ResearchInfo &l = research_info(research_from_id("laser_designation"));
	CHECK(l.prereq == static_cast<int>(Research::Mlrs));
	CHECK(l.prereq2 == static_cast<int>(Research::SniperTraining));
	const VehicleInfo &vi = vehicle_info(VehicleKind::Mlrs);
	CHECK(vi.cls == 2);
	CHECK(veh_wide(VehicleKind::Mlrs));
	Game g;
	setup(g);
	g.debug_add_cp(5000.0f);
	for (const RequisitionView &r : g.requisitions()) {
		if (std::string(r.id) == "mlrs") {
			CHECK(r.cost == vi.cp);
			CHECK(r.soldiers == vi.crew);
			CHECK(std::string(r.reason) == "ERR_NO_BAY_TYPE"); // no heavy hangar yet
		}
	}
}

TEST_CASE("mlrs: every reason to refuse") {
	Game g;
	g.new_game(42);
	CHECK(g.can_fire_mission("mlrs", 10.0f, 10.0f, 1).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.can_fire_mission("mlrs_guided", 10.0f, 10.0f, 1).requires_node == "laser_designation");
	const Vec2 b = setup(g);
	CHECK(g.can_fire_mission("mlrs", -1.0f, -1.0f, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mlrs", std::numeric_limits<float>::quiet_NaN(), 5.0f, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mlrs", b.x + 250.0f, b.y, 1).reason == "ERR_NO_LAUNCHER");
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	CHECK(g.can_fire_mission("mlrs", b.x + 80.0f, b.y, 1).reason == "ERR_TOO_CLOSE");
	CHECK(g.can_fire_mission("mlrs", b.x + 250.0f, b.y, 1).ok);
	g.set_fog_of_war(true);
	run(g, 1.0f);
	CHECK(g.can_fire_mission("mlrs", b.x + 250.0f, b.y, 1).reason == "ERR_NOT_SPOTTED");
	CHECK(g.can_fire_mission("mlrs_guided", b.x + 250.0f, b.y, 1).reason == "ERR_NOT_MARKED");
	g.set_fog_of_war(false);
	REQUIRE(g.order_vehicle(id, "move", Vec2{ b.x + 60.0f, b.y }, {}));
	run(g, 1.0f);
	CHECK(g.can_fire_mission("mlrs", b.x + 280.0f, b.y, 1).reason == "ERR_LAUNCHER_MOVING");
	run(g, 20.0f);
	g.ammo = 5;
	CHECK(g.can_fire_mission("mlrs", b.x + 280.0f, b.y, 1).reason == "ERR_NO_AMMO");
}

TEST_CASE("mlrs: an area salvo empties the pod and clears a horde; the field has no reload") {
	Game g;
	const Vec2 b = setup(g);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	const float tx = b.x + 300.0f, ty = b.y;
	pack(g, tx, ty, 200, 30.0f);
	const ArtyCheck c = g.fire_mission("mlrs", tx, ty, 1);
	REQUIRE(c.ok);
	CHECK(c.rounds == MLRS_ROCKETS);
	CHECK(c.ammo == MLRS_ROCKETS * MLRS_AMMO);
	CHECK_FALSE(c.danger);
	CHECK(g.can_fire_mission("mlrs", tx, ty, 1).reason == "ERR_LAUNCHER_BUSY");
	const std::vector<GameEvent> evs = run(g, 25.0f);
	CHECK(count(evs, GameEvent::ArtilleryFired) == MLRS_ROCKETS);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == MLRS_ROCKETS);
	REQUIRE(count(evs, GameEvent::FireMissionDone) == 1);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::FireMissionDone) {
			CHECK(e.key == "mlrs");
			CHECK(e.a > 60);
		}
	}
	CHECK(g.ammo <= 5000 - MLRS_ROCKETS * MLRS_AMMO + 100); // the supply line trickles in meanwhile
	CHECK(veh(g, id).mlrs.loaded == 0);
	CHECK(g.lures().size() == 1);
	run(g, 60.0f);
	CHECK(veh(g, id).mlrs.loaded == 0);
	CHECK(g.can_fire_mission("mlrs", tx, ty, 1).reason == "ERR_RELOADING");
}

TEST_CASE("mlrs: precision rockets land on the point, one by one, and leave no lure") {
	Game g;
	const Vec2 b = setup(g);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	const float tx = b.x + 300.0f, ty = b.y;
	const ArtyCheck c = g.fire_mission("mlrs_guided", tx, ty, 99);
	REQUIRE(c.ok);
	CHECK(c.rounds == MLRS_GUIDED_MAX);
	const std::vector<GameEvent> evs = run(g, 30.0f);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == MLRS_GUIDED_MAX);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ArtilleryImpact) {
			CHECK(std::hypot(e.f - tx, e.g - ty) <= MLRS_GUIDED_SCATTER_M + 0.01f);
		}
	}
	CHECK(veh(g, id).mlrs.loaded == MLRS_ROCKETS - MLRS_GUIDED_MAX);
	CHECK(g.lures().empty());
}

TEST_CASE("mlrs: rockets hurt our own buildings and the check warns first") {
	Game g;
	const Vec2 b = setup(g);
	g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 300.0f, b.y);
	const CellPos cp = g.command_post_cell();
	const CellPos w{ cp.x + 12, cp.y };
	REQUIRE(g.place("wall", w, 0));
	const Vec2 at = cell_center(w.x, w.y);
	const ArtyCheck c = g.fire_mission("mlrs_guided", at.x, at.y, 1);
	REQUIRE(c.ok);
	CHECK(c.danger);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(w))];
	const float hp0 = g.structures[static_cast<size_t>(si)].hp;
	run(g, 15.0f);
	const int now = g.struct_at[static_cast<size_t>(g.cell_index(w))];
	CHECK((now < 0 || g.structures[static_cast<size_t>(now)].hp < hp0));
}

TEST_CASE("mlrs: rolls out of the hangar, fires, drives back in and reloads there") {
	Game g;
	const Vec2 b = setup(g);
	const CellPos cp = g.command_post_cell();
	bool placed = false;
	for (int d = 6; d < 20 && !placed; ++d) {
		REQUIRE(g.place_road({ cp.x - 10, cp.y - 9 }, { cp.x + 10, cp.y - 9 }, "path") >= 0);
		for (int x = -8; x < 8 && !placed; ++x) {
			if (g.can_place("heavy_hangar", { cp.x + x, cp.y - 8 }, 0).valid) {
				placed = g.place("heavy_hangar", { cp.x + x, cp.y - 8 }, 0);
			}
		}
	}
	REQUIRE(placed);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x, b.y - 40.0f);
	REQUIRE(g.order_vehicle(id, "return", {}, {}));
	run(g, 30.0f);
	REQUIRE(veh(g, id).in_bay);
	const float tx = b.x + 300.0f, ty = b.y;
	const ArtyCheck c = g.fire_mission("mlrs", tx, ty, 1);
	CAPTURE(c.reason);
	REQUIRE(c.ok);
	const std::vector<GameEvent> evs = run(g, 50.0f);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == MLRS_ROCKETS);
	CHECK(count(evs, GameEvent::VehicleOrderDone) == 0);
	CHECK(veh(g, id).in_bay);
	run(g, MLRS_LOAD_S * static_cast<float>(MLRS_ROCKETS));
	CHECK(veh(g, id).mlrs.loaded == MLRS_ROCKETS);
}

TEST_CASE("mlrs: a drive order or cease fire calls the mission off; losing the truck too") {
	Game g;
	const Vec2 b = setup(g);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	const float tx = b.x + 300.0f, ty = b.y;
	REQUIRE(g.fire_mission("mlrs", tx, ty, 1).ok);
	run(g, 1.0f);
	REQUIRE(g.order_vehicle(id, "move", Vec2{ b.x + 50.0f, b.y }, {}));
	std::vector<GameEvent> evs = run(g, 20.0f);
	CHECK(count(evs, GameEvent::ArtilleryFired) == 0);
	CHECK(count(evs, GameEvent::FireMissionDone) == 0);
	REQUIRE(g.fire_mission("mlrs", tx, ty, 1).ok);
	evs = run(g, 1.0f);
	for (int i = 0; i < 60 && count(evs, GameEvent::ArtilleryFired) < 3; ++i) {
		const std::vector<GameEvent> m = run(g, 0.2f);
		evs.insert(evs.end(), m.begin(), m.end());
	}
	CHECK(g.cease_fire("mlrs_guided") == 0);
	CHECK(g.cease_fire("mlrs") == 1);
	evs = run(g, 15.0f);
	CHECK(count(evs, GameEvent::FireMissionDone) == 1);
	CHECK(veh(g, id).mlrs.loaded == MLRS_ROCKETS - 3);
	CHECK(veh(g, id).mlrs.mission == 0);
}

TEST_CASE("mlrs: loud, and named as its own noise source") {
	Game g;
	const Vec2 b = setup(g);
	g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	REQUIRE(g.fire_mission("mlrs", b.x + 300.0f, b.y, 1).ok);
	run(g, 9.0f);
	bool listed = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		listed = listed || (std::string(n.kind) == "mlrs" && n.amount > NOISE_ARTILLERY);
	}
	CHECK(listed);
}

TEST_CASE("mlrs: a sortie order does not drive it off in the middle of the salvo") {
	Game g;
	const Vec2 b = setup(g);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	REQUIRE(g.order_vehicle(id, "sortie", Vec2{ b.x + 60.0f, b.y }, {}));
	for (int i = 0; i < 60 && !veh(g, id).arrived; ++i) {
		run(g, 0.5f);
	}
	REQUIRE(veh(g, id).arrived);
	run(g, SORTIE_QUIET_S - 3.0f);
	const ArtyCheck c = g.fire_mission("mlrs", b.x + 330.0f, b.y, 1);
	CAPTURE(c.reason);
	CAPTURE(veh(g, id).x - b.x);
	REQUIRE(c.ok);
	const std::vector<GameEvent> evs = run(g, 30.0f);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == MLRS_ROCKETS);
	CHECK(count(evs, GameEvent::FireMissionDone) == 1);
}

TEST_CASE("mlrs: rockets hurt our own vehicles in the open, armour counts") {
	Game g;
	const Vec2 b = setup(g);
	g.debug_spawn_vehicle(VehicleKind::Mlrs, b.x + 20.0f, b.y);
	const float tx = b.x + 300.0f;
	const int soft = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, tx + 3.0f, b.y);
	const int tank = g.debug_spawn_vehicle(VehicleKind::Mbt, tx - 6.0f, b.y);
	run(g, 1.0f);
	const ArtyCheck c = g.fire_mission("mlrs_guided", tx, b.y, 2);
	REQUIRE(c.ok);
	CHECK(c.danger);
	const std::vector<GameEvent> evs = run(g, 20.0f);
	CHECK(count(evs, GameEvent::VehicleLost) == 1);
	const Vehicle *s = g.vehicle(soft);
	CHECK((!s || !s->alive()));
	CHECK(veh(g, tank).hp < veh(g, tank).hp_max);
	CHECK(veh(g, tank).hp > veh(g, tank).hp_max * 0.9f);
}
