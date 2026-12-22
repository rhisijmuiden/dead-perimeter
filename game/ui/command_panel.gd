extends PanelContainer
## Command panel (C, or the CP figure in the top bar; step 3d contract): requisitions from
## High Command paid in command points, the troop helicopter queue with its ETA, and the
## squad list (soldiers with HP and state, order, experience, kills). A selected squad gets
## its order tools here: Man wall (drag along a wall), Guard here (click), Return.
##
## Talks to DPWorld through get_state(), get_requisitions(), requisition(), get_squads() and
## order_squad(); the order tools themselves run in the build controller. Every key is
## optional, so an older core shows a "later build" note instead of breaking.

signal closed
signal open_research(node: String)
signal focus_point(pos: Vector3)

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const VehicleSection := preload("res://ui/vehicle_section.gd")

var world: Node
var build: Node  # build_controller.gd

var _close: Button
var _stats := {}
var _req_box: VBoxContainer
var _req_cards := {}       # id -> widgets
var _flight := {}          # inbound strip widgets
var _squad_count: Label
var _squad_box: VBoxContainer
var _squad_cards := {}     # squad id -> widgets
var _squad_sig := ""
var _scroll: ScrollContainer
var _empty: Label
var _later: Label
var _orders := {}          # order footer widgets
var _aero := {}            # step 3e aerostat row widgets
var _air := {}             # air support section widgets
var _arty := {}            # artillery section widgets (kind -> row widgets, plus "panel")
var _state := {}
## Step 3f: Troops / Vehicles tabs (the vehicle cards and list do not fit under the squads).
var tab := "troops"
var _tabs: HBoxContainer
var _troops: VBoxContainer
var _vehicles: VBoxContainer    # vehicle_section.gd


## Experience chevrons (0..3 filled of 3), drawn so they stay crisp at any size.
class Chevrons extends Control:
	var level := 0
	var color := Color.WHITE

	func _init() -> void:
		custom_minimum_size = Vector2(26, 14)
		mouse_filter = Control.MOUSE_FILTER_IGNORE

	func _draw() -> void:
		var w := 7.0
		for i in 3:
			var x := 1.0 + i * (w + 1.5)
			var on := i < level
			var col := color if on else Color(color, 0.22)
			var pts := PackedVector2Array([Vector2(x, 4), Vector2(x + w * 0.5, 0.5), Vector2(x + w, 4),
					Vector2(x + w, 8.5), Vector2(x + w * 0.5, 5), Vector2(x, 8.5)])
			draw_colored_polygon(pts, col)
			pts = PackedVector2Array([Vector2(x, 9.5), Vector2(x + w * 0.5, 6), Vector2(x + w, 9.5),
					Vector2(x + w, 13.5), Vector2(x + w * 0.5, 10), Vector2(x, 13.5)])
			if i < level:
				draw_colored_polygon(pts, Color(col, 0.55))


func _init() -> void:
	theme_type_variation = "Plate"
	mouse_filter = Control.MOUSE_FILTER_STOP


func _ready() -> void:
	var v := UIKit.vbox(12)
	add_child(UIKit.margin(v, 8, 4, 8, 6))

	# Header.
	var head := UIKit.hbox(10)
	head.add_child(UIKit.icon("command", 24, T.ACCENT))
	head.add_child(UIKit.label("CMD_TITLE", "Display"))
	head.add_child(UIKit.spacer())
	head.add_child(UIKit.key_chip("C"))
	_close = UIKit.button("", "ButtonIcon", "close")
	_close.tooltip_text = "CMD_CLOSE_TOOLTIP"
	_close.pressed.connect(func() -> void: closed.emit())
	head.add_child(_close)
	v.add_child(head)

	# Points, soldiers and beds.
	var stats := UIKit.hbox(0)
	for s in [["cp", "CMD_POINTS", "TIP_CP_CMD"], ["soldiers", "CMD_SOLDIERS", ""], ["beds", "CMD_FREE_BEDS", "TIP_FREE_BEDS"]]:
		var col := UIKit.vbox(2)
		col.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		col.mouse_filter = Control.MOUSE_FILTER_PASS
		col.tooltip_text = s[2]
		col.add_child(UIKit.label(s[1], "HudCaption"))
		var val := UIKit.value_label("HudValue")
		col.add_child(val)
		stats.add_child(col)
		_stats[s[0]] = val
	v.add_child(stats)

	v.add_child(HSeparator.new())

	# Step 3f: Troops / Vehicles.
	_tabs = UIKit.segmented([["troops", "CMD_TAB_TROOPS"], ["vehicles", "CMD_TAB_VEHICLES"]], tab,
			func(t: String) -> void: show_tab(t), false)
	for b in _tabs.get_children():
		(b as Button).size_flags_horizontal = Control.SIZE_EXPAND_FILL
		(b as Button).custom_minimum_size = Vector2(0, 34)
		(b as Button).alignment = HORIZONTAL_ALIGNMENT_CENTER
		(b as Button).icon = UIKit.icon_texture("squad" if b.get_meta("value") == "troops" else "patrol_4x4")
	v.add_child(_tabs)
	var outer := v
	v = UIKit.vbox(12)
	v.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_troops = v
	outer.add_child(v)
	# Everything but the orders scrolls, so the panel fits above the minimap on any screen.
	_scroll = ScrollContainer.new()
	_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_scroll.follow_focus = true
	v.add_child(_scroll)
	var troops_v := v
	v = UIKit.vbox(12)
	v.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_scroll.add_child(v)
	_vehicles = VehicleSection.new()
	_vehicles.visible = false
	_vehicles.open_research.connect(func(node: String) -> void: open_research.emit(node))
	_vehicles.focus_point.connect(func(p: Vector3) -> void: focus_point.emit(p))
	outer.add_child(_vehicles)

	# Requisitions.
	var rhead := UIKit.hbox(8)
	rhead.add_child(UIKit.label("CMD_REQUISITIONS", "HudTitle"))
	rhead.add_child(UIKit.spacer())
	var rsub := UIKit.label("CMD_REQUISITIONS_SUB", "HudCaption")
	rsub.size_flags_vertical = Control.SIZE_SHRINK_END
	rhead.add_child(rsub)
	v.add_child(rhead)
	_req_box = UIKit.vbox(6)
	v.add_child(_req_box)
	for id in Catalog.REQUISITIONS:
		_req_box.add_child(_req_card(id))
	v.add_child(_build_flight())
	v.add_child(_build_aerostat())
	v.add_child(_build_air())
	v.add_child(_build_arty())

	v.add_child(HSeparator.new())

	# Squads.
	var shead := UIKit.hbox(8)
	shead.add_child(UIKit.label("CMD_SQUADS", "HudTitle"))
	_squad_count = UIKit.value_label("HudCaption")
	_squad_count.size_flags_vertical = Control.SIZE_SHRINK_END
	shead.add_child(_squad_count)
	v.add_child(shead)
	_squad_box = UIKit.vbox(6)
	_squad_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_squad_box.mouse_filter = Control.MOUSE_FILTER_PASS
	v.add_child(_squad_box)
	_empty = UIKit.label("CMD_NO_SQUADS", "BodyMuted")
	_empty.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_empty.custom_minimum_size = Vector2(300, 0)
	v.add_child(_empty)
	_later = UIKit.label("CMD_UNAVAILABLE", "BodyMuted")
	_later.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_later.custom_minimum_size = Vector2(300, 0)
	_later.visible = false
	v.add_child(_later)
	troops_v.add_child(_build_orders())
	outer.size_flags_vertical = Control.SIZE_EXPAND_FILL


## Step 3f: switches between the Troops and the Vehicles tab.
func show_tab(t: String) -> void:
	tab = t
	if _tabs:
		UIKit.set_segmented(_tabs, t)
	if _troops:
		_troops.visible = t == "troops"
		_vehicles.visible = t == "vehicles"
	if world and is_node_ready():
		refresh(_state if not _state.is_empty() else world.call("get_state"))


func vehicle_section() -> Node:
	return _vehicles


## Focus the first control, for keyboard users who opened the panel with C.
func focus_first() -> void:
	if tab == "vehicles" and _vehicles.focus_first():
		return
	for id in _req_cards:
		var b: Button = _req_cards[id].button
		if not b.disabled:
			b.grab_focus()
			return
	_close.grab_focus()


# --- Requisition cards -------------------------------------------------------------

func _req_card(id: String) -> Control:
	var meta: Array = Catalog.REQUISITIONS[id]
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.55)
	sb.border_color = T.LINE
	sb.border_width_left = 1
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	var col := UIKit.vbox(4)
	var h := UIKit.hbox(12)
	var badge := PanelContainer.new()
	var bsb := StyleBoxFlat.new()
	bsb.bg_color = T.BG
	bsb.border_color = T.LINE
	bsb.set_border_width_all(1)
	badge.add_theme_stylebox_override(&"panel", bsb)
	badge.custom_minimum_size = Vector2(46, 46)
	badge.mouse_filter = Control.MOUSE_FILTER_IGNORE
	badge.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	var art := UIKit.icon(meta[1], 30, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	badge.add_child(art)
	h.add_child(badge)
	var tv := UIKit.vbox(2)
	tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tv.alignment = BoxContainer.ALIGNMENT_CENTER
	var name := UIKit.label(meta[0], "HudTitle")
	tv.add_child(name)
	var facts := UIKit.hbox(6)
	# Soldiers for squads; the aerostat (no soldiers, step 3e) shows its view radius instead.
	facts.add_child(UIKit.icon("people" if int(meta[3]) > 0 else "radar", 14))
	var men := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	facts.add_child(men)
	facts.add_child(UIKit.margin(UIKit.icon("helicopter", 14), 6, 0, 0, 0))
	var eta := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	facts.add_child(eta)
	tv.add_child(facts)
	h.add_child(tv)
	var cost_v := UIKit.vbox(0)
	cost_v.alignment = BoxContainer.ALIGNMENT_CENTER
	var cost := UIKit.value_label("HudValue")
	cost.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	cost_v.add_child(cost)
	var unit := UIKit.value_label("HudCaption")
	unit.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	cost_v.add_child(unit)
	h.add_child(cost_v)
	var btn := UIKit.button("", "ButtonPrimary", "helicopter")
	btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	btn.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	btn.custom_minimum_size = Vector2(0, 38)
	btn.pressed.connect(_on_request.bind(id))
	h.add_child(btn)
	col.add_child(h)
	# Why it cannot be ordered now: a line under the card; "Research X first" is a link.
	var why_row := UIKit.hbox(6)
	var why_icon := UIKit.icon("lock", 13, T.TEXT_MUTED)
	why_row.add_child(why_icon)
	var why := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	why.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	why.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	why_row.add_child(why)
	var link := UIKit.button("", "ButtonSeg", "research")
	link.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	link.focus_mode = Control.FOCUS_NONE
	link.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	link.pressed.connect(func() -> void: open_research.emit(str(meta[4])))
	why_row.add_child(link)
	col.add_child(why_row)
	p.add_child(col)
	_req_cards[id] = {"panel": p, "sb": sb, "art": art, "name": name, "men": men, "eta": eta, "cost": cost,
			"unit": unit, "button": btn, "why_row": why_row, "why_icon": why_icon, "why": why, "link": link}
	return p


func _build_flight() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.ACCENT, 0.08)
	sb.border_color = Color(T.ACCENT, 0.6)
	sb.border_width_left = 2
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var v := UIKit.vbox(5)
	var h := UIKit.hbox(10)
	h.add_child(UIKit.icon("helicopter", 20, T.ACCENT))
	var what := UIKit.value_label("HudStrong")
	what.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	what.clip_text = true
	what.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	h.add_child(what)
	var eta := UIKit.value_label("HudStrong", T.ACCENT)
	h.add_child(eta)
	v.add_child(h)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarAccent"
	bar.show_percentage = false
	bar.max_value = 1.0
	bar.custom_minimum_size = Vector2(0, 4)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.add_child(bar)
	var next := UIKit.value_label("HudCaption")
	next.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	v.add_child(next)
	p.add_child(v)
	p.visible = false
	_flight = {"panel": p, "what": what, "eta": eta, "bar": bar, "next": next}
	return p


# --- Orders footer -------------------------------------------------------------------

func _build_orders() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.6)
	sb.border_color = T.LINE
	sb.border_width_top = 1
	sb.set_content_margin_all(8)
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_STOP
	var v := UIKit.vbox(8)
	var head := UIKit.hbox(8)
	head.add_child(UIKit.label("CMD_ORDERS", "HudCaption"))
	var who := UIKit.value_label("HudStrong", T.ACCENT)
	who.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	who.clip_text = true
	who.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	head.add_child(who)
	v.add_child(head)
	var row := UIKit.hbox(6)
	var btns := {}
	for o in ["man_wall", "guard", "return"]:
		var b := UIKit.button("", "ButtonSeg", Catalog.SQUAD_ORDERS[o][1])
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.toggle_mode = o != "return"
		b.focus_mode = Control.FOCUS_ALL
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.custom_minimum_size = Vector2(0, 38)
		b.alignment = HORIZONTAL_ALIGNMENT_CENTER
		b.pressed.connect(_on_order.bind(o))
		row.add_child(b)
		btns[o] = b
	v.add_child(row)
	var hint := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hint.custom_minimum_size = Vector2(300, 0)
	v.add_child(hint)
	p.add_child(v)
	p.visible = false
	_orders = {"panel": p, "who": who, "buttons": btns, "hint": hint}
	return p


func _on_order(o: String) -> void:
	if build == null or build.selected_squad < 0:
		return
	if o == "return":
		var sq: Dictionary = build.squad(build.selected_squad)
		if world.call("order_squad", build.selected_squad, "return", Vector2i(-1, -1), Vector2i(-1, -1)):
			build.set_tool("")
			var hud := get_parent()
			if hud and hud.has_method("show_toast"):
				hud.show_toast(tr("TOAST_ORDER_RETURN").format({"name": Catalog.squad_name(sq)}), T.OK)
		return
	build.start_squad_tool(o, build.selected_squad)


func _on_request(id: String) -> void:
	if world == null or not world.has_method("requisition"):
		return
	var ok: bool = world.call("requisition", id)
	var hud := get_parent()
	if hud and hud.has_method("show_toast"):
		var name := tr(Catalog.REQUISITIONS[id][0])
		if ok:
			hud.show_toast(tr("TOAST_REQUISITIONED").format({"name": name,
					"n": Settings.fmt_int(int(Catalog.REQUISITIONS[id][2]))}), T.OK)
		else:
			hud.show_toast(tr("ERR_REQUISITION_FAILED"), T.DANGER)
	refresh(world.call("get_state"))


# --- Refresh ---------------------------------------------------------------------------

func refresh(s: Dictionary) -> void:
	_state = s
	var has := world != null and world.has_method("get_requisitions")
	_later.visible = not has
	_req_box.visible = has
	if not has:
		_squad_box.visible = false
		_empty.visible = false
		_orders.panel.visible = false
		return
	var cp := floori(float(s.get("cp", 0.0)))
	var soldiers := int(s.get("soldiers", 0))
	var free := free_beds(s)
	_stats.cp.text = Settings.fmt_int(cp)
	_stats.soldiers.text = Settings.fmt_int(soldiers)
	_stats.beds.text = Settings.fmt_int(maxi(0, free))
	_stats.beds.add_theme_color_override(&"font_color", T.DANGER if free <= 0 else T.TEXT)
	_refresh_tab_labels()
	if tab == "vehicles":
		_vehicles.world = world
		_vehicles.build = build
		_vehicles.hud = get_parent()
		_vehicles.refresh(s, cp, free)
		return
	_refresh_requisitions(s, cp, free)
	_refresh_flight(s)
	_refresh_aerostat(s)
	_refresh_air(s, cp)
	_refresh_arty(s)
	_refresh_squads()
	_refresh_orders()


func _refresh_tab_labels() -> void:
	var nv := 0
	if world.has_method("get_vehicles"):
		for veh in world.call("get_vehicles"):
			if str(veh.get("state", "")) not in ["destroyed", "inbound"]:
				nv += 1
	var ns := int(_state.get("squads", 0))
	for b in _tabs.get_children():
		var bt := b as Button
		bt.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		if bt.get_meta("value") == "troops":
			bt.text = tr("CMD_TAB_TROOPS_N").format({"n": ns})
		else:
			bt.text = tr("CMD_TAB_VEHICLES_N").format({"n": nv})
			bt.disabled = not world.has_method("get_vehicles")

## Beds still free for soldiers: housing minus survivors, soldiers and soldiers on the way.
static func free_beds(s: Dictionary) -> int:
	if s.has("free_beds"):
		return int(s.free_beds)
	var queued := 0
	for id in s.get("requisition_queue", []):
		queued += int(Catalog.REQUISITIONS.get(str(id), ["", "", 0, 0])[3])
		queued += int(Catalog.VEHICLES.get(str(id), ["", "", 0, 0])[3])
	# The squad in the air is still in the queue until it lands (stub and contract reading).
	return int(s.get("survivors_max_housing", 0)) - int(s.get("survivors", 0)) - int(s.get("soldiers", 0)) - queued


func _refresh_requisitions(s: Dictionary, cp: int, free: int) -> void:
	var live := {}
	for r in world.call("get_requisitions"):
		live[str(r.get("id", ""))] = r
	for id in _req_cards:
		var c: Dictionary = _req_cards[id]
		var meta: Array = Catalog.REQUISITIONS[id]
		var r: Dictionary = live.get(id, {})
		(c.panel as Control).visible = not r.is_empty()
		if r.is_empty():
			continue
		var cost := int(r.get("cost", meta[2]))
		var men := int(r.get("soldiers", meta[3]))
		var needs := str(r.get("requires", meta[4]))
		var ok := bool(r.get("available", false))
		var reason := str(r.get("reason", ""))
		c.men.text = tr("CMD_SOLDIERS_N").format({"n": men}) if men > 0 else tr("CMD_AEROSTAT_FACTS").format(
				{"day": roundi(Catalog.AEROSTAT_VISION_DAY_M), "night": roundi(Catalog.AEROSTAT_VISION_NIGHT_M)})
		c.eta.text = tr("CMD_ETA_S").format({"s": Catalog.TROOP_ETA_S})
		c.cost.text = Settings.fmt_int(cost)
		c.cost.add_theme_color_override(&"font_color", T.DANGER if cost > cp else T.TEXT)
		c.unit.text = tr("UNIT_CP")
		var btn: Button = c.button
		btn.text = tr("CMD_REQUEST")
		btn.disabled = not ok
		btn.tooltip_text = tr("CMD_REQUEST_TIP").format({"name": tr(meta[0]), "n": men, "cost": cost}) if men > 0 \
				else tr("CMD_REQUEST_AEROSTAT_TIP").format({"cost": cost})
		var locked := reason == "ERR_NOT_RESEARCHED"
		(c.art as CanvasItem).modulate = Color(1, 1, 1, 0.45) if locked else Color.WHITE
		c.name.add_theme_color_override(&"font_color", T.TEXT_MUTED if locked else T.TEXT)
		(c.sb as StyleBoxFlat).border_color = T.ACCENT if ok else T.LINE
		(c.sb as StyleBoxFlat).border_width_left = 2 if ok else 1
		var why := ""
		var col := T.TEXT_MUTED
		match reason:
			"":
				why = ""
			"ERR_NOT_RESEARCHED":
				why = tr("CMD_WHY_RESEARCH").format({"name": tr(Catalog.research_name_key(needs))})
			"ERR_NO_CP":
				why = tr("CMD_WHY_CP").format({"n": Settings.fmt_int(maxi(1, cost - cp))})
				col = T.DANGER
			"ERR_NO_BEDS":
				why = tr("CMD_WHY_BEDS").format({"n": men, "free": Settings.fmt_int(maxi(0, free))})
				col = T.DANGER
			"ERR_LIMIT_REACHED":
				if id == "aerostat":
					# Present -> "you have one"; still queued or in the helicopter -> "on its way".
					var aero: Variant = _state.get("aerostat", {})
					var up: bool = aero is Dictionary and bool(aero.get("present", false))
					why = tr("CMD_WHY_AEROSTAT_LIMIT" if up else "CMD_WHY_AEROSTAT_QUEUED")
				else:
					why = tr(reason)
			_:
				why = tr(reason)
		c.why_row.visible = why != ""
		c.why.text = why
		c.why.add_theme_color_override(&"font_color", col)
		c.why_icon.visible = locked
		c.link.visible = locked
		c.link.text = tr("CMD_OPEN_RESEARCH")


func _refresh_flight(s: Dictionary) -> void:
	# Step 3f: vehicles come by road (convoy strip in the Vehicles tab), not by helicopter.
	var q: Array = Array(s.get("requisition_queue", [])).filter(func(id: Variant) -> bool: return not Catalog.is_vehicle(str(id)))
	var tf: Dictionary = s.get("troop_flight", {}) if s.get("troop_flight", {}) is Dictionary else {}
	var phase := str(tf.get("phase", "idle"))
	var p: Control = _flight.panel
	p.visible = not q.is_empty() or phase in ["inbound", "landed"]
	if not p.visible:
		return
	# The core keeps `id` while the helicopter sits on the ground; only an inbound order is "flying".
	var flying := str(tf.get("id", "")) if phase == "inbound" else ""
	if flying == "" and phase == "inbound" and not q.is_empty():
		flying = str(q[0])
	var eta := float(tf.get("eta_s", 0.0))
	if flying != "":
		_flight.what.text = tr("CMD_INBOUND").format({"name": tr(Catalog.REQUISITIONS.get(flying, ["REQ_RIFLE_SQUAD"])[0])})
		_flight.eta.text = tr("CMD_LANDS_IN").format({"s": maxi(1, ceili(eta))})
		_flight.bar.visible = true
		_flight.bar.value = clampf(1.0 - eta / float(Catalog.TROOP_ETA_S), 0.0, 1.0)
	else:
		# The helicopter is on the ground or on its way back: the next order waits for it.
		_flight.what.text = tr("CMD_HELI_BUSY")
		_flight.eta.text = ""
		_flight.bar.visible = false
	var waiting: Array = q.duplicate()
	if flying != "" and not waiting.is_empty() and str(waiting[0]) == flying:
		waiting.remove_at(0)
	if waiting.is_empty():
		_flight.next.text = tr("CMD_QUEUE_COUNT").format({"n": q.size(), "max": 4})
	else:
		var names := PackedStringArray()
		for id in waiting:
			names.append(tr(Catalog.REQUISITIONS.get(str(id), ["REQ_RIFLE_SQUAD"])[0]))
		_flight.next.text = tr("CMD_QUEUE_NEXT").format({"list": ", ".join(names), "n": q.size(), "max": 4})


# --- Squad list ----------------------------------------------------------------------------

func _refresh_squads() -> void:
	var list: Array = world.call("get_squads") if world.has_method("get_squads") else []
	_squad_count.text = Settings.fmt_int(list.size())
	_empty.visible = list.is_empty()
	_squad_box.visible = not list.is_empty()
	var sig := ""
	for sq in list:
		sig += "%s|%s|%d;" % [sq.get("id", 0), sq.get("kind", ""), (sq.get("soldiers", []) as Array).size()]
		for so in sq.get("soldiers", []):
			sig += str(so.get("name", "")) + ","
	sig += TranslationServer.get_locale()
	if sig != _squad_sig:
		_squad_sig = sig
		for c in _squad_box.get_children():
			_squad_box.remove_child(c)
			c.queue_free()
		_squad_cards.clear()
		for sq in list:
			_squad_box.add_child(_squad_card(sq))
	var sel: int = build.selected_squad if build else -1
	for sq in list:
		_update_squad_card(sq, int(sq.get("id", -1)) == sel)


func _squad_card(sq: Dictionary) -> Control:
	var id := int(sq.get("id", -1))
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_ALL
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	b.pressed.connect(_on_squad_pressed.bind(id))
	var frame := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.45)
	sb.border_color = T.LINE
	sb.border_width_left = 2
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	frame.add_theme_stylebox_override(&"panel", sb)
	frame.mouse_filter = Control.MOUSE_FILTER_IGNORE
	frame.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	var v := UIKit.vbox(6)
	# Head: kind icon, name, experience, kills.
	var head := UIKit.hbox(8)
	var kind_icon := UIKit.icon(Catalog.REQUISITIONS.get(str(sq.get("kind", "")), ["", "squad"])[1], 20, T.TEXT)
	head.add_child(kind_icon)
	var name := UIKit.value_label("HudTitle")
	name.clip_text = true
	name.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	head.add_child(name)
	var chev := Chevrons.new()
	chev.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	head.add_child(chev)
	var xp := UIKit.value_label("HudCaption")
	head.add_child(xp)
	head.add_child(UIKit.margin(UIKit.icon("kills", 14), 6, 0, 0, 0))
	var kills := UIKit.value_label("HudStrong")
	kills.custom_minimum_size = Vector2(22, 0)
	kills.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	head.add_child(kills)
	v.add_child(head)
	# Order line.
	var orow := UIKit.hbox(6)
	var oicon := UIKit.icon("return", 14, T.ACCENT)
	orow.add_child(oicon)
	var order := UIKit.value_label("HudLabel", T.ACCENT)
	order.clip_text = true
	order.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	order.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	orow.add_child(order)
	v.add_child(orow)
	# Soldiers: name, state, HP bar and value.
	var rows := []
	for so in sq.get("soldiers", []):
		var r := UIKit.hbox(8)
		var sn := UIKit.value_label("HudLabel")
		sn.text = str(so.get("name", "?"))
		sn.clip_text = true
		sn.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		sn.custom_minimum_size = Vector2(132, 0)
		r.add_child(sn)
		var st := UIKit.value_label("HudCaption")
		st.clip_text = true
		st.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		st.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		r.add_child(st)
		var bar := ProgressBar.new()
		bar.theme_type_variation = "BarOk"
		bar.show_percentage = false
		bar.max_value = 100.0
		bar.custom_minimum_size = Vector2(70, 5)
		bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		r.add_child(bar)
		var hp := UIKit.value_label("HudCaption")
		hp.custom_minimum_size = Vector2(26, 0)
		hp.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		r.add_child(hp)
		v.add_child(r)
		rows.append({"state": st, "bar": bar, "hp": hp})
	frame.add_child(v)
	b.add_child(frame)
	b.custom_minimum_size = Vector2(0, frame.get_combined_minimum_size().y)
	frame.minimum_size_changed.connect(func() -> void: b.custom_minimum_size.y = frame.get_combined_minimum_size().y)
	_squad_cards[id] = {"button": b, "sb": sb, "name": name, "chev": chev, "xp": xp, "kills": kills,
			"oicon": oicon, "order": order, "rows": rows}
	return b


func _update_squad_card(sq: Dictionary, selected: bool) -> void:
	var c: Dictionary = _squad_cards.get(int(sq.get("id", -1)), {})
	if c.is_empty():
		return
	c.name.text = Catalog.squad_name(sq)
	var lvl := clampi(int(sq.get("experience", 0)), 0, 3)
	var chev: Chevrons = c.chev
	var xcol: Color = [T.TEXT_MUTED, T.TEXT, T.INFO, T.ACCENT][lvl]
	if chev.level != lvl or chev.color != xcol:
		chev.level = lvl
		chev.color = xcol
		chev.queue_redraw()
	c.xp.text = tr(Catalog.EXPERIENCE[lvl])
	c.xp.add_theme_color_override(&"font_color", xcol)
	c.kills.text = Settings.fmt_int(int(sq.get("kills", 0)))
	(c.button as Control).tooltip_text = tr("CMD_SQUAD_TIP").format({"xp": tr(Catalog.EXPERIENCE[lvl]),
			"kills": Settings.fmt_int(int(sq.get("kills", 0)))})
	var order := str(sq.get("order", "return"))
	var cells: Array = Array(sq.get("order_cells", []))
	c.oicon.texture = UIKit.icon_texture(Catalog.SQUAD_ORDERS.get(order, ["", "return"])[1])
	c.order.text = order_text(order, cells)
	var col := T.ACCENT if order != "return" else T.TEXT_MUTED
	c.order.add_theme_color_override(&"font_color", col)
	(c.oicon as CanvasItem).modulate = col
	var sols: Array = sq.get("soldiers", [])
	for i in mini(sols.size(), (c.rows as Array).size()):
		var so: Dictionary = sols[i]
		var r: Dictionary = c.rows[i]
		var hp := clampf(float(so.get("hp", 100.0)), 0.0, 100.0)
		r.bar.value = hp
		r.bar.theme_type_variation = "BarOk" if hp >= 60.0 else ("BarAccent" if hp >= 30.0 else "BarDanger")
		r.hp.text = Settings.fmt_int(roundi(hp))
		r.hp.add_theme_color_override(&"font_color", T.DANGER if hp < 30.0 else T.TEXT_MUTED)
		var st := str(so.get("state", ""))
		var key := "SOLDIER_STATE_" + st.to_upper()
		r.state.text = tr(key) if tr(key) != key else st.capitalize()
		r.state.add_theme_color_override(&"font_color", T.ACCENT if st == "firing" else T.TEXT_MUTED)
	var sb: StyleBoxFlat = c.sb
	sb.border_color = T.ACCENT if selected else T.LINE
	sb.bg_color = Color(T.ACCENT, 0.08) if selected else Color(T.BG, 0.45)


static func order_text(order: String, cells: Array) -> String:
	match order:
		"man_wall":
			return TranslationServer.translate("CMD_ORDER_WALL").format({"n": cells.size()})
		"guard":
			var c: Vector2i = Vector2i(cells[0]) if not cells.is_empty() else Vector2i(-1, -1)
			return TranslationServer.translate("CMD_ORDER_GUARD").format({"x": c.x, "y": c.y})
	return TranslationServer.translate("CMD_ORDER_RESERVE")


func _on_squad_pressed(id: int) -> void:
	if build == null:
		return
	build.select_squad(id)
	# Selecting a squad brings the camera to it (centre of its soldiers).
	var sq: Dictionary = build.squad(id)
	var sum := Vector3.ZERO
	var n := 0
	for so in sq.get("soldiers", []):
		if so is Dictionary and so.has("pos"):
			sum += so.pos
			n += 1
	if n > 0:
		focus_point.emit(sum / n)
	refresh(_state)


func _refresh_orders() -> void:
	var sel: int = build.selected_squad if build else -1
	var sq: Dictionary = build.squad(sel) if sel >= 0 else {}
	var p: Control = _orders.panel
	p.visible = not sq.is_empty()
	if not p.visible:
		return
	_orders.who.text = Catalog.squad_name(sq)
	for o in _orders.buttons:
		var b: Button = _orders.buttons[o]
		b.text = tr(Catalog.SQUAD_ORDERS[o][0])
		if b.toggle_mode:
			b.set_pressed_no_signal(build.tool == o)
		b.disabled = o == "return" and str(sq.get("order", "")) == "return"
	var hint := "CMD_HINT_PICK"
	match str(build.tool):
		"man_wall": hint = "CMD_HINT_MAN_WALL"
		"guard": hint = "CMD_HINT_GUARD"
	_orders.hint.text = tr(hint)
	_orders.hint.add_theme_color_override(&"font_color", T.ACCENT if build.tool in Catalog.SQUAD_TOOLS else T.TEXT_MUTED)


func _notification(what: int) -> void:
	if what == NOTIFICATION_TRANSLATION_CHANGED and is_node_ready():
		_squad_sig = ""


# --- Step 3e: aerostat row -------------------------------------------------------------

## Shown once the aerostat is up: state and position (bearing and distance from the command
## post), a "Move" click tool (build controller tool "aerostat_move") and "Show".
func _build_aerostat() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.55)
	sb.border_color = T.INFO
	sb.border_width_left = 2
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	var v := UIKit.vbox(6)
	var h := UIKit.hbox(10)
	h.add_child(UIKit.icon("aerostat", 22, T.INFO))
	var tv := UIKit.vbox(0)
	tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tv.add_child(UIKit.label("CMD_AEROSTAT", "HudTitle"))
	var where := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	where.clip_text = true
	where.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	tv.add_child(where)
	h.add_child(tv)
	var move := UIKit.button("", "ButtonPrimary", "aerostat")
	move.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	move.toggle_mode = true
	move.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	move.custom_minimum_size = Vector2(0, 36)
	move.pressed.connect(func() -> void:
		if build:
			build.set_tool("" if build.tool == "aerostat_move" else "aerostat_move"))
	h.add_child(move)
	var show := UIKit.button("", "ButtonSeg", "info")
	show.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	show.focus_mode = Control.FOCUS_NONE
	show.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	show.custom_minimum_size = Vector2(0, 36)
	show.pressed.connect(func() -> void:
		var a: Dictionary = _state.get("aerostat", {})
		focus_point.emit(Catalog.point_to_world(float(a.get("x", 0.0)), float(a.get("y", 0.0)))))
	h.add_child(show)
	v.add_child(h)
	var hint := UIKit.value_label("HudCaption")
	hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hint.custom_minimum_size = Vector2(300, 0)
	v.add_child(hint)
	p.add_child(v)
	p.visible = false
	_aero = {"panel": p, "where": where, "move": move, "show": show, "hint": hint}
	return p


func _refresh_aerostat(s: Dictionary) -> void:
	var a: Variant = s.get("aerostat", {})
	var present: bool = a is Dictionary and bool(a.get("present", false))
	var p: Control = _aero.panel
	p.visible = present
	if not present:
		return
	var st := str(a.get("state", "holding"))
	var pos := Catalog.point_to_world(float(a.get("x", 0.0)), float(a.get("y", 0.0)))
	var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell")) if world.has_method("get_command_post_cell") \
			else Vector3.ZERO
	var dist := roundi(Vector2(pos.x - cp.x, pos.z - cp.z).length())
	var dir := tr("DIRS_" + Catalog.COMPASS[Catalog.compass(cp, pos)])
	var where: Label = _aero.where
	match st:
		"inflating":
			# The core keeps "inflating" while it climbs (inflate reaches 1 first).
			var inf := float(a.get("inflate", 0.0))
			if inf < 1.0:
				where.text = tr("CMD_AEROSTAT_INFLATING_P").format({"p": roundi(inf * 100.0)})
			else:
				where.text = tr("CMD_AEROSTAT_CLIMBING").format({"m": Settings.fmt_int(roundi(float(a.get("z", 0.0))))})
			where.add_theme_color_override(&"font_color", T.ACCENT)
		"moving":
			var t: Variant = a.get("target", Vector2(pos.x, pos.z))
			var tv: Vector2 = t if t is Vector2 else Vector2(pos.x, pos.z)
			var left := Vector2(tv.x - pos.x, tv.y - pos.z).length()
			where.text = tr("CMD_AEROSTAT_MOVING").format({"m": Settings.fmt_int(dist), "dir": dir,
					"s": Settings.fmt_int(roundi(left / Catalog.AEROSTAT_SPEED_MS))})
			where.add_theme_color_override(&"font_color", T.INFO)
		_:
			where.text = tr("CMD_AEROSTAT_HOLDING").format({"m": Settings.fmt_int(dist), "dir": dir})
			where.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	var move: Button = _aero.move
	move.text = tr("CMD_AEROSTAT_MOVE")
	move.disabled = not world.has_method("move_aerostat")  # orders while inflating wait for the climb
	var aiming: bool = build != null and build.tool == "aerostat_move"
	move.set_pressed_no_signal(aiming)
	(_aero.show as Button).text = tr("ALERT_SHOW")
	var hint: Label = _aero.hint
	var night := bool(s.get("is_night", false))
	if aiming:
		hint.text = tr("CMD_AEROSTAT_HINT_AIM").format({"v": Settings.fmt_float(Catalog.AEROSTAT_SPEED_MS, 0)})
		hint.add_theme_color_override(&"font_color", T.ACCENT)
	else:
		hint.text = tr("CMD_AEROSTAT_VIEW").format({"m": roundi(Catalog.AEROSTAT_VISION_NIGHT_M if night else Catalog.AEROSTAT_VISION_DAY_M)})
		hint.add_theme_color_override(&"font_color", T.TEXT_MUTED)


# --- Air support: decoy drop and bomb run ------------------------------------------------

## Two buttons that start the drop-point click tools (build controller "air_lure" / "air_bomb"),
## the scout's state (inbound, returning, cooldown) and the wailing decoy, or why it is locked.
func _build_air() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.55)
	sb.border_color = T.LINE
	sb.border_width_left = 1
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	var v := UIKit.vbox(6)
	var h := UIKit.hbox(8)
	var art := UIKit.icon("helicopter", 20, T.TEXT)
	h.add_child(art)
	var title := UIKit.label("CMD_AIR_SUPPORT", "HudTitle")
	h.add_child(title)
	h.add_child(UIKit.spacer())
	var status := UIKit.value_label("HudCaption")
	status.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	h.add_child(status)
	v.add_child(h)
	var row := UIKit.hbox(8)
	var buttons := {}
	for kind in Catalog.AIR_SUPPORT:
		var meta: Array = Catalog.AIR_SUPPORT[kind]
		var b := UIKit.button("", "ButtonPrimary", meta[2])
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.toggle_mode = true
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.custom_minimum_size = Vector2(0, 36)
		b.pressed.connect(func() -> void:
			if build:
				build.start_air_tool(kind))
		row.add_child(b)
		buttons[kind] = b
	v.add_child(row)
	var why_row := UIKit.hbox(6)
	var why_icon := UIKit.icon("lock", 13, T.TEXT_MUTED)
	why_row.add_child(why_icon)
	var why := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	why.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	why.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	why_row.add_child(why)
	var link := UIKit.button("", "ButtonSeg", "research")
	link.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	link.focus_mode = Control.FOCUS_NONE
	link.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	link.pressed.connect(func() -> void: open_research.emit(Catalog.AIR_RESEARCH))
	why_row.add_child(link)
	v.add_child(why_row)
	var decoy := UIKit.value_label("HudCaption", T.ACCENT)
	decoy.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	decoy.custom_minimum_size = Vector2(300, 0)
	v.add_child(decoy)
	p.add_child(v)
	p.visible = false
	_air = {"panel": p, "sb": sb, "art": art, "title": title, "status": status, "buttons": buttons,
			"why_row": why_row, "why_icon": why_icon, "why": why, "link": link, "decoy": decoy}
	return p


func _refresh_air(s: Dictionary, cp: int) -> void:
	var p: Control = _air.panel
	p.visible = world.has_method("can_air_support")
	if not p.visible:
		return
	# Probing off the map: the core checks research before the point, so ERR_OFF_MAP = researched.
	var probe: Dictionary = world.call("can_air_support", "lure_drop", -1.0, -1.0)
	var locked := str(probe.get("reason", "")) == "ERR_NOT_RESEARCHED"
	var over := str(probe.get("reason", "")) == "ERR_GAME_OVER"
	var sf: Dictionary = s.get("scout_flight", {}) if s.get("scout_flight", {}) is Dictionary else {}
	var phase := str(sf.get("phase", "idle"))
	var cool := float(s.get("air_support_cooldown", 0.0))
	var busy := phase != "idle" or cool > 0.0
	var status: Label = _air.status
	if locked or over:
		status.text = ""
	elif phase == "inbound":
		status.text = tr("CMD_AIR_INBOUND").format({"s": maxi(1, ceili(float(sf.get("eta_s", 0.0))))})
		status.add_theme_color_override(&"font_color", T.ACCENT)
	elif phase != "idle":
		status.text = tr("CMD_AIR_OUTBOUND")
		status.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	elif cool > 0.0:
		status.text = tr("CMD_AIR_COOLDOWN").format({"s": maxi(1, ceili(cool))})
		status.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	else:
		status.text = tr("CMD_AIR_READY")
		status.add_theme_color_override(&"font_color", T.OK)
	var min_short := 0
	for kind in _air.buttons:
		var b: Button = _air.buttons[kind]
		var cost := int(Catalog.AIR_SUPPORT[kind][3])
		var t: String = Catalog.AIR_SUPPORT[kind][0]
		b.text = tr(Catalog.AIR_SUPPORT[kind][1]).format({"cost": cost})
		b.tooltip_text = tr("CMD_AIR_LURE_TIP" if kind == "lure_drop" else "CMD_AIR_BOMB_TIP").format(
				{"r": roundi(Catalog.DECOY_PULL_M), "min": roundi(Catalog.DECOY_S / 60.0),
				"k": roundi(Catalog.BOMB_KILL_M), "base": roundi(Catalog.BOMB_MIN_BASE_M)})
		b.disabled = locked or over or busy or cost > cp
		b.set_pressed_no_signal(build != null and build.tool == t)
		if cost > cp:
			min_short = cost - cp if min_short == 0 else mini(min_short, cost - cp)
	(_air.art as CanvasItem).modulate = Color(1, 1, 1, 0.45) if locked else Color.WHITE
	_air.title.add_theme_color_override(&"font_color", T.TEXT_MUTED if locked else T.TEXT)
	var ready := not (locked or over or busy) and min_short == 0
	(_air.sb as StyleBoxFlat).border_color = T.ACCENT if ready else T.LINE
	(_air.sb as StyleBoxFlat).border_width_left = 2 if ready else 1
	var why := ""
	var col := T.TEXT_MUTED
	if locked:
		why = tr("CMD_WHY_RESEARCH").format({"name": tr(Catalog.research_name_key(Catalog.AIR_RESEARCH))})
	elif not busy and not over and min_short > 0:
		why = tr("CMD_WHY_CP").format({"n": Settings.fmt_int(min_short)})
		col = T.DANGER
	_air.why_row.visible = why != ""
	_air.why.text = why
	_air.why.add_theme_color_override(&"font_color", col)
	_air.why_icon.visible = locked
	_air.link.visible = locked
	_air.link.text = tr("CMD_OPEN_RESEARCH")
	# The decoy wailing longest (most walkers) stands for all of them.
	var decoys: Array = s.get("decoys", []) if s.get("decoys", []) is Array else []
	var dl: Label = _air.decoy
	dl.visible = not decoys.is_empty()
	if dl.visible:
		var best: Dictionary = decoys[0]
		for d in decoys:
			if float(d.get("t_left", 0.0)) > float(best.get("t_left", 0.0)):
				best = d
		dl.text = tr("CMD_AIR_DECOY").format({"s": maxi(1, ceili(float(best.get("t_left", 0.0)))),
				"n": Settings.fmt_int(int(best.get("members", 0)))})


# --- Artillery: fire missions ---------------------------------------------------------------

## One row per gun kind: guns crewed / built and what they do, a rounds picker (1 / 3 / 6),
## "Fire mission" (starts the click tool "arty_mortar" / "arty_howitzer") and "Cease fire".
## Locked kinds say what to research (with a link), kinds without guns offer "Build".
func _build_arty() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.55)
	sb.border_color = T.LINE
	sb.border_width_left = 1
	sb.set_content_margin_all(8)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	var v := UIKit.vbox(8)
	var h := UIKit.hbox(8)
	var art := UIKit.icon("howitzer", 20, T.TEXT)
	h.add_child(art)
	var title := UIKit.label("CMD_ARTILLERY", "HudTitle")
	h.add_child(title)
	h.add_child(UIKit.spacer())
	var status := UIKit.value_label("HudCaption")
	status.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	h.add_child(status)
	v.add_child(h)
	_arty = {"panel": p, "sb": sb, "art": art, "title": title, "status": status, "rows": {}}
	for kind in Catalog.ARTILLERY:
		v.add_child(_arty_row(kind))
	p.add_child(v)
	p.visible = false
	return p


func _arty_row(kind: String) -> Control:
	var a: Dictionary = Catalog.ARTILLERY[kind]
	var box := UIKit.vbox(6)
	var head := UIKit.hbox(8)
	var icon := UIKit.icon(a.icon, 18, T.TEXT)
	head.add_child(icon)
	var name := UIKit.label(a.name, "HudStrong")
	head.add_child(name)
	head.add_child(UIKit.spacer())
	var count := UIKit.value_label("HudCaption")
	count.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	head.add_child(count)
	box.add_child(head)

	var ctl := UIKit.hbox(6)
	var opts: Array = []
	for n in Catalog.ARTY_ROUNDS:
		opts.append([n, str(n)])
	var rounds := UIKit.segmented(opts, Catalog.ARTY_DEFAULT_ROUNDS, func(n: Variant) -> void:
		if build:
			build.set_arty_rounds(kind, int(n)), false)
	rounds.tooltip_text = "CMD_ARTY_ROUNDS_TIP"
	for b in rounds.get_children():
		(b as Button).auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		(b as Button).custom_minimum_size = Vector2(34, 36)
		(b as Button).alignment = HORIZONTAL_ALIGNMENT_CENTER
		(b as Button).tooltip_text = "CMD_ARTY_ROUNDS_TIP"
	ctl.add_child(rounds)
	var fire := UIKit.button("", "ButtonPrimary", a.icon)
	fire.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	fire.toggle_mode = true
	fire.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	fire.custom_minimum_size = Vector2(0, 36)
	fire.pressed.connect(func() -> void:
		if build:
			build.start_arty_tool(kind))
	ctl.add_child(fire)
	var cease := UIKit.button("", "ButtonSeg", "pause")
	cease.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	cease.focus_mode = Control.FOCUS_NONE
	cease.custom_minimum_size = Vector2(0, 36)
	cease.pressed.connect(func() -> void:
		if world and world.has_method("cease_fire"):
			var n := int(world.call("cease_fire", kind))
			var hud := get_parent()
			if hud and hud.has_method("show_toast"):
				hud.show_toast(tr("TOAST_ARTY_CEASE").format({"n": n}), T.TEXT)
			refresh(world.call("get_state")))
	ctl.add_child(cease)
	box.add_child(ctl)

	var why_row := UIKit.hbox(6)
	var why_icon := UIKit.icon("lock", 13, T.TEXT_MUTED)
	why_row.add_child(why_icon)
	var why := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	why.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	why.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	why_row.add_child(why)
	var link := UIKit.button("", "ButtonSeg", "research")
	link.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	link.focus_mode = Control.FOCUS_NONE
	link.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	link.pressed.connect(func() -> void:
		if link.get_meta("action", "") == "build":
			if build:
				build.set_tool(a.structure)
			closed.emit()
		else:
			open_research.emit(a.research))
	why_row.add_child(link)
	box.add_child(why_row)
	_arty.rows[kind] = {"box": box, "icon": icon, "name": name, "count": count, "ctl": ctl, "rounds": rounds,
		"fire": fire, "cease": cease, "why_row": why_row, "why_icon": why_icon, "why": why, "link": link}
	return box


func _refresh_arty(s: Dictionary) -> void:
	var p: Control = _arty.panel
	p.visible = world.has_method("can_fire_mission")
	if not p.visible:
		return
	var all: Dictionary = s.get("artillery", {}) if s.get("artillery", {}) is Dictionary else {}
	var over := bool(s.get("game_over", false))
	var any_ready := false
	var any_firing := false
	var all_locked := true
	for kind in Catalog.ARTILLERY:
		var a: Dictionary = Catalog.ARTILLERY[kind]
		var w: Dictionary = _arty.rows[kind]
		var st: Dictionary = all.get(kind, {}) if all.get(kind, {}) is Dictionary else {}
		# Probing off the map: the core checks research before the point, so ERR_OFF_MAP = researched.
		var probe: Dictionary = world.call("can_fire_mission", kind, -1.0, -1.0, 1)
		var reason := str(probe.get("reason", ""))
		var locked := reason == "ERR_NOT_RESEARCHED"
		over = over or reason == "ERR_GAME_OVER"
		all_locked = all_locked and locked
		var guns := int(st.get("guns", 0))
		var crewed := int(st.get("crewed", 0))
		var firing := int(st.get("firing", 0))
		var left := int(st.get("rounds_left", 0))
		var count: Label = w.count
		var ccol := T.TEXT_MUTED
		if locked:
			count.text = ""
		elif firing > 0:
			count.text = tr("CMD_ARTY_FIRING").format({"n": Settings.fmt_int(left)})
			ccol = T.ACCENT
			any_firing = true
		elif guns > 0 and crewed == 0:
			count.text = tr("CMD_ARTY_NO_CREW")
			ccol = T.DANGER
		elif guns > 0:
			count.text = tr("CMD_ARTY_CREWED").format({"c": Settings.fmt_int(crewed), "g": Settings.fmt_int(guns)})
			ccol = T.OK if crewed == guns else T.ACCENT
			any_ready = true
		else:
			count.text = tr("CMD_ARTY_NONE_BUILT")
		count.add_theme_color_override(&"font_color", ccol)
		(w.icon as CanvasItem).modulate = Color(1, 1, 1, 0.45) if locked else Color.WHITE
		(w.name as Label).add_theme_color_override(&"font_color", T.TEXT_MUTED if locked else T.TEXT)
		(w.ctl as Control).visible = not locked
		var rounds := int(build.arty_rounds.get(kind, Catalog.ARTY_DEFAULT_ROUNDS)) if build else Catalog.ARTY_DEFAULT_ROUNDS
		UIKit.set_segmented(w.rounds, rounds)
		var fire: Button = w.fire
		fire.text = tr("CMD_ARTY_FIRE")
		fire.tooltip_text = tr("CMD_ARTY_FIRE_TIP_KIND").format({"min": roundi(float(a.min_m)), "max": roundi(float(a.max_m)),
				"a": int(a.ammo), "k": roundi(float(a.kill_m))})
		fire.disabled = locked or over or crewed == 0 or not world.has_method("fire_mission")
		fire.set_pressed_no_signal(build != null and build.tool == a.tool)
		var cease: Button = w.cease
		cease.text = tr("CMD_ARTY_CEASE")
		cease.tooltip_text = tr("CMD_ARTY_CEASE_TIP").format({"name": tr(a.name)})
		cease.disabled = firing == 0 or not world.has_method("cease_fire")
		var why := ""
		var col := T.TEXT_MUTED
		var link: Button = w.link
		link.visible = false
		if locked:
			why = tr("CMD_WHY_RESEARCH").format({"name": tr(Catalog.research_name_key(a.research))})
			link.visible = true
			link.text = tr("CMD_OPEN_RESEARCH")
			link.icon = UIKit.icon_texture("research")
			link.set_meta("action", "research")
		elif guns == 0 and not over:
			why = tr("CMD_ARTY_WHY_BUILD").format({"name": tr(Catalog.name_key(a.structure))})
			link.visible = true
			link.text = tr("CMD_ARTY_BUILD")
			link.icon = UIKit.icon_texture(a.icon)
			link.set_meta("action", "build")
		elif guns > 0 and crewed == 0:
			why = tr("CMD_ARTY_WHY_CREW").format({"n": int(a.crew)})
			col = T.DANGER
		w.why_row.visible = why != ""
		(w.why as Label).text = why
		(w.why as Label).add_theme_color_override(&"font_color", col)
		(w.why_icon as CanvasItem).visible = locked
	var status: Label = _arty.status
	if all_locked or over:
		status.text = ""
	elif any_firing:
		status.text = tr("CMD_ARTY_STATUS_FIRING")
		status.add_theme_color_override(&"font_color", T.ACCENT)
	elif any_ready:
		status.text = tr("CMD_AIR_READY")
		status.add_theme_color_override(&"font_color", T.OK)
	else:
		status.text = ""
	(_arty.art as CanvasItem).modulate = Color(1, 1, 1, 0.45) if all_locked else Color.WHITE
	_arty.title.add_theme_color_override(&"font_color", T.TEXT_MUTED if all_locked else T.TEXT)
	(_arty.sb as StyleBoxFlat).border_color = T.ACCENT if any_firing or any_ready else T.LINE
	(_arty.sb as StyleBoxFlat).border_width_left = 2 if any_firing or any_ready else 1
