// Creative mode (docs/ARCHITECTURE.md "Creative mode"): everything researched, stocks that never run out,
// people for every job, a command post that cannot fall, and hordes only when the player asks for them.
#include "game.h"

#include <algorithm>

namespace dp {

void Game::set_creative(bool on) {
	creative_ = on;
	creative_hordes_ = false;
	set_unlimited_points(on);
	if (!on) {
		return;
	}
	const size_t had = events.size();
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		if (!research_done_[i]) {
			finish_research(i);
		}
	}
	events.resize(had); // no 54 messages about it
	creative_topup();
	jobs_dirty_ = true;
	ensure_jobs();
}

// Every substep: whatever was spent or eaten is back.
void Game::creative_topup() {
	ammo = ammo_cap();
	fuel = fuel_cap();
	food = food_cap();
	water = water_cap();
}

// assign_jobs: people turn up until every open job has somebody.
void Game::creative_people(size_t jobs) {
	const size_t want = std::min(jobs, static_cast<size_t>(CREATIVE_PEOPLE_MAX));
	while (survivors.size() < want) {
		add_survivor();
	}
}

int Game::creative_horde(int count) {
	if (!creative_ || game_over || count <= 0) {
		return 0;
	}
	const int before = pending_horde() + horde.alive_count;
	const int n = std::min(count, CREATIVE_HORDE_MAX - before);
	if (n <= 0) {
		return 0;
	}
	drain_kills(); // before their slots are used again (bodies)
	if (flow_dirty_) {
		rebuild_flow();
	}
	spawn_night_horde(n);
	return pending_horde() + horde.alive_count - before;
}

int Game::creative_clear_dead() {
	if (!creative_) {
		return 0;
	}
	int n = pending_horde();
	horde_groups_.clear();
	for (size_t i = 0; i < horde.capacity(); ++i) {
		if (horde.alive[i]) {
			horde.roam[i] = 0;
			horde.attacking[i] = 0;
			horde.remove(static_cast<int>(i)); // gone, not killed: no bodies, points or kill count
			++n;
		}
	}
	return n;
}

void Game::skip_to_day() {
	if (clock.is_night()) {
		clock.minutes = DAY_START_MIN - 0.01f;
	}
}

} // namespace dp
