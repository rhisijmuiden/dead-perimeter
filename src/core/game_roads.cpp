// Step 3f: player-laid roads and paths, road access of vehicle buildings. Contract:
// docs/ARCHITECTURE.md "Step 3f contract: vehicles outside the fort and roads".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

int Game::road_at(int cell) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return 0;
	}
	const size_t i = static_cast<size_t>(cell);
	if (!roads_.empty() && roads_[i] != 0) {
		return roads_[i];
	}
	if (terrain.cells[i] == Terrain::Road || (!terrain.bridge.empty() && terrain.bridge[i])) {
		return ROAD_ROAD; // map roads and bridges count as asphalt
	}
	return 0;
}

RoadCheck Game::can_place_road(CellPos from, CellPos to, const std::string &kind) const {
	RoadCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	const int want = kind == "path" ? ROAD_PATH : (kind == "road" ? ROAD_ROAD : 0);
	if (want == 0) {
		r.reason = "ERR_UNKNOWN_KIND";
		return r;
	}
	if (want == ROAD_ROAD && !research_done(Research::PavedRoads)) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(static_cast<int>(Research::PavedRoads)).id;
		return r;
	}
	std::vector<CellPos> line;
	line_cells(from, to, line);
	bool ok = true;
	static const float max_tan = std::tan(VEH_MAX_SLOPE_DEG * DEG);
	for (const CellPos &c : line) {
		if (!in_bounds(c)) {
			ok = false;
			if (r.reason.empty()) {
				r.reason = "ERR_OFF_MAP";
			}
			break;
		}
		if (static_cast<int>(r.cells.size()) >= ROAD_LINE_MAX) {
			break;
		}
		const int ci = cell_index(c);
		const Structure *s = structure_at(c);
		if (s && is_gate(s->kind)) {
			continue; // a gate counts as road
		}
		const int cur = road_at(ci);
		if (cur >= want) {
			continue; // already that good (map roads, bridges): free
		}
		const Terrain t = terrain.cells[static_cast<size_t>(ci)];
		if (t == Terrain::Water || t == Terrain::House) {
			ok = false;
			if (r.reason.empty()) {
				r.reason = "ERR_NOT_BUILDABLE";
			}
			continue;
		}
		if (s) {
			ok = false;
			if (r.reason.empty()) {
				r.reason = "ERR_OCCUPIED";
			}
			continue;
		}
		if (mine_at(ci) != 0 || trench_at(ci) != 0) {
			ok = false; // step 3f playtest: clear the minefield first (armed or spent), like buildings
			if (r.reason.empty()) {
				r.reason = "ERR_NOT_BUILDABLE";
			}
			continue;
		}
		if (slope_tan(ci) > max_tan) {
			ok = false; // step 3f playtest: too steep to drive (the routing limit, VEH_MAX_SLOPE_DEG)
			if (r.reason.empty()) {
				r.reason = "ERR_STEEP";
			}
			continue;
		}
		r.cells.push_back(c);
		r.cost += (want == ROAD_ROAD ? ROAD_COST : PATH_COST) - (cur == ROAD_PATH ? PATH_COST : 0);
	}
	r.count = static_cast<int>(r.cells.size());
	if (!ok) {
		return r;
	}
	if (r.count == 0) {
		return r; // nothing to do (reason "")
	}
	if (r.cost > materials) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.ok = true;
	return r;
}

int Game::place_road(CellPos from, CellPos to, const std::string &kind) {
	if (kind.size() > 16) {
		return 0;
	}
	const RoadCheck r = can_place_road(from, to, kind);
	if (!r.ok) {
		return 0;
	}
	const uint8_t want = static_cast<uint8_t>(kind == "road" ? ROAD_ROAD : ROAD_PATH);
	if (roads_.size() != static_cast<size_t>(terrain.w * terrain.h)) {
		roads_.assign(static_cast<size_t>(terrain.w * terrain.h), 0);
	}
	bool trees = false;
	for (const CellPos &c : r.cells) {
		uint8_t &cell = roads_[static_cast<size_t>(cell_index(c))];
		road_cells_ += cell == 0 ? 1 : 0;
		cell = want;
		const bool was_forest = terrain.at(c.x, c.y) == Terrain::Forest;
		if (terrain.clear_trees(c.x, c.y) || was_forest) {
			trees = true; // forest is cleared (the cell turns to grass)
		}
	}
	if (trees) {
		++trees_version;
		flow_dirty_ = true; // forest cost 1.5 -> grass 1.0 for the dead
	}
	materials -= r.cost;
	++roads_version_;
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	return r.count;
}

RoadCheck Game::can_remove_road(CellPos from, CellPos to) const {
	RoadCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	std::vector<CellPos> line;
	line_cells(from, to, line);
	for (const CellPos &c : line) {
		if (!in_bounds(c) || static_cast<int>(r.cells.size()) >= ROAD_LINE_MAX) {
			break;
		}
		if (!roads_.empty() && roads_[static_cast<size_t>(cell_index(c))] != 0) {
			r.cells.push_back(c);
		}
	}
	r.count = static_cast<int>(r.cells.size());
	r.ok = r.count > 0;
	return r;
}

int Game::remove_road(CellPos from, CellPos to) {
	const RoadCheck r = can_remove_road(from, to);
	if (!r.ok) {
		return 0;
	}
	for (const CellPos &c : r.cells) {
		roads_[static_cast<size_t>(cell_index(c))] = 0;
	}
	road_cells_ -= r.count;
	++roads_version_;
	return r.count;
}

// Road / path / map road / bridge / gate cell within ROAD_ACCESS_RANGE cells in front of the door
// side (the strip in front of it, widened by the same range to both sides).
bool Game::road_access(Kind k, CellPos cell, int rotation) const {
	int w = 1, h = 1;
	footprint(k, rotation, w, h);
	const int q = (normalize_rotation(rotation) / 2) % 4; // door: 0 north, 1 east, 2 south, 3 west
	const int R = ROAD_ACCESS_RANGE;
	auto good = [&](int x, int y) {
		if (!terrain.in_bounds(x, y)) {
			return false;
		}
		const int ci = y * terrain.w + x;
		if (road_at(ci) > 0) {
			return true;
		}
		const int32_t si = struct_at[static_cast<size_t>(ci)];
		return si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind);
	};
	for (int d = 1; d <= R; ++d) {
		for (int t = -R; t < (q % 2 == 0 ? w : h) + R; ++t) {
			int x = 0, y = 0;
			switch (q) {
				case 0:
					x = cell.x + t;
					y = cell.y - d;
					break;
				case 1:
					x = cell.x + w - 1 + d;
					y = cell.y + t;
					break;
				case 2:
					x = cell.x + t;
					y = cell.y + h - 1 + d;
					break;
				default:
					x = cell.x - d;
					y = cell.y + t;
					break;
			}
			if (good(x, y)) {
				return true;
			}
		}
	}
	return false;
}

} // namespace dp
