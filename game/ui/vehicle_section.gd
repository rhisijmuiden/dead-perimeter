extends VBoxContainer
## Command panel, Vehicles tab (step 3f contract "UI (DesignPiet)"): vehicle requisition cards
## (cost, crew/beds, bay, why not), the road convoy queue with ETAs, the vehicle list (name, kind
## icon, HP, order, state, lights toggle, fuel/ammo warnings, APC squad aboard) and, for the
## selected vehicle, its order tools: Move / Patrol / Sortie / Guard (click tools in the build
## controller), Return, Lights, and for the APC Load squad (picked from a list) / Unload.
##
## Talks to DPWorld through get_requisitions(), requisition(), get_vehicles(), order_vehicle(),
## check_vehicle_order() and set_vehicle_lights(); every call is guarded with has_method(), so an
## older core shows "later build" instead of breaking.

signal open_research(node: String)
signal focus_point(pos: Vector3)
## Asks the HUD to start a build tool (a missing gate or heavy hangar).
signal build_tool(kind: String)

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const QUEUE_MAX := 4

var world: Node
var build: Node   # build_controller.gd
var hud: Node     # hud.gd (toasts)

var _cards := {}          # vehicle id (kind) -> widgets
var _convoy := {}         # convoy strip widgets
var _eta: Array = []      # [{kind, until_ms}] from requisition_inbound (estimates)
var _list_box: VBoxContainer
var _count: Label
var _scroll: ScrollContainer
var _empty: Label
var _rows := {}           # vehicle id -> row widgets
var _sig := ""
var _orders := {}
var _picker_open := false
var _picker_sig := ""
var _state := {}
var _list: Array = []


func _init() -> void:
	add_theme_constant_override(&"separation", 12)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	size_flags_vertical = Control.SIZE_EXPAND_FILL


func _ready() -> void:
	# Everything but the orders footer scrolls: four cards, the convoy and the list do not fit
	# a 1080 px panel together, and the selected vehicle's row is scrolled into view.
	_scroll = ScrollContainer.new()
	_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_scroll.follow_focus = true
	var body := UIKit.vbox(12)
	body.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	body.mouse_filter = Control.MOUSE_FILTER_PASS
	_scroll.add_child(body)
	add_child(_scroll)

	var rhead := UIKit.hbox(8)
	rhead.add_child(UIKit.label("VEH_REQUISITIONS", "HudTitle"))
	rhead.add_child(UIKit.spacer())
	var rsub := UIKit.label("VEH_REQUISITIONS_SUB", "HudCaption")
	rsub.size_flags_vertical = Control.SIZE_SHRINK_END
	rhead.add_child(rsub)
	body.add_child(rhead)
	var req := UIKit.vbox(6)
	for id in Catalog.VEHICLES:
		req.add_child(_card(id))
	body.add_child(req)
	body.add_child(_build_convoy())
	body.add_child(HSeparator.new())

	var lhead := UIKit.hbox(8)
	lhead.add_child(UIKit.label("VEH_LIST", "HudTitle"))
	_count = UIKit.value_label("HudCaption")
	_count.size_flags_vertical = Control.SIZE_SHRINK_END
	lhead.add_child(_count)
	lhead.add_child(UIKit.spacer())
	var rc := UIKit.label("VEH_RIGHT_CLICK", "HudCaption")
	rc.size_flags_vertical = Control.SIZE_SHRINK_END
	lhead.add_child(rc)
	body.add_child(lhead)
	_list_box = UIKit.vbox(6)
	_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_list_box.mouse_filter = Control.MOUSE_FILTER_PASS
	body.add_child(_list_box)
	_empty = UIKit.label("VEH_NONE", "BodyMuted")
	_empty.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_empty.custom_minimum_size = Vector2(300, 0)
	body.add_child(_empty)
	add_child(_build_orders())


## Scrolls the selected vehicle's row into view (selected from the world or an alert).
func reveal_selected() -> void:
	if build == null:
		return
	var r: Dictionary = _rows.get(int(build.selected_vehicle), {})
	if not r.is_empty():
		_scroll.ensure_control_visible.call_deferred(r.button)


## Records a convoy's ETA estimate (requisition_inbound for a vehicle id).
func note_convoy(kind: String, eta_s: float) -> void:
	_eta.append({"kind": kind, "until": Time.get_ticks_msec() + int(eta_s * 1000.0)})


func vehicles() -> Array:
	return _list


func focus_first() -> bool:
	for id in _cards:
		var b: Button = _cards[id].button
		if b.visible and not b.disabled:
			b.grab_focus()
			return true
	return false


# --- Requisition cards -------------------------------------------------------------------

func _card(id: String) -> Control:
	var meta: Array = Catalog.VEHICLES[id]
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.55)
	sb.border_color = T.LINE
	sb.border_width_left = 1
	sb.set_content_margin_all(6)
	sb.content_margin_left = 10
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	var col := UIKit.vbox(3)
	var h := UIKit.hbox(10)
	var badge := PanelContainer.new()
	var bsb := StyleBoxFlat.new()
	bsb.bg_color = T.BG
	bsb.border_color = T.LINE
	bsb.set_border_width_all(1)
	badge.add_theme_stylebox_override(&"panel", bsb)
	badge.custom_minimum_size = Vector2(40, 40)
	badge.mouse_filter = Control.MOUSE_FILTER_IGNORE
	badge.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	var art := UIKit.icon(meta[1], 28, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	badge.add_child(art)
	h.add_child(badge)
	var tv := UIKit.vbox(1)
	tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tv.alignment = BoxContainer.ALIGNMENT_CENTER
	var name := UIKit.label(meta[0], "HudTitle")
	name.clip_text = true
	name.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	tv.add_child(name)
	var facts := UIKit.hbox(5)
	facts.add_child(UIKit.icon("people", 13))
	var crew := UIKit.value_label("HudCaption")
	facts.add_child(crew)
	var bay_icon := UIKit.icon("garage" if meta[4] == "M" else "heavy_hangar", 13)
	facts.add_child(UIKit.margin(bay_icon, 5, 0, 0, 0))
	# GPU recheck 3f: "Garageplek" / "Hangar" were trimmed to "Garag" / "Hang" once the list
	# scrolled (scrollbar) in NL. The crew is now the people icon and a number (the card tooltip
	# spells it out) and the bay label is never clipped: its full width is the row's minimum.
	var bay := UIKit.value_label("HudCaption")
	bay.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	facts.add_child(bay)
	# Playtest 3f: the narrowest gate it passes (requisitions().gate): an icon at the end of the
	# facts row (Sodium for the wide vehicle gate), spelled out in the card tooltip.
	var gate_icon := UIKit.icon("gate", 14)
	facts.add_child(UIKit.margin(gate_icon, 4, 0, 0, 0))
	tv.add_child(facts)
	h.add_child(tv)
	var cost_v := UIKit.vbox(0)
	cost_v.alignment = BoxContainer.ALIGNMENT_CENTER
	var cost := UIKit.value_label("HudValueSmall")
	cost.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	cost_v.add_child(cost)
	var unit := UIKit.value_label("HudCaption")
	unit.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	cost_v.add_child(unit)
	h.add_child(cost_v)
	var btn := UIKit.button("", "ButtonPrimary", "road")
	btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	btn.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	btn.custom_minimum_size = Vector2(0, 36)
	btn.pressed.connect(_on_request.bind(id))
	h.add_child(btn)
	col.add_child(h)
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
	why_row.add_child(link)
	col.add_child(why_row)
	p.add_child(col)
	_cards[id] = {"panel": p, "sb": sb, "art": art, "name": name, "crew": crew, "bay": bay, "gate_icon": gate_icon, "cost": cost,
			"unit": unit, "button": btn, "why_row": why_row, "why_icon": why_icon, "why": why, "link": link,
			"link_action": ""}
	link.pressed.connect(func() -> void: _on_link(id))
	return p


func _on_link(id: String) -> void:
	var act: String = _cards[id].link_action
	if act.begins_with("research:"):
		open_research.emit(act.substr(9))
	elif act.begins_with("build:"):
		build_tool.emit(act.substr(6))


func _on_request(id: String) -> void:
	if world == null or not world.has_method("requisition"):
		return
	var ok: bool = world.call("requisition", id)
	if hud and hud.has_method("show_toast"):
		var name := tr(Catalog.VEHICLES[id][0])
		if ok:
			hud.show_toast(tr("TOAST_VEH_REQUISITIONED").format({"name": name,
					"n": Settings.fmt_int(int(Catalog.VEHICLES[id][2]))}), T.OK)
		else:
			hud.show_toast(tr("ERR_REQUISITION_FAILED"), T.DANGER)


func _refresh_cards(cp: int, free: int, live: Dictionary) -> void:
	for id in _cards:
		var c: Dictionary = _cards[id]
		var meta: Array = Catalog.VEHICLES[id]
		var r: Dictionary = live.get(id, {})
		(c.panel as Control).visible = not r.is_empty()
		if r.is_empty():
			continue
		var cost := int(r.get("cost", meta[2]))
		var crew := int(r.get("crew", r.get("beds", r.get("soldiers", meta[3]))))
		var needs := str(r.get("requires", meta[5]))
		var ok := bool(r.get("available", false))
		var reason := str(r.get("reason", ""))
		c.crew.text = Settings.fmt_int(crew)
		c.bay.text = tr("VEH_BAY_M" if meta[4] == "M" else "VEH_BAY_L")
		var gate_kind := str(r.get("gate", "vehicle_gate" if id in Catalog.WIDE_VEHICLES else "gate"))
		var wide := gate_kind == "vehicle_gate"
		(c.gate_icon as TextureRect).texture = UIKit.icon_texture(gate_kind)
		(c.gate_icon as CanvasItem).modulate = T.ACCENT if wide else T.TEXT_MUTED
		c.cost.text = Settings.fmt_int(cost)
		c.cost.add_theme_color_override(&"font_color", T.DANGER if cost > cp else T.TEXT)
		c.unit.text = tr("UNIT_CP")
		var btn: Button = c.button
		btn.text = tr("CMD_REQUEST")
		btn.disabled = not ok
		(c.panel as Control).tooltip_text = tr("VEH_CARD_TIP").format({"armour": roundi(float(meta[6]) * 100.0),
				"weapon": tr(meta[7]), "crew": crew}) + "\n" + tr("VEH_GATE_WIDE_TIP" if wide else "VEH_GATE_ANY_TIP")
		btn.tooltip_text = tr("VEH_REQUEST_TIP").format({"name": tr(meta[0]), "cost": cost, "n": crew})
		var locked := reason == "ERR_NOT_RESEARCHED"
		(c.art as CanvasItem).modulate = Color(1, 1, 1, 0.45) if locked else Color.WHITE
		c.name.add_theme_color_override(&"font_color", T.TEXT_MUTED if locked else T.TEXT)
		(c.sb as StyleBoxFlat).border_color = T.ACCENT if ok else T.LINE
		(c.sb as StyleBoxFlat).border_width_left = 2 if ok else 1
		var why := ""
		var col := T.TEXT_MUTED
		var link := ""
		var link_text := ""
		var link_icon := "research"
		match reason:
			"":
				why = ""
			"ERR_NOT_RESEARCHED":
				why = tr("CMD_WHY_RESEARCH").format({"name": tr(Catalog.research_name_key(needs))})
				link = "research:" + needs
				link_text = tr("CMD_OPEN_RESEARCH")
			"ERR_NO_CP":
				why = tr("CMD_WHY_CP").format({"n": Settings.fmt_int(maxi(1, cost - cp))})
				col = T.DANGER
			"ERR_NO_BEDS":
				why = tr("VEH_WHY_BEDS").format({"n": crew, "free": Settings.fmt_int(maxi(0, free))})
				col = T.DANGER
			"ERR_NO_GATE":
				why = tr(reason)
				col = T.DANGER
				link = "build:gate"
				link_text = tr("VEH_BUILD_GATE")
				link_icon = "gate"
			"ERR_GATE_TOO_NARROW":
				why = _reason(reason)
				col = T.DANGER
				link = "build:vehicle_gate"
				link_text = tr("VEH_BUILD_VEHICLE_GATE")
				link_icon = "vehicle_gate"
			"ERR_NO_BAY_TYPE":
				why = tr(reason)
				col = T.DANGER
				link = "build:heavy_hangar"
				link_text = tr("VEH_BUILD_HANGAR")
				link_icon = "heavy_hangar"
			_:
				why = tr(reason)
		c.why_row.visible = why != ""
		c.why.text = why
		c.why.add_theme_color_override(&"font_color", col)
		c.why_icon.visible = locked
		c.link.visible = link != ""
		c.link.text = link_text
		(c.link as Button).icon = UIKit.icon_texture(link_icon)
		c.link_action = link


# --- Convoy queue --------------------------------------------------------------------------

func _build_convoy() -> Control:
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
	h.add_child(UIKit.icon("road", 20, T.ACCENT))
	h.add_child(UIKit.label("VEH_CONVOY", "HudStrong"))
	h.add_child(UIKit.spacer())
	var qn := UIKit.value_label("HudCaption")
	h.add_child(qn)
	v.add_child(h)
	var rows := []
	for i in QUEUE_MAX:
		var r := UIKit.hbox(8)
		var ic := UIKit.icon("patrol_4x4", 16, T.TEXT)
		r.add_child(ic)
		var nm := UIKit.value_label("HudLabel")
		nm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nm.clip_text = true
		nm.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		r.add_child(nm)
		var eta := UIKit.value_label("HudStrong", T.ACCENT)
		r.add_child(eta)
		var show := UIKit.button("", "ButtonSeg", "info")
		show.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		show.focus_mode = Control.FOCUS_NONE
		show.tooltip_text = "VEH_SHOW_CONVOY_TIP"
		show.custom_minimum_size = Vector2(30, 26)
		r.add_child(show)
		v.add_child(r)
		rows.append({"row": r, "icon": ic, "name": nm, "eta": eta, "show": show, "vid": -1})
		show.pressed.connect(func() -> void: _show_convoy(i))
	var note := UIKit.value_label("HudCaption")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	v.add_child(note)
	p.add_child(v)
	p.visible = false
	_convoy = {"panel": p, "queue": qn, "rows": rows, "note": note}
	return p


func _show_convoy(i: int) -> void:
	var vid: int = _convoy.rows[i].vid
	if vid < 0:
		return
	for v in _list:
		if int(v.get("id", -1)) == vid:
			focus_point.emit(build.vehicle_pos(v) if build else Catalog.point_to_world(float(v.get("x", 0.0)), float(v.get("y", 0.0))))


func _refresh_convoy(s: Dictionary) -> void:
	var q: Array = Array(s.get("convoy_queue", []))
	var inbound: Array = _list.filter(func(v: Dictionary) -> bool: return str(v.get("state", "")) == "inbound")
	var now := Time.get_ticks_msec()
	_eta = _eta.filter(func(e: Dictionary) -> bool: return int(e.until) > now - 5000)
	var entries: Array = []
	for id in q:
		entries.append(str(id))
	# An inbound vehicle the queue no longer lists (core reading: it leaves the queue when it
	# spawns at the edge) still drives in: show it too.
	var kinds_q := entries.duplicate()
	for v in inbound:
		var k := str(v.get("kind", ""))
		if k in kinds_q:
			kinds_q.erase(k)
		else:
			entries.append(k)
	var p: Control = _convoy.panel
	p.visible = not entries.is_empty()
	if not p.visible:
		return
	# The queue (max 4) is shared with the troop helicopter: count both, vehicles once.
	var used := q.size()
	for id in s.get("requisition_queue", []):
		if not Catalog.is_vehicle(str(id)):
			used += 1
	_convoy.queue.text = tr("VEH_CONVOY_QUEUE").format({"n": used, "max": QUEUE_MAX})
	var used_v := {}
	var used_e := {}
	for i in QUEUE_MAX:
		var r: Dictionary = _convoy.rows[i]
		(r.row as Control).visible = i < entries.size()
		if i >= entries.size():
			continue
		var kind: String = entries[i]
		(r.icon as TextureRect).texture = UIKit.icon_texture(Catalog.vehicle_icon(kind))
		r.name.text = tr(Catalog.VEHICLES.get(kind, ["VEH_PATROL_4X4"])[0])
		# ETA: the vehicle's own eta_s (if the core sends it), else the requisition_inbound estimate.
		var vid := -1
		var eta := -1.0
		for v in inbound:
			var id := int(v.get("id", -1))
			if str(v.get("kind", "")) == kind and not used_v.has(id):
				used_v[id] = true
				vid = id
				if v.has("eta_s"):
					eta = float(v.eta_s)
				break
		if eta < 0.0:
			for j in _eta.size():
				if str(_eta[j].kind) == kind and not used_e.has(j):
					used_e[j] = true
					eta = maxf(0.0, (int(_eta[j].until) - now) / 1000.0)
					break
		r.vid = vid
		(r.show as Control).visible = vid >= 0
		if eta > 0.5:
			r.eta.text = tr("VEH_ETA").format({"s": Settings.fmt_int(ceili(eta))})
		elif vid >= 0:
			r.eta.text = tr("VEH_ETA_SOON")
		else:
			r.eta.text = tr("VEH_ETA_WAITING")
		r.eta.add_theme_color_override(&"font_color", T.ACCENT if vid >= 0 else T.TEXT_MUTED)
	_convoy.note.text = tr("VEH_CONVOY_NOTE")


# --- Vehicle list --------------------------------------------------------------------------

func refresh(s: Dictionary, cp: int, free: int) -> void:
	_state = s
	_list = world.call("get_vehicles") if world and world.has_method("get_vehicles") else []
	_list = _list.filter(func(v: Dictionary) -> bool: return str(v.get("state", "")) != "destroyed")
	var live := {}
	if world and world.has_method("get_requisitions"):
		for r in world.call("get_requisitions"):
			live[str(r.get("id", ""))] = r
	_refresh_cards(cp, free, live)
	_refresh_convoy(s)
	var shown: Array = _list.filter(func(v: Dictionary) -> bool: return str(v.get("state", "")) != "inbound")
	_count.text = Settings.fmt_int(shown.size())
	_empty.visible = shown.is_empty()
	_empty.text = tr("VEH_NONE")
	var sig := ""
	for v in shown:
		sig += "%s|%s;" % [v.get("id", 0), v.get("kind", "")]
	sig += TranslationServer.get_locale()
	if sig != _sig:
		_sig = sig
		for c in _list_box.get_children():
			_list_box.remove_child(c)
			c.queue_free()
		_rows.clear()
		for v in shown:
			_list_box.add_child(_row(v))
	var sel: int = build.selected_vehicle if build else -1
	for v in shown:
		_update_row(v, int(v.get("id", -1)) == sel)
	_refresh_orders()


func _row(v: Dictionary) -> Control:
	var id := int(v.get("id", -1))
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_ALL
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	b.pressed.connect(_on_row_pressed.bind(id))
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
	var col := UIKit.vbox(5)
	# Head: kind icon, name, state, lights toggle.
	var head := UIKit.hbox(8)
	head.add_child(UIKit.icon(Catalog.vehicle_icon(str(v.get("kind", ""))), 22, T.TEXT))
	var name := UIKit.value_label("HudTitle")
	name.clip_text = true
	name.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	head.add_child(name)
	var st := UIKit.value_label("HudCaption")
	head.add_child(st)
	var lights := UIKit.button("", "ButtonSeg", "lights")
	lights.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	lights.toggle_mode = true
	lights.focus_mode = Control.FOCUS_NONE
	lights.custom_minimum_size = Vector2(32, 26)
	lights.mouse_filter = Control.MOUSE_FILTER_STOP
	lights.toggled.connect(func(on: bool) -> void: _set_lights(id, on))
	head.add_child(lights)
	col.add_child(head)
	# HP bar and value.
	var hrow := UIKit.hbox(8)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarOk"
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(0, 5)
	bar.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hrow.add_child(bar)
	var hp := UIKit.value_label("HudCaption")
	hp.custom_minimum_size = Vector2(76, 0)
	hp.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	hrow.add_child(hp)
	col.add_child(hrow)
	# Order line with fuel / ammo warnings on the right.
	var orow := UIKit.hbox(6)
	var oicon := UIKit.icon("return", 14, T.ACCENT)
	orow.add_child(oicon)
	var order := UIKit.value_label("HudLabel", T.ACCENT)
	order.clip_text = true
	order.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	order.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	orow.add_child(order)
	# The row button does not auto-translate (names are data), so these texts are set in code.
	var fuel := UIKit.hbox(3)
	fuel.add_child(UIKit.icon("fuel", 13, T.DANGER))
	var fuel_l := UIKit.value_label("HudCaption", T.DANGER)
	fuel_l.text = tr("VEH_NO_FUEL")
	fuel.add_child(fuel_l)
	orow.add_child(fuel)
	var ammo := UIKit.hbox(3)
	ammo.add_child(UIKit.icon("ammo", 13, T.DANGER))
	var ammo_l := UIKit.value_label("HudCaption", T.DANGER)
	ammo_l.text = tr("VEH_NO_AMMO")
	ammo.add_child(ammo_l)
	orow.add_child(ammo)
	col.add_child(orow)
	# APC: the squad aboard.
	var arow := UIKit.hbox(6)
	arow.add_child(UIKit.icon({"apc": "squad", "fuel_tanker": "fuel", "outpost_kit": "outpost"}.get(str(v.get("kind", "")), "mlrs"), 14))
	var aboard := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	aboard.clip_text = true
	aboard.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	aboard.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	arow.add_child(aboard)
	arow.visible = str(v.get("kind", "")) in ["apc", "mlrs", "fuel_tanker", "outpost_kit"]  # MLRS: the rockets in the pod; tanker: its load; outpost: how far it is up
	col.add_child(arow)
	frame.add_child(col)
	b.add_child(frame)
	b.custom_minimum_size = Vector2(0, frame.get_combined_minimum_size().y)
	frame.minimum_size_changed.connect(func() -> void: b.custom_minimum_size.y = frame.get_combined_minimum_size().y)
	_rows[id] = {"button": b, "sb": sb, "name": name, "state": st, "lights": lights, "bar": bar, "hp": hp,
			"oicon": oicon, "order": order, "fuel": fuel, "ammo": ammo, "aboard": aboard}
	return b


func _update_row(v: Dictionary, selected: bool) -> void:
	var r: Dictionary = _rows.get(int(v.get("id", -1)), {})
	if r.is_empty():
		return
	r.name.text = Catalog.vehicle_name(v)
	var st := str(v.get("state", "parked"))
	r.state.text = tr(Catalog.VEHICLE_STATES.get(st, "VSTATE_PARKED"))
	# Silent watch (core 3f review): holding out in the field with the engine off.
	var silent := v.has("engine") and not bool(v.get("engine", true)) and not bool(v.get("in_bay", false)) \
			and st == "parked" and str(v.get("order", "")) != "return"
	if silent:
		r.state.text += " · " + tr("VEH_ENGINE_OFF")
	(r.state as Control).tooltip_text = tr("VEH_ENGINE_OFF_TIP") if silent else ""
	(r.state as Control).mouse_filter = Control.MOUSE_FILTER_PASS if silent else Control.MOUSE_FILTER_IGNORE
	var scol := T.TEXT_MUTED
	match st:
		"driving": scol = T.INFO
		"engaging": scol = T.ACCENT
		"loading": scol = T.INFO
	r.state.add_theme_color_override(&"font_color", scol)
	var on := bool(v.get("lights", false))
	var lb: Button = r.lights
	lb.set_pressed_no_signal(on)
	(lb as CanvasItem).modulate = T.ACCENT if on else Color.WHITE
	lb.tooltip_text = tr("VEH_LIGHTS_ON_TIP" if on else "VEH_LIGHTS_OFF_TIP")
	lb.disabled = not world.has_method("set_vehicle_lights")
	var hp := float(v.get("hp", 0.0))
	var mx := maxf(1.0, float(v.get("hp_max", 1.0)))
	var pct := hp / mx
	r.bar.max_value = mx
	r.bar.value = hp
	r.bar.theme_type_variation = "BarOk" if pct >= 0.6 else ("BarAccent" if pct >= 0.3 else "BarDanger")
	r.hp.text = "%s / %s" % [Settings.fmt_int(roundi(hp)), Settings.fmt_int(roundi(mx))]
	r.hp.add_theme_color_override(&"font_color", T.DANGER if pct < 0.3 else T.TEXT_MUTED)
	var order := str(v.get("order", "return"))
	(r.oicon as TextureRect).texture = UIKit.icon_texture(Catalog.VEHICLE_ORDERS.get(order, ["", "return"])[1])
	r.order.text = order_text(v)
	var ocol := T.TEXT_MUTED if order == "return" else T.ACCENT
	r.order.add_theme_color_override(&"font_color", ocol)
	(r.oicon as CanvasItem).modulate = ocol
	(r.fuel as Control).visible = not bool(v.get("fuel_ok", true))
	(r.ammo as Control).visible = not bool(v.get("ammo_ok", true))
	if v.has("rockets"):
		var full := int(v.rockets) >= int(v.get("rockets_max", 12))
		r.aboard.text = tr("VEH_ROCKETS" if full or bool(v.get("in_bay", false)) else "VEH_ROCKETS_RELOAD") \
				.format({"n": int(v.rockets), "max": int(v.get("rockets_max", 12))})
		r.aboard.add_theme_color_override(&"font_color", T.TEXT if int(v.rockets) > 0 else T.DANGER)
	elif v.has("post"):
		var hunters := int(v.get("hunters", 0))
		var stage := str(v.post)
		r.aboard.text = tr("VEH_POST_FOUND" if hunters > 0 else {"unfold": "VEH_POST_UNFOLD", "up": "VEH_POST_UP",
				"pack": "VEH_POST_PACK"}.get(stage, "VEH_POST_FOLDED")).format({"n": hunters,
				"p": roundi(100.0 * (1.0 - float(v.get("post_up", 0.0)) if stage == "pack" else float(v.get("post_up", 0.0)))),
				"m": roundi(float(v.get("radar_range", 100.0)))})
		r.aboard.add_theme_color_override(&"font_color", T.DANGER if hunters > 0 else (T.TEXT if stage == "up" else T.TEXT_MUTED))
	elif v.has("load"):
		r.aboard.text = tr("VEH_TANK_LOAD").format({"n": Settings.fmt_int(roundi(float(v.load))), "max": Settings.fmt_int(roundi(float(v.get("load_max", 100.0))))})
		r.aboard.add_theme_color_override(&"font_color", T.TEXT if float(v.load) >= 0.5 else T.TEXT_MUTED)
	else:
		r.aboard.text = aboard_text(v)
		r.aboard.add_theme_color_override(&"font_color", T.TEXT if has_squad(v) else T.TEXT_MUTED)
	var crew := PackedStringArray()
	for c in v.get("crew", []):
		crew.append(str(c))
	(r.button as Control).tooltip_text = tr("VEH_ROW_TIP").format({"crew": ", ".join(crew) if not crew.is_empty() else "-"})
	var sb: StyleBoxFlat = r.sb
	sb.border_color = T.ACCENT if selected else (T.DANGER if pct < 0.3 else T.LINE)
	sb.bg_color = Color(T.ACCENT, 0.08) if selected else Color(T.BG, 0.45)


static func has_squad(v: Dictionary) -> bool:
	var a: Variant = v.get("squad_aboard", -1)
	if a is String:
		return a != ""
	return a != null and int(a) >= 0


func aboard_text(v: Dictionary) -> String:
	if not has_squad(v):
		return tr("VEH_ABOARD_NONE")
	var a: Variant = v.get("squad_aboard", -1)
	var name := str(a)
	if not (a is String) and build:
		var sq: Dictionary = build.squad(int(a))
		name = Catalog.squad_name(sq) if not sq.is_empty() else tr("VEH_SQUAD_N").format({"n": int(a)})
	return tr("VEH_ABOARD").format({"name": name})


## Order line: "Patrol between 2 points", "Sortie 120 m NE", "Parked" ...
func order_text(v: Dictionary) -> String:
	var order := str(v.get("order", "return"))
	var st := str(v.get("state", ""))
	var pts: Array = Array(v.get("order_points", []))
	var where := {}
	if not pts.is_empty():
		var p := Catalog.point_to_world(float(pts[0].x), float(pts[0].y))
		var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell")) \
				if world.has_method("get_command_post_cell") else Vector3.ZERO
		where = {"m": Settings.fmt_int(roundi(Vector2(p.x - cp.x, p.z - cp.z).length())),
			"dir": tr("DIRS_" + Catalog.COMPASS[Catalog.compass(cp, p)])}
	if str(v.get("post", "")) == "pack":
		return tr("VORDER_TEXT_PACK")
	match order:
		"deploy":
			return tr({"unfold": "VORDER_TEXT_UNFOLD", "up": "VORDER_TEXT_POST"}.get(str(v.get("post", "")), "VORDER_TEXT_DEPLOY")).format(where)
		"move":
			return tr("VORDER_TEXT_MOVE_DONE" if st == "parked" or st == "engaging" else "VORDER_TEXT_MOVE").format(where) \
					if not where.is_empty() else tr("VORDER_MOVE")
		"patrol":
			return tr("VORDER_TEXT_PATROL")
		"sortie":
			return tr("VORDER_TEXT_SORTIE").format(where) if not where.is_empty() else tr("VORDER_SORTIE")
		"guard":
			return tr("VORDER_TEXT_GUARD").format(where) if not where.is_empty() else tr("VORDER_GUARD")
		"load":
			return tr("VORDER_TEXT_LOAD")
		"unload":
			return tr("VORDER_TEXT_UNLOAD")
		"fuel_run":
			return _fuel_run_text(v)
	if st == "inbound":
		return tr("VORDER_TEXT_INBOUND")
	return tr("VORDER_TEXT_PARKED" if st == "parked" else "VORDER_TEXT_RETURN")


## The fuel run, per leg: driving out, filling, on the way home, draining or waiting for room / daylight.
func _fuel_run_text(v: Dictionary) -> String:
	var where := {}
	for s in _stations():
		if int(s.get("id", -1)) == int(v.get("station", -1)):
			where = station_where(s)
			where["n"] = Settings.fmt_int(roundi(float(s.get("fuel", 0.0))))
	match str(v.get("leg", "")):
		"out":
			return tr("VORDER_TEXT_RUN_OUT").format(where)
		"fill":
			return tr("VORDER_TEXT_RUN_FILL").format(where)
		"home":
			return tr("VORDER_TEXT_RUN_HOME")
	if float(v.get("load", 0.0)) > 0.5:
		var full := float(_state.get("fuel", 0.0)) >= float(_state.get("fuel_cap", INF)) - 0.5
		return tr("VORDER_TEXT_RUN_FULL" if full else "VORDER_TEXT_RUN_DRAIN")
	return tr("VORDER_TEXT_RUN_NIGHT")


func _stations() -> Array:
	return world.call("get_petrol_stations") if world and world.has_method("get_petrol_stations") else []


## Distance and compass direction of a station from the command post, for texts.
func station_where(s: Dictionary) -> Dictionary:
	var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell"))
	return {"m": Settings.fmt_int(roundi(Vector2(s.pos.x - cp.x, s.pos.z - cp.z).length())),
		"dir": tr("DIRS_" + Catalog.COMPASS[Catalog.compass(cp, s.pos)])}


func _on_row_pressed(id: int) -> void:
	if build == null:
		return
	build.select_vehicle(id)
	var v: Dictionary = build.vehicle(id)
	if not v.is_empty():
		focus_point.emit(build.vehicle_pos(v))


func _set_lights(id: int, on: bool) -> void:
	if world == null or not world.has_method("set_vehicle_lights"):
		return
	world.call("set_vehicle_lights", id, on)
	if hud and hud.has_method("show_toast"):
		var v: Dictionary = build.vehicle(id) if build else {}
		hud.show_toast(tr("TOAST_LIGHTS_ON" if on else "TOAST_LIGHTS_OFF").format({"name": Catalog.vehicle_name(v)}),
				T.ACCENT if on else T.TEXT)


# --- Orders footer -------------------------------------------------------------------------

func _build_orders() -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.6)
	sb.border_color = T.LINE
	sb.border_width_top = 1
	sb.set_content_margin_all(8)
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_STOP
	var v := UIKit.vbox(6)
	var head := UIKit.hbox(8)
	head.add_child(UIKit.label("CMD_ORDERS", "HudCaption"))
	var who := UIKit.value_label("HudStrong", T.ACCENT)
	who.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	who.clip_text = true
	who.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	head.add_child(who)
	var close := UIKit.button("", "ButtonIcon", "close")
	close.focus_mode = Control.FOCUS_NONE
	close.tooltip_text = "HUD_DESELECT"
	close.pressed.connect(func() -> void:
		if build:
			build.select_vehicle(-1))
	head.add_child(close)
	v.add_child(head)
	var btns := {}
	# Three per row: four per row clipped the Dutch labels ("Patrouille", "Bewaken", "Lichten aan").
	var grid := GridContainer.new()
	grid.columns = 3
	grid.add_theme_constant_override(&"h_separation", 6)
	grid.add_theme_constant_override(&"v_separation", 6)
	for t in Catalog.VEHICLE_TOOLS:
		var b := _order_button(Catalog.KINDS[t][1], true)
		b.pressed.connect(func() -> void:
			if build and build.selected_vehicle >= 0:
				build.start_vehicle_tool(t, build.selected_vehicle))
		grid.add_child(b)
		btns[t] = b
	var ret := _order_button("return", false)
	ret.pressed.connect(func() -> void:
		if build:
			var p0: Vector3 = build.vehicle_pos(build.vehicle(build.selected_vehicle))
			build.order_vehicle_to("return", p0, p0))
	grid.add_child(ret)
	btns["return"] = ret
	var lights := _order_button("lights", true)
	lights.pressed.connect(func() -> void:
		if build and build.selected_vehicle >= 0:
			_set_lights(build.selected_vehicle, lights.button_pressed))
	grid.add_child(lights)
	btns["lights"] = lights
	var load := _order_button("load", true)
	load.pressed.connect(func() -> void:
		_picker_open = load.button_pressed
		_picker_sig = ""
		_refresh_orders())
	grid.add_child(load)
	btns["load"] = load
	var unload := _order_button("unload", false)
	unload.pressed.connect(func() -> void:
		if build:
			build.order_apc("unload"))
	grid.add_child(unload)
	btns["unload"] = unload
	var run := _order_button("petrol_station", true)
	run.pressed.connect(func() -> void:
		_picker_open = run.button_pressed
		_picker_sig = ""
		_refresh_orders())
	grid.add_child(run)
	btns["fuel_run"] = run
	v.add_child(grid)
	var picker := UIKit.vbox(4)
	picker.visible = false
	v.add_child(picker)
	var hint := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hint.custom_minimum_size = Vector2(300, 0)
	v.add_child(hint)
	p.add_child(v)
	p.visible = false
	_orders = {"panel": p, "who": who, "buttons": btns, "picker": picker, "hint": hint}
	return p


func _order_button(icon_name: String, toggle: bool) -> Button:
	var b := UIKit.button("", "ButtonSeg", icon_name)
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.toggle_mode = toggle
	b.focus_mode = Control.FOCUS_ALL
	b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	# Clip as a last resort so a long label can never widen the panel.
	b.clip_text = true
	b.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	b.custom_minimum_size = Vector2(0, 36)
	b.alignment = HORIZONTAL_ALIGNMENT_CENTER
	return b


func _refresh_orders() -> void:
	var sel: int = build.selected_vehicle if build else -1
	var v: Dictionary = build.vehicle(sel) if sel >= 0 else {}
	var p: Control = _orders.panel
	p.visible = not v.is_empty()
	if not p.visible:
		_picker_open = false
		return
	var apc := str(v.get("kind", "")) == "apc"
	var inbound := str(v.get("state", "")) == "inbound"
	var can := world.has_method("order_vehicle") and not inbound
	_orders.who.text = Catalog.vehicle_name(v)
	var b: Dictionary = _orders.buttons
	for t in Catalog.VEHICLE_TOOLS:
		var btn: Button = b[t]
		btn.text = tr(Catalog.VEHICLE_ORDERS[t.substr(4)][0])
		btn.set_pressed_no_signal(build.tool == t)
		btn.disabled = not can
	b["return"].text = tr("VORDER_RETURN")
	b["return"].disabled = not can or (str(v.get("order", "")) == "return") or str(v.get("post_next", "")) == "return"
	var lights_on := bool(v.get("lights", false))
	b.lights.text = tr("VEH_LIGHTS_ON" if lights_on else "VEH_LIGHTS_OFF")
	b.lights.set_pressed_no_signal(lights_on)
	b.lights.disabled = not world.has_method("set_vehicle_lights") or str(v.get("post", "")) != ""  # an outpost stays dark
	b.lights.tooltip_text = tr("VEH_LIGHTS_ON_TIP" if lights_on else "VEH_LIGHTS_OFF_TIP")
	var aboard := has_squad(v)
	b.load.visible = apc
	b.unload.visible = apc
	b.load.text = tr("VORDER_LOAD")
	b.unload.text = tr("VORDER_UNLOAD")
	b.load.disabled = not can or aboard
	b.unload.disabled = not can or not aboard
	var tanker := str(v.get("kind", "")) == "fuel_tanker"
	b.fuel_run.visible = tanker
	b.fuel_run.text = tr("VORDER_FUEL_RUN")
	b.fuel_run.disabled = not can
	var kit := str(v.get("kind", "")) == "outpost_kit"
	b.veh_deploy.visible = kit
	for t in ["veh_patrol", "veh_sortie", "veh_guard"]:
		b[t].visible = not tanker and not kit  # no gun on the road: nothing to patrol, sortie or guard with
	if (aboard or not apc) and not tanker:
		_picker_open = false
	b.fuel_run.set_pressed_no_signal(_picker_open and tanker)
	b.load.set_pressed_no_signal(_picker_open)
	_refresh_picker()
	var hint := "VEH_HINT_PICK"
	var hcol := T.TEXT_MUTED
	match str(build.tool):
		"veh_move": hint = "VEH_HINT_MOVE"
		"veh_patrol": hint = "VEH_HINT_PATROL_2" if build.get("_patrol_set") else "VEH_HINT_PATROL_1"
		"veh_sortie": hint = "VEH_HINT_SORTIE"
		"veh_guard": hint = "VEH_HINT_GUARD"
		"veh_deploy": hint = "VEH_HINT_DEPLOY"
	if build.tool in Catalog.VEHICLE_TOOLS:
		hcol = T.ACCENT
	elif inbound:
		hint = "VEH_HINT_INBOUND"
	elif _picker_open:
		hint = "VEH_HINT_FUEL_RUN" if tanker else "VEH_HINT_LOAD"
		hcol = T.ACCENT
	elif not bool(v.get("fuel_ok", true)):
		hint = "VEH_HINT_NO_FUEL"
		hcol = T.DANGER
	elif tanker:
		hint = "VEH_HINT_TANKER"
	elif kit:
		hint = {"unfold": "VEH_HINT_POST_UNFOLD", "up": "VEH_HINT_POST_UP", "pack": "VEH_HINT_POST_PACK"}.get(str(v.get("post", "")), "VEH_HINT_KIT")
	elif bool(_state.get("is_night", false)) and not lights_on:
		hint = "VEH_HINT_BLACKOUT"
	_orders.hint.text = tr(hint)
	_orders.hint.add_theme_color_override(&"font_color", hcol)


## The APC's squad picker: one row per squad with its distance; squads the core refuses
## (ERR_SQUAD_FAR, ERR_FULL) are disabled with the reason.
func _refresh_picker() -> void:
	var box: VBoxContainer = _orders.picker
	box.visible = _picker_open
	if not _picker_open:
		return
	if str(build.vehicle(build.selected_vehicle).get("kind", "")) == "fuel_tanker":
		_refresh_station_picker(box)
		return
	var squads: Array = build.squads if build else []
	var v: Dictionary = build.vehicle(build.selected_vehicle)
	var here: Vector3 = build.vehicle_pos(v)
	var sig := TranslationServer.get_locale()
	for sq in squads:
		sig += "%s;" % sq.get("id", 0)
	if sig != _picker_sig:
		_picker_sig = sig
		for c in box.get_children():
			box.remove_child(c)
			c.queue_free()
		if squads.is_empty():
			box.add_child(UIKit.label("VEH_PICK_NO_SQUADS", "HudCaption"))
		for sq in squads:
			var id := int(sq.get("id", -1))
			var row := UIKit.button("", "ButtonSeg", Catalog.REQUISITIONS.get(str(sq.get("kind", "")), ["", "squad"])[1])
			row.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
			row.focus_mode = Control.FOCUS_ALL
			row.alignment = HORIZONTAL_ALIGNMENT_LEFT
			row.custom_minimum_size = Vector2(0, 32)
			row.set_meta("squad", id)
			row.pressed.connect(func() -> void:
				if build.order_apc("load", id):
					_picker_open = false
					_refresh_orders())
			box.add_child(row)
	for row in box.get_children():
		if not (row is Button):
			continue
		var id: int = row.get_meta("squad")
		var sq: Dictionary = build.squad(id)
		var sum := Vector3.ZERO
		var n := 0
		for so in sq.get("soldiers", []):
			if so is Dictionary and so.has("pos"):
				sum += so.pos
				n += 1
		var dist := roundi(Vector2((sum / maxi(1, n)).x - here.x, (sum / maxi(1, n)).z - here.z).length()) if n > 0 else -1
		var why: String = build.apc_load_reason(id)
		var txt := tr("VEH_PICK_ROW").format({"name": Catalog.squad_name(sq),
				"m": Settings.fmt_int(dist) if dist >= 0 else "?"})
		if why != "":
			txt += " · " + _reason(why)
		row.text = txt
		row.disabled = why != ""


## The tanker's station picker: nearest first, with litres left and why not.
func _refresh_station_picker(box: VBoxContainer) -> void:
	var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell"))
	var list: Array = _stations()
	list.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		return a.pos.distance_squared_to(cp) < b.pos.distance_squared_to(cp))
	var sig := "st" + TranslationServer.get_locale() + str(list.size())
	if sig != _picker_sig:
		_picker_sig = sig
		for c in box.get_children():
			box.remove_child(c)
			c.queue_free()
		if list.is_empty():
			box.add_child(UIKit.label("VEH_PICK_NO_STATIONS", "HudCaption"))
		for s in list:
			var row := UIKit.button("", "ButtonSeg", "petrol_station")
			row.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
			row.focus_mode = Control.FOCUS_ALL
			row.alignment = HORIZONTAL_ALIGNMENT_LEFT
			row.custom_minimum_size = Vector2(0, 32)
			var at: Vector3 = s.pos
			row.pressed.connect(func() -> void:
				if build.order_vehicle_to("fuel_run", at, at):
					_picker_open = false
					_refresh_orders())
			box.add_child(row)
	for i in list.size():
		var row: Button = box.get_child(i)
		var s: Dictionary = list[i]
		var args := station_where(s)
		args["n"] = Settings.fmt_int(roundi(float(s.fuel)))
		var empty := float(s.fuel) <= 0.0
		var txt := tr("VEH_PICK_STATION_EMPTY" if empty else "VEH_PICK_STATION").format(args)
		if not empty and int(s.get("tankers", 0)) > 0:
			txt += " · " + tr("VEH_PICK_STATION_TANKERS").format({"n": int(s.tankers)})
		elif not empty and not bool(s.get("claimed", false)):
			txt += " · " + tr("VEH_PICK_STATION_UNCLAIMED")
		row.text = txt
		row.disabled = empty


static func _reason(key: String) -> String:
	var v := "VEH_" + key
	if TranslationServer.translate(v) != v:
		return TranslationServer.translate(v)
	return TranslationServer.translate(key)
