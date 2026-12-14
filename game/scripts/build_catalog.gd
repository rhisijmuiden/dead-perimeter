class_name BuildCatalog
## What the build bar offers: categories, their tools in hotkey order (1-5), and per-kind
## metadata the UI needs before DPWorld answers (fallback cost, footprint, icon, i18n keys).
## Live costs and validity always come from DPWorld.can_place(); numbers here are the
## step 3a/3b/3c contract values (docs/ARCHITECTURE.md) and only fill the tiles.

const CATEGORIES := [
	# [id, name key, icon, tools in slot order]
	["defence", "CAT_DEFENCE", "shield", ["wall", "gate", "mg_nest", "upgrade", "ciws"]],
	["power", "CAT_POWER", "power", ["generator", "pole", "windmill", "battery"]],
	["food", "CAT_FOOD_WATER", "food", ["field", "farmhouse", "hand_pump", "water_pump", "water_tower"]],
	["base", "CAT_BASE", "house", ["tent", "warehouse", "research_tent", "barracks"]],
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
	"ciws": ["STRUCT_CIWS", "ciws", 250],
	# Not a structure: the wall upgrade tool (drag along a wall, step 3b).
	"upgrade": ["TOOL_UPGRADE", "upgrade", 0],
	"command_post": ["STRUCT_COMMAND_POST", "flag", 0],
	# Not a build-bar kind: the command post upgrade (step 3c), placed from the post's selection.
	"hq_bunker": ["STRUCT_HQ_BUNKER", "bunker", 300],
	# Not build-bar kinds: squad order tools (step 3d), started from the command panel.
	"man_wall": ["TOOL_MAN_WALL", "man_wall", 0],
	"guard": ["TOOL_GUARD", "guard", 0],
}

## Step 3c HQ bunker (command post upgrade): footprint, cost and build time (contract values;
## preview_hq() has the live answer).
const HQ_SIZE := Vector2i(4, 4)
const HQ_COST := 300
const HQ_HOURS := 6
## Beds per housing kind (contract: post 4, bunker 8, tent 4, barracks 8).
const HOUSING := {"command_post": 4, "hq_bunker": 8, "tent": 4, "barracks": 8}
## Whole-wall upgrade discount (contract: ceil(0.9 x sum)).
const LOOP_DISCOUNT := 0.10

## Unrotated footprint (w x h) of multi-cell kinds. Rotation quarter = rotation / 2;
## odd quarters swap w and h. The anchor cell is the top-left of the rotated footprint.
const SIZES := {
	"field": Vector2i(3, 3), "farmhouse": Vector2i(2, 2), "warehouse": Vector2i(3, 2),
	"water_tower": Vector2i(2, 2), "tent": Vector2i(2, 2), "research_tent": Vector2i(2, 2),
	"barracks": Vector2i(3, 2),
}

## Tools that drag a line over the grid instead of placing one structure.
const LINE_TOOLS := ["wall", "upgrade"]
## Squad order tools (step 3d): not build tools, they order the selected squad.
const SQUAD_TOOLS := ["man_wall", "guard"]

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
]

## Icon per research node (the tree itself comes from DPWorld.get_research_tree()).
const RESEARCH_ICONS := {
	"wall_t2": "walls", "wall_t3": "walls", "wall_t4": "walls", "wall_t5": "walls", "wall_t6": "walls",
	"wall_t7": "walls", "reinforced_gates": "gate", "mg_drill": "mg_nest", "searchlight_optics": "searchlight",
	"fast_traverse": "rotate", "groundwater_pumps": "water_pump", "battery_banks": "battery",
	"irrigation": "field", "large_storage": "warehouse",
	"hq_bunker": "bunker", "barracks": "barracks", "self_sufficiency": "farmhouse",
	"sniper_training": "sniper", "auto_turret": "auto_turret", "ciws": "ciws",
}

## Step 3d requisitions (High Command, paid in CP): id -> [name key, icon, CP cost, soldiers,
## research node]. Live cost and availability come from DPWorld.get_requisitions().
const REQUISITIONS := {
	"rifle_squad": ["REQ_RIFLE_SQUAD", "squad", 40, 4, ""],
	"sniper_team": ["REQ_SNIPER_TEAM", "sniper", 60, 2, "sniper_training"],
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
const TURRET_UPGRADE_COST := 60
const TURRET_POWER_KW := 1
## Guard radius in cells (order "guard").
const GUARD_RADIUS := 4
## CIWS facts for the tile and selection (contract values).
const CIWS_RANGE_M := 60.0
const CIWS_POWER_KW := 8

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
	"mg_nest": "JOB_GUNNER", "field": "JOB_FIELD_HAND", "farmhouse": "JOB_FARMER",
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
