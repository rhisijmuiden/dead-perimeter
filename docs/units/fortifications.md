# Fortifications and Defensive Structures

> Content ideas for Dead Perimeter, fortifications branch. Status: **proposal**, nothing here is final or implemented.
> Builds on GDD §4.1 (noise), §5 (base building), §6 (defence), §6.1 (towers) and §10 (research tree).
> Modern military, realistic, no sci-fi. Generic names, no brands.

## 0. How to read this

**Design rules for this branch**

1. **Every structure has one clear job.** A fence stops, a tower sees or shoots, an obstacle slows. Nothing does everything.
2. **Upgrade in place.** Every wall, gate, tower and bunker has a next tier. Select, click *Upgrade*, builders rebuild it while it stays partly defended (GDD §5).
3. **Quiet vs. strong.** Stronger defences tend to be louder or brighter. The best base balances them; it should never be "just build the top tier everywhere".
4. **No micromanagement.** Crewed structures fill themselves from the job-slot priority (GDD §8). Ammo and power arrive automatically if the network reaches them.
5. **Guns need height (line of sight).** A wall blocks fire at ground level: a gun standing *behind* a wall is useless. Machine guns and heavier weapons go **in towers** (shooting over the wall) or **on top of walls** with a walkway (tier 4, 6, 7). Thick concrete walls (tier 7) are the end goal: the base sits behind them, the heavy guns sit on top. See §1.1.
6. **Readable at a glance.** Each tier has a distinct silhouette and colour so the player sees the state of the perimeter from zoomed-out view.

**Scales used below**

| Field | Meaning |
|---|---|
| **HP tier** | Durability against piling dead. `I` = flimsy (falls to a small group in minutes) → `VII` = fortress (a mega-horde needs a long time or explosives). Rough HP per 2 m segment: I 150 · II 300 · III 500 · IV 900 · V 1,400 · VI 2,200 · VII 3,500 |
| **Armour** | Damage reduction against the dead's attacks: `none`, `light`, `medium`, `heavy` |
| **Cost** | Materials (**M**) per 2 m segment or per building, plus crew (**C**), power (**P**, kW) and ammo use |
| **Build** | Build time with 2 builders: `fast` (< 10 s per segment), `medium`, `slow`, `very slow` |
| **Unlock** | Research node (RP) or Command Rank (CP requisition). Start = available at game start |
| **Noise** | 0 silent · 1 low · 2 medium · 3 high · 4 very high (feeds the Noise Level, GDD §4.1) |
| **Light** | Whether it emits light at night that attracts the dead |

Numbers are first-pass balancing values for the prototype, meant to be tuned.

---

## 1. Fence and wall tiers

The backbone of the base. Drawn as free lines (click-drag), auto-corners, auto-gates on roads. Any closed loop becomes a zone.

| Tier | Name | HP | Armour | Cost / 2 m | Build | Walkway | Unlock | Noise | Notes |
|---|---|---|---|---|---|---|---|---|---|
| 1 | Crowd-control barriers + barbed wire | I | none | 4 M | fast | no | Start | 0 | Grey steel event barriers, barbed wire twisted along the top. The dead push them over in a group. |
| 2 | Wooden stake fence | II | light | 8 M | fast | no | Research (cheap) | 0 | Sharpened logs angled outward; the dead take minor damage when pushing against it. |
| 3 | Chain-link + razor wire | III | light | 12 M | medium | no | Research | 0 | Guns can shoot **through** it (no line-of-sight block). Shakes and rattles when the dead hit it: good audio cue. |
| 4 | Wooden fortress wall (palisade) | IV | medium | 20 M | medium | yes | Research | 0 | Full log wall, 3.5 m, walkway on the inside. **Flammable**: incendiary or burning barriers next to it can set it alight. |
| 5 | Steel fencing (welded panels) | V | medium | 26 M | medium | no | Research | 0 | Welded steel sheet and I-beam posts, rust streaks. Fireproof. Guns shoot through gaps (reduced accuracy). |
| 6 | Concrete barriers (T-walls) | VI | heavy | 40 M | slow | yes (scaffold) | Research | 0 | Craned in, one block per segment. Scaffold walkway behind. **Dampens noise** from inside (−10% per loop, max −30%). |
| 7 | Reinforced concrete wall | VII | heavy | 60 M | very slow | yes, wide | Research (late) | 0 | Poured wall with parapet, room for two guards side by side and mounted weapons. Dampens noise (−15% per loop). |

**Wall add-ons** (bought per segment, shown as small visual extras):

| Add-on | Effect | Cost | Unlock |
|---|---|---|---|
| Razor wire topping | Dead climbing over a pile take damage, climb slower | 3 M | Razor-wire coils |
| Sandbag parapet | +25% protection for guards on the walkway | 4 M | Wooden fortress wall |
| Firing slits | Guards behind the wall can fire without a walkway (tiers 5–7) | 6 M | Steel fencing |
| Camo netting | Hides the section from distant light/vision; −light radius of anything on it | 5 M | Camouflage netting |
| Fire-resistant cladding | Wooden walls no longer catch fire | 8 M | Fire-resistant materials |
| Noise-dampening earth berm | Outside slope of earth against a wall: +1 HP tier, −20% noise through it, the dead walk up slower | 15 M | Noise-dampening berms (late) |

**Behaviour notes**
- The dead damage walls by **pressure**: the more bodies against a section, the faster it loses HP. A pile can form against high walls; at enough height the dead start climbing over (razor topping and burnable barriers counter this).
- A section at 0 HP becomes a **breach** (visible rubble gap). The zone is marked *breached*, production inside stops (GDD §9).
- Damaged sections show visual states at 75 / 50 / 25%: bent panels, splintered logs, cracked concrete with exposed rebar.

### 1.1 Line of sight and gun placement (rule)

The prototype placed MGs at ground level behind walls. That is wrong and will change (Reinder, 2026-12-13).

| Wall tier | Height | Can guns fire over it from the ground? | Where guns go |
|---|---|---|---|
| 1–3, 5 (barriers, stakes, chain-link, steel panels) | ~1.2–2.5 m | Chain-link and steel panels: **through** it (steel: −25% accuracy). Barriers/stakes: over it | Ground positions are allowed, but towers are better |
| 4 Wooden fortress wall | 3.5 m | **No**, blocks fire | Walkway (MG nest, rifle), or towers |
| 6 Concrete T-walls | 3.6 m | **No** | Scaffold walkway (MG nest), or towers |
| 7 Reinforced concrete wall | 5 m | **No** | Wide walkway: MG nests, heavy MG, **CIWS minigun** on top |

- The build tool **refuses** to place a ground gun position where a solid wall blocks its arc, and shows the blocked arc in red.
- Towers are always taller than the highest wall tier next to them; they always see and shoot over walls.
- Units on a walkway or in a tower get a height bonus: +15% range, +10% accuracy.
- Ground-level positions (rifle position, pillbox) are meant for **in front of** the wall or behind see-through fences only.

---

## 2. Gates

Roads need gates; vehicles need roads. Gates are always the weakest point, by design.

| Tier | Name | HP | Open/close | Cost | Unlock | Noise | Visual notes |
|---|---|---|---|---|---|---|---|
| 1 | Barrier gate (swing pole + barbed wire) | I | instant | 10 M | Start | 0 | Red-white boom barrier with a coil of wire hung under it. |
| 2 | Wooden double gate | III | 3 s | 30 M | Wooden fortress wall | 1 | Heavy log doors, crossbar. Creaks. |
| 3 | Chain-link sliding gate | III | 4 s | 30 M | Chain-link | 1 | Motor rail, needs a little power (0.5 kW), manual if power is out (slower). |
| 4 | Steel sliding gate | V | 5 s | 60 M | Steel fencing | 2 | Motorised, 1 kW. Warning light while moving (brief light at night). |
| 5 | Armoured blast gate | VII | 8 s | 120 M | Reinforced concrete wall | 2 | Thick steel, hydraulic, 2 kW. Fits tanks. |

**Gate features**
- **Auto-close at dusk / when the dead approach** (toggle per gate, GDD §5).
- **Sally port** (research *Opening gates*): small personnel door next to the main gate so infantry can sortie without opening the big gate.
- **Gatehouse** (upgrade, wall tier ≥ 4): two small towers flanking the gate with a covered walkway on top; holds 2 riflemen or 1 MG. +1 HP tier for the gate.
- **Double gate / airlock** (layout tip, no special building): two gates with a short walled box between them. Vehicles enter, gate 1 closes, gate 2 opens. Shown in the tutorial as a recommended pattern.
- **Bridge gate** (river chokepoint): any gate built on a bridge end gets +1 HP tier because the dead can only press from one narrow side.

---

## 3. Obstacles

Cheap, no crew, no ammo. They do not stop the dead; they **slow, funnel and bunch** them so the guns can work. All silent.

| Obstacle | Function | HP | Cost | Build | Unlock | Visual notes |
|---|---|---|---|---|---|---|
| Barbed-wire line (low) | −30% speed while crossing, light damage | I | 2 M / 4 m | fast | Start | Low wire strung on stakes. |
| Razor-wire coils (concertina) | −50% speed, damage over time, the dead get tangled (stuck 2–5 s) | II | 4 M / 4 m | fast | Research (early) | Rolled out in long lines, glints in searchlight. Can be stacked in a triple coil (pyramid) for +HP. |
| Spike strips / stake field | Damage + −40% speed in an area | II | 6 M / 4×4 m | fast | Start | Field of sharpened stakes angled outward. |
| Czech hedgehogs | Blocks movement fully in its cell, the dead walk around: **funnels** them | IV | 10 M each | medium | Tank traps & hedgehogs | Welded crossed I-beams. |
| Tank traps (concrete dragon's teeth) | Like hedgehogs, sturdier; build rows to make lanes | V | 14 M each | medium | Tank traps & hedgehogs | Concrete pyramids, moss and graffiti. |
| Trench / ditch | The dead fall in and must climb out: −70% speed, groups bunch up | — (terrain) | 8 M / 4 m | slow | Research | Dug earth, wooden revetment. |
| Flooded ditch | Next to a river only. The dead can't swim, so it acts as a wall that never breaks, but takes long to dig | — | 25 M / 4 m | very slow | Late research | Muddy water, reeds. |
| Burnable barrier | Logs and tyres soaked in fuel. Ignite on command (or auto when X dead are on it): burns 60 s, heavy damage, **black smoke**, then burns out | I | 6 M + 2 fuel | fast | Fire research | Big fire is very bright at night: draws more dead. Classic trade-off. |
| Claymore field | Directional mines, one-shot, triggered automatically; huge damage in a cone | — | 10 M + 4 ammo | fast | Claymore fields | Loud (4) on trigger. Auto re-arm by builders after the night. |
| Car wreck barricade | Pushed-over wrecks found on the map. Free block (IV) but can't be placed: you drag existing wrecks with a vehicle | IV | 0 | — | Start | Burnt-out cars, flat tyres. Encourages using the map. |

**Light and sound tips for the player (tooltip text)**
- Obstacles are silent: put them where you want the dead to *wait*, right in front of your guns.
- Fire draws the dead from far. Use burnable barriers when the horde is already at your wall, not before.

---

## 4. Towers

Separate buildings, one function each, all upgradeable in place (GDD §6.1). Towers built on hills get +20% range.

### 4.1 Overview

| Tower | Job | HP | Crew | Power | Ammo | Noise | Light | Unlock |
|---|---|---|---|---|---|---|---|---|
| Watchtower | Vision, spotting for artillery | III | 1 | — | — | 0 | — | Research (early) |
| Searchlight tower | Lights an area at night, doubles hit chance in its beam | III | 0 (auto) or 1 (manual aim) | 3 kW | — | 0 | **yes, strong** | Research |
| Sniper tower | Long range, slow, picks off stragglers and lone walkers | III | 1–2 | — | low | 1 (suppressed: 0) | — | Research |
| MG tower | Short–medium range, high damage, crowd killer | IV | 2 | — | high | 3 | muzzle flash | Research |
| Heavy MG tower | Like MG tower, heavier, penetrates rows of dead | V | 2 | — | very high | 3 | muzzle flash | Research |
| Autocannon emplacement | Very high damage, explosive rounds, area hits | VI | 2 | 2 kW (traverse) | very high | 4 | bright flash | Research (late) |
| CIWS minigun (rotary cannon) | Automatic wall of fire on an approaching horde; on a tower or on a tier 7 wall | VI | 0 (automatic) or 1 | 8 kW | extreme | 4+ (loudest defence) | huge flash, tracer stream | Research (late) + Command Rank |
| Radio mast | Extends artillery/recon communication range, attracts survivors | II | 0 | 1 kW | — | 0 | red aviation light (toggle) | Research |
| Radar station | Scans an area: vehicles, later people and the dead | IV | 1 | 4–12 kW | — | 1 (hum) | — | Research (recon branch) |
| Siren tower | Deliberately loud; lures hordes to a decoy point | II | 0 | 2 kW | — | 4 (by design) | — | Research (late) |

### 4.2 Tower details

**Watchtower**
- *Function:* vision 120 m (night 40 m without light). Spots hordes earlier, counts as a **spotter** for mortars and howitzers (GDD §6.2). Gives early warning: the HUD shows an arrow for approaching groups.
- *Tiers:* I wooden ladder tower (120 m) → II steel lattice tower with roof (160 m, binoculars) → III concrete observation post with thermal optics (220 m, sees in the dark).
- *Cost:* 25 / 45 / 80 M.
- *Visual:* wooden platform with corrugated roof, guard silhouette with binoculars, small flag. Tier III gets a slit window and a camouflage-painted concrete box.

**Searchlight tower**
- *Function:* a beam that sweeps (auto) or locks on a point (manual / linked to an MG tower). Inside the beam the dead are visible and guns get **double hit chance** at night.
- *Trade-off:* the beam is visible from far: it raises the light-attraction around the base. Toggle *Only during attack* to keep it off until the dead are close.
- *Tiers:* I single lamp (60 m beam) → II twin lamps, wider beam (90 m) → III high-power xenon with remote link: auto-tracks the largest group (130 m).
- *Cost:* 30 / 50 / 85 M, power 3 / 5 / 8 kW.
- *Visual:* lamp on a steel frame, volumetric beam with dust and moths, fog makes it glow. Key showpiece for night screenshots.

**Sniper tower**
- *Function:* range 250 m, slow fire, high per-shot damage, prioritises lone walkers and the front runners of a horde (so the rest don't get pulled faster). Very low ammo use.
- *Tiers:* I tall wooden hide with camo net → II steel tower, 2 snipers → III concrete tower with suppressed rifles (research *Silencers*): noise drops to 0.
- *Cost:* 35 / 60 / 100 M.
- *Visual:* narrow tall tower, camouflage netting, ghillie-wrapped figure, small muzzle flash only. A thin tracer line at night.

**MG tower**
- *Function:* range 90 m, high rate of fire, sweeps the arc in front. The main crowd killer of the mid game. Loud while firing.
- *Tiers:* I sandbagged wooden platform with a medium MG → II steel tower with gun shield → III concrete tower with twin MGs.
- *Cost:* 40 / 70 / 110 M, ammo use high.
- *Visual:* brass casings piling up below, barrel heats and glows after long bursts, tracers every fifth round. **Gun always fires where the barrel points** (Reinder detail).

**Heavy MG tower**
- *Function:* range 120 m, rounds penetrate up to 3 dead in a line: ideal at the end of a funnel or corridor.
- *Tiers:* I heavy MG on a steel tower → II armoured cupola, 360° traverse.
- *Cost:* 80 / 130 M.
- *Visual:* thick barrel with a big muzzle brake, heavier screen shake and dust kicked up on impact.

**Autocannon emplacement**
- *Function:* range 150 m, explosive rounds with small splash, wrecks big clumps. Very loud. The late "this wall will hold" structure.
- *Tiers:* I single autocannon on a concrete mount → II twin autocannon with powered traverse.
- *Cost:* 150 / 220 M, power 2 kW, ammo use very high.
- *Visual:* thudding muzzle flashes, small explosions and dirt fountains in the crowd, spent casings the size of a hand.

**CIWS minigun (rotary cannon)**
- *Inspired by:* naval close-in weapon systems (a radar-guided multi-barrel rotary cannon, normally used against aircraft and missiles) and their land-based counter-rocket versions. Generic name in game, no brand.
- *Function:* fully automatic. Its own small search radar locks onto the densest approaching group and fires a solid stream of rounds: a **mega barrage** that mows down whole lanes of the dead. Range 200 m, 360° traverse, very short spin-up (1 s) with the iconic whine before firing.
- *Placement:* only on a **tower base** or on top of a **reinforced concrete wall** (tier 7). Never at ground level.
- *Activation modes* (per gun, no micromanagement):
  - **Auto**: fires as soon as a horde enters range (default).
  - **Horde alert**: stays silent and only arms when a horde is marked as incoming (watchtower/radar warning), then fires at everything in range.
  - **Last line**: only fires when a wall section within range drops below 50% HP.
  - **Hold**: off, to keep the noise down.
- *Trade-off:* the loudest defence in the game (noise 4, very large radius) and it eats ammo at an extreme rate (one long burst empties an armoury fast). Strong enough that it should feel like a reward, not the default. It overheats after ~8 s of continuous fire and needs 5 s to cool down: two CIWS covering each other is the ideal setup.
- *Tiers:* I single CIWS, manual reload by crew → II linked ammo feed from a nearby armoury, faster cooling → III paired with the radar network: engages hordes the radar has spotted as soon as they come in range, even outside the CIWS's own sensor.
- *Cost:* 250 / 350 / 450 M, power 8 kW. Unlock: research *CIWS integration* (after autocannon) **and** Command Rank 6, or requisition a prefab unit from High Command as a one-off (high CP cost, delivered by cargo heli).
- *Visual:* white-grey dome housing the radar on top, rotating barrel cluster underneath, huge flame from the muzzle, a continuous red tracer stream at night, a waterfall of brass casings, barrel glowing orange when it overheats, dense smoke hanging around it after a long burst. Ground in front kicks up as a line of dust and debris. Sound: rising electric whine, then a deep continuous *brrrrt*.

**Radio mast**
- *Function:* extends the radius in which artillery and recon teams can be used (+300 m per tier). Every night there's a small chance a survivor group hears the base and comes.
- *Tiers:* I guyed lattice mast → II tall mast with repeater → III long-range relay (links outposts).
- *Cost:* 30 / 55 / 90 M, power 1 / 2 / 3 kW.
- *Visual:* thin mast with guy wires, blinking red light (optional: turning it off = less light).

**Radar station**
- *Function:* scans a radius (GDD §7.1): first vehicles, after research people and the dead. Mega-hordes in range appear on the map.
- *Tiers:* I 600 m → II 1,000 m → III 1,600 m. Power 4 / 8 / 12 kW.
- *Cost:* 90 / 150 / 230 M.
- *Visual:* rotating dish on a short tower, container with cables and an aircon unit. Low electric hum.

**Siren tower**
- *Function:* placed away from the base (or at an outpost). Activate to pull nearby hordes towards it for 60 s; noise 4 in a big radius. Cooldown 3 min.
- *Use:* drag a horde away from a breach, pull it into an artillery kill zone, or past a minefield.
- *Cost:* 40 M, power 2 kW (or battery). One tier, upgrade gives a remote trigger from the HQ.
- *Visual:* old air-raid siren horns on a pole, rust, a small battery box. Visible sound waves (subtle) when active.

---

## 5. Bunkers and emplacements

Ground-level positions, often built **into** or **just in front of** a wall. Harder to destroy than towers, shorter view.

| Structure | Function | HP | Crew | Ammo | Noise | Unlock | Visual notes |
|---|---|---|---|---|---|---|---|
| Rifle position | 2 riflemen behind sandbags, cheap early defence. Ground level: only in front of walls or behind see-through fences (§1.1) | II | 2 | low | 2 | Start | Ring of sandbags, ammo box. |
| MG nest (wall-mounted) | MG on a walkway, uses the wall's protection. Only on walls with a walkway (tier 4, 6, 7) | wall + I | 2 | high | 3 | MG nest | Sandbag horseshoe on the parapet. |
| Pillbox | Small concrete bunker with three firing slits, 1 MG. Built **in front of** or **into** the wall line, never behind it | V | 2 | high | 3 | Research | Hexagonal, moss, firing slits glowing with muzzle flash at night. |
| Command bunker | Gives nearby defences +10% accuracy and faster repair; survives breaches as a last stand point | VI | 1 | — | 0 | Research | Half-buried, antenna, sandbags. |
| Flamethrower bunker | Short range (25 m) cone of fire; the dead keep burning, **black smoke**, fire can spread to grass/wood | V | 1 | fuel | 2 | Research | Low bunker with a nozzle; sets wooden walls alight if built next to them without fire cladding. |
| Mortar pit | Indirect fire, needs a spotter, min. range 150 m | III | 2 | medium | 4 per shot | Research | Sandbag circle, shell crates, crew animations. |
| Underground shelter | Survivors hide during a breach; no combat. Keeps non-combat survivors safe | VI | 0 | — | 0 | Research | Hatch in the ground with a vent pipe. |

---

## 6. Fortification support buildings

Not walls or guns, but they make the fortress work.

| Building | Function | Cost | Unlock |
|---|---|---|---|
| Builders' yard | Home of builders; more builders = faster repair and upgrade. Repair radius shown as a ring | 30 M | Start |
| Armoury (forward ammo point) | Local ammo storage so towers in a far ring resupply faster | 40 M | MG nest |
| Floodlight pole | Small static light (20 m), cheap. Same light trade-off as searchlights | 6 M, 0.5 kW | Searchlight tower |
| Watch post (ground) | Tiny cheap spotter, 60 m view, no tower | 8 M | Start |
| Earth berm | Earth mound, can't be shot through, dampens noise. Can be built standalone | 10 M / 4 m | Noise-dampening berms |

---

## 7. Research path (suggested order)

Matches GDD §10; this adds the towers/bunkers to the fortification line.

```
Start: crowd barriers + barbed wire, barrier gate, rifle position, spike strips, watch post, car-wreck barricades
  → Razor-wire coils
  → Wooden stake fence → Watchtower
  → Chain-link + razor wire → MG nest / MG tower
  → Tank traps & hedgehogs → Trench
  → Wooden fortress wall + walkways → Opening gates (sally port, gatehouse) → Searchlight tower
  → Steel fencing → Steel sliding gate → Sniper tower → Pillbox
  → Concrete barriers (T-walls) → Heavy MG tower → Mortar pit → Flamethrower bunker
  → Reinforced concrete wall → Armoured blast gate → Command bunker → Claymore fields
  → Autocannon emplacement → CIWS integration (+ Command Rank 6) → Fire-resistant materials → Noise-dampening berms → Flooded ditch → Siren tower
```

Radar, radio mast and outposts sit in the recon branch; they are listed here because they are towers.

**Command Rank unlocks (requisition, not research):** some items can also be **requisitioned** from High Command before they are researched, as a one-off at a higher CP cost: prefab pillbox (drop by heli), T-wall pack (10 segments by truck), prefab searchlight tower. Lets a good player skip ahead without grinding.

---

## 8. Noise and light summary

| Structure | Noise | Light at night | Mitigation |
|---|---|---|---|
| All walls, fences, obstacles | 0 | — | Concrete and berms dampen noise from inside |
| Construction / upgrade work | 2 (daytime) | work lights if done at night (attracts) | Build during the day |
| Rifle position | 2 | muzzle flash | — |
| MG nest / MG tower | 3 | muzzle flash, tracers | Fire only when the dead are in range (default) |
| Heavy MG / autocannon | 3–4 | strong flashes | Put them in inner rings so walls dampen them |
| CIWS minigun | 4+ (loudest defence, very large radius) | huge flash, tracer stream | *Horde alert* or *Last line* mode keeps it silent until needed |
| Sniper tower | 1 → 0 with silencers | tiny flash | Silencers research |
| Searchlight tower | 0 | strong, far | *Only during attack* toggle, camo netting |
| Floodlight pole | 0 | small | Same toggle |
| Radar station | 1 | — | — |
| Siren tower | 4 (on purpose) | — | Use far from the base |
| Burnable barrier | 1 (crackle) | very strong + black smoke | Ignite late |
| Claymore | 4 (spike) | flash | — |
| Flamethrower bunker | 2 | strong fire light | — |

---

## 9. Visual direction (for art)

- **Material honesty:** everything looks improvised-then-professionalised. Early tiers are scavenged (event barriers, pallets, wire), mid tiers are army-issue (chain-link, steel, sandbags), late tiers are engineering (poured concrete, blast gates).
- **Wear and story:** rust streaks, mud splashes up to knee height on the outside of walls (where the dead press), handwritten spray-paint marks ("ZONE B", tally marks of nights survived).
- **Damage states:** 4 states per structure (100 / 75 / 50 / 25%) plus breach rubble. Fire leaves scorch marks and black smoke that thins out as it burns out.
- **Night readability:** walls get a faint outline in the house-style Sodium colour (#F2A33A) when selected; breached sections pulse in Flare (#F2664D).
- **Silhouettes:** every tower type must be recognisable from max zoom: watchtower = roof + ladder, searchlight = lamp head, sniper = tall and narrow with net, MG = squat with sandbags, radar = dish, radio = thin mast, siren = horns.

---

## 10. Open ideas (for later, not decided)

- Wall **paint/decals** as a cosmetic reward per rank.
- **Electrified fence** as a late, power-hungry steel fence upgrade (realistic: high-voltage livestock/perimeter fence). Draws a lot of power and hums (noise 1).
- **Booby-trapped houses** on the map to thin a horde passing through a village.
- **Drawbridge** over a dug moat or river gap as a special gate type.
