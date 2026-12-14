extends VBoxContainer
## Selection panel section for the step 3f vehicle buildings (garage, heavy hangar): one row per
## bay with its size class, the parked vehicle and its repair progress, plus the vehicles waiting
## on the apron when every bay is taken. Clicking a bay with a vehicle selects it for orders.
##
## Reads get_cell_info().bays ([{vehicle: id (-1 empty), vehicle_id, in_bay, repair: 0..1}]) and
## get_cell_info().apron (ids) when the core sends them; older cores: worked out from
## get_vehicles() (in_bay / on_apron flags, else parked inside / within 8 m of the footprint).

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const APRON_M := 8.0
const REPAIR_PER_MIN := 0.02   # contract: 2 % condition per in-game minute in a bay

var world: Node
var build: Node   # build_controller.gd
var hud: Node

var _bays: Array = []      # row widgets
var _apron: Label
var _note: Label


func _init() -> void:
	add_theme_constant_override(&"separation", 6)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	var head := UIKit.hbox(8)
	head.add_child(UIKit.label("SEL_BAYS", "HudCaption"))
	add_child(head)
	for i in 2:
		var b := Button.new()
		b.theme_type_variation = "ButtonRow"
		b.focus_mode = Control.FOCUS_NONE
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		var frame := PanelContainer.new()
		var sb := StyleBoxFlat.new()
		sb.bg_color = Color(T.BG, 0.45)
		sb.border_color = T.LINE
		sb.border_width_left = 2
		sb.set_content_margin_all(6)
		sb.content_margin_left = 10
		frame.add_theme_stylebox_override(&"panel", sb)
		frame.mouse_filter = Control.MOUSE_FILTER_IGNORE
		frame.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		var col := UIKit.vbox(4)
		var top := UIKit.hbox(8)
		var tag := UIKit.value_label("HudCaption")
		tag.custom_minimum_size = Vector2(54, 0)
		top.add_child(tag)
		var ic := UIKit.icon("patrol_4x4", 18, T.TEXT)
		top.add_child(ic)
		var name := UIKit.value_label("HudStrong")
		name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		name.clip_text = true
		name.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		top.add_child(name)
		var pct := UIKit.value_label("HudValueSmall")
		top.add_child(pct)
		col.add_child(top)
		var bar := ProgressBar.new()
		bar.theme_type_variation = "BarOk"
		bar.show_percentage = false
		bar.max_value = 1.0
		bar.custom_minimum_size = Vector2(0, 5)
		bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		col.add_child(bar)
		var sub := UIKit.value_label("HudCaption")
		sub.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		col.add_child(sub)
		frame.add_child(col)
		b.add_child(frame)
		b.custom_minimum_size = Vector2(0, frame.get_combined_minimum_size().y)
		frame.minimum_size_changed.connect(func() -> void: b.custom_minimum_size.y = frame.get_combined_minimum_size().y)
		b.pressed.connect(func() -> void: _on_bay(i))
		add_child(b)
		_bays.append({"button": b, "sb": sb, "tag": tag, "icon": ic, "name": name, "pct": pct, "bar": bar, "sub": sub,
				"vid": -1})
	_apron = UIKit.value_label("HudLabel", T.ACCENT)
	_apron.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(_apron)
	_note = UIKit.value_label("HudCaption")
	_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(_note)


func refresh(kind: String, cell: Vector2i, info: Dictionary) -> bool:
	var shown := Catalog.VEHICLE_BUILDINGS.has(kind)
	visible = shown
	if not shown:
		return false
	var meta: Array = Catalog.VEHICLE_BUILDINGS[kind]
	var list: Array = world.call("get_vehicles") if world and world.has_method("get_vehicles") else []
	var by_id := {}
	for v in list:
		by_id[int(v.get("id", -1))] = v
	# Bays: the core's answer, else parked vehicles inside the footprint.
	var o: Vector2i = info.get("origin", cell)
	var sz: Vector2i = info.get("size", Catalog.SIZES.get(kind, Vector2i(3, 4)))
	var a: Vector3 = world.call("cell_to_world", o)
	var b: Vector3 = world.call("cell_to_world", o + sz - Vector2i.ONE)
	var rect := Rect2(Vector2(minf(a.x, b.x) - 1.0, minf(a.z, b.z) - 1.0), Vector2(absf(b.x - a.x) + 2.0, absf(b.z - a.z) + 2.0))
	var bays: Array = []
	if info.has("bays"):
		for e in info.bays:
			# Core: `vehicle` = parked inside (-1 none); `vehicle_id` = assigned to the bay, also
			# while it is out (0 = free bay); `in_bay` and get_vehicles().in_bay say whether it is
			# inside. Trust the core's flags, never the drawn position (playtest 3f: a vehicle in
			# the garage was listed on the apron).
			var inside := int(e.get("vehicle", -1))
			var owner := int(e.get("vehicle_id", 0))
			if inside < 0 and owner > 0 and (bool(e.get("in_bay", false)) or bool(by_id.get(owner, {}).get("in_bay", false))):
				inside = owner
			if inside >= 0:
				bays.append({"vid": inside, "repair": float(e.get("repair", -1.0))})
			elif owner > 0:
				bays.append({"vid": owner, "repair": -1.0, "out": true})
			else:
				bays.append({"vid": -1, "repair": -1.0})
	else:
		for v in list:
			if str(v.get("state", "")) != "parked":
				continue
			var p: Vector3 = build.vehicle_pos(v) if build else Vector3.ZERO
			if rect.has_point(Vector2(p.x, p.z)) and bays.size() < int(meta[0]):
				bays.append({"vid": int(v.get("id", -1)), "repair": -1.0})
	while bays.size() < int(meta[0]):
		bays.append({"vid": -1, "repair": -1.0})
	var in_bay := {}
	for i in _bays.size():
		var r: Dictionary = _bays[i]
		var e: Dictionary = bays[i] if i < bays.size() else {"vid": -1}
		var v: Dictionary = by_id.get(int(e.vid), {})
		r.vid = int(e.vid) if not v.is_empty() else -1
		r.tag.text = tr("SEL_BAY_N").format({"n": i + 1, "size": meta[1]})
		var empty := v.is_empty()
		(r.icon as Control).visible = not empty
		(r.bar as Control).visible = not empty
		(r.pct as Control).visible = not empty
		(r.button as Button).disabled = empty
		(r.button as Control).tooltip_text = "" if empty else tr("SEL_BAY_SELECT_TIP")
		var sb: StyleBoxFlat = r.sb
		if empty:
			r.name.text = tr("SEL_BAY_EMPTY")
			r.name.add_theme_color_override(&"font_color", T.TEXT_MUTED)
			r.sub.text = tr("SEL_BAY_FITS_M" if meta[1] == "M" else "SEL_BAY_FITS_L")
			sb.border_color = T.LINE
			continue
		var out := bool(e.get("out", false))
		if not out:
			in_bay[r.vid] = true
		(r.icon as TextureRect).texture = UIKit.icon_texture(Catalog.vehicle_icon(str(v.get("kind", ""))))
		r.name.text = Catalog.vehicle_name(v)
		r.name.add_theme_color_override(&"font_color", T.TEXT)
		var cond := clampf(float(v.get("hp", 0.0)) / maxf(1.0, float(v.get("hp_max", 1.0))), 0.0, 1.0)
		r.bar.value = cond
		r.bar.theme_type_variation = "BarOk" if cond >= 0.999 else "BarAccent"
		r.pct.text = "%d%%" % roundi(cond * 100.0)
		if out:
			r.sub.text = tr("SEL_BAY_OUT")
			r.sub.add_theme_color_override(&"font_color", T.TEXT_MUTED)
			sb.border_color = T.LINE
		elif cond >= 0.999:
			r.sub.text = tr("SEL_BAY_READY")
			r.sub.add_theme_color_override(&"font_color", T.OK)
			sb.border_color = T.OK
		else:
			# Core 3f: bay repair runs with or without power (power only counts in the demand).
			var mins := ceili((1.0 - cond) / REPAIR_PER_MIN)
			r.sub.text = tr("SEL_BAY_REPAIRING").format({"m": Settings.fmt_int(mins)})
			r.sub.add_theme_color_override(&"font_color", T.ACCENT)
			sb.border_color = T.ACCENT
	# Apron: vehicles of this building the core says wait on the apron (get_vehicles().on_apron,
	# home = this building). Older cores without the flag: parked next to the building, not in a bay.
	var apron := PackedStringArray()
	var near := rect.grow(APRON_M)
	if info.has("apron"):  # core 3f playtest: ids parked on this building's apron
		for aid in info.apron:
			var av: Dictionary = by_id.get(int(aid), {})
			if not av.is_empty() and not in_bay.has(int(aid)):
				apron.append(Catalog.vehicle_name(av))
		list = []  # the core answered: no guessing below
	for v in list:
		var id := int(v.get("id", -1))
		if in_bay.has(id) or bool(v.get("in_bay", false)):
			continue
		if v.has("on_apron"):
			var home: Vector2i = v.get("home", Vector2i(-1, -1))
			if bool(v.on_apron) and home == o:
				apron.append(Catalog.vehicle_name(v))
			continue
		if str(v.get("state", "")) != "parked":
			continue
		var p: Vector3 = build.vehicle_pos(v) if build else Vector3.ZERO
		if near.has_point(Vector2(p.x, p.z)) and not rect.has_point(Vector2(p.x, p.z)):
			apron.append(Catalog.vehicle_name(v))
	_apron.visible = not apron.is_empty()
	_apron.text = tr("SEL_APRON").format({"list": ", ".join(apron)})
	_note.text = tr("SEL_BAY_NOTE")
	return true


func _on_bay(i: int) -> void:
	var vid: int = _bays[i].vid
	if vid < 0 or build == null:
		return
	build.select_vehicle(vid)
