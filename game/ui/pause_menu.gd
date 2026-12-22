extends "res://ui/modal.gd"
## Pause menu (Esc). The game owner pauses the world while this is open.

signal resume_requested
signal info_requested
signal main_menu_requested
signal quit_requested

const GRAPHICS_OPTIONS := [[0, "GFX_LOW"], [1, "GFX_MEDIUM"], [2, "GFX_HIGH"], [3, "GFX_ULTRA"]]

var _lang: HBoxContainer
var _gfx: HBoxContainer
var _vol_master: HBoxContainer
var _vol_effects: HBoxContainer


func _ready() -> void:
	set_width(440)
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
	var gfx_row := UIKit.hbox(12)
	gfx_row.add_child(UIKit.label("MENU_GRAPHICS", "HudCaption"))
	gfx_row.add_child(UIKit.spacer())
	_gfx = UIKit.segmented(GRAPHICS_OPTIONS, Settings.graphics_quality,
			func(v: int) -> void: Settings.set_graphics_quality(v))
	gfx_row.add_child(_gfx)
	body.add_child(gfx_row)
	_vol_master = UIKit.percent_slider(Settings.volume_master,
			func(v: int) -> void: Settings.set_volume_master(v))
	_vol_effects = UIKit.percent_slider(Settings.volume_effects,
			func(v: int) -> void: Settings.set_volume_effects(v))
	for pair in [["AUDIO_MASTER", _vol_master], ["AUDIO_EFFECTS", _vol_effects]]:
		var row := UIKit.hbox(12)
		row.add_child(UIKit.label(pair[0], "HudCaption"))
		row.add_child(UIKit.spacer())
		row.add_child(pair[1])
		body.add_child(row)
	closed.connect(func() -> void: resume_requested.emit())


func _on_open() -> void:
	UIKit.set_segmented(_lang, Settings.locale)
	UIKit.set_segmented(_gfx, Settings.graphics_quality)
	UIKit.set_percent(_vol_master, Settings.volume_master)
	UIKit.set_percent(_vol_effects, Settings.volume_effects)
