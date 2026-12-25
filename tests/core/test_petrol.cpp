// Petrol stations and the fuel run (docs/ARCHITECTURE.md "Petrol stations and the fuel run"): stations on
// every map, claiming, the tanker's round trip, night, a dry station, an empty base, the tanker blowing up.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

struct Ev {
	int claimed = 0, ended = 0, blast = 0, lost = 0, done = 0;
	std::string why;
};

Ev run(Game &g, float seconds, bool clear = true) {
	Ev r;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear) {
			g.horde.clear();
		}
		for (const GameEvent &e : g.events) {
			r.claimed += e.type == GameEvent::StationClaimed ? 1 : 0;
			r.blast += e.type == GameEvent::TankerExploded ? 1 : 0;
			r.lost += e.type == GameEvent::VehicleLost ? 1 : 0;
			r.done += e.type == GameEvent::VehicleOrderDone ? 1 : 0;
			if (e.type == GameEvent::FuelRunEnded) {
				++r.ended;
				r.why = e.key;
			}
		}
		g.events.clear();
	}
	return r;
}

// A real map; the station nearest the post that a vehicle can reach.
int nearest_station(const Game &g) {
	const Vec2 c = g.base_center();
	int best = -1;
	float bd = 1e9f;
	for (size_t i = 0; i < g.terrain.stations.size(); ++i) {
		const Vec2 s = g.terrain.stations[i].center();
		const float d = std::hypot(s.x - c.x, s.y - c.y);
		if (d < bd) {
			bd = d;
			best = static_cast<int>(i);
		}
	}
	return best;
}

int setup(Game &g, int &tanker) {
	g.new_game(42);
	g.set_supply_line(false);
	g.set_fog_of_war(false);
	g.events.clear();
	const int s = nearest_station(g);
	REQUIRE(s >= 0);
	const Vec2 p = g.post_parking_point();
	tanker = g.debug_spawn_vehicle(VehicleKind::FuelTanker, p.x, p.y);
	return s;
}

const Vehicle &veh(const Game &g, int id) {
	const Vehicle *v = g.vehicle(id);
	REQUIRE(v != nullptr);
	return *v;
}

} // namespace

TEST_CASE("petrol: every map has stations by the road, clear of the base, that vehicles can reach") {
	int total = 0, reachable = 0;
	for (uint64_t seed = 1; seed <= 24; ++seed) {
		Game g;
		g.new_game(seed);
		CAPTURE(seed);
		CHECK(g.terrain.stations.size() >= 2);
		REQUIRE(g.petrol_sites().size() == g.terrain.stations.size());
		const int id = g.debug_spawn_vehicle(VehicleKind::FuelTanker, g.post_parking_point().x, g.post_parking_point().y);
		for (size_t i = 0; i < g.terrain.stations.size(); ++i) {
			const PetrolStation &s = g.terrain.stations[i];
			const Vec2 c = s.center();
			++total;
			CHECK(std::hypot(c.x - g.terrain.w * CELL * 0.5f, c.y - g.terrain.h * CELL * 0.5f) > 80.0f);
			CHECK(g.petrol_sites()[i].fuel >= STATION_FUEL_MIN);
			CHECK(g.petrol_sites()[i].fuel <= STATION_FUEL_MAX);
			CHECK(!g.petrol_sites()[i].claimed);
			for (int b = 0; b < 2; ++b) {
				const Vec2 q = s.bay(b);
				CHECK(g.terrain.at(static_cast<int>(q.x / CELL), static_cast<int>(q.y / CELL)) == Terrain::Road);
				CHECK(std::hypot(q.x - c.x, q.y - c.y) < STATION_REACH_M);
			}
			reachable += g.check_vehicle_order(id, "fuel_run", c, Vec2{}).ok ? 1 : 0;
		}
	}
	MESSAGE(total << " stations, " << reachable << " reachable");
	CHECK(reachable >= total * 9 / 10);
}

TEST_CASE("petrol: research, requisition and vehicle data agree") {
	const ResearchInfo &r = research_info(research_from_id("fuel_runs"));
	CHECK(std::string(r.branch) == "economy");
	CHECK(r.prereq == static_cast<int>(Research::MotorPool));
	Game g;
	g.new_game(42);
	const VehicleInfo &vi = vehicle_info(VehicleKind::FuelTanker);
	CHECK(vehicle_kind_from_id("fuel_tanker") == static_cast<int>(VehicleKind::FuelTanker));
	CHECK(!veh_wide(VehicleKind::FuelTanker));
	bool found = false;
	for (const RequisitionView &v : g.requisitions()) {
		if (std::string(v.id) == "fuel_tanker") {
			found = true;
			CHECK(v.cost == vi.cp);
			CHECK(v.soldiers == vi.crew);
			CHECK(std::string(v.required) == "fuel_runs");
		}
	}
	CHECK(found);
}

TEST_CASE("petrol: order checks") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	const Vec2 post = g.base_center();
	const int jeep = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, post.x, post.y + 20.0f);
	CHECK(g.check_vehicle_order(jeep, "fuel_run", c, Vec2{}).reason == "ERR_NOT_TANKER");
	CHECK(g.check_vehicle_order(t, "fuel_run", post, Vec2{}).reason == "ERR_NO_STATION");
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(g.check_vehicle_order(t, "fuel_run", Vec2{ nan, nan }, Vec2{}).reason == "ERR_NO_STATION");
	CHECK(!g.order_vehicle(t, "fuel_run", Vec2{ nan, 1e30f }, Vec2{}));
	g.fuel = 0.0f;
	CHECK(g.check_vehicle_order(t, "move", c, Vec2{}).reason == "ERR_NO_FUEL");
	CHECK(g.check_vehicle_order(t, "fuel_run", c, Vec2{}).ok); // a dry base can still fetch fuel
	g.petrol_site_mut(s).fuel = 0.0f;
	CHECK(g.check_vehicle_order(t, "fuel_run", c, Vec2{}).reason == "ERR_STATION_EMPTY");
}

TEST_CASE("petrol: a patrol claims a station, the dead hold it up") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	const Vec2 b = g.terrain.stations[static_cast<size_t>(s)].bay(0);
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	run(g, 10.0f);
	CHECK(!g.petrol_sites()[static_cast<size_t>(s)].claimed); // nobody there
	const int apc = g.debug_spawn_vehicle(VehicleKind::FuelTanker, b.x, b.y);
	(void)apc;
	for (int i = 0; i < 300; ++i) {
		g.horde.clear();
		g.horde.spawn(c.x + 20.0f, c.y, 0.0f, 7u);
		g.step(1.0f / 30.0f);
	}
	CHECK(!g.petrol_sites()[static_cast<size_t>(s)].claimed);
	CHECK(g.petrol_sites()[static_cast<size_t>(s)].contested);
	const Ev e = run(g, STATION_CLAIM_S + 1.0f);
	CHECK(e.claimed == 1);
	CHECK(g.petrol_sites()[static_cast<size_t>(s)].claimed);
}

TEST_CASE("petrol: the tanker drives to and fro until the station is dry") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	PetrolSite &p = g.petrol_site_mut(s);
	p.fuel = 250.0f; // two trips
	g.fuel = 0.0f; // and the base has nothing at all
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	REQUIRE(g.order_vehicle(t, "fuel_run", c, Vec2{}));
	CHECK(veh(g, t).order == VehOrder::FuelRun);
	CHECK(g.petrol_tankers(s) == 1);
	Ev all;
	float secs = 0.0f;
	while (all.ended == 0 && secs < 460.0f) {
		const Ev e = run(g, 5.0f);
		all.claimed += e.claimed;
		all.ended += e.ended;
		all.done += e.done;
		all.why = e.ended ? e.why : all.why;
		secs += 5.0f;
	}
	MESSAGE("two trips took " << secs << " s, station at " << std::hypot(c.x - g.base_center().x, c.y - g.base_center().y) << " m");
	CHECK(all.claimed == 1);
	CHECK(all.ended == 1);
	CHECK(all.why == "empty");
	CHECK(all.done == 0); // no report per trip
	CHECK(g.petrol_sites()[static_cast<size_t>(s)].fuel == 0.0f);
	CHECK(g.fuel > 200.0f); // 250 L less what the tanker and the base burned, + the 10:00 drop at most
	CHECK(veh(g, t).tanker.leg == TankerLeg::None);
	CHECK(g.petrol_tankers(s) == 0);
}

TEST_CASE("petrol: a full store holds the tanker, a new order ends the run and keeps the load") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	const Vec2 park = g.post_parking_point();
	REQUIRE(g.order_vehicle(t, "fuel_run", c, Vec2{}));
	g.vehicle_mut(t)->tanker.load = 100.0f;
	g.vehicle_mut(t)->tanker.leg = TankerLeg::Home;
	g.vehicle_mut(t)->order = VehOrder::Return;
	g.fuel = g.fuel_cap();
	run(g, 20.0f);
	CHECK(veh(g, t).tanker.leg == TankerLeg::Drain);
	CHECK(veh(g, t).tanker.load > 80.0f);
	REQUIRE(g.order_vehicle(t, "move", Vec2{ park.x + 12.0f, park.y }, Vec2{}));
	CHECK(veh(g, t).tanker.leg == TankerLeg::None);
	const float load = veh(g, t).tanker.load;
	g.fuel = 100.0f;
	run(g, 10.0f);
	CHECK(veh(g, t).tanker.load == load); // out in the yard: nothing drains
	REQUIRE(g.order_vehicle(t, "return", Vec2{}, Vec2{}));
	run(g, 40.0f);
	CHECK(veh(g, t).tanker.load == doctest::Approx(0.0f));
	CHECK(g.fuel > 150.0f);
}

TEST_CASE("petrol: no trips at night, the run goes on in the morning") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	g.skip_to_night();
	run(g, 0.5f);
	REQUIRE(g.clock.is_night());
	REQUIRE(g.order_vehicle(t, "fuel_run", c, Vec2{}));
	run(g, 30.0f);
	CHECK(g.petrol_tankers(s) == 1);
	CHECK(std::hypot(veh(g, t).x - g.base_center().x, veh(g, t).y - g.base_center().y) < 60.0f);
	CHECK(veh(g, t).order == VehOrder::Return);
	while (g.clock.is_night() && !g.game_over) {
		run(g, 5.0f);
	}
	run(g, 8.0f);
	CHECK(veh(g, t).order == VehOrder::FuelRun);
}

TEST_CASE("petrol: the dead at an unclaimed station call the run off") {
	Game g;
	int t = 0;
	const int s = setup(g, t);
	const Vec2 b = g.terrain.stations[static_cast<size_t>(s)].bay(0);
	const Vec2 c = g.terrain.stations[static_cast<size_t>(s)].center();
	const int t2 = g.debug_spawn_vehicle(VehicleKind::FuelTanker, b.x, b.y);
	REQUIRE(g.order_vehicle(t2, "fuel_run", c, Vec2{}));
	std::string why;
	for (int i = 0; i < static_cast<int>((TANKER_WAIT_S + 5.0f) * 30.0f); ++i) {
		g.horde.clear();
		g.horde.spawn(c.x + 22.0f, c.y, 0.0f, 7u);
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			why = e.type == GameEvent::FuelRunEnded ? e.key : why;
		}
		g.events.clear();
	}
	CHECK(why == "dead");
	CHECK(veh(g, t2).order == VehOrder::Return);
}

TEST_CASE("petrol: a loaded tanker blows up, an empty one just burns") {
	Game g;
	int t = 0;
	setup(g, t);
	const Vec2 p = g.base_center();
	for (const float load : { 0.0f, 120.0f }) {
		const int id = g.debug_spawn_vehicle(VehicleKind::FuelTanker, p.x + 70.0f, p.y);
		const int jeep = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x + 70.0f, p.y + 6.0f);
		g.vehicle_mut(id)->tanker.load = load;
		g.vehicle_mut(id)->hp = 0.5f;
		g.horde.clear();
		g.horde.spawn(veh(g, id).x + 1.5f, veh(g, id).y, 0.0f, 3u);
		const Ev e = run(g, 2.0f, false);
		CAPTURE(load);
		CHECK(!veh(g, id).alive());
		CHECK(e.blast == (load > 0.0f ? 1 : 0));
		CHECK((veh(g, jeep).hp < 300.0f) == (load > 0.0f));
		g.vehicle_mut(jeep)->hp = 0.0f;
		run(g, 1.0f);
	}
}
