extends Node
## Sfx autoload: the game's sounds (API: docs/ARCHITECTURE.md, "Sfx autoload API").
## Sounds are res://audio/<name>.wav, made by tools/make_sfx.py. Unknown names and headless
## runs are silent no-ops.

const ONE_SHOTS := ["gun_25", "gun_40", "gun_105", "impact_25", "impact_40", "impact_105", "click"]

const VOICES_2D := 12
const VOICES_3D := 16
const PER_NAME := 3          # max copies of one sound at the same time (per pool)
const MIN_GAP_MS := 40       # the same sound within this gap is dropped (salvos)
const UNIT_SIZE := 50.0      # m at which a positional sound plays at full level
const ENGINE_UNIT_SIZE := 60.0
const CABIN_DB := -4.0       # engine drone in the gunner seat
const OUTSIDE_DB := -6.0     # engine drone heard from the ground
const DISTANT_DB := -5.0     # impacts heard from the gunner seat

var _enabled := false
var _streams := {}
var _voices_2d: Array[AudioStreamPlayer] = []
var _voices_3d: Array[AudioStreamPlayer3D] = []
var _last_ms := {}
var _engine_2d: AudioStreamPlayer
var _engine_3d: AudioStreamPlayer3D
var _engine_pos: Variant = null
var _gunner := false


func _ready() -> void:
	process_mode = Node.PROCESS_MODE_ALWAYS
	_add_bus("Effects", "Master")
	var distant := _add_bus("Distant", "Effects")
	if AudioServer.get_bus_effect_count(distant) == 0:
		var lowpass := AudioEffectLowPassFilter.new()
		lowpass.cutoff_hz = 500.0
		AudioServer.add_bus_effect(distant, lowpass)
	_apply_volumes()
	Settings.volume_changed.connect(_apply_volumes)

	_enabled = DisplayServer.get_name() != "headless"
	if not _enabled:
		return
	for name in ONE_SHOTS + ["engine"]:
		var path := "res://audio/%s.wav" % name
		if ResourceLoader.exists(path):
			_streams[name] = load(path)
	for i in VOICES_2D:
		_voices_2d.append(_new_2d())
	for i in VOICES_3D:
		_voices_3d.append(_new_3d(UNIT_SIZE))
	_engine_2d = _new_2d()
	_engine_2d.volume_db = CABIN_DB
	_engine_3d = _new_3d(ENGINE_UNIT_SIZE)
	_engine_3d.volume_db = OUTSIDE_DB
	_engine_2d.stream = _streams.get("engine")
	_engine_3d.stream = _streams.get("engine")
	# Leaving a scene (main menu, restart) must not leave the drone running.
	get_tree().scene_changed.connect(_reset)


## Non-positional one-shot.
func play(name: String, volume_db := 0.0) -> void:
	if _gunner and name.begins_with("impact_"):
		_play_2d(name, volume_db + DISTANT_DB, "Distant")
	else:
		_play_2d(name, volume_db, "Effects")


## Positional one-shot in the running 3D scene. In the gunner seat impacts are not
## positional: they sound distant.
func play_at(name: String, pos: Vector3, volume_db := 0.0) -> void:
	if _gunner and name.begins_with("impact_"):
		play(name, volume_db)
		return
	var p: AudioStreamPlayer3D = _pick(_voices_3d, name)
	if p == null:
		return
	p.global_position = pos
	_start(p, name, volume_db)


## The gunship drone at `pos` (Vector3); null stops it. Cheap to call every frame.
func engine(pos: Variant) -> void:
	_engine_pos = pos if pos is Vector3 else null
	_update_engine()


## In the gunner seat the engine is a loud cabin drone and impacts sound distant.
func set_gunner_mode(on: bool) -> void:
	if on == _gunner:
		return
	_gunner = on
	_update_engine()


func _update_engine() -> void:
	if not _enabled or not _streams.has("engine"):
		return
	var on := _engine_pos != null
	if on and not _gunner:
		_engine_3d.global_position = _engine_pos
	_set_running(_engine_2d, on and _gunner)
	_set_running(_engine_3d, on and not _gunner)


static func _set_running(p: Node, on: bool) -> void:
	if on and not p.playing:
		p.play()
	elif not on and p.playing:
		p.stop()


func _play_2d(name: String, volume_db: float, bus: String) -> void:
	var p: AudioStreamPlayer = _pick(_voices_2d, name)
	if p == null:
		return
	p.bus = bus
	_start(p, name, volume_db)


## The voice to use for `name`, or null to stay silent. At the per-sound cap the oldest copy
## restarts; with a full pool the oldest voice is taken over.
func _pick(pool: Array, name: String) -> Node:
	if not _enabled or not _streams.has(name):
		return null
	var key := "%s/%d" % [name, pool.size()]  # the gap counts per pool
	var now := Time.get_ticks_msec()
	if now - int(_last_ms.get(key, -MIN_GAP_MS)) < MIN_GAP_MS:
		return null
	_last_ms[key] = now
	var free: Node = null
	var oldest: Node = null
	var oldest_same: Node = null
	var same := 0
	for p in pool:
		if not p.playing:
			free = p
			continue
		if oldest == null or p.get_meta("t") < oldest.get_meta("t"):
			oldest = p
		if p.get_meta("name") == name:
			same += 1
			if oldest_same == null or p.get_meta("t") < oldest_same.get_meta("t"):
				oldest_same = p
	if same >= PER_NAME:
		return oldest_same
	return free if free != null else oldest


func _start(p: Node, name: String, volume_db: float) -> void:
	p.set_meta("name", name)
	p.set_meta("t", Time.get_ticks_msec())
	p.stream = _streams[name]
	p.volume_db = volume_db
	p.play()


func _new_2d() -> AudioStreamPlayer:
	var p := AudioStreamPlayer.new()
	p.bus = "Effects"
	add_child(p)
	return p


func _new_3d(unit_size: float) -> AudioStreamPlayer3D:
	var p := AudioStreamPlayer3D.new()
	p.bus = "Effects"
	p.unit_size = unit_size
	p.attenuation_filter_db = -10.0  # default -24 dB muffles everything at map distances
	add_child(p)
	return p


func _reset() -> void:
	_gunner = false
	engine(null)
	for p in _voices_2d:
		p.stop()
	for p in _voices_3d:
		p.stop()


static func _add_bus(bus: String, send: String) -> int:
	var i := AudioServer.get_bus_index(bus)
	if i < 0:
		AudioServer.add_bus()
		i = AudioServer.bus_count - 1
		AudioServer.set_bus_name(i, bus)
		AudioServer.set_bus_send(i, send)
	return i


func _apply_volumes() -> void:
	_set_bus_volume("Master", Settings.volume_master)
	_set_bus_volume("Effects", Settings.volume_effects)


static func _set_bus_volume(bus: String, percent: int) -> void:
	var i := AudioServer.get_bus_index(bus)
	AudioServer.set_bus_mute(i, percent <= 0)
	AudioServer.set_bus_volume_db(i, linear_to_db(maxf(percent, 1.0) / 100.0))
