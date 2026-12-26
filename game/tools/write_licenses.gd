extends SceneTree
## Writes the licence texts that must ship with the game (Godot and its parts, the fonts) to one file.
##   godot --headless --path game --script res://tools/write_licenses.gd -- <absolute output path>


func _init() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 1:
		push_error("usage: -- <output path>")
		quit(1)
		return
	var out := PackedStringArray(["Dead Perimeter uses the software and fonts below.", "", "== Godot Engine", "", Engine.get_license_text()])
	for part in Engine.get_copyright_info():
		out.append("== " + part["name"])
		for piece in part["parts"]:
			for line in piece["copyright"]:
				out.append("Copyright (c) " + line)
			out.append("License: " + piece["license"])
		out.append("")
	var texts := Engine.get_license_info()
	for id in texts:
		out.append_array(["== Licence text: " + id, "", texts[id], ""])
	for file in ["barlow", "barlow-condensed", "big-shoulders-stencil"]:
		out.append_array(["== Font: " + file, "", FileAccess.get_file_as_string("res://fonts/OFL-%s.txt" % file), ""])
	var f := FileAccess.open(args[0], FileAccess.WRITE)
	if f == null:
		push_error("cannot write " + args[0])
		quit(1)
		return
	f.store_string("\n".join(out))
	f.close()
	quit()
