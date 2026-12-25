// Seeded terrain generation: hills, a river, a lake, roads (with bridges), forest, villages.
#pragma once

#include <cstdint>
#include <vector>

#include "types.h"

namespace dp {

struct House {
	int x = 0, y = 0, w = 1, h = 1; // cell rect
	float roof_height = 2.0f;
	uint32_t color_seed = 0;
};

// Petrol station: a shop (Terrain::House) behind a forecourt (Terrain::Road) with a pump island, its
// open side against a map road. Side = where the road lies: 0 +y, 1 +x, 2 -y, 3 -x.
struct PetrolStation {
	int x = 0, y = 0, w = 1, h = 1; // cell rect, both parts
	int side = 0;
	Vec2 bay(int i) const; // metres: where tanker i (0 / 1) stands to fill up, on the lane next to the road
	Vec2 center() const { return Vec2{ (static_cast<float>(x) + 0.5f * static_cast<float>(w)) * CELL, (static_cast<float>(y) + 0.5f * static_cast<float>(h)) * CELL }; }
};

struct Tree {
	float x = 0.0f, y = 0.0f; // metres
	float scale = 1.0f;
	int cell = 0;
	bool alive = true;
};

struct TerrainMap {
	int w = 0;
	int h = 0;
	std::vector<Terrain> cells; // w*h
	std::vector<uint8_t> bridge; // w*h, 1 where a road crosses water
	std::vector<float> corner_h; // (w+1)*(h+1) vertex heights in metres
	std::vector<House> houses;
	std::vector<PetrolStation> stations;
	std::vector<Tree> trees; // sorted by cell (clear_trees relies on it)
	float water_level = -0.25f;

	bool in_bounds(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
	int idx(int x, int y) const { return y * w + x; }
	Terrain at(int x, int y) const { return cells[static_cast<size_t>(idx(x, y))]; }
	float corner(int x, int y) const { return corner_h[static_cast<size_t>(y * (w + 1) + x)]; }
	float cell_height(int x, int y) const;
	// Bilinear height at a position in metres.
	float height_at(float px, float py) const;
	// Remove trees on a cell (when building in a forest).
	bool clear_trees(int x, int y);
};

void generate_terrain(TerrainMap &map, uint64_t seed, int w = MAP_W, int h = MAP_H);

} // namespace dp
