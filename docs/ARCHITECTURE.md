# Dead Perimeter: prototype architecture and C++ ↔ UI contract

Scope: roadmap step 2 (GDD §13). Camera, generated terrain grid, wall drawing + gate,
one MG nest type, power line + diesel generator, a night horde on a flow field, noise meter.

## Layout

| Path | Owner | What |
|---|---|---|
| `src/core/` | C++ | Pure C++17 simulation. **No Godot headers.** Unit-tested in `tests/core/`. |
| `src/godot/` | C++ | GDExtension bindings: `DPWorld` node, rendering of the world, `register_types.cpp`. |
| `tests/core/` | C++ | doctest unit tests (`scons core_tests`). |
| `game/` | Godot | The Godot project (`game/project.godot`). |
| `game/bin/` | build | Compiled library + `deadperimeter.gdextension`. |
| `game/scenes/` | UI | `main_menu.tscn`, `game.tscn` (root of a match). |
| `game/scripts/` | UI | GDScript glue: camera rig, input/build tools, HUD logic. |
| `game/ui/` | UI | Theme (`theme.tres`, built from `brand/tokens.json`), HUD scenes, Info screen. |
| `game/i18n/` | UI | `strings.csv` (keys, `en`, `nl`). No hardcoded UI strings. |
| `game/fonts/` | UI | Barlow, Barlow Condensed, Big Shoulders Stencil (OFL, woff2). |

Gameplay rules live in C++. GDScript only does camera, input, HUD and menus.

## Units and coordinates

- Grid cell = **2 m**. Map = **384 × 384 cells** (768 m; 256 × 256 until balance pass 3). Cell `(x, y)` maps to world
  `Vector3(x*2+1, height, y*2+1)` (cell centre). World Y is up. Grid y = world Z.
- Time: one in-game day = 720 real seconds at ×1. Day phase 06:00–20:00 (480 s), night 20:00–06:00 (240 s).
  A new game starts on day 1 at 08:00. The UI only reads `clock` from `get_state()`.

## `DPWorld` (Node3D, C++) — the only object the UI talks to

`game.tscn` contains one `DPWorld` named `World`. It creates its own children
(terrain mesh, walls, structures, zombie MultiMesh, tracers, lights, sun/environment).

### Methods

| Method | Returns | Notes |
|---|---|---|
| `new_game(seed: int)` | void | Generates terrain, resets everything. Gives starting stock. |
| `world_to_cell(pos: Vector3)` | `Vector2i` | `(-1,-1)` if off-map. |
| `cell_to_world(cell: Vector2i)` | `Vector3` | Cell centre on the terrain surface. |
| `get_map_size()` | `Vector2i` | In cells. |
| `get_cell_info(cell: Vector2i)` | `Dictionary` | `{terrain: "grass"/"forest"/"water"/"road"/"house", buildable: bool, structure: String ("" / "wall" / "gate" / "mg_nest" / "generator" / "pole"), hp: float, max_hp: float, powered: bool}` |
| `preview_wall_line(from: Vector2i, to: Vector2i)` | `Dictionary` | `{cells: PackedVector2Array, cost: int, valid: bool}`. Line snaps to straight or 45°. |
| `build_wall_line(from: Vector2i, to: Vector2i)` | `int` | Cells actually built (0 if not affordable / invalid). |
| `can_place(kind: String, cell: Vector2i, rotation: int)` | `Dictionary` | `{valid: bool, cost: int, reason: String}`; `reason` is an i18n key (e.g. `ERR_NOT_BUILDABLE`, `ERR_NO_MATERIALS`, `ERR_GATE_NEEDS_WALL`). |
| `place(kind: String, cell: Vector2i, rotation: int)` | `bool` | kinds: `"gate"` (replaces a wall cell, opens along the wall), `"mg_nest"`, `"generator"`, `"pole"`. Rotation 0..7 in 45° steps; for `mg_nest` it is the centre of the 120° firing arc. |
| `demolish(cell: Vector2i)` | `bool` | Refunds 50 %. |
| `toggle_gate(cell: Vector2i)` | `bool` | Returns new state (true = open). |
| `set_gate_auto(enabled: bool)` | void | Auto-close at dusk / when the dead are within 30 m. Default on. |
| `set_auto_repair(enabled: bool)` | void | Automatic repair of damaged structures. Default on. See "Contract changes (auto repair)". |
| `get_power_links()` | `Array` | `[{from: Vector3, to: Vector3, powered: bool}]` for the power overlay. |
| `get_mg_arc(cell: Vector2i)` | `Dictionary` | `{origin: Vector3, yaw_center: float, half_arc: float, range: float}` for drawing the arc preview. Also valid for a hypothetical placement: `get_mg_arc_preview(cell, rotation)`. |
| `pick_wall_cell(origin: Vector3, dir: Vector3, ground: Vector3)` | `Vector2i` | Wall-mount placement (playtest 2026-12-20): the wall / wall-mount cell the mouse ray hits counting wall height (0.2 m ray march from 7 m above `ground`), else a wall cell whose centre is within 1.5 m of `ground`; `(-1,-1)` none. Used by the MG tower, CIWS and motion sensor tools. |
| `get_wall_mount_cells(kind: String, center: Vector2i, radius: int)` | `Dictionary` | `{ok: PackedVector3Array, low: PackedVector3Array}`: wall-top points within `radius` (max 40) cells where `kind` fits (`ok`, also when only short of materials) or where the wall is too low (`low`, CIWS below tier 6). Cell info of walls and wall mounts also has `top_height` (m). |
| `set_time_scale(scale: float)` | void | 0 = pause, 1, 2, 3. Build actions work while paused. |
| `skip_to_night()` | void | Debug/dev helper, also on F9. |
| `get_state()` | `Dictionary` | Polled by the HUD ~10×/s, see below. |

### `get_state()` keys

```
day: int                 # 1-based
clock: String            # "21:40"
is_night: bool
phase_progress: float    # 0..1 through current day or night
time_scale: float
noise: float             # Noise Level 0..100
noise_sources: Array     # [{kind: "generator"/"mg_nest"/..., amount: float}]
next_horde_estimate: int # predicted size of the coming night horde
zombies_alive: int
zombies_killed: int      # this game
materials: int
fuel: float              # litres
ammo: int                # rounds
power_produced: float    # kW
power_demand: float      # kW
battery: float           # 0 in prototype
walls_breached: int      # wall cells destroyed this night
repairing: int           # cells being auto-repaired (see "Contract changes (auto repair)")
game_over: bool
```

### Signals

| Signal | When |
|---|---|
| `day_started(day: int)` | Dawn. |
| `night_started(night: int, horde_size: int)` | Dusk; horde spawns from map edges. |
| `wall_breached(cell: Vector2i)` | A wall/gate cell is destroyed. |
| `structure_destroyed(kind: String, cell: Vector2i)` | Any structure lost. |
| `out_of_ammo()` / `out_of_fuel()` | Once when stock hits 0. |
| `power_short(count, defences, kind)` | Balance pass 7: a grid left consumers dark; at most once per day and once per night. |
| `game_over(reason_key: String)` | The dead reach the generator/command post. `reason_key` is an i18n key. |

## Gameplay rules (prototype numbers, tune later)

- **Start stock:** 600 materials, 400 L fuel, 3000 rounds. Command post (2×2 cells, cannot be built over)
  placed at the most open buildable spot near the map centre; camera starts there. Losing it = game over.
- **Costs:** wall 5/cell (tier 1 crowd barrier + barbed wire, 100 HP), gate 20 (150 HP), MG nest 80,
  generator 60, pole 4.
- **MG nest:** range 40 m, 120° arc around its rotation, turret yaws at 90°/s and only fires when
  the barrel is within 3° of the target. 10 rounds/s, tracer every 3rd round **along the barrel
  direction**. Hit chance 35 % (×2 at night if powered: searchlight). Each hit 34 damage
  (zombie 100 HP). Needs ammo; works without power but without the searchlight. Noise while firing.
- **Power:** generator produces 30 kW (20 kW before balance pass 7), burns 4 L/in-game-hour while there is demand, emits high
  constant noise when running. Pole reach 12 m (6 cells); a consumer/pole is connected if within
  reach of a connected pole or the generator. Consumers: MG nest searchlight 2 kW (night only),
  gate motor 1 kW (gate only opens/closes automatically when powered; manual toggle always works).
- **Noise Level (0–100):** sum of active sources, smoothed (rises fast, decays ~5/in-game-hour).
  Generator running 30, MG firing 25 each (decays fast), construction 10 (day only, brief).
  `horde_size = round((10 + 1.2*noise) * (1 + 0.35*(night-1)))`, minimum 8.
  By day: a few wanderers (2–6) drift in.
- **The dead:** 100 HP, shamble 1.1 m/s, jog 2.4 m/s within 25 m of a noise source or lit target.
  Cannot enter water. Follow a **flow field** (Dijkstra over the grid) towards the loudest source
  (generator/command post/firing MG); walls are passable at high cost (cost ~ wall HP), so the
  horde chooses the weakest section. A zombie whose next cell is a wall/gate attacks it
  (5 HP/s each). Separation via spatial hash so they pile up instead of overlapping.
- **Flow field** recomputed only when walls/targets change (dirty flag), not per frame.

## Rendering (C++ side)

- Terrain: one `ArrayMesh` with vertex colours (grass/forest/road/water/sand), gentle hills
  from seeded value noise; rivers carved as water cells; trees as a `MultiMeshInstance3D`;
  a few houses as boxes. Day/night: `DirectionalLight3D` + `WorldEnvironment` animated by the clock
  (night ambient `#2A3A63`, see `brand/tokens.json` → `color.world`).
- Zombies: one `MultiMeshInstance3D` (capsule mesh, per-instance colour variation), transforms
  written in one buffer per frame (`multimesh.buffer`), not per-instance calls.
- MG nest: sandbag ring + rotating turret with a visible barrel; muzzle flash `OmniLight3D`
  `#FFE7A3`; tracers as short stretched quads along the barrel; searchlight `SpotLight3D`
  cool white `#DCE8FF` at night when powered (phase 5; was sodium `#FFB45A`).
- Generator: box with exhaust; black smoke particles while running.
- Walls: crowd-barrier boxes + wire; damaged sections tint towards `#F2664D`, destroyed = rubble.

## Versioning

`VERSION` at the repo root holds the plain `MAJOR.MINOR.PATCH`; keep `config/version` in
`game/project.godot` equal. `DPWorld.get_version()` returns it (compiled in).

CI stamps every export with `game/build_info.json` (`tools/write_build_info.py`: version, channel,
build number, commit, date), not in git. `BuildInfo` (`game/scripts/build_info.gd`) reads it; the
Info screen and the main menu show it. The build number is the CI run number, so it only goes up.

| Built from | Version | Channel |
|---|---|---|
| push to `main` | `0.5.0` | production |
| push to `test` | `0.5.0-test.123` | test |
| pull request, other branch | `0.5.0-dev.123` | development |
| source (no `build_info.json`) | `0.5.0` | development |

### Installer and releases

`installer/deadperimeter.iss` (Inno Setup, built in CI) makes `DeadPerimeter-Setup-<version>.exe`. It
installs per user in `%LOCALAPPDATA%\Programs\Dead Perimeter`, so installing and updating never ask for
administrator rights. Test and production replace each other; settings in `%APPDATA%` stay. CI installs,
starts, reinstalls, updates (while the game runs) and uninstalls every installer (`installer/test_install.ps1`).

- Push to `test`: GitHub pre-release `v0.5.0-test.123`. Push to `main`: release `v0.5.0`.
- A production release needs a new `VERSION`; a push to `main` with an old one publishes nothing.
- The installer is not code-signed, so Windows SmartScreen warns on the first start.

### Updater

`Updater` (`game/autoload/updater.gd`), driven from the Info screen; it contacts GitHub only when the
player asks. It lists the releases, picks the newest of the chosen channel (`Settings.update_channel`,
default the channel of the build), downloads the installer to `user://updates` and starts it with
`/SILENT /relaunch=1`, after which the game quits. Another channel's build is always offered, also when
it is older: that is how switching works.

Checks: HTTPS, exact file name and URL of this repository, and the SHA-256 GitHub reports for the file.
There is no separate signature: its key would live in the same GitHub account it has to protect against.
Code signing the installer would add that.

## Contract changes (C++ side, prototype step 2)

Small deviations/clarifications made while implementing `DPWorld`. UI code can rely on these.

- **Yaw convention:** all yaws (`get_mg_arc*().yaw_center`) use Godot's `rotation.y` convention, forward = -Z:
  direction = `Vector3(-sin(yaw), 0, -cos(yaw))`. `rotation` index 0..7 = 45° steps, 0 = north (-Z),
  clockwise seen from above (2 = east/+X, 4 = south/+Z, 6 = west/-X). `half_arc` is in radians.
- **Night horde spawn:** on a ring 90–140 m from the command post (2–3 groups), not at the map edge:
  at 1.1 m/s a horde from the edge of a 512 m map would arrive after dawn. Day wanderers still come from map edges.
- **`get_cell_info`:** `structure` can also be `"command_post"`. River banks (internal "sand") report `terrain: "grass"`.
  `powered` is true for a running generator.
- **Reason keys** (`can_place`): besides `ERR_NOT_BUILDABLE`, `ERR_NO_MATERIALS`, `ERR_GATE_NEEDS_WALL` also
  `ERR_OCCUPIED`, `ERR_OFF_MAP`, `ERR_UNKNOWN_KIND`, `ERR_GAME_OVER`.
  **`game_over` reason keys:** `GAME_OVER_OVERRUN` (the dead reach the generator/command post),
  `GAME_OVER_COMMAND_POST_LOST`.
- **`preview_wall_line`:** existing wall/gate cells on the line are skipped (free); `valid` is false when not affordable.
- **`get_mg_arc(cell)`** returns `{}` when the cell holds no MG nest.
- **Numbers not in the table:** MG nest 200 HP, generator 150 HP, pole 40 HP, command post 500 HP. A new gate starts
  closed. A generator only runs (noise, fuel) when it has fuel **and** connected demand; without demand it is silent.
  Power links: generator/pole pairs within 12 m plus each consumer to its nearest pole/generator.
- **Dev helper:** `debug_advance(seconds: float)` runs the simulation immediately (used by `game/dev/smoke_test.gd`).

## Contract changes (C++ side, balance + performance pass)

Prototype numbers requested by ProjectPiet; these replace the values in "Gameplay rules" above where they differ.

- **Game over only when the command post is destroyed** (500 HP). The dead attack the generator and the command
  post like any wall (they no longer end the game on contact). A destroyed generator is a normal
  `structure_destroyed("generator", cell)`. `game_over` is now only emitted with `GAME_OVER_COMMAND_POST_LOST`;
  **`GAME_OVER_OVERRUN` is no longer emitted** (the key can stay in `strings.csv`, it is unused).
- **Zombie damage:** 1.5 HP/s per attacking zombie (was 5) against walls, gates, MG nests, generators and the
  command post. Wall tier 1 stays 100 HP.
- **MG hit chance:** 25 % (was 35 %), still ×2 at night with a powered searchlight.
- **Night horde:** 4–6 groups on an arc of 160° around the command post (random direction), each group
  90–140 m out. The groups are released one after another over 45 s from dusk, so `zombies_alive` grows during
  the first minute of the night and the dead arrive over roughly 60–110 s (measured first-to-last arrival within
  30 m of the command post, seeds 1–10: 59–109 s). `night_started(night, horde_size)` still reports the full size.
- **Flow field and wall HP:** the path cost of a wall/gate/MG nest uses its HP rounded up to a quarter of max HP
  (4 bands), so the horde re-plans when a section drops a band, not on every hit (rebuilds still batched ≤ 3 s).
- **Fuel load sharing:** the grid burns 4 L/in-game-hour per generator *needed* for the demand
  (`ceil(demand / GENERATOR_KW)`, 30 kW since balance pass 7), not per connected generator. One generator still burns 4 L/h whenever there is demand.
- **`get_state().power_produced`** = generator capacity online: `GENERATOR_KW` (30 kW) per connected generator while there is
  fuel (was: power used). `power_demand` is still the draw.
- **`get_cell_info`** adds `open: bool` (true for a gate whose commanded state is open; flips to false when
  auto-close shuts it).
- **New method `get_command_post_cell() -> Vector2i`**: top-left cell of the 2×2 command post (`(-1,-1)` before
  `new_game`).
- **Pole lamps:** at most 16 pole `OmniLight3D`s are lit at once, no shadows, range 9 m, distance fade from 90 m.
  Idle MG muzzle lights are hidden instead of energy 0.
- **Dev helpers** (for `game/dev/`, not for UI): `debug_spawn_zombies(count, min_radius, max_radius) -> int`,
  `debug_render_stats() -> Dictionary`.
- **Dev helpers are debug-build only** (SecPiet): `debug_advance`, `debug_spawn_zombies` and `debug_render_stats`
  are bound only when `DEBUG_ENABLED` (editor, `template_debug`); a release export does not have them, so check
  `has_method()` from any script that might run there. `debug_advance` runs at most 720 game seconds per call,
  `debug_spawn_zombies` at most 20 000 per call (radii clamped to 0–400 m). `game/tools/` is excluded from the
  export like `dev/` and `scripts/dev/`.
- **Hostile input** (SecPiet): every cell, rotation and kind argument is safe for any value. Rotations are taken
  modulo 8 everywhere; `set_time_scale(NaN)` pauses; `Game::step()` runs at most one day/night cycle per call.

## Contract changes (UI round 2: MG rotation, command post HP, world look)

- **New method `rotate_structure(cell: Vector2i, rotation: int) -> bool`**: MG nest only (false for any other
  cell), free. Sets the centre of the 120° arc to `rotation` (0..7, same convention as `place`); the turret drops
  its target and, if the barrel is outside the new arc, slews back into it at 90°/s without firing before it
  re-aims. The UI binds it to a Rotate button and R (Shift+R back) while an MG nest is selected.
- **Command post HP 1500** (was 500), so a single breach is no longer the end of the game.
- **World look (dp_world_render.cpp):** AgX tonemapper, warmer sun and cooler, lower day ambient; night uses a
  blue moon key (energy 0.42) plus the `#2A3A63` ambient at 1.25, so walls and structures read as silhouettes;
  walkers get a faint cold emission (night only) and rim; command post lamp range 26 m. Generator smoke is soft
  textured puffs (procedural texture) that grow, thin out and drift. Sun and moon directions blend with the
  daylight factor, so dusk never goes black. Compatibility renderer ignores SSAO, glow and colour adjustments:
  Forward+ will look somewhat richer.

## Contract changes (auto repair)

GDD §5: "Repair is automatic by assigned builders, using materials from storage." Prototype version
(no builder units yet; numbers in `src/core/game.h`, `REPAIR_*`):

- **Who:** any damaged structure (wall, gate, MG nest, generator, pole, command post) whose cell has **no
  zombie within 15 m**. Destroyed cells (rubble) are **never** auto-rebuilt; the player builds them again.
- **Rate:** 10 HP/s per cell, at most **4 cells at once**, nearest the command post first. Targets are re-picked
  every 0.5 s (zombie check included), so a cell may get up to 0.5 s of repair after a zombie comes close.
- **Cost:** 5 materials per 100 HP restored (same rate for every kind), rounded up per cell: a repair run is
  charged as the rounded-up total crosses each whole material, so a finished cell has paid
  `ceil(hp_restored * 0.05)`. When the next material cannot be paid the cell stops (no HP without materials).
  A run interrupted by zombies keeps its tally and continues later.
- **Noise:** while repairing by day the existing construction source is kept at 30 % (3 noise); silent at night.
- **Flow field:** a repair that lifts a wall/gate/MG nest into a higher HP band dirties the field the same way
  damage does (batched rebuild).
- **New method `set_auto_repair(enabled: bool)`**, default on; `new_game` turns it back on.
- **`get_state()` adds `repairing: int`**: cells repaired in the last simulation step (0..4).
- **Render:** repairs bump `walls_hp_version`, so the existing in-place wall recolour returns repaired walls to
  their normal tint. No new visuals.
- **UI:** build bar head has an "Auto repair" toggle (on by default, reset on new game) and a "Repairing N"
  caption that shows only while `repairing > 0`. Keys: `HUD_AUTO_REPAIR`, `HUD_AUTO_REPAIR_TOOLTIP`,
  `HUD_REPAIRING`.

## Contract changes (UI round 3: MG tower, walkers, effects, playtest fixes)

- **MG nest becomes the "MG tower"** (UI name only; the kind string stays `"mg_nest"`). A free-standing tower
  puts its deck at 3.4 m (turret pivot 3.95 m, barrel axis 4.1 m, gun pitched 0.12 rad nose-down), so the muzzle
  is well above the 1.25 m walls and tracers visibly cross over them.
- **Wall-mounted MG:** `can_place("mg_nest", cell)` now also accepts a cell that holds a **wall** (any other
  occupied cell still gives `ERR_OCCUPIED`). `place` absorbs the wall: the MG gets `on_wall = true`,
  `max_hp = 200 + 100` and `hp = 200 + the wall's current hp`; it keeps blocking the cell (MG cells were already
  blocking in the flow field) and wall panels stay drawn through it. Lower stand: deck 1.9 m, barrel 2.6 m.
  Losing it counts as a **breach** (rubble, `walls_breached`, `wall_breached` signal) and also emits
  `structure_destroyed("mg_nest", cell)`. `demolish` refunds half the MG cost and **leaves the wall** (new, full
  HP). `preview_wall_line` treats an on-wall MG as walled (free). Gate placement counts it as wall when choosing
  the gate direction.
- **`get_cell_info()` adds `on_wall: bool`** (MG towers only). `get_mg_arc*().origin` height follows the mount
  (barrel 4.1 m or 2.6 m; the preview uses the wall height when the hovered cell is a wall).
- **`get_state()` adds `horde_remaining: int`**: walkers still to beat tonight, alive plus horde groups not yet
  released (`zombies_alive` alone under-counted at night start). The HUD "Walkers left tonight" uses it.
- **Power cable attach point** for MG towers is a junction box on the south-east leg just under the deck.
- **Render (dp_world_render.cpp):**
  - Walkers: procedural low-poly humanoid `ArrayMesh` (**120 triangles**; head, hunched torso, hips, two legs
    with boots, arms reaching forward with hands), animated in a vertex shader from `INSTANCE_CUSTOM` =
    (walk phase, attacking, seed, jog): leg swing about the hip, arm bob plus attack flail, body roll, lopsided
    tilt and bob; jog widens the stride. Clothes from the instance colour, skin from the seed. **Walkers no longer
    cast shadows** (was the biggest primitive cost at 2,000). `MMBatch` gained optional custom data (stride 20).
  - Tracers start at the barrel tip on their first frame (drawn before they advance), run down to chest height
    at the hit distance, 7 m streak, 170 m/s visual speed, additive `#FFE7A3` with a hot head fading to the tail.
  - Muzzle flash: two crossed streak quads plus a front star quad, additive shader; random roll, size and length
    per round, plus the existing light (energy varies per round).
  - Searchlight: on a bracket beside the gun, aimed at the ground ~20 m ahead (no longer at our own wall), range
    62 m, energy 16, plus a soft additive beam cone (28 m, view-angle and length falloff).
  - Generator smoke: near-black (GDD hard rule), denser and bigger, fog disabled on the smoke material.
  - Lighting: moon less saturated (`0.70, 0.77, 0.92`) and night ambient lifted towards neutral (fixes black
    roofs and purple-blue ground blotches). Sun: 4 blended PSSM splits over 130 m, angular size 0.6 (PCSS in
    Forward+), blur 1.6. Project: directional shadow atlas 8192, soft shadow filter quality "high".
  - A dark ground skirt beyond the map edge (no grey void at the border); the camera clamp is also inset by part
    of the visible half-width at the current zoom.
- **UI:** "MG tower"/"MG-toren"; singular forms (`*_ONE` keys, chosen when `n == 1`); alerts store their keys and
  arguments and re-translate on a language switch; game over counts **nights survived** (`day - 1`); the command
  post shows "The command post can't be demolished." (`ERR_CP_NO_DEMOLISH`).

## Step 3a contract: base economy (survivors, food, water, storage, wind + batteries)

Roadmap step 3 is split into slices, each its own PR into `test`:
**3a economy** (this section) → 3b research tree + wall tiers (upgrade in place) → 3c fire and explosions →
3d soldiers on walls + vehicles. Everything below is binding for 3a; numbers are first-pass and tunable.

### New structure kinds (`place(kind, cell, rotation)`, footprint in cells, cost in materials, HP)

| kind | size | cost | HP | jobs | power | what |
|---|---|---|---|---|---|---|
| `field` | 3×3 | 15 | 60 | 1 | – | +food, needs water supply; only by day; trampled = HP loss |
| `farmhouse` | 2×2 | 60 | 200 | 2 | – | +food, boosts adjacent fields (within 8 m) +25 % each |
| `hand_pump` | 1×1 | 20 | 80 | 1 | – | +water, slow |
| `water_pump` | 1×1 | 50 | 120 | 1 | 3 kW | +water, fast (groundwater, powered) |
| `warehouse` | 3×2 | 80 | 300 | 0 | – | +storage for materials, food, ammo, fuel |
| `water_tower` | 2×2 | 60 | 200 | 0 | – | +water storage |
| `tent` | 2×2 | 25 | 80 | 0 | – | housing for 4 survivors (morale: sleep) |
| `windmill` | 1×1 | 70 | 120 | 0 | – | 0–8 kW by wind; low noise (2) |
| `battery` | 1×1 | 60 | 100 | 0 | – | stores 40 kWh |

Rotation is 0..7 like MG; footprints rotate in 90° steps (rotation/2). Footprint cells must all be buildable and free.
`can_place` reasons: existing keys plus `ERR_FOOTPRINT_BLOCKED`.

### Survivors and jobs

- Start: 6 survivors. Each has `id`, `name`, `portrait` (int seed for a procedural portrait), `job` (structure cell or none).
  Names come from a built-in EN/NL-neutral first+last name list in C++ (≥60 each).
- **Job slots** fill automatically by **category priority**: categories `food` (field, farmhouse),
  `water` (pumps), `defence` (MG towers: 1 gunner each; an unmanned MG tower does not fire), `repair` (auto-repair crew: each survivor here = 1 cell repaired at once, replaces the fixed 4).
  Default priority: defence > water > food > repair. API `set_job_priority(order: PackedStringArray)`.
  A building produces at `filled/slots` rate.
- **Consumption**: each survivor eats 1 food and drinks 1.5 water per in-game day (drawn continuously).
  Out of food or water → morale drops fast; at 0 for a full day one survivor leaves (signal).
- **Arrivals**: a walker survivor arrives at the gate/command post at dawn with chance
  `clamp(0.25 + 0.1*food_surplus_days - 0.15*deaths_last_3_days, 0, 0.9)` if housing has room (or 2 survive outside without tents, morale penalty).
- **Morale** 0..100 (start 70): + food and water stock > 1 day, + powered base, + tents for everyone;
  − shortage, − deaths (−10 each, recovers), − night breaches. Morale < 30 → work speed ×0.6; < 10 → someone leaves each dawn.
- **Death**: a survivor working in a structure dies when that structure is destroyed (gunners too); signal `survivor_died`.

### Production (per in-game hour, at full staffing)

field 2 food (needs ≥1 water in stock; consumes 0.5 water/h), farmhouse 1 food, hand_pump 2 water, water_pump 6 water.
Fields only produce by day. Storage caps: base (command post) 100 materials-equivalent each of food/water, 600 materials,
6000 ammo, 800 fuel (see the balance passes below); warehouse +400 materials, +200 food, +3000 ammo, +300 fuel; water_tower +300 water. Excess is lost.

### Power upgrade

- Wind: one global wind value 0..1, slowly varying (smooth noise, period ~1–3 in-game hours) and a wind direction
  (radians); `get_state.wind`, `wind_dir`. Windmill output = 8 kW × wind^1.5.
- Batteries charge from surplus and discharge on deficit (efficiency 0.9), per connected grid.
- **Switchboard** (automatic, per grid): order wind → batteries → generators. Generators only start when batteries are
  below `gen_threshold` (default 10 %) and production is short. Option `set_power_rule("quiet_nights", bool)`: generators
  never run at night (noise), even if consumers lose power. Generator smoke and noise only while running (already so).
- `get_state` adds: `battery` (kWh stored, existing key now real), `battery_capacity`, `wind`, `wind_dir`, `generators_running`.

### `get_state()` additions

```
survivors: int, survivors_max_housing: int, idle: int,
food: float, food_cap: float, water: float, water_cap: float,
materials_cap: int, ammo_cap: int, fuel_cap: float,
food_rate: float, water_rate: float      # net per in-game hour (production - consumption)
morale: float, morale_reasons: Array     # [{key: "MORALE_FOOD_OK", amount: +5}, ...] i18n keys
job_priority: PackedStringArray
```

### New methods

| Method | Returns |
|---|---|
| `get_survivors()` | `Array` of `{id, name, portrait, job_kind, job_cell}` |
| `set_job_priority(order: PackedStringArray)` | void |
| `set_power_rule(rule: String, value)` | void (`quiet_nights`: bool, `gen_threshold`: float 0..1) |
| `get_cell_info` | adds `jobs: int, jobs_filled: int, production: float, stored: float` when relevant |

### New signals

`survivor_arrived(name: String)`, `survivor_left(name: String, reason_key: String)`,
`survivor_died(name: String, cause_key: String)`, `shortage(resource: String)` (once when it hits 0).

### Rendering

Fields: tilled soil patch with crop rows that grow over the day (scale/colour), trampled → flattened brown.
Farmhouse/warehouse/tents: simple readable low-poly with house-style palette. Windmill: lattice mast + 3 blades
rotating with wind speed and facing `wind_dir`; aviation-red light at night (#FF3B2F). Battery: container with
status LED. Water tower on legs. Survivors are drawn as small figures walking between the command post and their job
(MultiMesh, reuse the humanoid mesh with a different colour/no shamble, simple walk); gunners stand on MG towers.

### UI (DesignPiet)

Build bar gets categories (Defence / Power / Food & water / Base) with the same hotkey scheme (1–5 within the open
category, Tab cycles categories). Top bar adds food, water (with net rate arrows), survivors (count/housing) and morale.
A **Base panel** (hotkey B, left side): survivor list with portrait + name + job, job priority drag-to-reorder
(or up/down buttons), morale breakdown. Power panel (in the overlay): production by source, battery bar, switchboard
toggles. All text EN + NL.

## Contract changes (3a, C++)

Deviations and clarifications from implementing the step 3a contract. UI code can rely on these.
Numbers live in `src/core/game.h` (economy block).

- **Footprint anchor:** for multi-cell kinds the `cell` passed to `can_place`/`place` is the **top-left (min x,
  min y) of the rotated footprint**. Footprints turn in 90° steps: `(rotation / 2) % 2 == 1` swaps w and h.
  New helper `get_footprint(kind, rotation) -> Vector2i` (rotated size; `(1,1)` for 1×1 or unknown kinds).
  `can_place` adds `cells: PackedVector2Array` (all footprint cells) for multi-cell kinds when the anchor is on the map.
  `ERR_FOOTPRINT_BLOCKED` is used whenever any cell of a multi-cell footprint is off the map, water/house or
  occupied; 1×1 kinds keep `ERR_NOT_BUILDABLE` / `ERR_OCCUPIED`. `demolish`/`get_cell_info` accept any footprint cell.
- **Field "only by day"** means production only; fields can be placed at any time. Crops are drawn growing from
  06:00 to 20:00 and stay ripe through the night.
- **Start:** 6 survivors, 40 food, 40 water. **The command post houses 4**: `survivors_max_housing` = 4 + 4 per tent.
  Arrivals at dawn need `survivors < housing + 2` (the 2 "sleep outside" with a morale penalty), so a new game
  gets no arrivals until a tent is built. `food_surplus_days` in the arrival chance = `food / survivors` (days of
  food in stock); deaths count over the last 3 days.
- **What blocks:** every new building except the field blocks movement and is attacked like a wall (flow-field
  cost from its HP band, like walls). Fields are walkable; each walker standing in a field tramples it for
  0.5 HP/s. Auto repair restores fields too.
- **Repair crew:** the `repair` category has **4 slots** (only while auto repair is on). Each crew member repairs
  one cell at once; below 30 morale `max(1, floor(crew × 0.6))`. `repairing` is therefore 0..4. With auto repair
  off, nobody is put on the crew.
- **Job filling:** slots are filled in priority order, within a category **nearest the command post first**
  (footprint centre to command post centre; equal distances in structure order); survivors keep their current slot
  if it is still among the slots that get filled (stable assignments). An MG tower fires as soon as a
  gunner is **assigned** (the figure walks there, but the gun does not wait for it). An unmanned tower keeps its
  searchlight (power) but does not track or fire. The water pump only draws its 3 kW while staffed.
- **Deaths:** a worker dies with a destroyed structure only when present: gunners always, other workers not when at
  home at night. Cause keys `DEATH_TOWER_LOST` (MG tower) and `DEATH_BUILDING_LOST` (any other). **Tent sleepers:** at night
  survivors sleep in their tent (tents fill 4 each in structure order, the rest at the command post); a tent
  **destroyed** while they are in it kills them (`survivor_died`, `DEATH_BUILDING_LOST`). Survivors not yet in bed,
  a tent lost by day or a demolished tent: they move to the command post. Command post sleepers as before (losing it
  ends the game).
- **Leaving:** `shortage(resource)` fires once when food or water hits 0 (re-armed at ≥ 1). After 24 in-game hours
  at 0 one survivor leaves (the idle first, else the newest): `SURVIVOR_LEFT_HUNGER` / `SURVIVOR_LEFT_THIRST`.
  Morale < 10 at dawn: `SURVIVOR_LEFT_MORALE`.
- **Morale:** target = 60 + reasons, clamped 0..100; morale moves towards it at +4/h and −12/h (in-game hours).
  Reasons (`key`, amount): `MORALE_FOOD_OK` +5 (stock > 1 day), `MORALE_WATER_OK` +5, `MORALE_FOOD_SHORT` −25,
  `MORALE_WATER_SHORT` −30, `MORALE_POWERED` +5 (some supply and no unmet demand), `MORALE_HOUSED` +5,
  `MORALE_SLEEPING_OUTSIDE` −8, `MORALE_DEATHS` (−10 per death, max −40), `MORALE_BREACHES` (−2 per breached wall
  cell, max −15). Deaths and breaches recover 5 per in-game day.
- **Storage caps** are applied to income (production, demolish refunds). Losing a warehouse/water tower clamps every
  stock to the new caps. A stock set above its cap by other means is not cut.
- **Power:** windmills and batteries are grid carriers like a generator (12 m reach). `get_power_links()` has a link
  for **every carrier pair within reach, sources included** (generator, windmill, battery, pole) plus each consumer's
  attachment. The drawn cables (`rebuild_power_lines`) are a tidy subset: a minimum spanning forest over the carrier
  links (wall-hopping spans only when nothing else joins) plus the consumer drops; they sag less where they cross a
  wall and are not drawn where even a taut cable would pass through a wall or under a walkway's head room
  (`cable_max_sag`). Poles are 7.3 m tall (attach 6.9 m) so pole-to-pole spans clear the tier 7 walkway. Battery efficiency 0.9 applies on charging. **Rate limit:** each battery
  charges (grid side) and discharges at most 20 kW (`BATTERY_MAX_KW`), so a grid's batteries give at most 20 kW ×
  batteries. **Generators** start when the wind is short and either the batteries are below `gen_threshold` (or there
  are none) or the batteries cannot deliver the rest (rate limit); a running generator keeps running until its
  batteries are 15 points above `gen_threshold` (`GEN_HYSTERESIS`), so it does not flip on/off. A generator never
  starts just to charge, but while it runs anyway its spare capacity charges the batteries (after wind surplus); fuel
  is burnt for the output incl. charging. `power_sources` generator `kw` includes that charging power. `power_produced` = windmill output + generator capacity online (connected, fuelled, not held off by
  quiet nights). Power links are `powered` when their grid has any supply available. A consumer with no draw right
  now (searchlight by day) counts as `powered` when its grid has supply.
- **Survivor paths:** survivors no longer walk through walls or buildings. One shared distance field ("friendly"
  field, `Game::friendly_field()`) runs from the command post **door** (first walkable cell around it, south side
  first) over cells survivors can walk on: open ground, fields and **own gates, open or closed** (water, houses and
  every other structure block). It covers the structures' bounding box + 12 cells and is rebuilt only when
  structures are added or removed (not on gate toggles or damage). A survivor walks down the field from where it
  stands until it meets the target's own way to the door, then back up that way (CP → job and back along one tree),
  cell centre to cell centre, no corner cutting. Targets inside a building (MG tower, tent, command post, a job
  spot that is built over) end on the reachable cell next to it; survivors at home at night are hidden as before.
  A survivor with no way to its target (enclosed) stands still until the layout changes. Jobs outside the walls are
  fine (through a gate).
- **Wind:** `wind_dir` uses the yaw convention and is the direction the wind **blows towards** (generator smoke drifts
  that way; the windmill rotor faces `wind_dir + PI`). Wind is two octaves of smooth noise (2 h and 0.7 h knots).
- **`get_state()` extras:** `quiet_nights: bool`, `gen_threshold: float`, and
  `power_sources: Array` = `[{kind: "windmill", count, kw}, {kind: "generator", count, running, kw}, {kind: "battery",
  count, kw}]`. Windmill `kw` is what the connected windmills **generate** (8 kW × wind^1.5 each), not what is
  drawn; generator `kw` is the output drawn (consumers + charging); battery `kw`: + discharging, − charging. `noise_sources` can contain `"windmill"` (2 per turning windmill).
- **`get_survivors()`** entries add `category` (`"food"/"water"/"defence"/"repair"/""`). `job_kind` is the structure
  kind, `"repair"` for the crew, `""` when idle; `job_cell` is the job structure's anchor cell.
- **`get_cell_info()`**: the `production` key is only present for `field`, `farmhouse`, `hand_pump`, `water_pump`,
  `windmill` and `generator`, and `stored` (with `capacity`) only for `battery`, `water_tower` and `warehouse`; other
  cells have neither key (`jobs`/`jobs_filled` stay on every cell). `production` is per in-game hour for food/water
  buildings and kW for windmills and running generators; `stored` is kWh for a battery, the tower's share of water above the base cap for a water tower and the
  warehouse's share of materials above the base cap; those three also give `capacity`. Every structure also reports
  `origin: Vector2i` (anchor) and `size: Vector2i`.
- **Hostile input:** `set_job_priority` drops unknown names and duplicates and appends missing categories in the
  default order; it reads at most 64 entries and ignores strings over 16 characters. `set_power_rule` ignores unknown
  rules; `quiet_nights` takes any value (truthiness); `gen_threshold` accepts only int/float, NaN → 0, clamped 0..1.
- **New i18n keys emitted by C++:** `ERR_FOOTPRINT_BLOCKED`; `SURVIVOR_LEFT_HUNGER`, `SURVIVOR_LEFT_THIRST`,
  `SURVIVOR_LEFT_MORALE`; `DEATH_TOWER_LOST`, `DEATH_BUILDING_LOST`; `MORALE_FOOD_OK`, `MORALE_WATER_OK`,
  `MORALE_FOOD_SHORT`, `MORALE_WATER_SHORT`, `MORALE_POWERED`, `MORALE_HOUSED`, `MORALE_SLEEPING_OUTSIDE`,
  `MORALE_DEATHS`, `MORALE_BREACHES`. `shortage` sends `"food"` / `"water"` (not keys).

## Step 3b contract: research tree + wall tiers (upgrade in place)

Binding for slice 3b (GDD §5, §10; tier data from the fortifications idea doc, PR #5). Numbers are first-pass and
tunable; they live in `src/core/game.h` (research block). Reinder hates grinding: one node should take about one to
three real minutes with one researcher at x1 (1 in-game hour by day ≈ 34 real s).

### Points

- Two progress currencies, earned **from the same actions, both at once** (GDD decision): `rp` (Research Points)
  and `cp` (Command Points). CP is only counted in 3b (requisitions come in 3d).
- Start: 20 RP, 20 CP. Each dawn after a night: `+10 + 5 × night_number`; +5 extra when no wall cell was breached
  that night. Kills: +0.2 each (fractional, `rp`/`cp` are floats; the UI shows floor).
- Points never cap and are not stored in warehouses.

### Research tent and researchers

| kind | size | cost | HP | jobs | power | what |
|---|---|---|---|---|---|---|
| `research_tent` | 2×2 | 40 | 100 | 3 | – | Researchers work here. Blocks like other buildings. |

- New job category `research`. Default priority becomes **defence > water > food > research > repair**
  (`set_job_priority` accepts `"research"`; old 4-entry orders get it appended in the default place).
- Researchers have a **skill**: 0 Novice, 1 Specialist, 2 Expert; speed 1.0 / 1.5 / 2.0 research-hours per in-game hour.
  Skill grows with time actually spent researching (at the tent): Specialist after 24 in-game hours, Expert after 72
  more. Start survivors are Novice; an arriving survivor is a Specialist with 1 in 6 chance (seeded RNG).
- Research works day and night (the tent is lit): researchers stay at the tent at night instead of going to bed
  (the one job that runs 24 h). Morale < 30 slows them like all work. Losing the tent with them inside kills them.

### Research nodes

One global **queue** (max 8). Each research tent works on its own node: the first queued node no other tent works on
and whose prerequisites are done. A node's RP cost is **paid when it starts**; if RP is short it waits at the head of
the queue (`research_waiting_rp: true`) and the next affordable node does not jump it. Progress per in-game hour =
sum of researcher speeds at that tent. Destroying a tent pauses its node (progress kept, back in the queue head).

`queue_research(id)` also queues missing prerequisites first (in tree order). Done nodes stay done. Dequeue refunds
the RP of a started node in full.

| id | branch | RP | hours | requires | effect |
|---|---|---|---|---|---|
| `wall_t2` | construction | 10 | 2 | – | wall tier 2 wooden stake fence |
| `wall_t3` | construction | 20 | 3 | wall_t2 | tier 3 chain-link + razor wire |
| `wall_t4` | construction | 35 | 4 | wall_t3 | tier 4 wooden fortress wall (palisade) |
| `wall_t5` | construction | 55 | 5 | wall_t4 | tier 5 steel fencing |
| `wall_t6` | construction | 80 | 6 | wall_t5 | tier 6 concrete T-walls |
| `wall_t7` | construction | 120 | 8 | wall_t6 | tier 7 reinforced concrete wall |
| `reinforced_gates` | construction | 25 | 3 | wall_t3 | gate max HP ×2 (existing gates too, HP scaled) |
| `mg_drill` | defence | 15 | 2 | – | MG hit chance +10 points (35 → 45 %) |
| `searchlight_optics` | defence | 25 | 3 | mg_drill | night searchlight multiplier 2.0 → 2.5 |
| `fast_traverse` | defence | 30 | 3 | mg_drill | MG yaw speed 90 → 140 °/s |
| `groundwater_pumps` | economy | 15 | 2 | – | unlocks `water_pump` |
| `battery_banks` | economy | 20 | 3 | – | unlocks `battery` |
| `irrigation` | economy | 25 | 3 | groundwater_pumps | fields +25 % food |
| `large_storage` | economy | 30 | 4 | – | warehouse capacities +50 % |

Unlocked from the start: tier 1 walls, gate, mg_nest, generator, pole and every 3a kind except `water_pump` and
`battery`. `can_place` for a locked kind: `{valid: false, reason: "ERR_NOT_RESEARCHED", requires: "<node id>"}`.
Names/descriptions are UI i18n keys `RESEARCH_<ID>` / `RESEARCH_<ID>_DESC` (uppercase id); C++ sends ids only.

### Wall tiers

| tier | name key | HP | cost / cell | solid (blocks ground fire) | walkway |
|---|---|---|---|---|---|
| 1 | `WALL_T1` crowd barriers + barbed wire | 100 | 5 | no | no |
| 2 | `WALL_T2` wooden stake fence | 180 | 8 | no | no |
| 3 | `WALL_T3` chain-link + razor wire | 260 | 12 | no (see-through) | no |
| 4 | `WALL_T4` wooden fortress wall | 420 | 20 | yes | yes |
| 5 | `WALL_T5` steel fencing | 600 | 26 | no (gaps) | no |
| 6 | `WALL_T6` concrete T-walls | 900 | 40 | yes | yes |
| 7 | `WALL_T7` reinforced concrete wall | 1400 | 60 | yes | yes, wide |

- Every wall cell has a `tier`. Flow-field cost keeps using HP bands, so the dead still pick the weakest section.
- `solid`/`walkway` are exposed now but have no gameplay effect in 3b (line of sight and wall guards come in 3d;
  tier 4 flammability in 3c). MG towers on walls keep working on every tier.
- Gates stay one type (150 HP, ×2 with `reinforced_gates`).
- New walls are built at the **selected tier** (`build_wall_line(from, to, tier := -1)`, -1 = best researched).
  `preview_wall_line(from, to, tier := -1)` adds `tier`; an unresearched tier gives `valid: false`,
  `reason: "ERR_NOT_RESEARCHED"`.
- **Upgrade in place:** `preview_upgrade(from, to, tier := -1) -> {cells, cost, valid, tier, reason}` and
  `upgrade_walls(from, to, tier := -1) -> int` (cells ordered) take the same snapped line as wall drawing and select
  existing wall cells on it with a lower tier (gates and other cells skipped). Cost = difference of cell costs,
  **paid at order**. Also `upgrade_section(cell, tier := -1) -> int`: the connected run of same-tier wall cells
  through `cell` (8-neighbour, max 256 cells).
- Ordered cells go into an **upgrade queue** worked by the repair crew **after** repairs (repairs first). Each crew
  member works one cell at once; a cell takes `UPGRADE_MIN[t] = 10 × t`
  in-game minutes per crew member (tier 7 = 70 min). While upgrading the cell keeps its old tier and HP and stays a
  wall (partly defended); when done it becomes the new tier with HP raised by the max-HP difference (damage kept).
  With auto repair off the queue still runs (the crew slots stay for upgrades while the queue is non-empty).
  A cell destroyed mid-upgrade drops out of the queue and refunds its cost difference.
- `demolish` refunds 50 % of the cell's current tier cost.

### `get_state()` additions

```
rp: float, cp: float,
research: Array            # active nodes: [{id, progress: 0..1, tent: Vector2i, rate: float}] (rate = hours/hour)
research_queue: PackedStringArray
research_waiting_rp: bool
researchers: int
best_wall_tier: int        # highest researched tier
upgrading: int             # wall cells in the upgrade queue (incl. in progress)
```

### New methods

| Method | Returns |
|---|---|
| `get_research_tree()` | `Array` of `{id, branch, cost, hours, requires: PackedStringArray, unlocks: PackedStringArray (kinds or "wall_t3"), state: "locked"/"available"/"queued"/"active"/"done", progress: 0..1}` in tree order |
| `queue_research(id)` | `bool` (false: unknown, done, queue full) |
| `dequeue_research(id)` | `bool` |
| `preview_upgrade`, `upgrade_walls`, `upgrade_section` | see above |
| `get_cell_info` | wall cells add `tier`, `upgrading: bool`, `upgrade_progress: 0..1`, `upgrade_to: int` |
| `get_survivors()` | entries add `skill: int` (0..2) and `skill_progress: 0..1` towards the next level |

### New signals

`research_started(id)`, `research_completed(id)`, `points_earned(rp: float, cp: float, reason_key: String)` (dawn
only: `POINTS_NIGHT_SURVIVED`, `POINTS_NO_BREACH`), `researcher_promoted(name, skill)`.

### Rendering (C++)

One wall MultiMesh per tier (still batched), each readable at gameplay zoom: 1 grey barriers + wire, 2 angled
sharpened stakes, 3 chain-link panels on posts with razor coil on top, 4 tall log palisade with inner walkway,
5 welded steel panels with I-beam posts and rust, 6 grey T-wall blocks with scaffold walkway behind, 7 tall poured
wall with parapet and wide walkway. Corners/diagonals like today. Damage states at 75/50/25 % as today. A cell being
upgraded shows a scaffold + hazard tape overlay and the crew figure working at it. Research tent: army tent (olive
canvas) with a table, lamp glow at night, antenna.

### UI (DesignPiet)

- **Research panel** (hotkey `T`, top-bar button with RP count): the three branches as columns of node cards
  (icon, name, RP, hours, state), lines to prerequisites, click = queue (with prerequisites), right-click/×  =
  dequeue. Queue strip with progress bars, researcher count and speed; a clear "waiting for RP" state.
  Columns that do not fit side by side wrap to the next line and the tree scrolls (wheel, scroll bar, focus);
  header, queue and detail strip stay in place.
- Top bar: RP and CP counters (with the dawn gains as a toast via `points_earned`).
- **Wall tool:** tier chips (only researched tiers enabled, locked ones show the lock and node name) and the cost
  per cell; drawn preview uses the tier colour. **Upgrade tool** in the Defence category: drag along a wall,
  preview shows the cells and total cost; selecting a wall cell shows its tier and an "Upgrade section to Tn" button.
- Build tiles of locked kinds show a lock and "Research: <node>" instead of the cost.
- Base panel: researcher skill badge (Novice/Specialist/Expert) next to the job.
- Alert feed: research completed, researcher promoted.
- All text EN + NL.

## Contract changes (3b, C++)

Deviations and clarifications from implementing the step 3b contract. UI code can rely on these.
Numbers live in `src/core/game.h` (step 3b block); the research logic is in `src/core/game_research.cpp`.

- **`mg_drill`** adds +10 points to the *current* hit chance: **25 → 35 %** (the contract's "35 → 45 %" predates
  the balance pass that set 25 %). The searchlight multiplier applies after it (×2, ×2.5 with `searchlight_optics`).
- **Job priority:** default `["defence", "water", "food", "research", "repair"]`. When `"research"` is missing from
  an order passed to `set_job_priority` (old 4-entry orders) it is inserted **directly in front of `"repair"`**;
  other missing categories are still appended in the default order (so `["repair"]` becomes
  `["research", "repair", "defence", "water", "food"]`). `job_priority` in `get_state()` always has 5 entries.
- **Research tent:** blocks and is attacked like other buildings. Researchers walk to the tent and stay there at
  night (hidden inside it, like sleepers). A tent destroyed with researchers assigned kills them whenever they are
  present (day or night), `DEATH_BUILDING_LOST`; a researcher's own sleeping tent being lost at night does not kill
  them (they are at work). A tent only **starts** a node while at least one researcher is assigned; research
  progress counts assigned researchers (like production in 3a), skill only grows while the researcher is actually
  **at** the tent. `rate` = sum of skill speeds × morale work speed (0.6 below 30 morale).
- **Queue rules:** `queue_research(id)` returns `true` when the node is already queued (nothing changes); `false`
  for unknown ids, done nodes, ids over 32 characters, after game over, or when the node plus its missing
  prerequisites would not fit in the 8-slot queue (**all or nothing**). The queue contains the active nodes too.
  `dequeue_research(id)` also removes every **queued node that needs it** (directly or through a chain), refunds
  the RP of each started one in full and resets its progress to 0. A destroyed or demolished tent pauses its node
  (payment and progress kept) and moves it to the **head** of the queue; the next tent with researchers resumes it
  without paying again and without a new `research_started`. `research_started` fires only when RP is paid.
  A tent that **no longer has researchers assigned** lets go of its node too (DevPiet review fix: it used to hold it
  as `active` at rate 0, so a newly staffed tent paid for the next node instead): payment and progress are kept and
  the node **keeps its queue position** (state back to `queued`); a staffed free tent resumes it in the same step,
  free, without a new `research_started` (researchers moved to a nearer tent simply carry on with it).
- **Waiting for RP:** a tent that is free (has researchers, no node) and reaches an unpaid node it cannot afford
  sets `research_waiting_rp: true`; no unpaid node behind it starts, but an already paid (paused) node behind it
  may be resumed. With no tent or no free tent the flag is `false`.
- **`get_research_tree()` states:** `done`, `active` (a tent works on it), `queued`, `available` (prerequisite
  done or none), `locked`. `requires` holds at most one id (every node has a single prerequisite). `unlocks` is
  `["wall_tN"]` for wall nodes, `["water_pump"]` / `["battery"]` for the two economy unlocks, else empty.
  `hours` is a float.
- **Points:** `points_earned(rp, cp, key)` is emitted at dawn once with `POINTS_NIGHT_SURVIVED` (10 + 5 × night)
  and once more with `POINTS_NO_BREACH` (+5) when no wall cell was breached that night. Kill points are added
  silently (0.2 per kill, every kill is an MG kill). RP and CP are always equal in 3b.
- **Locked kinds:** `can_place` checks the lock right after `ERR_GAME_OVER` / `ERR_UNKNOWN_KIND` (before map and
  materials checks) and still reports `cost`; the `requires` key is only present for `ERR_NOT_RESEARCHED`.
- **Wall tier argument** (`preview_wall_line`, `build_wall_line`, `preview_upgrade`, `upgrade_walls`,
  `upgrade_section`): any value `< 1` means best researched, values `> 7` are taken as 7.
- **`preview_wall_line`** adds `tier` and `reason` (`""` when valid or when nothing on the line needs building;
  otherwise `ERR_GAME_OVER`, `ERR_NOT_RESEARCHED`, `ERR_OFF_MAP`, `ERR_OCCUPIED`, `ERR_NOT_BUILDABLE` or
  `ERR_NO_MATERIALS`). `cost` uses the tier's cost per cell.
- **Upgrades:** `preview_upgrade` / `upgrade_walls` walk the same snapped line but simply stop at the map edge (an
  off-map end is not an error). Only `wall` cells with a lower tier that are **not already in the upgrade queue**
  are selected (one order per cell; gates, MG towers on walls and other cells are skipped). Same dictionary as
  `preview_wall_line` (`cells, cost, valid, tier, reason`; reasons `ERR_GAME_OVER`, `ERR_NOT_RESEARCHED`,
  `ERR_NO_MATERIALS`, or `""` when there is nothing to upgrade). `upgrade_section` follows wall cells of the same
  tier as `cell` (8-neighbour; gates and MG towers break the run), at most 256, breadth first from `cell`.
  **New: `preview_upgrade_section(cell, tier := -1) -> Dictionary`** (same keys) for the "Upgrade section" button.
  The returned `int`s are the number of cells ordered.
- **Upgrade work:** the crew re-picks targets every 0.5 s like repairs: repairs first, then the oldest orders, and
  (like repairs) not on a cell with a walker within 15 m. Progress is in in-game minutes (10 × target tier per
  cell per crew member), so it runs faster at night like everything else. Upgrading by day keeps the construction
  noise at the repair level. With auto repair off the 4 crew slots exist only while the queue is non-empty (job
  assignments change when the first order is placed and when the last one finishes). Removing a queued cell in
  any way (destroyed, demolished, replaced by a gate or a wall-mounted MG) refunds its paid difference (capped
  like other income); demolish additionally refunds 50 % of the cell's current tier cost.
- **Wall-mounted MG:** keeps the wall's tier (`max_hp` = 200 + that tier's HP, `hp` = 200 + the wall's HP);
  demolishing the MG leaves a full-HP wall of that tier.
- **Effects:** `reinforced_gates` doubles max HP of existing gates (HP scaled) and of gates built later.
  `irrigation` adds +25 % to the field's multiplier (additive with the farmhouse boost: `1 + 0.25 × farmhouses +
  0.25`). `large_storage` ×1.5 on every warehouse capacity (materials, food, ammo, fuel); `get_cell_info` of a
  warehouse reports the larger `capacity`.
- **`get_cell_info()`**: wall cells add `tier`, `solid`, `walkway`, `upgrading`, `upgrade_to` (0 when not
  queued) and `upgrade_progress`; a wall-mounted MG tower adds `tier`, `solid`, `walkway` (of its wall) only.
- **`get_survivors()`**: `skill_progress` is 1.0 for an Expert. `category` can be `"research"`.
- **New method `get_wall_tiers() -> Array`** of `{tier, hp, cost, solid, walkway, requires: String ("" for tier
  1), researched: bool, upgrade_minutes}` for the tier chips.
- **Render:** `Structure::tier` is the tier the renderer reads; `DPWorld::WallPanels` has a `tier` per wall
  structure; walls of all tiers still use the tier-1 look in one batched MultiMesh. A completed upgrade bumps
  `Game::walls_tier_version` (DevPiet review: not `structures_version`, which also rebuilt every structure visual,
  the power lines, the survivor distance field and every survivor's path for a change that moves nothing); the
  renderer then runs `rebuild_walls()` alone, so per-tier meshes can be swapped there.
- **Render, per-tier walls (DesignPiet):** `src/godot/dp_walls.cpp` builds per tier one merged mesh for an
  orthogonal half-link, one for a diagonal half-link and one for the post/column at the cell centre (21
  MultiMeshes, one shared wall shader). Half-links face their local +X towards the command post, so walkways
  and scaffolds land on the inside. Damage: the body tints towards Flare (32 steps, as before) and the shader
  adds soot/chips at 75/50/25 % HP and a slight outward lean at 50/25 %; `update_wall_colors()` only rewrites
  instance custom data. Wall instances carry a white colour slot because the Compatibility renderer misreads
  custom data without one. Upgrading cells (core upgrade queue; no version counter, the renderer hashes the
  queue each frame) get a batched scaffold + hazard tape overlay sized for the target tier (3 MultiMeshes).
  `wall_top_height(tier)` (dp_world.h) is the visual top per tier; wall-mounted MG decks use
  `mg_deck_height(on_wall, tier)` = max(1.9, top + 0.15) (tier 7: 5.2 m, the stand sits on the wall top), and
  tracers, arc preview, cable attach point and the gunner figure follow it. Research tent: olive army tent
  with awning, field table, lantern and antenna; doorway/windows/lantern glow and a warm light at night.
- **Render, graphics phase 3 (DesignPiet):** the wall shader reads a surface material id per vertex
  (UV2.y: plain, wood across / along, painted steel, concrete, galvanised, fabric; plus a break height for
  stakes and logs) and draws procedural detail from the shared DPLook noise tile: grain, knots, rust runs,
  chips, concrete mottle, cell-edge seams, rain streaks, moss, ground grime, vertex AO. Damage from HP adds
  pixel-wide cracks and spalls (concrete), splinters and char (wood), dents (steel) and broken stakes/logs
  above 45 % damage. `walls::set_detail(meshes, quality)` turns the detail off on Low (set on preset change).
  Walkway ends (tiers 4, 6, 7) get cap meshes per [variant][side] (railing, ladder to a higher walkway, step
  block to a slightly lower one), batched like the links and chosen in `rebuild_walls()`. Scaffolds have a
  shadow-only proxy batch. Tier 4 tops at 3.28 m (`wall_top_height` 3.35) so a soldier's rifle clears the
  stake tips; tier 6/7 feet reach 0.6 m below ground (no light gaps on slopes).
  MG towers, gates, generator, battery, windmill, warehouse, water tower, tent, pumps, farmhouse, poles and
  the map houses are merged vertex-colour models (`src/godot/dp_buildings.*`, MeshBuilder in `dp_mesh.h`,
  drawn with the weathered `m_model_`; house panes with `m_glass_`): one draw call per model (per moving part
  for turret, gun, lamp, gate leaf, windmill head and blades) instead of one per box.
- **Dev helpers (debug builds only, visual testing):** `debug_add_materials(amount)` (ignores the cap; the total saturates at 1 000 000) and
  `debug_damage(cell, hp_fraction_lost)`.
- **Dev helper (debug builds only):** `debug_complete_research(id)` completes a node and its prerequisites now,
  free (used by `game/dev/smoke_test.gd` to unlock `water_pump` / `battery`). Core: `Game::complete_research_now`,
  and `Game::damage_structure` is public (tests).
- **Hostile input:** research ids longer than 32 characters are ignored before conversion; unknown ids return
  false; NaN `rp` never affords a node; queue capped at 8; sections capped at 256 cells; line ends of any int value
  are safe (64-bit snapping, walk stops at the map edge).
- **New i18n keys emitted by C++:** `ERR_NOT_RESEARCHED`, `POINTS_NIGHT_SURVIVED`, `POINTS_NO_BREACH`. Research ids
  (`RESEARCH_<ID>` keys are built by the UI) and `"research"` as a job category.

## Step 3c contract: HQ and logistics (HQ bunker, barracks, rations, whole-wall upgrade, bodies)

Binding for slice 3c (GDD §5.1, Reinder's core mechanics update). Core mechanics only: models are clean and readable,
but extra 3D effects come in 3g. Numbers in `src/core/game.h`, first-pass and tunable.

### HQ bunker (command post upgrade)

- New research node `hq_bunker` (construction, 40 RP, 4 h, requires `wall_t2`).
- `upgrade_hq(anchor: Vector2i) -> bool` / `preview_hq(anchor) -> {valid, cost, cells, reason}`: the command post (2×2)
  becomes the **HQ bunker, 4×4**. `anchor` is the top-left of the 4×4 footprint; it must contain all 4 command-post
  cells, the other 12 cells must be buildable and free (`ERR_FOOTPRINT_BLOCKED`), and the node must be done
  (`ERR_NOT_RESEARCHED`). Cost 300 materials, paid at order.
- **Construction:** 6 in-game hours (no crew needed; the HQ is built by High Command engineers). While building, the
  command post keeps working as before; the 12 new cells are a construction site (blocks movement, attackable, 400 HP
  shared with the post: if the post is lost the game ends as before). `get_state.hq = {stage: 0 command post / 1 building
  / 2 bunker, progress: 0..1, anchor: Vector2i}`. Signal `hq_completed()`.
- **Bunker:** kind stays `command_post` in `get_cell_info` with `stage: 2`, footprint 4×4, max HP 4000 (damage kept as a
  fraction), houses **8** (instead of 4), has **4 research slots** (category `research`, works like a research tent,
  researchers inside are safe until the bunker falls), and a **roof helipad** (`get_state.helipads: int`, 1 for the
  bunker). Losing the bunker = game over (as the post). Survivor paths: door on the south side, as now.

### Barracks

| kind | size | cost | HP | jobs | power | unlock |
|---|---|---|---|---|---|---|
| `barracks` | 3×2 | 120 | 400 | 0 | 2 kW (lights, at night) | research `barracks` (defence, 25 RP, 3 h) |

Houses 8. Housing = post/bunker + 4 per tent + 8 per barracks. Blocks like other buildings. In 3d soldiers live here.

### Supplies from High Command (rations)

- Food comes by default from **daily supply deliveries**, not from farms. Each day at **10:00** a supply helicopter
  arrives: it lands on a helipad if there is one (bunker roof), else on the **landing zone** = the nearest free 3×3
  of open ground within 20 cells of the post (none: it drops a crate on the post). It brings:
  food `= survivors × 1.5`, ammo `600`, fuel `40 L`, water `0` (water stays local), capped by storage.
  (Ammo and fuel grow by day since balance passes 4 and 6.)
- The helicopter is **loud**: it is a noise source of 40 for 60 real seconds around the landing (inbound 20 s, on the
  ground 20 s, outbound 20 s at x1 time), so a delivery can pull nearby walkers. Flight path: straight in from the map
  edge closest to the post's nearest road, then back.
- `get_state.supply = {next: "10:00", eta_hours: float, inbound: bool, landing: Vector3}`. Signals
  `supply_inbound(eta_seconds: float)` (at 09:30), `supply_delivered(food: float, ammo: int, fuel: float)`.
- Option `set_supply_rule("skip_night_noise", bool)` is not needed (deliveries are by day only).
- New research `self_sufficiency` (economy, 30 RP, 4 h): unlocks `field` and `farmhouse` (now locked at start) and
  `irrigation` moves behind it (`irrigation` requires `self_sufficiency` + `groundwater_pumps`). Existing fields keep
  working in a game started before (no save system yet, so this only matters for tests).
- Start stock unchanged (40 food); morale reasons unchanged. A survivor still eats 1 food a day: deliveries keep a
  fed base stable with a small surplus, farms make it independent.

### Whole-wall upgrade

- `preview_upgrade_loop(cell, tier := -1) -> {cells, cost, valid, tier, reason}` and
  `upgrade_loop(cell, tier := -1) -> int`: every wall cell connected (8-neighbour, through wall cells, gates and
  wall-mounted MG cells count as connections but are not upgraded) to `cell`, with a lower tier than the target,
  cap 4096 cells. **10 % cheaper** than ordering the same cells as sections (`ceil(0.9 × sum)`).
- Cells go into the same upgrade queue (ordered along the loop starting at `cell`).

### Bodies

- A killed zombie leaves a **body**: `Game` keeps a ring buffer of bodies `{pos, yaw, look, t}` (max 600, the oldest
  is reused first). A body lies 30–60 s (seeded per body) of real time at x1 (scaled with time scale, frozen while
  paused), then sinks into the ground over its last 5 s and is gone. Bodies do not block or slow anything.
- A **decal** (blood stain) stays where a body was for 120 s and fades (max 400, ring buffer).
- Rendering: one MultiMesh for bodies (the walker mesh posed lying down, same custom-data look so clothes match),
  one for decals (flat quad, alpha). No physics. API for tests only: `Game::bodies()`.

### `get_state()` additions

```
hq: Dictionary            # {stage, progress, anchor}
helipads: int
supply: Dictionary        # {next, eta_hours, inbound, landing}
bodies: int               # visible bodies (debug/perf)
```

### New methods / keys

| Method | Returns |
|---|---|
| `preview_hq(anchor)`, `upgrade_hq(anchor)` | see above |
| `preview_upgrade_loop(cell, tier)`, `upgrade_loop(cell, tier)` | see above |
| `get_cell_info` | command post adds `stage`; barracks/tent/post/bunker add `housing: int` |
| `debug_supply_now()` | debug builds only: triggers a delivery now |

### Rendering (C++)

- HQ bunker: low, wide reinforced-concrete block (4×4 cells, ~4 m high), sandbagged entrance on the south side,
  slit windows with warm light at night, antenna mast and dish, a **roof helipad** (H in a circle, edge lights at
  night). Construction stage: concrete forms, scaffolding and a crane arm over the 4×4 plot, progress visible
  (walls rise with `progress`).
- Barracks: long olive prefab hut (or large tent) with door, windows lit at night.
- Supply helicopter: a simple medium transport helicopter (two rotors not needed: one main rotor + tail rotor),
  rotating blades, landing skids, dust ring on landing, a crate/pallet dropped and then vanishing into stock.
- Bodies and decals as above.

### UI (DesignPiet)

- Command post selection: "Upgrade to HQ bunker" button (locked → research), then a placement ghost for the 4×4
  footprint that must cover the post (valid/invalid colours, cost); progress bar while building.
- Top bar: next supply time with a small helicopter icon; alert feed: supply inbound (with a "noise!" hint), delivered
  (+food, +ammo, +fuel).
- Wall selection: "Upgrade whole wall to Tn" next to "Upgrade section" (shows cell count, cost, the 10 % saving).
- Build bar: `barracks` in Base; `field` and `farmhouse` locked behind `self_sufficiency`; research panel shows the
  three new nodes.
- Base panel: housing breakdown (post/bunker, tents, barracks).
- All text EN + NL.

## Contract changes (3c, C++)

Deviations and clarifications from implementing the step 3c contract. UI code can rely on these.
Numbers live in `src/core/game.h` (step 3c block); HQ, supplies and bodies are in `src/core/game_hq.cpp`,
barracks/housing in `game_economy.cpp`, the research nodes and the whole-wall upgrade in `game_research.cpp`.

- **Research tree** now has 17 nodes, in this order: `wall_t2 … wall_t7`, `reinforced_gates`, **`hq_bunker`**,
  `mg_drill`, `searchlight_optics`, `fast_traverse`, **`barracks`**, `groundwater_pumps`, `battery_banks`,
  **`self_sufficiency`**, `irrigation`, `large_storage`. `irrigation` has **two** prerequisites:
  `get_research_tree()` gives `requires: ["groundwater_pumps", "self_sufficiency"]` (the 3b note "at most one id" no
  longer holds; every other node still has 0 or 1). It is `available` only when both are done. `queue_research`
  queues every missing prerequisite in tree order (`irrigation` from scratch queues 3 nodes, all or nothing);
  `dequeue_research` of either prerequisite also drops `irrigation`. `unlocks` of `self_sufficiency` is
  `["field", "farmhouse"]`, of `barracks` `["barracks"]`. Core: `ResearchInfo::prereq2`, `unlocks` is a
  comma-separated string.
- **Locks:** `field` and `farmhouse` give `ERR_NOT_RESEARCHED` / `requires: "self_sufficiency"`; `barracks` gives
  `requires: "barracks"`. Fields built before (tests) keep producing.
- **HQ bunker (`preview_hq(anchor)` / `upgrade_hq(anchor)`):** `preview_hq` returns `{valid, cost: 300, cells,
  reason}` plus `requires: "hq_bunker"` for `ERR_NOT_RESEARCHED`. `cells` = the 16 footprint cells whenever the
  anchor is within 4 cells of the map (else empty), also when invalid, for the ghost. Reason order: `ERR_GAME_OVER`,
  **`ERR_HQ_ALREADY`** (new key: already building or built), `ERR_NOT_RESEARCHED`, **`ERR_HQ_MUST_COVER_POST`** (new
  key: the 4x4 does not contain all four post cells, i.e. anchor not in `post - 2 … post` on both axes),
  `ERR_FOOTPRINT_BLOCKED` (one of the 12 new cells off the map, water/house or occupied; forest is fine, trees are
  cleared), `ERR_NO_MATERIALS`. Paid at order.
- **Construction (stage 1):** the post and the 12 site cells are **one structure with one HP pool**: at order the
  post's `max_hp` and `hp` grow by 400 (1500 → 1900 undamaged). Every footprint cell reports `structure:
  "command_post"`, `stage: 1`, `origin` = anchor, `size` = (4, 4), the pool's `hp`/`max_hp`, and
  **`construction_site: true`** on the 12 site cells (false on the 4 post cells). Site cells block, are attacked like
  the post and auto-repaired like it; the pool reaching 0 is `GAME_OVER_COMMAND_POST_LOST` as before. Progress is
  6 in-game hours (`get_state.hq.progress`, also `progress` in `get_cell_info` of the post). The post keeps housing 4
  and has no research slots until done. Building by day makes construction noise once (like placing).
- **Completion (stage 2):** `hq_completed()` fires; max HP 4000 with the HP **fraction of the 1900 pool** kept;
  `get_command_post_cell()` becomes the **bunker anchor** (top-left of the 4x4; before that it stays the 2x2 post,
  also during construction); `get_cell_info` of the bunker: `structure: "command_post"`, `stage: 2`, `jobs: 4`,
  `housing: 8`. `get_state.hq.anchor` is `(-1, -1)` before `upgrade_hq`. The command post can't be demolished in any
  stage (`demolish` returns false on every footprint cell).
- **Bunker research slots:** category `research`, 4 slots, filled like tent slots (nearest the command post first, so
  the bunker comes before tents). The bunker works its own node like a tent (`get_state.research[].tent` = bunker
  anchor). Researchers in it are hidden at night and die only with the bunker (= game over).
- **Survivor paths, bunker occupants (review fix):** a survivor heading for or leaving a cell of the command post
  footprint looks for a walkable cell up to 3 cells away (2 elsewhere), so bunker researchers and sleepers are not
  `stuck` when only the west/north sides of the 4x4 are open (its centre cell is 3 cells from those edges).
- **Survivor paths:** the friendly field's door is the first walkable cell around the **whole footprint** (post 2x2,
  site/bunker 4x4): south side west to east, then east and west (bottom up), north, corners. Idle loitering, the
  repair crew's waiting spot and new arrivals moved south with the bigger footprint.
- **Housing:** `survivors_max_housing` = post 4 (bunker 8) + 4 per tent + 8 per barracks. Sleepers fill tents and
  barracks **in structure order** (4 / 8 each), the rest sleep in the post/bunker. A barracks destroyed at night kills
  the sleepers inside (like a tent). `get_cell_info` adds `housing: int` for the command post (4 or 8), tents (4) and
  barracks (8). **New `get_state.housing = {post, tents, barracks}`** (beds per part) for the Base panel breakdown (core: `Game::housing_parts()`).
- **Barracks:** 3x2, 120, 400 HP, blocks and is attacked like other buildings, a power consumer (attaches to
  poles like a water pump) drawing 2 kW at night only (lights); it is not a job building. Unpowered barracks still house 8.
- **Supplies, timing:** touchdown at **10:00** every day (day 1 included). The helicopter enters the map **20 s
  (x1) before touchdown, ≈ 09:25**; `supply_inbound(eta_seconds)` fires at **09:30** with the game seconds left to
  touchdown (≈ 17 s, = real seconds at x1), so the helicopter is already on its way when the alert shows. Goods are
  added **at touchdown**; `supply_delivered(food, ammo, fuel)` reports what was actually added after the caps (0 when
  a stock is full; nothing is ever cut). Then 20 s on the ground and 20 s outbound (gone ≈ 11:10). Times are game
  seconds, so x3 speed shortens the real window to 20 s.
- **Supplies, noise:** `noise_sources` contains **`{kind: "helicopter", amount: 40}`** for exactly the 60 s of the
  flight (inbound, ground, outbound). The helicopter is also an attractor: walkers within 25 m of it jog.
- **Supplies, landing:** helipad (bunker) → bunker centre (roof). Else the landing zone: the nearest 3x3 of grass,
  sand or road with no structure (no forest/trees, water, houses), centre within 20 cells (Euclidean) of the post
  centre. None: a crate is dropped on the post (the helicopter hovers 8 m up). The choice is made when the flight
  starts. **`get_state.supply`:** `next: "10:00"` (always), `eta_hours` (in-game hours to the next touchdown; while
  inbound the time left), `inbound` (true from 09:25 until the helicopter has left, i.e. also on the ground and
  outbound), `landing` (Vector3 on the terrain: of the flight under way, otherwise where the next one would land now;
  for the helipad it is the ground under the bunker centre, the roof is ~4 m above).
  **`phase`** (String): `"idle"`, `"inbound"`, `"landed"`, `"outbound"`: the flight under way (debug show flights
  included; `"landed"` also for a crate hover). **`delivered_today`** (bool): today's 10:00 delivery has been handed
  in (true from touchdown until midnight; `debug_supply_now()` does not set it). Core: `Game::supply_phase_name()`,
  `Game::supply_delivered_today()`.
- **Supplies, timing on the clock (review fix):** the inbound leg of the 10:00 flight is timed on the game clock
  (`t = (clock - 09:25) / rate`), so touchdown is the first substep at or after 10:00 also after a big step or float
  drift of the clock; the ground and outbound legs run on game seconds as before (loud window 60 s, ±1 substep).
  Core: `SupplyFlight::scheduled` (false for a debug show flight).
- **`debug_supply_now()`** (debug builds only): adds the goods **at once** (`supply_delivered` right away) and, if no
  flight is under way, starts a show flight (inbound/ground/outbound with the noise) that brings nothing more. The
  10:00 delivery still comes. Core: `Game::debug_supply_now()`.
- **Whole-wall upgrade (`preview_upgrade_loop(cell, tier := -1)` / `upgrade_loop(cell, tier := -1)`):** same
  dictionary as `preview_upgrade`. `cell` must be a wall, gate or wall-mounted MG cell (else empty, `valid: false`,
  `reason: ""`). Connectivity is 8-neighbour through walls of **any tier**, gates and wall-mounted MGs; only walls
  with a lower tier than the target that are not already queued are selected. Order: depth first from `cell`,
  orthogonal neighbours first, so the cells run along the wall from `cell` (jumps only where it passes gates/MGs or
  branches). Cap 4096 selected cells. `cost = ceil(0.9 × sum of the per-cell differences)`; each queued cell records
  its share (floor 90 %, the rounding rest on the first cells), so removing a queued cell refunds its discounted
  share and all shares add up to the price. Reasons as `preview_upgrade`.
- **Bodies:** every killed walker (MG kill or any other `Horde::kill`) leaves a body and a decal. Ages run on game
  seconds (`step(dt)` is already scaled), so they freeze while paused and go 3x faster at x3. Lifetime 30–60 s from a
  hash per body (not the game RNG, so bodies never change horde spawns or hit rolls); it sinks 0.5 m over its last
  5 s. Decals: 120 s, alpha fades linearly. Ring buffers of 600 / 400: once full the oldest slot is reused even if
  still visible. `get_state.bodies` = bodies currently visible. Core: `Game::bodies()`, `Game::decals()` (inactive
  slots have `active == false`), `Body::sink()`, `Decal::alpha()`, `Game::body_count()` / `decal_count()` (kept counts, O(1)); kills reach the game through
  `Horde::killed` (drained at the start and end of every substep).
- **Signals:** `hq_completed()`, `supply_inbound(eta_seconds: float)`, `supply_delivered(food: float, ammo: int,
  fuel: float)`.
- **New i18n keys emitted by C++:** `ERR_HQ_ALREADY`, `ERR_HQ_MUST_COVER_POST`; `"helicopter"` as a noise source
  kind; research ids `hq_bunker`, `barracks`, `self_sufficiency` (`RESEARCH_<ID>` keys built by the UI); structure
  kind `"barracks"`.
- **Render (placeholders, `dp_world_render.cpp`, section "step 3c placeholders" at the end):**
  `make_command_post_visual` (stage 0 post, stage 1 post + slab + walls scaled by progress + crane, stage 2 concrete
  block with door, sandbags, antenna and an H helipad 4 m up), `make_barracks_visual` (olive hut, windows lit at
  night), `build_supply_heli`/`update_supply_heli` (box helicopter, spinning main and tail rotor, flies
  `Game::supply_flight()`: `x, y, alt, yaw`, `alt` above the landing point's ground (+4 m on the helipad); a crate box
  on the ground while it is there unless on the helipad), `build_bodies`/`update_bodies` (bodies: the walker mesh and
  shader lying face down along its heading, same clothes/skin data, sinking; decals: flat alpha quads with the soft
  puff texture). `StructVisual::stage` rebuilds the command post visual on each stage change. DesignPiet replaces
  these functions; nothing else depends on their insides.

- **Landing zone clearance (lead; fixed after the 3c GPU check):** the airframe is not symmetric: rotor disc
  r 4.9 m, nose 4 m ahead, tail boom + tail rotor ~9 m behind. The landing zone is the nearest cell within 20 cells
  of the post with no structure within 3 cells (7×7, `SUPPLY_ZONE_CLEAR`: rotor and nose), open ground within
  2 cells (5×5), and at least one of eight headings whose tail strip (4 m wide, `SUPPLY_ZONE_TAIL` = 5 cells =
  10 m) holds no structure, tree or house. The helicopter sets down with its tail toward the most open of those
  sides (ties: toward the side it flies in from) and pedal-turns onto that heading during the descent
  (`SupplyFlight::landing_yaw`, `get_state.supply.landing_yaw`). Before, only 7 m all round was kept clear and
  the tail went through a barracks roof next to the zone. On the roof pad the tail points south-east, away from
  the antenna mast on the ground at the bunker's north-west corner (5.4 m from the pad centre).
  The 3c placeholder models are replaced by the real ones (bunker, construction site, barracks, helicopter, bodies,
  blood decals) in the step 3c section of `dp_world_render.cpp`; barracks windows light only at night when powered.

## Step 3d contract: defence on the walls (squads, CIWS, automatic turrets)

Binding for slice 3d (GDD §5.1, §6, §7.5; unit ideas in the infantry and fortifications docs, `docs/units/`). Core
mechanics first; muzzle smoke, brass and other extra effects come in 3g. Numbers in `src/core/game.h`, tunable.

### Requisitions (Command Points)

- `get_requisitions() -> Array` of `{id, cost, available: bool, reason}`; `requisition(id) -> bool` (pays CP).
  3d items: `rifle_squad` (4 soldiers, 40 CP) and `sniper_team` (2 soldiers, 60 CP, needs research `sniper_training`).
  Reasons: `ERR_NO_CP`, `ERR_NOT_RESEARCHED`, `ERR_NO_BEDS` (soldiers need free beds: each soldier takes one bed,
  barracks first, then tents/HQ; survivors and soldiers share housing).
- Delivery: a **troop helicopter** (same flight model as the supply heli, same landing rules, loud) is dispatched at
  once: ETA 20 s at x1. Signals `requisition_inbound(id, eta_s)`, `squad_arrived(squad_id)`. Max 1 troop flight at a
  time (more orders queue, max 4).

### Squads and soldiers

- A **squad** is the unit the player orders (no single-soldier control). `get_squads() -> Array` of
  `{id, kind, name ("Rifle Squad 1"), soldiers: [{name, hp, state}], order, order_cells, experience 0..3, kills}`.
  Soldiers have names (same name list as survivors) but no portraits in 3d.
- Orders: `order_squad(id, order, from: Vector2i, to: Vector2i) -> bool`:
  - `"man_wall"`: man the wall cells on the snapped line from→to (same snapping as wall drawing). Only cells with a
    **walkway** (tier 4, 6, 7) or wall-mounted MG towers count; the squad spreads over them and **patrols** back and
    forth along the section, pausing to fire. `ERR_NO_WALKWAY` when the line has no such cell.
  - `"guard"`: hold position around `from` (radius 4 cells) on open ground.
  - `"return"`: back to barracks (reserve, not fighting, sleeping at night).
  Default after arrival: `return`.
- **Line of sight** (fortifications §1.1): a soldier on the ground cannot fire through solid wall cells (tier 4, 6, 7
  and gates); tiers 1, 2, 3, 5 do not block (5 gives −25 % hit chance). On a walkway or tower: always clear, +15 %
  range, +10 points hit chance. Grid ray (DDA) over wall cells; cached per target where needed.
- Weapons (per soldier): rifle range 35 m, 1 shot per 1.4 s, hit 40 %, damage 100 (one hit kills a walker),
  1 round of ammo per shot, noise 4 per firing soldier (smoothed like MGs). Sniper: range 80 m, 1 shot per 3 s, hit
  75 %, noise 1, prefers the nearest walker that is attacking a wall. Experience: +5 points hit per level
  (Green → Regular after 25 kills or 2 nights, Veteran 75 / 4, Elite 150 / 7).
- **Danger:** walkers attack soldiers only on the ground (5 HP/s each, soldier HP 100); a soldier at 0 HP is **lost**
  (bitten soldiers are left behind, decided 2026-12-13): `soldier_lost(squad_id, name)`. A soldier standing on a wall
  cell that is destroyed falls and is lost. A squad with 0 soldiers is removed.
- Soldiers need no food in 3d beyond counting as housed people (they eat like survivors: rations scale with
  `survivors + soldiers`).

### Automatic turrets (MG nest upgrade)

- Research `auto_turret` (defence, 40 RP, 4 h, requires `fast_traverse`). Then `upgrade_turret(cell) -> bool`
  (60 materials) on an MG tower: it becomes **automatic**: no gunner job, needs **1 kW** power (unpowered = does not
  fire), hit chance −5 points, and on first detecting a target it raises an alert and waits **2 s** before firing
  (`turret_alert(cell)`; one alert per turret per 30 s). `get_cell_info` adds `automatic: bool`.

### CIWS (rotary cannon)

| kind | size | cost | HP | power | unlock |
|---|---|---|---|---|---|
| `ciws` | 1×1 | 250 | 400 | 8 kW | research `ciws` (defence, 90 RP, 6 h, requires `auto_turret` + `wall_t6`) |

- Placement: on a **tier 6 or 7 wall cell** (like a wall-mounted MG, `on_wall`) or on open ground as its own tower.
  On a wall cell below tier 6: `ERR_WALL_TOO_LOW`.
- Fully automatic, 360° (tower) / 240° (wall, centred outward), range 60 m, spin-up 1 s, then 50 rounds/s, 30 damage
  per hit, hit 30 %, targets the densest group (cell with most walkers within range). Overheats after 8 s of
  continuous fire, 5 s cool-down. Noise 45 while firing (very loud). Huge ammo use. Unpowered: does not fire.
- Modes `set_turret_mode(cell, mode)` for CIWS and automatic turrets: `"auto"` (default), `"horde_alert"` (only fires
  when ≥ 15 walkers are within range), `"last_line"` (only when a wall cell within range is below 50 % HP),
  `"hold"` (never). `get_cell_info` adds `mode`, `heat 0..1`, `spin 0..1`.

### `get_state()` additions

```
soldiers: int, squads: int, requisition_queue: PackedStringArray, troop_flight: Dictionary (like supply)
```
`noise_sources` can contain `"rifles"` and `"ciws"`.

### Research nodes added

`sniper_training` (defence, 25 RP, 3 h, requires `mg_drill`), `auto_turret`, `ciws` (above).

### Rendering (C++)

- Soldiers: the humanoid mesh in olive with helmet and rifle (sniper: longer rifle, boonie hat), walking (patrol) /
  standing aiming; muzzle flash + thin tracer per shot (batched, reuse the MG tracer system). Soldiers on walkways
  stand at walkway height (tier 4: 2.3 m, tier 6: 2.45 m, tier 7: ~5 m deck), never inside the wall. Aiming, they
  stand in a crenel between the merlons at the wall nodes (see "Soldier animation (VAT)", firing spot on a wall).
- Automatic turret: the MG tower gets a small sensor box/camera on the gun and a blinking amber light while alerted;
  no gunner figure.
- CIWS: white-grey dome (radar) above a rotating 6-barrel cluster on a mount; barrels spin with `spin`, glow orange
  with `heat`; dense tracer stream (one batched line per burst segment); tower variant on a short concrete pedestal.
- Troop helicopter: reuse the supply helicopter model (maybe a different tail number / no pallet; soldiers walk off).

### UI (DesignPiet)

- **Command panel** (hotkey `C`, top-bar CP cell opens it): requisition cards (cost, availability reason, beds),
  queue/ETA, and the **squad list** (name, soldiers with HP, order, experience chevrons, kills).
- Squad orders: select a squad in the panel (or click a soldier in the world), then tools "Man wall" (drag along a
  wall, preview highlights walkway cells, red where no walkway), "Guard here" (click), "Return". Selected squad's
  section/area drawn in the world.
- Turret selection panel: "Make automatic" button (locked → research), mode buttons (Auto / Horde alert / Last line /
  Hold) for automatic turrets and CIWS, heat and spin bars for CIWS.
- CIWS in the Defence build category (locked until research), wall placement preview shows the arc.
- Alerts: squad arrived, soldier lost (name), turret alert (click to jump), requisition inbound.
- Base panel: beds shared by survivors and soldiers.
- All text EN + NL.

## Contract changes (3d, C++)

Deviations and clarifications from implementing the step 3d contract. UI code can rely on these.
Numbers live in `src/core/game.h` (step 3d block); requisitions, squads, automatic turrets and the CIWS are in
`src/core/game_defence.cpp`.

- **Research tree** now has 20 nodes: `sniper_training`, `auto_turret`, `ciws` come right after `barracks`
  (defence branch). `ciws` has two prerequisites (`requires: ["auto_turret", "wall_t6"]`); `unlocks` of
  `sniper_training` is `["sniper_team"]` (a requisition id, not a kind), of `ciws` `["ciws"]`. Queueing `ciws` from
  scratch needs 9 nodes and does not fit the 8-slot queue (all or nothing, as before).
- **Requisitions:** `get_requisitions()` entries are `{id, cost, soldiers, available, reason, beds}` plus `requires`
  for `ERR_NOT_RESEARCHED`. Reason order: `ERR_GAME_OVER`, `ERR_NOT_RESEARCHED`, **`ERR_QUEUE_FULL`** (new key),
  `ERR_NO_BEDS`, `ERR_NO_CP`. `requisition(id) -> bool` pays the CP at order (NaN CP never affords). Ids over 32
  characters or unknown: `false`. The queue (`get_state.requisition_queue`, ids) holds every order not yet
  delivered, **including the one in the air** (head), max 4.
- **Beds:** `free_beds = housing - survivors - soldiers - soldiers ordered but not delivered` (new
  `get_state.free_beds`); ordered soldiers reserve their beds. Soldiers take **barracks beds first, then tents, then
  the post/bunker**; survivors fill the beds left in tents and barracks (structure order), the rest the post. Soldiers
  count everywhere people count: rations (`1.5 × (survivors + soldiers)`), food/water use, `MORALE_HOUSED`, the
  arrival room check. `survivors_max_housing` is unchanged (total beds).
- **Troop helicopter:** same flight model as the supply helicopter (`Game::flight_pose`, legs of 20 game s:
  inbound = the ETA, on the ground, outbound) and the same landing choice (helipad / landing zone / hover over the
  post). It is dispatched at once when nothing is in the air; the next queued order flies only after the previous
  helicopter has left (so one order every 60 s). `requisition_inbound(id, eta_s)` fires when **its** flight starts
  (`eta_s` = 20). The squad is put down at touchdown beside the door: `squad_arrived(squad_id)`. Noise: the troop
  helicopter adds another 40 to the `"helicopter"` noise source (both helicopters: 80) and is an attractor like the
  supply one. Both helicopters may use the same landing zone at the same time (no deconfliction yet).
  **Base side only** (playtest fix): the troop landing must be on the **base side** of the perimeter
  (`Game::base_side`: reachable from the post door without passing a wall or gate). If the supply heli's zone is
  not, the nearest base-side zone is used (`find_landing_zone(base_only)`); with none the troop heli hovers over
  the post door cell and the squad fast-ropes straight down (`troop_flight.crate`, no door offset). The supply heli
  itself is unchanged (survivors use gates).
  **`get_state.troop_flight`** = `{inbound: bool, phase: "idle"/"inbound"/"landed"/"outbound", id: requisition id
  in the air or "", eta_s: game s to touchdown (0 unless inbound), landing: Vector3, landing_yaw}`.
- **Squads:** `get_squads()` entries `{id, kind: "rifle_squad"/"sniper_team", name ("Rifle Squad 1" / "Sniper Team
  1", English; `number` is also given so the UI can build its own string), number, soldiers: [{name, hp, state, on_wall,
  pos: Vector3}], order: "man_wall"/"guard"/"return", order_cells: PackedVector2Array, experience 0..3, kills}`.
  Soldier `state`: `"moving"`, `"patrol"` (on the wall), `"firing"`, `"guard"` (at the guard spot), `"reserve"` (at
  home). Squad numbers count per kind and are never reused.
- **Orders:** `order_squad(id, order, from := (0,0), to := (0,0)) -> bool`. New **`preview_squad_order(id, order,
  from, to) -> {valid, reason, cells, walkway}`** for the "Man wall" tool (`cells` = the snapped line on the map,
  stopping at the map edge; `walkway` = the cells that count). Reasons: `ERR_GAME_OVER`, **`ERR_UNKNOWN_SQUAD`**,
  **`ERR_UNKNOWN_ORDER`**, `ERR_OFF_MAP` (`from` off the map), **`ERR_SQUAD_CUT_OFF`** (no soldier of the squad
  can get to the base side, e.g. outside a closed ring with no gate), `ERR_NO_WALKWAY`, **`ERR_UNREACHABLE`**
  (walkway cells on the line, but none climbable from the base side; such cells are left out of `walkway`),
  **`ERR_NO_GROUND`** (guard: no walkable cell within 4 cells), **`ERR_OUTSIDE_PERIMETER`** (guard: walkable cells,
  but none on the base side). Walkway cells: walls of tier 4/6/7 and wall-mounted MG towers (a CIWS cell does not
  count). `return` ignores the cells.
  - `man_wall`: the walkway cells are split into runs of adjacent cells; soldier k of n gets stretch
    `[k·m/n, (k+1)·m/n − 1]` (clipped to one run; more soldiers than cells share cells). A soldier walks on the
    **soldier field** to the foot of its first cell (on the base side: a corner cell is mounted from the diagonal
    inside cell), climbs straight onto it and then patrols its stretch cell by cell at
    0.6 × walking pace, pausing 2.5 s at each end and standing still while it has a target. On a wall it **only
    stands on walkway cells** of its stretch. When the section changes (cells destroyed, demolished, rebuilt, or a
    wall tier upgrade that adds or takes away a walkway, e.g. 3 → 4 or 4 → 5) the squad re-spreads; with no walkway
    left it gets `return`. Soldiers on a demolished cell step down (not lost). Re-mounting a manned cell in place
    keeps them on it while it stays a walkway: an MG tower put on the wall cell, or a wall-mounted MG demolished back
    to a tier 4/6/7 wall (a CIWS on the cell, a gate or a low wall: they step down).
  - `guard`: spots spread about 2 cells round `from`, each the nearest walkable base-side cell within 4 cells.
  - **Soldier routing** (playtest fix): soldiers path on the *soldier field*, a second Dijkstra over the friendly
    window with **gates impassable** (built lazily once per friendly rebuild while squads/requisitions exist), so
    with a closed ring no soldier route leaves the inside, not even through an own gate. A soldier that is not on
    the base side follows the friendly field (through a gate) until it is; a target off the base side (a bed
    outside the walls, `return`) falls back to the friendly field.
  - `return`: by day soldiers wait in front (south side) of their bed building, at night they sleep in it (hidden,
    safe from bites). In reserve and while walking to a post soldiers do not fire.
- **Line of sight / fire:** ground soldiers trace a grid DDA between their cell and the target's (end cells never
  block) over solid cells: walls of tier 4/6/7, **all gates (open or closed)** and wall mounts on a solid tier; a tier 5
  cell on the way costs 25 % (`× 0.75`). On a walkway / MG deck: no LOS check, range × 1.15, +10 points. Hit chance
  = base + 5 points per experience level (+10 on the wall), then × 0.75 through tier 5. Every shot uses 1 round
  and draws a tracer. Targets are searched every 0.5–0.65 s per soldier (staggered), also while it has none (an empty
  search is not repeated every substep, so a walker coming into range is picked up within 0.65 s); a target that
  dies, leaves the range or goes behind a solid wall is replaced in the next substep. The search uses the horde
  spatial hash when it is valid and its query is cheaper than a scan of all slots, otherwise a linear scan (same
  answer either way); snipers prefer walkers that are attacking (a structure or a soldier), then the nearest. From
  the ground candidates are tried best first, so only the walkers ahead of the first one in sight cost a ray; the
  ray runs over a per-cell line-of-sight grid rebuilt when `structures_version` or `walls_tier_version` moves.
  Hit chance is clamped to 0..1. Moving soldiers do not fire.
  `noise_sources` contains **`"rifles"`** (4 per firing rifleman, 1 per sniper, × the decaying firing activity).
  Kills count for `zombies_killed`, points (0.2) and the squad.
- **Experience:** levels from `kills` or `nights` (dawns lived through) with the contract thresholds; a promotion
  emits **new signal `squad_promoted(squad_id, experience)`** (after the kill or at dawn).
- **Danger:** walkers within 1.1 m of a soldier on the ground (not on a wall, not in bed) bite it (5 HP/s each), set
  `attacking` and stand still while biting. `soldier_lost(squad_id, name)` at 0 HP; also when the wall cell under
  a soldier is **destroyed** (falls), and when the bed building is destroyed while soldiers sleep in it (night).
  A squad with nobody left is removed. Lost soldiers do not change morale in 3d.
- **Automatic turret:** **`can_upgrade_turret(cell) -> {valid, cost: 60, reason, requires?}`** and
  `upgrade_turret(cell) -> bool`. Reasons: `ERR_GAME_OVER`, `ERR_OFF_MAP`, **`ERR_NOT_TURRET`**,
  **`ERR_ALREADY_AUTOMATIC`**, `ERR_NOT_RESEARCHED` (`requires: "auto_turret"`), `ERR_NO_MATERIALS`. The gunner slot
  goes (`jobs` 0; the gunner is reassigned, not hurt). It draws 1 kW always (plus the 2 kW searchlight at night;
  nothing in `hold`), fires only while powered, hit chance −5 points. States: idle → target seen: `turret_alert(cell)`
  (at most once per turret per 30 s) and it tracks without firing for 2 s → engaged → 5 s without a target → idle
  (the next target means another 2 s delay, with an alert only if 30 s have passed). Its searchlight lights (and
  attracts) at night when powered, like a manned tower. `get_cell_info` of an MG tower adds `automatic`, and for an
  automatic one `mode` and `alerted` (in the 2 s delay).
- **CIWS:** kind `"ciws"`, 1×1, 250, 400 HP, blocks and is attacked like an MG tower (flow cost from its HP band).
  On a tier 6/7 wall cell it absorbs the wall like a wall-mounted MG (`on_wall`, `tier`, `max_hp` = 400 + the wall's,
  losing it is a breach, demolishing it leaves a full wall of that tier); a lower wall gives **`ERR_WALL_TOO_LOW`**
  (new key); other occupied cells `ERR_OCCUPIED`. Arc: tower 360°, wall 240° centred on the direction **from the
  command post centre to the cell** (rotation ignored). `get_mg_arc(cell)` also answers for a CIWS; **new
  `get_ciws_arc_preview(cell) -> {origin, yaw_center, half_arc, range}`** for the placement ghost.
  Power: 8 kW constantly (radar) except in `hold` (0); unpowered it does not fire and spins down. Targeting every
  0.5 s (also when the last search found nothing; a target that dies or leaves the arc is replaced in the next
  substep): the grid cell with the most walkers in range and arc (ties: the nearest), target = the nearest walker in
  it; when the target dies mid-burst it switches to the nearest walker within 3 m of it (also without a valid hash),
  else it picks a new group in the next substep. Spin rises 1/s while it has a
  target (falls 0.5/s otherwise); it fires only at spin 1 and within 4° (slews 180°/s). Heat +1/8 per second of
  fire, at 1 it overheats and does not fire for 5 s (heat back to 0); not firing it cools 1/5 per second. 1 round
  per shot, tracer every 5th round. `noise_sources` contains **`"ciws"`** (45 × firing activity). `get_cell_info`:
  `automatic: true`, `mode`, `heat`, `spin`, `overheated`.
- **Modes:** `set_turret_mode(cell, mode) -> bool` only for a CIWS or an automatic MG (false otherwise, for unknown
  modes and strings over 16 characters). `horde_alert` counts walkers within the turret's range (MG 40 m, CIWS 60 m)
  and `last_line` looks for a wall/gate/wall-mount within range below 50 % HP; both are re-checked every 0.5 s.
- **Signals:** `requisition_inbound(id, eta_s)`, `squad_arrived(squad_id)`, `soldier_lost(squad_id, name)`,
  `turret_alert(cell)`, `squad_promoted(squad_id, experience)`.
- **Dev helpers (debug builds only):** `debug_add_cp(amount)` (NaN/negative ignored, total capped at 1 000 000).
  Core only (tests/bench): `Game::debug_spawn_squad(kind, x, y)`, `Game::squad_mut(id)`.
- **Hostile input:** squad ids of any int value, order/mode strings capped at 16 characters, requisition ids at 32,
  cells of any int value (lines stop at the map edge), NaN/inf in `line_of_sight` (no sight) are all safe.
- **New i18n keys emitted by C++:** `ERR_QUEUE_FULL`, `ERR_NO_BEDS`, `ERR_NO_CP`, `ERR_NO_WALKWAY`, `ERR_NO_GROUND`,
  `ERR_UNKNOWN_SQUAD`, `ERR_UNKNOWN_ORDER`, `ERR_NOT_TURRET`, `ERR_ALREADY_AUTOMATIC`, `ERR_WALL_TOO_LOW`; noise
  kinds `"rifles"`, `"ciws"`; research ids `sniper_training`, `auto_turret`, `ciws`; structure kind `"ciws"`; turret
  modes `auto`, `horde_alert`, `last_line`, `hold`.
- **Render (`dp_world_render.cpp`, section "step 3d models" at the end; DesignPiet):** soldiers are two MultiMeshes
  (rifleman: helmet, plate carrier, backpack, carbine; sniper: boonie hat, long scoped rifle) with `SOLDIER_SHADER`:
  legs swing with the walk phase, arms + rifle are one rigid piece turned about the shoulder line (carried low on
  patrol, shouldered and pitched at the target while firing), facing `heading`. On a walkway they stand on the boards
  inside the wall line (deck 2.3 / 2.47 / 4.42 m for tier 4 / 6 / 7, inset along the wall's inward normal), on an MG
  deck beside the gun; while climbing they rise onto the deck with progress. Muzzle flashes: a third MultiMesh.
  `snap_new_tracers()` moves each new rifle tracer's origin (core: the soldier's position) onto the drawn muzzle and
  each CIWS tracer's onto the barrel tip (1.6 m ahead of the elevation pivot) and adds two trailing rounds per CIWS
  tracer (stream); rifle tracers are thinner. CIWS: fixed support (concrete pedestal / steel stand straddling the
  T-wall / base plate on the tier 7 wall), white base drum, mount (yaw, clamped to the arc), elevation node (pitched at
  the target) with housing, ammo drum, radar dome and the 6-barrel cluster (spins with `spin`, glows red-orange with
  `heat`), flash + light at the tip. A wall CIWS keeps drawing its wall (like a wall MG). Automatic MG: sensor head
  (camera housing, lens, antenna) with an amber beacon that blinks with an amber light while `alerted`; searchlight
  dark in `hold`. Troop helicopter: supply airframe, beacon, rotor disc and dust rings, no pallet.
- **Bench (`core_bench`, 60 s):** 6 rifle squads manning a tier 7 ring + 4 powered wall CIWS vs 3,000 walkers topped
  up every step: mean 0.56 ms, p95 0.73 ms per 1/30 s step (the plain 2,000 / 5,000 walker sieges: 0.25 / 0.68 ms).
  After the DevPiet review (`core_bench 60 defence` runs only these): the same scenario 0.58 / 0.75 ms (unchanged;
  soldiers on the wall always have targets), and the big one, **8 squads (6 on the wall + 2 guarding on the ground
  inside the ring, line of sight through tier 7) + 6 CIWS vs 5,000 walkers: 1.80 → 1.18 ms mean, p95 2.3 → 1.75 ms**
  (plain 5,000 siege on the same machine: 1.03 ms). The gain is the idle-search throttle (ground guards behind a wall
  and CIWS with nothing in arc searched every substep), best-first line-of-sight candidates and the LOS grid.
- **Hold = quiet and dark (lead):** an automatic MG tower in `hold` draws no power, its searchlight is off and it
  is no light attractor. CIWS hit rolls use the defence RNG stream, so CIWS fire does not shift horde spawns.

## Step 3e contract: detection (fog of war, motion sensors, drones, radar, minefields, aerostat)

Binding for slice 3e (GDD §5.1 "Cheap perimeters with sensors", "Minefields", "Recon aerostat"; §7.1 recon). Core
mechanics first: blast debris, smoke and fancy effects come in 3g. Numbers in `src/core/game.h`, tunable.

### Fog of war (what the commander knows)

Detection only matters if the player cannot see everything, so 3e adds fog of war **for the dead only** (terrain,
houses, trees and own structures stay visible; no darkened terrain).

- A **visibility grid** at 4 m (128×128 for a 256-cell map), rebuilt every 0.25 s: each detection source stamps a
  disc. A walker is **seen** when its grid cell is lit. `Game::walker_seen(i)` / a packed byte array for the renderer.
  Rendering and picking only show seen walkers. Shooting is unchanged (MGs/soldiers/CIWS fire at what is in their own
  range, which is always inside their own vision).
- Sources and radii (day / night):
  - every own structure: 20 m / 12 m; MG tower, CIWS, auto turret: 45 m / 30 m (45 m when its searchlight is lit);
  - soldier: 30 m / 18 m (on a walkway or tower +15 %); survivor at work outside: 10 m / 6 m;
  - motion sensor 18 m (day and night), drone 35 m (IR, day and night), aerostat 90 m / 60 m (thermal).
- **Contacts** (blips, not models): radar sweeps and stale sightings give contacts.
  `get_contacts() -> Array` of `{id, x, y, count_est, source ("radar"|"sensor"|"mine"|"drone"|"last_seen"), age_s}`.
  A group = walkers clustered within 12 m (cheap clustering on the coarse grid). `count_est` is rounded (≈5/10/25/50/
  100+). Contacts older than 30 s (60 s for radar) are dropped. A group that leaves vision leaves a `last_seen`
  contact.
- Debug / settings: `set_fog_of_war(bool)` (default on; the New-game screen gets a "Fog of war" toggle next to the
  other settings). Fog off = every walker is seen and contacts are still produced.

### Research branch "intel" (new)

| id | RP | hours | requires | unlocks |
|---|---|---|---|---|
| `motion_sensors` | 20 | 2 | — | `motion_sensor` |
| `minefields` | 30 | 3 | — | minefield tool |
| `drones` | 35 | 3 | `motion_sensors` | `drone_station` |
| `radar` | 50 | 4 | `motion_sensors` | `radar_tower` |
| `radar_range` | 40 | 3 | `radar` | radar range +50 % |
| `aerostat` | 60 | 5 | `radar` | requisition `aerostat` |

### Motion sensor

| kind | size | cost | HP | power |
|---|---|---|---|---|
| `motion_sensor` | 1×1 | 15 | 40 | 0.2 kW |

- On open ground or **mounted on a wall cell of any tier** (`on_wall`, like a wall-mounted MG; does not change the
  wall's line-of-sight rules). Unpowered = off.
- Lights its 18 m disc in the visibility grid. When ≥ 1 walker is inside and the sensor was quiet: `sensor_alert(cell,
  count)` (cooldown 30 s per sensor) and a `"sensor"` contact. Survivors and soldiers do not trigger it.
- Noise 0. `get_cell_info` adds `sensor_active: bool, sensor_count: int`.

### Drone station and drones

| kind | size | cost | HP | power |
|---|---|---|---|---|
| `drone_station` | 2×2 | 80 | 150 | 2 kW (charging) |

- Each station holds **one drone** (quadcopter). States: `docked`, `charging`, `outbound`, `on_station`, `returning`.
  Flight speed 18 m/s at 35 m height; endurance 240 s of flight, then it returns; recharge 60 s (unpowered station =
  no recharge).
- **Auto-investigate** (default on per station, `set_drone_auto(cell, bool)`): an idle drone flies to the nearest
  unhandled sensor alert or mine blast (or radar contact when `auto_radar` is on — off by default), hovers 20 s over it,
  lights its 35 m disc, then sends `drone_report(station_cell, x, y, count)` and returns (or takes the next alert).
- Manual: `drone_investigate(station_cell, x, y) -> bool` (any point on the map within endurance range; reasons
  `ERR_NO_DRONE`, `ERR_OUT_OF_RANGE`, `ERR_NOT_CHARGED` below 30 %). `drone_recall(station_cell)`.
- Noise 2 while flying (walkers within 15 m look up and drift toward it slowly; they cannot reach it).
- `get_drones() -> Array` of `{station: Vector2i, state, x, y, z, yaw, battery 0..1, target: Vector2, auto: bool}`.

### Radar tower

| kind | size | cost | HP | power |
|---|---|---|---|---|
| `radar_tower` | 2×2 | 120 | 200 | 4 kW |

- Rotating dish, one sweep per 4 s. Each sweep turns walker groups within **150 m** (225 m with `radar_range`) into
  `"radar"` contacts (position + `count_est`, no models). It does **not** light the visibility grid (radar does not
  reveal individuals); the drone or aerostat does. Unpowered = off. Noise 0.
- Max 2 radar towers in 3e. `get_cell_info` adds `radar_range_m`, `dish_angle`.

### Minefields

- Tool `place_mines(from: Vector2i, to: Vector2i) -> int` (rectangle, max 12×12 cells, returns mines laid). Only on
  open, buildable ground (no structures, roads later, water); cost **4 materials per mine cell**; refused within 6 m of
  a walker (`ERR_DEAD_NEARBY`). `can_place_mines(from, to) -> {ok, count, cost, reason}` for the preview.
- A walker entering an armed mine cell sets it off: walkers within 3 m are killed, 3–6 m take 60 damage; own
  structures within 3 m take 80 damage; soldiers/survivors in 6 m are lost/injured (they avoid mine cells, see below).
  Blast noise 35 (one burst), `mine_blast(cell, kills)` (alerts merge within 10 s / 15 m), `"mine"` contact, and the
  cell lights in the visibility grid for 3 s.
- The cell becomes **spent** (crater decal). `rearm_mines(from, to) -> int` re-lays spent cells in the rectangle for
  the same price (same rules). `clear_mines(from, to)` removes armed/spent cells (refund 50 % for armed).
- Survivors and soldiers route around mine cells (impassable in the friendly and soldier fields). The dead do not
  know about them (unchanged horde flow field).
- `get_cell_info` on a mine cell: `{kind: "mine", armed: bool}`. `get_mines() -> PackedInt32Array` of cell indices
  with a state byte (for the renderer), or a version counter + packed arrays.

### Recon aerostat

- Requisition `aerostat` (120 CP, needs research `aerostat`, max 1). Delivered by the troop helicopter queue (same
  flight rules); it inflates at the landing point over 10 s, then rises to 120 m.
- `move_aerostat(x, y) -> bool`: drifts at 3 m/s to the point and holds. Lights a 90 m / 60 m disc. Noise 0. Cannot be
  attacked by the dead.
- `get_state().aerostat`: `{present, state ("inflating"|"moving"|"holding"), x, y, z, yaw, target}`.

### Roaming horde (something to find by day)

- From day 2, once per day at a random time between 09:00 and 15:00, a **roaming horde** of 30 + 15 × day walkers
  (max 200) spawns at the map edge and wanders along a slow random route (0.5 m/s, waypoints across the map). It is
  pulled toward loud noise like any walker (noise rules unchanged) and joins the night siege if it is within 160 m of
  the base at dusk. `roaming_horde_spawned()` (no position: the player has to find it).

### `get_state()` additions

```
fog_of_war: bool, seen_walkers: int, contacts: int, drones: int, aerostat: Dictionary,
mines_armed: int, mines_spent: int, radar_towers: int
```
`noise_sources` can contain `"drones"` and `"mines"`.

### New signals

`sensor_alert(cell, count)`, `mine_blast(cell, kills)`, `drone_report(station_cell, x, y, count)`,
`roaming_horde_spawned()`, plus `squad_arrived`-style `aerostat_arrived()`.

### Rendering (C++)

- Walkers: draw only seen walkers (pack seen ones into the MultiMesh; no per-instance alpha). Bodies of unseen kills
  still appear (they are in vision by definition: something saw the kill or a mine went off).
- Contacts: pulsing amber ground rings (radius from `count_est`) with the source icon; `last_seen` contacts as a
  dashed grey ring that fades. Batched (one MultiMesh).
- Motion sensor: short post with a small sensor head and an LED (green idle, blinking red when triggered); wall
  version clamps on the wall top / walkway rail.
- Drone station: concrete pad with a charging cabinet and landing marks; drone: small quadcopter (4 spinning rotor
  discs, blinking IR light), shadow on the ground, dashed flight line to its target when selected.
- Radar tower: steel lattice tower (~12 m) with a rotating dish (`dish_angle`); faint sweep wedge on the ground near
  the base only (no full-map overlay).
- Mines: armed cells show small disturbed-soil dots (subtle, visible when the minefield tool is active or zoomed in);
  spent cells a dark crater decal. Blast: brief flash + dust puff (pooled), full fire/explosion art in 3g.
- Aerostat: large white-grey blimp (~25 m long, 4 fins, small sensor gondola), slow yaw toward its heading, ground
  shadow, gentle bob; inflating = scaled up from the landing point.

### UI (DesignPiet)

- Research panel: new **Intel** branch column with the six nodes (EN + NL).
- Build bar: new **Intel** category: Motion sensor (ground or on wall, shows its 18 m disc), Drone station, Radar
  tower (shows range ring), **Minefield** tool (drag a rectangle, preview cells green/red, cost, count; modifier or
  sub-tool for Re-arm and Clear).
- Selection panels: drone station (drone state, battery bar, Auto-investigate toggle, "Send drone" click tool,
  Recall), radar tower (range, contacts in range), sensor (active/count).
- Command panel: aerostat requisition card; when present an "Aerostat" row with "Move" click tool.
- Alerts: sensor alert ("Motion at the north fence", click to jump), mine blast (kills), drone report ("Drone: ~25 dead
  at …"), roaming horde spotted (first time a roaming horde becomes a contact), aerostat arrived.
- Contacts list (small collapsible list under the alerts or in the command panel): count, source, age; click jumps.
- New-game settings: "Fog of war" toggle (default on).
- All text EN + NL.

## Contract changes (3e, C++)

Deviations and clarifications from implementing the step 3e contract. UI code can rely on these.
Numbers live in `src/core/game.h` (step 3e block); everything else is in `src/core/game_detect.cpp`
(fog, contacts, sensors, drones, radar, mines, aerostat, roaming horde). Detection uses its own RNG stream
(`detect_rng_`), so roaming hordes and drone choices do not shift the other streams.

- **Coordinates:** `x, y` in contacts, drones and the aerostat are core metres (world X and Z); every such
  dictionary also carries **`pos: Vector3`** (world position, ground height added; drones and the aerostat include
  their altitude). `drone_investigate` / `can_drone_investigate` / `move_aerostat` take metres too.
- **Fog of war:** `set_fog_of_war(bool)` **persists across `new_game`** (it is a setting, not game state).
  Survivors stamp vision only while **outside** (working a field, pump, walking); inside a building they do not.
  Searchlight rule: at night an MG tower keeps the 45 m radius while its light is lit (powered and crewed, or
  automatic and not on hold); otherwise MG towers and the CIWS use 30 m. Mine blasts light 6 m for 3 s. `get_visibility() -> PackedByteArray` (one
  byte per 4 m cell, row-major, 0/1) and `get_visibility_size() -> Vector2i` (128×128) for overlays; the version
  bumps on every rebuild. The walker MultiMesh draws only seen walkers. `get_state.seen_walkers` counts them.
- **Contacts:** grouping = walkers binned on a 12 m grid; repeatedly take the densest bin plus its 8 neighbours (a
  group is at most 36 m across), centroid + count. A new contact of the same source within 15 m refreshes the old one
  (same `id`, age 0). Max 64 contacts (oldest dropped). Groups in vision are re-clustered every 1 s; a seen group
  that leaves vision becomes `last_seen` at its last centroid, but only while unseen walkers are still within 30 m
  of it (a group wiped out in plain view leaves no contact); `count_est` is the smaller of the two counts. Extra key **`roaming: bool`** (the group holds walkers
  of a roaming horde). Sensor contacts sit at the centroid of the walkers in the disc (not the sensor).
- **Contacts, playtest fixes (GPU playtest after PR #12):**
  - **`in_sight: bool`** on every contact (`get_contacts()` and `dp::Contact::in_sight` for the renderer): at least
    half the walkers of a group near the contact (within max(15 m, ring radius)) are lit in the visibility grid.
    Re-checked every 1 s contact scan and on every refresh; always `false` for `last_seen`. With fog off every
    live contact is in sight. The renderer draws no ring for in-sight contacts (the walkers show).
  - **`radius_m: float`** on every contact: the ring radius, `dp::contact_radius(count_est)` =
    clamp(4 + sqrt(count_est) * 1.6, 5, 22) m, the formula of `contacts_list.gd _ring_radius`.
  - **Ring merge:** after clustering, groups whose rings overlap (centres closer than r1 + r2) are merged greedily,
    largest first, counts summed and re-rounded, centroid weighted by count. A merge is refused when any member
    group's centre would end up more than 22 m (`CONTACT_RING_MAX`) from the merged centroid, so a siege ring
    does not chain into one blob at the base centre. Radar reports, `last_seen` tracking and `in_sight` use the
    merged groups. A new report of the same source within 15 m **or whose ring overlaps** an existing contact
    refreshes the nearest one (same `id`, new position and count) instead of adding a second ring. The 64 cap
    stays. Bench `detect`: 7 contacts at the end instead of 16, step mean unchanged (~0.91 ms).
  - **Stale contacts:** a radar contact goes when the dish passes its bearing and no walker group (last 1 s scan)
    has its centroid within 30 m of it, i.e. at most one scan + one rotation (~5 s) after the group is wiped
    out, not after 60 s. Any other live contact (radar, sensor, mine, drone; at least 2 s old) goes at the next
    1 s scan when its centre is lit or inside a powered motion sensor's 18 m disc and no group is within 30 m.
    `last_seen` keeps its own rules (it marks where a group slipped into the fog, so a lit empty centre is normal).
- **Intel branch:** the research tree has **26 nodes**; the six intel nodes follow `large_storage` in the order of
  the contract table. `minefields` unlocks `["minefield"]` (a tool id, not a kind), `aerostat` unlocks `["aerostat"]`
  (a requisition id), `radar_range` unlocks nothing.
- **Motion sensor:** on a wall it is a wall mount like the MG tower (`on_wall`, wall tier keys, wall HP added);
  the walkway and the wall's line-of-sight rules are unchanged (it is a walkway cell when the wall is). Ground
  sensors do not block movement. Extra cell-info keys: `range_m` (18) and `alerted` (true for 3 s after an alert).
  The count in `sensor_alert` is the exact number in the disc; the contact uses the rounded estimate.
- **Drone station:** draws 2 kW only while its drone charges (docked below 100 %). `get_drones()` entries are
  `{station, state, x, y, z, pos, yaw, battery, target: Vector2 (metres), auto, auto_radar, powered}`.
  New **`set_drone_auto_radar(cell, bool)`** (default off). New **`can_drone_investigate(station_cell, x, y) ->
  {ok, reason}`** (same checks, no state change) for the click tool. Reasons: `ERR_GAME_OVER`, `ERR_NO_DRONE`
  (no station at the cell), `ERR_OUT_OF_RANGE` (off the map, or the round trip does not fit the battery left: climb to
  35 m at 8 m/s, both legs, the descent onto the pad and a 3 s reserve; an accepted order always reaches its target), `ERR_NOT_CHARGED` (docked / charging below 30 %). An airborne drone can be re-tasked.
  The drone heads home on its own when the battery left only covers the way back. On arrival at the target the
  report goes out after the 20 s hover (`count` = rounded walkers in its 35 m disc, like `count_est`; 0 = nothing)
  and adds a `"drone"` contact; when the battery cuts the hover short it reports before heading home.
  Auto-investigate never sends two drones to the same spot: an alert within 15 m of a spot a drone is flying to or
  hovering over, or reported on in the last 30 s, is dropped. Alerts (sensor, blast, radar with `auto_radar`) wait
  90 s for a drone and alerts within 15 m merge. Auto-investigate trips also budget the 20 s hover. Lure: walkers within 15 m of a flying drone
  drift toward its ground point at 0.3 m/s. Drone station cell info: `drone_state, battery, auto, auto_radar`.
- **Drone recall (playtest fix):** `drone_recall` marks the drone **`recalled`** (new `get_drones()` key, bool):
  it flies home, lands and stays on the pad until it is **fully charged and an alert raised after the recall**
  arrives; alerts queued before the recall are skipped by this drone (other drones still take them). A new
  alert = a new sensor / mine / radar alert entry, or a fresh sensor or mine event merging into a queued one; a
  radar re-sweep of the same group is not new. Taking an alert, a manual `drone_investigate` or switching
  `set_drone_auto` from off to on clears the flag. Chosen over "hold auto for 60 s" because it follows the
  player's intent (stop chasing these) without a timer that relaunches the drone at a stale alert. A recall of
  a drone that is not flying still answers `false` and changes nothing.
- **Radar:** a third tower answers `ERR_LIMIT_REACHED` (new key). Cell info adds `contacts_in_range` (radar contacts
  within its range). The sweep is a 4 s rotation; a group is reported when the dish passes its bearing
  (groups from the last 1 s contact scan), so blips appear around the dish, not all at once.
- **Minefields:**
  - `place_mines` lays the **valid cells only** (partial rectangle) and returns the count; `can_place_mines` counts the
    same cells. Valid = buildable ground without structure (roads allowed; water and bridges not). Off-map parts
    are clipped; a rectangle wholly off the map: `ERR_OFF_MAP`; over 12 cells a side: **`ERR_TOO_LARGE`** (new key);
    no valid cell: `ERR_NOT_BUILDABLE`; `ERR_DEAD_NEARBY` for any walker within 6 m of the rectangle; then
    `ERR_NO_MATERIALS`. A preview with `ERR_NOT_RESEARCHED` carries `requires: "minefields"`.
  - Mine cells (armed or spent) are **not buildable** (`can_place` → `ERR_NOT_BUILDABLE`); clear them first.
  - `can_rearm_mines(from, to)` (new) is the rearm preview; `ERR_NO_SPENT_MINES` (new key) when there is nothing to
    re-arm. `clear_mines(from, to) -> int` returns cells cleared and refunds 2 materials per armed mine.
  - One `mine_blast` signal per blast (chain reactions are separate blasts); the UI merges alerts within 10 s / 15 m.
    Soldiers within 6 m take damage (lost when HP runs out: `soldier_lost`); soldiers within 3 m are lost; survivors
    outside within 3 m die (`survivor_died(name, "DEATH_MINE")`, new key); survivors have no HP, so 3–6 m does
    nothing to them. People inside buildings or on a wall are safe. Spent cells reopen to survivors and soldiers
    when the friendly route is next rebuilt (it is rebuilt on place / rearm / clear, not on every blast).
  - `get_mines() -> PackedInt32Array`: one int per mine cell, `cell_index * 4 + state` (1 armed, 2 spent;
    `cell_index = y * map_width + x`); `get_mines_version() -> int` bumps on every change (redraw only then).
  - Noise source `"mines"` (35, decays over 3 s); blasts are attractors for 5 s. With more than 6 attractors the
    horde uses a 4 m coverage grid for the jog test (same answers as the plain loop, far cheaper when a
    minefield under siege goes off several times a second).
- **Aerostat:** `get_requisitions()` gains `aerostat` (`soldiers: 0, beds: 0`), reason **`ERR_LIMIT_REACHED`** when
  one is present or queued; it never needs beds. It rides the troop-helicopter queue; at touchdown
  `aerostat_arrived()` fires (no `squad_arrived`) and inflation starts. `get_state.aerostat` adds `inflate` (0..1),
  `pos`, and `vision_m` (90 day / 60 night); the vision radius grows with altitude while it climbs. `state` is ""
  when not present. It turns at 10°/s toward its heading.
- **Roaming horde:** spawned from the detection RNG at a map edge; walkers carry `horde.roam` (group slot + 1).
  They follow 5 random waypoints at 0.5 m/s (8 m spread), pick a new route when done, and turn into ordinary
  walkers when a noise attractor pulls them or when they are within 160 m of the base at dusk; groups farther away
  keep wandering through the night. Up to 8 groups at once. `get_state.roaming_walkers` counts them.
- **`get_state()` extra keys** (beyond the contract list): `drones_flying: int`, `roaming_walkers: int`.
  Noise sources `"drones"` (2 per flying drone) and `"mines"`.
- **Signals** as in the contract; `drone_report(station_cell, x, y, count)` with `x, y` in metres.
- **New i18n keys** (EN + NL): `ERR_LIMIT_REACHED`, `ERR_TOO_LARGE`, `ERR_DEAD_NEARBY`, `ERR_NO_SPENT_MINES`,
  `ERR_NO_DRONE`, `ERR_OUT_OF_RANGE`, `ERR_NOT_CHARGED`, `DEATH_MINE`, `NOISE_SRC_DRONES`, `NOISE_SRC_MINES`.
  Research / structure / alert texts for the UI are DesignPiet's.
- **Dev helpers** (not for the UI): `debug_spawn_roaming(count) -> int`, `debug_spawn_aerostat(pos: Vector3)`.
- **Rendering (placeholders):** sensor post with LED, drone pad + quadcopter with spinning rotors and ground
  shadow, lattice radar with a rotating dish, mine dots / crater decals (rebuilt on `get_mines_version`), amber
  contact rings (grey for `last_seen`, pulse and fade), additive blast flash, aerostat envelope with fins and gondola
  plus ground shadow. Not yet: source icons on rings, dashed `last_seen` rings, the drone flight line, blast dust.
- **Cost:** bench `core_bench 30 detect` (fog, 6 sensors (4 on walls), 2 drone stations, 2 radars, 320 mines,
  aerostat, 5000 walkers): step mean ~0.91 ms (was 0.97), p95 ~1.13 ms; `rebuild_visibility` 0.018 ms with 121
  structures; all of `update_detect` ~0.02 ms a step. Step instructions -27 % (callgrind) from the attractor grid.
  The max (~4 ms) is the pre-existing full horde flow-field rebuild (3.3 ms, 256x256) when wall HP bands change,
  also seen in the plain 5000-walker scenario (0.79 ms mean, max ~4-5 ms); not detection.
- `get_cell_info` also returns `bridge: bool` (DesignPiet, 3e): the minefield preview skips bridge cells, matching
  `place_mines`.

## Step 3f contract: vehicles outside the fort and roads

Binding for slice 3f (GDD §5.1 "Tanks and heavy vehicles work outside the fort", "Light tactical vehicle", "Roads and
paths"; §7, §7.4; ground-vehicle ideas in `docs/units/vehicles.md`, core set only). Core mechanics first: exhaust
smoke, tracks in the mud, wrecks burning and muzzle blast art come in 3g. Numbers in `src/core/game.h`, tunable.

### Roads and paths (player-laid)

- `place_road(from: Vector2i, to: Vector2i, kind) -> int` along the snapped line (same snapping as walls); returns
  cells laid. `can_place_road(from, to, kind) -> {ok, count, cost, reason}` for the preview. `remove_road(from, to)`.
  - `"path"` (gravel): 1 material per cell, vehicle speed ×1.3, no research.
  - `"road"` (asphalt): 3 materials per cell, vehicle speed ×1.7, research `paved_roads`. Upgrading a path cell to a
    road costs the difference.
- Only on grass/sand/forest (forest is cleared, like building); not on water (bridges are terrain), not on structures.
  Existing map roads count as `"road"`. A **gate cell counts as road** for vehicles. Survivors and soldiers may walk
  roads (no speed change for people in 3f). The dead ignore roads. Structures cannot be placed on road cells
  (`ERR_ROAD`), except gates and walls drawn across a road (the road cell under them is kept).
- `get_cell_info` adds `road: "" | "path" | "road"`. Renderer reads a road-kind byte grid + version counter.

### Vehicle buildings

| kind | size | cost | HP | power | bays | unlock |
|---|---|---|---|---|---|---|
| `garage` | 3×4 | 120 | 300 | 1 kW | 2 × M (fits light/medium) | research `motor_pool` |
| `heavy_hangar` | 4×5 | 260 | 600 | 2 kW | 2 × L (fits all incl. tank) | research `heavy_armour` |

- A vehicle **parks in a free bay** of a fitting building when its order is `return` (or after delivery). In a bay it
  is repaired (2 % condition per in-game minute, 1 material per 5 %) and does not idle-burn fuel. No free bay: it
  parks on the apron in front and loses condition slowly (−1 % per in-game hour).
- Buildings must touch a road/path cell or a gate path (vehicles need a way out): `ERR_NO_ROAD_ACCESS` otherwise
  (checked loosely: any road/path/gate cell within 2 cells of the door side).

### Vehicles (requisitioned from High Command)

| id | name (generic) | class | CP | crew (beds) | HP | armour | speed off-road / road (m/s) | weapon | noise moving / idle | fuel moving / h | unlock |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `patrol_4x4` | Light tactical vehicle | light | 90 | 2 | 400 | 0.2 | 7 / 13 | .50 cal HMG (range 70 m, 1 shot / 0.12 s, hit 35 %, dmg 120) | 25 / 8 | 2 | research `motor_pool` |
| `mrap` | MRAP with weapon station | medium | 160 | 3 | 900 | 0.5 | 5 / 11 | remote .50 cal (as above, hit 45 %) | 30 / 10 | 4 | `motor_pool` |
| `apc` | Wheeled APC (8×8) | medium | 220 | 3 (+ carries 1 squad) | 1300 | 0.6 | 5 / 12 | 30 mm autocannon (range 90 m, 1 shot / 0.4 s, splash 2.5 m, dmg 200) | 35 / 12 | 4 | `motor_pool` |
| `mbt` | Main battle tank | heavy | 400 | 4 | 4000 | 0.9 | 4 / 8 | 120 mm gun (range 150 m, reload 6 s, HE splash 7 m, dmg 400 centre → 100 edge, min range 15 m) + coax MG (range 60 m, 1 shot / 0.1 s, hit 35 %, dmg 100) | 55 / 18 | 12 | `heavy_armour` (needs a `heavy_hangar`) |
| `mlrs` | Rocket launcher truck | heavy | 350 | 3 | 600 | 0.3 | 5 / 12 | none for direct fire: 12 rockets, see "Artillery: MLRS" | 35 / 12 | 6 | `mlrs` (needs a `heavy_hangar`, fits a `vehicle_gate`) |

- `get_requisitions` gets these ids. Reasons: `ERR_NO_CP`, `ERR_NOT_RESEARCHED`, `ERR_NO_BEDS` (crew are soldiers
  for housing/rations), `ERR_NO_GATE` (no gate in the outer wall and the base is walled: vehicles cannot get in),
  `ERR_NO_BAY_TYPE` (tank without a heavy hangar).
- **Delivery by road convoy:** the vehicle appears at the map edge cell nearest the base on an existing road (fallback:
  nearest edge cell), drives to the base (honouring gates), and parks. ETA shown; `requisition_inbound(id, eta_s)`
  (estimate) and `vehicle_arrived(vehicle_id)`. Queue shared with the troop helicopter queue (max 4), but convoys
  run in parallel with flights.
- **Armour:** damage taken × (1 − armour). The dead hit vehicles they touch: 3 HP/s each. Crowds only cost HP (no crew
  losses while the vehicle survives). A vehicle at 0 HP is **destroyed**: crew lost (`vehicle_lost(id, name)`),
  wreck stays 60 s (fire in 3g), noise 40 burst.
- **Crushing:** `mbt` and `apc` kill walkers they drive over (cell contact while moving > 1 m/s), costing 0.2 % HP per
  kill (gore). Light/medium wheeled vehicles push through slowly instead (speed ×0.4 in a crowd).
- **Fuel and ammo** come from the global pools while the vehicle operates (no field tanks in 3f). Out of fuel: vehicles
  stop where they are (`OutOfFuel` alert already exists) except `return`, which limps at 30 % speed. Out of ammo:
  they stop firing.
- **Headlights:** per-vehicle `set_vehicle_lights(id, on)`. Default **off** (blackout drive): at night off-road speed
  ×0.7, no light. On: full speed, a bright light attractor (the dead react to light, §4.1) and vision +20 m ahead.
- **Vision (fog of war):** 40 m (day) / 25 m (night, 45 m with lights). Weapons only fire at seen targets — vehicles
  see what they shoot.
- **Line of sight:** vehicles on the ground cannot fire through solid wall cells (same DDA rule as ground soldiers).

### Orders and movement

- `order_vehicle(id, order, a: Vector2, b: Vector2) -> bool`, `check_vehicle_order(...) -> {ok, reason}`:
  - `"move"`: drive to `a` and hold there (engaging in range).
  - `"patrol"`: loop a ↔ b along the best route.
  - `"sortie"`: drive to `a`, engage until no walker within 60 m for 20 s (or ammo/fuel below 10 %), then return.
  - `"guard"`: hold around `a` (radius 15 m), turn to face threats.
  - `"return"`: back to its bay (default after arrival and after a sortie).
  - `"load"` / `"unload"` for `apc` with a squad id in `b.x`: the squad walks to the APC, boards (soldiers hidden,
    protected), and unloads at the current spot. Squad orders still work after unloading.
  Reasons: `ERR_UNREACHABLE`, `ERR_NO_FUEL`, `ERR_NOT_APC`, `ERR_SQUAD_FAR` (> 60 m), `ERR_FULL`.
- **Routing:** grid A* on the 2 m cell grid (8-neighbour), cost per cell = 1 / speed factor (road 1.7, path 1.3,
  grass 1, sand 0.9, forest 0.5 unless cleared, steep slope > 25° impassable, water impassable except bridges,
  houses/structures impassable except own gates which open as the vehicle passes (`gate_auto`) and the vehicle's own
  building door). Cached per order; re-planned when structures change. Vehicles avoid armed mine cells (own
  minefields). Vehicles steer around each other (simple separation) and never enter wall cells.
- Vehicles drive on the ground (no wall walkways) and are always outside buildings except their bay.
- `get_vehicles() -> Array` of `{id, kind, name ("Patrol 1"), x, y, pos: Vector3, yaw, hp, hp_max, order, order_points,
  state ("parked"|"driving"|"engaging"|"loading"|"destroyed"|"inbound"), speed, lights, crew: [names], squad_aboard,
  turret_yaw, turret_pitch, firing, ammo_ok, fuel_ok}`.

### Research nodes added (branch "vehicles" or under construction/defence; UI decides the column)

| id | branch | RP | hours | requires | unlocks |
|---|---|---|---|---|---|
| `motor_pool` | construction | 30 | 3 | — | `garage`, `patrol_4x4`, `mrap`, `apc` |
| `paved_roads` | construction | 20 | 2 | `motor_pool` | `"road"` kind |
| `heavy_armour` | defence | 80 | 5 | `motor_pool` + `wall_t4` | `heavy_hangar`, `mbt` |

### `get_state()` additions

```
vehicles: int, vehicles_out: int (outside the walls), convoy_queue: PackedStringArray, road_cells: int
```
`noise_sources` can contain `"vehicles"` and `"tank_gun"`. New signals: `vehicle_arrived(id)`, `vehicle_lost(id, name)`,
`vehicle_order_done(id, order)` (sortie returned, move reached).

### Rendering (C++)

- Roads: gravel paths (light brown-grey, slight edge softening) and asphalt roads (dark grey, faded centre dashes on
  straight runs), drawn as a ground decal layer on top of terrain, conforming to slopes; existing map roads keep their
  look. Batched per chunk, rebuilt on road version change.
- Garage: concrete/steel shed with 2 roll-up doors (open when a vehicle drives in/out), floodlight off at night unless
  a vehicle moves. Heavy hangar: bigger arched steel hangar with 2 doors.
- Vehicles (low-poly, olive drab with subtle wear and mud, no markings): light tactical 4×4 with roof ring .50 cal and
  gunner; MRAP (tall V-hull, remote weapon station); 8×8 APC (long hull, 8 wheels, small turret with 30 mm); MBT (hull,
  tracks, turret with long gun, coax). Wheels spin / tracks scroll with speed; turret yaw/pitch follow the target; muzzle
  flash + tracers (reuse batched tracer system), tank gun flash + brief dust ring + shell impact flash (pooled; full
  explosion art in 3g); headlights as two cone lights only when `lights` (limit: max 8 vehicle lights). Body tilts on
  slopes (sample terrain at the four corners). Destroyed: blackened wreck mesh for 60 s.
- Selected vehicle: order route as a dashed line on the ground, patrol endpoints, guard circle.

### UI (DesignPiet)

- Build bar: Roads category (Path, Road [locked → research], Remove), drag like walls with green/red preview and cost;
  Garage and Heavy hangar in the Logistics/Defence category.
- Command panel: vehicle requisition cards (cost, crew/beds, bay requirement, reasons), convoy queue with ETA, and a
  **vehicle list** (name, kind icon, HP bar, order, state, lights toggle, fuel/ammo warnings). APC row shows the squad
  aboard.
- Vehicle orders: select a vehicle (list or click in the world; box select not needed), tools Move (click), Patrol
  (click two points), Sortie (click), Guard (click), Return, Lights on/off; APC: Load squad (pick from list) / Unload.
  Route preview from `check_vehicle_order`. Right-click on the ground with a vehicle selected = Move (quality of life).
- Garage/hangar selection panel: bays with the parked vehicle and its repair progress.
- Alerts: vehicle arrived, vehicle lost, sortie finished, vehicle out of fuel.
- All text EN + NL.

## Contract changes (3f, C++)

What the 3f C++ slice does differently from or on top of the contract above. Numbers live in `src/core/game.h`
(step 3f block); tests in `tests/core/test_vehicles.cpp`, bench `core_bench 60 vehicles`.

**Coordinates and bindings**
- All vehicle order points (`order_vehicle`, `check_vehicle_order`, `get_vehicles().order_points`, `route`) are
  **ground metres** `Vector2(world.x, world.z)`, like drones and the aerostat. `order_points`, `route` and
  `check_vehicle_order().route` are `Array`s of `Vector2`.
- `"load"`: the squad id goes in `b.x` (contract); `order_vehicle(id, "load", Vector2(squad_id, 0))` (id in `a.x`,
  `b` left at zero) is accepted too.
- `get_vehicles()` extra keys: `number`, `class` ("light"|"medium"|"heavy"), `squad_loading`, `inbound`, `in_bay`,
  `on_apron`, `home` (garage/hangar anchor cell, `(-1,-1)` none), `bay` (-1 none), `unreachable`, `route` (remaining
  route, metres), `eta_s` (only while inbound: remaining route at 80 % of road speed), `engine` (review: false in a
  bay, parked at home, or on silent watch). `squad_aboard` /
  `squad_loading` are squad ids, **-1 = none**. A vehicle holding after `move` / `guard` reports state `"parked"`
  when it stands still. `ammo_ok` = the store holds at least one shot for its main weapon; `fuel_ok` = fuel > 0.
- `get_cell_info` on a garage / hangar adds `bays: [{vehicle (id parked inside, -1 none), vehicle_id (id assigned to
  the bay, also while it is out; 0 free), vehicle_name, vehicle_kind, in_bay, size ("M"|"L"), repair (HP fraction of
  the vehicle inside, 0..1, 0 when empty)}]` and `bay_size`.
- `can_place_road` / `can_remove_road` return `{ok, count, cost, reason, cells: PackedVector2Array (cells),
  requires?}` (`requires: "paved_roads"` when the road kind is locked). Extra methods: `can_remove_road(from, to)`,
  `get_roads() -> PackedByteArray` (player roads per cell, 0 none / 1 path / 2 road, `y * w + x`),
  `get_roads_version()`, debug `debug_spawn_vehicle(kind, pos: Vector3) -> id` (debug builds; spawns a crewed vehicle
  that holds where it stands).
- `get_requisitions()` vehicle entries carry `crew`, `beds` (= crew, beds needed) and `bay` ("M"|"L"); `soldiers` is
  the crew count too. Extra vehicle reason `ERR_NO_ROUTE` (review): the base has a gate but no drivable way leads
  from the convoy entry to a vehicle building's apron or the parking spot by the post (`ERR_NO_GATE` stays for a
  walled base with no gate at all).
- Tracers: `ShotEvent::Vehicle` (source 3, `turret` = vehicle id, `tier` = weapon 0 .50 cal, 1 30 mm, 2 120 mm,
  3 coax). Tank shells draw as a thick tracer (kind 3).

**Roads**
- `ERR_ROAD` only for **player-laid** road cells; map roads stay buildable (they are the old terrain). Walls, gates and
  wall-mounted MGs may be built over player roads (road kept under them). Roads through structures are refused
  (`ERR_OCCUPIED`), not skipped.
- Placement is all-or-nothing along the line; gate cells and cells that already have an equal or better road are
  skipped (not charged). Water / houses: `ERR_NOT_BUILDABLE`. Removing gives no refund.
- Road access for garage/hangar: a strip 1..2 cells outside the door side (door side = rotation quarter), widened by
  2 cells either side.

**Vehicles**
- Vehicles open gates as they pass regardless of `gate_auto` (held open while one is within 4 cells of the gate,
  closed again afterwards if it was closed); they wait at a gate that cannot open.
- Ammo per shot from the global store: .50 cal 1, 30 mm 3, 120 mm 20, coax 1.
- Splash (30 mm, 120 mm) hurts only the dead (not own units / structures).
- Bay repair runs whether or not the building is powered (power only counts in the demand).
- Crew count as soldiers: included in `get_state().soldiers` and housing; extra reason `ERR_LIMIT_REACHED` at 12
  vehicles (`VEH_MAX`).
- The requisition queue entry is removed when the convoy arrives (not at departure), so convoys hold queue places.
- Extra order reasons: `ERR_DESTROYED`, `ERR_INBOUND`, `ERR_EMPTY` (unload with nobody aboard), `ERR_UNKNOWN_VEHICLE`,
  `ERR_UNKNOWN_SQUAD`, `ERR_UNKNOWN_ORDER`, `ERR_OFF_MAP`, `ERR_GAME_OVER`; squad orders get `ERR_ABOARD` while the
  squad is in an APC. **No route is `ERR_NO_ROUTE`** for vehicles (review; was `ERR_UNREACHABLE`, which keeps the
  soldiers' walkway text). EN + NL strings in the `_BLOCK_STEP_3F_CORE` block.
- Headlights are a light attractor only at night; they lure walkers within 25 m towards the vehicle. Vision is a disc
  (40 m day, 25 m night, 45 m with lights), not offset ahead.
- `vehicle_order_done` keys: `"move"`, `"sortie"` (sent when it is parked back home), `"return"`, `"load"`, `"unload"`.
- A `return` (and a convoy) with no route drives to the reachable cell nearest its bay / parking spot and parks there
  with `unreachable` set (engine off); it tries again whenever structures or mines change (e.g. a gate is built) and
  then drives home without a second `"return"` done. An unreachable `patrol` leg turns into a hold. Convoy entry: the
  edge cell is picked on ground connected to the post (not across a river without a bridge).
- **Silent watch** (review): a vehicle standing still with nothing to shoot and nowhere to go switches its engine
  off after `VEH_ENGINE_OFF_S` = 10 s: no idle noise and no idle fuel. It restarts to drive or fire (the turret
  still tracks). In a bay and parked at home the engine is always off. Before, four vehicles holding outside the
  walls added +48 noise all night (8 + 10 + 12 + 18); now only for the first 10 s after they stop.
- APC (review): a load order whose squad is lost on the way, gets another squad order, or is sent to a second APC
  stops waiting (the APC holds); soldiers who had already climbed in get out beside it. If the APC is destroyed,
  soldiers already inside are lost with it (those still walking are not). Unloading in a bay puts the squad out on
  the apron. Soldiers aboard are not in their bed building: losing that tent / barracks only takes their bed
  (SecPiet).
- Stuck handling (review): no progress along the route for 3 s (other vehicles, separation) counts as arrived when
  within about two hull lengths of the goal; otherwise it re-plans, and after 3 re-plans without progress it holds
  (`unreachable`). Separation never pushes a vehicle into a gate that is not open.
- Separate RNG stream for vehicles (seeded from the game seed), so 3f does not shift earlier random sequences.

**Rendering (placeholders)**
- Roads: one flat tile per player road cell tilted to the terrain (path light brown-grey, road dark grey), one
  MultiMesh rebuilt on `roads_version`. No edge softening or centre dashes yet. (Superseded: roads are now painted
  by the terrain shader from a distance field, see "World look and graphics quality", player roads.)
- Garage (tin) / heavy hangar (concrete): open-front shell with roof, slab + apron with lane marks, one roller door per
  bay that rolls up while its vehicle is near and not parked inside. No floodlight.
- Vehicles: one small node tree each (hull, turret yaw node, gun pitch node), placeholder hulls per kind, body
  pitch/roll from the terrain, muzzle flash + light (tank: big flash and a 20 m flash light), one headlight cone when
  `lights` at night (max 8), soot wreck with drooped gun while destroyed. No wheel spin / track scroll, dust ring,
  separate impact flash or crew figures yet. Turret pivot heights: `vehicle_turret_height()` in `dp_world.h`.
- The selected vehicle's route / patrol / guard markers are drawn by the UI, not the C++ renderer.

**Routing performance** (review)
- Cached grids: the terrain part of the vehicle cell cost (keyed on `roads_version` + `trees_version`), the full cost
  and 4-connected components (also keyed on `structures_version` + mines version), rebuilt lazily on the next route
  request (~0.5-0.9 ms). A goal in another component is refused without a search (a walled pocket used to flood the
  map: 10 ms, now < 0.01 ms). Tests that edit the terrain directly call `invalidate_vehicle_grid()` (or
  `rebuild_flow()`, which does it).
- A* heuristic weight `VEH_ASTAR_W` = 1.2 (routes at most 20 % costlier than the best; roads are still taken):
  about half the cells searched. `order_vehicle` reuses `check_vehicle_order`'s search (one search per order, not
  two).
- Re-plans started by the update (blocked route, stuck, patrol leg, return, guard drift) are capped at
  `VEH_REPLANS_PER_STEP` = 1 per substep; the rest wait a substep (the vehicle keeps driving and never enters a
  blocked cell). A wall line cutting 8 routes: was 8 searches in one substep (21 ms), now 1 per substep.
- `astar_runs()` counts searches (tests / bench).

**Performance** (`core_bench 30 vehicles`, this container, shared CPU): vehicles scenario with 8 vehicles fighting mean
0.96-0.99 ms, p95 1.15-1.20 ms (0.87 ms with `NOVEH=1`; before the review 0.98-1.04 ms in the same session). The 4-7 ms
max is periodic (about every 3 s) and also there with `NOVEH=1`: not vehicle work (that scenario does no re-plans).
A* order ~0.25 ms (was ~0.34 ms, two searches); long route across the map ~2.5 ms (was 5 ms); walled pocket < 0.01 ms
(was 10 ms); re-plan storm: 1 search per substep (was 8 in one). The bench prints these routing cases after the main
run (`VEHDBG=1` lists slow substeps and their searches).

**GPU playtest fixes (3f, C++)** (tests `tests/core/test_vehicles_playtest.cpp`; numbers in `game.h`, "Step 3f playtest
fixes")
- **Exits (`ERR_NO_EXIT`).** Besides road access, a garage / hangar is refused unless the two cells straight in front of
  each bay door (the bay's column, 1 and 2 cells out) are drivable and the second one (the bay's **apron cell**,
  `bay_apron_cell(s, bay)`) lies in the routing component of the post's parking spot or of the convoy entry. A door one
  cell from a wall (accepted before; convoys stayed "inbound" forever and kept their queue places) is refused.
  `apron_point()` is clamped onto the map (an APC unloading by the south / east edge gave its squad an off-map cell).
- **Bays at runtime.** A vehicle only picks bays whose apron cell it can reach (same component, with its gate width);
  routes to a bay end on that apron cell (before: any drivable cell within 3 of the apron point, which could be on the
  far side of a wall), then the straight leg in. No reachable fitting bay: the apron of a reachable building, else the
  parking spot by the post; it parks there and **counts as arrived** (`vehicle_arrived`, queue place freed). A vehicle
  without a bay parks 6 m beyond the apron (`apron_park_point`) so the bays can still be driven in and out of.
  Stuck bug: a stuck re-plan reset the try counter on its first sample, so "3 re-plans then hold" never ended; a new
  route now takes its first sample as the reference and keeps the tries.
- **Bay preference.** Light / medium: garage (M) bays first; hangar (L) bays only when no M bay is free and there are more
  free L bays than heavy vehicles still without one. No displacement of vehicles already in an L bay.
- **Vehicle-vehicle avoidance** (replaces "simple separation"; hulls are capsules since the hull fix below): hard
  non-overlap (a step may not bring two hulls closer once they touch); a vehicle brakes for the nearest vehicle in its way (ahead, laterally within the hulls
  + `VEH_GAP` 0.3 m, look-ahead `VEH_LOOK_S` 0.6 s of driving); one driving away along the same way is followed at a
  distance (convoys, same-direction patrols); otherwise it steers past (on the side away from it, on the right when
  head-on, the other side if that is not drivable). Priority `class * 100000 - id` (heavier first, then older): the
  lower-priority vehicle steers / yields at once, the higher one only after waiting 0.6 s, both always for a stationary
  one. Blocked: after `VEH_BLOCK_REPLAN_S` 2.5 s it re-plans with the cells around the blocker costing
  `VEH_AVOID_PENALTY` +6 (the higher-priority one after twice as long); after `VEH_BLOCK_BACK_S` 4.5 s it backs off for
  `VEH_BACK_TIME_S` 2 s (away and a little to the right, else straight back, else sideways) and re-plans; after
  `VEH_STUCK_TRIES` such rounds it holds (`unreachable`). A stationary vehicle on its goal = arrived when within two
  hull lengths; a waypoint under a stationary vehicle is skipped. Overlap left over (spawns, the dead pushing) is pushed
  apart at `VEH_SEPARATION_RATE` 3 m/s (was per substep). `get_vehicles()` adds `wide` and `blocked_by` (vehicle id in
  its way, -1 none).
- **Vehicle gate.** Kind `vehicle_gate`: 3 cells in a straight line, one structure (`Kind::VehicleGate`, footprint 3×1 at
  rotation 0 / 4 = along x, 1×3 at 2 / 6 = along z). `can_place("vehicle_gate", cell, rotation)` / `place(...)`: **`cell`
  is the middle cell** (anchor; `Game::vehicle_gate_origin` gives the top-left); each of the 3 cells is a wall cell
  (replaced, any tier) or a free buildable cell (roads may stay under it); reasons `ERR_NOT_RESEARCHED` (requires
  `motor_pool`), `ERR_OFF_MAP`, `ERR_OCCUPIED`, `ERR_NOT_BUILDABLE`, `ERR_NO_MATERIALS`. Cost 60, HP 600 per cell (1800
  for the structure; reinforced gates ×2 too), 1 kW gate motor like a gate. Behaves like a gate in every rule
  (`is_gate()`): `toggle_gate` on any of its cells, `gate_auto` (closes at dusk / when the dead come within the auto
  radius + 2 m of its centre), blocks the dead while not open, own people walk through, solid for line of sight, counts
  as wall for wall loops, a counted breach with 3 rubble cells when destroyed. `get_cell_info` on each of its cells:
  `structure` / `kind` `"vehicle_gate"`, `open` (float 0..1, the animated opening), `gate_open` (commanded), `axis`
  (`"x"` | `"z"`), `anchor` (`Vector2i`, middle cell), plus the usual `origin` / `size`.
- **Gate clearance.** Vehicles have a hull width (`VehicleInfo::width`: patrol 1.9 m, MRAP 2.0, APC 2.9, tank 3.7); a gate
  is 2 m clear, a vehicle gate 6 m. Wider than 2 m (`veh_wide()`: APC, tank) = only through vehicle gates, and only
  through their middle cell (lined up with the opening); patrol / MRAP use any gate cell. Routing keeps two cost grids
  and component sets (narrow / wide). Requisitions: `ERR_GATE_TOO_NARROW` when the convoy has a way in only through
  normal gates (before `ERR_NO_ROUTE`; `ERR_NO_GATE` unchanged for a walled base without any gate); orders: the same
  reason when the only route needs a normal gate. `get_requisitions()` vehicle entries add `gate`
  (`"gate"` | `"vehicle_gate"`, the narrowest it can pass).
- **Roads** are refused on cells steeper than the routing limit (`VEH_MAX_SLOPE_DEG` 25°): `ERR_STEEP`; and on mine cells
  (armed or spent): `ERR_NOT_BUILDABLE`, like buildings.
- **Convoys** requisitioned in a row queue along their road: the newest starts at the map edge, those still near it move
  ahead along their own routes to `CONVOY_SPACING_M` 9 m apart, and they follow one another in.
- **Fixed time steps.** At dt 0.2 s the last substep was ~1e-8 s (float remainder of 6 × 1/30); the vehicle read its
  speed back as moved / dt, i.e. 0, and started from standstill every frame (dt 0.067 / 0.1 hit the same on other
  positions). `Game::step` now folds a remainder under 1 % of a substep into the last one, and the vehicle keeps its speed
  unless a step was actually blocked. Separation is per second. Test steps at 1/60, 0.067, 0.1 and 0.2 s.
- **Bay reports.** The core flags agreed (`in_bay` ⇒ not `on_apron`, `bays[].in_bay` = `get_vehicles().in_bay`); the
  "On the apron: Patrol 1" line came from the panel's position test, which also caught a vehicle in the neighbouring
  building's bay. `get_cell_info` on a garage / hangar adds `apron: [vehicle ids]` (parked on this building's apron,
  from the core flags; `Game::apron_vehicles`).
- New reasons (EN + NL, `_BLOCK_STEP_3F_CORE`): `ERR_NO_EXIT`, `ERR_GATE_TOO_NARROW`, `ERR_STEEP`.
- Performance (`core_bench 30 vehicles`, the bench now also places a vehicle gate): within the noise of the shared CPU
  next to the previous build run alternately in the same session (see the commit message); grid rebuild with both
  component sets ~1.6 ms (was ~1.3).

**Hull fix (3f, C++, GPU recheck)** (tests `tests/core/test_vehicles_playtest.cpp` "hull fix" / "garage doors" / "vehicle
gate over a normal gate"; numbers in `game.h` after `VEH_LOOK_S`)
- **Capsule hulls.** A tank (7.4 m) and an APC met nose to nose with up to 3 m overlap for 6 s: the hull was one circle
  of ~2 m round the centre. `VehicleInfo::radius` is gone; `length` and `beam` match the render models
  (`dp_world_render.cpp` `VEH_LEN` / `VEH_WID`): patrol 4.6 × 2.0 m, MRAP 5.6 × 2.4, APC 6.6 × 2.8, tank 7.4 × 3.5.
  The hull is a capsule along the hull yaw: radius `beam / 2` (1.0 / 1.2 / 1.4 / 1.75 m), segment `length - beam`
  long (half 1.3 / 1.6 / 1.9 / 1.95 m), so it reaches nose and tail exactly; the box corners poke out at most 0.36 m.
  `width` (gate clearance) is unchanged. Core API: `vehicle_hull(kind, x, y, yaw)` / `vehicle_hull(v)`,
  `hull_clearance(a, b, &nx, &ny)` (air between two capsules, < 0 = overlap), `hull_point_clearance(c, x, y)`,
  `vehicle_clearance(a, b)`, `vehicle_bound_r(kind)` (half length: broad phase).
- **Non-overlap** uses the capsules for every pose: a step **and a turn** (the nose and tail swing) may not make two
  hulls overlap, or overlap more than they already do. Separation, the waypoint skip under a parked vehicle, the
  re-plan avoid cells, and the dead (contact within 0.6 m of the hull surface, crushing under it, pushed out along
  the surface normal, facing the hull) use the capsule too.
- **Look-ahead.** The own capsule is swept along the way it drives, in the frame moving with the other vehicle
  (relative velocity), `VEH_STEER_LOOK_S` 2 s ahead, plus the plain sweep over `VEH_LOOK_S` + `VEH_FOLLOW_M` 1.5 m;
  "in the way" = the sweep comes closer than `VEH_GAP` and driving on brings them closer. "The way" is towards the
  route point `VEH_WAY_AHEAD_M` 8 m on (the next waypoint swung sideways as soon as a vehicle stepped off its line).
  Braking stops `VEH_GAP` short within `VEH_LOOK_S` (half each when it comes towards us); one ahead the same way is
  followed `VEH_FOLLOW_M` further back.
- **Passing.** Head-on (it comes towards us) both steer right at once (before: only the lower-priority one, the other
  after 0.6 s). The aim point is beside the other hull's **near end** (not its centre), out by both radii + its sideways
  extent + gap + 0.4 m, and far enough short of it that our nose clears it; never back towards it when it is already
  that far aside; closer than `VEH_PASS_SLIDE_M` 1.5 m it slides along the other hull. A vehicle keeps to the side it
  chose (`Vehicle::pass_id` / `pass_side`) until the other hull is behind its own: without that, two oncoming vehicles
  each saw the other's swerve as room and swerved back. A waypoint is also skipped once the vehicle is past it along
  the route (after stepping aside it turned back for it). "Held up" is judged on `Vehicle::progress` (m/s along its
  way, smoothed over 0.5 s; < 0.3 = held up), not on a single step (sliding to and fro beside a hull counted as moving).
- Results: tank vs APC head-on on a one-cell path pass in ~21 s without stopping, at least 1.3 m apart (dt 1/30 and
  0.1); four vehicles patrolling one road for 2 min (tank, APC, MRAP, patrol, overlapping legs) never overlap, ≥ 0.1 m;
  eight vehicles swapping through one crossing never overlap (they may touch in the scrum in the middle) and all arrive.
- **Vehicle gate over a normal gate.** `vehicle_gate` may now cover normal gate cells (besides wall and free cells);
  each gate under it is removed and **refunded like a demolish** (half the gate cost, capped by storage); walls under
  it are replaced without refund as before. Placement cost / check unchanged (full 60).
- **Garage / hangar doors stay clear (`ERR_BLOCKS_EXIT`).** The two cells straight in front of each bay door of an
  existing garage / hangar (`Game::bay_exit_cell`) take only roads: `can_place` of any kind whose footprint (vehicle
  gate: its 3 cells) covers one is refused with `ERR_BLOCKS_EXIT`, wall lines over one are invalid with that reason,
  and mine rectangles skip those cells (not counted, not laid). New reason EN + NL in `_BLOCK_STEP_3F_CORE`.
- Performance (`core_bench 30 vehicles`, alternating 6 runs each with the previous build in the same session): mean
  1.07 vs 1.05 ms, p95 1.44 vs 1.43 ms (noise).

**SecPiet 3f review fixes (ported onto the capsule avoidance) and gate lanes** (tests "SecPiet 3f: ..." and "gate
lanes: ..." in `tests/core/test_vehicles_playtest.cpp`)
- **Queues settle** (SecPiet ab4fdeb): re-plans around / back-offs count per goal (`Vehicle::block_rounds`, not reset
  by progress); past `VEH_BLOCK_ROUNDS_MAX` 12 the vehicle holds (`unreachable`). The stuck timer only pauses while
  it really waits behind another vehicle (`block_t` > 0.5 s); a new goal resets `block_replans` / `block_rounds`.
- **Map edge** (SecPiet 28d9e7e): steering / backing-off targets off the map (or NaN) are refused (`cell_of` clamps).
- **Gate lanes (turn-taking).** Every gate (normal or vehicle gate) is one lane, crossed one direction at a time.
  A vehicle whose route (next 12 cells) crosses a gate takes the lane within `VEH_LANE_CLAIM_M` 18 m (+ half its
  length) of the gate line if the lane is free (and nobody on the other side has waited longer) or held by vehicles
  coming from its own side while nobody on the other side has waited `VEH_LANE_FAIR_S` 12 s; otherwise it waits with
  its nose `VEH_LANE_HOLD_M` 12 m short of the gate line (`Vehicle::lane_wait_cell`). It frees the lane once its hull
  is past the gate (or its route no longer crosses it). Vehicles queued behind a waiting one wait in line (no
  steering round it, no re-plans or back-offs while waiting); a vehicle waiting at the holding line counts as
  stationary for the others (they drive round it, a goal behind it counts as reached). Within a gate's holding zone
  "close enough" (spot taken / stuck near the goal) does not count as arrived, so nobody parks in the lane's mouth.
  After backing off from a vehicle it was passing, it tries the other side. The lane state is rebuilt every substep
  (`Game::gate_lanes_`); narrow vehicles also take turns at a vehicle gate (simplest rule).
- Result: 8 and 12 vehicles (patrol / MRAP / APC / tank, 8 m apart) swapping sides through one vehicle gate all reach
  their goals in ~40-55 s (dt 1/30 and 0.1), never both directions in the lane, no hull overlap; before, 11 of 12 gave
  up. Limits: packed tighter than a tank length (6 m apart) the waiting row can wall off the exit and some still give
  up at large steps.
- Performance: `core_bench 30 vehicles` mean 0.98-1.04 ms, p95 1.18-1.43 ms (5 runs).

**SecPiet gate-lane review (5edd543, cherry-picked)** (tests in `tests/core/test_gate_lanes.cpp`): the lane holder
never queues behind a waiter (only a vehicle without the lane does); lane keys (`lane_cell` / `lane_wait_cell`) are
re-keyed to the gate's anchor cell each substep (a vehicle gate built over a normal gate in use).

**Bay fix (3f, GPU check of 2d84cd7)** (tests "bay fix: ..." in `tests/core/test_vehicles_playtest.cpp`)
- Symptom: after a few sorties with 8 vehicles, one stood inside its own garage / hangar between the bays (not in a
  bay), unreachable, wearing on the "apron", holding the bays; a new order failed; the others queued at the gate.
- **Route start inside a building.** `Game::veh_route_start(v, &first)`: a vehicle in its bay, or standing anywhere
  inside a garage / hangar footprint (`bay_building_at`), starts its route at that bay's apron cell (its own bay,
  else the nearest one, `nearest_bay`) and drives straight out first. Used by `vehicle_set_goal`,
  `check_vehicle_order` (orders from inside work again) and `vehicle_pick_bay` (it no longer loses its bay, home -1,
  because its cell had no routing component). In `vehicle_drive` a vehicle inside any garage / hangar may drive
  through that building's cells.
- **Bay lane.** `Vehicle::bay_lane` (set each substep): inside a garage / hangar footprint, or on the two cells in
  front of its own bay door while driving in (`goal_in_bay`) or just out (`path_i` 0). On a bay lane the vehicle
  ignores other hulls (pose check, blocker sweep, passing, waypoint occupancy) and no pair with it is pushed apart in
  `vehicle_separation`; the others still yield to it. So the neighbour bay's longer hull can no longer block or push
  it off its straight lane.
- **Recovery.** `vehicle_bay_unstick`: standing still (< 0.2 m/s) inside a garage / hangar footprint, not in a bay,
  for `VEH_BAY_STUCK_S` 4 s: a return to that building is put in its bay (reported parked); anything else is put on
  the apron point in front and its order (move / sortie / guard / patrol target) is planned again from there (a
  hold stays held on the apron). Not triggered in the regression runs; a safety net.
- **Return retry.** A return that gave up short of home (`unreachable`, parked) also tries again every
  `VEH_RETURN_RETRY_S` 10 s while its bay is reachable on the map (`veh_return_open`): only vehicles made it give up.
- **Gate lane, in line.** The same direction enters a held lane only a hull length behind the last user not yet
  across the gate line (`dn > last + 2*bound + 2`, `GateLane::last`): side by side, two tanks made for the one middle
  cell of a vehicle gate together and gave up there. The waiter nearest the gate line claims first
  (`GateLane::near`); a free lane goes to the side that waited longest as a side (not just the vehicle). A lane
  holder behind another holder of its own direction further across the gate line, and ahead of it on its way,
  follows it (no steering, no block escalation). Same-direction waiters behind a held lane stop at half the
  holding distance.
- Result: 8 vehicles (patrol, 2 MRAP, 2 APC, 3 MBT) with matching bays in 2 garages + 2 hangars behind a ring with
  one vehicle gate, sortie out and back: all in their own bays after every round, none ever unreachable, at dt 1/30,
  1/60 and 0.1 (test: 4 rounds; checked to 8 rounds, ~110-150 s per round incl. the 20 s quiet wait). Without the
  in-line rule the test fails (unreachable at the gate); without the route-start fix an order from inside a garage
  is refused.
- Limits: the lead's exact "pushed between the bays" case was not reproduced in core (a garage / hangar exit-and-
  return sweep passes with or without the bay lane); the bay lane, route start and recovery cover it defensively.
  10 vehicles through one gate: the twelve-vehicle swap test still passes (8 m apart); a dense crowd is now served
  one at a time in line, slower but not jamming in the gateway; not measured on the GPU maps. Not done: claiming
  the lane by distance to the gate itself rather than the wall line, and caching `bay_exit_cell` (preview only).
- Performance: `core_bench 30 vehicles` mean 0.97 ms, p95 1.19 ms (baseline 0.98 / 1.19).

**Order retry (3f, GPU recheck of 4cb562b)** (test "order retry: ..." in `tests/core/test_vehicles_playtest.cpp`)
- Symptom: all 8 vehicles ordered out at once (sortie / move): in 9 of 35 runs one was still inside the walls after
  4 min, unreachable (it gave up in the crowd at the vehicle gate); a new order fixed it.
- `Game::vehicle_order_retry`: a move / sortie / patrol that gave up (arrived + `unreachable`, not in a bay) while its
  target (patrol: the current leg's end) is still reachable on the static grid from where it stands
  (`veh_reachable` from `veh_route_start`) plans again every `VEH_RETURN_RETRY_S` 10 s (`Vehicle::retry_t`), with
  fresh block rounds. A real no-route (target not reachable on the map) still holds as before. Meanwhile a sortie
  does not start its quiet wait (so it does not turn home short of its target) and a patrol is not turned into a
  hold. Guard already re-plans whenever it is off its post.
- Result: 8 vehicles (2 garages + 2 hangars, one vehicle gate) ordered out at once on sortie and on move are all
  beyond the wall within 180 s at dt 1/30, 1/60 and 0.1, with targets 6 m apart just beyond the wall (fails without
  the retry) and spread further out.
- Limits: 10 vehicles through one gate fill all targets in about 4 of 10 GPU rounds (lead: minor, left as is).
- Performance: `core_bench 30 vehicles` mean 1.00 ms, p95 1.21 ms.
## FX contract (hot effects, `src/godot/dp_fx.*`)

`DPFx` (owned by DPWorld as `fx_`) draws pooled effects as stateless shader particles: each
particle is one MultiMesh instance written once at spawn and animated in the vertex shader from one
`fx_time` uniform (no per-frame CPU work per particle, no nodes per event, same in Forward+ and
Compatibility). Fixed pools: 4096 puffs, 2048 sparks, 768 debris, 512 casings, 256 decals, 24
looping fire slots, 12 OmniLights (cap by quality, newest/biggest blasts first, then fires near the
camera focus).

- C++: `fx_.explosion(pos, size)` (1 = mine, 0.45 wall, 2-3 generator / tank shell),
  `fx_.impact(pos, normal, DPFx::SURF_*, delay)`, `fx_.fire(pos, size, duration)` -> handle,
  `fx_.extinguish(handle)`, `fx_.keep_fire(key, pos, size)` (per frame), `fx_.casing(pos, side, kind)`,
  `fx_.muzzle_light(pos, strength)`, `fx_.scorch(pos, radius)`, `fx_.set_quality(0..3)`.
- Script: `get_camera_shake()` (0..1, read by camera_rig.gd, off with reduce motion),
  `set_fx_quality(q)` / `get_fx_quality()` (0 Low .. 3 Ultra, default 2), `fx_explosion(pos, size)`,
  `get_fx_stats()`, dev `debug_fx(kind, pos)` (explosion, explosion_small, explosion_big, fire,
  fire_big, impact_dirt/_concrete/_metal/_flesh/_wood, barrage, casing, scorch). F8 in debug builds
  cycles test effects at the mouse.
- Hooks: MineBlast and StructureDestroyed events (explosion by kind, fire for timber/fuel kinds),
  every ShotEvent (hit = blood at the walker, miss = dirt at the end of range, delayed by tracer
  flight; casings; CIWS/rifle light pop), structures below 30 % HP burn (walls, gates, poles excluded).
- Bench: `godot --headless --path game --script res://dev/fx_bench.gd` (bursts, a 20-blast
  "minefield" in one frame, a 5,000-walker night, the clock rebase check). For real RenderingServer
  costs run it under `xvfb-run` with `--rendering-driver opengl3 --rendering-method gl_compatibility`.
- Upload path (DevPiet): spawns write a CPU mirror of each pool; `flush()` sends the frame's new
  instances once, at the end of `update_fx` (script entry points `fx_explosion`/`debug_fx` flush
  themselves). Pools with nothing alive are hidden (no draw, no vertex work for dead instances).
  The fx clock is rebased by 4096 s when it reaches 8192 s (power-of-two shift: live particle ages
  stay bit-identical, `get_fx_stats()` `rebases` / `rebase_mismatch`). Soft puffs: High/Ultra use a
  shader variant with the depth read; Low/Medium a variant compiled without the depth texture.
  Damaged-structure fires check only the non-wall structures (index list cached per
  `structures_version`). Dev kinds for `debug_fx`: `minefield`, `time_skip` (pos.x seconds).
- Lighting (polish round): the puff shader is lit (custom `light()`: wrapped diffuse plus forward
  scattering, each light capped so a blast's own flash light cannot wash its soot out; no specular,
  no received shadows), so smoke, dust and the fireball's soot take the
  moon, lamps, searchlights and the pooled fx lights in both renderers; glowing parts (fireball,
  flash, flames, blood mist, fire-smoke under-glow) go through `EMISSION`. ALBEDO/EMISSION are
  written premultiplied (blend_premul_alpha). Uniform `night` (1 - daylight, from `update`) raises
  the soot albedo up to x4.5 at night: black smoke by day, dark blue-grey under the moon. Smoke puffs
  have a dense core with a soft ragged rim, thin from 100 % to 50 % peak opacity over their life and get a lumpy
  sphere normal. Fireball temperature falls with age (`exp(-1.5 age)`): white core only for the
  first ~0.1 s, yellow-orange to ~0.4 s, deep orange-red to ~1 s, then soot; emission energy falls
  with temperature (`0.55 + 3 T^3`). Below white heat the ramp is held saturated (less green and blue:
  AgX bleached the bright orange mid-blast to peach at night), the deep-red phase keeps a small glow
  floor of its own, and the soot inside the hot ball is barely lit (lit grey soot over the glow read
  muddy). The fireball is spawned after the ground dust and dirt so it draws on top of them.
  The generators' diesel smoke (`m_smoke_`, CPUParticles3D) is lit the same way (lambert wrap, albedo
  gain x5 at night in `DPWorld::update_lighting`).
## World look and graphics quality (DesignPiet, `src/godot/dp_look.*`)

`DPLook` (owned by `DPWorld` as `look_`) is the presentation layer for the ground and nature. No
gameplay state; `dp_world_render.cpp` only calls into it (`build_static_world`, `build_terrain_mesh`,
`build_water_mesh`, `rebuild_trees`, `sync_visuals` on structure changes, end of `update_lighting`).

- **Terrain shader** (`ShaderMaterial` on the terrain mesh, world-space, no UVs): a 256x256 biome map
  (`splat`: r forest, g road incl. bridges, b sand, a worn ground) plus a 512 px tiling noise texture
  (r/g fbm, b/a detail normal), both generated at start. Grass lush/dry by macro noise, dark clumps,
  forest litter, bare dirt patches, rock on slopes (> ~0.2 slope), sand and a dry shore band, wet band
  and silt at the waterline, asphalt road with cracks and a gravel shoulder, slow cloud shadows by day,
  detail normals from the noise texture (mipmapped, so no shimmer at full zoom-out). Biome edges are
  noise-warped; the masks are blurred once on the CPU so cells never show as stairs.
- **Worn ground**: `structures_changed()` rewrites only the alpha channel (structures and houses at
  full value, a two-cell soft ring round them) and re-uploads the 256 KB texture. Grass, bushes and
  rocks read the same mask in their vertex shader and shrink away, so placing or removing a structure
  never rebuilds grass meshes.
- **Player roads and paths** (phase 4 fix): `set_roads(game)` (from `DPWorld::rebuild_roads` on
  `roads_version`) bakes a 1024x1024 RGBA8 distance field (`road_tex`, 4 texels per cell, texel i at
  world i * 0.5 m so a cell centre lies on a texel): r path / g paved = 1 - distance to the laid centre
  lines / 2.5 m (half-segments from each road cell's centre to its connected road or map-road
  neighbours; diagonals only on a clean diagonal), a = centre-dash code of the cell (1 x, 2 y, 3/4
  diagonals; straight one-cell paved runs, every other cell). Only cells within two of a road are
  written; the whole texture (4 MB) is uploaded once per road change. The terrain shader paints from
  it: paths as packed brown sand / fine gravel with two darker wheel ruts (at 0.52 m from the centre
  line, so they follow bends) and a frayed soft edge; paved roads as worn dark asphalt with cracks,
  blocky darker repair patches, lighter polished wheel paths, a faded centre dash (drawn exactly from
  the cell centre, `texelFetch` of the code), crumbling edges with dirt and a gravel / dirt verge.
  `ground_masks().z` includes it, so grass, bushes and rocks fold away within ~1.5 m of a laid centre
  line. Trees whose crown (85 % of the variant's crown radius x scale, at least 1.6 m) reaches a laid
  road cell are not drawn (`rebuild_trees`, phase 5; the core already kills the trees in the cell itself). The old vertex-coloured decal skin
  (`build_road_chunk`) is gone.
- **Trampled grass** (phase 4 fix): `trample(x, z, r, amount)` stamps a 512x512 R8 map (1 texel per
  metre) along tyre / track prints off roads; the grass vertex shader lays blades flat (to ~18 %
  height, pushed out) and darkens them by its value. `update_trample(dt)` (game time, from
  `update_fx`) lowers every pressed texel by 2 per 0.5 s (full -> 0 in ~64 s) and re-uploads the
  256 KB texture at most 4 times a second while anything changed.
- **Grass and clutter**: per 32x32-cell chunk (64 m, 8x8 chunks) one `MultiMeshInstance3D` each for grass
  tufts (8 blades, 24 tris), bushes and rocks, with a chunk `custom_aabb` (frustum culling per chunk)
  and `visibility_range_end` (whole far chunks skipped). Transform-only instance data, no shadows,
  generated once per game / quality change; no per-frame CPU work. Tufts take the exact ground colour
  (`grass_tint()` is shared GLSL), sway with the game's wind (`wind`, `wind_dir`, gusts from noise)
  and shrink to nothing between `fade_start` and `fade_end` camera distance.
- **Trees**: three pine variants (6-7 tiers of drooping branches as star-shaped skirts: ridges arching
  out to drooping tips, dark notches between them, ~330 tris) and three broadleaf variants (a dark core
  plus ~20 small clumps on an ellipsoid shell, limbs, ~470 tris). One shared foliage palette with
  baked vertex AO (lower tiers/clumps, notches and undersides darker, tips lighter); clumps differ more
  in value from each other than within one (per-vertex jitter kept small, it read as facets); the
  variant's hue rides on the instance colour. Wind sway in the vertex shader (`COLOR.a` = sway weight):
  slow gusts, a small slow swing and a tiny flutter (fast per-vertex flutter made crown edges crawl).
  Texturing uses the rest pose, so the leaf pattern rides on the swaying crown instead of swimming.
  Leaf look (polish round 2): no procedural leaf cells any more (their regular borders read as reptile
  scales and aliased into flicker). The fragment reads a generated, mipmapped **leaf-cluster texture**
  (`leaf_tex`, 256 px: overlapping soft domes of two sizes combined by max, so neighbours meet in soft
  valleys; r height, g per-dome tone blended by height, b/a normal) three ways at 1.7 m per tile, plus
  the value noise at ~0.6 m for leaf masses. Albedo, AO and bumped normals come from both; the cluster
  relief fades with the pixel footprint (`fwidth` of the world position), the texture's mips do the rest.
  Broadleaf lobes carry their unit direction (UV, UV2) so the shader tears their outlines: towards a
  lobe's projected rim the gaps between leaf clusters are discarded (ragged edges, small holes onto the
  darker clumps and core behind) and the rim darkens. Everything averages to about 1, so the full
  model and the far LOD (same shader) match in tone. `light()`: half-Lambert squared wrap (smooth,
  no terminator), backlit translucency, and at night (`night`
  uniform) a cold blue-grey moon sheen on canopy tops plus a moonlit lift, so forest edges read as
  shapes while the inside stays dark.
  Visible meshes cast no shadow; per-chunk shadow-only proxies (two stacked 7-sided cones, 28 tris; a
  lumpy 20-tri ball plus stem) do. They are built for a reference tree and stretched per variant
  (instance transform: crown radius sets the width, tree height the height) and stay at ~75-80 % of
  the crown radius with the tip below the tree's tip: the old pine proxy reached 7.9 m over 6 m pines,
  and a proxy surface at or outside the crown gave the dotted self-shadow on pine tops. Sun shadow on
  foliage is held at >= 30 % (keeps the soft-shadow filter's grain off the crowns). Built from
  `terrain.trees` (alive only) on `trees_version`.
  Far LOD (same builders: 3 tiers x 6 branches ~70 tris; core + 10 larger clumps ~220 tris, same
  palette and instance colour). Near and far meshes share the tree shader (two materials,
  `lod_side` 0/1). The swap has no screen-door any more (the dither read as a dotted pattern): over
  `TREE_FADE` (6 m) around the preset's tree LOD distance (75 / 95 / 120 / 170 m), offset per tree by
  a hash over `TREE_SPREAD` (18 m), both are drawn opaque; the far LOD grows in from 80 % inside the
  full crown, then the full crown sinks to 86 % into it and drops out. Swapped-out trees collapse in
  the vertex shader. Chunk visibility ranges overlap by `TREE_BAND` + 46 m so every tree of a chunk is
  covered during its swap.
- **Bushes** use the clutter shader compiled with `#define FOLIAGE`: the same leaf-cluster texture and
  noise (two planar reads), footprint fade and ragged outline; back faces seen through a gap are
  shaded as inner leaves. Grass and rocks compile without it (no cost there).
- **Shadow reach follows the zoom**: the sun's shadow max distance is `1.4 x focus distance + 10 m`,
  clamped to [preset, 1.5 x preset] (135-200 m on High), set in `update_lighting` when it moves by
  5 m. A fixed 135 m cut every shadow at once when zooming out past ~110 m.
- **Water**: depth from a 257x257 corner-height texture (both renderers, no depth texture): murky
  shallows to dark deep, scrolling detail normals (sun/moon glint), fresnel, fake sky reflection
  (`sky_col` follows the background colour). Shore foam: depth warped by two noise scales (the 2 m
  height grid no longer shows as straight segments), a soft 0.5 m gradient, ripples lapping in and
  torn into lace by a coarser noise (1.7 m) with wide ramps (no small sharp curls close up); the
  waterline fades in over the first centimetres.
- **Night fog** (Forward+ only; the Compatibility renderer has no fog shaders): a `FogVolume` box over the
  map and the land beyond its edge (24 m tall, height falloff 0.12, density up to 0.028, phase 5); env volumetric fog is enabled only after
  dusk (`night > 0.35`) and its global density stays 0. The haze must scatter, not absorb: anisotropy
  0.3 (a mild forward lobe: lamps and fires still halo, but the high camera also gets moonlight
  scattered back up; at 0.45 almost none came back) and the moon's `light_volumetric_fog_energy` 0.9
  (`MOON_FOG`, was 0.25), so it adds about as much light as it takes over moonlit ground (polish
  round 2: at 0.045 / 0.45 / 0.25 the open grass came out ~20-30 % darker than without the fog).
  Phase 5: the blue-grey albedo (0.62, 0.68, 0.78) at density 0.04 with ambient inject 0.8 still took
  ~15 % off open grass and turned it blue; now a neutral albedo (0.88, 0.9, 0.86), density 0.028 and
  inject 0.4: open grass with / without the fog 1.01 (mean pixel value, seed 4242, lavapipe).
  Lamps, fires and searchlights (fog energy 1) light it clearly. Night moon 0.62 and ambient energy
  1.3, slightly cold moon.
- **Grading**: `adjustment_contrast/saturation` per time of day (less saturated, more contrast at night).
- **Weathering**: `DPLook::weather(material)` sets a shared `blend_mul` overlay as `next_pass` on the
  house-style building materials (concrete, wood, sandbags, canvas, tin, the vertex-coloured models,
  village houses): grime splashed up from the ground (height above terrain from the height map), rain
  streaks on walls, a triplanar mottle. Darkens only, palette unchanged. One extra draw per object
  using those materials; walls (own shader) are not touched.

### `set_graphics_quality(quality: int)` / `get_graphics_quality() -> int`

0 Low, 1 Medium, 2 **High** (default, 1080p on an RTX 3060), 3 Ultra. Persisted by `Settings.graphics_quality`
(`user://settings.cfg`, `[graphics] quality`), applied by `game.gd` after `new_game` and when the
setting changes (pause menu and main menu: "Graphics" segmented control). Safe to call any time.

| | Low | Medium | High | Ultra |
|---|---|---|---|---|
| Grass tufts / grass cell | 3 | 5 | 8 | 12 |
| Grass fade (m from camera) | 50-70 | 80-105 | 110-145 | 160-210 |
| Bush/rock fade (m) | 80-110 | 120-160 | 170-220 | 230-300 |
| Tree far LOD from (m) | 75 | 95 | 120 | 170 |
| Night fog volume (froxels) | off | 64 x 64 | 64 x 96 | 96 x 128 |
| SSAO / SSIL | off / off | low, half size / off | medium / low, half | high / medium |
| Sun shadows | 2 splits, 90 m, 2k atlas | 4 splits, 115 m, 4k | 4 splits, 135 m, 4k | 4 splits, 170 m, 8k |
| Anti-aliasing / scaling | FXAA, FSR 1 at 77 % | FXAA | MSAA 2x | MSAA 4x |
| Shadowed local lights (phase 5) | 0 | 2 | 4 | 6 |

FSR, SSIL, FXAA and the fog volume apply in Forward+ only. Grass tufts are batched per 16x16 cells
(32 m boxes, 4 per chunk) so frustum culling drops more off-screen vertex work; bushes, rocks and
trees stay per 64 m chunk. `set_graphics_quality` also carries the hook for the
FX layer's `set_quality(int)` (comment `// FX quality hook` in `dp_world.cpp`).
Measured (seed 4242, 1080p, Compatibility renderer counts, start view): before this change 70 draw calls,
1.67M visible + 6.6M shadow primitives (trees drawn and shadowed over the whole map); High now ~200-270 draw
calls, 1.7-2.3M visible + 0.63-0.70M shadow primitives over zoom 75-170 m; Low 0.5-0.8M + 0.3M, Ultra
3.3-4.4M + 0.7-0.8M. Build cost: grass/clutter for a new map ~60 ms (High), noise texture once ~120 ms,
worn-ground refresh on a structure change ~1 ms (DevPiet: now a dirty rectangle, only cells within
two steps of a changed footprint are recomputed; same values as the full pass).
`debug_render_stats()` also has `fx_usec`, `drain_usec` (last frame), `worn_usec`, `worn_updates`,
`worn_rect_cells` (last worn-ground refresh). It adds `grass_instances`, `tree_instances`, `graphics_quality`, `draw_calls`,
`primitives`, `objects`, `video_mem` and `fps`.

## Vehicles and helicopters look (graphics phase 4, DesignPiet, `dp_world_render.cpp`)

Presentation only; no gameplay or `get_state()` change.

- **Paint shader** (`VEHICLE_SHADER`, one material `m_vehicle_` for body, turret, gun and wheel
  batches): vertex colours (sRGB) plus model-space triplanar noise (`look_.noise_texture()`): mud
  splashed up to a ragged line, dust on up faces, rain streaks, chipped paint, soot on wrecks.
  Vertex alpha < 0.95 marks lamp glass (0.5 head white, 0.25 tail red, 0.75 amber marker), lit by
  `INSTANCE_CUSTOM.x`. Per-instance custom data: `x` lights on, `y` wreck, `z` part height offset
  above the hull origin (turret/gun), `w` mud line height (per kind, `VEH_MUD`). Helicopters use the
  same source compiled with `#define STATIC_MODEL` (uniform `static_custom` instead of instance data).
- **Models**: detail kit appended to the existing bodies/turrets (door seams, handles, steps,
  jerrycans, stowage boxes, tow cables, mud flaps, antenna bases, periscopes, spare wheel, small
  7-segment stencil numbers in `K_STENCIL`, one small Sodium marker per vehicle). Wheels: 16-segment
  tyre with alternating lugs, dished rim, hub and nuts. Track shader: plates, grousers, guide horns,
  mud on the lower run, scrolls with distance travelled.
- **Motion** (`update_vehicle_visuals`, all visual, smoothed per vehicle in `VehVisual`): wheel spin
  from travelled distance, front-axle steering from yaw rate (APC 2nd axle at 0.55), spring-damped
  body pitch/roll from acceleration and turning (w 9, zeta 0.35, fixed 1/60 substeps), gun-shot kick
  and barrel recoil run-back (`VEH_RECOIL`), per-wheel suspension following the ground (+-0.16 m,
  wheeled kinds).
- **FX** (pooled `DPFx`, see FX contract): `fx_.exhaust` (engine on, more under load),
  `fx_.dust_trail` (speed > 1.2 m/s, none on paved roads and water, 0.45x at night, less on paths,
  more on sand and for tracks; cap 3 per frame; ground dust like the wash), `fx_.track_mark` (pool `marks_`, 2048 strips, one
  per side every 2.4 m (`MARK_STEP`, 2.8 m long, overlapping soft ends), life by quality
  0 / 25 / 50 / 80 s, none on Low, capped at 0.8 * 2048 / (prints laid per game second, smoothed over
  ~2 s) so a print has always faded before the ring reuses it; multiply-blended down to ~28 % of the
  ground (darker on sand, dirt and through the trampled grass), fades out),
  `fx_.muzzle_blast(pos, dir, size)` per weapon (0 HMG/coax, 1 autocannon, 2 tank gun: flash,
  smoke cone, side jets, ground shock and dust ring when close to the ground),
  `fx_.rotor_wash(center, radius, strength, dt, hard)` (soft dust ring under a low rotor; grey on
  pads and paved ground). Wash and wheel dust are `P_GROUND_DUST` puffs (z = ground height): a
  gaussian blob gone by 0.82 of the quad radius, faded out over the lowest 0.6 m above the ground
  (analytic, all qualities) plus a 1.6 m soft-particle depth fade on High/Ultra, so looking down on a
  landing helicopter shows no square planes and no straight cut where a sprite meets the terrain. All spawns scale with the fx quality spawn factor.
- **Lights**: emissive lamps on all lit vehicles; real SpotLights (pool of 6) only for the lit
  vehicles nearest the camera focus: 2 / 3 / 4 / 6 by Low..Ultra.
- **Helicopters** (`HeliVis`, one per flight kind: supply and troop): lofted fuselage with glazed
  nose, open doors, hoist arms, boom, fin, gear, antennas, nav/anti-collision/landing lamps, cabin
  glow at night; landing SpotLight at night below 45 m. Rotors: real blades while slow
  (rpm < 0.55 and < 0.5 rad per frame), otherwise a `ROTOR_SHADER` disc so they never strobe: lit
  light-grey alpha (blade tops catch the sky, so it reads over the dark airframe and ground from
  above), blade smears trailing each ghost blade, faint arcs, darker tip ring, a little denser
  edge-on. Render priority 7 (after the fx puffs 5 and sparks 6: the wash dust under a hover used to
  paint over the disc, so from above it vanished), custom AABB with 1 m depth. `spin` / `strength`
  (and the grass `wash0`/`wash1`) are sent with cached StringNames. Body pitches/rolls with its velocity. Rotor wash below
  ~14 m: `fx_.rotor_wash` plus `look_.set_wash(slot, pos, radius, strength)` which bends and
  flattens grass and bushes (clutter shader uniforms `wash0`/`wash1`, sent only on change). The old
  tan dust-ring meshes (hard edge where they cut the terrain) are gone.
- **Fast-rope** (troop flight): two ropes drop from the hoist arms over the last 3.5 s of the
  inbound leg, two figures slide down, ropes stay while hovering and are cut early in the ground phase.
- **Drones**: flying drones swap their props for a small rotor-shader blur disc (one MultiMesh).

## Balance pass 1: steady materials income (playtest 2026-12-15)

Playtest: materials only came from the 600 start stock and demolition refunds, so a base stalled
after a wall and a few MG towers. Now:

- **Supply line** from High Command: `SUPPLY_LINE_PER_MIN` = 60 materials a minute (game time at x1,
  so real minutes at normal speed), day and night, added whole each substep (`materials_income`,
  fraction carried in `materials_acc_`). A full store loses the delivery; no backlog.
- **Command rating** 0..`RATING_MAX` (20): +1 at each dawn (`RATING_NIGHT_HELD`), +1 more when no wall
  cell was breached (`RATING_NO_BREACH`), +1 every `RATING_KILLS_PER_LEVEL` (250) kills (`RATING_KILLS`).
  Each level adds `RATING_PER_LEVEL_PER_MIN` (10/min). Event `SupplyRatingUp` (a = rating, key = reason)
  -> signal `supply_rating_up(rating, reason_key)`.
- **Supply depot** (`supply_depot`, 3×3, 100 materials, 250 HP, max `DEPOT_MAX` = 3, `ERR_LIMIT_REACHED`):
  +`DEPOT_PER_MIN` (20/min) each. Blocks like other buildings, burns like a warehouse.
- `START_MATERIALS` 600 -> 1000, `BASE_MATERIALS_CAP` 600 -> 1500.
- `get_state()`: `materials_per_min`, `supply_line_per_min`, `depots_per_min`, `supply_depots`,
  `supply_depots_max`, `command_rating`, `command_rating_max`, `rating_kills`, `rating_kills_per_level`.
  `get_cell_info` on a depot: `materials_per_min`.
- The unlimited test option is unchanged (materials topped up, no income added). Tests that count
  materials exactly call `Game::set_supply_line(false)`.

## Light and night (graphics phase 5, DesignPiet, `dp_world_render.cpp`, `dp_fx.cpp`, `dp_look.cpp`)

Presentation only: no gameplay or `get_state()` change. Searchlights keep their gameplay meaning
(same range, aim and on/off rules: lit when manned or automatic, powered, at night).

- **Light shafts** (`BEAM_SHADER`, searchlights and vehicle headlights): a ray-marched volume, not an
  additive cone skin. The mesh is a capped bounding cone `BEAM_BOUND` (1.45) x wider than the shaft,
  drawn back faces only with the depth test off, so each pixel is shaded once from outside or inside
  the beam. Per pixel the view ray is clipped to the bounding cylinder, the beam's length and the
  scene depth (depth texture), then `steps` jittered samples (10 searchlight, 6 headlight) integrate a
  gaussian density across the beam (`r0` / `r1` radius at the lens / far end) that thins along it,
  modulated by slow drifting dust from the shared noise texture. Output saturates (`1 - exp`), fog
  disabled. Soft edges from every angle, a soft end where the shaft meets the ground, no hard planes.
  With the eye inside the beam the haze is thinned by how deep inside it is (the old cone filled the
  screen with orange haze). Searchlight: cool white `C_SEARCH` `#DCE8FF`, shaft energy 0.32, SpotLight
  energy 22, cone 14 deg, spot attenuation 1.25 (soft pool edge), fog energy 0.35 (the shaft mesh draws
  the beam; the froxel fog only adds a little). The SpotLight sits 0.4 m in front of the lens so the
  lamp housing does not shadow its own pool once the light gets shadows. Headlights: one faint shaft per vehicle between its
  lamps (two overlapping cones stacked into hard wedges from above), energy 0.16.
- **Light budget** (`update_light_budget`, 4x a second): the lit searchlights, flares, pole lamps and
  building lights (barracks, HQ, research tent) nearest the camera focus get real shadows, flares
  first (weight 0.3), then searchlights (0.6), then lamps (1.0) on squared distance, none past 90 m,
  `SHADOW_LIGHTS_Q` = 0 / 2 / 4 / 6 by preset. Shadows are switched only when the choice changes.
  `debug_render_stats()`: `shadow_lights`, `light_candidates`. Omni lights use dual-paraboloid shadows.
- **Practical lights**: pole lamps are warm sodium pools (range 12 m, energy 1.8) under a glowing
  lamp; while the grid is short (`power_demand > power_produced`) or the fuel is nearly gone (< 8 L)
  they flicker: a slow dim wander plus short dropouts, per lamp out of phase, the bulb goes dark in a
  dropout. Barracks: a warm window-spill light in front of the long side lays a pool on the ground.
- **Flares** (`DPFx::flare(pos, burn)`, dev `debug_fx("flare", pos)`, burst 30 m over the point): up
  to 4; a white-hot camera-facing star with a soft halo (`FLARE_SHADER`) swinging under its canopy
  (two out-of-phase pendulums) as it drifts down with the wind at 2 m/s, a pale smoke trail lit by the
  flare itself, a warm-white OmniLight (energy 28+, range from the pool radius, attenuation 0.6, flicker) whose shadows
  swing. The gameplay flares (section "Artillery: illumination flares") call `fx_.flare`
  and light the visibility grid like a mine blast does.
- **Moon and sky**: the key light's angular size grows from 0.6 deg by day to 1.5 deg at night (softer
  moon shadows). Background is a `Sky` with `SKY_SHADER` (radiance 64, no `TIME`, re-rendered only when
  its colours change): horizon haze in the depth-fog colour, darker zenith, the moon disc and a cold
  glow round the key light (warm sun glow by day), stars at night (not in the reflection cubemap).
  Depth fog at night is moonlit haze `(0.085, 0.105, 0.15)` instead of the near-black sky colour.
- **Beyond the map edge**: the old flat dark plane under the terrain (a black band with the edge
  trees cut out against it) is replaced by the boundary extruded outwards in rings (4 .. 700 m), flat
  at the edge height, kept above the water, drawn with the terrain material (its biome map clamps at
  the border, so the edge biome carries on); the night fog box covers it, and `volumetric_fog_sky_affect` 1.0 lets
  that haze veil the low sky too (at 0 the horizon stayed a black band behind the tree line).
- **Leftovers from phase 1**: tree `light()` narrows the sun-shadow range with distance and on the far
  LOD (floor 0.3 near, 0.68 far; the moon sheen uses the same smoothed value): the filter grain read
  as dotted shadows on distant pines. Water depth uses a cubic B-spline of the height texture (four
  bilinear taps): bilinear heights kinked the shoreline and the foam along it at every grid corner.
- **Terrain / grass cost**: `road_box` (metres, round every laid road cell + 3 cells) and
  `trample_box` (pressed texels + 1) uniforms: outside them the terrain fragment and every grass /
  clutter vertex skip the road distance-field and trample reads. The trample decay loop runs over the
  pressed box only and the box empties when everything has sprung back. Both boxes go to the shaders as
  `Vector4`: sent as a `Color` the box came out wrong and clipped every road away.


## FX 2: artillery, air strikes, burning and collapsing buildings (graphics phase 6, DesignPiet)

Presentation only (`dp_fx.cpp`, `dp_world_fx2.cpp`, tree lean in `dp_look.cpp`): no core state, no
`get_state()` or gameplay change. Every effect is pooled and scales with the FX quality.

- **Impacts by calibre** (`DPFx::shell_impact(pos, calibre, boost)`, `DPFx::CAL_*`): one call per
  sim impact event. Table in `CAL_INFO` (blast size, crater radius, dirt fountain, smoke bank, extra
  shake): 25 mm burst 0.2 (+4 dirt kicks), 40 mm 0.55 / crater 0.8 m, helicopter rocket 1.1 / 1.1 m,
  81 mm mortar 1.2 / 1.3 m, gunship 105 mm 2.0 / 2.1 m, 155 mm howitzer 2.4 / 2.6 m, scout bomb 2.2 /
  2.8 m, heavy bomb 3.2 / 4.5 m, fuel-air 5.0 + 3.5 (no crater, 22 m scorch, 60 m pressure ring, dust
  ring). Mortar / howitzer / rocket / bomb / gunship impacts all go through it (`fx_event`).
  - **Crater** decal (`D_CRATER`, decal pool): dark bowl, brown thrown-out rim and spatter rays, the bowl
    glows for ~3 s; life 90 / 180 / 300 / 420 s by quality. The rim tone follows the daylight
    (`light_level` uniform: the decal is unshaded).
  - **Dirt fountain**: dark soil puffs shot up 5-10 m that fall back, clods thrown high, a hanging dust
    curtain. 105 mm and up add a fast, wide pressure ring.
  - **Smoke bank** (`DPFx::smoke_bank`, puff type `P_HAZE`): a low wide bank of dust and smoke that
    barely rises and drifts with the wind for ~20-60 s (105 mm and up, collapses). At most
    1 / 2 / 3 / 4 banks start per frame.
  - **Camera shake** grows with calibre and falls off with distance to the camera focus; the rig drops
    it with `Settings.reduce_motion` (unchanged).
- **Per-frame blast budget**: explosion sizes are summed per frame; past `Q_BLAST_BUDGET` (3 / 5 / 8 / 12
  by quality) every further blast spawns `budget / load` of its particles (>= 0.3) and far past it
  skips its pooled light. A 12-round salvo landing in one frame costs about as much as a few blasts.
  Dev kinds for `debug_fx`: `shell_mortar`, `shell_155`, `rocket`, `bomb`, `heavy_bomb`, `fae`,
  `gunship_105`, `gunship_40`, `gunship_25`, `salvo` (12 x 155 in one frame), `smoke_bank`.
- **Incoming shells**: artillery shells in flight (`Game::shells()`) are drawn for their last 1.4 s as a
  short grey streak along the arc (drawn thicker than a real shell, 2.3-3.2 m, so it reads from the RTS camera), stretched by speed (16 pooled meshes, newest first).
- **Muzzle blasts**: a howitzer round fires the tank-gun blast (flash, smoke cone along the barrel, side
  jets, ground shock ring and dust) from the barrel tip of its model; a mortar a smaller puff; the
  gunship a puff at the gun port pointing at the orbit centre (plus the existing light pops).
- **Trees knocked over** (`DPLook::knock_trees`): the core only fells trees for heavy and fuel-air bombs
  (inner 8 / 20 m). Around every big impact the render tips the trees of the cells within `r_full`
  over (~80 deg, away from the blast, a little spread) and leans those out to `r_part`: mortar 2.2 /
  5 m, 155 mm 5 / 11, rocket 1.8 / 4.5, 105 mm 4 / 9, bomb 5 / 12, heavy bomb 11 / 22, fuel-air 24 / 40.
  One RG8 texel per cell (`lean_tex`, read only inside `lean_box`), uploaded at most 4x a second; the
  tree, far LOD and shadow proxy shaders turn each tree about its foot. Looks only: the trees still
  count as forest in the core (vehicles, flow field). Splinters and leaves fly off.
- **Burning buildings** (`DPWorld::update_burning`): below 30 % HP a structure burns (as before); the fire
  now sits on the roof (masts and towers at the foot), grows from 0.75x to 1.6x as the HP falls, buildings
  2+ cells wide send up a **smoke column** (18 extra looping puffs per fire slot: ~35-40 m tall, widening,
  bending with the wind; black by day, blue-grey under the moon) once past a third of the way down
  (`Q_COLUMNS` 2 / 3 / 5 / 8 at once), 3+ cell buildings catch in a second and 4+ cell ones in a third
  place, and the model chars: a soot overlay (`material_overlay`, `blend_mul`, three levels) on every
  shadow-casting mesh of the visual. A repaired structure loses the soot. Kept fires grow / move by
  rewriting their slot (`keep_fire(key, pos, size, column)`), instances keep their phase.
- **Collapse** (`start_collapse` / `update_fx2`): a destroyed structure with a model (not walls, gates,
  fields, pads, the strip, stairs, sensors, poles) keeps its visual for ~2-2.5 s: it shudders, then
  sinks faster and faster (85 % of its height), squashes and tips (buildings ~0.15 rad, masts and
  towers 1.2 rad) under the soot overlay, with a dust burst rolling out along the ground at the start
  and a lower one when the roof hits (`DPFx::collapse_dust`: ground dust ring, rising cloud, stones
  and splinters, a dust bank). The burning wreck fire of destroyed buildings sends up a column too.
- **Ruins**: then a heap of debris (mound, broken blocks, charred beams or slabs) and a scorch mark stay on
  the footprint until something is built over it (checked on `structures_version`); at most 64 ruins
  (oldest dropped). Ruins are not in the core (they block nothing).
- **Smoke and sight**: since "Smoke in the simulation" (below) the core keeps its own smoke clouds,
  spawned from the same events and rules as these banks and columns; dense smoke blocks targeting,
  eyes and light for the dead in gameplay too.
- **Not here yet** (no gameplay for them): incendiary rounds.
- **Shots**: `game/dev/fx_shots.gd` drives the real game scene through these effects and saves PNGs
  (Forward+ via lavapipe, see its header).
- **Leftovers fixed after the GPU check** (puff shader and blast light, `dp_fx.cpp`; no extra passes):
  - *Straight edges in thick smoke by day*: the puffs wrote no `SPECULAR`, so the sky's ambient
    reflection was added over the whole quad whatever its alpha (premultiplied blending) and drew faint
    bluish squares inside dense smoke; now `SPECULAR = 0`. Smoke and dust also get a radial falloff
    under the noise (thin rim well inside the quad), the soft-particle fade depth grows with the sprite
    (`max(0.8 m, 0.4 x half-size)`, smoothstepped; High/Ultra), and a sprite whose centre comes within
    ~1-2 sprite sizes of the camera fades out (per vertex, all qualities). The fountain's dust curtain
    is spread round the column and thinner (it stacked into a flat brown disc over the smoke).
  - *Explosions' first frame*: the flash ramps in over ~0.04 s (30 % -> 100 %, tighter at first), is
    noise-broken, hot yellow-orange with a small white core and a soft edge (was a full-size gaussian
    x6 that bloomed into a flat white disc); the fireball's energy peak is lower (3.0 -> 1.9 x T^3),
    ramps in over 0.05 s, its rim is softer and its glow noise-broken.
  - *Night salvo close up*: the beige screen was the blasts' pooled lights on the ground, not the
    dust. Blast light energy `2 + 5 s` (was `3 + 9 s`), range `8 + 5 s` (was `10 + 8 s`), life
    `0.2 + 0.1 s` (was `0.3 + 0.15 s`), times the frame's budget share. Lit dust also takes the cool
    night ambient (`0.62 x mix(1, ambient x 1.25, night)`).
  - `fx_shots.gd` scenes `salvo_day_close` (12 x 155 mm + smoke bank from 40 m) and
    `barrage_night_close` (same salvo at night, 22 m, 38 deg pitch).

## Walker animation (VAT) (graphics phase 7, DesignPiet, `dp_people.cpp`, `tools/blender/`)

The dead move with hand-keyed clips made in Blender instead of the old sine gait in the vertex
shader. The clips are baked to a **bone animation texture** (the "bone" mode of a vertex animation
texture): per frame, the pose of each of 16 bones. The walker shader skins every vertex to two bones
itself, so 5000 MultiMesh instances stay one draw each, with no CPU skinning or AnimationPlayer.
Bones rather than per-vertex offsets because the shader also reshapes each walker (heavy / thin
build, belly, hair style, long hair): bone transforms deform those shapes correctly, and the near
(lod 0) and far (lod 1) meshes use the same bake with no vertex-order coupling.

**Pipeline**
1. `tools/blender/walker_anim.py` (run with the `bpy` module or `blender -b -P`) builds the armature
   at the walker's rest joints (pelvis, spine, chest, head, thigh / shin / foot and upper arm /
   forearm / hand per side), IK legs (ankle targets, knee poles, foot orientation from the target),
   keys the clips, samples every frame and writes `game/assets/anim/walker_anim.bin` + `.json` and
   the authored scene `tools/blender/walker.blend`. Deterministic: same script, same bytes.
2. `tools/blender/walker_preview.py` skins the dumped mesh with the texture exactly like the shader
   and draws contact sheets / GIFs (numpy + pillow, no Blender, no GPU).
3. `game/dev/dump_walker_mesh.gd` (`DPWorld.debug_walker_mesh(lod)`) dumps the runtime mesh to
   `tools/blender/walker_mesh_lod*.json` (Blender preview / .blend skin only; rerun after mesh changes).
4. `game/dev/walker_showcase.gd` films walkers in Forward+ (clip texture or procedural, frame sequences).

Re-bake: `pip install bpy` (Python 3.13) in a venv, then `python tools/blender/walker_anim.py`.
Commit the `.bin`, `.json` and `.blend` together.

**Clips** (`walker_anim.json` `clips`: first row, frames, loop timing)

| Clip | Frames | Timing | Content |
|---|---|---|---|
| `walk_a` | 64 | 2 gait cycles, stride 1.15 m | shamble: one leg drags (toe scraping, knee out), one arm half raised, the other limp, head lolling, stumble in cycle 2 |
| `walk_b` | 64 | 2 gait cycles, stride 1.15 m | reacher: both arms up at uneven heights, low knees, head craned up, cross-over misstep in cycle 2 |
| `jog` | 44 | 2 gait cycles, stride 1.9 m | lurching run with flight phase, arms flailing out of step, stagger in cycle 2 |
| `attack` | 48 | 1.6 s | claw left, claw right (up the wall), grab, head-first bite, recoil |
| `idle` | 48 | 3.2 s | sway from foot to foot, head lolls, one twitch |

**Texture layout**: RGBA32F, width 32 (2 texels per bone, bone order as `bones` in the JSON),
one row per frame, clips stacked (268 rows, 137 KB). Texel `2b` = bone `b`'s rotation quaternion
(x, y, z, w; w >= 0), texel `2b+1` = translation (x, y, z, 0), Godot space, as a delta from the rest
pose: `posed = rotate(q, rest) + t`. Loaded by `people::walker_anim()` (FileAccess, no import step;
`export_presets.cfg` includes `assets/anim/*.bin, *.json`). Missing or malformed files: a warning
and the old procedural motion (`walker_shader_code(far, nullptr)`).

**Skinning rule** (shader `WALKER_MAIN_VAT` = `walker_anim.py` `vertex_bones`): trunk by rest height
pelvis→spine (0.95–1.15 m) → chest (1.15–1.38 m); neck / head / hair chest→head by `UV.y / 0.7`;
legs thigh→shin by `UV.y`, shoes on the foot; arms upper→forearm by `UV.y`, hands on the hand, the
top of the upper arm blended with the chest (`0.35 .. 1` over `UV2.y` 0..0.28).

**Per instance** (`INSTANCE_CUSTOM`, set in `DPWorld::update_zombies`): x = gait phase, 2π per gait
cycle, advanced by distance / stride (stride blended walk→jog, so planted feet do not skate; wraps
at 4 cycles); y = attack blend 0..1 (smoothed over ~0.3 s); z = look seed; w = jog 0..1, or −idle
0..1 when a walker stands still. From the seed: walk variant (38 % reachers), mirrored clips (50 %),
attack / idle pace and offset, a resting head tilt / turn, extra hunch and lopsided roll, scale.
Survivors and bodies on the ground: "Survivor and body animation (VAT)" (soldiers: next section). The far LOD samples the
nearest frame only.

**Cost**: per vertex 2 bones × 2 frames × 2 texels per active clip (8 fetches walking, 16 while
blending walk / jog or into an attack), far LOD half; the texture is tiny and stays in cache. CPU:
three smoothed floats per walker. GPU check on the RTX 3060 still to do (budget: ≤ 0.5 ms at night
with 5000 walkers).

## Soldier animation (VAT) (graphics phase 7 item 2, DesignPiet, `dp_people.cpp`, `tools/blender/`)

Riflemen and snipers move with hand-keyed Blender clips, baked the same way as the walkers into a
bone animation texture. The old procedural pose shader had one rigid arms + rifle piece and sine legs.
Its CPU twin (`soldier_aim_pose`) stays as the fallback.

**Rig** (`tools/blender/soldier_anim.py`): 18 deforming bones: pelvis, spine, chest, neck, head,
thigh / shin / foot ×2, upper arm / forearm / hand ×2 and **rifle** (a prop bone). Legs are IK.
The arms are IK chains onto hand targets that are children of the rifle bone, so both hands stay on
the rifle whatever it does (the sniper's bolt cycle keys the right-hand target off the grip and
back). There are two rigs with the same keys: `rifle` and `sniper` (the long rifle puts the hands and
elbows further forward). Each rig's clips are baked against its own rest pose. Mesh parts: 0 body,
1/2 legs, 3/4 arms (UV.y = elbow weight, UV2.y = aim weight), 5 rifle.

**Clips** (`soldier_anim.json` `rigs.<rig>.<clip>`: first row, frames, loop, timing)

| Clip | Rig | Frames | Timing | Content |
|---|---|---|---|---|
| `patrol` | both | 36 (+1) | stride 1.05 m / cycle | measured heel-toe walk, rifle at the low ready, head checking over the wall |
| `move` | both | 30 (+1) | stride 1.35 m / cycle | brisk tactical glide (knees bent), rifle tighter, eyes up |
| `idle` | both | 96 (+1) | 8 s | weight shifts, scans the treeline left / right, a glance down the wall |
| `aim` | both | 60 (+1) | 4 s | stock in the shoulder, cheek weld, breathing, a few mm of sway |
| `fire` | rifle | 15 | 0.5 s | recoil back into the shoulder, muzzle rise, settle |
| `fire` | sniper | 54 | 1.8 s | heavier kick, then works the bolt without leaving the scope |
| `kneel_aim`, `kneel_fire` | sniper | 60 (+1), 54 | 4 s, 1.8 s | right knee down: a sniper on the ground (no parapet) |

There is no faster movement state in the sim than 1.6 m/s, so there is no sprint clip (a run at
that speed would skate). Reload is left out: the sim has no reload, and a visual one could put the
rifle off target when the next shot comes.

**Texture**: RGBA32F, width 38 (2 texels per bone + one meta pair: texel 36 = aim layering weight),
one row per frame, rifle rig then sniper rig, 636 rows (387 KB). Looping clips carry one extra row
(= frame 0), so the shader always blends a row with the next. Texels are as for the walkers:
quaternion + translation delta from the rest pose, Godot space. `export_presets.cfg` already ships
`assets/anim/*.bin, *.json`.

**Per instance** (clip path): `INSTANCE_CUSTOM` = (row a, row b, 2 × seed code (0..1023) + kb,
aim pitch); instance colour alpha = lean. The CPU (`DPWorld::update_soldiers`, per soldier
`SoldierClipState`) picks the clip: gait clips by distance (core `anim` / 2.6 per metre ÷ stride),
idle / aim on the clock, fire from the matched shot's time. It cross-fades from the previous clip
(frozen at its last row; 0.04 s into a shot, 0.2 s raising, 0.4 s lowering, 0.45 s kneeling).
Row b is the clip fading out with weight kb. A fired shot holds the aim for the whole fire clip, so
the recoil / bolt plays out on the shot's line even after a kill.

**Muzzle contract** (gameplay reads where the barrel points): the aim clips put the rifle bone at
exactly `AIM_LIFT` (the fire clips start there, the breathing sway is a few mm). On top of the clip,
the shader pitches the arms + rifle by `pitch × aim weight` about the rifle's shoulder pivot
(`SHOULDER_PIVOT` carried by the rifle bone), the head follows 0.9 of it, and then the lean about
`HIP_PIVOT`. `people::soldier_rifle_pose` is the CPU mirror. It reads the rifle bone and meta texel
from the loader's CPU copy of exactly the rows the instance gets, blended the same way, and
`SoldierRifle::point / dir` applies the same pitch and lean. `solve_soldier_aim` turns the body and
pitches the rifle until that drawn bore line passes through the target (4 iterations, O(1)).
Tracers (`snap_new_tracers`) and muzzle flashes start at that point along that direction, so they
leave the drawn barrel in every frame, including mid-recoil and mid-fade. `RIFLE_MUZZLE`,
`SNIPER_MUZZLE`, `AIM_LIFT`, `SHOULDER_PIVOT` and `HIP_PIVOT` are unchanged (also
`soldier_muzzle_height`).

**Firing spot on a wall: crenels** (`src/core/crenels.h`, `update_soldiers`). Every wall cell draws a
raised block at its centre (the node: tier 7 pilaster ±0.47 m, tier 4 corner log, tier 6 scaffold
standard), so along a walkway merlons repeat every cell (every 2√2 m on a 45° wall) with a gap at
the cell edges. A soldier who aims from a walkway is drawn in a gap, never inside a merlon:
`dp::crenel_spot` keeps him in the gap he is in (off a merlon: the nearest gap, the target's side on a
tie, the slot's side on an exact tie), at least `merlon + clear` from a node. If the shot's line seen
from above would cross a merlon's footprint, he moves along the gap until it clears, or one gap on
towards the target when no spot in his gap does (only shots nearly along the wall). Walkway ends
(wall end, gate, a deck at another height) bound the spot. At a corner (or T-join) he fires from one
arm, the one whose parapet faces the target (kept unless the other faces it clearly better), never
behind the corner node. The step up to the parapet for a steep shot (`SOLDIER_PARAPET_INSET`) is part
of the same spot. The drawn offset eases there and back at 1.6 m/s (`SoldierWho::off_x / off_z`), so
the soldier does not jump when the aim starts or ends. On a walkway the feet follow the deck along the
wall (linear from the node to the cell edge, as the half-links are sheared on slopes). Patrol walking
still passes behind merlons. Render only: the sim keeps the soldier's own position for range, line
of sight, hits and the tracer match (`soldier_muzzles_` carries the sim position); the aim solve,
muzzle flash and tracer start use the drawn spot, so tracers still leave the drawn barrel. Cost: one
`crenel_spot` (~50 ns) and a few cell lookups per aiming soldier, no allocations. Unit tests:
`tests/core/test_crenels.cpp`; before / after shots: `game/dev/wall_soldier_shots.gd`.

**Loader** (`people::soldier_anim`): every JSON number is read as a double and range-checked (whole
rows / frames inside the texture, finite timing, size before any int cast, the bone order equals the
shader's, loop flags as expected), the .bin size is checked, and every texel must be finite. Any
failure gives a warning, leaves `ok = false` and uses the procedural shader + `soldier_aim_pose`
(checked: .bin removed, huge / string / out-of-range values).

**Cost**: per vertex 2 bones × (1 or 2 clips) × 2 rows × 2 texels, plus the rifle pose and meta for
the arms. At most 64 + 16 soldiers of ~1.1 k vertices: negligible next to the walkers. CPU: one small
struct per soldier (map insert only when a soldier first appears), no per-frame allocations added.

Re-bake: `python tools/blender/soldier_anim.py` (bpy venv). It prints the IK misses and the eye-to-optic
miss per aim clip. Rerun `game/dev/dump_soldier_mesh.gd` after mesh changes. Previews:
`tools/blender/soldier_preview.py` (no Blender) and `game/dev/soldier_showcase.gd` (Forward+, clips or
`proc`, tracers from `DPWorld.debug_soldier_pose`).

## Survivor and body animation (VAT) (graphics phase 7 item 4, DesignPiet, `dp_people.cpp`, `tools/blender/`)

Survivors and the bodies of killed walkers use the walker's 16-bone rig and mesh with their own
hand-keyed clips, baked by the same pipeline into two more bone animation textures. One script,
`tools/blender/survivor_anim.py`, imports the rig, keying helpers and Godot-space conversion from
`walker_anim.py` and writes `game/assets/anim/survivor_anim.bin/.json`, `body_anim.bin/.json` and
`tools/blender/survivor.blend`. Previews without Blender: `tools/blender/survivor_preview.py`.
Forward+ showcase: `game/dev/survivor_showcase.gd` (clips or `proc`, day / night). Real-game shots:
`game/dev/survivor_game_shots.gd`.

**Survivor clips** (loop = one extra row, as the soldiers')

| Clip | Frames | Timing | Shown when |
|---|---|---|---|
| `walk` | 32 (+1) | stride 1.3 m / loop | moving by day |
| `hurry` | 40 (+1) | 2 × 1.15 m / loop | moving at night (same 1.4 m/s: short quick steps, leaning in, a glance back) |
| `idle` | 72 (+1) | 6 s | standing (loitering, at a job with nothing to show: research, farmhouse, electric pump, mortar...) |
| `tend` | 60 (+1) | 4 s | standing at their field (bent over the rows, straightens once) |
| `pump` | 18 (+1) | 1.2 s | at their hand pump (faces the pump) |
| `hammer` | 24 (+1) | 1.6 s | repair crew standing 1.3 m south of a cell with a structure (faces north, at it) |

No run clip: the sim moves survivors at a fixed 1.4 m/s, a run at that speed would skate. The MG
gunners at their guns keep the procedural survivor shader (arms reach the spade grips by IK) in the
old batch `survivors_mm_`; everyone else is drawn in `survivors_vat_mm_` (one more draw call in total).
Render only, no sim change: the state comes from existing data (walk phase changing, `at_job`, job
kind, `cat == Repair`, `clock.is_night()`).

Per instance: `INSTANCE_CUSTOM` = (row a, row b, kb, seed), rows picked on the CPU
(`DPWorld::update_survivors`, one `SurvivorClipState` per survivor id, pruned like the soldiers'):
gait clips by distance (`anim / 2.6 / (stride × 0.95)`, drawn at 0.95 scale), the rest on a game-time
clock with a per-survivor pace and offset; 0.3 s cross-fade between clips (0.45 s walk ↔ hurry).
Half the survivors play mirrored; outfit, build, hair and the night / thermal look are the procedural
survivor's (`living = 1`).

**Body clips** (one-shots, forward kinematics: the leg IK is keyed off)

| Clip | Frames | Length | Content |
|---|---|---|---|
| `fall_fwd` | 34 | 1.1 s | pitches forward stiffly, hands too late, face down, arms up by the head |
| `fall_sprawl` | 38 | 1.25 s | stumbles forward-left, twists, one arm under the body, knee drawn up |
| `fall_back` | 34 | 1.1 s | head snaps back, falls on the back, arms splayed |
| `fall_sit` | 42 | 1.5 s | knees give, sits down hard, tips over backwards, knees up |
| `fall_knees` | 44 | 1.6 s | drops onto the knees, topples forward onto the side |

Frame 0 is a shambling walker, so the swap from walker to body is not seen. After sampling, the bake
skins the real mesh per frame: any pose dipping into the ground is lifted, and over the last third
the lowest point settles exactly on y = 0, so the last row is a lying pose resting on the ground.
The body then holds that row until it sinks: the existing sink (0.55 m along the terrain normal over
the last 5 s of its 30-60 s) and darkening are unchanged and start from that pose.

Per instance: the body's transform stands it upright where the walker died, facing its heading
(±0.15 rad), tilted to the terrain; `INSTANCE_CUSTOM` = (fall time 0..1 = `Body::t / length`, sink,
the walker's seed, clip code (clip + 0.5) / 8). Clip share: 24 % fwd, 24 % sprawl, 14 % knees,
20 % back, 18 % sit, per body hash; mirrored by the seed like the walker (10 end poses), plus a small
per-body head turn as it lands. The seed is the walker's, so clothes, size and mirroring carry over.
The CPU work per body is what `update_bodies` already did (cached transform, one float more).

**Texture / loader**: RGBA32F, width 32, survivor 252 rows (126 KB), body 192 rows (96 KB).
`people::survivor_anim()` / `body_anim()` (`HumanClips`, shared loader): format string, width,
height, bone order, every clip's row / frames (whole, inside the texture), loop flag, timing
(finite, in range) read as doubles before any cast; .bin size; every texel finite and |v| ≤ 100,
every quaternion unit length. Any failure: a warning, `ok = false`, and the procedural survivor
shader / the static lying pose (`body_shader_code(nullptr)`; checked: .bin removed, huge height,
string row, infinite seconds, rows past the end). The skinning rule is one GLSL function now
(`bone_pair16`, `G_SKIN16`), shared by the walker, survivor and body clip shaders.

**Cost**: per vertex 2 bones × 2 rows × 2 texels (survivors blending two clips: × 2). Bodies: up to
600 × ~800 vertices × 8 fetches from a 96 KB texture, a fraction of the walkers' budget. No per-frame
allocations (the survivor state map inserts only when a survivor first appears). GPU check on the
RTX 3060 still to do.

Re-bake: `python tools/blender/survivor_anim.py` (bpy venv); it prints the IK miss per living clip and
the ground settle / worst dip per fall. Commit the `.bin`, `.json` and `.blend` together.

## Balance pass 2: steady survivor flow (playtest 2026-12-15)

Playtest: arrivals were one dice roll at dawn and the start crew of 6 already filled the post's
4 beds + 2 outside, so nobody could join until tents were built and research stalled once the MG
towers took every hand. Now:

- **Arrivals through the day**: at each dawn (and at the start, for the rest of day 1) the day's
  arrivals are scheduled at random times between 07:00 and 19:00 (`schedule_arrivals`, own RNG
  stream `arrival_rng_`). Count = `SURVIVORS_PER_DAY` (3) + `SURVIVORS_PER_RATING` (0.25) × command
  rating + `SURVIVORS_PER_RADIO` (2) × powered radio masts, max 12; −1 per death in the last 3 days;
  halved when food would not last a day. Whole part certain, fraction a chance. Day 1 gets the share
  of the day that is left.
- **No bed, no entry**: an arrival with no free bed (`free_beds()`, so beds held for ordered soldiers
  count as taken; nobody is let in to sleep outside) is turned away:
  event `SurvivorTurnedAway` -> signal `survivor_turned_away()`, counted in `turned_away_today()`.
- **Radio mast** (`radio_mast`, 1×1, 80 materials, 120 HP, 1 kW, max `RADIO_MAX` = 2): while powered
  +2 arrivals a day and noise source `radio_mast` (+6).
- Housing: command post 4 -> 8 beds, HQ bunker 8 -> 12.
- `get_state()`: `survivors_per_day`, `survivors_base_per_day`, `survivors_rating_per_day`,
  `survivors_radio_per_day`, `arrivals_left_today`, `survivors_expected_today`, `turned_away_today`, `radio_masts`.
  `get_cell_info` on a mast: `on_air`.
- Tests that count survivors exactly call `Game::set_survivor_arrivals(false)`.

## Balance pass 3: bigger map (playtest 2026-12-15)

Playtest: the 512 m map was too tight for artillery ranges and roaming hordes. Now:

- **Map 384 × 384 cells (768 m a side)**, `MAP_W`/`MAP_H` in `types.h` (was 256). Everything that
  sizes from the map (flow field, visibility grid at half resolution = 192 × 192, roads grid, render
  chunks) follows; UI and tests read `get_map_size()` instead of hard-coding 256.
- **Second river** on maps of 320+ cells: same axis as the first, on the other side of the centre,
  so the start area sits between two water lines with bridges as chokepoints. `water_dist` takes
  the nearer river.
- **Villages scale with the area** (4 per 256² → 9 on 384²) and are never placed within 28 cells
  of the centre, so the command post always has room for a first wall ring.
- Horde balance checked on 8 seeds, 256 vs 384: first kill and wall damage times match (night hordes
  spawn on a ring around the command post, not at the map edge).
- Cost: full flow-field rebuild 3.3 → ~6 ms (only when wall HP bands change); mean sim step with 5000
  walkers unchanged (~1.1 ms).
- Vehicle fixes found by the new layout (`game_vehicles.cpp`): a hull wedged against another now
  takes a free step along its route instead of re-planning forever; `pose_clear` only allows the
  rounding margin for hulls that already overlap; "spot taken, close enough" only counts a vehicle
  that is really parked, not one waiting for the gate lane.

## Balance pass 4: steady ammo (playtest 2026-12-16)

Playtest: "you almost always fail on night 5, the ammo is gone". The only income was the fixed 600-round
10:00 drop, while the horde grows 35 % a night and walkers left at dawn keep drawing fire by day
(core sim, 4 MG towers: dry by night 7-8; bigger bases sooner). Now, mirroring materials (pass 1):

- **Ammo along the supply line**: `AMMO_LINE_PER_MIN` (40) + `AMMO_PER_RATING_PER_MIN` (8) × command
  rating, day and night (`ammo_income`, whole rounds, lost at a full store). Off with
  `set_supply_line(false)`; the unlimited test option does not cover ammo, so the flow keeps running.
- **Supply depots** also add `AMMO_DEPOT_PER_MIN` (15) each (max 3).
- **10:00 drop grows by day**: `supply_ammo_today()` = 600 + 150 × (day − 1), max 2400.
- **Ammo cap** 4000 → 6000 (`BASE_AMMO_CAP`), warehouses +3000 as before.
- `get_state()`: `ammo_per_min`, `ammo_line_per_min`, `ammo_depots_per_min`, `supply_ammo_today`;
  depot cell info `ammo_per_min`. HUD: "+X/min" next to ammo, tooltip `TIP_AMMO_INCOME`; the rating-up
  alert names both rates.
- Same sim after the change: the stock stays at 4,000+ through night 10 on 3 seeds (lowest 2,530 on a
  noise-74 night).
- Tests that count ammo exactly call `set_supply_line(false)`.

## Air support: decoy drop and bomb run (scout heli payloads)

Research `heli_payload` (intel, after `drones`, 45 RP / 4 h; `Research::HeliPayload`, appended to the
enum so saved ids stay put) unlocks two High Command orders flown by the scout helicopter. Core:
`src/core/game_air.cpp`; numbers in `game.h` (`AIR_*`, `SCOUT_*`, `DECOY_*`, `LURE_SCAN_S`, `BOMB_*`).

- **Flight**: one at a time (`ScoutFlight : SupplyFlight`). Straight in from the nearest map edge
  (`air_entry`) at `SCOUT_SPEED` 45 m/s and `SUPPLY_CRUISE_ALT`, `SCOUT_OVER_S` 2 s over the target, the
  same way back. When it has gone: `AIR_COOLDOWN_S` 60 s cooldown. The scout is neither an attractor nor
  base noise (as an attractor it would release roaming groups under its flight path).
- **`lure_drop`, 30 CP**: refused within `DECOY_MIN_BASE_M` 80 m of the base (`ERR_DECOY_TOO_CLOSE`: a decoy at the wall would park the dead there unharmed). Drops a decoy (`Lure`, `DECOY_S` 180 s). Every `LURE_SCAN_S` 2 s the walkers
  within `DECOY_PULL_M` 160 m that no other lure holds join one roam group for that lure (`RoamGroup::lure_id`,
  in a free roam slot). The group jogs (`ZOMBIE_JOG`) to the decoy and mills about within `DECOY_SPREAD_M`
  12 m. When the decoy runs out by day, `end_lure` gives the group a fresh roam lap (`roam_route`, waypoints
  > 50 m from the base; from then on it is an ordinary roaming group); at night its walkers become ordinary
  flow-field walkers again (`roam = 0`, slot freed) and join the siege. The decoy point is pushed as an attractor
  (noise at its own spot, jog speed nearby) but **not** as base noise. The roam release rule uses
  `loud_near()`, which skips lure attractors, so the decoy pulls walkers instead of turning them into
  base attackers. Dusk detection skips lure groups. A decoy with members is a contact (`source: "decoy"`).
- **`bomb_run`, 50 CP**: refused within `BOMB_MIN_BASE_M` 60 m of the base (`cp_center`). Two blasts
  `BOMB_SPACING_M` 6 m apart along the flight line, `BOMB_GAP_S` 1 s apart. Each one: kill radius
  `BOMB_KILL_R` 10 m, damage out to `BOMB_HURT_R` 18 m (`BOMB_HURT_DMG` 90, linear falloff), structures
  within `BOMB_STRUCT_R` 8 m take `BOMB_STRUCT_DMG` 150. Soldiers and survivors are hit too (`DEATH_BOMB`).
  Kills count towards the rating. Shared code with mines: `blast_damage(...)` (detonate calls it with the
  mine values). Render: a `MineBlast` with `bomb = true` (dust and light; left out of the 5 s mine
  attractor) plus a `BombBlast` event for the FX explosion. Afterwards a bomb lure (`BOMB_LURE_S` 60 s,
  `BOMB_PULL_M` 40 m) holds the survivors of the blast at the spot. Refused with `ERR_BOMB_HITS_OWN` when
  anything of ours is in the blast (`bomb_hits_own`): for each of the two bomb points (`bomb_point`, the
  same points the drop uses: along the approach from `air_entry`, clamped to the map) an alive own
  structure with a footprint cell centre within `BOMB_STRUCT_R` + half a cell diagonal (8 + 1.41 m; the
  blast hits cell centres within 8 m, the margin covers the cell itself), or a soldier on the ground (not
  on a wall, in reserve or aboard), a survivor outside or a vehicle out of its bay within `BOMB_HURT_R`
  18 m. A wall built after the order is still hit (the blast spares nothing).
- **The siege stays on** (`LURE_SIEGE_M` 60 m): a walker that is attacking a structure (`horde.attacking`)
  or stands within 60 m of `cp_center`, or is nearer the base than the lure (its way there would run
  through the base and leave it waiting at the far wall), never joins a lure group, decoy or bomb site
  alike. A lure that goes quiet at night hands the members within `ROAM_JOIN_RADIUS` back to the flow
  field (like dusk detection); members farther out keep roaming, so a decoy never sends a distant horde
  at the base. A decoy can delay the night's attackers but never switch the siege off.
- **Roam slots**: `ROAM_SLOTS` 16 (ordinary roaming hordes and lure groups share them; `Horde::roam` is
  slot + 1 in a `uint8_t`). A lure never evicts a roaming group (`take_roam_slot` only takes a free slot:
  releasing a horde would send it marching on the base); with every slot in use a lure pulls nobody. The
  day's roaming horde waits for a free slot that day instead of being skipped (`spawn_roaming` returns
  false without using RNG).
- **Attractor checks**: the coverage grid (`build_attractor_grid`) covers the non-lure attractors only;
  `loud_near` (the roam release rule) reads just the grid / that list, `attractor_near` (jog speed) adds
  the few lure points one by one. Same answers as before, no linear scan per roaming walker.

### API (DPWorld)

- `can_air_support(kind, x, y) -> {ok, reason, cost, eta}` and `air_support(kind, x, y)` (same dict).
  Kinds `lure_drop` / `bomb_run`. Check order: `ERR_GAME_OVER`, `ERR_UNKNOWN_ORDER`, `ERR_NOT_RESEARCHED`
  (+ `requires: "heli_payload"`), `ERR_OFF_MAP` (outside the map or not finite), `ERR_TOO_CLOSE_TO_BASE`
  (bomb, < 60 m), `ERR_DECOY_TOO_CLOSE` (decoy, < 80 m), `ERR_BOMB_HITS_OWN` (bomb, own structures /
  people / vehicles in the blast), `ERR_FLIGHT_BUSY` (flying or cooldown), `ERR_NO_CP`. `eta` (s to the drop) is filled whenever the
  point is on the map. `can_air_support(kind, -1, -1)` with `ERR_NOT_RESEARCHED` is the UI's lock probe.
- `get_base_center() -> Vector2`: centre of the post / bunker footprint in metres (`Game::base_center`,
  i.e. `cp_center`); the click tool draws its no-go rings round it (correct after the 4x4 bunker upgrade).
- `get_state()`: `scout_flight {phase: idle|inbound|over_target|outbound, kind, x, y, alt, yaw, target,
  eta_s, pos}`, `decoys [{x, y, t_left, members, pos}]`, `air_support_cooldown`.
- Signals: `air_support_inbound(kind, eta_s)`, `decoy_dropped(x, y)`, `bomb_dropped(kills, x, y)`
  (x, y added to the planned signatures so the alerts can offer "Show").

### Render and UI

- `dp_world_render.cpp`: `scout_vis_` through the shared `make_heli`/`update_heli` (no rotor wash slot);
  decoy: a mast MultiMesh (drum, tripod, mast, horn) plus an orange unshaded lamp that flashes per decoy.
- Command panel: section "Air support" with two buttons, a status line (ready / inbound / returning /
  cooldown), the reason when locked (research link) and a decoy line. Click tool in `build_controller.gd`
  (`air_lure`, `air_bomb` in `POINT_TOOLS`): dashed line from the map edge, 160 m pull ring for the decoy;
  for bombs the 60 m no-go ring round the base (red when too close), two kill rings and a faint damage
  ring; red tint plus the reason in the tooltip when refused (e.g. `ERR_BOMB_HITS_OWN`); tooltip with ETA
  and cost; right click / Esc cancels. HUD alerts for inbound, decoy and bomb run.
- i18n keys: `CMD_AIR_*`, `TOOL_AIR_*`, `HINT_AIR_*`, `TIP_AIR`, `TOAST_AIR_ORDERED`, `ERR_AIR_REFUSED`,
  `ERR_FLIGHT_BUSY`, `ERR_TOO_CLOSE_TO_BASE`, `ERR_DECOY_TOO_CLOSE`, `ERR_BOMB_HITS_OWN`, `DEATH_BOMB`, `ALERT_AIR_*`, `ALERT_DECOY_*`,
  `ALERT_BOMB_*`, `CONTACT_SRC_DECOY`, `RESEARCH_HELI_PAYLOAD[_DESC]` (EN + NL).

### Known limits

- Bombs do not hurt vehicles (same as mines).
- The decoy contact uses the drone glyph in the sensor overlay.

## Forest clearing

The player marks forest for felling; the repair crew cuts it to grass by day. Core:
`src/core/game_clearing.cpp`; numbers in `game.h` ("forest clearing" block). Forest was already
buildable (a structure clears its own trees), so clearing is about open ground: vehicles drive at full
speed instead of `FOREST_SPEED`, the zombie flow cost drops from 1.5 to 1, and the view opens up.

- **Order**: a rectangle of at most `CLEAR_RECT_MAX` (= `MINE_RECT_MAX`, 12) cells a side, with the same
  rectangle rules as the minefield tool (`mine_rect`: clipped to the map, `ERR_OFF_MAP` when nothing is left).
  Only `Terrain::Forest` cells that are not marked yet and hold no mine count; anything else in the rectangle
  is skipped for free. `CLEAR_COST` 2 materials per counted cell, paid when ordering. The queue holds at
  most `CLEAR_QUEUE_MAX` 2048 cells (`ERR_CLEAR_QUEUE_FULL`).
- **Work**: survivors on the repair crew (`JobCat::Repair`, up to `REPAIR_CREW_SLOTS` 4). Repairs come
  first, then upgrades, then clearing with whoever is left (`pick_clear_targets` at the 0.5 s repair scan,
  topped up at once when a cell is done). With auto repair off the crew is still staffed while the clearing
  queue has work (`crew_for_upgrades_`). One crew member fells one cell in `CLEAR_S_PER_CELL` 4 game
  seconds (sim dt). Day only: at night the crew stops and the queue waits. Cells with a walker within
  `REPAIR_SAFE_RADIUS` are skipped for now (same rule as repairs).
- **Done cell**: `Terrain::Grass`, its trees removed (`Terrain::clear_trees`, binary search on the sorted
  tree list), `CLEAR_WOOD` 1 material back (capped by storage). The terrain flips at once; the caches are
  batched: every `CLEAR_FLUSH_S` 1 s (or when the queue empties) one flush bumps `trees_version` (vehicle
  grid) and sets `flow_hp_dirty_` (flow field, rebuilt after its own delay). A whole 12x12 block is a
  handful of flushes, not 144.
- **Refunds**: `cancel_clearing` returns `CLEAR_COST` for every marked cell still waiting in the rectangle
  (a cell being felled is cancelled too). A marked cell that stops being forest before the crew gets there
  (built over, paved) leaves the queue with a refund.
- **Noise**: source `"clearing"`, `NOISE_CLEARING` 4 per crew member working, by day only.
- `new_game` resets everything (`reset_clearing`).

### API (DPWorld)

- `can_mark_clearing(a, b) -> {ok, reason, count, cost, eta}`. Check order: `ERR_GAME_OVER`,
  `ERR_CLEAR_TOO_LARGE`, `ERR_OFF_MAP`, `ERR_NO_FOREST`, `ERR_CLEAR_QUEUE_FULL`, `ERR_NO_MATERIALS`.
  `eta` in game seconds (best case: whole rounds of `crew` cells for the queue ahead plus these cells,
  ignoring repairs and nights), -1 while nobody is on the crew.
- `mark_clearing(a, b) -> int` cells marked (0 = refused); `cancel_clearing(a, b) -> int` cells unmarked.
- `get_clearing() -> PackedInt32Array` (`cell * 4 + 1` queued, `+ 2` being felled) and
  `get_clearing_version()` (changes when the queue changes; the UI caches on it).
- `get_state()`: `clearing_queued`, `clearing_rate` (cells per in-game hour right now), `clearing_working`.
- `get_cell_info()`: `clearing` (marked), `clearing_progress` (0..1, while marked), `cleared`.
- Signal `clearing_done(cells, materials)` when the queue runs empty (`GameEvent::ClearingDone`).
- `debug_render_stats()`: `forest_usec`, `forest_updates`, `forest_cells`, `forest_chunks`, `trees_usec`.

### Render and UI

- `dp_look.cpp`: `forest_cleared(g, cells, n)` marks the touched 32x32 chunks dirty, recomputes the splat
  forest channel in the rectangle plus 1 cell (same [1 2 1] blur), uploads it, and rebuilds grass and tree
  MultiMeshes of those chunks only (`rebuild_tree_chunks` with a dirty mask). `sync_trees` in
  `dp_world_render.cpp` takes this path when every `trees_version` bump since the last frame was a clearing
  flush; any other change still does the full `rebuild_trees`. Measured: 132 cells / 2 chunks 1.6 ms
  headless (full tree rebuild 16 ms); llvmpipe at 1080p 2.3-3.1 ms per batch (full rebuild 38 ms).
- Marks: an orange-taped stake per queued cell (rebuilt on `clearing_version`), stumps at the old tree
  spots of cleared grass cells without a structure or road.
- Build menu, Base tab, 7th tile "Clear forest" (key 7, `TILE_SLOTS` 7). Left drag marks, right drag
  cancels, R switches between Mark and Cancel mode (seg buttons in the tool row). Preview: green/red
  rectangle with count, cost and ETA in the tooltip. HUD: "Felling forest: N" in the build head, noise
  source "Chainsaws", alert on `clearing_done`, base panel shows how many workers are felling.
- i18n keys: `TOOL_CLEAR_FOREST[_CANCEL]`, `HINT_CLEAR_FOREST[_CANCEL]`, `HUD_CLEAR_LINE_*`, `TIP_CLEAR_*`,
  `TOAST_CLEARING_*`, `ERR_NO_FOREST`, `ERR_CLEAR_QUEUE_FULL`, `ERR_NOTHING_MARKED`, `ERR_CLEAR_TOO_LARGE`,
  `HUD_CLEARING[_TOOLTIP]`, `ALERT_CLEARING_DONE_*`, `NOISE_SRC_CLEARING`, `BASE_WORKERS_FELLING` (EN + NL).

### Known limits

- Repairs and upgrades still run at night; clearing does not (chainsaws in the dark draw the horde).
- `clearing_done` fires once when the queue empties, not per flush.
- The dev stub (`dpworld_stub.gd`) flips cells to grass but leaves its scenery trees standing.

## Trenches

Player request: "trenches as a first line that trap the dead until they pile over each other". The
player marks open ground; the repair crew digs it by day. A dug cell is a trap: the dead walk straight
in, stay stuck until the cell is full of them (alive or dead), then the rest climb over the pile. Core:
`src/core/game_trench.cpp`; numbers in `game.h` ("trenches" block).

- **Order**: a rectangle of at most `TRENCH_RECT_MAX` (= `MINE_RECT_MAX`, 12) cells a side, same rectangle
  rules as the minefield tool (`mine_rect`: clipped to the map, `ERR_OFF_MAP` when nothing is left). A cell
  counts when `trench_site_ok`: grass or sand (no water, forest, map road, house), no structure, no player
  road, no mine (armed or spent), no bridge, not a garage / hangar exit cell (`bay_exit_cell`) and no gate
  or vehicle gate within `TRENCH_GATE_KEEP` 2 cells (Chebyshev; the gate's way in and out). Anything else
  in the rectangle is skipped for free. `TRENCH_COST` 3 materials per counted cell, paid when ordering.
  Queue cap `TRENCH_QUEUE_MAX` 2048 (`ERR_TRENCH_QUEUE_FULL`).
- **Vehicle routes stay open**: last of all, `can_mark_trench` runs `trench_keeps_routes`: a flood fill on
  the cached vehicle cost grids (narrow, and wide when there are gates) from the convoy entry cell, with the
  marked cells and the new ones closed. Every target it reaches now (marked cells closed) — the command-post
  parking cell and the apron cell of every garage / hangar bay — must still be reached, else
  `ERR_TRENCH_CUTS_ROUTE` (nothing marked or paid). Targets already cut off by something else do not block a
  mark. Only on a mark check (two BFS per grid over the cell grid).
- **Gate lane both ways**: a gate or vehicle gate whose footprint is within `TRENCH_GATE_KEEP` cells of a
  marked or dug trench cell is **refused** (`ERR_TRENCH_AT_GATE`, `trench_near_gate_site` in `can_place`);
  cancel / fill the trench in first.
- **Nothing goes on a trench**: `cell_buildable` is false on marked and dug cells, so walls, multi-cell
  buildings, mines and the bunker upgrade refuse them; single-cell kinds, the vehicle gate and roads/paths
  check `trench_at` too (`ERR_NOT_BUILDABLE`). Cancel / fill in first.
- **Work**: the repair crew (`JobCat::Repair`, `REPAIR_CREW_SLOTS` 4), its own queue after the others:
  repairs, then upgrades, then forest clearing, then trenches with whoever is left (`pick_trench_targets`
  at the 0.5 s repair scan; a finished cell tops up at once). With auto repair off the crew is staffed while
  the trench queue has work (`crew_for_upgrades_`). One crew member digs one cell in `TRENCH_S_PER_CELL`
  6 game seconds. Day only. A cell with a walker within `REPAIR_SAFE_RADIUS` or a vehicle on it is skipped
  for now (round-robin pick like clearing). A vehicle that drives onto a cell after the pick holds it just
  short of done (`trench_vehicle_on` before `finish_trench`); the crew member moves on and the cell finishes
  once it is clear. **A lone trapped walker keeps its cell occupied**: it is a walker within
  `REPAIR_SAFE_RADIUS` 15 m, so the crew does not dig, repair or clear near it until it is shot. Noise source `"trenching"`, `NOISE_TRENCH` 2 per digger, day only.
- **Refunds / fill in**: `cancel_trench` returns `TRENCH_COST` for every marked cell still waiting in the
  rectangle (a cell being dug too, its work is lost) and **fills dug cells in** (free, no refund; walkers
  trapped there climb out). The return value counts both.
- **The dead**: the flow field does not know about trenches (dead are dumb: no cost, no detour; the field is
  bit-identical with or without them). `update_horde` checks each walker's cell while any cell is dug or a
  walker is still down (`update_horde_trench`):
  - A walker entering a dug cell whose fill is below `TRENCH_FILL` 4 falls in: `Horde::trench[i]` = the cell,
    the fill goes up by one, it stops moving (also not pushed by separation; never attacks). A roaming walker
    that falls in becomes an ordinary one.
  - Fill = walkers that fell in (alive or since killed) + bodies of walkers killed in the cell while crossing
    it (`trench_on_kill` from `drain_kills`; capped at `TRENCH_FILL`). A trapped walker that is shot leaves its
    body in the fill (no change).
  - At `TRENCH_FILL` the cell is **bridged**: the trapped walkers climb out (they stay counted: the pile they
    climb over) and everyone crosses at `TRENCH_BRIDGE_SPEED` 0.5 of their speed while on the cell. A walker
    that climbed out keeps `Horde::trench[i]` = `trench_escaped(cell)` (-2 - cell) while it stays on that cell,
    so it never falls back in (counted twice) when the fill drops by day; leaving the cell resets it to -1.
    Its death on that cell adds no body either.
  - Trapped walkers stay put: drone lures, vehicle light lures and the vehicle hull push skip them. One that is
    held biting a hull (`zombie_hold_`) is still counted in its cell.
  - Live trapped counts are recounted every horde update (`begin_horde_trench`), so a slot that dies and is
    reused never leaves a stale count.
- **Bodies cleared by day** (automatic burial detail, no crew): by day every `TRENCH_CLEAR_S / TRENCH_FILL`
  (60 / 4 = 15 game s) each dug cell loses one unit of fill, never below the walkers still alive in it. A full
  cell is empty after `TRENCH_CLEAR_S` 60 game s of daylight and traps again next night. At night the fill stays.
- **Vehicles**: own vehicles never cross a dug cell (bridged or not): `veh_cell_cost` and the cached vehicle
  grids treat it like an armed mine (impassable). Vehicle routes re-plan through `veh_block_ver()`
  (= `mines_version_` + trench route version, bumped when a cell is dug or filled in). Marked cells are still
  drivable. Soldiers and survivors on foot ignore trenches.
- `new_game` resets everything (`reset_trenches`). No save system yet.

### API (DPWorld)

- `can_mark_trench(a, b) -> {ok, reason, count, cost, eta}`. Check order: `ERR_GAME_OVER`,
  `ERR_TRENCH_TOO_LARGE`, `ERR_OFF_MAP`, `ERR_NO_OPEN_GROUND`, `ERR_TRENCH_QUEUE_FULL`, `ERR_NO_MATERIALS`,
  `ERR_TRENCH_CUTS_ROUTE`.
  `eta` in game seconds (best case: whole rounds of `crew` cells for the trench queue ahead plus these
  cells; repairs, upgrades, clearing and nights ignored), -1 while nobody is on the crew.
- `mark_trench(a, b) -> int` cells marked (0 = refused); `cancel_trench(a, b) -> int` marks cancelled +
  dug cells filled in.
- `get_trenches() -> PackedInt32Array`: `cell * 16 + code`, code 1 marked, 2 being dug, `3 + fill`
  (fill 0..`TRENCH_FILL`) dug. `get_trench_version()` changes with marks, digs, fills and fill-ins (the UI
  caches on it). Core splits it: `trench_layout_version()` (marks, digs, fill-ins) and
  `trench_fill_version()` (fill only); `trench_version()` is their sum.
- `get_state()`: `trench_queued`, `trenches_dug`, `trench_trapped` (live walkers stuck in trenches),
  `trench_working` (crew members digging).
- `get_cell_info()`: `trench` (marked), `trench_progress` (0..1, while marked), `trench_dug`, `trench_ok`
  (not marked or dug and `trench_site_ok`: a mark would take it), and on a dug
  cell `trench_fill`, `trench_capacity`, `trench_trapped`, `trench_bridged`.
- Signal `trench_dug(cells)` when the dig queue runs empty (`GameEvent::TrenchDug`).
- Tests / bench: `Game::debug_dig_trench(a, b)` digs open ground at once, free (not bound to GDScript).

### Render and UI

- `dp_world_render.cpp` (`build_trenches` / `update_trench_visuals`: the three batches are rebuilt on
  `trench_layout_version`; a fill-only change just recolours the pit instances in place (`set_color`), no
  other per-frame work): marked cells get a pale string outline with corner pegs (MultiMesh), dug cells a dark pit
  slab (instance colour from near-black empty to dull red-brown full) plus low spoil banks, both tilted to the
  terrain. Trapped walkers are drawn 0.75 m lower (chest-deep in the pit) in the attack pose.
- `dp_look.cpp`: dug cells count as worn ground (like structures) in the splat map, so grass folds away
  and a ring of bare earth surrounds the trench; refreshed via `structures_changed` when the set of dug
  cells changes (`trench_dug_version`).
- Build menu, Base tab, 8th tile "Trench" (key 8, `TILE_SLOTS` 8, input `build_slot_8`). Left drag marks,
  right drag cancels / fills in, R switches between Trench and Cancel / fill in (seg buttons). Preview like
  clearing: green/red cells (green = the core's `trench_ok`) with count, cost and ETA in the tooltip, cached
  per (mode, rectangle, `get_trench_version`) and refreshed every 0.5 s (marking itself always re-checks); cancel shows refund and how many dug
  cells get filled in. HUD: "Trench to dig: N" / "Trench: N to dig · M trapped" in the build head, noise
  source "Digging", alert on `trench_dug`, base panel repair row shows the trench cells left.
- i18n keys: `TOOL_TRENCH[_CANCEL]`, `HINT_TRENCH[_CANCEL]`, `HUD_TRENCH_LINE_*`, `TIP_TRENCH_*`,
  `TOAST_TRENCH_*`, `ERR_NO_OPEN_GROUND`, `ERR_TRENCH_QUEUE_FULL`, `ERR_TRENCH_TOO_LARGE`,
  `ERR_TRENCH_CUTS_ROUTE`, `ERR_TRENCH_AT_GATE`,
  `HUD_TRENCH[_TRAPPED|_TOOLTIP]`, `ALERT_TRENCH_DUG_*`, `NOISE_SRC_TRENCHING`, `BASE_WORKERS_DIGGING[_ONLY]` (EN + NL).
  Icon `game/ui/icons/trench.svg` (+ `art/`).
- Dev stub (`dpworld_stub.gd`): marks, digs (crew left after felling), cancels / fills in and reports the
  same keys; its dead never fall in (fill stays 0).
- Bench: `core_bench 60 trench` (the 6-MG base with a 126-cell trench ring vs 5,000 walkers, next to the
  plain 5,000 scenario).

### Known limits

- Bodies are cleared automatically by day; the crew does not do it and it costs nothing.
- A lone trapped walker (fill below `TRENCH_FILL`) never gets out by itself: it blocks crew work within 15 m
  until it is shot. The trench tooltip (`HINT_TRENCH`) says so.
- The route check covers trenches only; walls and buildings have their own rules (`ERR_BLOCKS_EXIT`,
  `vehicle_exit_ok`).
- Vehicles cannot cross a trench even when it is bridged with bodies; fill it in to open a way.
- A walker killed and its slot reused by a spawn in the same substep before `drain_kills` counts as a body
  crossing (one extra unit of fill at most).
- Walkers do not path around trenches at all, also not when a cell next to it would be equally short.

## Artillery: mortar pit and howitzer (fire missions)

Playtest 2026-12-20: Reinder misses artillery that fires at short and long range. Design source:
`docs/units/artillery.md`, compressed to the 768 m map. This slice: two
fixed guns, player-called HE fire missions on spotted targets. Not yet: Overwatch (auto-fire),
incendiary / airburst rounds, mobile guns (the MLRS and the illumination flares have their own sections below). Core:
`src/core/game_artillery.cpp`; numbers in `game.h` (`ARTY_*`, `MORTAR_*`, `HOWITZER_*`).

### Buildings (Defence tab, slots 6 and 7)

| kind | footprint | cost | HP | crew (Defence jobs) | research | range | reload (full / 2 / 1 crew) | ammo per round |
|---|---|---|---|---|---|---|---|---|
| `mortar_pit` | 2×2 | 120 | 220 | 2 | `mortar_pit` | 30–300 m | 4 / 4 / 6 s | 2 |
| `howitzer` | 3×3 | 350 | 400 | 3 | `howitzer` | 100–1100 m (whole map) | 10 / 13 / 18 s | 6 |

- Kind enum: `MortarPit`, `Howitzer` appended before `Count`. Ground only (never on a wall), blocks
  movement like other buildings, flow cost follows HP.
- Crew: survivors fill the Defence job slots like an MG tower gunner. No crew = the gun cannot fire.
- The gun turns (yaw) towards its target before every round: mortar 120°/s, howitzer 30°/s; it fires
  when within 3° of the target bearing. The barrel always points where the shell goes.

### Research (defence branch, appended to the enum)

| node | branch | RP | hours | prereq | unlocks |
|---|---|---|---|---|---|
| `mortar_pit` | defence | 30 | 3 | `mg_drill` | `mortar_pit` |
| `howitzer` | defence | 70 | 5 | `mortar_pit` | `howitzer` |

### Fire mission

- Order: kind `mortar` or `howitzer`, target (x, y) in metres, `rounds` per gun (clamped 1..12; the UI
  offers 1 / 3 / 6). Every alive gun of that kind with crew and the target within its min..max range
  joins and replaces any mission it had. Ammo is paid per round when it is fired (not at order).
- **No spotter, no shot**: the target point must be seen (`point_seen`, fog of war) or lie within the
  ring of a current contact (`contact_radius(count)` + 10 m). With fog of war off everything is seen.
- Each round: flight time mortar `3 + d / 100` s, howitzer `5 + d / 250` s (d = gun to target). Impact
  point scatters uniformly in a disc of radius mortar `2 m + 3 % of d`, howitzer `3 m + 2 % of d`.
- Impact (HE): mortar kill 4 m, damage 90 falling off to 0 at 9 m; howitzer kill 8 m, damage 120 to
  0 at 18 m. Kills count towards the rating (`add_kills`). **Own people, vehicles and structures are
  never hit** (GDD: friendly fire only for heavy artillery / MLRS, later).
- Noise: every round fired adds to an artillery noise value (mortar +0.15, howitzer +0.35, max 1, decays
  to 0 in 20 s); noise source `"artillery"` = 30 × that value. Impacts are not attractors.
- A mission ends when its rounds are fired, the gun loses its crew or is destroyed, ammo runs out
  (`OutOfAmmo` as usual), or `cease_fire`. Shells already in the air still land.

### API (DPWorld)

- `can_fire_mission(kind, x, y, rounds) -> {ok, reason, guns, ammo, eta, min_m, max_m}`: `guns` = guns
  that would fire, `ammo` = total ammo for the mission (guns × rounds × per round), `eta` = flight time of
  the first round from the nearest joining gun (s, -1 when none). Check order: `ERR_GAME_OVER`,
  `ERR_UNKNOWN_ORDER`, `ERR_NOT_RESEARCHED` (+ `requires`), `ERR_OFF_MAP`, `ERR_NO_GUNS` (none built),
  `ERR_NO_CREW` (none crewed), `ERR_TOO_CLOSE` (inside every crewed gun's minimum range),
  `ERR_OUT_OF_RANGE` (beyond every crewed gun's maximum range), `ERR_NOT_SPOTTED`, `ERR_NO_AMMO`
  (ammo < one round). `can_fire_mission(kind, -1, -1, 1)` with `ERR_NOT_RESEARCHED` is the lock probe.
- `fire_mission(kind, x, y, rounds) -> Dictionary` (same dict; `ok` true when ordered).
- `cease_fire(kind) -> int` guns stopped (kind `""` = all).
- `get_state()["artillery"]`: `{mortar: {guns, crewed, firing, rounds_left, min_m, max_m}, howitzer: {...},
  pieces: [{kind, x, y, cell, crew, rounds_left, aim_yaw}], shells: [{x, y, h, kind}]}` (pieces: every gun,
  x/y = footprint centre; shells in flight: plan position, height above ground for a high arc).
- UI note: `ERR_OUT_OF_RANGE` already had a drone text, so the UI shows `ERR_ARTY_OUT_OF_RANGE` for it.
- `get_cell_info` on a gun: `aim_yaw`, `rounds_left`, `target` (Vector2, metres; only while firing),
  `min_m`, `max_m`, `reload_s`, plus the usual `jobs_filled` / `jobs`.
- Signals: `artillery_fired(kind, x, y)` (one per round, at the gun: x, y = gun centre),
  `artillery_impact(kind, kills, x, y)` (one per round), `fire_mission_done(kind, kills, x, y)` (all rounds
  of a mission from all guns of that order have landed; kills = total, x/y = the ordered target; not sent
  for a mission that was replaced or ceased before its first round).

### Render (C++)

- Mortar pit: round sandbag ring 3.6 m, ammo crates, a tube on a bipod + baseplate that yaws to
  `aim_yaw` at a steep fixed 60° elevation. Howitzer: earth berm square with an opening at the back,
  split-trail gun on two wheels; the barrel elevates with range (15° near .. 45° far), recoils on each
  round. Both: muzzle flash + light + dust ring through `DPFx` on `artillery_fired`; impact = the bomb
  explosion (mortar size 1.2, howitzer 2.2).

### UI (DesignPiet)

- Build bar Defence slots 6 (`mortar_pit`) and 7 (`howitzer`), locked behind their research.
- Command panel section "Artillery": per kind a row with gun count (crewed / built), a rounds picker
  (1 / 3 / 6), "Fire mission" button (starts the click tool) and "Cease fire". Click tool: min/max
  range rings around each crewed gun of the kind, red when the cursor is refused, tooltip with the
  reason, guns, ammo and ETA; left click orders, right click / Esc cancels.
- Selection panel of a gun: crew, range, reload, current mission (rounds left), "Fire mission" and
  "Cease fire" buttons.
- HUD alerts: mission ordered (toast), mission done with kills ("Show" jumps to the target).
- Research icons: `mortar_pit` and `howitzer`. i18n EN + NL.

## Artillery: illumination flares

Parachute flares from the mortar pit and the howitzer: light up a kill zone, or lure the dead. Design source:
`docs/units/artillery.md` §4. Core: `game_artillery.cpp` (`check_flare`, `fire_flare`, `in_flare`), numbers
`MORTAR_FLARE_*`, `HOWITZER_FLARE_*`, `FLARE*` in `game.h`; `ShellType::Illum`.

| kind | gun | research (defence) | light | burns | pull | ammo |
|---|---|---|---|---|---|---|
| `mortar_illum` | `mortar_pit` | `illumination_rounds` (25 RP, 2 h, after `mortar_pit`) | 40 m | 45 s | 60 m | 3 |
| `howitzer_illum` | `howitzer` | `long_burn_illumination` (45 RP, 4 h, after `howitzer` + `illumination_rounds`) | 80 m | 150 s | 110 m | 8 |

- Same calls as a fire mission (`can_fire_mission`, `fire_mission`, `cease_fire`) with these kinds. One order = one
  flare from one gun (`rounds` is ignored): the nearest crewed gun in range, one without a fire mission first. It fires
  the flare before its next HE round; the mission then goes on. Range, flight time, scatter and noise as HE.
- **No spotter needed** (dark ground is the point), **night only** (`ERR_FLARE_DAY`). At most 4 ordered, in the air
  and burning together (`ERR_FLARES_MAX`); every gun in range already has one waiting: `ERR_FLARE_BUSY`.
- No blast, no `fire_mission_done`. `artillery_impact` (kind `mortar_illum` / `howitzer_illum`, 0 kills) is the burst.
- **Light** (night only, `in_flare`): the pool is seen (fog of war); soldiers hit ×1.5 in it, not on top of a
  searchlight; an MG whose own light is off gets the searchlight multiplier on a target in it.
- **Lure**: walkers within the pull radius join a lure group like a decoy's, with the same siege rule (attackers,
  walkers within 60 m of the base or nearer to it than the flare stay). Only half of them (`FLARE_PULL_SHARE`, always
  the same half) look up, so flares alone cannot pin a horde all night. When it burns out at night, walkers that were
  marching on the base march on, however far out they are; roaming ones roam on.
- `cease_fire("mortar_illum")` takes back flares not fired yet; `cease_fire("mortar")` stops both.
- `get_state()["artillery"]`: `flares: [{kind, x, y, r, t_left}]`, `flares_out`, `flares_max`.
- Render: `DPFx::flare(pos, burn, radius)`, burst 35 / 60 m up, sinks to about 8 m over the burn. The pool in the
  core does not move; drift is render only.
- UI: "Fire flare" in the gun's row (Command panel) and in its selection panel; the click tool draws the light and
  the pull ring.

## Artillery: MLRS

Design: `docs/units/artillery.md` §3.8. A launcher truck (`VehicleKind::Mlrs`, requisition `mlrs`) with two
fire mission kinds on the same API as the guns: `"mlrs"` (area salvo) and `"mlrs_guided"` (precision strike).
Core: `src/core/game_mlrs.cpp` (checks, launcher state machine) + `game_artillery.cpp` (flight, impact).
Numbers: `MLRS_*` in `game.h`.

| | `mlrs` | `mlrs_guided` |
|---|---|---|
| Rockets | everything in the pod (12, at least 6) | 1-6 |
| Scatter radius | 45 m | 2 m |
| Interval | 0.5 s | 1.5 s |
| Ammo per rocket | 10 | 20 |
| Target must be | spotted (as the guns) | marked: a flying recon drone or attack helicopter sees it, or a sniper within 80 m has line of sight |
| Research | `mlrs` (90 RP, 6 h, `howitzer` + `heavy_armour`) | `laser_designation` (80 RP, 5 h, `mlrs` + `sniper_training`) |

- Range 200-1100 m. Per rocket: kill 8 m, 120 damage falling off to 18 m, 120 damage to structures within
  5 m, trees fall within 3.5 m; vehicles in the open take 600 at
  the impact falling to 0 at 18 m, less their armour. **It hits our own people, vehicles and buildings** (cause `DEATH_ROCKET`); the
  shot is allowed, the check only warns with `danger`.
- One launcher per mission: the nearest one that can fire. It fires standing still: 4 s setup (pod up and turned),
  then the ripple. In its bay it first drives onto the apron, and returns by itself afterwards; if it cannot
  get out within 60 s the mission is called off. A launcher in the field drops the order it had and holds; a new drive order cancels the mission.
- Reload only in the hangar bay, 15 s per rocket (180 s for a full pod).
- Noise source `"mlrs"` = 60 x its own value (decays in 20 s). After an area salvo the target pulls nearby walkers
  like a bomb run does.
- `can_fire_mission` adds `rounds` (rockets that would go), `danger` and `launcher` (vehicle id). Extra reasons, in
  order: `ERR_NO_LAUNCHER`, `ERR_LAUNCHER_MOVING`, `ERR_LAUNCHER_BUSY`, `ERR_RELOADING`, `ERR_OUT_OF_RANGE`,
  `ERR_TOO_CLOSE`, the drive check's reason when it cannot leave its bay, then `ERR_NOT_SPOTTED` /
  `ERR_NOT_MARKED`, `ERR_NO_AMMO`.
- `get_state()["artillery"]` has `mlrs` and `mlrs_guided` next to the guns (`guns` = launchers, `crewed` = ready to
  fire this kind, plus `loaded`); launchers are in `pieces` with `vehicle` instead of `cell`. `get_vehicles()`
  adds `rockets`, `rockets_max`, `fire_mission`. The three artillery signals carry the mission kind.
- Render: 6x6 truck, pod on a turntable hinged at its tail; flash and back blast per rocket
  (`DPFx::rocket_launch`), white trail while the motor burns (2.2 s, `rocket_trail`).
- UI: two rows in the Artillery section (no rounds picker for the salvo; without a launcher a link to the Vehicles
  tab), scatter circle at the cursor with a Flare ring and a tip line on `danger`, rockets loaded in the vehicle row.

## Petrol stations and the fuel run

Finite fuel out on the map, fetched by a tanker that drives itself. Design source: GDD §2.1 and
`docs/units/vehicles.md` §4.3. Core: `terrain.cpp` (`place_stations`), `game_petrol.cpp`, numbers `STATION_*` and
`TANKER_*` in `game.h`; tests `tests/core/test_petrol.cpp`.

### Stations
- `TerrainMap::stations`, about 4 on a 384 map, own RNG stream (the rest of a seed's map does not change except where
  a station stands). Plot 6 x 5 cells beside a road: shop (House cells), forecourt (Road cells), pump island (House
  cells). At least 48 cells from the map centre and 60 cells apart, and only where a vehicle can get from the centre
  (flood fill over ground without water or steep banks, run after the bridges are raised).
- Stock 800 to 1400 L, never refilled. Not a structure: the dead ignore it and it cannot be destroyed.
- **Claiming**: own vehicle or soldier within 16 m and no dead within 25 m for 6 s. The dead stop the clock, leaving
  resets it. Claimed for good.

### Fuel tanker (`fuel_tanker`)
- Research `fuel_runs` (economy, 25 RP, 2 h, after `motor_pool`). 60 CP, crew 1, 300 HP, no armour, unarmed, M bay,
  fits through any gate.
- Order `fuel_run`, `a` = a point within 14 m of a station (`ERR_NOT_TANKER`, `ERR_NO_STATION`, `ERR_STATION_EMPTY`,
  or no route). It uses base fuel like any vehicle, but keeps driving at full speed when the store is empty, as does a tanker with a load.
- Legs (`TankerLeg`): **Out** (order `fuel_run`), **Fill** (100 L in 30 s, claims the station first if needed), **Home**
  (order `return`), **Drain** (20 s, only as far as the store has room, waits when it is full), and out again. By day
  only: at dusk it goes home with what it has and leaves again at dawn. Two tankers can fill at one station.
- Any other order ends the run and keeps the load; it drains on the next return home. The run ends by itself with
  `fuel_run_ended(vehicle_id, station, reason)`: `empty`, `dead` (30 s without a claim) or `blocked` (the way was cut).
- Destroyed with a load: blast 9 m deadly, 20 m hurt, structures within 6 m, vehicles too (own things are not
  spared, `DEATH_TANKER`), noise 2.5 x a wreck. Blasts are resolved after the vehicle loop.

### API (DPWorld)
- `get_petrol_stations()` -> `[{id, pos, x, y, fuel, fuel_max, claimed, contested, claim (0..1), tankers}]`.
- `get_vehicles()` adds `load`, `load_max`, `leg` (`"" out fill home drain`), `station` (-1 none) for a tanker; `order`
  reads `fuel_run` for the whole run, the way home included.
- Signals `station_claimed(station, x, y)`, `fuel_run_ended(vehicle_id, station, reason)`.

### Render and UI
- `dp_buildings` `petrol_station()` (one mesh per station) and `station_flag()` (up once claimed). The tanker is
  vehicle model 5. `TankerExploded`: large explosion, scorch mark, 120 s fire, trees flattened.
- Vehicles tab: tanker card, load in the vehicle row, "Fuel run" with a station picker (nearest first, litres left).
  Right-click on a station (ground or minimap) with a tanker selected starts the run. Minimap: small squares, Sodium
  once claimed, hollow when empty.

## Coal plant and the old high-voltage line

The big site of the late game: held by the dead, taken by force, and wired to the base over what is left of the
national grid. Design source: GDD §2.1, §9.1 and §9.2. Core: `terrain.cpp` (`place_plant`), `game_plant.cpp`, numbers
`PLANT_*` and `PYLON_*` in `game.h`; tests `tests/core/test_plant.cpp`.

### On the map
- `TerrainMap::plant` (`CoalPlant`, 18 x 14 cells, 95 to 150 cells from the centre, the flattest of 1500 tries, only
  where a vehicle can get, ground levelled with a 6 cell slope). Maps under 320 cells have none, and neither does a map
  where nothing fits: `exists()` is false and the whole feature stays silent. Buildings are House cells, the yard Road.
  The layout is mirrored (`flip_x`, `flip_y`) so that the switchyard faces the centre and the line stays clear of the
  cooling tower.
- `TerrainMap::pylons` (`OldPylon`), plant first, spans of at most 22 cells, ending 16 to 26 cells from the centre. About
  60 % start fallen and at least one always does. The forest is felled in a strip under the line. Own RNG stream after the stations.
- Neither is a structure: the dead ignore them and they cannot be destroyed.

### Garrison
- 140 dead (`PLANT_DEAD`). While nobody is near they are only a number (`PlantSite::garrison`). Own people, vehicles,
  drones or guns within 110 m of the yard, a blast within 70 m or a decoy in earshot put them on the map in one roaming
  slot with `RoamGroup::site`; after 20 s with nobody within 150 m whoever is left becomes a number again. With fog of
  war off they are always on the map.
- They stay round the yard, go for whoever comes within 55 m of it, and never join a siege. Of the lures only a decoy
  pulls them away, and then they are gone for good.

### Taking, holding, losing
- Taken: own people or a vehicle within 24 m of the yard and no dead within 45 m for 10 s. +60 CP and +30 RP the first
  time.
- Lost: 8 dead or more within 35 m and nobody of ours (or an MG or CIWS) within 45 m for 45 s. It shuts down and 50 dead
  hold it. While it runs, a new day horde passes by the yard first.
- `grid_repair` (economy, 50 RP, 4 h, after `hv_lines`): own people or a vehicle within 16 m of a fallen pylon and no
  dead within 25 m put it up in 12 s for 40 materials. Half-done work stays. Pylons can be repaired before the plant is taken.
- `coal_power` (economy, 90 RP, 6 h, after `grid_repair`): `set_plant(true)`, 400 materials the first time, free after.

### Power
- The plant (while held) and every standing pylon are power nodes with the reach (48 m) and feed (24 m) of an HV pylon.
  `power_node_struct` is -1 for the plant and -2 - i for pylon i: check the sign before using it as an index.
- 250 kW, free, used after the wind and before batteries and generators. It burns no coal (there is no mine yet). It only
  counts as production when its grid has a consumer or battery of ours. Noise 40 day and night.
- Every dawn that it powers the base and has run for at least 6 hours without a stop: command rating +1, `RATING_TERRITORY`.

### API (DPWorld)
- `get_coal_plant()` -> `{}` without a plant, else `{pos, x, y, held, started, on, connected, kw, kw_max, start_cost, dead,
  contested, claim (0..1), pylons, pylons_down, reason}`; `reason` is why it cannot be switched on (`""` = it can):
  `ERR_NO_PLANT`, `ERR_NOT_RESEARCHED`, `ERR_PLANT_NOT_HELD`, `ERR_NO_MATERIALS`.
- `set_coal_plant(on) -> bool`, `get_old_pylons()` -> `[{x, y, pos, standing, fix (0..1), contested}]`.
- `power_sources` gets a `coal_plant` entry once it is held; `noise_sources` one while it runs.
- Signals `coal_plant_taken(x, y)`, `coal_plant_lost(x, y)`, `pylon_repaired(left, x, y)`. Debug: `debug_take_plant()`.

### Render and UI
- `dp_buildings` `coal_plant()` (one mesh) and `coal_plant_lamps()` (shown while it runs), chimney smoke and steam from
  `DPFx::stack_puff`. A pylon has a standing and a fallen node; the fallen one lies along the ground, looks only.
- Power panel (P): state, pylons standing, what to do next, the switch and "Show". Minimap: chimney sign (Flare = the
  dead, Sodium = ours), the line with a red cross for each fallen pylon.

## Quiet outposts

Early warning far from the base. Design source: GDD §7.2, `docs/units/vehicles.md` §4.6. Core: `game_outpost.cpp`,
numbers `OUTPOST_*` in `game.h`; tests `tests/core/test_outpost.cpp`.

### Outpost kit truck (`outpost_kit`, `VehicleKind::OutpostKit`)
- 100 CP, crew 5, 300 HP, no armour, 5 / 11 m/s, noise 30 / 10, 4 L/h, M bay. Research `outpost_kit` (intel, 45 RP, 4 h,
  after `radar` and `motor_pool`). No gun on the road.
- Order `deploy` (`a` = the spot, at least 60 m from the command post): drives there, then `Vehicle::post` runs
  `Folded -> Unfold (60 s) -> Up`. Unfolding stands still while the dead are at the hull. Any other order while it stands
  sets `Pack` (30 s from fully up, less from half way) and is given again when the truck is folded; if it is refused
  then, the truck holds. `deploy` within 6 m of a packing post makes it stay.
- Refusals: `ERR_NOT_OUTPOST`, `ERR_NEAR_BASE`, `ERR_ALREADY_DEPLOYED`, plus the usual ones for a drive order.

### While it stands
- Engine off, no fuel, no noise, lights off and locked. It is anchored: other vehicles give way.
- Sees 60 m day and night. Its radar reaches 100 m (150 m with `radar_range`), one turn in 6 s, same contacts as a radar
  tower, no power needed (its own panels and windmill are looks only). What it sees counts for artillery and drones.
- **Found:** the dead within 30 m with a clear straight way on foot go for it (15 m with `camouflage_netting`, intel,
  35 RP, 3 h; netting only helps once it is up). A roaming group keeps its route for afterwards. A decoy's group and the
  coal plant's garrison ignore it (the garrison until contact or fire). `Vehicle::post.hunters` = how many are on their way.
- Nothing is built within 5 m of it (`ERR_OUTPOST`).
- **Gun:** a .50 cal, 70 m, that holds its fire until it is found and 6 s after. Firing makes it an attractor and the dead
  find it from 60 m, netting or not. It handles a small group; a large one overruns it.

### API (DPWorld)
- `get_vehicles()` entries of this kind add `post` (`""` / `"unfold"` / `"up"` / `"pack"`), `post_up` (0..1), `post_next`
  (order that waits), `radar_range`, `notice_range`, `hunters`.
- Signals `outpost_up(vehicle_id, x, y)`, `outpost_found(vehicle_id, count, x, y)` (at most once per 60 s of quiet).

### Render and UI
- `dp_world_outpost.cpp`: wire, tent, battery, panels, windmill, telescopic mast and netting (only when researched), moved
  by `post_up`. Looks only: they do not block anything.
- Vehicle panel: "Unfold" tool with the radar ring and the ring the dead find it in; the status line. Minimap: a triangle
  in its radar circle, Flare once it is found.

## Air wing: helipads and attack helicopters

Playtest 2026-12-20 (Reinder): more troops and air units, starting with the helipad. Design source:
the air units doc (`docs/units/air.md`, "Hornet" attack helicopter), kept small. This slice: a
buildable helipad that holds one attack helicopter requisitioned from High Command, with two orders
(attack an area, guard the base) and automatic return + rearm. Not yet: transport / heavy-lift
helicopters, hangars, pilots with names, crashes, incendiary rockets. Core: `src/core/game_heli.cpp`;
numbers in `game.h` (`HELIPAD_*`, `AHELI_*`).

### Helipad (Defence tab, slot 8)

- Kind `helipad` (`Kind::Helipad`, appended before `Count`): 3×3, 150 materials, 300 HP, no crew, no power.
  Max `HELIPAD_MAX` 4 (`ERR_LIMIT_REACHED`). Blocks movement like other buildings. Research
  `attack_helicopters`.
- A helipad holds at most one attack helicopter. Destroying the pad loses its helicopter, also one in
  the air (keep pads inside the walls).

### Research

| node | branch | RP | hours | prereq | unlocks |
|---|---|---|---|---|---|
| `attack_helicopters` | intel | 60 | 4 | `heli_payload` | `helipad,attack_heli` |

### Attack helicopter

- Requisition per pad: `AHELI_CP` 150 CP. Flies in from the nearest map edge (`air_entry`) at
  `AHELI_SPEED` 40 m/s, lands on the pad (state `inbound` -> `parked`).
- States: `none`, `inbound`, `parked`, `rearming`, `outbound`, `on_station`, `returning`.
- Orders: `attack` (x, y): flies there and circles it (radius `AHELI_ORBIT_R` 45 m, `AHELI_ORBIT_MS`
  18 m/s, altitude `AHELI_ALT` 30 m) for `AHELI_STATION_S` 120 s; `guard`: circles the base centre
  (`cp_center`, radius 70 m) until recalled; `return`: flies home. Any order also works while in the
  air (re-tasks it). It returns by itself when the station time is over or the gun is empty.
- Weapons (only the dead are hurt, like artillery): 30 mm chain gun at the nearest walker within
  `AHELI_GUN_RANGE` 70 m of the helicopter's ground point, one round every 0.2 s, hit chance 0.75, a hit
  is a small blast (kill 1.5 m, hurt 3 m, 60 dmg); `AHELI_ROUNDS` 300 per sortie. Rockets: `AHELI_ROCKETS`
  8 per sortie, one every 4 s at a walker that has at least 6 others within 8 m, in gun range; lands 1 s
  later, kill 3 m, hurt 7 m, 90 dmg. Kills count towards the rating.
- Rearm on the pad: `AHELI_REARM_S` 30 s; takes rounds used + 5 per rocket used from the ammo stock
  (partly when the stock is short). Fuel: `AHELI_FUEL_PER_S` 0.5 L per second in the air from the fuel
  stock; it cannot take off with no fuel (`ERR_NO_FUEL`).
- Noise: `NOISE_HELICOPTER` (40) per attack helicopter in the air, source `"attack_heli"`. It lights
  the fog of war `AHELI_VISION` 80 m around itself while flying (the dead show, so artillery can fire).

### API (DPWorld)

- `can_request_heli(cell) -> {ok, reason, cost, eta}` / `request_heli(cell)` (same dict). Reasons in
  order: `ERR_GAME_OVER`, `ERR_NOT_RESEARCHED` (+ `requires`), `ERR_NOT_HELIPAD`, `ERR_PAD_TAKEN`,
  `ERR_NO_CP`. `cell` = any cell of the pad.
- `can_heli_order(cell, order, x, y) -> {ok, reason, eta}` / `heli_order(cell, order, x, y)` (same
  dict). Orders `attack` / `guard` / `return` (x, y ignored except for `attack`). Reasons: `ERR_GAME_OVER`,
  `ERR_UNKNOWN_ORDER`, `ERR_NOT_HELIPAD`, `ERR_NO_HELI`, `ERR_HELI_BUSY` (inbound or rearming),
  `ERR_OFF_MAP` (attack), `ERR_NO_FUEL` (taking off).
- `get_state()["attack_helis"]`: `[{cell (pad origin), state, order, x, y, alt, yaw, rounds, rockets,
  rearm, station_left, tx, ty, kills}]`, one per pad that has a helicopter. Also `helipads_built`
  (built helipad structures; `helipads` stays the 3c bunker roof pad), `helipad_cells: Array[Vector2i]`
  (origin of every built pad, empty or not) and `helipad_max`.
- `get_cell_info` on a pad: `heli` = the same dict or `{}` when empty.
- Signals: `heli_arrived(cell)`, `heli_order_done(cell, order, kills)` (back on the pad after an
  attack/guard sortie), `heli_rocket(x, y, kills)` (FX + alert-free).

### Render (C++)

- Pad: concrete slab with a painted white circle + H, corner lights (lit at night), windsock.
- Helicopter: the shared heli body with stub wings, two rocket pods and a chin gun; pose and rotor through
  `update_heli`. Gun: tracers (`ShotEvent::Heli`) from the chin; rocket: smoke trail + explosion.

### UI (DesignPiet)

- Build bar Defence slot 8 (`helipad`).
- Selection panel of a pad: helicopter state, rounds / rockets bars, station time, buttons
  "Request attack helicopter (150 CP)", "Attack area" (click tool: target ring 45 m + 70 m gun reach,
  dashed line from the pad), "Guard base", "Return".
- Command panel section "Air wing": one row per pad with the same three orders.
- HUD alerts: helicopter arrived, sortie done with kills. i18n EN + NL.

## Air wing: airstrip and Spectre gunship (part 1: orbit + automatic fire)

Playtest 2026-12-20 (Reinder): when the base grows, an own runway with a parked AC-130-style gunship
("Spectre", design in the air units doc) that can be ordered to circle an area. Part 1 (this slice):
airstrip, gunship requisition, orbit order with automatic fire from three guns, rearm. Part 2 (next
slice): the player takes the gunner seat (thermal/IR view, aim and fire the three guns, sounds).
Core: `src/core/game_gunship.cpp`; numbers in `game.h` (`AIRSTRIP_*`, `GUNSHIP_*`).

### Airstrip (Roads tab, slot 7)

- Kind `airstrip` (`Kind::Airstrip`, appended before `Count`): 5×36 cells (10 m × 72 m) at rotation 0
  (long side along y; rotations 1/3 swap to 36×5), `AIRSTRIP_COST` 500 materials, `AIRSTRIP_HP` 900,
  2 Defence jobs (ground crew: rearm needs at least 1 filled job). Max `AIRSTRIP_MAX` 1
  (`ERR_LIMIT_REACHED`). Vehicles and walkers walk over it (does NOT block movement, like a road;
  walkers can damage it like any structure they reach). Research `airfield`.
- The gunship parks at the strip's "apron" end: the footprint end with the lower y at rotation 0
  (rotated with the strip), nose pointing down the strip.
- Destroying the strip loses a parked or rearming gunship; one in the air diverts to High Command
  (gone, no refund).

### Research (intel branch, appended after `attack_helicopters`)

| node | branch | RP | hours | prereq | unlocks |
|---|---|---|---|---|---|
| `airfield` | intel | 60 | 4 | `attack_helicopters` | `airstrip` |
| `gunship` | intel | 90 | 6 | `airfield` | `gunship` |

### Gunship

- Requisition: `GUNSHIP_CP` 400 CP, one per airstrip (`ERR_PAD_TAKEN` when it already has one). Flies in
  from the nearest map edge (`air_entry`) at `GUNSHIP_SPEED` 90 m/s, approach + landing roll in ~8 s,
  parks (states as the attack helicopter: `none`, `inbound`, `parked`, `rearming`, `outbound`,
  `on_station`, `returning`).
- Orders: `orbit` (x, y): flies there and circles left-handed (counter-clockwise seen from above, guns
  on the left side point at the centre) at radius `GUNSHIP_ORBIT_R` 140 m, altitude `GUNSHIP_ALT`
  150 m, `GUNSHIP_ORBIT_MS` 60 m/s, for `GUNSHIP_STATION_S` 240 s. `return`: flies home. Re-tasking in
  the air works. Returns by itself when station time is over or all three guns are empty. Taking off
  costs `GUNSHIP_FUEL` 150 L flat from the fuel stock (`ERR_NO_FUEL` when short).
- Targets: walkers within `GUNSHIP_ZONE_R` 110 m of the orbit centre (it sees them: no fog check needed;
  it also stamps visibility `GUNSHIP_VISION` 150 m around the orbit centre while on station). Only the
  dead are hurt (no friendly fire, like artillery). Kills count towards the rating.
- Guns (automatic in part 1), each with its own reload and ammo per sortie; impact after a flight time
  with scatter, then a `walker_blast`:

| weapon id | ammo/sortie | reload | target rule | flight | scatter | kill / hurt r | dmg |
|---|---|---|---|---|---|---|---|
| `g25` 25 mm Gatling | 1800 rounds, 30 per burst | 1.2 s | nearest walker to the centre | 1.5 s | 2 m | 2.5 / 5 m | 70 |
| `g40` 40 mm Bofors | 120 | 1.0 s | walker with >= 4 others within 8 m | 1.8 s | 2 m | 3 / 6 m | 80 |
| `h105` 105 mm howitzer | 30 | 6.0 s | walker with >= 12 others within 15 m | 2.5 s | 3 m | 7 / 15 m | 120 |

  A gun with no valid target does not fire (g40/h105 fall back to nothing; g25 needs any walker).
- Rearm on the strip: `GUNSHIP_REARM_S` 90 s, needs >= 1 ground crew; takes g25 used / 10 + g40 used × 2
  + h105 used × 6 from the ammo stock (partly when short).
- Noise: `NOISE_GUNSHIP` 25 while flying (high and far, quieter than a helicopter), source `"gunship"`;
  every 105 mm impact adds +0.5 decaying over 20 s like artillery noise.

### API (DPWorld)

- `can_request_gunship(cell) -> {ok, reason, cost, eta}` / `request_gunship(cell)`. Reasons in order:
  `ERR_GAME_OVER`, `ERR_NOT_RESEARCHED` (+ `requires`), `ERR_NOT_AIRSTRIP`, `ERR_PAD_TAKEN`, `ERR_NO_CP`.
- `can_gunship_order(cell, order, x, y) -> {ok, reason, eta}` / `gunship_order(cell, order, x, y)`.
  Orders `orbit` / `return`. Reasons: `ERR_GAME_OVER`, `ERR_UNKNOWN_ORDER`, `ERR_NOT_AIRSTRIP`,
  `ERR_NO_GUNSHIP`, `ERR_HELI_BUSY` (inbound, landing roll or rearming), `ERR_OFF_MAP`, `ERR_NO_FUEL`,
  `ERR_NO_CREW` (only a parked gunship whose rearm is still pending and has no ground crew).
  A re-task in the air keeps the remaining station time; a new sortie (or one returning) gets the full 240 s.
- `get_state()["gunship"]`: `{}` or `{cell (strip origin), state, order, x, y, alt, yaw, bank, tx, ty,
  ammo: {g25, g40, h105}, ammo_max: {...}, station_left, rearm, kills}`. Also `airstrip_cells:
  Array[Vector2i]` and `gunship_shells: [{weapon, x, y, t}]` (in flight, for FX).
- `get_cell_info` on the strip: `gunship` = the same dict or `{}`. Every structure also gets `rotation`
  (0..3 as placed). Walkers on the strip wear it at `AIRSTRIP_WEAR_DPS` 0.1 HP/s each.
- Signals: `gunship_arrived(cell)`, `gunship_fired(weapon, x, y)` (aircraft position, for muzzle FX),
  `gunship_impact(weapon, x, y, kills)`, `gunship_done(cell, kills)` (back on the strip after a sortie).

### Render (C++)

- Airstrip: asphalt strip with white edge lines, threshold bars and centreline dashes, a small
  control shed + windsock at the apron end, edge lights lit at night.
- Gunship: generic four-engine high-wing turboprop transport (C-130 proportions, ~30 m span drawn at
  game scale ~22 m), dark grey, guns sticking out of the left side, spinning prop discs, banked into the
  orbit (`bank`). Muzzle flashes on the left side, tracers / shell streaks from the aircraft to the
  impact, explosions sized by weapon (g25 small sparkle bursts, g40 0.5, h105 2.0).

### UI (DesignPiet)

- Build bar Roads slot 7 (`airstrip`), locked behind `airfield`.
- Selection panel of the strip: gunship state, three ammo bars (25 mm / 40 mm / 105 mm), station time,
  rearm progress, crew, buttons "Request Spectre gunship (400 CP)" (locked behind `gunship`),
  "Orbit area" (click tool: 140 m orbit ring + 110 m target zone, dashed line), "Return".
- Command panel "Air wing" tab: a "Gunship" section with the same orders.
- HUD alerts: gunship arrived, sortie done with kills. Noise source label. i18n EN + NL.

## Air wing: Spectre gunner seat (part 2: thermal view, manual fire, sound)

Playtest 2026-12-20 (Reinder): sit in the gunship as the gunner (minigun / Gatling / cannon) with an
IR / thermal optic view over the map, with sounds. Builds on part 1. This slice also adds the game's
first sound (there is no audio system yet): a small `Sfx` autoload with original, procedurally made
sounds (no downloaded assets).

### Core (game_gunship.cpp)

- `gunship_gunner(cell, on) -> bool`: the player takes (on) or leaves (off) the gunner seat. Only
  while the gunship is `on_station`. While manned, automatic fire stops (all three guns); leaving the
  seat, the gunship landing, or the station ending (it flies home) drops the seat (`gunner` false).
- `gunship_fire(cell, weapon, x, y) -> {ok, reason, eta}`: manned fire at a ground point. Reasons:
  `ERR_NOT_AIRSTRIP`, `ERR_NO_GUNSHIP`, `ERR_NOT_MANNED`, `ERR_UNKNOWN_WEAPON`, `ERR_OFF_MAP`,
  `ERR_RELOADING` (that gun's reload, same as part 1), `ERR_NO_AMMO`, `ERR_OUT_OF_RANGE` (more than
  `GUNSHIP_AIM_R` 160 m from the orbit centre). Same flight time, scatter, blast and ammo use as part 1;
  manned g25 fires a burst of 30 per call like the automatic one. No friendly fire. The hit goes where
  aimed (no target rule).
- State: the gunship dict gains `gunner` (bool) and `reload: {g25, g40, h105}` (seconds left).

### DPWorld (C++)

- Bindings for the two calls; `gunship_fired` / `gunship_impact` signals as in part 1.
- `set_thermal(on)`: thermal render mode. Sets a global shader parameter `dp_thermal` (0/1) that the
  walker, soldier, vehicle and fire materials read: walkers and soldiers glow hot (white), vehicles
  with running engines and fires warm, everything else in grey levels by its albedo. The
  GDScript post shader (below) does the monochrome look; the C++ side only makes the hot things hot.
- `gunship_view() -> {pos: Vector3, look: Vector3}`: the camera position (on the left of the aircraft,
  at the gun station) and the orbit centre on the ground, for the gunner camera.

### Gunner mode (GDScript, DesignPiet)

- Speed: taking the seat sets the game to 1x (a paused game stays paused and resumes at 1x). The speed
  keys do nothing in the seat; Space pause works. Leaving keeps 1x.
- Entry: "Take the gunner seat" button on the airstrip panel and the Air wing gunship row (enabled
  while `on_station`), hotkey G while the strip is selected. Exit: Esc / right-click menu / button.
- Camera: a separate Camera3D at `gunship_view().pos` looking at the aim point, orbiting with the
  aircraft; mouse moves the aim point within `GUNSHIP_AIM_R`; wheel zooms (FOV 30 -> 6 degrees, three
  steps per weapon feel like the real optics). Left click fires the selected weapon; keys 1/2/3 select
  25 mm / 40 mm / 105 mm; T toggles white-hot / black-hot.
- Post shader on a full-screen `ColorRect` (screen texture): monochrome, contrast, slight bloom on
  hot spots, sensor noise, vignette, scanline. White-hot by default.
- HUD overlay (house style, but military optics look): crosshair per weapon (25 mm small cross,
  40 mm bracket, 105 mm large reticle with range ticks), weapon list with ammo + reload bar, zoom
  level, mode (WHT/BLK), compass heading, altitude 150 m, slant range to aim point, station time left,
  kills this sortie. Hit markers when impacts land. EN + NL labels.
- Sound (`Sfx` autoload, `game/audio/`): engine drone loop (four turboprops, quieter outside gunner
  mode, positional near the aircraft), 25 mm burst (fast "brrt"), 40 mm thump, 105 mm boom with a
  long tail, distant impact rumble, optics click on zoom / weapon switch. Sounds are generated by a
  script committed in `tools/make_sfx.py` (numpy + wave, deterministic seed) into `game/audio/*.wav`.
  A volume setting (Master / Effects) in the settings menu; default 80 %.

### `Sfx` autoload API (game/autoload/sfx.gd)

- `Sfx.play(name, volume_db := 0.0)`: non-positional one-shot. Names: `gun_25`, `gun_40`, `gun_105`,
  `impact_25`, `impact_40`, `impact_105`, `click`.
- `Sfx.play_at(name, pos: Vector3, volume_db := 0.0)`: positional one-shot in the running 3D scene.
- `Sfx.engine(pos: Variant)`: the gunship drone loop at `pos` (Vector3); `null` stops it. Cheap to call
  every frame.
- `Sfx.set_gunner_mode(on)`: in the seat the engine is a loud non-positional cabin drone and impacts
  sound distant (low-passed); outside it is positional.
- Unknown names and a missing audio device are silent no-ops.
## Air support: jet strikes (heavy bomb run, fuel-air bomb)

Playtest 2026-12-20 (Reinder): heavier bombs and airstrikes. Builds on "Air support" above: two new
High Command orders flown by a fast jet from HQ, separate from the scout helicopter (both can be under
way at the same time). Core: `src/core/game_air.cpp` (extend; or `game_jet.cpp` if it reads better);
numbers in `game.h` (`JET_*`, `HBOMB_*`, `FAE_*`).

### Research (intel, appended)

| node | branch | RP | hours | prereq | unlocks |
|---|---|---|---|---|---|
| `jet_strikes` | intel | 60 | 4 | `heli_payload` | order `heavy_bomb_run` |
| `fuel_air_bomb` | intel | 90 | 6 | `jet_strikes` | order `fuel_air_bomb` |

### Flight

- One jet sortie at a time (`JetFlight`, own state, not the scout's): straight in from the nearest map
  edge (`air_entry`) at `JET_SPEED` 220 m/s, `JET_ALT` 120 m, releases over the target, climbs out the
  far side and leaves. Then `JET_COOLDOWN_S` 180 s. The release happens `JET_RELEASE_LEAD_M` before the
  target so the bombs (`JET_FALL_S` 2.5 s, falling along the flight line) land on it. A target on the
  map edge is its own entry point: the jet then flies along that edge, so the whole stick stays on the map.
- Noise: the pass is loud: `NOISE_JET` 60 for `JET_NOISE_S` 12 s around the target (an attractor like the
  bomb site, not base noise), so it also pulls the dead towards the strike.

### Orders

- `heavy_bomb_run`, `HBOMB_CP` 120 CP: four heavy bombs `HBOMB_SPACING_M` 14 m apart along the flight
  line, centred on the target, `HBOMB_GAP_S` 0.25 s apart. Each: kill `HBOMB_KILL_R` 16 m, damage to
  `HBOMB_HURT_R` 30 m (`HBOMB_HURT_DMG` 120, linear falloff), structures within `HBOMB_STRUCT_R` 14 m take
  `HBOMB_STRUCT_DMG` 400; trees within 8 m are felled (cleared cells, as forest clearing; the cells of
  a whole run reach the caches in one flush when its last bomb is down). Refused
  within `HBOMB_MIN_BASE_M` 120 m of the base (`ERR_TOO_CLOSE_TO_BASE`) and when own structures / people
  / vehicles are in any of the four blasts (`ERR_BOMB_HITS_OWN`, same rule as `bomb_run` with these radii).
- `fuel_air_bomb`, `FAE_CP` 200 CP: one fuel-air bomb on the target: kill `FAE_KILL_R` 28 m, damage to
  `FAE_HURT_R` 50 m (`FAE_HURT_DMG` 150, falloff), structures within `FAE_STRUCT_R` 24 m take
  `FAE_STRUCT_DMG` 600, trees within 20 m felled. Refused within `FAE_MIN_BASE_M` 160 m and on own things
  in the blast (as above).
- Kills count towards the rating. A blast site holds survivors like `bomb_run` (bomb lure).

### API (DPWorld)

- Same calls as air support: `can_air_support(kind, x, y)` / `air_support(kind, x, y)` with the new kinds.
  Check order as there, with `ERR_FLIGHT_BUSY` meaning the jet is flying or cooling down (the scout's
  own cooldown does not block the jet and vice versa). `requires` = `jet_strikes` / `fuel_air_bomb`.
- `get_state()`: `jet_flight {phase: idle|inbound|release|outbound, kind, x, y, alt, yaw, target, eta_s}`,
  `jet_cooldown`, `jet_bombs: [{x, y, alt}]` (falling, for the render).
- Signals: `air_support_inbound(kind, eta_s)` (existing), `jet_strike(kind, kills, x, y)` when the last
  bomb of a run has gone off.

### Render

- Generic swept-wing ground-attack jet (twin tail, grey), afterburner glow on the way out, contrails at
  altitude; bombs visible as they fall; big explosions sized by kind (heavy bomb ~3.0 each, fuel-air a
  slow rolling fireball ~5.0 with a pressure ring of dust), scorch (existing mine/bomb blast dust), felled
  trees go through the existing forest-clearing render path.

### UI

- Command panel Air support section: two more order buttons (locked behind their research, reason in
  the tooltip), the jet status line (ready / inbound / cooldown mm:ss), click tool with the flight line
  from the map edge, the blast rings (kill + damage) and the no-go ring round the base; red when refused.
  Alerts: jet inbound, strike result with kills and Show. EN + NL.

## Balance pass 6: fuel (2026-12-22)

Fuel only came from the 10:00 drop (a flat 40 L) into a 400 L store, while one diesel generator on a
4-MG base burns about that much a day. The attack helicopter (`AHELI_FUEL_PER_S` 0.5 L/s in the air),
the Spectre gunship (`GUNSHIP_FUEL` 150 L per take-off) and the vehicles (`fuel_h` per in-game hour
moving, `VEH_IDLE_FUEL` share idling) all draw on the same pool, so the air wing sat on the ground.
Now fuel flows like ammo (pass 4):

- **Fuel along the supply line**: `FUEL_LINE_PER_MIN` (3 L) + `FUEL_PER_RATING_PER_MIN` (0.5 L) ×
  command rating, per minute at x1, day and night (`fuel_income`, whole litres, lost at a full store).
  Off with `set_supply_line(false)`; the unlimited test option does not cover fuel.
- **Restart batch**: with an empty stock the line holds back until `FUEL_RESTART_L` (10 L) is in and
  adds it at once, so dry generators come back for a while instead of starting and stalling on every
  litre (and an "out of fuel" alert on each).
- **Supply depots** add `FUEL_DEPOT_PER_MIN` (2 L) each (max 3).
- **10:00 drop grows by day**: `supply_fuel_today()` = 60 + 20 × (day − 1) L, max 300.
- **Fuel cap** 400 → 800 L (`BASE_FUEL_CAP`): a gunship take-off plus a night of two generators and
  a heli sortie fit. Warehouses +300 L as before. Start stock stays 400 L.
- `get_state()`: `fuel_per_min`, `fuel_line_per_min`, `fuel_depots_per_min`, `supply_fuel_today`;
  depot cell info `fuel_per_min`. HUD: "L +3/min" next to fuel, tooltip `TIP_FUEL_INCOME`; the
  rating-up alert names the fuel rate too; the supply chip tooltip shows today's ammo and fuel drop.
- Probe (core sim, income real, burn scripted: 2 generators all night, MRAP 2 h by day, tank 1.5 h +
  1 h idle and MRAP 1 h by night, attack heli one night-hour on station + 30 s transit, 2 depots by
  night 3, rating from nights held): with a gunship sortie every other night the stock never drops
  below 160 L through night 11 (115 L without depots); with a gunship every night it runs dry on
  nights 3-5 (gunship grounded, generators stall), then recovers once the rating is ~12+.
- Sortie fuel cut-off: `min(10 % of cap, SORTIE_LOW_FUEL_MAX 40 L)`, so the bigger store does not end
  sorties at 80 L.
- The "out of fuel" alert re-arms only above 2 × `FUEL_RESTART_L` (20 L), so the restart batches do not
  repeat it while burn outpaces the line.
- Tests that count fuel exactly call `set_supply_line(false)`.

## Balance pass 7: power (2026-12-22)

A growing base outgrew one 20 kW generator's night load by day 3 (six MG tower lights at 2 kW,
searchlights, radar 4 kW, water pump 3 kW, gates; with a CIWS about 36 kW). On calm nights the
consumers past the limit went dark without a word, served in build order, so the radar and the pump
(built early) stayed lit while MG towers went dark.

- **`GENERATOR_KW` 20 → 30.** Fuel stays `GENERATOR_L_PER_HOUR` 4 L/h per running generator (load
  sharing `ceil(output / GENERATOR_KW)` as before). Fewer hours with a second generator burning, so the
  probe's generator fuel drops (table below). Selection note, `power_produced` and the stub say 30 kW.
- **Defences first.** A grid that cannot feed every consumer serves `is_defence_consumer` kinds first,
  then the rest, each in structure order with the same first-fit rule (a big consumer that does not fit
  is skipped, smaller ones after it can still be fed). Two passes over the structure list, no sort, no
  allocation.
  - Defence: MG tower (searchlight, automatic sensors), CIWS, searchlight, gate and vehicle gate
    (motors), motion sensor, radar.
  - Economy (waits): water pump, barracks lights, drone station (charging), garage, heavy hangar,
    radio mast.
- **"Power short" alert.** `GameEvent::PowerShort` (`a` = consumers left dark, `b` = of which
  defences, `kind` = the first dark one, a defence if any) → `DPWorld` signal
  `power_short(count: int, defences: int, kind: String)`. Counts only connected consumers that need
  power now and were not served (an unconnected building is the grid overlay's job). Fires after a
  consumer has gone unfed for `POWER_SHORT_DELAY_H` (0.1 game h) in a row, at most once per day and
  once per night (re-armed at dusk and dawn), and not while the fuel is gone (the "out of fuel" alert
  already says why), nor at night with "quiet nights" on (generators off by the player's rule). `get_state().power_unfed` gives the live count. HUD: `ALERT_POWER_SHORT_*`
  ("Not enough power … Build another generator, windmill or battery bank.", danger when defences are
  dark, intel otherwise) with a "Power grid" action that turns on the overlay and power panel. The
  dev stub declares the signal and fires it at dusk when its demand passes its capacity.
- Tests: `tests/core/test_power_balance.cpp` (30 kW carries 15 tower lights; a short grid lights every
  tower and leaves the earlier-built pump dark; the alert waits for the delay, fires once per night,
  stays quiet by day and fires again the next night; no alert with the fuel gone).
  `test_economy.cpp` "generators charge batteries" now expects the generator to give the searchlight
  plus one battery's `BATTERY_MAX_KW` charge rate, capped by `GENERATOR_KW`.
- Probe (core sim, scripted base growing over days 1-10, horde cleared; not committed), unmet kWh
  over the whole 06:00-06:00 cycle and generator litres burnt, 10-day totals, before → after:

  | plan / seed | unmet kWh (worst day) | generator fuel, 10 days | power-short alerts |
  |---|---|---|---|
  | electric pump, 42 | 17.4 (day 5: 16.1) → 0 | 243 → 198 L | 0 |
  | electric pump, 7 | 1.0 → 0 | 239 → 199 L | 0 |
  | electric pump, 1234 | 103.3 (day 5: 90.3, MG towers dark) → 0.6 (day 5, no defence dark) | 249 → 220 L | 1 (day 5) |
  | no turbines, 42 | 8.2 → 0 | 426 → 324 L | 0 |
  | no turbines, 7 | 0 → 0 | 455 → 344 L | 0 |
  | no turbines, 1234 | 60.1 (day 5) → 0 | 444 → 346 L | 0 |

## Balance pass 8: water (2026-12-22)

A day 1-10 probe (seeds 42/7/1234, base growing to ~57 people) found no water shortage at all: one
hand pump (48 water a day) carries about 32 people, and the electric pump (6 an hour, 144 a day)
overflows the 100 water store by 110-164 a day. Its 3 kW draw ran around the clock even while its
output was thrown away, which made it the first thing to push a grid short at night. The water
numbers stay as they are; only the waste goes:

- **A full store stops the electric pumps**: once water reaches the cap, `water_pumps_idle()` turns
  on: water pumps make nothing and draw 0 kW (`need_of`). They start again when the stock drops
  below `WATER_PUMP_RESTART` (90 %) of the cap, so they do not flick on and off every step.
- Hand pumps are people carrying buckets, not machines: they keep working (excess lost as before).
- Cell info `pump_idle` on a water pump; `get_state().water_pumps_idle`. HUD: the pump's
  production line reads `SEL_PUMP_IDLE` ("Store full: stopped, no power used") while idle; the
  build hint says so too.
- Tests: `tests/core/test_water_balance.cpp`.

## Smoke in the simulation

Smoke used to block sight on screen only. The core now keeps a small pool of round ground-plane smoke
clouds (`src/core/smoke.{h,cpp}` `SmokeField`, Game side in `game_smoke.cpp`) that counts in gameplay.
Transient like shells and blasts: not saved, cleared by `new_game`, no RNG (no random stream shifts).

### Model

- Pool of `SMOKE_MAX` = 64 clouds: centre, radius, peak density, age / life, drift share, kept key.
  When full, a new free cloud replaces the weakest free one (density x life left); clouds held by a
  burning source are never evicted.
- **Density** = optical depth of a line straight through the centre; a line at offset d crosses
  `density * sqrt(1 - (d/r)^2)`, depths of all clouds on a line add up. A cloud fades in over 1.5 s,
  thins to nothing over the last half of its life and grows 35 % in radius over its life.
- Free clouds drift with 0.3 x the FX wind velocity (`(0.5 + 2.5 wind)` m/s along `wind_dir`); wreck
  columns are rooted. Kept clouds (burning structures) are moved / resized each substep by their source
  and fade over 10 s once it stops burning (repaired or destroyed).
- Lookups: a 16 m grid of 64-bit cloud masks, rebuilt each substep (48 x 48 cells on the 768 m map,
  allocated once). `depth(a, b)` ORs the masks of the segment's bounding cells and does an exact chord
  per cloud bit; no allocation, 0 at once when no cloud is near. ~130-150 ns per 40 m ray with all 64
  clouds in one 160 m square (`core_bench 60 smoke`).

### Thresholds (balance, first pass)

| Constant | Value | Meaning |
|---|---|---|
| `SMOKE_BLOCK` | 1.0 | depth at / over this: no new target through it, a point in it is unseen |
| `SMOKE_THIN` | 0.05 | below this: no effect |
| `SMOKE_HIT_PENALTY` | 0.5 | hit chance x (1 - 0.5 depth), at least x0.5 |
| `SMOKE_THERMAL_MULT` | 0.25 | thermal sights feel a quarter of the depth and are never blocked |

### Sources (same events / positions as the FX)

| Source | Radius | Density | Life |
|---|---|---|---|
| 81 mm mortar (`ArtilleryImpact`) | 3 m | 0.35 | 12 s |
| 105 mm gunship (`GunshipImpact` h105) | 5 m | 0.9 | 34.5 s |
| 155 mm howitzer, scout bomb (`BombBlast` "") | 6 m | 1.1 | 37 s |
| heavy bomb | 9 m | 1.4 | 44.5 s |
| fuel-air bomb | 16 m | 1.6 | 62 s |
| collapse (destroyed structure that collapses) | half footprint + 3 m | 0.6 | 30 s |
| burning structure, small fire (FX rule: alive, not wall/gate/pole, < 30 % HP) | 2.5 + 1 m/cell | 0.25-0.4 | while burning |
| burning structure 2+ cells, k > 0.3 (FX column): roof cloud pushed downwind | 3 + 1.5 m/cell | 0.7-1.2 | while burning |
| ... plus a plume further downwind | x1.4 | x0.6 | while burning |
| wreck fire of a destroyed structure (FX burn time by kind) | as the column | 0.9 (1-cell: 0.3) | 30-180 s |
| destroyed vehicle | 4 m (APC / MBT 5 m) | 0.6 (0.8) | 60 s |

Radii and lives of the impact banks are the FX `CAL_INFO` bank radius and its `22 + 2.5 r` s life;
40 mm, 25 mm, helicopter rockets and mines leave no bank (as in the FX); an MLRS rocket leaves the
105 mm bank (drawn as one), an illumination burst none. Wall breaches leave none (hundreds of cells).
Events are read once each after they are pushed (`smoke_ev_seen_`, reset when the list was drained).

### Effects

- **Shooters** (no new target through dense smoke, retarget every 0.5 s so a target that drifts behind
  smoke is lost; thin smoke costs hit chance): MG towers and automatic turrets (`MgMods::smoke`, nearest
  walker not behind dense smoke), CIWS (densest group whose nearest walker is not behind it; one ray per
  candidate group), soldiers and snipers (ground and walkway: one ray per candidate tried), vehicle guns
  (HMG / coax hit chance, cannon / tank target pick).
- **Thermal**: the gunship ignores smoke (its guns have no hit roll; its view is stamped after the
  smoke cut, below); the attack helicopter's chain gun feels `point depth x 0.25` and is never blocked.
  No thermal research exists.
- **The dead**: only bright light is dimmed. A light-only attractor (lit searchlight pool, lit MG tower
  that is not firing, vehicle headlights) with smoke within 25 m goes to `smoky_lights_` instead of the
  attractor list / coverage grid; a walker within 25 m is pulled (jog, roam release) only if the smoke
  between it and the light is under `SMOKE_BLOCK`. Sound attractors (generators, firing guns, blasts,
  lures, helicopters) are unchanged. Without smoke near a light nothing changes (same list, same order).
- **Fog of war**: after the eye sources are stamped, every visibility cell whose centre has point depth
  >= `SMOKE_BLOCK` is cleared; then motion sensors, the attack helicopter and the gunship are stamped
  again (radar contacts are separate and unaffected). The drone's report does not count walkers in dense
  smoke, unless the intel research `drone_thermal` (after `drones`, 40 RP) is done: then the flying drone's
  disc is stamped again with the thermal senses and its report counts walkers in smoke. Artillery spotting follows (`point_seen` or a contact).

### API (DPWorld, dev / tests)

- `get_smoke_clouds() -> Array` of `{pos: Vector3, radius_m, density (now), kind: "bank"/"collapse"/
  "column"/"wreck", age_s, life_s (-1 while held by a fire)}`.
- `get_smoke_depth(from: Vector3, to: Vector3) -> float` (ground segment, y ignored).
- Core: `Game::smoke()`, `smoke_depth`, `smoke_blocks`, `smoke_hides`, `debug_smoke(x, y, r, density, life)`.

### Known limits

- 2D: no height. A tower does not see over a low bank; aircraft use the point depth seen from above.
- Ground eyes lose what is inside dense smoke, not what is behind it (only shooters trace rays).
- The drawn smoke is FX particles with their own random spread; sim clouds match the spawn events,
  positions, radii and lives, not each puff. No dp_fx.cpp change.

## Creative mode (2026-12-25)

Replaces the "Unlimited points + materials" test option on the New-game screen. The screen now has a game mode:
Survival (default) or Creative. `Settings.creative` is stored as `game/creative`; an old `game/unlimited_points = true`
starts as Creative. Core: `src/core/game_creative.cpp`.

### Rules
- `game.gd` calls `set_creative(Settings.creative)` right after `new_game()`, which always turns Creative off.
- All research is done at once, without messages. RP, CP and materials are unlimited (`set_unlimited_points`, still there for
  tests and dev tools). Ammo, fuel, food and water are back at their caps every substep. Things still have a price and take
  their normal time; the stock just never runs out.
- People: `CREATIVE_BEDS` (1000) field beds on top of the housing, and survivors turn up until every open job is filled
  (at most `CREATIVE_PEOPLE_MAX`, 400). The vehicle limit, bays and the requisition queue stay.
- The command post takes no damage, so the game cannot be lost. Everything else breaks as usual.
- Hordes are off at the start: no night horde, wanderers or roaming horde. The garrison of the coal plant stays where it is.
- Power is not free: the grid works as in Survival, with fuel that never runs out.

### API (DPWorld)
- `set_creative(enabled)`, `set_creative_hordes(enabled)`: the second one lets hordes come by themselves: at the
  next dusk, and by day the roaming horde when it is due (at once if its time has passed).
- `creative_horde(count) -> int`: a horde now, day or night, spawned like a night horde. Returns how many come: with
  `CREATIVE_HORDE_MAX` (5000) on the map or on their way, no more are added. 0 outside Creative.
- `creative_clear_dead() -> int`: takes every walker off the map, without bodies, points or kills.
- `skip_to_day()`: the counterpart of `skip_to_night()`.
- `get_state()`: `creative`, `hordes_on` (always true in Survival). `next_horde_estimate` is 0 while hordes are off, and
  `night_started` then has `horde_size` 0.

### UI
- HUD, under the horde panel on the right: the switch, 100 / 500 / 2,000 walkers now, remove all dead, skip to night or day.
  Stocks show the infinity sign.
- Tests: `tests/core/test_creative.cpp`, `_creative` in the smoke test.
