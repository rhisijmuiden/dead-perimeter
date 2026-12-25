extends VBoxContainer
## Selection panel section for the artillery (mortar pit, howitzer). Lives inside the HUD's
## selection panel, between the facts and the actions (the crew pips are the panel's own
## workers row):
##  - range (min–max), reload time for the crew it has, the current fire mission (rounds left);
##  - rounds picker 1 / 3 / 6, "Fire mission" (starts the click tool) and "Cease fire".
## A fire mission is an order for every crewed gun of the kind in range (contract), so the
## buttons say so. Reads get_cell_info() and get_state()["artillery"]; every key is optional.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

var world: Node
var build: Node   # build_controller.gd
var hud: Node     # hud.gd (toasts)

var _kind := "mortar"
var _rows := {}


func _init() -> void:
	add_theme_constant_override(&"separation", 8)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	var facts := UIKit.vbox(6)
	facts.add_child(_fact_row("range", "radar", "SEL_ARTY_RANGE"))
	facts.add_child(_fact_row("reload", "clock", "SEL_ARTY_RELOAD"))
	facts.add_child(_fact_row("mission", "kills", "SEL_ARTY_MISSION"))
	add_child(facts)

	var rrow := UIKit.hbox(8)
	rrow.add_child(UIKit.label("CMD_ARTY_ROUNDS", "HudCaption"))
	rrow.add_child(UIKit.spacer())
	var opts: Array = []
	for n in Catalog.ARTY_ROUNDS:
		opts.append([n, str(n)])
	var rounds := UIKit.segmented(opts, Catalog.ARTY_DEFAULT_ROUNDS, _on_rounds, false)
	for b in rounds.get_children():
		(b as Button).auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		(b as Button).custom_minimum_size = Vector2(40, 30)
		(b as Button).alignment = HORIZONTAL_ALIGNMENT_CENTER
	rrow.add_child(rounds)
	add_child(rrow)

	var btns := UIKit.hbox(8)
	var fire := UIKit.button("", "ButtonPrimary", "mortar")
	fire.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	fire.toggle_mode = true
	fire.focus_mode = Control.FOCUS_NONE
	fire.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	fire.custom_minimum_size = Vector2(0, 38)
	fire.pressed.connect(func() -> void:
		if build:
			build.start_arty_tool(_kind))
	btns.add_child(fire)
	var cease := UIKit.button("", "", "pause")
	cease.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	cease.focus_mode = Control.FOCUS_NONE
	cease.custom_minimum_size = Vector2(0, 38)
	cease.pressed.connect(_on_cease)
	btns.add_child(cease)
	add_child(btns)
	var flare_row := UIKit.hbox(8)
	var flare := UIKit.button("CMD_FLARE", "", "flare")
	flare.toggle_mode = true
	flare.focus_mode = Control.FOCUS_NONE
	flare.custom_minimum_size = Vector2(0, 34)
	flare.pressed.connect(func() -> void:
		if build:
			build.start_arty_tool(Catalog.ARTY_FLARES[_kind]))
	flare_row.add_child(flare)
	var flare_note := UIKit.value_label("HudCaption", T.TEXT_MUTED)
	flare_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	flare_note.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	flare_note.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	flare_row.add_child(flare_note)
	add_child(flare_row)
	var note := UIKit.value_label("HudCaption")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(note)
	_rows.merge({"rounds": rounds, "fire": fire, "cease": cease, "note": note, "flare": flare, "flare_note": flare_note})


func _fact_row(key: String, icon_name: String, caption: String) -> HBoxContainer:
	var r := UIKit.hbox(8)
	r.add_child(UIKit.icon(icon_name, 14))
	r.add_child(UIKit.label(caption, "HudCaption"))
	r.add_child(UIKit.spacer())
	var v := UIKit.value_label("HudValueSmall", T.TEXT)
	v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	r.add_child(v)
	_rows[key] = v
	return r


## Shows the section for a gun and returns true, or hides itself and returns false. `status` is
## the selection header's status label (Firing / Ready / No crew replace Staffed).
func refresh(kind: String, info: Dictionary, state: Dictionary, status: Label) -> bool:
	var shown := Catalog.is_artillery(kind)
	visible = shown
	if not shown:
		return false
	_kind = Catalog.ARTY_KINDS[kind]
	var a: Dictionary = Catalog.ARTILLERY[_kind]
	var crew := int(info.get("jobs_filled", 0))
	var jobs := int(info.get("jobs", a.crew))
	var left := int(info.get("rounds_left", 0))
	var firing := left > 0

	var rv: Label = _rows.range
	rv.text = tr("SEL_ARTY_RANGE_VALUE").format({"min": Settings.fmt_int(roundi(float(info.get("min_m", a.min_m)))),
			"max": Settings.fmt_int(roundi(float(info.get("max_m", a.max_m))))})
	var lv: Label = _rows.reload
	if crew <= 0:
		lv.text = "–"
		lv.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	else:
		var s := float(info.get("reload_s", a.reload_s))
		lv.text = tr("SEL_ARTY_RELOAD_VALUE" if crew >= jobs else "SEL_ARTY_RELOAD_SHORT").format(
				{"s": Settings.fmt_float(s, 0 if is_equal_approx(s, roundf(s)) else 1)})
		lv.add_theme_color_override(&"font_color", T.TEXT if crew >= jobs else T.ACCENT)
	var mv: Label = _rows.mission
	if firing:
		mv.text = tr("SEL_ARTY_ROUNDS_LEFT").format({"n": Settings.fmt_int(left)})
		mv.add_theme_color_override(&"font_color", T.ACCENT)
	else:
		mv.text = tr("SEL_ARTY_NO_MISSION")
		mv.add_theme_color_override(&"font_color", T.TEXT_MUTED)

	var rounds := int(build.arty_rounds.get(_kind, Catalog.ARTY_DEFAULT_ROUNDS)) if build else Catalog.ARTY_DEFAULT_ROUNDS
	UIKit.set_segmented(_rows.rounds, rounds)
	var probe: Dictionary = world.call("can_fire_mission", _kind, -1.0, -1.0, 1) if world.has_method("can_fire_mission") else {}
	var supported := world.has_method("fire_mission")
	var fire: Button = _rows.fire
	fire.text = tr("CMD_ARTY_FIRE")
	fire.icon = UIKit.icon_texture(a.icon)
	var aiming: bool = build != null and build.tool == a.tool
	fire.set_pressed_no_signal(aiming)
	fire.disabled = not supported or crew <= 0 or str(probe.get("reason", "")) in ["ERR_NOT_RESEARCHED", "ERR_GAME_OVER"]
	fire.tooltip_text = tr("CMD_ARTY_FIRE_TIP")
	var cease: Button = _rows.cease
	cease.text = tr("CMD_ARTY_CEASE")
	cease.tooltip_text = tr("CMD_ARTY_CEASE_TIP").format({"name": tr(a.name)})
	var st: Dictionary = state.get("artillery", {}).get(_kind, {}) if state.get("artillery", {}) is Dictionary else {}
	cease.disabled = not world.has_method("cease_fire") or (not firing and int(st.get("firing", 0)) == 0 and int(st.get("flares_waiting", 0)) == 0)

	var flare: Button = _rows.flare
	var fa: Dictionary = Catalog.ARTILLERY[Catalog.ARTY_FLARES[_kind]]
	var fs := Catalog.flare_status(world, state, _kind, crew) if world.has_method("can_fire_mission") \
			else {"disabled": true, "key": "", "args": {}}
	flare.disabled = fs.disabled
	flare.tooltip_text = tr("CMD_FLARE_TIP").format({"min": roundi(float(fa.min_m)), "max": roundi(float(fa.max_m)),
			"r": roundi(float(fa.light_m)), "b": int(fa.burn_s), "a": int(fa.ammo)})
	flare.set_pressed_no_signal(build != null and build.tool == fa.tool)
	var fargs: Dictionary = fs.args.duplicate()
	if fargs.has("name"):
		fargs.name = tr(fargs.name)
	(_rows.flare_note as Label).text = tr(fs.key).format(fargs) if fs.key != "" else ""

	var note: Label = _rows.note
	var ncol := T.TEXT_MUTED
	if crew <= 0:
		note.text = tr("SEL_ARTY_NO_CREW_NOTE").format({"n": jobs})
		ncol = T.DANGER
	elif aiming:
		note.text = tr("SEL_ARTY_HINT_AIM")
		ncol = T.ACCENT
	else:
		note.text = tr("SEL_ARTY_FACTS").format({"k": roundi(float(a.kill_m)), "a": int(a.ammo)})
	note.add_theme_color_override(&"font_color", ncol)

	if crew <= 0:
		status.text = tr("SEL_ARTY_NO_CREW")
		status.add_theme_color_override(&"font_color", T.DANGER)
	elif firing:
		status.text = tr("SEL_ARTY_FIRING")
		status.add_theme_color_override(&"font_color", T.ACCENT)
	else:
		status.text = tr("SEL_ARTY_READY")
		status.add_theme_color_override(&"font_color", T.OK)
	return true


func _on_rounds(n: Variant) -> void:
	if build:
		build.set_arty_rounds(_kind, int(n))


func _on_cease() -> void:
	if world and world.has_method("cease_fire"):
		var n := int(world.call("cease_fire", _kind))
		if hud:
			hud.show_toast(tr("TOAST_ARTY_CEASE").format({"n": n}), T.TEXT)
