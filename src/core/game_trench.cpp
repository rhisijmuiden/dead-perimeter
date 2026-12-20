// Trenches: the player marks open ground in rectangles (max TRENCH_RECT_MAX a side), pays TRENCH_COST
// per cell up front, and the repair crew left over after repairs, upgrades and forest clearing digs the
// marked cells by day, TRENCH_S_PER_CELL game seconds per cell per crew member.
// A dug cell is a trap for the dead: the flow field ignores it (they walk straight in), a walker that
// enters it stays there (Horde::trench) and adds to the cell's fill; bodies in the cell add too. At
// TRENCH_FILL the cell is bridged: the trapped climb out and everyone crosses at TRENCH_BRIDGE_SPEED.
// By day the bodies are cleared again (TRENCH_CLEAR_S for a full cell). Own vehicles never cross a
// dug cell. Contract: docs/ARCHITECTURE.md "Trenches".
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "game.h"

namespace dp {

void Game::reset_trenches() {
	const size_t n = static_cast<size_t>(terrain.w * terrain.h);
	trench_queue_.clear();
	trench_.assign(n, 0);
	trench_fill_.assign(n, 0);
	trench_live_.assign(n, 0);
	trench_cells_.clear();
	trench_targets_.clear();
	trench_pick_from_ = 0;
	trench_working_ = trench_trapped_ = trench_done_cells_ = 0;
	trench_decay_acc_ = 0.0f;
	++trench_version_;
	++trench_route_ver_;
}

// Finding fix (routes): the cells vehicles drive from and to are the convoy entry (source), the
// command-post parking cell and the apron cell of every garage / hangar bay. Vehicle routes with the cells in `extra` closed too (marked cells are closed already: they will be
// dug). true: every target the convoy entry reaches now (marks closed) it still reaches with them.
// Narrow and wide grids (gates differ); BFS over the cell grid, only on a mark check.
bool Game::trench_keeps_routes(const std::vector<int> &extra) const {
	if (extra.empty()) {
		return true;
	}
	ensure_vehicle_grid();
	const int W = terrain.w, H = terrain.h;
	const size_t n = static_cast<size_t>(W * H);
	std::vector<int> targets;
	{
		const Vec2 park = post_parking_point();
		const int pc = nearest_veh_cell(park.x, park.y, -1, 3);
		if (pc >= 0) {
			targets.push_back(pc);
		}
	}
	for (const Structure &st : structures) {
		if (!st.alive() || (st.kind != Kind::Garage && st.kind != Kind::HeavyHangar)) {
			continue;
		}
		for (int b = 0; b < VEH_BAYS; ++b) {
			const int ac = bay_apron_cell(st, b);
			if (ac >= 0) {
				targets.push_back(ac);
			}
		}
	}
	const int ex = std::max(0, std::min(W - 1, static_cast<int>(convoy_entry_.x / CELL)));
	const int ey = std::max(0, std::min(H - 1, static_cast<int>(convoy_entry_.y / CELL)));
	std::vector<uint8_t> closed(n, 0);
	for (size_t i = 0; i < n; ++i) {
		closed[i] = trench_[i] == 1 ? 1 : 0;
	}
	std::vector<uint8_t> seen;
	std::vector<int32_t> stack;
	// Cells the convoy entry reaches on grid g (4-neighbour, like veh_comp_); false: no start cell.
	auto flood = [&](int g) {
		const std::vector<float> &cost = veh_cost_[g];
		seen.assign(n, 0);
		stack.clear();
		auto open = [&](int c) { return cost[static_cast<size_t>(c)] >= 0.0f && !closed[static_cast<size_t>(c)]; };
		if (open(ey * W + ex)) {
			stack.push_back(ey * W + ex);
		}
		for (int oy = -1; oy <= 1 && stack.empty(); ++oy) { // else a drivable neighbour (like veh_comp_near)
			for (int ox = -1; ox <= 1 && stack.empty(); ++ox) {
				const int gx = ex + ox, gy = ey + oy;
				if (gx >= 0 && gy >= 0 && gx < W && gy < H && open(gy * W + gx)) {
					stack.push_back(gy * W + gx);
				}
			}
		}
		if (stack.empty()) {
			return false;
		}
		seen[static_cast<size_t>(stack.back())] = 1;
		while (!stack.empty()) {
			const int32_t c = stack.back();
			stack.pop_back();
			const int cx = c % W, cy = c / W;
			const int32_t nb[4] = { cx > 0 ? c - 1 : -1, cx + 1 < W ? c + 1 : -1, cy > 0 ? c - W : -1, cy + 1 < H ? c + W : -1 };
			for (const int32_t m : nb) {
				if (m >= 0 && !seen[static_cast<size_t>(m)] && open(m)) {
					seen[static_cast<size_t>(m)] = 1;
					stack.push_back(m);
				}
			}
		}
		return true;
	};
	for (int g = 0; g < 2; ++g) {
		if (g == 1 && veh_comp_[1] == veh_comp_[0]) {
			break; // no gates: the wide grid is the narrow one
		}
		// Now (marks closed): which targets are reached.
		std::vector<uint8_t> before(targets.size(), 0);
		if (flood(g)) {
			for (size_t t = 0; t < targets.size(); ++t) {
				before[t] = seen[static_cast<size_t>(targets[t])];
			}
		}
		for (const int c : extra) {
			closed[static_cast<size_t>(c)] = 1;
		}
		const bool start = flood(g);
		for (const int c : extra) {
			closed[static_cast<size_t>(c)] = trench_[static_cast<size_t>(c)] == 1 ? 1 : 0;
		}
		for (size_t t = 0; t < targets.size(); ++t) {
			if (before[t] && (!start || !seen[static_cast<size_t>(targets[t])])) {
				return false;
			}
		}
	}
	return true;
}

// Gate rule, the other way round: no gate (or vehicle gate) footprint within TRENCH_GATE_KEEP cells of a
// marked or dug trench cell (the trench is cancelled / filled in first). Footprint x0, y0, fw x fh.
bool Game::trench_near_gate_site(int x0, int y0, int fw, int fh) const {
	if (trench_queue_.empty() && trench_cells_.empty()) {
		return false;
	}
	for (int y = y0 - TRENCH_GATE_KEEP; y < y0 + fh + TRENCH_GATE_KEEP; ++y) {
		for (int x = x0 - TRENCH_GATE_KEEP; x < x0 + fw + TRENCH_GATE_KEEP; ++x) {
			if (terrain.in_bounds(x, y) && trench_[static_cast<size_t>(y * terrain.w + x)] != 0) {
				return true;
			}
		}
	}
	return false;
}

// A delivered vehicle (not parked in a bay) stands on or right next to the cell.
bool Game::trench_vehicle_on(int cell) const {
	const Vec2 p = cell_center(cell % terrain.w, cell / terrain.w);
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && !v.in_bay && std::fabs(v.x - p.x) < CELL * 1.5f && std::fabs(v.y - p.y) < CELL * 1.5f) {
			return true;
		}
	}
	return false;
}

// A gate (or vehicle gate) within TRENCH_GATE_KEEP cells: its way in and out stays open.
bool Game::trench_gate_lane(int x, int y) const {
	for (int dy = -TRENCH_GATE_KEEP; dy <= TRENCH_GATE_KEEP; ++dy) {
		for (int dx = -TRENCH_GATE_KEEP; dx <= TRENCH_GATE_KEEP; ++dx) {
			const int gx = x + dx, gy = y + dy;
			if (!terrain.in_bounds(gx, gy)) {
				continue;
			}
			const int32_t si = struct_at[static_cast<size_t>(gy * terrain.w + gx)];
			if (si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind)) {
				return true;
			}
		}
	}
	return false;
}

bool Game::trench_site_ok(int cell) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return false;
	}
	const size_t i = static_cast<size_t>(cell);
	const Terrain t = terrain.cells[i];
	if (t != Terrain::Grass && t != Terrain::Sand) {
		return false; // no water, forest (clear it first), map roads or houses
	}
	if (struct_at[i] >= 0 || road_at(cell) != 0 || mine_at(cell) != 0 || (!terrain.bridge.empty() && terrain.bridge[i])) {
		return false;
	}
	return !bay_exit_cell(cell) && !trench_gate_lane(cell % terrain.w, cell / terrain.w);
}

TrenchCheck Game::can_mark_trench(CellPos from, CellPos to) const {
	TrenchCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	int x0, y0, x1, y1;
	if (!mine_rect(from, to, x0, y0, x1, y1, r.reason)) { // same rectangle rules as the minefield tool
		if (r.reason == "ERR_TOO_LARGE") {
			r.reason = "ERR_TRENCH_TOO_LARGE";
		}
		return r;
	}
	std::vector<int> cells;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const int i = y * terrain.w + x;
			if (trench_[static_cast<size_t>(i)] == 0 && trench_site_ok(i)) {
				cells.push_back(i);
			}
		}
	}
	r.count = static_cast<int>(cells.size());
	r.cost = r.count * TRENCH_COST;
	int crew = 0;
	for (const Survivor &sv : survivors) {
		crew += sv.cat == JobCat::Repair ? 1 : 0;
	}
	if (crew > 0) {
		// Best case (repairs, upgrades, clearing and nights come first): rounds of `crew` cells.
		const int cells = r.count + static_cast<int>(trench_queue_.size());
		r.eta = static_cast<float>((cells + crew - 1) / crew) * TRENCH_S_PER_CELL;
	} else {
		r.eta = -1.0f;
	}
	if (r.count == 0) {
		r.reason = "ERR_NO_OPEN_GROUND";
		return r;
	}
	if (static_cast<int>(trench_queue_.size()) + r.count > TRENCH_QUEUE_MAX) {
		r.reason = "ERR_TRENCH_QUEUE_FULL";
		return r;
	}
	if (r.cost > materials) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	if (!trench_keeps_routes(cells)) {
		r.reason = "ERR_TRENCH_CUTS_ROUTE"; // a garage / hangar bay or the post cut off from the map edge
		return r;
	}
	r.ok = true;
	return r;
}

int Game::mark_trench(CellPos from, CellPos to) {
	const TrenchCheck c = can_mark_trench(from, to);
	if (!c.ok) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	mine_rect(from, to, x0, y0, x1, y1, reason);
	const bool was_empty = trench_queue_.empty();
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const int i = y * terrain.w + x;
			if (trench_[static_cast<size_t>(i)] == 0 && trench_site_ok(i)) {
				trench_[static_cast<size_t>(i)] = 1;
				trench_queue_.push_back({ i, 0.0f });
				++n;
			}
		}
	}
	materials -= n * TRENCH_COST;
	++trench_version_;
	if (was_empty && !auto_repair_) {
		jobs_dirty_ = true; // auto repair off: the crew slots come with the first order
	}
	repair_scan_timer_ = 0.0f; // picked up in this substep
	return n;
}

int Game::cancel_trench(CellPos from, CellPos to) {
	if (game_over) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	if (!mine_rect(from, to, x0, y0, x1, y1, reason)) {
		return 0;
	}
	int marks = 0, filled = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const size_t i = static_cast<size_t>(y * terrain.w + x);
			if (trench_[i] == 1) {
				trench_[i] = 0;
				++marks;
			} else if (trench_[i] == 2) {
				// Filled in: the walkers trapped there climb out at their next update (update_horde_trench).
				trench_[i] = 0;
				trench_fill_[i] = 0;
				trench_live_[i] = 0;
				++filled;
			}
		}
	}
	if (marks == 0 && filled == 0) {
		return 0;
	}
	if (marks > 0) {
		trench_queue_.erase(std::remove_if(trench_queue_.begin(), trench_queue_.end(),
									[&](const TrenchJob &j) { return trench_[static_cast<size_t>(j.cell)] != 1; }),
				trench_queue_.end());
		add_materials_capped(marks * TRENCH_COST);
	}
	if (filled > 0) {
		trench_cells_.erase(std::remove_if(trench_cells_.begin(), trench_cells_.end(),
									[&](int c) { return trench_[static_cast<size_t>(c)] != 2; }),
				trench_cells_.end());
		++trench_route_ver_;
	}
	++trench_version_;
	if (marks > 0 && trench_queue_.empty()) {
		trench_emptied();
	}
	return marks + filled;
}

// Called at the repair scan with the crew members left over after repairs, upgrades and clearing.
void Game::pick_trench_targets(size_t slots) {
	trench_targets_.clear();
	if (trench_queue_.empty() || slots == 0 || clock.is_night()) {
		return;
	}
	add_trench_targets(slots);
}

// Tops trench_targets_ up to `slots` cells: front of the queue first, then round-robin past cells the
// dead (REPAIR_SAFE_RADIUS) or a vehicle standing on the cell block. Bounded proximity checks per call.
void Game::add_trench_targets(size_t slots) {
	constexpr size_t PICK_CHECKS = 32;
	const size_t n = trench_queue_.size();
	if (n == 0) {
		return;
	}
	auto try_cell = [&](size_t q) {
		const int c = trench_queue_[q].cell;
		if (std::find(trench_targets_.begin(), trench_targets_.end(), c) != trench_targets_.end()) {
			return false;
		}
		const Vec2 p = cell_center(c % terrain.w, c / terrain.w);
		if (!trench_vehicle_on(c) && !zombie_near(p.x, p.y, REPAIR_SAFE_RADIUS)) {
			trench_targets_.push_back(c);
		}
		return true;
	};
	size_t q = 0;
	for (size_t checks = 0; q < n && trench_targets_.size() < slots && checks < PICK_CHECKS; ++q) {
		checks += try_cell(q) ? 1 : 0;
	}
	if (trench_targets_.size() >= slots || q >= n) {
		return;
	}
	const size_t rest = n - q, start = trench_pick_from_ % rest;
	size_t k = 0;
	for (size_t checks = 0; k < rest && trench_targets_.size() < slots && checks < PICK_CHECKS; ++k) {
		checks += try_cell(q + (start + k) % rest) ? 1 : 0;
	}
	trench_pick_from_ = (start + k) % rest;
}

void Game::update_trenches(float dt) {
	trench_working_ = 0;
	const bool night = clock.is_night();
	if (!trench_queue_.empty() && !trench_targets_.empty() && !night) {
		const size_t slots = trench_targets_.size();
		bool finished = false, held = false;
		for (size_t t = 0; t < trench_targets_.size(); ++t) {
			const int c = trench_targets_[t];
			size_t q = 0;
			while (q < trench_queue_.size() && trench_queue_[q].cell != c) {
				++q;
			}
			if (q == trench_queue_.size()) {
				continue; // cancelled or finished since the scan
			}
			++trench_working_;
			TrenchJob &j = trench_queue_[q];
			j.work += dt;
			if (j.work + 1e-4f >= TRENCH_S_PER_CELL) {
				if (trench_vehicle_on(c)) {
					// A vehicle drove onto the cell since the pick: it is not dug out from under it. Held
					// just short of done; the crew member moves on and the cell finishes once it is clear.
					j.work = TRENCH_S_PER_CELL - 1e-3f;
					trench_targets_[t] = -1;
					held = true;
					continue;
				}
				finish_trench(q);
				finished = true;
			}
		}
		if ((finished || held) && !trench_queue_.empty()) {
			trench_targets_.erase(std::remove_if(trench_targets_.begin(), trench_targets_.end(),
										  [&](int c) { return c < 0 || trench_[static_cast<size_t>(c)] != 1; }),
					trench_targets_.end());
			add_trench_targets(slots);
		}
	}
	// Bodies are cleared out by day: one body per TRENCH_CLEAR_S / TRENCH_FILL from every cell at once
	// (never below the walkers still trapped alive there).
	if (night) {
		trench_decay_acc_ = 0.0f;
		return;
	}
	trench_decay_acc_ += dt;
	constexpr float STEP = TRENCH_CLEAR_S / static_cast<float>(TRENCH_FILL);
	while (trench_decay_acc_ >= STEP) {
		trench_decay_acc_ -= STEP;
		bool changed = false;
		for (const int c : trench_cells_) {
			const size_t i = static_cast<size_t>(c);
			if (trench_fill_[i] > trench_live_[i]) {
				--trench_fill_[i];
				changed = true;
			}
		}
		if (changed) {
			++trench_fill_ver_; // fill only: the renderer recolours the pits
		}
	}
}

void Game::finish_trench(size_t job) {
	const int c = trench_queue_[job].cell;
	trench_queue_.erase(trench_queue_.begin() + static_cast<std::ptrdiff_t>(job));
	const size_t i = static_cast<size_t>(c);
	trench_[i] = 2;
	trench_fill_[i] = 0;
	trench_live_[i] = 0;
	trench_cells_.push_back(c);
	++trench_done_cells_;
	++trench_version_;
	++trench_route_ver_; // vehicles re-plan routes that ran over it
	if (trench_queue_.empty()) {
		trench_emptied();
	}
}

void Game::trench_emptied() {
	trench_targets_.clear();
	if (trench_done_cells_ > 0) {
		GameEvent e;
		e.type = GameEvent::TrenchDug;
		e.a = trench_done_cells_;
		events.push_back(e);
	}
	trench_done_cells_ = 0;
	if (crew_for_upgrades_ && upgrade_queue_.empty() && clear_queue_.empty()) {
		jobs_dirty_ = true;
	}
}

// update_horde, before the walker loop: the live counts are recounted every pass (a slot killed and
// reused before drain_kills can never leave a stale count behind).
void Game::begin_horde_trench() {
	for (const int c : trench_cells_) {
		trench_live_[static_cast<size_t>(c)] = 0;
	}
	trench_trapped_ = 0;
}

// update_horde, per live walker (only while a trench is dug or someone is still trapped). skip: the
// walker does not move this substep (it is in a trench).
void Game::update_horde_trench(size_t i, int cur, bool &skip) {
	int32_t &tc = horde.trench[i];
	const size_t c = static_cast<size_t>(cur);
	if (tc >= 0) {
		if (tc == cur && trench_[c] == 2 && trench_fill_[c] < TRENCH_FILL) {
			skip = true; // still down there: claws at the walls
			horde.anim[i] += 0.02f;
			++trench_live_[c];
			++trench_trapped_;
			return;
		}
		// Bridged (they climb out over the pile), filled in, or pushed out: free again. The walker
		// stays counted in the fill (the pile it climbed out over), so it never falls back into that
		// cell (the fill may drop below TRENCH_FILL by day while it is still on it): tc = -2 - cell.
		tc = tc == cur ? trench_escaped(cur) : -1;
	}
	if (tc <= -2) {
		if (trench_escaped(cur) == tc) {
			return; // still on the pile it climbed out over: walks on (slowed if bridged)
		}
		tc = -1;
	}
	if (trench_[c] == 2 && trench_fill_[c] < TRENCH_FILL) {
		tc = cur;
		++trench_fill_[c];
		++trench_live_[c];
		++trench_trapped_;
		++trench_fill_ver_;
		horde.roam[i] = 0; // a roaming walker that falls in is an ordinary walker when it climbs out
		skip = true;
	}
}

// drain_kills: a walker killed in a trench is a body there. A trapped one was already counted in the
// fill (the body takes its place); one killed while crossing adds one.
void Game::trench_on_kill(size_t slot) {
	int32_t &tc = horde.trench[slot];
	const int32_t was = tc;
	tc = -1;
	if (was >= 0) {
		return; // its body stays in the fill; the live count follows at the next update_horde
	}
	if (trench_cells_.empty()) {
		return;
	}
	const int gx = std::max(0, std::min(terrain.w - 1, static_cast<int>(horde.x[slot] / CELL)));
	const int gy = std::max(0, std::min(terrain.h - 1, static_cast<int>(horde.y[slot] / CELL)));
	const int cell = gy * terrain.w + gx;
	if (was == trench_escaped(cell)) {
		return; // killed on the pile it climbed out of: already counted in that fill
	}
	const size_t c = static_cast<size_t>(cell);
	if (trench_[c] == 2 && trench_fill_[c] < TRENCH_FILL) {
		++trench_fill_[c];
		++trench_fill_ver_;
	}
}

int Game::debug_dig_trench(CellPos from, CellPos to) {
	int x0, y0, x1, y1;
	std::string reason;
	if (!mine_rect(from, to, x0, y0, x1, y1, reason)) {
		return 0;
	}
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const int i = y * terrain.w + x;
			if (trench_[static_cast<size_t>(i)] == 0 && trench_site_ok(i)) {
				trench_[static_cast<size_t>(i)] = 2;
				trench_cells_.push_back(i);
				++n;
			}
		}
	}
	if (n > 0) {
		++trench_version_;
		++trench_route_ver_;
	}
	return n;
}

bool Game::trench_active(int cell) const {
	return trench_working_ > 0 && std::find(trench_targets_.begin(), trench_targets_.end(), cell) != trench_targets_.end();
}

float Game::trench_progress(int cell) const {
	if (trench_at(cell) != 1) {
		return 0.0f;
	}
	for (const TrenchJob &j : trench_queue_) {
		if (j.cell == cell) {
			return std::min(1.0f, j.work / TRENCH_S_PER_CELL);
		}
	}
	return 0.0f;
}

float Game::noise_trench() const {
	return trench_working_ > 0 && !clock.is_night() ? NOISE_TRENCH * static_cast<float>(trench_working_) : 0.0f;
}

} // namespace dp
