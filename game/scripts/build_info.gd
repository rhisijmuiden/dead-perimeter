class_name BuildInfo
## Which build is this? CI writes res://build_info.json before the export (tools/write_build_info.py).
## A game run from source has no such file: version from VERSION via DPWorld, channel "development".

const PATH := "res://build_info.json"
const CHANNEL_PRODUCTION := "production"
const CHANNEL_TEST := "test"
const CHANNEL_DEVELOPMENT := "development"

static var _current := {}


## {version, channel, build, commit, date}. build 0 and empty commit/date = unknown.
static func current() -> Dictionary:
	if _current.is_empty():
		var text := FileAccess.get_file_as_string(PATH) if FileAccess.file_exists(PATH) else ""
		_current = parse(text, _source_version())
	return _current


## Reads the text of a build_info.json; anything missing or odd falls back to a development build.
static func parse(text: String, source_version: String) -> Dictionary:
	var info := {"version": source_version, "channel": CHANNEL_DEVELOPMENT, "build": 0, "commit": "", "date": ""}
	if text.is_empty():
		return info
	var json := JSON.new()
	if json.parse(text) != OK or not (json.data is Dictionary):
		push_warning("build_info.json ignored: not a JSON object")
		return info
	var data: Dictionary = json.data
	if not (data.get("version") is String) or data["version"] == "":
		push_warning("build_info.json ignored: no version")
		return info
	info["version"] = data["version"]
	if data.get("channel") in [CHANNEL_PRODUCTION, CHANNEL_TEST]:
		info["channel"] = data["channel"]
	if data.get("build") is float:
		info["build"] = int(data["build"])
	for key in ["commit", "date"]:
		if data.get(key) is String:
			info[key] = data[key]
	return info


static func version() -> String:
	return current()["version"]


static func _source_version() -> String:
	if ClassDB.class_exists("DPWorld"):
		return str(ClassDB.class_call_static("DPWorld", "get_version"))
	return "%s (%s)" % [ProjectSettings.get_setting("application/config/version", "?"),
			TranslationServer.translate("INFO_DEV_STUB")]
