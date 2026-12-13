# Dead Perimeter — Ground Vehicles

Version 0.1 (ideas for review) · 2026-12-13 · Branch: ground vehicles

This document collects unit ideas for every ground vehicle in Dead Perimeter. It builds on the GDD (§4.1 noise, §7 units, §7.2 High Command, §7.3 outposts, §7.5 garages, §9 resources). Ideas only: numbers are a first balance proposal, not final.

Out of scope here (covered by other branches): infantry, helicopters and jets, towed and emplaced artillery, fortifications, drones.

---

## 1. Design rules for all vehicles

1. **Modern, real-world, generic.** Every vehicle is inspired by a real class (pickup, 6×6 truck, 8×8 APC, MBT) but has a generic name and no brand or nation markings. No sci-fi, no prototypes, no walkers.
2. **Requisitioned, not built.** All vehicles come from High Command for Command Points (CP) and unlock by Command Rank. Research unlocks the *infrastructure* (garage, hangar, outpost kit, upgrades), not the vehicles.
3. **Engines are noise.** Every vehicle has a noise level while moving and while idling. A tank column at night is a horde magnet. That is the trade-off for its firepower.
4. **Headlights are light.** The dead react to bright light. Every vehicle has a **lights toggle**: *Headlights* (fast, attracts) or *Blackout drive* (dim convoy lights, 50% speed off-road at night, no attraction).
5. **Fuel and condition, no micromanagement.** Vehicles draw fuel from the global Fuel pool while they are inside a connected base. In the field they carry a tank; when it runs low they return on their own (toggle). Repairs and rearming happen automatically in a garage bay.
6. **Squad-style orders.** Same order set as units: *Patrol route*, *Guard zone*, *Escort*, *Sortie to marker*, *Hold position*, *Return*. Logistics vehicles get *Run route* (repeat A→B automatically).
7. **Crew comes from soldiers.** A vehicle needs a crew of trained soldiers (shown per unit). An uncrewed vehicle stays parked. Losing a vehicle can mean losing named survivors.
8. **Crushing the dead.** Heavy and tracked vehicles drive over the dead. Every crush costs a little condition (gore clogs tracks and wheels), so ramming a horde of 500 is possible but you will be in the hangar afterwards.

## 2. Shared systems

### 2.1 Noise scale

Matches the GDD noise table. Radius is how far the dead hear it.

| Level | Radius (approx.) | Example |
|---|---|---|
| Quiet | 50 m | Electric silent watch, parked with engine off |
| Low | 120 m | Pickup at idle, windmill |
| Medium | 250 m | Truck or armoured car moving |
| High | 450 m | Tracked APC moving, MG fire |
| Very high | 700 m | Tank moving, autocannon fire |
| Extreme | 1,200 m | Tank main gun, flame carrier ignition |

### 2.2 Fuel

Fuel is the global resource from petrol stations, fuel runs and High Command deliveries. Numbers are fuel units per in-game hour.

| Class | Moving | Idling | Field tank (hours of driving) |
|---|---|---|---|
| Light (pickup, car) | 2 | 0.5 | 8 |
| Medium (truck, MRAP, wheeled APC) | 4 | 1 | 6 |
| Heavy (tracked APC, IFV, engineer) | 7 | 2 | 5 |
| Very heavy (MBT, AEV) | 12 | 3 | 4 |

**Silent watch** (research *Battery silent watch*, Power & Industry branch): parked combat vehicles shut down the engine and run optics and radio on batteries. Idle fuel 0, idle noise Quiet, for up to 4 in-game hours.

### 2.3 Garage bays

From GDD §7.5. Bay size decides where a vehicle can park and repair.

| Bay | Building | Fits |
|---|---|---|
| S | Garage (2 bays) | Pickup, armoured car, ambulance |
| M | Garage (2 bays) or vehicle hangar | Trucks, MRAP, wheeled APC, special trucks |
| L | Vehicle hangar (3 bays) | Tracked APC, IFV, flame carrier, bulldozer, recovery, bridge layer |
| XL | Heavy vehicle hangar (2 bays, late research) | MBT, AEV |

A vehicle without a free bay can still be delivered, but parks outside and loses condition slowly (GDD §7.5).

### 2.4 Cost scale (first proposal)

To give the numbers meaning: at Standard a well-held early night earns about **100–150 CP**, a mid-game night **300–500 CP**, a late-game night **800+ CP**. A new rank arrives every 3–5 nights (GDD §7.2).

---

## 3. Overview

**Core** = needed for the base game (phase 3 of the roadmap). **Extended** = nice additions once the core works.

| # | Vehicle | NL name | Role | Rank | CP | Noise (moving) | Bay | Set |
|---|---|---|---|---|---|---|---|---|
| 1 | Utility pickup | Pick-up | Scavenging, light transport | 1 Lieutenant | 60 | Medium | S | Core |
| 2 | Cargo truck | Vrachtwagen | Supply runs, troop transport | 1 Lieutenant | 90 | Medium | M | Core |
| 3 | Fuel tanker | Tankwagen | Fuel runs from petrol stations | 1 Lieutenant | 120 | Medium | M | Core |
| 4 | Gun truck | Gewapende pick-up | Cheap mobile MG | 1 Lieutenant | 110 | Medium | S | Core |
| 5 | Light armoured car | Licht pantserwielvoertuig | Road patrol, horde thinning | 2 Captain | 250 | Medium | S | Core |
| 6 | Armoured bulldozer | Gepantserde bulldozer | Clear wrecks, dig ditches, push the dead | 2 Captain | 220 | High | L | Core |
| 7 | Outpost kit truck | Voorpostvrachtwagen | Deploys a quiet outpost | 2 Captain | 200 | Medium | M | Core |
| 8 | Ammo carrier | Munitiewagen | Rearms units and outposts in the field | 2 Captain | 140 | Medium | M | Extended |
| 9 | Field ambulance | Veldambulance | Rescues, extraction, heals in the field | 2 Captain | 150 | Medium | S | Extended |
| 10 | Floodlight truck | Lichtmastwagen | Mobile light, light decoy | 2 Captain | 130 | Medium | M | Extended |
| 11 | Loudspeaker truck | Geluidswagen | Noise decoy, lures hordes away | 2 Captain | 160 | Medium | M | Extended |
| 12 | MRAP with weapon station | MRAP met wapenstation | Protected patrol, convoy escort | 3 Major | 400 | Medium | M | Core |
| 13 | Wheeled APC (8×8) | Wiel-pantserinfanterievoertuig | Troop transport, site capture | 3 Major | 550 | Medium | M | Core |
| 14 | Tracked APC | Rups-pantservoertuig | Off-road transport, crushing | 3 Major | 500 | High | L | Extended |
| 15 | Recovery vehicle | Bergingsvoertuig | Tows wrecks, field repair | 3 Major | 300 | High | L | Extended |
| 16 | Bridge layer | Bruglegtank | Lays and lifts a bridge | 3 Major | 450 | High | L | Extended |
| 17 | Infantry fighting vehicle | Infanteriegevechtsvoertuig | Autocannon fire support + squad | 4 Colonel | 850 | High | L | Core |
| 18 | Flame carrier | Vlammenwerpervoertuig | Burns hordes at a choke point | 4 Colonel | 700 | High | L | Extended |
| 19 | Main battle tank | Gevechtstank | Heavy assault, site clearing | 4 Colonel | 1,500 | Very high | XL | Core |
| 20 | Armoured engineer vehicle | Genietank | Heavy engineering on a tank hull | 5 General | 1,200 | Very high | XL | Extended |

---

## 4. Logistics

### 4.1 Utility pickup — `veh_utility_pickup`

- **Role:** The workhorse of the first nights. Drives scavenge teams to houses and farms, brings back small loads of materials, food and fuel.
- **Weapons:** none (passengers can fire small arms from the bed: +2 rifles).
- **Crew:** 1 driver + 3 passengers.
- **Noise:** Medium moving, Low idle. **Fuel:** Light.
- **Cost / unlock:** 60 CP, Rank 1. One is included in the starting convoy.
- **Garage:** S bay.
- **Strengths:** fast on roads, cheap, carries a scavenge team, quick to replace.
- **Weaknesses:** no armour; the dead pull passengers off if it stops in a crowd. Gets stuck in mud and forest.
- **Visual notes:** Dented civilian-to-military conversion in olive paint over the original colour, roll bar, jerry cans and spare wheel in the bed, a light bar on top (toggle with blackout mode). Mud on the lower half.

### 4.2 Cargo truck — `veh_cargo_truck`

- **Role:** Moves bulk resources and troops. Runs automatic **supply routes** between bases, outposts and captured sites; delivers High Command convoys.
- **Weapons:** optional ring-mounted MG on the cab (upgrade, see §9).
- **Crew:** 1 driver, carries 10 troops or 1 large cargo load.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 90 CP, Rank 1. One in the starting convoy.
- **Garage:** M bay.
- **Strengths:** big capacity, 6×6 handles rough terrain fairly well.
- **Weaknesses:** slow to turn, unarmoured canvas back, easy to block on a narrow road.
- **Visual notes:** 6×6 military truck, canvas cover over hoops, sand channels on the side, steel bumper. The tarp flaps when it drives; the bed shows the actual load (crates, sandbags, troops).

### 4.3 Fuel tanker — `veh_fuel_tanker`

- **Role:** The **fuel run** from GDD §2.1. Assign it to a claimed petrol station; it drives back and forth until the station is empty. Also refuels vehicles and generators at outposts.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium. **Fuel:** Medium (uses some of its own load).
- **Cost / unlock:** 120 CP, Rank 1, needs research *Fuel runs*.
- **Garage:** M bay.
- **Strengths:** turns the map's petrol stations into a steady fuel income without clicks.
- **Weaknesses:** **explodes** when destroyed: big fireball, burning fuel spreads on the road, thick black smoke for minutes, and an Extreme noise spike. Never park it next to the wall.
- **Visual notes:** 6×6 chassis with a cylindrical tank, hazard placards (generic diamond, no text), hose reels at the back. Fuel drips and stains on the tarmac at the station. On destruction: the GDD fire rule applies (long burn, black smoke drifting with the wind, scorched wreck).

### 4.4 Ammo carrier — `veh_ammo_truck` (Extended)

- **Role:** Rearms units, vehicles and outposts **outside** the base, where the armoury's automatic resupply (GDD §6) does not reach. Follows a squad or parks at an outpost as a mobile ammo point.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 140 CP, Rank 2.
- **Garage:** M bay.
- **Strengths:** makes long sorties and remote outposts sustainable.
- **Weaknesses:** cooks off when hit: a chain of explosions, not one big blast.
- **Visual notes:** Covered truck with racks of green ammo crates, a small crane arm. Crates visibly empty as it resupplies.

### 4.5 Field ambulance — `veh_ambulance` (Extended)

- **Role:** Picks up survivors at rescue sites, extracts cut-off recon teams (GDD §7.1), and heals wounded units in the field.
- **Weapons:** none.
- **Crew:** 1 driver + 1 medic, carries 4 stretchers or 6 seated.
- **Noise:** Medium. **Fuel:** Light.
- **Cost / unlock:** 150 CP, Rank 2. Rescues count double for CP when brought back alive.
- **Garage:** S bay.
- **Strengths:** fast, armoured cab, increases the survival odds of named survivors.
- **Weaknesses:** no weapons; its rotating light attracts the dead if switched on (off by default).
- **Visual notes:** Boxy 4×4 with a generic medical marking (plain white cross on a dark square; no protected emblems), stretcher racks visible when the doors are open.

### 4.6 Outpost kit truck — `veh_outpost_kit`

- **Role:** Implements GDD §7.3. Drive to a spot with a soldier squad, press *Deploy*: the truck unfolds into a mini-base (radar mast, small windmill, solar panels, battery, tent, razor-wire ring). *Pack up* reverses it and the truck drives home.
- **Weapons:** none; the outpost gets one sniper or MG position.
- **Crew:** 1 driver + 4 soldiers who man the outpost.
- **Noise:** Medium moving, Quiet when deployed (no generator, camo netting).
- **Cost / unlock:** 200 CP, Rank 2, needs research *Outpost kit*. Upgrades: *Camouflage netting* (spotting range of the dead halved), *Large radar module*, *Extra panels*.
- **Garage:** M bay.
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
- **Cost / unlock:** 220 CP, Rank 2, needs research *Garage*.
- **Garage:** L bay.
- **Strengths:** builds earthworks 3× faster than survivors, opens blocked routes on the random map, is almost immune to the dead.
- **Weaknesses:** very slow (8 km/h), loud, cannot defend itself against a large horde for long.
- **Visual notes:** Tracked dozer with welded armour plates, mesh over the windows, scraped and gore-streaked blade. The blade pushes up a visible pile of soil, debris or corpses; tracks leave clear marks in the mud.

### 5.2 Recovery vehicle — `veh_recovery` (Extended)

- **Role:** Tows destroyed or stuck vehicles back to the hangar (a destroyed vehicle becomes a **wreck** that can be recovered for 50% of its CP value instead of being lost). Also repairs vehicles in the field.
- **Weapons:** 1 MG on the roof.
- **Crew:** 2.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 300 CP, Rank 3, needs research *Vehicle hangar*.
- **Garage:** L bay.
- **Strengths:** protects your expensive fleet; makes losing a tank less painful.
- **Weaknesses:** useless if you have nothing to recover; slow when towing.
- **Visual notes:** Tracked hull with a crane jib, winch cable and a spade at the back. When towing, the cable visibly tightens and the wreck drags with sparks on tarmac.

### 5.3 Bridge layer — `veh_bridge_layer` (Extended)

- **Role:** Lays a 20 m folding bridge over a river or ditch, and can **lift it back up**. This turns rivers (GDD §2.1: the dead can't swim) into a tool: cross with your column, then pull the bridge in behind you, or build a base on a river island with the only bridge under your control.
- **Weapons:** none.
- **Crew:** 2.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 450 CP, Rank 3, needs research *Vehicle hangar*.
- **Garage:** L bay.
- **Strengths:** unique map control: opens new expansion routes and lets you close a chokepoint completely.
- **Weaknesses:** while the bridge is down and the vehicle stands next to it, it is a target. Laying or lifting takes 45 seconds.
- **Visual notes:** Tank-style hull carrying a folded scissor bridge. Unfolding animation is slow and mechanical, with hydraulic hiss. The laid bridge has tread plates and mud from crossing traffic.

### 5.4 Armoured engineer vehicle (AEV) — `veh_aev` (Extended)

- **Role:** Late-game heavy engineer on a tank hull. Combines bulldozer blade, crane arm and a **demolition gun** (short-range breaching charge) to clear capturable sites: knock down overrun buildings, blow open walls, fill ditches, build berms fast under fire.
- **Weapons:** demolition charge (short range, huge damage to buildings, kills the dead in a small radius), 1 MG.
- **Crew:** 3.
- **Noise:** Very high, demolition charge Extreme.
- **Fuel:** Very heavy.
- **Cost / unlock:** 1,200 CP, Rank 5.
- **Garage:** XL bay.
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
- **Cost / unlock:** 130 CP, Rank 2.
- **Garage:** M bay.
- **Strengths:** flexible night defence, a quiet way to redirect a horde.
- **Weaknesses:** gets overrun if you forget to drive it away.
- **Visual notes:** Truck with a telescopic mast and four big lamps. Light cones are visible in fog and smoke. Moths and dust in the beams.

### 6.2 Loudspeaker truck — `veh_loudspeaker` (Extended)

- **Role:** The mobile version of the siren tower (GDD §6.1). Plays loud sound to **pull hordes away** from a weak wall, into a river bend, into an artillery kill zone or towards a claymore field. Can drive while playing to lead a horde.
- **Weapons:** none.
- **Crew:** 1.
- **Noise:** Medium moving; when the speakers are on: Very high, controllable in 3 steps.
- **Cost / unlock:** 160 CP, Rank 2, needs research *Siren tower* (Defence).
- **Garage:** M bay.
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
- **Cost / unlock:** 110 CP, Rank 1.
- **Garage:** S bay.
- **Strengths:** cheap, fast, good against small groups and day wanderers.
- **Weaknesses:** gunner is exposed; if it stops in a crowd the gunner is pulled off. No armour.
- **Visual notes:** Military pickup with a gun shield welded to a pintle in the bed, ammo cans, sandbags on the bed floor. The gunner turns with the gun; the barrel always points at the target before firing (GDD §2.2). Spent casings bounce out of the bed.

### 7.2 Light armoured car — `veh_armoured_car`

- **Role:** GDD unit tier 4. Patrols roads and the ring between walls, thins hordes before they reach the wall, escorts trucks.
- **Weapons:** 1 heavy MG in a small turret, smoke dischargers (used here as a short **light/smoke screen** to break line of sight).
- **Crew:** 3.
- **Noise:** Medium, firing High. **Fuel:** Light.
- **Cost / unlock:** 250 CP, Rank 2.
- **Garage:** S bay.
- **Strengths:** armoured, fast (90 km/h on road), the dead cannot get in. Good on a *Patrol route* along the outer ring.
- **Weaknesses:** 4×4 struggles off-road and in forests; a big pile-up of dead can stop it; limited ammo in the field.
- **Visual notes:** Compact 4×4 armoured car with sloped sides and a small one-man turret. Headlight guards, run-flat tyres, antenna whips bending as it drives. Turret traverses visibly towards the target before each burst.

### 7.3 MRAP with weapon station — `veh_mrap`

- **Role:** Protected patrol and **convoy escort** for supply runs and fuel runs. The remote weapon station means the gunner stays inside: the dead cannot pull anyone out.
- **Weapons:** remote weapon station with heavy MG or automatic grenade launcher (switch on requisition), thermal camera (sees the dead at night without headlights).
- **Crew:** 2 + 6 passengers.
- **Noise:** Medium, firing High (grenade launcher Very high). **Fuel:** Medium.
- **Cost / unlock:** 400 CP, Rank 3.
- **Garage:** M bay.
- **Strengths:** very safe, sees at night in blackout mode, carries a small squad.
- **Weaknesses:** top-heavy (slow in rough terrain, can get stuck on slopes), more expensive than the armoured car for similar firepower.
- **Visual notes:** Tall V-hull vehicle with big tyres, armoured glass, a compact weapon station on the roof that rotates smoothly with a camera block. Grenade launcher fire produces small airburst puffs and lots of dust.

### 7.4 Wheeled APC (8×8) — `veh_apc_wheeled`

- **Role:** GDD unit tier 5. Brings a full infantry squad to a capturable site, drops them, and supports them with its MG. The default way to **capture sites** in mid-game.
- **Weapons:** remote heavy MG, smoke dischargers.
- **Crew:** 3 + 8 troops.
- **Noise:** Medium. **Fuel:** Medium.
- **Cost / unlock:** 550 CP, Rank 3.
- **Garage:** M bay.
- **Strengths:** fast on roads, carries a full squad safely, good armour against crowds.
- **Weaknesses:** mediocre firepower, wheels can get gummed up by crushing many dead (condition loss is higher than for tracks).
- **Visual notes:** Long 8×8 hull with a rear ramp that drops down for troops. Wheels steer in pairs (the front four turn). Troops run out of the ramp in a fan.

### 7.5 Tracked APC — `veh_apc_tracked` (Extended)

- **Role:** The off-road counterpart of the wheeled APC: better in mud, forest and destroyed terrain, and good at **crushing** the dead.
- **Weapons:** 1 heavy MG on a hatch mount (gunner partly exposed).
- **Crew:** 2 + 10 troops.
- **Noise:** High. **Fuel:** Heavy.
- **Cost / unlock:** 500 CP, Rank 3.
- **Garage:** L bay.
- **Strengths:** goes where wheels can't, carries more troops, robust.
- **Weaknesses:** louder and slower on roads than the 8×8, older design with a semi-exposed gunner.
- **Visual notes:** Boxy aluminium-style tracked box, rear ramp, side sandbags. Tracks churn mud and leave a visible trail; body parts and mud stick to the tracks over time.

### 7.6 Infantry fighting vehicle — `veh_ifv`

- **Role:** Heavy fire support that also carries a squad. Its **autocannon** shreds large groups at range, and its squad holds what the gun clears.
- **Weapons:** autocannon (high explosive bursts, great against crowds, Very high noise), coaxial MG, thermal sights.
- **Crew:** 3 + 6 troops.
- **Noise:** High moving, autocannon Very high. **Fuel:** Heavy.
- **Cost / unlock:** 850 CP, Rank 4.
- **Garage:** L bay.
- **Strengths:** the best horde-thinner below a tank, sees at night, shares the GDD autocannon research for ammo upgrades.
- **Weaknesses:** expensive, ammo-hungry, loud enough to draw a roaming mega-horde.
- **Visual notes:** Tracked vehicle with a two-man turret and a slim autocannon barrel. Muzzle flash with each shot, shell casings ejected from the turret side, barrel recoils. The turret always rotates to the target first (GDD §2.2).

### 7.7 Flame carrier — `veh_flame_carrier` (Extended)

- **Role:** Based on real tracked flamethrower vehicles. Hoses a choke point, a bridge or a breach with burning fuel; the GDD fire rules (fire spreads, burns out, black smoke) do the rest.
- **Weapons:** turret flamethrower (60 m range, creates burn zones that last ~30 seconds), coaxial MG.
- **Crew:** 2.
- **Noise:** High moving, **Extreme light** when firing (the flame is a bright light source at night, so it attracts as well as burns).
- **Fuel:** Heavy; each flame burst uses Fuel from the global pool.
- **Cost / unlock:** 700 CP, Rank 4, needs research *Flamethrower bunker* (Defence).
- **Garage:** L bay.
- **Strengths:** devastating against dense crowds at a breach or on a bridge.
- **Weaknesses:** short range, sets your own wooden walls and crops on fire, explodes violently when destroyed.
- **Visual notes:** APC hull with a squat turret and a thick nozzle. The flame is a long, rolling stream with heat haze, orange light flickering on everything around it, and thick black smoke rising from what it hits.

### 7.8 Main battle tank — `veh_mbt`

- **Role:** GDD unit tier 6. The late-game hammer: clears the coal plant area and other big sites, breaks up mega-hordes, and anchors a gate at night.
- **Weapons:** 120 mm-class main gun with two shell types: **HE** (big blast radius, kills dozens) and **canister** (giant shotgun cone, best at the gate), coaxial MG, roof MG.
- **Crew:** 4.
- **Noise:** Very high moving, main gun **Extreme**. A single shot can pull a roaming mega-horde from over a kilometre away.
- **Fuel:** Very heavy.
- **Cost / unlock:** 1,500 CP, Rank 4, needs research *Vehicle hangar* (and a heavy vehicle hangar to repair).
- **Garage:** XL bay.
- **Strengths:** near-indestructible against the dead, crushes everything, the strongest single ground unit.
- **Weaknesses:** expensive, slow to rearm, burns fuel fast, and its noise often *creates* the next big attack. Too heavy for small bridges (map bridges have a weight class).
- **Visual notes:** Big angular tank with a long barrel, side skirts, stowage baskets with gear and jerry cans. Turret slews first, then fires; recoil rocks the hull, a ring of dust blows outward, the shell's tracer flies exactly along the barrel line. Tracks tear up roads and leave deep ruts in fields.

---

## 8. Ideas for later

Not part of the core list, but they fit the setting and the systems:

- **Mine-roller kit** for the MBT and APCs: pre-placed claymores and traps of your own are safe to drive over.
- **Dozer-blade tank** variant (Rank 5 upgrade for the MBT): digs in, builds a berm in front of the gate.
- **Mobile radar truck**: a radar station on wheels for temporary coverage, between an outpost and a tower.
- **Mobile generator trailer**: towed diesel generator for outposts that ran out of sun and wind (loud, that is the catch).
- **Fire tender**: puts out fires in the base (fuel depot, wooden walls) before they burn out on their own.
- **Water bowser**: brings water to outposts and to fields outside the main water network.

## 9. Upgrades (research and requisition)

Vehicle upgrades are bought once per vehicle type, not per vehicle, to avoid micromanagement.

| Upgrade | Applies to | Effect | How |
|---|---|---|---|
| Ring-mounted MG | Cargo truck, fuel tanker, ammo carrier | Adds a cab MG for self-defence | Requisition, Rank 2 |
| Mesh window guards | All unarmoured | The dead cannot pull crew out | Research (Military) |
| Exhaust silencers | All wheeled | Moving noise one level lower | Research *Silencers & noise control* |
| Battery silent watch | All combat vehicles | Engine off when parked, Quiet idle, no idle fuel | Research (Power & Industry) |
| Thermal sights | Armoured car, APCs | See at night without headlights | Requisition, Rank 3 |
| Ram plough / cow-catcher | Trucks, APCs | Half the condition loss from crushing the dead | Research (Military) |
| Slat armour cage | APCs, IFV, MBT | Less damage when swarmed at a breach | Research (Military) |
| Canister rounds | MBT | Unlocks the canister shell type | Requisition, Rank 4 |
| Extra fuel bladders | All | Field tank +50% | Research (Power & Industry) |

## 10. Visual and audio guidelines for all vehicles

- **Palette:** faded olive drab and dark green-grey, with grime, rust streaks, mud and dried blood on the lower parts. House-style colours are for the UI only: selected vehicles get a **Sodium #F2A33A** outline, damaged state shows **Flare #F2664D**.
- **Wear tells the story:** vehicles get dirtier and more scratched the longer they are in the field; the garage cleans them up again.
- **Lights matter:** headlights, interior lights and turret spotlights cast real light (GDD §2.2). Blackout drive is visibly dim.
- **Weapons fire where they point:** every turret and pintle rotates to the target first, inside its field-of-fire cone; tracers follow the barrel line.
- **Engines:** diesel exhaust puffs on acceleration, heat haze above the engine deck of heavy vehicles, dust clouds behind on dry roads, spray in water and mud.
- **Destruction:** vehicles burn for a while, emit thick black smoke and leave a smoking, scorched wreck that stays on the map (and can be recovered or bulldozed). Fuel and ammo vehicles have their own bigger explosion.
- **Sound:** every vehicle has distinct engine audio per class (pickup petrol rasp, truck diesel rattle, tank turbine whine and track squeal). What the player hears matches how far the dead hear it.

## 11. Open questions for Reinder

1. Should vehicles need **named survivors as crew** (losses hurt more), or anonymous soldiers?
2. Do you want the **Extended** vehicles in the base game, or keep them for an update after release?
3. Bridge weight classes (tanks can't cross small bridges): fun extra decision, or annoying?
