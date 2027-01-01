# Survivors and bodies in the real game (graphics phase 7 item 4): a field and a hand pump next to the
# command post so the survivors walk, idle and work; then MG nests are manned, a small horde walks
# into them and the killed walkers fall; then dusk (the walk home). Real game scene, public API.
#   VK_ICD_FILENAMES=/opt/lavapipe/lvp_icd.json DISPLAY=:97 godot --path game --rendering-driver vulkan \
#     --rendering-method forward_plus --fixed-fps 20 --resolution 1280x720 --audio-driver Dummy \
#     --script res://dev/survivor_game_shots.gd -- --out=/tmp/shots [--frames=6]
# Writes <out>/phase7_game_<view>_<n>.png.
extends SceneTree

var _out := "/tmp/survivor_shots"
var _frames_n := 6
var _w: Node3D = null
var _cam: Camera3D = null
var _cp := Vector2i.ZERO


func _initialize() -> void:
	var args := {}
	for a in OS.get_cmdline_user_args():
		var kv := a.trim_prefix("--").split("=", true, 1)
		args[kv[0]] = kv[1] if kv.size() > 1 else "1"
	_out = args.get("out", _out)
	_frames_n = int(args.get("frames", "6"))
	DirAccess.make_dir_recursive_absolute(_out)
	var settings := root.get_node_or_null("Settings")
	if settings:
		settings.edge_scroll = false
		settings.pending_seed = int(args.get("seed", "4242"))
		settings.fog_of_war = false
		settings.creative = false
		settings.locale = "en"
	change_scene_to_file("res://scenes/game.tscn")
	_run.call_deferred()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _place(id: String, near: Vector2i) -> Vector2i:
	for r in range(0, 12):
		for dy in range(-r, r + 1):
			for dx in range(-r, r + 1):
				var c := near + Vector2i(dx, dy)
				if _w.can_place(id, c, 0)["valid"] and _w.place(id, c, 0):
					return c
	print("SHOTS could not place ", id, " near ", near, ": ", _w.can_place(id, near, 0))
	return Vector2i(-1, -1)


func _look(focus: Vector3, dist: float, yaw_deg: float, pitch_deg: float) -> void:
	var p := deg_to_rad(pitch_deg)
	var y := deg_to_rad(yaw_deg)
	_cam.global_position = focus + Vector3(sin(y) * cos(p), sin(p), cos(y) * cos(p)) * dist
	_cam.look_at(focus, Vector3.UP)


func _shoot(view: String, n: int, step: int) -> void:
	for i in n:
		await _frames(step)
		root.get_viewport().get_texture().get_image().save_png("%s/phase7_game_%s_%d.png" % [_out, view, i])


func _run() -> void:
	await _frames(30)
	var game: Node = current_scene
	_w = game.world
	_w.set_unlimited_points(true)
	game.get_node("UI").visible = false
	game.build.visible = false
	_w.debug_add_materials(500000)
	_cp = _w.get_command_post_cell()
	_w.debug_complete_research("self_sufficiency")
	var field := _place("field", _cp + Vector2i(-6, 4))
	var pump := _place("hand_pump", _cp + Vector2i(4, 4))
	_w.debug_advance(40.0)
	_cam = Camera3D.new()
	_cam.fov = 35.0
	root.add_child(_cam)
	_cam.current = true
	var base: Vector3 = _w.cell_to_world(_cp)
	_look(base + Vector3(0, 0, 2), 24.0, 15.0, 40.0)
	await _shoot("base", _frames_n, 6)
	if field.x >= 0:
		_look(_w.cell_to_world(field) + Vector3(1, 0, 1), 11.0, 25.0, 35.0)
		await _shoot("field", _frames_n, 4)
	if pump.x >= 0:
		_look(_w.cell_to_world(pump), 8.0, 30.0, 30.0)
		await _shoot("pump", _frames_n, 3)
	# Walkers into two MG nests south of the post: they fall where they are hit.
	var n1 := _place("mg_nest", _cp + Vector2i(-3, 7))
	_place("mg_nest", _cp + Vector2i(3, 7))
	_w.debug_advance(45.0) # the gunners walk to their guns
	_w.debug_spawn_zombies(24, 16.0, 24.0)
	var south: Vector3 = _w.cell_to_world(n1 + Vector2i(3, 0))
	for k in 60:
		_w.debug_advance(0.5)
		await _frames(1)
		if _w.get_state().get("bodies", 0) >= 2:
			break
	_look(south, 22.0, 15.0, 48.0)
	await _shoot("falls", _frames_n * 2, 2)
	_w.debug_advance(8.0)
	await _frames(4)
	_look(south, 28.0, 15.0, 55.0)
	await _shoot("bodies", 1, 2)
	# Dusk: the walk home.
	_w.skip_to_night()
	await _frames(2)
	_look(base + Vector3(0, 0, 3), 18.0, 15.0, 40.0)
	await _shoot("dusk", _frames_n, 3)
	print("SHOTS DONE")
	quit(0)
