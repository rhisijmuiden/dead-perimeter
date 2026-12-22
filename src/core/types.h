// Dead Perimeter core: shared constants and small helpers. No Godot headers here.
#pragma once

#include <cmath>
#include <cstdint>

namespace dp {

constexpr float CELL = 2.0f; // metres per grid cell
constexpr int MAP_W = 384; // balance pass 3: was 256 (768 m a side)
constexpr int MAP_H = 384;
constexpr float PI = 3.14159265358979323846f;
constexpr float DEG = PI / 180.0f;

enum class Terrain : uint8_t { Grass, Forest, Water, Road, House, Sand };

enum class Kind : uint8_t {
	None,
	Wall,
	Gate,
	MgNest,
	Generator,
	Pole,
	CommandPost,
	// Step 3a economy (docs/ARCHITECTURE.md "Step 3a contract").
	Field,
	Farmhouse,
	HandPump,
	WaterPump,
	Warehouse,
	WaterTower,
	Tent,
	Windmill,
	Battery,
	// Step 3b research (docs/ARCHITECTURE.md "Step 3b contract").
	ResearchTent,
	// Step 3c HQ and logistics (docs/ARCHITECTURE.md "Step 3c contract").
	Barracks,
	// Step 3d defence (docs/ARCHITECTURE.md "Step 3d contract").
	Ciws,
	// Step 3e detection (docs/ARCHITECTURE.md "Step 3e contract").
	MotionSensor,
	DroneStation,
	RadarTower,
	// Step 3f vehicles (docs/ARCHITECTURE.md "Step 3f contract").
	Garage,
	HeavyHangar,
	// Step 3f playtest: 3-cell vehicle gate in a straight wall line (wide vehicles: APC, tank).
	VehicleGate,
	// Balance pass 1: supply depot (materials income), max DEPOT_MAX.
	SupplyDepot,
	// Balance pass 2: radio mast (survivor arrivals), max RADIO_MAX.
	RadioMast,
	// Power-grid pass: stand-alone searchlight, on a wall cell or on its own light tower.
	Searchlight,
	// Reinder 2026-12-20: stairs against the inside of a walkway wall, the only way up for soldiers.
	Stairs,
	// Artillery (docs/ARCHITECTURE.md "Artillery"): short-range mortar pit, long-range howitzer.
	MortarPit,
	Howitzer,
	// Air wing: helipad (holds one attack helicopter).
	Helipad,
	// Air wing: airstrip (holds the Spectre gunship; walked and driven over like a road).
	Airstrip,
	Count
};

// Gates of either width: own units pass, the dead are stopped while shut, solid for line of sight.
inline bool is_gate(Kind k) { return k == Kind::Gate || k == Kind::VehicleGate; }

// Job categories (survivors fill job slots by category priority).
enum class JobCat : uint8_t { None, Food, Water, Defence, Repair, Research };
constexpr int JOB_CATS = 5; // Food, Water, Defence, Repair, Research

struct Vec2 {
	float x = 0.0f;
	float y = 0.0f;
};

struct CellPos {
	int x = 0;
	int y = 0;
	bool operator==(const CellPos &o) const { return x == o.x && y == o.y; }
};

// Cell centre in metres (core space: x = world X, y = world Z).
inline Vec2 cell_center(int cx, int cy) {
	return Vec2{ (static_cast<float>(cx) + 0.5f) * CELL, (static_cast<float>(cy) + 0.5f) * CELL };
}

// Yaw uses the Godot convention (Node3D.rotation.y, forward = -Z):
// direction(yaw) = (-sin(yaw), -cos(yaw)) in (x, y=worldZ).
inline float yaw_of(float dx, float dy) { return std::atan2(-dx, -dy); }
inline Vec2 yaw_dir(float yaw) { return Vec2{ -std::sin(yaw), -std::cos(yaw) }; }

// Wraps an angle to (-PI, PI]. Far-out or non-finite input is folded first, so the loop below
// always ends (subtracting 2*PI from a huge float changes nothing and would spin forever).
inline float wrap_angle(float a) {
	if (!(std::fabs(a) <= 64.0f * PI)) {
		if (!std::isfinite(a)) {
			return 0.0f;
		}
		a = std::fmod(a, 2.0f * PI);
	}
	while (a > PI) {
		a -= 2.0f * PI;
	}
	while (a <= -PI) {
		a += 2.0f * PI;
	}
	return a;
}

// Rotation index 0..7 (45 deg steps, 0 = north = -Z, clockwise seen from above) to yaw.
// Any int is accepted and taken modulo 8.
inline int normalize_rotation(int rotation) { return ((rotation % 8) + 8) % 8; }
inline float rotation_to_yaw(int rotation) {
	return wrap_angle(-static_cast<float>(normalize_rotation(rotation)) * PI / 4.0f);
}

// NaN maps to `lo`, so a clamped value is always safe to turn into an index.
inline float clampf(float v, float lo, float hi) { return v >= lo ? (v > hi ? hi : v) : lo; }

} // namespace dp
