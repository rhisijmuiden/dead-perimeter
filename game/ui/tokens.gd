class_name DPTokens
## Dead Perimeter design tokens for GDScript.
## Mirrors brand/tokens.json (night theme) 1:1. brand/tokens.json is the source of truth:
## when it changes, update this file and re-run `tools/build_theme.gd`.

# --- Night theme ------------------------------------------------------------
const BG := Color("#0F161B")              # Blackout
const SURFACE := Color("#1B252C")         # Gunmetal
const SURFACE_RAISED := Color("#2B3840")  # Steel (never put DANGER text on it)
const LINE := Color("#3A4A53")
const TEXT := Color("#E4DFD1")            # Bone
const TEXT_MUTED := Color("#98A2A3")      # Ash
const ACCENT := Color("#F2A33A")          # Sodium
const ON_ACCENT := Color("#0F161B")
const DANGER := Color("#F2664D")          # Flare
const OK := Color("#9DAA6A")              # Drab
const INFO := Color("#86AECB")            # Moonlight
const SCRIM := Color(15.0 / 255.0, 22.0 / 255.0, 27.0 / 255.0, 0.82)

## Hover fill for tiles that may carry DANGER text. #212C33 keeps Flare at 4.6:1.
const SURFACE_HOVER := Color("#212C33")
## Plate fill: Gunmetal at 82 % (BRAND.md §7.2).
const PLATE := Color(SURFACE, 0.82)
## 1 px light top edge of a stamped-steel plate.
const PLATE_EDGE := Color(TEXT, 0.10)

# --- World lighting (renderer / overlays) -----------------------------------
const WORLD_AMBIENT_NIGHT := Color("#2A3A63")
const WORLD_SODIUM_LAMP := Color("#FFB45A")
const WORLD_FIRE := Color("#FF7A1F")
const WORLD_MUZZLE := Color("#FFE7A3")

# --- Type scale (px at 1080p) -----------------------------------------------
const SIZE_XS := 11
const SIZE_SM := 13
const SIZE_BASE := 15
const SIZE_MD := 18
const SIZE_LG := 22
const SIZE_XL := 28
const SIZE_2XL := 36
const SIZE_3XL := 56
const SIZE_4XL := 88

# --- Space ------------------------------------------------------------------
const SPACE_1 := 2
const SPACE_2 := 4
const SPACE_3 := 8
const SPACE_4 := 12
const SPACE_5 := 16
const SPACE_6 := 24
const SPACE_7 := 32
const SPACE_8 := 48

const CHAMFER := 6
const RADIUS_SM := 2

# --- Motion (seconds) -------------------------------------------------------
const DUR_INSTANT := 0.08
const DUR_FAST := 0.14
const DUR_BASE := 0.22
const DUR_SLOW := 0.42
const DUR_PULSE := 1.6
