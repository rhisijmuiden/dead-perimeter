// Step 3a base economy (docs/ARCHITECTURE.md "Step 3a contract: base economy"): footprints,
// survivors and jobs, food and water, storage caps, wind, batteries and the switchboard, morale.
#include "doctest.h"

#include <set>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run(Game &g, float seconds) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

// Like run(), but the dead vanish every step: for long economy runs over several nights.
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

int count(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

// Game hours -> real seconds by day (840 game minutes in 480 s).
float day_hours(float h) { return h * 60.0f * 480.0f / 840.0f; }

// A free cell rect near the command post (all buildable), searched outwards.
CellPos free_spot(const Game &g, int w, int h, int min_dist = 4) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= h && ok; ++oy) { // one cell of margin around it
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

CellPos put(Game &g, const char *kind, int rotation = 0) {
	int w = 1, h = 1;
	footprint(kind_from_name(kind), rotation, w, h);
	const CellPos c = free_spot(g, w, h);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place(kind, c, rotation));
	return c;
}

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s);
	return *s;
}

} // namespace

TEST_CASE("economy: footprints rotate, every cell maps to the structure, demolish from any cell") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	int w, h;
	footprint(Kind::Warehouse, 0, w, h);
	CHECK((w == 3 && h == 2));
	footprint(Kind::Warehouse, 2, w, h); // 90 degrees
	CHECK((w == 2 && h == 3));
	footprint(Kind::Warehouse, 5, w, h); // 225 -> 180 degrees
	CHECK((w == 3 && h == 2));
	footprint(Kind::Field, 3, w, h);
	CHECK((w == 3 && h == 3));

	const CellPos c = free_spot(g, 2, 3);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("warehouse", c, 2));
	const Structure &s = at(g, c);
	CHECK(s.w == 2);
	CHECK(s.h == 3);
	for (int oy = 0; oy < 3; ++oy) {
		for (int ox = 0; ox < 2; ++ox) {
			CHECK(g.structure_at({ c.x + ox, c.y + oy }) == &s);
			CHECK(g.is_blocked(g.cell_index({ c.x + ox, c.y + oy })));
		}
	}
	CHECK(g.structure_at({ c.x + 2, c.y }) == nullptr);
	// Overlapping footprint is refused with the footprint key; a 1x1 kind keeps the old key.
	CHECK(g.can_place("tent", { c.x + 1, c.y + 2 }, 0).reason == "ERR_FOOTPRINT_BLOCKED");
	CHECK(g.can_place("hand_pump", { c.x + 1, c.y + 2 }, 0).reason == "ERR_OCCUPIED");
	// Off the map edge.
	CHECK(g.can_place("field", { MAP_W - 2, 10 }, 0).reason == "ERR_FOOTPRINT_BLOCKED");
	const int m = g.materials;
	REQUIRE(g.demolish({ c.x + 1, c.y + 2 })); // a non-origin cell
	CHECK(g.materials == std::min(m + kind_info(Kind::Warehouse).cost / 2, g.materials_cap()));
	for (int oy = 0; oy < 3; ++oy) {
		for (int ox = 0; ox < 2; ++ox) {
			CHECK(g.structure_at({ c.x + ox, c.y + oy }) == nullptr);
		}
	}
}

TEST_CASE("economy: six named survivors fill jobs by category priority") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	REQUIRE(g.survivors.size() == START_SURVIVORS);
	std::set<int> ids;
	for (const Survivor &sv : g.survivors) {
		CHECK_FALSE(sv.name.empty());
		ids.insert(sv.id);
	}
	CHECK(ids.size() == START_SURVIVORS);
	// No buildings: 4 on the repair crew, 2 idle.
	CHECK(g.idle() == 2);
	CHECK(g.housing() == COMMAND_POST_HOUSING);

	const CellPos f = put(g, "field");
	const CellPos fh = put(g, "farmhouse");
	const CellPos hp = put(g, "hand_pump");
	const CellPos mg = put(g, "mg_nest");
	// defence (1) > water (1) > food (1 + 2) > repair (1 of 4)
	CHECK(at(g, mg).jobs_filled == 1);
	CHECK(at(g, hp).jobs_filled == 1);
	CHECK(at(g, f).jobs_filled == 1);
	CHECK(at(g, fh).jobs_filled == 2);
	CHECK(g.idle() == 0);

	// Food first, defence last: food takes 3, water 1, repair 2, the MG tower is unmanned.
	g.set_job_priority({ "food", "bogus", "water", "repair", "repair", "defence" });
	CHECK(g.job_priority() == std::vector<std::string>{ "food", "water", "repair", "defence" });
	CHECK(at(g, mg).jobs_filled == 0);
	CHECK(at(g, f).jobs_filled == 1);
	CHECK(at(g, fh).jobs_filled == 2);
	// Missing categories are appended in the default order.
	g.set_job_priority({ "repair" });
	CHECK(g.job_priority() == std::vector<std::string>{ "repair", "defence", "water", "food" });
}

TEST_CASE("economy: survivors eat and drink, hand pump and field produce by day, caps hold") {
	Game g;
	g.new_game(42);
	const float f0 = g.food, w0 = g.water;
	run(g, day_hours(4.0f));
	CHECK(g.food == doctest::Approx(f0 - 6.0f * 4.0f / 24.0f).epsilon(0.02));
	CHECK(g.water == doctest::Approx(w0 - 9.0f * 4.0f / 24.0f).epsilon(0.02));
	CHECK(g.food_rate() == doctest::Approx(-0.25f));

	g.materials = 5000;
	put(g, "hand_pump");
	put(g, "field");
	g.set_auto_repair(false); // keep the crew out of the way: 6 survivors, 2 jobs
	const float w1 = g.water, food1 = g.food;
	run(g, day_hours(2.0f));
	// water: +2 pump - 0.375 drink - 0.5 irrigation per hour; food: +2 field - 0.25
	CHECK(g.water == doctest::Approx(w1 + 2.0f * (2.0f - 0.375f - 0.5f)).epsilon(0.03));
	CHECK(g.food == doctest::Approx(food1 + 2.0f * (2.0f - 0.25f)).epsilon(0.03));

	// Fields produce nothing without water in stock.
	g.water = 0.0f;
	run(g, 0.1f);
	for (const Structure &s : g.structures) {
		if (s.kind == Kind::Field) {
			CHECK(s.production == 0.0f);
		}
	}

	// Caps: production stops at the cap; a warehouse raises it; losing it clamps back.
	g.food = BASE_FOOD_CAP - 0.1f;
	g.water = 50.0f;
	run(g, day_hours(1.0f));
	CHECK(g.food <= BASE_FOOD_CAP + 1e-3f);
	const CellPos wh = put(g, "warehouse");
	CHECK(g.food_cap() == doctest::Approx(BASE_FOOD_CAP + WAREHOUSE_FOOD));
	CHECK(g.materials_cap() == BASE_MATERIALS_CAP + WAREHOUSE_MATERIALS);
	g.food = 250.0f;
	REQUIRE(g.demolish(wh));
	CHECK(g.food == doctest::Approx(BASE_FOOD_CAP));
}

TEST_CASE("economy: farmhouse boosts a nearby field by 25 %") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	g.set_auto_repair(false);
	const CellPos f = put(g, "field");
	run(g, 1.0f);
	const float base = at(g, f).production;
	CHECK(base == doctest::Approx(FIELD_FOOD_H));
	// Farmhouse right next to the field.
	REQUIRE(g.place("farmhouse", { f.x + 3, f.y }, 0));
	run(g, 1.0f);
	CHECK(at(g, f).production == doctest::Approx(FIELD_FOOD_H * 1.25f));
}

TEST_CASE("economy: windmill charges a battery, battery carries the night, generator only below threshold") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	// Windmill + battery + MG tower (2 kW searchlight at night) + generator, all within pole reach.
	CellPos base = free_spot(g, 6, 2, 6);
	REQUIRE(base.x >= 0);
	REQUIRE(g.place("windmill", base, 0));
	REQUIRE(g.place("battery", { base.x + 1, base.y }, 0));
	REQUIRE(g.place("mg_nest", { base.x + 2, base.y }, 0));
	REQUIRE(g.place("generator", { base.x + 3, base.y }, 0));
	(void)cp;
	const Structure &bat = at(g, { base.x + 1, base.y });
	const Structure &gen = at(g, { base.x + 3, base.y });
	CHECK(bat.grid >= 0);
	CHECK(bat.grid == gen.grid);
	run(g, day_hours(3.0f));
	CHECK(g.wind() >= 0.0f);
	CHECK(g.wind() <= 1.0f);
	if (g.wind() > 0.05f) {
		CHECK(g.battery_kwh() > 0.0f); // no day demand: everything charges
	}
	CHECK_FALSE(gen.running);
	CHECK(g.battery_capacity() == doctest::Approx(BATTERY_KWH));

	// Full battery at night: no generator while above the threshold.
	const_cast<Structure &>(bat).charge = BATTERY_KWH;
	g.skip_to_night();
	run(g, 2.0f);
	CHECK(g.clock.is_night());
	CHECK(g.power_demand() == doctest::Approx(SEARCHLIGHT_KW));
	CHECK(at(g, { base.x + 2, base.y }).powered);
	CHECK_FALSE(gen.running);
	CHECK(g.generators_running() == 0);

	// Empty battery, quiet nights: generator stays off even though the searchlight goes dark
	// (unless the wind alone carries it).
	const_cast<Structure &>(bat).charge = 0.0f;
	g.set_quiet_nights(true);
	run(g, 1.0f);
	CHECK_FALSE(gen.running);
	// Quiet nights off: the generator starts.
	g.set_quiet_nights(false);
	run(g, 1.0f);
	if (g.wind_kw() < SEARCHLIGHT_KW) {
		CHECK(gen.running);
		CHECK(g.generators_running() == 1);
	}
}

TEST_CASE("economy: unmanned MG tower does not fire; a gunner dies with the tower") {
	Game g;
	g.new_game(7);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	const CellPos mg_cell{ cp.x, cp.y - 8 };
	REQUIRE(g.place("mg_nest", mg_cell, 0));
	g.set_job_priority({ "repair", "water", "food", "defence" });
	// Only 4 repair slots: the 5th survivor still mans the tower. Fill water/food so nobody is left.
	g.materials = 5000;
	put(g, "hand_pump");
	put(g, "farmhouse");
	REQUIRE(at(g, mg_cell).jobs_filled == 0);
	const Vec2 c = cell_center(mg_cell.x, mg_cell.y - 8);
	g.horde.spawn(c.x, c.y, 0.0f, 1u); // 16 m north, standing still
	run(g, 5.0f);
	CHECK(g.zombies_killed == 0);
	CHECK(g.ammo == START_AMMO);

	g.set_job_priority({ "defence" });
	REQUIRE(at(g, mg_cell).jobs_filled == 1);
	run(g, 10.0f);
	CHECK(g.zombies_killed == 1);

	// Destroy the tower: its gunner dies. A wall-mounted MG in a closed ring, facing inward, so the
	// walker has to break through it.
	const size_t n = g.survivors.size();
	REQUIRE(g.demolish(mg_cell));
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b) == 7);
	REQUIRE(g.place("mg_nest", mg_cell, 4));
	g.build_wall_line(b, { b.x, cp.y + 4 });
	g.build_wall_line({ b.x, cp.y + 4 }, { a.x, cp.y + 4 });
	g.build_wall_line({ a.x, cp.y + 4 }, a);
	REQUIRE(at(g, mg_cell).jobs_filled == 1);
	g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index(mg_cell))])].hp = 1.0f;
	g.set_auto_repair(false);
	g.horde.clear();
	const Vec2 n1 = cell_center(mg_cell.x, mg_cell.y - 3);
	g.horde.spawn(n1.x, n1.y, 1.0f, 2u);
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 && g.structure_at(mg_cell); ++i) {
		auto e = run(g, 1.0f);
		evs.insert(evs.end(), e.begin(), e.end());
	}
	REQUIRE(g.structure_at(mg_cell) == nullptr);
	CHECK(count(evs, GameEvent::SurvivorDied) == 1);
	CHECK(g.survivors.size() == n - 1);
	bool grief = false;
	for (const MoraleReason &r : g.morale_reasons()) {
		grief = grief || std::string(r.key) == "MORALE_DEATHS";
	}
	CHECK(grief);
}

TEST_CASE("economy: shortage signals once, a full day at 0 makes someone leave") {
	Game g;
	g.new_game(42);
	g.water = 0.05f;
	auto evs = run(g, day_hours(1.0f));
	CHECK(count(evs, GameEvent::Shortage) == 1);
	CHECK(g.water == 0.0f);
	const float m = g.morale;
	evs = run(g, day_hours(2.0f));
	CHECK(count(evs, GameEvent::Shortage) == 0);
	CHECK(g.morale < m);
	// Keep the rest stocked and run a full day (720 s real covers 24 in-game hours).
	g.food = 50.0f;
	evs = run_safe(g, 720.0f);
	CHECK(count(evs, GameEvent::SurvivorLeft) >= 1);
	CHECK(g.survivors.size() < START_SURVIVORS);
}

TEST_CASE("economy: arrivals at dawn need housing room; repair crew sets repaired cells") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	// 6 survivors, housing 4 + 2 outside: no arrivals without a tent.
	g.food = 100.0f;
	g.water = 100.0f;
	for (int d = 0; d < 2; ++d) {
		g.skip_to_night();
		auto evs = run_safe(g, 245.0f);
		CHECK(count(evs, GameEvent::SurvivorArrived) == 0);
	}
	CHECK(g.survivors.size() == START_SURVIVORS);
	put(g, "tent");
	put(g, "tent");
	CHECK(g.housing() == COMMAND_POST_HOUSING + 2 * TENT_HOUSING);
	int arrived = 0;
	for (int d = 0; d < 4; ++d) {
		g.food = 100.0f;
		g.water = 100.0f;
		g.skip_to_night();
		arrived += count(run_safe(g, 245.0f), GameEvent::SurvivorArrived);
	}
	CHECK(arrived >= 1); // 0.9 chance per dawn with lots of food
	CHECK(g.survivors.size() == START_SURVIVORS + static_cast<size_t>(arrived));
	// Survivors without a job never exceed housing + 2.
	CHECK(static_cast<int>(g.survivors.size()) <= g.housing() + SLEEP_OUTSIDE_MAX);
}

TEST_CASE("economy: repair crew of one repairs one cell at a time, none repairs nothing") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 4, cp.y - 16 }, { cp.x + 4, cp.y - 16 }) == 9);
	for (int x = cp.x - 4; x <= cp.x + 4; ++x) {
		g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index({ x, cp.y - 16 }))])].hp = 30.0f;
	}
	// Fill jobs so only one survivor is left for repair: 5 jobs before repair.
	put(g, "farmhouse");
	put(g, "farmhouse");
	put(g, "hand_pump");
	run(g, 1.0f);
	CHECK(g.repairing() == 1);
	put(g, "hand_pump");
	run(g, 1.0f);
	CHECK(g.repairing() == 0);
}

TEST_CASE("economy: walkers trample fields") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const CellPos f = put(g, "field");
	const Structure &field = at(g, f);
	const Vec2 c = cell_center(f.x + 1, f.y + 1);
	g.set_auto_repair(false);
	g.horde.spawn(c.x, c.y, 0.0f, 3u); // standing in the middle of the field
	run(g, 4.0f);
	CHECK(field.hp < field.max_hp - 1.0f);
}
