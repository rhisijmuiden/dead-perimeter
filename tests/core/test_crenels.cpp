// Crenel firing spots (src/core/crenels.h, docs/ARCHITECTURE.md "Soldier animation (VAT)" / wall
// placement): a shooter on a walkway stands in a gap between the merlons at the wall nodes, never
// inside one, and moves along the wall until the shot's line clears them.
#include "doctest.h"

#include <cmath>

#include "crenels.h"
#include "types.h"

using namespace dp;

namespace {

constexpr float BIG = 1e9f;

// Distance from s to the nearest merlon node (nodes every `period`).
float to_node(float s, float period) {
	return std::fabs(s - std::round(s / period) * period);
}

// Does the plan-view line from the spot (s, n_f) to the target (ts, tn) cross a merlon's footprint?
bool crosses_merlon(const CrenelSpec &c, float period, float s, float n_f, float ts, float tn, float mscale = 1.0f) {
	const float m = c.merlon * mscale;
	for (int k = 0; k <= 200; ++k) {
		const float f = static_cast<float>(k) / 200.0f;
		const float ps = s + (ts - s) * f, pn = n_f + (tn - n_f) * f;
		if (pn <= c.n_in && pn >= c.n_out && to_node(ps, period) < m - 1e-4f) {
			return true;
		}
	}
	return false;
}

} // namespace

TEST_CASE("crenels: tiers with a walkway have merlons, the others none") {
	CHECK(crenel_spec(4).merlon > 0.0f);
	CHECK(crenel_spec(6).merlon > 0.0f);
	CHECK(crenel_spec(7).merlon > 0.0f);
	for (int t : { 0, 1, 2, 3, 5, 8 }) {
		CHECK(crenel_spec(t).merlon == 0.0f);
		const CrenelSpot sp = crenel_spot(crenel_spec(t), CELL, 0.1f, 0.4f, 0.0f, -10.0f, 1, -BIG, BIG);
		CHECK(sp.s == doctest::Approx(0.1f)); // unchanged
	}
}

TEST_CASE("crenels: a soldier on a node steps into the nearest gap, one in a gap stays") {
	const CrenelSpec c = crenel_spec(7);
	const float lo = c.merlon + c.clear;
	// Exactly on the node, target straight out: the tie-break side.
	CHECK(crenel_spot(c, CELL, 0.0f, 0.62f, 0.0f, -8.0f, 1, -BIG, BIG).s == doctest::Approx(lo));
	CHECK(crenel_spot(c, CELL, 0.0f, 0.62f, 0.0f, -8.0f, -1, -BIG, BIG).s == doctest::Approx(-lo));
	// On the node, target off to one side: that side.
	CHECK(crenel_spot(c, CELL, 0.0f, 0.62f, -3.0f, -8.0f, 1, -BIG, BIG).s < -lo + 1e-4f);
	// Off centre on the merlon: the nearest gap (two soldiers sharing a cell split up).
	CHECK(crenel_spot(c, CELL, -0.3f, 0.62f, 0.0f, -8.0f, 1, -BIG, BIG).s == doctest::Approx(-lo));
	CHECK(crenel_spot(c, CELL, 0.3f, 0.62f, 0.0f, -8.0f, -1, -BIG, BIG).s == doctest::Approx(lo));
	// Already in a gap with a clear shot: no move.
	CHECK(crenel_spot(c, CELL, 1.0f, 0.62f, 1.0f, -8.0f, 1, -BIG, BIG).s == doctest::Approx(1.0f));
	CHECK(crenel_spot(c, CELL, -0.9f, 0.36f, -0.9f, -3.0f, 1, -BIG, BIG).s == doctest::Approx(-0.9f));
}

TEST_CASE("crenels: never inside a merlon, and the shot clears whenever a spot can") {
	for (int tier : { 4, 6, 7 }) {
		const CrenelSpec c = crenel_spec(tier);
		for (float mscale : { 1.0f, 1.41421356f }) {
			const float period = mscale > 1.0f ? CELL * 1.41421356f : CELL;
			int cleared = 0, total = 0;
			for (int is = -13; is <= 13; ++is) {
				const float s = static_cast<float>(is) * 0.1f;
				for (float n_f : { 0.36f, 0.62f, 0.92f }) {
					for (float ts : { -6.0f, -2.0f, -0.5f, 0.0f, 0.7f, 2.5f, 7.0f }) {
						for (float tn : { -1.0f, -3.0f, -12.0f, 2.0f }) {
							const CrenelSpot sp = crenel_spot(c, period, s, n_f, ts, tn, is >= 0 ? 1 : -1, -BIG, BIG, mscale);
							REQUIRE(sp.in_gap);
							CHECK(to_node(sp.s, period) >= c.merlon * mscale + c.clear - 1e-4f);
							// It stays within one cell-and-a-bit of where it was (a nudge, not a walk).
							CHECK(std::fabs(sp.s - s) <= period * 1.5f + 1e-4f);
							++total;
							if (sp.clear) {
								++cleared;
								CHECK_FALSE(crosses_merlon(c, period, sp.s, n_f, ts, tn, mscale));
							}
						}
					}
				}
			}
			// Only grazing shots nearly along the wall cannot clear.
			CHECK(cleared > total * 3 / 4);
		}
	}
}

TEST_CASE("crenels: a steep shot towards the merlon side nudges the soldier along the gap") {
	const CrenelSpec c = crenel_spec(7);
	// In the gap right of the node (s = 0.8), stepped up to the parapet, firing down and back
	// towards the node side: from 0.8 the line would pass the merlon, so he moves further out.
	const float s0 = 0.8f, n_f = 0.36f, ts = -0.6f, tn = -1.5f;
	REQUIRE(crosses_merlon(c, CELL, s0, n_f, ts, tn));
	const CrenelSpot sp = crenel_spot(c, CELL, s0, n_f, ts, tn, 1, -BIG, BIG);
	CHECK(sp.clear);
	CHECK_FALSE(crosses_merlon(c, CELL, sp.s, n_f, ts, tn));
	CHECK(to_node(sp.s, CELL) >= c.merlon + c.clear - 1e-4f);
	// A grazing shot that cannot clear in this gap: one gap on, towards the target.
	const CrenelSpot far = crenel_spot(c, CELL, 0.8f, 0.62f, 6.0f, -0.9f, 1, -BIG, BIG);
	CHECK(far.s >= 0.8f);
}

TEST_CASE("crenels: the walkway's ends bound the spot") {
	const CrenelSpec c = crenel_spec(7);
	// Wall end right of this cell (walkway to s = 0.7): the gap on the right is off the boards,
	// so the one on the left.
	const CrenelSpot sp = crenel_spot(c, CELL, 0.2f, 0.62f, 0.0f, -8.0f, 1, -BIG, 0.7f);
	CHECK(sp.in_gap);
	CHECK(sp.s <= -(c.merlon + c.clear) + 1e-4f);
	// A corner arm (walkway only at s >= 0): never behind the corner node.
	const CrenelSpot arm = crenel_spot(c, CELL, 0.0f, 0.62f, -5.0f, -8.0f, -1, 0.0f, BIG);
	CHECK(arm.s >= c.merlon + c.clear - 1e-4f);
	// A single cell with both ends closed: no gap, it stays on the boards.
	const CrenelSpot lone = crenel_spot(c, CELL, 0.1f, 0.62f, 0.0f, -8.0f, 1, -0.7f, 0.7f);
	CHECK_FALSE(lone.in_gap);
	CHECK(lone.s == doctest::Approx(0.1f));
}
