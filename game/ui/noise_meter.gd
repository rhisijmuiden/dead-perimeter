extends Control
## Segmented noise meter (BRAND.md §7.7): 16 segments, Drab → Sodium → Flare.
## Segment colour follows position on the scale, so the meter reads like a VU meter;
## the number and the threat word next to it make sure colour is never the only cue.

const T := preload("res://ui/tokens.gd")

@export var segments := 16
@export var gap := 3.0

var value := 0.0:
	set(v):
		value = clampf(v, 0.0, 100.0)
		queue_redraw()


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE


static func color_for(v: float) -> Color:
	if v >= 70.0:
		return T.DANGER
	if v >= 40.0:
		return T.ACCENT
	return T.OK


func _draw() -> void:
	var w := (size.x - gap * (segments - 1)) / segments
	var lit := value / 100.0 * segments
	for i in segments:
		var r := Rect2(i * (w + gap), 0, w, size.y)
		var pos := (i + 0.5) / segments * 100.0
		var col := T.SURFACE_RAISED
		if i < floori(lit):
			col = color_for(pos)
		elif i < lit:
			# Partially lit segment: blend so the meter moves smoothly.
			col = T.SURFACE_RAISED.lerp(color_for(pos), lit - i)
		draw_rect(r, col)
