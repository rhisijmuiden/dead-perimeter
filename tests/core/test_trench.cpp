#include "doctest.h"

#include <climits>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

void run(Game &g, float seconds, std::vector<GameEvent> *keep = nullptr) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f + 0.5f); ++i) {
		g.step(1.0f / 30.0f);
		if (keep) {
			keep->insert(keep->end(), g.events.begin(), g.events.end());
		}
		g.events.clear();
	}
}

// Like run(), but every walker dies each step: a night without a siege.
void run_no_dead(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f + 0.5f); ++i) {
		for (size_t k = 0; k < g.horde.capacity(); ++k) {
			if (g.horde.alive[k]) {
				g.horde.kill(static_cast<int>(k));
			}
		}
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
}

float noise_of(const Game &g, const char *kind) {
	for (const NoiseSourceInfo &s : g.noise_sources()) {
		if (std::strcmp(s.kind, kind) == 0) {
			return s.amount;
		}
	}
	return 0.0f;
}

// Nearest w x h rectangle of open ground (every cell may take a trench), at least `min_r` cells from
// the command post. Top-left returned.
CellPos find_open(const Game &g, int w, int h, int min_r = 15) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_r; r < 150; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const int x0 = cp.x + dx, y0 = cp.y + dy;
				if (x0 < 0 || y0 < 0 || x0 + w > g.terrain.w || y0 + h > g.terrain.h) {
					continue;
				}
				if (g.can_mark_trench({ x0, y0 }, { x0 + w - 1, y0 + h - 1 }).count == w * h) {
					return { x0, y0 };
				}
			}
		}
	}
	FAIL("no open rectangle on the map");
	return { -1, -1 };
}

// Marks and digs a rectangle by day (the whole crew on it), then clears the events.
void dig(Game &g, CellPos a, CellPos b) {
	const int n = g.mark_trench(a, b);
	REQUIRE(n > 0);
	for (int i = 0; i < 600 && g.trench_queued() > 0; ++i) {
		run(g, 1.0f);
	}
	REQUIRE(g.trench_queued() == 0);
}

int spawn_in(Game &g, int cell) {
	const Vec2 p = cell_center(cell % g.terrain.w, cell / g.terrain.w);
	const int z = g.horde.spawn(p.x, p.y, 1.0f, 7u);
	REQUIRE(z >= 0);
	return z;
}

int cell_of(const Game &g, int z) {
	return static_cast<int>(g.horde.y[static_cast<size_t>(z)] / CELL) * g.terrain.w + static_cast<int>(g.horde.x[static_cast<size_t>(z)] / CELL);
}

} // namespace

TEST_CASE("trench: marking counts open ground only, charges TRENCH_COST and blocks building") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.complete_research_now("minefields");
	g.materials = 5000;
	const CellPos a = find_open(g, 6, 6);
	const CellPos b{ a.x + 5, a.y + 5 };
	// Spoil five cells: forest, water, a pole, a mine, a path.
	g.terrain.cells[static_cast<size_t>(g.terrain.idx(a.x, a.y))] = Terrain::Forest;
	g.terrain.cells[static_cast<size_t>(g.terrain.idx(a.x + 1, a.y))] = Terrain::Water;
	g.invalidate_vehicle_grid();
	REQUIRE(g.place("pole", { a.x + 2, a.y }, 0));
	REQUIRE(g.place_mines({ a.x + 3, a.y }, { a.x + 3, a.y }) == 1);
	REQUIRE(g.place_road({ a.x + 4, a.y }, { a.x + 4, a.y }, "path") == 1);
	const TrenchCheck c = g.can_mark_trench(b, a); // any corner order
	CHECK(c.ok);
	CHECK(c.count == 36 - 5);
	CHECK(c.cost == 31 * TRENCH_COST);
	CHECK(c.eta > 0.0f);
	const int m0 = g.materials;
	CHECK(g.mark_trench(a, b) == 31);
	CHECK(m0 - g.materials == 31 * TRENCH_COST);
	CHECK(g.trench_queued() == 31);
	CHECK(g.trench_at(g.terrain.idx(a.x, a.y)) == 0);
	CHECK(g.trench_at(g.terrain.idx(a.x + 5, a.y + 5)) == 1);
	// Marked once: nothing left to mark.
	const TrenchCheck again = g.can_mark_trench(a, b);
	CHECK_FALSE(again.ok);
	CHECK(again.reason == "ERR_NO_OPEN_GROUND");
	CHECK(g.mark_trench(a, b) == 0);
	// Nothing goes on a marked cell: no building, wall, road or mine.
	const CellPos m{ a.x + 2, a.y + 3 };
	CHECK_FALSE(g.can_place("pole", m, 0).valid);
	CHECK_FALSE(g.cell_buildable(m));
	CHECK(g.build_wall_line(m, { m.x + 1, m.y }) == 0);
	CHECK(g.place_road(m, m, "path") == 0);
	CHECK(g.place_mines(m, m) == 0);
	// Not enough materials refuses the whole order.
	const CellPos o = find_open(g, 3, 3, 30);
	g.materials = 9 * TRENCH_COST - 1;
	const TrenchCheck poor = g.can_mark_trench(o, { o.x + 2, o.y + 2 });
	CHECK_FALSE(poor.ok);
	CHECK(poor.reason == "ERR_NO_MATERIALS");
	CHECK(g.mark_trench(o, { o.x + 2, o.y + 2 }) == 0);
	CHECK(g.materials == 9 * TRENCH_COST - 1);
}

TEST_CASE("trench: hostile rectangles, gate lanes and a lost game are refused") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const int m0 = g.materials;
	CHECK(g.can_mark_trench({ 0, 0 }, { TRENCH_RECT_MAX, 3 }).reason == "ERR_TRENCH_TOO_LARGE");
	CHECK(g.can_mark_trench({ INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }).reason == "ERR_TRENCH_TOO_LARGE");
	CHECK(g.can_mark_trench({ INT_MAX - 3, INT_MAX - 3 }, { INT_MAX, INT_MAX }).reason == "ERR_OFF_MAP");
	CHECK(g.can_mark_trench({ -20, -20 }, { -10, -10 }).reason == "ERR_OFF_MAP");
	CHECK(g.mark_trench({ -20, -20 }, { -10, -10 }) == 0);
	CHECK(g.cancel_trench({ INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }) == 0);
	CHECK(g.trench_at(-1) == 0);
	CHECK(g.trench_at(INT_MAX) == 0);
	CHECK(g.trench_fill(-3) == 0);
	CHECK(g.trench_progress(-5) == 0.0f);
	CHECK(g.materials == m0);
	// A gate keeps TRENCH_GATE_KEEP cells around it free (its way in and out).
	const CellPos w = find_open(g, 9, 9, 20);
	REQUIRE(g.build_wall_line({ w.x, w.y + 4 }, { w.x + 8, w.y + 4 }) == 9);
	REQUIRE(g.place("gate", { w.x + 4, w.y + 4 }, 0));
	CHECK_FALSE(g.trench_site_ok(g.terrain.idx(w.x + 4, w.y + 4 - TRENCH_GATE_KEEP)));
	CHECK_FALSE(g.trench_site_ok(g.terrain.idx(w.x + 4 + TRENCH_GATE_KEEP, w.y + 4 + 1)));
	CHECK(g.trench_site_ok(g.terrain.idx(w.x + 4, w.y + 4 - TRENCH_GATE_KEEP - 1)));
	// Game over.
	g.game_over = true;
	CHECK(g.can_mark_trench(w, w).reason == "ERR_GAME_OVER");
	CHECK(g.mark_trench(w, w) == 0);
}

TEST_CASE("trench: the crew digs by day only, quietly noisy, and reports when the queue is done") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_open(g, 4, 4);
	REQUIRE(g.mark_trench(a, { a.x + 3, a.y + 3 }) == 16);
	std::vector<GameEvent> evs;
	run(g, 1.0f, &evs);
	CHECK(g.trench_working() == REPAIR_CREW_SLOTS); // nothing to repair: the whole crew digs
	CHECK(noise_of(g, "trenching") == doctest::Approx(NOISE_TRENCH * REPAIR_CREW_SLOTS));
	CHECK(g.trench_progress(g.terrain.idx(a.x, a.y)) == doctest::Approx(1.0f / TRENCH_S_PER_CELL).epsilon(0.05));
	run(g, TRENCH_S_PER_CELL, &evs);
	CHECK(g.trench_queued() == 12);
	CHECK(g.trenches_dug() == 4);
	CHECK(g.trench_at(g.terrain.idx(a.x, a.y)) == 2);
	// Night: the shovels stop.
	g.skip_to_night();
	run_no_dead(g, 0.5f);
	REQUIRE(g.clock.is_night());
	const int left = g.trench_queued();
	run_no_dead(g, 3.0f * TRENCH_S_PER_CELL);
	CHECK(g.trench_queued() == left);
	CHECK(g.trench_working() == 0);
	CHECK(noise_of(g, "trenching") == 0.0f);
	// Dawn: back to work until done.
	for (int i = 0; i < 400 && g.clock.is_night(); ++i) {
		run_no_dead(g, 1.0f);
	}
	REQUIRE_FALSE(g.game_over);
	evs.clear();
	run(g, 4.0f * TRENCH_S_PER_CELL + 2.0f, &evs);
	CHECK(g.trench_queued() == 0);
	CHECK(g.trenches_dug() == 16);
	CHECK(noise_of(g, "trenching") == 0.0f);
	int done = 0;
	for (const GameEvent &e : evs) {
		done += e.type == GameEvent::TrenchDug ? 1 : 0;
	}
	CHECK(done == 1);

	// Repairs come first; with auto repair off an order brings its own crew.
	Game h;
	h.new_game(42);
	h.set_supply_line(false);
	h.set_auto_repair(false);
	const CellPos b = find_open(h, 2, 1);
	REQUIRE(h.mark_trench(b, { b.x + 1, b.y }) == 2);
	run(h, 0.5f);
	CHECK(h.trench_working() == 2);
	run(h, TRENCH_S_PER_CELL + 0.5f);
	CHECK(h.trench_queued() == 0);
	CHECK(h.trenches_dug() == 2);
}

TEST_CASE("trench: cancel refunds marked cells, fills dug ones in and frees the ground") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_open(g, 6, 2);
	const int m0 = g.materials;
	REQUIRE(g.mark_trench(a, { a.x + 5, a.y + 1 }) == 12);
	run(g, TRENCH_S_PER_CELL + 0.2f); // 4 cells dug (the first four in the queue)
	REQUIRE(g.trenches_dug() == 4);
	const int dug_cost = 4 * TRENCH_COST;
	// Cancel everything: 8 marks refunded, 4 dug cells filled in for free.
	CHECK(g.cancel_trench(a, { a.x + 5, a.y + 1 }) == 12);
	CHECK(g.trench_queued() == 0);
	CHECK(g.trenches_dug() == 0);
	CHECK(m0 - g.materials == dug_cost);
	for (int y = a.y; y <= a.y + 1; ++y) {
		for (int x = a.x; x <= a.x + 5; ++x) {
			CHECK(g.trench_at(g.terrain.idx(x, y)) == 0);
			CHECK(g.cell_buildable({ x, y }));
		}
	}
	CHECK(g.cancel_trench(a, { a.x + 5, a.y + 1 }) == 0);
	CHECK(m0 - g.materials == dug_cost);
	// A new game forgets everything.
	REQUIRE(g.mark_trench(a, a) == 1);
	g.new_game(43);
	CHECK(g.trench_queued() == 0);
	CHECK(g.trenches_dug() == 0);
}

TEST_CASE("trench: the flow field walks the dead straight into a trench, no detour") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const CellPos a = find_open(g, TRENCH_RECT_MAX, 1, 20);
	g.rebuild_flow();
	const size_t n = static_cast<size_t>(g.terrain.w * g.terrain.h);
	std::vector<int> next0(n);
	std::vector<float> dist0(n);
	for (size_t i = 0; i < n; ++i) {
		next0[i] = g.flow.next(static_cast<int>(i));
		dist0[i] = g.flow.dist(static_cast<int>(i));
	}
	dig(g, a, { a.x + TRENCH_RECT_MAX - 1, a.y });
	g.rebuild_flow();
	size_t same = 0;
	for (size_t i = 0; i < n; ++i) {
		same += g.flow.next(static_cast<int>(i)) == next0[i] && g.flow.dist(static_cast<int>(i)) == dist0[i] ? 1 : 0;
	}
	CHECK(same == n);
}

TEST_CASE("trench: a walker that walks into a dug cell falls in and stays there") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.set_auto_repair(false);
	const CellPos a = find_open(g, 1, 1, 25);
	const int c = g.terrain.idx(a.x, a.y);
	g.rebuild_flow();
	// The walker starts on a cell the flow field sends into `c` (a neighbour whose next is c).
	int from = -1;
	for (int dy = -1; dy <= 1 && from < 0; ++dy) {
		for (int dx = -1; dx <= 1 && from < 0; ++dx) {
			const int nb = g.terrain.idx(a.x + dx, a.y + dy);
			if ((dx || dy) && g.flow.next(nb) == c) {
				from = nb;
			}
		}
	}
	REQUIRE(from >= 0); // the flow field routes a neighbour through c (the base is 25+ cells away)
	dig(g, a, a);
	REQUIRE(g.trench_at(c) == 2);
	const int z = spawn_in(g, from);
	for (int i = 0; i < 30 * 10 && g.horde.trench[static_cast<size_t>(z)] < 0; ++i) {
		run(g, 1.0f / 30.0f);
	}
	REQUIRE(g.horde.alive[static_cast<size_t>(z)]);
	CHECK(g.horde.trench[static_cast<size_t>(z)] == c);
	CHECK(g.trench_fill(c) == 1);
	run(g, 1.0f / 30.0f);
	CHECK(g.trench_trapped() == 1);
	CHECK(g.trench_live(c) == 1);
	// Twenty seconds later it is still down there.
	const float x0 = g.horde.x[static_cast<size_t>(z)], y0 = g.horde.y[static_cast<size_t>(z)];
	run(g, 20.0f);
	REQUIRE(g.horde.alive[static_cast<size_t>(z)]);
	CHECK(cell_of(g, z) == c);
	CHECK(g.horde.x[static_cast<size_t>(z)] == x0);
	CHECK(g.horde.y[static_cast<size_t>(z)] == y0);
	CHECK(g.trench_trapped() == 1);
	CHECK_FALSE(g.trench_bridged(c));
}

TEST_CASE("trench: TRENCH_FILL walkers bridge a cell, then the trapped climb out and the rest walk over") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.set_auto_repair(false);
	const CellPos a = find_open(g, 1, 1, 25);
	const int c = g.terrain.idx(a.x, a.y);
	dig(g, a, a);
	std::vector<int> zs;
	for (int k = 0; k < TRENCH_FILL - 1; ++k) {
		zs.push_back(spawn_in(g, c));
		run(g, 2.0f / 30.0f);
	}
	CHECK(g.trench_fill(c) == TRENCH_FILL - 1);
	CHECK(g.trench_trapped() == TRENCH_FILL - 1);
	CHECK_FALSE(g.trench_bridged(c));
	run(g, 5.0f);
	for (const int z : zs) {
		CHECK(cell_of(g, z) == c); // nobody gets out yet
	}
	// The last one fills it: bridged.
	zs.push_back(spawn_in(g, c));
	run(g, 2.0f / 30.0f);
	CHECK(g.trench_fill(c) == TRENCH_FILL);
	CHECK(g.trench_bridged(c));
	CHECK(g.trench_trapped() == 0);
	// Everyone walks on (over the pile), and a newcomer is not caught.
	const int late = spawn_in(g, c);
	run(g, 1.0f / 30.0f);
	CHECK(g.horde.trench[static_cast<size_t>(late)] < 0);
	run(g, 15.0f);
	for (const int z : zs) {
		REQUIRE(g.horde.alive[static_cast<size_t>(z)]);
		CHECK(cell_of(g, z) != c);
		CHECK(g.horde.trench[static_cast<size_t>(z)] < 0);
	}
	CHECK(cell_of(g, late) != c);
	CHECK(g.trench_fill(c) >= TRENCH_FILL - 2); // the pile stays (by day the crew starts clearing it)
}

TEST_CASE("trench: the dead killed inside fill it, and the crew clears the bodies by day") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.set_auto_repair(false);
	const CellPos a = find_open(g, 1, 1, 25);
	const int c = g.terrain.idx(a.x, a.y);
	dig(g, a, a);
	// A trapped walker shot dead: its body takes its place (fill stays 1, nobody alive in there).
	const int z = spawn_in(g, c);
	run(g, 2.0f / 30.0f);
	REQUIRE(g.horde.trench[static_cast<size_t>(z)] == c);
	CHECK(g.trench_fill(c) == 1);
	g.horde.kill(z);
	run(g, 2.0f / 30.0f);
	CHECK(g.trench_fill(c) == 1);
	CHECK(g.trench_trapped() == 0);
	CHECK(g.trench_live(c) == 0);
	// One killed in the cell before it could fall in adds a body too.
	const int z2 = spawn_in(g, c);
	g.horde.kill(z2);
	run(g, 1.0f / 30.0f);
	CHECK(g.trench_fill(c) == 2);
	// Two more bodies: full, bridged.
	for (int k = 0; k < 2; ++k) {
		g.horde.kill(spawn_in(g, c));
		run(g, 1.0f / 30.0f);
	}
	CHECK(g.trench_fill(c) == TRENCH_FILL);
	CHECK(g.trench_bridged(c));
	// A fifth body changes nothing (capped).
	g.horde.kill(spawn_in(g, c));
	run(g, 1.0f / 30.0f);
	CHECK(g.trench_fill(c) == TRENCH_FILL);
	// By day the bodies go: one per TRENCH_CLEAR_S / TRENCH_FILL (the timer runs all day, so the
	// first one may go early), empty after TRENCH_CLEAR_S.
	REQUIRE_FALSE(g.clock.is_night());
	run(g, TRENCH_CLEAR_S * 0.5f + 0.5f);
	CHECK(g.trench_fill(c) >= TRENCH_FILL / 2 - 1);
	CHECK(g.trench_fill(c) <= TRENCH_FILL / 2);
	CHECK_FALSE(g.trench_bridged(c));
	run(g, TRENCH_CLEAR_S * 0.5f + 0.5f);
	CHECK(g.trench_fill(c) == 0);
	// It works again: the next walker falls in. A live one is never cleared out.
	const int z3 = spawn_in(g, c);
	run(g, 2.0f / 30.0f);
	CHECK(g.horde.trench[static_cast<size_t>(z3)] == c);
	run(g, TRENCH_CLEAR_S + 1.0f);
	CHECK(g.trench_fill(c) == 1);
	CHECK(g.trench_trapped() == 1);
	// At night the bodies stay.
	g.horde.kill(z3);
	run(g, 1.0f / 30.0f); // drained before the slot is reused
	g.horde.kill(spawn_in(g, c));
	run(g, 1.0f / 30.0f);
	g.skip_to_night();
	run(g, 1.0f / 30.0f);
	REQUIRE(g.clock.is_night());
	const int f = g.trench_fill(c);
	CHECK(f == 2);
	run_no_dead(g, 30.0f); // night walkers die at the map edge, none reaches the trench
	CHECK(g.trench_fill(c) == f);
}

TEST_CASE("trench: own vehicles never cross a dug trench, marked cells are still open") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const CellPos a = find_open(g, TRENCH_RECT_MAX, 1, 20);
	const CellPos b{ a.x + TRENCH_RECT_MAX - 1, a.y };
	REQUIRE(g.mark_trench(a, b) == TRENCH_RECT_MAX);
	const int mid = g.terrain.idx(a.x + TRENCH_RECT_MAX / 2, a.y);
	CHECK(g.veh_cell_cost(mid, -1) >= 0.0f);
	for (int i = 0; i < 600 && g.trench_queued() > 0; ++i) {
		run(g, 1.0f);
	}
	REQUIRE(g.trenches_dug() == TRENCH_RECT_MAX);
	CHECK(g.veh_cell_cost(mid, -1) < 0.0f);
	CHECK(g.veh_cell_cost(mid, -1, true) < 0.0f);
	// A route from one side of the line to the other goes round it.
	const Vec2 s = cell_center(a.x + TRENCH_RECT_MAX / 2, a.y - 3);
	const int goal = g.terrain.idx(a.x + TRENCH_RECT_MAX / 2, a.y + 3);
	std::vector<int32_t> route;
	if (g.veh_route(s.x, s.y, goal, -1, route)) {
		for (const int32_t r : route) {
			CHECK(g.trench_at(r) != 2);
		}
	}
	CHECK_FALSE(g.veh_route(s.x, s.y, mid, -1, route)); // the trench itself is no goal
	// Filled in: open again.
	REQUIRE(g.cancel_trench(a, b) == TRENCH_RECT_MAX);
	CHECK(g.veh_cell_cost(mid, -1) >= 0.0f);
}

TEST_CASE("trench: a mark that would cut the post or a bay off from the map edge is refused") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const Vec2 park = g.post_parking_point();
	const Vec2 entry = g.convoy_entry();
	REQUIRE(g.veh_reachable(entry, park));
	// A ring of water round the post, R cells out, with a three-cell grass gap on its east side.
	const CellPos cp = g.command_post_cell();
	constexpr int R = 18;
	auto ring = [&](int x, int y) { return std::max(std::abs(x - cp.x), std::abs(y - cp.y)) == R; };
	const int gx = cp.x + R;
	std::vector<int> gap;
	for (int y = cp.y - R; y <= cp.y + R; ++y) {
		for (int x = cp.x - R; x <= cp.x + R; ++x) {
			if (!ring(x, y) || !g.terrain.in_bounds(x, y)) {
				continue;
			}
			const size_t i = static_cast<size_t>(g.terrain.idx(x, y));
			const bool is_gap = x == gx && std::abs(y - cp.y) <= 1;
			g.terrain.cells[i] = is_gap ? Terrain::Grass : Terrain::Water;
			if (!g.terrain.bridge.empty()) {
				g.terrain.bridge[i] = 0;
			}
			if (is_gap) {
				gap.push_back(static_cast<int>(i));
			}
		}
	}
	g.invalidate_vehicle_grid();
	REQUIRE(gap.size() == 3);
	for (const int c : gap) {
		REQUIRE(g.trench_site_ok(c));
	}
	REQUIRE(g.veh_reachable(entry, park)); // through the gap only
	const CellPos top{ gx, cp.y - 1 }, mid{ gx, cp.y }, bot{ gx, cp.y + 1 };
	// The whole gap: refused, nothing paid.
	const int m0 = g.materials;
	const TrenchCheck c = g.can_mark_trench(top, bot);
	CHECK_FALSE(c.ok);
	CHECK(c.reason == "ERR_TRENCH_CUTS_ROUTE");
	CHECK(c.count == 3);
	CHECK(g.mark_trench(top, bot) == 0);
	CHECK(g.materials == m0);
	// Two of the three cells: fine. The last one then cuts it (marked cells count as dug).
	CHECK(g.mark_trench(top, mid) == 2);
	CHECK(g.can_mark_trench(bot, bot).reason == "ERR_TRENCH_CUTS_ROUTE");
	CHECK(g.mark_trench(bot, bot) == 0);
	// A trench elsewhere (inside the ring, no route through it) is still fine.
	CHECK(g.can_mark_trench({ cp.x + 8, cp.y + 8 }, { cp.x + 8, cp.y + 8 }).reason != "ERR_TRENCH_CUTS_ROUTE");
	// Dug, the two cells leave the route open.
	for (int i = 0; i < 600 && g.trench_queued() > 0; ++i) {
		run(g, 1.0f);
	}
	REQUIRE(g.trench_at(g.terrain.idx(mid.x, mid.y)) == 2);
	CHECK(g.veh_reachable(entry, park));
}

TEST_CASE("trench: no gate next to a marked or dug trench") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const CellPos w = find_open(g, 9, 9, 20);
	REQUIRE(g.build_wall_line({ w.x, w.y + 4 }, { w.x + 8, w.y + 4 }) == 9);
	REQUIRE(g.can_place("gate", { w.x + 4, w.y + 4 }, 0).valid);
	REQUIRE(g.mark_trench({ w.x + 4, w.y + 4 - TRENCH_GATE_KEEP }, { w.x + 4, w.y + 4 - TRENCH_GATE_KEEP }) == 1);
	CHECK(g.can_place("gate", { w.x + 4, w.y + 4 }, 0).reason == "ERR_TRENCH_AT_GATE");
	CHECK_FALSE(g.place("gate", { w.x + 4, w.y + 4 }, 0));
	CHECK(g.can_place("gate", { w.x + 4 + TRENCH_GATE_KEEP + 1, w.y + 4 }, 0).valid); // further along the wall
	// Cancelled: the gate goes in.
	REQUIRE(g.cancel_trench({ w.x + 4, w.y + 4 - TRENCH_GATE_KEEP }, { w.x + 4, w.y + 4 - TRENCH_GATE_KEEP }) == 1);
	CHECK(g.place("gate", { w.x + 4, w.y + 4 }, 0));
}

TEST_CASE("trench: a vehicle neither pushes a trapped walker out nor stops it being counted") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.set_auto_repair(false);
	const CellPos a = find_open(g, 1, 3, 25);
	const int c = g.terrain.idx(a.x, a.y);
	dig(g, a, a);
	const int z = spawn_in(g, c);
	run(g, 2.0f / 30.0f);
	REQUIRE(g.horde.trench[static_cast<size_t>(z)] == c);
	g.horde.hp[static_cast<size_t>(z)] = 1e9f; // the crew shoots at it: it must outlive the test
	// A vehicle parked against the pit: the walker bites the hull (held) but stays down there, counted.
	const Vec2 p = cell_center(a.x, a.y + 1);
	const int v = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y + 0.6f);
	REQUIRE(v > 0);
	const float x0 = g.horde.x[static_cast<size_t>(z)], y0 = g.horde.y[static_cast<size_t>(z)];
	bool held = false;
	for (int i = 0; i < 60; ++i) {
		run(g, 1.0f / 30.0f);
		held = held || g.horde.attacking[static_cast<size_t>(z)];
		REQUIRE(g.horde.alive[static_cast<size_t>(z)]);
		CHECK(g.trench_trapped() == 1);
		CHECK(g.trench_live(c) == 1);
	}
	CHECK(held);
	CHECK(g.horde.trench[static_cast<size_t>(z)] == c);
	CHECK(g.horde.x[static_cast<size_t>(z)] == x0);
	CHECK(g.horde.y[static_cast<size_t>(z)] == y0);
}

TEST_CASE("trench: a walker that climbed out never falls back into the same cell") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.set_auto_repair(false);
	const CellPos a = find_open(g, 1, 1, 25);
	const int c = g.terrain.idx(a.x, a.y);
	dig(g, a, a);
	std::vector<int> zs;
	for (int k = 0; k < TRENCH_FILL; ++k) {
		zs.push_back(spawn_in(g, c));
		g.horde.speed_mul[static_cast<size_t>(zs.back())] = 0.0f; // they stay on the pile
		run(g, 2.0f / 30.0f);
	}
	REQUIRE(g.trench_bridged(c));
	run(g, 2.0f / 30.0f);
	int on = 0;
	for (const int z : zs) {
		CHECK(g.horde.trench[static_cast<size_t>(z)] < 0);
		on += cell_of(g, z) == c ? 1 : 0;
	}
	REQUIRE(on > 0);
	// By day the pile shrinks under them: they do not fall back in (counted twice).
	const uint32_t layout = g.trench_layout_version(), fill = g.trench_fill_version();
	REQUIRE_FALSE(g.clock.is_night());
	run(g, TRENCH_CLEAR_S / TRENCH_FILL * 2.5f);
	CHECK(g.trench_fill(c) <= TRENCH_FILL - 2);
	CHECK(g.trench_trapped() == 0);
	for (const int z : zs) {
		CHECK(g.horde.trench[static_cast<size_t>(z)] < 0);
	}
	// Fill changes bump the fill version only (the renderer recolours the pits, no rebuild).
	CHECK(g.trench_layout_version() == layout);
	CHECK(g.trench_fill_version() != fill);
	// A newcomer still falls in.
	const int late = spawn_in(g, c);
	run(g, 2.0f / 30.0f);
	CHECK(g.horde.trench[static_cast<size_t>(late)] == c);
}

TEST_CASE("trench: a cell is not dug out from under a vehicle") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const CellPos a = find_open(g, 1, 1, 20);
	const int c = g.terrain.idx(a.x, a.y);
	REQUIRE(g.mark_trench(a, a) == 1);
	for (int i = 0; i < 30 * 30 && g.trench_progress(c) < 0.95f; ++i) {
		run(g, 1.0f / 30.0f);
	}
	REQUIRE(g.trench_at(c) == 1);
	REQUIRE(g.trench_progress(c) >= 0.95f); // the vehicle comes after the pick, just before done
	const Vec2 p = cell_center(a.x, a.y);
	const int v = g.debug_spawn_vehicle(VehicleKind::Patrol4x4, p.x, p.y);
	REQUIRE(v > 0);
	run(g, TRENCH_S_PER_CELL * 3.0f);
	CHECK(g.trench_at(c) == 1); // held just short of done
	CHECK(g.trench_progress(c) >= 0.95f);
	// Driven off: it finishes.
	Vehicle *veh = g.vehicle_mut(v);
	REQUIRE(veh);
	const CellPos far = find_open(g, 1, 1, 40);
	const Vec2 q = cell_center(far.x, far.y);
	veh->x = q.x;
	veh->y = q.y;
	for (int i = 0; i < 30 && g.trench_at(c) != 2; ++i) {
		run(g, 1.0f);
	}
	CHECK(g.trench_at(c) == 2);
}
