extends SceneTree
## Dead Perimeter agent driver: runs the real game and executes commands appended
## to an inbox file, one per line; writes one JSON result line per command to an outbox.
## Normally started via drive.py (same dir), which runs it from its absolute path
## (Godot accepts --script paths outside res://) with --path game.
##
## Commands:
##   wait N                 advance N frames
##   key NAME               press+release a key (Godot key name: W, Escape, Space, F9, 1 ...)
##   hold NAME FRAMES       hold a key for N frames (camera pan with W/A/S/D)
##   move X Y               move mouse (viewport px)
##   click X Y [right]      move, wait 3 frames (hover updates in _process), then click
##   type TEXT              type into the focused LineEdit (key events carry no unicode)
##   cell CX CY             screen px of a map cell centre (needs the game scene)
##   drag X1 Y1 X2 Y2       left-drag over ~22 frames (wall drawing)
##   down / up              left button press / release at the current mouse position
##   wheel up|down [N]      mouse wheel at current position (zoom)
##   press TEXT             click the visible Button whose text contains TEXT (case-insensitive)
##   buttons                list visible buttons: text + centre
##   eval EXPR              GDScript Expression on the current scene (e.g. world.get_state())
##   scene RES_PATH         change scene
##   ss PATH                save a PNG screenshot
##   quit
const POLL_EVERY := 2

var _inbox := ""
var _outbox := ""
var _offset := 0
var _queue: Array[String] = []
var _wait := 0
var _hold: Array = []   # [[keycode, frames_left]]
var _frame := 0
var _mouse := Vector2(960, 540)
var _silent := false       # current command came from an internal "!" step
var _wait_silent := false
var _seed_arg := ""


func _initialize() -> void:
	var args := {}
	for a in OS.get_cmdline_user_args():
		var kv := a.trim_prefix("--").split("=", true, 1)
		args[kv[0]] = kv[1] if kv.size() > 1 else "1"
	_inbox = args.get("inbox", "/tmp/dp-driver/inbox")
	_outbox = args.get("outbox", "/tmp/dp-driver/outbox")
	var settings := root.get_node_or_null("Settings")
	if settings:
		settings.edge_scroll = false   # xvfb mouse at the edge would scroll forever
		if args.has("seed"):
			settings.pending_seed = int(args.seed)   # used when --scene is game.tscn
			_seed_arg = str(args.seed)               # also typed into the menu's seed field
		if args.has("locale"):
			settings.set_locale(args.locale)
	change_scene_to_file(args.get("scene", "res://scenes/main_menu.tscn"))
	_reply({"event": "ready"})


func _process(_delta: float) -> bool:
	_frame += 1
	# The main menu overwrites pending_seed from its (empty) seed field on "New game",
	# so put --seed into that field once the menu exists.
	if _seed_arg != "" and current_scene != null and "_seed" in current_scene and current_scene._seed is LineEdit:
		current_scene._seed.text = _seed_arg
		_seed_arg = ""
	for h in _hold:
		h[1] -= 1
		if h[1] <= 0:
			_key_event(h[0], false)
	_hold = _hold.filter(func(h): return h[1] > 0)
	if _frame % POLL_EVERY == 0:
		_poll()
	if _wait > 0:
		_wait -= 1
		if _wait == 0 and not _wait_silent:
			_reply({"ok": true, "cmd": "wait"})
		return false
	while not _queue.is_empty() and _wait == 0:
		_run(_queue.pop_front())
	return false


func _poll() -> void:
	var f := FileAccess.open(_inbox, FileAccess.READ)
	if f == null:
		return
	var text := f.get_as_text()
	if text.length() <= _offset:
		return
	var chunk := text.substr(_offset)
	var last_nl := chunk.rfind("\n")
	if last_nl < 0:
		return
	_offset += last_nl + 1
	for line in chunk.substr(0, last_nl).split("\n"):
		if line.strip_edges() != "":
			_queue.append(line.strip_edges())


func _reply(d: Dictionary) -> void:
	if _silent:
		return
	var f := FileAccess.open(_outbox, FileAccess.READ_WRITE)
	if f == null:
		f = FileAccess.open(_outbox, FileAccess.WRITE)
	f.seek_end()
	f.store_line(JSON.stringify(d))
	f.close()


func _run(line: String) -> void:
	var silent := line.begins_with("!")
	if silent:
		line = line.substr(1)
		if line.begins_with("reply "):
			_silent = false
			_reply({"ok": true, "cmd": line.substr(6)})
			return
	_silent = silent
	var p := line.split(" ", false)
	var cmd := p[0]
	var rest := line.substr(cmd.length()).strip_edges()
	match cmd:
		"wait":
			_wait = maxi(int(rest), 1)
			_wait_silent = silent
			return
		"key":
			var kc := OS.find_keycode_from_string(rest)
			if kc == KEY_NONE:
				_reply({"ok": false, "cmd": line, "error": "unknown key"})
				return
			_key_event(kc, true)
			_key_event(kc, false)
		"hold":
			var kc2 := OS.find_keycode_from_string(p[1])
			_key_event(kc2, true)
			_hold.append([kc2, int(p[2])])
		"move":
			_move(Vector2(float(p[1]), float(p[2])))
		"click":
			var pos := Vector2(float(p[1]), float(p[2]))
			var rb := "right" if p.size() > 3 and p[3] == "right" else "left"
			var csteps: Array[String] = ["!move %f %f" % [pos.x, pos.y], "!wait 3", "!clicknow %s" % rb, "!wait 1", "!reply " + line]
			_queue = csteps + _queue
			return
		"clicknow":
			var btn := MOUSE_BUTTON_RIGHT if rest == "right" else MOUSE_BUTTON_LEFT
			_mouse_button(btn, true)
			_mouse_button(btn, false)
		"type":
			var fo := root.gui_get_focus_owner()
			if fo is LineEdit:
				fo.insert_text_at_caret(rest)
				fo.text_changed.emit(fo.text)
			else:
				_reply({"ok": false, "cmd": line, "error": "focused control is not a LineEdit: %s" % fo})
				return
		"cell":
			var sc := current_scene
			if sc == null or not ("world" in sc) or sc.world == null:
				_reply({"ok": false, "cmd": line, "error": "no world in current scene"})
				return
			var wp: Vector3 = sc.world.cell_to_world(Vector2i(int(p[1]), int(p[2])))
			var sp := root.get_camera_3d().unproject_position(wp)
			_reply({"ok": true, "cmd": line, "result": [int(sp.x), int(sp.y)]})
			return
		"drag":
			# Spread over frames: the build controller reads the mouse in _process,
			# so press/move/release in one frame would build a single cell.
			var a := Vector2(float(p[1]), float(p[2]))
			var b := Vector2(float(p[3]), float(p[4]))
			var steps: Array[String] = ["!move %f %f" % [a.x, a.y], "!wait 2", "!down", "!wait 2"]
			for i in range(1, 9):
				var m := a.lerp(b, i / 8.0)
				steps.append_array(["!move %f %f" % [m.x, m.y], "!wait 2"])
			steps.append_array(["!up", "!wait 2", "!reply " + line])
			_queue = steps + _queue
			return
		"down", "up":
			_mouse_button(MOUSE_BUTTON_LEFT, cmd == "down")
		"reply":
			pass
		"wheel":
			var n := int(p[2]) if p.size() > 2 else 1
			var wb := MOUSE_BUTTON_WHEEL_UP if p[1] == "up" else MOUSE_BUTTON_WHEEL_DOWN
			for i in n:
				_mouse_button(wb, true)
				_mouse_button(wb, false)
		"press":
			var b2 := _find_button(rest)
			if b2 == null:
				_reply({"ok": false, "cmd": line, "error": "no visible button matching"})
				return
			var c := b2.get_global_rect().get_center()
			_move(c)
			_mouse_button(MOUSE_BUTTON_LEFT, true)
			_mouse_button(MOUSE_BUTTON_LEFT, false)
			_reply({"ok": true, "cmd": line, "at": [c.x, c.y], "text": _label(b2)})
			return
		"buttons":
			var out := []
			for b3 in _visible_buttons(root):
				var c3: Vector2 = b3.get_global_rect().get_center()
				out.append({"text": _label(b3), "key": b3.text, "name": str(b3.name), "x": int(c3.x), "y": int(c3.y), "disabled": b3.disabled})
			_reply({"ok": true, "cmd": line, "result": out})
			return
		"eval":
			var e := Expression.new()
			if e.parse(rest) != OK:
				_reply({"ok": false, "cmd": line, "error": e.get_error_text()})
				return
			var r = e.execute([], current_scene, false)
			if e.has_execute_failed():
				_reply({"ok": false, "cmd": line, "error": e.get_error_text()})
				return
			_reply({"ok": true, "cmd": line, "result": _jsonable(r)})
			return
		"scene":
			change_scene_to_file(rest)
		"ss":
			var img := root.get_texture().get_image()
			var err := img.save_png(rest)
			_reply({"ok": err == OK, "cmd": line, "path": rest})
			return
		"quit":
			_reply({"ok": true, "cmd": "quit"})
			quit()
			return
		_:
			_reply({"ok": false, "cmd": line, "error": "unknown command"})
			return
	_reply({"ok": true, "cmd": line})


func _move(pos: Vector2) -> void:
	_mouse = pos
	root.warp_mouse(pos)
	var ev := InputEventMouseMotion.new()
	ev.position = pos
	ev.global_position = pos
	Input.parse_input_event(ev)


func _mouse_button(btn: MouseButton, pressed: bool) -> void:
	var ev := InputEventMouseButton.new()
	ev.button_index = btn
	ev.pressed = pressed
	ev.position = _mouse
	ev.global_position = _mouse
	Input.parse_input_event(ev)
	Input.flush_buffered_events()


func _key_event(kc: Key, pressed: bool) -> void:
	var ev := InputEventKey.new()
	ev.keycode = kc
	ev.physical_keycode = kc
	ev.pressed = pressed
	Input.parse_input_event(ev)
	Input.flush_buffered_events()


func _visible_buttons(n: Node) -> Array:
	var out := []
	if n is BaseButton and n.is_visible_in_tree():
		out.append(n)
	for c in n.get_children():
		out.append_array(_visible_buttons(c))
	return out


func _find_button(text: String) -> BaseButton:
	var t := text.to_lower()
	for b in _visible_buttons(root):
		if _label(b).to_lower().contains(t) or str(b.text).to_lower().contains(t):
			return b
	return null


## Visible (translated) text of a button; .text holds the i18n key.
func _label(b: BaseButton) -> String:
	if not "text" in b:
		return ""
	return b.tr(b.text) if b.auto_translate_mode != Node.AUTO_TRANSLATE_MODE_DISABLED else b.text


func _jsonable(v):
	match typeof(v):
		TYPE_VECTOR2, TYPE_VECTOR2I:
			return [v.x, v.y]
		TYPE_VECTOR3, TYPE_VECTOR3I:
			return [v.x, v.y, v.z]
		TYPE_DICTIONARY:
			var d := {}
			for k in v:
				d[str(k)] = _jsonable(v[k])
			return d
		TYPE_ARRAY, TYPE_PACKED_VECTOR2_ARRAY, TYPE_PACKED_INT32_ARRAY, TYPE_PACKED_FLOAT32_ARRAY, TYPE_PACKED_STRING_ARRAY:
			return Array(v).map(func(x): return _jsonable(x))
		TYPE_OBJECT:
			return str(v)
		_:
			return v
