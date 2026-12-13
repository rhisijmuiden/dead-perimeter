# Headless smoke test for the DPWorld GDExtension.
# Run: godot --headless --path game --script res://dev/smoke_test.gd
# Builds a small walled base via the public API, skips to night, simulates it and
# exits non-zero if the night did not behave (no horde, no kills, no noise, no wall damage).
# Balance (docs/ARCHITECTURE.md "Contract changes"): the south-west of the ring is not covered by
# the two MG nests, so the night horde may breach it and even take the command post. Game over is
# only allowed with GAME_OVER_COMMAND_POST_LOST; losing the generator alone must not end the game.
extends SceneTree

var _signals := {}
var _destroyed: Array[String] = []
var _errors: Array[String] = []


var _started := false


func _process(_delta: float) -> bool:
	# Run on the first frame, when the world is inside the tree.
	if not _started:
		_started = true
		_run()
	return false


func _run() -> void:
	if not ClassDB.class_exists("DPWorld"):
		push_error("DPWorld class not registered: extension did not load")
		quit(2)
		return
	var w: Node3D = ClassDB.instantiate("DPWorld")
	w.name = "World"
	root.add_child(w)
	w.connect("day_started", func(_day): _count("day_started"))
	w.connect("night_started", func(_night, _size): _count("night_started"))
	w.connect("wall_breached", func(_cell): _count("wall_breached"))
	w.connect("structure_destroyed", func(kind, _cell):
		_count("structure_destroyed")
		_destroyed.append(str(kind)))
	w.connect("out_of_ammo", func(): _count("out_of_ammo"))
	w.connect("out_of_fuel", func(): _count("out_of_fuel"))
	w.connect("game_over", func(reason): _count("game_over:" + str(reason)))

	print("Dead Perimeter ", w.get_version())
	w.new_game(1234)
	var size: Vector2i = w.get_map_size()
	_check(size == Vector2i(256, 256), "map size %s" % size)

	# Find the command post near the centre.
	var cp := Vector2i(-1, -1)
	for y in range(96, 160):
		for x in range(96, 160):
			if cp.x < 0 and w.get_cell_info(Vector2i(x, y))["structure"] == "command_post":
				cp = Vector2i(x, y)
	_check(cp.x >= 0, "command post found")
	print("command post at ", cp, " world ", w.cell_to_world(cp))

	# Wall ring (14x14), a gate, generator, a pole and three MG nests.
	var x0 := cp.x - 6
	var x1 := cp.x + 7
	var y0 := cp.y - 6
	var y1 := cp.y + 7
	var preview: Dictionary = w.preview_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	_check(preview["valid"] and preview["cost"] == 70, "wall preview %s" % preview)
	var built := 0
	built += w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	built += w.build_wall_line(Vector2i(x1, y0), Vector2i(x1, y1))
	built += w.build_wall_line(Vector2i(x1, y1), Vector2i(x0, y1))
	built += w.build_wall_line(Vector2i(x0, y1), Vector2i(x0, y0))
	_check(built == 52, "built %d wall cells" % built)
	_check(w.place("gate", Vector2i(cp.x, y0), 0), "place gate")
	_check(w.place("generator", Vector2i(cp.x - 2, cp.y + 3), 0), "place generator")
	_check(w.place("pole", Vector2i(cp.x + 2, cp.y - 1), 0), "place pole")
	# Two nests (120 deg arcs, north and south-east); the south-west is left open on purpose
	# so the walls get hit.
	_check(w.place("mg_nest", Vector2i(cp.x, cp.y - 4), 0), "place mg N")
	_check(w.place("mg_nest", Vector2i(cp.x + 4, cp.y + 4), 3), "place mg SE")
	var nope: Dictionary = w.can_place("mg_nest", cp, 0)
	_check(nope["reason"] == "ERR_OCCUPIED", "can_place reason %s" % nope)
	nope = w.can_place("gate", Vector2i(cp.x + 3, cp.y + 3), 0)
	_check(nope["reason"] == "ERR_GATE_NEEDS_WALL", "can_place reason %s" % nope)
	_check(w.get_mg_arc(Vector2i(cp.x, cp.y - 4)).has("yaw_center"), "mg arc")
	var links: Array = w.get_power_links()
	print("power links: ", links.size())
	_check(links.size() >= 3, "power links")
	_check(w.get_command_post_cell() == cp, "get_command_post_cell %s" % w.get_command_post_cell())
	var gate_info: Dictionary = w.get_cell_info(Vector2i(cp.x, y0))
	_check(gate_info.has("open") and gate_info["open"] == false, "new gate starts closed %s" % gate_info)
	_check(w.toggle_gate(Vector2i(cp.x, y0)) and w.get_cell_info(Vector2i(cp.x, y0))["open"], "gate opens")
	w.toggle_gate(Vector2i(cp.x, y0))

	w.debug_advance(5.0)
	var day_state: Dictionary = w.get_state()
	print("day:   ", _fmt(day_state))

	w.skip_to_night()
	var max_noise := 0.0
	var wall_damage := false
	for i in range(240):  # one in-game night is 240 s
		w.debug_advance(1.0)
		var s: Dictionary = w.get_state()
		max_noise = maxf(max_noise, s["noise"])
		if i % 30 == 0:
			print("t=%3ds " % i, _fmt(s))
		if s["game_over"] or not s["is_night"]:
			break
	var night1: Dictionary = w.get_state()
	print("night 1 done: ", _fmt(night1))
	_check(night1["power_produced"] == 20.0 or night1["game_over"] or _destroyed.has("generator"),
		"power_produced reports generator capacity (got %s)" % night1["power_produced"])

	# Night 2 without guns (if the base survived night 1): the dead must reach and damage the walls.
	if not night1["game_over"]:
		_check(w.demolish(Vector2i(cp.x, cp.y - 4)), "demolish mg N")
		_check(w.demolish(Vector2i(cp.x + 4, cp.y + 4)), "demolish mg SE")
		w.skip_to_night()
		for i in range(240):
			w.debug_advance(1.0)
			var s: Dictionary = w.get_state()
			if i % 30 == 0:
				print("n2 t=%3ds " % i, _fmt(s))
			if s["game_over"] or not s["is_night"] or s["walls_breached"] > 0:
				break
	else:
		print("base fell on night 1 (expected with the open south-west); skipping night 2")
	for y in range(y0, y1 + 1):
		for x in range(x0, x1 + 1):
			var info: Dictionary = w.get_cell_info(Vector2i(x, y))
			if info["structure"] == "wall" and info["hp"] < info["max_hp"]:
				wall_damage = true
	var st: Dictionary = w.get_state()
	print("final: ", _fmt(st))
	print("signals: ", _signals)

	_check(_signals.has("night_started"), "night_started emitted")
	_check(st.has("repairing"), "get_state() has repairing")
	_check(w.has_method("set_auto_repair"), "set_auto_repair bound")
	_check(night1["zombies_killed"] > 0, "MGs killed zombies")
	_check(night1["ammo"] < 3000, "ammo was used")
	_check(max_noise > 20.0, "noise rose (max %.1f)" % max_noise)
	_check(wall_damage or st["walls_breached"] > 0 or _signals.has("wall_breached"), "walls took damage")
	# Game over only through the command post; a lost generator is just a structure_destroyed.
	_check(not _signals.has("game_over:GAME_OVER_OVERRUN"), "no GAME_OVER_OVERRUN any more")
	if st["game_over"]:
		_check(_signals.has("game_over:GAME_OVER_COMMAND_POST_LOST"), "game over reason is the command post")
		_check(_destroyed.has("command_post"), "command post destroyed before game over")
	print("destroyed: ", _destroyed)

	if _errors.is_empty():
		print("SMOKE TEST OK")
		quit(0)
	else:
		for e in _errors:
			printerr("FAIL: ", e)
		quit(1)


func _count(sig: String) -> void:
	_signals[sig] = _signals.get(sig, 0) + 1


func _check(ok: bool, what: String) -> void:
	if not ok:
		_errors.append(what)


func _fmt(s: Dictionary) -> String:
	return "day %d %s night=%s zombies=%d killed=%d ammo=%d noise=%.1f fuel=%.1f power=%.0f/%.0f kW breached=%d repairing=%d horde_est=%d game_over=%s" % [
		s["day"], s["clock"], s["is_night"], s["zombies_alive"], s["zombies_killed"], s["ammo"], s["noise"],
		s["fuel"], s["power_produced"], s["power_demand"], s["walls_breached"], s["repairing"], s["next_horde_estimate"], s["game_over"]]
