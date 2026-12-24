// MG nest turret logic: pick a target in the arc, yaw towards it, fire only when aligned.
#pragma once

#include <cstdint>
#include <vector>

#include "horde.h"
#include "rng.h"
#include "smoke.h"
#include "types.h"

namespace dp {

constexpr float MG_RANGE = 40.0f;
constexpr float MG_HALF_ARC = 60.0f * DEG;
// On a wall the MG sits on a sponson just outside the wall face: it sweeps along the wall both
// ways (Reinder 2026-12-20), 200 degrees centred outward.
constexpr float MG_WALL_HALF_ARC = 100.0f * DEG;
constexpr float MG_YAW_RATE = 90.0f * DEG; // per second
constexpr float MG_ALIGN_TOL = 3.0f * DEG;
constexpr float MG_ROUNDS_PER_S = 10.0f;
constexpr float MG_HIT_CHANCE = 0.25f; // x2 at night with the searchlight
constexpr float MG_DAMAGE = 34.0f;
constexpr int MG_TRACER_EVERY = 3;
constexpr float MG_MUZZLE_OFFSET = 1.2f; // metres from pivot to barrel tip

struct ShotEvent {
	// Step 3d: who fired. 0 MG tower (turret = structure index), 1 CIWS (structure index), 2 soldier
	// (turret = squad id, tier = wall tier of the cell the soldier stands on, 0 on the ground).
	// Step 3f: 3 vehicle (turret = vehicle id, tier = weapon: 0 .50 cal, 1 30 mm, 2 120 mm, 3 coax).
	// Air wing: 4 attack helicopter chain gun (turret = helipad structure index, oz = muzzle height).
	enum Source : uint8_t { Mg = 0, Ciws = 1, Soldier = 2, Vehicle = 3, Heli = 4 };
	uint8_t source = Mg;
	int tier = 0;
	bool on_mg = false; // soldier on a wall-mounted MG deck (render: deck height)
	int turret = -1; // structure id
	float ox = 0.0f, oy = 0.0f; // muzzle position (metres)
	float yaw = 0.0f; // barrel yaw at the moment of firing
	float oz = 0.0f; // Heli: muzzle height above the ground under it
	float length = MG_RANGE; // tracer travel distance
	bool tracer = false;
	bool hit = false;
};

// Research effects on every MG (step 3b). Defaults = no research.
struct MgMods {
	float hit_bonus = 0.0f; // added to MG_HIT_CHANCE (before the searchlight multiplier)
	float lit_mult = 2.0f; // hit chance multiplier with the searchlight on
	float yaw_rate = MG_YAW_RATE; // radians per second
	// Smoke in the simulation: no new target through dense smoke, hit chance down through thin smoke.
	const SmokeField *smoke = nullptr;
};

struct MgTurret {
	float x = 0.0f, y = 0.0f; // pivot position (metres)
	float yaw_center = 0.0f;
	float half_arc = MG_HALF_ARC; // MG_WALL_HALF_ARC on a wall sponson
	float yaw = 0.0f; // current barrel yaw
	int target = -1;
	float retarget_timer = 0.0f;
	float fire_acc = 0.0f;
	int round_counter = 0;
	float firing = 0.0f; // 0..1 activity, used for noise; decays fast
	float flash = 0.0f; // muzzle flash timer for rendering

	struct Result {
		int rounds = 0;
		int hits = 0;
		int kills = 0;
	};

	void reset(float px, float py, float center) {
		*this = MgTurret();
		x = px;
		y = py;
		yaw_center = center;
		yaw = center;
	}

	bool in_arc(float px, float py) const;
	// lit: searchlight on (night + powered) -> hit chance x2.
	Result update(float dt, Horde &horde, bool lit, int &ammo, Rng &rng, std::vector<ShotEvent> *shots, int id,
			const MgMods &mods = MgMods());
	// Nearest live zombie in the arc (-1 if none). Uses the horde hash when it is valid and large.
	// With smoke: the nearest one not behind dense smoke.
	int pick_target(const Horde &horde, const SmokeField *smoke = nullptr) const;
};

} // namespace dp
