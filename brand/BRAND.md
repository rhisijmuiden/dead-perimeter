# Dead Perimeter: brand guide

Version 1.0, December 2026. Visual reference: `brand/brand-sheet.html`. In-game mockup: `docs/mockup/index.html`.
Tokens: `brand/tokens.json` (source of truth) and `brand/tokens.css` (same values as CSS custom properties).

---

## 1. Name and tagline

- **Name:** Dead Perimeter. Always two words, title case in running text. The logo sets it in capitals; text does not.
- **Tagline:** *Every wall buys another night.*
  It sums up the game: you build to survive until dawn, and each layer of defence is time bought.
- **One-line pitch:** An isometric base-defence game about holding ground after the collapse. Build fences, then walls, then a keep inside the walls, and keep the noise down, because noise brings more of them.

## 2. Brand personality

| We are | We are not |
|---|---|
| Grounded: real kit, real logistics (fuel, ammo, power, food) | Sci-fi: no lasers, Tesla coils, plasma, neon |
| Grim but humane: people are worth protecting | Gory for its own sake |
| Calm under pressure, like a good officer on the radio | Shouty, hype-driven |
| Detailed and readable, like a field manual | Cluttered, decorative |
| Night-first: the game lives in the dark | A daytime cartoon |

Reference points: modern military (generic NATO-style kit, no real brands or unit insignia), sodium floodlights, stencilled crate markings, field radios. Zombies are classic slow walkers, sometimes jogging. No special types.

## 3. Logo

**Files:** `brand/logo.svg` (primary lockup), `brand/logo-mark.svg` (emblem on a Blackout plate, app icon).

**Concept: the floor plan.** The emblem is a Dead Perimeter base seen from above, drawn as nested diamonds (the same 2:1 isometric angle the camera uses, flattened to plan view):

1. **Outer ring (Bone):** the perimeter fence, broken on the south-east side by its gate.
2. **Inner ring (Sodium):** the keep, with its gate on the south-west side. The gates are **staggered**: a horde that breaks through the outer gate has to cross the buffer zone to reach the inner one. That is the first real lesson of the game, so it is the mark.
3. **Centre square (Bone):** the command post, the player.

Sodium orange is the floodlight colour: the keep is the lit, defended heart of the base.

**Wordmark:** Big Shoulders Stencil 800, outlined to paths (no font needed). DEAD is set to the same width as PERIMETER, like stencilled crate markings, so the two lines make a solid block.

**Usage rules**
- Clear space on every side: the height of the counter of the D (roughly 1/6 of the lockup height).
- Minimum size: lockup 160 px wide on screen; emblem 16 px (app icon tested at 16, 32, 64, 128 px).
- On dark backgrounds use the files as they are. On Concrete or light backgrounds swap Bone `#E4DFD1` for Ink `#141B20`; Sodium stays.
- Do not: recolour the keep, rotate the emblem, add a glow, bevel or texture, put it on a busy screenshot without a scrim, set the wordmark in another font, or stack the tagline inside the lockup.

## 4. Colour

Colour means **state, not decoration**. The neutral blues and steels carry the screen; the four signal colours are used only when they mean something.

### Night theme (in-game, default)

| Token | Name | Hex | Role | Contrast |
|---|---|---|---|---|
| `night.bg` | Blackout | `#0F161B` | Screens, menus, page background | – |
| `night.surface` | Gunmetal | `#1B252C` | HUD plates and cards (82% alpha over the world) | – |
| `night.surface-raised` | Steel | `#2B3840` | Hover, raised plates, empty meters | – |
| `night.line` | – | `#3A4A53` | Panel edges, dividers | – |
| `night.text` | Bone | `#E4DFD1` | Primary text | 13.7:1 on bg, 11.7:1 on surface |
| `night.text-muted` | Ash | `#98A2A3` | Labels, secondary text | 7.0:1 on bg, 6.0:1 on surface |
| `night.accent` | Sodium | `#F2A33A` | Selection, active tab, primary action | 7.5:1 on surface; Blackout text on Sodium 8.8:1 |
| `night.danger` | Flare | `#F2664D` | Horde, breach, critical stock | 5.9:1 on bg, 5.0:1 on surface. **Fails on Steel (3.9:1); never place it there** |
| `night.ok` | Drab | `#9DAA6A` | Healthy, friendly, income, complete | 6.2:1 on surface |
| `night.info` | Moonlight | `#86AECB` | Neutral info, night cycle, High Command orders | 6.6:1 on surface |

All text pairs above pass WCAG 2.x AA for normal text (4.5:1). Never rely on colour alone: alerts have an icon and a title, meters have numbers, deltas have a + or − sign.

### Concrete theme (launcher, website, print)

| Token | Name | Hex | Contrast on `#D5D9D6` |
|---|---|---|---|
| `concrete.bg` | Concrete | `#D5D9D6` | – |
| `concrete.surface` | Paper | `#ECEEEC` | – |
| `concrete.text` | Ink | `#141B20` | 12.2:1 |
| `concrete.text-muted` | – | `#4A5559` | 5.4:1 |
| `concrete.accent` | Sodium deep | `#7A4800` | 5.4:1 (links, text) |
| `concrete.accent-fill` | Sodium | `#F2A33A` | button fill, always with Ink text |
| `concrete.danger` | Flare deep | `#A33220` | 4.9:1 |
| `concrete.ok` | Drab deep | `#4F5A2A` | 5.2:1 |
| `concrete.info` | Moon deep | `#2F5E80` | 4.9:1 |

### World lighting (for the renderer, not UI)

Night ambient multiply `#2A3A63`, sodium lamp `#FFB45A`, fire `#FF7A1F`, muzzle flash `#FFE7A3`, aviation red `#FF3B2F`. Lights are warm, the night is cool blue, and that contrast does most of the mood work. Avoid green night-vision tints and any saturated cyan or magenta.

## 5. Typography

All three families are **SIL Open Font License 1.1**: free for commercial use and allowed to be bundled in the game. Download the TTFs from Google Fonts and ship them in `res://fonts/` together with each `OFL.txt`.

| Role | Family | Weights | Use |
|---|---|---|---|
| Display | **Big Shoulders Stencil** | 700, 800 | Logo, screen titles, unit and building names, the night counter. Never below 22 px. Never for paragraphs. |
| HUD | **Barlow Condensed** | 500, 600, 700 | All numbers (tabular figures, `tnum`), labels, buttons, tabs, alerts |
| Body | **Barlow** | 400, 500, 600 | Tooltips, briefings, research descriptions, website text |

**Scale** (ratio ~1.25, at 1080p; the HUD scales with resolution): 11 / 13 / 15 / 18 / 22 / 28 / 36 / 56 / 88 px.

**Rules**
- Sentence case everywhere ("Hold fire", not "HOLD FIRE"). The stencil face has its own presence; it does not need capitals or tracking.
- Numbers always use tabular figures so counters don't jitter.
- Minimum text size in the HUD is 12 px at 1080p. Values the player watches (ammo, resources, timers) are 18 px or more.
- Godot: use `FontVariation` to turn on `tnum` for Barlow Condensed. Use MSDF font rendering so HUD text stays sharp at every UI scale.

## 6. Iconography

- 24 px grid, 2 px stroke, **square caps, mitred joins**, no fills, no gradients. Think stencilled crate markings, not app icons.
- One colour, inherited from state: Ash at rest, Bone when active or hovered, Sodium when selected, Flare when that resource or unit is critical.
- Silhouettes come from real objects: wheat, a jerrycan, cartridges, a pylon, a helmet, binoculars. No sci-fi symbols, no skulls on standard UI. The horde gets the warning triangle.
- Build-menu art (48 px) uses the same language with a 1.6 px stroke and a slight isometric angle where it helps.
- The current set (in the sprite at the top of `docs/mockup/index.html`): food, water, power, scrap, ammo, fuel, survivors, night, walls, defense, artillery, production, power grid, units, research, recon, horde, noise, air/helicopter, reload, hold, upgrade, locked, menu.

## 7. UI principles (HUD and menus)

1. **The world is the hero.** The HUD lives on the edges of the screen: top bar, left column (alerts, selection), top right (minimap), bottom centre (build bar). The middle of the screen stays clear for the fight.
2. **Stamped steel, not glass.** Plates are Gunmetal at 82% with a light backdrop blur, a 1 px light top edge and a **6 px chamfer** on the top-left and bottom-right corners. No rounded cards, no gradient washes. Radius is 2 px at most, and only on small chips and keys.
3. **Readable at night.** Text always sits on a plate, never straight on the 3D world. Keep the contrast ratios above. Give a HUD scale setting (75 to 150%) and a colour-blind safe mode (Flare becomes `#FF8A3D` with a stripe pattern on meters).
4. **Diegetic where it helps.** Things that belong to the world are drawn in the world: selection diamonds, fields of fire, recon markers, horde estimates. They use the same signal colours as the HUD.
5. **One alarm at a time.** Only the most urgent alert pulses (max one element). Flare red is reserved for the horde and real danger so that it always means "look now". Alert order: danger (Flare), intel (Sodium), orders (Moonlight).
6. **Numbers first.** Every alert leads with what and how many ("212 walkers"), then where, then a countdown.
7. **Noise is visible.** The noise meter is always in the top bar: 16 segments, Drab → Sodium → Flare, with the horde threat level written out in words.
8. **Bilingual.** Every string exists in English and Dutch from day one. Allow about 35% extra width for Dutch (for example "Sluipschuttertoren"). Numbers follow the locale: 1,240 (EN) vs 1.240 (NL).
9. **Motion with a purpose.** 80 ms press, 140 ms hover, 220 ms panel, 420 ms alert slide-in, ease-out. Respect "reduce motion": no pulses, no slides.

## 8. Voice and tone

Radio traffic from a tired officer who knows what they are doing. Short, factual, numbers first, calm even when it is bad.

| Do | Don't |
|---|---|
| Horde approaching from the north. 212 walkers. | DANGER!!! THE UNDEAD ARE COMING!!! |
| Fuel runs out in 6 hours. | Oops, you're out of fuel! |
| Recon: horde of 1,200 spotted NE. Artillery in range. | Massive zombie army detected!! |
| High Command: supply drop inbound. | Loot crate incoming! |
| Opperbevel: bevoorrading onderweg. | (English-only strings) |

- Use "walkers" (NL: "lopers") for the dead in the UI; "zombie" is fine in marketing.
- Buttons are verbs that say exactly what happens: "Reload", "Hold fire", "Upgrade". The confirmation uses the same word ("Reloaded").
- Errors say what is wrong and how to fix it: "Not enough scrap. Need 40 more." No apologies, no jokes.
- Rank and command language (Captain / Kapitein, command points / CP) is used for the player's own role. No real-world unit names or insignia.

## 9. Do's and don'ts

**Do**
- Light scenes with warm sodium and fire against a cool blue night.
- Keep kit generic and believable: Humvee-like trucks, APCs, howitzers, sandbags, crowd-control barriers, concertina wire, timber palisades, concrete jersey barriers.
- Use the signal colours only for state.
- Test every screen at night brightness, at 1080p and 4K, in EN and NL.

**Don't**
- Lasers, energy shields, Tesla coils, holograms, neon, cyberpunk glows.
- Real brands, vehicle makes, flags or unit insignia.
- Blood splatter as UI decoration, skulls on standard buttons.
- Green night-vision filters over the whole screen.
- All-caps paragraphs, more than one pulsing element, Flare on Steel.
