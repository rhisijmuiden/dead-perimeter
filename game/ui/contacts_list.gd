extends PanelContainer
## Contacts list (step 3e): a small collapsible plate under the alerts. One row per contact
## from DPWorld.get_contacts(): source icon, estimated count, source, bearing and distance from
## the command post, and age. Click a row = jump the camera there; hover = ring on the map.
## Fresh contacts sit on top; stale ones (last seen) fade. Contacts already in sight (the
## core's `in_sight`; the map draws no ring for them) sink below the others, dimmed.

signal jump(pos: Vector3)
signal hover(pos: Vector3, radius: float)  # radius < 0 = hover ended

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const MAX_ROWS := 6
const ROW_H := 30

var expanded := true

var _head: Button
var _count: Label
var _chev: TextureRect
var _rows_box: VBoxContainer
var _rows: Array = []     # pooled row buttons
var _more: Label
var _shown: Array = []    # contacts behind the visible rows, in row order
var _max_rows := MAX_ROWS


func _init() -> void:
	var sb := StyleBoxFlat.new()
	sb.bg_color = T.PLATE
	sb.border_color = T.LINE
	sb.border_width_left = 3
	sb.border_color = T.ACCENT
	sb.content_margin_left = 12
	sb.content_margin_right = 10
	sb.content_margin_top = 6
	sb.content_margin_bottom = 6
	add_theme_stylebox_override(&"panel", sb)
	mouse_filter = Control.MOUSE_FILTER_STOP
	custom_minimum_size = Vector2(440, 0)


func _ready() -> void:
	var v := UIKit.vbox(2)
	add_child(v)
	_head = Button.new()
	_head.flat = true
	_head.focus_mode = Control.FOCUS_NONE
	_head.custom_minimum_size = Vector2(0, 30)
	_head.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	_head.tooltip_text = "CONTACTS_TOGGLE_TIP"
	_head.pressed.connect(func() -> void:
		expanded = not expanded
		_apply_expanded())
	var hrow := UIKit.hbox(8)
	hrow.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	hrow.add_child(UIKit.icon("radar", 18, T.ACCENT))
	hrow.add_child(UIKit.label("CONTACTS_TITLE", "HudTitle"))
	_count = UIKit.value_label("HudStrong", T.ACCENT)
	hrow.add_child(_count)
	hrow.add_child(UIKit.spacer())
	var hint := UIKit.label("CONTACTS_CLICK_HINT", "HudCaption")
	hint.name = "Hint"
	hrow.add_child(hint)
	_chev = UIKit.icon("chevron_up", 14, T.TEXT_MUTED)
	hrow.add_child(_chev)
	_head.add_child(hrow)
	v.add_child(_head)
	_rows_box = UIKit.vbox(0)
	v.add_child(_rows_box)
	_more = UIKit.value_label("HudCaption")
	_more.visible = false
	v.add_child(_more)


## contacts: get_contacts(); origin: the command post in world space (bearing and distance).
## max_rows: how many rows fit above whatever sits below (0 = header only).
func refresh(contacts: Array, origin: Vector3, max_rows := MAX_ROWS) -> void:
	_max_rows = clampi(max_rows, 0, MAX_ROWS)
	var list := contacts.duplicate()
	# Out-of-sight first (those are what the list is for), then fresh before last-seen.
	list.sort_custom(func(a, b) -> bool:
		var sa := bool(a.get("in_sight", false))
		var sb := bool(b.get("in_sight", false))
		if sa != sb:
			return sb
		var la := str(a.get("source", "")) == "last_seen"
		var lb := str(b.get("source", "")) == "last_seen"
		if la != lb:
			return lb
		return float(a.get("age_s", 0.0)) < float(b.get("age_s", 0.0)))
	_count.text = Settings.fmt_int(list.size())
	var n := mini(list.size(), _max_rows)
	while _rows.size() < n:
		_rows.append(_make_row())
	_shown = list.slice(0, n)
	for i in _rows.size():
		var r: Dictionary = _rows[i]
		var b: Button = r.button
		b.visible = i < n and expanded
		if i >= n:
			continue
		var c: Dictionary = list[i]
		var src := str(c.get("source", "radar"))
		var meta: Array = Catalog.CONTACT_SOURCES.get(src, ["CONTACT_SRC_RADAR", "radar"])
		var stale := src == "last_seen"
		var age := float(c.get("age_s", 0.0))
		# `pos` carries the ground height (camera jump / hover ring); x, y are core metres.
		var p: Vector3 = c.get("pos", Catalog.point_to_world(float(c.get("x", 0.0)), float(c.get("y", 0.0))))
		var roaming := bool(c.get("roaming", false))
		var dist := roundi(Vector2(p.x - origin.x, p.z - origin.z).length())
		var est := int(c.get("count_est", 0))
		r.icon.texture = UIKit.icon_texture(meta[1])
		r.icon.modulate = T.TEXT_MUTED if stale else T.ACCENT
		r.count.text = tr("CONTACT_COUNT_100") if est >= 100 else tr("CONTACT_COUNT").format({"n": Settings.fmt_int(est)})
		r.count.add_theme_color_override(&"font_color", T.TEXT_MUTED if stale else (T.DANGER if est >= 50 else T.TEXT))
		r.src.text = tr(meta[0]) if not roaming else "%s · %s" % [tr(meta[0]), tr("CONTACT_ROAMING")]
		r.where.text = tr("CONTACT_WHERE").format({"m": Settings.fmt_int(dist),
				"dir": tr("DIRS_" + Catalog.COMPASS[Catalog.compass(origin, p)])})
		r.age.text = tr("CONTACT_AGE_S").format({"s": Settings.fmt_int(floori(age))}) if age < 60.0 \
				else tr("CONTACT_AGE_M").format({"m": Settings.fmt_int(floori(age / 60.0))})
		# Old contacts fade out over their last 10 s (30 s life, 60 s for radar).
		var ttl := 60.0 if src == "radar" else 30.0
		b.modulate.a = clampf((ttl - age) / 10.0, 0.45, 1.0) * (0.5 if bool(c.get("in_sight", false)) else 1.0)
		b.tooltip_text = tr("CONTACT_ROW_TIP") if not roaming else "%s\n%s" % [tr("CONTACT_ROW_TIP"), tr("CONTACT_ROAMING_TIP")]
		b.set_meta("pos", p)
		b.set_meta("radius", float(c.get("radius_m", _ring_radius(est))))
	_more.visible = expanded and list.size() > n and _max_rows > 0
	_more.text = tr("CONTACTS_MORE").format({"n": list.size() - n})
	_apply_expanded()


func _apply_expanded() -> void:
	_chev.texture = UIKit.icon_texture("chevron_up" if expanded else "chevron_down")
	_rows_box.visible = expanded and _max_rows > 0
	(_head.get_child(0).get_node("Hint") as Control).visible = expanded and _max_rows > 0
	for i in _rows.size():
		(_rows[i].button as Control).visible = expanded and i < _shown.size()
	reset_size()


## Fallback ring radius (core dp::contact_radius, sent as radius_m) for a group of about `n` walkers.
static func _ring_radius(n: int) -> float:
	return clampf(4.0 + sqrt(float(maxi(n, 1))) * 1.6, 5.0, 22.0)


func _make_row() -> Dictionary:
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_NONE
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.custom_minimum_size = Vector2(0, ROW_H)
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	var row := UIKit.hbox(8)
	row.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	var icon := UIKit.icon("radar", 16, T.ACCENT)
	row.add_child(icon)
	var count := UIKit.value_label("HudStrong")
	count.custom_minimum_size = Vector2(48, 0)
	row.add_child(count)
	var src := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	src.custom_minimum_size = Vector2(136, 0)
	src.clip_text = true
	src.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	row.add_child(src)
	var where := UIKit.value_label("HudLabel")
	where.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	where.clip_text = true
	where.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	row.add_child(where)
	var age := UIKit.value_label("HudCaption")
	age.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	age.custom_minimum_size = Vector2(52, 0)
	row.add_child(age)
	b.add_child(row)
	b.pressed.connect(func() -> void:
		if b.has_meta("pos"):
			jump.emit(b.get_meta("pos")))
	b.mouse_entered.connect(func() -> void:
		if b.has_meta("pos"):
			hover.emit(b.get_meta("pos"), float(b.get_meta("radius", 8.0))))
	b.mouse_exited.connect(func() -> void: hover.emit(Vector3.ZERO, -1.0))
	_rows_box.add_child(b)
	return {"button": b, "icon": icon, "count": count, "src": src, "where": where, "age": age}
