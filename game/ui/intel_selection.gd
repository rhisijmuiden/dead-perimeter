extends VBoxContainer
## Selection panel section for the step 3e detection structures (lives inside the HUD's
## selection panel, between the facts and the actions):
##  - drone station: drone state, battery bar, Auto-investigate toggle, "Send drone" click tool,
##    Recall;
##  - radar tower: range, contacts in range, sweep;
##  - motion sensor: watching / motion count / off, range.
## Reads get_cell_info(), get_drones() and get_contacts(); every call is guarded so an older
## core simply hides the parts it cannot answer.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

var world: Node
var build: Node   # build_controller.gd
var hud: Node     # hud.gd (toasts)

var _cell := Vector2i(-1, -1)
var _station := Vector2i(-1, -1)
var _drone := {}
var _rows := {}


func _init() -> void:
	add_theme_constant_override(&"separation", 8)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	# Drone station.
	var drone := UIKit.vbox(8)
	drone.add_child(_fact_row("drone_state", "drone", "SEL_DRONE"))
	var bat := UIKit.vbox(4)
	bat.add_child(_fact_row("battery", "battery", "SEL_DRONE_BATTERY"))
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarOk"
	bar.show_percentage = false
	bar.max_value = 1.0
	bar.custom_minimum_size = Vector2(0, 6)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	bat.add_child(bar)
	drone.add_child(bat)
	var auto := CheckButton.new()
	auto.text = "SEL_DRONE_AUTO"
	auto.tooltip_text = "SEL_DRONE_AUTO_TIP"
	auto.focus_mode = Control.FOCUS_NONE
	auto.toggled.connect(_on_auto)
	drone.add_child(auto)
	# Sub-option of auto-investigate (core: set_drone_auto_radar, off by default).
	var auto_radar := CheckButton.new()
	auto_radar.text = "SEL_DRONE_AUTO_RADAR"
	auto_radar.tooltip_text = "SEL_DRONE_AUTO_RADAR_TIP"
	auto_radar.focus_mode = Control.FOCUS_NONE
	auto_radar.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	auto_radar.toggled.connect(_on_auto_radar)
	drone.add_child(UIKit.margin(auto_radar, 16, 0, 0, 0))
	var btns := UIKit.hbox(8)
	var send := UIKit.button("", "ButtonPrimary", "drone")
	send.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	send.toggle_mode = true
	send.focus_mode = Control.FOCUS_NONE
	send.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	send.custom_minimum_size = Vector2(0, 38)
	send.pressed.connect(_on_send)
	btns.add_child(send)
	var recall := UIKit.button("", "", "return")
	recall.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	recall.focus_mode = Control.FOCUS_NONE
	recall.custom_minimum_size = Vector2(0, 38)
	recall.pressed.connect(_on_recall)
	btns.add_child(recall)
	drone.add_child(btns)
	var dnote := UIKit.value_label("HudCaption")
	dnote.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	drone.add_child(dnote)
	add_child(drone)

	# Radar tower.
	var radar := UIKit.vbox(6)
	radar.add_child(_fact_row("range", "radar", "SEL_RADAR_RANGE"))
	radar.add_child(_fact_row("in_range", "horde", "SEL_RADAR_CONTACTS"))
	radar.add_child(_fact_row("sweep", "rotate", "SEL_RADAR_SWEEP"))
	add_child(radar)

	# Motion sensor.
	var sensor := UIKit.vbox(6)
	sensor.add_child(_fact_row("sensor_status", "motion_sensor", "SEL_SENSOR_STATUS"))
	sensor.add_child(_fact_row("sensor_range", "radar", "SEL_SENSOR_RANGE"))
	add_child(sensor)

	_rows.merge({"drone": drone, "bar": bar, "auto": auto, "auto_radar": auto_radar, "send": send, "recall": recall, "dnote": dnote,
			"radar": radar, "sensor": sensor})


func _fact_row(key: String, icon_name: String, caption: String) -> HBoxContainer:
	var r := UIKit.hbox(8)
	r.add_child(UIKit.icon(icon_name, 14))
	r.add_child(UIKit.label(caption, "HudCaption"))
	r.add_child(UIKit.spacer())
	var v := UIKit.value_label("HudValueSmall", T.TEXT)
	v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	r.add_child(v)
	_rows[key] = v
	return r


## Shows the part for `kind` and returns true, or hides itself and returns false. `status` is
## the selection header's status label (the sensor and radar override "Powered").
func refresh(kind: String, cell: Vector2i, info: Dictionary, state: Dictionary, status: Label) -> bool:
	_cell = cell
	var shown := kind in ["drone_station", "radar_tower", "motion_sensor"]
	visible = shown
	if not shown:
		return false
	_rows.drone.visible = kind == "drone_station"
	_rows.radar.visible = kind == "radar_tower"
	_rows.sensor.visible = kind == "motion_sensor"
	match kind:
		"drone_station": _refresh_drone(info, status)
		"radar_tower": _refresh_radar(info, status)
		"motion_sensor": _refresh_sensor(info, status)
	return true


func _refresh_drone(info: Dictionary, status: Label) -> void:
	_station = info.get("origin", _cell)
	_drone = build.drone_for(_station) if build else {}
	var has := not _drone.is_empty()
	var st := str(_drone.get("state", "docked"))
	var bat := clampf(float(_drone.get("battery", 0.0)), 0.0, 1.0)
	var flying := st in ["outbound", "on_station", "returning"]
	# Recalled: holds on the pad until fully charged and a newer alert comes in (core 3e).
	var recalled := has and not flying and bool(_drone.get("recalled", false))
	var v: Label = _rows.drone_state
	v.text = tr(Catalog.DRONE_STATES.get(st, "DRONE_DOCKED")) if has else tr("SEL_DRONE_NONE")
	if recalled:
		v.text = "%s · %s" % [v.text, tr("DRONE_RECALLED")]
	var col := T.OK
	match st:
		"charging": col = T.ACCENT
		"outbound", "on_station": col = T.INFO
		"returning": col = T.TEXT_MUTED
	v.add_theme_color_override(&"font_color", col if has else T.TEXT_MUTED)
	var b: Label = _rows.battery
	b.text = "%d%%" % roundi(bat * 100.0)
	b.add_theme_color_override(&"font_color", T.DANGER if bat < Catalog.DRONE_MIN_BATTERY else T.TEXT)
	var bar: ProgressBar = _rows.bar
	bar.value = bat
	bar.theme_type_variation = "BarOk" if bat >= 0.6 else ("BarAccent" if bat >= Catalog.DRONE_MIN_BATTERY else "BarDanger")
	var auto: CheckButton = _rows.auto
	auto.set_pressed_no_signal(bool(_drone.get("auto", true)))
	auto.disabled = not has or not world.has_method("set_drone_auto")
	var ar: CheckButton = _rows.auto_radar
	ar.set_pressed_no_signal(bool(_drone.get("auto_radar", false)))
	ar.visible = world.has_method("set_drone_auto_radar")
	ar.disabled = not has or not auto.button_pressed
	var send: Button = _rows.send
	var aiming: bool = build != null and build.tool == "drone_target" and build.drone_station == _station
	send.text = tr("SEL_DRONE_SEND")
	send.set_pressed_no_signal(aiming)
	# The core refuses only a drone on the pad below 30 %; an airborne drone can be re-tasked.
	var low := bat < Catalog.DRONE_MIN_BATTERY and not flying
	send.disabled = not has or low or not world.has_method("drone_investigate")
	var recall: Button = _rows.recall
	recall.text = tr("SEL_DRONE_RECALL")
	recall.disabled = not (st in ["outbound", "on_station"]) or not world.has_method("drone_recall")
	var note: Label = _rows.dnote
	var ncol := T.TEXT_MUTED
	if aiming:
		note.text = tr("SEL_DRONE_HINT_AIM")
		ncol = T.ACCENT
	elif has and low:
		note.text = tr("SEL_DRONE_NEEDS_CHARGE").format({"p": roundi(bat * 100.0)})
		ncol = T.DANGER
	elif recalled:
		note.text = tr("SEL_DRONE_RECALLED_NOTE")
	elif flying:
		var t: Vector2 = _drone.get("target", Vector2.ZERO)
		var home: Vector3 = build.footprint_centre(info)
		var p := Catalog.point_to_world(t.x, t.y)
		note.text = tr("SEL_DRONE_FLYING").format({"m": Settings.fmt_int(roundi(Vector2(p.x - home.x, p.z - home.z).length())),
				"dir": tr("DIRS_" + Catalog.COMPASS[Catalog.compass(home, p)]),
				"s": Settings.fmt_int(roundi(bat * Catalog.DRONE_ENDURANCE_S))})
	else:
		note.text = tr("SEL_DRONE_FACTS").format({"m": Settings.fmt_int(roundi(Catalog.DRONE_VISION_M)),
				"s": Settings.fmt_int(roundi(Catalog.DRONE_ENDURANCE_S))})
	note.add_theme_color_override(&"font_color", ncol)
	if not bool(info.get("powered", false)) and st == "charging":
		status.text = tr("SEL_DRONE_NO_CHARGE")
		status.add_theme_color_override(&"font_color", T.DANGER)


func _refresh_radar(info: Dictionary, status: Label) -> void:
	var on := bool(info.get("powered", false))
	var r := float(info.get("radar_range_m", build.radar_range() if build else Catalog.RADAR_RANGE_M))
	var rv: Label = _rows.range
	rv.text = tr("SEL_METRES").format({"n": Settings.fmt_int(roundi(r))})
	if r > Catalog.RADAR_RANGE_M + 1.0:
		rv.text = tr("SEL_RADAR_RANGE_UP").format({"n": Settings.fmt_int(roundi(r)),
				"p": roundi((r / Catalog.RADAR_RANGE_M - 1.0) * 100.0)})
	var centre: Vector3 = build.footprint_centre(info) if build else Vector3.ZERO
	# Radar contacts within its range (the core counts them in contacts_in_range).
	var n := 0
	var walkers := 0
	if world.has_method("get_contacts"):
		for c in world.call("get_contacts"):
			var p := Catalog.point_to_world(float(c.get("x", 0.0)), float(c.get("y", 0.0)))
			if str(c.get("source", "")) == "radar" and Vector2(p.x - centre.x, p.z - centre.z).length() <= r:
				n += 1
				walkers += int(c.get("count_est", 0))
	n = int(info.get("contacts_in_range", n))
	var iv: Label = _rows.in_range
	iv.text = tr("SEL_RADAR_CONTACTS_VALUE").format({"n": Settings.fmt_int(n), "w": Settings.fmt_int(walkers)}) if n > 0 \
			else tr("SEL_RADAR_CONTACTS_NONE")
	iv.add_theme_color_override(&"font_color", T.ACCENT if n > 0 else T.TEXT_MUTED)
	var sv: Label = _rows.sweep
	sv.text = tr("SEL_RADAR_SWEEP_VALUE").format({"s": roundi(float(info.get("sweep_s", Catalog.RADAR_SWEEP_S)))}) if on else tr("SEL_OFF")
	sv.add_theme_color_override(&"font_color", T.TEXT if on else T.TEXT_MUTED)
	if not on:
		status.text = tr("SEL_UNPOWERED_OFF")
		status.add_theme_color_override(&"font_color", T.DANGER)


func _refresh_sensor(info: Dictionary, status: Label) -> void:
	var on := bool(info.get("sensor_active", info.get("powered", false))) and bool(info.get("powered", true))
	var n := int(info.get("sensor_count", 0))
	var v: Label = _rows.sensor_status
	if not on:
		v.text = tr("SEL_OFF")
		v.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		status.text = tr("SEL_UNPOWERED_OFF")
		status.add_theme_color_override(&"font_color", T.DANGER)
	elif n > 0:
		v.text = tr("SEL_SENSOR_MOTION").format({"n": Settings.fmt_int(n)})
		v.add_theme_color_override(&"font_color", T.DANGER)
		status.text = tr("SEL_SENSOR_TRIGGERED")
		status.add_theme_color_override(&"font_color", T.DANGER)
	else:
		v.text = tr("SEL_SENSOR_WATCHING")
		v.add_theme_color_override(&"font_color", T.OK)
	var rv: Label = _rows.sensor_range
	rv.text = tr("SEL_METRES").format({"n": Settings.fmt_int(roundi(Catalog.SENSOR_RADIUS_M))})
	if bool(info.get("on_wall", false)):
		rv.text = tr("SEL_SENSOR_ON_WALL").format({"n": Settings.fmt_int(roundi(Catalog.SENSOR_RADIUS_M))})


func _on_auto(on: bool) -> void:
	if world and world.has_method("set_drone_auto"):
		world.call("set_drone_auto", _station, on)
		if hud:
			hud.show_toast(tr("TOAST_DRONE_AUTO_ON" if on else "TOAST_DRONE_AUTO_OFF"))


func _on_auto_radar(on: bool) -> void:
	if world and world.has_method("set_drone_auto_radar"):
		world.call("set_drone_auto_radar", _station, on)


func _on_send() -> void:
	if build:
		build.start_drone_tool(_station)


func _on_recall() -> void:
	if world and world.has_method("drone_recall"):
		world.call("drone_recall", _station)
		if hud:
			hud.show_toast(tr("TOAST_DRONE_RECALLED"))
