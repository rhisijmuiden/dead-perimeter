extends Control
## Title screen: logo + tagline, new game with an optional seed, language, info, quit.

const T := preload("res://ui/tokens.gd")
const Backdrop := preload("res://ui/menu_backdrop.gd")
const InfoScene := preload("res://ui/info_screen.tscn")
const ConfirmDialog := preload("res://ui/confirm_dialog.gd")

var _seed: LineEdit
var _lang: HBoxContainer
var _gfx: HBoxContainer
var _vol_master: HBoxContainer
var _vol_effects: HBoxContainer
var _info: Control
var _confirm: Control
var _version: Label
var _fog: CheckButton
var _fog_note: Label
var _pts: CheckButton
var _pts_note: Label


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(Backdrop.new())

	var col := UIKit.vbox(0)
	col.set_anchors_preset(Control.PRESET_LEFT_WIDE)
	col.offset_left = 140
	col.offset_right = 140 + 560
	col.alignment = BoxContainer.ALIGNMENT_CENTER
	col.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(col)

	var logo := TextureRect.new()
	logo.texture = load("res://ui/logo.svg")
	logo.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	logo.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT
	logo.custom_minimum_size = Vector2(500, 195)
	logo.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	col.add_child(logo)
	var tagline := UIKit.label("TAGLINE", "Label", T.TEXT_MUTED)
	tagline.add_theme_font_size_override(&"font_size", T.SIZE_LG)
	col.add_child(UIKit.margin(tagline, 4, 22, 0, 56))

	# New game block.
	var start := UIKit.button("MENU_NEW_GAME", "ButtonPrimary")
	start.add_theme_font_size_override(&"font_size", T.SIZE_LG)
	start.custom_minimum_size = Vector2(380, 54)
	start.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	start.pressed.connect(_start_game)
	col.add_child(start)

	col.add_child(UIKit.margin(UIKit.label("MENU_SEED", "HudCaption"), 0, 18, 0, 6))
	var seed_row := UIKit.hbox(8)
	_seed = LineEdit.new()
	_seed.placeholder_text = "MENU_SEED_PLACEHOLDER"
	_seed.custom_minimum_size = Vector2(330, 0)
	_seed.max_length = 9
	_seed.tooltip_text = "MENU_SEED_HINT"
	_seed.text_changed.connect(_on_seed_changed)
	_seed.text_submitted.connect(func(_t: String) -> void: _start_game())
	seed_row.add_child(_seed)
	var dice := UIKit.button("", "ButtonIcon", "dice")
	dice.tooltip_text = "MENU_SEED_ROLL"
	dice.custom_minimum_size = Vector2(42, 42)
	dice.expand_icon = false
	dice.pressed.connect(func() -> void: _seed.text = str(randi() % 1000000))
	seed_row.add_child(dice)
	col.add_child(seed_row)
	var hint := UIKit.label("MENU_SEED_HINT", "BodyMuted")
	col.add_child(UIKit.margin(hint, 0, 6, 0, 0))

	# Step 3e: fog of war for the dead (default on). Off = every walker is visible.
	var fog_row := UIKit.hbox(12)
	_fog = CheckButton.new()
	_fog.text = "MENU_FOG"
	_fog.tooltip_text = "MENU_FOG_TIP"
	_fog.button_pressed = Settings.fog_of_war
	_fog.toggled.connect(func(on: bool) -> void:
		Settings.fog_of_war = on
		Settings.save()
		_refresh())
	fog_row.add_child(_fog)
	_fog_note = UIKit.value_label("BodyMuted")
	_fog_note.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	fog_row.add_child(_fog_note)
	col.add_child(UIKit.margin(fog_row, 0, 14, 0, 0))

	# Test option: unlimited Research and Command Points (default off).
	var pts_row := UIKit.hbox(12)
	_pts = CheckButton.new()
	_pts.text = "MENU_UNLIMITED_POINTS"
	_pts.tooltip_text = "MENU_UNLIMITED_POINTS_TIP"
	_pts.button_pressed = Settings.unlimited_points
	_pts.toggled.connect(func(on: bool) -> void:
		Settings.unlimited_points = on
		Settings.save()
		_refresh())
	pts_row.add_child(_pts)
	_pts_note = UIKit.value_label("BodyMuted")
	_pts_note.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	pts_row.add_child(_pts_note)
	col.add_child(UIKit.margin(pts_row, 0, 4, 0, 36))

	for pair in [["MENU_INFO", _open_info], ["MENU_QUIT", _ask_quit]]:
		var b := UIKit.button(pair[0], "ButtonMenu")
		b.alignment = HORIZONTAL_ALIGNMENT_LEFT
		b.custom_minimum_size = Vector2(380, 0)
		b.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
		b.pressed.connect(pair[1])
		# Pull the flat menu buttons left so their text lines up with the column edge;
		# the hover bar then sits in the gutter.
		col.add_child(UIKit.margin(b, -T.SPACE_5, 0, 0, 0))

	var lang_row := UIKit.hbox(14)
	var lang_label := UIKit.label("MENU_LANGUAGE", "HudCaption")
	lang_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	lang_row.add_child(lang_label)
	_lang = UIKit.segmented([["en", "LANG_EN"], ["nl", "LANG_NL"]], Settings.locale,
			func(v: String) -> void: Settings.set_locale(v))
	lang_row.add_child(_lang)
	col.add_child(UIKit.margin(lang_row, 0, 28, 0, 0))
	var gfx_row := UIKit.hbox(14)
	var gfx_label := UIKit.label("MENU_GRAPHICS", "HudCaption")
	gfx_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	gfx_row.add_child(gfx_label)
	_gfx = UIKit.segmented(preload("res://ui/pause_menu.gd").GRAPHICS_OPTIONS, Settings.graphics_quality,
			func(v: int) -> void: Settings.set_graphics_quality(v))
	gfx_row.add_child(_gfx)
	col.add_child(UIKit.margin(gfx_row, 0, 10, 0, 0))
	_vol_master = UIKit.percent_slider(Settings.volume_master,
			func(v: int) -> void: Settings.set_volume_master(v))
	_vol_effects = UIKit.percent_slider(Settings.volume_effects,
			func(v: int) -> void: Settings.set_volume_effects(v))
	var vol_row := UIKit.hbox(14)
	for pair in [["AUDIO_MASTER", _vol_master], ["AUDIO_EFFECTS", _vol_effects]]:
		var vol_label := UIKit.label(pair[0], "HudCaption")
		vol_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		vol_row.add_child(vol_label)
		vol_row.add_child(pair[1])
	col.add_child(UIKit.margin(vol_row, 0, 10, 0, 0))

	_version = UIKit.value_label("HudCaption")
	_version.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	_version.position = Vector2(140, -48)
	_version.grow_vertical = Control.GROW_DIRECTION_BEGIN
	_version.offset_top = -48
	_version.offset_bottom = -32
	add_child(_version)

	_info = InfoScene.instantiate()
	add_child(_info)
	_confirm = ConfirmDialog.new()
	add_child(_confirm)
	Settings.locale_changed.connect(func(_l: String) -> void: _refresh())
	_refresh()
	start.grab_focus.call_deferred()


func _refresh() -> void:
	UIKit.set_segmented(_lang, Settings.locale)
	UIKit.set_segmented(_gfx, Settings.graphics_quality)
	UIKit.set_percent(_vol_master, Settings.volume_master)
	UIKit.set_percent(_vol_effects, Settings.volume_effects)
	_fog_note.text = tr("MENU_FOG_ON" if Settings.fog_of_war else "MENU_FOG_OFF")
	_pts_note.text = tr("MENU_UNLIMITED_POINTS_ON" if Settings.unlimited_points else "MENU_UNLIMITED_POINTS_OFF")
	_version.text = tr("MENU_BUILD").format({"v": preload("res://ui/info_screen.gd").version_string()})


func _on_seed_changed(t: String) -> void:
	# Digits only; keep the caret where it was.
	var clean := ""
	for ch in t:
		if ch >= "0" and ch <= "9":
			clean += ch
	if clean != t:
		var caret := _seed.caret_column
		_seed.text = clean
		_seed.caret_column = mini(caret, clean.length())


func _open_info() -> void:
	_info.open()


func _ask_quit() -> void:
	_confirm.ask("close", "CONFIRM_QUIT_TITLE", "CONFIRM_QUIT_BODY_MENU", "CONFIRM_QUIT", "CONFIRM_CANCEL",
			func() -> void: get_tree().quit())


func _start_game() -> void:
	Settings.pending_seed = int(_seed.text) if _seed.text != "" else -1
	get_tree().change_scene_to_file("res://scenes/game.tscn")
