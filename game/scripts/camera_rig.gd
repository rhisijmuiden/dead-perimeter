extends Node3D
## Angled top-down camera (GDD §2): fixed ~52° pitch, smooth pan and zoom,
## 90° rotation steps, clamped to the map. Owns its Camera3D child.

@export var pitch_deg := 52.0
@export var fov := 32.0
@export var min_distance := 22.0
@export var max_distance := 170.0
@export var start_distance := 75.0
@export var pan_speed := 0.9          # screen-heights per second, scaled by zoom
@export var edge_margin_px := 6
@export var smoothing := 12.0         # higher = snappier

var camera: Camera3D
var world: Node = null

var _focus := Vector3.ZERO
var _focus_target := Vector3.ZERO
var _distance := 75.0
var _distance_target := 75.0
var _yaw := deg_to_rad(45.0)
var _yaw_target := deg_to_rad(45.0)
var _dragging := false
var _drag_anchor := Vector3.ZERO
var _bounds := Rect2(0, 0, 512, 512)
var _has_shake := false  # FX: world provides get_camera_shake()
var _shake_t := 0.0


func _ready() -> void:
	camera = Camera3D.new()
	camera.name = "Camera"
	camera.fov = fov
	camera.near = 0.5
	camera.far = 900.0
	add_child(camera)
	camera.make_current()
	_distance = start_distance
	_distance_target = start_distance
	_apply()


## Called by game.gd once the world exists.
func setup(p_world: Node) -> void:
	world = p_world
	var size: Vector2i = world.call("get_map_size")
	_bounds = Rect2(0, 0, size.x * 2.0, size.y * 2.0)
	_has_shake = world.has_method("get_camera_shake")


func focus_on(pos: Vector3, instant := false) -> void:
	_focus_target = _clamp(Vector3(pos.x, 0.0, pos.z))
	if instant:
		_focus = _focus_target
		_apply()


func get_yaw() -> float:
	return _yaw


func _unhandled_input(event: InputEvent) -> void:
	if event.is_action_pressed("cam_zoom_in"):
		_distance_target = maxf(min_distance, _distance_target * 0.86)
	elif event.is_action_pressed("cam_zoom_out"):
		_distance_target = minf(max_distance, _distance_target / 0.86)
	elif event.is_action_pressed("cam_rotate_left", false, true):
		_yaw_target -= PI / 2.0
	elif event.is_action_pressed("cam_rotate_right", false, true):
		_yaw_target += PI / 2.0
	elif event.is_action_pressed("cam_drag"):
		var p = ground_point(get_viewport().get_mouse_position())
		if p != null:
			_dragging = true
			_drag_anchor = p
	elif event.is_action_released("cam_drag"):
		_dragging = false
	elif event is InputEventMouseMotion and _dragging:
		# Keep the grabbed ground point under the cursor.
		var p = ground_point(event.position)
		if p != null:
			var d: Vector3 = _drag_anchor - p
			_focus_target = _clamp(_focus_target + Vector3(d.x, 0, d.z))
			_focus = _clamp(_focus + Vector3(d.x, 0, d.z))
			_apply()


func _process(delta: float) -> void:
	var input := Vector2(
		Input.get_axis("cam_pan_left", "cam_pan_right"),
		Input.get_axis("cam_pan_up", "cam_pan_down"))
	if Settings.edge_scroll and not _dragging and DisplayServer.window_is_focused():
		var vp := get_viewport()
		var m := vp.get_mouse_position()
		var sz := vp.get_visible_rect().size
		if Rect2(Vector2.ZERO, sz).has_point(m):
			if m.x <= edge_margin_px: input.x -= 1.0
			elif m.x >= sz.x - edge_margin_px: input.x += 1.0
			if m.y <= edge_margin_px: input.y -= 1.0
			elif m.y >= sz.y - edge_margin_px: input.y += 1.0
	if input != Vector2.ZERO:
		input = input.limit_length(1.0)
		var right := Vector3(cos(_yaw), 0, -sin(_yaw))
		var fwd := Vector3(-sin(_yaw), 0, -cos(_yaw))
		var speed := pan_speed * _distance * 1.1
		_focus_target = _clamp(_focus_target + (right * input.x - fwd * input.y) * speed * delta)

	_focus_target = _clamp(_focus_target)  # zooming out tightens the clamp
	var k := 1.0 - exp(-smoothing * delta)
	_focus = _focus.lerp(_focus_target, k)
	_distance = lerpf(_distance, _distance_target, k)
	_yaw = lerpf(_yaw, _yaw_target, k)
	_apply()
	_apply_shake(delta)


## FX: explosions nudge the camera a little (DPWorld.get_camera_shake(), 0..1, decays by
## itself; scaled with zoom). Off with Settings.reduce_motion. _apply() resets the offset.
func _apply_shake(delta: float) -> void:
	if not _has_shake or Settings.reduce_motion or camera == null:
		return
	var s: float = world.call("get_camera_shake")
	if s <= 0.001:
		return
	_shake_t += delta
	var k := s * s * _distance * 0.012
	var n := Vector3(sin(_shake_t * 37.0) + 0.5 * sin(_shake_t * 61.0), cos(_shake_t * 43.0) + 0.5 * sin(_shake_t * 53.0), 0.0)
	camera.position += camera.basis * n * k


func _apply() -> void:
	if camera == null:
		return
	var p := deg_to_rad(pitch_deg)
	var offset := Vector3(0, sin(p), cos(p)) * _distance
	offset = offset.rotated(Vector3.UP, _yaw)
	position = _focus
	camera.position = offset
	camera.look_at(global_position, Vector3.UP)


## Keeps the focus inside the map, inset by part of the visible ground half-width at the
## current zoom so the map edge never fills half the screen.
func _clamp(v: Vector3) -> Vector3:
	var half_w := _distance_target * tan(deg_to_rad(fov) * 0.5) * 1.78
	var inset := minf(half_w * 0.6, minf(_bounds.size.x, _bounds.size.y) * 0.5 - 1.0)
	var r := _bounds.grow(-inset)
	return Vector3(clampf(v.x, r.position.x, r.end.x), v.y, clampf(v.z, r.position.y, r.end.y))


## Ground point under a screen position. Uses the world's terrain height at the hit
## cell (two refinement steps), so no physics colliders are needed.
func ground_point(screen_pos: Vector2) -> Variant:
	if camera == null:
		return null
	var origin := camera.project_ray_origin(screen_pos)
	var dir := camera.project_ray_normal(screen_pos)
	if absf(dir.y) < 0.0001:
		return null
	var h := 0.0
	var hit := Vector3.ZERO
	for i in 3:
		var t := (h - origin.y) / dir.y
		if t < 0.0:
			return null
		hit = origin + dir * t
		if world == null:
			break
		var cell: Vector2i = world.call("world_to_cell", hit)
		if cell.x < 0:
			break
		h = (world.call("cell_to_world", cell) as Vector3).y
	return hit
