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

const TOOL_DEFS := [
	# [tool, name key, icon, hotkey]
	["wall", "STRUCT_WALL", "walls", "1"],
	["gate", "STRUCT_GATE", "gate", "2"],
	["mg_nest", "STRUCT_MG_NEST", "mg_nest", "3"],
	["generator", "STRUCT_GENERATOR", "generator", "4"],
	["pole", "STRUCT_POLE", "pole", "5"],
	["demolish", "TOOL_DEMOLISH", "demolish", "X"],
]
## Fallback costs for the tiles, from ARCHITECTURE.md. The live cost comes from can_place().
const TOOL_COSTS := {"wall": 5, "gate": 20, "mg_nest": 80, "generator": 60, "pole": 4}
const STRUCT_KEYS := {
	"wall": "STRUCT_WALL", "gate": "STRUCT_GATE", "mg_nest": "STRUCT_MG_NEST",
	"generator": "STRUCT_GENERATOR", "pole": "STRUCT_POLE", "command_post": "STRUCT_COMMAND_POST",
}
const STRUCT_ICONS := {
	"wall": "walls", "gate": "gate", "mg_nest": "mg_nest", "generator": "generator",
	"pole": "pole", "command_post": "flag",
}
const TOOL_HINTS := {
	"wall": "HINT_WALL", "gate": "HINT_GATE", "mg_nest": "HINT_MG_NEST",
	"generator": "HINT_GENERATOR", "pole": "HINT_POLE", "demolish": "HINT_DEMOLISH",
}
const LOW_FUEL := 60.0
const LOW_AMMO := 400

var world: Node
var build: Node     # build_controller.gd
var rig: Node3D     # camera_rig.gd
var state := {}
var tonight_horde := 0

var _res := {}       # name -> {icon, value, small}
var _clock := {}
var _noise := {}
var _horde := {}
var _tiles := {}     # tool -> {button, cost}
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
var _poll := Timer.new()


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_build_top_bar()
	_build_noise_panel()
	_build_alerts()
	_build_selection_panel()
	_build_build_bar()
	_build_speed()
	_build_cursor_tip()
	_build_toast()
	_poll.wait_time = 0.1
	_poll.timeout.connect(_on_poll)
	add_child(_poll)
	Settings.locale_changed.connect(func(_l: String) -> void: _on_locale_changed())


func setup(p_world: Node, p_build: Node, p_rig: Node3D) -> void:
	world = p_world
	build = p_build
	rig = p_rig
	for sig in ["day_started", "night_started", "wall_breached", "structure_destroyed", "out_of_ammo", "out_of_fuel"]:
		if world.has_signal(sig):
			world.connect(sig, Callable(self, "_on_" + sig))
	build.tool_changed.connect(_on_tool_changed)
	build.preview_changed.connect(_on_preview_changed)
	build.selection_changed.connect(_on_selection_changed)
	build.action_result.connect(_on_action_result)
	_poll.start()
	_on_poll()


func reset() -> void:
	tonight_horde = 0
	# new_game() turns auto repair back on in the core.
	_repair_btn.set_pressed_no_signal(true)
	_alerts.clear_all()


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

	_res.materials = _res_cell(row, "materials", "RES_MATERIALS")
	_res.fuel = _res_cell(row, "fuel", "RES_FUEL")
	_res.ammo = _res_cell(row, "ammo", "RES_AMMO")
	_res.power = _res_cell(row, "power", "RES_POWER")
	_res.walkers = _res_cell(row, "horde", "RES_WALKERS")
	_res.killed = _res_cell(row, "kills", "RES_KILLED")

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


func _res_cell(row: HBoxContainer, icon_name: String, caption_key: String) -> Dictionary:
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
	vrow.add_child(small)
	col.add_child(vrow)
	cell.add_child(col)
	var m := UIKit.margin(cell, 16, 0, 18, 0)
	m.custom_minimum_size = Vector2(118, 0)
	row.add_child(m)
	row.add_child(VSeparator.new())
	return {"icon": ic, "value": val, "small": small}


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
	row.add_child(UIKit.margin(cell, 20, 8, 22, 4))
	_clock = {"icon": ic, "phase": phase, "time": time, "bar": bar, "until": until}


func _build_noise_cell(row: HBoxContainer) -> void:
	var col := UIKit.vbox(6)
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	col.custom_minimum_size = Vector2(290, 0)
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
	var wrap := UIKit.margin(col, 18, 0, 18, 0)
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
			"note": note, "auto": auto, "gate": gate_btn, "rotate": rot_btn, "demolish": demo, "cell": Vector2i(-1, -1), "info": {}}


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
	_hint_label = UIKit.value_label("BodyMuted")
	_hint_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_hint_label.clip_text = true
	head.add_child(_hint_label)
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
	_repair_btn = UIKit.button("HUD_AUTO_REPAIR", "ButtonSeg", "walls")
	_repair_btn.toggle_mode = true
	_repair_btn.button_pressed = true # core default: on
	_repair_btn.focus_mode = Control.FOCUS_NONE
	_repair_btn.tooltip_text = "HUD_AUTO_REPAIR_TOOLTIP"
	_repair_btn.toggled.connect(func(on: bool) -> void: world.call("set_auto_repair", on))
	head.add_child(_repair_btn)
	v.add_child(head)

	var tiles := UIKit.hbox(8)
	for def in TOOL_DEFS:
		tiles.add_child(_make_tile(def))
	v.add_child(tiles)


func _make_tile(def: Array) -> Button:
	var tool: String = def[0]
	var b := Button.new()
	b.theme_type_variation = "BuildTile"
	b.toggle_mode = true
	b.focus_mode = Control.FOCUS_NONE
	b.custom_minimum_size = Vector2(124, 100)
	b.tooltip_text = TOOL_HINTS[tool]
	b.pressed.connect(func() -> void: build.set_tool(tool))

	var m := UIKit.margin(UIKit.vbox(0), 10, 8, 10, 9)
	m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	b.add_child(m)
	var v: VBoxContainer = m.get_child(0)
	var art := UIKit.icon(def[2], 40, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	art.size_flags_vertical = Control.SIZE_EXPAND_FILL
	v.add_child(art)
	var name := UIKit.label(def[1], "HudLabel")
	name.clip_text = true
	v.add_child(name)
	var cost_row := UIKit.hbox(4)
	var cost: Label
	if tool == "demolish":
		cost = UIKit.label("HUD_REFUND_HALF", "HudCaption")
	else:
		cost_row.add_child(UIKit.icon("materials", 12))
		cost = UIKit.value_label("HudCaption")
		cost.text = Settings.fmt_int(TOOL_COSTS[tool])
	cost_row.add_child(cost)
	v.add_child(cost_row)

	var chip := UIKit.key_chip(def[3])
	b.add_child(chip)
	chip.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT, Control.PRESET_MODE_MINSIZE, 6)
	_tiles[tool] = {"button": b, "cost": cost, "art": art}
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
	_tip_labels = {"name": name, "count": count, "cost": cost, "cost_row": cost_row, "reason": reason, "keys": keys}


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


func show_toast(text: String, color := T.TEXT) -> void:
	_toast_label.text = text
	_toast_label.add_theme_color_override(&"font_color", color)
	_toast.visible = true
	_toast.modulate.a = 1.0
	_toast.reset_size()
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
	_refresh_top_bar()
	_refresh_noise()
	_refresh_selection()
	_refresh_affordability()
	UIKit.set_segmented(_speed_seg, float(state.get("time_scale", 1.0)))
	# P toggles the overlay in the build controller: keep the button in step.
	if build:
		_overlay_btn.set_pressed_no_signal(build.power_overlay or build.tool in ["generator", "pole"])


func _refresh_top_bar() -> void:
	var s := state
	_set_res(_res.materials, Settings.fmt_int(int(s.get("materials", 0))), "", false)
	var fuel: float = s.get("fuel", 0.0)
	_set_res(_res.fuel, Settings.fmt_int(roundi(fuel)), " " + tr("UNIT_LITRE"), fuel < LOW_FUEL)
	var ammo: int = s.get("ammo", 0)
	_set_res(_res.ammo, Settings.fmt_int(ammo), "", ammo < LOW_AMMO)
	var prod: float = s.get("power_produced", 0.0)
	var dem: float = s.get("power_demand", 0.0)
	_set_res(_res.power, Settings.fmt_float(dem, 0), "/" + Settings.fmt_float(prod, 0) + " " + tr("UNIT_KW"), dem > prod + 0.01)
	var alive: int = s.get("zombies_alive", 0)
	_set_res(_res.walkers, Settings.fmt_int(alive), "", false)
	_res.walkers.icon.modulate = T.DANGER if alive > 0 else T.TEXT_MUTED
	_set_res(_res.killed, Settings.fmt_int(int(s.get("zombies_killed", 0))), "", false)
	var repairing: int = s.get("repairing", 0)
	_repair_label.visible = repairing > 0
	_repair_label.text = tr("HUD_REPAIRING").format({"n": repairing})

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
	var day: int = state.get("day", 1)
	if night:
		_horde.title.text = tr("HUD_HORDE_TONIGHT")
		_horde.night.text = tr("HUD_NIGHT_N").format({"n": day})
		var alive: int = state.get("zombies_alive", 0)
		_horde.count.text = Settings.fmt_int(alive)
		_horde.count.add_theme_color_override(&"font_color", T.DANGER if alive > 0 else T.OK)
		_horde.trend.text = tr("HUD_HORDE_REMAINING").format({"n": Settings.fmt_int(tonight_horde)}) if tonight_horde > 0 else tr("HUD_HOLD_THE_LINE")
	else:
		_horde.title.text = tr("HUD_NEXT_HORDE")
		_horde.night.text = tr("HUD_NIGHT_N").format({"n": day})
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
	return "noise"


func _noise_source_name(kind: String) -> String:
	var key := "NOISE_SRC_" + kind.to_upper()
	var t := tr(key)
	return kind.capitalize() if t == key else t


func _refresh_affordability() -> void:
	var mats: int = state.get("materials", 0)
	for tool in TOOL_COSTS:
		var cost: int = TOOL_COSTS[tool]
		var lbl: Label = _tiles[tool].cost
		lbl.text = Settings.fmt_int(cost)
		lbl.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT_MUTED)


# =============================================================================
# Build tool feedback
# =============================================================================

func _on_tool_changed(tool: String) -> void:
	for t in _tiles:
		var b: Button = _tiles[t].button
		b.set_pressed_no_signal(t == tool)
		_tiles[t].art.modulate = T.ACCENT if t == tool else T.TEXT
	_hint_label.text = tr(TOOL_HINTS[tool]) if tool != "" else tr("HUD_BUILD_IDLE")
	if tool in ["generator", "pole"]:
		_overlay_btn.set_pressed_no_signal(true)
	else:
		_overlay_btn.set_pressed_no_signal(build.power_overlay)
	_tip.visible = false


func _on_preview_changed(info: Dictionary) -> void:
	if build.tool == "" or info.get("offmap", false):
		_tip.visible = false
		return
	var tool := str(info.get("tool", ""))
	var name_key: String = STRUCT_KEYS.get(tool, "TOOL_DEMOLISH")
	if tool == "demolish" and str(info.get("structure", "")) == "command_post":
		_tip_labels.name.text = tr("STRUCT_COMMAND_POST")
	elif tool == "demolish" and str(info.get("structure", "")) != "":
		_tip_labels.name.text = tr("TIP_DEMOLISH_X").format({"name": tr(STRUCT_KEYS.get(info.structure, "STRUCT_WALL"))})
	else:
		_tip_labels.name.text = tr(name_key)
	var count: int = info.get("count", 1)
	_tip_labels.count.text = tr("TIP_CELLS").format({"n": count}) if tool == "wall" and count > 1 else ""
	var cost: int = info.get("cost", 0)
	_tip_labels.cost_row.visible = tool != "demolish"
	_tip_labels.cost.text = Settings.fmt_int(cost)
	var mats: int = state.get("materials", 0)
	_tip_labels.cost.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT)
	var reason := str(info.get("reason", ""))
	if not info.get("valid", false) and reason != "":
		var txt := tr(reason)
		if reason == "ERR_NO_MATERIALS":
			txt = tr("ERR_NO_MATERIALS_NEED").format({"n": Settings.fmt_int(maxi(0, cost - mats))})
		_tip_labels.reason.text = txt
		_tip_labels.reason.visible = true
	else:
		_tip_labels.reason.visible = false
	# Gates follow the wall they sit on, so R does nothing there: no rotate hint.
	_tip_labels.keys.visible = tool in ["mg_nest", "generator"]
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
	var offsets := [Vector2(22, 20), Vector2(22, -sz.y - 14), Vector2(-sz.x - 18, 20), Vector2(-sz.x - 18, -sz.y - 14)]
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


func _on_action_result(r: Dictionary) -> void:
	var key := str(r.get("key", ""))
	if r.get("ok", false):
		if key == "TOAST_BUILT":
			show_toast(tr(key).format({"n": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		else:
			show_toast(tr(key), T.TEXT)
	else:
		show_toast(tr(key), T.DANGER)
	_on_poll()


# =============================================================================
# Selection
# =============================================================================

func _on_selection_changed(cell: Vector2i, info: Dictionary) -> void:
	_sel.cell = cell
	_sel.info = info
	_sel.panel.visible = cell.x >= 0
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
	_sel.art.texture = UIKit.icon_texture(STRUCT_ICONS.get(kind, "walls"), true)
	_sel.name.text = tr(STRUCT_KEYS.get(kind, "STRUCT_WALL"))
	_sel.grid.text = tr("SEL_GRID").format({"x": cell.x, "y": cell.y})
	var powered: bool = info.get("powered", false)
	var needs_power := kind in ["mg_nest", "gate", "pole"]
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
	_alerts.push("intel", STRUCT_ICONS.get(kind, "horde"),
			["ALERT_LOST_TITLE", {"name": [STRUCT_KEYS.get(kind, "STRUCT_WALL")]}],
			["ALERT_LOST_BODY", {"x": cell.x, "y": cell.y}], [],
			[["ALERT_SHOW"], func() -> void: _focus_cell(cell)], 8.0)


func _on_out_of_ammo() -> void:
	_alerts.push("danger", "ammo", ["ALERT_NO_AMMO_TITLE"], ["ALERT_NO_AMMO_BODY"], [], [], 12.0)


func _on_out_of_fuel() -> void:
	_alerts.push("danger", "fuel", ["ALERT_NO_FUEL_TITLE"], ["ALERT_NO_FUEL_BODY"], [], [], 12.0)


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
