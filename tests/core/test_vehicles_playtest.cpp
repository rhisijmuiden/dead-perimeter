// Step 3f GPU playtest fixes (docs/ARCHITECTURE.md "Contract changes (3f, C++)", playtest block):
// garage exits, vehicle-vehicle avoidance, the wide vehicle gate, bay preference, road refusals,
// staggered convoys, fixed time steps, bay reports.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> runp(Game &g, float seconds, float dt = 1.0f / 30.0f) {
	std::vector<GameEvent> evs;
	const int n = static_cast<int>(std::lround(seconds / dt));
	for (int i = 0; i < n; ++i) {
		g.step(dt);
		g.horde.clear();
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

int countp(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

void flat(Game &g) {
	for (int y = 0; y < g.terrain.h; ++y) {
		for (int x = 0; x < g.terrain.w; ++x) {
			const size_t i = static_cast<size_t>(g.terrain.idx(x, y));
			if (g.struct_at[i] < 0) {
				g.terrain.cells[i] = Terrain::Grass;
			}
			g.terrain.bridge[i] = 0;
		}
	}
	for (Tree &t : g.terrain.trees) {
		t.alive = false;
	}
	std::fill(g.terrain.corner_h.begin(), g.terrain.corner_h.end(), 0.0f);
	g.rebuild_flow();
}

CellPos setupp(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	flat(g);
	g.materials = 100000;
	g.set_auto_repair(false);
	g.set_fog_of_war(false);
	g.events.clear();
	return g.command_post_cell();
}

float d2v(const Vehicle &v, float x, float y) { return std::hypot(v.x - x, v.y - y); }

std::string req_reason(const Game &g, const char *id) {
	for (const RequisitionView &r : g.requisitions()) {
		if (std::string(r.id) == id) {
			return r.available ? std::string() : std::string(r.reason);
		}
	}
	return "?";
}

void add_tents(Game &g, CellPos cp, int n) {
	for (int i = 0; i < n; ++i) {
		REQUIRE(g.place("tent", { cp.x - 8, cp.y - 6 + i * 3 }, 0));
	}
}

// Square wall ring of half-size r around the post.
void ring(Game &g, CellPos cp, int r) {
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
}

// Smallest air between two hull capsules over all pairs (negative = overlap).
float min_clearance(const Game &g) {
	float m = 1e9f;
	const std::vector<Vehicle> &vs = g.vehicles();
	for (size_t i = 0; i < vs.size(); ++i) {
		for (size_t j = i + 1; j < vs.size(); ++j) {
			if (!vs[i].alive() || !vs[j].alive() || vs[i].in_bay || vs[j].in_bay) {
				continue;
			}
			m = std::min(m, vehicle_clearance(vs[i], vs[j]));
		}
	}
	return m;
}

// Steps until both vehicles reached their move points (order done) or the time runs out; tracks the
// smallest hull clearance. Returns the seconds it took (or `limit`).
float drive_both(Game &g, int a, int b, float limit, float &clear, float dt = 1.0f / 30.0f) {
	bool da = false, db = false;
	float t = 0.0f;
	clear = 1e9f;
	while (t < limit && !(da && db)) {
		g.step(dt);
		g.horde.clear();
		t += dt;
		for (const GameEvent &e : g.events) {
			if (e.type == GameEvent::VehicleOrderDone && e.key == "move") {
				da = da || e.a == a;
				db = db || e.a == b;
			}
		}
		g.events.clear();
		clear = std::min(clear, min_clearance(g));
	}
	return t;
}

} // namespace


// ---------------------------------------------------------------- 1. garage / hangar exits

TEST_CASE("playtest exits: a door facing a wall one cell away is refused (ERR_NO_EXIT); two cells is fine") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("heavy_armour");
	const int r = 14;
	ring(g, cp, r);
	REQUIRE(g.place("gate", { cp.x - 10, cp.y + r }, 0));
	// Door north, the ring wall one cell in front: the path in the gap gives road access, but no exit.
	REQUIRE(g.place_road({ cp.x, cp.y - r + 1 }, { cp.x + 7, cp.y - r + 1 }, "path") > 0);
	CHECK(g.can_place("heavy_hangar", { cp.x + 2, cp.y - r + 2 }, 0).reason == "ERR_NO_EXIT");
	CHECK(g.can_place("garage", { cp.x + 2, cp.y - r + 2 }, 0).reason == "ERR_NO_EXIT");
	// Two free cells in front of the doors: accepted.
	CHECK(g.can_place("garage", { cp.x + 2, cp.y - r + 3 }, 0).valid);
	// A walled pocket (the doors open into a closed box): no way to the post or the map edge.
	Game h;
	const CellPos hp = setupp(h);
	h.complete_research_now("motor_pool");
	const CellPos at{ hp.x + 20, hp.y + 20 };
	REQUIRE(h.build_wall_line({ at.x - 2, at.y - 4 }, { at.x + 5, at.y - 4 }) > 0);
	REQUIRE(h.build_wall_line({ at.x - 2, at.y - 4 }, { at.x - 2, at.y + 5 }) > 0);
	REQUIRE(h.build_wall_line({ at.x + 5, at.y - 4 }, { at.x + 5, at.y + 5 }) > 0);
	REQUIRE(h.build_wall_line({ at.x - 2, at.y + 5 }, { at.x + 5, at.y + 5 }) > 0);
	REQUIRE(h.place_road({ at.x - 1, at.y - 2 }, { at.x + 4, at.y - 2 }, "path") > 0);
	CHECK(h.can_place("garage", at, 0).reason == "ERR_NO_EXIT");
	REQUIRE(h.place("gate", { at.x + 1, at.y - 4 }, 0));
	CHECK(h.can_place("garage", at, 0).valid);
}

TEST_CASE("playtest exits: an unreachable bay is skipped; with none left the convoy parks by the post and arrives") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("heavy_armour");
	add_tents(g, cp, 4);
	g.debug_add_cp(5000.0f);
	const int r = 14;
	ring(g, cp, r);
	REQUIRE(g.place("vehicle_gate", { cp.x - 10, cp.y + r }, 0));
	// A hangar with a good exit, then the cells one in front of its doors become undrivable (the playtest
	// layout was a wall drawn there, now refused with ERR_BLOCKS_EXIT; water stands in for it).
	const CellPos hc{ cp.x + 2, cp.y - r + 3 };
	REQUIRE(g.place_road({ cp.x, cp.y - r + 1 }, { cp.x + 7, cp.y - r + 1 }, "path") > 0);
	REQUIRE(g.place("heavy_hangar", hc, 0));
	CHECK(g.build_wall_line({ cp.x, cp.y - r + 1 }, { cp.x + 7, cp.y - r + 1 }) == 0); // ERR_BLOCKS_EXIT
	for (int x = cp.x; x <= cp.x + 7; ++x) {
		g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, cp.y - r + 1))] = Terrain::Water;
	}
	g.invalidate_vehicle_grid();
	const int hangar = g.struct_at[static_cast<size_t>(g.cell_index(hc))];
	REQUIRE(g.requisition("patrol_4x4"));
	REQUIRE(g.requisition("mrap"));
	CHECK(g.requisition_queue().size() == 2);
	for (const Vehicle &v : g.vehicles()) {
		CHECK(v.bay == -1); // the hangar bays cannot be reached
		CHECK(v.home != hangar);
	}
	const std::vector<GameEvent> evs = runp(g, 120.0f);
	CHECK(countp(evs, GameEvent::VehicleArrived) == 2);
	CHECK(g.requisition_queue().empty()); // both queue places free again
	CHECK(g.convoy_queue().empty());
	const Vec2 park = g.post_parking_point();
	for (const Vehicle &v : g.vehicles()) {
		CHECK_FALSE(v.inbound);
		CHECK_FALSE(v.in_bay);
		CHECK(v.state == VehState::Parked);
		CHECK(d2v(v, park.x, park.y) < 15.0f);
	}
	// A garage with a real exit: a "return" now takes its bays.
	REQUIRE(g.place_road({ cp.x - 6, cp.y + 4 }, { cp.x + 2, cp.y + 4 }, "path") > 0);
	const CellPos gc{ cp.x - 5, cp.y + 5 };
	REQUIRE(g.can_place("garage", gc, 0).valid);
	REQUIRE(g.place("garage", gc, 0));
	for (const Vehicle &v : g.vehicles()) {
		REQUIRE(g.order_vehicle(v.id, "return", {}, {}));
	}
	runp(g, 60.0f);
	for (const Vehicle &v : g.vehicles()) {
		CHECK(v.in_bay);
		CHECK(v.home == g.struct_at[static_cast<size_t>(g.cell_index(gc))]);
	}
}

TEST_CASE("playtest exits: the apron point is clamped onto the map (APC unloading by the south edge)") {
	Game g;
	setupp(g);
	Structure s;
	s.kind = Kind::Garage;
	s.rotation = 4; // doors south
	footprint(Kind::Garage, 4, s.w, s.h);
	s.x = 100;
	s.y = g.terrain.h - s.h; // flush with the south edge
	for (int b = 0; b < VEH_BAYS; ++b) {
		const Vec2 ap = g.apron_point(s, b);
		CHECK(ap.y < g.terrain.h * CELL);
		CHECK(ap.y > 0.0f);
		CHECK(g.bay_apron_cell(s, b) == -1);
	}
	CHECK_FALSE(g.vehicle_exit_ok(s));
	s.rotation = 2; // doors east, by the east edge
	footprint(Kind::Garage, 2, s.w, s.h);
	s.x = g.terrain.w - s.w;
	s.y = 100;
	CHECK(g.apron_point(s, 0).x < g.terrain.w * CELL);
}

// ---------------------------------------------------------------- 2. vehicle-vehicle avoidance

TEST_CASE("playtest avoidance: tank and APC head-on on a road pass each other without overlapping") {
	Game g;
	const CellPos cp = setupp(g);
	const int y = cp.y + 30, x0 = cp.x - 25, x1 = cp.x + 25;
	REQUIRE(g.place_road({ x0 - 5, y }, { x1 + 5, y }, "path") > 0);
	const Vec2 a = cell_center(x0, y), b = cell_center(x1, y);
	const int tank = g.debug_spawn_vehicle(VehicleKind::Mbt, a.x, a.y);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, b.x, b.y);
	REQUIRE(g.order_vehicle(tank, "move", b, {}));
	REQUIRE(g.order_vehicle(apc, "move", a, {}));
	float clear = 0.0f;
	const float t = drive_both(g, tank, apc, 60.0f, clear);
	CHECK(t < 40.0f); // was: pushed each other for about a minute
	CHECK(clear > -0.05f); // hard non-overlap
	CHECK(d2v(*g.vehicle(tank), b.x, b.y) < 5.0f); // each on its own goal, not the wrong side
	CHECK(d2v(*g.vehicle(apc), a.x, a.y) < 5.0f);
}

TEST_CASE("playtest avoidance: head-on in a one-lane cutting, the lower-priority vehicle backs off") {
	Game g;
	const CellPos cp = setupp(g);
	// A corridor 2 cells wide and 24 long between walls, open ground at both ends.
	const int y = cp.y + 30, x0 = cp.x - 12, x1 = cp.x + 12;
	REQUIRE(g.build_wall_line({ x0, y - 1 }, { x1, y - 1 }) > 0);
	REQUIRE(g.build_wall_line({ x0, y + 2 }, { x1, y + 2 }) > 0);
	const Vec2 a = cell_center(x0 - 10, y), b = cell_center(x1 + 10, y);
	const int tank = g.debug_spawn_vehicle(VehicleKind::Mbt, a.x, a.y + 1.0f);
	const int pat = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, b.x, b.y + 1.0f);
	REQUIRE(g.order_vehicle(tank, "move", b, {}));
	REQUIRE(g.order_vehicle(pat, "move", a, {}));
	float clear = 0.0f;
	const float t = drive_both(g, tank, pat, 120.0f, clear);
	CHECK(t < 100.0f);
	CHECK(clear > -0.05f);
	CHECK(d2v(*g.vehicle(tank), b.x, b.y) < 6.0f);
	CHECK(d2v(*g.vehicle(pat), a.x, a.y) < 6.0f);
}

TEST_CASE("playtest avoidance: a vehicle drives around one parked on its road") {
	Game g;
	const CellPos cp = setupp(g);
	const int y = cp.y + 30;
	REQUIRE(g.place_road({ cp.x - 30, y }, { cp.x + 30, y }, "road") == 0); // not researched
	REQUIRE(g.place_road({ cp.x - 30, y }, { cp.x + 30, y }, "path") > 0);
	const Vec2 mid = cell_center(cp.x, y);
	const int parked = g.debug_spawn_vehicle(VehicleKind::Mrap, mid.x, mid.y);
	const Vec2 a = cell_center(cp.x - 25, y), b = cell_center(cp.x + 25, y);
	const int mover = g.debug_spawn_vehicle(VehicleKind::Apc, a.x, a.y);
	REQUIRE(g.order_vehicle(mover, "move", b, {}));
	float clear = 1e9f;
	bool done = false;
	for (int i = 0; i < 30 * 40 && !done; ++i) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			done = done || (e.type == GameEvent::VehicleOrderDone && e.a == mover);
		}
		g.events.clear();
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(done);
	CHECK(clear > -0.05f);
	CHECK(d2v(*g.vehicle(mover), b.x, b.y) < 3.0f);
	CHECK(d2v(*g.vehicle(parked), mid.x, mid.y) < 1.5f); // barely nudged
}

TEST_CASE("playtest avoidance: two patrols on the same road keep patrolling in opposite directions") {
	Game g;
	const CellPos cp = setupp(g);
	const int y = cp.y + 30;
	REQUIRE(g.place_road({ cp.x - 30, y }, { cp.x + 30, y }, "path") > 0);
	const Vec2 a = cell_center(cp.x - 25, y), b = cell_center(cp.x + 25, y);
	const int p1 = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, a.x, a.y);
	const int p2 = g.debug_spawn_vehicle(VehicleKind::Mrap, b.x, b.y);
	REQUIRE(g.order_vehicle(p1, "patrol", a, b));
	REQUIRE(g.order_vehicle(p2, "patrol", b, a));
	int legs1 = 0, legs2 = 0, last1 = 0, last2 = 0;
	float clear = 1e9f;
	for (int i = 0; i < 30 * 120; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		const Vehicle *v1 = g.vehicle(p1), *v2 = g.vehicle(p2);
		legs1 += v1->patrol_leg != last1 ? 1 : 0;
		legs2 += v2->patrol_leg != last2 ? 1 : 0;
		last1 = v1->patrol_leg;
		last2 = v2->patrol_leg;
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(legs1 >= 6); // 100 m legs at 7-9 m/s: about 10 in two minutes
	CHECK(legs2 >= 6);
	CHECK(clear > -0.05f);
	CHECK(g.vehicle(p1)->order == VehOrder::Patrol);
	CHECK(g.vehicle(p2)->order == VehOrder::Patrol);
}

// ---------------------------------------------------------------- 3. vehicle gate

TEST_CASE("playtest vehicle gate: catalogue, placement over 3 wall / free cells, cell info data, rules") {
	Game g;
	const CellPos cp = setupp(g);
	CHECK(kind_from_name("vehicle_gate") == Kind::VehicleGate);
	CHECK(kind_info(Kind::VehicleGate).cost == 60);
	CHECK(kind_info(Kind::VehicleGate).hp == doctest::Approx(1800.0f));
	CHECK(research_for_kind(Kind::VehicleGate) == research_from_id("motor_pool"));
	const int r = 12;
	ring(g, cp, r);
	const CellPos mid{ cp.x, cp.y - r }; // north wall, runs along x
	CHECK(g.can_place("vehicle_gate", mid, 0).reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("motor_pool");
	CHECK(g.can_place("vehicle_gate", mid, 0).valid);
	CHECK(g.can_place("vehicle_gate", { cp.x + r, cp.y }, 2).valid); // east wall, along z
	CHECK(g.can_place("vehicle_gate", { cp.x + 40, cp.y }, 0).valid); // free ground
	CHECK(g.can_place("vehicle_gate", { cp.x, cp.y }, 0).reason == "ERR_OCCUPIED"); // the post
	CHECK(g.can_place("vehicle_gate", { 0, cp.y }, 0).reason == "ERR_OFF_MAP");
	const int mat = g.materials;
	REQUIRE(g.place("vehicle_gate", mid, 0));
	CHECK(g.materials == mat - 60);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(mid))];
	REQUIRE(si >= 0);
	const Structure &s = g.structures[static_cast<size_t>(si)];
	CHECK(s.kind == Kind::VehicleGate);
	CHECK(s.x == mid.x - 1);
	CHECK(s.y == mid.y);
	CHECK(s.w == 3);
	CHECK(s.h == 1);
	CHECK(s.hp == doctest::Approx(1800.0f));
	for (int i = -1; i <= 1; ++i) {
		CHECK(g.struct_at[static_cast<size_t>(g.cell_index({ mid.x + i, mid.y }))] == si);
		CHECK(g.solid_cell(g.cell_index({ mid.x + i, mid.y }))); // blocks line of sight like a gate
		CHECK(g.is_blocked(g.cell_index({ mid.x + i, mid.y }))); // closed: the dead are stopped
	}
	CHECK(Game::vehicle_gate_origin(mid, 0) == CellPos{ mid.x - 1, mid.y });
	CHECK(Game::vehicle_gate_origin(mid, 2) == CellPos{ mid.x, mid.y - 1 });
	// Opens like a gate (toggle on any of its cells); open = passable for the dead and people.
	CHECK(g.toggle_gate({ mid.x + 1, mid.y }));
	runp(g, 2.0f);
	CHECK(s.gate_t == doctest::Approx(1.0f));
	CHECK_FALSE(g.is_blocked(g.cell_index(mid)));
	CHECK(g.survivor_walkable(g.cell_index(mid)));
	// Vertical one on the east wall.
	REQUIRE(g.place("vehicle_gate", { cp.x + r, cp.y }, 2));
	const Structure &e = *g.structure_at({ cp.x + r, cp.y + 1 });
	CHECK(e.kind == Kind::VehicleGate);
	CHECK(e.w == 1);
	CHECK(e.h == 3);
	// Destroyed: three cells of rubble, the wall is breached.
	const int breached = g.walls_breached;
	g.damage_structure(g.struct_at[static_cast<size_t>(g.cell_index({ cp.x + r, cp.y }))], 1e9f);
	CHECK(g.walls_breached == breached + 1);
	CHECK(g.structure_at({ cp.x + r, cp.y - 1 }) == nullptr);
	CHECK(g.structure_at({ cp.x + r, cp.y + 1 }) == nullptr);
}

TEST_CASE("playtest vehicle gate: APC and tank need it (ERR_GATE_TOO_NARROW); light / MRAP use normal gates") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("heavy_armour");
	add_tents(g, cp, 5);
	g.debug_add_cp(5000.0f);
	const int r = 14;
	ring(g, cp, r);
	REQUIRE(g.place("gate", { cp.x + 5, cp.y - r }, 0));
	CHECK(req_reason(g, "patrol_4x4") == "");
	CHECK(req_reason(g, "mrap") == "");
	CHECK(req_reason(g, "apc") == "ERR_GATE_TOO_NARROW");
	CHECK(veh_wide(VehicleKind::Apc));
	CHECK(veh_wide(VehicleKind::Mbt));
	CHECK_FALSE(veh_wide(VehicleKind::Mrap));
	CHECK_FALSE(veh_wide(VehicleKind::Patrol4x4));
	// Orders: an APC inside cannot leave through the narrow gate.
	const Vec2 in = cell_center(cp.x + 5, cp.y - 5), out = cell_center(cp.x + 5, cp.y - r - 15);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, in.x, in.y);
	const int mrap = g.debug_spawn_vehicle(VehicleKind::Mrap, in.x - 6.0f, in.y);
	CHECK(g.check_vehicle_order(apc, "move", out, {}).reason == "ERR_GATE_TOO_NARROW");
	CHECK(g.check_vehicle_order(mrap, "move", out, {}).ok);
	// A vehicle gate in the west wall: the APC routes through its middle cell.
	const CellPos vg{ cp.x - r, cp.y };
	REQUIRE(g.place("vehicle_gate", vg, 2));
	CHECK(req_reason(g, "apc") == "");
	const VehicleOrderCheck chk = g.check_vehicle_order(apc, "move", out, {});
	REQUIRE(chk.ok);
	bool via_middle = false, via_side = false, via_gate = false;
	for (const int32_t c : chk.cells) {
		via_middle = via_middle || c == g.cell_index(vg);
		via_side = via_side || c == g.cell_index({ vg.x, vg.y - 1 }) || c == g.cell_index({ vg.x, vg.y + 1 });
		via_gate = via_gate || c == g.cell_index({ cp.x + 5, cp.y - r });
	}
	CHECK(via_middle);
	CHECK_FALSE(via_side);
	CHECK_FALSE(via_gate);
	// It drives out through it; the gate opens for it and closes again.
	REQUIRE(g.order_vehicle(apc, "move", out, {}));
	bool passed = false;
	for (int i = 0; i < 30 * 60 && !passed; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
		const Vehicle *v = g.vehicle(apc);
		if (static_cast<int>(v->x / CELL) == vg.x && static_cast<int>(v->y / CELL) == vg.y) {
			passed = true;
			CHECK(g.structure_at(vg)->gate_t > 0.85f);
		}
	}
	CHECK(passed);
	runp(g, 40.0f);
	CHECK(d2v(*g.vehicle(apc), out.x, out.y) < 3.0f);
	CHECK_FALSE(g.structure_at(vg)->gate_open);
}

// ---------------------------------------------------------------- 4. bay preference

TEST_CASE("playtest bays: light / medium keep the hangar bays free while a tank needs one") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("heavy_armour");
	REQUIRE(g.place_road({ cp.x - 10, cp.y + 4 }, { cp.x + 14, cp.y + 4 }, "path") > 0);
	REQUIRE(g.place("heavy_hangar", { cp.x + 5, cp.y + 6 }, 0));
	const int hangar = g.struct_at[static_cast<size_t>(g.cell_index({ cp.x + 5, cp.y + 6 }))];
	const Vec2 p = cell_center(cp.x, cp.y - 10);
	// No garage, no tank: a patrol takes a hangar bay.
	const int pat = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	REQUIRE(g.order_vehicle(pat, "return", {}, {}));
	runp(g, 1.0f);
	CHECK(g.vehicle(pat)->home == hangar);
	CHECK(g.vehicle(pat)->bay >= 0);
	// Two tanks on the map: the one free L bay is kept for them; an MRAP parks without a bay.
	g.debug_spawn_vehicle(VehicleKind::Mbt, p.x - 20.0f, p.y);
	g.debug_spawn_vehicle(VehicleKind::Mbt, p.x + 20.0f, p.y);
	const int mrap = g.debug_spawn_vehicle(VehicleKind::Mrap, p.x, p.y - 10.0f);
	REQUIRE(g.order_vehicle(mrap, "return", {}, {}));
	runp(g, 1.0f);
	CHECK(g.vehicle(mrap)->bay == -1);
	// A garage: the MRAP takes an M bay.
	REQUIRE(g.place("garage", { cp.x - 7, cp.y + 6 }, 0));
	REQUIRE(g.order_vehicle(mrap, "return", {}, {}));
	runp(g, 1.0f);
	CHECK(g.vehicle(mrap)->bay >= 0);
	CHECK(g.structures[static_cast<size_t>(g.vehicle(mrap)->home)].kind == Kind::Garage);
}

// ---------------------------------------------------------------- 5. roads on slopes and mines

TEST_CASE("playtest roads: refused on slopes too steep to drive (ERR_STEEP) and on mine cells") {
	Game g;
	const CellPos cp = setupp(g);
	const CellPos hill{ cp.x + 20, cp.y + 20 };
	g.terrain.corner_h[static_cast<size_t>(hill.y * (g.terrain.w + 1) + hill.x + 1)] = 4.0f;
	g.terrain.corner_h[static_cast<size_t>((hill.y + 1) * (g.terrain.w + 1) + hill.x + 1)] = 4.0f;
	g.invalidate_vehicle_grid();
	REQUIRE(g.veh_cell_cost(g.cell_index(hill), -1) < 0.0f); // the routing limit
	RoadCheck rc = g.can_place_road({ hill.x - 3, hill.y }, { hill.x + 3, hill.y }, "path");
	CHECK_FALSE(rc.ok);
	CHECK(rc.reason == "ERR_STEEP");
	CHECK(g.place_road({ hill.x - 3, hill.y }, { hill.x + 3, hill.y }, "path") == 0);
	CHECK(g.can_place_road({ hill.x - 3, hill.y + 3 }, { hill.x + 3, hill.y + 3 }, "path").ok);
	// Mines: armed cells are cleared first.
	g.complete_research_now("minefields");
	g.debug_add_cp(1000.0f);
	const CellPos m{ cp.x - 20, cp.y + 20 };
	REQUIRE(g.place_mines(m, m) == 1);
	rc = g.can_place_road({ m.x - 2, m.y }, { m.x + 2, m.y }, "path");
	CHECK_FALSE(rc.ok);
	CHECK(rc.reason == "ERR_NOT_BUILDABLE");
}

// ---------------------------------------------------------------- 6. staggered convoys

TEST_CASE("playtest convoys: several requisitions in a row queue along the road, not on one spot") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("motor_pool");
	add_tents(g, cp, 5);
	g.debug_add_cp(5000.0f);
	REQUIRE(g.requisition("patrol_4x4"));
	REQUIRE(g.requisition("mrap"));
	REQUIRE(g.requisition("patrol_4x4"));
	const std::vector<Vehicle> &vs = g.vehicles();
	REQUIRE(vs.size() == 3);
	const Vec2 e = g.convoy_entry();
	CHECK(d2v(vs[2], e.x, e.y) < 1.0f); // the newest at the map edge
	for (size_t i = 0; i < vs.size(); ++i) {
		for (size_t j = i + 1; j < vs.size(); ++j) {
			CHECK(std::hypot(vs[i].x - vs[j].x, vs[i].y - vs[j].y) > CONVOY_SPACING_M - CELL);
		}
	}
	float clear = 1e9f;
	int arrived = 0;
	for (int i = 0; i < 30 * 200 && arrived < 3; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		arrived += countp(g.events, GameEvent::VehicleArrived);
		g.events.clear();
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(arrived == 3);
	CHECK(clear > -0.05f);
}

// ---------------------------------------------------------------- 7. fixed time steps

TEST_CASE("playtest fixed steps: vehicles drive the same at dt 0.067, 0.1 and 0.2 s as at 60 fps") {
	float ref = 0.0f;
	for (const float dt : { 1.0f / 60.0f, 0.067f, 0.1f, 0.2f }) {
		Game g;
		const CellPos cp = setupp(g);
		const Vec2 p = cell_center(cp.x + 60, cp.y + 60); // far from the origin: coarser floats
		const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
		const int id2 = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x, p.y + 12.0f);
		REQUIRE(g.order_vehicle(id, "move", Vec2{ p.x + 80.0f, p.y }, {}));
		REQUIRE(g.order_vehicle(id2, "move", Vec2{ p.x + 80.0f, p.y + 12.0f }, {}));
		runp(g, 6.0f, dt);
		const float moved = g.vehicle(id)->x - p.x;
		if (ref == 0.0f) {
			ref = moved;
			CHECK(ref > 30.0f);
		}
		CHECK(moved == doctest::Approx(ref).epsilon(0.08));
		CHECK(g.vehicle(id2)->x - p.x > 15.0f);
		runp(g, 30.0f, dt);
		CHECK(d2v(*g.vehicle(id), p.x + 80.0f, p.y) < 2.0f);
		CHECK(d2v(*g.vehicle(id2), p.x + 80.0f, p.y + 12.0f) < 2.0f);
	}
}

// ---------------------------------------------------------------- 8. bay reports

TEST_CASE("playtest bays report: in_bay / on_apron / bay assignment agree; apron list per building") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("motor_pool");
	REQUIRE(g.place_road({ cp.x - 10, cp.y + 4 }, { cp.x + 14, cp.y + 4 }, "path") > 0);
	REQUIRE(g.place("garage", { cp.x + 5, cp.y + 6 }, 0));
	REQUIRE(g.place("garage", { cp.x + 1, cp.y + 6 }, 0)); // right next to it
	const int g1 = g.struct_at[static_cast<size_t>(g.cell_index({ cp.x + 5, cp.y + 6 }))];
	const int g2 = g.struct_at[static_cast<size_t>(g.cell_index({ cp.x + 1, cp.y + 6 }))];
	std::vector<int> ids;
	for (int i = 0; i < 5; ++i) {
		const Vec2 p = cell_center(cp.x - 12 + i * 6, cp.y - 12);
		ids.push_back(g.debug_spawn_vehicle(i % 2 ? VehicleKind::Mrap : VehicleKind::Patrol4x4, p.x, p.y));
		REQUIRE(g.order_vehicle(ids.back(), "return", {}, {}));
	}
	runp(g, 90.0f);
	int inside = 0, apron = 0;
	for (const int id : ids) {
		const Vehicle &v = *g.vehicle(id);
		CHECK_FALSE((v.in_bay && v.on_apron));
		if (v.in_bay) {
			++inside;
			REQUIRE(v.home >= 0);
			const Structure &s = g.structures[static_cast<size_t>(v.home)];
			CHECK(v.x > s.x * CELL);
			CHECK(v.x < (s.x + s.w) * CELL);
			CHECK(v.y > s.y * CELL);
			CHECK(v.y < (s.y + s.h) * CELL);
			CHECK(g.bay_vehicle(v.home, v.bay) == id);
			CHECK(g.bay_repair(v.home, v.bay) >= 0.0f);
			const std::vector<int> ap = g.apron_vehicles(v.home);
			CHECK(std::find(ap.begin(), ap.end(), id) == ap.end());
		} else {
			apron += v.on_apron ? 1 : 0;
			CHECK(v.bay == -1);
			if (v.on_apron) {
				const std::vector<int> ap = g.apron_vehicles(v.home);
				CHECK(std::find(ap.begin(), ap.end(), id) != ap.end());
			}
		}
	}
	CHECK(inside == 4);
	CHECK(apron == 1);
	CHECK(g.apron_vehicles(g1).size() + g.apron_vehicles(g2).size() == 1);
}

TEST_CASE("playtest avoidance: eight vehicles swap places across one crossing (no overlap, nobody stuck)") {
	Game g;
	const CellPos cp = setupp(g);
	const Vec2 c = cell_center(cp.x + 40, cp.y + 40);
	std::vector<int> ids;
	std::vector<Vec2> goals;
	for (int i = 0; i < 8; ++i) {
		const float a = static_cast<float>(i) * 2.0f * PI / 8.0f;
		const Vec2 p{ c.x + std::cos(a) * 30.0f, c.y + std::sin(a) * 30.0f };
		ids.push_back(g.debug_spawn_vehicle(static_cast<VehicleKind>(i % 4), p.x, p.y));
		goals.push_back(Vec2{ c.x - std::cos(a) * 30.0f, c.y - std::sin(a) * 30.0f });
	}
	for (size_t i = 0; i < ids.size(); ++i) {
		REQUIRE(g.order_vehicle(ids[i], "move", goals[i], {}));
	}
	float clear = 1e9f;
	int done = 0;
	for (int s = 0; s < 30 * 120 && done < 8; ++s) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			done += e.type == GameEvent::VehicleOrderDone && e.key == "move" ? 1 : 0;
		}
		g.events.clear();
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(done == 8);
	CHECK(clear > -0.1f);
	int near_goal = 0;
	for (size_t i = 0; i < ids.size(); ++i) {
		near_goal += d2v(*g.vehicle(ids[i]), goals[i].x, goals[i].y) < 8.0f ? 1 : 0;
	}
	CHECK(near_goal >= 7);
}

// ---------------------------------------------------------------- hull fix: capsule hulls

TEST_CASE("hull fix: capsule hulls match the render sizes; clearance geometry") {
	const float len[VEH_KINDS] = { 4.6f, 5.6f, 6.6f, 7.4f, 7.6f, 7.0f, 7.0f }, beam[VEH_KINDS] = { 2.0f, 2.4f, 2.8f, 3.5f, 2.7f, 2.4f, 2.4f };
	for (int k = 0; k < VEH_KINDS; ++k) {
		const VehicleInfo &vi = vehicle_info(static_cast<VehicleKind>(k));
		CHECK(vi.length == doctest::Approx(len[k]));
		CHECK(vi.beam == doctest::Approx(beam[k]));
		const HullCapsule c = vehicle_hull(static_cast<VehicleKind>(k), 10.0f, 20.0f, 0.0f); // nose towards -y
		CHECK(c.r == doctest::Approx(beam[k] * 0.5f));
		CHECK(c.ay < c.by);
		CHECK(c.ay - c.r == doctest::Approx(20.0f - len[k] * 0.5f)); // nose tip
		CHECK(c.by + c.r == doctest::Approx(20.0f + len[k] * 0.5f)); // tail tip
	}
	// Tank and APC nose to nose along x, 7 m apart: the old circles (2.2 + 1.9) said 2.9 m clear.
	const HullCapsule t = vehicle_hull(VehicleKind::Mbt, 0.0f, 0.0f, yaw_of(1.0f, 0.0f));
	const HullCapsule a = vehicle_hull(VehicleKind::Apc, 7.0f, 0.0f, yaw_of(-1.0f, 0.0f));
	CHECK(hull_clearance(t, a) == doctest::Approx(7.0f - 3.7f - 3.3f).epsilon(0.001));
	// Side by side (parallel, 3.5 m between the centre lines): beam halves 1.75 + 1.4.
	const HullCapsule s = vehicle_hull(VehicleKind::Apc, 0.0f, 3.5f, yaw_of(1.0f, 0.0f));
	float nx = 0.0f, ny = 0.0f;
	CHECK(hull_clearance(t, s, &nx, &ny) == doctest::Approx(3.5f - 1.75f - 1.4f).epsilon(0.001));
	CHECK(ny == doctest::Approx(1.0f));
	CHECK(hull_point_clearance(t, 3.0f, 0.0f) < 0.0f); // 3 m ahead of a tank's centre is under its hull
	CHECK(hull_point_clearance(t, 0.0f, 2.0f) == doctest::Approx(0.25f));
}

TEST_CASE("hull fix: tank and APC head-on keep a clear gap at every step") {
	for (const float dt : { 1.0f / 30.0f, 0.1f }) {
		CAPTURE(dt);
		Game g;
		const CellPos cp = setupp(g);
		const int y = cp.y + 30, x0 = cp.x - 25, x1 = cp.x + 25;
		REQUIRE(g.place_road({ x0 - 5, y }, { x1 + 5, y }, "path") > 0);
		const Vec2 a = cell_center(x0, y), b = cell_center(x1, y);
		const int tank = g.debug_spawn_vehicle(VehicleKind::Mbt, a.x, a.y);
		const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, b.x, b.y);
		REQUIRE(g.order_vehicle(tank, "move", b, {}));
		REQUIRE(g.order_vehicle(apc, "move", a, {}));
		float clear = 0.0f;
		const float t = drive_both(g, tank, apc, 60.0f, clear, dt);
		CHECK(t < 40.0f);
		CHECK(clear >= 0.0f); // capsules: no overlap at any step
		CHECK(clear > 0.5f); // and they pass with air between them (was: > 3 m overlap for > 6 s)
		CHECK(d2v(*g.vehicle(tank), b.x, b.y) < 5.0f);
		CHECK(d2v(*g.vehicle(apc), a.x, a.y) < 5.0f);
	}
}

TEST_CASE("hull fix: four vehicles patrolling one road for two minutes never overlap and keep patrolling") {
	Game g;
	const CellPos cp = setupp(g);
	const int y = cp.y + 30;
	REQUIRE(g.place_road({ cp.x - 32, y }, { cp.x + 32, y }, "path") > 0);
	const Vec2 a = cell_center(cp.x - 25, y), b = cell_center(cp.x + 25, y);
	const Vec2 a2 = cell_center(cp.x - 10, y), b2 = cell_center(cp.x + 10, y);
	std::vector<int> ids;
	ids.push_back(g.debug_spawn_vehicle(VehicleKind::Mbt, a.x, a.y));
	ids.push_back(g.debug_spawn_vehicle(VehicleKind::Apc, b.x, b.y));
	ids.push_back(g.debug_spawn_vehicle(VehicleKind::Mrap, a2.x, a2.y));
	ids.push_back(g.debug_spawn_vehicle(VehicleKind::Patrol4x4, b2.x, b2.y));
	REQUIRE(g.order_vehicle(ids[0], "patrol", a, b));
	REQUIRE(g.order_vehicle(ids[1], "patrol", b, a));
	REQUIRE(g.order_vehicle(ids[2], "patrol", a2, b));
	REQUIRE(g.order_vehicle(ids[3], "patrol", b2, a));
	REQUIRE(min_clearance(g) >= 0.0f);
	std::vector<int> legs(4, 0), last(4, 0);
	float clear = 1e9f;
	for (int i = 0; i < 30 * 120; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		for (size_t k = 0; k < ids.size(); ++k) {
			const Vehicle *v = g.vehicle(ids[k]);
			legs[k] += v->patrol_leg != last[k] ? 1 : 0;
			last[k] = v->patrol_leg;
		}
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(clear >= 0.0f);
	for (size_t k = 0; k < ids.size(); ++k) {
		CAPTURE(k);
		CHECK(legs[k] >= 3); // passing or queueing, nobody gives up
		CHECK(g.vehicle(ids[k])->order == VehOrder::Patrol);
		CHECK_FALSE(g.vehicle(ids[k])->unreachable);
	}
}

TEST_CASE("hull fix: eight vehicles swap places across one crossing with no overlap at any step") {
	Game g;
	const CellPos cp = setupp(g);
	const Vec2 c = cell_center(cp.x + 40, cp.y + 40);
	std::vector<int> ids;
	std::vector<Vec2> goals;
	for (int i = 0; i < 8; ++i) {
		const float a = static_cast<float>(i) * 2.0f * PI / 8.0f;
		const Vec2 p{ c.x + std::cos(a) * 30.0f, c.y + std::sin(a) * 30.0f };
		ids.push_back(g.debug_spawn_vehicle(static_cast<VehicleKind>(i % 4), p.x, p.y));
		goals.push_back(Vec2{ c.x - std::cos(a) * 30.0f, c.y - std::sin(a) * 30.0f });
	}
	for (size_t i = 0; i < ids.size(); ++i) {
		REQUIRE(g.order_vehicle(ids[i], "move", goals[i], {}));
	}
	float clear = 1e9f;
	int done = 0;
	for (int s = 0; s < 30 * 120 && done < 8; ++s) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			done += e.type == GameEvent::VehicleOrderDone && e.key == "move" ? 1 : 0;
		}
		g.events.clear();
		clear = std::min(clear, min_clearance(g));
	}
	CHECK(done == 8);
	CHECK(clear >= 0.0f);
	int near_goal = 0;
	for (size_t i = 0; i < ids.size(); ++i) {
		near_goal += d2v(*g.vehicle(ids[i]), goals[i].x, goals[i].y) < 8.0f ? 1 : 0;
	}
	CHECK(near_goal >= 7);
}

// ---------------------------------------------------------------- hull fix round: gates and garage doors

TEST_CASE("vehicle gate over a normal gate: the gate is replaced and refunded like a demolish") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("motor_pool");
	const int r = 12;
	ring(g, cp, r);
	const CellPos mid{ cp.x, cp.y - r }; // north wall, runs along x
	REQUIRE(g.place("gate", { mid.x + 1, mid.y }, 0)); // the east cell of the vehicle gate
	g.materials = 300; // under the storage cap (refunds are capped)
	const PlaceCheck c = g.can_place("vehicle_gate", mid, 0);
	CHECK(c.valid);
	CHECK(c.cost == VGATE_COST);
	const int mat = g.materials;
	REQUIRE(g.place("vehicle_gate", mid, 0));
	CHECK(g.materials == mat - VGATE_COST + kind_info(Kind::Gate).cost / 2);
	for (int i = -1; i <= 1; ++i) {
		const Structure *s = g.structure_at({ mid.x + i, mid.y });
		REQUIRE(s);
		CHECK(s->kind == Kind::VehicleGate);
	}
	// Gates on the middle cell, or two gates under it, are replaced too.
	REQUIRE(g.place("gate", { cp.x + r, cp.y }, 0));
	REQUIRE(g.place("gate", { cp.x + r, cp.y + 1 }, 0));
	g.materials = 300;
	const int mat2 = g.materials;
	REQUIRE(g.place("vehicle_gate", { cp.x + r, cp.y }, 2));
	CHECK(g.materials == mat2 - VGATE_COST + 2 * (kind_info(Kind::Gate).cost / 2));
	CHECK(g.structure_at({ cp.x + r, cp.y + 1 })->kind == Kind::VehicleGate);
	// Still refused over another vehicle gate or any other structure.
	CHECK(g.can_place("vehicle_gate", { mid.x + 1, mid.y }, 0).reason == "ERR_OCCUPIED");
	CHECK(g.can_place("vehicle_gate", { cp.x, cp.y }, 0).reason == "ERR_OCCUPIED");
}

TEST_CASE("garage doors: nothing but road on the two cells in front of a bay door (ERR_BLOCKS_EXIT)") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("motor_pool");
	g.complete_research_now("minefields");
	const CellPos gc{ cp.x + 20, cp.y + 20 }; // door north at rotation 0: bays in columns x and x + 2
	REQUIRE(g.place_road({ gc.x - 2, gc.y - 2 }, { gc.x - 1, gc.y - 2 }, "path") > 0); // road access, off the exits
	REQUIRE(g.place("garage", gc, 0));
	const Structure &gs = *g.structure_at(gc);
	const int W = g.terrain.w;
	for (int b = 0; b < VEH_BAYS; ++b) {
		const int apron = g.bay_apron_cell(gs, b);
		CHECK(g.bay_exit_cell(apron));
		CHECK(g.bay_exit_cell(apron + W)); // one cell out
	}
	CHECK_FALSE(g.bay_exit_cell(g.cell_index({ gc.x + 1, gc.y - 1 }))); // between the two bays
	CHECK_FALSE(g.bay_exit_cell(g.cell_index({ gc.x, gc.y - 3 })));
	const CellPos d1{ gc.x, gc.y - 1 }; // right in front of bay 0
	CHECK(g.can_place("mg_nest", d1, 0).reason == "ERR_BLOCKS_EXIT");
	CHECK(g.can_place("pole", { gc.x + 2, gc.y - 1 }, 0).reason == "ERR_BLOCKS_EXIT");
	g.complete_research_now("drones");
	CHECK(g.can_place("drone_station", { gc.x + 2, gc.y - 2 }, 0).reason == "ERR_BLOCKS_EXIT"); // 2 x 2 footprint over two exits
	CHECK(g.can_place("drone_station", { gc.x + 3, gc.y - 3 }, 0).valid); // just beside them
	CHECK(g.can_place("vehicle_gate", { gc.x + 1, gc.y - 1 }, 0).reason == "ERR_BLOCKS_EXIT");
	const WallPreview wp = g.preview_wall_line({ gc.x - 3, gc.y - 1 }, { gc.x + 5, gc.y - 1 });
	CHECK_FALSE(wp.valid);
	CHECK(wp.reason == "ERR_BLOCKS_EXIT");
	CHECK(g.build_wall_line({ gc.x - 3, gc.y - 1 }, { gc.x + 5, gc.y - 1 }) == 0);
	// Beside the doors is fine; roads are fine on the exit cells.
	CHECK(g.can_place("pole", { gc.x + 1, gc.y - 1 }, 0).valid);
	CHECK(g.can_place("pole", { gc.x + 4, gc.y - 1 }, 0).valid);
	CHECK(g.can_place_road(d1, { gc.x + 2, gc.y - 1 }, "path").ok);
	// Mines skip the exit cells.
	const MineCheck m = g.can_place_mines({ gc.x - 1, gc.y - 1 }, { gc.x + 3, gc.y - 1 }); // 5 cells, 2 of them exits
	CHECK(m.ok);
	CHECK(m.count == 3);
	CHECK(g.place_mines({ gc.x - 1, gc.y - 1 }, { gc.x + 3, gc.y - 1 }) == 3);
	CHECK(g.mine_at(g.cell_index(d1)) == 0);
	// Demolishing the garage frees the cells.
	REQUIRE(g.demolish(gc));
	CHECK_FALSE(g.bay_exit_cell(g.cell_index(d1)));
	CHECK(g.can_place("pole", d1, 0).valid);
}

// ---------------------------------------------------------------- SecPiet 3f review

// A crowd swapping sides through the one-lane middle of a vehicle gate used to cycle for ever: backing
// off and driving back up to the blocker counted as progress (block rounds reset), and a vehicle steering
// to and fro beside a blocker counted as neither blocked nor stuck. Those on its route held the gate open,
// through the night. Now every vehicle ends up moving on or holding (bounded), and the gate shuts.
TEST_CASE("SecPiet 3f: a crowd swapping sides through one vehicle gate settles; the gate shuts again") {
	for (const int n : { 8, 12 }) {
		CAPTURE(n);
		Game g;
		const CellPos cp = setupp(g);
		g.complete_research_now("heavy_armour");
		const int wy = cp.y - 12;
		REQUIRE(g.build_wall_line({ cp.x - 40, wy }, { cp.x + 40, wy }) > 0);
		REQUIRE(g.place("vehicle_gate", { cp.x, wy }, 0));
		std::vector<int> ids;
		for (int i = 0; i < n; ++i) {
			const Vec2 p = cell_center(cp.x - 10 + (i / 2) * 4, i % 2 ? wy - 8 : wy + 8);
			ids.push_back(g.debug_spawn_vehicle(static_cast<VehicleKind>(i % 4), p.x, p.y));
		}
		for (int i = 0; i < n; ++i) {
			REQUIRE(g.order_vehicle(ids[static_cast<size_t>(i)], "move", cell_center(cp.x - 10 + (i / 2) * 4, i % 2 ? wy + 8 : wy - 8), {}));
		}
		bool settled = false;
		for (int s = 0; s < 30 * 400 && !settled; ++s) {
			g.step(1.0f / 30.0f);
			g.horde.clear();
			g.events.clear();
			settled = true;
			for (const Vehicle &v : g.vehicles()) {
				settled = settled && (!v.has_goal || v.arrived);
				CHECK(v.block_rounds <= VEH_BLOCK_ROUNDS_MAX + 1);
			}
		}
		CHECK(settled);
		runp(g, 10.0f);
		CHECK_FALSE(g.structure_at({ cp.x, wy })->gate_open);
		// A new order gets fresh rounds (the counters used to carry over: the next block gave up at once).
		for (const int id : ids) {
			const Vehicle &v = *g.vehicle(id);
			if (v.unreachable) {
				REQUIRE(g.order_vehicle(id, "move", Vec2{ v.x + 4.0f, v.y }, {}));
				CHECK(v.block_replans == 0);
				CHECK(v.block_rounds == 0);
				break;
			}
		}
	}
}

// Steering past / backing off from another vehicle picked points by cell_of, which clamps onto the map:
// at the map edge a vehicle drove up to 6 m off it (cells x < 0 for every unclamped position cast).
TEST_CASE("SecPiet 3f: a vehicle yielding at the map edge stays on the map") {
	for (const float y0 : { 0.5f, 1.1f, 1.7f }) {
		for (int kb = 0; kb < 4; ++kb) {
			CAPTURE(y0);
			CAPTURE(kb);
			Game g;
			setupp(g);
			const int a = g.debug_spawn_vehicle(VehicleKind::Mrap, 0.5f, y0);
			const int b = g.debug_spawn_vehicle(static_cast<VehicleKind>(kb), 3.0f, y0 + 0.3f);
			REQUIRE(g.order_vehicle(a, "move", Vec2{ 30.0f, 1.0f }, {}));
			REQUIRE(g.order_vehicle(b, "move", Vec2{ 0.5f, 0.5f }, {}));
			float worst = 1e9f;
			for (int s = 0; s < 30 * 40; ++s) {
				g.step(1.0f / 30.0f);
				g.horde.clear();
				g.events.clear();
				for (const Vehicle &v : g.vehicles()) {
					worst = std::min(worst, std::min(v.x, v.y));
				}
			}
			CHECK(worst >= 0.0f);
		}
	}
}

// Turn-taking at a one-lane gate (SecPiet's design note): 8+ vehicles swapping sides through the middle
// lane of one vehicle gate used to give up (unreachable) instead of taking turns. Now the lane is held by one
// direction at a time; the others wait at the holding line, and they all get through.
TEST_CASE("gate lanes: twelve vehicles swapping sides through one vehicle gate take turns and all get through") {
	for (const float dt : { 1.0f / 30.0f, 0.1f }) {
		for (const int n : { 8, 12 }) {
			CAPTURE(dt);
			CAPTURE(n);
			Game g;
			const CellPos cp = setupp(g);
			g.complete_research_now("heavy_armour");
			const int wy = cp.y - 12;
			REQUIRE(g.build_wall_line({ cp.x - 40, wy }, { cp.x + 40, wy }) > 0);
			REQUIRE(g.place("vehicle_gate", { cp.x, wy }, 0));
			const int gc = g.cell_index(Game::vehicle_gate_origin({ cp.x, wy }, 0));
			std::vector<int> ids;
			std::vector<Vec2> goals;
			for (int i = 0; i < n; ++i) {
				const Vec2 p = cell_center(cp.x - 10 + (i / 2) * 4, i % 2 ? wy - 8 : wy + 8);
				ids.push_back(g.debug_spawn_vehicle(static_cast<VehicleKind>(i % 4), p.x, p.y));
				goals.push_back(cell_center(cp.x - 10 + (i / 2) * 4, i % 2 ? wy + 8 : wy - 8));
			}
			for (int i = 0; i < n; ++i) {
				REQUIRE(g.order_vehicle(ids[static_cast<size_t>(i)], "move", goals[static_cast<size_t>(i)], {}));
			}
			bool settled = false, both_ways = false, waited = false;
			float clear = 1e9f, t = 0.0f;
			while (t < 300.0f && !settled) {
				g.step(dt);
				g.horde.clear();
				g.events.clear();
				t += dt;
				settled = true;
				int side = 0;
				for (const Vehicle &v : g.vehicles()) {
					settled = settled && (!v.has_goal || v.arrived);
					if (v.lane_cell == gc) {
						both_ways = both_ways || (side != 0 && v.lane_side != side);
						side = v.lane_side;
					}
					waited = waited || v.lane_wait_cell == gc;
				}
				clear = std::min(clear, min_clearance(g));
			}
			CHECK(settled);
			CHECK(t < 150.0f);
			CHECK(waited); // somebody waited for the lane
			CHECK_FALSE(both_ways); // never both directions in the lane at once
			CHECK(clear >= 0.0f);
			for (size_t i = 0; i < ids.size(); ++i) {
				CAPTURE(i);
				const Vehicle &v = *g.vehicle(ids[i]);
				CHECK_FALSE(v.unreachable);
				CHECK(d2v(v, goals[i].x, goals[i].y) < 8.0f);
				CHECK(v.lane_cell == -1);
				CHECK(v.lane_wait_cell == -1);
			}
			runp(g, 10.0f);
			CHECK_FALSE(g.structure_at({ cp.x, wy })->gate_open);
		}
	}
}
// Bay fix (GPU check of 2d84cd7): after a few sorties with 8 vehicles one stood still inside its own garage
// / hangar between the bays (pushed off its bay lane by the neighbour bay's longer hull), unreachable, losing
// condition, holding the bays; the others queued for the one vehicle gate until they gave up. Now: no
// vehicle-vehicle collision on a bay lane, a route starts from inside a garage / hangar, the gate lane is
// taken in line, and every sortie ends with all 8 in their bays, none ever unreachable.
TEST_CASE("bay fix: eight vehicles with matching bays sortie out through one vehicle gate and back four times") {
	for (const float dt : { 1.0f / 30.0f, 1.0f / 60.0f, 0.1f }) {
		CAPTURE(dt);
		Game g;
		const CellPos cp = setupp(g);
		g.complete_research_now("heavy_armour");
		// Two garages and two hangars in a row, doors north onto one road; a ring with one vehicle gate.
		const int ry = cp.y + 14;
		REQUIRE(g.place_road({ cp.x - 14, ry }, { cp.x + 16, ry }, "path") > 0);
		REQUIRE(g.place("garage", { cp.x - 12, ry + 2 }, 0));
		REQUIRE(g.place("garage", { cp.x - 6, ry + 2 }, 0));
		REQUIRE(g.place("heavy_hangar", { cp.x, ry + 2 }, 0));
		REQUIRE(g.place("heavy_hangar", { cp.x + 7, ry + 2 }, 0));
		ring(g, cp, 24);
		REQUIRE(g.place("vehicle_gate", { cp.x, cp.y - 24 }, 0));
		const VehicleKind kinds[8] = { VehicleKind::Patrol4x4, VehicleKind::Mrap, VehicleKind::Apc, VehicleKind::Mrap, VehicleKind::Mbt,
			VehicleKind::Mbt, VehicleKind::Apc, VehicleKind::Mbt };
		std::vector<int> ids;
		for (int i = 0; i < 8; ++i) {
			const Vec2 p = cell_center(cp.x - 14 + i * 4, ry - 8);
			ids.push_back(g.debug_spawn_vehicle(kinds[i], p.x, p.y));
			REQUIRE(g.order_vehicle(ids.back(), "return", {}, {}));
		}
		bool ever_unreachable = false;
		auto all_home = [&](float limit) {
			for (float t = 0.0f; t < limit; t += dt) {
				g.step(dt);
				g.horde.clear();
				g.events.clear();
				bool ok = true;
				for (const Vehicle &v : g.vehicles()) {
					ok = ok && v.in_bay;
					ever_unreachable = ever_unreachable || v.unreachable;
				}
				if (ok) {
					return true;
				}
			}
			return false;
		};
		REQUIRE(all_home(120.0f));
		std::vector<std::pair<int, int>> bays;
		for (const int id : ids) {
			bays.emplace_back(g.vehicle(id)->home, g.vehicle(id)->bay);
			CHECK(bays.back().second >= 0); // 8 bays for 8 vehicles: every one has its own
		}
		for (int round = 0; round < 4; ++round) {
			CAPTURE(round);
			g.fuel = g.fuel_cap(); // no "low" return
			g.ammo = g.ammo_cap();
			for (int i = 0; i < 8; ++i) {
				const Vec2 tgt = cell_center(cp.x - 6 + (i % 4) * 4 + round * 3, cp.y - 45 - (i / 4) * 4);
				REQUIRE(g.order_vehicle(ids[static_cast<size_t>(i)], "sortie", tgt, {}));
			}
			runp(g, 2.0f); // all out of their bays
			CHECK(all_home(200.0f));
			CHECK_FALSE(ever_unreachable);
			for (size_t i = 0; i < ids.size(); ++i) {
				const Vehicle &v = *g.vehicle(ids[i]);
				CHECK(v.in_bay);
				CHECK(v.home == bays[i].first); // the same bays every time
				CHECK(v.bay == bays[i].second);
			}
		}
	}
}

// Bay fix: a vehicle standing inside a garage between the two bays (not parked in one) had no route at all
// (every cell round it is building): orders failed, a return stood there unreachable. Now it drives straight
// out of the doors; one that stands still in there anyway is put in its bay / on the apron.
TEST_CASE("bay fix: a vehicle inside a garage but not in a bay drives out on a new order and parks on return") {
	Game g;
	const CellPos cp = setupp(g);
	g.complete_research_now("heavy_armour");
	const int ry = cp.y + 14;
	REQUIRE(g.place_road({ cp.x - 14, ry }, { cp.x + 16, ry }, "path") > 0);
	REQUIRE(g.place("garage", { cp.x - 6, ry + 2 }, 0));
	const Structure &gar = *g.structure_at({ cp.x - 6, ry + 2 });
	const Vec2 mid = gar.center();
	// A move order from inside: accepted, and it gets there.
	const int a = g.debug_spawn_vehicle(VehicleKind::Mrap, mid.x, mid.y);
	REQUIRE(g.vehicle(a));
	const Vec2 tgt = cell_center(cp.x + 8, ry - 6);
	CHECK(g.check_vehicle_order(a, "move", tgt, {}).ok);
	REQUIRE(g.order_vehicle(a, "move", tgt, {}));
	runp(g, 30.0f);
	CHECK_FALSE(g.vehicle(a)->unreachable);
	CHECK(d2v(*g.vehicle(a), tgt.x, tgt.y) < 4.0f);
	// A return from inside: parks in a bay of the garage.
	const int b = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, mid.x, mid.y);
	REQUIRE(g.order_vehicle(b, "return", {}, {}));
	runp(g, 30.0f);
	CHECK(g.vehicle(b)->in_bay);
	CHECK_FALSE(g.vehicle(b)->unreachable);
	REQUIRE(g.vehicle(b)->home >= 0);
	CHECK(&g.structures[static_cast<size_t>(g.vehicle(b)->home)] == &gar);
	// Holding in there (spawned with no order): after VEH_BAY_STUCK_S it is put on the apron, out of the way.
	const int c = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, mid.x + 0.5f, mid.y + 0.5f);
	REQUIRE(g.bay_building_at(g.vehicle(c)->x, g.vehicle(c)->y) >= 0);
	runp(g, VEH_BAY_STUCK_S + 2.0f);
	CHECK(g.bay_building_at(g.vehicle(c)->x, g.vehicle(c)->y) < 0);
}

// Order retry round (GPU recheck of 4cb562b): all 8 vehicles ordered out at once from 2 garages + 2 hangars
// through one vehicle gate; in 9 of 35 runs one was still inside the walls after 4 min, unreachable (it had
// given up in the crowd at the gate). Now a move / sortie / patrol that gave up while its target is still
// reachable on the map plans again every VEH_RETURN_RETRY_S, and all 8 get out.
TEST_CASE("order retry: eight vehicles ordered out of their bays at once all get out through one vehicle gate") {
	for (const float dt : { 1.0f / 30.0f, 1.0f / 60.0f, 0.1f }) {
		// Targets 6 m apart just 12 m beyond the wall (the crowd at the gate made some give up: fails without
		// the retry), and spread out further on.
		for (const auto &layout : { std::pair<int, int>{ 3, 6 }, std::pair<int, int>{ 6, 18 } })
		for (const char *order : { "sortie", "move" }) {
			const int sp = layout.first, dy = layout.second;
			CAPTURE(dt);
			CAPTURE(sp);
			CAPTURE(order);
			Game g;
			const CellPos cp = setupp(g);
			g.complete_research_now("heavy_armour");
			const int ry = cp.y + 14;
			REQUIRE(g.place_road({ cp.x - 14, ry }, { cp.x + 16, ry }, "path") > 0);
			REQUIRE(g.place("garage", { cp.x - 12, ry + 2 }, 0));
			REQUIRE(g.place("garage", { cp.x - 6, ry + 2 }, 0));
			REQUIRE(g.place("heavy_hangar", { cp.x, ry + 2 }, 0));
			REQUIRE(g.place("heavy_hangar", { cp.x + 7, ry + 2 }, 0));
			ring(g, cp, 24);
			REQUIRE(g.place("vehicle_gate", { cp.x, cp.y - 24 }, 0));
			const VehicleKind kinds[8] = { VehicleKind::Patrol4x4, VehicleKind::Mrap, VehicleKind::Apc, VehicleKind::Mrap, VehicleKind::Mbt,
				VehicleKind::Mbt, VehicleKind::Apc, VehicleKind::Mbt };
			std::vector<int> ids;
			for (int i = 0; i < 8; ++i) {
				const Vec2 p = cell_center(cp.x - 14 + i * 4, ry - 8);
				ids.push_back(g.debug_spawn_vehicle(kinds[i], p.x, p.y));
				REQUIRE(g.order_vehicle(ids.back(), "return", {}, {}));
			}
			runp(g, 120.0f);
			for (const int id : ids) {
				REQUIRE(g.vehicle(id)->in_bay);
			}
			g.fuel = g.fuel_cap();
			g.ammo = g.ammo_cap();
			std::vector<Vec2> tgts;
			for (int i = 0; i < 8; ++i) {
				tgts.push_back(cell_center(cp.x - (3 * sp) / 2 + (i % 4) * sp, cp.y - 24 - dy - (i / 4) * sp));
				REQUIRE(g.order_vehicle(ids[static_cast<size_t>(i)], order, tgts.back(), {}));
			}
			// Out = beyond the ring (north of the wall line), within 180 s.
			const float wall_y = static_cast<float>(cp.y - 24) * CELL;
			float t = 0.0f;
			bool out = false;
			while (t < 180.0f && !out) {
				g.step(dt);
				g.horde.clear();
				g.events.clear();
				t += dt;
				out = true;
				for (const Vehicle &v : g.vehicles()) {
					out = out && v.y < wall_y - 2.0f;
				}
			}
			CHECK(out);
			for (size_t i = 0; i < ids.size(); ++i) {
				CAPTURE(i);
				const Vehicle &v = *g.vehicle(ids[i]);
				CHECK(v.y < wall_y - 2.0f);
			}
		}
	}
}

TEST_CASE("tanks drive straight through forest and flatten it; a 4x4 goes round") {
	Game g;
	const CellPos cp = setupp(g);
	// A forest belt north of the post, 40 cells long and 6 deep, with a way round at both ends.
	const int y0 = cp.y - 26, y1 = cp.y - 21;
	for (int y = y0; y <= y1; ++y) {
		for (int x = cp.x - 20; x <= cp.x + 20; ++x) {
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Forest;
		}
	}
	++g.trees_version;
	g.rebuild_flow();
	const Vec2 from{ (cp.x + 0.5f) * CELL, (y1 + 5.5f) * CELL }, to{ (cp.x + 0.5f) * CELL, (y0 - 6.5f) * CELL };
	auto forest_left = [&]() {
		int n = 0;
		for (int y = y0; y <= y1; ++y) {
			for (int x = cp.x - 2; x <= cp.x + 2; ++x) {
				n += g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] == Terrain::Forest ? 1 : 0;
			}
		}
		return n;
	};
	// The 4x4 routes round the belt (forest costs it double) and fells nothing.
	const int car = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, from.x, from.y);
	REQUIRE(car >= 0);
	REQUIRE(g.order_vehicle(car, "move", to, to));
	runp(g, 60.0f);
	CHECK(forest_left() == 30);
	// The tank goes straight through and leaves a lane of stumps.
	const int tank = g.debug_spawn_vehicle(VehicleKind::Mbt, from.x + 0.5f, from.y);
	REQUIRE(tank >= 0);
	REQUIRE(g.order_vehicle(tank, "move", to, to));
	const uint32_t tv0 = g.trees_version;
	float max_dx = 0.0f;
	for (int i = 0; i < 90 * 30; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
		const Vehicle *v = g.vehicle(tank);
		REQUIRE(v);
		if (v->y < (y1 + 1) * CELL && v->y > y0 * CELL) {
			max_dx = std::max(max_dx, std::fabs(v->x - from.x));
		}
	}
	CHECK(max_dx < 4.0f * CELL); // through the belt, not round its end 20 cells away
	CHECK(forest_left() <= 30 - 12); // a lane two cells wide (the hull is 3.6 m)
	CHECK(g.trees_version > tv0); // flattened cells reach the caches (batched)
	const int mid = g.terrain.idx(cp.x, (y0 + y1) / 2);
	CHECK(g.clearing_at(mid) == 2); // stumps
	const Vehicle *v = g.vehicle(tank);
	CHECK(std::hypot(v->x - to.x, v->y - to.y) < 4.0f * CELL);
}
