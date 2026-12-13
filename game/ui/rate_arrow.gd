extends Control
## Small net-rate marker for the top bar: a filled triangle up (Drab) or down (Flare), a flat
## dash when the rate is about zero. Always paired with a signed number (never colour alone).

const T := preload("res://ui/tokens.gd")

var rate := 0.0:
	set(v):
		rate = v
		queue_redraw()


func _init() -> void:
	custom_minimum_size = Vector2(9, 9)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	size_flags_vertical = Control.SIZE_SHRINK_CENTER


static func color_for(r: float) -> Color:
	if r > 0.05:
		return T.OK
	if r < -0.05:
		return T.DANGER
	return T.TEXT_MUTED


func _draw() -> void:
	var w := size.x
	var h := size.y
	var col := color_for(rate)
	if rate > 0.05:
		draw_colored_polygon(PackedVector2Array([Vector2(w * 0.5, 0), Vector2(w, h), Vector2(0, h)]), col)
	elif rate < -0.05:
		draw_colored_polygon(PackedVector2Array([Vector2(0, 0), Vector2(w, 0), Vector2(w * 0.5, h)]), col)
	else:
		draw_rect(Rect2(0, h * 0.5 - 1, w, 2), col)
