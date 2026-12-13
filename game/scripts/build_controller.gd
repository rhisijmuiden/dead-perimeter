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


func select(cell: Vector2i) -> void:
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
		if tool == "" and selected.x >= 0:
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
	if selected.x >= 0:
		select(Vector2i(-1, -1))
		return true
	return false


func _on_primary_pressed() -> void:
	if _hover.x < 0:
		return
	match tool:
		"":
			select(_hover)
		"wall":
			_drag_from = _hover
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
				action_result.emit({"ok": false, "key": str(r.get("reason", "ERR_NOT_BUILDABLE"))})


func _on_primary_released() -> void:
	if tool != "wall" or _drag_from.x < 0:
		return
	var to := _hover if _hover.x >= 0 else _drag_from
	var p: Dictionary = world.call("preview_wall_line", _drag_from, to)
	var built: int = world.call("build_wall_line", _drag_from, to)
	if built > 0:
		action_result.emit({"ok": true, "key": "TOAST_BUILT", "cost": int(p.get("cost", 0))})
	else:
		action_result.emit({"ok": false, "key": _wall_reason(p)})
	_drag_from = Vector2i(-1, -1)


func _wall_reason(p: Dictionary) -> String:
	if str(p.get("reason", "")) != "":
		return str(p.reason)
	var state: Dictionary = world.call("get_state")
	if int(p.get("cost", 0)) > int(state.get("materials", 0)):
		return "ERR_NO_MATERIALS"
	return "ERR_NOT_BUILDABLE"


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
	_mesh.clear_surfaces()
	_draw_preview()
	if power_overlay or category == 1 or Catalog.category_of(tool) == 1:
		_draw_power()
	if selected.x >= 0:
		_draw_selection()


func _draw_preview() -> void:
	if tool == "":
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
		"wall":
			var from := _drag_from if _drag_from.x >= 0 else _hover
			var to := _hover if _hover.x >= 0 else from
			var p: Dictionary = world.call("preview_wall_line", from, to)
			var cells: Array = []
			for v in p.get("cells", PackedVector2Array()):
				cells.append(Vector2i(v))
			var valid: bool = p.get("valid", false)
			_cells_fill(cells, _tint(valid))
			info.merge({"valid": valid, "cost": int(p.get("cost", 0)), "count": cells.size(),
					"reason": "" if valid else _wall_reason(p)})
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
					"size": Catalog.size_of(tool, rotation_step)})
		_:
			var r: Dictionary = world.call("can_place", tool, _hover, rotation_step)
			var valid: bool = r.get("valid", false)
			_cells_fill([_hover], _tint(valid))
			_direction_tick(_hover, rotation_step, _tint(valid, 0.95))
			if tool == "mg_nest":
				_draw_arc(world.call("get_mg_arc_preview", _hover, rotation_step), valid)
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
	if kind == "mg_nest":
		_draw_arc(world.call("get_mg_arc", selected), true)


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


func _tint(valid: bool, a := 0.38) -> Color:
	return Color(T.ACCENT, a) if valid else Color(T.DANGER, a)


func _y(cell: Vector2i) -> float:
	return (world.call("cell_to_world", cell) as Vector3).y + 0.12


func _cells_fill(cells: Array, col: Color, outline := true) -> void:
	if cells.is_empty():
		return
	_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		var y := w.y + 0.12
		var h := CELL_M * 0.46
		var a := Vector3(w.x - h, y, w.z - h)
		var b := Vector3(w.x + h, y, w.z - h)
		var cc := Vector3(w.x + h, y, w.z + h)
		var d := Vector3(w.x - h, y, w.z + h)
		for v in [a, b, cc, a, cc, d]:
			_mesh.surface_add_vertex(v)
	_mesh.surface_end()
	if outline:
		_cells_outline(cells, Color(col, 0.95))


func _cells_outline(cells: Array, col: Color) -> void:
	_mesh.surface_begin(Mesh.PRIMITIVE_LINES)
	_mesh.surface_set_color(col)
	for c in cells:
		var w: Vector3 = world.call("cell_to_world", c)
		var y := w.y + 0.14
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
		_mesh.surface_set_color(Color(col, 0.16))
		_mesh.surface_add_vertex(c)
		_mesh.surface_set_color(Color(col, 0.05))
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


func _ring(centre: Vector3, radius: float, col: Color) -> void:
	_mesh.surface_begin(Mesh.PRIMITIVE_LINE_STRIP)
	_mesh.surface_set_color(col)
	for i in 49:
		var a := TAU * i / 48.0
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
