# Dead Perimeter: Artillery and Fire Support

> Status: **ideas / proposal** for review. No game code. Builds on GDD §6.2 (Artillery), §7.1 (Recon), §7.2 (Command Points and rank) and §4.1 (Noise).
> Scale: ranges are in game metres on the standard 4×4 km map. They are compressed from real life so every system fits on one map, but keep the real *ratio* between weapons.

## 1. Role in the game

Artillery is how you kill the dead **before they reach the wall**. Walls and MGs hold the line; artillery thins a horde on the road in, breaks up a roaming mega-horde, or burns a forest edge they are coming through.

Design rules:

1. **No spotter, no shot.** A target must be seen by a watchtower, recon team, outpost, radar (after the dead-scan research), helicopter or drone. You cannot fire blind into fog of war.
2. **Never close combat.** Every gun has a minimum range; the target marker shows the dead zone as a red ring around the gun.
3. **Loud is a price.** Every barrage is an explosion spike on the Noise meter. Firing at a horde 2 km out also tells *every other* horde where your guns are.
4. **The player calls the fire.** Artillery never fires on its own by default: you pick a target, a shell type and a size (1 round / short burst / full barrage) and the battery does the rest. Automatic fire only happens in **Overwatch mode**, which you switch on per battery and per area (see §6).
5. **Realistic and modern.** Real-world weapon families, generic names (no brand or model names in game), no sci-fi.

## 2. Weapon overview

| # | System | Type | Min range | Max range | Rate of fire | Crew | Noise per salvo | Unlock (research → rank) |
|---|---|---|---|---|---|---|---|---|
| 1 | Light mortar team (60 mm) | Infantry team, mobile | 100 m | 800 m | Fast | 2 | Medium | Mortar pit → Lieutenant |
| 2 | Mortar pit (81 mm) | Fixed emplacement | 150 m | 1,200 m | Fast | 3 | High | Mortar pit → Captain |
| 3 | Heavy mortar (120 mm) | Towed or on APC | 200 m | 1,800 m | Medium | 4 | High | Mortar pit + Radio mast → Captain |
| 4 | Light howitzer (105 mm) | Towed, can be airlifted | 400 m | 2,500 m | Medium | 5 | Very high | Howitzer emplacement → Major |
| 5 | Howitzer battery (155 mm) | Fixed, 2–4 guns | 400 m | 3,500 m | Slow | 6 per gun | Very high | Howitzer emplacement → Major |
| 6 | Self-propelled howitzer (155 mm) | Tracked vehicle | 400 m | 3,500 m | Medium (burst) | 4 | Very high, plus engine | Howitzer + Vehicle hangar → Colonel |
| 7 | Heavy artillery (203 mm) | Fortified emplacement | 800 m | 5,000 m | Very slow | 8 | Extreme | Heavy artillery emplacement → General |
| 8 | Rocket artillery (MLRS, 12 tubes) | Truck or tracked launcher | 1,000 m | 5,000 m | One huge salvo, long reload | 3 | Extreme | Heavy artillery + Vehicle hangar → General |

Friendly fire (GDD decision): only **heavy artillery (7)** and **rocket artillery (8)** can damage your own walls and buildings when aimed too close. The target marker turns orange with a warning. Mortars and howitzers never hit your own base.

## 3. Units in detail

### 3.1 Light mortar team (60 mm)
- **Role:** the first artillery you get. A two-man team that walks with a squad or sits in a tower and lobs shells onto the road in front of the gate.
- **Strength:** cheap, quick to set up (10 s), can be moved. Good against small day hordes and stragglers in buffer zones beyond the minimum range.
- **Weakness:** small blast; light ammo load (carries 30 rounds, then resupply from the armoury).
- **Cost:** 40 CP requisition, 1 ammo per round.
- **Visual:** two soldiers kneeling behind a short tube, bipod, ammo case open. Small puff of grey smoke at the muzzle, a thin whistle before impact.

### 3.2 Mortar pit (81 mm)
- **Role:** the backbone of early defence outside the walls. Covers kill zones 150–1,200 m out.
- **Building:** sandbagged circular pit, 6×6 m, with ammo niche. Can be built inside the inner ring. Upgrade-in-place: sandbags → timber-lined → concrete pit.
- **Cost:** 120 materials to build, crew of 3 survivors/soldiers, 2 ammo per round.
- **Upgrades (research):** faster reload, second tube (pair), improved fuzes (airburst).
- **Visual:** crew drops the round, ducks, hands over ears. Muzzle blast lifts dust from the pit edge. Shells leave a small crater and a ring of scorched grass.

### 3.3 Heavy mortar (120 mm)
- **Role:** bridge between mortars and howitzers. Hard hitting, short setup, and the first indirect fire that can **go on the road**.
- **Variants:** towed by a light truck, or mounted in an APC (fires from the vehicle, roof hatches open). The APC version can join an outpost or escort a convoy.
- **Cost:** 180 CP (towed) / 300 CP (APC version, needs garage), 3 ammo per round.
- **Visual:** longer tube, baseplate digs into the ground on each shot; APC version rocks on its suspension.

### 3.4 Light howitzer (105 mm)
- **Role:** mobile long-range gun. The transport helicopter can sling-load it to an outpost so the outpost has its own fire support.
- **Cost:** 280 CP, 4 ammo per round. Setup 30 s, pack-up 30 s.
- **Visual:** split-trail gun with spades dug in, crew of 5, the barrel recoils and returns. Big orange flash and a wide ring of dust at night.

### 3.5 Howitzer battery (155 mm)
- **Role:** the main long-range punch of the mid game. A fixed battery position of 2 guns, upgradable to 4.
- **Building:** gun pits with earth berms, a **Fire Direction Centre** tent (needed, see §5), ammo bunker. Best placed in the inner ring because the guns are loud and valuable.
- **Cost:** 400 CP per gun + 300 materials for the position. 6 ammo per round.
- **Visual:** the guns traverse and elevate before every fire mission (barrels point where they shoot, per GDD §2.2). Shockwave flattens grass around the gun, smoke ring, brass shell cases stacked next to the pit after a fire mission.

### 3.6 Self-propelled howitzer (155 mm)
- **Role:** the same gun as 3.5, on tracks. Drives out, fires a quick burst ("shoot and scoot"), drives back. Ideal for supporting outposts or a far-away capture operation (coal plant).
- **Cost:** 650 CP, needs vehicle hangar. Uses fuel while driving.
- **Weakness:** loud engine plus gun: the dead follow its route back if you don't use the quiet-route toggle.
- **Visual:** turret rotates, hull bucks on recoil, exhaust smoke, tracks leave marks in mud.

### 3.7 Heavy artillery (203 mm)
- **Role:** late-game sledgehammer for **roaming mega-hordes** (500–5,000) and forests full of dead. Covers almost the entire map from a central base.
- **Building:** concrete casemate or deep revetment, crane for ammo handling, own ammo bunker. Takes a lot of space.
- **Cost:** 900 CP + 800 materials. 12 ammo per round. Very slow reload (1 round per 40 s).
- **Danger:** can hit your own walls and buildings if the target is too close; 800 m minimum range.
- **Visual:** the ground shakes (camera shake near the gun), dust falls from nearby roofs, the impact throws trees and leaves a deep crater that stays for the rest of the game.

### 3.8 Rocket artillery (MLRS)
- **Role:** one enormous area salvo. Wipes out a horde column in a single strike, then needs a long reload (3 in-game minutes, needs a resupply truck).
- **Cost:** 1,100 CP, 40 ammo per full salvo. Needs vehicle hangar. Ordered **separately** from High Command (its own requisition, not part of a battery).
- **Mobile:** the launcher is a vehicle. Park it next to your artillery at the base, or drive it to a **firing position** anywhere on the map (an outpost, a hill near a bridge, a captured site) to reach further. A parked launcher outside the walls is vulnerable and loud, so give it an escort or park it behind razor wire. A resupply truck follows it or it drives back to reload.
- **Two fire modes** (decided by Reinder 2026-12-13):
  - **Area salvo:** all 12 rockets with unguided warheads saturate a large area. Wide spread, can hit your own buildings.
  - **Precision strike:** 1–6 GPS-guided rockets on an exact point: a horde's head, a bridge, a single building, a wrecked convoy. Small spread, so it can also hit targets closer to your own walls without friendly fire (still ≥ 1,000 m). Costs more ammo per rocket, needs a spotter that can laser-designate or mark the target (sniper/recon team with Laser designation, drone or observation post).
- **Danger:** louder than anything except a jet airstrike. Firing one at night will be remembered by every horde on the map.
- **Visual:** launcher box raises and turns, rockets ripple out with long white-grey smoke trails that hang in the sky for half a minute; impact is a carpet of flashes walking across the target area.

## 4. Ammunition types

Ammo comes out of the **Ammo** resource (armoury, ammo workshop, High Command drops). Special types are unlocked by research and cost extra.

| Shell | Effect | Best against | Extra cost | Unlock |
|---|---|---|---|---|
| **HE (high explosive)** | Blast + fragments, craters | Dense hordes, buildings, vehicles | — | Standard |
| **HE airburst** (proximity fuze) | Bursts above the ground, big fragment cone | Large hordes on open ground, more kills per shell, fewer craters | +25% | Improved fuzes |
| **Incendiary** | Sets the area on fire for 30–90 s; burning dead keep walking and can spread fire | Forest edges, wheat fields, kill zones with burnable barriers | +50% | Incendiary mortar rounds (mortars), Incendiary shells (howitzers+) |
| **Illumination, mortar** (flare under parachute) | Lights a small area (~150 m) for 45 s, drifts and swings | Night: MGs and snipers see far out and fire on what walks in the light. **Bright light attracts the dead**: also a lure | +10% | Illumination rounds |
| **Illumination, artillery** (large long-burning flare) | Lights a big area (~400 m) for 2–3 min, slow descent | Lighting a whole kill zone for a night assault, or pulling a horde away from the base and keeping it there | +20% | Long-burn illumination |
| **Precision-guided** (GPS shell) | One shell, very accurate, small spread | Destroying a **bridge** to cut a river crossing, or a single target near your own walls | +300% | Drone spotting, rank General |

Notes:
- **Illumination has two uses** (Reinder 2026-12-13): (1) **light up** an area in front of the wall so MG nests, towers and snipers can see and engage; (2) **lure**: fire flares far from the base and the dead walk to the light. Every flare is a choice: light near your guns helps you shoot but also pulls the horde closer. Helicopter flares are in the air units doc.
- **Smoke dropped** (Reinder 2026-12-13): the dead don't use sight like soldiers, so smoke has little use. Not in the game for now.
- **Scatterable mines are not artillery ammo** (Reinder 2026-12-13): minefields are laid only from the air (aircraft/helicopter mine drops), see the air units doc. Artillery can still fire on a horde that a minefield has slowed down.
- Demolishing a bridge with precision shells is permanent (until you rebuild it with engineers). It is the strongest use of rivers as chokepoints.

## 4.1 Research nodes (Recon & Artillery branch)

Proposed extension of the GDD §10 *Recon & Artillery* line. Each node unlocks a building, ammo type or ability; the guns themselves still come from High Command by rank.

| Node | Unlocks | Needs |
|---|---|---|
| Mortar pit | Build the 81 mm mortar pit (sandbag → timber → concrete upgrades) | Recon teams |
| Illumination rounds | Mortar flares: light up or lure | Mortar pit |
| Incendiary mortar rounds | Incendiary for 60/81/120 mm mortars | Mortar pit |
| Improved fuzes | HE airburst for all guns | Mortar pit |
| Radio mast | Longer spotter-to-gun link range | Mortar pit |
| Howitzer emplacement | 105/155 mm positions, Fire Direction Centre | Radio mast |
| Incendiary shells | Incendiary for howitzers and heavier | Howitzer emplacement + Incendiary mortar rounds |
| Long-burn illumination | Big 2–3 min artillery flares | Howitzer emplacement + Illumination rounds |
| Observation posts | Fixed spotter buildings outside the walls | Howitzer emplacement |
| Night vision optics | Recon teams and observation posts spot at night without flares (infantry thread covers infantry/sniper night vision) | Observation posts |
| Laser designation | Snipers and recon teams can **laser-tag** a target from a distance; MLRS precision rockets home on the spot | Observation posts + MLRS available (rank General) |
| Heavy artillery emplacement | 203 mm casemate | Long-burn illumination + Fire Direction Centre upgrade |
| Drone spotting | Drones as spotters + target marking | Drone Operator Room |
| Noise-dampening gun pits | Lower gun noise for all fixed artillery | Heavy artillery emplacement |

**Laser designation in play:** a sniper team in bivouac selects "Designate", clicks a target (the head of a horde column, a bridge pier), and the target shows in the Call fire panel as *Laser-marked*. An MLRS precision strike on a laser-marked target has almost no spread and works even when the target moves. The sniper team must keep line of sight until impact; if they are found, the mark is lost.

## 5. Spotting and fire control

A fire mission needs a **spotter** that sees the target, plus a **communication link** back to the gun.

| Spotter | Range of vision | Accuracy bonus | Notes |
|---|---|---|---|
| Watchtower | 400 m | 0 | Static, inside or on the wall |
| Recon team / sniper bivouac | 600 m around the bivouac | +10% | Hidden; if a barrage lands too close it may be discovered. With Laser designation: marks targets for MLRS precision |
| Observation post | 800 m | +15% | Fixed building outside the walls |
| Outpost radar (dead-scan) | Radar range | 0 | Sees the horde as a blob: size and direction, lower accuracy |
| Scout helicopter | 700 m around the heli | +10% | Noise drags the horde along, so the target moves |
| Recon drone | 900 m | +20% | Quiet, best spotter. Corrects fire after the first round. Can mark targets for MLRS precision strikes |

### 5.1 Drone patrols (Drone Operator Room)

> The drones themselves (types, patrol mode details, armed drones) belong to the air units doc. This section only covers how a patrol drone hands a horde to the artillery.

- From the **Drone Operator Room** you send a drone to a point (one-off scouting) or give it a **patrol route**: draw a loop or pick an area, and it flies that route **24/7**. Batteries and returns to recharge are handled automatically; more drones per room via upgrades so a patrol never has a gap.
- When a patrol drone **spots a horde** it automatically:
  1. **reports** it (alert in the HUD + radio message: size, direction, speed, distance to the base),
  2. **breaks off the patrol and shadows the horde**, keeping it visible and acting as a spotter,
  3. waits for your decision.
- The report has one-click answers: **Fire mission** (choose battery + shell), **MLRS precision strike**, **MLRS area salvo**, **Keep watching**, or **Ignore** (drone returns to patrol). Nothing fires until you choose, unless the area is covered by Overwatch.
- Drones are quiet (low noise) and don't drag hordes along like helicopters. Late research: night vision/thermal camera (spot at night without illumination), longer flight time, armed drones (GDD §7.2).

- **Radio mast** extends the communication range between spotter and gun. Without a link, the spotter can see but cannot call fire.
- **Fire Direction Centre** (tent, later a bunker): required for howitzer batteries and heavier. Each FDC can run a limited number of batteries at once; upgrades add more.
- **Adjusting fire:** the first salvo lands with a spread; with a spotter watching, each next salvo lands tighter ("bracketing"). Drones correct fastest.
- **Target marker:** shows max range (outer ring), dead zone (red inner ring), expected spread (ellipse) and a friendly-fire warning (orange) for heavy guns.

## 6. Orders, without micromanagement

- **Call fire from anywhere on the map** (Reinder 2026-12-13): wherever you are looking, right-click a spotted target, choose **Call fire**, and a panel lists every gun and launcher in range (base batteries, mobile howitzers, MLRS at a firing position), with time-to-impact and ammo left. Pick one or more, pick a shell, fire. You don't have to scroll back to the base.
- **Move order for mobile artillery:** select an MLRS or self-propelled howitzer and click "Move to firing position"; it drives there (quiet route optional), sets up and reports ready.
- **Fire mission:** target + shell type + size (1 round / burst of 3 / full barrage). One click on a spotted horde.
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

| Action | Noise effect |
|---|---|
| Mortar round | Medium–high spike, radius ~1 km |
| Howitzer round | Very high spike, radius ~2 km |
| Heavy artillery / MLRS | Extreme spike, radius ~3–4 km, can wake a roaming mega-horde |
| Impact | Also a noise source *at the target*: this is what makes decoy barrages work |

Two noise sources per shot (gun and impact) is the core trick: artillery can pull the dead *towards* the impact, but the guns themselves still raise the base's Noise Level. Research **Noise-dampening berms** around gun pits reduces the gun noise.

## 8. Visual and effects notes

- **Barrels point where they shoot.** Every gun traverses and elevates to the actual firing solution before the shot. High-angle mortar shots look very different from flatter howitzer shots.
- **Muzzle:** flash and a ring of dust/grass flattening around the gun; at night the flash lights up the base for a frame.
- **Flight:** shells are not drawn as tracers (too fast), but a faint whistle in the last second before impact. Rockets leave long smoke trails.
- **Impact:** fireball, dust column, debris and soil thrown out, crater decal that stays (heavier shells = deeper and longer-lasting craters).
- **Trees:** shells snap trunks, throw branches, knock trees over in the direction of the blast. Repeated barrages turn a forest edge into stumps and splinters.
- **Fire:** incendiary and HE in dry fields or forest start fires that spread with the wind, give **thick black smoke**, then burn out over time and leave a smouldering, smoking scorched area (GDD §2.2).
- **Buildings and vehicles on the map:** walls collapse, roofs cave in, wrecked cars burn and then smoke.
- **Weather:** rain reduces fire spread; wind blows smoke and drifts illumination flares; fog lowers spotter range.
- **Sound:** distant outgoing thump, a delay, then the impact rumble. The delay grows with distance (sound travels ~340 m/s), which sells the scale.

## 9. Progression summary

| Rank | New artillery |
|---|---|
| 1 Lieutenant | Light mortar team (60 mm) |
| 2 Captain | Mortar pit (81 mm), heavy mortar (120 mm) |
| 3 Major | Light howitzer (105 mm), howitzer battery (155 mm) |
| 4 Colonel | Self-propelled howitzer, recon drone spotting |
| 5 General | Heavy artillery (203 mm), rocket artillery (MLRS), precision-guided shells |

Research gives the *buildings and shell types*; High Command gives the *guns* by rank (GDD §10). Pacing stays fast: one new artillery option roughly every rank.

## 10. Open points for Reinder

- ~~MLRS yes/no~~ Decided: yes, with area salvo and precision strike.
- ~~Automatic fire~~ Decided: manual by default, optional Overwatch mode with time window; drone patrols report and shadow, the player decides.
- ~~Scatterable mines~~ Decided: yes, but only air-delivered minefields, not from artillery.
- Numbers (CP, ammo, ranges) are first guesses and will be balanced in the prototype.
