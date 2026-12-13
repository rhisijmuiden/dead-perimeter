// Dead Perimeter core: shared constants and small helpers. No Godot headers here.
#pragma once

#include <cmath>
#include <cstdint>

namespace dp {

constexpr float CELL = 2.0f; // metres per grid cell
constexpr int MAP_W = 256;
constexpr int MAP_H = 256;
constexpr float PI = 3.14159265358979323846f;
constexpr float DEG = PI / 180.0f;

enum class Terrain : uint8_t { Grass, Forest, Water, Road, House, Sand };

enum class Kind : uint8_t { None, Wall, Gate, MgNest, Generator, Pole, CommandPost };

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

// Wraps an angle to (-PI, PI].
inline float wrap_angle(float a) {
	while (a > PI) {
		a -= 2.0f * PI;
	}
	while (a <= -PI) {
		a += 2.0f * PI;
	}
	return a;
}

// Rotation index 0..7 (45 deg steps, 0 = north = -Z, clockwise seen from above) to yaw.
inline float rotation_to_yaw(int rotation) { return wrap_angle(-static_cast<float>(rotation) * PI / 4.0f); }

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace dp
