extends VBoxContainer
## Selection panel section for building levels (power-grid pass): a building that can grow in
## place (windmill: windmill -> large windmill -> wind turbine) shows its level, what the next
## level gives, "Upgrade" (locked until researched: opens the research node) and "Upgrade all"
## (every building of this kind one level up, lowest first, while materials last).
## Reads get_cell_info() (level, max_level), can_upgrade_building() and preview_upgrade_all();
## every call is guarded so an older core simply hides the section.

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

var world: Node
var hud: Node     # hud.gd (toasts, research panel, poll)

var _cell := Vector2i(-1, -1)
var _kind := ""
var _need := ""   # research node the next level waits for ("" = researched)
var _rows := {}


func _init() -> void:
	add_theme_constant_override(&"separation", 8)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _ready() -> void:
	add_child(_fact_row("level", "upgrade", "SEL_LEVEL"))
	add_child(_fact_row("stat", "power", "SEL_LEVEL_STAT_KW"))
	var up := UIKit.button("", "ButtonPrimary", "upgrade")
	up.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	up.focus_mode = Control.FOCUS_NONE
	up.alignment = HORIZONTAL_ALIGNMENT_LEFT
	up.custom_minimum_size = Vector2(0, 38)
	up.pressed.connect(_on_upgrade)
	add_child(up)
	var all := UIKit.button("", "", "upgrade")
	all.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	all.focus_mode = Control.FOCUS_NONE
	all.alignment = HORIZONTAL_ALIGNMENT_LEFT
	all.custom_minimum_size = Vector2(0, 34)
	all.pressed.connect(_on_upgrade_all)
	add_child(all)
	var note := UIKit.value_label("HudCaption")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(note)
	_rows.merge({"up": up, "all": all, "note": note})


func _fact_row(key: String, icon_name: String, caption: String) -> HBoxContainer:
	var r := UIKit.hbox(8)
	r.add_child(UIKit.icon(icon_name, 14))
	var cap := UIKit.label(caption, "HudCaption")
	r.add_child(cap)
	r.add_child(UIKit.spacer())
	var v := UIKit.value_label("HudValueSmall", T.TEXT)
	v.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	r.add_child(v)
	_rows[key] = v
	_rows[key + "_cap"] = cap
	_rows[key + "_row"] = r
	return r


## Shows the section for a levelled building and returns its level name key (for the header), or
## hides itself and returns "".
func refresh(kind: String, cell: Vector2i, info: Dictionary, state: Dictionary) -> String:
	_cell = cell
	_kind = kind
	var levels: Array = Catalog.LEVELS.get(kind, [])
	var max_level := mini(int(info.get("max_level", 0)), levels.size() - 1)
	var shown := not levels.is_empty() and max_level > 0 and world != null and world.has_method("can_upgrade_building")
	visible = shown
	if not shown:
		return ""
	var level := clampi(int(info.get("level", 0)), 0, levels.size() - 1)
	var top := level >= max_level
	var v: Label = _rows.level
	v.text = tr("SEL_LEVEL_VALUE").format({"n": level + 1, "max": max_level + 1})
	# What this building gives now, and what the next level would give.
	var stat: Array = Catalog.LEVEL_STAT.get(kind, [])
	# The beds row above already shows a top-level tent's beds.
	_rows.stat_row.visible = not stat.is_empty() and not (top and kind == "tent")
	if not stat.is_empty():
		_rows.stat_cap.text = tr(stat[0])
		var now := tr(stat[1]).format({"v": Settings.fmt_int(roundi(float(levels[level][3])))})
		var sv: Label = _rows.stat
		if top:
			sv.text = now
		else:
			sv.text = tr("SEL_LEVEL_ARROW").format({"a": now,
					"b": tr(stat[1]).format({"v": Settings.fmt_int(roundi(float(levels[level + 1][3])))})})
	var up: Button = _rows.up
	var all: Button = _rows.all
	var note: Label = _rows.note
	up.visible = not top
	if top:
		note.text = tr("SEL_LEVEL_TOP")
		note.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	else:
		var cu: Dictionary = world.call("can_upgrade_building", cell)
		var why := str(cu.get("reason", ""))
		var cost := int(cu.get("cost", levels[level + 1][2]))
		var mats: int = state.get("materials", 0)
		_need = str(cu.get("requires", levels[level + 1][1])) if why == "ERR_NOT_RESEARCHED" else ""
		up.text = tr("SEL_LEVEL_UPGRADE").format({"name": tr(levels[level + 1][0])})
		if _need != "":
			up.theme_type_variation = "Button"
			up.icon = UIKit.icon_texture("lock")
			up.disabled = false
			up.tooltip_text = tr("SEL_LEVEL_LOCKED_TIP")
			note.text = tr("SEL_LEVEL_NEEDS").format({"name": tr(Catalog.research_name_key(_need))})
			note.add_theme_color_override(&"font_color", T.TEXT_MUTED)
		else:
			up.theme_type_variation = "ButtonPrimary"
			up.icon = UIKit.icon_texture("upgrade")
			up.tooltip_text = ""
			var short := cost - mats
			up.disabled = not bool(cu.get("valid", false))
			note.text = tr("SEL_LEVEL_COST_SHORT" if short > 0 else "SEL_LEVEL_COST").format({
					"cost": Settings.fmt_int(cost), "short": Settings.fmt_int(maxi(0, short))})
			if why != "" and why != "ERR_NO_MATERIALS":
				note.text = tr(why)
			note.add_theme_color_override(&"font_color", T.DANGER if up.disabled else T.TEXT_MUTED)
	# Upgrade all of this kind (only when more than this one could go up).
	all.visible = false
	if world.has_method("preview_upgrade_all"):
		var p: Dictionary = world.call("preview_upgrade_all", kind)
		var n := int(p.get("upgradable", 0))
		if n > 1:
			all.visible = true
			var can := int(p.get("count", 0))
			all.disabled = can == 0
			all.text = tr("SEL_LEVEL_UPGRADE_ALL").format({"n": Settings.fmt_int(can if can > 0 else n),
					"cost": Settings.fmt_int(int(p.get("cost", 0)) if can > 0 else int(p.get("upgradable_cost", 0)))})
			all.tooltip_text = tr("SEL_LEVEL_UPGRADE_ALL_TIP").format({"n": Settings.fmt_int(n)})
	return Catalog.level_name_key(kind, level)


func _on_upgrade() -> void:
	if world == null:
		return
	if _need != "":
		if hud:
			hud.open_research_panel(false, _need)
		return
	var cu: Dictionary = world.call("can_upgrade_building", _cell)
	var cost := int(cu.get("cost", 0))
	if _cell.x >= 0 and world.call("upgrade_building", _cell):
		if hud:
			hud.show_toast(tr("TOAST_LEVEL_UP").format({"n": Settings.fmt_int(cost)}), T.OK)
	elif hud:
		hud.show_toast(tr(str(cu.get("reason", "ERR_NO_MATERIALS"))), T.DANGER)
	if hud:
		hud.call("_on_poll")


func _on_upgrade_all() -> void:
	if world == null or not world.has_method("upgrade_all_buildings"):
		return
	var p: Dictionary = world.call("preview_upgrade_all", _kind)
	var n: int = world.call("upgrade_all_buildings", _kind)
	if hud:
		if n > 0:
			hud.show_toast(tr("TOAST_LEVEL_UP_ALL").format({"n": Settings.fmt_int(n), "cost": Settings.fmt_int(int(p.get("cost", 0)))}), T.OK)
		else:
			hud.show_toast(tr("ERR_NO_MATERIALS"), T.DANGER)
		hud.call("_on_poll")
