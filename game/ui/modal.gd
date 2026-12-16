extends Control
## Base for full-screen modal dialogs (pause, info, game over): a Blackout scrim with a
## centred stamped-steel plate. Keyboard first: the first button takes focus on open,
## Tab/arrow keys move between controls, Esc closes (when `closable`).

signal closed

const T := preload("res://ui/tokens.gd")

var closable := true
var body: VBoxContainer
var _plate: PanelContainer
var _restore_focus: Control


func _init() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	visible = false
	var scrim := PanelContainer.new()
	scrim.theme_type_variation = "Scrim"
	scrim.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	scrim.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(scrim)
	var center := CenterContainer.new()
	center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	center.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(center)
	_plate = PanelContainer.new()
	_plate.theme_type_variation = "PlateModal"
	center.add_child(_plate)
	body = VBoxContainer.new()
	body.add_theme_constant_override(&"separation", 14)
	_plate.add_child(body)


func set_width(px: float) -> void:
	_plate.custom_minimum_size.x = px


func open() -> void:
	_restore_focus = get_viewport().gui_get_focus_owner()
	visible = true
	_on_open()
	if UIKit.motion_ok():
		modulate.a = 0.0
		create_tween().tween_property(self, "modulate:a", 1.0, T.DUR_BASE)
	_focus_first.call_deferred()


func close() -> void:
	if not visible:
		return
	visible = false
	if is_instance_valid(_restore_focus) and _restore_focus.is_visible_in_tree():
		_restore_focus.grab_focus()
	closed.emit()


## Override to refresh contents when shown.
func _on_open() -> void:
	pass


func _focus_first() -> void:
	var b := _find_focusable(body)
	if b:
		b.grab_focus()


func _find_focusable(n: Node) -> Control:
	for c in n.get_children():
		if c is Control and c.visible and c.focus_mode == Control.FOCUS_ALL and not (c is Button and c.disabled):
			return c
		var r := _find_focusable(c)
		if r:
			return r
	return null


func _unhandled_input(event: InputEvent) -> void:
	if visible and closable and event.is_action_pressed("cancel"):
		get_viewport().set_input_as_handled()
		close()
