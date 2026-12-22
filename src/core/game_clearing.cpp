// Forest clearing: the player marks forest in rectangles (max CLEAR_RECT_MAX a side), pays CLEAR_COST
// per forest cell up front, and the repair crew left over after repairs and upgrades fells the marked
// cells by day, CLEAR_S_PER_CELL game seconds per cell per crew member. A felled cell turns to grass
// (its trees go), pays CLEAR_WOOD back and keeps stumps. Contract: docs/ARCHITECTURE.md "Forest clearing".
#include <algorithm>

#include "game.h"

namespace dp {

void Game::reset_clearing() {
	clear_queue_.clear();
	clear_pick_from_ = 0;
	clearing_.assign(static_cast<size_t>(terrain.w * terrain.h), 0);
	clear_targets_.clear();
	cleared_cells_.clear();
	clear_flushed_ = 0;
	clear_flush_timer_ = 0.0f;
	clear_working_ = 0;
	clear_done_cells_ = clear_done_wood_ = 0;
	++clearing_version_;
}

ClearCheck Game::can_mark_clearing(CellPos from, CellPos to) const {
	ClearCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	int x0, y0, x1, y1;
	if (!mine_rect(from, to, x0, y0, x1, y1, r.reason)) { // same rectangle rules as the minefield tool
		if (r.reason == "ERR_TOO_LARGE") {
			r.reason = "ERR_CLEAR_TOO_LARGE"; // its own text: ERR_TOO_LARGE talks about minefields
		}
		return r;
	}
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const size_t i = static_cast<size_t>(y * terrain.w + x);
			r.count += terrain.cells[i] == Terrain::Forest && clearing_[i] == 0 && mines_[i] == 0 ? 1 : 0;
		}
	}
	r.cost = r.count * CLEAR_COST;
	// Estimate: the queue ahead plus these cells, shared by the whole repair crew (repairs come first
	// and nights pause it, so it is a best case), in game seconds. -1 while nobody is on the crew.
	int crew = 0;
	for (const Survivor &sv : survivors) {
		crew += sv.cat == JobCat::Repair ? 1 : 0;
	}
	if (crew > 0) {
		// Each crew member fells whole cells: rounds of `crew` cells, CLEAR_S_PER_CELL each.
		const int cells = r.count + static_cast<int>(clear_queue_.size());
		r.eta = static_cast<float>((cells + crew - 1) / crew) * CLEAR_S_PER_CELL;
	} else {
		r.eta = -1.0f;
	}
	if (r.count == 0) {
		r.reason = "ERR_NO_FOREST";
		return r;
	}
	if (static_cast<int>(clear_queue_.size()) + r.count > CLEAR_QUEUE_MAX) {
		r.reason = "ERR_CLEAR_QUEUE_FULL";
		return r;
	}
	if (r.cost > materials) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.ok = true;
	return r;
}

int Game::mark_clearing(CellPos from, CellPos to) {
	const ClearCheck c = can_mark_clearing(from, to);
	if (!c.ok) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	mine_rect(from, to, x0, y0, x1, y1, reason);
	const bool was_empty = clear_queue_.empty();
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const size_t i = static_cast<size_t>(y * terrain.w + x);
			if (terrain.cells[i] == Terrain::Forest && clearing_[i] == 0 && mines_[i] == 0) {
				clearing_[i] = 1;
				clear_queue_.push_back({ static_cast<int>(i), 0.0f });
				++n;
			}
		}
	}
	materials -= n * CLEAR_COST;
	++clearing_version_;
	if (was_empty && !auto_repair_) {
		jobs_dirty_ = true; // auto repair off: the crew slots come with the first order
	}
	repair_scan_timer_ = 0.0f; // the crew picks the new cells up in this substep, not up to 0.5 s later
	return n;
}

int Game::cancel_clearing(CellPos from, CellPos to) {
	if (game_over || clear_queue_.empty()) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	if (!mine_rect(from, to, x0, y0, x1, y1, reason)) {
		return 0;
	}
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			uint8_t &m = clearing_[static_cast<size_t>(y * terrain.w + x)];
			if (m == 1) {
				m = 0;
				++n;
			}
		}
	}
	if (n == 0) {
		return 0;
	}
	// Unmarked cells leave the queue (one pass; partial work on them is lost).
	clear_queue_.erase(std::remove_if(clear_queue_.begin(), clear_queue_.end(),
							   [&](const ClearJob &j) { return clearing_[static_cast<size_t>(j.cell)] != 1; }),
			clear_queue_.end());
	add_materials_capped(n * CLEAR_COST);
	++clearing_version_;
	if (clear_queue_.empty()) {
		clearing_emptied();
	}
	return n;
}

// Called at the repair scan with the crew members left over after repairs and upgrades.
void Game::pick_clear_targets(size_t slots) {
	clear_targets_.clear();
	if (clear_queue_.empty()) {
		return;
	}
	// Marked cells built over or paved since (structures and roads clear their own trees) leave the
	// queue with their CLEAR_COST back: nothing left to fell there.
	size_t gone = 0;
	for (const ClearJob &j : clear_queue_) {
		gone += terrain.cells[static_cast<size_t>(j.cell)] != Terrain::Forest ? 1 : 0;
	}
	if (gone > 0) {
		clear_queue_.erase(std::remove_if(clear_queue_.begin(), clear_queue_.end(),
								   [&](const ClearJob &j) {
									   if (terrain.cells[static_cast<size_t>(j.cell)] == Terrain::Forest) {
										   return false;
									   }
									   clearing_[static_cast<size_t>(j.cell)] = 0;
									   return true;
								   }),
				clear_queue_.end());
		add_materials_capped(static_cast<int>(gone) * CLEAR_COST);
		++clearing_version_;
		if (clear_queue_.empty()) {
			clearing_emptied();
			return;
		}
	}
	if (slots == 0 || clock.is_night()) {
		return;
	}
	add_clear_targets(slots);
}

// Tops clear_targets_ up to `slots` cells: in order of ordering, same zombie rule as repairs. At most
// CLEAR_PICK_CHECKS cells are tested per call, so a big queue next to the dead costs a bounded
// number of proximity queries.
void Game::add_clear_targets(size_t slots) {
	constexpr size_t CLEAR_PICK_CHECKS = 32;
	const size_t n = clear_queue_.size();
	if (n == 0) {
		return;
	}
	auto try_cell = [&](size_t q) {
		const int c = clear_queue_[q].cell;
		if (std::find(clear_targets_.begin(), clear_targets_.end(), c) != clear_targets_.end()) {
			return false;
		}
		const Vec2 p = cell_center(c % terrain.w, c / terrain.w);
		if (!zombie_near(p.x, p.y, REPAIR_SAFE_RADIUS)) {
			clear_targets_.push_back(c);
		}
		return true; // one proximity check spent
	};
	// Front of the queue first (cells already started stay with the crew), ...
	size_t q = 0;
	for (size_t checks = 0; q < n && clear_targets_.size() < slots && checks < CLEAR_PICK_CHECKS; ++q) {
		checks += try_cell(q) ? 1 : 0;
	}
	if (clear_targets_.size() >= slots || q >= n) {
		return;
	}
	// ... then, when the dead block the front, round-robin through the rest from where the last call
	// stopped, so one walker by the first block cannot stall every other block.
	const size_t rest = n - q, start = clear_pick_from_ % rest;
	size_t k = 0;
	for (size_t checks = 0; k < rest && clear_targets_.size() < slots && checks < CLEAR_PICK_CHECKS; ++k) {
		checks += try_cell(q + (start + k) % rest) ? 1 : 0;
	}
	clear_pick_from_ = (start + k) % rest;
}

void Game::update_clearing(float dt) {
	clear_working_ = 0;
	if (!clear_queue_.empty() && !clear_targets_.empty() && !clock.is_night()) {
		const size_t slots = clear_targets_.size();
		bool finished = false;
		// By index: finishing the last cell empties clear_targets_ (clearing_emptied).
		for (size_t t = 0; t < clear_targets_.size(); ++t) {
			const int c = clear_targets_[t];
			// The worked cells sit at the front of the queue: the search ends after a few entries.
			size_t q = 0;
			while (q < clear_queue_.size() && clear_queue_[q].cell != c) {
				++q;
			}
			if (q == clear_queue_.size() || terrain.cells[static_cast<size_t>(c)] != Terrain::Forest) {
				continue; // cancelled, finished or built over since the scan (pruned at the next one)
			}
			++clear_working_;
			ClearJob &j = clear_queue_[q];
			j.work += dt;
			if (j.work + 1e-4f >= CLEAR_S_PER_CELL) {
				finish_clearing(q);
				finished = true;
			}
		}
		if (finished && !clear_queue_.empty()) {
			// The crew member moves straight on to the next cell instead of idling until the next scan.
			clear_targets_.erase(std::remove_if(clear_targets_.begin(), clear_targets_.end(),
										 [&](int c) { return clearing_[static_cast<size_t>(c)] != 1; }),
					clear_targets_.end());
			add_clear_targets(slots);
		}
	}
	// Finished cells reach the caches (trees_version: renderer + vehicle grid; the flow field through
	// the batched HP-band rebuild) at most every CLEAR_FLUSH_S, and at once when the queue is done.
	if (clear_flushed_ < cleared_cells_.size()) {
		clear_flush_timer_ += dt;
		if (clear_flush_timer_ >= CLEAR_FLUSH_S || (clear_queue_.empty() && !tank_felled_)) {
			flush_clearing();
		}
	}
}

void Game::finish_clearing(size_t job) {
	const int c = clear_queue_[job].cell;
	clear_queue_.erase(clear_queue_.begin() + static_cast<std::ptrdiff_t>(job));
	terrain.clear_trees(c % terrain.w, c / terrain.w); // forest -> grass, its trees go
	clearing_[static_cast<size_t>(c)] = 2;
	cleared_cells_.push_back(c);
	const int m0 = materials;
	add_materials_capped(CLEAR_WOOD);
	clear_done_wood_ += materials - m0;
	++clear_done_cells_;
	++clearing_version_;
	if (clear_queue_.empty()) {
		clearing_emptied();
	}
}

void Game::tank_flatten(float x, float y) {
	const int cx = static_cast<int>(std::floor(x / CELL)), cy = static_cast<int>(std::floor(y / CELL));
	if (!terrain.in_bounds(cx, cy)) {
		return;
	}
	const int c = cy * terrain.w + cx;
	if (terrain.cells[static_cast<size_t>(c)] != Terrain::Forest) {
		return;
	}
	terrain.clear_trees(cx, cy); // forest -> grass; a marked cell leaves the felling queue at the next scan
	if (static_cast<size_t>(c) < clearing_.size() && clearing_[static_cast<size_t>(c)] == 0) {
		clearing_[static_cast<size_t>(c)] = 2; // stumps, like a felled cell
	}
	cleared_cells_.push_back(c);
	tank_felled_ = true;
	++clearing_version_;
}

void Game::flush_clearing() {
	tank_felled_ = false;
	clear_flushed_ = cleared_cells_.size();
	clear_flush_timer_ = 0.0f;
	++trees_version;
	++clear_flushes_;
	flow_hp_dirty_ = true; // forest cost 1.5 -> grass 1.0: a batched rebuild, like an HP band change
}

// The queue ran empty (felled, cancelled or built over): the alert, and the crew slots go when they
// only existed for orders.
void Game::clearing_emptied() {
	clear_targets_.clear();
	if (clear_done_cells_ > 0) {
		GameEvent e;
		e.type = GameEvent::ClearingDone;
		e.a = clear_done_cells_;
		e.b = clear_done_wood_;
		events.push_back(e);
	}
	clear_done_cells_ = clear_done_wood_ = 0;
	if (crew_for_upgrades_ && upgrade_queue_.empty() && trench_queue_.empty()) {
		jobs_dirty_ = true;
	}
}

float Game::clearing_rate() const {
	if (clock.is_night() || clear_working_ <= 0) {
		return 0.0f;
	}
	// Cells per in-game hour; clock.rate(): in-game minutes per game second (1.75 by day).
	const float cells_per_s = static_cast<float>(clear_working_) / CLEAR_S_PER_CELL;
	return cells_per_s * 60.0f / clock.rate();
}

bool Game::clearing_active(int cell) const {
	return std::find(clear_targets_.begin(), clear_targets_.end(), cell) != clear_targets_.end() && clear_working_ > 0;
}

float Game::clearing_progress(int cell) const {
	if (clearing_at(cell) != 1) {
		return 0.0f;
	}
	for (const ClearJob &j : clear_queue_) {
		if (j.cell == cell) {
			return std::min(1.0f, j.work / CLEAR_S_PER_CELL);
		}
	}
	return 0.0f;
}

float Game::noise_clearing() const {
	return clear_working_ > 0 && !clock.is_night() ? NOISE_CLEARING * static_cast<float>(clear_working_) : 0.0f;
}

} // namespace dp
