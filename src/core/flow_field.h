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

private:
	int w_ = 0;
	int h_ = 0;
	std::vector<float> dist_;
	std::vector<int32_t> next_;
};

} // namespace dp
