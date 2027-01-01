# Walker animation showcase: a few walkers on a plain ground in front of a wall, driven like the game
# drives them (gait phase by distance / stride, attack, jog, idle), with the clip texture or the old
# procedural motion, filmed from three close cameras as frame sequences.
# Run (Forward+, needs a GPU or lavapipe):
#   godot --path game --rendering-method forward_plus --fixed-fps 20 --resolution 1280x720 \
#     --script res://dev/walker_showcase.gd -- <out_prefix> [clips|proc] [frames]
# Writes <out_prefix>_<view>_NN.png (view: group, jog, attack).
extends SceneTree

const WALK_SPEED := 1.09 # m/s, the core's shamble (2.4 rad/s at 2.2 rad per metre)
const JOG_SPEED := 2.4
const WALK_STRIDE := 1.15 # tools/blender/walker_anim.py
const JOG_STRIDE := 1.9

var w: Node
var mm: MultiMesh
var cam: Camera3D
var clips := true
var t := 0.0
# per walker: start position, heading dir, speed, jog, attack, idle, seed, colour
var walkers := []


func _initialize() -> void:
	_run()


func _frames(n: int) -> void:
	for i in n:
		await process_frame


func _walker(pos: Vector3, dir: Vector3, speed: float, jog: float, attack: float, idle: float, seed: float, col: Color) -> void:
	walkers.append({"p0": pos, "dir": dir.normalized(), "speed": speed, "jog": jog, "attack": attack, "idle": idle, "seed": seed, "col": col, "span": 9.0})


func _update(dt: float) -> void:
	t += dt
	for i in walkers.size():
		var k: Dictionary = walkers[i]
		var dist: float = k["speed"] * t
		var d: Vector3 = k["dir"]
		var along := fmod(dist, k["span"]) if k["speed"] > 0.0 else 0.0
		var p: Vector3 = k["p0"] + d * along
		var yaw := atan2(-d.x, -d.z) # the mesh faces -Z
		mm.set_instance_transform(i, Transform3D(Basis(Vector3.UP, yaw), p))
		mm.set_instance_color(i, k["col"])
		var x: float
		var wv: float = k["jog"]
		if clips:
			var stride: float = lerpf(WALK_STRIDE, JOG_STRIDE, k["jog"])
			x = fmod(dist / stride, 4.0) * TAU
			if k["idle"] > 0.0:
				wv = -k["idle"]
		else:
			x = dist * 2.2 + k["seed"] * 6.28
		mm.set_instance_custom_data(i, Color(x, k["attack"], k["seed"], wv))


func _look(focus: Vector3, dist: float, yaw_deg: float, pitch_deg: float) -> void:
	var p := deg_to_rad(pitch_deg)
	var y := deg_to_rad(yaw_deg)
	cam.global_position = focus + Vector3(sin(y) * cos(p), sin(p), cos(y) * cos(p)) * dist
	cam.look_at(focus, Vector3.UP)


func _run() -> void:
	var args := OS.get_cmdline_user_args()
	var out: String = args[0] if args.size() > 0 else "/tmp/showcase"
	clips = (args[1] if args.size() > 1 else "clips") == "clips"
	var nframes: int = int(args[2]) if args.size() > 2 else 16
	w = ClassDB.instantiate("DPWorld")
	# DPWorld registers this in _ready; this one never enters the tree.
	RenderingServer.global_shader_parameter_add("dp_thermal", RenderingServer.GLOBAL_VAR_TYPE_FLOAT, 0.0)
	var env := WorldEnvironment.new()
	var e := Environment.new()
	e.background_mode = Environment.BG_COLOR
	e.background_color = Color(0.55, 0.6, 0.64)
	e.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	e.ambient_light_color = Color(0.62, 0.66, 0.72)
	e.ambient_light_energy = 0.55
	e.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	env.environment = e
	root.add_child(env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-50, 35, 0)
	sun.light_energy = 1.3
	sun.shadow_enabled = true
	root.add_child(sun)
	var ground := MeshInstance3D.new()
	var pm := PlaneMesh.new()
	pm.size = Vector2(60, 60)
	var gm := StandardMaterial3D.new()
	gm.albedo_color = Color(0.3, 0.27, 0.2)
	gm.roughness = 1.0
	pm.material = gm
	ground.mesh = pm
	root.add_child(ground)
	var wall := MeshInstance3D.new()
	var bm := BoxMesh.new()
	bm.size = Vector3(8, 2.6, 0.5)
	var wm := StandardMaterial3D.new()
	wm.albedo_color = Color(0.42, 0.4, 0.37)
	bm.material = wm
	wall.mesh = bm
	wall.position = Vector3(6, 1.3, -6.25)
	root.add_child(wall)
	mm = MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.use_colors = true
	mm.use_custom_data = true
	var cols := [Color(0.05, 0.05, 0.06, 0.2), Color(0.09, 0.03, 0.025, 0.03), Color(0.06, 0.07, 0.05, 0.53), Color(0.12, 0.11, 0.09, 0.09),
		Color(0.03, 0.04, 0.06, 0.34), Color(0.1, 0.06, 0.04, 0.4), Color(0.07, 0.07, 0.07, 0.15), Color(0.05, 0.06, 0.08, 0.6)]
	# A group shambling towards +X, spread out; seeds picked for a mix of both walk variants, mirrored and not.
	var seeds := [0.11, 0.37, 0.52, 0.71, 0.86, 0.23]
	for i in seeds.size():
		var off := Vector3(-1.5 * (i % 3) - 0.6 * (i / 3), 0, 1.2 * (i / 3) + 0.35 * (i % 3))
		_walker(Vector3(-4.0, 0, 0.5) + off, Vector3(1, 0, 0.05 * (i % 2)), WALK_SPEED, 0.0, 0.0, 0.0, seeds[i], cols[i])
	# A jogger on a parallel line, and one walker standing idle by the wall.
	_walker(Vector3(-6.0, 0, 6.0), Vector3(1, 0, 0), JOG_SPEED, 1.0, 0.0, 0.0, 0.44, cols[6])
	walkers[-1]["span"] = 14.0
	_walker(Vector3(1.0, 0, -4.6), Vector3(0.3, 0, -1), 0.0, 0.0, 0.0, 1.0, 0.63, cols[7])
	# Three attacking the wall.
	for i in 3:
		_walker(Vector3(4.6 + 1.0 * i, 0, -5.3), Vector3(0, 0, -1), 0.0, 0.0, 1.0, 0.0, [0.29, 0.58, 0.91][i], cols[(i + 2) % 8])
	mm.instance_count = walkers.size()
	mm.mesh = w.debug_walker_mesh(0)
	var mi := MultiMeshInstance3D.new()
	mi.multimesh = mm
	mi.material_override = w.debug_walker_material(clips, false)
	root.add_child(mi)
	cam = Camera3D.new()
	cam.fov = 30.0
	root.add_child(cam)
	cam.current = true
	_update(0.0)
	await _frames(3)
	var views := {
		"group": [Vector3(-5.2, 0.8, 1.3), 7.5, 35.0, 16.0],
		"jog": [Vector3(0.0, 0.9, 6.0), 6.5, 20.0, 12.0],
		"attack": [Vector3(5.4, 1.0, -5.4), 5.0, 55.0, 16.0],
	}
	for v in views:
		t = 0.0
		var a: Array = views[v]
		_look(a[0], a[1], a[2], a[3])
		for f in nframes:
			_update(0.05)
			if v == "group":
				_look(a[0] + Vector3(WALK_SPEED * t, 0, 0), a[1], a[2], a[3])
			elif v == "jog":
				# Follow the jogger.
				var k: Dictionary = walkers[6]
				var px: float = k["p0"].x + fmod(k["speed"] * t, k["span"])
				_look(Vector3(px, 0.9, 6.0), a[1], a[2], a[3])
			await _frames(1)
			var img := root.get_viewport().get_texture().get_image()
			img.save_png("%s_%s_%02d.png" % [out, v, f])
	print("SHOWCASE DONE")
	mi.queue_free()
	w.free()
	quit(0)
