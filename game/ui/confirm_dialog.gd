extends "res://ui/modal.gd"
## Yes/no confirmation over everything else (quit to desktop, leave a running game).
## The safe choice (stay) is the primary button and takes focus; Esc or the stay button closes
## without doing anything; the action button emits `confirmed` and closes.

signal confirmed

var _icon: TextureRect
var _title: Label
var _text: Label
var _stay: Button
var _go: Button


func _ready() -> void:
	set_width(460)
	body.add_theme_constant_override(&"separation", 14)
	var head := UIKit.hbox(12)
	_icon = UIKit.icon("close", 26, T.ACCENT)
	_icon.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	head.add_child(_icon)
	_title = UIKit.label("", "Display")
	head.add_child(_title)
	body.add_child(head)
	_text = UIKit.label("")
	_text.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_text.custom_minimum_size = Vector2(400, 0)
	body.add_child(_text)
	var actions := UIKit.hbox(10)
	_stay = UIKit.button("", "ButtonPrimary")
	_stay.pressed.connect(func() -> void: close())
	actions.add_child(_stay)
	actions.add_child(UIKit.spacer())
	_go = UIKit.button("")
	_go.pressed.connect(func() -> void:
		close()
		confirmed.emit())
	actions.add_child(_go)
	body.add_child(actions)


## Sets the i18n keys and the icon, and opens. `on_confirm` runs once if the action button is pressed.
func ask(icon_name: String, title_key: String, body_key: String, go_key: String, stay_key: String, on_confirm: Callable) -> void:
	_icon.texture = UIKit.icon_texture(icon_name)
	_title.text = title_key
	_text.text = body_key
	_text.visible = body_key != ""
	_go.text = go_key
	_stay.text = stay_key
	for c in confirmed.get_connections():
		confirmed.disconnect(c.callable)
	confirmed.connect(on_confirm, CONNECT_ONE_SHOT)
	open()
