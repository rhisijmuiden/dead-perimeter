extends SceneTree
## Dev tool: renders a scene and saves a PNG, for visual checks without the editor.
##   xvfb-run -s "-screen 0 1920x1080x24" godot --path game --rendering-driver opengl3 \
##     --rendering-method gl_compatibility --script res://tools/screenshot.gd -- \
##     --scene=res://scenes/game.tscn --out=/tmp/shot.png [--locale=nl] [--demo=hud|night|pause|info|gameover]
##   Step 3a demos (work with the real core and with `--dp-stub`):
##     --demo=economy | base | power | build_food   (optional --night)

var _args := {}
var _frame := 0
var _target := 90
var _warp_to := Vector2(-1, -1)  # re-warped every frame until the shot (hover is read in _process)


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
	if _frame == 20 and _args.get("demo", "") in ["night", "build", "hud", "day", "dusk", "fight", "tower",
			"economy", "base", "power", "build_food"]:
		_prepare(_args.demo)
	if _frame == _target - 12:
		_demo(_args.get("demo", ""))
	if _frame == _target - 20 and _args.has("mouse"):
		var p: PackedStringArray = _args.mouse.split(",")
		root.warp_mouse(Vector2(float(p[0]), float(p[1])))
	if _warp_to.x >= 0:
		root.warp_mouse(_warp_to)
		var ev := InputEventMouseMotion.new()
		ev.position = _warp_to
		ev.global_position = _warp_to
		Input.parse_input_event(ev)
	if _frame >= _target:
		if _warp_to.x >= 0:
			print("demo: mouse ", root.get_mouse_position(), " hover cell ", current_scene.build._hover)
		var img := root.get_texture().get_image()
		img.save_png(_args.get("out", "/tmp/shot.png"))
		print("screenshot: saved ", _args.get("out", "/tmp/shot.png"))
		quit()
	return false


func _prepare(kind: String) -> void:
	var game := current_scene
	if game == null or not game.has_node("UI/HUD"):
		return
	if kind in ["economy", "base", "power", "build_food"]:
		_build_economy(game)
	else:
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
	elif kind in ["economy", "base", "power", "build_food"]:
		if kind == "economy" and w.has_method("set_job_priority"):
			# Defence last: one MG tower stays unmanned, to show the "No gunner" state.
			w.set_job_priority(PackedStringArray(["water", "food", "repair", "defence"]))
		if _args.has("night"):
			w.skip_to_night()
			if w.has_method("debug_advance"):
				w.debug_advance(30.0)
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


## Step 3a demo: a small economy base inside the 600 starting materials (no wall ring),
## placed through the public API so it works with the real core and the stub.
func _build_economy(game: Node) -> void:
	var w: Node = game.world
	var cp: Vector2i = game.find_command_post()
	var plan := [
		["generator", Vector2i(cp.x - 3, cp.y + 1), 0],
		["pole", Vector2i(cp.x - 1, cp.y - 3), 0],
		["pole", Vector2i(cp.x + 3, cp.y + 3), 0],
		["mg_nest", Vector2i(cp.x, cp.y - 6), 0],
		["mg_nest", Vector2i(cp.x + 7, cp.y), 2],
		["windmill", Vector2i(cp.x + 5, cp.y - 3), 0],
		["battery", Vector2i(cp.x + 5, cp.y + 1), 0],
		["tent", Vector2i(cp.x - 5, cp.y - 2), 0],
		["farmhouse", Vector2i(cp.x - 4, cp.y - 6), 0],
		["field", Vector2i(cp.x - 8, cp.y - 7), 0],
		["field", Vector2i(cp.x - 8, cp.y - 3), 0],
		["hand_pump", Vector2i(cp.x - 2, cp.y + 5), 0],
		["water_tower", Vector2i(cp.x + 2, cp.y + 6), 0],
	]
	for p in plan:
		if bool(w.can_place(p[0], p[1], p[2]).get("valid", false)):
			w.place(p[0], p[1], p[2])
	game.set_meta("demo_mgs", [Vector2i(cp.x, cp.y - 6), Vector2i(cp.x + 7, cp.y)])
	game.set_meta("demo_windmill", Vector2i(cp.x + 5, cp.y - 3))


func _screen_of(game: Node, cell: Vector2i) -> Vector2:
	var cam := game.get_viewport().get_camera_3d()
	return cam.unproject_position(game.world.cell_to_world(cell))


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
			var cpc: Vector2i = world.get_command_post_cell()
			hud._on_structure_destroyed("pole", cpc + Vector2i(-9, 4))
			hud._on_wall_breached(cpc + Vector2i(-9, -7))
			game.build.power_overlay = true
			if _args.has("tool"):
				game.build.set_tool(_args.tool)
			else:
				game.build.select(game.get_meta("demo_mg", world.get_command_post_cell() + Vector2i(0, -4)))
		"build":
			game.build.set_tool(_args.get("tool", "mg_nest"))
		"economy":
			hud._on_survivor_arrived("Noor Hartman")
			hud._on_shortage("water")
			hud._on_survivor_died("Kees Brouwer", "DEATH_TOWER_LOST")
			game.build.set_category(2)
			var cp: Vector2i = game.find_command_post()
			var mgs: Array = game.get_meta("demo_mgs", [cp])
			var target: Vector2i = mgs[0]
			for c in mgs:
				var info: Dictionary = world.get_cell_info(c)
				if str(info.get("structure", "")) == "mg_nest" and int(info.get("jobs_filled", 1)) == 0:
					target = c
					break
			game.build.select(target)
		"base":
			hud.open_base_panel(true)
		"power":
			game.build.set_category(1)
			var cp: Vector2i = game.find_command_post()
			game.build.select(game.get_meta("demo_windmill", cp))
		"build_food":
			game.build.set_category(2)
			game.build.set_tool(_args.get("tool", "field"))
			var cp: Vector2i = game.find_command_post()
			var cell := Vector2i(cp.x + int(_args.get("dx", "-12")), cp.y + int(_args.get("dy", "1")))
			_warp_to = _screen_of(game, cell)
			root.warp_mouse(_warp_to)
		"pause":
			game._open_pause_menu()
		"info":
			game.info_screen.open()
		"gameover":
			world.debug_game_over()
