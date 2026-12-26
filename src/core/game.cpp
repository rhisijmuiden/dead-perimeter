#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <utility>

namespace dp {

KindInfo kind_info(Kind k) {
	switch (k) {
		case Kind::Wall:
			return { 5, 100.0f, "wall" };
		case Kind::Gate:
			return { 20, 150.0f, "gate" };
		case Kind::MgNest:
			return { 80, 200.0f, "mg_nest", 1, 1, 1, JobCat::Defence };
		case Kind::Generator:
			return { 60, 150.0f, "generator" };
		case Kind::Pole:
			return { 4, 40.0f, "pole" };
		case Kind::CommandPost:
			return { 0, 1500.0f, "command_post", 2, 2 };
		// Step 3a economy: cost, HP, name, footprint, job slots, category.
		case Kind::Field:
			return { 15, 60.0f, "field", 3, 3, 1, JobCat::Food };
		case Kind::Farmhouse:
			return { 60, 200.0f, "farmhouse", 2, 2, 2, JobCat::Food };
		case Kind::HandPump:
			return { 20, 80.0f, "hand_pump", 1, 1, 1, JobCat::Water };
		case Kind::WaterPump:
			return { 50, 120.0f, "water_pump", 1, 1, 1, JobCat::Water };
		case Kind::Warehouse:
			return { 80, 300.0f, "warehouse", 3, 2 };
		case Kind::WaterTower:
			return { 60, 200.0f, "water_tower", 2, 2 };
		case Kind::Tent:
			return { 25, 80.0f, "tent", 2, 2 };
		case Kind::Windmill:
			return { 70, 120.0f, "windmill" };
		case Kind::Battery:
			return { 60, 100.0f, "battery" };
		// Step 3b
		case Kind::ResearchTent:
			return { 40, 100.0f, "research_tent", 2, 2, 3, JobCat::Research };
		// Step 3c
		case Kind::Barracks:
			return { 120, 400.0f, "barracks", 3, 2 };
		// Step 3d
		case Kind::Ciws:
			return { 250, 400.0f, "ciws" };
		// Step 3e
		case Kind::MotionSensor:
			return { 15, 40.0f, "motion_sensor" };
		case Kind::Searchlight: // power-grid pass
			return { 30, 80.0f, "searchlight" };
		case Kind::DroneStation:
			return { 80, 150.0f, "drone_station", 2, 2 };
		case Kind::RadarTower:
			return { 120, 200.0f, "radar_tower", 2, 2 };
		// Step 3f
		case Kind::Garage:
			return { GARAGE_COST, GARAGE_HP, "garage", 3, 4 };
		case Kind::HeavyHangar:
			return { HANGAR_COST, HANGAR_HP, "heavy_hangar", 4, 5 };
		case Kind::VehicleGate: // step 3f playtest: 3 cells along x at rotation 0 (z at 2 / 6)
			return { VGATE_COST, VGATE_HP_CELL * 3.0f, "vehicle_gate", 3, 1 };
		case Kind::SupplyDepot: // balance pass 1: fenced yard with stacked loads
			return { DEPOT_COST, 250.0f, "supply_depot", 3, 3 };
		case Kind::RadioMast: // balance pass 2: lattice mast, loudspeakers, beacon
			return { RADIO_COST, 120.0f, "radio_mast" };
		case Kind::Stairs: // timber steps up to a walkway, walked over like a field
			return { STAIRS_COST, 80.0f, "wall_stairs" };
		case Kind::MortarPit: // artillery: sandbagged pit, crew 2
			return { MORTAR_COST, MORTAR_HP, "mortar_pit", 2, 2, 2, JobCat::Defence };
		case Kind::Howitzer: // artillery: bermed gun position, crew 3
			return { HOWITZER_COST, HOWITZER_HP, "howitzer", 3, 3, 3, JobCat::Defence };
		case Kind::Helipad: // air wing: concrete pad, holds one attack helicopter
			return { HELIPAD_COST, HELIPAD_HP, "helipad", 3, 3 };
		case Kind::Airstrip: // air wing: runway with an apron, holds the gunship; ground crew 2
			return { AIRSTRIP_COST, AIRSTRIP_HP, "airstrip", 5, 36, 2, JobCat::Defence };
		default:
			return { 0, 0.0f, "" };
	}
}

Kind kind_from_name(const std::string &name) {
	if (name == "wall") {
		return Kind::Wall;
	}
	if (name == "gate") {
		return Kind::Gate;
	}
	if (name == "mg_nest") {
		return Kind::MgNest;
	}
	if (name == "generator") {
		return Kind::Generator;
	}
	if (name == "pole") {
		return Kind::Pole;
	}
	// Economy kinds by their contract name. command_post is not placeable, so it is skipped.
	for (int k = static_cast<int>(Kind::Field); k < static_cast<int>(Kind::Count); ++k) {
		if (name == kind_info(static_cast<Kind>(k)).name) {
			return static_cast<Kind>(k);
		}
	}
	return Kind::None;
}

const char *job_cat_name(JobCat c) {
	switch (c) {
		case JobCat::Food:
			return "food";
		case JobCat::Water:
			return "water";
		case JobCat::Defence:
			return "defence";
		case JobCat::Repair:
			return "repair";
		case JobCat::Research:
			return "research";
		default:
			return "";
	}
}

JobCat job_cat_from_name(const std::string &name) {
	for (JobCat c : { JobCat::Food, JobCat::Water, JobCat::Defence, JobCat::Repair, JobCat::Research }) {
		if (name == job_cat_name(c)) {
			return c;
		}
	}
	return JobCat::None;
}

void footprint(Kind k, int rotation, int &w, int &h) {
	const KindInfo ki = kind_info(k);
	const bool turned = (normalize_rotation(rotation) / 2) % 2 == 1; // 90 or 270 degrees
	w = turned ? ki.h : ki.w;
	h = turned ? ki.w : ki.h;
}

const char *terrain_name(Terrain t) {
	switch (t) {
		case Terrain::Grass:
			return "grass";
		case Terrain::Forest:
			return "forest";
		case Terrain::Water:
			return "water";
		case Terrain::Road:
			return "road";
		case Terrain::House:
			return "house";
		case Terrain::Sand:
			return "grass"; // contract has no "sand"; banks behave like grass
	}
	return "grass";
}

namespace {

bool blocks_movement(Kind k, const Structure &s) {
	switch (k) {
		case Kind::Wall:
		case Kind::MgNest:
		case Kind::Ciws:
		case Kind::Generator:
		case Kind::CommandPost:
			return true;
		case Kind::Gate:
		case Kind::VehicleGate:
			return !(s.gate_open && s.gate_t > 0.9f);
		// Economy buildings block like walls (attacked when in the way); fields are walked over (trampled).
		case Kind::Farmhouse:
		case Kind::HandPump:
		case Kind::WaterPump:
		case Kind::Warehouse:
		case Kind::WaterTower:
		case Kind::Tent:
		case Kind::Windmill:
		case Kind::Battery:
		case Kind::ResearchTent:
		case Kind::Barracks:
		case Kind::DroneStation: // step 3e
		case Kind::RadarTower:
		case Kind::Garage: // step 3f
		case Kind::HeavyHangar:
		case Kind::SupplyDepot: // balance pass 1
		case Kind::RadioMast: // balance pass 2
		case Kind::MortarPit: // artillery
		case Kind::Howitzer:
		case Kind::Helipad: // air wing
			return true;
		case Kind::MotionSensor: // a post on open ground is walked past; on a wall it is the wall
		case Kind::Searchlight: // the same for a searchlight's light tower
			return s.on_wall;
		default:
			return false;
	}
}

// Share of the dead's damage a structure takes (WALL_TIER_DEAD_DMG).
float dead_damage_share(const Structure &s) {
	// Walls and the MGs / CIWS / sensors set in them; not gates (the weak point by design).
	if (s.kind == Kind::Wall || (is_wall_mount(s) && s.tier > 0)) {
		return WALL_TIER_DEAD_DMG[std::max(1, std::min(WALL_TIERS, static_cast<int>(s.tier)))];
	}
	return 1.0f;
}

// Structures whose flow-field cost follows their HP band (walls and everything that blocks like one).
bool has_hp_cost(Kind k) {
	switch (k) {
		case Kind::Wall:
		case Kind::Gate:
		case Kind::VehicleGate:
		case Kind::MgNest:
		case Kind::Ciws:
		case Kind::Farmhouse:
		case Kind::HandPump:
		case Kind::WaterPump:
		case Kind::Warehouse:
		case Kind::WaterTower:
		case Kind::Tent:
		case Kind::Windmill:
		case Kind::Battery:
		case Kind::ResearchTent:
		case Kind::Barracks:
		case Kind::DroneStation:
		case Kind::RadarTower:
		case Kind::MotionSensor:
		case Kind::Searchlight:
		case Kind::Garage:
		case Kind::HeavyHangar:
		case Kind::SupplyDepot:
		case Kind::RadioMast:
		case Kind::MortarPit:
		case Kind::Howitzer:
		case Kind::Helipad:
			return true;
		default:
			return false;
	}
}

// A turret mounted on a wall cell (MG tower or CIWS): it keeps blocking the cell and counts as wall.
bool wall_mount(const Structure &s) { return is_wall_mount(s); }

bool is_storage(Kind k) { return k == Kind::Warehouse || k == Kind::WaterTower; }

float terrain_cost(Terrain t) {
	switch (t) {
		case Terrain::Grass:
			return 1.0f;
		case Terrain::Forest:
			return 1.5f;
		case Terrain::Sand:
			return 1.2f;
		case Terrain::Road:
			return 0.9f;
		default:
			return -1.0f;
	}
}

} // namespace

// ---------------------------------------------------------------- setup

void Game::new_game(uint64_t p_seed) {
	seed = p_seed;
	rng_ = Rng(p_seed * 0x2545F4914F6CDD1Dull + 17u);
	generate_terrain(terrain, p_seed);
	horde.clear();
	structures.clear();
	air_.clear();
	struct_at.assign(static_cast<size_t>(terrain.w * terrain.h), -1);
	rubble.clear();
	power_nodes.clear();
	power_node_struct.clear();
	power_links.clear();
	events.clear();
	shots.clear();
	clock = DayClock();
	noise = NoiseLevel();
	materials = START_MATERIALS;
	command_rating_ = 0;
	rating_kills_ = 0;
	materials_acc_ = 0.0f;
	ammo_acc_ = 0.0f;
	fuel_acc_ = 0.0f;
	supply_line_on_ = true;
	creative_ = creative_hordes_ = false;
	fuel = START_FUEL;
	ammo = START_AMMO;
	zombies_killed = 0;
	walls_breached = 0;
	game_over = false;
	flow_dirty_ = true;
	power_dirty_ = true;
	gate_auto_ = true;
	auto_repair_ = true;
	repairing_ = 0;
	repair_scan_timer_ = 0.0f;
	repair_targets_.clear();
	construction_ = 0.0f;
	out_of_ammo_sent_ = false;
	out_of_fuel_sent_ = false;
	power_short_sent_ = false;
	power_short_night_ = false;
	water_pumps_idle_ = false;
	power_short_hours_ = 0.0f;
	power_unfed_ = 0;
	wanderer_times_.clear();
	horde_groups_.clear();
	reset_research();
	reset_hq();
	reset_defence();
	reset_detect(); // step 3e (own RNG stream: nothing above or below shifts)
	smoke_.reset(static_cast<float>(terrain.w) * CELL, static_cast<float>(terrain.h) * CELL); // transient, not saved
	smoky_lights_.clear();
	smoke_ev_seen_ = 0;
	reset_clearing();
	reset_trenches();
	place_command_post();
	find_supply_entry();
	reset_vehicles(); // step 3f (own RNG stream); needs the terrain and the post
	reset_petrol();
	reset_plant();
	reset_economy();
	// Balance pass 2: survivor arrivals for the rest of day 1 (own RNG stream).
	arrival_rng_ = Rng(p_seed * 0xD1B54A32D192ED03ull + 7u);
	turned_away_ = turned_away_day_ = 0;
	arrivals_on_ = true;
	schedule_arrivals(clock.minutes + 30.0f);
	// A few wanderers for the rest of day 1.
	const int n = rng_.range_i(2, 6);
	for (int i = 0; i < n; ++i) {
		wanderer_times_.push_back(rng_.range(clock.minutes + 30.0f, NIGHT_START_MIN - 60.0f));
	}
	++structures_version;
	++trees_version;
	++power_version;
	rebuild_flow();
}

void Game::place_command_post() {
	// Most open buildable spot near the centre: count buildable cells around candidates.
	// Open cells per 25x25 window from a summed-area table (exact integer counts, O(1) per candidate).
	const int cx = terrain.w / 2, cy = terrain.h / 2;
	const int W = terrain.w, H = terrain.h;
	std::vector<int> sat(static_cast<size_t>((W + 1) * (H + 1)), 0);
	for (int y = 0; y < H; ++y) {
		for (int x = 0; x < W; ++x) {
			const Terrain t = terrain.at(x, y);
			const int open = (t == Terrain::Grass || t == Terrain::Sand || t == Terrain::Road) ? 1 : 0;
			sat[static_cast<size_t>((y + 1) * (W + 1) + x + 1)] = open + sat[static_cast<size_t>(y * (W + 1) + x + 1)] +
					sat[static_cast<size_t>((y + 1) * (W + 1) + x)] - sat[static_cast<size_t>(y * (W + 1) + x)];
		}
	}
	auto open_in = [&](int x0, int y0, int x1, int y1) { // inclusive, clipped to the map
		x0 = std::max(x0, 0);
		y0 = std::max(y0, 0);
		x1 = std::min(x1, W - 1);
		y1 = std::min(y1, H - 1);
		if (x0 > x1 || y0 > y1) {
			return 0;
		}
		return sat[static_cast<size_t>((y1 + 1) * (W + 1) + x1 + 1)] - sat[static_cast<size_t>(y0 * (W + 1) + x1 + 1)] -
				sat[static_cast<size_t>((y1 + 1) * (W + 1) + x0)] + sat[static_cast<size_t>(y0 * (W + 1) + x0)];
	};
	float best_score = -1e9f;
	CellPos best{ cx, cy };
	for (int y = cy - 30; y <= cy + 30; y += 2) {
		for (int x = cx - 30; x <= cx + 30; x += 2) {
			bool ok = true;
			for (int oy = 0; oy < 2 && ok; ++oy) {
				for (int ox = 0; ox < 2 && ok; ++ox) {
					const Terrain t = terrain.at(x + ox, y + oy);
					ok = t == Terrain::Grass || t == Terrain::Sand;
				}
			}
			if (!ok) {
				continue;
			}
			const int open = open_in(x - 12, y - 12, x + 12, y + 12);
			const float d = std::sqrt(static_cast<float>((x - cx) * (x - cx) + (y - cy) * (y - cy)));
			const float score = static_cast<float>(open) - d * 3.0f;
			if (score > best_score) {
				best_score = score;
				best = CellPos{ x, y };
			}
		}
	}
	cp_cell_ = best;
	hq_post_cell_ = best;
	const int idx = add_structure(Kind::CommandPost, best, 0);
	cp_idx_ = idx;
	Structure &s = structures[static_cast<size_t>(idx)];
	s.w = 2;
	s.h = 2;
	for (int oy = 0; oy < 2; ++oy) {
		for (int ox = 0; ox < 2; ++ox) {
			terrain.clear_trees(best.x + ox, best.y + oy);
			struct_at[static_cast<size_t>(cell_index({ best.x + ox, best.y + oy }))] = idx;
		}
	}
}

// ---------------------------------------------------------------- structures

const Structure *Game::structure_at(CellPos c) const {
	if (!in_bounds(c)) {
		return nullptr;
	}
	const int32_t i = struct_at[static_cast<size_t>(cell_index(c))];
	return i >= 0 ? &structures[static_cast<size_t>(i)] : nullptr;
}

bool Game::cell_buildable(CellPos c) const {
	if (!in_bounds(c)) {
		return false;
	}
	const size_t i = static_cast<size_t>(cell_index(c));
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water || t == Terrain::House) {
		return false;
	}
	if (!trench_.empty() && trench_[i] != 0) {
		return false; // marked or dug trench: cancel / fill it in first
	}
	return struct_at[i] < 0 && (mines_.empty() || mines_[i] == 0); // step 3e: clear mines first
}

int Game::add_structure(Kind k, CellPos c, int rotation) {
	Structure s;
	s.kind = k;
	s.x = c.x;
	s.y = c.y;
	s.rotation = normalize_rotation(rotation);
	footprint(k, s.rotation, s.w, s.h);
	s.max_hp = kind_info(k).hp;
	if (k == Kind::Wall) {
		s.tier = 1; // build_wall_line sets the tier it builds at
		s.max_hp = WALL_TIER_HP[1];
	} else if (is_gate(k)) {
		s.tier = 1; // place() sets the tier of the wall it is set in
		s.max_hp = gate_max_hp(k, 1);
	}
	s.hp = s.max_hp;
	if (k == Kind::MgNest) {
		const Vec2 p = cell_center(c.x, c.y);
		s.mg.reset(p.x, p.y, rotation_to_yaw(s.rotation));
	} else if (k == Kind::Ciws) {
		ciws_setup(s);
	} else if (is_artillery(k)) {
		s.arty.yaw = rotation_to_yaw(s.rotation);
	} else if (k == Kind::DroneStation) {
		const Vec2 p = s.center(); // step 3e: the drone sits on its pad
		s.drone.x = p.x;
		s.drone.y = p.y;
	}
	// Reuse a dead slot.
	int idx = -1;
	for (size_t i = 0; i < structures.size(); ++i) {
		if (!structures[i].alive()) {
			idx = static_cast<int>(i);
			break;
		}
	}
	if (idx < 0) {
		idx = static_cast<int>(structures.size());
		structures.push_back(s);
	} else {
		structures[static_cast<size_t>(idx)] = s;
	}
	if (k == Kind::Helipad || k == Kind::Airstrip) {
		structures[static_cast<size_t>(idx)].air = air_alloc(idx); // its (empty) aircraft slot
	}
	// Every footprint cell points at the structure (callers checked the footprint is on the map).
	for (int oy = 0; oy < s.h; ++oy) {
		for (int ox = 0; ox < s.w; ++ox) {
			const CellPos fc{ c.x + ox, c.y + oy };
			struct_at[static_cast<size_t>(cell_index(fc))] = idx;
			const bool was_forest = terrain.at(fc.x, fc.y) == Terrain::Forest;
			if (terrain.clear_trees(fc.x, fc.y) || was_forest) {
				++trees_version; // step 3f: the vehicle cost grid keys on this too (forest -> grass)
			}
			rubble.erase(std::remove(rubble.begin(), rubble.end(), fc), rubble.end());
		}
	}
	if (s.kind == Kind::Airstrip) {
		++trees_version; // the render keeps tree crowns off the strip like off a road
	}
	flow_dirty_ = true;
	jobs_dirty_ = true;
	++structures_version;
	rebuild_power_nodes(); // so get_power_links() is right immediately, even while paused
	return idx;
}

void Game::remove_structure(int idx, bool destroyed) {
	Structure &s = structures[static_cast<size_t>(idx)];
	const Kind k = s.kind;
	for (int oy = 0; oy < s.h; ++oy) {
		for (int ox = 0; ox < s.w; ++ox) {
			struct_at[static_cast<size_t>(cell_index({ s.x + ox, s.y + oy }))] = -1;
		}
	}
	const CellPos c = s.cell();
	const int sw = s.w, sh = s.h;
	if (s.upgrade_to > 0) {
		upgrade_removed(idx); // drops out of the upgrade queue, refunds the cost difference
	}
	if (k == Kind::ResearchTent) {
		research_tent_lost(idx); // its node pauses (progress kept) and goes back to the queue head
	}
	structure_lost_crew(idx, destroyed);
	soldiers_lost_with(idx, destroyed); // step 3d: soldiers on a destroyed wall cell fall; bed buildings
	vehicles_building_lost(idx); // step 3f: vehicles in its bays drive out / lose their bay
	const bool mount = wall_mount(s);
	air_free(idx); // a helipad / airstrip loses its aircraft (parked, or in the air: diverted)
	s.kind = Kind::None;
	s.jobs_filled = 0;
	flow_dirty_ = true;
	jobs_dirty_ = true;
	++structures_version;
	rebuild_power_nodes();
	if (is_storage(k)) {
		clamp_to_caps(); // excess is lost
	}
	if (destroyed) {
		if (k == Kind::Wall || is_gate(k) || mount) {
			for (int oy = 0; oy < sh; ++oy) { // a vehicle gate leaves 3 cells of rubble
				for (int ox = 0; ox < sw; ++ox) {
					rubble.push_back(CellPos{ c.x + ox, c.y + oy });
				}
			}
			++walls_breached;
			GameEvent e;
			e.type = GameEvent::WallBreached;
			e.cell = c;
			events.push_back(e);
		}
		GameEvent e;
		e.type = GameEvent::StructureDestroyed;
		e.cell = c;
		e.kind = k;
		events.push_back(e);
		if (k == Kind::CommandPost) {
			trigger_game_over("GAME_OVER_COMMAND_POST_LOST");
		}
	}
}

int Game::hp_band(float hp, float max_hp) {
	if (hp <= 0.0f || max_hp <= 0.0f) {
		return 0;
	}
	const int b = static_cast<int>(std::ceil(hp / max_hp * static_cast<float>(FLOW_HP_BANDS) - 1e-4f));
	return b < 1 ? 1 : (b > FLOW_HP_BANDS ? FLOW_HP_BANDS : b);
}

void Game::damage_structure(int idx, float dmg) {
	Structure &s = structures[static_cast<size_t>(idx)];
	if (creative_ && s.kind == Kind::CommandPost) {
		return;
	}
	const int band = hp_band(s.hp, s.max_hp);
	s.hp -= dmg;
	++walls_hp_version;
	// Only walls, gates and MG nests have an HP-dependent flow cost (see rebuild_flow).
	if (has_hp_cost(s.kind) && hp_band(s.hp, s.max_hp) != band) {
		flow_hp_dirty_ = true;
	}
	if (s.hp <= 0.0f) {
		remove_structure(idx, true);
	}
}

// Snapped line (straight or 45 degrees) from `from` towards `to`, up to and including the first
// off-map cell (callers check in_bounds).
void Game::line_cells(CellPos from, CellPos to, std::vector<CellPos> &out) const {
	out.clear();
	// Cells come straight from script (any int32). Do the delta in 64 bit and clamp it to a span
	// longer than any line on the map, so the snapping maths below cannot overflow; the walk stops
	// at the first off-map cell anyway, so clamping never changes the result.
	auto delta = [](int a, int b) {
		const int64_t lim = 2 * static_cast<int64_t>(MAP_W + MAP_H);
		const int64_t d = static_cast<int64_t>(b) - static_cast<int64_t>(a);
		return static_cast<int>(d < -lim ? -lim : (d > lim ? lim : d));
	};
	const int dx = delta(from.x, to.x), dy = delta(from.y, to.y);
	const int adx = std::abs(dx), ady = std::abs(dy);
	int n, sx = 0, sy = 0;
	// Snap to straight or 45 degrees.
	if (adx > 2 * ady) {
		n = adx;
		sx = dx > 0 ? 1 : -1;
	} else if (ady > 2 * adx) {
		n = ady;
		sy = dy > 0 ? 1 : -1;
	} else {
		n = (adx + ady) / 2;
		sx = dx > 0 ? 1 : -1;
		sy = dy > 0 ? 1 : -1;
	}
	for (int i = 0; i <= n; ++i) {
		// from is in int range and |sx * i| <= the clamped span: do the sum in 64 bit anyway.
		const int64_t x = static_cast<int64_t>(from.x) + sx * i, y = static_cast<int64_t>(from.y) + sy * i;
		const CellPos c{ static_cast<int>(std::max<int64_t>(INT32_MIN, std::min<int64_t>(INT32_MAX, x))),
			static_cast<int>(std::max<int64_t>(INT32_MIN, std::min<int64_t>(INT32_MAX, y))) };
		out.push_back(c);
		if (!in_bounds(c)) {
			break;
		}
	}
}

int Game::resolve_tier(int tier) const {
	if (tier < 1) {
		return best_wall_tier();
	}
	return tier > WALL_TIERS ? WALL_TIERS : tier;
}

WallPreview Game::preview_wall_line(CellPos from, CellPos to, int tier) const {
	WallPreview p;
	p.tier = resolve_tier(tier);
	std::vector<CellPos> line;
	line_cells(from, to, line);
	p.valid = !game_over;
	for (const CellPos &c : line) {
		if (!in_bounds(c)) {
			p.valid = false;
			if (p.reason.empty()) {
				p.reason = "ERR_OFF_MAP";
			}
			break;
		}
		const Structure *s = structure_at(c);
		if (s && (s->kind == Kind::Wall || is_gate(s->kind) || wall_mount(*s))) {
			continue; // already walled: free
		}
		p.cells.push_back(c);
		if (!cell_buildable(c)) {
			p.valid = false;
			if (p.reason.empty()) {
				p.reason = s ? "ERR_OCCUPIED" : "ERR_NOT_BUILDABLE";
			}
		} else if (bay_exit_cell(cell_index(c))) {
			p.valid = false; // hull fix round: in front of a garage / hangar door
			if (p.reason.empty()) {
				p.reason = "ERR_BLOCKS_EXIT";
			}
		} else if (outpost_on(c, 1, 1)) {
			p.valid = false;
			if (p.reason.empty()) {
				p.reason = "ERR_OUTPOST";
			}
		}
		p.cost += WALL_TIER_COST[p.tier];
	}
	if (p.cells.empty()) {
		p.valid = false;
	}
	if (!research_done(research_for_tier(p.tier))) {
		p.valid = false;
		p.reason = "ERR_NOT_RESEARCHED";
	}
	if (game_over) {
		p.reason = "ERR_GAME_OVER";
	}
	if (p.valid && p.cost > materials) {
		p.valid = false;
		p.reason = "ERR_NO_MATERIALS";
	}
	return p;
}

int Game::build_wall_line(CellPos from, CellPos to, int tier) {
	const WallPreview p = preview_wall_line(from, to, tier);
	if (!p.valid || p.cost > materials) {
		return 0;
	}
	for (const CellPos &c : p.cells) {
		Structure &w = structures[static_cast<size_t>(add_structure(Kind::Wall, c, 0))];
		w.tier = p.tier;
		w.max_hp = w.hp = WALL_TIER_HP[p.tier];
	}
	materials -= p.cost;
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	return static_cast<int>(p.cells.size());
}

PlaceCheck Game::can_place(const std::string &kind_name, CellPos cell, int rotation) const {
	PlaceCheck r;
	const Kind k = kind_from_name(kind_name);
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (k == Kind::None) {
		r.reason = "ERR_UNKNOWN_KIND";
		return r;
	}
	r.cost = kind_info(k).cost;
	if (!kind_unlocked(k)) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(research_for_kind(k)).id;
		return r;
	}
	if (!in_bounds(cell)) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	if (k == Kind::Gate) {
		const Structure *s = structure_at(cell);
		if (!s || s->kind != Kind::Wall) {
			r.reason = "ERR_GATE_NEEDS_WALL";
			return r;
		}
	} else if (k == Kind::VehicleGate) {
		// Step 3f playtest: `cell` is the middle cell; 3 cells in a straight line (along x at rotation 0 / 4,
		// along z at 2 / 6), each a wall cell (replaced) or a free buildable cell (roads may stay under it).
		// Hull fix round: a normal gate cell may be under it too (replaced, refunded like a demolish).
		const CellPos o = vehicle_gate_origin(cell, rotation);
		const int ax = (normalize_rotation(rotation) / 2) % 2 == 0 ? 1 : 0;
		for (int i = 0; i < 3; ++i) {
			const CellPos c{ o.x + i * ax, o.y + i * (1 - ax) };
			if (!in_bounds(c)) {
				r.reason = "ERR_OFF_MAP";
				return r;
			}
			const Structure *s = structure_at(c);
			if (s) {
				if (s->kind != Kind::Wall && s->kind != Kind::Gate) {
					r.reason = "ERR_OCCUPIED";
					return r;
				}
				continue;
			}
			const Terrain t = terrain.at(c.x, c.y);
			if (t == Terrain::Water || t == Terrain::House || mine_at(cell_index(c)) != 0 || trench_at(cell_index(c)) != 0) {
				r.reason = "ERR_NOT_BUILDABLE";
				return r;
			}
			if (outpost_on(c, 1, 1)) {
				r.reason = "ERR_OUTPOST";
				return r;
			}
		}
	} else {
		int fw = 1, fh = 1;
		footprint(k, rotation, fw, fh);
		if (outpost_on(cell, fw, fh)) {
			r.reason = "ERR_OUTPOST";
			return r;
		}
		if (fw * fh > 1) {
			// Multi-cell: `cell` is the top-left (min x, min y) of the rotated footprint; every cell
			// must be on the map, buildable and free. Anchor is in bounds, so no overflow below.
			for (int oy = 0; oy < fh; ++oy) {
				for (int ox = 0; ox < fw; ++ox) {
					if (!cell_buildable({ cell.x + ox, cell.y + oy })) {
						r.reason = "ERR_FOOTPRINT_BLOCKED";
						return r;
					}
					if (!roads_.empty() && roads_[static_cast<size_t>(cell_index({ cell.x + ox, cell.y + oy }))] != 0) {
						r.reason = "ERR_ROAD"; // step 3f: nothing but walls and gates on a player road
						return r;
					}
				}
			}
		} else {
			const Terrain t = terrain.at(cell.x, cell.y);
			if (t == Terrain::Water || t == Terrain::House) {
				r.reason = "ERR_NOT_BUILDABLE";
				return r;
			}
			const Structure *s = structure_at(cell);
			if (!s && mine_at(cell_index(cell)) != 0) {
				r.reason = "ERR_NOT_BUILDABLE"; // step 3e: a mine cell (armed or spent) is cleared first
				return r;
			}
			if (!s && trench_at(cell_index(cell)) != 0) {
				r.reason = "ERR_NOT_BUILDABLE"; // a trench (marked or dug) is cancelled / filled in first
				return r;
			}
			// An MG tower may be mounted on a wall cell (the wall stays part of it); a CIWS too, on a
			// tier 6 or 7 wall only (step 3d); a motion sensor on any wall (step 3e).
			if (s && !((k == Kind::MgNest || k == Kind::Ciws || k == Kind::MotionSensor || k == Kind::Searchlight) && s->kind == Kind::Wall)) {
				r.reason = "ERR_OCCUPIED";
				return r;
			}
			if (k == Kind::Stairs && !s && !stairs_site(cell)) {
				r.reason = "ERR_STAIRS_NEED_WALKWAY"; // against a tier 4, 6 or 7 wall (or an MG deck)
				return r;
			}
			if (s && k == Kind::Ciws && s->tier < CIWS_MIN_WALL_TIER) {
				r.reason = "ERR_WALL_TOO_LOW";
				return r;
			}
			if (!s && !roads_.empty() && roads_[static_cast<size_t>(cell_index(cell))] != 0) {
				r.reason = "ERR_ROAD"; // step 3f: walls (wall line) and gates (on a wall) only
				return r;
			}
		}
	}
	{
		// Hull fix round: the two cells straight in front of an existing garage / hangar bay door stay clear
		// (only roads go there).
		int x0 = cell.x, y0 = cell.y, fw = 1, fh = 1;
		if (k == Kind::VehicleGate) {
			const CellPos o = vehicle_gate_origin(cell, rotation);
			const bool along_x = (normalize_rotation(rotation) / 2) % 2 == 0;
			x0 = o.x;
			y0 = o.y;
			fw = along_x ? 3 : 1;
			fh = along_x ? 1 : 3;
		} else if (k != Kind::Gate) {
			footprint(k, rotation, fw, fh);
		}
		for (int oy = 0; oy < fh; ++oy) {
			for (int ox = 0; ox < fw; ++ox) {
				if (bay_exit_cell(cell_index({ x0 + ox, y0 + oy }))) {
					r.reason = "ERR_BLOCKS_EXIT";
					return r;
				}
			}
		}		if (is_gate(k) && trench_near_gate_site(x0, y0, fw, fh)) {
			// Trenches keep TRENCH_GATE_KEEP cells clear around gates; the same lane is kept the other way
			// round: a gate is refused next to a marked or dug trench (cancel / fill it in first).
			r.reason = "ERR_TRENCH_AT_GATE";
			return r;
		}
	}
	if ((k == Kind::Garage || k == Kind::HeavyHangar) && !road_access(k, cell, rotation)) {
		r.reason = "ERR_NO_ROAD_ACCESS"; // step 3f: a road / path / gate in front of the doors
		return r;
	}
	if (k == Kind::Garage || k == Kind::HeavyHangar) {
		// Step 3f playtest: the doors must really lead out: two drivable cells straight in front of each bay
		// door, connected to the post or the map edge (a wall one cell away is no exit).
		Structure tmp;
		tmp.kind = k;
		tmp.x = cell.x;
		tmp.y = cell.y;
		tmp.rotation = normalize_rotation(rotation);
		footprint(k, tmp.rotation, tmp.w, tmp.h);
		if (!vehicle_exit_ok(tmp)) {
			r.reason = "ERR_NO_EXIT";
			return r;
		}
	}
	if (k == Kind::RadarTower && radar_towers() >= RADAR_MAX) {
		r.reason = "ERR_LIMIT_REACHED"; // step 3e: max 2 radar towers
		return r;
	}
	if (k == Kind::Helipad && helipads_built() >= HELIPAD_MAX) {
		r.reason = "ERR_LIMIT_REACHED"; // air wing: max 4 helipads
		return r;
	}
	if (k == Kind::Airstrip && airstrips_built() >= AIRSTRIP_MAX) {
		r.reason = "ERR_LIMIT_REACHED"; // air wing: one airstrip
		return r;
	}
	if (k == Kind::RadioMast && radio_masts() >= RADIO_MAX) {
		r.reason = "ERR_LIMIT_REACHED"; // balance pass 2: max 2 radio masts
		return r;
	}
	if (k == Kind::SupplyDepot && supply_depots() >= DEPOT_MAX) {
		r.reason = "ERR_LIMIT_REACHED"; // balance pass 1: max 3 supply depots
		return r;
	}
	if (materials < r.cost) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.valid = true;
	return r;
}

bool Game::place(const std::string &kind_name, CellPos cell, int rotation) {
	if (!can_place(kind_name, cell, rotation).valid) {
		return false;
	}
	const Kind k = kind_from_name(kind_name);
	materials -= kind_info(k).cost;
	float wall_hp = -1.0f, wall_max = 0.0f;
	int wall_tier = 1;
	std::vector<std::pair<size_t, size_t>> on_cell; // step 3d: soldiers on that wall cell
	if (k == Kind::Gate || k == Kind::MgNest || k == Kind::Ciws || k == Kind::MotionSensor || k == Kind::Searchlight) {
		const int32_t wi = struct_at[static_cast<size_t>(cell_index(cell))];
		if (wi >= 0) {
			if (k != Kind::Gate) {
				on_cell = soldiers_on_cell(cell_index(cell));
			}
			// Gate replaces the wall; an MG tower absorbs it (wall-mounted MG). A queued upgrade of that
			// wall is refunded by remove_structure.
			const Structure &w = structures[static_cast<size_t>(wi)];
			wall_hp = w.hp;
			wall_max = w.max_hp;
			wall_tier = w.tier;
			remove_structure(wi, false);
		}
	}
	if (k == Kind::VehicleGate) {
		// Step 3f playtest: replaces the wall cells under it (queued upgrades refunded by remove_structure).
		// A normal gate under it is replaced too and refunded like a demolish (half its cost).
		const CellPos o = vehicle_gate_origin(cell, rotation);
		const int ax = (normalize_rotation(rotation) / 2) % 2 == 0 ? 1 : 0;
		int refund = 0, vtier = 1;
		for (int i = 0; i < 3; ++i) {
			const int32_t wi = struct_at[static_cast<size_t>(cell_index({ o.x + i * ax, o.y + i * (1 - ax) }))];
			if (wi >= 0) {
				if (structures[static_cast<size_t>(wi)].kind == Kind::Gate) {
					refund += kind_info(Kind::Gate).cost / 2;
				}
				vtier = std::max(vtier, structures[static_cast<size_t>(wi)].tier);
				remove_structure(wi, false);
			}
		}
		add_materials_capped(refund);
		Structure &vg = structures[static_cast<size_t>(add_structure(k, o, rotation))];
		vg.tier = std::max(1, std::min(WALL_TIERS, vtier)); // as strong as the wall it cuts into
		vg.max_hp = vg.hp = gate_max_hp(k, vg.tier);
		vg.gate_yaw = ax ? yaw_of(1.0f, 0.0f) : yaw_of(0.0f, 1.0f); // the wall line runs along the gate
		if (!clock.is_night()) {
			construction_ = 1.0f;
		}
		ensure_jobs();
		return true;
	}
	const int idx = add_structure(k, cell, rotation);
	Structure &s = structures[static_cast<size_t>(idx)];
	if ((k == Kind::MgNest || k == Kind::Ciws || k == Kind::MotionSensor || k == Kind::Searchlight) && wall_hp >= 0.0f) {
		s.on_wall = true;
		s.tier = wall_tier; // the wall keeps its tier under the MG (and when the MG is demolished)
		s.max_hp += wall_max;
		s.hp += wall_hp;
		mount_setup(s); // on a sponson outside the wall face, sweeping along the wall
		soldiers_back_on_cell(cell_index(cell), on_cell); // an MG deck is still a walkway
	}
	if (k == Kind::Gate && wall_hp >= 0.0f) {
		s.tier = std::max(1, std::min(WALL_TIERS, wall_tier)); // as strong as the wall it is set in
		s.max_hp = s.hp = gate_max_hp(k, s.tier);
	}
	if (k == Kind::Gate) {
		// Gate runs along the wall: look at neighbouring wall cells.
		auto wall = [&](int ox, int oy) {
			const Structure *n = structure_at({ cell.x + ox, cell.y + oy });
			return n && (n->kind == Kind::Wall || is_gate(n->kind) || wall_mount(*n));
		};
		if (wall(-1, 0) || wall(1, 0)) {
			s.gate_yaw = yaw_of(1.0f, 0.0f);
		} else if (wall(0, -1) || wall(0, 1)) {
			s.gate_yaw = yaw_of(0.0f, 1.0f);
		} else if (wall(1, 1) || wall(-1, -1)) {
			s.gate_yaw = yaw_of(1.0f, 1.0f);
		} else if (wall(1, -1) || wall(-1, 1)) {
			s.gate_yaw = yaw_of(1.0f, -1.0f);
		} else {
			s.gate_yaw = rotation_to_yaw(s.rotation);
		}
	}
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	ensure_jobs();
	return true;
}

CellPos Game::vehicle_gate_origin(CellPos middle, int rotation) {
	return (normalize_rotation(rotation) / 2) % 2 == 0 ? CellPos{ middle.x - 1, middle.y } : CellPos{ middle.x, middle.y - 1 };
}

bool Game::demolish(CellPos cell) {
	const Structure *s = structure_at(cell);
	if (!s || s->kind == Kind::CommandPost || game_over) {
		return false;
	}
	// Walls refund half of their current tier's cost.
	// Building levels: the materials paid for levels count too.
	int paid = s->kind == Kind::Wall ? WALL_TIER_COST[std::max(1, std::min(WALL_TIERS, s->tier))] : kind_info(s->kind).cost;
	for (int l = 1; l <= std::min(s->level, BUILDING_LEVEL_MAX); ++l) {
		paid += building_level_cost(s->kind, l);
	}
	const int refund = paid / 2;
	const bool restore_wall = wall_mount(*s);
	const int restore_tier = std::max(1, std::min(WALL_TIERS, s->tier));
	const CellPos origin = s->cell(); // any footprint cell demolishes the whole structure
	const std::vector<std::pair<size_t, size_t>> on_cell = restore_wall ? soldiers_on_cell(cell_index(origin)) : std::vector<std::pair<size_t, size_t>>();
	remove_structure(struct_at[static_cast<size_t>(cell_index(cell))], false);
	if (restore_wall) {
		// The wall under a wall-mounted MG stays (new, full HP, same tier).
		Structure &w = structures[static_cast<size_t>(add_structure(Kind::Wall, origin, 0))];
		w.tier = restore_tier;
		w.max_hp = w.hp = WALL_TIER_HP[restore_tier];
		soldiers_back_on_cell(cell_index(origin), on_cell); // step 3d: still on a walkway tier
	}
	add_materials_capped(refund); // after the removal: a demolished warehouse lowers the cap first
	ensure_jobs();
	return true;
}

bool Game::toggle_gate(CellPos cell) {
	if (!in_bounds(cell)) {
		return false;
	}
	const int32_t i = struct_at[static_cast<size_t>(cell_index(cell))];
	if (i < 0 || !is_gate(structures[static_cast<size_t>(i)].kind)) {
		return false;
	}
	Structure &s = structures[static_cast<size_t>(i)];
	s.gate_open = !s.gate_open;
	flow_dirty_ = true;
	return s.gate_open;
}

bool Game::rotate_structure(CellPos cell, int rotation) {
	if (!in_bounds(cell) || game_over) {
		return false;
	}
	const int32_t i = struct_at[static_cast<size_t>(cell_index(cell))];
	if (i < 0 || (structures[static_cast<size_t>(i)].kind != Kind::MgNest && structures[static_cast<size_t>(i)].kind != Kind::Searchlight)) {
		return false;
	}
	Structure &s = structures[static_cast<size_t>(i)];
	if (s.kind == Kind::Searchlight) { // power-grid pass: the lamp sweeps round its new facing
		s.rotation = normalize_rotation(rotation);
		return true;
	}
	s.rotation = normalize_rotation(rotation);
	if (s.on_wall) {
		// A wall MG faces out from its sponson; R moves it to the other face of the wall.
		s.mount_in = !s.mount_in;
		mount_setup(s);
		return true;
	}
	s.mg.yaw_center = rotation_to_yaw(s.rotation);
	s.mg.target = -1;
	s.mg.retarget_timer = 0.0f;
	s.mg.fire_acc = 0.0f;
	return true; // the renderer follows mg.yaw every frame, no visual rebuild needed
}

void Game::skip_to_night() {
	if (!clock.is_night()) {
		clock.minutes = NIGHT_START_MIN - 0.01f;
	}
}

// ---------------------------------------------------------------- flow field

bool Game::is_blocked(int cell) const {
	const size_t i = static_cast<size_t>(cell);
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water || t == Terrain::House) {
		return true;
	}
	const int32_t s = struct_at[i];
	return s >= 0 && blocks_movement(structures[static_cast<size_t>(s)].kind, structures[static_cast<size_t>(s)]);
}

void Game::rebuild_flow() {
	invalidate_vehicle_grid(); // step 3f: callers (tests, dev tools) may have edited the terrain
	const size_t n = static_cast<size_t>(terrain.w * terrain.h);
	flow_cost_.resize(n);
	flow_diag_.resize(n);
	flow_goals_.clear();
	std::vector<float> &cost = flow_cost_;
	std::vector<uint8_t> &diag = flow_diag_;
	std::vector<FlowGoal> &goals = flow_goals_;
	// Wall cost from the HP band (HP rounded up to a quarter of max), not the exact HP.
	auto wall_cost = [](const Structure &s) {
		const float banded = s.max_hp * static_cast<float>(hp_band(s.hp, s.max_hp)) / static_cast<float>(FLOW_HP_BANDS);
		return 1.0f + banded * WALL_COST_PER_HP / dead_damage_share(s);
	};
	for (size_t i = 0; i < n; ++i) {
		float c = terrain_cost(terrain.cells[i]);
		uint8_t d = c < 0.0f ? 1 : 0;
		const int32_t si = struct_at[i];
		if (si >= 0) {
			const Structure &s = structures[static_cast<size_t>(si)];
			switch (s.kind) {
				case Kind::Wall:
				case Kind::MgNest:
				case Kind::Ciws:
					c = wall_cost(s);
					d = 1;
					break;
				case Kind::Gate:
				case Kind::VehicleGate:
					if (blocks_movement(s.kind, s)) {
						c = wall_cost(s);
						d = 1;
					}
					break;
				case Kind::Generator:
					c = 1.0f;
					d = 1;
					goals.push_back({ static_cast<int>(i), s.running ? 0.0f : 25.0f });
					break;
				case Kind::CommandPost:
					c = 1.0f;
					d = 1;
					goals.push_back({ static_cast<int>(i), 15.0f });
					break;
				default:
					if (blocks_movement(s.kind, s)) { // economy buildings: like a wall of their HP
						c = wall_cost(s);
						d = 1;
					}
					break;
			}
		}
		// Bridges are road on water: walkable.
		if (terrain.bridge[i]) {
			c = si >= 0 ? c : terrain_cost(Terrain::Road);
			d = si >= 0 ? d : 0;
		}
		cost[i] = c;
		diag[i] = d;
	}
	flow.compute(terrain.w, terrain.h, cost, diag, goals);
	++flow_rebuilds;
	flow_dirty_ = false;
	flow_hp_dirty_ = false;
	flow_hp_timer_ = 0.0f;
}

// ---------------------------------------------------------------- power

void Game::rebuild_power_nodes() {
	power_nodes.clear();
	power_node_struct.clear();
	for (size_t i = 0; i < structures.size(); ++i) {
		const Structure &s = structures[i];
		PowerNode n;
		const Vec2 p = s.center();
		n.x = p.x;
		n.y = p.y;
		if (s.kind == Kind::Generator) {
			n.role = PowerRole::Generator;
			n.source_active = fuel > 0.0f;
		} else if (s.kind == Kind::Windmill || s.kind == Kind::Battery) {
			n.role = PowerRole::Generator; // sources: carry power like a generator
			n.source_active = true;
		} else if (s.kind == Kind::Pole) {
			n.role = PowerRole::Pole;
			const int lvl = std::clamp(s.level, 0, BUILDING_LEVEL_MAX); // building levels: pylons
			n.reach = POLE_LEVEL_REACH[lvl];
			n.feed = POLE_LEVEL_FEED[lvl];
		} else if (s.kind == Kind::MgNest || is_gate(s.kind) || s.kind == Kind::WaterPump || s.kind == Kind::Barracks || s.kind == Kind::Ciws ||
				s.kind == Kind::MotionSensor || s.kind == Kind::DroneStation || s.kind == Kind::RadarTower || s.kind == Kind::Garage ||
				s.kind == Kind::HeavyHangar || s.kind == Kind::RadioMast || s.kind == Kind::Searchlight) {
			n.role = PowerRole::Consumer;
		} else {
			continue;
		}
		power_nodes.push_back(n);
		power_node_struct.push_back(static_cast<int32_t>(i));
	}
	// The coal plant (a source while it runs) and the pylons of the old line that stand.
	if (terrain.plant.exists()) {
		PowerNode n;
		const Vec2 p = terrain.plant.gantry();
		n.x = p.x;
		n.y = p.y;
		n.role = plant_.on ? PowerRole::Generator : PowerRole::Pole;
		n.reach = PYLON_REACH;
		n.feed = PYLON_FEED;
		if (plant_.held) {
			power_nodes.push_back(n);
			power_node_struct.push_back(-1);
		}
	}
	for (size_t i = 0; i < pylons_.size(); ++i) {
		if (!pylons_[i].standing) {
			continue;
		}
		PowerNode n;
		const Vec2 p = terrain.pylons[i].center();
		n.x = p.x;
		n.y = p.y;
		n.role = PowerRole::Pole;
		n.reach = PYLON_REACH;
		n.feed = PYLON_FEED;
		power_nodes.push_back(n);
		power_node_struct.push_back(-2 - static_cast<int32_t>(i));
	}
	power_links = compute_power(power_nodes);
	for (Structure &s : structures) {
		s.grid = -1;
	}
	for (size_t k = 0; k < power_nodes.size(); ++k) {
		if (power_node_struct[k] < 0) {
			continue;
		}
		Structure &s = structures[static_cast<size_t>(power_node_struct[k])];
		s.connected = power_nodes[k].connected;
		s.grid = power_nodes[k].grid;
	}
	power_dirty_ = false;
	++power_version;
}

// Switchboard, per connected grid (docs/ARCHITECTURE.md "Step 3a contract", power upgrade):
// wind first, then batteries, then generators. Generators only start when the wind is short and
// either the grid's batteries are below gen_threshold (or it has none) or the batteries cannot give
// enough power (BATTERY_MAX_KW each); with quiet_nights they never run at night. A running
// generator keeps running until its batteries are GEN_HYSTERESIS above the threshold. Wind surplus,
// and the spare capacity of generators that run anyway, charge the batteries (efficiency 0.9,
// BATTERY_MAX_KW each). Consumers are served greedily: defences (is_defence_consumer) first, then
// the rest, each in structure order (balance pass 7).
void Game::update_power(float game_hours) {
	if (power_dirty_) {
		rebuild_power_nodes();
	}
	const bool night = clock.is_night();
	const bool has_fuel = fuel > 0.0f;
	const bool gens_allowed = has_fuel && !(quiet_nights_ && night);
	int ngrids = 0;
	for (const PowerNode &n : power_nodes) {
		ngrids = std::max(ngrids, n.grid + 1);
	}
	std::vector<PowerGrid> &grids = grids_;
	grids.assign(static_cast<size_t>(ngrids), PowerGrid()); // keeps its capacity: no per-step allocation
	const float wind_out = WINDMILL_KW * std::pow(clampf(wind_, 0.0f, 1.0f), 1.5f);
	auto need_of = [&](const Structure &s) {
		switch (s.kind) {
			case Kind::MgNest:
				// Step 3d: an automatic turret draws 1 kW for its sensors (not in hold mode).
				// Hold = quiet and dark: an automatic tower in hold draws nothing, searchlight off too.
				if (s.automatic && s.mode == TurretMode::Hold) {
					return 0.0f;
				}
				return (night ? SEARCHLIGHT_KW : 0.0f) + (s.automatic ? AUTO_TURRET_KW : 0.0f);
			case Kind::Ciws:
				return s.mode != TurretMode::Hold ? CIWS_KW : 0.0f;
			case Kind::Gate:
			case Kind::VehicleGate:
				return GATE_MOTOR_KW;
			case Kind::WaterPump:
				return s.jobs_filled > 0 && !water_pumps_idle_ ? WATER_PUMP_KW : 0.0f; // only draws while staffed and the store is not full
			case Kind::Barracks:
				return night ? BARRACKS_KW : 0.0f; // lights
			// Step 3e
			case Kind::MotionSensor:
				return SENSOR_KW;
			case Kind::DroneStation: // only while the docked drone charges
				return (s.drone.state == DroneMode::Charging || (s.drone.state == DroneMode::Docked && s.drone.battery < 1.0f)) ? DRONE_STATION_KW : 0.0f;
			case Kind::RadarTower: // building levels: bigger radars draw more
				return RADAR_LEVEL_KW[std::clamp(s.level, 0, BUILDING_LEVEL_MAX)];
			case Kind::Garage: // step 3f
				return GARAGE_KW;
			case Kind::HeavyHangar:
				return HANGAR_KW;
			case Kind::RadioMast: // balance pass 2
				return RADIO_KW;
			case Kind::Searchlight: // power-grid pass: at night unless switched off
				// A dark lamp (hold, or an alert mode with nothing to see) draws nothing.
				return night && (s.mode == TurretMode::Auto || (s.mode != TurretMode::Hold && s.mode_ok)) ? SEARCHLIGHT_KW : 0.0f;
			default:
				return 0.0f;
		}
	};
	for (Structure &s : structures) {
		if (!s.connected || s.grid < 0 || s.grid >= ngrids) {
			continue;
		}
		PowerGrid &g = grids[static_cast<size_t>(s.grid)];
		switch (s.kind) {
			case Kind::Generator:
				g.gens += has_fuel ? 1 : 0;
				g.was_running = g.was_running || s.running;
				break;
			case Kind::Windmill: { // building levels: bigger rotors, same wind curve
				const float out = wind_out * WINDMILL_LEVEL_KW[std::clamp(s.level, 0, BUILDING_LEVEL_MAX)] / WINDMILL_KW;
				g.wind += out;
				s.production = out;
				break;
			}
			case Kind::Battery:
				g.e += s.charge;
				g.cap += BATTERY_KWH;
				++g.batteries;
				break;
			default:
				g.demand += need_of(s);
				break;
		}
	}
	plant_connected_ = false;
	if (plant_.on) {
		for (size_t k = 0; k < power_nodes.size(); ++k) {
			if (power_node_struct[k] == -1 && power_nodes[k].grid >= 0) {
				PowerGrid &g = grids[static_cast<size_t>(power_nodes[k].grid)];
				plant_connected_ = g.demand > 0.0f || g.batteries > 0;
				g.plant = PLANT_KW;
				g.wind += PLANT_KW; // free power, like the wind
			}
		}
	}
	float demand = 0.0f, capacity = 0.0f, wind_total = 0.0f, plant_total = 0.0f;
	plant_kw_ = 0.0f;
	for (PowerGrid &g : grids) {
		demand += g.demand;
		wind_total += g.wind;
		plant_total += plant_connected_ ? g.plant : 0.0f;
		const float bat_rate = static_cast<float>(g.batteries) * BATTERY_MAX_KW;
		g.battery_kw = g.e > 0.0f ? (game_hours > 0.0f ? std::min(bat_rate, g.e / game_hours) : bat_rate) : 0.0f;
		const bool low = g.cap <= 0.0f || g.e < gen_threshold_ * g.cap;
		const bool keep = g.was_running && g.e < std::min(1.0f, gen_threshold_ + GEN_HYSTERESIS) * g.cap;
		const bool batteries_short = g.demand > g.wind + g.battery_kw;
		g.use_gen = gens_allowed && g.gens > 0 && g.demand > g.wind && (low || keep || batteries_short);
		g.left = g.wind + (g.use_gen ? GENERATOR_KW * static_cast<float>(g.gens) : 0.0f) + g.battery_kw;
		capacity += gens_allowed ? GENERATOR_KW * static_cast<float>(g.gens) : 0.0f;
	}
	// Serve consumers (balance pass 7): defences first, then the economy, each in structure order. Two
	// passes over the list instead of a sort: no allocation, same first-fit rule inside a pass.
	float unmet = 0.0f;
	int unfed = 0, unfed_defence = 0;
	Kind first_unfed = Kind::None;
	for (int pass = 0; pass < 2; ++pass) {
		const bool defence_pass = pass == 0;
		for (Structure &s : structures) {
			if (s.kind != Kind::MgNest && !is_gate(s.kind) && s.kind != Kind::WaterPump && s.kind != Kind::Barracks && s.kind != Kind::Ciws &&
					s.kind != Kind::MotionSensor && s.kind != Kind::DroneStation && s.kind != Kind::RadarTower && s.kind != Kind::Garage &&
					s.kind != Kind::HeavyHangar && s.kind != Kind::RadioMast && s.kind != Kind::Searchlight) {
				continue;
			}
			if (is_defence_consumer(s.kind) != defence_pass) {
				continue;
			}
			const float need = need_of(s);
			bool ok = false;
			if (s.connected && s.grid >= 0 && s.grid < ngrids) {
				PowerGrid &g = grids[static_cast<size_t>(s.grid)];
				// A consumer with no draw right now (searchlight by day) counts as powered when its grid has
				// any supply, so the UI does not flicker it to "unpowered" at dawn.
				ok = need > 0.0f ? g.left >= need : g.left > 0.0f;
				if (ok) {
					g.left -= need;
					g.used += need;
				} else if (need > 0.0f) {
					// On a grid, needs power, not served: the grid is short (not merely unconnected).
					++unfed;
					unfed_defence += defence_pass ? 1 : 0;
					if (first_unfed == Kind::None) {
						first_unfed = s.kind; // defences are served first, so this is a defence if any is dark
					}
				}
			}
			if (!ok) {
				unmet += need;
			}
			s.powered = ok;
		}
	}
	power_unfed_ = unfed;
	// Energy flows: wind -> generators (when running) -> batteries; spare wind, then spare running
	// generator capacity, charges the batteries.
	bool run_changed = false, links_changed = false;
	int running_total = 0;
	float fuel_gens = 0.0f;
	wind_kw_ = generator_kw_ = battery_kw_ = 0.0f;
	battery_kwh_ = battery_cap_ = 0.0f;
	for (PowerGrid &g : grids) {
		const float gen_cap = g.use_gen ? GENERATOR_KW * static_cast<float>(g.gens) : 0.0f;
		const float from_wind = std::min(g.used, g.wind);
		float rest = g.used - from_wind;
		const float from_gen = std::min(rest, gen_cap);
		rest -= from_gen;
		const float from_bat = std::min(rest, g.battery_kw); // whatever is left came from the batteries
		g.e = std::max(0.0f, g.e - from_bat * game_hours);
		// Charging (grid-side kW). Only possible when nothing was drawn from the batteries, since a
		// discharge means wind and generators were used up.
		float wind_in = 0.0f, gen_in = 0.0f;
		if (g.cap > 0.0f && game_hours > 0.0f) {
			const float room_kw = (g.cap - g.e) / (BATTERY_EFFICIENCY * game_hours);
			const float limit = std::max(0.0f, std::min(static_cast<float>(g.batteries) * BATTERY_MAX_KW, room_kw));
			wind_in = std::min(g.wind - from_wind, limit);
			gen_in = std::min(gen_cap - from_gen, limit - wind_in);
			g.e = std::min(g.cap, g.e + (wind_in + gen_in) * BATTERY_EFFICIENCY * game_hours);
		}
		const float own_wind = std::min(from_wind + wind_in, g.wind - g.plant); // the wind first, then the plant
		wind_kw_ += own_wind;
		plant_kw_ += from_wind + wind_in - own_wind;
		generator_kw_ += from_gen + gen_in;
		battery_kw_ += from_bat - (wind_in + gen_in) * BATTERY_EFFICIENCY;
		battery_kwh_ += g.e;
		battery_cap_ += g.cap;
		if (g.use_gen && (g.used > 0.0f || gen_in > 0.0f)) {
			g.running = true;
			// Load sharing: burn for as many generators as the output needs (at least one).
			const int need = static_cast<int>(std::ceil((from_gen + gen_in) / GENERATOR_KW - 1e-4f));
			fuel_gens += static_cast<float>(std::max(1, std::min(g.gens, need)));
		}
	}
	// Battery charge back onto the battery structures (same fill level across a grid).
	for (Structure &s : structures) {
		if (s.kind == Kind::Battery) {
			const bool in = s.connected && s.grid >= 0 && s.grid < ngrids;
			if (in) {
				const PowerGrid &g = grids[static_cast<size_t>(s.grid)];
				s.charge = g.cap > 0.0f ? g.e / g.cap * BATTERY_KWH : 0.0f;
			}
			s.production = 0.0f; // stock is reported as stored (charge)
		} else if (s.kind == Kind::Generator) {
			const bool r = s.connected && s.grid >= 0 && s.grid < ngrids && grids[static_cast<size_t>(s.grid)].running && has_fuel;
			if (r != s.running) {
				run_changed = true;
			}
			s.running = r;
			s.production = r ? GENERATOR_KW : 0.0f;
			running_total += r ? 1 : 0;
		}
	}
	// Power line glow follows whether the grid delivered anything.
	for (PowerLink &l : power_links) {
		const int ga = power_nodes[static_cast<size_t>(l.a)].grid;
		bool p = false;
		if (ga >= 0 && ga < ngrids && power_nodes[static_cast<size_t>(l.a)].connected && power_nodes[static_cast<size_t>(l.b)].connected) {
			const PowerGrid &g = grids[static_cast<size_t>(ga)];
			p = g.wind > 0.0f || g.e > 0.0f || (g.gens > 0 && gens_allowed);
		}
		if (p != l.powered) {
			l.powered = p;
			links_changed = true;
		}
	}
	generators_running_ = running_total;
	if (run_changed) {
		flow_dirty_ = true; // running generators attract harder
	}
	if (run_changed || links_changed) {
		++power_version;
	}
	power_demand_ = demand;
	// Wind output plus generator capacity online (connected, fuelled, allowed to run), not the draw.
	const float plant_all = plant_.on ? PLANT_KW : 0.0f;
	power_produced_ = wind_total - plant_all + plant_total + capacity; // a plant with no line to the base does not count
	power_wind_kw_ = wind_total - plant_all;
	base_powered_ = power_produced_ + battery_kwh_ > 0.0f && unmet <= 1e-4f;
	if (fuel_gens > 0.0f) {
		fuel -= GENERATOR_L_PER_HOUR * fuel_gens * game_hours;
		if (fuel <= 0.0f) {
			fuel = 0.0f;
			power_dirty_ = true;
			if (!out_of_fuel_sent_) {
				out_of_fuel_sent_ = true;
				GameEvent e;
				e.type = GameEvent::OutOfFuel;
				events.push_back(e);
			}
		}
	}
	// Balance pass 7: "power short" alert. Once per day and once per night (re-armed when the phase
	// changes), and only after some consumer has gone unfed for POWER_SHORT_DELAY_H in a row. With the
	// fuel gone the "out of fuel" alert already says why the base is dark, and with "quiet nights" on the
	// generators stay off at night by the player's own rule (no "build a generator" advice then).
	if (night != power_short_night_) {
		power_short_night_ = night;
		power_short_sent_ = false;
	}
	if (unfed > 0 && fuel > 0.0f && !(quiet_nights_ && night)) {
		power_short_hours_ += game_hours;
		if (!power_short_sent_ && power_short_hours_ >= POWER_SHORT_DELAY_H) {
			power_short_sent_ = true;
			GameEvent e;
			e.type = GameEvent::PowerShort;
			e.a = unfed;
			e.b = unfed_defence;
			e.kind = first_unfed;
			events.push_back(e);
		}
	} else {
		power_short_hours_ = 0.0f;
	}
	// Re-arm the "out of fuel" alert only once the stock is clearly back (balance pass 6: the supply
	// line refills in FUEL_RESTART_L batches, so re-arming at any litre repeated the alert each batch).
	if (fuel > 2.0f * FUEL_RESTART_L) {
		out_of_fuel_sent_ = false;
	}
}

// ---------------------------------------------------------------- horde

bool Game::find_spawn_point(float cx, float cy, float rmin, float rmax, Vec2 &out) {
	for (int tries = 0; tries < 40; ++tries) {
		const float a = rng_.range(0.0f, 2.0f * PI);
		const float r = rng_.range(rmin, rmax);
		const float px = cx + std::cos(a) * r, py = cy + std::sin(a) * r;
		const int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
		if (!terrain.in_bounds(gx, gy)) {
			continue;
		}
		const int ci = terrain.idx(gx, gy);
		if (is_blocked(ci) || !flow.reachable(ci)) {
			continue;
		}
		out = Vec2{ px, py };
		return true;
	}
	return false;
}

bool Game::find_spawn_point_in_arc(float cx, float cy, float angle, float half_width, float rmin, float rmax, Vec2 &out) {
	for (int tries = 0; tries < 40; ++tries) {
		// Widen the search window if the preferred direction is water / unreachable.
		const float spread = half_width * (1.0f + static_cast<float>(tries) * 0.25f);
		const float a = angle + rng_.range(-spread, spread);
		const float r = rng_.range(rmin, rmax);
		const float px = cx + std::cos(a) * r, py = cy + std::sin(a) * r;
		const int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
		if (px < 0.0f || py < 0.0f || !terrain.in_bounds(gx, gy)) {
			continue;
		}
		const int ci = terrain.idx(gx, gy);
		if (is_blocked(ci) || !flow.reachable(ci)) {
			continue;
		}
		out = Vec2{ px, py };
		return true;
	}
	return false;
}

void Game::spawn_night_horde(int count) {
	// Groups along an arc (HORDE_ARC wide, random direction), each at its own distance, released
	// one after another over HORDE_RELEASE_SPREAD seconds: the base is hit from several sides and
	// the waves arrive over ~60-90 s.
	const Vec2 base = cell_center(cp_cell_.x, cp_cell_.y);
	const int groups = std::min(count, rng_.range_i(HORDE_GROUPS_MIN, HORDE_GROUPS_MAX));
	const float a0 = rng_.range(0.0f, 2.0f * PI);
	const float step = groups > 1 ? HORDE_ARC / static_cast<float>(groups - 1) : 0.0f;
	std::vector<HordeGroup> made;
	for (int g = 0; g < groups; ++g) {
		HordeGroup hg;
		const float a = a0 - HORDE_ARC * 0.5f + step * static_cast<float>(g);
		if (!find_spawn_point_in_arc(base.x, base.y, a, step * 0.3f + 0.05f, HORDE_SPAWN_MIN, HORDE_SPAWN_MAX, hg.centre) &&
				!find_spawn_point(base.x, base.y, HORDE_SPAWN_MIN, HORDE_SPAWN_MAX, hg.centre)) {
			continue;
		}
		made.push_back(hg);
	}
	if (made.empty()) {
		return;
	}
	// Release order shuffled so the sweep does not always go the same way round.
	for (size_t i = made.size() - 1; i > 0; --i) {
		std::swap(made[i], made[static_cast<size_t>(rng_.range_i(0, static_cast<int>(i)))]);
	}
	const int ng = static_cast<int>(made.size());
	for (int g = 0; g < ng; ++g) {
		HordeGroup &hg = made[static_cast<size_t>(g)];
		hg.count = count / ng + (g < count % ng ? 1 : 0);
		hg.delay = ng > 1 ? HORDE_RELEASE_SPREAD * static_cast<float>(g) / static_cast<float>(ng - 1) : 0.0f;
		horde_groups_.push_back(hg);
	}
	release_horde_groups(0.0f); // the first group appears at dusk
}

void Game::release_horde_groups(float dt) {
	for (size_t k = 0; k < horde_groups_.size();) {
		HordeGroup &hg = horde_groups_[k];
		hg.delay -= dt;
		if (hg.delay > 0.0f) {
			++k;
			continue;
		}
		for (int i = 0; i < hg.count; ++i) {
			Vec2 p;
			if (!find_spawn_point(hg.centre.x, hg.centre.y, 0.0f, HORDE_GROUP_RADIUS, p)) {
				p = hg.centre;
			}
			horde.spawn(p.x, p.y, rng_.range(0.85f, 1.15f), static_cast<uint32_t>(rng_.next()));
		}
		horde_groups_.erase(horde_groups_.begin() + static_cast<std::ptrdiff_t>(k));
	}
}

int Game::pending_horde() const {
	int n = 0;
	for (const HordeGroup &hg : horde_groups_) {
		n += hg.count;
	}
	return n;
}

void Game::spawn_wanderer() {
	// From a random map edge.
	for (int tries = 0; tries < 30; ++tries) {
		int gx, gy;
		const int side = rng_.range_i(0, 3);
		const int t = rng_.range_i(0, terrain.w - 1);
		if (side == 0) {
			gx = t;
			gy = 0;
		} else if (side == 1) {
			gx = t;
			gy = terrain.h - 1;
		} else if (side == 2) {
			gx = 0;
			gy = t;
		} else {
			gx = terrain.w - 1;
			gy = t;
		}
		const int ci = terrain.idx(gx, gy);
		if (is_blocked(ci) || !flow.reachable(ci)) {
			continue;
		}
		const Vec2 p = cell_center(gx, gy);
		horde.spawn(p.x, p.y, rng_.range(0.85f, 1.15f), static_cast<uint32_t>(rng_.next()));
		return;
	}
}

// Something loud within ZOMBIE_JOG_RADIUS: the coverage grid / loop over the non-lure attractors
// (loud_near), then the few lure points (decoys, bomb sites) one by one.
bool Game::attractor_near(float px, float py) const {
	if (loud_near(px, py)) {
		return true;
	}
	const float r2 = ZOMBIE_JOG_RADIUS * ZOMBIE_JOG_RADIUS;
	for (size_t k = lure_attr_from_; k < attractors_.size(); ++k) {
		const float dx = attractors_[k].x - px, dy = attractors_[k].y - py;
		if (dx * dx + dy * dy < r2) {
			return true;
		}
	}
	return false;
}

// Something loud nearby that is not a lure point (the roam release rule: a decoy pulls, it never
// releases). The coverage grid covers exactly these attractors (attractors_[0, lure_attr_from_)).
bool Game::loud_near(float px, float py) const {
	const float r2 = ZOMBIE_JOG_RADIUS * ZOMBIE_JOG_RADIUS;
	// The grid and attractor checks first; the smoky-light ray only when they say no.
	const bool smoky = !smoky_lights_.empty();
	if (att_grid_ && px >= 0.0f && py >= 0.0f) {
		const int gx = static_cast<int>(px * (1.0f / ATTRACT_CELL)), gy = static_cast<int>(py * (1.0f / ATTRACT_CELL));
		if (gx < att_w_ && gy < att_h_) {
			const uint8_t c = att_cover_[static_cast<size_t>(gy * att_w_ + gx)];
			if (c != 1) {
				return c == 2 || (smoky && smoky_light_near(px, py));
			}
		}
	}
	const size_t n = std::min(lure_attr_from_, attractors_.size());
	for (size_t k = 0; k < n; ++k) {
		const float dx = attractors_[k].x - px, dy = attractors_[k].y - py;
		if (dx * dx + dy * dy < r2) {
			return true;
		}
	}
	return smoky && smoky_light_near(px, py); // a light seen past the smoke near it
}

// The coverage grid for loud_near / attractor_near, built when there are more than a few non-lure
// attractors (a minefield under siege); the lure points are checked one by one (attractor_near).
// Per attractor only the cells of its bounding square are visited.
void Game::build_attractor_grid() {
	const size_t n = std::min(lure_attr_from_, attractors_.size());
	att_grid_ = n > 6;
	if (!att_grid_) {
		return;
	}
	att_w_ = static_cast<int>(std::ceil(static_cast<float>(terrain.w) * CELL / ATTRACT_CELL));
	att_h_ = static_cast<int>(std::ceil(static_cast<float>(terrain.h) * CELL / ATTRACT_CELL));
	att_cover_.assign(static_cast<size_t>(att_w_ * att_h_), 0);
	// Per row of cells: the span a disc touches (marked 1 unless already 2) and the span wholly inside
	// it (2). Both spans are widened / narrowed by a small margin, so float rounding can only turn a
	// 0 or 2 into a 1 (which falls back to the exact loop), never give a wrong answer.
	const float r = ZOMBIE_JOG_RADIUS, r2 = r * r, eps = 1e-3f, inv = 1.0f / ATTRACT_CELL;
	for (size_t k = 0; k < n; ++k) {
		const Vec2 &a = attractors_[k];
		const int y0 = std::max(0, static_cast<int>(std::floor((a.y - r) * inv)));
		const int y1 = std::min(att_h_ - 1, static_cast<int>(std::floor((a.y + r) * inv)));
		for (int gy = y0; gy <= y1; ++gy) {
			const float ly = static_cast<float>(gy) * ATTRACT_CELL, hy = ly + ATTRACT_CELL;
			const float ny = std::max(0.0f, std::max(ly - a.y, a.y - hy)); // nearest / farthest row edge
			const float fy = std::max(std::fabs(ly - a.y), std::fabs(hy - a.y));
			if (ny >= r) {
				continue;
			}
			uint8_t *row = &att_cover_[static_cast<size_t>(gy * att_w_)];
			const float w1 = std::sqrt(r2 - ny * ny) + eps;
			const int t0 = std::max(0, static_cast<int>(std::floor((a.x - w1) * inv)));
			const int t1 = std::min(att_w_ - 1, static_cast<int>(std::floor((a.x + w1) * inv)));
			for (int gx = t0; gx <= t1; ++gx) {
				row[gx] = row[gx] ? row[gx] : 1;
			}
			if (fy < r - eps) {
				const float w2 = std::sqrt(r2 - fy * fy) - eps;
				const int f0 = std::max(0, static_cast<int>(std::ceil((a.x - w2) * inv)));
				const int f1 = std::min(att_w_ - 1, static_cast<int>(std::floor((a.x + w2) * inv)) - 1);
				for (int gx = f0; gx <= f1; ++gx) {
					row[gx] = 2;
				}
			}
		}
	}
}

void Game::trigger_game_over(const char *key) {
	if (game_over) {
		return;
	}
	game_over = true;
	GameEvent e;
	e.type = GameEvent::GameOver;
	e.key = key;
	events.push_back(e);
}

void Game::update_horde(float dt) {
	const int w = terrain.w, h = terrain.h;
	const float max_x = static_cast<float>(w) * CELL - 0.01f, max_y = static_cast<float>(h) * CELL - 0.01f;
	auto cell_of = [&](float px, float py) {
		int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
		gx = gx < 0 ? 0 : (gx >= w ? w - 1 : gx);
		gy = gy < 0 ? 0 : (gy >= h ? h - 1 : gy);
		return gy * w + gx;
	};
	// Can an agent step from cell a to cell b?
	auto can_step = [&](int a, int b) {
		if (a == b) {
			return true;
		}
		if (is_blocked(b)) {
			return false;
		}
		const int ax = a % w, ay = a / w, bx = b % w, by = b / w;
		if (ax != bx && ay != by) {
			// Diagonal corner: both side cells must be free (no slipping between diagonal walls).
			if (is_blocked(ay * w + bx) || is_blocked(by * w + ax)) {
				return false;
			}
		}
		return true;
	};

	// Attractors: running generators, recently firing MGs, lit searchlights.
	attractors_.clear();
	smoky_lights_.clear();
	const bool night = clock.is_night();
	// Smoke: a light-only attractor (no sound) with smoke near it goes to smoky_lights_, where each
	// walker checks the smoke between itself and the light. Sound attractors ignore smoke.
	const bool smoky = smoke_.any();
	auto add_light = [&](Vec2 p) {
		if (smoky && smoke_.near(p.x, p.y, ZOMBIE_JOG_RADIUS)) {
			smoky_lights_.push_back(p);
		} else {
			attractors_.push_back(p);
		}
	};
	for (const Structure &s : structures) {
		const bool loud = (s.kind == Kind::Generator && s.running) || (s.kind == Kind::MgNest && s.mg.firing > 0.05f) || (s.kind == Kind::Ciws && s.ciws.firing > 0.05f);
		if (loud) {
			attractors_.push_back(cell_center(s.x, s.y));
		} else if (s.kind == Kind::MgNest && night && s.powered && (s.jobs_filled > 0 || (s.automatic && s.mode != TurretMode::Hold))) {
			add_light(cell_center(s.x, s.y)); // its searchlight, silent until it fires
		}
		// Power-grid pass: a lit searchlight draws them to its pool of light, not to the lamp.
		if (s.kind == Kind::Searchlight && s.running) {
			add_light(searchlight_pool(s));
		}
	}
	// Step 3d: the troop helicopter too.
	if (troop_.phase > 0) {
		attractors_.push_back(Vec2{ troop_.x, troop_.y });
	}
	// Step 3c: the supply helicopter is loud; walkers near it jog towards it.
	if (supply_.phase > 0) {
		attractors_.push_back(Vec2{ supply_.x, supply_.y });
	}
	// Step 3f: vehicles with their headlights on at night, and vehicles firing.
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && !v.in_bay) {
			if (v.firing > 0.05f) {
				attractors_.push_back(Vec2{ v.x, v.y });
			} else if (night && v.lights) {
				add_light(Vec2{ v.x, v.y }); // headlights only
			}
		}
	}
	// Step 3e: a mine blast draws walkers for a few seconds.
	for (const MineBlast &b : blasts_) {
		if (b.t < MINE_LURE_S && !b.bomb) {
			attractors_.push_back(Vec2{ b.x, b.y });
		}
	}
	// Air support: decoys and bomb sites last (loud_near skips them: they pull, they never release).
	lure_attr_from_ = attractors_.size();
	for (const Lure &l : lures_) {
		attractors_.push_back(Vec2{ l.x, l.y });
	}
	// Jet strikes: the pass is loud at the target for JET_NOISE_S (a lure point too: never releases a roamer).
	if (jet_noise_t_ > 0.0f) {
		attractors_.push_back(jet_noise_at_);
	}
	build_attractor_grid();
	collect_outposts();

	const size_t cap = horde.capacity();
	// Trenches: only while a cell is dug or a walker is still down in one (cells filled in since).
	const bool trenches = !trench_cells_.empty() || trench_trapped_ > 0;
	if (trenches) {
		begin_horde_trench();
	}
	// Biting or down in a trench: still one of its group (or the group would end while they live).
	auto count_in_group = [&](size_t i) {
		if (any_roam_ && horde.roam[i] && roam_[horde.roam[i] - 1].active) {
			RoamGroup &rg = roam_[horde.roam[i] - 1];
			rg.sx += horde.x[i];
			rg.sy += horde.y[i];
			++rg.n;
		}
	};
	for (size_t i = 0; i < cap; ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		horde.attacking[i] = 0;
		if (i < zombie_hold_.size() && zombie_hold_[i]) {
			horde.attacking[i] = 1; // biting a soldier on the ground (step 3d): stands still
			count_in_group(i);
			if (trenches && horde.trench[i] >= 0) {
				bool skip = false; // a trapped walker biting from the pit still counts in its cell
				update_horde_trench(i, cell_of(horde.x[i], horde.y[i]), skip);
			}
			continue;
		}
		const float px = horde.x[i], py = horde.y[i];
		const int cur = cell_of(px, py);
		if (trenches) {
			bool skip = false;
			update_horde_trench(i, cur, skip); // falls in / stays down in a dug cell
			if (skip) {
				count_in_group(i);
				continue;
			}
		}
		// An outpost they found: straight at it (a decoy's group and the plant's garrison have their own goal).
		if (!posts_seen_.empty()) {
			RoamGroup *rg = any_roam_ && horde.roam[i] ? &roam_[horde.roam[i] - 1] : nullptr;
			const int p = rg && (rg->lure_id || rg->site) ? -1 : outpost_noticed(px, py);
			if (p >= 0) {
				const PostSeen &ps = posts_seen_[static_cast<size_t>(p)];
				++vehicles_[ps.vehicle].post.hunters;
				if (rg && rg->active) { // still one of its group (goes on with it if the post gets away)
					rg->sx += px;
					rg->sy += py;
					++rg->n;
				}
				const float dx = ps.x - px, dy = ps.y - py;
				const float d = std::max(0.01f, std::sqrt(dx * dx + dy * dy));
				const float st = std::min(ZOMBIE_JOG * horde.speed_mul[i] * dt, d);
				const float nx = clampf(px + dx / d * st, 0.01f, max_x), ny = clampf(py + dy / d * st, 0.01f, max_y);
				if (can_step(cur, cell_of(nx, ny))) {
					horde.x[i] = nx;
					horde.y[i] = ny;
				} else if (can_step(cur, cell_of(nx, py))) { // round the corner
					horde.x[i] = nx;
				} else if (can_step(cur, cell_of(px, ny))) {
					horde.y[i] = ny;
				}
				horde.heading[i] = yaw_of(dx, dy);
				horde.anim[i] += st * 2.2f;
				continue;
			}
		}
		// Step 3e roaming horde: walks its group's slow random route instead of the flow field, until
		// something loud nearby (an attractor) pulls it in: then it is a normal walker.
		if (any_roam_ && horde.roam[i]) {
			const int g = horde.roam[i] - 1;
			RoamGroup &rg = roam_[g];
			// Air support: a lure group jogs to its decoy / bomb site and stands around it (loud_near
			// ignores the lure points, so the decoy pulls them in instead of releasing them).
			if (!rg.active || rg.wp >= rg.waypoints.size() || (!rg.site && loud_near(px, py))) {
				horde.roam[i] = 0;
			} else {
				rg.sx += px;
				rg.sy += py;
				++rg.n;
				// Own point around the waypoint (from the look seed), so the group does not pile up.
				const uint32_t lk = horde.look[i] * 2654435761u;
				const float ang = static_cast<float>(lk & 0xFFFFu) / 65536.0f * 2.0f * PI;
				const float rad = static_cast<float>((lk >> 16) & 0xFFFFu) / 65536.0f * (rg.lure_id ? DECOY_SPREAD_M : (rg.site ? PLANT_SPREAD_M : ROAM_SPREAD_M));
				const bool chase = rg.site && plant_target_on_; // the garrison goes for whoever comes near
				const Vec2 &w0 = chase ? plant_target_ : rg.waypoints[rg.wp];
				const float off = chase ? 0.0f : rad;
				const float rx = w0.x + std::cos(ang) * off - px, ry = w0.y + std::sin(ang) * off - py;
				const float rd = std::sqrt(rx * rx + ry * ry);
				if (rd > 0.3f) {
					const float st = std::min((rg.lure_id || chase ? ZOMBIE_JOG : ROAM_SPEED) * horde.speed_mul[i] * dt, rd);
					float nx = clampf(px + rx / rd * st, 0.01f, max_x), ny = clampf(py + ry / rd * st, 0.01f, max_y);
					if (!can_step(cur, cell_of(nx, ny))) {
						if (can_step(cur, cell_of(nx, py))) {
							ny = py;
						} else if (can_step(cur, cell_of(px, ny))) {
							nx = px;
						} else {
							nx = px;
							ny = py;
						}
					}
					if (rg.site && nx == px && ny == py) {
						continue; // against a wall of the plant: stands there
					}
					horde.x[i] = nx;
					horde.y[i] = ny;
					horde.heading[i] = yaw_of(rx, ry);
					horde.anim[i] += st * 2.2f;
				}
				continue;
			}
		}
		const int nxt = flow.next(cur);
		if (nxt < 0) {
			continue; // unreachable or standing on a goal
		}
		const int32_t si = struct_at[static_cast<size_t>(nxt)];
		const Vec2 tc = cell_center(nxt % w, nxt / w);
		const float dx = tc.x - px, dy = tc.y - py;
		const float d = std::sqrt(dx * dx + dy * dy);
		if (si >= 0) {
			Structure &s = structures[static_cast<size_t>(si)];
			// Walls, gates, MG nests, generators and the command post are all attacked the same way.
			// Losing a generator is a structure_destroyed event; only the command post ends the game.
			if (blocks_movement(s.kind, s) && d < 1.9f) {
				horde.attacking[i] = 1;
				horde.heading[i] = yaw_of(dx, dy);
				damage_structure(si, ZOMBIE_ATTACK_DPS * dead_damage_share(s) * dt);
				if (game_over) {
					return;
				}
				continue;
			}
		}
		if (d < 1e-4f) {
			continue;
		}
		float speed = (attractor_near(px, py) ? ZOMBIE_JOG : ZOMBIE_SHAMBLE) * horde.speed_mul[i];
		if (trenches && trench_[static_cast<size_t>(cur)] == 2) {
			speed *= TRENCH_BRIDGE_SPEED; // over the pile in a bridged (full) trench cell
		}
		const float step = std::min(speed * dt, d);
		float nx = clampf(px + dx / d * step, 0.01f, max_x), ny = clampf(py + dy / d * step, 0.01f, max_y);
		if (!can_step(cur, cell_of(nx, ny))) {
			if (can_step(cur, cell_of(nx, py))) {
				ny = py;
			} else if (can_step(cur, cell_of(px, ny))) {
				nx = px;
			} else {
				nx = px;
				ny = py;
			}
		}
		horde.x[i] = nx;
		horde.y[i] = ny;
		horde.heading[i] = yaw_of(dx, dy);
		horde.anim[i] += step * 2.2f;
		// Walkers trample fields they cross and wear the airstrip (neither blocks): HP/s per walker.
		const int32_t fi = struct_at[static_cast<size_t>(cell_of(nx, ny))];
		if (fi >= 0) {
			const Kind fk = structures[static_cast<size_t>(fi)].kind;
			if (fk == Kind::Field) {
				damage_structure(fi, FIELD_TRAMPLE_DPS * dt);
			} else if (fk == Kind::Airstrip) {
				damage_structure(fi, AIRSTRIP_WEAR_DPS * dt);
			}
		}
	}

	// Separation, then undo pushes into blocked cells.
	prev_x_ = horde.x;
	prev_y_ = horde.y;
	horde.build_hash(w, h, CELL);
	horde.separate(0.8f);
	const bool trapped = trench_trapped_ > 0;
	for (size_t i = 0; i < cap; ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		horde.x[i] = clampf(horde.x[i], 0.01f, max_x);
		horde.y[i] = clampf(horde.y[i], 0.01f, max_y);
		if ((trapped && horde.trench[i] >= 0) || !can_step(cell_of(prev_x_[i], prev_y_[i]), cell_of(horde.x[i], horde.y[i]))) {
			horde.x[i] = prev_x_[i];
			horde.y[i] = prev_y_[i];
		}
	}
}

void Game::update_gates(float dt) {
	gate_scan_timer_ -= dt;
	const bool scan = gate_scan_timer_ <= 0.0f;
	if (scan) {
		gate_scan_timer_ = 0.5f;
	}
	for (Structure &s : structures) {
		if (!is_gate(s.kind)) {
			continue;
		}
		if (s.veh_hold > 0.0f) {
			// Step 3f: a vehicle passes: held open (no auto-close); closed again after it if it was shut.
			s.veh_hold -= dt;
			s.gate_open = true;
			if (s.veh_hold <= 0.0f) {
				s.veh_hold = 0.0f;
				if (s.veh_opened) {
					s.gate_open = false;
					s.veh_opened = false;
				}
			}
		} else if (scan && gate_auto_ && s.powered && s.gate_open) {
			const Vec2 p = s.center();
			const float rad = GATE_AUTO_RADIUS + (s.kind == Kind::VehicleGate ? CELL : 0.0f); // 3 cells wide
			bool near = false;
			horde.query(p.x, p.y, rad, [&](int j) {
				const float dx = horde.x[static_cast<size_t>(j)] - p.x, dy = horde.y[static_cast<size_t>(j)] - p.y;
				if (dx * dx + dy * dy < rad * rad) {
					near = true;
				}
			});
			if (near) {
				s.gate_open = false;
				flow_dirty_ = true;
			}
		}
		const float target = s.gate_open ? 1.0f : 0.0f;
		const bool was_passable = !blocks_movement(s.kind, s);
		if (s.gate_t < target) {
			s.gate_t = std::min(target, s.gate_t + dt * 0.8f);
		} else if (s.gate_t > target) {
			s.gate_t = std::max(target, s.gate_t - dt * 0.8f);
		}
		if (was_passable != !blocks_movement(s.kind, s)) {
			flow_dirty_ = true;
		}
	}
}

bool Game::zombie_near(float px, float py, float radius) const {
	bool near = false;
	const float r2 = radius * radius;
	auto check = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (!near && horde.alive[k]) {
			const float dx = horde.x[k] - px, dy = horde.y[k] - py;
			near = dx * dx + dy * dy < r2;
		}
	};
	if (horde.hash_valid()) {
		horde.query(px, py, radius, check);
	} else {
		for (size_t i = 0; i < horde.capacity() && !near; ++i) {
			check(static_cast<int>(i));
		}
	}
	return near;
}

void Game::update_repair(float dt, float game_minutes) {
	repairing_ = 0;
	// Repair crew: one cell at once per survivor on it, slowed by low morale but at least 1 while
	// anyone is assigned. Repairs come first; crew members left over work the upgrade queue.
	int crew = 0;
	for (const Survivor &sv : survivors) {
		crew += sv.cat == JobCat::Repair ? 1 : 0;
	}
	int max_cells = crew;
	if (crew > 0 && work_speed() < 1.0f) {
		max_cells = std::max(1, static_cast<int>(std::floor(static_cast<float>(crew) * work_speed())));
	}
	if (max_cells <= 0 || (!auto_repair_ && upgrade_queue_.empty() && clear_queue_.empty() && trench_queue_.empty())) {
		repair_targets_.clear();
		upgrade_targets_.clear();
		clear_targets_.clear();
		trench_targets_.clear();
		return;
	}
	if (!auto_repair_) {
		repair_targets_.clear(); // switched off: no repair, not even until the next scan
	}
	repair_scan_timer_ -= dt;
	if (repair_scan_timer_ <= 0.0f) {
		repair_scan_timer_ = REPAIR_SCAN_INTERVAL;
		repair_targets_.clear();
		upgrade_targets_.clear();
		if (auto_repair_) {
			// Full scan over the structures every 0.5 s: a few hundred structures cost microseconds per
			// scan (measured with core_bench); a damaged-set would only pay off far beyond that.
			const Vec2 cp = cell_center(cp_cell_.x, cp_cell_.y);
			std::vector<std::pair<float, CellPos>> &cands = repair_cands_;
			cands.clear();
			for (const Structure &s : structures) {
				if (!s.alive() || s.hp >= s.max_hp) {
					continue;
				}
				const Vec2 p = cell_center(s.x, s.y);
				// Zombie proximity is checked at scan time (every 0.5 s), not per substep: part of the
				// auto-repair contract (a cell picked keeps being repaired until the next scan).
				if (zombie_near(p.x, p.y, REPAIR_SAFE_RADIUS)) {
					continue;
				}
				const float dx = p.x - cp.x, dy = p.y - cp.y;
				cands.push_back({ dx * dx + dy * dy, s.cell() });
			}
			std::sort(cands.begin(), cands.end(), [](const std::pair<float, CellPos> &a, const std::pair<float, CellPos> &b) {
				return a.first < b.first;
			});
			for (size_t i = 0; i < cands.size() && i < static_cast<size_t>(max_cells); ++i) {
				repair_targets_.push_back(cands[i].second);
			}
		}
		// Upgrades with the crew left over, in order of ordering; same zombie rule as repairs.
		const size_t left = static_cast<size_t>(max_cells) - repair_targets_.size();
		for (size_t q = 0; q < upgrade_queue_.size() && upgrade_targets_.size() < left; ++q) {
			const Structure &s = structures[static_cast<size_t>(upgrade_queue_[q])];
			const Vec2 p = cell_center(s.x, s.y);
			if (!zombie_near(p.x, p.y, REPAIR_SAFE_RADIUS)) {
				upgrade_targets_.push_back(s.cell());
			}
		}
		// Forest clearing with whoever is still free (by day only, game_clearing.cpp).
		pick_clear_targets(left - upgrade_targets_.size());
		// Trenches with whoever is left after that (by day only, game_trench.cpp).
		const size_t used = std::min(left, upgrade_targets_.size() + clear_targets_.size());
		pick_trench_targets(left - used);
	}
	if (repair_targets_.size() > static_cast<size_t>(max_cells)) {
		repair_targets_.resize(static_cast<size_t>(max_cells)); // crew shrank since the scan
	}
	if (upgrade_targets_.size() > static_cast<size_t>(max_cells) - repair_targets_.size()) {
		upgrade_targets_.resize(static_cast<size_t>(max_cells) - repair_targets_.size());
	}
	const size_t clear_left = static_cast<size_t>(max_cells) - repair_targets_.size() - upgrade_targets_.size();
	if (clear_targets_.size() > clear_left) {
		clear_targets_.resize(clear_left);
	}
	const size_t trench_left = clear_left - clear_targets_.size();
	if (trench_targets_.size() > trench_left) {
		trench_targets_.resize(trench_left);
	}
	for (const CellPos &c : repair_targets_) {
		const int32_t idx = struct_at[static_cast<size_t>(cell_index(c))];
		if (idx < 0) {
			continue; // destroyed since the scan: rubble is never auto-rebuilt
		}
		Structure &s = structures[static_cast<size_t>(idx)];
		if (!s.alive() || s.hp >= s.max_hp) {
			continue;
		}
		const float add = std::min(REPAIR_HP_PER_SEC * dt, s.max_hp - s.hp);
		// Materials are charged as the rounded-up total for this run crosses each whole unit, so a
		// finished cell has paid ceil(hp_restored * rate) and nothing is restored without materials.
		const int need = static_cast<int>(std::ceil((s.repair_hp + add) * REPAIR_MATERIALS_PER_HP - 1e-4f));
		const int charge = need - s.repair_paid;
		if (charge > materials) {
			continue;
		}
		materials -= charge;
		s.repair_paid = need;
		s.repair_hp += add;
		const int band = hp_band(s.hp, s.max_hp);
		s.hp = std::min(s.max_hp, s.hp + add);
		if (s.hp >= s.max_hp - 1e-4f) {
			s.hp = s.max_hp;
			s.repair_hp = 0.0f;
			s.repair_paid = 0;
		}
		if (has_hp_cost(s.kind) && hp_band(s.hp, s.max_hp) != band) {
			flow_hp_dirty_ = true;
		}
		++walls_hp_version;
		++repairing_;
	}
	int upgrading_now = 0;
	for (const CellPos &c : upgrade_targets_) {
		const int32_t idx = struct_at[static_cast<size_t>(cell_index(c))];
		if (idx < 0) {
			continue;
		}
		Structure &s = structures[static_cast<size_t>(idx)];
		if (!(s.kind == Kind::Wall || is_gate(s.kind) || is_wall_mount(s)) || s.upgrade_to <= s.tier) {
			continue; // destroyed and rebuilt since the scan, or already done
		}
		++upgrading_now;
		s.upgrade_min += game_minutes;
		if (s.upgrade_min + 1e-4f < UPGRADE_MIN_PER_TIER * static_cast<float>(s.upgrade_to)) {
			continue;
		}
		// Done: new tier, HP raised by the max-HP difference (damage kept). A wall mount keeps its own HP
		// on top of the wall's: only the wall part changes.
		const float old_max = s.max_hp;
		const float own_hp = s.kind == Kind::Wall ? 0.0f : std::max(0.0f, old_max - WALL_TIER_HP[std::max(1, s.tier)]);
		s.tier = s.upgrade_to;
		s.max_hp = is_gate(s.kind) ? gate_max_hp(s.kind, s.tier) : own_hp + WALL_TIER_HP[s.tier];
		s.hp = std::min(s.max_hp, s.hp + (s.max_hp - old_max));
		s.upgrade_to = 0;
		s.upgrade_min = 0.0f;
		s.upgrade_paid = 0;
		upgrade_queue_.erase(std::remove(upgrade_queue_.begin(), upgrade_queue_.end(), idx), upgrade_queue_.end());
		if (upgrade_queue_.empty() && clear_queue_.empty() && trench_queue_.empty() && crew_for_upgrades_) {
			jobs_dirty_ = true; // auto repair off: the crew slots go with the last order
		}
		flow_hp_dirty_ = true; // the flow cost follows max HP too (batched rebuild)
		++walls_hp_version;
		++walls_tier_version; // renderer: the wall changes look (per-tier meshes); layout unchanged
	}
	if ((repairing_ > 0 || upgrading_now > 0) && !clock.is_night()) {
		construction_ = std::max(construction_, REPAIR_NOISE_ACTIVITY);
	}
}

void Game::on_dusk() {
	walls_breached = 0;
	last_breaches_ = 0;
	if (gate_auto_) {
		for (Structure &s : structures) {
			if (is_gate(s.kind) && s.powered && s.gate_open) {
				s.gate_open = false;
				flow_dirty_ = true;
			}
		}
	}
	const int n = hordes_on() ? horde_size(noise.level, clock.day) : 0;
	if (flow_dirty_) {
		rebuild_flow();
	}
	if (n > 0) {
		spawn_night_horde(n);
	}
	detect_dusk(); // step 3e: roaming walkers near the base join the siege
	GameEvent e;
	e.type = GameEvent::NightStarted;
	e.a = clock.day;
	e.b = n;
	events.push_back(e);
}

void Game::on_dawn() {
	research_dawn(); // points for the night (uses walls_breached before anything resets it)
	economy_dawn();
	defence_dawn();
	detect_dawn(); // step 3e: today's roaming horde time (own RNG stream)
	wanderer_times_.clear();
	const int n = rng_.range_i(2, 6);
	for (int i = 0; i < n; ++i) {
		wanderer_times_.push_back(rng_.range(DAY_START_MIN + 30.0f, NIGHT_START_MIN - 60.0f));
	}
	GameEvent e;
	e.type = GameEvent::DayStarted;
	e.a = clock.day;
	events.push_back(e);
}

// ---------------------------------------------------------------- step

void Game::step(float dt) {
	if (game_over || !(dt > 0.0f)) { // also rejects NaN
		return;
	}
	// Substep so x3 speed stays stable. The substep count is capped (MAX_STEP_SUBSTEPS, a full
	// day/night cycle): for a huge dt, `dt -= s` stops changing dt in float and would never end.
	const float max_dt = 1.0f / 30.0f;
	for (int k = 0; k < MAX_STEP_SUBSTEPS && dt > 0.0f && !game_over; ++k) {
		// Step 3f playtest: a remainder under 1 % of a substep joins this one. dt = 0.2 used to end in a
		// ~1e-8 s substep (float rounding), which vehicles read as standing still.
		const float s = dt < max_dt * 1.01f ? dt : max_dt;
		substep(s);
		dt -= s;
	}
}

void Game::substep(float dt) {
	if (events.size() < smoke_ev_seen_) {
		smoke_ev_seen_ = 0; // the list was drained since the last substep (update_smoke)
	}
	if (unlimited_points_) {
		rp = cp = UNLIMITED_POINTS;
		materials = UNLIMITED_MATERIALS;
	} else if (supply_line_on_) {
		materials_income(dt);
	}
	if (supply_line_on_) {
		ammo_income(dt); // balance pass 4 (the unlimited toggle does not cover ammo)
		fuel_income(dt); // balance pass 6 (nor fuel)
	}
	if (creative_) {
		creative_topup();
	}
	// Walkers killed since the last substep (turrets, tests) leave bodies; done before anything can
	// spawn into their freed slots.
	drain_kills();
	update_bodies(dt);
	const DayClock::Tick tick = clock.advance(dt);
	const float game_hours = tick.game_minutes / 60.0f;
	if (tick.dusk) {
		on_dusk();
	}
	if (tick.dawn) {
		on_dawn();
	}
	if (!clock.is_night()) {
		for (size_t i = 0; i < arrival_times_.size();) { // balance pass 2
			if (clock.minutes >= arrival_times_[i]) {
				arrival_times_[i] = arrival_times_.back();
				arrival_times_.pop_back();
				if (arrivals_on_) {
					survivor_arrival();
				}
			} else {
				++i;
			}
		}
		for (size_t i = 0; i < wanderer_times_.size();) {
			if (clock.minutes >= wanderer_times_[i]) {
				if (hordes_on()) {
					spawn_wanderer();
				}
				wanderer_times_[i] = wanderer_times_.back();
				wanderer_times_.pop_back();
			} else {
				++i;
			}
		}
	}

	if (!horde_groups_.empty()) {
		release_horde_groups(dt);
	}

	ensure_jobs();
	update_power(game_hours);
	update_economy(dt, game_hours);
	update_research(game_hours);
	update_hq(game_hours);
	update_supply(dt);
	update_troops(dt);

	if (flow_hp_dirty_) {
		flow_hp_timer_ += dt;
	}
	// HP-only changes dirty the field only when a structure drops an HP band (damage_structure),
	// and such rebuilds are batched for up to FLOW_HP_REBUILD_DELAY seconds.
	if (flow_dirty_ || (flow_hp_dirty_ && flow_hp_timer_ > FLOW_HP_REBUILD_DELAY)) {
		rebuild_flow();
	}

	update_horde(dt);
	if (game_over) {
		return;
	}
	update_gates(dt);
	update_repair(dt, tick.game_minutes);
	if (!clear_queue_.empty() || clear_flushed_ < cleared_cells_.size()) {
		update_clearing(dt);
	} else {
		clear_working_ = 0;
	}
	if (!trench_queue_.empty() || !trench_cells_.empty()) {
		update_trenches(dt);
	} else {
		trench_working_ = 0;
	}

	// Turrets. Research effects are the same for every MG this substep.
	const bool night = clock.is_night();
	MgMods mods;
	mods.hit_bonus = research_done(Research::MgDrill) ? MG_DRILL_BONUS : 0.0f;
	mods.lit_mult = research_done(Research::SearchlightOptics) ? SEARCHLIGHT_OPTICS_MULT : SEARCHLIGHT_MULT;
	mods.yaw_rate = mg_yaw_rate();
	mods.smoke = smoke_.any() ? &smoke_ : nullptr;
	for (size_t i = 0; i < structures.size(); ++i) {
		Structure &s = structures[i];
		if (s.kind == Kind::Ciws) {
			update_ciws(s, static_cast<int>(i), dt);
			continue;
		}
		if (s.kind != Kind::MgNest) {
			continue;
		}
		s.alert_cooldown = std::max(0.0f, s.alert_cooldown - dt);
		// An unmanned MG tower does not fire (and does not track); an automatic one needs power and
		// its mode's go-ahead instead of a gunner (step 3d).
		const bool auto_off = s.automatic && (!s.powered || !turret_mode_allows(s, MG_RANGE, dt));
		if (auto_off) {
			s.auto_state = 0;
		}
		if ((!s.automatic && s.jobs_filled <= 0) || auto_off) {
			s.mg.target = -1;
			s.mg.fire_acc = 0.0f;
			s.mg.firing = std::max(0.0f, s.mg.firing - dt * 0.5f);
			s.mg.flash = 0.0f;
			continue;
		}
		// After rotate_structure the barrel may sit outside its new arc: slew it back first
		// (no firing while it swings round), so it never jumps.
		const float off = wrap_angle(s.mg.yaw - s.mg.yaw_center);
		if (std::fabs(off) > MG_HALF_ARC + 1e-4f) {
			const float step = mods.yaw_rate * dt;
			s.mg.yaw = std::fabs(off) <= step ? s.mg.yaw_center : wrap_angle(s.mg.yaw - (off > 0.0f ? step : -step));
			s.mg.fire_acc = 0.0f;
			continue;
		}
		// Its own searchlight, or a flare over the walker it is aiming at.
		const bool lit = night && ((s.powered && !(s.automatic && s.mode == TurretMode::Hold)) ||
				(s.mg.target >= 0 && !flares_.empty() && in_flare(horde.x[static_cast<size_t>(s.mg.target)], horde.y[static_cast<size_t>(s.mg.target)])));
		if (s.automatic) {
			// Idle -> target seen: alert (once per AUTO_ALERT_COOLDOWN) and track for AUTO_ALERT_DELAY
			// without firing -> engaged; AUTO_DISENGAGE_S without a target -> idle again.
			MgMods am = mods;
			am.hit_bonus -= AUTO_TURRET_HIT_MALUS;
			if (s.auto_state < 2) {
				int no_ammo = 0; // tracks, never fires
				s.mg.update(dt, horde, lit, no_ammo, rng_, nullptr, static_cast<int>(i), am);
				if (s.mg.target >= 0 && s.auto_state == 0) {
					s.auto_state = 1;
					s.auto_t = AUTO_ALERT_DELAY;
					if (s.alert_cooldown <= 0.0f) {
						s.alert_cooldown = AUTO_ALERT_COOLDOWN;
						GameEvent e;
						e.type = GameEvent::TurretAlert;
						e.cell = s.cell();
						events.push_back(e);
					}
				} else if (s.auto_state == 1) {
					s.auto_t -= dt;
					if (s.auto_t <= 0.0f) {
						s.auto_state = 2;
						s.auto_t = 0.0f;
					}
				}
				continue;
			}
			const MgTurret::Result r = s.mg.update(dt, horde, lit, ammo, rng_, &shots, static_cast<int>(i), am);
			add_kills(r.kills);
			s.auto_t = s.mg.target >= 0 ? 0.0f : s.auto_t + dt;
			if (s.auto_t >= AUTO_DISENGAGE_S) {
				s.auto_state = 0;
			}
			continue;
		}
		const MgTurret::Result r = s.mg.update(dt, horde, lit, ammo, rng_, &shots, static_cast<int>(i), mods);
		add_kills(r.kills);
	}
	update_soldiers(dt); // step 3d: squads fire and walkers bite soldiers on the ground
	update_petrol(dt);
	update_plant(dt);
	plant_.run_min = plant_.on ? plant_.run_min + tick.game_minutes : 0.0f;
	update_vehicles(dt, game_hours); // step 3f: vehicles drive, fire, get bitten, crush, burn fuel
	if (game_over) {
		return;
	}
	update_detect(dt); // step 3e: fog of war, sensors, drones, radar, mines, aerostat, roaming horde
	if (game_over) {
		return;
	}
	if (ammo <= 0 && !out_of_ammo_sent_) {
		out_of_ammo_sent_ = true;
		GameEvent e;
		e.type = GameEvent::OutOfAmmo;
		events.push_back(e);
	} else if (ammo > 0) {
		out_of_ammo_sent_ = false;
	}
	drain_kills(); // before anything outside the step can spawn into the freed slots
	update_smoke(dt); // game_smoke.cpp: clouds from this substep's impacts, fires and wrecks

	// Noise.
	construction_ = std::max(0.0f, construction_ - dt / 15.0f);
	// Same sum, in the same order, as over noise_sources(), without building the list every substep.
	float gen, mg, wind, heli, build, rifles, ciws, drones, mines, vehs, tank_gun;
	noise_parts(gen, mg, wind, heli, build);
	noise_parts_3d(rifles, ciws);
	noise_parts_3e(drones, mines);
	noise_parts_3f(vehs, tank_gun);
	const float radio = noise_radio(); // balance pass 2
	const float clearing = noise_clearing();
	const float trenching = noise_trench();
	const float artillery = arty_noise();
	const float mlrs = mlrs_noise();
	const float attack_heli = heli_noise();
	const float gunship = gunship_noise();
	const float coal = plant_.on ? NOISE_PLANT : 0.0f;
	float target = 0.0f;
	for (const float a : { gen, mg, wind, heli, build, rifles, ciws, drones, mines, vehs, tank_gun, radio, clearing, trenching, artillery, mlrs, attack_heli, gunship, coal }) {
		if (a > 0.0f) {
			target += a;
		}
	}
	noise.update(target, dt, game_hours);
}

void Game::noise_parts(float &gen, float &mg, float &wind, float &heli, float &build) const {
	gen = mg = wind = 0.0f;
	heli = (supply_.phase > 0 ? NOISE_HELICOPTER : 0.0f) + (troop_.phase > 0 ? NOISE_HELICOPTER : 0.0f);
	build = construction_ > 0.0f && !clock.is_night() ? NOISE_CONSTRUCTION * construction_ : 0.0f;
	for (const Structure &s : structures) {
		if (s.kind == Kind::Generator && s.running) {
			gen += NOISE_GENERATOR;
		} else if (s.kind == Kind::MgNest) {
			mg += NOISE_MG * s.mg.firing;
		} else if (s.kind == Kind::Windmill && s.production > 0.0f) {
			wind += WINDMILL_LEVEL_NOISE[std::clamp(s.level, 0, BUILDING_LEVEL_MAX)];
		}
	}
}

std::vector<NoiseSourceInfo> Game::noise_sources() const {
	float gen, mg, wind, heli, build;
	noise_parts(gen, mg, wind, heli, build);
	std::vector<NoiseSourceInfo> out;
	if (gen > 0.0f) {
		out.push_back({ "generator", gen });
	}
	if (mg > 0.0f) {
		out.push_back({ "mg_nest", mg });
	}
	if (wind > 0.0f) {
		out.push_back({ "windmill", wind });
	}
	if (heli > 0.0f) {
		out.push_back({ "helicopter", heli });
	}
	if (build > 0.0f) {
		out.push_back({ "construction", build });
	}
	float rifles, ciws;
	noise_parts_3d(rifles, ciws);
	if (rifles > 0.0f) {
		out.push_back({ "rifles", rifles });
	}
	if (ciws > 0.0f) {
		out.push_back({ "ciws", ciws });
	}
	float drones, mines;
	noise_parts_3e(drones, mines);
	if (drones > 0.0f) {
		out.push_back({ "drones", drones });
	}
	if (mines > 0.0f) {
		out.push_back({ "mines", mines });
	}
	float vehs, tank_gun;
	noise_parts_3f(vehs, tank_gun);
	if (vehs > 0.0f) {
		out.push_back({ "vehicles", vehs });
	}
	if (tank_gun > 0.0f) {
		out.push_back({ "tank_gun", tank_gun });
	}
	const float radio = noise_radio();
	if (radio > 0.0f) {
		out.push_back({ "radio_mast", radio });
	}
	const float clearing = noise_clearing();
	if (clearing > 0.0f) {
		out.push_back({ "clearing", clearing });
	}
	const float trenching = noise_trench();
	if (trenching > 0.0f) {
		out.push_back({ "trenching", trenching });
	}
	const float artillery = arty_noise();
	if (artillery > 0.0f) {
		out.push_back({ "artillery", artillery });
	}
	const float mlrs = mlrs_noise();
	if (mlrs > 0.0f) {
		out.push_back({ "mlrs", mlrs });
	}
	const float attack_heli = heli_noise();
	if (attack_heli > 0.0f) {
		out.push_back({ "attack_heli", attack_heli });
	}
	const float gunship = gunship_noise();
	if (gunship > 0.0f) {
		out.push_back({ "gunship", gunship });
	}
	if (plant_.on) {
		out.push_back({ "coal_plant", NOISE_PLANT });
	}
	return out;
}

int Game::next_horde_estimate() const {
	if (!hordes_on()) {
		return 0;
	}
	// During the night, the coming horde is the next night's (day increments at dawn).
	return horde_size(noise.level, clock.is_night() ? clock.day + 1 : clock.day);
}

} // namespace dp
