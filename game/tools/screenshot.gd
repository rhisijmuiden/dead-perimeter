extends SceneTree
## Dev tool: renders a scene and saves a PNG, for visual checks without the editor.
##   xvfb-run -s "-screen 0 1920x1080x24" godot --path game --rendering-driver opengl3 \
##     --rendering-method gl_compatibility --script res://tools/screenshot.gd -- \
##     --scene=res://scenes/game.tscn --out=/tmp/shot.png [--locale=nl] [--demo=hud|night|pause|info|gameover]

var _args := {}
var _frame := 0
var _target := 90


func _initialize() -> void:
	for a in OS.get_cmdline_user_args():
		var kv := a.trim_prefix("--").split("=", true, 1)
		_args[kv[0]] = kv[1] if kv.size() > 1 else "1"
	_target = int(_args.get("frames", "90"))
	var settings := root.get_node_or_null("Settings")
	if settings:
		settings.edge_scroll = false
		settings.pending_seed = 4242
	change_scene_to_file(_args.get("scene", "res://scenes/main_menu.tscn"))


func _process(_delta: float) -> bool:
	_frame += 1
	if _frame == 2 and _args.has("locale"):
		root.get_node("Settings").set_locale(_args.locale)
	if _frame == 20 and _args.get("demo", "") in ["night", "build", "hud", "day", "dusk", "fight", "tower"]:
		_prepare(_args.demo)
	if _frame == _target - 12:
		_demo(_args.get("demo", ""))
	if _frame == _target - 20 and _args.has("mouse"):
		var p: PackedStringArray = _args.mouse.split(",")
		root.warp_mouse(Vector2(float(p[0]), float(p[1])))
	if _frame >= _target:
		var img := root.get_texture().get_image()
		img.save_png(_args.get("out", "/tmp/shot.png"))
		print("screenshot: saved ", _args.get("out", "/tmp/shot.png"))
		quit()
	return false


func _prepare(kind: String) -> void:
	var game := current_scene
	if game == null or not game.has_node("UI/HUD"):
		return
	_build_demo_base(game)
	var w: Node = game.world
	if kind == "dusk":
		w.skip_to_night()
		w.debug_advance(float(_args.get("advance", "0.5")))
		game._set_speed(1.0)
	elif kind == "fight":
		w.skip_to_night()
		w.debug_advance(40.0)
		w.debug_spawn_zombies(int(_args.get("count", "160")), 30.0, 55.0)
		w.debug_advance(float(_args.get("advance", "6")))
		game._set_speed(1.0)
	elif kind == "tower":
		# Close-up of the wall-mounted MG tower on the east wall firing over it at night.
		w.skip_to_night()
		w.debug_advance(40.0)
		w.debug_spawn_zombies(int(_args.get("count", "220")), float(_args.get("rmin", "30")), float(_args.get("rmax", "48")))
		w.debug_advance(float(_args.get("advance", "4")))
		game._set_speed(1.0)
		var mg: Vector2i = game.get_meta("demo_wall_mg")
		var rig: Node3D = game.get_node("CameraRig")
		rig.focus_on(w.cell_to_world(mg) + Vector3(5.0, 0, 1.0), true)
		rig._distance = float(_args.get("dist", "30"))
		rig._distance_target = rig._distance
		rig._yaw = deg_to_rad(float(_args.get("yaw", "-65")))
		rig._yaw_target = rig._yaw
		rig._apply()
	elif kind == "day":
		w.debug_advance(60.0)
	if kind == "night":
		game.world.skip_to_night()
		if game.world.has_method("debug_advance"):
			game.world.debug_advance(float(_args.get("advance", "25")))
		game._set_speed(1.0)


## Builds a small base through the public DPWorld API (works with the C++ world and the stub).
func _build_demo_base(game: Node) -> void:
	var w: Node = game.world
	var cp: Vector2i = game.find_command_post()
	var x0 := cp.x - 7
	var x1 := cp.x + 8
	var y0 := cp.y - 7
	var y1 := cp.y + 8
	w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	w.build_wall_line(Vector2i(x1, y0), Vector2i(x1, y1))
	w.build_wall_line(Vector2i(x1, y1), Vector2i(x0, y1))
	w.build_wall_line(Vector2i(x0, y1), Vector2i(x0, y0))
	w.place("gate", Vector2i(cp.x, y1), 0)
	w.place("generator", Vector2i(cp.x - 3, cp.y + 3), 0)
	w.place("pole", Vector2i(cp.x - 1, cp.y - 2), 0)
	w.place("pole", Vector2i(cp.x + 3, cp.y + 2), 0)
	w.place("mg_nest", Vector2i(cp.x, cp.y - 4), 0)
	w.place("mg_nest", Vector2i(x1, cp.y), 2)  # wall-mounted, facing east
	w.place("mg_nest", Vector2i(cp.x - 4, cp.y + 5), 5)
	game.set_meta("demo_mg", Vector2i(cp.x, cp.y - 4))
	game.set_meta("demo_wall_mg", Vector2i(x1, cp.y))


func _demo(kind: String) -> void:
	var game := current_scene
	if game == null or not game.has_node("UI/HUD"):
		if kind == "info" and game.has_method("_open_info"):
			game._open_info()
		return
	var hud = game.get_node("UI/HUD")
	var world = game.world
	match kind:
		"hud", "night", "fight":
			var st: Dictionary = world.get_state()
			if kind != "fight":
				hud._on_night_started(int(st.day), maxi(int(st.zombies_alive), 1))
			hud._on_structure_destroyed("pole", Vector2i(118, 131))
			hud._on_wall_breached(Vector2i(118, 120))
			game.build.power_overlay = true
			if _args.has("tool"):
				game.build.set_tool(_args.tool)
			else:
				game.build.select(game.get_meta("demo_mg", Vector2i(127, 123)))
		"build":
			game.build.set_tool(_args.get("tool", "mg_nest"))
		"pause":
			game._open_pause_menu()
		"info":
			game.info_screen.open()
		"gameover":
			world.debug_game_over()
