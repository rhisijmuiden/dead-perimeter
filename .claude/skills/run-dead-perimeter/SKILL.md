---
name: run-dead-perimeter
description: Build, run, drive, test and screenshot the Dead Perimeter game (Godot 4.8 + C++ GDExtension) in a headless Linux container. Use to launch the real game, click through menus, build walls/MG nests with the mouse, skip to night, read game state, or take screenshots.
---

# Run Dead Perimeter

Isometric zombie base-defence game: Godot 4.8 project in `game/`, gameplay in C++ (`src/`)
loaded as a GDExtension. Agents drive the **real game** with `drive.py`: it launches Godot under
Xvfb (OpenGL/llvmpipe) with `driver.gd` as main loop, and you send commands (keys, mouse,
button presses, GDScript expressions, screenshots) that get one JSON reply each.
All paths below are relative to the repo root.

## Prerequisites

Already in this image: `g++`, `python3`, `xvfb-run`, Mesa GL (llvmpipe). Then:

```bash
pip install scons
mkdir -p /tmp/godot && cd /tmp/godot && curl -sL -o g.zip https://github.com/godotengine/godot/releases/download/4.8-stable/Godot_v4.8-stable_linux.x86_64.zip && unzip -oq g.zip
```

`drive.py` expects Godot at `/tmp/godot/Godot_v4.8-stable_linux.x86_64` (override with `GODOT=...`).

## Build

```bash
git submodule update --init --depth 1        # godot-cpp, pinned; api_version=4.8 is set in SConstruct
scons -j4                                    # ~4 min first time; -> game/bin/libdeadperimeter.linux.template_debug.x86_64.so
/tmp/godot/Godot_v4.8-stable_linux.x86_64 --headless --path game --import   # once, before the first run
```

## Run (agent path): drive.py

```bash
D=.claude/skills/run-dead-perimeter/drive.py
python3 $D start --seed 4242                 # seed is typed into the menu's seed field; optional: --locale nl, --scene res://scenes/game.tscn
python3 $D send "wait 20" "buttons" "ss /tmp/dpskill/menu.png"
python3 $D send "press new game" "wait 60" "eval world.get_state()"
python3 $D send "click 300 630" "type 12" "eval _seed.text"   # typing into the menu seed field
python3 $D run .claude/skills/run-dead-perimeter/demo_night.txt   # full flow, screenshot at /tmp/dp-driver/night.png
python3 $D log                               # Godot output, look for SCRIPT ERROR
python3 $D stop
```

Commands (full list at the top of `driver.gd`):

| Command | Does |
|---|---|
| `wait N` | advance N frames |
| `key NAME` / `hold NAME FRAMES` | Godot key names: `1`..`5` build tools within the open category (Defence: 1 wall, 2 gate, 3 MG tower; `Tab` cycles to Power / Food & water / Base), `B` base panel, `Escape`, `Space`, `F9` skip to night, `W` pan |
| `move X Y`, `click X Y [right]`, `drag X1 Y1 X2 Y2`, `wheel up\|down N` | mouse in 1920×1080 viewport pixels; `click` moves, waits 3 frames, then clicks |
| `type TEXT` | types into the focused LineEdit (click it first) |
| `cell CX CY` | screen pixel of a map cell centre, e.g. `cell 128 128` → `[960,530]` |
| `press TEXT` | clicks the visible button whose **translated** label contains TEXT |
| `buttons` | lists visible buttons with label, i18n key and centre |
| `eval EXPR` | GDScript `Expression` with the current scene as `self`: in game, `world` (C++ `DPWorld`), `rig`, `build`, `hud`, `find_command_post()` |
| `ss PATH` | PNG screenshot; then look at it with the Read tool |

Useful evals: `world.get_state()`, `world.get_cell_info(Vector2i(128,128))`,
`rig.get_viewport().get_camera_3d().unproject_position(world.cell_to_world(find_command_post()))`
(cell → screen px, to know where to click), `world.place("mg_nest", Vector2i(130,124), 0)`,
`world.skip_to_night()`.

## Direct invocation (no window)

```bash
scons core_tests && ./build/tests/core_tests                                            # pure C++ sim, doctest
/tmp/godot/Godot_v4.8-stable_linux.x86_64 --headless --path game --script res://dev/smoke_test.gd   # builds a base via the API, runs a night, prints "SMOKE TEST OK"
```

Most C++ gameplay changes only need these two. UI/visual changes need `drive.py` + a screenshot.

## Run (human path)

`godot --path game` opens the main menu in a window (Forward+). Useless headless; Windows builds
come from CI (`.github/workflows/build.yml`, artifact `DeadPerimeter-windows-<sha>`).

## Gotchas

- **Hover is updated in `_process`.** A click without a prior move acts on the old hovered cell;
  `click` therefore moves and waits 3 frames itself. Do the same with `move` + `wait 3` before `key` actions that use the cursor (G toggles the gate under it).
- **Eval is `Expression`, not GDScript:** no lambdas (`.map(func…)` fails), autoloads are not names:
  use `get_tree().root.get_node('Settings')`.
- `buttons` also lists buttons hidden behind an open modal; `press` can hit those.
- Alerts and toasts expire in ~10 s of real time, usually before the next command lands.
  Tracers live a fraction of a second: at llvmpipe frame rates they are never captured. Check them on a GPU machine.
- `key` sends no unicode, so it cannot type into text fields: use `type`.

- **Slow frames.** llvmpipe renders the 3D world at ~1–5 fps at 1080p, worse when another Godot
  is running. `wait 150` can take minutes of wall time; `drive.py` scales its timeout with N.
  Game time advances per frame, so expect fewer in-game minutes than at 60 fps.
- **Button `.text` is an i18n key** (`MENU_NEW_GAME`); `press` and `buttons` use the translated
  label (`New game`), keys still match too.
- **Drags must span frames.** The build controller reads the mouse in `_process`; a press/move/release
  in one frame builds one wall cell. `drag` therefore spreads over ~22 frames.
- **Edge scroll is switched off** by the driver: Xvfb's mouse sits at screen edges and would pan forever.
- **Screenshots use the Compatibility renderer**, not Forward+ (no Vulkan here); lighting and
  particles look different from the Windows build.
- The driver runs from its absolute path (`--script /abs/.../driver.gd`); Godot accepts scripts
  outside `res://`.
- The language choice persists in `user://settings.cfg` (`~/.local/share/godot/app_userdata/Dead Perimeter/`);
  a previous `--locale nl` run sticks and is shared with every agent on the machine. Pass `--locale en` to reset, and leave it on EN.

## Troubleshooting

- `Parse Error: Cannot infer the type of "x"` in `drive.py log` → GDScript `:=` on an untyped
  Array element; give the variable an explicit type.
- `timeout waiting for reply` → Godot is still rendering slow frames (check `top`), or it died:
  `drive.py log`. Re-send nothing; replies are matched by count, so `stop` and `start` again.
- ALSA errors in the log are harmless (`--audio-driver Dummy` is passed).
