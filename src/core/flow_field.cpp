#include "flow_field.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dp {

namespace {
constexpr float INF = std::numeric_limits<float>::infinity();
constexpr int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
constexpr int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
constexpr float DIAG_LEN = 1.41421356f;
constexpr float LEN[8] = { 1.0f, 1.0f, 1.0f, 1.0f, DIAG_LEN, DIAG_LEN, DIAG_LEN, DIAG_LEN };
constexpr size_t MAX_BUCKETS = 1u << 14; // above this cost spread the heap is used

// Total order of the open list: (dist, cell) ascending, like std::greater<std::pair<float, int>>.
struct Later {
	template <typename T>
	bool operator()(const T &a, const T &b) const {
		return a.dist > b.dist || (a.dist == b.dist && a.cell > b.cell);
	}
};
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

	open_.clear();
	for (const FlowGoal &g : goals) {
		if (g.cell < 0 || static_cast<size_t>(g.cell) >= n) {
			continue;
		}
		if (g.offset < dist_[static_cast<size_t>(g.cell)]) {
			dist_[static_cast<size_t>(g.cell)] = g.offset;
			open_.push_back({ g.offset, g.cell });
		}
	}

	float cmin = INF, cmax = 0.0f;
	for (size_t i = 0; i < n; ++i) {
		const float c = cost[i];
		if (c >= 0.0f) {
			cmin = c < cmin ? c : cmin;
			cmax = c > cmax ? c : cmax;
		}
	}
	bool buckets = use_buckets && cmin > 1e-3f && cmin < INF;
	if (buckets) {
		const float spread = cmax * DIAG_LEN / (cmin * 0.5f);
		buckets = spread < static_cast<float>(MAX_BUCKETS - 4);
	}
	if (buckets) {
		search_buckets(cost.data(), blocks_diag.data(), cmin, cmax * DIAG_LEN);
	} else {
		std::make_heap(open_.begin(), open_.end(), Later());
		search_heap(cost.data(), blocks_diag.data());
	}
}

// Expands u (reverse search: an agent would walk v -> u and pay cost[u]).
template <typename Push>
void FlowField::relax(int u, float du, const float *cost, const uint8_t *diag, Push push) {
	const int w = w_, h = h_;
	float *const dist = dist_.data();
	const int ux = u % w, uy = u / w;
	const float enter_u = cost[u];
	const bool interior = ux > 0 && uy > 0 && ux < w - 1 && uy < h - 1;
	for (int k = 0; k < 8; ++k) {
		const int vx = ux + DX[k], vy = uy + DY[k];
		if (!interior && (vx < 0 || vy < 0 || vx >= w || vy >= h)) {
			continue;
		}
		const int v = vy * w + vx;
		if (cost[v] < 0.0f) {
			continue; // agent cannot stand on v
		}
		// Diagonal: both orthogonal cells between u and v must be open.
		if (k >= 4 && (diag[uy * w + vx] || diag[vy * w + ux])) {
			continue;
		}
		const float nd = du + enter_u * LEN[k];
		if (nd < dist[v]) {
			dist[v] = nd;
			next_[static_cast<size_t>(v)] = u;
			push(nd, v);
		} else if (nd == dist[v]) {
			// Equal-cost tie: the parent popped first in (dist, cell) order wins. With the heap that
			// is always the current parent; with buckets (unsorted) this makes the result identical.
			const int p = next_[static_cast<size_t>(v)];
			if (p >= 0 && (du < dist[p] || (du == dist[p] && u < p))) {
				next_[static_cast<size_t>(v)] = u;
			}
		}
	}
}

void FlowField::search_heap(const float *cost, const uint8_t *diag) {
	const Later later;
	auto push = [&](float d, int v) {
		open_.push_back({ d, v });
		std::push_heap(open_.begin(), open_.end(), later);
	};
	while (!open_.empty()) {
		std::pop_heap(open_.begin(), open_.end(), later);
		const OpenItem top = open_.back();
		open_.pop_back();
		if (top.dist > dist_[static_cast<size_t>(top.cell)]) {
			continue; // stale entry
		}
		relax(top.cell, top.dist, cost, diag, push);
	}
}

// Dial-style bucket queue. Bucket width = half the cheapest edge, so expanding a node never pushes
// into its own bucket (even with float rounding): every node in the current bucket is final and
// the order inside a bucket does not matter (relax() breaks equal-cost ties like the heap would).
// The buckets form a ring sized for the most expensive edge.
void FlowField::search_buckets(const float *cost, const uint8_t *diag, float min_edge, float max_edge) {
	const float width = min_edge * 0.5f;
	const float inv = 1.0f / width;
	size_t ring = 16;
	while (static_cast<float>(ring) < max_edge * inv + 4.0f) {
		ring <<= 1;
	}
	if (buckets_.size() < ring) {
		buckets_.resize(ring);
	}
	const size_t mask = ring - 1;
	for (size_t i = 0; i < ring; ++i) {
		buckets_[i].clear();
	}
	// Goals can be far apart in distance (offsets); keep the ones beyond the ring window pending.
	std::sort(open_.begin(), open_.end(), [](const OpenItem &a, const OpenItem &b) { return Later()(b, a); });
	size_t pending = 0;
	size_t cur = open_.empty() ? 0 : static_cast<size_t>(open_[0].dist * inv);
	size_t queued = 0;
	auto bucket_of = [&](float d) { return static_cast<size_t>(d * inv); };
	auto push = [&](float d, int v) {
		buckets_[bucket_of(d) & mask].push_back({ d, v });
		++queued;
	};
	while (queued > 0 || pending < open_.size()) {
		while (pending < open_.size() && bucket_of(open_[pending].dist) < cur + ring) {
			push(open_[pending].dist, open_[pending].cell);
			++pending;
		}
		std::vector<OpenItem> &b = buckets_[cur & mask];
		if (b.empty()) {
			if (queued == 0 && pending < open_.size()) {
				cur = bucket_of(open_[pending].dist);
			} else {
				++cur;
			}
			continue;
		}
		// Pushes always land in later buckets, so `b` is not modified while it is expanded.
		for (size_t i = 0; i < b.size(); ++i) {
			const OpenItem top = b[i];
			if (top.dist > dist_[static_cast<size_t>(top.cell)]) {
				continue; // stale entry
			}
			relax(top.cell, top.dist, cost, diag, push);
		}
		queued -= b.size();
		b.clear();
		++cur;
	}
}

} // namespace dp
