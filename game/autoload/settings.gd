extends Node
## Settings autoload: language, accessibility flags and the seed hand-off between
## the main menu and the game scene. Persists to user://settings.cfg.

signal locale_changed(locale: String)

const PATH := "user://settings.cfg"
const LOCALES := ["en", "nl"]

var locale := "en"
## Turns off pulses and slide-ins (BRAND.md §7.9). No UI yet; edit settings.cfg.
var reduce_motion := false
## Edge-scroll the camera when the mouse touches the window border.
var edge_scroll := true

## Fog of war for the dead (step 3e), set on the New-game screen; default on.
var fog_of_war := true

## Seed for the next game. -1 = pick a random one.
var pending_seed := -1
## Seed of the game that is running, for "Restart".
var current_seed := 0

var _cfg := ConfigFile.new()


func _ready() -> void:
	if _cfg.load(PATH) == OK:
		locale = str(_cfg.get_value("general", "locale", _system_locale()))
		reduce_motion = bool(_cfg.get_value("accessibility", "reduce_motion", false))
		edge_scroll = bool(_cfg.get_value("controls", "edge_scroll", true))
		fog_of_war = bool(_cfg.get_value("game", "fog_of_war", true))
	else:
		locale = _system_locale()
	if locale not in LOCALES:
		locale = "en"
	TranslationServer.set_locale(locale)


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
