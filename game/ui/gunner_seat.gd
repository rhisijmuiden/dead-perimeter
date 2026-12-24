extends Node
## The gunner seat of the Spectre gunship (docs/ARCHITECTURE.md "Air wing: Spectre gunner seat").
## While manned: an own Camera3D at DPWorld.gunship_view().pos looks at the aim point (moved with the
## mouse, at most AIM_R from the orbit centre), a thermal post shader and an optics HUD replace the
## game HUD, and the seat takes all input except pause / speed. leave() restores everything; it also
## runs by itself when the core drops the seat (gunship dict `gunner` false), and game.gd calls it on
## game over and restart.
## Also wires the gunship sounds to the `Sfx` autoload (when there is one), in and out of the seat.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const Overlay := preload("res://ui/gunner_overlay.gd")
const THERMAL := preload("res://ui/thermal_optics.gdshader")

const AIM_R := 160.0             # core GUNSHIP_AIM_R
const DARK_LAYER := 1 << 19      # render layer the optic does not see: local lights move there
const ZOOM_FOV := [30.0, 14.0, 6.0]
const ZOOM_X := [1, 2, 5]
const WEAPONS := ["g25", "g40", "h105"]
const RELOAD_S := {"g25": 1.2, "g40": 1.0, "h105": 6.0}
const SFX_SUFFIX := {"g25": "25", "g40": "40", "h105": "105"}

var world: Node3D
var build: Node3D                # build_controller.gd
var hud: Control                 # hud.gd
var rig: Node3D                  # camera_rig.gd
var is_paused: Callable           # () -> bool, from game.gd
var to_normal_speed: Callable     # () -> void, from game.gd: the seat always runs at 1x

var active := false
var strip := Vector2i(-1, -1)
var weapon := "g25"
var zoom := 0
var black_hot := false
var aim := Vector2.ZERO          # ground x / z, metres

var _gs := {}                    # last gunship dict
var _ground_y := 0.0
var _firing := false
var _limit_t := 0.0              # "aim limit" cue
var _layer: CanvasLayer
var _camera: Camera3D
var _overlay: Control
var _mat: ShaderMaterial
var _w := {}                     # HUD labels
var _rows := {}                  # weapon -> {plate, sb, name, ammo, bar, state}
var _saved := {}
var _lights := {}                # Light3D -> its own render layers, while seated
var _light_scan := 0.0


func setup(p_world: Node3D, p_build: Node3D, p_hud: Control, p_rig: Node3D) -> void:
	world = p_world
	build = p_build
	hud = p_hud
	rig = p_rig
	build.gunner_requested.connect(enter)
	if world.has_signal("gunship_fired"):
		world.connect("gunship_fired", _on_fired)
	if world.has_signal("gunship_impact"):
		world.connect("gunship_impact", _on_impact)


func _exit_tree() -> void:
	leave()  # thermal is a global shader parameter and the mouse mode outlives the scene
	_sfx_call("engine", [null])


# --- Sound ------------------------------------------------------------------

func _sfx_call(method: String, args: Array) -> void:
	var sfx := get_tree().root.get_node_or_null("Sfx")
	if sfx != null and sfx.has_method(method):
		sfx.callv(method, args)


func _ground(x: float, z: float) -> float:
	var c: Vector2i = world.call("world_to_cell", Vector3(x, 0.0, z))
	return (world.call("cell_to_world", c) as Vector3).y if c.x >= 0 else 0.0


func _on_fired(w: String, x: float, y: float) -> void:
	var snd := "gun_" + str(SFX_SUFFIX.get(w, "25"))
	if active:
		_sfx_call("play", [snd])
	else:  # x, y: where the gunship is
		var view := _view()
		var h: float = (view.pos as Vector3).y if not view.is_empty() else 150.0
		_sfx_call("play_at", [snd, Vector3(x, h, y)])


func _on_impact(w: String, x: float, y: float, kills: int) -> void:
	var pos := Vector3(x, _ground(x, y) + 0.5, y)
	_sfx_call("play_at", ["impact_" + str(SFX_SUFFIX.get(w, "25")), pos])
	if not active:
		return
	# The shell's "on the way" diamond becomes a hit marker.
	var best := -1
	var best_d := INF
	for i in _overlay.pending.size():
		var p: Dictionary = _overlay.pending[i]
		var d: float = (p.pos as Vector3).distance_to(pos)
		if str(p.weapon) == w and d < best_d:
			best = i
			best_d = d
	if best >= 0 and best_d < 10.0:
		_overlay.pending.remove_at(best)
	_overlay.marks.append({"pos": pos, "weapon": w, "kills": kills, "age": 0.0})


func _view() -> Dictionary:
	if world == null or not world.has_method("gunship_view"):
		return {}
	return world.call("gunship_view")


# --- Entering and leaving ---------------------------------------------------

## The gunship dict of the strip at `cell` ({} when there is none).
func _gunship(cell: Vector2i) -> Dictionary:
	if world == null or cell.x < 0:
		return {}
	var g: Variant = world.call("get_cell_info", cell).get("gunship", {})
	return g if g is Dictionary else {}


func enter(p_strip: Vector2i) -> void:
	if active or not world.has_method("gunship_gunner"):
		return
	if not world.call("gunship_gunner", p_strip, true):
		hud.show_toast(tr("GUNNER_NOT_ON_STATION"), T.TEXT_MUTED)
		return
	strip = p_strip
	_gs = _gunship(strip)
	var view := _view()
	if view.is_empty() or _gs.is_empty():
		world.call("gunship_gunner", strip, false)
		return
	active = true
	if to_normal_speed.is_valid():
		to_normal_speed.call()
	_firing = false
	_limit_t = 0.0
	var look: Vector3 = view.look
	aim = Vector2(look.x, look.z)
	_ground_y = look.y

	# The game's own overlays and controls go quiet.
	var focus := get_viewport().gui_get_focus_owner()
	if focus:
		focus.release_focus()
	build.set_tool("")
	build.select_squad(-1)
	build.select_vehicle(-1)
	_saved = {"hud": hud.visible, "build": build.visible, "blocking": build.hud_blocking,
			"mouse": Input.mouse_mode, "selected": build.selected}
	build.select(Vector2i(-1, -1))
	build.hud_blocking = true
	build.visible = false
	build.set_process(false)
	rig.set_process(false)
	rig.set_process_unhandled_input(false)
	rig.set("_dragging", false)
	hud.visible = false

	_make_nodes()
	_overlay.pending.clear()
	_overlay.marks.clear()
	_camera.environment = _optic_environment()
	_camera.make_current()
	_dim_lights()
	if world.has_method("set_thermal"):
		world.call("set_thermal", true)
	_layer.visible = true
	Input.mouse_mode = Input.MOUSE_MODE_CAPTURED
	_sfx_call("set_gunner_mode", [true])
	_update(0.0)


## Leaves the seat (safe to call when not seated). `toast_key` says why, in the game HUD.
func leave(toast_key := "") -> void:
	if not active:
		return
	active = false
	_firing = false
	if is_instance_valid(world):
		if world.has_method("gunship_gunner"):
			world.call("gunship_gunner", strip, false)
		if world.has_method("set_thermal"):
			world.call("set_thermal", false)
	_sfx_call("set_gunner_mode", [false])
	_layer.visible = false
	_camera.environment = null
	_restore_lights()
	if is_instance_valid(rig) and rig.camera != null:
		rig.camera.make_current()
		rig.set_process(true)
		rig.set_process_unhandled_input(true)
	if is_instance_valid(build):
		build.set_process(true)
		build.visible = _saved.build
		build.hud_blocking = _saved.blocking
		var sel: Vector2i = _saved.selected
		if sel.x >= 0 and is_instance_valid(world) and world.is_inside_tree():
			build.select(sel)
	if is_instance_valid(hud):
		hud.visible = _saved.hud
		if toast_key != "":
			hud.show_toast(tr(toast_key), T.TEXT_MUTED)
	Input.mouse_mode = _saved.mouse


## The optic does not see night, haze or colour grading: a copy of the world's environment with flat
## ambient light, so the ground reads in grey levels by its albedo at any hour.
func _optic_environment() -> Environment:
	var src: Environment = null
	for n in world.find_children("*", "WorldEnvironment", true, false):
		src = (n as WorldEnvironment).environment
	var e: Environment = src.duplicate() if src != null else Environment.new()
	e.fog_enabled = false
	e.volumetric_fog_enabled = false
	e.glow_enabled = false
	e.ssao_enabled = false
	e.ssil_enabled = false
	e.adjustment_enabled = false
	e.background_mode = Environment.BG_COLOR
	e.background_color = Color(0.02, 0.02, 0.02)
	e.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	e.ambient_light_color = Color(1, 1, 1)
	e.ambient_light_energy = 1.0
	e.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	e.tonemap_exposure = 1.0
	return e


## A thermal sensor does not see lamp light: searchlight, pole and building lamps, flares and muzzle
## flashes are moved to a render layer the optic camera skips (the light shafts go dark in their
## shader, on dp_thermal). The base view is untouched; leave() puts every light back.
func _dim_lights() -> void:
	_light_scan = 0.5
	for n in world.find_children("*", "Light3D", true, false):
		if not (n is DirectionalLight3D) and not _lights.has(n):
			_lights[n] = (n as Light3D).layers
			(n as Light3D).layers = DARK_LAYER


func _restore_lights() -> void:
	for l in _lights:
		if is_instance_valid(l):
			(l as Light3D).layers = _lights[l]
	_lights.clear()


# --- Input ------------------------------------------------------------------

func _input(event: InputEvent) -> void:
	if not active:
		return
	if event is InputEventMouseMotion:
		if Input.mouse_mode == Input.MOUSE_MODE_CAPTURED:
			_move_aim((event as InputEventMouseMotion).relative)
			get_viewport().set_input_as_handled()
		return
	if event.is_action_released("build_primary"):
		_firing = false
		return
	if not event is InputEventKey:
		return
	if event.is_action("toggle_pause"):
		return  # pause keeps working in the seat; the speed stays at 1x (speed keys are swallowed)
	# Every other key stays in the seat (build slots, G, T, the pause menu's Esc, ...).
	get_viewport().set_input_as_handled()
	if not event.is_pressed() or event.is_echo():
		return
	if event.is_action("cancel"):
		leave()
		return
	for i in WEAPONS.size():
		if event.is_action("build_slot_%d" % (i + 1)):
			select_weapon(WEAPONS[i])
			return
	if event.is_action("toggle_research_panel"):  # T
		toggle_polarity()


func _unhandled_input(event: InputEvent) -> void:
	if not active:
		# Hotkey G while the airstrip is selected (G is the gate toggle otherwise).
		if event.is_action_pressed("toggle_gate") and not build.hud_blocking and build.selected.x >= 0 \
				and str(world.call("get_cell_info", build.selected).get("structure", "")) == "airstrip":
			get_viewport().set_input_as_handled()
			enter(build.selected)
		return
	if not event is InputEventMouseButton:
		return
	get_viewport().set_input_as_handled()
	var mb := event as InputEventMouseButton
	if not mb.pressed:
		return
	match mb.button_index:
		MOUSE_BUTTON_LEFT:
			if not _paused():
				_firing = true
				_try_fire()
		MOUSE_BUTTON_RIGHT:
			leave()
		MOUSE_BUTTON_WHEEL_UP:
			set_zoom(zoom + 1)
		MOUSE_BUTTON_WHEEL_DOWN:
			set_zoom(zoom - 1)


func select_weapon(w: String) -> void:
	if w == weapon:
		return
	weapon = w
	_sfx_call("play", ["click"])
	_update(0.0)


func set_zoom(z: int) -> void:
	z = clampi(z, 0, ZOOM_FOV.size() - 1)
	if z == zoom:
		return
	zoom = z
	_sfx_call("play", ["click"])
	_update(0.0)


func toggle_polarity() -> void:
	black_hot = not black_hot
	_sfx_call("play", ["click"])
	_update(0.0)


## Mouse motion moves the point of aim over the ground, relative to the view: a pixel of mouse is a
## pixel of picture at every zoom level.
func _move_aim(rel: Vector2) -> void:
	var vh := get_viewport().get_visible_rect().size.y
	var to := Vector3(aim.x, _ground_y, aim.y) - _camera.global_position
	var m_per_px := 2.0 * to.length() * tan(deg_to_rad(_camera.fov) * 0.5) / vh
	var fwd := Vector2(to.x, to.z).normalized()
	var right := Vector2(-fwd.y, fwd.x)
	var depression := clampf(-to.normalized().y, 0.25, 1.0)
	set_aim(aim + (right * rel.x - fwd * rel.y / depression) * m_per_px)


## Sets the point of aim, held within AIM_R of the orbit centre and on the map.
func set_aim(p: Vector2) -> void:
	var c := Vector2(float(_gs.get("tx", p.x)), float(_gs.get("ty", p.y)))
	var off := p - c
	if off.length() > AIM_R - 0.5:
		p = c + off.limit_length(AIM_R - 0.5)
		_limit_t = 0.6
	var size: Vector2i = world.call("get_map_size")
	aim = p.clamp(Vector2(1, 1), Vector2(size) * 2.0 - Vector2(1, 1))


func _paused() -> bool:
	return is_paused.is_valid() and bool(is_paused.call())


func _try_fire() -> void:
	var reload: Dictionary = _gs.get("reload", {})
	var ammo: Dictionary = _gs.get("ammo", {})
	if float(reload.get(weapon, 0.0)) > 0.0 or int(ammo.get(weapon, 0)) <= 0:
		return
	var r: Dictionary = world.call("gunship_fire", strip, weapon, aim.x, aim.y)
	if not bool(r.get("ok", false)):
		return
	_gs = _gunship(strip)
	_overlay.pending.append({"pos": Vector3(aim.x, _ground_y + 0.5, aim.y), "weapon": weapon,
			"left": float(r.get("eta", 1.5))})


# --- Per frame --------------------------------------------------------------

func _process(delta: float) -> void:
	var view := _view()
	_sfx_call("engine", [view.get("pos") if not view.is_empty() and not _paused() else null])  # silent while paused
	if not active:
		return
	_gs = _gunship(strip)
	if _gs.is_empty() or not bool(_gs.get("gunner", false)) or view.is_empty():
		leave("GUNNER_SEAT_ENDED")
		return
	var paused := _paused()
	var want := Input.MOUSE_MODE_VISIBLE if paused else Input.MOUSE_MODE_CAPTURED
	if Input.mouse_mode != want:
		Input.mouse_mode = want
	if paused:
		_firing = false
	var scale := 0.0 if paused else delta * Engine.time_scale
	for p in _overlay.pending:
		p.left = float(p.left) - scale
	_overlay.pending = _overlay.pending.filter(func(p: Dictionary) -> bool: return p.left > -3.0)
	for m in _overlay.marks:
		m.age = float(m.age) + delta
	_overlay.marks = _overlay.marks.filter(func(m: Dictionary) -> bool: return m.age < Overlay.MARK_S)
	_limit_t = maxf(0.0, _limit_t - delta)
	_light_scan -= delta
	if _light_scan <= 0.0:
		_dim_lights()  # lamps built (or first lit) while seated
	if _firing:
		_try_fire()
	_update(delta)


func _update(_delta: float) -> void:
	var view := _view()
	if view.is_empty() or _gs.is_empty():
		return
	set_aim(aim)  # the orbit centre can not move, but keep the point legal
	_ground_y = _ground(aim.x, aim.y)
	var from: Vector3 = view.pos
	var at := Vector3(aim.x, _ground_y, aim.y)
	_camera.global_position = from
	_camera.look_at(at, Vector3.UP)
	_camera.fov = ZOOM_FOV[zoom]
	if world.has_method("get_camera_shake") and not Settings.reduce_motion:
		var s: float = world.call("get_camera_shake")
		var t := Time.get_ticks_msec() * 0.001
		_camera.h_offset = sin(t * 37.0) * s * s * 0.6
		_camera.v_offset = cos(t * 43.0) * s * s * 0.6

	var dir := at - from
	var slant := dir.length()
	_overlay.camera = _camera
	_overlay.weapon = weapon
	_overlay.heading = fposmod(rad_to_deg(atan2(dir.x, -dir.z)), 360.0)
	_overlay.px_per_m = get_viewport().get_visible_rect().size.y / (2.0 * slant * tan(deg_to_rad(_camera.fov) * 0.5))
	_overlay.reduce_motion = Settings.reduce_motion
	_overlay.queue_redraw()
	_mat.set_shader_parameter("black_hot", 1.0 if black_hot else 0.0)
	_mat.set_shader_parameter("motion", 0.0 if Settings.reduce_motion else 1.0)

	_w.mode.text = tr("GUNNER_BLACK_HOT" if black_hot else "GUNNER_WHITE_HOT")
	_w.zoom.text = "%d× · %d°" % [ZOOM_X[zoom], roundi(ZOOM_FOV[zoom])]
	_w.alt.text = "%s m" % Settings.fmt_int(roundi(float(_gs.get("alt", 150.0))))
	_w.range.text = "%s m" % Settings.fmt_int(roundi(slant))
	var left := maxi(0, ceili(float(_gs.get("station_left", 0.0))))
	_w.time.text = "%d:%02d" % [left / 60, left % 60]
	_w.time.add_theme_color_override(&"font_color", T.DANGER if left <= 30 else T.TEXT)
	_w.kills.text = Settings.fmt_int(int(_gs.get("kills", 0)))

	var ammo: Dictionary = _gs.get("ammo", {})
	var ammo_max: Dictionary = _gs.get("ammo_max", {})
	var reload: Dictionary = _gs.get("reload", {})
	for w in WEAPONS:
		var row: Dictionary = _rows[w]
		var n := int(ammo.get(w, 0))
		var mx := maxi(1, int(ammo_max.get(w, Catalog.GUNSHIP_GUNS[w].max)))
		var cd := float(reload.get(w, 0.0))
		var sel: bool = w == weapon
		(row.sb as StyleBoxFlat).border_color = T.ACCENT if sel else T.LINE
		(row.sb as StyleBoxFlat).bg_color = Color(T.SURFACE, 0.9) if sel else Color(T.BG, 0.72)
		(row.name as Label).add_theme_color_override(&"font_color", T.ACCENT if sel else T.TEXT_MUTED)
		(row.ammo as Label).text = Settings.fmt_int(n)
		(row.ammo as Label).add_theme_color_override(&"font_color", T.DANGER if n < mx * 0.2 else T.TEXT)
		var bar: ProgressBar = row.bar
		bar.value = 0.0 if n <= 0 else 1.0 - clampf(cd / float(RELOAD_S[w]), 0.0, 1.0)
		bar.theme_type_variation = "BarAccent" if sel else "BarOk"
		var st: Label = row.state
		if n <= 0:
			st.text = tr("GUNNER_EMPTY")
			st.add_theme_color_override(&"font_color", T.DANGER)
		elif cd > 0.0:
			st.text = tr("GUNNER_RELOADING").format({"s": Settings.fmt_float(cd, 1)})
			st.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		else:
			st.text = tr("GUNNER_READY")
			st.add_theme_color_override(&"font_color", T.OK)

	var msg := ""
	if _paused():
		msg = tr("GUNNER_PAUSED")
	elif int(ammo.get(weapon, 0)) <= 0:
		msg = tr("GUNNER_NO_AMMO")
	elif _limit_t > 0.0:
		msg = tr("GUNNER_AIM_LIMIT")
	_w.msg.text = msg
	(_w.msg_plate as Control).visible = msg != ""


# --- The optics HUD ----------------------------------------------------------

func _make_nodes() -> void:
	if _layer != null:
		return
	_camera = Camera3D.new()
	_camera.name = "GunnerCamera"
	_camera.near = 4.0      # the aircraft's own guns and wing stay out of the picture
	_camera.far = 1500.0
	_camera.cull_mask = 0xFFFFF & ~DARK_LAYER
	add_child(_camera)

	_layer = CanvasLayer.new()
	_layer.layer = 9        # over the world, under the pause menu and game over
	add_child(_layer)
	var root := Control.new()
	root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	root.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_layer.add_child(root)

	var post := ColorRect.new()
	post.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	post.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_mat = ShaderMaterial.new()
	_mat.shader = THERMAL
	post.material = _mat
	root.add_child(post)

	_overlay = Overlay.new()
	root.add_child(_overlay)

	# Top left: what the sensor is doing. Top right: the sortie.
	var sensor := _plate(root, Control.PRESET_TOP_LEFT, 250)
	var title := UIKit.label("GUNNER_TITLE", "HudTitle", T.TEXT)
	sensor.add_child(title)
	_w.mode = _fact(sensor, "GUNNER_MODE")
	_w.zoom = _fact(sensor, "GUNNER_ZOOM")
	_w.alt = _fact(sensor, "GUNNER_ALTITUDE")
	_w.range = _fact(sensor, "GUNNER_RANGE")

	var sortie := _plate(root, Control.PRESET_TOP_RIGHT, 260)
	_w.time = _fact(sortie, "GUNNER_STATION")
	_w.kills = _fact(sortie, "GUNNER_KILLS")

	# Bottom centre: the three guns.
	var guns := UIKit.hbox(10)
	guns.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	guns.grow_horizontal = Control.GROW_DIRECTION_BOTH
	guns.grow_vertical = Control.GROW_DIRECTION_BEGIN
	guns.offset_bottom = -24
	root.add_child(guns)
	for i in WEAPONS.size():
		_rows[WEAPONS[i]] = _gun_card(guns, i)

	var msg_plate := PanelContainer.new()
	msg_plate.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var msb := StyleBoxFlat.new()
	msb.bg_color = Color(T.BG, 0.82)
	msb.set_content_margin_all(6)
	msb.content_margin_left = 16
	msb.content_margin_right = 16
	msg_plate.add_theme_stylebox_override(&"panel", msb)
	msg_plate.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	msg_plate.grow_horizontal = Control.GROW_DIRECTION_BOTH
	msg_plate.grow_vertical = Control.GROW_DIRECTION_BEGIN
	msg_plate.offset_bottom = -140
	_w.msg = UIKit.value_label("HudValue", T.ACCENT)
	msg_plate.add_child(_w.msg)
	_w.msg_plate = msg_plate
	root.add_child(msg_plate)

	# Bottom right: controls and the way out.
	var help := _plate(root, Control.PRESET_BOTTOM_RIGHT, 260)
	for pair in [["GUNNER_KEY_LMB", "GUNNER_HELP_FIRE"], ["GUNNER_KEY_WHEEL", "GUNNER_HELP_ZOOM"],
			["GUNNER_KEY_T", "GUNNER_HELP_POLARITY"], ["GUNNER_KEY_SPACE", "GUNNER_HELP_PAUSE"]]:
		var r := UIKit.hbox(8)
		var chip := UIKit.key_chip(tr(pair[0]))
		chip.custom_minimum_size.x = 76
		r.add_child(chip)
		r.add_child(UIKit.label(pair[1], "HudCaption"))
		help.add_child(r)
	var out := UIKit.button("GUNNER_LEAVE", "ButtonPrimary", "return")
	out.focus_mode = Control.FOCUS_NONE
	out.tooltip_text = "GUNNER_LEAVE_TIP"
	out.pressed.connect(func() -> void: leave())
	help.add_child(out)
	var esc := UIKit.label("GUNNER_LEAVE_KEYS", "HudCaption")
	esc.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	help.add_child(esc)


func _plate(root: Control, preset: Control.LayoutPreset, width: float) -> VBoxContainer:
	var p := UIKit.plate()
	p.custom_minimum_size.x = width
	p.set_anchors_preset(preset)
	var right := preset in [Control.PRESET_TOP_RIGHT, Control.PRESET_BOTTOM_RIGHT]
	var bottom := preset in [Control.PRESET_BOTTOM_LEFT, Control.PRESET_BOTTOM_RIGHT]
	p.grow_horizontal = Control.GROW_DIRECTION_BEGIN if right else Control.GROW_DIRECTION_END
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN if bottom else Control.GROW_DIRECTION_END
	p.offset_left = -24.0 if right else 24.0
	p.offset_right = p.offset_left
	p.offset_top = -24.0 if bottom else 24.0
	p.offset_bottom = p.offset_top
	var v := UIKit.vbox(6)
	p.add_child(v)
	root.add_child(p)
	return v


func _fact(box: VBoxContainer, caption: String) -> Label:
	var r := UIKit.hbox(16)
	r.add_child(UIKit.label(caption, "HudCaption"))
	r.add_child(UIKit.spacer())
	var v := UIKit.value_label("HudValue", T.TEXT)
	v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	r.add_child(v)
	box.add_child(r)
	return v


func _gun_card(row: HBoxContainer, i: int) -> Dictionary:
	var w: String = WEAPONS[i]
	var g: Dictionary = Catalog.GUNSHIP_GUNS[w]
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.set_border_width_all(1)
	sb.border_width_top = 3
	sb.set_content_margin_all(10)
	p.add_theme_stylebox_override(&"panel", sb)
	p.custom_minimum_size.x = 230
	p.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var v := UIKit.vbox(5)
	var head := UIKit.hbox(8)
	head.add_child(UIKit.key_chip(str(i + 1)))
	var name := UIKit.label(str(g.short), "HudTitle", T.TEXT)
	head.add_child(name)
	head.add_child(UIKit.spacer())
	var ammo := UIKit.value_label("HudValue", T.TEXT)
	head.add_child(ammo)
	v.add_child(head)
	var bar := ProgressBar.new()
	bar.max_value = 1.0
	bar.step = 0.001
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(0, 6)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.add_child(bar)
	var foot := UIKit.hbox(8)
	foot.add_child(UIKit.label(str(g.name), "HudCaption"))
	foot.add_child(UIKit.spacer())
	var state := UIKit.value_label("HudCaption")
	foot.add_child(state)
	v.add_child(foot)
	p.add_child(v)
	row.add_child(p)
	return {"sb": sb, "name": name, "ammo": ammo, "bar": bar, "state": state}
