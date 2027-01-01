# Dumps the runtime walker mesh (lod 0 and lod 1) as JSON for tools/blender/walker_anim.py, which
# skins it in Blender to preview the animation clips. The bone animation texture itself does not
# depend on the vertex order (see docs/ARCHITECTURE.md "Walker animation (VAT)").
# Run: godot --headless --path game --script res://dev/dump_walker_mesh.gd -- <out_dir>
extends SceneTree


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var out: String = args[0] if args.size() > 0 else "res://../tools/blender"
	var w: Node = ClassDB.instantiate("DPWorld")
	for lod in [0, 1]:
		var m: ArrayMesh = w.debug_walker_mesh(lod)
		var a: Array = m.surface_get_arrays(0)
		var d := {
			"lod": lod,
			"vertex": _flat3(a[Mesh.ARRAY_VERTEX]),
			"normal": _flat3(a[Mesh.ARRAY_NORMAL]),
			"uv": _flat2(a[Mesh.ARRAY_TEX_UV]),
			"uv2": _flat2(a[Mesh.ARRAY_TEX_UV2]),
			"index": Array(a[Mesh.ARRAY_INDEX]),
		}
		var path := "%s/walker_mesh_lod%d.json" % [out, lod]
		var f := FileAccess.open(path, FileAccess.WRITE)
		f.store_string(JSON.stringify(d))
		f.close()
		print("wrote %s: %d vertices, %d triangles" % [path, a[Mesh.ARRAY_VERTEX].size(), a[Mesh.ARRAY_INDEX].size() / 3])
	w.free()
	quit(0)


func _flat3(v: PackedVector3Array) -> Array:
	var r := []
	for p in v:
		r.append_array([snappedf(p.x, 0.00001), snappedf(p.y, 0.00001), snappedf(p.z, 0.00001)])
	return r


func _flat2(v: PackedVector2Array) -> Array:
	var r := []
	for p in v:
		r.append_array([snappedf(p.x, 0.00001), snappedf(p.y, 0.00001)])
	return r
