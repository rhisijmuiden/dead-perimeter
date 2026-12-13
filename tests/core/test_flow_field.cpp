#include "doctest.h"

#include <vector>

#include "flow_field.h"

using namespace dp;

namespace {

struct Grid {
	int w, h;
	std::vector<float> cost;
	std::vector<uint8_t> diag;
	Grid(int pw, int ph) : w(pw), h(ph), cost(static_cast<size_t>(pw * ph), 1.0f), diag(static_cast<size_t>(pw * ph), 0) {}
	int id(int x, int y) const { return y * w + x; }
	void wall(int x, int y, float c) {
		cost[static_cast<size_t>(id(x, y))] = c;
		diag[static_cast<size_t>(id(x, y))] = 1;
	}
	void water(int x, int y) {
		cost[static_cast<size_t>(id(x, y))] = -1.0f;
		diag[static_cast<size_t>(id(x, y))] = 1;
	}
};

// Follows next() from start; returns visited cells (stops at goal or after limit).
std::vector<int> walk(const FlowField &f, int start) {
	std::vector<int> path{ start };
	int c = start;
	for (int i = 0; i < 1000 && f.next(c) >= 0; ++i) {
		c = f.next(c);
		path.push_back(c);
	}
	return path;
}

bool contains(const std::vector<int> &v, int x) {
	for (int e : v) {
		if (e == x) {
			return true;
		}
	}
	return false;
}

} // namespace

TEST_CASE("flow field routes around a wall with a gap") {
	Grid g(20, 20);
	// Vertical wall at x=10 from y=0..16, gap at y=17..19 is open. High cost so detour is cheaper.
	for (int y = 0; y <= 16; ++y) {
		g.wall(10, y, 1000.0f);
	}
	FlowField f;
	f.compute(g.w, g.h, g.cost, g.diag, { { g.id(15, 2), 0.0f } });
	const std::vector<int> path = walk(f, g.id(2, 2));
	CHECK(path.back() == g.id(15, 2));
	for (int y = 0; y <= 16; ++y) {
		CHECK_FALSE(contains(path, g.id(10, y)));
	}
}

TEST_CASE("flow field prefers the weakest wall section of a closed ring") {
	Grid g(30, 30);
	// Square ring around the goal, x/y 10..20. All walls cost 21 except one weak cell.
	for (int i = 10; i <= 20; ++i) {
		g.wall(i, 10, 21.0f);
		g.wall(i, 20, 21.0f);
		g.wall(10, i, 21.0f);
		g.wall(20, i, 21.0f);
	}
	g.wall(10, 17, 3.0f); // damaged section on the west side, off the straight line
	FlowField f;
	f.compute(g.w, g.h, g.cost, g.diag, { { g.id(15, 15), 0.0f } });
	const std::vector<int> path = walk(f, g.id(2, 15));
	CHECK(path.back() == g.id(15, 15));
	CHECK(contains(path, g.id(10, 17)));
}

TEST_CASE("flow field never crosses water and no diagonal slipping between diagonal walls") {
	Grid g(20, 20);
	for (int y = 0; y < 20; ++y) {
		if (y != 5) {
			g.water(8, y);
		}
	}
	FlowField f;
	f.compute(g.w, g.h, g.cost, g.diag, { { g.id(15, 15), 0.0f } });
	const std::vector<int> path = walk(f, g.id(2, 15));
	CHECK(path.back() == g.id(15, 15));
	CHECK(contains(path, g.id(8, 5))); // the only crossing
	for (int y = 0; y < 20; ++y) {
		if (y != 5) {
			CHECK_FALSE(contains(path, g.id(8, y)));
		}
	}

	// Diagonal wall line from (0,9) to (9,0) fully separates the corner (0,0).
	Grid d(12, 12);
	for (int i = 0; i < 10; ++i) {
		d.water(i, 9 - i);
	}
	FlowField f2;
	f2.compute(d.w, d.h, d.cost, d.diag, { { d.id(10, 10), 0.0f } });
	CHECK_FALSE(f2.reachable(d.id(1, 1)));
	CHECK(f2.reachable(d.id(11, 0)));
}
