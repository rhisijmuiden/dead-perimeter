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

TEST_CASE("turret target pick via the spatial hash matches a brute-force scan") {
	Horde h;
	Rng rng(99);
	// Dense crowd around the nest, plus stacked duplicates (equal distances -> lowest index wins).
	for (int i = 0; i < 3000; ++i) {
		h.spawn(rng.range(40.0f, 160.0f), rng.range(40.0f, 160.0f), 1.0f, static_cast<uint32_t>(i));
	}
	for (int i = 0; i < 20; ++i) {
		h.spawn(h.x[static_cast<size_t>(i)], h.y[static_cast<size_t>(i)], 1.0f, 5000u + static_cast<uint32_t>(i));
	}
	auto brute = [&](const MgTurret &t) {
		int best = -1;
		float best_d2 = MG_RANGE * MG_RANGE;
		for (size_t i = 0; i < h.capacity(); ++i) {
			if (!h.alive[i]) {
				continue;
			}
			const float dx = h.x[i] - t.x, dy = h.y[i] - t.y, d2 = dx * dx + dy * dy;
			if (d2 < best_d2 && t.in_arc(h.x[i], h.y[i])) {
				best_d2 = d2;
				best = static_cast<int>(i);
			}
		}
		return best;
	};
	CHECK_FALSE(h.hash_valid()); // spawned after the last build: linear path
	h.build_hash(128, 128, 2.0f);
	h.separate(0.8f); // moves zombies after hashing; queries must still see them
	REQUIRE(h.hash_valid());
	CHECK(h.hash_slack() > 0.0f);
	for (int k = 0; k < 200; ++k) {
		h.kill(static_cast<int>(rng.range(0.0f, 3019.0f)));
	}
	int checked = 0, mismatches = 0;
	for (int k = 0; k < 64; ++k) {
		MgTurret t;
		t.reset(rng.range(50.0f, 150.0f), rng.range(50.0f, 150.0f), rotation_to_yaw(k % 8));
		const int want = brute(t);
		mismatches += t.pick_target(h) != want ? 1 : 0;
		checked += want >= 0 ? 1 : 0;
	}
	CHECK(mismatches == 0);
	CHECK(checked > 50);
	// A spawn invalidates the hash until the next build.
	h.spawn(100.0f, 100.0f, 1.0f, 1u);
	CHECK_FALSE(h.hash_valid());
}
