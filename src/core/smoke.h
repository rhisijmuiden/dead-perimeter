// Smoke in the simulation (docs/ARCHITECTURE.md "Smoke in the simulation"): a small fixed pool of
// round smoke clouds on the ground plane, spawned where the FX draws smoke banks and columns (big
// impacts, collapses, burning buildings and wrecks). Dense smoke along a line of fire stops a shooter
// from picking a target through it, thin smoke costs hit chance; it hides walkers from eyes (fog of
// war, drones) and dims bright lights for the dead. Sound, radar and motion sensors ignore it.
// No allocation after reset(); lookups go through a coarse grid of cloud bit masks.
#pragma once

#include <cstdint>
#include <vector>

#include "types.h"

namespace dp {

constexpr int SMOKE_MAX = 64; // pool size (one bit each in the grid masks)
constexpr float SMOKE_GRID_M = 16.0f; // lookup grid cell (m)
// Optical depth: a cloud's `density` is the depth of a line straight through its centre; a line at
// offset d crosses density * sqrt(1 - (d/r)^2). Depths of all clouds on a line add up.
constexpr float SMOKE_BLOCK = 1.0f; // at or above: no new target through it, a walker in it is unseen
constexpr float SMOKE_THIN = 0.05f; // below: no effect at all
constexpr float SMOKE_HIT_PENALTY = 0.5f; // hit chance x (1 - 0.5 depth) below SMOKE_BLOCK (min x0.5)
constexpr float SMOKE_THERMAL_MULT = 0.25f; // thermal sights (attack helicopter) feel a quarter of the depth
constexpr float SMOKE_FADE_IN_S = 1.5f; // a new cloud reaches full density over this
constexpr float SMOKE_FADE_FRAC = 0.5f; // the last half of its life it thins out to nothing
constexpr float SMOKE_GROW = 0.35f; // radius grows by 35 % over its life
constexpr float SMOKE_DRIFT = 0.3f; // drift = this x the FX wind velocity (0.5 + 2.5 wind m/s)
constexpr float SMOKE_KEPT_FADE_S = 10.0f; // a column whose fire went out fades over this

enum class SmokeKind : uint8_t { Bank, Collapse, Column, Wreck };

struct SmokeCloud {
	float x = 0.0f, y = 0.0f; // centre (m)
	float r = 0.0f; // current radius (m)
	float r0 = 0.0f; // radius at spawn
	float density = 0.0f; // peak optical depth through the centre
	float t = 0.0f, life = 0.0f; // age / lifetime (s)
	float fade_s = 0.0f; // thins to nothing over the last fade_s of its life
	float dn = 0.0f; // density now (set by update / spawn / keep)
	float drift = 1.0f; // share of the wind drift it takes (0: rooted wreck column)
	uint32_t key = 0; // kept source (burning structure / wreck); 0 = free-drifting
	bool seen = false; // kept: refreshed this step
	bool alive = false;
	SmokeKind kind = SmokeKind::Bank;
	// Density now (fade in, then out over the last SMOKE_FADE_FRAC of its life).
	float now_density() const;
};

class SmokeField {
public:
	// Map size in metres; allocates the grid once.
	void reset(float map_w_m, float map_h_m);
	void clear();
	// A free cloud. When the pool is full the weakest free cloud (density x life left) is replaced.
	// Returns the slot or -1 (zero radius / density / life, or every slot held by a kept source).
	int spawn(float x, float y, float r, float density, float life, SmokeKind kind, float drift = 1.0f);
	// A cloud held by a source (key != 0): moved/resized each step while the source lives, then
	// it fades over SMOKE_KEPT_FADE_S once keep() is no longer called for it.
	int keep(uint32_t key, float x, float y, float r, float density, SmokeKind kind);
	// Age, drift (wind velocity in m/s), fade, expire; rebuilds the grid.
	void update(float dt, float wind_vx, float wind_vy);

	bool any() const { return alive_ > 0; }
	int count() const { return alive_; }
	const SmokeCloud *clouds() const { return clouds_; } // SMOKE_MAX slots, check alive
	// Summed optical depth along the segment a -> b (0 when no cloud is near).
	float depth(float ax, float ay, float bx, float by) const;
	// Depth seen from above at a point (fog of war, drones).
	float point_depth(float x, float y) const;
	// Any cloud overlapping the disc (cheap grid test, may say yes for a near miss).
	bool near(float x, float y, float r) const;
	bool blocks(float ax, float ay, float bx, float by) const { return any() && depth(ax, ay, bx, by) >= SMOKE_BLOCK; }
	// Hit chance multiplier for a depth (1 below SMOKE_THIN, 1 - SMOKE_HIT_PENALTY * depth above).
	static float hit_mult(float depth);
	// Stats for the perf counters (queries since the last reset_stats()).
	uint64_t queries() const { return queries_; }
	void reset_stats() { queries_ = 0; }

private:
	uint64_t mask_box(float x0, float y0, float x1, float y1) const;
	void rebuild_grid();
	SmokeCloud clouds_[SMOKE_MAX];
	int alive_ = 0;
	int gw_ = 0, gh_ = 0;
	std::vector<uint64_t> grid_;
	mutable uint64_t queries_ = 0;
};

} // namespace dp
