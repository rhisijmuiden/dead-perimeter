#include "horde.h"

#include <algorithm>
#include <cmath>

namespace dp {

void Horde::clear() {
	x.clear();
	y.clear();
	hp.clear();
	speed_mul.clear();
	heading.clear();
	anim.clear();
	alive.clear();
	attacking.clear();
	look.clear();
	lure_siege.clear();
	roam.clear();
	trench.clear();
	free_slots.clear();
	killed.clear();
	bucket_start.clear();
	bucket_items.clear();
	alive_count = 0;
	hash_valid_ = false;
	hash_slack_ = 0.0f;
}

int Horde::spawn(float px, float py, float spd, uint32_t look_seed) {
	int i;
	if (!free_slots.empty()) {
		i = free_slots.back();
		free_slots.pop_back();
	} else {
		i = static_cast<int>(x.size());
		x.push_back(0);
		y.push_back(0);
		hp.push_back(0);
		speed_mul.push_back(1);
		heading.push_back(0);
		anim.push_back(0);
		alive.push_back(0);
		attacking.push_back(0);
		look.push_back(0);
		roam.push_back(0);
		lure_siege.push_back(0);
		trench.push_back(-1);
	}
	const size_t s = static_cast<size_t>(i);
	x[s] = px;
	y[s] = py;
	hp[s] = ZOMBIE_HP;
	speed_mul[s] = spd;
	heading[s] = 0.0f;
	anim[s] = static_cast<float>(look_seed % 628u) / 100.0f;
	alive[s] = 1;
	attacking[s] = 0;
	look[s] = look_seed;
	roam[s] = 0;
	trench[s] = -1;
	++alive_count;
	hash_valid_ = false; // not in the hash until the next build_hash()
	return i;
}

void Horde::kill(int i) {
	const size_t s = static_cast<size_t>(i);
	if (!alive[s]) {
		return;
	}
	alive[s] = 0;
	hp[s] = 0.0f;
	--alive_count;
	free_slots.push_back(i);
	if (killed.size() < 65536) { // bounded if nobody drains it
		killed.push_back(i);
	}
}

void Horde::remove(int i) {
	const size_t s = static_cast<size_t>(i);
	if (!alive[s]) {
		return;
	}
	alive[s] = 0;
	hp[s] = 0.0f;
	--alive_count;
	free_slots.push_back(i);
}

void Horde::build_hash(int grid_w, int grid_h, float cell_size) {
	hash_w = grid_w;
	hash_h = grid_h;
	hash_cell = cell_size;
	const size_t nb = static_cast<size_t>(grid_w * grid_h);
	const size_t n = x.size();
	if (alive_count == 0 && bucket_start.size() == nb + 1 && bucket_start[nb] == 0) {
		// Nobody alive and the last build was empty too (all offsets 0): nothing to redo. Saves the
		// full-map clear + prefix sum on quiet days.
		bucket_items.clear();
		hash_valid_ = true;
		hash_slack_ = 0.0f;
		return;
	}
	bucket_start.assign(nb + 1, 0);
	bucket_items.resize(static_cast<size_t>(alive_count));
	item_bucket_.resize(n);
	// Counting sort without a temp copy of the offsets: count per bucket, inclusive prefix sum
	// (= end of each bucket), then place items back to front with pre-decrement. Afterwards
	// bucket_start[b] is the start of bucket b and items inside a bucket are in index order.
	for (size_t i = 0; i < n; ++i) {
		if (!alive[i]) {
			continue;
		}
		int bx = static_cast<int>(x[i] / cell_size), by = static_cast<int>(y[i] / cell_size);
		bx = bx < 0 ? 0 : (bx >= grid_w ? grid_w - 1 : bx);
		by = by < 0 ? 0 : (by >= grid_h ? grid_h - 1 : by);
		const int32_t b = by * grid_w + bx;
		item_bucket_[i] = b;
		++bucket_start[static_cast<size_t>(b)];
	}
	for (size_t b = 1; b < nb; ++b) {
		bucket_start[b] += bucket_start[b - 1];
	}
	bucket_start[nb] = nb > 0 ? bucket_start[nb - 1] : 0;
	for (size_t i = n; i-- > 0;) {
		if (alive[i]) {
			bucket_items[static_cast<size_t>(--bucket_start[static_cast<size_t>(item_bucket_[i])])] = static_cast<int32_t>(i);
		}
	}
	hash_valid_ = true;
	hash_slack_ = 0.0f;
}

void Horde::separate(float strength) {
	const float min_d = ZOMBIE_RADIUS * 2.0f;
	float max_move = 0.0f;
	for (size_t i = 0; i < x.size(); ++i) {
		if (!alive[i]) {
			continue;
		}
		float push_x = 0.0f, push_y = 0.0f;
		const float xi = x[i], yi = y[i];
		query(xi, yi, min_d, [&](int j) {
			if (static_cast<size_t>(j) == i) {
				return;
			}
			const float dx = xi - x[static_cast<size_t>(j)], dy = yi - y[static_cast<size_t>(j)];
			const float d2 = dx * dx + dy * dy;
			if (d2 >= min_d * min_d) {
				return;
			}
			if (d2 < 1e-6f) {
				// Exactly stacked: nudge deterministically by index.
				push_x += (i < static_cast<size_t>(j)) ? 0.05f : -0.05f;
				return;
			}
			const float d = std::sqrt(d2);
			const float overlap = (min_d - d) / d;
			push_x += dx * overlap * 0.5f;
			push_y += dy * overlap * 0.5f;
		});
		const float mx = push_x * strength, my = push_y * strength;
		x[i] += mx;
		y[i] += my;
		max_move = std::max(max_move, std::max(std::fabs(mx), std::fabs(my)));
	}
	// Set after the loop so the neighbour queries above behave exactly as before.
	hash_slack_ = max_move + 1e-3f;
}

} // namespace dp
