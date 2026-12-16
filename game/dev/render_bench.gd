# Headless frame-cost benchmark for DPWorld: simulation + visual sync, CPU side only (the headless
# dummy renderer does no GPU work, so GPU upload savings do not show up here).
# Run: godot --headless --path game --script res://dev/render_bench.gd
# A 20x20 wall ring with 16 poles and a generator; 2,000 zombies are spawned around it and the
# frames while they hammer the walls are timed (debug_advance(1/30) = one sim frame + one sync).
extends SceneTree

var _started := false


func _process(_delta: float) -> bool:
	if not _started:
		_started = true
		_run()
	return false


func _run() -> void:
	var w: Node3D = ClassDB.instantiate("DPWorld")
	root.add_child(w)
	w.new_game(1234)
	var cp: Vector2i = w.get_command_post_cell()
	var r := 9
	var x0 := cp.x - r
	var x1 := cp.x + r + 1
	var y0 := cp.y - r
	var y1 := cp.y + r + 1
	var built := 0
	built += w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	built += w.build_wall_line(Vector2i(x1, y0), Vector2i(x1, y1))
	built += w.build_wall_line(Vector2i(x1, y1), Vector2i(x0, y1))
	built += w.build_wall_line(Vector2i(x0, y1), Vector2i(x0, y0))
	w.place("generator", Vector2i(cp.x - 2, cp.y + 3), 0)
	w.place("mg_nest", Vector2i(cp.x, cp.y - 4), 0)  # searchlight demand -> generator runs
	var poles := 0
	for i in range(16):
		var a := TAU * i / 16.0
		if w.place("pole", cp + Vector2i(int(round(cos(a) * 6)), int(round(sin(a) * 6))), 0):
			poles += 1
	w.skip_to_night()
	w.debug_advance(1.0)
	var spawned: int = w.debug_spawn_zombies(2000, 30.0, 45.0)
	w.debug_advance(12.0)  # the horde reaches the ring
	var st0: Dictionary = w.debug_render_stats()
	var frames := 0
	var total := 0
	var worst := 0
	var sync_total := 0
	for i in range(600):  # 20 s at 30 fps
		var t0 := Time.get_ticks_usec()
		w.debug_advance(1.0 / 30.0)
		var dt := Time.get_ticks_usec() - t0
		total += dt
		worst = maxi(worst, dt)
		sync_total += int(w.debug_render_stats()["sync_usec"])
		frames += 1
		if w.get_state()["game_over"]:
			break
	var s: Dictionary = w.get_state()
	var st: Dictionary = w.debug_render_stats()
	print("RENDER BENCH walls=%d poles=%d spawned=%d frames=%d frame mean=%.3f ms worst=%.3f ms sync mean=%.3f ms" % [
		built, poles, spawned, frames, total / 1000.0 / frames, worst / 1000.0, sync_total / 1000.0 / frames])
	print("  wall full rebuilds=%d wall recolours=%d pole lamps lit (window start)=%d zombies=%d breached=%d game_over=%s" % [
		int(st["wall_rebuilds"]) - int(st0["wall_rebuilds"]), int(st["wall_color_updates"]) - int(st0["wall_color_updates"]),
		int(st0["pole_lamps_lit"]), s["zombies_alive"], s["walls_breached"], s["game_over"]])
	_worn_bench()
	quit(0)


# Structure-change-heavy case: every placement rewrites the worn-ground channel of the biome map.
func _worn_bench() -> void:
	var w: Node3D = ClassDB.instantiate("DPWorld")
	root.add_child(w)
	w.new_game(4242)
	var cp: Vector2i = w.get_command_post_cell()
	var st0: Dictionary = w.debug_render_stats()
	var n := 0
	var worn := 0
	var t0 := Time.get_ticks_usec()
	for i in range(40):
		var c := cp + Vector2i(-10 + (i % 10) * 2, 8 + (i / 10) * 2)
		if w.place("pole", c, 0):
			w.debug_advance(1.0 / 30.0)
			worn += int(w.debug_render_stats()["worn_usec"])
			n += 1
	var dt := Time.get_ticks_usec() - t0
	var st: Dictionary = w.debug_render_stats()
	print("WORN BENCH placements=%d worn refreshes=%d worn mean=%.3f ms frame-with-change mean=%.3f ms" % [
		n, int(st["worn_updates"]) - int(st0["worn_updates"]), worn / 1000.0 / maxi(n, 1), dt / 1000.0 / maxi(n, 1)])
	w.queue_free()
