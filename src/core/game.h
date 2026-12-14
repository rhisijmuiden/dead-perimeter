// Game: the whole prototype simulation (grid, structures, horde, turrets, power, noise, clock).
// DPWorld (src/godot) wraps this 1:1; tests drive it directly.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "day_clock.h"
#include "flow_field.h"
#include "horde.h"
#include "noise.h"
#include "power.h"
#include "rng.h"
#include "terrain.h"
#include "turret.h"
#include "types.h"

namespace dp {

// Prototype numbers (docs/ARCHITECTURE.md "Gameplay rules").
constexpr int START_MATERIALS = 600;
constexpr float START_FUEL = 400.0f;
constexpr int START_AMMO = 3000;
constexpr float ZOMBIE_SHAMBLE = 1.1f;
constexpr float ZOMBIE_JOG = 2.4f;
constexpr float ZOMBIE_JOG_RADIUS = 25.0f;
constexpr float ZOMBIE_ATTACK_DPS = 1.5f; // per zombie, vs walls/gates/structures
constexpr float GENERATOR_KW = 20.0f;
constexpr float GENERATOR_L_PER_HOUR = 4.0f;
constexpr float SEARCHLIGHT_KW = 2.0f;
constexpr float GATE_MOTOR_KW = 1.0f;
constexpr float GATE_AUTO_RADIUS = 30.0f;
constexpr float WALL_COST_PER_HP = 0.2f; // flow-field cost of a wall cell per HP
// Flow-field cost uses HP rounded up to quarters of max HP, so damage only re-dirties the field
// when a structure drops into a lower band (not on every hit).
constexpr int FLOW_HP_BANDS = 4;
constexpr float FLOW_HP_REBUILD_DELAY = 3.0f; // seconds a band change may wait before a rebuild
constexpr float HORDE_SPAWN_MIN = 90.0f; // see "Contract changes" in docs/ARCHITECTURE.md
constexpr float HORDE_SPAWN_MAX = 140.0f;
// Night horde: several groups along an arc around the base, released one after another so they
// arrive over roughly 60-90 s instead of all at once.
constexpr int HORDE_GROUPS_MIN = 4;
constexpr int HORDE_GROUPS_MAX = 6;
constexpr float HORDE_ARC = 160.0f * DEG; // angular spread of the group centres
constexpr float HORDE_RELEASE_SPREAD = 45.0f; // seconds between the first and the last group
constexpr float HORDE_GROUP_RADIUS = 10.0f; // metres around a group centre
// Most 1/30 s substeps one Game::step() call runs (= 720 s, one full day/night cycle at x1).
constexpr int MAX_STEP_SUBSTEPS = 30 * 720;

// Auto repair (GDD 5, "Contract changes (auto repair)" in docs/ARCHITECTURE.md).
constexpr float REPAIR_HP_PER_SEC = 10.0f; // per cell being repaired
// Step 3a: the repair crew replaces the fixed 4 cells. Each survivor on the crew repairs one cell at
// once (at least 1 while anyone is on it, also with the low-morale slowdown). Crew slots:
constexpr int REPAIR_CREW_SLOTS = 4;
constexpr float REPAIR_SAFE_RADIUS = 15.0f; // no zombie within this many metres of the cell
constexpr float REPAIR_MATERIALS_PER_HP = 0.05f; // 5 materials per 100 HP, rounded up per cell
constexpr float REPAIR_SCAN_INTERVAL = 0.5f; // seconds between re-picking the cells to repair
constexpr float REPAIR_NOISE_ACTIVITY = 0.3f; // construction activity while repairing (day only)

// ---------------------------------------------------------------- step 3a economy
// Numbers from docs/ARCHITECTURE.md "Step 3a contract: base economy" (first pass, tunable).
constexpr int START_SURVIVORS = 6;
constexpr float START_FOOD = 40.0f;
constexpr float START_WATER = 40.0f;
constexpr float FOOD_PER_SURVIVOR_DAY = 1.0f;
constexpr float WATER_PER_SURVIVOR_DAY = 1.5f;
// Storage caps: command post base + per storage building.
constexpr float BASE_FOOD_CAP = 100.0f;
constexpr float BASE_WATER_CAP = 100.0f;
constexpr int BASE_MATERIALS_CAP = 600;
constexpr int BASE_AMMO_CAP = 4000;
constexpr float BASE_FUEL_CAP = 400.0f;
constexpr int WAREHOUSE_MATERIALS = 400;
constexpr float WAREHOUSE_FOOD = 200.0f;
constexpr int WAREHOUSE_AMMO = 3000;
constexpr float WAREHOUSE_FUEL = 300.0f;
constexpr float WATER_TOWER_WATER = 300.0f;
// Production per in-game hour at full staffing.
constexpr float FIELD_FOOD_H = 2.0f; // by day only, needs >= 1 water in stock
constexpr float FIELD_WATER_H = 0.5f; // irrigation
constexpr float FARMHOUSE_FOOD_H = 1.0f;
constexpr float FARMHOUSE_BOOST = 0.25f; // per farmhouse within FARMHOUSE_RANGE of a field
constexpr float FARMHOUSE_RANGE = 8.0f; // metres, footprint edge to edge
constexpr float HAND_PUMP_WATER_H = 2.0f;
constexpr float WATER_PUMP_WATER_H = 6.0f;
constexpr float WATER_PUMP_KW = 3.0f;
constexpr float FIELD_TRAMPLE_DPS = 0.5f; // HP/s per walker standing in a field
// Housing.
constexpr int TENT_HOUSING = 4;
constexpr int COMMAND_POST_HOUSING = 4; // the command post sleeps the first 4
constexpr int SLEEP_OUTSIDE_MAX = 2; // arrivals may exceed housing by this many (morale penalty)
// Morale.
constexpr float MORALE_START = 70.0f;
constexpr float MORALE_BASE = 60.0f; // target before the reasons below
constexpr float MORALE_FOOD_OK = 5.0f, MORALE_WATER_OK = 5.0f, MORALE_POWERED = 5.0f, MORALE_HOUSED = 5.0f;
constexpr float MORALE_FOOD_SHORT = -25.0f, MORALE_WATER_SHORT = -30.0f, MORALE_SLEEP_OUTSIDE = -8.0f;
constexpr float MORALE_PER_DEATH = -10.0f; // recovers at MORALE_GRIEF_RECOVERY per in-game day
constexpr float MORALE_GRIEF_RECOVERY = 5.0f;
constexpr float MORALE_PER_BREACH = -2.0f, MORALE_BREACH_MAX = -15.0f; // recovers like grief
constexpr float MORALE_RISE_H = 4.0f; // morale moves towards its target this fast (per in-game hour) ...
constexpr float MORALE_FALL_H = 12.0f; // ... and falls this fast ("drops fast" on shortages)
constexpr float MORALE_SLOW = 30.0f; // below: work speed x0.6
constexpr float MORALE_SLOW_FACTOR = 0.6f;
constexpr float MORALE_LEAVE = 10.0f; // below: someone leaves each dawn
constexpr float SHORTAGE_LEAVE_HOURS = 24.0f; // at 0 food or water this long: one survivor leaves
constexpr float SURVIVOR_WALK = 1.4f; // m/s
// Survivor paths: the friendly distance field covers the structures' bounding box plus this margin.
constexpr int FRIENDLY_MARGIN = 12; // cells
// Power upgrade.
constexpr float WINDMILL_KW = 8.0f; // x wind^1.5
constexpr float BATTERY_KWH = 40.0f;
constexpr float BATTERY_EFFICIENCY = 0.9f; // applied when charging
constexpr float BATTERY_MAX_KW = 20.0f; // per battery: most it charges (grid side) or discharges
// A generator that is running keeps running until its grid's batteries are this far above
// gen_threshold (so charging from it cannot flip it on and off every step).
constexpr float GEN_HYSTERESIS = 0.15f;
constexpr float GEN_THRESHOLD_DEFAULT = 0.1f;
constexpr float NOISE_WINDMILL = 2.0f;

// ---------------------------------------------------------------- step 3b research + wall tiers
// Numbers from docs/ARCHITECTURE.md "Step 3b contract: research tree + wall tiers" (first pass).
constexpr float START_RP = 20.0f, START_CP = 20.0f;
constexpr float POINTS_DAWN_BASE = 10.0f; // + POINTS_DAWN_PER_NIGHT x night number, each dawn
constexpr float POINTS_DAWN_PER_NIGHT = 5.0f;
constexpr float POINTS_NO_BREACH = 5.0f; // extra at dawn when no wall cell was breached that night
constexpr float POINTS_PER_KILL = 0.2f;
constexpr int RESEARCH_QUEUE_MAX = 8;
constexpr int RESEARCH_ID_MAX_LEN = 32; // longer ids are ignored (hostile input)
constexpr int SKILL_EXPERT = 2; // 0 Novice, 1 Specialist, 2 Expert
constexpr float RESEARCH_SPEED[3] = { 1.0f, 1.5f, 2.0f }; // research-hours per in-game hour, by skill
constexpr float SKILL_HOURS[2] = { 24.0f, 72.0f }; // hours at the tent for the next level (Novice, Specialist)
constexpr float SPECIALIST_ARRIVAL_CHANCE = 1.0f / 6.0f;
// Effects
constexpr float MG_DRILL_BONUS = 0.10f; // hit chance +10 points
constexpr float SEARCHLIGHT_MULT = 2.0f, SEARCHLIGHT_OPTICS_MULT = 2.5f;
constexpr float FAST_TRAVERSE_RATE = 140.0f * DEG; // MG yaw speed per second (was MG_YAW_RATE)
constexpr float REINFORCED_GATE_MULT = 2.0f;
constexpr float IRRIGATION_BONUS = 0.25f; // fields +25 % food (adds to the farmhouse boost)
constexpr float LARGE_STORAGE_MULT = 1.5f; // warehouse capacities +50 %
// Wall tiers (index = tier, 0 unused).
constexpr int WALL_TIERS = 7;
constexpr float WALL_TIER_HP[WALL_TIERS + 1] = { 0.0f, 100.0f, 180.0f, 260.0f, 420.0f, 600.0f, 900.0f, 1400.0f };
constexpr int WALL_TIER_COST[WALL_TIERS + 1] = { 0, 5, 8, 12, 20, 26, 40, 60 };
constexpr bool WALL_TIER_SOLID[WALL_TIERS + 1] = { false, false, false, false, true, false, true, true };
constexpr bool WALL_TIER_WALKWAY[WALL_TIERS + 1] = { false, false, false, false, true, false, true, true };
constexpr float UPGRADE_MIN_PER_TIER = 10.0f; // in-game minutes per crew member for a cell to tier t: 10 x t
constexpr int UPGRADE_SECTION_MAX = 256; // cells per upgrade_section()

// ---------------------------------------------------------------- step 3c HQ and logistics
// Numbers from docs/ARCHITECTURE.md "Step 3c contract: HQ and logistics" (first pass, tunable).
// HQ bunker: the 2x2 command post is upgraded in place to a 4x4 bunker whose footprint covers it.
constexpr int HQ_SIZE = 4;
constexpr int HQ_COST = 300; // materials, paid at order
constexpr float HQ_BUILD_HOURS = 6.0f; // in-game hours, no crew needed
constexpr float HQ_SITE_HP = 400.0f; // the construction site adds this to the post's HP pool
constexpr float HQ_BUNKER_HP = 4000.0f;
constexpr int HQ_BUNKER_HOUSING = 8;
constexpr int HQ_RESEARCH_SLOTS = 4; // researchers in the bunker (category research)
// Barracks (houses 8; lights draw 2 kW at night).
constexpr int BARRACKS_HOUSING = 8;
constexpr float BARRACKS_KW = 2.0f;
// Supply deliveries from High Command: touchdown each day at 10:00.
constexpr float SUPPLY_TOUCHDOWN_MIN = 10.0f * 60.0f; // clock minutes
constexpr float SUPPLY_SIGNAL_MIN = 9.5f * 60.0f; // supply_inbound at 09:30
constexpr float SUPPLY_LEG_S = 20.0f; // inbound, on the ground, outbound: game seconds each (x1 = real)
constexpr float SUPPLY_FOOD_PER_SURVIVOR = 1.5f;
constexpr int SUPPLY_AMMO = 600;
constexpr float SUPPLY_FUEL = 40.0f;
constexpr float NOISE_HELICOPTER = 40.0f;
constexpr int SUPPLY_ZONE_RANGE = 20; // landing zone: nearest free 3x3 within this many cells of the post
constexpr int SUPPLY_ZONE_CLEAR = 3; // no structure within this many cells of the landing centre (rotor disc, nose)
constexpr int SUPPLY_ZONE_TAIL = 5; // and none within this many cells along the tail (boom + tail rotor reach ~9 m back)
constexpr int SUPPLY_ZONE_OPEN = 2; // open ground (no trees, water, houses) within this many cells
constexpr float SUPPLY_CRUISE_ALT = 45.0f; // metres above the landing point at the map edge (renderer)
// Whole-wall upgrade.
constexpr int UPGRADE_LOOP_MAX = 4096; // cells per upgrade_loop()
constexpr int UPGRADE_LOOP_DISCOUNT_PCT = 10; // cost = ceil(0.9 x sum of the cell differences)
// Bodies and blood decals (ring buffers; lifetimes in game seconds = real seconds at x1).
constexpr int BODY_MAX = 600;
constexpr float BODY_LIFE_MIN = 30.0f, BODY_LIFE_MAX = 60.0f;
constexpr float BODY_SINK_S = 5.0f; // sinks into the ground over its last 5 s
constexpr int DECAL_MAX = 400;
constexpr float DECAL_LIFE = 120.0f;

// ---------------------------------------------------------------- step 3d defence on the walls
// Numbers from docs/ARCHITECTURE.md "Step 3d contract: defence on the walls" (first pass, tunable).
// Requisitions (Command Points) and the troop helicopter.
constexpr int REQ_RIFLE_COST = 40, REQ_RIFLE_SIZE = 4; // rifle_squad: CP, soldiers
constexpr int REQ_SNIPER_COST = 60, REQ_SNIPER_SIZE = 2; // sniper_team (needs sniper_training)
constexpr int REQ_QUEUE_MAX = 4; // orders not yet delivered, incl. the one in the air
constexpr int REQ_ID_MAX_LEN = 32; // longer ids are ignored (hostile input)
constexpr float TROOP_LEG_S = 20.0f; // inbound (= ETA), on the ground, outbound: game seconds each
// Squads and soldiers.
constexpr float SOLDIER_HP = 100.0f;
constexpr float SOLDIER_WALK = 1.6f; // m/s
constexpr float SOLDIER_BITE_DPS = 5.0f; // per walker next to a soldier on the ground
constexpr float SOLDIER_BITE_RANGE = 1.1f; // metres, soldier to walker
constexpr int GUARD_RADIUS = 4; // cells around the guard point
constexpr float RIFLE_RANGE = 35.0f, RIFLE_INTERVAL = 1.4f, RIFLE_HIT = 0.40f, RIFLE_DAMAGE = 100.0f;
constexpr float SNIPER_RANGE = 80.0f, SNIPER_INTERVAL = 3.0f, SNIPER_HIT = 0.75f, SNIPER_DAMAGE = 100.0f;
constexpr float NOISE_RIFLE = 4.0f, NOISE_SNIPER = 1.0f; // per firing soldier (smoothed like MGs)
constexpr float WALKWAY_RANGE_MULT = 1.15f; // on a walkway or tower: +15 % range ...
constexpr float WALKWAY_HIT_BONUS = 0.10f; // ... and +10 points hit chance
constexpr float SEE_THROUGH_HIT_MULT = 0.75f; // ground fire through a tier 5 (gappy steel) cell: -25 %
constexpr float EXP_HIT_PER_LEVEL = 0.05f; // +5 points per experience level
constexpr int EXP_KILLS[3] = { 25, 75, 150 }; // Regular, Veteran, Elite ...
constexpr int EXP_NIGHTS[3] = { 2, 4, 7 }; // ... or after this many nights
constexpr float SOLDIER_RETARGET_S = 0.5f;
constexpr float PATROL_PAUSE_S = 2.5f; // pause at each end of a soldier's patrol stretch
// Automatic turret (MG tower upgrade).
constexpr int AUTO_TURRET_COST = 60; // materials
constexpr float AUTO_TURRET_KW = 1.0f;
constexpr float AUTO_TURRET_HIT_MALUS = 0.05f;
constexpr float AUTO_ALERT_DELAY = 2.0f; // seconds from first detection to the first round
constexpr float AUTO_ALERT_COOLDOWN = 30.0f; // one turret_alert per turret per 30 s
constexpr float AUTO_DISENGAGE_S = 5.0f; // no target this long: back to idle (next target = new alert + delay)
// CIWS (rotary cannon).
constexpr float CIWS_KW = 8.0f;
constexpr float CIWS_RANGE = 60.0f;
constexpr float CIWS_SPIN_UP_S = 1.0f, CIWS_SPIN_DOWN_S = 2.0f;
constexpr float CIWS_ROUNDS_PER_S = 50.0f, CIWS_DAMAGE = 30.0f, CIWS_HIT = 0.30f;
constexpr float CIWS_OVERHEAT_S = 8.0f, CIWS_COOL_S = 5.0f;
constexpr float CIWS_YAW_RATE = 180.0f * DEG, CIWS_ALIGN_TOL = 4.0f * DEG;
constexpr float CIWS_WALL_HALF_ARC = 120.0f * DEG; // 240 degrees on a wall, centred outward
constexpr int CIWS_MIN_WALL_TIER = 6;
constexpr int CIWS_TRACER_EVERY = 5;
constexpr float NOISE_CIWS = 45.0f;
// Turret modes (CIWS and automatic turrets).
constexpr int HORDE_ALERT_COUNT = 15; // horde_alert: fires only with at least this many walkers in range
constexpr float LAST_LINE_HP = 0.5f; // last_line: only when a wall cell in range is below 50 % HP
constexpr float MODE_CHECK_S = 0.5f;

// Research nodes in tree order (docs/ARCHITECTURE.md "Research nodes").
enum class Research : uint8_t {
	WallT2,
	WallT3,
	WallT4,
	WallT5,
	WallT6,
	WallT7,
	ReinforcedGates,
	HqBunker, // step 3c
	MgDrill,
	SearchlightOptics,
	FastTraverse,
	Barracks, // step 3c
	SniperTraining, // step 3d
	AutoTurret, // step 3d
	Ciws, // step 3d
	GroundwaterPumps,
	BatteryBanks,
	SelfSufficiency, // step 3c: unlocks field + farmhouse
	Irrigation,
	LargeStorage,
	Count
};
constexpr int RESEARCH_COUNT = static_cast<int>(Research::Count);
struct ResearchInfo {
	const char *id;
	const char *branch; // "construction" / "defence" / "economy"
	int cost; // RP, paid when it starts
	float hours; // research-hours
	int prereq; // node index, -1 = none
	const char *unlocks; // kinds or "wall_tN", comma separated ("field,farmhouse"), "" = none
	int prereq2 = -1; // second prerequisite (step 3c: irrigation), -1 = none; always an earlier node
};
const ResearchInfo &research_info(int node);
int research_from_id(const std::string &id); // -1 when unknown
// Node that unlocks a kind (-1 = unlocked from the start).
int research_for_kind(Kind k);
// Node that unlocks a wall tier (-1 for tier 1).
inline int research_for_tier(int tier) { return tier >= 2 && tier <= WALL_TIERS ? static_cast<int>(Research::WallT2) + tier - 2 : -1; }

struct KindInfo {
	int cost;
	float hp;
	const char *name;
	int w = 1, h = 1; // footprint at rotation 0 (rotates in 90 degree steps)
	int jobs = 0;
	JobCat cat = JobCat::None;
};
KindInfo kind_info(Kind k);
Kind kind_from_name(const std::string &name);
const char *terrain_name(Terrain t);
const char *job_cat_name(JobCat c);
JobCat job_cat_from_name(const std::string &name);
// Footprint size for a kind at a rotation (0..7; 90 degree steps = rotation / 2).
void footprint(Kind k, int rotation, int &w, int &h);

// Someone who walks on the friendly field (survivors, step 3d soldiers): position and the planned
// route (core space, metres) along `path` (cells on the friendly field, see Game::friendly_field())
// towards the target point (tx, ty).
struct PathAgent {
	float x = 0.0f, y = 0.0f;
	float tx = 0.0f, ty = 0.0f;
	std::vector<int32_t> path; // map cell indices still to walk through (centres), in order
	size_t path_i = 0; // next entry of `path`
	float path_tx = -1.0f, path_ty = -1.0f; // target the path was planned for
	float end_x = 0.0f, end_y = 0.0f; // where the path ends: the target, or the nearest reachable cell to it
	uint32_t path_ver = 0; // friendly field version the path was planned on
	bool stuck = false; // no way to the target on the friendly field: stands still
	float heading = 0.0f;
	float anim = 0.0f; // walk phase
};

struct Survivor : PathAgent {
	int id = 0;
	std::string name;
	uint32_t portrait = 0; // seed for the procedural portrait
	int job = -1; // structure index, -1 = none (repair crew has job -1 and cat Repair)
	JobCat cat = JobCat::None;
	int home = -1; // tent structure index, -1 = command post
	float wander = 0.0f; // seconds until a new wander point
	bool inside = false; // at home at night (not drawn)
	bool at_job = false; // standing at the job (gunner on the deck)
	int arrived_day = 1;
	// Step 3b: researcher skill (0 Novice, 1 Specialist, 2 Expert) and in-game hours spent at the
	// research tent towards the next level.
	int skill = 0;
	float skill_hours = 0.0f;
	float skill_progress() const { return skill >= SKILL_EXPERT ? 1.0f : clampf(skill_hours / SKILL_HOURS[skill], 0.0f, 1.0f); }
	float research_speed() const { return RESEARCH_SPEED[skill < 0 ? 0 : (skill > SKILL_EXPERT ? SKILL_EXPERT : skill)]; }
};

// Step 3c: a killed walker's body (ring buffer, see Game::bodies()). t = age, life = when it is gone
// (it sinks over the last BODY_SINK_S); both in game seconds.
struct Body {
	float x = 0.0f, y = 0.0f, yaw = 0.0f;
	uint32_t look = 0; // the walker's look seed (clothes match)
	float t = 0.0f, life = 0.0f;
	bool active = false;
	// 0 lying on the ground .. 1 sunk (the last BODY_SINK_S of its life).
	float sink() const { return clampf((t - (life - BODY_SINK_S)) / BODY_SINK_S, 0.0f, 1.0f); }
};
// Blood stain where a body fell; fades over DECAL_LIFE.
struct Decal {
	float x = 0.0f, y = 0.0f, yaw = 0.0f, size = 1.0f;
	float t = 0.0f;
	bool active = false;
	float alpha() const { return clampf(1.0f - t / DECAL_LIFE, 0.0f, 1.0f); }
};
// Supply helicopter flight (one at a time). phase: 0 none, 1 inbound, 2 on the ground, 3 outbound;
// t = game seconds into the phase.
struct SupplyFlight {
	int phase = 0;
	float t = 0.0f;
	Vec2 from; // map-edge entry point (metres)
	Vec2 landing; // touchdown point (metres)
	float landing_yaw = 0.0f; // heading on the ground: tail toward the most open side (pad: away from the mast)
	bool on_helipad = false; // landing on the bunker roof
	bool crate = false; // no landing zone: hovers over the post and drops a crate
	bool delivered = false;
	bool scheduled = false; // the daily 10:00 flight (inbound leg timed on the clock), not a debug show flight
	// Current position (metres), height above the landing point's ground (metres) and yaw.
	float x = 0.0f, y = 0.0f, alt = 0.0f, yaw = 0.0f;
};

// Step 3d: squads of soldiers (game_defence.cpp). The player orders squads, never single soldiers.
enum class SquadKind : uint8_t { Rifle, Sniper };
enum class SquadOrder : uint8_t { Return, ManWall, Guard };
const char *squad_kind_id(SquadKind k); // "rifle_squad" / "sniper_team"
const char *squad_order_name(SquadOrder o); // "return" / "man_wall" / "guard"
struct Soldier : PathAgent {
	std::string name;
	float hp = SOLDIER_HP;
	int home = -1; // bed: barracks / tent structure index, -1 = command post / bunker
	// On a wall: the walkway (or wall-mounted MG) cell it stands on, map index; -1 = on the ground.
	int on_cell = -1;
	// Man-wall patrol: stretch [lo, hi] of the squad's walkway cells, next cell `pi`, direction.
	int lo = 0, hi = 0, pi = 0, dir = 1;
	bool climbing = false; // walking straight from the ground onto its first walkway cell
	float pause = 0.0f; // seconds still paused at a patrol end
	float cooldown = 0.0f; // seconds to the next shot
	float retarget = 0.0f; // seconds to the next target search
	int target = -1; // horde slot
	float aim_yaw = 0.0f;
	float firing = 0.0f; // 0..1 activity (noise), decays like the MGs
	float flash = 0.0f; // muzzle flash timer (render)
	bool inside = false; // in reserve, in its bed building at night (not drawn, cannot be bitten)
	bool at_post = false; // reached its spot (on the wall, guard spot, home)
	float gx = 0.0f, gy = 0.0f; // guard spot (metres)
	int state = 0; // 0 moving, 1 patrol, 2 firing, 3 guard, 4 reserve (soldier_state_name)
};
const char *soldier_state_name(int state);
struct Squad {
	int id = 0;
	SquadKind kind = SquadKind::Rifle;
	int number = 1; // "Rifle Squad <number>"
	std::string name;
	std::vector<Soldier> soldiers;
	SquadOrder order = SquadOrder::Return;
	std::vector<CellPos> order_cells; // man_wall: the snapped line; guard: the guard point
	std::vector<int32_t> walk_cells; // man_wall: walkway cells of the line now (map indices, runs in line order)
	std::vector<int32_t> walk_run; // run id per walk_cells entry (adjacent cells share a run)
	uint32_t layout_ver = ~0u; // structures_version the walkway layout was made for
	uint32_t layout_tier_ver = ~0u; // walls_tier_version too (an upgrade can add or take a walkway)
	int experience = 0; // 0 Green, 1 Regular, 2 Veteran, 3 Elite
	int kills = 0;
	int nights = 0;
};
struct RequisitionView {
	const char *id;
	int cost;
	int soldiers;
	bool available;
	const char *reason; // "" when available
	const char *required; // research id for ERR_NOT_RESEARCHED, else ""
};
struct OrderCheck {
	bool valid = false;
	std::string reason;
	std::vector<CellPos> cells; // man_wall: the snapped line on the map
	std::vector<CellPos> walkway; // man_wall: the cells of the line that count
};
// Turret modes (CIWS and automatic turrets).
enum class TurretMode : uint8_t { Auto, HordeAlert, LastLine, Hold };
const char *turret_mode_name(TurretMode m);
// CIWS state (rotary cannon); yaw convention as everywhere.
struct CiwsState {
	float x = 0.0f, y = 0.0f;
	float yaw_center = 0.0f, half_arc = PI, yaw = 0.0f;
	float spin = 0.0f; // 0..1 barrel spin
	float heat = 0.0f; // 0..1
	bool overheated = false; // cooling down: no fire until heat is back to 0
	int target = -1;
	float retarget = 0.0f;
	float fire_acc = 0.0f;
	int round_counter = 0;
	float firing = 0.0f; // 0..1 activity (noise)
	float flash = 0.0f;
};

struct MoraleReason {
	const char *key;
	float amount;
};

struct Structure {
	Kind kind = Kind::None;
	int x = 0, y = 0, w = 1, h = 1;
	float hp = 0.0f, max_hp = 0.0f;
	int rotation = 0;
	bool connected = false; // to the power grid
	bool powered = false; // connected and supplied
	// Gate
	bool gate_open = false;
	float gate_t = 0.0f; // 0 closed .. 1 open (animated)
	float gate_yaw = 0.0f; // direction the wall runs through the gate
	// MG nest (shown as "MG tower"). on_wall: mounted on a wall cell; it keeps blocking that cell
	// and losing it breaches the wall.
	MgTurret mg;
	bool on_wall = false;
	// Generator
	bool running = false;
	// Auto repair: HP restored in the current repair run and materials already charged for it.
	float repair_hp = 0.0f;
	int repair_paid = 0;
	// Step 3a economy
	int jobs_filled = 0;
	float production = 0.0f; // current rate per in-game hour (windmill: kW)
	float charge = 0.0f; // battery: kWh stored
	int grid = -1; // power grid id (carriers and consumers), -1 = none
	// Step 3b: wall tier (walls and wall-mounted MG towers: the tier of the wall under it; 0 others).
	int tier = 0;
	// Step 3c: command post stage (0 command post, 1 building the HQ bunker, 2 bunker).
	int stage = 0;
	// Upgrade in place (walls): target tier (0 = not queued), in-game minutes worked, materials paid.
	int upgrade_to = 0;
	float upgrade_min = 0.0f;
	int upgrade_paid = 0;
	// Research tent: node being worked on (-1 = none).
	int research = -1;
	// Step 3d: automatic MG tower (no gunner, needs power), CIWS, turret mode.
	bool automatic = false;
	int auto_state = 0; // automatic MG: 0 idle, 1 alerted (tracking, 2 s delay), 2 engaged
	float auto_t = 0.0f; // alerted: delay left; engaged: seconds without a target
	float alert_cooldown = 0.0f;
	CiwsState ciws;
	TurretMode mode = TurretMode::Auto;
	float mode_timer = 0.0f; // seconds to the next mode condition check
	bool mode_ok = true; // mode condition at the last check

	bool alive() const { return kind != Kind::None; }
	CellPos cell() const { return CellPos{ x, y }; }
	// Footprint centre in metres (core space).
	Vec2 center() const {
		return Vec2{ (static_cast<float>(x) + 0.5f * static_cast<float>(w)) * CELL, (static_cast<float>(y) + 0.5f * static_cast<float>(h)) * CELL };
	}
};

struct GameEvent {
	enum Type {
		DayStarted,
		NightStarted,
		WallBreached,
		StructureDestroyed,
		OutOfAmmo,
		OutOfFuel,
		GameOver,
		SurvivorArrived, // name
		SurvivorLeft, // name, key = reason
		SurvivorDied, // name, key = cause
		Shortage, // key = "food" / "water"
		ResearchStarted, // key = node id
		ResearchCompleted, // key = node id
		PointsEarned, // f = rp, g = cp, key = reason
		ResearcherPromoted, // name, a = skill
		HqCompleted, // step 3c
		SupplyInbound, // f = eta in game seconds (real seconds at x1) to touchdown
		SupplyDelivered, // f = food, a = ammo, g = fuel (what was actually added)
		RequisitionInbound, // step 3d: key = requisition id, f = eta (game seconds)
		SquadArrived, // a = squad id
		SoldierLost, // a = squad id, name
		TurretAlert, // cell
		SquadPromoted // a = squad id, b = new experience level
	};
	Type type = DayStarted;
	int a = 0, b = 0;
	float f = 0.0f, g = 0.0f;
	CellPos cell;
	Kind kind = Kind::None;
	std::string key;
	std::string name;
};

struct NoiseSourceInfo {
	const char *kind;
	float amount;
};

struct PlaceCheck {
	bool valid = false;
	int cost = 0;
	std::string reason;
	std::string required; // research node id when reason is ERR_NOT_RESEARCHED
};

struct WallPreview {
	std::vector<CellPos> cells;
	int cost = 0;
	bool valid = false;
	int tier = 1;
	std::string reason; // "" when valid or nothing to do
};

// Research node as the UI sees it (get_research_tree).
struct ResearchView {
	int node = 0;
	const char *state = "locked"; // locked / available / queued / active / done
	float progress = 0.0f; // 0..1
};

// Active research (one per tent).
struct ActiveResearch {
	int node = 0;
	CellPos tent;
	float progress = 0.0f; // 0..1
	float rate = 0.0f; // research-hours per in-game hour
};

class Game {
public:
	void new_game(uint64_t seed);
	// dt: game seconds (already multiplied by time scale). Internally substeps.
	void step(float dt);

	// Build API. tier: wall tier 1..7; < 1 = best researched, > 7 = 7.
	WallPreview preview_wall_line(CellPos from, CellPos to, int tier = -1) const;
	int build_wall_line(CellPos from, CellPos to, int tier = -1);
	// Upgrade in place (step 3b): existing wall cells on the snapped line (or the connected same-tier
	// run through `cell`, 8-neighbour, max UPGRADE_SECTION_MAX) with a lower tier than `tier`. Cells
	// already in the upgrade queue are skipped. Cost = difference of cell costs, paid at order.
	WallPreview preview_upgrade(CellPos from, CellPos to, int tier = -1) const;
	int upgrade_walls(CellPos from, CellPos to, int tier = -1);
	WallPreview preview_upgrade_section(CellPos cell, int tier = -1) const;
	int upgrade_section(CellPos cell, int tier = -1);
	// Step 3c whole-wall upgrade: every wall cell connected to `cell` (8-neighbour through walls,
	// gates and wall-mounted MGs) with a lower tier, max UPGRADE_LOOP_MAX, ordered along the wall from
	// `cell`. Cost ceil(0.9 x the section cost).
	WallPreview preview_upgrade_loop(CellPos cell, int tier = -1) const;
	int upgrade_loop(CellPos cell, int tier = -1);
	// Step 3c HQ bunker (game_hq.cpp). anchor = top-left of the 4x4 footprint; it must cover the post.
	struct HqPreview {
		bool valid = false;
		int cost = HQ_COST;
		std::vector<CellPos> cells; // the 16 footprint cells (empty when the anchor is far off the map)
		std::string reason;
		std::string required; // research id for ERR_NOT_RESEARCHED
	};
	HqPreview preview_hq(CellPos anchor) const;
	bool upgrade_hq(CellPos anchor);
	int hq_stage() const { return cp_idx_ >= 0 ? structures[static_cast<size_t>(cp_idx_)].stage : 0; }
	float hq_progress() const { return hq_stage() >= 2 ? 1.0f : clampf(hq_hours_ / HQ_BUILD_HOURS, 0.0f, 1.0f); }
	CellPos hq_anchor() const { return hq_anchor_; } // (-1,-1) before upgrade_hq
	CellPos hq_post_cell() const { return hq_post_cell_; } // top-left of the original 2x2 post
	// True for the 12 construction-site cells while the bunker is being built.
	bool hq_site_cell(CellPos c) const;
	int helipads() const { return hq_stage() >= 2 ? 1 : 0; }
	// Housing parts: post or bunker, tents, barracks (sum = housing()).
	int housing_post() const { return hq_stage() >= 2 ? HQ_BUNKER_HOUSING : COMMAND_POST_HOUSING; }
	// Job slots of a structure (the bunker has research slots, kind_info() does not know the stage).
	int jobs_of(const Structure &s) const;
	// Structures researchers work in: research tents and the bunker.
	static bool is_research_site(const Structure &s) { return s.kind == Kind::ResearchTent || (s.kind == Kind::CommandPost && s.stage >= 2); }
	// Supplies (game_hq.cpp).
	const SupplyFlight &supply_flight() const { return supply_; }
	// Where the next helicopter lands (metres): bunker roof, landing zone or over the post (crate).
	Vec2 supply_landing(bool *on_helipad = nullptr, bool *crate = nullptr, float *yaw = nullptr) const;
	// In-game hours until the next touchdown (10:00).
	float supply_eta_hours() const;
	bool supply_inbound() const { return supply_.phase > 0 || supply_signalled_; }
	// get_state.supply.phase: "idle", "inbound", "landed", "outbound" (the flight under way, debug
	// show flights included).
	const char *supply_phase_name() const;
	// The 10:00 delivery of the current day has been handed in (debug_supply_now does not count).
	bool supply_delivered_today() const { return supply_delivered_day_ == clock.day; }
	// Dev/test: deliver now (goods at once, plus a flight if none is under way).
	void debug_supply_now();
	Vec2 supply_entry() const { return supply_entry_; }
	// Step 3d defence (game_defence.cpp).
	std::vector<RequisitionView> requisitions() const;
	bool requisition(const std::string &id);
	const std::vector<int> &requisition_queue() const { return req_queue_; } // 0 rifle_squad, 1 sniper_team
	const SupplyFlight &troop_flight() const { return troop_; }
	int troop_flight_squad_kind() const { return troop_kind_; } // kind on the flight under way (-1 none)
	const std::vector<Squad> &squads() const { return squads_; }
	const Squad *squad(int id) const;
	int soldier_count() const;
	int people() const { return static_cast<int>(survivors.size()) + soldier_count(); } // eat, sleep
	int free_beds() const; // housing - survivors - soldiers - soldiers ordered but not here yet
	OrderCheck check_order(int squad_id, const std::string &order, CellPos from, CellPos to) const;
	bool order_squad(int squad_id, const std::string &order, CellPos from, CellPos to);
	bool upgrade_turret(CellPos cell); // MG tower -> automatic (research auto_turret, 60 materials)
	PlaceCheck can_upgrade_turret(CellPos cell) const;
	bool set_turret_mode(CellPos cell, const std::string &mode); // CIWS and automatic turrets
	// Walkway / tower cell soldiers can man (wall tier 4/6/7, wall-mounted MG).
	bool walkway_cell(int cell) const;
	// Solid for ground fire (wall tier 4/6/7 or a gate; a wall mount by its wall's tier).
	bool solid_cell(int cell) const;
	// Grid ray (DDA) from a to b (metres): false when a solid cell lies strictly between the end
	// cells. see_through set when it crosses a tier 5 cell (ground fire -25 %).
	bool line_of_sight(float ax, float ay, float bx, float by, bool *see_through = nullptr) const;
	// Dev/test: add command points (debug builds only from script).
	void debug_add_cp(float amount);
	// Dev/test: a squad appears at (x, y) metres now (no CP, beds or flight). Returns its id.
	int debug_spawn_squad(SquadKind kind, float x, float y);
	Squad *squad_mut(int id); // tests
	// Bodies and decals (ring buffers; inactive slots have active == false).
	const std::vector<Body> &bodies() const { return bodies_; }
	const std::vector<Decal> &decals() const { return decals_; }
	int body_count() const { return bodies_active_; } // visible bodies (kept count, O(1))
	int decal_count() const { return decals_active_; }
	// Research API (step 3b).
	bool queue_research(const std::string &id); // also queues missing prerequisites first
	bool dequeue_research(const std::string &id); // refunds a started node; queued dependents go too
	bool research_done(int node) const { return node < 0 || (node < RESEARCH_COUNT && research_done_[node]); }
	bool research_done(Research r) const { return research_done(static_cast<int>(r)); }
	// Dev/test helper: marks a node (and its prerequisites) done with its effects, free.
	void complete_research_now(const std::string &id);
	std::vector<ResearchView> research_tree() const;
	std::vector<ActiveResearch> active_research() const;
	const std::vector<int> &research_queue() const { return research_queue_; }
	bool research_waiting_rp() const { return research_waiting_rp_; }
	int researchers() const;
	int best_wall_tier() const;
	bool kind_unlocked(Kind k) const { return research_done(research_for_kind(k)); }
	int upgrading() const { return static_cast<int>(upgrade_queue_.size()); }
	const std::vector<int> &upgrade_queue() const { return upgrade_queue_; }
	float rp = 0.0f, cp = 0.0f;
	PlaceCheck can_place(const std::string &kind, CellPos cell, int rotation) const;
	bool place(const std::string &kind, CellPos cell, int rotation);
	bool demolish(CellPos cell);
	bool toggle_gate(CellPos cell);
	// MG nest only, free: moves the centre of the 120 degree arc to `rotation` (0..7). The barrel
	// keeps its yaw and slews back into the new arc before it fires again.
	bool rotate_structure(CellPos cell, int rotation);
	void set_gate_auto(bool on) { gate_auto_ = on; }
	// Damaged structures (not rubble) are repaired automatically when no zombie is near. Default on.
	void set_auto_repair(bool on) {
		auto_repair_ = on;
		jobs_dirty_ = true; // the repair crew slots come and go with it
		ensure_jobs();
	}
	bool auto_repair() const { return auto_repair_; }
	// Cells repaired in the last substep (0..repair crew size).
	int repairing() const { return repairing_; }
	void skip_to_night();

	// Step 3a economy API
	// Category names in priority order; unknown names are dropped, missing ones appended in the
	// default order (defence > water > food > research > repair); a missing "research" goes directly
	// in front of "repair".
	void set_job_priority(const std::vector<std::string> &order);
	std::vector<std::string> job_priority() const;
	void set_quiet_nights(bool on) { quiet_nights_ = on; }
	bool quiet_nights() const { return quiet_nights_; }
	void set_gen_threshold(float t) { gen_threshold_ = clampf(t, 0.0f, 1.0f); } // NaN -> 0
	float gen_threshold() const { return gen_threshold_; }
	float wind() const { return wind_; }
	float wind_dir() const { return wind_dir_; }
	float battery_kwh() const { return battery_kwh_; }
	float battery_capacity() const { return battery_cap_; }
	int generators_running() const { return generators_running_; }
	float wind_kw() const { return wind_kw_; } // windmill output used + stored this step
	float wind_generated_kw() const { return power_wind_kw_; } // output of all connected windmills (generated)
	float generator_kw() const { return generator_kw_; } // generator power drawn
	float battery_kw() const { return battery_kw_; } // + discharging, - charging
	int housing() const; // post/bunker + 4 per tent + 8 per barracks
	struct HousingParts {
		int post = 0, tents = 0, barracks = 0; // beds per part (get_state.housing)
	};
	HousingParts housing_parts() const; // one pass over the structures; sum = housing()
	int idle() const;
	float food_cap() const;
	float water_cap() const;
	int materials_cap() const;
	// Warehouse capacity multiplier (large_storage research) and one warehouse's materials space.
	float storage_mult() const { return research_done(Research::LargeStorage) ? LARGE_STORAGE_MULT : 1.0f; }
	int warehouse_materials() const { return static_cast<int>(static_cast<float>(WAREHOUSE_MATERIALS) * storage_mult()); }
	int ammo_cap() const;
	float fuel_cap() const;
	float food_rate() const { return food_rate_; }
	float water_rate() const { return water_rate_; }
	const std::vector<MoraleReason> &morale_reasons() const { return morale_reasons_; }
	// Survivors who could work right now (morale slowdown included): 1.0 or MORALE_SLOW_FACTOR.
	float work_speed() const { return morale < MORALE_SLOW ? MORALE_SLOW_FACTOR : 1.0f; }
	// Re-fills job slots now if anything changed (also done every substep).
	void ensure_jobs();
	// Adds a survivor (start crew, arrivals; also for tests). Returns its id.
	int add_survivor();

	// Queries
	bool in_bounds(CellPos c) const { return terrain.in_bounds(c.x, c.y); }
	int cell_index(CellPos c) const { return c.y * terrain.w + c.x; }
	const Structure *structure_at(CellPos c) const;
	bool cell_buildable(CellPos c) const;
	int next_horde_estimate() const;
	std::vector<NoiseSourceInfo> noise_sources() const;
	// Generator capacity online: 20 kW per connected generator while there is fuel (not the draw).
	float power_produced() const { return power_produced_; }
	float power_demand() const { return power_demand_; }
	CellPos command_post_cell() const { return cp_cell_; }
	// Survivor paths. Cells survivors may walk on: open ground, fields and own gates (open or
	// closed); not water, houses or any other structure.
	bool survivor_walkable(int cell) const;
	// Step 3d: the base side of the perimeter: cells reachable from the command post door without
	// passing a gate or wall (the soldier field). With no closed ring everything open is base side.
	// Valid after the soldier field was refreshed (update step, check_order, troop dispatch).
	bool base_side(int cell) const;
	// Shared distance field from the command post door over survivor-walkable cells, covering the
	// structures' bounding box + FRIENDLY_MARGIN. Rebuilt lazily when structures change.
	const FlowField &friendly_field() {
		ensure_friendly();
		return friendly_;
	}
	// Map cell index <-> friendly field cell index (-1 when outside the field's window).
	int friendly_local(int cell) const;
	int friendly_global(int local) const { return (local / friendly_.width() + friendly_y0_) * terrain.w + local % friendly_.width() + friendly_x0_; }
	uint32_t friendly_rebuilds = 0; // stats (tests/bench)

	// Drained by the owner after each step.
	std::vector<GameEvent> events;
	std::vector<ShotEvent> shots;

	// State (read-only for renderer/UI).
	TerrainMap terrain;
	Horde horde;
	std::vector<Structure> structures;
	std::vector<int32_t> struct_at; // cell -> structure index or -1
	std::vector<CellPos> rubble;
	std::vector<PowerNode> power_nodes;
	std::vector<int32_t> power_node_struct; // power node -> structure index
	std::vector<PowerLink> power_links;
	FlowField flow;
	DayClock clock;
	NoiseLevel noise;
	int materials = 0;
	float fuel = 0.0f;
	int ammo = 0;
	float food = 0.0f;
	float water = 0.0f;
	float morale = MORALE_START;
	std::vector<Survivor> survivors;
	int zombies_killed = 0;
	int walls_breached = 0;
	bool game_over = false;
	uint64_t seed = 0;

	// Bumped when something visible changes, so the renderer can rebuild lazily.
	uint32_t structures_version = 0; // add/remove
	uint32_t walls_hp_version = 0; // damage
	// Wall tier changes in place (finished upgrades): the renderer rebuilds the wall geometry only
	// (no structure visuals, no friendly field / survivor paths, which structures_version would cost).
	uint32_t walls_tier_version = 0;
	uint32_t trees_version = 0;
	uint32_t power_version = 0;
	uint32_t survivors_version = 0; // arrivals, departures, deaths, job changes
	uint32_t flow_rebuilds = 0; // stats (tests/bench)

	// Damage through the normal path (destroyed at 0 HP: rubble, events, crew deaths). Also for tests.
	void damage_structure(int idx, float dmg);
	// For tests: force flow-field recompute now.
	void rebuild_flow();
	bool is_blocked(int cell) const;
	// Night horde zombies still waiting to be released (groups spawn over HORDE_RELEASE_SPREAD s).
	int pending_horde() const;
	// HP band (1..FLOW_HP_BANDS, 0 = dead) used for the flow-field cost of a structure.
	static int hp_band(float hp, float max_hp);

private:
	int add_structure(Kind k, CellPos c, int rotation);
	// Step 3a economy (game_economy.cpp)
	void reset_economy();
	void assign_jobs();
	void update_economy(float dt, float game_hours);
	void update_wind(float game_hours);
	void update_morale(float game_hours);
	void update_survivors(float dt);
	void economy_dawn();
	void survivor_leaves(size_t idx, const char *reason);
	void structure_lost_crew(int idx, bool destroyed);
	void clamp_to_caps();
	void add_materials_capped(int amount);
	float farmhouse_boost(const Structure &field) const;
	void pick_survivor_target(Survivor &sv, bool night);
	void remove_structure(int idx, bool destroyed);
	void place_command_post();
	// Step 3c (game_hq.cpp)
	void reset_hq();
	void update_hq(float game_hours);
	void update_supply(float dt);
	void deliver_supply();
	void start_supply_flight();
	void update_bodies(float dt);
	void drain_kills(); // horde.killed -> bodies
	void add_body(float x, float y, float yaw, uint32_t look);
	void find_supply_entry();
	Vec2 cp_center() const; // centre of the post / bunker footprint (metres)
	// Supply / troop flight pose from phase and t (shared flight model).
	static void flight_pose(SupplyFlight &f);
	// Step 3d (game_defence.cpp)
	void reset_defence();
	void update_troops(float dt);
	void start_troop_flight();
	void deliver_squad();
	void update_soldiers(float dt);
	void update_soldier(Squad &q, Soldier &so, size_t k, float dt, bool night);
	void layout_squad(Squad &q);
	void assign_soldier_beds(std::vector<int> &room);
	void soldier_target(Soldier &so, const Squad &q, float range, bool elevated);
	void soldier_bites(float dt);
	void soldiers_lost_with(int idx, bool destroyed);
	// Soldiers standing on a wall cell that is re-mounted in place (MG/CIWS put on it, a wall mount
	// demolished back to its wall): (squad slot, soldier slot) before, back on the cell after when it
	// is still a walkway.
	std::vector<std::pair<size_t, size_t>> soldiers_on_cell(int cell) const;
	void soldiers_back_on_cell(int cell, const std::vector<std::pair<size_t, size_t>> &who);
	void lose_soldier(Squad &q, size_t k);
	void defence_dawn();
	void update_ciws(Structure &s, int idx, float dt);
	bool turret_mode_allows(Structure &s, float range, float dt);
	void ciws_setup(Structure &s);
	// True when a hash query of this radius is cheaper than a linear scan over all slots (both give
	// the same answer; the hash only while it is valid).
	bool horde_query_cheaper(float radius) const;
	// Line of sight grid: per map cell 0 open, 1 solid, 2 tier 5 (see-through, -25 %); rebuilt
	// lazily when structures_version or walls_tier_version moved.
	const uint8_t *los_grid() const;
	void walk_agent(PathAgent &a, float speed, float dt, float &d);
	void add_kills(int n);
	// Noise per source kind (0 = silent); noise_sources() lists the non-zero ones.
	void noise_parts(float &gen, float &mg, float &wind, float &heli, float &build) const;
	void noise_parts_3d(float &rifles, float &ciws) const;
	void ensure_friendly();
	void rebuild_friendly();
	void find_door(const std::vector<float> &cost, std::vector<FlowGoal> &goals) const;
	int field_entry(const FlowField &f, int cell, int radius) const;
	int path_entry_radius(int cell) const;
	bool append_route(const FlowField &f, int s, int t, std::vector<int> &out);
	bool begin_path(PathAgent &a, int &sc, int &tc) const;
	void finish_path(PathAgent &a, int sc, int tc, int t) const;
	void plan_survivor_path(PathAgent &sv);
	// Step 3d soldier routing: the soldier field (gates closed) over the friendly window.
	void ensure_soldier_field();
	void plan_soldier_path(PathAgent &so);
	bool soldier_can_reach_base(int cell) const;
	bool walkway_reachable(int cell) const;
	Vec2 troop_landing(bool *on_helipad, bool *hover, float *yaw);
	bool find_landing_zone(bool base_only, Vec2 &at, float &yaw) const;
	void refresh_farm_boost();
	void update_power(float game_hours);
	void rebuild_power_nodes();
	void update_horde(float dt);
	void update_gates(float dt);
	void update_repair(float dt, float game_minutes);
	// Step 3b research (game_research.cpp)
	void reset_research();
	void update_research(float game_hours);
	void research_dawn();
	void finish_research(int node);
	void research_tent_lost(int idx);
	void add_points(float amount);
	int resolve_tier(int tier) const;
	void line_cells(CellPos from, CellPos to, std::vector<CellPos> &out) const;
	WallPreview upgrade_preview(const std::vector<CellPos> &cand, int tier, bool loop_discount = false) const;
	int order_upgrades(const WallPreview &p, bool loop_discount = false);
	void upgrade_removed(int idx);
	float mg_yaw_rate() const;
	bool zombie_near(float px, float py, float radius) const;
	void spawn_night_horde(int count);
	void release_horde_groups(float dt);
	void spawn_wanderer();
	bool find_spawn_point(float cx, float cy, float rmin, float rmax, Vec2 &out);
	bool find_spawn_point_in_arc(float cx, float cy, float angle, float half_width, float rmin, float rmax, Vec2 &out);
	void on_dusk();
	void on_dawn();
	void substep(float dt);
	bool attractor_near(float px, float py) const;
	void trigger_game_over(const char *key);

	Rng rng_;
	CellPos cp_cell_;
	int cp_idx_ = -1; // command post structure index
	// Step 3c
	CellPos hq_anchor_{ -1, -1 }, hq_post_cell_{ -1, -1 };
	float hq_hours_ = 0.0f;
	SupplyFlight supply_;
	int supply_day_ = 0; // day of the last 10:00 flight started
	int supply_signal_day_ = 0; // day supply_inbound was sent
	int supply_delivered_day_ = 0; // day the 10:00 delivery was handed in
	bool supply_signalled_ = false; // between 09:30 and the flight start
	Vec2 supply_entry_;
	mutable uint32_t landing_version_ = ~0u; // structures_version the cached landing was found for
	mutable Vec2 landing_cache_;
	mutable bool landing_pad_ = false, landing_crate_ = false;
	mutable float landing_yaw_ = 0.0f;
	std::vector<Body> bodies_;
	std::vector<Decal> decals_;
	size_t body_head_ = 0, decal_head_ = 0;
	uint32_t body_seq_ = 0;
	int bodies_active_ = 0, decals_active_ = 0; // slots with active == true
	bool flow_dirty_ = true;
	bool flow_hp_dirty_ = false;
	float flow_hp_timer_ = 0.0f;
	bool power_dirty_ = true;
	bool gate_auto_ = true;
	bool auto_repair_ = true;
	int repairing_ = 0;
	float repair_scan_timer_ = 0.0f;
	std::vector<CellPos> repair_targets_; // picked every REPAIR_SCAN_INTERVAL s
	std::vector<std::pair<float, CellPos>> repair_cands_; // scratch for the repair scan (reused)
	mutable std::vector<uint8_t> section_seen_; // scratch for preview_upgrade_section (all 0 between calls)
	mutable std::vector<CellPos> loop_stack_, loop_visited_, loop_run_; // scratch for preview_upgrade_loop
	float construction_ = 0.0f; // activity 0..1
	float power_produced_ = 0.0f;
	float power_demand_ = 0.0f;
	float power_wind_kw_ = 0.0f; // connected windmill output this step
	bool out_of_ammo_sent_ = false;
	bool out_of_fuel_sent_ = false;
	float gate_scan_timer_ = 0.0f;
	std::vector<float> wanderer_times_; // clock minutes at which a day wanderer appears
	std::vector<Vec2> attractors_; // rebuilt each substep
	std::vector<float> prev_x_, prev_y_;
	// Flow-field inputs, kept between rebuilds (no reallocation).
	std::vector<float> flow_cost_;
	std::vector<uint8_t> flow_diag_;
	std::vector<FlowGoal> flow_goals_;
	struct HordeGroup {
		Vec2 centre;
		int count = 0;
		float delay = 0.0f; // seconds until release
	};
	std::vector<HordeGroup> horde_groups_;

	// Step 3a economy
	Rng econ_rng_; // separate stream, so economy rolls do not shift horde spawns
	JobCat priority_[JOB_CATS] = { JobCat::Defence, JobCat::Water, JobCat::Food, JobCat::Research, JobCat::Repair };
	// Step 3b research
	bool research_done_[RESEARCH_COUNT] = {};
	bool research_paid_[RESEARCH_COUNT] = {};
	float research_hours_[RESEARCH_COUNT] = {}; // research-hours done
	std::vector<int> research_queue_; // node indices, incl. the active ones
	bool research_waiting_rp_ = false;
	std::vector<int> upgrade_queue_; // wall structure indices, order of ordering
	std::vector<CellPos> upgrade_targets_; // picked with the repair targets
	bool crew_for_upgrades_ = false; // crew slots exist for the upgrade queue (auto repair off)
	bool jobs_dirty_ = true;
	int next_survivor_id_ = 1;
	std::vector<MoraleReason> morale_reasons_;
	float grief_ = 0.0f; // morale penalty from deaths (negative, recovers)
	float breach_penalty_ = 0.0f; // morale penalty from night breaches (negative, recovers)
	std::vector<int> death_days_; // day of each death, for the arrival chance
	float food_rate_ = 0.0f, water_rate_ = 0.0f;
	float food_short_h_ = 0.0f, water_short_h_ = 0.0f;
	bool food_short_sent_ = false, water_short_sent_ = false;
	float wind_ = 0.5f, wind_dir_ = 0.0f, wind_time_h_ = 0.0f;
	bool quiet_nights_ = false;
	float gen_threshold_ = GEN_THRESHOLD_DEFAULT;
	float battery_kwh_ = 0.0f, battery_cap_ = 0.0f;
	int generators_running_ = 0;
	float wind_kw_ = 0.0f, generator_kw_ = 0.0f, battery_kw_ = 0.0f;
	int last_breaches_ = 0;
	bool base_powered_ = false;
	// Scratch kept between calls (no per-step allocation).
	struct PowerGrid {
		float demand = 0.0f, wind = 0.0f, e = 0.0f, cap = 0.0f;
		int gens = 0, batteries = 0;
		bool use_gen = false;
		bool was_running = false; // a generator on this grid ran last step
		float left = 0.0f; // kW still to hand out this step
		float battery_kw = 0.0f; // kW the batteries can give this step
		float used = 0.0f;
		bool running = false;
	};
	std::vector<PowerGrid> grids_;
	struct JobSlot {
		JobCat cat;
		int s; // structure index, -1 for the repair crew
	};
	std::vector<JobSlot> slots_;
	std::vector<int> job_structs_; // structures of one category, nearest the command post first
	std::vector<uint8_t> slot_taken_, sv_placed_;
	// Farmhouse boost per structure index (fields), recomputed when structures change.
	std::vector<float> farm_boost_;
	uint32_t farm_boost_version_ = ~0u;
	// Friendly (survivor) distance field over a window of the map.
	FlowField friendly_;
	int friendly_x0_ = 0, friendly_y0_ = 0;
	uint32_t friendly_version_ = ~0u; // structures_version it was built for
	uint32_t friendly_seq_ = 0; // bumped per rebuild (survivor paths compare against it)
	bool friendly_ok_ = false; // a door cell was found
	std::vector<float> friendly_cost_;
	std::vector<uint8_t> friendly_diag_;
	std::vector<FlowGoal> friendly_goals_;
	int friendly_window_w_ = 0, friendly_window_h_ = 0;
	// Step 3d soldier field: friendly window, gates impassable (see ensure_soldier_field).
	FlowField soldier_;
	uint32_t soldier_seq_ = ~0u; // friendly_seq_ it was built for
	bool soldier_ok_ = false; // a door cell was found
	bool soldier_open_ = false; // reaches the window edge: no closed ring round the base
	std::vector<float> soldier_cost_;
	std::vector<uint8_t> soldier_diag_;
	std::vector<FlowGoal> soldier_goals_;
	std::vector<int32_t> chain_; // path planning scratch
	std::vector<uint32_t> chain_mark_;
	std::vector<int32_t> chain_pos_;
	uint32_t chain_stamp_ = 0;
	// Step 3d defence
	Rng defence_rng_; // own stream: soldier hits and names do not shift horde spawns or MG rolls
	std::vector<int> req_queue_; // requisition kinds (SquadKind) not yet delivered, head = in the air
	SupplyFlight troop_;
	int troop_kind_ = -1;
	std::vector<Squad> squads_;
	int next_squad_id_ = 1;
	int squad_numbers_[2] = { 0, 0 };
	std::vector<uint8_t> zombie_hold_; // walkers biting a soldier (they stand still next substep)
	std::vector<int32_t> query_scratch_;
	struct LosCandidate {
		float d2;
		int32_t j;
		bool att;
	};
	std::vector<LosCandidate> los_cands_; // soldier_target scratch (ground soldiers)
	mutable std::vector<uint8_t> los_grid_;
	mutable uint32_t los_ver_ = ~0u, los_tier_ver_ = ~0u;
	std::vector<int> bed_room_; // assign_jobs scratch: beds left per structure
};
std::string person_name(Rng &rng);

} // namespace dp
