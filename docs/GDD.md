# Dead Perimeter — Game Design Document

Version 0.2 (draft for review) · 2026-12-13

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
- Large map (target 4×4 km for a standard map), fully **randomly generated** from a seed (see §2.1).

### 2.1 The map and terrain

- Every new game generates a new map: hills, forests, fields, **rivers and lakes**, roads, villages with houses, farmsteads, **petrol stations**, and points of interest (coal plant, coal mine, military depot, hospital).
- **You choose where to build your base.** There is no fixed start spot: you arrive by convoy and pick a location.
- **The dead cannot swim.** Water is a natural wall. A river with one bridge makes that bridge your only entry point: build a defence line with a fence and a big gate at your end of the bridge. Hills slow the dead down and give towers extra range.
- **Buildings on the map** (houses, barns, petrol stations) can be scavenged, demolished for materials, or taken over and fortified.
- **Capturable sites** (decided 2026-12-13): several per map, each overrun by the dead and cleared with a military operation. Each gives a lasting bonus once held:
  - **Coal plant + coal mine** (the biggest): massive power, massive noise
  - **Military depot**: ammo and CP bonus, cheaper requisitions
  - **Hospital**: survivors heal faster, more survivor arrivals
  - **Farmstead / grain silo**: food bonus
  - **Water treatment plant**: water bonus
- **Petrol stations** hold diesel and petrol: claim one and set up a **fuel run**: a truck drives back and forth automatically until it is empty.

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
- **Roaming mega-hordes**: large hordes (500–5,000) live on the map and drift slowly between areas. They are visible only when spotted (see §7.1). Too much noise, an explosion or artillery fire close by can pull one towards your base. Every few nights a "migration" horde crosses the map.
- **Escalation**: hordes keep growing over time. How fast is set by the **rush timer** at the start of a game (§11).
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
| 4 | Claymore fields, autocannon emplacement | Loud, very effective |

Defences need **ammo** (delivered by High Command, stored in the armoury, distributed automatically) and some need **power**. Searchlights double hit chance at night.

**Smoke counts.** Smoke from big impacts (105 mm and up, bombs), collapses, burning buildings and burning wrecks hides what is behind it: guns and riflemen cannot pick a new target through thick smoke and hit less through thin smoke; drones and eyes cannot see into it. Radar, motion sensors and thermal sights (gunship, attack helicopter) are not fooled. For the dead it only dims light (a searchlight behind a smoke column does not draw them); sound carries through. It cuts both ways: a burning building next to the wall can blind that MG tower for a minute. There are no smoke shells: smoke only comes from what is already burning or blowing up.

**Obstacles** (cheap, no crew, slow the dead down so the guns can work):
- Razor-wire coils (concertina wire), rolled out in long lines
- Czech hedgehogs and tank traps
- Spike strips and stake fields
- Trenches and ditches (later: flooded ditches next to a river)
- Burnable barriers (set on fire when a horde piles up)

### 6.1 Towers

Towers are separate buildings with one clear function each, all upgradeable.

| Tower | Function |
|---|---|
| Watchtower | Vision range, spots hordes earlier |
| Searchlight tower | Lights up an area at night (needs power) |
| Sniper tower | Long range, slow fire, picks off stragglers quietly (low noise) |
| MG tower | Short range, high damage, loud |
| Radio mast | Extends artillery and recon communication range, attracts survivors |
| Radar station | Scans an area: spots vehicles first; after research also **people and the dead**. Upgradeable to scan bigger areas. Needs power |
| Siren tower | Deliberately makes noise to lure hordes away to a decoy point |

### 6.2 Artillery

Long-range fire support for hordes that are spotted far from the base.

- Buildings: mortar pit (short range) → howitzer battery (long range) → heavy artillery (very long range, late game).
- A target needs a **spotter**: a watchtower, a recon team (§7.1) or a drone (late research). Order a barrage on a spotted horde, choose shell type (HE, incendiary; no smoke shells).
- Very effective, very loud: a barrage can thin a mega-horde before it arrives, or pull a different one towards you. That trade-off is the point.
- **Minimum range** (decided 2026-12-13): artillery cannot be used for close combat. Mortar ~150 m, howitzer ~400 m, heavy artillery ~800 m minimum distance from the gun; the target marker shows the dead zone.
- **Friendly fire**: only heavy artillery can damage your own walls and buildings when aimed too close; the target marker shows a warning. Mortars and howitzers never hit your own base.
- **Destructible terrain**: shells knock down and splinter trees, set forests on fire, leave craters and scorch marks, and wreck buildings and vehicles on the map.

## 7. Units

Basic units (armed survivors, soldiers) are trained from survivors at a barracks. Heavier units and all vehicles are **requisitioned from High Command** (§7.2) and delivered to your base. Units get orders by squad, not individually.

| Tier | Unit | Role |
|---|---|---|
| 1 | Armed survivors | Wall guards, cheap |
| 2 | Soldiers | Trained riflemen, better accuracy |
| 3 | Special forces | Small squads, sorties outside the walls, scavenge raids |
| 4 | MG vehicle (light armoured car) | Patrols roads, horde thinning |
| 5 | APC | Transports squads, captures sites |
| 6 | Main battle tank | Late game, very loud, clears the coal plant area |

Orders: *Guard zone*, *Man wall section*, *Patrol route*, *Sortie to marker*, *Return*. Units auto-resupply at the armoury.

### 7.1 Recon

- **Recon teams / snipers** (2–3 units) can be sent out to a spot on the map to **bivouac**: they dig in, stay hidden and reveal the area around them (fog of war).
- They spot roaming hordes, report size and direction, and act as spotters for artillery.
- If they are found they retreat; if they are cut off you can send a vehicle to extract them.
- Later research: observation posts (fixed buildings outside the walls) and drones.

### 7.3 Outposts

Small forward bases anywhere on the map, built for **early warning**, not for fighting.

- Send an **outpost kit** vehicle (a truck with everything packed) with a few soldiers to a spot; they unfold a mini-base there.
- Typical outpost: a **radar station**, a small windmill and a few solar panels, a battery, a tent, light defence (razor wire, one sniper or MG position).
- Designed to be **quiet and camouflaged**: low noise, no searchlights, camo netting. A loud outpost becomes a horde magnet.
- Outposts extend your vision and radar range, report hordes early, and give artillery spotting far from the main base. They can be upgraded (bigger radar, more panels) and abandoned (pack up and drive back).

### 7.4 Air wing

- **Helipads** hold one helicopter each; you build as many as you have room for, with a **hangar** for repair and rearming. Realistic limits: a few pads, not forty Apaches.
- Choose per pad what you requisition: **attack helicopter** (Apache-style, horde thinning), **scout helicopter** (fast vision, can lead hordes away with its noise), **transport helicopter** (troops, outpost kits, rescues).
- **Routing** (decided 2026-12-13): helicopters fly straight to the target. Optional **quiet route** toggle per flight: the route avoids known hordes and the base, so the noise trail does not lead the dead home.
- Every take-off is loud: hordes follow helicopters. Used well, that is a tool (pull a horde away from a weak wall); used badly, you lead them home.
- **Jet airstrikes** can be called in from High Command for very large hordes (bombing runs, CP cost, cooldown). Extremely loud.
- **Your own air base:** late game, if you have secured enough flat terrain, you can build a runway, control tower and hangars. That lets you station a small number of jets and call strikes faster and cheaper.

### 7.5 Vehicles and garages

- **Garages** and **vehicle hangars** park and repair your vehicles (trucks, armoured cars, APCs, tanks). Each has a fixed number of bays, so your fleet size grows with what you build.
- Vehicles outside a garage slowly lose condition and are exposed.

### 7.2 High Command and requisitions

- **Command Points (CP)** are earned by: killing the dead, surviving a night with walls intact, repelling a horde, rescuing survivors, capturing sites (coal plant, mine, depots), completing High Command objectives ("hold sector 4 for 3 nights").
- **Command Rank** rises with total CP earned. Each rank unlocks more of the requisition catalogue, up to high-tech gear.
- The **Requisition** screen (radio room) works like a catalogue: pick an item, pay CP, choose a drop-off point.
- **Delivery:** by truck convoy over the road (needs a gate), by cargo helicopter (needs a **helipad**), or by parachute airdrop (anywhere, lands a bit off-target). Deliveries take a short in-game time and can be lost if the drop zone is overrun.

| Rank | Unlocks (examples) |
|---|---|
| 1 Lieutenant | Soldiers, ammo crates, supply drops (food, materials, fuel) |
| 2 Captain | Special forces squad, MG armoured car, mortars |
| 3 Major | APC, howitzer battery, transport helicopter |
| 4 Colonel | Main battle tank, attack helicopter (needs helipad), recon drones |
| 5 General | Armed drones, heavy artillery, airstrike (one-off, very loud) |

- **Helicopters**: with a helipad you can order your own helicopters (§7.4).
- **Drones**: order them from High Command, or build a **Drone Operator Room** to build and fly your own. Drones scout wide areas, reveal roaming hordes, spot for artillery and (late) carry small munitions. No micromanagement: assign a drone to a patrol area and it reports.
- **Pacing / no grinding:** CP rates are tuned so a new rank arrives every 3–5 nights at Standard. Settings can speed this up (§11.1).

## 8. Survivors and staffing

- Survivors arrive on their own: walkers at the gate, radio calls (research), rescues from points of interest. Arrival rate rises with food surplus and safety rating, and falls with deaths.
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
| **Ammo** | Ammo workshop (needs materials + power), High Command supply drops, scavenging | Defences and units |
| **Fuel** | Petrol stations on the map, High Command deliveries, scavenging, small refinery (late) | Generators, vehicles, helicopters |
| **Survivors** | Arrivals | Workforce, researchers and units |

Plus two **progress currencies**, not stored in warehouses: **Command Points** (requisitions, §7.2) and **Research Points** (§10).

**Storage:** each resource has a cap set by storage buildings (warehouse, cold store for food, water tower, fuel tank, armoury for ammo). Excess is lost. Storage is a target: the dead don't care, but fire does.

**Logistics without micromanagement:** resources are global per connected base (no carrying), *but* buildings outside your walls are only productive while their zone is safe. A breached farm zone stops producing. That keeps the map and walls meaningful without hauling clicks.

### 9.1 Power grid

- Power is a real network: producers and consumers connect via **power lines on pylons**, drawn like walls.
- Every pylon has a reach; line segments can be cut by fire or breached zones.
- **Two voltage levels:**
  - **Distribution lines** (small wooden/steel poles): short reach, inside and around a base.
  - **High-voltage lines** (large lattice pylons, research): long reach, carry big power between bases. A **substation** connects HV to a local grid.
- **Linked grids:** separate grids (main base, outposts, captured sites) can be joined by HV lines into one regional grid that shares production and batteries, or kept apart on purpose (an isolated outpost stays up when the main grid fails). The grid overlay shows each grid and its links.
- **Existing infrastructure:** the generated map has the remains of the old national grid: HV pylons, lines and substations, partly collapsed. Send engineers to **repair** them (materials + time, zone must be safe) instead of building new ones. A repaired HV corridor is the fastest way to bring a captured coal plant's power home.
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
- Every base, outpost and site you connect counts as **restored territory**. Restored territory raises your Command Rank faster, attracts more survivors and unlocks bigger High Command operations.
- The loop: capture a site → repair the HV corridor → power utilities → expand to the next area. Power lines are also a weak point: hordes and fire can cut them, so they need guarding.

## 10. Research tree (proposal)

Every wall, tower and upgrade comes from the research tree.

- **Research Points (RP)** are earned from the same actions as Command Points, both at once (decided 2026-12-13): defending the base, kills, surviving nights, objectives. Nodes cost RP.
- **Researchers** turn RP into finished research. You start with 1–2. Assign a building (e.g. an **army tent designated "Research"**, later a field lab) and set how many survivors work there. More researchers = faster progress.
- Researchers have a **skill level** (Novice → Specialist → Expert). Smarter researchers work faster; skill grows over time, and High Command can send scientists as a requisition.
- One node in progress at a time per research building; a queue so you don't have to babysit it.

Seven branches, ~8–10 nodes each, roughly three eras. Nodes are visible in advance so players can plan.

**Construction**
Crowd barriers + barbed wire (start) → Razor-wire coils → Wooden stake fence → Chain-link + razor wire → Tank traps and hedgehogs → Wooden fortress wall + walkways → Opening gates → Steel fencing → Concrete barriers → Reinforced concrete wall → Fire-resistant materials → Noise-dampening berms

**Defence**
Rifle positions → Watchtower → MG nest / MG tower → Searchlight tower → Sniper tower → Heavy MG → Flamethrower bunker → Claymore fields → Autocannon emplacement → Siren tower

**Recon & Artillery**
Scouting → Recon teams (bivouac) → Mortar pit → Radio mast → Howitzer emplacement → Incendiary shells → Observation posts → Heavy artillery emplacement → Drone spotting

**Military**
Militia training → Barracks + soldiers → Armoury (auto resupply) → Radio room (requisitions) → Garage → Vehicle hangar → Drone Operator Room
(Research unlocks the *infrastructure*; the units and vehicles themselves come from High Command by rank.)

**Agriculture & Water**
Field crops → Hand pump → Groundwater pump (powered) → Irrigation → Livestock → Greenhouse → Cold storage → Water tower

**Power & Industry**
Power lines and poles → Small windmill → Solar panel → Battery bank → Switchboard automation → Large wind turbine → Efficient solar → Large battery bank → Fuel runs (petrol stations) → High-voltage pylons + substation → Grid repair (existing HV) → Coal plant operations (unlocks capture) → Coal mine operations → Regional utilities (pumping station, water treatment) → Small refinery → Silencers & noise control

**Intelligence & Air**
Radar station (vehicles) → Radar: people scan → Radar: dead scan → Radar range upgrades → Outpost kit → Camouflage netting → Helipad + hangar → Scout / attack / transport helicopters → Airstrike uplink → Runway and control tower (own air base)

Gating rule: era 2 needs 3 nodes in era 1 of any branch, era 3 needs 3 in era 2. So players specialise but are never stuck.

## 11. Game modes and difficulty

- **Survival (main mode):** endless, score = nights survived.
- **Creative:** no costs, everything unlocked, hordes on/off. For building the fortress of your dreams and then testing it.
- **Scenario (later):** hand-made maps with goals (hold 20 nights, capture the coal plant by night 15).

### 11.1 New game settings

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
| Starting rank | Lieutenant … General |
| Map size and seed | Small / Medium / Large / Huge, seed field |
| Ironman | One save, no reloading |
- Save and load anywhere; autosave each dawn. Optional **Ironman** toggle at new game: one save, no reloading (decided 2026-12-13).

## 12. Technology

| Area | Choice |
|---|---|
| Engine | **Godot 4.8** (latest stable, released 10 Dec 2026), Forward+ renderer, Vulkan / D3D12 on Windows |
| Gameplay code | **C++ via GDExtension** (godot-cpp matching 4.8), built with SCons + MSVC/Clang; GDScript only for UI glue and tools |
| Horde simulation | C++ data-oriented: flow fields on the grid, spatial hash, agents in flat arrays; rendering with MultiMeshInstance3D + vertex-animation textures so thousands of dead stay cheap |
| VFX | GPU particles for fire, smoke, muzzle flash, explosions; decals for scorch marks |
| Target | Windows 10/11 x64; target 60 fps with 2,000 visible zombies on a mid-range GPU |
| i18n | English default, Dutch translation from day one (Godot `TranslationServer`, CSV/PO files); no hardcoded strings |
| Updater | In-game **Info** screen: current version, "Check for updates", "Update now". Pulls from **GitHub Releases**: `main` builds publish as stable releases, `test` builds as pre-releases. Channel switch (Production / Test) in the Info screen. Downloads are verified (SHA-256 + signature) before replacing files; a small launcher swaps files and restarts the game |
| Branches | `main` = production, `test` = test channel; work goes via PRs into `test`, then `test` → `main` for a release |
| CI | GitHub Actions: build Windows export, run C++ unit tests, attach build + checksums to the release |

## 13. Roadmap

1. **Design and house style** (this document, `brand/`).
2. **Playable prototype:** camera, terrain grid, wall drawing + gate, one MG nest, power line + generator, one night horde with flow field, noise meter.
3. **Expand (core mechanics first), in slices:** 3a economy (survivors, water, storage, wind + batteries) → 3b research tree + wall tiers → 3c HQ bunker with roof helipad, barracks, HQ ration and supply deliveries, whole-wall upgrade → 3d soldiers on walls, miniguns/CIWS, automatic turrets → 3e sensors, drones, radar, minefields, aerostat → 3f vehicles outside the fort and roads → 3g fire, explosions and extra 3D effects. EN + NL throughout.
4. **Release and updater:** Windows installer, Info screen, update from GitHub Releases, Production/Test channel.

## 14. Open questions

None. All questions from v0.2 were answered on 2026-12-13 and folded into the sections above.
