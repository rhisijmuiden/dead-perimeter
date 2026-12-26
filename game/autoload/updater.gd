extends Node
## Updater autoload: finds, downloads, checks and starts new installers from GitHub Releases.
## Channels: "test" = the newest pre-release (v0.5.0-test.123), "production" = the newest release (v0.5.0).
## Only contacts GitHub when the player asks. The Info screen shows the state and drives it:
## check() -> AVAILABLE -> download() -> READY -> install(), which starts the installer and quits.
##
## Trust: the release list comes over HTTPS from api.github.com and carries the SHA-256 of each file.
## Only the installer with the expected name from this repository is accepted, and only when its
## checksum matches; it is checked again right before it is started.

signal changed

enum State { IDLE, CHECKING, UP_TO_DATE, NO_RELEASE, AVAILABLE, DOWNLOADING, READY, FAILED }

const REPO := "rhisijmuiden/dead-perimeter"
const DIR := "user://updates"
const MAX_LIST_BYTES := 4 * 1024 * 1024
const MAX_SETUP_BYTES := 1024 * 1024 * 1024
## A download that receives nothing for this long has failed.
const STALL_SECONDS := 30.0

## Changed only by tests.
var api_url := "https://api.github.com/repos/%s/releases" % REPO
var download_prefix := "https://github.com/%s/releases/download/" % REPO

var state := State.IDLE
## i18n key of what went wrong (state FAILED).
var error_key := ""
## The offered release: {version, channel, date, url, sha256, size}.
var offer := {}

var _stalled := 0.0
var _seen_bytes := 0
var _list: HTTPRequest
var _file: HTTPRequest


func _ready() -> void:
	process_mode = Node.PROCESS_MODE_ALWAYS  # keep going behind the pause menu
	_list = HTTPRequest.new()
	_list.timeout = 20.0
	_list.body_size_limit = MAX_LIST_BYTES
	_list.request_completed.connect(_on_list)
	add_child(_list)
	_file = HTTPRequest.new()
	_file.body_size_limit = MAX_SETUP_BYTES
	# No use_threads: cancelling a stalled threaded download freezes the game until data arrives.
	_file.download_chunk_size = 1024 * 1024  # read per frame; the default 64 KB caps the speed at ~4 MB/s
	_file.request_completed.connect(_on_file)
	add_child(_file)
	Settings.update_channel_changed.connect(reset)
	_clear_downloads()
	set_process(false)


func _process(delta: float) -> void:
	var bytes := _file.get_downloaded_bytes()
	_stalled = 0.0 if bytes != _seen_bytes else _stalled + delta
	_seen_bytes = bytes
	if _stalled > STALL_SECONDS:
		_file.cancel_request()
		_clear_downloads()
		_fail("UPDATE_ERR_DOWNLOAD")


## Only a game put there by the installer can replace itself; source and portable copies cannot.
func can_install() -> bool:
	return OS.has_feature("windows") and not OS.has_feature("editor") \
			and FileAccess.file_exists(OS.get_executable_path().get_base_dir().path_join("unins000.exe"))


func check() -> void:
	if state in [State.CHECKING, State.DOWNLOADING]:
		return
	offer = {}
	_set_state(State.CHECKING)
	# Production asks for its one newest release: many test builds would push it off the first page.
	var url := api_url + ("?per_page=30" if Settings.update_channel == BuildInfo.CHANNEL_TEST else "/latest")
	if _list.request(url, _headers("application/vnd.github+json")) != OK:
		_fail("UPDATE_ERR_NETWORK")


func download() -> void:
	if state != State.AVAILABLE:
		return
	_clear_downloads()
	DirAccess.make_dir_recursive_absolute(DIR)
	_file.download_file = _setup_path()
	_stalled = 0.0
	_seen_bytes = 0
	_set_state(State.DOWNLOADING)
	if _file.request(offer["url"], _headers("application/octet-stream")) != OK:
		_fail("UPDATE_ERR_NETWORK")


## 0..1 while downloading.
func progress() -> float:
	return clampf(float(_file.get_downloaded_bytes()) / maxf(1.0, offer.get("size", 1)), 0.0, 1.0)


## Starts the installer (it shows its own progress and starts the game again) and quits the game.
func install() -> void:
	if state != State.READY or not can_install():
		return
	if not _checksum_ok():
		_fail("UPDATE_ERR_CHECKSUM")
		return
	var setup := ProjectSettings.globalize_path(_setup_path())
	if OS.create_process(setup, ["/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/relaunch=1"]) <= 0:
		_fail("UPDATE_ERR_START")
		return
	get_tree().quit()


## Stops whatever is going on; used when the channel changes.
func reset() -> void:
	_list.cancel_request()
	_file.cancel_request()
	_clear_downloads()
	offer = {}
	_set_state(State.IDLE)


# --- Picking a release (pure, tested in dev/smoke_test.gd) -------------------

## "v0.5.0-test.12" -> [0, 5, 0, 12]; a production version ends in -1. [] for any other tag.
static func parse_version(text: String) -> Array[int]:
	var re := RegEx.create_from_string("^v?(\\d{1,5})\\.(\\d{1,5})\\.(\\d{1,5})(?:-test\\.(\\d{1,9}))?$")
	var m := re.search(text)
	if m == null:
		return []
	return [int(m.get_string(1)), int(m.get_string(2)), int(m.get_string(3)),
			int(m.get_string(4)) if m.get_string(4) != "" else -1]


## The newest usable release of a channel from GitHub's release list, or {}.
static func pick_release(releases: Variant, channel: String, prefix: String) -> Dictionary:
	var best := {}
	var best_version: Array[int] = []
	if not (releases is Array):
		return best
	for r: Variant in releases:
		if not (r is Dictionary) or r.get("draft") != false or not (r.get("tag_name") is String):
			continue
		var tag: String = r["tag_name"]
		var version := parse_version(tag)
		if version.is_empty() or not tag.begins_with("v"):
			continue
		var is_test := version[3] >= 0
		if is_test != (channel == BuildInfo.CHANNEL_TEST) or r.get("prerelease") != is_test:
			continue
		if not best.is_empty() and version <= best_version:
			continue
		var found := _setup_asset(r, tag, prefix)
		if found.is_empty():
			continue
		best = found
		best["version"] = tag.substr(1)
		best["channel"] = channel
		best["date"] = str(r.get("published_at", "")).left(10)
		best_version = version
	return best


static func _setup_asset(release: Dictionary, tag: String, prefix: String) -> Dictionary:
	var assets: Variant = release.get("assets")
	if not (assets is Array):
		return {}
	var file := "DeadPerimeter-Setup-%s.exe" % tag.substr(1)
	for a: Variant in assets:
		if not (a is Dictionary) or a.get("name") != file:
			continue
		var digest := str(a.get("digest", ""))
		var sha := digest.trim_prefix("sha256:")
		var size: Variant = a.get("size")
		if not digest.begins_with("sha256:") or sha.length() != 64 or not sha.is_valid_hex_number() \
				or a.get("browser_download_url") != prefix + tag + "/" + file \
				or not (size is float) or size <= 0 or size > MAX_SETUP_BYTES:
			continue
		return {"url": a["browser_download_url"], "sha256": sha.to_lower(), "size": int(size)}
	return {}


## Is the offered build something to install over the current one? A build of another channel always
## is (that is how switching works); within a channel only a higher version.
static func is_update(offered: Dictionary, installed: Dictionary) -> bool:
	if offered.is_empty():
		return false
	if offered["channel"] != installed["channel"]:
		return true
	return parse_version(offered["version"]) > parse_version(installed["version"])


# --- Internals ----------------------------------------------------------------

func _on_list(result: int, code: int, _headers_in: PackedStringArray, body: PackedByteArray) -> void:
	if state != State.CHECKING:
		return  # a late answer to a check that was called off
	if result != HTTPRequest.RESULT_SUCCESS:
		_fail("UPDATE_ERR_NETWORK")
		return
	if code == 404 and Settings.update_channel == BuildInfo.CHANNEL_PRODUCTION:
		_set_state(State.NO_RELEASE)  # GitHub's answer when there is no release yet
		return
	if code != 200:
		_fail("UPDATE_ERR_BUSY" if code in [403, 429] else "UPDATE_ERR_SERVER")
		return
	var json := JSON.new()
	if json.parse(body.get_string_from_utf8()) != OK:
		_fail("UPDATE_ERR_SERVER")
		return
	var releases: Variant = [json.data] if json.data is Dictionary else json.data
	offer = pick_release(releases, Settings.update_channel, download_prefix)
	if offer.is_empty():
		_set_state(State.NO_RELEASE)
	else:
		_set_state(State.AVAILABLE if is_update(offer, BuildInfo.current()) else State.UP_TO_DATE)


func _on_file(result: int, code: int, _headers_in: PackedStringArray, _body: PackedByteArray) -> void:
	if state != State.DOWNLOADING:
		return
	if result != HTTPRequest.RESULT_SUCCESS or code != 200:
		_clear_downloads()
		_fail("UPDATE_ERR_DOWNLOAD")
	elif not _checksum_ok():
		_clear_downloads()
		_fail("UPDATE_ERR_CHECKSUM")
	else:
		_set_state(State.READY)


func _checksum_ok() -> bool:
	return FileAccess.get_sha256(_setup_path()) == offer.get("sha256", "-")


func _setup_path() -> String:
	return DIR.path_join("DeadPerimeter-Setup-%s.exe" % offer["version"])


func _headers(accept: String) -> PackedStringArray:
	return ["User-Agent: DeadPerimeter", "Accept: " + accept]


func _clear_downloads() -> void:
	for f in DirAccess.get_files_at(DIR) if DirAccess.dir_exists_absolute(DIR) else PackedStringArray():
		if f.begins_with("DeadPerimeter-Setup-"):
			DirAccess.remove_absolute(DIR.path_join(f))


func _fail(key: String) -> void:
	error_key = key
	_set_state(State.FAILED)


func _set_state(s: State) -> void:
	state = s
	set_process(s == State.DOWNLOADING)
	changed.emit()
