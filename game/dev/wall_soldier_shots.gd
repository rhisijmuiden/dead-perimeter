# Soldiers firing from wall walkways (graphics phase 7, crenels): a wall ring around the command
# post with a tier 7 north side (both corners), tier 6 east, tier 4 south, tier 7 west, rifle
# squads and sniper teams manning the sides (as many as the beds allow), a night horde at the foot of
# the wall, then close-ups (outside, above, at a corner) of the soldier nearest each view point while
# they fire steeply down. Real game scene, public API. About 5 minutes on lavapipe.
#   VK_ICD_FILENAMES=/opt/lavapipe/lvp_icd.json DISPLAY=:97 godot --path game --rendering-driver vulkan \
#     --rendering-method forward_plus --fixed-fps 20 --resolution 1280x720 --audio-driver Dummy \
#     --script res://dev/wall_soldier_shots.gd -- --out=/tmp/shots --tag=after [--only=t7_corner,t4]
# Writes <out>/phase7_crenels_<tag>_<view>_<0..2>.png (three moments per view).
extends SceneTree

const VIEWS := ["t7_wall", "t7_close", "t7_corner", "t7_corner_above", "t7_corner_top", "t6_wall", "t6_above", "t4_wall", "t4_above"]

var _out := "/tmp/crenel_shots"
var _tag := "shot"
var _only: Array = []
var _game: Node = null
var _w: Node3D = null
var _cam: Camera3D = null
var _cp := Vector2i.ZERO
var _r := 7


func _initialize() -> void:
	var args := {}
	for a in OS.get_cmdline_user_args():
		var kv := a.trim_prefix("--").split("=", true, 1)
		args[kv[0]] = kv[1] if kv.size() > 1 else "1"
	_out = args.get("out", _out)
	_tag = args.get("tag", _tag)
	if args.has("only"):
		_only = str(args.only).split(",")
	DirAccess.make_dir_recursive_absolute(_out)
	var settings := root.get_node_or_null("Settings")
	if settings:
		settings.edge_scroll = false
		settings.pending_seed = int(args.get("seed", "4242"))
		settings.fog_of_war = false
		settings.creative = false
		settings.locale = "en"
	change_scene_to_file("res://scenes/game.tscn")
	_run.call_deferred()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _world(c: Vector2i) -> Vector3:
	return _w.cell_to_world(c)


func _stairs_near(c: Vector2i, inward: Vector2i) -> void:
	for d in [0, 1, -1, 2, -2, 3, -3]:
		var side: Vector2i = Vector2i(inward.y, inward.x) * d
		var at: Vector2i = c + inward + side
		if _w.can_place("wall_stairs", at, 0)["valid"] and _w.place("wall_stairs", at, 0):
			return
	print("CRENELS no stairs near ", c)


func _run() -> void:
	await _frames(30)
	_game = current_scene
	_w = _game.world
	_w.set_unlimited_points(true)
	_game.get_node("UI").visible = false
	_game.build.visible = false
	_w.debug_add_materials(500000)
	_w.debug_add_cp(5000.0)
	for id in ["wall_t2", "wall_t3", "wall_t4", "wall_t5", "wall_t6", "wall_t7", "barracks", "mg_drill", "sniper_training"]:
		_w.debug_complete_research(id)
	_cp = _w.get_command_post_cell()
	var x0 := _cp.x - _r
	var x1 := _cp.x + _r
	var y0 := _cp.y - _r
	var y1 := _cp.y + _r
	var built := 0
	built += _w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0), 7) # north, both corners
	built += _w.build_wall_line(Vector2i(x1, y0 + 1), Vector2i(x1, y1 - 1), 6) # east
	built += _w.build_wall_line(Vector2i(x0, y1), Vector2i(x1, y1), 4) # south
	built += _w.build_wall_line(Vector2i(x0, y0 + 1), Vector2i(x0, y1 - 1), 7) # west
	_stairs_near(Vector2i(_cp.x + 3, y0), Vector2i(0, 1))
	_stairs_near(Vector2i(x1, _cp.y + 2), Vector2i(-1, 0))
	_stairs_near(Vector2i(_cp.x + 2, y1), Vector2i(0, -1))
	_stairs_near(Vector2i(x0, _cp.y + 2), Vector2i(1, 0))
	for i in 4:
		for k in [Vector2i(-3, 3), Vector2i(3, 3), Vector2i(-3, -3), Vector2i(3, -3), Vector2i(0, 4), Vector2i(0, -4)]:
			if _w.can_place("barracks", _cp + k, 0)["valid"] and _w.place("barracks", _cp + k, 0):
				break
	print("CRENELS built ", built, " cp ", _cp)
	var asked := {"rifle_squad": 0, "sniper_team": 0}
	for i in 60:
		for id in asked:
			if asked[id] < 4 and _w.requisition(id):
				asked[id] += 1
		_w.debug_advance(5.0)
		if _w.get_squads().size() >= 8:
			break
	var squads: Array = _w.get_squads()
	print("CRENELS squads ", squads.size(), " reqs ", _w.get_requisitions().map(func(r): return [r["id"], r["reason"]]))
	var sides := [[Vector2i(x0, y0), Vector2i(x1, y0)], [Vector2i(x1, y0), Vector2i(x1, y1)], [Vector2i(x0, y1), Vector2i(x1, y1)], [Vector2i(x0, y0), Vector2i(x0, y1)]]
	var rifles := squads.filter(func(q): return q["kind"] == "rifle_squad")
	var snipers := squads.filter(func(q): return q["kind"] == "sniper_team")
	for i in 4:
		for lst in [rifles, snipers]:
			if i < lst.size():
				var ok: bool = _w.order_squad(lst[i]["id"], "man_wall", sides[i][0], sides[i][1])
				if not ok:
					print("CRENELS order failed ", lst[i]["name"], " ", _w.preview_squad_order(lst[i]["id"], "man_wall", sides[i][0], sides[i][1]))
	for i in 60:
		_w.debug_advance(1.0)
		var on := 0
		var tot := 0
		for q in _w.get_squads():
			for so in q["soldiers"]:
				tot += 1
				on += 1 if so["on_wall"] else 0
		if on == tot:
			break
	for q in _w.get_squads():
		print("CRENELS ", q["name"], " ", q["order"], " ", q["soldiers"].map(func(s): return [s["state"], s["on_wall"]]))
	_w.skip_to_night()
	_w.debug_advance(20.0)
	_cam = Camera3D.new()
	_cam.fov = 40.0
	_cam.near = 0.1
	_cam.far = 500.0
	root.add_child(_cam)
	_cam.make_current()
	var north := _world(Vector2i(_cp.x - 2, y0))
	var corner := _world(Vector2i(x0, y0))
	var east := _world(Vector2i(x1, _cp.y - 1))
	var south := _world(Vector2i(_cp.x - 1, y1))
	# Views: [near this point, deck height, camera offset from the soldier found there, sniper first]
	var views := {
		"t7_wall": [north, 4.42, Vector3(2.5, 3.6, -5.0), false],
		"t7_corner": [corner, 4.42, Vector3(-3.6, 3.4, -3.6), false],
		"t7_corner_top": [corner, 4.42, Vector3(2.0, 5.5, 4.5), false],
		"t6_wall": [east, 2.47, Vector3(5.0, 3.2, -2.0), true],
		"t4_wall": [south, 2.3, Vector3(-2.0, 3.0, 5.0), true],
		"t7_close": [north, 4.42, Vector3(1.4, 1.2, -2.8), true],
		"t7_corner_above": [corner, 4.42, Vector3(0.0, 6.5, 1.2), false],
		"t6_above": [east, 2.47, Vector3(1.0, 6.0, 0.0), true],
		"t4_above": [south, 2.3, Vector3(0.0, 6.0, -1.0), true],
	}
	for v in VIEWS:
		if not (_only.is_empty() or _only.has(v)):
			continue
		var near: Vector3 = views[v][0]
		var deck: float = views[v][1]
		var off: Vector3 = views[v][2]
		# Outside the ring's corners (never inside the wall); they walk up to its foot.
		var d := (_r + 1) * 2.0 * 1.42
		# Walkers right at the foot of the wall, so the shots go steeply down.
		_w.debug_spawn_zombies(250, d + 1.0, d + 8.0)
		_w.debug_advance(9.0)
		for k in 3:
			_w.debug_advance(0.9 + 0.35 * k)
			# The soldier on the wall nearest the point (snipers first where asked), as the sim has him.
			var best := near
			var bd := 1e9
			for q in _w.get_squads():
				for so in q["soldiers"]:
					if not so["on_wall"]:
						continue
					var p: Vector3 = so["pos"]
					var dd := Vector2(p.x - near.x, p.z - near.z).length() - (3.0 if (q["kind"] == "sniper_team") == views[v][3] else 0.0)
					if dd < bd:
						bd = dd
						best = p
			var tgt := Vector3(best.x, _world(Vector2i(int(best.x / 2.0), int(best.z / 2.0))).y + deck + 1.0, best.z)
			_cam.global_position = tgt + off
			_cam.look_at(tgt, Vector3.UP)
			await _frames(4)
			var img := root.get_texture().get_image()
			var path := "%s/phase7_crenels_%s_%s_%d.png" % [_out, _tag, v, k]
			img.save_png(path)
			print("SHOT ", path)
	print("CRENELS done state ", _w.get_state()["zombies"] if _w.get_state().has("zombies") else "")
	quit()
