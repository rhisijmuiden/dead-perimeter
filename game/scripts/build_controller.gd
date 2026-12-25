extends Node3D
## Build tools and world overlays: ghost preview, wall drag, placement, demolish,
## selection, MG firing arcs and the power overlay. Talks to DPWorld only through
## the contract in docs/ARCHITECTURE.md.

signal tool_changed(tool: String)
## "Take the gunner seat" on the airstrip panel / Air wing row (ui/gunner_seat.gd listens).
signal gunner_requested(strip: Vector2i)
## Emitted when the open build category changes (index into BuildCatalog.CATEGORIES).
signal category_changed(index: int)
## Emitted every frame a tool is active: {tool, valid, cost, reason, count, rotation}.
signal preview_changed(info: Dictionary)
## Emitted when a structure is selected (cell.x < 0 = nothing selected).
signal selection_changed(cell: Vector2i, info: Dictionary)
## Feedback for the HUD after a click: {ok: bool, key: String, cost: int}.
signal action_result(result: Dictionary)
## Emitted when the wall tier picked for the wall / upgrade tool changes (-1 = best researched).
signal tier_changed(tier: int)
## Step 3d: a squad was selected (-1 = none), from the command panel or by clicking a soldier.
signal squad_selected(id: int)
## Step 3f: a vehicle was selected (-1 = none), from the command panel or by clicking it.
signal vehicle_selected(id: int)

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const POLE_REACH_M := 12.0
const CELL_M := 2.0
## Tools that can go on a wall cell: mouse picking counts wall height, wall tops get highlighted.
const WALL_MOUNT_TOOLS := ["mg_nest", "ciws", "motion_sensor"]
const WALL_MOUNT_HINT_CELLS := 18

var world: Node
var rig: Node3D           # camera_rig.gd
var tool := ""
var category := 0         # open build category (BuildCatalog.CATEGORIES index)
var rotation_step := 0    # 0..7, 45° steps; 0 = north (-Z), clockwise
var power_overlay := false
var selected := Vector2i(-1, -1)
var hud_blocking := false # set by the HUD while a modal is open
## Wall tier for the wall and upgrade tools (step 3b). -1 = best researched tier, so the
## tool follows new research until the player picks a tier on purpose.
var wall_tier := -1
## Cells the HUD wants outlined in the world (e.g. the section an "Upgrade section" button
## would order), with their colour. Cleared by the HUD.
var highlight_cells: Array = []
var highlight_color := Color.WHITE
## Step 3d: the squad the order tools act on (-1 = none) and the last get_squads() answer.
var selected_squad := -1
var squads: Array = []
const SOLDIER_PICK_PX := 22.0
## Step 3e: the drone station the "Send drone" click tool sends from (its anchor cell).
var drone_station := Vector2i(-1, -1)
## Minimap: the map cell under the mouse while it is over the overview map (-1 = not over it).
## It stands in for the ground ray, so previews, tips and point tools work from the map too.
var map_hover := Vector2i(-1, -1)
## Step 3e: a ground point the HUD wants marked (hovered contact): [Vector3 centre, radius m], or [].
var highlight_point: Array = []
## Step 3f: the vehicle the order tools act on (-1 = none) and the last get_vehicles() answer.
var selected_vehicle := -1
var vehicles: Array = []
## Artillery: rounds per gun for the next fire mission, per kind (the 1 / 3 / 6 picker).
var arty_rounds := {"mortar": Catalog.ARTY_DEFAULT_ROUNDS, "howitzer": Catalog.ARTY_DEFAULT_ROUNDS,
		"mlrs_guided": Catalog.ARTY_DEFAULT_ROUNDS}
var _arty_cache := {}         # kind -> {"t": msec, "guns": Array} (arty_guns, refreshed twice a second)
## Artillery: where the last fire mission of each kind was called (Vector3), for the alert's "Show".
var arty_last_target := {}
## Air wing: the helipad (anchor cell) the "Attack area" click tool orders, and where its last attack
## order went (pad -> Vector3), for the sortie alert's "Show".
var heli_pad := Vector2i(-1, -1)
var heli_last_target := {}
## Helipads this session built (origin -> true). The contract lists only pads that have a helicopter
## (get_state()["attack_helis"]); the command panel needs the empty ones too. See helipads().
var known_pads := {}
## Air wing: the airstrip (origin) the "Orbit area" click tool orders, where its last orbit went
## (strip -> Vector3), and the strips this session built (the core lists them in airstrip_cells).
var gunship_strip := Vector2i(-1, -1)
var gunship_last_target := {}
var known_strips := {}
var _patrol_set := false      # the patrol tool has its first point
var _patrol_a := Vector3.ZERO

## Last known gate states (cell -> open). get_cell_info has no "open" key yet; a new gate
## starts closed and toggle_gate() returns the new state.
var gate_open := {}
var _hover := Vector2i(-1, -1)
var _drag_from := Vector2i(-1, -1)
## Wall tool, after a line is built: the next line starts at its end (a polyline), so a wall is
## drawn click by click. Right-click or Esc stops the chain; the tool stays.
var _chain_from := Vector2i(-1, -1)
## Forest clearing: right-drag start with a clearing tool (cancels marked cells), -1 = none.
var _cancel_from := Vector2i(-1, -1)
var _mesh := ImmediateMesh.new()
var _mi := MeshInstance3D.new()
var _mat := StandardMaterial3D.new()
## Unit circles by segment count (_unit_circle).
var _circles := {}
## Air support aiming: the last air_preview answer, for which kind and cell, and when (msec).
const AIR_RECHECK_MS := 200
var _air_pv := {}
var _air_pv_kind := ""
var _air_pv_cell := Vector2i(-1, -1)
var _air_pv_ms := 0


func _ready() -> void:
	_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	_mat.vertex_color_use_as_albedo = true
	_mat.no_depth_test = true
	_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	_mat.render_priority = 10
	_mi.mesh = _mesh
	_mi.material_override = _mat
	_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_mi.name = "Overlay"
	add_child(_mi)


func setup(p_world: Node, p_rig: Node3D) -> void:
	world = p_world
	rig = p_rig


func set_tool(t: String) -> void:
	if t == tool:
		t = ""
	tool = t
	_drag_from = Vector2i(-1, -1)
	_chain_from = Vector2i(-1, -1)
	_cancel_from = Vector2i(-1, -1)
	_patrol_set = false
	if tool != "" and not (tool in Catalog.SQUAD_TOOLS):
		select_squad(-1)
	# Step 3f: vehicle order tools keep the vehicle they order.
	if tool != "" and not (tool in Catalog.VEHICLE_TOOLS):
		select_vehicle(-1)
	# Click tools that pick a point (Send drone, Move aerostat) keep the selection that started them.
	if tool != "" and not (tool in Catalog.POINT_TOOLS):
		select(Vector2i(-1, -1))
	if tool != "":
		var cat := Catalog.category_of(tool)
		if cat >= 0 and cat != category:
			category = cat
			category_changed.emit(category)
		# Footprints turn in 90° steps: keep the rotation on a quarter.
		if Catalog.is_multi(tool) or tool == "vehicle_gate":
			rotation_step = posmod(rotation_step - rotation_step % 2, 8)
	tool_changed.emit(tool)


## Opens a build category. Keeps the tool if it belongs there, otherwise drops it.
func set_category(index: int) -> void:
	index = posmod(index, Catalog.CATEGORIES.size())
	if index != category:
		category = index
		category_changed.emit(category)
	if tool != "" and tool != "demolish" and Catalog.category_of(tool) != category:
		set_tool("")


## Picks the tool in hotkey slot `slot` (1-based) of the open category.
func pick_slot(slot: int) -> void:
	var tools: Array = Catalog.CATEGORIES[category][3]
	if slot >= 1 and slot <= tools.size():
		# The minefield slot stands for all three mine tools: pressing it again drops whichever is on.
		if tools[slot - 1] == "mines" and tool in Catalog.MINE_TOOLS:
			set_tool("")
			return
		if tools[slot - 1] == "clear_forest" and tool in Catalog.CLEAR_TOOLS:
			set_tool("")  # same for the clearing tile: mark or cancel, pressing it again drops it
			return
		if tools[slot - 1] == "trench" and tool in Catalog.TRENCH_TOOLS:
			set_tool("")  # and for the trench tile
			return
		set_tool(tools[slot - 1])


## Step 3d: selects a squad for orders (-1 = none). A squad and a structure are never selected
## together.
func select_squad(id: int) -> void:
	if id >= 0 and selected.x >= 0:
		select(Vector2i(-1, -1))
	if id >= 0 and selected_vehicle >= 0:
		select_vehicle(-1)
	if id < 0 and tool in Catalog.SQUAD_TOOLS:
		tool = ""
		_drag_from = Vector2i(-1, -1)
		tool_changed.emit(tool)
	if id == selected_squad:
		return
	if id < 0:
		preview_changed.emit({"tool": "", "offmap": true})  # drop a quick-order tip
	selected_squad = id
	squad_selected.emit(id)


## Starts a squad order tool ("man_wall", "guard") for squad `id`.
func start_squad_tool(t: String, id: int) -> void:
	select_squad(id)
	if tool == t:
		set_tool("")
		return
	set_tool(t)


func squad(id: int) -> Dictionary:
	for sq in squads:
		if int(sq.get("id", -1)) == id:
			return sq
	return {}


func select(cell: Vector2i) -> void:
	if cell.x >= 0 and selected_squad >= 0:
		select_squad(-1)
	if cell.x >= 0 and selected_vehicle >= 0:
		select_vehicle(-1)
	selected = cell
	var info := {}
	if cell.x >= 0:
		info = world.call("get_cell_info", cell)
		if str(info.get("structure", "")) == "":
			selected = Vector2i(-1, -1)
			info = {}
	selection_changed.emit(selected, info)


func rotate_placement(dir := 1) -> void:
	rotation_step = posmod(rotation_step + dir * (2 if Catalog.is_multi(tool) or tool == "vehicle_gate" else 1), 8)


func _unhandled_input(event: InputEvent) -> void:
	if world == null or hud_blocking:
		return
	for i in range(1, 9):
		if InputMap.has_action("build_slot_%d" % i) and event.is_action_pressed("build_slot_%d" % i):
			pick_slot(i)
			get_viewport().set_input_as_handled()
			return
	if event.is_action_pressed("tool_demolish"):
		set_tool("demolish")
		get_viewport().set_input_as_handled()
		return
	if event.is_action_pressed("build_category_next"):
		set_category(category + (-1 if Input.is_key_pressed(KEY_SHIFT) else 1))
		get_viewport().set_input_as_handled()
		return
	if event.is_action_pressed("place_rotate", true):
		var dir := -1 if Input.is_key_pressed(KEY_SHIFT) else 1
		if tool in Catalog.SQUAD_TOOLS or tool in Catalog.POINT_TOOLS or tool in ["ciws", "motion_sensor"] \
				or tool in Catalog.VEHICLE_TOOLS or tool in Catalog.ROAD_TOOLS:
			pass  # orders, click tools, roads, the CIWS and the sensor have no rotation
		elif tool in Catalog.MINE_TOOLS:
			cycle_mine_tool(dir)  # R: lay → re-arm → clear
		elif tool in Catalog.CLEAR_TOOLS:
			set_tool(Catalog.CLEAR_TOOLS[posmod(Catalog.CLEAR_TOOLS.find(tool) + dir, Catalog.CLEAR_TOOLS.size())])
		elif tool in Catalog.TRENCH_TOOLS:
			set_tool(Catalog.TRENCH_TOOLS[posmod(Catalog.TRENCH_TOOLS.find(tool) + dir, Catalog.TRENCH_TOOLS.size())])
		elif tool in Catalog.LINE_TOOLS:
			cycle_tier(dir)  # walls have no rotation: R picks the tier instead
		elif tool == "" and selected.x >= 0:
			rotate_selected(dir)
		else:
			rotate_placement(dir)
	elif event.is_action_pressed("toggle_power_overlay"):
		power_overlay = not power_overlay
	elif event.is_action_pressed("toggle_gate"):
		var c := _hover if _hover.x >= 0 else selected
		if c.x >= 0 and Catalog.is_gate(str(world.call("get_cell_info", c).get("structure", ""))):
			var open: bool = toggle_gate(c)
			action_result.emit({"ok": true, "key": "TOAST_GATE_OPENED" if open else "TOAST_GATE_CLOSED"})
			if c == selected:
				select(selected)
	elif event.is_action_pressed("build_secondary"):
		# Forest clearing: right-drag takes marked cells off the queue (a plain right-click on
		# unmarked ground still drops the tool, see _on_cancel_released).
		if (tool in Catalog.CLEAR_TOOLS or tool in Catalog.TRENCH_TOOLS) and _hover.x >= 0:
			_cancel_from = _hover
			get_viewport().set_input_as_handled()
			return
		# Right-click with a squad selected = quick order: a wall with a walkway is manned,
		# open ground is guarded (the same orders as the panel buttons, no tool needed).
		if tool == "" and selected_squad >= 0 and _hover.x >= 0:
			quick_order_squad(_hover)
			get_viewport().set_input_as_handled()
			return
		# Step 3f: right-click on the ground with a vehicle selected = Move there.
		if tool == "" and selected_vehicle >= 0 and _hover.x >= 0:
			quick_order_vehicle(_hover_point())
			get_viewport().set_input_as_handled()
			return
		if tool == "wall" and _chain_from.x >= 0:
			_chain_from = Vector2i(-1, -1) # stop the chain, keep the wall tool
			get_viewport().set_input_as_handled()
			return
		if tool != "":
			set_tool("")
		elif selected_squad >= 0:
			select_squad(-1)
		else:
			select(Vector2i(-1, -1))
	elif event.is_action_pressed("build_primary"):
		_on_primary_pressed()
	elif event.is_action_released("build_primary"):
		_on_primary_released()
	elif event.is_action_released("build_secondary") and _cancel_from.x >= 0:
		_on_cancel_released()


## Turns the selected MG nest one 45° step (free; DPWorld.rotate_structure). Returns success.
func rotate_selected(dir := 1) -> bool:
	if selected.x < 0 or not world.has_method("rotate_structure"):
		return false
	var info: Dictionary = world.call("get_cell_info", selected)
	if str(info.get("structure", "")) == "searchlight":
		# Power-grid pass: the lamp sweeps round its facing; R turns that facing 45°.
		var ok_l: bool = world.call("rotate_structure", selected, posmod(int(info.get("rotation", 0)) + dir, 8))
		if ok_l:
			action_result.emit({"ok": true, "key": "TOAST_ROTATED"})
		return ok_l
	if str(info.get("structure", "")) != "mg_nest":
		return false
	var arc: Dictionary = world.call("get_mg_arc", selected)
	if arc.is_empty():
		return false
	# yaw = -index * 45° (Godot rotation.y convention), so index = -yaw / 45°.
	var current := posmod(roundi(-float(arc.get("yaw_center", 0.0)) / (PI / 4.0)), 8)
	var ok: bool = world.call("rotate_structure", selected, posmod(current + dir, 8))
	if ok:
		action_result.emit({"ok": true, "key": "TOAST_ROTATED"})
	return ok


## Best researched wall tier (get_state().best_wall_tier; 1 on a core without tiers).
func best_tier() -> int:
	if world == null:
		return 1
	return clampi(int(world.call("get_state").get("best_wall_tier", 1)), 1, Catalog.MAX_TIER)


## The tier the wall / upgrade tool uses right now.
## Tier of the wall (or gate) on a cell, 0 if there is none.
func _wall_tier_at(c: Vector2i) -> int:
	if c.x < 0:
		return 0
	var info: Dictionary = world.call("get_cell_info", c)
	var what := str(info.get("structure", ""))
	if what == "wall" or Catalog.is_gate(what):
		return int(info.get("tier", 1))
	return 0


## Tier for a new wall line from `start`: a line drawn out of an existing wall continues that
## wall's tier, unless a tier chip was picked by hand (then the chip wins).
func line_tier(start: Vector2i) -> int:
	var t := _wall_tier_at(start)
	if wall_tier >= 1 or t <= 0:
		return effective_tier()
	return mini(t, best_tier())


func effective_tier() -> int:
	var best := best_tier()
	return best if wall_tier < 1 else mini(wall_tier, best)


## Picks a wall tier (-1 = best). Locked tiers are refused.
func set_wall_tier(t: int) -> void:
	var best := best_tier()
	if t > best:
		return
	# Picking the best tier again means "follow research": new tiers get picked up.
	wall_tier = -1 if (t < 1 or t == best) else t
	tier_changed.emit(wall_tier)


## R / Shift+R with the wall or upgrade tool: next / previous researched tier (wraps).
func cycle_tier(dir: int) -> void:
	var best := best_tier()
	var lo := 2 if tool == "upgrade" and best >= 2 else 1  # upgrading to T1 does nothing
	var t := effective_tier() + dir
	if t > best:
		t = lo
	elif t < lo:
		t = best
	set_wall_tier(t)


func toggle_gate(cell: Vector2i) -> bool:
	var open: bool = world.call("toggle_gate", cell)
	gate_open[cell] = open
	return open


func is_gate_open(cell: Vector2i, info: Dictionary) -> bool:
	if info.has("open"):
		# Gate: commanded bool. Vehicle gate: open fraction 0..1 (animated).
		return float(info.open) >= 0.5 if info.open is float else bool(info.open)
	return bool(gate_open.get(cell, false))


## Returns true when Esc was consumed (a tool or selection was cancelled).
func cancel() -> bool:
	if _chain_from.x >= 0:
		_chain_from = Vector2i(-1, -1) # first Esc only stops the wall chain
		return true
	if tool != "":
		set_tool("")
		return true
	if selected_squad >= 0:
		select_squad(-1)
		return true
	if selected_vehicle >= 0:
		select_vehicle(-1)
		return true
	if selected.x >= 0:
		select(Vector2i(-1, -1))
		return true
	return false


func _on_primary_pressed() -> void:
	if tool == "":
		var vid := vehicle_at(get_viewport().get_mouse_position())
		if vid >= 0:
			select_vehicle(vid)
			return
		var sid := soldier_at(get_viewport().get_mouse_position())
		if sid >= 0:
			select_squad(sid)
			return
	if _hover.x < 0:
		return
	match tool:
		"":
			select(_hover)
		"wall":
			_drag_from = _chain_from if _chain_from.x >= 0 else _hover
		"upgrade", "man_wall", "mines", "mines_rearm", "mines_clear", "path", "road", "road_remove", \
				"clear_forest", "clear_forest_cancel", "trench", "trench_cancel":
			_drag_from = _hover
		"veh_move", "veh_patrol", "veh_sortie", "veh_guard", "veh_deploy":
			_vehicle_click()
		"drone_target":
			_send_drone()
		"aerostat_move":
			_move_aerostat()
		"air_lure", "air_bomb", "air_heavy", "air_fae":
			_call_air()
		"arty_mortar", "arty_howitzer", "arty_mlrs", "arty_mlrs_guided", "arty_mortar_illum", "arty_howitzer_illum":
			_call_arty()
		"heli_attack":
			_call_heli()
		"gunship_orbit":
			_call_gunship()
		"guard":
			_order_guard()
		"hq_bunker":
			_place_hq()
		"vehicle_gate":
			_place_vehicle_gate()
		"demolish":
			var info: Dictionary = world.call("get_cell_info", _hover)
			var what := str(info.get("structure", ""))
			if what == "command_post":
				action_result.emit({"ok": false, "key": "ERR_CP_NO_DEMOLISH"})
			elif what == "":
				action_result.emit({"ok": false, "key": "ERR_NOTHING_TO_DEMOLISH"})
			elif world.call("demolish", _hover):
				action_result.emit({"ok": true, "key": "TOAST_DEMOLISHED"})
		_:
			var at := Catalog.anchor_for(tool, _hover, rotation_step)
			var r: Dictionary = world.call("can_place", tool, at, rotation_step)
			if r.get("valid", false) and world.call("place", tool, at, rotation_step):
				action_result.emit({"ok": true, "key": "TOAST_BUILT", "cost": int(r.get("cost", 0))})
				if tool == "helipad":
					known_pads[Vector2i(world.call("get_cell_info", at).get("origin", at))] = true
				elif tool == "airstrip":
					known_strips[Vector2i(world.call("get_cell_info", at).get("origin", at))] = true
			else:
				action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_NOT_BUILDABLE")),
						"requires": str(r.get("requires", ""))})


func _on_primary_released() -> void:
	if tool in Catalog.ROAD_TOOLS and _drag_from.x >= 0:
		_apply_road(_drag_from, _hover if _hover.x >= 0 else _drag_from)
		_drag_from = Vector2i(-1, -1)
		return
	if tool in Catalog.MINE_TOOLS and _drag_from.x >= 0:
		_apply_mines(_drag_from, _hover if _hover.x >= 0 else _drag_from)
		_drag_from = Vector2i(-1, -1)
		return
	if tool in Catalog.CLEAR_TOOLS and _drag_from.x >= 0:
		_apply_clearing(_drag_from, _hover if _hover.x >= 0 else _drag_from, tool == "clear_forest_cancel")
		_drag_from = Vector2i(-1, -1)
		return
	if tool in Catalog.TRENCH_TOOLS and _drag_from.x >= 0:
		_apply_trench(_drag_from, _hover if _hover.x >= 0 else _drag_from, tool == "trench_cancel")
		_drag_from = Vector2i(-1, -1)
		return
	if tool == "man_wall" and _drag_from.x >= 0:
		_order_man_wall(_drag_from, _hover if _hover.x >= 0 else _drag_from)
		_drag_from = Vector2i(-1, -1)
		return
	if not (tool in Catalog.LINE_TOOLS) or _drag_from.x < 0:
		return
	var to := _hover if _hover.x >= 0 else _drag_from
	var tier := effective_tier() if tool == "upgrade" else line_tier(_drag_from)
	if tool == "upgrade":
		var up: Dictionary = world.call("preview_upgrade", _drag_from, to, tier)
		var n: int = world.call("upgrade_walls", _drag_from, to, tier)
		if n > 0:
			action_result.emit({"ok": true, "key": "TOAST_UPGRADE_ORDERED", "cost": int(up.get("cost", 0)),
					"n": n, "tier": int(up.get("tier", tier))})
		else:
			action_result.emit({"ok": false, "key": _wall_reason(up, "ERR_NOTHING_TO_UPGRADE"),
					"requires": "wall_t%d" % tier})
		_drag_from = Vector2i(-1, -1)
		return
	var p: Dictionary = world.call("preview_wall_line", _drag_from, to, tier)
	var built: int = world.call("build_wall_line", _drag_from, to, tier)
	if built > 0:
		action_result.emit({"ok": true, "key": "TOAST_BUILT", "cost": int(p.get("cost", 0))})
		var line := _snap_line(_drag_from, to)
		_chain_from = line.back() if not line.is_empty() else to # keep drawing from the end
	elif _drag_from == to and _chain_from.x >= 0:
		_chain_from = Vector2i(-1, -1) # clicking the chain end again finishes the wall
	else:
		action_result.emit({"ok": false, "key": _wall_reason(p), "requires": "wall_t%d" % tier})
	_drag_from = Vector2i(-1, -1)


# --- Step 3d: squad orders --------------------------------------------------------

## The snapped line from→to split into cells a squad can man (a walkway: tier 4, 6, 7, or a
## wall-mounted MG tower) and cells it cannot, plus the core's reason when the order would fail.
## Uses DPWorld.preview_squad_order; without it (older stub) the man_wall rule is mirrored here.
func man_wall_preview(from: Vector2i, to: Vector2i) -> Dictionary:
	var ok: Array = []
	var bad: Array = []
	if world.has_method("preview_squad_order") and selected_squad >= 0:
		var p: Dictionary = world.call("preview_squad_order", selected_squad, "man_wall", from, to)
		var walk := {}
		for v in p.get("walkway", PackedVector2Array()):
			walk[Vector2i(v)] = true
			ok.append(Vector2i(v))
		for v in p.get("cells", PackedVector2Array()):
			if not walk.has(Vector2i(v)):
				bad.append(Vector2i(v))
		var why := str(p.get("reason", ""))
		if not bool(p.get("valid", false)) and why == "":
			why = "ERR_NO_WALKWAY"
		return {"ok": ok, "bad": bad, "reason": why}
	for c in _snap_line(from, to):
		var info: Dictionary = world.call("get_cell_info", c)
		var k := str(info.get("structure", ""))
		if (k == "wall" and bool(info.get("walkway", false))) or (k == "mg_nest" and bool(info.get("on_wall", false))):
			ok.append(c)
		else:
			bad.append(c)
	return {"ok": ok, "bad": bad, "reason": "" if not ok.is_empty() else "ERR_NO_WALKWAY"}


func _order_man_wall(from: Vector2i, to: Vector2i) -> void:
	var p := man_wall_preview(from, to)
	var sq := squad(selected_squad)
	if p.reason != "":
		action_result.emit({"ok": false, "key": p.reason})
		return
	if world.call("order_squad", selected_squad, "man_wall", from, to):
		action_result.emit({"ok": true, "key": "TOAST_ORDER_MAN_WALL", "n": p.ok.size(), "squad": sq})
		set_tool("")
	else:
		action_result.emit({"ok": false, "key": "ERR_NO_WALKWAY"})


## Why a guard order at `cell` would fail ("" when it is fine). The core answers through
## preview_squad_order (ERR_NO_GROUND: no walkable cell within 4); the older stub rule is
## "open ground only".
func guard_reason(cell: Vector2i) -> String:
	if cell.x < 0:
		return "ERR_OFF_MAP"
	if world.has_method("preview_squad_order") and selected_squad >= 0:
		var p: Dictionary = world.call("preview_squad_order", selected_squad, "guard", cell, cell)
		if bool(p.get("valid", false)):
			return ""
		return str(p.get("reason", "ERR_NO_GROUND"))
	var info: Dictionary = world.call("get_cell_info", cell)
	var open := bool(info.get("buildable", false)) and str(info.get("structure", "")) == ""
	return "" if open else "ERR_GUARD_OPEN_GROUND"


func _order_guard() -> void:
	var sq := squad(selected_squad)
	var why := guard_reason(_hover)
	if why != "":
		action_result.emit({"ok": false, "key": why})
		return
	if world.call("order_squad", selected_squad, "guard", _hover, _hover):
		action_result.emit({"ok": true, "key": "TOAST_ORDER_GUARD", "squad": sq})
		set_tool("")
	else:
		action_result.emit({"ok": false, "key": "ERR_NO_GROUND"})


## Minimap left-click at `cell`: runs a point tool there (send drone, move aerostat, air
## support, guard, vehicle orders). False when no such tool is on (the map then moves the camera).
func minimap_primary(cell: Vector2i) -> bool:
	if hud_blocking or not (tool in Catalog.POINT_TOOLS or tool == "guard" or tool in Catalog.VEHICLE_TOOLS):
		return false
	_hover = cell
	_on_primary_pressed()
	return true


## Minimap right-click at `cell`: orders the selected unit there. A squad gets the quick order
## (man the wall / guard), a vehicle drives there, a selected drone station sends its drone.
## False when nothing selected can go there (the map then moves the camera).
func minimap_secondary(cell: Vector2i) -> bool:
	if hud_blocking or tool != "":
		return false
	_hover = cell
	if selected_squad >= 0:
		quick_order_squad(cell)
		return true
	if selected_vehicle >= 0:
		quick_order_vehicle(_hover_point())
		return true
	if selected.x >= 0 and str(world.call("get_cell_info", selected).get("structure", "")) == "drone_station":
		drone_station = world.call("get_cell_info", selected).get("origin", selected)
		_send_drone()
		return true
	return false


## Right-click quick order for the selected squad at `cell`: [from, to] of the wall stretch it
## would man (QUICK_WALL_RUN cells around the click), or [] for "guard here".
func quick_wall_run(cell: Vector2i) -> Array:
	if cell.x < 0 or not world.has_method("wall_run_at"):
		return []
	var run: Array = world.call("wall_run_at", cell, Catalog.QUICK_WALL_RUN)
	return run if run.size() == 2 else []


## Right-click with a squad selected: man the wall under the cursor, or guard that spot.
func quick_order_squad(cell: Vector2i) -> void:
	var run := quick_wall_run(cell)
	if run.size() == 2:
		_order_man_wall(run[0], run[1])
	else:
		_order_guard()


## Hover feedback for the quick order: the wall stretch (Sodium) or the guard ring, plus the
## cursor tip that says what a right-click will do.
func _draw_quick_order() -> void:
	if _hover.x < 0:
		preview_changed.emit({"tool": "", "offmap": true})
		return
	var sq := squad(selected_squad)
	var run := quick_wall_run(_hover)
	if run.size() == 2:
		var p := man_wall_preview(run[0], run[1])
		_cells_fill(p.ok, Color(T.ACCENT, 0.40), true, true)
		_walkway_ticks(p.ok)
		preview_changed.emit({"tool": "man_wall", "quick": true, "valid": p.reason == "", "cost": 0,
				"count": p.ok.size(), "bad": 0, "reason": p.reason, "squad": sq})
		return
	var why := guard_reason(_hover)
	var w: Vector3 = world.call("cell_to_world", _hover)
	_ring(w, Catalog.GUARD_RADIUS * CELL_M, _tint(why == "", 0.6))
	preview_changed.emit({"tool": "guard", "quick": true, "valid": why == "", "cost": 0, "count": 1,
			"reason": why, "squad": sq})


## Squad id of the soldier under the screen point (nearest within SOLDIER_PICK_PX), or -1.
## Needs a `pos` per soldier in get_squads() (see the 3d contract gaps); without it soldiers
## cannot be clicked and the panel is the only way to pick a squad.
func soldier_at(screen: Vector2) -> int:
	var cam := get_viewport().get_camera_3d()
	if cam == null:
		return -1
	var best := -1
	var best_d := SOLDIER_PICK_PX
	for sq in squads:
		for so in sq.get("soldiers", []):
			if not (so is Dictionary) or not so.has("pos"):
				continue
			var p: Vector3 = so.pos
			if cam.is_position_behind(p):
				continue
			var d := cam.unproject_position(p + Vector3(0, 0.9, 0)).distance_to(screen)
			if d < best_d:
				best_d = d
				best = int(sq.get("id", -1))
	return best


## Step 3c: the HQ bunker footprint (4×4) must contain the 2×2 command post, so the ghost
## snaps to the nearest of the 9 anchors that do: the hovered cell centres the footprint,
## clamped so the post stays inside.
# --- Step 3f playtest: wide vehicle gate ------------------------------------------------

## Axis of a vehicle gate centred on `anchor`: the way the wall runs there (wall-ish cells on
## both sides along x or z), else the placement rotation (R turns it: N/S facing = along x).
func vehicle_gate_axis(anchor: Vector2i) -> String:
	var n := {"x": 0, "z": 0}
	for d in [Vector2i(1, 0), Vector2i(-1, 0), Vector2i(0, 1), Vector2i(0, -1)]:
		var what := str(world.call("get_cell_info", anchor + d).get("structure", ""))
		if what == "wall" or Catalog.is_gate(what):
			n["x" if d.y == 0 else "z"] += 1
	if n.x != n.z:
		return "x" if n.x > n.z else "z"
	return "x" if (posmod(rotation_step, 8) / 2) % 2 == 0 else "z"


## Placement preview of the vehicle gate under the cursor (anchor = middle cell): its cells,
## axis, the rotation that faces out of the base (for the ghost's chevron) and the core's verdict.
## A core without the kind (DevPiet merges it separately) answers ERR_UNKNOWN_KIND / not valid.
func vehicle_gate_preview(anchor: Vector2i) -> Dictionary:
	var axis := vehicle_gate_axis(anchor)
	var rot := 0 if axis == "x" else 2
	var r: Dictionary = world.call("can_place", "vehicle_gate", anchor, rot)
	if str(r.get("axis", "")) in ["x", "z"]:
		axis = str(r.axis)
	var cells := _result_cells(r, Catalog.vehicle_gate_cells(anchor, axis))
	var cp: Vector2i = world.call("get_command_post_cell")
	var out_rot := 0
	if axis == "x":
		out_rot = 0 if cp.y >= anchor.y else 4  # base to the south: the outside is north
	else:
		out_rot = 6 if cp.x >= anchor.x else 2
	var reason := str(r.get("reason", ""))
	if not bool(r.get("valid", false)) and reason == "":
		reason = "ERR_NOT_BUILDABLE"
	return {"cells": cells, "axis": axis, "rot": rot, "out_rot": out_rot, "valid": bool(r.get("valid", false)),
		"cost": int(r.get("cost", Catalog.cost("vehicle_gate"))), "reason": reason, "requires": str(r.get("requires", ""))}


func _place_vehicle_gate() -> void:
	var gp := vehicle_gate_preview(_hover)
	if gp.valid and world.call("place", "vehicle_gate", _hover, gp.rot):
		action_result.emit({"ok": true, "key": "TOAST_BUILT", "cost": gp.cost})
	else:
		action_result.emit({"ok": false, "key": gp.reason, "requires": gp.requires})


func hq_anchor_for(hover: Vector2i) -> Vector2i:
	var cp: Vector2i = world.call("get_command_post_cell") if world.has_method("get_command_post_cell") else hover
	var want := hover - Vector2i((Catalog.HQ_SIZE.x - 1) / 2, (Catalog.HQ_SIZE.y - 1) / 2)
	var lo := cp + Vector2i(2, 2) - Catalog.HQ_SIZE
	return Vector2i(clampi(want.x, lo.x, cp.x), clampi(want.y, lo.y, cp.y))


func _place_hq() -> void:
	var at := hq_anchor_for(_hover)
	var r: Dictionary = world.call("preview_hq", at)
	if r.get("valid", false) and world.call("upgrade_hq", at):
		action_result.emit({"ok": true, "key": "TOAST_HQ_ORDERED", "cost": int(r.get("cost", 0))})
		var cp: Vector2i = world.call("get_command_post_cell")
		set_tool("")
		select(cp)
	else:
		action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_FOOTPRINT_BLOCKED")),
				"requires": str(r.get("requires", "hq_bunker"))})


## Orders the upgrade of the connected same-tier wall run through `cell` to the tool tier
## (or the best researched tier). Returns cells ordered.
func upgrade_section(cell: Vector2i, tier := -1) -> int:
	if not world.has_method("upgrade_section"):
		return 0
	var n: int = world.call("upgrade_section", cell, tier)
	if n > 0:
		action_result.emit({"ok": true, "key": "TOAST_UPGRADE_ORDERED", "n": n, "tier": tier})
	else:
		action_result.emit({"ok": false, "key": "ERR_NOTHING_TO_UPGRADE"})
	return n


func _wall_reason(p: Dictionary, fallback := "ERR_NOT_BUILDABLE") -> String:
	if str(p.get("reason", "")) != "":
		return str(p.reason)
	var state: Dictionary = world.call("get_state")
	if int(p.get("cost", 0)) > int(state.get("materials", 0)):
		return "ERR_NO_MATERIALS"
	return fallback


# --- Per-frame preview and overlay ---------------------------------------------

func _process(_delta: float) -> void:
	if world == null or rig == null:
		return
	_hover = Vector2i(-1, -1)
	var vp := get_viewport()
	if map_hover.x >= 0 and not hud_blocking:
		_hover = map_hover
	elif not hud_blocking and vp.gui_get_hovered_control() == null:
		var p = rig.ground_point(vp.get_mouse_position())
		if p != null:
			_hover = world.call("world_to_cell", p)
			if tool in WALL_MOUNT_TOOLS and world.has_method("pick_wall_cell"):
				# Playtest: the ground point lies behind a tall wall's top on screen, so pointing at
				# the wall picked the cell behind it. Pick the wall the ray really hits (or the wall
				# right beside the ground hit) instead; no wall there keeps the ground cell.
				var cam := vp.get_camera_3d()
				var mp := vp.get_mouse_position()
				var wc: Vector2i = world.call("pick_wall_cell", cam.project_ray_origin(mp), cam.project_ray_normal(mp), p)
				if wc.x >= 0:
					_hover = wc
	squads = world.call("get_squads") if world.has_method("get_squads") else []
	if selected_squad >= 0 and squad(selected_squad).is_empty():
		select_squad(-1)  # the squad is gone (all soldiers lost)
	vehicles = world.call("get_vehicles") if world.has_method("get_vehicles") else []
	if selected_vehicle >= 0:
		var sv := vehicle(selected_vehicle)
		if sv.is_empty() or str(sv.get("state", "")) == "destroyed":
			select_vehicle(-1)  # destroyed or gone
	_mesh.clear_surfaces()
	if selected_squad >= 0:
		_draw_squad(squad(selected_squad))
	if selected_vehicle >= 0:
		_draw_vehicle_selection(vehicle(selected_vehicle))
	if not highlight_cells.is_empty():
		_cells_fill(highlight_cells, Color(highlight_color, 0.42))
	if highlight_point.size() == 2:
		var hp: Vector3 = highlight_point[0]
		_disc(hp, float(highlight_point[1]), Color(T.ACCENT, 0.14))
		_band_ring(hp, float(highlight_point[1]), Color(T.ACCENT, 0.95), 0.35, 48)
	_draw_preview()
	if power_overlay or category == 1 or Catalog.category_of(tool) == 1:
		_draw_power()
	if selected.x >= 0:
		_draw_selection()


func _draw_preview() -> void:
	if tool == "":
		var hv := vehicle_at(get_viewport().get_mouse_position()) if not vehicles.is_empty() and not hud_blocking \
				and get_viewport().gui_get_hovered_control() == null else -1
		if hv >= 0:
			if hv != selected_vehicle:
				_vehicle_ring(vehicle(hv), Color(T.TEXT, 0.8))
			return
		var hs := soldier_at(get_viewport().get_mouse_position()) if not squads.is_empty() and not hud_blocking \
				and get_viewport().gui_get_hovered_control() == null else -1
		if hs >= 0:
			_draw_soldiers(squad(hs), Color(T.TEXT, 0.8))
			if selected_squad >= 0:
				preview_changed.emit({"tool": "", "offmap": true})
			return
		if selected_squad >= 0:
			_draw_quick_order()
			return
		if _hover.x >= 0:
			var info: Dictionary = world.call("get_cell_info", _hover)
			if str(info.get("structure", "")) != "":
				_cells_outline(_result_cells(info, [_hover]), Color(T.TEXT, 0.55))
		return
	if _hover.x < 0 and _drag_from.x < 0:
		preview_changed.emit({"tool": tool, "valid": false, "cost": 0, "reason": "", "count": 0, "offmap": true})
		return
	var info := {"tool": tool, "rotation": rotation_step}
	match tool:
		"man_wall":
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var p := man_wall_preview(from, to)
			# Walkway cells in Sodium (where the squad will stand), the rest of the line in Flare.
			_cells_fill(p.bad, Color(T.DANGER, 0.45))
			_cells_fill(p.ok, Color(T.ACCENT, 0.55), true, true)
			_walkway_ticks(p.ok)
			var valid: bool = p.reason == ""
			info.merge({"valid": valid, "cost": 0, "count": p.ok.size(), "bad": p.bad.size(),
					"reason": p.reason, "squad": squad(selected_squad)})
		"guard":
			var why := guard_reason(_hover)
			var valid := why == ""
			var w: Vector3 = world.call("cell_to_world", _hover)
			_cells_fill([_hover], _tint(valid, 0.5))
			_ring(w, Catalog.GUARD_RADIUS * CELL_M, _tint(valid, 0.9))
			_disc(w, Catalog.GUARD_RADIUS * CELL_M, _tint(valid, 0.10))
			info.merge({"valid": valid, "cost": 0, "count": 1, "reason": why,
					"squad": squad(selected_squad)})
		"wall":
			var start := _drag_from if _drag_from.x >= 0 else _chain_from
			var from := start if start.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var tier := line_tier(from)
			var p: Dictionary = world.call("preview_wall_line", from, to, tier)
			var cells: Array = []
			for v in p.get("cells", PackedVector2Array()):
				cells.append(Vector2i(v))
			var valid: bool = p.get("valid", false)
			# Valid lines take the tier's material colour, so T1 and T4 read differently.
			_cells_fill(cells, Color(Catalog.tier_color(tier), 0.6) if valid else _tint(false))
			info.merge({"valid": valid, "cost": int(p.get("cost", 0)), "count": cells.size(),
					"reason": "" if valid else _wall_reason(p), "tier": int(p.get("tier", tier)),
					"requires": "wall_t%d" % tier, "extend": _wall_tier_at(from) > 0, "chain": _chain_from.x >= 0})
			if _chain_from.x >= 0:
				_cells_outline([_chain_from], Color(T.ACCENT, 0.95)) # where the next line starts
		"upgrade":
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var tier := effective_tier()
			var p: Dictionary = world.call("preview_upgrade", from, to, tier)
			var cells: Array = []
			for v in p.get("cells", PackedVector2Array()):
				cells.append(Vector2i(v))
			var valid: bool = p.get("valid", false)
			# The drag line itself (faint), then the cells that will actually be upgraded.
			var line := _snap_line(from, to)
			_cells_outline(line, Color(T.TEXT_MUTED, 0.6))
			_cells_fill(cells, Color(Catalog.tier_color(tier), 0.55) if valid else _tint(false))
			_upgrade_chevrons(cells, Catalog.tier_color(tier) if valid else T.DANGER)
			info.merge({"valid": valid, "cost": int(p.get("cost", 0)), "count": cells.size(),
					"reason": "" if valid else _wall_reason(p, "ERR_NOTHING_TO_UPGRADE"),
					"tier": int(p.get("tier", tier)), "requires": "wall_t%d" % tier})
		"mines", "mines_rearm", "mines_clear":
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var p := mine_preview(tool, from, to)
			_draw_mine_fields()
			_draw_mine_preview(tool, p)
			info.merge({"valid": p.valid, "cost": p.cost, "refund": p.refund, "count": p.count,
					"bad": (p.bad as Array).size(), "reason": p.reason, "requires": p.requires, "size": p.size,
					"dragging": _drag_from.x >= 0})
		"clear_forest", "clear_forest_cancel":
			# A right-drag cancels with either tool; a left-drag does what the tool says.
			var cancel := tool == "clear_forest_cancel" or _cancel_from.x >= 0
			var start := _cancel_from if _cancel_from.x >= 0 else _drag_from
			var from := start if start.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var cp := clear_preview(cancel, from, to)
			_draw_clear_marks()
			_draw_clear_preview(cancel, cp)
			info.merge({"valid": cp.valid, "cost": cp.cost, "refund": cp.refund, "count": cp.count, "eta": cp.eta,
					"reason": cp.reason, "size": cp.size, "cancel": cancel, "dragging": start.x >= 0})
		"trench", "trench_cancel":
			# Same as the clearing tools: right-drag cancels with either tool.
			var cancel := tool == "trench_cancel" or _cancel_from.x >= 0
			var start := _cancel_from if _cancel_from.x >= 0 else _drag_from
			var from := start if start.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var tp := trench_preview(cancel, from, to)
			_draw_trench_marks()
			_draw_clear_preview(cancel, tp)
			info.merge({"valid": tp.valid, "cost": tp.cost, "refund": tp.refund, "count": tp.count, "eta": tp.eta,
					"filled": tp.filled, "reason": tp.reason, "size": tp.size, "cancel": cancel, "dragging": start.x >= 0})
		"path", "road", "road_remove":
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var rp := road_preview(tool, from, to)
			_draw_road_preview(tool, rp)
			info.merge({"valid": rp.valid, "cost": rp.cost, "count": rp.count, "bad": (rp.bad as Array).size(),
					"skip": (rp.skip as Array).size(), "reason": rp.reason, "requires": rp.requires,
					"dragging": _drag_from.x >= 0})
		"veh_move", "veh_patrol", "veh_sortie", "veh_guard", "veh_deploy":
			var vp := vehicle_tool_preview()
			_draw_vehicle_tool(vp)
			info.merge(vp)
		"drone_target":
			var dp := drone_target_preview(_hover)
			_draw_drone_target(dp)
			info.merge(dp)
		"aerostat_move":
			var ap := aerostat_preview(_hover)
			_draw_aerostat_target(ap)
			info.merge(ap)
		"air_lure", "air_bomb", "air_heavy", "air_fae":
			var arp := air_preview(tool, _hover)
			_draw_air_target(arp)
			info.merge(arp)
		"arty_mortar", "arty_howitzer", "arty_mlrs", "arty_mlrs_guided", "arty_mortar_illum", "arty_howitzer_illum":
			var atp := arty_preview(tool, _hover)
			_draw_arty_target(atp)
			info.merge(atp)
		"heli_attack":
			var hp := heli_preview(_hover)
			_draw_heli_target(hp)
			info.merge(hp)
		"gunship_orbit":
			var gp := gunship_preview(_hover)
			_draw_gunship_target(gp)
			info.merge(gp)
		"hq_bunker":
			var at := hq_anchor_for(_hover)
			var r: Dictionary = world.call("preview_hq", at)
			var valid: bool = r.get("valid", false)
			var cells := _result_cells(r, _hq_cells(at))
			# Entrance on the south side (contract): the ghost's front tick points south.
			_footprint_ghost(cells, 4, valid)
			# The post it grows from, outlined, so "must cover the post" is visible.
			var cp: Vector2i = world.call("get_command_post_cell")
			_cells_outline([cp, cp + Vector2i(1, 0), cp + Vector2i(0, 1), cp + Vector2i(1, 1)], Color(T.TEXT, 0.9))
			info.merge({"valid": valid, "cost": int(r.get("cost", Catalog.HQ_COST)), "count": 1,
					"reason": str(r.get("reason", "")), "size": Catalog.HQ_SIZE, "requires": str(r.get("requires", ""))})
		"demolish":
			var ci: Dictionary = world.call("get_cell_info", _hover)
			var what := str(ci.get("structure", ""))
			var has := what not in ["", "command_post"]
			_cells_fill([_hover], Color(T.DANGER, 0.35) if has else Color(T.TEXT_MUTED, 0.2))
			var why := "" if has else ("ERR_CP_NO_DEMOLISH" if what == "command_post" else "ERR_NOTHING_TO_DEMOLISH")
			info.merge({"valid": has, "cost": 0, "count": 1, "reason": why,
					"structure": str(ci.get("structure", ""))})
		"vehicle_gate":
			var gp := vehicle_gate_preview(_hover)
			_footprint_ghost(gp.cells, gp.out_rot, gp.valid)
			info.merge({"valid": gp.valid, "cost": gp.cost, "count": 1, "reason": gp.reason,
					"requires": gp.requires, "size": Vector2i(3, 1) if gp.axis == "x" else Vector2i(1, 3)})
		_ when Catalog.is_multi(tool):
			var at := Catalog.anchor_for(tool, _hover, rotation_step)
			var r: Dictionary = world.call("can_place", tool, at, rotation_step)
			var valid: bool = r.get("valid", false)
			var cells := _result_cells(r, Catalog.footprint(tool, at, rotation_step))
			_footprint_ghost(cells, rotation_step, valid)
			if tool in Catalog.VEHICLE_BUILDINGS:
				info.access = _draw_road_access(cells, rotation_step)
			if tool == "airstrip":
				_draw_runway_marks(cells, rotation_step, valid)
			if tool == "radar_tower":
				# Range ring around the footprint centre: what it will sweep.
				var c0: Vector3 = world.call("cell_to_world", cells[0])
				var c1: Vector3 = world.call("cell_to_world", cells[cells.size() - 1])
				var mid := (c0 + c1) * 0.5
				_disc(mid, radar_range(), _tint(valid, 0.06))
				_band_ring(mid, radar_range(), _tint(valid, 0.9), 0.9, 128)
			if Catalog.is_artillery(tool):
				# What the gun will reach: the dead zone inside its minimum range and its maximum range.
				var c0: Vector3 = world.call("cell_to_world", cells[0])
				var c1: Vector3 = world.call("cell_to_world", cells[cells.size() - 1])
				var a: Dictionary = Catalog.ARTILLERY[Catalog.ARTY_KINDS[tool]]
				_draw_arty_rings((c0 + c1) * 0.5, float(a.min_m), float(a.max_m), _tint(valid, 0.9), false)
			info.merge({"valid": valid, "cost": int(r.get("cost", 0)), "count": 1, "reason": str(r.get("reason", "")),
					"size": Catalog.size_of(tool, rotation_step), "requires": str(r.get("requires", ""))})
		_:
			var r: Dictionary = world.call("can_place", tool, _hover, rotation_step)
			var valid: bool = r.get("valid", false)
			info.requires = str(r.get("requires", ""))
			if tool in WALL_MOUNT_TOOLS:
				_draw_wall_mount_hints()
			var top := _wall_top(_hover) if tool in WALL_MOUNT_TOOLS else 0.0
			if top > 0.0:
				_cells_fill_lifted([_hover], _tint(valid, 0.55), top)
			else:
				_cells_fill([_hover], _tint(valid))
			if tool != "ciws" and tool != "motion_sensor":  # 360° / outward on a wall: no rotation to show
				_direction_tick(_hover, rotation_step, _tint(valid, 0.95))
			if tool == "mg_nest":
				_draw_arc(world.call("get_mg_arc_preview", _hover, rotation_step), valid)
			elif tool == "ciws":
				_draw_arc(ciws_arc_preview(_hover), valid)
			elif tool == "searchlight":
				# Where its pool of light lands, straight ahead of its facing (it sweeps ±30° round it).
				var w0: Vector3 = world.call("cell_to_world", _hover)
				var pw := w0 + rotation_dir(rotation_step) * Catalog.SEARCHLIGHT_REACH_M
				_disc(pw, Catalog.SEARCHLIGHT_POOL_M, _tint(valid, 0.16))
				_band_ring(pw, Catalog.SEARCHLIGHT_POOL_M, _tint(valid, 0.95), 0.3)
			elif tool == "motion_sensor":
				# Its 18 m detection disc.
				var w: Vector3 = world.call("cell_to_world", _hover)
				_disc(w, Catalog.SENSOR_RADIUS_M, _tint(valid, 0.16))
				_band_ring(w, Catalog.SENSOR_RADIUS_M, _tint(valid, 0.95), 0.3)
			elif tool in ["pole", "generator", "windmill", "battery", "water_pump"]:
				_ring(world.call("cell_to_world", _hover), POLE_REACH_M, Color(T.ACCENT, 0.7))
			info.merge({"valid": valid, "cost": int(r.get("cost", 0)), "count": 1, "reason": str(r.get("reason", ""))})
	preview_changed.emit(info)


func _draw_selection() -> void:
	var info: Dictionary = world.call("get_cell_info", selected)
	var kind := str(info.get("structure", ""))
	if kind == "":
		select(Vector2i(-1, -1))
		return
	_cells_outline(_result_cells(info, [selected]), T.ACCENT)
	if kind == "mg_nest" or kind == "ciws":
		var arc: Dictionary = world.call("get_mg_arc", selected)
		if arc.is_empty() and kind == "ciws":
			arc = ciws_arc_preview(selected, true)
		_draw_arc(arc, true)
	elif kind == "searchlight":
		var base: Vector3 = world.call("cell_to_world", selected)
		var p: Vector2 = info.get("pool", Vector2(base.x, base.z))
		var pw := Vector3(p.x, base.y, p.y)
		var col := T.ACCENT if bool(info.get("lit", false)) else T.TEXT_MUTED
		_disc(pw, Catalog.SEARCHLIGHT_POOL_M, Color(col, 0.10))
		_band_ring(pw, Catalog.SEARCHLIGHT_POOL_M, Color(col, 0.95), 0.3)
	elif kind == "motion_sensor":
		var w: Vector3 = world.call("cell_to_world", selected)
		var on := bool(info.get("sensor_active", info.get("powered", false)))
		var col := (T.DANGER if int(info.get("sensor_count", 0)) > 0 else T.ACCENT) if on else T.TEXT_MUTED
		_disc(w, Catalog.SENSOR_RADIUS_M, Color(col, 0.10))
		_band_ring(w, Catalog.SENSOR_RADIUS_M, Color(col, 0.95), 0.3)
	elif kind == "radar_tower":
		var mid := footprint_centre(info)
		var r := float(info.get("radar_range_m", radar_range()))
		var on := bool(info.get("powered", false))
		_band_ring(mid, r, Color(T.ACCENT if on else T.TEXT_MUTED, 0.9), 0.9, 128)
		if on and info.has("dish_angle"):
			# Faint sweep line along the dish heading, so "it is turning" reads in the overlay too.
			var d := yaw_dir(float(info.dish_angle))
			_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
			_mesh.surface_set_color(Color(T.ACCENT, 0.5))
			_mesh.surface_add_vertex(mid + Vector3(0, 0.2, 0))
			_mesh.surface_add_vertex(mid + d * r + Vector3(0, 0.2, 0))
			_mesh.surface_end()
	elif kind == "drone_station":
		var dr := drone_for(info.get("origin", selected))
		if not dr.is_empty():
			_draw_drone(dr, footprint_centre(info))
	elif kind == "helipad" and tool != "heli_attack":
		_draw_heli_selection(info)
	elif kind == "airstrip" and tool != "gunship_orbit":
		_draw_gunship_selection(info)
	elif Catalog.is_artillery(kind) and not Catalog.ARTY_TOOLS.has(tool):
		# Its reach, and the current fire mission's target (dashed line + impact ring).
		var a: Dictionary = Catalog.ARTILLERY[Catalog.ARTY_KINDS[kind]]
		var mid := footprint_centre(info)
		var crewed := int(info.get("jobs_filled", 1)) > 0
		_draw_arty_rings(mid, float(info.get("min_m", a.min_m)), float(info.get("max_m", a.max_m)),
				Color(T.ACCENT if crewed else T.TEXT_MUTED, 0.9), false)
		if int(info.get("rounds_left", 0)) > 0 and info.get("target") is Vector2:
			var t: Vector2 = info.target
			var tp := ground_point(t.x, t.y)
			_route_dash(mid, tp, Color(T.DANGER, 0.9), 0.5, 3.0)
			_disc(tp, float(a.hurt_m), Color(T.DANGER, 0.10))
			_band_ring(tp, float(a.kill_m), Color(T.DANGER, 0.95), 0.5, 32)


## CIWS field of fire for the placement preview (step 3d: 360° as a tower, 240° centred
## outward on a tier 6/7 wall, 60 m). The contract has no arc query for the CIWS yet: use the
## core's when it offers one, else work it out here (outward = away from the command post).
func ciws_arc_preview(cell: Vector2i, placed := false) -> Dictionary:
	if world.has_method("get_ciws_arc_preview"):
		return world.call("get_ciws_arc_preview", cell)
	var info: Dictionary = world.call("get_cell_info", cell)
	var on_wall := bool(info.get("on_wall", false)) if placed else str(info.get("structure", "")) == "wall"
	var o: Vector3 = world.call("cell_to_world", cell)
	var cp: Vector2i = world.call("get_command_post_cell") if world.has_method("get_command_post_cell") else cell
	var out := o - (world.call("cell_to_world", cp) as Vector3)
	return {"origin": o + Vector3(0, 3.0, 0), "yaw_center": atan2(-out.x, -out.z),
		"half_arc": deg_to_rad(120.0) if on_wall else PI, "range": Catalog.CIWS_RANGE_M}


## Selected squad in the world: its wall section (man_wall) or guard area, and a ring at
## each soldier, so "where are they and what do they hold" reads without the panel.
func _draw_squad(sq: Dictionary) -> void:
	if sq.is_empty():
		return
	var order := str(sq.get("order", ""))
	var cells: Array = []
	for v in sq.get("order_cells", []):
		cells.append(Vector2i(v))
	if order == "man_wall" and not cells.is_empty():
		_cells_fill(cells, Color(T.ACCENT, 0.30), true, true)
		_walkway_ticks(cells)
	elif order == "guard" and not cells.is_empty():
		var w: Vector3 = world.call("cell_to_world", cells[0])
		_disc(w, Catalog.GUARD_RADIUS * CELL_M, Color(T.ACCENT, 0.10))
		_ring(w, Catalog.GUARD_RADIUS * CELL_M, Color(T.ACCENT, 0.85))
	_draw_soldiers(sq, T.ACCENT)


func _draw_soldiers(sq: Dictionary, col: Color) -> void:
	for so in sq.get("soldiers", []):
		if so is Dictionary and so.has("pos"):
			var p: Vector3 = so.pos
			_ring(p + Vector3(0, 0.05, 0), 0.75, col, 16)
			# HP tick under the ring: Flare when hurt, so a wounded soldier stands out.
			if float(so.get("hp", 100.0)) < 50.0:
				_ring(p + Vector3(0, 0.05, 0), 0.5, T.DANGER, 12)


## Small chevrons along a wall section that point at the walkway: "soldiers stand here".
func _walkway_ticks(cells: Array) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(Color(T.ON_ACCENT, 0.85))
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		w.y += _deck_height(c) + 0.2
		for v in [w + Vector3(0, 0, -0.32), w + Vector3(0.28, 0, 0.16), w + Vector3(-0.28, 0, 0.16)]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


func _disc(centre: Vector3, radius: float, col: Color) -> void:
	var u := _unit_circle(48)
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var c := centre + Vector3(0, 0.13, 0)
	for i in 48:
		_mesh.surface_add_vertex(c)
		_mesh.surface_add_vertex(c + u[i] * radius)
		_mesh.surface_add_vertex(c + u[i + 1] * radius)
	_mesh.surface_end()


## Unit directions round a circle (segments + 1 of them, the last = the first), per segment count,
## worked out once: rings and discs are redrawn every frame while a tool is active.
func _unit_circle(segments: int) -> PackedVector3Array:
	if _circles.has(segments):
		return _circles[segments]
	var u := PackedVector3Array()
	u.resize(segments + 1)
	for i in segments + 1:
		var a := TAU * i / float(segments)
		u[i] = Vector3(cos(a), 0, sin(a))
	_circles[segments] = u
	return u


static func _hq_cells(at: Vector2i) -> Array:
	var out: Array = []
	for y in Catalog.HQ_SIZE.y:
		for x in Catalog.HQ_SIZE.x:
			out.append(at + Vector2i(x, y))
	return out


## Footprint cells from a DPWorld answer (`cells`, if the core sends them) or the fallback.
func _result_cells(r: Dictionary, fallback: Array) -> Array:
	if r.has("origin") and r.has("size"):  # get_cell_info of a (multi-cell) structure
		var o: Vector2i = r.origin
		var sz: Vector2i = r.size
		var out_cells: Array = []
		for y in sz.y:
			for x in sz.x:
				out_cells.append(o + Vector2i(x, y))
		return out_cells
	var raw = r.get("cells", null)
	if raw == null or (raw is Array and raw.is_empty()) or (raw is PackedVector2Array and raw.is_empty()):
		return fallback
	var out: Array = []
	for v in raw:
		out.append(Vector2i(v))
	return out


## Ghost of a multi-cell building: filled cells, a solid outer outline (not per cell) and a
## tick on the front edge so the rotation reads at a glance.
func _footprint_ghost(cells: Array, rot: int, valid: bool) -> void:
	_cells_fill(cells, _tint(valid, 0.45), false)
	var mn := Vector2i(1000000, 1000000)
	var mx := Vector2i(-1000000, -1000000)
	for c in cells:
		mn = Vector2i(mini(mn.x, c.x), mini(mn.y, c.y))
		mx = Vector2i(maxi(mx.x, c.x), maxi(mx.y, c.y))
	var a: Vector3 = world.call("cell_to_world", mn)
	var b: Vector3 = world.call("cell_to_world", mx)
	var y := maxf(a.y, b.y) + 0.16
	var x0 := a.x - CELL_M * 0.5
	var x1 := b.x + CELL_M * 0.5
	var z0 := a.z - CELL_M * 0.5
	var z1 := b.z + CELL_M * 0.5
	var col := _tint(valid, 1.0)
	# Outline as a flat 0.22 m band (a 1 px line disappears on sunlit grass).
	var bw := 0.22
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for r in [Rect2(x0, z0, x1 - x0, bw), Rect2(x0, z1 - bw, x1 - x0, bw),
			Rect2(x0, z0, bw, z1 - z0), Rect2(x1 - bw, z0, bw, z1 - z0)]:
		var p0 := Vector3(r.position.x, y, r.position.y)
		var p1 := Vector3(r.end.x, y, r.position.y)
		var p2 := Vector3(r.end.x, y, r.end.y)
		var p3 := Vector3(r.position.x, y, r.end.y)
		for v in [p0, p1, p2, p0, p2, p3]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()
	# Front tick: a chevron just outside the edge the rotation faces.
	var centre := Vector3((x0 + x1) * 0.5, y, (z0 + z1) * 0.5)
	var dir := rotation_dir(rot - rot % 2)
	var half := Vector3((x1 - x0) * 0.5, 0, (z1 - z0) * 0.5)
	var edge := centre + Vector3(dir.x * half.x, 0, dir.z * half.z)
	var side := Vector3(-dir.z, 0, dir.x)
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	_mesh.surface_add_vertex(edge + dir * 1.1)
	_mesh.surface_add_vertex(edge + dir * 0.25 + side * 0.7)
	_mesh.surface_add_vertex(edge + dir * 0.25 - side * 0.7)
	_mesh.surface_end()


## Same snapping as DPWorld's wall line (straight or 45°), for drawing the drag line.
static func _snap_line(a: Vector2i, b: Vector2i) -> Array:
	var d := b - a
	if absi(d.x) > 2 * absi(d.y):
		d.y = 0
	elif absi(d.y) > 2 * absi(d.x):
		d.x = 0
	else:
		var n := (absi(d.x) + absi(d.y)) / 2 # same 45° snap as the core's line_cells
		d = Vector2i(signi(d.x) * n, signi(d.y) * n)
	var steps := maxi(absi(d.x), absi(d.y))
	var step := Vector2i(signi(d.x), signi(d.y))
	var out: Array = []
	for i in steps + 1:
		out.append(a + step * i)
	return out


## Small up-chevrons on cells that will be upgraded, so the preview reads as "goes up a tier"
## and not as "build a new wall here".
func _upgrade_chevrons(cells: Array, col: Color) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(Color(col.darkened(0.55), 0.95))
	# "Up" on screen = the camera's forward direction flattened onto the ground.
	var cam := get_viewport().get_camera_3d()
	var up := -cam.global_transform.basis.z if cam else Vector3(0, 0, -1)
	up.y = 0.0
	up = up.normalized() if up.length_squared() > 1e-4 else Vector3(0, 0, -1)
	var side := Vector3(-up.z, 0, up.x)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		w.y += 0.2
		var tip := w + up * 0.55
		for v in [tip, w - up * 0.05 + side * 0.55, w + up * 0.2,
				tip, w + up * 0.2, w - up * 0.05 - side * 0.55]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


func _tint(valid: bool, a := 0.38) -> Color:
	return Color(T.ACCENT, a) if valid else Color(T.DANGER, a)


func _y(cell: Vector2i) -> float:
	return (world.call("cell_to_world", cell) as Vector3).y + 0.12


## Height of the walkway (or wall-mounted MG deck) above a wall cell's ground; 0 elsewhere.
func _deck_height(c: Vector2i) -> float:
	return float(world.call("get_cell_info", c).get("deck_height", 0.0))


## Wall top above the cell's ground when the cell is a wall (or wall mount), else 0.
func _wall_top(c: Vector2i) -> float:
	return float(world.call("get_cell_info", c).get("top_height", 0.0))


## Wall-mount tools: mark every wall top nearby where it fits (Sodium) and, for a CIWS, the walls
## that are too low for it (faint Flare), so the player sees where to point instead of searching.
func _draw_wall_mount_hints() -> void:
	if not world.has_method("get_wall_mount_cells") or _hover.x < 0:
		return
	var d: Dictionary = world.call("get_wall_mount_cells", tool, _hover, WALL_MOUNT_HINT_CELLS)
	_tops_fill(d.get("ok", PackedVector3Array()), Color(T.ACCENT, 0.30))
	_tops_fill(d.get("low", PackedVector3Array()), Color(T.DANGER, 0.22))


## Flat squares (a bit smaller than a cell) at given world points, e.g. wall tops.
func _tops_fill(points: PackedVector3Array, col: Color) -> void:
	if points.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var h := CELL_M * 0.34
	for w in points:
		var y := w.y + 0.08
		var a := Vector3(w.x - h, y, w.z - h)
		var b := Vector3(w.x + h, y, w.z - h)
		var cc := Vector3(w.x + h, y, w.z + h)
		var d := Vector3(w.x - h, y, w.z + h)
		for v in [a, b, cc, a, cc, d]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


## One filled + outlined cell drawn `lift` metres above its ground (on a wall top).
func _cells_fill_lifted(cells: Array, col: Color, lift: float) -> void:
	var pts := PackedVector3Array()
	for c in cells:
		pts.append((world.call("cell_to_world", c) as Vector3) + Vector3(0, lift + 0.05, 0))
	var h := CELL_M * 0.5
	_tops_fill(pts, col)
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(Color(col, 0.95))
	for w in pts:
		var y := w.y + 0.1
		var q := [Vector3(w.x - h, y, w.z - h), Vector3(w.x + h, y, w.z - h), Vector3(w.x + h, y, w.z + h), Vector3(w.x - h, y, w.z + h)]
		for i in 4:
			_mesh.surface_add_vertex(q[i])
			_mesh.surface_add_vertex(q[(i + 1) % 4])
	_mesh.surface_end()


## on_deck: draw on the walkway of wall cells (man-wall orders), not on the ground inside the wall.
func _cells_fill(cells: Array, col: Color, outline := true, on_deck := false) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		var y := w.y + 0.12 + (_deck_height(c) if on_deck else 0.0)
		var h := CELL_M * 0.46
		var a := Vector3(w.x - h, y, w.z - h)
		var b := Vector3(w.x + h, y, w.z - h)
		var cc := Vector3(w.x + h, y, w.z + h)
		var d := Vector3(w.x - h, y, w.z + h)
		for v in [a, b, cc, a, cc, d]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()
	if outline:
		_cells_outline(cells, Color(col, 0.95), on_deck)


func _cells_outline(cells: Array, col: Color, on_deck := false) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		var y := w.y + 0.14 + (_deck_height(c) if on_deck else 0.0)
		var h := CELL_M * 0.5
		var pts := [Vector3(w.x - h, y, w.z - h), Vector3(w.x + h, y, w.z - h),
				Vector3(w.x + h, y, w.z + h), Vector3(w.x - h, y, w.z + h)]
		for i in 4:
			_mesh.surface_add_vertex(pts[i])
			_mesh.surface_add_vertex(pts[(i + 1) % 4])
	_mesh.surface_end()


## Direction of a placement rotation index (0..7, 45° steps): 0 = north (-Z), clockwise
## seen from above, 2 = east (+X). See docs/ARCHITECTURE.md "Contract changes".
static func rotation_dir(rot: int) -> Vector3:
	var a := rot * PI / 4.0
	return Vector3(sin(a), 0.0, -cos(a))


## Direction of a DPWorld yaw (Godot rotation.y convention, forward = -Z).
static func yaw_dir(yaw: float) -> Vector3:
	return Vector3(-sin(yaw), 0.0, -cos(yaw))


func _direction_tick(cell: Vector2i, rot: int, col: Color) -> void:
	var w: Vector3 = world.call("cell_to_world", cell)
	var dir := rotation_dir(rot)
	var side := Vector3(-dir.z, 0, dir.x)
	var y := w.y + 0.16
	var tip := w + dir * 1.9
	tip.y = y
	var base := w + dir * 1.1
	base.y = y
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	_mesh.surface_add_vertex(tip)
	_mesh.surface_add_vertex(base + side * 0.5)
	_mesh.surface_add_vertex(base - side * 0.5)
	_mesh.surface_end()


func _draw_arc(arc: Dictionary, valid: bool) -> void:
	if arc.is_empty():
		return
	var o: Vector3 = arc.get("origin", Vector3.ZERO)
	var yaw: float = arc.get("yaw_center", 0.0)
	var half: float = arc.get("half_arc", deg_to_rad(60.0))
	var rng: float = arc.get("range", 40.0)
	var y := o.y - 1.0
	var col := T.ACCENT if valid else T.DANGER
	var steps := 32
	var pts: Array[Vector3] = []
	for i in steps + 1:
		var a := yaw - half + (2.0 * half) * float(i) / steps
		var p := o + yaw_dir(a) * rng
		p.y = y
		pts.append(p)
	var c := Vector3(o.x, y, o.z)
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in steps:
		_mesh.surface_set_color(Color(col, 0.24))
		_mesh.surface_add_vertex(c)
		_mesh.surface_set_color(Color(col, 0.10))
		_mesh.surface_add_vertex(pts[i])
		_mesh.surface_add_vertex(pts[i + 1])
	_mesh.surface_end()
	_mesh.surface_begin(Mesh.PRIMITIVE_LINE_STRIP)
	_mesh.surface_set_color(Color(col, 0.8))
	_mesh.surface_add_vertex(c)
	for p in pts:
		_mesh.surface_add_vertex(p)
	_mesh.surface_add_vertex(c)
	_mesh.surface_end()


func _ring(centre: Vector3, radius: float, col: Color, segments := 48) -> void:
	_mesh.surface_begin(Mesh.PRIMITIVE_LINE_STRIP)
	_mesh.surface_set_color(col)
	for i in segments + 1:
		var a := TAU * i / float(segments)
		_mesh.surface_add_vertex(centre + Vector3(cos(a) * radius, 0.15, sin(a) * radius))
	_mesh.surface_end()


func _draw_power() -> void:
	var links: Array = world.call("get_power_links")
	# Flat ribbons instead of 1 px lines: a wide faint halo plus a solid core, Sodium when the link
	# carries power, muted when it does not. Readable at the default zoom.
	var dist: float = rig.get("_distance") if rig.get("_distance") != null else 75.0
	var w := 0.09 + 0.0012 * dist
	var verts: Array = []
	for pass_i in 2:
		for l in links:
			var on: bool = l.get("powered", false)
			var col: Color = T.ACCENT if on else T.TEXT_MUTED
			var a: Vector3 = l.get("from", Vector3.ZERO)
			var b: Vector3 = l.get("to", Vector3.ZERO)
			var side := (b - a).cross(Vector3.UP)
			if side.length_squared() < 1e-6:
				continue
			side = side.normalized() * (w * 2.2 if pass_i == 0 else w)
			var c := Color(col, 0.22 if pass_i == 0 else (0.95 if on else 0.75))
			for p in [a - side, a + side, b + side, a - side, b + side, b - side]:
				verts.append([c, p])
	if verts.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	for v in verts:
		_mesh.surface_set_color(v[0])
		_mesh.surface_add_vertex(v[1])
	_mesh.surface_end()


# --- Step 3e: detection tools --------------------------------------------------------

## Radar range in metres: the contract's 150 m, 225 m once radar_range is researched.
func radar_range() -> float:
	if world and world.has_method("get_research_tree"):
		for n in world.call("get_research_tree"):
			if str(n.get("id", "")) == "radar_range":
				return Catalog.RADAR_RANGE_RESEARCHED_M if str(n.get("state", "")) == "done" else Catalog.RADAR_RANGE_M
	return Catalog.RADAR_RANGE_M


func footprint_centre(info: Dictionary) -> Vector3:
	var o: Vector2i = info.get("origin", selected)
	var sz: Vector2i = info.get("size", Vector2i.ONE)
	var a: Vector3 = world.call("cell_to_world", o)
	var b: Vector3 = world.call("cell_to_world", o + sz - Vector2i.ONE)
	return (a + b) * 0.5


## R with a mine tool: lay → re-arm → clear (wraps).
func cycle_mine_tool(dir: int) -> void:
	var i := Catalog.MINE_TOOLS.find(tool)
	set_tool(Catalog.MINE_TOOLS[posmod(i + dir, Catalog.MINE_TOOLS.size())])


## The dragged rectangle, clamped to MINE_MAX × MINE_MAX from the first corner.
static func mine_rect(from: Vector2i, to: Vector2i) -> Rect2i:
	var m := Catalog.MINE_MAX - 1
	var d := (to - from).clamp(Vector2i(-m, -m), Vector2i(m, m))
	var b := from + d
	var p := Vector2i(mini(from.x, b.x), mini(from.y, b.y))
	return Rect2i(p, (from - b).abs() + Vector2i.ONE)


## What a mine tool would do on the rectangle from→to. Lay: open buildable ground without a
## structure or mine is `ok` (green), the rest `bad` (red); the core's can_place_mines() has the
## final count, cost and reason. Re-arm: spent cells, 4 materials each. Clear: every mine cell;
## armed ones refund half. The cell rules are mirrored here because the contract has no per-cell
## preview.
func mine_preview(t: String, from: Vector2i, to: Vector2i) -> Dictionary:
	var rect := mine_rect(from, to)
	var ok: Array = []
	var bad: Array = []
	var other: Array = []
	var armed := 0
	for y in range(rect.position.y, rect.end.y):
		for x in range(rect.position.x, rect.end.x):
			var c := Vector2i(x, y)
			var info: Dictionary = world.call("get_cell_info", c)
			var is_mine := str(info.get("kind", "")) == "mine"
			match t:
				"mines":
					# Same cell rule as the core: buildable ground (no structure, no mine), not a bridge.
					if not is_mine and bool(info.get("buildable", false)) and str(info.get("structure", "")) == "" \
							and not bool(info.get("bridge", false)):
						ok.append(c)
					else:
						bad.append(c)
				"mines_rearm":
					if is_mine and not bool(info.get("armed", true)):
						ok.append(c)
					else:
						other.append(c)
				"mines_clear":
					if is_mine:
						ok.append(c)
						if bool(info.get("armed", false)):
							armed += 1
					else:
						other.append(c)
	var out := {"ok": ok, "bad": bad, "other": other, "count": ok.size(), "cost": 0, "refund": 0,
		"reason": "", "requires": "", "valid": not ok.is_empty(), "size": rect.size,
		"from": rect.position, "to": rect.end - Vector2i.ONE}
	var mats := int(world.call("get_state").get("materials", 0))
	match t:
		"mines":
			out.cost = ok.size() * Catalog.MINE_COST
			if world.has_method("can_place_mines"):
				var r: Dictionary = world.call("can_place_mines", out.from, out.to)
				out.valid = bool(r.get("ok", false))
				out.count = int(r.get("count", ok.size()))
				out.cost = int(r.get("cost", out.cost))
				out.reason = str(r.get("reason", ""))
				out.requires = str(r.get("requires", "minefields" if out.reason == "ERR_NOT_RESEARCHED" else ""))
			elif ok.is_empty():
				out.reason = "ERR_NOT_BUILDABLE"
			if out.reason == "" and int(out.cost) > mats:
				out.reason = "ERR_NO_MATERIALS"
		"mines_rearm":
			out.cost = ok.size() * Catalog.MINE_COST
			if world.has_method("can_rearm_mines"):
				# The core has the final word (walkers within 6 m, materials).
				var r: Dictionary = world.call("can_rearm_mines", out.from, out.to)
				out.valid = bool(r.get("ok", false))
				out.count = int(r.get("count", ok.size()))
				out.cost = int(r.get("cost", out.cost))
				out.reason = str(r.get("reason", ""))
			elif ok.is_empty():
				out.reason = "ERR_NO_SPENT_MINES"
			if out.reason == "" and int(out.cost) > mats:
				out.reason = "ERR_NO_MATERIALS"
		"mines_clear":
			out.refund = armed * Catalog.MINE_COST / 2
			if ok.is_empty():
				out.reason = "ERR_NO_MINES"
	if out.reason != "":
		out.valid = false
	return out


# Existing minefields while a mine tool is on (the soil patches in the world are deliberately
# subtle): armed cells get a small Sodium diamond, spent ones a muted cross. Cell lists are cached
# per get_mines_version().
var _mines_seen := -1
var _mines_armed: Array = []
var _mines_spent: Array = []


func _draw_mine_fields() -> void:
	if world == null or not world.has_method("get_mines"):
		return
	var ver: int = world.call("get_mines_version")
	if ver != _mines_seen:
		_mines_seen = ver
		_mines_armed.clear()
		_mines_spent.clear()
		var w: int = (world.call("get_map_size") as Vector2i).x
		for v in world.call("get_mines"):
			var idx: int = v >> 2
			var c := Vector2i(idx % w, idx / w)
			if (v & 3) == 1:
				_mines_armed.append(c)
			else:
				_mines_spent.append(c)
	_mine_dots(_mines_armed, Color(T.ACCENT, 0.85))
	_cross_marks(_mines_spent, Color(T.TEXT_MUTED, 0.8))


## Mine-preview green: Drab lifted so it still reads as green over sunlit grass.
const MINE_OK := Color(0.74, 0.85, 0.47)


func _draw_mine_preview(t: String, p: Dictionary) -> void:
	var dead := str(p.reason) in ["ERR_DEAD_NEARBY", "ERR_NO_MATERIALS", "ERR_NOT_RESEARCHED"]
	match t:
		"mines":
			# Green where a mine goes, red where it cannot (the whole field red when the core refuses it).
			_cells_fill(p.ok, Color(T.DANGER, 0.5) if dead else Color(MINE_OK, 0.62))
			_cells_fill(p.bad, Color(T.DANGER, 0.5))
			if not dead:
				_mine_dots(p.ok, Color(T.ON_ACCENT, 0.75))
		"mines_rearm":
			_cells_outline(p.other, Color(T.TEXT_MUTED, 0.45))
			_cells_fill(p.ok, Color(T.DANGER, 0.5) if dead else Color(MINE_OK, 0.62))
			_mine_dots(p.ok, Color(T.ON_ACCENT, 0.75))
		"mines_clear":
			_cells_outline(p.other, Color(T.TEXT_MUTED, 0.45))
			_cells_fill(p.ok, Color(T.ACCENT, 0.45))
			_cross_marks(p.ok, Color(T.ON_ACCENT, 0.85))
	# Rectangle outline so the drag area reads even over blocked ground.
	_rect_outline(p.from, p.to, Color(T.TEXT, 0.8))


func _rect_outline(a: Vector2i, b: Vector2i, col: Color) -> void:
	var wa: Vector3 = world.call("cell_to_world", a)
	var wb: Vector3 = world.call("cell_to_world", b)
	var y := maxf(wa.y, wb.y) + 0.17
	var h := CELL_M * 0.5
	var pts := [Vector3(wa.x - h, y, wa.z - h), Vector3(wb.x + h, y, wa.z - h), Vector3(wb.x + h, y, wb.z + h),
			Vector3(wa.x - h, y, wb.z + h)]
	_mesh.surface_begin(Mesh.PRIMITIVE_LINE_STRIP)
	_mesh.surface_set_color(col)
	for i in 5:
		_mesh.surface_add_vertex(pts[i % 4])
	_mesh.surface_end()


## A small diamond per cell: "a mine goes here".
func _mine_dots(cells: Array, col: Color) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		w.y += 0.19
		var r := 0.28
		for v in [w + Vector3(0, 0, -r), w + Vector3(r, 0, 0), w + Vector3(0, 0, r),
				w + Vector3(0, 0, -r), w + Vector3(0, 0, r), w + Vector3(-r, 0, 0)]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


func _cross_marks(cells: Array, col: Color) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		w.y += 0.19
		var r := 0.4
		for v in [w + Vector3(-r, 0, -r), w + Vector3(r, 0, r), w + Vector3(r, 0, -r), w + Vector3(-r, 0, r)]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


func _apply_mines(from: Vector2i, to: Vector2i) -> void:
	var p := mine_preview(tool, from, to)
	if not bool(p.valid):
		action_result.emit({"ok": false, "key": str(p.reason) if str(p.reason) != "" else "ERR_NOT_BUILDABLE",
				"requires": str(p.requires), "cost": int(p.cost)})
		return
	var a: Vector2i = p.from
	var b: Vector2i = p.to
	match tool:
		"mines":
			var n: int = world.call("place_mines", a, b) if world.has_method("place_mines") else 0
			if n > 0:
				action_result.emit({"ok": true, "key": "TOAST_MINES_LAID", "n": n, "cost": n * Catalog.MINE_COST})
			else:
				action_result.emit({"ok": false, "key": "ERR_NOT_BUILDABLE"})
		"mines_rearm":
			var n: int = world.call("rearm_mines", a, b) if world.has_method("rearm_mines") else 0
			if n > 0:
				action_result.emit({"ok": true, "key": "TOAST_MINES_REARMED", "n": n, "cost": n * Catalog.MINE_COST})
			else:
				action_result.emit({"ok": false, "key": "ERR_NO_SPENT_MINES"})
		"mines_clear":
			var r: Variant = world.call("clear_mines", a, b) if world.has_method("clear_mines") else null
			var cleared: int = int(r) if r is int else (p.ok as Array).size()
			action_result.emit({"ok": true, "key": "TOAST_MINES_CLEARED", "n": cleared, "cost": int(p.refund)})


# Forest clearing --------------------------------------------------------------------------

## What a clearing tool would do on the rectangle from→to (clamped to CLEAR_MAX like the mine
## tools). Mark: forest cells not yet marked are `ok` (they get felled), marked ones `marked`, the rest
## is skipped for free. Cancel: marked cells are `ok` (refunded). DPWorld.can_mark_clearing() has
## the final count, cost, estimate and reason.
func clear_preview(cancel: bool, from: Vector2i, to: Vector2i) -> Dictionary:
	var rect := mine_rect(from, to)
	var ok: Array = []
	var marked: Array = []
	for y in range(rect.position.y, rect.end.y):
		for x in range(rect.position.x, rect.end.x):
			var c := Vector2i(x, y)
			var info: Dictionary = world.call("get_cell_info", c)
			if bool(info.get("clearing", false)):
				marked.append(c)
			elif not cancel and str(info.get("terrain", "")) == "forest" and str(info.get("kind", "")) != "mine":
				ok.append(c)
	var out := {"ok": ok, "marked": marked, "count": ok.size(), "cost": 0, "refund": 0, "eta": 0.0,
		"reason": "", "valid": false, "size": rect.size, "from": rect.position, "to": rect.end - Vector2i.ONE}
	if cancel:
		out.ok = marked
		out.marked = []
		out.count = marked.size()
		out.refund = marked.size() * Catalog.CLEAR_COST
		out.valid = not marked.is_empty()
		out.reason = "" if out.valid else "ERR_NOTHING_MARKED"
		return out
	out.cost = ok.size() * Catalog.CLEAR_COST
	if world.has_method("can_mark_clearing"):
		var r: Dictionary = world.call("can_mark_clearing", out.from, out.to)
		out.valid = bool(r.get("ok", false))
		out.count = int(r.get("count", ok.size()))
		out.cost = int(r.get("cost", out.cost))
		out.eta = float(r.get("eta", 0.0))
		out.reason = str(r.get("reason", ""))
	else:
		out.valid = not ok.is_empty()
		out.reason = "" if out.valid else "ERR_NO_FOREST"
	return out


# Marked cells while a clearing tool is on (the stakes in the world fade at long range): a small
# Flare square per cell, brighter where a builder is felling. Cached per get_clearing_version().
var _clear_seen := -1
var _clear_queued: Array = []
var _clear_active: Array = []


func _draw_clear_marks() -> void:
	if world == null or not world.has_method("get_clearing"):
		return
	var ver: int = world.call("get_clearing_version")
	if ver != _clear_seen:
		_clear_seen = ver
		_clear_queued.clear()
		_clear_active.clear()
		var w: int = (world.call("get_map_size") as Vector2i).x
		for v in world.call("get_clearing"):
			var idx: int = v >> 2
			var c := Vector2i(idx % w, idx / w)
			if (v & 3) == 2:
				_clear_active.append(c)
			else:
				_clear_queued.append(c)
	_square_dots(_clear_queued, Color(T.DANGER, 0.7), 0.22)
	_square_dots(_clear_active, Color(T.ACCENT, 0.95), 0.32)


func _draw_clear_preview(cancel: bool, p: Dictionary) -> void:
	if cancel:
		_cells_fill(p.ok, Color(T.DANGER, 0.42))
		_cross_marks(p.ok, Color(T.ON_ACCENT, 0.85))
	else:
		var blocked := str(p.reason) in ["ERR_NO_MATERIALS", "ERR_CLEAR_QUEUE_FULL", "ERR_TRENCH_QUEUE_FULL"]
		_cells_fill(p.ok, Color(T.DANGER, 0.45) if blocked else Color(MINE_OK, 0.55))
		_cells_outline(p.marked, Color(T.DANGER, 0.7))
	_rect_outline(p.from, p.to, Color(T.TEXT, 0.8))


## A small square per cell (a survey stake seen from above).
func _square_dots(cells: Array, col: Color, r: float) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		w.y += 0.2
		for v in [w + Vector3(-r, 0, -r), w + Vector3(r, 0, -r), w + Vector3(r, 0, r),
				w + Vector3(-r, 0, -r), w + Vector3(r, 0, r), w + Vector3(-r, 0, r)]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()


func _apply_clearing(from: Vector2i, to: Vector2i, cancel: bool) -> void:
	var p := clear_preview(cancel, from, to)
	if not bool(p.valid):
		action_result.emit({"ok": false, "key": str(p.reason) if str(p.reason) != "" else "ERR_NO_FOREST", "cost": int(p.cost)})
		return
	if cancel:
		var before := int(world.call("get_state").get("materials", 0))
		var n: int = world.call("cancel_clearing", p.from, p.to) if world.has_method("cancel_clearing") else 0
		# What actually came back (a full store caps the refund).
		var back := maxi(0, int(world.call("get_state").get("materials", 0)) - before)
		action_result.emit({"ok": true, "key": "TOAST_CLEARING_CANCELLED", "n": n, "cost": back})
		return
	var m: int = world.call("mark_clearing", p.from, p.to) if world.has_method("mark_clearing") else 0
	if m > 0:
		action_result.emit({"ok": true, "key": "TOAST_CLEARING_ORDERED", "n": m, "cost": m * Catalog.CLEAR_COST})
	else:
		action_result.emit({"ok": false, "key": "ERR_NO_FOREST"})


## Right button up after a right-drag with a clearing tool: cancels the marked cells under it. A
## plain right-click (one cell, nothing marked there) keeps its usual meaning: drop the tool.
func _on_cancel_released() -> void:
	var from := _cancel_from
	_cancel_from = Vector2i(-1, -1)
	var to := _hover if _hover.x >= 0 else from
	var trench := tool in Catalog.TRENCH_TOOLS
	var p := trench_preview(true, from, to) if trench else clear_preview(true, from, to)
	if from == to and not bool(p.valid):
		set_tool("")
		return
	if trench:
		_apply_trench(from, to, true)
	else:
		_apply_clearing(from, to, true)


# Trenches ---------------------------------------------------------------------------------

## What a trench tool would do on the rectangle from→to (clamped like the mine tools). Mark: open
## buildable grass / sand not yet marked is `ok`, marked or dug cells are `marked`, the rest is skipped
## for free. Cancel: marked cells (refunded) and dug cells (filled in, free) are `ok`.
## DPWorld.can_mark_trench() has the final count, cost, estimate and reason.
func trench_preview(cancel: bool, from: Vector2i, to: Vector2i) -> Dictionary:
	var rect := mine_rect(from, to)
	# Cached per (mode, rect, trench version); refreshed twice a second anyway (materials, buildings and
	# the crew change the answer too), so get_cell_info / can_mark_trench are not called per cell per frame.
	var ver: int = world.call("get_trench_version") if world.has_method("get_trench_version") else -1
	var key := [cancel, rect, ver]
	var now := Time.get_ticks_msec()
	if key == _trench_preview_key and now - _trench_preview_at < 500:
		return _trench_preview_cache
	var out := _trench_preview_uncached(cancel, rect)
	_trench_preview_key = key
	_trench_preview_at = now
	_trench_preview_cache = out
	return out


var _trench_preview_key: Array = []
var _trench_preview_at := 0
var _trench_preview_cache := {}


func _trench_preview_uncached(cancel: bool, rect: Rect2i) -> Dictionary:
	var ok: Array = []
	var marked: Array = []
	var dug := 0
	for y in range(rect.position.y, rect.end.y):
		for x in range(rect.position.x, rect.end.x):
			var c := Vector2i(x, y)
			var info: Dictionary = world.call("get_cell_info", c)
			if bool(info.get("trench", false)):
				marked.append(c)
			elif bool(info.get("trench_dug", false)):
				marked.append(c)
				dug += 1
			elif not cancel and (bool(info.trench_ok) if info.has("trench_ok") else \
					str(info.get("terrain", "")) in ["grass", "sand"] and bool(info.get("buildable", false))):
				ok.append(c)  # trench_ok: the core's own site rule (gate lanes, bay doors, bridges)
	var out := {"ok": ok, "marked": marked, "count": ok.size(), "cost": 0, "refund": 0, "eta": 0.0, "filled": 0,
		"reason": "", "valid": false, "size": rect.size, "from": rect.position, "to": rect.end - Vector2i.ONE}
	if cancel:
		out.ok = marked
		out.marked = []
		out.count = marked.size()
		out.filled = dug
		out.refund = (marked.size() - dug) * Catalog.TRENCH_COST
		out.valid = not marked.is_empty()
		out.reason = "" if out.valid else "ERR_NOTHING_MARKED"
		return out
	out.cost = ok.size() * Catalog.TRENCH_COST
	if world.has_method("can_mark_trench"):
		var r: Dictionary = world.call("can_mark_trench", out.from, out.to)
		out.valid = bool(r.get("ok", false))
		out.count = int(r.get("count", ok.size()))
		out.cost = int(r.get("cost", out.cost))
		out.eta = float(r.get("eta", 0.0))
		out.reason = str(r.get("reason", ""))
	else:
		out.valid = not ok.is_empty()
		out.reason = "" if out.valid else "ERR_NO_OPEN_GROUND"
	return out


# Marked and dug trench cells while a trench tool is on. Cached per get_trench_version().
var _trench_seen := -1
var _trench_queued: Array = []
var _trench_active: Array = []
var _trench_dug: Array = []


func _draw_trench_marks() -> void:
	if world == null or not world.has_method("get_trenches"):
		return
	var ver: int = world.call("get_trench_version")
	if ver != _trench_seen:
		_trench_seen = ver
		_trench_queued.clear()
		_trench_active.clear()
		_trench_dug.clear()
		var w: int = (world.call("get_map_size") as Vector2i).x
		for v in world.call("get_trenches"):
			var idx: int = v >> 4
			var code: int = v & 15
			var c := Vector2i(idx % w, idx / w)
			if code == 2:
				_trench_active.append(c)
			elif code == 1:
				_trench_queued.append(c)
			else:
				_trench_dug.append(c)
	_square_dots(_trench_queued, Color(T.DANGER, 0.7), 0.22)
	_square_dots(_trench_active, Color(T.ACCENT, 0.95), 0.32)
	_cells_outline(_trench_dug, Color(T.TEXT, 0.5))


func _apply_trench(from: Vector2i, to: Vector2i, cancel: bool) -> void:
	var p := _trench_preview_uncached(cancel, mine_rect(from, to))  # fresh: materials may have changed
	if not bool(p.valid):
		action_result.emit({"ok": false, "key": str(p.reason) if str(p.reason) != "" else "ERR_NO_OPEN_GROUND", "cost": int(p.cost)})
		return
	if cancel:
		var before := int(world.call("get_state").get("materials", 0))
		var n: int = world.call("cancel_trench", p.from, p.to) if world.has_method("cancel_trench") else 0
		var back := maxi(0, int(world.call("get_state").get("materials", 0)) - before)
		action_result.emit({"ok": true, "key": "TOAST_TRENCH_CANCELLED", "n": n, "cost": back})
		return
	var m: int = world.call("mark_trench", p.from, p.to) if world.has_method("mark_trench") else 0
	if m > 0:
		action_result.emit({"ok": true, "key": "TOAST_TRENCH_ORDERED", "n": m, "cost": m * Catalog.TRENCH_COST})
	else:
		action_result.emit({"ok": false, "key": "ERR_NO_OPEN_GROUND"})


# Drones and the aerostat ----------------------------------------------------------------

func drone_for(station: Vector2i) -> Dictionary:
	if world == null or not world.has_method("get_drones"):
		return {}
	for d in world.call("get_drones"):
		if Vector2i(d.get("station", Vector2i(-1, -1))) == station:
			return d
	return {}


## Starts the "Send drone" click tool for the station at `station` (its anchor cell).
func start_drone_tool(station: Vector2i) -> void:
	drone_station = station
	if tool == "drone_target":
		set_tool("")
		return
	set_tool("drone_target")


func _hover_point() -> Vector3:
	return world.call("cell_to_world", _hover) if _hover.x >= 0 else Vector3.ZERO


## Core metres (x, y) -> a point on the ground (terrain height of that cell), for rings and lines.
func ground_point(x: float, y: float) -> Vector3:
	var p := Catalog.point_to_world(x, y)
	if world and world.has_method("world_to_cell"):
		var c: Vector2i = world.call("world_to_cell", p)
		if c.x >= 0:
			p.y = (world.call("cell_to_world", c) as Vector3).y
	return p


## Why sending the drone to `cell` would fail ("" = fine) and the facts for the tip. The core's
## can_drone_investigate() decides (ERR_NO_DRONE / ERR_OUT_OF_RANGE / ERR_NOT_CHARGED); the local
## rules below are only the fallback for an older core. Distance and time are from where the
## drone is now (an airborne drone can be re-tasked).
func drone_target_preview(cell: Vector2i) -> Dictionary:
	var d := drone_for(drone_station)
	var home: Vector3 = (world.call("cell_to_world", drone_station) as Vector3) + Vector3(1, 0, 1)
	var p := _hover_point()
	var from := home
	var st := str(d.get("state", "docked"))
	if st in ["outbound", "on_station", "returning"]:
		from = ground_point(float(d.get("x", home.x)), float(d.get("y", home.z)))
	var dist := Vector2(p.x - from.x, p.z - from.z).length()
	var bat := float(d.get("battery", 0.0))
	var why := ""
	if cell.x < 0:
		why = "ERR_OFF_MAP"
	elif world.has_method("can_drone_investigate"):
		var r: Dictionary = world.call("can_drone_investigate", drone_station, p.x, p.z)
		why = "" if bool(r.get("ok", false)) else str(r.get("reason", "ERR_DRONE_REFUSED"))
	elif d.is_empty():
		why = "ERR_NO_DRONE"
	elif bat < Catalog.DRONE_MIN_BATTERY:
		why = "ERR_NOT_CHARGED"
	elif dist > bat * Catalog.DRONE_ENDURANCE_S * Catalog.DRONE_SPEED_MS * 0.5:
		why = "ERR_OUT_OF_RANGE"
	return {"valid": why == "", "reason": why, "cost": 0, "count": 1, "distance": dist,
		"eta": dist / Catalog.DRONE_SPEED_MS, "battery": bat, "home": from, "point": p}


func _draw_drone_target(dp: Dictionary) -> void:
	if _hover.x < 0:
		return
	var valid: bool = dp.valid
	var p: Vector3 = dp.point
	_dashed(dp.home, p, _tint(valid, 0.9))
	_disc(p, Catalog.DRONE_VISION_M, _tint(valid, 0.08))
	_band_ring(p, Catalog.DRONE_VISION_M, _tint(valid, 0.95), 0.4)
	_ring(p, 1.2, _tint(valid, 1.0), 16)


func _send_drone() -> void:
	var dp := drone_target_preview(_hover)
	if not bool(dp.valid):
		action_result.emit({"ok": false, "key": str(dp.reason)})
		return
	var p: Vector3 = dp.point
	if world.has_method("drone_investigate") and world.call("drone_investigate", drone_station, p.x, p.z):
		action_result.emit({"ok": true, "key": "TOAST_DRONE_SENT", "eta": float(dp.eta)})
		set_tool("")
	else:
		action_result.emit({"ok": false, "key": "ERR_DRONE_REFUSED"})


func aerostat_state() -> Dictionary:
	var a: Variant = world.call("get_state").get("aerostat", {}) if world else {}
	return a if a is Dictionary else {}


func aerostat_preview(cell: Vector2i) -> Dictionary:
	var a := aerostat_state()
	var from := ground_point(float(a.get("x", 0.0)), float(a.get("y", 0.0)))
	var p := _hover_point()
	var dist := Vector2(p.x - from.x, p.z - from.z).length()
	var why := ""
	# The core takes an order while it inflates or climbs too: it drifts there once aloft.
	if not bool(a.get("present", false)):
		why = "ERR_NO_AEROSTAT"
	elif cell.x < 0:
		why = "ERR_OFF_MAP"
	var night := bool(world.call("get_state").get("is_night", false))
	return {"valid": why == "", "reason": why, "cost": 0, "count": 1, "distance": dist,
		"eta": dist / Catalog.AEROSTAT_SPEED_MS, "from": from, "point": p,
		"radius": Catalog.AEROSTAT_VISION_NIGHT_M if night else Catalog.AEROSTAT_VISION_DAY_M}


func _draw_aerostat_target(ap: Dictionary) -> void:
	if _hover.x < 0:
		return
	var valid: bool = ap.valid
	var p: Vector3 = ap.point
	_dashed(ap.from, p, _tint(valid, 0.9))
	_disc(p, float(ap.radius), _tint(valid, 0.06))
	_band_ring(p, float(ap.radius), _tint(valid, 0.95), 0.6, 96)


func _move_aerostat() -> void:
	var ap := aerostat_preview(_hover)
	if not bool(ap.valid):
		action_result.emit({"ok": false, "key": str(ap.reason)})
		return
	var p: Vector3 = ap.point
	if world.has_method("move_aerostat") and world.call("move_aerostat", p.x, p.z):
		var later := str(aerostat_state().get("state", "")) == "inflating"
		action_result.emit({"ok": true, "key": "TOAST_AEROSTAT_LATER" if later else "TOAST_AEROSTAT_MOVING", "eta": float(ap.eta)})
		set_tool("")
	else:
		action_result.emit({"ok": false, "key": "ERR_AEROSTAT_REFUSED"})


# Air support ------------------------------------------------------------------------------

## Starts (or stops) the click tool for an air support kind ("lure_drop" / "bomb_run" /
## "heavy_bomb_run" / "fuel_air_bomb").
func start_air_tool(kind: String) -> void:
	var t: String = Catalog.AIR_SUPPORT[kind][0]
	set_tool("" if tool == t else t)


## Nearest map-edge point to (x, z): where the scout helicopter or the strike jet comes in
## (mirrors Game::air_entry).
func air_entry(p: Vector3) -> Vector3:
	var size: Vector2i = world.call("get_map_size") if world and world.has_method("get_map_size") else Vector2i(384, 384)
	var mw := float(size.x) * 2.0
	var mh := float(size.y) * 2.0
	var d := [p.x, mw - p.x, p.z, mh - p.z]
	var m: float = d.min()
	if m == d[0]:
		return Vector3(0.0, p.y, p.z)
	if m == d[1]:
		return Vector3(mw, p.y, p.z)
	if m == d[2]:
		return Vector3(p.x, p.y, 0.0)
	return Vector3(p.x, p.y, mh)


## The order a click at `cell` would give, from DPWorld.can_air_support(): ok / reason / cost / eta,
## plus what the preview draws (entry point, drop point, command post centre). The aiming preview
## asks this every frame: the answer is kept while the aimed cell and kind stay the same, and asked
## again at most every AIR_RECHECK_MS for what moves under a still cursor (people walking into the
## blast, CP, the cooldown). A click passes `fresh` and always asks the core.
func air_preview(t: String, cell: Vector2i, fresh := false) -> Dictionary:
	var kind: String = Catalog.AIR_TOOLS.get(t, "lure_drop")
	var now := Time.get_ticks_msec()
	if not fresh and not _air_pv.is_empty() and kind == _air_pv_kind and cell == _air_pv_cell \
			and now - _air_pv_ms < AIR_RECHECK_MS:
		return _air_pv
	var p := _hover_point()
	var r: Dictionary = {}
	if cell.x < 0:
		r = {"ok": false, "reason": "ERR_OFF_MAP"}
	elif world.has_method("can_air_support"):
		r = world.call("can_air_support", kind, p.x, p.z)
	else:
		r = {"ok": false, "reason": "ERR_AIR_REFUSED"}
	# The real base centre from the core (post or 4x4 bunker), so the no-go rings match the check.
	var cp: Vector3 = (world.call("cell_to_world", world.call("get_command_post_cell")) as Vector3) + Vector3(1, 0, 1)
	if world.has_method("get_base_center"):
		var bc: Vector2 = world.call("get_base_center")
		if bc.x >= 0.0:
			cp = Vector3(bc.x, cp.y, bc.y)
	var from := air_entry(p)
	var dist := Vector2(p.x - from.x, p.z - from.z).length()
	var speed: float = Catalog.JET_SPEED_MS if Catalog.JET_STRIKES.has(kind) else Catalog.SCOUT_SPEED_MS
	_air_pv = {"valid": bool(r.get("ok", false)), "reason": Catalog.air_reason(kind, str(r.get("reason", ""))),
		"requires": str(r.get("requires", "")),
		"cost": int(r.get("cost", 0)) if int(r.get("cost", 0)) > 0 else int(Catalog.AIR_SUPPORT[kind][3]),
		"count": 1, "kind": kind, "distance": dist,
		"eta": float(r.get("eta", dist / speed)), "from": from, "point": p, "base": cp}
	_air_pv_kind = kind
	_air_pv_cell = cell
	_air_pv_ms = now
	return _air_pv


## Dashed flight line from the map edge; decoy: the 160 m pull ring; bomb: both kill rings and the
## no-bomb ring around the command post (red while the point is inside it).
func _draw_air_target(ap: Dictionary) -> void:
	if _hover.x < 0:
		return
	var valid: bool = ap.valid
	var p: Vector3 = ap.point
	_dashed(ap.from, p, _tint(valid, 0.9), 3.0)
	if ap.kind == "lure_drop":
		var near := str(ap.reason) == "ERR_DECOY_TOO_CLOSE"
		_band_ring(ap.base, Catalog.DECOY_MIN_BASE_M, Color(T.DANGER, 0.95 if near else 0.45), 0.5, 96)
		if near:
			_disc(ap.base, Catalog.DECOY_MIN_BASE_M, Color(T.DANGER, 0.08))
		_disc(p, Catalog.DECOY_PULL_M, _tint(valid, 0.05))
		_band_ring(p, Catalog.DECOY_PULL_M, _tint(valid, 0.95), 0.8, 128)
		_ring(p, 1.5, _tint(valid, 1.0), 16)
		return
	if Catalog.JET_STRIKES.has(ap.kind):
		_draw_jet_target(ap)
		return
	var too_close := str(ap.reason) == "ERR_TOO_CLOSE_TO_BASE"
	_band_ring(ap.base, Catalog.BOMB_MIN_BASE_M, Color(T.DANGER, 0.95 if too_close else 0.45), 0.5, 96)
	if too_close:
		_disc(ap.base, Catalog.BOMB_MIN_BASE_M, Color(T.DANGER, 0.08))
	var dir := Vector3(p.x - ap.from.x, 0.0, p.z - ap.from.z).normalized()
	for k in [-0.5, 0.5]:
		var b: Vector3 = p + dir * Catalog.BOMB_SPACING_M * k
		_disc(b, Catalog.BOMB_KILL_M, _tint(valid, 0.1))
		_band_ring(b, Catalog.BOMB_KILL_M, _tint(valid, 0.95), 0.35)
	_band_ring(p, Catalog.BOMB_HURT_M + Catalog.BOMB_SPACING_M * 0.5, _tint(valid, 0.4), 0.25)


## Jet strike: the stick of heavy bombs (or the one fuel-air bomb) along the flight line, each kill
## zone filled with its own ring, the damage reach as one outline round the whole stick, the impact
## marks, and the no-go ring round the base (red while the point is inside it). Drawn every frame
## while aiming: the capsule outline directions are worked out once and shared by all three capsules,
## and nothing here builds a temporary Array.
func _draw_jet_target(ap: Dictionary) -> void:
	var valid: bool = ap.valid
	var p: Vector3 = ap.point
	var js: Dictionary = Catalog.JET_STRIKES[ap.kind]
	var min_base: float = js.min_base
	var reason := str(ap.reason)
	var too_close := reason == "ERR_HBOMB_TOO_CLOSE" or reason == "ERR_FAE_TOO_CLOSE" or reason == "ERR_TOO_CLOSE_TO_BASE"
	_band_ring(ap.base, min_base, Color(T.DANGER, 0.95 if too_close else 0.45), 0.6, 128)
	if too_close:
		_disc(ap.base, min_base, Color(T.DANGER, 0.08))
	var from: Vector3 = ap.from
	var dir := Vector3(p.x - from.x, 0.0, p.z - from.z)
	dir = dir.normalized() if dir.length() > 0.01 else Vector3(0, 0, 1)
	var n: int = js.n
	var spacing: float = js.spacing
	var half: float = spacing * (n - 1) * 0.5
	var a: Vector3 = p - dir * half
	var b: Vector3 = p + dir * half
	var dirs := _capsule_dirs(a, b)
	var hurt: float = js.hurt
	var kill: float = js.kill
	# Damage reach first (faint), then the kill zones on top.
	_capsule_fill(a, b, dirs, hurt, _tint(valid, 0.05))
	_band_capsule(a, b, dirs, hurt, _tint(valid, 0.45), 0.3)
	var fill := _tint(valid, 0.08 if n > 1 else 0.14)
	var mark := _tint(valid, 1.0)
	for i in n:
		var c: Vector3 = a + dir * spacing * i
		_disc(c, kill, fill)
		_cross(c, 1.6, dir, mark)
	_band_capsule(a, b, dirs, kill, _tint(valid, 0.95), 0.45)


## Flat X on the ground, turned to the flight line (a bomb's impact point).
func _cross(c: Vector3, r: float, dir: Vector3, col: Color) -> void:
	var side := Vector3(-dir.z, 0.0, dir.x)
	var m := c + Vector3(0, 0.2, 0)
	var d0 := (dir + side) * r * 0.7
	var d1 := (dir - side) * r * 0.7
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(col)
	_mesh.surface_add_vertex(m + d0)
	_mesh.surface_add_vertex(m - d0)
	_mesh.surface_add_vertex(m + d1)
	_mesh.surface_add_vertex(m - d1)
	_mesh.surface_end()


## Unit directions of a capsule outline round the segment a-b (every point within a radius of it):
## the first seg + 1 go round b (-90 .. +90 deg off the a-b direction), the rest round a (+90 ..
## +270 deg). Point i of a capsule of radius r: (b if i <= seg else a) + dirs[i] * r. a == b gives
## a circle.
func _capsule_dirs(a: Vector3, b: Vector3, seg := 36) -> PackedVector3Array:
	var d := Vector3(b.x - a.x, 0.0, b.z - a.z)
	var ang := atan2(d.z, d.x) if d.length() > 0.01 else 0.0
	var dirs := PackedVector3Array()
	dirs.resize(2 * (seg + 1))
	for i in seg + 1:
		var t := ang - PI * 0.5 + PI * i / float(seg)
		dirs[i] = Vector3(cos(t), 0.0, sin(t))
		var u := t + PI
		dirs[seg + 1 + i] = Vector3(cos(u), 0.0, sin(u))
	return dirs


func _band_capsule(a: Vector3, b: Vector3, dirs: PackedVector3Array, radius: float, col: Color, width := 0.35) -> void:
	var ri := radius - width * 0.5
	var ro := radius + width * 0.5
	var y := a.y + 0.16
	var ea := Vector3(a.x, y, a.z)
	var eb := Vector3(b.x, y, b.z)
	var m := dirs.size()
	var half := m >> 1  # the first half goes round b
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var e0 := eb
	var d0 := dirs[0]
	for i in m:
		var j: int = i + 1 if i + 1 < m else 0
		var e1: Vector3 = eb if j < half else ea
		var d1 := dirs[j]
		var i0 := e0 + d0 * ri
		var o1 := e1 + d1 * ro
		_mesh.surface_add_vertex(i0)
		_mesh.surface_add_vertex(e0 + d0 * ro)
		_mesh.surface_add_vertex(o1)
		_mesh.surface_add_vertex(i0)
		_mesh.surface_add_vertex(o1)
		_mesh.surface_add_vertex(e1 + d1 * ri)
		e0 = e1
		d0 = d1
	_mesh.surface_end()


func _capsule_fill(a: Vector3, b: Vector3, dirs: PackedVector3Array, radius: float, col: Color) -> void:
	var y := a.y + 0.13
	var c := Vector3((a.x + b.x) * 0.5, y, (a.z + b.z) * 0.5)
	var ea := Vector3(a.x, y, a.z)
	var eb := Vector3(b.x, y, b.z)
	var m := dirs.size()
	var half := m >> 1  # the first half goes round b
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var p0 := eb + dirs[0] * radius
	for i in m:
		var j: int = i + 1 if i + 1 < m else 0
		var p1: Vector3 = (eb if j < half else ea) + dirs[j] * radius
		_mesh.surface_add_vertex(c)
		_mesh.surface_add_vertex(p0)
		_mesh.surface_add_vertex(p1)
		p0 = p1
	_mesh.surface_end()


func _call_air() -> void:
	var ap := air_preview(tool, _hover, true)
	if not bool(ap.valid):
		action_result.emit({"ok": false, "key": str(ap.reason), "requires": str(ap.requires)})
		return
	var p: Vector3 = ap.point
	var jet := Catalog.JET_STRIKES.has(ap.kind)
	# The core answers with the can_air_support dict (a bool in older builds / the stub).
	var res: Variant = world.call("air_support", ap.kind, p.x, p.z)
	if bool((res as Dictionary).get("ok", false)) if res is Dictionary else bool(res):
		action_result.emit({"ok": true, "key": "TOAST_JET_ORDERED" if jet else "TOAST_AIR_ORDERED",
				"eta": float(ap.eta), "cost": int(ap.cost)})
		set_tool("")
	else:
		action_result.emit({"ok": false, "key": Catalog.air_reason(ap.kind, "ERR_AIR_REFUSED")})


# Artillery: fire missions ----------------------------------------------------------------

## Starts (or stops) the fire mission click tool for an artillery kind ("mortar" / "howitzer").
func start_arty_tool(kind: String) -> void:
	var t: String = Catalog.ARTILLERY[kind].tool
	set_tool("" if tool == t else t)


## Sets the rounds per gun for the next fire mission of `kind` (clamped like the core, 1..12).
func set_arty_rounds(kind: String, rounds: int) -> void:
	arty_rounds[kind] = clampi(rounds, 1, 12)


## The guns of `kind` that have crew: [{centre: Vector3, min_m, max_m, rounds_left}]. Read from
## get_state()["artillery"]["pieces"] ({kind, x, y, cell, crew, rounds_left, aim_yaw}); an older core
## without that list falls back to the crews (get_survivors().job_cell) + get_cell_info. Cached for 0.5 s.
func arty_guns(kind: String) -> Array:
	var now := Time.get_ticks_msec()
	var cache_key := kind
	var c: Dictionary = _arty_cache.get(kind, {})
	if not c.is_empty() and now - int(c.t) < 500:
		return c.guns
	var guns: Array = []
	var a: Dictionary = Catalog.ARTILLERY[kind]
	kind = a.get("base", kind)  # flares come from the same guns
	var art: Variant = world.call("get_state").get("artillery", {}) if world else {}
	var kd: Dictionary = art.get(kind, {}) if art is Dictionary and art.get(kind, {}) is Dictionary else {}
	var min_m := float(kd.get("min_m", a.min_m))
	var max_m := float(kd.get("max_m", a.max_m))
	if art is Dictionary and art.has("pieces"):
		for pc in art.pieces:
			if str(pc.get("kind", "")) == kind and int(pc.get("crew", 0)) > 0:
				guns.append({"centre": ground_point(float(pc.get("x", 0.0)), float(pc.get("y", 0.0))), "min_m": min_m,
					"max_m": max_m, "rounds_left": int(pc.get("rounds_left", 0))})
	elif str(a.structure) != "" and world and world.has_method("get_survivors"):
		var seen := {}
		var structure: String = a.structure
		for sv in world.call("get_survivors"):
			if str(sv.get("job_kind", "")) != structure:
				continue
			var info: Dictionary = world.call("get_cell_info", Vector2i(sv.get("job_cell", Vector2i(-1, -1))))
			if str(info.get("structure", "")) != structure:
				continue
			var o: Vector2i = info.get("origin", sv.job_cell)
			if seen.has(o):
				continue
			seen[o] = true
			guns.append({"centre": footprint_centre(info), "min_m": float(info.get("min_m", min_m)),
				"max_m": float(info.get("max_m", max_m)), "rounds_left": int(info.get("rounds_left", 0))})
	_arty_cache[cache_key] = {"t": now, "guns": guns}
	return guns


## What a fire mission on the point under `cell` would do, from DPWorld.can_fire_mission():
## ok / reason (already mapped to the artillery wording) / guns / ammo / eta, plus what the preview draws.
func arty_preview(t: String, cell: Vector2i) -> Dictionary:
	var kind: String = Catalog.ARTY_TOOLS.get(t, "mortar")
	var rounds := 1 if Catalog.ARTILLERY[kind].has("light_m") else int(arty_rounds.get(kind, Catalog.ARTY_DEFAULT_ROUNDS))
	var p := _hover_point()
	var r: Dictionary = {}
	if cell.x < 0:
		r = {"ok": false, "reason": "ERR_OFF_MAP"}
	elif world.has_method("can_fire_mission"):
		r = world.call("can_fire_mission", kind, p.x, p.z, rounds)
	else:
		r = {"ok": false, "reason": "ERR_ARTY_REFUSED"}
	var a: Dictionary = Catalog.ARTILLERY[kind]
	return {"valid": bool(r.get("ok", false)), "reason": Catalog.arty_reason(str(r.get("reason", ""))),
		"requires": str(r.get("requires", "")), "cost": 0, "count": 1, "kind": kind,
		"rounds": int(r.get("rounds", rounds)) if a.has("vehicle") else rounds, "danger": bool(r.get("danger", false)),
		"guns": int(r.get("guns", 0)), "ammo": int(r.get("ammo", 0)), "eta": float(r.get("eta", -1.0)),
		"min_m": float(r.get("min_m", a.min_m)), "max_m": float(r.get("max_m", a.max_m)), "point": p}


## Range rings of a gun: the dead zone inside the minimum range (faint Flare) and the maximum range.
## Bands get wider with the radius so a 300 m or 1100 m ring still reads when zoomed out.
func _draw_arty_rings(centre: Vector3, min_m: float, max_m: float, col: Color, near: bool) -> void:
	_disc(centre, min_m, Color(T.DANGER, 0.12 if near else 0.06))
	_band_ring(centre, min_m, Color(T.DANGER, 0.95 if near else 0.6), maxf(0.6, min_m * 0.012), 96)
	_band_ring(centre, max_m, col, maxf(0.8, max_m * 0.004), 256)


## Every crewed gun of the kind with its rings; guns that would fire get a dashed line to the
## target; the target gets the kill ring and the damage disc. Red when refused.
func _draw_arty_target(ap: Dictionary) -> void:
	var kind: String = ap.kind
	var a: Dictionary = Catalog.ARTILLERY[kind]
	var p: Vector3 = ap.point
	var valid: bool = ap.valid
	for g in arty_guns(kind):
		var c: Vector3 = g.centre
		var d := Vector2(p.x - c.x, p.z - c.z).length()
		var near := _hover.x >= 0 and d < float(g.min_m)
		var reach := _hover.x >= 0 and d >= float(g.min_m) and d <= float(g.max_m)
		_draw_arty_rings(c, float(g.min_m), float(g.max_m), Color(T.ACCENT if reach else T.TEXT_MUTED, 0.9), near)
		_ring(c, 1.6, Color(T.ACCENT if reach else T.TEXT_MUTED, 1.0), 16)
		if reach:
			_route_dash(c, p, _tint(valid, 0.9), 0.5, 3.0)
	if _hover.x < 0:
		return
	# Flare: the pool of light, and the wider ring from which about half of the dead come to it.
	if a.has("light_m"):
		_disc(p, float(a.light_m), _tint(valid, 0.12))
		_band_ring(p, float(a.light_m), _tint(valid, 0.95), 0.6, 96)
		_band_ring(p, float(a.pull_m), Color(T.TEXT_MUTED, 0.8), 0.4, 96)
		return
	# Rockets: the circle they spread over, and a Flare ring when our own people or buildings can be hit.
	var spread := float(a.get("scatter_m", 0.0))
	if spread > float(a.kill_m):
		_disc(p, spread, _tint(valid, 0.10))
		_band_ring(p, spread, _tint(valid, 0.95), 0.6, 64)
	if bool(ap.get("danger", false)):
		_disc(p, spread + float(a.hurt_m), Color(T.DANGER, 0.12))
		_band_ring(p, spread + float(a.hurt_m), Color(T.DANGER, 0.95), 1.0, 96)
	_disc(p, float(a.hurt_m), _tint(valid, 0.14))
	_band_ring(p, float(a.hurt_m), _tint(valid, 0.55), 0.35, 48)
	_disc(p, float(a.kill_m), _tint(valid, 0.22))
	_band_ring(p, float(a.kill_m), _tint(valid, 0.95), 0.5, 32)


func _call_arty() -> void:
	var ap := arty_preview(tool, _hover)
	if not bool(ap.valid):
		action_result.emit({"ok": false, "key": str(ap.reason), "requires": str(ap.requires)})
		return
	var p: Vector3 = ap.point
	var res: Variant = world.call("fire_mission", ap.kind, p.x, p.z, int(ap.rounds))
	var ok: bool = bool(res.get("ok", false)) if res is Dictionary else bool(res)
	if ok:
		var r: Dictionary = res if res is Dictionary else {}
		action_result.emit({"ok": true, "key": "TOAST_ARTY_ORDERED", "kind": ap.kind,
				"guns": int(r.get("guns", ap.guns)), "rounds": int(ap.rounds), "eta": float(r.get("eta", ap.eta))})
		_arty_cache.erase(ap.kind)
		arty_last_target[ap.kind] = p
		set_tool("")
	else:
		var why := str(res.get("reason", "")) if res is Dictionary else ""
		action_result.emit({"ok": false, "key": Catalog.arty_reason(why) if why != "" else "ERR_ARTY_REFUSED"})


# Air wing: attack helicopters ---------------------------------------------------------------

## Starts (or stops) the "Attack area" click tool for the helicopter of the pad at `pad` (any pad cell).
func start_heli_tool(pad: Vector2i) -> void:
	var info: Dictionary = world.call("get_cell_info", pad)
	var o: Vector2i = info.get("origin", pad)
	if tool == "heli_attack" and o == heli_pad:
		set_tool("")
		return
	heli_pad = o
	if tool == "heli_attack":
		tool_changed.emit(tool)  # another pad: same tool, new owner
	else:
		set_tool("heli_attack")


## Every helipad origin the UI knows, sorted (stable numbering "Helipad 1..4"): the core's
## state["helipad_cells"] if it sends one, the pads of state["attack_helis"], and the pads built
## through this controller; each one checked with get_cell_info (demolished pads drop out).
func helipads(s: Dictionary) -> Array:
	var seen := {}
	for c in s.get("helipad_cells", []):
		seen[Vector2i(c)] = true
	for h in s.get("attack_helis", []):
		if h is Dictionary and h.has("cell"):
			seen[Vector2i(h.cell)] = true
	for c in known_pads:
		seen[c] = true
	var out: Array = []
	for c in seen:
		var info: Dictionary = world.call("get_cell_info", c)
		if str(info.get("structure", "")) == "helipad":
			var o := Vector2i(info.get("origin", c))
			if not out.has(o):
				out.append(o)
		else:
			known_pads.erase(c)
	out.sort_custom(func(a: Vector2i, b: Vector2i) -> bool: return a.y < b.y or (a.y == b.y and a.x < b.x))
	return out


## The helicopter of the pad at `pad` (get_cell_info().heli: {} when the pad is empty).
func heli_for(pad: Vector2i) -> Dictionary:
	if pad.x < 0 or world == null:
		return {}
	var h: Variant = world.call("get_cell_info", pad).get("heli", {})
	return h if h is Dictionary else {}


## Gives order `order` ("guard" / "return"; "attack" needs a point) to the helicopter of `pad` and
## reports the result like a click tool would.
func order_heli(pad: Vector2i, order: String, x := -1.0, y := -1.0) -> bool:
	if world == null or not world.has_method("heli_order"):
		return false
	var res: Variant = world.call("heli_order", pad, order, x, y)
	var r: Dictionary = res if res is Dictionary else {"ok": bool(res)}
	if bool(r.get("ok", false)):
		var key: String = {"attack": "TOAST_HELI_ATTACK", "guard": "TOAST_HELI_GUARD", "return": "TOAST_HELI_RETURN"}.get(order, "")
		action_result.emit({"ok": true, "key": key, "eta": float(r.get("eta", -1.0))})
		if order == "attack":
			heli_last_target[pad] = ground_point(x, y)
		return true
	action_result.emit({"ok": false, "key": Catalog.heli_reason(str(r.get("reason", ""))), "requires": str(r.get("requires", ""))})
	return false


## Requests the attack helicopter for the pad at `pad` (150 CP).
func request_heli(pad: Vector2i) -> bool:
	if world == null or not world.has_method("request_heli"):
		return false
	var res: Variant = world.call("request_heli", pad)
	var r: Dictionary = res if res is Dictionary else {"ok": bool(res)}
	if bool(r.get("ok", false)):
		action_result.emit({"ok": true, "key": "TOAST_HELI_REQUESTED", "eta": float(r.get("eta", -1.0)),
				"cost": int(r.get("cost", Catalog.HELI_CP))})
		return true
	action_result.emit({"ok": false, "key": Catalog.heli_reason(str(r.get("reason", ""))), "requires": str(r.get("requires", ""))})
	return false


## What "Attack area" on the point under `cell` would do, from DPWorld.can_heli_order(): ok / reason /
## eta, plus what the preview draws (pad centre, where the helicopter is, the point).
func heli_preview(cell: Vector2i) -> Dictionary:
	var p := _hover_point()
	var r: Dictionary = {}
	if cell.x < 0:
		r = {"ok": false, "reason": "ERR_OFF_MAP"}
	elif world.has_method("can_heli_order"):
		r = world.call("can_heli_order", heli_pad, "attack", p.x, p.z)
	else:
		r = {"ok": false, "reason": "ERR_HELI_REFUSED"}
	var info: Dictionary = world.call("get_cell_info", heli_pad) if heli_pad.x >= 0 else {}
	var pad := footprint_centre(info) if not info.is_empty() else p
	var h := heli_for(heli_pad)
	var from := pad
	if not h.is_empty() and str(h.get("state", "")) in Catalog.HELI_AIR_STATES:
		from = ground_point(float(h.get("x", pad.x)), float(h.get("y", pad.z)))
	var eta := float(r.get("eta", -1.0))
	if eta < 0.0:
		eta = Vector2(p.x - from.x, p.z - from.z).length() / Catalog.HELI_SPEED_MS
	return {"valid": bool(r.get("ok", false)), "reason": Catalog.heli_reason(str(r.get("reason", ""))) if not bool(r.get("ok", false)) else "",
		"requires": str(r.get("requires", "")), "cost": 0, "count": 1, "eta": eta, "point": p, "pad": pad, "from": from,
		"rounds": int(h.get("rounds", Catalog.HELI_ROUNDS)), "rockets": int(h.get("rockets", Catalog.HELI_ROCKETS))}


## Dashed band ring: the orbit the helicopter flies (reads as "circles here", unlike the solid reach rings).
func _dash_ring(centre: Vector3, radius: float, col: Color, width := 0.6, dashes := 24) -> void:
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var y := centre.y + 0.17
	var c := Vector3(centre.x, y, centre.z)
	var seg := 4
	for k in dashes:
		var a_from := TAU * k / float(dashes)
		var a_to := a_from + TAU / float(dashes) * 0.6
		for i in seg:
			var a0 := lerpf(a_from, a_to, i / float(seg))
			var a1 := lerpf(a_from, a_to, (i + 1) / float(seg))
			var d0 := Vector3(cos(a0), 0, sin(a0))
			var d1 := Vector3(cos(a1), 0, sin(a1))
			var i0 := c + d0 * (radius - width * 0.5)
			var o0 := c + d0 * (radius + width * 0.5)
			var i1 := c + d1 * (radius - width * 0.5)
			var o1 := c + d1 * (radius + width * 0.5)
			for v in [i0, o0, o1, i0, o1, i1]:
				_mesh.surface_add_vertex(v)
	_mesh.surface_end()


## The attack order under the cursor: dashed line from the pad (or the helicopter in the air), the
## 45 m orbit (dashed) and the 70 m gun reach (faint disc + ring). Red when refused.
func _draw_heli_target(hp: Dictionary) -> void:
	var pad: Vector3 = hp.pad
	_band_ring(pad, 4.2, Color(T.ACCENT, 0.9), 0.4, 32)
	if _hover.x < 0:
		return
	var valid: bool = hp.valid
	var p: Vector3 = hp.point
	var from: Vector3 = hp.from
	if from.distance_to(pad) > 1.0:
		_route_dash(pad, from, Color(T.TEXT_MUTED, 0.6), 0.35, 2.0)
		_ring(from, 1.8, Color(T.ACCENT, 1.0), 16)
	_route_dash(from, p, _tint(valid, 0.9), 0.5, 3.0)
	_disc(p, Catalog.HELI_GUN_RANGE_M, _tint(valid, 0.07))
	_band_ring(p, Catalog.HELI_GUN_RANGE_M, _tint(valid, 0.5), 0.5, 128)
	_dash_ring(p, Catalog.HELI_ORBIT_M, _tint(valid, 0.95), 0.7, 28)
	_ring(p, 1.5, _tint(valid, 1.0), 16)


## Selected helipad: where its helicopter is (ring + gun reach while flying) and what it is doing
## (dashed line to the attack area or the base, the orbit it flies there).
func _draw_heli_selection(info: Dictionary) -> void:
	var pad := footprint_centre(info)
	var h: Variant = info.get("heli", {})
	if not (h is Dictionary) or (h as Dictionary).is_empty():
		return
	var st := str(h.get("state", ""))
	if not (st in Catalog.HELI_AIR_STATES or st == "inbound"):
		return
	var at := ground_point(float(h.get("x", pad.x)), float(h.get("y", pad.z)))
	_ring(at, 2.0, Color(T.ACCENT, 1.0), 16)
	if st == "inbound" or st == "returning":
		_route_dash(at, pad, Color(T.ACCENT, 0.8), 0.45, 2.4)
		return
	_disc(at, Catalog.HELI_GUN_RANGE_M, Color(T.ACCENT, 0.05))
	_band_ring(at, Catalog.HELI_GUN_RANGE_M, Color(T.ACCENT, 0.35), 0.4, 96)
	var guard := str(h.get("order", "")) == "guard"
	var t := ground_point(float(h.get("tx", pad.x)), float(h.get("ty", pad.z)))
	if st == "outbound":
		_route_dash(at, t, Color(T.ACCENT, 0.8), 0.45, 2.4)
	_dash_ring(t, Catalog.HELI_GUARD_M if guard else Catalog.HELI_ORBIT_M, Color(T.ACCENT, 0.9), 0.6, 32 if guard else 24)


func _call_heli() -> void:
	var hp := heli_preview(_hover)
	if not bool(hp.valid):
		action_result.emit({"ok": false, "key": str(hp.reason), "requires": str(hp.requires)})
		return
	var p: Vector3 = hp.point
	if order_heli(heli_pad, "attack", p.x, p.z):
		set_tool("")


## Selected drone station: the drone (ring + its 35 m view while flying) and a dashed line to
## its target.
func _draw_drone(d: Dictionary, home: Vector3) -> void:
	var p := ground_point(float(d.get("x", home.x)), float(d.get("y", home.z)))
	var st := str(d.get("state", "docked"))
	if st in ["outbound", "on_station", "returning"]:
		_band_ring(p, Catalog.DRONE_VISION_M, Color(T.ACCENT, 0.9), 0.4)
		_disc(p, Catalog.DRONE_VISION_M, Color(T.ACCENT, 0.07))
		_ring(p, 1.0, T.ACCENT, 16)
		var t: Vector2 = d.get("target", Vector2(p.x, p.z))
		var tp := ground_point(t.x, t.y) if st != "returning" else home
		_dashed(p, tp, Color(T.ACCENT, 0.9))
		if st != "returning":
			_ring(tp, 1.2, Color(T.ACCENT, 0.9), 16)


## Ring as a flat band (a 1 px line strip disappears on sunlit grass at the default zoom).
func _band_ring(centre: Vector3, radius: float, col: Color, width := 0.35, segments := 72) -> void:
	var u := _unit_circle(segments)
	var ri := radius - width * 0.5
	var ro := radius + width * 0.5
	var c := Vector3(centre.x, centre.y + 0.16, centre.z)
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for i in segments:
		var i0 := c + u[i] * ri
		var o1 := c + u[i + 1] * ro
		_mesh.surface_add_vertex(i0)
		_mesh.surface_add_vertex(c + u[i] * ro)
		_mesh.surface_add_vertex(o1)
		_mesh.surface_add_vertex(i0)
		_mesh.surface_add_vertex(o1)
		_mesh.surface_add_vertex(c + u[i + 1] * ri)
	_mesh.surface_end()


func _dashed(a: Vector3, b: Vector3, col: Color, dash := 2.0) -> void:
	var d := b - a
	d.y = 0.0
	var length := d.length()
	if length < 0.1:
		return
	var dir := d / length
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(col)
	var t := 0.0
	var base := Vector3(a.x, 0.2, a.z)
	while t < length:
		var e := minf(t + dash, length)
		_mesh.surface_add_vertex(base + dir * t)
		_mesh.surface_add_vertex(base + dir * e)
		t += dash * 2.0
	_mesh.surface_end()


# --- Step 3f: roads ------------------------------------------------------------------------

## What a road tool would do on the snapped line from→to. Per cell (mirrors the contract, for
## drawing): `lay` gets the road (grass/sand/forest, no structure; a path cell under "road" is an
## upgrade), `skip` already has it (or is a gate: gates count as road), `bad` cannot (water,
## structures). The core's can_place_road() has the final ok / count / cost / reason.
func road_preview(t: String, from: Vector2i, to: Vector2i) -> Dictionary:
	var lay: Array = []
	var skip: Array = []
	var bad: Array = []
	var upgrade := 0
	for c in _snap_line(from, to):
		var info: Dictionary = world.call("get_cell_info", c)
		var road := str(info.get("road", ""))
		var what := str(info.get("structure", ""))
		var terrain := str(info.get("terrain", ""))
		if t == "road_remove":
			if road != "" and not Catalog.is_gate(what):
				lay.append(c)
			else:
				skip.append(c)
			continue
		if Catalog.is_gate(what) or road == t or road == "road":
			skip.append(c)
		elif what == "" and terrain in ["grass", "sand", "forest", "road"] and not bool(info.get("bridge", false)):
			lay.append(c)
			if road == "path":
				upgrade += 1
		else:
			bad.append(c)
	var unit: int = Catalog.cost(t)
	var out := {"lay": lay, "skip": skip, "bad": bad, "count": lay.size(), "reason": "", "requires": "",
		"cost": (lay.size() - upgrade) * unit + upgrade * (unit - Catalog.cost("path")), "valid": false}
	if t == "road_remove":
		out.cost = 0
		out.reason = "" if not lay.is_empty() else "ROAD_ERR_NOTHING"
	elif world.has_method("can_place_road"):
		var r: Dictionary = world.call("can_place_road", from, to, t)
		out.count = int(r.get("count", lay.size()))
		out.cost = int(r.get("cost", out.cost))
		out.reason = "" if bool(r.get("ok", false)) else str(r.get("reason", "ERR_NOT_BUILDABLE"))
		if out.reason == "ERR_NOT_RESEARCHED":
			out.requires = str(r.get("requires", "paved_roads"))
		var raw = r.get("cells", null)
		if raw != null and not raw.is_empty():
			# The core names the cells it will lay: those are the green ones.
			var keep := {}
			for v in raw:
				keep[Vector2i(v)] = true
			var all: Array = lay + skip + bad
			lay = all.filter(func(c: Vector2i) -> bool: return keep.has(c))
			skip = skip.filter(func(c: Vector2i) -> bool: return not keep.has(c))
			bad = bad.filter(func(c: Vector2i) -> bool: return not keep.has(c))
			out.lay = lay
			out.skip = skip
			out.bad = bad
	elif lay.is_empty():
		out.reason = "ERR_NOT_BUILDABLE"
	if out.reason == "" and t != "road_remove" and int(out.cost) > int(world.call("get_state").get("materials", 0)):
		out.reason = "ERR_NO_MATERIALS"
	out.valid = out.reason == ""
	return out


func _draw_road_preview(t: String, p: Dictionary) -> void:
	_cells_outline(p.skip, Color(T.TEXT_MUTED, 0.55))
	if t == "road_remove":
		_cells_fill(p.lay, Color(T.DANGER, 0.38))
		_cross_marks(p.lay, Color(T.ON_ACCENT, 0.85))
		return
	# Green where it will be laid (red when the core refuses the line), like the minefield tool.
	_cells_fill(p.lay, Color(MINE_OK, 0.8) if p.valid else _tint(false, 0.5))
	_cells_fill(p.bad, _tint(false, 0.5))
	if p.valid and t == "road":
		_centre_dashes(p.lay)


## Faded centre dashes on the road preview (the asphalt look from the contract).
func _centre_dashes(cells: Array) -> void:
	if cells.size() < 2:
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(Color(T.TEXT, 0.8))
	for i in range(0, cells.size() - 1, 2):
		var a: Vector3 = world.call("cell_to_world", cells[i])
		var b: Vector3 = world.call("cell_to_world", cells[i + 1])
		var m := (a + b) * 0.5
		a.y += 0.2
		m.y += 0.2
		_mesh.surface_add_vertex(a)
		_mesh.surface_add_vertex(m)
	_mesh.surface_end()


func _apply_road(from: Vector2i, to: Vector2i) -> void:
	var p := road_preview(tool, from, to)
	if not bool(p.valid):
		action_result.emit({"ok": false, "key": str(p.reason), "requires": str(p.requires), "cost": int(p.cost)})
		return
	if tool == "road_remove":
		var r: Variant = world.call("remove_road", from, to) if world.has_method("remove_road") else null
		var n: int = int(r) if r is int else (p.lay as Array).size()
		action_result.emit({"ok": true, "key": "TOAST_ROAD_REMOVED", "n": n})
		return
	var laid: int = world.call("place_road", from, to, tool) if world.has_method("place_road") else 0
	if laid > 0:
		action_result.emit({"ok": true, "key": "TOAST_ROAD_LAID" if tool == "road" else "TOAST_PATH_LAID",
				"n": laid, "cost": int(p.cost)})
	else:
		action_result.emit({"ok": false, "key": "ERR_NOT_BUILDABLE"})


## Garage / hangar ghost: the band in front of the door where a road, path or gate must be
## (contract: within 2 cells of the door side). Road cells there turn green. Returns how many.
func _draw_road_access(cells: Array, rot: int) -> int:
	if cells.is_empty():
		return 0
	var mn := Vector2i(1000000, 1000000)
	var mx := Vector2i(-1000000, -1000000)
	for c in cells:
		mn = Vector2i(mini(mn.x, c.x), mini(mn.y, c.y))
		mx = Vector2i(maxi(mx.x, c.x), maxi(mx.y, c.y))
	var band: Array = []
	var q := posmod(rot, 8) / 2
	for d in range(1, Catalog.ROAD_ACCESS_CELLS + 1):
		match q:
			0:
				for x in range(mn.x, mx.x + 1): band.append(Vector2i(x, mn.y - d))
			1:
				for y in range(mn.y, mx.y + 1): band.append(Vector2i(mx.x + d, y))
			2:
				for x in range(mn.x, mx.x + 1): band.append(Vector2i(x, mx.y + d))
			3:
				for y in range(mn.y, mx.y + 1): band.append(Vector2i(mn.x - d, y))
	var good: Array = []
	var rest: Array = []
	for c in band:
		var info: Dictionary = world.call("get_cell_info", c)
		if str(info.get("road", "")) != "" or Catalog.is_gate(str(info.get("structure", ""))) or str(info.get("terrain", "")) == "road":
			good.append(c)
		else:
			rest.append(c)
	_cells_outline(rest, Color(T.TEXT, 0.35))
	_cells_fill(good, Color(MINE_OK, 0.55))
	return good.size()


# --- Step 3f: vehicles ---------------------------------------------------------------------

func vehicle(id: int) -> Dictionary:
	for v in vehicles:
		if int(v.get("id", -1)) == id:
			return v
	return {}


## Selects a vehicle for orders (-1 = none). A vehicle, a squad and a structure are never
## selected together.
func select_vehicle(id: int) -> void:
	if id >= 0:
		if selected.x >= 0:
			select(Vector2i(-1, -1))
		if selected_squad >= 0:
			select_squad(-1)
	if id < 0 and tool in Catalog.VEHICLE_TOOLS:
		tool = ""
		_patrol_set = false
		tool_changed.emit(tool)
	if id == selected_vehicle:
		return
	selected_vehicle = id
	vehicle_selected.emit(id)


## Starts a vehicle order tool for vehicle `id` (pressing it again drops it).
func start_vehicle_tool(t: String, id: int) -> void:
	select_vehicle(id)
	if tool == t:
		set_tool("")
		return
	set_tool(t)


func vehicle_pos(v: Dictionary) -> Vector3:
	if v.has("pos"):
		return v.pos
	return ground_point(float(v.get("x", 0.0)), float(v.get("y", 0.0)))


## Vehicle id under the screen point, or -1. Picks within VEHICLE_PICK_PX or the vehicle's own
## projected size (about 3 m), whichever is larger, so a tank is easy to hit when zoomed in.
func vehicle_at(screen: Vector2) -> int:
	var cam := get_viewport().get_camera_3d()
	if cam == null:
		return -1
	var best := -1
	var best_d := INF
	for v in vehicles:
		if str(v.get("state", "")) == "destroyed":
			continue
		# Parked inside its bay: a click there picks the garage / hangar (its panel lists the bays).
		if bool(v.get("in_bay", false)) and str(v.get("state", "")) == "parked":
			continue
		var p := vehicle_pos(v) + Vector3(0, 1.2, 0)
		if cam.is_position_behind(p):
			continue
		var c := cam.unproject_position(p)
		var reach := maxf(Catalog.VEHICLE_PICK_PX, cam.unproject_position(p + cam.global_transform.basis.x * 3.0).distance_to(c))
		var d := c.distance_to(screen)
		if d < reach and d < best_d:
			best_d = d
			best = int(v.get("id", -1))
	return best


func _vehicle_ring(v: Dictionary, col: Color) -> void:
	if v.is_empty():
		return
	var p := vehicle_pos(v)
	var r := 4.5 if str(v.get("kind", "")) == "mbt" else 3.6
	_band_ring(p, r, col, 0.3, 40)


## The [a, b] arguments of order_vehicle for two world points: ground metres (x, z).
func _order_ab(_order: String, a: Vector3, b: Vector3) -> Array:
	return [Catalog.ground_xy(a), Catalog.ground_xy(b)]


## Hover preview cache for check_vehicle_order (SecPiet 3f: a long detour costs ~5 ms per call and
## Patrol searches twice, every frame): keyed on vehicle, order and target cells, recomputed at
## most 4 times a second (CHECK_MIN_S), and once a second for the same key (the vehicle moves).
const CHECK_MIN_S := 0.25
const CHECK_STALE_S := 1.0
var _check_key := ""
var _check_res := {}
var _check_at := -100.0


## check_vehicle_order for the selected vehicle ({ok, reason}); without it (older core) every
## point on the map is fine except water. `cached`: the per-frame hover preview (rate-limited).
func check_vehicle(order: String, a: Vector3, b: Vector3, cached := false) -> Dictionary:
	var v := vehicle(selected_vehicle)
	if v.is_empty():
		return {"ok": false, "reason": "VEH_ERR_NONE"}
	if str(v.get("state", "")) == "inbound":
		return {"ok": false, "reason": "VEH_ERR_INBOUND"}
	if world.has_method("check_vehicle_order"):
		var ab := _order_ab(order, a, b)
		if not cached:
			return world.call("check_vehicle_order", selected_vehicle, order, ab[0], ab[1])
		var key := "%d|%s|%s|%s" % [selected_vehicle, order, world.call("world_to_cell", a), world.call("world_to_cell", b)]
		var now := Time.get_ticks_msec() / 1000.0
		var age := now - _check_at
		if _check_res.is_empty() or (key != _check_key and age >= CHECK_MIN_S) or age >= CHECK_STALE_S:
			_check_res = world.call("check_vehicle_order", selected_vehicle, order, ab[0], ab[1])
			_check_key = key
			_check_at = now
		return _check_res
	return {"ok": true, "reason": ""}


## Route preview for the active vehicle tool: the line from the vehicle (or the first patrol
## point) to the cursor, the core's reason, distance and a rough drive time.
func vehicle_tool_preview() -> Dictionary:
	var v := vehicle(selected_vehicle)
	var from := vehicle_pos(v)
	var p := _hover_point()
	var order: String = {"veh_move": "move", "veh_patrol": "patrol", "veh_sortie": "sortie", "veh_guard": "guard",
			"veh_deploy": "deploy"}[tool]
	var a := p
	var b := p
	if order == "patrol" and _patrol_set:
		a = _patrol_a
	var why := ""
	var route: Array = []
	if _hover.x < 0:
		why = "ERR_OFF_MAP"
	else:
		var r := check_vehicle(order, a, b, true)
		why = "" if bool(r.get("ok", false)) else str(r.get("reason", "ERR_UNREACHABLE"))
		for q in r.get("route", []):
			route.append(ground_point(float(q.x), float(q.y)))
	if route.is_empty():
		route = [from, a] if not (order == "patrol" and _patrol_set) else [from, a, b]
	var dist := 0.0
	for i in route.size() - 1:
		dist += Vector2(route[i + 1].x - route[i].x, route[i + 1].z - route[i].z).length()
	var speed := float(Catalog.VEHICLE_SPEED.get(str(v.get("kind", "")), 5.0))
	return {"valid": why == "", "reason": why, "cost": 0, "count": 1, "order": order, "route": route,
		"point": p, "a": a, "distance": dist, "eta": dist / speed, "vehicle": v, "second": _patrol_set,
		"apc": str(v.get("kind", "")) == "apc"}


func _draw_vehicle_tool(vp: Dictionary) -> void:
	var v: Dictionary = vp.vehicle
	_vehicle_ring(v, T.ACCENT)
	if _hover.x < 0:
		return
	var col := _tint(vp.valid, 0.95)
	var route: Array = vp.route
	for i in route.size() - 1:
		_route_dash(route[i], route[i + 1], col)
	var p: Vector3 = vp.point
	match str(vp.order):
		"guard":
			_disc(p, Catalog.VEHICLE_GUARD_RADIUS_M, _tint(vp.valid, 0.08))
			_band_ring(p, Catalog.VEHICLE_GUARD_RADIUS_M, col, 0.4)
		"sortie":
			_disc(p, Catalog.VEHICLE_SORTIE_RADIUS_M, _tint(vp.valid, 0.05))
			_band_ring(p, Catalog.VEHICLE_SORTIE_RADIUS_M, _tint(vp.valid, 0.6), 0.5, 96)
		"deploy":  # its radar, and from how far the dead find it
			_outpost_rings(p, v, vp.valid)
		"patrol":
			if _patrol_set:
				_band_ring(_patrol_a, 1.6, col, 0.4, 20)
	_band_ring(p, 1.6, col, 0.4, 20)


func _vehicle_click() -> void:
	var vp := vehicle_tool_preview()
	if not bool(vp.valid):
		action_result.emit({"ok": false, "key": str(vp.reason)})
		return
	var order: String = vp.order
	if order == "patrol" and not _patrol_set:
		_patrol_set = true
		_patrol_a = vp.point
		action_result.emit({"ok": true, "key": "TOAST_PATROL_FIRST", "quiet": true})
		return
	order_vehicle_to(order, vp.a, vp.point)


## Gives the selected vehicle `order` (a, b are world points). Feedback through action_result.
func order_vehicle_to(order: String, a: Vector3, b: Vector3) -> bool:
	var v := vehicle(selected_vehicle)
	if v.is_empty() or not world.has_method("order_vehicle"):
		return false
	var r := check_vehicle(order, a, b)
	if not bool(r.get("ok", false)):
		action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_UNREACHABLE"))})
		return false
	var ab := _order_ab(order, a, b)
	if world.call("order_vehicle", selected_vehicle, order, ab[0], ab[1]):
		action_result.emit({"ok": true, "key": "TOAST_VORDER_" + order.to_upper(), "vehicle": v})
		if tool in Catalog.VEHICLE_TOOLS:
			set_tool("")
		return true
	action_result.emit({"ok": false, "key": "ERR_UNREACHABLE"})
	return false


## Right-click order for the selected vehicle: a fuel tanker sent to a petrol station starts a
## fuel run there, everything else drives to the point.
func quick_order_vehicle(at: Vector3) -> bool:
	if str(vehicle(selected_vehicle).get("kind", "")) == "fuel_tanker":
		var st := petrol_station_at(at)
		if not st.is_empty():
			return order_vehicle_to("fuel_run", st.pos, st.pos)
	return order_vehicle_to("move", at, at)


## The petrol station within STATION_CLICK_M of a world point, or {}.
func petrol_station_at(at: Vector3) -> Dictionary:
	if not world.has_method("get_petrol_stations"):
		return {}
	var best := {}
	var best_d: float = Catalog.STATION_CLICK_M
	for st in world.call("get_petrol_stations"):
		var d := Vector2(st.pos.x - at.x, st.pos.z - at.z).length()
		if d <= best_d:
			best_d = d
			best = st
	return best


## APC: load squad `squad_id` (b.x carries the squad id) / unload where it stands.
func order_apc(order: String, squad_id := -1) -> bool:
	var v := vehicle(selected_vehicle)
	if v.is_empty() or not world.has_method("order_vehicle"):
		return false
	var here := Catalog.ground_xy(vehicle_pos(v))
	var b := Vector2(squad_id, 0) if order == "load" else here
	var r: Dictionary = world.call("check_vehicle_order", selected_vehicle, order, here, b) \
			if world.has_method("check_vehicle_order") else {"ok": true}
	if not bool(r.get("ok", false)):
		action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_UNREACHABLE"))})
		return false
	if world.call("order_vehicle", selected_vehicle, order, here, b):
		action_result.emit({"ok": true, "key": "TOAST_VORDER_" + order.to_upper(), "vehicle": v, "squad": squad(squad_id)})
		return true
	return false


## Why loading squad `squad_id` would fail ("" = fine), for the picker rows.
func apc_load_reason(squad_id: int) -> String:
	var v := vehicle(selected_vehicle)
	if v.is_empty():
		return "VEH_ERR_NONE"
	if not world.has_method("check_vehicle_order"):
		return ""
	var here := Catalog.ground_xy(vehicle_pos(v))
	var r: Dictionary = world.call("check_vehicle_order", selected_vehicle, "load", here, Vector2(squad_id, 0))
	return "" if bool(r.get("ok", false)) else str(r.get("reason", "ERR_SQUAD_FAR"))


## Selected vehicle in the world: a ring at it and what its order covers (patrol endpoints with
## the leg between them, guard circle, move / sortie target). The C++ renderer draws the route.
func _draw_vehicle_selection(v: Dictionary) -> void:
	if v.is_empty():
		return
	_vehicle_ring(v, T.ACCENT)
	var order := str(v.get("order", ""))
	var pts: Array = []
	for q in v.get("order_points", []):
		pts.append(ground_point(float(q.x), float(q.y)))
	if pts.is_empty():
		return
	var here := vehicle_pos(v)
	match order:
		"patrol":
			if pts.size() >= 2:
				_route_dash(pts[0], pts[1], Color(T.ACCENT, 0.85))
				_band_ring(pts[1], 1.4, Color(T.ACCENT, 0.9), 0.35, 20)
			_band_ring(pts[0], 1.4, Color(T.ACCENT, 0.9), 0.35, 20)
		"guard":
			_disc(pts[0], Catalog.VEHICLE_GUARD_RADIUS_M, Color(T.ACCENT, 0.07))
			_band_ring(pts[0], Catalog.VEHICLE_GUARD_RADIUS_M, Color(T.ACCENT, 0.85), 0.35)
		"move", "sortie", "fuel_run":
			_route_dash(here, pts[0], Color(T.ACCENT, 0.85))
			_band_ring(pts[0], 1.4, Color(T.ACCENT, 0.9), 0.35, 20)
		"deploy":
			if str(v.get("post", "")) == "":
				_route_dash(here, pts[0], Color(T.ACCENT, 0.85))
				_band_ring(pts[0], 1.4, Color(T.ACCENT, 0.9), 0.35, 20)
			else:
				_outpost_rings(here, v)


## An outpost at `at`: how far its radar reaches (thin) and from how far the dead find it (Flare).
func _outpost_rings(at: Vector3, v: Dictionary, valid := true) -> void:
	_band_ring(at, float(v.get("radar_range", 100.0)), _tint(valid, 0.7), 0.5, 128)
	_band_ring(at, float(v.get("notice_range", 30.0)), Color(T.DANGER, 0.8), 0.35, 48)


## Dashed route as flat bands (1 px lines vanish on sunlit grass), at terrain height of the ends.
func _route_dash(a: Vector3, b: Vector3, col: Color, width := 0.45, dash := 2.4) -> void:
	var d := b - a
	d.y = 0.0
	var length := d.length()
	if length < 0.1:
		return
	var dir := d / length
	var side := Vector3(-dir.z, 0, dir.x) * width * 0.5
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var t := 0.0
	while t < length:
		var e := minf(t + dash, length)
		var p0 := a.lerp(b, t / length)
		var p1 := a.lerp(b, e / length)
		p0.y += 0.22
		p1.y += 0.22
		for v in [p0 - side, p0 + side, p1 + side, p0 - side, p1 + side, p1 - side]:
			_mesh.surface_add_vertex(v)
		t += dash * 1.8
	_mesh.surface_end()


# Air wing: airstrip and Spectre gunship ------------------------------------------------------

## Starts (or stops) the "Orbit area" click tool for the gunship of the strip at `strip` (any strip cell).
func start_gunship_tool(strip: Vector2i) -> void:
	var info: Dictionary = world.call("get_cell_info", strip)
	var o: Vector2i = info.get("origin", strip)
	if tool == "gunship_orbit" and o == gunship_strip:
		set_tool("")
		return
	gunship_strip = o
	if tool == "gunship_orbit":
		tool_changed.emit(tool)
	else:
		set_tool("gunship_orbit")


## Every airstrip origin the UI knows (max 1 by contract, kept general): state["airstrip_cells"], the
## gunship's strip and the strips built through this controller, each checked with get_cell_info.
func airstrips(s: Dictionary) -> Array:
	var seen := {}
	for c in s.get("airstrip_cells", []):
		seen[Vector2i(c)] = true
	var g: Variant = s.get("gunship", {})
	if g is Dictionary and (g as Dictionary).has("cell"):
		seen[Vector2i(g.cell)] = true
	for c in known_strips:
		seen[c] = true
	var out: Array = []
	for c in seen:
		var info: Dictionary = world.call("get_cell_info", c)
		if str(info.get("structure", "")) == "airstrip":
			var o := Vector2i(info.get("origin", c))
			if not out.has(o):
				out.append(o)
		else:
			known_strips.erase(c)
	out.sort_custom(func(a: Vector2i, b: Vector2i) -> bool: return a.y < b.y or (a.y == b.y and a.x < b.x))
	return out


## The gunship of the strip at `strip` (get_cell_info().gunship: {} when the strip is empty).
func gunship_for(strip: Vector2i) -> Dictionary:
	if strip.x < 0 or world == null:
		return {}
	var g: Variant = world.call("get_cell_info", strip).get("gunship", {})
	return g if g is Dictionary else {}


## Gives `order` ("orbit" needs a point, "return") to the gunship of `strip`, reporting like a click tool.
func order_gunship(strip: Vector2i, order: String, x := -1.0, y := -1.0) -> bool:
	if world == null or not world.has_method("gunship_order"):
		return false
	var res: Variant = world.call("gunship_order", strip, order, x, y)
	var r: Dictionary = res if res is Dictionary else {"ok": bool(res)}
	if bool(r.get("ok", false)):
		action_result.emit({"ok": true, "key": "TOAST_GUNSHIP_ORBIT" if order == "orbit" else "TOAST_GUNSHIP_RETURN",
				"eta": float(r.get("eta", -1.0))})
		if order == "orbit":
			gunship_last_target[strip] = ground_point(x, y)
		return true
	action_result.emit({"ok": false, "key": Catalog.gunship_reason(str(r.get("reason", ""))), "requires": str(r.get("requires", ""))})
	return false


## Requests the Spectre gunship for the strip at `strip` (400 CP).
func request_gunship(strip: Vector2i) -> bool:
	if world == null or not world.has_method("request_gunship"):
		return false
	var res: Variant = world.call("request_gunship", strip)
	var r: Dictionary = res if res is Dictionary else {"ok": bool(res)}
	if bool(r.get("ok", false)):
		action_result.emit({"ok": true, "key": "TOAST_GUNSHIP_REQUESTED", "eta": float(r.get("eta", -1.0)),
				"cost": int(r.get("cost", Catalog.GUNSHIP_CP))})
		return true
	action_result.emit({"ok": false, "key": Catalog.gunship_reason(str(r.get("reason", ""))), "requires": str(r.get("requires", ""))})
	return false


## Where the gunship of a strip is on the ground plane (its x/y, else the strip centre).
func _gunship_ground(g: Dictionary, fallback: Vector3) -> Vector3:
	if g.is_empty():
		return fallback
	return ground_point(float(g.get("x", fallback.x)), float(g.get("y", fallback.z)))


## What "Orbit area" on the point under `cell` would do, from DPWorld.can_gunship_order(): ok / reason /
## eta, plus what the preview draws (strip centre, where the gunship is, the point, ammo).
func gunship_preview(cell: Vector2i) -> Dictionary:
	var p := _hover_point()
	var r: Dictionary = {}
	if cell.x < 0:
		r = {"ok": false, "reason": "ERR_OFF_MAP"}
	elif world.has_method("can_gunship_order"):
		r = world.call("can_gunship_order", gunship_strip, "orbit", p.x, p.z)
	else:
		r = {"ok": false, "reason": "ERR_GUNSHIP_REFUSED"}
	var info: Dictionary = world.call("get_cell_info", gunship_strip) if gunship_strip.x >= 0 else {}
	var strip := footprint_centre(info) if not info.is_empty() else p
	var g := gunship_for(gunship_strip)
	var from := _gunship_ground(g, strip)
	var eta := float(r.get("eta", -1.0))
	if eta < 0.0:
		eta = maxf(0.0, Vector2(p.x - from.x, p.z - from.z).length() - Catalog.GUNSHIP_ORBIT_M) / Catalog.GUNSHIP_SPEED_MS
	var ok := bool(r.get("ok", false))
	var ammo: Dictionary = g.get("ammo", {}) if g.get("ammo", {}) is Dictionary else {}
	return {"valid": ok, "reason": "" if ok else Catalog.gunship_reason(str(r.get("reason", ""))),
		"requires": str(r.get("requires", "")), "cost": 0, "count": 1, "eta": eta, "point": p, "strip": strip,
		"strip_info": info, "from": from, "ammo": ammo}


## Small chevrons along a ring, pointing the way the gunship flies (counter-clockwise seen from above:
## the guns on its left side look at the centre).
func _orbit_chevrons(centre: Vector3, radius: float, col: Color, n := 8) -> void:
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var y := centre.y + 0.2
	for k in n:
		var a := TAU * (k + 0.5) / float(n)
		var on := Vector3(centre.x + cos(a) * radius, y, centre.z + sin(a) * radius)
		var fwd := Vector3(sin(a), 0, -cos(a))  # d/d(-a) of (cos a, sin a): counter-clockwise from above
		var side := Vector3(cos(a), 0, sin(a))
		_mesh.surface_add_vertex(on + fwd * 5.0)
		_mesh.surface_add_vertex(on - fwd * 2.5 + side * 3.4)
		_mesh.surface_add_vertex(on - fwd * 2.5 - side * 3.4)
	_mesh.surface_end()


## The orbit order under the cursor: the strip outlined, a dashed line from the strip (or the gunship in
## the air) to where it joins the orbit, the 110 m target zone (faint disc + ring), the 140 m orbit
## (dashed, with flight-direction chevrons) and the centre mark. Red when refused.
func _draw_gunship_target(gp: Dictionary) -> void:
	var sinfo: Dictionary = gp.strip_info
	if not sinfo.is_empty():
		_cells_outline(_result_cells(sinfo, [gunship_strip]), Color(T.ACCENT, 0.9))
	if _hover.x < 0:
		return
	var valid: bool = gp.valid
	var p: Vector3 = gp.point
	var from: Vector3 = gp.from
	var to := Vector2(p.x - from.x, p.z - from.z)
	var join := p
	if to.length() > Catalog.GUNSHIP_ORBIT_M:
		var d := to.normalized()
		join = Vector3(p.x - d.x * Catalog.GUNSHIP_ORBIT_M, p.y, p.z - d.y * Catalog.GUNSHIP_ORBIT_M)
	_ring(from, 3.0, Color(T.ACCENT, 1.0), 20)
	_route_dash(from, join, _tint(valid, 0.9), 0.9, 6.0)
	_disc(p, Catalog.GUNSHIP_ZONE_M, _tint(valid, 0.11))
	_band_ring(p, Catalog.GUNSHIP_ZONE_M, _tint(valid, 0.7), 1.0, 160)
	_dash_ring(p, Catalog.GUNSHIP_ORBIT_M, _tint(valid, 0.95), 1.6, 40)
	_orbit_chevrons(p, Catalog.GUNSHIP_ORBIT_M, _tint(valid, 0.95))
	_ring(p, 2.5, _tint(valid, 1.0), 20)
	_ring(p, 6.0, _tint(valid, 0.6), 24)


## Selected airstrip: where the gunship is and what it does (dashed line out or home, the orbit and
## the target zone on station, rings where rounds are about to land).
func _draw_gunship_selection(info: Dictionary) -> void:
	var strip := footprint_centre(info)
	var gv: Variant = info.get("gunship", {})
	if not (gv is Dictionary) or (gv as Dictionary).is_empty():
		return
	var g: Dictionary = gv
	var st := str(g.get("state", ""))
	var at := _gunship_ground(g, strip)
	_ring(at, 3.0, Color(T.ACCENT, 1.0), 20)
	if not (st in Catalog.HELI_AIR_STATES or st == "inbound"):
		return
	if st == "inbound" or st == "returning":
		_route_dash(at, strip, Color(T.ACCENT, 0.8), 0.6, 4.0)
		return
	var t := ground_point(float(g.get("tx", strip.x)), float(g.get("ty", strip.z)))
	if st == "outbound":
		_route_dash(at, t, Color(T.ACCENT, 0.8), 0.6, 4.0)
	_disc(t, Catalog.GUNSHIP_ZONE_M, Color(T.ACCENT, 0.07))
	_band_ring(t, Catalog.GUNSHIP_ZONE_M, Color(T.ACCENT, 0.55), 1.0, 160)
	_dash_ring(t, Catalog.GUNSHIP_ORBIT_M, Color(T.ACCENT, 0.85), 1.4, 40)
	_orbit_chevrons(t, Catalog.GUNSHIP_ORBIT_M, Color(T.ACCENT, 0.85))
	if world.has_method("get_state") and st == "on_station":
		var radius := {"g25": 2.5, "g40": 3.0, "h105": 7.0}
		for sh in _state_cache_shells():
			var w := str(sh.get("weapon", "g25"))
			_ring(ground_point(float(sh.get("x", 0.0)), float(sh.get("y", 0.0))), float(radius.get(w, 2.5)),
					Color(T.DANGER, 0.9), 20)


var _shell_cache := {"t": -1, "shells": []}


## get_state()["gunship_shells"], read at most ten times a second (get_state is a big dictionary).
func _state_cache_shells() -> Array:
	var now := Time.get_ticks_msec()
	if now - int(_shell_cache.t) > 100:
		var s: Dictionary = world.call("get_state")
		_shell_cache = {"t": now, "shells": s.get("gunship_shells", [])}
	return _shell_cache.shells


## Runway markings on the airstrip ghost: centreline dashes, threshold bars at both ends and the apron
## (where the gunship parks, the end the rotation faces) as a solid block with a nose chevron.
func _draw_runway_marks(cells: Array, rot: int, valid: bool) -> void:
	if cells.is_empty():
		return
	var mn := Vector2i(1000000, 1000000)
	var mx := Vector2i(-1000000, -1000000)
	for c in cells:
		mn = Vector2i(mini(mn.x, c.x), mini(mn.y, c.y))
		mx = Vector2i(maxi(mx.x, c.x), maxi(mx.y, c.y))
	var a: Vector3 = world.call("cell_to_world", mn)
	var b: Vector3 = world.call("cell_to_world", mx)
	var y := maxf(a.y, b.y) + 0.18
	var centre := Vector3((a.x + b.x) * 0.5, y, (a.z + b.z) * 0.5)
	var dir := rotation_dir(rot - rot % 2)  # towards the apron
	var side := Vector3(-dir.z, 0, dir.x)
	var half_len := (absf(b.x - a.x) * absf(dir.x) + absf(b.z - a.z) * absf(dir.z)) * 0.5 + CELL_M * 0.5
	var half_w := (absf(b.x - a.x) * absf(side.x) + absf(b.z - a.z) * absf(side.z)) * 0.5 + CELL_M * 0.5
	var line := Color(T.TEXT, 0.95) if valid else Color(T.DANGER, 0.9)
	var quad := func(c: Vector3, along: float, across: float) -> void:
		var p0 := c - dir * along - side * across
		var p1 := c + dir * along - side * across
		var p2 := c + dir * along + side * across
		var p3 := c - dir * along + side * across
		for v in [p0, p1, p2, p0, p2, p3]:
			_mesh.surface_add_vertex(v)
	# One surface, in paint order (transparent surfaces of one mesh are not sorted reliably).
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	if valid:
		# Asphalt under the marks: reads as a runway on sunlit grass, and the white marks show on it.
		_mesh.surface_set_color(Color(T.BG, 0.55))
		quad.call(centre - Vector3(0, 0.01, 0), half_len - 0.3, half_w - 0.3)
	# Apron: tinted block where the gunship parks (the end the rotation faces).
	var apron := centre + dir * (half_len - 5.0)
	_mesh.surface_set_color(Color(T.ACCENT, 0.55) if valid else _tint(false, 0.5))
	quad.call(apron, 4.0, half_w - 0.4)
	_mesh.surface_set_color(line)
	# Centreline dashes (3 m dash, 3 m gap) between the thresholds.
	var k := -half_len + 12.0
	while k < half_len - 14.0:
		quad.call(centre + dir * (k + 1.5), 1.5, 0.18)
		k += 6.0
	# Threshold bars at the far end (touchdown) and before the apron.
	for end in [-1.0, 1.0]:
		var e: Vector3 = centre + dir * (end * (half_len - (3.0 if end < 0.0 else 12.0)))
		for i in 4:
			quad.call(e + side * (-half_w + 1.6 + i * (half_w * 2.0 - 3.2) / 3.0), 1.6, 0.3)
	# The parked gunship's nose chevron on the apron, pointing down the strip.
	_mesh.surface_add_vertex(apron - dir * 3.2 + Vector3(0, 0.02, 0))
	_mesh.surface_add_vertex(apron + dir * 1.6 + side * 2.0 + Vector3(0, 0.02, 0))
	_mesh.surface_add_vertex(apron + dir * 1.6 - side * 2.0 + Vector3(0, 0.02, 0))
	_mesh.surface_end()


func _call_gunship() -> void:
	var gp := gunship_preview(_hover)
	if not bool(gp.valid):
		action_result.emit({"ok": false, "key": str(gp.reason), "requires": str(gp.requires)})
		return
	var p: Vector3 = gp.point
	if order_gunship(gunship_strip, "orbit", p.x, p.z):
		set_tool("")
