# Air Wing: unit ideas

> Status: **design**, updated 2026-12-24 to match the game on the `test` branch. §0 says what is built; the rest is a plan with starting values, not final balance. The exact contract of the built parts is in `docs/ARCHITECTURE.md` (air support, air wing, detection); where the two differ, that contract wins. Builds on GDD §4.1 (noise), §7.3 (air wing), §7.5 (High Command) and the Intelligence & Air research line (§10).

Modern military, realistic, no sci-fi. Real aircraft are only used as a *reference* for silhouette and role; in-game names are generic designations so we are free with stats and art.

---

## 0. What is in the game

| Part | As built |
|---|---|
| **Helipad** | 150 materials, at most 4, holds one attack helicopter that also refuels and rearms there. Research `attack_helicopters` |
| **Attack helicopter** ("Hornet") | 150 CP, one per pad. Attack an area (120 s on station), guard the base, return. 30 mm gun (300 rounds) and 8 rockets, rearms in 30 s |
| **Scout helicopter** ("Wren") | Flown by High Command, not owned: **siren decoy** 30 CP (pulls walkers within 160 m for 180 s) or **bomb run** 50 CP (2 bombs). 60 s cooldown. Research `heli_payload` |
| **Transport helicopter** ("Mule") | High Command only: flies in troops and the daily 10:00 supplies. Not a unit you own yet |
| **Jet strikes** ("Fast Air") | **Heavy bomb run** 120 CP (4 bombs) and **fuel-air bomb** 200 CP. 180 s cooldown. Research `jet_strikes`, then `fuel_air_bomb` |
| **Airstrip + Spectre gunship** | Strip 500 materials (one), gunship 400 CP. Orbits an area for 240 s with 25 mm, 40 mm and 105 mm. Research `airfield`, then `gunship` |
| **Gunner seat** | Take over the Spectre's guns with a thermal view and sound; the game runs at 1x in the seat |
| **Drone station** ("Gnat") | 80 materials, one quadcopter each, flies to alerts by itself or to a point you choose. Research `drones` |
| **Recon aerostat** | 120 CP, silent balloon that watches a 90 m circle. Research `aerostat` |
| Everything else in this document | Not built |

- **Unlocking goes through research.** The game has no Command Ranks. Where a rank is named below, read it as the order in which things should become available.
- **CP scale:** a night pays 10 + 5 × night number, +5 without a breach, and 0.2 per kill. CP prices below use this scale.
- **Friendly fire:** aircraft guns, rockets and the Spectre never hurt your own. Bomb runs and jet strikes are refused when something of yours is in the blast or the target is too close to the base (60 m bombs, 120 m heavy bombs, 160 m fuel-air).

## 1. Design pillars for air

1. **Air power is a scalpel, not a lawnmower.** Aircraft thin hordes, scout and rescue. They do not hold walls. Walls and guns still win the night.
2. **Noise is the price.** Every rotor and jet engine pulls the dead. Air units are the strongest *tool* for moving hordes and the easiest way to lead them home by mistake.
3. **Hard limits, few units.** A handful of helipads, a small drone fleet, a couple of jets late. Each aircraft matters. Plan: a name and a pilot.
4. **No micromanagement.** Aircraft get an *order* (patrol area, escort, strike target, ferry run) and execute it, then return to rearm on their own.
5. **Fuel and ammo matter.** Aircraft burn fuel (HQ deliveries, later petrol stations) and rearm on their own pad or strip. Running dry means grounded, not lost.

## 2. Shared rules

### 2.1 Noise
| Noise class | Meaning | Horde reaction |
|---|---|---|
| Low | Hearing range ~ a city block | Only nearby stragglers turn |
| Medium | ~ a neighbourhood | Small groups drift towards it |
| High | ~ a district | Hordes on the flight path follow while it lasts |
| Very high | ~ a quarter of the map | Hordes follow, roaming mega-hordes may wake |
| Extreme | Map-wide spike, short | Everything turns towards the impact point for a while |

- As built: attack helicopter 40 base noise, Spectre 25 (high and far), each supply or troop helicopter 40, jet pass 60 around the target, drone 2. The scout helicopter makes no noise on purpose, so it does not wake roaming hordes on its way.
- A flying aircraft leaves a **noise trail** along its route; the dead follow the trail, not just the aircraft.
- **Quiet route** toggle (plan, GDD §7.3): route avoids known hordes and the base. Longer flight, more fuel.
- **Hover and landing** are louder than cruise. Take-off from the base is always loud: pad placement in the inner ring with noise berms helps.
- Night flights with searchlight on add a **light** attraction on top of the noise.

### 2.2 Limits and infrastructure
| Building | Holds | Notes |
|---|---|---|
| Helipad (**built**) | 1 helicopter | At most 4. Rearms and refuels on the pad |
| Drone station (**built**) | 1 drone | 2 kW to charge, no operator |
| Airstrip (**built**) | 1 Spectre gunship | 10 × 72 m, at most 1, 2 ground crew |
| Helicopter hangar | Faster repair and rearming | Plan, a bonus: pads already rearm |
| Drone Operator Room | Patrol routes for all drone stations | Plan, needs power + an operator survivor |
| Drone launch rail | Launch point for fixed-wing drones | Small, cheap, outside the inner ring is fine |
| Control tower + jet hangar | Own jets on the airstrip: 2, +1 per extra hangar (max 4) | Plan, very late game |

### 2.3 Cost model (proposal)
- **CP** buys the airframe (one-off requisition, delivered by HQ).
- **Fuel** per sortie; **ammo** per rearm (from storage or HQ ammo drops).
- **Lost aircraft** can be re-requisitioned at 50 % CP if the pilot survived (rescue mission with a transport heli or ground team).
- As built: the attack helicopter burns 0.5 L per second in the air, the Spectre 150 L per take-off. An aircraft is lost when its pad or strip is destroyed (a Spectre in the air escapes, but does not come back).

### 2.4 Pilots and crew (plan)
- Every helicopter and jet has a named pilot (survivor portrait system, GDD §8). Pilots gain experience: faster turnarounds, better accuracy, fewer crashes.
- A downed aircraft becomes a **crash site**: pilot holds out for a limited time, the crash draws the dead (fire + noise). Rescue = CP bonus + pilot keeps rank.
- No anti-air from zombies, so aircraft are only lost to: crashes from damage while hovering low over big hordes (dead pulling at skids at landing zones), running out of fuel far away, friendly fire from heavy artillery, or landing in an overrun zone.

---

## 3. Helicopters

### 3.1 OH-scout helicopter "Wren" (built as High Command flights)
Below is the plan for a Wren of your own. Today it only flies decoy and bomb runs for CP.

*Reference: light observation helicopter (OH-58 / Bell 407 class).*

| | |
|---|---|
| Role | Fast recon, horde spotting, decoy / horde shepherd |
| Weapons | Door-mounted 7.62 mm MG (self-defence, light thinning) |
| Optional loadout | Loudspeaker pod: +noise on purpose to lead hordes (the "Pied Piper") |
| Noise | High (lowest of the helicopters) |
| Unlock | Research after `attack_helicopters`. Rank 3 Major |
| CP cost | Low-medium (~100 CP) |
| Fuel | Low |
| Limits | Uses a helipad |
| Strengths | Fastest unit in the game, big vision radius, spots for artillery, can drag a horde away from a weak wall |
| Weaknesses | Almost no firepower, fragile when hovering low; its noise trail can lead a horde home if routed badly |
| Orders | Patrol area · Scout point · Shepherd horde to point (flies slow, low and loud along a path) · Spot for artillery |
| Visual notes | Small, bubble canopy, olive drab with faded unit markings, a crew member leaning out of the open door. Rotor wash flattens grass and blows debris. Night: thin searchlight cone, red nav lights. |

### 3.2 Utility / transport helicopter "Mule"
*Reference: medium utility helicopter (UH-60 / NH90 class).*

| | |
|---|---|
| Role | Troop transport, rescues, outpost kits, sling-load supplies, medevac |
| Weapons | 2× door guns (7.62 mm MG) |
| Capacity | 1 infantry squad (8) or 1 outpost kit (sling load) or 4 survivors + 1 supply crate |
| Noise | Very high |
| Unlock | Research: Scout / attack / transport helicopters. Rank 3 Major |
| CP cost | Medium (~150 CP) |
| Fuel | Medium |
| Limits | Uses a helipad |
| Strengths | Reaches anywhere without roads or bridges, rescues survivors and downed pilots, builds outposts behind rivers, fast reinforcements to a breached wall |
| Weaknesses | Landing zone must be clear or it gets swarmed; loud: every rescue run moves hordes |
| Orders | Ferry squad A → B · Rescue at point · Deploy outpost kit · Resupply outpost |
| Visual notes | Bigger, boxy cabin, sliding doors open with gunners strapped in, sling-load crate swinging under it. Landing: dust cloud, troops jumping out and fanning into a perimeter. |

### 3.3 Heavy lift helicopter "Ox"
*Reference: tandem-rotor heavy lift (CH-47 class).*

| | |
|---|---|
| Role | Heavy logistics: lifts a vehicle (armoured car, APC, howitzer), large supply loads, mass evacuation |
| Weapons | Ramp MG only |
| Capacity | 2 squads, or 1 light vehicle / artillery piece slung, or a large supply load |
| Noise | Very high (louder than the Mule, longer hearing range) |
| Unlock | Rank 4 Colonel, needs hangar upgrade "Heavy pad" (occupies 2 pad slots) |
| CP cost | High (~250 CP) |
| Fuel | High |
| Limits | Max 1 per base, needs heavy pad |
| Strengths | Moves artillery and vehicles over rivers, builds forward fire bases fast, evacuates a falling outpost in one trip |
| Weaknesses | Huge noise footprint, slow, expensive to run, useless in combat |
| Visual notes | Twin rotors, long fuselage, open rear ramp, a howitzer swinging underneath. Very heavy rotor wash: trees sway, loose sheets of metal fly. |

### 3.4 Attack helicopter "Hornet" (built)
*Reference: dedicated attack helicopter (AH-64 class).*

| | |
|---|---|
| Role | Horde thinning, close air support for walls and outposts, hunting roaming hordes |
| Weapons | 30 mm chain gun (300 rounds, 70 m), 8 rockets that go for groups of 7 or more. Plan: incendiary rockets |
| Noise | Very high |
| Unlock | Research `attack_helicopters`, needs a helipad |
| CP cost | 150 CP |
| Fuel / ammo | 0.5 L per second in the air; rearms on its pad in 30 s after every sortie |
| Limits | One per helipad, at most 4 pads |
| Strengths | Best single anti-horde unit outside artillery; fast response anywhere on the map; can break up a horde before it reaches the walls |
| Weaknesses | Short sorties (ammo), expensive to rearm, its noise pulls *more* dead into the fight. Hovering over a dense horde at low level is risky |
| Orders | Attack area · Guard base · Return (built). Plan: patrol and engage, escort Mule |
| Visual notes | Narrow, angular silhouette, stepped tandem cockpit, stub wings with rocket pods. Muzzle flashes from the chin gun, rockets streaking out with smoke trails, shell casings raining down. Night: IR sensor ball glows faintly, no searchlight needed (quieter on light). |

### 3.5 Gunship variant "Hornet-FLIR" (research upgrade, not a new unit)
- Superseded: the attack helicopter already fights at night without searchlights and sees 80 m around itself. Possible later upgrade: a wider view.

---

### 3.6 Door-gunner helicopter "Reaper"
*Requested by Reinder (2026-12-13). Reference: utility helicopter with two door gunners (UH-1 / UH-60 gunship configuration).*

| | |
|---|---|
| Role | Wall support: when a horde is piled up against your wall, the Reaper flies a tight circle around it and two gunners rake it from both sides |
| Weapons | 2× side-mounted machine guns, one gunner in each open door. Research upgrade: swap to 2× 7.62 mm **miniguns** (M134-style) for a much higher rate of fire |
| How it fights | **Orbit mode** ("pylon turn"): circles the target at low altitude, banked over so the door gun on the inside always points at the horde. It switches direction now and then so both gunners get to fire. Guns fire where the barrels point |
| Crew | Pilot + 2 named gunners (gain experience: better accuracy, less ammo wasted) |
| Noise | Very high: the horde stays fixed on the helicopter, which also pulls it *off* the wall while it circles |
| Unlock | Research after `heli_payload`, before the Hornet |
| CP cost | Medium (~120 CP) |
| Fuel / ammo | Medium fuel, high ammo use; rearms on its pad |
| Limits | Uses a helipad |
| Strengths | Cheap and fast answer to a horde at the wall, long time on station, the noise drags dead away from a weak section |
| Weaknesses | Less punch than the Hornet (no rockets), has to fly low so a very dense horde is risky, needs its own pad |
| Orders | Orbit wall section · Orbit horde at point · Escort convoy / Mule |
| Visual notes | Utility helicopter flying banked on its side in a tight circle, gunners leaning out on harnesses, long muzzle flashes and tracer lines down into the horde, a stream of shell casings falling out of the doors, rotor wash blowing smoke and dust around. With miniguns: a continuous buzz-saw sound and solid red tracer streams. |

### 3.7 Helicopter flares (research upgrade for all helicopters) (plan)
Build after the artillery illumination shells and with the same light and lure rules.

*Requested by Reinder (2026-12-13).*

Two kinds of flare, both fitted to every helicopter after research, no extra unit:

| Flare | What it does | Use |
|---|---|---|
| **Illumination flare** (parachute) | Dropped over an area, floats down slowly and lights it brightly for a while | MG towers, wall guns and snipers can see and fire at night without the base's own searchlights. Light the killing ground in front of a wall, or a horde the drones are tracking |
| **Lure flare** (ground burner) | Dropped on the ground far from the base, burns bright for a long time | The dead react to bright light: a line of lure flares draws a horde away from the walls or into an artillery kill zone, **without** the noise of a hovering helicopter |

- Research node "Helicopter flares" after `attack_helicopters`; upgrade "Long-burn flares" for longer burn time and a bigger light radius.
- Flares are ammo: carried per sortie (e.g. 6 per helicopter, 12 on the Mule/Ox), restocked at the hangar from storage / HQ ammo drops.
- Order: **Drop flares** on a point or along a line. The Wren is the natural flare carrier: fast, and the quietest helicopter, so the light does the luring instead of the rotor noise.
- Watch out: an illumination flare over your *own* base at night also draws the dead to it. Light out there, not over the walls.
- Visual notes: bright white-yellow light under a small parachute, swinging slowly, long moving shadows of trees and zombies, white smoke trail drifting up. Lure flares burn red on the ground with sparks and smoke.

## 4. Drones

Drones are the quiet side of the air wing. They are what the player uses when they *don't* want to move hordes.

### 4.1 Quadcopter recon drone "Gnat" (built as the drone station)
*Reference: small commercial-style military quadcopter.*

| | |
|---|---|
| Role | Close recon, spotting over walls and around outposts, looking inside buildings for survivors |
| Weapons | None |
| Noise | Low (high-pitched buzz, only nearby dead react) |
| Range / endurance | 240 s of flight at 18 m/s, returns by itself, 60 s to recharge. Sees 35 m around it, day and night |
| Unlock | Research `drones` |
| Cost | Comes with the drone station (80 materials, 2 kW) |
| Limits | One per station |
| Strengths | Cheap, quiet, many of them, perfect wall spotter for mortars and artillery |
| Weaknesses | Small view, one spot at a time |
| Visual notes | Tiny four-rotor drone, blinking LED (can be turned off at night), little camera gimbal. Feed shown as a small picture-in-picture camera window with grainy, desaturated look. |

### 4.2 Fixed-wing recon drone "Kestrel"
*Reference: hand/rail-launched tactical UAV (Raven / ScanEagle class).*

| | |
|---|---|
| Role | Wide-area patrols, finds roaming mega-hordes and survivor groups, artillery spotter at long range |
| Weapons | None (laser designator after research: lets jets and artillery hit with precision) |
| Noise | Low (barely audible from the ground) |
| Range / endurance | Long range (whole map regions), long endurance |
| Unlock | Research after `drones` |
| Cost | Low-medium (~80 CP) |
| Limits | Uses a drone slot + needs a launch rail |
| Strengths | Quietest way to see the map, patrols a route automatically, reports "horde of ~2,000 moving north-east" |
| Weaknesses | Can't hover, no weapons, crash = lost drone |
| Visual notes | Slim grey fuselage, long wings, pusher prop. Launched off a rail with a pneumatic thump. Loiters in slow circles. |

### 4.3 Loitering munition / FPV strike drone "Wasp"
*Reference: FPV kamikaze drones and small loitering munitions.*

| | |
|---|---|
| Role | Precision strikes on horde cores, destroying blocked bridges, igniting fuel dumps near hordes |
| Weapons | Single-use warhead: HE (crowd), incendiary (fire), breaching (structures) |
| Noise | Low in flight, explosion is a very high spike (pulls the dead *to the impact point*, which is often the point) |
| Unlock | Late research after `drones` |
| Cost | Low per drone (~30 CP or built), consumed on use |
| Limits | Uses a drone slot while flying; stockpile limited by storage |
| Strengths | Cheap explosive at any range; the impact noise doubles as a lure ("make them go there") |
| Weaknesses | One shot, small radius, needs a spotter/designation for long range |
| Visual notes | Scrappy look: zip ties, exposed electronics, a warhead taped underneath. Camera feed goes static on impact. |

### 4.4 Armed overwatch drone "Harrier-UAV"
*Reference: MALE armed UAV (MQ-9 class), heavily scaled down in game.*

| | |
|---|---|
| Role | Persistent armed overwatch of a sector, outposts or a supply convoy route |
| Weapons | 2–4 light guided missiles / small guided bombs; laser designator |
| Noise | Medium (high altitude turboprop hum) |
| Unlock | Research after `jet_strikes` |
| Cost | High (~300 CP), max 1 |
| Limits | Operated from the Drone Operator Room, takes 2 drone slots |
| Strengths | Hours of coverage, strikes anywhere, designates for jets and artillery |
| Weaknesses | Very expensive, slow to rearm (must return to base / air base) |
| Visual notes | Long thin wings, bulbous nose, V-tail. Seen from far above as a small silhouette; strike shown via grey thermal camera view with crosshair. |

### 4.5 Drone Operator Room (building) (plan)
- Holds operators (survivors with a drone skill level) and drone slots.
- Each operator runs a couple of drones on autopilot patrols; higher skill = longer patrols, better spotting, faster strikes.
- Upgrades: extra slots · Thermal cameras (night) · Laser designation · In-house assembly of Gnats and Wasps from materials · Signal relay mast (extends range to outposts).

---

### 4.6 Patrol mode: 24/7 drone watch (plan)
*Requested by Reinder (2026-12-13).*

- Every recon drone (Gnat, Kestrel, Harrier-UAV) can be put on **Patrol**: draw a route or area once in the Drone Operator Room, switch it on, and the drones fly it around the clock.
- **Automatic shift change:** the operator room swaps drones that need to recharge or refuel, so a patrol stays covered 24/7 as long as you have enough drones and operators on the patrol. A gap in coverage shows on the map.
- **Spot → report → track:** when a patrol drone spots a horde it automatically
  1. sends a radio report with an alert ("Horde, ~1,800, sector D4, moving north-east"),
  2. breaks off its route and **shadows the horde** (stays on it as spotter and keeps its marker live on the map),
  3. hands back to the route when the horde is destroyed, lost or you release it.
- **The player decides what happens next.** The report gives quick-action buttons: fire artillery, fire an MLRS precision strike, send the Hornet or call the Spectre, or just keep watching. The fire missions themselves are handled in the artillery design (`docs/units/artillery.md`), including the optional Overwatch mode.
- A shadowing drone counts as a **spotter** for every fire mission: artillery, MLRS, airstrikes, the Spectre.
- **Patrol rules** per patrol (set once): day only / night only / always · ignore groups smaller than X · ignore radar contacts · how many drones may break off to shadow at once.
- Quiet by design: Gnat and Kestrel are low noise, so a 24/7 patrol does not raise the base's Noise Level.

## 5. Fixed-wing / jets

### 5.1 High Command airstrike: "Fast Air" (built)
*Reference: multirole fighter-bombers (F-16 / F-35 / Gripen class), never controlled directly.*

| | |
|---|---|
| Role | Answer to a mega-horde: one devastating bombing run |
| Strike types | **Built:** heavy bomb run (4 bombs, 14 m apart, kill 16 m each) · fuel-air bomb (kill 28 m, damage to 50 m). **Plan:** precision strike on a marked target · minefield run (§5.4) · incendiary run (burns the landscape for a long time with heavy black smoke) |
| Noise | Extreme, short (jet roar + explosions); everything for a large area turns towards the impact |
| Unlock | Research `jet_strikes`, then `fuel_air_bomb` |
| Cost | 120 CP / 200 CP per strike, 180 s cooldown |
| Limits | At least 120 m / 160 m from the base; refused when anything of yours is in the blast. The target does not have to be spotted |
| Strengths | The biggest single blow in the game, also fells trees. Plan: destroys bridges to cut a horde route (rebuild later) |
| Weaknesses | Expensive, delayed (strike arrives after a short countdown), the noise can wake other mega-hordes |
| Visual notes | Jets enter from the map edge at low level, sonic roar arrives after them, bombs tumble out, a chain of explosions walks across the horde, burning wrecks of houses and splintered trees afterwards. |

### 5.2 Own air base: station jets (plan)
- The airstrip is built and holds the Spectre. Own jets are a later step after `gunship`: control tower and jet hangar next to the strip.
- 2 jets to start, +1 per extra jet hangar (max 4). Jets are bought with CP once, then each sortie costs **fuel + bombs** instead of CP.
- Strikes are **faster** (shorter countdown) and **cheaper** than calling High Command, but the air base itself is a huge noise and light source and must be walled in like a second fortress.

### 5.3 Heavy gunship "Spectre": the flying monster (built)
*Reference: AC-130 gunship. Confirmed by Reinder (2026-12-13) as the big late-game air unit; own runway and gunner seat asked for on 2026-12-20.*

The biggest machine in the game. It arrives, banks into a left-hand orbit over a chosen area and keeps firing until it runs out of ammo or the orbit time ends.

| | |
|---|---|
| Role | Orbit over one area and shred everything in it: hold a breached wall, cover an outpost, or wipe out a roaming horde out on the map |
| Weapons (all on the left side, firing down into the orbit centre) | **105 mm howitzer**: slow, huge blast, flattens dense horde cores, knocks down trees and houses · **40 mm Bofors autocannon**: rapid exploding shells, the main horde shredder · **25 mm Gatling**: constant stream for stragglers and close to own walls |
| Orbit | Area chosen on the map: orbit radius 140 m, targets within 110 m of the centre. 240 s on station, or until all guns are empty. Can be sent to another area in the air |
| Ammo per sortie | 25 mm: 1,800 · 40 mm: 120 · 105 mm: 30. Rearms in 90 s with at least one ground crew |
| Noise | 25 while flying (high and far, quieter than a helicopter), more with every 105 mm shell |
| Unlock | Research `airfield` (airstrip), then `gunship`. Buy the aircraft once for 400 CP; after that each sortie costs 150 L fuel plus ammo. The earlier idea of a separate High Command call-in was dropped |
| Limits | One gunship, one airstrip |
| Friendly fire | None: only the dead are hurt |
| Strengths | Turns a losing night into a held night; the best tool for wiping a roaming mega-horde off the map before it ever reaches you |
| Weaknesses | Expensive, thirsty (a sortie every night runs the fuel dry), and lost when the strip is destroyed while it is parked. It needs no spotter: it sees its own target area |

**Combo with artillery (horde hunting):**
1. A Kestrel drone or recon team spots a roaming horde.
2. Artillery opens with HE / incendiary to break it up and slow it down.
3. A siren decoy from the scout helicopter holds the horde together in the kill zone, while the Spectre's 105 mm and Bofors work through it.
4. Option (plan): a Wasp drops the bridge they would escape over.

**Visual notes:** big grey four-engine propeller aircraft, high and dark, circling slowly. From the side: muzzle flashes along the fuselage, the 105 mm with a heavy thump and recoil, Bofors in fast double bangs, the Gatling as a solid red tracer line down to the ground. On the ground: a ring of explosions, burning trees, black smoke, wrecked houses. **Gunner seat** (built): firing is automatic, but while the Spectre is on station you can take the seat yourself: thermal view (white-hot / black-hot), crosshairs, keys 1 / 2 / 3 for the three guns, own aim up to 160 m from the orbit centre.

### 5.4 Aerial minefields (plan)
*Approved by Reinder (2026-12-13): **scatterable** mines come only from aircraft, not from artillery. Minefields you lay by hand in front of the fence are separate and already in the game (research `minefields`).*

| Delivery | How it works | Unlock | Cost |
|---|---|---|---|
| **Mule / Ox mine dispenser** | Helicopter loadout (Volcano-style canisters on the sides). Fly a line or area, mines scatter along the path. Laying is loud (rotor noise), so lay fields by day or use the quiet route | Research "Aerial mine dispenser" after `minefields`, needs a transport helicopter | Mines from storage / HQ ammo drop + fuel |
| **Fast Air minefield run** | High Command strike type: jets drop mine canisters along a drawn line, e.g. across a road or in front of a bridge | Research after `jet_strikes` + `minefields` | CP per run, shares the airstrike cooldown |
| **Own air base** | Stationed jets can fly minefield runs for fuel + mines instead of CP | Own jets (§5.2) | Fuel + mines |

- **Use:** block an approach route, protect a bridge or a flank of the base, or lay a field in the path of a roaming horde the drones are tracking.
- **Mine types:** anti-personnel (crowds) and a heavier variant with a bigger blast, mainly for sealing bridges and roads against mega-hordes.
- **Fields are shown** on the map as hatched zones; own units and vehicles route around them automatically. Mines **self-destruct** after a set number of nights (realistic, and keeps the map from turning into one big minefield).
- **Noise:** every triggered mine is an explosion spike, so a busy minefield pulls more dead towards it. Good far from the base, bad right outside your walls.
- **Clearing:** engineers can clear your own field when you want the route back.

### 5.5 Cargo aircraft (delivery only, not a unit) (plan)
- High Command uses a cargo plane for **parachute airdrops** (GDD §7.5). Visual only: high silhouette, crates under parachutes. With your own runway it can **land**, giving bigger, cheaper deliveries.

---

## 6. Research and unlock summary

Built, in the **intel** branch of the game: `motion_sensors` → `drones` → `heli_payload` → `attack_helicopters` → `airfield` → `gunship`, and `heli_payload` → `jet_strikes` → `fuel_air_bomb`. Separate: `radar` → `aerostat`.

| Planned node | Unlocks |
|---|---|
| Transport helicopters | Own Wren and Mule |
| Door gunners → Door minigun | Reaper, then its miniguns |
| Helicopter flares → Long-burn flares | Illumination and lure flares for all helicopters |
| Heavy pad | Ox heavy lift |
| Drone patrols | Drone Operator Room, patrol routes, shadowing a horde |
| Fixed-wing drones | Launch rail, Kestrel |
| Armed drones | Wasp, Harrier-UAV |
| Aerial mine dispenser | Mine-laying loadout for Mule / Ox, minefield runs for jets |
| Own jets | Control tower, jet hangar, landing cargo planes |

Laser designation for drones comes with the MLRS, see the artillery doc §4.1.

## 7. Counterplay and fun moments (design hooks)

- **The Pied Piper**: a Wren with loudspeaker leads a 3,000-strong horde away from a breached wall and into an artillery kill zone or across a bridge you then blow with a Wasp.
- **Hot LZ**: a Mule rescues a survivor family from a rooftop while the Hornet keeps the street clear; the noise means the next night will be worse. Worth it?
- **Silent war**: a base that only uses drones stays quiet; a base that flies helicopters every hour pays with bigger nights.
- **Crash site**: a downed Hornet pilot holds out in a petrol station; send the Mule, or write the pilot off.
- **Monster in the sky**: drone spots a 4,000 horde drifting towards your farms; artillery breaks it up, the Spectre circles and its noise keeps the horde in the kill zone until nothing moves.
- **Scorched earth**: incendiary airstrike on a forest the horde walks through; fires burn out over time and leave a black, smoking scar (matches the visual detail rules).

## 8. Open points for later balance

- Prices of the planned units above are starting values.
- The Spectre stays a big moment because of its fuel use (150 L per take-off, checked in the fuel balance of 2026-12-22), not because of a cooldown.
