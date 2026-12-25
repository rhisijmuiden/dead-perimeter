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

namespace {

constexpr int STATION_W = 6, STATION_D = 5; // cells along the road / away from it (2 of them the shop)
constexpr int STATION_KEEP_R = 48; // cells from the map centre: room for the base
constexpr int STATION_APART = 60; // cells between two stations
constexpr float STATION_MAX_STEP = 1.0f; // metres of height difference in the plot

// Map cell of plot cell (u along the road, v away from it; v 0 = next to the road).
void station_cell(const PetrolStation &s, int u, int v, int &x, int &y) {
	switch (s.side) {
		case 0: // road at +y
			x = s.x + u;
			y = s.y + STATION_D - 1 - v;
			break;
		case 1:
			x = s.x + STATION_D - 1 - v;
			y = s.y + u;
			break;
		case 2:
			x = s.x + u;
			y = s.y + v;
			break;
		default:
			x = s.x + v;
			y = s.y + u;
			break;
	}
}

// Ground the base can drive to: everything joined to the middle of the map without crossing water
// other than by bridge, or a bank too steep for a vehicle (some bridges end against one).
std::vector<uint8_t> drivable_from_middle(const TerrainMap &map) {
	const int w = map.w, h = map.h;
	auto corner_range = [&](int x, int y) {
		const float a = map.corner(x, y), b = map.corner(x + 1, y), c = map.corner(x, y + 1), d = map.corner(x + 1, y + 1);
		return std::max({ a, b, c, d }) - std::min({ a, b, c, d });
	};
	std::vector<uint8_t> near(static_cast<size_t>(w * h), 0);
	std::vector<int> open;
	auto visit = [&](int x, int y) {
		if (!map.in_bounds(x, y)) {
			return;
		}
		const size_t c = static_cast<size_t>(map.idx(x, y));
		if (!near[c] && map.cells[c] != Terrain::Water && map.cells[c] != Terrain::House && (map.bridge[c] || corner_range(x, y) < 0.9f)) {
			near[c] = 1;
			open.push_back(static_cast<int>(c));
		}
	};
	for (int r = 0; r < w / 2 && open.empty(); ++r) {
		visit(w / 2 + r, h / 2);
		visit(w / 2, h / 2 + r);
		visit(w / 2 - r, h / 2);
		visit(w / 2, h / 2 - r);
	}
	while (!open.empty()) {
		const int c = open.back();
		open.pop_back();
		visit(c % w + 1, c / w);
		visit(c % w - 1, c / w);
		visit(c % w, c / w + 1);
		visit(c % w, c / w - 1);
	}
	return near;
}

// Petrol stations next to the map roads (about 4 on a 384 map). Own RNG stream after everything else,
// so the rest of the map stays what the seed gave before stations existed.
void place_stations(TerrainMap &map, uint64_t seed) {
	Rng rng(seed * 0xA24BAED4963EE407ull + 58u);
	const int w = map.w, h = map.h;
	const int want = std::max(2, static_cast<int>(4.0f * static_cast<float>(w * h) / (384.0f * 384.0f) + 0.5f));
	const std::vector<uint8_t> near = drivable_from_middle(map);
	std::vector<int> road;
	for (int y = 8; y < h - 8; ++y) {
		for (int x = 8; x < w - 8; ++x) {
			const int c = map.idx(x, y);
			if (map.cells[static_cast<size_t>(c)] == Terrain::Road && !map.bridge[static_cast<size_t>(c)] && near[static_cast<size_t>(c)]) {
				road.push_back(c);
			}
		}
	}
	for (int tries = 0; tries < 4000 && !road.empty() && static_cast<int>(map.stations.size()) < want; ++tries) {
		const int rc = road[static_cast<size_t>(rng.range_i(0, static_cast<int>(road.size()) - 1))];
		const int rx = rc % w, ry = rc / w;
		PetrolStation s;
		s.side = rng.range_i(0, 3);
		s.w = s.side % 2 == 0 ? STATION_W : STATION_D;
		s.h = s.side % 2 == 0 ? STATION_D : STATION_W;
		switch (s.side) { // the road cell lies just outside the open side, half way along
			case 0:
				s.x = rx - STATION_W / 2;
				s.y = ry - STATION_D;
				break;
			case 1:
				s.x = rx - STATION_D;
				s.y = ry - STATION_W / 2;
				break;
			case 2:
				s.x = rx - STATION_W / 2;
				s.y = ry + 1;
				break;
			default:
				s.x = rx + 1;
				s.y = ry - STATION_W / 2;
				break;
		}
		if (s.x < 3 || s.y < 3 || s.x + s.w > w - 3 || s.y + s.h > h - 3) {
			continue;
		}
		const int dx = s.x + s.w / 2 - w / 2, dy = s.y + s.h / 2 - h / 2;
		bool ok = dx * dx + dy * dy >= STATION_KEEP_R * STATION_KEEP_R;
		for (const PetrolStation &o : map.stations) {
			const int ox = s.x - o.x, oy = s.y - o.y;
			ok = ok && ox * ox + oy * oy >= STATION_APART * STATION_APART;
		}
		float lo = 1e9f, hi = -1e9f;
		for (int v = -1; ok && v <= STATION_D; ++v) { // the plot and a margin of one cell round it
			for (int u = -1; ok && u <= STATION_W; ++u) {
				int x, y;
				station_cell(s, u, v, x, y);
				const Terrain t = map.at(x, y);
				const bool inside = u >= 0 && u < STATION_W && v >= 0 && v < STATION_D;
				ok = t != Terrain::Water && t != Terrain::House && !map.bridge[static_cast<size_t>(map.idx(x, y))] && !(inside && t == Terrain::Road);
				if (inside) {
					for (int k = 0; k < 4; ++k) {
						const float c = map.corner(x + (k & 1), y + (k >> 1));
						lo = std::min(lo, c);
						hi = std::max(hi, c);
					}
				}
			}
		}
		if (!ok || hi - lo > STATION_MAX_STEP) {
			continue;
		}
		for (int v = -1; v < STATION_D; ++v) {
			for (int u = 0; u < STATION_W; ++u) {
				int x, y;
				station_cell(s, u, v, x, y);
				const bool shop = v >= 3, pumps = v == 1 && (u == 2 || u == 3);
				map.cells[static_cast<size_t>(map.idx(x, y))] = shop || pumps ? Terrain::House : Terrain::Road; // v -1: the strip to the road
				map.clear_trees(x, y);
			}
		}
		map.stations.push_back(s);
	}
}

constexpr int PLANT_W = 18, PLANT_H = 14; // cells
constexpr int PLANT_MIN_R = 95, PLANT_MAX_R = 150; // cells from the map centre
constexpr int PLANT_MIN_MAP = 320; // smaller maps have no plant
constexpr float PLANT_MAX_STEP = 5.0f; // metres of height difference levelled out under it
constexpr int PLANT_BLEND = 6; // cells round it that slope up or down to the levelled plot
constexpr int PYLON_SPAN = 22; // cells between two pylons at most (HV reach 48 m)
constexpr int PYLON_END_MIN = 16, PYLON_END_MAX = 26; // cells from the centre where the line ends

// Buildings of the plant in plot cells (see CoalPlant and bld::coal_plant).
bool plant_building(int u, int v) {
	return (u >= 1 && u <= 9 && v >= 1 && v <= 5) // boiler and turbine hall
			|| (u >= 11 && u <= 16 && v >= 0 && v <= 5) // cooling tower
			|| (u >= 2 && u <= 3 && v >= 9 && v <= 10) // chimney
			|| (u >= 5 && u <= 10 && v >= 10 && v <= 12) // coal heap
			|| (u >= 13 && u <= 16 && v >= 9 && v <= 12); // switchyard
}

// The coal plant and what is left of its high-voltage line. Own RNG stream, after the stations.
void place_plant(TerrainMap &map, uint64_t seed) {
	map.plant = CoalPlant();
	map.pylons.clear();
	const int w = map.w, h = map.h;
	if (std::min(w, h) < PLANT_MIN_MAP) {
		return;
	}
	Rng rng(seed * 0x9FB21C651E98DF25ull + 77u);
	const std::vector<uint8_t> near = drivable_from_middle(map);
	const float cx = static_cast<float>(w) * 0.5f, cy = static_cast<float>(h) * 0.5f;
	CoalPlant best;
	float best_step = PLANT_MAX_STEP;
	for (int tries = 0; tries < 1500; ++tries) {
		const float a = rng.range(0.0f, 2.0f * PI), r = rng.range(static_cast<float>(PLANT_MIN_R), static_cast<float>(PLANT_MAX_R));
		CoalPlant p;
		p.w = PLANT_W;
		p.h = PLANT_H;
		p.x = static_cast<int>(cx + std::cos(a) * r) - PLANT_W / 2;
		p.y = static_cast<int>(cy + std::sin(a) * r) - PLANT_H / 2;
		if (p.x < 10 || p.y < 10 || p.x + p.w > w - 10 || p.y + p.h > h - 10) {
			continue;
		}
		bool ok = true;
		float lo = 1e9f, hi = -1e9f;
		for (int y = p.y - 2; ok && y < p.y + p.h + 2; ++y) {
			for (int x = p.x - 2; ok && x < p.x + p.w + 2; ++x) {
				const size_t c = static_cast<size_t>(map.idx(x, y));
				const Terrain t = map.cells[c];
				ok = t != Terrain::Water && t != Terrain::House && t != Terrain::Road && near[c];
				lo = std::min(lo, map.corner(x, y));
				hi = std::max(hi, map.corner(x, y));
			}
		}
		if (ok && hi - lo < best_step) { // the flattest place found
			best = p;
			best_step = hi - lo;
		}
	}
	if (!best.exists()) {
		return;
	}
	best.flip_x = static_cast<float>(best.x) + 0.5f * static_cast<float>(best.w) > cx;
	best.flip_y = static_cast<float>(best.y) + 0.5f * static_cast<float>(best.h) > cy;
	map.plant = best;
	for (int v = 0; v < best.h; ++v) {
		for (int u = 0; u < best.w; ++u) {
			map.clear_trees(best.x + u, best.y + v);
			map.cells[static_cast<size_t>(map.idx(best.x + u, best.y + v))] = plant_building(best.flip_x ? best.w - 1 - u : u, best.flip_y ? best.h - 1 - v : v) ? Terrain::House : Terrain::Road;
		}
	}
	// Level the plot, with a slope round it.
	float avg = 0.0f;
	for (int y = best.y; y <= best.y + best.h; ++y) {
		for (int x = best.x; x <= best.x + best.w; ++x) {
			avg += map.corner(x, y);
		}
	}
	avg /= static_cast<float>((best.w + 1) * (best.h + 1));
	for (int y = best.y - PLANT_BLEND; y <= best.y + best.h + PLANT_BLEND; ++y) {
		for (int x = best.x - PLANT_BLEND; x <= best.x + best.w + PLANT_BLEND; ++x) {
			if (x < 0 || y < 0 || x > w || y > h) {
				continue;
			}
			const int ox = std::max({ best.x - x, x - best.x - best.w, 0 }), oy = std::max({ best.y - y, y - best.y - best.h, 0 });
			const float t = std::min(1.0f, std::hypot(static_cast<float>(ox), static_cast<float>(oy)) / static_cast<float>(PLANT_BLEND));
			float &c = map.corner_h[static_cast<size_t>(y * (w + 1) + x)];
			bool wet = false; // banks and bridge ends stay as they are
			for (int k = 0; k < 4; ++k) {
				const int gx = x - (k & 1), gy = y - (k >> 1);
				wet = wet || (map.in_bounds(gx, gy) && map.at(gx, gy) == Terrain::Water);
			}
			c = wet ? c : avg + (c - avg) * t;
		}
	}
	// The line: from the switchyard, each time the free cell within one span that gets nearest the centre.
	const Vec2 g = best.gantry();
	int px = static_cast<int>(g.x / CELL), py = static_cast<int>(g.y / CELL);
	auto from_mid = [&](int x, int y) { return std::hypot(static_cast<float>(x) + 0.5f - cx, static_cast<float>(y) + 0.5f - cy); };
	while (from_mid(px, py) > static_cast<float>(PYLON_END_MAX) && map.pylons.size() < 16) {
		int bx = -1, by = -1;
		float bd = from_mid(px, py) - 2.0f; // must gain ground
		for (int oy = -PYLON_SPAN; oy <= PYLON_SPAN; ++oy) {
			for (int ox = -PYLON_SPAN; ox <= PYLON_SPAN; ++ox) {
				const int x = px + ox, y = py + oy;
				if (ox * ox + oy * oy > PYLON_SPAN * PYLON_SPAN || !map.in_bounds(x, y)) {
					continue;
				}
				const float d = from_mid(x, y);
				const Terrain t = map.at(x, y);
				if (d >= bd || d < static_cast<float>(PYLON_END_MIN) || t == Terrain::Water || t == Terrain::House || t == Terrain::Road) {
					continue;
				}
				bx = x;
				by = y;
				bd = d;
			}
		}
		if (bx < 0) {
			break;
		}
		OldPylon p;
		p.x = bx;
		p.y = by;
		p.broken = rng.chance(0.6f);
		map.pylons.push_back(p);
		map.clear_trees(bx, by);
		map.cells[static_cast<size_t>(map.idx(bx, by))] = Terrain::House;
		px = bx;
		py = by;
	}
	// The strip kept clear of trees under a line, wider round each pylon (a fallen one lies there).
	auto fell = [&](float ax, float ay, float bx, float by, float r) {
		const float l2 = std::max(1e-3f, (bx - ax) * (bx - ax) + (by - ay) * (by - ay));
		for (int y = static_cast<int>(std::min(ay, by) - r); y <= static_cast<int>(std::max(ay, by) + r); ++y) {
			for (int x = static_cast<int>(std::min(ax, bx) - r); x <= static_cast<int>(std::max(ax, bx) + r); ++x) {
				if (!map.in_bounds(x, y) || map.at(x, y) != Terrain::Forest) {
					continue;
				}
				const float px2 = static_cast<float>(x), py2 = static_cast<float>(y);
				const float t = std::clamp(((px2 - ax) * (bx - ax) + (py2 - ay) * (by - ay)) / l2, 0.0f, 1.0f);
				if (std::hypot(px2 - ax - t * (bx - ax), py2 - ay - t * (by - ay)) <= r) {
					map.clear_trees(x, y);
					map.cells[static_cast<size_t>(map.idx(x, y))] = Terrain::Grass;
				}
			}
		}
	};
	Vec2 from{ g.x / CELL, g.y / CELL };
	for (const OldPylon &p : map.pylons) {
		const float x = static_cast<float>(p.x), y = static_cast<float>(p.y);
		fell(from.x, from.y, x, y, 2.5f);
		fell(x, y, x, y, 7.5f);
		from = Vec2{ x, y };
	}
	if (!map.pylons.empty()) { // always something to repair
		map.pylons[map.pylons.size() / 2].broken = true;
	}
}

} // namespace

Vec2 PetrolStation::bay(int i) const {
	int x, y;
	station_cell(*this, 0, 0, x, y);
	const float along = i == 0 ? 0.75f : static_cast<float>(STATION_W) - 0.75f; // cells
	const float cx = static_cast<float>(x) + 0.5f, cy = static_cast<float>(y) + 0.5f;
	return side % 2 == 0 ? Vec2{ (static_cast<float>(x) + along) * CELL, cy * CELL } : Vec2{ cx * CELL, (static_cast<float>(y) + along) * CELL };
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
	map.stations.clear();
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

	place_stations(map, seed); // needs the banks as they are now
	place_plant(map, seed);

	// Flatten under houses and roads a bit so boxes sit nicely.
	std::vector<House> flat = map.houses;
	for (const PetrolStation &s : map.stations) {
		House f;
		f.x = s.x;
		f.y = s.y;
		f.w = s.w;
		f.h = s.h;
		flat.push_back(f);
	}
	for (const House &hs : flat) {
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
