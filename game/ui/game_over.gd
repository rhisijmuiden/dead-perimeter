extends "res://ui/modal.gd"
## Game over screen. Leads with what happened, then the numbers (BRAND.md §8).

signal restart_requested
signal main_menu_requested

var _reason: Label
var _stats := {}


func _ready() -> void:
	closable = false
	set_width(560)
	body.add_theme_constant_override(&"separation", 16)
	var head := UIKit.hbox(14)
	head.add_child(UIKit.icon("horde", 36, T.DANGER))
	head.add_child(UIKit.label("GAMEOVER_TITLE", "DisplayLarge"))
	body.add_child(head)
	_reason = UIKit.value_label("Label")
	_reason.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_reason.add_theme_font_size_override(&"font_size", 18)
	body.add_child(_reason)
	body.add_child(HSeparator.new())

	var grid := HBoxContainer.new()
	grid.add_theme_constant_override(&"separation", 40)
	for pair in [["days", "GAMEOVER_NIGHTS"], ["killed", "GAMEOVER_KILLED"], ["seed", "GAMEOVER_SEED"]]:
		var v := UIKit.vbox(2)
		v.add_child(UIKit.label(pair[1], "HudCaption"))
		var val := UIKit.value_label("HudValueLarge")
		v.add_child(val)
		grid.add_child(v)
		_stats[pair[0]] = val
	body.add_child(grid)

	var actions := UIKit.hbox(10)
	var restart := UIKit.button("GAMEOVER_RESTART", "ButtonPrimary", "rotate")
	restart.pressed.connect(func() -> void: restart_requested.emit())
	actions.add_child(restart)
	var menu := UIKit.button("PAUSE_MAIN_MENU")
	menu.pressed.connect(func() -> void: main_menu_requested.emit())
	actions.add_child(menu)
	body.add_child(actions)


func show_result(reason_key: String, state: Dictionary, seed: int) -> void:
	var reason := tr(reason_key)
	_reason.text = reason if reason != reason_key else tr("GAME_OVER_OVERRUN")
	# Night N follows day N, so on day N only N - 1 nights are behind you (whether you fall on
	# night N or on day N).
	_stats.days.text = Settings.fmt_int(maxi(0, int(state.get("day", 1)) - 1))
	_stats.killed.text = Settings.fmt_int(int(state.get("zombies_killed", 0)))
	_stats.seed.text = str(seed)
	open()
