class_name BuildCatalog
## What the build bar offers: categories, their tools in hotkey order (1-5), and per-kind
## metadata the UI needs before DPWorld answers (fallback cost, footprint, icon, i18n keys).
## Live costs and validity always come from DPWorld.can_place(); numbers here are the
## step 3a/3b/3c contract values (docs/ARCHITECTURE.md) and only fill the tiles.

const CATEGORIES := [
	# [id, name key, icon, tools in slot order]
	["defence", "CAT_DEFENCE", "shield", ["wall", "gate", "mg_nest", "upgrade", "ciws", "searchlight", "wall_stairs"]],
	["power", "CAT_POWER", "power", ["generator", "pole", "windmill", "battery"]],
	["food", "CAT_FOOD_WATER", "food", ["field", "farmhouse", "hand_pump", "water_pump", "water_tower"]],
	# Forest clearing: the seventh Base slot opens the clearing tools (mark / cancel), like the minefield tile.
	# Trenches: the eighth opens the trench tools (mark / cancel or fill in).
	["base", "CAT_BASE", "house", ["tent", "warehouse", "research_tent", "barracks", "supply_depot", "radio_mast", "clear_forest",
		"trench"]],
	# Step 3e: detection. The minefield tile opens the mine tools (lay / re-arm / clear).
	["intel", "CAT_INTEL", "radar", ["motion_sensor", "drone_station", "radar_tower", "mines"]],
	# Step 3f: roads and the vehicle buildings. The contract puts the garage and the hangar in
	# "Logistics/Defence"; there is no Logistics tab and Defence already has five slots, so they
	# sit next to the roads they need (ERR_NO_ROAD_ACCESS). The wide vehicle gate (playtest 3f)
	# is the sixth slot: it belongs with the roads and garages, and tanks / APCs need it.
	# Air wing part 2: the airstrip (slot 7) is a long road-like strip, so it lives with the roads.
	["roads", "CAT_ROADS", "road", ["path", "road", "road_remove", "garage", "heavy_hangar", "vehicle_gate",
		"airstrip"]],
	# Artillery and air wing: Defence is full since wall stairs, so the guns and the helipad get their own
	# Fire support tab (mortar pit 1, howitzer 2, helipad 3), locked behind their research.
	["fire_support", "CAT_FIRE_SUPPORT", "howitzer", ["mortar_pit", "howitzer", "helipad"]],
]

## kind -> [name key, icon, fallback cost]
const KINDS := {
	"wall": ["STRUCT_WALL", "walls", 5],
	"gate": ["STRUCT_GATE", "gate", 20],
	"mg_nest": ["STRUCT_MG_NEST", "mg_nest", 80],
	"generator": ["STRUCT_GENERATOR", "generator", 60],
	"pole": ["STRUCT_POLE", "pole", 4],
	"windmill": ["STRUCT_WINDMILL", "windmill", 70],
	"battery": ["STRUCT_BATTERY", "battery", 60],
	"field": ["STRUCT_FIELD", "field", 15],
	"farmhouse": ["STRUCT_FARMHOUSE", "farmhouse", 60],
	"hand_pump": ["STRUCT_HAND_PUMP", "hand_pump", 20],
	"water_pump": ["STRUCT_WATER_PUMP", "water_pump", 50],
	"water_tower": ["STRUCT_WATER_TOWER", "water_tower", 60],
	"tent": ["STRUCT_TENT", "tent", 25],
	"warehouse": ["STRUCT_WAREHOUSE", "warehouse", 80],
	"research_tent": ["STRUCT_RESEARCH_TENT", "research_tent", 40],
	"barracks": ["STRUCT_BARRACKS", "barracks", 120],
	# Balance pass 1: supply depot (+20 materials a minute, max 3).
	"supply_depot": ["STRUCT_SUPPLY_DEPOT", "supply_depot", 100],
	# Balance pass 2: radio mast (+2 survivors a day while powered, noise 6, max 2).
	"radio_mast": ["STRUCT_RADIO_MAST", "radio_mast", 80],
	"ciws": ["STRUCT_CIWS", "ciws", 250],
	"searchlight": ["STRUCT_SEARCHLIGHT", "searchlight", 30],
	# Reinder 2026-12-20: stairs against the inside of a walkway wall, the only way up for soldiers.
	"wall_stairs": ["STRUCT_WALL_STAIRS", "stairs", 15],
	# Artillery (fire missions from the command panel or the gun's selection).
	"mortar_pit": ["STRUCT_MORTAR_PIT", "mortar", 120],
	"howitzer": ["STRUCT_HOWITZER", "howitzer", 350],
	# Air wing: a pad for one attack helicopter (requested from the pad's selection or the command panel).
	"helipad": ["STRUCT_HELIPAD", "helipad", 150],
	# Not a structure: the wall upgrade tool (drag along a wall, step 3b).
	"upgrade": ["TOOL_UPGRADE", "upgrade", 0],
	"command_post": ["STRUCT_COMMAND_POST", "flag", 0],
	# Not a build-bar kind: the command post upgrade (step 3c), placed from the post's selection.
	"hq_bunker": ["STRUCT_HQ_BUNKER", "bunker", 300],
	# Not build-bar kinds: squad order tools (step 3d), started from the command panel.
	"man_wall": ["TOOL_MAN_WALL", "man_wall", 0],
	"guard": ["TOOL_GUARD", "guard", 0],
	# Step 3e: detection.
	"motion_sensor": ["STRUCT_MOTION_SENSOR", "motion_sensor", 15],
	"drone_station": ["STRUCT_DRONE_STATION", "drone", 80],
	"radar_tower": ["STRUCT_RADAR_TOWER", "radar", 120],
	# Not structures: the minefield rectangle tools (cost per mine cell).
	"mines": ["TOOL_MINES", "mines", 4],
	"mines_rearm": ["TOOL_MINES_REARM", "mines", 4],
	"mines_clear": ["TOOL_MINES_CLEAR", "mines", 0],
	# Not structures: the forest clearing rectangle tools (cost per forest cell; cancel refunds).
	"clear_forest": ["TOOL_CLEAR_FOREST", "clear_forest", 2],
	"clear_forest_cancel": ["TOOL_CLEAR_FOREST_CANCEL", "clear_forest", 0],
	# Not structures: the trench rectangle tools (cost per cell; cancel refunds marks, fills dug cells in).
	"trench": ["TOOL_TRENCH", "trench", 3],
	"trench_cancel": ["TOOL_TRENCH_CANCEL", "trench", 0],
	# Not build-bar kinds: click tools started from a selection or the command panel.
	"drone_target": ["TOOL_DRONE_TARGET", "drone", 0],
	"aerostat_move": ["TOOL_AEROSTAT_MOVE", "aerostat", 0],
	# Air support: pick the drop point for the scout helicopter (started from the command panel).
	"air_lure": ["TOOL_AIR_LURE", "noise", 0],
	"air_bomb": ["TOOL_AIR_BOMB", "mines", 0],
	# Artillery: pick the target of a fire mission (started from the command panel or a gun).
	"arty_mortar": ["TOOL_ARTY_MORTAR", "mortar", 0],
	"arty_howitzer": ["TOOL_ARTY_HOWITZER", "howitzer", 0],
	"arty_mlrs": ["TOOL_ARTY_MLRS", "mlrs", 0],
	"arty_mlrs_guided": ["TOOL_ARTY_MLRS_GUIDED", "laser_mark", 0],
	"arty_mortar_illum": ["TOOL_ARTY_MORTAR_ILLUM", "flare", 0],
	"arty_howitzer_illum": ["TOOL_ARTY_HOWITZER_ILLUM", "flare", 0],
	# Air wing: pick the area the attack helicopter of a pad circles (started from the pad or the command panel).
	"heli_attack": ["TOOL_HELI_ATTACK", "attack_heli", 0],
	# Jet strikes: pick the target for the strike jet (started from the command panel).
	"air_heavy": ["TOOL_AIR_HEAVY", "heavy_bomb", 0],
	"air_fae": ["TOOL_AIR_FAE", "fuel_air", 0],
	# Step 3f: roads (drag a line; cost per cell) and the vehicle buildings.
	"path": ["TOOL_PATH", "path", 1],
	"road": ["TOOL_ROAD", "road", 3],
	"road_remove": ["TOOL_ROAD_REMOVE", "road_remove", 0],
	"garage": ["STRUCT_GARAGE", "garage", 120],
	"heavy_hangar": ["STRUCT_HEAVY_HANGAR", "heavy_hangar", 260],
	# Step 3f playtest: wide gate, 3 cells in a straight wall line (anchor = middle cell).
	"vehicle_gate": ["STRUCT_VEHICLE_GATE", "vehicle_gate", 60],
	# Air wing: a 5×36 runway for the Spectre gunship (requested from the strip or the command panel).
	"airstrip": ["STRUCT_AIRSTRIP", "airstrip", 500],
	# Air wing: pick the area the gunship orbits (started from the strip or the command panel).
	"gunship_orbit": ["TOOL_GUNSHIP_ORBIT", "gunship", 0],
	# Not build-bar kinds: vehicle order tools (step 3f), started from the command panel.
	"veh_move": ["TOOL_VEH_MOVE", "veh_move", 0],
	"veh_patrol": ["TOOL_VEH_PATROL", "patrol", 0],
	"veh_sortie": ["TOOL_VEH_SORTIE", "sortie", 0],
	"veh_guard": ["TOOL_VEH_GUARD", "guard", 0],
	"veh_deploy": ["TOOL_VEH_DEPLOY", "outpost", 0],  # outpost kit only
}

## Step 3c HQ bunker (command post upgrade): footprint, cost and build time (contract values;
## preview_hq() has the live answer).
const HQ_SIZE := Vector2i(4, 4)
const HQ_COST := 300
const HQ_HOURS := 6
## Beds per housing kind (balance pass 2: post 8, bunker 12; tent 4, barracks 8).
const HOUSING := {"command_post": 8, "hq_bunker": 12, "tent": 4, "barracks": 8}  # balance pass 2: post 8, bunker 12
## Whole-wall upgrade discount (contract: ceil(0.9 x sum)).
const LOOP_DISCOUNT := 0.10

## Unrotated footprint (w x h) of multi-cell kinds. Rotation quarter = rotation / 2;
## odd quarters swap w and h. The anchor cell is the top-left of the rotated footprint.
const SIZES := {
	"field": Vector2i(3, 3), "farmhouse": Vector2i(2, 2), "warehouse": Vector2i(3, 2),
	"water_tower": Vector2i(2, 2), "tent": Vector2i(2, 2), "research_tent": Vector2i(2, 2),
	"barracks": Vector2i(3, 2), "drone_station": Vector2i(2, 2), "radar_tower": Vector2i(2, 2),
	"garage": Vector2i(3, 4), "heavy_hangar": Vector2i(4, 5), "supply_depot": Vector2i(3, 3),
	"mortar_pit": Vector2i(2, 2), "howitzer": Vector2i(3, 3), "helipad": Vector2i(3, 3),
	"airstrip": Vector2i(5, 36),
}

## Vehicle gate: cells along the wall line, centred on the anchor (contract: 3).
const VEHICLE_GATE_CELLS := 3
## Gate kinds (open / close, G key, auto close at dusk).
const GATE_KINDS := ["gate", "vehicle_gate"]


static func is_gate(kind: String) -> bool:
	return kind in GATE_KINDS


## The vehicle gate's cells for an anchor (middle cell) and axis ("x" along the map x, "z").
static func vehicle_gate_cells(anchor: Vector2i, axis: String) -> Array:
	var step := Vector2i(1, 0) if axis == "x" else Vector2i(0, 1)
	var out: Array = []
	var half := VEHICLE_GATE_CELLS / 2
	for i in range(-half, half + 1):
		out.append(anchor + step * i)
	return out


## Tools that drag a line over the grid instead of placing one structure.
const LINE_TOOLS := ["wall", "upgrade"]
## Squad order tools (step 3d): not build tools, they order the selected squad.
const SQUAD_TOOLS := ["man_wall", "guard"]
## Right-click quick order: the longest wall stretch (cells) a squad mans around the click.
const QUICK_WALL_RUN := 12
## Gate upgrades cost this many times a wall cell's tier step (core GATE_UPGRADE_MULT).
const GATE_UPGRADE_MULT := 2
## Step 3e minefield tools: drag a rectangle (max MINE_MAX × MINE_MAX cells), in sub-tool order.
const MINE_TOOLS := ["mines", "mines_rearm", "mines_clear"]
## Forest clearing tools: drag a rectangle (max CLEAR_MAX × CLEAR_MAX cells), in sub-tool order.
## Right-drag with the mark tool cancels too.
const CLEAR_TOOLS := ["clear_forest", "clear_forest_cancel"]
## Trench tools: drag a rectangle (max TRENCH_MAX × TRENCH_MAX cells), in sub-tool order. Right-drag cancels.
const TRENCH_TOOLS := ["trench", "trench_cancel"]
## Step 3e click tools that pick a point on the map (not build tools; keep the selection).
const POINT_TOOLS := ["drone_target", "aerostat_move", "air_lure", "air_bomb", "arty_mortar", "arty_howitzer",
	"arty_mlrs", "arty_mlrs_guided", "arty_mortar_illum", "arty_howitzer_illum",
	"heli_attack", "gunship_orbit", "air_heavy", "air_fae"]
## Air support click tools -> the DPWorld.air_support() kind they order.
const AIR_TOOLS := {"air_lure": "lure_drop", "air_bomb": "bomb_run", "air_heavy": "heavy_bomb_run",
	"air_fae": "fuel_air_bomb"}
## Step 3f road tools: drag a snapped line like walls (no tiers, no rotation).
const ROAD_TOOLS := ["path", "road", "road_remove"]
## Step 3f vehicle order tools: click points on the map for the selected vehicle.
const VEHICLE_TOOLS := ["veh_move", "veh_patrol", "veh_sortie", "veh_guard", "veh_deploy"]

## Wall tiers (step 3b contract), index = tier: [name key, max HP, cost per cell, preview colour].
## The colours are the main body tones of the 3D tier meshes (src/godot/dp_walls.cpp: grey
## barriers, stake wood, galvanised chain-link, palisade logs, blue-grey steel, light T-wall
## concrete, darker poured concrete), lifted where needed for 4.5:1 on the HUD plates, so the
## drawn preview tells the tiers apart without competing with the state colours.
const WALL_TIERS := [
	["", 0, 0, Color.WHITE],
	["WALL_T1", 100, 5, Color("#BABDB4")],
	["WALL_T2", 180, 8, Color("#B98E5C")],
	["WALL_T3", 260, 12, Color("#B4BAB7")],
	["WALL_T4", 420, 20, Color("#B2814F")],
	["WALL_T5", 600, 26, Color("#8496A0")],
	["WALL_T6", 900, 40, Color("#B3B0A8")],
	["WALL_T7", 1400, 60, Color("#98938A")],
]
const MAX_TIER := 7

## Research branches in column order: [id, name key, icon].
const BRANCHES := [
	["construction", "BRANCH_CONSTRUCTION", "walls"],
	["defence", "BRANCH_DEFENCE", "mg_nest"],
	["economy", "BRANCH_ECONOMY", "food"],
	["intel", "BRANCH_INTEL", "radar"],
	# Artillery: a sub-group of Defence in the research panel (stacked under its column).
	["artillery", "BRANCH_ARTILLERY", "howitzer"],
	# Air wing: a narrow column of its own (attack helicopters -> airfield -> gunship). Under Intel
	# the chain made the Economy/Intel column nine rows tall, past the bottom of the panel.
	["air", "BRANCH_AIR", "gunship"],
]
## Branches drawn under another branch's column instead of in a column of their own (step 3e:
## a fourth column of cards does not fit 1920 px; Economy is short, Intel goes below it).
## Artillery: MG drill already has three children; a fourth lane made the tree wider than the
## panel, so the two artillery nodes sit in their own group under Defence (MG drill as a chip).
const BRANCH_STACK := {"intel": "economy", "artillery": "defence"}
## Research panel only: nodes shown in a UI group of their own, whatever branch the core files them under.
const RESEARCH_GROUP := {"mortar_pit": "artillery", "howitzer": "artillery", "mlrs": "artillery",
	"laser_designation": "artillery", "illumination_rounds": "artillery", "long_burn_illumination": "artillery",
	"attack_helicopters": "air", "airfield": "air", "gunship": "air"}

## Icon per research node (the tree itself comes from DPWorld.get_research_tree()).
const RESEARCH_ICONS := {
	"wall_t2": "walls", "wall_t3": "walls", "wall_t4": "walls", "wall_t5": "walls", "wall_t6": "walls",
	"wall_t7": "walls", "reinforced_gates": "gate", "mg_drill": "mg_nest", "searchlight_optics": "searchlight",
	"fast_traverse": "rotate", "groundwater_pumps": "water_pump", "battery_banks": "battery",
	"irrigation": "field", "large_storage": "warehouse",
	"hq_bunker": "bunker", "barracks": "barracks", "self_sufficiency": "farmhouse",
	"sniper_training": "sniper", "auto_turret": "auto_turret", "ciws": "ciws",
	"motion_sensors": "motion_sensor", "minefields": "mines", "drones": "drone", "radar": "radar",
	"radar_range": "radar", "aerostat": "aerostat", "heli_payload": "helicopter",
	"jet_strikes": "jet", "fuel_air_bomb": "fuel_air",
	"large_windmills": "windmill", "wind_turbines": "windmill", "power_pylons": "pole", "hv_lines": "pole", "heavy_radar": "radar", "phased_array": "radar", "large_tents": "tent", "prefab_huts": "tent",
	"motor_pool": "garage", "paved_roads": "road", "heavy_armour": "mbt", "fuel_runs": "fuel_tanker", "grid_repair": "pole", "coal_power": "coal_plant",
	"outpost_kit": "outpost", "camouflage_netting": "outpost", "drone_thermal": "drone",
	"mortar_pit": "mortar", "howitzer": "howitzer", "mlrs": "mlrs", "laser_designation": "laser_mark",
	"illumination_rounds": "flare", "long_burn_illumination": "flare", "attack_helicopters": "attack_heli",
	"airfield": "airstrip", "gunship": "gunship",
}
## Step 3f: the contract lets the core file the vehicle nodes under a "vehicles" branch; the UI
## shows them under construction (motor pool, paved roads) and defence (heavy armour).
const RESEARCH_BRANCH := {"motor_pool": "construction", "paved_roads": "construction", "fuel_runs": "construction", "heavy_armour": "defence"}
## Step 3e: research node that unlocks a build-bar tool, for tools whose node does not list the
## kind in `unlocks` (the minefield tool is not a structure kind).
const TOOL_RESEARCH := {"mines": "minefields", "mines_rearm": "minefields", "mines_clear": "minefields",
	"motion_sensor": "motion_sensors", "drone_station": "drones", "radar_tower": "radar",
	"road": "paved_roads", "garage": "motor_pool", "heavy_hangar": "heavy_armour", "vehicle_gate": "motor_pool",
	"mortar_pit": "mortar_pit", "howitzer": "howitzer", "helipad": "attack_helicopters",
	"airstrip": "airfield"}

## Step 3d requisitions (High Command, paid in CP): id -> [name key, icon, CP cost, soldiers,
## research node]. Live cost and availability come from DPWorld.get_requisitions().
const REQUISITIONS := {
	"rifle_squad": ["REQ_RIFLE_SQUAD", "squad", 40, 4, ""],
	"sniper_team": ["REQ_SNIPER_TEAM", "sniper", 60, 2, "sniper_training"],
	# Step 3e: no soldiers, max 1; delivered by the troop helicopter.
	"aerostat": ["REQ_AEROSTAT", "aerostat", 120, 0, "aerostat"],
}
## Troop helicopter flight time at x1 (contract: ETA 20 s).
const TROOP_ETA_S := 20
## Squad experience levels (get_squads().experience 0..3).
const EXPERIENCE := ["XP_GREEN", "XP_REGULAR", "XP_VETERAN", "XP_ELITE"]
## Squad orders: order -> [label key, icon].
const SQUAD_ORDERS := {
	"man_wall": ["ORDER_MAN_WALL", "man_wall"],
	"guard": ["ORDER_GUARD", "guard"],
	"return": ["ORDER_RETURN", "return"],
}
## Turret modes for automatic MG towers and the CIWS (set_turret_mode), in button order.
const TURRET_MODES := ["auto", "horde_alert", "last_line", "hold"]
## MG tower → automatic turret (upgrade_turret): materials and power (contract values).
## Building levels (power-grid pass, contract values; live cost/research come from
## can_upgrade_building): kind -> one entry per level [name key, research node, materials, stat].
## The stat is shown with LEVEL_STAT[kind] (windmill: peak kW at full wind).
const LEVELS := {
	"windmill": [["STRUCT_WINDMILL", "", 0, 8.0], ["LEVEL_WINDMILL_1", "large_windmills", 90, 24.0],
			["LEVEL_WINDMILL_2", "wind_turbines", 180, 56.0]],
	# Pole: stat = span to the next pole / pylon in metres (HV pylon feeds buildings within 24 m).
	"pole": [["STRUCT_POLE", "", 0, 12.0], ["LEVEL_POLE_1", "power_pylons", 20, 24.0], ["LEVEL_POLE_2", "hv_lines", 50, 48.0]],
	# Radar tower: stat = range bonus of the level in % (range and sweep show in the radar rows).
	"radar_tower": [["STRUCT_RADAR_TOWER", "", 0, 0.0], ["LEVEL_RADAR_TOWER_1", "heavy_radar", 150, 50.0],
			["LEVEL_RADAR_TOWER_2", "phased_array", 300, 120.0]],
	# Tent: stat = beds.
	"tent": [["STRUCT_TENT", "", 0, 4.0], ["LEVEL_TENT_1", "large_tents", 40, 8.0], ["LEVEL_TENT_2", "prefab_huts", 90, 12.0]],
}
const LEVEL_STAT := {"windmill": ["SEL_LEVEL_STAT_KW", "SEL_LEVEL_STAT_KW_VALUE"],
	"pole": ["SEL_LEVEL_STAT_SPAN", "SEL_LEVEL_STAT_M_VALUE"],
	"radar_tower": ["SEL_LEVEL_STAT_RANGE", "SEL_LEVEL_STAT_PCT_VALUE"],
	"tent": ["SEL_BEDS", "SEL_LEVEL_STAT_BEDS_VALUE"]}

## Name key of a building at its level (level 0 = the plain kind name).
static func level_name_key(kind: String, level: int) -> String:
	var lv: Array = LEVELS.get(kind, [])
	if lv.is_empty():
		return name_key(kind)
	return str(lv[clampi(level, 0, lv.size() - 1)][0])

const TURRET_UPGRADE_COST := 60
const TURRET_POWER_KW := 1
## Guard radius in cells (order "guard").
const GUARD_RADIUS := 4
## CIWS facts for the tile and selection (contract values).
const CIWS_RANGE_M := 60.0
const CIWS_POWER_KW := 8

## Step 3e detection facts (contract values; the live answers come from DPWorld).
const SENSOR_RADIUS_M := 18.0
## Power-grid pass: stand-alone searchlight (game.h SEARCHLIGHT_REACH / _POOL_R, 2 kW at night).
const SEARCHLIGHT_REACH_M := 26.0
const SEARCHLIGHT_POOL_M := 11.0
const DRONE_VISION_M := 35.0
const DRONE_SPEED_MS := 18.0
const DRONE_ENDURANCE_S := 240.0
const DRONE_MIN_BATTERY := 0.3
const RADAR_RANGE_M := 150.0
const RADAR_RANGE_RESEARCHED_M := 225.0
const RADAR_MAX := 2
const RADAR_SWEEP_S := 4
const AEROSTAT_VISION_DAY_M := 90.0
const AEROSTAT_VISION_NIGHT_M := 60.0
const AEROSTAT_SPEED_MS := 3.0
const MINE_COST := 4
const MINE_MAX := 12
## Forest clearing (contract values; DPWorld.can_mark_clearing has the live answer): materials per
## forest cell at order, wood back per felled cell, game seconds per cell per builder, rectangle side.
const CLEAR_COST := 2
const CLEAR_WOOD := 1
const CLEAR_S_PER_CELL := 4.0
const CLEAR_MAX := 12
## Trenches (contract values; DPWorld.can_mark_trench has the live answer): materials per cell at order,
## game seconds per cell per builder, rectangle side, walkers (alive or dead) that fill one cell.
const TRENCH_COST := 3
const TRENCH_S_PER_CELL := 6.0
const TRENCH_MAX := 12
const TRENCH_FILL := 4
## Power draw (kW) of the detection kinds, for tiles and selection.
const INTEL_POWER := {"motion_sensor": 0.2, "drone_station": 2.0, "radar_tower": 4.0}
## Contact source -> [label key, icon].
const CONTACT_SOURCES := {
	"radar": ["CONTACT_SRC_RADAR", "radar"],
	"sensor": ["CONTACT_SRC_SENSOR", "motion_sensor"],
	"mine": ["CONTACT_SRC_MINE", "mines"],
	"drone": ["CONTACT_SRC_DRONE", "drone"],
	"last_seen": ["CONTACT_SRC_LAST_SEEN", "clock"],
	"decoy": ["CONTACT_SRC_DECOY", "noise"],
}

## Air support (scout helicopter payloads, research heli_payload; contract values, the live answers
## come from DPWorld.can_air_support()): kind -> [click tool, button key, icon, CP cost].
const AIR_SUPPORT := {
	"lure_drop": ["air_lure", "CMD_AIR_LURE", "noise", 30],
	"bomb_run": ["air_bomb", "CMD_AIR_BOMB", "mines", 50],
	"heavy_bomb_run": ["air_heavy", "CMD_AIR_HEAVY", "heavy_bomb", 120],
	"fuel_air_bomb": ["air_fae", "CMD_AIR_FAE", "fuel_air", 200],
}
## Flown by the scout helicopter / by the strike jet (separate flights and cooldowns).
const SCOUT_KINDS := ["lure_drop", "bomb_run"]
const JET_KINDS := ["heavy_bomb_run", "fuel_air_bomb"]
const AIR_RESEARCH := "heli_payload"
const DECOY_PULL_M := 160.0
const DECOY_S := 180.0
const BOMB_KILL_M := 10.0
const BOMB_HURT_M := 18.0
const BOMB_SPACING_M := 6.0
const BOMB_MIN_BASE_M := 60.0
const DECOY_MIN_BASE_M := 80.0
const AIR_COOLDOWN_S := 60.0
const SCOUT_SPEED_MS := 45.0
## Artillery (fire missions; contract values, the live answers come from DPWorld.can_fire_mission()
## and get_state()["artillery"]): order kind -> {tool, structure kind, button / name keys, icon,
## research node, min / max range m, reload s (full crew), ammo per round, crew}.
const ARTILLERY := {
	"mortar": {"tool": "arty_mortar", "structure": "mortar_pit", "name": "ARTY_MORTAR", "icon": "mortar",
		"research": "mortar_pit", "min_m": 30.0, "max_m": 300.0, "reload_s": 4.0, "ammo": 2, "crew": 2,
		"kill_m": 4.0, "hurt_m": 9.0},
	"howitzer": {"tool": "arty_howitzer", "structure": "howitzer", "name": "ARTY_HOWITZER", "icon": "howitzer",
		"research": "howitzer", "min_m": 100.0, "max_m": 1100.0, "reload_s": 10.0, "ammo": 6, "crew": 3,
		"kill_m": 8.0, "hurt_m": 18.0},
	# MLRS: a vehicle, not a building ("structure" is empty, "vehicle" says what to request). The area
	# salvo always empties the pod (no rounds picker); "scatter_m" is the circle the rockets spread over.
	"mlrs": {"tool": "arty_mlrs", "structure": "", "vehicle": "mlrs", "name": "ARTY_MLRS", "icon": "mlrs",
		"research": "mlrs", "min_m": 200.0, "max_m": 1100.0, "reload_s": 15.0, "ammo": 10, "crew": 3,
		"kill_m": 8.0, "hurt_m": 18.0, "scatter_m": 45.0, "rounds": 12, "fire": "CMD_MLRS_SALVO"},
	"mlrs_guided": {"tool": "arty_mlrs_guided", "structure": "", "vehicle": "mlrs", "name": "ARTY_MLRS_GUIDED",
		"icon": "laser_mark", "research": "laser_designation", "min_m": 200.0, "max_m": 1100.0, "reload_s": 15.0,
		"ammo": 20, "crew": 3, "kill_m": 8.0, "hurt_m": 18.0, "scatter_m": 2.0, "fire": "CMD_MLRS_STRIKE"},
	# Illumination: one flare from one gun of "base" (whose row and selection panel carry the button).
	# "light_m" = the pool of light, "pull_m" = how far off the dead see it.
	"mortar_illum": {"tool": "arty_mortar_illum", "structure": "mortar_pit", "base": "mortar", "name": "ARTY_MORTAR_ILLUM",
		"icon": "flare", "research": "illumination_rounds", "min_m": 30.0, "max_m": 300.0, "reload_s": 4.0, "ammo": 3,
		"crew": 2, "kill_m": 0.0, "hurt_m": 0.0, "light_m": 40.0, "pull_m": 60.0, "burn_s": 45},
	"howitzer_illum": {"tool": "arty_howitzer_illum", "structure": "howitzer", "base": "howitzer",
		"name": "ARTY_HOWITZER_ILLUM", "icon": "flare", "research": "long_burn_illumination", "min_m": 100.0,
		"max_m": 1100.0, "reload_s": 10.0, "ammo": 8, "crew": 3, "kill_m": 0.0, "hurt_m": 0.0, "light_m": 80.0,
		"pull_m": 110.0, "burn_s": 150},
}
## Gun kind -> its illumination round.
const ARTY_FLARES := {"mortar": "mortar_illum", "howitzer": "howitzer_illum"}
## Click tool -> fire mission kind.
const ARTY_TOOLS := {"arty_mortar": "mortar", "arty_howitzer": "howitzer", "arty_mlrs": "mlrs",
	"arty_mlrs_guided": "mlrs_guided", "arty_mortar_illum": "mortar_illum", "arty_howitzer_illum": "howitzer_illum"}
## Gun structure kind -> fire mission kind.
const ARTY_KINDS := {"mortar_pit": "mortar", "howitzer": "howitzer"}
## Rounds per gun the UI offers (the core clamps 1..12).
const ARTY_ROUNDS := [1, 3, 6]
const ARTY_DEFAULT_ROUNDS := 3


static func is_artillery(kind: String) -> bool:
	return ARTY_KINDS.has(kind)


## The flare button of a gun kind: {disabled, key, args} (key / args = the line beside or under it).
## `crewed` = guns of that kind with a crew.
static func flare_status(world: Node, state: Dictionary, base: String, crewed: int) -> Dictionary:
	var kind: String = ARTY_FLARES[base]
	var a: Dictionary = ARTILLERY[kind]
	var probe := str((world.call("can_fire_mission", kind, -1.0, -1.0, 1) as Dictionary).get("reason", ""))
	if probe == "ERR_NOT_RESEARCHED":
		return {"disabled": true, "key": "CMD_WHY_RESEARCH", "args": {"name": research_name_key(a.research)}}
	var art: Dictionary = state.get("artillery", {}) if state.get("artillery", {}) is Dictionary else {}
	var left := 0.0
	for f in art.get("flares", []):
		if str(f.get("kind", "")) == kind:
			left = maxf(left, float(f.get("t_left", 0.0)))
	var full := int(art.get("flares_out", 0)) >= int(art.get("flares_max", 4))
	var night := bool(state.get("is_night", true))
	var out := {"disabled": probe != "ERR_OFF_MAP" or crewed == 0 or full or not night, "key": "", "args": {}}
	if left > 0.0:
		out.key = "CMD_FLARE_BURNING"
		out.args = {"s": ceili(left)}
	elif not night:
		out.key = "CMD_FLARE_NIGHT"
	elif full:
		out.key = "ERR_FLARES_MAX"
	return out


## i18n key for a can_fire_mission() reason. ERR_OUT_OF_RANGE already means "too far for the drone"
## in the strings, so the artillery wording gets its own key; the other reasons are used as they are.
static func arty_reason(reason: String) -> String:
	return "ERR_ARTY_OUT_OF_RANGE" if reason == "ERR_OUT_OF_RANGE" else reason


## Air wing (contract "Air wing: helipads and attack helicopters"; the live answers come from
## DPWorld.can_request_heli() / can_heli_order() and get_state()["attack_helis"]).
const HELI_RESEARCH := "attack_helicopters"
const HELI_CP := 150
const HELIPAD_MAX := 4
const HELI_ROUNDS := 300
const HELI_ROCKETS := 8
const HELI_ORBIT_M := 45.0
const HELI_GUN_RANGE_M := 70.0
const HELI_GUARD_M := 70.0
const HELI_STATION_S := 120.0
const HELI_REARM_S := 30.0
const HELI_SPEED_MS := 40.0
## Helicopter states -> label key; "busy" states refuse orders (ERR_HELI_BUSY), "air" states fly.
const HELI_STATES := {"none": "HELI_STATE_NONE", "inbound": "HELI_STATE_INBOUND", "parked": "HELI_STATE_PARKED",
	"rearming": "HELI_STATE_REARMING", "outbound": "HELI_STATE_OUTBOUND", "on_station": "HELI_STATE_ON_STATION",
	"returning": "HELI_STATE_RETURNING"}
const HELI_AIR_STATES := ["outbound", "on_station", "returning"]
## Orders: id -> [button key, icon, tooltip key].
const HELI_ORDERS := {
	"attack": ["HELI_ORDER_ATTACK", "attack_heli", "HELI_ORDER_ATTACK_TIP"],
	"guard": ["HELI_ORDER_GUARD", "guard", "HELI_ORDER_GUARD_TIP"],
	"return": ["HELI_ORDER_RETURN", "return", "HELI_ORDER_RETURN_TIP"],
}


## i18n key for a can_request_heli() / can_heli_order() reason. ERR_NO_FUEL already says "no fuel for
## the vehicles" in the strings, so the helicopter gets its own wording; the other reasons are used as they are.
static func heli_reason(reason: String) -> String:
	if reason == "ERR_NO_FUEL":
		return "ERR_HELI_NO_FUEL"
	return reason if reason != "" else "ERR_HELI_REFUSED"


## Air wing: airstrip and Spectre gunship (contract "Air wing: airstrip and Spectre gunship"; the
## live answers come from DPWorld.can_request_gunship() / can_gunship_order() and get_state()["gunship"]).
const AIRSTRIP_RESEARCH := "airfield"
const GUNSHIP_RESEARCH := "gunship"
const AIRSTRIP_MAX := 1
const AIRSTRIP_CREW := 2
const GUNSHIP_CP := 400
const GUNSHIP_ORBIT_M := 140.0
const GUNSHIP_ZONE_M := 110.0
const GUNSHIP_ALT_M := 150.0
const GUNSHIP_STATION_S := 240.0
const GUNSHIP_REARM_S := 90.0
const GUNSHIP_SPEED_MS := 90.0
const GUNSHIP_FUEL_L := 150
## The three guns in panel order: id -> {name key, short calibre key, ammo per sortie, what it hunts}.
const GUNSHIP_GUNS := {
	"g25": {"name": "GUN_G25", "short": "GUN_G25_SHORT", "max": 1800, "rule": "GUN_G25_RULE"},
	"g40": {"name": "GUN_G40", "short": "GUN_G40_SHORT", "max": 120, "rule": "GUN_G40_RULE"},
	"h105": {"name": "GUN_H105", "short": "GUN_H105_SHORT", "max": 30, "rule": "GUN_H105_RULE"},
}
## Gunship states -> label key (same state machine as the attack helicopter, own words for the strip).
const GUNSHIP_STATES := {"none": "GUNSHIP_STATE_NONE", "inbound": "GUNSHIP_STATE_INBOUND",
	"parked": "GUNSHIP_STATE_PARKED", "rearming": "GUNSHIP_STATE_REARMING", "outbound": "GUNSHIP_STATE_OUTBOUND",
	"on_station": "GUNSHIP_STATE_ON_STATION", "returning": "GUNSHIP_STATE_RETURNING"}


## i18n key for a can_request_gunship() / can_gunship_order() reason. Reasons whose shared wording is
## about helicopters, guns or vehicles get gunship words; unknown ones fall back to a general refusal.
static func gunship_reason(reason: String) -> String:
	match reason:
		"":
			return "ERR_GUNSHIP_REFUSED"
		"ERR_NO_FUEL":
			return "ERR_GUNSHIP_NO_FUEL"
		"ERR_NO_CREW":
			return "ERR_GUNSHIP_NO_CREW"
		"ERR_HELI_BUSY":
			return "ERR_GUNSHIP_BUSY"
		"ERR_PAD_TAKEN":
			return "ERR_STRIP_TAKEN"
	if TranslationServer.translate(reason) == reason:
		return "ERR_GUNSHIP_REFUSED"
	return reason


## Jet strikes (research jet_strikes -> fuel_air_bomb; contract values for the aiming rings).
## kind -> research node, bombs in the stick, spacing (m), kill radius, damage radius, no-go round the base.
const JET_STRIKES := {
	"heavy_bomb_run": {"research": "jet_strikes", "n": 4, "spacing": 14.0, "kill": 16.0, "hurt": 30.0, "min_base": 120.0},
	"fuel_air_bomb": {"research": "fuel_air_bomb", "n": 1, "spacing": 0.0, "kill": 28.0, "hurt": 50.0, "min_base": 160.0},
}
const JET_SPEED_MS := 220.0
const JET_COOLDOWN_S := 180.0
## Shared air support reasons worded for the jet (the core uses one code for both flights).
const JET_REASONS := {
	"heavy_bomb_run": {"ERR_FLIGHT_BUSY": "ERR_JET_BUSY", "ERR_TOO_CLOSE_TO_BASE": "ERR_HBOMB_TOO_CLOSE",
		"ERR_AIR_REFUSED": "ERR_JET_REFUSED"},
	"fuel_air_bomb": {"ERR_FLIGHT_BUSY": "ERR_JET_BUSY", "ERR_TOO_CLOSE_TO_BASE": "ERR_FAE_TOO_CLOSE",
		"ERR_AIR_REFUSED": "ERR_JET_REFUSED"},
}


## The reason key the UI shows for an air support answer (jet kinds reword the shared codes).
static func air_reason(kind: String, reason: String) -> String:
	return JET_REASONS.get(kind, {}).get(reason, reason)
## Drone states (get_drones().state) -> label key.
const DRONE_STATES := {"docked": "DRONE_DOCKED", "charging": "DRONE_CHARGING", "outbound": "DRONE_OUTBOUND",
	"on_station": "DRONE_ON_STATION", "returning": "DRONE_RETURNING"}

## Step 3f vehicles (requisitioned from High Command, delivered by road convoy):
## id -> [name key, icon, CP cost, crew (beds), bay class, research node, armour, weapon key].
## Live cost and availability come from DPWorld.get_requisitions().
const VEHICLES := {
	"patrol_4x4": ["VEH_PATROL_4X4", "patrol_4x4", 90, 2, "M", "motor_pool", 0.2, "VEH_WEAPON_HMG"],
	"mrap": ["VEH_MRAP", "mrap", 160, 3, "M", "motor_pool", 0.5, "VEH_WEAPON_RWS"],
	"apc": ["VEH_APC", "apc", 220, 3, "M", "motor_pool", 0.6, "VEH_WEAPON_30MM"],
	"mbt": ["VEH_MBT", "mbt", 400, 4, "L", "heavy_armour", 0.9, "VEH_WEAPON_120MM"],
	"mlrs": ["VEH_MLRS", "mlrs", 350, 3, "L", "mlrs", 0.3, "VEH_WEAPON_ROCKETS"],
	"fuel_tanker": ["VEH_FUEL_TANKER", "fuel_tanker", 60, 1, "M", "fuel_runs", 0.0, "VEH_WEAPON_NONE"],
	"outpost_kit": ["VEH_OUTPOST_KIT", "outpost_kit", 100, 5, "M", "outpost_kit", 0.0, "VEH_WEAPON_POST"],
}
## Vehicles that only fit through a vehicle gate (fallback; get_requisitions().gate has the live answer).
const WIDE_VEHICLES := ["apc", "mbt", "mlrs"]
## Off-road speed in m/s (contract), for the rough drive time in the route tip.
const VEHICLE_SPEED := {"patrol_4x4": 7.0, "mrap": 5.0, "apc": 5.0, "mbt": 4.0, "mlrs": 5.0, "fuel_tanker": 5.0, "outpost_kit": 5.0}
## Vehicle buildings: kind -> [bays, bay class, power kW] (contract values).
const VEHICLE_BUILDINGS := {"garage": [2, "M", 1.0], "heavy_hangar": [2, "L", 2.0]}
## Vehicle orders: order -> [label key, icon]. "load"/"unload" are APC only, "fuel_run" is tanker only, "deploy" outpost kit only.
const VEHICLE_ORDERS := {
	"move": ["VORDER_MOVE", "veh_move"],
	"patrol": ["VORDER_PATROL", "patrol"],
	"sortie": ["VORDER_SORTIE", "sortie"],
	"guard": ["VORDER_GUARD", "guard"],
	"return": ["VORDER_RETURN", "return"],
	"load": ["VORDER_LOAD", "load"],
	"unload": ["VORDER_UNLOAD", "unload"],
	"fuel_run": ["VORDER_FUEL_RUN", "petrol_station"],
	"deploy": ["VORDER_DEPLOY", "outpost"],
}
## Vehicle states (get_vehicles().state) -> [label key, colour role].
const VEHICLE_STATES := {"parked": "VSTATE_PARKED", "driving": "VSTATE_DRIVING", "engaging": "VSTATE_ENGAGING",
	"loading": "VSTATE_LOADING", "destroyed": "VSTATE_DESTROYED", "inbound": "VSTATE_INBOUND"}
## Contract numbers the UI shows before the core answers.
const VEHICLE_GUARD_RADIUS_M := 15.0
const VEHICLE_SORTIE_RADIUS_M := 60.0
const VEHICLE_SQUAD_RANGE_M := 60.0
## A right-click this close to a petrol station sends a fuel tanker on a run there.
const STATION_CLICK_M := 14.0
const ROAD_ACCESS_CELLS := 2
const VEHICLE_PICK_PX := 30.0


static func is_vehicle(id: String) -> bool:
	return VEHICLES.has(id)


static func vehicle_icon(kind: String) -> String:
	return VEHICLES[kind][1] if VEHICLES.has(kind) else "patrol_4x4"


## Core name word per kind (game_vehicles.cpp: "Patrol 1", "MRAP 2", "APC 1", "Tank 1"), to find
## the kind of a name that comes without one (vehicle_lost before the first poll).
const VEHICLE_CORE_WORDS := {"Patrol": "patrol_4x4", "MRAP": "mrap", "APC": "apc", "Tank": "mbt", "MLRS": "mlrs", "Tanker": "fuel_tanker", "Outpost": "outpost_kit"}


## Localised vehicle name as a UIKit.trf spec, built from kind + number (never the core's English
## name), so alerts re-translate with the language like the panels (playtest 3f: alerts said
## "APC 1" while the panels said "Pantserwagen 1"). Plain String only for an unknown kind.
static func vehicle_name_spec(v: Dictionary) -> Variant:
	var kind := str(v.get("kind", ""))
	var raw := str(v.get("name", v.get("vehicle_name", "")))
	var parts := raw.split(" ")
	if kind == "" and parts.size() >= 2:
		kind = str(VEHICLE_CORE_WORDS.get(parts[0], ""))
	var num := int(v.get("number", 0))
	if num <= 0 and not parts.is_empty() and parts[-1].is_valid_int():
		num = int(parts[-1])
	if num <= 0:
		num = int(v.get("id", 0))
	var key := "VEH_NAME_" + kind.to_upper()
	if kind == "" or TranslationServer.translate(key) == key:
		return raw
	# A string, not an int: UIKit.trf would pick a _ONE plural key and group digits.
	return [key, {"n": str(num)}]


## Localised vehicle name ("Patrouille 1" in Dutch), same rule as vehicle_name_spec.
static func vehicle_name(v: Dictionary) -> String:
	var spec: Variant = vehicle_name_spec(v)
	if spec is String:
		return spec
	return String(TranslationServer.translate(spec[0])).format(spec[1])


## Ground metres (x, z) for order_vehicle / check_vehicle_order from a world point.
static func ground_xy(p: Vector3) -> Vector2:
	return Vector2(p.x, p.z)


## Researcher skill levels (get_survivors().skill): name key per level.
const SKILLS := ["SKILL_NOVICE", "SKILL_SPECIALIST", "SKILL_EXPERT"]

## Job categories in the order the contract lists them, with name key and icon.
const JOB_CATEGORIES := {
	"defence": ["JOBCAT_DEFENCE", "mg_nest"],
	"water": ["JOBCAT_WATER", "water"],
	"food": ["JOBCAT_FOOD", "food"],
	"research": ["JOBCAT_RESEARCH", "research"],
	"repair": ["JOBCAT_REPAIR", "repair"],
}

## Job title per workplace kind (survivor list).
const JOB_TITLES := {
	"mg_nest": "JOB_GUNNER", "mortar_pit": "JOB_GUN_CREW", "howitzer": "JOB_GUN_CREW", "airstrip": "JOB_GROUND_CREW", "field": "JOB_FIELD_HAND", "farmhouse": "JOB_FARMER",
	"hand_pump": "JOB_WATER_CARRIER", "water_pump": "JOB_PUMP_OPERATOR", "repair": "JOB_BUILDER",
	"research_tent": "JOB_RESEARCHER", "command_post": "JOB_RESEARCHER",
}


static func name_key(kind: String) -> String:
	return KINDS[kind][0] if KINDS.has(kind) else "STRUCT_WALL"


static func icon(kind: String) -> String:
	return KINDS[kind][1] if KINDS.has(kind) else "walls"


static func cost(kind: String) -> int:
	return KINDS[kind][2] if KINDS.has(kind) else 0


static func category_of(kind: String) -> int:
	if kind in VEHICLE_TOOLS:
		return -1
	if kind in MINE_TOOLS:
		kind = "mines"
	if kind in CLEAR_TOOLS:
		kind = "clear_forest"
	if kind in TRENCH_TOOLS:
		kind = "trench"
	for i in CATEGORIES.size():
		if kind in CATEGORIES[i][3]:
			return i
	return -1


static func is_multi(kind: String) -> bool:
	return SIZES.has(kind)


## Footprint size after rotation.
static func size_of(kind: String, rotation: int) -> Vector2i:
	var sz: Vector2i = SIZES.get(kind, Vector2i.ONE)
	if (posmod(rotation, 8) / 2) % 2 == 1:
		sz = Vector2i(sz.y, sz.x)
	return sz


## Anchor (top-left) that puts the footprint's centre under `hover`.
static func anchor_for(kind: String, hover: Vector2i, rotation: int) -> Vector2i:
	var sz := size_of(kind, rotation)
	return hover - Vector2i((sz.x - 1) / 2, (sz.y - 1) / 2)


static func footprint(kind: String, anchor: Vector2i, rotation: int) -> Array:
	var sz := size_of(kind, rotation)
	var out: Array = []
	for y in sz.y:
		for x in sz.x:
			out.append(anchor + Vector2i(x, y))
	return out


static func tier_name_key(tier: int) -> String:
	return WALL_TIERS[clampi(tier, 1, MAX_TIER)][0]


static func tier_hp(tier: int) -> int:
	return WALL_TIERS[clampi(tier, 1, MAX_TIER)][1]


static func tier_cost(tier: int) -> int:
	return WALL_TIERS[clampi(tier, 1, MAX_TIER)][2]


static func tier_color(tier: int) -> Color:
	return WALL_TIERS[clampi(tier, 1, MAX_TIER)][3]


static func research_icon(id: String) -> String:
	return RESEARCH_ICONS.get(id, "research")


static func research_name_key(id: String) -> String:
	return "RESEARCH_" + id.to_upper()


## Localised squad name: get_squads().name is built by the core in English ("Rifle Squad 1"),
## so the UI takes the trailing number and its own name for the kind.
static func squad_name(sq: Dictionary) -> String:
	var kind := str(sq.get("kind", ""))
	var raw := str(sq.get("name", ""))
	var num := str(sq.get("number", ""))
	var parts := raw.split(" ")
	if num == "" and not parts.is_empty() and parts[-1].is_valid_int():
		num = parts[-1]
	var key := "SQUAD_NAME_" + kind.to_upper()
	if TranslationServer.translate(key) == key:
		return raw
	return String(TranslationServer.translate(key)).format({"n": num if num != "" else str(sq.get("id", ""))})


## Compass sector (0 = north, clockwise, 8 sectors) of a world point seen from `origin`.
## North is -Z (placement rotation 0, docs/ARCHITECTURE.md "Contract changes").
static func compass(origin: Vector3, p: Vector3) -> int:
	var d := p - origin
	if Vector2(d.x, d.z).length() < 0.5:
		return 0
	var a := atan2(d.x, -d.z)  # 0 = north, +90° = east
	return posmod(roundi(a / (PI / 4.0)), 8)


const COMPASS := ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]


## Contact / drone points are metres on the ground plane: x = world x, y = world z.
static func point_to_world(x: float, y: float) -> Vector3:
	return Vector3(x, 0.0, y)
