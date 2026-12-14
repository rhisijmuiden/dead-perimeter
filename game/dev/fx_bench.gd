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
	quit(0)


func _frames(w: Node3D, n: int) -> float:
	var t := Time.get_ticks_usec()
	for i in n:
		w.debug_advance(1.0 / 30.0)
	return float(Time.get_ticks_usec() - t) / n
