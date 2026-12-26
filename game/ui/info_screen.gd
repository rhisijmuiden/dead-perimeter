extends "res://ui/modal.gd"
## Info screen: which build this is (BuildInfo), update controls and channel switch.
## The Updater autoload does the work; this screen shows its state and its next step.

const ConfirmDialog := preload("res://ui/confirm_dialog.gd")

const CHANNEL_KEYS := {
	BuildInfo.CHANNEL_PRODUCTION: "INFO_BUILD_PRODUCTION",
	BuildInfo.CHANNEL_TEST: "INFO_BUILD_TEST",
	BuildInfo.CHANNEL_DEVELOPMENT: "INFO_BUILD_DEVELOPMENT",
}

var _values := {}
var _channel: HBoxContainer
var _check: Button
var _next: Button
var _status: Label
var _bar: ProgressBar
var _confirm: Control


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
	_channel = UIKit.segmented([[BuildInfo.CHANNEL_PRODUCTION, "INFO_CHANNEL_PRODUCTION"], [BuildInfo.CHANNEL_TEST, "INFO_CHANNEL_TEST"]],
			Settings.update_channel, func(v: String) -> void:
				if v != Settings.update_channel:
					Settings.set_update_channel(v)
					Updater.check())
	grid.add_child(_channel)
	body.add_child(grid)

	var actions := UIKit.hbox(10)
	_check = UIKit.button("INFO_CHECK_UPDATES", "", "rotate")
	_check.pressed.connect(func() -> void: Updater.check())
	actions.add_child(_check)
	_next = UIKit.button("INFO_UPDATE_NOW", "", "update")
	_next.pressed.connect(_on_next)
	actions.add_child(_next)
	body.add_child(actions)

	_bar = ProgressBar.new()
	_bar.max_value = 1.0
	_bar.step = 0.001
	_bar.show_percentage = false
	_bar.custom_minimum_size = Vector2(0, 8)
	body.add_child(_bar)
	_status = UIKit.value_label("BodyMuted")
	_status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	body.add_child(_status)

	body.add_child(HSeparator.new())
	var credits := UIKit.label("INFO_CREDITS", "BodyMuted")
	credits.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	body.add_child(credits)

	var done := UIKit.button("MENU_CLOSE")
	done.size_flags_horizontal = Control.SIZE_SHRINK_END
	done.custom_minimum_size = Vector2(140, 0)
	done.pressed.connect(close)
	body.add_child(done)

	_confirm = ConfirmDialog.new()
	add_child(_confirm)
	Updater.changed.connect(_refresh_update)
	Settings.locale_changed.connect(func(_l: String) -> void: _refresh_update())


func _on_open() -> void:
	var info := BuildInfo.current()
	_show_value("version", info["version"])
	_show_value("channel", tr(CHANNEL_KEYS[info["channel"]]))
	_show_value("date", Settings.fmt_date(info["date"]))
	_show_value("commit", String(info["commit"]).left(7))
	_refresh_update()


## A row without a value (a build from source has no date or commit) is left out.
func _show_value(key: String, text: String) -> void:
	var row: Array = _values[key]
	row[1].text = text
	for c: Control in row:
		c.visible = text != ""


func _process(_delta: float) -> void:
	if visible and Updater.state == Updater.State.DOWNLOADING:
		_show_progress()


func _refresh_update() -> void:
	if not visible:
		return
	var s: int = Updater.state
	var offered: bool = s in [Updater.State.AVAILABLE, Updater.State.DOWNLOADING, Updater.State.READY]
	UIKit.set_segmented(_channel, Settings.update_channel)
	_check.disabled = s in [Updater.State.CHECKING, Updater.State.DOWNLOADING]
	_next.disabled = not Updater.can_install() or s not in [Updater.State.AVAILABLE, Updater.State.READY]
	_next.text = "INFO_INSTALL" if s == Updater.State.READY else "INFO_UPDATE_NOW"
	_next.theme_type_variation = "ButtonPrimary" if not _next.disabled else ""
	_bar.visible = s == Updater.State.DOWNLOADING
	_status.visible = true
	var version := {"v": Updater.offer.get("version", "")}
	match s:
		Updater.State.CHECKING:
			_status.text = tr("UPDATE_CHECKING")
		Updater.State.UP_TO_DATE:
			_status.text = tr("UPDATE_UP_TO_DATE")
		Updater.State.NO_RELEASE:
			_status.text = tr("UPDATE_NONE")
		Updater.State.AVAILABLE:
			_status.text = tr("UPDATE_AVAILABLE").format({"v": version["v"],
					"date": Settings.fmt_date(Updater.offer["date"]), "mb": _mb(Updater.offer["size"])})
		Updater.State.DOWNLOADING:
			_show_progress()
		Updater.State.READY:
			_status.text = tr("UPDATE_READY").format(version)
		Updater.State.FAILED:
			_status.text = tr(Updater.error_key)
		_:
			_status.visible = false
	if offered and not Updater.can_install():
		_status.text += " " + tr("UPDATE_NOT_INSTALLED")


func _show_progress() -> void:
	_bar.value = Updater.progress()
	var size: int = Updater.offer["size"]
	_status.text = tr("UPDATE_DOWNLOADING").format({"done": _mb(int(size * Updater.progress())), "mb": _mb(size)})


func _mb(bytes: int) -> String:
	return str(ceili(bytes / 1048576.0))


func _on_next() -> void:
	if Updater.state == Updater.State.AVAILABLE:
		Updater.download()
	elif get_tree().current_scene.scene_file_path == "res://scenes/game.tscn":
		_confirm.ask("update", "CONFIRM_UPDATE_TITLE", "CONFIRM_UPDATE_BODY", "INFO_INSTALL", "CONFIRM_STAY",
				func() -> void: Updater.install())
	else:
		Updater.install()
