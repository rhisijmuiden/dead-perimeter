extends Node
## Settings autoload: language, accessibility flags and the seed hand-off between
## the main menu and the game scene. Persists to user://settings.cfg.

signal locale_changed(locale: String)
signal graphics_quality_changed(quality: int)
signal volume_changed
signal update_channel_changed

const PATH := "user://settings.cfg"
const LOCALES := ["en", "nl"]
const UPDATE_CHANNELS := [BuildInfo.CHANNEL_PRODUCTION, BuildInfo.CHANNEL_TEST]

var locale := "en"
## Turns off pulses and slide-ins (BRAND.md §7.9). No UI yet; edit settings.cfg.
var reduce_motion := false
## Edge-scroll the camera when the mouse touches the window border.
var edge_scroll := true

## Fog of war for the dead (step 3e), set on the New-game screen; default on.
var fog_of_war := true

## Game mode on the New-game screen: false = Survival (default), true = Creative.
var creative := false

## Graphics preset: 0 Low, 1 Medium, 2 High (default, tuned for 1080p on an RTX 3060), 3 Ultra.
## Applied by game.gd through DPWorld.set_graphics_quality().
const GRAPHICS_DEFAULT := 2
var graphics_quality := GRAPHICS_DEFAULT

## Sound volume in percent (0..100); the Sfx autoload applies it to the audio buses.
const VOLUME_DEFAULT := 80
var volume_master := VOLUME_DEFAULT
var volume_effects := VOLUME_DEFAULT

## Which releases the updater looks at. Until the player picks one: the channel of this build.
var update_channel := _default_channel()

## Seed for the next game. -1 = pick a random one.
var pending_seed := -1
## Seed of the game that is running, for "Restart".
var current_seed := 0

var _cfg := ConfigFile.new()


func _ready() -> void:
	var text := FileAccess.get_file_as_string(PATH) if FileAccess.file_exists(PATH) else ""
	if not load_text(text):
		locale = _system_locale()
	if locale not in LOCALES:
		locale = "en"
	TranslationServer.set_locale(locale)


## Reads settings from the text of a settings.cfg. Returns false (and changes nothing) for an
## empty, unparsable or unsafe file. Unsafe = any "(" at all: ConfigFile would build the Objects /
## load the Resources a constructor call names, so a hand-edited or shared settings.cfg could run a
## script (`Object(RefCounted, "script": Resource(...))`). Matching `Name(` is not enough: the parser
## skips `;` comments between the name and the parenthesis. Ours only ever holds plain bools, ints
## and strings. Values of the wrong type fall back to the default instead of stopping _ready().
func load_text(text: String) -> bool:
	if text.strip_edges().is_empty():
		return false
	if text.contains("("):
		push_warning("settings.cfg ignored: it contains a constructor call")
		return false
	var cfg := ConfigFile.new()
	if cfg.parse(text) != OK:
		return false
	_cfg = cfg
	var loc: Variant = cfg.get_value("general", "locale", "")
	locale = loc if loc is String and loc in LOCALES else _system_locale()
	reduce_motion = _cfg_bool(cfg, "accessibility", "reduce_motion", false)
	edge_scroll = _cfg_bool(cfg, "controls", "edge_scroll", true)
	fog_of_war = _cfg_bool(cfg, "game", "fog_of_war", true)
	# The test option "unlimited points" became Creative mode: whoever had it on starts there.
	creative = _cfg_bool(cfg, "game", "creative", _cfg_bool(cfg, "game", "unlimited_points", false))
	graphics_quality = _cfg_int(cfg, "graphics", "quality", GRAPHICS_DEFAULT, 0, 3)
	volume_master = _cfg_int(cfg, "audio", "master", VOLUME_DEFAULT, 0, 100)
	volume_effects = _cfg_int(cfg, "audio", "effects", VOLUME_DEFAULT, 0, 100)
	var channel: Variant = cfg.get_value("updates", "channel", "")
	update_channel = channel if channel is String and channel in UPDATE_CHANNELS else _default_channel()
	return true


static func _cfg_bool(cfg: ConfigFile, section: String, key: String, default: bool) -> bool:
	var v: Variant = cfg.get_value(section, key, default)
	if v is bool:
		return v
	if v is int:
		return v != 0
	return default


static func _cfg_int(cfg: ConfigFile, section: String, key: String, default: int, lo: int, hi: int) -> int:
	var v: Variant = cfg.get_value(section, key, default)
	if v is int or v is float:
		return clampi(int(v), lo, hi)
	return default


func set_graphics_quality(value: int) -> void:
	value = clampi(value, 0, 3)
	if value == graphics_quality:
		return
	graphics_quality = value
	save()
	graphics_quality_changed.emit(graphics_quality)


func set_volume_master(value: int) -> void:
	value = clampi(value, 0, 100)
	if value == volume_master:
		return
	volume_master = value
	save()
	volume_changed.emit()


func set_volume_effects(value: int) -> void:
	value = clampi(value, 0, 100)
	if value == volume_effects:
		return
	volume_effects = value
	save()
	volume_changed.emit()


func set_update_channel(value: String) -> void:
	if value not in UPDATE_CHANNELS or value == update_channel:
		return
	update_channel = value
	save()
	update_channel_changed.emit()


static func _default_channel() -> String:
	var own: String = BuildInfo.current()["channel"]
	return own if own in UPDATE_CHANNELS else BuildInfo.CHANNEL_PRODUCTION


func set_locale(value: String) -> void:
	if value not in LOCALES or value == locale:
		return
	locale = value
	TranslationServer.set_locale(locale)
	save()
	locale_changed.emit(locale)


func save() -> void:
	_cfg.set_value("general", "locale", locale)
	_cfg.set_value("accessibility", "reduce_motion", reduce_motion)
	_cfg.set_value("controls", "edge_scroll", edge_scroll)
	_cfg.set_value("game", "fog_of_war", fog_of_war)
	_cfg.set_value("game", "creative", creative)
	_cfg.set_value("graphics", "quality", graphics_quality)
	_cfg.set_value("audio", "master", volume_master)
	_cfg.set_value("audio", "effects", volume_effects)
	# Not written while it is the default, so installing the other channel by hand switches along.
	if update_channel != _default_channel():
		_cfg.set_value("updates", "channel", update_channel)
	elif _cfg.has_section_key("updates", "channel"):
		_cfg.erase_section_key("updates", "channel")
	_cfg.save(PATH)


func _system_locale() -> String:
	return "nl" if OS.get_locale_language() == "nl" else "en"


# --- Locale-aware number formatting (BRAND.md §7.8: 1,240 vs 1.240) ---------

func fmt_int(value: int) -> String:
	var sep := "." if locale == "nl" else ","
	var neg := value < 0
	var digits := str(absi(value))
	var out := ""
	while digits.length() > 3:
		out = sep + digits.right(3) + out
		digits = digits.left(digits.length() - 3)
	out = digits + out
	return ("−" if neg else "") + out


func fmt_float(value: float, decimals: int = 1) -> String:
	var s := String.num(value, decimals)
	if decimals > 0 and s.find(".") == -1:
		s += "." + "0".repeat(decimals)
	if locale == "nl":
		s = s.replace(".", ",")
	return s


## ISO date (2026-12-26) as "26 Dec 2026" / "26 dec 2026"; "" for anything that is not a date.
func fmt_date(iso: String) -> String:
	var p := iso.split("-")
	if p.size() != 3 or not (p[0].is_valid_int() and p[1].is_valid_int() and p[2].is_valid_int()):
		return ""
	var months := tr("MONTHS_SHORT").split(" ")
	var m := int(p[1])
	if m < 1 or m > months.size():
		return ""
	return "%d %s %s" % [int(p[2]), months[m - 1], p[0]]
