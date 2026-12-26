// Step 3e (docs/ARCHITECTURE.md "Step 3e contract: detection"): fog of war and contacts, the intel
// research branch, motion sensors, drones, radar, minefields, the recon aerostat and the roaming
// horde, plus hostile input and new_game resets.
#include "doctest.h"

#include <algorithm>
#include <climits>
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

const GameEvent *find(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	for (const GameEvent &e : evs) {
		if (e.type == t) {
			return &e;
		}
	}
	return nullptr;
}

void flatten(Game &g, int x0, int y0, int x1, int y1) {
	for (int y = std::max(0, y0); y <= std::min(g.terrain.h - 1, y1); ++y) {
		for (int x = std::max(0, x0); x <= std::min(g.terrain.w - 1, x1); ++x) {
			if (g.struct_at[static_cast<size_t>(g.cell_index({ x, y }))] >= 0) {
				continue;
			}
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Grass;
			g.terrain.bridge[static_cast<size_t>(g.terrain.idx(x, y))] = 0;
			g.terrain.clear_trees(x, y);
		}
	}
	g.rebuild_flow();
}

CellPos setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	const CellPos cp = g.command_post_cell();
	flatten(g, cp.x - 60, cp.y - 60, cp.x + 60, cp.y + 60);
	g.materials = 100000;
	g.set_auto_repair(false);
	g.events.clear();
	return cp;
}

// A walker that stands still (speed 0).
int frozen(Game &g, float x, float y) { return g.horde.spawn(x, y, 0.0f, 7u); }

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s != nullptr);
	return *s;
}

Structure &at_mut(Game &g, CellPos c) {
	const int32_t i = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	REQUIRE(i >= 0);
	return g.structures[static_cast<size_t>(i)];
}

bool has_noise(const Game &g, const char *kind) {
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		if (std::string(n.kind) == kind) {
			return true;
		}
	}
	return false;
}

int contacts_of(const Game &g, ContactSource s) {
	int n = 0;
	for (const Contact &c : g.contacts()) {
		n += c.source == s ? 1 : 0;
	}
	return n;
}

Vec2 centre(CellPos c) { return cell_center(c.x, c.y); }

float dist_xy(float ax, float ay, float bx, float by) { return std::hypot(ax - bx, ay - by); }

} // namespace

// ---------------------------------------------------------------- research + catalogue

TEST_CASE("intel research branch: six nodes, prerequisites, unlocks") {
	CHECK(RESEARCH_COUNT == 55); // drone thermal: + 1; outposts: + 2; coal plant: + grid_repair, coal_power; petrol: + fuel_runs; illumination: + 2; step 3f: + 3 vehicle nodes; air support: + heli_payload (appended, intel); building levels: + 8; artillery: + 2; air wing: + attack_helicopters, airfield, gunship; jet strikes: + jet_strikes, fuel_air_bomb; MLRS: + mlrs, laser_designation
	const char *ids[6] = { "motion_sensors", "minefields", "drones", "radar", "radar_range", "aerostat" };
	const int costs[6] = { 20, 30, 35, 50, 40, 60 };
	const float hours[6] = { 2, 3, 3, 4, 3, 5 };
	for (int i = 0; i < 6; ++i) {
		const int n = research_from_id(ids[i]);
		REQUIRE(n >= 0);
		CHECK(std::string(research_info(n).branch) == "intel");
		CHECK(research_info(n).cost == costs[i]);
		CHECK(research_info(n).hours == doctest::Approx(hours[i]));
	}
	CHECK(research_info(research_from_id("motion_sensors")).prereq == -1);
	CHECK(research_info(research_from_id("minefields")).prereq == -1);
	CHECK(research_info(research_from_id("drones")).prereq == research_from_id("motion_sensors"));
	CHECK(research_info(research_from_id("radar")).prereq == research_from_id("motion_sensors"));
	CHECK(research_info(research_from_id("radar_range")).prereq == research_from_id("radar"));
	CHECK(research_info(research_from_id("aerostat")).prereq == research_from_id("radar"));
	CHECK(std::string(research_info(research_from_id("drones")).unlocks) == "drone_station");
	CHECK(std::string(research_info(research_from_id("aerostat")).unlocks) == "aerostat");
	CHECK(research_for_kind(Kind::MotionSensor) == research_from_id("motion_sensors"));
	CHECK(research_for_kind(Kind::DroneStation) == research_from_id("drones"));
	CHECK(research_for_kind(Kind::RadarTower) == research_from_id("radar"));
	// Queueing aerostat from scratch takes its chain (motion_sensors, radar, aerostat).
	Game g;
	g.new_game(42);
	g.rp = 1000.0f;
	CHECK(g.queue_research("aerostat"));
	CHECK(g.research_queue().size() == 3);
}

TEST_CASE("catalogue: motion sensor, drone station, radar tower (costs, HP, footprint, power, limits)") {
	CHECK(kind_info(Kind::MotionSensor).cost == 15);
	CHECK(kind_info(Kind::MotionSensor).hp == doctest::Approx(40.0f));
	CHECK(kind_info(Kind::DroneStation).cost == 80);
	CHECK(kind_info(Kind::DroneStation).hp == doctest::Approx(150.0f));
	CHECK(kind_info(Kind::DroneStation).w == 2);
	CHECK(kind_info(Kind::RadarTower).cost == 120);
	CHECK(kind_info(Kind::RadarTower).hp == doctest::Approx(200.0f));
	CHECK(kind_info(Kind::RadarTower).h == 2);
	CHECK(kind_from_name("motion_sensor") == Kind::MotionSensor);
	CHECK(kind_from_name("drone_station") == Kind::DroneStation);
	CHECK(kind_from_name("radar_tower") == Kind::RadarTower);
	Game g;
	const CellPos cp = setup(g);
	CHECK(g.can_place("motion_sensor", { cp.x + 8, cp.y }, 0).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.can_place("motion_sensor", { cp.x + 8, cp.y }, 0).required == "motion_sensors");
	g.complete_research_now("radar");
	g.complete_research_now("drones");
	REQUIRE(g.place("generator", { cp.x + 6, cp.y + 4 }, 0));
	REQUIRE(g.place("motion_sensor", { cp.x + 8, cp.y + 4 }, 0));
	REQUIRE(g.place("drone_station", { cp.x + 6, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", { cp.x + 9, cp.y + 6 }, 0));
	CHECK(g.radar_towers() == 1);
	REQUIRE(g.place("radar_tower", { cp.x + 12, cp.y + 6 }, 0));
	REQUIRE(g.place("pole", { cp.x + 11, cp.y + 4 }, 0));
	CHECK(g.can_place("radar_tower", { cp.x + 15, cp.y + 6 }, 0).reason == "ERR_LIMIT_REACHED");
	g.step(1.0f / 30.0f);
	CHECK(at(g, { cp.x + 8, cp.y + 4 }).powered);
	CHECK(at(g, { cp.x + 9, cp.y + 6 }).powered);
	// A ground sensor is walked past; drone station and radar block like buildings.
	CHECK_FALSE(g.is_blocked(g.cell_index({ cp.x + 8, cp.y + 4 })));
	CHECK(g.is_blocked(g.cell_index({ cp.x + 6, cp.y + 6 })));
	CHECK(g.is_blocked(g.cell_index({ cp.x + 9, cp.y + 6 })));
	// Power: 0.2 sensor + 4 + 4 radars (+ the station only while charging).
	CHECK(g.power_demand() == doctest::Approx(SENSOR_KW + 2.0f * RADAR_KW));
}

TEST_CASE("motion sensor on a wall cell of any tier: absorbs the wall, breach when lost, demolish keeps the wall") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motion_sensors");
	g.complete_research_now("wall_t7");
	const CellPos a{ cp.x - 10, cp.y + 10 }, b{ cp.x + 10, cp.y + 10 };
	REQUIRE(g.build_wall_line({ a.x, a.y }, { a.x + 3, a.y }, 1) == 4);
	REQUIRE(g.build_wall_line({ b.x, b.y }, { b.x + 3, b.y }, 7) == 4);
	const CellPos s1{ a.x + 1, a.y }, s7{ b.x + 1, b.y };
	REQUIRE(g.place("motion_sensor", s1, 0));
	REQUIRE(g.place("motion_sensor", s7, 0));
	const Structure &m7 = at(g, s7);
	CHECK(m7.kind == Kind::MotionSensor);
	CHECK(m7.on_wall);
	CHECK(m7.tier == 7);
	CHECK(m7.max_hp == doctest::Approx(40.0f + WALL_TIER_HP[7]));
	CHECK(is_wall_mount(m7));
	CHECK(g.is_blocked(g.cell_index(s7)));
	CHECK(g.solid_cell(g.cell_index(s7))); // tier 7 stays solid for line of sight
	CHECK(g.walkway_cell(g.cell_index(s7))); // and keeps its walkway
	CHECK_FALSE(g.solid_cell(g.cell_index(s1)));
	// Demolish: the wall stays (same tier).
	REQUIRE(g.demolish(s7));
	CHECK(at(g, s7).kind == Kind::Wall);
	CHECK(at(g, s7).tier == 7);
	// Destroyed: a breach.
	const int32_t i1 = g.struct_at[static_cast<size_t>(g.cell_index(s1))];
	g.damage_structure(i1, 10000.0f);
	CHECK(g.walls_breached == 1);
	CHECK(find(g.events, GameEvent::WallBreached) != nullptr);
}

// ---------------------------------------------------------------- fog of war

TEST_CASE("fog of war: walkers far from the base are not seen; structure discs shrink at night; fog off sees all") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 c = centre(cp);
	REQUIRE(g.fog_of_war());
	const int far = frozen(g, c.x + 100.0f, c.y);
	const int near = frozen(g, c.x + 6.0f, c.y + 6.0f);
	g.rebuild_visibility();
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(far)));
	CHECK(g.walker_seen(static_cast<size_t>(near)));
	CHECK(g.seen_walkers() == 1);
	CHECK(g.vis_w() == MAP_W / 2);
	CHECK(g.vis_h() == MAP_H / 2);
	// A lone pole 80 m out: 20 m disc by day, 12 m at night.
	const CellPos pole{ cp.x, cp.y - 40 };
	REQUIRE(g.place("pole", pole, 0));
	const Vec2 pc = centre(pole);
	const int w16 = frozen(g, pc.x + 16.0f, pc.y);
	g.rebuild_visibility();
	CHECK(g.walker_seen(static_cast<size_t>(w16)));
	g.clock.minutes = 22.0f * 60.0f;
	g.rebuild_visibility();
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(w16)));
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(far)));
	// Fog off: everyone is seen.
	g.set_fog_of_war(false);
	CHECK_FALSE(g.fog_of_war());
	CHECK(g.walker_seen(static_cast<size_t>(far)));
	CHECK(g.walker_seen(static_cast<size_t>(w16)));
	CHECK(g.seen_walkers() == g.horde.alive_count);
	g.set_fog_of_war(true);
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(far)));
	// The fog setting survives new_game (it is a New-game setting).
	g.set_fog_of_war(false);
	g.new_game(43);
	CHECK_FALSE(g.fog_of_war());
}

TEST_CASE("fog of war: rebuilt every 0.25 s; a group leaving vision leaves a last_seen contact") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 c = centre(cp);
	const int z = frozen(g, c.x + 8.0f, c.y + 8.0f);
	for (int i = 1; i < 4; ++i) {
		frozen(g, c.x + 8.0f + static_cast<float>(i), c.y + 8.0f);
	}
	const uint32_t v0 = g.vis_version();
	run(g, 1.5f);
	CHECK(g.vis_version() - v0 >= 5); // 1.5 s / 0.25 s
	CHECK(g.walker_seen(static_cast<size_t>(z)));
	CHECK(contacts_of(g, ContactSource::LastSeen) == 0);
	// The group walks out of vision (3 m/s east): last_seen where it was last seen.
	for (int k = 0; k < 40; ++k) {
		for (size_t i = 0; i < g.horde.capacity(); ++i) {
			g.horde.x[i] += 1.5f;
		}
		run(g, 0.5f);
	}
	CHECK_FALSE(g.walker_seen(static_cast<size_t>(z)));
	REQUIRE(contacts_of(g, ContactSource::LastSeen) == 1);
	const Contact &lc = g.contacts().back();
	CHECK(lc.x > c.x + 10.0f);
	CHECK(lc.x < c.x + 40.0f);
	CHECK(g.horde.x[static_cast<size_t>(z)] - lc.x > 20.0f); // stays where it was seen
	CHECK(lc.count == 5);
	// Contacts age out after 30 s.
	run(g, 31.0f);
	CHECK(contacts_of(g, ContactSource::LastSeen) == 0);
}

TEST_CASE("count estimate rounds to 5 / 10 / 25 / 50 / 100") {
	CHECK(count_estimate(0) == 0);
	CHECK(count_estimate(1) == 5);
	CHECK(count_estimate(7) == 5);
	CHECK(count_estimate(12) == 10);
	CHECK(count_estimate(30) == 25);
	CHECK(count_estimate(60) == 50);
	CHECK(count_estimate(400) == 100);
}

// ---------------------------------------------------------------- motion sensors

TEST_CASE("motion sensor: alert when quiet and a walker comes in, 30 s cooldown, unpowered = off") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("motion_sensors");
	const CellPos sc{ cp.x + 30, cp.y };
	REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
	REQUIRE(g.place("motion_sensor", sc, 0));
	run(g, 0.5f);
	REQUIRE(at(g, sc).powered);
	const Vec2 p = centre(sc);
	int z = frozen(g, p.x + 15.0f, p.y);
	std::vector<GameEvent> evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::SensorAlert) == 1);
	CHECK(find(evs, GameEvent::SensorAlert)->cell == sc);
	CHECK(find(evs, GameEvent::SensorAlert)->a == 1);
	CHECK(at(g, sc).sensor_count == 1);
	CHECK(contacts_of(g, ContactSource::Sensor) == 1);
	// Leaves and comes back inside the cooldown: no new alert.
	g.horde.kill(z);
	run(g, 1.0f);
	CHECK(at(g, sc).sensor_count == 0);
	z = frozen(g, p.x - 10.0f, p.y);
	evs = run(g, 1.0f);
	CHECK(count(evs, GameEvent::SensorAlert) == 0);
	// After the cooldown, quiet again, then a walker: alert.
	g.horde.kill(z);
	run(g, 30.0f);
	frozen(g, p.x, p.y + 12.0f);
	evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::SensorAlert) == 1);
	// Out of range: nothing.
	Game h;
	const CellPos hp = setup(h);
	h.complete_research_now("motion_sensors");
	REQUIRE(h.place("motion_sensor", { hp.x + 30, hp.y }, 0)); // no power
	run(h, 0.5f);
	const Vec2 q = centre({ hp.x + 30, hp.y });
	frozen(h, q.x + 5.0f, q.y);
	evs = run(h, 1.0f);
	CHECK(count(evs, GameEvent::SensorAlert) == 0);
	CHECK_FALSE(at(h, { hp.x + 30, hp.y }).powered);
}

// ---------------------------------------------------------------- drones

TEST_CASE("drone: auto-investigates a sensor alert, hovers 20 s, reports, returns and recharges") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("drones");
	const CellPos st{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("drone_station", st, 0));
	const CellPos sc{ cp.x + 40, cp.y };
	REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
	REQUIRE(g.place("motion_sensor", sc, 0));
	run(g, 0.5f);
	const Vec2 p = centre(sc);
	for (int i = 0; i < 12; ++i) {
		frozen(g, p.x + 4.0f + static_cast<float>(i % 4), p.y + static_cast<float>(i / 4));
	}
	std::vector<GameEvent> evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::SensorAlert) == 1);
	const DroneState &d = at(g, st).drone;
	CHECK(d.state == DroneMode::Outbound);
	CHECK(g.drones_flying() == 1);
	CHECK(has_noise(g, "drones"));
	// ~80 m at 18 m/s plus the climb: on station within 10 s.
	run(g, 10.0f);
	CHECK(d.state == DroneMode::OnStation);
	CHECK(d.z == doctest::Approx(DRONE_ALT));
	// Its 35 m disc lights the group even far from the base.
	const Vec2 gp{ p.x + 5.5f, p.y + 1.0f };
	CHECK(g.point_seen(gp.x, gp.y));
	evs = run(g, 21.0f);
	const GameEvent *r = find(evs, GameEvent::DroneReport);
	REQUIRE(r != nullptr);
	CHECK(r->cell == st);
	CHECK(r->a == 10); // rounded like the contacts (12 walkers: ~10)
	CHECK(contacts_of(g, ContactSource::Drone) == 1);
	CHECK(d.state == DroneMode::Returning);
	for (int k = 0; k < 30 * 20 && d.flying(); ++k) {
		g.step(1.0f / 30.0f);
	}
	CHECK(d.state == DroneMode::Charging);
	CHECK(std::string(drone_state_name(d.state)) == "charging");
	CHECK(d.battery < 1.0f);
	const float b0 = d.battery;
	run(g, 5.0f);
	CHECK(d.battery == doctest::Approx(std::min(1.0f, b0 + 5.0f / DRONE_RECHARGE_S)).epsilon(0.02));
	CHECK(g.drones_flying() == 0);
}

TEST_CASE("drone: manual orders, range and charge checks, endurance return, recall, auto off") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("drones");
	const CellPos st{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("drone_station", st, 0));
	run(g, 0.2f);
	std::string why;
	CHECK_FALSE(g.drone_investigate({ cp.x, cp.y }, 10.0f, 10.0f, &why));
	CHECK(why == "ERR_NO_DRONE");
	CHECK_FALSE(g.drone_investigate(st, std::numeric_limits<float>::quiet_NaN(), 10.0f, &why));
	CHECK(why == "ERR_OUT_OF_RANGE");
	Structure &s = at_mut(g, st);
	s.drone.battery = 0.2f;
	CHECK_FALSE(g.drone_investigate(st, s.drone.x + 20.0f, s.drone.y, &why));
	CHECK(why == "ERR_NOT_CHARGED");
	s.drone.battery = 1.0f;
	const float cx = s.drone.x > 256.0f ? 1.0f : 511.0f, cy = s.drone.y > 256.0f ? 1.0f : 511.0f; // far corner
	const float tx = s.drone.x + 120.0f, ty = s.drone.y;
	REQUIRE(g.drone_investigate(st, tx, ty, &why));
	CHECK(why.empty());
	run(g, 3.0f);
	CHECK(at(g, st).drone.state == DroneMode::Outbound);
	// In the air with 24 s of flight left: the far corner is out of range (there and back).
	at_mut(g, st).drone.battery = 0.1f;
	CHECK_FALSE(g.drone_investigate(st, cx, cy, &why));
	CHECK(why == "ERR_OUT_OF_RANGE");
	// Endurance: with almost nothing left it turns home on its own.
	at_mut(g, st).drone.battery = 0.03f;
	run(g, 0.2f);
	CHECK(at(g, st).drone.state == DroneMode::Returning);
	run(g, 20.0f);
	CHECK_FALSE(at(g, st).drone.flying());
	// Recall.
	at_mut(g, st).drone.battery = 1.0f;
	REQUIRE(g.drone_investigate(st, tx, ty));
	run(g, 1.0f);
	CHECK(g.drone_recall(st));
	CHECK(at(g, st).drone.state == DroneMode::Returning);
	run(g, 20.0f);
	CHECK_FALSE(g.drone_recall(st)); // docked
	// Auto off: an alert does not launch it.
	CHECK(g.set_drone_auto(st, false));
	CHECK_FALSE(at(g, st).drone.auto_investigate);
	CHECK(g.set_drone_auto_radar(st, true));
	CHECK_FALSE(g.set_drone_auto({ cp.x - 30, cp.y - 30 }, true));
	at_mut(g, st).drone.battery = 1.0f;
	g.complete_research_now("motion_sensors");
	const CellPos sc{ cp.x + 30, cp.y };
	REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
	REQUIRE(g.place("motion_sensor", sc, 0));
	run(g, 0.5f);
	frozen(g, centre(sc).x + 5.0f, centre(sc).y);
	std::vector<GameEvent> evs = run(g, 1.0f);
	CHECK(count(evs, GameEvent::SensorAlert) == 1);
	CHECK_FALSE(at(g, st).drone.flying());
}

// ---------------------------------------------------------------- radar

TEST_CASE("radar: sweeps every 4 s, groups in range become radar contacts, no vision; radar_range +50 %") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("radar");
	const CellPos rt{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", rt, 0));
	const Vec2 rc = at(g, rt).center();
	// Group of 20 at 100 m, group of 10 at 200 m.
	for (int i = 0; i < 20; ++i) {
		frozen(g, std::max(1.0f, rc.x - 100.0f) + static_cast<float>(i % 5), rc.y + static_cast<float>(i / 5));
	}
	for (int i = 0; i < 10; ++i) {
		frozen(g, rc.x + static_cast<float>(i % 5), std::max(1.0f, rc.y - 200.0f) + static_cast<float>(i / 5));
	}
	run(g, 4.5f);
	REQUIRE(at(g, rt).powered);
	REQUIRE(contacts_of(g, ContactSource::Radar) == 1);
	CHECK(g.contacts().back().count == 25);
	CHECK(g.seen_walkers() == 0); // radar does not reveal individuals
	CHECK(std::fabs(at(g, rt).dish) > 0.0f);
	g.complete_research_now("radar_range");
	CHECK(g.radar_range() == doctest::Approx(225.0f));
	run(g, 4.5f);
	CHECK(contacts_of(g, ContactSource::Radar) == 2);
	// Unpowered: no sweep (contacts age out after 60 s).
	g.demolish({ cp.x + 4, cp.y + 6 });
	run(g, 61.0f);
	CHECK(contacts_of(g, ContactSource::Radar) == 0);
}

// ---------------------------------------------------------------- minefields

TEST_CASE("minefields: placement rules, cost, preview") {
	Game g;
	const CellPos cp = setup(g);
	const CellPos a{ cp.x + 20, cp.y - 5 }, b{ cp.x + 24, cp.y - 1 }; // 5 x 5
	CHECK(g.can_place_mines(a, b).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.can_place_mines(a, b).required == "minefields");
	CHECK(g.place_mines(a, b) == 0);
	g.complete_research_now("minefields");
	MineCheck m = g.can_place_mines(a, b);
	CHECK(m.ok);
	CHECK(m.count == 25);
	CHECK(m.cost == 100);
	CHECK(g.can_place_mines(a, { a.x + 12, a.y }).reason == "ERR_TOO_LARGE");
	CHECK(g.can_place_mines({ -40, -40 }, { -30, -30 }).reason == "ERR_OFF_MAP");
	CHECK(g.can_place_mines({ INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }).reason == "ERR_TOO_LARGE");
	CHECK(g.can_place_mines({ INT_MAX, INT_MAX }, { INT_MAX, INT_MAX }).reason == "ERR_OFF_MAP");
	// Structures and water are skipped.
	REQUIRE(g.place("pole", { a.x, a.y }, 0));
	g.terrain.cells[static_cast<size_t>(g.terrain.idx(a.x + 1, a.y))] = Terrain::Water;
	CHECK(g.can_place_mines(a, b).count == 23);
	// Dead nearby (within 6 m of the rectangle).
	const int z = frozen(g, centre(b).x + 6.0f, centre(b).y);
	CHECK(g.can_place_mines(a, b).reason == "ERR_DEAD_NEARBY");
	g.horde.kill(z);
	g.materials = 50;
	CHECK(g.can_place_mines(a, b).reason == "ERR_NO_MATERIALS");
	g.materials = 1000;
	CHECK(g.place_mines(a, b) == 23);
	CHECK(g.materials == 1000 - 23 * MINE_COST);
	CHECK(g.mines_armed() == 23);
	CHECK(g.mine_at(g.cell_index(b)) == 1);
	// Mined cells cannot be built on (clear them first); laying again over them lays nothing.
	CHECK_FALSE(g.cell_buildable(b));
	CHECK(g.can_place("pole", b, 0).reason == "ERR_NOT_BUILDABLE");
	CHECK(g.can_place_mines(a, b).reason == "ERR_NOT_BUILDABLE");
	// Clear: 50 % refund for armed mines.
	g.materials = 0;
	CHECK(g.clear_mines(b, b) == 1);
	CHECK(g.materials == MINE_COST / 2);
	CHECK(g.mines_armed() == 22);
	CHECK(g.cell_buildable(b));
}

TEST_CASE("minefields: a walker sets one off (kill 3 m, hurt 6 m, structures 80), spent, re-arm, noise, contact") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("minefields");
	const CellPos m{ cp.x + 25, cp.y };
	REQUIRE(g.place_mines(m, m) == 1);
	REQUIRE(g.place("pole", { m.x, m.y + 1 }, 0)); // 2 m from the mine
	const Vec2 p = centre(m);
	const int on = frozen(g, p.x + 0.2f, p.y + 0.2f);
	const int k2 = frozen(g, p.x + 2.5f, p.y);
	const int h4 = frozen(g, p.x - 4.5f, p.y);
	const int far = frozen(g, p.x + 9.0f, p.y);
	std::vector<GameEvent> evs = run(g, 0.1f);
	const GameEvent *e = find(evs, GameEvent::MineBlast);
	REQUIRE(e != nullptr);
	CHECK(e->cell == m);
	CHECK(e->a == 2);
	CHECK_FALSE(g.horde.alive[static_cast<size_t>(on)]);
	CHECK_FALSE(g.horde.alive[static_cast<size_t>(k2)]);
	CHECK(g.horde.alive[static_cast<size_t>(h4)]);
	CHECK(g.horde.hp[static_cast<size_t>(h4)] == doctest::Approx(ZOMBIE_HP - MINE_HURT_DMG));
	CHECK(g.horde.alive[static_cast<size_t>(far)]);
	CHECK(g.zombies_killed == 2);
	CHECK(g.mine_at(g.cell_index(m)) == 2);
	CHECK(g.mines_armed() == 0);
	CHECK(g.mines_spent() == 1);
	CHECK(g.structure_at({ m.x, m.y + 1 }) == nullptr); // pole: 40 HP < 80 damage
	CHECK(find(evs, GameEvent::StructureDestroyed) != nullptr);
	CHECK(has_noise(g, "mines"));
	CHECK(contacts_of(g, ContactSource::Mine) == 1);
	CHECK(g.point_seen(p.x, p.y)); // lit for 3 s
	CHECK(g.mine_blasts().size() == 1);
	// The second walker in the hurt ring dies on a second blast? No: the cell is spent.
	run(g, 1.0f);
	CHECK(g.horde.alive[static_cast<size_t>(h4)]);
	// Re-arm: dead nearby refused, then fine for the same price.
	CHECK(g.can_rearm_mines(m, m).reason == "ERR_DEAD_NEARBY");
	g.horde.clear();
	const int mat = g.materials;
	CHECK(g.can_rearm_mines(m, m).ok);
	CHECK(g.rearm_mines(m, m) == 1);
	CHECK(g.materials == mat - MINE_COST);
	CHECK(g.mines_armed() == 1);
	CHECK(g.can_rearm_mines(m, m).reason == "ERR_NO_SPENT_MINES");
	// Clearing a spent cell refunds nothing.
	run(g, 0.1f);
	frozen(g, p.x, p.y);
	run(g, 0.1f);
	REQUIRE(g.mines_spent() == 1);
	g.horde.clear();
	const int mat2 = g.materials;
	CHECK(g.clear_mines(m, m) == 1);
	CHECK(g.materials == mat2);
	CHECK(g.mines_spent() == 0);
}

TEST_CASE("minefields: survivors route around armed mine cells (friendly field), not around spent ones") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("minefields");
	const CellPos m{ cp.x + 3, cp.y + 4 };
	CHECK(g.survivor_walkable(g.cell_index(m)));
	{
		const FlowField &f = g.friendly_field();
		const int l = g.friendly_local(g.cell_index(m));
		REQUIRE(l >= 0);
		CHECK(f.reachable(l));
	}
	REQUIRE(g.place_mines(m, m) == 1);
	CHECK_FALSE(g.survivor_walkable(g.cell_index(m)));
	{
		const FlowField &f = g.friendly_field();
		const int l = g.friendly_local(g.cell_index(m));
		REQUIRE(l >= 0);
		CHECK_FALSE(f.reachable(l));
	}
	// Survivors walking about never step on it.
	for (int i = 0; i < 30 * 30; ++i) {
		g.step(1.0f / 30.0f);
		for (const Survivor &sv : g.survivors) {
			REQUIRE(g.cell_index({ static_cast<int>(sv.x / CELL), static_cast<int>(sv.y / CELL) }) != g.cell_index(m));
		}
	}
	CHECK(g.mines_armed() == 1);
	g.clear_mines(m, m);
	const FlowField &f = g.friendly_field();
	CHECK(f.reachable(g.friendly_local(g.cell_index(m))));
}

// ---------------------------------------------------------------- aerostat

TEST_CASE("aerostat: requisition (research, max 1), troop helicopter delivery, inflate, rise, move, vision") {
	Game g;
	const CellPos cp = setup(g);
	auto req = [&]() {
		for (const RequisitionView &r : g.requisitions()) {
			if (std::string(r.id) == "aerostat") {
				return r;
			}
		}
		return RequisitionView{ "", 0, 0, false, "", "" };
	};
	CHECK(req().cost == 120);
	CHECK(req().soldiers == 0);
	CHECK(std::string(req().reason) == "ERR_NOT_RESEARCHED");
	CHECK(std::string(req().required) == "aerostat");
	g.complete_research_now("aerostat");
	CHECK(std::string(req().reason) == "ERR_NO_CP");
	g.debug_add_cp(1000.0f);
	CHECK(req().available);
	REQUIRE(g.requisition("aerostat"));
	CHECK(std::string(req().reason) == "ERR_LIMIT_REACHED");
	CHECK_FALSE(g.requisition("aerostat"));
	REQUIRE(g.requisition_queue().size() == 1);
	CHECK(std::string(requisition_id(g.requisition_queue()[0])) == "aerostat");
	CHECK_FALSE(g.move_aerostat(10.0f, 10.0f));
	std::vector<GameEvent> evs = run(g, TROOP_LEG_S + 0.5f);
	CHECK(count(evs, GameEvent::AerostatArrived) == 1);
	CHECK(count(evs, GameEvent::SquadArrived) == 0);
	const AerostatState &a = g.aerostat();
	REQUIRE(a.present);
	CHECK(a.state == 0);
	CHECK(std::string(aerostat_state_name(a.state)) == "inflating");
	CHECK(std::string(req().reason) == "ERR_LIMIT_REACHED");
	run(g, AEROSTAT_INFLATE_S + AEROSTAT_ALT / AEROSTAT_CLIMB + 1.0f);
	CHECK(a.z == doctest::Approx(AEROSTAT_ALT));
	CHECK(a.state == 2);
	// Its 90 m disc by day.
	const int z = frozen(g, std::min(a.x + 80.0f, 510.0f), a.y);
	g.rebuild_visibility();
	CHECK(g.walker_seen(static_cast<size_t>(z)));
	CHECK_FALSE(g.move_aerostat(std::numeric_limits<float>::quiet_NaN(), 0.0f));
	CHECK_FALSE(g.move_aerostat(-5.0f, 10.0f));
	const float tx = a.x > 256.0f ? a.x - 30.0f : a.x + 30.0f;
	const float y0 = a.y;
	REQUIRE(g.move_aerostat(tx, y0));
	run(g, 1.0f);
	CHECK(a.state == 1);
	run(g, 10.0f);
	CHECK(a.state == 2);
	CHECK(a.x == doctest::Approx(tx).epsilon(0.01));
	(void)cp;
}

// ---------------------------------------------------------------- roaming horde

TEST_CASE("roaming horde: from day 2 between 09:00 and 15:00, 30 + 15 x day walkers on a slow route; joins near the base at dusk") {
	Game g;
	setup(g);
	CHECK(g.roam_time() < 0.0f); // day 1: none
	g.horde.clear();
	g.clock.minutes = NIGHT_START_MIN + 600.0f - 1440.0f - 0.5f; // just before dawn
	g.clock.minutes = DAY_START_MIN - 0.01f;
	std::vector<GameEvent> evs = run(g, 0.1f);
	REQUIRE(count(evs, GameEvent::DayStarted) == 1);
	CHECK(g.clock.day == 2);
	REQUIRE(g.roam_time() >= ROAM_FROM_MIN);
	CHECK(g.roam_time() <= ROAM_TO_MIN);
	g.clock.minutes = g.roam_time() - 0.01f;
	const int before = g.horde.alive_count;
	evs = run(g, 0.2f);
	REQUIRE(count(evs, GameEvent::RoamingHordeSpawned) == 1);
	CHECK(g.horde.alive_count - before >= ROAM_BASE + ROAM_PER_DAY * 2); // (+ a day wanderer, maybe)
	CHECK(g.roaming_walkers() == 60);
	CHECK(g.roam_time() < 0.0f);
	// Slow: in 10 s nobody moved more than ~0.6 m/s.
	std::vector<float> x0(g.horde.capacity()), y0(g.horde.capacity());
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		x0[i] = g.horde.x[i];
		y0[i] = g.horde.y[i];
	}
	run(g, 10.0f);
	float most = 0.0f;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (g.horde.alive[i] && g.horde.roam[i]) {
			most = std::max(most, std::hypot(g.horde.x[i] - x0[i], g.horde.y[i] - y0[i]));
		}
	}
	CHECK(most < 10.0f * ROAM_SPEED * 1.15f + 1.5f);
	CHECK(most > 0.5f);
	// Dusk: roaming walkers within 160 m of the base join the siege, the rest keep roaming.
	const Vec2 base = centre(g.command_post_cell());
	size_t near_i = 0, far_i = 0;
	bool got_near = false, got_far = false;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (!g.horde.alive[i] || !g.horde.roam[i]) {
			continue;
		}
		if (!got_near) {
			near_i = i;
			got_near = true;
			g.horde.x[i] = base.x + 100.0f;
			g.horde.y[i] = base.y;
		} else if (!got_far) {
			far_i = i;
			got_far = true;
		}
	}
	REQUIRE(got_far);
	const bool far_is_far = std::hypot(g.horde.x[far_i] - base.x, g.horde.y[far_i] - base.y) > ROAM_JOIN_RADIUS;
	g.clock.minutes = NIGHT_START_MIN - 0.01f;
	evs = run(g, 0.1f);
	REQUIRE(count(evs, GameEvent::NightStarted) == 1);
	CHECK(g.horde.roam[near_i] == 0);
	if (far_is_far) {
		CHECK(g.horde.roam[far_i] != 0);
	}
}

TEST_CASE("roaming horde: own RNG stream (night horde spawns do not shift), loud noise pulls it in") {
	// Same seed, one game with a roaming horde spawned: the night horde positions match.
	Game a, b;
	setup(a, 7);
	setup(b, 7);
	b.debug_spawn_roaming(40);
	const int ra = a.horde.alive_count, rb = b.horde.alive_count;
	a.skip_to_night();
	b.skip_to_night();
	run(a, 0.1f);
	run(b, 0.1f);
	std::vector<std::pair<float, float>> pa, pb;
	for (size_t i = 0; i < a.horde.capacity(); ++i) {
		if (a.horde.alive[i] && static_cast<int>(i) >= ra) {
			pa.push_back({ a.horde.x[i], a.horde.y[i] });
		}
	}
	for (size_t i = 0; i < b.horde.capacity(); ++i) {
		if (b.horde.alive[i] && static_cast<int>(i) >= rb && !b.horde.roam[i]) {
			pb.push_back({ b.horde.x[i], b.horde.y[i] });
		}
	}
	REQUIRE(!pa.empty());
	REQUIRE(pa.size() == pb.size());
	for (size_t i = 0; i < pa.size(); ++i) {
		CHECK(pa[i].first == doctest::Approx(pb[i].first));
		CHECK(pa[i].second == doctest::Approx(pb[i].second));
	}
	// Attractor: a mine blast 15 m from a roaming walker turns it into a normal walker.
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("minefields");
	REQUIRE(g.debug_spawn_roaming(10) == 10);
	size_t r = 0;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (g.horde.alive[i] && g.horde.roam[i]) {
			r = i;
		}
	}
	const CellPos m{ cp.x + 30, cp.y };
	g.horde.x[r] = centre(m).x + 15.0f;
	g.horde.y[r] = centre(m).y;
	run(g, 0.5f);
	REQUIRE(g.horde.roam[r] != 0);
	g.horde.x[r] = centre(m).x + 15.0f;
	g.horde.y[r] = centre(m).y;
	REQUIRE(g.place_mines(m, m) == 1);
	frozen(g, centre(m).x, centre(m).y);
	run(g, 0.2f);
	CHECK(g.mines_spent() == 1);
	CHECK(g.horde.roam[r] == 0);
}

// ---------------------------------------------------------------- state, reset, hostile input

TEST_CASE("detection: noise sources, new_game reset, hostile input") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("aerostat");
	g.complete_research_now("drones");
	g.complete_research_now("minefields");
	REQUIRE(g.place_mines({ cp.x + 20, cp.y }, { cp.x + 22, cp.y + 2 }) == 9);
	g.debug_spawn_aerostat(100.0f, 100.0f);
	g.debug_spawn_roaming(20);
	frozen(g, centre(cp).x + 6.0f, centre(cp).y + 6.0f);
	run(g, 2.0f);
	CHECK(g.aerostat().present);
	CHECK(g.mines_armed() == 9);
	g.horde.x[0] += 200.0f;
	// Hostile input.
	std::string why;
	CHECK_FALSE(g.drone_investigate({ INT_MIN, INT_MAX }, 1.0f, 1.0f, &why));
	CHECK_FALSE(g.drone_recall({ INT_MAX, INT_MIN }));
	CHECK_FALSE(g.set_drone_auto({ -1, -1 }, true));
	CHECK(g.clear_mines({ INT_MIN, 0 }, { INT_MAX, 0 }) == 0);
	CHECK(g.rearm_mines({ INT_MAX, INT_MAX }, { INT_MIN, INT_MIN }) == 0);
	CHECK_FALSE(g.move_aerostat(std::numeric_limits<float>::infinity(), 1.0f));
	CHECK(g.debug_spawn_roaming(-5) >= 0);
	// new_game wipes it all.
	g.new_game(42);
	CHECK_FALSE(g.aerostat().present);
	CHECK(g.mines_armed() == 0);
	CHECK(g.mines_spent() == 0);
	CHECK(g.contacts().empty());
	CHECK(g.roaming_walkers() == 0);
	CHECK(g.mine_blasts().empty());
	CHECK(g.roam_time() < 0.0f);
	CHECK(g.fog_of_war());
}

// ---------------------------------------------------------------- review fixes (DevPiet)

TEST_CASE("contacts: a group wiped out in plain view leaves no last_seen contact") {
	Game g;
	const CellPos cp = setup(g);
	const Vec2 c = centre(cp);
	std::vector<int> ids;
	for (int i = 0; i < 6; ++i) {
		ids.push_back(frozen(g, c.x + 8.0f + static_cast<float>(i), c.y + 8.0f));
	}
	run(g, 1.5f);
	REQUIRE(g.seen_walkers() == 6);
	for (const int i : ids) {
		g.horde.kill(i);
	}
	run(g, 3.0f);
	CHECK(contacts_of(g, ContactSource::LastSeen) == 0);
}

TEST_CASE("drone: no second drone for a spot a drone is already on; a far alert still gets one") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("drones");
	g.complete_research_now("minefields");
	const CellPos st1{ cp.x + 6, cp.y + 6 }, st2{ cp.x + 6, cp.y + 10 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("drone_station", st1, 0));
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 10 }, 0));
	REQUIRE(g.place("drone_station", st2, 0));
	const CellPos sc{ cp.x + 40, cp.y };
	REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
	REQUIRE(g.place("motion_sensor", sc, 0));
	const CellPos near_mine{ sc.x, sc.y - 4 }, far_mine{ sc.x, sc.y - 30 };
	REQUIRE(g.place_mines(near_mine, near_mine) == 1);
	REQUIRE(g.place_mines(far_mine, far_mine) == 1);
	run(g, 0.5f);
	const Vec2 p = centre(sc);
	for (int i = 0; i < 12; ++i) {
		frozen(g, p.x + 4.0f + static_cast<float>(i % 4), p.y + static_cast<float>(i / 4));
	}
	std::vector<GameEvent> evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::SensorAlert) == 1);
	CHECK(g.drones_flying() == 1);
	run(g, 2.0f);
	// A blast ~10 m from the group the first drone is on its way to: same spot, no second drone.
	frozen(g, centre(near_mine).x, centre(near_mine).y);
	evs = run(g, 1.0f);
	REQUIRE(count(evs, GameEvent::MineBlast) == 1);
	CHECK(g.drones_flying() == 1);
	// A blast 50 m further on: the second drone goes.
	frozen(g, centre(far_mine).x, centre(far_mine).y);
	evs = run(g, 1.0f);
	REQUIRE(count(evs, GameEvent::MineBlast) == 1);
	CHECK(g.drones_flying() == 2);
	// After the report the spot stays handled for a while: the first drone heads home.
	evs = run(g, 30.0f);
	CHECK(count(evs, GameEvent::DroneReport) == 2);
}

TEST_CASE("drone: the range check counts the descent; an accepted order reaches its target and reports") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("drones");
	const CellPos st{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("drone_station", st, 0));
	run(g, 0.2f);
	const Vec2 home = at(g, st).center();
	// The preview changes nothing.
	std::string why = "x";
	CHECK(g.can_drone_investigate(st, home.x + 30.0f, home.y, &why));
	CHECK(why.empty());
	CHECK(at(g, st).drone.state == DroneMode::Docked);
	CHECK_FALSE(g.can_drone_investigate({ cp.x, cp.y }, home.x, home.y, &why));
	CHECK(why == "ERR_NO_DRONE");
	REQUIRE(g.drone_investigate(st, home.x + 30.0f, home.y));
	run(g, 7.0f);
	const DroneState &d = at(g, st).drone;
	REQUIRE(d.flying());
	REQUIRE(d.z == doctest::Approx(DRONE_ALT));
	const float tx = home.x - 150.0f, ty = home.y + 40.0f;
	const float legs = (std::hypot(tx - d.x, ty - d.y) + std::hypot(home.x - tx, home.y - ty)) / DRONE_SPEED;
	const float descent = DRONE_ALT / DRONE_CLIMB;
	// Enough for both legs and the reserve but not for the descent onto the pad: refused (it would
	// have turned home before getting there).
	at_mut(g, st).drone.battery = (legs + DRONE_RESERVE_S + 1.0f) / DRONE_ENDURANCE_S;
	CHECK_FALSE(g.drone_investigate(st, tx, ty, &why));
	CHECK(why == "ERR_OUT_OF_RANGE");
	// Just enough: it gets there, reports (hover cut short by the battery) and lands.
	at_mut(g, st).drone.battery = (legs + descent + DRONE_RESERVE_S + 0.5f) / DRONE_ENDURANCE_S;
	REQUIRE(g.drone_investigate(st, tx, ty, &why));
	bool on_station = false;
	int reports = 0;
	for (int k = 0; k < 30 * 40; ++k) {
		g.step(1.0f / 30.0f);
		on_station = on_station || d.state == DroneMode::OnStation;
		reports += count(g.events, GameEvent::DroneReport);
		g.events.clear();
	}
	CHECK(on_station);
	CHECK(reports == 1);
	CHECK_FALSE(d.flying());
	CHECK(d.battery > 0.0f);
}

TEST_CASE("radar: a group is reported when the dish passes its bearing") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("radar");
	const CellPos rt{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", rt, 0));
	const Vec2 rc = at(g, rt).center();
	for (int i = 0; i < 10; ++i) {
		frozen(g, rc.x - 100.0f + static_cast<float>(i % 5), rc.y + static_cast<float>(i / 5)); // west
		frozen(g, rc.x + 100.0f + static_cast<float>(i % 5), rc.y + static_cast<float>(i / 5)); // east
	}
	int t_west = -1, t_east = -1;
	float dish_west = 0.0f;
	for (int k = 0; k < 30 * 6 && (t_west < 0 || t_east < 0); ++k) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		for (const Contact &c : g.contacts()) {
			if (c.source != ContactSource::Radar) {
				continue;
			}
			if (c.x < rc.x && t_west < 0) {
				t_west = k;
				dish_west = at(g, rt).dish;
			} else if (c.x > rc.x && t_east < 0) {
				t_east = k;
			}
		}
	}
	REQUIRE(t_west >= 0);
	REQUIRE(t_east >= 0);
	// Opposite bearings: half a rotation apart.
	CHECK(std::abs(std::abs(t_west - t_east) - static_cast<int>(RADAR_SWEEP_S * 30.0f / 2.0f)) <= 2);
	CHECK(std::fabs(wrap_angle(dish_west - yaw_of(-100.0f, 0.5f))) < 0.1f);
}

// ---------------------------------------------------------------- playtest fixes (3e)

TEST_CASE("contacts: in_sight for a group in vision, not for one in the fog; fog off sees all") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("radar");
	const CellPos rt{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", rt, 0));
	const Vec2 rc = at(g, rt).center();
	for (int i = 0; i < 10; ++i) {
		frozen(g, rc.x + 8.0f + static_cast<float>(i % 5) * 0.5f, rc.y + static_cast<float>(i / 5) * 0.5f); // by the tower
		frozen(g, rc.x - 100.0f + static_cast<float>(i % 5) * 0.5f, rc.y + static_cast<float>(i / 5) * 0.5f); // in the fog
	}
	run(g, 5.5f);
	REQUIRE(contacts_of(g, ContactSource::Radar) == 2);
	for (const Contact &c : g.contacts()) {
		if (c.source == ContactSource::Radar) {
			CHECK(c.in_sight == (c.x > rc.x));
		}
	}
	CHECK(contact_radius(0) == doctest::Approx(5.6f));
	CHECK(contact_radius(5) == doctest::Approx(4.0f + std::sqrt(5.0f) * 1.6f));
	CHECK(contact_radius(25) == doctest::Approx(12.0f));
	CHECK(contact_radius(100) == doctest::Approx(20.0f));
	CHECK(contact_radius(1000) == doctest::Approx(CONTACT_RING_MAX));
	g.set_fog_of_war(false);
	run(g, 1.1f);
	for (const Contact &c : g.contacts()) {
		CHECK(c.in_sight);
	}
}

TEST_CASE("contacts: groups with overlapping rings become one contact (counts summed); a siege ring does not collapse") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("radar");
	const CellPos rt{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", rt, 0));
	const Vec2 rc = at(g, rt).center();
	// Two groups of 20 (rings of 12 m each), 22 m apart and two contact bins apart: separate groups
	// for the clustering, but their rings overlap, so one contact of ~50.
	const float bx = std::floor((rc.x - 100.0f) / CONTACT_CLUSTER_M) * CONTACT_CLUSTER_M + CONTACT_CLUSTER_M * 0.5f;
	const float by = std::floor(rc.y / CONTACT_CLUSTER_M) * CONTACT_CLUSTER_M + CONTACT_CLUSTER_M * 0.5f;
	for (int i = 0; i < 20; ++i) {
		const float ox = static_cast<float>(i % 5) * 0.2f - 0.4f, oy = static_cast<float>(i / 5) * 0.2f - 0.4f;
		frozen(g, bx + ox, by + oy);
		frozen(g, bx + 22.0f + ox, by + oy);
	}
	run(g, 5.5f);
	REQUIRE(contacts_of(g, ContactSource::Radar) == 1);
	const Contact &m = g.contacts().back();
	CHECK(m.count == 50);
	CHECK(m.x == doctest::Approx(bx + 11.0f).epsilon(0.01));

	// A ring of 16 groups of 30 (radius 60 m): neighbours overlap, but every merged contact
	// keeps its member centres within 22 m, so the contacts stay on the ring (none in the middle).
	Game h;
	const CellPos cp2 = setup(h);
	h.complete_research_now("radar");
	REQUIRE(h.place("generator", { cp2.x + 4, cp2.y + 6 }, 0));
	REQUIRE(h.place("radar_tower", { cp2.x + 6, cp2.y + 6 }, 0));
	const Vec2 rc2 = at(h, { cp2.x + 6, cp2.y + 6 }).center();
	const Vec2 mid{ rc2.x - 80.0f, rc2.y }; // the whole ring within the 150 m radar range
	for (int k = 0; k < 16; ++k) {
		const float a = static_cast<float>(k) * 2.0f * PI / 16.0f;
		for (int i = 0; i < 30; ++i) {
			frozen(h, mid.x + std::cos(a) * 60.0f + static_cast<float>(i % 6) * 0.3f, mid.y + std::sin(a) * 60.0f + static_cast<float>(i / 6) * 0.3f);
		}
	}
	run(h, 5.5f);
	const int n = contacts_of(h, ContactSource::Radar);
	CHECK(n >= 4);
	CHECK(n < 16);
	int merged = 0;
	for (const Contact &c : h.contacts()) {
		if (c.source == ContactSource::Radar) {
			CHECK(dist_xy(c.x, c.y, mid.x, mid.y) > 38.0f);
			merged += c.count >= 50 ? 1 : 0; // two groups of 30 summed
		}
	}
	CHECK(merged >= 2);
}

TEST_CASE("contacts: a radar contact goes at the next sweep once its group is dead; sensor contacts too") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("radar");
	const CellPos rt{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("radar_tower", rt, 0));
	const Vec2 rc = at(g, rt).center();
	std::vector<int> ids;
	for (int i = 0; i < 20; ++i) {
		ids.push_back(frozen(g, rc.x - 100.0f + static_cast<float>(i % 5), rc.y + static_cast<float>(i / 5)));
	}
	run(g, 4.5f);
	REQUIRE(contacts_of(g, ContactSource::Radar) == 1);
	for (const int i : ids) {
		g.horde.kill(i);
	}
	// One contact scan (1 s) plus one rotation (4 s), not the 60 s contact life.
	run(g, 5.5f);
	CHECK(contacts_of(g, ContactSource::Radar) == 0);
	// A live group keeps its contact.
	for (int i = 0; i < 20; ++i) {
		frozen(g, rc.x - 100.0f + static_cast<float>(i % 5), rc.y + static_cast<float>(i / 5));
	}
	run(g, 12.0f);
	CHECK(contacts_of(g, ContactSource::Radar) == 1);

	// Sensor contact: the sensor's own disc reads empty once the walkers are dead.
	g.complete_research_now("motion_sensors");
	const CellPos sc{ cp.x, cp.y + 40 }; // 80 m south: far from the radar group
	REQUIRE(g.place("generator", { sc.x + 2, sc.y }, 0));
	REQUIRE(g.place("motion_sensor", sc, 0));
	run(g, 0.5f);
	ids.clear();
	for (int i = 0; i < 6; ++i) {
		ids.push_back(frozen(g, centre(sc).x + 6.0f + static_cast<float>(i), centre(sc).y));
	}
	run(g, 0.5f);
	REQUIRE(contacts_of(g, ContactSource::Sensor) == 1);
	run(g, 3.0f);
	CHECK(contacts_of(g, ContactSource::Sensor) == 1); // still there: kept
	for (const int i : ids) {
		g.horde.kill(i);
	}
	run(g, 2.5f);
	CHECK(contacts_of(g, ContactSource::Sensor) == 0);
}

TEST_CASE("drone: recall with auto-investigate on stays docked until full and a new alert arrives") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("drones");
	g.complete_research_now("minefields");
	const CellPos st{ cp.x + 6, cp.y + 6 };
	REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
	REQUIRE(g.place("drone_station", st, 0));
	const CellPos sa{ cp.x + 40, cp.y }, sb{ cp.x - 40, cp.y };
	for (const CellPos &sc : { sa, sb }) {
		REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
		REQUIRE(g.place("motion_sensor", sc, 0));
	}
	const CellPos mine{ cp.x, cp.y + 40 };
	REQUIRE(g.place_mines(mine, mine) == 1);
	run(g, 0.5f);
	for (int i = 0; i < 6; ++i) {
		frozen(g, centre(sa).x + 6.0f + static_cast<float>(i), centre(sa).y);
	}
	std::vector<GameEvent> evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::SensorAlert) == 1);
	const DroneState &d = at(g, st).drone;
	REQUIRE(d.state == DroneMode::Outbound);
	// A second alert queues while the drone is out.
	for (int i = 0; i < 6; ++i) {
		frozen(g, centre(sb).x - 6.0f - static_cast<float>(i), centre(sb).y);
	}
	evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::SensorAlert) == 1);
	CHECK(g.drone_recall(st));
	CHECK(d.recalled);
	CHECK(d.state == DroneMode::Returning);
	// Home, recharged, and the queued alert (still within its 90 s) is not taken.
	for (int k = 0; k < 30 * 40; ++k) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		REQUIRE_FALSE(d.state == DroneMode::Outbound);
	}
	CHECK(d.state == DroneMode::Docked);
	CHECK(d.battery == doctest::Approx(1.0f));
	CHECK(d.recalled);
	// A new alert (a mine blast) sends it out again, to the new spot.
	frozen(g, centre(mine).x, centre(mine).y);
	evs = run(g, 0.5f);
	REQUIRE(count(evs, GameEvent::MineBlast) == 1);
	CHECK(d.state == DroneMode::Outbound);
	CHECK_FALSE(d.recalled);
	CHECK(dist_xy(d.tx, d.ty, centre(mine).x, centre(mine).y) < 1.0f);
	// A manual order also clears the hold; recall while charging (not flying) is refused.
	CHECK(g.drone_recall(st));
	run(g, 15.0f);
	REQUIRE_FALSE(d.flying());
	CHECK_FALSE(g.drone_recall(st));
	at_mut(g, st).drone.battery = 1.0f;
	REQUIRE(g.drone_investigate(st, d.x + 30.0f, d.y));
	CHECK_FALSE(d.recalled);
}

TEST_CASE("drone: dense smoke blinds the camera; the drone_thermal research sees through it") {
	CHECK(research_info(research_from_id("drone_thermal")).prereq == research_from_id("drones"));
	CHECK(std::string(research_info(research_from_id("drone_thermal")).branch) == "intel");
	for (int thermal = 0; thermal < 2; ++thermal) {
		CAPTURE(thermal);
		Game g;
		const CellPos cp = setup(g);
		g.complete_research_now("drones");
		if (thermal) {
			g.complete_research_now("drone_thermal");
		}
		const CellPos st{ cp.x + 6, cp.y + 6 };
		REQUIRE(g.place("generator", { cp.x + 4, cp.y + 6 }, 0));
		REQUIRE(g.place("drone_station", st, 0));
		const CellPos sc{ cp.x + 40, cp.y };
		REQUIRE(g.place("generator", { sc.x, sc.y + 2 }, 0));
		REQUIRE(g.place("motion_sensor", sc, 0));
		run(g, 0.5f);
		const Vec2 p = centre(sc);
		for (int i = 0; i < 12; ++i) {
			frozen(g, p.x + 4.0f + static_cast<float>(i % 4), p.y + static_cast<float>(i / 4));
		}
		const Vec2 gp{ p.x + 5.5f, p.y + 1.0f };
		g.debug_smoke(gp.x, gp.y, 10.0f, 2.0f, 600.0f); // a dense bank over the whole group
		std::vector<GameEvent> evs = run(g, 0.5f);
		REQUIRE(count(evs, GameEvent::SensorAlert) == 1); // the sensor feels movement through smoke
		const DroneState &d = at(g, st).drone;
		run(g, 10.0f);
		REQUIRE(d.state == DroneMode::OnStation);
		if (thermal) {
			CHECK(g.point_seen(gp.x, gp.y)); // (without it the motion sensor's disc still shows the spot)
		}
		evs = run(g, 21.0f);
		const GameEvent *r = find(evs, GameEvent::DroneReport);
		REQUIRE(r != nullptr);
		CHECK(r->a == (thermal ? 10 : 0));
	}
}
