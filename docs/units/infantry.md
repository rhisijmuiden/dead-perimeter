# Dead Perimeter: Infantry units

Design document, version 0.4 · updated 2026-12-24 to match the game on the `test` branch · branch **Infantry**

Part of the unit design set in `docs/units/`. §0 says what is built; the rest is a plan with starting values, not final balance. The exact contract of the built parts is in `docs/ARCHITECTURE.md` (step 3d); where the two differ, that contract wins. Everything follows the GDD: real-world weapons with generic names, no sci-fi, squads not individuals, no micromanagement.

## 0. What is in the game

| Part | State |
|---|---|
| **Rifle Squad**: 4 soldiers, 40 CP | **Built** |
| **Sniper Team**: 2 soldiers, 60 CP, research `sniper_training` | **Built** |
| Orders *Man wall* (patrols the walkway), *Guard* (inside the walls), *Return*; right-click quick orders; boarding an APC | **Built** |
| Stairs: soldiers only get onto a wall by stairs. Only wall tiers 4, 6 and 7 have a walkway | **Built** |
| Experience Green → Regular → Veteran → Elite | **Built** |
| Barracks (8 beds, research `barracks`) | **Built**, housing only: it does not train anyone |
| All other units, downed soldiers and medics, night vision, flares, laser designator, suppressors | Not built |

| As built | Rifleman | Sniper |
|---|---|---|
| Range | 35 m (+15% on a wall) | 80 m (+15% on a wall) |
| Fire | 1 shot per 1.4 s, 40% hit | 1 shot per 3 s, 75% hit |
| Noise while firing | 4 each | 1 each |

- **All troops come from High Command** for Command Points, by troop helicopter (20 s). Nobody is trained from survivors.
- **Unlocking goes through research.** The game has no Command Ranks. Where a rank is named below, read it as the order in which units should become available.
- **Ranges** are in game metres on the 768 m map.
- **Outside the walls:** a squad can only get there inside an APC. Units that work outside on foot (recon, engineers, special forces) first need orders for that.
## 1. How infantry works

- **One source today, a second one planned.** Troops are **requisitioned from High Command** for Command Points (CP) and flown in (GDD §7.5). They do not cost survivors, which keeps the workforce for research and the guns. Plan: cheap **militia** armed from your own survivors.
- **Squads, not soldiers.** You order a squad (2–6 people). Orders are the built set (*Man wall*, *Guard*, *Return*), later *Patrol route* and *Sortie to marker* outside the walls, plus a few unit-specific ones listed below.
- **Upkeep is simple:** each soldier eats like a survivor and needs a **bed** (free beds cap your army). Ammo is drawn automatically from the global stock. No per-soldier inventory.
- **Downed, not dead (plan).** As built a soldier at 0 HP is lost at once. With medics: a soldier who is overwhelmed goes **down** and bleeds out over ~30 s. A medic or any squadmate who reaches them in time saves them (lightly wounded, back in the infirmary). A **bitten** soldier is never brought back inside the walls: the squad leaves them behind (a short farewell moment, name in the night report), so in practice you lose them at once. No cure, no exceptions, and no infection inside the base. That is the Walking Dead rule and it keeps losses dramatic without being random (decided 2026-12-13).
- **Accuracy is the main stat.** A soldier's hit counts as a head hit and kills a walker at once (built). Better-trained units waste less ammo.
- **Noise per unit.** Every unit has a noise value while firing. Suppressors (research) lower it a step. This is the infantry side of the noise system (GDD §4.1).
- **Light is a trade-off.** Weapon lights and flares help aim at night but attract the dead like a searchlight. **Night vision** (research, snipers and recon first, then all squads) removes that problem. Flares can also be used on purpose as a lure (§4.1).

### 1.1 Shared stat block

Every squad uses the same stats so balancing stays readable:

| Stat | Meaning |
|---|---|
| Size | Soldiers per squad |
| Range | Effective range in metres |
| Accuracy | Chance of a headshot per aimed shot (Low / Medium / High / Very high) |
| Rate | Shots per second, squad total |
| Ammo use | Low / Medium / High: how fast it drains the armoury |
| Noise | Low / Medium / High / Very high, while firing |
| Speed | Walk speed; Fast units can outrun a jogging zombie |
| Cost | CP for requisition (militia: survivor + materials) |
| Unlock | Research node (the rank is only an order of arrival) |

### 1.2 Veterancy (fast, no grinding) (built)

Squads gain experience from kills and nights survived: **Green → Regular → Veteran → Elite**. Each step adds 5 points of hit chance. Regular after 25 kills or 2 nights, Veteran after 75 kills or 4 nights, Elite after 150 kills or 7 nights. A Veteran squad that dies is a real loss; a new one arrives Green. Elite squads get a gold chevron on their banner.

## 2. Overview

| # | Unit (EN) | Unit (NL) | Size | Noise | Cost | Unlock |
|---|---|---|---|---|---|---|
| 1 | Militia | Burgerwacht | 4 | Medium | 1 survivor each + 20 materials | Start |
| 2 | Rifle Squad (**built**) | Geweergroep | 4 | Medium | 40 CP | Start, needs 4 free beds |
| 3 | Machine-Gun Team | MG-team | 2 | High | 50 CP | Lt · `mg_drill` |
| 4 | Combat Medic | Gevechtshospik | 1 (attached) | Low | 30 CP | Lt · `barracks` |
| 5 | Sniper Team (**built**) | Sluipschuttersteam | 2 | Low | 60 CP | `sniper_training` |
| 6 | Recon Team | Verkenningsteam | 3 | Low | 70 CP | Captain · Recon teams |
| 7 | Combat Engineers | Genie | 4 | Medium | 80 CP | Captain · `motor_pool` |
| 8 | Light Mortar Team | Lichte mortiergroep | 2 | High | 40 CP | Captain · `mortar_pit` |
| 9 | Special Forces Squad | Speciale eenheid | 4 | Low | 150 CP | Captain |
| 10 | Grenade-Launcher Team | Granaatwerpersteam | 2 | Very high | 120 CP | Major · Heavy MG |
| 11 | Air Assault Platoon | Luchtmobiel peloton | 6 | Medium | 200 CP | Major · helipad + transport heli |
| 12 | Forward Observer | Voorwaarts waarnemer | 2 | Low | 120 CP | Major · `howitzer` |
| 13 | Drone Team | Droneteam | 2 | Low | 140 CP | Colonel · `drones` |
| 14 | K9 Team | Hondengeleider | 1 + dog | Low / spike | 60 CP | Captain · `barracks` |

CP scale: a night pays 10 + 5 × night number, +5 without a breach, and 0.2 per kill (built). The tank and the Spectre gunship cost 400, so infantry stays between 20 and 200.

## 3. The units

### 3.1 Militia (Burgerwacht)
- **Role:** Your first wall guards. Survivors with whatever was found.
- **Weapons:** hunting rifles, pump shotguns, pistols, a few bolt-action rifles. Mixed per soldier (visual variety, same stats).
- **Stats:** range 25 m, accuracy Low, ammo use High (they miss), speed normal.
- **Strengths:** cheap, available from minute one, no CP needed.
- **Weaknesses:** poor accuracy, panics when a section breaches (falls back one zone on its own), no night bonus.
- **Special:** *Scavenge* order: send a militia squad to a house or petrol station by day to bring back materials or fuel. Risky at dusk.
- **Visual:** civilian clothes, hi-vis vests, hoodies with taped-on armbands, a mix of hard hats and caps. Some wear improvised plate made from road signs.

### 3.2 Rifle Squad (Geweergroep) (built)
- **Role:** The backbone. Holds walls, escorts work crews, patrols walkways.
- **Weapons:** assault rifles. Plan: one squad member with an underslung grenade launcher (used only on clusters, loud).
- **Stats:** range 35 m, 40% hit, 1 ammo per shot, 100 HP per soldier.
- **Strengths:** reliable all-rounder, available from the start, costs no survivors.
- **Weaknesses:** nothing special against big hordes; needs walls and MGs alongside.
- **Upgrades (research):** suppressors (noise Medium → Low), body armour (survives being downed longer), night vision (Night vision II), flare pistols.
- **Visual:** standard camo, helmets, plate carriers, squad leader with a radio antenna. Banner colour per squad for quick recognition.

### 3.3 Machine-Gun Team (MG-team)
- **Role:** Mobile firepower. Sets up on a walkway, rooftop or behind sandbags anywhere; a portable MG nest.
- **Weapons:** general-purpose machine gun on bipod or tripod, gunner + loader with spare belts.
- **Stats:** range 45 m (an MG tower reaches 40 m), accuracy Medium, rate very high, ammo use High, speed slow while carrying.
- **Strengths:** shreds a horde in the open; plugs a breach fast.
- **Weaknesses:** 8 s to set up and to pack, loud, eats ammo. Useless while moving.
- **Special:** *Deploy facing* order: you drag a field-of-fire cone. The barrel always points along that cone (GDD §2.2).
- **Visual:** belt draped over the loader's shoulder, ammo cans, spent-case piles that grow during a night, heavy muzzle flash and tracers every fifth round.

### 3.4 Combat Medic (Gevechtshospik)
- **Role:** Attached to another squad (one per squad). Saves downed soldiers.
- **Weapons:** carbine, used only in self-defence.
- **Strengths:** downed soldiers in the squad bleed out 3× slower and are revived on the spot. Attached squad heals between fights. With a hospital captured, medics are cheaper.
- **Weaknesses:** no combat value of its own; a lone medic is a dead medic.
- **Special:** *Triage at gate* order: stands at a gate and stabilises survivors who arrive wounded (more survivors stay).
- **Visual:** red-cross armband and a big medical backpack, kneels by the wounded with a visible bandage animation.

### 3.5 Sniper Team (Sluipschuttersteam) (built)
- **Role:** Quiet long-range killer and spotter. The tool for picking off stragglers without raising the Noise Level.
- **Weapons:** suppressed bolt-action precision rifle (sniper) + suppressed carbine and spotting scope (spotter). Late upgrade: heavy anti-materiel rifle for destroying wrecks and opening locked buildings (loud).
- **Stats:** range 80 m, 75% hit, 1 shot per 3 s, noise 1. Prefers walkers that are attacking a wall.
- **Strengths:** almost silent, every shot counts. Plan: **bivouac** outside the walls and act as artillery spotter (GDD §7.1), and with research night vision, thermal sights and a **laser designator** for precision rocket strikes (§4.2).
- **Weaknesses:** useless against a big wave, slow to relocate, must be extracted if found.
- **Visual:** ghillie suits that blend with the biome (forest green, field brown, snow white), prone animation, small muzzle puff instead of a flash.

### 3.6 Recon Team (Verkenningsteam)
- **Role:** Eyes on the map. Finds mega-hordes, survivors and capturable sites.
- **Weapons:** suppressed carbines, binoculars, long-range radio, flare pistol (light and lure, §4.1).
- **Stats:** range 35 m, accuracy Medium, noise Low, speed Fast (can outrun a jogging horde on open ground).
- **Strengths:** large vision radius, reports horde size and direction, can **bivouac** and spot for artillery. Can mark houses for scavenging.
- **Weaknesses:** light firepower; if found they retreat, which can drag a horde along.
- **Special:** *Lay trail* order: deliberately makes noise while running away to lead a horde off course (dangerous, high payoff).
- **Visual:** boonie hats, face paint, light packs, antenna whips, moving in a staggered file.

### 3.7 Combat Engineers (Genie)
- **Role:** Builders under fire. Everything construction-related that has to happen outside the walls.
- **Weapons:** carbines, demolition charges.
- **Strengths:**
  - Build razor-wire lines, hedgehogs and stake fields **outside** the walls fast.
  - Lay **claymore fields** (once researched).
  - **Repair HV pylons** and substations on the old grid (GDD §9.1) at double speed.
  - Clear wrecks and blocked roads, **demolish houses** for materials or sight lines, **blow a bridge** to create a chokepoint (permanent, loud).
- **Weaknesses:** average shooters, busy squads are vulnerable.
- **Visual:** engineer castle badge, tool belts, shovels on packs, detonator spools, orange marking spray on everything they touch.

### 3.8 Light Mortar Team (Lichte mortiergroep)
- **Role:** Pocket artillery. Bridges the gap between rifles and the mortar pit.
- **Weapons:** light 60 mm mortar, carried by a crew of two. HE and illumination rounds (no smoke, §4).
- **Stats:** range 20–200 m (minimum range 20 m), accuracy Medium, noise High.
- **Strengths:** deploys anywhere in 15 s, ideal for outposts and capture operations. **Illumination round** lights an area for 30 s without a searchlight (but the light attracts).
- **Weaknesses:** needs a spotter beyond line of sight, minimum range, loud.
- **Visual:** tube on a baseplate, crew kneeling, a soldier dropping rounds with hands clear; brief dust cloud around the tube on every shot.

### 3.9 Special Forces Squad (Speciale eenheid)
- **Role:** Elite sorties outside the walls (GDD §7, tier 3): rescues, raids, site clearing.
- **Weapons:** suppressed carbines with night vision, compact shotgun for doors, sidearms, breaching charges.
- **Stats:** range 40 m, accuracy Very high, noise Low, speed Fast. Start Veteran.
- **Strengths:** fight at night without lights, clear buildings, rescue survivors, lead the first push into a capturable site.
- **Weaknesses:** expensive, small, still only four people: a mega-horde kills them like anyone else.
- **Special:** *Raid* order on a marked building: clears it and returns with loot or survivors. *Extract VIP* objective from High Command.
- **Visual:** dark multicam, quad-tube night vision on helmets (green glow at night), suppressors, no shine, tight stack formation.

### 3.10 Grenade-Launcher Team (Granaatwerpersteam)
- **Role:** Crowd killer. Area damage against massed dead at a wall.
- **Weapons:** automatic grenade launcher on tripod, gunner + loader.
- **Stats:** range 15–90 m, accuracy Medium (area hits), ammo use Very high, noise Very high.
- **Strengths:** best infantry weapon against dense piles at a wall or bridge.
- **Weaknesses:** extreme noise, minimum range, ammo hungry, sets trees and fields on fire.
- **Visual:** thumping fire, airbursts of dust and limbs at the impact zone, craters and scorch marks that stay.

### 3.11 Air Assault Platoon (Luchtmobiel peloton)
- **Role:** Quick reaction force. Lands by helicopter where you need it.
- **Weapons:** assault rifles, one light MG, one marksman rifle.
- **Strengths:** reach anywhere on the map in a minute, ideal to reinforce an outpost or start a site capture. Six soldiers, two squads under one banner.
- **Weaknesses:** needs a transport helicopter and helipad; the helicopter's noise brings hordes to the landing zone (use the quiet route toggle, GDD §7.3).
- **Visual:** rotor wash in grass and dust, troops fanning out in a circle from the landing zone.

### 3.12 Forward Observer (Voorwaarts waarnemer)
- **Role:** Makes artillery and air support precise.
- **Weapons:** carbine, laser rangefinder, tactical radio.
- **Strengths:** barrages called by a forward observer land tighter (less scatter), get a faster response and can be walked closer to your own lines. Late: can call **jet airstrikes** at reduced cooldown.
- **Weaknesses:** no combat value of its own; must have line of sight.
- **Visual:** rangefinder on a tripod, big radio pack, red laser dot visible at night on the target area.

### 3.13 Drone Team (Droneteam)
- **Role:** Small infantry drones, the field version of the drone station.
- **Weapons:** carbine; quadcopter recon drones; late research: small grenade-drop drones.
- **Strengths:** reveal an area quietly, follow a horde, spot for mortars, scout a building before a raid.
- **Weaknesses:** drones have flight time and need a battery swap; can be lost.
- **Visual:** operator with a tablet and goggles, drone with a faint buzzing sound and a small red light.

### 3.14 K9 Team (Hondengeleider)
- **Role:** Early warning. The dog smells the dead long before anyone sees them.
- **Weapons:** handler with carbine, a trained shepherd dog.
- **Strengths:** detects the dead through fog of war in a radius around the team, also inside buildings; great on wall patrols and at outposts.
- **Weaknesses:** when the dog detects something close it **barks**: a short noise spike. Training research reduces that.
- **Visual:** dog on a leash in a vest, ears up and tail stiff when it detects something, a small alert icon above it.

## 4. Infantry research and equipment

Research unlocks the infrastructure and gear; the units themselves come from High Command (GDD §10). In the game the infantry nodes sit in the **defence** branch. Built: `barracks` and `sniper_training`. Everything below is a proposal:

| Node | Effect |
|---|---|
| Barracks (**built**) | 8 beds for troops |
| Sniper training (**built**) | Sniper teams |
| Militia training | Militia |
| Field medics | Medics and downed soldiers |
| Marksmanship | +accuracy for trained units |
| Suppressors I | Noise one step lower for rifles, recon and snipers |
| Suppressors II: MG suppressors | Noise one step lower for MG teams, MG nests and MG towers (High → Medium). Slightly shorter range |
| Body armour | Downed soldiers survive longer |
| Flare pistols | Every squad can fire hand flares (see §4.1) |
| Night vision I | Night vision for snipers, recon and special forces: no weapon lights needed at night |
| Night vision II | Night vision for all rifle squads and MG teams |
| Thermal sights | Snipers and recon see the dead through smoke, rain and light woodland at night; +range at night |
| Explosive rounds | High-explosive incendiary (HEI) belts for heavy MGs and the anti-materiel rifle: small blast per hit, hits several dead in a pile, can start fires. Very high ammo cost |
| Laser designator | Snipers, recon and forward observers can **laser-tag** a target for precision rocket strikes (see §4.2) |
| Field hospital | Wounded return faster; medics revive faster |
| Demolitions | Engineers can blow bridges and houses |
| Claymore drill | Engineers lay claymore fields |
| K9 kennel | K9 teams, quieter dogs after a second level |

Order in the tree (era 1 → 3): Suppressors I, Flare pistols, Marksmanship → Night vision I, Body armour, Suppressors II → Explosive rounds, Night vision II, Thermal sights, Laser designator.

No smoke grenades for infantry: smoke does nothing against the dead (Reinder, 2026-12-13). Recon keeps a smoke grenade only as flavour for breaking line of sight with people, it has no gameplay effect on hordes.

### 4.1 Flares: light as a weapon and as a lure

The dead react to sound and bright light (GDD §4). Flares use both sides of that:

- **Illumination:** a squad fires a flare over an area. For ~20 s everything under it is lit: MG teams, MG nests and snipers can see and shoot at full accuracy without searchlights. Bigger and longer flares come from the light mortar (§3.8), mortar pits, artillery illumination shells (artillery branch) and helicopter flares (air branch).
- **Lure:** fire flares *away* from the base, onto a field or across a river, and nearby dead turn towards the light. Used to pull a horde off a weak wall, into a kill zone or away from a recon team. Chained flares keep them moving.
- **Trade-off:** a flare over your own wall lights up the attackers *and* draws more of them. The order panel shows the lure radius before firing.
- **Visual:** red or white flare on a small parachute, swaying shadows that move with it, falling sparks, smoke trail that drifts with the wind.

### 4.2 Laser designation for precision strikes

- With the *Laser designator* node, snipers, recon teams and forward observers get a **Designate target** order: they paint a spot (a horde core, a bridge, a wrecked convoy) from far away, while staying hidden.
- A **rocket launcher** (MLRS, artillery doc §3.8) or an attack helicopter (air branch) can then fire **precision-guided rockets** on that spot: almost no scatter, can be used closer to your own lines than normal barrages.
- The designator must keep line of sight until impact; if the team is spotted or has to flee, the strike falls back to normal scatter.
- **Visual:** a thin laser beam visible through night vision and in rain or dust, a pulsing marker on the target, the rocket trails curving onto it.

## 5. Interfaces with other branches

- **Vehicles:** APCs carry one squad (built); all vehicles come with their own crews (crews are not infantry squads). Engineers repair vehicles in the field.
- **Air:** air assault platoon and forward observer depend on helipads and jet strikes, both in the game.
- **Artillery:** snipers, recon teams, forward observers and drone teams are the spotters artillery needs.
- **Fortifications:** squads man walls, walkways and towers; engineers build the obstacles outside them.
- **Power and economy:** soldiers eat food and need beds; ammo comes from High Command and the supply depots.

## 6. Decisions (2026-12-13)

1. **Bitten soldiers** are not brought back to the base, so they are lost at once. No infection inside the walls.
2. **No flamethrower infantry.** Flame stays in the fixed flamethrower bunker (GDD §6).
3. **K9 team stays in.**
4. **Stairs are the only way up** a wall for soldiers (2026-12-20).
