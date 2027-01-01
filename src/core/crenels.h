// Dead Perimeter core: where a soldier on a wall walkway stands to fire. Pure geometry, no Godot,
// no gameplay effect (the sim keeps the soldier's own position for range, line of sight and hits);
// the renderer (dp_world_render.cpp update_soldiers) draws the shooter at the spot returned here.
//
// Every wall cell draws a raised block at its centre (the wall "node": the tier 7 pilaster, the
// tier 4 corner log, the tier 6 scaffold standard), so along a wall these merlons repeat every
// cell with a gap (crenel) between them at the cell edges. A shooter must stand in a gap, never
// inside a merlon, and the line of his shot (seen from above) must not cross one either.
#pragma once

#include <algorithm>
#include <cmath>

namespace dp {

struct CrenelSpec {
	float merlon = 0.0f; // half length along the wall of the block at each node; 0 = no merlons
	float clear = 0.0f; // the shooter's body / rifle clearance from a merlon's side
	// The block's extent across the wall, inward positive (towards the base): outer and inner face.
	float n_out = 0.0f, n_in = 0.0f;
};

// Per wall tier, matching dp_walls.cpp (t4_node, t6_seg scaffold standard, t7_node). Tiers without
// a walkway have no firing spot on the wall and return an empty spec.
inline CrenelSpec crenel_spec(int tier) {
	switch (tier) {
		case 4:
			return { 0.2f, 0.3f, -0.2f, 0.2f }; // corner log r 0.2 on the wall line
		case 6:
			return { 0.03f, 0.3f, 0.52f, 0.58f }; // scaffold standard at 0.55 inside the slab
		case 7:
			return { 0.47f, 0.35f, -0.47f, 0.44f }; // pilaster +-0.47, coping to 0.44
		default:
			return {};
	}
}

struct CrenelSpot {
	float s = 0.0f; // along-wall offset from the node the soldier belongs to
	bool clear = true; // the shot's line passes no merlon from here
	bool in_gap = true; // the spot is in a gap (false: no gap on the walkway, s only clamped to it)
};

namespace crenel_detail {

// Best spot in the gap [g0, g0 + period] (nodes at both ends), closest to s.
// s_lo..s_hi: the walkway (it ends at a wall end or gate).
inline CrenelSpot fit(const CrenelSpec &c, float period, float g0, float s, float n_f, float ts, float tn, float m, float s_lo, float s_hi) {
	float lo = g0 + m + c.clear, hi = g0 + period - m - c.clear;
	if (lo > hi) {
		lo = hi = g0 + period * 0.5f;
	}
	lo = std::max(lo, s_lo);
	hi = std::min(hi, s_hi);
	CrenelSpot r;
	if (lo > hi) {
		r.s = std::clamp(s, s_lo, s_hi);
		r.clear = r.in_gap = false;
		return r;
	}
	r.s = std::clamp(s, lo, hi);
	// Seen from above the shot runs from the spot (s, n_f) to the target (ts, tn). Where it is
	// inside the merlons' band (n_out..n_in, across the wall) it is at lerp(s, ts, w), and there it
	// must stay inside the gap: linear in s, so the two ends of that stretch bound it.
	const float dn = n_f - tn;
	const float n1 = std::max(std::min(n_f, tn), c.n_out), n2 = std::min(std::max(n_f, tn), c.n_in);
	if (n1 > n2 || std::fabs(dn) < 1e-4f) {
		return r; // the shot never crosses the band (or goes straight up / down)
	}
	const float gl = g0 + m, gh = g0 + period - m;
	float l = lo, h = hi;
	for (float n : { n1, n2 }) {
		const float w = std::clamp((n_f - n) / dn, 0.0f, 1.0f);
		if (w > 0.999f) {
			if (ts < gl || ts > gh) {
				l = 1.0f;
				h = 0.0f; // the target itself is behind a merlon's face
			}
			continue;
		}
		l = std::max(l, (gl - ts * w) / (1.0f - w));
		h = std::min(h, (gh - ts * w) / (1.0f - w));
	}
	if (l <= h) {
		r.s = std::clamp(r.s, l, h);
	} else {
		r.clear = false;
	}
	return r;
}

} // namespace crenel_detail

// Firing spot along the wall. s: the soldier's along-wall offset from a node (merlons at every
// multiple of `period`); n_f: how far inward of the wall line he stands to fire; (ts, tn): the
// target in the same frame (tn < 0 = outside the wall); pref (+1 / -1) breaks a tie when he
// stands exactly on a node with the target straight out. merlon_scale widens the merlon (a
// square pilaster seen along a 45 degree wall). He keeps to the gap he is in (off a merlon: the
// nearest gap, the target's side on a tie); if the shot from there would pass a merlon he moves
// along the gap, and if no spot in it clears, one gap on towards the target. s_lo..s_hi bound
// the walkway (a wall end, a gate); with no gap on it he stays where he is (clamped to it).
inline CrenelSpot crenel_spot(const CrenelSpec &c, float period, float s, float n_f, float ts, float tn, int pref, float s_lo, float s_hi,
		float merlon_scale = 1.0f) {
	CrenelSpot r;
	r.s = s;
	if (c.merlon <= 0.0f || period <= 0.0f || s_lo > s_hi) {
		return r;
	}
	const float m = c.merlon * merlon_scale;
	const float node = std::round(s / period) * period;
	float dir;
	if (s - node > 1e-4f) {
		dir = 1.0f;
	} else if (s - node < -1e-4f) {
		dir = -1.0f;
	} else if (std::fabs(ts - s) > 1e-3f) {
		dir = ts > s ? 1.0f : -1.0f;
	} else {
		dir = pref < 0 ? -1.0f : 1.0f;
	}
	const float g0 = dir > 0.0f ? node : node - period;
	r = crenel_detail::fit(c, period, g0, s, n_f, ts, tn, m, s_lo, s_hi);
	if (!r.in_gap) {
		// This gap is off the walkway (a wall end): the one on the other side of the node.
		const CrenelSpot r2 = crenel_detail::fit(c, period, dir > 0.0f ? node - period : node, s, n_f, ts, tn, m, s_lo, s_hi);
		return r2.in_gap ? r2 : r;
	}
	if (!r.clear) {
		const float step = ts > r.s ? period : -period;
		const CrenelSpot r2 = crenel_detail::fit(c, period, g0 + step, r.s, n_f, ts, tn, m, s_lo, s_hi);
		if (r2.clear) {
			return r2;
		}
	}
	return r;
}

} // namespace dp
