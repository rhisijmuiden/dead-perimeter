# Soldier animation showcase: riflemen and snipers on a plain ground and on a wall walkway behind a
# parapet, driven like the game drives them (gait by distance / stride, idle on the clock, aim and
# fire at walkers below the wall), with the clip texture or the old procedural pose shader, filmed
# as frame sequences. Tracers and muzzle flashes are drawn from the muzzle the renderer computes
# (DPWorld.debug_soldier_pose, the same code as the game), so they must leave the drawn barrel.
# Run (Forward+, needs a GPU or lavapipe):
#   godot --path game --rendering-method forward_plus --fixed-fps 20 --resolution 1280x720 \
#     --script res://dev/soldier_showcase.gd -- <out_prefix> [clips|proc] [frames] [views]
# Writes <out_prefix>_<view>_NN.png (views, comma separated: patrol, wall, close, sniper, kneel).
extends SceneTree

const SCALE := 0.97 # SOLDIER_SCALE
const PATROL_SPEED := 0.96 # m/s (core: SOLDIER_WALK * 0.6)
const MOVE_SPEED := 1.6
const RIFLE_INTERVAL := 1.4
const SNIPER_INTERVAL := 3.0
# Procedural pose (the fallback): dp_people.cpp / dp_world_render.cpp constants.
const RIFLE_MUZZLE := Vector3(0.13, 1.45, -0.88)
const SNIPER_MUZZLE := Vector3(0.13, 1.45, -1.2)
const AIM_LIFT := Vector3(-0.045, 0.13, 0.03)
const SHOULDER := Vector3(0.0, 1.42, -0.02)
const HIP := Vector3(0.0, 0.93, 0.0)
const READY := -0.4

var w: Node
var cam: Camera3D
var clips := true
var t := 0.0
var meta := {}
# soldiers: {sniper, mode ("patrol", "move", "idle", "fire"), p0, dir, speed, span, target, seed, offset, lean, mm index}
var soldiers := []
var mm := {} # sniper(bool) -> MultiMesh
var fx_root: Node3D
var flash_mat: StandardMaterial3D
var tracer_mat: StandardMaterial3D


func _initialize() -> void:
	_run()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _soldier(sniper: bool, mode: String, p0: Vector3, dir: Vector3, speed: float, target: Vector3, seed: float, offset: float, span := 8.0) -> void:
	soldiers.append({"sniper": sniper, "mode": mode, "p0": p0, "dir": dir.normalized(), "speed": speed, "span": span, "target": target, "seed": seed,
		"offset": offset, "kneel": false})


func _clip(sniper: bool, name: String) -> Dictionary:
	return meta["rigs"]["sniper" if sniper else "rifle"][name]


func _aim_pose(p: Vector3, a: float, lean: float) -> Vector3:
	# dp_world_render.cpp soldier_aim_pose (procedural fallback).
	var P := SHOULDER + AIM_LIFT
	var q := p + AIM_LIFT
	var r := Vector3(q.x, P.y + cos(a) * (q.y - P.y) - sin(a) * (q.z - P.z), P.z + sin(a) * (q.y - P.y) + cos(a) * (q.z - P.z))
	var cl := cos(-lean)
	var sl := sin(-lean)
	return Vector3(r.x, HIP.y + cl * (r.y - HIP.y) - sl * (r.z - HIP.z), HIP.z + sl * (r.y - HIP.y) + cl * (r.z - HIP.z))


func _yaw_xform(l: Vector3, yaw: float) -> Vector3:
	return Vector3(cos(yaw) * l.x + sin(yaw) * l.z, l.y, -sin(yaw) * l.x + cos(yaw) * l.z)


func _update(dt: float) -> void:
	t += dt
	for n in fx_root.get_children():
		n.queue_free()
	var k := {false: 0, true: 0}
	for s in soldiers:
		var sniper: bool = s["sniper"]
		var mode: String = s["mode"]
		var dist: float = s["speed"] * t
		var along := fmod(dist, s["span"]) if s["speed"] > 0.0 else 0.0
		var base: Vector3 = s["p0"] + s["dir"] * along
		var yaw := atan2(-s["dir"].x, -s["dir"].z)
		var since := 99.0
		var st := {"base": base, "yaw": yaw, "seed": s["seed"]}
		var firing := mode == "fire"
		var lean := 0.0
		if firing:
			var tgt: Vector3 = s["target"]
			var interval := SNIPER_INTERVAL if sniper else RIFLE_INTERVAL
			since = fmod(t + s["offset"], interval)
			var d := Vector2(tgt.x - base.x, tgt.z - base.z).length()
			var th0 := atan2((tgt.y - base.y) / SCALE - (SHOULDER.y + AIM_LIFT.y), maxf(d, 0.3) / SCALE)
			lean = 0.0 if s["kneel"] else 0.6 * clampf((-th0 - 0.55) / 0.6, 0.0, 1.0)
			st["target"] = tgt
			st["lean"] = lean
			var fname := "kneel_fire" if s["kneel"] else "fire"
			var aname := "kneel_aim" if s["kneel"] else "aim"
			var fc := _clip(sniper, fname) if clips else {}
			if clips and since < fc["seconds"]:
				st["clip"] = fname
				st["u"] = since / fc["seconds"]
			else:
				st["clip"] = aname
				st["u"] = (t * (0.9 + 0.2 * s["seed"]) + s["seed"] * 17.0) / (_clip(sniper, aname)["seconds"] if clips else 4.0)
		elif mode == "idle":
			st["clip"] = "idle"
			st["u"] = (t + s["seed"] * 37.0) / (_clip(sniper, "idle")["seconds"] if clips else 8.0)
		else:
			st["clip"] = mode
			st["u"] = dist / (_clip(sniper, mode)["stride_m"] if clips else 1.0)
		var custom: Color
		var alpha := 1.0
		var muzzle: Vector3
		var bdir: Vector3
		if clips:
			var r: Dictionary = w.debug_soldier_pose(sniper, st)
			custom = r["custom"]
			alpha = r["alpha"]
			yaw = r["yaw"]
			muzzle = r["muzzle"]
			bdir = r["dir"]
		else:
			var ml := SNIPER_MUZZLE if sniper else RIFLE_MUZZLE
			var a := READY
			var mp: Vector3
			var bd: Vector3
			if firing:
				var tgt: Vector3 = s["target"]
				var dx := tgt.x - base.x
				var dz := tgt.z - base.z
				var Dl := maxf(Vector2(dx, dz).length(), 0.3) / SCALE
				var dh := (tgt.y - base.y) / SCALE
				var xb := ml.x + AIM_LIFT.x
				yaw = atan2(-dx, -dz) + atan2(xb, sqrt(maxf(Dl * Dl - xb * xb, 0.01)))
				a = atan2(dh - (SHOULDER.y + AIM_LIFT.y), Dl) + lean
				for i in 3:
					var m := _aim_pose(ml, a, lean)
					a = clampf(atan2(dh - m.y, maxf(Dl + m.z, 0.15)) + lean, maxf(-1.3, lean - 1.4), 0.45)
				mp = _aim_pose(ml, a, lean)
				bd = Vector3(0, sin(a - lean), -cos(a - lean))
			else:
				var c := cos(a)
				var sn := sin(a)
				mp = Vector3(ml.x, SHOULDER.y + c * (ml.y - SHOULDER.y) - sn * (ml.z - SHOULDER.z), SHOULDER.z + sn * (ml.y - SHOULDER.y) + c * (ml.z - SHOULDER.z))
				bd = Vector3(0, sin(a), -cos(a))
			muzzle = base + _yaw_xform(mp, yaw) * SCALE
			bdir = _yaw_xform(bd, yaw)
			var phase := 0.0 if (firing or mode == "idle") else fmod(dist * 2.6, TAU)
			custom = Color(phase, 1.0 + lean if firing else 0.0, s["seed"], a if firing else 0.0)
		var m: MultiMesh = mm[sniper]
		var i: int = k[sniper]
		k[sniper] = i + 1
		m.set_instance_transform(i, Transform3D(Basis(Vector3.UP, yaw).scaled(Vector3(SCALE, SCALE, SCALE)), base))
		var col := Color(0.09, 0.1, 0.045) if sniper else Color(0.07, 0.08, 0.035)
		m.set_instance_color(i, Color(col.r, col.g, col.b, alpha))
		m.set_instance_custom_data(i, custom)
		if firing and since < 0.1:
			# Flash at the drawn muzzle, tracer out along the drawn barrel to the target.
			var tgt: Vector3 = s["target"]
			var len := maxf(0.3, (tgt - muzzle).dot(bdir))
			_beam(muzzle, bdir, len)
			var fl := MeshInstance3D.new()
			var sm := SphereMesh.new()
			sm.radius = 0.06 if not sniper else 0.08
			sm.height = sm.radius * 2.0
			sm.material = flash_mat
			fl.mesh = sm
			fl.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			fx_root.add_child(fl)
			fl.position = muzzle + bdir * 0.05


func _beam(from: Vector3, dir: Vector3, len: float) -> void:
	var b := MeshInstance3D.new()
	var cm := CylinderMesh.new()
	cm.top_radius = 0.012
	cm.bottom_radius = 0.012
	cm.height = len
	cm.radial_segments = 6
	cm.material = tracer_mat
	b.mesh = cm
	b.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	fx_root.add_child(b)
	var y := dir.normalized()
	var x := y.cross(Vector3.UP if absf(y.y) < 0.95 else Vector3.RIGHT).normalized()
	var z := x.cross(y)
	b.transform = Transform3D(Basis(x, y, z), from + y * (len * 0.5))


func _look(focus: Vector3, dist: float, yaw_deg: float, pitch_deg: float) -> void:
	var p := deg_to_rad(pitch_deg)
	var y := deg_to_rad(yaw_deg)
	cam.global_position = focus + Vector3(sin(y) * cos(p), sin(p), cos(y) * cos(p)) * dist
	cam.look_at(focus, Vector3.UP)


func _box(size: Vector3, pos: Vector3, col: Color) -> void:
	var mi := MeshInstance3D.new()
	var bm := BoxMesh.new()
	bm.size = size
	var m := StandardMaterial3D.new()
	m.albedo_color = col
	m.roughness = 0.95
	bm.material = m
	mi.mesh = bm
	mi.position = pos
	root.add_child(mi)


func _run() -> void:
	var args := OS.get_cmdline_user_args()
	var out: String = args[0] if args.size() > 0 else "/tmp/soldiers"
	clips = (args[1] if args.size() > 1 else "clips") == "clips"
	var nframes: int = int(args[2]) if args.size() > 2 else 16
	var only: PackedStringArray = (args[3] if args.size() > 3 else "patrol,wall,close,sniper,kneel").split(",")
	w = ClassDB.instantiate("DPWorld")
	RenderingServer.global_shader_parameter_add("dp_thermal", RenderingServer.GLOBAL_VAR_TYPE_FLOAT, 0.0)
	if clips:
		var js := FileAccess.get_file_as_string("res://assets/anim/soldier_anim.json")
		meta = JSON.parse_string(js)
		if not w.debug_soldier_pose(false, {}).get("ok", false):
			push_error("clip texture not loaded")
			quit(1)
			return
	var env := WorldEnvironment.new()
	var e := Environment.new()
	e.background_mode = Environment.BG_COLOR
	e.background_color = Color(0.55, 0.6, 0.64)
	e.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	e.ambient_light_color = Color(0.62, 0.66, 0.72)
	e.ambient_light_energy = 0.55
	e.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	e.glow_enabled = true
	env.environment = e
	root.add_child(env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-50, 35, 0)
	sun.light_energy = 1.3
	sun.shadow_enabled = true
	root.add_child(sun)
	_box(Vector3(80, 0.1, 80), Vector3(0, -0.05, 0), Color(0.3, 0.27, 0.2))
	# Wall along X at z = -10: walkway deck at 2.2 m (z -9.3 .. -8.1), parapet 1.15 m high on the outside.
	_box(Vector3(14, 2.2, 0.6), Vector3(0, 1.1, -10.0), Color(0.42, 0.4, 0.37))
	_box(Vector3(14, 1.15, 0.35), Vector3(0, 2.2 + 0.575, -10.12), Color(0.45, 0.43, 0.4))
	_box(Vector3(14, 0.12, 1.3), Vector3(0, 2.14, -9.05), Color(0.36, 0.28, 0.2))
	fx_root = Node3D.new()
	root.add_child(fx_root)
	flash_mat = StandardMaterial3D.new()
	flash_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	flash_mat.albedo_color = Color(1.0, 0.8, 0.4)
	flash_mat.emission_enabled = true
	flash_mat.emission = Color(1.0, 0.7, 0.3)
	flash_mat.emission_energy_multiplier = 4.0
	tracer_mat = flash_mat.duplicate()
	tracer_mat.albedo_color = Color(1.0, 0.55, 0.2)
	# Patrol area (ground, z 0 .. 6): patrol, move, idle.
	_soldier(false, "patrol", Vector3(-5, 0, 1.0), Vector3(1, 0, 0), PATROL_SPEED, Vector3(), 0.21, 0.0, 9.0)
	_soldier(false, "move", Vector3(-6, 0, 3.0), Vector3(1, 0, 0), MOVE_SPEED, Vector3(), 0.63, 0.0, 12.0)
	_soldier(false, "idle", Vector3(1.5, 0, 0.0), Vector3(0.2, 0, -1), 0.0, Vector3(), 0.47, 0.0)
	_soldier(true, "patrol", Vector3(-5.6, 0, -0.5), Vector3(1, 0, 0), PATROL_SPEED, Vector3(), 0.82, 0.0, 9.0)
	# Squad on the walkway (deck 2.2 m) firing at walkers outside the wall, near (steep) and far.
	var deck := 2.2
	var tg := [Vector3(-3.5, 1.1, -13.0), Vector3(-1.0, 1.1, -19.0), Vector3(1.6, 1.1, -11.2), Vector3(4.0, 1.1, -24.0)]
	for i in 4:
		_soldier(false, "fire", Vector3(-3.0 + 2.2 * i, deck, -9.0), Vector3(0, 0, -1), 0.0, tg[i], 0.13 + 0.19 * i, 0.35 * i)
	# Snipers: one on the walkway (standing), one on the ground in front of the wall (kneeling).
	_soldier(true, "fire", Vector3(6.0, deck, -9.0), Vector3(0, 0, -1), 0.0, Vector3(9.0, 1.1, -32.0), 0.58, 0.0)
	_soldier(true, "fire", Vector3(-9.0, 0.0, -13.5), Vector3(0, 0, -1), 0.0, Vector3(-11.0, 1.1, -34.0), 0.37, 0.9)
	soldiers[-1]["kneel"] = true
	# Walkers as targets (idle / attacking the wall).
	var wm := MultiMesh.new()
	wm.transform_format = MultiMesh.TRANSFORM_3D
	wm.use_colors = true
	wm.use_custom_data = true
	var targets := tg + [Vector3(9.0, 1.1, -32.0), Vector3(-11.0, 1.1, -34.0)]
	wm.instance_count = targets.size()
	wm.mesh = w.debug_walker_mesh(0)
	for i in targets.size():
		var p: Vector3 = targets[i] - Vector3(0, 1.1, 0)
		wm.set_instance_transform(i, Transform3D(Basis(Vector3.UP, PI), p))
		wm.set_instance_color(i, Color(0.06, 0.06, 0.05, 0.3))
		wm.set_instance_custom_data(i, Color(0.0, 0.0, 0.1 + 0.13 * i, -1.0))
	var wmi := MultiMeshInstance3D.new()
	wmi.multimesh = wm
	wmi.material_override = w.debug_walker_material(true, false)
	root.add_child(wmi)
	for sniper in [false, true]:
		var m := MultiMesh.new()
		m.transform_format = MultiMesh.TRANSFORM_3D
		m.use_colors = true
		m.use_custom_data = true
		var n := 0
		for s in soldiers:
			n += 1 if s["sniper"] == sniper else 0
		m.instance_count = n
		m.mesh = w.debug_soldier_mesh(sniper)
		var mi := MultiMeshInstance3D.new()
		mi.multimesh = m
		mi.material_override = w.debug_soldier_material(clips)
		root.add_child(mi)
		mm[sniper] = m
	cam = Camera3D.new()
	cam.fov = 30.0
	root.add_child(cam)
	cam.current = true
	_update(0.0)
	await _frames(3)
	var views := {
		"patrol": [Vector3(-2.5, 0.9, 1.5), 9.0, 35.0, 12.0],
		"wall": [Vector3(0.8, 2.9, -10.0), 10.5, -28.0, 24.0],
		"close": [Vector3(-3.0, 3.2, -10.2), 3.6, -42.0, 14.0],
		"sniper": [Vector3(6.6, 3.2, -10.2), 3.8, -55.0, 12.0],
		"kneel": [Vector3(-9.4, 0.8, -14.2), 3.6, 65.0, 10.0],
	}
	for v in views:
		if not only.has(v):
			continue
		t = 0.0
		var a: Array = views[v]
		_look(a[0], a[1], a[2], a[3])
		for f in nframes:
			_update(0.05)
			if v == "patrol":
				_look(a[0] + Vector3(PATROL_SPEED * t, 0, 0), a[1], a[2], a[3])
			await _frames(1)
			var img := root.get_viewport().get_texture().get_image()
			img.save_png("%s_%s_%02d.png" % [out, v, f])
	print("SHOWCASE DONE")
	w.free()
	quit(0)
