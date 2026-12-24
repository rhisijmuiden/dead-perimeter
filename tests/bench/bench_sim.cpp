// Core simulation benchmark (not a unit test). Build + run:
//   scons core_bench && ./build/tests/core_bench [seconds]
// Scenarios:
//   - flow-field rebuild on the full map with a walled base;
//   - sim step time with 500 / 2,000 / 5,000 zombies attacking a walled base with 6 MG nests.
//     The horde is topped up every step so the count stays at N while the MGs kill, and the
//     base is "repaired" (structure HP back to max once it drops below 30 %) so the siege lasts
//     the whole run and the numbers do not depend on balance tuning (game over, wall HP, DPS).
//   - power network computation with 300 / 1,000 / 3,000 nodes on a pole grid.
//   - economy: a bigger walled base by day with 40 survivors, 30 economy buildings (4 windmills,
//     3 batteries, fields, farmhouses, pumps, tents, storage) and 2,000 walkers attacking it;
//     plus the cost of a job re-assignment and of a build/demolish cycle (structure change:
//     flow field + power + jobs + survivor paths).
//   - research + upgrades (step 3b): the economy base with two staffed research tents and the whole
//     wall ring ordered for an upgrade (cells pre-worked so they finish every few substeps); plus
//     upgrade_section over a 256-cell run and research_tree()/active_research() (UI queries).
//   - HQ and logistics (step 3c): mass kills (an artillery-style wipe of 500 walkers in one substep,
//     repeated, so the body/decal ring buffers stay full), preview_upgrade_loop over a 4096-cell
//     wall block, and the supply landing-zone search (worst case: no free 3x3 within range).
//   - defence (step 3d): 6 rifle squads manning a tier 7 ring plus 4 CIWS against 3,000 walkers.
//   - detection (step 3e): the 6-MG base with fog of war, 6 motion sensors (4 on the wall), 2 drone
//     stations (auto-investigate), 2 radar towers, 300 mines outside the ring and an aerostat, vs
//     5,000 walkers topped up every step (`core_bench 60 detect` runs only this one).
//   - vehicles (step 3f): the detection base plus a garage on a path, 8 vehicles (2 of each kind)
//     sortieing round the ring again and again, vs 5,000 walkers (`core_bench 60 vehicles`); then the
//     routing worst cases: a long route, a walled pocket, and a wall cutting all 8 routes at once.
//   - air support: the minefield siege plus 7 roaming hordes and a decoy (`core_bench 60 air`).
//   - smoke: the 6-MG base at night vs 5,000 walkers with ~24 clouds round the ring, against the same run
//     without smoke, plus the raw depth-query cost (`core_bench 60 smoke`).
//   - trenches: the 6-MG base with a trench ring outside the wall vs 5,000 walkers (`core_bench 60 trench`
//     runs it next to the plain 5,000 step scenario).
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
	std::printf("flow rebuild %dx%d        : %8.3f ms (avg of %d)\n", MAP_W, MAP_H, ms_since(t0) / reps, reps);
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

// Trenches: the 6-MG base with a 1-cell trench ring 4 cells outside the wall (gate lane left open), vs
// n walkers topped up every step. Walkers fall in, fill the cells, climb out over the bridged ones.
void bench_trench(int n, float seconds) {
	Game g;
	g.new_game(42);
	build_base(g);
	const CellPos cp = g.command_post_cell();
	const int r = 16;
	int dug = 0;
	for (int k = -r; k <= r + 1; k += TRENCH_RECT_MAX) {
		const int e = std::min(r + 1, k + TRENCH_RECT_MAX - 1);
		dug += g.debug_dig_trench({ cp.x + k, cp.y - r }, { cp.x + e, cp.y - r });
		dug += g.debug_dig_trench({ cp.x + k, cp.y + r + 1 }, { cp.x + e, cp.y + r + 1 });
		dug += g.debug_dig_trench({ cp.x - r, cp.y + k }, { cp.x - r, cp.y + e });
		dug += g.debug_dig_trench({ cp.x + r + 1, cp.y + k }, { cp.x + r + 1, cp.y + e });
	}
	g.skip_to_night();
	g.step(1.0f / 30.0f);
	Rng rng(n * 7919u + 3u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	const int kills0 = g.zombies_killed;
	int max_trapped = 0;
	for (int s = 0; s < steps; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		g.events.clear();
		g.shots.clear();
		max_trapped = std::max(max_trapped, g.trench_trapped());
		if (g.game_over) {
			break;
		}
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
	}
	int bridged = 0;
	for (const int c : g.trench_cells()) {
		bridged += g.trench_bridged(c) ? 1 : 0;
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("trench ring %d cells %5d zom : mean %7.3f  p95 %7.3f  max %7.3f ms | kills %d, trapped max %d, bridged %d\n",
			dug, n, sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0),
			g.zombies_killed - kills0, max_trapped, bridged);
}

// 30 economy buildings on a 4-cell lattice inside a 37x37 wall ring (1-cell lanes between them),
// a gate, a generator and six MG nests; 40 survivors.
void build_economy_base(Game &g) {
	g.materials = 1000000;
	g.complete_research_now("battery_banks"); // step 3b: batteries and water pumps are locked at the start
	g.complete_research_now("groundwater_pumps");
	g.complete_research_now("self_sufficiency"); // step 3c: fields and farmhouses are locked at the start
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

// BENCH_RESEARCH_BEGIN (step 3b)
void bench_research(float seconds) {
	Game g;
	g.new_game(42);
	build_economy_base(g);
	g.complete_research_now("wall_t7");
	const CellPos cp = g.command_post_cell();
	for (int k = 0; k < 2; ++k) {
		bool ok = false;
		for (int dy = -8; dy <= 8 && !ok; ++dy) {
			for (int dx = -8; dx <= 8 && !ok; ++dx) {
				ok = g.place("research_tent", { cp.x + dx * 2 + 1, cp.y + dy * 2 + 1 }, 0);
			}
		}
	}
	while (g.survivors.size() < 46) {
		g.add_survivor();
	}
	g.ensure_jobs();
	g.rp = 1.0e6f;
	for (const char *id : { "mg_drill", "large_storage", "battery_banks", "irrigation", "fast_traverse", "searchlight_optics" }) {
		g.queue_research(id);
	}
	const int r = 18;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	int ordered = g.upgrade_walls({ x0, y0 }, { x1, y0 }, 7) + g.upgrade_walls({ x1, y0 }, { x1, y1 }, 7) +
			g.upgrade_walls({ x1, y1 }, { x0, y1 }, 7) + g.upgrade_walls({ x0, y1 }, { x0, y0 }, 7);
	for (Structure &s : g.structures) {
		if (s.upgrade_to > 0) {
			s.upgrade_min = UPGRADE_MIN_PER_TIER * static_cast<float>(s.upgrade_to) - 1.0f; // ~0.6 s of work left
		}
	}
	g.clock.minutes = 9.0f * 60.0f;
	const int steps = static_cast<int>(seconds * 30.0f);
	const uint32_t sv0 = g.structures_version, fr0 = g.friendly_rebuilds, flow0 = g.flow_rebuilds;
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	for (int s = 0; s < steps; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		g.events.clear();
		g.shots.clear();
		g.horde.clear();
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("research+upgrade step %2zu surv : mean %7.3f  p95 %7.3f  max %7.3f ms | %d researchers, upgrades "
				"done %d of %d, structures_version +%u, friendly rebuilds %u, flow rebuilds %u\n",
			g.survivors.size(), sum / static_cast<double>(times.size()), percentile(times, 0.95), percentile(times, 1.0),
			g.researchers(), ordered - g.upgrading(), ordered, g.structures_version - sv0, g.friendly_rebuilds - fr0,
			g.flow_rebuilds - flow0);

	// UI queries (get_research_tree / get_state every frame while the panel is open).
	const int qreps = 20000;
	size_t sink = 0;
	Clock::time_point t0 = Clock::now();
	for (int i = 0; i < qreps; ++i) {
		sink += g.research_tree().size() + g.active_research().size();
	}
	std::printf("research_tree+active_research : %8.4f ms (avg of %d, %zu structures)\n", ms_since(t0) / qreps, qreps,
			g.structures.size() + sink % 1);

	// upgrade_section preview over a long connected run (capped at 256 cells).
	Game h;
	h.new_game(7);
	h.materials = 1000000;
	const CellPos hc = h.command_post_cell();
	// A solid 24x24 block of tier-1 walls north of the command post (8-neighbour BFS worst case).
	int built = 0;
	for (int y = hc.y - 40; y < hc.y - 16; ++y) {
		for (int x = hc.x - 12; x < hc.x + 12; ++x) {
			built += h.build_wall_line({ x, y }, { x, y }, 1);
		}
	}
	const int sreps = 2000;
	size_t cells = 0;
	t0 = Clock::now();
	for (int i = 0; i < sreps; ++i) {
		cells += h.preview_upgrade_section({ hc.x, hc.y - 28 }, 2).cells.size();
	}
	std::printf("preview_upgrade_section       : %8.4f ms (avg of %d, %zu cells, %d walls built)\n", ms_since(t0) / sreps,
			sreps, cells / static_cast<size_t>(sreps), built);
}
// BENCH_RESEARCH_END

// BENCH_HQ_BEGIN (step 3c)
// Make a rect plain grass without trees (bench layouts must not depend on the seed's terrain);
// cells under a structure are left alone.
void grass(Game &g, int x0, int y0, int x1, int y1) {
	for (int y = std::max(0, y0); y <= std::min(g.terrain.h - 1, y1); ++y) {
		for (int x = std::max(0, x0); x <= std::min(g.terrain.w - 1, x1); ++x) {
			if (g.structure_at({ x, y })) {
				continue;
			}
			g.terrain.clear_trees(x, y);
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Grass;
		}
	}
	++g.trees_version;
	++g.structures_version;
}

void bench_hq(float seconds) {
	// Mass kills: 500 walkers spawned around the post and all killed in one go every second; the
	// substep that turns them into bodies is the one measured (plus the steady state in between).
	Game g;
	g.new_game(42);
	g.clock.minutes = 9.0f * 60.0f;
	Rng rng(4242u);
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> wipe, other;
	for (int s = 0; s < steps; ++s) {
		const bool kill_now = s % 30 == 0;
		if (kill_now) {
			spawn_ring(g, rng, 500);
			for (size_t i = 0; i < g.horde.capacity(); ++i) {
				if (g.horde.alive[i]) {
					g.horde.kill(static_cast<int>(i));
				}
			}
		}
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		(kill_now ? wipe : other).push_back(ms_since(t0));
		g.events.clear();
		g.shots.clear();
	}
	double ws = 0.0, os = 0.0;
	for (double t : wipe) {
		ws += t;
	}
	for (double t : other) {
		os += t;
	}
	std::printf("mass kill 500 (wipe substep)  : mean %7.3f  max %7.3f ms | other substeps mean %7.3f ms | bodies %d, "
				"decals %d\n",
			ws / static_cast<double>(wipe.size()), percentile(wipe, 1.0), os / static_cast<double>(other.size()),
			g.body_count(), g.decal_count());
	const int creps = 20000;
	int sink = 0;
	Clock::time_point t0 = Clock::now();
	for (int i = 0; i < creps; ++i) {
		sink += g.body_count() + g.decal_count();
	}
	std::printf("body_count+decal_count        : %8.5f ms (avg of %d, %d)\n", ms_since(t0) / creps, creps, sink / creps);

	// Whole-wall upgrade preview over a 64x64 block of tier-1 walls (4096 cells, the cap).
	Game h;
	h.new_game(7);
	h.materials = 100000000;
	h.complete_research_now("wall_t7");
	const CellPos hc = h.command_post_cell();
	int built = 0;
	const int bx = std::max(1, std::min(h.terrain.w - 66, hc.x - 32)), by = hc.y - 70 >= 1 ? hc.y - 70 : hc.y + 8;
	grass(h, bx, by, bx + 63, by + 63);
	for (int y = by; y < by + 64; ++y) {
		built += h.build_wall_line({ bx, y }, { bx + 63, y }, 1);
	}
	// Best of 10 batches (the number is small and the machine may be busy).
	const int lreps = 200;
	size_t cells = 0;
	double best = 1e9;
	for (int b = 0; b < 10; ++b) {
		t0 = Clock::now();
		for (int i = 0; i < lreps; ++i) {
			cells += h.preview_upgrade_loop({ bx + 10, by + 10 }, 7).cells.size();
		}
		best = std::min(best, ms_since(t0) / lreps);
	}
	std::printf("preview_upgrade_loop          : %8.4f ms (best of 10 x %d, %zu cells, %d walls built)\n", best, lreps,
			cells / static_cast<size_t>(10 * lreps), built);

	// Landing zone search, worst case: every cell within range blocked by a wall, so nothing is found.
	Game z;
	z.new_game(9);
	z.materials = 100000000;
	const CellPos zc = z.command_post_cell();
	grass(z, zc.x - 22, zc.y - 22, zc.x + 23, zc.y + 23);
	for (int y = zc.y - 22; y <= zc.y + 23; ++y) {
		z.build_wall_line({ zc.x - 22, y }, { zc.x + 23, y }, 1);
	}
	const int zreps = 500;
	bool crate = false;
	t0 = Clock::now();
	for (int i = 0; i < zreps; ++i) {
		++z.structures_version;
		z.supply_landing(nullptr, &crate);
	}
	std::printf("supply_landing (none in range): %8.4f ms (avg of %d, crate %d)\n", ms_since(t0) / zreps, zreps, crate ? 1 : 0);
	// Typical: open ground next to the post.
	Game o;
	o.new_game(9);
	t0 = Clock::now();
	for (int i = 0; i < zreps; ++i) {
		++o.structures_version;
		o.supply_landing(nullptr, &crate);
	}
	std::printf("supply_landing (open ground)  : %8.4f ms (avg of %d, crate %d)\n", ms_since(t0) / zreps, zreps, crate ? 1 : 0);
}
// BENCH_HQ_END

// BENCH_DEFENCE_BEGIN (step 3d)
// 6 rifle squads manning a tier 7 wall ring (26x26) and 4 CIWS on the wall (one per side, powered by
// two generators over a pole cross) against 3,000 walkers topped up every step; walls are "repaired"
// like bench_steps so the siege lasts the whole run. The big variant: 5,000 walkers, 6 CIWS (a third
// generator) and 8 squads (the 6 on the wall plus 2 rifle squads guarding inside the ring on the
// ground, so their line of sight runs through the tier 7 wall).
void bench_defence(float seconds, int n = 3000, int n_squads = 6, int n_ciws = 4) {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	grass(g, cp.x - 30, cp.y - 30, cp.x + 30, cp.y + 30);
	g.rebuild_flow();
	g.complete_research_now("wall_t7");
	g.complete_research_now("ciws");
	g.set_auto_repair(false);
	g.materials = 1000000;
	const int r = 12;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	g.build_wall_line({ x0, y0 }, { x1, y0 }, 7);
	g.build_wall_line({ x1, y0 }, { x1, y1 }, 7);
	g.build_wall_line({ x1, y1 }, { x0, y1 }, 7);
	g.build_wall_line({ x0, y1 }, { x0, y0 }, 7);
	int placed = 0, wanted = 0;
	auto put = [&](const char *kind, int x, int y) {
		++wanted;
		placed += g.place(kind, { x, y }, 0) ? 1 : 0;
	};
	put("generator", cp.x + 3, cp.y + 3);
	put("generator", cp.x - 2, cp.y + 3);
	if (n_ciws > 4) {
		put("generator", cp.x + 3, cp.y - 4);
	}
	put("pole", cp.x, cp.y - 2); // links the north arm (the arms are 14 m apart diagonally)
	for (int d : { 5, 10 }) {
		put("pole", cp.x + d, cp.y);
		put("pole", cp.x - d, cp.y);
		put("pole", cp.x, cp.y + d);
		put("pole", cp.x, cp.y - d);
	}
	put("ciws", x0, cp.y);
	put("ciws", x1, cp.y);
	put("ciws", cp.x, y0);
	put("ciws", cp.x, y1);
	if (n_ciws > 4) {
		put("pole", cp.x - 10, cp.y - 5);
		put("pole", cp.x + 10, cp.y + 5);
		put("ciws", x0, cp.y - 6);
		put("ciws", x1, cp.y + 6);
	}
	g.ammo = 100000000;
	g.fuel = 100000.0f;
	// Six squads: north and south sides in halves, east and west whole.
	const CellPos from[6] = { { x0 + 1, y0 }, { cp.x + 1, y0 }, { x0 + 1, y1 }, { cp.x + 1, y1 }, { x1, y0 + 1 }, { x0, y0 + 1 } };
	const CellPos to[6] = { { cp.x - 1, y0 }, { x1 - 1, y0 }, { cp.x - 1, y1 }, { x1 - 1, y1 }, { x1, y1 - 1 }, { x0, y1 - 1 } };
	int ordered = 0;
	for (int i = 0; i < 6; ++i) {
		const Vec2 c = cell_center((from[i].x + to[i].x) / 2, (from[i].y + to[i].y) / 2);
		const Vec2 in = cell_center(cp.x, cp.y);
		const float k = 3.0f * CELL / std::max(1.0f, std::sqrt((in.x - c.x) * (in.x - c.x) + (in.y - c.y) * (in.y - c.y)));
		const int id = g.debug_spawn_squad(SquadKind::Rifle, c.x + (in.x - c.x) * k, c.y + (in.y - c.y) * k);
		ordered += g.order_squad(id, "man_wall", from[i], to[i]) ? 1 : 0;
	}
	for (int i = 6; i < n_squads; ++i) { // guards on the ground inside the ring
		const CellPos at{ i % 2 ? cp.x - 7 : cp.x + 7, cp.y + (i % 2 ? 6 : -6) };
		const Vec2 c = cell_center(at.x, at.y);
		const int id = g.debug_spawn_squad(SquadKind::Rifle, c.x, c.y);
		ordered += g.order_squad(id, "guard", at, at) ? 1 : 0;
	}
	for (int s = 0; s < 30 * 40; ++s) { // by day: everyone climbs onto the wall
		g.step(1.0f / 30.0f);
		g.horde.clear();
	}
	int on_wall = 0;
	for (const Squad &q : g.squads()) {
		for (const Soldier &so : q.soldiers) {
			on_wall += so.on_cell >= 0 ? 1 : 0;
		}
	}
	g.skip_to_night();
	g.step(1.0f / 30.0f);
	g.events.clear();
	Rng rng(3003u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	const int kills0 = g.zombies_killed;
	const int ammo0 = g.ammo;
	int shots = 0;
	for (int s = 0; s < steps && !g.game_over; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		g.events.clear();
		shots += static_cast<int>(g.shots.size());
		g.shots.clear();
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("defence %d squads + %d CIWS %4d : mean %7.3f  p95 %7.3f  max %7.3f ms | kills %d, rounds %d, soldiers %d "
				"(%d on the wall at dusk, %d/%d ordered), structures placed %d/%d\n",
			n_squads, n_ciws, n, sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0),
			g.zombies_killed - kills0, ammo0 - g.ammo, g.soldier_count(), on_wall, ordered, n_squads, placed, wanted);
	(void)shots;
	int powered = 0, overheated = 0;
	for (const Structure &st : g.structures) {
		powered += st.kind == Kind::Ciws && st.powered ? 1 : 0;
		overheated += st.kind == Kind::Ciws && st.ciws.overheated ? 1 : 0;
	}
	std::printf("  (CIWS powered %d/%d, overheated at the end %d)\n", powered, n_ciws, overheated);
}
// BENCH_DEFENCE_END

// BENCH_DETECT_BEGIN (step 3e)
void bench_detect(float seconds, int n = 5000) {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	grass(g, cp.x - 40, cp.y - 40, cp.x + 40, cp.y + 40);
	g.rebuild_flow();
	build_base(g);
	g.complete_research_now("aerostat");
	g.complete_research_now("drones");
	g.complete_research_now("minefields");
	g.complete_research_now("radar_range");
	g.set_auto_repair(false);
	const int r = 12;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	int placed = 0, wanted = 0;
	auto put = [&](const char *kind, int x, int y) {
		++wanted;
		placed += g.place(kind, { x, y }, 0) ? 1 : 0;
	};
	put("motion_sensor", x0, cp.y + 4); // on the wall
	put("motion_sensor", x1, cp.y - 4);
	put("motion_sensor", cp.x + 4, y0);
	put("motion_sensor", cp.x - 4, y1);
	put("motion_sensor", cp.x - 20, cp.y - 20); // out in the field
	put("motion_sensor", cp.x + 20, cp.y + 20);
	put("drone_station", cp.x + 5, cp.y + 7);
	put("drone_station", cp.x - 7, cp.y + 7);
	put("radar_tower", cp.x + 7, cp.y - 9);
	put("radar_tower", cp.x - 9, cp.y - 9);
	put("pole", cp.x + 8, cp.y + 2);
	put("pole", cp.x - 8, cp.y + 2);
	put("pole", cp.x + 2, cp.y + 8);
	put("pole", cp.x - 2, cp.y - 8);
	put("generator", cp.x + 3, cp.y + 3);
	int mines = 0;
	mines += g.place_mines({ x0 - 12, y0 - 2 }, { x0 - 3, y0 + 9 }); // 10 x 12
	mines += g.place_mines({ x1 + 3, y1 - 9 }, { x1 + 12, y1 + 2 });
	mines += g.place_mines({ x0, y1 + 3 }, { x0 + 9, y1 + 10 }); // 10 x 8
	g.debug_spawn_aerostat(cell_center(cp.x, cp.y).x, cell_center(cp.x, cp.y).y);
	g.move_aerostat(cell_center(cp.x, cp.y).x + 60.0f, cell_center(cp.x, cp.y).y);
	g.ammo = 100000000;
	g.fuel = 100000.0f;
	for (int s = 0; s < 30 * 20; ++s) { // the aerostat inflates and rises
		g.step(1.0f / 30.0f);
	}
	g.events.clear();
	Rng rng(5005u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	int alerts = 0, blasts = 0, reports = 0;
	for (int s = 0; s < steps && !g.game_over; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		for (const GameEvent &e : g.events) {
			alerts += e.type == GameEvent::SensorAlert ? 1 : 0;
			blasts += e.type == GameEvent::MineBlast ? 1 : 0;
			reports += e.type == GameEvent::DroneReport ? 1 : 0;
		}
		g.events.clear();
		g.shots.clear();
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("detect fog+6 sensors+2 drones+2 radars+%d mines+aerostat %d : mean %7.3f  p95 %7.3f  max %7.3f ms | seen %d, "
				"contacts %zu, alerts %d, blasts %d, drone reports %d, armed left %d, placed %d/%d\n",
			mines, n, sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0), g.seen_walkers(),
			g.contacts().size(), alerts, blasts, reports, g.mines_armed(), placed, wanted);
	// Visibility rebuild alone (runs every 0.25 s).
	const int reps = 200;
	const Clock::time_point t0 = Clock::now();
	for (int i = 0; i < reps; ++i) {
		g.rebuild_visibility();
	}
	std::printf("  rebuild_visibility            : %8.4f ms (avg of %d, %zu structures)\n", ms_since(t0) / reps, reps, g.structures.size());
}
// BENCH_DETECT_END

// BENCH_VEHICLES_BEGIN (step 3f)
void bench_vehicles(float seconds, int n = 5000) {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	grass(g, cp.x - 60, cp.y - 60, cp.x + 60, cp.y + 60);
	g.rebuild_flow();
	build_base(g);
	g.complete_research_now("drones");
	g.complete_research_now("minefields");
	g.complete_research_now("radar_range");
	g.complete_research_now("heavy_armour");
	g.set_auto_repair(false);
	const int r = 12;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	int placed = 0, wanted = 0;
	auto put = [&](const char *kind, int x, int y) {
		++wanted;
		placed += g.place(kind, { x, y }, 0) ? 1 : 0;
	};
	put("motion_sensor", x0, cp.y + 4);
	put("motion_sensor", x1, cp.y - 4);
	put("motion_sensor", cp.x - 20, cp.y - 20);
	put("drone_station", cp.x - 7, cp.y + 7);
	put("radar_tower", cp.x - 9, cp.y - 9);
	put("pole", cp.x + 8, cp.y + 2);
	put("pole", cp.x - 8, cp.y + 2);
	g.place_road({ cp.x + 2, y0 + 1 }, { cp.x + 10, y0 + 1 }, "path");
	put("garage", cp.x + 3, y0 + 3);
	put("vehicle_gate", cp.x + 6, y0); // playtest: the APCs and tanks are too wide for the gate
	int mines = 0;
	mines += g.place_mines({ x0 - 12, y1 - 9 }, { x0 - 3, y1 + 2 });
	mines += g.place_mines({ x1 + 3, y1 - 9 }, { x1 + 12, y1 + 2 });
	g.set_fog_of_war(true);
	g.ammo = 100000000;
	g.fuel = 100000.0f;
	// 8 vehicles outside the gate, 2 of each kind; sorties to points round the ring (NOVEH=1 in the
	// environment: none, for the baseline of the same layout).
	std::vector<int> ids;
	for (int i = 0; i < (std::getenv("NOVEH") ? 0 : 8); ++i) {
		const Vec2 p = cell_center(cp.x - 8 + i * 2, y0 - 6);
		ids.push_back(g.debug_spawn_vehicle(static_cast<VehicleKind>(i % 4), p.x, p.y));
	}
	const Vec2 c = cell_center(cp.x, cp.y);
	int orders = 0, accepted = 0;
	double order_ms = 0.0;
	auto sortie = [&](int k) {
		const float a = static_cast<float>(k) * 2.0f * PI / 8.0f + 0.3f * static_cast<float>(orders % 3);
		const Vec2 t{ c.x + std::cos(a) * 55.0f, c.y + std::sin(a) * 55.0f };
		const Clock::time_point t0 = Clock::now();
		accepted += g.order_vehicle(ids[static_cast<size_t>(k)], "sortie", t, {}) ? 1 : 0;
		order_ms += ms_since(t0);
		++orders;
	};
	for (int k = 0; k < static_cast<int>(ids.size()); ++k) {
		sortie(k);
	}
	g.events.clear();
	Rng rng(6006u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	int lost = 0, shots = 0;
	for (int s = 0; s < steps && !g.game_over; ++s) {
		const Clock::time_point t0 = Clock::now();
		const uint32_t runs0 = g.astar_runs();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		if (std::getenv("VEHDBG") && (times.back() > 3.0 || g.astar_runs() != runs0)) {
			std::printf("  step %d: %.3f ms, A* %u\n", s, times.back(), g.astar_runs() - runs0);
		}
		for (const GameEvent &e : g.events) {
			lost += e.type == GameEvent::VehicleLost ? 1 : 0;
		}
		for (const ShotEvent &sh : g.shots) {
			shots += sh.source == ShotEvent::Vehicle ? 1 : 0;
		}
		g.events.clear();
		g.shots.clear();
		spawn_ring(g, rng, n - g.horde.alive_count);
		repair(g);
		for (size_t k = 0; k < ids.size(); ++k) {
			Vehicle *v = g.vehicle_mut(ids[k]);
			if (!v) {
				continue;
			}
			if (v->alive() && v->hp < 0.5f * v->hp_max) {
				v->hp = v->hp_max; // keep all 8 in the fight
			}
			if (v->alive() && v->order == VehOrder::Return && s % 90 == static_cast<int>(k)) {
				sortie(static_cast<int>(k)); // back out again
			}
		}
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	int alive = 0;
	for (const Vehicle &v : g.vehicles()) {
		alive += v.alive() ? 1 : 0;
	}
	std::printf("vehicles fog+defences+%d mines+8 vehicles sortieing %d : mean %7.3f  p95 %7.3f  max %7.3f ms | vehicle shots %d, lost %d, "
				"alive %d, kills %d, placed %d/%d\n",
			mines, n, sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0), shots, lost, alive,
			g.zombies_killed, placed, wanted);
	std::printf("  order_vehicle (A*)            : %8.4f ms (avg of %d orders, %d accepted)\n", order_ms / std::max(1, orders), orders, accepted);
	if (ids.empty() || g.game_over) {
		return;
	}
	// Routing worst cases: a long route across the map, and a goal that cannot be reached (a walled
	// pocket: the search used to flood every reachable cell), then a re-plan storm: all 8 vehicles on
	// long move orders and a wall line laid across their routes in one step.
	std::vector<int32_t> route;
	const int W = g.terrain.w, H = g.terrain.h;
	const int pocket_x = 12, pocket_y = 12;
	for (int y = pocket_y - 2; y <= pocket_y + 2; ++y) {
		for (int x = pocket_x - 2; x <= pocket_x + 2; ++x) {
			if (std::abs(x - pocket_x) == 2 || std::abs(y - pocket_y) == 2) {
				g.place("wall", { x, y }, 0);
			}
		}
	}
	g.veh_route(c.x, c.y, (H - 7) * W + (W - 7), -1, route); // warm the grid caches (they follow structure changes)
	Clock::time_point t0 = Clock::now();
	const bool far_ok = g.veh_route(c.x, c.y, (H - 6) * W + (W - 6), -1, route);
	const double far_ms = ms_since(t0);
	t0 = Clock::now();
	const bool pocket_ok = g.veh_route(c.x, c.y, pocket_y * W + pocket_x, -1, route);
	const double pocket_ms = ms_since(t0);
	std::printf("  A* long route / walled pocket : %8.4f ms (%s) / %8.4f ms (%s)\n", far_ms, far_ok ? "found" : "none", pocket_ms,
			pocket_ok ? "found" : "none");
	g.horde.clear();
	for (size_t k = 0; k < ids.size(); ++k) {
		const Vec2 t = cell_center(W - 20 - static_cast<int>(k) * 3, H - 20);
		g.order_vehicle(ids[k], "move", t, {});
	}
	for (int s = 0; s < 60; ++s) {
		g.step(1.0f / 30.0f);
	}
	double storm_max = 0.0;
	uint32_t storm_runs = 0, storm_peak = 0;
	const CellPos wall_at{ cp.x + 30, cp.y };
	for (int y = cp.y - 40; y <= std::min(H - 2, cp.y + 100); ++y) {
		g.place("wall", { wall_at.x + (y - cp.y) / 2, y }, 0);
	}
	{
		// The grid caches rebuild on the first search after a structure change: time that part alone.
		const int sc = cp.y * W + cp.x + 40;
		t0 = Clock::now();
		g.veh_route(cell_center(cp.x + 40, cp.y).x, cell_center(cp.x + 40, cp.y).y, sc + 2, -1, route);
		std::printf("  grid rebuild + short search   : %8.4f ms\n", ms_since(t0));
	}
	for (int s = 0; s < 30; ++s) {
		const uint32_t r0 = g.astar_runs();
		t0 = Clock::now();
		g.step(1.0f / 30.0f);
		storm_max = std::max(storm_max, ms_since(t0));
		if (std::getenv("VEHDBG")) {
			std::printf("  storm step %d: %.3f ms, A* %u\n", s, ms_since(t0), g.astar_runs() - r0);
		}
		storm_runs += g.astar_runs() - r0;
		storm_peak = std::max(storm_peak, g.astar_runs() - r0);
	}
	std::printf("  re-plan storm (8 vehicles)    : max step %7.3f ms, %u searches, at most %u in one step\n", storm_max, storm_runs, storm_peak);
}
// BENCH_VEHICLES_END

// BENCH_AIR_BEGIN (air support): the minefield siege of the detect scenario (mine blasts are many
// attractors) plus 7 roaming hordes of 200 crossing the map and a decoy 150 m out. Measures the roam
// release check (loud_near) with lure points among the attractors.
void bench_air(float seconds, int n = 3000) {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	grass(g, cp.x - 40, cp.y - 40, cp.x + 80, cp.y + 40);
	g.rebuild_flow();
	build_base(g);
	g.complete_research_now("minefields");
	g.complete_research_now("heli_payload");
	g.set_auto_repair(false);
	const int r = 12;
	const int x0 = cp.x - r, x1 = cp.x + r + 1, y0 = cp.y - r, y1 = cp.y + r + 1;
	int mines = 0;
	mines += g.place_mines({ x0 - 12, y0 - 2 }, { x0 - 3, y0 + 9 });
	mines += g.place_mines({ x1 + 3, y1 - 9 }, { x1 + 12, y1 + 2 });
	mines += g.place_mines({ x0, y1 + 3 }, { x0 + 9, y1 + 10 });
	for (int k = 0; k < 7; ++k) {
		g.debug_spawn_roaming(200);
	}
	g.cp = 1000.0f;
	const Vec2 c = cell_center(cp.x, cp.y);
	const bool ordered = g.air_support("lure_drop", c.x + 150.0f, c.y);
	Rng rng(7007u);
	spawn_ring(g, rng, std::max(0, n - g.horde.alive_count + g.roaming_walkers()));
	const int steps = static_cast<int>(seconds * 30.0f);
	std::vector<double> times;
	times.reserve(static_cast<size_t>(steps));
	int max_attr = 0, max_members = 0;
	for (int s = 0; s < steps && !g.game_over; ++s) {
		const Clock::time_point t0 = Clock::now();
		g.step(1.0f / 30.0f);
		times.push_back(ms_since(t0));
		max_attr = std::max(max_attr, g.attractor_count());
		for (const Lure &l : g.lures()) {
			max_members = std::max(max_members, l.members);
		}
		g.events.clear();
		g.shots.clear();
		spawn_ring(g, rng, n - (g.horde.alive_count - g.roaming_walkers()));
		repair(g);
	}
	double sum = 0.0;
	for (double t : times) {
		sum += t;
	}
	std::printf("air 7 roam hordes+decoy+%d mines %d : mean %7.3f  p95 %7.3f  max %7.3f ms | roaming %d, attractors max %d, "
				"decoy %s, lure members max %d\n",
			mines, n, sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0),
			g.roaming_walkers(), max_attr, ordered ? "ordered" : "REFUSED", max_members);
}
// BENCH_AIR_END

} // namespace
// Smoke in the simulation: the 6-MG base at night vs n walkers, with ~24 dense and thin clouds kept up
// round the ring (between the MGs and the walkers, where the lit MGs draw them) the whole run, against
// the same run without smoke. Reports the mean step both ways and the smoke ray queries per step.
void bench_smoke(int n, float seconds) {
	for (int pass = 0; pass < 2; ++pass) {
		const bool smoke = pass == 1;
		Game g;
		g.new_game(42);
		build_base(g);
		g.skip_to_night();
		g.step(1.0f / 30.0f);
		Rng rng(n * 7919u + 1u);
		spawn_ring(g, rng, std::max(0, n - g.horde.alive_count));
		const Vec2 c = cell_center(g.command_post_cell().x, g.command_post_cell().y);
		const int steps = static_cast<int>(seconds * 30.0f);
		std::vector<double> times;
		times.reserve(static_cast<size_t>(steps));
		uint64_t queries = 0;
		int clouds_max = 0;
		for (int s = 0; s < steps; ++s) {
			if (smoke && s % 30 == 0) { // one new cloud a second, 24 s life: ~24 up at once
				const float a = 0.7f * static_cast<float>(s / 30), rr = 30.0f + 10.0f * static_cast<float>((s / 30) % 3);
				g.debug_smoke(c.x + std::cos(a) * rr, c.y + std::sin(a) * rr, 5.0f + static_cast<float>((s / 30) % 4), (s / 30) % 2 ? 1.3f : 0.6f, 24.0f);
			}
			const_cast<SmokeField &>(g.smoke()).reset_stats();
			const Clock::time_point t0 = Clock::now();
			g.step(1.0f / 30.0f);
			times.push_back(ms_since(t0));
			queries += g.smoke().queries();
			clouds_max = std::max(clouds_max, g.smoke().count());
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
		std::printf("smoke %s %5d zombies    : mean %7.3f  p95 %7.3f  max %7.3f ms | clouds max %d, smoke rays/step %.0f\n", smoke ? "on " : "off", n,
				sum / static_cast<double>(std::max<size_t>(1, times.size())), percentile(times, 0.95), percentile(times, 1.0), clouds_max,
				static_cast<double>(queries) / static_cast<double>(std::max<size_t>(1, times.size())));
	}
	// Raw lookup cost: random 40 m rays through a field of 64 clouds.
	SmokeField f;
	f.reset(768.0f, 768.0f);
	Rng r(5);
	for (int i = 0; i < SMOKE_MAX; ++i) {
		f.spawn(r.range(300.0f, 460.0f), r.range(300.0f, 460.0f), r.range(4.0f, 9.0f), r.range(0.3f, 1.5f), 60.0f, SmokeKind::Bank);
	}
	f.update(2.0f, 0.0f, 0.0f);
	const int reps = 1000000;
	float acc = 0.0f;
	const Clock::time_point t0 = Clock::now();
	for (int i = 0; i < reps; ++i) {
		const float x = r.range(300.0f, 460.0f), y = r.range(300.0f, 460.0f), a = r.range(0.0f, 6.28f);
		acc += f.depth(x, y, x + std::cos(a) * 40.0f, y + std::sin(a) * 40.0f);
	}
	std::printf("smoke ray (64 clouds, 40 m)  : %7.1f ns per depth query (checksum %.1f)\n", ms_since(t0) * 1e6 / reps, static_cast<double>(acc));
}


int main(int argc, char **argv) {
	const float seconds = argc > 1 ? static_cast<float>(std::atof(argv[1])) : 60.0f;
	std::printf("Dead Perimeter core benchmark (%.0f s sim per scenario, 30 Hz substeps)\n", seconds);
	if (argc > 2 && std::string(argv[2]) == "defence") { // only the step 3d scenarios
		bench_defence(seconds);
		bench_defence(seconds, 5000, 8, 6);
		return 0;
	}
	if (argc > 2 && std::string(argv[2]) == "detect") { // only the step 3e scenario
		bench_detect(seconds);
		return 0;
	}
	if (argc > 2 && std::string(argv[2]) == "air") { // only the air support scenario
		bench_air(seconds);
		return 0;
	}
	if (argc > 2 && std::string(argv[2]) == "trench") { // only the trench scenario (and the plain 5,000 one)
		bench_steps(5000, seconds);
		bench_trench(5000, seconds);
		return 0;
	}
	if (argc > 2 && std::string(argv[2]) == "smoke") { // only the smoke scenario
		bench_smoke(5000, seconds);
		return 0;
	}
	if (argc > 2 && std::string(argv[2]) == "vehicles") { // only the step 3f scenario
		bench_vehicles(seconds);
		return 0;
	}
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
	bench_research(seconds);
	bench_hq(seconds);
	bench_defence(seconds);
	bench_defence(seconds, 5000, 8, 6);
	bench_detect(seconds);
	bench_vehicles(seconds);
	bench_air(seconds);
	bench_trench(5000, seconds);
	bench_smoke(5000, seconds);
	return 0;
}
