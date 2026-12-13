extends "res://ui/modal.gd"
## Pause menu (Esc). The game owner pauses the world while this is open.

signal resume_requested
signal info_requested
signal main_menu_requested
signal quit_requested

var _lang: HBoxContainer


func _ready() -> void:
	set_width(380)
	body.add_theme_constant_override(&"separation", 10)
	body.add_child(UIKit.label("PAUSE_TITLE", "DisplayLarge"))
	var sub := UIKit.label("PAUSE_SUBTITLE", "BodyMuted")
	body.add_child(sub)
	body.add_child(UIKit.margin(Control.new(), 0, 4, 0, 4))

	var resume := UIKit.button("PAUSE_RESUME", "ButtonPrimary")
	resume.pressed.connect(func() -> void: close())
	body.add_child(resume)
	for pair in [["MENU_INFO", info_requested], ["PAUSE_MAIN_MENU", main_menu_requested], ["MENU_QUIT", quit_requested]]:
		var b := UIKit.button(pair[0])
		var sig: Signal = pair[1]
		b.pressed.connect(func() -> void: sig.emit())
		body.add_child(b)

	body.add_child(HSeparator.new())
	var lang_row := UIKit.hbox(12)
	lang_row.add_child(UIKit.label("MENU_LANGUAGE", "HudCaption"))
	lang_row.add_child(UIKit.spacer())
	_lang = UIKit.segmented([["en", "LANG_EN"], ["nl", "LANG_NL"]], Settings.locale,
			func(v: String) -> void: Settings.set_locale(v))
	lang_row.add_child(_lang)
	body.add_child(lang_row)
	closed.connect(func() -> void: resume_requested.emit())


func _on_open() -> void:
	UIKit.set_segmented(_lang, Settings.locale)
