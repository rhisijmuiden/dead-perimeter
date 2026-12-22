extends Control
## Drawn layer of the gunner optic: frame corners, compass tape, the reticle of the selected gun,
## the aim-limit cue, shells on the way and hit markers. gunner_seat.gd fills the fields and calls
## queue_redraw(). Every line has a dark casing so it reads in white-hot and black-hot alike.

const T := preload("res://ui/tokens.gd")
const CASING := Color(0.0, 0.0, 0.0, 0.62)
const MARK_S := 1.4        # hit marker lifetime

var weapon := "g25"
var heading := 0.0         # degrees, 0 = north
var px_per_m := 4.0        # at the aim point, horizontally
var camera: Camera3D
var pending: Array = []    # {pos: Vector3, weapon, left: float}
var marks: Array = []      # {pos: Vector3, weapon, kills: int, age: float}
var reduce_motion := false


func _init() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _line(a: Vector2, b: Vector2, col := T.TEXT, w := 2.0) -> void:
	draw_line(a, b, CASING, w + 2.0)
	draw_line(a, b, col, w)


func _text(pos: Vector2, text: String, size_px: int, col := T.TEXT, centred := true) -> void:
	var font := get_theme_font(&"font", &"HudValue")
	var w := font.get_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, -1, size_px).x
	var p := pos - Vector2(w * 0.5 if centred else 0.0, 0.0)
	draw_string_outline(font, p, text, HORIZONTAL_ALIGNMENT_LEFT, -1, size_px, 5, CASING)
	draw_string(font, p, text, HORIZONTAL_ALIGNMENT_LEFT, -1, size_px, col)


func _draw() -> void:
	var c := (size * 0.5).round()
	_draw_frame(c)
	_draw_compass(c)
	match weapon:
		"g25":
			_reticle_25(c)
		"g40":
			_reticle_40(c)
		_:
			_reticle_105(c)
	_draw_shells()


func _draw_frame(c: Vector2) -> void:
	# Corner brackets of the sensor's field.
	var half := Vector2(size.y * 0.42, size.y * 0.32)
	for sx in [-1.0, 1.0]:
		for sy in [-1.0, 1.0]:
			var p: Vector2 = c + half * Vector2(sx, sy)
			_line(p, p - Vector2(42.0 * sx, 0), Color(T.TEXT, 0.65))
			_line(p, p - Vector2(0, 42.0 * sy), Color(T.TEXT, 0.65))


func _draw_compass(c: Vector2) -> void:
	var w := 440.0
	var y := 34.0
	draw_rect(Rect2(c.x - w * 0.5 - 14.0, y - 26.0, w + 28.0, 76.0), Color(T.BG, 0.72))
	var px_per_deg := w / 90.0
	var first := int(ceil((heading - 45.0) / 5.0)) * 5
	var names := {0: "GUNNER_COMPASS_N", 90: "GUNNER_COMPASS_E", 180: "GUNNER_COMPASS_S", 270: "GUNNER_COMPASS_W"}
	for deg in range(first, int(heading + 45.0) + 1, 5):
		var x := c.x + (float(deg) - heading) * px_per_deg
		var d := posmod(deg, 360)
		var major := d % 15 == 0
		_line(Vector2(x, y), Vector2(x, y - (10.0 if major else 5.0)), Color(T.TEXT, 0.9), 1.0)
		if major:
			var label: String = tr(names[d]) if names.has(d) else "%d" % d
			_text(Vector2(x, y - 13.0), label, 15, T.ACCENT if names.has(d) else T.TEXT_MUTED)
	# Index mark and the heading in figures.
	draw_colored_polygon(PackedVector2Array([Vector2(c.x, y + 3.0), Vector2(c.x - 7.0, y + 14.0), Vector2(c.x + 7.0, y + 14.0)]), T.ACCENT)
	_text(Vector2(c.x, y + 40.0), "%03d°" % posmod(roundi(heading), 360), 22)


## 25 mm: a small open cross.
func _reticle_25(c: Vector2) -> void:
	for dir in [Vector2.RIGHT, Vector2.LEFT, Vector2.UP, Vector2.DOWN]:
		_line(c + dir * 7.0, c + dir * 26.0)
	draw_circle(c, 3.0, CASING)
	draw_circle(c, 1.5, T.TEXT)


## 40 mm: a square bracket around the point of aim.
func _reticle_40(c: Vector2) -> void:
	var h := 34.0
	for sx in [-1.0, 1.0]:
		var x: float = c.x + h * sx
		_line(Vector2(x, c.y - h), Vector2(x, c.y + h))
		_line(Vector2(x, c.y - h), Vector2(x - 14.0 * sx, c.y - h))
		_line(Vector2(x, c.y + h), Vector2(x - 14.0 * sx, c.y + h))
		_line(Vector2(x, c.y), Vector2(x + 22.0 * sx, c.y))
	for dir in [Vector2.UP, Vector2.DOWN]:
		_line(c + dir * h, c + dir * (h + 16.0))
	draw_circle(c, 4.0, CASING)
	draw_circle(c, 2.0, T.TEXT)


## 105 mm: long arms with range ticks every 10 m on the ground, and the blast circle (15 m).
func _reticle_105(c: Vector2) -> void:
	var reach := size.y * 0.30
	for dir in [Vector2.RIGHT, Vector2.LEFT, Vector2.UP, Vector2.DOWN]:
		_line(c + dir * 14.0, c + dir * reach)
	var step := 10.0
	while step * px_per_m < 26.0:
		step *= 2.0
	while step > 2.5 and step * px_per_m > reach * 0.8:
		step *= 0.5  # tightest zoom: 5 m ticks
	var i := 1
	while i * step * px_per_m <= reach:
		var d := i * step * px_per_m
		var h := 9.0 if i % 2 == 0 else 6.0
		for sx in [-1.0, 1.0]:
			_line(c + Vector2(d * sx, -h), c + Vector2(d * sx, h))
		_line(c + Vector2(-h, d), c + Vector2(h, d))
		if i % 2 == 0 or step * px_per_m > 80.0:
			_text(c + Vector2(d, 26.0), "%d" % roundi(i * step), 15)
		i += 1
	_ground_ring(c, 15.0 * px_per_m, Color(T.ACCENT, 0.9))
	draw_circle(c, 4.0, CASING)
	draw_circle(c, 2.0, T.TEXT)


## Dashed circle of `r` px (screen space; the optic looks down at ~47°, so the ground ring is an ellipse).
func _ground_ring(c: Vector2, r: float, col: Color) -> void:
	var squash := 0.73
	if camera != null:
		squash = clampf(-camera.global_basis.z.y, 0.3, 1.0)
	var n := 40
	for i in range(0, n, 2):
		var a := TAU * i / n
		var b := TAU * (i + 1) / n
		_line(c + Vector2(cos(a) * r, sin(a) * r * squash), c + Vector2(cos(b) * r, sin(b) * r * squash), col, 1.5)


func _draw_shells() -> void:
	if camera == null:
		return
	for p in pending:
		var pos: Vector3 = p.pos
		if camera.is_position_behind(pos):
			continue
		var s := camera.unproject_position(pos)
		for dir in [Vector2.UP, Vector2.DOWN, Vector2.LEFT, Vector2.RIGHT]:
			var side := Vector2(-dir.y, dir.x)
			_line(s + dir * 9.0, s + side * 9.0, Color(T.ACCENT, 0.9), 1.5)
		if str(p.weapon) == "h105":
			_text(s + Vector2(0, -16), "%.1f" % maxf(0.0, p.left), 18, T.ACCENT)
	for m in marks:
		var pos: Vector3 = m.pos
		if camera.is_position_behind(pos):
			continue
		var s := camera.unproject_position(pos)
		var f := clampf(float(m.age) / MARK_S, 0.0, 1.0)
		var a := 1.0 - f * f
		var kills := int(m.kills)
		var col := Color(T.ACCENT if kills > 0 else T.TEXT_MUTED, a)
		var grow := 0.0 if reduce_motion else f * 6.0
		var r0 := 8.0 + grow
		var r1 := (24.0 if str(m.weapon) == "h105" else 18.0) + grow
		for dir in [Vector2(1, 1), Vector2(-1, 1), Vector2(1, -1), Vector2(-1, -1)]:
			var u: Vector2 = dir.normalized()
			draw_line(s + u * r0, s + u * r1, Color(CASING, CASING.a * a), 5.0)
			draw_line(s + u * r0, s + u * r1, col, 3.0)
		if kills > 0:
			_text(s + Vector2(0, -r1 - 6.0), "+%d" % kills, 22, col)
