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
# Step 3e.
signal sensor_alert(cell: Vector2i, count: int)
signal mine_blast(cell: Vector2i, kills: int)
signal drone_report(station_cell: Vector2i, x: float, y: float, count: int)
signal roaming_horde_spawned()
signal aerostat_arrived()

const MAP := Vector2i(256, 256)
const CELL := 2.0
const COSTS := {"wall": 5, "gate": 20, "mg_nest": 80, "generator": 60, "pole": 4,
	"field": 15, "farmhouse": 60, "hand_pump": 20, "water_pump": 50, "warehouse": 80,
	"water_tower": 60, "tent": 25, "windmill": 70, "battery": 60, "research_tent": 40, "barracks": 120, "ciws": 250,
	"motion_sensor": 15, "drone_station": 80, "radar_tower": 120}
const MAX_HP := {"wall": 100.0, "gate": 150.0, "mg_nest": 200.0, "generator": 120.0, "pole": 40.0, "command_post": 1500.0,
	"field": 60.0, "farmhouse": 200.0, "hand_pump": 80.0, "water_pump": 120.0, "warehouse": 300.0,
	"water_tower": 200.0, "tent": 80.0, "windmill": 120.0, "battery": 100.0, "research_tent": 100.0, "barracks": 400.0, "ciws": 400.0,
	"motion_sensor": 40.0, "drone_station": 150.0, "radar_tower": 200.0}
## Step 3a footprints (unrotated w x h). Rotation quarter = rotation / 2; odd quarters swap w and h.
## The anchor cell passed to place/can_place is the top-left of the rotated footprint.
const SIZES := {"field": Vector2i(3, 3), "farmhouse": Vector2i(2, 2), "warehouse": Vector2i(3, 2),
	"water_tower": Vector2i(2, 2), "tent": Vector2i(2, 2), "research_tent": Vector2i(2, 2),
	"barracks": Vector2i(3, 2), "drone_station": Vector2i(2, 2), "radar_tower": Vector2i(2, 2)}
const JOBS := {"field": 1, "farmhouse": 2, "hand_pump": 1, "water_pump": 1, "mg_nest": 1, "research_tent": 3}
const JOB_CATEGORY := {"field": "food", "farmhouse": "food", "hand_pump": "water", "water_pump": "water", "mg_nest": "defence",
	"research_tent": "research", "command_post": "research"}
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
	["minefields", "intel", 30, 3, [], ["minefield"]],
	["drones", "intel", 35, 3, ["motion_sensors"], ["drone_station"]],
	["radar", "intel", 50, 4, ["motion_sensors"], ["radar_tower"]],
	["radar_range", "intel", 40, 3, ["radar"], []],
	["aerostat", "intel", 60, 5, ["radar"], ["aerostat"]],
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
var _cp := Vector2i(127, 127)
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


func get_map_size() -> Vector2i:
	return MAP


func get_cell_info(cell: Vector2i) -> Dictionary:
	var terrain := _terrain(cell)
	var anchor: Vector2i = _occ.get(cell, cell)
	var s: Dictionary = _structures.get(anchor, {})
	var out := _cell_info_base(cell, terrain, s)
	if _mines.has(cell) and s.is_empty():
		out.kind = "mine"
		out.armed = int(_mines[cell]) == 1
		return out
	if _in_cp(cell):
		out.cell = cell
		out = _cp_info(out)
		out.erase("cell")
		return out
	var kind := str(s.get("kind", ""))
	if kind != "":
		out.origin = anchor
		out.size = get_footprint(kind, int(s.get("rot", 0)))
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
		"motion_sensor", "drone_station", "radar_tower":
			_cell_info_3e(out, anchor, s)
	return out


func _cell_info_base(cell: Vector2i, terrain: String, s: Dictionary) -> Dictionary:
	return {
		"terrain": terrain,
		"buildable": terrain in ["grass", "road"] and not _in_cp(cell) and not _mines.has(cell),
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
	out.housing = 8 if _hq_stage == 2 else 4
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
	if SIZES.has(kind):
		var cells := footprint(kind, cell, rotation)
		if kind == "radar_tower" and _cells_of("radar_tower").size() >= 2:
			reason = "ERR_LIMIT_REACHED"
		var packed := PackedVector2Array()
		for c in cells:
			packed.append(Vector2(c))
			var ci := get_cell_info(c)
			if reason == "" and (not ci.buildable or ci.structure != ""):
				reason = "ERR_FOOTPRINT_BLOCKED"
		if reason == "" and cost > _materials:
			reason = "ERR_NO_MATERIALS"
		return {"valid": reason == "", "cost": cost, "reason": reason, "cells": packed}
	if kind == "gate":
		if info.structure != "wall":
			reason = "ERR_GATE_NEEDS_WALL"
	elif kind == "ciws" and info.structure == "wall":
		if int(info.get("tier", 1)) < 6:
			reason = "ERR_WALL_TOO_LOW"  # a CIWS goes on tier 6/7 walls or on open ground
	elif kind == "motion_sensor" and info.structure == "wall":
		pass  # Step 3e: a motion sensor may go on a wall cell
	elif not info.buildable:
		reason = "ERR_NOT_BUILDABLE"
	elif info.structure != "" and not (kind == "mg_nest" and info.structure == "wall"):
		reason = "ERR_OCCUPIED"  # an MG tower may go on a wall cell
	if reason == "" and cost > _materials:
		reason = "ERR_NO_MATERIALS"
	return {"valid": reason == "", "cost": cost, "reason": reason}


func place(kind: String, cell: Vector2i, rotation: int) -> bool:
	var r := can_place(kind, cell, rotation)
	if not r.valid:
		return false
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
	if not _structures.has(cell) or _structures[cell].kind != "gate":
		return false
	_structures[cell].open = not _structures[cell].open
	var n: Node3D = _structures[cell].node
	n.position.y = 1.6 if _structures[cell].open else 0.6
	return _structures[cell].open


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
	var demand := _demand()
	var night := _day
	var horde := maxi(8, roundi((10.0 + 1.2 * _noise) * (1.0 + 0.35 * (night - 1))))
	if _drones_flying() > 0:
		sources.append({"kind": "drones", "amount": 2.0 * _drones_flying()})
	if _blast_noise > 0.1:
		sources.append({"kind": "mines", "amount": _blast_noise})
	var st := {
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
		# Capacity online: 20 kW per generator while there is fuel (contract balance pass).
		"power_produced": 20.0 * _cells_of("generator").size() if _fuel > 0.0 else 0.0,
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
		"materials_cap": 600 + 400 * _cells_of("warehouse").size(),
		"ammo_cap": 4000 + 3000 * _cells_of("warehouse").size(),
		"fuel_cap": 400.0 + 300.0 * _cells_of("warehouse").size(),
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
		"housing": {"post": 8 if _hq_stage == 2 else 4, "tents": 4 * _cells_of("tent").size(),
				"barracks": 8 * _cells_of("barracks").size()},
		# Step 3d.
		"soldiers": _soldier_count(),
		"free_beds": _free_beds(),
		"squads": _squads.size(),
		"requisition_queue": PackedStringArray(_req_queue),
		"troop_flight": _troop_state(),
	}
	st.merge(_state_3e())
	return st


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
		if d > 26.0:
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
	# Step 3e: only walkers inside vision are drawn.
	var shown := 0
	for z in _zombies:
		if shown >= _zombie_mm.instance_count:
			break
		if not _stub_seen(z):
			continue
		_zombie_mm.set_instance_transform(shown, Transform3D(Basis(), z + Vector3(0, 0.9, 0)))
		shown += 1
	_zombie_mm.visible_instance_count = shown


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
			size = Vector3(0.3, 1.4, 0.3)
			col = Color("#3d4a3a")
			y = 0.7
		"drone_station":
			size = Vector3(1, 0.5, 1)
			col = Color("#55605a")
			y = 0.25
		"radar_tower":
			size = Vector3(1, 6.0, 1)
			col = Color("#8c9294")
			y = 3.0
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
	var hp: float = WALL_HP[clampi(tier, 1, 7)] if kind == "wall" else float(MAX_HP.get(kind, 100.0))
	_structures[cell] = {"kind": kind, "hp": hp * _rng.randf_range(0.6, 1.0), "max_hp": hp,
			"rot": rot, "open": false, "powered": false, "node": n, "tier": tier}
	if kind == "ciws":
		_structures[cell].mode = "auto"
		_structures[cell].heat = 0.0
		_structures[cell].spin = 0.0


func _remove_structure(cell: Vector2i) -> void:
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
				"motion_sensor", "drone_station", "radar_tower"]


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


## The command post sleeps 4, each tent 4 more (contract changes 3a).
func _housing() -> int:
	return (8 if _hq_stage == 2 else 4) + 4 * _cells_of("tent").size() + 8 * _cells_of("barracks").size()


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
	d += 0.2 * _cells_of("motion_sensor").size() + 4.0 * _cells_of("radar_tower").size()
	for d3 in _drones3e:
		if float(d3.battery) < 1.0 and str(d3.state) == "docked":
			d += 2.0
	return d


func _power_sources() -> Array:
	var wind_kw := 8.0 * pow(_wind, 1.5) * _cells_of("windmill").size()
	return [
		{"kind": "windmill", "count": _cells_of("windmill").size(), "kw": wind_kw},
		{"kind": "generator", "count": _cells_of("generator").size(), "running": _gens_running, "kw": 20.0 * _gens_running},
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
		_gens_running = mini(_cells_of("generator").size(), ceili(deficit / 20.0))
	var net := wind_kw + 20.0 * _gens_running - _demand()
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
	var ammo_cap := 4000 + 3000 * _cells_of("warehouse").size()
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
	return _housing() - _survivors.size() - _soldier_count() - queued


func get_requisitions() -> Array:
	var out := []
	for id in REQUISITIONS:
		var r: Dictionary = REQUISITIONS[id]
		var reason := ""
		if _game_over:
			reason = "ERR_GAME_OVER"
		elif r.requires != "" and not _done.has(r.requires):
			reason = "ERR_NOT_RESEARCHED"
		elif id == "aerostat" and (_aerostat_present or "aerostat" in _req_queue):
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
	return out


func requisition(id: String) -> bool:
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
				_deliver_aerostat()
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



# --- Step 3e: detection (fake) ----------------------------------------------
# Same names and keys as DPWorld; the behaviour is a cheap imitation so the UI runs without the
# extension. Core metres (x, y) map to world X, Z; the stub ground is flat (y = 0).

const MINE_COST := 4
const MINE_RECT_MAX := 12
const AEROSTAT_ALT := 120.0
var _fog := true                 # persists across new_game, like the core
var _mines := {}                 # Vector2i -> 1 armed / 2 spent
var _mines_version := 0
var _drones3e: Array = []        # [{station, state, x, y, z, yaw, battery, tx, ty, auto, auto_radar, t}]
var _contacts3e: Array = []      # [{id, x, y, count_est, source, age_s, roaming}]
var _next_contact := 1
var _blast_noise := 0.0
var _aerostat_present := false
var _aero := {}
var _roam: Array[Vector3] = []
var _roam_day := 0
var _sensor_cd := {}             # cell -> seconds
var _radar_t := 0.0


func _reset_3e() -> void:
	_mines.clear()
	_mines_version += 1
	_drones3e.clear()
	_contacts3e.clear()
	_next_contact = 1
	_blast_noise = 0.0
	_aerostat_present = false
	_aero = {}
	_roam.clear()
	_roam_day = 0
	_sensor_cd.clear()
	_radar_t = 0.0


func set_fog_of_war(enabled: bool) -> void:
	_fog = enabled


func _vision_sources() -> Array:
	var out := []  # [Vector3 centre, radius]
	var night := _is_night
	out.append([cell_to_world(_cp), 30.0 if night else 45.0])
	for c in _structures:
		var k := str(_structures[c].kind)
		var r := 12.0 if night else 20.0
		if k in ["mg_nest", "ciws"]:
			r = 30.0 if night else 45.0
		elif k == "motion_sensor" and bool(_structures[c].powered):
			r = 18.0
		out.append([cell_to_world(c), r])
	for d in _drones3e:
		if str(d.state) in ["outbound", "on_station", "returning"]:
			out.append([Vector3(d.x, 0, d.y), 35.0])
	if _aerostat_present:
		out.append([Vector3(_aero.x, 0, _aero.y), (60.0 if night else 90.0) * clampf(float(_aero.z) / AEROSTAT_ALT, 0.2, 1.0)])
	return out


func _stub_seen(p: Vector3) -> bool:
	if not _fog:
		return true
	for v in _vision_sources():
		var c: Vector3 = v[0]
		if Vector2(p.x - c.x, p.z - c.z).length() <= float(v[1]):
			return true
	return false


func get_visibility_size() -> Vector2i:
	return Vector2i(int(MAP.x * CELL / 4.0), int(MAP.y * CELL / 4.0))


## One byte per 4 m cell, row-major: 1 seen, 0 unseen (all 1 with fog off).
func get_visibility() -> PackedByteArray:
	var sz := get_visibility_size()
	var out := PackedByteArray()
	out.resize(sz.x * sz.y)
	out.fill(0 if _fog else 1)
	if not _fog:
		return out
	for v in _vision_sources():
		var c: Vector3 = v[0]
		var r := float(v[1])
		var x0 := maxi(0, floori((c.x - r) / 4.0))
		var x1 := mini(sz.x - 1, floori((c.x + r) / 4.0))
		var y0 := maxi(0, floori((c.z - r) / 4.0))
		var y1 := mini(sz.y - 1, floori((c.z + r) / 4.0))
		for y in range(y0, y1 + 1):
			for x in range(x0, x1 + 1):
				if Vector2(x * 4.0 + 2.0 - c.x, y * 4.0 + 2.0 - c.z).length() <= r:
					out[y * sz.x + x] = 1
	return out


func _count_est(n: int) -> int:
	for b in [5, 10, 25, 50]:
		if n <= b:
			return b
	return 100


func _add_contact(x: float, y: float, n: int, source: String, roaming := false) -> void:
	for c in _contacts3e:
		if c.source == source and Vector2(c.x - x, c.y - y).length() < 15.0:
			c.x = x
			c.y = y
			c.count_est = _count_est(n)
			c.age_s = 0.0
			return
	if _contacts3e.size() >= 64:
		_contacts3e.remove_at(0)
	_contacts3e.append({"id": _next_contact, "x": x, "y": y, "count_est": _count_est(n), "source": source,
		"age_s": 0.0, "roaming": roaming})
	_next_contact += 1


func get_contacts() -> Array:
	var out := []
	for c in _contacts3e:
		var e: Dictionary = c.duplicate()
		e.pos = Vector3(c.x, 0.0, c.y)
		out.append(e)
	return out


func _drone_for(station: Vector2i) -> Dictionary:
	station = _occ.get(station, station)
	if str(_structures.get(station, {}).get("kind", "")) != "drone_station":
		return {}
	for d in _drones3e:
		if d.station == station:
			return d
	var w := cell_to_world(station) + Vector3(1, 0, 1)
	var d := {"station": station, "state": "docked", "x": w.x, "y": w.z, "z": 0.0, "yaw": 0.0, "battery": 1.0,
		"tx": w.x, "ty": w.z, "auto": true, "auto_radar": false, "t": 0.0}
	_drones3e.append(d)
	return d


func get_drones() -> Array:
	var out := []
	for c in _cells_of("drone_station"):
		var d := _drone_for(c)
		out.append({"station": c, "state": d.state, "x": d.x, "y": d.y, "z": d.z,
			"pos": Vector3(d.x, d.z, d.y), "yaw": d.yaw, "battery": d.battery, "target": Vector2(d.tx, d.ty),
			"auto": d.auto, "auto_radar": d.auto_radar, "powered": bool(_structures[c].powered)})
	return out


func _drones_flying() -> int:
	var n := 0
	for d in _drones3e:
		if str(d.state) in ["outbound", "on_station", "returning"]:
			n += 1
	return n


func can_drone_investigate(station_cell: Vector2i, x: float, y: float) -> Dictionary:
	var d := _drone_for(station_cell)
	var reason := ""
	if _game_over:
		reason = "ERR_GAME_OVER"
	elif d.is_empty():
		reason = "ERR_NO_DRONE"
	elif str(d.state) in ["docked", "charging"] and float(d.battery) < 0.3:
		reason = "ERR_NOT_CHARGED"
	elif x < 0.0 or y < 0.0 or x > MAP.x * CELL or y > MAP.y * CELL:
		reason = "ERR_OUT_OF_RANGE"
	elif Vector2(x - d.x, y - d.y).length() / 18.0 + 3.0 > float(d.battery) * 240.0:
		reason = "ERR_OUT_OF_RANGE"
	return {"ok": reason == "", "reason": reason}


func drone_investigate(station_cell: Vector2i, x: float, y: float) -> bool:
	if not can_drone_investigate(station_cell, x, y).ok:
		return false
	var d := _drone_for(station_cell)
	d.state = "outbound"
	d.tx = x
	d.ty = y
	d.t = 0.0
	return true


func drone_recall(station_cell: Vector2i) -> bool:
	var d := _drone_for(station_cell)
	if d.is_empty() or not (str(d.state) in ["outbound", "on_station"]):
		return false
	d.state = "returning"
	return true


func set_drone_auto(station_cell: Vector2i, enabled: bool) -> bool:
	var d := _drone_for(station_cell)
	if d.is_empty():
		return false
	d.auto = enabled
	return true


func set_drone_auto_radar(station_cell: Vector2i, enabled: bool) -> bool:
	var d := _drone_for(station_cell)
	if d.is_empty():
		return false
	d.auto_radar = enabled
	return true


func _mine_rect(from: Vector2i, to: Vector2i) -> Array[Vector2i]:
	var out: Array[Vector2i] = []
	var a := Vector2i(mini(from.x, to.x), mini(from.y, to.y))
	var b := Vector2i(maxi(from.x, to.x), maxi(from.y, to.y))
	for y in range(a.y, b.y + 1):
		for x in range(a.x, b.x + 1):
			out.append(Vector2i(x, y))
	return out


func _mine_check(from: Vector2i, to: Vector2i, rearm: bool) -> Dictionary:
	var out := {"ok": false, "count": 0, "cost": 0, "reason": ""}
	var n := 0
	if _game_over:
		out.reason = "ERR_GAME_OVER"
	elif not _done.has("minefields"):
		out.reason = "ERR_NOT_RESEARCHED"
		out.requires = "minefields"
	elif absi(to.x - from.x) >= MINE_RECT_MAX or absi(to.y - from.y) >= MINE_RECT_MAX:
		out.reason = "ERR_TOO_LARGE"
	else:
		for c in _mine_rect(from, to):
			if rearm:
				n += 1 if int(_mines.get(c, 0)) == 2 else 0
			elif _in_map(c) and not _mines.has(c):
				var ci := get_cell_info(c)
				n += 1 if ci.buildable and ci.structure == "" else 0
		if n == 0:
			out.reason = "ERR_NO_SPENT_MINES" if rearm else "ERR_NOT_BUILDABLE"
		elif n * MINE_COST > _materials:
			out.reason = "ERR_NO_MATERIALS"
	out.count = n
	out.cost = n * MINE_COST
	out.ok = out.reason == ""
	return out


func can_place_mines(from: Vector2i, to: Vector2i) -> Dictionary:
	return _mine_check(from, to, false)


func place_mines(from: Vector2i, to: Vector2i) -> int:
	var r := _mine_check(from, to, false)
	if not r.ok:
		return 0
	var n := 0
	for c in _mine_rect(from, to):
		if _in_map(c) and not _mines.has(c):
			var ci := get_cell_info(c)
			if ci.buildable and ci.structure == "":
				_mines[c] = 1
				n += 1
	_materials -= n * MINE_COST
	_mines_version += 1
	return n


func can_rearm_mines(from: Vector2i, to: Vector2i) -> Dictionary:
	return _mine_check(from, to, true)


func rearm_mines(from: Vector2i, to: Vector2i) -> int:
	var r := _mine_check(from, to, true)
	if not r.ok:
		return 0
	for c in _mine_rect(from, to):
		if int(_mines.get(c, 0)) == 2:
			_mines[c] = 1
	_materials -= int(r.cost)
	_mines_version += 1
	return int(r.count)


func clear_mines(from: Vector2i, to: Vector2i) -> int:
	if absi(to.x - from.x) >= MINE_RECT_MAX or absi(to.y - from.y) >= MINE_RECT_MAX:
		return 0
	var n := 0
	for c in _mine_rect(from, to):
		if _mines.has(c):
			if int(_mines[c]) == 1:
				_materials += 2
			_mines.erase(c)
			n += 1
	if n > 0:
		_mines_version += 1
	return n


## cell_index * 4 + state (1 armed, 2 spent), cell_index = y * map_width + x.
func get_mines() -> PackedInt32Array:
	var out := PackedInt32Array()
	for c in _mines:
		out.append((c.y * MAP.x + c.x) * 4 + int(_mines[c]))
	return out


func get_mines_version() -> int:
	return _mines_version


func _deliver_aerostat() -> void:
	var w := cell_to_world(_cp + Vector2i(6, -2))
	_aerostat_present = true
	_aero = {"state": "inflating", "x": w.x, "y": w.z, "z": 0.0, "yaw": 0.0, "tx": w.x, "ty": w.z, "inflate": 0.0}
	aerostat_arrived.emit()


func move_aerostat(x: float, y: float) -> bool:
	if not _aerostat_present or _game_over or x < 0.0 or y < 0.0 or x > MAP.x * CELL or y > MAP.y * CELL:
		return false
	_aero.tx = x
	_aero.ty = y
	if str(_aero.state) != "inflating":
		_aero.state = "moving"
	return true


func debug_spawn_aerostat(pos: Vector3) -> void:
	_deliver_aerostat()
	_aero.x = pos.x
	_aero.y = pos.z
	_aero.tx = pos.x
	_aero.ty = pos.z


func debug_spawn_roaming(count: int) -> int:
	var centre := cell_to_world(_cp)
	var a := _rng.randf() * TAU
	var start := centre + Vector3(cos(a), 0, sin(a)) * 200.0
	for i in clampi(count, 0, 200):
		_roam.append(start + Vector3(_rng.randf_range(-8, 8), 0, _rng.randf_range(-8, 8)))
	roaming_horde_spawned.emit()
	return clampi(count, 0, 200)


func _cell_info_3e(out: Dictionary, anchor: Vector2i, s: Dictionary) -> void:
	match str(s.kind):
		"motion_sensor":
			out.sensor_active = bool(s.powered)
			out.sensor_count = int(s.get("sensor_count", 0))
			out.range_m = 18.0
			out.alerted = float(_sensor_cd.get(anchor, 0.0)) > 27.0
			if out.on_wall:
				_wall_keys(out, int(s.get("tier", 1)))
		"radar_tower":
			out.radar_range_m = 150.0 * (1.5 if _done.has("radar_range") else 1.0)
			out.dish_angle = fmod(_radar_t * TAU / 4.0, TAU)
			var n := 0
			for c in _contacts3e:
				n += 1 if c.source == "radar" else 0
			out.contacts_in_range = n
		"drone_station":
			var d := _drone_for(anchor)
			out.drone_state = d.state
			out.battery = d.battery
			out.auto = d.auto
			out.auto_radar = d.auto_radar


func _state_3e() -> Dictionary:
	var seen := 0
	for z in _zombies:
		seen += 1 if _stub_seen(z) else 0
	var armed := 0
	for c in _mines:
		armed += 1 if int(_mines[c]) == 1 else 0
	var a := {"present": _aerostat_present, "state": str(_aero.get("state", "")), "x": float(_aero.get("x", 0.0)),
		"y": float(_aero.get("y", 0.0)), "z": float(_aero.get("z", 0.0)), "yaw": float(_aero.get("yaw", 0.0)),
		"target": Vector2(float(_aero.get("tx", 0.0)), float(_aero.get("ty", 0.0))),
		"inflate": float(_aero.get("inflate", 0.0)),
		"pos": Vector3(float(_aero.get("x", 0.0)), float(_aero.get("z", 0.0)), float(_aero.get("y", 0.0))) if _aerostat_present else Vector3(),
		"vision_m": 60.0 if _is_night else 90.0}
	return {"fog_of_war": _fog, "seen_walkers": seen, "contacts": _contacts3e.size(),
		"drones": _cells_of("drone_station").size(), "drones_flying": _drones_flying(),
		"mines_armed": armed, "mines_spent": _mines.size() - armed,
		"radar_towers": _cells_of("radar_tower").size(), "roaming_walkers": _roam.size(), "aerostat": a}


func _tick_3e(dt: float) -> void:
	_blast_noise = maxf(0.0, _blast_noise - dt * 35.0 / 3.0)
	for c in _contacts3e:
		c.age_s += dt
	_contacts3e = _contacts3e.filter(func(c): return float(c.age_s) < (60.0 if c.source == "radar" else 30.0))
	# Motion sensors: zombies within 18 m raise an alert (30 s cooldown per sensor).
	for c in _sensor_cd.keys():
		_sensor_cd[c] = maxf(0.0, float(_sensor_cd[c]) - dt)
	for c in _cells_of("motion_sensor"):
		var s: Dictionary = _structures[c]
		if not bool(s.powered):
			continue
		var w := cell_to_world(c)
		var n := 0
		for z in _zombies:
			n += 1 if Vector2(z.x - w.x, z.z - w.z).length() <= 18.0 else 0
		s.sensor_count = n
		if n > 0 and float(_sensor_cd.get(c, 0.0)) <= 0.0:
			_sensor_cd[c] = 30.0
			_add_contact(w.x, w.z, n, "sensor")
			sensor_alert.emit(c, _count_est(n))
	# Radar: every 4 s a sweep turns the dead in range into contacts (one per tower, fake grouping).
	_radar_t += dt
	if fmod(_radar_t, 4.0) < dt and not _zombies.is_empty():
		for c in _cells_of("radar_tower"):
			if bool(_structures[c].powered):
				var z: Vector3 = _zombies[_rng.randi() % _zombies.size()]
				_add_contact(z.x, z.z, mini(_zombies.size(), 25), "radar")
	# Drones: fly at 18 m/s, hover 20 s, come home and recharge.
	for d in _drones3e:
		var home := cell_to_world(d.station) + Vector3(1, 0, 1)
		match str(d.state):
			"outbound", "returning":
				var tgt := Vector2(d.tx, d.ty) if d.state == "outbound" else Vector2(home.x, home.z)
				var to := tgt - Vector2(d.x, d.y)
				var step := 18.0 * dt
				d.z = minf(35.0, float(d.z) + 8.0 * dt) if d.state == "outbound" else maxf(0.0, float(d.z) - 8.0 * dt * float(to.length() < 30.0))
				if to.length() <= step:
					d.x = tgt.x
					d.y = tgt.y
					if d.state == "outbound":
						d.state = "on_station"
						d.t = 0.0
						var n := 0
						for z in _zombies:
							n += 1 if Vector2(z.x - d.x, z.z - d.y).length() <= 35.0 else 0
						if n > 0:
							_add_contact(d.x, d.y, n, "drone")
						drone_report.emit(d.station, d.x, d.y, _count_est(n) if n > 0 else 0)
					else:
						d.z = 0.0
						d.state = "charging"
				else:
					d.x += to.x / to.length() * step
					d.y += to.y / to.length() * step
					d.yaw = atan2(to.x, -to.y)
				d.battery = maxf(0.0, float(d.battery) - dt / 240.0)
			"on_station":
				d.t += dt
				d.battery = maxf(0.0, float(d.battery) - dt / 240.0)
				if float(d.t) >= 20.0 or float(d.battery) < 0.15:
					d.state = "returning"
			"charging", "docked":
				if bool(_structures.get(d.station, {}).get("powered", false)):
					d.battery = minf(1.0, float(d.battery) + dt / 60.0)
				d.state = "docked" if float(d.battery) >= 1.0 else "charging"
	# Mines: a zombie on an armed mine cell sets it off.
	if not _mines.is_empty():
		var i := 0
		while i < _zombies.size():
			var c := world_to_cell(_zombies[i])
			if int(_mines.get(c, 0)) == 1:
				_mines[c] = 2
				_mines_version += 1
				var w := cell_to_world(c)
				var kills := 0
				var j := _zombies.size() - 1
				while j >= 0:
					if Vector2(_zombies[j].x - w.x, _zombies[j].z - w.z).length() <= 3.0:
						_zombies.remove_at(j)
						kills += 1
					j -= 1
				_killed += kills
				_blast_noise = 35.0
				_add_contact(w.x, w.z, kills, "mine")
				mine_blast.emit(c, kills)
				i = 0
				continue
			i += 1
	# Aerostat: inflate 10 s, climb 4 m/s to 120 m, cruise 3 m/s.
	if _aerostat_present:
		if str(_aero.state) == "inflating":
			_aero.inflate = minf(1.0, float(_aero.inflate) + dt / 10.0)
			if float(_aero.inflate) >= 1.0:
				_aero.state = "moving"
		else:
			_aero.z = minf(AEROSTAT_ALT, float(_aero.z) + 4.0 * dt)
			var to := Vector2(_aero.tx - _aero.x, _aero.ty - _aero.y)
			if to.length() <= 3.0 * dt:
				_aero.x = _aero.tx
				_aero.y = _aero.ty
				if float(_aero.z) >= AEROSTAT_ALT:
					_aero.state = "holding"
			else:
				_aero.x += to.x / to.length() * 3.0 * dt
				_aero.y += to.y / to.length() * 3.0 * dt
				_aero.yaw = atan2(to.x, -to.y)
	# Roaming horde: from day 2, 09:00 once a day; joins the night horde at dusk.
	if _day >= 2 and _roam_day != _day and not _is_night and _minutes >= 9 * 60 and _minutes < 15 * 60:
		_roam_day = _day
		debug_spawn_roaming(mini(200, 30 + 15 * _day))
	if not _roam.is_empty():
		if _is_night:
			_zombies.append_array(_roam)
			_roam.clear()
		else:
			var centre := cell_to_world(_cp)
			for i in _roam.size():
				var p := _roam[i]
				var tangent := Vector3(-(p.z - centre.z), 0, p.x - centre.x).normalized()
				_roam[i] = p + tangent * 0.5 * dt
