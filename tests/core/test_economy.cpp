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

// Step 3c: fields and farmhouses are locked behind self_sufficiency at the start.
void unlock_farming(Game &g) {
	g.complete_research_now("self_sufficiency");
	g.events.clear();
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
	unlock_farming(g);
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
	unlock_farming(g);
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
	// Step 3b: a missing "research" goes directly in front of "repair".
	CHECK(g.job_priority() == std::vector<std::string>{ "food", "water", "research", "repair", "defence" });
	CHECK(at(g, mg).jobs_filled == 0);
	CHECK(at(g, f).jobs_filled == 1);
	CHECK(at(g, fh).jobs_filled == 2);
	// Missing categories are appended in the default order.
	g.set_job_priority({ "repair" });
	CHECK(g.job_priority() == std::vector<std::string>{ "research", "repair", "defence", "water", "food" });
}

TEST_CASE("economy: survivors eat and drink, hand pump and field produce by day, caps hold") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	const float f0 = g.food, w0 = g.water;
	run(g, day_hours(4.0f));
	// 3c: 08:00 -> 12:00 includes the 10:00 supply delivery (6 survivors x 1.5 food).
	CHECK(g.food == doctest::Approx(f0 - 6.0f * 4.0f / 24.0f + 6.0f * SUPPLY_FOOD_PER_SURVIVOR).epsilon(0.02));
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
	unlock_farming(g);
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
	unlock_farming(g);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	// Windmill + battery + MG tower (2 kW searchlight at night) + generator, all within pole reach.
	CellPos base = free_spot(g, 6, 2, 6);
	REQUIRE(base.x >= 0);
	REQUIRE(g.place("windmill", base, 0));
	g.complete_research_now("battery_banks"); // step 3b: batteries are researched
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
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	unlock_farming(g);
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
	REQUIRE(g.rotate_structure(mg_cell, 0)); // inner face: it must not shoot the walker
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
	g.set_survivor_arrivals(false); // counts who leaves
	unlock_farming(g);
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

TEST_CASE("economy: survivors arrive through the day, need a bed, are turned away without one") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	// Balance pass 2: 6 survivors, the post sleeps 8: room for 2 (nobody is let in to sleep outside).
	CHECK(g.housing() == COMMAND_POST_HOUSING);
	CHECK(g.survivors_per_day() == doctest::Approx(SURVIVORS_PER_DAY));
	int arrived = 0, away = 0, during_day = 0;
	for (int d = 0; d < 4; ++d) {
		g.food = 100.0f;
		g.water = 100.0f;
		for (int i = 0; i < 720 * 30; ++i) { // a full day and night
			g.step(1.0f / 30.0f);
			g.horde.clear();
			for (const GameEvent &e : g.events) {
				if (e.type == GameEvent::SurvivorArrived) {
					++arrived;
					during_day += g.clock.is_night() ? 0 : 1;
				}
				away += e.type == GameEvent::SurvivorTurnedAway ? 1 : 0;
			}
			g.events.clear();
		}
	}
	CHECK(arrived == 2); // the free beds fill up ...
	CHECK(during_day == arrived); // ... by day, not all at dawn
	CHECK(away >= 1); // ... and the rest is turned away (with an event)
	CHECK(static_cast<int>(g.survivors.size()) == g.housing());
	CHECK(g.free_beds() == 0);
	put(g, "tent");
	put(g, "tent");
	CHECK(g.housing() == COMMAND_POST_HOUSING + 2 * TENT_HOUSING);
	arrived = 0;
	for (int d = 0; d < 3; ++d) {
		g.food = 100.0f;
		g.water = 100.0f;
		g.skip_to_night();
		auto evs = run_safe(g, 245.0f); // to the next morning ...
		evs = run_safe(g, 480.0f); // ... and through the day
		arrived += count(evs, GameEvent::SurvivorArrived);
	}
	CHECK(arrived >= 4);
	CHECK(static_cast<int>(g.survivors.size()) <= g.housing());
}

TEST_CASE("economy: arrivals never take beds held for ordered soldiers") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	put(g, "tent"); // 12 beds, 6 survivors: 6 free
	g.debug_add_cp(1000.0f);
	REQUIRE(g.requisition("rifle_squad")); // 4 beds held
	CHECK(g.free_beds() == 2);
	for (int i = 0; i < 720 * 30; ++i) { // a day and a night: arrivals, squad lands
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
	}
	CHECK(g.people() <= g.housing());
	CHECK(g.free_beds() >= 0);
}

TEST_CASE("economy: radio mast adds arrivals and noise while powered, max two") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const CellPos m = free_spot(g, 1, 1, 6);
	REQUIRE(g.place("radio_mast", m, 0));
	g.ensure_jobs();
	CHECK(g.radio_masts() == 1);
	CHECK(g.radio_masts_on() == 0); // no power yet
	CHECK(g.survivors_per_day() == doctest::Approx(SURVIVORS_PER_DAY));
	g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index(m))])].powered = true;
	CHECK(g.radio_masts_on() == 1);
	CHECK(g.survivors_per_day() == doctest::Approx(SURVIVORS_PER_DAY + SURVIVORS_PER_RADIO));
	bool listed = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		listed = listed || std::string(n.kind) == "radio_mast";
	}
	CHECK(listed);
	REQUIRE(g.place("radio_mast", free_spot(g, 1, 1, 6), 0));
	CHECK(g.can_place("radio_mast", free_spot(g, 1, 1, 6), 0).reason == "ERR_LIMIT_REACHED");
}

TEST_CASE("economy: repair crew of one repairs one cell at a time, none repairs nothing") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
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
	unlock_farming(g);
	g.materials = 5000;
	const CellPos f = put(g, "field");
	const Structure &field = at(g, f);
	const Vec2 c = cell_center(f.x + 1, f.y + 1);
	g.set_auto_repair(false);
	g.horde.spawn(c.x, c.y, 0.0f, 3u); // standing in the middle of the field
	run(g, 4.0f);
	CHECK(field.hp < field.max_hp - 1.0f);
}

// ---------------------------------------------------------------- DevPiet pass (3a polish)

TEST_CASE("economy: job slots fill nearest the command post first, assignments stay stable") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	g.set_auto_repair(false);
	g.set_job_priority({ "food", "water", "defence", "repair" });
	CellPos far_pump{ -1, -1 }, near_pump{ -1, -1 };
	// The far pump is built first (lower structure index), the near one second.
	for (int r = 14; r < 30 && far_pump.x < 0; ++r) {
		if (g.place("hand_pump", { cp.x + r, cp.y }, 0)) {
			far_pump = { cp.x + r, cp.y };
		}
	}
	for (int r = 4; r < 12 && near_pump.x < 0; ++r) {
		if (g.place("hand_pump", { cp.x - r, cp.y }, 0)) {
			near_pump = { cp.x - r, cp.y };
		}
	}
	REQUIRE(far_pump.x >= 0);
	REQUIRE(near_pump.x >= 0);
	REQUIRE(g.struct_at[static_cast<size_t>(g.cell_index(far_pump))] < g.struct_at[static_cast<size_t>(g.cell_index(near_pump))]);
	// 5 food slots for 6 survivors: one is left for water, and it goes to the nearer pump.
	put(g, "farmhouse");
	put(g, "farmhouse");
	put(g, "field");
	CHECK(at(g, near_pump).jobs_filled == 1);
	CHECK(at(g, far_pump).jobs_filled == 0);
	int keeper = -1;
	for (const Survivor &sv : g.survivors) {
		if (sv.job >= 0 && g.structures[static_cast<size_t>(sv.job)].cell() == near_pump) {
			keeper = sv.id;
		}
	}
	REQUIRE(keeper >= 0);
	// Water first: both pumps staffed; back to food first: the far pump is dropped, and the near
	// pump keeps the same survivor throughout (stable assignments).
	g.set_job_priority({ "water", "food", "defence", "repair" });
	CHECK(at(g, far_pump).jobs_filled == 1);
	g.set_job_priority({ "food", "water", "defence", "repair" });
	CHECK(at(g, far_pump).jobs_filled == 0);
	CHECK(at(g, near_pump).jobs_filled == 1);
	for (const Survivor &sv : g.survivors) {
		if (sv.id == keeper) {
			REQUIRE(sv.job >= 0);
			CHECK(g.structures[static_cast<size_t>(sv.job)].cell() == near_pump);
		}
	}
}

TEST_CASE("economy: farmhouse boost follows build and demolish") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	g.set_auto_repair(false);
	const CellPos f = put(g, "field");
	REQUIRE(g.place("farmhouse", { f.x + 3, f.y }, 0));
	run(g, 1.0f);
	CHECK(at(g, f).production == doctest::Approx(FIELD_FOOD_H * 1.25f));
	REQUIRE(g.place("farmhouse", { f.x - 2, f.y }, 0)); // a second neighbour: +50 %
	run(g, 0.2f);
	CHECK(at(g, f).production == doctest::Approx(FIELD_FOOD_H * 1.5f));
	REQUIRE(g.demolish({ f.x + 3, f.y }));
	REQUIRE(g.demolish({ f.x - 2, f.y }));
	run(g, 0.2f);
	CHECK(at(g, f).production == doctest::Approx(FIELD_FOOD_H));
}

namespace {

// Closed 15x15 wall ring around the command post with one gate on the north side.
CellPos walled_base(Game &g) {
	const CellPos cp = g.command_post_cell();
	const int x0 = cp.x - 7, x1 = cp.x + 8, y0 = cp.y - 7, y1 = cp.y + 8;
	g.build_wall_line({ x0, y0 }, { x1, y0 });
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	REQUIRE(g.place("gate", { cp.x, y0 }, 0));
	return { cp.x, y0 };
}

int cell_of(const Game &g, float x, float y) {
	return static_cast<int>(y / CELL) * g.terrain.w + static_cast<int>(x / CELL);
}

} // namespace

TEST_CASE("survivors: walk around walls and buildings, out through a closed gate to a job outside") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	const CellPos gate = walled_base(g);
	// A hand pump south of the ring: the straight line from the command post crosses the south wall.
	CellPos pump{ -1, -1 };
	for (int dy = 11; dy < 20 && pump.x < 0; ++dy) {
		if (g.place("hand_pump", { cp.x, cp.y + dy }, 0)) {
			pump = { cp.x, cp.y + dy };
		}
	}
	REQUIRE(pump.x >= 0);
	// And a farmhouse inside, right in the way of the idle loiter spot.
	REQUIRE(g.place("farmhouse", { cp.x - 1, cp.y + 4 }, 0));
	g.set_job_priority({ "water", "food", "defence", "repair" });
	CHECK(g.structure_at(gate)->gate_open == false);
	int bad = 0;
	bool reached = false;
	const uint32_t rebuilds = g.friendly_rebuilds;
	for (int i = 0; i < 30 * 90 && !reached; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		g.horde.clear();
		for (const Survivor &sv : g.survivors) {
			bad += g.survivor_walkable(cell_of(g, sv.x, sv.y)) ? 0 : 1;
			if (sv.job >= 0 && g.structures[static_cast<size_t>(sv.job)].cell() == pump && sv.at_job) {
				reached = true;
			}
		}
	}
	CHECK(bad == 0);
	CHECK(reached);
	CHECK(g.friendly_rebuilds - rebuilds <= 1); // built once for the new layout, not per step
	// Gate toggles and damage do not rebuild the field; a new structure does (lazily, once).
	const uint32_t r0 = g.friendly_rebuilds;
	g.toggle_gate(gate);
	run(g, 1.0f);
	g.toggle_gate(gate);
	run(g, 1.0f);
	CHECK(g.friendly_rebuilds == r0);
	REQUIRE(g.place("pole", { cp.x + 4, cp.y - 4 }, 0));
	run(g, 1.0f);
	CHECK(g.friendly_rebuilds == r0 + 1);
}

TEST_CASE("survivors: friendly field treats gates as passable and buildings as blocked") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	const CellPos gate = walled_base(g);
	const FlowField &f = g.friendly_field();
	const int gl = g.friendly_local(g.cell_index(gate));
	REQUIRE(gl >= 0);
	CHECK(f.reachable(gl));
	const int outside = g.friendly_local(g.cell_index({ cp.x, cp.y - 12 }));
	REQUIRE(outside >= 0);
	CHECK(f.reachable(outside));
	const int wall = g.friendly_local(g.cell_index({ cp.x - 7, cp.y }));
	CHECK_FALSE(f.reachable(wall));
	CHECK_FALSE(g.survivor_walkable(g.cell_index(cp)));
	// Brick the gate up: the outside is cut off.
	REQUIRE(g.demolish(gate));
	REQUIRE(g.build_wall_line(gate, gate) == 1);
	const FlowField &f2 = g.friendly_field();
	CHECK_FALSE(f2.reachable(g.friendly_local(g.cell_index({ cp.x, cp.y - 12 }))));
}

TEST_CASE("survivors: asleep in a tent that is destroyed at night die with it") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	g.set_auto_repair(false);
	g.food = 100.0f;
	g.water = 100.0f;
	const CellPos cp = g.command_post_cell();
	// Ring with a tent as part of its north side (no gate): the dead go for the weakest spot.
	const int x0 = cp.x - 6, x1 = cp.x + 7, y0 = cp.y - 6, y1 = cp.y + 7;
	const CellPos tent{ cp.x, y0 - 1 }; // 2x2 covering y0-1..y0
	REQUIRE(g.place("tent", tent, 0));
	g.build_wall_line({ x0, y0 }, { cp.x - 1, y0 });
	g.build_wall_line({ cp.x + 2, y0 }, { x1, y0 });
	g.build_wall_line({ x1, y0 }, { x1, y1 });
	g.build_wall_line({ x1, y1 }, { x0, y1 });
	g.build_wall_line({ x0, y1 }, { x0, y0 });
	g.build_wall_line({ cp.x - 1, y0 - 1 }, { cp.x - 1, y0 - 1 });
	g.build_wall_line({ cp.x + 2, y0 - 1 }, { cp.x + 2, y0 - 1 });
	int sleepers = 0;
	const int tent_idx = g.struct_at[static_cast<size_t>(g.cell_index(tent))];
	for (const Survivor &sv : g.survivors) {
		sleepers += sv.home == tent_idx ? 1 : 0;
	}
	REQUIRE(sleepers == TENT_HOUSING);
	g.skip_to_night();
	run_safe(g, 30.0f); // everyone walks home
	int inside = 0;
	for (const Survivor &sv : g.survivors) {
		inside += sv.home == tent_idx && sv.inside ? 1 : 0;
	}
	REQUIRE(inside == TENT_HOUSING);
	const size_t n = g.survivors.size();
	g.structures[static_cast<size_t>(tent_idx)].hp = 1.0f;
	const Vec2 z = cell_center(tent.x, tent.y - 3);
	g.horde.spawn(z.x, z.y, 1.0f, 5u);
	std::vector<GameEvent> evs;
	for (int i = 0; i < 40 && g.structure_at(tent); ++i) {
		auto e = run(g, 1.0f);
		evs.insert(evs.end(), e.begin(), e.end());
	}
	REQUIRE(g.structure_at(tent) == nullptr);
	int died = 0;
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::SurvivorDied) {
			++died;
			CHECK(e.key == "DEATH_BUILDING_LOST");
		}
	}
	CHECK(died == TENT_HOUSING);
	CHECK(g.survivors.size() == n - TENT_HOUSING);
}

TEST_CASE("survivors: a demolished tent at night or a destroyed one by day kills nobody") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	const CellPos tent = put(g, "tent");
	g.skip_to_night();
	run_safe(g, 30.0f);
	const size_t n = g.survivors.size();
	REQUIRE(g.demolish(tent));
	auto evs = run_safe(g, 5.0f);
	CHECK(count(evs, GameEvent::SurvivorDied) == 0);
	CHECK(g.survivors.size() == n);
	for (const Survivor &sv : g.survivors) {
		CHECK(sv.home == -1);
	}
}

namespace {

// Battery in the middle, `consumers` MG towers (2 kW searchlights at night) around it, optional
// generator; no windmill, so wind plays no part.
struct PowerRig {
	CellPos bat, gen{ -1, -1 };
	std::vector<CellPos> mgs;
};

PowerRig power_rig(Game &g, int consumers, bool generator) {
	PowerRig r;
	r.bat = free_spot(g, 9, 9, 8);
	REQUIRE(r.bat.x >= 0);
	r.bat = { r.bat.x + 4, r.bat.y + 4 };
	g.complete_research_now("battery_banks"); // step 3b: batteries are researched
	REQUIRE(g.place("battery", r.bat, 0));
	if (generator) {
		r.gen = { r.bat.x + 1, r.bat.y };
		REQUIRE(g.place("generator", r.gen, 0));
	}
	for (int dy = -4; dy <= 4 && static_cast<int>(r.mgs.size()) < consumers; dy += 2) {
		for (int dx = -4; dx <= 4 && static_cast<int>(r.mgs.size()) < consumers; dx += 2) {
			const CellPos c{ r.bat.x + dx, r.bat.y + dy };
			if ((dx || dy) && g.place("mg_nest", c, 0)) {
				r.mgs.push_back(c);
			}
		}
	}
	REQUIRE(static_cast<int>(r.mgs.size()) == consumers);
	return r;
}

} // namespace

TEST_CASE("power: a battery gives at most BATTERY_MAX_KW") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 10000;
	const PowerRig r = power_rig(g, 12, false); // 24 kW of searchlights
	const_cast<Structure &>(at(g, r.bat)).charge = BATTERY_KWH;
	g.skip_to_night();
	run(g, 0.5f);
	CHECK(g.power_demand() == doctest::Approx(12.0f * SEARCHLIGHT_KW));
	CHECK(g.battery_kw() <= BATTERY_MAX_KW + 1e-3f);
	CHECK(g.battery_kw() >= BATTERY_MAX_KW - SEARCHLIGHT_KW - 1e-3f);
	int lit = 0;
	for (const CellPos &c : r.mgs) {
		lit += at(g, c).powered ? 1 : 0;
	}
	CHECK(lit == static_cast<int>(BATTERY_MAX_KW / SEARCHLIGHT_KW));
	// A second battery next to it lifts the limit.
	REQUIRE(g.place("battery", { r.bat.x - 1, r.bat.y }, 0));
	const_cast<Structure &>(at(g, { r.bat.x - 1, r.bat.y })).charge = BATTERY_KWH;
	run(g, 0.5f);
	lit = 0;
	for (const CellPos &c : r.mgs) {
		lit += at(g, c).powered ? 1 : 0;
	}
	CHECK(lit == 12);
	CHECK(g.battery_kw() == doctest::Approx(12.0f * SEARCHLIGHT_KW).epsilon(0.01));
}

TEST_CASE("power: generators charge batteries only while running anyway, with hysteresis") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 10000;
	const PowerRig r = power_rig(g, 1, true);
	const Structure &bat = at(g, r.bat);
	const Structure &gen = at(g, r.gen);
	// By day there is no demand: the generator never starts just to fill an empty battery.
	const_cast<Structure &>(bat).charge = 0.0f;
	run(g, 10.0f);
	CHECK_FALSE(gen.running);
	CHECK(bat.charge == 0.0f);
	// At night the searchlight needs power and the battery is empty: the generator runs and its spare
	// capacity charges the battery, up to BATTERY_MAX_KW per battery (efficiency 0.9). So the generator
	// gives the searchlight plus one battery's charge rate, capped by its own GENERATOR_KW.
	g.skip_to_night();
	run(g, 1.0f);
	REQUIRE(g.clock.is_night());
	CHECK(gen.running);
	CHECK(bat.charge > 0.0f);
	CHECK(g.battery_kw() < 0.0f);
	CHECK(g.generator_kw() == doctest::Approx(std::min(GENERATOR_KW, SEARCHLIGHT_KW + BATTERY_MAX_KW)).epsilon(0.01));
	// It keeps running past the threshold and stops once the battery is GEN_HYSTERESIS above it,
	// without flipping on and off.
	int flips = 0;
	bool was = gen.running;
	float peak = 0.0f;
	for (int i = 0; i < 30 * 40; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		g.horde.clear();
		flips += gen.running != was ? 1 : 0;
		was = gen.running;
		peak = std::max(peak, bat.charge);
	}
	CHECK(flips == 1);
	CHECK_FALSE(gen.running);
	const float stop = (GEN_THRESHOLD_DEFAULT + GEN_HYSTERESIS) * BATTERY_KWH;
	CHECK(peak >= stop - 0.1f);
	CHECK(peak <= stop + 0.2f);
	// Now the battery carries the searchlight alone (2 kW) and slowly drains.
	CHECK(at(g, r.mgs[0]).powered);
	CHECK(g.battery_kw() == doctest::Approx(SEARCHLIGHT_KW).epsilon(0.01));
}

TEST_CASE("power: links connect every carrier pair in reach, windmills and batteries included") {
	Game g;
	g.new_game(42);
	unlock_farming(g);
	g.materials = 5000;
	const CellPos c = free_spot(g, 3, 1, 8);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("windmill", c, 0));
	g.complete_research_now("battery_banks"); // step 3b: batteries are researched
	REQUIRE(g.place("battery", { c.x + 2, c.y }, 0));
	const int wi = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	const int bi = g.struct_at[static_cast<size_t>(g.cell_index({ c.x + 2, c.y }))];
	bool linked = false;
	for (const PowerLink &l : g.power_links) {
		const int a = g.power_node_struct[static_cast<size_t>(l.a)], b = g.power_node_struct[static_cast<size_t>(l.b)];
		linked = linked || (a == wi && b == bi) || (a == bi && b == wi);
	}
	CHECK(linked);
}
