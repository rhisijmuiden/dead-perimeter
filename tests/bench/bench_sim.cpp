// Core simulation benchmark (not a unit test). Build + run:
//   scons core_bench && ./build/tests/core_bench [seconds]
// Scenarios:
//   - flow-field rebuild on the 256x256 map with a walled base;
//   - sim step time with 500 / 2,000 / 5,000 zombies attacking a walled base with 6 MG nests.
//     The horde is topped up every step so the count stays at N while the MGs kill, and the
//     base is "repaired" (structure HP back to max once it drops below 30 %) so the siege lasts
//     the whole run and the numbers do not depend on balance tuning (game over, wall HP, DPS).
//   - power network computation with 300 / 1,000 / 3,000 nodes on a pole grid.
//   - economy: a bigger walled base by day with 40 survivors, 30 economy buildings (4 windmills,
//     3 batteries, fields, farmhouses, pumps, tents, storage) and 2,000 walkers attacking it;
//     plus the cost of a job re-assignment and of a build/demolish cycle (structure change:
//     flow field + power + jobs + survivor paths).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t0) {
	return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// A 25x25 wall ring around the command post, a gate, a generator, two poles and six MG nests
// whose 120 degree arcs cover every direction.
void build_base(Game &g) {
	g.materials = 1000000;
	const CellPos cp = g.command_post_cell();
	const int r = 12;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	g.build_wall_line({ x0, y0 }, { x1, y0 });
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	g.place("gate", { cp.x, y0 }, 0);
	g.place("generator", { cp.x - 3, cp.y + 3 }, 0);
	g.place("pole", { cp.x + 3, cp.y - 3 }, 0);
	g.place("pole", { cp.x - 3, cp.y - 3 }, 0);
	const int rot[6] = { 0, 1, 3, 4, 5, 7 };
	const int ox[6] = { 0, 6, 6, 0, -6, -6 };
	const int oy[6] = { -6, -4, 4, 6, 4, -4 };
	for (int i = 0; i < 6; ++i) {
		g.place("mg_nest", { cp.x + ox[i] + 1, cp.y + oy[i] + 1 }, rot[i]);
	}
	g.ammo = 100000000;
	g.fuel = 100000.0f;
}

void spawn_ring(Game &g, Rng &rng, int n) {
	const Vec2 c = cell_center(g.command_post_cell().x, g.command_post_cell().y);
	for (int k = 0; k < n; ++k) {
		for (int tries = 0; tries < 50; ++tries) {
			const float a = rng.range(0.0f, 2.0f * PI);
			const float rr = rng.range(45.0f, 75.0f);
			const float px = c.x + std::cos(a) * rr, py = c.y + std::sin(a) * rr;
			const int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
			if (!g.terrain.in_bounds(gx, gy)) {
				continue;
			}
			const int ci = g.terrain.idx(gx, gy);
			if (g.is_blocked(ci) || !g.flow.reachable(ci)) {
				continue;
			}
			g.horde.spawn(px, py, rng.range(0.85f, 1.15f), static_cast<uint32_t>(rng.next()));
			break;
		}
	}
}

void repair(Game &g) {
	for (Structure &st : g.structures) {
		if (st.alive() && st.hp < 0.3f * st.max_hp) {
			st.hp = st.max_hp;
		}
	}
}

double percentile(std::vector<double> v, double p) {
	if (v.empty()) {
		return 0.0;
	}
	std::sort(v.begin(), v.end());
	const size_t i = static_cast<size_t>(p * static_cast<double>(v.size() - 1));
	return v[i];
}

void bench_flow() {
	Game g;
	g.new_game(42);
	build_base(g);
	const int reps = 40;
	g.rebuild_flow(); // warm
	const Clock::time_point t0 = Clock::now();
	for (int i = 0; i < reps; ++i) {
		g.rebuild_flow();
	}
	std::printf("flow rebuild 256x256        : %8.3f ms (avg of %d)\n", ms_since(t0) / reps, reps);
}

void bench_power(int count) {
	// Poles on a 10 m grid with a generator every 50th node and every 3rd node a consumer.
	std::vector<PowerNode> nodes(static_cast<size_t>(count));
	const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
	for (int i = 0; i < count; ++i) {
		PowerNode &n = nodes[static_cast<size_t>(i)];
		n.x = static_cast<float>(i % side) * 10.0f + 3.0f;
		n.y = static_cast<float>(i / side) * 10.0f + 3.0f;
		n.role = i % 50 == 0 ? PowerRole::Generator : (i % 3 == 0 ? PowerRole::Consumer : PowerRole::Pole);
	}
	size_t links = compute_power(nodes).size(); // warm
	const int reps = count > 1000 ? 5 : 20;
	const Clock::time_point t0 = Clock::now();
	for (int r = 0; r < reps; ++r) {
		links += compute_power(nodes).size();
	}
	std::printf("power network %5d nodes    : %8.3f ms (avg of %d, %zu links)\n", count, ms_since(t0) / reps, reps,
			links / static_cast<size_t>(reps + 1));
}

void bench_steps(int n, float seconds) {
	Game g;
	g.new_game(42);
	build_base(g);
	g.skip_to_night();
	g.step(1.0f / 30.0f); // dusk: natural horde spawns
	Rng rng(n * 7919u + 1u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	int kills0 = g.zombies_killed;
	int wall_damage_steps = 0;
	uint32_t hp0 = g.walls_hp_version;
	uint32_t flow0 = g.flow_rebuilds;
	int game_over_at = -1;
	for (int s = 0; s < steps; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		g.events.clear();
		g.shots.clear();
		if (g.walls_hp_version != hp0) {
			++wall_damage_steps;
			hp0 = g.walls_hp_version;
		}
		if (g.game_over) {
			game_over_at = s;
			break;
		}
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("step  %5d zombies          : mean %7.3f  p95 %7.3f  max %7.3f ms | steps %d, kills %d, "
				"steps with wall damage %d, flow rebuilds %u%s\n",
			n, sum / static_cast<double>(times.size()), percentile(times, 0.95), percentile(times, 1.0),
			static_cast<int>(times.size()), g.zombies_killed - kills0, wall_damage_steps, g.flow_rebuilds - flow0,
			game_over_at >= 0 ? " (GAME OVER, stopped early)" : "");
}


// 30 economy buildings on a 4-cell lattice inside a 37x37 wall ring (1-cell lanes between them),
// a gate, a generator and six MG nests; 40 survivors.
void build_economy_base(Game &g) {
	g.materials = 1000000;
	const CellPos cp = g.command_post_cell();
	const int r = 18;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	g.build_wall_line({ x0, y0 }, { x1, y0 });
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	g.place("gate", { cp.x, y0 }, 0);
	g.place("gate", { cp.x, y1 }, 0);
	g.place("generator", { cp.x - 3, cp.y + 3 }, 0);
	const int rot[6] = { 0, 1, 3, 4, 5, 7 };
	const int ox[6] = { 0, 15, 15, 0, -15, -15 };
	const int oy[6] = { -15, -10, 10, 15, 10, -10 };
	for (int i = 0; i < 6; ++i) {
		g.place("mg_nest", { cp.x + ox[i], cp.y + oy[i] }, rot[i]);
	}
	const char *kinds[30] = { "windmill", "windmill", "windmill", "windmill", "battery", "battery", "battery", "field",
		"field", "field", "field", "field", "field", "farmhouse", "farmhouse", "farmhouse", "hand_pump", "hand_pump",
		"hand_pump", "water_pump", "water_pump", "warehouse", "warehouse", "water_tower", "tent", "tent", "tent", "tent",
		"tent", "tent" };
	int placed = 0, slot = 0;
	for (int k = 0; k < 30; ++k) {
		for (; slot < 81; ++slot) {
			const int i = slot % 9 - 4, j = slot / 9 - 4;
			if (std::abs(i) <= 1 && std::abs(j) <= 1) {
				continue; // keep the command post surroundings open
			}
			if (g.place(kinds[k], { cp.x + i * 4, cp.y + j * 4 }, 0)) {
				++placed;
				++slot;
				break;
			}
		}
	}
	while (g.survivors.size() < 40) {
		g.add_survivor();
	}
	g.ammo = 100000000;
	g.fuel = 100000.0f;
	g.food = 1000.0f;
	g.water = 1000.0f;
	if (placed != 30) {
		std::printf("  (economy base: only %d of 30 buildings placed)\n", placed);
	}
}

void bench_economy(int n, float seconds) {
	Game g;
	g.new_game(42);
	build_economy_base(g);
	g.clock.minutes = 9.0f * 60.0f; // by day: everyone at work, walking
	g.step(1.0f / 30.0f);
	Rng rng(n * 7919u + 3u);
	spawn_ring(g, rng, n);
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	for (int s = 0; s < steps; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		g.events.clear();
		g.shots.clear();
		if (g.game_over) {
			break;
		}
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	int working = 0;
	for (const Survivor &sv : g.survivors) {
		working += sv.cat != JobCat::None ? 1 : 0;
	}
	std::printf("economy step %2zu surv %5d zom : mean %7.3f  p95 %7.3f  max %7.3f ms | steps %d, working %d, "
				"battery %.1f kWh, flow rebuilds %u%s\n",
			g.survivors.size(), n, sum / static_cast<double>(times.size()), percentile(times, 0.95), percentile(times, 1.0),
			static_cast<int>(times.size()), working, g.battery_kwh(), g.flow_rebuilds, g.game_over ? " (GAME OVER)" : "");

	if (n > 0) {
		return; // the micro benchmarks below run once, on the walker-free base
	}
	// Job re-assignment (set_job_priority re-fills every slot).
	const std::vector<std::string> a = { "food", "water", "defence", "repair" }, b = { "defence", "water", "food", "repair" };
	const int reps = 2000;
	Clock::time_point t0 = Clock::now();
	for (int i = 0; i < reps; ++i) {
		g.set_job_priority(i % 2 ? a : b);
	}
	std::printf("economy assign_jobs           : %8.4f ms (avg of %d)\n", ms_since(t0) / reps, reps);

	// Structure change: place + demolish a pole, then one substep (flow field, power, jobs, paths).
	const CellPos cp = g.command_post_cell();
	const int creps = 40;
	t0 = Clock::now();
	for (int i = 0; i < creps; ++i) {
		g.place("pole", { cp.x - 2, cp.y - 2 }, 0);
		g.step(1.0f / 30.0f);
		g.demolish({ cp.x - 2, cp.y - 2 });
		g.step(1.0f / 30.0f);
		g.events.clear();
		g.shots.clear();
	}
	std::printf("economy build+demolish cycle  : %8.3f ms (avg of %d, 2 substeps each)\n", ms_since(t0) / creps, creps);
	// BENCH_FRIENDLY_BEGIN (survivor distance field, rebuilt on structure changes only)
	const int freps = 200;
	const uint32_t r0 = g.friendly_rebuilds;
	t0 = Clock::now();
	for (int i = 0; i < freps; ++i) {
		++g.structures_version; // pretend the layout changed
		g.friendly_field();
	}
	const FlowField &ff = g.friendly_field();
	std::printf("economy friendly field rebuild: %8.3f ms (avg of %u, %dx%d cells)\n", ms_since(t0) / freps,
			g.friendly_rebuilds - r0, ff.width(), ff.height());
	// BENCH_FRIENDLY_END
}

} // namespace

int main(int argc, char **argv) {
	const float seconds = argc > 1 ? static_cast<float>(std::atof(argv[1])) : 60.0f;
	std::printf("Dead Perimeter core benchmark (%.0f s sim per scenario, 30 Hz substeps)\n", seconds);
	bench_flow();
	const int nodes[3] = { 300, 1000, 3000 };
	for (int n : nodes) {
		bench_power(n);
	}
	const int counts[3] = { 500, 2000, 5000 };
	for (int n : counts) {
		bench_steps(n, seconds);
	}
	bench_economy(0, seconds);
	bench_economy(2000, seconds);
	return 0;
}
