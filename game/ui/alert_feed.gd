extends VBoxContainer
## Left-column alert stack (mockup "Horde approaching..."). Newest on top.
## Order of urgency: danger (Flare), intel (Sodium), info (Moonlight). Only the newest
## danger alert pulses (BRAND.md §7.5 "one alarm at a time").

const T := preload("res://ui/tokens.gd")
const MAX_ALERTS := 4

const KIND_COLORS := {"danger": T.DANGER, "intel": T.ACCENT, "info": T.INFO}

var _pulse: Tween


func _ready() -> void:
	add_theme_constant_override(&"separation", 10)
	mouse_filter = Control.MOUSE_FILTER_IGNORE


## Adds an alert. Texts are UIKit.trf specs: [key, args] (re-translated when the language
## changes) or plain final Strings.
## side = [caption spec, value spec] shown right-aligned (e.g. [["ALERT_WALKERS"], ["{n}", {"n": 212}]]), or [].
## action = [label spec, Callable] for a small primary button, or [].
## Returns the alert's plate, for set_body() / dismiss() on a live alert (e.g. a countdown).
func push(kind: String, icon_name: String, title: Variant, body: Variant,
		side: Array = [], action: Array = [], ttl := 8.0) -> Control:
	var texts: Array = []  # [[Label/Button, spec], ...] for retranslate()
	var col: Color = KIND_COLORS.get(kind, T.INFO)
	var plate := UIKit.plate("PlateFlush")
	plate.custom_minimum_size = Vector2(440, 0)

	var row := UIKit.hbox(14)
	# Left state bar; starts below the 6 px chamfer so it follows the cut corner.
	var bar := ColorRect.new()
	bar.color = col
	bar.custom_minimum_size = Vector2(3, 0)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var bar_wrap := UIKit.margin(bar, 0, T.CHAMFER, 0, 0)
	bar_wrap.size_flags_vertical = Control.SIZE_FILL
	row.add_child(bar_wrap)

	var badge := UIKit.plate("Badge")
	badge.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var bsb := StyleBoxFlat.new()
	bsb.bg_color = Color(col, 0.14)
	badge.add_theme_stylebox_override(&"panel", bsb)
	badge.custom_minimum_size = Vector2(44, 44)
	badge.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	var ic := UIKit.icon(icon_name, 24, col)
	ic.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	badge.add_child(ic)
	row.add_child(UIKit.margin(badge, 0, 13, 0, 13))

	var text := UIKit.vbox(3)
	text.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	# Autowrapped labels have no minimum width of their own; give the column one.
	text.custom_minimum_size.x = 250.0 if (not side.is_empty() or not action.is_empty()) else 330.0
	text.alignment = BoxContainer.ALIGNMENT_CENTER
	var h := UIKit.value_label("HudTitle")
	h.text = UIKit.trf(title)
	texts.append([h, title])
	h.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	text.add_child(h)
	if UIKit.trf(body) != "":
		var b := UIKit.value_label("BodyMuted")
		b.text = UIKit.trf(body)
		texts.append([b, body])
		b.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		text.add_child(b)
	row.add_child(UIKit.margin(text, 0, 12, 0, 12))

	if not side.is_empty():
		var sv := UIKit.vbox(2)
		sv.alignment = BoxContainer.ALIGNMENT_CENTER
		var cap := UIKit.value_label("HudCaption")
		cap.text = UIKit.trf(side[0])
		texts.append([cap, side[0]])
		cap.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		var val := UIKit.value_label("HudValue", col if kind != "intel" else T.TEXT)
		val.text = UIKit.trf(side[1])
		texts.append([val, side[1]])
		val.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		sv.add_child(cap)
		sv.add_child(val)
		row.add_child(sv)
	if not action.is_empty():
		var btn := UIKit.button("", "ButtonPrimary")
		btn.text = UIKit.trf(action[0])
		texts.append([btn, action[0]])
		btn.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
		btn.focus_mode = Control.FOCUS_NONE
		btn.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		btn.pressed.connect(action[1])
		row.add_child(btn)
	row.add_child(Control.new())  # right padding via separation
	plate.add_child(row)
	plate.set_meta("texts", texts)

	add_child(plate)
	move_child(plate, 0)
	while get_child_count() > MAX_ALERTS:
		var old := get_child(get_child_count() - 1)
		remove_child(old)
		old.queue_free()

	if UIKit.motion_ok():
		plate.modulate.a = 0.0
		var tw := plate.create_tween().set_trans(Tween.TRANS_CUBIC).set_ease(Tween.EASE_OUT)
		tw.tween_property(plate, "modulate:a", 1.0, T.DUR_SLOW)
		if kind == "danger":
			_start_pulse(badge, col)

	# The timer lives on the plate, so it dies with it (no callback into a freed alert).
	var timer := Timer.new()
	timer.one_shot = true
	timer.wait_time = ttl
	timer.timeout.connect(_dismiss.bind(plate))
	plate.add_child(timer)
	timer.start()
	return plate


## Replaces the body text of a live alert (no-op once it is gone).
## plate is untyped: a typed Control parameter turns a freed plate into a script error at the call.
func set_body(plate: Variant, body: Variant) -> void:
	if not is_instance_valid(plate) or plate.is_queued_for_deletion():
		return
	for pair in plate.get_meta("texts", []):
		var lbl = pair[0]
		if is_instance_valid(lbl) and lbl is Label and lbl.theme_type_variation == &"BodyMuted":
			pair[1] = body
			lbl.text = UIKit.trf(body)
			return


## Fades out a live alert before its time is up (no-op once it is gone; untyped for the same
## reason as set_body).
func dismiss(plate: Variant) -> void:
	_dismiss(plate)


## Re-renders every visible alert in the active language.
func retranslate() -> void:
	for plate in get_children():
		for pair in plate.get_meta("texts", []):
			if is_instance_valid(pair[0]):
				pair[0].text = UIKit.trf(pair[1])


func clear_all() -> void:
	for c in get_children():
		c.queue_free()


func _dismiss(plate_v: Variant) -> void:
	if not is_instance_valid(plate_v):
		return
	var plate := plate_v as Control
	if plate == null or plate.is_queued_for_deletion():
		return
	if UIKit.motion_ok():
		var tw := plate.create_tween()
		tw.tween_property(plate, "modulate:a", 0.0, T.DUR_BASE)
		tw.tween_callback(plate.queue_free)
	else:
		plate.queue_free()


func _start_pulse(badge: PanelContainer, col: Color) -> void:
	if _pulse and _pulse.is_valid():
		_pulse.kill()
	var sb: StyleBoxFlat = badge.get_theme_stylebox(&"panel")
	_pulse = badge.create_tween().set_loops(4).set_trans(Tween.TRANS_SINE)
	_pulse.tween_property(sb, "bg_color", Color(col, 0.32), T.DUR_PULSE / 2.0)
	_pulse.tween_property(sb, "bg_color", Color(col, 0.14), T.DUR_PULSE / 2.0)
