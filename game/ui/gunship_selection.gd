extends VBoxContainer
## Selection panel section for the airstrip and its Spectre gunship (air wing, part 1). Lives inside
## the HUD's selection panel, between the facts and the actions:
##  - gunship state, the three guns (25 mm / 40 mm / 105 mm) as ammo bars, the timer of the moment
##    (landing, flying out, station time, rearm progress), ground crew effect, kills this sortie;
##  - "Request Spectre gunship (400 CP)" while the strip is empty, else "Orbit area" (click tool)
##    and "Return".
## Disabled buttons say why in their tooltip (DPWorld.can_request_gunship / can_gunship_order). Reads
## get_cell_info().gunship; every key is optional, so an older core just shows an empty strip.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

var world: Node
var build: Node   # build_controller.gd
var hud: Node     # hud.gd (toasts)

var _strip := Vector2i(-1, -1)
var _rows := {}
var _guns := {}   # weapon id -> {box, value, bar}


func _init() -> void:
	add_theme_constant_override(&"separation", 8)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	var facts := UIKit.vbox(6)
	facts.add_child(_fact_row("state", "gunship", "SEL_GUNSHIP_STATE"))

	# The three guns: caption + rounds left, a thin bar each; the tooltip says what each one hunts.
	var guns := UIKit.vbox(6)
	var gh := UIKit.hbox(8)
	gh.add_child(UIKit.icon("ammo", 14))
	gh.add_child(UIKit.label("SEL_GUNSHIP_GUNS", "HudCaption"))
	guns.add_child(gh)
	for w in Catalog.GUNSHIP_GUNS:
		var g: Dictionary = Catalog.GUNSHIP_GUNS[w]
		var box := UIKit.vbox(3)
		box.mouse_filter = Control.MOUSE_FILTER_PASS
		var r := UIKit.hbox(8)
		r.mouse_filter = Control.MOUSE_FILTER_PASS
		var tag := UIKit.label(str(g.short), "HudValueSmall", T.ACCENT)
		tag.custom_minimum_size = Vector2(52, 0)
		r.add_child(tag)
		r.add_child(UIKit.label(str(g.name), "HudCaption"))
		r.add_child(UIKit.spacer())
		var v := UIKit.value_label("HudValueSmall", T.TEXT)
		v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		r.add_child(v)
		box.add_child(r)
		var bar := _bar("BarAccent")
		bar.max_value = int(g.max)
		box.add_child(bar)
		guns.add_child(box)
		_guns[w] = {"box": box, "value": v, "bar": bar, "tag": tag}
	facts.add_child(guns)

	var timer := UIKit.vbox(4)
	var trow := UIKit.hbox(8)
	trow.add_child(UIKit.icon("clock", 14))
	var tcap := UIKit.value_label("HudCaption")
	trow.add_child(tcap)
	trow.add_child(UIKit.spacer())
	var tval := UIKit.value_label("HudValueSmall", T.TEXT)
	tval.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	trow.add_child(tval)
	timer.add_child(trow)
	var tbar := _bar("BarAccent")
	tbar.max_value = 1.0
	timer.add_child(tbar)
	facts.add_child(timer)
	facts.add_child(_fact_row("crew", "people", "SEL_GUNSHIP_CREW"))
	facts.add_child(_fact_row("kills", "kills", "SEL_HELI_KILLS"))
	add_child(facts)

	var request := UIKit.button("", "ButtonPrimary", "gunship")
	request.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	request.focus_mode = Control.FOCUS_NONE
	request.custom_minimum_size = Vector2(0, 38)
	request.pressed.connect(func() -> void:
		if build:
			build.request_gunship(_strip)
		_refresh_now())
	add_child(request)

	var seat := UIKit.button("GUNNER_TAKE_SEAT", "ButtonPrimary", "gunship")
	seat.focus_mode = Control.FOCUS_NONE
	seat.custom_minimum_size = Vector2(0, 38)
	seat.pressed.connect(func() -> void:
		if build:
			build.gunner_requested.emit(_strip))
	add_child(seat)

	# Orders: Orbit area (the main order, a click tool) wide, Return beside it.
	var orders := UIKit.hbox(8)
	var orbit := UIKit.button("", "ButtonPrimary", "gunship")
	orbit.toggle_mode = true
	orbit.size_flags_stretch_ratio = 1.8
	var ret := UIKit.button("", "", "return")
	for b in [orbit, ret]:
		(b as Button).auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		(b as Button).focus_mode = Control.FOCUS_NONE
		(b as Button).size_flags_horizontal = Control.SIZE_EXPAND_FILL
		(b as Button).custom_minimum_size = Vector2(0, 38)
		orders.add_child(b)
	orbit.pressed.connect(func() -> void:
		if build:
			build.start_gunship_tool(_strip))
	ret.pressed.connect(func() -> void:
		if build:
			build.order_gunship(_strip, "return")
		_refresh_now())
	add_child(orders)

	var note := UIKit.value_label("HudCaption")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(note)
	_rows.merge({"guns": guns, "timer": timer, "tcap": tcap, "tval": tval, "tbar": tbar, "request": request,
		"orders": orders, "orbit": orbit, "return": ret, "note": note, "seat": seat})


func _bar(variation: String) -> ProgressBar:
	var bar := ProgressBar.new()
	bar.theme_type_variation = variation
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(0, 6)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return bar


func _fact_row(key: String, icon_name: String, caption: String) -> HBoxContainer:
	var r := UIKit.hbox(8)
	r.add_child(UIKit.icon(icon_name, 14))
	r.add_child(UIKit.label(caption, "HudCaption"))
	r.add_child(UIKit.spacer())
	var v := UIKit.value_label("HudValueSmall", T.TEXT)
	v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	r.add_child(v)
	_rows[key] = v
	_rows[key + "_row"] = r
	return r


## State label key for a gunship dict.
static func state_key(g: Dictionary) -> String:
	return Catalog.GUNSHIP_STATES.get(str(g.get("state", "none")), "GUNSHIP_STATE_NONE")


## Colour of a gunship state: none muted, ready green, everything busy or flying Sodium.
static func state_color(g: Dictionary) -> Color:
	match str(g.get("state", "none")):
		"none", "":
			return T.TEXT_MUTED
		"parked":
			return T.OK
	return T.ACCENT


## Ammo dictionaries of a gunship dict (missing keys: full).
static func ammo_of(g: Dictionary) -> Dictionary:
	var out := {}
	var a: Variant = g.get("ammo", {})
	var m: Variant = g.get("ammo_max", {})
	for w in Catalog.GUNSHIP_GUNS:
		var mx := int((m as Dictionary).get(w, Catalog.GUNSHIP_GUNS[w].max)) if m is Dictionary else int(Catalog.GUNSHIP_GUNS[w].max)
		var left := int((a as Dictionary).get(w, mx)) if a is Dictionary else mx
		out[w] = Vector2i(left, maxi(1, mx))
	return out


## Tooltip: the button's own tip, plus the reason on a second line when it cannot be pressed.
static func tip_with_reason(tip: String, reason: String, requires := "") -> String:
	if reason == "":
		return tip
	var why := TranslationServer.translate(Catalog.gunship_reason(reason))
	if reason == "ERR_NOT_RESEARCHED" and requires != "":
		why = String(TranslationServer.translate("ERR_NOT_RESEARCHED_NODE")).format(
				{"name": TranslationServer.translate(Catalog.research_name_key(requires))})
	return "%s\n%s" % [tip, why]


## Seconds until the gunship is back on the strip (inbound / returning), from where it is.
static func eta_home(g: Dictionary, strip: Vector3) -> int:
	var d := Vector2(float(g.get("x", strip.x)) - strip.x, float(g.get("y", strip.z)) - strip.z).length()
	return maxi(1, ceili(d / Catalog.GUNSHIP_SPEED_MS + 6.0))


func _refresh_now() -> void:
	if hud and hud.has_method("refresh_selection_now"):
		hud.refresh_selection_now()


## Shows the section for an airstrip and returns true, or hides itself and returns false. `status` is
## the selection header's status label (the gunship state replaces it).
func refresh(kind: String, cell: Vector2i, info: Dictionary, status: Label) -> bool:
	var shown := kind == "airstrip"
	visible = shown
	if not shown:
		return false
	_strip = info.get("origin", cell)
	var gv: Variant = info.get("gunship", {})
	var g: Dictionary = gv if gv is Dictionary else {}
	var st := str(g.get("state", "none"))
	var present := not g.is_empty() and st != "none"
	var flying := st in Catalog.HELI_AIR_STATES
	var crew := int(info.get("jobs_filled", 0))
	var jobs := int(info.get("jobs", Catalog.AIRSTRIP_CREW))

	# State and guns.
	var sv: Label = _rows.state
	sv.text = tr(state_key(g))
	sv.add_theme_color_override(&"font_color", state_color(g))
	(_rows.guns as Control).visible = present
	(_rows.kills_row as Control).visible = present
	var ammo := ammo_of(g)
	for w in _guns:
		var a: Vector2i = ammo[w]
		var gw: Dictionary = _guns[w]
		(gw.value as Label).text = "%s / %s" % [Settings.fmt_int(a.x), Settings.fmt_int(a.y)]
		(gw.value as Label).add_theme_color_override(&"font_color", T.TEXT if a.x > 0 else T.TEXT_MUTED)
		var bar: ProgressBar = gw.bar
		bar.max_value = a.y
		bar.value = a.x
		bar.theme_type_variation = "BarDanger" if a.x < a.y * 0.2 else "BarAccent"
		(gw.tag as Label).add_theme_color_override(&"font_color", T.ACCENT if a.x > 0 else T.TEXT_MUTED)
		(gw.box as Control).tooltip_text = tr(str(Catalog.GUNSHIP_GUNS[w].rule))
	var kills := int(g.get("kills", 0))
	(_rows.kills as Label).text = Settings.fmt_int(kills)
	(_rows.kills as Label).add_theme_color_override(&"font_color", T.ACCENT if kills > 0 else T.TEXT)

	# Ground crew: what it means for the rearm (the generic Workers row shows the pips).
	var cl: Label = _rows.crew
	cl.text = "%d / %d" % [crew, jobs]
	cl.add_theme_color_override(&"font_color", T.DANGER if crew == 0 else T.ACCENT)
	(_rows.crew_row as Control).tooltip_text = tr("SEL_GUNSHIP_CREW_TIP")
	# The generic Workers row already counts them; this row only shows up as a warning.
	(_rows.crew_row as Control).visible = crew < jobs

	# Timer row: landing, flying out, station time or rearm.
	var timer: Control = _rows.timer
	var tcap: Label = _rows.tcap
	var tval: Label = _rows.tval
	var tbar: ProgressBar = _rows.tbar
	timer.visible = false
	tbar.visible = true
	var strip: Vector3 = build.footprint_centre(info) if build else Vector3.ZERO
	if st == "rearming" or (st == "parked" and float(g.get("rearm", 0.0)) > 0.0):
		var left := maxf(0.0, float(g.get("rearm", 0.0)))
		timer.visible = true
		tcap.text = tr("SEL_HELI_REARM")
		tval.text = tr("SEL_GUNSHIP_REARM_WAIT") if crew == 0 else tr("SEL_HELI_REARM_LEFT").format({"s": Settings.fmt_int(ceili(left))})
		tval.add_theme_color_override(&"font_color", T.DANGER if crew == 0 else T.TEXT)
		tbar.value = 1.0 - clampf(left / Catalog.GUNSHIP_REARM_S, 0.0, 1.0)
	elif st == "on_station":
		var left := maxf(0.0, float(g.get("station_left", Catalog.GUNSHIP_STATION_S)))
		timer.visible = true
		tcap.text = tr("SEL_HELI_STATION")
		tval.text = tr("SEL_HELI_STATION_LEFT").format({"s": Settings.fmt_int(ceili(left))})
		tval.add_theme_color_override(&"font_color", T.TEXT)
		tbar.value = clampf(left / Catalog.GUNSHIP_STATION_S, 0.0, 1.0)
	elif st == "outbound":
		var d := Vector2(float(g.get("tx", 0.0)) - float(g.get("x", 0.0)), float(g.get("ty", 0.0)) - float(g.get("y", 0.0))).length()
		timer.visible = true
		tcap.text = tr("SEL_HELI_ETA")
		tval.text = tr("SEL_GUNSHIP_ORBIT_IN").format({"s": Settings.fmt_int(maxi(1, ceili(maxf(0.0, d - Catalog.GUNSHIP_ORBIT_M) / Catalog.GUNSHIP_SPEED_MS)))})
		tval.add_theme_color_override(&"font_color", T.TEXT)
		tbar.visible = false
	elif st == "inbound" or st == "returning":
		timer.visible = true
		tcap.text = tr("SEL_HELI_ETA")
		tval.text = tr("SEL_GUNSHIP_LANDS_IN").format({"s": Settings.fmt_int(eta_home(g, strip))})
		tval.add_theme_color_override(&"font_color", T.TEXT)
		tbar.visible = false

	# Buttons.
	var request: Button = _rows.request
	var orders: Control = _rows.orders
	request.visible = not present
	orders.visible = present
	var seat: Button = _rows.seat
	seat.visible = present and world.has_method("gunship_gunner")
	seat.disabled = st != "on_station"
	seat.tooltip_text = tr("GUNNER_TAKE_SEAT_TIP" if st == "on_station" else "GUNNER_NOT_ON_STATION")
	if not present:
		var rq: Dictionary = world.call("can_request_gunship", _strip) if world.has_method("can_request_gunship") else \
				{"ok": false, "reason": "ERR_GUNSHIP_REFUSED"}
		var cost := int(rq.get("cost", Catalog.GUNSHIP_CP))
		request.text = tr("GUNSHIP_REQUEST").format({"cp": Settings.fmt_int(cost)})
		request.disabled = not bool(rq.get("ok", false))
		var eta := float(rq.get("eta", -1.0))
		var tip := tr("GUNSHIP_REQUEST_TIP_ETA").format({"s": Settings.fmt_int(ceili(eta))}) if eta > 0.0 else tr("GUNSHIP_REQUEST_TIP")
		request.tooltip_text = tip_with_reason(tip, str(rq.get("reason", "")) if request.disabled else "",
				str(rq.get("requires", "")))
	else:
		var can := world.has_method("can_gunship_order")
		var orbit: Button = _rows.orbit
		orbit.text = tr("GUNSHIP_ORDER_ORBIT")
		# Probed off the map: ERR_OFF_MAP means every other check passed.
		var po: Dictionary = world.call("can_gunship_order", _strip, "orbit", -1.0, -1.0) if can else {"reason": "ERR_GUNSHIP_REFUSED"}
		var ro := str(po.get("reason", ""))
		orbit.disabled = not can or not (ro == "ERR_OFF_MAP" or bool(po.get("ok", false)))
		orbit.set_pressed_no_signal(build != null and build.tool == "gunship_orbit" and build.gunship_strip == _strip)
		orbit.tooltip_text = tip_with_reason(tr("GUNSHIP_ORDER_ORBIT_TIP").format({"r": roundi(Catalog.GUNSHIP_ORBIT_M),
				"z": roundi(Catalog.GUNSHIP_ZONE_M), "s": roundi(Catalog.GUNSHIP_STATION_S), "f": Catalog.GUNSHIP_FUEL_L}),
				ro if orbit.disabled else "")
		var ret: Button = _rows["return"]
		ret.text = tr("HELI_ORDER_RETURN")
		var pr: Dictionary = world.call("can_gunship_order", _strip, "return", 0.0, 0.0) if can else {"reason": "ERR_GUNSHIP_REFUSED"}
		var rr := str(pr.get("reason", ""))
		ret.disabled = not bool(pr.get("ok", false)) or not flying or st == "returning"
		var rtip := tr("GUNSHIP_ORDER_RETURN_TIP")
		if bool(pr.get("ok", false)) and not flying:
			rtip += "\n" + tr("GUNSHIP_RETURN_ON_STRIP")
		ret.tooltip_text = tip_with_reason(rtip, rr if not bool(pr.get("ok", false)) else "")

	# Note under the buttons.
	var note: Label = _rows.note
	var ncol := T.TEXT_MUTED
	var aiming: bool = build != null and build.tool == "gunship_orbit" and build.gunship_strip == _strip
	if not present:
		var locked := world.has_method("can_request_gunship") and \
				str(world.call("can_request_gunship", _strip).get("reason", "")) == "ERR_NOT_RESEARCHED"
		note.text = tr("SEL_GUNSHIP_NOTE_LOCKED") if locked else tr("SEL_GUNSHIP_NOTE_NONE").format({"cp": Catalog.GUNSHIP_CP})
	elif aiming:
		note.text = tr("SEL_GUNSHIP_HINT_AIM")
		ncol = T.ACCENT
	elif crew == 0:
		note.text = tr("SEL_GUNSHIP_NOTE_NO_CREW")
		ncol = T.DANGER
	else:
		note.text = tr("SEL_GUNSHIP_FACTS")
	note.add_theme_color_override(&"font_color", ncol)

	status.text = tr(state_key(g))
	status.add_theme_color_override(&"font_color", state_color(g))
	return true
