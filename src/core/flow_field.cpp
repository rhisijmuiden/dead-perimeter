#include "flow_field.h"

#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace dp {

namespace {
constexpr float INF = std::numeric_limits<float>::infinity();
constexpr int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
constexpr int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
constexpr float LEN[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f };
} // namespace

bool FlowField::reachable(int cell) const {
	return cell >= 0 && static_cast<size_t>(cell) < dist_.size() && dist_[static_cast<size_t>(cell)] < INF;
}

void FlowField::compute(int w, int h, const std::vector<float> &cost, const std::vector<uint8_t> &blocks_diag,
		const std::vector<FlowGoal> &goals) {
	w_ = w;
	h_ = h;
	const size_t n = static_cast<size_t>(w * h);
	dist_.assign(n, INF);
	next_.assign(n, -1);

	using Item = std::pair<float, int>;
	std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
	for (const FlowGoal &g : goals) {
		if (g.cell < 0 || static_cast<size_t>(g.cell) >= n) {
			continue;
		}
		if (g.offset < dist_[static_cast<size_t>(g.cell)]) {
			dist_[static_cast<size_t>(g.cell)] = g.offset;
			open.push({ g.offset, g.cell });
		}
	}

	// Reverse search: we expand from goal u to neighbour v; an agent would walk v -> u and pay cost[u].
	while (!open.empty()) {
		const Item top = open.top();
		open.pop();
		const int u = top.second;
		if (top.first > dist_[static_cast<size_t>(u)]) {
			continue;
		}
		const int ux = u % w, uy = u / w;
		const float enter_u = cost[static_cast<size_t>(u)];
		for (int k = 0; k < 8; ++k) {
			const int vx = ux + DX[k], vy = uy + DY[k];
			if (vx < 0 || vy < 0 || vx >= w || vy >= h) {
				continue;
			}
			const int v = vy * w + vx;
			if (cost[static_cast<size_t>(v)] < 0.0f) {
				continue; // agent cannot stand on v
			}
			if (k >= 4) {
				// Diagonal: both orthogonal cells between u and v must be open.
				if (blocks_diag[static_cast<size_t>(uy * w + vx)] || blocks_diag[static_cast<size_t>(vy * w + ux)]) {
					continue;
				}
			}
			const float nd = top.first + enter_u * LEN[k];
			if (nd < dist_[static_cast<size_t>(v)]) {
				dist_[static_cast<size_t>(v)] = nd;
				next_[static_cast<size_t>(v)] = u;
				open.push({ nd, v });
			}
		}
	}
}

} // namespace dp
