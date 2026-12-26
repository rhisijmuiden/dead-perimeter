# Headless smoke test for the DPWorld GDExtension.
# Run: godot --headless --path game --script res://dev/smoke_test.gd
# Part 1 (step 3a economy, own game): builds tents, a field + farmhouse, a hand pump, a water pump,
# a warehouse, a windmill + battery (+ generator) and an MG tower, runs a day and a night and checks
# that food/water move, survivors staff jobs, wind/battery/switchboard behave and the MG tower only
# fires while manned.
# Part 1b (step 3b, own game): research tent, research queue with prerequisites, points, wall tiers,
# locked kinds and an upgrade in place worked by the repair crew.
# Part 1c (step 3c, own game): HQ bunker upgrade (research via the dev helper, construction to
# completion), a supply delivery (debug_supply_now), barracks and a whole-wall upgrade.
# Part 6 (step 3f, own game): research, a path, a garage with road access, a debug vehicle with a
# move and a return order, vehicle requisition entries and the 3f state keys.
# Part 2: builds a small walled base via the public API, skips to night, simulates it and
# exits non-zero if the night did not behave (no horde, no kills, no noise, no wall damage).
# Balance (docs/ARCHITECTURE.md "Contract changes"): the south-west of the ring is not covered by
# the two MG nests, so the night horde may breach it and even take the command post. Game over is
# only allowed with GAME_OVER_COMMAND_POST_LOST; losing the generator alone must not end the game.
extends SceneTree

var _signals := {}
var _destroyed: Array[String] = []
var _errors: Array[String] = []


var _started := false


func _process(_delta: float) -> bool:
	# Run on the first frame, when the world is inside the tree.
	if not _started:
		_started = true
		_run()
	return false


func _run() -> void:
	if not ClassDB.class_exists("DPWorld"):
		push_error("DPWorld class not registered: extension did not load")
		quit(2)
		return
	# A fresh world (not in the tree, no game yet) accepts a graphics preset without crashing.
	var fresh: Node3D = ClassDB.instantiate("DPWorld")
	fresh.set_graphics_quality(1)
	_check(fresh.get_graphics_quality() == 1, "graphics quality before new_game")
	fresh.free()
	var w: Node3D = ClassDB.instantiate("DPWorld")
	w.name = "World"
	root.add_child(w)
	w.connect("day_started", func(_day): _count("day_started"))
	w.connect("night_started", func(_night, _size): _count("night_started"))
	w.connect("wall_breached", func(_cell): _count("wall_breached"))
	w.connect("structure_destroyed", func(kind, _cell):
		_count("structure_destroyed")
		_destroyed.append(str(kind)))
	w.connect("out_of_ammo", func(): _count("out_of_ammo"))
	w.connect("out_of_fuel", func(): _count("out_of_fuel"))
	w.connect("game_over", func(reason): _count("game_over:" + str(reason)))

	print("Dead Perimeter ", w.get_version())
	_build_info(w)
	_updater()
	_economy(w)
	_research(w)
	_hq(w)
	_defence(w)
	_detection(w)
	_air_support(w)
	_artillery(w)
	_helipad(w)
	_gunship(w)
	_clearing(w)
	_trenches(w)
	_vehicles(w)
	_petrol(w)
	_outpost(w)
	_plant(w)
	_creative(w)
	await _research_panel(w)
	_settings_file()
	_settings_audio()
	_signals.clear()
	_destroyed.clear()
	w.new_game(1234)
	var size: Vector2i = w.get_map_size()
	_check(size == Vector2i(384, 384), "map size %s" % size)
	# Graphics presets: every level applies (grass rebuilt per density), back to the default.
	if w.has_method("set_graphics_quality"):
		var grass := {}
		for q in [0, 3, 2]:
			w.set_graphics_quality(q)
			grass[q] = w.debug_render_stats()["grass_instances"]
		_check(w.get_graphics_quality() == 2, "graphics quality back to High")
		_check(grass[0] < grass[2] and grass[2] < grass[3], "grass density follows the preset %s" % grass)
		_check(w.debug_render_stats()["tree_instances"] > 0, "trees built")

	# Find the command post near the centre.
	var cp := Vector2i(-1, -1)
	var mid := size / 2
	for y in range(mid.y - 32, mid.y + 32):
		for x in range(mid.x - 32, mid.x + 32):
			if cp.x < 0 and w.get_cell_info(Vector2i(x, y))["structure"] == "command_post":
				cp = Vector2i(x, y)
	_check(cp.x >= 0, "command post found")
	print("command post at ", cp, " world ", w.cell_to_world(cp))

	# Wall ring (14x14), a gate, generator, a pole and three MG nests.
	var x0 := cp.x - 6
	var x1 := cp.x + 7
	var y0 := cp.y - 6
	var y1 := cp.y + 7
	var preview: Dictionary = w.preview_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	_check(preview["valid"] and preview["cost"] == 70, "wall preview %s" % preview)
	var built := 0
	built += w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0))
	built += w.build_wall_line(Vector2i(x1, y0), Vector2i(x1, y1))
	built += w.build_wall_line(Vector2i(x1, y1), Vector2i(x0, y1))
	built += w.build_wall_line(Vector2i(x0, y1), Vector2i(x0, y0))
	_check(built == 52, "built %d wall cells" % built)
	_check(w.place("gate", Vector2i(cp.x, y0), 0), "place gate")
	_check(w.place("generator", Vector2i(cp.x - 2, cp.y + 3), 0), "place generator")
	_check(w.place("pole", Vector2i(cp.x + 2, cp.y - 1), 0), "place pole")
	# Two nests (120 deg arcs, north and south-east); the south-west is left open on purpose
	# so the walls get hit.
	_check(w.place("mg_nest", Vector2i(cp.x, cp.y - 4), 0), "place mg N")
	_check(w.place("mg_nest", Vector2i(cp.x + 4, cp.y + 4), 3), "place mg SE")
	var nope: Dictionary = w.can_place("mg_nest", cp, 0)
	_check(nope["reason"] == "ERR_OCCUPIED", "can_place reason %s" % nope)
	nope = w.can_place("gate", Vector2i(cp.x + 3, cp.y + 3), 0)
	_check(nope["reason"] == "ERR_GATE_NEEDS_WALL", "can_place reason %s" % nope)
	_check(w.get_mg_arc(Vector2i(cp.x, cp.y - 4)).has("yaw_center"), "mg arc")
	var links: Array = w.get_power_links()
	print("power links: ", links.size())
	_check(links.size() >= 3, "power links")
	_check(w.get_command_post_cell() == cp, "get_command_post_cell %s" % w.get_command_post_cell())
	var gate_info: Dictionary = w.get_cell_info(Vector2i(cp.x, y0))
	_check(gate_info.has("open") and gate_info["open"] == false, "new gate starts closed %s" % gate_info)
	_check(w.toggle_gate(Vector2i(cp.x, y0)) and w.get_cell_info(Vector2i(cp.x, y0))["open"], "gate opens")
	w.toggle_gate(Vector2i(cp.x, y0))

	w.debug_advance(5.0)
	var day_state: Dictionary = w.get_state()
	print("day:   ", _fmt(day_state))

	w.skip_to_night()
	var max_noise := 0.0
	var wall_damage := false
	for i in range(240):  # one in-game night is 240 s
		w.debug_advance(1.0)
		var s: Dictionary = w.get_state()
		max_noise = maxf(max_noise, s["noise"])
		if i % 30 == 0:
			print("t=%3ds " % i, _fmt(s))
		if s["game_over"] or not s["is_night"]:
			break
	var night1: Dictionary = w.get_state()
	print("night 1 done: ", _fmt(night1))
	_check(night1["power_produced"] == 20.0 or night1["game_over"] or _destroyed.has("generator"),
		"power_produced reports generator capacity (got %s)" % night1["power_produced"])

	# Night 2 without guns (if the base survived night 1): the dead must reach and damage the walls.
	if not night1["game_over"]:
		_check(w.demolish(Vector2i(cp.x, cp.y - 4)), "demolish mg N")
		_check(w.demolish(Vector2i(cp.x + 4, cp.y + 4)), "demolish mg SE")
		w.skip_to_night()
		for i in range(240):
			w.debug_advance(1.0)
			var s: Dictionary = w.get_state()
			if i % 30 == 0:
				print("n2 t=%3ds " % i, _fmt(s))
			if s["game_over"] or not s["is_night"] or s["walls_breached"] > 0:
				break
	else:
		print("base fell on night 1 (expected with the open south-west); skipping night 2")
	for y in range(y0, y1 + 1):
		for x in range(x0, x1 + 1):
			var info: Dictionary = w.get_cell_info(Vector2i(x, y))
			if info["structure"] == "wall" and info["hp"] < info["max_hp"]:
				wall_damage = true
	var st: Dictionary = w.get_state()
	print("final: ", _fmt(st))
	print("signals: ", _signals)

	_check(_signals.has("night_started"), "night_started emitted")
	_check(st.has("repairing"), "get_state() has repairing")
	_check(w.has_method("set_auto_repair"), "set_auto_repair bound")
	_check(night1["zombies_killed"] > 0, "MGs killed zombies")
	_check(night1["ammo"] < 3000, "ammo was used")
	_check(max_noise > 20.0, "noise rose (max %.1f)" % max_noise)
	_check(wall_damage or st["walls_breached"] > 0 or _signals.has("wall_breached"), "walls took damage")
	# Game over only through the command post; a lost generator is just a structure_destroyed.
	_check(not _signals.has("game_over:GAME_OVER_OVERRUN"), "no GAME_OVER_OVERRUN any more")
	if st["game_over"]:
		_check(_signals.has("game_over:GAME_OVER_COMMAND_POST_LOST"), "game over reason is the command post")
		_check(_destroyed.has("command_post"), "command post destroyed before game over")
	print("destroyed: ", _destroyed)
	# Smoke in the simulation: the debug getter; the lost generator / post leave wreck smoke.
	_check(w.has_method("get_smoke_clouds"), "get_smoke_clouds bound")
	var clouds: Array = w.get_smoke_clouds()
	print("sim smoke clouds: ", clouds.size())
	if _destroyed.has("generator") or _destroyed.has("command_post"):
		_check(clouds.size() > 0, "a destroyed generator / post leaves smoke in the sim")

	if _errors.is_empty():
		print("SMOKE TEST OK")
		quit(0)
	else:
		for e in _errors:
			printerr("FAIL: ", e)
		quit(1)


# ---------------------------------------------------------------- part 1: economy

const STATE_KEYS_3A := ["survivors", "survivors_max_housing", "idle", "food", "food_cap", "water", "water_cap",
	"materials_cap", "ammo_cap", "fuel_cap", "food_rate", "water_rate", "morale", "morale_reasons", "job_priority",
	"battery", "battery_capacity", "wind", "wind_dir", "generators_running"]


func _economy(w: Node3D) -> void:
	var econ_signals := {}
	w.connect("survivor_arrived", func(n): econ_signals["arrived"] = econ_signals.get("arrived", 0) + 1; print("  arrived: ", n))
	w.connect("survivor_left", func(n, r): econ_signals["left"] = econ_signals.get("left", 0) + 1; print("  left: ", n, " ", r))
	w.connect("survivor_died", func(n, c): econ_signals["died"] = econ_signals.get("died", 0) + 1; print("  died: ", n, " ", c))
	w.connect("shortage", func(r): econ_signals["shortage"] = econ_signals.get("shortage", 0) + 1; print("  shortage: ", r))
	w.new_game(4242)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3A:
		_check(st.has(k), "get_state() has %s" % k)
	_check(st["survivors"] == 6, "6 start survivors (%s)" % st["survivors"])
	_check(w.get_footprint("warehouse", 2) == Vector2i(2, 3), "warehouse footprint rotates")
	var survivors: Array = w.get_survivors()
	_check(survivors.size() == 6 and str(survivors[0]["name"]) != "", "get_survivors %s" % [survivors.slice(0, 2)])
	# Step 3b: water pumps and batteries are researched first (dev helper unlocks them here).
	var locked: Dictionary = w.can_place("battery", cp + Vector2i(6, 6), 0)
	_check(locked["reason"] == "ERR_NOT_RESEARCHED" and locked.get("requires", "") == "battery_banks", "battery locked %s" % locked)
	w.debug_complete_research("groundwater_pumps")
	w.debug_complete_research("battery_banks")
	# Step 3c: fields and farmhouses are locked behind self_sufficiency.
	_check(w.can_place("field", cp + Vector2i(8, 8), 0).get("requires", "") == "self_sufficiency", "field locked")
	w.debug_complete_research("self_sufficiency")

	# Power strip: windmill, battery, water pump, generator, MG tower side by side (one grid).
	var strip := Vector2i(-1, -1)
	var row := _find_strip(w, cp, 5)
	_check(row.x >= 0, "free strip for the power row")
	_check(w.place("windmill", row, 0), "place windmill")
	_check(w.place("battery", row + Vector2i(1, 0), 0), "place battery")
	_check(w.place("water_pump", row + Vector2i(2, 0), 0), "place water pump")
	_check(w.place("generator", row + Vector2i(3, 0), 0), "place generator")
	_check(w.place("mg_nest", row + Vector2i(4, 0), 4), "place mg tower")
	var mg := row + Vector2i(4, 0)
	var field := _find_free(w, "field", 0, cp, 4)
	_check(field.x >= 0 and w.place("field", field, 0), "place field at %s" % field)
	var fh := _find_near(w, "farmhouse", field, 3)
	_check(fh.x >= 0 and w.place("farmhouse", fh, 0), "place farmhouse next to the field at %s" % fh)
	_check(w.place("hand_pump", _find_free(w, "hand_pump", 0, cp, 4), 0), "place hand pump")
	for i in 2:
		_check(w.place("tent", _find_free(w, "tent", 0, cp, 4), 0), "place tent %d" % i)
	strip = _find_free(w, "warehouse", 0, cp, 5)
	_check(strip.x >= 0 and w.place("warehouse", strip, 0), "place warehouse")
	var wh_info: Dictionary = w.get_cell_info(strip + Vector2i(2, 1))
	_check(wh_info["structure"] == "warehouse", "warehouse covers its whole footprint %s" % wh_info)
	_check(w.can_place("tent", strip + Vector2i(1, 0), 0)["reason"] == "ERR_FOOTPRINT_BLOCKED", "footprint blocked reason")

	st = w.get_state()
	print("economy built: materials=%d survivors=%d housing=%d idle=%d prio=%s" % [st["materials"], st["survivors"],
		st["survivors_max_housing"], st["idle"], st["job_priority"]])
	_check(st["survivors_max_housing"] == 8 + 8, "housing: command post 8 + 2 tents (%s)" % st["survivors_max_housing"])
	_check(st["food_cap"] == 300.0 and st["materials_cap"] == 1900, "warehouse raises caps")
	# Balance pass 1: steady materials income, a supply depot adds to it.
	_check(float(st.get("materials_per_min", 0.0)) == 60.0, "supply line 60/min (%s)" % st.get("materials_per_min"))
	var depot := _find_free(w, "supply_depot", 0, cp, 6)
	_check(depot.x >= 0 and w.place("supply_depot", depot, 0), "place supply depot")
	_check(float(w.get_state()["materials_per_min"]) == 80.0, "depot adds 20/min")
	# Balance pass 6: fuel along the supply line too, the depot adds 2 L/min.
	_check(float(st.get("fuel_per_min", 0.0)) == 3.0 and float(st.get("supply_fuel_today", 0.0)) == 60.0,
			"fuel line 3 L/min, drop 60 L (%s, %s)" % [st.get("fuel_per_min"), st.get("supply_fuel_today")])
	_check(float(w.get_state()["fuel_per_min"]) == 5.0, "depot adds 2 L/min fuel")
	_check(float(w.get_cell_info(depot).get("fuel_per_min", 0.0)) == 2.0, "depot cell info fuel_per_min")
	# defence 1 > water 2 > food 3 > repair 0: everyone has a job.
	_check(w.get_cell_info(mg)["jobs_filled"] == 1, "MG tower manned")
	_check(w.get_cell_info(field)["jobs_filled"] == 1, "field staffed")
	_check(w.get_cell_info(fh)["jobs_filled"] == 2, "farmhouse staffed")
	_check(w.get_cell_info(row + Vector2i(2, 0))["jobs"] == 1, "water pump has a job slot")
	_check(st["idle"] == 0, "nobody idle (%d)" % st["idle"])

	# A few in-game hours of day: food and water go up, the windmill turns.
	var f0: float = st["food"]
	var w0: float = st["water"]
	for i in 6:
		w.debug_advance(30.0)
	st = w.get_state()
	var mill: Dictionary = w.get_cell_info(row)
	var bat: Dictionary = w.get_cell_info(row + Vector2i(1, 0))
	print("day:   %s" % _fmt_econ(st))
	print("       windmill %.2f kW, battery %.1f/%.0f kWh, field %.2f food/h, pump %.2f water/h" % [mill["production"],
		bat["stored"], bat["capacity"], w.get_cell_info(field)["production"], w.get_cell_info(row + Vector2i(2, 0))["production"]])
	_check(st["food"] > f0, "food went up by day (%.2f -> %.2f)" % [f0, st["food"]])
	_check(st["water"] > w0, "water went up by day (%.2f -> %.2f)" % [w0, st["water"]])
	_check(st["food_rate"] > 0.0, "food rate positive by day")
	_check(w.get_cell_info(field)["production"] > 2.0, "field boosted by the farmhouse")
	_check(absf(mill["production"] - 8.0 * pow(st["wind"], 1.5)) < 0.05, "windmill output = 8 kW x wind^1.5")
	_check(st["battery_capacity"] == 40.0 and st["battery"] >= 0.0 and st["battery"] <= 40.0, "battery in range")
	_check(st["generators_running"] == 0 or st["power_demand"] > mill["production"], "generator idle while wind covers the demand")
	# power_sources: the windmill entry reports what the wind generates, not what is drawn.
	var wind_src: Dictionary = st["power_sources"][0]
	_check(wind_src["kind"] == "windmill" and absf(wind_src["kw"] - mill["production"]) < 0.05,
		"power_sources windmill kw = generated (%s vs %s)" % [wind_src["kw"], mill["production"]])
	# get_cell_info: production/stored only where they mean something.
	var mg_info: Dictionary = w.get_cell_info(mg)
	_check(not mg_info.has("production") and not mg_info.has("stored"), "MG tower has no production/stored %s" % mg_info)
	var wh_now: Dictionary = w.get_cell_info(strip)
	_check(wh_now.has("stored") and not wh_now.has("production"), "warehouse has stored, no production")
	_check(bat.has("stored") and not bat.has("production"), "battery has stored, no production")
	_check(mill.has("production") and not mill.has("stored"), "windmill has production, no stored")

	# MG tower only fires when manned: defence last -> nobody left for the tower.
	w.set_job_priority(PackedStringArray(["water", "food", "repair", "defence"]))
	_check(w.get_cell_info(mg)["jobs_filled"] == 0, "MG tower unmanned with defence last")
	var spawned: int = w.debug_spawn_zombies(25, 22.0, 34.0)
	w.debug_set_supply_line(false) # balance pass 4: no steady ammo while counting rounds
	var ammo0: int = w.get_state()["ammo"]
	var killed0: int = w.get_state()["zombies_killed"]
	w.debug_advance(12.0)
	_check(w.get_state()["ammo"] == ammo0, "unmanned MG did not fire")
	w.debug_set_supply_line(true)
	_check(w.get_state()["zombies_killed"] == killed0, "unmanned MG killed nobody")
	w.set_job_priority(PackedStringArray(["defence", "water", "food", "repair"]))
	_check(w.get_cell_info(mg)["jobs_filled"] == 1, "MG tower manned again")
	for i in 30:
		w.debug_advance(1.0)
		if w.get_state()["ammo"] < ammo0:
			break
	st = w.get_state()
	print("mg test: spawned %d, ammo %d -> %d, killed %d -> %d" % [spawned, ammo0, st["ammo"], killed0, st["zombies_killed"]])
	_check(st["ammo"] < ammo0, "manned MG fired")

	# Night: switchboard. Threshold 100 % = batteries always "low": the generator starts when wind is short,
	# unless quiet nights is on.
	w.set_power_rule("gen_threshold", 1.0)
	w.set_power_rule("quiet_nights", true)
	w.skip_to_night()
	w.debug_advance(3.0)
	st = w.get_state()
	_check(st["is_night"], "night")
	_check(st["quiet_nights"] == true and st["gen_threshold"] == 1.0, "power rules in state")
	_check(st["generators_running"] == 0, "quiet nights: no generator at night")
	_check(w.get_cell_info(field)["production"] == 0.0, "fields do not grow at night")
	w.set_power_rule("quiet_nights", false)
	w.debug_advance(2.0)
	st = w.get_state()
	mill = w.get_cell_info(row)
	print("night: %s" % _fmt_econ(st))
	if st["power_demand"] > mill["production"] + 0.01:
		_check(st["generators_running"] == 1, "generator runs when wind is short and batteries are below threshold")
	w.set_power_rule("gen_threshold", 0.1)
	for i in 240:
		w.debug_advance(1.0)
		st = w.get_state()
		if st["game_over"] or not st["is_night"]:
			break
	print("dawn:  %s" % _fmt_econ(st))
	print("economy signals: ", econ_signals, " survivors: ", w.get_survivors().map(func(s): return "%s (%s)" % [s["name"], s["job_kind"]]))
	if not st["game_over"]:
		_check(st["survivors"] >= 1, "survivors still there")
		_check(st["morale"] > 0.0 and st["morale"] <= 100.0, "morale in range")
	print("economy destroyed: ", _destroyed)
	# Deaths only come from destroyed structures (core rule).
	_check(not econ_signals.has("died") or not _destroyed.is_empty(), "a death needs a destroyed structure")


# ---------------------------------------------------------------- part 1b: research + wall tiers

const STATE_KEYS_3B := ["rp", "cp", "research", "research_queue", "research_waiting_rp", "researchers",
	"best_wall_tier", "upgrading"]


func _research(w: Node3D) -> void:
	var rs := {}
	w.connect("research_started", func(id): rs["started:" + id] = true)
	w.connect("research_completed", func(id): rs["completed:" + id] = true)
	w.connect("points_earned", func(rp, cp, key): rs[key] = rp)
	w.new_game(777)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3B:
		_check(st.has(k), "get_state() has %s" % k)
	_check(st["rp"] == 20.0 and st["cp"] == 20.0 and st["best_wall_tier"] == 1, "3b start state %s" % st)
	_check(st["job_priority"] == PackedStringArray(["defence", "water", "food", "research", "repair"]), "default priority %s" % st["job_priority"])
	var tree: Array = w.get_research_tree()
	# 55 nodes (+ drone_thermal): step 3f + heli_payload + 8 building-level nodes (large_windmills .. prefab_huts), + mortar_pit
	# and howitzer (artillery, defence), + attack_helicopters, airfield and gunship (air wing, intel), + jet_strikes and fuel_air_bomb (jet strikes, intel), + mlrs and laser_designation (defence), + illumination_rounds and long_burn_illumination (defence), + fuel_runs, grid_repair and coal_power (economy).
	_check(tree.size() == 55 and tree[0]["id"] == "wall_t2" and tree[1]["requires"] == PackedStringArray(["wall_t2"]), "research tree %s" % [tree.slice(0, 2)])
	_check(tree[38]["id"] == "mortar_pit" and tree[38]["branch"] == "defence" and tree[38]["requires"] == PackedStringArray(["mg_drill"])
			and tree[39]["id"] == "howitzer" and tree[39]["requires"] == PackedStringArray(["mortar_pit"]), "artillery nodes %s" % [tree.slice(38)])
	_check(tree[40]["id"] == "attack_helicopters" and tree[40]["branch"] == "intel" and tree[40]["requires"] == PackedStringArray(["heli_payload"])
			and "helipad" in tree[40]["unlocks"], "air wing node %s" % [tree.slice(40)])
	_check(tree[41]["id"] == "airfield" and tree[41]["branch"] == "intel" and tree[41]["requires"] == PackedStringArray(["attack_helicopters"])
			and "airstrip" in tree[41]["unlocks"] and tree[42]["id"] == "gunship" and tree[42]["branch"] == "intel"
			and tree[42]["requires"] == PackedStringArray(["airfield"]) and "gunship" in tree[42]["unlocks"], "gunship nodes %s" % [tree.slice(41)])
	_check(tree[43]["id"] == "jet_strikes" and tree[43]["branch"] == "intel" and tree[43]["requires"] == PackedStringArray(["heli_payload"])
			and tree[44]["id"] == "fuel_air_bomb" and tree[44]["requires"] == PackedStringArray(["jet_strikes"]), "jet strike nodes %s" % [tree.slice(43)])
	_check(tree[45]["id"] == "mlrs" and tree[45]["requires"] == PackedStringArray(["howitzer", "heavy_armour"])
			and tree[46]["id"] == "laser_designation" and tree[46]["requires"] == PackedStringArray(["mlrs", "sniper_training"]), "mlrs nodes %s" % [tree.slice(45)])
	_check(w.get_wall_tiers().size() == 7, "wall tiers")
	var t2: Dictionary = w.preview_wall_line(cp + Vector2i(-6, 8), cp + Vector2i(6, 8), 2)
	_check(not t2["valid"] and t2["reason"] == "ERR_NOT_RESEARCHED", "tier 2 locked %s" % t2)
	var tent := _find_free(w, "research_tent", 0, cp, 4)
	_check(tent.x >= 0 and w.place("research_tent", tent, 0), "place research tent at %s" % tent)
	_check(w.queue_research("wall_t3"), "queue wall_t3")
	_check(w.get_state()["research_queue"] == PackedStringArray(["wall_t2", "wall_t3"]), "prerequisite queued first %s" % w.get_state()["research_queue"])
	_check(not w.queue_research("x".repeat(40)) and not w.queue_research("bogus"), "bad ids rejected")
	_check(w.get_state()["researchers"] == 3, "3 researchers (%s)" % w.get_state()["researchers"])
	for i in 120:
		w.debug_advance(1.0)
		if rs.has("completed:wall_t2"):
			break
	st = w.get_state()
	print("research: rp %.1f queue %s active %s" % [st["rp"], st["research_queue"], st["research"]])
	_check(rs.has("started:wall_t2") and rs.has("completed:wall_t2"), "wall_t2 researched %s" % rs)
	_check(st["best_wall_tier"] >= 2, "best wall tier 2")
	# Build a tier-1 line, upgrade it in place to tier 2 with the crew.
	var a := cp + Vector2i(-5, 9)
	var b := cp + Vector2i(5, 9)
	var built: int = w.build_wall_line(a, b, 1)
	_check(built > 0, "tier-1 wall built (%d)" % built)
	_check(w.get_cell_info(a)["tier"] == 1, "wall cell reports tier %s" % w.get_cell_info(a))
	var up: Dictionary = w.preview_upgrade(a, b, 2)
	_check(up["valid"] and up["cost"] == built * 3 and up["tier"] == 2, "upgrade preview %s" % up)
	var m0: int = w.get_state()["materials"]
	_check(w.upgrade_walls(a, b, 2) == built, "upgrade ordered")
	_check(w.get_state()["materials"] == m0 - built * 3 and w.get_state()["upgrading"] == built, "upgrade paid at order")
	_check(w.get_cell_info(a)["upgrading"], "cell shows upgrading")
	for i in 240:
		w.debug_advance(1.0)
		if w.get_state()["upgrading"] == 0:
			break
	var info: Dictionary = w.get_cell_info(a)
	_check(info["tier"] == 2 and info["max_hp"] == 180.0, "wall upgraded to tier 2 %s" % info)
	print("upgrade done: %s" % info)
	# Debug helper saturates instead of overflowing the materials int (SecPiet 3b).
	for i in 3000:
		w.debug_add_materials(999999)
	w.debug_add_materials(2147483647)
	var mats: int = w.get_state()["materials"]
	_check(mats > 0 and mats <= 1000000, "debug_add_materials saturates (%d)" % mats)


# ---------------------------------------------------------------- part 1c: HQ and logistics

const STATE_KEYS_3C := ["hq", "helipads", "supply", "bodies", "housing"]


func _hq(w: Node3D) -> void:
	var hs := {}
	w.connect("hq_completed", func(): hs["hq_completed"] = true)
	w.connect("supply_inbound", func(eta): hs["inbound"] = eta)
	w.connect("supply_delivered", func(f, a, fu): hs["delivered"] = [f, a, fu])
	w.new_game(31337)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3C:
		_check(st.has(k), "get_state() has %s" % k)
	_check(st["hq"]["stage"] == 0 and st["helipads"] == 0, "hq start state %s" % st["hq"])
	_check(st["supply"]["next"] == "10:00" and absf(st["supply"]["eta_hours"] - 2.0) < 0.01, "supply state %s" % st["supply"])
	var locked: Dictionary = w.preview_hq(cp + Vector2i(-1, -1))
	_check(not locked["valid"] and locked["reason"] == "ERR_NOT_RESEARCHED" and locked.get("requires", "") == "hq_bunker", "hq locked %s" % locked)
	w.debug_complete_research("hq_bunker")
	var anchor := Vector2i(-1, -1)
	for dy in range(-2, 1):
		for dx in range(-2, 1):
			if anchor.x < 0 and w.preview_hq(cp + Vector2i(dx, dy))["valid"]:
				anchor = cp + Vector2i(dx, dy)
	_check(anchor.x >= 0, "a valid HQ anchor around the post")
	_check(w.preview_hq(cp + Vector2i(3, 3))["reason"] == "ERR_HQ_MUST_COVER_POST", "hq must cover the post")
	_check(w.preview_hq(anchor)["cells"].size() == 16, "hq preview lists 16 cells")
	_check(w.upgrade_hq(anchor), "upgrade_hq")
	st = w.get_state()
	_check(st["hq"]["stage"] == 1 and st["hq"]["anchor"] == anchor, "hq building %s" % st["hq"])
	var site := Vector2i(-1, -1)
	for dy in 4:
		for dx in 4:
			var info: Dictionary = w.get_cell_info(anchor + Vector2i(dx, dy))
			_check(info["structure"] == "command_post" and info["stage"] == 1, "hq footprint cell %s" % info)
			if info["construction_site"] and site.x < 0:
				site = anchor + Vector2i(dx, dy)
	_check(site.x >= 0, "construction site cells")
	# Supplies: a delivery right now, then the 10:00 one during construction.
	w.debug_supply_now()
	w.debug_advance(1.0)
	_check(hs.has("delivered"), "debug_supply_now delivered %s" % hs)
	for i in 8:
		w.debug_advance(30.0)
	st = w.get_state()
	print("hq: %s supply %s helipads %d housing %s noise %s" % [st["hq"], st["supply"], st["helipads"], st["housing"], st["noise_sources"]])
	_check(hs.has("inbound"), "supply_inbound at 09:30")
	_check(st["hq"]["stage"] == 2 and hs.has("hq_completed"), "hq bunker completed %s" % st["hq"])
	_check(st["helipads"] == 1 and st["survivors_max_housing"] == 12 and st["housing"]["post"] == 12, "bunker houses 12, helipad")
	var bunker: Dictionary = w.get_cell_info(anchor)
	_check(bunker["max_hp"] == 4000.0 and bunker["jobs"] == 4 and bunker["housing"] == 12, "bunker cell info %s" % bunker)
	_check(w.get_command_post_cell() == anchor, "command post cell = bunker anchor")
	_check(str(st["supply"]["landing"]) != "", "supply landing")
	# Barracks.
	w.debug_complete_research("barracks")
	var bk := _find_free(w, "barracks", 0, anchor, 5)
	_check(bk.x >= 0 and w.place("barracks", bk, 0), "place barracks at %s" % bk)
	_check(w.get_state()["survivors_max_housing"] == 20 and w.get_cell_info(bk)["housing"] == 8, "barracks houses 8")
	# Whole-wall upgrade: a ring with a gate, upgraded in one order, 10 % cheaper than per section.
	w.debug_complete_research("wall_t3")
	w.debug_add_materials(5000)
	var x0 := anchor.x - 8
	var y0 := anchor.y - 8
	var x1 := anchor.x + 11
	var y1 := anchor.y + 11
	var built := 0
	built += w.build_wall_line(Vector2i(x0, y0), Vector2i(x1, y0), 1)
	built += w.build_wall_line(Vector2i(x1, y0), Vector2i(x1, y1), 1)
	built += w.build_wall_line(Vector2i(x1, y1), Vector2i(x0, y1), 1)
	built += w.build_wall_line(Vector2i(x0, y1), Vector2i(x0, y0), 1)
	_check(built > 0, "ring for the loop upgrade (%d)" % built)
	var start := Vector2i(x0 + 3, y0)
	if w.get_cell_info(start)["structure"] == "wall":
		# Two gates split the ring into two sections; the loop runs through both.
		w.place("gate", Vector2i(x0 + 6, y0), 0)
		w.place("gate", Vector2i(x1, y0 + 6), 0)
		var loop: Dictionary = w.preview_upgrade_loop(start, 2)
		var sec: Dictionary = w.preview_upgrade_section(start, 2)
		print("loop upgrade: %d cells, cost %d (section: %d cells)" % [loop["cells"].size(), loop["cost"], sec["cells"].size()])
		_check(loop["valid"] and loop["cells"].size() > sec["cells"].size(), "loop goes through the gate %s" % [loop["cells"].size()])
		# The two gates come along at double price: (cells - 2) x 3 + 2 x 6 = (cells + 2) x 3.
		_check(loop["cost"] == ceili((loop["cells"].size() + 2) * 3 * 0.9), "loop 10 %% cheaper, gates included (%d)" % loop["cost"])
		_check(w.get_cell_info(Vector2i(x0 + 6, y0)).get("tier", 0) == 1, "gate reports its tier")
		var m0: int = w.get_state()["materials"]
		_check(w.upgrade_loop(start, 2) == loop["cells"].size(), "upgrade_loop ordered")
		_check(w.get_state()["materials"] == m0 - loop["cost"] and w.get_state()["upgrading"] == loop["cells"].size(), "loop paid and queued")
	# Bodies: an MG tower and walkers.
	var mg := _find_free(w, "mg_nest", 0, anchor, 4)
	if mg.x >= 0:
		w.place("mg_nest", mg, 0)
	w.debug_spawn_zombies(40, 25.0, 35.0)
	for i in 30:
		w.debug_advance(1.0)
		if w.get_state()["bodies"] > 0:
			break
	st = w.get_state()
	print("bodies: %d (killed %d)" % [st["bodies"], st["zombies_killed"]])
	_check(st["zombies_killed"] == 0 or st["bodies"] > 0, "kills leave bodies")


# ---------------------------------------------------------------- part 4: defence (step 3d)

const STATE_KEYS_3D := ["soldiers", "squads", "requisition_queue", "troop_flight", "free_beds"]


func _defence(w: Node3D) -> void:
	var ds := {}
	w.connect("requisition_inbound", func(id, eta): ds["inbound"] = [id, eta])
	w.connect("squad_arrived", func(id): ds["arrived"] = id)
	w.connect("soldier_lost", func(id, n): ds["lost"] = ds.get("lost", 0) + 1)
	w.connect("turret_alert", func(cell): ds["alert"] = cell)
	w.new_game(4242)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3D:
		_check(st.has(k), "get_state() has %s" % k)
	var reqs: Array = w.get_requisitions()
	_check(reqs.size() == 10 and reqs[2]["id"] == "aerostat" and reqs[0]["id"] == "rifle_squad" and reqs[0]["reason"] == "ERR_NO_BEDS", "requisitions at start %s" % [reqs])
	_check(reqs[1]["reason"] == "ERR_NOT_RESEARCHED" and reqs[1].get("requires", "") == "sniper_training", "sniper team locked %s" % [reqs[1]])
	w.debug_add_materials(20000)
	w.debug_complete_research("barracks")
	var b := _find_free(w, "barracks", 0, cp, 4)
	_check(b.x >= 0 and w.place("barracks", b, 0), "barracks placed")
	_check(w.get_requisitions()[0]["reason"] == "ERR_NO_CP", "needs CP %s" % [w.get_requisitions()[0]])
	_check(w.has_method("debug_add_cp"), "debug_add_cp bound in debug builds")
	w.debug_add_cp(200.0)
	_check(w.requisition("rifle_squad"), "requisition rifle_squad")
	st = w.get_state()
	_check(st["troop_flight"]["inbound"] and st["requisition_queue"].size() == 1, "troop flight %s" % st["troop_flight"])
	w.debug_advance(21.0)
	_check(ds.get("inbound", [""])[0] == "rifle_squad", "requisition_inbound %s" % [ds.get("inbound")])
	var squads: Array = w.get_squads()
	_check(ds.has("arrived") and squads.size() == 1 and squads[0]["soldiers"].size() == 4, "squad arrived %s" % [squads])
	if squads.is_empty():
		return
	var id: int = squads[0]["id"]
	print("squad: %s order %s soldiers %s" % [squads[0]["name"], squads[0]["order"], squads[0]["soldiers"].map(func(s): return s["name"])])
	# Man a wall: a tier 1 line has no walkway, a tier 4 line has.
	w.debug_complete_research("wall_t4")
	var row := _find_row(w, cp, 8)
	_check(row.x >= 0, "a free row for a wall")
	_check(w.build_wall_line(row, row + Vector2i(7, 0), 1) == 8, "tier 1 wall built")
	var pv: Dictionary = w.preview_squad_order(id, "man_wall", row, row + Vector2i(7, 0))
	_check(not pv["valid"] and pv["reason"] == "ERR_NO_WALKWAY", "no walkway on tier 1 %s" % pv)
	for i in 8:
		w.demolish(row + Vector2i(i, 0))
	_check(w.build_wall_line(row, row + Vector2i(7, 0), 4) == 8, "tier 4 wall built")
	pv = w.preview_squad_order(id, "man_wall", row, row + Vector2i(7, 0))
	_check(not pv["valid"] and pv["reason"] == "ERR_NO_STAIRS", "no stairs yet %s" % pv)
	var stairs := row + Vector2i(3, 1)
	if not w.can_place("wall_stairs", stairs, 0)["valid"]:
		stairs = row + Vector2i(3, -1)
	_check(w.place("wall_stairs", stairs, 0), "wall stairs at %s %s" % [stairs, w.can_place("wall_stairs", stairs, 0)])
	pv = w.preview_squad_order(id, "man_wall", row, row + Vector2i(7, 0))
	_check(pv["valid"] and pv["walkway"].size() == 8, "walkway on tier 4 %s" % pv)
	var run: Array = w.wall_run_at(row + Vector2i(3, 1), 12)
	_check(run.size() == 2 and run[0] == row and run[1] == row + Vector2i(7, 0), "quick order wall run %s" % [run])
	_check(w.order_squad(id, "man_wall", row, row + Vector2i(7, 0)), "order man_wall")
	var on_wall := 0
	for i in 60:
		w.debug_advance(1.0)
		on_wall = 0
		for so in w.get_squads()[0]["soldiers"]:
			on_wall += 1 if so["on_wall"] else 0
		if on_wall == 4:
			break
	print("manning: %d of 4 on the wall, order %s" % [on_wall, w.get_squads()[0]["order"]])
	_check(on_wall > 0, "soldiers climbed onto the walkway")
	# Automatic turret.
	w.debug_complete_research("auto_turret")
	var mg := _find_free(w, "mg_nest", 0, cp, 5)
	_check(mg.x >= 0 and w.place("mg_nest", mg, 0), "mg placed")
	_check(w.can_upgrade_turret(mg)["valid"], "can upgrade turret %s" % w.can_upgrade_turret(mg))
	_check(w.upgrade_turret(mg), "upgrade_turret")
	var info: Dictionary = w.get_cell_info(mg)
	_check(info.get("automatic", false) and info.get("mode", "") == "auto" and info["jobs"] == 0, "automatic turret %s" % info)
	_check(w.set_turret_mode(mg, "hold") and w.get_cell_info(mg)["mode"] == "hold", "turret mode hold")
	_check(not w.set_turret_mode(mg, "nonsense"), "bad turret mode rejected")
	# CIWS tower with its own generator.
	w.debug_complete_research("ciws")
	var cw := _find_free(w, "ciws", 0, cp, 7)
	_check(cw.x >= 0 and w.place("ciws", cw, 0), "ciws placed")
	var g := _find_free(w, "generator", 0, cw, 1)
	_check(g.x >= 0 and w.place("generator", g, 0), "generator for the ciws")
	w.debug_advance(1.0)
	info = w.get_cell_info(cw)
	_check(info["structure"] == "ciws" and info.has("heat") and info.has("spin") and info["mode"] == "auto", "ciws info %s" % info)
	_check(info["powered"], "ciws powered")
	var arc: Dictionary = w.get_mg_arc(cw)
	_check(absf(arc.get("half_arc", 0.0) - PI) < 0.01 and arc.get("range", 0.0) == 60.0, "ciws arc %s" % arc)
	var ammo0: int = w.get_state()["ammo"]
	w.debug_spawn_zombies(60, 30.0, 45.0)
	var spun := 0.0
	for i in 10:
		w.debug_advance(0.5)
		spun = maxf(spun, w.get_cell_info(cw)["spin"])
	st = w.get_state()
	print("ciws: spin max %.2f, ammo used %d, killed %d, noise sources %s" % [spun, ammo0 - st["ammo"], st["zombies_killed"], st["noise_sources"]])
	_check(spun > 0.0, "ciws spun up")
	_check(st["ammo"] < ammo0, "rounds fired (ciws / rifles)")
	print("defence signals: ", ds)


# ---------------------------------------------------------------- part 5: detection (step 3e)

const STATE_KEYS_3E := ["fog_of_war", "seen_walkers", "contacts", "drones", "aerostat", "mines_armed", "mines_spent", "radar_towers"]


func _detection(w: Node3D) -> void:
	var de := {}
	w.connect("sensor_alert", func(cell, n): de["sensor"] = [cell, n])
	w.connect("mine_blast", func(cell, kills): de["blast"] = [cell, kills])
	w.connect("drone_report", func(cell, x, y, n): de["report"] = [cell, n])
	w.connect("roaming_horde_spawned", func(): de["roaming"] = true)
	w.connect("aerostat_arrived", func(): de["aerostat"] = true)
	w.new_game(4343)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3E:
		_check(st.has(k), "get_state() has %s" % k)
	_check(st["fog_of_war"] == true, "fog of war on by default")
	w.debug_add_materials(20000)
	for id in ["aerostat", "drones", "minefields", "radar_range"]:
		w.debug_complete_research(id)
	var tree: Array = w.get_research_tree()
	# 6 step 3e nodes + heli_payload (air support) + heavy_radar, phased_array, large_tents, prefab_huts (building levels)
	# + attack_helicopters, airfield, gunship (air wing) + jet_strikes, fuel_air_bomb (jet strikes) + drone_thermal.
	_check(tree.filter(func(n): return n["branch"] == "intel").size() == 17, "intel branch has 17 nodes")
	# Sensor, drone station, radar tower, a generator and poles.
	var gen := _find_free(w, "generator", 0, cp, 4)
	_check(gen.x >= 0 and w.place("generator", gen, 0), "generator placed")
	var ds := _find_free(w, "drone_station", 0, gen, 2)
	_check(ds.x >= 0 and w.place("drone_station", ds, 0), "drone station placed")
	var rt := _find_free(w, "radar_tower", 0, gen, 2)
	_check(rt.x >= 0 and w.place("radar_tower", rt, 0), "radar tower placed")
	var sn := _find_free(w, "motion_sensor", 0, gen, 2)
	_check(sn.x >= 0 and w.place("motion_sensor", sn, 0), "motion sensor placed")
	w.debug_advance(1.0)
	var info: Dictionary = w.get_cell_info(sn)
	_check(info.has("sensor_active") and info.has("sensor_count"), "sensor cell info %s" % info)
	info = w.get_cell_info(rt)
	_check(info.get("radar_range_m", 0.0) == 225.0 and info.has("dish_angle"), "radar cell info %s" % info)
	var drones: Array = w.get_drones()
	_check(drones.size() == 1 and drones[0]["state"] in ["docked", "charging"], "drones %s" % [drones])
	# Fog: walkers far out are not seen; fog off sees all.
	w.debug_spawn_zombies(40, 120.0, 140.0)
	w.debug_advance(0.5)
	st = w.get_state()
	_check(st["seen_walkers"] < st["zombies_alive"], "fog hides far walkers (%d of %d seen)" % [st["seen_walkers"], st["zombies_alive"]])
	w.set_fog_of_war(false)
	st = w.get_state()
	_check(st["seen_walkers"] == st["zombies_alive"], "fog off: all seen")
	w.set_fog_of_war(true)
	var vis: PackedByteArray = w.get_visibility()
	var vsz: Vector2i = w.get_map_size() / 2
	_check(vis.size() == vsz.x * vsz.y and w.get_visibility_size() == vsz, "visibility grid")
	# Radar picks the walkers up as contacts within a sweep.
	w.debug_advance(4.5)
	var contacts: Array = w.get_contacts()
	_check(contacts.any(func(c): return c["source"] == "radar"), "radar contacts %s" % [contacts.slice(0, 3)])
	if not contacts.is_empty():
		var c0: Dictionary = contacts[0]
		_check(c0.has("id") and c0.has("count_est") and c0.has("age_s") and c0.has("x") and c0.has("y"), "contact keys %s" % c0)
	# Drone: manual order and recall.
	var dpos: Vector3 = w.get_drones()[0]["pos"]
	_check(w.can_drone_investigate(ds, dpos.x + 60.0, dpos.z)["ok"], "drone can investigate")
	_check(w.drone_investigate(ds, dpos.x + 60.0, dpos.z), "drone_investigate")
	w.debug_advance(2.0)
	_check(w.get_drones()[0]["state"] == "outbound", "drone outbound %s" % w.get_drones()[0])
	_check(w.drone_recall(ds), "drone_recall")
	_check(not w.drone_investigate(cp, 10.0, 10.0), "no drone at the post")
	# Minefield preview + lay + clear.
	var mf := _find_row(w, cp + Vector2i(0, 10), 5)
	var chk: Dictionary = w.can_place_mines(mf, mf + Vector2i(4, 0))
	print("mines preview: ", chk)
	if chk["ok"]:
		_check(w.place_mines(mf, mf + Vector2i(4, 0)) == chk["count"], "mines laid")
		_check(w.get_mines().size() == chk["count"] and w.get_cell_info(mf + Vector2i(1, 0)).get("kind", "") == "mine", "mines listed")
		_check(w.clear_mines(mf, mf + Vector2i(4, 0)) == chk["count"], "mines cleared")
	else:
		_check(chk["reason"] in ["ERR_DEAD_NEARBY", "ERR_NOT_BUILDABLE"], "mines preview reason %s" % chk)
	# Aerostat requisition card, debug aerostat + move; roaming horde.
	var reqs: Array = w.get_requisitions()
	_check(reqs[2]["id"] == "aerostat" and reqs[2]["cost"] == 120, "aerostat requisition %s" % reqs[2])
	w.debug_spawn_aerostat(w.cell_to_world(cp + Vector2i(3, 3)))
	w.debug_advance(0.5)
	_check(de.has("aerostat") and w.get_state()["aerostat"]["present"], "aerostat arrived %s" % w.get_state()["aerostat"])
	_check(w.move_aerostat(w.cell_to_world(cp).x + 40.0, w.cell_to_world(cp).z), "move_aerostat")
	_check(w.debug_spawn_roaming(30) == 30, "roaming horde spawned")
	w.debug_advance(1.0)
	st = w.get_state()
	print("detection: seen %d of %d, contacts %d, drones %d, aerostat %s, signals %s" % [st["seen_walkers"], st["zombies_alive"], st["contacts"], st["drones"], st["aerostat"]["state"], de])


# ---------------------------------------------------------------- part 5b: air support (scout heli payloads)

const STATE_KEYS_AIR := ["scout_flight", "decoys", "air_support_cooldown"]


func _air_support(w: Node3D) -> void:
	var ae := {}
	w.connect("air_support_inbound", func(kind, eta): ae["inbound"] = [kind, eta])
	w.connect("decoy_dropped", func(x, y): ae["decoy"] = [x, y])
	w.connect("bomb_dropped", func(kills, x, y): ae["bomb"] = kills)
	w.new_game(5151)
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_AIR:
		_check(st.has(k), "get_state() has %s" % k)
	var cp: Vector3 = w.cell_to_world(w.get_command_post_cell())
	var x := cp.x + 150.0
	var y := cp.z
	var chk: Dictionary = w.can_air_support("lure_drop", x, y)
	_check(not chk["ok"] and chk["reason"] == "ERR_NOT_RESEARCHED", "air support locked before research %s" % chk)
	w.debug_complete_research("heli_payload")
	w.debug_add_cp(200.0)
	chk = w.can_air_support("lure_drop", x, y)
	_check(chk["ok"] and chk["cost"] == 30 and chk["eta"] > 0.0, "decoy drop possible %s" % chk)
	_check(w.can_air_support("bomb_run", cp.x + 20.0, cp.z)["reason"] == "ERR_TOO_CLOSE_TO_BASE", "no bombs on the base")
	_check(w.can_air_support("nuke", x, y)["reason"] == "ERR_UNKNOWN_ORDER", "unknown air support kind")
	_check(not w.air_support("lure_drop", NAN, y), "NaN refused")
	var cp0: float = w.get_state()["cp"]
	_check(w.air_support("lure_drop", x, y), "air_support lure_drop")
	_check(absf(w.get_state()["cp"] - (cp0 - 30.0)) < 0.01, "decoy cost 30 CP")
	_check(w.get_state()["scout_flight"]["phase"] == "inbound", "scout inbound %s" % w.get_state()["scout_flight"])
	_check(w.can_air_support("bomb_run", x, y)["reason"] == "ERR_FLIGHT_BUSY", "one flight at a time")
	w.debug_spawn_zombies(20, 100.0, 140.0)
	w.debug_advance(float(chk["eta"]) + 3.0)
	st = w.get_state()
	var decoys: Array = st["decoys"]
	_check(decoys.size() == 1 and absf(float(decoys[0]["x"]) - x) < 0.5 and float(decoys[0]["t_left"]) > 100.0, "decoy on the map %s" % [decoys])
	_check(ae.has("inbound") and ae.has("decoy"), "air support signals %s" % ae)
	w.debug_advance(20.0)
	st = w.get_state()
	_check(st["scout_flight"]["phase"] == "idle" and float(st["air_support_cooldown"]) > 0.0, "scout back, cooldown %s" % st["air_support_cooldown"])
	print("air support: decoy %s, cooldown %.0f s, signals %s" % [st["decoys"], st["air_support_cooldown"], ae])


# ---------------------------------------------------------------- part 5c: artillery (fire missions)

const STATE_KEYS_ARTY := ["guns", "crewed", "firing", "rounds_left", "min_m", "max_m"]


func _artillery(w: Node3D) -> void:
	var ae := {"fired": 0, "impact": 0, "kills": 0}
	w.connect("artillery_fired", func(_kind, _x, _y): ae["fired"] += 1)
	w.connect("artillery_impact", func(_kind, kills, _x, _y):
		ae["impact"] += 1
		ae["kills"] += kills)
	w.connect("fire_mission_done", func(kind, kills, x = 0.0, y = 0.0): ae["done"] = [kind, kills, x, y])
	w.new_game(6161)
	var st: Dictionary = w.get_state()
	_check(st.has("artillery") and st["artillery"].has("shells") and st["artillery"].has("pieces"), "get_state() has artillery")
	for kind in ["mortar", "howitzer", "mlrs", "mlrs_guided"]:
		for k in STATE_KEYS_ARTY:
			_check(st["artillery"].get(kind, {}).has(k), "artillery.%s has %s" % [kind, k])
	var cp: Vector2i = w.get_command_post_cell()
	var chk: Dictionary = w.can_fire_mission("mortar", -1.0, -1.0, 1)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "mortar_pit", "mortar locked %s" % chk)
	_check(w.can_fire_mission("rockets", -1.0, -1.0, 1)["reason"] == "ERR_UNKNOWN_ORDER", "unknown artillery kind")
	chk = w.can_fire_mission("mlrs", -1.0, -1.0, 1)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "mlrs" and chk.has("danger"), "mlrs locked %s" % chk)
	chk = w.can_fire_mission("mlrs_guided", -1.0, -1.0, 3)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "laser_designation", "precision strike locked %s" % chk)
	_check(w.can_place("mortar_pit", cp + Vector2i(6, 0), 0)["reason"] == "ERR_NOT_RESEARCHED", "mortar pit locked")
	w.debug_add_materials(5000)
	w.debug_set_supply_line(false)  # count the rounds without the steady ammo flow
	w.debug_complete_research("mortar_pit")
	chk = w.can_fire_mission("mortar", -1.0, -1.0, 1)
	_check(chk["reason"] == "ERR_OFF_MAP", "probe after research %s" % chk)
	var cpw: Vector3 = w.cell_to_world(cp)
	_check(w.can_fire_mission("mortar", cpw.x + 100.0, cpw.z, 1)["reason"] == "ERR_NO_GUNS", "no guns yet")
	var at := _find_free(w, "mortar_pit", 0, cp, 4)
	_check(at.x >= 0 and w.place("mortar_pit", at, 0), "mortar pit placed at %s" % at)
	w.debug_advance(1.0)
	var info: Dictionary = w.get_cell_info(at)
	_check(info["structure"] == "mortar_pit" and info.get("jobs", 0) == 2, "mortar pit jobs %s" % info)
	_check(info.get("jobs_filled", 0) > 0, "mortar pit crewed (%s of 2)" % info.get("jobs_filled", 0))
	for k in ["aim_yaw", "rounds_left", "min_m", "max_m", "reload_s"]:
		_check(info.has(k), "mortar cell info has %s" % k)
	st = w.get_state()
	_check(st["artillery"]["mortar"]["guns"] == 1 and st["artillery"]["mortar"]["crewed"] == 1, "artillery state %s" % st["artillery"]["mortar"])
	# Gun centre (2x2 footprint) and a target 150 m east of it, still on the map.
	var gun: Vector3 = (w.cell_to_world(info.get("origin", at)) + w.cell_to_world(info.get("origin", at) + Vector2i(1, 1))) * 0.5
	var tx := gun.x + 150.0
	var ty := gun.z
	_check(w.can_fire_mission("mortar", gun.x + 10.0, ty, 1)["reason"] == "ERR_TOO_CLOSE", "inside the minimum range")
	_check(w.can_fire_mission("mortar", gun.x + 340.0, ty, 1)["reason"] == "ERR_OUT_OF_RANGE", "beyond the maximum range")
	# Fog of war: nobody sees 150 m out on day 1 (no radar, drone or aerostat).
	chk = w.can_fire_mission("mortar", tx, ty, 3)
	_check(chk["reason"] == "ERR_NOT_SPOTTED" and chk["guns"] == 1, "unspotted target refused %s" % chk)
	_check(not w.fire_mission("mortar", tx, ty, 3)["ok"], "fire_mission refused while unspotted")
	w.set_fog_of_war(false)  # contract: with fog of war off everything is seen
	chk = w.can_fire_mission("mortar", tx, ty, 3)
	_check(chk["ok"] and chk["guns"] == 1 and chk["ammo"] == 6 and chk["eta"] > 0.0 and chk["min_m"] == 30.0 and chk["max_m"] == 300.0,
			"fire mission possible %s" % chk)
	var ammo0: int = w.get_state()["ammo"]
	var r: Dictionary = w.fire_mission("mortar", tx, ty, 3)
	_check(r["ok"], "fire_mission mortar %s" % r)
	for i in 60:
		w.debug_advance(0.5)
		if ae.has("done"):
			break
	st = w.get_state()
	_check(ae["fired"] == 3 and ae["impact"] == 3, "3 rounds fired and landed %s" % ae)
	_check(ae.get("done", [""])[0] == "mortar", "fire_mission_done %s" % ae)
	_check(ammo0 - int(st["ammo"]) >= 6, "ammo paid per round (%d -> %d)" % [ammo0, st["ammo"]])
	_check(st["artillery"]["mortar"]["firing"] == 0 and st["artillery"]["shells"].is_empty(), "mission over %s" % st["artillery"])
	# Cease fire stops a running mission.
	_check(w.fire_mission("mortar", tx, ty, 6)["ok"], "second fire mission")
	w.debug_advance(1.0)
	_check(w.cease_fire("mortar") == 1 and w.get_state()["artillery"]["mortar"]["firing"] == 0, "cease_fire")
	w.debug_advance(10.0)
	# Illumination flare: night only, needs no spotter, reported in the state while it burns.
	chk = w.can_fire_mission("mortar_illum", -1.0, -1.0, 1)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "illumination_rounds", "flares locked %s" % chk)
	w.debug_complete_research("illumination_rounds")
	_check(w.can_fire_mission("mortar_illum", tx, ty, 1)["reason"] == "ERR_FLARE_DAY", "no flares by day")
	w.set_fog_of_war(true)
	w.skip_to_night()
	w.debug_advance(1.0)
	r = w.fire_mission("mortar_illum", tx, ty, 5)
	_check(r["ok"] and r["guns"] == 1 and r["rounds"] == 1 and r["ammo"] == 3, "flare ordered %s" % r)
	w.debug_advance(8.0)
	var fl: Dictionary = w.get_state()["artillery"]
	_check(fl["flares"].size() == 1 and fl["flares_out"] == 1 and fl["flares_max"] == 4 and fl["flares"][0]["kind"] == "mortar_illum"
			and fl["flares"][0]["r"] == 40.0 and fl["flares"][0]["t_left"] > 30.0, "flare burning %s" % [fl["flares"]])
	w.debug_advance(45.0)
	_check(w.get_state()["artillery"]["flares"].is_empty(), "flare burnt out")
	w.set_fog_of_war(false)
	# MLRS: a launcher in the field fires its whole pod, then three guided rockets need a reload in the bay.
	for id in ["howitzer", "heavy_armour", "mlrs", "laser_designation"]:
		w.debug_complete_research(id)
	_check(w.can_fire_mission("mlrs", tx, ty, 1)["reason"] == "ERR_NO_LAUNCHER", "no launcher yet")
	var truck: int = w.debug_spawn_vehicle("mlrs", Vector3(gun.x - 60.0, 0.0, gun.z))
	_check(truck > 0, "mlrs spawned")
	w.debug_advance(1.0)
	var me := {"fired": 0, "impact": 0}
	w.connect("artillery_fired", func(kind, _x, _y): me["fired"] += 1 if kind == "mlrs" else 0)
	w.connect("artillery_impact", func(kind, _kills, _x, _y): me["impact"] += 1 if kind == "mlrs" else 0)
	w.connect("fire_mission_done", func(kind, _kills, _x = 0.0, _y = 0.0): me["done"] = kind)
	chk = w.can_fire_mission("mlrs", tx + 60.0, ty, 1)
	_check(chk["ok"] and chk["guns"] == 1 and chk["rounds"] == 12 and chk["ammo"] == 120 and chk.get("launcher", 0) == truck, "mlrs can fire %s" % chk)
	_check(w.fire_mission("mlrs", tx + 60.0, ty, 1)["ok"], "mlrs salvo ordered")
	for i in 80:
		w.debug_advance(0.5)
		if me.has("done"):
			break
	_check(me["fired"] == 12 and me["impact"] == 12 and me.get("done", "") == "mlrs", "12 rockets fired and landed %s" % me)
	_check(w.can_fire_mission("mlrs_guided", tx + 60.0, ty, 3)["reason"] == "ERR_RELOADING", "empty pod")
	for v in w.get_vehicles():
		if v["id"] == truck:
			_check(v["rockets"] == 0 and v["rockets_max"] == 12, "pod empty %s" % v)
	w.set_fog_of_war(true)
	w.debug_set_supply_line(true)
	print("artillery: %d fired, %d impacts, %d kills, done %s, ammo %d -> %d" % [ae["fired"], ae["impact"], ae["kills"], ae.get("done"), ammo0, st["ammo"]])


# ---------------------------------------------------------------- part 5d: air wing (helipad + attack helicopter)

const HELI_KEYS := ["cell", "state", "order", "x", "y", "alt", "yaw", "rounds", "rockets", "rearm", "station_left",
	"tx", "ty", "kills"]


func _helipad(w: Node3D) -> void:
	var he := {"arrived": 0, "rockets": 0}
	w.connect("heli_arrived", func(_cell): he["arrived"] += 1)
	w.connect("heli_order_done", func(cell, order, kills): he["done"] = [cell, order, kills])
	w.connect("heli_rocket", func(_x, _y, _kills): he["rockets"] += 1)
	w.new_game(7171)
	var st: Dictionary = w.get_state()
	_check(st.has("attack_helis") and st["attack_helis"].is_empty() and st.get("helipad_max", 0) == 4
			and st.get("helipads_built", -1) == 0, "air wing state keys")
	var cp: Vector2i = w.get_command_post_cell()
	var chk: Dictionary = w.can_request_heli(cp)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "attack_helicopters", "attack heli locked %s" % chk)
	_check(w.can_place("helipad", cp + Vector2i(8, 0), 0)["reason"] == "ERR_NOT_RESEARCHED", "helipad locked")
	w.debug_add_materials(5000)
	w.debug_complete_research("attack_helicopters")
	_check(w.can_request_heli(cp)["reason"] == "ERR_NOT_HELIPAD", "post is no helipad")
	var at := _find_free(w, "helipad", 0, cp, 6)
	_check(at.x >= 0 and w.place("helipad", at, 0), "helipad placed at %s" % at)
	var pad := at + Vector2i(1, 1)  # any cell of the pad
	_check(w.get_state().get("helipads_built", 0) == 1, "helipads_built 1")
	_check(w.get_cell_info(pad).get("heli", null) is Dictionary and w.get_cell_info(pad)["heli"].is_empty(), "empty pad: heli {}")
	_check(w.can_heli_order(pad, "guard", 0.0, 0.0)["reason"] == "ERR_NO_HELI", "no heli yet")
	_check(w.can_heli_order(pad, "dance", 0.0, 0.0)["reason"] == "ERR_UNKNOWN_ORDER", "unknown heli order")
	w.debug_add_cp(200.0)
	var r: Dictionary = w.request_heli(pad)
	_check(r["ok"] and r["cost"] == 150 and r["eta"] > 0.0, "request_heli %s" % r)
	_check(w.can_request_heli(pad)["reason"] == "ERR_PAD_TAKEN", "pad taken")
	_check(w.can_heli_order(pad, "guard", 0.0, 0.0)["reason"] == "ERR_HELI_BUSY", "busy while inbound")
	for i in 240:
		w.debug_advance(0.5)
		if he["arrived"] > 0:
			break
	var h: Dictionary = w.get_cell_info(pad)["heli"]
	_check(he["arrived"] == 1 and h.get("state", "") == "parked", "heli parked %s" % h)
	for k in HELI_KEYS:
		_check(h.has(k), "heli dict has %s" % k)
	_check(w.get_state()["attack_helis"].size() == 1, "attack_helis lists the heli")
	_check(w.can_heli_order(pad, "attack", -5.0, -5.0)["reason"] == "ERR_OFF_MAP", "attack off the map")
	# Walkers in a ring around the base; attack a point on that ring.
	w.debug_spawn_zombies(60, 95.0, 115.0)
	var bc: Vector2 = w.get_base_center()
	var tx := bc.x + 100.0
	var ty := bc.y
	chk = w.can_heli_order(pad, "attack", tx, ty)
	_check(chk["ok"] and chk["eta"] > 0.0, "attack possible %s" % chk)
	r = w.heli_order(pad, "attack", tx, ty)
	_check(r["ok"], "heli_order attack %s" % r)
	var loud := false
	var kills := 0
	for i in 400:
		w.debug_advance(0.5)
		st = w.get_state()
		for src in st["noise_sources"]:
			loud = loud or str(src.get("kind", "")) == "attack_heli"
		var hs: Array = st["attack_helis"]
		if not hs.is_empty():
			kills = maxi(kills, int(hs[0].get("kills", 0)))
		if he.has("done") or kills > 0:
			break
	_check(he.has("done") or kills > 0, "heli sortie killed or finished (kills %d, done %s)" % [kills, he.get("done")])
	_check(loud, "attack_heli noise source while flying")
	# Re-task in the air, then recall.
	h = w.get_cell_info(pad)["heli"]
	if h.get("state", "") in ["outbound", "on_station"]:
		_check(w.heli_order(pad, "guard", 0.0, 0.0)["ok"], "re-task to guard in the air")
		_check(w.heli_order(pad, "return", 0.0, 0.0)["ok"], "return")
		w.debug_advance(1.0)
		_check(w.get_cell_info(pad)["heli"]["state"] == "returning", "returning %s" % w.get_cell_info(pad)["heli"])
	print("air wing: arrived %d, kills %d, rockets %d, done %s" % [he["arrived"], kills, he["rockets"], he.get("done")])


# ---------------------------------------------------------------- air wing part 2: airstrip + Spectre gunship

const GUNSHIP_KEYS := ["cell", "state", "order", "x", "y", "alt", "yaw", "bank", "tx", "ty", "ammo", "ammo_max",
	"station_left", "rearm", "kills"]


## A spot for the 5×36 airstrip near `from` at rotation `rot` (a few rings of candidates, not every
## cell: one can_place checks 180 cells) whose can_place reason is `want` ("" = valid).
func _find_airstrip(w: Node3D, from: Vector2i, rot: int, want := "") -> Vector2i:
	for r in range(10, 90, 4):
		for d in [Vector2i(1, 0), Vector2i(-1, 0), Vector2i(0, 1), Vector2i(0, -1), Vector2i(1, 1), Vector2i(-1, 1),
				Vector2i(1, -1), Vector2i(-1, -1)]:
			var sz: Vector2i = Vector2i(5, 36) if (rot / 2) % 2 == 0 else Vector2i(36, 5)
			var c: Vector2i = from + d * r - sz / 2
			var res: Dictionary = w.can_place("airstrip", c, rot)
			if (want == "" and bool(res["valid"])) or (want != "" and str(res.get("reason", "")) == want):
				return c
	return Vector2i(-1, -1)


func _gunship(w: Node3D) -> void:
	if not w.has_method("request_gunship"):
		print("gunship: skipped (this build has no request_gunship yet)")
		return
	var ge := {"arrived": 0, "fired": {}, "impacts": 0, "impact_kills": 0}
	w.connect("gunship_arrived", func(_cell): ge["arrived"] += 1)
	w.connect("gunship_fired", func(weapon, _x, _y): ge["fired"][weapon] = int(ge["fired"].get(weapon, 0)) + 1)
	w.connect("gunship_impact", func(_weapon, _x, _y, kills):
		ge["impacts"] += 1
		ge["impact_kills"] += kills)
	w.connect("gunship_done", func(cell, kills): ge["done"] = [cell, kills])
	w.new_game(7272)
	var st: Dictionary = w.get_state()
	_check(st.has("gunship") and st["gunship"] is Dictionary and st["gunship"].is_empty() and st.has("airstrip_cells")
			and st["airstrip_cells"].is_empty() and st.has("gunship_shells"), "gunship state keys")
	var cp: Vector2i = w.get_command_post_cell()
	var chk: Dictionary = w.can_request_gunship(cp)
	_check(chk["reason"] == "ERR_NOT_RESEARCHED" and chk.get("requires", "") == "gunship", "gunship locked %s" % chk)
	var lock: Dictionary = w.can_place("airstrip", cp + Vector2i(12, 0), 0)
	_check(lock["reason"] == "ERR_NOT_RESEARCHED" and lock.get("requires", "") == "airfield", "airstrip locked %s" % lock)
	_check(w.get_footprint("airstrip", 0) == Vector2i(5, 36) and w.get_footprint("airstrip", 2) == Vector2i(36, 5), "airstrip footprint")
	w.debug_add_materials(5000)
	w.debug_complete_research("airfield")
	w.debug_complete_research("gunship")
	_check(w.can_request_gunship(cp)["reason"] == "ERR_NOT_AIRSTRIP", "post is no airstrip")
	var turned := _find_airstrip(w, cp, 2)
	_check(turned.x >= 0 and (w.can_place("airstrip", turned, 2).get("cells", PackedVector2Array()) as PackedVector2Array).size() == 180,
			"rotated airstrip fits (180 cells) at %s" % turned)
	var at := _find_airstrip(w, cp, 0)
	_check(at.x >= 0 and w.place("airstrip", at, 0), "airstrip placed at %s" % at)
	if at.x < 0:
		return
	var strip := at + Vector2i(2, 20)  # any cell of the strip
	_check(_find_airstrip(w, cp, 0, "ERR_LIMIT_REACHED").x >= 0, "second airstrip: ERR_LIMIT_REACHED")
	st = w.get_state()
	_check(Vector2i(at) in st["airstrip_cells"], "airstrip_cells lists the strip %s" % [st["airstrip_cells"]])
	var info: Dictionary = w.get_cell_info(strip)
	_check(info.get("structure", "") == "airstrip" and info.get("gunship", null) is Dictionary and info["gunship"].is_empty()
			and int(info.get("jobs", 0)) == 2, "empty strip: gunship {} and 2 jobs %s" % info)
	_check(w.can_gunship_order(strip, "orbit", 100.0, 100.0)["reason"] == "ERR_NO_GUNSHIP", "no gunship yet")
	_check(w.can_gunship_order(strip, "dance", 0.0, 0.0)["reason"] == "ERR_UNKNOWN_ORDER", "unknown gunship order")
	w.debug_add_cp(500.0)
	var r: Dictionary = w.request_gunship(strip)
	_check(r["ok"] and r["cost"] == 400 and r["eta"] > 0.0, "request_gunship %s" % r)
	_check(w.can_request_gunship(strip)["reason"] == "ERR_PAD_TAKEN", "strip taken")
	_check(w.can_gunship_order(strip, "orbit", 100.0, 100.0)["reason"] == "ERR_HELI_BUSY", "busy while inbound")
	for i in 400:
		w.debug_advance(0.5)
		if ge["arrived"] > 0:
			break
	var g: Dictionary = w.get_cell_info(strip)["gunship"]
	_check(ge["arrived"] == 1 and g.get("state", "") == "parked", "gunship parked %s" % g)
	for k in GUNSHIP_KEYS:
		_check(g.has(k), "gunship dict has %s" % k)
	_check(g.get("ammo", {}) == {"g25": 1800, "g40": 120, "h105": 30} and g.get("ammo_max", {}) == g.get("ammo", {}),
			"full ammo %s" % [g.get("ammo")])
	_check(w.can_gunship_order(strip, "orbit", -5.0, -5.0)["reason"] == "ERR_OFF_MAP", "orbit off the map")
	# A dense ring of walkers far around the base (they need minutes to reach it, so the base is still
	# standing when the rearm is checked); orbit a point on it.
	w.debug_spawn_zombies(300, 200.0, 206.0)
	var bc: Vector2 = w.get_base_center()
	var tx := bc.x + 203.0
	var ty := bc.y
	if float(w.get_state()["fuel"]) < 150.0:
		_check(w.can_gunship_order(strip, "orbit", tx, ty)["reason"] == "ERR_NO_FUEL", "no fuel to take off")
		print("gunship: fuel stock below 150 L, sortie skipped")
		return
	w.debug_set_supply_line(false) # balance pass 6: no steady fuel while counting the take-off litres
	var fuel0 := float(w.get_state()["fuel"])
	chk = w.can_gunship_order(strip, "orbit", tx, ty)
	_check(chk["ok"] and chk["eta"] > 0.0, "orbit possible %s" % chk)
	r = w.gunship_order(strip, "orbit", tx, ty)
	_check(r["ok"], "gunship_order orbit %s" % r)
	var loud := false
	var shells := false
	var kills := 0
	var station := 0.0
	var on_station := false
	for i in 600:
		w.debug_advance(0.5)
		st = w.get_state()
		for src in st["noise_sources"]:
			loud = loud or str(src.get("kind", "")) == "gunship"
		shells = shells or not (st["gunship_shells"] as Array).is_empty()
		var gs: Dictionary = st["gunship"]
		if not gs.is_empty():
			kills = maxi(kills, int(gs.get("kills", 0)))
			if str(gs.get("state", "")) == "on_station":
				on_station = true
				station = float(gs.get("station_left", 0.0))
		if ge.has("done") or (kills > 0 and ge["fired"].size() >= 2 and on_station and station < 225.0):
			break
	_check(float(w.get_state()["fuel"]) <= fuel0 - 149.0, "take-off used 150 L fuel")
	w.debug_set_supply_line(true)
	_check(on_station and station < 240.0, "on station, station time running (%.1f s left)" % station)
	_check(ge["fired"].has("g25") and ge["impacts"] > 0 and kills > 0, "guns fired and killed (fired %s, kills %d)" % [ge["fired"], kills])
	_check(shells, "gunship_shells while firing")
	_check(loud, "gunship noise source while flying")
	_gunner_seat(w, strip)
	# Re-task in the air, then recall and wait for it to land.
	g = w.get_cell_info(strip)["gunship"]
	if g.get("state", "") in ["outbound", "on_station"]:
		_check(w.gunship_order(strip, "orbit", bc.x - 203.0, bc.y)["ok"], "re-task orbit in the air")
		_check(w.gunship_order(strip, "return", 0.0, 0.0)["ok"], "return")
		w.debug_advance(1.0)
		_check(w.get_cell_info(strip)["gunship"]["state"] == "returning", "returning %s" % w.get_cell_info(strip)["gunship"])
	for i in 400:
		if ge.has("done"):
			break
		w.debug_advance(0.5)
	_check(ge.has("done") and Vector2i(ge["done"][0]) == Vector2i(at), "gunship_done on the strip %s" % [ge.get("done")])
	g = w.get_cell_info(strip)["gunship"]
	_check(g.get("state", "") in ["rearming", "parked"], "back on the strip %s" % g)
	# The core takes the ammo from the stock at the end of the 90 s rearm (the timer waits while the
	# ground crew is away, and supply drops add ammo meanwhile): compare the stock across the step
	# in which the gunship turns "parked".
	var before := int(w.get_state()["ammo"])
	var after := before
	for i in 300:
		before = int(w.get_state()["ammo"])
		w.debug_advance(1.0)
		after = int(w.get_state()["ammo"])
		g = w.get_cell_info(strip)["gunship"]
		if g.get("state", "") == "parked":
			break
	var crew := int(w.get_cell_info(strip).get("jobs_filled", -1))
	_check(g.get("state", "") == "parked" and (after < before or before == 0), "rearm done and took ammo (%d -> %d, crew %d, game over %s) %s"
			% [before, after, crew, w.get_state()["game_over"], g])
	print("gunship: arrived %d, fired %s, impacts %d, kills %d, done %s" % [ge["arrived"], ge["fired"], ge["impacts"], kills, ge.get("done")])


## Gunner seat (part 2): manned fire stops the automatic guns, one shot costs ammo and lands, the
## seat drops when the gunship is sent home.
func _gunner_seat(w: Node3D, strip: Vector2i) -> void:
	if not w.has_method("gunship_gunner"):
		print("gunner seat: skipped (this build has no gunship_gunner yet)")
		return
	var g: Dictionary = w.get_cell_info(strip)["gunship"]
	if g.get("state", "") != "on_station":
		print("gunner seat: skipped (not on station)")
		return
	_check(w.gunship_fire(strip, "g40", float(g["tx"]), float(g["ty"]))["reason"] == "ERR_NOT_MANNED", "fire needs the seat")
	_check(w.gunship_gunner(strip, true), "take the gunner seat")
	w.debug_advance(8.0)  # reloads run out, automatic fire stays quiet
	g = w.get_cell_info(strip)["gunship"]
	_check(g.get("gunner", false) == true and g.has("reload"), "manned: gunner and reload keys %s" % g)
	var view: Dictionary = w.gunship_view()
	_check(view.has("pos") and view.has("look") and (view["pos"] as Vector3).y > 50.0, "gunship_view %s" % view)
	var tx := float(g["tx"])
	var ty := float(g["ty"])
	var rounds := int(g["ammo"]["g40"])
	w.debug_advance(2.0)
	_check(int(w.get_cell_info(strip)["gunship"]["ammo"]["g40"]) == rounds, "manned: no automatic fire")
	_check(w.gunship_fire(strip, "g99", tx, ty)["reason"] == "ERR_UNKNOWN_WEAPON", "unknown gun")
	_check(w.gunship_fire(strip, "g40", tx + 200.0, ty)["reason"] in ["ERR_OUT_OF_RANGE", "ERR_OFF_MAP"], "aim limit")
	var r: Dictionary = w.gunship_fire(strip, "g40", tx, ty)
	_check(r["ok"] and float(r["eta"]) > 0.0, "manned shot %s" % r)
	_check(int(w.get_cell_info(strip)["gunship"]["ammo"]["g40"]) == rounds - 1, "manned shot used one round")
	_check(w.gunship_fire(strip, "g40", tx, ty)["reason"] == "ERR_RELOADING", "reloading")
	w.set_thermal(true)
	w.set_thermal(false)
	_check(w.gunship_gunner(strip, false), "leave the gunner seat")
	_check(w.get_cell_info(strip)["gunship"]["gunner"] == false, "seat empty")
	print("gunner seat: ok")


# ---------------------------------------------------------------- forest clearing

const STATE_KEYS_CLEARING := ["clearing_queued", "clearing_rate", "clearing_working"]


# Top-left of the nearest s x s block of forest (all forest when `full`, else mixed) near the post.
func _find_forest(w: Node3D, s: int, full: bool) -> Vector2i:
	var cp: Vector2i = w.get_command_post_cell()
	for r in range(10, 140, 3):
		for dy in range(-r, r + 1, 3):
			for dx in [-r, r]:
				for p in [Vector2i(cp.x + dx, cp.y + dy), Vector2i(cp.x + dy, cp.y + dx)]:
					var n := 0
					for y in s:
						for x in s:
							n += 1 if str(w.get_cell_info(p + Vector2i(x, y)).get("terrain", "")) == "forest" else 0
					if (full and n == s * s) or (not full and n > 0 and n < s * s):
						return p
	return Vector2i(-1, -1)


func _clearing(w: Node3D) -> void:
	var done := []
	w.connect("clearing_done", func(cells, mats): done.append([cells, mats]))
	w.new_game(6161)
	w.debug_set_supply_line(false)
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_CLEARING:
		_check(st.has(k), "get_state() has %s" % k)
	_check(w.can_mark_clearing(Vector2i(0, 0), Vector2i(12, 0))["reason"] == "ERR_CLEAR_TOO_LARGE", "clearing: 13 wide refused")
	_check(w.can_mark_clearing(Vector2i(-50, -50), Vector2i(-40, -40))["reason"] == "ERR_OFF_MAP", "clearing: off the map refused")
	_check(w.mark_clearing(Vector2i(-2147483648, 0), Vector2i(2147483647, 0)) == 0, "clearing: hostile rectangle refused")
	var a := _find_forest(w, 12, true)
	_check(a.x >= 0, "clearing: a 12x12 forest block near the post")
	if a.x < 0:
		return
	var b := a + Vector2i(11, 11)
	var chk: Dictionary = w.can_mark_clearing(a, b)
	_check(chk["ok"] and int(chk["count"]) == 144 and int(chk["cost"]) == 288 and float(chk["eta"]) > 0.0, "clearing: preview %s" % chk)
	var m0: int = w.get_state()["materials"]
	_check(w.mark_clearing(a, b) == 144, "clearing: 144 cells marked")
	_check(int(w.get_state()["materials"]) == m0 - 288, "clearing: paid at order")
	_check(w.get_clearing().size() == 144 and int(w.get_state()["clearing_queued"]) == 144, "clearing: queue of 144")
	_check(bool(w.get_cell_info(a)["clearing"]), "clearing: cell info shows the mark")
	# Cancel the bottom row: 12 cells back.
	_check(w.cancel_clearing(Vector2i(a.x, b.y), b) == 12, "clearing: cancel 12")
	_check(int(w.get_state()["materials"]) == m0 - 264, "clearing: cancel refunds")
	w.debug_advance(2.0)
	st = w.get_state()
	var noisy := false
	for src in st["noise_sources"]:
		noisy = noisy or str(src["kind"]) == "clearing"
	_check(noisy and int(st["clearing_working"]) > 0 and float(st["clearing_rate"]) > 0.0, "clearing: crew felling, noise source %s" % [st["noise_sources"]])
	# The rest in one go: the renderer sees the whole block finish in one sync (worst case).
	w.debug_advance(150.0)
	st = w.get_state()
	var rs: Dictionary = w.debug_render_stats()
	_check(int(st["clearing_queued"]) == 0, "clearing: queue done (%d left)" % st["clearing_queued"])
	_check(done.size() == 1 and int(done[0][0]) == 132 and int(done[0][1]) == 132, "clearing_done signal %s" % [done])
	var ci: Dictionary = w.get_cell_info(a)
	_check(str(ci["terrain"]) == "grass" and bool(ci["buildable"]) and bool(ci["cleared"]), "clearing: felled cell is buildable grass %s" % ci)
	_check(int(rs.get("forest_updates", 0)) > 0, "clearing: per-chunk forest rebuild ran")
	for src in st["noise_sources"]:
		_check(str(src["kind"]) != "clearing", "clearing: silent when the queue is empty")
	# For comparison: a pole in the forest clears its cell the old way (full tree rebuild).
	var f := _find_forest(w, 1, true)
	if f.x >= 0 and w.place("pole", f, 0):
		w.debug_advance(0.1)
	var rs2: Dictionary = w.debug_render_stats()
	print("clearing: 132 cells felled, +%d materials, forest rebuild %d us (%d cells, %d chunks, %d rebuilds); full tree rebuild %d us" % [
		done[0][1] if done.size() > 0 else 0, rs.get("forest_usec", -1), rs.get("forest_cells", -1),
		rs.get("forest_chunks", -1), rs.get("forest_updates", -1), rs2.get("trees_usec", -1)])


# ---------------------------------------------------------------- trenches

const STATE_KEYS_TRENCH := ["trench_queued", "trenches_dug", "trench_trapped", "trench_working"]


# Top-left of the nearest w x h block where every cell may take a trench (can_mark_trench counts all).
func _find_open(w: Node3D, sw: int, sh: int) -> Vector2i:
	var cp: Vector2i = w.get_command_post_cell()
	for r in range(14, 140, 3):
		for dy in range(-r, r + 1, 3):
			for dx in [-r, r]:
				for p in [Vector2i(cp.x + dx, cp.y + dy), Vector2i(cp.x + dy, cp.y + dx)]:
					if int(w.can_mark_trench(p, p + Vector2i(sw - 1, sh - 1))["count"]) == sw * sh:
						return p
	return Vector2i(-1, -1)


func _trenches(w: Node3D) -> void:
	var dug := []
	w.connect("trench_dug", func(cells): dug.append(cells))
	w.new_game(7171)
	w.debug_set_supply_line(false)
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_TRENCH:
		_check(st.has(k), "get_state() has %s" % k)
	_check(w.can_mark_trench(Vector2i(0, 0), Vector2i(12, 0))["reason"] == "ERR_TRENCH_TOO_LARGE", "trench: 13 wide refused")
	_check(w.can_mark_trench(Vector2i(-50, -50), Vector2i(-40, -40))["reason"] == "ERR_OFF_MAP", "trench: off the map refused")
	_check(w.mark_trench(Vector2i(-2147483648, 0), Vector2i(2147483647, 0)) == 0, "trench: hostile rectangle refused")
	var a := _find_open(w, 8, 1)
	_check(a.x >= 0, "trench: an 8x1 open strip near the post")
	if a.x < 0:
		return
	var b := a + Vector2i(7, 0)
	var chk: Dictionary = w.can_mark_trench(a, b)
	_check(chk["ok"] and int(chk["count"]) == 8 and int(chk["cost"]) == 24 and float(chk["eta"]) > 0.0, "trench: preview %s" % chk)
	var m0: int = w.get_state()["materials"]
	_check(w.mark_trench(a, b) == 8, "trench: 8 cells marked")
	_check(int(w.get_state()["materials"]) == m0 - 24, "trench: paid at order")
	_check(w.get_trenches().size() == 8 and int(w.get_state()["trench_queued"]) == 8, "trench: queue of 8")
	var ci: Dictionary = w.get_cell_info(a)
	_check(bool(ci["trench"]) and not bool(ci["buildable"]), "trench: cell info shows the mark, not buildable %s" % ci)
	_check(not bool(w.can_place("pole", a, 0)["valid"]), "trench: no building on a marked cell")
	w.debug_advance(1.0)
	st = w.get_state()
	var noisy := false
	for src in st["noise_sources"]:
		noisy = noisy or str(src["kind"]) == "trenching"
	_check(noisy and int(st["trench_working"]) > 0, "trench: crew digging, noise source %s" % [st["noise_sources"]])
	w.debug_advance(20.0)
	st = w.get_state()
	_check(int(st["trench_queued"]) == 0 and int(st["trenches_dug"]) == 8, "trench: all dug (%d left, %d dug)" % [st["trench_queued"], st["trenches_dug"]])
	_check(dug.size() == 1 and int(dug[0]) == 8, "trench_dug signal %s" % [dug])
	ci = w.get_cell_info(a)
	_check(bool(ci["trench_dug"]) and int(ci["trench_fill"]) == 0 and not bool(ci["trench_bridged"]), "trench: dug cell info %s" % ci)
	var codes := 0
	for v in w.get_trenches():
		codes += 1 if (v & 15) == 3 else 0
	_check(codes == 8, "trench: get_trenches has 8 empty dug cells")
	# Fill the strip in again: free, the ground is buildable.
	var m1: int = w.get_state()["materials"]
	_check(w.cancel_trench(a, b) == 8, "trench: filled in")
	_check(int(w.get_state()["materials"]) == m1 and int(w.get_state()["trenches_dug"]) == 0, "trench: fill-in is free")
	_check(bool(w.get_cell_info(a)["buildable"]), "trench: ground buildable again")
	w.debug_advance(0.2)  # the renderer syncs on the version change
	print("trench: 8 cells dug and filled in again")


# What CI writes (tools/write_build_info.py) is what the game reads; bad files fall back to a dev build.
func _build_info(w: Node3D) -> void:
	_check(ProjectSettings.get_setting("application/config/version") == w.get_version(), "project.godot version = VERSION")
	var ok: Dictionary = BuildInfo.parse('{"version":"1.2.3-test.45","channel":"test","build":45,"commit":"abc","date":"2026-12-26"}', "9.9.9")
	_check(ok == {"version": "1.2.3-test.45", "channel": "test", "build": 45, "commit": "abc", "date": "2026-12-26"}, "build info parsed")
	var dev := {"version": "9.9.9", "channel": "development", "build": 0, "commit": "", "date": ""}
	for bad in ["", "not json", "[1]", '{"channel":"test"}']:
		_check(BuildInfo.parse(bad, "9.9.9") == dev, "bad build info ignored: " + bad)
	_check(BuildInfo.parse('{"version":"1.0.0","channel":"nightly"}', "")["channel"] == "development", "unknown channel = development")


# Which release the updater offers, from a list shaped like GitHub's.
func _updater() -> void:
	var U: GDScript = load("res://autoload/updater.gd")
	var pre := "https://example.test/dl/"
	var rel := func(tag: String, over := {}, asset_over := {}) -> Dictionary:
		var file := "DeadPerimeter-Setup-%s.exe" % tag.trim_prefix("v")
		var asset := {"name": file, "digest": "sha256:" + "ab".repeat(32), "size": 5.0, "browser_download_url": pre + tag + "/" + file}
		asset.merge(asset_over, true)
		var r := {"tag_name": tag, "draft": false, "prerelease": tag.contains("-test."), "published_at": "2026-12-26T10:00:00Z", "assets": [asset]}
		r.merge(over, true)
		return r
	var list := [rel.call("v0.5.0-test.9"), rel.call("v0.5.0-test.10"), rel.call("v0.5.0"), rel.call("v0.10.0"), rel.call("v0.9.0"), rel.call("nightly"), 7]
	_check(U.pick_release(list, "test", pre).get("version") == "0.5.0-test.10", "updater: newest test build")
	_check(U.pick_release(list, "production", pre).get("version") == "0.10.0", "updater: newest production build")
	_check(U.pick_release([], "test", pre).is_empty() and U.pick_release({}, "test", pre).is_empty(), "updater: no releases")
	for bad: Dictionary in [rel.call("v1.0.0", {"draft": true}), rel.call("v1.0.0", {"prerelease": true}), rel.call("v1.0.0", {"assets": []}),
			rel.call("v1.0.0", {}, {"digest": null}), rel.call("v1.0.0", {}, {"digest": "sha256:12"}), rel.call("v1.0.0", {}, {"size": 0.0}),
			rel.call("v1.0.0", {}, {"browser_download_url": "https://evil.test/x.exe"}), rel.call("v1.0.0/../x")]:
		_check(U.pick_release([bad], "production", pre).is_empty(), "updater: refused " + str(bad))
	var test_9 := {"version": "0.5.0-test.9", "channel": "test"}
	_check(U.is_update({"version": "0.5.0-test.10", "channel": "test"}, test_9), "updater: newer test build")
	_check(not U.is_update(test_9, test_9), "updater: same build is no update")
	_check(not U.is_update({"version": "0.5.0-test.8", "channel": "test"}, test_9), "updater: older build is no update")
	_check(U.is_update({"version": "0.4.0", "channel": "production"}, test_9), "updater: other channel is a switch")


# `n` free cells in a row (x direction), near the command post.
# ---------------------------------------------------------------- part 6: vehicles and roads (step 3f)

const STATE_KEYS_3F := ["vehicles", "vehicles_out", "convoy_queue", "road_cells"]
const VEHICLE_KEYS_3F := ["id", "kind", "name", "x", "y", "pos", "yaw", "hp", "hp_max", "order", "order_points", "state",
	"speed", "lights", "crew", "squad_aboard", "turret_yaw", "turret_pitch", "firing", "ammo_ok", "fuel_ok"]


# Coal plant and the old high-voltage line: state, switch and alerts (item 3 of the remaining content).
func _plant(w: Node3D) -> void:
	var ev := {}
	w.connect("coal_plant_taken", func(_x, _y): ev["taken"] = true)
	w.connect("pylon_repaired", func(left, _x, _y): ev["left"] = left)
	w.new_game(4242)
	var p: Dictionary = w.get_coal_plant()
	for k in ["pos", "x", "y", "held", "started", "on", "connected", "kw", "kw_max", "start_cost", "dead", "contested", "claim", "pylons", "pylons_down", "reason"]:
		_check(p.has(k), "plant: has %s" % k)
	if not p.has("reason"):
		return
	_check(not p["held"] and int(p["dead"]) > 0 and p["reason"] == "ERR_NOT_RESEARCHED", "plant: held by the dead at the start %s" % p)
	var line: Array = w.get_old_pylons()
	var down: Array = line.filter(func(o): return not o["standing"])
	_check(line.size() == int(p["pylons"]) and down.size() == int(p["pylons_down"]) and down.size() > 0, "plant: line %s" % [line])
	_check(not w.set_coal_plant(true), "plant: cannot be started yet")
	w.debug_complete_research("grid_repair")
	w.debug_complete_research("coal_power")
	w.debug_add_materials(1000)
	w.debug_spawn_vehicle("mrap", down[0]["pos"] + Vector3(5, 0, 0))
	w.debug_advance(14.0)
	_check(int(ev.get("left", -1)) == down.size() - 1, "plant: pylon repaired %s" % ev)
	w.debug_take_plant()
	p = w.get_coal_plant()
	_check(p["held"] and int(p["pylons_down"]) == 0 and p["reason"] == "", "plant: ours %s" % p)
	_check(w.set_coal_plant(true) and w.get_coal_plant()["on"], "plant: started")
	w.debug_advance(1.0)
	var noisy := false
	for src in w.get_state()["noise_sources"]:
		noisy = noisy or src["kind"] == "coal_plant"
	var listed := false
	for src in w.get_state()["power_sources"]:
		listed = listed or src["kind"] == "coal_plant"
	_check(noisy and listed, "plant: noise and power source listed")
	_check(w.get_power_links().size() >= line.size(), "plant: the line is linked %d" % w.get_power_links().size())
	print("plant: %d pylons, %d were down, %s" % [line.size(), down.size(), w.get_coal_plant()])


# Petrol stations: listed, a tanker next to one claims it and starts its run (item 2 of the remaining content).
func _petrol(w: Node3D) -> void:
	var ev := {}
	w.connect("station_claimed", func(id, _x, _y): ev["claimed"] = id)
	w.new_game(4242)
	var list: Array = w.get_petrol_stations()
	_check(list.size() >= 2, "petrol: stations on the map %d" % list.size())
	if list.is_empty():
		return
	var s: Dictionary = list[0]
	for k in ["id", "pos", "x", "y", "fuel", "fuel_max", "claimed", "contested", "claim", "tankers"]:
		_check(s.has(k), "petrol: station has %s" % k)
	_check(float(s["fuel"]) >= 800.0 and float(s["fuel"]) <= 1400.0 and not s["claimed"], "petrol: full and unclaimed %s" % s)
	_check(w.debug_spawn_vehicle("fuel_tanker", s["pos"]) >= 0, "petrol: tanker spawned")
	var v: Dictionary = w.get_vehicles()[-1]
	_check(v["kind"] == "fuel_tanker" and float(v["load"]) == 0.0 and float(v["load_max"]) == 100.0, "petrol: tanker fields %s" % v)
	var at := Vector2(s["x"], s["y"])
	_check(not w.check_vehicle_order(v["id"], "fuel_run", Vector2(NAN, 0), at)["ok"], "petrol: no station at NaN")
	_check(w.order_vehicle(v["id"], "fuel_run", at, at), "petrol: run ordered")
	w.debug_advance(50.0)
	v = w.get_vehicles()[-1]
	s = w.get_petrol_stations()[0]
	_check(ev.get("claimed", -1) == 0 and s["claimed"], "petrol: claimed by the tanker %s" % s)
	_check(v["order"] == "fuel_run" and float(v["load"]) > 0.0 and float(s["fuel"]) < float(s["fuel_max"]), "petrol: filling up %s" % v)
	print("petrol: %d stations, %.0f L in the tanker, leg %s" % [list.size(), v["load"], v["leg"]])


# Creative mode: everything unlocked, hordes on order, no game over.
func _creative(w: Node3D) -> void:
	w.new_game(4242)
	_check(w.creative_horde(100) == 0 and not w.get_state()["creative"], "creative: off in a normal game")
	w.set_creative(true)
	w.debug_advance(1.0)
	var st: Dictionary = w.get_state()
	_check(st["creative"] and not st["hordes_on"] and st["next_horde_estimate"] == 0, "creative: on, hordes off")
	_check(st["ammo"] == st["ammo_cap"] and st["fuel"] > st["fuel_cap"] - 1.0, "creative: stocks full")
	for n in w.get_research_tree():
		if n["state"] != "done":
			_check(false, "creative: %s is not researched" % n["id"])
	_check(w.creative_horde(300) == 300, "creative: a horde of 300")
	w.debug_advance(2.0)
	_check(w.get_state()["zombies_alive"] > 0, "creative: they are on their way")
	_check(w.creative_clear_dead() == 300, "creative: and gone again")
	w.skip_to_night()
	w.debug_advance(2.0)
	_check(w.get_state()["is_night"] and w.get_state()["horde_remaining"] == 0, "creative: a quiet night")
	w.skip_to_day()
	w.debug_advance(1.0)
	_check(not w.get_state()["is_night"] and w.get_state()["day"] == 2, "creative: day 2")
	w.set_creative_hordes(true)
	_check(w.get_state()["hordes_on"] and w.get_state()["next_horde_estimate"] > 0, "creative: hordes on")
	w.new_game(4242)
	_check(not w.get_state()["creative"], "creative: a new game starts normal")


# Quiet outposts: the kit truck unfolds, is up after a minute, packs up for another order (item 4).
func _outpost(w: Node3D) -> void:
	var ev := {}
	w.connect("outpost_up", func(id, _x, _y): ev["up"] = id)
	w.new_game(4242)
	var cp: Vector3 = w.cell_to_world(w.get_command_post_cell())
	var id := -1
	var at := Vector2.ZERO
	for i in 24:  # a spot 90 m out that can be driven to
		at = Vector2(cp.x, cp.z) + Vector2.from_angle(TAU * i / 24.0) * 90.0
		id = w.debug_spawn_vehicle("outpost_kit", Vector3(at.x, 0, at.y))
		if w.check_vehicle_order(id, "deploy", at, at)["ok"]:
			break
	_check(w.check_vehicle_order(id, "deploy", Vector2(cp.x, cp.z), at)["reason"] == "ERR_NEAR_BASE", "outpost: not next to the post")
	_check(w.order_vehicle(id, "deploy", at, at), "outpost: deploy ordered")
	w.debug_advance(80.0)
	var v: Dictionary = w.get_vehicles()[-1]
	for k in ["post", "post_up", "post_next", "radar_range", "notice_range", "hunters"]:
		_check(v.has(k), "outpost: vehicle has %s" % k)
	_check(ev.get("up", -1) == id and v["post"] == "up" and v["order"] == "deploy" and not v["engine"], "outpost: up %s" % v)
	_check(w.order_vehicle(id, "return", at, at), "outpost: called back")
	w.debug_advance(10.0)
	v = w.get_vehicles()[-1]
	_check(v["post"] == "pack" and v["post_next"] == "return", "outpost: packing up %s" % v)
	w.debug_advance(25.0)
	_check(w.get_vehicles()[-1]["post"] == "" and w.get_vehicles()[-1]["order"] == "return", "outpost: on its way home")
	print("outpost: up at %s, radar %.0f m, found from %.0f m" % [at, v["radar_range"], v["notice_range"]])


func _vehicles(w: Node3D) -> void:
	var ve := {}
	w.connect("vehicle_arrived", func(id): ve["arrived"] = id)
	w.connect("vehicle_lost", func(id, _name): ve["lost"] = id)
	w.connect("vehicle_order_done", func(id, order): ve["done"] = [id, order])
	w.new_game(5151)
	var cp: Vector2i = w.get_command_post_cell()
	var st: Dictionary = w.get_state()
	for k in STATE_KEYS_3F:
		_check(st.has(k), "get_state() has %s" % k)
	w.debug_add_materials(20000)
	var locked: Dictionary = w.can_place_road(cp + Vector2i(0, 8), cp + Vector2i(4, 8), "road")
	_check(locked["reason"] == "ERR_NOT_RESEARCHED" and locked.get("requires", "") == "paved_roads", "road locked %s" % locked)
	for id in ["motor_pool", "paved_roads"]:
		w.debug_complete_research(id)
	# A 6-cell path strip, then a garage next to it (can_place checks the road access).
	var r := _find_row(w, cp + Vector2i(0, 8), 6)
	_check(r.x >= 0, "free strip for a path")
	var chk: Dictionary = w.can_place_road(r, r + Vector2i(5, 0), "path")
	_check(chk["ok"] and chk["count"] == 6 and chk["cells"].size() == 6, "path preview %s" % chk)
	var v0: int = w.get_roads_version()
	_check(w.place_road(r, r + Vector2i(5, 0), "path") == 6, "path laid")
	_check(w.get_roads_version() != v0 and w.get_roads()[r.y * w.get_map_size().x + r.x] == 1, "roads grid updated")
	_check(w.get_cell_info(r)["road"] == "path", "cell info road %s" % w.get_cell_info(r).get("road"))
	_check(w.get_state()["road_cells"] == 6, "road_cells 6")
	_check(not w.can_place("pole", r, 0)["valid"] and w.can_place("pole", r, 0)["reason"] == "ERR_ROAD", "ERR_ROAD on a path")
	var g := _find_free(w, "garage", 0, r, 1)
	_check(g.x >= 0 and w.place("garage", g, 0), "garage placed at %s" % g)
	var far := _find_free(w, "garage", 0, cp, 30)
	_check(far.x < 0 or w.can_place("garage", cp + Vector2i(40, 40), 0)["reason"] in ["ERR_NO_ROAD_ACCESS", "ERR_NO_EXIT", "ERR_NOT_BUILDABLE", "ERR_OCCUPIED", "ERR_OFF_MAP"], "garage away from roads refused")
	w.debug_advance(1.0)
	var ginfo: Dictionary = w.get_cell_info(g)
	_check(ginfo.has("bays") and ginfo["bays"].size() == 2 and ginfo["bays"][0]["vehicle"] == -1, "garage bays %s" % [ginfo.get("bays")])
	# Requisition entries for the six vehicles.
	var reqs: Array = w.get_requisitions()
	var mrap_req: Array = reqs.filter(func(q): return q["id"] == "mrap")
	_check(reqs.size() == 10 and mrap_req.size() == 1 and mrap_req[0]["crew"] == 3 and mrap_req[0]["bay"] == "M", "vehicle requisitions %s" % [mrap_req])
	# A debug MRAP on the path: move order, then return to its garage bay.
	var at: Vector3 = w.cell_to_world(r + Vector2i(2, 0))
	var id: int = w.debug_spawn_vehicle("mrap", at)
	_check(id > 0, "debug vehicle spawned")
	var vs: Array = w.get_vehicles()
	_check(vs.size() == 1, "get_vehicles %s" % [vs])
	if vs.is_empty():
		return
	for k in VEHICLE_KEYS_3F:
		_check(vs[0].has(k), "vehicle has %s" % k)
	var target := Vector2(at.x + 16.0, at.z)
	var oc: Dictionary = w.check_vehicle_order(id, "move", target)
	print("vehicle move check: ", oc["reason"], " route ", oc["route"].size())
	if oc["ok"]:
		_check(w.order_vehicle(id, "move", target), "order_vehicle move")
		w.debug_advance(6.0)
		var v1: Dictionary = w.get_vehicles()[0]
		_check(Vector2(v1["x"], v1["y"]).distance_to(Vector2(at.x, at.z)) > 3.0, "vehicle drove %s" % v1["pos"])
	_check(w.check_vehicle_order(id, "load", Vector2(99, 0))["reason"] == "ERR_NOT_APC", "load needs an APC")
	_check(w.check_vehicle_order(999, "move", target)["reason"] == "ERR_UNKNOWN_VEHICLE", "unknown vehicle")
	_check(w.set_vehicle_lights(id, true) and w.get_vehicles()[0]["lights"], "headlights on")
	_check(w.order_vehicle(id, "return"), "order_vehicle return")
	for i in 30:
		w.debug_advance(1.0)
		if w.get_vehicles()[0]["in_bay"]:
			break
	var v2: Dictionary = w.get_vehicles()[0]
	print("vehicles: %s order %s state %s in_bay %s bay %d signals %s" % [v2["name"], v2["order"], v2["state"], v2["in_bay"], v2["bay"], ve])
	_check(v2["in_bay"] and v2["state"] == "parked", "vehicle parked in its bay")
	_check(w.get_cell_info(g)["bays"].any(func(b): return b["vehicle"] == id), "bay lists the vehicle")
	_check(w.get_state()["vehicles"] == 1, "state vehicles 1")
	# Playtest: a vehicle gate (3 cells, anchor = middle cell, rotation 0 along x / 2 along z).
	var vg := _find_free(w, "vehicle_gate", 2, cp, 6)
	_check(vg.x >= 0 and w.place("vehicle_gate", vg, 2), "vehicle gate placed at %s" % vg)
	var vgi: Dictionary = w.get_cell_info(vg + Vector2i(0, 1))
	_check(vgi.get("kind", "") == "vehicle_gate" and vgi.get("structure", "") == "vehicle_gate" and vgi.get("axis", "") == "z"
			and vgi.get("anchor", Vector2i(-1, -1)) == vg and float(vgi.get("open", -1.0)) == 0.0, "vehicle gate cell info %s" % vgi)
	_check(w.toggle_gate(vg + Vector2i(0, -1)), "vehicle gate opens")
	w.debug_advance(2.0)
	_check(float(w.get_cell_info(vg)["open"]) > 0.99, "vehicle gate open %s" % w.get_cell_info(vg).get("open"))
	_check(w.get_vehicles()[0].has("wide") and not w.get_vehicles()[0]["wide"], "MRAP is not wide")
	_check(w.get_cell_info(g).has("apron"), "garage cell info lists its apron")
	_check(tr("ERR_NO_EXIT") != "ERR_NO_EXIT" and tr("ERR_GATE_TOO_NARROW") != "ERR_GATE_TOO_NARROW" and tr("ERR_STEEP") != "ERR_STEEP" and tr("ERR_BLOCKS_EXIT") != "ERR_BLOCKS_EXIT", "playtest reason strings")


# ---------------------------------------------------------------- settings.cfg (SecPiet, 3e)

## settings.cfg is parsed from text: constructor calls (ConfigFile would build Objects / load
## Resources, i.e. run a script named in the file) are refused, wrong types fall back to defaults.
## The research panel keeps its size however long the tree is, and the wheel scrolls to its end.
func _research_panel(w: Node3D) -> void:
	w.new_game(778)
	var box := Control.new()
	box.size = Vector2(1872, 976)  # what the HUD gives the panel at 1920x1080
	root.add_child(box)
	var p: PanelContainer = load("res://ui/research_panel.gd").new()
	p.world = w
	p.set_anchors_preset(Control.PRESET_FULL_RECT)
	box.add_child(p)
	p.refresh(w.get_state())
	p.show_node("phased_array")
	for i in 4:
		await process_frame
	_check(p.size == box.size, "research panel fits its frame, got %s" % p.size)
	var sc: ScrollContainer = p._scroll
	var card: Control = p._cards["phased_array"].button
	_check(sc.get_global_rect().encloses(card.get_global_rect()), "opening on a node scrolls to it")
	sc.scroll_vertical = 0
	var at := sc.get_global_rect().get_center()
	for i in 60:
		var e := InputEventMouseButton.new()
		e.button_index = MOUSE_BUTTON_WHEEL_DOWN
		e.pressed = true
		e.position = at
		e.global_position = at
		root.push_input(e, true)
	for i in 2:
		await process_frame
	var bar := sc.get_v_scroll_bar()
	_check(sc.scroll_vertical > 0 and sc.scroll_vertical >= int(bar.max_value - bar.page) - 1,
			"wheel scrolls the research tree to its end (%d)" % sc.scroll_vertical)
	box.queue_free()


func _settings_file() -> void:
	var S = load("res://autoload/settings.gd").new()  # not in the tree: _ready() / user:// untouched
	_check(not S.load_text(""), "settings: empty file ignored")
	_check(S.load_text('[general]\nlocale="nl"\n[game]\nfog_of_war=false\n'), "settings: plain file loads")
	_check(S.locale == "nl" and S.fog_of_war == false, "settings: plain values read")
	S.fog_of_war = true
	var evil := '[game]\nfog_of_war=Object(RefCounted,"script":Resource("user://x.gd"))\n'
	_check(not S.load_text(evil), "settings: Object(...) refused")
	_check(not S.load_text('[game]\nfog_of_war=Resource ("res://icon.svg")\n'), "settings: Resource (...) refused")
	_check(not S.load_text('[game]\nfog_of_war=Object ;.\n(RefCounted)\n'), "settings: comment before ( refused")
	_check(S.fog_of_war == true and S.locale == "nl", "settings: refused file changes nothing")
	_check(S.load_text('[general]\nlocale=["x"]\n[game]\nfog_of_war="abc"\n[controls]\nedge_scroll=0\n'),
			"settings: wrong types still load")
	_check(S.fog_of_war == true and S.edge_scroll == false and S.locale in ["en", "nl"], "settings: wrong types fall back")
	_check(S.load_text('[graphics]\nquality=3\n') and S.graphics_quality == 3, "settings: graphics quality reads")
	_check(S.load_text('[graphics]\nquality=9\n') and S.graphics_quality == 3, "settings: graphics quality clamped")
	_check(S.load_text('[graphics]\nquality="high"\n') and S.graphics_quality == 2, "settings: graphics quality falls back")
	S.free()


## Sound volumes: default 80 %, clamped to 0..100, wrong types fall back.
func _settings_audio() -> void:
	var S = load("res://autoload/settings.gd").new()
	_check(S.load_text('[general]\nlocale="en"\n') and S.volume_master == 80 and S.volume_effects == 80,
			"settings: volume default 80")
	_check(S.load_text('[audio]\nmaster=35\neffects=0\n') and S.volume_master == 35 and S.volume_effects == 0,
			"settings: volume reads")
	_check(S.load_text('[audio]\nmaster=250\neffects=-4\n') and S.volume_master == 100 and S.volume_effects == 0,
			"settings: volume clamped")
	_check(S.load_text('[audio]\nmaster="loud"\n') and S.volume_master == 80, "settings: volume falls back")
	S.free()


func _find_row(w: Node3D, from: Vector2i, n: int) -> Vector2i:
	for r in range(5, 40):
		for dy in range(-r, r + 1):
			for dx in range(-r, r + 1):
				if absi(dx) != r and absi(dy) != r:
					continue
				var c := from + Vector2i(dx, dy)
				var ok := true
				for i in n:
					for oy in range(-1, 2):
						if not w.can_place("pole", c + Vector2i(i, oy), 0)["valid"]:
							ok = false
				if ok:
					return c
	return Vector2i(-1, -1)


# First anchor (spiral out from `from`, at least `min_r` cells away) where `kind` can be placed.
func _find_free(w: Node3D, kind: String, rot: int, from: Vector2i, min_r: int) -> Vector2i:
	for r in range(min_r, 40):
		for dy in range(-r, r + 1):
			for dx in range(-r, r + 1):
				if absi(dx) != r and absi(dy) != r:
					continue
				var c := from + Vector2i(dx, dy)
				if w.can_place(kind, c, rot)["valid"]:
					return c
	return Vector2i(-1, -1)


func _find_near(w: Node3D, kind: String, rect_at: Vector2i, rect_size: int) -> Vector2i:
	for c in [rect_at + Vector2i(rect_size, 0), rect_at + Vector2i(-2, 0), rect_at + Vector2i(0, rect_size),
			rect_at + Vector2i(0, -2), rect_at + Vector2i(rect_size, 1), rect_at + Vector2i(1, rect_size)]:
		if w.can_place(kind, c, 0)["valid"]:
			return c
	return Vector2i(-1, -1)


# `n` free cells in a row (x direction), near the command post.
func _find_strip(w: Node3D, from: Vector2i, n: int) -> Vector2i:
	for r in range(4, 40):
		for dy in range(-r, r + 1):
			for dx in range(-r, r + 1):
				if absi(dx) != r and absi(dy) != r:
					continue
				var c := from + Vector2i(dx, dy)
				var ok := true
				for i in n:
					if not w.can_place("battery", c + Vector2i(i, 0), 0)["valid"]:
						ok = false
						break
				if ok:
					return c
	return Vector2i(-1, -1)


func _fmt_econ(s: Dictionary) -> String:
	return "day %d %s food %.1f/%.0f (%+.2f/h) water %.1f/%.0f (%+.2f/h) morale %.1f survivors %d/%d idle %d wind %.2f battery %.1f/%.0f gens %d power %.1f/%.1f kW materials %d" % [
		s["day"], s["clock"], s["food"], s["food_cap"], s["food_rate"], s["water"], s["water_cap"], s["water_rate"],
		s["morale"], s["survivors"], s["survivors_max_housing"], s["idle"], s["wind"], s["battery"], s["battery_capacity"],
		s["generators_running"], s["power_produced"], s["power_demand"], s["materials"]]


func _count(sig: String) -> void:
	_signals[sig] = _signals.get(sig, 0) + 1


func _check(ok: bool, what: String) -> void:
	if not ok:
		_errors.append(what)


func _fmt(s: Dictionary) -> String:
	return "day %d %s night=%s zombies=%d killed=%d ammo=%d noise=%.1f fuel=%.1f power=%.0f/%.0f kW breached=%d repairing=%d horde_est=%d game_over=%s" % [
		s["day"], s["clock"], s["is_night"], s["zombies_alive"], s["zombies_killed"], s["ammo"], s["noise"],
		s["fuel"], s["power_produced"], s["power_demand"], s["walls_breached"], s["repairing"], s["next_horde_estimate"], s["game_over"]]
