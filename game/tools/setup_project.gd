extends SceneTree
## Writes the input map, autoloads, translations, theme and window settings into
## project.godot. Run from the repo root (idempotent):
##   godot --headless --path game --script res://tools/setup_project.gd
## Keys use physical keycodes so the layout works on AZERTY/QWERTZ keyboards too.

const KEYS := {
	"cam_pan_up": [KEY_W, KEY_UP],
	"cam_pan_down": [KEY_S, KEY_DOWN],
	"cam_pan_left": [KEY_A, KEY_LEFT],
	"cam_pan_right": [KEY_D, KEY_RIGHT],
	"cam_rotate_left": [KEY_Q],
	"cam_rotate_right": [KEY_E],
	"build_slot_1": [KEY_1],
	"build_slot_2": [KEY_2],
	"build_slot_3": [KEY_3],
	"build_slot_4": [KEY_4],
	"build_slot_5": [KEY_5],
	"build_slot_6": [KEY_6],
	"build_slot_7": [KEY_7],
	"build_slot_8": [KEY_8],
	"build_category_next": [KEY_TAB],
	"toggle_base_panel": [KEY_B],
	"toggle_research_panel": [KEY_T],
	"toggle_command_panel": [KEY_C],
	"tool_demolish": [KEY_X],
	"place_rotate": [KEY_R],
	"cancel": [KEY_ESCAPE],
	"toggle_pause": [KEY_SPACE],
	"speed_1": [KEY_F1],
	"speed_2": [KEY_F2],
	"speed_3": [KEY_F3],
	"skip_to_night": [KEY_F9],
	"toggle_gate": [KEY_G],
	"toggle_power_overlay": [KEY_P],
}

const MOUSE := {
	"cam_zoom_in": [MOUSE_BUTTON_WHEEL_UP],
	"cam_zoom_out": [MOUSE_BUTTON_WHEEL_DOWN],
	"cam_drag": [MOUSE_BUTTON_MIDDLE],
	"build_primary": [MOUSE_BUTTON_LEFT],
	"build_secondary": [MOUSE_BUTTON_RIGHT],
}


func _init() -> void:
	for action in KEYS:
		var events := []
		for k in KEYS[action]:
			var e := InputEventKey.new()
			e.device = -1
			e.physical_keycode = k
			events.append(e)
		ProjectSettings.set_setting("input/" + action, {"deadzone": 0.2, "events": events})
	for action in MOUSE:
		var events := []
		for b in MOUSE[action]:
			var e := InputEventMouseButton.new()
			e.device = -1
			e.button_index = b
			events.append(e)
		ProjectSettings.set_setting("input/" + action, {"deadzone": 0.2, "events": events})

	ProjectSettings.set_setting("autoload/Settings", "*res://autoload/settings.gd")
	ProjectSettings.set_setting("internationalization/locale/translations", PackedStringArray([
		"res://i18n/strings.en.translation",
		"res://i18n/strings.nl.translation",
	]))
	ProjectSettings.set_setting("internationalization/locale/fallback", "en")
	ProjectSettings.set_setting("gui/theme/custom", "res://ui/theme.tres")
	ProjectSettings.set_setting("gui/theme/default_font_multichannel_signed_distance_field", true)
	ProjectSettings.set_setting("application/config/icon", "res://icon.svg")
	ProjectSettings.set_setting("application/boot_splash/bg_color", Color("#0F161B"))
	ProjectSettings.set_setting("application/boot_splash/show_image", false)
	ProjectSettings.set_setting("rendering/environment/defaults/default_clear_color", Color("#0F161B"))
	# Shadows: big directional atlas and soft (PCF) filtering; the sun adds PCSS size and blur.
	ProjectSettings.set_setting("rendering/lights_and_shadows/directional_shadow/size", 4096)
	ProjectSettings.set_setting("rendering/lights_and_shadows/directional_shadow/soft_shadow_filter_quality", 3)
	ProjectSettings.set_setting("rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality", 3)
	ProjectSettings.set_setting("display/window/stretch/mode", "canvas_items")
	ProjectSettings.set_setting("display/window/stretch/aspect", "expand")
	ProjectSettings.set_setting("display/window/size/viewport_width", 1920)
	ProjectSettings.set_setting("display/window/size/viewport_height", 1080)
	var err := ProjectSettings.save()
	print("setup_project: saved (err %d)" % err)
	quit(err)
