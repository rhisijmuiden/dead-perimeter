#include "terrain.h"

#include <algorithm>
#include <cmath>

#include "rng.h"

namespace dp {

namespace {

uint32_t hash2(int x, int y, uint32_t seed) {
	uint32_t h = seed;
	h ^= static_cast<uint32_t>(x) * 0x27d4eb2du;
	h = (h << 13) | (h >> 19);
	h ^= static_cast<uint32_t>(y) * 0x165667b1u;
	h *= 0x85ebca6bu;
	h ^= h >> 16;
	h *= 0xc2b2ae35u;
	h ^= h >> 13;
	return h;
}

float lattice(int x, int y, uint32_t seed) {
	return static_cast<float>(hash2(x, y, seed) & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

// Value noise in [0,1].
float value_noise(float x, float y, uint32_t seed) {
	const float fx = std::floor(x);
	const float fy = std::floor(y);
	const int ix = static_cast<int>(fx);
	const int iy = static_cast<int>(fy);
	const float tx = smooth(x - fx);
	const float ty = smooth(y - fy);
	const float a = lattice(ix, iy, seed);
	const float b = lattice(ix + 1, iy, seed);
	const float c = lattice(ix, iy + 1, seed);
	const float d = lattice(ix + 1, iy + 1, seed);
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

float fbm(float x, float y, uint32_t seed, int octaves) {
	float sum = 0.0f, amp = 0.5f, norm = 0.0f;
	for (int i = 0; i < octaves; ++i) {
		sum += value_noise(x, y, seed + static_cast<uint32_t>(i) * 7919u) * amp;
		norm += amp;
		x *= 2.03f;
		y *= 2.03f;
		amp *= 0.5f;
	}
	return sum / norm;
}

float smoothstep(float e0, float e1, float v) {
	const float t = clampf((v - e0) / (e1 - e0), 0.0f, 1.0f);
	return smooth(t);
}

struct Polyline {
	std::vector<Vec2> pts; // in cell units
};

// Meandering line from one side of the map to the other. axis 0: left->right, 1: top->bottom.
Polyline meander(Rng &rng, int w, int h, int axis, float start_frac, float amp) {
	Polyline p;
	const int len = axis == 0 ? w : h;
	const int other = axis == 0 ? h : w;
	const float base = start_frac * static_cast<float>(other);
	const float f1 = rng.range(0.010f, 0.025f), f2 = rng.range(0.03f, 0.06f);
	const float p1 = rng.range(0.0f, 6.28f), p2 = rng.range(0.0f, 6.28f);
	for (int i = -4; i <= len + 4; i += 2) {
		const float t = static_cast<float>(i);
		const float off = base + amp * std::sin(t * f1 + p1) + amp * 0.35f * std::sin(t * f2 + p2);
		p.pts.push_back(axis == 0 ? Vec2{ t, off } : Vec2{ off, t });
	}
	return p;
}

// Squared distance from (x, y) to segment i (pts[i-1] -> pts[i]).
float seg_dist2(const Polyline &pl, size_t i, float x, float y) {
	const Vec2 a = pl.pts[i - 1], b = pl.pts[i];
	const float abx = b.x - a.x, aby = b.y - a.y;
	const float l2 = abx * abx + aby * aby;
	float t = l2 > 0.0f ? ((x - a.x) * abx + (y - a.y) * aby) / l2 : 0.0f;
	t = clampf(t, 0.0f, 1.0f);
	const float dx = a.x + abx * t - x, dy = a.y + aby * t - y;
	return dx * dx + dy * dy;
}

// Distance to a polyline, exact below `radius`: segments are bucketed (BUCKET cells) by their
// bounding box grown by `radius`, so a query only looks at the segments that can be that close.
// Below `radius` the nearest segment is always in the query's bucket and the result is the same
// float as a scan over all segments; at or beyond it the result is just some value >= radius.
struct PolylineIndex {
	static constexpr int BUCKET = 8;
	const Polyline *pl = nullptr;
	float radius = 0.0f;
	int bw = 0, bh = 0;
	std::vector<int> start; // bw*bh + 1
	std::vector<int> segs;

	void build(const Polyline &p, int w, int h, float r) {
		pl = &p;
		radius = r;
		bw = w / BUCKET + 2;
		bh = h / BUCKET + 2;
		std::vector<std::vector<int>> lists(static_cast<size_t>(bw * bh));
		for (size_t i = 1; i < p.pts.size(); ++i) {
			const Vec2 a = p.pts[i - 1], b = p.pts[i];
			const int x0 = bucket(std::min(a.x, b.x) - r, bw), x1 = bucket(std::max(a.x, b.x) + r, bw);
			const int y0 = bucket(std::min(a.y, b.y) - r, bh), y1 = bucket(std::max(a.y, b.y) + r, bh);
			for (int by = y0; by <= y1; ++by) {
				for (int bx = x0; bx <= x1; ++bx) {
					lists[static_cast<size_t>(by * bw + bx)].push_back(static_cast<int>(i));
				}
			}
		}
		start.assign(lists.size() + 1, 0);
		segs.clear();
		for (size_t k = 0; k < lists.size(); ++k) {
			segs.insert(segs.end(), lists[k].begin(), lists[k].end());
			start[k + 1] = static_cast<int>(segs.size());
		}
	}
	static int bucket(float v, int n) {
		const int b = static_cast<int>(std::floor(v / static_cast<float>(BUCKET)));
		return b < 0 ? 0 : (b >= n ? n - 1 : b);
	}
	float dist(float x, float y) const {
		const size_t k = static_cast<size_t>(bucket(y, bh) * bw + bucket(x, bw));
		float best = 1e9f;
		for (int j = start[k]; j < start[k + 1]; ++j) {
			best = std::min(best, seg_dist2(*pl, static_cast<size_t>(segs[static_cast<size_t>(j)]), x, y));
		}
		return best < 1e9f ? std::sqrt(best) : radius;
	}
};

} // namespace

float TerrainMap::cell_height(int x, int y) const {
	return 0.25f * (corner(x, y) + corner(x + 1, y) + corner(x, y + 1) + corner(x + 1, y + 1));
}

float TerrainMap::height_at(float px, float py) const {
	const float gx = clampf(px / CELL, 0.0f, static_cast<float>(w) - 0.001f);
	const float gy = clampf(py / CELL, 0.0f, static_cast<float>(h) - 0.001f);
	const int ix = static_cast<int>(gx), iy = static_cast<int>(gy);
	const float tx = gx - static_cast<float>(ix), ty = gy - static_cast<float>(iy);
	const float a = corner(ix, iy), b = corner(ix + 1, iy), c = corner(ix, iy + 1), d = corner(ix + 1, iy + 1);
	return (a + (b - a) * tx) * (1.0f - ty) + (c + (d - c) * tx) * ty;
}

bool TerrainMap::clear_trees(int x, int y) {
	const int c = idx(x, y);
	bool any = false;
	// generate_terrain pushes trees in cell order: the cell's trees are one run (binary search
	// instead of a pass over every tree; forest clearing calls this per felled cell).
	auto it = std::lower_bound(trees.begin(), trees.end(), c, [](const Tree &t, int cell) { return t.cell < cell; });
	for (; it != trees.end() && it->cell == c; ++it) {
		any = any || it->alive;
		it->alive = false;
	}
	if (cells[static_cast<size_t>(c)] == Terrain::Forest) {
		cells[static_cast<size_t>(c)] = Terrain::Grass;
	}
	return any;
}

void generate_terrain(TerrainMap &map, uint64_t seed, int w, int h) {
	Rng rng(seed);
	const uint32_t s32 = static_cast<uint32_t>(seed ^ (seed >> 32));
	map.w = w;
	map.h = h;
	map.cells.assign(static_cast<size_t>(w * h), Terrain::Grass);
	map.bridge.assign(static_cast<size_t>(w * h), 0);
	map.corner_h.assign(static_cast<size_t>((w + 1) * (h + 1)), 0.0f);
	map.houses.clear();
	map.trees.clear();

	// --- Water features: one river crossing the map away from the centre, one lake.
	const int river_axis = rng.range_i(0, 1);
	const float river_frac = rng.chance(0.5f) ? rng.range(0.15f, 0.3f) : rng.range(0.7f, 0.85f);
	const Polyline river = meander(rng, w, h, river_axis, river_frac, rng.range(8.0f, 18.0f));
	const float river_half = rng.range(2.0f, 3.2f);
	// Balance pass 3 (bigger map): a second river on the far side of the base, same axis, so both
	// roads that cross them get a bridge (two chokepoints). Only on maps of 320+ cells.
	const bool two_rivers = std::min(w, h) >= 320;
	const float river2_frac = river_frac < 0.5f ? rng.range(0.72f, 0.86f) : rng.range(0.14f, 0.28f);
	const Polyline river2 = two_rivers ? meander(rng, w, h, river_axis, river2_frac, rng.range(8.0f, 18.0f)) : Polyline();
	const float river2_half = rng.range(1.8f, 2.8f);
	Vec2 lake{ rng.range(0.2f, 0.8f) * static_cast<float>(w), rng.range(0.2f, 0.8f) * static_cast<float>(h) };
	// Keep the lake out of the central build area.
	if (std::fabs(lake.x - w * 0.5f) < 40.0f && std::fabs(lake.y - h * 0.5f) < 40.0f) {
		lake.x = lake.x < w * 0.5f ? lake.x - 40.0f : lake.x + 40.0f;
	}
	const float lake_r = rng.range(7.0f, 13.0f);

	// Signed distance to water surface edge (cells), sampled at corners. Its users only tell values
	// apart below 3 (bank smoothstep -1.5..3; water < 0, sand < 1.3), so the river distance only has
	// to be exact below river_half + 3 (one cell of slack on top).
	PolylineIndex river_index, river2_index;
	river_index.build(river, w, h, river_half + 4.0f);
	if (two_rivers) {
		river2_index.build(river2, w, h, river2_half + 4.0f);
	}
	auto water_dist = [&](float x, float y) {
		float dr = river_index.dist(x, y) - river_half;
		if (two_rivers) {
			dr = std::min(dr, river2_index.dist(x, y) - river2_half);
		}
		const float lx = x - lake.x, ly = y - lake.y;
		const float wobble = (value_noise(x * 0.15f, y * 0.15f, s32 + 11u) - 0.5f) * 0.5f * lake_r;
		const float dl = std::sqrt(lx * lx + ly * ly) - (lake_r + wobble);
		return std::min(dr, dl);
	};

	// --- Heights at corners.
	for (int y = 0; y <= h; ++y) {
		for (int x = 0; x <= w; ++x) {
			const float fx = static_cast<float>(x), fy = static_cast<float>(y);
			const float d = water_dist(fx - 0.0f, fy - 0.0f);
			const float hills = fbm(fx / 60.0f, fy / 60.0f, s32 + 1u, 4) * 9.0f + fbm(fx / 14.0f, fy / 14.0f, s32 + 2u, 2) * 0.8f;
			const float land = 0.5f + hills - 3.0f;
			const float base = std::max(land, 0.6f);
			// Banks: the surface crosses the water level ~0.75 cells outside the water cells.
			const float k = smoothstep(-1.5f, 3.0f, d);
			map.corner_h[static_cast<size_t>(y * (w + 1) + x)] = -1.1f + (base + 1.1f) * k;
		}
	}

	// --- Cell types from water distance at the cell centre.
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const float d = water_dist(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
			Terrain t = Terrain::Grass;
			if (d < 0.0f) {
				t = Terrain::Water;
			} else if (d < 1.3f) {
				t = Terrain::Sand;
			} else {
				const float f = fbm(static_cast<float>(x) / 22.0f, static_cast<float>(y) / 22.0f, s32 + 3u, 3);
				if (f > 0.58f) {
					t = Terrain::Forest;
				}
			}
			map.cells[static_cast<size_t>(map.idx(x, y))] = t;
		}
	}

	// --- Roads: one crossing the river (bridge), one along it. They pass near the centre.
	std::vector<Polyline> roads;
	roads.push_back(meander(rng, w, h, 1 - river_axis, rng.range(0.42f, 0.58f), rng.range(4.0f, 10.0f)));
	roads.push_back(meander(rng, w, h, river_axis, rng.range(0.38f, 0.62f), rng.range(6.0f, 14.0f)));
	for (const Polyline &road : roads) {
		for (size_t i = 1; i < road.pts.size(); ++i) {
			const Vec2 a = road.pts[i - 1], b = road.pts[i];
			for (int s = 0; s <= 8; ++s) {
				const float t = static_cast<float>(s) / 8.0f;
				const float px = a.x + (b.x - a.x) * t, py = a.y + (b.y - a.y) * t;
				for (int oy = -1; oy <= 1; ++oy) {
					for (int ox = -1; ox <= 1; ++ox) {
						const int cx = static_cast<int>(std::floor(px)) + ox, cy = static_cast<int>(std::floor(py)) + oy;
						if (!map.in_bounds(cx, cy)) {
							continue;
						}
						const float ddx = static_cast<float>(cx) + 0.5f - px, ddy = static_cast<float>(cy) + 0.5f - py;
						if (ddx * ddx + ddy * ddy > 1.3f) {
							continue;
						}
						const size_t ci = static_cast<size_t>(map.idx(cx, cy));
						if (map.cells[ci] == Terrain::Water) {
							map.bridge[ci] = 1;
						}
						map.cells[ci] = Terrain::Road;
					}
				}
			}
		}
	}

	// --- Villages: houses next to the roads, never inside the start area around the centre.
	constexpr int START_CLEAR_R = 28;
	// Houses next to the roads (4 on a 256 map, more on bigger maps: same density).
	const int villages = std::max(4, static_cast<int>(4.0f * static_cast<float>(w * h) / (256.0f * 256.0f) + 0.5f));
	for (int v = 0; v < villages; ++v) {
		const Polyline &road = roads[static_cast<size_t>(v % 2)];
		const Vec2 anchor = road.pts[static_cast<size_t>(rng.range_i(10, static_cast<int>(road.pts.size()) - 10))];
		const int count = rng.range_i(3, 7);
		for (int i = 0, tries = 0; i < count && tries < 60; ++tries) {
			House hs;
			hs.w = rng.range_i(3, 5);
			hs.h = rng.range_i(3, 5);
			hs.x = static_cast<int>(anchor.x) + rng.range_i(-14, 14);
			hs.y = static_cast<int>(anchor.y) + rng.range_i(-14, 14);
			hs.roof_height = rng.range(1.5f, 2.6f);
			hs.color_seed = static_cast<uint32_t>(rng.next());
			bool ok = hs.x > 2 && hs.y > 2 && hs.x + hs.w < w - 2 && hs.y + hs.h < h - 2;
			// Keep the start area clear: the command post goes near the centre and needs room
			// for a first wall ring (more villages on a bigger map made this collide).
			const int hcx = hs.x + hs.w / 2 - w / 2, hcy = hs.y + hs.h / 2 - h / 2;
			if (hcx * hcx + hcy * hcy < START_CLEAR_R * START_CLEAR_R) {
				ok = false;
			}
			// Need a free margin of 1 cell around the house (no road/water/house).
			for (int y = hs.y - 1; ok && y <= hs.y + hs.h; ++y) {
				for (int x = hs.x - 1; ok && x <= hs.x + hs.w; ++x) {
					const Terrain t = map.at(x, y);
					if (t == Terrain::Water || t == Terrain::Road || t == Terrain::House) {
						ok = false;
					}
				}
			}
			if (!ok) {
				continue;
			}
			for (int y = hs.y; y < hs.y + hs.h; ++y) {
				for (int x = hs.x; x < hs.x + hs.w; ++x) {
					map.cells[static_cast<size_t>(map.idx(x, y))] = Terrain::House;
				}
			}
			map.houses.push_back(hs);
			++i;
		}
	}

	// --- Trees on forest cells.
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			if (map.at(x, y) != Terrain::Forest) {
				continue;
			}
			const int n = rng.chance(0.35f) ? 2 : 1;
			for (int i = 0; i < n; ++i) {
				Tree t;
				t.x = (static_cast<float>(x) + rng.range(0.2f, 0.8f)) * CELL;
				t.y = (static_cast<float>(y) + rng.range(0.2f, 0.8f)) * CELL;
				t.scale = rng.range(0.75f, 1.35f);
				t.cell = map.idx(x, y);
				map.trees.push_back(t);
			}
		}
	}

	// Bridges: raise road cells over water into a causeway so the road stays dry.
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			if (!map.bridge[static_cast<size_t>(map.idx(x, y))]) {
				continue;
			}
			for (int oy = 0; oy <= 1; ++oy) {
				for (int ox = 0; ox <= 1; ++ox) {
					float &c = map.corner_h[static_cast<size_t>((y + oy) * (w + 1) + x + ox)];
					c = std::max(c, 0.7f);
				}
			}
		}
	}

	// Flatten under houses and roads a bit so boxes sit nicely.
	for (const House &hs : map.houses) {
		float avg = 0.0f;
		int n = 0;
		for (int y = hs.y; y <= hs.y + hs.h; ++y) {
			for (int x = hs.x; x <= hs.x + hs.w; ++x) {
				avg += map.corner(x, y);
				++n;
			}
		}
		avg /= static_cast<float>(n);
		for (int y = hs.y; y <= hs.y + hs.h; ++y) {
			for (int x = hs.x; x <= hs.x + hs.w; ++x) {
				map.corner_h[static_cast<size_t>(y * (w + 1) + x)] = avg;
			}
		}
	}
}

} // namespace dp
