class_name UIKit
## Small factory helpers so code-built UI stays consistent with the theme.
## Text passed to these helpers should be an i18n key; Godot's auto-translation
## turns it into the active language and updates it when the locale changes.

const T := preload("res://ui/tokens.gd")

static var _icon_cache := {}


static func icon_texture(name: String, art := false) -> Texture2D:
	var path := "res://ui/icons/%s%s.svg" % ["art/" if art else "", name]
	if not _icon_cache.has(path):
		_icon_cache[path] = load(path)
	return _icon_cache[path]


static func label(text: String, variation := "", color := Color(0, 0, 0, 0)) -> Label:
	var l := Label.new()
	l.text = text
	if variation != "":
		l.theme_type_variation = variation
	if color.a > 0.0:
		l.add_theme_color_override(&"font_color", color)
	l.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return l


## Label whose text is set from code (already translated); disables auto-translation
## so dynamic values such as numbers are never looked up as keys.
static func value_label(variation := "HudValue", color := Color(0, 0, 0, 0)) -> Label:
	var l := label("", variation, color)
	l.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	return l


static func icon(name: String, size := 20, color := T.TEXT_MUTED, art := false) -> TextureRect:
	var r := TextureRect.new()
	r.texture = icon_texture(name, art)
	r.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	r.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	r.custom_minimum_size = Vector2(size, size)
	r.modulate = color
	r.mouse_filter = Control.MOUSE_FILTER_IGNORE
	r.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	return r


static func key_chip(text: String) -> Label:
	var l := label(text, "KeyChip")
	l.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	l.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	l.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	l.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	return l


static func hbox(sep := 8) -> HBoxContainer:
	var b := HBoxContainer.new()
	b.add_theme_constant_override(&"separation", sep)
	b.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return b


static func vbox(sep := 4) -> VBoxContainer:
	var b := VBoxContainer.new()
	b.add_theme_constant_override(&"separation", sep)
	b.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return b


static func plate(variation := "Plate") -> PanelContainer:
	var p := PanelContainer.new()
	p.theme_type_variation = variation
	p.mouse_filter = Control.MOUSE_FILTER_STOP
	return p


static func button(text: String, variation := "", icon_name := "") -> Button:
	var b := Button.new()
	b.text = text
	if variation != "":
		b.theme_type_variation = variation
	if icon_name != "":
		b.icon = icon_texture(icon_name)
	return b


static func spacer() -> Control:
	var c := Control.new()
	c.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	c.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return c


static func margin(child: Control, l: int, t: int, r: int, b: int) -> MarginContainer:
	var m := MarginContainer.new()
	m.add_theme_constant_override(&"margin_left", l)
	m.add_theme_constant_override(&"margin_top", t)
	m.add_theme_constant_override(&"margin_right", r)
	m.add_theme_constant_override(&"margin_bottom", b)
	m.mouse_filter = Control.MOUSE_FILTER_IGNORE
	m.add_child(child)
	return m


## Segmented toggle group. Returns the HBox; buttons carry meta "value".
static func segmented(options: Array, selected: Variant, on_pick: Callable, focusable := true) -> HBoxContainer:
	var box := hbox(0)
	var group := ButtonGroup.new()
	for opt in options:
		var b := Button.new()
		b.text = str(opt[1])
		b.theme_type_variation = "ButtonSeg"
		b.toggle_mode = true
		b.button_group = group
		b.set_meta("value", opt[0])
		b.button_pressed = opt[0] == selected
		if not focusable:
			b.focus_mode = Control.FOCUS_NONE
		b.pressed.connect(func() -> void: on_pick.call(opt[0]))
		box.add_child(b)
	return box


static func set_segmented(box: HBoxContainer, value: Variant) -> void:
	for b in box.get_children():
		if b is Button:
			b.set_pressed_no_signal(b.get_meta("value") == value)


## 0..100 % slider with its value next to it. Returns the HBox; refresh with set_percent().
static func percent_slider(value: int, on_change: Callable) -> HBoxContainer:
	var box := hbox(10)
	var s := HSlider.new()
	s.max_value = 100
	s.step = 5
	s.custom_minimum_size = Vector2(180, 0)
	s.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	box.add_child(s)
	var l := value_label("HudCaption")
	l.custom_minimum_size = Vector2(44, 0)
	l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	box.add_child(l)
	set_percent(box, value)
	s.value_changed.connect(func(v: float) -> void:
		l.text = "%d%%" % int(v)
		on_change.call(int(v)))
	return box


static func set_percent(box: HBoxContainer, value: int) -> void:
	(box.get_child(0) as HSlider).set_value_no_signal(value)
	(box.get_child(1) as Label).text = "%d%%" % value


## Reduced-motion aware tween helper: jumps straight to the end state when motion is off.
static func motion_ok() -> bool:
	var s := Engine.get_main_loop() as SceneTree
	if s == null:
		return true
	var settings := s.root.get_node_or_null("Settings")
	return settings == null or not settings.reduce_motion


## Translates a text spec in the active locale. A spec is a plain String (already final text),
## a key String wrapped as [key] or [key, args]. Int args are formatted with the locale's digit
## grouping. If args has an int "n" equal to 1 and a KEY_ONE translation exists, that singular
## form is used (EN walker / NL loper). An Array arg is itself a spec (translated nested).
static func trf(spec: Variant) -> String:
	if spec is String:
		return spec
	if not (spec is Array) or spec.is_empty():
		return ""
	var key: String = spec[0]
	var args: Dictionary = spec[1] if spec.size() > 1 else {}
	if args.get("n", -1) is int and args.get("n", -1) == 1:
		var one := key + "_ONE"
		if TranslationServer.translate(one) != one:
			key = one
	var out := args.duplicate()
	var s := Engine.get_main_loop() as SceneTree
	var settings: Node = s.root.get_node_or_null("Settings") if s else null
	for k in out:
		if out[k] is int and settings:
			out[k] = settings.fmt_int(out[k])
		elif out[k] is Array:
			out[k] = trf(out[k])  # nested spec, e.g. a structure name
	var text := String(TranslationServer.translate(key))
	return text.format(out) if not out.is_empty() else text
