// Step 3b: research points, research tent + researchers, research queue and effects, wall tiers and
// upgrade in place. Contract: docs/ARCHITECTURE.md "Step 3b contract: research tree + wall tiers".
#include "game.h"

#include <algorithm>

namespace dp {

namespace {

constexpr int R(Research r) { return static_cast<int>(r); }

// Tree order; `prereq` / `prereq2` always point at an earlier node.
const ResearchInfo NODES[RESEARCH_COUNT] = {
	{ "wall_t2", "construction", 10, 2.0f, -1, "wall_t2" },
	{ "wall_t3", "construction", 20, 3.0f, R(Research::WallT2), "wall_t3" },
	{ "wall_t4", "construction", 35, 4.0f, R(Research::WallT3), "wall_t4" },
	{ "wall_t5", "construction", 55, 5.0f, R(Research::WallT4), "wall_t5" },
	{ "wall_t6", "construction", 80, 6.0f, R(Research::WallT5), "wall_t6" },
	{ "wall_t7", "construction", 120, 8.0f, R(Research::WallT6), "wall_t7" },
	{ "reinforced_gates", "construction", 25, 3.0f, R(Research::WallT3), "" },
	{ "hq_bunker", "construction", 40, 4.0f, R(Research::WallT2), "" },
	{ "mg_drill", "defence", 15, 2.0f, -1, "" },
	{ "searchlight_optics", "defence", 25, 3.0f, R(Research::MgDrill), "" },
	{ "fast_traverse", "defence", 30, 3.0f, R(Research::MgDrill), "" },
	{ "barracks", "defence", 25, 3.0f, -1, "barracks" },
	{ "sniper_training", "defence", 25, 3.0f, R(Research::MgDrill), "sniper_team" }, // step 3d
	{ "auto_turret", "defence", 40, 4.0f, R(Research::FastTraverse), "" }, // step 3d
	{ "ciws", "defence", 90, 6.0f, R(Research::AutoTurret), "ciws", R(Research::WallT6) }, // step 3d
	{ "groundwater_pumps", "economy", 15, 2.0f, -1, "water_pump" },
	{ "battery_banks", "economy", 20, 3.0f, -1, "battery" },
	{ "self_sufficiency", "economy", 30, 4.0f, -1, "field,farmhouse" },
	{ "irrigation", "economy", 25, 3.0f, R(Research::GroundwaterPumps), "", R(Research::SelfSufficiency) },
	{ "large_storage", "economy", 30, 4.0f, -1, "" },
	{ "motion_sensors", "intel", 20, 2.0f, -1, "motion_sensor" }, // step 3e
	{ "minefields", "intel", 30, 3.0f, -1, "minefield" },
	{ "drones", "intel", 35, 3.0f, R(Research::MotionSensors), "drone_station" },
	{ "radar", "intel", 50, 4.0f, R(Research::MotionSensors), "radar_tower" },
	{ "radar_range", "intel", 40, 3.0f, R(Research::Radar), "" },
	{ "aerostat", "intel", 60, 5.0f, R(Research::Radar), "aerostat" },
	// Step 3f vehicles
	{ "motor_pool", "construction", 30, 3.0f, -1, "garage,patrol_4x4,mrap,apc" },
	{ "paved_roads", "construction", 20, 2.0f, R(Research::MotorPool), "road" },
	{ "heavy_armour", "defence", 80, 5.0f, R(Research::MotorPool), "heavy_hangar,mbt", R(Research::WallT4) },
	// Air support: scout helicopter payloads (decoy drop, bomb run), between drones and radar in cost.
	{ "heli_payload", "intel", 45, 4.0f, R(Research::Drones), "lure_drop,bomb_run" },
	// Building levels (power-grid pass): windmill upgrades in place.
	{ "large_windmills", "economy", 25, 3.0f, -1, "" },
	{ "wind_turbines", "economy", 50, 5.0f, R(Research::LargeWindmills), "", R(Research::BatteryBanks) },
	// Pole upgrades: longer spans, fewer poles.
	{ "power_pylons", "economy", 20, 2.0f, -1, "" },
	{ "hv_lines", "economy", 40, 4.0f, R(Research::PowerPylons), "" },
	// Radar tower upgrades: range and sweep.
	{ "heavy_radar", "intel", 45, 4.0f, R(Research::RadarRange), "" },
	{ "phased_array", "intel", 70, 5.0f, R(Research::HeavyRadar), "" },
	// Tent upgrades: more beds on the same spot.
	{ "large_tents", "economy", 15, 2.0f, -1, "" },
	{ "prefab_huts", "economy", 35, 3.0f, R(Research::LargeTents), "" },
	// Artillery: short-range mortar pit, then the long-range howitzer.
	{ "mortar_pit", "defence", 30, 3.0f, R(Research::MgDrill), "mortar_pit" },
	{ "howitzer", "defence", 70, 5.0f, R(Research::MortarPit), "howitzer" },
	// Air wing: helipads and the attack helicopter.
	{ "attack_helicopters", "intel", 60, 4.0f, R(Research::HeliPayload), "helipad,attack_heli" },
	// Air wing: the airstrip, then the Spectre gunship on it.
	{ "airfield", "intel", 60, 4.0f, R(Research::AttackHelicopters), "airstrip" },
	{ "gunship", "intel", 90, 6.0f, R(Research::Airfield), "gunship" },
	// Air support: jet strikes (heavy bomb run, then the fuel-air bomb).
	{ "jet_strikes", "intel", 60, 4.0f, R(Research::HeliPayload), "heavy_bomb_run" },
	{ "fuel_air_bomb", "intel", 90, 6.0f, R(Research::JetStrikes), "fuel_air_bomb" },
	// Artillery: the rocket launcher truck, then precision rockets on a marked target.
	{ "mlrs", "defence", 90, 6.0f, R(Research::Howitzer), "mlrs", R(Research::HeavyArmour) },
	{ "laser_designation", "defence", 80, 5.0f, R(Research::Mlrs), "", R(Research::SniperTraining) },
	// Artillery: illumination flares (light up or lure), first for the mortar, then the long-burning howitzer round.
	{ "illumination_rounds", "defence", 25, 2.0f, R(Research::MortarPit), "" },
	{ "long_burn_illumination", "defence", 45, 4.0f, R(Research::Howitzer), "", R(Research::IlluminationRounds) },
	// Petrol stations: the tanker that empties them.
	{ "fuel_runs", "economy", 25, 2.0f, R(Research::MotorPool), "fuel_tanker" },
	// The old high-voltage line, then the coal plant at the end of it.
	{ "grid_repair", "economy", 50, 4.0f, R(Research::HvLines), "" },
	{ "coal_power", "economy", 90, 6.0f, R(Research::GridRepair), "" },
	// Quiet outposts.
	{ "outpost_kit", "intel", 45, 4.0f, R(Research::Radar), "outpost_kit", R(Research::MotorPool) },
	{ "camouflage_netting", "intel", 35, 3.0f, R(Research::OutpostKit), "" },
	// Smoke: the drone camera gets a thermal channel.
	{ "drone_thermal", "intel", 40, 3.0f, R(Research::Drones), "" },
};
const ResearchInfo NO_NODE = { "", "", 0, 0.0f, -1, "" };

// Missing (not done) ancestors of `n` incl. n itself, ascending (= tree order, prerequisites first).
// `skip(c)` prunes a node and everything behind it (e.g. already queued).
template <typename Skip>
void missing_chain(int n, const bool *done, Skip skip, std::vector<int> &out) {
	bool want[RESEARCH_COUNT] = {};
	// Walk down the tree order: every prerequisite has a lower index, so one descending pass sees
	// each node after everything that needs it.
	if (n < 0 || n >= RESEARCH_COUNT || done[n] || skip(n)) {
		return;
	}
	want[n] = true;
	for (int c = n; c >= 0; --c) {
		if (!want[c]) {
			continue;
		}
		for (const int p : { NODES[c].prereq, NODES[c].prereq2 }) {
			if (p >= 0 && !done[p] && !skip(p)) {
				want[p] = true;
			}
		}
	}
	for (int c = 0; c < RESEARCH_COUNT; ++c) {
		if (want[c]) {
			out.push_back(c);
		}
	}
}

} // namespace

const ResearchInfo &research_info(int node) { return node >= 0 && node < RESEARCH_COUNT ? NODES[node] : NO_NODE; }

int research_from_id(const std::string &id) {
	if (id.empty() || id.size() > static_cast<size_t>(RESEARCH_ID_MAX_LEN)) {
		return -1;
	}
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		if (id == NODES[i].id) {
			return i;
		}
	}
	return -1;
}

int research_for_kind(Kind k) {
	switch (k) {
		case Kind::WaterPump:
			return static_cast<int>(Research::GroundwaterPumps);
		case Kind::Battery:
			return static_cast<int>(Research::BatteryBanks);
		case Kind::Field:
		case Kind::Farmhouse:
			return static_cast<int>(Research::SelfSufficiency);
		case Kind::Barracks:
			return static_cast<int>(Research::Barracks);
		case Kind::Stairs: // the first walkway wall comes with tier 4
			return static_cast<int>(Research::WallT4);
		case Kind::Ciws:
			return static_cast<int>(Research::Ciws);
		case Kind::MotionSensor:
			return static_cast<int>(Research::MotionSensors);
		case Kind::DroneStation:
			return static_cast<int>(Research::Drones);
		case Kind::RadarTower:
			return static_cast<int>(Research::Radar);
		case Kind::Garage:
		case Kind::VehicleGate: // step 3f playtest
			return static_cast<int>(Research::MotorPool);
		case Kind::HeavyHangar:
			return static_cast<int>(Research::HeavyArmour);
		case Kind::MortarPit:
			return static_cast<int>(Research::MortarPit);
		case Kind::Howitzer:
			return static_cast<int>(Research::Howitzer);
		case Kind::Helipad:
			return static_cast<int>(Research::AttackHelicopters);
		case Kind::Airstrip:
			return static_cast<int>(Research::Airfield);
		default:
			return -1;
	}
}

// ---------------------------------------------------------------- setup / points

void Game::reset_research() {
	rp = START_RP;
	cp = START_CP;
	std::fill(research_done_, research_done_ + RESEARCH_COUNT, false);
	std::fill(research_paid_, research_paid_ + RESEARCH_COUNT, false);
	std::fill(research_hours_, research_hours_ + RESEARCH_COUNT, 0.0f);
	research_queue_.clear();
	research_waiting_rp_ = false;
	upgrade_queue_.clear();
	upgrade_targets_.clear();
	crew_for_upgrades_ = false;
}

void Game::set_unlimited_points(bool on) {
	unlimited_points_ = on;
	if (on) {
		rp = cp = UNLIMITED_POINTS;
		materials = UNLIMITED_MATERIALS;
	}
}

void Game::add_points(float amount) {
	rp += amount;
	cp += amount;
}

void Game::research_dawn() {
	const int night = clock.day - 1; // the day already advanced at dawn
	if (night < 1) {
		return;
	}
	auto earn = [&](float amount, const char *key) {
		add_points(amount);
		GameEvent e;
		e.type = GameEvent::PointsEarned;
		e.f = amount;
		e.g = amount;
		e.key = key;
		events.push_back(e);
	};
	earn(POINTS_DAWN_BASE + POINTS_DAWN_PER_NIGHT * static_cast<float>(night), "POINTS_NIGHT_SURVIVED");
	if (walls_breached == 0) {
		earn(POINTS_NO_BREACH, "POINTS_NO_BREACH");
	}
	// Balance pass 1: the command rating (materials supply line) rises with every night held.
	rating_up("RATING_NIGHT_HELD");
	plant_dawn();
	if (walls_breached == 0) {
		rating_up("RATING_NO_BREACH");
	}
}

// ---------------------------------------------------------------- queries

int Game::researchers() const {
	int n = 0;
	for (const Survivor &sv : survivors) {
		n += sv.cat == JobCat::Research ? 1 : 0;
	}
	return n;
}

int Game::best_wall_tier() const {
	int best = 1;
	for (int t = 2; t <= WALL_TIERS; ++t) {
		if (research_done(research_for_tier(t))) {
			best = t;
		}
	}
	return best;
}

float Game::mg_yaw_rate() const { return research_done(Research::FastTraverse) ? FAST_TRAVERSE_RATE : MG_YAW_RATE; }

std::vector<ResearchView> Game::research_tree() const {
	// One pass over the structures and the queue for the states (UI query, can run every frame).
	bool queued[RESEARCH_COUNT] = {}, active[RESEARCH_COUNT] = {};
	for (const int n : research_queue_) {
		queued[n] = true;
	}
	for (const Structure &s : structures) {
		if (is_research_site(s) && s.research >= 0) {
			active[s.research] = true;
		}
	}
	std::vector<ResearchView> out;
	out.reserve(RESEARCH_COUNT);
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		ResearchView v;
		v.node = i;
		v.progress = research_done_[i] ? 1.0f : clampf(research_hours_[i] / NODES[i].hours, 0.0f, 1.0f);
		if (research_done_[i]) {
			v.state = "done";
		} else if (active[i]) {
			v.state = "active";
		} else if (queued[i]) {
			v.state = "queued";
		} else if (research_done(NODES[i].prereq) && research_done(NODES[i].prereq2)) {
			v.state = "available";
		} else {
			v.state = "locked";
		}
		out.push_back(v);
	}
	return out;
}

std::vector<ActiveResearch> Game::active_research() const {
	std::vector<ActiveResearch> out;
	for (size_t i = 0; i < structures.size(); ++i) {
		const Structure &s = structures[i];
		if (!is_research_site(s) || s.research < 0) {
			continue;
		}
		ActiveResearch a;
		a.node = s.research;
		a.tent = s.cell();
		a.progress = clampf(research_hours_[s.research] / NODES[s.research].hours, 0.0f, 1.0f);
		for (const Survivor &sv : survivors) {
			if (sv.cat == JobCat::Research && sv.job == static_cast<int>(i)) {
				a.rate += sv.research_speed();
			}
		}
		a.rate *= work_speed();
		out.push_back(a);
	}
	return out;
}

// ---------------------------------------------------------------- queue

bool Game::queue_research(const std::string &id) {
	const int n = research_from_id(id);
	if (n < 0 || research_done_[n] || game_over) {
		return false;
	}
	auto queued = [&](int c) { return std::find(research_queue_.begin(), research_queue_.end(), c) != research_queue_.end(); };
	if (queued(n)) {
		return true; // already there: nothing to do
	}
	// The node and its missing prerequisites (both of them where a node has two), in tree order.
	std::vector<int> add;
	missing_chain(n, research_done_, queued, add);
	if (research_queue_.size() + add.size() > static_cast<size_t>(RESEARCH_QUEUE_MAX)) {
		return false; // all or nothing
	}
	research_queue_.insert(research_queue_.end(), add.begin(), add.end());
	return true;
}

bool Game::dequeue_research(const std::string &id) {
	const int n = research_from_id(id);
	if (n < 0 || std::find(research_queue_.begin(), research_queue_.end(), n) == research_queue_.end()) {
		return false;
	}
	// The node and every queued node that needs it (they could never start otherwise).
	// needs[c]: c depends on n (directly or through a chain, either prerequisite). Ascending pass:
	// prerequisites always have lower indices.
	bool need[RESEARCH_COUNT] = {};
	need[n] = true;
	for (int c = n + 1; c < RESEARCH_COUNT; ++c) {
		const int p1 = NODES[c].prereq, p2 = NODES[c].prereq2;
		need[c] = (p1 >= 0 && need[p1]) || (p2 >= 0 && need[p2]);
	}
	auto needs = [&](int c) { return need[c]; };
	for (size_t q = 0; q < research_queue_.size();) {
		const int c = research_queue_[q];
		if (!needs(c)) {
			++q;
			continue;
		}
		if (research_paid_[c]) {
			rp += static_cast<float>(NODES[c].cost); // started: full refund, progress lost
		}
		research_paid_[c] = false;
		research_hours_[c] = 0.0f;
		for (Structure &s : structures) {
			if (is_research_site(s) && s.research == c) {
				s.research = -1;
			}
		}
		research_queue_.erase(research_queue_.begin() + static_cast<std::ptrdiff_t>(q));
	}
	return true;
}

void Game::research_tent_lost(int idx) {
	Structure &s = structures[static_cast<size_t>(idx)];
	if (s.research < 0) {
		return;
	}
	// Paused: progress and payment kept, back at the head of the queue.
	const int node = s.research;
	s.research = -1;
	research_queue_.erase(std::remove(research_queue_.begin(), research_queue_.end(), node), research_queue_.end());
	research_queue_.insert(research_queue_.begin(), node);
}

void Game::finish_research(int node) {
	research_done_[node] = true;
	research_paid_[node] = false;
	research_hours_[node] = NODES[node].hours;
	research_queue_.erase(std::remove(research_queue_.begin(), research_queue_.end(), node), research_queue_.end());
	for (Structure &s : structures) {
		if (is_research_site(s) && s.research == node) {
			s.research = -1;
		}
	}
	if (node == static_cast<int>(Research::ReinforcedGates)) {
		// Existing gates too, HP scaled with the max.
		for (Structure &s : structures) {
			if (is_gate(s.kind)) {
				s.max_hp *= REINFORCED_GATE_MULT;
				s.hp *= REINFORCED_GATE_MULT;
			}
		}
		flow_hp_dirty_ = true;
		++walls_hp_version;
	}
	// Every other effect is read live (MG mods, unlocked kinds and tiers, irrigation, storage caps).
	GameEvent e;
	e.type = GameEvent::ResearchCompleted;
	e.key = NODES[node].id;
	events.push_back(e);
}

void Game::complete_research_now(const std::string &id) {
	const int n = research_from_id(id);
	if (n < 0) {
		return;
	}
	std::vector<int> chain;
	missing_chain(n, research_done_, [](int) { return false; }, chain);
	for (const int c : chain) {
		finish_research(c);
	}
}

// ---------------------------------------------------------------- per step

void Game::update_research(float game_hours) {
	research_waiting_rp_ = false;
	// Pass 1: tents let go of finished nodes and of their node when nobody is assigned any more (paused
	// in place: payment, progress and queue position kept), so a staffed tent can carry on with it in
	// pass 2 of this very step. `taken` marks the nodes a tent still holds.
	bool taken[RESEARCH_COUNT] = {};
	for (Structure &s : structures) {
		if (!is_research_site(s) || s.research < 0) {
			continue;
		}
		if (research_done_[s.research] || s.jobs_filled <= 0) {
			s.research = -1;
		} else {
			taken[s.research] = true;
		}
	}
	// Pass 2: free tents with researchers pick a node, then every tent works.
	for (size_t i = 0; i < structures.size(); ++i) {
		Structure &s = structures[i];
		if (!is_research_site(s)) {
			continue;
		}
		if (s.research < 0 && s.jobs_filled > 0) {
			// The first queued node no other tent works on whose prerequisites are done. A node that
			// still has to be paid and cannot be waits; no unpaid node behind it jumps it (a paused,
			// already paid node may still be picked up).
			bool blocked = false;
			for (const int node : research_queue_) {
				if (research_done_[node] || taken[node] || !research_done(NODES[node].prereq) || !research_done(NODES[node].prereq2)) {
					continue;
				}
				if (!research_paid_[node]) {
					if (blocked) {
						continue;
					}
					if (!(rp + 1e-4f >= static_cast<float>(NODES[node].cost))) { // NaN never affords
						blocked = true;
						research_waiting_rp_ = true;
						continue;
					}
					rp -= static_cast<float>(NODES[node].cost);
					research_paid_[node] = true;
					GameEvent e;
					e.type = GameEvent::ResearchStarted;
					e.key = NODES[node].id;
					events.push_back(e);
				}
				s.research = node;
				taken[node] = true;
				break;
			}
		}
		if (s.research < 0 || !(game_hours > 0.0f)) {
			continue;
		}
		float rate = 0.0f;
		for (const Survivor &sv : survivors) {
			if (sv.cat == JobCat::Research && sv.job == static_cast<int>(i)) {
				rate += sv.research_speed();
			}
		}
		const int node = s.research;
		research_hours_[node] += rate * work_speed() * game_hours;
		if (research_hours_[node] + 1e-4f >= NODES[node].hours) {
			finish_research(node);
		}
	}
	// Skill grows with time actually spent at the research tent.
	if (game_hours > 0.0f) {
		for (Survivor &sv : survivors) {
			if (sv.cat != JobCat::Research || !sv.at_job || sv.skill >= SKILL_EXPERT) {
				continue;
			}
			sv.skill_hours += game_hours;
			if (sv.skill_hours >= SKILL_HOURS[sv.skill]) {
				sv.skill_hours -= SKILL_HOURS[sv.skill];
				++sv.skill;
				if (sv.skill >= SKILL_EXPERT) {
					sv.skill_hours = 0.0f;
				}
				++survivors_version;
				GameEvent e;
				e.type = GameEvent::ResearcherPromoted;
				e.name = sv.name;
				e.a = sv.skill;
				events.push_back(e);
			}
		}
	}
}

// ---------------------------------------------------------------- wall upgrades

namespace {
// Whole-wall upgrade price: ceil(0.9 x sum), in integers.
int loop_price(int sum) { return (sum * (100 - UPGRADE_LOOP_DISCOUNT_PCT) + 99) / 100; }
} // namespace

float Game::gate_max_hp(Kind k, int tier) const {
	const int t = std::max(1, std::min(WALL_TIERS, tier));
	float hp = kind_info(k).hp * (WALL_TIER_HP[t] / WALL_TIER_HP[1]);
	if (research_done(Research::ReinforcedGates)) {
		hp *= REINFORCED_GATE_MULT;
	}
	return hp;
}

int Game::upgrade_diff(const Structure &s, int tier) const {
	const int d = WALL_TIER_COST[tier] - WALL_TIER_COST[std::max(1, s.tier)];
	return is_gate(s.kind) ? d * GATE_UPGRADE_MULT * s.w * s.h : d;
}

WallPreview Game::upgrade_preview(const std::vector<CellPos> &cand, int tier, bool loop_discount) const {
	WallPreview p;
	p.tier = resolve_tier(tier);
	p.valid = !game_over;
	p.cells.reserve(cand.size());
	int last_gate = -1; // a vehicle gate covers 3 cells: count it once
	for (const CellPos &c : cand) {
		if (!in_bounds(c)) {
			break;
		}
		const Structure *s = structure_at(c);
		// Wall and gate cells of a lower tier that are not already ordered, and wall-mounted MG towers /
		// CIWS / sensors (the wall under them goes up with the rest, so the mount rises with it).
		if (!s || !(s->kind == Kind::Wall || is_gate(s->kind) || is_wall_mount(*s)) || s->tier >= p.tier || s->upgrade_to > 0) {
			continue;
		}
		if (is_gate(s->kind)) {
			const int gi = struct_at[static_cast<size_t>(cell_index(c))];
			bool dup = gi == last_gate;
			for (const CellPos &o : p.cells) {
				dup = dup || struct_at[static_cast<size_t>(cell_index(o))] == gi;
			}
			if (dup) {
				continue;
			}
			last_gate = gi;
		}
		p.cells.push_back(c);
		p.cost += upgrade_diff(*s, p.tier);
	}
	if (loop_discount) {
		p.cost = loop_price(p.cost);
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

WallPreview Game::preview_upgrade(CellPos from, CellPos to, int tier) const {
	std::vector<CellPos> line;
	line_cells(from, to, line);
	return upgrade_preview(line, tier);
}

WallPreview Game::preview_upgrade_section(CellPos cell, int tier) const {
	std::vector<CellPos> run;
	const Structure *s0 = structure_at(cell);
	if (s0 && is_gate(s0->kind)) {
		run.push_back(cell); // a gate is its own section
	} else if (s0 && (s0->kind == Kind::Wall || is_wall_mount(*s0))) {
		// Connected same-tier wall cells through `cell` (8-neighbour), breadth first, capped. Visited
		// cells are marked in a map-sized scratch buffer (cleared again below), not searched in `run`.
		const size_t cap = static_cast<size_t>(UPGRADE_SECTION_MAX);
		section_seen_.resize(struct_at.size(), 0);
		const int t0 = s0->tier;
		run.reserve(cap);
		run.push_back(cell);
		section_seen_[static_cast<size_t>(cell_index(cell))] = 1;
		for (size_t q = 0; q < run.size() && run.size() < cap; ++q) {
			const CellPos c = run[q];
			for (int dy = -1; dy <= 1; ++dy) {
				for (int dx = -1; dx <= 1; ++dx) {
					const CellPos n{ c.x + dx, c.y + dy };
					if ((dx == 0 && dy == 0) || run.size() >= cap || !in_bounds(n)) {
						continue;
					}
					uint8_t &seen = section_seen_[static_cast<size_t>(cell_index(n))];
					if (seen) {
						continue;
					}
					const Structure *s = structure_at(n);
					if (s && (s->kind == Kind::Wall || is_wall_mount(*s)) && s->tier == t0) {
						seen = 1;
						run.push_back(n);
					}
				}
			}
		}
		for (const CellPos &c : run) {
			section_seen_[static_cast<size_t>(cell_index(c))] = 0;
		}
	}
	return upgrade_preview(run, tier);
}

int Game::order_upgrades(const WallPreview &p, bool loop_discount) {
	if (!p.valid || p.cost > materials || p.cells.empty()) {
		return 0;
	}
	materials -= p.cost;
	// Whole-wall orders: each cell records its discounted share (floor of 90 %, the rounding rest on
	// the first cells), so refunds of removed cells add up to exactly what was paid.
	int rest = p.cost;
	if (loop_discount) {
		for (const CellPos &c : p.cells) {
			const Structure &s = structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(c))])];
			rest -= upgrade_diff(s, p.tier) * (100 - UPGRADE_LOOP_DISCOUNT_PCT) / 100;
		}
	}
	for (const CellPos &c : p.cells) {
		const int32_t idx = struct_at[static_cast<size_t>(cell_index(c))];
		Structure &s = structures[static_cast<size_t>(idx)];
		const int diff = upgrade_diff(s, p.tier);
		s.upgrade_to = p.tier;
		s.upgrade_min = 0.0f;
		s.upgrade_paid = diff;
		if (loop_discount) {
			s.upgrade_paid = diff * (100 - UPGRADE_LOOP_DISCOUNT_PCT) / 100;
			if (rest > 0) {
				++s.upgrade_paid;
				--rest;
			}
		}
		upgrade_queue_.push_back(idx);
	}
	jobs_dirty_ = true; // with auto repair off the crew slots come with the queue
	ensure_jobs();
	return static_cast<int>(p.cells.size());
}

int Game::upgrade_walls(CellPos from, CellPos to, int tier) { return order_upgrades(preview_upgrade(from, to, tier)); }

int Game::upgrade_section(CellPos cell, int tier) { return order_upgrades(preview_upgrade_section(cell, tier)); }

WallPreview Game::preview_upgrade_loop(CellPos cell, int tier) const {
	// Scratch buffers (run, stack, visited) are reused: the UI previews this on every hover. They are
	// moved into locals for the walk and back afterwards (no allocation once they have grown).
	std::vector<CellPos> run = std::move(loop_run_);
	run.clear();
	auto conducts = [&](const Structure *s) {
		return s && (s->kind == Kind::Wall || is_gate(s->kind) || is_wall_mount(*s));
	};
	if (conducts(structure_at(cell))) {
		// Depth first along the wall from `cell` (orthogonal neighbours tried first), so the order runs
		// along the wall instead of spreading out both ways. Every wall, gate and wall-mounted MG cell
		// conducts; only lower-tier walls not yet ordered are collected (upgrade_preview filters by
		// tier and queue). Visited cells are marked in the map-sized scratch buffer and cleared again.
		const int rt = resolve_tier(tier);
		const size_t cap = static_cast<size_t>(UPGRADE_LOOP_MAX);
		section_seen_.resize(struct_at.size(), 0);
		std::vector<CellPos> stack = std::move(loop_stack_), visited = std::move(loop_visited_);
		stack.clear();
		visited.clear();
		stack.push_back(cell);
		static const int NB[8][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 }, { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
		while (!stack.empty() && run.size() < cap) {
			const CellPos c = stack.back();
			stack.pop_back();
			uint8_t &seen = section_seen_[static_cast<size_t>(cell_index(c))];
			if (seen) {
				continue;
			}
			seen = 1;
			visited.push_back(c);
			const Structure *s = structure_at(c);
			if ((s->kind == Kind::Wall || is_gate(s->kind) || is_wall_mount(*s)) && s->tier < rt && s->upgrade_to == 0) {
				run.push_back(c); // gates and wall mounts in the ring come along (a wide gate counted once)
			}
			// Pushed last = popped first: orthogonal neighbours (east, south, west, north order).
			for (const auto &d : NB) {
				const CellPos n{ c.x + d[0], c.y + d[1] };
				if (in_bounds(n) && !section_seen_[static_cast<size_t>(cell_index(n))] && conducts(structure_at(n))) {
					stack.push_back(n);
				}
			}
		}
		for (const CellPos &c : visited) {
			section_seen_[static_cast<size_t>(cell_index(c))] = 0;
		}
		loop_stack_ = std::move(stack);
		loop_visited_ = std::move(visited);
	}
	WallPreview p = upgrade_preview(run, tier, true);
	loop_run_ = std::move(run);
	return p;
}

int Game::upgrade_loop(CellPos cell, int tier) { return order_upgrades(preview_upgrade_loop(cell, tier), true); }

void Game::upgrade_removed(int idx) {
	Structure &s = structures[static_cast<size_t>(idx)];
	const int refund = s.upgrade_paid;
	s.upgrade_to = 0;
	s.upgrade_min = 0.0f;
	s.upgrade_paid = 0;
	upgrade_queue_.erase(std::remove(upgrade_queue_.begin(), upgrade_queue_.end(), idx), upgrade_queue_.end());
	add_materials_capped(refund);
	if (upgrade_queue_.empty() && clear_queue_.empty() && trench_queue_.empty() && crew_for_upgrades_) {
		jobs_dirty_ = true;
	}
}

} // namespace dp
