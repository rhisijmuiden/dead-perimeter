#include "doctest.h"

#include <cstdint>
#include <vector>

#include "noise.h"
#include "power.h"

using namespace dp;

TEST_CASE("power reaches a consumer through a pole chain only") {
	std::vector<PowerNode> n(5);
	n[0] = { 0.0f, 0.0f, PowerRole::Generator };
	n[1] = { 10.0f, 0.0f, PowerRole::Pole };
	n[2] = { 20.0f, 0.0f, PowerRole::Pole };
	n[3] = { 30.0f, 0.0f, PowerRole::Consumer }; // 10 m from last pole
	n[4] = { 60.0f, 0.0f, PowerRole::Consumer }; // too far
	compute_power(n);
	CHECK(n[1].connected);
	CHECK(n[2].connected);
	CHECK(n[3].connected);
	CHECK_FALSE(n[4].connected);

	// Remove the middle pole: chain broken.
	n[2].x = 200.0f;
	compute_power(n);
	CHECK(n[1].connected);
	CHECK_FALSE(n[3].connected);

	// Generator without fuel powers nothing.
	n[2].x = 20.0f;
	n[0].source_active = false;
	compute_power(n);
	CHECK_FALSE(n[3].connected);
}

TEST_CASE("horde size formula") {
	CHECK(horde_size(0.0f, 1) == 10);
	CHECK(horde_size(30.0f, 1) == 46);
	CHECK(horde_size(30.0f, 3) == 78); // 46 * 1.7 = 78.2
	CHECK(horde_size(-50.0f, 1) == 8); // minimum
	CHECK(horde_size(100.0f, 3) == 221); // 130 * 1.7
}

TEST_CASE("noise rises fast and decays 5 per in-game hour") {
	NoiseLevel n;
	for (int i = 0; i < 60; ++i) {
		n.update(30.0f, 0.1f, 0.0f);
	}
	CHECK(n.level > 29.0f);
	n.update(0.0f, 1.0f, 2.0f); // two in-game hours of silence
	CHECK(n.level < 21.0f);
	CHECK(n.level > 18.0f);
}

namespace {

// The original O(n^2) implementation, kept as the reference for the grid-bucketed one.
std::vector<PowerLink> compute_power_reference(std::vector<PowerNode> &nodes, float reach) {
	const float r2 = reach * reach;
	const size_t n = nodes.size();
	std::vector<int> q;
	size_t head = 0;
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
	while (head < q.size()) {
		const size_t u = static_cast<size_t>(q[head++]);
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
			if (d2(a, b) <= r2) {
				links.push_back({ static_cast<int>(a), static_cast<int>(b), nodes[a].connected && nodes[b].connected });
			}
		}
	}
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

} // namespace

TEST_CASE("power: grid-bucketed network matches the all-pairs reference exactly") {
	uint32_t s = 777u;
	auto rnd = [&](float lo, float hi) {
		s = s * 1664525u + 1013904223u;
		return lo + (hi - lo) * static_cast<float>(s >> 8) / 16777216.0f;
	};
	for (int round = 0; round < 8; ++round) {
		const int count = 20 + round * 60;
		const float extent = 60.0f + static_cast<float>(round) * 60.0f;
		std::vector<PowerNode> a(static_cast<size_t>(count));
		for (PowerNode &n : a) {
			n.x = rnd(0.0f, extent);
			n.y = rnd(0.0f, extent);
			const float r = rnd(0.0f, 1.0f);
			n.role = r < 0.05f ? PowerRole::Generator : (r < 0.6f ? PowerRole::Pole : PowerRole::Consumer);
			n.source_active = rnd(0.0f, 1.0f) < 0.8f;
		}
		// Exact-reach distances and duplicate positions (ties).
		a[1] = a[0];
		a[2].x = a[0].x + POLE_REACH;
		a[2].y = a[0].y;
		std::vector<PowerNode> b = a;
		const std::vector<PowerLink> la = compute_power(a);
		const std::vector<PowerLink> lb = compute_power_reference(b, POLE_REACH);
		REQUIRE(la.size() == lb.size());
		int diff = 0;
		for (size_t i = 0; i < la.size(); ++i) {
			diff += (la[i].a != lb[i].a || la[i].b != lb[i].b || la[i].powered != lb[i].powered) ? 1 : 0;
		}
		for (size_t i = 0; i < a.size(); ++i) {
			diff += (a[i].connected != b[i].connected || a[i].parent != b[i].parent) ? 1 : 0;
		}
		CHECK(diff == 0);
	}
	// Far-apart nodes must not blow up the grid.
	std::vector<PowerNode> far(3);
	far[0] = { 0.0f, 0.0f, PowerRole::Generator };
	far[1] = { 1.0e6f, 1.0e6f, PowerRole::Pole };
	far[2] = { 5.0f, 0.0f, PowerRole::Consumer };
	compute_power(far);
	CHECK(far[2].connected);
	CHECK_FALSE(far[1].connected);
}

TEST_CASE("power: per-carrier reach, pair links at the longer reach, consumers within the feed") {
	std::vector<PowerNode> n(6);
	n[0] = { 0.0f, 0.0f, PowerRole::Generator };
	n[1] = { 10.0f, 0.0f, PowerRole::Pole }; // plain pole (call reach 12)
	n[2] = { 50.0f, 0.0f, PowerRole::Pole }; // HV pylon: 40 m from the pole, links at its 48 m
	n[2].reach = 48.0f;
	n[2].feed = 24.0f;
	n[3] = { 70.0f, 0.0f, PowerRole::Consumer }; // 20 m from the pylon: inside its feed
	n[4] = { 50.0f, 30.0f, PowerRole::Consumer }; // 30 m: outside the feed
	n[5] = { 95.0f, 0.0f, PowerRole::Pole }; // plain pole 45 m from the pylon: linked by the pylon's reach
	compute_power(n);
	CHECK(n[2].connected);
	CHECK(n[3].connected);
	CHECK(n[3].parent == 2);
	CHECK_FALSE(n[4].connected);
	CHECK(n[5].connected);
	CHECK(n[5].grid == n[0].grid);
	// Back to plain reach: the pylon is cut off.
	n[2].reach = 0.0f;
	n[2].feed = 0.0f;
	compute_power(n);
	CHECK_FALSE(n[2].connected);
	CHECK_FALSE(n[3].connected);
}
