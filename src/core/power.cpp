#include "power.h"

#include <deque>

namespace dp {

std::vector<PowerLink> compute_power(std::vector<PowerNode> &nodes, float reach) {
	const float r2 = reach * reach;
	const size_t n = nodes.size();
	std::deque<int> q;
	for (size_t i = 0; i < n; ++i) {
		nodes[i].connected = false;
		nodes[i].parent = -1;
		if (nodes[i].role == PowerRole::Generator && nodes[i].source_active) {
			nodes[i].connected = true;
			q.push_back(static_cast<int>(i));
		}
	}
	auto d2 = [&](size_t a, size_t b) {
		const float dx = nodes[a].x - nodes[b].x, dy = nodes[a].y - nodes[b].y;
		return dx * dx + dy * dy;
	};
	// BFS over carriers (generators + poles). TODO(DevPiet): O(n^2) neighbour scan, fine for < few hundred poles.
	while (!q.empty()) {
		const size_t u = static_cast<size_t>(q.front());
		q.pop_front();
		for (size_t v = 0; v < n; ++v) {
			if (nodes[v].connected || nodes[v].role == PowerRole::Consumer) {
				continue;
			}
			if (d2(u, v) <= r2) {
				nodes[v].connected = true;
				nodes[v].parent = static_cast<int>(u);
				q.push_back(static_cast<int>(v));
			}
		}
	}

	std::vector<PowerLink> links;
	for (size_t a = 0; a < n; ++a) {
		if (nodes[a].role == PowerRole::Consumer) {
			continue;
		}
		for (size_t b = a + 1; b < n; ++b) {
			if (nodes[b].role == PowerRole::Consumer) {
				continue;
			}
			// Generator-generator pairs are not drawn as lines.
			if (nodes[a].role == PowerRole::Generator && nodes[b].role == PowerRole::Generator) {
				continue;
			}
			if (d2(a, b) <= r2) {
				links.push_back({ static_cast<int>(a), static_cast<int>(b), nodes[a].connected && nodes[b].connected });
			}
		}
	}
	// Consumers: attach to the nearest carrier in reach, prefer connected ones.
	for (size_t c = 0; c < n; ++c) {
		if (nodes[c].role != PowerRole::Consumer) {
			continue;
		}
		int best = -1;
		float best_d = r2 + 1.0f;
		bool best_conn = false;
		for (size_t p = 0; p < n; ++p) {
			if (nodes[p].role == PowerRole::Consumer) {
				continue;
			}
			const float dd = d2(c, p);
			if (dd > r2) {
				continue;
			}
			const bool conn = nodes[p].connected;
			if (best < 0 || (conn && !best_conn) || (conn == best_conn && dd < best_d)) {
				best = static_cast<int>(p);
				best_d = dd;
				best_conn = conn;
			}
		}
		if (best >= 0) {
			nodes[c].connected = best_conn;
			nodes[c].parent = best;
			links.push_back({ best, static_cast<int>(c), best_conn });
		}
	}
	return links;
}

} // namespace dp
