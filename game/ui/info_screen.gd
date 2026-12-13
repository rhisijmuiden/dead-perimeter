extends "res://ui/modal.gd"
## Info screen: build version (DPWorld.get_version()), update controls and channel switch.
## The updater arrives in roadmap step 4, so those controls are shown but disabled.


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
	grid.add_child(UIKit.label("INFO_VERSION", "HudCaption"))
	var ver := UIKit.value_label("HudValue")
	ver.name = "Version"
	grid.add_child(ver)
	grid.add_child(UIKit.label("INFO_CHANNEL", "HudCaption"))
	var channel := UIKit.segmented([["production", "INFO_CHANNEL_PRODUCTION"], ["test", "INFO_CHANNEL_TEST"]],
			"production", func(_v: String) -> void: pass)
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
	var ver: Label = find_child("Version", true, false)
	ver.text = version_string()


static func version_string() -> String:
	if ClassDB.class_exists("DPWorld"):
		return str(ClassDB.class_call_static("DPWorld", "get_version"))
	return "%s (%s)" % [ProjectSettings.get_setting("application/config/version", "?"),
			TranslationServer.translate("INFO_DEV_STUB")]
