// Balance pass 7: power (docs/ARCHITECTURE.md "Balance pass 7: power"). A 30 kW generator, defences
// fed before the economy on a short grid, and the "power short" alert once per day / night.
#include "doctest.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run_safe(Game &g, float seconds) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	REQUIRE_FALSE(g.game_over);
	return evs;
}

std::vector<GameEvent> of_type(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	std::vector<GameEvent> out;
	for (const GameEvent &e : evs) {
		if (e.type == t) {
			out.push_back(e);
		}
	}
	return out;
}

// A free w x h cell rect near the command post (one cell of margin), searched outwards.
CellPos free_spot(const Game &g, int w, int h, int min_dist) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= h && ok; ++oy) {
					for (int ox = -1; ox <= w && ok; ++ox) {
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

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	return *s;
}

// One generator (no battery, no windmill) with an optional water pump placed before `mgs` MG towers
// (plain, not automatic: 2 kW each at night for the searchlight). Everything within reach of the
// generator, so it is one grid.
struct Rig {
	CellPos gen{ -1, -1 }, pump{ -1, -1 };
	std::vector<CellPos> mgs;
};

Rig rig(Game &g, int mgs, bool pump) {
	Rig r;
	g.materials = 100000;
	const CellPos c = free_spot(g, 11, 11, 6);
	REQUIRE(c.x >= 0);
	const CellPos mid{ c.x + 5, c.y + 5 };
	r.gen = mid;
	REQUIRE(g.place("generator", r.gen, 0));
	if (pump) {
		g.complete_research_now("groundwater_pumps");
		g.events.clear();
		for (int dy = -1; dy <= 1 && r.pump.x < 0; ++dy) {
			for (int dx = -3; dx <= 3 && r.pump.x < 0; ++dx) {
				const CellPos p{ mid.x + dx, mid.y + 3 + dy };
				if (g.place("water_pump", p, 0)) {
					r.pump = p;
				}
			}
		}
		REQUIRE(r.pump.x >= 0);
	}
	for (int dy = -5; dy <= 5 && static_cast<int>(r.mgs.size()) < mgs; ++dy) {
		for (int dx = -5; dx <= 5 && static_cast<int>(r.mgs.size()) < mgs; ++dx) {
			const CellPos p{ mid.x + dx, mid.y + dy };
			if ((dx * dx + dy * dy) > 25 || ((dx & 1) || (dy & 1))) {
				continue; // every other cell, within the generator's reach
			}
			if (g.can_place("mg_nest", p, 0).valid && g.place("mg_nest", p, 0)) {
				r.mgs.push_back(p);
			}
		}
	}
	REQUIRE(static_cast<int>(r.mgs.size()) == mgs);
	return r;
}

int lit(const Game &g, const Rig &r) {
	int n = 0;
	for (const CellPos &c : r.mgs) {
		n += at(g, c).powered ? 1 : 0;
	}
	return n;
}

} // namespace

TEST_CASE("power balance: one generator gives 30 kW and carries fifteen MG tower lights") {
	CHECK(GENERATOR_KW == doctest::Approx(30.0f));
	CHECK(GENERATOR_L_PER_HOUR == doctest::Approx(4.0f));
	Game g;
	g.new_game(42);
	const Rig r = rig(g, 15, false);
	g.skip_to_night();
	const std::vector<GameEvent> evs = run_safe(g, 30.0f);
	REQUIRE(g.clock.is_night());
	CHECK(g.power_produced() == doctest::Approx(GENERATOR_KW));
	CHECK(g.power_demand() == doctest::Approx(15.0f * SEARCHLIGHT_KW));
	CHECK(g.generator_kw() == doctest::Approx(15.0f * SEARCHLIGHT_KW).epsilon(0.01));
	CHECK(lit(g, r) == 15);
	CHECK(g.power_unfed() == 0);
	CHECK(of_type(evs, GameEvent::PowerShort).empty());
}

TEST_CASE("power balance: a short grid feeds the defences before the water pump") {
	Game g;
	g.new_game(42);
	// The pump goes in first, so the old build-order rule would light it and leave towers dark.
	const Rig r = rig(g, 15, true);
	const Structure &pump = at(g, r.pump);
	for (int i = 0; i < 20; ++i) {
		g.add_survivor(); // enough hands for the towers and the pump
	}
	run_safe(g, 20.0f); // by day: the crew takes the pump job
	REQUIRE(pump.jobs_filled > 0);
	CHECK(pump.powered); // by day the generator carries the pump alone
	g.skip_to_night();
	const std::vector<GameEvent> evs = run_safe(g, 30.0f);
	REQUIRE(g.clock.is_night());
	REQUIRE(pump.jobs_filled > 0);
	// 30 kW of tower lights + 3 kW pump on a 30 kW generator: every tower lit, the pump dark.
	CHECK(g.power_demand() == doctest::Approx(15.0f * SEARCHLIGHT_KW + WATER_PUMP_KW));
	CHECK(lit(g, r) == 15);
	CHECK_FALSE(pump.powered);
	CHECK(g.power_unfed() == 1);
	const std::vector<GameEvent> shorts = of_type(evs, GameEvent::PowerShort);
	REQUIRE(shorts.size() == 1);
	CHECK(shorts[0].a == 1);
	CHECK(shorts[0].b == 0); // no defence dark
	CHECK(shorts[0].kind == Kind::WaterPump);
}

TEST_CASE("power balance: the power-short alert fires once per night and re-arms for the next") {
	Game g;
	g.new_game(42);
	const Rig r = rig(g, 16, false); // 32 kW of lights on a 30 kW generator
	g.skip_to_night();
	// Not on the first steps: the shortage has to last POWER_SHORT_DELAY_H game hours.
	std::vector<GameEvent> evs = run_safe(g, 1.0f);
	CHECK(g.power_unfed() == 1);
	CHECK(of_type(evs, GameEvent::PowerShort).empty());
	evs = run_safe(g, 9.0f);
	std::vector<GameEvent> shorts = of_type(evs, GameEvent::PowerShort);
	REQUIRE(shorts.size() == 1);
	CHECK(shorts[0].a == 1);
	CHECK(shorts[0].b == 1);
	CHECK(shorts[0].kind == Kind::MgNest);
	CHECK(lit(g, r) == 15);
	// The rest of the night stays short but quiet.
	int guard = 0;
	evs.clear();
	while (g.clock.is_night() && guard++ < 400) {
		const std::vector<GameEvent> more = run_safe(g, 1.0f);
		evs.insert(evs.end(), more.begin(), more.end());
	}
	REQUIRE_FALSE(g.clock.is_night());
	CHECK(of_type(evs, GameEvent::PowerShort).empty());
	// By day the towers draw nothing: everything is fed, no alert.
	evs = run_safe(g, 60.0f);
	CHECK(g.power_unfed() == 0);
	CHECK(of_type(evs, GameEvent::PowerShort).empty());
	// The next night is short again: one new alert.
	guard = 0;
	evs.clear();
	while (!g.clock.is_night() && guard++ < 600) {
		const std::vector<GameEvent> more = run_safe(g, 1.0f);
		evs.insert(evs.end(), more.begin(), more.end());
	}
	REQUIRE(g.clock.is_night());
	const std::vector<GameEvent> more = run_safe(g, 20.0f);
	evs.insert(evs.end(), more.begin(), more.end());
	shorts = of_type(evs, GameEvent::PowerShort);
	REQUIRE(shorts.size() == 1);
	CHECK(shorts[0].kind == Kind::MgNest);
	// A second generator ends the shortage: no alert on the night after.
	const bool second = g.place("generator", { r.gen.x + 1, r.gen.y }, 0) || g.place("generator", { r.gen.x - 1, r.gen.y }, 0) ||
			g.place("generator", { r.gen.x, r.gen.y + 1 }, 0) || g.place("generator", { r.gen.x, r.gen.y - 1 }, 0);
	REQUIRE(second);
	run_safe(g, 5.0f);
	CHECK(g.power_unfed() == 0);
	CHECK(lit(g, r) == 16);
}

TEST_CASE("power balance: no power-short alert once the fuel is gone (out of fuel says it)") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false);
	rig(g, 4, false);
	g.fuel = 0.0f;
	g.skip_to_night();
	const std::vector<GameEvent> evs = run_safe(g, 30.0f);
	CHECK(g.power_unfed() == 4);
	CHECK(of_type(evs, GameEvent::PowerShort).empty());
}
