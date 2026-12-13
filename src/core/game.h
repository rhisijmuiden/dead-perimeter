// Game: the whole prototype simulation (grid, structures, horde, turrets, power, noise, clock).
// DPWorld (src/godot) wraps this 1:1; tests drive it directly.
#pragma once

#include <cstdint>
#include <string>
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
constexpr int REPAIR_MAX_CELLS = 4; // repaired at once, nearest the command post first
constexpr float REPAIR_SAFE_RADIUS = 15.0f; // no zombie within this many metres of the cell
constexpr float REPAIR_MATERIALS_PER_HP = 0.05f; // 5 materials per 100 HP, rounded up per cell
constexpr float REPAIR_SCAN_INTERVAL = 0.5f; // seconds between re-picking the cells to repair
constexpr float REPAIR_NOISE_ACTIVITY = 0.3f; // construction activity while repairing (day only)

struct KindInfo {
	int cost;
	float hp;
	const char *name;
};
KindInfo kind_info(Kind k);
Kind kind_from_name(const std::string &name);
const char *terrain_name(Terrain t);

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

	bool alive() const { return kind != Kind::None; }
	CellPos cell() const { return CellPos{ x, y }; }
};

struct GameEvent {
	enum Type { DayStarted, NightStarted, WallBreached, StructureDestroyed, OutOfAmmo, OutOfFuel, GameOver };
	Type type = DayStarted;
	int a = 0, b = 0;
	CellPos cell;
	Kind kind = Kind::None;
	std::string key;
};

struct NoiseSourceInfo {
	const char *kind;
	float amount;
};

struct PlaceCheck {
	bool valid = false;
	int cost = 0;
	std::string reason;
};

struct WallPreview {
	std::vector<CellPos> cells;
	int cost = 0;
	bool valid = false;
};

class Game {
public:
	void new_game(uint64_t seed);
	// dt: game seconds (already multiplied by time scale). Internally substeps.
	void step(float dt);

	// Build API
	WallPreview preview_wall_line(CellPos from, CellPos to) const;
	int build_wall_line(CellPos from, CellPos to);
	PlaceCheck can_place(const std::string &kind, CellPos cell, int rotation) const;
	bool place(const std::string &kind, CellPos cell, int rotation);
	bool demolish(CellPos cell);
	bool toggle_gate(CellPos cell);
	// MG nest only, free: moves the centre of the 120 degree arc to `rotation` (0..7). The barrel
	// keeps its yaw and slews back into the new arc before it fires again.
	bool rotate_structure(CellPos cell, int rotation);
	void set_gate_auto(bool on) { gate_auto_ = on; }
	// Damaged structures (not rubble) are repaired automatically when no zombie is near. Default on.
	void set_auto_repair(bool on) { auto_repair_ = on; }
	bool auto_repair() const { return auto_repair_; }
	// Cells repaired in the last substep (0..REPAIR_MAX_CELLS).
	int repairing() const { return repairing_; }
	void skip_to_night();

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
	int zombies_killed = 0;
	int walls_breached = 0;
	bool game_over = false;
	uint64_t seed = 0;

	// Bumped when something visible changes, so the renderer can rebuild lazily.
	uint32_t structures_version = 0; // add/remove
	uint32_t walls_hp_version = 0; // damage
	uint32_t trees_version = 0;
	uint32_t power_version = 0;
	uint32_t flow_rebuilds = 0; // stats (tests/bench)

	// For tests: force flow-field recompute now.
	void rebuild_flow();
	bool is_blocked(int cell) const;
	// Night horde zombies still waiting to be released (groups spawn over HORDE_RELEASE_SPREAD s).
	int pending_horde() const;
	// HP band (1..FLOW_HP_BANDS, 0 = dead) used for the flow-field cost of a structure.
	static int hp_band(float hp, float max_hp);

private:
	int add_structure(Kind k, CellPos c, int rotation);
	void remove_structure(int idx, bool destroyed);
	void damage_structure(int idx, float dmg);
	void place_command_post();
	void update_power(float game_hours);
	void rebuild_power_nodes();
	void update_horde(float dt);
	void update_gates(float dt);
	void update_repair(float dt);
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
	bool flow_dirty_ = true;
	bool flow_hp_dirty_ = false;
	float flow_hp_timer_ = 0.0f;
	bool power_dirty_ = true;
	bool gate_auto_ = true;
	bool auto_repair_ = true;
	int repairing_ = 0;
	float repair_scan_timer_ = 0.0f;
	std::vector<CellPos> repair_targets_; // picked every REPAIR_SCAN_INTERVAL s
	float construction_ = 0.0f; // activity 0..1
	float power_produced_ = 0.0f;
	float power_demand_ = 0.0f;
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
};

} // namespace dp
