# Dead Perimeter — Ground Vehicles

Version 0.2 · updated 2026-12-24 to match the game on the `test` branch · Branch: ground vehicles

Every ground vehicle for Dead Perimeter. §0 says what is built; the rest is a plan with starting values, not final balance. The exact contract of the built parts is in `docs/ARCHITECTURE.md` (step 3f); where the two differ, that contract wins. Builds on the GDD (§4.1 noise, §7 units, §7.2 outposts, §7.4 garages, §7.5 High Command, §9 resources).

Decided (2026-12-13): no flamethrower vehicles. Fire weapons stay in flamethrower bunkers only.

Out of scope here (covered by other branches): infantry, helicopters and jets, towed and emplaced artillery, fortifications, drones.

---

## 0. What is in the game

| Built vehicle | CP | Crew | HP / armour | Speed off-road / road | Weapon | Noise moving / idle | Fuel per hour | Bay |
|---|---|---|---|---|---|---|---|---|
| Light tactical 4×4 | 90 | 2 | 400 / 20% | 7 / 13 m/s | .50 cal, 70 m | 25 / 8 | 2 L | M |
| MRAP with weapon station | 160 | 3 | 900 / 50% | 5 / 11 m/s | remote .50 cal, 70 m | 30 / 10 | 4 L | M |
| Wheeled APC (8×8) | 220 | 3 + a squad | 1,300 / 60% | 5 / 12 m/s | 30 mm, 90 m | 35 / 12 | 4 L | M |
| Main battle tank | 400 | 4 | 4,000 / 90% | 4 / 8 m/s | 120 mm, 150 m + coax MG, 60 m | 55 / 18 | 12 L | L |

- **Orders (built):** move, patrol between two points, sortie (clear an area and come home), guard, return; the APC also loads and unloads a squad.
- **Buildings (built):** garage (2 M bays, research `motor_pool`), heavy hangar (2 L bays, research `heavy_armour`), a vehicle gate of 3 cells for the APC and the tank, gravel paths and paved roads. At most 12 vehicles.
- **Driving (built):** headlights toggle, engine off after 10 s standing still, APC and tank crush the dead, the tank drives through forest and flattens it.
- **Fuel run (built):** the fuel tanker fetches fuel from petrol stations, see §4.3.
- **Outpost (built):** the outpost truck unfolds into a quiet post, see §4.6.
- **Not built:** every other vehicle, field fuel tanks, wreck recovery, thermal sights, upgrades (§9).
- **Unlocking goes through research.** The game has no ranks (decided 2026-12-24). *Step* below is the order in which vehicles should become available.

The rocket launcher (MLRS) is also a vehicle, see the artillery doc §3.8.

## 1. Design rules for all vehicles

1. **Modern, real-world, generic.** Every vehicle is inspired by a real class (pickup, 6×6 truck, 8×8 APC, MBT) but has a generic name and no brand or nation markings. No sci-fi, no prototypes, no walkers.
2. **Requisitioned, not built.** All vehicles come from High Command for Command Points (CP) and unlock through research, together with the garage or hangar they need.
3. **Engines are noise.** Every vehicle has a noise level while moving and while idling. A tank column at night is a horde magnet. That is the trade-off for its firepower.
4. **Headlights are light.** The dead react to bright light. Every vehicle has a **lights toggle**: *Headlights* (fast, attracts) or *Blackout drive* (no lights, 70% speed off-road at night, no attraction). Blackout is the default (built).
5. **Fuel and condition, no micromanagement.** Vehicles draw fuel and ammo from the global stock wherever they are (built). Out of fuel they stop, except on the way home. Repairs happen automatically in a bay. Field tanks are dropped: they only add clicks.
6. **Squad-style orders.** The built set is in §0. Plan: *Escort*, and *Run route* (repeat A→B automatically) for logistics vehicles.
7. **Crew comes from soldiers.** A vehicle needs a crew of trained soldiers (shown per unit). The crew arrives with the vehicle and needs beds (built). A destroyed vehicle takes its named crew with it.
8. **Crushing the dead.** Heavy and tracked vehicles drive over the dead. Every crushed walker costs 0.2% HP (built: APC and tank), so ramming a horde of 300 is possible but you will be in the hangar afterwards.

## 2. Shared systems

### 2.1 Noise scale

A vehicle adds to the base's Noise Level while it moves or idles. Words used below, with the built vehicles as reference:

| Level | Noise value | Example |
|---|---|---|
| Quiet | 0 | Engine off (after 10 s standing still) |
| Low | 5–10 | 4×4 idling |
| Medium | 25–30 | 4×4, MRAP moving |
| High | 35–45 | APC moving |
| Very high | 50–55 | Tank moving, tank main gun |
| Extreme | 60 and up | Jet strike, rocket salvo, fuel tanker blowing up |

### 2.2 Fuel

Fuel comes from the High Command supply line, supply depots, the daily drop, and petrol stations on the map (§4.3). Litres per in-game hour of driving; idling costs 20% of that.

| Class | Litres per hour |
|---|---|
| Light (pickup, 4×4) | 2 |
| Medium (truck, MRAP, wheeled APC) | 4 |
| Heavy (tracked APC, IFV, engineer) | 7 |
| Very heavy (MBT, AEV) | 12 |

**Silent watch** is built for every vehicle: standing still for 10 s with nothing to shoot, the engine goes off. No research needed.

### 2.3 Bays

| Bay | Building | Fits |
|---|---|---|
| M | Garage (2 bays, built) | Light and medium vehicles |
| L | Heavy hangar (2 bays, built) | Everything, including the tank |

A vehicle without a free bay parks outside and slowly loses condition, down to 10% at worst (built).

### 2.4 Cost scale (first proposal)

As built a night pays 10 + 5 × night number, +5 without a breach, and 0.2 CP per kill. Night 10 with 500 kills pays about 165 CP. The prices of planned vehicles are scaled to the built ones (4×4 90, tank 400).

---

## 3. Overview

**Core** = first in line. **Extended** = nice additions after that.

| # | Vehicle | NL name | Role | Step | CP | Noise (moving) | Bay | Set |
|---|---|---|---|---|---|---|---|---|
| 1 | Utility pickup | Pick-up | Scavenging, light transport | 1 | 30 | Medium | M | Core |
| 2 | Cargo truck | Vrachtwagen | Supply runs, troop transport | 1 | 40 | Medium | M | Core |
| 3 | Fuel tanker | Tankwagen | Fuel runs from petrol stations | 1 | 60 | Medium | M | **Built** |
| 4 | Gun truck | Gewapende pick-up | Cheap mobile MG | 1 | 50 | Medium | M | Core |
| 5 | Light tactical 4×4 (was: light armoured car) | Licht tactisch voertuig | Road patrol, horde thinning | 2 | 90 | Medium | M | **Built** |
| 6 | Armoured bulldozer | Gepantserde bulldozer | Clear wrecks, dig ditches, push the dead | 2 | 100 | High | L | Core |
| 7 | Outpost kit truck | Buitenpostwagen | Deploys a quiet outpost | 2 | 100 | Medium | M | Built |
| 8 | Ammo carrier | Munitiewagen | Rearms units and outposts in the field | 2 | 60 | Medium | M | Extended |
| 9 | Field ambulance | Veldambulance | Rescues, extraction, heals in the field | 2 | 70 | Medium | M | Extended |
| 10 | Floodlight truck | Lichtmastwagen | Mobile light, light decoy | 2 | 60 | Medium | M | Extended |
| 11 | Loudspeaker truck | Geluidswagen | Noise decoy, lures hordes away | 2 | 70 | Medium | M | Extended |
| 12 | MRAP with weapon station | MRAP met wapenstation | Protected patrol, convoy escort | 3 | 160 | Medium | M | **Built** |
| 13 | Wheeled APC (8×8) | Wiel-pantserinfanterievoertuig | Troop transport, site capture | 3 | 220 | Medium | M | **Built** |
| 14 | Tracked APC | Rups-pantservoertuig | Off-road transport, crushing | 3 | 200 | High | L | Extended |
| 15 | Recovery vehicle | Bergingsvoertuig | Tows wrecks, field repair | 3 | 120 | High | L | Extended |
| 16 | Bridge layer | Bruglegtank | Lays and lifts a bridge | 3 | 180 | High | L | Extended |
| 17 | Infantry fighting vehicle | Infanteriegevechtsvoertuig | Autocannon fire support + squad | 4 | 300 | High | L | Core |
| 18 | Main battle tank | Gevechtstank | Heavy assault, site clearing | 4 | 400 | Very high | L | **Built** |
| 19 | Armoured engineer vehicle | Genietank | Heavy engineering on a tank hull | 5 | 350 | Very high | L | Extended |

---

## 4. Logistics

### 4.1 Utility pickup — `veh_utility_pickup`

- **Role:** The workhorse of the first nights. Drives scavenge teams to houses and farms, brings back small loads of materials, food and fuel.
- **Weapons:** none (passengers can fire small arms from the bed: +2 rifles).
- **Crew:** 1 driver + 3 passengers.
- **Noise:** Medium moving, Low idle. **Fuel:** Light.
- **Cost / unlock:** 30 CP, step 1. One is included in the starting convoy.
- **Bay:** M.
- **Strengths:** fast on roads, cheap, carries a scavenge team, quick to replace.
- **Weaknesses:** no armour; the dead pull passengers off if it stops in a crowd. Gets stuck in mud and forest.
- **Visual notes:** Dented civilian-to-military conversion in olive paint over the original colour, roll bar, jerry cans and spare wheel in the bed, a light bar on top (toggle with blackout mode). Mud on the lower half.

### 4.2 Cargo truck — `veh_cargo_truck`

- **Role:** Moves bulk resources and troops. Runs automatic **supply routes** between bases, outposts and captured sites; delivers High Command convoys.
- **Weapons:** optional ring-mounted MG on the cab (upgrade, see §9).
- **Crew:** 1 driver, carries 10 troops or 1 large cargo load.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 40 CP, step 1. One in the starting convoy.
- **Bay:** M.
- **Strengths:** big capacity, 6×6 handles rough terrain fairly well.
- **Weaknesses:** slow to turn, unarmoured canvas back, easy to block on a narrow road.
- **Visual notes:** 6×6 military truck, canvas cover over hoops, sand channels on the side, steel bumper. The tarp flaps when it drives; the bed shows the actual load (crates, sandbags, troops).

### 4.3 Fuel tanker — `veh_fuel_tanker`

- **Built.** Numbers in `ARCHITECTURE.md`, section "Petrol stations and the fuel run".
- **Role:** The **fuel run** from GDD §2.1. Assign it to a petrol station; it drives back and forth by day, 100 L a trip, until the station is empty. It claims the station itself if no dead are near. Later: also refuels vehicles and generators at outposts.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 60 CP, step 1, needs research *Fuel runs*.
- **Bay:** M.
- **Strengths:** turns the map's petrol stations into a steady fuel income without clicks.
- **Weaknesses:** unarmed and thin-skinned (300 HP, no armour). With fuel aboard it **explodes** when destroyed, also hitting your own people, vehicles and buildings: big fireball, burning fuel spreads on the road, thick black smoke for minutes, and an Extreme noise spike. Never park it next to the wall.
- **Visual notes:** 6×6 chassis with a cylindrical tank, hazard placards (generic diamond, no text), hose reels at the back. Fuel drips and stains on the tarmac at the station. On destruction: the GDD fire rule applies (long burn, black smoke drifting with the wind, scorched wreck).

### 4.4 Ammo carrier — `veh_ammo_truck` (Extended)

- **Role:** Rearms units, vehicles and outposts **outside** the base, where the armoury's automatic resupply (GDD §6) does not reach. Follows a squad or parks at an outpost as a mobile ammo point.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 60 CP, step 2.
- **Bay:** M.
- **Strengths:** makes long sorties and remote outposts sustainable.
- **Weaknesses:** cooks off when hit: a chain of explosions, not one big blast.
- **Visual notes:** Covered truck with racks of green ammo crates, a small crane arm. Crates visibly empty as it resupplies.

### 4.5 Field ambulance — `veh_ambulance` (Extended)

- **Role:** Picks up survivors at rescue sites, extracts cut-off recon teams (GDD §7.1), and heals wounded units in the field.
- **Weapons:** none.
- **Crew:** 1 driver + 1 medic, carries 4 stretchers or 6 seated.
- **Noise:** Medium. **Fuel:** Light.
- **Cost / unlock:** 70 CP, step 2. Rescues count double for CP when brought back alive.
- **Bay:** M.
- **Strengths:** fast, armoured cab, increases the survival odds of named survivors.
- **Weaknesses:** no weapons; its rotating light attracts the dead if switched on (off by default).
- **Visual notes:** Boxy 4×4 with a generic medical marking (plain white cross on a dark square; no protected emblems), stretcher racks visible when the doors are open.

### 4.6 Outpost kit truck — `veh_outpost_kit`

- **As built:** contract in `docs/ARCHITECTURE.md` "Quiet outposts". Unfolds in 60 s, packs up in 30 s, radar 100 m, sight 60 m, one .50 cal that holds its fire until the dead find the post (30 m, 15 m under netting). The wire, panels and windmill are looks only. *Large radar module* and *Extra panels* are not built.
- **Role:** Implements GDD §7.2. Pick a spot with *Unfold*: the truck unfolds into a mini-base (radar mast, small windmill, solar panels, battery, tent, razor-wire ring). *Pack up* reverses it and the truck drives home.
- **Weapons:** none; the outpost gets one sniper or MG position.
- **Crew:** 1 driver + 4 soldiers who man the outpost.
- **Noise:** Medium moving, Quiet when deployed (no generator, camo netting).
- **Cost / unlock:** 100 CP, step 2, needs research *Outpost kit*. Upgrades: *Camouflage netting* (spotting range of the dead halved), *Large radar module*, *Extra panels*.
- **Bay:** M.
- **Strengths:** early warning far from home, extends radar and artillery spotting.
- **Weaknesses:** while unfolding (60 seconds) the crew is exposed. A loud outpost (fighting, lights) becomes a magnet.
- **Visual notes:** Flatbed with ISO containers and a folded mast. The deploy animation is a showpiece: container sides drop down, the mast telescopes up, panels fan out, netting is thrown over. Detail: cables run from panels to the battery box.

---

## 5. Engineering

### 5.1 Armoured bulldozer — `veh_armoured_dozer`

- **Role:** Clears car wrecks and debris from roads, digs **ditches and berms** (the noise-dampening berms from the GDD research tree), flattens building plots, and can **push the dead** away from a wall section.
- **Weapons:** none (armoured cab).
- **Crew:** 1.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 100 CP, step 2, needs research `motor_pool`.
- **Bay:** L.
- **Strengths:** builds earthworks 3× faster than survivors, opens blocked routes on the random map, is almost immune to the dead.
- **Weaknesses:** very slow (8 km/h), loud, cannot defend itself against a large horde for long.
- **Visual notes:** Tracked dozer with welded armour plates, mesh over the windows, scraped and gore-streaked blade. The blade pushes up a visible pile of soil, debris or corpses; tracks leave clear marks in the mud.

### 5.2 Recovery vehicle — `veh_recovery` (Extended)

- **Role:** Tows destroyed or stuck vehicles back to the hangar (a destroyed vehicle becomes a **wreck** that can be recovered for 50% of its CP value instead of being lost). Also repairs vehicles in the field.
- **Weapons:** 1 MG on the roof.
- **Crew:** 2.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 120 CP, step 3, needs research `heavy_armour`.
- **Bay:** L.
- **Strengths:** protects your expensive fleet; makes losing a tank less painful.
- **Weaknesses:** useless if you have nothing to recover; slow when towing.
- **Visual notes:** Tracked hull with a crane jib, winch cable and a spade at the back. When towing, the cable visibly tightens and the wreck drags with sparks on tarmac.

### 5.3 Bridge layer — `veh_bridge_layer` (Extended)

- **Role:** Lays a 20 m folding bridge over a river or ditch, and can **lift it back up**. This turns rivers (GDD §2.1: the dead can't swim) into a tool: cross with your column, then pull the bridge in behind you, or build a base on a river island with the only bridge under your control.
- **Weapons:** none.
- **Crew:** 2.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 180 CP, step 3, needs research `heavy_armour`.
- **Bay:** L.
- **Strengths:** unique map control: opens new expansion routes and lets you close a chokepoint completely.
- **Weaknesses:** while the bridge is down and the vehicle stands next to it, it is a target. Laying or lifting takes 45 seconds.
- **Visual notes:** Tank-style hull carrying a folded scissor bridge. Unfolding animation is slow and mechanical, with hydraulic hiss. The laid bridge has tread plates and mud from crossing traffic.

### 5.4 Armoured engineer vehicle (AEV) — `veh_aev` (Extended)

- **Role:** Late-game heavy engineer on a tank hull. Combines bulldozer blade, crane arm and a **demolition gun** (short-range breaching charge) to clear capturable sites: knock down overrun buildings, blow open walls, fill ditches, build berms fast under fire.
- **Weapons:** demolition charge (short range, huge damage to buildings, kills the dead in a small radius), 1 MG.
- **Crew:** 3.
- **Noise:** Very high, demolition charge Extreme.
- **Fuel:** Very heavy.
- **Cost / unlock:** 350 CP, step 5.
- **Bay:** L.
- **Strengths:** makes capturing the coal plant and other big sites much faster; survives anything the dead can do.
- **Weaknesses:** expensive, very loud, slow.
- **Visual notes:** Tank hull without a long gun, a stubby wide-bore barrel, a big dozer blade and a folded crane arm. Fascine bundle or spare track links on the hull.

---

## 6. Special support

### 6.1 Floodlight truck — `veh_floodlight` (Extended)

- **Role:** Mobile light mast. Lights up a kill zone at night (searchlights double hit chance, GDD §6) where no searchlight tower stands yet. Also a **light decoy**: park it somewhere useless, switch it on and the dead walk towards it.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium moving; Low when lit (small built-in generator, or Quiet when hooked to a power line).
- **Cost / unlock:** 60 CP, step 2.
- **Bay:** M.
- **Strengths:** flexible night defence, a quiet way to redirect a horde.
- **Weaknesses:** gets overrun if you forget to drive it away.
- **Visual notes:** Truck with a telescopic mast and four big lamps. Light cones are visible in fog and smoke. Moths and dust in the beams.

### 6.2 Loudspeaker truck — `veh_loudspeaker` (Extended)

- **Role:** The mobile version of the siren tower (GDD §6.1). Plays loud sound to **pull hordes away** from a weak wall, into a river bend, into an artillery kill zone or towards a claymore field. Can drive while playing to lead a horde.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium moving; when the speakers are on: Very high, controllable in 3 steps.
- **Cost / unlock:** 70 CP, step 2, needs research *Siren tower* (Defence).
- **Bay:** M.
- **Strengths:** a ground alternative to luring with a helicopter; combines perfectly with artillery.
- **Weaknesses:** it works: the horde comes. Driving into a dead end means losing the truck and the crew.
- **Visual notes:** Armoured truck with a cluster of horn speakers on a rotating roof mount. The speaker cones visibly vibrate; dust jumps off the roof at full volume.

---

## 7. Combat vehicles

### 7.1 Gun truck — `veh_gun_truck`

- **Role:** Cheap mobile MG for the early game. Fast reaction force between wall sections and road patrol.
- **Weapons:** 1 medium MG on a pintle mount in the bed (360°).
- **Crew:** 1 driver + 1 gunner.
- **Noise:** Medium, firing High. **Fuel:** Light.
- **Cost / unlock:** 50 CP, step 1.
- **Bay:** M.
- **Strengths:** cheap, fast, good against small groups and day wanderers.
- **Weaknesses:** gunner is exposed; if it stops in a crowd the gunner is pulled off. No armour.
- **Visual notes:** Military pickup with a gun shield welded to a pintle in the bed, ammo cans, sandbags on the bed floor. The gunner turns with the gun; the barrel always points at the target before firing (GDD §2.2). Spent casings bounce out of the bed.

### 7.2 Light tactical 4×4 — `patrol_4x4` (built)

Replaces the light armoured car of the first draft: Reinder asked for a light 4×4 with a .50 cal on the roof (2026-12-13).


- **Role:** GDD unit tier 4. Fast patrol and recon, thins hordes before they reach the wall.
- **Weapons:** .50 cal on a roof ring, 70 m range.
- **Crew:** 2.
- **Noise:** 25 moving, 8 idle. **Fuel:** 2 L per hour.
- **Cost / unlock:** 90 CP, research `motor_pool`.
- **Bay:** M.
- **Strengths:** cheap, the fastest vehicle on the road, fits through a normal gate.
- **Weaknesses:** thin armour, slows down in a crowd.
- **Visual notes:** Compact 4×4 with sloped sides and a gunner in a roof ring. Turret traverses visibly towards the target before each burst.

### 7.3 MRAP with weapon station — `mrap` (built)

- **Role:** Protected patrol and **convoy escort** for supply runs and fuel runs. The remote weapon station means the gunner stays inside: the dead cannot pull anyone out.
- **Weapons:** remote weapon station with .50 cal, 45% hit chance, 70 m range. Plan: automatic grenade launcher, thermal camera.
- **Crew:** 3 (no passengers).
- **Noise:** Medium, firing High (grenade launcher Very high). **Fuel:** Medium.
- **Cost / unlock:** 160 CP, step 3.
- **Bay:** M.
- **Strengths:** well armoured, more accurate than the 4×4, fits through a normal gate.
- **Weaknesses:** top-heavy (slow in rough terrain, can get stuck on slopes), more expensive than the 4×4 for similar firepower.
- **Visual notes:** Tall V-hull vehicle with big tyres, armoured glass, a compact weapon station on the roof that rotates smoothly with a camera block. Grenade launcher fire produces small airburst puffs and lots of dust.

### 7.4 Wheeled APC (8×8) — `apc` (built)

- **Role:** GDD unit tier 5. Brings a full infantry squad to a capturable site, drops them, and supports them with its autocannon. The default way to **capture sites** in mid-game.
- **Weapons:** 30 mm autocannon with a small blast, 90 m range.
- **Crew:** 3 + one squad.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 220 CP, step 3.
- **Bay:** M.
- **Strengths:** fast on roads, carries a full squad safely, good armour against crowds.
- **Weaknesses:** needs a vehicle gate (3 cells), eats ammo, loses HP by crushing many dead.
- **Visual notes:** Long 8×8 hull with a rear ramp that drops down for troops. Wheels steer in pairs (the front four turn). Troops run out of the ramp in a fan.

### 7.5 Tracked APC — `veh_apc_tracked` (Extended)

- **Role:** The off-road counterpart of the wheeled APC: better in mud, forest and destroyed terrain, and good at **crushing** the dead.
- **Weapons:** 1 heavy MG on a hatch mount (gunner partly exposed).
- **Crew:** 2 + 10 troops.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 200 CP, step 3.
- **Bay:** L.
- **Strengths:** goes where wheels can't, carries more troops, robust.
- **Weaknesses:** louder and slower on roads than the 8×8, older design with a semi-exposed gunner.
- **Visual notes:** Boxy aluminium-style tracked box, rear ramp, side sandbags. Tracks churn mud and leave a visible trail; body parts and mud stick to the tracks over time.

### 7.6 Infantry fighting vehicle — `veh_ifv`

- **Role:** Heavy fire support that also carries a squad. Its **autocannon** shreds large groups at range, and its squad holds what the gun clears.
- **Weapons:** autocannon (high explosive bursts, great against crowds, Very high noise), coaxial MG, thermal sights.
- **Crew:** 3 + 6 troops.
- **Noise:** High moving, autocannon Very high. **Fuel:** Heavy.
- **Cost / unlock:** 300 CP, step 4.
- **Bay:** L.
- **Strengths:** the best horde-thinner below a tank, sees at night, shares the GDD autocannon research for ammo upgrades.
- **Weaknesses:** expensive, ammo-hungry, loud enough to draw a roaming mega-horde.
- **Visual notes:** Tracked vehicle with a two-man turret and a slim autocannon barrel. Muzzle flash with each shot, shell casings ejected from the turret side, barrel recoils. The turret always rotates to the target first (GDD §2.2).

### 7.7 Main battle tank — `mbt` (built)

- **Role:** GDD unit tier 6. The late-game hammer: clears the coal plant area and other big sites, breaks up mega-hordes, and anchors a gate at night.
- **Weapons:** 120 mm main gun with **HE** (150 m range, 7 m blast, one shot per 6 s, 20 ammo) and a coaxial MG (60 m). Plan: **canister** (giant shotgun cone, best at the gate).
- **Crew:** 4.
- **Noise:** Very high moving, main gun **Extreme**. A single shot can wake a roaming horde.
- **Fuel:** Very heavy.
- **Cost / unlock:** 400 CP, step 4, research `heavy_armour`, needs a heavy hangar.
- **Bay:** L.
- **Strengths:** near-indestructible against the dead, crushes everything, the strongest single ground unit.
- **Weaknesses:** expensive, slow to rearm, burns fuel fast, and its noise often *creates* the next big attack. Needs a vehicle gate (3 cells).
- **Visual notes:** Big angular tank with a long barrel, side skirts, stowage baskets with gear and jerry cans. Turret slews first, then fires; recoil rocks the hull, a ring of dust blows outward, the shell's tracer flies exactly along the barrel line. Tracks tear up roads and leave deep ruts in fields.

---

## 8. Ideas for later

Not part of the core list, but they fit the setting and the systems:

- **Mine-roller kit** for the MBT and APCs: pre-placed claymores and traps of your own are safe to drive over.
- **Dozer-blade tank** variant (late upgrade for the MBT): digs in, builds a berm in front of the gate.
- **Mobile radar truck**: a radar station on wheels for temporary coverage, between an outpost and a tower.
- **Mobile generator trailer**: towed diesel generator for outposts that ran out of sun and wind (loud, that is the catch).
- **Fire tender**: puts out fires in the base (fuel depot, wooden walls) before they burn out on their own.
- **Water bowser**: brings water to outposts and to fields outside the main water network.

## 9. Upgrades (research and requisition)

Vehicle upgrades are bought once per vehicle type, not per vehicle, to avoid micromanagement.

| Upgrade | Applies to | Effect | How |
|---|---|---|---|
| Ring-mounted MG | Cargo truck, fuel tanker, ammo carrier | Adds a cab MG for self-defence | Requisition, step 2 |
| Mesh window guards | All unarmoured | The dead cannot pull crew out | Research (Military) |
| Exhaust silencers | All wheeled | Moving noise one level lower | Research *Silencers & noise control* |
| Thermal sights | 4×4, MRAP, APCs | See at night without headlights | Requisition, step 3 |
| Ram plough / cow-catcher | Trucks, APCs | Half the condition loss from crushing the dead | Research (Military) |
| Slat armour cage | APCs, IFV, MBT | Less damage when swarmed at a breach | Research (Military) |
| Canister rounds | MBT | Unlocks the canister shell type | Requisition, step 4 |

## 10. Visual and audio guidelines for all vehicles

- **Palette:** faded olive drab and dark green-grey, with grime, rust streaks, mud and dried blood on the lower parts. House-style colours are for the UI only: selected vehicles get a **Sodium #F2A33A** outline, damaged state shows **Flare #F2664D**.
- **Wear tells the story:** vehicles get dirtier and more scratched the longer they are in the field; the garage cleans them up again.
- **Lights matter:** headlights, interior lights and turret spotlights cast real light (GDD §2.2). Blackout drive is visibly dim.
- **Weapons fire where they point:** every turret and pintle rotates to the target first, inside its field-of-fire cone; tracers follow the barrel line.
- **Engines:** diesel exhaust puffs on acceleration, heat haze above the engine deck of heavy vehicles, dust clouds behind on dry roads, spray in water and mud.
- **Destruction:** vehicles burn for a while, emit thick black smoke and leave a smoking, scorched wreck (built: gone after 60 s; staying until recovered or bulldozed is the plan). Fuel and ammo vehicles have their own bigger explosion.
- **Sound:** every vehicle has distinct engine audio per class (pickup petrol rasp, truck diesel rattle, tank turbine whine and track squeal). What the player hears matches how far the dead hear it.

## 11. Questions from the first draft

1. **Crew:** settled by the build. The crew are named soldiers who come with the vehicle, need beds, and are lost with it.
2. **Unbuilt vehicles:** the fuel run is built; the outpost truck too. That was all of the remaining content agreed on 2026-12-22 for vehicles. As it stands, the others (Core and Extended) come after the release.
3. **Bridge weight classes:** not built, every vehicle can cross every bridge. Leave it that way unless a playtest asks for it.
