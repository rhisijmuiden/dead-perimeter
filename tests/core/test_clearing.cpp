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

int forest_in(const Game &g, int x0, int y0, int x1, int y1) {
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			n += g.terrain.at(x, y) == Terrain::Forest ? 1 : 0;
		}
	}
	return n;
}

// Nearest w x h rectangle to the command post (top-left returned) whose forest count satisfies `ok`,
// at least 10 cells from the post so no structure or start clearing is involved.
template <typename F>
CellPos find_rect(const Game &g, int w, int h, F ok) {
	const CellPos cp = g.command_post_cell();
	for (int r = 10; r < 150; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const int x0 = cp.x + dx, y0 = cp.y + dy;
				if (x0 < 0 || y0 < 0 || x0 + w > g.terrain.w || y0 + h > g.terrain.h) {
					continue;
				}
				if (ok(forest_in(g, x0, y0, x0 + w - 1, y0 + h - 1))) {
					return { x0, y0 };
				}
			}
		}
	}
	FAIL("no such rectangle on the map");
	return { -1, -1 };
}

// Turns a rectangle into forest (no trees): for queue tests that need many forest cells.
void plant(Game &g, int x0, int y0, int x1, int y1) {
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Forest;
		}
	}
}

// Like run(), but every walker dies each step: a night without a siege (the test base has no walls).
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

int alive_trees(const Game &g, int cell) {
	int n = 0;
	for (const Tree &t : g.terrain.trees) {
		n += t.cell == cell && t.alive ? 1 : 0;
	}
	return n;
}

int crew(const Game &g) {
	int n = 0;
	for (const Survivor &sv : g.survivors) {
		n += sv.cat == JobCat::Repair ? 1 : 0;
	}
	return n;
}

} // namespace

TEST_CASE("clearing: a mixed rectangle counts and charges only its forest cells") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // counts materials exactly
	const int S = CLEAR_RECT_MAX;
	const CellPos a = find_rect(g, S, S, [&](int n) { return n >= 10 && n <= S * S - 10; });
	const CellPos b{ a.x + S - 1, a.y + S - 1 };
	const int forest = forest_in(g, a.x, a.y, b.x, b.y);
	const ClearCheck c = g.can_mark_clearing(b, a); // any corner order
	CHECK(c.ok);
	CHECK(c.reason.empty());
	CHECK(c.count == forest);
	CHECK(c.cost == forest * CLEAR_COST);
	CHECK(c.eta == doctest::Approx(((forest + crew(g) - 1) / crew(g)) * CLEAR_S_PER_CELL)); // whole rounds of cells
	const int m0 = g.materials;
	CHECK(g.mark_clearing(a, b) == forest);
	CHECK(m0 - g.materials == forest * CLEAR_COST);
	CHECK(g.clearing_queued() == forest);
	for (int y = a.y; y <= b.y; ++y) {
		for (int x = a.x; x <= b.x; ++x) {
			const int i = g.terrain.idx(x, y);
			CHECK(g.clearing_at(i) == (g.terrain.at(x, y) == Terrain::Forest ? 1 : 0));
		}
	}
	// Marked once: the same rectangle again has nothing left to mark.
	const ClearCheck again = g.can_mark_clearing(a, b);
	CHECK_FALSE(again.ok);
	CHECK(again.reason == "ERR_NO_FOREST");
	CHECK(g.mark_clearing(a, b) == 0);
	CHECK(m0 - g.materials == forest * CLEAR_COST);
	// A rectangle without forest: refused, free.
	const CellPos open = find_rect(g, 4, 4, [](int n) { return n == 0; });
	const ClearCheck none = g.can_mark_clearing(open, { open.x + 3, open.y + 3 });
	CHECK_FALSE(none.ok);
	CHECK(none.reason == "ERR_NO_FOREST");
	CHECK(none.cost == 0);
}

TEST_CASE("clearing: not enough materials refuses the whole order") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_rect(g, 4, 4, [](int n) { return n == 16; });
	g.materials = 16 * CLEAR_COST - 1;
	const ClearCheck c = g.can_mark_clearing(a, { a.x + 3, a.y + 3 });
	CHECK_FALSE(c.ok);
	CHECK(c.reason == "ERR_NO_MATERIALS");
	CHECK(c.count == 16);
	CHECK(g.mark_clearing(a, { a.x + 3, a.y + 3 }) == 0);
	CHECK(g.materials == 16 * CLEAR_COST - 1);
	CHECK(g.clearing_queued() == 0);
}

TEST_CASE("clearing: cancel takes marked cells off the queue and refunds them") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_rect(g, 6, 6, [](int n) { return n == 36; });
	const int m0 = g.materials;
	REQUIRE(g.mark_clearing(a, { a.x + 5, a.y + 5 }) == 36);
	CHECK(g.clearing_queued() == 36);
	// The left two columns.
	CHECK(g.cancel_clearing(a, { a.x + 1, a.y + 5 }) == 12);
	CHECK(g.clearing_queued() == 24);
	CHECK(m0 - g.materials == 24 * CLEAR_COST);
	CHECK(g.clearing_at(g.terrain.idx(a.x, a.y)) == 0);
	CHECK(g.clearing_at(g.terrain.idx(a.x + 2, a.y)) == 1);
	// Again: nothing marked there any more, nothing refunded.
	CHECK(g.cancel_clearing(a, { a.x + 1, a.y + 5 }) == 0);
	CHECK(m0 - g.materials == 24 * CLEAR_COST);
	// The rest (a bigger box around it is fine, unmarked cells are skipped).
	CHECK(g.cancel_clearing({ a.x - 3, a.y - 3 }, { a.x + 8, a.y + 8 }) == 24);
	CHECK(g.clearing_queued() == 0);
	CHECK(g.materials == m0);
	// Nothing was felled: no "forest cleared" alert.
	for (const GameEvent &e : g.events) {
		CHECK(e.type != GameEvent::ClearingDone);
	}
	// Cancelled cells are still forest and can be marked again.
	CHECK(g.mark_clearing(a, { a.x + 5, a.y + 5 }) == 36);
}

TEST_CASE("clearing: a felled cell turns to buildable grass, its trees go and it pays wood back") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_rect(g, 1, 1, [](int n) { return n == 1; });
	const int cell = g.terrain.idx(a.x, a.y);
	REQUIRE(alive_trees(g, cell) > 0);
	const uint32_t trees0 = g.trees_version;
	const int m0 = g.materials;
	REQUIRE(g.mark_clearing(a, a) == 1);
	std::vector<GameEvent> evs;
	run(g, 1.0f, &evs);
	CHECK(g.clearing_working() == 1); // one cell: one crew member on it
	CHECK(g.clearing_progress(cell) == doctest::Approx(1.0f / CLEAR_S_PER_CELL).epsilon(0.05));
	CHECK(g.terrain.at(a.x, a.y) == Terrain::Forest);
	run(g, CLEAR_S_PER_CELL, &evs);
	CHECK(g.terrain.at(a.x, a.y) == Terrain::Grass);
	CHECK(alive_trees(g, cell) == 0);
	CHECK(g.cell_buildable(a));
	CHECK(g.clearing_at(cell) == 2);
	CHECK(g.clearing_queued() == 0);
	CHECK(g.materials == m0 - CLEAR_COST + CLEAR_WOOD);
	CHECK(g.trees_version == trees0 + 1); // one batch for the renderer / vehicle grid
	REQUIRE(g.cleared_cells().size() == 1);
	CHECK(g.cleared_cells()[0] == cell);
	CHECK(g.cleared_flushed() == 1);
	int done = 0;
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ClearingDone) {
			++done;
			CHECK(e.a == 1);
			CHECK(e.b == CLEAR_WOOD);
		}
	}
	CHECK(done == 1);
	// A building goes on the cleared cell.
	CHECK(g.can_place("pole", a, 0).valid);
}

TEST_CASE("clearing: the crew fells by day, pauses at night and the work is noisy only while it runs") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_rect(g, 4, 4, [](int n) { return n == 16; });
	REQUIRE(crew(g) == REPAIR_CREW_SLOTS);
	CHECK(noise_of(g, "clearing") == 0.0f);
	REQUIRE(g.mark_clearing(a, { a.x + 3, a.y + 3 }) == 16);
	run(g, 1.0f);
	CHECK(g.clearing_working() == REPAIR_CREW_SLOTS); // nothing to repair: the whole crew fells
	CHECK(noise_of(g, "clearing") == doctest::Approx(NOISE_CLEARING * REPAIR_CREW_SLOTS));
	CHECK(g.clearing_rate() > 0.0f);
	// 4 crew, 4 s a cell: 4 cells per 4 s.
	run(g, CLEAR_S_PER_CELL);
	CHECK(g.clearing_queued() == 12);
	// Night: the chainsaws stop, nothing more is felled, no noise.
	g.skip_to_night();
	run_no_dead(g, 0.5f);
	REQUIRE(g.clock.is_night());
	const int left = g.clearing_queued();
	run_no_dead(g, 3.0f * CLEAR_S_PER_CELL);
	CHECK(g.clearing_queued() == left);
	CHECK(g.clearing_working() == 0);
	CHECK(g.clearing_rate() == 0.0f);
	CHECK(noise_of(g, "clearing") == 0.0f);
	// Dawn: back to work until the queue is empty, then silence again.
	for (int i = 0; i < 400 && g.clock.is_night(); ++i) {
		run_no_dead(g, 1.0f);
	}
	REQUIRE_FALSE(g.game_over);
	REQUIRE_FALSE(g.clock.is_night());
	run(g, 1.0f);
	CHECK(g.clearing_working() > 0);
	run(g, 4.0f * CLEAR_S_PER_CELL);
	CHECK(g.clearing_queued() == 0);
	CHECK(g.clearing_working() == 0);
	CHECK(noise_of(g, "clearing") == 0.0f);
	CHECK(forest_in(g, a.x, a.y, a.x + 3, a.y + 3) == 0);
}

TEST_CASE("clearing: repairs come first, and with auto repair off the order brings its own crew") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 2, cp.y - 16 }, { cp.x + 2, cp.y - 16 }) == 5);
	for (int x = cp.x - 2; x <= cp.x; ++x) { // three damaged cells
		g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ x, cp.y - 16 }))])].hp = 10.0f;
	}
	const CellPos a = find_rect(g, 4, 4, [](int n) { return n == 16; });
	REQUIRE(g.mark_clearing(a, { a.x + 3, a.y + 3 }) == 16);
	run(g, 1.0f);
	CHECK(g.repairing() == 3);
	CHECK(g.clearing_working() == 1); // 4 crew: 3 repair, 1 fells

	// Auto repair off with nothing queued: no crew. A clearing order brings the slots, the last
	// felled cell takes them away again.
	Game h;
	h.new_game(42);
	h.set_supply_line(false);
	h.set_auto_repair(false);
	CHECK(crew(h) == 0);
	const CellPos b = find_rect(h, 2, 1, [](int n) { return n == 2; });
	REQUIRE(h.mark_clearing(b, { b.x + 1, b.y }) == 2);
	run(h, 0.5f);
	CHECK(crew(h) == REPAIR_CREW_SLOTS);
	CHECK(h.clearing_working() == 2);
	run(h, CLEAR_S_PER_CELL + 0.5f);
	CHECK(h.clearing_queued() == 0);
	run(h, 0.5f);
	CHECK(crew(h) == 0);
}

TEST_CASE("clearing: a whole 12x12 block reaches the caches in batches, not per cell") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const int S = CLEAR_RECT_MAX;
	const CellPos a = find_rect(g, S, S, [&](int n) { return n == S * S; });
	REQUIRE(g.mark_clearing(a, { a.x + S - 1, a.y + S - 1 }) == S * S);
	// The middle of the block, seen from the base: its way out runs over forest now.
	const int far_cell = g.terrain.idx(a.x + S / 2, a.y + S / 2);
	g.rebuild_flow();
	const float far_d0 = g.flow.dist(far_cell);
	const uint32_t trees0 = g.trees_version, flows0 = g.flow_rebuilds;
	std::vector<GameEvent> evs;
	const float t = S * S * CLEAR_S_PER_CELL / REPAIR_CREW_SLOTS + 4.0f; // 148 s
	run(g, t, &evs);
	CHECK(g.clearing_queued() == 0);
	CHECK(forest_in(g, a.x, a.y, a.x + S - 1, a.y + S - 1) == 0);
	// One batch per CLEAR_FLUSH_S at most (4 cells finish together every 4 s here).
	const uint32_t batches = g.trees_version - trees0;
	CHECK(batches >= 1);
	CHECK(batches <= static_cast<uint32_t>(t / CLEAR_FLUSH_S) + 1);
	CHECK(batches < static_cast<uint32_t>(S * S) / 2);
	CHECK(g.flow_rebuilds - flows0 <= batches + 2); // batched like HP bands (plus the odd structure change)
	int cells = 0, wood = 0;
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ClearingDone) {
			cells += e.a;
			wood += e.b;
		}
	}
	CHECK(cells == S * S);
	CHECK(wood == S * S * CLEAR_WOOD);
	// The flow field follows: grass costs less than forest.
	g.rebuild_flow();
	CHECK(g.cleared_cells().size() == static_cast<size_t>(S * S));
	CHECK(g.flow.dist(far_cell) < far_d0);
}

TEST_CASE("clearing: marked cells that get built over leave the queue with their cost back") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const CellPos a = find_rect(g, 3, 3, [](int n) { return n == 9; });
	const int m0 = g.materials;
	REQUIRE(g.mark_clearing(a, { a.x + 2, a.y + 2 }) == 9);
	const CellPos far{ a.x + 2, a.y + 2 }; // last in the queue: nobody works it before the pole goes up
	REQUIRE(g.place("pole", far, 0));
	const int pole = kind_info(Kind::Pole).cost;
	run(g, 0.1f);
	CHECK(g.clearing_queued() == 8);
	CHECK(g.clearing_at(g.terrain.idx(far.x, far.y)) == 0);
	CHECK(m0 - g.materials == 8 * CLEAR_COST + pole);
}

TEST_CASE("clearing: hostile rectangles, a full queue and a lost game are refused") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	const int m0 = g.materials;
	const ClearCheck big = g.can_mark_clearing({ 0, 0 }, { CLEAR_RECT_MAX, 3 }); // 13 wide
	CHECK_FALSE(big.ok);
	CHECK(big.reason == "ERR_CLEAR_TOO_LARGE");
	CHECK(g.mark_clearing({ 0, 0 }, { CLEAR_RECT_MAX, 3 }) == 0);
	CHECK(g.can_mark_clearing({ INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }).reason == "ERR_CLEAR_TOO_LARGE");
	CHECK(g.can_mark_clearing({ INT_MAX, 0 }, { INT_MIN, 0 }).reason == "ERR_CLEAR_TOO_LARGE");
	CHECK(g.can_mark_clearing({ INT_MAX - 3, INT_MAX - 3 }, { INT_MAX, INT_MAX }).reason == "ERR_OFF_MAP");
	CHECK(g.can_mark_clearing({ INT_MIN, INT_MIN }, { INT_MIN + 2, INT_MIN + 2 }).reason == "ERR_OFF_MAP");
	CHECK(g.can_mark_clearing({ -20, -20 }, { -10, -10 }).reason == "ERR_OFF_MAP");
	CHECK(g.mark_clearing({ -20, -20 }, { -10, -10 }) == 0);
	CHECK(g.cancel_clearing({ INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }) == 0);
	CHECK(g.cancel_clearing({ INT_MAX - 3, INT_MAX - 3 }, { INT_MAX, INT_MAX }) == 0);
	CHECK(g.materials == m0);
	CHECK(g.clearing_at(-1) == 0);
	CHECK(g.clearing_at(INT_MAX) == 0);
	CHECK(g.clearing_progress(-5) == 0.0f);
	// Partly off the map: clipped to the map (corner block planted as forest).
	plant(g, 0, 0, 3, 3);
	const ClearCheck clip = g.can_mark_clearing({ -4, -4 }, { 3, 3 });
	CHECK(clip.ok);
	CHECK(clip.count == 16);
	CHECK(g.mark_clearing({ -4, -4 }, { 3, 3 }) == 16);
	CHECK(g.cancel_clearing({ -8, -8 }, { 3, 3 }) == 16);
	CHECK(g.materials == m0);

	// Queue cap: CLEAR_QUEUE_MAX cells at once.
	g.materials = 100000;
	const int S = CLEAR_RECT_MAX;
	const int rects = CLEAR_QUEUE_MAX / (S * S); // 14 full blocks fit
	plant(g, 0, 0, S * (rects + 4) - 1, S - 1);
	for (int k = 0; k < rects; ++k) {
		REQUIRE(g.mark_clearing({ k * S, 0 }, { k * S + S - 1, S - 1 }) == S * S);
	}
	const ClearCheck full = g.can_mark_clearing({ rects * S, 0 }, { rects * S + S - 1, S - 1 });
	CHECK_FALSE(full.ok);
	CHECK(full.reason == "ERR_CLEAR_QUEUE_FULL");
	CHECK(g.mark_clearing({ rects * S, 0 }, { rects * S + S - 1, S - 1 }) == 0);
	CHECK(g.clearing_queued() == rects * S * S);
	// A small one that still fits.
	const int room = CLEAR_QUEUE_MAX - rects * S * S;
	REQUIRE(room == 32);
	CHECK(g.mark_clearing({ rects * S, 0 }, { rects * S + 7, 3 }) == room); // 8 x 4
	CHECK(g.can_mark_clearing({ rects * S + 8, 0 }, { rects * S + 8, 0 }).reason == "ERR_CLEAR_QUEUE_FULL");

	// Game over: nothing is accepted any more.
	Game h;
	h.new_game(7);
	const CellPos a = find_rect(h, 2, 2, [](int n) { return n == 4; });
	h.game_over = true;
	CHECK(h.can_mark_clearing(a, { a.x + 1, a.y + 1 }).reason == "ERR_GAME_OVER");
	CHECK(h.mark_clearing(a, { a.x + 1, a.y + 1 }) == 0);
}

TEST_CASE("clearing: mined forest cells are skipped, a new game forgets the queue") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.complete_research_now("minefields");
	const CellPos a = find_rect(g, 4, 1, [](int n) { return n == 4; });
	REQUIRE(g.place_mines(a, { a.x + 1, a.y }) == 2);
	CHECK(g.can_mark_clearing(a, { a.x + 3, a.y }).count == 2);
	CHECK(g.mark_clearing(a, { a.x + 3, a.y }) == 2);
	g.new_game(43);
	CHECK(g.clearing_queued() == 0);
	CHECK(g.cleared_cells().empty());
	CHECK(noise_of(g, "clearing") == 0.0f);
}

TEST_CASE("clearing: walkers by one block do not stall the other blocks (round-robin pick)") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	g.materials = 5000;
	const CellPos a = find_rect(g, 6, 6, [&](int n) { return n == 36; });
	REQUIRE(g.mark_clearing(a, { a.x + 5, a.y + 5 }) == 36);
	// A second block elsewhere (at least 40 m from the first).
	CellPos b{ -1, -1 };
	const CellPos cp = g.command_post_cell();
	for (int r = 20; r < 150 && b.x < 0; r += 2) {
		for (int dy = -r; dy <= r && b.x < 0; dy += 2) {
			for (int dx = -r; dx <= r && b.x < 0; dx += 2) {
				const CellPos c{ cp.x + dx, cp.y + dy };
				if (std::abs(c.x - a.x) + std::abs(c.y - a.y) < 40 || !g.terrain.in_bounds(c.x, c.y) || !g.terrain.in_bounds(c.x + 3, c.y + 3)) {
					continue;
				}
				if (forest_in(g, c.x, c.y, c.x + 3, c.y + 3) == 16 && g.can_mark_clearing(c, { c.x + 3, c.y + 3 }).ok) {
					b = c;
				}
			}
		}
	}
	REQUIRE(b.x >= 0);
	REQUIRE(g.mark_clearing(b, { b.x + 3, b.y + 3 }) == 16);
	// One walker that never moves stands in the middle of the first block.
	const Vec2 m = cell_center(a.x + 3, a.y + 3);
	const int z = g.horde.spawn(m.x, m.y, 0.0f, 1u);
	REQUIRE(z >= 0);
	for (int i = 0; i < 30 * 40; ++i) {
		g.horde.x[static_cast<size_t>(z)] = m.x;
		g.horde.y[static_cast<size_t>(z)] = m.y;
		g.step(1.0f / 30.0f);
	}
	CHECK(forest_in(g, b.x, b.y, b.x + 3, b.y + 3) < 16); // the far block gets felled
}
