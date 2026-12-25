# Dead Perimeter: Artillery and Fire Support

> Status: **design**, updated 2026-12-24 to match the game on the `test` branch. §0 lists what is built and what is not. Everything not marked as built is a plan with starting values, not final balance.
> Builds on GDD §6.2 (Artillery), §7.1 (Recon), §7.5 (Command Points) and §4.1 (Noise). The exact contract of the built parts is in `docs/ARCHITECTURE.md` ("Artillery: mortar pit and howitzer"); where the two differ, that contract wins.
> Scale: the map is **768 × 768 m**. Ranges are in game metres on that map, compressed from real life but in a believable order (mortar short, howitzer long).

## 0. What is in the game

| Part | State |
|---|---|
| Mortar pit (81 mm), howitzer (155 mm), HE shells | **Built** (PR 31) |
| Player-called fire missions of 1 / 3 / 6 rounds per gun on spotted targets, cease fire | **Built** |
| Fog of war and spotting by everything that sees, plus radar and sensor contacts | **Built** |
| Calibre-based impacts, craters, muzzle blasts, incoming shell streaks | **Built** (PR 52), looks only |
| MLRS (area salvo and precision strike) | **Built** |
| Illumination shells (light up or lure) | **Built** |
| Overwatch, airburst, incendiary, precision howitzer shell, pre-registered targets | Not built |
| Light and heavy mortar, light howitzer, self-propelled howitzer, 203 mm | Not built |
| Observation posts, recon bivouac, Fire Direction Centre, spotter link range, drone patrols that shadow a horde | Not built |
| Trees felled by shells | Looks only: trees tip over on screen but still count as forest. Only the jet bombs really fell trees |

**Unlocking.** The game has no Command Ranks. A gun or vehicle unlocks through **research** (RP) and is then built with materials or ordered with Command Points (CP). Where this document names a rank, read it as the order in which things should become available. The *command rating* in the game (0 to 20) is something else: it only speeds up supplies and arrivals.

**CP scale.** A night pays 10 + 5 × night number, +5 without a breach, and 0.2 per kill. For comparison: rifle squad 40, attack helicopter 150, main battle tank 400, Spectre gunship 400. CP prices below use this scale.

## 1. Role in the game

Artillery is how you kill the dead **before they reach the wall**. Walls and MGs hold the line; artillery thins a horde on the road in, breaks up a roaming mega-horde, or burns a forest edge they are coming through.

Design rules:

1. **No spotter, no shot.** The target must be in sight of something of yours (wall, tower, soldier, vehicle, helicopter, drone, aerostat) or lie on a current contact (radar, motion sensor, last seen). You cannot fire blind into fog of war.
2. **Never close combat.** Every gun has a minimum range; the target marker shows the dead zone as a red ring around the gun.
3. **Loud is a price.** Every barrage is an explosion spike on the Noise meter. Firing at a horde across the map also tells *every other* horde where your guns are.
4. **The player calls the fire.** Artillery never fires on its own by default: you pick a target, a shell type and a size (1 round / short burst / full barrage) and the battery does the rest. Automatic fire only happens in **Overwatch mode**, which you switch on per battery and per area (see §6).
5. **Realistic and modern.** Real-world weapon families, generic names (no brand or model names in game), no sci-fi.

## 2. Weapon overview

| # | System | Type | Min range | Max range | Rate of fire | Crew | Noise per salvo | Unlock (research) | State |
|---|---|---|---|---|---|---|---|---|---|
| 1 | Light mortar team (60 mm) | Infantry team, mobile | 20 m | 200 m | Fast | 2 | Medium | `mortar_pit` | Plan |
| 2 | Mortar pit (81 mm) | Fixed emplacement, 2×2 cells | 30 m | 300 m | 1 per 4 s (6 s with 1 crew) | 2 | High | `mortar_pit` | **Built** |
| 3 | Heavy mortar (120 mm) | Towed or on APC | 40 m | 450 m | Medium | 3 | High | after `mortar_pit` | Plan |
| 4 | Light howitzer (105 mm) | Towed, can be airlifted | 80 m | 600 m | Medium | 3 | Very high | `howitzer` | Plan |
| 5 | Howitzer (155 mm) | Fixed gun, 3×3 cells | 100 m | 1,100 m (whole map) | 1 per 10 / 13 / 18 s with 3 / 2 / 1 crew | 3 | Very high | `howitzer` | **Built** |
| 6 | Self-propelled howitzer (155 mm) | Tracked vehicle | 100 m | 1,100 m (whole map) | Medium (burst) | 4 | Very high, plus engine | `howitzer` + `heavy_armour` | Plan |
| 7 | Heavy artillery (203 mm) | Fortified emplacement | 200 m | Whole map | Very slow | 4 | Extreme | after `howitzer` | Plan |
| 8 | Rocket artillery (MLRS, 12 tubes) | Launcher vehicle | 200 m | Whole map | One huge salvo, long reload | 3 | Extreme | `mlrs`, after `howitzer` + `heavy_armour` | **Built** |

The howitzer already reaches the whole map, so heavier guns must earn their place with a bigger effect, not with range.

Friendly fire (GDD decision): only **heavy artillery (7)** and **rocket artillery (8)** can damage your own walls and buildings when aimed too close. The target marker turns orange with a warning. Mortars and howitzers never hit your own people, vehicles or buildings (built this way). Note for the build: the bomb and jet orders work differently, they are *refused* when anything of yours is in the blast.

## 3. Units in detail

### 3.1 Light mortar team (60 mm)
- **Role:** the first artillery you get. A two-man team that walks with a squad or sits in a tower and lobs shells onto the road in front of the gate.
- **Strength:** cheap, quick to set up (10 s), can be moved. Good against small day hordes and stragglers in buffer zones beyond the minimum range.
- **Weakness:** small blast; light ammo load (carries 30 rounds, then resupply from the armoury).
- **Cost:** 40 CP requisition, 1 ammo per round.
- **Visual:** two soldiers kneeling behind a short tube, bipod, ammo case open. Small puff of grey smoke at the muzzle, a thin whistle before impact.

### 3.2 Mortar pit (81 mm) (built)
- **Role:** the backbone of early defence outside the walls. Covers kill zones 30–300 m out.
- **Building:** sandbagged circular pit on open ground, 2×2 cells (4×4 m), 220 HP. Can be built inside the inner ring, never on a wall. Plan: upgrade in place from sandbags to timber-lined to concrete, through the building levels system.
- **Cost:** 120 materials, crew of 2 survivors (defence jobs), 2 ammo per round.
- **Effect:** kills within 4 m, damage out to 9 m. Scatter 2 m + 3% of the distance. Flight time 3 s + 1 s per 100 m.
- **Upgrades (plan):** faster reload, second tube (pair), improved fuzes (airburst).
- **Visual:** crew drops the round, ducks, hands over ears. Muzzle blast lifts dust from the pit edge. Shells leave a small crater and a ring of scorched grass.

### 3.3 Heavy mortar (120 mm)
- **Role:** bridge between mortars and howitzers. Hard hitting, short setup, and the first indirect fire that can **go on the road**.
- **Variants:** towed by a light truck, or mounted in an APC (fires from the vehicle, roof hatches open). The APC version can join an outpost or escort a convoy.
- **Cost:** 90 CP (towed) / 240 CP (APC version, needs a garage bay), 3 ammo per round.
- **Visual:** longer tube, baseplate digs into the ground on each shot; APC version rocks on its suspension.

### 3.4 Light howitzer (105 mm)
- **Role:** mobile long-range gun. The transport helicopter can sling-load it to an outpost so the outpost has its own fire support.
- **Cost:** 120 CP, 4 ammo per round. Setup 30 s, pack-up 30 s.
- **Visual:** split-trail gun with spades dug in, crew at the breech, the barrel recoils and returns. Big orange flash and a wide ring of dust at night.

### 3.5 Howitzer (155 mm) (built)
- **Role:** the main long-range punch. Each howitzer is its own building; build several for a battery, they all join the same fire mission.
- **Building:** gun in an earth berm, 3×3 cells, 400 HP. Best placed in the inner ring because the guns are loud and valuable.
- **Cost:** 350 materials (no CP), crew of 3 survivors, 6 ammo per round.
- **Effect:** kills within 8 m, damage out to 18 m. Scatter 3 m + 2% of the distance. Flight time 5 s + 1 s per 250 m.
- **Plan:** a **Fire Direction Centre** (§5) as an upgrade for tighter salvos. The guns work without it, so it must stay a bonus, not a requirement.
- **Visual:** the guns traverse and elevate before every fire mission (barrels point where they shoot, per GDD §2.2). Shockwave flattens grass around the gun, smoke ring, brass shell cases stacked next to the pit after a fire mission.

### 3.6 Self-propelled howitzer (155 mm)
- **Role:** the same gun as 3.5, on tracks. Drives out, fires a quick burst ("shoot and scoot"), drives back. Ideal for supporting outposts or a far-away capture operation (coal plant).
- **Cost:** 300 CP, needs a heavy hangar bay. Uses fuel while driving.
- **Weakness:** loud engine plus gun: the dead follow its route back if you don't use the quiet-route toggle.
- **Visual:** turret rotates, hull bucks on recoil, exhaust smoke, tracks leave marks in mud.

### 3.7 Heavy artillery (203 mm)
- **Role:** late-game sledgehammer for **roaming mega-hordes** and forests full of dead.
- **Building:** concrete casemate or deep revetment, crane for ammo handling, own ammo bunker. Takes a lot of space.
- **Cost:** 800 materials. 12 ammo per round. Very slow reload (1 round per 40 s).
- **Danger:** can hit your own walls and buildings if the target is too close; 200 m minimum range.
- **Visual:** the ground shakes (camera shake near the gun), dust falls from nearby roofs, the impact throws trees and leaves a deep crater (craters fade after a few minutes, see §8).

### 3.8 Rocket artillery (MLRS) (built)
- **Role:** one enormous area salvo. Wipes out a horde column in a single strike, then needs a long reload.
- **Cost:** ordered **separately** from High Command (its own requisition, not part of a battery): 350 CP, 3 crew, needs a heavy hangar bay.
- **Mobile:** the launcher is a vehicle. Park it next to your artillery at the base, or drive it to a **firing position** anywhere on the map (an outpost, a hill near a bridge, a captured site) to reach further. A parked launcher outside the walls is vulnerable and loud, so give it an escort or park it behind razor wire. To reload it drives back to its hangar bay (there is no resupply truck in the game).
- **Values as built:**

  | | Area salvo | Precision strike |
  |---|---|---|
  | Rockets | all 12 | 1 to 6 |
  | Impact per rocket | kill 8 m, damage to 18 m (as the 155 mm) | same |
  | Spread | anywhere in a 45 m radius | 2 m |
  | Ammo per rocket | 10 | 20 |
  | Minimum range | 200 m | 200 m |
  | Reload | 15 s per rocket, in the bay (180 s for all 12) | same |

- **Two fire modes** (decided by Reinder 2026-12-13):
  - **Area salvo:** all 12 rockets with unguided warheads saturate a large area. Wide spread, can hit your own buildings.
  - **Precision strike:** 1–6 GPS-guided rockets on an exact point: a horde's head, a bridge, a single building, a wrecked convoy. Small spread, so it can also hit targets closer to your own walls without friendly fire (the launcher itself still needs its 200 m minimum range). Costs more ammo per rocket, needs a spotter that can laser-designate or mark the target (a sniper team with *Laser designation*, or a drone; later also recon teams and observation posts).
- **Danger:** louder than anything except a jet airstrike. Firing one at night will be remembered by every horde on the map.
- **Visual:** launcher box raises and turns, rockets ripple out with long white-grey smoke trails that hang in the sky for half a minute; impact is a carpet of flashes walking across the target area.

## 4. Ammunition types

Ammo comes out of the **Ammo** resource (High Command supply line, supply depots and the daily 10:00 drop). HE and illumination are built. Special types are unlocked by research and cost extra.

| Shell | Effect | Best against | Extra cost | Unlock |
|---|---|---|---|---|
| **HE (high explosive)** | Blast + fragments, craters | Dense hordes, buildings, vehicles | — | **Built** |
| **HE airburst** (proximity fuze) | Bursts above the ground, big fragment cone | Large hordes on open ground, more kills per shell, fewer craters | +25% | Improved fuzes |
| **Incendiary** | Sets the area on fire for 30–90 s; burning dead keep walking and can spread fire | Forest edges, wheat fields, kill zones with burnable barriers | +50% | Incendiary mortar rounds (mortars), Incendiary shells (howitzers+) |
| **Illumination, mortar** (flare under parachute) | Lights a 40 m radius for 45 s, drifts and swings | Night: MGs and snipers see far out and fire on what walks in the light. **Bright light attracts the dead**: also a lure | 3 instead of 2 | **Built**: Illumination rounds |
| **Illumination, artillery** (large long-burning flare) | Lights an 80 m radius for 150 s, slow descent | Lighting a whole kill zone for a night assault, or pulling a horde away from the base and keeping it there | 8 instead of 6 | **Built**: Long-burn illumination |
| **Precision-guided** (GPS shell) | One shell, very accurate, small spread | Destroying a **bridge** to cut a river crossing, or a single target near your own walls | +300% | Drone spotting + `howitzer` |

Notes:
- **Illumination has two uses** (Reinder 2026-12-13): (1) **light up** an area in front of the wall so MG nests, towers and snipers can see and engage; (2) **lure**: fire flares far from the base and the dead walk to the light. The game already has both halves: an MG tower with its own searchlight on hits ×2 at night, soldiers hit ×1.5 in a searchlight pool, and the siren decoy pulls walkers away. A flare should reuse those rules, including the one that walkers already attacking the base (within 60 m) are never pulled off. Every flare is a choice: light near your guns helps you shoot but also pulls the horde closer. Helicopter flares are in the air units doc. **As built**: only about half of the dead that see a flare walk to it, and at most four flares are out at once, so the decoy stays the strong lure.
- **Smoke dropped** (Reinder 2026-12-13): the dead don't use sight like soldiers, so smoke has little use. Not in the game for now.
- **Scatterable mines are not artillery ammo** (Reinder 2026-12-13): scatterable mines come only from aircraft, see the air units doc. The minefields you lay by hand in front of the fence are separate and already in the game. Artillery can still fire on a horde that a minefield has slowed down.
- Demolishing a bridge with precision shells is permanent (until you rebuild it with engineers). It is the strongest use of rivers as chokepoints.

## 4.1 Research nodes (Recon & Artillery branch)

In the game the artillery nodes sit in the **defence** branch, after `mg_drill`. Built: `mortar_pit` (30 RP, 3 h) and `howitzer` (70 RP, 5 h). The rest is a proposal; each new node must keep the pace of about 1 to 5 real minutes.

| Node | Unlocks | Needs | State |
|---|---|---|---|
| Mortar pit | 81 mm mortar pit | `mg_drill` | **Built** |
| Howitzer | 155 mm howitzer | Mortar pit | **Built** |
| Illumination rounds | Mortar flares: light up or lure | Mortar pit | **Built** |
| Long-burn illumination | Big 150 s howitzer flares | Howitzer + Illumination rounds | **Built** |
| Rocket artillery | MLRS requisition, area salvo | Howitzer + `heavy_armour` | **Built** |
| Laser designation | Sniper teams and drones mark a target: MLRS precision strike | Rocket artillery + `sniper_training` | **Built** |
| Improved fuzes | HE airburst for all guns | Mortar pit | Plan |
| Incendiary mortar rounds | Incendiary for mortars | Mortar pit | Plan |
| Incendiary shells | Incendiary for howitzers and heavier | Howitzer + Incendiary mortar rounds | Plan |
| Overwatch | Automatic fire per area (§6) | Howitzer + `radar` or `drones` | Plan |
| Observation posts | Fixed spotter buildings outside the walls | Howitzer | Plan |
| Heavy artillery emplacement | 203 mm casemate | Howitzer + `wall_t7` | Plan |
| Noise-dampening gun pits | Lower gun noise for all fixed artillery | Howitzer | Plan |

**Laser designation in play:** a sniper team outside the walls selects "Designate", clicks a target (the head of a horde column, a bridge pier), and the target shows in the Call fire panel as *Laser-marked*. An MLRS precision strike on a laser-marked target has almost no spread and works even when the target moves. The sniper team must keep line of sight until impact; if they are found, the mark is lost. **As built** there is no Designate order: a point counts as marked when a flying recon drone or attack helicopter sees it, or when a sniper within 80 m has it in line of sight at the moment you fire. The rockets go to the point, they do not follow a moving target. As built, a squad only gets outside the walls in an APC (load, drive out, unload), so a **drone** will be the usual marker until quiet outposts exist.

## 5. Spotting and fire control

**As built:** a target can be fired on when its point is in sight of anything of yours, or lies within the ring of a current contact (plus 10 m). There is no link or range limit between spotter and gun, and every spotter gives the same accuracy.

| Spotter | Sees (day / night) | State |
|---|---|---|
| MG tower, CIWS | 45 m / 30 m (45 m with its searchlight lit) | **Built** |
| Any other building | 20 m / 12 m | **Built** |
| Soldiers, sniper team | 30 m / 18 m (+15% on a wall) | **Built** |
| Vehicle | 40 m / 25 m (45 m with headlights) | **Built** |
| Attack helicopter | 80 m around it | **Built** |
| Drone (from a drone station) | 35 m, day and night, about 240 s in the air | **Built** |
| Recon aerostat | 90 m / 60 m | **Built** |
| Spectre gunship | 150 m around its orbit centre | **Built** |
| Radar tower | 150 m, up to 495 m with research and upgrades. Contacts only: rough position and size | **Built** |
| Motion sensor | 18 m, gives a contact | **Built** |
| Outpost | Sees 60 m, radar 100 m (150 m with research), hidden until the dead come close | **Built** |
| Observation post, recon bivouac | Plan: best accuracy bonus, hidden | Plan |

**Plan for later:** an accuracy bonus per spotter (drone and observation post best), and *bracketing*: with a spotter watching, each next salvo lands tighter.

### 5.1 Drone patrols (plan)

> The drones themselves (types, patrol mode details, armed drones) belong to the air units doc. This section only covers how a patrol drone hands a horde to the artillery.

- **Built:** a drone station holds one drone. You send it to a point, or it flies to sensor alerts and mine blasts by itself, hovers 20 s, reports and returns to charge.
- **Plan:** give a drone a **patrol route**: draw a loop or pick an area, and it flies that route **24/7**, taking turns with other stations while it recharges.
- When a patrol drone **spots a horde** it automatically:
  1. **reports** it (alert in the HUD + radio message: size, direction, speed, distance to the base),
  2. **breaks off the patrol and shadows the horde**, keeping it visible and acting as a spotter,
  3. waits for your decision.
- The report has one-click answers: **Fire mission** (choose battery + shell), **MLRS precision strike**, **MLRS area salvo**, **Keep watching**, or **Ignore** (drone returns to patrol). Nothing fires until you choose, unless the area is covered by Overwatch.
- Drones are quiet (low noise) and don't drag hordes along like helicopters. They already see at night (infrared). Late research: longer flight time, armed drones (GDD §7.5).

### 5.2 Fire control

- **Fire Direction Centre** (plan): an optional tent that tightens the spread of howitzers near it. Never required, because the guns already work without it.
- The **radio mast** in the game attracts survivors and has no artillery role. A spotter link range is dropped for now: it would take away something that works.
- **Target marker:** as built it shows min and max range rings around each crewed gun and turns red with the reason when the shot is refused. To add: the expected spread, and the friendly-fire warning for heavy guns. The MLRS has both: a circle for the spread, plus a red ring and a text line when your own people or buildings are in the blast.

## 6. Orders, without micromanagement

**Built:** the *Artillery* section of the Command panel and the panel of a selected gun: pick 1, 3 or 6 rounds per gun, click a target, all guns of that kind in range fire. *Cease fire* stops them. The rest of this section is the plan.

- **Call fire from anywhere on the map** (Reinder 2026-12-13): wherever you are looking, right-click a spotted target, choose **Call fire**, and a panel lists every gun and launcher in range (base batteries, mobile howitzers, MLRS at a firing position), with time-to-impact and ammo left. Pick one or more, pick a shell, fire. You don't have to scroll back to the base.
- **Move order for mobile artillery:** select an MLRS or self-propelled howitzer and click "Move to firing position"; it drives there, sets up and reports ready.
- **Fire mission:** target + shell type + size (1 / 3 / 6 rounds per gun). One click on a spotted horde.
- **Manual by default:** artillery only fires when you call it. That is the normal way to play.
- **Overwatch mode** (optional, per battery): draw one or more Overwatch areas. When a group of dead enters an area **and is seen by a sensor** (radar with dead-scan, drone, tower, recon team, outpost), the battery fires automatically. Settings per Overwatch area:
  - minimum group size before firing (so it doesn't waste shells on three stragglers),
  - shell type and fire size,
  - **time window:** day only / night only / always (e.g. "never at night" because of noise),
  - ammo limit per night,
  - which guns may join (e.g. mortars yes, MLRS never automatic).
  No sensor coverage means no Overwatch fire: the area shows grey on the map when nothing can see it.
- **Pre-registered targets:** mark a bridge, a road junction or a treeline once; later fire missions there are faster and accurate from the first round.
- **Decoy barrage:** fire into an empty area far from your base on purpose. The explosion noise pulls nearby hordes away. Cheaper than a siren tower, but uses ammo and points the dead at that area.
- **Hold fire:** one toggle for "quiet night": all artillery stops, noise drops.

## 7. Noise and consequences

As built, every round fired adds to one artillery noise value (mortar +0.15, howitzer +0.35, at most 1, gone after 20 s). The base noise from it is 30 × that value.

| Action | Noise effect | State |
|---|---|---|
| Mortar round | +4.5 base noise | **Built** |
| Howitzer round | +10.5 base noise | **Built** |
| MLRS salvo | At least as loud as the jets (60 around the launcher for ~12 s) | **Next** |
| Impact | Also a noise source *at the target*: this is what makes decoy barrages work | Plan. Today impacts do **not** attract the dead |

Two noise sources per shot (gun and impact) is the core trick: artillery can pull the dead *towards* the impact, but the guns themselves still raise the base's Noise Level. Research *Noise-dampening gun pits* reduces the gun noise. Until impacts attract, the siren decoy of the scout helicopter does this job.

## 8. Visual and effects notes

- **Barrels point where they shoot.** Every gun traverses and elevates to the actual firing solution before the shot. High-angle mortar shots look very different from flatter howitzer shots.
- **Muzzle:** flash and a ring of dust/grass flattening around the gun; at night the flash lights up the base for a frame.
- **Flight:** a short grey streak in the last 1.4 s before impact (built), a faint whistle to come. Rockets leave long smoke trails.
- **Impact:** fireball, dust column, debris and soil thrown out, crater decal (built, size by calibre). Craters come from a pool and fade after 90 to 420 s depending on the graphics quality.
- **Trees:** trees near an impact tip over away from the blast (built, looks only). Goal: shells snap trunks, throw branches, knock trees over in the direction of the blast. Repeated barrages turn a forest edge into stumps and splinters.
- **Fire:** incendiary and HE in dry fields or forest start fires that spread with the wind, give **thick black smoke**, then burn out over time and leave a smouldering, smoking scorched area (GDD §2.2).
- **Buildings and vehicles on the map:** walls collapse, roofs cave in, wrecked cars burn and then smoke.
- **Weather:** rain reduces fire spread; wind blows smoke and drifts illumination flares; fog lowers spotter range.
- **Sound:** distant outgoing thump, a delay, then the impact rumble. The delay grows with distance (sound travels ~340 m/s), which sells the scale.

## 9. Progression summary

Order in which artillery should arrive (steps, not ranks in the game):

| Step | New artillery |
|---|---|
| 1 | Mortar pit (81 mm) **built**, later the light mortar team |
| 2 | Howitzer (155 mm) **built**, illumination rounds **built** |
| 3 | Long-burn illumination **built**, heavy mortar, light howitzer |
| 4 | Rocket artillery (MLRS) with area salvo, then laser designation for precision strikes |
| 5 | Self-propelled howitzer, heavy artillery (203 mm), precision-guided shells |

Research unlocks everything. Fixed guns cost materials, mobile guns come from High Command for CP.

## 10. Decisions

- ~~MLRS yes/no~~ Decided: yes, with area salvo and precision strike.
- ~~Automatic fire~~ Decided: manual by default, optional Overwatch mode with time window; drone patrols report and shadow, the player decides.
- ~~Scatterable mines~~ Decided: yes, but only air-delivered minefields, not from artillery.
- Numbers of the built guns come from the game. The other numbers are starting values and will be balanced while building.
