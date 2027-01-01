# Survivor and body animation showcase: survivors walking, hurrying, idling and at work (field,
# hand pump, a wall being repaired) and killed walkers falling into their lying pose, driven like
# DPWorld.update_survivors / update_bodies drive them, with the clip textures or procedurally, filmed
# as frame sequences.
# Run (Forward+, needs a GPU or lavapipe):
#   godot --path game --rendering-method forward_plus --fixed-fps 20 --resolution 1280x720 \
#     --script res://dev/survivor_showcase.gd -- <out_prefix> [clips|proc] [frames] [day|night]
# Writes <out_prefix>_<view>_NN.png (view: survivors, work, falls, field).
extends SceneTree

const SPEED := 1.4 # m/s, SURVIVOR_WALK
const SCALE := 0.95 # survivors are drawn at 0.95

var w: Node
var smm: MultiMesh
var bmm: MultiMesh
var cam: Camera3D
var clips := true
var t := 0.0
var sclips := {}
var bclips := {}
var survivors := [] # {p0, dir, moving, clip, seed, col, span}
var bodies := [] # {pos, yaw, clip, seed, col, t0}


func _initialize() -> void:
	_run()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _row(c: Dictionary, u: float) -> float:
	if c["loop"]:
		return c["row"] + (u - floor(u)) * c["frames"]
	return c["row"] + clampf(u, 0.0, 1.0) * (c["frames"] - 1.0)


func _update(dt: float) -> void:
	t += dt
	for i in survivors.size():
		var s: Dictionary = survivors[i]
		var d: Vector3 = s["dir"]
		var dist: float = SPEED * t if s["moving"] else 0.0
		var p: Vector3 = s["p0"] + d * fmod(dist, s["span"])
		smm.set_instance_transform(i, Transform3D(Basis(Vector3.UP, atan2(-d.x, -d.z)).scaled(Vector3.ONE * SCALE), p))
		smm.set_instance_color(i, s["col"])
		var seed: float = s["seed"]
		if clips and not sclips.is_empty():
			var c: Dictionary = sclips[s["clip"]]
			var u: float
			if s["moving"]:
				u = dist / (c["stride"] * SCALE)
			else:
				u = (t * (0.9 + 0.2 * seed) + seed * 37.0) / c["seconds"]
			var r := _row(c, u)
			smm.set_instance_custom_data(i, Color(r, r, 0.0, seed))
		else:
			smm.set_instance_custom_data(i, Color(dist * 2.6, 0.0, seed, 0.0))
	for i in bodies.size():
		var b: Dictionary = bodies[i]
		var age: float = fmod(t - b["t0"], 4.0) if b["t0"] >= 0.0 else 30.0
		var tr := Transform3D(Basis(Vector3.UP, b["yaw"]), b["pos"])
		if clips and not bclips.is_empty():
			var c: Dictionary = bclips[b["clip"]]
			bmm.set_instance_transform(i, tr)
			bmm.set_instance_custom_data(i, Color(minf(age / c["seconds"], 1.0), 0.0, b["seed"], (c["index"] + 0.5) / 8.0))
		else:
			# Static lying pose (the old look): laid down by the transform, hips on the ground.
			var down: bool = b["seed"] < 0.65
			var basis := Basis(Vector3.UP, b["yaw"]) * Basis(Vector3.RIGHT, -PI * 0.5 if down else PI * 0.5)
			bmm.set_instance_transform(i, Transform3D(basis, b["pos"] - basis * Vector3(0, 0.95, 0) + Vector3(0, 0.12, 0)))
			bmm.set_instance_custom_data(i, Color(fmod(b["seed"] * 7.3, 1.0), 0.0, b["seed"], 1.0 if down else 0.0))
		bmm.set_instance_color(i, b["col"])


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
	var out: String = args[0] if args.size() > 0 else "/tmp/survivors"
	clips = (args[1] if args.size() > 1 else "clips") == "clips"
	var nframes: int = int(args[2]) if args.size() > 2 else 12
	var night := (args[3] if args.size() > 3 else "day") == "night"
	w = ClassDB.instantiate("DPWorld")
	RenderingServer.global_shader_parameter_add("dp_thermal", RenderingServer.GLOBAL_VAR_TYPE_FLOAT, 0.0)
	sclips = w.debug_human_clips(false)
	bclips = w.debug_human_clips(true)
	print("survivor clips: ", sclips.keys(), " body clips: ", bclips.keys())
	var env := WorldEnvironment.new()
	var e := Environment.new()
	e.background_mode = Environment.BG_COLOR
	e.background_color = Color(0.06, 0.07, 0.09) if night else Color(0.5, 0.53, 0.55)
	e.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	e.ambient_light_color = Color(0.35, 0.42, 0.55) if night else Color(0.6, 0.62, 0.66)
	e.ambient_light_energy = 0.35 if night else 0.55
	e.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	env.environment = e
	root.add_child(env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-50, 35, 0)
	sun.light_energy = 0.25 if night else 1.25
	sun.light_color = Color(0.7, 0.8, 1.0) if night else Color(1.0, 0.96, 0.88)
	sun.shadow_enabled = true
	root.add_child(sun)
	if night:
		var lamp := OmniLight3D.new()
		lamp.position = Vector3(0.0, 3.5, 1.5)
		lamp.omni_range = 14.0
		lamp.light_energy = 2.2
		lamp.light_color = Color(1.0, 0.78, 0.5)
		lamp.shadow_enabled = true
		root.add_child(lamp)
	_box(Vector3(60, 0.02, 60), Vector3(0, -0.01, 0), Color(0.28, 0.25, 0.19))
	# A wall being repaired, a hand pump, a strip of tilled field.
	_box(Vector3(6, 2.4, 0.5), Vector3(3.0, 1.2, -4.0), Color(0.4, 0.38, 0.34))
	_box(Vector3(0.16, 1.0, 0.16), Vector3(-2.0, 0.5, -2.6), Color(0.2, 0.22, 0.2))
	_box(Vector3(0.7, 0.06, 0.08), Vector3(-2.0, 0.98, -2.35), Color(0.2, 0.22, 0.2))
	_box(Vector3(5, 0.05, 3), Vector3(-6.0, 0.02, -3.0), Color(0.2, 0.15, 0.1))
	var scol := [Color(0.35, 0.3, 0.22, 0.2), Color(0.18, 0.22, 0.3, 0.53), Color(0.4, 0.12, 0.1, 0.09), Color(0.25, 0.28, 0.2, 0.34),
		Color(0.3, 0.3, 0.32, 0.6), Color(0.45, 0.36, 0.2, 0.4), Color(0.15, 0.15, 0.17, 0.15), Color(0.32, 0.2, 0.28, 0.03)]
	var sdefs := [
		[Vector3(-5.0, 0, 2.0), Vector3(1, 0, 0), true, "walk", 0.13],
		[Vector3(-6.2, 0, 3.0), Vector3(1, 0, 0.02), true, "walk", 0.62],
		[Vector3(-5.5, 0, 4.4), Vector3(1, 0, 0), true, "hurry", 0.41],
		[Vector3(1.0, 0, 1.2), Vector3(0.6, 0, 1), false, "idle", 0.27],
		[Vector3(2.0, 0, 0.6), Vector3(-0.5, 0, 1), false, "idle", 0.84],
		[Vector3(-6.5, 0, -3.0), Vector3(1, 0, 0.3), false, "tend", 0.35],
		[Vector3(-5.0, 0, -2.2), Vector3(-0.4, 0, -1), false, "tend", 0.71],
		[Vector3(-2.0, 0, -1.8), Vector3(0, 0, -1), false, "pump", 0.55],
		[Vector3(2.4, 0, -3.1), Vector3(0, 0, -1), false, "hammer", 0.19],
		[Vector3(4.0, 0, -3.15), Vector3(0, 0, -1), false, "hammer", 0.93],
	]
	for i in sdefs.size():
		var dfn: Array = sdefs[i]
		survivors.append({"p0": dfn[0], "dir": (dfn[1] as Vector3).normalized(), "moving": dfn[2], "clip": dfn[3], "seed": dfn[4], "col": scol[i % 8], "span": 11.0})
	# Bodies: a row falling (each clip, facing the camera side), looping every 4 s; a field of
	# fallen ones (all clips, mirrored or not, at the end of their fall).
	var bcol := [Color(0.05, 0.05, 0.06, 0.2), Color(0.09, 0.03, 0.025, 0.03), Color(0.06, 0.07, 0.05, 0.53), Color(0.12, 0.11, 0.09, 0.09),
		Color(0.03, 0.04, 0.06, 0.34), Color(0.1, 0.06, 0.04, 0.4), Color(0.07, 0.07, 0.07, 0.15), Color(0.05, 0.06, 0.08, 0.6)]
	var names := ["fall_fwd", "fall_sprawl", "fall_back", "fall_sit", "fall_knees"]
	for i in 5:
		bodies.append({"pos": Vector3(14.0 + 2.6 * i, 0, 0.0), "yaw": PI * 0.5, "clip": names[i], "seed": [0.2, 0.3, 0.45, 0.15, 0.4][i], "col": bcol[i], "t0": 0.15 * i})
	for i in 24:
		var h := fmod(sin(i * 12.9898) * 43758.5453, 1.0)
		h = absf(h)
		bodies.append({"pos": Vector3(14.0 + (i % 6) * 2.2 + h, 0, 6.0 + (i / 6) * 2.3 + h * 0.8), "yaw": h * TAU, "clip": names[i % 5],
			"seed": fmod(h * 7.77 + i * 0.137, 1.0), "col": bcol[i % 8], "t0": -1.0})
	smm = MultiMesh.new()
	smm.transform_format = MultiMesh.TRANSFORM_3D
	smm.use_colors = true
	smm.use_custom_data = true
	smm.instance_count = survivors.size()
	smm.mesh = w.debug_walker_mesh(0)
	var smi := MultiMeshInstance3D.new()
	smi.multimesh = smm
	var sm: ShaderMaterial = w.debug_human_material(false, clips)
	sm.set_shader_parameter("night", 1.0 if night else 0.0)
	smi.material_override = sm
	root.add_child(smi)
	bmm = MultiMesh.new()
	bmm.transform_format = MultiMesh.TRANSFORM_3D
	bmm.use_colors = true
	bmm.use_custom_data = true
	bmm.instance_count = bodies.size()
	bmm.mesh = w.debug_walker_mesh(0)
	var bmi := MultiMeshInstance3D.new()
	bmi.multimesh = bmm
	var bm: ShaderMaterial = w.debug_human_material(true, clips)
	bm.set_shader_parameter("night", 1.0 if night else 0.0)
	bmi.material_override = bm
	root.add_child(bmi)
	cam = Camera3D.new()
	cam.fov = 32.0
	root.add_child(cam)
	cam.current = true
	_update(0.0)
	await _frames(3)
	var views := {
		"survivors": [Vector3(-1.5, 0.8, 1.2), 11.0, 20.0, 24.0],
		"work": [Vector3(-1.5, 0.7, -2.6), 8.0, 10.0, 30.0],
		"falls": [Vector3(19.2, 0.6, 0.0), 15.0, 0.0, 18.0],
		"field": [Vector3(19.5, 0.0, 9.5), 17.0, 20.0, 50.0],
	}
	for v in views:
		t = 0.0
		var a: Array = views[v]
		_look(a[0], a[1], a[2], a[3])
		var n := nframes if v != "field" else 1
		for f in n:
			_update(0.1 if v == "falls" else 0.05)
			await _frames(1)
			var img := root.get_viewport().get_texture().get_image()
			img.save_png("%s_%s_%02d.png" % [out, v, f])
	print("SHOWCASE DONE")
	smi.queue_free()
	bmi.queue_free()
	w.free()
	quit(0)
