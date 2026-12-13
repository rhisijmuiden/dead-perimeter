#include "horde.h"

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
	free_slots.clear();
	bucket_start.clear();
	bucket_items.clear();
	alive_count = 0;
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
	++alive_count;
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
}

void Horde::build_hash(int grid_w, int grid_h, float cell_size) {
	hash_w = grid_w;
	hash_h = grid_h;
	hash_cell = cell_size;
	const size_t nb = static_cast<size_t>(grid_w * grid_h);
	bucket_start.assign(nb + 1, 0);
	bucket_items.assign(static_cast<size_t>(alive_count), 0);
	auto bucket_of = [&](size_t i) {
		int bx = static_cast<int>(x[i] / cell_size), by = static_cast<int>(y[i] / cell_size);
		bx = bx < 0 ? 0 : (bx >= grid_w ? grid_w - 1 : bx);
		by = by < 0 ? 0 : (by >= grid_h ? grid_h - 1 : by);
		return static_cast<size_t>(by * grid_w + bx);
	};
	for (size_t i = 0; i < x.size(); ++i) {
		if (alive[i]) {
			++bucket_start[bucket_of(i) + 1];
		}
	}
	for (size_t b = 0; b < nb; ++b) {
		bucket_start[b + 1] += bucket_start[b];
	}
	// TODO(DevPiet): this temp copy of offsets allocates 256 KB per step; could be kept as a member.
	std::vector<int32_t> fill(bucket_start.begin(), bucket_start.end() - 1);
	for (size_t i = 0; i < x.size(); ++i) {
		if (alive[i]) {
			bucket_items[static_cast<size_t>(fill[bucket_of(i)]++)] = static_cast<int32_t>(i);
		}
	}
}

void Horde::separate(float strength) {
	const float min_d = ZOMBIE_RADIUS * 2.0f;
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
		x[i] += push_x * strength;
		y[i] += push_y * strength;
	}
}

} // namespace dp
