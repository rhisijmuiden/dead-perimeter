#include "doctest.h"

#include "noise.h"
#include "power.h"

using namespace dp;

TEST_CASE("power reaches a consumer through a pole chain only") {
	std::vector<PowerNode> n(5);
	n[0] = { 0.0f, 0.0f, PowerRole::Generator };
	n[1] = { 10.0f, 0.0f, PowerRole::Pole };
	n[2] = { 20.0f, 0.0f, PowerRole::Pole };
	n[3] = { 30.0f, 0.0f, PowerRole::Consumer }; // 10 m from last pole
	n[4] = { 60.0f, 0.0f, PowerRole::Consumer }; // too far
	compute_power(n);
	CHECK(n[1].connected);
	CHECK(n[2].connected);
	CHECK(n[3].connected);
	CHECK_FALSE(n[4].connected);

	// Remove the middle pole: chain broken.
	n[2].x = 200.0f;
	compute_power(n);
	CHECK(n[1].connected);
	CHECK_FALSE(n[3].connected);

	// Generator without fuel powers nothing.
	n[2].x = 20.0f;
	n[0].source_active = false;
	compute_power(n);
	CHECK_FALSE(n[3].connected);
}

TEST_CASE("horde size formula") {
	CHECK(horde_size(0.0f, 1) == 10);
	CHECK(horde_size(30.0f, 1) == 46);
	CHECK(horde_size(30.0f, 3) == 78); // 46 * 1.7 = 78.2
	CHECK(horde_size(-50.0f, 1) == 8); // minimum
	CHECK(horde_size(100.0f, 3) == 221); // 130 * 1.7
}

TEST_CASE("noise rises fast and decays 5 per in-game hour") {
	NoiseLevel n;
	for (int i = 0; i < 60; ++i) {
		n.update(30.0f, 0.1f, 0.0f);
	}
	CHECK(n.level > 29.0f);
	n.update(0.0f, 1.0f, 2.0f); // two in-game hours of silence
	CHECK(n.level < 21.0f);
	CHECK(n.level > 18.0f);
}
