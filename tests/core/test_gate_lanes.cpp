// SecPiet gate-lane review (on 2d84cd7): turn-taking at a one-lane gate must always settle, and the lane
// a vehicle holds stays keyed by the gate's anchor cell when a vehicle gate replaces the gate under it.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

CellPos setup_lanes(Game &g) {
	g.new_game(42);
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
	g.materials = 100000;
	g.set_auto_repair(false);
	g.set_fog_of_war(false);
	g.complete_research_now("motor_pool");
	g.complete_research_now("heavy_armour");
	g.events.clear();
	return g.command_post_cell();
}

void step_lanes(Game &g, float dt) {
	g.step(dt);
	g.horde.clear();
	g.events.clear();
}

} // namespace

// The vehicle holding a gate lane used to treat one waiting at the holding line in front of it (same side,
// held back because somebody on the far side had waited longer than VEH_LANE_FAIR_S) as a queue to wait in:
// no steering round it, block counters reset every substep. The waiter waited for the far side, the far
// side for the lane holder, the lane holder for the waiter: all three stood still for ever (fuzz: 16 of
// 200 seeds left vehicles waiting 400+ s). Only a vehicle without the lane queues behind a waiter now.
TEST_CASE("SecPiet lanes: a lane holder stuck behind a waiter on its own side does not deadlock the gate") {
	Game g;
	const CellPos cp = setup_lanes(g);
	const int wy = cp.y - 12;
	REQUIRE(g.build_wall_line({ cp.x - 40, wy }, { cp.x + 40, wy }) > 0);
	REQUIRE(g.place("vehicle_gate", { cp.x, wy }, 0));
	const int gc = g.cell_index(Game::vehicle_gate_origin({ cp.x, wy }, 0));
	const float line_y = (static_cast<float>(wy) + 0.5f) * CELL;
	const float gx = (static_cast<float>(cp.x) + 0.5f) * CELL;
	// The lane holder: 19 m south of the gate line, crossing north.
	const int h = g.debug_spawn_vehicle(VehicleKind::Mrap, gx, line_y + 19.0f);
	REQUIRE(g.order_vehicle(h, "move", Vec2{ gx - 16.0f, line_y - 20.0f }, {}));
	step_lanes(g, 1.0f / 30.0f);
	REQUIRE(g.vehicle(h)->lane_cell == gc);
	const int side = g.vehicle(h)->lane_side;
	// A waiter right in front of it (inside the holding line), and one on the far side that has waited long.
	const int w = g.debug_spawn_vehicle(VehicleKind::Mrap, gx, line_y + 12.5f);
	REQUIRE(g.order_vehicle(w, "move", Vec2{ gx + 16.0f, line_y - 20.0f }, {}));
	const int f = g.debug_spawn_vehicle(VehicleKind::Mrap, gx + 2.0f, line_y - 14.0f);
	REQUIRE(g.order_vehicle(f, "move", Vec2{ gx + 20.0f, line_y + 24.0f }, {}));
	Vehicle *fv = g.vehicle_mut(f);
	fv->lane_wait_cell = gc;
	fv->lane_side = -side;
	fv->lane_wait_t = 100.0f;
	bool settled = false, w_waited = false;
	float t = 0.0f;
	while (t < 300.0f && !settled) {
		step_lanes(g, 1.0f / 30.0f);
		t += 1.0f / 30.0f;
		w_waited = w_waited || g.vehicle(w)->lane_wait_cell == gc;
		settled = true;
		for (const Vehicle &v : g.vehicles()) {
			settled = settled && (!v.has_goal || v.arrived);
		}
	}
	CHECK(w_waited); // the set-up held: the waiter stood at the holding line
	CHECK(settled);
	for (const Vehicle &v : g.vehicles()) {
		CHECK(v.lane_cell == -1);
		CHECK(v.lane_wait_cell == -1);
	}
	const Vehicle &fd = *g.vehicle(f);
	CHECK_FALSE(fd.unreachable); // the far side got its turn
	CHECK(std::hypot(fd.x - (gx + 20.0f), fd.y - (line_y + 24.0f)) < 8.0f);
}

// A vehicle gate built over a normal gate kept the old gate's cell as the key of the lane its vehicles
// held, while those arriving claimed the vehicle gate's anchor cell: two lanes for one gateway, both
// directions in it at once (fuzz: 415 substeps over 6 of 200 seeds). The key follows the anchor now.
TEST_CASE("SecPiet lanes: a vehicle gate built over a gate in use keeps one lane, keyed by its anchor") {
	Game g;
	const CellPos cp = setup_lanes(g);
	const int wy = cp.y - 12;
	REQUIRE(g.build_wall_line({ cp.x - 40, wy }, { cp.x + 40, wy }) > 0);
	REQUIRE(g.place("gate", { cp.x, wy }, 0));
	const int old_cell = g.cell_index({ cp.x, wy });
	const float line_y = (static_cast<float>(wy) + 0.5f) * CELL;
	const float gx = (static_cast<float>(cp.x) + 0.5f) * CELL;
	const int a = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, gx, line_y + 14.0f);
	REQUIRE(g.order_vehicle(a, "move", Vec2{ gx, line_y - 20.0f }, {}));
	step_lanes(g, 1.0f / 30.0f);
	REQUIRE(g.vehicle(a)->lane_cell == old_cell);
	const int side = g.vehicle(a)->lane_side;
	// The new vehicle gate has the old gate as its east cell: a different anchor.
	REQUIRE(g.place("vehicle_gate", { cp.x - 1, wy }, 0));
	const int anchor = g.cell_index(Game::vehicle_gate_origin({ cp.x - 1, wy }, 0));
	REQUIRE(anchor != old_cell);
	// One arriving from the far side right away.
	const int b = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, gx - 2.0f, line_y - 14.0f);
	REQUIRE(g.order_vehicle(b, "move", Vec2{ gx - 2.0f, line_y + 24.0f }, {}));
	bool both_ways = false;
	for (int s = 0; s < 30 * 60; ++s) {
		step_lanes(g, 1.0f / 30.0f);
		const Vehicle &va = *g.vehicle(a), &vb = *g.vehicle(b);
		for (const Vehicle *v : { &va, &vb }) {
			if (v->lane_cell >= 0) {
				CHECK(v->lane_cell == anchor);
			}
		}
		both_ways = both_ways || (va.lane_cell >= 0 && vb.lane_cell >= 0 && va.lane_side != vb.lane_side);
	}
	CHECK(side != 0);
	CHECK_FALSE(both_ways);
	CHECK(std::hypot(g.vehicle(a)->x - gx, g.vehicle(a)->y - (line_y - 20.0f)) < 8.0f);
	CHECK(std::hypot(g.vehicle(b)->x - (gx - 2.0f), g.vehicle(b)->y - (line_y + 24.0f)) < 8.0f);
}
