extends VBoxContainer
## Selection panel section for a helipad and its attack helicopter (air wing). Lives inside the
## HUD's selection panel, between the facts and the actions:
##  - helicopter state, 30 mm rounds (bar), rockets (eight pips), station time / rearm / inbound
##    progress, kills this sortie;
##  - "Request attack helicopter (150 CP)" while the pad is empty, else "Attack area" (click tool),
##    "Guard base" and "Return".
## Disabled buttons say why in their tooltip (DPWorld.can_request_heli / can_heli_order). Reads
## get_cell_info().heli; every key is optional, so an older core just shows an empty pad.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

var world: Node
var build: Node   # build_controller.gd
var hud: Node     # hud.gd (toasts)

var _pad := Vector2i(-1, -1)
var _rows := {}


func _init() -> void:
	add_theme_constant_override(&"separation", 8)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	var facts := UIKit.vbox(6)
	facts.add_child(_fact_row("state", "attack_heli", "SEL_HELI_STATE"))
	var rounds := UIKit.vbox(4)
	rounds.add_child(_fact_row("rounds", "ammo", "SEL_HELI_ROUNDS"))
	var rbar := _bar("BarAccent")
	rbar.max_value = Catalog.HELI_ROUNDS
	rounds.add_child(rbar)
	facts.add_child(rounds)
	var rk := UIKit.hbox(8)
	rk.add_child(UIKit.icon("mines", 14))
	rk.add_child(UIKit.label("SEL_HELI_ROCKETS", "HudCaption"))
	rk.add_child(UIKit.spacer())
	var pips := UIKit.hbox(3)
	pips.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	for i in Catalog.HELI_ROCKETS:
		var p := ColorRect.new()
		p.custom_minimum_size = Vector2(9, 12)
		p.mouse_filter = Control.MOUSE_FILTER_IGNORE
		pips.add_child(p)
	rk.add_child(pips)
	var rkv := UIKit.value_label("HudValueSmall", T.TEXT)
	rkv.custom_minimum_size = Vector2(34, 0)
	rkv.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	rk.add_child(rkv)
	facts.add_child(rk)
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
	facts.add_child(_fact_row("kills", "kills", "SEL_HELI_KILLS"))
	add_child(facts)

	var request := UIKit.button("", "ButtonPrimary", "attack_heli")
	request.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	request.focus_mode = Control.FOCUS_NONE
	request.custom_minimum_size = Vector2(0, 38)
	request.pressed.connect(func() -> void:
		if build:
			build.request_heli(_pad)
		_refresh_now())
	add_child(request)

	var orders := UIKit.vbox(8)
	var attack := UIKit.button("", "ButtonPrimary", "attack_heli")
	attack.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	attack.toggle_mode = true
	attack.focus_mode = Control.FOCUS_NONE
	attack.custom_minimum_size = Vector2(0, 38)
	attack.pressed.connect(func() -> void:
		if build:
			build.start_heli_tool(_pad))
	orders.add_child(attack)
	var row := UIKit.hbox(8)
	var guard := UIKit.button("", "", "guard")
	var ret := UIKit.button("", "", "return")
	for b in [guard, ret]:
		(b as Button).auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		(b as Button).focus_mode = Control.FOCUS_NONE
		(b as Button).size_flags_horizontal = Control.SIZE_EXPAND_FILL
		(b as Button).custom_minimum_size = Vector2(0, 36)
		row.add_child(b)
	guard.pressed.connect(func() -> void:
		if build:
			build.order_heli(_pad, "guard")
		_refresh_now())
	ret.pressed.connect(func() -> void:
		if build:
			build.order_heli(_pad, "return")
		_refresh_now())
	orders.add_child(row)
	add_child(orders)

	var note := UIKit.value_label("HudCaption")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(note)
	_rows.merge({"rbar": rbar, "rounds_box": rounds, "pips": pips, "rockets": rkv, "rockets_box": rk,
		"timer": timer, "tcap": tcap, "tval": tval, "tbar": tbar, "request": request, "orders": orders,
		"attack": attack, "guard": guard, "return": ret, "note": note})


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


## State label key for a helicopter dict ("guarding" for a guard order on station).
static func state_key(h: Dictionary) -> String:
	var st := str(h.get("state", "none"))
	if st == "on_station" and str(h.get("order", "")) == "guard":
		return "HELI_STATE_GUARDING"
	return Catalog.HELI_STATES.get(st, "HELI_STATE_NONE")


## Colour of a helicopter state: none muted, ready green, everything busy or flying Sodium.
static func state_color(h: Dictionary) -> Color:
	match str(h.get("state", "none")):
		"none", "":
			return T.TEXT_MUTED
		"parked":
			return T.OK
	return T.ACCENT


## Tooltip: the button's own tip, plus the reason on a second line when it cannot be pressed.
static func tip_with_reason(tip: String, reason: String, requires := "") -> String:
	if reason == "":
		return tip
	var why := TranslationServer.translate(Catalog.heli_reason(reason))
	if reason == "ERR_NOT_RESEARCHED" and requires != "":
		why = String(TranslationServer.translate("ERR_NOT_RESEARCHED_NODE")).format(
				{"name": TranslationServer.translate(Catalog.research_name_key(requires))})
	return "%s\n%s" % [tip, why]


func _refresh_now() -> void:
	if hud and hud.has_method("refresh_selection_now"):
		hud.refresh_selection_now()


## Shows the section for a helipad and returns true, or hides itself and returns false. `status` is
## the selection header's status label (the helicopter state replaces it).
func refresh(kind: String, cell: Vector2i, info: Dictionary, status: Label) -> bool:
	var shown := kind == "helipad"
	visible = shown
	if not shown:
		return false
	_pad = info.get("origin", cell)
	var hv: Variant = info.get("heli", {})
	var h: Dictionary = hv if hv is Dictionary else {}
	var present := not h.is_empty() and str(h.get("state", "none")) != "none"
	var st := str(h.get("state", "none"))
	var flying := st in Catalog.HELI_AIR_STATES

	# Facts.
	var sv: Label = _rows.state
	sv.text = tr(state_key(h))
	sv.add_theme_color_override(&"font_color", state_color(h))
	for k in ["rounds_box", "rockets_box", "kills_row"]:
		(_rows[k] as Control).visible = present
	var rounds := int(h.get("rounds", Catalog.HELI_ROUNDS))
	var rockets := int(h.get("rockets", Catalog.HELI_ROCKETS))
	(_rows.rounds as Label).text = "%s / %s" % [Settings.fmt_int(rounds), Settings.fmt_int(Catalog.HELI_ROUNDS)]
	var rbar: ProgressBar = _rows.rbar
	rbar.value = rounds
	rbar.theme_type_variation = "BarDanger" if rounds < Catalog.HELI_ROUNDS * 0.2 else "BarAccent"
	var pips: HBoxContainer = _rows.pips
	for i in pips.get_child_count():
		(pips.get_child(i) as ColorRect).color = T.ACCENT if i < rockets else Color(T.TEXT, 0.14)
	(_rows.rockets as Label).text = "%d / %d" % [rockets, Catalog.HELI_ROCKETS]
	var kills := int(h.get("kills", 0))
	(_rows.kills as Label).text = Settings.fmt_int(kills)
	(_rows.kills as Label).add_theme_color_override(&"font_color", T.ACCENT if kills > 0 else T.TEXT)

	# Timer row: inbound ETA, rearm progress or station time.
	var timer: Control = _rows.timer
	var tcap: Label = _rows.tcap
	var tval: Label = _rows.tval
	var tbar: ProgressBar = _rows.tbar
	timer.visible = false
	tbar.visible = true
	if st == "rearming":
		var left := maxf(0.0, float(h.get("rearm", 0.0)))
		timer.visible = true
		tcap.text = tr("SEL_HELI_REARM")
		tval.text = tr("SEL_HELI_REARM_LEFT").format({"s": Settings.fmt_int(ceili(left))})
		tbar.value = 1.0 - clampf(left / Catalog.HELI_REARM_S, 0.0, 1.0)
	elif flying and str(h.get("order", "")) == "attack":
		var left := maxf(0.0, float(h.get("station_left", Catalog.HELI_STATION_S)))
		timer.visible = true
		tcap.text = tr("SEL_HELI_STATION")
		tval.text = tr("SEL_HELI_STATION_LEFT").format({"s": Settings.fmt_int(ceili(left))})
		tbar.value = clampf(left / Catalog.HELI_STATION_S, 0.0, 1.0)
	elif flying and str(h.get("order", "")) == "guard":
		timer.visible = true
		tcap.text = tr("SEL_HELI_STATION")
		tval.text = tr("SEL_HELI_STATION_GUARD")
		tbar.visible = false
	elif st == "inbound" and world:
		# Inbound: distance to the pad over the contract speed.
		var pad: Vector3 = build.footprint_centre(info) if build else Vector3.ZERO
		var d := Vector2(float(h.get("x", pad.x)) - pad.x, float(h.get("y", pad.z)) - pad.z).length()
		timer.visible = true
		tcap.text = tr("SEL_HELI_ETA")
		tval.text = tr("SEL_HELI_INBOUND_LEFT").format({"s": Settings.fmt_int(maxi(1, ceili(d / Catalog.HELI_SPEED_MS)))})
		tbar.visible = false

	# Buttons.
	var request: Button = _rows.request
	var orders: Control = _rows.orders
	request.visible = not present
	orders.visible = present
	if not present:
		var rq: Dictionary = world.call("can_request_heli", _pad) if world.has_method("can_request_heli") else \
				{"ok": false, "reason": "ERR_HELI_REFUSED"}
		var cost := int(rq.get("cost", Catalog.HELI_CP))
		request.text = tr("HELI_REQUEST").format({"cp": Settings.fmt_int(cost)})
		request.disabled = not bool(rq.get("ok", false))
		var eta := float(rq.get("eta", -1.0))
		var tip := tr("HELI_REQUEST_TIP_ETA").format({"s": Settings.fmt_int(ceili(eta))}) if eta > 0.0 else tr("HELI_REQUEST_TIP")
		request.tooltip_text = tip_with_reason(tip, "" if request.disabled == false else str(rq.get("reason", "")),
				str(rq.get("requires", "")))
	else:
		var can := world.has_method("can_heli_order")
		var attack: Button = _rows.attack
		attack.text = tr("HELI_ORDER_ATTACK")
		# Probed off the map: ERR_OFF_MAP means every other check passed.
		var pa: Dictionary = world.call("can_heli_order", _pad, "attack", -1.0, -1.0) if can else {"reason": "ERR_HELI_REFUSED"}
		var ra := str(pa.get("reason", ""))
		attack.disabled = not can or not (ra == "ERR_OFF_MAP" or bool(pa.get("ok", false)))
		attack.set_pressed_no_signal(build != null and build.tool == "heli_attack" and build.heli_pad == _pad)
		attack.tooltip_text = tip_with_reason(tr("HELI_ORDER_ATTACK_TIP").format({"r": roundi(Catalog.HELI_ORBIT_M),
				"s": roundi(Catalog.HELI_STATION_S), "g": roundi(Catalog.HELI_GUN_RANGE_M)}), ra if attack.disabled else "")
		var guard: Button = _rows.guard
		guard.text = tr("HELI_ORDER_GUARD")
		var pg: Dictionary = world.call("can_heli_order", _pad, "guard", 0.0, 0.0) if can else {"reason": "ERR_HELI_REFUSED"}
		var guarding := flying and str(h.get("order", "")) == "guard" and st != "returning"
		guard.disabled = not bool(pg.get("ok", false)) or guarding
		guard.tooltip_text = tip_with_reason(tr("HELI_ORDER_GUARD_TIP").format({"r": roundi(Catalog.HELI_GUARD_M)}),
				str(pg.get("reason", "")) if not bool(pg.get("ok", false)) else "")
		var ret: Button = _rows["return"]
		ret.text = tr("HELI_ORDER_RETURN")
		var pr: Dictionary = world.call("can_heli_order", _pad, "return", 0.0, 0.0) if can else {"reason": "ERR_HELI_REFUSED"}
		# Return only means something in the air (on the pad the core accepts it and does nothing).
		ret.disabled = not bool(pr.get("ok", false)) or not flying or st == "returning"
		ret.tooltip_text = tip_with_reason(tr("HELI_ORDER_RETURN_TIP"), str(pr.get("reason", "")) if not bool(pr.get("ok", false)) else "")

	# Note under the buttons.
	var note: Label = _rows.note
	var ncol := T.TEXT_MUTED
	var aiming: bool = build != null and build.tool == "heli_attack" and build.heli_pad == _pad
	if not present:
		var locked := world.has_method("can_request_heli") and \
				str(world.call("can_request_heli", _pad).get("reason", "")) == "ERR_NOT_RESEARCHED"
		note.text = tr("SEL_HELI_NOTE_LOCKED") if locked else tr("SEL_HELI_NOTE_NONE").format({"cp": Catalog.HELI_CP})
	elif aiming:
		note.text = tr("SEL_HELI_HINT_AIM")
		ncol = T.ACCENT
	else:
		note.text = tr("SEL_HELI_FACTS")
	note.add_theme_color_override(&"font_color", ncol)

	status.text = tr(state_key(h))
	status.add_theme_color_override(&"font_color", state_color(h))
	return true
