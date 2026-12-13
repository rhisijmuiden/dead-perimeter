# Air Wing: unit ideas

> Status: **ideas / proposal**, not final balance. Part of the per-branch unit design (infantry, armour, air, artillery, fortifications, power/economy, recon). Builds on GDD §4.1 (noise), §7.2 (High Command), §7.4 (air wing) and the Intelligence & Air research line (§10).

Modern military, realistic, no sci-fi. Real aircraft are only used as a *reference* for silhouette and role; in-game names are generic designations so we are free with stats and art.

---

## 1. Design pillars for air

1. **Air power is a scalpel, not a lawnmower.** Aircraft thin hordes, scout and rescue. They do not hold walls. Walls and guns still win the night.
2. **Noise is the price.** Every rotor and jet engine pulls the dead. Air units are the strongest *tool* for moving hordes and the easiest way to lead them home by mistake.
3. **Hard limits, few units.** A handful of helipads, a small drone fleet, a couple of jets late. Each aircraft matters and has a name and a pilot.
4. **No micromanagement.** Aircraft get an *order* (patrol area, escort, strike target, ferry run) and execute it, then return to rearm on their own.
5. **Fuel and ammo matter.** Aircraft burn fuel (petrol stations, HQ deliveries) and rearm at a hangar. Running dry means grounded, not lost.

## 2. Shared rules

### 2.1 Noise
| Noise class | Meaning | Horde reaction |
|---|---|---|
| Low | Hearing range ~ a city block | Only nearby stragglers turn |
| Medium | ~ a neighbourhood | Small groups drift towards it |
| High | ~ a district | Hordes on the flight path follow while it lasts |
| Very high | ~ a quarter of the map | Hordes follow, roaming mega-hordes may wake |
| Extreme | Map-wide spike, short | Everything turns towards the impact point for a while |

- A flying aircraft leaves a **noise trail** along its route; the dead follow the trail, not just the aircraft.
- **Quiet route** toggle (GDD §7.4): route avoids known hordes and the base. Longer flight, more fuel.
- **Hover and landing** are louder than cruise. Take-off from the base is always loud: pad placement in the inner ring with noise berms helps.
- Night flights with searchlight on add a **light** attraction on top of the noise.

### 2.2 Limits and infrastructure
| Building | Holds | Notes |
|---|---|---|
| Helipad | 1 helicopter | Max pads scale with base size, roughly 2 / 4 / 6 (small / medium / large base) |
| Helicopter hangar | Repairs + rearms 2 helicopters | Needed to rearm attack helis; without it only refuel |
| Fuel depot (aviation) | Fuel stock for aircraft | Linked to the fuel resource |
| Drone Operator Room | 4 drone slots, +2 per upgrade (max 8) | Needs power + an operator survivor |
| Drone launch rail | Launch point for fixed-wing drones | Small, cheap, outside the inner ring is fine |
| Airstrike uplink | Allows jet strikes from High Command | Radio room upgrade, research node |
| Runway + control tower + jet hangar | Own air base: 2 jets, +1 per extra hangar (max 4) | Needs a long flat secured strip, very late game |

### 2.3 Cost model (proposal)
- **CP** buys the airframe (one-off requisition, delivered by HQ).
- **Fuel** per sortie; **ammo** per rearm (from storage or HQ ammo drops).
- **Lost aircraft** can be re-requisitioned at 50 % CP if the pilot survived (rescue mission with a transport heli or ground team).
- CP values below are relative, assuming a rank arrives every 3–5 nights at Standard. Balance pass later.

### 2.4 Pilots and crew
- Every helicopter and jet has a named pilot (survivor portrait system, GDD §8). Pilots gain experience: faster turnarounds, better accuracy, fewer crashes.
- A downed aircraft becomes a **crash site**: pilot holds out for a limited time, the crash draws the dead (fire + noise). Rescue = CP bonus + pilot keeps rank.
- No anti-air from zombies, so aircraft are only lost to: crashes from damage while hovering low over big hordes (dead pulling at skids at landing zones), running out of fuel far away, friendly fire from heavy artillery, or landing in an overrun zone.

---

## 3. Helicopters

### 3.1 OH-scout helicopter "Wren"
*Reference: light observation helicopter (OH-58 / Bell 407 class).*

| | |
|---|---|
| Role | Fast recon, horde spotting, decoy / horde shepherd |
| Weapons | Door-mounted 7.62 mm MG (self-defence, light thinning), smoke grenades for marking |
| Optional loadout | Loudspeaker pod: +noise on purpose to lead hordes (the "Pied Piper") |
| Noise | High (lowest of the helicopters) |
| Unlock | Research: Helipad + hangar → Scout helicopter. Rank 3 Major |
| CP cost | Low-medium (~150 CP) |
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
| CP cost | Medium (~250 CP) |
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
| CP cost | High (~400 CP) |
| Fuel | High |
| Limits | Max 1 per base, needs heavy pad |
| Strengths | Moves artillery and vehicles over rivers, builds forward fire bases fast, evacuates a falling outpost in one trip |
| Weaknesses | Huge noise footprint, slow, expensive to run, useless in combat |
| Visual notes | Twin rotors, long fuselage, open rear ramp, a howitzer swinging underneath. Very heavy rotor wash: trees sway, loose sheets of metal fly. |

### 3.4 Attack helicopter "Hornet"
*Reference: dedicated attack helicopter (AH-64 class).*

| | |
|---|---|
| Role | Horde thinning, close air support for walls and outposts, hunting roaming hordes |
| Weapons | 30 mm chain gun (turret, aims where the nose sensor points), rocket pods (70 mm, HE / flechette for crowds), optional incendiary rockets (research, sets trees and buildings on fire) |
| Noise | Very high |
| Unlock | Rank 4 Colonel, needs helipad + hangar (for rearming) |
| CP cost | High (~450 CP) |
| Fuel / ammo | Medium fuel, high ammo use; rearm at hangar after every sortie |
| Limits | Max 2 per base (High Command won't trust you with more) |
| Strengths | Best single anti-horde unit outside artillery; fast response anywhere on the map; can break up a horde before it reaches the walls |
| Weaknesses | Short sorties (ammo), expensive to rearm, its noise pulls *more* dead into the fight. Hovering over a dense horde at low level is risky |
| Orders | Close air support on wall section · Engage horde at point · Patrol and engage · Escort Mule |
| Visual notes | Narrow, angular silhouette, stepped tandem cockpit, stub wings with rocket pods. Muzzle flashes from the chin gun, rockets streaking out with smoke trails, shell casings raining down. Night: IR sensor ball glows faintly, no searchlight needed (quieter on light). |

### 3.5 Gunship variant "Hornet-FLIR" (research upgrade, not a new unit)
- Night-vision / thermal sensor upgrade for attack and scout helis: engages at night **without** searchlights, so no light attraction. Research node after Scout / attack / transport helicopters.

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
| Unlock | Research: Scout / attack / transport helicopters. Rank 3 Major (one rank earlier than the Hornet) |
| CP cost | Medium (~250 CP) |
| Fuel / ammo | Medium fuel, high ammo use; rearms at the hangar |
| Limits | Uses a helipad |
| Strengths | Cheap and fast answer to a horde at the wall, long time on station, the noise drags dead away from a weak section |
| Weaknesses | Less punch than the Hornet (no rockets), has to fly low so a very dense horde is risky, must not orbit too close to own walls (friendly fire margin) |
| Orders | Orbit wall section · Orbit horde at point · Escort convoy / Mule |
| Visual notes | Utility helicopter flying banked on its side in a tight circle, gunners leaning out on harnesses, long muzzle flashes and tracer lines down into the horde, a stream of shell casings falling out of the doors, rotor wash blowing smoke and dust around. With miniguns: a continuous buzz-saw sound and solid red tracer streams. |

### 3.7 Helicopter flares (research upgrade for all helicopters)
*Requested by Reinder (2026-12-13).*

Two kinds of flare, both fitted to every helicopter after research, no extra unit:

| Flare | What it does | Use |
|---|---|---|
| **Illumination flare** (parachute) | Dropped over an area, floats down slowly and lights it brightly for a while | MG towers, wall guns and snipers can see and fire at night without the base's own searchlights. Light the killing ground in front of a wall, or a horde the drones are tracking |
| **Lure flare** (ground burner) | Dropped on the ground far from the base, burns bright for a long time | The dead react to bright light: a line of lure flares draws a horde away from the walls or into an artillery kill zone, **without** the noise of a hovering helicopter |

- Research node "Helicopter flares" after Scout / attack / transport helicopters; upgrade "Long-burn flares" for longer burn time and a bigger light radius.
- Flares are ammo: carried per sortie (e.g. 6 per helicopter, 12 on the Mule/Ox), restocked at the hangar from storage / HQ ammo drops.
- Order: **Drop flares** on a point or along a line. The Wren is the natural flare carrier: fast, and the quietest helicopter, so the light does the luring instead of the rotor noise.
- Watch out: an illumination flare over your *own* base at night also draws the dead to it. Light out there, not over the walls.
- Visual notes: bright white-yellow light under a small parachute, swinging slowly, long moving shadows of trees and zombies, white smoke trail drifting up. Lure flares burn red on the ground with sparks and smoke.

## 4. Drones

Drones are the quiet side of the air wing. They are what the player uses when they *don't* want to move hordes.

### 4.1 Quadcopter recon drone "Gnat"
*Reference: small commercial-style military quadcopter.*

| | |
|---|---|
| Role | Close recon, spotting over walls and around outposts, looking inside buildings for survivors |
| Weapons | None |
| Noise | Low (high-pitched buzz, only nearby dead react) |
| Range / endurance | Short range (~ district), short battery; auto-returns to recharge |
| Unlock | Research: Drone Operator Room. Rank 2 Captain (via HQ) or built in-house |
| Cost | Very low (~40 CP or built from materials + power) |
| Limits | Uses a drone slot |
| Strengths | Cheap, quiet, many of them, perfect wall spotter for mortars and artillery |
| Weaknesses | Short range, fragile, no night vision until upgraded |
| Visual notes | Tiny four-rotor drone, blinking LED (can be turned off at night), little camera gimbal. Feed shown as a small picture-in-picture camera window with grainy, desaturated look. |

### 4.2 Fixed-wing recon drone "Kestrel"
*Reference: hand/rail-launched tactical UAV (Raven / ScanEagle class).*

| | |
|---|---|
| Role | Wide-area patrols, finds roaming mega-hordes and survivor groups, artillery spotter at long range |
| Weapons | None (laser designator after research: lets jets and artillery hit with precision) |
| Noise | Low (barely audible from the ground) |
| Range / endurance | Long range (whole map regions), long endurance |
| Unlock | Rank 4 Colonel ("recon drones") or Drone Operator Room upgrade |
| Cost | Low-medium (~120 CP) |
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
| Unlock | Rank 5 General ("armed drones") or late Drone Operator Room research |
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
| Unlock | Rank 5 General + Airstrike uplink |
| Cost | Very high (~600 CP), max 1 (2 with own air base) |
| Limits | Operated from the Drone Operator Room, takes 2 drone slots |
| Strengths | Hours of coverage, strikes anywhere, designates for jets and artillery |
| Weaknesses | Very expensive, slow to rearm (must return to base / air base) |
| Visual notes | Long thin wings, bulbous nose, V-tail. Seen from far above as a small silhouette; strike shown via grey thermal camera view with crosshair. |

### 4.5 Drone Operator Room (building)
- Holds operators (survivors with a drone skill level) and drone slots.
- Each operator runs a couple of drones on autopilot patrols; higher skill = longer patrols, better spotting, faster strikes.
- Upgrades: extra slots · Thermal cameras (night) · Laser designation · In-house assembly of Gnats and Wasps from materials · Signal relay mast (extends range to outposts).

---

### 4.6 Patrol mode: 24/7 drone watch
*Requested by Reinder (2026-12-13).*

- Every recon drone (Gnat, Kestrel, Harrier-UAV) can be put on **Patrol**: draw a route or area once in the Drone Operator Room, switch it on, and the drones fly it around the clock.
- **Automatic shift change:** the operator room swaps drones that need to recharge or refuel, so a patrol stays covered 24/7 as long as you have enough drones and operators on the patrol. A gap in coverage shows on the map.
- **Spot → report → track:** when a patrol drone spots a horde it automatically
  1. sends a radio report with an alert ("Horde, ~1,800, sector D4, moving north-east"),
  2. breaks off its route and **shadows the horde** (stays on it as spotter and keeps its marker live on the map),
  3. hands back to the route when the horde is destroyed, lost or you release it.
- **The player decides what happens next.** The report gives quick-action buttons: fire artillery, fire an MLRS precision strike, send the Hornet or call the Spectre, or just keep watching. The fire missions themselves are handled in the artillery design (`docs/units/artillery.md`), including the optional Overwatch mode.
- A shadowing drone counts as a **spotter** for every fire mission: artillery, MLRS, airstrikes, the Spectre.
- **Patrol rules** per patrol (set once): day only / night only / always · ignore groups smaller than X · thermal camera at night (needs research) · how many drones may break off to shadow at once.
- Quiet by design: Gnat and Kestrel are low noise, so a 24/7 patrol does not raise the base's Noise Level.

## 5. Fixed-wing / jets

### 5.1 High Command airstrike: "Fast Air"
*Reference: multirole fighter-bombers (F-16 / F-35 / Gripen class), never controlled directly.*

| | |
|---|---|
| Role | Answer to a mega-horde: one devastating bombing run |
| Strike types | Carpet run (line of unguided bombs) · Precision strike (guided bombs on a designated point, needs drone/spotter) · Minefield run (see §5.4) · Incendiary run (napalm-style fire line; research, burns the landscape for a long time with heavy black smoke) |
| Noise | Extreme, short (jet roar + explosions); everything for a large area turns towards the impact |
| Unlock | Rank 5 General + Airstrike uplink research |
| Cost | Very high per strike (~500 CP), long cooldown (e.g. 1 per 2 nights) |
| Limits | Target must be spotted; minimum distance from own walls; friendly fire possible |
| Strengths | Kills thousands in one pass, destroys bridges to cut a horde route (rebuild later) |
| Weaknesses | Expensive, delayed (strike arrives after a short countdown), the noise can wake other mega-hordes |
| Visual notes | Jets enter from the map edge at low level, sonic roar arrives after them, bombs tumble out, a chain of explosions walks across the horde, burning wrecks of houses and splintered trees afterwards. |

### 5.2 Own air base: station jets
- Unlocked via research Runway and control tower (end of the Intelligence & Air line), needs a long flat cleared strip inside a secured zone.
- 2 jets to start, +1 per extra jet hangar (max 4). Jets are bought with CP once, then each sortie costs **fuel + bombs** instead of CP.
- Strikes are **faster** (shorter countdown) and **cheaper** than calling High Command, but the air base itself is a huge noise and light source and must be walled in like a second fortress.

### 5.3 Heavy gunship "Spectre": the flying monster
*Reference: AC-130 gunship. Confirmed by Reinder (2026-12-13) as the big late-game air unit.*

The biggest, loudest machine in the game. It arrives, banks into a left-hand orbit over a chosen area and keeps firing until it runs out of ammo or the orbit time ends.

| | |
|---|---|
| Role | Orbit over one area and shred everything in it: hold a breached wall, cover an outpost, or wipe out a roaming horde out on the map |
| Weapons (all on the left side, firing down into the orbit centre) | **105 mm howitzer**: slow, huge blast, flattens dense horde cores, knocks down trees and houses · **40 mm Bofors autocannon**: rapid exploding shells, the main horde shredder · **25 mm Gatling**: constant stream for stragglers and close to own walls |
| Orbit | Area chosen on the map (radius about a city block). Orbit time ~1 in-game night segment, or until ammo is gone. Guns aim along the barrels at the orbit centre |
| Noise | Very high and sustained: everything in a wide circle walks towards the orbit for as long as it lasts |
| Unlock, step 1 | **High Command call-in**: rank 5 General + Airstrike uplink. Costs CP per call, long cooldown (e.g. 1 per 3 nights) |
| Unlock, step 2 | **Stationed at your own air base**: research "Gunship hangar" after Runway and control tower. Buy the aircraft once with CP; after that each sortie costs fuel + ammo, with a much shorter cooldown (rearm and refuel time) |
| Limits | 1 gunship per air base. Needs a long runway and its own large hangar |
| Friendly fire | 105 mm has a minimum safe distance from own walls and troops; 40 mm and 25 mm can fire close to the walls |
| Strengths | Turns a losing night into a held night; the best tool for wiping a roaming mega-horde off the map before it ever reaches you |
| Weaknesses | The noise pulls hordes from far around into the orbit (which is great out on the map, risky over your base); expensive; useless without a spotter (drone, recon team, radar, watchtower) for targets outside the base |

**Combo with artillery (horde hunting):**
1. A Kestrel drone or recon team spots a roaming horde.
2. Artillery opens with HE / incendiary to break it up and slow it down.
3. The Spectre takes over the orbit: its noise keeps the horde together *in the kill zone* instead of spreading out, while the 105 mm and Bofors work through it.
4. Option: a Wren leads the stragglers back into the orbit; a Wasp drops the bridge they would escape over.

**Visual notes:** big grey four-engine propeller aircraft, high and dark, circling slowly. From the side: muzzle flashes along the fuselage, the 105 mm with a heavy thump and recoil, Bofors in fast double bangs, the Gatling as a solid red tracer line down to the ground. On the ground: a ring of explosions, burning trees, black smoke, wrecked houses. Optional thermal camera view (white-hot / black-hot) with crosshairs and the three gun picks, but firing stays automatic: you pick the area, the crew does the rest (no micromanagement).

### 5.4 Aerial minefields
*Approved by Reinder (2026-12-13): scatterable mines exist, but **only aircraft can lay them**. Artillery and infantry cannot.*

| Delivery | How it works | Unlock | Cost |
|---|---|---|---|
| **Mule / Ox mine dispenser** | Helicopter loadout (Volcano-style canisters on the sides). Fly a line or area, mines scatter along the path. Laying is loud (rotor noise), so lay fields by day or use the quiet route | Research "Aerial mine dispenser" after Scout / attack / transport helicopters, rank 4 | Mines from storage / HQ ammo drop + fuel |
| **Fast Air minefield run** | High Command strike type: jets drop mine canisters along a drawn line, e.g. across a road or in front of a bridge | Rank 5 + Airstrike uplink | CP per run, shares the airstrike cooldown |
| **Own air base** | Stationed jets can fly minefield runs for fuel + mines instead of CP | Runway and control tower | Fuel + mines |

- **Use:** block an approach route, protect a bridge or a flank of the base, or lay a field in the path of a roaming horde the drones are tracking.
- **Mine types:** anti-personnel (crowds) and a heavier variant with a bigger blast, mainly for sealing bridges and roads against mega-hordes.
- **Fields are shown** on the map as hatched zones; own units and vehicles route around them automatically. Mines **self-destruct** after a set number of nights (realistic, and keeps the map from turning into one big minefield).
- **Noise:** every triggered mine is an explosion spike, so a busy minefield pulls more dead towards it. Good far from the base, bad right outside your walls.
- **Clearing:** engineers can clear your own field when you want the route back.

### 5.5 Cargo aircraft (delivery only, not a unit)
- High Command uses a cargo plane for **parachute airdrops** (GDD §7.2). Visual only: high silhouette, crates under parachutes. With your own runway it can **land**, giving bigger, cheaper deliveries.

---

## 6. Research and unlock summary

| Research node (Intelligence & Air) | Unlocks |
|---|---|
| Helipad + hangar | Helipad, helicopter hangar, aviation fuel depot |
| Scout / attack / transport helicopters | Wren, Mule, Reaper (rank 3); Hornet (rank 4) |
| Door minigun | Miniguns for the Reaper |
| Helicopter flares → Long-burn flares | Illumination and lure flares for all helicopters |
| Thermal sensors | Night operations without searchlights for helis and drones |
| Heavy pad | Ox heavy lift (rank 4) |
| Drone Operator Room (Logistics line) | Gnat, operator room |
| Fixed-wing drones | Launch rail, Kestrel |
| Laser designation | Precision strikes, Kestrel designator |
| Armed drones | Wasp, Harrier-UAV (rank 5) |
| Aerial mine dispenser | Mine-laying loadout for Mule / Ox (rank 4), minefield runs for jets |
| Airstrike uplink | Fast Air strikes (rank 5) |
| Runway and control tower | Own air base, jets, landing cargo planes |
| Gunship hangar | Spectre stationed at your own air base |

| Rank | Air items in the catalogue |
|---|---|
| 2 Captain | Gnat recon drones |
| 3 Major | Wren scout, Mule transport, Reaper door-gunner heli |
| 4 Colonel | Hornet attack heli, Ox heavy lift, Kestrel recon drone |
| 5 General | Wasp strike drones, Harrier-UAV, Fast Air strikes, Spectre call-in from High Command |

## 7. Counterplay and fun moments (design hooks)

- **The Pied Piper**: a Wren with loudspeaker leads a 3,000-strong horde away from a breached wall and into an artillery kill zone or across a bridge you then blow with a Wasp.
- **Hot LZ**: a Mule rescues a survivor family from a rooftop while the Hornet keeps the street clear; the noise means the next night will be worse. Worth it?
- **Silent war**: a base that only uses drones stays quiet; a base that flies helicopters every hour pays with bigger nights.
- **Crash site**: a downed Hornet pilot holds out in a petrol station; send the Mule, or write the pilot off.
- **Monster in the sky**: drone spots a 4,000 horde drifting towards your farms; artillery breaks it up, the Spectre circles and its noise keeps the horde in the kill zone until nothing moves.
- **Scorched earth**: incendiary airstrike on a forest the horde walks through; fires burn out over time and leave a black, smoking scar (matches the visual detail rules).

## 8. Open points for later balance

- Exact CP prices, fuel use and cooldowns (needs the economy pass from the power/economy branch).
- Pad limits per base size in tiles.
- Spectre orbit time, ammo per sortie and cooldowns, so it stays a big moment and not an every-night button.
