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
const CommandPanel := preload("res://ui/command_panel.gd")
const Minimap := preload("res://ui/minimap.gd")
## Bottom-left overview map; the left panels and the selection panel end above it.
const MINIMAP_BOTTOM := -24.0 - 232.0 - 12.0 - 16.0
const IntelSelection := preload("res://ui/intel_selection.gd")
const LevelSelection := preload("res://ui/level_selection.gd")
const ContactsList := preload("res://ui/contacts_list.gd")
const VehicleSelection := preload("res://ui/vehicle_selection.gd")
const VehicleSection := preload("res://ui/vehicle_section.gd")
const ArtillerySelection := preload("res://ui/artillery_selection.gd")
const HeliSelection := preload("res://ui/heli_selection.gd")
const GunshipSelection := preload("res://ui/gunship_selection.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

## Power draw of consumer kinds, for the tile caption (contract values).
const POWER_USE := {"water_pump": 3, "barracks": 2, "ciws": 8, "motion_sensor": 0.2}
const LOW_FUEL := 60.0
const LOW_AMMO := 400
## 118 (was 124) plus BAR_SHIFT: the eight-slot bar must clear the left panels (selection panel 24..404,
## command panel 24..464) and the speed plate on the right; before, it covered the selection panel's
## lowest rows (artillery: rounds and Cease fire were under it).
const TILE_W := 118
## The build bar sits this far right of the screen centre, centred between the left panels and the speed plate.
const BAR_SHIFT := 92
const TILE_SLOTS := 8  # Base has eight tools since trenches (seven since forest clearing, Roads six)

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
var _build_shift := 0.0  # px the build bar is slid right to clear the selection panel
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
# Step 3d.
var _command: PanelContainer
var _points_hover := ""      # "rp" / "cp" half of the top-bar points cell under the mouse
var _troop_alert: Control    # live "Lands in N s" requisition alert
var _base_selecting := false  # true while the base panel's "show" selects a cell (keeps it open)
var _troop_alert_s := -1
# Step 3e.
var _intel_sel: VBoxContainer     # intel_selection.gd inside the selection panel
var _level_sel: VBoxContainer     # level_selection.gd (building levels) inside the selection panel
var _contacts: PanelContainer     # contacts_list.gd under the alerts
var _mine_row: VBoxContainer      # lay / re-arm / clear switch over the build tiles
var _mine_btns := {}
var _mine_detail: Label
# Forest clearing and trenches: mark / cancel switch over the build tiles, one per tool group
# ("clear_forest" / "trench" -> {row: VBoxContainer, btns: {tool: Button}, detail: Label}).
var _rect_rows := {}
var _clear_label: Label           # "Felling forest: N cells" caption in the build bar head
var _trench_label: Label          # "Trenches: N to dig · M trapped" caption in the build bar head
var _roaming_watch := false       # a roaming horde spawned and has not been spotted yet
# Mine blasts within 10 s / 15 m share one alert (chain reactions send one signal per blast).
var _blast_alert: Variant = null
var _blast_pos := Vector3.ZERO
var _blast_t := -100.0
var _blast_n := 0
var _blast_kills := 0
# Step 3f: vehicles.
var _veh_sel: VBoxContainer       # vehicle_selection.gd (garage / hangar bays) in the selection panel
var _arty_sel: VBoxContainer      # artillery_selection.gd (mortar pit / howitzer) in the selection panel
var _heli_sel: VBoxContainer      # heli_selection.gd (helipad + attack helicopter) in the selection panel
var _gs_sel: VBoxContainer        # gunship_selection.gd (airstrip + Spectre gunship) in the selection panel
var _veh_seen := {}               # vehicle id -> {name, kind, pos, fuel_ok} from the last poll


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_build_top_bar()
	_build_noise_panel()
	_build_alerts()
	_build_contacts()
	_build_minimap()
	_build_selection_panel()
	_build_build_bar()
	_build_speed()
	_build_power_panel()
	_build_base_panel()
	_build_research_panel()
	_build_command_panel()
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
	for sig in ["day_started", "night_started", "wall_breached", "structure_destroyed", "out_of_ammo", "out_of_fuel", "power_short",
			"survivor_arrived", "survivor_left", "survivor_died", "shortage", "survivor_turned_away",
			"research_started", "research_completed", "points_earned", "researcher_promoted",
			"hq_completed", "supply_inbound", "supply_delivered", "supply_rating_up",
			"requisition_inbound", "squad_arrived", "soldier_lost", "turret_alert", "squad_promoted",
			"sensor_alert", "mine_blast", "drone_report", "roaming_horde_spawned", "aerostat_arrived",
			"vehicle_arrived", "vehicle_lost", "vehicle_order_done", "station_claimed", "fuel_run_ended", "outpost_up", "outpost_found",
			"coal_plant_taken", "coal_plant_lost", "pylon_repaired",
			"air_support_inbound", "decoy_dropped", "bomb_dropped", "jet_strike", "clearing_done", "trench_dug",
			"fire_mission_done", "heli_arrived", "heli_order_done", "gunship_arrived", "gunship_done"]:
		if world.has_signal(sig):
			world.connect(sig, Callable(self, "_on_" + sig))
	build.tool_changed.connect(_on_tool_changed)
	build.preview_changed.connect(_on_preview_changed)
	build.selection_changed.connect(_on_selection_changed)
	build.action_result.connect(_on_action_result)
	build.category_changed.connect(_on_category_changed)
	build.tier_changed.connect(func(_t: int) -> void: _refresh_tier_row())
	build.squad_selected.connect(_on_squad_selected)
	_minimap.setup(world, build, rig)
	build.vehicle_selected.connect(_on_vehicle_selected)
	_veh_sel.world = world
	_veh_sel.build = build
	_veh_sel.hud = self
	_base.world = world
	_research.world = world
	_command.world = world
	_command.build = build
	_power.world = world
	_power.rig = rig
	_intel_sel.world = world
	_intel_sel.build = build
	_intel_sel.hud = self
	_arty_sel.world = world
	_arty_sel.build = build
	_arty_sel.hud = self
	_level_sel.world = world
	_level_sel.hud = self
	_heli_sel.world = world
	_heli_sel.build = build
	_heli_sel.hud = self
	_gs_sel.world = world
	_gs_sel.build = build
	_gs_sel.hud = self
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
	close_command_panel()
	_troop_alert = null
	_roaming_watch = false
	_veh_seen.clear()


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


## Research cell (step 3b): RP and CP side by side. RP leads in Sodium because it is what the
## player spends in the research panel (T). Step 3d: the cell is split in two click targets
## without getting wider (the bar must fit 1920 px in Dutch): the RP half opens research, the
## CP half opens the command panel (C). Each half has its own hover and "open" highlight.
func _build_points_cell(row: HBoxContainer) -> void:
	var b := Button.new()
	b.theme_type_variation = "ButtonRow"
	b.focus_mode = Control.FOCUS_NONE
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	# The halves draw their own hover / open state; the button itself stays flat.
	var flat: StyleBox = get_theme_stylebox(&"normal", "ButtonRow")
	for st in ["hover", "pressed", "hover_pressed"]:
		b.add_theme_stylebox_override(st, flat)
	b.pressed.connect(_on_points_pressed)
	b.gui_input.connect(func(e: InputEvent) -> void:
		if e is InputEventMouseMotion:
			_set_points_hover(_points_half((e as InputEventMouseMotion).position.x)))
	b.mouse_exited.connect(func() -> void: _set_points_hover(""))
	var hls := {}
	for k in ["rp", "cp"]:
		var hl := Panel.new()
		hl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		var hsb := StyleBoxFlat.new()
		hsb.bg_color = T.SURFACE_HOVER
		hsb.border_color = T.ACCENT
		hl.add_theme_stylebox_override(&"panel", hsb)
		hl.visible = false
		b.add_child(hl)
		hls[k] = hl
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
	var cp_part := UIKit.margin(UIKit.icon("command", 14, T.TEXT_MUTED), 10, 0, 2, 0)
	vrow.add_child(cp_part)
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
	_points = {"button": b, "cell": m, "rp": rp, "rp_u": rp_u, "cp": cp, "cp_u": cp_u, "sep": sep,
			"cp_part": cp_part, "hl": hls}
	rp_u.text = tr("UNIT_RP")
	cp_u.text = tr("UNIT_CP")
	b.resized.connect(_layout_points_hl)


## X (button-local) where the CP half starts: the middle of the gap before the CP icon.
func _points_split() -> float:
	var b: Control = _points.button
	var part: Control = _points.cp_part
	return part.global_position.x + 5.0 - b.global_position.x


func _points_half(x: float) -> String:
	if not world or not world.has_method("get_requisitions"):
		return "rp"  # no command panel on this core: the whole cell opens research
	return "cp" if x >= _points_split() else "rp"


func _set_points_hover(half: String) -> void:
	_points_hover = half
	var b: Button = _points.button
	b.tooltip_text = _points_tip(half)
	_layout_points_hl()


func _on_points_pressed() -> void:
	var half := _points_half((_points.button as Control).get_local_mouse_position().x)
	if half == "cp":
		toggle_command_panel()
	else:
		toggle_research_panel()


## Positions the two highlight plates and shows the hovered half and the half whose panel is
## open (with a Sodium underline, like an open tab).
func _layout_points_hl() -> void:
	if _points.is_empty():
		return
	var b: Control = _points.button
	var split := clampf(_points_split(), 0.0, b.size.x)
	var open := {"rp": _research != null and _research.visible, "cp": _command != null and _command.visible}
	for k in ["rp", "cp"]:
		var hl: Panel = _points.hl[k]
		hl.position = Vector2(0.0 if k == "rp" else split, 0.0)
		hl.size = Vector2(split if k == "rp" else b.size.x - split, b.size.y)
		hl.visible = _points_hover == k or open[k]
		var hsb: StyleBoxFlat = hl.get_theme_stylebox(&"panel")
		hsb.border_width_bottom = 2 if open[k] else 0
		hsb.bg_color = T.SURFACE_HOVER if (_points_hover == k or open[k]) else Color.TRANSPARENT


func _points_tip(half: String) -> String:
	var s := state
	if half == "cp":
		return tr("TIP_POINTS_CP").format({"cp": Settings.fmt_int(floori(float(s.get("cp", 0.0)))),
				"n": Settings.fmt_int(int(s.get("squads", 0)))})
	var tip := tr("TIP_POINTS").format({"rp": Settings.fmt_int(floori(float(s.get("rp", 0.0)))),
			"cp": Settings.fmt_int(floori(float(s.get("cp", 0.0))))})
	var active: Array = s.get("research", [])
	if not active.is_empty():
		var a: Dictionary = active[0]
		tip += "\n" + tr("TIP_POINTS_ACTIVE").format({"name": tr(Catalog.research_name_key(str(a.get("id", "")))),
				"p": roundi(float(a.get("progress", 0.0)) * 100.0)})
	elif bool(s.get("research_waiting_rp", false)):
		tip += "\n" + tr("RESEARCH_STATE_WAITING")
	return tip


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
			"food": Settings.fmt_float(food, 0 if is_equal_approx(food, roundf(food)) else 1), "where": where,
			"ammo": Settings.fmt_int(int(s.get("supply_ammo_today", 600))),
			"fuel": Settings.fmt_int(roundi(float(s.get("supply_fuel_today", 60.0))))}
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
	_build_creative(v)
	_horde = {"title": title, "night": night, "count": count, "unit": walkers, "trend": trend, "rows": src_rows, "empty": empty}


## Creative mode: hordes on or off, send one, clear the map, skip to night or day. Under the horde panel.
const CREATIVE_HORDES := [100, 500, 2000]
const CREATIVE_HORDE_MAX := 5000  # core CREATIVE_HORDE_MAX
var _creative := {}


func _build_creative(v: VBoxContainer) -> void:
	var box := UIKit.vbox(8)
	box.visible = false
	v.add_child(box)
	box.add_child(HSeparator.new())
	box.add_child(UIKit.label("CREATIVE_TITLE", "HudCaption", T.ACCENT))
	var hordes := CheckButton.new()
	hordes.text = "CREATIVE_HORDES"
	hordes.tooltip_text = "CREATIVE_HORDES_TIP"
	hordes.focus_mode = Control.FOCUS_NONE
	hordes.toggled.connect(func(on: bool) -> void:
		world.call("set_creative_hordes", on)
		_on_poll())
	box.add_child(hordes)
	box.add_child(UIKit.label("CREATIVE_SEND", "HudCaption"))
	var send := UIKit.hbox(6)
	var sizes: Array[Button] = []
	for n: int in CREATIVE_HORDES:
		var b := UIKit.button("")
		b.focus_mode = Control.FOCUS_NONE
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.pressed.connect(func() -> void:
			var sent: int = world.call("creative_horde", n)
			show_toast(tr("CREATIVE_SENT" if sent > 0 else "CREATIVE_FULL").format({"n": Settings.fmt_int(sent)}))
			_on_poll())
		send.add_child(b)
		sizes.append(b)
	box.add_child(send)
	var clear := UIKit.button("CREATIVE_CLEAR")
	clear.focus_mode = Control.FOCUS_NONE
	clear.pressed.connect(func() -> void:
		show_toast(tr("CREATIVE_CLEARED").format({"n": Settings.fmt_int(int(world.call("creative_clear_dead")))}))
		_on_poll())
	box.add_child(clear)
	var skip := UIKit.button("CREATIVE_TO_NIGHT")
	skip.focus_mode = Control.FOCUS_NONE
	skip.pressed.connect(func() -> void:
		world.call("skip_to_day" if bool(state.get("is_night", false)) else "skip_to_night"))
	box.add_child(skip)
	_creative = {"box": box, "hordes": hordes, "sizes": sizes, "skip": skip}


func _refresh_creative() -> void:
	var on := bool(state.get("creative", false))
	_creative.box.visible = on
	if not on:
		return
	# Sent by day or left from the night: what is out there comes before tonight's forecast.
	var out: int = maxi(0, int(state.get("horde_remaining", 0)) - int(state.get("zombies_garrison", 0)))
	if out > 0:
		_horde.title.text = tr("CREATIVE_ON_MAP")
		_horde.count.text = Settings.fmt_int(out)
		_horde.count.add_theme_color_override(&"font_color", T.DANGER)
		_horde.trend.text = tr("CREATIVE_ON_MAP_NOTE")
	_creative.hordes.set_pressed_no_signal(bool(state.get("hordes_on", false)))
	for i in CREATIVE_HORDES.size():
		var b: Button = _creative.sizes[i]
		b.text = Settings.fmt_int(CREATIVE_HORDES[i])
		b.tooltip_text = tr("CREATIVE_SEND_TIP").format({"n": b.text, "max": Settings.fmt_int(CREATIVE_HORDE_MAX)})
	_creative.skip.text = "CREATIVE_TO_DAY" if bool(state.get("is_night", false)) else "CREATIVE_TO_NIGHT"
	for k in ["food", "water", "ammo", "fuel", "materials"]:
		_set_res(_res[k], "∞", "", false)
		_res[k].wrap.tooltip_text = tr("CREATIVE_STOCK_TIP")
	for k in ["food", "water"]:
		_res[k].arrow.rate = 0.0
	_res.survivors.small.text = ""


# =============================================================================
# Alerts (left column)
# =============================================================================

func _build_alerts() -> void:
	_alerts = AlertFeed.new()
	_alerts.position = Vector2(24, 84)
	_alerts.custom_minimum_size = Vector2(440, 0)
	add_child(_alerts)


# =============================================================================
# Minimap (bottom left)
# =============================================================================

var _minimap: Control

func _build_minimap() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN
	p.offset_left = 24
	p.offset_bottom = -24
	add_child(p)
	_minimap = Minimap.new()
	p.add_child(_minimap)


# =============================================================================
# Selection panel (bottom left)
# =============================================================================

func _build_selection_panel() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	p.offset_left = 24
	p.offset_bottom = MINIMAP_BOTTOM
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

	# Turrets (step 3d): "Make automatic" on an MG tower, fire modes for automatic turrets and the
	# CIWS, barrel heat and spin for the CIWS.
	var turret := UIKit.vbox(8)
	var auto_btn := UIKit.button("", "ButtonPrimary", "auto_turret")
	auto_btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	auto_btn.focus_mode = Control.FOCUS_NONE
	auto_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
	auto_btn.pressed.connect(_on_make_automatic)
	turret.add_child(auto_btn)
	var auto_note := UIKit.value_label("HudCaption")
	auto_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	turret.add_child(auto_note)
	var modes := UIKit.vbox(6)
	var mhead := UIKit.hbox(8)
	var mode_head := UIKit.label("SEL_FIRE_MODE", "HudCaption")
	mhead.add_child(mode_head)
	modes.add_child(mhead)
	var mgrid := GridContainer.new()
	mgrid.columns = 2
	mgrid.add_theme_constant_override(&"h_separation", 6)
	mgrid.add_theme_constant_override(&"v_separation", 6)
	var mgroup := ButtonGroup.new()
	mgroup.allow_unpress = false
	var mode_btns := {}
	for mode in Catalog.TURRET_MODES:
		var mb := UIKit.button("", "ButtonSeg")
		mb.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		mb.toggle_mode = true
		mb.button_group = mgroup
		mb.focus_mode = Control.FOCUS_NONE
		mb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mb.custom_minimum_size = Vector2(0, 34)
		mb.alignment = HORIZONTAL_ALIGNMENT_CENTER
		mb.pressed.connect(_on_turret_mode.bind(mode))
		mgrid.add_child(mb)
		mode_btns[mode] = mb
	modes.add_child(mgrid)
	var mode_desc := UIKit.value_label("HudCaption")
	mode_desc.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	modes.add_child(mode_desc)
	turret.add_child(modes)
	var gauges := UIKit.vbox(6)
	var gauge := {}
	for g in [["heat", "heat", "SEL_HEAT"], ["spin", "rotate", "SEL_SPIN"]]:
		var gr := UIKit.hbox(8)
		gr.add_child(UIKit.icon(g[1], 14))
		gr.add_child(UIKit.label(g[2], "HudCaption"))
		gr.add_child(UIKit.spacer())
		var gv := UIKit.value_label("HudValueSmall", T.TEXT)
		gr.add_child(gv)
		gauges.add_child(gr)
		var gb := ProgressBar.new()
		gb.theme_type_variation = "BarAccent" if g[0] == "heat" else "BarInfo"
		gb.show_percentage = false
		gb.max_value = 1.0
		gb.custom_minimum_size = Vector2(0, 6)
		gb.mouse_filter = Control.MOUSE_FILTER_IGNORE
		gauges.add_child(gb)
		gauge[g[0]] = {"value": gv, "bar": gb}
	var overheat := UIKit.label("SEL_OVERHEATED", "HudLabel", T.DANGER)
	overheat.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	gauges.add_child(overheat)
	turret.add_child(gauges)
	v.add_child(turret)

	# Building levels (power-grid pass): windmill -> large windmill -> wind turbine.
	_level_sel = LevelSelection.new()
	_level_sel.visible = false
	v.add_child(_level_sel)

	# Detection structures (step 3e): drone station, radar tower, motion sensor.
	_intel_sel = IntelSelection.new()
	_intel_sel.visible = false
	v.add_child(_intel_sel)

	# Artillery: mortar pit / howitzer (range, reload, fire mission).
	_arty_sel = ArtillerySelection.new()
	_arty_sel.visible = false
	v.add_child(_arty_sel)

	# Air wing: helipad and its attack helicopter (state, ammo, orders).
	_heli_sel = HeliSelection.new()
	_heli_sel.visible = false
	v.add_child(_heli_sel)

	# Air wing: airstrip and its Spectre gunship (state, three guns, orders).
	_gs_sel = GunshipSelection.new()
	_gs_sel.visible = false
	v.add_child(_gs_sel)

	# Vehicle buildings (step 3f): garage / heavy hangar bays.
	_veh_sel = VehicleSelection.new()
	_veh_sel.visible = false
	v.add_child(_veh_sel)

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
			"hq_eta": hq_eta, "hq_btn": hq_btn, "hq_note": hq_note,
			"turret": turret, "auto_btn": auto_btn, "auto_note": auto_note, "modes": modes, "mode_btns": mode_btns,
			"mode_desc": mode_desc, "mode_head": mode_head, "gauges": gauges, "gauge": gauge, "overheat": overheat}


# =============================================================================
# Build bar (bottom centre)
# =============================================================================

func _build_build_bar() -> void:
	var p := UIKit.plate()
	p.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	p.grow_horizontal = Control.GROW_DIRECTION_BOTH
	p.grow_vertical = Control.GROW_DIRECTION_BEGIN
	p.offset_bottom = -24
	p.offset_left = BAR_SHIFT
	p.offset_right = BAR_SHIFT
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
	_clear_label = UIKit.value_label("HudCaption", T.ACCENT)
	_clear_label.visible = false
	head.add_child(_clear_label)
	_trench_label = UIKit.value_label("HudCaption", T.ACCENT)
	_trench_label.visible = false
	head.add_child(_trench_label)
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
	_build_mine_row(v)
	_build_clear_row(v)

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
	# Fixed width (TILE_SLOTS + demolish) so the bar does not jump when the category changes.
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
	b.pressed.connect(func() -> void:
		# The minefield tile stands for all three mine tools: pressing it again drops whichever is on.
		if tool == "mines" and build.tool in Catalog.MINE_TOOLS:
			build.set_tool("")
		elif tool == "clear_forest" and build.tool in Catalog.CLEAR_TOOLS:
			build.set_tool("")
		elif tool == "trench" and build.tool in Catalog.TRENCH_TOOLS:
			build.set_tool("")
		else:
			build.set_tool(tool))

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
		elif tool == "vehicle_gate":
			extra = "%d×1" % Catalog.VEHICLE_GATE_CELLS
		elif POWER_USE.has(tool):
			var kw: float = float(POWER_USE[tool])
			extra = "%s %s" % [Settings.fmt_float(kw, 0 if is_equal_approx(kw, roundf(kw)) else 1), tr("UNIT_KW")]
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
	_base.offset_bottom = MINIMAP_BOTTOM
	_base.visible = false
	_base.closed.connect(close_base_panel)
	_base.focus_cell.connect(func(cell: Vector2i) -> void:
		_focus_cell(cell)
		_base_selecting = true
		build.select(cell)
		_base_selecting = false)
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
		return
	close_base_panel()
	close_command_panel()
	build.set_tool("")
	_research.visible = true
	_layout_points_hl()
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
	_layout_points_hl()
	return true


func toggle_base_panel(keyboard := false) -> void:
	if _base.visible:
		close_base_panel()
	else:
		open_base_panel(keyboard)


func open_base_panel(keyboard := false) -> void:
	close_research_panel()
	close_command_panel()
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


## Step 3d: command panel (C, or the CP half of the points cell), left side like the base panel.
func _build_command_panel() -> void:
	_command = CommandPanel.new()
	_command.set_anchors_preset(Control.PRESET_LEFT_WIDE)
	_command.offset_left = 24
	_command.offset_right = 24 + 440
	_command.offset_top = 84
	_command.offset_bottom = MINIMAP_BOTTOM
	_command.visible = false
	_command.closed.connect(close_command_panel)
	_command.open_research.connect(func(node: String) -> void: open_research_panel(false, node))
	_command.focus_point.connect(func(pos: Vector3) -> void:
		if rig:
			rig.focus_on(pos))
	add_child(_command)
	# Step 3f: a vehicle card's "Build gate" / "Build hangar" link starts that build tool.
	_command.vehicle_section().build_tool.connect(func(kind: String) -> void:
		close_command_panel()
		build.set_tool(kind))


func toggle_command_panel(keyboard := false) -> void:
	if _command.visible:
		close_command_panel()
	else:
		open_command_panel(keyboard)


func open_command_panel(keyboard := false) -> void:
	if world == null or not world.has_method("get_requisitions"):
		show_toast(tr("CMD_UNAVAILABLE"), T.TEXT_MUTED)
		return
	close_research_panel()
	close_base_panel()
	if build.tool != "" and not (build.tool in Catalog.SQUAD_TOOLS) and build.tool != "aerostat_move" \
			and not (build.tool in Catalog.VEHICLE_TOOLS) and not Catalog.AIR_TOOLS.has(build.tool):
		build.set_tool("")
	# The selection panel would hide under this one with its range ring still drawn: drop it.
	if build.selected.x >= 0:
		build.select(Vector2i(-1, -1))
	_command.visible = true
	_alerts.position.x = 24 + 440 + 16
	_sel.panel.visible = false
	_command.refresh(world.call("get_state"))
	_layout_points_hl()
	if keyboard:
		_command.focus_first()


## Returns true when the panel was open (Esc consumed). Closing it drops the squad selection
## (the order tools live in the panel).
func close_command_panel() -> bool:
	if _command == null or not _command.visible:
		return false
	var owner := get_viewport().gui_get_focus_owner()
	if owner and _command.is_ancestor_of(owner):
		owner.release_focus()
	_command.visible = false
	_alerts.position.x = 24
	_sel.panel.visible = _sel.cell.x >= 0
	if build and build.selected_squad >= 0:
		build.select_squad(-1)
	if build and build.selected_vehicle >= 0:
		build.select_vehicle(-1)
	_layout_points_hl()
	return true


## Clicking a soldier in the world selects its squad: open the panel on it.
func _on_squad_selected(id: int) -> void:
	if id >= 0:
		_command.show_tab("troops")
	if id >= 0 and not _command.visible:
		open_command_panel()
	elif _command.visible:
		_command.refresh(state)


## Step 3f: clicking a vehicle (world, list, garage bay) opens the panel on the Vehicles tab.
func _on_vehicle_selected(id: int) -> void:
	if id >= 0:
		_command.show_tab("vehicles")
	if id >= 0 and not _command.visible:
		open_command_panel()
	elif _command.visible:
		_command.refresh(state)
	if id >= 0 and _command.visible:
		_command.vehicle_section().reveal_selected()


func _unhandled_input(event: InputEvent) -> void:
	if build == null or build.hud_blocking:
		return
	if event.is_action_pressed("toggle_command_panel"):
		toggle_command_panel(true)
		get_viewport().set_input_as_handled()
	elif event.is_action_pressed("toggle_base_panel"):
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
	_refresh_creative()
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
	if _command.visible:
		_command.refresh(state)
		# The panel grows with its content (aerostat row, longer NL text): keep the alert
		# column (and the contacts list under it) clear of its right edge.
		_alerts.position.x = maxf(24 + 440 + 16, _command.position.x + _command.size.x + 16)
	_refresh_troop_alert(state.get("troop_flight", null))
	_refresh_tier_row()
	_refresh_contacts()
	_watch_vehicles()
	_keep_build_bar_clear()


## The build bar sits bottom centre and the selection panel bottom left: at 1920 wide a wide
## category reaches under the selection panel. Slide the bar right of the panel while both are
## open (as far as the screen allows), back to centre otherwise.
func _keep_build_bar_clear() -> void:
	if not is_instance_valid(_build_plate):
		return
	var shift := 0.0
	if _sel.panel.visible and _build_plate.visible:
		var sr: Rect2 = _sel.panel.get_global_rect()
		var bw := _build_plate.size.x
		var vw := get_viewport_rect().size.x
		var centred_left := (vw - bw) * 0.5
		if sr.end.x + 12.0 > centred_left and sr.position.y < get_viewport_rect().size.y - 24.0:
			shift = minf(sr.end.x + 12.0 - centred_left, maxf(0.0, vw - 24.0 - (centred_left + bw)))
	var dx := shift - _build_shift
	if absf(dx) > 0.5:
		_build_plate.offset_left += dx
		_build_plate.offset_right += dx
		_build_shift = shift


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
	# Step 3e: tools whose node does not name them in `unlocks` (the minefield tool).
	for t in Catalog.TOOL_RESEARCH:
		var node := _node(str(Catalog.TOOL_RESEARCH[t]))
		if not node.is_empty() and str(node.get("state", "")) != "done" and not _locked.has(t):
			_locked[t] = str(node.get("id", ""))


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
	if bool(s.get("unlimited_points", false)):
		_points.rp.text = "∞"
		_points.cp.text = "∞"
	else:
		_points.rp.text = Settings.fmt_int(floori(float(s.get("rp", 0.0))))
		_points.cp.text = Settings.fmt_int(floori(float(s.get("cp", 0.0))))
	_points.rp_u.text = tr("UNIT_RP")
	_points.cp_u.text = tr("UNIT_CP")
	# The button holds the cell as a child: size it to the content.
	_points.button.custom_minimum_size.x = (_points.cell as Control).get_combined_minimum_size().x
	_points.button.tooltip_text = _points_tip(_points_hover)
	_points.rp.add_theme_color_override(&"font_color", T.DANGER if bool(s.get("research_waiting_rp", false)) else T.TEXT)


func _refresh_top_bar() -> void:
	var s := state
	var unlimited := bool(s.get("unlimited_points", false))
	var mat_txt := "∞" if unlimited else Settings.fmt_int(int(s.get("materials", 0)))
	# Balance pass 1: the steady income sits next to the stock ("+60/min"), like food and water.
	var mat_rate: float = s.get("materials_per_min", 0.0)
	var mat_small := "" if unlimited or mat_rate <= 0.0 else "+" + Settings.fmt_int(roundi(mat_rate)) + tr("UNIT_PER_MIN")
	_set_res(_res.materials, mat_txt, mat_small, false)
	var fuel: float = s.get("fuel", 0.0)
	# Balance pass 6: fuel also comes in steadily (" L +3/min").
	var fuel_rate: float = s.get("fuel_per_min", 0.0)
	var fuel_small := " " + tr("UNIT_LITRE") + ("" if fuel_rate <= 0.0 else " +" + _fmt_rate(fuel_rate) + tr("UNIT_PER_MIN"))
	_set_res(_res.fuel, Settings.fmt_int(roundi(fuel)), fuel_small, fuel < LOW_FUEL)
	var ammo: int = s.get("ammo", 0)
	# Balance pass 4: ammo also comes in steadily ("+40/min").
	var ammo_rate: float = s.get("ammo_per_min", 0.0)
	var ammo_small := "" if ammo_rate <= 0.0 else "+" + Settings.fmt_int(roundi(ammo_rate)) + tr("UNIT_PER_MIN")
	_set_res(_res.ammo, Settings.fmt_int(ammo), ammo_small, ammo < LOW_AMMO)
	var prod: float = s.get("power_produced", 0.0)
	var dem: float = s.get("power_demand", 0.0)
	var bat_ok: bool = float(s.get("battery", 0.0)) > 0.05
	_set_res(_res.power, Settings.fmt_float(dem, 0), "/" + Settings.fmt_float(prod, 0) + " " + tr("UNIT_KW"), dem > prod + 0.01 and not bat_ok)
	if s.has("materials_per_min"):
		_res.materials.wrap.tooltip_text = tr("TIP_MATERIALS_INCOME").format({
			"v": Settings.fmt_int(int(s.get("materials", 0))), "cap": Settings.fmt_int(int(s.get("materials_cap", 0))),
			"rate": Settings.fmt_int(roundi(mat_rate)), "line": Settings.fmt_int(roundi(float(s.get("supply_line_per_min", 0.0)))),
			"rating": int(s.get("command_rating", 0)), "rating_max": int(s.get("command_rating_max", 20)),
			"depots": int(s.get("supply_depots", 0)), "depots_max": int(s.get("supply_depots_max", 3)),
			"dep": Settings.fmt_int(roundi(float(s.get("depots_per_min", 0.0)))),
			"kpl": int(s.get("rating_kills_per_level", 250)), "k": int(s.get("rating_kills", 0))})
	else:
		_stock_tip(_res.materials, "RES_MATERIALS", float(s.get("materials", 0)), s.get("materials_cap", null))
	if s.has("ammo_per_min"):
		_res.ammo.wrap.tooltip_text = tr("TIP_AMMO_INCOME").format({
			"v": Settings.fmt_int(ammo), "cap": Settings.fmt_int(int(s.get("ammo_cap", 0))),
			"rate": Settings.fmt_int(roundi(ammo_rate)), "line": Settings.fmt_int(roundi(float(s.get("ammo_line_per_min", 0.0)))),
			"rating": int(s.get("command_rating", 0)), "rating_max": int(s.get("command_rating_max", 20)),
			"depots": int(s.get("supply_depots", 0)), "depots_max": int(s.get("supply_depots_max", 3)),
			"dep": Settings.fmt_int(roundi(float(s.get("ammo_depots_per_min", 0.0)))),
			"drop": Settings.fmt_int(int(s.get("supply_ammo_today", 600)))})
	else:
		_stock_tip(_res.ammo, "RES_AMMO", float(ammo), s.get("ammo_cap", null))
	if s.has("fuel_per_min"):
		_res.fuel.wrap.tooltip_text = tr("TIP_FUEL_INCOME").format({
			"v": Settings.fmt_int(roundi(fuel)), "cap": Settings.fmt_int(roundi(float(s.get("fuel_cap", 0.0)))),
			"rate": _fmt_rate(fuel_rate), "line": _fmt_rate(float(s.get("fuel_line_per_min", 0.0))),
			"rating": int(s.get("command_rating", 0)), "rating_max": int(s.get("command_rating_max", 20)),
			"depots": int(s.get("supply_depots", 0)), "depots_max": int(s.get("supply_depots_max", 3)),
			"dep": _fmt_rate(float(s.get("fuel_depots_per_min", 0.0))),
			"drop": Settings.fmt_int(roundi(float(s.get("supply_fuel_today", 60.0))))})
	else:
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
	var felling: int = s.get("clearing_queued", 0)
	_clear_label.visible = felling > 0
	_clear_label.text = tr("HUD_CLEARING").format({"n": Settings.fmt_int(felling)})
	_clear_label.add_theme_color_override(&"font_color", T.ACCENT if int(s.get("clearing_working", 0)) > 0 else T.TEXT_MUTED)
	_clear_label.tooltip_text = tr("HUD_CLEARING_TOOLTIP")
	var digging: int = s.get("trench_queued", 0)
	var trapped: int = s.get("trench_trapped", 0)
	_trench_label.visible = digging > 0 or trapped > 0
	_trench_label.text = tr("HUD_TRENCH" if trapped <= 0 else "HUD_TRENCH_TRAPPED").format(
			{"n": Settings.fmt_int(digging), "t": Settings.fmt_int(trapped)})
	_trench_label.add_theme_color_override(&"font_color", T.ACCENT if int(s.get("trench_working", 0)) > 0 or trapped > 0 else T.TEXT_MUTED)
	_trench_label.tooltip_text = tr("HUD_TRENCH_TOOLTIP")
	if build and (build.tool in Catalog.CLEAR_TOOLS or build.tool in Catalog.TRENCH_TOOLS):
		_refresh_clear_row()  # the marked-cell count in its line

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
	# Step 3d: soldiers sleep in the same beds, so the figure after the slash is what is left for
	# survivors (all beds minus soldiers).
	var soldiers: int = s.get("soldiers", 0)
	var left := beds - soldiers
	_set_res(_res.survivors, Settings.fmt_int(n), "/" + Settings.fmt_int(maxi(0, left)), false)
	_res.survivors.small.add_theme_color_override(&"font_color", T.DANGER if n > left else T.TEXT_MUTED)
	_res.survivors.wrap.tooltip_text = tr("TIP_SURVIVORS").format({
		"n": Settings.fmt_int(n), "cap": Settings.fmt_int(beds), "idle": Settings.fmt_int(idle)})
	if s.has("soldiers"):
		_res.survivors.wrap.tooltip_text = tr("TIP_SURVIVORS_SOLDIERS").format({"n": Settings.fmt_int(n),
				"s": Settings.fmt_int(soldiers), "cap": Settings.fmt_int(beds), "idle": Settings.fmt_int(idle)})
	# Balance pass 2: where new people come from, and why they might not.
	if s.has("survivors_per_day"):
		_res.survivors.wrap.tooltip_text += "\n" + tr("TIP_SURVIVOR_FLOW").format({
			"day": Settings.fmt_float(float(s.get("survivors_per_day", 0.0)), 1),
			"base": Settings.fmt_float(float(s.get("survivors_base_per_day", 0.0)), 0),
			"rating": Settings.fmt_float(float(s.get("survivors_rating_per_day", 0.0)), 1),
			"radio": Settings.fmt_float(float(s.get("survivors_radio_per_day", 0.0)), 0),
			"left": int(s.get("arrivals_left_today", 0)), "away": int(s.get("turned_away_today", 0))})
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


## Balance pass 6: litres a minute can be fractional (0.5 per rating level): "3" or "3.5".
func _fmt_rate(v: float) -> String:
	return Settings.fmt_int(roundi(v)) if is_equal_approx(v, roundf(v)) else Settings.fmt_float(v, 1)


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
		var alive: int = maxi(0, int(state.get("zombies_alive", 0)) - int(state.get("zombies_garrison", 0)))
		_horde.count.text = Settings.fmt_int(alive)
		_horde.count.add_theme_color_override(&"font_color", T.DANGER if alive > 0 else T.OK)
		_horde.trend.text = tr("HUD_HORDE_REMAINING").format({"n": Settings.fmt_int(tonight_horde)}) if tonight_horde > 0 else tr("HUD_HOLD_THE_LINE")
	else:
		_horde.title.text = tr("HUD_NEXT_HORDE")
		_horde.count.text = Settings.fmt_int(int(state.get("next_horde_estimate", 0)))
		_horde.count.add_theme_color_override(&"font_color", col)
		_horde.trend.text = tr("HUD_NOISE_ADVICE" if bool(state.get("hordes_on", true)) else "CREATIVE_NO_HORDES")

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
		"rifles": return "squad"
		"ciws": return "ciws"
		"drones": return "drone"
		"mines": return "mines"
		"vehicles": return "apc"
		"tank_gun": return "mbt"
		"radio_mast": return "radio_mast"
		"clearing": return "clear_forest"
		"trenching": return "trench"
		"artillery": return "howitzer"
		"mlrs": return "mlrs"
		"coal_plant": return "coal_plant"
		"attack_heli": return "attack_heli"
		"gunship": return "gunship"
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
		if tool in Catalog.ROAD_TOOLS:
			# Step 3f: roads cost per cell; removing is free.
			var per := Catalog.cost(tool)
			lbl.text = tr("HUD_PER_CELL").format({"n": Settings.fmt_int(per)}) if per > 0 else tr("HUD_ROAD_FREE")
			lbl.add_theme_color_override(&"font_color", T.DANGER if per > mats else T.TEXT_MUTED)
			if tile.mat:
				(tile.mat as CanvasItem).visible = per > 0
			continue
		var cost: int = Catalog.tier_cost(tier) if tool == "wall" else Catalog.cost(tool)
		lbl.text = Settings.fmt_int(cost) if tool != "wall" else tr("HUD_PER_CELL_TIER").format(
				{"n": Settings.fmt_int(cost), "tier": tier})
		if tool == "mines" or tool == "clear_forest" or tool == "trench":
			lbl.text = tr("HUD_PER_CELL").format({"n": Settings.fmt_int(cost)})
		lbl.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT_MUTED)


# =============================================================================
# Build tool feedback
# =============================================================================

func _on_tool_changed(tool: String) -> void:
	for t in _tiles:
		var b: Button = _tiles[t].button
		var on: bool = t == tool or (t == "mines" and tool in Catalog.MINE_TOOLS) \
				or (t == "clear_forest" and tool in Catalog.CLEAR_TOOLS) or (t == "trench" and tool in Catalog.TRENCH_TOOLS)
		b.set_pressed_no_signal(on)
		_tiles[t].art.modulate = T.ACCENT if on else T.TEXT
	var n_tools: int = Catalog.CATEGORIES[build.category][3].size() if build else 5
	_hint_label.text = tr("HINT_" + tool.to_upper()) if tool != "" else tr("HUD_BUILD_IDLE_CAT").format({"n": n_tools})
	_overlay_btn.set_pressed_no_signal(_overlay_shown())
	_tip.visible = false
	_refresh_tier_row()
	_refresh_mine_row()
	_refresh_clear_row()
	_refresh_affordability()
	if _command and _command.visible:
		_command.refresh(state)
	if _sel.cell.x >= 0:
		_refresh_selection()


func _on_preview_changed(info: Dictionary) -> void:
	if (build.tool == "" and not info.get("quick", false)) or info.get("offmap", false):
		_tip.visible = false
		return
	var tool := str(info.get("tool", ""))
	if tool in Catalog.SQUAD_TOOLS:
		_squad_tip(tool, info)
		return
	if tool in Catalog.MINE_TOOLS:
		_mine_tip(tool, info)
		return
	if tool in Catalog.CLEAR_TOOLS or tool in Catalog.TRENCH_TOOLS:
		_clear_tip(tool, info)
		return
	if tool in Catalog.POINT_TOOLS:
		_point_tip(tool, info)
		return
	if tool in Catalog.ROAD_TOOLS:
		_road_tip(tool, info)
		return
	if tool in Catalog.VEHICLE_TOOLS:
		_vehicle_tip(tool, info)
		return
	var name_key: String = "TOOL_DEMOLISH" if tool == "demolish" else Catalog.name_key(tool)
	var tier: int = info.get("tier", 0)
	_tip_labels.tier_row.visible = tool in Catalog.LINE_TOOLS and tier > 0
	if tier > 0:
		_tip_labels.tier_sw.color = Catalog.tier_color(tier)
		_tip_labels.tier.text = tr("TIP_TIER").format({"tier": tier, "name": tr(Catalog.tier_name_key(tier))})
	if tool == "upgrade":
		_tip_labels.name.text = tr("TIP_UPGRADE_TO").format({"tier": tier})
	elif tool == "wall" and info.get("extend", false):
		_tip_labels.name.text = tr("TIP_WALL_EXTEND").format({"tier": tier})
	elif tool == "demolish" and str(info.get("structure", "")) == "command_post":
		_tip_labels.name.text = tr("STRUCT_COMMAND_POST")
	elif tool == "demolish" and str(info.get("structure", "")) != "":
		_tip_labels.name.text = tr("TIP_DEMOLISH_X").format({"name": tr(Catalog.name_key(str(info.structure)))})
	else:
		_tip_labels.name.text = tr(name_key)
	var count: int = info.get("count", 1)
	_tip_labels.count.text = tr("TIP_CELLS").format({"n": count}) if tool in Catalog.LINE_TOOLS and count > 1 else ""
	if tool == "wall" and info.get("chain", false):
		# Polyline: the next line starts where the last one ended.
		_tip_labels.count.text = (_tip_labels.count.text + "  ·  " if _tip_labels.count.text != "" else "") + tr("TIP_WALL_CHAIN")
	if info.has("size"):
		var sz: Vector2i = info.size
		_tip_labels.count.text = tr("TIP_SIZE").format({"w": sz.x, "h": sz.y})
		if info.has("access"):
			# Step 3f: garage / hangar need a road, path or gate in front of the door.
			_tip_labels.count.text += "  ·  " + tr("TIP_ROAD_ACCESS_OK" if int(info.access) > 0 else "TIP_ROAD_ACCESS_NONE")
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
	_tip_labels.count.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	_tip_labels.key_lbl.text = tr("HUD_TIER_CYCLE" if tool in Catalog.LINE_TOOLS else "HUD_TIP_ROTATE")
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


## Cursor tip for the squad order tools (step 3d): the squad, how many walkway cells the line
## covers (and how many it skips), or why the order cannot be given here.
func _squad_tip(tool: String, info: Dictionary) -> void:
	var sq: Dictionary = info.get("squad", {})
	_tip_labels.tier_row.visible = false
	_tip_labels.cost_row.visible = false
	_tip_labels.keys.visible = false
	var tip_key := ("TIP_QUICK_" if info.get("quick", false) else "TIP_ORDER_") + tool.to_upper()
	_tip_labels.name.text = tr(tip_key).format({"name": Catalog.squad_name(sq)})
	var n: int = info.get("count", 0)
	var bad: int = info.get("bad", 0)
	if tool == "man_wall" and n > 0:
		_tip_labels.count.text = tr("TIP_WALKWAY_CELLS").format({"n": n}) if bad == 0 \
				else tr("TIP_WALKWAY_CELLS_SKIP").format({"n": n, "skip": bad})
		_tip_labels.count.add_theme_color_override(&"font_color", T.ACCENT)
	else:
		_tip_labels.count.text = ""
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not info.get("valid", false) and reason != ""
	_tip_labels.reason.text = tr(reason)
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
		elif key in ["TOAST_MINES_LAID", "TOAST_MINES_REARMED", "TOAST_MINES_CLEARED", "TOAST_CLEARING_ORDERED",
				"TOAST_CLEARING_CANCELLED", "TOAST_TRENCH_ORDERED", "TOAST_TRENCH_CANCELLED"]:
			show_toast(tr(key).format({"n": Settings.fmt_int(int(r.get("n", 0))),
					"cost": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		elif key in ["TOAST_DRONE_SENT", "TOAST_AEROSTAT_MOVING", "TOAST_AEROSTAT_LATER", "TOAST_AIR_ORDERED",
				"TOAST_JET_ORDERED"]:
			show_toast(tr(key).format({"s": Settings.fmt_int(maxi(1, roundi(float(r.get("eta", 0.0)))))}), T.OK)
		elif key in ["TOAST_HELI_REQUESTED", "TOAST_HELI_ATTACK"]:
			show_toast(tr(key).format({"s": Settings.fmt_int(maxi(1, roundi(float(r.get("eta", 0.0)))))}), T.OK)
		elif key in ["TOAST_GUNSHIP_REQUESTED", "TOAST_GUNSHIP_ORBIT", "TOAST_GUNSHIP_RETURN"]:
			show_toast(tr(key).format({"s": Settings.fmt_int(maxi(1, roundi(float(r.get("eta", 0.0))))),
					"cost": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		elif key in ["TOAST_HELI_GUARD", "TOAST_HELI_RETURN"]:
			show_toast(tr(key), T.OK)
		elif key == "TOAST_ARTY_ORDERED":
			var ak := str(r.get("kind", "mortar"))
			var af: Dictionary = Catalog.ARTILLERY.get(ak, {})
			if af.has("light_m"):
				show_toast(tr("TOAST_FLARE_ORDERED").format({"s": Settings.fmt_int(maxi(1, roundi(float(r.get("eta", 0.0))))),
						"b": Settings.fmt_int(int(af.burn_s))}), T.OK)
				return
			show_toast(tr(key).format({"name": tr(Catalog.ARTILLERY.get(ak, Catalog.ARTILLERY.mortar).name),
					"g": Settings.fmt_int(int(r.get("guns", 1))), "r": Settings.fmt_int(int(r.get("rounds", 1))),
					"s": Settings.fmt_int(maxi(1, roundi(float(r.get("eta", 0.0)))))}), T.OK)
		elif key in ["TOAST_ROAD_LAID", "TOAST_PATH_LAID", "TOAST_ROAD_REMOVED"]:
			show_toast(tr(key).format({"n": Settings.fmt_int(int(r.get("n", 0))),
					"cost": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		elif key.begins_with("TOAST_VORDER_"):
			show_toast(tr(key).format({"name": Catalog.vehicle_name(r.get("vehicle", {})),
					"squad": Catalog.squad_name(r.get("squad", {}))}), T.OK)
		elif key == "TOAST_PATROL_FIRST":
			show_toast(tr(key), T.ACCENT)
		elif key in ["TOAST_ORDER_MAN_WALL", "TOAST_ORDER_GUARD"]:
			show_toast(tr(key).format({"name": Catalog.squad_name(r.get("squad", {})), "n": int(r.get("n", 0))}), T.OK)
		elif key == "TOAST_UPGRADE_ORDERED":
			var t: int = r.get("tier", -1)
			show_toast(tr(key).format({"n": int(r.get("n", 0)), "tier": t if t > 0 else build.effective_tier(),
					"cost": Settings.fmt_int(int(r.get("cost", 0)))}), T.OK)
		else:
			show_toast(tr(key), T.TEXT)
	else:
		var short := int(r.get("cost", 0)) - int(state.get("materials", 0))
		if build and (build.selected_vehicle >= 0 or key.begins_with("VEH_")):
			# Step 3f: vehicle orders word some shared reasons for vehicles (ERR_UNREACHABLE).
			show_toast(VehicleSection._reason(key), T.DANGER)
			_on_poll()
			return
		show_toast(_reason_text(key, str(r.get("requires", "")) if key == "ERR_NOT_RESEARCHED" else "", short), T.DANGER)
	_on_poll()


# =============================================================================
# Selection
# =============================================================================

func _on_selection_changed(cell: Vector2i, info: Dictionary) -> void:
	_sel.cell = cell
	_sel.info = info
	# The command panel sits over the selection panel (both left), so selecting a structure
	# while it is open would show the range ring with no panel: close it (playtest 3d).
	# The base panel stays open when it did the selecting itself (its "show" buttons).
	if cell.x >= 0:
		close_command_panel()
		if not _base_selecting:
			close_base_panel()
	_sel.panel.visible = cell.x >= 0 and not _base.visible and not _command.visible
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
	var needs_power := kind in ["mg_nest", "gate", "vehicle_gate", "pole", "water_pump", "barracks", "ciws", "motion_sensor", "searchlight",
			"drone_station", "radar_tower", "garage", "heavy_hangar", "radio_mast"]
	if Catalog.is_gate(kind):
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
	_refresh_turret_selection(kind, info)
	_intel_sel.refresh(kind, cell, info, state, _sel.status)
	_arty_sel.refresh(kind, info, state, _sel.status)
	var level_name: String = _level_sel.refresh(kind, cell, info, state)
	if level_name != "":
		_sel.name.text = tr(level_name)
	_heli_sel.refresh(kind, cell, info, _sel.status)
	_gs_sel.refresh(kind, cell, info, _sel.status)
	_veh_sel.refresh(kind, cell, info)
	if unmanned and kind == "mg_nest" and not bool(info.get("automatic", false)):
		_sel.status.text = tr("SEL_NO_GUNNER")
		_sel.status.add_theme_color_override(&"font_color", T.DANGER)
		_sel.note.text = tr("SEL_NO_GUNNER_NOTE")
	_sel.note.visible = _sel.note.text != ""
	_sel.auto.visible = Catalog.is_gate(kind)
	_sel.gate.visible = Catalog.is_gate(kind) and world.has_method("toggle_gate")
	if Catalog.is_gate(kind):
		var open: bool = build.is_gate_open(cell, info)
		_sel.gate.text = tr("SEL_CLOSE_GATE" if open else "SEL_OPEN_GATE") + "   G"
	_sel.rotate.visible = kind in ["mg_nest", "searchlight"] and world.has_method("rotate_structure")
	# A wall MG sits on a sponson outside the wall; R moves it to the other face.
	var flip := kind == "mg_nest" and bool(info.get("on_wall", false))
	_sel.rotate.text = tr("SEL_FLIP_SIDE" if flip else "SEL_ROTATE") + "   R"
	_sel.demolish.visible = kind != "command_post"
	_sel.demolish.text = tr("SEL_DEMOLISH")


## MG tower / CIWS (step 3d). A manned MG tower offers "Make automatic" (locked until
## auto_turret is researched, then 60 materials); an automatic turret and the CIWS get the four
## fire modes; the CIWS shows barrel heat and spin.
func _refresh_turret_selection(kind: String, info: Dictionary) -> void:
	var is_ciws := kind == "ciws"
	var is_light := kind == "searchlight"
	var is_mg := kind == "mg_nest" and world.has_method("upgrade_turret")
	_sel.turret.visible = is_ciws or is_mg or is_light
	if not _sel.turret.visible:
		return
	var automatic := bool(info.get("automatic", false))
	var powered := bool(info.get("powered", false))
	_sel.auto_btn.visible = is_mg and not automatic
	_sel.auto_note.visible = is_mg and not automatic
	_sel.modes.visible = is_ciws or automatic or is_light
	_sel.gauges.visible = is_ciws
	if is_mg and not automatic:
		var btn: Button = _sel.auto_btn
		var node := _node("auto_turret")
		var researched := node.is_empty() or str(node.get("state", "")) == "done"
		var mats: int = state.get("materials", 0)
		var cost := Catalog.TURRET_UPGRADE_COST
		var why := ""
		if world.has_method("can_upgrade_turret"):
			var cu: Dictionary = world.call("can_upgrade_turret", _sel.cell)
			cost = int(cu.get("cost", cost))
			why = str(cu.get("reason", ""))
			researched = why != "ERR_NOT_RESEARCHED"
		var note: Label = _sel.auto_note
		btn.text = tr("SEL_MAKE_AUTOMATIC")
		if not researched:
			btn.theme_type_variation = "Button"
			btn.icon = UIKit.icon_texture("lock")
			btn.disabled = false
			btn.tooltip_text = tr("SEL_AUTO_LOCKED_TIP")
			note.text = tr("SEL_AUTO_NEEDS").format({"name": tr(Catalog.research_name_key("auto_turret")),
					"rp": Settings.fmt_int(int(node.get("cost", 40)))})
			note.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		else:
			btn.theme_type_variation = "ButtonPrimary"
			btn.icon = UIKit.icon_texture("auto_turret")
			btn.tooltip_text = ""
			var short := cost - mats
			btn.disabled = short > 0 or (why != "" and why != "ERR_NO_MATERIALS")
			note.text = tr("SEL_AUTO_FACTS_SHORT" if short > 0 else "SEL_AUTO_FACTS").format({
					"cost": Settings.fmt_int(cost), "kw": Catalog.TURRET_POWER_KW,
					"short": Settings.fmt_int(maxi(0, short))})
			if why != "" and why != "ERR_NO_MATERIALS":
				note.text = tr(why)
			note.add_theme_color_override(&"font_color", T.DANGER if btn.disabled else T.TEXT_MUTED)
		return
	if automatic and not is_ciws:
		_sel.name.text = tr("STRUCT_AUTO_TURRET")
		_sel.art.texture = UIKit.icon_texture("auto_turret", true)
		_sel.note.text = tr("SEL_NOTE_AUTO_TURRET")
	var mode := str(info.get("mode", "auto"))
	# A searchlight uses the same four modes, but they switch a lamp, not a gun.
	var sfx := "_LIGHT" if is_light else ""
	_sel.mode_head.text = "SEL_LIGHT_MODE" if is_light else "SEL_FIRE_MODE"
	for m in _sel.mode_btns:
		var mb: Button = _sel.mode_btns[m]
		mb.text = tr("MODE_" + m.to_upper() + sfx)
		mb.set_pressed_no_signal(m == mode)
		mb.tooltip_text = tr("MODE_" + m.to_upper() + sfx + "_DESC")
	_sel.mode_desc.text = tr("MODE_" + mode.to_upper() + sfx + "_DESC")
	if is_light:
		var night := bool(state.get("is_night", false))
		_sel.mode_desc.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		if bool(info.get("lit", false)):
			_sel.status.text = tr("SEL_LIGHT_ON")
			_sel.status.add_theme_color_override(&"font_color", T.ACCENT)
		elif night and not powered and mode != "hold":
			_sel.status.text = tr("SEL_UNPOWERED")
			_sel.status.add_theme_color_override(&"font_color", T.DANGER)
		else:
			_sel.status.text = tr("SEL_LIGHT_OFF" if night else "SEL_LIGHT_OFF_DAY")
			_sel.status.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		return
	_sel.mode_desc.add_theme_color_override(&"font_color", T.DANGER if mode == "hold" else T.TEXT_MUTED)
	# Unpowered automatic turrets and CIWS do not fire: say so where the status sits.
	if not powered:
		_sel.status.text = tr("SEL_UNPOWERED_NO_FIRE")
		_sel.status.add_theme_color_override(&"font_color", T.DANGER)
	elif mode == "hold":
		_sel.status.text = tr("SEL_HOLDING_FIRE")
		_sel.status.add_theme_color_override(&"font_color", T.ACCENT)
	elif bool(info.get("alerted", false)):
		_sel.status.text = tr("SEL_ALERTED")
		_sel.status.add_theme_color_override(&"font_color", T.DANGER)
	if is_ciws:
		var heat := clampf(float(info.get("heat", 0.0)), 0.0, 1.0)
		var spin := clampf(float(info.get("spin", 0.0)), 0.0, 1.0)
		var g: Dictionary = _sel.gauge
		g.heat.bar.value = heat
		g.heat.bar.theme_type_variation = "BarDanger" if heat >= 0.8 else "BarAccent"
		g.heat.value.text = "%d%%" % roundi(heat * 100.0)
		g.heat.value.add_theme_color_override(&"font_color", T.DANGER if heat >= 0.8 else T.TEXT)
		g.spin.bar.value = spin
		g.spin.value.text = tr("SEL_SPIN_READY") if spin >= 0.99 else "%d%%" % roundi(spin * 100.0)
		g.spin.value.add_theme_color_override(&"font_color", T.INFO if spin >= 0.99 else T.TEXT)
		_sel.overheat.visible = bool(info.get("overheated", heat >= 0.99))


func _on_make_automatic() -> void:
	var cell: Vector2i = _sel.cell
	var node := _node("auto_turret")
	if not node.is_empty() and str(node.get("state", "")) != "done":
		open_research_panel(false, "auto_turret")
		return
	var why := "ERR_NO_MATERIALS"
	if world.has_method("can_upgrade_turret"):
		var cu: Dictionary = world.call("can_upgrade_turret", cell)
		why = str(cu.get("reason", "")) if str(cu.get("reason", "")) != "" else why
	if cell.x >= 0 and world.call("upgrade_turret", cell):
		show_toast(tr("TOAST_TURRET_AUTO").format({"n": Settings.fmt_int(Catalog.TURRET_UPGRADE_COST)}), T.OK)
	else:
		show_toast(tr(why), T.DANGER)
	_on_poll()


func _on_turret_mode(mode: String) -> void:
	var cell: Vector2i = _sel.cell
	if cell.x >= 0 and world.has_method("set_turret_mode"):
		world.call("set_turret_mode", cell, mode)
		var light := str(_sel.info.get("structure", "")) == "searchlight"
		show_toast(tr("TOAST_LIGHT_MODE" if light else "TOAST_TURRET_MODE").format(
				{"mode": tr("MODE_" + mode.to_upper() + ("_LIGHT" if light else ""))}))
	_refresh_selection()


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
		if kind == "water_pump" and info.get("pump_idle", false):
			_sel.prod.text = tr("SEL_PUMP_IDLE")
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
	# Gates carry a wall tier too and upgrade in place (one gate = its own section, double cost).
	var gate := Catalog.is_gate(kind)
	var is_wall := (kind == "wall" or gate) and info.has("tier")
	_sel.wall.visible = is_wall
	if not is_wall:
		_highlight_section(false)
		return
	var tier := clampi(int(info.get("tier", 1)), 1, Catalog.MAX_TIER)
	var full_hp := roundi(float(info.get("max_hp", 0.0))) if gate else Catalog.tier_hp(tier)
	if not gate:
		_sel.name.text = tr(Catalog.tier_name_key(tier))
		_sel.note.text = tr("SEL_NOTE_WALL_T%d" % tier)
	_sel.tier_sw.color = Catalog.tier_color(tier)
	_sel.tier_val.text = tr("SEL_TIER_VALUE").format({"tier": tier, "hp": Settings.fmt_int(full_hp)})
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
	var sec: Array = [[_sel.cell, upgrading]] if gate else _section_cells(_sel.cell, tier, best)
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
		btn.text = tr("SEL_UPGRADE_GATE" if gate else "SEL_UPGRADE_SECTION").format({"tier": tier + 1})
		_sel.up_note.text = tr("SEL_UPGRADE_GATE_NEEDS" if gate else "SEL_UPGRADE_NEEDS").format({"name": tr(Catalog.research_name_key("wall_t%d" % (tier + 1)))})
	else:
		btn.visible = true
		btn.disabled = n == 0 or cost > mats
		btn.text = tr("SEL_UPGRADE_GATE" if gate else "SEL_UPGRADE_SECTION").format({"tier": target})
		if n == 0:
			_sel.up_note.text = tr("SEL_UPGRADE_ALL_QUEUED")
		else:
			var key := "SEL_UPGRADE_GATE_COST" if gate else "SEL_UPGRADE_COST"
			var short_key := "SEL_UPGRADE_GATE_COST_SHORT" if gate else "SEL_UPGRADE_COST_SHORT"
			_sel.up_note.text = tr(key if cost <= mats else short_key).format(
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
		var ci: Dictionary = world.call("get_cell_info", c)
		var t := int(ci.get("tier", 1))
		var mult := Catalog.GATE_UPGRADE_MULT if Catalog.is_gate(str(ci.get("structure", ""))) else 1
		full += maxi(0, Catalog.tier_cost(target) - Catalog.tier_cost(t)) * mult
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
	_roaming_watch = false  # unspotted by dusk: it joins the siege (or wanders on) unseen
	if horde_size <= 0:  # Creative mode with the hordes off
		_alerts.push("info", "moon", ["ALERT_QUIET_NIGHT_TITLE", {"n": night}], ["CREATIVE_NO_HORDES"], [], [], 7.0)
		return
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


## Balance pass 7: a grid could not feed every consumer (the core sends this once per day / night). Defences are
## fed first, so dark defences mean the grid is badly short. The action shows the power grid and panel.
func _on_power_short(count: int, defences: int, _kind: String) -> void:
	var body: Array = ["ALERT_POWER_SHORT_BODY", {"n": count}]
	if defences > 0 and count > 1:
		body = ["ALERT_POWER_SHORT_BODY_DEF", {"n": count, "d": defences}]
	elif count == 1:
		body = ["ALERT_POWER_SHORT_BODY_ONE"]
	_alerts.push("danger" if defences > 0 else "intel", "generator", ["ALERT_POWER_SHORT_TITLE"], body, [],
			[["HUD_POWER_GRID"], func() -> void: build.power_overlay = true], 12.0)


func _on_survivor_arrived(p_name: String) -> void:
	var st: Dictionary = world.call("get_state")
	_alerts.push("info", "people", ["ALERT_ARRIVED_TITLE", {"name": p_name}],
			["ALERT_ARRIVED_BODY", {"n": int(st.get("survivors", 0)), "cap": int(st.get("survivors_max_housing", 0))}],
			[], [["BASE_TITLE"], func() -> void: open_base_panel()], 9.0)


## Balance pass 2: someone came to the gate but every bed was taken (or held for ordered soldiers). One alert at a
## time; the count says how many today, so a full base reads as a choice, not a bug.
var _away_alert: Variant = null


func _on_survivor_turned_away() -> void:
	var st: Dictionary = world.call("get_state")
	var n := int(st.get("turned_away_today", 1))
	if _away_alert != null and is_instance_valid(_away_alert) and not (_away_alert as Node).is_queued_for_deletion():
		_alerts.set_body(_away_alert, ["ALERT_TURNED_AWAY_BODY", {"n": n}])
		return
	_away_alert = _alerts.push("intel", "people", ["ALERT_TURNED_AWAY_TITLE"], ["ALERT_TURNED_AWAY_BODY", {"n": n}],
			[], [["BASE_TITLE"], func() -> void: open_base_panel()], 12.0)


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


## Balance pass 1: the command rating rose, so the materials supply line runs faster (ammo: pass 4, fuel: pass 6).
func _on_supply_rating_up(rating: int, reason_key: String) -> void:
	var st: Dictionary = world.call("get_state")
	_alerts.push("info", "materials", ["ALERT_RATING_UP_TITLE"], ["ALERT_RATING_UP_BODY", {"why": [reason_key],
			"n": rating, "rate": Settings.fmt_int(roundi(float(st.get("materials_per_min", 0.0)))),
			"ammo": Settings.fmt_int(roundi(float(st.get("ammo_per_min", 0.0)))),
			"fuel": _fmt_rate(float(st.get("fuel_per_min", 0.0)))}], [], [], 8.0)


func _on_hq_completed() -> void:
	_alerts.push("info", "bunker", ["ALERT_HQ_DONE_TITLE"], ["ALERT_HQ_DONE_BODY"], [],
			[["ALERT_SHOW"], _show_command_post], 12.0)


## Supply helicopter (step 3c): inbound is "intel" (Sodium) because the rotors are loud; the side
## figure says how loud, in the same "+40" form as the loudest-sources list.
## The body counts down from supply.eta_s on every poll (_refresh_supply_alert) and the alert goes
## once the helicopter is down (phase "landed"), so it never says "Lands in 17 s" after delivery.
func _on_supply_inbound(eta_seconds: float) -> void:
	_dismiss_live_alert(_supply_alert)
	_supply_alert = null
	_supply_alert_s = maxi(1, roundi(eta_seconds))
	# Long ttl: the countdown dismisses it; the ttl only guards against a missed phase change.
	_supply_alert = _alerts.push("intel", "helicopter", ["ALERT_SUPPLY_INBOUND_TITLE"],
			["ALERT_SUPPLY_INBOUND_BODY", {"s": _supply_alert_s}],
			[["ALERT_NOISE"], ["+{n}", {"n": 40}]], [], 300.0)


## Dismisses a live (countdown) alert only if its plate still exists. The feed frees plates on
## its own (ttl, pushed off the stack by newer alerts), and passing a freed plate to the typed
## AlertFeed.dismiss() is a script error that aborts the caller before the new alert is pushed.
## Untyped on purpose: a typed Control parameter rejects a freed instance at the call.
func _dismiss_live_alert(plate: Variant) -> void:
	if not is_instance_valid(plate):
		return
	if (plate as Control).is_queued_for_deletion():
		return
	_alerts.dismiss(plate)


func _refresh_supply_alert(sup: Variant) -> void:
	if _supply_alert == null:
		return
	if not is_instance_valid(_supply_alert) or _supply_alert.is_queued_for_deletion():
		_supply_alert = null
		return
	var phase := str(sup.get("phase", "")) if sup is Dictionary else ""
	var waiting: bool = sup is Dictionary and bool(sup.get("inbound", false)) and (phase == "idle" or phase == "inbound")
	if not waiting:
		_dismiss_live_alert(_supply_alert)
		_supply_alert = null
		return
	var n := maxi(1, ceili(float(sup.get("eta_s", 0.0))))
	if n != _supply_alert_s:
		_supply_alert_s = n
		_alerts.set_body(_supply_alert, ["ALERT_SUPPLY_INBOUND_BODY", {"s": n}])


func _on_supply_delivered(food: float, ammo: int, fuel: float) -> void:
	var st: Dictionary = world.call("get_state")
	# Less than the contract amounts means storage was full: say so, or the numbers look wrong.
	var full := food + 0.05 < float(st.get("survivors", 0)) * 1.5 or ammo < int(st.get("supply_ammo_today", 600)) or fuel + 0.05 < float(st.get("supply_fuel_today", 60.0))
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


## Step 3d: a requisition is on its way. Loud like the supply flight, so "intel" (Sodium) with
## the noise figure; the body counts down from troop_flight.eta_s and the alert goes at touchdown
## (squad_arrived takes over).
func _on_requisition_inbound(id: String, eta_s: float) -> void:
	if Catalog.is_vehicle(id):
		_on_convoy_inbound(id, eta_s)
		return
	_dismiss_live_alert(_troop_alert)
	_troop_alert = null
	_troop_alert_s = maxi(1, roundi(eta_s))
	_troop_alert = _alerts.push("intel", "helicopter",
			["ALERT_REQ_INBOUND_TITLE", {"name": [Catalog.REQUISITIONS.get(id, ["REQ_RIFLE_SQUAD"])[0]]}],
			["ALERT_REQ_INBOUND_BODY", {"s": _troop_alert_s}],
			[["ALERT_NOISE"], ["+{n}", {"n": 40}]], [], 120.0)


func _refresh_troop_alert(tf: Variant) -> void:
	if _troop_alert == null:
		return
	if not is_instance_valid(_troop_alert) or _troop_alert.is_queued_for_deletion():
		_troop_alert = null
		return
	var phase := str(tf.get("phase", "")) if tf is Dictionary else ""
	if phase != "inbound":
		_dismiss_live_alert(_troop_alert)
		_troop_alert = null
		return
	var n := maxi(1, ceili(float(tf.get("eta_s", 0.0))))
	if n != _troop_alert_s:
		_troop_alert_s = n
		_alerts.set_body(_troop_alert, ["ALERT_REQ_INBOUND_BODY", {"s": n}])


func _squad_by_id(id: int) -> Dictionary:
	if world == null or not world.has_method("get_squads"):
		return {}
	for sq in world.call("get_squads"):
		if int(sq.get("id", -1)) == id:
			return sq
	return {}


func _on_squad_arrived(squad_id: int) -> void:
	var sq := _squad_by_id(squad_id)
	var n := (sq.get("soldiers", []) as Array).size()
	_alerts.push("info", Catalog.REQUISITIONS.get(str(sq.get("kind", "")), ["", "squad"])[1],
			["ALERT_SQUAD_ARRIVED_TITLE", {"name": Catalog.squad_name(sq)}],
			["ALERT_SQUAD_ARRIVED_BODY", {"n": n}], [],
			[["ALERT_ORDERS"], func() -> void:
				build.select_squad(squad_id)
				open_command_panel()], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_squad_promoted(squad_id: int, experience: int) -> void:
	var sq := _squad_by_id(squad_id)
	var level: String = Catalog.EXPERIENCE[clampi(experience, 0, Catalog.EXPERIENCE.size() - 1)]
	_alerts.push("info", Catalog.REQUISITIONS.get(str(sq.get("kind", "")), ["", "squad"])[1],
			["ALERT_SQUAD_PROMOTED_TITLE", {"name": Catalog.squad_name(sq)}],
			["ALERT_SQUAD_PROMOTED_BODY", {"level": tr(level)}], [],
			[["ALERT_SHOW"], func() -> void:
				build.select_squad(squad_id)
				open_command_panel()], 8.0)


func _on_soldier_lost(squad_id: int, p_name: String) -> void:
	var sq := _squad_by_id(squad_id)
	var left := (sq.get("soldiers", []) as Array).size()
	var body: Array = ["ALERT_SOLDIER_LOST_GONE"] if left == 0 else \
			["ALERT_SOLDIER_LOST_BODY", {"squad": Catalog.squad_name(sq), "n": left}]
	var action: Array = []
	if left > 0:
		action = [["ALERT_SHOW"], func() -> void:
			build.select_squad(squad_id)
			open_command_panel()]
	_alerts.push("danger", "squad", ["ALERT_SOLDIER_LOST_TITLE", {"name": p_name}], body, [], action, 12.0)


## An automatic turret spotted walkers and fires after 2 s (one alert per turret per 30 s).
func _on_turret_alert(cell: Vector2i) -> void:
	var info: Dictionary = world.call("get_cell_info", cell)
	var ciws := str(info.get("structure", "")) == "ciws"
	_alerts.push("intel", "ciws" if ciws else "auto_turret",
			["ALERT_TURRET_TITLE", {"name": ["STRUCT_CIWS" if ciws else "STRUCT_AUTO_TURRET"]}],
			["ALERT_TURRET_BODY", {"x": cell.x, "y": cell.y}], [],
			[["ALERT_SHOW"], func() -> void:
				close_command_panel()
				close_base_panel()
				_focus_cell(cell)
				build.select(cell)], 8.0)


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
	_refresh_mine_row()
	_refresh_clear_row()


# =============================================================================
# Step 3e: detection (contacts list, mine tools, intel alerts)
# =============================================================================

func _build_contacts() -> void:
	_contacts = ContactsList.new()
	_contacts.visible = false
	_contacts.jump.connect(func(pos: Vector3) -> void:
		if rig:
			rig.focus_on(pos))
	_contacts.hover.connect(func(pos: Vector3, radius: float) -> void:
		if build:
			build.highlight_point = [] if radius < 0.0 else [pos, radius])
	add_child(_contacts)


## Under the alert stack, in the same column (it moves with the alerts when a side panel opens).
## Shows as many rows as fit above the selection panel / build bar; hidden with no contacts.
func _refresh_contacts() -> void:
	if world == null or not world.has_method("get_contacts"):
		_contacts.visible = false
		return
	var list: Array = world.call("get_contacts")
	_check_roaming(list)
	_contacts.visible = not list.is_empty() and not _research.visible
	if not _contacts.visible:
		if build and not build.highlight_point.is_empty():
			build.highlight_point = []
		return
	var y := _alerts.position.y
	if _alerts.get_child_count() > 0:
		y += _alerts.get_combined_minimum_size().y + 12.0
	_contacts.position = Vector2(_alerts.position.x, y)
	var bottom := get_viewport_rect().size.y - 24.0
	var cx := Vector2(_contacts.position.x, _contacts.position.x + 440.0)
	for c in [_sel.panel, _build_plate]:
		var ctl := c as Control
		if ctl == null or not ctl.visible:
			continue
		var r := ctl.get_global_rect()
		if r.position.x < cx.y and r.end.x > cx.x and r.position.y > y:
			bottom = minf(bottom, r.position.y - 12.0)
	var room := floori((bottom - y - 46.0) / float(ContactsList.ROW_H))
	var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell")) if world.has_method("get_command_post_cell") \
			else Vector3.ZERO
	_contacts.refresh(list, cp, room)


## "Roaming horde spotted": the first time a roaming horde shows up as a contact after
## roaming_horde_spawned. A contact the core marks `roaming` counts; otherwise (the contract has
## no marker) the first daytime live contact of 25+ walkers.
func _check_roaming(list: Array) -> void:
	if not _roaming_watch:
		return
	if bool(state.get("is_night", false)):
		_roaming_watch = false
		return
	for c in list:
		var marked := bool(c.get("roaming", false))
		var big := str(c.get("source", "")) != "last_seen" and int(c.get("count_est", 0)) >= 25
		if marked or (big and not c.has("roaming")):
			_roaming_watch = false
			var p: Vector3 = c.get("pos", Catalog.point_to_world(float(c.get("x", 0.0)), float(c.get("y", 0.0))))
			_alerts.push("danger", "horde", ["ALERT_ROAMING_SPOTTED_TITLE"],
					["ALERT_ROAMING_SPOTTED_BODY", _where_args(p).merged({"n": int(c.get("count_est", 0))})],
					[["ALERT_WALKERS"], ["~{n}", {"n": int(c.get("count_est", 0))}]],
					[["ALERT_SHOW"], func() -> void: _focus_point(p)], 14.0)
			return


func _focus_point(p: Vector3) -> void:
	if rig:
		rig.focus_on(p)


## {m, dir, dirw, from}: distance from the command post and the compass sector as a short label
## (N), a word for "the north fence" and a "north of" form (NL "ten noorden").
func _where_args(p: Vector3) -> Dictionary:
	var cp: Vector3 = world.call("cell_to_world", world.call("get_command_post_cell")) if world.has_method("get_command_post_cell") \
			else Vector3.ZERO
	var k: String = Catalog.COMPASS[Catalog.compass(cp, p)]
	return {"m": roundi(Vector2(p.x - cp.x, p.z - cp.z).length()), "dir": ["DIRS_" + k], "dirw": ["DIRW_" + k],
		"from": ["DIRFROM_" + k]}


func _on_sensor_alert(cell: Vector2i, count: int) -> void:
	var p: Vector3 = world.call("cell_to_world", cell)
	var where := _where_args(p)
	_alerts.push("intel", "motion_sensor", ["ALERT_SENSOR_TITLE", {"dirw": where.dirw}],
			["ALERT_SENSOR_BODY", where.merged({"n": count})],
			[["ALERT_WALKERS"], ["{n}", {"n": count}]],
			[["ALERT_SHOW"], func() -> void:
				close_command_panel()
				close_base_panel()
				_focus_cell(cell)], 9.0)


func _on_mine_blast(cell: Vector2i, kills: int) -> void:
	var p: Vector3 = world.call("cell_to_world", cell)
	var now := Time.get_ticks_msec() / 1000.0
	# Merge with the last blast alert while it is fresh and close (contract: 10 s / 15 m).
	var merge := is_instance_valid(_blast_alert) and not (_blast_alert as Node).is_queued_for_deletion() \
			and now - _blast_t < 10.0 and Vector2(p.x - _blast_pos.x, p.z - _blast_pos.z).length() <= 15.0
	if merge:
		_alerts.dismiss(_blast_alert)
		_blast_n += 1
		_blast_kills += kills
	else:
		_blast_n = 1
		_blast_kills = kills
		_blast_pos = p
	_blast_t = now
	var title: Array = ["ALERT_MINE_TITLE_MULTI", {"b": _blast_n, "n": _blast_kills}] if _blast_n > 1 \
			else (["ALERT_MINE_TITLE", {"n": kills}] if kills > 0 else ["ALERT_MINE_TITLE_NONE"])
	var at := _blast_pos
	_blast_alert = _alerts.push("intel", "mines", title, ["ALERT_MINE_BODY", _where_args(at)],
			[["ALERT_KILLED"], ["{n}", {"n": _blast_kills}]],
			[["ALERT_SHOW"], func() -> void: _focus_point(at)], 9.0)


func _on_drone_report(_station: Vector2i, x: float, y: float, count: int) -> void:
	var p: Vector3 = build.ground_point(x, y) if build else Catalog.point_to_world(x, y)
	var where := _where_args(p)
	if count <= 0:
		_alerts.push("info", "drone", ["ALERT_DRONE_NOTHING_TITLE"], ["ALERT_DRONE_NOTHING_BODY", where], [],
				[["ALERT_SHOW"], func() -> void: _focus_point(p)], 7.0)
		return
	_alerts.push("intel", "drone", ["ALERT_DRONE_TITLE", where.merged({"n": count})],
			["ALERT_DRONE_BODY", where], [["ALERT_WALKERS"], ["~{n}", {"n": count}]],
			[["ALERT_SHOW"], func() -> void: _focus_point(p)], 10.0)


func _on_roaming_horde_spawned() -> void:
	_roaming_watch = true
	_alerts.push("intel", "horde", ["ALERT_ROAMING_TITLE"], ["ALERT_ROAMING_BODY"], [], [], 12.0)


# Air support: scout helicopter inbound, decoy down, bomb run result -----------------------

func _on_air_support_inbound(kind: String, eta_s: float) -> void:
	var s := maxi(1, roundi(eta_s))
	if Catalog.JET_STRIKES.has(kind):  # strike jet: fast, so a short alert
		_alerts.push("info", "jet", ["ALERT_JET_INBOUND_TITLE"],
				["ALERT_JET_INBOUND_BODY_HEAVY" if kind == "heavy_bomb_run" else "ALERT_JET_INBOUND_BODY_FAE", {"s": s}],
				[], [], 6.0)
	else:
		_alerts.push("info", "helicopter", ["ALERT_AIR_INBOUND_TITLE"],
				["ALERT_AIR_INBOUND_BODY_BOMB" if kind == "bomb_run" else "ALERT_AIR_INBOUND_BODY_LURE", {"s": s}], [], [], 8.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_decoy_dropped(x: float, y: float) -> void:
	var p: Vector3 = build.ground_point(x, y) if build else Catalog.point_to_world(x, y)
	_alerts.push("intel", "noise", ["ALERT_DECOY_TITLE"], ["ALERT_DECOY_BODY", _where_args(p).merged(
			{"r": roundi(Catalog.DECOY_PULL_M), "min": roundi(Catalog.DECOY_S / 60.0)})], [],
			[["ALERT_SHOW"], func() -> void: _focus_point(p)], 10.0)


func _on_bomb_dropped(kills: int, x: float, y: float) -> void:
	var p: Vector3 = build.ground_point(x, y) if build else Catalog.point_to_world(x, y)
	_alerts.push("intel", "mines", ["ALERT_BOMB_TITLE", {"n": kills}] if kills > 0 else ["ALERT_BOMB_TITLE_NONE"],
			["ALERT_BOMB_BODY", _where_args(p)], [["ALERT_KILLED"], ["{n}", {"n": kills}]],
			[["ALERT_SHOW"], func() -> void: _focus_point(p)], 10.0)


# Artillery: fire mission done -------------------------------------------------------------

## The core sends the mission's target (x, y in metres) too; without it "Show" goes to where the last
## mission of this kind was called.
func _on_fire_mission_done(kind: String, kills: int, x := NAN, y := NAN) -> void:
	var a: Dictionary = Catalog.ARTILLERY.get(kind, Catalog.ARTILLERY.mortar)
	var title: Array = ["ALERT_ARTY_TITLE", {"name": [a.name], "n": kills}] if kills > 0 \
			else ["ALERT_ARTY_TITLE_NONE", {"name": [a.name]}]
	var side: Array = [["ALERT_KILLED"], ["{n}", {"n": kills}]]
	var at: Variant = build.arty_last_target.get(kind) if build else null
	if is_finite(x) and is_finite(y):
		at = build.ground_point(x, y) if build else Catalog.point_to_world(x, y)
	if at is Vector3:
		var p: Vector3 = at
		_alerts.push("intel", a.icon, title, ["ALERT_ARTY_BODY", _where_args(p)], side,
				[["ALERT_SHOW"], func() -> void: _focus_point(p)], 10.0)
	else:
		_alerts.push("intel", a.icon, title, ["ALERT_ARTY_BODY_NOWHERE"], side, [], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


## Cursor tip line for the fire mission tool: "2 guns × 3 rounds · 12 ammo · impact in 6 s", or the
## range when no gun would fire.
func _arty_tip(info: Dictionary) -> void:
	var guns := int(info.get("guns", 0))
	var a: Dictionary = Catalog.ARTILLERY.get(str(info.get("kind", "")), {})
	if a.has("light_m") and guns > 0:
		_tip_labels.count.text = tr("TIP_FLARE").format({"r": roundi(float(a.light_m)), "b": int(a.burn_s),
				"a": int(info.get("ammo", 0)), "s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0)))))})
	elif guns > 0:
		_tip_labels.count.text = tr("TIP_ARTY").format({"g": Settings.fmt_int(guns),
				"r": Settings.fmt_int(int(info.get("rounds", 1))), "a": Settings.fmt_int(int(info.get("ammo", 0))),
				"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0)))))})
	else:
		_tip_labels.count.text = tr("TIP_ARTY_RANGE").format({"min": Settings.fmt_int(roundi(float(info.get("min_m", 0.0)))),
				"max": Settings.fmt_int(roundi(float(info.get("max_m", 0.0)))), "r": Settings.fmt_int(int(info.get("rounds", 1)))})
	var ammo := int(info.get("ammo", 0))
	_tip_labels.cost_row.visible = false
	if ammo > int(state.get("ammo", ammo)):
		_tip_labels.count.text += "  ·  " + tr("TIP_ARTY_SHORT_AMMO")
	if bool(info.get("danger", false)):  # rockets: our own people, vehicles or buildings are in the blast
		_tip_labels.tier_row.visible = true
		_tip_labels.tier_sw.color = T.DANGER
		_tip_labels.tier.text = tr("TIP_ARTY_DANGER")


# Air wing: attack helicopter arrived / sortie done -----------------------------------------

## Re-reads the selection now (after a button in a selection section changed something).
func refresh_selection_now() -> void:
	_on_poll()


func _show_pad(cell: Vector2i) -> void:
	close_command_panel()
	if world.has_method("get_cell_info") and str(world.call("get_cell_info", cell).get("structure", "")) == "helipad":
		build.select(cell)
	_focus_cell(cell)


func _on_heli_arrived(cell: Vector2i) -> void:
	_alerts.push("info", "attack_heli", ["ALERT_HELI_ARRIVED_TITLE"], ["ALERT_HELI_ARRIVED_BODY"], [],
			[["ALERT_ORDERS"], func() -> void: _show_pad(cell)], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_heli_order_done(cell: Vector2i, order: String, kills: int) -> void:
	var title: Array = ["ALERT_HELI_DONE_TITLE", {"n": kills}] if kills > 0 else ["ALERT_HELI_DONE_TITLE_NONE"]
	var side: Array = [["ALERT_KILLED"], ["{n}", {"n": kills}]] if kills > 0 else []
	var body: Array = ["ALERT_HELI_DONE_BODY_GUARD" if order == "guard" else "ALERT_HELI_DONE_BODY_ATTACK"]
	_alerts.push("intel", "attack_heli", title, body, side,
			[["ALERT_SHOW"], func() -> void: _show_pad(cell)], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


# Air wing: Spectre gunship arrived / sortie done ---------------------------------------------

func _show_strip(cell: Vector2i) -> void:
	close_command_panel()
	if world.has_method("get_cell_info") and str(world.call("get_cell_info", cell).get("structure", "")) == "airstrip":
		build.select(cell)
	_focus_cell(cell)


func _on_gunship_arrived(cell: Vector2i) -> void:
	_alerts.push("info", "gunship", ["ALERT_GUNSHIP_ARRIVED_TITLE"], ["ALERT_GUNSHIP_ARRIVED_BODY"], [],
			[["ALERT_ORDERS"], func() -> void: _show_strip(cell)], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_gunship_done(cell: Vector2i, kills: int) -> void:
	var title: Array = ["ALERT_GUNSHIP_DONE_TITLE", {"n": kills}] if kills > 0 else ["ALERT_GUNSHIP_DONE_TITLE_NONE"]
	var side: Array = [["ALERT_KILLED"], ["{n}", {"n": kills}]] if kills > 0 else []
	_alerts.push("intel", "gunship", title, ["ALERT_GUNSHIP_DONE_BODY"], side,
			[["ALERT_SHOW"], func() -> void: _show_strip(cell)], 10.0)


## Strike jet: the last bomb of the run has gone off. Kills, where, and Show.
func _on_jet_strike(kind: String, kills: int, x: float, y: float) -> void:
	var p: Vector3 = build.ground_point(x, y) if build else Catalog.point_to_world(x, y)
	var heavy := kind == "heavy_bomb_run"
	var title: Array
	if kills > 0:
		title = ["ALERT_JET_HEAVY_TITLE" if heavy else "ALERT_JET_FAE_TITLE", {"n": kills}]
	else:
		title = ["ALERT_JET_HEAVY_TITLE_NONE" if heavy else "ALERT_JET_FAE_TITLE_NONE"]
	_alerts.push("intel", "heavy_bomb" if heavy else "fuel_air", title,
			["ALERT_JET_BODY", _where_args(p)], [["ALERT_KILLED"], ["{n}", {"n": kills}]],
			[["ALERT_SHOW"], func() -> void: _focus_point(p)], 12.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_aerostat_arrived() -> void:
	_alerts.push("info", "aerostat", ["ALERT_AEROSTAT_TITLE"], ["ALERT_AEROSTAT_BODY"], [],
			[["ALERT_MOVE"], func() -> void:
				open_command_panel()
				build.set_tool("aerostat_move")], 12.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


# Minefield sub-tools -----------------------------------------------------------------------

## Lay / Re-arm / Clear switch, shown over the tiles while a mine tool is on (like the wall tier
## chips). The line under it says what the picked mode does and costs; R cycles the modes.
func _build_mine_row(v: VBoxContainer) -> void:
	_mine_row = UIKit.vbox(6)
	_mine_row.visible = false
	var row := UIKit.hbox(6)
	var group := ButtonGroup.new()
	group.allow_unpress = false
	for t in Catalog.MINE_TOOLS:
		var b := UIKit.button("", "ButtonSeg", {"mines": "mines", "mines_rearm": "repair", "mines_clear": "demolish"}[t])
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.toggle_mode = true
		b.button_group = group
		b.focus_mode = Control.FOCUS_NONE
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.custom_minimum_size = Vector2(0, 38)
		b.alignment = HORIZONTAL_ALIGNMENT_CENTER
		b.pressed.connect(func() -> void: build.set_tool(t))
		row.add_child(b)
		_mine_btns[t] = b
	_mine_row.add_child(row)
	var foot := UIKit.hbox(8)
	_mine_detail = UIKit.value_label("HudLabel")
	_mine_detail.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mine_detail.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	foot.add_child(_mine_detail)
	foot.add_child(UIKit.key_chip("R"))
	foot.add_child(UIKit.label("HUD_MINE_CYCLE", "HudCaption"))
	_mine_row.add_child(foot)
	v.add_child(_mine_row)


func _refresh_mine_row() -> void:
	if _mine_row == null or build == null:
		return
	var show: bool = build.tool in Catalog.MINE_TOOLS
	_mine_row.visible = show
	if not show:
		return
	for t in _mine_btns:
		var b: Button = _mine_btns[t]
		b.text = tr(Catalog.name_key(t))
		b.tooltip_text = tr("HINT_" + t.to_upper())
		b.set_pressed_no_signal(t == build.tool)
	_mine_detail.text = tr("HUD_MINE_LINE_" + str(build.tool).to_upper()).format({
			"n": Catalog.MINE_COST, "half": Catalog.MINE_COST / 2, "max": Catalog.MINE_MAX,
			"armed": Settings.fmt_int(int(state.get("mines_armed", 0))),
			"spent": Settings.fmt_int(int(state.get("mines_spent", 0)))})


## Cursor tip for the mine tools: mode, mines and field size, cost (or refund), why not.
func _mine_tip(tool: String, info: Dictionary) -> void:
	_tip_labels.tier_row.visible = false
	_tip_labels.name.text = tr(Catalog.name_key(tool))
	var n: int = info.get("count", 0)
	var sz: Vector2i = info.get("size", Vector2i.ONE)
	_tip_labels.count.text = tr("TIP_MINES_COUNT_ONE" if n == 1 else "TIP_MINES_COUNT").format({"n": Settings.fmt_int(n), "w": sz.x, "h": sz.y})
	_tip_labels.count.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	var mats: int = state.get("materials", 0)
	var cost: int = info.get("cost", 0)
	var refund: int = info.get("refund", 0)
	_tip_labels.cost_row.visible = (tool != "mines_clear" and n > 0) or (tool == "mines_clear" and refund > 0)
	if tool == "mines_clear":
		_tip_labels.cost.text = tr("TIP_REFUND").format({"n": Settings.fmt_int(refund)})
		_tip_labels.cost.add_theme_color_override(&"font_color", T.OK)
	else:
		_tip_labels.cost.text = Settings.fmt_int(cost)
		_tip_labels.cost.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT)
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not info.get("valid", false) and reason != ""
	if _tip_labels.reason.visible:
		_tip_labels.reason.text = _reason_text(reason, str(info.get("requires", "")), cost - mats)
		if reason == "ERR_NOT_RESEARCHED":
			_tip_labels.cost_row.visible = false
	_tip_labels.keys.visible = true
	_tip_labels.key_lbl.text = tr("HUD_MINE_CYCLE")
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


# Forest clearing sub-tools -------------------------------------------------------------------

## Mark / Cancel switch, shown over the tiles while a clearing tool is on (like the mine modes).
## The line under it says what the mode does and costs; R switches, right-drag always cancels.
## Trenches use the same row (Mark / Cancel) with their own tools and line.
func _build_clear_row(v: VBoxContainer) -> void:
	_build_rect_row(v, "clear_forest", Catalog.CLEAR_TOOLS)
	_build_rect_row(v, "trench", Catalog.TRENCH_TOOLS)


func _build_rect_row(v: VBoxContainer, key: String, tools: Array) -> void:
	var box := UIKit.vbox(6)
	box.visible = false
	var btns := {}
	var row := UIKit.hbox(6)
	var group := ButtonGroup.new()
	group.allow_unpress = false
	for t in tools:
		var b := UIKit.button("", "ButtonSeg", key if t == tools[0] else "close")
		b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		b.toggle_mode = true
		b.button_group = group
		b.focus_mode = Control.FOCUS_NONE
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.custom_minimum_size = Vector2(0, 38)
		b.alignment = HORIZONTAL_ALIGNMENT_CENTER
		b.pressed.connect(func() -> void: build.set_tool(t))
		row.add_child(b)
		btns[t] = b
	box.add_child(row)
	var foot := UIKit.hbox(8)
	var detail := UIKit.value_label("HudLabel")
	detail.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	detail.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	foot.add_child(detail)
	foot.add_child(UIKit.key_chip("R"))
	foot.add_child(UIKit.label("HUD_MINE_CYCLE", "HudCaption"))
	box.add_child(foot)
	v.add_child(box)
	_rect_rows[key] = {"row": box, "btns": btns, "detail": detail}


func _refresh_clear_row() -> void:
	if _rect_rows.is_empty() or build == null:
		return
	for key in _rect_rows:
		var r: Dictionary = _rect_rows[key]
		var tools: Array = Catalog.CLEAR_TOOLS if key == "clear_forest" else Catalog.TRENCH_TOOLS
		var show: bool = build.tool in tools
		(r.row as Control).visible = show
		if not show:
			continue
		for t in r.btns:
			var b: Button = r.btns[t]
			b.text = tr(Catalog.name_key(t))
			b.tooltip_text = tr("HINT_" + t.to_upper())
			b.set_pressed_no_signal(t == build.tool)
		var label: Label = r.detail
		if key == "clear_forest":
			label.text = tr("HUD_CLEAR_LINE_" + str(build.tool).to_upper()).format({
					"n": Catalog.CLEAR_COST, "wood": Catalog.CLEAR_WOOD, "max": Catalog.CLEAR_MAX,
					"queued": Settings.fmt_int(int(state.get("clearing_queued", 0)))})
		else:
			label.text = tr("HUD_TRENCH_LINE_" + str(build.tool).to_upper()).format({
					"n": Catalog.TRENCH_COST, "max": Catalog.TRENCH_MAX, "fill": Catalog.TRENCH_FILL,
					"queued": Settings.fmt_int(int(state.get("trench_queued", 0))),
					"dug": Settings.fmt_int(int(state.get("trenches_dug", 0)))})


## In-game duration of `game_s` game seconds (one game second is 1.75 in-game minutes by day), as
## "45 min" or "2h 10m".
func _game_duration(game_s: float) -> String:
	var mins := maxi(1, roundi(game_s * 840.0 / 480.0))
	if mins < 60:
		return tr("DURATION_M").format({"m": mins})
	return tr("DURATION_HM").format({"h": mins / 60, "m": mins % 60})


## Cursor tip for the clearing tools: forest cells and field size, cost and how long the crew
## needs (or the refund when cancelling), why not.
func _clear_tip(tool: String, info: Dictionary) -> void:
	var cancel: bool = info.get("cancel", false)
	var trench: bool = tool in Catalog.TRENCH_TOOLS  # same tip, its own texts
	_tip_labels.tier_row.visible = false
	_tip_labels.name.text = tr(Catalog.name_key(("trench_cancel" if trench else "clear_forest_cancel") if cancel else tool))
	var n: int = info.get("count", 0)
	var sz: Vector2i = info.get("size", Vector2i.ONE)
	var eta := float(info.get("eta", 0.0))
	var pre := "TIP_TRENCH_" if trench else "TIP_CLEAR_"
	var line := tr(pre + ("COUNT_ONE" if n == 1 else "COUNT")).format({"n": Settings.fmt_int(n), "w": sz.x, "h": sz.y})
	if cancel:
		line = tr(pre + "CANCEL_COUNT").format({"n": Settings.fmt_int(n), "w": sz.x, "h": sz.y})
		if trench and int(info.get("filled", 0)) > 0:
			line += "\n" + tr("TIP_TRENCH_FILL_IN").format({"n": Settings.fmt_int(int(info.get("filled", 0)))})
	elif n > 0:
		line += "\n" + (tr(pre + "ETA").format({"t": _game_duration(eta)}) if eta > 0.0 else tr("TIP_CLEAR_NO_CREW"))
	_tip_labels.count.text = line
	_tip_labels.count.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	var mats: int = state.get("materials", 0)
	var cost: int = info.get("cost", 0)
	var refund: int = info.get("refund", 0)
	_tip_labels.cost_row.visible = n > 0
	if cancel:
		_tip_labels.cost.text = tr("TIP_REFUND").format({"n": Settings.fmt_int(refund)})
		_tip_labels.cost.add_theme_color_override(&"font_color", T.OK)
	else:
		_tip_labels.cost.text = Settings.fmt_int(cost)
		_tip_labels.cost.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT)
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not info.get("valid", false) and reason != ""
	if _tip_labels.reason.visible:
		_tip_labels.reason.text = _reason_text(reason, "", cost - mats)
	_tip_labels.keys.visible = true
	_tip_labels.key_lbl.text = tr("HUD_MINE_CYCLE")
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


## Trenches: the dig queue ran empty.
func _on_trench_dug(cells: int) -> void:
	_alerts.push("info", "trench", ["ALERT_TRENCH_DUG_TITLE", {"n": cells}],
			["ALERT_TRENCH_DUG_BODY", {"n": cells, "fill": Catalog.TRENCH_FILL}], [], [], 8.0)


## Forest clearing: the queue ran empty (alert with what it brought back).
func _on_clearing_done(cells: int, materials: int) -> void:
	_alerts.push("info", "clear_forest", ["ALERT_CLEARING_DONE_TITLE", {"n": cells}],
			["ALERT_CLEARING_DONE_BODY", {"n": cells, "m": materials}], [], [], 8.0)


## Cursor tip for "Send drone" and "Move aerostat": distance and flight time, or why not.
func _point_tip(tool: String, info: Dictionary) -> void:
	_tip_labels.tier_row.visible = false
	_tip_labels.cost_row.visible = false
	_tip_labels.keys.visible = false
	_tip_labels.name.text = tr(Catalog.name_key(tool))
	var valid: bool = info.get("valid", false)
	if Catalog.ARTY_TOOLS.has(tool):  # artillery: guns that would fire, rounds, ammo and time to impact
		_arty_tip(info)
	elif tool == "heli_attack":  # air wing: time to the area, orbit and gun reach, what it carries
		_tip_labels.count.text = tr("TIP_HELI").format({"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0))))),
				"r": roundi(Catalog.HELI_ORBIT_M), "g": roundi(Catalog.HELI_GUN_RANGE_M)})
		_tip_labels.tier_row.visible = true
		_tip_labels.tier_sw.color = T.ACCENT
		_tip_labels.tier.text = tr("TIP_HELI_AMMO").format({"r": Settings.fmt_int(int(info.get("rounds", 0))),
				"k": int(info.get("rockets", 0))})
	elif tool == "gunship_orbit":  # air wing: time to the orbit, its size, the three guns' rounds
		_tip_labels.count.text = tr("TIP_GUNSHIP").format({"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0))))),
				"r": roundi(Catalog.GUNSHIP_ORBIT_M), "z": roundi(Catalog.GUNSHIP_ZONE_M)})
		_tip_labels.tier_row.visible = true
		_tip_labels.tier_sw.color = T.ACCENT
		var am: Dictionary = info.get("ammo", {}) if info.get("ammo", {}) is Dictionary else {}
		_tip_labels.tier.text = tr("TIP_GUNSHIP_AMMO").format({
				"a": Settings.fmt_int(int(am.get("g25", Catalog.GUNSHIP_GUNS.g25.max))),
				"b": Settings.fmt_int(int(am.get("g40", Catalog.GUNSHIP_GUNS.g40.max))),
				"c": Settings.fmt_int(int(am.get("h105", Catalog.GUNSHIP_GUNS.h105.max)))})
	elif Catalog.AIR_TOOLS.has(tool):  # air support: flight time from the map edge and the CP price
		_tip_labels.count.text = tr("TIP_JET" if Catalog.JET_STRIKES.has(Catalog.AIR_TOOLS[tool]) else "TIP_AIR").format({"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0))))),
				"cost": Settings.fmt_int(int(info.get("cost", 0)))})
	else:
		_tip_labels.count.text = tr("TIP_FLIGHT").format({"m": Settings.fmt_int(roundi(float(info.get("distance", 0.0)))),
				"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0)))))})
	_tip_labels.count.add_theme_color_override(&"font_color", T.ACCENT if valid else T.TEXT_MUTED)
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not valid and reason != ""
	if reason == "ERR_NOT_CHARGED":
		_tip_labels.reason.text = tr("ERR_NOT_CHARGED_P").format({"p": roundi(float(info.get("battery", 0.0)) * 100.0)})
	else:
		_tip_labels.reason.text = _reason_text(reason, str(info.get("requires", "")), 0)
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


# =============================================================================
# Step 3f: vehicles (convoy, arrived, lost, sortie finished, out of fuel) and road tips
# =============================================================================

func _on_convoy_inbound(id: String, eta_s: float) -> void:
	_command.vehicle_section().note_convoy(id, eta_s)
	_alerts.push("intel", Catalog.vehicle_icon(id),
			["ALERT_CONVOY_TITLE", {"name": [Catalog.VEHICLES[id][0]]}],
			["ALERT_CONVOY_BODY", {"s": maxi(1, roundi(eta_s))}], [],
			[["ALERT_ORDERS"], func() -> void:
				_command.show_tab("vehicles")
				open_command_panel()], 10.0)


func _vehicle_by_id(id: int) -> Dictionary:
	if world == null or not world.has_method("get_vehicles"):
		return {}
	for v in world.call("get_vehicles"):
		if int(v.get("id", -1)) == id:
			return v
	return {}


## Select a vehicle, open the panel on it and bring the camera there (alert buttons).
func _show_vehicle(id: int) -> void:
	var v := _vehicle_by_id(id)
	if v.is_empty():
		return
	close_base_panel()
	build.select_vehicle(id)
	if rig:
		rig.focus_on(build.vehicle_pos(v))


func _on_vehicle_arrived(vehicle_id: int) -> void:
	var v := _vehicle_by_id(vehicle_id)
	_alerts.push("info", Catalog.vehicle_icon(str(v.get("kind", ""))),
			["ALERT_VEH_ARRIVED_TITLE", {"name": Catalog.vehicle_name_spec(v)}],
			["ALERT_VEH_ARRIVED_BODY", {"n": (v.get("crew", []) as Array).size()}], [],
			[["ALERT_ORDERS"], func() -> void: _show_vehicle(vehicle_id)], 10.0)
	if _command.visible:
		_command.refresh(world.call("get_state"))


func _on_vehicle_lost(vehicle_id: int, p_name: String) -> void:
	var seen: Dictionary = _veh_seen.get(vehicle_id, {})
	var kind := str(seen.get("kind", ""))
	var name: Variant = Catalog.vehicle_name_spec({"kind": kind, "name": p_name, "id": vehicle_id,
			"number": int(seen.get("number", 0))})
	if kind == "":
		kind = str(Catalog.VEHICLE_CORE_WORDS.get(p_name.split(" ")[0], ""))
	var crew := int(seen.get("crew", Catalog.VEHICLES.get(kind, ["", "", 0, 0])[3]))
	var action: Array = []
	if seen.has("pos"):
		var at: Vector3 = seen.pos
		action = [["ALERT_SHOW"], func() -> void: _focus_point(at)]
	_alerts.push("danger", Catalog.vehicle_icon(kind) if kind != "" else "patrol_4x4",
			["ALERT_VEH_LOST_TITLE", {"name": name}],
			["ALERT_VEH_LOST_BODY", {"n": crew}] if crew > 0 else ["ALERT_VEH_LOST_BODY_NOCREW"], [], action, 12.0)
	_veh_seen.erase(vehicle_id)


func _on_vehicle_order_done(vehicle_id: int, order: String) -> void:
	var v := _vehicle_by_id(vehicle_id)
	match order:
		"sortie":
			_alerts.push("info", "sortie", ["ALERT_SORTIE_DONE_TITLE", {"name": Catalog.vehicle_name_spec(v)}],
					["ALERT_SORTIE_DONE_BODY"], [],
					[["ALERT_SHOW"], func() -> void: _show_vehicle(vehicle_id)], 9.0)
		"move":
			show_toast(tr("TOAST_VEH_IN_POSITION").format({"name": Catalog.vehicle_name(v)}), T.OK)


func _on_coal_plant_taken(x: float, y: float) -> void:
	var at := Vector3(x, 0.0, y)
	_alerts.push("info", "coal_plant", ["ALERT_PLANT_TAKEN_TITLE"], ["ALERT_PLANT_TAKEN_BODY", _where_args(at)], [],
			[["ALERT_SHOW"], func() -> void: _focus_point(at)], 12.0)


func _on_coal_plant_lost(x: float, y: float) -> void:
	var at := Vector3(x, 0.0, y)
	_alerts.push("danger", "coal_plant", ["ALERT_PLANT_LOST_TITLE"], ["ALERT_PLANT_LOST_BODY", _where_args(at)], [],
			[["ALERT_SHOW"], func() -> void: _focus_point(at)], 14.0)


func _on_pylon_repaired(left: int, x: float, y: float) -> void:
	var at := Vector3(x, 0.0, y)
	_alerts.push("info", "pole", ["ALERT_PYLON_TITLE"], ["ALERT_PYLON_BODY", {"n": left}] if left > 0 else ["ALERT_PYLON_DONE_BODY"], [],
			[["ALERT_SHOW"], func() -> void: _focus_point(at)], 8.0)


func _on_outpost_up(vehicle_id: int, x: float, y: float) -> void:
	var at := Vector3(x, 0.0, y)
	_alerts.push("info", "outpost", ["ALERT_OUTPOST_UP_TITLE", {"name": Catalog.vehicle_name_spec(_vehicle_by_id(vehicle_id))}],
			["ALERT_OUTPOST_UP_BODY", _where_args(at)], [], [["ALERT_SHOW"], func() -> void: _focus_point(at)], 9.0)


## The dead come for an outpost: stand and shoot, or pack up in time.
func _on_outpost_found(vehicle_id: int, count: int, x: float, y: float) -> void:
	var args := _where_args(Vector3(x, 0.0, y))
	args["n"] = count
	_alerts.push("danger", "outpost", ["ALERT_OUTPOST_FOUND_TITLE", {"name": Catalog.vehicle_name_spec(_vehicle_by_id(vehicle_id))}],
			["ALERT_OUTPOST_FOUND_BODY", args], [], [["ALERT_ORDERS"], func() -> void: _show_vehicle(vehicle_id)], 14.0)


func _petrol_station(id: int) -> Dictionary:
	for st in (world.call("get_petrol_stations") if world.has_method("get_petrol_stations") else []):
		if int(st.get("id", -1)) == id:
			return st
	return {}


func _on_station_claimed(station: int, _x: float, _y: float) -> void:
	var st := _petrol_station(station)
	if st.is_empty():
		return
	var at: Vector3 = st.pos
	var args := _where_args(at)
	args["l"] = roundi(float(st.get("fuel", 0.0)))
	_alerts.push("info", "petrol_station", ["ALERT_STATION_CLAIMED_TITLE"], ["ALERT_STATION_CLAIMED_BODY", args], [],
			[["ALERT_SHOW"], func() -> void: _focus_point(at)], 10.0)


## A fuel run that stopped by itself: the station is dry, the dead keep it, or the way is cut.
func _on_fuel_run_ended(vehicle_id: int, station: int, reason: String) -> void:
	var v := _vehicle_by_id(vehicle_id)
	var st := _petrol_station(station)
	if v.is_empty() or st.is_empty():
		return
	var at: Vector3 = st.pos
	_alerts.push("info" if reason == "empty" else "danger", "petrol_station",
			["ALERT_FUEL_RUN_" + reason.to_upper() + "_TITLE", {"name": Catalog.vehicle_name_spec(v)}],
			["ALERT_FUEL_RUN_" + reason.to_upper() + "_BODY", _where_args(at)], [],
			[["ALERT_ORDERS"], func() -> void: _show_vehicle(vehicle_id)], 11.0)


## Polls the vehicle list for what has no signal of its own: a vehicle that runs dry outside
## (fuel_ok turns false) gets an alert with its position. Also keeps name / kind / position so
## vehicle_lost can still say where it happened.
func _watch_vehicles() -> void:
	if world == null or not world.has_method("get_vehicles"):
		return
	for v in world.call("get_vehicles"):
		var id := int(v.get("id", -1))
		if str(v.get("state", "")) == "destroyed":
			continue
		var fuel := bool(v.get("fuel_ok", true))
		var prev: Dictionary = _veh_seen.get(id, {})
		var pos: Vector3 = build.vehicle_pos(v)
		if not prev.is_empty() and bool(prev.get("fuel_ok", true)) and not fuel and str(v.get("state", "")) != "parked":
			var at := pos
			_alerts.push("danger", "fuel", ["ALERT_VEH_NO_FUEL_TITLE", {"name": Catalog.vehicle_name_spec(v)}],
					["ALERT_VEH_NO_FUEL_BODY", _where_args(pos)], [],
					[["ALERT_SHOW"], func() -> void:
						if _vehicle_by_id(id).is_empty():
							_focus_point(at)
						else:
							_show_vehicle(id)], 12.0)
		_veh_seen[id] = {"kind": str(v.get("kind", "")), "pos": pos, "fuel_ok": fuel,
			"crew": (v.get("crew", []) as Array).size(), "number": int(v.get("number", 0))}


## Cursor tip for the road tools: kind, cells (and how many are skipped), cost, why not.
func _road_tip(tool: String, info: Dictionary) -> void:
	_tip_labels.tier_row.visible = false
	_tip_labels.keys.visible = false
	_tip_labels.name.text = tr(Catalog.name_key(tool))
	var n: int = info.get("count", 0)
	var skip: int = info.get("skip", 0)
	_tip_labels.count.text = tr("TIP_CELLS").format({"n": n}) if skip == 0 \
			else tr("TIP_ROAD_CELLS_SKIP").format({"n": n, "skip": skip})
	_tip_labels.count.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	var mats: int = state.get("materials", 0)
	var cost: int = info.get("cost", 0)
	_tip_labels.cost_row.visible = tool != "road_remove" and n > 0
	_tip_labels.cost.text = Settings.fmt_int(cost)
	_tip_labels.cost.add_theme_color_override(&"font_color", T.DANGER if cost > mats else T.TEXT)
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not info.get("valid", false) and reason != ""
	if _tip_labels.reason.visible:
		_tip_labels.reason.text = _reason_text(reason, str(info.get("requires", "")), cost - mats)
		if reason == "ERR_NOT_RESEARCHED":
			_tip_labels.cost_row.visible = false
	_tip.visible = true
	_tip.reset_size()
	_place_tip()


## Cursor tip for the vehicle order tools: order and vehicle, route length and rough drive time,
## or why not (check_vehicle_order).
func _vehicle_tip(tool: String, info: Dictionary) -> void:
	_tip_labels.tier_row.visible = false
	_tip_labels.cost_row.visible = false
	_tip_labels.keys.visible = false
	var v: Dictionary = info.get("vehicle", {})
	var key := "TIP_" + tool.to_upper()
	if tool == "veh_patrol":
		key = "TIP_VEH_PATROL_2" if bool(info.get("second", false)) else "TIP_VEH_PATROL_1"
	_tip_labels.name.text = tr(key).format({"name": Catalog.vehicle_name(v)})
	var valid: bool = info.get("valid", false)
	_tip_labels.count.text = tr("TIP_DRIVE").format({"m": Settings.fmt_int(roundi(float(info.get("distance", 0.0)))),
			"s": Settings.fmt_int(maxi(1, roundi(float(info.get("eta", 0.0)))))})
	_tip_labels.count.add_theme_color_override(&"font_color", T.ACCENT if valid else T.TEXT_MUTED)
	var reason := str(info.get("reason", ""))
	_tip_labels.reason.visible = not valid and reason != ""
	_tip_labels.reason.text = VehicleSection._reason(reason)
	_tip.visible = true
	_tip.reset_size()
	_place_tip()
