# FX screenshot tour (graphics phase 6): artillery, air strikes, gunship fire, burning and
# collapsing buildings, smoke over the base. Drives the real game scene through the public API
# and dev helpers, takes PNGs at fixed moments. Meant for the Forward+ renderer:
#   VK_ICD_FILENAMES=/opt/lavapipe/lvp_icd.json xvfb-run -a -s "-screen 0 1920x1080x24" \
#     godot --path game --rendering-driver vulkan --rendering-method forward_plus --fixed-fps 20 \
#     --resolution 1920x1080 --audio-driver Dummy --script res://dev/fx_shots.gd -- --out=/tmp/shots --tag=after
# Optional: --only=barrage_day,burn_day (comma list of scene names, see SCENES), --scale=0.5 (3D resolution).
# Settings are set in memory only (nothing is saved to settings.cfg).
extends SceneTree

const SCENES := ["barrage_day", "bomb_day", "salvo_day_close", "gunship_day", "burn_day", "collapse_day", "smoke_base", "craters_after",
		"mlrs_day", "flare_night", "barrage_night", "barrage_night_close", "burn_night"]

var _out := "/tmp/fx_shots"
var _tag := "shot"
var _only: Array = []
var _game: Node = null
var _w: Node3D = null
var _rig: Node3D = null
var _cp := Vector2i.ZERO
var _target := Vector3.ZERO
var _burn_cells: Array[Vector2i] = []
var _impacts := 0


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
	if args.has("scale"):  # software rendering: --scale=0.5 is about three times faster
		root.scaling_3d_scale = float(args.scale)
	change_scene_to_file("res://scenes/game.tscn")
	_run.call_deferred()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _shot(name: String) -> void:
	await process_frame
	var img := root.get_texture().get_image()
	var path := "%s/phase6_%s_%s.png" % [_out, _tag, name]
	img.save_png(path)
	print("SHOT ", path, " fx=", _w.get_fx_stats() if _w.has_method("get_fx_stats") else {})


func _look(pos: Vector3, dist: float, yaw_deg := 45.0) -> void:
	_rig.focus_on(pos, true)
	_rig._distance = dist
	_rig._distance_target = dist
	_rig._yaw = deg_to_rad(yaw_deg)
	_rig._yaw_target = deg_to_rad(yaw_deg)


func _want(scene: String) -> bool:
	return _only.is_empty() or _only.has(scene)


func _ground(x: float, z: float) -> Vector3:
	var c := Vector2i(int(x / 2.0), int(z / 2.0))
	var p: Vector3 = _w.cell_to_world(c)
	return Vector3(x, p.y, z)


func _find_free(kind: String, from: Vector2i, min_r: int) -> Vector2i:
	for r in range(min_r, 40):
		for dy in range(-r, r + 1):
			for dx in range(-r, r + 1):
				if absi(dx) != r and absi(dy) != r:
					continue
				var c := from + Vector2i(dx, dy)
				if _w.can_place(kind, c, 0)["valid"]:
					return c
	return Vector2i(-1, -1)


func _terrain_at(x: float, z: float) -> String:
	return str(_w.get_cell_info(Vector2i(int(x / 2.0), int(z / 2.0))).get("terrain", ""))


# Open grass 150-260 m from the base with forest close by (trees to knock over) and no water or
# road within 22 m (craters on dry ground).
func _pick_target(cpw: Vector3) -> Vector3:
	var best := _ground(cpw.x + 170.0, cpw.z + 40.0)
	var best_score := -1
	for dist in [170.0, 200.0, 230.0, 150.0, 260.0]:
		for k in 24:
			var a := TAU * k / 24.0
			var x: float = cpw.x + cos(a) * dist
			var z: float = cpw.z + sin(a) * dist
			if _terrain_at(x, z) != "grass":
				continue
			var ok := true
			var forest := 0
			for j in 12:
				var b := TAU * j / 12.0
				for r in [8.0, 14.0, 22.0]:
					var t: String = _terrain_at(x + cos(b) * r, z + sin(b) * r)
					if t == "water" or t == "road" or t == "":
						ok = false
					if t == "forest" and r <= 14.0:
						forest += 1
			if ok and forest > best_score and forest <= 14:
				best_score = forest
				best = _ground(x, z)
		if best_score >= 6:
			break
	print("FXSHOTS target forest score ", best_score)
	return best


func _run() -> void:
	await _frames(30)
	_game = current_scene
	_w = _game.world
	_w.set_unlimited_points(true)
	_rig = _game.rig
	_game.get_node("UI").visible = false
	_game.build.visible = false  # no hover / placement preview in the shots
	_w.debug_add_materials(200000)
	_w.set_auto_repair(false)  # damaged buildings keep burning
	for id in ["mortar_pit", "howitzer", "heli_payload", "jet_strikes", "fuel_air_bomb", "attack_helicopters", "airfield", "gunship"]:
		_w.debug_complete_research(id)
	_cp = _w.get_command_post_cell()
	_w.connect("artillery_impact", func(_k, _kills, _x, _y): _impacts += 1)
	# Guns: two howitzers and two mortar pits beside the command post.
	for kind in ["howitzer", "howitzer", "mortar_pit", "mortar_pit"]:
		var at := _find_free(kind, _cp, 5)
		if at.x >= 0:
			_w.place(kind, at, 0)
	# Buildings to burn: barracks, warehouse, tents.
	for kind in ["barracks", "warehouse", "tent", "tent"]:
		var at := _find_free(kind, _cp + Vector2i(-6, 6), 3)
		if at.x >= 0 and _w.place(kind, at, 0):
			_burn_cells.append(at)
	_w.debug_advance(2.0)  # crews take their posts
	var cpw: Vector3 = _w.cell_to_world(_cp)
	_target = _pick_target(cpw)
	print("FXSHOTS cp=", _cp, " target=", _target, " burn=", _burn_cells, " arty=", _w.get_state()["artillery"])
	await _frames(20)

	if _want("barrage_day"):
		await _barrage("barrage_day")
	if _want("bomb_day"):
		await _bomb("bomb_day")
	if _want("salvo_day_close"):
		await _salvo_close("salvo_day_close", _ground(cpw.x - 110.0, cpw.z + 60.0), 40.0, true)
	if _want("gunship_day"):
		await _gunship("gunship_day")
	if _want("burn_day"):
		await _burn("burn_day")
	if _want("collapse_day"):
		await _collapse("collapse_day")
	if _want("smoke_base"):
		await _smoke_base("smoke_base")
	if _want("craters_after"):
		_look(_target, 60.0)
		await _frames(10)
		await _shot("craters_after")
	if _want("plant"):
		await _plant("plant")
	if _want("outpost"):
		await _outpost("outpost")
	if _want("petrol"):
		await _petrol("petrol")
	if _want("mlrs_day"):
		await _mlrs("mlrs_day")
	if _want("barrage_night") or _want("barrage_night_close") or _want("burn_night") or _want("flare_night"):
		_w.skip_to_night()
		_w.debug_advance(30.0)
		await _frames(20)
	if _want("flare_night"):
		await _flares("flare_night")
	if _want("barrage_night"):
		_target = _target + Vector3(-30, 0, 50)
		_target = _ground(_target.x, _target.z)
		await _barrage("barrage_night")
	if _want("barrage_night_close"):
		# Close and low (minimum zoom, flatter pitch): a salvo's dirt fountains rise past the camera.
		var pitch: float = _rig.pitch_deg
		_rig.pitch_deg = 38.0
		await _salvo_close("barrage_night_close", _ground(_target.x + 30.0, _target.z - 30.0), 22.0, false)
		_rig.pitch_deg = pitch
	if _want("burn_night"):
		await _burn("burn_night")
	print("FXSHOTS DONE")
	quit(0)


# Coal plant held by the dead, a fallen pylon, then running with the line up.
func _plant(name: String) -> void:
	var at: Vector3 = _w.get_coal_plant().pos
	var line: Array = _w.get_old_pylons()
	_look(at, 75.0, 35.0)
	await _frames(4)
	await _shot(name + "_dead")
	for o in line:
		if not o.standing:
			_look(o.pos, 55.0, 60.0)
			break
	await _frames(3)
	await _shot(name + "_fallen")
	_w.debug_complete_research("coal_power")
	_w.debug_add_materials(1000)
	_w.debug_take_plant()
	print("FXSHOTS plant ", _w.set_coal_plant(true))
	_w.debug_advance(1.0)
	_look(at, 80.0, 215.0)
	await _frames(60)
	await _shot(name + "_running")
	_look(at + Vector3(0, 0, 0), 55.0, 20.0)
	await _frames(20)
	await _shot(name + "_near")
	_look(line[0].pos, 70.0, 60.0)
	await _frames(4)
	await _shot(name + "_line")


# Quiet outpost: unfolding, standing, standing under netting, at night with the dead coming.
func _outpost(name: String) -> void:
	var cpw: Vector3 = _w.cell_to_world(_cp)
	var at := _open_ground(cpw)
	var id: int = -1
	for i in 32:
		at = cpw + Vector3(90, 0, 0).rotated(Vector3.UP, TAU * i / 32.0)
		id = _w.debug_spawn_vehicle("outpost_kit", at)
		if _w.check_vehicle_order(id, "deploy", Vector2(at.x, at.z), Vector2(at.x, at.z)).ok:
			break
	_look(at, 24.0, 40.0)
	await _frames(4)
	await _shot(name + "_truck")
	print("FXSHOTS outpost ", _w.order_vehicle(id, "deploy", Vector2(at.x, at.z), Vector2(at.x, at.z)))
	_w.debug_advance(36.0)
	at = _w.get_vehicles()[-1].pos
	_look(at, 26.0, 40.0)
	await _frames(4)
	await _shot(name + "_unfold")
	_w.debug_advance(40.0)
	await _frames(4)
	await _shot(name + "_up")
	_look(at, 26.0, 215.0)
	await _frames(4)
	await _shot(name + "_back")
	_w.debug_complete_research("camouflage_netting")
	_look(at, 28.0, 40.0)
	await _frames(4)
	await _shot(name + "_net")


# Petrol station: unclaimed, then claimed with a tanker at the pumps.
func _petrol(name: String) -> void:
	var st: Dictionary = _w.get_petrol_stations()[0]
	var at: Vector3 = st.pos
	_look(at, 45.0, 45.0)
	await _frames(4)
	await _shot(name + "_station")
	var id: int = _w.debug_spawn_vehicle("fuel_tanker", at)
	print("FXSHOTS petrol ", _w.order_vehicle(id, "fuel_run", Vector2(at.x, at.z), Vector2(at.x, at.z)))
	_w.debug_advance(20.0)
	_look(at, 30.0, 45.0)
	await _frames(4)
	await _shot(name + "_tanker")
	_look(at, 24.0, 215.0)
	await _frames(3)
	await _shot(name + "_tanker_back")


# Rocket launcher in the field: the truck, the pod coming up, the ripple and the area it hits.
func _mlrs(name: String) -> void:
	for id in ["heavy_armour", "mlrs"]:
		_w.debug_complete_research(id)
	var cpw: Vector3 = _w.cell_to_world(_cp)
	var at := _open_ground(cpw)
	_w.debug_spawn_vehicle("mlrs", at)
	_look(at, 22.0, 45.0)
	await _frames(4)
	await _shot(name + "_truck")
	_look(at, 22.0, 215.0)
	await _frames(3)
	await _shot(name + "_truck_front")
	var fired := [0]
	_w.connect("artillery_fired", func(_k, _x, _y): fired[0] += 1)
	print("FXSHOTS mlrs ", _w.fire_mission("mlrs", _target.x, _target.z, 1))
	_look(at, 60.0, 215.0)
	_w.debug_advance(3.5)  # pod up and turned (longer when it has to turn far)
	for i in 100:
		await process_frame
		if fired[0] >= 1:
			break
	await _frames(1)
	await _shot(name + "_launch1")
	for i in 60:
		await process_frame
		if fired[0] >= 6:
			break
	await _shot(name + "_launch2")
	_look(_target, 130.0)
	_impacts = 0
	_w.debug_advance(4.0)
	for i in 200:
		await process_frame
		if _impacts >= 6:
			break
	await _shot(name + "_impact")


# Illumination: a mortar flare over a dark field with walkers, then the big howitzer flare.
func _flares(name: String) -> void:
	for id in ["illumination_rounds", "long_burn_illumination"]:
		_w.debug_complete_research(id)
	var p := _target
	var cpw: Vector3 = _w.cell_to_world(_cp)
	var d := Vector2(p.x - cpw.x, p.z - cpw.z).length()
	_w.debug_spawn_zombies(1500, d - 30.0, d + 30.0)
	_look(p, 90.0)
	await _frames(6)
	await _shot(name + "_dark")
	print("FXSHOTS flare ", _w.fire_mission("mortar_illum", p.x, p.z, 1))
	for i in 60:
		_w.debug_advance(0.5)
		if not _w.get_state()["artillery"]["flares"].is_empty():
			break
	await _frames(14)
	await _shot(name + "_mortar")
	_w.debug_advance(50.0)
	print("FXSHOTS flare ", _w.fire_mission("howitzer_illum", p.x, p.z, 1))
	for i in 60:
		_w.debug_advance(0.5)
		if not _w.get_state()["artillery"]["flares"].is_empty():
			break
	_look(p, 170.0)
	await _frames(14)
	await _shot(name + "_howitzer")


# Grass without trees within 14 m, 30-90 m from the post.
func _open_ground(cpw: Vector3) -> Vector3:
	for dist in range(30, 90, 6):
		for k in 24:
			var a := TAU * k / 24.0
			var x := cpw.x + cos(a) * dist
			var z := cpw.z + sin(a) * dist
			if Vector2(x - _target.x, z - _target.z).length() < 210.0:
				continue
			var ok := true
			for j in 12:
				for r in [0.0, 7.0, 14.0]:
					ok = ok and _terrain_at(x + cos(TAU * j / 12.0) * r, z + sin(TAU * j / 12.0) * r) == "grass"
			if ok:
				return _ground(x, z)
	return _ground(cpw.x - 40.0, cpw.z)


func _barrage(name: String) -> void:
	_look(_target, 85.0)
	await _frames(5)
	var a: Dictionary = _w.fire_mission("howitzer", _target.x, _target.z, 3)
	var b: Dictionary = _w.fire_mission("mortar", _target.x - 10.0, _target.z + 8.0, 3)
	print("FXSHOTS fire ", a, " ", b)
	_impacts = 0
	var streak_done := false
	for i in 400:
		await process_frame
		if not streak_done:
			for sh in _w.get_state()["artillery"]["shells"]:
				var near := Vector2(sh["x"] - _target.x, sh["y"] - _target.z).length() < 45.0
				if near and sh["h"] < 30.0 and sh["h"] > 6.0:
					streak_done = true
			if streak_done:
				await _shot(name + "_incoming")
		if _impacts >= 1:
			break
	await _frames(2)
	await _shot(name + "_1")
	await _frames(6)
	await _shot(name + "_2")
	await _frames(20)
	await _shot(name + "_3")
	for i in 160:
		await process_frame
		if _impacts >= 7:
			break
	await _frames(12)
	await _shot(name + "_4")


func _bomb(name: String) -> void:
	var cpw: Vector3 = _w.cell_to_world(_cp)
	var p := _ground(cpw.x - 40.0, cpw.z + 190.0)
	_look(p, 110.0)
	var r: Dictionary = _w.can_air_support("heavy_bomb_run", p.x, p.z)
	var ordered: Variant = _w.air_support("heavy_bomb_run", p.x, p.z)
	print("FXSHOTS bomb ", r, " ", ordered)
	if not r.get("ok", false):
		return
	var blasts := [0]
	_w.connect("jet_strike", func(_k, _kills, _x, _y): blasts[0] += 1)
	# Skip most of the approach (no blasts yet), then render the drop.
	var eta: float = r.get("eta", 5.0)
	if eta > 3.0:
		_w.debug_advance(eta - 2.5)
	for i in 300:
		await process_frame
		if not _w.get_state()["jet_bombs"].is_empty():
			break
	var seen := 0
	for i in 200:
		await process_frame
		var falling: int = _w.get_state()["jet_bombs"].size()
		seen = maxi(seen, falling)
		if seen > 0 and falling < seen:
			break  # the first bomb is down
	await _frames(3)
	await _shot(name + "_1")
	await _frames(10)
	await _shot(name + "_2")
	await _frames(40)
	await _shot(name + "_3")


# A 12-round salvo (dev kind) close up, optionally with a smoke bank beside it: puff edges against
# the ground and the trees, the first frames of the blasts, the dust curtain near the camera.
func _salvo_close(name: String, c: Vector3, dist: float, bank: bool) -> void:
	_look(c, dist, 30.0)
	await _frames(5)
	_fx("salvo", c, 2.4)
	if bank:
		_fx("smoke_bank", _ground(c.x + 12.0, c.z - 4.0), 1.0)
	for w in [1, 6, 14, 40, 80]:
		await _frames(w)
		await _shot(name + "_f%d" % w)


func _gunship(name: String) -> void:
	# Gunship impacts: 105 mm, a 40 mm string, 25 mm bursts (dev kinds; older builds: plain blasts).
	var cpw: Vector3 = _w.cell_to_world(_cp)
	var c := _ground(cpw.x + 120.0, cpw.z - 120.0)
	_look(c, 70.0)
	await _frames(5)
	_fx("gunship_105", c, 2.0)
	for i in 4:
		_fx("gunship_40", _ground(c.x + 14.0 + i * 3.0, c.z - 6.0 + i * 2.0), 0.5)
	await _frames(3)
	for i in 3:
		_fx("gunship_25", _ground(c.x - 12.0, c.z + 8.0 + i * 3.0), 0.2)
	await _frames(1)
	await _shot(name + "_1")
	await _frames(12)
	await _shot(name + "_2")


func _fx(kind: String, p: Vector3, old_size: float) -> void:
	if not _w.debug_fx(kind, p):
		_w.fx_explosion(p, old_size)


func _burn(name: String) -> void:
	if _burn_cells.is_empty():
		return
	var c0: Vector3 = _w.cell_to_world(_burn_cells[0])
	_look(c0, 45.0, 30.0)
	_damage_to(0.2)
	await _frames(70)
	await _shot(name + "_1")
	await _frames(50)
	await _shot(name + "_2")


func _collapse(name: String) -> void:
	if _burn_cells.is_empty():
		return
	var c: Vector2i = _burn_cells[0]
	var p: Vector3 = _w.cell_to_world(c)
	_look(p, 40.0, 30.0)
	await _frames(5)
	await _shot(name + "_0")
	_w.debug_damage(c, 1.0)
	var waits := [2, 6, 8, 12, 40]
	for i in waits.size():
		await _frames(waits[i])
		await _shot(name + "_%d" % (i + 1))


# Brings every test building down to `frac` of its HP (no further when already lower).
func _damage_to(frac: float) -> void:
	for c in _burn_cells:
		var info: Dictionary = _w.get_cell_info(c)
		var mx: float = info.get("max_hp", 0.0)
		var hp: float = info.get("hp", 0.0)
		if info.get("structure", "") != "" and mx > 0.0 and hp > frac * mx:
			_w.debug_damage(c, (hp - frac * mx) / mx)


func _smoke_base(name: String) -> void:
	_damage_to(0.15)
	var cpw: Vector3 = _w.cell_to_world(_cp)
	_look(cpw, 150.0, 60.0)
	await _frames(80)
	await _shot(name)
