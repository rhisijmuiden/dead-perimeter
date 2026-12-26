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
#include "smoke.h"
#include "terrain.h"
#include "turret.h"
#include "types.h"

namespace dp {

// ---------------------------------------------------------------- smoke in the simulation
// game_smoke.cpp / smoke.h (docs/ARCHITECTURE.md "Smoke in the simulation"). Clouds match the FX smoke
// banks (radius = FX bank radius, life = 22 + 2.5 x radius s); density = optical depth through the
// centre (SMOKE_BLOCK 1.0 blocks a new target / hides a walker; thinner costs hit chance).
struct SmokeSpec {
	float r, density, life;
};
constexpr SmokeSpec SMOKE_MORTAR{ 3.0f, 0.35f, 12.0f }; // 81 mm: a little, thin
constexpr SmokeSpec SMOKE_105{ 5.0f, 0.9f, 34.5f }; // gunship 105 mm
constexpr SmokeSpec SMOKE_155{ 6.0f, 1.1f, 37.0f }; // howitzer
constexpr SmokeSpec SMOKE_BOMB{ 6.0f, 1.1f, 37.0f }; // scout helicopter bomb
constexpr SmokeSpec SMOKE_HEAVY_BOMB{ 9.0f, 1.4f, 44.5f }; // jet heavy bomb
constexpr SmokeSpec SMOKE_FAE{ 16.0f, 1.6f, 62.0f }; // fuel-air bomb
constexpr float SMOKE_COLLAPSE_DENSITY = 0.6f, SMOKE_COLLAPSE_LIFE = 30.0f; // r = half footprint + 3 m
// Burning structures (below 30 % HP, as the FX): k = 0 just caught .. 1 nearly gone.
constexpr float SMOKE_FIRE_R = 2.5f, SMOKE_FIRE_R_PER_CELL = 1.0f, SMOKE_FIRE_DENSITY = 0.25f, SMOKE_FIRE_DENSITY_K = 0.15f; // small fire
constexpr float SMOKE_COLUMN_R = 3.0f, SMOKE_COLUMN_R_PER_CELL = 1.5f; // column (2+ cells wide, k > 0.3)
constexpr float SMOKE_COLUMN_DENSITY = 0.7f, SMOKE_COLUMN_DENSITY_K = 0.5f; // up to 1.2 near burnt down
constexpr float SMOKE_PLUME_R_MULT = 1.4f, SMOKE_PLUME_DENSITY_MULT = 0.6f; // second cloud, further downwind
// Wreck fires (destroyed structures with a fire, destroyed vehicles): rooted, life = the FX burn time.
constexpr float SMOKE_WRECK_DENSITY = 0.9f, SMOKE_WRECK_SMALL_DENSITY = 0.3f;
constexpr float SMOKE_VEH_WRECK_DENSITY = 0.6f, SMOKE_VEH_WRECK_HEAVY_DENSITY = 0.8f, SMOKE_VEH_WRECK_LIFE = 60.0f;

// Prototype numbers (docs/ARCHITECTURE.md "Gameplay rules").
constexpr int START_MATERIALS = 1000; // balance pass 1 (playtest 2026-12-15): was 600
constexpr float START_FUEL = 400.0f;
constexpr int START_AMMO = 3000;
constexpr float ZOMBIE_SHAMBLE = 1.1f;
constexpr float ZOMBIE_JOG = 2.4f;
constexpr float ZOMBIE_JOG_RADIUS = 25.0f;
constexpr float ATTRACT_CELL = 4.0f; // attractor coverage grid (step 3e, see Game::attractor_near)
constexpr float ZOMBIE_ATTACK_DPS = 1.5f; // per zombie, vs walls/gates/structures
// Balance pass 7 (power): 30 kW, was 20. A growing base passed one 20 kW generator's night load by
// day 3 (six MG nest lights, searchlights, radar, pump, gates); 30 kW carries it and burns less fuel
// overall (fewer hours with a second generator running). Fuel per running generator stays 4 L/h.
constexpr float GENERATOR_KW = 30.0f;
constexpr float GENERATOR_L_PER_HOUR = 4.0f;
constexpr float SEARCHLIGHT_KW = 2.0f;
// Power-grid pass: stand-alone searchlight (wall cell or light tower). At night, powered and not in
// hold, it lights a pool SEARCHLIGHT_REACH ahead that sweeps +-SEARCHLIGHT_SWEEP rad round its facing.
// The pool is seen (fog of war), soldiers hit walkers in it x SEARCHLIGHT_SOLDIER_MULT, and it draws
// the dead to it (light attracts: aim it at a killing ground). Horde alert: on only while at least
// HORDE_ALERT_COUNT walkers are within SEARCHLIGHT_ALERT_R of the lamp.
constexpr float SEARCHLIGHT_REACH = 26.0f, SEARCHLIGHT_POOL_R = 11.0f;
constexpr float SEARCHLIGHT_SWEEP = 0.5f, SEARCHLIGHT_SWEEP_S = 16.0f; // divides 1440 min: no jump at midnight
constexpr float SEARCHLIGHT_SOLDIER_MULT = 1.5f;
constexpr float SEARCHLIGHT_ALERT_R = 50.0f;
constexpr float GATE_MOTOR_KW = 1.0f;
// Balance pass 7: a grid that cannot feed every consumer serves defences first (is_defence_consumer),
// then the economy, each in structure order. The "power short" alert waits until a consumer has gone
// unfed for POWER_SHORT_DELAY_H game hours in a row (no alert for a one-step blip) and fires at most
// once per day and once per night.
constexpr float POWER_SHORT_DELAY_H = 0.1f;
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
constexpr int BASE_MATERIALS_CAP = 1500; // balance pass 1: was 600
constexpr int BASE_AMMO_CAP = 6000; // balance pass 4: was 4000
constexpr float BASE_FUEL_CAP = 800.0f; // balance pass 6: was 400 (a gunship sortie + a night of generators)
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
// Balance pass 8 (water): electric water pumps stop (no water, no power draw) once the water store is
// full, and start again when it drops below WATER_PUMP_RESTART of the cap (hand pumps are people, not
// machines: they keep carrying).
constexpr float WATER_PUMP_RESTART = 0.9f;
constexpr float FIELD_TRAMPLE_DPS = 0.5f; // HP/s per walker standing in a field
// Housing.
constexpr int TENT_HOUSING = 4;
constexpr int COMMAND_POST_HOUSING = 8; // the command post sleeps the first 8 (balance pass 2: was 4, the start crew of 6 had no room)
constexpr int SLEEP_OUTSIDE_MAX = 2; // balance pass 2: arrivals need a real bed; kept for older callers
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
// Building levels (power-grid pass): some buildings are upgraded in place from the selection panel,
// one level at a time, paid in materials; every level needs its own research node.
// Windmill: 0 windmill, 1 large windmill, 2 wind turbine. Bigger rotors give far more power for a
// little more noise, so a CIWS (8 kW) no longer needs a whole wind park.
constexpr int BUILDING_LEVEL_MAX = 2;
constexpr float WINDMILL_LEVEL_KW[BUILDING_LEVEL_MAX + 1] = { WINDMILL_KW, 24.0f, 56.0f }; // x wind^1.5
constexpr float WINDMILL_LEVEL_NOISE[BUILDING_LEVEL_MAX + 1] = { NOISE_WINDMILL, 3.0f, 4.0f };
constexpr float WINDMILL_LEVEL_HP[BUILDING_LEVEL_MAX + 1] = { 120.0f, 200.0f, 320.0f };
constexpr int WINDMILL_LEVEL_COST[BUILDING_LEVEL_MAX + 1] = { 0, 90, 180 }; // materials for reaching the level
// Pole: 0 pole (12 m), 1 power pylon (24 m), 2 HV pylon (48 m between carriers, feeds consumers
// within 24 m). Two carriers link within the longer of their reaches, so one pylon picks up the
// small poles round it. Fewer poles for the same grid.
constexpr float POLE_LEVEL_REACH[BUILDING_LEVEL_MAX + 1] = { 12.0f, 24.0f, 48.0f };
constexpr float POLE_LEVEL_FEED[BUILDING_LEVEL_MAX + 1] = { 12.0f, 24.0f, 24.0f };
constexpr float POLE_LEVEL_HP[BUILDING_LEVEL_MAX + 1] = { 40.0f, 90.0f, 200.0f };
constexpr int POLE_LEVEL_COST[BUILDING_LEVEL_MAX + 1] = { 0, 20, 50 };
// Radar tower: 0 radar, 1 heavy radar, 2 phased-array radar. Range x1 / x1.5 / x2.2 (on top of
// radar_range research: 150/225 m -> up to 495 m), faster sweep (re-reports sooner), more power.
constexpr float RADAR_LEVEL_RANGE[BUILDING_LEVEL_MAX + 1] = { 1.0f, 1.5f, 2.2f };
constexpr float RADAR_LEVEL_SWEEP_S[BUILDING_LEVEL_MAX + 1] = { 4.0f, 3.0f, 2.0f };
constexpr float RADAR_LEVEL_KW[BUILDING_LEVEL_MAX + 1] = { 4.0f, 8.0f, 12.0f };
constexpr float RADAR_LEVEL_HP[BUILDING_LEVEL_MAX + 1] = { 200.0f, 320.0f, 450.0f };
constexpr int RADAR_LEVEL_COST[BUILDING_LEVEL_MAX + 1] = { 0, 150, 300 };
// Tent: 0 tent (4 beds), 1 large tent (8), 2 prefab hut (12) on the same 2x2 footprint.
constexpr int TENT_LEVEL_BEDS[BUILDING_LEVEL_MAX + 1] = { 4, 8, 12 };
constexpr float TENT_LEVEL_HP[BUILDING_LEVEL_MAX + 1] = { 80.0f, 140.0f, 300.0f };
constexpr int TENT_LEVEL_COST[BUILDING_LEVEL_MAX + 1] = { 0, 40, 90 };
inline int tent_beds(int level) { return TENT_LEVEL_BEDS[level < 0 ? 0 : (level > BUILDING_LEVEL_MAX ? BUILDING_LEVEL_MAX : level)]; }

// ---------------------------------------------------------------- step 3b research + wall tiers
// Numbers from docs/ARCHITECTURE.md "Step 3b contract: research tree + wall tiers" (first pass).
constexpr float START_RP = 20.0f, START_CP = 20.0f;
constexpr float POINTS_DAWN_BASE = 10.0f; // + POINTS_DAWN_PER_NIGHT x night number, each dawn
constexpr float POINTS_DAWN_PER_NIGHT = 5.0f;
constexpr float POINTS_NO_BREACH = 5.0f; // extra at dawn when no wall cell was breached that night
constexpr float POINTS_PER_KILL = 0.2f;
constexpr float UNLIMITED_POINTS = 99999.0f; // test option: RP and CP are topped up to this every substep
constexpr int UNLIMITED_MATERIALS = 99999; // same test option: materials topped up, storage cap ignored
// Creative mode (game_creative.cpp).
constexpr int CREATIVE_BEDS = 1000; // field beds on top of the housing: nobody waits for a tent
constexpr int CREATIVE_PEOPLE_MAX = 400; // survivors that turn up to fill open jobs
constexpr int CREATIVE_HORDE_MAX = 5000; // walkers on the map and on their way, all together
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
// Gate tiers (Reinder 2026-12-20): gates take the tier of the wall they are set in and upgrade in
// place like walls. HP scales with the wall tier HP; an upgrade costs GATE_UPGRADE_MULT x the wall
// cost difference per gate cell.
constexpr int GATE_UPGRADE_MULT = 2;
constexpr float IRRIGATION_BONUS = 0.25f; // fields +25 % food (adds to the farmhouse boost)
constexpr float LARGE_STORAGE_MULT = 1.5f; // warehouse capacities +50 %
// Wall tiers (index = tier, 0 unused).
constexpr int WALL_TIERS = 7;
constexpr float WALL_TIER_HP[WALL_TIERS + 1] = { 0.0f, 100.0f, 180.0f, 260.0f, 420.0f, 600.0f, 900.0f, 1400.0f };
constexpr int WALL_TIER_COST[WALL_TIERS + 1] = { 0, 5, 8, 12, 20, 26, 40, 60 };
// Share of the dead's damage a wall of each tier takes (Reinder 2026-12-20: a tier-7 reinforced
// concrete wall is practically unbreakable, so the dead go round looking for gates and weaker
// walls). Gates are not covered: at any tier a gate stays the weak point of its wall. The
// flow field prices a wall cell at HP / share, so the dead detour long before they dig in.
constexpr float WALL_TIER_DEAD_DMG[WALL_TIERS + 1] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.1f };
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
constexpr int HQ_BUNKER_HOUSING = 12; // balance pass 2: was 8 (the post now sleeps 8)
constexpr int HQ_RESEARCH_SLOTS = 4; // researchers in the bunker (category research)
// Barracks (houses 8; lights draw 2 kW at night).
constexpr int BARRACKS_HOUSING = 8;
constexpr float BARRACKS_KW = 2.0f;
// Supply deliveries from High Command: touchdown each day at 10:00.
constexpr float SUPPLY_TOUCHDOWN_MIN = 10.0f * 60.0f; // clock minutes
constexpr float SUPPLY_SIGNAL_MIN = 9.5f * 60.0f; // supply_inbound at 09:30
constexpr float SUPPLY_LEG_S = 20.0f; // inbound, on the ground, outbound: game seconds each (x1 = real)
constexpr float SUPPLY_FOOD_PER_SURVIVOR = 1.5f;
constexpr int SUPPLY_AMMO = 600; // day 1; balance pass 4: + SUPPLY_AMMO_PER_DAY each day after
constexpr int SUPPLY_AMMO_PER_DAY = 150; // the horde grows each night, so does the 10:00 drop
constexpr int SUPPLY_AMMO_MAX = 2400;
constexpr float SUPPLY_FUEL = 60.0f; // day 1; balance pass 6: was a flat 40, + SUPPLY_FUEL_PER_DAY each day after
constexpr float SUPPLY_FUEL_PER_DAY = 20.0f;
constexpr float SUPPLY_FUEL_MAX = 300.0f;
constexpr float NOISE_HELICOPTER = 40.0f;
constexpr int SUPPLY_ZONE_RANGE = 20; // landing zone: nearest free 3x3 within this many cells of the post
constexpr int SUPPLY_ZONE_CLEAR = 3; // no structure within this many cells of the landing centre (rotor disc, nose)
constexpr int SUPPLY_ZONE_TAIL = 5; // and none within this many cells along the tail (boom + tail rotor reach ~9 m back)
constexpr int SUPPLY_ZONE_OPEN = 2; // open ground (no trees, water, houses) within this many cells
constexpr float SUPPLY_CRUISE_ALT = 45.0f; // metres above the landing point at the map edge (renderer)

// Balance pass 1 (playtest 2026-12-15): steady materials income. High Command's supply line delivers
// materials all the time (day and night), faster as the command rating rises; supply depots add their
// own share. Rates are per minute of game time at x1 (= real minutes at normal speed).
constexpr float SUPPLY_LINE_PER_MIN = 60.0f;
constexpr float RATING_PER_LEVEL_PER_MIN = 10.0f; // + this per command rating level
constexpr int RATING_MAX = 20;
constexpr int RATING_KILLS_PER_LEVEL = 250; // every this many kills: rating +1 (also +1 per night held, +1 without breach)
constexpr float DEPOT_PER_MIN = 20.0f; // per supply depot
constexpr int DEPOT_MAX = 3;
constexpr int DEPOT_COST = 100;
// Balance pass 4 (playtest 2026-12-16: "ammo is gone by night 5"): ammo also comes in steadily along the
// supply line, faster with the command rating, plus a share per supply depot.
constexpr float AMMO_LINE_PER_MIN = 40.0f;
constexpr float AMMO_PER_RATING_PER_MIN = 8.0f;
constexpr float AMMO_DEPOT_PER_MIN = 15.0f;
// Balance pass 6 (playtest 2026-12-22: "no fuel for the air wing"): fuel also comes in steadily along
// the supply line (litres per minute at x1), faster with the command rating, plus a share per supply
// depot. While the stock is empty the line holds back until FUEL_RESTART_L is in, so dry generators
// restart for a while instead of flickering on every litre.
constexpr float FUEL_LINE_PER_MIN = 3.0f;
constexpr float FUEL_PER_RATING_PER_MIN = 0.5f;
constexpr float FUEL_DEPOT_PER_MIN = 2.0f;
constexpr float FUEL_RESTART_L = 10.0f;
// Balance pass 2 (playtest 2026-12-15): steady survivor flow. Each dawn (and at the start) the day's
// arrivals are scheduled between ARRIVAL_FROM_MIN and ARRIVAL_TO_MIN: SURVIVORS_PER_DAY + rating x
// SURVIVORS_PER_RATING + radio masts x SURVIVORS_PER_RADIO, then -1 per death in the last 3 days and
// halved while food runs out within a day (whole part sure, the fraction a chance). Without a free bed
// (free_beds(): beds held for ordered soldiers count as taken) an arrival is turned away (event, so the player knows why).
constexpr float SURVIVORS_PER_DAY = 3.0f;
constexpr float SURVIVORS_PER_RATING = 0.25f;
constexpr float SURVIVORS_PER_RADIO = 2.0f;
constexpr float SURVIVORS_PER_DAY_MAX = 12.0f;
constexpr float ARRIVAL_FROM_MIN = 7.0f * 60.0f, ARRIVAL_TO_MIN = 19.0f * 60.0f;
constexpr int RADIO_MAX = 2;
constexpr int RADIO_COST = 80;
constexpr float RADIO_KW = 1.0f;
constexpr float NOISE_RADIO = 6.0f; // loudspeaker loop + beacon: survivors find the gate, so do the dead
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
constexpr int STAIRS_COST = 15; // wall stairs (Reinder 2026-12-20), materials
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
constexpr float WALL_SPONSON_OUT = 1.3f; // metres from the wall cell centre to a wall gun's pivot
constexpr float CIWS_WALL_HALF_ARC = 120.0f * DEG; // 240 degrees on a wall, centred outward
constexpr int CIWS_MIN_WALL_TIER = 6;
constexpr int CIWS_TRACER_EVERY = 5;
constexpr float NOISE_CIWS = 45.0f;
// Turret modes (CIWS and automatic turrets).
constexpr int HORDE_ALERT_COUNT = 15; // horde_alert: fires only with at least this many walkers in range
constexpr float LAST_LINE_HP = 0.5f; // last_line: only when a wall cell in range is below 50 % HP
constexpr float MODE_CHECK_S = 0.5f;

// ---------------------------------------------------------------- step 3e detection
// Numbers from docs/ARCHITECTURE.md "Step 3e contract: detection" (first pass, tunable).
// Fog of war (the dead only): a visibility grid of VIS_CELL m cells, rebuilt every VIS_REBUILD_S.
constexpr float VIS_CELL = 4.0f;
constexpr float VIS_REBUILD_S = 0.25f;
constexpr float VIS_STRUCT_DAY = 20.0f, VIS_STRUCT_NIGHT = 12.0f; // every own structure
constexpr float VIS_TURRET_DAY = 45.0f, VIS_TURRET_NIGHT = 30.0f; // MG tower, CIWS (lit searchlight: day radius)
constexpr float VIS_SOLDIER_DAY = 30.0f, VIS_SOLDIER_NIGHT = 18.0f;
constexpr float VIS_ELEVATED_MULT = 1.15f; // soldier on a walkway / tower
constexpr float VIS_SURVIVOR_DAY = 10.0f, VIS_SURVIVOR_NIGHT = 6.0f; // survivors outside
constexpr float SENSOR_RANGE = 18.0f; // motion sensor disc, day and night
constexpr float DRONE_VIS = 35.0f; // drone camera, day and night (not through dense smoke: game_smoke.cpp)
constexpr float AEROSTAT_VIS_DAY = 90.0f, AEROSTAT_VIS_NIGHT = 60.0f;
constexpr float MINE_LIGHT_R = 6.0f, MINE_LIGHT_S = 3.0f; // a blast lights its surroundings this long
// Contacts (blips).
constexpr float CONTACT_CLUSTER_M = 12.0f; // walkers in the same / adjacent 12 m bins form one group
constexpr float CONTACT_LIFE = 30.0f, CONTACT_RADAR_LIFE = 60.0f;
constexpr float CONTACT_MERGE_M = 15.0f; // a new contact of the same source this close refreshes the old one
constexpr float CONTACT_SCAN_S = 1.0f; // groups re-clustered this often (last_seen tracking)
// A seen group gone from vision leaves last_seen only if unseen walkers are within this of it (a
// group wiped out in view leaves nothing).
constexpr float CONTACT_GONE_M = 30.0f;
constexpr int CONTACT_MAX = 64;
// Ring radius of a contact (renderer and HUD): clamp(4 + sqrt(count) * 1.6, 5, 22) m. Groups whose rings
// overlap (centres closer than r1 + r2) are merged into one contact, as long as every member group's
// centre stays within CONTACT_RING_MAX of the merged centroid (a siege ring does not collapse into one
// blob at the base centre).
constexpr float CONTACT_RING_MIN = 5.0f, CONTACT_RING_MAX = 22.0f;
// Stale contacts (not last_seen): a contact whose spot is observed (in vision or in a powered sensor's
// disc, at least CONTACT_STALE_GRACE_S old; for radar contacts also the dish passing its bearing) with no
// walker group within CONTACT_GONE_M is dropped.
constexpr float CONTACT_STALE_GRACE_S = 2.0f;
// Motion sensor.
constexpr float SENSOR_KW = 0.2f;
constexpr float SENSOR_COOLDOWN = 30.0f;
// Drone station and drone.
constexpr float DRONE_STATION_KW = 2.0f; // while charging
constexpr float DRONE_SPEED = 18.0f, DRONE_ALT = 35.0f, DRONE_CLIMB = 8.0f; // m/s, m, m/s
constexpr float DRONE_ENDURANCE_S = 240.0f, DRONE_RECHARGE_S = 60.0f;
constexpr float DRONE_HOVER_S = 20.0f;
constexpr float DRONE_MIN_CHARGE = 0.3f; // ERR_NOT_CHARGED below
constexpr float DRONE_RESERVE_S = 3.0f; // turns home with this much flight time to spare
constexpr float NOISE_DRONE = 2.0f; // per flying drone
constexpr float DRONE_LURE_RADIUS = 15.0f, DRONE_LURE_SPEED = 0.3f; // walkers under a drone drift toward it
constexpr float DRONE_ALERT_LIFE = 90.0f; // unhandled sensor / mine alerts wait this long for a drone
// A new alert within CONTACT_MERGE_M of a spot a drone is flying to / hovering over, or reported on
// less than this long ago, is already handled (no second drone, no endless re-checks).
constexpr float DRONE_HANDLED_S = 30.0f;
// Radar tower.
constexpr float RADAR_KW = 4.0f;
constexpr float RADAR_SWEEP_S = 4.0f;
constexpr float RADAR_RANGE = 150.0f, RADAR_RANGE_MULT = 1.5f; // radar_range research: x1.5
constexpr int RADAR_MAX = 2;
// Minefields.
constexpr int MINE_COST = 4; // materials per mine cell
constexpr int MINE_RECT_MAX = 12; // cells per side of one place / rearm / clear rectangle
constexpr float MINE_DEAD_RADIUS = 6.0f; // refused within this many metres of a walker
constexpr float MINE_KILL_R = 3.0f, MINE_HURT_R = 6.0f, MINE_HURT_DMG = 60.0f;
constexpr float MINE_STRUCT_R = 3.0f, MINE_STRUCT_DMG = 80.0f;
constexpr float NOISE_MINE = 35.0f, MINE_NOISE_S = 3.0f; // burst, decays over MINE_NOISE_S
constexpr float MINE_LURE_S = 5.0f; // a blast attracts (jog) this long
constexpr float MINE_ALERT_MERGE_S = 10.0f, MINE_ALERT_MERGE_M = 15.0f;
// Recon aerostat (requisition).
constexpr int REQ_AEROSTAT_COST = 120;
constexpr float AEROSTAT_INFLATE_S = 10.0f, AEROSTAT_ALT = 120.0f, AEROSTAT_CLIMB = 4.0f; // s, m, m/s
constexpr float AEROSTAT_SPEED = 3.0f;
constexpr float AEROSTAT_YAW_RATE = 10.0f * DEG;
// Roaming horde.
constexpr int ROAM_FIRST_DAY = 2;
constexpr float ROAM_FROM_MIN = 9.0f * 60.0f, ROAM_TO_MIN = 15.0f * 60.0f;
constexpr int ROAM_BASE = 30, ROAM_PER_DAY = 15, ROAM_MAX = 200;
constexpr float ROAM_SPEED = 0.5f;
constexpr float ROAM_JOIN_RADIUS = 160.0f; // joins the siege at dusk when this close to the base
constexpr int ROAM_WAYPOINTS = 5;
constexpr float ROAM_ARRIVE_M = 15.0f; // group centre this close to its waypoint: next one
constexpr float ROAM_SPREAD_M = 8.0f; // each walker aims at its own point this far around the waypoint
// Roaming groups alive at once (ordinary roaming hordes and air support lure groups; Horde::roam holds
// slot + 1 in a uint8_t). A lure never releases a roaming group: with no free slot it pulls nobody.
constexpr int ROAM_SLOTS = 16;
static_assert(ROAM_SLOTS < 255, "Horde::roam is slot + 1 in a uint8_t");

// ---------------------------------------------------------------- air support (scout heli payloads)
// docs/ARCHITECTURE.md "Air support: decoy drop and bomb run". Called in from High Command for CP once
// `heli_payload` is researched; the scout helicopter flies in from the nearest map edge, drops, flies out.
constexpr int AIR_LURE_CP = 30; // lure_drop: one siren decoy
constexpr int AIR_BOMB_CP = 50; // bomb_run: two bombs
constexpr float AIR_COOLDOWN_S = 60.0f; // after the scout lands back (one flight at a time)
constexpr float SCOUT_SPEED = 45.0f; // m/s average along each leg
constexpr float SCOUT_OVER_S = 2.0f; // over the target: drops and turns for home
// Decoy (siren beacon): pulls every walker within DECOY_PULL_M into a lure group that jogs to it and
// stands around it until it goes quiet; then the group roams on (fresh waypoints away from the base).
constexpr float DECOY_S = 180.0f;
constexpr float DECOY_PULL_M = 160.0f;
constexpr float DECOY_SPREAD_M = 12.0f; // each lured walker stands at its own point this far around it
constexpr float LURE_SCAN_S = 2.0f; // walkers that come within the pull radius later join this often
// Bombs: two blasts BOMB_SPACING_M apart along the flight line, BOMB_GAP_S apart. Killed within
// BOMB_KILL_R, BOMB_HURT_DMG falling off linearly to 0 at BOMB_HURT_R; structures within BOMB_STRUCT_R
// take BOMB_STRUCT_DMG. The blast site then holds the survivors around it for BOMB_LURE_S (a short
// lure group, BOMB_PULL_M), so they stay out there instead of jogging on to the base.
constexpr float BOMB_SPACING_M = 6.0f, BOMB_GAP_S = 1.0f;
constexpr float BOMB_KILL_R = 10.0f, BOMB_HURT_R = 18.0f, BOMB_HURT_DMG = 90.0f;
constexpr float BOMB_STRUCT_R = 8.0f, BOMB_STRUCT_DMG = 150.0f;
constexpr float BOMB_LURE_S = 60.0f, BOMB_PULL_M = 40.0f;
constexpr float BOMB_MIN_BASE_M = 60.0f; // bomb_run refused this close to the command post (ERR_TOO_CLOSE_TO_BASE)
// lure_drop refused this close (ERR_DECOY_TOO_CLOSE): a decoy at the wall would park the dead there unharmed.
constexpr float DECOY_MIN_BASE_M = 80.0f;
// The siege is never pulled off: walkers attacking a structure or within LURE_SIEGE_M of the base
// (cp_center) never join a lure group (decoy or bomb site). A lure that goes quiet at night hands its
// group back to the flow field (they besiege the base again).
constexpr float LURE_SIEGE_M = 60.0f;

// ---------------------------------------------------------------- artillery (fire missions)
// docs/ARCHITECTURE.md "Artillery: mortar pit and howitzer". Crewed guns fire HE rounds on a spotted
// point; the shells never hurt anything of ours (friendly fire is for heavy artillery, later).
constexpr int MORTAR_COST = 120, HOWITZER_COST = 350;
constexpr float MORTAR_HP = 220.0f, HOWITZER_HP = 400.0f;
constexpr float MORTAR_MIN_M = 30.0f, MORTAR_MAX_M = 300.0f;
constexpr float HOWITZER_MIN_M = 100.0f, HOWITZER_MAX_M = 1100.0f;
constexpr float MORTAR_RELOAD_S[3] = { 6.0f, 4.0f, 4.0f }; // by crew 1 / 2 / 3+
constexpr float HOWITZER_RELOAD_S[3] = { 18.0f, 13.0f, 10.0f };
constexpr int MORTAR_AMMO = 2, HOWITZER_AMMO = 6; // per round
constexpr float MORTAR_TURN = 120.0f * DEG, HOWITZER_TURN = 30.0f * DEG; // rad/s
constexpr float ARTY_AIM_TOL = 3.0f * DEG; // fires when this close to the bearing
// Flight time: base + d / speed. Scatter: impact uniform in a disc of base + frac * d.
constexpr float MORTAR_FLIGHT_S = 3.0f, MORTAR_FLIGHT_MS = 100.0f, HOWITZER_FLIGHT_S = 5.0f, HOWITZER_FLIGHT_MS = 250.0f;
constexpr float MORTAR_SCATTER_M = 2.0f, MORTAR_SCATTER_F = 0.03f, HOWITZER_SCATTER_M = 3.0f, HOWITZER_SCATTER_F = 0.02f;
constexpr float MORTAR_KILL_R = 4.0f, MORTAR_HURT_R = 9.0f, MORTAR_HURT_DMG = 90.0f;
constexpr float HOWITZER_KILL_R = 8.0f, HOWITZER_HURT_R = 18.0f, HOWITZER_HURT_DMG = 120.0f;
constexpr int ARTY_MAX_ROUNDS = 12; // per gun per mission
constexpr float ARTY_SPOT_MARGIN_M = 10.0f; // a target this far outside a contact ring still counts as spotted
// Illumination: one parachute flare per order (mortar / howitzer), night only, no spotter needed. While it
// burns its light is seen (fog of war), soldiers and MGs without a searchlight of their own hit better in
// it, and FLARE_PULL_SHARE of the walkers within the pull radius walk to it (the siege is never pulled off).
constexpr float MORTAR_FLARE_R = 40.0f, MORTAR_FLARE_S = 45.0f, MORTAR_FLARE_PULL_M = 60.0f;
constexpr float HOWITZER_FLARE_R = 80.0f, HOWITZER_FLARE_S = 150.0f, HOWITZER_FLARE_PULL_M = 110.0f;
constexpr int MORTAR_FLARE_AMMO = 3, HOWITZER_FLARE_AMMO = 8;
constexpr int FLARES_MAX = 4; // ordered, in the air and burning together (DPFx::MAX_FLARES draws as many)
constexpr float FLARE_PULL_SHARE = 0.5f; // the rest never looks up: flares alone cannot pin a horde all night
// MLRS: a heavy truck (VehicleKind::Mlrs) with a pod of 12 rockets. docs/ARCHITECTURE.md "Artillery: MLRS".
// "mlrs" empties the pod over an area, "mlrs_guided" sends single precision rockets. The first heavy
// artillery: these rockets do hurt our own people and buildings, and they knock trees down.
constexpr float MLRS_MIN_M = 200.0f, MLRS_MAX_M = 1100.0f;
constexpr int MLRS_ROCKETS = 12; // one pod
constexpr int MLRS_AREA_MIN = 6; // an area salvo wants at least half a pod
constexpr int MLRS_GUIDED_MAX = 6; // guided rockets per mission
constexpr int MLRS_AMMO = 10, MLRS_GUIDED_AMMO = 20; // per rocket
constexpr float MLRS_RIPPLE_S = 0.5f, MLRS_GUIDED_GAP_S = 1.5f; // between rockets
constexpr float MLRS_SETUP_S = 4.0f; // standing still before the first rocket (jacks down, pod up)
constexpr float MLRS_ROLL_OUT_S = 10.0f; // estimate for the ETA: out of the bay onto the apron
constexpr float MLRS_ROLL_MAX_S = 60.0f; // not standing ready after this long: the mission is off
constexpr float MLRS_LOAD_S = 15.0f; // per rocket, only in its hangar bay: a full pod takes 180 s
constexpr float MLRS_FLIGHT_S = 4.0f, MLRS_FLIGHT_MS = 300.0f;
constexpr float MLRS_SCATTER_M = 45.0f, MLRS_GUIDED_SCATTER_M = 2.0f;
constexpr float MLRS_KILL_R = 8.0f, MLRS_HURT_R = 18.0f, MLRS_HURT_DMG = 120.0f;
constexpr float MLRS_STRUCT_R = 5.0f, MLRS_STRUCT_DMG = 120.0f, MLRS_TREE_R = 3.5f;
// Own vehicles out in the open: this at the impact, falling to 0 at MLRS_HURT_R, less their armour.
constexpr float MLRS_VEHICLE_DMG = 600.0f;
constexpr float MLRS_ELEVATION = 0.8f; // rad: the pod while firing (render)
constexpr float NOISE_MLRS = 60.0f, MLRS_NOISE_ROCKET = 0.15f; // like ARTY_NOISE_*, decays in ARTY_NOISE_S
// ---------------------------------------------------------------- air wing (helipads, attack helicopters)
// docs/ARCHITECTURE.md "Air wing: helipads and attack helicopters".
constexpr int HELIPAD_COST = 150, HELIPAD_MAX = 4;
constexpr float HELIPAD_HP = 300.0f;
constexpr int AHELI_CP = 150;
constexpr float AHELI_SPEED = 40.0f, AHELI_ALT = 30.0f, AHELI_CLIMB = 8.0f; // m/s, m, m/s
constexpr float AHELI_ORBIT_R = 45.0f, AHELI_ORBIT_MS = 18.0f, AHELI_GUARD_R = 70.0f;
constexpr float AHELI_STATION_S = 120.0f;
constexpr float AHELI_GUN_RANGE = 70.0f, AHELI_GUN_S = 0.2f, AHELI_GUN_HIT = 0.75f;
constexpr float AHELI_GUN_KILL_R = 1.5f, AHELI_GUN_HURT_R = 3.0f, AHELI_GUN_DMG = 60.0f;
constexpr int AHELI_ROUNDS = 300, AHELI_ROCKETS = 8, AHELI_ROCKET_AMMO = 5;
constexpr float AHELI_ROCKET_S = 4.0f, AHELI_ROCKET_FLIGHT_S = 1.0f, AHELI_ROCKET_GROUP_R = 8.0f;
constexpr int AHELI_ROCKET_GROUP = 6; // others within AHELI_ROCKET_GROUP_R of the aim walker
constexpr float AHELI_ROCKET_KILL_R = 3.0f, AHELI_ROCKET_HURT_R = 7.0f, AHELI_ROCKET_DMG = 90.0f;
constexpr float AHELI_REARM_S = 30.0f, AHELI_FUEL_PER_S = 0.5f, AHELI_VISION = 80.0f;
// ---------------------------------------------------------------- air wing (airstrip, Spectre gunship)
// docs/ARCHITECTURE.md "Air wing: airstrip and Spectre gunship (part 1: orbit + automatic fire)".
constexpr int AIRSTRIP_COST = 500, AIRSTRIP_MAX = 1;
constexpr float AIRSTRIP_HP = 900.0f;
// Walkers on the strip wear it like a field (FIELD_TRAMPLE_DPS): HP/s per walker standing on it. 100
// walkers on it take 50 HP/s off (900 HP in 18 s).
constexpr float AIRSTRIP_WEAR_DPS = 0.1f; // per walker on the strip: 100 walkers need ~90 s for 900 HP
constexpr int GUNSHIP_CP = 400;
constexpr float GUNSHIP_SPEED = 90.0f, GUNSHIP_ALT = 150.0f, GUNSHIP_CLIMB = 12.0f; // m/s, m, m/s
constexpr float GUNSHIP_ORBIT_R = 140.0f, GUNSHIP_ORBIT_MS = 60.0f, GUNSHIP_STATION_S = 240.0f;
constexpr float GUNSHIP_ZONE_R = 110.0f, GUNSHIP_VISION = 150.0f;
// Gunner seat (part 2): manned fire reaches this far from the orbit centre.
constexpr float GUNSHIP_AIM_R = 160.0f;
constexpr float GUNSHIP_FUEL = 150.0f, GUNSHIP_REARM_S = 90.0f;
constexpr float GUNSHIP_BANK = 0.5236f; // 30 degrees, left wing down while on station
// Landing: a straight-in final from GUNSHIP_FINAL_M out along the strip at GUNSHIP_FINAL_MS, touchdown at
// the far end, roll back to the apron, turn round (nose down the strip). ~8 s from the final gate.
constexpr float GUNSHIP_FINAL_M = 300.0f, GUNSHIP_FINAL_ALT = 60.0f, GUNSHIP_FINAL_MS = 60.0f;
constexpr float GUNSHIP_TURN_S = 1.0f; // turn-round on the apron
constexpr float GUNSHIP_APRON_M = 10.0f; // parking point: this far in from the apron end
// Noise: NOISE_GUNSHIP while flying; every 105 mm impact adds GUNSHIP_NOISE_H105 to a 0..1 value that
// decays to 0 in GUNSHIP_NOISE_S (like artillery); source = NOISE_GUNSHIP x (1 + value).
constexpr float NOISE_GUNSHIP = 25.0f, GUNSHIP_NOISE_H105 = 0.5f, GUNSHIP_NOISE_S = 20.0f;
// Guns: 0 g25 (25 mm Gatling), 1 g40 (40 mm Bofors), 2 h105 (105 mm howitzer).
constexpr int GUNSHIP_GUNS = 3;
constexpr int GUNSHIP_AMMO[GUNSHIP_GUNS] = { 1800, 120, 30 }; // per sortie
struct GunshipGunInfo {
	const char *id;
	int ammo; // rounds per sortie
	int per_shot; // rounds per shot (g25: a burst)
	float reload, flight, scatter, kill_r, hurt_r, dmg;
	int group; // others needed within group_r of the aim walker (0: any walker)
	float group_r;
};
const GunshipGunInfo &gunship_gun(int w); // w out of range: g25
int gunship_gun_from_id(const std::string &id); // -1 unknown

// Noise: each round adds to a 0..1 value that decays to 0 in ARTY_NOISE_S; source = NOISE_ARTILLERY x value.
constexpr float NOISE_ARTILLERY = 30.0f, ARTY_NOISE_MORTAR = 0.15f, ARTY_NOISE_HOWITZER = 0.35f, ARTY_NOISE_S = 20.0f;
// ---------------------------------------------------------------- air support: jet strikes
// docs/ARCHITECTURE.md "Air support: jet strikes (heavy bomb run, fuel-air bomb)". A fast jet from HQ,
// its own sortie and cooldown (separate from the scout helicopter: both can be under way at once).
// Straight in from the nearest map edge (air_entry), releases JET_RELEASE_LEAD_M before the target, the
// bombs fall JET_FALL_S along the flight line onto their points, the jet climbs out the far side.
constexpr float JET_SPEED = 220.0f; // m/s
constexpr float JET_ALT = 120.0f; // metres above the target's ground on the run in
constexpr float JET_COOLDOWN_S = 180.0f; // after the jet has left the map
constexpr float JET_RELEASE_LEAD_M = 150.0f; // released this far before the target (high-drag bombs)
constexpr float JET_FALL_S = 2.5f;
constexpr float JET_CLIMB_MS = 35.0f; // climb rate on the way out (m/s)
constexpr float JET_EXIT_M = 300.0f; // gone this far beyond the map edge (or after JET_OUT_MAX_S)
constexpr float JET_OUT_MAX_S = 20.0f;
// The pass is loud: an attractor at the target (lure point, never base noise) for JET_NOISE_S.
constexpr float NOISE_JET = 60.0f, JET_NOISE_S = 12.0f;
// heavy_bomb_run: HBOMB_COUNT bombs HBOMB_SPACING_M apart along the flight line, centred on the target.
constexpr int HBOMB_CP = 120;
constexpr int HBOMB_COUNT = 4;
constexpr float HBOMB_SPACING_M = 14.0f, HBOMB_GAP_S = 0.25f;
constexpr float HBOMB_KILL_R = 16.0f, HBOMB_HURT_R = 30.0f, HBOMB_HURT_DMG = 120.0f;
constexpr float HBOMB_STRUCT_R = 14.0f, HBOMB_STRUCT_DMG = 400.0f;
constexpr float HBOMB_TREE_R = 8.0f; // forest cells with a centre this close are felled (stumps)
constexpr float HBOMB_MIN_BASE_M = 120.0f;
// fuel_air_bomb: one big blast on the target.
constexpr int FAE_CP = 200;
constexpr float FAE_KILL_R = 28.0f, FAE_HURT_R = 50.0f, FAE_HURT_DMG = 150.0f;
constexpr float FAE_STRUCT_R = 24.0f, FAE_STRUCT_DMG = 600.0f;
constexpr float FAE_TREE_R = 20.0f;
constexpr float FAE_MIN_BASE_M = 160.0f;

// ---------------------------------------------------------------- forest clearing
// Forest clearing (docs/ARCHITECTURE.md "Forest clearing"): drag a rectangle over forest, the repair
// crew left over after repairs and upgrades fells it cell by cell by day.
constexpr int CLEAR_COST = 2; // materials per forest cell, paid at order (refunded on cancel)
constexpr int CLEAR_WOOD = 1; // materials back per cleared cell (wood); net 1 per cell, no farm
constexpr float CLEAR_S_PER_CELL = 4.0f; // game seconds (real seconds at x1) per cell per crew member
constexpr int CLEAR_RECT_MAX = MINE_RECT_MAX; // cells per side of one mark / cancel rectangle
constexpr int CLEAR_QUEUE_MAX = 2048; // marked cells at once (ERR_CLEAR_QUEUE_FULL past it)
constexpr float NOISE_CLEARING = 4.0f; // per crew member felling (chainsaws), day only
constexpr float CLEAR_FLUSH_S = 1.0f; // finished cells reach the caches (trees, flow, vehicle grid) at most this often

// ---------------------------------------------------------------- trenches
// Trenches (docs/ARCHITECTURE.md "Trenches"): drag a rectangle over open ground, the repair crew left
// over after repairs, upgrades and clearing digs it by day. A dug cell traps the dead that walk into it
// until TRENCH_FILL of them (alive or dead) fill it; then it is bridged and they walk over, slowed.
constexpr int TRENCH_COST = 3; // materials per cell, paid at order (refunded on cancel while not dug)
constexpr float TRENCH_S_PER_CELL = 6.0f; // game seconds per cell per crew member
constexpr int TRENCH_RECT_MAX = MINE_RECT_MAX; // cells per side of one mark / cancel rectangle
constexpr int TRENCH_QUEUE_MAX = 2048; // marked cells at once (ERR_TRENCH_QUEUE_FULL past it)
constexpr int TRENCH_FILL = 4; // walkers (trapped alive or dead) that fill one cell: then it is bridged
constexpr float TRENCH_BRIDGE_SPEED = 0.5f; // speed factor of the dead crossing a bridged (full) cell
constexpr float TRENCH_CLEAR_S = 60.0f; // game seconds of daylight to empty a full cell (burial detail)
constexpr float NOISE_TRENCH = 2.0f; // per crew member digging (shovels), day only
constexpr int TRENCH_GATE_KEEP = 2; // no trench within this many cells (Chebyshev) of a gate: the exit lanes

// ---------------------------------------------------------------- step 3f vehicles and roads
// Numbers from docs/ARCHITECTURE.md "Step 3f contract: vehicles outside the fort and roads" (first pass).
// Player-laid roads: 0 none, 1 path (gravel), 2 road (asphalt), per map cell (Game::road_at).
constexpr int ROAD_PATH = 1, ROAD_ROAD = 2;
constexpr int PATH_COST = 1, ROAD_COST = 3; // materials per cell (path -> road: the difference)
constexpr float PATH_SPEED = 1.3f, ROAD_SPEED = 1.7f; // speed factors (A* cost = 1 / factor)
constexpr float SAND_SPEED = 0.9f, FOREST_SPEED = 0.5f;
// Tanks drive straight through forest and flatten the trees (Reinder 2026-12-20): they keep this
// share of their off-road speed there, and their routes price forest the same way.
constexpr float TANK_FOREST_SPEED = 0.85f;
constexpr float VEH_MAX_SLOPE_DEG = 25.0f; // steeper cells are impassable for vehicles
constexpr int ROAD_LINE_MAX = 512; // cells per place_road / remove_road line
// Vehicle buildings.
constexpr int GARAGE_COST = 120, HANGAR_COST = 260;
constexpr float GARAGE_HP = 300.0f, HANGAR_HP = 600.0f;
constexpr float GARAGE_KW = 1.0f, HANGAR_KW = 2.0f;
constexpr int VEH_BAYS = 2; // per building
constexpr int ROAD_ACCESS_RANGE = 2; // cells in front of the door side that must hold a road / path / gate
constexpr float BAY_REPAIR_PCT_MIN = 2.0f; // % of max HP per in-game minute in a bay ...
constexpr float BAY_REPAIR_PCT_PER_MATERIAL = 5.0f; // ... 1 material per 5 %
constexpr float APRON_DECAY_PCT_H = 1.0f; // parked outside (no free bay): -1 % per in-game hour
constexpr float APRON_DECAY_FLOOR = 0.1f; // never below 10 % from standing around
// Vehicles.
constexpr int VEH_KINDS = 7;
constexpr int VEH_MAX = 12; // alive + inbound + wrecks (soft cap for the requisition check)
constexpr float VEH_TOUCH_DPS = 3.0f; // per walker touching a vehicle (before armour)
constexpr float VEH_CRUSH_SPEED = 1.0f; // m/s: tanks / APCs crush walkers above this
constexpr float VEH_CRUSH_HP_PCT = 0.2f; // % of max HP per crushed walker
constexpr float VEH_CROWD_MULT = 0.4f; // wheeled light / medium in a crowd
constexpr float VEH_WRECK_S = 60.0f;
constexpr float NOISE_VEH_WRECK = 40.0f, VEH_WRECK_NOISE_S = 3.0f;
constexpr float NOISE_TANK_GUN = 50.0f, TANK_GUN_NOISE_S = 3.0f;
constexpr float VEH_LIMP_MULT = 0.3f; // out of fuel on return
constexpr float VEH_BLACKOUT_MULT = 0.7f; // night, lights off, off-road
constexpr float VEH_IDLE_FUEL = 0.2f; // idling outside a bay: this share of the moving fuel use
constexpr float VEH_ENGINE_OFF_S = 10.0f; // silent watch: holding still with nothing to shoot this long = engine off
constexpr float VEH_VIS_DAY = 40.0f, VEH_VIS_NIGHT = 25.0f, VEH_VIS_LIGHTS = 45.0f;
constexpr float VEH_LIGHT_LURE_R = 25.0f, VEH_LIGHT_LURE_SPEED = 0.6f; // walkers drift toward lit vehicles at night
constexpr float VEH_RETARGET_S = 0.5f;
constexpr float VEH_ALIGN_TOL = 5.0f * DEG;
constexpr float SORTIE_QUIET_R = 60.0f, SORTIE_QUIET_S = 20.0f;
constexpr float SORTIE_LOW = 0.1f; // ammo / fuel below 10 % of the cap: sortie ends
constexpr float SORTIE_LOW_FUEL_MAX = 40.0f; // balance pass 6: the fuel cut-off never above 40 L (the 800 L cap would end sorties at 80 L)
constexpr float GUARD_VEH_R = 15.0f;
constexpr float SQUAD_LOAD_RANGE = 60.0f; // ERR_SQUAD_FAR beyond
constexpr float BOARD_DIST = 3.5f; // a soldier this close to the APC climbs in
constexpr float VEH_ARRIVE_M = 1.5f;
constexpr float VEH_STUCK_S = 3.0f; // no progress along the route this long = stuck
constexpr int VEH_STUCK_TRIES = 3; // stuck re-plans in a row before it gives up and holds (unreachable)
constexpr int VEH_REPLANS_PER_STEP = 1; // route searches the vehicle update may start per substep (orders are not capped)
constexpr float VEH_ASTAR_W = 1.2f; // A* heuristic weight (routes at most 20 % costlier than the best)
// Step 3f playtest fixes (docs/ARCHITECTURE.md "Contract changes (3f, C++)", playtest).
constexpr int VGATE_COST = 60; // vehicle gate: 3 cells in a straight wall line, research motor_pool
constexpr float VGATE_HP_CELL = 600.0f; // per cell (one structure of 3 cells: 1800 HP)
constexpr float GATE_CLEARANCE_M = 2.0f, VGATE_CLEARANCE_M = 6.0f; // clear width of a gate / vehicle gate
constexpr float VEH_GAP = 0.3f; // hulls keep at least this much air between them
constexpr float VEH_LOOK_S = 0.6f; // a vehicle brakes for another one closer than its hull + this many seconds of driving
constexpr float VEH_WAY_AHEAD_M = 8.0f; // hull fix: avoidance measures "ahead" towards the route this far on
constexpr float VEH_PASS_SLIDE_M = 1.5f; // hull fix: closer than this, a vehicle steering past slides along the other hull
constexpr float VEH_FOLLOW_M = 1.5f; // hull fix: one driving ahead the same way is followed this much further than VEH_GAP
constexpr float VEH_STEER_LOOK_S = 2.0f; // hull fix: it starts steering past one this many seconds of closing speed ahead
// Gate lanes: a gate is one lane, crossed one direction at a time. A vehicle with a gate on its route takes
// the lane within VEH_LANE_CLAIM_M of the gate line (if free, or held by vehicles coming from its side and
// nobody waited VEH_LANE_FAIR_S on the other side); otherwise it waits with its nose VEH_LANE_HOLD_M short
// of the gate line. It frees the lane once its hull is past the gate.
constexpr float VEH_LANE_CLAIM_M = 18.0f;
constexpr float VEH_LANE_HOLD_M = 12.0f;
constexpr float VEH_LANE_FAIR_S = 12.0f;
// Bay fix: standing still this long inside a garage / hangar footprint (not parked in its bay): put in its bay
// (on its way in) or on the apron in front, and the order goes on from there.
constexpr float VEH_BAY_STUCK_S = 4.0f;
// Bay fix round: a return that gave up short of home because of other vehicles (its way is open) tries again
// this often while it stands there; order retry round: move / sortie / patrol too (vehicle_order_retry).
constexpr float VEH_RETURN_RETRY_S = 10.0f;
constexpr float VEH_BLOCK_REPLAN_S = 2.5f; // blocked by another vehicle this long: re-plan around it (its cells penalised)
constexpr float VEH_BLOCK_BACK_S = 4.5f; // ... this long: the lower-priority one backs off / steps aside
constexpr float VEH_BACK_TIME_S = 2.0f; // seconds a yielding vehicle backs off
constexpr int VEH_BLOCK_ROUNDS_MAX = 12; // re-plans around / back-offs per goal before it holds (unreachable), progress or not
constexpr float VEH_AVOID_PENALTY = 6.0f; // extra A* cost per cell next to the blocking vehicle
constexpr float VEH_SEPARATION_RATE = 3.0f; // m/s: overlapping hulls are pushed apart this fast
constexpr float CONVOY_SPACING_M = 9.0f; // convoys queue along the road this far apart
// Petrol stations and the fuel run (docs/ARCHITECTURE.md "Petrol stations and the fuel run").
constexpr int STATION_FUEL_MIN = 800, STATION_FUEL_MAX = 1400; // litres left in the tanks, steps of 50
constexpr float STATION_CLAIM_R = 16.0f; // own vehicle or soldier this close to the station's centre ...
constexpr float STATION_CLEAR_R = 25.0f; // ... no dead within this ...
constexpr float STATION_CLAIM_S = 6.0f; // ... for this long: claimed for good
constexpr float STATION_CHECK_S = 0.25f;
constexpr float STATION_PICK_R = 14.0f; // a fuel-run order this close to a station's centre means that station
constexpr float STATION_REACH_M = 16.0f; // tanker centre to station centre: the hose reaches
constexpr float TANKER_LOAD_L = 100.0f;
constexpr float TANKER_FILL_S = 30.0f, TANKER_DRAIN_S = 20.0f; // for a full load
constexpr float TANKER_WAIT_S = 30.0f; // at a station the dead will not let it claim: then the run is off
constexpr float TANKER_KILL_R = 9.0f, TANKER_HURT_R = 20.0f, TANKER_HURT_DMG = 160.0f; // destroyed with a load
constexpr float TANKER_STRUCT_R = 6.0f, TANKER_STRUCT_DMG = 400.0f, TANKER_VEHICLE_DMG = 500.0f;
constexpr float TANKER_NOISE = 2.5f; // x NOISE_VEH_WRECK

// ---------------------------------------------------------------- coal plant and the old high-voltage line
// docs/ARCHITECTURE.md "Coal plant and the old high-voltage line".
constexpr int PLANT_DEAD = 140; // the dead that hold it at the start
constexpr int PLANT_DEAD_RETAKEN = 50; // ... and after they took it back
constexpr float PLANT_WAKE_M = 110.0f; // own people, vehicles or aircraft this close: the garrison is on the map
constexpr float PLANT_SLEEP_M = 150.0f, PLANT_SLEEP_S = 20.0f; // nobody this close for this long: off the map again
constexpr float PLANT_SHELL_WAKE_M = 70.0f, PLANT_SHELL_AWAKE_S = 60.0f; // a blast near the yard wakes it too
constexpr float PLANT_SPREAD_M = 26.0f; // each of them stands at its own spot this far round the yard
constexpr float PLANT_CHASE_M = 55.0f; // own people or vehicles this close to the yard: they go for the nearest
constexpr float PLANT_CLAIM_R = 24.0f, PLANT_CLEAR_R = 45.0f, PLANT_CLAIM_S = 10.0f; // own people in the yard, no dead round it
constexpr int PLANT_LOSE_DEAD = 8; // so many dead within PLANT_LOSE_R, nobody of ours within PLANT_GUARD_R ...
constexpr float PLANT_LOSE_R = 35.0f, PLANT_GUARD_R = 45.0f, PLANT_LOSE_S = 45.0f; // ... for this long: lost again
constexpr int PLANT_START_COST = 400; // materials, once
constexpr float PLANT_KW = 250.0f;
constexpr float NOISE_PLANT = 40.0f; // while it runs, day and night
constexpr float PLANT_DAWN_MIN = 360.0f; // clock minutes it must have run for the rating at dawn
constexpr float PLANT_CP = 60.0f, PLANT_RP = 30.0f; // for taking it the first time
constexpr float PYLON_REACH = 48.0f, PYLON_FEED = 24.0f; // like the player's HV pylon
constexpr int PYLON_FIX_COST = 40; // materials
constexpr float PYLON_FIX_S = 12.0f, PYLON_FIX_R = 16.0f, PYLON_CLEAR_R = 25.0f; // own people or a vehicle next to it, no dead
constexpr float PLANT_CHECK_S = 0.25f;
// Weapons: 0 .50 cal HMG, 1 30 mm autocannon, 2 120 mm gun, 3 coax MG, 4 rocket pod (fire missions only),
// 5 none.
// Ammo per shot from the global pool.
constexpr float HMG_RANGE = 70.0f, HMG_INTERVAL = 0.12f, HMG_DAMAGE = 120.0f;
constexpr float CANNON_RANGE = 90.0f, CANNON_INTERVAL = 0.4f, CANNON_SPLASH = 2.5f, CANNON_DAMAGE = 200.0f;
constexpr float TANK_RANGE = 150.0f, TANK_RELOAD = 6.0f, TANK_SPLASH = 7.0f, TANK_DMG_CENTRE = 400.0f, TANK_DMG_EDGE = 100.0f;
constexpr float TANK_MIN_RANGE = 15.0f;
constexpr float COAX_RANGE = 60.0f, COAX_INTERVAL = 0.1f, COAX_HIT = 0.35f, COAX_DAMAGE = 100.0f;
// Outpost kit truck (game_outpost.cpp): unfolds into a small quiet post far from the base.
constexpr float OUTPOST_UNFOLD_S = 60.0f, OUTPOST_PACK_S = 30.0f; // game seconds
constexpr float OUTPOST_MIN_BASE_M = 60.0f; // from the command post
constexpr float OUTPOST_HERE_M = 6.0f; // a deploy order this close to where it stands means "here"
constexpr float OUTPOST_VIS = 60.0f; // day and night
constexpr float OUTPOST_RADAR = 100.0f, OUTPOST_SWEEP_S = 6.0f; // x RADAR_RANGE_MULT with radar_range
constexpr float OUTPOST_CLEAR_R = 5.0f; // nothing is built this close to a standing one
constexpr float OUTPOST_NOTICE = 30.0f, OUTPOST_NOTICE_NET = 15.0f; // the dead this close find it; under camouflage netting
constexpr float OUTPOST_NOTICE_FIRE = 60.0f; // while its machine gun fires (netting does not hide that)
constexpr float OUTPOST_ALARM_S = 6.0f; // the gun holds its fire until the dead come for it, and this long after
constexpr float OUTPOST_FOUND_QUIET_S = 60.0f; // between two "found" reports
constexpr int WEAPON_ROCKETS = 4;
constexpr int WEAPON_NONE = 5;
constexpr int AMMO_PER_SHOT[6] = { 1, 3, 20, 1, MLRS_AMMO, 0 };
constexpr int HMG_TRACER_EVERY = 3;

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
	MotionSensors, // step 3e: intel branch
	Minefields,
	Drones,
	Radar,
	RadarRange,
	Aerostat,
	MotorPool, // step 3f
	PavedRoads,
	HeavyArmour,
	HeliPayload, // air support: decoy drop + bomb run (intel, after drones)
	LargeWindmills, // building levels: windmill level 1
	WindTurbines, // windmill level 2
	PowerPylons, // pole level 1
	HvLines, // pole level 2
	HeavyRadar, // radar tower level 1
	PhasedArray, // radar tower level 2
	LargeTents, // tent level 1
	PrefabHuts, // tent level 2
	MortarPit, // artillery: mortar pit (defence, after mg_drill)
	Howitzer, // artillery: howitzer emplacement (defence, after mortar_pit)
	AttackHelicopters, // air wing: helipad + attack helicopter (intel, after heli_payload)
	Airfield, // air wing: airstrip (intel, after attack_helicopters)
	Gunship, // air wing: Spectre gunship (intel, after airfield)
	JetStrikes, // air support: jet heavy bomb run (intel, after heli_payload)
	FuelAirBomb, // air support: jet fuel-air bomb (intel, after jet_strikes)
	Mlrs, // artillery: rocket launcher truck (defence, after howitzer + heavy_armour)
	LaserDesignation, // artillery: MLRS precision rockets on a marked target (defence, after mlrs + sniper_training)
	IlluminationRounds, // artillery: mortar flares (defence, after mortar_pit)
	LongBurnIllumination, // artillery: howitzer flares (defence, after howitzer + illumination_rounds)
	FuelRuns, // fuel tanker + fuel runs from petrol stations (economy, after motor_pool)
	GridRepair, // repair the old high-voltage pylons (economy, after hv_lines)
	CoalPower, // start up the coal plant (economy, after grid_repair)
	OutpostKit, // outpost kit truck (intel, after radar + motor_pool)
	CamouflageNetting, // deployed outposts are found from half as far (intel, after outpost_kit)
	DroneThermal, // drone thermal camera: drones see through smoke (intel, after drones)
	Count
};
constexpr int RESEARCH_COUNT = static_cast<int>(Research::Count);
struct ResearchInfo {
	const char *id;
	const char *branch; // "construction" / "defence" / "economy" / "intel"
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
// Building levels: highest level of a kind (0 = has no levels), research node and materials for
// reaching `level` (1..max; -1 / 0 outside), max HP at a level.
int building_max_level(Kind k);
int building_level_research(Kind k, int level);
int building_level_cost(Kind k, int level);
float building_level_hp(Kind k, int level);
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
const char *requisition_id(int k); // requisition_queue() entry -> "rifle_squad" / "sniper_team" / "aerostat"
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
	bool aboard = false; // step 3f: inside an APC (hidden, safe, does not fire)
	// Stairs: the walkway cell it climbs onto (or steps down from), -1 none. Render lifts by it.
	int climb_cell = -1;
	bool leaving = false; // walking to stairs to get off the wall (then down them)
	std::vector<int32_t> wpath; // walkway cells still to walk along the wall (map indices)
	size_t wpath_i = 0;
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
	// Step 3f: APC (vehicle id) the squad walks to (load order) or rides in (aboard), 0 none.
	int vehicle = 0;
	bool aboard = false;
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

// Step 3e: the drone of a drone station (game_detect.cpp).
enum class DroneMode : uint8_t { Docked, Charging, Outbound, OnStation, Returning };
const char *drone_state_name(DroneMode m); // "docked" / "charging" / "outbound" / "on_station" / "returning"
struct DroneState {
	DroneMode state = DroneMode::Docked;
	float x = 0.0f, y = 0.0f, z = 0.0f; // metres; z = height above the ground
	float yaw = 0.0f;
	float battery = 1.0f; // 0..1 of DRONE_ENDURANCE_S
	float tx = 0.0f, ty = 0.0f; // target (metres)
	float hover = 0.0f; // seconds still to hover on station
	bool auto_investigate = true;
	bool auto_radar = false;
	// drone_recall: stays docked until fully charged and a drone alert newer than the recall arrives
	// (alerts queued before the recall are skipped by this drone). Cleared when it takes off.
	bool recalled = false;
	uint32_t recall_serial = 0; // drone_alert_serial_ at the recall
	bool flying() const { return state == DroneMode::Outbound || state == DroneMode::OnStation || state == DroneMode::Returning; }
};
// Step 3e contacts (blips): radar sweeps, sensor alerts, mine blasts, drone reports, stale sightings.
enum class ContactSource : uint8_t { Radar, Sensor, Mine, Drone, LastSeen, Decoy };
const char *contact_source_name(ContactSource s); // "radar" / "sensor" / "mine" / "drone" / "last_seen" / "decoy"
struct Contact {
	int id = 0;
	float x = 0.0f, y = 0.0f;
	int count = 0; // estimate, rounded (5 / 10 / 25 / 50 / 100)
	ContactSource source = ContactSource::Radar;
	float age = 0.0f; // seconds
	bool roaming = false; // the group holds walkers of a roaming horde
	// At least half the group's walkers are lit in the visibility grid (re-checked every contact scan;
	// always false for last_seen). The renderer draws no ring for these: the walkers themselves show.
	bool in_sight = false;
};
// Rounded walker count for contacts and reports: 5, 10, 25, 50 or 100 (100+).
int count_estimate(int n);
// Ring radius in metres for a (rounded) contact count: clamp(4 + sqrt(n) * 1.6, 5, 22).
float contact_radius(int count);
// Step 3e recon aerostat.
struct AerostatState {
	bool present = false;
	int state = 0; // 0 inflating (and rising), 1 moving, 2 holding
	float x = 0.0f, y = 0.0f, z = 0.0f, yaw = 0.0f;
	float tx = 0.0f, ty = 0.0f;
	float inflate = 0.0f; // 0..1 (scale while inflating)
};
const char *aerostat_state_name(int state);
// Minefield check (can_place_mines / rearm preview).
struct MineCheck {
	bool ok = false;
	int count = 0;
	int cost = 0;
	std::string reason;
	std::string required;
};
// can_mark_clearing: forest cells (not yet marked, no mine) in the rectangle, their cost and the
// work time in game seconds with the current crew (-1: nobody on the repair crew).
struct ClearCheck {
	bool ok = false;
	int count = 0;
	int cost = 0;
	float eta = 0.0f;
	std::string reason;
};
// can_mark_trench: open-ground cells (not marked or dug yet) in the rectangle, their cost and the
// digging time in game seconds with the current crew (-1: nobody on the repair crew).
struct TrenchCheck {
	bool ok = false;
	int count = 0;
	int cost = 0;
	float eta = 0.0f;
	std::string reason;
};
// A mine blast (render flash, light in the visibility grid, lure).
struct MineBlast {
	float x = 0.0f, y = 0.0f;
	float t = 0.0f; // seconds since the blast
	bool bomb = false; // air support bomb: no MINE_LURE_S attractor (its own lure holds the walkers)
	float scale = 1.0f; // render size (dust): 1 mine / scout bomb, larger for jet bombs
};

// Air support (game_air.cpp). The scout flight reuses the supply flight model fields for the renderer:
// phase 0 none, 1 inbound, 2 over the target (drops, turns), 3 outbound; `landing` = the target,
// `crate` = true (never idles its rotor), alt = SUPPLY_CRUISE_ALT throughout.
enum class AirKind : uint8_t { None, Lure, Bomb, HeavyBomb, FuelAir };
// "" / "lure_drop" / "bomb_run" / "heavy_bomb_run" / "fuel_air_bomb"
const char *air_kind_id(AirKind k);
inline bool air_kind_is_jet(AirKind k) { return k == AirKind::HeavyBomb || k == AirKind::FuelAir; }
AirKind air_kind_from_id(const std::string &id); // None when unknown
struct ScoutFlight : SupplyFlight {
	AirKind kind = AirKind::None;
	int bombs = 0; // bombs dropped so far on this run
	int kills = 0; // walkers killed by this run's bombs
};
// A lure point: a decoy (siren, DECOY_S) or a bomb site (BOMB_LURE_S). Walkers within `pull` join the
// lure's roam group (roam slot `slot`, -1 none yet), re-checked every LURE_SCAN_S.
struct Lure {
	int id = 0;
	float x = 0.0f, y = 0.0f;
	float t_left = 0.0f; // seconds until it goes quiet
	float pull = 0.0f; // metres
	float scan = 0.0f; // seconds to the next join check
	int slot = -1;
	int members = 0; // walkers in its group at the last check
	bool decoy = false;
	bool light = false; // a burning flare: pulls FLARE_PULL_SHARE, and at night gives siege walkers back to the siege
};
// Jet strike (game_jet.cpp): one sortie at a time. phase 0 idle, 1 inbound, 2 release (bombs leaving
// the racks), 3 outbound (climbing out; bombs may still be falling). `t` counts from the order.
struct JetBomb {
	Vec2 from, to; // release point and impact point (metres)
	float t = 0.0f; // seconds since release (lands at JET_FALL_S)
	float x = 0.0f, y = 0.0f, alt = 0.0f; // current position, height above the ground
};
struct JetFlight {
	int phase = 0;
	AirKind kind = AirKind::None;
	float t = 0.0f;
	float in_s = 0.0f; // order -> first release
	Vec2 from, target, dir; // map-edge entry, target, unit flight direction
	int released = 0, landed = 0, count = 0; // bombs
	int kills = 0;
	float x = 0.0f, y = 0.0f, alt = 0.0f, yaw = 0.0f;
	float out_t = 0.0f; // seconds outbound
};
struct AirCheck {
	bool ok = false;
	std::string reason;
	int cost = 0; // CP
	float eta = 0.0f; // game seconds to the drop
};

// Step 3f vehicles (game_vehicles.cpp).
enum class VehicleKind : uint8_t { Patrol4x4, Mrap, Apc, Mbt, Mlrs, FuelTanker, OutpostKit };
struct VehicleInfo {
	const char *id; // requisition id: "patrol_4x4" / "mrap" / "apc" / "mbt" / "mlrs" / "fuel_tanker" / "outpost_kit"
	const char *name; // generic English name prefix ("Patrol", "MRAP", "APC", "Tank")
	int cls; // 0 light, 1 medium, 2 heavy (heavy needs a heavy hangar bay)
	int cp;
	int crew;
	float hp;
	float armour; // damage taken x (1 - armour)
	float speed_off, speed_road; // m/s
	int weapon; // 0 .50 cal, 1 30 mm, 2 120 mm (+ coax), 4 rocket pod, 5 none
	float hit; // .50 cal hit chance
	float noise_move, noise_idle;
	float fuel_h; // litres per in-game hour while moving
	int research; // node index
	float length; // metres, hull length (render model): the hull capsule (non-overlap, avoidance, contact, crushing)
	float turret_rate; // radians per second
	float turn_rate; // hull, radians per second
	bool crushes; // tracked / heavy (mbt, apc)
	float width; // metres, hull width: wider than GATE_CLEARANCE_M = needs a vehicle gate (APC, tank)
	float beam; // metres, hull width over everything (render model): the capsule diameter
};
// Hull fix (3f): a vehicle hull is an oriented capsule: a segment along the hull yaw, length - beam long,
// radius beam / 2 (covers the hull from nose to tail; the corners poke out at most 0.36 m, inside VEH_GAP).
struct HullCapsule {
	float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f; // segment ends (metres), a = nose side
	float r = 0.0f;
};
HullCapsule vehicle_hull(VehicleKind k, float x, float y, float yaw);
// Air between two hulls (metres; < 0 = overlap). nx, ny (optional): unit direction from a towards b at the
// closest points.
float hull_clearance(const HullCapsule &a, const HullCapsule &b, float *nx = nullptr, float *ny = nullptr);
// Distance from a point to the hull surface (< 0 inside); nx, ny (optional): unit direction outwards.
float hull_point_clearance(const HullCapsule &c, float px, float py, float *nx = nullptr, float *ny = nullptr);
// A vehicle wider than a normal gate (APC, tank): routes only through vehicle gates.
bool veh_wide(VehicleKind k);
const VehicleInfo &vehicle_info(VehicleKind k);
inline float vehicle_bound_r(VehicleKind k) { return vehicle_info(k).length * 0.5f; } // circle around the centre holding the hull
int vehicle_kind_from_id(const std::string &id); // -1 unknown
enum class VehOrder : uint8_t { Return, Move, Patrol, Sortie, Guard, Load, FuelRun, Deploy };
const char *veh_order_name(VehOrder o); // "return" / "move" / "patrol" / "sortie" / "guard" / "load" / "fuel_run" / "deploy"
enum class VehState : uint8_t { Parked, Driving, Engaging, Loading, Destroyed, Inbound };
const char *veh_state_name(VehState s);
// What an artillery piece fires. Shell (mortar pit, howitzer: HE) or an MLRS rocket.
enum class ShellType : uint8_t { He, Rocket, GuidedRocket, Illum };
inline bool is_rocket(ShellType t) { return t == ShellType::Rocket || t == ShellType::GuidedRocket; }
// MLRS launcher state (VehicleKind::Mlrs). mission 0 = none.
struct LauncherState {
	int loaded = MLRS_ROCKETS; // rockets in the pod
	int mission = 0;
	ShellType type = ShellType::Rocket;
	int rounds_left = 0;
	float tx = 0.0f, ty = 0.0f; // target, metres
	float setup = 0.0f; // seconds until it may fire (counts down while it stands still)
	float gap = 0.0f; // seconds until the next rocket
	float roll_t = 0.0f; // seconds since the order without standing ready
	float load_t = 0.0f; // reloading: seconds into the next rocket
	bool rolled = false; // came out of its bay for this mission: drives back in afterwards
};
// Fuel tanker: what it carries and where it is on its fuel run (None = no run). On the way home the
// vehicle's own order is Return, so bays and re-parking work as for every vehicle.
enum class TankerLeg : uint8_t { None, Out, Fill, Home, Drain };
struct TankerState {
	float load = 0.0f; // litres
	TankerLeg leg = TankerLeg::None;
	int station = -1; // index into TerrainMap::stations
	int bay = 0; // fill-up spot 0 / 1
	float wait_t = 0.0f; // at an unclaimed station
};
// Outpost kit: folded up (a normal truck), unfolding, standing, or packing up again. Not Folded = it stands
// still; any other order first packs up, then starts (`next`).
enum class PostStage : uint8_t { Folded, Unfold, Up, Pack };
const char *post_stage_name(PostStage s); // "" / "unfold" / "up" / "pack"
struct OutpostState {
	PostStage stage = PostStage::Folded;
	float up = 0.0f; // 0 folded .. 1 standing
	std::string next; // the order that waits for the packing up
	Vec2 next_a, next_b;
	float dish = 0.0f, sweep = 0.0f; // radar, like a radar tower
	int hunters = 0; // the dead that found it and are on their way (last substep)
	float alarm_t = 0.0f; // > 0: the gun may fire
	float found_t = 0.0f; // > 0: no new "found" report yet
};
// A petrol station's state (TerrainMap::stations has the place).
struct PetrolSite {
	float fuel = 0.0f, fuel_max = 0.0f;
	bool claimed = false;
	bool contested = false; // own people there, but the dead too: not claiming
	float claim_t = 0.0f; // seconds of STATION_CLAIM_S
};
// The coal plant's state (TerrainMap::plant has the place).
struct PlantSite {
	bool held = false; // ours
	bool started = false; // PLANT_START_COST paid
	bool on = false; // running (only while held)
	bool taken_once = false;
	float run_min = 0.0f; // clock minutes it has run without a stop
	int garrison = 0; // the dead that hold it while they are off the map (asleep)
	int slot = -1; // roam slot of the garrison while it is on the map
	int awake = 0; // ... and how many are left of it
	bool contested = false; // own people in the yard, but the dead too
	float claim_t = 0.0f, lose_t = 0.0f, quiet_t = 0.0f;
};
// A pylon of the old line (TerrainMap::pylons has the place).
struct PylonSite {
	bool standing = false;
	float fix_t = 0.0f; // seconds of PYLON_FIX_S
	bool contested = false; // own people there, but the dead too
};
struct Vehicle {
	int id = 0;
	VehicleKind kind = VehicleKind::Patrol4x4;
	int number = 1;
	std::string name; // "Patrol 1"
	float x = 0.0f, y = 0.0f, yaw = 0.0f; // metres, hull yaw (Godot convention)
	float hp = 0.0f, hp_max = 0.0f;
	float speed = 0.0f; // m/s this substep (render: wheels / tracks)
	VehOrder order = VehOrder::Return;
	Vec2 a, b; // order points (metres)
	VehState state = VehState::Parked;
	bool lights = false;
	bool inbound = false; // convoy from the map edge (no base fuel, not in the vehicle count yet)
	int req_kind = -1; // requisition queue kind while inbound
	std::vector<std::string> crew;
	int squad_aboard = 0; // squad id (APC), 0 none
	int squad_loading = 0; // squad walking to the APC (load order)
	// Weapons (turret yaw relative to the world, like every yaw; pitch radians, + up).
	float turret_yaw = 0.0f, turret_pitch = 0.0f;
	int target = -1, coax_target = -1;
	float cooldown = 0.0f, coax_cooldown = 0.0f, retarget = 0.0f;
	int rounds = 0; // tracer counter
	float firing = 0.0f; // 0..1 activity (noise, attractor)
	float flash = 0.0f; // muzzle flash timer (render)
	float gun_flash = 0.0f; // tank main gun flash timer (render: big flash + dust ring)
	float impact_x = 0.0f, impact_y = 0.0f, impact_t = 1e9f; // last splash impact (render), seconds since
	// Bay (home building structure index, bay 0/1), -1 = none.
	LauncherState mlrs; // rocket launcher only
	TankerState tanker; // fuel tanker only
	OutpostState post; // outpost kit only
	int home = -1, bay = -1;
	bool in_bay = false;
	bool on_apron = false; // parked outside (no free bay)
	float repair_left = 0.0f; // % already paid for in the bay
	// Route.
	std::vector<int32_t> path; // map cells (centres) still to drive through
	size_t path_i = 0;
	bool has_goal = false;
	float gx = 0.0f, gy = 0.0f; // goal point (metres); the last leg is straight (into the bay)
	bool goal_in_bay = false;
	uint32_t path_struct_ver = ~0u, path_mines_ver = ~0u, path_road_ver = ~0u;
	bool unreachable = false;
	float stuck_t = 0.0f;
	float still_t = 0.0f; // seconds standing still with nothing to shoot (silent watch: engine off)
	float stuck_ref = 1e30f; // route left (metres) when it last made progress
	int stuck_tries = 0; // re-plans in a row without progress
	int patrol_leg = 0; // 0 driving to a, 1 to b
	bool arrived = false; // move / guard / sortie point reached
	float quiet_t = 0.0f; // sortie: seconds without a walker within SORTIE_QUIET_R
	bool sortie_back = false; // returning from a sortie (order_done "sortie" when parked)
	bool done_sent = false;
	float wreck_t = 0.0f; // destroyed: seconds as a wreck
	int contacts = 0; // walkers touching it last substep
	// Step 3f playtest: vehicle-vehicle avoidance. blocker: id of the vehicle in its way (0 none), block_t:
	// seconds blocked, back_t: seconds left backing off / stepping aside (yielding), block_replans: re-plans
	// around a blocker since the last progress.
	int blocker = 0;
	float block_t = 0.0f;
	float back_t = 0.0f;
	float back_x = 0.0f, back_y = 0.0f; // direction it backs off in
	int block_replans = 0;
	// SecPiet 3f: re-plans around / back-offs from a blocking vehicle since the goal was set, never reset
	// by progress (block_replans is): driving back up to the blocker after backing off, or to and fro
	// between two parked ones, counts as progress, so a queue at a one-lane gate could cycle for ever and
	// hold the gate open all night. Past VEH_BLOCK_ROUNDS_MAX it holds (unreachable).
	int block_rounds = 0;
	int block_stage = 0; // 0 waiting, 1 re-planned around the blocker this round
	// Hull fix: passing manoeuvre it keeps to until the other hull is behind its own (id 0 none; side +1 right
	// of the way, -1 left). Without it two oncoming vehicles each saw the other's swerve as room and swerved
	// back.
	int pass_id = 0;
	float pass_side = 0.0f;
	float progress = 0.0f; // m/s along its way, smoothed over ~0.5 s (held up by a vehicle below 0.3)
	// Gate lane turn-taking: lane_cell = anchor cell of the gate whose lane it holds (-1 none), lane_wait_cell
	// = the gate it waits for at the holding line (-1 none), lane_side = the side it comes from (+1 / -1),
	// lane_wait_t = seconds waited.
	int lane_cell = -1, lane_wait_cell = -1, lane_side = 0;
	float lane_wait_t = 0.0f;
	// Bay fix: on its straight bay lane (inside a garage / hangar footprint, or on the two cells in front of
	// its own bay door while driving in or out). Vehicle-vehicle hull collision is off for such a pair
	// (the neighbour bay's longer hull no longer blocks it in the doorway). Set each substep.
	bool bay_lane = false;
	float inside_t = 0.0f; // seconds standing still inside a garage / hangar footprint, not in its bay
	float retry_t = 0.0f; // order retry round: seconds since it gave up (arrived + unreachable)
	float vx = 0.0f, vy = 0.0f; // m/s actually driven last substep (others read it to yield / follow)
	bool alive() const { return state != VehState::Destroyed; }
};
inline HullCapsule vehicle_hull(const Vehicle &v) { return vehicle_hull(v.kind, v.x, v.y, v.yaw); }
inline float vehicle_clearance(const Vehicle &a, const Vehicle &b) { return hull_clearance(vehicle_hull(a), vehicle_hull(b)); }
struct VehicleOrderCheck {
	bool ok = false;
	std::string reason;
	std::vector<Vec2> route; // metres, the planned route (cell centres) for the preview
	std::vector<int32_t> cells; // core: first leg as map cells (order_vehicle reuses it)
	int goal_cell = -1;
};
struct RoadCheck {
	bool ok = false;
	int count = 0; // cells to lay (or to remove)
	int cost = 0;
	std::string reason;
	std::string required; // research id for ERR_NOT_RESEARCHED
	std::vector<CellPos> cells; // cells that would change
};

struct MoraleReason {
	const char *key;
	float amount;
};

// Artillery gun state (mortar pit / howitzer). mission 0 = none.
struct ArtyState {
	float yaw = 0.0f; // barrel bearing (yaw convention)
	int mission = 0;
	int rounds_left = 0;
	float tx = 0.0f, ty = 0.0f; // target, metres
	float reload = 0.0f; // seconds until the next round may go
	float flash = 0.0f; // seconds of muzzle flash left (render)
	int fired = 0; // rounds fired over the gun's life (render: recoil on change)
	bool flare = false; // an illumination round to fire first, at (fx, fy); a running mission goes on after it
	float fx = 0.0f, fy = 0.0f;
};
// A shell in the air: from the gun to its (scattered) impact point.
struct Shell {
	Kind kind = Kind::None; // MortarPit / Howitzer; None for a rocket
	ShellType type = ShellType::He;
	int mission = 0;
	float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
	float t = 0.0f, flight = 1.0f;
	float apex = 0.0f; // arc height, metres
};
// A burning illumination flare. The light pool stays on (x, y); drift and swing are render only.
struct Flare {
	Kind kind = Kind::None; // MortarPit / Howitzer
	float x = 0.0f, y = 0.0f, r = 0.0f; // pool of light, metres
	float burn = 0.0f, t_left = 0.0f; // seconds
};
// Air wing: the attack helicopter that belongs to a helipad (Structure::heli).
enum class HeliMode : uint8_t { None, Inbound, Parked, Rearming, Outbound, OnStation, Returning };
enum class HeliOrder : uint8_t { None, Attack, Guard };
const char *heli_mode_name(HeliMode m); // "none" / "inbound" / ... / "returning"
const char *heli_order_name(HeliOrder o); // "" / "attack" / "guard"
struct HeliRocket {
	int pad = -1; // structure index of the helipad
	float x = 0.0f, y = 0.0f, t = 0.0f;
};
struct AttackHeli {
	HeliMode mode = HeliMode::None;
	HeliOrder order = HeliOrder::None;
	float x = 0.0f, y = 0.0f, alt = 0.0f, yaw = 0.0f; // alt above the ground under it
	float tx = 0.0f, ty = 0.0f; // order centre
	float orbit = 0.0f; // angle on the orbit
	float station = 0.0f; // seconds left on station (attack)
	float rearm = 0.0f; // seconds of rearming left
	int rounds = AHELI_ROUNDS, rockets = AHELI_ROCKETS;
	float gun_cd = 0.0f, rocket_cd = 0.0f;
	int target = -1; // walker slot the gun is on
	float gun_yaw = 0.0f;
	int kills = 0; // this sortie
	Vec2 from; // inbound: map-edge entry
	bool present() const { return mode != HeliMode::None; }
	bool flying() const { return mode == HeliMode::Inbound || mode == HeliMode::Outbound || mode == HeliMode::OnStation || mode == HeliMode::Returning; }
};
// Air wing: the Spectre gunship that belongs to an airstrip (Structure::gunship). Modes as AttackHeli.
struct Gunship {
	HeliMode mode = HeliMode::None;
	bool orbit_order = false; // "orbit" order given (until back on the strip)
	float x = 0.0f, y = 0.0f, alt = 0.0f, yaw = 0.0f; // alt above the ground under it
	float bank = 0.0f; // roll, radians, positive = left wing down
	float tx = 0.0f, ty = 0.0f; // orbit centre
	float orbit = 0.0f; // angle on the orbit (decreasing: counter-clockwise seen from above)
	float station = 0.0f; // seconds left on station
	float rearm = 0.0f; // seconds of rearming left
	int ammo[GUNSHIP_GUNS] = { GUNSHIP_AMMO[0], GUNSHIP_AMMO[1], GUNSHIP_AMMO[2] };
	float cd[GUNSHIP_GUNS] = { 0.0f, 0.0f, 0.0f };
	bool rearmed = true; // false after a sortie that fired, until the rearm finished
	int leg = 0; // inbound / returning: 0 to the final gate, 1 final, 2 roll, 3 turn round; outbound: 0 take-off roll, 1 airborne
	float leg_t = 0.0f; // seconds into the current leg
	float speed = 0.0f; // ground speed, m/s
	int kills = 0; // this sortie
	Vec2 from; // inbound: map-edge entry
	bool gunner = false; // the player sits in the gunner seat (only on station): no automatic fire
	bool present() const { return mode != HeliMode::None; }
	bool flying() const { return mode == HeliMode::Inbound || mode == HeliMode::Outbound || mode == HeliMode::OnStation || mode == HeliMode::Returning; }
};
// Air wing side table entry (Game::air_): the aircraft of one helipad or airstrip. owner = structure
// index, -1 free.
struct AirSlot {
	int owner = -1;
	AttackHeli heli;
	Gunship gunship;
};
struct GunshipShell {
	int strip = -1; // structure index of the airstrip
	int weapon = 0;
	float ox = 0.0f, oy = 0.0f, oz = 0.0f; // fired from (oz: height above the ground under it)
	float x = 0.0f, y = 0.0f; // impact point
	float t = 0.0f, flight = 1.0f; // seconds to impact, total flight
};
struct HeliCheck {
	bool ok = false;
	std::string reason;
	std::string requires_node;
	int cost = 0;
	float eta = -1.0f;
};

struct ArtyCheck {
	bool ok = false;
	std::string reason;
	std::string requires_node; // ERR_NOT_RESEARCHED
	int guns = 0;
	int ammo = 0;
	float eta = -1.0f;
	float min_m = 0.0f, max_m = 0.0f;
	int rounds = 0; // per gun, clamped (an area salvo: what is in the pod)
	bool danger = false; // rockets: own people or buildings inside the spread (allowed, but warned about)
	int launcher = 0; // rockets: vehicle id that would fire
};
const char *arty_kind_id(Kind k); // "mortar" / "howitzer" / ""
Kind arty_kind_from_id(const std::string &id); // Kind::None when unknown
const char *fire_kind_id(Kind k, ShellType t); // also "mlrs" / "mlrs_guided" / "mortar_illum" / "howitzer_illum"
Kind flare_kind_from_id(const std::string &id); // the gun of "mortar_illum" / "howitzer_illum", else Kind::None
bool rocket_type_from_id(const std::string &id, ShellType &t); // false: not a rocket mission
inline bool is_artillery(Kind k) { return k == Kind::MortarPit || k == Kind::Howitzer; }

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
	// Wall-mounted MG / CIWS: the gun sits on a sponson this far from the cell centre (metres),
	// outside the wall face; mount_in = the player flipped it to the inner face (R on an MG).
	float mount_ox = 0.0f, mount_oy = 0.0f;
	bool mount_in = false;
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
	// Building level (windmill: 0 windmill, 1 large, 2 turbine), see building_max_level().
	int level = 0;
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
	// Step 3e: motion sensor (walkers in range at the last scan, alert cooldown, seconds since the
	// last alert for the LED), radar dish angle (yaw convention), drone of a drone station.
	int sensor_count = 0;
	float sensor_cooldown = 0.0f;
	float sensor_alert_t = 1e9f;
	float dish = 0.0f;
	float sweep = 0.0f; // radar: seconds into the current sweep
	DroneState drone;
	// Step 3f: a vehicle holds this gate open (seconds left); veh_opened = it was closed before.
	float veh_hold = 0.0f;
	bool veh_opened = false;
	// Artillery: gun state (mortar pit / howitzer).
	ArtyState arty;
	// Air wing: slot of a helipad's attack helicopter / an airstrip's gunship in Game's side table
	// (Game::heli_of / gunship_of), -1 none. Kept off Structure so wall cells do not carry ~170 bytes.
	int air = -1;

	bool alive() const { return kind != Kind::None; }
	CellPos cell() const { return CellPos{ x, y }; }
	// Footprint centre in metres (core space).
	Vec2 center() const {
		return Vec2{ (static_cast<float>(x) + 0.5f * static_cast<float>(w)) * CELL, (static_cast<float>(y) + 0.5f * static_cast<float>(h)) * CELL };
	}
};

// A sensor or turret mounted on a wall cell (MG tower, CIWS, step 3e motion sensor): it keeps
// blocking the cell, counts as wall (tier, line of sight) and losing it breaches the wall.
inline bool is_wall_mount(const Structure &s) {
	return s.on_wall && (s.kind == Kind::MgNest || s.kind == Kind::Ciws || s.kind == Kind::MotionSensor || s.kind == Kind::Searchlight);
}

// Balance pass 7: power consumers a short grid feeds first. Everything that keeps the dead out or in
// sight: MG towers (searchlight, automatic sensors), CIWS, searchlights, gates (motors), motion
// sensors and the radar. Water pump, barracks lights, drone charging, garages, hangars and the radio
// mast wait.
inline bool is_defence_consumer(Kind k) {
	switch (k) {
		case Kind::MgNest:
		case Kind::Ciws:
		case Kind::Searchlight:
		case Kind::Gate:
		case Kind::VehicleGate:
		case Kind::MotionSensor:
		case Kind::RadarTower:
			return true;
		default:
			return false;
	}
}

struct GameEvent {
	enum Type {
		DayStarted,
		NightStarted,
		WallBreached,
		StructureDestroyed,
		OutOfAmmo,
		OutOfFuel,
		PowerShort, // balance pass 7: a = unfed consumers, b = of which defences, kind = first unfed (a defence if any)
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
		SquadPromoted, // a = squad id, b = new experience level
		SensorAlert, // step 3e: cell, a = count
		MineBlast, // cell, a = kills
		DroneReport, // cell = station, f = x, g = y (metres), a = count
		RoamingHordeSpawned,
		AerostatArrived,
		VehicleArrived, // step 3f: a = vehicle id
		VehicleLost, // a = vehicle id, name
		VehicleOrderDone, // a = vehicle id, key = order
		SupplyRatingUp, // balance pass 1: a = new command rating, key = reason
		SurvivorTurnedAway, // balance pass 2: no free bed for an arrival
		AirSupportInbound, // air support: key = kind ("lure_drop" / "bomb_run"), f = eta (game seconds)
		DecoyDropped, // f = x, g = y (metres)
		BombBlast, // one bomb (FX only): f = x, g = y, a = kills, key = "" scout bomb or the jet kind
		BombRunDone, // both bombs down: a = kills, f = x, g = y (the target)
		JetStrikeDone, // jet strike: last bomb down: key = kind, a = kills, f = x, g = y (the target)
		ClearingDone, // forest clearing queue empty: a = cells cleared, b = materials back (wood)
		TrenchDug, // trench queue empty: a = cells dug since it last ran empty
		// key = fire kind id ("mortar" / "howitzer" / "mlrs" / "mlrs_guided"), kind = gun kind (None: rockets)
		ArtilleryFired, // f = x, g = y (gun centre), a = structure index (rockets: vehicle id)
		ArtilleryImpact, // a = kills, f = x, g = y
		FireMissionDone, // a = kills, f = x, g = y (the target)
		HeliArrived, // cell = helipad origin
		HeliOrderDone, // cell = helipad origin, key = order, a = kills
		HeliRocket, // f = x, g = y, a = kills (impact)
		GunshipArrived, // cell = airstrip origin
		GunshipFired, // key = weapon id, f = x, g = y (aircraft), a = airstrip structure index
		GunshipImpact, // key = weapon id, f = x, g = y, a = kills
		StationClaimed, // petrol station: a = index, f = x, g = y (metres)
		FuelRunEnded, // a = vehicle id, b = station, key = "empty" / "dead" (could not claim) / "blocked", name
		PlantTaken, // coal plant: f = x, g = y (yard)
		PlantLost, // the dead took it back: f = x, g = y
		PylonRepaired, // a = index, b = pylons still down, f = x, g = y
		OutpostUp, // a = vehicle id, f = x, g = y, name
		OutpostFound, // the dead come for it: a = vehicle id, b = how many now, f = x, g = y, name
		TankerExploded, // with fuel aboard (after its VehicleLost): a = kills, f = x, g = y
		GunshipDone // cell = airstrip origin, a = kills (back on the strip after a sortie)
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
	const std::vector<int> &requisition_queue() const { return req_queue_; } // 0 rifle_squad, 1 sniper_team, 2 aerostat (requisition_id)
	const SupplyFlight &troop_flight() const { return troop_; }
	int troop_flight_squad_kind() const { return troop_kind_; } // kind on the flight under way (-1 none)
	const std::vector<Squad> &squads() const { return squads_; }
	const Squad *squad(int id) const;
	int soldier_count() const;
	int people() const { return static_cast<int>(survivors.size()) + soldier_count(); } // eat, sleep
	int free_beds() const; // housing - survivors - soldiers - soldiers ordered but not here yet
	OrderCheck check_order(int squad_id, const std::string &order, CellPos from, CellPos to) const;
	bool order_squad(int squad_id, const std::string &order, CellPos from, CellPos to);
	// Quick order (right-click a wall): the straight walkway run through `at` (or through a walkway
	// cell right next to it), at most `max_len` cells, centred on the click. False when none.
	bool wall_run_at(CellPos at, int max_len, CellPos &from, CellPos &to) const;
	// Stairs: a free ground cell right beside (4-neighbour) a walkway cell.
	bool stairs_site(CellPos c) const;
	bool upgrade_turret(CellPos cell); // MG tower -> automatic (research auto_turret, 60 materials)
	// Building levels (windmill): the next level of the building on `cell` (cost, research, reason).
	PlaceCheck can_upgrade_building(CellPos cell) const;
	bool upgrade_building(CellPos cell);
	// Every building of `kind` one level up (where researched), lowest level first, while materials
	// last. preview: how many and what it costs; `upgradable`: how many could go up with enough materials.
	struct LevelPreview {
		int count = 0, cost = 0, upgradable = 0, upgradable_cost = 0;
	};
	LevelPreview preview_upgrade_all(Kind kind) const;
	int upgrade_all_buildings(Kind kind);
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
	// Balance pass 1 (tests, debug): counts kills like the defences do (points, command rating).
	void debug_add_kills(int n) { if (n > 0 && n <= 1000000) { add_kills(n); } }
	// Tests that count materials, ammo or fuel exactly switch the steady income off (new_game turns it back on).
	void set_supply_line(bool on) { supply_line_on_ = on; }
	// Tests that count survivors exactly switch the arrivals off (new_game turns them back on).
	void set_survivor_arrivals(bool on) { arrivals_on_ = on; }
	// Dev/test: a squad appears at (x, y) metres now (no CP, beds or flight). Returns its id.
	int debug_spawn_squad(SquadKind kind, float x, float y);
	Squad *squad_mut(int id); // tests
	// Step 3e detection (game_detect.cpp).
	// Fog of war: the visibility grid (VIS_CELL m cells, vis_w() x vis_h(), 1 = lit), rebuilt every
	// VIS_REBUILD_S. A walker is seen when its grid cell is lit (always with fog off).
	void set_fog_of_war(bool on);
	bool fog_of_war() const { return fog_; }
	// Test option (New-game screen): RP, CP and materials never run out. On tops RP and CP up to
	// UNLIMITED_POINTS and materials to UNLIMITED_MATERIALS (storage cap ignored) now and every
	// substep; off leaves the balance as it is (new_game resets it; the next cap clamp trims materials).
	void set_unlimited_points(bool on);
	bool unlimited_points() const { return unlimited_points_; }
	// Creative mode, set right after new_game (which turns it off). On: unlimited points and materials, all
	// research done, ammo, fuel, food and water at their caps, beds and people for everything, the command
	// post takes no damage. Hordes, the roaming horde and wanderers stay away until switched on.
	void set_creative(bool on);
	bool creative() const { return creative_; }
	void set_creative_hordes(bool on) { creative_hordes_ = creative_ && on; }
	bool hordes_on() const { return !creative_ || creative_hordes_; }
	int creative_horde(int count); // sends a horde now, day or night; returns how many come
	int creative_clear_dead(); // takes every walker off the map; returns how many
	bool walker_seen(size_t i) const {
		if (!fog_) {
			return true;
		}
		int gx = static_cast<int>(horde.x[i] * (1.0f / VIS_CELL)), gy = static_cast<int>(horde.y[i] * (1.0f / VIS_CELL));
		gx = gx < 0 ? 0 : (gx >= vis_w_ ? vis_w_ - 1 : gx);
		gy = gy < 0 ? 0 : (gy >= vis_h_ ? vis_h_ - 1 : gy);
		return vis_w_ > 0 && vis_[static_cast<size_t>(gy * vis_w_ + gx)] != 0;
	}
	bool point_seen(float x, float y) const;
	const std::vector<uint8_t> &vis_grid() const { return vis_; }
	int vis_w() const { return vis_w_; }
	int vis_h() const { return vis_h_; }
	uint32_t vis_version() const { return vis_version_; } // bumped per rebuild
	int seen_walkers() const { return seen_walkers_; } // at the last rebuild
	// Forces a visibility rebuild now (tests; also after set_fog_of_war).
	void rebuild_visibility();
	const std::vector<Contact> &contacts() const { return contacts_; }
	// Drones.
	bool drone_investigate(CellPos station, float x, float y, std::string *reason = nullptr);
	// The same checks as drone_investigate without the order (click-tool preview).
	bool can_drone_investigate(CellPos station, float x, float y, std::string *reason = nullptr) const;
	bool drone_recall(CellPos station);
	bool set_drone_auto(CellPos station, bool on);
	bool set_drone_auto_radar(CellPos station, bool on);
	int drones_flying() const;
	// An outpost: its radar range, and from how far the dead find it right now (m).
	float outpost_radar_range() const { return OUTPOST_RADAR * (research_done(Research::RadarRange) ? RADAR_RANGE_MULT : 1.0f); }
	float outpost_notice_range(const Vehicle &v) const;
	float radar_range() const { return RADAR_RANGE * (research_done(Research::RadarRange) ? RADAR_RANGE_MULT : 1.0f); }
	// Building levels: range of one radar tower at its level (radar_range() x level multiplier).
	float radar_range(const Structure &s) const {
		return radar_range() * RADAR_LEVEL_RANGE[s.level < 0 ? 0 : (s.level > BUILDING_LEVEL_MAX ? BUILDING_LEVEL_MAX : s.level)];
	}
	int radar_towers() const;
	// Balance pass 1: steady materials income (see SUPPLY_LINE_PER_MIN).
	int command_rating() const { return command_rating_; }
	int rating_kills() const { return rating_kills_; } // kills towards the next rating level
	int supply_depots() const;
	float supply_line_per_min() const { return SUPPLY_LINE_PER_MIN + RATING_PER_LEVEL_PER_MIN * static_cast<float>(command_rating_); }
	float depots_per_min() const { return DEPOT_PER_MIN * static_cast<float>(std::min(DEPOT_MAX, supply_depots())); }
	float materials_per_min() const { return supply_line_per_min() + depots_per_min(); }
	// Balance pass 4: steady ammo income + a 10:00 drop that grows by day.
	float ammo_line_per_min() const { return AMMO_LINE_PER_MIN + AMMO_PER_RATING_PER_MIN * static_cast<float>(command_rating_); }
	float ammo_depots_per_min() const { return AMMO_DEPOT_PER_MIN * static_cast<float>(std::min(DEPOT_MAX, supply_depots())); }
	float ammo_per_min() const { return ammo_line_per_min() + ammo_depots_per_min(); }
	int supply_ammo_today() const { return std::min(SUPPLY_AMMO_MAX, SUPPLY_AMMO + SUPPLY_AMMO_PER_DAY * std::max(0, clock.day - 1)); }
	// Balance pass 6: the same for fuel (litres).
	float fuel_line_per_min() const { return FUEL_LINE_PER_MIN + FUEL_PER_RATING_PER_MIN * static_cast<float>(command_rating_); }
	float fuel_depots_per_min() const { return FUEL_DEPOT_PER_MIN * static_cast<float>(std::min(DEPOT_MAX, supply_depots())); }
	float fuel_per_min() const { return fuel_line_per_min() + fuel_depots_per_min(); }
	float supply_fuel_today() const { return std::min(SUPPLY_FUEL_MAX, SUPPLY_FUEL + SUPPLY_FUEL_PER_DAY * static_cast<float>(std::max(0, clock.day - 1))); }
	// Balance pass 2: survivor flow (see SURVIVORS_PER_DAY).
	int radio_masts() const; // powered ones count for arrivals and noise
	int radio_masts_on() const;
	float survivors_per_day() const; // before the food / death penalties
	float survivors_expected_today() const { return arrivals_expected_; }
	int arrivals_left_today() const { return static_cast<int>(arrival_times_.size()); }
	int turned_away_today() const { return turned_away_day_ == clock.day ? turned_away_ : 0; }
	// Minefields (rectangle from..to, max MINE_RECT_MAX cells a side).
	MineCheck can_place_mines(CellPos from, CellPos to) const;
	int place_mines(CellPos from, CellPos to);
	MineCheck can_rearm_mines(CellPos from, CellPos to) const;
	int rearm_mines(CellPos from, CellPos to);
	int clear_mines(CellPos from, CellPos to); // returns cells cleared (armed refund 50 %)
	// 0 none, 1 armed, 2 spent; per map cell.
	uint8_t mine_at(int cell) const { return cell >= 0 && static_cast<size_t>(cell) < mines_.size() ? mines_[static_cast<size_t>(cell)] : 0; }
	const std::vector<uint8_t> &mines() const { return mines_; }
	uint32_t mines_version() const { return mines_version_; }
	int mines_armed() const { return mines_armed_; }
	int mines_spent() const { return mines_spent_; }
	const std::vector<MineBlast> &mine_blasts() const { return blasts_; }
	// Air support (game_air.cpp): kind "lure_drop" / "bomb_run", target (x, y) in metres.
	AirCheck can_air_support(const std::string &kind, float x, float y) const;
	bool air_support(const std::string &kind, float x, float y);
	const ScoutFlight &scout_flight() const { return scout_; }
	float air_support_cooldown() const { return air_cooldown_; } // seconds left after the last landing
	// Jet strikes (game_jet.cpp): kinds "heavy_bomb_run" / "fuel_air_bomb" through can_air_support / air_support.
	const JetFlight &jet_flight() const { return jet_; }
	const std::vector<JetBomb> &jet_bombs() const { return jet_bombs_; } // falling
	float jet_cooldown() const { return jet_cooldown_; }
	float jet_eta() const; // game seconds to the first impact while inbound, else 0
	float jet_noise() const { return jet_noise_t_ > 0.0f ? NOISE_JET : 0.0f; } // at the target (not base noise)
	Vec2 jet_noise_at() const { return jet_noise_at_; }
	float scout_eta() const; // inbound: game seconds to the drop, else 0
	const std::vector<Lure> &lures() const { return lures_; } // decoys (decoy == true) and bomb sites
	// Artillery (game_artillery.cpp): kind "mortar" / "howitzer" / "mlrs" / "mlrs_guided", target (x, y) in metres, rounds per gun.
	ArtyCheck can_fire_mission(const std::string &kind, float x, float y, int rounds) const;
	ArtyCheck fire_mission(const std::string &kind, float x, float y, int rounds);
	int cease_fire(const std::string &kind); // "" = all kinds; guns stopped
	const std::vector<Shell> &shells() const { return shells_; }
	const std::vector<Flare> &flares() const { return flares_; } // illumination: burning now
	bool in_flare(float x, float y) const; // under a burning flare (night only)
	int flares_out() const; // ordered + in the air + burning (at most FLARES_MAX)
	// Air wing (game_heli.cpp): `cell` = any cell of the helipad.
	HeliCheck can_request_heli(CellPos cell) const;
	HeliCheck request_heli(CellPos cell);
	HeliCheck can_heli_order(CellPos cell, const std::string &order, float x, float y) const;
	HeliCheck heli_order(CellPos cell, const std::string &order, float x, float y);
	int helipads_built() const; // built helipads (helipads() is the bunker roof pad)
	// Structure indices of every built helipad, in index order (cached on structures_version).
	const std::vector<int> &heli_pads() const;
	// The chin gun's pick (public for the tests): nearest live walker within AHELI_GUN_RANGE, -1 none.
	int heli_gun_target(float x, float y) const;
	int horde_alive_in_box(float x, float y, float radius) const; // live walkers in the horde.query box
	const std::vector<HeliRocket> &heli_rockets() const { return heli_rockets_; }
	float heli_noise() const;
	// Air wing state of a helipad (attack helicopter) / an airstrip (gunship), held in a small side
	// table (one entry per helipad / airstrip). Any other structure reads as "none" (mode None); the
	// non-const forms give a scratch value for those (writes go nowhere).
	const AttackHeli &heli_of(const Structure &s) const;
	AttackHeli &heli_of(Structure &s);
	const Gunship &gunship_of(const Structure &s) const;
	Gunship &gunship_of(Structure &s);
	// Index overloads: an index outside `structures` reads as "no aircraft" (the scratch slot).
	bool struct_index_ok(int si) const { return si >= 0 && static_cast<size_t>(si) < structures.size(); }
	const AttackHeli &heli_of(int si) const { return struct_index_ok(si) ? heli_of(structures[static_cast<size_t>(si)]) : air_none_.heli; }
	AttackHeli &heli_of(int si) {
		if (!struct_index_ok(si)) {
			air_none_ = AirSlot();
			return air_none_.heli;
		}
		return heli_of(structures[static_cast<size_t>(si)]);
	}
	const Gunship &gunship_of(int si) const { return struct_index_ok(si) ? gunship_of(structures[static_cast<size_t>(si)]) : air_none_.gunship; }
	Gunship &gunship_of(int si) {
		if (!struct_index_ok(si)) {
			air_none_ = AirSlot();
			return air_none_.gunship;
		}
		return gunship_of(structures[static_cast<size_t>(si)]);
	}
	size_t air_slots() const { return air_.size(); } // side table size (tests)
	// Air wing (game_gunship.cpp): `cell` = any cell of the airstrip. Checks reuse HeliCheck.
	HeliCheck can_request_gunship(CellPos cell) const;
	HeliCheck request_gunship(CellPos cell);
	HeliCheck can_gunship_order(CellPos cell, const std::string &order, float x, float y) const;
	HeliCheck gunship_order(CellPos cell, const std::string &order, float x, float y);
	// Gunner seat (part 2): take (on) / leave (off) the seat; on only while on station. Returns
	// whether the seat is now as asked (false: no gunship, not on station, game over).
	bool gunship_gunner(CellPos cell, bool on);
	// Manned fire of one gun ("g25" / "g40" / "h105") at a ground point; eta = shell flight time.
	HeliCheck gunship_fire(CellPos cell, const std::string &weapon, float x, float y);
	int airstrips_built() const;
	// Structure indices of every built airstrip, in index order (cached on structures_version).
	const std::vector<int> &airstrips() const;
	// The structure index of the airstrip with a gunship, -1 none.
	int gunship_strip() const;
	// Where the gunship parks (apron end) and its parked heading (nose down the strip).
	Vec2 airstrip_apron(const Structure &s, float *yaw = nullptr) const;
	// A gun's pick (public for the tests): walker slot within GUNSHIP_ZONE_R of (cx, cy), -1 none.
	int gunship_target(int weapon, float cx, float cy) const;
	const std::vector<GunshipShell> &gunship_shells() const { return gunship_shells_; }
	float gunship_noise() const;
	bool target_spotted(float x, float y) const; // seen, or inside a contact ring (+ margin)
	// Coal plant and the old high-voltage line (game_plant.cpp); pylons in the order of terrain.pylons.
	const PlantSite &plant() const { return plant_; }
	const std::vector<PylonSite> &pylons() const { return pylons_; }
	int plant_dead() const { return plant_.garrison + plant_.awake; }
	// Why the plant cannot be started or switched on: "" ok, ERR_NO_PLANT, ERR_PLANT_NOT_HELD, ERR_NOT_RESEARCHED,
	// ERR_NO_MATERIALS (the first start).
	const char *check_plant() const;
	bool set_plant(bool on); // the first time on costs PLANT_START_COST
	bool plant_connected() const { return plant_connected_; } // a consumer or battery of ours hangs on its grid
	float plant_kw() const { return plant_kw_; } // what it delivers right now
	void debug_take_plant(); // tests, dev: ours at once, line repaired
	// Petrol stations (game_petrol.cpp); same order as terrain.stations.
	const std::vector<PetrolSite> &petrol_sites() const { return petrol_; }
	PetrolSite &petrol_site_mut(int i) { return petrol_[static_cast<size_t>(i)]; } // tests
	int petrol_station_near(float x, float y, float r = STATION_PICK_R) const; // nearest within r, -1 none
	int petrol_tankers(int station) const; // tankers on a run to it
	float mlrs_noise() const { return NOISE_MLRS * mlrs_noise_; }
	Vec2 launch_point(const Vehicle &v) const; // where it would fire from: its apron when it is in a bay
	static bool launcher_standing(const Vehicle &v); // not driving anywhere
	float arty_noise() const { return NOISE_ARTILLERY * arty_noise_; }
	static float arty_min_m(Kind k) { return k == Kind::Howitzer ? HOWITZER_MIN_M : MORTAR_MIN_M; }
	static float arty_max_m(Kind k) { return k == Kind::Howitzer ? HOWITZER_MAX_M : MORTAR_MAX_M; }
	static float arty_reload_s(Kind k, int crew);
	static float arty_flight_s(Kind k, float d);
	// Forest clearing (game_clearing.cpp): rectangle from..to, max CLEAR_RECT_MAX cells a side, any
	// order, clipped to the map. Only forest cells without a mark or a mine count and pay CLEAR_COST.
	ClearCheck can_mark_clearing(CellPos from, CellPos to) const;
	int mark_clearing(CellPos from, CellPos to); // cells queued (0: refused, nothing paid)
	int cancel_clearing(CellPos from, CellPos to); // marked cells taken off the queue, CLEAR_COST back each
	// 0 none, 1 marked (queued or being felled), 2 cleared by the tool (stumps); per map cell.
	uint8_t clearing_at(int cell) const {
		return cell >= 0 && static_cast<size_t>(cell) < clearing_.size() ? clearing_[static_cast<size_t>(cell)] : 0;
	}
	int clearing_queued() const { return static_cast<int>(clear_queue_.size()); }
	int clearing_working() const { return clear_working_; } // crew members felling in the last substep
	float clearing_rate() const; // cells per in-game hour right now (0 at night or without crew)
	bool clearing_active(int cell) const; // a crew member is on this marked cell
	float clearing_progress(int cell) const; // 0..1 for a marked cell, else 0
	// Queue order (cells); the first clearing_working() reachable ones are being felled.
	template <typename F>
	void for_each_clearing(F f) const {
		for (const ClearJob &j : clear_queue_) {
			f(j.cell, j.work / CLEAR_S_PER_CELL);
		}
	}
	uint32_t clearing_version() const { return clearing_version_; } // marks added / removed / done
	// Cells cleared by the tool in the order they were felled, and the number of batches pushed to
	// trees_version (renderer: per-chunk tree / grass rebuilds and stumps instead of a full rebuild).
	const std::vector<int> &cleared_cells() const { return cleared_cells_; }
	size_t cleared_flushed() const { return clear_flushed_; }
	uint32_t clear_flushes() const { return clear_flushes_; }
	// Trenches (game_trench.cpp): rectangle from..to, max TRENCH_RECT_MAX cells a side, any order,
	// clipped to the map. Only open ground counts (trench_site_ok) and pays TRENCH_COST.
	TrenchCheck can_mark_trench(CellPos from, CellPos to) const;
	int mark_trench(CellPos from, CellPos to); // cells queued (0: refused, nothing paid)
	// Marked cells leave the queue (TRENCH_COST back each); dug cells in the rectangle are filled in
	// (free, no refund; walkers trapped there climb out). Returns marks cancelled + cells filled in.
	int cancel_trench(CellPos from, CellPos to);
	bool trench_site_ok(int cell) const; // open ground a trench may be marked on (ignores the current mark)
	// Gate placement: a marked or dug trench cell within TRENCH_GATE_KEEP of the footprint (ERR_TRENCH_AT_GATE).
	bool trench_near_gate_site(int x0, int y0, int fw, int fh) const;
	// 0 none, 1 marked (queued or being dug), 2 dug; per map cell.
	uint8_t trench_at(int cell) const {
		return cell >= 0 && static_cast<size_t>(cell) < trench_.size() ? trench_[static_cast<size_t>(cell)] : 0;
	}
	// Fill of a dug cell: trapped walkers (alive) plus bodies, 0..TRENCH_FILL. Bridged at TRENCH_FILL.
	int trench_fill(int cell) const {
		return cell >= 0 && static_cast<size_t>(cell) < trench_fill_.size() ? trench_fill_[static_cast<size_t>(cell)] : 0;
	}
	int trench_live(int cell) const { // live walkers trapped in the cell
		return cell >= 0 && static_cast<size_t>(cell) < trench_live_.size() ? trench_live_[static_cast<size_t>(cell)] : 0;
	}
	bool trench_bridged(int cell) const { return trench_at(cell) == 2 && trench_fill(cell) >= TRENCH_FILL; }
	int trench_queued() const { return static_cast<int>(trench_queue_.size()); }
	int trenches_dug() const { return static_cast<int>(trench_cells_.size()); }
	int trench_trapped() const { return trench_trapped_; } // live walkers in trenches (last horde update)
	int trench_working() const { return trench_working_; } // crew members digging in the last substep
	bool trench_active(int cell) const; // a crew member is on this marked cell
	float trench_progress(int cell) const; // 0..1 for a marked cell, else 0
	template <typename F>
	void for_each_trench_job(F f) const {
		for (const TrenchJob &j : trench_queue_) {
			f(j.cell, j.work / TRENCH_S_PER_CELL);
		}
	}
	const std::vector<int> &trench_cells() const { return trench_cells_; } // dug cells (any order)
	uint32_t trench_version() const { return trench_version_ + trench_fill_ver_; } // marks, digs, fill changes
	uint32_t trench_layout_version() const { return trench_version_; } // marks, digs, fill-ins (not fill)
	uint32_t trench_fill_version() const { return trench_fill_ver_; } // the fill of a dug cell changed
	uint32_t trench_dug_version() const { return trench_route_ver_; } // the set of dug cells changed
	int debug_dig_trench(CellPos from, CellPos to); // tests / bench: dig open ground in the rectangle now, free
	Vec2 air_entry(float x, float y) const; // nearest map-edge point to (x, y): where the scout comes in
	// Tests: the roam slot's lure id (0 = an ordinary roaming group or free) and current target point.
	int roam_lure(int slot) const { return slot >= 0 && slot < ROAM_SLOTS && roam_[slot].active ? roam_[slot].lure_id : 0; }
	Vec2 roam_target(int slot) const;
	Vec2 base_center() const { return cp_center(); } // centre of the post / bunker footprint (metres)
	// Aerostat.
	const AerostatState &aerostat() const { return aerostat_; }
	bool move_aerostat(float x, float y);
	// Roaming horde.
	int roaming_walkers() const;
	float roam_time() const { return roam_time_; } // clock minutes of today's roaming horde, -1 none
	// Dev/test: spawn a roaming horde of n walkers now; returns how many appeared.
	int debug_spawn_roaming(int n);
	// Dev/test: an aerostat appears at (x, y) now (inflating), as if delivered.
	void debug_spawn_aerostat(float x, float y);
	// Step 3f roads (game_roads.cpp). kind "path" / "road"; snapped line like walls.
	RoadCheck can_place_road(CellPos from, CellPos to, const std::string &kind) const;
	int place_road(CellPos from, CellPos to, const std::string &kind);
	RoadCheck can_remove_road(CellPos from, CellPos to) const;
	int remove_road(CellPos from, CellPos to); // player roads only (map roads stay); refunds nothing
	// 0 none, 1 path, 2 road: player roads, map roads (2) and bridges (2). Gates are not roads here.
	int road_at(int cell) const;
	const std::vector<uint8_t> &roads() const { return roads_; } // player-laid only (renderer)
	uint32_t roads_version() const { return roads_version_; }
	int road_cells() const { return road_cells_; } // player-laid cells
	// Vehicle buildings: road / path / gate cell within ROAD_ACCESS_RANGE in front of the door side.
	bool road_access(Kind k, CellPos cell, int rotation) const;
	// Step 3f playtest: top-left cell of a vehicle gate placed with its middle cell at `middle`.
	static CellPos vehicle_gate_origin(CellPos middle, int rotation);
	// Step 3f vehicles (game_vehicles.cpp).
	const std::vector<Vehicle> &vehicles() const { return vehicles_; }
	const Vehicle *vehicle(int id) const;
	Vehicle *vehicle_mut(int id); // tests
	int vehicle_count() const; // delivered and not destroyed
	int vehicles_out() const; // delivered, alive and not on the base side
	std::vector<std::string> convoy_queue() const; // requisition ids of convoys on the way
	int vehicle_crew() const; // crew of delivered, alive vehicles (they count as soldiers)
	VehicleOrderCheck check_vehicle_order(int id, const std::string &order, Vec2 a, Vec2 b) const;
	bool order_vehicle(int id, const std::string &order, Vec2 a, Vec2 b);
	bool set_vehicle_lights(int id, bool on);
	// Bay point (metres) and parked yaw of bay `bay` of a garage / hangar; apron = outside the door.
	Vec2 bay_point(const Structure &s, int bay, float *yaw = nullptr) const;
	Vec2 apron_point(const Structure &s, int bay) const;
	// Playtest: where a vehicle without a free bay parks: further out than the apron, so the bays can still
	// be driven in and out of.
	Vec2 apron_park_point(const Structure &s, int bay) const;
	bool bay_fits(const Structure &s, VehicleKind k) const;
	int bay_vehicle(int structure, int bay) const; // vehicle id parked in / assigned to the bay, 0 none
	float bay_repair(int structure, int bay) const; // 0..1 HP of the vehicle in that bay, -1 none
	std::vector<int> apron_vehicles(int structure) const; // playtest: ids parked on its apron (no free bay)
	// Vehicle passability / A* cost of a map cell (< 0 = impassable). own = home building index.
	// wide: an APC / tank (veh_wide): normal gates and the outer cells of a vehicle gate are closed to it.
	float veh_cell_cost(int cell, int own, bool wide = false) const;
	float veh_speed_factor(const Vehicle &v, int cell) const;
	// Grid A* (8-neighbour) from a point to a goal cell; route = cells after the start. false: no route.
	// Routes never pass through buildings: `own` only applies to the goal check (callers pass -1; bays are
	// entered and left by a straight leg from the apron).
	// wide: see veh_cell_cost. avoid: cells that cost VEH_AVOID_PENALTY extra (a blocking vehicle), or null.
	// tracked: a tank, which drives through forest (TANK_FOREST_SPEED) instead of around it.
	bool veh_route(float sx, float sy, int goal, int own, std::vector<int32_t> &route, bool wide = false, const std::vector<int32_t> *avoid = nullptr,
			bool tracked = false) const;
	// Step 3f playtest: the apron cell of a bay (2 cells out in front of its door, -1 off the map) and whether
	// a vehicle can drive out: the cells 1 and 2 in front of every bay door are drivable and the apron
	// connects to the post or the map edge. For placement (s need not exist yet).
	int bay_apron_cell(const Structure &s, int bay) const;
	bool vehicle_exit_ok(const Structure &s) const;
	// Hull fix round: one of the two cells straight in front of a garage / hangar bay door (kept clear:
	// only roads may go there; structures are refused with ERR_BLOCKS_EXIT, mines skip it).
	bool bay_exit_cell(int cell) const;
	// Bay fix: the garage / hangar whose footprint holds (x, y), -1 none; its bay nearest (x, y) across the doors.
	int bay_building_at(float x, float y) const;
	int nearest_bay(const Structure &s, float x, float y) const;
	// Bay fix: where a vehicle's route starts. In its bay, or standing anywhere inside a garage / hangar
	// footprint, it first drives straight out to that bay's apron cell (first = that cell, else -1).
	Vec2 veh_route_start(const Vehicle &v, int *first = nullptr) const;
	// Dev/test: a vehicle appears at (x, y) now, delivered (crew, no CP, no queue). Returns its id.
	int debug_spawn_vehicle(VehicleKind k, float x, float y);
	Vec2 convoy_entry() const; // map-edge point convoys start from
	Vec2 post_parking_point() const; // where vehicles without a bay park (in front of the post)
	bool veh_reachable(Vec2 from, Vec2 to, bool wide = false) const; // a vehicle route exists (cached components, no search)
	bool bay_reachable(Vec2 from, const Structure &s, int bay, bool wide) const; // its apron cell, from a point
	bool vehicle_engine_on(const Vehicle &v) const; // noise and idle fuel (off in a bay, parked home, silent watch)
	int attractor_count() const { return static_cast<int>(attractors_.size()); } // tests
	// Smoke in the simulation (game_smoke.cpp): the cloud pool (debug getter for tests / dev overlay).
	const SmokeField &smoke() const { return smoke_; }
	// Tests / dev: a free cloud now (returns the slot, -1 none).
	int debug_smoke(float x, float y, float r, float density, float life) { return smoke_.spawn(x, y, r, density, life, SmokeKind::Bank, 0.0f); }
	void debug_smoke_event(const GameEvent &e) { smoke_from_event(e); } // tests: the event -> cloud table
	bool debug_drawn_to_light(float x, float y) const { return attractor_near(x, y); } // tests: jog pull at a point
	// Line of fire / sight through smoke: optical depth, and whether it stops a new target.
	float smoke_depth(float ax, float ay, float bx, float by) const { return smoke_.any() ? smoke_.depth(ax, ay, bx, by) : 0.0f; }
	bool smoke_blocks(float ax, float ay, float bx, float by) const { return smoke_.blocks(ax, ay, bx, by); }
	// A walker / point hidden from eyes by dense smoke (fog of war, drones).
	bool smoke_hides(float x, float y) const { return smoke_.any() && smoke_.point_depth(x, y) >= SMOKE_BLOCK; }
	uint32_t astar_runs() const { return astar_runs_; } // tests / bench: A* searches since new_game
	// Tests / dev: the terrain was edited directly (cells, heights, bridges): drop the cached vehicle cost
	// grid. In-game edits (roads, cleared forest, structures, mines) are tracked by version counters.
	void invalidate_vehicle_grid() { veh_static_ok_ = false; }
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
	void skip_to_day();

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
		int tent_count = 0; // tents of any level (building levels: beds per tent differ)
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
	// Generator capacity online: GENERATOR_KW per connected generator while there is fuel (not the draw).
	float power_produced() const { return power_produced_; }
	float power_demand() const { return power_demand_; }
	// Balance pass 7: consumers on a grid that could not feed them this step.
	int power_unfed() const { return power_unfed_; }
	bool water_pumps_idle() const { return water_pumps_idle_; } // balance pass 8: store full, electric pumps stopped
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
	// Power node -> structure index; not a structure: -1 the coal plant, -2 - i pylon i of the old line.
	std::vector<int32_t> power_node_struct;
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
	Vec2 cp_center() const; // centre of the post / bunker footprint (metres); public: base_center()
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
	// Stairs (the only way onto a wall): walkway networks (8-connected walkway cells) and the stairs
	// that serve them, rebuilt lazily with the structures, wall tiers and the soldier field.
	struct StairsEntry {
		int cell = -1; // the stairs' ground cell
		int wall = -1; // the walkway cell they lead onto
		int comp = -1; // its walkway network
	};
	void ensure_stairs() const;
	int walk_comp(int cell) const; // walkway network of a cell, -1 none
	// Nearest stairs entry (to x, y) serving the walkway network of `cell`, -1 none.
	int nearest_stairs(int cell, float x, float y) const;
	// Walkway cells from `from` to `to` along the wall (8-neighbours, both included), false if cut.
	bool walkway_route(int from, int to, std::vector<int32_t> &out) const;
	// Getting off the wall by the stairs; true while still on the way down (the soldier is busy).
	bool soldier_descend(Soldier &so, float dt);
	// Moves along so.wpath; true while cells are left.
	bool soldier_walk_wpath(Soldier &so, float dt);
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
	// Unit normal of the wall through `c` pointing away from the command post (flip: the inner
	// side). Corners and T-joins take the diagonal away from the post.
	Vec2 wall_outward(CellPos c, bool flip) const;
	// Puts a wall-mounted MG or CIWS on its sponson: pivot offset outward, arc centred on it.
	void mount_setup(Structure &s);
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
	void noise_parts_3e(float &drones, float &mines) const;
	// Step 3f roads and vehicles (game_roads.cpp, game_vehicles.cpp)
	void reset_vehicles();
	void update_vehicles(float dt, float game_hours);
	void update_vehicle(Vehicle &v, float dt, float game_hours, bool night);
	void vehicle_goal(Vehicle &v, float dt);
	void vehicle_drive(Vehicle &v, float dt, bool night);
	void vehicle_weapons(Vehicle &v, float dt);
	void vehicle_contacts(Vehicle &v, float dt);
	void vehicle_separation(float dt);
	void vehicle_destroyed(Vehicle &v);
	void vehicle_parked(Vehicle &v);
	void vehicle_bay_unstick(Vehicle &v, float dt);
	bool veh_return_open(const Vehicle &v) const;
	bool vehicle_order_retry(Vehicle &v, float dt);
	void vehicle_pick_bay(Vehicle &v);
	void vehicles_building_lost(int idx);
	void vehicle_squads(float dt);
	void reset_plant();
	void update_plant(float dt);
	void plant_wake();
	void plant_sleep();
	void plant_shock(float x, float y); // a blast at x, y
	void plant_dawn();
	bool plant_company(float r) const; // own people, vehicles or aircraft within r of the yard
	void reset_petrol();
	void update_petrol(float dt);
	void update_tanker(Vehicle &v, float dt, bool night);
	bool tanker_depart(Vehicle &v);
	void tanker_go_home(Vehicle &v);
	void tanker_end_run(Vehicle &v, const char *why);
	void flush_tanker_blasts();
	bool own_people_near(Vec2 c, float r) const;
	void update_outpost(Vehicle &v, float dt);
	void outpost_deploy(Vehicle &v);
	void collect_outposts(); // posts_seen_ for this substep's update_horde
	bool outpost_on(CellPos cell, int w, int h) const; // a standing post in or right next to those cells
	int outpost_noticed(float px, float py) const; // index into posts_seen_ of the post a walker there goes for, -1 none
	bool walk_clear(float ax, float ay, float bx, float by) const; // nothing in the way on foot, straight
	// planned: check_vehicle_order's result for this order (its first leg is reused instead of searched again).
	// best_effort (convoys, returns): no route = drive to the reachable cell nearest the goal instead.
	// avoid: cells penalised in the search (playtest: around a blocking vehicle).
	bool vehicle_set_goal(Vehicle &v, float x, float y, bool in_bay, const VehicleOrderCheck *planned = nullptr, bool best_effort = false,
			const std::vector<int32_t> *avoid = nullptr);
	void rocket_hits_vehicles(float x, float y); // friendly fire of one rocket on vehicles in the open
	void vehicle_hold(Vehicle &v); // order "move" on the spot (holds there)
	// Soldiers of q who are aboard (or climbed in) get out beside v (its apron when in a bay; where they
	// are when v is null); q leaves the vehicle. Returns the point they got out at.
	Vec2 squad_off_vehicle(Squad &q, const Vehicle *v);
	int32_t veh_comp_near(float x, float y, bool wide = false) const; // routing component at / next to a point, -1 none
	int veh_nearest_reachable(float sx, float sy, float x, float y, bool wide = false) const; // drivable cell nearest (x, y) reachable from s
	// Step 3f playtest: vehicle-vehicle avoidance (game_vehicles.cpp).
	int veh_priority(const Vehicle &v) const; // higher drives on, lower yields
	bool veh_moving(const Vehicle &v) const; // has somewhere to go (not parked / holding)
	void stagger_convoys(Vehicle &fresh);
	int vehicle_pick_target(const Vehicle &v, float range, float min_range) const;
	void vehicle_splash(Vehicle &v, float x, float y, float radius, float dmg_centre, float dmg_edge);
	void deliver_convoy(int req_kind);
	void noise_parts_3f(float &vehicles, float &tank_gun) const;
	float slope_tan(int cell) const;
	int nearest_veh_cell(float x, float y, int own, int radius, bool wide = false) const;
	int heli_queue_index() const; // first requisition queue entry the troop helicopter carries, -1 none
	// Step 3e detection (game_detect.cpp)
	void reset_detect();
	void update_detect(float dt);
	void update_sensors(float dt, bool scan);
	// Power-grid pass: searchlights (game_lights.cpp): lit state, sweep, pools of light.
	void update_searchlights(float dt);
	std::vector<Vec2> light_pools_; // centres of the lit searchlight pools this step
public:
	// Centre of a searchlight's pool of light (where its beam meets the ground) in metres.
	Vec2 searchlight_pool(const Structure &s) const;
	// A point inside a lit searchlight pool (night only).
	bool in_searchlight(float x, float y) const;
	const std::vector<Vec2> &light_pools() const { return light_pools_; }
private:
	void update_drones(float dt);
	void update_radar(float dt);
	void update_aerostat(float dt);
	void update_mines(float dt);
	void update_roaming(float dt);
	// Air support (game_air.cpp).
	void reset_air();
	void update_air(float dt);
	// Artillery (game_artillery.cpp).
	void reset_artillery();
	void reset_helis();
	void reset_gunship();
	void update_gunship(float dt);
	void gunship_auto_fire(int strip, Gunship &g, float dt);
	void gunship_shoot(int strip, Gunship &g, int weapon, float x, float y);
	void gunship_fly(const Structure &s, Gunship &g, float dt);
	int airstrip_index(CellPos cell) const; // structure index of the airstrip covering the cell, -1 none
	// Live walkers within r of (x, y) (exact distance), not counting slot `skip`; stops counting at
	// `enough` (callers only ask "at least n?").
	int walkers_within(float x, float y, float r, int skip, int enough) const;
	// Nearest live walker within `range` (game_heli.cpp; heli chin gun, gunship 25 mm), -1 none.
	// slot_ties: equal distances always go to the lowest slot (else bucket order of the query box).
	int nearest_walker(float x, float y, float range, bool slot_ties) const;
	void update_helis(float dt);
	void heli_fire(int pad, AttackHeli &h, float dt);
	int helipad_index(CellPos cell) const; // structure index of the helipad covering the cell, -1 none
	void update_artillery(float dt);
	void shell_impact(const Shell &sh);
	// MLRS (game_mlrs.cpp).
	std::vector<Flare> flares_;
	ArtyCheck check_flare(Kind k, float x, float y, int *gun = nullptr) const; // gun: structure index that would fire
	ArtyCheck fire_flare(Kind k, float x, float y);
	void launch_shell(int gun, ShellType type, float tx, float ty); // ammo, reload, noise, flash, the shell and its event
	void update_flares(float dt);
	ArtyCheck check_rockets(ShellType t, float x, float y, int rounds) const;
	ArtyCheck fire_rockets(ShellType t, float x, float y, int rounds);
	bool laser_marked(float x, float y) const; // a drone, sniper team or attack helicopter marks this point
	void update_launcher(Vehicle &v, float dt);
	bool launcher_live(int mission) const; // a launcher still has rockets to send for it
	const std::vector<int> &arty_guns(); // structure indices of every gun (cached on structures_version)
	void scout_pose();
	void scout_drop();
	void drop_bomb(float x, float y);
	AirCheck can_jet_strike(AirKind k, float x, float y) const;
	bool jet_hits_own(AirKind k, float x, float y) const;
	void start_jet(AirKind k, float x, float y, float eta);
	void update_jet(float dt);
	void jet_blast(float x, float y);
	int fell_trees(float x, float y, float r); // forest cells within r -> cleared (stumps); returns cells
	void flush_jet_trees(); // this strike's felled cells -> trees_version / flow field, once
	// Own structures / people / vehicles in any of n blasts (one pass; bomb_run and the jet strikes).
	bool own_in_blasts(const Vec2 *p, int n, float struct_r, float hurt_r) const;
	void add_lure(float x, float y, float life, float pull, bool decoy);
	void lure_scan(Lure &l);
	void end_lure(const Lure &l);
	int take_roam_slot(int lure_id, float x, float y);
	bool bomb_hits_own(float x, float y) const; // ERR_BOMB_HITS_OWN: own structures / people / vehicles in the blast
	bool loud_near(float px, float py) const; // attractor_near without the lure points (they never release a roamer)
	void update_contacts(float dt);
	void detonate(int cell);
	int blast_damage(float px, float py, float kill_r, float hurt_r, float hurt_dmg, bool falloff, float struct_r, float struct_dmg,
			const char *death_key);
	// Walkers only: dead within kill_r, hurt_dmg (falling off to 0 at hurt_r when falloff) out to
	// hurt_r. Counts the kills (add_kills) and returns them. Shared by blast_damage and artillery.
	int walker_blast(float px, float py, float kill_r, float hurt_r, float hurt_dmg, bool falloff);
	void add_contact(ContactSource src, float x, float y, int count, bool roaming = false);
	void add_drone_alert(float x, float y, int kind);
	void drone_takes_alerts(Structure &s);
	void drone_report(Structure &s);
	float drone_trip_s(const DroneState &d, Vec2 home, float x, float y, bool hover) const;
	bool drone_spot_handled(float x, float y) const;
	void cluster_walkers();
	void merge_groups();
	bool contact_in_sight(const Contact &c) const;
	bool walkers_near(float x, float y, float r) const;
	bool spawn_roaming(int n); // false: no free roam slot (nothing spawned, no RNG used)
	void detect_dusk();
	void detect_dawn();
	void deliver_aerostat();
	bool mine_rect(CellPos from, CellPos to, int &x0, int &y0, int &x1, int &y1, std::string &reason) const;
	bool dead_near_rect(int x0, int y0, int x1, int y1) const;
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
	// Materials to take structure s (wall or gate) from its tier to `tier`.
	int upgrade_diff(const Structure &s, int tier) const;
public:
	// Max HP of a gate of kind k at wall tier `tier` (reinforced gates research included).
	float gate_max_hp(Kind k, int tier) const;
private:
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
	// Balance pass 1: command rating, kills towards its next level, materials income not yet whole.
	int command_rating_ = 0;
	int rating_kills_ = 0;
	float materials_acc_ = 0.0f;
	float ammo_acc_ = 0.0f;
	float fuel_acc_ = 0.0f; // balance pass 6
	bool supply_line_on_ = true;
	// Balance pass 2: today's survivor arrivals (clock minutes, unsorted) and what was planned.
	std::vector<float> arrival_times_;
	Rng arrival_rng_{ 1 }; // own stream: arrivals do not shift the economy RNG
	float arrivals_expected_ = 0.0f;
	bool arrivals_on_ = true;
	int turned_away_ = 0, turned_away_day_ = 0;
	void schedule_arrivals(float from_min);
	void survivor_arrival();
	float noise_radio() const;
	// Forest clearing (game_clearing.cpp).
	struct ClearJob {
		int cell = 0;
		float work = 0.0f; // game seconds of felling done
	};
	std::vector<ClearJob> clear_queue_; // order of ordering
	std::vector<uint8_t> clearing_; // per cell, see clearing_at
	std::vector<int> clear_targets_; // cells picked with the repair targets (crew left over)
	size_t clear_pick_from_ = 0; // round-robin start for add_clear_targets (dead near one block must not stall the rest)
	std::vector<int> cleared_cells_;
	size_t clear_flushed_ = 0; // cleared_cells_ already pushed to trees_version / the flow field
	float clear_flush_timer_ = 0.0f;
	bool tank_felled_ = false; // trees flattened by a tank wait for the timed flush (no rebuild per cell)
	void tank_flatten(float x, float y); // forest under a tank at (x, y) metres -> grass with stumps
	int clear_working_ = 0;
	int clear_done_cells_ = 0, clear_done_wood_ = 0; // since the queue last ran empty (ClearingDone)
	uint32_t clearing_version_ = 0, clear_flushes_ = 0;
	void reset_clearing();
	void pick_clear_targets(size_t slots);
	void add_clear_targets(size_t slots);
	void update_clearing(float dt);
	void finish_clearing(size_t job);
	void flush_clearing();
	void clearing_emptied();
	float noise_clearing() const;
	// Trenches (game_trench.cpp).
	struct TrenchJob {
		int cell = 0;
		float work = 0.0f; // game seconds of digging done
	};
	std::vector<TrenchJob> trench_queue_; // order of ordering
	std::vector<uint8_t> trench_; // per cell, see trench_at
	std::vector<uint8_t> trench_fill_, trench_live_; // per cell, see trench_fill / trench_live
	std::vector<int> trench_cells_; // dug cells
	std::vector<int> trench_targets_; // cells picked with the repair targets (crew left over)
	size_t trench_pick_from_ = 0;
	int trench_working_ = 0, trench_trapped_ = 0, trench_done_cells_ = 0;
	float trench_decay_acc_ = 0.0f;
	uint32_t trench_version_ = 0; // layout: marks, digs, cancels / fill-ins
	uint32_t trench_fill_ver_ = 0; // fill of dug cells (walkers falling in, bodies, clearing by day)
	uint32_t trench_route_ver_ = 0; // bumped when a cell is dug or filled in (vehicle routes)
	uint32_t veh_block_ver() const { return mines_version_ + trench_route_ver_; } // vehicle cost changes
	void reset_trenches();
	void pick_trench_targets(size_t slots);
	void add_trench_targets(size_t slots);
	void update_trenches(float dt);
	void finish_trench(size_t job);
	void trench_emptied();
	void trench_on_kill(size_t slot); // drain_kills: a body in a trench fills it
	// Horde::trench of a walker that climbed out of `cell` over the pile (and still stands on it).
	static int32_t trench_escaped(int cell) { return -2 - cell; }
	bool trench_keeps_routes(const std::vector<int> &extra) const; // can_mark_trench: no vehicle route cut
	bool trench_vehicle_on(int cell) const; // a vehicle (not in its bay) stands on / next to the cell

	void begin_horde_trench(); // update_horde: recount the live trapped walkers
	void update_horde_trench(size_t i, int cur, bool &skip); // update_horde: fall in / stay trapped
	bool trench_gate_lane(int x, int y) const;
	float noise_trench() const;
	void rating_up(const char *reason);
	void materials_income(float dt);
	void ammo_income(float dt);
	void fuel_income(float dt);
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
	// Balance pass 7: power-short alert (see POWER_SHORT_DELAY_H).
	bool power_short_sent_ = false; // already fired in this day / night
	bool water_pumps_idle_ = false; // balance pass 8: water store full, electric pumps off until < WATER_PUMP_RESTART
	bool power_short_night_ = false; // the phase power_short_sent_ belongs to
	float power_short_hours_ = 0.0f; // game hours some consumer has gone unfed in a row
	int power_unfed_ = 0; // consumers short of power this step (connected, needing power, not served)
	float gate_scan_timer_ = 0.0f;
	std::vector<float> wanderer_times_; // clock minutes at which a day wanderer appears
	std::vector<Vec2> attractors_; // rebuilt each substep
	// Smoke: bright-light attractors with smoke near them, kept out of attractors_ / the coverage grid
	// and checked one by one with the smoke between the walker and the light (attractor_near).
	std::vector<Vec2> smoky_lights_;
	bool smoky_light_near(float px, float py) const;
	SmokeField smoke_;
	void update_smoke(float dt);
	size_t smoke_ev_seen_ = 0; // events[] already turned into smoke (the list is cleared outside the sim)
	void smoke_from_event(const GameEvent &e);
	// Step 3e: with many attractors (mine blasts) a coverage grid (ATTRACT_CELL m cells: 0 no disc
	// touches the cell, 1 partly covered, 2 wholly inside a disc) answers loud_near without the loop
	// except on the thin partly covered rim. Same answers as the plain loop. Built over the non-lure
	// attractors only; attractor_near adds the few lure points one by one.
	std::vector<uint8_t> att_cover_;
	int att_w_ = 0, att_h_ = 0;
	bool att_grid_ = false;
	void build_attractor_grid();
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
	bool crew_for_upgrades_ = false; // crew slots exist for the upgrade / clearing queue (auto repair off)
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
		float plant = 0.0f; // kW of the coal plant (part of `wind`: free, first in line after it)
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
	mutable std::vector<StairsEntry> stairs_;
	mutable std::vector<int32_t> walk_comp_;
	mutable std::vector<uint8_t> walk_comp_ok_; // per network: stairs with their foot on the base side
	mutable uint32_t stairs_ver_ = ~0u, stairs_tier_ver_ = ~0u, stairs_seq_ = ~0u;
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
	// Step 3e detection
	Rng detect_rng_; // own stream: roaming hordes do not shift night hordes or hit rolls
	bool fog_ = true;
	bool unlimited_points_ = false;
	bool creative_ = false, creative_hordes_ = false;
	void creative_topup();
	void creative_people(size_t jobs);
	std::vector<uint8_t> vis_;
	int vis_w_ = 0, vis_h_ = 0;
	uint32_t vis_version_ = 0;
	float vis_timer_ = 0.0f;
	int seen_walkers_ = 0;
	std::vector<Contact> contacts_;
	int next_contact_id_ = 1;
	float contact_timer_ = 0.0f;
	// Clustering on CONTACT_CLUSTER_M bins: per bin walker count, seen count, roaming count, sums.
	struct Cluster {
		float x = 0.0f, y = 0.0f;
		int count = 0, seen = 0, roaming = 0;
	};
	std::vector<Cluster> clusters_; // groups found by the last cluster_walkers()
	// clusters_ merged where their rings overlap (merge_groups): what radar, last_seen and in_sight use.
	std::vector<Cluster> groups_;
	std::vector<int32_t> group_order_, group_members_;
	std::vector<uint8_t> group_taken_;
	std::vector<int32_t> bin_count_, bin_seen_, bin_roam_, bin_label_, bin_stack_;
	std::vector<float> bin_sx_, bin_sy_;
	int bin_w_ = 0, bin_h_ = 0;
	std::vector<Vec2> seen_groups_; // seen group centres at the last contact scan (last_seen tracking)
	std::vector<int> seen_group_counts_;
	std::vector<uint8_t> seen_group_roam_;
	struct DroneAlert {
		float x = 0.0f, y = 0.0f;
		float age = 0.0f;
		int kind = 0; // 0 sensor, 1 mine, 2 radar
		bool taken = false;
		uint32_t serial = 0; // drone_alert_serial_ when the alert was first raised (merges keep it)
	};
	std::vector<DroneAlert> drone_alerts_;
	uint32_t drone_alert_serial_ = 0;
	struct DroneHandled {
		float x = 0.0f, y = 0.0f;
		float age = 0.0f;
	};
	std::vector<DroneHandled> drone_handled_; // recent drone reports (DRONE_HANDLED_S)
	std::vector<uint8_t> mines_;
	int mines_armed_ = 0, mines_spent_ = 0;
	uint32_t mines_version_ = 0;
	// Bumped when the player lays / re-arms / clears mines (not on blasts: a spent cell only opens a
	// way, the friendly field catches up at its next rebuild).
	uint32_t mines_route_ver_ = 0;
	uint32_t friendly_mines_ver_ = ~0u; // mines_route_ver_ the friendly field was built for
	bool clusters_fresh_ = false; // clusters_ computed this substep
	std::vector<MineBlast> blasts_;
	float mine_noise_ = 0.0f; // 0..1 activity
	float last_blast_t_ = 1e9f; // seconds since the last reported blast (alert merging)
	Vec2 last_blast_;
	AerostatState aerostat_;
	float roam_time_ = -1.0f; // clock minutes of today's roaming horde, -1 none
	struct RoamGroup {
		bool active = false;
		bool site = false; // the coal plant's garrison: stays round the yard (game_plant.cpp)
		int lure_id = 0; // air support: held at a lure (Lure::id) until it goes quiet, 0 = roaming
		uint32_t serial = 0; // creation order
		std::vector<Vec2> waypoints;
		size_t wp = 0;
		float wp_t = 0.0f; // seconds on the current leg (a stuck group skips the waypoint)
		bool fresh = false; // spawned this substep (no member sums yet)
		float sx = 0.0f, sy = 0.0f; // member position sums (update_horde) ...
		int n = 0; // ... and count this substep
	};
	RoamGroup roam_[ROAM_SLOTS];
	bool any_roam_ = false;
	void roam_route(RoamGroup &g, float cx, float cy); // fresh random waypoints away from the base
	uint32_t roam_serial_ = 0;
	// Air support
	ScoutFlight scout_;
	float air_cooldown_ = 0.0f;
	// Artillery.
	std::vector<Shell> shells_;
	float arty_noise_ = 0.0f; // 0..1
	float mlrs_noise_ = 0.0f; // 0..1
	int next_mission_ = 1;
	struct MissionTally {
		int id = 0;
		Kind kind = Kind::None;
		ShellType type = ShellType::He;
		float x = 0.0f, y = 0.0f;
		int kills = 0;
		int fired = 0; // rounds fired for it (no done report when none were)
	};
	std::vector<MissionTally> missions_;
	std::vector<int> arty_idx_; // arty_guns(): structure indices of the guns
	uint32_t arty_idx_ver_ = ~0u; // structures_version arty_idx_ was built for (~0u = stale)
	std::vector<HeliRocket> heli_rockets_;
	mutable std::vector<int> heli_idx_; // heli_pads(): structure indices of the helipads
	mutable uint32_t heli_idx_ver_ = ~0u; // structures_version heli_idx_ was built for (~0u = stale)
	Rng heli_rng_; // own stream: helicopter hit rolls
	std::vector<GunshipShell> gunship_shells_;
	std::vector<AirSlot> air_; // air wing side table (Structure::air)
	AirSlot air_none_; // what heli_of / gunship_of give for a structure without a slot
	int air_alloc(int owner);
	void air_free(int idx); // structure idx is removed: its aircraft is lost, shells lose their strip
	mutable std::vector<int> strip_idx_; // airstrips(): structure indices of the airstrips
	mutable uint32_t strip_idx_ver_ = ~0u; // structures_version strip_idx_ was built for (~0u = stale)
	float gunship_noise_ = 0.0f; // 0..1, 105 mm impacts
	mutable std::vector<std::pair<float, int>> gunship_cand_; // gunship_target scratch (kept: no allocation per pick)
	Rng gunship_rng_; // own stream: scatter rolls
	Rng arty_rng_; // own stream: scatter rolls do not shift the others
	JetFlight jet_;
	std::vector<JetBomb> jet_bombs_;
	float jet_cooldown_ = 0.0f;
	float jet_noise_t_ = 0.0f;
	Vec2 jet_noise_at_;
	std::vector<int> jet_cut_; // cells felled by this strike, not yet in cleared_cells_ (flush_jet_trees)
	std::vector<Lure> lures_;
	int next_lure_id_ = 1;
	size_t lure_attr_from_ = 0; // attractors_[lure_attr_from_..] are lure points (update_horde)
	// Step 3f roads and vehicles
	Rng vehicle_rng_; // own stream: vehicle hit rolls and crew names do not shift the others
	std::vector<uint8_t> roads_; // player-laid: 0 none, 1 path, 2 road
	uint32_t roads_version_ = 0;
	int road_cells_ = 0;
	std::vector<Vehicle> vehicles_;
	int next_vehicle_id_ = 1;
	int vehicle_numbers_[VEH_KINDS] = {};
	float wreck_noise_ = 0.0f; // 0..1 activity
	float tank_gun_noise_ = 0.0f;
	Vec2 convoy_entry_;
	PlantSite plant_;
	std::vector<PylonSite> pylons_;
	Rng plant_rng_; // own stream
	float plant_t_ = 0.0f;
	bool plant_target_on_ = false; // the garrison goes for plant_target_ (update_horde)
	Vec2 plant_target_;
	bool plant_connected_ = false;
	float plant_kw_ = 0.0f;
	std::vector<PetrolSite> petrol_;
	float petrol_t_ = 0.0f;
	struct PostSeen {
		size_t vehicle = 0; // index into vehicles_
		float x = 0.0f, y = 0.0f, r2 = 0.0f; // the dead within r find it
	};
	std::vector<PostSeen> posts_seen_; // rebuilt each substep
	std::vector<Vec2> tanker_blasts_; // tankers lost with a load this step
	// A* scratch (mutable: check_vehicle_order plans routes from a const method).
	mutable std::vector<float> astar_g_;
	mutable std::vector<int32_t> astar_from_;
	mutable std::vector<uint32_t> astar_stamp_;
	mutable uint32_t astar_gen_ = 0;
	mutable uint32_t astar_runs_ = 0;
	// Vehicle routing caches (rebuilt lazily when a route is asked for):
	// veh_static_: terrain part of veh_cell_cost (water / bridges, houses, slope, roads, sand, forest),
	// keyed on roads_version_ + trees_version; veh_cost_ (== veh_cell_cost(cell, -1)) and veh_comp_
	// (4-connected component per passable cell) add structures and mines, keyed on those plus
	// structures_version + mines_version_.
	// Diagonal steps never cut corners, so 4-connectivity is exact: different components = no route.
	mutable std::vector<float> veh_static_;
	mutable bool veh_static_ok_ = false;
	mutable uint32_t veh_static_roads_ = 0, veh_static_trees_ = 0;
	// [0] narrow vehicles, [1] wide ones (APC, tank: no normal gates, vehicle gates through the middle cell).
	mutable std::vector<float> veh_cost_[2];
	mutable std::vector<int32_t> veh_comp_[2];
	mutable std::vector<uint32_t> astar_avoid_; // stamp per cell: penalised for this search
	mutable uint32_t astar_avoid_gen_ = 0;
	mutable bool veh_comp_ok_ = false;
	mutable uint32_t veh_comp_struct_ = 0, veh_comp_mines_ = 0;
	mutable std::vector<int32_t> veh_comp_queue_;
	int veh_replans_left_ = 0; // re-plans the update may still start this substep (VEH_REPLANS_PER_STEP)
	// Gate lanes (turn-taking at a one-lane gate): per gate anchor cell, vehicles holding the lane (all
	// crossing from side `dir`) and the longest wait on each side (rebuilt every substep, updated as
	// vehicles enter).
	struct GateLane {
		int cell = -1;
		int users = 0;
		int dir = 0; // +1 / -1: the side the vehicles in the lane come from
		float wait[2] = { 0.0f, 0.0f }; // [0] side -1, [1] side +1
		float last = -1.0f; // bay fix round: metres from the gate line of the last user not yet across it (-1 none)
		float near[2] = { 1e30f, 1e30f }; // bay fix round: the waiter nearest the gate line per side (m from it)
	};
	std::vector<GateLane> gate_lanes_;
	GateLane &gate_lane(int cell);
	void ensure_vehicle_grid() const;
	bool vehicle_replan_ok(); // takes one re-plan from this substep's budget
	struct AStarNode {
		float f;
		int32_t cell;
	};
	mutable std::vector<AStarNode> astar_heap_;
};
std::string person_name(Rng &rng);

} // namespace dp
