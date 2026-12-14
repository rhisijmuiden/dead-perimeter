extends Control
## In-game HUD. Built in code from the theme's type variations so every element stays
## on the brand tokens. Polls DPWorld.get_state() ~10x per second and reacts to the
## world's signals with alerts. Layout follows docs/mockup: top bar, alerts on the left,
## noise/horde panel top right, selection bottom left, build bar bottom centre,
## speed bottom right. The middle of the screen stays clear.

signal pause_requested
signal speed_requested(scale: float)

const T := preload("res://ui/tokens.gd")
const NoiseMeter := preload("res://ui/noise_meter.gd")
const AlertFeed := preload("res://ui/alert_feed.gd")
const RateArrow := preload("res://ui/rate_arrow.gd")
const BasePanel := preload("res://ui/base_panel.gd")
const PowerPanel := preload("res://ui/power_panel.gd")
const ResearchPanel := preload("res://ui/research_panel.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

## Power draw of consumer kinds, for the tile caption (contract values).
const POWER_USE := {"water_pump": 3, "barracks": 2}
const LOW_FUEL := 60.0
const LOW_AMMO := 400
const TILE_W := 124
const TILE_SLOTS := 5

var world: Node
var build: Node     # build_controller.gd
var rig: Node3D     # camera_rig.gd
var state := {}
var tonight_horde := 0

var _res := {}       # name -> {icon, value, small}
var _clock := {}
var _noise := {}
var _horde := {}
var _tiles := {}     # tool -> {button, cost, art}
var _tabs: Array[Button] = []
var _tile_row: HBoxContainer
var _base_btn: Button
var _base: PanelContainer
var _power: PanelContainer
var _sel := {}
var _speed_seg: HBoxContainer
var _lang_seg: HBoxContainer
var _alerts: VBoxContainer
var _tip: PanelContainer
var _tip_labels := {}
var _toast: PanelContainer
var _toast_label: Label
var _toast_tween: Tween
var _hint_label: Label
var _overlay_btn: Button
var _build_plate: PanelContainer
var _repair_btn: Button
var _repair_label: Label
var _upgrade_label: Label
var _poll := Timer.new()
var _poll_n := 0
# Step 3b.
var _research: PanelContainer
var _points := {}           # top-bar research cell
var _ptoast: PanelContainer # "+25 RP +25 CP" under the research cell at dawn
var _ptoast_lines: VBoxContainer
var _ptoast_tween: Tween
var _tree := []             # cached get_research_tree()
var _locked := {}           # kind -> research node id that unlocks it
var _tier_row: VBoxContainer
var _tier_chips: Array[Button] = []
var _tier_detail: Label
var _tier_hover := 0
# Step 3c.
var _supply := {}           # helicopter chip in the clock block
var _supply_alert: Control  # live "Lands in N s" alert, counted down from supply.eta_s
var _supply_alert_s := -1
var _loop_sig := ""         # whole-wall preview cache key
var _loop := {}             # {cells: Array[Vector2i], n, cost, full}


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_build_top_bar()
	_build_noise_panel()
	_build_alerts()
	_build_selection_panel()
	_build_build_bar()
	_build_speed()
	_build_power_panel()
	_build_base_panel()
	_build_research_panel()
	_build_cursor_tip()
	_build_toast()
	_build_points_toast()
	_poll.wait_time = 0.1
	_poll.timeout.connect(_on_poll)
	add_child(_poll)
	Settings.locale_changed.connect(func(_l: String) -> void: _on_locale_changed())


func setup(p_world: Node, p_build: Node, p_rig: Node3D) -> void:
	world = p_world
	build = p_build
	rig = p_rig
	for sig in ["day_started", "night_started", "wall_breached", "structure_destroyed", "out_of_ammo", "out_of_fuel",
			"survivor_arrived", "survivor_left", "survivor_died", "shortage",
			"research_started", "research_completed", "points_earned", "researcher_promoted",
			"hq_completed", "supply_inbound", "supply_delivered"]:
		if world.has_signal(sig):
			world.connect(sig, Callable(self, "_on_" + sig))
	build.tool_changed.connect(_on_tool_changed)
	build.preview_changed.connect(_on_preview_changed)
	build.selection_changed.connect(_on_selection_changed)
	build.action_result.connect(_on_action_result)
	build.category_changed.connect(_on_category_changed)
	build.tier_changed.connect(func(_t: int) -> void: _refresh_tier_row())
	_base.world = world
	_research.world = world
	_power.world = world
	_power.rig = rig
	_on_category_changed(build.category)
	_poll.start()
	_on_poll()


func reset() -> void:
	tonight_horde = 0
	# new_game() turns auto repair back on in the core.
	_repair_btn.set_pressed_no_signal(true)
	_alerts.clear_all()
	_base.reset()
	_power.reset()
	build.wall_tier = -1
	_tree = []
	close_research_panel()


# =============================================================================
# Top bar
# =============================================================================

func _build_top_bar() -> void:
	var bar := UIKit.plate("TopBar")
	bar.set_anchors_preset(Control.PRESET_TOP_WIDE)
	bar.custom_minimum_size = Vector2(0, 64)
	add_child(bar)
	var row := UIKit.hbox(0)
	bar.add_child(row)

	var mark := CenterContainer.new()
	mark.custom_minimum_size = Vector2(64, 64)
	mark.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var emblem := TextureRect.new()
	emblem.texture = load("res://ui/emblem.svg")
	emblem.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	emblem.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	emblem.custom_minimum_size = Vector2(36, 36)
	mark.add_child(emblem)
	row.add_child(mark)
	row.add_child(VSeparator.new())

	# Mockup order: food, water, power, materials, ammo, fuel, survivors, morale.
	# Walkers and kills live in the horde panel (top right).
	_res.food = _res_cell(row, "food", "RES_FOOD", true)
	_res.water = _res_cell(row, "water", "RES_WATER", true)
	_res.power = _res_cell(row, "power", "RES_POWER")
	_res.materials = _res_cell(row, "materials", "RES_MATERIALS")
	_res.ammo = _res_cell(row, "ammo", "RES_AMMO")
	_res.fuel = _res_cell(row, "fuel", "RES_FUEL")
	_res.survivors = _res_cell(row, "people", "RES_SURVIVORS")
	_res.morale = _res_cell(row, "morale", "RES_MORALE")
	_build_points_cell(row)
	for k in ["survivors", "morale"]:
		var wrap: Control = _res[k].wrap
		wrap.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		wrap.gui_input.connect(func(e: InputEvent) -> void:
			if e is InputEventMouseButton and e.pressed and e.button_index == MOUSE_BUTTON_LEFT:
				toggle_base_panel())

	row.add_child(UIKit.spacer())
	row.add_child(VSeparator.new())
	_build_clock(row)
	row.add_child(VSeparator.new())
	_build_noise_cell(row)
	row.add_child(VSeparator.new())

	var tail := UIKit.hbox(10)
	_lang_seg = UIKit.segmented([["en", "EN"], ["nl", "NL"]], Settings.locale,
			func(v: String) -> void: Settings.set_locale(v), false)
	# EN/NL labels must not be translated, which also switches off tooltip translation:
	# set the tooltip text ourselves (and again in _on_locale_changed).
	_lang_seg.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	for b in _lang_seg.get_children():
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	_set_lang_tooltips()
	_lang_seg.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	tail.add_child(_lang_seg)
	var menu := UIKit.button("", "ButtonIcon", "menu")
	menu.tooltip_text = "HUD_MENU_TOOLTIP"
	menu.focus_mode = Control.FOCUS_NONE
	menu.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	menu.pressed.connect(func() -> void: pause_requested.emit())
	tail.add_child(menu)
	row.add_child(UIKit.margin(tail, 16, 0, 16, 0))


func _res_cell(row: HBoxContainer, icon_name: String, caption_key: String, with_rate := false) -> Dictionary:
	var cell := UIKit.hbox(10)
	var ic := UIKit.icon(icon_name, 22)
	cell.add_child(ic)
	var col := UIKit.vbox(3)
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	col.add_child(UIKit.label(caption_key, "HudCaption"))
	var vrow := UIKit.hbox(1)
	var val := UIKit.value_label("HudValue")
	var small := UIKit.value_label("HudValueSmall")
	small.size_flags_vertical = Control.SIZE_SHRINK_END
	vrow.add_child(val)
	var arrow: Control = null
	if with_rate:
		arrow = RateArrow.new()
		arrow.size_flags_vertical = Control.SIZE_SHRINK_END
		vrow.add_child(UIKit.margin(arrow, 5, 0, 1, 6))
	vrow.add_child(small)
	col.add_child(vrow)
	cell.add_child(col)
	# 9 px side padding (was 12): with the supply chip and Dutch labels the bar must still fit 1920 px.
	var m := UIKit.margin(cell, 9, 0, 9, 0)
	m.custom_minimum_size = Vector2(92, 0)
	m.mouse_filter = Control.MOUSE_FILTER_PASS
	row.add_child(m)
	var sep := VSeparator.new()
	row.add_child(sep)
	return {"icon": ic, "value": val, "small": small, "arrow": arrow, "wrap": m, "sep": sep}


## Research cell (step 3b): RP and CP side by side, and the button that opens the research
## panel (T). RP leads in Sodium because it is what the player spends here.
func _build_points_cell(row: HBoxContainer) -> void:
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_NONE
	b.toggle_mode = true
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	b.toggled.connect(func(_on: bool) -> void: toggle_research_panel())
	var cell := UIKit.hbox(10)
	cell.add_child(UIKit.icon("research", 22, T.ACCENT))
	var col := UIKit.vbox(3)
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	var cap := UIKit.hbox(6)
	var cap_l := UIKit.label("RES_RESEARCH", "HudCaption")
	cap_l.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_ALWAYS  # the button itself does not translate
	cap.add_child(cap_l)
	col.add_child(cap)
	var vrow := UIKit.hbox(1)
	var rp := UIKit.value_label("HudValue")
	var rp_u := UIKit.value_label("HudValueSmall", T.ACCENT)
	rp_u.size_flags_vertical = Control.SIZE_SHRINK_END
	var cp := UIKit.value_label("HudValue")
	var cp_u := UIKit.value_label("HudValueSmall", T.TEXT_MUTED)
	cp_u.size_flags_vertical = Control.SIZE_SHRINK_END
	vrow.add_child(rp)
	vrow.add_child(UIKit.margin(rp_u, 2, 0, 0, 3))
	vrow.add_child(UIKit.margin(UIKit.icon("command", 14, T.TEXT_MUTED), 10, 0, 2, 0))
	vrow.add_child(cp)
	vrow.add_child(UIKit.margin(cp_u, 2, 0, 0, 3))
	col.add_child(vrow)
	cell.add_child(col)
	var m := UIKit.margin(cell, 9, 0, 9, 0)
	m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	b.add_child(m)
	b.custom_minimum_size = Vector2(0, 64)
	row.add_child(b)
	var sep := VSeparator.new()
	row.add_child(sep)
	_points = {"button": b, "cell": m, "rp": rp, "rp_u": rp_u, "cp": cp, "cp_u": cp_u, "sep": sep}
	rp_u.text = tr("UNIT_RP")
	cp_u.text = tr("UNIT_CP")


func _build_clock(row: HBoxContainer) -> void:
	var cell := UIKit.hbox(14)
	var ic := UIKit.icon("sun", 26, T.ACCENT)
	cell.add_child(ic)
	var col := UIKit.vbox(3)
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	var top := UIKit.hbox(12)
	var phase := UIKit.value_label("Display")
	phase.add_theme_font_size_override(&"font_size", T.SIZE_XL)
	var time := UIKit.value_label("HudValueLarge", T.TEXT_MUTED)
	time.add_theme_font_size_override(&"font_size", 26)
	top.add_child(phase)
	top.add_child(time)
	top.add_child(UIKit.spacer())
	top.add_child(_build_supply_chip())
	col.add_child(top)
	var bottom := UIKit.hbox(8)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarInfo"
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(110, 4)
	bar.max_value = 1.0
	bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	bottom.add_child(bar)
	var until := UIKit.value_label("HudCaption")
	bottom.add_child(until)
	col.add_child(bottom)
	cell.add_child(col)
	# The stencil display face has tall caps: push the block down so "Night 1" clears the edge.
	row.add_child(UIKit.margin(cell, 18, 8, 18, 4))
	_clock = {"icon": ic, "phase": phase, "time": time, "bar": bar, "until": until}


## Next supply flight (step 3c): a small chip in the clock block, helicopter + time. It shares
## the clock's top line (which has room beside "Day 1 08:10") instead of taking its own top-bar
## cell, so the bar still fits 1920 px in Dutch. Sodium while the helicopter is inbound.
func _build_supply_chip() -> Control:
	var chip := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(T.BG, 0.5)
	sb.border_color = T.LINE
	sb.set_border_width_all(1)
	sb.content_margin_left = 6
	sb.content_margin_right = 7
	sb.content_margin_top = 1
	sb.content_margin_bottom = 1
	chip.add_theme_stylebox_override(&"panel", sb)
	chip.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	chip.mouse_filter = Control.MOUSE_FILTER_STOP
	chip.visible = false
	var h := UIKit.hbox(5)
	var ic := UIKit.icon("helicopter", 16, T.TEXT_MUTED)
	h.add_child(ic)
	var val := UIKit.value_label("HudStrong")
	h.add_child(val)
	chip.add_child(h)
	_supply = {"chip": chip, "sb": sb, "icon": ic, "value": val}
	return chip


func _refresh_supply(s: Dictionary) -> void:
	var sup = s.get("supply", null)
	_refresh_supply_alert(sup)
	var chip: Control = _supply.chip
	chip.visible = sup is Dictionary
	if not chip.visible:
		return
	var inbound := bool(sup.get("inbound", false))
	var col := T.ACCENT if inbound else T.TEXT_MUTED
	var sb: StyleBoxFlat = _supply.sb
	sb.border_color = T.ACCENT if inbound else T.LINE
	sb.bg_color = Color(T.ACCENT, 0.16) if inbound else Color(T.BG, 0.5)
	_supply.icon.modulate = col
	# supply.phase (3c, DevPiet): "idle" / "inbound" / "landed" / "outbound". Landed or outbound
	# means the goods are in. Fallback for an older core: a long eta while inbound means delivered.
	var phase := str(sup.get("phase", ""))
	var delivered := (phase == "landed" or phase == "outbound") if phase != "" \
			else (inbound and float(sup.get("eta_hours", 0.0)) > 0.75)
	var val: Label = _supply.value
	if delivered:
		val.text = tr("HUD_SUPPLY_DELIVERED")
	else:
		val.text = tr("HUD_SUPPLY_INBOUND") if inbound else str(sup.get("next", "10:00"))
	val.add_theme_color_override(&"font_color", T.ACCENT if inbound else T.TEXT)
	var mins := maxi(0, roundi(float(sup.get("eta_hours", 0.0)) * 60.0))
	var food := float(s.get("survivors", 0)) * 1.5
	var where := tr("TIP_SUPPLY_HELIPAD" if int(s.get("helipads", 0)) > 0 else "TIP_SUPPLY_LZ")
	var args := {"time": str(sup.get("next", "10:00")), "h": mins / 60, "m": "%02d" % (mins % 60),
			"food": Settings.fmt_float(food, 0 if is_equal_approx(food, roundf(food)) else 1), "where": where}
	if delivered:
		chip.tooltip_text = tr("TIP_SUPPLY_DELIVERED")
	elif inbound:
		chip.tooltip_text = tr("TIP_SUPPLY_INBOUND").format(args)
	else:
		chip.tooltip_text = "\n".join([tr("TIP_SUPPLY").format(args), tr("TIP_SUPPLY_LOAD").format(args),
				tr("TIP_SUPPLY_WHERE").format(args)])


func _build_noise_cell(row: HBoxContainer) -> void:
	var col := UIKit.vbox(6)
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	col.custom_minimum_size = Vector2(230, 0)
	var head := UIKit.hbox(6)
	head.add_child(UIKit.icon("noise", 16))
	head.add_child(UIKit.label("HUD_NOISE", "HudCaption"))
	var num := UIKit.value_label("HudStrong")
	head.add_child(num)
	head.add_child(UIKit.spacer())
	var level := UIKit.value_label("HudStrong")
	head.add_child(level)
	col.add_child(head)
	var meter: Control = NoiseMeter.new()
	meter.custom_minimum_size = Vector2(0, 10)
	col.add_child(meter)
	var threat := RichTextLabel.new()
	threat.bbcode_enabled = true
	threat.fit_content = true
	threat.scroll_active = false
	threat.autowrap_mode = TextServer.AUTOWRAP_OFF
	threat.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	threat.mouse_filter = Control.MOUSE_FILTER_IGNORE
	threat.add_theme_font_override(&"normal_font", get_theme_font(&"font", "HudCaption"))
	threat.add_theme_font_override(&"bold_font", get_theme_font(&"font", "HudStrong"))
	threat.add_theme_font_size_override(&"normal_font_size", 13)
	threat.add_theme_font_size_override(&"bold_font_size", 13)
	threat.add_theme_color_override(&"default_color", T.TEXT_MUTED)
	col.add_child(threat)
	var wrap := UIKit.margin(col, 16, 0, 16, 0)
	wrap.tooltip_text = "HUD_NOISE_TOOLTIP"
	wrap.mouse_filter = Control.MOUSE_FILTER_PASS
	row.add_child(wrap)
	_noise = {"num": num, "level": level, "meter": meter, "threat": threat}


# =============================================================================
# Noise / horde panel (top right)
# =============================================================================

func _build_noise_panel() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_TOP_RIGHT)
	p.offset_left = -24 - 312
	p.offset_right = -24
	p.offset_top = 80
	p.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	add_child(p)
	var v := UIKit.vbox(8)
	p.add_child(UIKit.margin(v, 6, 4, 6, 4))

	var head := UIKit.hbox(6)
	var title := UIKit.value_label("HudCaption")
	head.add_child(title)
	head.add_child(UIKit.spacer())
	var night := UIKit.value_label("HudCaption")
	head.add_child(night)
	v.add_child(head)

	var big := UIKit.hbox(10)
	# Big numerals in Barlow Condensed (tabular), not the stencil face: stencil gaps made
	# "4" read as "4." and "40" as "4.0".
	var count := UIKit.value_label("HudValueLarge")
	count.add_theme_font_size_override(&"font_size", get_theme_font_size(&"font_size", "DisplayLarge"))
	big.add_child(count)
	var unit := UIKit.vbox(0)
	unit.alignment = BoxContainer.ALIGNMENT_END
	var walkers := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	unit.add_child(walkers)
	unit.add_child(UIKit.margin(Control.new(), 0, 0, 0, 8))
	big.add_child(unit)
	v.add_child(big)

	var trend := UIKit.value_label("BodyMuted")
	trend.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	trend.custom_minimum_size = Vector2(288, 0)
	v.add_child(trend)

	v.add_child(HSeparator.new())
	v.add_child(UIKit.label("HUD_LOUDEST_SOURCES", "HudCaption"))
	var rows := UIKit.vbox(7)
	v.add_child(rows)
	var src_rows := []
	for i in 3:
		var r := UIKit.hbox(10)
		var ic := UIKit.icon("generator", 18)
		r.add_child(ic)
		var name := UIKit.value_label("HudLabel")
		name.custom_minimum_size = Vector2(118, 0)
		name.clip_text = true
		r.add_child(name)
		var bar := ProgressBar.new()
		bar.theme_type_variation = "BarAccent"
		bar.show_percentage = false
		bar.max_value = 100.0
		bar.custom_minimum_size = Vector2(0, 6)
		bar.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		r.add_child(bar)
		var amt := UIKit.value_label("HudStrong")
		amt.custom_minimum_size = Vector2(34, 0)
		amt.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		r.add_child(amt)
		rows.add_child(r)
		src_rows.append({"row": r, "icon": ic, "name": name, "bar": bar, "amt": amt})
	var empty := UIKit.label("HUD_NO_NOISE", "BodyMuted")
	rows.add_child(empty)
	_horde = {"title": title, "night": night, "count": count, "unit": walkers, "trend": trend, "rows": src_rows, "empty": empty}


# =============================================================================
# Alerts (left column)
# =============================================================================

func _build_alerts() -> void:
	_alerts = AlertFeed.new()
	_alerts.position = Vector2(24, 84)
	_alerts.custom_minimum_size = Vector2(440, 0)
	add_child(_alerts)


# =============================================================================
# Selection panel (bottom left)
# =============================================================================

func _build_selection_panel() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	p.offset_left = 24
	p.offset_bottom = -24
	p.offset_right = 24 + 380
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN
	p.visible = false
	add_child(p)
	var v := UIKit.vbox(12)
	p.add_child(UIKit.margin(v, 4, 4, 4, 4))

	var head := UIKit.hbox(14)
	var portrait := PanelContainer.new()
	var psb := StyleBoxFlat.new()
	psb.bg_color = T.BG
	psb.border_color = T.LINE
	psb.set_border_width_all(1)
	portrait.add_theme_stylebox_override(&"panel", psb)
	portrait.custom_minimum_size = Vector2(68, 68)
	portrait.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var art := UIKit.icon("mg_nest", 44, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	portrait.add_child(art)
	head.add_child(portrait)
	var hv := UIKit.vbox(4)
	hv.alignment = BoxContainer.ALIGNMENT_CENTER
	hv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var name := UIKit.value_label("Display")
	hv.add_child(name)
	var sub := UIKit.hbox(10)
	var grid := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	var status := UIKit.value_label("HudStrong")
	sub.add_child(grid)
	sub.add_child(status)
	hv.add_child(sub)
	head.add_child(hv)
	var close := UIKit.button("", "ButtonIcon", "close")
	close.focus_mode = Control.FOCUS_NONE
	close.tooltip_text = "HUD_DESELECT"
	close.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	close.pressed.connect(func() -> void: build.select(Vector2i(-1, -1)))
	head.add_child(close)
	v.add_child(head)

	var stat := UIKit.vbox(6)
	var srow := UIKit.hbox(6)
	srow.add_child(UIKit.label("SEL_CONDITION", "HudCaption"))
	srow.add_child(UIKit.spacer())
	var hp := UIKit.value_label("HudValueSmall", T.TEXT)
	srow.add_child(hp)
	stat.add_child(srow)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarOk"
	bar.show_percentage = false
	bar.custom_minimum_size = Vector2(0, 6)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	stat.add_child(bar)
	v.add_child(stat)

	var econ := UIKit.vbox(6)
	var jobs_row := UIKit.hbox(8)
	jobs_row.add_child(UIKit.label("SEL_WORKERS", "HudCaption"))
	var pips := UIKit.hbox(2)
	jobs_row.add_child(pips)
	jobs_row.add_child(UIKit.spacer())
	var jobs := UIKit.value_label("HudValueSmall", T.TEXT)
	jobs_row.add_child(jobs)
	econ.add_child(jobs_row)
	var prod_row := UIKit.hbox(8)
	prod_row.add_child(UIKit.label("SEL_PRODUCTION", "HudCaption"))
	prod_row.add_child(UIKit.spacer())
	var prod := UIKit.value_label("HudValueSmall", T.TEXT)
	prod_row.add_child(prod)
	econ.add_child(prod_row)
	var stored_row := UIKit.hbox(8)
	stored_row.add_child(UIKit.label("SEL_STORED", "HudCaption"))
	stored_row.add_child(UIKit.spacer())
	var stored := UIKit.value_label("HudValueSmall", T.TEXT)
	stored_row.add_child(stored)
	econ.add_child(stored_row)
	v.add_child(econ)

	# Research tent: the node it works on.
	var res_row := UIKit.hbox(8)
	res_row.add_child(UIKit.label("SEL_RESEARCH", "HudCaption"))
	res_row.add_child(UIKit.spacer())
	var res_val := UIKit.value_label("HudValueSmall", T.TEXT)
	res_val.clip_text = true
	res_val.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	res_val.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	res_val.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	res_row.add_child(res_val)
	v.add_child(res_row)

	# Beds (step 3c): command post / bunker, tents, barracks.
	var beds_row := UIKit.hbox(8)
	beds_row.add_child(UIKit.label("SEL_BEDS", "HudCaption"))
	beds_row.add_child(UIKit.spacer())
	var beds := UIKit.value_label("HudValueSmall", T.TEXT)
	beds_row.add_child(beds)
	v.add_child(beds_row)

	# Command post → HQ bunker (step 3c): the upgrade button, or the build progress.
	var hq := UIKit.vbox(8)
	var hq_prog := UIKit.vbox(4)
	var hq_prog_row := UIKit.hbox(8)
	var hq_prog_lbl := UIKit.value_label("HudLabel", T.ACCENT)
	hq_prog_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hq_prog_row.add_child(hq_prog_lbl)
	var hq_prog_pct := UIKit.value_label("HudStrong", T.ACCENT)
	hq_prog_row.add_child(hq_prog_pct)
	hq_prog.add_child(hq_prog_row)
	var hq_bar := ProgressBar.new()
	hq_bar.theme_type_variation = "BarAccent"
	hq_bar.show_percentage = false
	hq_bar.max_value = 1.0
	hq_bar.custom_minimum_size = Vector2(0, 6)
	hq_bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hq_prog.add_child(hq_bar)
	var hq_eta := UIKit.value_label("HudCaption")
	hq_eta.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hq_prog.add_child(hq_eta)
	hq.add_child(hq_prog)
	var hq_btn := UIKit.button("", "ButtonPrimary", "bunker")
	hq_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	hq_btn.focus_mode = Control.FOCUS_NONE
	hq_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
	hq_btn.pressed.connect(_on_hq_button)
	hq.add_child(hq_btn)
	var hq_note := UIKit.value_label("HudCaption")
	hq_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hq.add_child(hq_note)
	v.add_child(hq)

	# Wall tier and upgrade (step 3b).
	var wall := UIKit.vbox(8)
	var trow := UIKit.hbox(8)
	trow.add_child(UIKit.label("SEL_TIER", "HudCaption"))
	trow.add_child(UIKit.spacer())
	var tier_sw := ColorRect.new()
	tier_sw.custom_minimum_size = Vector2(10, 10)
	tier_sw.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	tier_sw.mouse_filter = Control.MOUSE_FILTER_IGNORE
	trow.add_child(tier_sw)
	var tier_val := UIKit.value_label("HudValueSmall", T.TEXT)
	trow.add_child(tier_val)
	wall.add_child(trow)
	var up_box := UIKit.vbox(4)
	var up_lbl := UIKit.value_label("HudLabel", T.ACCENT)
	up_box.add_child(up_lbl)
	var up_bar := ProgressBar.new()
	up_bar.theme_type_variation = "BarAccent"
	up_bar.show_percentage = false
	up_bar.max_value = 1.0
	up_bar.custom_minimum_size = Vector2(0, 4)
	up_bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	up_box.add_child(up_bar)
	wall.add_child(up_box)
	var up_btn := UIKit.button("", "ButtonPrimary", "upgrade")
	up_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	up_btn.focus_mode = Control.FOCUS_NONE
	up_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
	up_btn.pressed.connect(_on_upgrade_section)
	up_btn.mouse_entered.connect(func() -> void: _highlight_section(true))
	up_btn.mouse_exited.connect(func() -> void: _highlight_section(false))
	wall.add_child(up_btn)
	var up_note := UIKit.value_label("HudCaption")
	up_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	wall.add_child(up_note)
	# Whole wall (step 3c): every connected wall cell below the target tier, 10 % cheaper.
	# Content is laid out inside the button (icon, label, "−10%" tag on the right) so a long Dutch
	# label can never run under the tag.
	var loop_btn := Button.new()
	loop_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	loop_btn.focus_mode = Control.FOCUS_NONE
	loop_btn.pressed.connect(_on_upgrade_loop)
	loop_btn.mouse_entered.connect(func() -> void: _highlight_loop(true))
	loop_btn.mouse_exited.connect(func() -> void: _highlight_loop(false))
	var loop_row := UIKit.hbox(8)
	var loop_icon := UIKit.icon("upgrade", 16, T.TEXT)
	loop_row.add_child(loop_icon)
	var loop_lbl := UIKit.value_label("HudStrong")
	loop_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	loop_lbl.clip_text = true
	loop_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	loop_row.add_child(loop_lbl)
	var loop_m := UIKit.margin(loop_row, 12, 0, 8, 0)
	loop_m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	loop_btn.add_child(loop_m)
	loop_btn.custom_minimum_size = Vector2(0, 38)
	# "−10%" tag: the reason to pick it over a section.
	var loop_tag := PanelContainer.new()
	var tsb := StyleBoxFlat.new()
	tsb.bg_color = Color(T.ACCENT, 0.16)
	tsb.border_color = Color(T.ACCENT, 0.7)
	tsb.set_border_width_all(1)
	tsb.content_margin_left = 5
	tsb.content_margin_right = 5
	tsb.content_margin_top = 0
	tsb.content_margin_bottom = 0
	loop_tag.add_theme_stylebox_override(&"panel", tsb)
	loop_tag.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var loop_tag_l := UIKit.value_label("HudCaption", T.ACCENT)
	loop_tag.add_child(loop_tag_l)
	loop_tag.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	loop_row.add_child(loop_tag)
	loop_btn.set_meta("label", loop_lbl)
	loop_btn.set_meta("content", loop_m)
	wall.add_child(loop_btn)
	var loop_note := UIKit.value_label("HudCaption")
	loop_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	wall.add_child(loop_note)
	v.add_child(wall)

	var note := UIKit.value_label("BodyMuted")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	v.add_child(note)

	var auto := CheckButton.new()
	auto.text = "SEL_GATE_AUTO"
	auto.button_pressed = true
	auto.focus_mode = Control.FOCUS_NONE
	auto.toggled.connect(func(on: bool) -> void: world.call("set_gate_auto", on))
	v.add_child(auto)

	var actions := UIKit.hbox(8)
	var gate_btn := UIKit.button("", "ButtonPrimary", "gate")
	gate_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	gate_btn.focus_mode = Control.FOCUS_NONE
	gate_btn.pressed.connect(_on_gate_button)
	actions.add_child(gate_btn)
	var rot_btn := UIKit.button("", "ButtonPrimary", "rotate")
	rot_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	rot_btn.focus_mode = Control.FOCUS_NONE
	rot_btn.tooltip_text = "SEL_ROTATE_TOOLTIP"
	rot_btn.pressed.connect(func() -> void: build.rotate_selected(1))
	actions.add_child(rot_btn)
	var demo := UIKit.button("", "", "demolish")
	demo.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	demo.focus_mode = Control.FOCUS_NONE
	demo.pressed.connect(_on_demolish_selected)
	actions.add_child(demo)
	v.add_child(actions)
	_sel = {"panel": p, "art": art, "name": name, "grid": grid, "status": status, "hp": hp, "bar": bar,
			"note": note, "auto": auto, "jobs_row": jobs_row, "jobs": jobs, "pips": pips,
				"prod_row": prod_row, "prod": prod, "stored_row": stored_row, "stored": stored, "gate": gate_btn, "rotate": rot_btn, "demolish": demo, "cell": Vector2i(-1, -1), "info": {},
			"res_row": res_row, "res_val": res_val, "wall": wall, "tier_sw": tier_sw, "tier_val": tier_val,
			"up_box": up_box, "up_lbl": up_lbl, "up_bar": up_bar, "up_btn": up_btn, "up_note": up_note,
			"section": [], "section_sig": "",
			"loop_btn": loop_btn, "loop_tag": loop_tag, "loop_tag_l": loop_tag_l, "loop_note": loop_note,
			"beds_row": beds_row, "beds": beds,
			"hq": hq, "hq_prog": hq_prog, "hq_prog_lbl": hq_prog_lbl, "hq_prog_pct": hq_prog_pct, "hq_bar": hq_bar,
			"hq_eta": hq_eta, "hq_btn": hq_btn, "hq_note": hq_note}


# =============================================================================
# Build bar (bottom centre)
# =============================================================================

func _build_build_bar() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	p.grow_horizontal = Control.GROW_DIRECTION_BOTH
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN
	p.offset_bottom = -24
	add_child(p)
	_build_plate = p
	var v := UIKit.vbox(10)
	p.add_child(v)

	var head := UIKit.hbox(12)
	head.add_child(UIKit.label("HUD_BUILD", "HudStrong"))
	head.add_child(UIKit.spacer())
	# The hint gets its own full-width line below the head (it used to be squeezed between the
	# buttons and got cut off, especially in Dutch). Wraps to a second line when needed.
	_hint_label = UIKit.value_label("BodyMuted")
	_hint_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_hint_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_overlay_btn = UIKit.button("HUD_POWER_GRID", "ButtonSeg", "pole")
	_overlay_btn.toggle_mode = true
	_overlay_btn.focus_mode = Control.FOCUS_NONE
	_overlay_btn.tooltip_text = "HUD_POWER_GRID_TOOLTIP"
	_overlay_btn.toggled.connect(func(on: bool) -> void: build.power_overlay = on)
	head.add_child(_overlay_btn)
	head.add_child(UIKit.key_chip("P"))
	_repair_label = UIKit.value_label("HudCaption", T.ACCENT)
	_repair_label.visible = false
	head.add_child(_repair_label)
	_upgrade_label = UIKit.value_label("HudCaption", T.ACCENT)
	_upgrade_label.visible = false
	head.add_child(_upgrade_label)
	_repair_btn = UIKit.button("HUD_AUTO_REPAIR", "ButtonSeg", "walls")
	_repair_btn.toggle_mode = true
	_repair_btn.button_pressed = true # core default: on
	_repair_btn.focus_mode = Control.FOCUS_NONE
	_repair_btn.tooltip_text = "HUD_AUTO_REPAIR_TOOLTIP"
	_repair_btn.toggled.connect(func(on: bool) -> void: world.call("set_auto_repair", on))
	head.add_child(_repair_btn)
	_base_btn = UIKit.button("BASE_TITLE", "ButtonSeg", "people")
	_base_btn.toggle_mode = true
	_base_btn.focus_mode = Control.FOCUS_NONE
	_base_btn.tooltip_text = "BASE_OPEN_TOOLTIP"
	_base_btn.toggled.connect(func(_on: bool) -> void: toggle_base_panel())
	head.add_child(_base_btn)
	head.add_child(UIKit.key_chip("B"))
	v.add_child(head)
	v.add_child(_hint_label)
	_build_tier_row(v)

	# Category tabs (Tab / Shift+Tab cycle), mockup style: flat with a Sodium underline.
	var tabs := UIKit.hbox(2)
	var group := ButtonGroup.new()
	for i in Catalog.CATEGORIES.size():
		var cat: Array = Catalog.CATEGORIES[i]
		var t := UIKit.button(cat[1], "ButtonTab", cat[2])
		t.toggle_mode = true
		t.button_group = group
		t.focus_mode = Control.FOCUS_NONE
		t.tooltip_text = "HUD_CATEGORY_TOOLTIP"
		t.pressed.connect(func() -> void: build.set_category(i))
		tabs.add_child(t)
		_tabs.append(t)
	tabs.add_child(UIKit.spacer())
	tabs.add_child(UIKit.key_chip("Tab"))
	v.add_child(tabs)

	_tile_row = UIKit.hbox(8)
	# Fixed width (5 slots + demolish) so the bar does not jump when the category changes.
	_tile_row.custom_minimum_size = Vector2((TILE_SLOTS + 1) * TILE_W + (TILE_SLOTS + 1) * 8 + 1, 100)
	v.add_child(_tile_row)


## Wall tier chips (step 3b), shown with the wall and upgrade tools: T1..T7, researched
## tiers clickable, locked ones with a lock. The line under the chips names the hovered or
## picked tier with HP and cost, or the research node a locked tier needs.
func _build_tier_row(v: VBoxContainer) -> void:
	_tier_row = UIKit.vbox(6)
	_tier_row.visible = false
	var chips := UIKit.hbox(6)
	var group := ButtonGroup.new()
	group.allow_unpress = false
	for t in range(1, Catalog.MAX_TIER + 1):
		var b := Button.new()
		b.theme_type_variation = "ButtonSeg"
		b.toggle_mode = true
		b.button_group = group
		b.focus_mode = Control.FOCUS_NONE
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.custom_minimum_size = Vector2(0, 46)
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.pressed.connect(func() -> void: _on_tier_chip(t))
		b.mouse_entered.connect(func() -> void:
			_tier_hover = t
			_refresh_tier_row())
		b.mouse_exited.connect(func() -> void:
			if _tier_hover == t:
				_tier_hover = 0
				_refresh_tier_row())
		var stripe := ColorRect.new()
		stripe.color = Catalog.tier_color(t)
		stripe.mouse_filter = Control.MOUSE_FILTER_IGNORE
		stripe.set_anchors_preset(Control.PRESET_LEFT_WIDE)
		stripe.offset_left = 1
		stripe.offset_right = 4
		stripe.offset_top = 1
		stripe.offset_bottom = -1
		b.add_child(stripe)
		var m := UIKit.margin(UIKit.vbox(0), 11, 5, 8, 5)
		m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		b.add_child(m)
		var col: VBoxContainer = m.get_child(0)
		var top := UIKit.hbox(4)
		var name := UIKit.value_label("HudStrong")
		name.text = tr("WALL_TIER_SHORT").format({"n": t})
		top.add_child(name)
		top.add_child(UIKit.spacer())
		var lock := UIKit.icon("lock", 13, T.TEXT_MUTED)
		top.add_child(lock)
		col.add_child(top)
		var cost_row := UIKit.hbox(3)
		var mat := UIKit.icon("materials", 11)
		cost_row.add_child(mat)
		var cost := UIKit.value_label("HudCaption")
		cost.clip_text = true
		cost.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		cost.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		cost_row.add_child(cost)
		col.add_child(cost_row)
		b.set_meta("tier", t)
		b.set_meta("stripe", stripe)
		b.set_meta("name", name)
		b.set_meta("lock", lock)
		b.set_meta("mat", mat)
		b.set_meta("cost", cost)
		chips.add_child(b)
		_tier_chips.append(b)
	_tier_row.add_child(chips)
	var foot := UIKit.hbox(8)
	_tier_detail = UIKit.value_label("HudLabel")
	_tier_detail.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tier_detail.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	foot.add_child(_tier_detail)
	foot.add_child(UIKit.key_chip("R"))
	foot.add_child(UIKit.label("HUD_TIER_CYCLE", "HudCaption"))
	_tier_row.add_child(foot)
	v.add_child(_tier_row)


func _on_tier_chip(t: int) -> void:
	if t > build.best_tier():
		# Locked: open the research panel on the node that unlocks it.
		_refresh_tier_row()
		open_research_panel(false, "wall_t%d" % t)
		return
	build.set_wall_tier(t)


func _refresh_tier_row() -> void:
	if _tier_row == null or build == null:
		return
	var show: bool = build.tool in Catalog.LINE_TOOLS
	_tier_row.visible = show
	if not show:
		return
	var best: int = build.best_tier()
	var cur: int = build.effective_tier()
	var upgrading: bool = build.tool == "upgrade"
	var mats: int = state.get("materials", 0)
	for b in _tier_chips:
		var t: int = b.get_meta("tier")
		var locked := t > best
		var useless := upgrading and t == 1  # nothing upgrades to T1
		b.set_pressed_no_signal(t == cur)
		b.disabled = useless
		(b.get_meta("lock") as Control).visible = locked
		(b.get_meta("stripe") as CanvasItem).modulate.a = 0.35 if locked else 1.0
		(b.get_meta("mat") as Control).visible = not locked
		var name: Label = b.get_meta("name")
		name.text = tr("WALL_TIER_SHORT").format({"n": t})
		name.add_theme_color_override(&"font_color", T.TEXT_MUTED if locked else (T.ON_ACCENT if t == cur else T.TEXT))
		var cost: Label = b.get_meta("cost")
		if locked:
			cost.text = tr("HUD_TIER_LOCKED")
			cost.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		else:
			cost.text = tr("HUD_PER_CELL").format({"n": Settings.fmt_int(Catalog.tier_cost(t))})
			var col: Color = T.ON_ACCENT if t == cur else (T.DANGER if Catalog.tier_cost(t) > mats else T.TEXT_MUTED)
			cost.add_theme_color_override(&"font_color", col)
		(b.get_meta("mat") as CanvasItem).modulate = T.ON_ACCENT if t == cur else T.TEXT_MUTED
		b.tooltip_text = tr("HUD_TIER_LOCKED_TIP").format({"name": tr(Catalog.research_name_key("wall_t%d" % t))}) if locked else ""
	var t := _tier_hover if _tier_hover > 0 else cur
	if t > best:
		var node := _node("wall_t%d" % t)
		_tier_detail.text = tr("HUD_TIER_NEEDS").format({"tier": t, "name": tr(Catalog.tier_name_key(t)),
				"node": tr(Catalog.research_name_key("wall_t%d" % t)), "rp": Settings.fmt_int(int(node.get("cost", 0)))})
		_tier_detail.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	else:
		_tier_detail.text = tr("HUD_TIER_LINE").format({"tier": t, "name": tr(Catalog.tier_name_key(t)),
				"hp": Settings.fmt_int(Catalog.tier_hp(t)), "n": Settings.fmt_int(Catalog.tier_cost(t))})
		_tier_detail.add_theme_color_override(&"font_color", T.TEXT)


func _on_category_changed(index: int) -> void:
	for i in _tabs.size():
		_tabs[i].set_pressed_no_signal(i == index)
	for c in _tile_row.get_children():
		_tile_row.remove_child(c)
		c.queue_free()
	_tiles.clear()
	var tools: Array = Catalog.CATEGORIES[index][3]
	for i in tools.size():
		_tile_row.add_child(_make_tile(tools[i], str(i + 1)))
	_tile_row.add_child(UIKit.spacer())
	_tile_row.add_child(VSeparator.new())
	_tile_row.add_child(_make_tile("demolish", "X"))
	if build:
		_on_tool_changed(build.tool)
	_refresh_affordability()


func _overlay_shown() -> bool:
	return build != null and (build.power_overlay or build.category == 1 or Catalog.category_of(build.tool) == 1)


func _make_tile(tool: String, hotkey: String) -> Button:
	var b := Button.new()
	b.theme_type_variation = "BuildTile"
	b.toggle_mode = true
	b.focus_mode = Control.FOCUS_NONE
	b.custom_minimum_size = Vector2(TILE_W, 100)
	b.tooltip_text = "HINT_" + tool.to_upper()
	b.pressed.connect(func() -> void: build.set_tool(tool))

	var m := UIKit.margin(UIKit.vbox(0), 10, 8, 10, 9)
	m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	b.add_child(m)
	var v: VBoxContainer = m.get_child(0)
	var art := UIKit.icon("demolish" if tool == "demolish" else Catalog.icon(tool), 40, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	art.size_flags_vertical = Control.SIZE_EXPAND_FILL
	v.add_child(art)
	var name := UIKit.label("TOOL_DEMOLISH" if tool == "demolish" else Catalog.name_key(tool), "HudLabel")
	name.clip_text = true
	v.add_child(name)
	var cost_row := UIKit.hbox(4)
	var cost: Label
	var mat_icon: Control = null
	if tool == "demolish":
		cost = UIKit.label("HUD_REFUND_HALF", "HudCaption")
		cost_row.add_child(cost)
	elif tool == "upgrade":
		# Caption filled by _refresh_affordability ("To T3" / "Research first").
		mat_icon = UIKit.icon("upgrade", 12)
		cost_row.add_child(mat_icon)
		cost = UIKit.value_label("HudCaption")
		cost.clip_text = true
		cost.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		cost_row.add_child(cost)
	else:
		mat_icon = UIKit.icon("materials", 12)
		cost_row.add_child(mat_icon)
		cost = UIKit.value_label("HudCaption")
		cost.text = Settings.fmt_int(Catalog.cost(tool))
		cost.clip_text = true
		cost.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		cost.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		cost_row.add_child(cost)
		var extra := ""
		if Catalog.is_multi(tool):
			var sz := Catalog.size_of(tool, 0)
			extra = "%d×%d" % [sz.x, sz.y]
		elif POWER_USE.has(tool):
			extra = "%d %s" % [POWER_USE[tool], tr("UNIT_KW")]
		if extra != "":
			var ex := UIKit.value_label("HudCaption")
			ex.text = extra
			ex.name = "Extra"
			cost_row.add_child(ex)
	v.add_child(cost_row)

	var chip := UIKit.key_chip(hotkey)
	b.add_child(chip)
	chip.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT, Control.PRESET_MODE_MINSIZE, 6)
	# Locked kinds (step 3b): a lock in the top-left corner; the cost line says what to research.
	var lock := UIKit.icon("lock", 14, T.TEXT_MUTED)
	b.add_child(lock)
	lock.set_anchors_and_offsets_preset(Control.PRESET_TOP_LEFT, Control.PRESET_MODE_MINSIZE, 8)
	lock.visible = false
	_tiles[tool] = {"button": b, "cost": cost, "art": art, "lock": lock, "mat": mat_icon, "row": cost_row}
	return b


# =============================================================================
# Speed (bottom right)
# =============================================================================

func _build_speed() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	p.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN
	p.offset_right = -24
	p.offset_bottom = -24
	add_child(p)
	var row := UIKit.hbox(10)
	row.add_child(UIKit.label("HUD_SPEED", "HudCaption"))
	_speed_seg = UIKit.segmented([[0.0, ""], [1.0, "1×"], [2.0, "2×"], [3.0, "3×"]], 1.0,
			func(v: float) -> void: speed_requested.emit(v), false)
	var tips := ["HUD_SPEED_PAUSE_TOOLTIP", "HUD_SPEED_1_TOOLTIP", "HUD_SPEED_2_TOOLTIP", "HUD_SPEED_3_TOOLTIP"]
	for i in _speed_seg.get_child_count():
		var b: Button = _speed_seg.get_child(i)
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.tooltip_text = tr(tips[i])
		b.custom_minimum_size = Vector2(40, 0)
		b.alignment = HORIZONTAL_ALIGNMENT_CENTER
	var pause_btn: Button = _speed_seg.get_child(0)
	pause_btn.icon = UIKit.icon_texture("pause")
	pause_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	pause_btn.add_theme_constant_override(&"icon_max_width", 14)
	row.add_child(_speed_seg)
	p.add_child(row)


# =============================================================================
# Power panel (bottom right, with the power overlay) and base panel (left, B)
# =============================================================================

func _build_power_panel() -> void:
	_power = PowerPanel.new()
	_power.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	_power.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	_power.grow_vertical = Control.GROW_DIRECTION_BEGIN
	_power.offset_right = -24
	_power.offset_bottom = -24 - 52 - 12
	_power.custom_minimum_size = Vector2(312, 0)
	_power.visible = false
	add_child(_power)


func _build_base_panel() -> void:
	_base = BasePanel.new()
	_base.set_anchors_preset(Control.PRESET_LEFT_WIDE)
	_base.offset_left = 24
	_base.offset_right = 24 + 420
	_base.offset_top = 84
	_base.offset_bottom = -24
	_base.visible = false
	_base.closed.connect(close_base_panel)
	_base.focus_cell.connect(func(cell: Vector2i) -> void:
		_focus_cell(cell)
		build.select(cell))
	add_child(_base)


func _build_research_panel() -> void:
	_research = ResearchPanel.new()
	_research.set_anchors_preset(Control.PRESET_FULL_RECT)
	_research.offset_left = 24
	_research.offset_right = -24
	_research.offset_top = 80
	_research.offset_bottom = -24
	_research.visible = false
	_research.closed.connect(close_research_panel)
	add_child(_research)


func toggle_research_panel(keyboard := false) -> void:
	if _research.visible:
		close_research_panel()
	else:
		open_research_panel(keyboard)


## Opens the research panel; `node` puts that node in the detail strip (locked tiles, chips).
func open_research_panel(keyboard := false, node := "") -> void:
	if world == null or not world.has_method("get_research_tree"):
		show_toast(tr("RESEARCH_UNAVAILABLE"), T.TEXT_MUTED)
		_points.button.set_pressed_no_signal(false)
		return
	close_base_panel()
	build.set_tool("")
	_research.visible = true
	_points.button.set_pressed_no_signal(true)
	_research.refresh(world.call("get_state"))
	if node != "":
		_research.show_node(node)
	elif keyboard:
		_research.focus_first()


## Returns true when the panel was open (Esc consumed).
func close_research_panel() -> bool:
	if _research == null or not _research.visible:
		return false
	var owner := get_viewport().gui_get_focus_owner()
	if owner and _research.is_ancestor_of(owner):
		owner.release_focus()
	_research.visible = false
	if not _points.is_empty():
		_points.button.set_pressed_no_signal(false)
	return true


func toggle_base_panel(keyboard := false) -> void:
	if _base.visible:
		close_base_panel()
	else:
		open_base_panel(keyboard)


func open_base_panel(keyboard := false) -> void:
	close_research_panel()
	_base.visible = true
	_base_btn.set_pressed_no_signal(true)
	_alerts.position.x = 24 + 420 + 16
	_sel.panel.visible = false
	_base.refresh(world.call("get_state") if world else {})
	if keyboard:
		_base.focus_first()


## Returns true when the panel was open (Esc consumed).
func close_base_panel() -> bool:
	if not _base.visible:
		return false
	var owner := get_viewport().gui_get_focus_owner()
	if owner and _base.is_ancestor_of(owner):
		owner.release_focus()
	_base.visible = false
	_base_btn.set_pressed_no_signal(false)
	_alerts.position.x = 24
	_sel.panel.visible = _sel.cell.x >= 0
	return true


func _unhandled_input(event: InputEvent) -> void:
	if build == null or build.hud_blocking:
		return
	if event.is_action_pressed("toggle_base_panel"):
		toggle_base_panel(true)
		get_viewport().set_input_as_handled()
	elif event.is_action_pressed("toggle_research_panel"):
		toggle_research_panel(true)
		get_viewport().set_input_as_handled()


# =============================================================================
# Cursor tip and toast
# =============================================================================

func _build_cursor_tip() -> void:
	_tip = PanelContainer.new()
	_tip.theme_type_variation = "Plate"
	var sb: StyleBoxFlat = get_theme_stylebox(&"panel", "Plate").duplicate()
	sb.bg_color = Color(T.SURFACE, 0.95)
	sb.set_content_margin_all(10)
	_tip.add_theme_stylebox_override(&"panel", sb)
	_tip.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_tip.top_level = true
	_tip.visible = false
	add_child(_tip)
	var v := UIKit.vbox(4)
	var head := UIKit.hbox(8)
	var name := UIKit.value_label("HudStrong")
	var count := UIKit.value_label("HudCaption")
	head.add_child(name)
	head.add_child(count)
	v.add_child(head)
	var tier_row := UIKit.hbox(6)
	var tier_sw := ColorRect.new()
	tier_sw.custom_minimum_size = Vector2(10, 10)
	tier_sw.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	tier_sw.mouse_filter = Control.MOUSE_FILTER_IGNORE
	tier_row.add_child(tier_sw)
	var tier_lbl := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	tier_row.add_child(tier_lbl)
	v.add_child(tier_row)
	var cost_row := UIKit.hbox(5)
	cost_row.add_child(UIKit.icon("materials", 14))
	var cost := UIKit.value_label("HudLabel")
	cost_row.add_child(cost)
	v.add_child(cost_row)
	var reason := UIKit.value_label("HudLabel", T.DANGER)
	reason.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	reason.custom_minimum_size = Vector2(200, 0)
	v.add_child(reason)
	var keys := UIKit.hbox(6)
	keys.add_child(UIKit.key_chip("R"))
	keys.add_child(UIKit.label("HUD_TIP_ROTATE", "HudCaption"))
	v.add_child(keys)
	_tip.add_child(v)
	_tip_labels = {"name": name, "count": count, "cost": cost, "cost_row": cost_row, "reason": reason, "keys": keys,
			"tier_row": tier_row, "tier_sw": tier_sw, "tier": tier_lbl, "key_lbl": keys.get_child(1)}


func _build_toast() -> void:
	_toast = UIKit.plate()
	_toast.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_toast.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	_toast.grow_horizontal = Control.GROW_DIRECTION_BOTH
	_toast.grow_vertical = Control.GROW_DIRECTION_BEGIN
	_toast.offset_bottom = -200
	_toast.visible = false
	_toast_label = UIKit.value_label("HudLabel")
	_toast.add_child(_toast_label)
	add_child(_toast)
	_build_plate.resized.connect(_place_toast)


## Keeps the toast a gap above the build bar's top edge: the bar grows (category row, tier
## switch, Dutch labels), so a fixed offset put the "whole wall" confirmation over its top edge.
func _place_toast() -> void:
	if _toast == null or not _toast.visible:
		return
	var vs := get_viewport_rect().size
	var bar_top := vs.y - 200.0
	if is_instance_valid(_build_plate) and _build_plate.visible:
		bar_top = minf(bar_top, _build_plate.get_global_rect().position.y - 14.0)
	_toast.offset_bottom = bar_top - vs.y
	_toast.offset_top = _toast.offset_bottom - _toast.get_combined_minimum_size().y


func show_toast(text: String, color := T.TEXT) -> void:
	_toast_label.text = text
	_toast_label.add_theme_color_override(&"font_color", color)
	_toast.visible = true
	_toast.modulate.a = 1.0
	_toast.reset_size()
	_place_toast()
	if _toast_tween and _toast_tween.is_valid():
		_toast_tween.kill()
	_toast_tween = create_tween()
	_toast_tween.tween_interval(1.6)
	if UIKit.motion_ok():
		_toast_tween.tween_property(_toast, "modulate:a", 0.0, T.DUR_BASE)
	_toast_tween.tween_callback(func() -> void: _toast.visible = false)


# =============================================================================
# Polling
# =============================================================================

func _on_poll() -> void:
	if world == null:
		return
	state = world.call("get_state")
	_poll_n += 1
	if _tree.is_empty() or _poll_n % 5 == 0:
		_refresh_research_cache()
	_refresh_top_bar()
	_refresh_noise()
	_refresh_selection()
	_refresh_affordability()
	UIKit.set_segmented(_speed_seg, float(state.get("time_scale", 1.0)))
	# P toggles the overlay in the build controller: keep the button in step.
	if build:
		_overlay_btn.set_pressed_no_signal(_overlay_shown())
	_power.visible = _overlay_shown()
	if _power.visible:
		_power.refresh(state)
	if _base.visible:
		_base.refresh(state)
	if _research.visible:
		_research.refresh(state)
	_refresh_tier_row()


## Research tree cache (step 3b): which build kinds are still locked and by which node.
func _refresh_research_cache() -> void:
	_tree = world.call("get_research_tree") if world.has_method("get_research_tree") else []
	_locked.clear()
	for n in _tree:
		if str(n.get("state", "")) == "done":
			continue
		for u in n.get("unlocks", []):
			if Catalog.KINDS.has(str(u)) and not _locked.has(str(u)):
				_locked[str(u)] = str(n.get("id", ""))


func _node(id: String) -> Dictionary:
	for n in _tree:
		if str(n.get("id", "")) == id:
			return n
	return {}


func _refresh_points(s: Dictionary) -> void:
	var has := s.has("rp")
	_points.button.visible = has
	_points.sep.visible = has
	if not has:
		return
	_points.rp.text = Settings.fmt_int(floori(float(s.get("rp", 0.0))))
	_points.cp.text = Settings.fmt_int(floori(float(s.get("cp", 0.0))))
	_points.rp_u.text = tr("UNIT_RP")
	_points.cp_u.text = tr("UNIT_CP")
	# The button holds the cell as a child: size it to the content.
	_points.button.custom_minimum_size.x = (_points.cell as Control).get_combined_minimum_size().x
	var active: Array = s.get("research", [])
	var tip := tr("TIP_POINTS").format({"rp": Settings.fmt_int(floori(float(s.get("rp", 0.0)))),
			"cp": Settings.fmt_int(floori(float(s.get("cp", 0.0))))})
	if not active.is_empty():
		var a: Dictionary = active[0]
		tip += "\n" + tr("TIP_POINTS_ACTIVE").format({"name": tr(Catalog.research_name_key(str(a.get("id", "")))),
				"p": roundi(float(a.get("progress", 0.0)) * 100.0)})
	elif bool(s.get("research_waiting_rp", false)):
		tip += "\n" + tr("RESEARCH_STATE_WAITING")
	_points.button.tooltip_text = tip
	_points.rp.add_theme_color_override(&"font_color", T.DANGER if bool(s.get("research_waiting_rp", false)) else T.TEXT)


func _refresh_top_bar() -> void:
	var s := state
	_set_res(_res.materials, Settings.fmt_int(int(s.get("materials", 0))), "", false)
	var fuel: float = s.get("fuel", 0.0)
	_set_res(_res.fuel, Settings.fmt_int(roundi(fuel)), " " + tr("UNIT_LITRE"), fuel < LOW_FUEL)
	var ammo: int = s.get("ammo", 0)
	_set_res(_res.ammo, Settings.fmt_int(ammo), "", ammo < LOW_AMMO)
	var prod: float = s.get("power_produced", 0.0)
	var dem: float = s.get("power_demand", 0.0)
	var bat_ok: bool = float(s.get("battery", 0.0)) > 0.05
	_set_res(_res.power, Settings.fmt_float(dem, 0), "/" + Settings.fmt_float(prod, 0) + " " + tr("UNIT_KW"), dem > prod + 0.01 and not bat_ok)
	_stock_tip(_res.materials, "RES_MATERIALS", float(s.get("materials", 0)), s.get("materials_cap", null))
	_stock_tip(_res.ammo, "RES_AMMO", float(ammo), s.get("ammo_cap", null))
	_stock_tip(_res.fuel, "RES_FUEL", fuel, s.get("fuel_cap", null))
	_refresh_economy(s)
	_refresh_points(s)
	_refresh_supply(s)
	var repairing: int = s.get("repairing", 0)
	_repair_label.visible = repairing > 0
	_repair_label.text = tr("HUD_REPAIRING").format({"n": repairing})
	var upgrading: int = s.get("upgrading", 0)
	_upgrade_label.visible = upgrading > 0
	_upgrade_label.text = tr("HUD_UPGRADING").format({"n": upgrading})

	var night: bool = s.get("is_night", false)
	var day: int = s.get("day", 1)
	_clock.phase.text = tr("HUD_NIGHT_N" if night else "HUD_DAY_N").format({"n": day})
	_clock.time.text = str(s.get("clock", "--:--"))
	_clock.icon.texture = UIKit.icon_texture("moon" if night else "sun")
	_clock.icon.modulate = T.INFO if night else T.ACCENT
	_clock.bar.value = float(s.get("phase_progress", 0.0))
	_clock.bar.theme_type_variation = "BarInfo" if night else "BarAccent"
	var left := _minutes_until_switch(str(s.get("clock", "08:00")), night)
	_clock.until.text = tr("HUD_DAWN_IN" if night else "HUD_DUSK_IN").format(
			{"h": left / 60, "m": "%02d" % (left % 60)})


## Food, water, survivors and morale (step 3a). Hidden on a core without the economy.
func _refresh_economy(s: Dictionary) -> void:
	var has := s.has("food")
	for k in ["food", "water", "survivors", "morale"]:
		_res[k].wrap.visible = has
		_res[k].sep.visible = has
	if not has:
		return
	for k in ["food", "water"]:
		var v: float = s.get(k, 0.0)
		var cap: float = s.get(k + "_cap", 0.0)
		var rate: float = s.get(k + "_rate", 0.0)
		var low := v < 1.0 or (rate < 0.0 and v / -rate < 12.0)  # out, or out within 12 h
		_set_res(_res[k], Settings.fmt_int(floori(v)), _signed(rate) + tr("UNIT_PER_HOUR"), low)
		_res[k].small.add_theme_color_override(&"font_color", RateArrow.color_for(rate))
		_res[k].arrow.rate = rate
		_res[k].wrap.tooltip_text = tr("TIP_" + k.to_upper()).format({
			"v": Settings.fmt_int(floori(v)), "cap": Settings.fmt_int(roundi(cap)), "rate": _signed(rate)})
	var n: int = s.get("survivors", 0)
	var beds: int = s.get("survivors_max_housing", 0)
	var idle: int = s.get("idle", 0)
	_set_res(_res.survivors, Settings.fmt_int(n), "/" + Settings.fmt_int(beds), false)
	_res.survivors.small.add_theme_color_override(&"font_color", T.DANGER if n > beds else T.TEXT_MUTED)
	_res.survivors.wrap.tooltip_text = tr("TIP_SURVIVORS").format({
		"n": Settings.fmt_int(n), "cap": Settings.fmt_int(beds), "idle": Settings.fmt_int(idle)})
	var m: float = s.get("morale", 0.0)
	var mc := BasePanel.morale_color(m)
	_set_res(_res.morale, Settings.fmt_int(roundi(m)), " " + tr(BasePanel.morale_key(m)), m < 30.0)
	_res.morale.small.add_theme_color_override(&"font_color", mc)
	_res.morale.icon.modulate = mc if m < 45.0 else T.TEXT_MUTED
	_res.morale.wrap.tooltip_text = tr("TIP_MORALE").format({"n": Settings.fmt_int(roundi(m))})


func _stock_tip(cell: Dictionary, name_key: String, v: float, cap: Variant) -> void:
	cell.wrap.tooltip_text = "" if cap == null else tr("TIP_STOCK").format({
		"name": tr(name_key), "v": Settings.fmt_int(roundi(v)), "cap": Settings.fmt_int(roundi(float(cap)))})


## "+2.4" / "−0.3" / "0.0": sign always written, so colour is never the only cue.
static func _signed(v: float) -> String:
	var t := Settings.fmt_float(absf(v), 1)
	if v > 0.05:
		return "+" + t
	if v < -0.05:
		return "−" + t
	return Settings.fmt_float(0.0, 1)


func _set_res(cell: Dictionary, value: String, small: String, warn: bool) -> void:
	cell.value.text = value
	cell.small.text = small
	cell.icon.modulate = T.DANGER if warn else T.TEXT_MUTED
	cell.value.add_theme_color_override(&"font_color", T.DANGER if warn else T.TEXT)


func _minutes_until_switch(clock: String, night: bool) -> int:
	var parts := clock.split(":")
	if parts.size() < 2:
		return 0
	var now := int(parts[0]) * 60 + int(parts[1])
	var target := 6 * 60 if night else 20 * 60
	return posmod(target - now, 1440)


static func noise_level_key(v: float) -> String:
	if v >= 70.0: return "NOISE_DEAFENING"
	if v >= 40.0: return "NOISE_LOUD"
	if v >= 15.0: return "NOISE_AUDIBLE"
	return "NOISE_QUIET"


static func threat_key(v: float) -> String:
	if v >= 70.0: return "THREAT_SEVERE"
	if v >= 40.0: return "THREAT_HIGH"
	if v >= 15.0: return "THREAT_MODERATE"
	return "THREAT_LOW"


func _refresh_noise() -> void:
	var n: float = state.get("noise", 0.0)
	var col: Color = NoiseMeter.color_for(n)
	_noise.meter.value = n
	_noise.num.text = Settings.fmt_int(roundi(n))
	_noise.level.text = tr(noise_level_key(n))
	_noise.level.add_theme_color_override(&"font_color", col)
	_noise.threat.text = "%s: [b][color=#%s]%s[/color][/b]" % [tr("HUD_HORDE_THREAT"), col.to_html(false), tr(threat_key(n))]

	var night: bool = state.get("is_night", false)
	_horde.night.text = tr("HUD_KILLED_N").format({"n": Settings.fmt_int(int(state.get("zombies_killed", 0)))})
	if night:
		_horde.title.text = tr("HUD_HORDE_TONIGHT")
		var alive: int = state.get("zombies_alive", 0)
		_horde.count.text = Settings.fmt_int(alive)
		_horde.count.add_theme_color_override(&"font_color", T.DANGER if alive > 0 else T.OK)
		_horde.trend.text = tr("HUD_HORDE_REMAINING").format({"n": Settings.fmt_int(tonight_horde)}) if tonight_horde > 0 else tr("HUD_HOLD_THE_LINE")
	else:
		_horde.title.text = tr("HUD_NEXT_HORDE")
		_horde.count.text = Settings.fmt_int(int(state.get("next_horde_estimate", 0)))
		_horde.count.add_theme_color_override(&"font_color", col)
		_horde.trend.text = tr("HUD_NOISE_ADVICE")

	var sources: Array = state.get("noise_sources", [])
	sources = sources.duplicate()
	sources.sort_custom(func(a, b): return float(a.get("amount", 0)) > float(b.get("amount", 0)))
	for i in _horde.rows.size():
		var r: Dictionary = _horde.rows[i]
		if i < sources.size():
			var src: Dictionary = sources[i]
			var kind := str(src.get("kind", ""))
			var amt := float(src.get("amount", 0.0))
			r.row.visible = true
			r.icon.texture = UIKit.icon_texture(_noise_icon(kind))
			r.name.text = _noise_source_name(kind)
			r.bar.value = amt
			r.bar.theme_type_variation = "BarDanger" if amt >= 25.0 else "BarAccent"
			r.amt.text = "+" + Settings.fmt_int(roundi(amt))
		else:
			r.row.visible = false
	_horde.empty.visible = sources.is_empty()


func _noise_icon(kind: String) -> String:
	match kind:
		"generator": return "generator"
		"mg_nest": return "mg_nest"
		"construction": return "walls"
		"gate": return "gate"
		"windmill": return "windmill"
		"helicopter": return "helicopter"
	return "noise"


func _noise_source_name(kind: String) -> String:
	var key := "NOISE_SRC_" + kind.to_upper()
	var t := tr(key)
	return kind.capitalize() if t == key else t


func _refresh_affordability() -> void:
	var mats: int = state.get("materials", 0)
	var tier: int = build.effective_tier() if build else 1
	var best := clampi(int(state.get("best_wall_tier", 1)), 1, Catalog.MAX_TIER)
	for tool in _tiles:
		if tool == "demolish":
			continue
		var tile: Dictionary = _tiles[tool]
		var lbl: Label = tile.cost
		var req := str(_locked.get(tool, ""))
		var locked := req != ""
		if tool == "upgrade":
			# Nothing to upgrade to until tier 2 is researched.
			locked = best < 2
			req = "wall_t2" if locked else ""
		tile.lock.visible = locked
		(tile.art as CanvasItem).modulate.a = 0.45 if locked else 1.0
		var extra: Node = (tile.row as Node).get_node_or_null("Extra")
		if extra:
			extra.visible = not locked
		if tile.mat:
			(tile.mat as CanvasItem).visible = not locked
		(tile.button as Control).tooltip_text = tr("HUD_TILE_LOCKED_TIP").format(
				{"name": tr(Catalog.research_name_key(req))}) if locked else "HINT_" + tool.to_upper()
		# Locked: "Research: Groundwater pumps" on two lines (it never fits on one in Dutch).
		lbl.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART if locked else TextServer.AUTOWRAP_OFF
		lbl.clip_text = not locked
		lbl.max_lines_visible = 2 if locked else -1
		lbl.add_theme_constant_override(&"line_spacing", -3 if locked else 0)
		# Two full caption lines ("Onderzoek: / Zelfvoorziening"): give the label room for both
		# (2 × 16 px, −3 spacing, + slack) and take it from the icon, so the 100 px tile still fits.
		# Before, the label got one line and the second turned into "…".
		lbl.custom_minimum_size.y = 32.0 if locked else 0.0
		(tile.art as Control).custom_minimum_size = Vector2(30, 30) if locked else Vector2(40, 40)
		if locked:
			lbl.text = tr("HUD_RESEARCH_X").format({"name": tr(Catalog.research_name_key(req))})
			lbl.add_theme_color_override(&"font_color", T.TEXT_MUTED)
			continue
		if tool == "upgrade":
			lbl.text = tr("HUD_UPGRADE_TO").format({"n": maxi(2, tier)})
			lbl.add_theme_color_override(&"font_color", T.TEXT_MUTED)
			continue
		var cost: int = Catalog.tier_cost(tier) if tool == "wall" else Catalog.cost(tool)
		lbl.text = Settings.fmt_int(cost) if tool != "wall" else tr("HUD_PER_CELL_TIER").format(
				{"n": Settings.fmt_int(cost), "tier": tier})
		lbl.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT_MUTED)


# =============================================================================
# Build tool feedback
# =============================================================================

func _on_tool_changed(tool: String) -> void:
	for t in _tiles:
		var b: Button = _tiles[t].button
		b.set_pressed_no_signal(t == tool)
		_tiles[t].art.modulate = T.ACCENT if t == tool else T.TEXT
	var n_tools: int = Catalog.CATEGORIES[build.category][3].size() if build else 5
	_hint_label.text = tr("HINT_" + tool.to_upper()) if tool != "" else tr("HUD_BUILD_IDLE_CAT").format({"n": n_tools})
	_overlay_btn.set_pressed_no_signal(_overlay_shown())
	_tip.visible = false
	_refresh_tier_row()
	_refresh_affordability()


func _on_preview_changed(info: Dictionary) -> void:
	if build.tool == "" or info.get("offmap", false):
		_tip.visible = false
		return
	var tool := str(info.get("tool", ""))
	var name_key: String = "TOOL_DEMOLISH" if tool == "demolish" else Catalog.name_key(tool)
	var tier: int = info.get("tier", 0)
	_tip_labels.tier_row.visible = tool in Catalog.LINE_TOOLS and tier > 0
	if tier > 0:
		_tip_labels.tier_sw.color = Catalog.tier_color(tier)
		_tip_labels.tier.text = tr("TIP_TIER").format({"tier": tier, "name": tr(Catalog.tier_name_key(tier))})
	if tool == "upgrade":
		_tip_labels.name.text = tr("TIP_UPGRADE_TO").format({"tier": tier})
	elif tool == "demolish" and str(info.get("structure", "")) == "command_post":
		_tip_labels.name.text = tr("STRUCT_COMMAND_POST")
	elif tool == "demolish" and str(info.get("structure", "")) != "":
		_tip_labels.name.text = tr("TIP_DEMOLISH_X").format({"name": tr(Catalog.name_key(str(info.structure)))})
	else:
		_tip_labels.name.text = tr(name_key)
	var count: int = info.get("count", 1)
	_tip_labels.count.text = tr("TIP_CELLS").format({"n": count}) if tool in Catalog.LINE_TOOLS and count > 1 else ""
	if info.has("size"):
		var sz: Vector2i = info.size
		_tip_labels.count.text = tr("TIP_SIZE").format({"w": sz.x, "h": sz.y})
	var cost: int = info.get("cost", 0)
	_tip_labels.cost_row.visible = tool != "demolish" and not (tool == "upgrade" and count == 0)
	_tip_labels.cost.text = Settings.fmt_int(cost)
	var mats: int = state.get("materials", 0)
	_tip_labels.cost.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT)
	var reason := str(info.get("reason", ""))
	if not info.get("valid", false) and reason != "":
		var txt := _reason_text(reason, str(info.get("requires", "")), cost - mats)
		if reason == "ERR_NOT_RESEARCHED":
			_tip_labels.cost_row.visible = false
		_tip_labels.reason.text = txt
		_tip_labels.reason.visible = true
	else:
		_tip_labels.reason.visible = false
	# Gates follow the wall they sit on, so R does nothing there: no rotate hint.
	_tip_labels.keys.visible = tool in ["mg_nest", "generator"] or Catalog.is_multi(tool) or tool in Catalog.LINE_TOOLS
	_tip_labels.key_lbl.text = tr("HUD_TIER_CYCLE" if tool in Catalog.LINE_TOOLS else "HUD_TIP_ROTATE")
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


## Puts the cursor tip next to the cursor without covering the toast or the build bar:
## tries below-right, above-right, below-left, above-left and keeps it on screen.
func _place_tip() -> void:
	var mouse := get_viewport().get_mouse_position()
	var vs := get_viewport_rect().size
	var sz := _tip.size
	var avoid: Array[Rect2] = [_build_plate.get_global_rect().grow(6)]
	if _toast.visible:
		avoid.append(_toast.get_global_rect().grow(6))
	# Multi-cell ghosts are centred on the cursor: keep the tip clear of the footprint.
	var k := 1.0
	if build and Catalog.is_multi(build.tool):
		k = 2.6
	elif build and build.tool == "hq_bunker":
		k = 3.4  # the 4×4 ghost is snapped around the post, not centred on the cursor

	var offsets := [Vector2(22, 20) * k, Vector2(22 * k, -sz.y - 14 * k), Vector2(-sz.x - 18 * k, 20 * k),
			Vector2(-sz.x - 18 * k, -sz.y - 14 * k)]
	var best := Vector2.ZERO
	for i in offsets.size():
		var p: Vector2 = mouse + offsets[i]
		p.x = clampf(p.x, 8.0, vs.x - sz.x - 8.0)
		p.y = clampf(p.y, 72.0, vs.y - sz.y - 8.0)
		if i == 0:
			best = p
		var r := Rect2(p, sz)
		var clear := true
		for a in avoid:
			if r.intersects(a):
				clear = false
				break
		if clear:
			best = p
			break
	_tip.position = best


## Error text for a reason key. ERR_NOT_RESEARCHED names the node when it is known
## (can_place sends `requires`), ERR_NO_MATERIALS says how much is missing.
func _reason_text(reason: String, requires: String, short: int) -> String:
	if reason == "ERR_NOT_RESEARCHED" and requires != "":
		return tr("ERR_NOT_RESEARCHED_NODE").format({"name": tr(Catalog.research_name_key(requires))})
	if reason == "ERR_NO_MATERIALS" and short > 0:
		return tr("ERR_NO_MATERIALS_NEED").format({"n": Settings.fmt_int(short)})
	return tr(reason)


func _on_action_result(r: Dictionary) -> void:
	var key := str(r.get("key", ""))
	if r.get("ok", false):
		if key == "TOAST_BUILT" or key == "TOAST_HQ_ORDERED":
			show_toast(tr(key).format({"n": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		elif key == "TOAST_UPGRADE_ORDERED":
			var t: int = r.get("tier", -1)
			show_toast(tr(key).format({"n": int(r.get("n", 0)), "tier": t if t > 0 else build.effective_tier(),
					"cost": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		else:
			show_toast(tr(key), T.TEXT)
	else:
		var short := int(r.get("cost", 0)) - int(state.get("materials", 0))
		show_toast(_reason_text(key, str(r.get("requires", "")) if key == "ERR_NOT_RESEARCHED" else "", short), T.DANGER)
	_on_poll()


# =============================================================================
# Selection
# =============================================================================

func _on_selection_changed(cell: Vector2i, info: Dictionary) -> void:
	_sel.cell = cell
	_sel.info = info
	_sel.panel.visible = cell.x >= 0 and not _base.visible
	_refresh_selection()


func _refresh_selection() -> void:
	var cell: Vector2i = _sel.cell
	if cell.x < 0 or world == null:
		return
	var info: Dictionary = world.call("get_cell_info", cell)
	var kind := str(info.get("structure", ""))
	if kind == "":
		build.select(Vector2i(-1, -1))
		return
	_sel.info = info
	_sel.art.texture = UIKit.icon_texture(Catalog.icon(kind), true)
	_sel.name.text = tr(Catalog.name_key(kind))
	_sel.grid.text = tr("SEL_GRID").format({"x": cell.x, "y": cell.y})
	var powered: bool = info.get("powered", false)
	var needs_power := kind in ["mg_nest", "gate", "pole", "water_pump", "barracks"]
	if kind == "gate":
		var open: bool = build.is_gate_open(cell, info)
		_sel.status.text = tr("SEL_OPEN" if open else "SEL_CLOSED")
		_sel.status.add_theme_color_override(&"font_color", T.ACCENT if open else T.OK)
	elif needs_power:
		_sel.status.text = tr("SEL_POWERED" if powered else "SEL_UNPOWERED")
		_sel.status.add_theme_color_override(&"font_color", T.OK if powered else T.TEXT_MUTED)
	else:
		_sel.status.text = ""
	var hp: float = info.get("hp", 0.0)
	var mx: float = maxf(1.0, float(info.get("max_hp", 1.0)))
	var pct := roundi(hp / mx * 100.0)
	_sel.hp.text = "%s / %s" % [Settings.fmt_int(roundi(hp)), Settings.fmt_int(roundi(mx))]
	_sel.bar.max_value = mx
	_sel.bar.value = hp
	_sel.bar.theme_type_variation = "BarOk" if pct >= 60 else ("BarAccent" if pct >= 30 else "BarDanger")
	var note_key := "SEL_NOTE_" + kind.to_upper()
	var note := tr(note_key)
	_sel.note.text = "" if note == note_key else note
	_refresh_wall_selection(kind, info)
	_refresh_tent_selection(kind, info)
	_refresh_hq_selection(kind, info)
	_sel.beds_row.visible = info.has("housing")
	if info.has("housing"):
		_sel.beds.text = tr("SEL_BEDS_VALUE").format({"n": Settings.fmt_int(int(info.housing))})
	var unmanned := _refresh_jobs(kind, info)
	if unmanned and kind == "mg_nest":
		_sel.status.text = tr("SEL_NO_GUNNER")
		_sel.status.add_theme_color_override(&"font_color", T.DANGER)
		_sel.note.text = tr("SEL_NO_GUNNER_NOTE")
	_sel.note.visible = _sel.note.text != ""
	_sel.auto.visible = kind == "gate"
	_sel.gate.visible = kind == "gate"
	if kind == "gate":
		var open: bool = build.is_gate_open(cell, info)
		_sel.gate.text = tr("SEL_CLOSE_GATE" if open else "SEL_OPEN_GATE") + "   G"
	_sel.rotate.visible = kind == "mg_nest" and world.has_method("rotate_structure")
	_sel.rotate.text = tr("SEL_ROTATE") + "   R"
	_sel.demolish.visible = kind != "command_post"
	_sel.demolish.text = tr("SEL_DEMOLISH")


## Command post → HQ bunker (step 3c). Stage 0: the upgrade button (locked until hq_bunker is
## researched; then it opens the 4×4 placement ghost). Stage 1: build progress. Stage 2: the
## bunker's own name, art and note.
func _refresh_hq_selection(kind: String, info: Dictionary) -> void:
	var is_cp := kind == "command_post"
	var has_hq := is_cp and info.has("stage") and world.has_method("preview_hq")
	_sel.hq.visible = has_hq
	if not has_hq:
		return
	var stage := int(info.get("stage", 0))
	var hq: Dictionary = state.get("hq", {})
	_sel.hq_prog.visible = stage == 1
	_sel.hq_btn.visible = stage == 0
	_sel.hq_note.visible = stage == 0
	if stage == 2:
		_sel.name.text = tr("STRUCT_HQ_BUNKER")
		_sel.art.texture = UIKit.icon_texture("bunker", true)
		_sel.note.text = tr("SEL_NOTE_HQ_BUNKER")
		return
	if stage == 1:
		var p := clampf(float(hq.get("progress", 0.0)), 0.0, 1.0)
		_sel.status.text = tr("SEL_HQ_BUILDING_STATUS")
		_sel.status.add_theme_color_override(&"font_color", T.ACCENT)
		_sel.hq_prog_lbl.text = tr("SEL_HQ_BUILDING")
		_sel.hq_prog_pct.text = "%d%%" % roundi(p * 100.0)
		_sel.hq_bar.value = p
		var mins := roundi((1.0 - p) * Catalog.HQ_HOURS * 60.0)
		_sel.hq_eta.text = tr("SEL_HQ_ETA").format({"h": mins / 60, "m": "%02d" % (mins % 60)})
		return
	var btn: Button = _sel.hq_btn
	btn.text = tr("SEL_HQ_UPGRADE")
	var node := _node("hq_bunker")
	var researched := str(node.get("state", "done" if node.is_empty() else "")) == "done"
	var mats: int = state.get("materials", 0)
	var note: Label = _sel.hq_note
	if not researched:
		# Locked: the button opens the research panel on the node (like locked tier chips).
		btn.theme_type_variation = "Button"
		btn.icon = UIKit.icon_texture("lock")
		btn.disabled = false
		btn.tooltip_text = tr("SEL_HQ_LOCKED_TIP")
		note.text = tr("SEL_HQ_NEEDS").format({"name": tr(Catalog.research_name_key("hq_bunker")),
				"rp": Settings.fmt_int(int(node.get("cost", 40)))})
		note.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		return
	btn.theme_type_variation = "ButtonPrimary"
	btn.icon = UIKit.icon_texture("bunker")
	btn.tooltip_text = ""
	btn.disabled = Catalog.HQ_COST > mats
	if Catalog.HQ_COST > mats:
		note.text = tr("SEL_HQ_FACTS_SHORT").format({"cost": Settings.fmt_int(Catalog.HQ_COST),
				"short": Settings.fmt_int(Catalog.HQ_COST - mats)})
		note.add_theme_color_override(&"font_color", T.DANGER)
	else:
		note.text = tr("SEL_HQ_FACTS").format({"cost": Settings.fmt_int(Catalog.HQ_COST), "h": Catalog.HQ_HOURS})
		note.add_theme_color_override(&"font_color", T.TEXT_MUTED)


func _on_hq_button() -> void:
	var node := _node("hq_bunker")
	if not node.is_empty() and str(node.get("state", "")) != "done":
		open_research_panel(false, "hq_bunker")
		return
	build.set_tool("hq_bunker")


## Workers, output and stock rows for economy buildings. Returns true when the building
## has job slots and nobody is working there.
func _refresh_jobs(kind: String, info: Dictionary) -> bool:
	var jobs: int = info.get("jobs", 0)
	var filled: int = info.get("jobs_filled", 0)
	_sel.jobs_row.visible = jobs > 0
	if jobs > 0:
		_sel.jobs.text = "%s / %s" % [Settings.fmt_int(filled), Settings.fmt_int(jobs)]
		_sel.jobs.add_theme_color_override(&"font_color", T.DANGER if filled == 0 else (T.ACCENT if filled < jobs else T.TEXT))
		var pips: HBoxContainer = _sel.pips
		if pips.get_child_count() != jobs or int(pips.get_meta("filled", -1)) != filled:
			for c in pips.get_children():
				pips.remove_child(c)
				c.queue_free()
			for i in jobs:
				pips.add_child(UIKit.icon("people", 16, T.OK if i < filled else Color(T.TEXT_MUTED, 0.45)))
			pips.set_meta("filled", filled)
		if kind != "mg_nest":
			_sel.status.text = tr("SEL_UNSTAFFED" if filled == 0 else ("SEL_UNDERSTAFFED" if filled < jobs else "SEL_STAFFED"))
			_sel.status.add_theme_color_override(&"font_color", T.DANGER if filled == 0 else (T.ACCENT if filled < jobs else T.OK))
	var has_prod := info.has("production") and kind in ["field", "farmhouse", "hand_pump", "water_pump", "windmill", "generator"]
	_sel.prod_row.visible = has_prod
	if has_prod:
		var v := Settings.fmt_float(float(info.production), 1)
		var key := "SEL_RATE_KW" if kind in ["windmill", "generator"] else ("SEL_RATE_WATER" if kind in ["hand_pump", "water_pump"] else "SEL_RATE_FOOD")
		_sel.prod.text = tr(key).format({"v": v})
	var has_stored := info.has("stored") and kind in ["battery", "water_tower", "warehouse"]
	_sel.stored_row.visible = has_stored
	if has_stored:
		var sv := Settings.fmt_float(float(info.stored), 0)
		if info.has("capacity"):
			sv = tr("SEL_STORED_OF").format({"v": sv, "cap": Settings.fmt_float(float(info.capacity), 0)})
		_sel.stored.text = tr("SEL_STORED_KWH" if kind == "battery" else "SEL_STORED_UNITS").format({"v": sv})
	return jobs > 0 and filled == 0


## Wall tier line, upgrade progress and the "Upgrade section to Tn" button (step 3b).
func _refresh_wall_selection(kind: String, info: Dictionary) -> void:
	var is_wall := kind == "wall" and info.has("tier")
	_sel.wall.visible = is_wall
	if not is_wall:
		_highlight_section(false)
		return
	var tier := clampi(int(info.get("tier", 1)), 1, Catalog.MAX_TIER)
	_sel.name.text = tr(Catalog.tier_name_key(tier))
	_sel.note.text = tr("SEL_NOTE_WALL_T%d" % tier)
	_sel.tier_sw.color = Catalog.tier_color(tier)
	_sel.tier_val.text = tr("SEL_TIER_VALUE").format({"tier": tier, "hp": Settings.fmt_int(Catalog.tier_hp(tier))})
	var upgrading := bool(info.get("upgrading", false))
	_sel.up_box.visible = upgrading
	if upgrading:
		var p := float(info.get("upgrade_progress", 0.0))
		_sel.up_lbl.text = tr("SEL_UPGRADING_TO").format({"tier": int(info.get("upgrade_to", tier + 1)), "p": roundi(p * 100.0)})
		_sel.up_bar.value = p
	var best := clampi(int(state.get("best_wall_tier", 1)), 1, Catalog.MAX_TIER)
	# The best researched tier, unless the player picked a lower one on the tier chips.
	var target: int = build.effective_tier()
	var btn: Button = _sel.up_btn
	var sec := _section_cells(_sel.cell, tier, best)
	var n := 0
	for c in sec:
		if not bool(c[1]):
			n += 1
	var cost := n * (Catalog.tier_cost(target) - Catalog.tier_cost(tier))
	# The core's own answer when it has one (contract changes 3b: preview_upgrade_section).
	if world.has_method("preview_upgrade_section") and target > tier:
		var pv: Dictionary = world.call("preview_upgrade_section", _sel.cell, target)
		n = (pv.get("cells", PackedVector2Array()) as PackedVector2Array).size()
		cost = int(pv.get("cost", cost))
		_sel.section = []
		for v in pv.get("cells", PackedVector2Array()):
			_sel.section.append([Vector2i(v), false])
	btn.set_meta("target", target)
	var mats: int = state.get("materials", 0)
	if tier >= Catalog.MAX_TIER:
		btn.visible = false
		_sel.up_note.text = tr("SEL_TIER_MAX")
	elif target <= tier:
		btn.visible = true
		btn.disabled = true
		btn.text = tr("SEL_UPGRADE_SECTION").format({"tier": tier + 1})
		_sel.up_note.text = tr("SEL_UPGRADE_NEEDS").format({"name": tr(Catalog.research_name_key("wall_t%d" % (tier + 1)))})
	else:
		btn.visible = true
		btn.disabled = n == 0 or cost > mats
		btn.text = tr("SEL_UPGRADE_SECTION").format({"tier": target})
		if n == 0:
			_sel.up_note.text = tr("SEL_UPGRADE_ALL_QUEUED")
		else:
			_sel.up_note.text = tr("SEL_UPGRADE_COST" if cost <= mats else "SEL_UPGRADE_COST_SHORT").format(
					{"n": n, "cost": Settings.fmt_int(cost), "short": Settings.fmt_int(cost - mats)})
	var short: bool = btn.visible and target > tier and n > 0 and cost > mats
	_sel.up_note.add_theme_color_override(&"font_color", T.DANGER if short else T.TEXT_MUTED)
	_refresh_loop_button(target, best)


## "Upgrade whole wall to Tn" (step 3c, preview_upgrade_loop): cell count, cost and the 10 %
## saving against ordering the same cells as sections. Hidden on a core without it.
func _refresh_loop_button(target: int, best: int) -> void:
	var btn: Button = _sel.loop_btn
	var note: Label = _sel.loop_note
	var has := world.has_method("preview_upgrade_loop") and best >= 2
	btn.visible = has
	note.visible = has
	if not has:
		return
	var lp := _loop_preview(_sel.cell, target)
	var n: int = lp.n
	var cost: int = lp.cost
	var saving: int = maxi(0, int(lp.full) - cost)
	var mats: int = state.get("materials", 0)
	(btn.get_meta("label") as Label).text = tr("SEL_UPGRADE_LOOP").format({"tier": target})
	btn.set_meta("target", target)
	btn.disabled = n == 0 or cost > mats
	(btn.get_meta("content") as CanvasItem).modulate.a = 0.45 if btn.disabled else 1.0
	_sel.loop_tag_l.text = tr("SEL_LOOP_DISCOUNT").format({"p": roundi(Catalog.LOOP_DISCOUNT * 100.0)})
	_sel.loop_tag.visible = n > 0
	if n == 0:
		note.text = tr("SEL_LOOP_NOTHING").format({"tier": target})
		note.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	elif cost > mats:
		note.text = tr("SEL_LOOP_COST_SHORT").format({"n": Settings.fmt_int(n), "cost": Settings.fmt_int(cost),
				"short": Settings.fmt_int(cost - mats)})
		note.add_theme_color_override(&"font_color", T.DANGER)
	else:
		note.text = tr("SEL_LOOP_COST").format({"n": Settings.fmt_int(n), "cost": Settings.fmt_int(cost),
				"saving": Settings.fmt_int(saving)})
		note.add_theme_color_override(&"font_color", T.TEXT_MUTED)


## Whole-wall preview, cached until the selection, target, queue or walls change. `full` is
## what the same cells would cost as section orders (for the saving), from each cell's tier.
func _loop_preview(cell: Vector2i, target: int) -> Dictionary:
	var sig := "%s|%d|%d|%d|%d" % [cell, target, int(state.get("upgrading", 0)), int(state.get("walls_breached", 0)),
			int(state.get("materials", 0))]
	if sig == _loop_sig:
		return _loop
	var pv: Dictionary = world.call("preview_upgrade_loop", cell, target)
	var cells: Array = []
	var full := 0
	for v in pv.get("cells", PackedVector2Array()):
		var c := Vector2i(v)
		cells.append(c)
		var t := int(world.call("get_cell_info", c).get("tier", 1))
		full += maxi(0, Catalog.tier_cost(target) - Catalog.tier_cost(t))
	_loop = {"cells": cells, "n": cells.size(), "cost": int(pv.get("cost", 0)), "full": full}
	_loop_sig = sig
	return _loop


func _highlight_loop(on: bool) -> void:
	if build == null:
		return
	if not on:
		build.highlight_cells = []
		return
	build.highlight_cells = _loop.get("cells", [])
	build.highlight_color = Catalog.tier_color(int(_sel.loop_btn.get_meta("target", 2)))


func _on_upgrade_loop() -> void:
	var cell: Vector2i = _sel.cell
	if cell.x < 0 or not world.has_method("upgrade_loop"):
		return
	var target: int = _sel.loop_btn.get_meta("target", -1)
	var before := int(state.get("materials", 0))
	var n: int = world.call("upgrade_loop", cell, target)
	if n > 0:
		var after := int(world.call("get_state").get("materials", before))
		show_toast(tr("TOAST_UPGRADE_LOOP_ORDERED").format({"n": Settings.fmt_int(n), "tier": target,
				"cost": Settings.fmt_int(before - after)}), T.OK)
	else:
		show_toast(tr("ERR_NOTHING_TO_UPGRADE"), T.DANGER)
	_loop_sig = ""
	_sel.section_sig = ""
	_highlight_loop(false)
	_on_poll()


## Connected run of same-tier wall cells through `cell` (8-neighbour, max 256), as
## [[cell, upgrading], ...]. Mirrors DPWorld.upgrade_section so the button can show the
## cell count and cost before ordering; cached until the selection or the walls change.
func _section_cells(cell: Vector2i, tier: int, best: int) -> Array:
	var sig := "%s|%d|%d|%d|%d|%d" % [cell, tier, best, int(state.get("upgrading", 0)), int(state.get("materials", 0)) / 50,
			int(state.get("walls_breached", 0))]
	if _sel.section_sig == sig:
		return _sel.section
	var seen := {cell: true}
	var todo: Array[Vector2i] = [cell]
	var out: Array = []
	while not todo.is_empty() and out.size() < 256:
		var c: Vector2i = todo.pop_front()
		var ci: Dictionary = world.call("get_cell_info", c)
		out.append([c, bool(ci.get("upgrading", false))])
		for dy in range(-1, 2):
			for dx in range(-1, 2):
				var nb := c + Vector2i(dx, dy)
				if seen.has(nb):
					continue
				seen[nb] = true
				var ni: Dictionary = world.call("get_cell_info", nb)
				if str(ni.get("structure", "")) == "wall" and int(ni.get("tier", 1)) == tier:
					todo.append(nb)
	_sel.section = out
	_sel.section_sig = sig
	return out


func _highlight_section(on: bool) -> void:
	if build == null:
		return
	if not on:
		build.highlight_cells = []
		return
	var cells: Array = []
	for c in _sel.section:
		if not bool(c[1]):
			cells.append(c[0])
	build.highlight_cells = cells
	build.highlight_color = Catalog.tier_color(int(_sel.up_btn.get_meta("target", 2)))


func _on_upgrade_section() -> void:
	var cell: Vector2i = _sel.cell
	if cell.x < 0:
		return
	var target: int = _sel.up_btn.get_meta("target", -1)
	var before := int(state.get("materials", 0))
	var n: int = world.call("upgrade_section", cell, target) if world.has_method("upgrade_section") else 0
	if n > 0:
		var after := int(world.call("get_state").get("materials", before))
		show_toast(tr("TOAST_UPGRADE_ORDERED").format({"n": n, "tier": target, "cost": Settings.fmt_int(before - after)}), T.OK)
	else:
		show_toast(tr("ERR_NOTHING_TO_UPGRADE"), T.DANGER)
	_sel.section_sig = ""
	_highlight_section(false)
	_on_poll()


## Research tent: which node it works on, at what speed.
func _refresh_tent_selection(kind: String, info: Dictionary) -> void:
	# The HQ bunker (stage 2) has research desks and works like a tent (step 3c).
	var desks := kind == "research_tent" or (kind == "command_post" and int(info.get("stage", 0)) == 2)
	_sel.res_row.visible = desks
	if not desks:
		return
	var origin: Vector2i = info.get("origin", _sel.cell)
	var text := tr("SEL_RESEARCH_IDLE")
	var col := T.TEXT_MUTED
	for a in state.get("research", []):
		if Vector2i(a.get("tent", Vector2i(-1, -1))) == origin:
			text = tr("SEL_RESEARCH_ON").format({"name": tr(Catalog.research_name_key(str(a.get("id", "")))),
					"p": roundi(float(a.get("progress", 0.0)) * 100.0), "rate": Settings.fmt_float(float(a.get("rate", 0.0)), 1)})
			col = T.TEXT
	if col == T.TEXT_MUTED and bool(state.get("research_waiting_rp", false)):
		text = tr("RESEARCH_STATE_WAITING")
		col = T.DANGER
	_sel.res_val.text = text
	_sel.res_val.add_theme_color_override(&"font_color", col)


func _on_gate_button() -> void:
	var cell: Vector2i = _sel.cell
	if cell.x >= 0:
		var open: bool = build.toggle_gate(cell)
		show_toast(tr("TOAST_GATE_OPENED" if open else "TOAST_GATE_CLOSED"))
		_refresh_selection()


func _on_demolish_selected() -> void:
	var cell: Vector2i = _sel.cell
	if cell.x >= 0 and world.call("demolish", cell):
		show_toast(tr("TOAST_DEMOLISHED"))
		build.select(Vector2i(-1, -1))


# =============================================================================
# World signals → alerts
# =============================================================================

func _on_day_started(day: int) -> void:
	tonight_horde = 0
	_alerts.push("info", "sun", ["ALERT_DAWN_TITLE", {"n": day}], ["ALERT_DAWN_BODY"], [], [], 7.0)


func _on_night_started(night: int, horde_size: int) -> void:
	tonight_horde = horde_size
	_alerts.push("danger", "horde",
			["ALERT_NIGHT_TITLE", {"n": horde_size}],
			["ALERT_NIGHT_BODY", {"night": night}],
			[["ALERT_WALKERS"], ["{n}", {"n": horde_size}]], [], 12.0)


func _on_wall_breached(cell: Vector2i) -> void:
	_alerts.push("danger", "walls", ["ALERT_BREACH_TITLE"],
			["ALERT_BREACH_BODY", {"x": cell.x, "y": cell.y}], [],
			[["ALERT_SHOW"], func() -> void: _focus_cell(cell)], 10.0)


func _on_structure_destroyed(kind: String, cell: Vector2i) -> void:
	if kind in ["wall", "gate"]:
		return  # covered by wall_breached
	_alerts.push("intel", Catalog.icon(kind),
			["ALERT_LOST_TITLE", {"name": [Catalog.name_key(kind)]}],
			["ALERT_LOST_BODY", {"x": cell.x, "y": cell.y}], [],
			[["ALERT_SHOW"], func() -> void: _focus_cell(cell)], 8.0)


func _on_out_of_ammo() -> void:
	_alerts.push("danger", "ammo", ["ALERT_NO_AMMO_TITLE"], ["ALERT_NO_AMMO_BODY"], [], [], 12.0)


func _on_out_of_fuel() -> void:
	_alerts.push("danger", "fuel", ["ALERT_NO_FUEL_TITLE"], ["ALERT_NO_FUEL_BODY"], [], [], 12.0)


func _on_survivor_arrived(p_name: String) -> void:
	var st: Dictionary = world.call("get_state")
	_alerts.push("info", "people", ["ALERT_ARRIVED_TITLE", {"name": p_name}],
			["ALERT_ARRIVED_BODY", {"n": int(st.get("survivors", 0)), "cap": int(st.get("survivors_max_housing", 0))}],
			[], [["BASE_TITLE"], func() -> void: open_base_panel()], 9.0)


func _on_survivor_left(p_name: String, reason_key: String) -> void:
	_alerts.push("intel", "people", ["ALERT_LEFT_TITLE", {"name": p_name}], [reason_key], [], [], 10.0)


func _on_survivor_died(p_name: String, cause_key: String) -> void:
	_alerts.push("danger", "people", ["ALERT_DIED_TITLE", {"name": p_name}], [cause_key], [], [], 12.0)


func _on_shortage(resource: String) -> void:
	var up := resource.to_upper()
	var title: Array = ["ALERT_SHORTAGE_%s_TITLE" % up]
	var body: Array = ["ALERT_SHORTAGE_%s_BODY" % up]
	if tr(title[0]) == title[0]:
		title = ["ALERT_SHORTAGE_TITLE", {"name": ["RES_" + up]}]
		body = ["ALERT_SHORTAGE_BODY"]
	var icon := resource if resource in ["food", "water", "ammo", "fuel", "materials", "power"] else "horde"
	_alerts.push("danger", icon, title, body, [], [], 12.0)


func _on_research_started(_id: String) -> void:
	_refresh_research_cache()


func _on_research_completed(id: String) -> void:
	_refresh_research_cache()
	var body: Array = ["ALERT_RESEARCH_DONE_BODY"]
	var tier := ResearchPanel._tier_of(id)
	if id == "hq_bunker":
		# Not a build-bar kind: point at the command post, where the upgrade button lives.
		_alerts.push("info", "bunker", ["ALERT_RESEARCH_DONE_TITLE", {"name": [Catalog.research_name_key(id)]}],
				["ALERT_RESEARCH_DONE_HQ"], [], [["ALERT_SHOW"], _show_command_post], 10.0)
		return
	if tier > 0:
		body = ["ALERT_RESEARCH_DONE_TIER", {"tier": tier}]
	else:
		for n in _tree:
			if str(n.get("id", "")) == id:
				var kinds: Array = []
				for u in n.get("unlocks", []):
					if Catalog.KINDS.has(str(u)):
						kinds.append(str(u))
				# Self-sufficiency unlocks two kinds (field + farmhouse): name both.
				if kinds.size() >= 2:
					body = ["ALERT_RESEARCH_DONE_UNLOCK_2", {"a": [Catalog.name_key(kinds[0])], "b": [Catalog.name_key(kinds[1])]}]
				elif kinds.size() == 1:
					body = ["ALERT_RESEARCH_DONE_UNLOCK", {"name": [Catalog.name_key(kinds[0])]}]
	_alerts.push("info", "research", ["ALERT_RESEARCH_DONE_TITLE", {"name": [Catalog.research_name_key(id)]}],
			body, [], [["RESEARCH_TITLE"], func() -> void: open_research_panel()], 9.0)


func _on_researcher_promoted(p_name: String, skill: int) -> void:
	var key: String = Catalog.SKILLS[clampi(skill, 0, Catalog.SKILLS.size() - 1)]
	_alerts.push("info", "people", ["ALERT_PROMOTED_TITLE", {"name": p_name, "skill": [key]}],
			["ALERT_PROMOTED_BODY_%d" % clampi(skill, 1, 2)], [], [["BASE_TITLE"], func() -> void: open_base_panel()], 8.0)


func _show_command_post() -> void:
	var cp: Vector2i = world.call("get_command_post_cell") if world.has_method("get_command_post_cell") else Vector2i(-1, -1)
	if cp.x < 0:
		return
	close_base_panel()
	close_research_panel()
	build.set_tool("")
	_focus_cell(cp)
	build.select(cp)


func _on_hq_completed() -> void:
	_alerts.push("info", "bunker", ["ALERT_HQ_DONE_TITLE"], ["ALERT_HQ_DONE_BODY"], [],
			[["ALERT_SHOW"], _show_command_post], 12.0)


## Supply helicopter (step 3c): inbound is "intel" (Sodium) because the rotors are loud; the side
## figure says how loud, in the same "+40" form as the loudest-sources list.
## The body counts down from supply.eta_s on every poll (_refresh_supply_alert) and the alert goes
## once the helicopter is down (phase "landed"), so it never says "Lands in 17 s" after delivery.
func _on_supply_inbound(eta_seconds: float) -> void:
	_alerts.dismiss(_supply_alert)
	_supply_alert_s = maxi(1, roundi(eta_seconds))
	# Long ttl: the countdown dismisses it; the ttl only guards against a missed phase change.
	_supply_alert = _alerts.push("intel", "helicopter", ["ALERT_SUPPLY_INBOUND_TITLE"],
			["ALERT_SUPPLY_INBOUND_BODY", {"s": _supply_alert_s}],
			[["ALERT_NOISE"], ["+{n}", {"n": 40}]], [], 300.0)


func _refresh_supply_alert(sup: Variant) -> void:
	if _supply_alert == null:
		return
	if not is_instance_valid(_supply_alert) or _supply_alert.is_queued_for_deletion():
		_supply_alert = null
		return
	var phase := str(sup.get("phase", "")) if sup is Dictionary else ""
	var waiting: bool = sup is Dictionary and bool(sup.get("inbound", false)) and (phase == "idle" or phase == "inbound")
	if not waiting:
		_alerts.dismiss(_supply_alert)
		_supply_alert = null
		return
	var n := maxi(1, ceili(float(sup.get("eta_s", 0.0))))
	if n != _supply_alert_s:
		_supply_alert_s = n
		_alerts.set_body(_supply_alert, ["ALERT_SUPPLY_INBOUND_BODY", {"s": n}])


func _on_supply_delivered(food: float, ammo: int, fuel: float) -> void:
	var st: Dictionary = world.call("get_state")
	# Less than the contract amounts means storage was full: say so, or the numbers look wrong.
	var full := food + 0.05 < float(st.get("survivors", 0)) * 1.5 or ammo < 600 or fuel + 0.05 < 40.0
	var f: Variant = roundi(food) if is_equal_approx(food, roundf(food)) else Settings.fmt_float(food, 1)
	# Only what actually came in: "+0 L fuel" reads like a bug.
	var parts := []
	if food > 0.05:
		parts.append(["ALERT_SUPPLY_PART_FOOD", {"n": f}])
	if ammo > 0:
		parts.append(["ALERT_SUPPLY_PART_AMMO", {"n": ammo}])
	if fuel > 0.05:
		parts.append(["ALERT_SUPPLY_PART_FUEL", {"n": roundi(fuel)}])
	var body: Array = ["ALERT_SUPPLY_DONE_NOTHING"]
	if not parts.is_empty():
		var list_args := {}
		for i in parts.size():
			list_args[["a", "b", "c"][i]] = parts[i]
		var list := ["ALERT_SUPPLY_LIST_%d" % parts.size(), list_args]
		body = ["ALERT_SUPPLY_DONE_BODY_FULL" if full else "ALERT_SUPPLY_DONE_BODY", {"list": list}]
	_alerts.push("info", "helicopter", ["ALERT_SUPPLY_DONE_TITLE"], body, [], [], 10.0)


## Dawn points (step 3b): one toast under the research cell collects the gains that arrive
## together (night survived + no breach), then fades.
func _on_points_earned(rp: float, cp: float, reason_key: String) -> void:
	if _ptoast_tween and _ptoast_tween.is_valid():
		_ptoast_tween.kill()
	if not _ptoast.visible:
		for c in _ptoast_lines.get_children():
			_ptoast_lines.remove_child(c)
			c.queue_free()
	var row := UIKit.hbox(10)
	var why := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	why.text = tr(reason_key)
	why.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.add_child(why)
	var a := UIKit.value_label("HudStrong", T.ACCENT)
	a.text = tr("POINTS_GAIN_RP").format({"n": Settings.fmt_float(rp, 0 if is_equal_approx(rp, roundf(rp)) else 1)})
	row.add_child(a)
	var b := UIKit.value_label("HudStrong", T.TEXT)
	b.text = tr("POINTS_GAIN_CP").format({"n": Settings.fmt_float(cp, 0 if is_equal_approx(cp, roundf(cp)) else 1)})
	row.add_child(b)
	_ptoast_lines.add_child(row)
	_ptoast.visible = true
	_ptoast.modulate.a = 1.0
	_ptoast.reset_size()
	_place_points_toast()
	_ptoast_tween = create_tween()
	_ptoast_tween.tween_interval(6.0)
	if UIKit.motion_ok():
		_ptoast_tween.tween_property(_ptoast, "modulate:a", 0.0, T.DUR_SLOW)
	_ptoast_tween.tween_callback(func() -> void: _ptoast.visible = false)


func _build_points_toast() -> void:
	_ptoast = UIKit.plate()
	_ptoast.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_ptoast.visible = false
	var v := UIKit.vbox(6)
	var head := UIKit.hbox(8)
	head.add_child(UIKit.icon("research", 18, T.ACCENT))
	head.add_child(UIKit.label("POINTS_TITLE", "HudTitle"))
	v.add_child(head)
	_ptoast_lines = UIKit.vbox(4)
	v.add_child(_ptoast_lines)
	_ptoast.add_child(v)
	_ptoast.custom_minimum_size = Vector2(300, 0)
	add_child(_ptoast)


## Under the research cell, left edges aligned, kept on screen.
func _place_points_toast() -> void:
	var b: Control = _points.button
	var r := b.get_global_rect()
	var x := clampf(r.position.x, 8.0, get_viewport_rect().size.x - _ptoast.size.x - 8.0)
	_ptoast.position = Vector2(x, r.end.y + 10.0)


func _focus_cell(cell: Vector2i) -> void:
	if rig and world:
		rig.focus_on(world.call("cell_to_world", cell))


func _set_lang_tooltips() -> void:
	_lang_seg.tooltip_text = tr("MENU_LANGUAGE")
	for b in _lang_seg.get_children():
		b.tooltip_text = tr("MENU_LANGUAGE")


func _on_locale_changed() -> void:
	UIKit.set_segmented(_lang_seg, Settings.locale)
	_set_lang_tooltips()
	_alerts.retranslate()
	var tips := ["HUD_SPEED_PAUSE_TOOLTIP", "HUD_SPEED_1_TOOLTIP", "HUD_SPEED_2_TOOLTIP", "HUD_SPEED_3_TOOLTIP"]
	for i in _speed_seg.get_child_count():
		_speed_seg.get_child(i).tooltip_text = tr(tips[i])
	_on_tool_changed(build.tool if build else "")
	_on_poll()
	if _ptoast.visible:
		_ptoast.visible = false  # its lines were built in the old language
