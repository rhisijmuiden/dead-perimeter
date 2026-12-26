extends "res://ui/modal.gd"
## Info screen: which build this is (BuildInfo), update controls and channel switch.
## The updater is not built yet, so those controls are shown but disabled.

const CHANNEL_KEYS := {
	BuildInfo.CHANNEL_PRODUCTION: "INFO_BUILD_PRODUCTION",
	BuildInfo.CHANNEL_TEST: "INFO_BUILD_TEST",
	BuildInfo.CHANNEL_DEVELOPMENT: "INFO_BUILD_DEVELOPMENT",
}

var _values := {}


func _ready() -> void:
	set_width(560)

	var head := UIKit.hbox(16)
	var logo := TextureRect.new()
	logo.texture = load("res://ui/logo.svg")
	logo.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	logo.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT
	logo.custom_minimum_size = Vector2(210, 82)
	head.add_child(logo)
	head.add_child(UIKit.spacer())
	var close_btn := UIKit.button("", "ButtonIcon", "close")
	close_btn.tooltip_text = "MENU_CLOSE"
	close_btn.focus_mode = Control.FOCUS_NONE  # the Close button below covers keyboard users
	close_btn.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	close_btn.pressed.connect(close)
	head.add_child(close_btn)
	body.add_child(head)

	body.add_child(UIKit.label("INFO_TITLE", "Display"))

	var grid := GridContainer.new()
	grid.columns = 2
	grid.add_theme_constant_override(&"h_separation", 24)
	grid.add_theme_constant_override(&"v_separation", 10)
	for row in [["version", "INFO_VERSION"], ["channel", "INFO_BUILD"], ["date", "INFO_DATE"], ["commit", "INFO_COMMIT"]]:
		var caption := UIKit.label(row[1], "HudCaption")
		var value := UIKit.value_label("HudValue")
		grid.add_child(caption)
		grid.add_child(value)
		_values[row[0]] = [caption, value]
	grid.add_child(UIKit.label("INFO_CHANNEL", "HudCaption"))
	var channel := UIKit.segmented([["production", "INFO_CHANNEL_PRODUCTION"], ["test", "INFO_CHANNEL_TEST"]],
			BuildInfo.current()["channel"], func(_v: String) -> void: pass)
	for b in channel.get_children():
		b.disabled = true
		b.focus_mode = Control.FOCUS_NONE
	grid.add_child(channel)
	body.add_child(grid)

	var actions := UIKit.hbox(10)
	var check := UIKit.button("INFO_CHECK_UPDATES", "", "rotate")
	check.disabled = true
	actions.add_child(check)
	var update := UIKit.button("INFO_UPDATE_NOW", "", "update")
	update.disabled = true
	actions.add_child(update)
	body.add_child(actions)

	var note := UIKit.label("INFO_UPDATER_LATER", "BodyMuted")
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	body.add_child(note)

	body.add_child(HSeparator.new())
	var credits := UIKit.label("INFO_CREDITS", "BodyMuted")
	credits.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	body.add_child(credits)

	var done := UIKit.button("MENU_CLOSE", "ButtonPrimary")
	done.size_flags_horizontal = Control.SIZE_SHRINK_END
	done.custom_minimum_size = Vector2(140, 0)
	done.pressed.connect(close)
	body.add_child(done)


func _on_open() -> void:
	var info := BuildInfo.current()
	_show_value("version", info["version"])
	_show_value("channel", tr(CHANNEL_KEYS[info["channel"]]))
	_show_value("date", Settings.fmt_date(info["date"]))
	_show_value("commit", String(info["commit"]).left(7))


## A row without a value (a build from source has no date or commit) is left out.
func _show_value(key: String, text: String) -> void:
	var row: Array = _values[key]
	row[1].text = text
	for c: Control in row:
		c.visible = text != ""
