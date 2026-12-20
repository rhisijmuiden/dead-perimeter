extends PanelContainer
## Base panel (B, left side): headcount, morale with its breakdown, job priority and the
## survivor roster with procedural portraits. Talks to DPWorld through get_state(),
## get_survivors() and set_job_priority() (step 3a contract).
##
## Keyboard: every row and arrow button takes focus (Tab / Shift+Tab, arrows), Enter or
## Space activates, Esc or B closes. Job rows also reorder by drag and drop.

signal closed
signal focus_cell(cell: Vector2i)

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")
const Portrait := preload("res://ui/portrait.gd")
const RateArrow := preload("res://ui/rate_arrow.gd")

const DEFAULT_PRIORITY := ["defence", "water", "food", "research", "repair"]
## Forest cells still marked for felling (get_state().clearing_queued), shown on the repair row.
var _clearing_left := 0
## Trench cells still marked for digging (get_state().trench_queued), shown on the repair row too.
var _trench_left := 0

var world: Node

var _close: Button
var _stats := {}
var _morale := {}
var _reasons: VBoxContainer
var _prio_box: VBoxContainer
var _priority: Array = DEFAULT_PRIORITY.duplicate()
var _people_count: Label
var _people: VBoxContainer
var _scroll: ScrollContainer
var _empty: Label
var _roster_sig := ""
var _workers := {}  # job category -> people at work
# Step 3c housing breakdown (get_state.housing).
var _housing := {}  # "post"/"tent"/"barracks" -> row widgets
var _housing_box: VBoxContainer
# Step 3d: beds shared by survivors and soldiers.
var _beds := {}


## Bed occupancy: survivors, then soldiers, then free beds (and overflow in Flare), one segment
## per bed so the count reads at a glance.
class BedBar extends Control:
	var survivors := 0
	var soldiers := 0
	var beds := 0

	func _init() -> void:
		custom_minimum_size = Vector2(0, 10)
		mouse_filter = Control.MOUSE_FILTER_IGNORE

	func _draw() -> void:
		var n := maxi(beds, survivors + soldiers)
		if n <= 0:
			return
		var gap := 2.0 if n <= 40 else 0.0
		var w := (size.x - gap * (n - 1)) / float(n)
		for i in n:
			var col: Color
			if i < survivors:
				col = T.TEXT
			elif i < survivors + soldiers:
				col = T.OK
			else:
				col = Color(T.TEXT_MUTED, 0.25)
			if i >= beds:
				col = T.DANGER  # more people than beds: they sleep outside
			draw_rect(Rect2(i * (w + gap), 0, w, size.y), col)


## A job priority row that can be dragged onto another row.
class PriorityRow extends PanelContainer:
	var panel: Node
	var cat := ""

	func _get_drag_data(_at: Vector2) -> Variant:
		var ghost := PanelContainer.new()
		ghost.theme_type_variation = "Plate"
		var l := Label.new()
		l.theme_type_variation = "HudStrong"
		l.text = Catalog.JOB_CATEGORIES[cat][0]
		ghost.add_child(l)
		set_drag_preview(ghost)
		return {"dp_job_category": cat}

	func _can_drop_data(_at: Vector2, data: Variant) -> bool:
		return data is Dictionary and data.has("dp_job_category")

	func _drop_data(_at: Vector2, data: Variant) -> void:
		panel.move_category(str(data.dp_job_category), panel.index_of(cat))


func _init() -> void:
	theme_type_variation = "Plate"
	mouse_filter = Control.MOUSE_FILTER_STOP


func _ready() -> void:
	var v := UIKit.vbox(14)
	add_child(UIKit.margin(v, 8, 4, 8, 6))

	# Header.
	var head := UIKit.hbox(10)
	var title := UIKit.label("BASE_TITLE", "Display")
	head.add_child(title)
	head.add_child(UIKit.spacer())
	head.add_child(UIKit.key_chip("B"))
	_close = UIKit.button("", "ButtonIcon", "close")
	_close.tooltip_text = "BASE_CLOSE_TOOLTIP"
	_close.pressed.connect(func() -> void: closed.emit())
	head.add_child(_close)
	v.add_child(head)

	# Headcount.
	var stats := UIKit.hbox(0)
	for s in [["survivors", "BASE_SURVIVORS"], ["soldiers", "BASE_SOLDIERS"], ["beds", "BASE_HOUSING"], ["idle", "BASE_IDLE"]]:
		var col := UIKit.vbox(2)
		col.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		col.add_child(UIKit.label(s[1], "HudCaption"))
		var val := UIKit.value_label("HudValue")
		col.add_child(val)
		stats.add_child(col)
		_stats[s[0]] = val
		val.set_meta("col", col)
	v.add_child(stats)

	# Where the beds are (step 3c): post or bunker, tents, barracks.
	var hv := UIKit.vbox(4)
	for h in [["post", "flag", "BASE_BEDS_POST"], ["tent", "tent", "BASE_BEDS_TENTS"], ["barracks", "barracks", "BASE_BEDS_BARRACKS"]]:
		var row := UIKit.hbox(8)
		var ic := UIKit.icon(h[1], 16, T.TEXT_MUTED)
		row.add_child(ic)
		var name := UIKit.value_label("HudLabel")
		row.add_child(name)
		var count := UIKit.value_label("HudLabel", T.TEXT_MUTED)
		row.add_child(count)
		row.add_child(UIKit.spacer())
		var beds := UIKit.value_label("HudStrong")
		beds.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		row.add_child(beds)
		hv.add_child(row)
		_housing[h[0]] = {"row": row, "icon": ic, "name": name, "count": count, "beds": beds, "key": h[2]}
	_housing_box = hv
	v.add_child(hv)
	# Who sleeps in them (step 3d): survivors and soldiers share every bed.
	var bv := UIKit.vbox(5)
	var bhead := UIKit.hbox(8)
	bhead.add_child(UIKit.label("BASE_BEDS_SHARED", "HudCaption"))
	bhead.add_child(UIKit.spacer())
	var bused := UIKit.value_label("HudStrong")
	bhead.add_child(bused)
	bv.add_child(bhead)
	var bbar := BedBar.new()
	bv.add_child(bbar)
	var legend := UIKit.hbox(14)
	var lg := {}
	for k in [["survivors", T.TEXT], ["soldiers", T.OK], ["free", Color(T.TEXT_MUTED, 0.45)]]:
		var item := UIKit.hbox(5)
		var sw := ColorRect.new()
		sw.color = k[1]
		sw.custom_minimum_size = Vector2(8, 8)
		sw.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		sw.mouse_filter = Control.MOUSE_FILTER_IGNORE
		item.add_child(sw)
		var l := UIKit.value_label("HudCaption")
		item.add_child(l)
		legend.add_child(item)
		lg[k[0]] = l
	bv.add_child(legend)
	v.add_child(bv)
	_beds = {"box": bv, "used": bused, "bar": bbar, "legend": lg}

	v.add_child(HSeparator.new())

	# Morale.
	var mv := UIKit.vbox(8)
	var mhead := UIKit.hbox(10)
	var mic := UIKit.icon("morale", 22, T.ACCENT)
	mhead.add_child(mic)
	mhead.add_child(UIKit.label("BASE_MORALE", "HudTitle"))
	mhead.add_child(UIKit.spacer())
	var mword := UIKit.value_label("HudStrong")
	mword.size_flags_vertical = Control.SIZE_SHRINK_END
	mhead.add_child(mword)
	var mval := UIKit.value_label("HudValueLarge")
	mhead.add_child(mval)
	mv.add_child(mhead)
	var mbar := ProgressBar.new()
	mbar.show_percentage = false
	mbar.max_value = 100.0
	mbar.custom_minimum_size = Vector2(0, 6)
	mbar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	mv.add_child(mbar)
	_reasons = UIKit.vbox(5)
	mv.add_child(_reasons)
	var slow := UIKit.label("BASE_MORALE_SLOW", "HudLabel", T.DANGER)
	slow.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	mv.add_child(slow)
	v.add_child(mv)
	_morale = {"icon": mic, "word": mword, "value": mval, "bar": mbar, "slow": slow}

	v.add_child(HSeparator.new())

	# Job priority (a real sequence, so the rows are numbered).
	var pv := UIKit.vbox(6)
	pv.add_child(UIKit.label("BASE_PRIORITY", "HudTitle"))
	var hint := UIKit.label("BASE_PRIORITY_HINT", "BodyMuted")
	hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hint.custom_minimum_size = Vector2(300, 0)
	pv.add_child(hint)
	_prio_box = UIKit.vbox(4)
	_prio_box.mouse_filter = Control.MOUSE_FILTER_PASS
	pv.add_child(_prio_box)
	v.add_child(pv)

	v.add_child(HSeparator.new())

	# Roster.
	var rhead := UIKit.hbox(8)
	rhead.add_child(UIKit.label("BASE_PEOPLE", "HudTitle"))
	_people_count = UIKit.value_label("HudCaption")
	_people_count.size_flags_vertical = Control.SIZE_SHRINK_END
	rhead.add_child(_people_count)
	v.add_child(rhead)
	_scroll = ScrollContainer.new()
	_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_scroll.follow_focus = true
	_people = UIKit.vbox(2)
	_people.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_people.mouse_filter = Control.MOUSE_FILTER_PASS
	_scroll.add_child(_people)
	v.add_child(_scroll)
	_empty = UIKit.label("BASE_EMPTY", "BodyMuted")
	_empty.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_empty.custom_minimum_size = Vector2(300, 0)
	v.add_child(_empty)
	v.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_build_priority_rows()


func reset() -> void:
	_priority = DEFAULT_PRIORITY.duplicate()
	_roster_sig = ""
	_build_priority_rows()


## Focus the first control, for keyboard users who opened the panel with B.
func focus_first() -> void:
	var first := _prio_box.get_child(0) if _prio_box.get_child_count() > 0 else null
	if first and first.has_meta("up"):
		(first.get_meta("down") as Button).grab_focus()
	else:
		_close.grab_focus()


# --- Job priority -------------------------------------------------------------

func index_of(cat: String) -> int:
	return _priority.find(cat)


func move_category(cat: String, to: int) -> void:
	var from := _priority.find(cat)
	if from < 0 or to < 0 or to >= _priority.size() or from == to:
		return
	_priority.remove_at(from)
	_priority.insert(to, cat)
	if world and world.has_method("set_job_priority"):
		world.call("set_job_priority", PackedStringArray(_priority))
	_build_priority_rows()


func _move_with_focus(cat: String, dir: int) -> void:
	var to := index_of(cat) + dir
	move_category(cat, to)
	# Keep keyboard focus on the same arrow of the moved row (or the other one at an end).
	for row in _prio_box.get_children():
		if row.cat == cat:
			var b: Button = row.get_meta("up" if dir < 0 else "down")
			if b.disabled:
				b = row.get_meta("down" if dir < 0 else "up")
			b.grab_focus.call_deferred()


func _build_priority_rows() -> void:
	if _prio_box == null:
		return
	for c in _prio_box.get_children():
		_prio_box.remove_child(c)
		c.queue_free()
	for i in _priority.size():
		var cat: String = _priority[i]
		if not Catalog.JOB_CATEGORIES.has(cat):
			continue
		var row := PriorityRow.new()
		row.panel = self
		row.cat = cat
		row.mouse_filter = Control.MOUSE_FILTER_STOP
		row.mouse_default_cursor_shape = Control.CURSOR_DRAG
		var sb := StyleBoxFlat.new()
		sb.bg_color = Color(T.BG, 0.55)
		sb.border_color = T.LINE
		sb.border_width_left = 1
		sb.set_content_margin_all(6)
		sb.content_margin_left = 8
		row.add_theme_stylebox_override(&"panel", sb)
		var h := UIKit.hbox(10)
		var rank := UIKit.value_label("HudValue", T.ACCENT if i == 0 else T.TEXT_MUTED)
		rank.text = Settings.fmt_int(i + 1)
		rank.custom_minimum_size = Vector2(16, 0)
		rank.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
		h.add_child(rank)
		h.add_child(UIKit.icon("grip", 14, Color(T.TEXT_MUTED, 0.8)))
		h.add_child(UIKit.icon(Catalog.JOB_CATEGORIES[cat][1], 20, T.TEXT))
		var tv := UIKit.vbox(0)
		tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		tv.add_child(UIKit.label(Catalog.JOB_CATEGORIES[cat][0], "HudStrong"))
		var desc := UIKit.label(Catalog.JOB_CATEGORIES[cat][0] + "_DESC", "HudCaption")
		desc.clip_text = true
		tv.add_child(desc)
		h.add_child(tv)
		var workers := UIKit.value_label("HudLabel", T.TEXT_MUTED)
		workers.custom_minimum_size = Vector2(78, 0)
		workers.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		workers.set_meta("cat", cat)
		h.add_child(workers)
		row.set_meta("workers", workers)
		var name := tr(Catalog.JOB_CATEGORIES[cat][0])
		var up := _arrow("chevron_up", tr("BASE_MOVE_UP").format({"name": name}), i == 0)
		up.pressed.connect(_move_with_focus.bind(cat, -1))
		var down := _arrow("chevron_down", tr("BASE_MOVE_DOWN").format({"name": name}), i == _priority.size() - 1)
		down.pressed.connect(_move_with_focus.bind(cat, 1))
		h.add_child(up)
		h.add_child(down)
		row.set_meta("up", up)
		row.set_meta("down", down)
		row.add_child(h)
		_prio_box.add_child(row)
	_refresh_workers()


func _arrow(icon_name: String, tip: String, disabled: bool) -> Button:
	var b := UIKit.button("", "ButtonIcon", icon_name)
	b.tooltip_text = tip
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.add_theme_constant_override(&"icon_max_width", 16)
	b.disabled = disabled
	b.focus_mode = Control.FOCUS_ALL
	b.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	return b


func _refresh_workers() -> void:
	for row in _prio_box.get_children():
		var l: Label = row.get_meta("workers")
		var n: int = _workers.get(row.cat, 0)
		l.text = tr("BASE_WORKERS").format({"n": Settings.fmt_int(n)})
		# Forest clearing: the repair crew also fells marked forest (after repairs and upgrades).
		if row.cat == "repair" and _clearing_left > 0:
			l.text = tr("BASE_WORKERS_FELLING").format({"n": Settings.fmt_int(n), "left": Settings.fmt_int(_clearing_left)})
		# Trenches: dug by the same crew after felling.
		if row.cat == "repair" and _trench_left > 0:
			if _clearing_left > 0:
				l.text += " " + tr("BASE_WORKERS_DIGGING").format({"left": Settings.fmt_int(_trench_left)})
			else:
				l.text = tr("BASE_WORKERS_DIGGING_ONLY").format({"n": Settings.fmt_int(n), "left": Settings.fmt_int(_trench_left)})
		l.add_theme_color_override(&"font_color", T.TEXT if n > 0 else T.TEXT_MUTED)


# --- Refresh ------------------------------------------------------------------

static func morale_key(m: float) -> String:
	if m >= 70.0: return "MORALE_HIGH"
	if m >= 45.0: return "MORALE_STEADY"
	if m >= 30.0: return "MORALE_SHAKY"
	if m >= 10.0: return "MORALE_LOW"
	return "MORALE_BREAKING"


static func morale_color(m: float) -> Color:
	if m >= 45.0: return T.OK
	if m >= 30.0: return T.ACCENT
	return T.DANGER


func refresh(s: Dictionary) -> void:
	var left := int(s.get("clearing_queued", 0))
	var dig := int(s.get("trench_queued", 0))
	if left != _clearing_left or dig != _trench_left:
		_clearing_left = left
		_trench_left = dig
		_refresh_workers()
	_stats.survivors.text = Settings.fmt_int(int(s.get("survivors", 0)))
	_stats.beds.text = Settings.fmt_int(int(s.get("survivors_max_housing", 0)))
	var idle: int = s.get("idle", 0)
	_stats.idle.text = Settings.fmt_int(idle)
	_stats.idle.add_theme_color_override(&"font_color", T.ACCENT if idle > 0 else T.TEXT)
	var housed: bool = int(s.get("survivors_max_housing", 0)) >= int(s.get("survivors", 0))
	_stats.beds.add_theme_color_override(&"font_color", T.TEXT if housed else T.DANGER)
	_refresh_housing(s)
	_refresh_beds(s)

	var m: float = s.get("morale", 0.0)
	var col := morale_color(m)
	_morale.value.text = Settings.fmt_int(roundi(m))
	_morale.word.text = tr(morale_key(m))
	_morale.word.add_theme_color_override(&"font_color", col)
	_morale.icon.modulate = col
	_morale.bar.value = m
	_morale.bar.theme_type_variation = "BarOk" if m >= 45.0 else ("BarAccent" if m >= 30.0 else "BarDanger")
	_morale.slow.visible = m < 30.0
	_refresh_reasons(s.get("morale_reasons", []))

	# Priority from the core wins (it may clamp or add categories).
	var core_prio = s.get("job_priority", null)
	if core_prio != null and not core_prio.is_empty():
		var arr: Array = Array(core_prio)
		if arr != _priority:
			_priority = arr
			_build_priority_rows()

	_refresh_roster()


## Beds per source (step 3c): get_state.housing = {post, tents, barracks}, beds per part. Hidden on
## a core without it.
func _refresh_housing(s: Dictionary) -> void:
	var hs = s.get("housing", null)
	_housing_box.visible = hs is Dictionary
	if not _housing_box.visible:
		return
	var bunker := int(s.get("hq", {}).get("stage", 0)) == 2
	var post: Dictionary = _housing.post
	post.icon.texture = UIKit.icon_texture("bunker" if bunker else "flag")
	post.name.text = tr("BASE_BEDS_BUNKER" if bunker else "BASE_BEDS_POST")
	post.count.text = ""
	post.beds.text = tr("BASE_BEDS_N").format({"n": Settings.fmt_int(int(hs.get("post", 0)))})
	for k in ["tent", "barracks"]:
		var h: Dictionary = _housing[k]
		var beds := int(hs.get(k + "s" if k == "tent" else k, 0))
		var n: int = beds / maxi(1, int(Catalog.HOUSING[k]))
		if k == "tent" and hs.has("tent_count"):
			n = int(hs.tent_count)  # building levels: large tents / prefab huts hold more
		h.name.text = tr(h.key)
		h.count.text = "×" + Settings.fmt_int(n)
		h.beds.text = tr("BASE_BEDS_N").format({"n": Settings.fmt_int(beds)})
		var col := T.TEXT if n > 0 else T.TEXT_MUTED
		h.name.add_theme_color_override(&"font_color", col)
		h.beds.add_theme_color_override(&"font_color", col)


## Step 3d: beds are shared by survivors and soldiers. Hidden on a core without soldiers.
func _refresh_beds(s: Dictionary) -> void:
	var has := s.has("soldiers")
	_beds.box.visible = has
	(_stats.soldiers.get_meta("col") as Control).visible = has
	if not has:
		return
	var n := int(s.get("survivors", 0))
	var so := int(s.get("soldiers", 0))
	var beds := int(s.get("survivors_max_housing", 0))
	_stats.soldiers.text = Settings.fmt_int(so)
	_stats.beds.add_theme_color_override(&"font_color", T.TEXT if n + so <= beds else T.DANGER)
	var bar: BedBar = _beds.bar
	if bar.survivors != n or bar.soldiers != so or bar.beds != beds:
		bar.survivors = n
		bar.soldiers = so
		bar.beds = beds
		bar.queue_redraw()
	_beds.used.text = tr("BASE_BEDS_USED").format({"n": Settings.fmt_int(n + so), "cap": Settings.fmt_int(beds)})
	_beds.used.add_theme_color_override(&"font_color", T.DANGER if n + so > beds else T.TEXT)
	_beds.legend.survivors.text = tr("BASE_BEDS_LEG_SURVIVORS").format({"n": Settings.fmt_int(n)})
	_beds.legend.soldiers.text = tr("BASE_BEDS_LEG_SOLDIERS").format({"n": Settings.fmt_int(so)})
	_beds.legend.free.text = tr("BASE_BEDS_LEG_FREE").format({"n": Settings.fmt_int(maxi(0, beds - n - so))})


func _refresh_reasons(reasons: Array) -> void:
	# Rebuild only when the set of keys changes; update amounts in place.
	var keys := []
	for r in reasons:
		keys.append(str(r.get("key", "")))
	if _reasons.get_meta("keys", []) != keys:
		for c in _reasons.get_children():
			c.queue_free()
		for r in reasons:
			var row := UIKit.hbox(8)
			var dot := RateArrow.new()
			dot.custom_minimum_size = Vector2(8, 8)
			row.add_child(dot)
			var name := UIKit.value_label("HudLabel")
			name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			name.clip_text = true
			row.add_child(name)
			var amt := UIKit.value_label("HudStrong")
			amt.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
			row.add_child(amt)
			_reasons.add_child(row)
		_reasons.set_meta("keys", keys)
		if reasons.is_empty():
			var none := UIKit.label("BASE_MORALE_NONE", "BodyMuted")
			_reasons.add_child(none)
	for i in reasons.size():
		var row: HBoxContainer = _reasons.get_child(i)
		var r: Dictionary = reasons[i]
		var a := float(r.get("amount", 0.0))
		(row.get_child(0) as Control).set("rate", a)
		var key := str(r.get("key", ""))
		(row.get_child(1) as Label).text = tr(key)  # unknown keys from the core show as-is
		var amt: Label = row.get_child(2)
		amt.text = ("+" if a > 0 else ("−" if a < 0 else "")) + Settings.fmt_int(absi(roundi(a)))
		amt.add_theme_color_override(&"font_color", RateArrow.color_for(a))


func _refresh_roster() -> void:
	var list: Array = world.call("get_survivors") if world and world.has_method("get_survivors") else []
	_workers.clear()
	var sig := ""
	for sv in list:
		var kind := str(sv.get("job_kind", ""))
		var cat := str(sv.get("category", "repair" if kind == "repair" else _job_category(kind)))
		if kind != "":
			_workers[cat] = int(_workers.get(cat, 0)) + 1
		sig += "%s|%s|%s|%s|%s|%d;" % [sv.get("id", 0), sv.get("name", ""), kind, sv.get("job_cell", Vector2i(-1, -1)),
				sv.get("skill", 0), roundi(float(sv.get("skill_progress", 0.0)) * 20.0)]
	sig += TranslationServer.get_locale()
	_refresh_workers()
	_people_count.text = Settings.fmt_int(list.size())
	_empty.visible = list.is_empty()
	_scroll.visible = not list.is_empty()
	if sig == _roster_sig:
		return
	_roster_sig = sig
	var owner := get_viewport().gui_get_focus_owner() if is_inside_tree() else null
	var had_focus := owner != null and _people.is_ancestor_of(owner)
	for c in _people.get_children():
		_people.remove_child(c)
		c.queue_free()
	for sv in list:
		_people.add_child(_person_row(sv))
	if had_focus and _people.get_child_count() > 0:
		(_people.get_child(0) as Control).grab_focus()


func _job_category(kind: String) -> String:
	match kind:
		"field", "farmhouse": return "food"
		"hand_pump", "water_pump": return "water"
		"mg_nest": return "defence"
		"research_tent", "command_post": return "research"
	return kind


func _person_row(sv: Dictionary) -> Button:
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_ALL
	b.custom_minimum_size = Vector2(0, 64)
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	var name := str(sv.get("name", "?"))
	var kind := str(sv.get("job_kind", ""))
	var cell: Vector2i = sv.get("job_cell", Vector2i(-1, -1))
	var job := tr(Catalog.JOB_TITLES.get(kind, "JOB_IDLE")) if kind != "" else tr("JOB_IDLE")
	var h := UIKit.hbox(12)
	var frame := PanelContainer.new()
	var fsb := StyleBoxFlat.new()
	fsb.bg_color = T.BG
	fsb.border_color = T.LINE
	fsb.set_border_width_all(1)
	fsb.set_content_margin_all(1)
	fsb.corner_radius_top_left = 4
	fsb.corner_radius_bottom_right = 4
	fsb.corner_detail = 1
	frame.add_theme_stylebox_override(&"panel", fsb)
	frame.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var p: Control = Portrait.new()
	p.custom_minimum_size = Vector2(54, 54)
	p.seed_value = int(sv.get("portrait", 0))
	frame.add_child(p)
	h.add_child(frame)
	var tv := UIKit.vbox(1)
	tv.alignment = BoxContainer.ALIGNMENT_CENTER
	tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var nl := UIKit.value_label("HudTitle")
	nl.text = name
	nl.clip_text = true
	tv.add_child(nl)
	var jl := UIKit.value_label("HudLabel", T.TEXT_MUTED if kind != "" else T.ACCENT)
	jl.text = tr("JOB_AT").format({"job": job, "x": cell.x, "y": cell.y}) if cell.x >= 0 else job
	jl.clip_text = true
	jl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	jl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	# Researcher skill (step 3b): a badge next to the job for researchers, and for anyone
	# who already has a skill (an arriving specialist).
	var skill: int = sv.get("skill", 0)
	var researching := kind in ["research_tent", "command_post"]
	if sv.has("skill") and (researching or skill > 0):
		var jrow := UIKit.hbox(8)
		jrow.add_child(jl)
		jrow.add_child(_skill_badge(skill, float(sv.get("skill_progress", 0.0)), researching))
		tv.add_child(jrow)
	else:
		tv.add_child(jl)
	h.add_child(tv)
	if kind != "":
		h.add_child(UIKit.icon(Catalog.JOB_CATEGORIES.get(_job_category(kind), ["", "people"])[1] if kind != "repair" else "repair", 20))
	var m := UIKit.margin(h, 4, 4, 8, 4)
	m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	b.add_child(m)
	if cell.x >= 0:
		b.tooltip_text = tr("BASE_SHOW_JOB").format({"name": name})
		b.pressed.connect(func() -> void: focus_cell.emit(cell))
	return b


## "Specialist" chip with three level pips; the next pip fills with progress while researching.
func _skill_badge(skill: int, progress: float, researching: bool) -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	var col: Color = [T.TEXT_MUTED, T.INFO, T.ACCENT][clampi(skill, 0, 2)]
	sb.bg_color = Color(col, 0.12)
	sb.border_color = Color(col, 0.6)
	sb.set_border_width_all(1)
	sb.content_margin_left = 6
	sb.content_margin_right = 6
	sb.content_margin_top = 1
	sb.content_margin_bottom = 1
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	p.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	var key: String = Catalog.SKILLS[clampi(skill, 0, 2)]
	var tip := tr("SKILL_TOOLTIP_%d" % clampi(skill, 0, 2))
	if skill < 2 and researching:
		tip += " " + tr("SKILL_PROGRESS").format({"p": roundi(progress * 100.0)})
	p.tooltip_text = tip
	var h := UIKit.hbox(5)
	for i in 3:
		var pip := ColorRect.new()
		pip.custom_minimum_size = Vector2(4, 9)
		pip.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		pip.mouse_filter = Control.MOUSE_FILTER_IGNORE
		var filled := i <= skill
		pip.color = col if filled else Color(T.TEXT_MUTED, 0.3)
		if i == skill + 1 and researching and progress > 0.5:
			pip.color = Color(col, 0.55)
		h.add_child(pip)
	var l := UIKit.value_label("HudCaption", col if skill > 0 else T.TEXT)
	l.text = tr(key)
	h.add_child(l)
	p.add_child(h)
	return p


func _notification(what: int) -> void:
	if what == NOTIFICATION_TRANSLATION_CHANGED and is_node_ready():
		_build_priority_rows()
		_reasons.set_meta("keys", [])
		_roster_sig = ""
