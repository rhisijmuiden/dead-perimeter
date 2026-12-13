extends SceneTree
## Builds res://ui/theme.tres from the brand tokens (night theme).
## Run from the repo root:
##   godot --headless --path game --script res://tools/build_theme.gd
## Re-run whenever brand/tokens.json (mirrored in ui/tokens.gd) changes.

const T := preload("res://ui/tokens.gd")
const OUT := "res://ui/theme.tres"

var theme := Theme.new()
var fonts := {}


func _init() -> void:
	_load_fonts()
	_build()
	var err := ResourceSaver.save(theme, OUT)
	print("build_theme: saved %s (err %d)" % [OUT, err])
	quit(err)


# --- Fonts ------------------------------------------------------------------

func _font_file(path: String) -> FontFile:
	var f: FontFile = load(path)
	return f


func _variation(path: String, tabular: bool) -> FontVariation:
	var v := FontVariation.new()
	v.base_font = _font_file(path)
	if tabular:
		var ts := TextServerManager.get_primary_interface()
		v.opentype_features = {ts.name_to_tag("tnum"): 1}
	return v


func _load_fonts() -> void:
	fonts.body = _variation("res://fonts/barlow-latin-400-normal.woff2", false)
	fonts.body_medium = _variation("res://fonts/barlow-latin-500-normal.woff2", false)
	fonts.body_semibold = _variation("res://fonts/barlow-latin-600-normal.woff2", false)
	fonts.hud_medium = _variation("res://fonts/barlow-condensed-latin-500-normal.woff2", true)
	fonts.hud = _variation("res://fonts/barlow-condensed-latin-600-normal.woff2", true)
	fonts.hud_bold = _variation("res://fonts/barlow-condensed-latin-700-normal.woff2", true)
	fonts.display = _variation("res://fonts/big-shoulders-stencil-latin-700-normal.woff2", false)
	fonts.display_black = _variation("res://fonts/big-shoulders-stencil-latin-900-normal.woff2", false)
	# Small letter-spacing on the stencil face (tokens: tracking.stencil 0.04em).
	for k in ["display", "display_black"]:
		var v: FontVariation = fonts[k]
		v.spacing_glyph = 1


# --- Style boxes ------------------------------------------------------------

## Stamped-steel plate: Gunmetal 82 %, 1 px light top edge, 6 px chamfer on top-left and
## bottom-right (corner_detail = 1 turns the radius into a straight cut).
func _plate(fill: Color = T.PLATE, pad: int = T.SPACE_4) -> StyleBoxFlat:
	var s := StyleBoxFlat.new()
	s.bg_color = fill
	s.corner_radius_top_left = T.CHAMFER
	s.corner_radius_bottom_right = T.CHAMFER
	s.corner_detail = 1
	s.border_width_top = 1
	s.border_color = T.PLATE_EDGE
	s.set_content_margin_all(pad)
	return s


func _box(fill: Color, border: Color = Color.TRANSPARENT, border_w: int = 0, radius: int = 0) -> StyleBoxFlat:
	var s := StyleBoxFlat.new()
	s.bg_color = fill
	s.border_color = border
	s.set_border_width_all(border_w)
	s.set_corner_radius_all(radius)
	s.content_margin_left = T.SPACE_4
	s.content_margin_right = T.SPACE_4
	s.content_margin_top = 9
	s.content_margin_bottom = 9
	return s


func _focus() -> StyleBoxFlat:
	var s := StyleBoxFlat.new()
	s.draw_center = false
	s.border_color = T.ACCENT
	s.set_border_width_all(2)
	s.set_expand_margin_all(3)
	return s


## Switch icon for CheckButton: 40x20 track, 14 px knob.
func _toggle(on: bool, disabled: bool) -> ImageTexture:
	var w := 40
	var h := 20
	var img := Image.create(w, h, false, Image.FORMAT_RGBA8)
	img.fill(Color(0, 0, 0, 0))
	var track := T.ACCENT if on else Color(T.SURFACE_RAISED, 1.0)
	var edge := T.ACCENT if on else T.TEXT_MUTED
	var knob := T.ON_ACCENT if on else T.TEXT_MUTED
	if disabled:
		track = Color(track, 0.4)
		edge = Color(edge, 0.4)
		knob = Color(knob, 0.5)
	for y in h:
		for x in w:
			var border := x == 0 or y == 0 or x == w - 1 or y == h - 1
			img.set_pixel(x, y, edge if border else track)
	var kx := w - 17 if on else 3
	for y in range(3, h - 3):
		for x in range(kx, kx + 14):
			img.set_pixel(x, y, knob)
	return ImageTexture.create_from_image(img)


## Square slider grabber (stencil look, no round knobs), drawn into an ImageTexture.
func _grabber(col: Color, w := 10, h := 18) -> ImageTexture:
	var img := Image.create(w, h, false, Image.FORMAT_RGBA8)
	img.fill(col)
	return ImageTexture.create_from_image(img)


func _empty() -> StyleBoxEmpty:
	return StyleBoxEmpty.new()


# --- Theme ------------------------------------------------------------------

func _label_variant(name: String, font: Font, size: int, color: Color) -> void:
	theme.set_type_variation(name, "Label")
	theme.set_font(&"font", name, font)
	theme.set_font_size(&"font_size", name, size)
	theme.set_color(&"font_color", name, color)


func _button_colors(type: String, normal: Color, hover: Color, pressed: Color, disabled: Color) -> void:
	theme.set_color(&"font_color", type, normal)
	theme.set_color(&"font_hover_color", type, hover)
	theme.set_color(&"font_pressed_color", type, pressed)
	theme.set_color(&"font_hover_pressed_color", type, pressed)
	theme.set_color(&"font_focus_color", type, hover)
	theme.set_color(&"font_disabled_color", type, disabled)
	theme.set_color(&"icon_normal_color", type, normal)
	theme.set_color(&"icon_hover_color", type, hover)
	theme.set_color(&"icon_pressed_color", type, pressed)
	theme.set_color(&"icon_hover_pressed_color", type, pressed)
	theme.set_color(&"icon_focus_color", type, hover)
	theme.set_color(&"icon_disabled_color", type, disabled)


func _build() -> void:
	theme.default_font = fonts.body
	theme.default_font_size = T.SIZE_BASE

	# Label (body text) and HUD variants.
	theme.set_color(&"font_color", "Label", T.TEXT)
	theme.set_font(&"font", "Label", fonts.body)
	theme.set_font_size(&"font_size", "Label", T.SIZE_BASE)
	theme.set_constant(&"line_spacing", "Label", 3)

	_label_variant("BodyMuted", fonts.body, 14, T.TEXT_MUTED)
	_label_variant("BodyStrong", fonts.body_semibold, 14, T.TEXT)
	_label_variant("HudCaption", fonts.hud_medium, 13, T.TEXT_MUTED)
	_label_variant("HudLabel", fonts.hud, T.SIZE_BASE, T.TEXT)
	_label_variant("HudValue", fonts.hud, 23, T.TEXT)
	_label_variant("HudValueSmall", fonts.hud_medium, T.SIZE_BASE, T.TEXT_MUTED)
	_label_variant("HudValueLarge", fonts.hud, 30, T.TEXT)
	_label_variant("HudTitle", fonts.hud_bold, 19, T.TEXT)
	_label_variant("HudStrong", fonts.hud_bold, T.SIZE_BASE, T.TEXT)
	_label_variant("Display", fonts.display, 30, T.TEXT)
	_label_variant("DisplayLarge", fonts.display, T.SIZE_3XL, T.TEXT)
	_label_variant("DisplayHuge", fonts.display_black, T.SIZE_4XL, T.TEXT)

	# Key hint chip ("R", "F1"): 2 px radius is allowed on small chips.
	_label_variant("KeyChip", fonts.hud, 12, T.TEXT_MUTED)
	var chip := _box(Color.TRANSPARENT, T.LINE, 1, T.RADIUS_SM)
	chip.content_margin_left = 5
	chip.content_margin_right = 5
	chip.content_margin_top = 1
	chip.content_margin_bottom = 1
	theme.set_stylebox(&"normal", "KeyChip", chip)
	theme.set_constant(&"line_spacing", "KeyChip", 0)

	# Panels.
	theme.set_stylebox(&"panel", "PanelContainer", _plate())
	theme.set_stylebox(&"panel", "Panel", _plate())
	theme.set_type_variation("Plate", "PanelContainer")
	theme.set_stylebox(&"panel", "Plate", _plate())
	theme.set_type_variation("PlateFlush", "PanelContainer")
	theme.set_stylebox(&"panel", "PlateFlush", _plate(T.PLATE, 0))
	var modal := _plate(Color(T.SURFACE, 0.97), T.SPACE_7)
	modal.shadow_color = Color(0, 0, 0, 0.45)
	modal.shadow_size = 24
	modal.shadow_offset = Vector2(0, 10)
	theme.set_type_variation("PlateModal", "PanelContainer")
	theme.set_stylebox(&"panel", "PlateModal", modal)
	var top := StyleBoxFlat.new()
	top.bg_color = Color(T.BG, 0.90)
	top.border_width_bottom = 1
	top.border_color = T.LINE
	theme.set_type_variation("TopBar", "PanelContainer")
	theme.set_stylebox(&"panel", "TopBar", top)
	theme.set_type_variation("Scrim", "PanelContainer")
	theme.set_stylebox(&"panel", "Scrim", _box(Color(T.BG, 0.78)))
	# Tinted icon badge behind alert icons; colour is overridden per alert.
	theme.set_type_variation("Badge", "PanelContainer")
	theme.set_stylebox(&"panel", "Badge", _box(Color(T.TEXT, 0.08)))

	# Buttons: stamped steel, Sodium focus ring.
	theme.set_font(&"font", "Button", fonts.hud)
	theme.set_font_size(&"font_size", "Button", T.SIZE_BASE + 1)
	theme.set_constant(&"h_separation", "Button", T.SPACE_3)
	theme.set_constant(&"icon_max_width", "Button", 18)
	theme.set_stylebox(&"normal", "Button", _box(Color(T.SURFACE_RAISED, 0.5), T.LINE, 1))
	theme.set_stylebox(&"hover", "Button", _box(T.SURFACE_RAISED, T.LINE, 1))
	theme.set_stylebox(&"pressed", "Button", _box(Color(T.SURFACE_RAISED, 0.8), T.ACCENT, 1))
	theme.set_stylebox(&"hover_pressed", "Button", _box(T.SURFACE_RAISED, T.ACCENT, 1))
	theme.set_stylebox(&"disabled", "Button", _box(Color(T.SURFACE_RAISED, 0.2), Color(T.LINE, 0.6), 1))
	theme.set_stylebox(&"focus", "Button", _focus())
	_button_colors("Button", T.TEXT, T.TEXT, T.TEXT, T.TEXT_MUTED)

	theme.set_type_variation("ButtonPrimary", "Button")
	theme.set_font(&"font", "ButtonPrimary", fonts.hud_bold)
	theme.set_stylebox(&"normal", "ButtonPrimary", _box(T.ACCENT, T.ACCENT, 1))
	theme.set_stylebox(&"hover", "ButtonPrimary", _box(T.ACCENT.lightened(0.12), T.ACCENT.lightened(0.12), 1))
	theme.set_stylebox(&"pressed", "ButtonPrimary", _box(T.ACCENT.darkened(0.1), T.ACCENT.darkened(0.1), 1))
	theme.set_stylebox(&"hover_pressed", "ButtonPrimary", _box(T.ACCENT.darkened(0.1), T.ACCENT.darkened(0.1), 1))
	_button_colors("ButtonPrimary", T.ON_ACCENT, T.ON_ACCENT, T.ON_ACCENT, T.TEXT_MUTED)

	# Segmented toggles (EN/NL, speed). Pressed = Sodium fill with Blackout text.
	theme.set_type_variation("ButtonSeg", "Button")
	theme.set_font(&"font", "ButtonSeg", fonts.hud_bold)
	theme.set_font_size(&"font_size", "ButtonSeg", 15)
	var seg_n := _box(Color.TRANSPARENT, T.LINE, 1)
	seg_n.content_margin_left = 11
	seg_n.content_margin_right = 11
	seg_n.content_margin_top = 7
	seg_n.content_margin_bottom = 7
	var seg_h := seg_n.duplicate() as StyleBoxFlat
	seg_h.bg_color = Color(T.SURFACE_RAISED, 0.7)
	var seg_p := seg_n.duplicate() as StyleBoxFlat
	seg_p.bg_color = T.ACCENT
	seg_p.border_color = T.ACCENT
	var seg_d := seg_n.duplicate() as StyleBoxFlat
	seg_d.border_color = Color(T.LINE, 0.6)
	theme.set_stylebox(&"normal", "ButtonSeg", seg_n)
	theme.set_stylebox(&"hover", "ButtonSeg", seg_h)
	theme.set_stylebox(&"pressed", "ButtonSeg", seg_p)
	theme.set_stylebox(&"hover_pressed", "ButtonSeg", seg_p)
	theme.set_stylebox(&"disabled", "ButtonSeg", seg_d)
	theme.set_color(&"font_color", "ButtonSeg", T.TEXT_MUTED)
	theme.set_color(&"font_hover_color", "ButtonSeg", T.TEXT)
	theme.set_color(&"font_pressed_color", "ButtonSeg", T.ON_ACCENT)
	theme.set_color(&"font_hover_pressed_color", "ButtonSeg", T.ON_ACCENT)
	theme.set_color(&"font_focus_color", "ButtonSeg", T.TEXT)
	theme.set_color(&"font_disabled_color", "ButtonSeg", Color(T.TEXT_MUTED, 0.75))
	theme.set_color(&"icon_normal_color", "ButtonSeg", T.TEXT_MUTED)
	theme.set_color(&"icon_hover_color", "ButtonSeg", T.TEXT)
	theme.set_color(&"icon_pressed_color", "ButtonSeg", T.ON_ACCENT)
	theme.set_color(&"icon_hover_pressed_color", "ButtonSeg", T.ON_ACCENT)

	# Quiet icon button (menu).
	theme.set_type_variation("ButtonIcon", "Button")
	var ib := _box(Color.TRANSPARENT, T.LINE, 1, T.RADIUS_SM)
	ib.set_content_margin_all(8)
	var ibh := ib.duplicate() as StyleBoxFlat
	ibh.bg_color = Color(T.SURFACE_RAISED, 0.7)
	theme.set_stylebox(&"normal", "ButtonIcon", ib)
	theme.set_constant(&"icon_max_width", "ButtonIcon", 22)
	theme.set_stylebox(&"hover", "ButtonIcon", ibh)
	theme.set_stylebox(&"pressed", "ButtonIcon", ibh)
	var ibd := ib.duplicate() as StyleBoxFlat
	ibd.border_color = Color(T.LINE, 0.45)
	theme.set_stylebox(&"disabled", "ButtonIcon", ibd)
	_button_colors("ButtonIcon", T.TEXT_MUTED, T.TEXT, T.ACCENT, Color(T.TEXT_MUTED, 0.5))

	# Large menu button on the title screen: flat until hovered, then a Sodium bar on the left.
	theme.set_type_variation("ButtonMenu", "Button")
	theme.set_font(&"font", "ButtonMenu", fonts.hud)
	theme.set_font_size(&"font_size", "ButtonMenu", T.SIZE_LG)
	var mb := StyleBoxFlat.new()
	mb.bg_color = Color.TRANSPARENT
	mb.content_margin_left = T.SPACE_5
	mb.content_margin_right = T.SPACE_5
	mb.content_margin_top = 10
	mb.content_margin_bottom = 10
	var mbh := mb.duplicate() as StyleBoxFlat
	mbh.bg_color = Color(T.SURFACE_RAISED, 0.55)
	mbh.border_width_left = 3
	mbh.border_color = T.ACCENT
	mbh.content_margin_left = T.SPACE_5 - 3 + 3
	theme.set_stylebox(&"normal", "ButtonMenu", mb)
	theme.set_stylebox(&"hover", "ButtonMenu", mbh)
	theme.set_stylebox(&"pressed", "ButtonMenu", mbh)
	theme.set_stylebox(&"focus", "ButtonMenu", _focus())
	_button_colors("ButtonMenu", T.TEXT, T.TEXT, T.ACCENT, T.TEXT_MUTED)

	# Build tile. Fill stays on Gunmetal so Flare cost text keeps >= 4.5:1 (never on Steel).
	theme.set_type_variation("BuildTile", "Button")
	theme.set_font(&"font", "BuildTile", fonts.hud)
	theme.set_font_size(&"font_size", "BuildTile", T.SIZE_BASE)
	var tn := _box(Color(T.SURFACE, 0.9), Color(T.LINE, 0.9), 1)
	tn.set_content_margin_all(T.SPACE_3)
	var th := tn.duplicate() as StyleBoxFlat
	th.bg_color = T.SURFACE_HOVER
	th.border_color = Color(T.TEXT_MUTED, 0.7)
	var tp := tn.duplicate() as StyleBoxFlat
	tp.bg_color = T.SURFACE_HOVER
	tp.border_color = T.ACCENT
	tp.set_border_width_all(2)
	tp.shadow_color = Color(T.ACCENT, 0.22)
	tp.shadow_size = 10
	theme.set_stylebox(&"normal", "BuildTile", tn)
	theme.set_stylebox(&"hover", "BuildTile", th)
	theme.set_stylebox(&"pressed", "BuildTile", tp)
	theme.set_stylebox(&"hover_pressed", "BuildTile", tp)
	theme.set_stylebox(&"disabled", "BuildTile", tn)
	theme.set_stylebox(&"focus", "BuildTile", _empty())
	_button_colors("BuildTile", T.TEXT, T.TEXT, T.ACCENT, T.TEXT_MUTED)

	# LineEdit (seed field).
	theme.set_font(&"font", "LineEdit", fonts.hud)
	theme.set_font_size(&"font_size", "LineEdit", T.SIZE_MD)
	var le := _box(Color(T.BG, 0.85), T.LINE, 1, T.RADIUS_SM)
	le.content_margin_top = 8
	le.content_margin_bottom = 8
	var lef := le.duplicate() as StyleBoxFlat
	lef.border_color = T.ACCENT
	theme.set_stylebox(&"normal", "LineEdit", le)
	theme.set_stylebox(&"focus", "LineEdit", lef)
	theme.set_stylebox(&"read_only", "LineEdit", le)
	theme.set_color(&"font_color", "LineEdit", T.TEXT)
	theme.set_color(&"font_placeholder_color", "LineEdit", T.TEXT_MUTED)
	theme.set_color(&"caret_color", "LineEdit", T.ACCENT)
	theme.set_color(&"selection_color", "LineEdit", Color(T.ACCENT, 0.35))

	# CheckButton / CheckBox text.
	for t in ["CheckBox", "CheckButton"]:
		theme.set_font(&"font", t, fonts.hud)
		theme.set_font_size(&"font_size", t, T.SIZE_BASE)
		theme.set_stylebox(&"normal", t, _empty())
		theme.set_stylebox(&"hover", t, _empty())
		theme.set_stylebox(&"pressed", t, _empty())
		theme.set_stylebox(&"hover_pressed", t, _empty())
		theme.set_stylebox(&"focus", t, _focus())
		_button_colors(t, T.TEXT, T.TEXT, T.TEXT, T.TEXT_MUTED)

	# Progress bars: 6 px track on Steel, fill per state.
	var track := _box(T.SURFACE_RAISED)
	track.set_content_margin_all(0)
	theme.set_stylebox(&"background", "ProgressBar", track)
	theme.set_stylebox(&"fill", "ProgressBar", _box(T.ACCENT))
	theme.set_constant(&"outline_size", "ProgressBar", 0)
	for pair in [["BarOk", T.OK], ["BarAccent", T.ACCENT], ["BarDanger", T.DANGER], ["BarInfo", T.INFO]]:
		theme.set_type_variation(pair[0], "ProgressBar")
		var f := _box(pair[1])
		f.set_content_margin_all(0)
		theme.set_stylebox(&"fill", pair[0], f)
		theme.set_stylebox(&"background", pair[0], track)

	# Separators.
	var sep := StyleBoxLine.new()
	sep.color = T.LINE
	sep.thickness = 1
	theme.set_stylebox(&"separator", "HSeparator", sep)
	theme.set_constant(&"separation", "HSeparator", T.SPACE_4)
	var vsep := StyleBoxLine.new()
	vsep.color = Color(T.LINE, 0.8)
	vsep.thickness = 1
	vsep.vertical = true
	theme.set_stylebox(&"separator", "VSeparator", vsep)
	theme.set_constant(&"separation", "VSeparator", 1)

	# Tooltips.
	theme.set_stylebox(&"panel", "TooltipPanel", _plate(Color(T.SURFACE, 0.96), T.SPACE_3))
	theme.set_font(&"font", "TooltipLabel", fonts.hud)
	theme.set_font_size(&"font_size", "TooltipLabel", 14)
	theme.set_color(&"font_color", "TooltipLabel", T.TEXT)

	# Category tabs on the build bar: flat, Sodium underline when active (mockup).
	theme.set_type_variation("ButtonTab", "Button")
	theme.set_font(&"font", "ButtonTab", fonts.hud)
	theme.set_font_size(&"font_size", "ButtonTab", T.SIZE_BASE + 1)
	var tab_n := _box(Color.TRANSPARENT)
	tab_n.content_margin_left = T.SPACE_5
	tab_n.content_margin_right = T.SPACE_5
	tab_n.content_margin_top = 8
	tab_n.content_margin_bottom = 9
	tab_n.border_width_bottom = 2
	tab_n.border_color = Color(T.LINE, 0.0)
	var tab_h := tab_n.duplicate() as StyleBoxFlat
	tab_h.bg_color = Color(T.SURFACE_RAISED, 0.45)
	var tab_p := tab_n.duplicate() as StyleBoxFlat
	tab_p.bg_color = Color(T.ACCENT, 0.08)
	tab_p.border_color = T.ACCENT
	theme.set_stylebox(&"normal", "ButtonTab", tab_n)
	theme.set_stylebox(&"hover", "ButtonTab", tab_h)
	theme.set_stylebox(&"pressed", "ButtonTab", tab_p)
	theme.set_stylebox(&"hover_pressed", "ButtonTab", tab_p)
	theme.set_stylebox(&"focus", "ButtonTab", _focus())
	theme.set_constant(&"icon_max_width", "ButtonTab", 18)
	theme.set_constant(&"h_separation", "ButtonTab", T.SPACE_3)
	_button_colors("ButtonTab", T.TEXT_MUTED, T.TEXT, T.ACCENT, Color(T.TEXT_MUTED, 0.6))
	theme.set_color(&"font_hover_pressed_color", "ButtonTab", T.ACCENT)
	theme.set_color(&"icon_hover_pressed_color", "ButtonTab", T.ACCENT)

	# List row (survivor list, job priority): flat, raised on hover, Sodium ring on focus.
	theme.set_type_variation("ButtonRow", "Button")
	var row_n := _box(Color.TRANSPARENT)
	row_n.set_content_margin_all(T.SPACE_2)
	var row_h := row_n.duplicate() as StyleBoxFlat
	row_h.bg_color = T.SURFACE_HOVER
	theme.set_stylebox(&"normal", "ButtonRow", row_n)
	theme.set_stylebox(&"hover", "ButtonRow", row_h)
	theme.set_stylebox(&"pressed", "ButtonRow", row_h)
	theme.set_stylebox(&"hover_pressed", "ButtonRow", row_h)
	theme.set_stylebox(&"disabled", "ButtonRow", row_n)
	var row_f := _focus()
	row_f.set_expand_margin_all(0)
	theme.set_stylebox(&"focus", "ButtonRow", row_f)
	_button_colors("ButtonRow", T.TEXT, T.TEXT, T.TEXT, T.TEXT_MUTED)

	# CheckButton switch: square track and knob (stencil look), Sodium when on.
	for state in [["checked", true, false], ["unchecked", false, false],
			["checked_disabled", true, true], ["unchecked_disabled", false, true]]:
		theme.set_icon(StringName(state[0]), "CheckButton", _toggle(state[1], state[2]))
		theme.set_icon(StringName(state[0] + "_mirrored"), "CheckButton", _toggle(state[1], state[2]))
	theme.set_constant(&"h_separation", "CheckButton", T.SPACE_4)
	theme.set_constant(&"icon_max_width", "CheckButton", 0)

	# Slider (switchboard threshold): Steel track, Sodium fill and grabber.
	var sl_track := _box(T.SURFACE_RAISED)
	sl_track.set_content_margin_all(3)
	var sl_fill := _box(T.ACCENT)
	sl_fill.set_content_margin_all(3)
	theme.set_stylebox(&"slider", "HSlider", sl_track)
	theme.set_stylebox(&"grabber_area", "HSlider", sl_fill)
	theme.set_stylebox(&"grabber_area_highlight", "HSlider", sl_fill)
	theme.set_stylebox(&"focus", "HSlider", _focus())
	theme.set_icon(&"grabber", "HSlider", _grabber(T.TEXT))
	theme.set_icon(&"grabber_highlight", "HSlider", _grabber(T.ACCENT))
	theme.set_icon(&"grabber_disabled", "HSlider", _grabber(T.TEXT_MUTED))
	theme.set_icon(&"tick", "HSlider", _grabber(T.LINE, 2, 8))

	# Scrollbars kept thin.
	for sb in ["VScrollBar", "HScrollBar"]:
		theme.set_stylebox(&"scroll", sb, _box(Color(T.SURFACE_RAISED, 0.4)))
		theme.set_stylebox(&"grabber", sb, _box(T.LINE))
		theme.set_stylebox(&"grabber_highlight", sb, _box(T.TEXT_MUTED))
		theme.set_stylebox(&"grabber_pressed", sb, _box(T.ACCENT))
