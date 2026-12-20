#include "power.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace dp {

namespace {

// Uniform grid of carriers (generators + poles) with cell size = reach, so every carrier within
// reach of a point lies in the 3x3 cells around it. Dense counting-sort layout.
struct CarrierGrid {
	float x0 = 0.0f, y0 = 0.0f, inv = 1.0f;
	int gw = 1, gh = 1;
	std::vector<int> start; // gw*gh + 1
	std::vector<int> items;

	void build(const std::vector<PowerNode> &nodes, float reach) {
		float minx = 0.0f, miny = 0.0f, maxx = 0.0f, maxy = 0.0f;
		bool any = false;
		for (const PowerNode &n : nodes) {
			if (n.role == PowerRole::Consumer) {
				continue;
			}
			minx = any ? std::min(minx, n.x) : n.x;
			miny = any ? std::min(miny, n.y) : n.y;
			maxx = any ? std::max(maxx, n.x) : n.x;
			maxy = any ? std::max(maxy, n.y) : n.y;
			any = true;
		}
		x0 = minx;
		y0 = miny;
		// Cell size >= reach keeps the 3x3 neighbourhood exact; grow it if the nodes are spread so far
		// apart that the grid would be much larger than the node count.
		float cell = std::max(reach, 1e-3f);
		const float max_cells = std::max(1024.0f, 8.0f * static_cast<float>(nodes.size()));
		while (((maxx - minx) / cell + 1.0f) * ((maxy - miny) / cell + 1.0f) > max_cells) {
			cell *= 2.0f;
		}
		inv = 1.0f / cell;
		gw = static_cast<int>((maxx - minx) * inv) + 1;
		gh = static_cast<int>((maxy - miny) * inv) + 1;
		start.assign(static_cast<size_t>(gw * gh) + 1, 0);
		items.clear();
		if (!any) {
			return;
		}
		for (const PowerNode &n : nodes) {
			if (n.role != PowerRole::Consumer) {
				++start[static_cast<size_t>(cell_of(n.x, n.y)) + 1];
			}
		}
		for (size_t c = 1; c < start.size(); ++c) {
			start[c] += start[c - 1];
		}
		items.resize(static_cast<size_t>(start.back()));
		std::vector<int> fill(start.begin(), start.end() - 1);
		for (size_t i = 0; i < nodes.size(); ++i) {
			if (nodes[i].role != PowerRole::Consumer) {
				items[static_cast<size_t>(fill[static_cast<size_t>(cell_of(nodes[i].x, nodes[i].y))]++)] = static_cast<int>(i);
			}
		}
	}
	int clampi(int v, int hi) const { return v < 0 ? 0 : (v >= hi ? hi - 1 : v); }
	int cell_of(float x, float y) const {
		return clampi(static_cast<int>((y - y0) * inv), gh) * gw + clampi(static_cast<int>((x - x0) * inv), gw);
	}
	// Carrier indices in the 3x3 cells around (x, y), sorted ascending (= the old linear scan order).
	void near(float x, float y, std::vector<int> &out) const {
		out.clear();
		if (items.empty()) {
			return;
		}
		const int cx = static_cast<int>(std::floor((x - x0) * inv)), cy = static_cast<int>(std::floor((y - y0) * inv));
		for (int yy = std::max(cy - 1, 0); yy <= std::min(cy + 1, gh - 1); ++yy) {
			for (int xx = std::max(cx - 1, 0); xx <= std::min(cx + 1, gw - 1); ++xx) {
				const size_t c = static_cast<size_t>(yy * gw + xx);
				out.insert(out.end(), items.begin() + start[c], items.begin() + start[c + 1]);
			}
		}
		std::sort(out.begin(), out.end());
	}
};

} // namespace

std::vector<PowerLink> compute_power(std::vector<PowerNode> &nodes, float reach) {
	const size_t n = nodes.size();
	// Per-carrier reach (building levels: pylons span further). The bucket grid uses the longest.
	float max_reach = reach;
	for (const PowerNode &p : nodes) {
		if (p.role != PowerRole::Consumer) {
			max_reach = std::max(max_reach, std::max(p.reach, p.feed));
		}
	}
	auto reach_of = [&](size_t i) { return nodes[i].reach > 0.0f ? nodes[i].reach : reach; };
	auto feed_of = [&](size_t i) { return nodes[i].feed > 0.0f ? nodes[i].feed : reach_of(i); };
	auto link_r2 = [&](size_t a, size_t b) {
		const float r = std::max(reach_of(a), reach_of(b));
		return r * r;
	};
	std::deque<int> q;
	for (size_t i = 0; i < n; ++i) {
		nodes[i].connected = false;
		nodes[i].parent = -1;
		nodes[i].grid = -1;
		if (nodes[i].role == PowerRole::Generator && nodes[i].source_active) {
			nodes[i].connected = true;
			q.push_back(static_cast<int>(i));
		}
	}
	auto d2 = [&](size_t a, size_t b) {
		const float dx = nodes[a].x - nodes[b].x, dy = nodes[a].y - nodes[b].y;
		return dx * dx + dy * dy;
	};
	// Grid buckets instead of an all-pairs scan: O(n) for evenly spread poles. Candidates are visited
	// in ascending index order, so BFS parents, link order and tie-breaks match the old O(n^2) code.
	CarrierGrid grid;
	grid.build(nodes, max_reach);
	std::vector<int> cand;

	// BFS over carriers (generators + poles).
	while (!q.empty()) {
		const size_t u = static_cast<size_t>(q.front());
		q.pop_front();
		grid.near(nodes[u].x, nodes[u].y, cand);
		for (int vi : cand) {
			const size_t v = static_cast<size_t>(vi);
			if (nodes[v].connected) {
				continue;
			}
			if (nodes[v].role != PowerRole::Consumer && d2(u, v) <= link_r2(u, v)) {
				nodes[v].connected = true;
				nodes[v].parent = static_cast<int>(u);
				q.push_back(vi);
			}
		}
	}

	// Grid labels: flood fill over connected carriers within reach.
	int grids = 0;
	for (size_t i = 0; i < n; ++i) {
		if (nodes[i].role == PowerRole::Consumer || !nodes[i].connected || nodes[i].grid >= 0) {
			continue;
		}
		nodes[i].grid = grids;
		q.push_back(static_cast<int>(i));
		while (!q.empty()) {
			const size_t u = static_cast<size_t>(q.front());
			q.pop_front();
			grid.near(nodes[u].x, nodes[u].y, cand);
			for (int vi : cand) {
				const size_t v = static_cast<size_t>(vi);
				if (nodes[v].connected && nodes[v].grid < 0 && d2(u, v) <= link_r2(u, v)) {
					nodes[v].grid = grids;
					q.push_back(vi);
				}
			}
		}
		++grids;
	}

	std::vector<PowerLink> links;
	for (size_t a = 0; a < n; ++a) {
		if (nodes[a].role == PowerRole::Consumer) {
			continue;
		}
		grid.near(nodes[a].x, nodes[a].y, cand);
		for (int bi : cand) {
			const size_t b = static_cast<size_t>(bi);
			if (b <= a) {
				continue;
			}
			// Every carrier pair within reach is a link, sources included (generator, windmill,
			// battery): the drawn network is the real grid.
			if (d2(a, b) <= link_r2(a, b)) {
				links.push_back({ static_cast<int>(a), bi, nodes[a].connected && nodes[b].connected });
			}
		}
	}
	// Consumers: attach to the nearest carrier in reach, prefer connected ones.
	for (size_t c = 0; c < n; ++c) {
		if (nodes[c].role != PowerRole::Consumer) {
			continue;
		}
		int best = -1;
		float best_d = 0.0f;
		bool best_conn = false;
		grid.near(nodes[c].x, nodes[c].y, cand);
		for (int pi : cand) {
			const float dd = d2(c, static_cast<size_t>(pi));
			const float f = feed_of(static_cast<size_t>(pi));
			if (dd > f * f) {
				continue;
			}
			const bool conn = nodes[static_cast<size_t>(pi)].connected;
			if (best < 0 || (conn && !best_conn) || (conn == best_conn && dd < best_d)) {
				best = pi;
				best_d = dd;
				best_conn = conn;
			}
		}
		if (best >= 0) {
			nodes[c].connected = best_conn;
			nodes[c].parent = best;
			nodes[c].grid = best_conn ? nodes[static_cast<size_t>(best)].grid : -1;
			links.push_back({ best, static_cast<int>(c), best_conn });
		}
	}
	return links;
}

} // namespace dp
