#include "doctest.h"

#include <cmath>

#include "turret.h"

using namespace dp;

TEST_CASE("turret ignores zombies outside its arc") {
	Horde h;
	MgTurret t;
	t.reset(100.0f, 100.0f, rotation_to_yaw(0)); // facing north (-y)
	h.spawn(100.0f, 120.0f, 1.0f, 1); // 20 m south: behind
	h.spawn(100.0f, 160.0f, 1.0f, 2); // out of range anyway
	int ammo = 100;
	Rng rng(1);
	std::vector<ShotEvent> shots;
	for (int i = 0; i < 60; ++i) {
		t.update(1.0f / 30.0f, h, false, ammo, rng, &shots, 0);
	}
	CHECK(ammo == 100);
	CHECK(shots.empty());
	CHECK(t.target == -1);
}

TEST_CASE("turret rotates first and only fires when aligned, tracers along the barrel") {
	Horde h;
	MgTurret t;
	t.reset(100.0f, 100.0f, rotation_to_yaw(0));
	// Zombie 20 m away, 50 degrees to the east of north: inside the 60 degree half arc.
	const float a = 50.0f * DEG;
	h.spawn(100.0f + std::sin(a) * 20.0f, 100.0f - std::cos(a) * 20.0f, 1.0f, 1);
	int ammo = 1000;
	Rng rng(7);
	std::vector<ShotEvent> shots;
	// After 0.3 s at 90 deg/s the barrel has turned 27 deg: not aligned yet, no shots.
	for (int i = 0; i < 9; ++i) {
		t.update(1.0f / 30.0f, h, false, ammo, rng, &shots, 0);
	}
	CHECK(ammo == 1000);
	CHECK(shots.empty());
	// Keep going until aligned; then it fires.
	for (int i = 0; i < 60; ++i) {
		t.update(1.0f / 30.0f, h, false, ammo, rng, &shots, 0);
	}
	CHECK(ammo < 1000);
	REQUIRE_FALSE(shots.empty());
	const float want = yaw_of(h.x[0] - 100.0f, h.y[0] - 100.0f);
	for (const ShotEvent &s : shots) {
		CHECK(std::fabs(wrap_angle(s.yaw - want)) <= MG_ALIGN_TOL + 1e-4f);
		// Muzzle sits on the barrel line.
		const Vec2 d = yaw_dir(s.yaw);
		CHECK(std::fabs((s.ox - 100.0f) - d.x * MG_MUZZLE_OFFSET) < 1e-3f);
		CHECK(std::fabs((s.oy - 100.0f) - d.y * MG_MUZZLE_OFFSET) < 1e-3f);
	}
}

TEST_CASE("turret kills and stops when out of ammo") {
	Horde h;
	MgTurret t;
	t.reset(0.0f, 50.0f, rotation_to_yaw(2)); // facing east (+x)
	h.spawn(20.0f, 50.0f, 1.0f, 1);
	int ammo = 1000;
	Rng rng(3);
	int kills = 0;
	for (int i = 0; i < 300 && kills == 0; ++i) {
		kills += t.update(1.0f / 30.0f, h, true, ammo, rng, nullptr, 0).kills;
	}
	CHECK(kills == 1);
	CHECK(h.alive_count == 0);

	h.spawn(20.0f, 50.0f, 1.0f, 2);
	ammo = 0;
	for (int i = 0; i < 60; ++i) {
		t.update(1.0f / 30.0f, h, true, ammo, rng, nullptr, 0);
	}
	CHECK(h.alive_count == 1);
	CHECK(ammo == 0);
}
