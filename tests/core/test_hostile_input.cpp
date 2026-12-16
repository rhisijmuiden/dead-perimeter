// Hostile API input: every argument DPWorld forwards from script (cells, rotations, kind strings,
// time steps) must be safe for any value. Run under -fsanitize=address,undefined to catch UB.
#include "doctest.h"

#include <climits>
#include <limits>

#include "game.h"

using namespace dp;

namespace {
const int EXTREMES[] = { INT_MIN, INT_MIN + 1, -1000000, -1, 0, 1, MAP_W - 1, MAP_W, 1000000, INT_MAX - 1, INT_MAX };
} // namespace

TEST_CASE("hostile input: off-map cells and extreme wall lines are rejected without UB") {
	Game g;
	g.new_game(7);
	const CellPos cp = g.command_post_cell();
	const int before = g.materials;
	for (int ax : EXTREMES) {
		for (int ay : EXTREMES) {
			const CellPos a{ ax, ay };
			const bool on_map = g.in_bounds(a);
			if (!on_map) {
				CHECK(g.structure_at(a) == nullptr);
				CHECK_FALSE(g.cell_buildable(a));
				CHECK_FALSE(g.demolish(a));
				CHECK_FALSE(g.toggle_gate(a));
				CHECK_FALSE(g.rotate_structure(a, INT_MIN));
				CHECK_FALSE(g.place("wall", a, INT_MAX));
				CHECK(g.can_place("mg_nest", a, INT_MIN).reason == "ERR_OFF_MAP");
			}
			for (int bx : EXTREMES) {
				for (int by : EXTREMES) {
					const WallPreview p = g.preview_wall_line(a, { bx, by });
					CHECK(p.cells.size() <= static_cast<size_t>(MAP_W + MAP_H));
				}
			}
			// From inside the base towards the extremes: always runs off the map -> invalid.
			if (!on_map) {
				CHECK(g.build_wall_line(cp, a) == 0);
			}
		}
	}
	CHECK(g.materials == before);
}

TEST_CASE("hostile input: any rotation is taken modulo 8 and never hangs") {
	Game g;
	g.new_game(7);
	const CellPos cp = g.command_post_cell();
	g.materials = 100000;
	// Lone gate needs a wall first; place it away from other walls so the rotation fallback is used.
	const CellPos c{ cp.x + 8, cp.y + 8 };
	REQUIRE(g.place("wall", c, 0));
	REQUIRE(g.place("gate", c, INT_MIN));
	const CellPos m{ cp.x - 8, cp.y + 8 };
	REQUIRE(g.place("mg_nest", m, INT_MAX));
	CHECK(g.structure_at(m)->rotation == ((INT_MAX % 8) + 8) % 8);
	for (int r : { INT_MIN, -9, -1, 8, 15, INT_MAX }) {
		CHECK(g.rotate_structure(m, r));
		CHECK(g.structure_at(m)->rotation == normalize_rotation(r));
		CHECK(g.structure_at(m)->rotation >= 0);
		CHECK(g.structure_at(m)->rotation < 8);
	}
	CHECK(g.can_place("", m, 0).reason == "ERR_UNKNOWN_KIND");
	CHECK(g.can_place(std::string("wall\0x", 6), m, 0).reason == "ERR_UNKNOWN_KIND");
}

TEST_CASE("hostile input: angles and clamps survive huge and non-finite values") {
	const float inf = std::numeric_limits<float>::infinity();
	const float nan = std::numeric_limits<float>::quiet_NaN();
	for (float a : { 1e9f, -1e9f, 3e38f, -3e38f, 100.0f * PI + 0.5f }) {
		const float w = wrap_angle(a);
		CHECK(w > -PI - 1e-4f);
		CHECK(w <= PI + 1e-4f);
	}
	CHECK(wrap_angle(inf) == 0.0f);
	CHECK(wrap_angle(-inf) == 0.0f);
	CHECK(wrap_angle(nan) == 0.0f);
	CHECK(wrap_angle(1.0f) == 1.0f); // ordinary values untouched
	CHECK(clampf(nan, 0.0f, 1.0f) == 0.0f);
	CHECK(clampf(2.0f, 0.0f, 1.0f) == 1.0f);
	CHECK(clampf(-2.0f, 0.0f, 1.0f) == 0.0f);
	CHECK(clampf(0.5f, 0.0f, 1.0f) == 0.5f);
}

TEST_CASE("hostile input: step() ignores bad dt and bounds a huge one") {
	Game g;
	g.new_game(7);
	const float m0 = g.clock.minutes;
	g.step(std::numeric_limits<float>::quiet_NaN());
	g.step(-1.0f);
	g.step(0.0f);
	CHECK(g.clock.minutes == m0);
	CHECK(g.clock.day == 1);
	// At most one day/night cycle per call, and it returns (an undefended base may fall that night).
	g.step(std::numeric_limits<float>::infinity());
	CHECK((g.clock.day == 2 || g.game_over));
	g.step(1e30f);
	CHECK(g.clock.day <= 3);
}

TEST_CASE("hostile input: economy kinds at extreme cells and rotations, footprints at the map edge") {
	Game g;
	g.new_game(7);
	g.materials = 1000000;
	g.complete_research_now("self_sufficiency"); // 3c: field and farmhouse are locked at start
	const char *kinds[] = { "field", "farmhouse", "hand_pump", "water_pump", "warehouse", "water_tower", "tent", "windmill",
		"battery", "command_post" };
	const size_t structures_before = g.structures.size();
	for (const char *k : kinds) {
		for (int ax : EXTREMES) {
			for (int ay : EXTREMES) {
				const CellPos a{ ax, ay };
				for (int r : { INT_MIN, -1, 0, 3, 7, INT_MAX }) {
					const PlaceCheck pc = g.can_place(k, a, r);
					if (!g.in_bounds(a)) {
						CHECK_FALSE(pc.valid);
						CHECK_FALSE(g.place(k, a, r));
					} else if (ax >= MAP_W - 1 || ay >= MAP_W - 1) {
						// Anchor on the last row/column: any footprint wider than 1 cell runs off the map.
						int w = 1, h = 1;
						footprint(kind_from_name(k), r, w, h);
						if (w > 1 || h > 1) {
							CHECK(pc.reason == "ERR_FOOTPRINT_BLOCKED");
							CHECK_FALSE(g.place(k, a, r));
						}
					}
				}
			}
		}
	}
	// The command post is not a placeable kind.
	CHECK(g.can_place("command_post", { 10, 10 }, 0).reason == "ERR_UNKNOWN_KIND");
	// Nothing was placed off the map (in-bounds corner placements are allowed and fine).
	for (size_t i = structures_before; i < g.structures.size(); ++i) {
		const Structure &s = g.structures[i];
		if (s.alive()) {
			CHECK(g.in_bounds({ s.x, s.y }));
			CHECK(g.in_bounds({ s.x + s.w - 1, s.y + s.h - 1 }));
		}
	}
}

TEST_CASE("hostile input: job priority and power rules accept any value") {
	Game g;
	g.new_game(7);
	g.set_job_priority({});
	CHECK(g.job_priority() == std::vector<std::string>{ "defence", "water", "food", "research", "repair" });
	std::vector<std::string> junk(100000, "food");
	junk.push_back("water");
	junk.emplace_back(std::string("defence\0x", 9));
	junk.emplace_back(10000, 'x');
	g.set_job_priority(junk);
	// Only the first entries are read; "food" once, then the defaults fill in.
	CHECK(g.job_priority() == std::vector<std::string>{ "food", "defence", "water", "research", "repair" });
	g.set_job_priority({ "", "DEFENCE", "repair", "repair" });
	CHECK(g.job_priority() == std::vector<std::string>{ "research", "repair", "defence", "water", "food" });

	const float inf = std::numeric_limits<float>::infinity();
	const float nan = std::numeric_limits<float>::quiet_NaN();
	for (float t : { nan, inf, -inf, -5.0f, 5.0f, 0.5f }) {
		g.set_gen_threshold(t);
		CHECK(g.gen_threshold() >= 0.0f);
		CHECK(g.gen_threshold() <= 1.0f);
	}
	g.set_gen_threshold(0.3f);
	CHECK(g.gen_threshold() == doctest::Approx(0.3f));
	g.step(1.0f);
	CHECK(g.wind() >= 0.0f);
	CHECK(g.wind() <= 1.0f);
}
