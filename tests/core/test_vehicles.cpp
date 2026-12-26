// Step 3f (docs/ARCHITECTURE.md "Step 3f contract: vehicles outside the fort and roads"): roads and
// paths, garages / heavy hangars, vehicle requisitions and road convoys, A* routing, orders, the APC
// and its squad, weapons, fuel, headlights, the dead vs vehicles, crushing, fog vision, resets.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run(Game &g, float seconds, bool clear_horde = false) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear_horde) {
			g.horde.clear();
		}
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

const GameEvent *find(const std::vector<GameEvent> &evs, GameEvent::Type t, const char *key = nullptr) {
	for (const GameEvent &e : evs) {
		if (e.type == t && (!key || e.key == key)) {
			return &e;
		}
	}
	return nullptr;
}

// The whole map: flat open grass at height 0 (no water, houses, trees or bridges).
void flat_world(Game &g) {
	g.terrain.plant = CoalPlant(); // a flat test range: no coal plant garrison next to it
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

CellPos setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	flat_world(g);
	g.materials = 100000;
	g.set_auto_repair(false);
	g.set_fog_of_war(false);
	g.events.clear();
	return g.command_post_cell();
}

Vec2 centre(int x, int y) { return cell_center(x, y); }

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s != nullptr);
	return *s;
}

int frozen(Game &g, float x, float y) { return g.horde.spawn(x, y, 0.0f, 7u); }

RequisitionView req(const Game &g, const char *id) {
	for (const RequisitionView &r : g.requisitions()) {
		if (std::string(r.id) == id) {
			return r;
		}
	}
	return RequisitionView{ "", 0, 0, false, "", "" };
}

// Beds for crews: tents west of the post.
void add_beds(Game &g, CellPos cp, int tents) {
	for (int i = 0; i < tents; ++i) {
		REQUIRE(g.place("tent", { cp.x - 8, cp.y - 6 + i * 3 }, 0));
	}
}

// A garage south-east of the post with a path in front of its doors (door north, rotation 0).
CellPos add_garage(Game &g, CellPos cp) {
	const CellPos at_cell{ cp.x + 4, cp.y + 5 };
	REQUIRE(g.place_road({ cp.x + 1, cp.y + 4 }, { cp.x + 9, cp.y + 4 }, "path") > 0);
	REQUIRE(g.can_place("garage", at_cell, 0).valid);
	REQUIRE(g.place("garage", at_cell, 0));
	return at_cell;
}

float dist(const Vehicle &v, float x, float y) { return std::hypot(v.x - x, v.y - y); }

} // namespace

// ---------------------------------------------------------------- research + catalogue

TEST_CASE("vehicles: research nodes, vehicle catalogue, building kinds") {
	CHECK(RESEARCH_COUNT == 55); // drone thermal: + 1; outposts: + 2; coal plant: + grid_repair, coal_power; petrol: + fuel_runs; illumination: + 2; air support: + heli_payload (appended after the vehicle nodes); building levels: + 8; artillery: + 2; air wing: + attack_helicopters, airfield, gunship; jet strikes: + jet_strikes, fuel_air_bomb; MLRS: + mlrs, laser_designation
	const int mp = research_from_id("motor_pool"), pr = research_from_id("paved_roads"), ha = research_from_id("heavy_armour");
	REQUIRE(mp >= 0);
	REQUIRE(pr >= 0);
	REQUIRE(ha >= 0);
	CHECK(std::string(research_info(mp).branch) == "construction");
	CHECK(research_info(mp).cost == 30);
	CHECK(research_info(mp).hours == doctest::Approx(3.0f));
	CHECK(research_info(mp).prereq == -1);
	CHECK(research_info(pr).cost == 20);
	CHECK(research_info(pr).prereq == mp);
	CHECK(std::string(research_info(ha).branch) == "defence");
	CHECK(research_info(ha).cost == 80);
	CHECK(research_info(ha).hours == doctest::Approx(5.0f));
	CHECK(research_info(ha).prereq == mp);
	CHECK(research_info(ha).prereq2 == research_from_id("wall_t4"));
	CHECK(research_for_kind(Kind::Garage) == mp);
	CHECK(research_for_kind(Kind::HeavyHangar) == ha);
	CHECK(kind_from_name("garage") == Kind::Garage);
	CHECK(kind_from_name("heavy_hangar") == Kind::HeavyHangar);
	CHECK(kind_info(Kind::Garage).cost == 120);
	CHECK(kind_info(Kind::Garage).hp == doctest::Approx(300.0f));
	CHECK(kind_info(Kind::Garage).w == 3);
	CHECK(kind_info(Kind::Garage).h == 4);
	CHECK(kind_info(Kind::HeavyHangar).cost == 260);
	CHECK(kind_info(Kind::HeavyHangar).w == 4);
	CHECK(kind_info(Kind::HeavyHangar).h == 5);
	const char *ids[5] = { "patrol_4x4", "mrap", "apc", "mbt", "mlrs" };
	const int cps[5] = { 90, 160, 220, 400, 350 };
	const int crews[5] = { 2, 3, 3, 4, 3 };
	const float hps[5] = { 400, 900, 1300, 4000, 600 };
	Game g;
	setup(g);
	for (int i = 0; i < 5; ++i) {
		const VehicleInfo &vi = vehicle_info(static_cast<VehicleKind>(i));
		CHECK(std::string(vi.id) == ids[i]);
		CHECK(vi.cp == cps[i]);
		CHECK(vi.crew == crews[i]);
		CHECK(vi.hp == doctest::Approx(hps[i]));
		CHECK(vehicle_kind_from_id(ids[i]) == i);
		const RequisitionView r = req(g, ids[i]);
		CHECK(r.cost == cps[i]); // the requisition table agrees with the vehicle table
		CHECK(r.soldiers == crews[i]);
		CHECK(std::string(r.reason) == "ERR_NOT_RESEARCHED");
		CHECK(std::string(r.required) == (i == 4 ? "mlrs" : (i == 3 ? "heavy_armour" : "motor_pool")));
	}
	CHECK(vehicle_kind_from_id("tank") == -1);
	// Queueing heavy_armour from scratch takes motor_pool and the wall chain to tier 4.
	g.rp = 10000.0f;
	CHECK(g.queue_research("heavy_armour"));
	CHECK(g.research_queue().size() == 5); // wall_t2, wall_t3, wall_t4, motor_pool, heavy_armour
}

// ---------------------------------------------------------------- roads

TEST_CASE("roads: path / road placement, cost, upgrade, refusals, ERR_ROAD, removal") {
	Game g;
	const CellPos cp = setup(g);
	g.materials = 1000;
	const CellPos a{ cp.x + 5, cp.y - 10 }, b{ cp.x + 14, cp.y - 10 };
	RoadCheck c = g.can_place_road(a, b, "path");
	CHECK(c.ok);
	CHECK(c.count == 10);
	CHECK(c.cost == 10);
	const uint32_t ver = g.roads_version();
	CHECK(g.place_road(a, b, "path") == 10);
	CHECK(g.materials == 990);
	CHECK(g.road_cells() == 10);
	CHECK(g.roads_version() != ver);
	CHECK(g.road_at(g.cell_index(a)) == ROAD_PATH);
	// Same again: nothing to do.
	c = g.can_place_road(a, b, "path");
	CHECK_FALSE(c.ok);
	CHECK(c.count == 0);
	CHECK(c.reason.empty());
	// Asphalt needs paved_roads.
	c = g.can_place_road(a, b, "road");
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.required == "paved_roads");
	g.complete_research_now("paved_roads");
	c = g.can_place_road(a, { cp.x + 16, cp.y - 10 }, "road");
	CHECK(c.ok);
	CHECK(c.count == 12);
	CHECK(c.cost == 10 * 2 + 2 * 3); // upgrade = the difference
	CHECK(g.place_road(a, { cp.x + 16, cp.y - 10 }, "road") == 12);
	CHECK(g.road_at(g.cell_index(a)) == ROAD_ROAD);
	CHECK(g.road_cells() == 12);
	CHECK(g.can_place_road(a, b, "bogus").reason == "ERR_UNKNOWN_KIND");
	// Water, structures and the map edge are refused.
	g.terrain.cells[static_cast<size_t>(g.cell_index({ cp.x + 5, cp.y - 14 }))] = Terrain::Water;
	CHECK(g.can_place_road({ cp.x + 3, cp.y - 14 }, { cp.x + 8, cp.y - 14 }, "path").reason == "ERR_NOT_BUILDABLE");
	g.terrain.bridge[static_cast<size_t>(g.cell_index({ cp.x + 5, cp.y - 14 }))] = 1; // a bridge is already road
	c = g.can_place_road({ cp.x + 3, cp.y - 14 }, { cp.x + 8, cp.y - 14 }, "path");
	CHECK(c.ok);
	CHECK(c.count == 5);
	REQUIRE(g.place("generator", { cp.x + 5, cp.y - 16 }, 0));
	CHECK(g.can_place_road({ cp.x + 3, cp.y - 16 }, { cp.x + 8, cp.y - 16 }, "path").reason == "ERR_OCCUPIED");
	CHECK(g.can_place_road({ 2, 5 }, { -5, 5 }, "path").reason == "ERR_OFF_MAP");
	// Forest is cleared.
	const CellPos f{ cp.x + 5, cp.y - 18 };
	g.terrain.cells[static_cast<size_t>(g.cell_index(f))] = Terrain::Forest;
	CHECK(g.place_road(f, f, "path") == 1);
	CHECK(g.terrain.at(f.x, f.y) == Terrain::Grass);
	// Structures refuse road cells (ERR_ROAD); walls and gates go across.
	CHECK(g.can_place("generator", { cp.x + 7, cp.y - 10 }, 0).reason == "ERR_ROAD");
	CHECK(g.can_place("tent", { cp.x + 7, cp.y - 11 }, 0).reason == "ERR_ROAD");
	const WallPreview wp = g.preview_wall_line({ cp.x + 7, cp.y - 12 }, { cp.x + 7, cp.y - 8 });
	CHECK(wp.valid);
	REQUIRE(g.build_wall_line({ cp.x + 7, cp.y - 12 }, { cp.x + 7, cp.y - 8 }) == 5);
	CHECK(g.road_at(g.cell_index({ cp.x + 7, cp.y - 10 })) == ROAD_ROAD); // kept under the wall
	CHECK(g.place("gate", { cp.x + 7, cp.y - 10 }, 0));
	// Map roads count as road but stay buildable (only player roads refuse).
	g.terrain.cells[static_cast<size_t>(g.cell_index({ cp.x - 20, cp.y }))] = Terrain::Road;
	CHECK(g.road_at(g.cell_index({ cp.x - 20, cp.y })) == ROAD_ROAD);
	CHECK(g.can_place("generator", { cp.x - 20, cp.y }, 0).valid);
	// Removal (player roads only, no refund).
	const int mat = g.materials;
	CHECK(g.can_remove_road(a, b).count == 10); // the cell under the gate keeps its road too
	CHECK(g.remove_road(a, b) == 10);
	CHECK(g.materials == mat);
	CHECK(g.road_at(g.cell_index(a)) == 0);
	CHECK(g.remove_road(a, b) == 0);
	// Hostile input: huge cells, empty kinds.
	CHECK(g.can_place_road({ INT32_MAX, 0 }, { INT32_MIN, 7 }, "path").reason == "ERR_OFF_MAP");
	CHECK(g.place_road({ cp.x, cp.y }, { cp.x, cp.y }, std::string(100, 'x')) == 0);
	CHECK(g.remove_road({ INT32_MAX, INT32_MAX }, { -1, -1 }) == 0);
}

// ---------------------------------------------------------------- buildings

TEST_CASE("vehicle buildings: research, road access, bays, power") {
	Game g;
	const CellPos cp = setup(g);
	const CellPos gc{ cp.x + 4, cp.y + 5 };
	CHECK(g.can_place("garage", gc, 0).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.can_place("garage", gc, 0).required == "motor_pool");
	g.complete_research_now("motor_pool");
	CHECK(g.can_place("garage", gc, 0).reason == "ERR_NO_ROAD_ACCESS");
	// A path two cells in front of the doors (door north at rotation 0) is enough.
	REQUIRE(g.place_road({ cp.x + 3, cp.y + 3 }, { cp.x + 9, cp.y + 3 }, "path") > 0);
	CHECK(g.can_place("garage", gc, 0).valid);
	// The doors facing south (rotation 4) see no road.
	CHECK(g.can_place("garage", gc, 4).reason == "ERR_NO_ROAD_ACCESS");
	REQUIRE(g.place("garage", gc, 0));
	const Structure &s = at(g, gc);
	CHECK(s.w == 3);
	CHECK(s.h == 4);
	CHECK(s.hp == doctest::Approx(300.0f));
	CHECK(g.is_blocked(g.cell_index(gc))); // the dead attack it like any building
	for (int b = 0; b < VEH_BAYS; ++b) {
		float yaw = 1.0f;
		const Vec2 p = g.bay_point(s, b, &yaw);
		CHECK(p.x > s.x * CELL);
		CHECK(p.x < (s.x + s.w) * CELL);
		CHECK(p.y > s.y * CELL);
		CHECK(p.y < (s.y + s.h) * CELL);
		CHECK(yaw == doctest::Approx(0.0f)); // nose out, north
		const Vec2 ap = g.apron_point(s, b);
		CHECK(ap.y < s.y * CELL); // in front of the doors
	}
	CHECK(g.bay_fits(s, VehicleKind::Mrap));
	CHECK_FALSE(g.bay_fits(s, VehicleKind::Mbt));
	// Heavy hangar: heavy_armour; fits the tank.
	CHECK(g.can_place("heavy_hangar", { cp.x + 10, cp.y + 5 }, 0).reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("heavy_armour");
	REQUIRE(g.place_road({ cp.x + 9, cp.y + 3 }, { cp.x + 15, cp.y + 3 }, "path") > 0);
	REQUIRE(g.place("heavy_hangar", { cp.x + 10, cp.y + 5 }, 0));
	CHECK(g.bay_fits(at(g, { cp.x + 10, cp.y + 5 }), VehicleKind::Mbt));
}

TEST_CASE("bays: a vehicle returns to a free bay, is repaired there (materials), apron when full") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // repair is limited by materials on purpose
	g.complete_research_now("heavy_armour");
	const CellPos gc = add_garage(g, cp);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, (cp.x + 6) * CELL, (cp.y - 6) * CELL);
	CHECK(g.order_vehicle(id, "return", {}, {}));
	std::vector<GameEvent> evs = run(g, 20.0f, true);
	const Vehicle *v = g.vehicle(id);
	REQUIRE(v);
	CHECK(v->in_bay);
	CHECK(v->home == g.struct_at[static_cast<size_t>(g.cell_index(gc))]);
	CHECK(v->state == VehState::Parked);
	REQUIRE(find(evs, GameEvent::VehicleOrderDone, "return"));
	CHECK(g.bay_vehicle(v->home, v->bay) == id);
	// Repair: 2 % per in-game minute, 1 material per 5 %.
	g.vehicle_mut(id)->hp = 200.0f;
	const int mat = g.materials;
	run(g, 10.0f, true); // 17.5 in-game minutes: +35 % (140 HP)
	CHECK(g.vehicle(id)->hp == doctest::Approx(340.0f).epsilon(0.05));
	CHECK(mat - g.materials >= 7); // 35 % = 7 x 5 %, paid ahead per 5 %
	CHECK(mat - g.materials <= 8);
	CHECK(g.bay_repair(v->home, v->bay) == doctest::Approx(g.vehicle(id)->hp / 400.0f));
	// No materials: no repair.
	g.materials = 0;
	const float hp = g.vehicle(id)->hp;
	run(g, 5.0f, true);
	CHECK(g.vehicle(id)->hp <= hp + 400.0f * 0.05f + 0.1f); // at most what was already paid for
	// Two more vehicles: one takes the second bay, the third parks on the apron and wears.
	g.materials = 100000;
	const int id2 = g.debug_spawn_vehicle(VehicleKind::Mrap, (cp.x + 2) * CELL, (cp.y - 6) * CELL);
	const int id3 = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, (cp.x + 10) * CELL, (cp.y - 6) * CELL);
	CHECK(g.order_vehicle(id2, "return", {}, {}));
	CHECK(g.order_vehicle(id3, "return", {}, {}));
	run(g, 25.0f, true);
	CHECK(g.vehicle(id2)->in_bay);
	CHECK_FALSE(g.vehicle(id3)->in_bay);
	CHECK(g.vehicle(id3)->on_apron);
	CHECK(g.vehicle(id3)->state == VehState::Parked);
	const float hp3 = g.vehicle(id3)->hp;
	run(g, 34.3f, true); // about an in-game hour: -1 %
	CHECK(g.vehicle(id3)->hp == doctest::Approx(hp3 - 4.0f).epsilon(0.01));
}

// ---------------------------------------------------------------- requisitions + convoy

TEST_CASE("vehicle requisitions: reasons ERR_NO_BAY_TYPE, ERR_NO_GATE, beds, CP, shared queue") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("heavy_armour");
	g.set_survivor_arrivals(false);
	g.add_survivor();
	g.add_survivor();
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_NO_BEDS"); // 8 survivors, 8 beds
	add_beds(g, cp, 4);
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_NO_CP");
	CHECK(std::string(req(g, "mbt").reason) == "ERR_NO_BAY_TYPE");
	g.debug_add_cp(5000.0f);
	CHECK(req(g, "patrol_4x4").available);
	// A closed ring without a gate: no way in.
	const int r = 14;
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_NO_GATE");
	REQUIRE(g.place("gate", { cp.x + 3, cp.y - r }, 0));
	CHECK(req(g, "patrol_4x4").available);
	// Crew beds are reserved while the convoy drives; the queue is shared with the helicopter (max 4).
	const int beds = g.free_beds();
	CHECK(g.requisition("patrol_4x4"));
	CHECK(g.free_beds() == beds - 2);
	CHECK(g.requisition_queue().size() == 1);
	CHECK(g.convoy_queue().size() == 1);
	CHECK(g.requisition("rifle_squad"));
	CHECK(g.requisition("mrap"));
	// Playtest: the APC is too wide for a normal gate; a vehicle gate in the ring lets it in.
	CHECK(std::string(req(g, "apc").reason) == "ERR_GATE_TOO_NARROW");
	REQUIRE(g.place("vehicle_gate", { cp.x - 4, cp.y - r }, 0));
	CHECK(g.requisition("apc"));
	CHECK(g.requisition_queue().size() == 4);
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_QUEUE_FULL");
	CHECK_FALSE(g.requisition("patrol_4x4"));
	// The helicopter flies the squad, not the vehicles.
	CHECK(g.troop_flight().phase == 1);
	CHECK(std::string(requisition_id(g.troop_flight_squad_kind())) == "rifle_squad");
	CHECK(g.vehicles().size() == 3);
	for (const Vehicle &v : g.vehicles()) {
		CHECK(v.inbound);
		CHECK(v.state == VehState::Inbound);
	}
	CHECK(g.vehicle_count() == 0);
	CHECK_FALSE(g.requisition(std::string(100, 'a')));
}

TEST_CASE("convoy: from the map edge through the gate into the garage bay") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	add_beds(g, cp, 3);
	g.debug_add_cp(1000.0f);
	const CellPos gc = add_garage(g, cp);
	const int r = 14;
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
	const CellPos gate{ cp.x + 5, cp.y - r };
	REQUIRE(g.place("gate", gate, 0));
	const int soldiers = g.soldier_count();
	REQUIRE(g.requisition("patrol_4x4"));
	REQUIRE(g.vehicles().size() == 1);
	const int id = g.vehicles()[0].id;
	const Vec2 entry = g.convoy_entry();
	CHECK(dist(g.vehicles()[0], entry.x, entry.y) < 1.0f);
	CHECK((entry.x < 2.0f * CELL || entry.y < 2.0f * CELL || entry.x > (g.terrain.w - 2) * CELL || entry.y > (g.terrain.h - 2) * CELL));
	CHECK(g.soldier_count() == soldiers); // not here yet
	bool through_gate = false;
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 * 150 && !find(evs, GameEvent::VehicleArrived); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		const Vehicle *v = g.vehicle(id);
		REQUIRE(v);
		if (static_cast<int>(v->x / CELL) == gate.x && static_cast<int>(v->y / CELL) == gate.y) {
			through_gate = true;
			CHECK(at(g, gate).gate_open);
		}
	}
	REQUIRE(find(evs, GameEvent::VehicleArrived));
	CHECK(find(evs, GameEvent::VehicleArrived)->a == id);
	CHECK(through_gate);
	const Vehicle *v = g.vehicle(id);
	CHECK(v->in_bay);
	CHECK_FALSE(v->inbound);
	CHECK(v->home == g.struct_at[static_cast<size_t>(g.cell_index(gc))]);
	CHECK(g.requisition_queue().empty());
	CHECK(g.convoy_queue().empty());
	CHECK(g.vehicle_count() == 1);
	CHECK(g.soldier_count() == soldiers + 2); // the crew counts as soldiers now
	const GameEvent *inb = find(evs, GameEvent::RequisitionInbound);
	(void)inb; // sent at the requisition (before this loop), see the previous test
	// The gate closes again behind it.
	run(g, 5.0f, true);
	CHECK_FALSE(at(g, gate).gate_open);
}

TEST_CASE("convoy: requisition_inbound with an ETA estimate") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	add_beds(g, cp, 3);
	g.debug_add_cp(1000.0f);
	add_garage(g, cp);
	REQUIRE(g.requisition("mrap"));
	const GameEvent *e = find(g.events, GameEvent::RequisitionInbound);
	REQUIRE(e);
	CHECK(e->key == "mrap");
	CHECK(e->f > 5.0f);
	CHECK(e->f < 200.0f);
}

// ---------------------------------------------------------------- routing

TEST_CASE("routing: cost table, water and bridges, slopes, mines, walls and gates") {
	Game g;
	const CellPos cp = setup(g);
	const int c0 = g.cell_index({ cp.x + 10, cp.y + 10 });
	CHECK(g.veh_cell_cost(c0, -1) == doctest::Approx(1.0f));
	g.terrain.cells[static_cast<size_t>(c0)] = Terrain::Sand;
	CHECK(g.veh_cell_cost(c0, -1) == doctest::Approx(1.0f / 0.9f));
	g.terrain.cells[static_cast<size_t>(c0)] = Terrain::Forest;
	CHECK(g.veh_cell_cost(c0, -1) == doctest::Approx(2.0f));
	g.terrain.cells[static_cast<size_t>(c0)] = Terrain::Road;
	CHECK(g.veh_cell_cost(c0, -1) == doctest::Approx(1.0f / 1.7f));
	g.terrain.cells[static_cast<size_t>(c0)] = Terrain::Grass;
	REQUIRE(g.place_road({ cp.x + 10, cp.y + 10 }, { cp.x + 10, cp.y + 10 }, "path") == 1);
	CHECK(g.veh_cell_cost(c0, -1) == doctest::Approx(1.0f / 1.3f));
	g.terrain.cells[static_cast<size_t>(c0 + 1)] = Terrain::House;
	CHECK(g.veh_cell_cost(c0 + 1, -1) < 0.0f);

	// A river across the map with one bridge: the route uses the bridge.
	const int ry = cp.y + 20;
	for (int x = 0; x < g.terrain.w; ++x) {
		g.terrain.cells[static_cast<size_t>(g.cell_index({ x, ry }))] = Terrain::Water;
	}
	const CellPos bridge{ cp.x + 30, ry };
	g.terrain.bridge[static_cast<size_t>(g.cell_index(bridge))] = 1;
	g.invalidate_vehicle_grid(); // terrain edited directly
	std::vector<int32_t> route;
	const Vec2 s = centre(cp.x, ry - 5), t = centre(cp.x, ry + 5);
	REQUIRE(g.veh_route(s.x, s.y, g.cell_index({ cp.x, ry + 5 }), -1, route));
	CHECK(std::find(route.begin(), route.end(), g.cell_index(bridge)) != route.end());
	for (const int32_t c : route) {
		CHECK((g.terrain.cells[static_cast<size_t>(c)] != Terrain::Water || g.terrain.bridge[static_cast<size_t>(c)]));
	}
	(void)t;
	// No bridge: unreachable.
	g.terrain.bridge[static_cast<size_t>(g.cell_index(bridge))] = 0;
	g.invalidate_vehicle_grid();
	CHECK_FALSE(g.veh_route(s.x, s.y, g.cell_index({ cp.x, ry + 5 }), -1, route));
	g.terrain.bridge[static_cast<size_t>(g.cell_index(bridge))] = 1;
	g.invalidate_vehicle_grid();

	// A steep bank (> 25 degrees) is impassable; a gentle one is not.
	const CellPos hill{ cp.x - 20, cp.y - 20 };
	g.terrain.corner_h[static_cast<size_t>(hill.y * (g.terrain.w + 1) + hill.x + 1)] = 3.0f;
	g.terrain.corner_h[static_cast<size_t>((hill.y + 1) * (g.terrain.w + 1) + hill.x + 1)] = 3.0f;
	CHECK(g.veh_cell_cost(g.cell_index(hill), -1) < 0.0f);
	g.terrain.corner_h[static_cast<size_t>(hill.y * (g.terrain.w + 1) + hill.x + 1)] = 0.5f;
	g.terrain.corner_h[static_cast<size_t>((hill.y + 1) * (g.terrain.w + 1) + hill.x + 1)] = 0.5f;
	CHECK(g.veh_cell_cost(g.cell_index(hill), -1) > 0.0f);

	// Armed mines are avoided: a minefield across a corridor between two walls.
	g.complete_research_now("minefields");
	const int mx = cp.x - 30;
	REQUIRE(g.build_wall_line({ mx - 6, cp.y - 40 }, { mx - 6, cp.y - 30 }) > 0);
	REQUIRE(g.build_wall_line({ mx + 6, cp.y - 40 }, { mx + 6, cp.y - 30 }) > 0);
	REQUIRE(g.place_mines({ mx - 5, cp.y - 36 }, { mx + 3, cp.y - 34 }) > 0);
	const Vec2 ms = centre(mx, cp.y - 40), mt = centre(mx, cp.y - 30);
	REQUIRE(g.veh_route(ms.x, ms.y, g.cell_index({ mx, cp.y - 30 }), -1, route));
	for (const int32_t c : route) {
		CHECK(g.mine_at(c) != 1);
	}
	(void)mt;
	// Walls are impassable, gates are not.
	const CellPos w{ cp.x + 20, cp.y - 20 };
	REQUIRE(g.build_wall_line(w, w) == 1);
	CHECK(g.veh_cell_cost(g.cell_index(w), -1) < 0.0f);
	REQUIRE(g.place("gate", w, 0));
	CHECK(g.veh_cell_cost(g.cell_index(w), -1) == doctest::Approx(1.0f / 1.7f));
	// Roads are preferred: a long straight road beats a shorter grass line.
	g.complete_research_now("paved_roads");
	const int ry2 = cp.y - 50;
	REQUIRE(g.place_road({ cp.x - 10, ry2 - 2 }, { cp.x + 10, ry2 - 2 }, "road") > 0);
	const Vec2 rs = centre(cp.x - 10, ry2);
	REQUIRE(g.veh_route(rs.x, rs.y, g.cell_index({ cp.x + 10, ry2 }), -1, route));
	int on_road = 0;
	for (const int32_t c : route) {
		on_road += g.road_at(c) == ROAD_ROAD ? 1 : 0;
	}
	CHECK(on_road >= 15);
}

// ---------------------------------------------------------------- orders

TEST_CASE("orders: reasons, move (done), patrol a<->b, guard, return") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 home = centre(cp.x + 10, cp.y + 10);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, home.x, home.y);
	CHECK(g.check_vehicle_order(999, "move", home, home).reason == "ERR_UNKNOWN_VEHICLE");
	CHECK(g.check_vehicle_order(id, "fly", home, home).reason == "ERR_UNKNOWN_ORDER");
	CHECK(g.check_vehicle_order(id, "move", Vec2{ -5.0f, 3.0f }, home).reason == "ERR_OFF_MAP");
	CHECK(g.check_vehicle_order(id, "move", Vec2{ std::numeric_limits<float>::quiet_NaN(), 3.0f }, home).reason == "ERR_OFF_MAP");
	CHECK(g.check_vehicle_order(id, "load", home, Vec2{ 1.0f, 0.0f }).reason == "ERR_NOT_APC");
	// A point inside a lake: unreachable.
	const CellPos lake{ cp.x + 40, cp.y + 40 };
	for (int y = lake.y - 6; y <= lake.y + 6; ++y) {
		for (int x = lake.x - 6; x <= lake.x + 6; ++x) {
			g.terrain.cells[static_cast<size_t>(g.cell_index({ x, y }))] = Terrain::Water;
		}
	}
	CHECK(g.check_vehicle_order(id, "move", centre(lake.x, lake.y), home).reason == "ERR_NO_ROUTE");
	const float fuel = g.fuel;
	g.fuel = 0.0f;
	CHECK(g.check_vehicle_order(id, "move", centre(cp.x + 20, cp.y), home).reason == "ERR_NO_FUEL");
	CHECK(g.check_vehicle_order(id, "return", home, home).ok);
	g.fuel = fuel;
	// Move: route preview, then the done signal on arrival.
	const Vec2 m = centre(cp.x + 30, cp.y + 10);
	const VehicleOrderCheck chk = g.check_vehicle_order(id, "move", m, home);
	CHECK(chk.ok);
	CHECK_FALSE(chk.route.empty());
	CHECK(g.order_vehicle(id, "move", m, home));
	std::vector<GameEvent> evs = run(g, 10.0f, true);
	CHECK(dist(*g.vehicle(id), m.x, m.y) < 2.0f);
	REQUIRE(find(evs, GameEvent::VehicleOrderDone, "move"));
	CHECK(g.fuel < fuel); // driving burns the global pool
	// Patrol: visits both ends.
	const Vec2 pa = centre(cp.x + 30, cp.y + 30), pb = centre(cp.x + 10, cp.y + 30);
	CHECK(g.order_vehicle(id, "patrol", pa, pb));
	bool near_a = false, near_b_after = false;
	for (int i = 0; i < 30 * 40; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		const Vehicle *v = g.vehicle(id);
		near_a = near_a || dist(*v, pa.x, pa.y) < 2.0f;
		near_b_after = near_b_after || (near_a && dist(*v, pb.x, pb.y) < 2.0f);
	}
	CHECK(near_a);
	CHECK(near_b_after);
	CHECK(g.vehicle(id)->order == VehOrder::Patrol);
	// Guard: holds within 15 m of the point.
	const Vec2 gp = centre(cp.x - 20, cp.y + 10);
	CHECK(g.order_vehicle(id, "guard", gp, home));
	run(g, 15.0f, true);
	CHECK(dist(*g.vehicle(id), gp.x, gp.y) < GUARD_VEH_R);
	CHECK(g.vehicle(id)->speed < 0.5f);
	// Return without a garage: parks by the post.
	CHECK(g.order_vehicle(id, "return", {}, {}));
	evs = run(g, 15.0f, true);
	CHECK(find(evs, GameEvent::VehicleOrderDone, "return"));
	CHECK(g.vehicle(id)->state == VehState::Parked);
	// Hostile input.
	CHECK_FALSE(g.order_vehicle(id, std::string(50, 'm'), m, m));
	CHECK_FALSE(g.order_vehicle(-7, "move", m, m));
	CHECK_FALSE(g.set_vehicle_lights(12345, true));
}

TEST_CASE("orders: sortie drives out, fights, returns to the bay after 20 quiet seconds") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	add_garage(g, cp);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mrap, centre(cp.x + 6, cp.y + 2).x, centre(cp.x + 6, cp.y + 2).y);
	CHECK(g.order_vehicle(id, "return", {}, {}));
	run(g, 10.0f, true);
	REQUIRE(g.vehicle(id)->in_bay);
	const Vec2 target = centre(cp.x + 40, cp.y - 20);
	CHECK(g.order_vehicle(id, "sortie", target, {}));
	// A few walkers out there.
	for (int i = 0; i < 4; ++i) {
		frozen(g, target.x + 20.0f + i, target.y + 5.0f);
	}
	const int kills = g.zombies_killed;
	bool reached = false;
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 * 90 && !find(evs, GameEvent::VehicleOrderDone, "sortie"); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		reached = reached || dist(*g.vehicle(id), target.x, target.y) < 3.0f;
	}
	CHECK(reached);
	CHECK(g.zombies_killed >= kills + 4);
	REQUIRE(find(evs, GameEvent::VehicleOrderDone, "sortie"));
	CHECK(g.vehicle(id)->in_bay);
	CHECK(g.vehicle(id)->order == VehOrder::Return);
}

// ---------------------------------------------------------------- APC + squad

TEST_CASE("APC: load a squad, drive, unload; squad orders work again; reasons") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 p = centre(cp.x + 10, cp.y + 10);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, p.x, p.y);
	const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 12.0f, p.y);
	const int far_sq = g.debug_spawn_squad(SquadKind::Sniper, p.x + 100.0f, p.y + 60.0f);
	CHECK(g.check_vehicle_order(apc, "unload", p, p).reason == "ERR_EMPTY");
	CHECK(g.check_vehicle_order(apc, "load", p, Vec2{ static_cast<float>(far_sq), 0.0f }).reason == "ERR_SQUAD_FAR");
	CHECK(g.check_vehicle_order(apc, "load", p, Vec2{ 999.0f, 0.0f }).reason == "ERR_UNKNOWN_SQUAD");
	CHECK(g.check_vehicle_order(apc, "load", p, Vec2{ std::numeric_limits<float>::infinity(), 0.0f }).reason == "ERR_UNKNOWN_SQUAD");
	REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
	run(g, 0.2f, true);
	CHECK(g.vehicle(apc)->state == VehState::Loading);
	std::vector<GameEvent> evs = run(g, 20.0f, true);
	REQUIRE(find(evs, GameEvent::VehicleOrderDone, "load"));
	const Squad *q = g.squad(sq);
	REQUIRE(q);
	CHECK(q->aboard);
	CHECK(g.vehicle(apc)->squad_aboard == sq);
	for (const Soldier &so : q->soldiers) {
		CHECK(so.inside);
		CHECK(so.aboard);
	}
	CHECK(g.check_order(sq, "return", {}, {}).reason == "ERR_ABOARD");
	CHECK(g.check_vehicle_order(apc, "load", p, Vec2{ static_cast<float>(far_sq), 0.0f }).reason == "ERR_FULL");
	// Drive with the squad.
	const Vec2 m = centre(cp.x + 35, cp.y + 10);
	REQUIRE(g.order_vehicle(apc, "move", m, {}));
	run(g, 15.0f, true);
	q = g.squad(sq);
	CHECK(dist(*g.vehicle(apc), m.x, m.y) < 2.5f);
	for (const Soldier &so : q->soldiers) {
		CHECK(std::hypot(so.x - g.vehicle(apc)->x, so.y - g.vehicle(apc)->y) < 0.5f);
	}
	// Unload at the current spot.
	REQUIRE(g.order_vehicle(apc, "unload", {}, {}));
	q = g.squad(sq);
	CHECK_FALSE(q->aboard);
	CHECK(q->vehicle == 0);
	CHECK(g.vehicle(apc)->squad_aboard == 0);
	for (const Soldier &so : q->soldiers) {
		CHECK_FALSE(so.inside);
		CHECK(std::hypot(so.x - g.vehicle(apc)->x, so.y - g.vehicle(apc)->y) < 4.0f);
	}
	run(g, 1.0f, true);
	CHECK(g.order_squad(sq, "return", {}, {}));
	// Orders on a destroyed vehicle.
	g.ammo = 0; // nobody shoots the walker
	g.vehicle_mut(apc)->hp = 1.0f;
	frozen(g, g.vehicle(apc)->x + 2.0f, g.vehicle(apc)->y);
	run(g, 3.0f);
	CHECK(g.check_vehicle_order(apc, "move", m, m).reason == "ERR_DESTROYED");
}

// ---------------------------------------------------------------- weapons

TEST_CASE("weapons: .50 cal kills seen walkers and uses ammo; no fire at unseen walkers; LOS") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	const Vec2 p = centre(cp.x + 40, cp.y + 40);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	CHECK(g.vehicle(id)->state == VehState::Parked);
	for (int i = 0; i < 5; ++i) {
		frozen(g, p.x + 30.0f, p.y + static_cast<float>(i) * 1.5f);
	}
	const int ammo = g.ammo;
	run(g, 6.0f);
	CHECK(g.horde.alive_count == 0);
	CHECK(g.zombies_killed == 5);
	CHECK(g.ammo < ammo);
	// Fog: a walker at 60 m by day (vision 40 m), nothing else lights it: no fire.
	g.set_fog_of_war(true);
	const int j = frozen(g, p.x + 60.0f, p.y);
	g.rebuild_visibility();
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(j)));
	const int ammo2 = g.ammo;
	run(g, 3.0f);
	CHECK(g.ammo == ammo2);
	CHECK(g.horde.alive[static_cast<size_t>(j)]);
	// Within its 40 m vision it is seen and shot.
	g.horde.x[static_cast<size_t>(j)] = p.x + 35.0f;
	run(g, 5.0f);
	CHECK_FALSE(g.horde.alive[static_cast<size_t>(j)]);
	// Line of sight: a solid wall (tier 4) between: no shots.
	g.set_fog_of_war(false);
	g.complete_research_now("wall_t4");
	const int wx = static_cast<int>((p.x + 10.0f) / CELL);
	REQUIRE(g.build_wall_line({ wx, cp.y + 30 }, { wx, cp.y + 50 }, 4) > 0);
	const int k = frozen(g, p.x + 25.0f, p.y);
	const int ammo3 = g.ammo;
	run(g, 3.0f);
	CHECK(g.horde.alive[static_cast<size_t>(k)]);
	CHECK(g.ammo == ammo3);
	// Out of ammo: no fire.
	g.horde.clear();
	g.ammo = 0;
	frozen(g, p.x - 20.0f, p.y);
	run(g, 2.0f);
	CHECK(g.horde.alive_count == 1);
	CHECK(g.ammo == 0);
}

TEST_CASE("weapons: tank HE splash kills a group, minimum range 15 m (coax inside it), APC 30 mm splash") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	const Vec2 p = centre(cp.x + 40, cp.y + 40);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x, p.y);
	REQUIRE(id > 0);
	// Close walker (10 m): only the coax fires at it.
	const int close = frozen(g, p.x, p.y + 10.0f);
	bool main_close = false, coax = false;
	for (int i = 0; i < 30 * 9; ++i) { // the turret needs 4.5 s to turn round
		g.step(1.0f / 30.0f);
		for (const ShotEvent &s : g.shots) {
			if (s.source == ShotEvent::Vehicle && s.turret == id) {
				main_close = main_close || s.tier == 2;
				coax = coax || s.tier == 3;
			}
		}
		g.shots.clear();
		g.events.clear();
	}
	CHECK_FALSE(main_close);
	CHECK(coax);
	CHECK_FALSE(g.horde.alive[static_cast<size_t>(close)]);
	// A tight group at 50 m: one shell takes several.
	g.horde.clear();
	g.vehicle_mut(id)->cooldown = 0.0f;
	for (int i = 0; i < 6; ++i) {
		frozen(g, p.x + 50.0f + static_cast<float>(i % 3), p.y + static_cast<float>(i / 3));
	}
	const int ammo = g.ammo;
	int shells = 0;
	for (int i = 0; i < 30 * 6 && shells == 0; ++i) {
		g.step(1.0f / 30.0f);
		for (const ShotEvent &s : g.shots) {
			shells += s.source == ShotEvent::Vehicle && s.tier == 2 ? 1 : 0;
		}
		g.shots.clear();
		g.events.clear();
	}
	CHECK(shells == 1);
	CHECK(g.horde.alive_count == 0);
	CHECK(ammo - g.ammo == AMMO_PER_SHOT[2]);
	CHECK(g.vehicle(id)->gun_flash > 0.0f);
	bool tank_noise = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		tank_noise = tank_noise || std::string(n.kind) == "tank_gun";
	}
	CHECK(tank_noise);
	// APC: 30 mm splash 2.5 m.
	g.horde.clear();
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, p.x - 40.0f, p.y);
	frozen(g, p.x - 70.0f, p.y);
	frozen(g, p.x - 70.0f, p.y + 1.0f);
	run(g, 4.0f);
	CHECK(g.horde.alive_count == 0);
	(void)apc;
}

// ---------------------------------------------------------------- fuel + lights

TEST_CASE("fuel: driving uses the pool; out of fuel stops (return limps at 30 %), out_of_fuel once") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 p = centre(cp.x + 20, cp.y + 20);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x, p.y);
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 80, cp.y + 20), {}));
	const float f0 = g.fuel;
	run(g, 3.4f, true); // 0.1 in-game hour: 1.2 L moving (less while it speeds up)
	CHECK(f0 - g.fuel > 0.6f);
	CHECK(f0 - g.fuel < 1.4f);
	g.fuel = 0.05f;
	std::vector<GameEvent> evs = run(g, 2.0f, true);
	CHECK(g.fuel == 0.0f);
	CHECK(count(evs, GameEvent::OutOfFuel) == 1);
	CHECK(g.vehicle(id)->speed == doctest::Approx(0.0f));
	CHECK(g.check_vehicle_order(id, "move", p, p).reason == "ERR_NO_FUEL");
	REQUIRE(g.order_vehicle(id, "return", {}, {}));
	run(g, 6.0f, true); // turns round first
	CHECK(g.vehicle(id)->speed > 0.5f);
	CHECK(g.vehicle(id)->speed < 8.0f * 0.3f + 0.1f);
}

TEST_CASE("headlights: night speed, light attractor and lure, vision") {
	Game g;
	const CellPos cp = setup(g);
	g.clock.minutes = 22.0f * 60.0f; // night
	const Vec2 p = centre(cp.x + 40, cp.y + 40);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	CHECK_FALSE(g.vehicle(id)->lights); // blackout by default
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 90, cp.y + 40), {}));
	run(g, 3.0f, true);
	const float dark_speed = g.vehicle(id)->speed;
	CHECK(dark_speed == doctest::Approx(7.0f * 0.7f).epsilon(0.05));
	CHECK(g.set_vehicle_lights(id, true));
	run(g, 1.0f, true);
	CHECK(g.vehicle(id)->speed == doctest::Approx(7.0f).epsilon(0.05));
	// Attractor and lure: a walker 15 m away drifts toward the lit vehicle.
	REQUIRE(g.order_vehicle(id, "move", Vec2{ g.vehicle(id)->x, g.vehicle(id)->y }, {}));
	run(g, 1.0f, true);
	const int before = g.attractor_count();
	const Vehicle *v = g.vehicle(id);
	g.ammo = 0; // it must not shoot the walker
	const int j = frozen(g, v->x + 15.0f, v->y);
	run(g, 0.1f);
	CHECK(g.attractor_count() >= 1);
	const float d0 = std::hypot(g.horde.x[static_cast<size_t>(j)] - v->x, g.horde.y[static_cast<size_t>(j)] - v->y);
	run(g, 3.0f);
	const float d1 = std::hypot(g.horde.x[static_cast<size_t>(j)] - v->x, g.horde.y[static_cast<size_t>(j)] - v->y);
	CHECK(d1 < d0 - 1.0f);
	(void)before;
	// Vision: 45 m with lights at night, 25 m without.
	g.set_fog_of_war(true);
	g.set_vehicle_lights(id, false);
	g.horde.clear();
	g.set_fog_of_war(true);
	const int w = frozen(g, v->x, v->y + 38.0f);
	g.rebuild_visibility();
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(w)));
	g.set_vehicle_lights(id, true);
	g.rebuild_visibility();
	CHECK(g.walker_seen(static_cast<size_t>(w)));
}

// ---------------------------------------------------------------- the dead vs vehicles

TEST_CASE("the dead: bite vehicles (armour), destroy them, crew lost, wreck stays 60 s") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	const Vec2 p = centre(cp.x + 40, cp.y + 40);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	g.ammo = 0; // it cannot shoot back
	const int soldiers = g.soldier_count();
	CHECK(soldiers == 2);
	for (int i = 0; i < 4; ++i) {
		const float a = static_cast<float>(i) * PI * 0.5f;
		frozen(g, p.x + std::cos(a) * 1.5f, p.y + std::sin(a) * 1.5f); // hull capsule 2.0 m wide: within 0.6 m of it
	}
	run(g, 10.0f);
	// 4 walkers x 3 HP/s x (1 - 0.2) x 10 s = 96.
	CHECK(g.vehicle(id)->hp == doctest::Approx(400.0f - 96.0f).epsilon(0.03));
	CHECK(g.vehicle(id)->contacts == 4);
	g.vehicle_mut(id)->hp = 5.0f;
	std::vector<GameEvent> evs = run(g, 2.0f);
	REQUIRE(find(evs, GameEvent::VehicleLost));
	CHECK(find(evs, GameEvent::VehicleLost)->name == "Patrol 1");
	CHECK(g.vehicle(id)->state == VehState::Destroyed);
	CHECK(g.vehicle(id)->crew.empty());
	CHECK(g.soldier_count() == 0);
	CHECK(g.vehicle_count() == 0);
	bool wreck_noise = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		wreck_noise = wreck_noise || std::string(n.kind) == "vehicles";
	}
	CHECK(wreck_noise);
	run(g, 57.0f, true);
	CHECK(g.vehicle(id) != nullptr);
	run(g, 2.0f, true);
	CHECK(g.vehicle(id) == nullptr);
}

TEST_CASE("crushing: a tank drives over walkers (0.2 % HP each); wheeled vehicles slow in a crowd") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 p = centre(cp.x + 20, cp.y + 30);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x, p.y);
	g.ammo = 0;
	REQUIRE(g.order_vehicle(id, "move", Vec2{ p.x + 60.0f, p.y }, {}));
	for (int i = 0; i < 6; ++i) {
		frozen(g, p.x + 20.0f + static_cast<float>(i) * 4.0f, p.y);
	}
	run(g, 15.0f);
	CHECK(g.zombies_killed == 6);
	CHECK(g.vehicle(id)->hp < 4000.0f);
	CHECK(g.vehicle(id)->hp > 4000.0f * (1.0f - 0.002f * 6.0f) - 30.0f);
	// A wheeled MRAP in a crowd crawls.
	const int m = g.debug_spawn_vehicle(VehicleKind::Mrap, p.x, p.y + 30.0f);
	REQUIRE(g.order_vehicle(m, "move", Vec2{ p.x + 60.0f, p.y + 30.0f }, {}));
	run(g, 3.0f);
	for (int i = 0; i < 6; ++i) {
		const Vehicle *v = g.vehicle(m);
		const float a = static_cast<float>(i) * PI / 3.0f;
		frozen(g, v->x + std::cos(a) * 1.9f, v->y + std::sin(a) * 1.9f);
	}
	run(g, 1.0f);
	CHECK(g.vehicle(m)->contacts > 0);
	CHECK(g.vehicle(m)->speed < 5.0f * 0.4f + 0.2f);
}

// ---------------------------------------------------------------- fog + state + reset

TEST_CASE("fog of war: a vehicle far from the base lights 40 m by day; vehicles_out; new_game resets") {
	Game g;
	const CellPos cp = setup(g);
	g.set_fog_of_war(true);
	const Vec2 p = centre(cp.x + 60, cp.y + 60);
	const int far = frozen(g, p.x + 30.0f, p.y);
	g.rebuild_visibility();
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(far)));
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	g.rebuild_visibility();
	CHECK(g.walker_seen(static_cast<size_t>(far)));
	// A closed ring round the post: the vehicle is outside.
	const int r = 12;
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
	run(g, 0.5f);
	CHECK(g.vehicles_out() == 1);
	CHECK(g.vehicle_count() == 1);
	(void)id;
	g.place_road({ cp.x + 20, cp.y }, { cp.x + 25, cp.y }, "path");
	CHECK(g.road_cells() > 0);
	g.new_game(43);
	CHECK(g.vehicles().empty());
	CHECK(g.road_cells() == 0);
	CHECK(g.vehicle_count() == 0);
	CHECK(g.convoy_queue().empty());
	for (const uint8_t r8 : g.roads()) {
		REQUIRE(r8 == 0);
	}
}

TEST_CASE("garage destroyed: its vehicles lose the bay and park elsewhere") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	const CellPos gc = add_garage(g, cp);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, centre(cp.x + 6, cp.y + 2).x, centre(cp.x + 6, cp.y + 2).y);
	REQUIRE(g.order_vehicle(id, "return", {}, {}));
	run(g, 10.0f, true);
	REQUIRE(g.vehicle(id)->in_bay);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(gc))];
	g.damage_structure(si, 10000.0f);
	CHECK_FALSE(g.vehicle(id)->in_bay);
	CHECK(g.vehicle(id)->home == -1);
	run(g, 15.0f, true);
	CHECK(g.vehicle(id)->alive());
	CHECK(g.vehicle(id)->state == VehState::Parked);
}

// ---------------------------------------------------------------- step 3f review (DevPiet): regressions

namespace {

float vehicle_noise(const Game &g) {
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		if (std::string(n.kind) == "vehicles") {
			return n.amount;
		}
	}
	return 0.0f;
}

// A closed ring of walls (no gate) round the post, radius r cells.
void wall_ring(Game &g, CellPos cp, int r) {
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
}

} // namespace

TEST_CASE("routing review: no route is answered without a search; orders search once; ERR_NO_ROUTE") {
	Game g;
	const CellPos cp = setup(g);
	const CellPos pocket{ cp.x + 40, cp.y + 40 };
	for (int y = pocket.y - 2; y <= pocket.y + 2; ++y) {
		for (int x = pocket.x - 2; x <= pocket.x + 2; ++x) {
			if (std::abs(x - pocket.x) == 2 || std::abs(y - pocket.y) == 2) {
				REQUIRE(g.build_wall_line({ x, y }, { x, y }) == 1);
			}
		}
	}
	std::vector<int32_t> route;
	const Vec2 s = centre(cp.x + 10, cp.y + 10);
	CHECK_FALSE(g.veh_route(s.x, s.y, g.cell_index(pocket), -1, route));
	CHECK_FALSE(g.veh_reachable(s, centre(pocket.x, pocket.y)));
	CHECK(g.veh_reachable(s, centre(cp.x + 60, cp.y + 10)));
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, s.x, s.y);
	CHECK(g.check_vehicle_order(id, "move", centre(pocket.x, pocket.y), {}).reason == "ERR_NO_ROUTE");
	CHECK(g.check_vehicle_order(id, "patrol", centre(cp.x + 30, cp.y + 10), centre(pocket.x, pocket.y)).reason == "ERR_NO_ROUTE");
	// A move order plans its route once (check + order share the search).
	const uint32_t runs = g.astar_runs();
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 60, cp.y + 10), {}));
	CHECK(g.astar_runs() == runs + 1);
	CHECK(g.vehicle(id)->path.size() > 20);
	// A gate in the pocket wall opens a way in.
	REQUIRE(g.place("gate", { pocket.x - 2, pocket.y }, 0));
	CHECK(g.veh_reachable(s, centre(pocket.x, pocket.y)));
	CHECK(g.check_vehicle_order(id, "move", centre(pocket.x, pocket.y), {}).ok);
}

TEST_CASE("routing review: re-plans after a wall cuts the routes are spread over substeps") {
	Game g;
	const CellPos cp = setup(g);
	std::vector<int> ids;
	for (int i = 0; i < 4; ++i) {
		const Vec2 p = centre(cp.x + 10, cp.y - 6 + i * 4);
		ids.push_back(g.debug_spawn_vehicle(VehicleKind::Mrap, p.x, p.y));
	}
	const Vec2 goal = centre(cp.x + 70, cp.y);
	for (size_t k = 0; k < ids.size(); ++k) {
		REQUIRE(g.order_vehicle(ids[k], "move", Vec2{ goal.x, goal.y - 8.0f + static_cast<float>(k) * 5.0f }, {}));
	}
	run(g, 1.0f, true);
	// A wall line across every route (with a way round at its south end).
	REQUIRE(g.build_wall_line({ cp.x + 30, cp.y - 30 }, { cp.x + 30, cp.y + 20 }) > 0);
	uint32_t peak = 0;
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 * 40; ++i) {
		const uint32_t r0 = g.astar_runs();
		g.step(1.0f / 30.0f);
		g.horde.clear();
		peak = std::max(peak, g.astar_runs() - r0);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		for (const int id : ids) {
			const Vehicle *v = g.vehicle(id);
			CHECK(g.struct_at[static_cast<size_t>(g.cell_index({ static_cast<int>(v->x / CELL), static_cast<int>(v->y / CELL) }))] < 0);
		}
	}
	CHECK(peak <= static_cast<uint32_t>(VEH_REPLANS_PER_STEP));
	int done = 0;
	for (const GameEvent &e : evs) {
		done += e.type == GameEvent::VehicleOrderDone && e.key == "move" ? 1 : 0;
	}
	CHECK(done == 4);
	for (const int id : ids) {
		CHECK(g.vehicle(id)->x > centre(cp.x + 30, cp.y).x); // all went round the wall
		CHECK_FALSE(g.vehicle(id)->unreachable);
	}
}

TEST_CASE("routing review: two vehicles sent to the same point both settle (no endless re-planning)") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 a = centre(cp.x + 10, cp.y + 10), b = centre(cp.x + 10, cp.y + 14);
	const int v1 = g.debug_spawn_vehicle(VehicleKind::Mbt, a.x, a.y);
	const int v2 = g.debug_spawn_vehicle(VehicleKind::Apc, b.x, b.y);
	const Vec2 t = centre(cp.x + 40, cp.y + 12);
	REQUIRE(g.order_vehicle(v1, "move", t, {}));
	REQUIRE(g.order_vehicle(v2, "move", t, {}));
	std::vector<GameEvent> evs = run(g, 30.0f, true);
	int done = 0;
	for (const GameEvent &e : evs) {
		done += e.type == GameEvent::VehicleOrderDone && e.key == "move" ? 1 : 0;
	}
	CHECK(done == 2);
	const uint32_t runs = g.astar_runs();
	run(g, 10.0f, true);
	CHECK(g.astar_runs() == runs); // settled: no more searches
	CHECK(g.vehicle(v1)->state == VehState::Parked);
	CHECK(g.vehicle(v2)->state == VehState::Parked);
	CHECK(dist(*g.vehicle(v1), t.x, t.y) < 8.0f);
	CHECK(dist(*g.vehicle(v2), t.x, t.y) < 8.0f);
	CHECK_FALSE(g.vehicle(v1)->unreachable); // close enough counts as there
	CHECK_FALSE(g.vehicle(v2)->unreachable);
}

TEST_CASE("idle noise review: silent watch after 10 s holding; parked home is silent; driving / firing is not") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 p = centre(cp.x + 40, cp.y + 40);
	const int id = g.debug_spawn_vehicle(VehicleKind::Mbt, p.x, p.y);
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 45, cp.y + 40), {}));
	run(g, 1.0f, true);
	CHECK(g.vehicle_engine_on(*g.vehicle(id)));
	CHECK(vehicle_noise(g) > 0.0f);
	run(g, 5.0f, true);
	CHECK(g.vehicle(id)->arrived);
	CHECK(vehicle_noise(g) == doctest::Approx(vehicle_info(VehicleKind::Mbt).noise_idle)); // idling
	run(g, VEH_ENGINE_OFF_S + 1.0f, true);
	CHECK_FALSE(g.vehicle_engine_on(*g.vehicle(id)));
	CHECK(vehicle_noise(g) == 0.0f);
	g.set_supply_line(false); // exact litres (balance pass 6: fuel flows in steadily)
	const float fuel = g.fuel;
	run(g, 20.0f, true);
	CHECK(g.fuel == doctest::Approx(fuel)); // engine off: no idle fuel
	// A walker in sight: it fires, the engine runs again.
	frozen(g, p.x + 40.0f, p.y);
	run(g, 1.0f);
	CHECK(g.vehicle_engine_on(*g.vehicle(id)));
	g.horde.clear();
	// Driving: on.
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 60, cp.y + 40), {}));
	run(g, 1.0f, true);
	CHECK(g.vehicle_engine_on(*g.vehicle(id)));
	CHECK(vehicle_noise(g) == doctest::Approx(vehicle_info(VehicleKind::Mbt).noise_move));
}

TEST_CASE("APC review: a load whose squad is lost or re-ordered stops waiting; nobody stays flagged aboard") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 p = centre(cp.x + 10, cp.y + 10);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, p.x, p.y);
	const int apc2 = g.debug_spawn_vehicle(VehicleKind::Apc, p.x + 10.0f, p.y);
	SUBCASE("squad lost on the way") {
		const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 20.0f, p.y);
		REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
		run(g, 0.5f, true);
		CHECK(g.vehicle(apc)->state == VehState::Loading);
		for (Squad &q : const_cast<std::vector<Squad> &>(g.squads())) {
			for (Soldier &so : q.soldiers) {
				so.hp = 0.0f; // all bitten to death on the way
			}
		}
		run(g, 0.5f, true);
		CHECK(g.squad(sq) == nullptr);
		CHECK(g.vehicle(apc)->squad_loading == 0);
		CHECK(g.vehicle(apc)->order == VehOrder::Move);
		CHECK(g.vehicle(apc)->state == VehState::Parked);
	}
	SUBCASE("squad sent to another APC") {
		const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 20.0f, p.y);
		REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
		run(g, 0.5f, true);
		REQUIRE(g.order_vehicle(apc2, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
		run(g, 0.2f, true);
		CHECK(g.vehicle(apc)->squad_loading == 0);
		CHECK(g.vehicle(apc)->state == VehState::Parked);
		std::vector<GameEvent> evs = run(g, 20.0f, true);
		REQUIRE(find(evs, GameEvent::VehicleOrderDone, "load"));
		CHECK(find(evs, GameEvent::VehicleOrderDone, "load")->a == apc2);
		CHECK(g.vehicle(apc2)->squad_aboard == sq);
	}
	SUBCASE("half boarded, then a squad order") {
		const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 6.0f, p.y);
		Squad &q = *const_cast<Squad *>(g.squad(sq));
		REQUIRE(q.soldiers.size() >= 2);
		q.soldiers.back().x = p.x - 40.0f; // one straggler far behind
		REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
		run(g, 3.0f, true);
		int aboard = 0;
		for (const Soldier &so : g.squad(sq)->soldiers) {
			aboard += so.aboard ? 1 : 0;
		}
		REQUIRE(aboard > 0);
		REQUIRE_FALSE(g.squad(sq)->aboard);
		REQUIRE(g.order_squad(sq, "guard", { cp.x + 3, cp.y + 3 }, { cp.x + 3, cp.y + 3 }));
		for (const Soldier &so : g.squad(sq)->soldiers) {
			CHECK_FALSE(so.aboard);
			CHECK_FALSE(so.inside);
		}
		CHECK(g.squad(sq)->vehicle == 0);
		run(g, 0.2f, true);
		CHECK(g.vehicle(apc)->squad_loading == 0);
		CHECK(g.vehicle(apc)->order == VehOrder::Move);
	}
	SUBCASE("half boarded, then the APC is destroyed: those inside are lost") {
		const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 6.0f, p.y);
		Squad &q = *const_cast<Squad *>(g.squad(sq));
		const size_t n = q.soldiers.size();
		q.soldiers.back().x = p.x - 40.0f;
		REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
		run(g, 3.0f, true);
		size_t aboard = 0;
		for (const Soldier &so : g.squad(sq)->soldiers) {
			aboard += so.aboard ? 1 : 0;
		}
		REQUIRE(aboard > 0);
		REQUIRE(aboard < n);
		g.ammo = 0;
		g.vehicle_mut(apc)->hp = 0.5f;
		frozen(g, g.vehicle(apc)->x + 1.9f, g.vehicle(apc)->y); // within 0.6 m of the 2.8 m wide hull
		run(g, 1.0f);
		CHECK_FALSE(g.vehicle(apc)->alive());
		REQUIRE(g.squad(sq));
		CHECK(g.squad(sq)->soldiers.size() == n - aboard);
		for (const Soldier &so : g.squad(sq)->soldiers) {
			CHECK_FALSE(so.aboard);
		}
		CHECK(g.squad(sq)->vehicle == 0);
	}
}

TEST_CASE("APC review: unloading in a bay puts the squad out on the apron") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	const CellPos gc = add_garage(g, cp);
	const Vec2 p = centre(cp.x + 6, cp.y + 1);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, p.x, p.y);
	const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 5.0f, p.y);
	REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
	run(g, 10.0f, true);
	REQUIRE(g.squad(sq)->aboard);
	REQUIRE(g.order_vehicle(apc, "return", {}, {}));
	run(g, 15.0f, true);
	REQUIRE(g.vehicle(apc)->in_bay);
	REQUIRE(g.order_vehicle(apc, "unload", {}, {}));
	const int home = g.struct_at[static_cast<size_t>(g.cell_index(gc))];
	for (const Soldier &so : g.squad(sq)->soldiers) {
		const int c = g.cell_index({ static_cast<int>(so.x / CELL), static_cast<int>(so.y / CELL) });
		CHECK(g.struct_at[static_cast<size_t>(c)] != home);
	}
}

TEST_CASE("convoy review: ERR_NO_ROUTE when no drivable way reaches the base; returns park as close as they can") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motor_pool");
	add_beds(g, cp, 3);
	g.debug_add_cp(1000.0f);
	CHECK(std::string(req(g, "patrol_4x4").reason).empty());
	wall_ring(g, cp, 14);
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_NO_GATE");
	// A gate, but in a separate wall stub far away: still no way in.
	REQUIRE(g.build_wall_line({ cp.x + 40, cp.y - 3 }, { cp.x + 40, cp.y + 3 }) > 0);
	REQUIRE(g.place("gate", { cp.x + 40, cp.y }, 0));
	CHECK(std::string(req(g, "patrol_4x4").reason) == "ERR_NO_ROUTE");
	CHECK_FALSE(g.requisition("patrol_4x4"));
	// A vehicle outside told to return: it drives up to the wall, parks there (unreachable) ...
	const Vec2 out = centre(cp.x + 30, cp.y + 30);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, out.x, out.y);
	REQUIRE(g.order_vehicle(id, "return", {}, {}));
	std::vector<GameEvent> evs = run(g, 20.0f, true);
	const Vehicle *v = g.vehicle(id);
	CHECK(v->arrived);
	CHECK(v->unreachable);
	CHECK(v->state == VehState::Parked);
	CHECK_FALSE(g.vehicle_engine_on(*v));
	CHECK(std::max(std::fabs(v->x / CELL - static_cast<float>(cp.x)), std::fabs(v->y / CELL - static_cast<float>(cp.y))) < 18.0f);
	CHECK(find(evs, GameEvent::VehicleOrderDone, "return"));
	// ... and drives in once a gate opens the ring.
	REQUIRE(g.place("gate", { cp.x + 14, cp.y + 5 }, 0));
	evs = run(g, 20.0f, true);
	v = g.vehicle(id);
	CHECK_FALSE(v->unreachable);
	CHECK(std::max(std::fabs(v->x / CELL - static_cast<float>(cp.x)), std::fabs(v->y / CELL - static_cast<float>(cp.y))) < 14.0f);
	CHECK_FALSE(find(evs, GameEvent::VehicleOrderDone, "return")); // no second "return done"
	CHECK(std::string(req(g, "patrol_4x4").reason).empty());
}

TEST_CASE("new_game review: routing caches and the search counter start fresh") {
	Game g;
	const CellPos cp = setup(g);
	const int id = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, centre(cp.x + 5, cp.y + 5).x, centre(cp.x + 5, cp.y + 5).y);
	REQUIRE(g.order_vehicle(id, "move", centre(cp.x + 30, cp.y + 5), {}));
	CHECK(g.astar_runs() > 0);
	g.new_game(43);
	CHECK(g.astar_runs() == 0);
	CHECK(g.vehicles().empty());
	// The grid follows the new map: every cell's cached answer matches the direct one.
	std::vector<int32_t> route;
	const CellPos c2 = g.command_post_cell();
	const Vec2 s = g.post_parking_point();
	int checked = 0;
	for (int k = 0; k < 40; ++k) {
		const int goal = g.cell_index({ (c2.x + k * 37) % g.terrain.w, (c2.y + k * 53) % g.terrain.h });
		if (g.veh_route(s.x, s.y, goal, -1, route)) {
			for (const int32_t c : route) {
				CHECK(g.veh_cell_cost(c, -1) >= 0.0f);
			}
			++checked;
		}
	}
	CHECK(checked > 0);
}

// SecPiet 3f: soldiers riding in an APC are flagged `inside` (hidden, protected), but they are not in
// their bed building: losing that tent / barracks must not kill them (it only takes their bed).
TEST_CASE("APC review (SecPiet): soldiers aboard survive the loss of their bed building") {
	Game g;
	const CellPos cp = setup(g);
	add_beds(g, cp, 3);
	const Vec2 p = centre(cp.x + 10, cp.y + 10);
	const int apc = g.debug_spawn_vehicle(VehicleKind::Apc, p.x, p.y);
	const int sq = g.debug_spawn_squad(SquadKind::Rifle, p.x - 6.0f, p.y);
	REQUIRE(g.order_vehicle(apc, "load", p, Vec2{ static_cast<float>(sq), 0.0f }));
	run(g, 10.0f, true);
	REQUIRE(g.squad(sq));
	REQUIRE(g.squad(sq)->aboard);
	const size_t n = g.squad(sq)->soldiers.size();
	REQUIRE(n > 0);
	std::vector<int> homes;
	for (const Soldier &so : g.squad(sq)->soldiers) {
		REQUIRE(so.inside);
		if (so.home >= 0 && std::find(homes.begin(), homes.end(), so.home) == homes.end()) {
			homes.push_back(so.home);
		}
	}
	REQUIRE_FALSE(homes.empty()); // they have beds in the tents
	for (const int h : homes) {
		g.damage_structure(h, 1e9f); // the dead flatten their tents while they ride outside
	}
	const Squad *q = g.squad(sq);
	REQUIRE(q);
	CHECK(q->soldiers.size() == n);
	CHECK(q->aboard);
	CHECK(g.vehicle(apc)->squad_aboard == sq);
	REQUIRE(g.order_vehicle(apc, "unload", {}, {}));
	CHECK(g.squad(sq)->soldiers.size() == n);
}
