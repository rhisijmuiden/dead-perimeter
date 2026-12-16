extends Control
## Title-screen backdrop: the logo's floor plan drawn as a huge isometric survey on the
## night ground: a faint 2:1 grid, the perimeter (Bone) with its gate, the keep (Sodium)
## with its staggered gate, and walkers drifting in from the dark. One slow sodium
## searchlight sweep is the only ambient motion; it stops with reduce_motion.

const T := preload("res://ui/tokens.gd")

var _t := 0.0
var _walkers: Array[Vector2] = []   # polar: (angle, radius factor)
var _rng := RandomNumberGenerator.new()


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_rng.seed = 13
	for i in 70:
		_walkers.append(Vector2(_rng.randf() * TAU, _rng.randf_range(1.12, 1.9)))


func _process(delta: float) -> void:
	if UIKit.motion_ok():
		_t += delta
		for i in _walkers.size():
			var w := _walkers[i]
			w.y -= delta * 0.006
			if w.y < 1.08:
				w = Vector2(_rng.randf() * TAU, _rng.randf_range(1.7, 1.95))
			_walkers[i] = w
		queue_redraw()


## Isometric projection of plan coordinates (diamond = 2:1).
func _iso(c: Vector2, p: Vector2, s: float) -> Vector2:
	return c + Vector2((p.x - p.y) * s, (p.x + p.y) * s * 0.5)


func _draw() -> void:
	var sz := size
	draw_rect(Rect2(Vector2.ZERO, sz), T.BG)
	var c := Vector2(sz.x * 0.70, sz.y * 0.56)
	var s := sz.y * 0.36

	# Survey grid, fading out with distance from the base.
	var n := 14
	for i in range(-n, n + 1):
		var f := float(i) / n
		var a := 0.16 * (1.0 - absf(f))
		var col := Color(T.LINE, a)
		draw_line(_iso(c, Vector2(f, -1.0), s * 1.9), _iso(c, Vector2(f, 1.0), s * 1.9), col, 1.0, true)
		draw_line(_iso(c, Vector2(-1.0, f), s * 1.9), _iso(c, Vector2(1.0, f), s * 1.9), col, 1.0, true)

	# Searchlight from the keep, sweeping slowly.
	var sweep := -0.9 + sin(_t * 0.25) * 0.55
	var origin := _iso(c, Vector2(-0.2, -0.2), s)
	var reach := s * 2.6
	var spread := 0.16
	var pts := PackedVector2Array([origin,
			origin + Vector2(cos(sweep - spread), sin(sweep - spread)) * reach,
			origin + Vector2(cos(sweep + spread), sin(sweep + spread)) * reach])
	var cols := PackedColorArray([Color(T.WORLD_SODIUM_LAMP, 0.16), Color(T.WORLD_SODIUM_LAMP, 0.0), Color(T.WORLD_SODIUM_LAMP, 0.0)])
	draw_polygon(pts, cols)

	# Walkers: small Ash marks closing in on the perimeter.
	for w in _walkers:
		var p := Vector2(cos(w.x), sin(w.x)) * w.y
		var sp := _iso(c, p, s)
		var a := clampf(1.9 - w.y, 0.0, 0.8) * 0.55
		draw_rect(Rect2(sp - Vector2(2, 2), Vector2(4, 4)), Color(T.TEXT_MUTED, a))

	# Perimeter (Bone) with its gate on the south-east side.
	var outer := [Vector2(1, 0.45), Vector2(1, 1), Vector2(-1, 1), Vector2(-1, -1), Vector2(1, -1), Vector2(1, 0.05)]
	_poly(c, outer, s, Color(T.TEXT, 0.22), 6.0)
	# Keep (Sodium) with its staggered gate on the south-west side.
	var inner := [Vector2(-0.05, 0.5), Vector2(-0.5, 0.5), Vector2(-0.5, -0.5), Vector2(0.5, -0.5), Vector2(0.5, 0.5), Vector2(0.15, 0.5)]
	_poly(c, inner, s, Color(T.ACCENT, 0.5), 5.0)
	# Command post.
	var cp := PackedVector2Array([_iso(c, Vector2(-0.12, -0.12), s), _iso(c, Vector2(0.12, -0.12), s),
			_iso(c, Vector2(0.12, 0.12), s), _iso(c, Vector2(-0.12, 0.12), s)])
	draw_colored_polygon(cp, Color(T.TEXT, 0.35))

	# Left-side scrim so the menu text always sits on a calm field.
	var grad := PackedVector2Array([Vector2(0, 0), Vector2(sz.x * 0.62, 0), Vector2(sz.x * 0.62, sz.y), Vector2(0, sz.y)])
	draw_polygon(grad, PackedColorArray([T.BG, Color(T.BG, 0.0), Color(T.BG, 0.0), T.BG]))


func _poly(c: Vector2, plan: Array, s: float, col: Color, w: float) -> void:
	var pts := PackedVector2Array()
	for p in plan:
		pts.append(_iso(c, p, s))
	draw_polyline(pts, col, w, true)
