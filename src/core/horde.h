// The dead, stored as flat arrays (SoA). Slots are reused via a free list; no compaction,
// so indices held by turrets stay valid (they check `alive`).
#pragma once

#include <cstdint>
#include <vector>

namespace dp {

constexpr float ZOMBIE_HP = 100.0f;
constexpr float ZOMBIE_RADIUS = 0.35f;

struct Horde {
	std::vector<float> x, y; // metres
	std::vector<float> hp;
	std::vector<float> speed_mul; // per-zombie variation
	std::vector<float> heading; // yaw (Godot convention), for rendering
	std::vector<float> anim; // walk cycle phase
	std::vector<uint8_t> alive;
	std::vector<uint8_t> attacking;
	std::vector<uint32_t> look; // colour seed for rendering
	// Step 3e: roaming horde group (Game roam slot + 1), 0 = a normal walker (flow field).
	std::vector<uint8_t> roam;
	std::vector<uint8_t> lure_siege; // 1: was an ordinary walker when it joined a lure group (valid while in one)
	// Trenches: the dug cell this walker fell into and cannot leave (>= 0), -1 free, <= -2 climbed out of
	// cell -2 - value over the pile and still on it (Game::trench_escaped). Game keeps the fill.
	std::vector<int32_t> trench;
	std::vector<int32_t> free_slots;
	int alive_count = 0;
	// Slots killed since the owner last cleared this (Game turns them into bodies each substep; the
	// slot keeps its position, heading and look until it is reused by a later spawn).
	std::vector<int32_t> killed;

	// Spatial hash (cell size = one grid cell), rebuilt each step with a counting sort.
	int hash_w = 0, hash_h = 0;
	float hash_cell = 2.0f;
	std::vector<int32_t> bucket_start; // hash_w*hash_h + 1
	std::vector<int32_t> bucket_items;
	// Below this many live zombies a linear scan beats a 40 m hash query (41x41 buckets).
	static constexpr int QUERY_MIN_ALIVE = 1000;

	void clear();
	int spawn(float px, float py, float spd, uint32_t look_seed);
	void kill(int i);
	void remove(int i); // gone without a body (leaves the map)
	size_t capacity() const { return x.size(); }

	void build_hash(int grid_w, int grid_h, float cell_size);
	// True while every live zombie is in the hash (cleared by spawn/clear, set by build_hash).
	bool hash_valid() const { return hash_valid_ && !bucket_start.empty(); }
	// Push overlapping zombies apart. `blocked(cx, cy)` style check is done by the caller afterwards.
	// Positions may move by up to hash_slack() metres per axis from where they were hashed.
	void separate(float strength);
	float hash_slack() const { return hash_slack_; }
	// Calls fn(index) for zombies in hash buckets overlapping the circle (coarse; caller checks distance
	// and `alive`). The circle is widened by hash_slack() so zombies moved by separate() are not missed.
	template <typename Fn>
	void query(float px, float py, float radius, Fn fn) const {
		if (bucket_start.empty()) {
			return;
		}
		radius += hash_slack_;
		int x0 = static_cast<int>((px - radius) / hash_cell), x1 = static_cast<int>((px + radius) / hash_cell);
		int y0 = static_cast<int>((py - radius) / hash_cell), y1 = static_cast<int>((py + radius) / hash_cell);
		x0 = x0 < 0 ? 0 : x0;
		y0 = y0 < 0 ? 0 : y0;
		x1 = x1 >= hash_w ? hash_w - 1 : x1;
		y1 = y1 >= hash_h ? hash_h - 1 : y1;
		for (int by = y0; by <= y1; ++by) {
			for (int bx = x0; bx <= x1; ++bx) {
				const int b = by * hash_w + bx;
				for (int k = bucket_start[static_cast<size_t>(b)]; k < bucket_start[static_cast<size_t>(b) + 1]; ++k) {
					fn(bucket_items[static_cast<size_t>(k)]);
				}
			}
		}
	}

private:
	std::vector<int32_t> item_bucket_; // bucket of each slot during build_hash, kept between builds
	bool hash_valid_ = false;
	float hash_slack_ = 0.0f;
};

} // namespace dp
