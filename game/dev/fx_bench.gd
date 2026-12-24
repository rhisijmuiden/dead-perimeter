# Headless CPU cost of the FX system (dp_fx.cpp): explosions, impact bursts, fires.
# Run: godot --headless --path game --script res://dev/fx_bench.gd
# The dummy renderer does no GPU work: this times the CPU side only (spawn writes, light pool,
# per-frame update). GPU cost (overdraw of smoke/fire billboards) needs a real GPU.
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
	w.new_game(4242)
	w.skip_to_night()
	var c: Vector3 = w.cell_to_world(w.get_command_post_cell())
	# Baseline frame (sim + sync, no effects).
	var base := _frames(w, 60)
	# 20 explosions at once (worst case: a minefield going up).
	var t0 := Time.get_ticks_usec()
	for i in 20:
		w.fx_explosion(c + Vector3(cos(i) * 20.0, 0.0, sin(i) * 20.0), 1.0)
	var boom_us := Time.get_ticks_usec() - t0
	# 16 fires burning + impact barrages every frame.
	for i in 16:
		w.debug_fx("fire", c + Vector3(cos(i * 0.4) * 30.0, 0.0, sin(i * 0.4) * 30.0))
	var t1 := Time.get_ticks_usec()
	var n := 120
	for f in n:
		w.debug_fx("barrage", c + Vector3(15, 0, 15))
		w.debug_advance(1.0 / 30.0)
	var busy := float(Time.get_ticks_usec() - t1) / n
	print("FX BENCH base_frame_us=%.0f busy_frame_us=%.0f (16 fires + 12 hits/frame) 20_explosions_us=%d stats=%s"
			% [base, busy, boom_us, str(w.get_fx_stats())])
	# Burst cost alone, repeated (mean of 10 x 20 big explosions, then one sync to flush).
	var tb := Time.get_ticks_usec()
	for k in 10:
		for i in 20:
			w.fx_explosion(c + Vector3(cos(i) * 20.0, 0.0, sin(i) * 20.0), 2.0)
	var burst := float(Time.get_ticks_usec() - tb) / 10.0
	print("FX BURST 20x big explosion mean_us=%.0f" % burst)
	# The same burst as one frame's sim events (one flush at the end), e.g. a minefield going up.
	var tm := Time.get_ticks_usec()
	for k in 10:
		w.debug_fx("minefield", c)
	print("FX MINEFIELD 20x big explosion, one flush, mean_us=%.0f stats=%s" % [float(Time.get_ticks_usec() - tm) / 10.0, str(w.get_fx_stats())])
	# Phase 6 barrage in one frame: a 12-round 155 mm salvo, a 4-bomb heavy stick and gunship fire
	# (105 + 3 x 40 mm), one flush; the per-frame blast budget caps the particle count.
	if w.debug_fx("salvo", c + Vector3(40, 0, 0)):
		var tz := Time.get_ticks_usec()
		for k in 10:
			w.debug_fx("salvo", c + Vector3(40, 0, 0))
			for b in 4:
				w.debug_fx("heavy_bomb", c + Vector3(-40.0 + b * 14.0, 0, 40))
			w.debug_fx("gunship_105", c + Vector3(0, 0, -40))
			for g in 3:
				w.debug_fx("gunship_40", c + Vector3(g * 4.0, 0, -50))
			w.debug_advance(1.0 / 30.0)
		print("FX BARRAGE 12x155 + 4 heavy bombs + gunship, per frame incl. sync, mean_us=%.0f stats=%s"
				% [float(Time.get_ticks_usec() - tz) / 10.0, str(w.get_fx_stats())])
	# Long session: jump the fx clock past the rebase point with effects alive; ages must not change.
	for i in 4:
		w.debug_fx("fire", c + Vector3(i * 6.0, 0.0, 0.0))
	w.debug_fx("time_skip", Vector3(8190.0 - float(w.get_fx_stats()["time"]), 0, 0))
	w.fx_explosion(c, 1.0)
	w.debug_fx("barrage", c)
	w.debug_fx("fire", c + Vector3(0.0, 0.0, 8.0))
	for i in 120:
		w.debug_advance(1.0 / 30.0)
	var fs: Dictionary = w.get_fx_stats()
	print("FX REBASE time=%.3f rebases=%d rebase_mismatch=%d fires=%d" % [fs["time"], fs.get("rebases", -1), fs.get("rebase_mismatch", -1), fs["fires"]])
	w.queue_free()
	_night(5000)
	quit(0)


# A full night: wall ring with MG towers, soldiers' fire, `n` walkers hammering it, FX on (impacts,
# casings, damaged structures burning). Times the whole frame and the FX share of it.
func _night(n: int) -> void:
	var w: Node3D = ClassDB.instantiate("DPWorld")
	root.add_child(w)
	w.new_game(1234)
	var cp: Vector2i = w.get_command_post_cell()
	var r := 11
	w.build_wall_line(Vector2i(cp.x - r, cp.y - r), Vector2i(cp.x + r + 1, cp.y - r))
	w.build_wall_line(Vector2i(cp.x + r + 1, cp.y - r), Vector2i(cp.x + r + 1, cp.y + r + 1))
	w.build_wall_line(Vector2i(cp.x + r + 1, cp.y + r + 1), Vector2i(cp.x - r, cp.y + r + 1))
	w.build_wall_line(Vector2i(cp.x - r, cp.y + r + 1), Vector2i(cp.x - r, cp.y - r))
	w.place("generator", Vector2i(cp.x - 3, cp.y + 4), 0)
	for p in [Vector2i(cp.x, cp.y - 6), Vector2i(cp.x, cp.y + 6), Vector2i(cp.x - 6, cp.y), Vector2i(cp.x + 6, cp.y)]:
		w.place("mg_nest", p, 0)
	for k in [Vector2i(cp.x + 4, cp.y + 4), Vector2i(cp.x - 6, cp.y - 5), Vector2i(cp.x + 5, cp.y - 6)]:
		w.place("tent", k, 0)
	w.skip_to_night()
	w.debug_advance(1.0)
	var spawned: int = w.debug_spawn_zombies(n, 28.0, 50.0)
	for i in 30:  # the horde reaches the ring (frame by frame, so the FX clock runs too)
		w.debug_advance(0.5)
	var frames := 0
	var total := 0
	var fx_total := 0
	var drain_total := 0
	var sync_total := 0
	var fx_worst := 0
	for i in 300:  # 10 s at 30 fps
		var t0 := Time.get_ticks_usec()
		w.debug_advance(1.0 / 30.0)
		total += Time.get_ticks_usec() - t0
		var st: Dictionary = w.debug_render_stats()
		fx_total += int(st["fx_usec"])
		fx_worst = maxi(fx_worst, int(st["fx_usec"]))
		drain_total += int(st["drain_usec"])
		sync_total += int(st["sync_usec"])
		frames += 1
		if w.get_state()["game_over"]:
			break
	var s: Dictionary = w.get_state()
	print("FX NIGHT walkers=%d frames=%d frame_mean_ms=%.3f sync_mean_ms=%.3f update_fx_mean_us=%.1f update_fx_worst_us=%d drain_mean_us=%.1f zombies=%d fx=%s" % [
		spawned, frames, total / 1000.0 / frames, sync_total / 1000.0 / frames, float(fx_total) / frames, fx_worst,
		float(drain_total) / frames, s["zombies_alive"], str(w.get_fx_stats())])
	w.queue_free()


func _frames(w: Node3D, n: int) -> float:
	var t := Time.get_ticks_usec()
	for i in n:
		w.debug_advance(1.0 / 30.0)
	return float(Time.get_ticks_usec() - t) / n
