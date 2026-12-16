extends Control
## Wind indicator for the power panel: a ring with N tick (screen-relative to the camera) and
## an arrow that points where the wind blows, its length and weight growing with strength.

const T := preload("res://ui/tokens.gd")

## Wind strength 0..1.
var strength := 0.0:
	set(v):
		strength = v
		queue_redraw()
## Direction the arrow points on screen, radians, 0 = up, clockwise.
var screen_angle := 0.0:
	set(v):
		screen_angle = v
		queue_redraw()
## Where map north sits on screen (radians, 0 = up, clockwise).
var north_angle := 0.0:
	set(v):
		north_angle = v
		queue_redraw()


func _init() -> void:
	custom_minimum_size = Vector2(56, 56)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _dir(a: float) -> Vector2:
	return Vector2(sin(a), -cos(a))


func _draw() -> void:
	var c := size * 0.5
	var r := minf(size.x, size.y) * 0.5 - 2.0
	draw_arc(c, r, 0, TAU, 48, T.LINE, 1.5, true)
	# Quarter ticks, north in Bone with a short bar.
	for i in 4:
		var a := north_angle + i * PI * 0.5
		var d := _dir(a)
		var col := T.TEXT if i == 0 else T.TEXT_MUTED
		draw_line(c + d * (r - (7.0 if i == 0 else 4.0)), c + d * r, col, 2.0 if i == 0 else 1.0)
	# Arrow: Sodium, tail to head across the ring, weight follows strength.
	var d := _dir(screen_angle)
	var side := Vector2(-d.y, d.x)
	var len := r * lerpf(0.45, 0.82, strength)
	var head := c + d * len
	var tail := c - d * len * 0.75
	var width := lerpf(1.5, 3.0, strength)
	var col := T.ACCENT if strength > 0.05 else T.TEXT_MUTED
	draw_line(tail, head - d * 5.0, col, width, true)
	draw_colored_polygon(PackedVector2Array([head + d * 1.5, head - d * 7.0 + side * 5.0, head - d * 7.0 - side * 5.0]), col)
	# Feathers at the tail (stencil weather-map look): one per strength band.
	var bands := clampi(int(strength * 3.0 + 0.5), 0, 3)
	for i in bands:
		var p := tail + d * (i * 4.0)
		draw_line(p, p - d * 3.0 + side * 5.0, col, 1.5, true)
