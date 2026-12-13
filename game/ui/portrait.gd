extends Control
## Procedural survivor portrait: a flat, faceless bust lit from the right by a sodium lamp
## against the cool night (BRAND.md §4: warm light, cool dark). Fully deterministic from the
## survivor's `portrait` seed, so the same person always looks the same.

const T := preload("res://ui/tokens.gd")

const SKIN := ["#F0C8A4", "#DDAA82", "#C48A60", "#A56C48", "#7B4F35", "#573826"]
const HAIR := ["#1D1916", "#3A2A1E", "#674830", "#A27848", "#8E8C88", "#C8B489", "#5A2E20"]
const CLOTH := ["#4E5A38", "#3E4D5B", "#5A4938", "#6A6350", "#373F47", "#5B403A", "#465046"]
const SCARF := ["#7A3B30", "#6B6A3A", "#3E5866", "#7D6A4A"]

var seed_value := 0:
	set(v):
		seed_value = v
		queue_redraw()


func _init() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	clip_contents = true


func _draw() -> void:
	var rng := RandomNumberGenerator.new()
	rng.seed = hash(seed_value)
	var w := size.x
	var h := size.y
	var skin := Color(SKIN[rng.randi() % SKIN.size()])
	var hair := Color(HAIR[rng.randi() % HAIR.size()])
	var cloth := Color(CLOTH[rng.randi() % CLOTH.size()])
	var style := rng.randi() % 6       # 0 bald, 1 short, 2 long, 3 bun, 4 beanie, 5 buzz
	var beard := rng.randf() < 0.28
	var scarf := rng.randf() < 0.3
	var collar := rng.randi() % 3      # 0 crew, 1 V, 2 hood
	var head_w := rng.randf_range(0.44, 0.50) * w
	var head_h := rng.randf_range(0.52, 0.58) * h
	var tilt := rng.randf_range(-0.04, 0.04) * w
	var sodium := Color(T.WORLD_SODIUM_LAMP, 0.85)

	# Backdrop: Blackout tinted towards Moonlight, plus a faint warm wash where the lamp is.
	draw_rect(Rect2(Vector2.ZERO, size), T.BG.lerp(T.INFO, 0.10))

	var cx := w * 0.5 + tilt
	var head_c := Vector2(cx, h * 0.42)

	# Long hair sits behind the head and shoulders.
	if style == 2:
		_ellipse(head_c + Vector2(0, h * 0.10), head_w * 0.62, head_h * 0.66, hair)

	# Shoulders and torso with a sodium rim on the lit side.
	var sh := _shoulders(w, h, cx)
	_fill(_offset(sh, Vector2(1.6, -0.8)), sodium)
	_fill(sh, cloth)
	# Shadow side of the torso.
	var shade := PackedVector2Array([sh[0]])
	for i in range(1, sh.size() - 1):
		if sh[i].x <= cx - w * 0.12:
			shade.append(sh[i])
	shade.append(Vector2(cx - w * 0.12, h + 1))
	if shade.size() >= 3:
		draw_colored_polygon(shade, Color(0, 0, 0, 0.18))
	match collar:
		1:
			draw_colored_polygon(PackedVector2Array([Vector2(cx - w * 0.09, h * 0.80), Vector2(cx + w * 0.09, h * 0.80),
					Vector2(cx, h * 0.93)]), skin.darkened(0.25))
		2:
			_ellipse(Vector2(cx, h * 0.80), w * 0.22, h * 0.07, cloth.darkened(0.22))
	if scarf:
		var sc := Color(SCARF[rng.randi() % SCARF.size()])
		draw_colored_polygon(PackedVector2Array([Vector2(cx - w * 0.17, h * 0.77), Vector2(cx + w * 0.17, h * 0.77),
				Vector2(cx + w * 0.14, h * 0.86), Vector2(cx - w * 0.14, h * 0.86)]), sc)

	# Neck.
	draw_rect(Rect2(cx - w * 0.075, h * 0.6, w * 0.15, h * 0.22), skin.darkened(0.22))

	# Ears, then the head: rim, skin, and a shadow crescent for form.
	for side in [-1.0, 1.0]:
		_ellipse(head_c + Vector2(side * head_w * 0.49, h * 0.03), w * 0.045, h * 0.07, skin.darkened(0.12 if side < 0 else 0.0))
	_ellipse(head_c + Vector2(1.6, -0.4), head_w * 0.5, head_h * 0.5, sodium)
	_ellipse(head_c, head_w * 0.5, head_h * 0.5, skin)
	_crescent(head_c, head_w * 0.5, head_h * 0.5, Color(0, 0, 0, 0.14))
	if beard:
		_fill(_arc(head_c, head_w * 0.5, head_h * 0.5, 0.06 * PI, 0.94 * PI, Vector2.ZERO), hair.darkened(0.1))

	# Hair on top.
	match style:
		1:
			_fill(_arc(head_c, head_w * 0.53, head_h * 0.54, PI, TAU, Vector2(0, 0)), hair)
			draw_rect(Rect2(head_c.x - head_w * 0.53, head_c.y - h * 0.02, head_w * 0.12, h * 0.07), hair)
		2:
			_fill(_arc(head_c, head_w * 0.55, head_h * 0.56, PI * 0.95, TAU * 1.025, Vector2.ZERO), hair)
		3:
			_fill(_arc(head_c, head_w * 0.52, head_h * 0.53, PI, TAU, Vector2.ZERO), hair)
			_ellipse(head_c + Vector2(head_w * 0.1, -head_h * 0.56), head_w * 0.2, head_h * 0.14, hair)
		4:
			var cap := cloth.lightened(0.12) if rng.randf() < 0.5 else Color("#3C4A3A")
			_fill(_arc(head_c, head_w * 0.56, head_h * 0.6, PI, TAU, Vector2(0, -h * 0.01)), cap)
			draw_rect(Rect2(head_c.x - head_w * 0.57, head_c.y - h * 0.06, head_w * 1.14, h * 0.07), cap.darkened(0.18))
		5:
			_fill(_arc(head_c, head_w * 0.51, head_h * 0.51, PI * 1.05, TAU * 0.975, Vector2.ZERO),
					Color(hair, 0.75))


func _shoulders(w: float, h: float, cx: float) -> PackedVector2Array:
	var top := h * 0.8
	var pts := PackedVector2Array([Vector2(-w * 0.04, h + 1)])
	# Rounded shoulder line from left to right.
	for i in 17:
		var t := float(i) / 16.0
		var x := lerpf(-w * 0.02, w * 1.02, t) + (cx - w * 0.5)
		var y := top + (h * 0.16) * pow(absf(t - 0.5) * 2.0, 2.0)
		pts.append(Vector2(x, y))
	pts.append(Vector2(w * 1.04, h + 1))
	return pts


## Filled shape with an antialiased edge (polygons alone are aliased at 50 px).
func _fill(pts: PackedVector2Array, col: Color) -> void:
	draw_colored_polygon(pts, col)
	var ring := pts.duplicate()
	ring.append(pts[0])
	draw_polyline(ring, col, 1.0, true)


func _offset(pts: PackedVector2Array, d: Vector2) -> PackedVector2Array:
	var out := PackedVector2Array()
	for p in pts:
		out.append(p + d)
	return out


func _ellipse(c: Vector2, rx: float, ry: float, col: Color) -> void:
	_fill(_arc(c, rx, ry, 0.0, TAU, Vector2.ZERO), col)


## Shadow crescent on the left (unlit) side of an ellipse.
func _crescent(c: Vector2, rx: float, ry: float, col: Color) -> void:
	var outer := _arc(c, rx, ry, PI * 0.5, PI * 1.5, Vector2.ZERO)
	var inner := _arc(c, rx * 0.3, ry, PI * 1.5, PI * 0.5, Vector2.ZERO)
	draw_colored_polygon(outer + inner.slice(1, inner.size() - 1), col)


func _arc(c: Vector2, rx: float, ry: float, a0: float, a1: float, shift: Vector2) -> PackedVector2Array:
	var pts := PackedVector2Array()
	var steps := 28
	var full := absf(a1 - a0) >= TAU - 0.001
	for i in (steps if full else steps + 1):
		var a := lerpf(a0, a1, float(i) / steps)
		pts.append(c + shift + Vector2(cos(a) * rx, sin(a) * ry))
	return pts
