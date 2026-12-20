// Playtest 2026-12-20: a second tank ordered from High Command did not get into the heavy hangar.
// Two tanks arrive by convoy, one hangar (two L bays), every door direction: both must end in a bay, also
// when a 4x4 took a hangar bay before any tank was ordered (it gives the bay up and parks outside).
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

void flat_tb(Game &g) {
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

} // namespace

TEST_CASE("tank bays: two tanks requisitioned one after the other both park in the hangar (every door direction)") {
	for (const int rot : { 0, 2, 4, 6 }) {
		for (const int variant : { 0, 1, 2, 3 }) {
			// 0: one after the other, 1: both tanks together, 2: a 4x4 parked first,
			// 3: a 4x4 and both tanks together (the 4x4 is still inbound when the second tank claims its bay).
			const bool together = variant == 1 || variant == 3;
			CAPTURE(rot);
			CAPTURE(variant);
			Game g;
			g.new_game(42);
			flat_tb(g);
			g.materials = 100000;
			g.set_auto_repair(false);
			g.set_fog_of_war(false);
			g.complete_research_now("motor_pool");
			g.complete_research_now("heavy_armour");
			g.debug_add_cp(5000.0f);
			const CellPos cp = g.command_post_cell();
			for (int i = 0; i < 6; ++i) {
				REQUIRE(g.place("tent", { cp.x + 12 + (i % 2) * 4, cp.y - 17 + (i / 2) * 4 }, 0));
			}
			// Road loop round the post, the hangar against it with its doors on the road.
			const int L = 9;
			REQUIRE(g.place_road({ cp.x - L, cp.y - L }, { cp.x + L, cp.y - L }, "path") > 0);
			REQUIRE(g.place_road({ cp.x + L, cp.y - L }, { cp.x + L, cp.y + L }, "path") > 0);
			REQUIRE(g.place_road({ cp.x + L, cp.y + L }, { cp.x - L, cp.y + L }, "path") > 0);
			REQUIRE(g.place_road({ cp.x - L, cp.y + L }, { cp.x - L, cp.y - L }, "path") > 0);
			REQUIRE(g.place_road({ cp.x, cp.y - 22 }, { cp.x, cp.y - L }, "path") > 0);
			bool placed = false;
			CellPos hc{};
			// Nearest valid spot to the post for this door direction (the doors on the road loop).
			for (int rr = 1; rr < 18 && !placed; ++rr) {
				for (int oy = -rr; oy <= rr && !placed; ++oy) {
					for (int ox = -rr; ox <= rr && !placed; ++ox) {
						if (std::max(std::abs(ox), std::abs(oy)) != rr) {
							continue;
						}
						const CellPos c{ cp.x + ox, cp.y + oy };
						if (g.can_place("heavy_hangar", c, rot).valid) {
							REQUIRE(g.place("heavy_hangar", c, rot));
							placed = true;
							hc = c;
						}
					}
				}
			}
			REQUIRE(placed);
			const int r = 22;
			REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }) > 0);
			REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r }, { cp.x + r, cp.y + r }) > 0);
			REQUIRE(g.build_wall_line({ cp.x + r, cp.y + r }, { cp.x - r, cp.y + r }) > 0);
			REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r }, { cp.x - r, cp.y - r }) > 0);
			REQUIRE(g.place("vehicle_gate", { cp.x, cp.y - r }, 0));
			const int hangar = g.struct_at[static_cast<size_t>(g.cell_index(hc))];
			auto settle = [&](float limit) {
				for (float t = 0.0f; t < limit; t += 1.0f / 30.0f) {
					g.step(1.0f / 30.0f);
					g.horde.clear();
					g.events.clear();
					bool all = !g.vehicles().empty();
					for (const Vehicle &v : g.vehicles()) {
						// The 4x4 that gave its bay up ends outside, parked (arrived) rather than in a bay.
						const bool parked = v.kind == VehicleKind::Patrol4x4 && variant >= 2 ? (v.in_bay || (v.arrived && v.bay < 0)) : v.in_bay;
						all = all && parked && !v.inbound;
					}
					if (all) {
						return true;
					}
				}
				return false;
			};
			if (variant == 3) {
				REQUIRE(g.requisition("patrol_4x4"));
				g.debug_add_cp(5000.0f);
			}
			if (variant == 2) {
				// A 4x4 came first, before any tank was on its way: it took a hangar bay (no garage).
				REQUIRE(g.requisition("patrol_4x4"));
				CHECK(settle(400.0f));
				g.debug_add_cp(5000.0f);
			}
			REQUIRE(g.requisition("mbt"));
			if (!together) {
				CHECK(settle(400.0f));
			}
			g.debug_add_cp(5000.0f);
			REQUIRE(g.requisition("mbt"));
			const bool ok = settle(400.0f);
			if (!ok) {
				for (const Vehicle &v : g.vehicles()) {
					std::printf("rot %d together %d: tank %d at (%.1f, %.1f) yaw %.2f home %d bay %d in_bay %d apron %d inbound %d unreachable %d state %d\n", rot,
							together, v.id, v.x, v.y, v.yaw, v.home, v.bay, v.in_bay, v.on_apron, v.inbound, v.unreachable, static_cast<int>(v.state));
				}
			}
			CHECK(ok);
			for (const Vehicle &v : g.vehicles()) {
				CHECK_FALSE(v.inbound); // a convoy that lost its bay on the way still arrives
				CHECK((v.bay < 0 || (v.home >= 0 && v.home < static_cast<int>(g.structures.size()))));
			}
			int light_out = 0;
			int in_hangar = 0;
			for (const Vehicle &v : g.vehicles()) {
				in_hangar += v.home == hangar && v.in_bay && v.kind == VehicleKind::Mbt ? 1 : 0;
				light_out += v.kind == VehicleKind::Patrol4x4 && v.bay < 0 && !v.in_bay && v.on_apron ? 1 : 0;
			}
			CHECK(light_out == (variant >= 2 ? 1 : 0)); // the 4x4 gave its hangar bay up and parked outside
			CHECK(in_hangar == 2);
		}
	}
}
