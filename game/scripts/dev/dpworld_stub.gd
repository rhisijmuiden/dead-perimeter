extends Node3D
## DEV ONLY. GDScript stand-in for the C++ `DPWorld` node (docs/ARCHITECTURE.md).
## game.gd instantiates this only when ClassDB.class_exists("DPWorld") is false, so the
## UI can be built and tested before the GDExtension is compiled. It fakes the contract:
## a mostly flat map, a small demo base, state values that drift over time and the
## signals at dusk/dawn. It is not a simulation; do not ship gameplay in here.

signal day_started(day: int)
signal night_started(night: int, horde_size: int)
signal wall_breached(cell: Vector2i)
signal structure_destroyed(kind: String, cell: Vector2i)
signal out_of_ammo()
signal out_of_fuel()
# Balance pass 7: a grid could not feed every consumer (once per day / night).
signal power_short(count: int, defences: int, kind: String)
signal game_over(reason_key: String)
# Step 3a (base economy).
signal survivor_arrived(name: String)
signal survivor_left(name: String, reason_key: String)
signal survivor_died(name: String, cause_key: String)
signal shortage(resource: String)
# Step 3b (research tree + wall tiers).
signal research_started(id: String)
signal research_completed(id: String)
signal points_earned(rp: float, cp: float, reason_key: String)
signal researcher_promoted(name: String, skill: int)
# Step 3c (HQ and logistics).
signal hq_completed()
signal supply_inbound(eta_seconds: float)
signal supply_delivered(food: float, ammo: int, fuel: float)
# Step 3d (squads on the walls, requisitions, automatic turrets, CIWS).
signal requisition_inbound(id: String, eta_s: float)
signal squad_arrived(squad_id: int)
signal soldier_lost(squad_id: int, name: String)
signal turret_alert(cell: Vector2i)
signal squad_promoted(squad_id: int, experience: int)
# Step 3e (detection: fog of war, sensors, drones, radar, minefields, aerostat).
signal sensor_alert(cell: Vector2i, count: int)
signal mine_blast(cell: Vector2i, kills: int)
signal drone_report(station_cell: Vector2i, x: float, y: float, count: int)
signal roaming_horde_spawned()
signal aerostat_arrived()
# Air support (scout heli payloads)
signal air_support_inbound(kind: String, eta_s: float)
signal decoy_dropped(x: float, y: float)
signal bomb_dropped(kills: int, x: float, y: float)
# Artillery (fire missions).
signal artillery_fired(kind: String, x: float, y: float)
signal artillery_impact(kind: String, kills: int, x: float, y: float)
signal fire_mission_done(kind: String, kills: int, x: float, y: float)  # x, y: the target (C++ adds them)
# Air wing (helipads, attack helicopters).
signal heli_arrived(cell: Vector2i)
signal heli_order_done(cell: Vector2i, order: String, kills: int)
signal heli_rocket(x: float, y: float, kills: int)
# Air wing (airstrip, Spectre gunship).
signal gunship_arrived(cell: Vector2i)
signal gunship_fired(weapon: String, x: float, y: float)
signal gunship_impact(weapon: String, x: float, y: float, kills: int)
signal gunship_done(cell: Vector2i, kills: int)
# Forest clearing.
signal clearing_done(cells: int, materials: int)
# Trenches.
signal trench_dug(cells: int)
# Step 3f (vehicles outside the fort and roads).
signal vehicle_arrived(id: int)
signal vehicle_lost(id: int, name: String)
signal vehicle_order_done(id: int, order: String)
signal coal_plant_taken(x: float, y: float)
signal coal_plant_lost(x: float, y: float)
signal pylon_repaired(left: int, x: float, y: float)
signal station_claimed(station: int, x: float, y: float)
signal fuel_run_ended(vehicle_id: int, station: int, reason: String)

const MAP := Vector2i(384, 384)  # balance pass 3: bigger map
const CELL := 2.0
const COSTS := {"wall": 5, "gate": 20, "mg_nest": 80, "generator": 60, "pole": 4,
	"field": 15, "farmhouse": 60, "hand_pump": 20, "water_pump": 50, "warehouse": 80,
	"water_tower": 60, "tent": 25, "windmill": 70, "battery": 60, "research_tent": 40, "barracks": 120, "ciws": 250,
	"motion_sensor": 15, "drone_station": 80, "radar_tower": 120,
	"garage": 120, "heavy_hangar": 260, "vehicle_gate": 60, "supply_depot": 100, "radio_mast": 80, "wall_stairs": 15,  # step 3f, balance pass 1
	"mortar_pit": 120, "howitzer": 350,  # artillery
	"helipad": 150, "airstrip": 500}  # air wing
const MAX_HP := {"wall": 100.0, "gate": 150.0, "mg_nest": 200.0, "generator": 120.0, "pole": 40.0, "command_post": 1500.0,
	"field": 60.0, "farmhouse": 200.0, "hand_pump": 80.0, "water_pump": 120.0, "warehouse": 300.0,
	"water_tower": 200.0, "tent": 80.0, "windmill": 120.0, "battery": 100.0, "research_tent": 100.0, "barracks": 400.0, "ciws": 400.0,
	"motion_sensor": 40.0, "drone_station": 150.0, "radar_tower": 200.0,
	"garage": 300.0, "heavy_hangar": 600.0, "vehicle_gate": 450.0, "supply_depot": 250.0, "radio_mast": 120.0, "wall_stairs": 80.0,  # step 3f, balance pass 1
	"mortar_pit": 220.0, "howitzer": 400.0,  # artillery
	"helipad": 300.0, "airstrip": 900.0}  # air wing
## Step 3a footprints (unrotated w x h). Rotation quarter = rotation / 2; odd quarters swap w and h.
## The anchor cell passed to place/can_place is the top-left of the rotated footprint.
const SIZES := {"field": Vector2i(3, 3), "farmhouse": Vector2i(2, 2), "warehouse": Vector2i(3, 2),
	"water_tower": Vector2i(2, 2), "tent": Vector2i(2, 2), "research_tent": Vector2i(2, 2),
	"barracks": Vector2i(3, 2), "drone_station": Vector2i(2, 2), "radar_tower": Vector2i(2, 2),
	"garage": Vector2i(3, 4), "heavy_hangar": Vector2i(4, 5), "supply_depot": Vector2i(3, 3),  # step 3f, balance pass 1
	"mortar_pit": Vector2i(2, 2), "howitzer": Vector2i(3, 3),  # artillery
	"helipad": Vector2i(3, 3), "airstrip": Vector2i(5, 36)}  # air wing
const JOBS := {"field": 1, "farmhouse": 2, "hand_pump": 1, "water_pump": 1, "mg_nest": 1, "research_tent": 3,
	"mortar_pit": 2, "howitzer": 3, "airstrip": 2}
const JOB_CATEGORY := {"field": "food", "farmhouse": "food", "hand_pump": "water", "water_pump": "water", "mg_nest": "defence",
	"research_tent": "research", "command_post": "research", "mortar_pit": "defence", "howitzer": "defence",
	"airstrip": "defence"}
const DEFAULT_PRIORITY := ["defence", "water", "food", "research", "repair"]
## Step 3b wall tiers (index = tier): max HP and cost per cell.
const WALL_HP := [0.0, 100.0, 180.0, 260.0, 420.0, 600.0, 900.0, 1400.0]
const WALL_COST := [0, 5, 8, 12, 20, 26, 40, 60]
const WALL_SOLID := [false, false, false, false, true, false, true, true]
## Step 3b research tree in tree order: [id, branch, rp, hours, requires, unlocks].
const TREE := [
	["wall_t2", "construction", 10, 2, [], ["wall_t2"]],
	["wall_t3", "construction", 20, 3, ["wall_t2"], ["wall_t3"]],
	["wall_t4", "construction", 35, 4, ["wall_t3"], ["wall_t4"]],
	["wall_t5", "construction", 55, 5, ["wall_t4"], ["wall_t5"]],
	["wall_t6", "construction", 80, 6, ["wall_t5"], ["wall_t6"]],
	["wall_t7", "construction", 120, 8, ["wall_t6"], ["wall_t7"]],
	["reinforced_gates", "construction", 25, 3, ["wall_t3"], []],
	["hq_bunker", "construction", 40, 4, ["wall_t2"], []],
	["mg_drill", "defence", 15, 2, [], []],
	["searchlight_optics", "defence", 25, 3, ["mg_drill"], []],
	["fast_traverse", "defence", 30, 3, ["mg_drill"], []],
	["barracks", "defence", 25, 3, [], ["barracks"]],
	["sniper_training", "defence", 25, 3, ["mg_drill"], ["sniper_team"]],
	["auto_turret", "defence", 40, 4, ["fast_traverse"], []],
	["ciws", "defence", 90, 6, ["auto_turret", "wall_t6"], ["ciws"]],
	["groundwater_pumps", "economy", 15, 2, [], ["water_pump"]],
	["battery_banks", "economy", 20, 3, [], ["battery"]],
	["self_sufficiency", "economy", 30, 4, [], ["field", "farmhouse"]],
	["irrigation", "economy", 25, 3, ["groundwater_pumps", "self_sufficiency"], []],
	["large_storage", "economy", 30, 4, [], []],
	["motion_sensors", "intel", 20, 2, [], ["motion_sensor"]],
	["minefields", "intel", 30, 3, [], []],
	["drones", "intel", 35, 3, ["motion_sensors"], ["drone_station"]],
	["radar", "intel", 50, 4, ["motion_sensors"], ["radar_tower"]],
	["radar_range", "intel", 40, 3, ["radar"], []],
	["aerostat", "intel", 60, 5, ["radar"], ["aerostat"]],
	["heli_payload", "intel", 45, 4, ["drones"], ["lure_drop", "bomb_run"]],
	# Step 3f: the stub files them under "vehicles" (the contract allows it; the UI picks the column).
	["motor_pool", "vehicles", 30, 3, [], ["garage", "vehicle_gate", "patrol_4x4", "mrap", "apc"]],
	["fuel_runs", "economy", 25, 2, ["motor_pool"], ["fuel_tanker"]],
	["grid_repair", "economy", 50, 4, ["hv_lines"], []],
	["coal_power", "economy", 90, 6, ["grid_repair"], []],
	["outpost_kit", "intel", 45, 4, ["radar", "motor_pool"], ["outpost_kit"]],
	["camouflage_netting", "intel", 35, 3, ["outpost_kit"], []],
	["drone_thermal", "intel", 40, 3, ["drones"], []],
	["paved_roads", "vehicles", 20, 2, ["motor_pool"], ["road"]],
	["heavy_armour", "vehicles", 80, 5, ["motor_pool", "wall_t4"], ["heavy_hangar", "mbt"]],
	# Artillery: appended to the defence branch (end of the enum).
	["mortar_pit", "defence", 30, 3, ["mg_drill"], ["mortar_pit"]],
	["howitzer", "defence", 70, 5, ["mortar_pit"], ["howitzer"]],
	["mlrs", "defence", 90, 6, ["howitzer", "heavy_armour"], ["mlrs"]],
	["laser_designation", "defence", 80, 5, ["mlrs", "sniper_training"], []],
	["illumination_rounds", "defence", 25, 2, ["mortar_pit"], []],
	["long_burn_illumination", "defence", 45, 4, ["howitzer", "illumination_rounds"], []],
	# Air wing: appended to the intel branch.
	["attack_helicopters", "intel", 60, 4, ["heli_payload"], ["helipad", "attack_heli"]],
	# Air wing part 2: airstrip and Spectre gunship (appended to the intel branch).
	["airfield", "intel", 60, 4, ["attack_helicopters"], ["airstrip"]],
	["gunship", "intel", 90, 6, ["airfield"], ["gunship"]],
]
const SKILL_SPEED := [1.0, 1.5, 2.0]
## Stub-only box colours per wall tier (the real renderer draws a model per tier).
const TIER_COLORS := [Color.WHITE, Color("#9aa0a0"), Color("#9c7a4c"), Color("#8fa3b0"), Color("#6e5236"),
	Color("#8a5a44"), Color("#b5b1a6"), Color("#d6d2c6")]
const SKILL_HOURS := [24.0, 72.0]  # research hours to the next level
const PRODUCTION := {"field": 2.0, "farmhouse": 1.0, "hand_pump": 2.0, "water_pump": 6.0}
const FIRST := ["Ada", "Bram", "Cor", "Dina", "Eli", "Fenna", "Gijs", "Hana", "Ivo", "Jet", "Kees", "Lotte",
	"Milan", "Noor", "Otto", "Pien", "Ruben", "Sara", "Tim", "Uma", "Vera", "Wout", "Yara", "Zeno",
	"Anna", "Daan", "Emma", "Finn", "Iris", "Jonas", "Lena", "Mats", "Nina", "Sam", "Tess", "Lucas"]
const LAST := ["Visser", "Bakker", "Smit", "Mulder", "de Boer", "Kok", "Brouwer", "Dekker", "Vos", "Peters",
	"Hendriks", "Bos", "Meijer", "Jansen", "Kramer", "Hartman", "Novak", "Moreau", "Keller", "Rossi",
	"Lindqvist", "Okafor", "Silva", "Weber", "Haas", "Roth", "Becker", "Lange", "Wolff", "Kuiper"]
const DAY_START_MIN := 6 * 60
const NIGHT_START_MIN := 20 * 60
const MINUTES_PER_SECOND := 2.0  # 1440 in-game minutes per 720 real seconds at x1

var _seed := 0
var _rng := RandomNumberGenerator.new()
var _structures := {}  # Vector2i -> {kind, hp, max_hp, rot, open, node}
var _minutes := 8.0 * 60.0
var _day := 1
var _is_night := false
var _time_scale := 1.0
var _materials := 600
var _fuel := 400.0
var _ammo := 3000
var _noise := 12.0
var _mg_heat := 0.0
var _killed := 0
var _walls_breached := 0
var _game_over := false
var _ammo_warned := false
var _fuel_warned := false
var _cp := MAP / 2 - Vector2i(1, 1)
# Step 3a state.
var _occ := {}  # footprint cell -> anchor cell (in _structures)
var _survivors: Array = []
var _next_survivor_id := 1
var _job_priority := PackedStringArray(DEFAULT_PRIORITY)
var _food := 60.0
var _water := 80.0
var _morale := 70.0
var _battery := 12.0
var _wind := 0.5
var _wind_dir := 0.8
var _quiet_nights := false
var _gen_threshold := 0.1
var _gens_running := 0
var _shortage_warned := {}
var _econ_timer := 0.0
var _battery_kw := 0.0  # + discharging, - charging
# Step 3b state.
var _rp := 20.0
var _cpts := 20.0  # command points ("cp" in get_state)
var _done := {}            # node id -> true
var _queue: Array[String] = []
var _active := {}          # node id -> {progress: 0..1 (of hours), tent: Vector2i, paid: bool}
var _waiting_rp := false
var _upgrades: Array = []  # [{cell, to, progress}] in order
var _night_breaches := 0
# Step 3c state.
const HQ_COST := 300
const HQ_HOURS := 6.0
const SUPPLY_MIN := 10 * 60            # delivery at 10:00
const SUPPLY_WARN_MIN := 9 * 60 + 30   # supply_inbound at 09:30
const SUPPLY_LEG_S := 20.0              # inbound, on the ground, outbound: seconds each
var _hq_stage := 0                     # 0 command post, 1 building, 2 bunker
var _hq_progress := 0.0
var _hq_anchor := Vector2i(-1, -1)
var _hq_node: MeshInstance3D
var _supply_done_day := 0
var _supply_warned_day := 0
var _flight := -1.0                    # real seconds into the 3 x 20 s show flight, -1 none
var _flight_delivered := false
# Step 3d state.
const REQUISITIONS := {"rifle_squad": {"cost": 40, "soldiers": 4, "requires": ""},
		"sniper_team": {"cost": 60, "soldiers": 2, "requires": "sniper_training"},
		"aerostat": {"cost": 120, "soldiers": 0, "requires": "aerostat"}}
const TROOP_LEG_S := 20.0        # inbound / on the ground / outbound, like the supply flight
const REQ_QUEUE_MAX := 4
const TURRET_UPGRADE_COST := 60
const XP_KILLS := [0, 25, 75, 150]
var _squads: Array = []          # [{id, kind, name, soldiers: [{name, hp, state, pos}], order, order_cells, order_from, experience, kills}]
var _next_squad_id := 1
var _squad_numbers := {}         # kind -> last number handed out
var _req_queue: Array[String] = []   # first entry is in the air while _troop_t >= 0
var _troop_t := -1.0
var _troop_landed := false
var _soldier_root: Node3D
var _ciws_fire := 0.0
var _alert_cooldown := {}        # cell -> seconds until the next turret_alert

var _sun: DirectionalLight3D
var _env: Environment
var _zombie_mm: MultiMesh
var _zombies: Array[Vector3] = []
var _structure_root: Node3D
var _lamps: Array[Light3D] = []


static func get_version() -> String:
	return str(ProjectSettings.get_setting("application/config/version", "0.0.0")) + "-stub"


func _ready() -> void:
	if get_child_count() == 0:
		_build_scene()


# --- Contract: methods ------------------------------------------------------

func new_game(seed: int) -> void:
	_seed = seed
	_rng.seed = seed
	if _structure_root == null:
		_build_scene()
	for c in _structure_root.get_children():
		c.queue_free()
	_structures.clear()
	_minutes = 8.0 * 60.0
	_day = 1
	_is_night = false
	_materials = 600
	_fuel = 400.0
	_ammo = 3000
	_noise = 12.0
	_killed = 0
	_walls_breached = 0
	_game_over = false
	_ammo_warned = false
	_fuel_warned = false
	_zombies.clear()
	_occ.clear()
	_survivors.clear()
	_next_survivor_id = 1
	_job_priority = PackedStringArray(DEFAULT_PRIORITY)
	_rp = 20.0
	_cpts = 20.0
	_done.clear()
	_queue.clear()
	_active.clear()
	_waiting_rp = false
	_upgrades.clear()
	_night_breaches = 0
	_hq_stage = 0
	_hq_progress = 0.0
	_hq_anchor = Vector2i(-1, -1)
	_hq_node = null
	_supply_done_day = 0
	_supply_warned_day = 0
	_flight = -1.0
	_flight_delivered = false
	_reset_3d()
	_reset_3e()
	_reset_3f()
	_reset_clearing()
	_reset_trenches()
	_food = 40.0
	_water = 40.0
	_morale = 70.0
	_battery = 12.0
	_quiet_nights = false
	_gen_threshold = 0.1
	_shortage_warned.clear()
	for i in 6:
		_add_survivor()
	_build_demo_base()
	_assign_jobs()
	_apply_lighting()


func world_to_cell(pos: Vector3) -> Vector2i:
	var c := Vector2i(floori(pos.x / CELL), floori(pos.z / CELL))
	if c.x < 0 or c.y < 0 or c.x >= MAP.x or c.y >= MAP.y:
		return Vector2i(-1, -1)
	return c


func cell_to_world(cell: Vector2i) -> Vector3:
	return Vector3(cell.x * CELL + 1.0, 0.0, cell.y * CELL + 1.0)


## Contract changes 3c: once the bunker stands, the top-left of the 4x4.
func get_command_post_cell() -> Vector2i:
	return _hq_anchor if _hq_stage == 2 else _cp


## Centre of the post (2x2) or the bunker (4x4) in metres, like the core's cp_center.
func get_base_center() -> Vector2:
	if _hq_stage == 2:
		return Vector2((_hq_anchor.x + 2) * CELL, (_hq_anchor.y + 2) * CELL)
	return Vector2((_cp.x + 1) * CELL, (_cp.y + 1) * CELL)


func get_map_size() -> Vector2i:
	return MAP


func get_cell_info(cell: Vector2i) -> Dictionary:
	var terrain := _terrain(cell)
	var anchor: Vector2i = _occ.get(cell, cell)
	var s: Dictionary = _structures.get(anchor, {})
	var out := _cell_info_base(cell, terrain, s)
	_cell_info_3f(cell, out, s)  # step 3f: road kind, garage bays
	if _in_cp(cell):
		out.cell = cell
		out = _cp_info(out)
		out.erase("cell")
		return out
	var kind := str(s.get("kind", ""))
	if kind != "":
		out.origin = anchor
		out.size = get_footprint(kind, int(s.get("rot", 0)))
	if kind == "vehicle_gate":  # mirrors the core: anchor = middle cell, open 0..1, axis x / z
		var ax := str(s.get("axis", "x"))
		out.origin = anchor - (Vector2i(1, 0) if ax == "x" else Vector2i(0, 1))
		out.size = Vector2i(3, 1) if ax == "x" else Vector2i(1, 3)
		out.anchor = anchor
		out.axis = ax
		out.open = 1.0 if bool(s.get("open", false)) else 0.0
	if JOBS.has(kind):
		out.jobs = int(JOBS[kind])
		out.jobs_filled = _workers_at(anchor)
	if PRODUCTION.has(kind):
		var filled := float(_workers_at(anchor)) / float(JOBS[kind])
		var rate: float = PRODUCTION[kind] * filled
		if kind == "field" and _is_night:
			rate = 0.0
		out.production = rate
	# Same keys per kind as DPWorld: production only for producers (windmill/generator in kW),
	# stored/capacity only for battery, water_tower and warehouse.
	match kind:
		"generator": out.production = 20.0 if _gens_running > 0 else 0.0
		"warehouse":
			var n := maxf(1, _cells_of("warehouse").size())
			out.stored = clampf((_materials - 600.0) / n, 0.0, 400.0)
			out.capacity = 400.0
		"water_tower":
			out.stored = clampf(_water - 100.0, 0.0, 300.0)
			out.capacity = 300.0
		"battery":
			out.stored = _battery / maxf(1, _cells_of("battery").size())
			out.capacity = 40.0
		"windmill": out.production = 8.0 * pow(_wind, 1.5)
		"tent": out.housing = 4
		"barracks": out.housing = 8
		"mg_nest":
			out.automatic = bool(s.get("automatic", false))
			if out.automatic:
				out.mode = str(s.get("mode", "auto"))
				out.alerted = float(_alert_cooldown.get(cell, 0.0)) > 28.0
				out.jobs = 0
				out.jobs_filled = 0
			if out.on_wall:
				_wall_keys(out, int(s.get("tier", 1)))
		"ciws":
			out.mode = str(s.get("mode", "auto"))
			out.heat = float(s.get("heat", 0.0))
			out.spin = float(s.get("spin", 0.0))
			out.automatic = true
			out.overheated = out.heat >= 0.99
			if out.on_wall:
				_wall_keys(out, int(s.get("tier", 6)))
		"wall":
			out.tier = int(s.get("tier", 1))
			_wall_keys(out, int(out.tier))
			var up := _upgrade_entry(anchor)
			out.upgrading = not up.is_empty()
			out.upgrade_progress = float(up.get("progress", 0.0))
			out.upgrade_to = int(up.get("to", 0))
		"motion_sensor":
			out.sensor_active = bool(s.get("powered", false))
			out.sensor_count = int(s.get("sensor_count", 0)) if out.sensor_active else 0
			if out.on_wall:
				_wall_keys(out, int(s.get("tier", 1)))
		"radar_tower":
			out.radar_range_m = _radar_range()
			out.dish_angle = fmod(Time.get_ticks_msec() / 1000.0 * TAU / 4.0, TAU)
		"mortar_pit", "howitzer":
			_arty_cell_info(anchor, s, out)
		"helipad":
			out.heli = _heli_dict(anchor) if _helis.has(anchor) else {}
		"airstrip":
			out.gunship = _gunship_dict() if not _gs.is_empty() and Vector2i(_gs.cell) == anchor else {}
	if kind == "" and _mines.has(cell):
		out.kind = "mine"
		out.armed = bool(_mines[cell])
	out.clearing = _clear_queue.has(cell)
	if out.clearing:
		out.clearing_progress = _clear_work / CLEAR_S_PER_CELL if _clear_queue[0] == cell else 0.0
	out.cleared = _cleared.has(cell)
	out.trench = _trench_queue.has(cell)
	if out.trench:
		out.trench_progress = _trench_work / TRENCH_S_PER_CELL if _trench_queue[0] == cell else 0.0
	out.trench_dug = _trench_dug.has(cell)
	out.trench_ok = _trench_site(cell)
	if out.trench_dug:
		out.trench_fill = int(_trench_dug[cell])
		out.trench_capacity = TRENCH_FILL
		out.trench_trapped = 0
		out.trench_bridged = int(_trench_dug[cell]) >= TRENCH_FILL
	if out.trench or out.trench_dug:
		out.buildable = false
	return out


func _cell_info_base(cell: Vector2i, terrain: String, s: Dictionary) -> Dictionary:
	return {
		"terrain": terrain,
		"buildable": terrain in ["grass", "road"] and not _in_cp(cell),
		"structure": "command_post" if _in_cp(cell) else str(s.get("kind", "")),
		"hp": float(s.get("hp", 0.0)),
		"max_hp": float(s.get("max_hp", 0.0)),
		"powered": bool(s.get("powered", false)),
		"open": bool(s.get("open", false)),
		"on_wall": bool(s.get("on_wall", false)),
	}


## Step 3c: the command post / HQ bunker. Kind stays "command_post" with `stage`; while the
## bunker is built (stage 1) all 16 cells answer as the post (stub reading of "400 HP shared").
func _cp_info(out: Dictionary) -> Dictionary:
	var big := _hq_stage >= 1
	out.origin = _hq_anchor if big else _cp
	out.size = Vector2i(4, 4) if big else Vector2i(2, 2)
	out.stage = _hq_stage
	if _hq_stage == 1:
		# The 12 new cells around the old post are the construction site.
		var rel := (out.get("cell", Vector2i.ZERO) as Vector2i) - _cp
		out.construction_site = not (rel.x in [0, 1] and rel.y in [0, 1])
		out.progress = _hq_progress
	out.housing = 12 if _hq_stage == 2 else 8
	out.max_hp = 4000.0 if _hq_stage == 2 else (1900.0 if _hq_stage == 1 else 1500.0)
	out.hp = out.max_hp * 0.94
	out.buildable = false
	out.jobs = 4 if _hq_stage == 2 else 0
	out.jobs_filled = _workers_at(_cp) if _hq_stage == 2 else 0
	return out


func preview_wall_line(from: Vector2i, to: Vector2i, tier := -1) -> Dictionary:
	tier = _resolve_tier(tier)
	var cells := _line(from, to)
	var cost := 0
	var valid := true
	var reason := ""
	if not _tier_researched(tier):
		valid = false
		reason = "ERR_NOT_RESEARCHED"
	var packed := PackedVector2Array()
	for c in cells:
		packed.append(Vector2(c))
		var info := get_cell_info(c)
		if info.structure == "wall":
			continue
		if not info.buildable or info.structure != "":
			valid = false
		cost += WALL_COST[tier]
	if cost > _materials:
		valid = false
	var out := {"cells": packed, "cost": cost, "valid": valid, "tier": tier}
	if reason != "":
		out.reason = reason
	return out


func build_wall_line(from: Vector2i, to: Vector2i, tier := -1) -> int:
	tier = _resolve_tier(tier)
	var p := preview_wall_line(from, to, tier)
	if not p.valid:
		return 0
	var built := 0
	for v in p.cells:
		var c := Vector2i(v)
		if _structures.has(c):
			continue
		_add_structure("wall", c, 0, tier)
		built += 1
	_materials -= built * WALL_COST[tier]
	_noise = minf(100.0, _noise + 4.0)
	return built


func can_place(kind: String, cell: Vector2i, rotation: int) -> Dictionary:
	var cost: int = COSTS.get(kind, 0)
	var info := get_cell_info(cell)
	var reason := ""
	if not COSTS.has(kind):
		return {"valid": false, "cost": 0, "reason": "ERR_UNKNOWN_KIND"}
	var req := _required_node(kind)
	if req != "":
		return {"valid": false, "cost": cost, "reason": "ERR_NOT_RESEARCHED", "requires": req}
	if kind == "vehicle_gate":
		return _can_place_vgate(cell, rotation)
	if kind == "helipad" and _arty_anchors_kind("helipad").size() >= HELIPAD_MAX:
		return {"valid": false, "cost": cost, "reason": "ERR_LIMIT_REACHED"}
	if kind == "airstrip" and _arty_anchors_kind("airstrip").size() >= AIRSTRIP_MAX:
		return {"valid": false, "cost": cost, "reason": "ERR_LIMIT_REACHED"}
	if SIZES.has(kind):
		var cells := footprint(kind, cell, rotation)
		var packed := PackedVector2Array()
		for c in cells:
			packed.append(Vector2(c))
			var ci := get_cell_info(c)
			if reason == "" and (not ci.buildable or ci.structure != ""):
				reason = "ERR_FOOTPRINT_BLOCKED"
		if reason == "":
			reason = _place_reason_3f(kind, cells, rotation)  # step 3f: ERR_ROAD / ERR_NO_ROAD_ACCESS
		if reason == "" and cost > _materials:
			reason = "ERR_NO_MATERIALS"
		return {"valid": reason == "", "cost": cost, "reason": reason, "cells": packed}
	if kind == "gate":
		if info.structure != "wall":
			reason = "ERR_GATE_NEEDS_WALL"
	elif kind == "ciws" and info.structure == "wall":
		if int(info.get("tier", 1)) < 6:
			reason = "ERR_WALL_TOO_LOW"  # a CIWS goes on tier 6/7 walls or on open ground
	elif not info.buildable:
		reason = "ERR_NOT_BUILDABLE"
	elif kind == "radar_tower" and _cells_of("radar_tower").size() >= 2:
		reason = "ERR_LIMIT_REACHED"
	elif _mines.has(cell):
		reason = "ERR_OCCUPIED"
	elif info.structure != "" and not (kind in ["mg_nest", "motion_sensor"] and info.structure == "wall"):
		reason = "ERR_OCCUPIED"  # an MG tower may go on a wall cell
	if reason == "" and not (kind in ["gate", "wall"]) and _roads.has(cell):
		reason = "ERR_ROAD"  # step 3f
	if reason == "" and cost > _materials:
		reason = "ERR_NO_MATERIALS"
	return {"valid": reason == "", "cost": cost, "reason": reason}


func place(kind: String, cell: Vector2i, rotation: int) -> bool:
	var r := can_place(kind, cell, rotation)
	if not r.valid:
		return false
	if kind == "vehicle_gate":
		_place_vgate(cell, str(r.axis))
		_materials -= int(r.cost)
		_recompute_power()
		return true
	var under := get_cell_info(cell)
	var on_wall: bool = kind in ["mg_nest", "ciws", "motion_sensor"] and under.structure == "wall"
	var wall_tier := int(under.get("tier", 1))
	if kind == "gate" or on_wall:
		_remove_structure(cell)
	_add_structure(kind, cell, rotation, wall_tier if on_wall else 1)
	_assign_jobs()
	if on_wall:
		_structures[cell].on_wall = true
		_structures[cell].max_hp += WALL_HP[clampi(wall_tier, 1, 7)]
		_structures[cell].hp += float(under.get("hp", 0.0))
		(_structures[cell].node as Node3D).position.y += 0.9 + 0.25 * wall_tier
	_materials -= int(r.cost)
	_recompute_power()
	return true


func demolish(cell: Vector2i) -> bool:
	cell = _occ.get(cell, cell)
	if not _structures.has(cell):
		return false
	var kind: String = _structures[cell].kind
	var on_wall: bool = _structures[cell].get("on_wall", false)
	var tier_under := int(_structures[cell].get("tier", 1))
	var paid: int = WALL_COST[int(_structures[cell].get("tier", 1))] if kind == "wall" else int(COSTS.get(kind, 0))
	_materials += int(paid * 0.5)
	_drop_upgrade(cell, false)
	_remove_structure(cell)
	if on_wall:
		_add_structure("wall", cell, 0, tier_under)  # the wall under a wall-mounted MG / CIWS stays
	_recompute_power()
	_assign_jobs()
	return true


func toggle_gate(cell: Vector2i) -> bool:
	cell = _occ.get(cell, cell)
	if _structures.get(cell, {}).get("kind", "") == "vehicle_gate":
		_structures[cell].open = not _structures[cell].open
		return _structures[cell].open
	if not _structures.has(cell) or _structures[cell].kind != "gate":
		return false
	_structures[cell].open = not _structures[cell].open
	var n: Node3D = _structures[cell].node
	n.position.y = 1.6 if _structures[cell].open else 0.6
	return _structures[cell].open


## Step 3f playtest: the wide vehicle gate replaces three wall cells in a straight line; the
## anchor is the middle cell. The axis follows the wall there, else the rotation (0/4 = along x).
func _can_place_vgate(cell: Vector2i, rotation: int) -> Dictionary:
	var cost: int = COSTS["vehicle_gate"]
	var axis := "x" if (posmod(rotation, 8) / 2) % 2 == 0 else "z"
	var wx := 0
	var wz := 0
	for d in [Vector2i(1, 0), Vector2i(-1, 0)]:
		wx += 1 if str(get_cell_info(cell + d).structure) == "wall" else 0
	for d in [Vector2i(0, 1), Vector2i(0, -1)]:
		wz += 1 if str(get_cell_info(cell + d).structure) == "wall" else 0
	if wx != wz:
		axis = "x" if wx > wz else "z"
	var step := Vector2i(1, 0) if axis == "x" else Vector2i(0, 1)
	var packed := PackedVector2Array()
	var reason := ""
	for i in [-1, 0, 1]:
		var c: Vector2i = cell + step * i
		packed.append(Vector2(c))
		if reason == "" and str(get_cell_info(c).structure) != "wall":
			reason = "ERR_GATE_NEEDS_WALL"
	if reason == "" and cost > _materials:
		reason = "ERR_NO_MATERIALS"
	return {"valid": reason == "", "cost": cost, "reason": reason, "cells": packed, "axis": axis}


func _place_vgate(cell: Vector2i, axis: String) -> void:
	var step := Vector2i(1, 0) if axis == "x" else Vector2i(0, 1)
	for i in [-1, 0, 1]:
		_remove_structure(cell + step * i)
	_add_structure("vehicle_gate", cell, 0 if axis == "x" else 2)
	_structures[cell].axis = axis
	for i in [-1, 0, 1]:
		_occ[cell + step * i] = cell
	var n: Node3D = _structures[cell].node
	(n as MeshInstance3D).mesh.size = Vector3(5.8, 1.2, 0.5) if axis == "x" else Vector3(0.5, 1.2, 5.8)


func rotate_structure(cell: Vector2i, rotation: int) -> bool:
	if _structures.get(cell, {}).get("kind", "") != "mg_nest":
		return false
	_structures[cell].rot = posmod(rotation, 8)
	var n: Node3D = _structures[cell].node
	if n.get_child_count() > 0:
		var barrel := n.get_child(0) as Node3D
		var a: float = _structures[cell].rot * PI / 4.0
		barrel.position = Vector3(0, 0.6, 0) + Vector3(sin(a), 0, -cos(a)) * 0.8
		barrel.rotation.y = -a
	return true


func set_gate_auto(_enabled: bool) -> void:
	pass


func set_auto_repair(_enabled: bool) -> void:
	pass


func get_power_links() -> Array:
	var links := []
	var gens := _cells_of("generator")
	var poles := _cells_of("pole")
	var nodes: Array[Vector2i] = gens + poles
	for p in poles + _cells_of("mg_nest") + _cells_of("gate"):
		var best := Vector2i(-1, -1)
		var best_d := 1e9
		for n in nodes:
			if n == p:
				continue
			var d := Vector2(n - p).length()
			if d <= 6.0 and d < best_d:
				best = n
				best_d = d
		if best.x >= 0:
			var a := cell_to_world(p) + Vector3(0, 3, 0)
			var b := cell_to_world(best) + Vector3(0, 3, 0)
			links.append({"from": a, "to": b, "powered": _fuel > 0.0})
	return links


func get_mg_arc(cell: Vector2i) -> Dictionary:
	var rot: int = _structures.get(cell, {}).get("rot", 0)
	var kind := str(_structures.get(cell, {}).get("kind", ""))
	if kind == "ciws":
		return _ciws_arc(cell, bool(_structures[cell].get("on_wall", false)))
	if kind != "mg_nest":
		return {}
	return get_mg_arc_preview(cell, rot)


## Step 3d (stub reading, see the UI report's contract gaps): CIWS arc. Tower 360°, wall 240°
## centred outward (away from the command post), range 60 m.
func _ciws_arc(cell: Vector2i, on_wall: bool) -> Dictionary:
	var out := cell_to_world(cell) - cell_to_world(_cp)
	var yaw := atan2(-out.x, -out.z)  # yaw convention: direction = (-sin, 0, -cos)
	return {"origin": cell_to_world(cell) + Vector3(0, 3.0, 0), "yaw_center": yaw,
		"half_arc": deg_to_rad(120.0) if on_wall else PI, "range": 60.0}


## Stub helper for the CIWS placement preview (not in the 3d contract; see contract gaps).
func get_ciws_arc_preview(cell: Vector2i) -> Dictionary:
	var info := get_cell_info(cell)
	return _ciws_arc(cell, str(info.get("structure", "")) == "wall")


func get_mg_arc_preview(cell: Vector2i, rotation: int) -> Dictionary:
	return {
		"origin": cell_to_world(cell) + Vector3(0, 1.2, 0),
		# Godot rotation.y convention (forward = -Z); index 2 = east, so yaw = -index * 45°.
		"yaw_center": -rotation * PI / 4.0,
		"half_arc": deg_to_rad(60.0),
		"range": 40.0,
	}


func set_time_scale(scale: float) -> void:
	_time_scale = scale


func skip_to_night() -> void:
	_minutes = float(NIGHT_START_MIN) - 1.0


func skip_to_day() -> void:
	if _is_night:
		_minutes = float(DAY_START_MIN) - 1.0


func get_state() -> Dictionary:
	var gen_running := _fuel > 0.0 and not _cells_of("generator").is_empty()
	var sources := []
	if gen_running:
		sources.append({"kind": "generator", "amount": 30.0})
	if _mg_heat > 0.5:
		sources.append({"kind": "mg_nest", "amount": 25.0 * minf(1.0, _mg_heat)})
	if not _is_night:
		sources.append({"kind": "construction", "amount": 6.0})
	if _flight >= 0.0 or _troop_t >= 0.0:
		sources.append({"kind": "helicopter", "amount": 40.0})
	if _is_night and _squads_on_duty() > 0 and not _zombies.is_empty():
		sources.append({"kind": "rifles", "amount": 4.0 * _squads_on_duty()})
	if _ciws_fire > 0.2:
		sources.append({"kind": "ciws", "amount": 45.0})
	if _clear_working() > 0:
		sources.append({"kind": "clearing", "amount": 4.0 * _clear_working()})
	if _trench_working() > 0:
		sources.append({"kind": "trenching", "amount": 2.0 * _trench_working()})
	if _arty_noise > 0.0:
		sources.append({"kind": "artillery", "amount": 30.0 * _arty_noise})
	if _helis_flying() > 0:
		sources.append({"kind": "attack_heli", "amount": 40.0 * _helis_flying()})
	if _gunship_flying() or _gs_noise > 0.0:
		sources.append({"kind": "gunship", "amount": (25.0 if _gunship_flying() else 0.0) + 30.0 * _gs_noise})
	var demand := _demand()
	var night := _day
	var horde := maxi(8, roundi((10.0 + 1.2 * _noise) * (1.0 + 0.35 * (night - 1))))
	return {
		"day": _day,
		"clock": "%02d:%02d" % [int(_minutes / 60.0) % 24, int(_minutes) % 60],
		"is_night": _is_night,
		"phase_progress": _phase_progress(),
		"time_scale": _time_scale,
		"noise": _noise,
		"noise_sources": sources,
		"next_horde_estimate": horde,
		"zombies_alive": _zombies.size(),
		"horde_remaining": _zombies.size(),
		"zombies_killed": _killed,
		"materials": _materials,
		"fuel": _fuel,
		"ammo": _ammo,
		# Capacity online: 30 kW per generator while there is fuel (balance pass 7, was 20).
		"power_produced": 30.0 * _cells_of("generator").size() if _fuel > 0.0 else 0.0,
		"power_unfed": _power_unfed(),
		"water_pumps_idle": false, # balance pass 8: the stub never fills its store
		"power_demand": demand,
		"battery": _battery,
		"battery_capacity": 40.0 * _cells_of("battery").size(),
		"wind": _wind,
		"wind_dir": _wind_dir,
		"generators_running": _gens_running,
		# Not in the 3a contract (yet): per-source breakdown for the power panel.
		"power_sources": _power_sources(),
		"survivors": _survivors.size(),
		"survivors_max_housing": _housing(),
		"quiet_nights": _quiet_nights,
		"gen_threshold": _gen_threshold,
		"idle": _idle_count(),
		"food": _food,
		"food_cap": 100.0 + 200.0 * _cells_of("warehouse").size(),
		"water": _water,
		"water_cap": 100.0 + 300.0 * _cells_of("water_tower").size(),
		"materials_cap": 1500 + 400 * _cells_of("warehouse").size(),
		# Balance pass 1: steady income (the stub shows the figures; it does not add materials).
		"materials_per_min": 60.0 + 20.0 * mini(3, _cells_of("supply_depot").size()),
		"supply_line_per_min": 60.0, "depots_per_min": 20.0 * mini(3, _cells_of("supply_depot").size()),
		"supply_depots": _cells_of("supply_depot").size(), "supply_depots_max": 3,
		"command_rating": 0, "command_rating_max": 20, "rating_kills": 0, "rating_kills_per_level": 250,
		"ammo_cap": 6000 + 3000 * _cells_of("warehouse").size(),
		# Balance pass 4: steady ammo (figures only, like materials).
		"ammo_per_min": 40.0 + 15.0 * mini(3, _cells_of("supply_depot").size()),
		"ammo_line_per_min": 40.0, "ammo_depots_per_min": 15.0 * mini(3, _cells_of("supply_depot").size()),
		"supply_ammo_today": 600,
		# Balance pass 6: steady fuel (figures only).
		"fuel_per_min": 3.0 + 2.0 * mini(3, _cells_of("supply_depot").size()),
		"fuel_line_per_min": 3.0, "fuel_depots_per_min": 2.0 * mini(3, _cells_of("supply_depot").size()),
		"supply_fuel_today": 60.0,
		"fuel_cap": 800.0 + 300.0 * _cells_of("warehouse").size(),
		"food_rate": _food_rate(),
		"water_rate": _water_rate(),
		"morale": _morale,
		"morale_reasons": _morale_reasons(),
		"job_priority": _job_priority,
		"walls_breached": _walls_breached,
		"repairing": 0,
		"game_over": _game_over,
		# Step 3b.
		"rp": _rp,
		"cp": _cpts,
		"unlimited_points": _unlimited_points,
		"creative": _creative,
		"hordes_on": not _creative or _creative_hordes,
		"research": _research_state(),
		"research_queue": PackedStringArray(_queue),
		"research_waiting_rp": _waiting_rp,
		"researchers": _researchers().size(),
		"best_wall_tier": _best_tier(),
		"upgrading": _upgrades.size(),
		# Step 3c.
		"hq": {"stage": _hq_stage, "progress": _hq_progress, "anchor": _hq_anchor},
		"helipads": 1 if _hq_stage == 2 else 0,
		"supply": _supply_state(),
		"bodies": mini(600, _killed),
		"housing": {"post": 12 if _hq_stage == 2 else 8, "tents": 4 * _cells_of("tent").size(),
				"barracks": 8 * _cells_of("barracks").size()},
		# Step 3d.
		"soldiers": _soldier_count(),
		"free_beds": _free_beds(),
		"squads": _squads.size(),
		"requisition_queue": PackedStringArray(_req_queue),
		"troop_flight": _troop_state(),
		# Step 3e.
		"fog_of_war": _fog,
		"seen_walkers": _seen_count(),
		"contacts": _contacts.size(),
		"drones": _drones.size(),
		"aerostat": _aerostat_state(),
		"mines_armed": _mine_count(true),
		"mines_spent": _mine_count(false),
		# Forest clearing: marked cells left, cells per in-game hour, builders felling.
		"clearing_queued": _clear_queue.size(),
		"clearing_rate": _clear_working() / CLEAR_S_PER_CELL * 60.0 / MINUTES_PER_SECOND if _clear_working() > 0 else 0.0,
		"clearing_working": _clear_working(),
		# Trenches: marked cells left, cells dug, walkers trapped (the stub's dead never fall in), diggers.
		"trench_queued": _trench_queue.size(),
		"trenches_dug": _trench_dug.size(),
		"trench_trapped": 0,
		"trench_working": _trench_working(),
		"radar_towers": _cells_of("radar_tower").size(),
		# Air support.
		"scout_flight": _scout_state(),
		"decoys": _decoy_state(),
		"air_support_cooldown": _air_cool,
		# Artillery.
		"artillery": _arty_state(),
		# Air wing.
		"attack_helis": _heli_list(),
		# "helipads" stays the 3c bunker roof pad (see the 3c key above).
		"helipads_built": _arty_anchors_kind("helipad").size(),
		"helipad_cells": _arty_anchors_kind("helipad"),  # stub only (the UI uses it when a core sends it)
		"helipad_max": HELIPAD_MAX,
		"gunship": _gunship_dict(),
		"airstrip_cells": _arty_anchors_kind("airstrip"),
		"gunship_shells": _gunship_shells(),
		# Step 3f.
		"vehicles": _vehicles_alive(),
		"vehicles_out": _vehicles_out(),
		"convoy_queue": _convoy_queue(),
		"road_cells": _roads.size(),
	}


## Dev helper (not in the contract): trigger the game-over flow from the debugger.
func debug_game_over() -> void:
	_game_over = true
	game_over.emit("GAME_OVER_COMMAND_POST_LOST")


# --- Fake simulation ---------------------------------------------------------

func _process(delta: float) -> void:
	if _game_over:
		return
	var dt := delta * _time_scale
	if dt <= 0.0:
		_update_zombies(0.0)
		return
	var prev := _minutes
	_minutes += dt * MINUTES_PER_SECOND
	if _minutes >= 1440.0:
		_minutes -= 1440.0
	var m := _minutes
	if not _is_night and (m >= NIGHT_START_MIN or m < DAY_START_MIN) and prev < NIGHT_START_MIN:
		_is_night = true
		var horde := maxi(8, roundi((10.0 + 1.2 * _noise) * (1.0 + 0.35 * (_day - 1))))
		_spawn_horde(horde)
		_apply_lighting()
		night_started.emit(_day, horde)
		# Balance pass 7: the core checks every step; the stub only looks at dusk.
		if _power_unfed() > 0:
			power_short.emit(_power_unfed(), 0, "")
	elif _is_night and m >= DAY_START_MIN and m < NIGHT_START_MIN:
		_is_night = false
		var night_no := _day
		_day += 1
		var gain := 10.0 + 5.0 * night_no
		_rp += gain
		_cpts += gain
		points_earned.emit(gain, gain, "POINTS_NIGHT_SURVIVED")
		if _walls_breached == 0:
			_rp += 5.0
			_cpts += 5.0
			points_earned.emit(5.0, 5.0, "POINTS_NO_BREACH")
		_walls_breached = 0
		if _rng.randf() < 0.5 and _survivors.size() < _housing() + 2:
			var sv := _add_survivor()
			_assign_jobs()
			survivor_arrived.emit(str(sv.name))
		_apply_lighting()
		day_started.emit(_day)

	var hours := dt * MINUTES_PER_SECOND / 60.0
	_tick_economy(hours, m)
	_tick_research(hours)
	_tick_upgrades(hours)
	_tick_hq(hours)
	_tick_supply(prev, m, dt)
	_tick_3d(dt)
	_tick_3e(dt)
	_tick_3f(dt)
	_tick_clearing(dt)
	_tick_trenches(dt)
	if not _cells_of("generator").is_empty() and _fuel > 0.0:
		_fuel = maxf(0.0, _fuel - 4.0 * hours)
		if _fuel == 0.0 and not _fuel_warned:
			_fuel_warned = true
			out_of_fuel.emit()
	var target := 30.0 if _fuel > 0.0 else 0.0
	target += 25.0 * minf(1.0, _mg_heat)
	_noise = lerpf(_noise, clampf(target + 4.0 * sin(m * 0.05), 0.0, 100.0), 1.0 - exp(-dt * 0.4))
	_mg_heat = maxf(0.0, _mg_heat - dt * 0.3)
	_update_zombies(dt)
	_animate_sky()


func _update_zombies(dt: float) -> void:
	if _zombie_mm == null:
		return
	var centre := cell_to_world(_cp)
	var firing := false
	for i in _zombies.size():
		var z := _zombies[i]
		var to := centre - z
		to.y = 0.0
		var d := to.length()
		var lure := _decoy_near(z)
		if lure != Vector3.INF:  # air support: a decoy pulls everything within 160 m, except the siege
			var tl := lure - z
			tl.y = 0.0
			if tl.length() > 8.0:
				z += tl.normalized() * 2.4 * dt
		elif d > 26.0:
			z += to / d * 1.1 * dt
		elif d < 70.0:
			firing = true
		_zombies[i] = z
	if firing and dt > 0.0 and _ammo > 0:
		_mg_heat = minf(2.0, _mg_heat + dt * 1.5)
		if _rng.randf() < dt * 3.0 and not _zombies.is_empty():
			_zombies.remove_at(_rng.randi() % _zombies.size())
			_killed += 1
			_rp += 0.2
			_cpts += 0.2
			_ammo = maxi(0, _ammo - 30)
			if _ammo == 0 and not _ammo_warned:
				_ammo_warned = true
				out_of_ammo.emit()
		if _rng.randf() < dt * 0.02:
			var walls := _cells_of("wall")
			if not walls.is_empty():
				var c: Vector2i = walls[_rng.randi() % walls.size()]
				_remove_structure(c)
				_walls_breached += 1
				wall_breached.emit(c)
	# Step 3e fog of war: only seen walkers are drawn.
	var n := 0
	for i in _zombies.size():
		if n >= _zombie_mm.instance_count:
			break
		if _fog and (i >= _seen.size() or _seen[i] == 0):
			continue
		_zombie_mm.set_instance_transform(n, Transform3D(Basis(), _zombies[i] + Vector3(0, 0.9, 0)))
		n += 1
	_zombie_mm.visible_instance_count = n


func _spawn_horde(count: int) -> void:
	var centre := cell_to_world(_cp)
	for i in count:
		var a := _rng.randf() * TAU
		var r := _rng.randf_range(60.0, 110.0)
		_zombies.append(centre + Vector3(cos(a) * r, 0, sin(a) * r))


func _phase_progress() -> float:
	if _is_night:
		var since := _minutes - NIGHT_START_MIN if _minutes >= NIGHT_START_MIN else _minutes + 1440.0 - NIGHT_START_MIN
		return clampf(since / 600.0, 0.0, 1.0)
	return clampf((_minutes - DAY_START_MIN) / 840.0, 0.0, 1.0)


# --- Map & visuals -------------------------------------------------------------

func _terrain(cell: Vector2i) -> String:
	if cell.x < 0 or cell.y < 0 or cell.x >= MAP.x or cell.y >= MAP.y:
		return "water"
	if _cleared.has(cell):
		return "grass"  # forest clearing
	var river_x := 92.0 + 9.0 * sin(cell.y / 17.0)
	if absf(cell.x - river_x) < 3.0:
		return "water"
	if absi(cell.y - 150) <= 1:
		return "road"
	var n := sin(cell.x * 0.13) * cos(cell.y * 0.11) + sin((cell.x + cell.y) * 0.05)
	if n > 0.9 and Vector2(cell - _cp).length() > 22.0:
		return "forest"
	return "grass"


func _in_cp(cell: Vector2i) -> bool:
	if _hq_stage >= 1:
		return cell.x >= _hq_anchor.x and cell.x <= _hq_anchor.x + 3 and cell.y >= _hq_anchor.y and cell.y <= _hq_anchor.y + 3
	return cell.x >= _cp.x and cell.x <= _cp.x + 1 and cell.y >= _cp.y and cell.y <= _cp.y + 1


func _build_scene() -> void:
	_sun = DirectionalLight3D.new()
	_sun.name = "Sun"
	_sun.shadow_enabled = true
	_sun.rotation_degrees = Vector3(-50, -30, 0)
	add_child(_sun)

	var we := WorldEnvironment.new()
	we.name = "Environment"
	_env = Environment.new()
	_env.background_mode = Environment.BG_COLOR
	_env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	_env.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	_env.fog_enabled = true
	_env.fog_density = 0.004
	we.environment = _env
	add_child(we)

	add_child(_build_terrain_mesh())
	add_child(_build_trees())

	_structure_root = Node3D.new()
	_structure_root.name = "Structures"
	add_child(_structure_root)

	var zm := MultiMeshInstance3D.new()
	zm.name = "Walkers"
	_zombie_mm = MultiMesh.new()
	_zombie_mm.transform_format = MultiMesh.TRANSFORM_3D
	_zombie_mm.instance_count = 600
	_zombie_mm.visible_instance_count = 0
	var cap := CapsuleMesh.new()
	cap.radius = 0.3
	cap.height = 1.8
	var zmat := StandardMaterial3D.new()
	zmat.albedo_color = Color("#5d6b5a")
	cap.material = zmat
	_zombie_mm.mesh = cap
	zm.multimesh = _zombie_mm
	add_child(zm)
	_apply_lighting()


func _build_terrain_mesh() -> MeshInstance3D:
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var step := 2
	var colors := {
		"grass": Color("#4a5a36"), "forest": Color("#2f3d27"), "water": Color("#2c4a5e"),
		"road": Color("#6b675c"), "house": Color("#5a5048"),
	}
	for y in range(0, MAP.y, step):
		for x in range(0, MAP.x, step):
			var c := Vector2i(x, y)
			var col: Color = colors[_terrain(c)]
			var v := 0.04 * sin(x * 0.7 + y * 1.3) + 0.03 * cos(x * 0.31 - y * 0.27)
			col = col.lightened(v) if v > 0 else col.darkened(-v)
			st.set_color(col)
			var x0 := x * CELL
			var z0 := y * CELL
			var s := step * CELL
			var h := -0.3 if _terrain(c) == "water" else 0.0
			st.set_normal(Vector3.UP)
			st.add_vertex(Vector3(x0, h, z0))
			st.add_vertex(Vector3(x0 + s, h, z0))
			st.add_vertex(Vector3(x0 + s, h, z0 + s))
			st.add_vertex(Vector3(x0, h, z0))
			st.add_vertex(Vector3(x0 + s, h, z0 + s))
			st.add_vertex(Vector3(x0, h, z0 + s))
	var mi := MeshInstance3D.new()
	mi.name = "Terrain"
	mi.mesh = st.commit()
	var mat := StandardMaterial3D.new()
	mat.vertex_color_use_as_albedo = true
	mat.roughness = 1.0
	mi.material_override = mat
	return mi


func _build_trees() -> MultiMeshInstance3D:
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	var cone := CylinderMesh.new()
	cone.top_radius = 0.0
	cone.bottom_radius = 1.6
	cone.height = 5.0
	var mat := StandardMaterial3D.new()
	mat.albedo_color = Color("#22301f")
	cone.material = mat
	mm.mesh = cone
	var spots: Array[Vector3] = []
	var rng := RandomNumberGenerator.new()
	rng.seed = 7
	for y in range(0, MAP.y, 3):
		for x in range(0, MAP.x, 3):
			if _terrain(Vector2i(x, y)) == "forest" and rng.randf() < 0.7:
				spots.append(cell_to_world(Vector2i(x, y)) + Vector3(rng.randf_range(-1, 1), 2.5, rng.randf_range(-1, 1)))
	mm.instance_count = spots.size()
	for i in spots.size():
		mm.set_instance_transform(i, Transform3D(Basis().scaled(Vector3.ONE * rng.randf_range(0.7, 1.3)), spots[i]))
	var mmi := MultiMeshInstance3D.new()
	mmi.name = "Trees"
	mmi.multimesh = mm
	return mmi


func _build_demo_base() -> void:
	# Command post (2x2) plus a small walled compound so the HUD has something to show.
	var cp := _box_node(Vector3(3.6, 2.6, 3.6), Color("#4b4f47"))
	cp.position = cell_to_world(_cp) + Vector3(1, 1.3, 1)
	_structure_root.add_child(cp)
	var r := 9
	for i in range(-r, r + 1):
		for c in [Vector2i(_cp.x + i, _cp.y - r), Vector2i(_cp.x + i, _cp.y + r + 1),
				Vector2i(_cp.x - r, _cp.y + i), Vector2i(_cp.x + r + 1, _cp.y + i)]:
			if not _structures.has(c):
				_add_structure("wall", c, 0)
	_remove_structure(Vector2i(_cp.x + 3, _cp.y + r + 1))
	_add_structure("gate", Vector2i(_cp.x + 3, _cp.y + r + 1), 0)
	_add_structure("mg_nest", Vector2i(_cp.x - 6, _cp.y - 6), 7)
	_add_structure("mg_nest", Vector2i(_cp.x + 7, _cp.y + 7), 3)
	_add_structure("generator", Vector2i(_cp.x - 4, _cp.y + 4), 0)
	_add_structure("pole", Vector2i(_cp.x - 4, _cp.y - 1), 0)
	_add_structure("pole", Vector2i(_cp.x + 2, _cp.y + 4), 0)
	# Step 3a demo economy inside the walls.
	_add_structure("tent", Vector2i(_cp.x + 3, _cp.y - 6), 0)
	_add_structure("field", Vector2i(_cp.x - 6, _cp.y - 6), 0)
	_add_structure("hand_pump", Vector2i(_cp.x - 3, _cp.y - 1), 0)
	_add_structure("windmill", Vector2i(_cp.x + 6, _cp.y - 3), 0)
	_add_structure("battery", Vector2i(_cp.x + 5, _cp.y + 4), 0)
	_add_structure("research_tent", Vector2i(_cp.x - 3, _cp.y + 6), 0)
	_recompute_power()


func _add_structure(kind: String, cell: Vector2i, rot: int, tier := 1) -> void:
	var size := Vector3(1.9, 1.2, 1.9)
	var col := Color("#8a8f86")
	var y := 0.6
	match kind:
		"wall":
			size = Vector3(1.95, 0.9 + 0.25 * tier, 1.95)
			col = TIER_COLORS[clampi(tier, 1, 7)]
			y = size.y * 0.5
		"research_tent":
			size = Vector3(1, 1.6, 1)
			col = Color("#5f6b3f")
			y = 0.8
		"gate":
			col = Color("#b58a42")
		"mg_nest":
			size = Vector3(1.9, 0.9, 1.9)
			col = Color("#7d7458")
			y = 0.45
		"generator":
			size = Vector3(1.8, 1.4, 1.8)
			col = Color("#5c6a4b")
			y = 0.7
		"pole":
			size = Vector3(0.25, 6.0, 0.25)
			col = Color("#6b5a44")
			y = 3.0
		"field":
			size = Vector3(1, 0.1, 1)
			col = Color("#6b5634")
			y = 0.05
		"farmhouse", "warehouse":
			size = Vector3(1, 2.4, 1)
			col = Color("#7b6a55") if kind == "farmhouse" else Color("#5f6a6e")
			y = 1.2
		"tent":
			size = Vector3(1, 1.2, 1)
			col = Color("#5c6a4b")
		"water_tower":
			size = Vector3(1, 5.0, 1)
			col = Color("#7f8c8f")
			y = 2.5
		"windmill":
			size = Vector3(0.4, 7.0, 0.4)
			col = Color("#a8adaa")
			y = 3.5
		"battery":
			size = Vector3(1.6, 1.0, 1.0)
			col = Color("#4c5a63")
			y = 0.5
		"hand_pump", "water_pump":
			size = Vector3(0.8, 1.2, 0.8)
			col = Color("#4f6f80")
		"ciws":
			size = Vector3(1.6, 1.6, 1.6)
			col = Color("#c9ccc8")
			y = 0.8
		"motion_sensor":
			size = Vector3(0.22, 1.6, 0.22)
			col = Color("#9aa3a0")
			y = 0.8
		"drone_station":
			size = Vector3(1, 0.3, 1)
			col = Color("#8c8f88")
			y = 0.15
		"radar_tower":
			size = Vector3(1, 9.0, 1)
			col = Color("#7d8a90")
			y = 4.5
		"helipad":
			size = Vector3(1, 0.25, 1)
			col = Color("#6d7068")
			y = 0.125
		"airstrip":
			size = Vector3(1, 0.08, 1)
			col = Color("#34383a")
			y = 0.04
		"mortar_pit", "howitzer":
			size = Vector3(1, 0.7 if kind == "mortar_pit" else 1.0, 1)
			col = Color("#8a7a58") if kind == "mortar_pit" else Color("#6f6a4c")
			y = size.y * 0.5
	var n := _box_node(size, col)
	n.position = cell_to_world(cell) + Vector3(0, y, 0)
	_structure_root.add_child(n)
	if kind == "mg_nest":
		var barrel := _box_node(Vector3(0.2, 0.2, 1.6), Color("#2b2f2c"))
		barrel.position = Vector3(0, 0.6, 0)
		var yaw := rot * PI / 4.0
		var dir := Vector3(sin(yaw), 0, -cos(yaw))
		barrel.position += dir * 0.8
		barrel.rotation.y = -yaw
		n.add_child(barrel)
	if kind == "mg_nest" or kind == "generator":
		# Sodium work lamp so the night scene has warm light against the cool blue.
		var lamp := OmniLight3D.new()
		lamp.light_color = Color("#FFB45A")
		lamp.light_energy = 2.2
		lamp.omni_range = 16.0
		lamp.position = Vector3(0, 4.0, 0)
		lamp.visible = _is_night
		n.add_child(lamp)
		_lamps.append(lamp)
	if SIZES.has(kind):
		var cells := footprint(kind, cell, rot)
		var mn := Vector3(INF, 0, INF)
		var mx := Vector3(-INF, 0, -INF)
		for c in cells:
			_occ[c] = cell
			var w := cell_to_world(c)
			mn = Vector3(minf(mn.x, w.x - 1), 0, minf(mn.z, w.z - 1))
			mx = Vector3(maxf(mx.x, w.x + 1), 0, maxf(mx.z, w.z + 1))
		var ext := mx - mn
		n.mesh.size = Vector3(ext.x - 0.2, size.y, ext.z - 0.2)
		n.position = (mn + mx) * 0.5 + Vector3(0, y, 0)
		if kind == "airstrip":
			_airstrip_marks(n, ext)
	var hp: float = WALL_HP[clampi(tier, 1, 7)] if kind == "wall" else float(MAX_HP.get(kind, 100.0))
	_structures[cell] = {"kind": kind, "hp": hp * _rng.randf_range(0.6, 1.0), "max_hp": hp,
			"rot": rot, "open": false, "powered": false, "node": n, "tier": tier}
	if kind == "ciws":
		_structures[cell].mode = "auto"
		_structures[cell].heat = 0.0
		_structures[cell].spin = 0.0
	if kind == "motion_sensor":
		var head := _box_node(Vector3(0.5, 0.35, 0.5), Color("#dfe3dc"))
		head.position = Vector3(0, 0.9, 0)
		n.add_child(head)
	if kind == "drone_station":
		_add_drone(cell)
	if kind in ARTY_STRUCT:
		# Stub gun: a barrel on a yaw pivot that turns to aim_yaw (the core renders the real models).
		var pivot := Node3D.new()
		pivot.name = "Gun"
		pivot.position = Vector3(0, size.y * 0.5 + 0.3, 0)
		var long := 2.0 if kind == "mortar_pit" else 4.5
		var barrel := _box_node(Vector3(0.3, 0.3, long), Color("#2b2f2c"))
		barrel.position = Vector3(0, long * 0.35, -long * 0.35)
		barrel.rotation.x = deg_to_rad(45.0)
		pivot.add_child(barrel)
		n.add_child(pivot)
	if kind == "radar_tower":
		var dish := _box_node(Vector3(3.2, 1.6, 0.25), Color("#d6d9d2"))
		dish.position = Vector3(0, 4.8, 0)
		dish.name = "Dish"
		n.add_child(dish)


func _remove_structure(cell: Vector2i) -> void:
	_drop_drone(cell)
	for c in _occ.keys():
		if _occ[c] == cell:
			_occ.erase(c)
	if _structures.has(cell):
		var n: Node = _structures[cell].node
		n.queue_free()
		_structures.erase(cell)


func _recompute_power() -> void:
	var on := not _cells_of("generator").is_empty() and _fuel > 0.0
	for c in _structures:
		_structures[c].powered = on and _structures[c].kind in ["mg_nest", "gate", "pole", "generator", "barracks", "ciws",
				"motion_sensor", "drone_station", "radar_tower", "garage", "heavy_hangar", "vehicle_gate"]  # 3f: vehicle buildings


func _cells_of(kind: String) -> Array[Vector2i]:
	var out: Array[Vector2i] = []
	for c in _structures:
		if _structures[c].kind == kind:
			out.append(c)
	return out


func _box_node(size: Vector3, col: Color) -> MeshInstance3D:
	var m := BoxMesh.new()
	m.size = size
	var mat := StandardMaterial3D.new()
	mat.albedo_color = col
	mat.roughness = 0.9
	m.material = mat
	var mi := MeshInstance3D.new()
	mi.mesh = m
	return mi


func _line(a: Vector2i, b: Vector2i) -> Array[Vector2i]:
	var d := b - a
	var out: Array[Vector2i] = []
	var n := maxi(absi(d.x), absi(d.y))
	if absi(d.x) > 2 * absi(d.y):
		d.y = 0
	elif absi(d.y) > 2 * absi(d.x):
		d.x = 0
	else:
		d = Vector2i(signi(d.x) * n, signi(d.y) * n)
	n = maxi(absi(d.x), absi(d.y))
	var step := Vector2i(signi(d.x), signi(d.y))
	for i in n + 1:
		out.append(a + step * i)
	return out


func _apply_lighting() -> void:
	_animate_sky()


func _animate_sky() -> void:
	if _sun == null:
		return
	var night_amt := 1.0 if _is_night else 0.0
	var m := _minutes
	if not _is_night:
		# Fade in the last hour of the day and the first hour of the morning.
		night_amt = clampf(1.0 - (m - DAY_START_MIN) / 60.0, 0.0, 1.0) + clampf((m - (NIGHT_START_MIN - 60)) / 60.0, 0.0, 1.0)
	night_amt = clampf(night_amt, 0.0, 1.0)
	var day_sun := Color("#fff1d6")
	var night_sun := Color("#6f88c4")
	_sun.light_color = day_sun.lerp(night_sun, night_amt)
	_sun.light_energy = lerpf(0.85, 0.3, night_amt)
	for l in _lamps:
		if is_instance_valid(l):
			l.visible = night_amt > 0.3
	_env.background_color = Color("#9fb3bd").lerp(Color("#0b1116"), night_amt)
	_env.ambient_light_color = Color("#8c9aa0").lerp(Color("#2A3A63"), night_amt)
	_env.ambient_light_energy = lerpf(0.35, 0.45, night_amt)
	_env.fog_light_color = Color("#a8b6bc").lerp(Color("#121a24"), night_amt)


# --- Step 3a: base economy (fake) --------------------------------------------

## Footprint cells of a kind placed at `anchor` (top-left of the rotated footprint).
static func footprint(kind: String, anchor: Vector2i, rotation: int) -> Array[Vector2i]:
	var sz: Vector2i = SIZES.get(kind, Vector2i.ONE)
	if (posmod(rotation, 8) / 2) % 2 == 1:
		sz = Vector2i(sz.y, sz.x)
	var out: Array[Vector2i] = []
	for y in sz.y:
		for x in sz.x:
			out.append(anchor + Vector2i(x, y))
	return out


func get_survivors() -> Array:
	var out := []
	for sv in _survivors:
		var d: Dictionary = sv.duplicate()
		var kind := str(d.job_kind)
		d.category = "repair" if kind == "repair" else str(JOB_CATEGORY.get(kind, ""))
		var sk := int(d.get("skill", 0))
		d.skill_progress = clampf(float(d.get("skill_hours", 0.0)) / SKILL_HOURS[sk], 0.0, 1.0) if sk < 2 else 1.0
		d.erase("skill_hours")
		out.append(d)
	return out


func get_footprint(kind: String, rotation: int) -> Vector2i:
	var sz: Vector2i = SIZES.get(kind, Vector2i.ONE)
	if (posmod(rotation, 8) / 2) % 2 == 1:
		sz = Vector2i(sz.y, sz.x)
	return sz


## The command post sleeps 8 (bunker 12), each tent 4 more (balance pass 2).
func _housing() -> int:
	return (12 if _hq_stage == 2 else 8) + 4 * _cells_of("tent").size() + 8 * _cells_of("barracks").size()


func set_job_priority(order: PackedStringArray) -> void:
	_job_priority = order.duplicate()
	_assign_jobs()


func set_power_rule(rule: String, value: Variant) -> void:
	match rule:
		"quiet_nights": _quiet_nights = bool(value)
		"gen_threshold": _gen_threshold = clampf(float(value), 0.0, 1.0)


func _add_survivor() -> Dictionary:
	var sv := {
		"id": _next_survivor_id,
		"name": "%s %s" % [FIRST[_rng.randi() % FIRST.size()], LAST[_rng.randi() % LAST.size()]],
		"portrait": _rng.randi(),
		"job_kind": "",
		"job_cell": Vector2i(-1, -1),
		# Start survivors are novices; an arrival is a specialist 1 in 6.
		"skill": 1 if (_day > 1 and _rng.randi() % 6 == 0) else 0,
		"skill_hours": 0.0,
	}
	_next_survivor_id += 1
	_survivors.append(sv)
	return sv


## Fills job slots by category priority. Repair takes whoever is left.
func _assign_jobs() -> void:
	for sv in _survivors:
		sv.job_kind = ""
		sv.job_cell = Vector2i(-1, -1)
	var free: Array = _survivors.duplicate()
	for cat in _job_priority:
		if cat == "repair":
			for sv in free:
				sv.job_kind = "repair"
			free.clear()
			break
		var anchors: Array = _structures.keys()
		anchors.sort()
		# Step 3c: the HQ bunker has 4 research desks (filled first: researchers are safe inside).
		if cat == "research" and _hq_stage == 2:
			anchors.push_front(_cp)
		for a in anchors:
			var kind: String = "command_post" if not _structures.has(a) else _structures[a].kind
			if JOB_CATEGORY.get(kind, "") != cat:
				continue
			if kind == "mg_nest" and bool(_structures[a].get("automatic", false)):
				continue  # step 3d: automatic turrets need no gunner
			for i in (4 if kind == "command_post" else int(JOBS[kind])):
				if free.is_empty():
					return
				var sv: Dictionary = free.pop_front()
				sv.job_kind = kind
				sv.job_cell = a


func _workers_at(anchor: Vector2i) -> int:
	var n := 0
	for sv in _survivors:
		if sv.job_cell == anchor:
			n += 1
	return n


func _idle_count() -> int:
	var n := 0
	for sv in _survivors:
		if str(sv.job_kind) == "":
			n += 1
	return n


func _production(kind_filter: Array) -> float:
	var total := 0.0
	for a in _structures:
		var kind: String = _structures[a].kind
		if kind in kind_filter and PRODUCTION.has(kind):
			if kind == "field" and _is_night:
				continue
			total += PRODUCTION[kind] * float(_workers_at(a)) / float(JOBS[kind])
	return total


func _food_rate() -> float:
	return _production(["field", "farmhouse"]) - _survivors.size() / 24.0


func _water_rate() -> float:
	var fields := 0.0 if _is_night else 0.5 * _cells_of("field").size()
	return _production(["hand_pump", "water_pump"]) - _survivors.size() * 1.5 / 24.0 - fields


func _demand() -> float:
	var d := 0.0
	if _is_night:
		d += 2.0 * _cells_of("mg_nest").size()
		d += 2.0 * _cells_of("barracks").size()
	d += 1.0 * _cells_of("gate").size()
	d += 3.0 * _cells_of("water_pump").size()
	return d


## Rough stand-in for the core's unfed consumers: none while capacity covers the demand.
func _power_unfed() -> int:
	if _fuel <= 0.0 or _cells_of("generator").is_empty():
		return 0
	return 1 if _demand() > 30.0 * _cells_of("generator").size() + 8.0 * pow(_wind, 1.5) * _cells_of("windmill").size() else 0


func _power_sources() -> Array:
	var wind_kw := 8.0 * pow(_wind, 1.5) * _cells_of("windmill").size()
	return [
		{"kind": "windmill", "count": _cells_of("windmill").size(), "kw": wind_kw},
		{"kind": "generator", "count": _cells_of("generator").size(), "running": _gens_running, "kw": 30.0 * _gens_running},
		{"kind": "battery", "count": _cells_of("battery").size(), "kw": _battery_kw},
	]


func _morale_reasons() -> Array:
	var out := []
	var n := maxf(1.0, _survivors.size())
	if _food > n:
		out.append({"key": "MORALE_FOOD_OK", "amount": 5.0})
	elif _food <= 0.0:
		out.append({"key": "MORALE_FOOD_SHORT", "amount": -25.0})
	if _water > n * 1.5:
		out.append({"key": "MORALE_WATER_OK", "amount": 5.0})
	elif _water <= 0.0:
		out.append({"key": "MORALE_WATER_SHORT", "amount": -30.0})
	if _gens_running > 0 or _cells_of("windmill").size() > 0:
		out.append({"key": "MORALE_POWERED", "amount": 3.0})
	var housing := _housing()
	if housing >= _survivors.size():
		out.append({"key": "MORALE_HOUSED", "amount": 5.0})
	else:
		out.append({"key": "MORALE_SLEEPING_OUTSIDE", "amount": -8.0})
	if _walls_breached > 0:
		out.append({"key": "MORALE_BREACHES", "amount": -2.0 * _walls_breached})
	return out


func _tick_economy(hours: float, minutes: float) -> void:
	# Wind: slow sum of sines, period ~1-3 in-game hours.
	var t := (_day * 1440.0 + minutes) / 60.0
	_wind = clampf(0.5 + 0.3 * sin(t * 2.1 + _seed) + 0.18 * sin(t * 4.7 + _seed * 0.3), 0.0, 1.0)
	_wind_dir = 0.8 + 0.6 * sin(t * 0.7 + _seed)
	# Power: wind -> batteries -> generators.
	var cap := 40.0 * _cells_of("battery").size()
	var wind_kw := 8.0 * pow(_wind, 1.5) * _cells_of("windmill").size()
	var deficit := _demand() - wind_kw
	_gens_running = 0
	var low := cap <= 0.0 or _battery / cap < _gen_threshold
	if deficit > 0.0 and low and not (_quiet_nights and _is_night) and _fuel > 0.0:
		_gens_running = mini(_cells_of("generator").size(), ceili(deficit / 30.0))
	var net := wind_kw + 30.0 * _gens_running - _demand()
	var before := _battery
	_battery = clampf(_battery + (net * 0.9 if net > 0.0 else net / 0.9) * hours, 0.0, cap)
	_battery_kw = (before - _battery) / hours if hours > 0.0 else 0.0
	# Food and water.
	var fcap := 100.0 + 200.0 * _cells_of("warehouse").size()
	var wcap := 100.0 + 300.0 * _cells_of("water_tower").size()
	_food = clampf(_food + _food_rate() * hours, 0.0, fcap)
	_water = clampf(_water + _water_rate() * hours, 0.0, wcap)
	for res in ["food", "water"]:
		var v: float = _food if res == "food" else _water
		if v <= 0.0 and not _shortage_warned.get(res, false):
			_shortage_warned[res] = true
			shortage.emit(res)
		elif v > 1.0:
			_shortage_warned[res] = false
	var target := 60.0
	for r in _morale_reasons():
		target += float(r.amount)
	_morale = clampf(lerpf(_morale, target, 1.0 - exp(-hours * 0.5)), 0.0, 100.0)


## Dev helper (not in the contract): set the material stock, for screenshot demos.
func debug_set_materials(n: int) -> void:
	_materials = n


# --- Step 3b: research tree + wall tiers (fake) ------------------------------

func get_research_tree() -> Array:
	var out := []
	for n in TREE:
		var id: String = n[0]
		out.append({"id": id, "branch": n[1], "cost": n[2], "hours": n[3],
			"requires": PackedStringArray(n[4]), "unlocks": PackedStringArray(n[5]),
			"state": _node_state(id), "progress": float(_active.get(id, {}).get("progress", 1.0 if _done.has(id) else 0.0))})
	return out


func queue_research(id: String) -> bool:
	var n := _node(id)
	if n.is_empty() or _done.has(id):
		return false
	if id in _queue:
		return true
	# Missing prerequisites first, in tree order.
	var need: Array[String] = []
	_collect_missing(id, need)
	var add: Array[String] = []
	for t in TREE:
		if t[0] in need and not (t[0] in _queue):
			add.append(t[0])
	if _queue.size() + add.size() > 8:
		return false
	_queue.append_array(add)
	return true


func dequeue_research(id: String) -> bool:
	if not (id in _queue):
		return false
	_queue.erase(id)
	if _active.has(id):
		if bool(_active[id].get("paid", false)):
			_rp += float(_node(id)[2])
		_active.erase(id)
	# Nodes that needed it can no longer run: drop them too.
	for q in _queue.duplicate():
		if id in _node(q)[4]:
			dequeue_research(q)
	return true


func preview_upgrade(from: Vector2i, to: Vector2i, tier := -1) -> Dictionary:
	tier = _resolve_tier(tier)
	return _upgrade_preview(_line(from, to), tier)


func upgrade_walls(from: Vector2i, to: Vector2i, tier := -1) -> int:
	tier = _resolve_tier(tier)
	return _order_upgrade(_upgrade_preview(_line(from, to), tier))


func preview_upgrade_section(cell: Vector2i, tier := -1) -> Dictionary:
	tier = _resolve_tier(tier)
	return _upgrade_preview(_section(cell), tier)


func get_wall_tiers() -> Array:
	var out := []
	for t in range(1, 8):
		out.append({"tier": t, "hp": WALL_HP[t], "cost": WALL_COST[t], "solid": WALL_SOLID[t],
			"walkway": t in [4, 6, 7], "requires": "" if t == 1 else "wall_t%d" % t,
			"researched": _tier_researched(t), "upgrade_minutes": 10 * t})
	return out


func upgrade_section(cell: Vector2i, tier := -1) -> int:
	tier = _resolve_tier(tier)
	return _order_upgrade(_upgrade_preview(_section(cell), tier))


func _upgrade_preview(line: Array, tier: int) -> Dictionary:
	var packed := PackedVector2Array()
	var cost := 0
	for c in line:
		var s: Dictionary = _structures.get(c, {})
		if s.get("kind", "") != "wall" or int(s.get("tier", 1)) >= tier or not _upgrade_entry(c).is_empty():
			continue
		packed.append(Vector2(c))
		cost += WALL_COST[tier] - WALL_COST[int(s.tier)]
	var reason := ""
	if not _tier_researched(tier):
		reason = "ERR_NOT_RESEARCHED"
	elif packed.is_empty():
		reason = ""  # contract changes 3b: nothing to upgrade is not an error, valid stays false
	elif cost > _materials:
		reason = "ERR_NO_MATERIALS"
	return {"cells": packed, "cost": cost, "valid": reason == "" and not packed.is_empty(), "tier": tier, "reason": reason}


func _order_upgrade(p: Dictionary) -> int:
	if not p.valid:
		return 0
	for v in p.cells:
		_upgrades.append({"cell": Vector2i(v), "to": int(p.tier), "progress": 0.0})
	_materials -= int(p.cost)
	return p.cells.size()


## Connected run of same-tier wall cells through `cell` (8-neighbour, max 256).
func _section(cell: Vector2i) -> Array:
	var s: Dictionary = _structures.get(cell, {})
	if s.get("kind", "") != "wall":
		return []
	var tier := int(s.get("tier", 1))
	var seen := {cell: true}
	var todo: Array[Vector2i] = [cell]
	var out: Array = []
	while not todo.is_empty() and out.size() < 256:
		var c: Vector2i = todo.pop_front()
		out.append(c)
		for dy in range(-1, 2):
			for dx in range(-1, 2):
				var nb := c + Vector2i(dx, dy)
				if seen.has(nb):
					continue
				seen[nb] = true
				var ns: Dictionary = _structures.get(nb, {})
				if ns.get("kind", "") == "wall" and int(ns.get("tier", 1)) == tier:
					todo.append(nb)
	return out


func _upgrade_entry(cell: Vector2i) -> Dictionary:
	for u in _upgrades:
		if u.cell == cell:
			return u
	return {}


func _drop_upgrade(cell: Vector2i, refund: bool) -> void:
	for u in _upgrades:
		if u.cell == cell:
			if refund:
				_materials += WALL_COST[int(u.to)] - WALL_COST[int(_structures.get(cell, {}).get("tier", 1))]
			_upgrades.erase(u)
			return


func _tick_upgrades(hours: float) -> void:
	var crew := 0
	for sv in _survivors:
		if str(sv.job_kind) == "repair":
			crew += 1
	crew = clampi(crew, 1, 4)  # stub: always one builder so the demo shows progress
	for k in mini(crew, _upgrades.size()):
		var u: Dictionary = _upgrades[k]
		u.progress = minf(1.0, float(u.progress) + hours * 60.0 / (10.0 * float(u.to)))
	var i := 0
	while i < _upgrades.size():
		var u: Dictionary = _upgrades[i]
		if float(u.progress) >= 1.0 and _structures.has(u.cell):
			var s: Dictionary = _structures[u.cell]
			var gain: float = WALL_HP[int(u.to)] - float(s.max_hp)
			s.tier = int(u.to)
			s.max_hp = WALL_HP[int(u.to)]
			s.hp = float(s.hp) + gain
			var n: MeshInstance3D = s.node
			var size := Vector3(1.95, 0.9 + 0.25 * s.tier, 1.95)
			(n.mesh as BoxMesh).size = size
			((n.mesh as BoxMesh).material as StandardMaterial3D).albedo_color = TIER_COLORS[s.tier]
			n.position.y = size.y * 0.5
			_upgrades.remove_at(i)
		else:
			i += 1


func _resolve_tier(tier: int) -> int:
	return _best_tier() if tier < 1 else clampi(tier, 1, 7)


func _tier_researched(tier: int) -> bool:
	return tier <= 1 or _done.has("wall_t%d" % tier)


func _best_tier() -> int:
	var best := 1
	for t in range(2, 8):
		if _done.has("wall_t%d" % t):
			best = t
	return best


## The node that unlocks `kind`, or "" when it is free to build.
func _required_node(kind: String) -> String:
	for n in TREE:
		if kind in n[5] and not _done.has(n[0]):
			return n[0]
	return ""


func _node(id: String) -> Array:
	for n in TREE:
		if n[0] == id:
			return n
	return []


func _collect_missing(id: String, out: Array[String]) -> void:
	if _done.has(id) or id in out:
		return
	for r in _node(id)[4]:
		_collect_missing(r, out)
	out.append(id)


func _node_state(id: String) -> String:
	if _done.has(id):
		return "done"
	if _active.has(id) and _active[id].get("tent", Vector2i(-1, -1)) != Vector2i(-1, -1):
		return "active"
	if id in _queue:
		return "queued"
	for r in _node(id)[4]:
		if not _done.has(r):
			return "locked"
	return "available"


func _researchers() -> Array:
	var out := []
	for sv in _survivors:
		if str(sv.job_kind) in ["research_tent", "command_post"]:
			out.append(sv)
	return out


func _tent_speed(tent: Vector2i) -> float:
	var speed := 0.0
	for sv in _survivors:
		if sv.job_cell == tent and str(sv.job_kind) in ["research_tent", "command_post"]:
			speed += SKILL_SPEED[int(sv.get("skill", 0))]
	return speed * (0.6 if _morale < 30.0 else 1.0)


func _research_state() -> Array:
	var out := []
	for id in _active:
		var a: Dictionary = _active[id]
		if a.get("tent", Vector2i(-1, -1)) == Vector2i(-1, -1):
			continue
		out.append({"id": id, "progress": float(a.progress), "tent": a.tent, "rate": _tent_speed(a.tent)})
	return out


func _tick_research(hours: float) -> void:
	_waiting_rp = false
	var busy := {}
	for id in _active:
		busy[_active[id].get("tent", Vector2i(-1, -1))] = id
	var tents := _cells_of("research_tent")
	if _hq_stage == 2:
		tents.push_front(_cp)
	for tent in tents:
		var speed := _tent_speed(tent)
		if speed <= 0.0:
			continue
		if not busy.has(tent):
			var picked := _pick_node(busy)
			if picked == "":
				continue
			if not _active.has(picked):
				_active[picked] = {"progress": 0.0, "paid": true}
				_rp -= float(_node(picked)[2])
			_active[picked].tent = tent
			busy[tent] = picked
			research_started.emit(picked)
		var id: String = busy[tent]
		var a: Dictionary = _active[id]
		a.progress = minf(1.0, float(a.progress) + speed * hours / float(_node(id)[3]))
		if a.progress >= 1.0:
			_active.erase(id)
			_queue.erase(id)
			_done[id] = true
			research_completed.emit(id)
	# Skill grows with time at the tent.
	for sv in _researchers():
		var sk := int(sv.get("skill", 0))
		if sk >= 2:
			continue
		sv.skill_hours = float(sv.get("skill_hours", 0.0)) + hours
		if sv.skill_hours >= SKILL_HOURS[sk]:
			sv.skill = sk + 1
			sv.skill_hours = 0.0
			researcher_promoted.emit(str(sv.name), sk + 1)


## First queued node no other tent works on whose prerequisites are done. An unaffordable
## head waits (research_waiting_rp) and is not jumped.
func _pick_node(busy: Dictionary) -> String:
	var running := busy.values()
	for id in _queue:
		if id in running:
			continue
		var ready := true
		for r in _node(id)[4]:
			if not _done.has(r):
				ready = false
		if not ready:
			continue
		if _active.has(id) or _rp >= float(_node(id)[2]):
			return id
		_waiting_rp = true
		return ""
	return ""


## Dev helpers (not in the contract), for screenshot demos.
func debug_set_points(rp: float, cp: float) -> void:
	_rp = rp
	_cpts = cp


func debug_complete_research(id: String) -> void:
	for r in _node(id)[4]:
		debug_complete_research(r)
	_done[id] = true
	_queue.erase(id)
	_active.erase(id)


func debug_set_wall_tier(cell: Vector2i, tier: int) -> void:
	if _structures.get(cell, {}).get("kind", "") == "wall":
		_upgrades.append({"cell": cell, "to": tier, "progress": 1.0})
		_tick_upgrades(0.0)


func debug_emit(sig: String, a: Variant = null, b: Variant = null, c: Variant = null) -> void:
	match sig:
		"points_earned": points_earned.emit(float(a), float(b), str(c))
		"research_completed": research_completed.emit(str(a))
		"researcher_promoted": researcher_promoted.emit(str(a), int(b))
		"day_started": day_started.emit(int(a))
		"hq_completed": hq_completed.emit()
		"supply_inbound": supply_inbound.emit(float(a))
		"supply_delivered": supply_delivered.emit(float(a), int(b), float(c))
		"requisition_inbound": requisition_inbound.emit(str(a), float(b))
		"squad_arrived": squad_arrived.emit(int(a))
		"soldier_lost": soldier_lost.emit(int(a), str(b))
		"turret_alert": turret_alert.emit(Vector2i(a))
		"squad_promoted": squad_promoted.emit(int(a), int(b))
		"sensor_alert": sensor_alert.emit(Vector2i(a), int(b))
		"mine_blast": mine_blast.emit(Vector2i(a), int(b))
		"drone_report": drone_report.emit(Vector2i(a), float(b[0]), float(b[1]), int(c))
		"roaming_horde_spawned": roaming_horde_spawned.emit()
		"aerostat_arrived": aerostat_arrived.emit()
		# Step 3f.
		"vehicle_arrived": vehicle_arrived.emit(int(a))
		"vehicle_lost": vehicle_lost.emit(int(a), str(b))
		"vehicle_order_done": vehicle_order_done.emit(int(a), str(b))
		"requisition_inbound_vehicle": requisition_inbound.emit(str(a), float(b))


func debug_set_skill(index: int, skill: int, hours := 0.0) -> void:
	if index >= 0 and index < _survivors.size():
		_survivors[index].skill = clampi(skill, 0, 2)
		_survivors[index].skill_hours = hours


# --- Step 3c: HQ bunker, barracks, supplies, whole-wall upgrade (fake) ----------

func preview_hq(anchor: Vector2i) -> Dictionary:
	var packed := PackedVector2Array()
	var reason := ""
	if _game_over:
		reason = "ERR_GAME_OVER"
	elif _hq_stage != 0:
		reason = "ERR_HQ_ALREADY"
	elif not _done.has("hq_bunker"):
		reason = "ERR_NOT_RESEARCHED"
	var covers := anchor.x <= _cp.x and anchor.y <= _cp.y and anchor.x + 3 >= _cp.x + 1 and anchor.y + 3 >= _cp.y + 1
	if reason == "" and not covers:
		reason = "ERR_HQ_MUST_COVER_POST"
	for y in 4:
		for x in 4:
			var c := anchor + Vector2i(x, y)
			packed.append(Vector2(c))
			if reason == "" and not _in_cp(c):
				var ci := get_cell_info(c)
				if not ci.buildable or ci.structure != "":
					reason = "ERR_FOOTPRINT_BLOCKED"
	if reason == "" and HQ_COST > _materials:
		reason = "ERR_NO_MATERIALS"
	var out := {"valid": reason == "", "cost": HQ_COST, "cells": packed, "reason": reason}
	if reason == "ERR_NOT_RESEARCHED":
		out.requires = "hq_bunker"
	return out


func upgrade_hq(anchor: Vector2i) -> bool:
	if not preview_hq(anchor).valid:
		return false
	_materials -= HQ_COST
	_hq_anchor = anchor
	_hq_stage = 1
	_hq_progress = 0.0
	_hq_node = _box_node(Vector3(7.6, 0.4, 7.6), Color("#8d8a80"))
	_hq_node.position = cell_to_world(anchor) + Vector3(3, 0.2, 3)
	_structure_root.add_child(_hq_node)
	return true


func _tick_hq(hours: float) -> void:
	if _hq_stage != 1:
		return
	_hq_progress = minf(1.0, _hq_progress + hours / HQ_HOURS)
	if _hq_node:
		var h := 0.4 + 3.4 * _hq_progress
		(_hq_node.mesh as BoxMesh).size = Vector3(7.6, h, 7.6)
		_hq_node.position.y = h * 0.5
	if _hq_progress >= 1.0:
		_hq_stage = 2
		if _hq_node:
			((_hq_node.mesh as BoxMesh).material as StandardMaterial3D).albedo_color = Color("#6f6d66")
		_assign_jobs()
		hq_completed.emit()


## Like DPWorld 3c: inbound from the 09:30 signal (the flight itself starts one 20 s leg
## before 10:00) until the helicopter has left again (on the ground 20 s, outbound 20 s).
func _supply_state() -> Dictionary:
	var now := _minutes
	var eta := 0.0
	if _flight >= 0.0 and not _flight_delivered:
		eta = (SUPPLY_LEG_S - _flight) * MINUTES_PER_SECOND / 60.0
	elif _supply_done_day != _day and now < SUPPLY_MIN:
		eta = (SUPPLY_MIN - now) / 60.0
	else:
		eta = (1440.0 - now + SUPPLY_MIN) / 60.0
	var inbound := _flight >= 0.0 or (_supply_warned_day == _day and now < SUPPLY_MIN)
	var landing := cell_to_world(_hq_anchor + Vector2i(1, 1)) + Vector3(1, 4, 1) if _hq_stage == 2 \
			else cell_to_world(_cp + Vector2i(6, -2))
	var phase := "idle"
	if _flight >= 0.0:
		phase = "inbound" if _flight < SUPPLY_LEG_S else ("landed" if _flight < 2.0 * SUPPLY_LEG_S else "outbound")
	return {"next": "10:00", "eta_hours": eta, "inbound": inbound, "landing": landing,
			"phase": phase, "delivered_today": _supply_done_day == _day}


func _tick_supply(_prev: float, now: float, dt: float) -> void:
	if _flight >= 0.0:
		_flight += dt
		if not _flight_delivered and _flight >= SUPPLY_LEG_S:
			_flight_delivered = true
			_deliver_supply()
		if _flight >= 3.0 * SUPPLY_LEG_S:
			_flight = -1.0
	if _supply_warned_day != _day and now >= SUPPLY_WARN_MIN and now < SUPPLY_MIN:
		_supply_warned_day = _day
		supply_inbound.emit((SUPPLY_MIN - now) / MINUTES_PER_SECOND)
	var leg_min := SUPPLY_LEG_S * MINUTES_PER_SECOND
	if _supply_done_day != _day and now >= SUPPLY_MIN - leg_min and now < SUPPLY_MIN + leg_min:
		_supply_done_day = _day
		if _flight >= 0.0 and not _flight_delivered:
			_deliver_supply()
		_flight = maxf(0.0, (now - (SUPPLY_MIN - leg_min)) / MINUTES_PER_SECOND)
		_flight_delivered = false


## Debug builds only in DPWorld: the goods right now, plus a show flight if none is flying.
func debug_supply_now() -> void:
	_deliver_supply()
	if _flight < 0.0:
		_flight = 0.0
		_flight_delivered = true


func _deliver_supply() -> void:
	var fcap := 100.0 + 200.0 * _cells_of("warehouse").size()
	var food := minf(_survivors.size() * 1.5, maxf(0.0, fcap - _food))
	var ammo_cap := 6000 + 3000 * _cells_of("warehouse").size()
	var ammo := mini(600, maxi(0, ammo_cap - _ammo))
	var fuel_cap := 400.0 + 300.0 * _cells_of("warehouse").size()
	var fuel := minf(40.0, maxf(0.0, fuel_cap - _fuel))
	_food += food
	_ammo += ammo
	_fuel += fuel
	supply_delivered.emit(food, ammo, fuel)


func preview_upgrade_loop(cell: Vector2i, tier := -1) -> Dictionary:
	tier = _resolve_tier(tier)
	var p := _upgrade_preview(_loop(cell), tier)
	p.cost = ceili(0.9 * float(p.cost))
	if p.reason == "" and p.cost > _materials and not p.cells.is_empty():
		p.reason = "ERR_NO_MATERIALS"
	p.valid = p.reason == "" and not p.cells.is_empty()
	return p


func upgrade_loop(cell: Vector2i, tier := -1) -> int:
	return _order_upgrade(preview_upgrade_loop(cell, tier))


## Every wall connected to `cell` (8-neighbour; gates and wall MGs connect but are skipped
## by the preview), breadth first from `cell`, at most 4096.
func _loop(cell: Vector2i) -> Array:
	if _structures.get(cell, {}).get("kind", "") != "wall":
		return []
	var seen := {cell: true}
	var todo: Array[Vector2i] = [cell]
	var out: Array = []
	while not todo.is_empty() and out.size() < 4096:
		var c: Vector2i = todo.pop_front()
		out.append(c)
		for dy in range(-1, 2):
			for dx in range(-1, 2):
				var nb := c + Vector2i(dx, dy)
				if seen.has(nb):
					continue
				seen[nb] = true
				var ns: Dictionary = _structures.get(nb, {})
				var k := str(ns.get("kind", ""))
				if k == "wall" or k == "gate" or (k == "mg_nest" and bool(ns.get("on_wall", false))):
					todo.append(nb)
	return out


## Dev helper (not in the contract): jump the HQ to a stage for screenshots.
func debug_hq(stage: int, progress := 0.0) -> void:
	if _hq_stage == 0 and stage > 0:
		_done["hq_bunker"] = true
		_materials += HQ_COST
		upgrade_hq(_cp - Vector2i(1, 1))
	_hq_progress = progress
	if stage == 2:
		_hq_progress = 1.0
		_tick_hq(0.0)
	else:
		_tick_hq(0.0)


## Dev helper: set the clock (minutes since midnight), e.g. 9:29 to watch a delivery.
func debug_set_minutes(m: float) -> void:
	_minutes = m


# --- Step 3d: requisitions, squads, automatic turrets, CIWS (fake) ---------------

func _reset_3d() -> void:
	_squads.clear()
	_next_squad_id = 1
	_squad_numbers.clear()
	_req_queue.clear()
	_troop_t = -1.0
	_troop_landed = false
	_ciws_fire = 0.0
	_alert_cooldown.clear()
	if _soldier_root == null:
		_soldier_root = Node3D.new()
		_soldier_root.name = "Soldiers"
		add_child(_soldier_root)
	for c in _soldier_root.get_children():
		c.queue_free()


## Wall keys a wall cell (or a wall-mounted MG / CIWS) reports: tier, solid, walkway.
func _wall_keys(out: Dictionary, tier: int) -> void:
	out.tier = tier
	out.solid = WALL_SOLID[clampi(tier, 1, 7)]
	out.walkway = tier in [4, 6, 7]


func _soldier_count() -> int:
	var n := 0
	for sq in _squads:
		n += (sq.soldiers as Array).size()
	return n


func _squads_on_duty() -> int:
	var n := 0
	for sq in _squads:
		if str(sq.order) != "return":
			n += 1
	return n


## Beds free for soldiers: every soldier (also those still in the queue) takes one bed.
func _free_beds() -> int:
	var queued := 0
	for id in _req_queue:
		queued += int(REQUISITIONS[id].soldiers)
	return _housing() - _survivors.size() - _soldier_count() - queued - _crew_3f()  # step 3f: vehicle crews


func get_requisitions() -> Array:
	var out := []
	for id in REQUISITIONS:
		var r: Dictionary = REQUISITIONS[id]
		var reason := ""
		if _game_over:
			reason = "ERR_GAME_OVER"
		elif r.requires != "" and not _done.has(r.requires):
			reason = "ERR_NOT_RESEARCHED"
		elif id == "aerostat" and (bool(_aerostat.get("present", false)) or "aerostat" in _req_queue):
			reason = "ERR_LIMIT_REACHED"
		elif _req_queue.size() >= REQ_QUEUE_MAX:
			reason = "ERR_QUEUE_FULL"
		elif _free_beds() < int(r.soldiers):
			reason = "ERR_NO_BEDS"
		elif _cpts < float(r.cost):
			reason = "ERR_NO_CP"
		var e := {"id": id, "cost": r.cost, "soldiers": r.soldiers, "beds": r.soldiers,
			"available": reason == "", "reason": reason}
		if reason == "ERR_NOT_RESEARCHED":
			e.requires = r.requires
		out.append(e)
	out.append_array(_vehicle_requisitions())  # step 3f
	return out


func requisition(id: String) -> bool:
	if VEHICLES_3F.has(id):
		return _requisition_vehicle(id)  # step 3f
	for r in get_requisitions():
		if r.id == id:
			if not r.available:
				return false
			_cpts -= float(r.cost)
			_req_queue.append(id)
			if _troop_t < 0.0:
				_start_troop_flight()
			return true
	return false


func _start_troop_flight() -> void:
	if _req_queue.is_empty():
		return
	_troop_t = 0.0
	_troop_landed = false
	requisition_inbound.emit(_req_queue[0], TROOP_LEG_S)


## Like get_state.supply: phase idle / inbound / landed / outbound, plus the order in the air.
func _troop_state() -> Dictionary:
	var phase := "idle"
	if _troop_t >= 0.0:
		phase = "inbound" if _troop_t < TROOP_LEG_S else ("landed" if _troop_t < 2.0 * TROOP_LEG_S else "outbound")
	return {"phase": phase, "inbound": _troop_t >= 0.0, "id": _req_queue[0] if (_troop_t >= 0.0 and not _troop_landed and not _req_queue.is_empty()) else "",
		"eta_s": maxf(0.0, TROOP_LEG_S - _troop_t) if (_troop_t >= 0.0 and not _troop_landed) else 0.0,
		"landing": cell_to_world(_cp + Vector2i(6, -2)), "landing_yaw": 0.0}


func get_squads() -> Array:
	var out := []
	for sq in _squads:
		var d: Dictionary = sq.duplicate(true)
		var cells := PackedVector2Array()
		for c in sq.order_cells:
			cells.append(Vector2(c))
		d.order_cells = cells
		d.erase("order_from")
		out.append(d)
	return out


## Contract: {valid, reason, cells (the snapped line), walkway (the cells that count)}.
func preview_squad_order(id: int, order: String, from := Vector2i(), to := Vector2i()) -> Dictionary:
	var out := {"valid": false, "reason": "", "cells": PackedVector2Array(), "walkway": PackedVector2Array()}
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif _squad(id).is_empty():
		out.reason = "ERR_UNKNOWN_SQUAD"
	elif not (order in ["man_wall", "guard", "return"]):
		out.reason = "ERR_UNKNOWN_ORDER"
	elif order != "return" and not _in_map(from):
		out.reason = "ERR_OFF_MAP"
	elif order == "man_wall":
		for c in _line(from, to):
			if not _in_map(c):
				break
			out.cells.append(Vector2(c))
			var info := get_cell_info(c)
			var k := str(info.structure)
			if (k == "wall" and bool(info.get("walkway", false))) or (k == "mg_nest" and bool(info.get("on_wall", false))):
				out.walkway.append(Vector2(c))
		if out.walkway.is_empty():
			out.reason = "ERR_NO_WALKWAY"
	elif order == "guard":
		out.cells.append(Vector2(from))
		var any := false
		for dy in range(-4, 5):
			for dx in range(-4, 5):
				var info := get_cell_info(from + Vector2i(dx, dy))
				if info.buildable and str(info.structure) == "":
					any = true
		if not any:
			out.reason = "ERR_NO_GROUND"
	out.valid = out.reason == ""
	return out


func _in_map(c: Vector2i) -> bool:
	return c.x >= 0 and c.y >= 0 and c.x < MAP.x and c.y < MAP.y


func order_squad(id: int, order: String, from := Vector2i(), to := Vector2i()) -> bool:
	var sq := _squad(id)
	var pv := preview_squad_order(id, order, from, to)
	if not pv.valid:
		return false
	match order:
		"man_wall":
			var cells: Array[Vector2i] = []
			for v in pv.walkway:
				cells.append(Vector2i(v))
			sq.order_cells = cells
		"guard":
			sq.order_cells = [from]
		"return":
			sq.order_cells = []
	sq.order = order
	sq.order_from = from
	for s in sq.soldiers:
		s.state = "moving"
	return true


func _squad(id: int) -> Dictionary:
	for sq in _squads:
		if int(sq.id) == id:
			return sq
	return {}


func _add_squad(kind: String) -> Dictionary:
	var n := int(_squad_numbers.get(kind, 0)) + 1
	_squad_numbers[kind] = n
	var soldiers := []
	for i in int(REQUISITIONS[kind].soldiers):
		soldiers.append({"name": "%s %s" % [FIRST[_rng.randi() % FIRST.size()], LAST[_rng.randi() % LAST.size()]],
			"hp": 100.0, "state": "reserve", "on_wall": false, "pos": cell_to_world(_cp) + Vector3(2 + i, 0, 6)})
	var sq := {"id": _next_squad_id, "kind": kind, "number": n,
		"name": ("Rifle Squad %d" if kind == "rifle_squad" else "Sniper Team %d") % n,
		"soldiers": soldiers, "order": "return", "order_cells": [], "order_from": Vector2i(-1, -1),
		"experience": 0, "kills": 0}
	_next_squad_id += 1
	_squads.append(sq)
	return sq


func can_upgrade_turret(cell: Vector2i) -> Dictionary:
	var s: Dictionary = _structures.get(cell, {})
	var out := {"valid": false, "cost": TURRET_UPGRADE_COST, "reason": ""}
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not _in_map(cell):
		out.reason = "ERR_OFF_MAP"
	elif str(s.get("kind", "")) != "mg_nest":
		out.reason = "ERR_NOT_TURRET"
	elif bool(s.get("automatic", false)):
		out.reason = "ERR_ALREADY_AUTOMATIC"
	elif not _done.has("auto_turret"):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = "auto_turret"
	elif _materials < TURRET_UPGRADE_COST:
		out.reason = "ERR_NO_MATERIALS"
	out.valid = out.reason == ""
	return out


func upgrade_turret(cell: Vector2i) -> bool:
	var s: Dictionary = _structures.get(cell, {})
	if not can_upgrade_turret(cell).valid:
		return false
	_materials -= TURRET_UPGRADE_COST
	s.automatic = true
	s.mode = "auto"
	_assign_jobs()
	return true


func set_turret_mode(cell: Vector2i, mode: String) -> bool:
	var s: Dictionary = _structures.get(cell, {})
	var k := str(s.get("kind", ""))
	if not (mode in ["auto", "horde_alert", "last_line", "hold"]):
		return false
	if k == "ciws" or (k == "mg_nest" and bool(s.get("automatic", false))):
		s.mode = mode
		_recompute_power()
		return true
	return false


func _tick_3d(dt: float) -> void:
	# Troop helicopter: 20 s in, 20 s on the ground (the squad steps off at touchdown), 20 s out.
	if _troop_t >= 0.0:
		_troop_t += dt
		if not _troop_landed and _troop_t >= TROOP_LEG_S:
			_troop_landed = true
			if _req_queue[0] == "aerostat":
				_req_queue.remove_at(0)
				_aerostat_land()
			else:
				var sq := _add_squad(_req_queue[0])
				_req_queue.remove_at(0)
				squad_arrived.emit(int(sq.id))
		if _troop_t >= 3.0 * TROOP_LEG_S:
			_troop_t = -1.0
			_start_troop_flight()
	# CIWS: spin up and heat while the dead are close at night (fake).
	var near := _is_night and not _zombies.is_empty()
	_ciws_fire = 0.0
	for c in _cells_of("ciws"):
		var s: Dictionary = _structures[c]
		if bool(s.get("debug_hold", false)):
			continue
		var firing: bool = near and str(s.mode) != "hold" and bool(s.powered)
		s.spin = clampf(float(s.spin) + (dt if firing else -dt * 0.5), 0.0, 1.0)
		s.heat = clampf(float(s.heat) + (dt / 8.0 if firing and float(s.spin) >= 1.0 else -dt / 5.0), 0.0, 1.0)
		if firing and float(s.spin) >= 1.0:
			_ciws_fire = 1.0
	# Automatic turrets: one alert per turret per 30 s when walkers show up.
	for c in _alert_cooldown.keys():
		_alert_cooldown[c] = float(_alert_cooldown[c]) - dt
	if near:
		for c in _cells_of("mg_nest"):
			if bool(_structures[c].get("automatic", false)) and float(_alert_cooldown.get(c, 0.0)) <= 0.0:
				_alert_cooldown[c] = 30.0
				turret_alert.emit(c)
	_update_soldiers(dt)


func _update_soldiers(_dt: float) -> void:
	if _soldier_root == null:
		return
	var t := Time.get_ticks_msec() / 1000.0
	var want := _soldier_count()
	while _soldier_root.get_child_count() < want:
		var m := _box_node(Vector3(0.5, 1.7, 0.5), Color("#56603f"))
		_soldier_root.add_child(m)
	var i := 0
	var barracks := _cells_of("barracks")
	var home := cell_to_world(barracks[0] if not barracks.is_empty() else _cp + Vector2i(0, 3))
	for sq in _squads:
		var cells: Array = sq.order_cells
		var n := (sq.soldiers as Array).size()
		for j in n:
			var s: Dictionary = sq.soldiers[j]
			var pos: Vector3
			var y := 0.85
			match str(sq.order):
				"man_wall":
					# Spread over the section and walk a little back and forth (patrol).
					var f := (float(j) + 0.5) / float(n) * float(cells.size())
					f = clampf(f + 0.6 * sin(t * 0.5 + j), 0.0, float(cells.size()) - 0.01)
					var c: Vector2i = cells[int(f)]
					pos = cell_to_world(c)
					y += 0.9 + 0.25 * int(_structures.get(c, {}).get("tier", 4))
					s.state = "firing" if (_is_night and not _zombies.is_empty() and j % 2 == 0) else "patrol"
					s.on_wall = true
				"guard":
					var a := TAU * float(j) / float(n)
					pos = cell_to_world(sq.order_from) + Vector3(cos(a), 0, sin(a)) * 3.0
					s.state = "firing" if (_is_night and not _zombies.is_empty()) else "guard"
					s.on_wall = false
				_:
					pos = home + Vector3(j * 1.0 - n * 0.5, 0, 3.5)
					s.state = "reserve"
					s.on_wall = false
			s.pos = pos
			var node := _soldier_root.get_child(i) as Node3D
			node.visible = true
			node.position = pos + Vector3(0, y, 0)
			i += 1
	while i < _soldier_root.get_child_count():
		(_soldier_root.get_child(i) as Node3D).visible = false
		i += 1


## Dev helpers (not in the contract), for screenshot demos.
func debug_add_squad(kind: String, order := "return", from := Vector2i(-1, -1), to := Vector2i(-1, -1)) -> int:
	var sq := _add_squad(kind)
	if order != "return":
		order_squad(int(sq.id), order, from, to)
	_update_soldiers(0.0)
	return int(sq.id)


func debug_squad(id: int, experience: int, kills: int, hp: Array = []) -> void:
	var sq := _squad(id)
	if sq.is_empty():
		return
	var promoted := clampi(experience, 0, 3) > int(sq.experience)
	sq.experience = clampi(experience, 0, 3)
	sq.kills = kills
	for i in mini(hp.size(), (sq.soldiers as Array).size()):
		sq.soldiers[i].hp = float(hp[i])
	if promoted:
		squad_promoted.emit(id, int(sq.experience))


func debug_lose_soldier(id: int, index := 0) -> void:
	var sq := _squad(id)
	if sq.is_empty() or index >= (sq.soldiers as Array).size():
		return
	var name := str(sq.soldiers[index].name)
	(sq.soldiers as Array).remove_at(index)
	soldier_lost.emit(id, name)
	if (sq.soldiers as Array).is_empty():
		_squads.erase(sq)


func debug_turret(cell: Vector2i, heat: float, spin: float) -> void:
	var s: Dictionary = _structures.get(cell, {})
	if s.is_empty():
		return
	s.heat = heat
	s.spin = spin
	s.debug_hold = true


func debug_place(kind: String, cell: Vector2i, rot := 0) -> bool:
	_materials += int(COSTS.get(kind, 0))
	for n in TREE:
		if kind in n[5]:
			debug_complete_research(n[0])
	return place(kind, cell, rot)


func debug_automatic(cell: Vector2i) -> bool:
	debug_complete_research("auto_turret")
	_materials += TURRET_UPGRADE_COST
	return upgrade_turret(cell)


func debug_wall_tier_line(from: Vector2i, to: Vector2i, tier: int) -> void:
	for c in _line(from, to):
		debug_set_wall_tier(c, tier)


# --- Step 3e: detection (fake) -------------------------------------------------
# Fog of war for the dead, motion sensors, drones, radar, minefields and the aerostat. Enough
# behaviour for the UI to have something to show; numbers from the 3e contract.

const SENSOR_R := 18.0
const DRONE_R := 35.0
const DRONE_SPEED := 18.0
const DRONE_ENDURANCE := 240.0
const DRONE_RECHARGE := 60.0
const DRONE_HOVER := 20.0
const MINE_COST := 4
const MINE_MAX := 12
const CONTACT_TTL := 30.0
const RADAR_TTL := 60.0

var _fog := true
var _seen := PackedByteArray()
var _vis_t := 0.0
var _mines := {}          # cell -> armed (bool)
var _mine_nodes := {}     # cell -> MeshInstance3D
var _drones := {}         # station anchor -> {state, pos, battery, target: Vector2, auto, hover, node}
var _drone_jobs: Array = []  # Vector2 points waiting for an auto drone (sensor alerts, mine blasts)
var _contacts: Array = [] # {id, x, y, count_est, source, age_s}
var _next_contact := 1
var _radar_t := 0.0
var _aerostat := {}       # {present, state, pos, target: Vector2, yaw, t, node}
var _intel_root: Node3D


func _reset_3e() -> void:
	_fog = true
	_seen = PackedByteArray()
	for c in _mine_nodes:
		(_mine_nodes[c] as Node).queue_free()
	_mines.clear()
	_mine_nodes.clear()
	for st in _drones:
		var n: Node = _drones[st].get("node")
		if is_instance_valid(n):
			n.queue_free()
	_drones.clear()
	_drone_jobs.clear()
	_contacts.clear()
	_next_contact = 1
	if is_instance_valid(_aerostat.get("node")):
		(_aerostat.node as Node).queue_free()
	_aerostat = {}
	_reset_air()
	_reset_arty()
	_reset_helis()
	_reset_gunship()
	if _intel_root == null:
		_intel_root = Node3D.new()
		_intel_root.name = "Intel"
		add_child(_intel_root)


func set_fog_of_war(enabled: bool) -> void:
	_fog = enabled


var _unlimited_points := false
var _creative := false
var _creative_hordes := false


func set_creative(enabled: bool) -> void:
	_creative = enabled
	_creative_hordes = false
	set_unlimited_points(enabled)


func set_creative_hordes(enabled: bool) -> void:
	_creative_hordes = _creative and enabled


func creative_horde(count: int) -> int:
	return count if _creative else 0


func creative_clear_dead() -> int:
	var n := _zombies.size() if _creative else 0
	if _creative:
		_zombies.clear()
	return n


func set_unlimited_points(enabled: bool) -> void:
	_unlimited_points = enabled
	if enabled:
		_rp = 99999.0
		_cpts = 99999.0
		_materials = 99999


func _seen_count() -> int:
	if not _fog:
		return _zombies.size()
	var n := 0
	for b in _seen:
		n += b
	return n


func _radar_range() -> float:
	return 225.0 if _done.has("radar_range") else 150.0


static func _round_count(n: int) -> int:
	for step in [5, 10, 25, 50]:
		if n <= step * 1.5:
			return step
	return 100


# Fog of war ---------------------------------------------------------------------------

func _vision_sources() -> Array:
	var out := []
	for c in _structures:
		var s: Dictionary = _structures[c]
		var r := 12.0 if _is_night else 20.0
		match str(s.kind):
			"mg_nest", "ciws":
				r = 30.0 if _is_night else 45.0
			"motion_sensor":
				if not bool(s.powered):
					continue
				r = SENSOR_R
		out.append([cell_to_world(c), r])
	out.append([cell_to_world(_cp), 12.0 if _is_night else 20.0])
	for st in _drones:
		var d: Dictionary = _drones[st]
		if str(d.state) in ["outbound", "on_station", "returning"]:
			out.append([d.pos, DRONE_R])
	if bool(_aerostat.get("present", false)) and str(_aerostat.state) != "inflating":
		out.append([_aerostat.pos, 60.0 if _is_night else 90.0])
	for a in _helis:  # air wing: an attack helicopter in the air lights 80 m around itself
		var h: Dictionary = _helis[a]
		if str(h.state) in HELI_FLYING:
			out.append([Vector3(float(h.x), 0.0, float(h.y)), HELI_VISION])
	if not _gs.is_empty() and str(_gs.state) == "on_station":  # gunship: 150 m around the orbit centre
		out.append([Vector3(float(_gs.tx), 0.0, float(_gs.ty)), GUNSHIP_VISION])
	return out


func _rebuild_vision() -> void:
	var src := _vision_sources()
	_seen.resize(_zombies.size())
	for i in _zombies.size():
		var z := _zombies[i]
		var seen := 0
		for v in src:
			var p: Vector3 = v[0]
			if Vector2(z.x - p.x, z.z - p.z).length() <= float(v[1]):
				seen = 1
				break
		_seen[i] = seen


# Contacts --------------------------------------------------------------------------------

func get_contacts() -> Array:
	return _contacts.duplicate(true)


## Walker groups (12 m clusters on a coarse grid) within `radius` of `centre` (radius < 0: all).
func _groups(centre: Vector3, radius: float) -> Array:
	var cells := {}
	for z in _zombies:
		if radius >= 0.0 and Vector2(z.x - centre.x, z.z - centre.z).length() > radius:
			continue
		var k := Vector2i(floori(z.x / 12.0), floori(z.z / 12.0))
		if not cells.has(k):
			cells[k] = [Vector3.ZERO, 0]
		cells[k][0] += z
		cells[k][1] += 1
	var out := []
	for k in cells:
		out.append([cells[k][0] / float(cells[k][1]), int(cells[k][1])])
	return out


func _add_contact(pos: Vector3, count: int, source: String) -> void:
	for c in _contacts:
		if Vector2(float(c.x) - pos.x, float(c.y) - pos.z).length() < 12.0:
			c.x = pos.x
			c.y = pos.z
			c.count_est = _round_count(count)
			c.source = source
			c.age_s = 0.0
			return
	_contacts.append({"id": _next_contact, "x": pos.x, "y": pos.z, "count_est": _round_count(count),
		"source": source, "age_s": 0.0})
	_next_contact += 1


# Minefields ------------------------------------------------------------------------------

static func _rect(from: Vector2i, to: Vector2i) -> Array[Vector2i]:
	# Clamped to 12 x 12 from the first corner, like the UI's drag.
	var d := (to - from).clamp(Vector2i(1 - MINE_MAX, 1 - MINE_MAX), Vector2i(MINE_MAX - 1, MINE_MAX - 1))
	to = from + d
	var out: Array[Vector2i] = []
	for y in range(mini(from.y, to.y), maxi(from.y, to.y) + 1):
		for x in range(mini(from.x, to.x), maxi(from.x, to.x) + 1):
			out.append(Vector2i(x, y))
	return out


func _mine_ok(c: Vector2i) -> bool:
	if not _in_map(c) or _mines.has(c):
		return false
	var info := get_cell_info(c)
	return bool(info.buildable) and str(info.structure) == ""


func can_place_mines(from: Vector2i, to: Vector2i) -> Dictionary:
	var n := 0
	for c in _rect(from, to):
		if _mine_ok(c):
			n += 1
	var reason := ""
	if _game_over:
		reason = "ERR_GAME_OVER"
	elif not _done.has("minefields"):
		reason = "ERR_NOT_RESEARCHED"
	elif n == 0:
		reason = "ERR_NOT_BUILDABLE"
	elif _dead_near(from, to):
		reason = "ERR_DEAD_NEARBY"
	elif n * MINE_COST > _materials:
		reason = "ERR_NO_MATERIALS"
	var out := {"ok": reason == "", "count": n, "cost": n * MINE_COST, "reason": reason}
	if reason == "ERR_NOT_RESEARCHED":
		out.requires = "minefields"
	return out


func _dead_near(from: Vector2i, to: Vector2i) -> bool:
	var a := cell_to_world(Vector2i(mini(from.x, to.x), mini(from.y, to.y))) - Vector3(7, 0, 7)
	var b := cell_to_world(Vector2i(maxi(from.x, to.x), maxi(from.y, to.y))) + Vector3(7, 0, 7)
	for z in _zombies:
		if z.x >= a.x and z.x <= b.x and z.z >= a.z and z.z <= b.z:
			return true
	return false


func place_mines(from: Vector2i, to: Vector2i) -> int:
	if not bool(can_place_mines(from, to).ok):
		return 0
	var n := 0
	for c in _rect(from, to):
		if _mine_ok(c):
			_set_mine(c, true)
			n += 1
	_materials -= n * MINE_COST
	return n


func rearm_mines(from: Vector2i, to: Vector2i) -> int:
	var spent: Array[Vector2i] = []
	for c in _rect(from, to):
		if _mines.has(c) and not bool(_mines[c]):
			spent.append(c)
	if spent.is_empty() or spent.size() * MINE_COST > _materials or _dead_near(from, to):
		return 0
	for c in spent:
		_set_mine(c, true)
	_materials -= spent.size() * MINE_COST
	return spent.size()


func clear_mines(from: Vector2i, to: Vector2i) -> int:
	var n := 0
	for c in _rect(from, to):
		if _mines.has(c):
			if bool(_mines[c]):
				_materials += MINE_COST / 2
			_mines.erase(c)
			(_mine_nodes[c] as Node).queue_free()
			_mine_nodes.erase(c)
			n += 1
	return n


## Cell index (y * width + x) and state byte (1 armed, 2 spent) pairs, flattened.
func get_mines() -> PackedInt32Array:
	var out := PackedInt32Array()
	for c in _mines:
		out.append(c.y * MAP.x + c.x)
		out.append(1 if bool(_mines[c]) else 2)
	return out


func _mine_count(armed: bool) -> int:
	var n := 0
	for c in _mines:
		if bool(_mines[c]) == armed:
			n += 1
	return n


func _set_mine(c: Vector2i, armed: bool) -> void:
	_mines[c] = armed
	if not _mine_nodes.has(c):
		var m := _box_node(Vector3(0.7, 0.06, 0.7), Color("#3d3527"))
		m.position = cell_to_world(c) + Vector3(0, 0.03, 0)
		_intel_root.add_child(m)
		_mine_nodes[c] = m
	var node: MeshInstance3D = _mine_nodes[c]
	(node.mesh as BoxMesh).size = Vector3(0.7, 0.06, 0.7) if armed else Vector3(1.7, 0.03, 1.7)
	((node.mesh as BoxMesh).material as StandardMaterial3D).albedo_color = Color("#4a4030") if armed else Color("#1f1c18")


func _tick_mines() -> void:
	for c in _mines.keys():
		if not bool(_mines[c]):
			continue
		var w := cell_to_world(c)
		var hit := false
		for z in _zombies:
			if absf(z.x - w.x) < 1.0 and absf(z.z - w.z) < 1.0:
				hit = true
				break
		if not hit:
			continue
		var kills := 0
		for i in range(_zombies.size() - 1, -1, -1):
			if Vector2(_zombies[i].x - w.x, _zombies[i].z - w.z).length() <= 3.0:
				_zombies.remove_at(i)
				kills += 1
		_killed += kills
		_set_mine(c, false)
		_noise = minf(100.0, _noise + 35.0)
		_add_contact(w, maxi(1, kills), "mine")
		_drone_jobs.append(Vector2(w.x, w.z))
		mine_blast.emit(c, kills)


# Motion sensors and radar --------------------------------------------------------------

func _tick_sensors(dt: float) -> void:
	for c in _cells_of("motion_sensor"):
		var s: Dictionary = _structures[c]
		s.cooldown = maxf(0.0, float(s.get("cooldown", 0.0)) - dt)
		var w := cell_to_world(c)
		var n := 0
		if bool(s.powered):
			for z in _zombies:
				if Vector2(z.x - w.x, z.z - w.z).length() <= SENSOR_R:
					n += 1
		var was := int(s.get("sensor_count", 0))
		s.sensor_count = n
		if n > 0 and was == 0 and float(s.cooldown) <= 0.0:
			s.cooldown = 30.0
			_add_contact(w, n, "sensor")
			_drone_jobs.append(Vector2(w.x, w.z))
			sensor_alert.emit(c, n)


func _tick_radar(dt: float) -> void:
	var radars := _cells_of("radar_tower")
	for c in radars:
		var dish: Node3D = (_structures[c].node as Node3D).get_node_or_null("Dish")
		if dish and bool(_structures[c].powered):
			dish.rotation.y += dt * TAU / 4.0
	_radar_t += dt
	if _radar_t < 4.0:
		return
	_radar_t = 0.0
	for c in radars:
		if not bool(_structures[c].powered):
			continue
		for g in _groups(cell_to_world(c), _radar_range()):
			_add_contact(g[0], int(g[1]), "radar")


# Drones ----------------------------------------------------------------------------------

func _add_drone(anchor: Vector2i) -> void:
	var node := _box_node(Vector3(0.9, 0.18, 0.9), Color("#2c3136"))
	_intel_root.add_child(node)
	var home := cell_to_world(anchor) + Vector3(1, 0, 1)
	_drones[anchor] = {"state": "docked", "pos": home, "battery": 1.0, "target": Vector2(home.x, home.z),
		"auto": true, "auto_radar": false, "hover": 0.0, "node": node}


func _drop_drone(cell: Vector2i) -> void:
	if _drones.has(cell):
		var n: Node = _drones[cell].get("node")
		if is_instance_valid(n):
			n.queue_free()
		_drones.erase(cell)


func _station(cell: Vector2i) -> Vector2i:
	return _occ.get(cell, cell)


func get_drones() -> Array:
	var out := []
	for st in _drones:
		var d: Dictionary = _drones[st]
		var to: Vector2 = d.target
		var p: Vector3 = d.pos
		out.append({"station": st, "state": d.state, "x": p.x, "y": p.z, "z": 35.0 if d.state != "docked" and d.state != "charging" else 0.0,
			"yaw": atan2(-(to.x - p.x), -(to.y - p.z)), "battery": d.battery, "target": to, "auto": d.auto})
	return out


func set_drone_auto(cell: Vector2i, enabled: bool) -> void:
	var st := _station(cell)
	if _drones.has(st):
		_drones[st].auto = enabled


func drone_investigate(cell: Vector2i, x: float, y: float) -> bool:
	var st := _station(cell)
	if not _drones.has(st):
		return false  # ERR_NO_DRONE
	var d: Dictionary = _drones[st]
	if float(d.battery) < 0.3:
		return false  # ERR_NOT_CHARGED
	var home := cell_to_world(st) + Vector3(1, 0, 1)
	var dist := Vector2(x - home.x, y - home.z).length()
	if dist * 2.0 > float(d.battery) * DRONE_ENDURANCE * DRONE_SPEED:
		return false  # ERR_OUT_OF_RANGE
	d.target = Vector2(x, y)
	d.state = "outbound"
	d.hover = DRONE_HOVER
	return true


func drone_recall(cell: Vector2i) -> void:
	var st := _station(cell)
	if _drones.has(st) and str(_drones[st].state) in ["outbound", "on_station"]:
		_drones[st].state = "returning"


func _tick_drones(dt: float) -> void:
	for st in _drones:
		var d: Dictionary = _drones[st]
		var home := cell_to_world(st) + Vector3(1, 0, 1)
		var powered := bool(_structures.get(st, {}).get("powered", false))
		match str(d.state):
			"docked", "charging":
				d.pos = home
				d.target = Vector2(home.x, home.z)
				if float(d.battery) < 1.0:
					d.state = "charging"
					if powered:
						d.battery = minf(1.0, float(d.battery) + dt / DRONE_RECHARGE)
				else:
					d.state = "docked"
				if bool(d.auto) and float(d.battery) >= 0.3 and not _drone_jobs.is_empty():
					var p: Vector2 = _drone_jobs.pop_front()
					drone_investigate(st, p.x, p.y)
			"outbound", "returning":
				var tgt: Vector2 = d.target
				var to: Vector3 = Vector3(tgt.x, 0, tgt.y) if d.state == "outbound" else home
				var v: Vector3 = to - (d.pos as Vector3)
				v.y = 0.0
				var step := DRONE_SPEED * dt
				d.battery = maxf(0.0, float(d.battery) - dt / DRONE_ENDURANCE)
				if v.length() <= step:
					d.pos = to
					if d.state == "outbound":
						d.state = "on_station"
					else:
						d.state = "charging"
				else:
					d.pos += v.normalized() * step
			"on_station":
				d.battery = maxf(0.0, float(d.battery) - dt / DRONE_ENDURANCE)
				d.hover = float(d.hover) - dt
				if float(d.hover) <= 0.0 or float(d.battery) < 0.15:
					var n := 0
					for z in _zombies:
						if Vector2(z.x - d.pos.x, z.z - d.pos.z).length() <= DRONE_R:
							n += 1
					if n > 0:
						_add_contact(d.pos, n, "drone")
					drone_report.emit(st, d.pos.x, d.pos.z, n)
					d.state = "returning"
		var node: Node3D = d.node
		node.position = d.pos + Vector3(0, 0.4 if str(d.state) in ["docked", "charging"] else 14.0, 0)


# Aerostat --------------------------------------------------------------------------------

func _aerostat_land() -> void:
	var at := cell_to_world(_cp + Vector2i(6, -2))
	var node := MeshInstance3D.new()
	var cap := CapsuleMesh.new()
	cap.radius = 2.2
	cap.height = 12.0
	var mat := StandardMaterial3D.new()
	mat.albedo_color = Color("#d9dbd6")
	cap.material = mat
	node.mesh = cap
	node.rotation = Vector3(0, 0, PI / 2.0)
	_intel_root.add_child(node)
	_aerostat = {"present": true, "state": "inflating", "pos": at, "target": Vector2(at.x, at.z), "yaw": 0.0,
		"t": 10.0, "node": node}


func move_aerostat(x: float, y: float) -> bool:
	if not bool(_aerostat.get("present", false)) or str(_aerostat.state) == "inflating":
		return false
	if x < 0.0 or y < 0.0 or x > MAP.x * CELL or y > MAP.y * CELL:
		return false
	_aerostat.target = Vector2(x, y)
	_aerostat.state = "moving"
	return true


func _aerostat_state() -> Dictionary:
	if not bool(_aerostat.get("present", false)):
		return {"present": false}
	var p: Vector3 = _aerostat.pos
	var h := 120.0 * (1.0 - float(_aerostat.t) / 10.0) if _aerostat.state == "inflating" else 120.0
	return {"present": true, "state": _aerostat.state, "x": p.x, "y": p.z, "z": h, "yaw": _aerostat.yaw,
		"target": _aerostat.target}


func _tick_aerostat(dt: float) -> void:
	if not bool(_aerostat.get("present", false)):
		return
	var node: Node3D = _aerostat.node
	match str(_aerostat.state):
		"inflating":
			_aerostat.t = float(_aerostat.t) - dt
			var k := clampf(1.0 - float(_aerostat.t) / 10.0, 0.1, 1.0)
			node.scale = Vector3.ONE * k
			if float(_aerostat.t) <= 0.0:
				_aerostat.t = 0.0
				_aerostat.state = "holding"
				node.scale = Vector3.ONE
				aerostat_arrived.emit()
		"moving":
			var tgt: Vector2 = _aerostat.target
			var to := Vector3(tgt.x, 0, tgt.y)
			var v: Vector3 = to - (_aerostat.pos as Vector3)
			var step := 3.0 * dt
			if v.length() <= step:
				_aerostat.pos = to
				_aerostat.state = "holding"
			else:
				_aerostat.pos += v.normalized() * step
				_aerostat.yaw = atan2(-v.x, -v.z)
	var k2 := clampf(1.0 - float(_aerostat.t) / 10.0, 0.0, 1.0)
	node.position = _aerostat.pos + Vector3(0, 3.0 + 27.0 * k2, 0)
	node.rotation = Vector3(0, float(_aerostat.yaw) + PI / 2.0, PI / 2.0)


# Tick ------------------------------------------------------------------------------------

func _tick_3e(dt: float) -> void:
	_tick_sensors(dt)
	_tick_radar(dt)
	_tick_drones(dt)
	_tick_aerostat(dt)
	_tick_air(dt)
	_tick_arty(dt)
	_tick_helis(dt)
	_tick_gunship(dt)
	_tick_mines()
	for i in range(_contacts.size() - 1, -1, -1):
		var c: Dictionary = _contacts[i]
		c.age_s = float(c.age_s) + dt
		if float(c.age_s) > (RADAR_TTL if c.source == "radar" else CONTACT_TTL):
			_contacts.remove_at(i)
	_vis_t -= dt
	if _vis_t <= 0.0:
		_vis_t = 0.25
		_rebuild_vision()


## Dev helpers (not in the contract), for screenshot demos.
func debug_contact(x: float, y: float, count: int, source: String, age := 0.0) -> void:
	_contacts.append({"id": _next_contact, "x": x, "y": y, "count_est": _round_count(count), "source": source,
		"age_s": age})
	_next_contact += 1


func debug_mines(from: Vector2i, to: Vector2i, spent_every := 0) -> int:
	_done["minefields"] = true
	var n := 0
	for c in _rect(from, to):
		if _mine_ok(c):
			_set_mine(c, spent_every <= 0 or n % spent_every != 0)
			n += 1
	return n


func debug_drone(cell: Vector2i, state: String, battery: float, x := 0.0, y := 0.0) -> void:
	var st := _station(cell)
	if not _drones.has(st):
		return
	var d: Dictionary = _drones[st]
	d.state = state
	d.battery = battery
	if state in ["outbound", "on_station", "returning"]:
		d.target = Vector2(x, y)
		var home := cell_to_world(st) + Vector3(1, 0, 1)
		d.pos = home.lerp(Vector3(x, 0, y), 0.6 if state != "on_station" else 1.0)
		d.hover = 1e9 if state == "on_station" else DRONE_HOVER


func debug_aerostat(x: float, y: float, state := "holding") -> void:
	if not bool(_aerostat.get("present", false)):
		_aerostat_land()
	_aerostat.t = 0.0
	_aerostat.pos = Vector3(x, 0, y)
	_aerostat.target = Vector2(x, y)
	_aerostat.state = state
	if state == "moving":
		_aerostat.target = Vector2(x + 60.0, y - 40.0)


func debug_roaming_horde(x: float, y: float, count := 60) -> void:
	for i in count:
		var a := _rng.randf() * TAU
		var r := _rng.randf() * 9.0
		_zombies.append(Vector3(x + cos(a) * r, 0, y + sin(a) * r))
	roaming_horde_spawned.emit()


func debug_sensor_count(cell: Vector2i, n: int) -> void:
	if _structures.has(cell):
		_structures[cell].sensor_count = n


# =============================================================================
# --- Step 3f: vehicles outside the fort and roads (fake) — DesignPiet UI stub ---
# Everything below mirrors docs/ARCHITECTURE.md "Step 3f contract" closely enough to drive the
# UI: roads (place / can_place / remove), garage + heavy hangar bays, vehicle requisitions
# delivered by road convoy, orders (move / patrol / sortie / guard / return / load / unload),
# lights, fuel / ammo flags and the three signals. Movement is straight-line, no A*.
# Stub extras beyond the contract (the UI reads them only when present): get_vehicles().eta_s
# for inbound vehicles, check_vehicle_order().route, get_cell_info().bays on vehicle buildings.
# =============================================================================

## id -> {cost, crew, bay ("M"/"L"), requires, hp, speed (off-road m/s), name}
const VEHICLES_3F := {
	"patrol_4x4": {"cost": 90, "crew": 2, "bay": "M", "requires": "motor_pool", "hp": 400.0, "speed": 7.0, "name": "Patrol"},
	"mrap": {"cost": 160, "crew": 3, "bay": "M", "requires": "motor_pool", "hp": 900.0, "speed": 5.0, "name": "MRAP"},
	"apc": {"cost": 220, "crew": 3, "bay": "M", "requires": "motor_pool", "hp": 1300.0, "speed": 5.0, "name": "APC"},
	"mbt": {"cost": 400, "crew": 4, "bay": "L", "requires": "heavy_armour", "hp": 4000.0, "speed": 4.0, "name": "Tank"},
	"mlrs": {"cost": 350, "crew": 3, "bay": "L", "requires": "mlrs", "hp": 600.0, "speed": 5.0, "name": "MLRS"},
	"fuel_tanker": {"cost": 60, "crew": 1, "bay": "M", "requires": "fuel_runs", "hp": 300.0, "speed": 5.0, "name": "Tanker"},
	"outpost_kit": {"cost": 100, "crew": 5, "bay": "M", "requires": "outpost_kit", "hp": 300.0, "speed": 5.0, "name": "Outpost"},
}
const ROAD_COST_3F := {"path": 1, "road": 3}
const ROAD_SPEED_3F := {"path": 1.3, "road": 1.7}

var _roads := {}            # cell -> "path" / "road" (player-laid)
var _road_nodes := {}       # cell -> MeshInstance3D
var _road_root: Node3D
var _vehicles: Array = []   # see _new_vehicle()
var _next_vehicle_id := 1
var _vehicle_numbers := {}
var _convoy: Array = []     # vehicle ids still driving in
var _vehicle_root: Node3D


func _reset_3f() -> void:
	_roads.clear()
	_vehicles.clear()
	_next_vehicle_id = 1
	_vehicle_numbers.clear()
	_convoy.clear()
	for root_name in ["_road_root", "_vehicle_root"]:
		var r: Node3D = get(root_name)
		if r == null:
			r = Node3D.new()
			r.name = "Roads" if root_name == "_road_root" else "Vehicles"
			add_child(r)
			set(root_name, r)
		for c in r.get_children():
			c.queue_free()
	_road_nodes.clear()


# Roads ------------------------------------------------------------------------------------

func _road_kind(cell: Vector2i) -> String:
	if _roads.has(cell):
		return str(_roads[cell])
	if _terrain(cell) == "road":
		return "road"  # existing map roads count as "road"
	return ""


func _cell_info_3f(cell: Vector2i, out: Dictionary, s: Dictionary) -> void:
	out.road = _road_kind(cell)
	var kind := str(s.get("kind", ""))
	if kind in ["garage", "heavy_hangar"]:
		var anchor: Vector2i = _occ.get(cell, cell)
		var bays := []
		for i in 2:
			var e := {"size": "M" if kind == "garage" else "L", "vehicle": -1, "repair": 0.0}
			for v in _vehicles:
				if v.bay == anchor and int(v.bay_i) == i and str(v.state) == "parked":
					e.vehicle = int(v.id)
					e.repair = float(v.hp) / float(v.hp_max)
			bays.append(e)
		out.bays = bays
		out.apron = []  # core 3f playtest: ids on this building's apron (the stub parks none there)


func can_place_road(from: Vector2i, to: Vector2i, kind: String) -> Dictionary:
	var out := {"ok": false, "count": 0, "cost": 0, "reason": ""}
	if not ROAD_COST_3F.has(kind):
		out.reason = "ERR_UNKNOWN_KIND"
		return out
	if kind == "road" and not _done.has("paved_roads"):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = "paved_roads"
		return out
	var cells := PackedVector2Array()
	for c in _line(from, to):
		var have := _road_kind(c)
		var info := _cell_info_base(c, _terrain(c), _structures.get(_occ.get(c, c), {}))
		if str(info.structure) == "gate" or have == kind or have == "road":
			continue
		if _terrain(c) == "water" or str(info.structure) != "" or _in_cp(c):
			out.reason = "ERR_NOT_BUILDABLE"
			continue
		cells.append(Vector2(c))
		out.cost += ROAD_COST_3F[kind] - (ROAD_COST_3F.path if have == "path" else 0)
	out.count = cells.size()
	out.cells = cells
	if out.reason == "" and out.count == 0:
		out.reason = "ERR_NOT_BUILDABLE"
	if out.reason == "" and out.cost > _materials:
		out.reason = "ERR_NO_MATERIALS"
	out.ok = out.reason == ""
	return out


func place_road(from: Vector2i, to: Vector2i, kind: String) -> int:
	var r := can_place_road(from, to, kind)
	if not r.ok:
		return 0
	for v in r.cells:
		_set_road(Vector2i(v), kind)
	_materials -= int(r.cost)
	return int(r.count)


func remove_road(from: Vector2i, to: Vector2i) -> int:
	var n := 0
	for c in _line(from, to):
		if _roads.has(c):
			_roads.erase(c)
			if is_instance_valid(_road_nodes.get(c)):
				_road_nodes[c].queue_free()
			_road_nodes.erase(c)
			n += 1
	return n


func _set_road(c: Vector2i, kind: String) -> void:
	_roads[c] = kind
	if is_instance_valid(_road_nodes.get(c)):
		_road_nodes[c].queue_free()
	var n := _box_node(Vector3(2.0, 0.04, 2.0), Color("#8f8470") if kind == "path" else Color("#3f4447"))
	n.position = cell_to_world(c) + Vector3(0, 0.03, 0)
	_road_root.add_child(n)
	_road_nodes[c] = n


func _place_reason_3f(kind: String, cells: Array, rotation: int) -> String:
	for c in cells:
		if _roads.has(c):
			return "ERR_ROAD"
	if not (kind in ["garage", "heavy_hangar"]):
		return ""
	# Loose access check: any road / path / gate within 2 cells of the footprint.
	var mn := Vector2i(1 << 20, 1 << 20)
	var mx := Vector2i(-1, -1)
	for c in cells:
		mn = Vector2i(mini(mn.x, c.x), mini(mn.y, c.y))
		mx = Vector2i(maxi(mx.x, c.x), maxi(mx.y, c.y))
	for y in range(mn.y - 2, mx.y + 3):
		for x in range(mn.x - 2, mx.x + 3):
			var c := Vector2i(x, y)
			if _road_kind(c) != "" or str(_structures.get(c, {}).get("kind", "")) == "gate":
				return ""
	return "ERR_NO_ROAD_ACCESS"


func debug_road(from: Vector2i, to: Vector2i, kind := "path") -> void:
	for c in _line(from, to):
		_set_road(c, kind)


# Requisitions and convoys -------------------------------------------------------------------

func _crew_3f() -> int:
	var n := 0
	for v in _vehicles:
		if str(v.state) != "destroyed":
			n += int(VEHICLES_3F[v.kind].crew)
	return n


func _vehicles_alive() -> int:
	return _vehicles.filter(func(v: Dictionary) -> bool: return str(v.state) not in ["destroyed", "inbound"]).size()


func _vehicles_out() -> int:
	var n := 0
	for v in _vehicles:
		if str(v.state) in ["driving", "engaging"] and Vector2(v.pos.x, v.pos.z).distance_to(Vector2(cell_to_world(_cp).x, cell_to_world(_cp).z)) > 22.0:
			n += 1
	return n


func _convoy_queue() -> PackedStringArray:
	var out := PackedStringArray()
	for id in _convoy:
		var v := _vehicle(int(id))
		if not v.is_empty():
			out.append(str(v.kind))
	return out


func _vehicle_requisitions() -> Array:
	var out := []
	var has_gate := not _cells_of("gate").is_empty()
	var hangar := not _cells_of("heavy_hangar").is_empty()
	for id in VEHICLES_3F:
		var r: Dictionary = VEHICLES_3F[id]
		var reason := ""
		if _game_over:
			reason = "ERR_GAME_OVER"
		elif not _done.has(r.requires):
			reason = "ERR_NOT_RESEARCHED"
		elif _req_queue.size() + _convoy.size() >= REQ_QUEUE_MAX:
			reason = "ERR_QUEUE_FULL"
		elif not has_gate:
			reason = "ERR_NO_GATE"
		elif r.bay == "L" and not hangar:
			reason = "ERR_NO_BAY_TYPE"
		elif _free_beds() < int(r.crew):
			reason = "ERR_NO_BEDS"
		elif _cpts < float(r.cost):
			reason = "ERR_NO_CP"
		var e := {"id": id, "cost": r.cost, "soldiers": 0, "crew": r.crew, "beds": r.crew, "bay": r.bay,
			"available": reason == "", "reason": reason, "gate": "vehicle_gate" if id in ["apc", "mbt", "mlrs"] else "gate"}
		if reason == "ERR_NOT_RESEARCHED":
			e.requires = r.requires
		out.append(e)
	return out


func _requisition_vehicle(id: String) -> bool:
	for r in _vehicle_requisitions():
		if r.id == id and r.available:
			_cpts -= float(r.cost)
			var v := _new_vehicle(id)
			v.state = "inbound"
			v.pos = cell_to_world(Vector2i(MAP.x - 1, 150))
			var gate := _gate_cell()
			v.waypoints = [cell_to_world(gate + Vector2i(0, 4)), cell_to_world(gate), cell_to_world(gate + Vector2i(0, -3))]
			_convoy.append(v.id)
			requisition_inbound.emit(id, _eta(v))
			return true
	return false


func _gate_cell() -> Vector2i:
	var g := _cells_of("gate")
	return g[0] if not g.is_empty() else _cp + Vector2i(3, 10)


func _eta(v: Dictionary) -> float:
	var d := 0.0
	var p: Vector3 = v.pos
	for w in v.waypoints:
		d += Vector2(w.x - p.x, w.z - p.z).length()
		p = w
	return d / (float(VEHICLES_3F[v.kind].speed) * 1.4)


func _new_vehicle(kind: String) -> Dictionary:
	var n := int(_vehicle_numbers.get(kind, 0)) + 1
	_vehicle_numbers[kind] = n
	var r: Dictionary = VEHICLES_3F[kind]
	var crew := []
	for i in int(r.crew):
		crew.append("%s %s" % [FIRST[_rng.randi() % FIRST.size()], LAST[_rng.randi() % LAST.size()]])
	var v := {"id": _next_vehicle_id, "kind": kind, "name": "%s %d" % [r.name, n], "pos": cell_to_world(_cp), "yaw": 0.0,
		"hp": float(r.hp), "hp_max": float(r.hp), "order": "return", "order_points": [], "state": "parked",
		"speed": 0.0, "lights": false, "crew": crew, "squad_aboard": -1, "waypoints": [], "bay": Vector2i(-1, -1),
		"bay_i": -1, "t": 0.0, "fuel_override": -1, "ammo_override": -1, "firing": false, "node": null}
	_next_vehicle_id += 1
	_vehicles.append(v)
	v.node = _vehicle_node(kind)
	_vehicle_root.add_child(v.node)
	return v


func _vehicle_node(kind: String) -> Node3D:
	var dims := {"patrol_4x4": Vector3(2.2, 1.6, 4.6), "mrap": Vector3(2.6, 2.6, 6.0),
		"apc": Vector3(2.8, 2.2, 7.8), "mbt": Vector3(3.6, 2.0, 7.6), "mlrs": Vector3(2.9, 2.8, 7.6), "fuel_tanker": Vector3(2.4, 2.8, 7.0), "outpost_kit": Vector3(2.4, 2.8, 7.0)}
	var d: Vector3 = dims[kind]
	var root := Node3D.new()
	var body := _box_node(d, Color("#4f5634"))
	body.position.y = d.y * 0.5
	root.add_child(body)
	var tur := _box_node(Vector3(d.x * 0.55, 0.7, d.x * 0.7), Color("#434a2c"))
	tur.position = Vector3(0, d.y + 0.35, -0.3)
	root.add_child(tur)
	var gun := _box_node(Vector3(0.2, 0.2, 4.5 if kind == "mbt" else 1.6), Color("#23261d"))
	gun.position = Vector3(0, d.y + 0.4, -(2.2 if kind == "mbt" else 1.1))
	root.add_child(gun)
	var lamp := SpotLight3D.new()
	lamp.name = "Lamp"
	lamp.light_color = Color("#FFF1C9")
	lamp.light_energy = 3.0
	lamp.spot_range = 30.0
	lamp.position = Vector3(0, 1.2, -d.z * 0.5)
	lamp.visible = false
	root.add_child(lamp)
	return root


func _vehicle(id: int) -> Dictionary:
	for v in _vehicles:
		if int(v.id) == id:
			return v
	return {}


## A free bay of a fitting building: [anchor, index], or [] (apron).
func _free_bay(kind: String) -> Array:
	var kinds := ["heavy_hangar"] if VEHICLES_3F[kind].bay == "L" else ["garage", "heavy_hangar"]
	for k in kinds:
		for a in _cells_of(k):
			for i in 2:
				var taken := false
				for v in _vehicles:
					if v.bay == a and int(v.bay_i) == i and str(v.state) != "destroyed":
						taken = true
				if not taken:
					return [a, i]
	return []


func _bay_point(anchor: Vector2i, i: int) -> Vector3:
	var s: Dictionary = _structures.get(anchor, {})
	var sz := get_footprint(str(s.get("kind", "garage")), int(s.get("rot", 0)))
	var a := cell_to_world(anchor)
	var b := cell_to_world(anchor + sz - Vector2i.ONE)
	var mid := (a + b) * 0.5
	var along := Vector3((b.x - a.x) * 0.25, 0, 0) if sz.x >= sz.y else Vector3(0, 0, (b.z - a.z) * 0.25)
	return mid + (along if i == 1 else -along)


func _home_point(v: Dictionary) -> Vector3:
	var bay := _free_bay(str(v.kind)) if v.bay.x < 0 else [v.bay, v.bay_i]
	if bay.is_empty():
		return cell_to_world(_gate_cell() + Vector2i(0, -3 - int(v.id)))  # apron by the gate
	v.bay = bay[0]
	v.bay_i = bay[1]
	return _bay_point(bay[0], bay[1])


# Vehicle API -------------------------------------------------------------------------------

func get_vehicles() -> Array:
	var out := []
	for v in _vehicles:
		var pts := []
		for q in v.order_points:
			pts.append(q)
		var fuel_ok: bool = _fuel > 0.0 if int(v.fuel_override) < 0 else int(v.fuel_override) == 1
		var ammo_ok: bool = _ammo > 0 if int(v.ammo_override) < 0 else int(v.ammo_override) == 1
		var e := {"id": v.id, "kind": v.kind, "name": v.name, "x": v.pos.x, "y": v.pos.z, "pos": v.pos, "yaw": v.yaw,
			"hp": v.hp, "hp_max": v.hp_max, "order": v.order, "order_points": pts, "state": v.state, "speed": v.speed,
			"lights": v.lights, "crew": PackedStringArray(v.crew), "squad_aboard": v.squad_aboard, "turret_yaw": v.yaw,
			"turret_pitch": 0.0, "firing": v.firing, "ammo_ok": ammo_ok, "fuel_ok": fuel_ok,
			# Core 3f review: engine off in a bay, parked home or on silent watch (holding, no target).
			"engine": str(v.state) in ["driving", "engaging", "loading", "inbound"]}
		if str(v.state) == "inbound":
			e.eta_s = _eta(v)
		if str(v.kind) == "fuel_tanker":  # stub: drives there and waits, no litres move
			e.load = 0.0
			e.load_max = 100.0
			e.leg = "out" if str(v.order) == "fuel_run" else ""
			e.station = 0 if str(v.order) == "fuel_run" else -1
		if str(v.kind) == "outpost_kit":  # stub: up as soon as it stands there
			e.post = "up" if str(v.order) == "deploy" and str(v.state) == "parked" else ""
			e.post_up = 1.0 if e.post == "up" else 0.0
			e.post_next = ""
			e.radar_range = 100.0
			e.notice_range = 30.0
			e.hunters = 0
		out.append(e)
	return out


func check_vehicle_order(id: int, order: String, a: Vector2, b: Vector2) -> Dictionary:
	var v := _vehicle(id)
	var out := {"ok": false, "reason": ""}
	if v.is_empty() or str(v.state) == "destroyed":
		out.reason = "ERR_UNKNOWN_VEHICLE"
	elif not (order in ["move", "patrol", "sortie", "guard", "return", "load", "unload", "fuel_run", "deploy"]):
		out.reason = "ERR_UNKNOWN_ORDER"
	elif order != "return" and _fuel <= 0.0:
		out.reason = "ERR_NO_FUEL"
	elif order in ["load", "unload"] and str(v.kind) != "apc":
		out.reason = "ERR_NOT_APC"
	elif order == "fuel_run" and str(v.kind) != "fuel_tanker":
		out.reason = "ERR_NOT_TANKER"
	elif order == "deploy" and str(v.kind) != "outpost_kit":
		out.reason = "ERR_NOT_OUTPOST"
	elif order == "load":
		var sq := _squad(int(b.x))
		if int(v.squad_aboard) >= 0:
			out.reason = "ERR_FULL"
		elif sq.is_empty():
			out.reason = "ERR_UNKNOWN_SQUAD"
		else:
			var sum := Vector3.ZERO
			for so in sq.soldiers:
				sum += so.pos
			sum /= maxf(1, (sq.soldiers as Array).size())
			if Vector2(sum.x - v.pos.x, sum.z - v.pos.z).length() > 60.0:
				out.reason = "ERR_SQUAD_FAR"
	elif order in ["move", "patrol", "sortie", "guard", "deploy"]:
		for p in ([a, b] if order == "patrol" else [a]):
			var c := world_to_cell(Vector3(p.x, 0, p.y))
			if c.x < 0 or str(_structures.get(_occ.get(c, c), {}).get("kind", "")) not in ["", "gate"]:
				out.reason = "ERR_UNREACHABLE"
			elif _terrain(c) == "water":
				out.reason = "ERR_NO_ROUTE" # core 3f review: no drivable route (water, walls, slopes, mines)
		var route := PackedVector2Array([Vector2(v.pos.x, v.pos.z), a])
		if order == "patrol":
			route.append(b)
		out.route = route
	out.ok = out.reason == ""
	return out


func order_vehicle(id: int, order: String, a: Vector2, b: Vector2) -> bool:
	var v := _vehicle(id)
	if not check_vehicle_order(id, order, a, b).ok:
		return false
	v.order = order
	v.t = 0.0
	match order:
		"move", "sortie", "guard", "fuel_run", "deploy":
			v.order_points = [a]
			v.waypoints = [Vector3(a.x, 0, a.y)]
		"patrol":
			v.order_points = [a, b]
			v.waypoints = [Vector3(a.x, 0, a.y)]
		"return":
			v.order_points = []
			v.waypoints = [_home_point(v)]
		"load":
			v.squad_aboard = int(b.x)
			v.state = "loading"
			v.waypoints = []
			v.t = 0.0
			return true
		"unload":
			v.squad_aboard = -1
			v.order = "move"
			v.order_points = [Vector2(v.pos.x, v.pos.z)]
			v.waypoints = []
			return true
	if order != "return":
		v.bay = Vector2i(-1, -1)
		v.bay_i = -1
	v.state = "driving"
	return true


var _plant_on := false


## Stub: ours from the start, one pylon still down.
func get_coal_plant() -> Dictionary:
	var p := cell_to_world(_cp + Vector2i(-90, -60))
	return {"pos": p, "x": p.x, "y": p.z, "held": true, "started": _plant_on, "on": _plant_on, "connected": _plant_on, "kw": 0.0,
		"kw_max": 250.0, "start_cost": 0 if _plant_on else 400, "dead": 0, "contested": false, "claim": 1.0, "pylons": 5,
		"pylons_down": 1, "reason": ""}


func set_coal_plant(on: bool) -> bool:
	_plant_on = on
	return true


func get_old_pylons() -> Array:
	var out := []
	for i in 5:
		var p := cell_to_world(_cp + Vector2i(-75 + 14 * i, -50 + 9 * i))
		out.append({"x": p.x, "y": p.z, "pos": p, "standing": i != 2, "fix": 0.0, "contested": false})
	return out


## Two fixed stations: one still to claim, one empty.
func get_petrol_stations() -> Array:
	var out := []
	for i in 2:
		var p := cell_to_world(_cp + Vector2i(50 - 90 * i, 20))
		out.append({"id": i, "pos": p, "x": p.x, "y": p.z, "fuel": 1000.0 * (1 - i), "fuel_max": 1000.0,
			"claimed": i == 1, "contested": false, "claim": float(i), "tankers": 0})
	return out


func set_vehicle_lights(id: int, on: bool) -> void:
	var v := _vehicle(id)
	if not v.is_empty():
		v.lights = on


func _tick_3f(dt: float) -> void:
	for v in _vehicles.duplicate():
		if str(v.state) == "destroyed":
			v.t += dt
			if v.t > 60.0:
				if is_instance_valid(v.node):
					v.node.queue_free()
				_vehicles.erase(v)
			continue
		var r: Dictionary = VEHICLES_3F[v.kind]
		var fuel_ok: bool = _fuel > 0.0 if int(v.fuel_override) < 0 else int(v.fuel_override) == 1
		match str(v.state):
			"loading":
				v.t += dt
				if v.t > 4.0:
					v.state = "parked"
			"engaging":
				v.t += dt
				v.firing = fmod(v.t, 1.0) < 0.5
				if v.t > 12.0 and str(v.order) == "sortie":
					v.firing = false
					v.order = "return"
					v.order_points = []
					v.waypoints = [_home_point(v)]
					v.state = "driving"
					vehicle_order_done.emit(int(v.id), "sortie")
			"driving", "inbound":
				if not fuel_ok and str(v.order) != "return" and str(v.state) != "inbound":
					v.speed = 0.0
				elif v.waypoints.is_empty():
					_arrive(v)
				else:
					var w: Vector3 = v.waypoints[0]
					var to := Vector3(w.x - v.pos.x, 0, w.z - v.pos.z)
					var c := world_to_cell(v.pos)
					var sp: float = float(r.speed) * float(ROAD_SPEED_3F.get(_road_kind(c), 1.0))
					if not fuel_ok:
						sp *= 0.3
					v.speed = sp
					var step := sp * dt
					if to.length() <= step:
						v.pos = Vector3(w.x, 0, w.z)
						v.waypoints.remove_at(0)
					else:
						v.pos += to.normalized() * step
						v.yaw = atan2(-to.x, -to.z)
					if str(v.state) != "inbound":
						_fuel = maxf(0.0, _fuel - dt * 0.02)
			"parked":
				v.speed = 0.0
				if v.bay.x >= 0 and v.hp < v.hp_max:
					v.hp = minf(v.hp_max, v.hp + v.hp_max * 0.02 * dt * MINUTES_PER_SECOND)
		if is_instance_valid(v.node):
			(v.node as Node3D).position = v.pos
			(v.node as Node3D).rotation.y = v.yaw
			(v.node.get_node("Lamp") as Light3D).visible = bool(v.lights)


func _arrive(v: Dictionary) -> void:
	match str(v.state):
		"inbound":
			_convoy.erase(v.id)
			v.order = "return"
			v.waypoints = [_home_point(v)]
			v.state = "driving"
			vehicle_arrived.emit(int(v.id))
			return
	match str(v.order):
		"patrol":
			var pts: Array = v.order_points
			var at := Vector2(v.pos.x, v.pos.z)
			var nxt: Vector2 = pts[1] if at.distance_to(pts[0]) < 1.0 else pts[0]
			v.waypoints = [Vector3(nxt.x, 0, nxt.y)]
		"sortie":
			v.state = "engaging"
			v.t = 0.0
		"move":
			v.state = "parked"
			vehicle_order_done.emit(int(v.id), "move")
		_:
			v.state = "parked"


# Debug helpers (dev only) -------------------------------------------------------------------

## Adds a vehicle at once: parked in a free bay (or by the gate), or at `cell`.
func debug_add_vehicle(kind: String, cell := Vector2i(-1, -1)) -> int:
	var v := _new_vehicle(kind)
	if cell.x >= 0:
		v.pos = cell_to_world(cell)
	else:
		v.pos = _home_point(v)
	(v.node as Node3D).position = v.pos
	return int(v.id)


## Sets condition (0..1), fuel / ammo flags (1 ok, 0 empty, -1 follow the stores), lights, order.
func debug_vehicle(id: int, hp_frac := 1.0, fuel := -1, ammo := -1, lights := false) -> void:
	var v := _vehicle(id)
	if v.is_empty():
		return
	v.hp = v.hp_max * clampf(hp_frac, 0.0, 1.0)
	v.fuel_override = fuel
	v.ammo_override = ammo
	v.lights = lights


## Starts a convoy for `kind` without CP / research checks.
func debug_convoy(kind: String) -> int:
	var v := _new_vehicle(kind)
	v.state = "inbound"
	v.pos = cell_to_world(Vector2i(MAP.x - 1, 150))
	var gate := _gate_cell()
	v.waypoints = [cell_to_world(gate + Vector2i(0, 4)), cell_to_world(gate), cell_to_world(gate + Vector2i(0, -3))]
	_convoy.append(v.id)
	requisition_inbound.emit(kind, _eta(v))
	return int(v.id)


func debug_destroy_vehicle(id: int) -> void:
	var v := _vehicle(id)
	if v.is_empty():
		return
	v.state = "destroyed"
	v.hp = 0.0
	v.t = 0.0
	vehicle_lost.emit(int(v.id), str(v.name))



# Air support (scout heli payloads): simple stand-ins for DPWorld.air_support / can_air_support ----

const AIR_COST := {"lure_drop": 30, "bomb_run": 50}
const SCOUT_SPEED := 45.0
const BOMB_HURT_R := 18.0
const DECOY_PULL_R := 160.0
const LURE_SIEGE_R := 60.0  # walkers this close to the base never join a decoy (the siege stays on)
var _scout := {}          # {phase: inbound/over_target/outbound, kind, t, from, to, eta, node}
var _air_cool := 0.0
var _decoys: Array = []   # {x, y, t_left, members, node}


func _reset_air() -> void:
	if is_instance_valid(_scout.get("node")):
		(_scout.node as Node).queue_free()
	_scout = {}
	_air_cool = 0.0
	for d in _decoys:
		if is_instance_valid(d.get("node")):
			(d.node as Node).queue_free()
	_decoys.clear()


func _air_entry(x: float, y: float) -> Vector3:
	var mw := MAP.x * CELL
	var mh := MAP.y * CELL
	var d := [x, mw - x, y, mh - y]
	var m: float = d.min()
	if m == d[0]:
		return Vector3(0, 0, y)
	if m == d[1]:
		return Vector3(mw, 0, y)
	if m == d[2]:
		return Vector3(x, 0, 0)
	return Vector3(x, 0, mh)


func can_air_support(kind: String, x: float, y: float) -> Dictionary:
	var cost: int = AIR_COST.get(kind, 0)
	var on_map := is_finite(x) and is_finite(y) and x >= 0.0 and y >= 0.0 and x <= MAP.x * CELL and y <= MAP.y * CELL
	var eta := 0.0
	if on_map:
		var e := _air_entry(x, y)
		eta = maxf(0.5, Vector2(x - e.x, y - e.z).length() / SCOUT_SPEED)
	var bc := get_base_center()
	var cp := Vector3(bc.x, 0.0, bc.y)
	var why := ""
	if _game_over:
		why = "ERR_GAME_OVER"
	elif not AIR_COST.has(kind):
		why = "ERR_UNKNOWN_ORDER"
	elif not _done.has("heli_payload"):
		why = "ERR_NOT_RESEARCHED"
	elif not on_map:
		why = "ERR_OFF_MAP"
	elif kind == "bomb_run" and Vector2(x - cp.x, y - cp.z).length() < 60.0:
		why = "ERR_TOO_CLOSE_TO_BASE"
	elif kind == "lure_drop" and Vector2(x - cp.x, y - cp.z).length() < 80.0:
		why = "ERR_DECOY_TOO_CLOSE"
	elif not _scout.is_empty() or _air_cool > 0.0:
		why = "ERR_FLIGHT_BUSY"
	elif _cpts < cost:
		why = "ERR_NO_CP"
	var out := {"ok": why == "", "reason": why, "cost": cost, "eta": eta}
	if why == "ERR_NOT_RESEARCHED":
		out["requires"] = "heli_payload"
	return out


func air_support(kind: String, x: float, y: float) -> bool:
	var c := can_air_support(kind, x, y)
	if not c.ok:
		return false
	_cpts -= float(c.cost)
	var node := _box_node(Vector3(2.5, 1.6, 9.0), Color("#4b5320"))
	_intel_root.add_child(node)
	_scout = {"phase": "inbound", "kind": kind, "t": 0.0, "from": _air_entry(x, y), "to": Vector3(x, 0, y),
		"eta": float(c.eta), "node": node}
	air_support_inbound.emit(kind, float(c.eta))
	return true


func _scout_pos() -> Vector3:
	if _scout.is_empty():
		return Vector3.ZERO
	var u := clampf(float(_scout.t) / float(_scout.eta), 0.0, 1.0)
	match str(_scout.phase):
		"inbound":
			return (_scout.from as Vector3).lerp(_scout.to, u)
		"outbound":
			return (_scout.to as Vector3).lerp(_scout.from, u)
	return _scout.to


func _scout_state() -> Dictionary:
	if _scout.is_empty():
		return {"phase": "idle", "kind": "", "x": 0.0, "y": 0.0, "alt": 0.0, "yaw": 0.0, "eta_s": 0.0,
			"target": Vector2.ZERO, "pos": Vector3.ZERO}
	var p := _scout_pos()
	var t: Vector3 = _scout.to
	var f: Vector3 = _scout.from
	return {"phase": _scout.phase, "kind": _scout.kind, "x": p.x, "y": p.z, "alt": 45.0,
		"yaw": atan2(-(t.x - f.x), -(t.z - f.z)), "target": Vector2(t.x, t.z), "pos": p + Vector3(0, 45, 0),
		"eta_s": maxf(0.0, float(_scout.eta) - float(_scout.t)) if _scout.phase == "inbound" else 0.0}


func _decoy_state() -> Array:
	var out: Array = []
	for d in _decoys:
		out.append({"x": d.x, "y": d.y, "t_left": d.t_left, "members": d.members, "pos": Vector3(d.x, 0, d.y)})
	return out


## The decoy walker `z` joins (within its pull radius, not part of the siege), else Vector3.INF.
func _decoy_near(z: Vector3) -> Vector3:
	var bc := get_base_center()
	if Vector2(z.x - bc.x, z.z - bc.y).length() < LURE_SIEGE_R:
		return Vector3.INF
	for d in _decoys:
		if Vector2(z.x - float(d.x), z.z - float(d.y)).length() <= DECOY_PULL_R:
			return Vector3(d.x, 0, d.y)
	return Vector3.INF


func _tick_air(dt: float) -> void:
	_air_cool = maxf(0.0, _air_cool - dt)
	for i in range(_decoys.size() - 1, -1, -1):
		var d: Dictionary = _decoys[i]
		d.t_left = float(d.t_left) - dt
		var n := 0
		for z in _zombies:
			var j := _decoy_near(z)
			n += 1 if j != Vector3.INF and is_equal_approx(j.x, float(d.x)) and is_equal_approx(j.z, float(d.y)) else 0
		d.members = n
		if float(d.t_left) <= 0.0:
			if is_instance_valid(d.get("node")):
				(d.node as Node).queue_free()
			_decoys.remove_at(i)
	if _scout.is_empty():
		return
	_scout.t = float(_scout.t) + dt
	if _scout.phase == "inbound" and float(_scout.t) >= float(_scout.eta):
		_scout.phase = "over_target"
		_scout.t = 0.0
		var t: Vector3 = _scout.to
		if _scout.kind == "lure_drop":
			var node := _box_node(Vector3(0.6, 2.6, 0.6), Color("#ff8a1e"))
			node.position = t + Vector3(0, 1.3, 0)
			_intel_root.add_child(node)
			_decoys.append({"x": t.x, "y": t.z, "t_left": 180.0, "members": 0, "node": node})
			decoy_dropped.emit(t.x, t.z)
		else:
			var kills := 0
			for i in range(_zombies.size() - 1, -1, -1):
				if Vector2(_zombies[i].x - t.x, _zombies[i].z - t.z).length() <= BOMB_HURT_R:
					_zombies.remove_at(i)
					kills += 1
			_killed += kills
			bomb_dropped.emit(kills, t.x, t.z)
	elif _scout.phase == "over_target" and float(_scout.t) >= 2.0:
		_scout.phase = "outbound"
		_scout.t = 0.0
	elif _scout.phase == "outbound" and float(_scout.t) >= float(_scout.eta):
		(_scout.node as Node).queue_free()
		_scout = {}
		_air_cool = 60.0
		return
	(_scout.node as Node3D).position = _scout_pos() + Vector3(0, 45, 0)


# ---------------------------------------------------------------- forest clearing
# Like DPWorld: forest cells marked in rectangles (max 12 x 12) cost CLEAR_COST each at order and
# come back when cancelled; four builders fell them by day, CLEAR_S_PER_CELL game seconds a cell
# each, +CLEAR_WOOD per felled cell. The stub's trees are scenery: they stay.

const CLEAR_COST := 2
const CLEAR_WOOD := 1
const CLEAR_S_PER_CELL := 4.0
const CLEAR_QUEUE_MAX := 2048
const CLEAR_CREW := 4
var _clear_queue: Array[Vector2i] = []
var _cleared := {}        # cell -> true (now grass)
var _clear_work := 0.0    # game seconds of felling banked (shared by the crew)
var _clear_ver := 0
var _clear_done := [0, 0] # cells, wood since the queue last ran empty


func _reset_clearing() -> void:
	_clear_queue.clear()
	_cleared.clear()
	_clear_work = 0.0
	_clear_done = [0, 0]
	_clear_ver += 1


func _clear_working() -> int:
	return mini(CLEAR_CREW, _clear_queue.size()) if not _is_night and not _game_over else 0


func _clear_rect_reason(a: Vector2i, b: Vector2i) -> String:
	if absi(b.x - a.x) + 1 > MINE_MAX or absi(b.y - a.y) + 1 > MINE_MAX:
		return "ERR_CLEAR_TOO_LARGE"
	if maxi(a.x, b.x) < 0 or maxi(a.y, b.y) < 0 or mini(a.x, b.x) >= MAP.x or mini(a.y, b.y) >= MAP.y:
		return "ERR_OFF_MAP"
	return ""


func _clear_cells(a: Vector2i, b: Vector2i) -> Array[Vector2i]:
	var out: Array[Vector2i] = []
	for y in range(maxi(0, mini(a.y, b.y)), mini(MAP.y - 1, maxi(a.y, b.y)) + 1):
		for x in range(maxi(0, mini(a.x, b.x)), mini(MAP.x - 1, maxi(a.x, b.x)) + 1):
			out.append(Vector2i(x, y))
	return out


func can_mark_clearing(a: Vector2i, b: Vector2i) -> Dictionary:
	var reason := "ERR_GAME_OVER" if _game_over else _clear_rect_reason(a, b)
	var n := 0
	if reason == "":
		for c in _clear_cells(a, b):
			if _terrain(c) == "forest" and not _clear_queue.has(c) and not _mines.has(c):
				n += 1
		if n == 0:
			reason = "ERR_NO_FOREST"
		elif _clear_queue.size() + n > CLEAR_QUEUE_MAX:
			reason = "ERR_CLEAR_QUEUE_FULL"
		elif n * CLEAR_COST > _materials:
			reason = "ERR_NO_MATERIALS"
	var eta := ceili(float(_clear_queue.size() + n) / CLEAR_CREW) * CLEAR_S_PER_CELL
	return {"ok": reason == "", "reason": reason, "count": n, "cost": n * CLEAR_COST, "eta": eta}


func mark_clearing(a: Vector2i, b: Vector2i) -> int:
	if not bool(can_mark_clearing(a, b).ok):
		return 0
	var n := 0
	for c in _clear_cells(a, b):
		if _terrain(c) == "forest" and not _clear_queue.has(c) and not _mines.has(c):
			_clear_queue.append(c)
			n += 1
	_materials -= n * CLEAR_COST
	_clear_ver += 1
	return n


func cancel_clearing(a: Vector2i, b: Vector2i) -> int:
	if _game_over or _clear_rect_reason(a, b) != "":
		return 0
	var n := 0
	for c in _clear_cells(a, b):
		if _clear_queue.has(c):
			_clear_queue.erase(c)
			n += 1
	if n > 0:
		_materials += n * CLEAR_COST
		_clear_ver += 1
		if _clear_queue.is_empty():
			_clearing_emptied()
	return n


## Marked cells in queue order: cell_index * 4 + (1 queued, 2 being felled).
func get_clearing() -> PackedInt32Array:
	var out := PackedInt32Array()
	var working := _clear_working()
	for i in _clear_queue.size():
		var c: Vector2i = _clear_queue[i]
		out.append((c.y * MAP.x + c.x) * 4 + (2 if i < working else 1))
	return out


func get_clearing_version() -> int:
	return _clear_ver


func _tick_clearing(dt: float) -> void:
	var crew := _clear_working()
	if crew <= 0:
		return
	_clear_work += dt * crew
	while _clear_work >= CLEAR_S_PER_CELL and not _clear_queue.is_empty():
		_clear_work -= CLEAR_S_PER_CELL
		var c: Vector2i = _clear_queue.pop_front()
		_cleared[c] = true
		_materials += CLEAR_WOOD
		_clear_done[0] += 1
		_clear_done[1] += CLEAR_WOOD
		_clear_ver += 1
		if _clear_queue.is_empty():
			_clearing_emptied()


func _clearing_emptied() -> void:
	_clear_work = 0.0
	if int(_clear_done[0]) > 0:
		clearing_done.emit(int(_clear_done[0]), int(_clear_done[1]))
	_clear_done = [0, 0]


# ---------------------------------------------------------------- trenches
# Like DPWorld: open grass / sand marked in rectangles (max 12 x 12) costs TRENCH_COST a cell at order
# (back on cancel); the builders left after felling dig them by day, TRENCH_S_PER_CELL game seconds a
# cell each. Cancel also fills dug cells in (free). The stub's dead do not fall in (fill stays 0).

const TRENCH_COST := 3
const TRENCH_S_PER_CELL := 6.0
const TRENCH_QUEUE_MAX := 2048
const TRENCH_FILL := 4
var _trench_queue: Array[Vector2i] = []
var _trench_dug := {}      # cell -> fill
var _trench_work := 0.0
var _trench_ver := 0
var _trench_done := 0


func _reset_trenches() -> void:
	_trench_queue.clear()
	_trench_dug.clear()
	_trench_work = 0.0
	_trench_done = 0
	_trench_ver += 1


func _trench_working() -> int:
	if _is_night or _game_over:
		return 0
	return mini(maxi(0, CLEAR_CREW - _clear_working()), _trench_queue.size())


func _trench_site(c: Vector2i) -> bool:
	return _terrain(c) in ["grass", "sand"] and not _occ.has(c) and not _mines.has(c) and not _roads.has(c) \
			and not _trench_queue.has(c) and not _trench_dug.has(c)


func can_mark_trench(a: Vector2i, b: Vector2i) -> Dictionary:
	var reason := "ERR_GAME_OVER" if _game_over else _clear_rect_reason(a, b)
	if reason == "ERR_CLEAR_TOO_LARGE":
		reason = "ERR_TRENCH_TOO_LARGE"
	var n := 0
	if reason == "":
		for c in _clear_cells(a, b):
			if _trench_site(c):
				n += 1
		if n == 0:
			reason = "ERR_NO_OPEN_GROUND"
		elif _trench_queue.size() + n > TRENCH_QUEUE_MAX:
			reason = "ERR_TRENCH_QUEUE_FULL"
		elif n * TRENCH_COST > _materials:
			reason = "ERR_NO_MATERIALS"
	var eta := ceili(float(_trench_queue.size() + n) / CLEAR_CREW) * TRENCH_S_PER_CELL
	return {"ok": reason == "", "reason": reason, "count": n, "cost": n * TRENCH_COST, "eta": eta}


func mark_trench(a: Vector2i, b: Vector2i) -> int:
	if not bool(can_mark_trench(a, b).ok):
		return 0
	var n := 0
	for c in _clear_cells(a, b):
		if _trench_site(c):
			_trench_queue.append(c)
			n += 1
	_materials -= n * TRENCH_COST
	_trench_ver += 1
	return n


func cancel_trench(a: Vector2i, b: Vector2i) -> int:
	if _game_over or _clear_rect_reason(a, b) != "":
		return 0
	var marks := 0
	var filled := 0
	for c in _clear_cells(a, b):
		if _trench_queue.has(c):
			_trench_queue.erase(c)
			marks += 1
		elif _trench_dug.has(c):
			_trench_dug.erase(c)
			filled += 1
	if marks + filled > 0:
		_materials += marks * TRENCH_COST
		_trench_ver += 1
		if marks > 0 and _trench_queue.is_empty():
			_trench_emptied()
	return marks + filled


## cell_index * 16 + code: 1 marked, 2 being dug, 3 + fill dug.
func get_trenches() -> PackedInt32Array:
	var out := PackedInt32Array()
	var working := _trench_working()
	for i in _trench_queue.size():
		var c: Vector2i = _trench_queue[i]
		out.append((c.y * MAP.x + c.x) * 16 + (2 if i < working else 1))
	for c in _trench_dug:
		out.append((c.y * MAP.x + c.x) * 16 + 3 + int(_trench_dug[c]))
	return out


func get_trench_version() -> int:
	return _trench_ver


func _tick_trenches(dt: float) -> void:
	var crew := _trench_working()
	if crew <= 0:
		return
	_trench_work += dt * crew
	while _trench_work >= TRENCH_S_PER_CELL and not _trench_queue.is_empty():
		_trench_work -= TRENCH_S_PER_CELL
		var c: Vector2i = _trench_queue.pop_front()
		_trench_dug[c] = 0
		_trench_done += 1
		_trench_ver += 1
		if _trench_queue.is_empty():
			_trench_emptied()


func _trench_emptied() -> void:
	_trench_work = 0.0
	if _trench_done > 0:
		trench_dug.emit(_trench_done)
	_trench_done = 0


# Artillery (mortar pit, howitzer): simple stand-ins for can_fire_mission / fire_mission / cease_fire --
# Contract numbers from docs/ARCHITECTURE.md "Artillery". Shells fly straight in plan, kill the
# walkers within the kill radius and half of those out to the damage radius. Never hits own things.

const ARTY_STRUCT := {"mortar_pit": "mortar", "howitzer": "howitzer"}
const ARTY := {
	"mortar": {"structure": "mortar_pit", "min": 30.0, "max": 300.0, "reload": [6.0, 4.0, 4.0], "ammo": 2,
		"kill": 4.0, "hurt": 9.0, "turn": 120.0, "research": "mortar_pit"},
	"howitzer": {"structure": "howitzer", "min": 100.0, "max": 1100.0, "reload": [18.0, 13.0, 10.0], "ammo": 6,
		"kill": 8.0, "hurt": 18.0, "turn": 30.0, "research": "howitzer"},
}
var _arty_guns := {}       # anchor -> {kind, yaw, target: Vector2, rounds_left, reload_t, mission}
var _arty_shells: Array = []   # {kind, from: Vector2, to: Vector2, t, flight, mission, node}
var _arty_missions := {}   # id -> {kind, kills}
var _arty_next := 1
var _arty_noise := 0.0


func _reset_arty() -> void:
	for sh in _arty_shells:
		if is_instance_valid(sh.get("node")):
			(sh.node as Node).queue_free()
	_arty_shells.clear()
	_arty_guns.clear()
	_arty_missions.clear()
	_arty_noise = 0.0


func _arty_gun(anchor: Vector2i) -> Dictionary:
	if not _arty_guns.has(anchor):
		_arty_guns[anchor] = {"yaw": 0.0, "target": Vector2.ZERO, "rounds_left": 0, "reload_t": 0.0, "mission": 0}
	return _arty_guns[anchor]


## Gun centre on the ground (metres) of the gun at `anchor`.
func _arty_centre(anchor: Vector2i) -> Vector2:
	var s: Dictionary = _structures.get(anchor, {})
	var sz := get_footprint(str(s.get("kind", "mortar_pit")), int(s.get("rot", 0)))
	return Vector2(anchor.x * CELL + sz.x * CELL * 0.5, anchor.y * CELL + sz.y * CELL * 0.5)


func _arty_anchors(kind: String) -> Array:
	var out: Array = []
	for a in _structures:
		if ARTY_STRUCT.get(str(_structures[a].kind), "") == kind:
			out.append(a)
	return out


func _arty_reload(kind: String, crew: int) -> float:
	var r: Array = ARTY[kind].reload
	return float(r[clampi(crew, 1, 3) - 1]) if kind == "howitzer" else (float(r[0]) if crew <= 1 else float(r[2]))


func _arty_flight(kind: String, d: float) -> float:
	return 3.0 + d / 100.0 if kind == "mortar" else 5.0 + d / 250.0


## Fog of war: is the point seen (a vision source) or inside a current contact's ring?
func _point_seen(x: float, y: float) -> bool:
	if not _fog:
		return true
	for v in _vision_sources():
		var p: Vector3 = v[0]
		if Vector2(x - p.x, y - p.z).length() <= float(v[1]):
			return true
	for c in _contacts:
		var r := 6.0 + 2.0 * sqrt(float(c.count_est)) + 10.0  # stub stand-in for contact_radius(count) + 10 m
		if Vector2(x - float(c.x), y - float(c.y)).length() <= r:
			return true
	return false


func can_fire_mission(kind: String, x: float, y: float, rounds: int) -> Dictionary:
	var out := {"ok": false, "reason": "", "guns": 0, "ammo": 0, "eta": -1.0, "min_m": 0.0, "max_m": 0.0}
	if ARTY.has(kind):
		out.min_m = ARTY[kind].min
		out.max_m = ARTY[kind].max
	rounds = clampi(rounds, 1, 12)
	var on_map := is_finite(x) and is_finite(y) and x >= 0.0 and y >= 0.0 and x <= MAP.x * CELL and y <= MAP.y * CELL
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif kind in ["mlrs", "mlrs_guided"]:  # stub: the launcher never fires, the UI shows its other states
		var node := "mlrs" if kind == "mlrs" else "laser_designation"
		out.reason = "ERR_NO_LAUNCHER" if _done.has(node) else "ERR_NOT_RESEARCHED"
		if not _done.has(node):
			out.requires = node
	elif kind in ["mortar_illum", "howitzer_illum"]:  # stub: no flares, the UI shows the locked and refused states
		var node := "illumination_rounds" if kind == "mortar_illum" else "long_burn_illumination"
		out.reason = "ERR_NOT_RESEARCHED" if not _done.has(node) else ("ERR_FLARE_DAY" if on_map else "ERR_OFF_MAP")
		if not _done.has(node):
			out.requires = node
	elif not ARTY.has(kind):
		out.reason = "ERR_UNKNOWN_ORDER"
	elif not _done.has(ARTY[kind].research):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = ARTY[kind].research
	elif not on_map:
		out.reason = "ERR_OFF_MAP"
	if out.reason != "":
		return out
	var built := _arty_anchors(kind)
	var crewed: Array = built.filter(func(a): return _workers_at(a) > 0)
	var p := Vector2(x, y)
	var joining: Array = crewed.filter(func(a):
		var d := _arty_centre(a).distance_to(p)
		return d >= float(ARTY[kind].min) and d <= float(ARTY[kind].max))
	if built.is_empty():
		out.reason = "ERR_NO_GUNS"
	elif crewed.is_empty():
		out.reason = "ERR_NO_CREW"
	elif joining.is_empty():
		var near := crewed.all(func(a): return _arty_centre(a).distance_to(p) < float(ARTY[kind].min))
		out.reason = "ERR_TOO_CLOSE" if near else "ERR_OUT_OF_RANGE"
	if not joining.is_empty():
		var best := INF
		for a in joining:
			best = minf(best, _arty_centre(a).distance_to(p))
		out.eta = _arty_flight(kind, best)
		out.guns = joining.size()
		out.ammo = joining.size() * rounds * int(ARTY[kind].ammo)
	if out.reason == "" and not _point_seen(x, y):
		out.reason = "ERR_NOT_SPOTTED"
	elif out.reason == "" and _ammo < int(ARTY[kind].ammo):
		out.reason = "ERR_NO_AMMO"
	out.ok = out.reason == ""
	return out


func fire_mission(kind: String, x: float, y: float, rounds: int) -> Dictionary:
	var c := can_fire_mission(kind, x, y, rounds)
	if not c.ok:
		return c
	var id := _arty_next
	_arty_next += 1
	_arty_missions[id] = {"kind": kind, "kills": 0, "x": x, "y": y}
	var p := Vector2(x, y)
	for a in _arty_anchors(kind):
		var d := _arty_centre(a).distance_to(p)
		if _workers_at(a) > 0 and d >= float(ARTY[kind].min) and d <= float(ARTY[kind].max):
			var g := _arty_gun(a)
			g.target = p
			g.rounds_left = clampi(rounds, 1, 12)
			g.mission = id
	return c


func cease_fire(kind: String) -> int:
	var n := 0
	for a in _arty_guns:
		var g: Dictionary = _arty_guns[a]
		var k := str(ARTY_STRUCT.get(str(_structures.get(a, {}).get("kind", "")), ""))
		if int(g.rounds_left) > 0 and (kind == "" or kind == k):
			g.rounds_left = 0
			n += 1
	return n


func _arty_cell_info(anchor: Vector2i, s: Dictionary, out: Dictionary) -> void:
	var kind: String = ARTY_STRUCT[str(s.kind)]
	var g := _arty_gun(anchor)
	out.aim_yaw = float(g.yaw)
	out.rounds_left = int(g.rounds_left)
	if int(g.rounds_left) > 0:
		out.target = g.target
	out.min_m = float(ARTY[kind].min)
	out.max_m = float(ARTY[kind].max)
	out.reload_s = _arty_reload(kind, maxi(1, _workers_at(anchor)))


func _arty_state() -> Dictionary:
	var out := {}
	for kind in ARTY:
		var built := _arty_anchors(kind)
		var crewed := 0
		var firing := 0
		var left := 0
		for a in built:
			crewed += 1 if _workers_at(a) > 0 else 0
			var g := _arty_gun(a)
			if int(g.rounds_left) > 0:
				firing += 1
				left += int(g.rounds_left)
		out[kind] = {"guns": built.size(), "crewed": crewed, "firing": firing, "rounds_left": left,
			"min_m": ARTY[kind].min, "max_m": ARTY[kind].max}
	var pieces: Array = []
	for a in _structures:
		var k := str(ARTY_STRUCT.get(str(_structures[a].kind), ""))
		if k != "":
			var g := _arty_gun(a)
			var c := _arty_centre(a)
			pieces.append({"kind": k, "x": c.x, "y": c.y, "cell": a, "crew": _workers_at(a),
				"rounds_left": int(g.rounds_left), "aim_yaw": float(g.yaw)})
	out.pieces = pieces
	var shells: Array = []
	for sh in _arty_shells:
		var u := clampf(float(sh.t) / float(sh.flight), 0.0, 1.0)
		var p: Vector2 = (sh.from as Vector2).lerp(sh.to, u)
		shells.append({"x": p.x, "y": p.y, "h": 4.0 * u * (1.0 - u) * float(sh.flight) * 12.0, "kind": sh.kind})
	out.shells = shells
	return out


func _tick_arty(dt: float) -> void:
	_arty_noise = maxf(0.0, _arty_noise - dt / 20.0)
	for a in _arty_guns.keys():
		if not _structures.has(a):
			_arty_guns.erase(a)
			continue
		var g: Dictionary = _arty_guns[a]
		var kind: String = ARTY_STRUCT.get(str(_structures[a].kind), "")
		if kind == "" or int(g.rounds_left) <= 0:
			continue
		var crew := _workers_at(a)
		if crew == 0:
			g.rounds_left = 0  # lost its crew: the mission ends
			continue
		var c := _arty_centre(a)
		var t: Vector2 = g.target
		var want := atan2(-(t.x - c.x), -(t.y - c.y))
		var step := deg_to_rad(float(ARTY[kind].turn)) * dt
		g.yaw = float(g.yaw) + clampf(wrapf(want - float(g.yaw), -PI, PI), -step, step)
		var node: Node3D = _structures[a].node
		var pivot := node.get_node_or_null("Gun") as Node3D
		if pivot:
			pivot.rotation.y = float(g.yaw)
		g.reload_t = maxf(0.0, float(g.reload_t) - dt)
		if float(g.reload_t) > 0.0 or absf(wrapf(want - float(g.yaw), -PI, PI)) > deg_to_rad(3.0):
			continue
		var per := int(ARTY[kind].ammo)
		if _ammo < per:
			g.rounds_left = 0
			if not _ammo_warned:
				_ammo_warned = true
				out_of_ammo.emit()
			continue
		_ammo -= per
		g.rounds_left = int(g.rounds_left) - 1
		g.reload_t = _arty_reload(kind, crew)
		var d := c.distance_to(t)
		var scatter := (2.0 + 0.03 * d) if kind == "mortar" else (3.0 + 0.02 * d)
		var to := t + Vector2.from_angle(_rng.randf() * TAU) * sqrt(_rng.randf()) * scatter
		var shell := _box_node(Vector3(0.5, 0.5, 0.5), Color("#ffe7a3"))
		_intel_root.add_child(shell)
		_arty_shells.append({"kind": kind, "from": c, "to": to, "t": 0.0, "flight": _arty_flight(kind, d),
			"mission": int(g.mission), "node": shell})
		_arty_noise = minf(1.0, _arty_noise + (0.15 if kind == "mortar" else 0.35))
		artillery_fired.emit(kind, c.x, c.y)
	for i in range(_arty_shells.size() - 1, -1, -1):
		var sh: Dictionary = _arty_shells[i]
		sh.t = float(sh.t) + dt
		var u := clampf(float(sh.t) / float(sh.flight), 0.0, 1.0)
		var p: Vector2 = (sh.from as Vector2).lerp(sh.to, u)
		if is_instance_valid(sh.get("node")):
			(sh.node as Node3D).position = Vector3(p.x, 4.0 * u * (1.0 - u) * float(sh.flight) * 12.0, p.y)
		if u < 1.0:
			continue
		if is_instance_valid(sh.get("node")):
			(sh.node as Node).queue_free()
		_arty_shells.remove_at(i)
		var kind: String = sh.kind
		var to: Vector2 = sh.to
		var kills := 0
		for j in range(_zombies.size() - 1, -1, -1):
			var dz := Vector2(_zombies[j].x - to.x, _zombies[j].z - to.y).length()
			if dz <= float(ARTY[kind].kill) or (dz <= float(ARTY[kind].hurt) and _rng.randf() < 0.5):
				_zombies.remove_at(j)
				kills += 1
		_killed += kills
		artillery_impact.emit(kind, kills, to.x, to.y)
		var m: Dictionary = _arty_missions.get(int(sh.mission), {})
		if not m.is_empty():
			m.kills = int(m.kills) + kills
	# Missions whose rounds are all fired and landed.
	for id in _arty_missions.keys():
		var busy := false
		for a in _arty_guns:
			if int(_arty_guns[a].mission) == id and int(_arty_guns[a].rounds_left) > 0:
				busy = true
		for sh in _arty_shells:
			if int(sh.mission) == id:
				busy = true
		if not busy:
			var m: Dictionary = _arty_missions[id]
			_arty_missions.erase(id)
			fire_mission_done.emit(str(m.kind), int(m.kills), float(m.x), float(m.y))


# Air wing: helipads and attack helicopters (contract docs/ARCHITECTURE.md "Air wing") -----------
# One helicopter per pad, requested for 150 CP; flies in from the nearest map edge at 40 m/s, lands.
# Orders attack (circle a point 45 m for 120 s) / guard (circle the base 70 m until recalled) /
# return. Gun: nearest walker within 70 m every 0.2 s, 75 % hit; rockets at groups of 7+. Rearm
# 30 s on the pad (ammo: rounds used + 5 per rocket); fuel 0.5 L/s in the air.

const HELIPAD_MAX := 4
const HELI_CP := 150
const HELI_SPEED := 40.0
const HELI_ALT := 30.0
const HELI_CLIMB := 8.0
const HELI_ORBIT_R := 45.0
const HELI_ORBIT_MS := 18.0
const HELI_GUARD_R := 70.0
const HELI_STATION_S := 120.0
const HELI_GUN_RANGE := 70.0
const HELI_GUN_S := 0.2
const HELI_ROUNDS := 300
const HELI_ROCKETS := 8
const HELI_REARM_S := 30.0
const HELI_FUEL_PER_S := 0.5
const HELI_VISION := 80.0
const HELI_FLYING := ["inbound", "outbound", "on_station", "returning"]
var _helis := {}   # pad anchor -> {state, order, x, y, alt, yaw, tx, ty, orbit, station, rearm, rounds, rockets, kills, gun_cd, rocket_cd, node}


func _reset_helis() -> void:
	for a in _helis:
		if is_instance_valid(_helis[a].get("node")):
			(_helis[a].node as Node).queue_free()
	_helis.clear()


func _arty_anchors_kind(kind: String) -> Array:
	var out: Array = []
	for a in _structures:
		if str(_structures[a].kind) == kind:
			out.append(a)
	return out


## Pad anchor for any cell of a helipad, or (-1, -1).
func _pad_at(cell: Vector2i) -> Vector2i:
	var a: Vector2i = _occ.get(cell, cell)
	if str(_structures.get(a, {}).get("kind", "")) == "helipad":
		return a
	return Vector2i(-1, -1)


func _helis_flying() -> int:
	var n := 0
	for a in _helis:
		n += 1 if str(_helis[a].state) in HELI_FLYING else 0
	return n


func _heli_dict(a: Vector2i) -> Dictionary:
	var h: Dictionary = _helis[a]
	return {"cell": a, "state": h.state, "order": h.order, "x": h.x, "y": h.y, "alt": h.alt, "yaw": h.yaw,
		"rounds": h.rounds, "rockets": h.rockets, "rearm": h.rearm, "station_left": h.station if h.order == "attack" else 0.0,
		"tx": h.tx, "ty": h.ty, "kills": h.kills}


func _heli_list() -> Array:
	var out: Array = []
	for a in _helis:
		out.append(_heli_dict(a))
	return out


func can_request_heli(cell: Vector2i) -> Dictionary:
	var out := {"ok": false, "reason": "", "cost": HELI_CP, "eta": -1.0}
	var a := _pad_at(cell)
	if a.x >= 0:
		var c := _arty_centre(a)
		var e := _air_entry(c.x, c.y)
		out.eta = Vector2(c.x - e.x, c.y - e.z).length() / HELI_SPEED + HELI_ALT / HELI_CLIMB
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not _done.has("attack_helicopters"):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = "attack_helicopters"
	elif a.x < 0:
		out.reason = "ERR_NOT_HELIPAD"
	elif _helis.has(a):
		out.reason = "ERR_PAD_TAKEN"
	elif _cpts < float(HELI_CP):
		out.reason = "ERR_NO_CP"
	out.ok = out.reason == ""
	return out


func request_heli(cell: Vector2i) -> Dictionary:
	var c := can_request_heli(cell)
	if not c.ok:
		return c
	_cpts -= float(HELI_CP)
	var a := _pad_at(cell)
	var p := _arty_centre(a)
	var e := _air_entry(p.x, p.y)
	var node := _heli_node()
	_intel_root.add_child(node)
	_helis[a] = {"state": "inbound", "order": "", "x": e.x, "y": e.z, "alt": HELI_ALT,
		"yaw": atan2(-(p.x - e.x), -(p.y - e.z)), "tx": 0.0, "ty": 0.0, "orbit": 0.0, "station": 0.0, "rearm": 0.0,
		"rounds": HELI_ROUNDS, "rockets": HELI_ROCKETS, "kills": 0, "gun_cd": 0.0, "rocket_cd": 0.0, "node": node,
		"lost_pad": false}
	return c


func can_heli_order(cell: Vector2i, order: String, x: float, y: float) -> Dictionary:
	var out := {"ok": false, "reason": "", "eta": -1.0}
	var a := _pad_at(cell)
	var h: Dictionary = _helis.get(a, {})
	var attack := order == "attack"
	if not h.is_empty() and order in ["attack", "guard"]:
		var t := Vector2(x, y) if attack else get_base_center()
		var d := t.distance_to(Vector2(float(h.x), float(h.y)))
		out.eta = d / HELI_SPEED + (0.0 if str(h.state) in HELI_FLYING else HELI_ALT / HELI_CLIMB) if is_finite(d) else -1.0
	var on_map := is_finite(x) and is_finite(y) and x >= 0.0 and y >= 0.0 and x <= MAP.x * CELL and y <= MAP.y * CELL
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not order in ["attack", "guard", "return"]:
		out.reason = "ERR_UNKNOWN_ORDER"
	elif a.x < 0:
		out.reason = "ERR_NOT_HELIPAD"
	elif h.is_empty():
		out.reason = "ERR_NO_HELI"
	elif str(h.state) in ["inbound", "rearming"]:
		out.reason = "ERR_HELI_BUSY"
	elif attack and not on_map:
		out.reason = "ERR_OFF_MAP"
	elif order != "return" and not (str(h.state) in HELI_FLYING) and _fuel <= 0.0:
		out.reason = "ERR_NO_FUEL"
	out.ok = out.reason == ""
	return out


func heli_order(cell: Vector2i, order: String, x: float, y: float) -> Dictionary:
	var c := can_heli_order(cell, order, x, y)
	if not c.ok:
		return c
	var h: Dictionary = _helis[_pad_at(cell)]
	if order == "return":
		if str(h.state) in HELI_FLYING:
			h.state = "returning"
		return c
	if str(h.state) == "parked":
		h.kills = 0
	h.order = order
	var t := Vector2(x, y) if order == "attack" else get_base_center()
	h.tx = t.x
	h.ty = t.y
	h.station = HELI_STATION_S
	h.state = "outbound"
	return c


func _heli_node() -> Node3D:
	var n := Node3D.new()
	var body := _box_node(Vector3(1.6, 1.6, 8.0), Color("#3d4a2c"))
	n.add_child(body)
	var wing := _box_node(Vector3(4.0, 0.3, 1.0), Color("#3d4a2c"))
	wing.position = Vector3(0, -0.3, 0.5)
	n.add_child(wing)
	var rotor := _box_node(Vector3(11.0, 0.1, 0.4), Color("#1d2320"))
	rotor.name = "Rotor"
	rotor.position = Vector3(0, 1.1, 0)
	n.add_child(rotor)
	return n


## Moves `h` towards (x, y) at the helicopter speed; true when there.
func _heli_fly(h: Dictionary, x: float, y: float, dt: float) -> bool:
	var d := Vector2(x - float(h.x), y - float(h.y))
	var step := HELI_SPEED * dt
	if d.length() > 0.01:
		h.yaw = atan2(-d.x, -d.y)
	if d.length() <= step:
		h.x = x
		h.y = y
		return true
	var m := d.normalized() * step
	h.x = float(h.x) + m.x
	h.y = float(h.y) + m.y
	return false


func _heli_fire(h: Dictionary, dt: float) -> void:
	h.gun_cd = maxf(0.0, float(h.gun_cd) - dt)
	h.rocket_cd = maxf(0.0, float(h.rocket_cd) - dt)
	var best := HELI_GUN_RANGE
	var bi := -1
	for i in _zombies.size():
		var dz := Vector2(_zombies[i].x - float(h.x), _zombies[i].z - float(h.y)).length()
		if dz < best:
			best = dz
			bi = i
	if bi < 0:
		return
	var tp: Vector3 = _zombies[bi]
	if int(h.rockets) > 0 and float(h.rocket_cd) <= 0.0:
		var near: Array = []
		for i in _zombies.size():
			if Vector2(_zombies[i].x - tp.x, _zombies[i].z - tp.z).length() <= 8.0:
				near.append(i)
		if near.size() >= 7:
			h.rockets = int(h.rockets) - 1
			h.rocket_cd = 4.0
			var kills := 0
			for i in range(_zombies.size() - 1, -1, -1):
				if Vector2(_zombies[i].x - tp.x, _zombies[i].z - tp.z).length() <= 3.0 + (4.0 if _rng.randf() < 0.5 else 0.0):
					_zombies.remove_at(i)
					kills += 1
			_killed += kills
			h.kills = int(h.kills) + kills
			heli_rocket.emit(tp.x, tp.z, kills)
			return
	while int(h.rounds) > 0 and float(h.gun_cd) <= 0.0 and bi < _zombies.size():
		h.rounds = int(h.rounds) - 1
		h.gun_cd = float(h.gun_cd) + HELI_GUN_S
		if _rng.randf() < 0.75:
			_zombies.remove_at(bi)
			_killed += 1
			h.kills = int(h.kills) + 1
			break


func _tick_helis(dt: float) -> void:
	for a in _helis.keys():
		var h: Dictionary = _helis[a]
		var pad_ok := _structures.has(a) and str(_structures[a].kind) == "helipad"
		var st := str(h.state)
		if not pad_ok and st in ["parked", "rearming"]:
			(h.node as Node).queue_free()  # pad destroyed: the helicopter on it is lost
			_helis.erase(a)
			continue
		if st in HELI_FLYING:
			_fuel = maxf(0.0, _fuel - HELI_FUEL_PER_S * dt)
		var home := _arty_centre(a)
		match st:
			"inbound", "returning":
				h.alt = minf(HELI_ALT, maxf(2.0, Vector2(home.x - float(h.x), home.y - float(h.y)).length() * 0.5))
				if _heli_fly(h, home.x, home.y, dt):
					if not pad_ok:
						(h.node as Node).queue_free()  # came back to no pad: lost
						_helis.erase(a)
						continue
					h.alt = 0.0
					if st == "inbound":
						h.state = "parked"
						heli_arrived.emit(a)
					else:
						var used := HELI_ROUNDS - int(h.rounds) + 5 * (HELI_ROCKETS - int(h.rockets))
						var order := str(h.order)
						h.order = ""
						if used > 0:
							_ammo = maxi(0, _ammo - used)
							h.state = "rearming"
							h.rearm = HELI_REARM_S
						else:
							h.state = "parked"
						heli_order_done.emit(a, order, int(h.kills))
			"outbound":
				h.alt = minf(HELI_ALT, float(h.alt) + HELI_CLIMB * dt)
				var r := HELI_ORBIT_R if str(h.order) == "attack" else HELI_GUARD_R
				var t := Vector2(float(h.tx), float(h.ty))
				var to := t - Vector2(float(h.x), float(h.y))
				if to.length() <= r + 1.0:
					h.state = "on_station"
					h.orbit = atan2(-to.y, -to.x)
				else:
					var aim := t - to.normalized() * r
					_heli_fly(h, aim.x, aim.y, dt)
				_heli_fire(h, dt)
			"on_station":
				var r := HELI_ORBIT_R if str(h.order) == "attack" else HELI_GUARD_R
				h.alt = minf(HELI_ALT, float(h.alt) + HELI_CLIMB * dt)
				h.orbit = float(h.orbit) + HELI_ORBIT_MS / r * dt
				var nx := float(h.tx) + cos(float(h.orbit)) * r
				var ny := float(h.ty) + sin(float(h.orbit)) * r
				h.yaw = atan2(-(nx - float(h.x)), -(ny - float(h.y)))
				h.x = nx
				h.y = ny
				if str(h.order) == "attack":
					h.station = maxf(0.0, float(h.station) - dt)
				_heli_fire(h, dt)
				if (str(h.order) == "attack" and float(h.station) <= 0.0) or int(h.rounds) <= 0:
					h.state = "returning"
			"rearming":
				h.rearm = maxf(0.0, float(h.rearm) - dt)
				if float(h.rearm) <= 0.0:
					h.rounds = HELI_ROUNDS
					h.rockets = HELI_ROCKETS
					h.state = "parked"
		var n: Node3D = h.node
		var gy := cell_to_world(world_to_cell(Vector3(float(h.x), 0.0, float(h.y)))).y if world_to_cell(Vector3(float(h.x), 0.0, float(h.y))).x >= 0 else 0.0
		n.position = Vector3(float(h.x), gy + float(h.alt) + 0.8 + (0.25 if st in ["parked", "rearming"] else 0.0), float(h.y))
		n.rotation.y = float(h.yaw)
		var rotor := n.get_node_or_null("Rotor") as Node3D
		if rotor and str(h.state) in HELI_FLYING:
			rotor.rotation.y += 20.0 * dt


func debug_heli(cell: Vector2i, state: String, rounds := HELI_ROUNDS, rockets := HELI_ROCKETS) -> void:
	var a := _pad_at(cell)
	if a.x < 0:
		return
	if not _helis.has(a):
		_done["attack_helicopters"] = true
		_cpts += float(HELI_CP)
		request_heli(a)
	var h: Dictionary = _helis[a]
	var p := _arty_centre(a)
	h.state = state
	h.rounds = rounds
	h.rockets = rockets
	if state in ["parked", "rearming"]:
		h.x = p.x
		h.y = p.y
		h.alt = 0.0
		h.rearm = HELI_REARM_S * 0.4 if state == "rearming" else 0.0


# Air wing: airstrip and Spectre gunship (contract docs/ARCHITECTURE.md "Air wing: airstrip and Spectre
# gunship", part 1). One strip (5×36, max 1, 2 ground crew) holds one gunship requested for 400 CP;
# it flies in from the nearest map edge at 90 m/s, lands and rolls to the apron. Order orbit (x, y):
# circles left-handed at 140 m, 150 m up, for 240 s; three guns fire by themselves at walkers within
# 110 m of the centre (25 mm at the nearest, 40 mm at groups of 5+, 105 mm at groups of 13+). Returns
# when the time is up or every gun is empty, rearms 90 s on the strip with >= 1 ground crew.

const AIRSTRIP_MAX := 1
const AIRSTRIP_LEN := 72.0
const GUNSHIP_CP := 400
const GUNSHIP_SPEED := 90.0
const GUNSHIP_ROLL_MS := 12.0
const GUNSHIP_ALT := 150.0
const GUNSHIP_CLIMB := 15.0
const GUNSHIP_ORBIT_R := 140.0
const GUNSHIP_ORBIT_MS := 60.0
const GUNSHIP_STATION_S := 240.0
const GUNSHIP_ZONE_R := 110.0
const GUNSHIP_VISION := 150.0
const GUNSHIP_REARM_S := 90.0
const GUNSHIP_FUEL := 150.0
const GUNSHIP_DRAW_ALT := 26.0  # stub only: drawn low enough to stay in the isometric view
const GUNSHIP_FLYING := ["inbound", "outbound", "on_station", "returning"]
## weapon -> [ammo per sortie, rounds per shot, reload s, others needed nearby, within m, flight s, scatter m, kill m, hurt m]
const GUNSHIP_GUNS := {
	"g25": [1800, 30, 1.2, 0, 0.0, 1.5, 2.0, 2.5, 5.0],
	"g40": [120, 1, 1.0, 4, 8.0, 1.8, 2.0, 3.0, 6.0],
	"h105": [30, 1, 6.0, 12, 15.0, 2.5, 3.0, 7.0, 15.0],
}
var _gs := {}            # {} or {cell, state, order, x, y, alt, yaw, bank, tx, ty, orbit, station, rearm, ammo, cd, kills, leg, node}
var _gs_shells: Array = []   # {weapon, x, y, t, node}
var _gs_noise := 0.0


func _reset_gunship() -> void:
	if is_instance_valid(_gs.get("node")):
		(_gs.node as Node).queue_free()
	_gs = {}
	for sh in _gs_shells:
		if is_instance_valid(sh.get("node")):
			(sh.node as Node).queue_free()
	_gs_shells.clear()
	_gs_noise = 0.0


## White centreline dashes and threshold bars on the stub's asphalt box (the C++ renderer draws the real strip).
func _airstrip_marks(n: MeshInstance3D, ext: Vector3) -> void:
	var along_z := ext.z >= ext.x
	var length := maxf(ext.x, ext.z)
	var k := -length * 0.5 + 6.0
	while k < length * 0.5 - 6.0:
		var d := _box_node(Vector3(0.25, 0.1, 3.0) if along_z else Vector3(3.0, 0.1, 0.25), Color("#d8d8d0"))
		d.position = Vector3(0, 0.03, k) if along_z else Vector3(k, 0.03, 0)
		n.add_child(d)
		k += 6.0
	for end in [-1.0, 1.0]:
		for i in 4:
			var o := -3.0 + i * 2.0
			var b := _box_node(Vector3(0.6, 0.1, 2.5) if along_z else Vector3(2.5, 0.1, 0.6), Color("#d8d8d0"))
			b.position = Vector3(o, 0.03, end * (length * 0.5 - 2.0)) if along_z else Vector3(end * (length * 0.5 - 2.0), 0.03, o)
			n.add_child(b)


## Strip anchor for any cell of the airstrip, or (-1, -1).
func _strip_at(cell: Vector2i) -> Vector2i:
	var a: Vector2i = _occ.get(cell, cell)
	if str(_structures.get(a, {}).get("kind", "")) == "airstrip":
		return a
	return Vector2i(-1, -1)


## Unit vector from the strip centre to its apron end (rotation 0: lower y), in ground metres.
func _strip_dir(a: Vector2i) -> Vector2:
	match (posmod(int(_structures.get(a, {}).get("rot", 0)), 8) / 2) % 4:
		1: return Vector2(1, 0)
		2: return Vector2(0, 1)
		3: return Vector2(-1, 0)
	return Vector2(0, -1)


func _apron(a: Vector2i) -> Vector2:
	return _arty_centre(a) + _strip_dir(a) * (AIRSTRIP_LEN * 0.5 - 9.0)


## Touchdown point: the far end of the strip (the aircraft lands there and rolls to the apron).
func _touchdown(a: Vector2i) -> Vector2:
	return _arty_centre(a) - _strip_dir(a) * (AIRSTRIP_LEN * 0.5 - 4.0)


func _gunship_flying() -> bool:
	return not _gs.is_empty() and str(_gs.state) in GUNSHIP_FLYING and str(_gs.get("leg", "")) != "roll"


func _gunship_ammo_max() -> Dictionary:
	return {"g25": GUNSHIP_GUNS.g25[0], "g40": GUNSHIP_GUNS.g40[0], "h105": GUNSHIP_GUNS.h105[0]}


func _gunship_dict() -> Dictionary:
	if _gs.is_empty():
		return {}
	return {"cell": _gs.cell, "state": _gs.state, "order": _gs.order, "x": _gs.x, "y": _gs.y, "alt": _gs.alt,
		"yaw": _gs.yaw, "bank": _gs.bank, "tx": _gs.tx, "ty": _gs.ty, "ammo": (_gs.ammo as Dictionary).duplicate(),
		"ammo_max": _gunship_ammo_max(), "station_left": _gs.station if str(_gs.order) == "orbit" else 0.0,
		"rearm": _gs.rearm, "kills": _gs.kills, "gunner": bool(_gs.get("gunner", false)),
		"reload": (_gs.cd as Dictionary).duplicate()}


func _gunship_shells() -> Array:
	var out: Array = []
	for sh in _gs_shells:
		out.append({"weapon": sh.weapon, "x": sh.x, "y": sh.y, "t": sh.t})
	return out


func _gunship_eta_in(a: Vector2i) -> float:
	var td := _touchdown(a)
	var e := _air_entry(td.x, td.y)
	return Vector2(td.x - e.x, td.y - e.z).length() / GUNSHIP_SPEED + (AIRSTRIP_LEN - 13.0) / GUNSHIP_ROLL_MS


func can_request_gunship(cell: Vector2i) -> Dictionary:
	var out := {"ok": false, "reason": "", "cost": GUNSHIP_CP, "eta": -1.0}
	var a := _strip_at(cell)
	if a.x >= 0:
		out.eta = _gunship_eta_in(a)
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not _done.has("gunship"):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = "gunship"
	elif a.x < 0:
		out.reason = "ERR_NOT_AIRSTRIP"
	elif not _gs.is_empty():
		out.reason = "ERR_PAD_TAKEN"
	elif _cpts < float(GUNSHIP_CP):
		out.reason = "ERR_NO_CP"
	out.ok = out.reason == ""
	return out


func request_gunship(cell: Vector2i) -> Dictionary:
	var c := can_request_gunship(cell)
	if not c.ok:
		return c
	_cpts -= float(GUNSHIP_CP)
	var a := _strip_at(cell)
	var td := _touchdown(a)
	var e := _air_entry(td.x, td.y)
	var node := _gunship_node()
	_intel_root.add_child(node)
	_gs = {"cell": a, "state": "inbound", "order": "", "x": e.x, "y": e.z, "alt": GUNSHIP_ALT * 0.5,
		"yaw": atan2(-(td.x - e.x), -(td.y - e.z)), "bank": 0.0, "tx": 0.0, "ty": 0.0, "orbit": 0.0, "station": 0.0,
		"rearm": 0.0, "ammo": _gunship_ammo_max(), "cd": {"g25": 0.0, "g40": 0.0, "h105": 0.0}, "kills": 0,
		"leg": "approach", "node": node}
	return c


func can_gunship_order(cell: Vector2i, order: String, x: float, y: float) -> Dictionary:
	var out := {"ok": false, "reason": "", "eta": -1.0}
	var a := _strip_at(cell)
	var have := not _gs.is_empty() and a.x >= 0 and Vector2i(_gs.cell) == a
	var on_map := is_finite(x) and is_finite(y) and x >= 0.0 and y >= 0.0 and x <= MAP.x * CELL and y <= MAP.y * CELL
	var st := str(_gs.get("state", "none")) if have else "none"
	var air := st in ["outbound", "on_station", "returning"]
	if have and order == "orbit" and on_map:
		var d := Vector2(x, y).distance_to(Vector2(float(_gs.x), float(_gs.y)))
		out.eta = maxf(0.0, d - GUNSHIP_ORBIT_R) / GUNSHIP_SPEED + (0.0 if air else GUNSHIP_ALT / GUNSHIP_CLIMB * 0.5)
	if have and order == "return":
		out.eta = Vector2(float(_gs.x), float(_gs.y)).distance_to(_touchdown(a)) / GUNSHIP_SPEED
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not order in ["orbit", "return"]:
		out.reason = "ERR_UNKNOWN_ORDER"
	elif a.x < 0:
		out.reason = "ERR_NOT_AIRSTRIP"
	elif not have:
		out.reason = "ERR_NO_GUNSHIP"
	elif st in ["inbound", "rearming"]:
		out.reason = "ERR_HELI_BUSY"
	elif order == "orbit" and st == "parked" and float(_gs.rearm) > 0.0 and _workers_at(a) == 0:
		out.reason = "ERR_NO_CREW"  # parked, rearm still pending, nobody to do it
	elif order == "orbit" and not on_map:
		out.reason = "ERR_OFF_MAP"
	elif order == "orbit" and not air and _fuel < GUNSHIP_FUEL:
		out.reason = "ERR_NO_FUEL"
	out.ok = out.reason == ""
	return out


func gunship_order(cell: Vector2i, order: String, x: float, y: float) -> Dictionary:
	var c := can_gunship_order(cell, order, x, y)
	if not c.ok:
		return c
	if order == "return":
		if str(_gs.state) in ["outbound", "on_station"]:
			_gs.state = "returning"
			_gs.leg = "approach"
		return c
	if str(_gs.state) == "parked":
		_gs.kills = 0
		_fuel -= GUNSHIP_FUEL
		_gs.leg = "takeoff"
	_gs.order = "orbit"
	_gs.tx = x
	_gs.ty = y
	_gs.station = GUNSHIP_STATION_S
	_gs.state = "outbound"
	return c


func _gunship_node() -> Node3D:
	var n := Node3D.new()
	var col := Color("#4a4f52")
	n.add_child(_box_node(Vector3(2.4, 2.4, 18.0), col))
	var wing := _box_node(Vector3(24.0, 0.35, 3.2), col)
	wing.position = Vector3(0, 1.0, -1.0)
	n.add_child(wing)
	var tail := _box_node(Vector3(9.0, 0.3, 2.0), col)
	tail.position = Vector3(0, 0.6, 8.0)
	n.add_child(tail)
	var fin := _box_node(Vector3(0.3, 3.6, 2.4), col)
	fin.position = Vector3(0, 2.4, 8.0)
	n.add_child(fin)
	for ex in [-8.0, -4.5, 4.5, 8.0]:
		var eng := _box_node(Vector3(1.0, 1.0, 2.6), Color("#3a3e40"))
		eng.position = Vector3(ex, 0.6, -2.4)
		n.add_child(eng)
	for gz in [-3.0, 0.5, 3.5]:  # the three guns on the left side
		var g := _box_node(Vector3(1.6, 0.25, 0.25), Color("#1d2320"))
		g.position = Vector3(-1.8, -0.4, gz)
		n.add_child(g)
	return n


## Moves the gunship towards (x, y) at `speed`; true when there.
func _gs_fly(x: float, y: float, speed: float, dt: float) -> bool:
	var d := Vector2(x - float(_gs.x), y - float(_gs.y))
	var step := speed * dt
	if d.length() > 0.01:
		_gs.yaw = atan2(-d.x, -d.y)
	if d.length() <= step:
		_gs.x = x
		_gs.y = y
		return true
	var m := d.normalized() * step
	_gs.x = float(_gs.x) + m.x
	_gs.y = float(_gs.y) + m.y
	return false


## Walker index for a gun's rule (nearest to the centre for the 25 mm; else the walker in the zone with
## the most others around it, if that is at least the rule's count), or -1.
func _gs_target(rule: Array, c: Vector2) -> int:
	var best := -1
	var best_v := INF
	for i in _zombies.size():
		var z: Vector3 = _zombies[i]
		var dc := Vector2(z.x - c.x, z.z - c.y).length()
		if dc > GUNSHIP_ZONE_R:
			continue
		if int(rule[3]) == 0:
			if dc < best_v:
				best_v = dc
				best = i
			continue
		var n := 0
		for j in _zombies.size():
			if j != i and Vector2(_zombies[j].x - z.x, _zombies[j].z - z.z).length() <= float(rule[4]):
				n += 1
		if n >= int(rule[3]) and -n < best_v:
			best_v = -n
			best = i
	return best


func _gs_fire(dt: float) -> void:
	var c := Vector2(float(_gs.tx), float(_gs.ty))
	var ammo: Dictionary = _gs.ammo
	var cd: Dictionary = _gs.cd
	for w in GUNSHIP_GUNS:
		var rule: Array = GUNSHIP_GUNS[w]
		cd[w] = maxf(0.0, float(cd[w]) - dt)
		if bool(_gs.get("gunner", false)) or int(ammo[w]) <= 0 or float(cd[w]) > 0.0:
			continue
		var i := _gs_target(rule, c)
		if i < 0:
			cd[w] = 0.25  # look again in a moment (the group search is O(n²))
			continue
		_gs_shoot(w, _zombies[i])


## One shot (g25: a burst) of gun `w` at the ground point `tp`.
func _gs_shoot(w: String, tp: Vector3) -> void:
	var rule: Array = GUNSHIP_GUNS[w]
	var ammo: Dictionary = _gs.ammo
	var cd: Dictionary = _gs.cd
	ammo[w] = maxi(0, int(ammo[w]) - int(rule[1]))
	cd[w] = float(rule[2])
	gunship_fired.emit(w, float(_gs.x), float(_gs.y))
	var sc := Vector2.from_angle(_rng.randf() * TAU) * _rng.randf() * float(rule[6])
	var node := _box_node(Vector3.ONE * (0.6 if w == "g25" else (1.0 if w == "g40" else 1.8)), Color("#FFB45A"))
	_intel_root.add_child(node)
	_gs_shells.append({"weapon": w, "x": tp.x + sc.x, "y": tp.z + sc.y, "t": float(rule[5]), "flight": float(rule[5]),
		"fx": float(_gs.x), "fy": float(_gs.y), "node": node})


func _gs_impacts(dt: float) -> void:
	for k in range(_gs_shells.size() - 1, -1, -1):
		var sh: Dictionary = _gs_shells[k]
		sh.t = float(sh.t) - dt
		var f := clampf(1.0 - float(sh.t) / float(sh.flight), 0.0, 1.0)
		if is_instance_valid(sh.node):
			(sh.node as Node3D).position = Vector3(lerpf(float(sh.fx), float(sh.x), f),
					lerpf(GUNSHIP_DRAW_ALT, 0.5, f), lerpf(float(sh.fy), float(sh.y), f))
		if float(sh.t) > 0.0:
			continue
		var rule: Array = GUNSHIP_GUNS[sh.weapon]
		var kills := 0
		for i in range(_zombies.size() - 1, -1, -1):
			var d := Vector2(_zombies[i].x - float(sh.x), _zombies[i].z - float(sh.y)).length()
			if d <= float(rule[7]) or (d <= float(rule[8]) and _rng.randf() < 0.4):
				_zombies.remove_at(i)
				kills += 1
		_killed += kills
		if not _gs.is_empty():
			_gs.kills = int(_gs.kills) + kills
		if sh.weapon == "h105":
			_gs_noise = minf(1.0, _gs_noise + 0.5)
		gunship_impact.emit(str(sh.weapon), float(sh.x), float(sh.y), kills)
		if is_instance_valid(sh.node):
			(sh.node as Node).queue_free()
		_gs_shells.remove_at(k)


func _gs_lose() -> void:
	if is_instance_valid(_gs.get("node")):
		(_gs.node as Node).queue_free()
	_gs = {}


func _tick_gunship(dt: float) -> void:
	_gs_noise = maxf(0.0, _gs_noise - dt / 20.0)
	_gs_impacts(dt)
	if _gs.is_empty():
		return
	var a: Vector2i = _gs.cell
	var strip_ok := _structures.has(a) and str(_structures[a].kind) == "airstrip"
	var st := str(_gs.state)
	if not strip_ok:
		_gs_lose()  # parked: destroyed with the strip; in the air: diverts to High Command
		return
	var td := _touchdown(a)
	var ap := _apron(a)
	if st != "on_station":
		_gs.gunner = false
	match st:
		"inbound", "returning":
			if str(_gs.leg) == "roll":
				_gs.alt = 0.0
				_gs.bank = 0.0
				if _gs_fly(ap.x, ap.y, GUNSHIP_ROLL_MS, dt):
					var dir := _strip_dir(a)
					_gs.yaw = atan2(dir.x, dir.y)  # nose down the strip
					_gs.leg = ""
					if st == "inbound":
						_gs.state = "parked"
						gunship_arrived.emit(a)
					else:
						_gs.order = ""
						# Rearm (90 s) with ground crew; without, it waits parked (rearm pending).
						var full: bool = _gs.ammo == _gunship_ammo_max()
						_gs.rearm = 0.0 if full else GUNSHIP_REARM_S
						_gs.state = "rearming" if not full and _workers_at(a) > 0 else "parked"
						gunship_done.emit(a, int(_gs.kills))
			else:
				var dd := Vector2(td.x - float(_gs.x), td.y - float(_gs.y)).length()
				_gs.alt = minf(GUNSHIP_ALT, dd * 0.12)
				_gs.bank = 0.0
				if _gs_fly(td.x, td.y, GUNSHIP_SPEED, dt):
					_gs.leg = "roll"
		"outbound":
			if str(_gs.get("leg", "")) == "takeoff":
				_gs.alt = 0.0
				var far := _arty_centre(a) - _strip_dir(a) * (AIRSTRIP_LEN * 0.5)
				if _gs_fly(far.x, far.y, GUNSHIP_ROLL_MS * 2.0, dt):
					_gs.leg = ""
			else:
				_gs.alt = minf(GUNSHIP_ALT, float(_gs.alt) + GUNSHIP_CLIMB * dt)
				var t := Vector2(float(_gs.tx), float(_gs.ty))
				var to := t - Vector2(float(_gs.x), float(_gs.y))
				if to.length() <= GUNSHIP_ORBIT_R + 2.0:
					_gs.state = "on_station"
					_gs.orbit = atan2(-to.y, -to.x)
				else:
					var aim := t - to.normalized() * GUNSHIP_ORBIT_R
					_gs_fly(aim.x, aim.y, GUNSHIP_SPEED, dt)
		"on_station":
			_gs.alt = minf(GUNSHIP_ALT, float(_gs.alt) + GUNSHIP_CLIMB * dt)
			_gs.bank = 0.35
			# Left-handed: counter-clockwise seen from above (x east, y south), guns on the left at the centre.
			_gs.orbit = float(_gs.orbit) - GUNSHIP_ORBIT_MS / GUNSHIP_ORBIT_R * dt
			var nx := float(_gs.tx) + cos(float(_gs.orbit)) * GUNSHIP_ORBIT_R
			var ny := float(_gs.ty) + sin(float(_gs.orbit)) * GUNSHIP_ORBIT_R
			_gs.yaw = atan2(-(nx - float(_gs.x)), -(ny - float(_gs.y)))
			_gs.x = nx
			_gs.y = ny
			_gs.station = maxf(0.0, float(_gs.station) - dt)
			_gs_fire(dt)
			var empty := int(_gs.ammo.g25) <= 0 and int(_gs.ammo.g40) <= 0 and int(_gs.ammo.h105) <= 0
			if float(_gs.station) <= 0.0 or empty:
				_gs.state = "returning"
				_gs.leg = "approach"
		"parked":
			if float(_gs.rearm) > 0.0 and _workers_at(a) > 0:  # crew back: the pending rearm starts
				_gs.state = "rearming"
		"rearming":
			if _workers_at(a) > 0:  # crew gone mid-rearm: the timer waits
				_gs.rearm = maxf(0.0, float(_gs.rearm) - dt)
			if float(_gs.rearm) <= 0.0:
				# The ammo comes out of the stock at the end of the rearm (like the core).
				var am: Dictionary = _gunship_ammo_max()
				var used := (int(am.g25) - int(_gs.ammo.g25)) / 10 + (int(am.g40) - int(_gs.ammo.g40)) * 2 \
						+ (int(am.h105) - int(_gs.ammo.h105)) * 6
				_ammo = maxi(0, _ammo - used)
				_gs.ammo = _gunship_ammo_max()
				_gs.state = "parked"
	var n: Node3D = _gs.node
	var gc := world_to_cell(Vector3(float(_gs.x), 0.0, float(_gs.y)))
	var gy: float = cell_to_world(gc).y if gc.x >= 0 else 0.0
	n.position = Vector3(float(_gs.x), gy + 1.3 + minf(float(_gs.alt), GUNSHIP_DRAW_ALT), float(_gs.y))
	n.rotation = Vector3(0.0, float(_gs.yaw), float(_gs.bank))


# Gunner seat (part 2: manned fire, thermal view).

const GUNSHIP_AIM_R := 160.0


func gunship_gunner(cell: Vector2i, on: bool) -> bool:
	var a := _strip_at(cell)
	if _gs.is_empty() or a.x < 0 or Vector2i(_gs.cell) != a:
		return false
	if on and (_game_over or str(_gs.state) != "on_station"):
		return false
	_gs.gunner = on
	return true


func gunship_fire(cell: Vector2i, weapon: String, x: float, y: float) -> Dictionary:
	var out := {"ok": false, "reason": "", "eta": float(GUNSHIP_GUNS[weapon][5]) if GUNSHIP_GUNS.has(weapon) else -1.0}
	var a := _strip_at(cell)
	if a.x < 0:
		out.reason = "ERR_NOT_AIRSTRIP"
	elif _gs.is_empty() or Vector2i(_gs.cell) != a:
		out.reason = "ERR_NO_GUNSHIP"
	elif not bool(_gs.get("gunner", false)) or str(_gs.state) != "on_station":
		out.reason = "ERR_NOT_MANNED"
	elif not GUNSHIP_GUNS.has(weapon):
		out.reason = "ERR_UNKNOWN_WEAPON"
	elif not (is_finite(x) and is_finite(y) and x >= 0.0 and y >= 0.0 and x <= MAP.x * CELL and y <= MAP.y * CELL):
		out.reason = "ERR_OFF_MAP"
	elif float(_gs.cd[weapon]) > 0.0:
		out.reason = "ERR_RELOADING"
	elif int(_gs.ammo[weapon]) <= 0:
		out.reason = "ERR_NO_AMMO"
	elif Vector2(x - float(_gs.tx), y - float(_gs.ty)).length() > GUNSHIP_AIM_R:
		out.reason = "ERR_OUT_OF_RANGE"
	else:
		out.ok = true
		_gs_shoot(weapon, Vector3(x, 0.0, y))
	return out


func gunship_view() -> Dictionary:
	if not _gunship_flying() or float(_gs.alt) <= 0.0:
		return {}
	return {"pos": Vector3(float(_gs.x), float(_gs.alt), float(_gs.y)), "look": Vector3(float(_gs.tx), 0.0, float(_gs.ty))}


func set_thermal(_on: bool) -> void:
	pass  # the stub's boxes have no heat


## Stub only: puts the strip's gunship in `state` (requests one first), for screenshots.
func debug_gunship(cell: Vector2i, state: String, ammo := {}) -> void:
	var a := _strip_at(cell)
	if a.x < 0:
		return
	if _gs.is_empty():
		_done["gunship"] = true
		_cpts += float(GUNSHIP_CP)
		request_gunship(a)
	var ap := _apron(a)
	_gs.state = state
	_gs.leg = ""
	_gs.ammo = _gunship_ammo_max()
	(_gs.ammo as Dictionary).merge(ammo, true)
	if state in ["parked", "rearming"]:
		_gs.x = ap.x
		_gs.y = ap.y
		_gs.alt = 0.0
		var dir := _strip_dir(a)
		_gs.yaw = atan2(dir.x, dir.y)
		_gs.rearm = GUNSHIP_REARM_S * 0.6 if state == "rearming" else 0.0
		if state == "rearming":
			(_gs.ammo as Dictionary).merge({"g25": 600, "g40": 40, "h105": 8}, true)


# Stub versions of the C++ debug helpers the smoke test uses (so its air wing sections run on the stub too).

func debug_add_materials(n: int) -> void:
	_materials += n


func debug_add_cp(n: float) -> void:
	_cpts += n


## Advances `seconds` of game time in 0.1 s steps (game speed 1 while it runs).
func debug_advance(seconds: float) -> void:
	var keep := _time_scale
	_time_scale = 1.0
	var left := seconds
	while left > 0.0:
		_process(minf(0.1, left))
		left -= 0.1
	_time_scale = keep


func debug_spawn_zombies(count: int, min_r: float, max_r: float) -> void:
	var bc := get_base_center()
	for i in count:
		var a := _rng.randf() * TAU
		var r := _rng.randf_range(min_r, max_r)
		_zombies.append(Vector3(bc.x + cos(a) * r, 0.0, bc.y + sin(a) * r))
