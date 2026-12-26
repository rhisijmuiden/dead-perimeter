# Dead Perimeter — Game Design Document

Version 0.3 · 2026-12-24 (first version 2026-12-13)

This is the design: what the game should be. What is already built, with exact numbers, is in `docs/ARCHITECTURE.md`; where the two differ on something built, that document wins. Unit designs are in `docs/units/` (each starts with what is built and what is not).

**Where the game stands (2026-12-24, `test` branch)**

| Area | Built | Not built yet |
|---|---|---|
| World | Random 768 × 768 m map with two rivers, a lake, bridges, villages, petrol stations and forests; day and night; forest clearing; the coal plant with its old power line | Other capturable sites |
| Base | 7 wall tiers with upgrade in place, gates, stairs, trenches, minefields, HQ bunker, barracks, tents to huts | Named zones, razor wire, hedgehogs, burnable barriers |
| Defence | MG towers, automatic turrets, CIWS, searchlights, mortar pit, howitzer, MLRS, illumination shells | Sniper tower, siren tower, flamethrower bunker |
| Units | Rifle squads, sniper teams, 4×4, MRAP, APC, tank, fuel tanker, MLRS truck, outpost truck that unfolds into a quiet outpost | Special forces, recon teams, other squads and vehicles |
| Air | Scout helicopter flights, jet strikes, attack helicopters, airstrip with Spectre gunship and gunner seat, drones, aerostat | Own transport helicopters, own jets, aerial mines |
| Economy | Supply line with command rating, supply depots, survivors, research, fuel runs from petrol stations, the coal plant with its old high-voltage line, wind power, batteries, generators, switchboard | Solar, substations, coal mine, regional pumping station and water treatment |
| Modes | Survival, Creative, fog of war toggle | Rush timer and other settings, saving, scenarios |
| Around the game | EN + NL, graphics presets, first sounds | Night report, radio, photo mode, installer, in-game updater |

## 1. Pitch

Build a fortress, keep the lights on, survive the night.

Dead Perimeter is a base-building and defence strategy game for Windows. You start with a handful of survivors and a few crates of scrap in the middle of a large, open map. During the day you build, farm and expand. At night the dead come out of the treeline in slow, endless waves, and everything you built has to hold. The louder your base is, the more of them come.

**Pillars**

1. **Build, then hold.** The fun is designing a fortress that works: nested walls, buffer zones, kill corridors, MG nests with overlapping fields of fire.
2. **Noise is the enemy.** Every generator, gunshot and engine draws attention. Growth and safety pull in opposite directions.
3. **Grounded, not silly.** Walking Dead–style dead: slow, numerous, relentless. Real-world weapons and vehicles. No mutants, no lasers, no Tesla coils.
4. **Management without micromanagement.** Buildings run themselves once staffed and supplied. The player decides *what* and *where*, never clicks every worker.

**Non-goals:** special zombies (spitters, jumpers, screamers, tanks-with-legs), sci-fi weapons, per-unit inventory management, survival meters per survivor.

### 1.1 Story

The outbreak went global in weeks. Cities fell, governments went dark. What is left of the army holds out in a few heavily fortified bases and is trying to take the country back one sector at a time.

You are a **field commander**. High Command drops you in a sector with a small detachment and one order: *establish a forward base and hold this area.* You are not alone: you have a radio line to **High Command** at the main army base. Perform well (kill the dead, hold the line, rescue survivors, capture key sites) and High Command sends you more: troops, vehicles, artillery, helicopters, drones. Perform badly and the supply flights get rarer.

This also explains where tanks come from: you don't build them, High Command delivers them.

## 2. Camera and presentation

- 3D world with a fixed-pitch angled top-down camera (~50–55°), isometric feel. Pan with WASD/edge-scroll, zoom, rotate in 90° steps.
- Detailed, grimy, modern-military look. Day/night cycle with real lighting: searchlights, muzzle flash, fire, explosions and smoke are the visual showpiece.
- Map of **768 × 768 m** (384 × 384 cells), fully **randomly generated** from a seed (see §2.1). The first draft aimed for 4×4 km; ranges and speeds are compressed to fit instead.

### 2.1 The map and terrain

- Every new game generates a new map: hills, forests, fields, **rivers and lakes**, roads, villages with houses, farmsteads, **petrol stations**, and points of interest (coal plant, coal mine, military depot, hospital).
- **You choose where to build your base** (plan: you arrive by convoy and pick a location; as built the command post stands on the most open spot near the centre and you build around it).
- **The dead cannot swim.** Water is a natural wall. A river with one bridge makes that bridge your only entry point: build a defence line with a fence and a big gate at your end of the bridge. Hills slow the dead down and give towers extra range.
- **Bridges as an emergency brake** (plan): any bridge can be rigged with demolition charges (research) and **blown up** when a mega-horde heads for it; rebuilding costs materials and time, and it also cuts your own road. Late research adds a **lift / drawbridge** you can build or retrofit: raise it at night or when a horde approaches, lower it for convoys. Blowing a bridge is extremely loud.
- **Buildings on the map** (houses, barns, petrol stations) can be scavenged, demolished for materials, or taken over and fortified.
- **Capturable sites** (decided 2026-12-13; the coal plant comes first): several per map, each overrun by the dead and cleared with a military operation. Each gives a lasting bonus once held:
  - **Coal plant + coal mine** (the biggest): massive power, massive noise. The plant is built (2026-12-25): 140 dead to clear, 250 kW, one per map. The mine is not, so the plant needs no coal yet
  - **Military depot**: ammo and CP bonus, cheaper requisitions
  - **Hospital**: survivors heal faster, more survivor arrivals
  - **Farmstead / grain silo**: food bonus
  - **Water treatment plant**: water bonus
- **Petrol stations** (built) hold a finite 800 to 1,400 L. Claim one by getting there without the dead around, and set up a **fuel run**: an unarmed fuel tanker drives back and forth by itself, by day only, until it is empty.

### 2.2 Visual detail rules

Reinder cares about details; these are hard rules for art and VFX:
- **Weapons fire where they point.** Muzzle direction, turret rotation and tracer direction always match; turrets rotate to the target before firing, with a field-of-fire cone.
- **Fire burns for a while and then dies down.** Burning objects give off thick **black smoke** that drifts with the wind; fire goes out after a time based on fuel (a barrel shorter than a fuel depot), leaving a smouldering, smoking ruin and scorch marks.
- Explosions throw debris and dust, leave craters; trees splinter and fall.
- Lights cast real light at night (searchlights, fires, headlights, muzzle flash).

## 3. Core loop

```
Day:   scavenge  →  build / expand  →  pump, store, receive HQ supplies  →  research  →  requisition from High Command
Dusk:  man the walls, restock ammo, close the gate
Night: horde attacks, scaled by noise  →  repair  →  count losses
```

A day lasts ~12 real minutes (8 day, 4 night) at normal speed; speed controls ×1/×2/×3 plus pause. Build mode works while paused.

## 4. The dead

- **One zombie type**, with visual variety (clothing, decay) but the same rules. Speed: slow shamble, short jog bursts when they have a target in sight. That is it.
- They are dangerous through **numbers**: they pile up against walls, damage fences over time and climb over each other on a breach.
- **Hordes**: wanderers and small groups by day (sometimes a real daytime horde), the big attacks at night.
- **Roaming hordes** (built: from day 2 one a day, 30 + 15 per day, at most 200) and **mega-hordes** (plan: far larger) live on the map and drift slowly between areas. They are visible only when spotted (see §7.1). Too much noise, an explosion or artillery fire close by can pull one towards your base. Every few nights a "migration" horde crosses the map.
- **Escalation**: hordes keep growing over time. Built: 35% more every night. Plan: set by the **rush timer** at the start of a game (§11).
- **Senses:** the dead react to **sound and bright light only**. They follow a noise source as long as it lasts: a helicopter taking off pulls everything below its flight path along with it. Searchlights help your guns but are visible from far away.
- Pathing: flow-field towards the nearest noise or light source / weakest wall section. Built for thousands of agents (see §12).
- **Bodies** (decided 2026-12-13): a killed zombie falls and its body stays for 30–60 s, then sinks into the ground and fades. Visible bodies come from a fixed pool (oldest goes first when it is full), and a cheap blood/scorch decal stays a while longer. Artillery or an explosion throws bodies around and leaves craters (phase 3 effects). Keeps big wipes readable without slowing the game.

### 4.1 Noise system

Every source emits noise with a radius and a strength. The base has a **Noise Level** (0–100) shown permanently in the HUD.

| Source | Noise |
|---|---|
| Diesel generator | high, constant |
| Coal plant | very high, constant |
| Windmill | low |
| Gunfire (MG nest) | high, while firing |
| Explosions | very high, spike |
| Helicopter | very high, moving: the dead follow it |
| Jet airstrike | extreme, short |
| Searchlights / floodlights | no sound, but light attracts at night |
| Vehicles | medium while moving |
| Workshop / construction | medium, daytime |

Night horde size = base size factor × Noise Level × night number curve. Noise also decays: a quiet day lowers the next night's horde. Mitigation: walls of earth/concrete dampen noise, silencers (research), building industry in the inner ring.

## 5. Base building

- **Grid-based placement** on terrain (2 m cells) with free-drawn wall lines (click-drag), auto-corners and auto-gates.
- **Fences and walls**, each tier unlocked in the research tree:

| Tier | Fence / wall | Walkway |
|---|---|---|
| 1 | Crowd-control barriers with barbed wire | no |
| 2 | Wooden stake fence | no |
| 3 | Chain-link fence with razor wire | no |
| 4 | Full wooden fortress wall (palisade) | yes |
| 5 | Steel/iron fencing (welded panels) | no |
| 6 | Concrete barriers (T-walls) | yes |
| 7 | Reinforced concrete wall | yes, wide |

- **Tier 7 is close to unbreakable** (2026-12-20): the dead do a tenth of the damage to it and go looking for a gate or weaker section.
- **Stairs** (2026-12-20) are the only way for soldiers onto a wall.
- **Upgrade in place**: select a wall section (or a whole zone loop) and click *Upgrade*. Builders rebuild it to the next researched tier without demolishing; the section stays partly defended during the upgrade. Same for gates and towers.
- **Nested fortresses**: any closed wall loop becomes a *zone*. Zones can be named (Outer Ring, Farm Belt, Keep). The game shows which zones are sealed and which are breached. Buffer zones between rings are a core tactic: the dead get stuck in an empty ring while the inner wall shoots down at them.
- **Gates** on roads open and close (animated); automatic close at dusk or when the dead approach (toggle). Vehicles need a road and a gate.
- **Walkways** on wooden fortress walls and concrete walls: guards **patrol along the walls** on a route you draw, and MG nests can be mounted on top.
- **Repair** is automatic by assigned builders, using materials from storage.

### 5.1 Core mechanics update (Reinder, 2026-12-13 evening)

Core mechanics come first; extra 3D effects and polish come later.

- **The base is a military forward base.** It is in constant contact with High Command, which delivers the big gear.
  - **Food arrives as ration deliveries** from High Command (truck or heli, on a schedule, more when you have more people).
  - **Farms are an optional research** (*Self-sufficiency*) for players who want to stop depending on deliveries, for example once the region is restored (§9.2).
- **Headquarters bunker.** The command post grows into a large reinforced-concrete **HQ complex** inside the main wall.
  - Researchers work inside it, and you can build add-ons on it.
  - A **helipad on the roof** is the first landing spot for the scout helicopter.
  - Outside the HQ but inside the walls you put **barracks and tents** for your troops.
- **Upgrade a whole wall at once.** Besides a section, you can select a whole wall loop and upgrade it in one order, which is a bit more efficient.
- **Cheap perimeters with sensors.** Big areas (an airfield) do not need concrete all round.
  - A light fence with **motion sensors** raises an alert, and a **drone** flies out to look.
  - A **radar tower** and long-range scanning come from research.
- **Minefields.** The player can lay a minefield in front of the fences. It also works as an early warning (a blast = alert on the map). This is in addition to the aircraft-dropped minefields.
- **Automatic turrets** (research). An MG nest can be upgraded to an AI-guided turret that raises an alert on detection and then fires by itself, without a gunner.
- **On the walls:** MG nests, **miniguns / CIWS** for a wall of bullets when a horde gets close, and **armed soldiers** standing guard.
- **Tanks and heavy vehicles work outside the fort.** They park near it and drive out to wipe hordes beyond the fences.
- **Light tactical vehicle with a .50 cal** on the roof (4×4, generic, no brand): a fast patrol and recon vehicle, between the gun truck and the MRAP.
- **Roads and paths.** The player can lay roads and paths in the base; vehicles prefer them.
- **Recon aerostat.** A large, slow, almost silent unmanned balloon/airship. It hangs over an area for a long time and scans it in detail; it can be moved slowly to another area. The quiet alternative to drones and helicopters for watching a region.
- **Long-range artillery** stays central: big guns wipe spotted hordes at a distance (§6.2).
- **Research takes time.** A node takes about 1–5 real minutes, not an instant click, but never a grind.

## 6. Defence

All weapons are real-world inspired, generic names, no brands.

| Tier | Defence | Notes |
|---|---|---|
| 1 | Rifle position, spike traps, barbed wire | Cheap, quiet-ish |
| 2 | MG nest (wall-mounted), watchtower + searchlight | Needs ammo, searchlight needs power |
| 3 | Heavy MG nest, mortar pit, flamethrower bunker | Fire spreads, burn zones |
| 4 | Claymore fields, autocannon emplacement, CIWS minigun (built) | Loud, very effective |

Defences need **ammo** (delivered by High Command: supply line, depots and a daily drop; distributed automatically) and some need **power**. Searchlights double hit chance at night.

**Smoke counts.** Smoke from big impacts (105 mm and up, bombs), collapses, burning buildings and burning wrecks hides what is behind it: guns and riflemen cannot pick a new target through thick smoke and hit less through thin smoke; drones and eyes cannot see into it (research a drone thermal camera and drones see through it). Radar, motion sensors and thermal sights (gunship, attack helicopter) are not fooled. For the dead it only dims light (a searchlight behind a smoke column does not draw them); sound carries through. It cuts both ways: a burning building next to the wall can blind that MG tower for a minute. There are no smoke shells: smoke only comes from what is already burning or blowing up.

**Obstacles** (cheap, no crew, slow the dead down so the guns can work):
- Razor-wire coils (concertina wire), rolled out in long lines
- Czech hedgehogs and tank traps
- Spike strips and stake fields
- Trenches (built: a cell holds 4 dead, then the rest walk over them) and ditches (later: flooded ditches next to a river)
- Burnable barriers (set on fire when a horde piles up)

### 6.1 Towers

Towers are separate buildings with one clear function each, all upgradeable.

| Tower | Function |
|---|---|
| Watchtower | Vision range, spots hordes earlier |
| Searchlight tower | Lights up an area at night (needs power) |
| Sniper tower | Long range, slow fire, picks off stragglers quietly (low noise) |
| MG tower | Short range, high damage, loud |
| Radio mast | Attracts survivors (built). Will double as the base **radio** (§11.3) |
| Radar station | Scans an area for groups of the dead. Upgradeable to scan bigger areas (built, 150 m up to 495 m). Needs power |
| Siren tower | Deliberately makes noise to lure hordes away to a decoy point |

### 6.2 Artillery

Long-range fire support for hordes that are spotted far from the base.

- Buildings: mortar pit (30–300 m, built) → howitzer (100 m to the whole map, built) → heavy artillery (late game). Mobile: rocket artillery (MLRS, next). Details: `docs/units/artillery.md`.
- A target needs a **spotter**: anything of yours that sees it, or a radar or sensor contact. Order a barrage on a spotted horde, choose shell type (HE built; illumination next; incendiary later). No smoke shells (decided 2026-12-13); smoke from impacts and fires still blocks sight, see "Smoke counts".
- Very effective, very loud: a barrage can thin a mega-horde before it arrives, or pull a different one towards you. That trade-off is the point.
- **Minimum range** (decided 2026-12-13): artillery cannot be used for close combat. Mortar 30 m, howitzer 100 m, heavy artillery and MLRS ~200 m minimum distance from the gun; the target marker shows the dead zone.
- **Friendly fire**: only heavy artillery and the MLRS can damage your own walls and buildings when aimed too close; the target marker shows a warning. Mortars and howitzers never hit your own base.
- **Destructible terrain**: shells knock down and splinter trees, set forests on fire, leave craters and scorch marks, and wreck buildings and vehicles on the map.

## 7. Units

All troops, vehicles and aircraft are **requisitioned from High Command** (§7.5) and delivered to your base. Soldiers need a free bed (barracks, tents, bunker). Plan: cheap militia armed from your own survivors. Units get orders by squad, not individually.

| Tier | Unit | Role |
|---|---|---|
| 1 | Armed survivors | Wall guards, cheap |
| 2 | Soldiers | Trained riflemen, better accuracy |
| 3 | Special forces | Small squads, sorties outside the walls, scavenge raids |
| 4 | MG vehicle (light armoured car) | Patrols roads, horde thinning |
| 5 | APC | Transports squads, captures sites |
| 6 | Main battle tank | Late game, very loud, clears the coal plant area |

Orders: *Guard zone*, *Man wall section*, *Patrol route*, *Sortie to marker*, *Return*. Units draw ammo from the global stock.

### 7.1 Recon

- **Recon teams / snipers** (2–3 units) can be sent out to a spot on the map to **bivouac**: they dig in, stay hidden and reveal the area around them (fog of war).
- They spot roaming hordes, report size and direction, and act as spotters for artillery.
- If they are found they retreat; if they are cut off you can send a vehicle to extract them.
- Later research: observation posts (fixed buildings outside the walls) and drones.

### 7.2 Outposts (built 2026-12-25)

Small forward bases anywhere on the map, built for **early warning**, not for fighting.

- Send an **outpost kit** vehicle (a truck with everything packed) with a few soldiers to a spot; they unfold a mini-base there.
- Typical outpost: a **radar station**, a small windmill and a few solar panels, a battery, a tent, light defence (razor wire, one sniper or MG position).
- Designed to be **quiet and camouflaged**: low noise, no searchlights, camo netting. A loud outpost becomes a horde magnet.
- Outposts extend your vision and radar range, report hordes early, and give artillery spotting far from the main base. They can be packed up and driven back.
- **As built:** the outpost truck costs 100 CP, unfolds in 60 seconds at least 60 m from the command post and packs up in 30. Radar 100 m, sight 60 m, one machine gun that holds its fire until the dead find it: from 30 m, or 15 m under camouflage netting (research). Once it fires they hear it from 60 m. Not built: upgrades (bigger radar, more panels), razor wire that stops anyone, a sniper.

### 7.3 Air wing

- **Helipads** (built, at most 4) hold one helicopter each, which rearms on its pad. Realistic limits: a few pads, not forty Apaches.
- **Attack helicopter** (Apache-style, horde thinning): built. **Scout helicopter**: built as High Command flights that drop a siren decoy or two bombs. **Transport helicopter** of your own (outpost kits, rescues): plan.
- **Routing** (decided 2026-12-13): helicopters fly straight to the target. Optional (plan) **quiet route** toggle per flight: the route avoids known hordes and the base, so the noise trail does not lead the dead home.
- Every take-off is loud: hordes follow helicopters. Used well, that is a tool (pull a horde away from a weak wall); used badly, you lead them home.
- **Jet airstrikes** can be called in from High Command for very large hordes (bombing runs, CP cost, cooldown). Extremely loud.
- **Your own airstrip** (built): room for one **Spectre gunship** that circles an area with three guns; you can take the gunner seat with a thermal view. Plan: control tower and hangars for a small number of own jets.

### 7.4 Vehicles and garages

- **Garages** and **vehicle hangars** park and repair your vehicles (trucks, armoured cars, APCs, tanks). Each has a fixed number of bays, so your fleet size grows with what you build.
- Vehicles outside a garage slowly lose condition and are exposed.

### 7.5 High Command and requisitions

- **Command Points (CP)** are earned by: killing the dead, surviving a night with walls intact, repelling a horde, rescuing survivors, capturing sites (coal plant, mine, depots), completing High Command objectives ("hold sector 4 for 3 nights").
- **No ranks** (decided 2026-12-24): the first design had Command Ranks that unlocked gear. Dropped, because **research** already unlocks the gear and CP pays for it.
- **Command rating** (built, 0–20): +1 per night held, +1 without a breach, +1 per 250 kills. Every level speeds up the supply line and brings more survivors.
- The **Requisition** screen (radio room) works like a catalogue: pick an item, pay CP, choose a drop-off point.
- **Delivery** (built: troops by helicopter, vehicles by road convoy): by truck convoy over the road (needs a gate), by cargo helicopter (needs a **helipad**), or by parachute airdrop (anywhere, lands a bit off-target). Deliveries take a short in-game time and can be lost if the drop zone is overrun.

The order in which gear should arrive (through research cost and prerequisites):

| Step | Gear (examples) |
|---|---|
| 1 | Soldiers, ammo crates, supply drops (food, materials, fuel) |
| 2 | Special forces squad, MG armoured car, mortars |
| 3 | APC, howitzer battery, transport helicopter |
| 4 | Main battle tank, attack helicopter (needs helipad), recon drones |
| 5 | Armed drones, heavy artillery, airstrike (one-off, very loud) |

- **Helicopters**: with a helipad you can order your own helicopters (§7.3).
- **Drones**: order them from High Command, or build **drone stations** (built, one drone each); a **Drone Operator Room** for patrol routes is the plan. Drones scout wide areas, reveal roaming hordes, spot for artillery and (late) carry small munitions. No micromanagement: assign a drone to a patrol area and it reports.
- **Pacing / no grinding:** a night pays 10 + 5 × night number, +5 without a breach, and 0.2 per kill, in CP and RP at once (built). Settings can speed this up (§11.1).

## 8. Survivors and staffing

- Survivors arrive on their own through the day (built: 3 a day, more with command rating and radio masts, fewer after deaths). No free bed means no entry. Plan: rescues from points of interest.
- Every survivor has a **name and a portrait** (decided 2026-12-13), so losses hurt. No individual needs: no hunger, thirst or mood per person.
- Each building has **job slots**. Survivors fill slots automatically by priority (player sets a priority per building category: e.g. Food > Defence > Research). No per-survivor scheduling.
- Survivors have a single **Morale** value for the whole base (food variety, water, power, recent deaths, sleep quality in housing). Low morale slows work; very low morale makes people leave.

## 9. Resources (proposal)

Seven physical resources, kept deliberately small. All shown in the top bar.

| Resource | Produced by | Used for |
|---|---|---|
| **Food** | **Ration deliveries from High Command** (default), scavenging; fields + farmhouse, greenhouse, livestock pen only after the *Self-sufficiency* research | Survivors eat daily |
| **Water** | Groundwater pump (power or hand pump), rain collector, water tower for storage | Survivors drink, fields irrigate |
| **Power** | Windmill, diesel generator, solar (late), captured coal plant | Pumps, searchlights, workshops, greenhouses |
| **Materials** | **Supply line from High Command** (steady per minute, faster with command rating), supply depots; later scavenging, sawmill (wood), scrapyard, the coal mine supplies steel | Building and repairs |
| **Ammo** | High Command supply line, supply depots and a daily drop that grows; later an ammo workshop and scavenging | Defences and units |
| **Fuel** | High Command supply line, supply depots and daily drop, petrol stations on the map (fuel tanker); small refinery (late) | Generators, vehicles, helicopters |
| **Survivors** | Arrivals | Workforce, researchers and units |

Plus two **progress currencies**, not stored in warehouses: **Command Points** (requisitions, §7.5) and **Research Points** (§10).

**Storage:** each resource has a cap set by storage buildings (warehouse, cold store for food, water tower, fuel tank, armoury for ammo). Excess is lost. Storage is a target: the dead don't care, but fire does.

**Logistics without micromanagement:** resources are global per connected base (no carrying), *but* buildings outside your walls are only productive while their zone is safe. A breached farm zone stops producing. That keeps the map and walls meaningful without hauling clicks.

### 9.1 Power grid

- Built so far: poles, power pylons and HV pylons as upgrades of each other, windmill → large windmill → wind turbine, batteries, 30 kW generators, the switchboard. When power is short the defences go first (2026-12-22).
- Power is a real network: producers and consumers connect via **power lines on pylons**, drawn like walls.
- Every pylon has a reach; line segments can be cut by fire or breached zones.
- **Two voltage levels:**
  - **Distribution lines** (small wooden/steel poles): short reach, inside and around a base.
  - **High-voltage lines** (large lattice pylons, research): long reach, carry big power between bases. A **substation** connects HV to a local grid.
- **Linked grids:** separate grids (main base, outposts, captured sites) can be joined by HV lines into one regional grid that shares production and batteries, or kept apart on purpose (an isolated outpost stays up when the main grid fails). The grid overlay shows each grid and its links.
- **Existing infrastructure:** the generated map has the remains of the old national grid: HV pylons, lines and substations, partly collapsed. Send engineers to **repair** them (materials + time, zone must be safe) instead of building new ones. A repaired HV corridor is the fastest way to bring a captured coal plant's power home. *(Built 2026-12-25 for pylons: any soldier or vehicle does it, 40 materials each. Substations are not built.)*
- Grid UI overlay shows supply vs. demand per network, and which buildings are unpowered.
- **Sources**, in order of how you get them:
  - **Diesel generators**: delivered by High Command at the start. Reliable but loud, and they burn fuel.
  - **Small windmills** → **large wind turbines** (research): quiet, output depends on wind.
  - **Solar panels** → efficient solar (research): daytime only, silent.
  - **Battery banks** store surplus wind and solar power; bigger and more efficient tiers in research.
- **Switchboard (automatic power management):** set the order in which sources are used, once, and the base runs itself. Default: wind + solar → batteries → generators. Generators only start when batteries are empty, there is no wind and it is night. Rules can be tweaked (e.g. "keep batteries above 20%", "never run generators at night because of noise", per-building priority so searchlights and pumps stay on first).
- **Mid:** a **wind park** outside the inner ring, connected with pylons. **Late: capture the coal plant** and the **coal mine** that feeds it: a big point of interest on the map, overrun by the dead, cleared with a military operation. Massive power, massive noise. HV lines carry it to your base and to other bases and outposts.

### 9.2 Restoring the region

Holding the coal plant is the start of the late game: you turn the lights back on for a whole area.
- With enough power on the regional grid you can restart **regional utilities** found on the map: a **groundwater pumping station** (water for every connected base, replaces local pumps) and the **water treatment plant**.
- Every base, outpost and site you connect counts as **restored territory**. Restored territory raises your command rating faster, attracts more survivors and unlocks bigger High Command operations.
- The loop: capture a site → repair the HV corridor → power utilities → expand to the next area. Power lines are also a weak point: hordes and fire can cut them, so they need guarding.

## 10. Research tree (proposal)

Every wall, tower and upgrade comes from the research tree.

- **Research Points (RP)** are earned from the same actions as Command Points, both at once (decided 2026-12-13): defending the base, kills, surviving nights, objectives. Nodes cost RP.
- **Researchers** turn RP into finished research. You start with 1–2. Assign a building (e.g. an **army tent designated "Research"**, later a field lab) and set how many survivors work there. More researchers = faster progress.
- Researchers have a **skill level** (Novice → Specialist → Expert). Smarter researchers work faster; skill grows over time, and High Command can send scientists as a requisition.
- One node in progress at a time per research building; a queue so you don't have to babysit it.

As built: 45 nodes in four branches (construction, defence, economy, intel), 1–5 real minutes per step, no eras. The lists below are the design of seven branches; new nodes go into the four that exist. Nodes are visible in advance so players can plan.

**Construction**
Crowd barriers + barbed wire (start) → Razor-wire coils → Wooden stake fence → Chain-link + razor wire → Tank traps and hedgehogs → Lift bridge / drawbridge → Wooden fortress wall + walkways → Opening gates → Steel fencing → Concrete barriers → Reinforced concrete wall → Fire-resistant materials → Noise-dampening berms

**Defence**
Rifle positions → Watchtower → MG nest / MG tower → Searchlight tower → Sniper tower → Heavy MG → Flamethrower bunker → Claymore fields → Autocannon emplacement → Siren tower

**Recon & Artillery**
Scouting → Recon teams (bivouac) → Demolition charges (bridges) → Mortar pit → Illumination rounds → Howitzer emplacement → Rocket artillery (MLRS) → Incendiary shells → Observation posts → Heavy artillery emplacement → Drone spotting

**Military**
Militia training → Barracks + soldiers → Armoury (auto resupply) → Radio room (requisitions) → Garage → Vehicle hangar → Drone Operator Room
(Research unlocks; the units and vehicles themselves come from High Command for CP.)

**Agriculture & Water**
Field crops → Hand pump → Groundwater pump (powered) → Irrigation → Livestock → Greenhouse → Cold storage → Water tower

**Power & Industry**
Power lines and poles → Small windmill → Solar panel → Battery bank → Switchboard automation → Large wind turbine → Efficient solar → Large battery bank → Fuel runs (petrol stations) → High-voltage pylons + substation → Grid repair (existing HV) → Coal plant operations (unlocks capture) → Coal mine operations → Regional utilities (pumping station, water treatment) → Small refinery → Silencers & noise control

**Intelligence & Air**
Radar station (vehicles) → Radar: people scan → Radar: dead scan → Radar range upgrades → Outpost kit → Camouflage netting → Helipad + hangar → Scout / attack / transport helicopters → Airstrike uplink → Runway and control tower (own air base)

## 11. Game modes and difficulty

- **Survival (main mode):** endless, score = nights survived.
- **Creative** (built): stocks never run out, everything unlocked, people for every job, hordes on/off or sent on the spot, and the command post cannot fall. For building the fortress of your dreams and then testing it.
- **Scenario (later):** hand-made maps with goals (hold 20 nights, capture the coal plant by night 15).

### 11.1 New game settings

Built so far: the map seed, fog of war and the game mode (Survival or Creative). The rest is the plan.

Every setting can be changed on the *New Game* screen; presets (Relaxed, Standard, Hardcore, Creative) fill them in.

| Setting | Options |
|---|---|
| **Rush timer** | How fast hordes grow: Slow / Normal / Fast / Custom (nights until the first big horde, growth % per night) |
| Grace period | Number of nights without attacks at the start (0–10) |
| Daytime hordes | Off / Rare / Normal / Frequent |
| Roaming mega-hordes | Off / Few / Many |
| Noise sensitivity | Low / Normal / High |
| Starting resources | Low / Normal / High |
| **Per-resource unlimited** | Toggle per resource: e.g. unlimited materials but normal food |
| Research | Normal / Fast / All unlocked |
| Command Points rate | Normal / Fast / Very fast (anti-grind) |
| Map size and seed | Small / Medium / Large / Huge, seed field |
| Ironman | One save, no reloading |

- (Not built) Save and load anywhere; autosave each dawn. Optional **Ironman** toggle at new game: one save, no reloading (decided 2026-12-13).

### 11.2 Night report and replay (plan)

Every dawn opens a short **night report** (skippable, always available from the log):
- Kills, losses (named survivors who died), ammo and fuel used, damage to walls and buildings, CP and RP earned.
- A **replay map**: a fast-forward top-down playback of the night showing the horde's routes, where walls were hit and **where they broke through**, plus a heatmap of pressure per wall section. One click jumps the camera to a weak spot so you can fix it.
- Best defender of the night (tower, unit or survivor) for a bit of pride.

### 11.3 Radio and photo mode (plan)

- **Radio:** the radio mast lets you tune in. You hear High Command orders and objectives, other survivor groups calling for help, scraps of news from the outbreak and the occasional strange broadcast. Short voiced or text messages, used for atmosphere and **small story moments** (a rescue request, a warning about a horde, a reward for holding a sector). Never interrupts play; messages queue in a radio log.
- **Photo mode:** pause the game, free camera, depth of field, time of day and weather sliders, hide HUD, filters in the house style, save screenshot. Made for the explosions and burning hordes.

## 12. Technology

| Area | Choice |
|---|---|
| Engine | **Godot 4.8** (latest stable, released 10 Dec 2026), Forward+ renderer, Vulkan / D3D12 on Windows |
| Gameplay code | **C++ via GDExtension** (godot-cpp matching 4.8), built with SCons + MSVC/Clang; GDScript only for UI glue and tools |
| Horde simulation | C++ data-oriented: flow fields on the grid, spatial hash, agents in flat arrays; rendering with MultiMeshInstance3D + vertex-animation textures so thousands of dead stay cheap |
| VFX | GPU particles for fire, smoke, muzzle flash, explosions; decals for scorch marks |
| Target | Windows 10/11 x64; target 60+ fps at 1080p on an RTX 3060 during a full night (measured 2026-12-24: 91–97 fps on High) |
| i18n | English default, Dutch translation from day one (Godot `TranslationServer`, CSV/PO files); no hardcoded strings |
| Updater | (Step 4; as built the Info screen only shows the version) In-game **Info** screen: current version, "Check for updates", "Update now". Pulls from **GitHub Releases**: `main` builds publish as stable releases, `test` builds as pre-releases. Channel switch (Production / Test) in the Info screen. Downloads are verified (SHA-256 + signature) before replacing files; a small launcher swaps files and restarts the game |
| Branches | `main` = production, `test` = test channel; work goes via PRs into `test`, then `test` → `main` for a release |
| CI | GitHub Actions: build Windows export, run C++ unit tests, attach build + checksums to the release |

## 13. Roadmap

1. **Design and house style**: done.
2. **Playable prototype**: done.
3. **Expand, core mechanics first**: slices 3a to 3f and all six graphics phases are done, plus walls and orders, power upgrades, air and artillery, and the balance passes for materials, survivors, ammo, fuel, power and water. **Remaining content** (order agreed 2026-12-22): MLRS and illumination shells, petrol stations and the coal plant with its high-voltage line, quiet outposts and Creative mode are done.
4. **Release and updater:** Windows installer, Info screen, update from GitHub Releases, Production/Test channel.

Everything else marked *plan* in this document comes after that, unless Reinder moves it forward.

## 14. Open questions

None. The last one, Command Ranks, was settled on 2026-12-24: dropped (§7.5).
