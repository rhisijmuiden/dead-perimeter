extends Node3D
## Root of a match. Creates the world (C++ DPWorld, or the dev stub when the extension is
## not built), wires the camera rig, build controller and HUD, and handles the global
## keys: Esc (cancel / pause menu), Space (pause), F1-F3 (speed), F9 (skip to night).

const STUB := "res://scripts/dev/dpworld_stub.gd"
const ConfirmDialog := preload("res://ui/confirm_dialog.gd")
const GunnerSeat := preload("res://ui/gunner_seat.gd")

@onready var rig: Node3D = $CameraRig
@onready var build: Node3D = $BuildController
@onready var hud: Control = $UI/HUD
@onready var pause_menu: Control = $UI/PauseMenu
@onready var info_screen: Control = $UI/InfoScreen
@onready var game_over_screen: Control = $UI/GameOver

var world: Node3D
var _speed := 1.0       # last non-zero speed, restored when unpausing
var _paused := false
var _menu_open := false
var confirm: Control  # yes/no over the pause menu (quit, leave game)
var gunner: Node      # AC-130 style gunner seat (ui/gunner_seat.gd)
# FX dev helper (debug builds): F8 sets off the next test effect at the mouse.
const _DEBUG_FX := ["explosion", "fire", "explosion_big", "barrage", "impact_metal", "explosion_small", "fire_big"]
var _debug_fx_i := 0


func _ready() -> void:
	world = _create_world()
	world.name = "World"
	add_child(world)
	move_child(world, 0)

	rig.setup(world)
	build.setup(world, rig)
	hud.setup(world, build, rig)
	hud.pause_requested.connect(_open_pause_menu)
	hud.speed_requested.connect(_set_speed)
	if world.has_signal("game_over"):
		world.connect("game_over", _on_game_over)
	Settings.graphics_quality_changed.connect(func(_q: int) -> void: _apply_graphics())

	# Added last: it sees input before the build controller and HUD.
	gunner = GunnerSeat.new()
	gunner.name = "GunnerSeat"
	add_child(gunner)
	gunner.setup(world, build, hud, rig)
	gunner.is_paused = func() -> bool: return _paused
	gunner.to_normal_speed = _gunner_speed

	pause_menu.resume_requested.connect(_close_pause_menu)
	pause_menu.info_requested.connect(func() -> void: info_screen.open())
	# Leaving a running game always asks first (one stray click used to drop the whole base).
	confirm = ConfirmDialog.new()
	confirm.name = "Confirm"
	$UI.add_child(confirm)
	confirm.closed.connect(func() -> void:
		if pause_menu.visible:
			pause_menu._focus_first())
	pause_menu.main_menu_requested.connect(func() -> void:
		confirm.ask("return", "CONFIRM_MENU_TITLE", "CONFIRM_MENU_BODY", "CONFIRM_MENU", "CONFIRM_STAY", _to_main_menu))
	pause_menu.quit_requested.connect(func() -> void:
		confirm.ask("close", "CONFIRM_QUIT_TITLE", "CONFIRM_QUIT_BODY_GAME", "CONFIRM_QUIT", "CONFIRM_STAY",
				func() -> void: get_tree().quit()))
	info_screen.closed.connect(func() -> void:
		if pause_menu.visible:
			pause_menu._focus_first())
	game_over_screen.restart_requested.connect(func() -> void: _start(Settings.current_seed))
	game_over_screen.main_menu_requested.connect(_to_main_menu)

	var seed := Settings.pending_seed
	if seed < 0:
		seed = randi() % 1000000
	_start(seed)


func _create_world() -> Node3D:
	# The stub lives in scripts/dev/ (not exported), so --dp-stub only works in debug builds.
	var want_stub := OS.is_debug_build() and "--dp-stub" in OS.get_cmdline_user_args()
	if ClassDB.class_exists("DPWorld") and not want_stub:
		return ClassDB.instantiate("DPWorld")
	push_warning("DPWorld extension not loaded; using the GDScript dev stub.")
	return (load(STUB) as GDScript).new()


func _start(seed: int) -> void:
	Settings.current_seed = seed
	gunner.leave()
	game_over_screen.close()
	hud.reset()
	build.set_tool("")
	build.select(Vector2i(-1, -1))
	world.call("new_game", seed)
	_apply_graphics()
	# Step 3e: the New-game "Fog of war" toggle (default on).
	if world.has_method("set_fog_of_war"):
		world.call("set_fog_of_war", Settings.fog_of_war)
	# Test option: unlimited Research and Command Points (New-game screen, default off).
	if world.has_method("set_unlimited_points"):
		world.call("set_unlimited_points", Settings.unlimited_points)
	_paused = false
	_speed = 1.0
	world.call("set_time_scale", 1.0)
	_focus_command_post()


## Graphics preset from Settings (grass density, fog volume, SSAO/SSIL, shadows, AA).
func _apply_graphics() -> void:
	if world.has_method("set_graphics_quality"):
		world.call("set_graphics_quality", Settings.graphics_quality)


func _focus_command_post() -> void:
	rig.focus_on(world.call("cell_to_world", find_command_post()), true)


## The command post sits at the most open spot near the map centre. The contract has no
## getter for it, so scan the centre for the "command_post" structure (once per game).
func find_command_post() -> Vector2i:
	var size: Vector2i = world.call("get_map_size")
	var centre := Vector2i(size.x / 2, size.y / 2)
	if world.has_method("get_command_post_cell"):
		return world.call("get_command_post_cell")
	for r in range(0, 40):
		for y in range(centre.y - r, centre.y + r + 1):
			for x in range(centre.x - r, centre.x + r + 1):
				if maxi(absi(x - centre.x), absi(y - centre.y)) != r:
					continue
				var info: Dictionary = world.call("get_cell_info", Vector2i(x, y))
				if str(info.get("structure", "")) == "command_post":
					return Vector2i(x, y)
	return centre


func _unhandled_input(event: InputEvent) -> void:
	if game_over_screen.visible:
		return
	if event.is_action_pressed("cancel"):
		get_viewport().set_input_as_handled()
		if confirm.visible:
			confirm.close()
		elif info_screen.visible:
			info_screen.close()
		elif pause_menu.visible:
			pause_menu.close()
		elif hud.close_research_panel():
			pass
		elif build.tool in ["man_wall", "guard", "aerostat_move", "drone_target"] and build.cancel():
			pass  # a squad order / click tool first, then the panel it came from
		elif hud.close_command_panel():
			pass
		elif hud.close_base_panel():
			pass
		elif not build.cancel():
			_open_pause_menu()
		return
	if _menu_open:
		return
	if event.is_action_pressed("toggle_pause"):
		_set_speed(_speed if _paused else 0.0)
	elif event.is_action_pressed("speed_1"):
		_set_speed(1.0)
	elif event.is_action_pressed("speed_2"):
		_set_speed(2.0)
	elif event.is_action_pressed("speed_3"):
		_set_speed(3.0)
	elif event.is_action_pressed("skip_to_night"):
		world.call("skip_to_night")
	elif OS.is_debug_build() and event is InputEventKey and event.pressed and not event.echo \
			and (event as InputEventKey).keycode == KEY_F8:
		_debug_fx_at_mouse()  # FX: dev trigger


## FX dev helper (debug builds): F8 cycles explosion, fire, big explosion, a barrage of
## hits, metal sparks, a wall-sized blast and a big fire at the ground under the mouse.
func _debug_fx_at_mouse() -> void:
	if not world.has_method("debug_fx"):
		return
	var p = rig.ground_point(get_viewport().get_mouse_position())
	if p == null:
		return
	world.call("debug_fx", _DEBUG_FX[_debug_fx_i % _DEBUG_FX.size()], p)
	_debug_fx_i += 1


func _set_speed(scale: float) -> void:
	_paused = scale <= 0.0
	if not _paused:
		_speed = scale
	world.call("set_time_scale", scale)


## Taking the gunner seat: always 1x. A paused game stays paused and resumes at 1x.
func _gunner_speed() -> void:
	_speed = 1.0
	if not _paused:
		_set_speed(1.0)


func _open_pause_menu() -> void:
	if _menu_open:
		return
	_menu_open = true
	build.hud_blocking = true
	world.call("set_time_scale", 0.0)
	pause_menu.open()


func _close_pause_menu() -> void:
	_menu_open = false
	build.hud_blocking = false
	world.call("set_time_scale", 0.0 if _paused else _speed)


func _on_game_over(reason_key: String) -> void:
	gunner.leave()
	build.set_tool("")
	build.hud_blocking = true
	world.call("set_time_scale", 0.0)
	game_over_screen.show_result(reason_key, world.call("get_state"), Settings.current_seed)
	game_over_screen.visibility_changed.connect(func() -> void:
		if not game_over_screen.visible:
			build.hud_blocking = false, CONNECT_ONE_SHOT)


func _to_main_menu() -> void:
	get_tree().change_scene_to_file("res://scenes/main_menu.tscn")
