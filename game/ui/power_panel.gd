extends PanelContainer
## Power panel (shown with the power overlay, P or the Power build category).
## Production per source, battery charge with the generator start threshold marked on the
## bar, wind strength and direction, and the switchboard rules (DPWorld.set_power_rule).
## Reads only get_state(); every key is optional so an older core still shows what it can.

const T := preload("res://ui/tokens.gd")
const WindCompass := preload("res://ui/wind_compass.gd")

const DEFAULT_THRESHOLD := 0.1

var world: Node
var rig: Node3D

var _total: Label
var _rows := {}         # source -> {icon, detail, kw}
var _demand: Label
var _bat_value: Label
var _bat_bar: BatteryBar
var _bat_none: Label
var _bat_state: Label
var _compass: Control
var _wind_word: Label
var _wind_pct: Label
var _wind_from: Label
var _quiet: CheckButton
var _slider: HSlider
var _slider_value: Label
var _threshold := DEFAULT_THRESHOLD
var _plant_box: VBoxContainer
var _plant_state: Label
var _plant_line: Label
var _plant_hint: Label
var _plant_btn: Button
var _plant := {}


## Battery bar: Steel track, fill by charge, and a Sodium notch at the generator threshold.
class BatteryBar extends Control:
	var fraction := 0.0
	var threshold := 0.1
	var fill := Color.WHITE

	func _init() -> void:
		custom_minimum_size = Vector2(0, 14)
		mouse_filter = Control.MOUSE_FILTER_IGNORE

	func _draw() -> void:
		var track := Rect2(0, 3, size.x, size.y - 6)
		draw_rect(track, T.SURFACE_RAISED)
		draw_rect(Rect2(track.position, Vector2(track.size.x * clampf(fraction, 0.0, 1.0), track.size.y)), fill)
		# Ten-cell scale so the charge reads like the noise meter.
		for i in range(1, 10):
			var x := roundf(track.size.x * i / 10.0)
			draw_line(Vector2(x, track.position.y), Vector2(x, track.end.y), Color(T.BG, 0.55), 1.0)
		var tx := roundf(size.x * clampf(threshold, 0.0, 1.0))
		draw_line(Vector2(tx, 0), Vector2(tx, size.y), T.ACCENT, 2.0)
		draw_colored_polygon(PackedVector2Array([Vector2(tx - 4, 0), Vector2(tx + 4, 0), Vector2(tx, 4)]), T.ACCENT)


func _init() -> void:
	theme_type_variation = "Plate"
	mouse_filter = Control.MOUSE_FILTER_STOP


func _ready() -> void:
	var v := UIKit.vbox(10)
	add_child(UIKit.margin(v, 6, 4, 6, 4))

	var head := UIKit.hbox(8)
	head.add_child(UIKit.icon("power", 20, T.ACCENT))
	head.add_child(UIKit.label("PWR_TITLE", "HudTitle"))
	head.add_child(UIKit.spacer())
	_total = UIKit.value_label("HudValue")
	head.add_child(_total)
	v.add_child(head)

	v.add_child(UIKit.label("PWR_SOURCES", "HudCaption"))
	var rows := UIKit.vbox(6)
	for src in [["wind", "windmill", "PWR_SRC_WIND"], ["generator", "generator", "PWR_SRC_GENERATOR"],
			["battery", "battery", "PWR_SRC_BATTERY"], ["coal_plant", "coal_plant", "PWR_SRC_COAL_PLANT"]]:
		rows.add_child(_source_row(src[0], src[1], src[2]))
	v.add_child(rows)
	var drow := UIKit.hbox(10)
	drow.add_child(UIKit.icon("pole", 18))
	var dl := UIKit.label("PWR_DEMAND", "HudLabel", T.TEXT_MUTED)
	dl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	drow.add_child(dl)
	_demand = UIKit.value_label("HudStrong")
	drow.add_child(_demand)
	v.add_child(drow)
	v.add_child(_build_plant())

	v.add_child(HSeparator.new())

	var bhead := UIKit.hbox(8)
	bhead.add_child(UIKit.label("PWR_BATTERY", "HudCaption"))
	_bat_state = UIKit.value_label("HudCaption")
	bhead.add_child(_bat_state)
	bhead.add_child(UIKit.spacer())
	_bat_value = UIKit.value_label("HudStrong")
	bhead.add_child(_bat_value)
	v.add_child(bhead)
	_bat_bar = BatteryBar.new()
	v.add_child(_bat_bar)
	_bat_none = UIKit.label("PWR_NO_BATTERY", "BodyMuted")
	_bat_none.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_bat_none.custom_minimum_size = Vector2(280, 0)
	v.add_child(_bat_none)

	v.add_child(HSeparator.new())

	var wind := UIKit.hbox(14)
	wind.tooltip_text = "PWR_WIND_TOOLTIP"
	wind.mouse_filter = Control.MOUSE_FILTER_PASS
	_compass = WindCompass.new()
	wind.add_child(_compass)
	var wv := UIKit.vbox(2)
	wv.alignment = BoxContainer.ALIGNMENT_CENTER
	var wtop := UIKit.hbox(8)
	wtop.add_child(UIKit.label("PWR_WIND", "HudCaption"))
	_wind_pct = UIKit.value_label("HudStrong")
	wtop.add_child(_wind_pct)
	wv.add_child(wtop)
	_wind_word = UIKit.value_label("HudTitle")
	wv.add_child(_wind_word)
	_wind_from = UIKit.value_label("HudLabel", T.TEXT_MUTED)
	wv.add_child(_wind_from)
	wind.add_child(wv)
	v.add_child(wind)

	v.add_child(HSeparator.new())

	var sw := UIKit.vbox(6)
	sw.add_child(UIKit.label("PWR_SWITCHBOARD", "HudCaption"))
	var order := UIKit.label("PWR_ORDER", "BodyMuted")
	order.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	order.custom_minimum_size = Vector2(280, 0)
	sw.add_child(order)
	_quiet = CheckButton.new()
	_quiet.text = "PWR_QUIET_NIGHTS"
	_quiet.tooltip_text = "PWR_QUIET_NIGHTS_TOOLTIP"
	_quiet.toggled.connect(func(on: bool) -> void: _set_rule("quiet_nights", on))
	sw.add_child(_quiet)
	var srow := UIKit.hbox(8)
	var sl := UIKit.label("PWR_THRESHOLD", "HudLabel")
	sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	srow.add_child(sl)
	_slider_value = UIKit.value_label("HudStrong", T.ACCENT)
	srow.add_child(_slider_value)
	sw.add_child(srow)
	_slider = HSlider.new()
	_slider.min_value = 0.0
	_slider.max_value = 0.5
	_slider.step = 0.05
	_slider.tick_count = 11
	_slider.ticks_on_borders = true
	_slider.value = DEFAULT_THRESHOLD
	_slider.tooltip_text = "PWR_THRESHOLD_TOOLTIP"
	_slider.custom_minimum_size = Vector2(0, 22)
	_slider.value_changed.connect(func(val: float) -> void:
		_threshold = val
		_set_rule("gen_threshold", val)
		_refresh_threshold())
	sw.add_child(_slider)
	v.add_child(sw)
	_refresh_threshold()


func _source_row(id: String, icon_name: String, key: String) -> HBoxContainer:
	var r := UIKit.hbox(10)
	var ic := UIKit.icon(icon_name, 18)
	r.add_child(ic)
	var name := UIKit.label(key, "HudLabel")
	name.custom_minimum_size = Vector2(96, 0)
	r.add_child(name)
	var detail := UIKit.value_label("HudCaption")
	detail.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	detail.clip_text = true
	r.add_child(detail)
	var kw := UIKit.value_label("HudStrong")
	kw.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	kw.custom_minimum_size = Vector2(64, 0)
	r.add_child(kw)
	_rows[id] = {"row": r, "icon": ic, "detail": detail, "kw": kw}
	return r


## The coal plant out on the map: who holds it, what is left of its line, and the switch.
func _build_plant() -> Control:
	_plant_box = UIKit.vbox(6)
	_plant_box.visible = false
	_plant_box.add_child(HSeparator.new())
	var head := UIKit.hbox(8)
	head.add_child(UIKit.label("PLANT_TITLE", "HudCaption"))
	head.add_child(UIKit.spacer())
	_plant_state = UIKit.value_label("HudStrong")
	head.add_child(_plant_state)
	_plant_box.add_child(head)
	_plant_line = UIKit.value_label("HudLabel", T.TEXT_MUTED)
	_plant_box.add_child(_plant_line)
	_plant_hint = UIKit.value_label("BodyMuted")
	_plant_hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_plant_hint.custom_minimum_size = Vector2(280, 0)
	_plant_box.add_child(_plant_hint)
	var row := UIKit.hbox(8)
	_plant_btn = UIKit.button("", "", "power")
	_plant_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	_plant_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_plant_btn.focus_mode = Control.FOCUS_NONE
	_plant_btn.pressed.connect(func() -> void:
		world.call("set_coal_plant", not bool(_plant.get("on", false)))
		_refresh_plant())
	row.add_child(_plant_btn)
	var show := UIKit.button("ALERT_SHOW")
	show.focus_mode = Control.FOCUS_NONE
	show.pressed.connect(func() -> void:
		if rig and _plant.has("pos"):
			rig.focus_on(_plant.pos))
	row.add_child(show)
	_plant_box.add_child(row)
	return _plant_box


func _refresh_plant() -> void:
	_plant = world.call("get_coal_plant") if world and world.has_method("get_coal_plant") else {}
	_plant_box.visible = not _plant.is_empty()
	if _plant.is_empty():
		return
	var held := bool(_plant.held)
	var on := bool(_plant.on)
	var dead := int(_plant.dead)
	var down := int(_plant.pylons_down)
	var total := int(_plant.pylons)
	var reason := str(_plant.reason)
	_plant_state.text = tr("PLANT_RUNNING" if on else ("PLANT_IDLE" if held else ("PLANT_DEAD" if dead > 0 else "PLANT_EMPTY")))
	_plant_state.add_theme_color_override(&"font_color", T.OK if on else (T.ACCENT if held else (T.DANGER if dead > 0 else T.TEXT)))
	_plant_line.text = tr("PLANT_LINE").format({"n": total - down, "total": total})
	var hint := ""
	if not held:
		hint = tr("PLANT_HINT_CLEAR") if dead > 0 else tr("PLANT_HINT_CLAIM")
	elif down > 0:
		hint = tr("PLANT_HINT_LINE").format({"n": down})
	elif on and not bool(_plant.connected):
		hint = tr("PLANT_HINT_CONNECT")
	elif reason != "" and not on:
		hint = tr(reason)
	else:
		hint = tr("PLANT_HINT_ON") if on else tr("PLANT_HINT_START")
	_plant_hint.text = hint
	var cost := int(_plant.start_cost)
	_plant_btn.text = tr("PLANT_STOP") if on else (tr("PLANT_START_COST").format({"n": cost}) if cost > 0 else tr("PLANT_START"))
	_plant_btn.disabled = not on and reason != ""
	_plant_btn.tooltip_text = tr(reason) if _plant_btn.disabled else tr("PLANT_START_TOOLTIP")


## Back to the core defaults (new game).
func reset() -> void:
	_quiet.set_pressed_no_signal(false)
	_slider.set_value_no_signal(DEFAULT_THRESHOLD)
	_threshold = DEFAULT_THRESHOLD
	_set_rule("quiet_nights", false)
	_set_rule("gen_threshold", DEFAULT_THRESHOLD)
	_refresh_threshold()


func _set_rule(rule: String, value: Variant) -> void:
	if world and world.has_method("set_power_rule"):
		world.call("set_power_rule", rule, value)


func _refresh_threshold() -> void:
	_slider_value.text = tr("PWR_PERCENT").format({"n": roundi(_threshold * 100.0)})
	_bat_bar.threshold = _threshold
	_bat_bar.queue_redraw()


static func kw_text(v: float) -> String:
	return "%s %s" % [Settings.fmt_float(v, 1), TranslationServer.translate("UNIT_KW")]


static func signed_kw(v: float) -> String:
	var s := Settings.fmt_float(absf(v), 1)
	return ("+" if v > 0.05 else ("−" if v < -0.05 else "")) + s + " " + TranslationServer.translate("UNIT_KW")


func refresh(s: Dictionary) -> void:
	var produced: float = s.get("power_produced", 0.0)
	var demand: float = s.get("power_demand", 0.0)
	var running: int = s.get("generators_running", -1)
	var wind: float = s.get("wind", 0.0)

	# Per-source figures: the core's breakdown when it sends one, otherwise derived.
	var wind_kw := 0.0
	var gen_kw := produced
	var wind_count := -1
	var gen_count := -1
	var bat_kw := NAN
	var plant_kw := -1.0
	var sources: Array = s.get("power_sources", [])
	if not sources.is_empty():
		gen_kw = 0.0
		for src in sources:
			match str(src.get("kind", "")):
				"windmill":
					wind_kw += float(src.get("kw", 0.0))
					wind_count = int(src.get("count", 0))
				"generator":
					gen_kw += float(src.get("kw", 0.0))
					gen_count = int(src.get("count", 0))
					running = int(src.get("running", running))
				"battery":
					bat_kw = float(src.get("kw", 0.0))
				"coal_plant":
					plant_kw = float(src.get("kw", 0.0))
	elif running >= 0:
		gen_kw = 30.0 * running
		wind_kw = maxf(0.0, produced - gen_kw)
	var gen_total := wind_kw + gen_kw + maxf(0.0, plant_kw)

	var cap: float = s.get("battery_capacity", 0.0)
	var bat: float = s.get("battery", 0.0)
	var surplus := gen_total - demand
	var flow := 0.0
	if cap > 0.0:
		if surplus > 0.05 and bat < cap - 0.01:
			flow = surplus
		elif surplus < -0.05 and bat > 0.01:
			flow = surplus
	if not is_nan(bat_kw):
		flow = -bat_kw  # core: + discharging, - charging
	var short := demand > gen_total + maxf(0.0, -flow) + 0.05

	# Header: net balance of production against demand. Drab = surplus, Sodium = the
	# batteries cover the gap, Flare = consumers are going dark.
	var net := gen_total - demand
	_total.text = signed_kw(net)
	_total.add_theme_color_override(&"font_color", T.DANGER if short else (T.OK if net >= -0.05 else T.ACCENT))
	_demand.text = kw_text(demand)

	var w: Dictionary = _rows.wind
	w.kw.text = kw_text(wind_kw)
	w.detail.text = tr("PWR_BUILT").format({"n": wind_count}) if wind_count > 0 else (tr("PWR_NONE") if wind_count == 0 else "")
	w.icon.modulate = T.ACCENT if wind_kw > 0.05 else T.TEXT_MUTED

	var g: Dictionary = _rows.generator
	g.kw.text = kw_text(gen_kw)
	if gen_count == 0:
		g.detail.text = tr("PWR_NONE")
	elif running > 0:
		g.detail.text = UIKit.trf(["PWR_RUNNING", {"n": running}])
	elif running == 0:
		g.detail.text = tr("PWR_STANDBY")
	else:
		g.detail.text = ""
	g.icon.modulate = T.ACCENT if gen_kw > 0.05 else T.TEXT_MUTED

	var pr: Dictionary = _rows.coal_plant
	pr.row.visible = plant_kw >= 0.0
	pr.kw.text = kw_text(maxf(0.0, plant_kw))
	pr.icon.modulate = T.ACCENT if plant_kw > 0.05 else T.TEXT_MUTED
	_refresh_plant()

	var b: Dictionary = _rows.battery
	b.kw.text = signed_kw(-flow) if absf(flow) > 0.05 else kw_text(0.0)
	b.detail.text = tr("PWR_NONE") if cap <= 0.0 else tr("PWR_CHARGING" if flow > 0.05 else ("PWR_DISCHARGING" if flow < -0.05 else "PWR_HOLDING"))
	b.icon.modulate = T.OK if flow > 0.05 else (T.ACCENT if flow < -0.05 else T.TEXT_MUTED)

	var has_bat := cap > 0.0
	_bat_bar.visible = has_bat
	_bat_none.visible = not has_bat
	_bat_value.visible = has_bat
	_bat_state.visible = has_bat
	if has_bat:
		var frac := bat / cap
		_bat_value.text = "%s / %s %s" % [Settings.fmt_float(bat, 0), Settings.fmt_float(cap, 0), tr("UNIT_KWH")]
		_bat_state.text = tr("PWR_PERCENT").format({"n": roundi(frac * 100.0)})
		_bat_bar.fraction = frac
		_bat_bar.fill = T.DANGER if frac < _threshold else (T.ACCENT if frac < 0.4 else T.OK)
		_bat_bar.queue_redraw()

	_compass.strength = wind
	_wind_pct.text = tr("PWR_PERCENT").format({"n": roundi(wind * 100.0)})
	_wind_word.text = tr(wind_word_key(wind))
	if s.has("wind_dir"):
		var yaw: float = s.wind_dir
		var blow := Vector3(-sin(yaw), 0.0, -cos(yaw))
		_wind_from.text = tr("PWR_WIND_FROM").format({"dir": tr(compass_key(-blow))})
		_update_screen_angles(blow)
	else:
		_wind_from.text = ""

	# The core reports its rules: follow them (new game, other callers).
	if s.has("quiet_nights") and bool(s.quiet_nights) != _quiet.button_pressed:
		_quiet.set_pressed_no_signal(bool(s.quiet_nights))
	if s.has("gen_threshold") and not _slider.has_focus() and absf(float(s.gen_threshold) - _threshold) > 0.001:
		_threshold = float(s.gen_threshold)
		_slider.set_value_no_signal(_threshold)
		_refresh_threshold()
	var has_rules := world != null and world.has_method("set_power_rule")
	_quiet.disabled = not has_rules
	_slider.editable = has_rules


static func wind_word_key(w: float) -> String:
	if w < 0.1: return "WIND_CALM"
	if w < 0.4: return "WIND_LIGHT"
	if w < 0.7: return "WIND_FRESH"
	return "WIND_STRONG"


## Eight-point compass key for a world direction (north = -Z, east = +X).
static func compass_key(v: Vector3) -> String:
	var bearing := atan2(v.x, -v.z)
	var i := posmod(roundi(bearing / (PI / 4.0)), 8)
	return ["DIR_N", "DIR_NE", "DIR_E", "DIR_SE", "DIR_S", "DIR_SW", "DIR_W", "DIR_NW"][i]


## The arrow and north tick follow the camera, so they match what the player sees.
func _update_screen_angles(blow: Vector3) -> void:
	var cam := get_viewport().get_camera_3d()
	if cam == null:
		return
	var origin: Vector3 = rig.global_position if rig else Vector3.ZERO
	var o := cam.unproject_position(origin)
	var a := cam.unproject_position(origin + blow * 10.0) - o
	var n := cam.unproject_position(origin + Vector3(0, 0, -10.0)) - o
	_compass.screen_angle = atan2(a.x, -a.y)
	_compass.north_angle = atan2(n.x, -n.y)
