// Building levels (power-grid pass): in-place upgrades of single buildings, one level at a time.
// Windmill: 0 windmill (8 kW), 1 large windmill (24 kW), 2 wind turbine (56 kW), all x wind^1.5.
// Pole: 0 pole (12 m), 1 power pylon (24 m), 2 HV pylon (48 m spans, feeds 24 m).
// Radar tower: 0 radar, 1 heavy radar (x1.5 range, 3 s sweep), 2 phased array (x2.2, 2 s).
#include "game.h"

namespace dp {

namespace {

// Per kind: research node per level (index 1..max) and materials / max HP per level.
struct LevelSpec {
	Research node[BUILDING_LEVEL_MAX + 1];
	const int *cost;
	const float *hp;
};

const LevelSpec *spec_of(Kind k) {
	static const LevelSpec windmill = { { Research::Count, Research::LargeWindmills, Research::WindTurbines }, WINDMILL_LEVEL_COST,
		WINDMILL_LEVEL_HP };
	static const LevelSpec pole = { { Research::Count, Research::PowerPylons, Research::HvLines }, POLE_LEVEL_COST, POLE_LEVEL_HP };
	static const LevelSpec radar = { { Research::Count, Research::HeavyRadar, Research::PhasedArray }, RADAR_LEVEL_COST, RADAR_LEVEL_HP };
	static const LevelSpec tent = { { Research::Count, Research::LargeTents, Research::PrefabHuts }, TENT_LEVEL_COST, TENT_LEVEL_HP };
	switch (k) {
		case Kind::Windmill:
			return &windmill;
		case Kind::Pole:
			return &pole;
		case Kind::RadarTower:
			return &radar;
		case Kind::Tent:
			return &tent;
		default:
			return nullptr;
	}
}

} // namespace

int building_max_level(Kind k) { return spec_of(k) ? BUILDING_LEVEL_MAX : 0; }

int building_level_research(Kind k, int level) {
	const LevelSpec *sp = spec_of(k);
	if (!sp || level < 1 || level > BUILDING_LEVEL_MAX) {
		return -1;
	}
	return static_cast<int>(sp->node[level]);
}

int building_level_cost(Kind k, int level) {
	const LevelSpec *sp = spec_of(k);
	return sp && level >= 1 && level <= BUILDING_LEVEL_MAX ? sp->cost[level] : 0;
}

float building_level_hp(Kind k, int level) {
	const LevelSpec *sp = spec_of(k);
	return sp && level >= 0 && level <= BUILDING_LEVEL_MAX ? sp->hp[level] : kind_info(k).hp;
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
	Structure &s = structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(cell))])];
	raise_level(s);
	power_dirty_ = power_dirty_ || s.kind == Kind::Pole; // longer spans: the grid changes
	jobs_dirty_ = jobs_dirty_ || s.kind == Kind::Tent; // more beds: re-house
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
		power_dirty_ = power_dirty_ || kind == Kind::Pole;
		jobs_dirty_ = jobs_dirty_ || kind == Kind::Tent;
		++structures_version;
		flow_hp_dirty_ = true;
	}
	return static_cast<int>(pick.size());
}

} // namespace dp
