extends Node3D
## Build tools and world overlays: ghost preview, wall drag, placement, demolish,
## selection, MG firing arcs and the power overlay. Talks to DPWorld only through
## the contract in docs/ARCHITECTURE.md.

signal tool_changed(tool: String)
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

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const POLE_REACH_M := 12.0
const CELL_M := 2.0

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

## Last known gate states (cell -> open). get_cell_info has no "open" key yet; a new gate
## starts closed and toggle_gate() returns the new state.
var gate_open := {}
var _hover := Vector2i(-1, -1)
var _drag_from := Vector2i(-1, -1)
var _mesh := ImmediateMesh.new()
var _mi := MeshInstance3D.new()
var _mat := StandardMaterial3D.new()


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
	if tool != "" and not (tool in Catalog.SQUAD_TOOLS):
		select_squad(-1)
	if tool != "":
		select(Vector2i(-1, -1))
		var cat := Catalog.category_of(tool)
		if cat >= 0 and cat != category:
			category = cat
			category_changed.emit(category)
		# Footprints turn in 90° steps: keep the rotation on a quarter.
		if Catalog.is_multi(tool):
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
		set_tool(tools[slot - 1])


## Step 3d: selects a squad for orders (-1 = none). A squad and a structure are never selected
## together.
func select_squad(id: int) -> void:
	if id >= 0 and selected.x >= 0:
		select(Vector2i(-1, -1))
	if id < 0 and tool in Catalog.SQUAD_TOOLS:
		tool = ""
		_drag_from = Vector2i(-1, -1)
		tool_changed.emit(tool)
	if id == selected_squad:
		return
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
	selected = cell
	var info := {}
	if cell.x >= 0:
		info = world.call("get_cell_info", cell)
		if str(info.get("structure", "")) == "":
			selected = Vector2i(-1, -1)
			info = {}
	selection_changed.emit(selected, info)


func rotate_placement(dir := 1) -> void:
	rotation_step = posmod(rotation_step + dir * (2 if Catalog.is_multi(tool) else 1), 8)


func _unhandled_input(event: InputEvent) -> void:
	if world == null or hud_blocking:
		return
	for i in range(1, 6):
		if event.is_action_pressed("build_slot_%d" % i):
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
		if tool in Catalog.SQUAD_TOOLS or tool == "ciws":
			pass  # orders and the CIWS have no rotation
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
		if c.x >= 0 and str(world.call("get_cell_info", c).get("structure", "")) == "gate":
			var open: bool = toggle_gate(c)
			action_result.emit({"ok": true, "key": "TOAST_GATE_OPENED" if open else "TOAST_GATE_CLOSED"})
			if c == selected:
				select(selected)
	elif event.is_action_pressed("build_secondary"):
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


## Turns the selected MG nest one 45° step (free; DPWorld.rotate_structure). Returns success.
func rotate_selected(dir := 1) -> bool:
	if selected.x < 0 or not world.has_method("rotate_structure"):
		return false
	var info: Dictionary = world.call("get_cell_info", selected)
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
		return bool(info.open)
	return bool(gate_open.get(cell, false))


## Returns true when Esc was consumed (a tool or selection was cancelled).
func cancel() -> bool:
	if tool != "":
		set_tool("")
		return true
	if selected_squad >= 0:
		select_squad(-1)
		return true
	if selected.x >= 0:
		select(Vector2i(-1, -1))
		return true
	return false


func _on_primary_pressed() -> void:
	if tool == "":
		var sid := soldier_at(get_viewport().get_mouse_position())
		if sid >= 0:
			select_squad(sid)
			return
	if _hover.x < 0:
		return
	match tool:
		"":
			select(_hover)
		"wall", "upgrade", "man_wall":
			_drag_from = _hover
		"guard":
			_order_guard()
		"hq_bunker":
			_place_hq()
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
			else:
				action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_NOT_BUILDABLE")),
						"requires": str(r.get("requires", ""))})


func _on_primary_released() -> void:
	if tool == "man_wall" and _drag_from.x >= 0:
		_order_man_wall(_drag_from, _hover if _hover.x >= 0 else _drag_from)
		_drag_from = Vector2i(-1, -1)
		return
	if not (tool in Catalog.LINE_TOOLS) or _drag_from.x < 0:
		return
	var to := _hover if _hover.x >= 0 else _drag_from
	var tier := effective_tier()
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
	if not hud_blocking and vp.gui_get_hovered_control() == null:
		var p = rig.ground_point(vp.get_mouse_position())
		if p != null:
			_hover = world.call("world_to_cell", p)
	squads = world.call("get_squads") if world.has_method("get_squads") else []
	if selected_squad >= 0 and squad(selected_squad).is_empty():
		select_squad(-1)  # the squad is gone (all soldiers lost)
	_mesh.clear_surfaces()
	if selected_squad >= 0:
		_draw_squad(squad(selected_squad))
	if not highlight_cells.is_empty():
		_cells_fill(highlight_cells, Color(highlight_color, 0.42))
	_draw_preview()
	if power_overlay or category == 1 or Catalog.category_of(tool) == 1:
		_draw_power()
	if selected.x >= 0:
		_draw_selection()


func _draw_preview() -> void:
	if tool == "":
		var hs := soldier_at(get_viewport().get_mouse_position()) if not squads.is_empty() and not hud_blocking \
				and get_viewport().gui_get_hovered_control() == null else -1
		if hs >= 0:
			_draw_soldiers(squad(hs), Color(T.TEXT, 0.8))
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
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var tier := effective_tier()
			var p: Dictionary = world.call("preview_wall_line", from, to, tier)
			var cells: Array = []
			for v in p.get("cells", PackedVector2Array()):
				cells.append(Vector2i(v))
			var valid: bool = p.get("valid", false)
			# Valid lines take the tier's material colour, so T1 and T4 read differently.
			_cells_fill(cells, Color(Catalog.tier_color(tier), 0.6) if valid else _tint(false))
			info.merge({"valid": valid, "cost": int(p.get("cost", 0)), "count": cells.size(),
					"reason": "" if valid else _wall_reason(p), "tier": int(p.get("tier", tier)),
					"requires": "wall_t%d" % tier})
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
		_ when Catalog.is_multi(tool):
			var at := Catalog.anchor_for(tool, _hover, rotation_step)
			var r: Dictionary = world.call("can_place", tool, at, rotation_step)
			var valid: bool = r.get("valid", false)
			var cells := _result_cells(r, Catalog.footprint(tool, at, rotation_step))
			_footprint_ghost(cells, rotation_step, valid)
			info.merge({"valid": valid, "cost": int(r.get("cost", 0)), "count": 1, "reason": str(r.get("reason", "")),
					"size": Catalog.size_of(tool, rotation_step), "requires": str(r.get("requires", ""))})
		_:
			var r: Dictionary = world.call("can_place", tool, _hover, rotation_step)
			var valid: bool = r.get("valid", false)
			info.requires = str(r.get("requires", ""))
			_cells_fill([_hover], _tint(valid))
			if tool != "ciws":  # 360° / outward on a wall: no rotation to show
				_direction_tick(_hover, rotation_step, _tint(valid, 0.95))
			if tool == "mg_nest":
				_draw_arc(world.call("get_mg_arc_preview", _hover, rotation_step), valid)
			elif tool == "ciws":
				_draw_arc(ciws_arc_preview(_hover), valid)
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
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	var c := centre + Vector3(0, 0.13, 0)
	for i in 48:
		var a0 := TAU * i / 48.0
		var a1 := TAU * (i + 1) / 48.0
		_mesh.surface_add_vertex(c)
		_mesh.surface_add_vertex(c + Vector3(cos(a0) * radius, 0, sin(a0) * radius))
		_mesh.surface_add_vertex(c + Vector3(cos(a1) * radius, 0, sin(a1) * radius))
	_mesh.surface_end()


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
		var n := maxi(absi(d.x), absi(d.y))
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
