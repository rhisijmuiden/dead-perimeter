extends Control
## Overview map, bottom left: the whole map north-up (terrain, roads, buildings, walls from
## DPWorld.get_minimap_image), with live layers on top: radar / sensor contacts (Flare), squads
## and vehicles (Sodium, the selected one ringed in Bone), drones (Moonlight) and the camera's
## view on the ground. Petrol stations are small squares (Sodium once claimed, hollow when empty).
## The coal plant is a chimney sign, the old high-voltage line a thin line (Flare where a pylon is down).
##
## Mouse: left-click or drag moves the camera there; with a point tool on (send drone, move
## aerostat, air support, guard, vehicle orders) a left-click uses it on that spot. Right-click
## orders the selected unit: a squad mans the wall or guards (the quick order), a vehicle drives
## there, a selected drone station sends its drone to look.

const T := preload("res://ui/tokens.gd")
const CELL_M := 2.0
const SIZE := 232.0
const POLL_S := 0.25

var world: Node = null
var build: Node = null
var rig: Node3D = null

var _tex: ImageTexture = null
var _version := -1
var _map := Vector2i(1, 1)    # map size in cells
var _contacts: Array = []
var _drones: Array = []
var _stations: Array = []
var _plant := {}
var _pylons: Array = []
var _poll := 0.0
var _dragging := false


func _init() -> void:
	custom_minimum_size = Vector2(SIZE, SIZE)
	mouse_filter = Control.MOUSE_FILTER_STOP
	clip_contents = true
	tooltip_text = "MINIMAP_TIP"


func setup(p_world: Node, p_build: Node, p_rig: Node3D) -> void:
	world = p_world
	build = p_build
	rig = p_rig


func _process(delta: float) -> void:
	if world == null or not is_visible_in_tree():
		return
	_poll -= delta
	if _poll > 0.0:
		return
	_poll = POLL_S
	if world.has_method("get_minimap_version"):
		var v: int = world.call("get_minimap_version")
		if v != _version or _tex == null:
			_version = v
			var img: Image = world.call("get_minimap_image")
			if img != null:
				_map = img.get_size()
				if _tex == null or Vector2i(_tex.get_size()) != _map:
					_tex = ImageTexture.create_from_image(img)
				else:
					_tex.update(img)
	_contacts = world.call("get_contacts") if world.has_method("get_contacts") else []
	_drones = world.call("get_drones") if world.has_method("get_drones") else []
	_stations = world.call("get_petrol_stations") if world.has_method("get_petrol_stations") else []
	_plant = world.call("get_coal_plant") if world.has_method("get_coal_plant") else {}
	_pylons = world.call("get_old_pylons") if world.has_method("get_old_pylons") else []
	queue_redraw()


# --- coordinates ---------------------------------------------------------------------

## Core metres (x, y) -> local pixel.
func _px(x: float, y: float) -> Vector2:
	return Vector2(x / (_map.x * CELL_M), y / (_map.y * CELL_M)) * size


func _wpx(p: Vector3) -> Vector2:
	return _px(p.x, p.z)


## Local pixel -> map cell.
func _cell(local: Vector2) -> Vector2i:
	var c := Vector2i(floori(local.x / size.x * _map.x), floori(local.y / size.y * _map.y))
	return Vector2i(clampi(c.x, 0, _map.x - 1), clampi(c.y, 0, _map.y - 1))


# --- input ---------------------------------------------------------------------------

func _gui_input(event: InputEvent) -> void:
	if world == null or build == null:
		return
	if event is InputEventMouseMotion:
		build.map_hover = _cell(event.position)
		if _dragging:
			_look_at(build.map_hover)
		accept_event()
	elif event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		build.map_hover = _cell(mb.position)
		if mb.button_index == MOUSE_BUTTON_LEFT:
			if mb.pressed:
				if not build.minimap_primary(build.map_hover):
					_dragging = true
					_look_at(build.map_hover)
			else:
				_dragging = false
			accept_event()
		elif mb.button_index == MOUSE_BUTTON_RIGHT and mb.pressed:
			if not build.minimap_secondary(build.map_hover):
				_look_at(build.map_hover)
			accept_event()


func _notification(what: int) -> void:
	if what == NOTIFICATION_MOUSE_EXIT:
		_dragging = false
		if build:
			build.map_hover = Vector2i(-1, -1)


func _look_at(c: Vector2i) -> void:
	if rig and rig.has_method("focus_on"):
		rig.focus_on(world.call("cell_to_world", c))


# --- drawing -------------------------------------------------------------------------

func _draw() -> void:
	var r := Rect2(Vector2.ZERO, size)
	draw_rect(r, T.BG)
	if _tex:
		draw_texture_rect(_tex, r, false)
	if world == null:
		return
	# Command post: a small Sodium diamond, the anchor the eye looks for first.
	if world.has_method("get_command_post_cell"):
		var cp: Vector2i = world.call("get_command_post_cell")
		if cp.x >= 0:
			var c := _px((cp.x + 0.5) * CELL_M, (cp.y + 0.5) * CELL_M)
			draw_colored_polygon(PackedVector2Array([c + Vector2(0, -5), c + Vector2(5, 0), c + Vector2(0, 5), c + Vector2(-5, 0)]), T.ACCENT)
			draw_polyline(PackedVector2Array([c + Vector2(0, -5), c + Vector2(5, 0), c + Vector2(0, 5), c + Vector2(-5, 0), c + Vector2(0, -5)]), T.BG, 1.0, true)
	# The old high-voltage line and the coal plant it comes from.
	if not _plant.is_empty():
		var at := _px(float(_plant.x), float(_plant.y))
		var prev := at
		for o in _pylons:
			var p := _px(float(o.x), float(o.y))
			draw_line(prev, p, Color(T.TEXT, 0.35), 1.0, true)
			prev = p
		for o in _pylons:
			var p := _px(float(o.x), float(o.y))
			if bool(o.standing):
				draw_circle(p, 1.6, T.TEXT)
			else:
				draw_line(p + Vector2(-2.5, -2.5), p + Vector2(2.5, 2.5), T.DANGER, 1.5)
				draw_line(p + Vector2(-2.5, 2.5), p + Vector2(2.5, -2.5), T.DANGER, 1.5)
		var col: Color = T.ACCENT if bool(_plant.held) else (T.DANGER if int(_plant.dead) > 0 else T.TEXT)
		draw_rect(Rect2(at - Vector2(7, 7), Vector2(14, 14)), Color(T.BG, 0.9))
		draw_rect(Rect2(at + Vector2(-5, -1), Vector2(10, 6)), col)
		draw_rect(Rect2(at + Vector2(-4, -6), Vector2(3, 5)), col)
		if bool(_plant.on):
			draw_circle(at + Vector2(2.5, -4), 2.0, T.TEXT)
	# Petrol stations: a square on a dark plate. Sodium = claimed, Bone = still to claim, hollow = empty.
	for st in _stations:
		var p := _px(float(st.get("x", 0.0)), float(st.get("y", 0.0)))
		var box := Rect2(p - Vector2(3.5, 3.5), Vector2(7, 7))
		var col: Color = T.ACCENT if bool(st.get("claimed", false)) else T.TEXT
		draw_rect(box.grow(1.5), Color(T.BG, 0.9))
		if float(st.get("fuel", 0.0)) <= 0.0:
			draw_rect(box, T.TEXT_MUTED, false, 1.0)
		else:
			draw_rect(box, col, false, 1.5)
			draw_rect(Rect2(p - Vector2(1.2, 1.2), Vector2(2.4, 2.4)), col)
	# Contacts: radar / sensor / sighted groups of the dead. Roaming hordes get a heavier ring.
	for c in _contacts:
		if not (c is Dictionary):
			continue
		var p := _px(float(c.get("x", 0.0)), float(c.get("y", 0.0)))
		var rad := maxf(2.5, float(c.get("radius_m", 10.0)) / (_map.x * CELL_M) * size.x)
		var fresh := clampf(1.0 - float(c.get("age_s", 0.0)) / 120.0, 0.35, 1.0)
		draw_circle(p, rad, Color(T.DANGER, 0.22 * fresh))
		draw_arc(p, rad, 0.0, TAU, 24, Color(T.DANGER, 0.9 * fresh), 2.0 if bool(c.get("roaming", false)) else 1.0, true)
	# Drones.
	for d in _drones:
		if d is Dictionary and str(d.get("state", "docked")) != "docked":
			var p := _px(float(d.get("x", 0.0)), float(d.get("y", 0.0)))
			draw_circle(p, 2.0, T.INFO)
	# Vehicles.
	var sel_v: int = build.selected_vehicle
	for v in build.vehicles:
		if not (v is Dictionary) or str(v.get("state", "")) == "destroyed":
			continue
		var p := _px(float(v.get("x", 0.0)), float(v.get("y", 0.0)))
		var s := 3.0 if str(v.get("class", "")) == "heavy" else 2.5
		if str(v.get("post", "")) == "up":  # an outpost: a mast in its radar circle, Flare once the dead found it
			var hunted := int(v.get("hunters", 0)) > 0
			draw_arc(p, float(v.get("radar_range", 100.0)) / (_map.x * CELL_M) * size.x, 0.0, TAU, 40, Color(T.ACCENT, 0.45), 1.0, true)
			draw_colored_polygon(PackedVector2Array([p + Vector2(0, -5), p + Vector2(4.5, 3.5), p + Vector2(-4.5, 3.5)]), T.DANGER if hunted else T.ACCENT)
		else:
			draw_rect(Rect2(p - Vector2(s, s), Vector2(s, s) * 2.0), T.ACCENT)
		if int(v.get("id", -1)) == sel_v:
			draw_arc(p, 6.0, 0.0, TAU, 16, T.TEXT, 1.5, true)
	# Squads: one dot per squad at the centre of its soldiers.
	var sel_s: int = build.selected_squad
	for sq in build.squads:
		var sum := Vector3.ZERO
		var n := 0
		for so in sq.get("soldiers", []):
			if so is Dictionary and so.has("pos"):
				sum += so.pos
				n += 1
		if n == 0:
			continue
		var p := _wpx(sum / n)
		draw_circle(p, 2.5, T.ACCENT)
		if int(sq.get("id", -1)) == sel_s:
			draw_arc(p, 6.0, 0.0, TAU, 16, T.TEXT, 1.5, true)
	_draw_view()
	draw_rect(r, T.PLATE_EDGE, false, 1.0)


## The camera's view on the ground: the four screen corners projected, or a cross at the centre
## when the top corners look past the horizon.
func _draw_view() -> void:
	if rig == null or not rig.has_method("ground_point"):
		return
	var vs := get_viewport().get_visible_rect().size
	var pts := PackedVector2Array()
	for sp in [Vector2(0, 0), Vector2(vs.x, 0), vs, Vector2(0, vs.y)]:
		var g: Variant = rig.ground_point(sp)
		if g == null:
			pts.clear()
			break
		pts.append(_wpx(g))
	if pts.size() == 4:
		pts.append(pts[0])
		draw_polyline(pts, Color(T.TEXT, 0.85), 1.0, true)
	else:
		var c: Variant = rig.ground_point(vs * 0.5)
		if c != null:
			var p := _wpx(c)
			draw_line(p - Vector2(5, 0), p + Vector2(5, 0), T.TEXT, 1.0)
			draw_line(p - Vector2(0, 5), p + Vector2(0, 5), T.TEXT, 1.0)
