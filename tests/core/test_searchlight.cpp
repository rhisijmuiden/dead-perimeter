// Power-grid pass: stand-alone searchlights (ground light tower or wall cell): power at night, modes,
// pool of light seen, attracts, soldier hit bonus lookup.
#include "doctest.h"

#include <cstdlib>

#include "game.h"

using namespace dp;

namespace {

CellPos free_cell(const Game &g, int min_dist) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= 1 && ok; ++oy) {
					for (int ox = -1; ox <= 1 && ok; ++ox) {
						ok = g.cell_buildable({ c.x + ox, c.y + oy });
					}
				}
				if (ok) {
					return c;
				}
			}
		}
	}
	return CellPos{ -1, -1 };
}

void run(Game &g, float seconds) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
	}
}

} // namespace

TEST_CASE("searchlight: lit at night with power, dark by day / in hold, pool ahead of it") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos c = free_cell(g, 6);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("generator", c, 0));
	const CellPos l{ c.x + 2, c.y };
	REQUIRE(g.cell_buildable(l));
	REQUIRE(g.place("searchlight", l, 2)); // facing east (rotation 2 = 90 degrees clockwise)
	const Structure *s = g.structure_at(l);
	REQUIRE(s);
	CHECK_FALSE(s->on_wall);
	run(g, 1.0f);
	CHECK_FALSE(s->running); // day
	CHECK(g.light_pools().empty());
	g.skip_to_night();
	run(g, 2.0f);
	REQUIRE(g.clock.is_night());
	CHECK(s->powered);
	CHECK(s->running);
	REQUIRE(g.light_pools().size() == 1);
	const Vec2 p = g.light_pools()[0];
	const Vec2 lc = s->center();
	const float dx = p.x - lc.x, dy = p.y - lc.y;
	CHECK(std::sqrt(dx * dx + dy * dy) == doctest::Approx(SEARCHLIGHT_REACH).epsilon(0.01));
	CHECK(dx > 0.0f); // east, give or take the sweep
	CHECK(g.in_searchlight(p.x, p.y));
	CHECK_FALSE(g.in_searchlight(lc.x - 40.0f, lc.y));
	CHECK(g.point_seen(p.x, p.y));
	// Hold: dark and no draw.
	REQUIRE(g.set_turret_mode(l, "hold"));
	run(g, 1.0f);
	CHECK_FALSE(s->running);
	CHECK(g.light_pools().empty());
	// Horde alert with nobody near: dark.
	REQUIRE(g.set_turret_mode(l, "horde_alert"));
	run(g, 1.0f);
	CHECK_FALSE(s->running);
	REQUIRE(g.set_turret_mode(l, "auto"));
	// Rotating it turns the pool.
	REQUIRE(g.rotate_structure(l, 6)); // west
	run(g, 1.0f);
	REQUIRE(g.light_pools().size() == 1);
	CHECK(g.light_pools()[0].x < lc.x);
}

TEST_CASE("searchlight: mounts on a wall cell and keeps the wall") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos c = free_cell(g, 6);
	REQUIRE(g.place("wall", c, 0));
	REQUIRE(g.can_place("searchlight", c, 0).valid);
	REQUIRE(g.place("searchlight", c, 0));
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	CHECK(s->kind == Kind::Searchlight);
	CHECK(s->on_wall);
	CHECK(is_wall_mount(*s));
	CHECK(g.is_blocked(g.cell_index(c)));
	REQUIRE(g.demolish(c));
	const Structure *w = g.structure_at(c);
	REQUIRE(w);
	CHECK(w->kind == Kind::Wall); // the wall comes back
	// Not a searchlight: no rotate / mode on a wall.
	CHECK_FALSE(g.set_turret_mode(c, "hold"));
}
