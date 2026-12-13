class_name BuildCatalog
## What the build bar offers: categories, their tools in hotkey order (1-5), and per-kind
## metadata the UI needs before DPWorld answers (fallback cost, footprint, icon, i18n keys).
## Live costs and validity always come from DPWorld.can_place(); numbers here are the
## step 3a contract values (docs/ARCHITECTURE.md) and only fill the tiles.

const CATEGORIES := [
	# [id, name key, icon, tools in slot order]
	["defence", "CAT_DEFENCE", "shield", ["wall", "gate", "mg_nest"]],
	["power", "CAT_POWER", "power", ["generator", "pole", "windmill", "battery"]],
	["food", "CAT_FOOD_WATER", "food", ["field", "farmhouse", "hand_pump", "water_pump", "water_tower"]],
	["base", "CAT_BASE", "house", ["tent", "warehouse"]],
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
	"command_post": ["STRUCT_COMMAND_POST", "flag", 0],
}

## Unrotated footprint (w x h) of multi-cell kinds. Rotation quarter = rotation / 2;
## odd quarters swap w and h. The anchor cell is the top-left of the rotated footprint.
const SIZES := {
	"field": Vector2i(3, 3), "farmhouse": Vector2i(2, 2), "warehouse": Vector2i(3, 2),
	"water_tower": Vector2i(2, 2), "tent": Vector2i(2, 2),
}

## Job categories in the order the contract lists them, with name key and icon.
const JOB_CATEGORIES := {
	"defence": ["JOBCAT_DEFENCE", "mg_nest"],
	"water": ["JOBCAT_WATER", "water"],
	"food": ["JOBCAT_FOOD", "food"],
	"repair": ["JOBCAT_REPAIR", "repair"],
}

## Job title per workplace kind (survivor list).
const JOB_TITLES := {
	"mg_nest": "JOB_GUNNER", "field": "JOB_FIELD_HAND", "farmhouse": "JOB_FARMER",
	"hand_pump": "JOB_WATER_CARRIER", "water_pump": "JOB_PUMP_OPERATOR", "repair": "JOB_BUILDER",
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
