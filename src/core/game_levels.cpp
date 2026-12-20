// Building levels (power-grid pass): in-place upgrades of single buildings, one level at a time.
// Windmill: 0 windmill (8 kW), 1 large windmill (24 kW), 2 wind turbine (56 kW), all x wind^1.5.
#include "game.h"

namespace dp {

int building_max_level(Kind k) {
	switch (k) {
		case Kind::Windmill:
			return BUILDING_LEVEL_MAX;
		default:
			return 0;
	}
}

int building_level_research(Kind k, int level) {
	if (level < 1 || level > building_max_level(k)) {
		return -1;
	}
	switch (k) {
		case Kind::Windmill:
			return static_cast<int>(level == 1 ? Research::LargeWindmills : Research::WindTurbines);
		default:
			return -1;
	}
}

int building_level_cost(Kind k, int level) {
	if (level < 1 || level > building_max_level(k)) {
		return 0;
	}
	switch (k) {
		case Kind::Windmill:
			return WINDMILL_LEVEL_COST[level];
		default:
			return 0;
	}
}

float building_level_hp(Kind k, int level) {
	if (k == Kind::Windmill && level >= 0 && level <= BUILDING_LEVEL_MAX) {
		return WINDMILL_LEVEL_HP[level];
	}
	return kind_info(k).hp;
}

PlaceCheck Game::can_upgrade_building(CellPos cell) const {
	PlaceCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (!in_bounds(cell)) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	const Structure *s = structure_at(cell);
	if (!s || building_max_level(s->kind) == 0) {
		r.reason = "ERR_NO_LEVELS";
		return r;
	}
	if (s->level >= building_max_level(s->kind)) {
		r.reason = "ERR_MAX_LEVEL";
		return r;
	}
	const int next = s->level + 1;
	r.cost = building_level_cost(s->kind, next);
	const int node = building_level_research(s->kind, next);
	if (node >= 0 && !research_done(static_cast<Research>(node))) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(node).id;
		return r;
	}
	if (materials < r.cost) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.valid = true;
	return r;
}

namespace {

// One level up: materials, then max HP grows by the level difference (damage stays).
void raise_level(Structure &s) {
	const float old_max = s.max_hp;
	++s.level;
	s.max_hp = building_level_hp(s.kind, s.level);
	s.hp = std::min(s.max_hp, s.hp + std::max(0.0f, s.max_hp - old_max));
}

} // namespace

bool Game::upgrade_building(CellPos cell) {
	const PlaceCheck c = can_upgrade_building(cell);
	if (!c.valid) {
		return false;
	}
	materials -= c.cost;
	raise_level(structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(cell))])]);
	++structures_version; // the renderer rebuilds this building at its new size
	flow_hp_dirty_ = true; // flow cost follows max HP
	return true;
}

Game::LevelPreview Game::preview_upgrade_all(Kind kind) const {
	LevelPreview p;
	const int max = building_max_level(kind);
	if (game_over || max == 0) {
		return p;
	}
	int left = materials;
	for (int lvl = 0; lvl < max; ++lvl) { // lowest level first
		const int node = building_level_research(kind, lvl + 1);
		if (node >= 0 && !research_done(static_cast<Research>(node))) {
			continue;
		}
		const int cost = building_level_cost(kind, lvl + 1);
		for (const Structure &s : structures) {
			if (s.kind != kind || s.level != lvl) {
				continue;
			}
			++p.upgradable;
			p.upgradable_cost += cost;
			if (left >= cost) {
				left -= cost;
				++p.count;
				p.cost += cost;
			}
		}
	}
	return p;
}

int Game::upgrade_all_buildings(Kind kind) {
	const int max = building_max_level(kind);
	if (game_over || max == 0) {
		return 0;
	}
	// Decide every building first, so one that just went up is not raised again in the same order.
	std::vector<size_t> pick;
	int left = materials;
	for (int lvl = 0; lvl < max; ++lvl) {
		const int node = building_level_research(kind, lvl + 1);
		if (node >= 0 && !research_done(static_cast<Research>(node))) {
			continue;
		}
		const int cost = building_level_cost(kind, lvl + 1);
		for (size_t i = 0; i < structures.size(); ++i) {
			if (structures[i].kind == kind && structures[i].level == lvl && left >= cost) {
				left -= cost;
				pick.push_back(i);
			}
		}
	}
	for (size_t i : pick) {
		materials -= building_level_cost(kind, structures[i].level + 1);
		raise_level(structures[i]);
	}
	if (!pick.empty()) {
		++structures_version;
		flow_hp_dirty_ = true;
	}
	return static_cast<int>(pick.size());
}

} // namespace dp
