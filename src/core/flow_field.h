// Dijkstra flow field towards one or more goal cells.
#pragma once

#include <cstdint>
#include <vector>

namespace dp {

struct FlowGoal {
	int cell = 0;
	float offset = 0.0f; // start distance; lower = more attractive
};

class FlowField {
public:
	// cost[i] = cost of ENTERING cell i (per metre-ish unit); < 0 = impassable.
	// blocks_diag[i] != 0: diagonal moves may not cut past this cell's corner (walls, water, houses).
	void compute(int w, int h, const std::vector<float> &cost, const std::vector<uint8_t> &blocks_diag,
			const std::vector<FlowGoal> &goals);

	int width() const { return w_; }
	int height() const { return h_; }
	// Next cell index on the way to the goal, -1 if unreachable or at a goal.
	int next(int cell) const { return next_[static_cast<size_t>(cell)]; }
	float dist(int cell) const { return dist_[static_cast<size_t>(cell)]; }
	bool reachable(int cell) const;
	bool empty() const { return dist_.empty(); }

	// Bucket queue (default) or binary heap. Both pop in exactly the same (dist, cell) order, so the
	// field is bit-identical; the switch exists for tests and as a fallback for odd cost ranges.
	bool use_buckets = true;

private:
	struct OpenItem {
		float dist;
		int32_t cell;
	};
	int w_ = 0;
	int h_ = 0;
	std::vector<float> dist_;
	std::vector<int32_t> next_;
	std::vector<OpenItem> open_; // binary min-heap storage, kept between computes (no realloc)
	std::vector<std::vector<OpenItem>> buckets_; // ring of buckets, kept between computes

	void search_heap(const float *cost, const uint8_t *diag);
	void search_buckets(const float *cost, const uint8_t *diag, float min_edge, float max_edge);
	template <typename Push>
	void relax(int u, float du, const float *cost, const uint8_t *diag, Push push);
};

} // namespace dp
