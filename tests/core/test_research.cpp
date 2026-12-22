// Step 3b (docs/ARCHITECTURE.md "Step 3b contract: research tree + wall tiers"): points, research
// tent and researchers, the research queue and its effects, locked kinds, wall tiers and upgrade in
// place, hostile input.
#include "doctest.h"

#include <climits>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run(Game &g, float seconds, bool clear_horde = true) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear_horde) {
			g.horde.clear();
		}
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

int count(const std::vector<GameEvent> &evs, GameEvent::Type t, const std::string &key = "") {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t && (key.empty() || e.key == key) ? 1 : 0;
	}
	return n;
}

// Game hours -> real seconds by day (840 game minutes in 480 s).
float day_hours(float h) { return h * 60.0f * 480.0f / 840.0f; }

// A free rect near the command post (one cell of margin), searched outwards.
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
	return { -1, -1 };
}

const ResearchView &view(const std::vector<ResearchView> &t, Research r) { return t[static_cast<size_t>(r)]; }

std::vector<std::string> queue_ids(const Game &g) {
	std::vector<std::string> v;
	for (int n : g.research_queue()) {
		v.push_back(research_info(n).id);
	}
	return v;
}

Structure &wall_at(Game &g, CellPos c) {
	const int32_t i = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	REQUIRE(i >= 0);
	return g.structures[static_cast<size_t>(i)];
}

// A research tent near the command post; with no other buildings its 3 slots fill first.
CellPos research_tent(Game &g) {
	const CellPos t = free_spot(g, 2, 2, 5);
	REQUIRE(t.x >= 0);
	REQUIRE(g.place("research_tent", t, 0));
	return t;
}

} // namespace

TEST_CASE("research: tent kind, job category, default priority and researchers") {
	Game g;
	g.new_game(42);
	CHECK(g.rp == doctest::Approx(START_RP));
	CHECK(g.cp == doctest::Approx(START_CP));
	CHECK(g.job_priority() == std::vector<std::string>{ "defence", "water", "food", "research", "repair" });
	const KindInfo ki = kind_info(Kind::ResearchTent);
	CHECK(std::string(ki.name) == "research_tent");
	CHECK(ki.cost == 40);
	CHECK(ki.hp == doctest::Approx(100.0f));
	CHECK(ki.w == 2);
	CHECK(ki.h == 2);
	CHECK(ki.jobs == 3);
	CHECK(ki.cat == JobCat::Research);
	CHECK(job_cat_from_name("research") == JobCat::Research);
	const CellPos t = research_tent(g);
	CHECK(g.researchers() == 3); // research before repair: 3 researchers, 3 on the crew
	CHECK(g.is_blocked(g.cell_index(t))); // blocks like other buildings
	CHECK(g.structure_at(t)->jobs_filled == 3);
}

TEST_CASE("research: queue adds prerequisites first, pays RP at start, waits for RP without being jumped") {
	Game g;
	g.new_game(42);
	CHECK(g.queue_research("wall_t3"));
	CHECK(queue_ids(g) == std::vector<std::string>{ "wall_t2", "wall_t3" });
	CHECK(g.queue_research("wall_t3")); // already queued: nothing changes
	CHECK(g.research_queue().size() == 2);
	CHECK(g.queue_research("mg_drill"));
	// No tent yet: nothing starts, nothing is paid.
	run(g, 1.0f);
	CHECK(g.rp == doctest::Approx(20.0f));
	CHECK(g.active_research().empty());
	CHECK_FALSE(g.research_waiting_rp());

	research_tent(g);
	std::vector<GameEvent> evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::ResearchStarted, "wall_t2") == 1);
	CHECK(g.rp == doctest::Approx(10.0f)); // 20 - 10, paid at start
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].node == static_cast<int>(Research::WallT2));
	CHECK(g.active_research()[0].rate == doctest::Approx(3.0f)); // 3 novices
	CHECK(std::string(view(g.research_tree(), Research::WallT2).state) == "active");
	CHECK(std::string(view(g.research_tree(), Research::WallT3).state) == "queued");
	CHECK(std::string(view(g.research_tree(), Research::WallT4).state) == "locked");
	CHECK(std::string(view(g.research_tree(), Research::LargeStorage).state) == "available");

	// 2 research-hours at 3/h = 40 in-game minutes.
	evs = run(g, day_hours(0.75f));
	CHECK(count(evs, GameEvent::ResearchCompleted, "wall_t2") == 1);
	CHECK(g.research_done(Research::WallT2));
	CHECK(g.best_wall_tier() == 2);
	CHECK(std::string(view(g.research_tree(), Research::WallT2).state) == "done");
	// wall_t3 costs 20 with 18 RP: it waits at the head, and mg_drill (15, affordable) behind it
	// does not jump it.
	g.rp = 18.0f;
	run(g, 1.0f);
	CHECK(g.research_waiting_rp());
	CHECK(g.active_research().empty());
	CHECK(g.rp == doctest::Approx(18.0f));
	g.rp = 25.0f;
	evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::ResearchStarted, "wall_t3") == 1);
	CHECK_FALSE(g.research_waiting_rp());
	CHECK(g.rp == doctest::Approx(5.0f));
}

TEST_CASE("research: dequeue refunds a started node in full and drops queued dependents") {
	Game g;
	g.new_game(42);
	research_tent(g);
	REQUIRE(g.queue_research("wall_t4"));
	run(g, 0.5f);
	CHECK(g.rp == doctest::Approx(10.0f));
	run(g, day_hours(0.3f));
	CHECK(view(g.research_tree(), Research::WallT2).progress > 0.1f);
	CHECK(g.dequeue_research("wall_t2"));
	CHECK(g.rp == doctest::Approx(20.0f)); // full refund
	CHECK(g.research_queue().empty()); // wall_t3 and wall_t4 needed it
	CHECK(view(g.research_tree(), Research::WallT2).progress == doctest::Approx(0.0f));
	CHECK(g.active_research().empty());
	CHECK_FALSE(g.dequeue_research("wall_t2")); // not queued
	CHECK_FALSE(g.dequeue_research("nope"));
	// Dequeue of a node that has not started refunds nothing.
	REQUIRE(g.queue_research("wall_t3"));
	run(g, 0.5f);
	CHECK(g.rp == doctest::Approx(10.0f));
	CHECK(g.dequeue_research("wall_t3"));
	CHECK(g.rp == doctest::Approx(10.0f));
	CHECK(queue_ids(g) == std::vector<std::string>{ "wall_t2" });
}

TEST_CASE("research: a destroyed tent pauses its node; it goes back to the head and resumes without paying again") {
	Game g;
	g.new_game(42);
	g.materials = 2000;
	const CellPos t = research_tent(g);
	REQUIRE(g.queue_research("mg_drill"));
	REQUIRE(g.queue_research("large_storage"));
	g.rp = 100.0f;
	run(g, day_hours(0.2f));
	const float p = view(g.research_tree(), Research::MgDrill).progress;
	CHECK(p > 0.05f);
	CHECK(g.rp == doctest::Approx(85.0f));
	// Destroy the tent by day through the damage path.
	g.damage_structure(g.struct_at[static_cast<size_t>(g.cell_index(t))], 1000.0f);
	REQUIRE(g.structure_at(t) == nullptr);
	CHECK(g.active_research().empty());
	CHECK(queue_ids(g).front() == "mg_drill");
	CHECK(view(g.research_tree(), Research::MgDrill).progress == doctest::Approx(p));
	CHECK(std::string(view(g.research_tree(), Research::MgDrill).state) == "queued");
	run(g, 1.0f);
	CHECK(view(g.research_tree(), Research::MgDrill).progress == doctest::Approx(p)); // no tent, no progress
	// A new tent picks it up again, free.
	const float rp = g.rp;
	research_tent(g);
	std::vector<GameEvent> evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::ResearchStarted) == 0);
	CHECK(g.rp == doctest::Approx(rp));
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].node == static_cast<int>(Research::MgDrill));
	CHECK(view(g.research_tree(), Research::MgDrill).progress > p);
}

TEST_CASE("research: two tents work on different nodes") {
	Game g;
	g.new_game(42);
	g.materials = 2000;
	research_tent(g);
	research_tent(g);
	g.add_survivor(); // 7: 3 + 3 researchers + 1 repair
	g.ensure_jobs();
	CHECK(g.researchers() == 6);
	REQUIRE(g.queue_research("mg_drill"));
	REQUIRE(g.queue_research("battery_banks"));
	run(g, 0.5f);
	// 20 RP: mg_drill (15) starts, battery_banks (20) waits for RP.
	CHECK(g.active_research().size() == 1);
	CHECK(g.research_waiting_rp());
	g.rp += 20.0f;
	run(g, 0.5f);
	REQUIRE(g.active_research().size() == 2);
	CHECK(g.active_research()[0].node != g.active_research()[1].node);
	CHECK(g.rp == doctest::Approx(5.0f));
	CHECK_FALSE(g.research_waiting_rp());
}

TEST_CASE("research: researcher skill grows at the tent, specialists research faster") {
	Game g;
	g.new_game(42);
	const CellPos t = research_tent(g);
	REQUIRE(g.queue_research("large_storage"));
	g.rp = 100.0f;
	run(g, 20.0f); // walk there
	Survivor *r = nullptr;
	for (Survivor &sv : g.survivors) {
		if (sv.cat == JobCat::Research && r == nullptr) {
			r = &sv;
		}
	}
	REQUIRE(r != nullptr);
	CHECK(r->at_job);
	CHECK(r->skill == 0);
	CHECK(r->skill_progress() > 0.0f);
	r->skill_hours = SKILL_HOURS[0] - 0.05f;
	const std::string name = r->name;
	std::vector<GameEvent> evs = run(g, day_hours(0.2f));
	REQUIRE(count(evs, GameEvent::ResearcherPromoted) == 1);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ResearcherPromoted) {
			CHECK(e.name == name);
			CHECK(e.a == 1);
		}
	}
	int specialists = 0;
	for (const Survivor &sv : g.survivors) {
		specialists += sv.skill == 1 ? 1 : 0;
		if (sv.name == name) {
			CHECK(sv.skill_progress() < 0.05f);
			CHECK(sv.research_speed() == doctest::Approx(1.5f));
		}
	}
	CHECK(specialists == 1);
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].rate == doctest::Approx(3.5f));
	CHECK(g.active_research()[0].tent == t);
	// Expert after 72 more hours; experts stay experts.
	for (Survivor &sv : g.survivors) {
		if (sv.name == name) {
			sv.skill_hours = SKILL_HOURS[1] - 0.05f;
		}
	}
	evs = run(g, day_hours(0.2f));
	CHECK(count(evs, GameEvent::ResearcherPromoted) == 1);
	for (const Survivor &sv : g.survivors) {
		if (sv.name == name) {
			CHECK(sv.skill == SKILL_EXPERT);
			CHECK(sv.skill_progress() == doctest::Approx(1.0f));
			CHECK(sv.research_speed() == doctest::Approx(2.0f));
		}
	}
	// Survivors who are not researching do not grow.
	for (const Survivor &sv : g.survivors) {
		if (sv.cat != JobCat::Research) {
			CHECK(sv.skill_hours == doctest::Approx(0.0f));
		}
	}
}

TEST_CASE("research: researchers stay at the tent at night and keep researching; low morale slows them") {
	Game g;
	g.new_game(42);
	research_tent(g);
	REQUIRE(g.queue_research("wall_t7"));
	g.rp = 1000.0f;
	g.skip_to_night();
	run(g, 30.0f);
	REQUIRE(g.clock.is_night());
	REQUIRE(g.active_research().size() == 1);
	auto total = [&]() {
		float t = 0.0f;
		for (const ResearchView &v : g.research_tree()) {
			t += v.progress;
		}
		return t;
	};
	const float p0 = total();
	run(g, 20.0f);
	REQUIRE(g.clock.is_night());
	CHECK(total() > p0);
	for (const Survivor &sv : g.survivors) {
		if (sv.cat == JobCat::Research) {
			CHECK(sv.at_job); // in the tent, not in bed
		}
	}
	g.morale = 10.0f;
	REQUIRE(g.work_speed() < 1.0f);
	CHECK(g.active_research()[0].rate == doctest::Approx(3.0f * MORALE_SLOW_FACTOR));
}

TEST_CASE("research: losing the tent with researchers inside at night kills them") {
	Game g;
	g.new_game(42);
	const CellPos t = research_tent(g);
	g.skip_to_night();
	run(g, 40.0f);
	REQUIRE(g.clock.is_night());
	const size_t before = g.survivors.size();
	std::vector<GameEvent> evs = g.events;
	g.damage_structure(g.struct_at[static_cast<size_t>(g.cell_index(t))], 1000.0f);
	evs.insert(evs.end(), g.events.begin(), g.events.end());
	g.events.clear();
	REQUIRE(g.structure_at(t) == nullptr);
	CHECK(count(evs, GameEvent::SurvivorDied, "DEATH_BUILDING_LOST") == 3);
	CHECK(g.survivors.size() == before - 3);
}

TEST_CASE("research: effects (gates, MG, storage, irrigation, unlocked kinds)") {
	Game g;
	g.new_game(42);
	g.materials = 600;
	const CellPos cp = g.command_post_cell();
	// Locked kinds.
	const CellPos spot = free_spot(g, 1, 1, 6);
	PlaceCheck pc = g.can_place("water_pump", spot, 0);
	CHECK_FALSE(pc.valid);
	CHECK(pc.reason == "ERR_NOT_RESEARCHED");
	CHECK(pc.required == "groundwater_pumps");
	pc = g.can_place("battery", spot, 0);
	CHECK(pc.reason == "ERR_NOT_RESEARCHED");
	CHECK(pc.required == "battery_banks");
	CHECK_FALSE(g.place("battery", spot, 0));
	CHECK(g.can_place("hand_pump", spot, 0).valid);
	CHECK(g.can_place("windmill", spot, 0).valid);
	g.complete_research_now("battery_banks");
	CHECK(g.can_place("battery", spot, 0).valid);
	CHECK(research_for_kind(Kind::WaterPump) == static_cast<int>(Research::GroundwaterPumps));
	CHECK(research_for_kind(Kind::Gate) == -1);

	// Reinforced gates: existing gates scaled, new ones built at x2.
	REQUIRE(g.build_wall_line({ cp.x - 3, cp.y - 8 }, { cp.x + 3, cp.y - 8 }) == 7);
	REQUIRE(g.place("gate", { cp.x, cp.y - 8 }, 0));
	Structure &gate = wall_at(g, { cp.x, cp.y - 8 });
	gate.hp = 75.0f;
	std::vector<GameEvent> evs = g.events;
	g.complete_research_now("reinforced_gates");
	CHECK(g.research_done(Research::WallT3)); // prerequisites come along
	CHECK(g.research_done(Research::WallT2));
	CHECK(gate.max_hp == doctest::Approx(300.0f));
	CHECK(gate.hp == doctest::Approx(150.0f));
	REQUIRE(g.place("gate", { cp.x + 2, cp.y - 8 }, 0));
	CHECK(wall_at(g, { cp.x + 2, cp.y - 8 }).max_hp == doctest::Approx(300.0f));

	// Large storage.
	const CellPos wh = free_spot(g, 3, 2, 6);
	g.materials = 600;
	REQUIRE(g.place("warehouse", wh, 0));
	CHECK(g.materials_cap() == BASE_MATERIALS_CAP + WAREHOUSE_MATERIALS);
	g.complete_research_now("large_storage");
	CHECK(g.materials_cap() == BASE_MATERIALS_CAP + 600);
	CHECK(g.food_cap() == doctest::Approx(BASE_FOOD_CAP + 300.0f));
	CHECK(g.ammo_cap() == BASE_AMMO_CAP + 4500);
	CHECK(g.fuel_cap() == doctest::Approx(BASE_FUEL_CAP + 450.0f));
	CHECK(g.warehouse_materials() == 600);

	// Tree data.
	CHECK(research_from_id("wall_t7") == static_cast<int>(Research::WallT7));
	CHECK(research_info(static_cast<int>(Research::Irrigation)).prereq == static_cast<int>(Research::GroundwaterPumps));
	CHECK(research_info(static_cast<int>(Research::WallT7)).cost == 120);
	CHECK(research_info(static_cast<int>(Research::WallT7)).hours == doctest::Approx(8.0f));
	CHECK(std::string(research_info(-1).id).empty());
	CHECK(std::string(research_info(99).id).empty());
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		CHECK(research_info(i).prereq < i); // tree order
	}
}

TEST_CASE("research: irrigation adds 25 % to fields, MG drill and fast traverse change the guns") {
	Game g;
	g.new_game(42);
	g.set_auto_repair(false);
	g.complete_research_now("self_sufficiency"); // 3c: fields are locked at start
	const CellPos f = free_spot(g, 3, 3, 6);
	REQUIRE(g.place("field", f, 0));
	run(g, 2.0f);
	const Structure &field = wall_at(g, f);
	const float base = field.production;
	REQUIRE(base > 0.0f);
	g.complete_research_now("irrigation");
	run(g, 0.5f);
	CHECK(field.production == doctest::Approx(base * 1.25f));
	CHECK(FAST_TRAVERSE_RATE == doctest::Approx(140.0f * DEG));

	// MG mods through the turret directly: +10 points hit chance.
	Horde h;
	h.clear();
	MgTurret t;
	t.reset(100.0f, 100.0f, 0.0f);
	for (int i = 0; i < 200; ++i) {
		h.spawn(100.0f, 80.0f, 1.0f, static_cast<uint32_t>(i));
	}
	for (size_t i = 0; i < h.capacity(); ++i) {
		h.hp[i] = 1e9f; // never dies: count hits
	}
	Rng rng(9);
	int ammo = 100000, hits = 0, rounds = 0;
	MgMods mods;
	mods.hit_bonus = MG_DRILL_BONUS;
	for (int i = 0; i < 30 * 200; ++i) {
		const MgTurret::Result r = t.update(1.0f / 30.0f, h, false, ammo, rng, nullptr, 0, mods);
		hits += r.hits;
		rounds += r.rounds;
	}
	REQUIRE(rounds > 1000);
	CHECK(static_cast<float>(hits) / static_cast<float>(rounds) == doctest::Approx(MG_HIT_CHANCE + MG_DRILL_BONUS).epsilon(0.1));
}

TEST_CASE("points: dawn gives 10 + 5 x night (+5 without breach), kills give 0.2 each") {
	Game g;
	g.new_game(42);
	g.skip_to_night();
	std::vector<GameEvent> evs = run(g, 250.0f);
	REQUIRE_FALSE(g.clock.is_night());
	REQUIRE(count(evs, GameEvent::PointsEarned) == 2);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::PointsEarned) {
			if (e.key == "POINTS_NIGHT_SURVIVED") {
				CHECK(e.f == doctest::Approx(15.0f));
				CHECK(e.g == doctest::Approx(15.0f));
			} else {
				CHECK(e.key == "POINTS_NO_BREACH");
				CHECK(e.f == doctest::Approx(5.0f));
			}
		}
	}
	CHECK(g.rp == doctest::Approx(40.0f));
	CHECK(g.cp == doctest::Approx(40.0f));
	// Night 2 with a breach: 10 + 10, no bonus.
	g.skip_to_night();
	run(g, 1.0f);
	g.walls_breached = 1;
	evs = run(g, 250.0f);
	CHECK(count(evs, GameEvent::PointsEarned, "POINTS_NIGHT_SURVIVED") == 1);
	CHECK(count(evs, GameEvent::PointsEarned, "POINTS_NO_BREACH") == 0);
	CHECK(g.rp == doctest::Approx(60.0f));

	// Kills: a manned MG tower shoots a crowd by day.
	Game k;
	k.new_game(42);
	const CellPos m = free_spot(k, 1, 1, 6);
	REQUIRE(k.place("mg_nest", m, 0));
	const Vec2 c = cell_center(m.x, m.y);
	for (int i = 0; i < 20; ++i) {
		k.horde.spawn(c.x + static_cast<float>(i % 5) - 2.0f, c.y - 20.0f - static_cast<float>(i / 5), 1.0f, static_cast<uint32_t>(i));
	}
	const float rp0 = k.rp;
	for (int i = 0; i < 30 * 30; ++i) {
		k.step(1.0f / 30.0f);
		k.events.clear();
	}
	REQUIRE(k.zombies_killed > 0);
	CHECK(k.rp - rp0 == doctest::Approx(0.2f * static_cast<float>(k.zombies_killed)));
	CHECK(k.cp - rp0 == doctest::Approx(0.2f * static_cast<float>(k.zombies_killed)));
}

TEST_CASE("research: arrivals are specialists about 1 in 6") {
	int specialists = 0, arrivals = 0;
	for (uint64_t seed = 1; seed <= 60; ++seed) {
		Game g;
		g.new_game(seed);
		g.materials = 1000;
		for (int i = 0; i < 3; ++i) {
			const CellPos t = free_spot(g, 2, 2, 5);
			g.place("tent", t, 0);
		}
		g.food = 100.0f;
		const size_t before = g.survivors.size();
		run(g, 400.0f); // balance pass 2: arrivals come by day
		for (size_t i = before; i < g.survivors.size(); ++i) {
			++arrivals;
			specialists += g.survivors[i].skill == 1 ? 1 : 0;
		}
		for (size_t i = 0; i < before && i < g.survivors.size(); ++i) {
			CHECK(g.survivors[i].skill == 0); // the start crew are novices
		}
	}
	REQUIRE(arrivals > 25);
	CHECK(specialists > 0);
	CHECK(specialists < arrivals / 2);
}

TEST_CASE("wall tiers: build at a researched tier, cost and HP per tier, preview reasons, demolish refund") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 3, cp.y - 10 }, b{ cp.x + 3, cp.y - 10 };
	WallPreview p = g.preview_wall_line(a, b);
	CHECK(p.valid);
	CHECK(p.tier == 1);
	CHECK(p.cost == 35);
	p = g.preview_wall_line(a, b, 2);
	CHECK_FALSE(p.valid);
	CHECK(p.reason == "ERR_NOT_RESEARCHED");
	CHECK(p.tier == 2);
	CHECK(g.build_wall_line(a, b, 2) == 0);
	g.complete_research_now("wall_t2");
	p = g.preview_wall_line(a, b); // -1 = best researched
	CHECK(p.valid);
	CHECK(p.tier == 2);
	CHECK(p.cost == 7 * 8);
	CHECK(g.preview_wall_line(a, b, 0).tier == 2);
	CHECK(g.preview_wall_line(a, b, INT_MIN).tier == 2);
	CHECK(g.preview_wall_line(a, b, INT_MAX).tier == 7);
	CHECK(g.preview_wall_line(a, b, INT_MAX).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.preview_wall_line(a, b, 1).cost == 35);
	const int m0 = g.materials;
	REQUIRE(g.build_wall_line(a, b) == 7);
	CHECK(g.materials == m0 - 56);
	const Structure &w = wall_at(g, a);
	CHECK(w.tier == 2);
	CHECK(w.max_hp == doctest::Approx(180.0f));
	CHECK(w.hp == doctest::Approx(180.0f));
	// Existing walls on the line are free; cost of a mixed line at tier 1.
	CHECK(g.preview_wall_line({ cp.x - 5, cp.y - 10 }, b, 1).cost == 10);
	// Demolish refunds half of the current tier's cost.
	g.materials = 500; // below the cap: refunds are capped income
	const int m1 = g.materials;
	REQUIRE(g.demolish(a));
	CHECK(g.materials == m1 + 4);
	// Preview reasons.
	g.materials = 0;
	p = g.preview_wall_line({ cp.x - 3, cp.y - 12 }, { cp.x + 3, cp.y - 12 });
	CHECK_FALSE(p.valid);
	CHECK(p.reason == "ERR_NO_MATERIALS");
	// Tier table.
	CHECK(WALL_TIER_HP[7] == doctest::Approx(1400.0f));
	CHECK(WALL_TIER_COST[7] == 60);
	CHECK(WALL_TIER_SOLID[4]);
	CHECK_FALSE(WALL_TIER_SOLID[5]);
	CHECK(WALL_TIER_WALKWAY[7]);
	CHECK(research_for_tier(1) == -1);
	CHECK(research_for_tier(7) == static_cast<int>(Research::WallT7));
	CHECK(research_for_tier(8) == -1);
}

TEST_CASE("wall tiers: an MG tower on a wall keeps the wall's tier, demolish leaves that wall") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	g.complete_research_now("wall_t3");
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 2, cp.y - 10 }, { cp.x + 2, cp.y - 10 }, 3) == 5);
	const CellPos c{ cp.x, cp.y - 10 };
	REQUIRE(g.place("mg_nest", c, 0));
	const Structure *mg = g.structure_at(c);
	CHECK(mg->on_wall);
	CHECK(mg->tier == 3);
	CHECK(mg->max_hp == doctest::Approx(200.0f + 260.0f));
	REQUIRE(g.demolish(c));
	const Structure *w = g.structure_at(c);
	REQUIRE(w != nullptr);
	CHECK(w->kind == Kind::Wall);
	CHECK(w->tier == 3);
	CHECK(w->hp == doctest::Approx(260.0f));
}

TEST_CASE("upgrade: a wall-mounted MG tower rises with the wall (line, section and whole wall)") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	g.complete_research_now("wall_t3");
	g.complete_research_now("wall_t4");
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 2, cp.y - 10 }, b{ cp.x + 2, cp.y - 10 };
	REQUIRE(g.build_wall_line(a, b, 3) == 5);
	const CellPos c{ cp.x, cp.y - 10 };
	REQUIRE(g.place("mg_nest", c, 0));
	const_cast<Structure *>(g.structure_at(c))->hp -= 50.0f; // some damage, kept through the upgrade
	const float hp0 = g.structure_at(c)->hp;
	// Line: the MG cell is part of the order, priced like a wall cell.
	WallPreview p = g.preview_upgrade(a, b, 4);
	CHECK(p.valid);
	CHECK(p.cells.size() == 5);
	// Section through the MG cell finds the whole run too.
	CHECK(g.preview_upgrade_section(c, 4).cells.size() == 5);
	CHECK(g.preview_upgrade_loop(c, 4).cells.size() == 5);
	g.set_auto_repair(false);
	REQUIRE(g.upgrade_walls(a, b, 4) == 5);
	CHECK(g.structure_at(c)->upgrade_to == 4);
	run(g, day_hours(3.0f));
	const Structure *mg = g.structure_at(c);
	REQUIRE(mg != nullptr);
	CHECK(mg->kind == Kind::MgNest);
	CHECK(mg->on_wall);
	CHECK(mg->tier == 4);
	CHECK(mg->upgrade_to == 0);
	CHECK(mg->max_hp == doctest::Approx(200.0f + WALL_TIER_HP[4]));
	CHECK(mg->hp == doctest::Approx(hp0 + (WALL_TIER_HP[4] - WALL_TIER_HP[3])));
	// Demolish leaves the upgraded wall behind.
	REQUIRE(g.demolish(c));
	CHECK(g.structure_at(c)->kind == Kind::Wall);
	CHECK(g.structure_at(c)->tier == 4);
}

TEST_CASE("upgrade: cost difference paid at order, crew upgrades after repairs, damage kept") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 3, cp.y - 12 }, b{ cp.x + 2, cp.y - 12 };
	REQUIRE(g.build_wall_line(a, b) == 6); // (wall mounts come along: see the MG test above)
	WallPreview p = g.preview_upgrade(a, b, 3);
	CHECK_FALSE(p.valid);
	CHECK(p.reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("wall_t3");
	p = g.preview_upgrade(a, b); // best = 3
	CHECK(p.valid);
	CHECK(p.tier == 3);
	CHECK(p.cells.size() == 6);
	CHECK(p.cost == 6 * (12 - 5));
	CHECK(g.upgrading() == 0);
	// Damage three cells of a separate tier-1 line: repairs go first.
	REQUIRE(g.build_wall_line({ cp.x - 3, cp.y - 16 }, { cp.x + 3, cp.y - 16 }, 1) == 7);
	for (int x = cp.x - 3; x <= cp.x + 3; ++x) {
		wall_at(g, { x, cp.y - 16 }).hp = 20.0f;
	}
	wall_at(g, a).hp = 50.0f; // queued cell, damaged
	const int m0 = g.materials;
	REQUIRE(g.upgrade_walls(a, b) == 6);
	CHECK(g.materials == m0 - 42);
	CHECK(g.upgrading() == 6);
	CHECK(g.preview_upgrade(a, b).cells.empty()); // already ordered
	CHECK(g.upgrade_walls(a, b) == 0);
	run(g, 1.0f);
	// 4 crew, 8 damaged cells: everyone repairs, nobody upgrades.
	CHECK(g.repairing() == REPAIR_CREW_SLOTS);
	for (int x = cp.x - 3; x <= cp.x + 2; ++x) {
		const Structure *s = g.structure_at({ x, cp.y - 12 });
		if (s->kind == Kind::Wall) {
			CHECK(s->upgrade_min == doctest::Approx(0.0f));
		}
	}
	// Stop repairs by taking the materials away? No: repairs finish (80 HP at 10 HP/s), then upgrades.
	g.set_auto_repair(false); // the queue keeps the crew
	const float hp_a = wall_at(g, a).hp;
	CHECK(hp_a < 100.0f);
	CHECK(g.researchers() == 0);
	int crew = 0;
	for (const Survivor &sv : g.survivors) {
		crew += sv.cat == JobCat::Repair ? 1 : 0;
	}
	CHECK(crew == REPAIR_CREW_SLOTS);
	// Tier 3 = 30 in-game minutes per cell per crew member; 6 cells, 4 crew: two rounds = 60 min.
	run(g, day_hours(0.6f));
	CHECK(g.upgrading() == 2);
	run(g, day_hours(0.6f));
	CHECK(g.upgrading() == 0);
	const Structure &w = wall_at(g, a);
	CHECK(w.tier == 3);
	CHECK(w.max_hp == doctest::Approx(260.0f));
	CHECK(w.hp == doctest::Approx(hp_a + 160.0f)); // damage kept (auto repair was off)
	CHECK(w.upgrade_to == 0);
	// The queue is empty and auto repair off: the crew is gone.
	g.ensure_jobs();
	for (const Survivor &sv : g.survivors) {
		CHECK(sv.cat != JobCat::Repair);
	}
}

TEST_CASE("upgrade: section through a cell, destroyed mid-upgrade refunds, demolish refunds") {
	Game g;
	g.new_game(42);
	g.materials = 2000;
	g.complete_research_now("wall_t2");
	const CellPos cp = g.command_post_cell();
	// An L of tier-1 walls plus a tier-2 piece: the section is the connected tier-1 run.
	REQUIRE(g.build_wall_line({ cp.x - 30, cp.y - 16 }, { cp.x + 30, cp.y - 16 }, 1) == 61);
	REQUIRE(g.build_wall_line({ cp.x + 31, cp.y - 16 }, { cp.x + 33, cp.y - 16 }, 2) == 3);
	WallPreview p = g.preview_upgrade_section({ cp.x, cp.y - 16 }, 2);
	CHECK(p.valid);
	CHECK(p.cells.size() == 61);
	CHECK(p.cost == 61 * 3);
	CHECK(g.preview_upgrade_section({ cp.x + 32, cp.y - 16 }, 2).cells.empty()); // already tier 2
	CHECK(g.preview_upgrade_section({ cp.x, cp.y }, 2).cells.empty()); // not a wall
	// Order everything, then lose a cell to a zombie mid-upgrade: its 3 come back.
	g.set_auto_repair(false);
	g.horde.clear();
	REQUIRE(g.upgrade_section({ cp.x, cp.y - 16 }, 2) == 61);
	CHECK(g.upgrading() == 61);
	const CellPos dead{ cp.x, cp.y - 16 };
	wall_at(g, dead).hp = 0.5f;
	g.materials = 0;
	g.rebuild_flow();
	const Vec2 c = cell_center(dead.x, dead.y - 1);
	const int z = g.horde.spawn(c.x, c.y, 1.0f, 2u);
	for (int i = 0; i < 30 * 10 && g.structure_at(dead) != nullptr; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.structure_at(dead) == nullptr);
	g.horde.kill(z);
	CHECK(g.upgrading() == 60);
	CHECK(g.materials == 3);
	// Demolishing a queued cell refunds the upgrade and half the current tier cost.
	const CellPos d2{ cp.x + 10, cp.y - 16 };
	REQUIRE(g.structure_at(d2)->upgrade_to == 2);
	REQUIRE(g.demolish(d2));
	CHECK(g.materials == 3 + 3 + 2);
	CHECK(g.upgrading() == 59);
	// A gate over a queued cell refunds it too.
	g.materials = 100;
	REQUIRE(g.place("gate", { cp.x + 12, cp.y - 16 }, 0));
	CHECK(g.materials == 100 - 20 + 3);
	CHECK(g.upgrading() == 58);
}

TEST_CASE("hostile input: research ids, tiers and upgrade lines") {
	Game g;
	g.new_game(7);
	CHECK_FALSE(g.queue_research(""));
	CHECK_FALSE(g.queue_research("WALL_T2"));
	CHECK_FALSE(g.queue_research(std::string("wall_t2\0x", 9)));
	CHECK_FALSE(g.queue_research(std::string(100000, 'w')));
	CHECK_FALSE(g.queue_research(std::string(33, 'a')));
	CHECK_FALSE(g.dequeue_research(std::string(100000, 'w')));
	CHECK(research_from_id(std::string(40, 'x')) == -1);
	g.complete_research_now(std::string(1000, 'x')); // ignored
	g.complete_research_now("bogus");
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		CHECK_FALSE(g.research_done(i));
	}
	CHECK_FALSE(g.research_done(RESEARCH_COUNT)); // out of range: not done
	CHECK(g.research_done(-1)); // "no node" counts as done
	// Queue cap 8, all or nothing.
	CHECK(g.queue_research("wall_t7")); // 6
	CHECK(g.queue_research("mg_drill")); // 7
	CHECK(g.queue_research("reinforced_gates")); // 8 (wall_t2/t3 already queued)
	CHECK(g.research_queue().size() == RESEARCH_QUEUE_MAX);
	CHECK_FALSE(g.queue_research("irrigation")); // needs 2
	CHECK_FALSE(g.queue_research("large_storage"));
	CHECK(g.research_queue().size() == RESEARCH_QUEUE_MAX);
	// Done nodes cannot be queued.
	g.complete_research_now("large_storage");
	CHECK_FALSE(g.queue_research("large_storage"));
	// Huge NaN-ish rp does not break the queue logic.
	g.rp = std::numeric_limits<float>::quiet_NaN();
	research_tent(g);
	run(g, 0.5f);
	CHECK(g.active_research().empty()); // NaN never affords anything
	g.rp = 20.0f;

	// Upgrade lines and sections with extreme cells and tiers.
	const int EXT[] = { INT_MIN, -1, 0, MAP_W - 1, MAP_W, INT_MAX };
	const int m0 = g.materials;
	for (int ax : EXT) {
		for (int ay : EXT) {
			for (int bx : EXT) {
				const WallPreview p = g.preview_upgrade({ ax, ay }, { bx, ay }, INT_MIN);
				CHECK(p.cells.size() <= static_cast<size_t>(MAP_W + MAP_H));
				CHECK(g.upgrade_walls({ ax, ay }, { bx, ay }, INT_MAX) == 0);
			}
			CHECK(g.upgrade_section({ ax, ay }, INT_MAX) == 0);
			CHECK(g.preview_upgrade_section({ ax, ay }, INT_MIN).cells.empty());
			CHECK(g.preview_wall_line({ ax, ay }, { ay, ax }, INT_MIN).cells.size() <= static_cast<size_t>(MAP_W + MAP_H));
		}
	}
	CHECK(g.materials == m0);
	// A section never takes more than UPGRADE_SECTION_MAX cells.
	g.materials = 100000;
	g.complete_research_now("wall_t2");
	const CellPos cp = g.command_post_cell();
	int built = 0;
	for (int y = cp.y - 40; y <= cp.y - 30; ++y) {
		built += g.build_wall_line({ cp.x - 40, y }, { cp.x + 40, y }, 1);
	}
	REQUIRE(built > UPGRADE_SECTION_MAX);
	const WallPreview big = g.preview_upgrade_section({ cp.x, cp.y - 35 }, 2);
	CHECK(big.cells.size() == static_cast<size_t>(UPGRADE_SECTION_MAX));
	CHECK(g.upgrade_section({ cp.x, cp.y - 35 }, 2) == UPGRADE_SECTION_MAX);
	CHECK(g.upgrading() == UPGRADE_SECTION_MAX);
}

TEST_CASE("upgrade: with auto repair on, crew members left over after repairs work the queue") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	g.complete_research_now("wall_t2");
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 3, cp.y - 12 }, { cp.x + 3, cp.y - 12 }, 1) == 7);
	wall_at(g, { cp.x - 3, cp.y - 12 }).hp = 30.0f; // one repair
	REQUIRE(g.upgrade_walls({ cp.x - 1, cp.y - 12 }, { cp.x + 1, cp.y - 12 }, 2) == 3);
	run(g, 1.0f);
	CHECK(g.repairing() == 1);
	int working = 0;
	for (int x = cp.x - 1; x <= cp.x + 1; ++x) {
		working += g.structure_at({ x, cp.y - 12 })->upgrade_min > 0.0f ? 1 : 0;
	}
	CHECK(working == 3); // 4 crew: 1 repairs, 3 upgrade
	// Tier 2 = 20 in-game minutes.
	run(g, day_hours(0.4f));
	CHECK(g.upgrading() == 0);
	CHECK(g.structure_at({ cp.x, cp.y - 12 })->tier == 2);
	CHECK(g.structure_at({ cp.x, cp.y - 12 })->hp == doctest::Approx(180.0f));
}

TEST_CASE("research: a tent that loses its researchers lets go of its node; a staffed tent carries on with it") {
	// Bug fix (DevPiet review): the unstaffed tent used to keep the node "active" at rate 0 forever, so
	// the newly staffed tent paid for and started the next node instead.
	Game g;
	g.new_game(42);
	g.survivors.resize(3); // exactly one tent's worth of researchers
	g.set_job_priority({ "research", "defence", "water", "food", "repair" });
	g.materials = 2000;
	g.rp = 100.0f;
	const CellPos far = free_spot(g, 2, 2, 14);
	REQUIRE(far.x >= 0);
	REQUIRE(g.place("research_tent", far, 0));
	REQUIRE(g.queue_research("mg_drill"));
	REQUIRE(g.queue_research("large_storage"));
	run(g, day_hours(0.2f));
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].tent == far);
	const float p = view(g.research_tree(), Research::MgDrill).progress;
	CHECK(p > 0.05f);
	CHECK(g.rp == doctest::Approx(85.0f));
	// A tent nearer the command post takes all three researchers (slots fill nearest first).
	const CellPos near = research_tent(g);
	CHECK(g.structure_at(far)->jobs_filled == 0);
	CHECK(g.structure_at(near)->jobs_filled == 3);
	std::vector<GameEvent> evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::ResearchStarted) == 0); // large_storage did not jump in
	CHECK(g.rp == doctest::Approx(85.0f));
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].tent == near);
	CHECK(g.active_research()[0].node == static_cast<int>(Research::MgDrill));
	CHECK(g.active_research()[0].rate == doctest::Approx(3.0f));
	CHECK(g.structure_at(far)->research == -1);
	CHECK(view(g.research_tree(), Research::MgDrill).progress > p);
	CHECK(std::string(view(g.research_tree(), Research::LargeStorage).state) == "queued");
	CHECK(queue_ids(g) == std::vector<std::string>{ "mg_drill", "large_storage" }); // queue order kept
	// Everyone off research (the repair crew, 4 slots, now comes first): the node pauses in place (paid, progress kept), nothing is active.
	g.set_job_priority({ "defence", "water", "food", "repair", "research" });
	REQUIRE(g.researchers() == 0);
	run(g, 0.5f);
	CHECK(g.active_research().empty());
	CHECK(std::string(view(g.research_tree(), Research::MgDrill).state) == "queued");
	const float p2 = view(g.research_tree(), Research::MgDrill).progress;
	CHECK(p2 > p);
	// Researchers back: it resumes without paying again.
	g.set_job_priority({ "research", "defence", "water", "food", "repair" });
	evs = run(g, 0.5f);
	CHECK(count(evs, GameEvent::ResearchStarted) == 0);
	CHECK(g.rp == doctest::Approx(85.0f));
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].node == static_cast<int>(Research::MgDrill));
}

TEST_CASE("upgrade: a finished upgrade bumps walls_tier_version, not structures_version") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	g.complete_research_now("wall_t2");
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.build_wall_line({ cp.x - 1, cp.y - 12 }, { cp.x + 1, cp.y - 12 }, 1) == 3);
	REQUIRE(g.upgrade_walls({ cp.x - 1, cp.y - 12 }, { cp.x + 1, cp.y - 12 }, 2) == 3);
	run(g, 0.5f);
	const uint32_t sv = g.structures_version, tv = g.walls_tier_version, fr = g.friendly_rebuilds;
	run(g, day_hours(0.4f));
	REQUIRE(g.upgrading() == 0);
	CHECK(g.walls_tier_version - tv == 3);
	CHECK(g.structures_version == sv); // layout unchanged: no structure visuals, friendly field or paths
	CHECK(g.friendly_rebuilds == fr);
}

TEST_CASE("upgrade: section preview is breadth first from the cell, capped, and repeatable") {
	Game g;
	g.new_game(42);
	g.materials = 1000000;
	g.complete_research_now("wall_t2");
	const CellPos cp = g.command_post_cell();
	// A solid block of tier-1 walls (more than 256 cells), cell by cell.
	int built = 0;
	for (int y = cp.y - 40; y < cp.y - 16; ++y) {
		for (int x = cp.x - 12; x < cp.x + 12; ++x) {
			built += g.build_wall_line({ x, y }, { x, y }, 1);
		}
	}
	REQUIRE(built > UPGRADE_SECTION_MAX);
	const CellPos start{ cp.x, cp.y - 28 };
	REQUIRE(g.structure_at(start) != nullptr);
	const WallPreview a = g.preview_upgrade_section(start, 2);
	CHECK(a.cells.size() == static_cast<size_t>(UPGRADE_SECTION_MAX));
	REQUIRE(!a.cells.empty());
	CHECK(a.cells.front() == start);
	// Breadth first: distances (Chebyshev) never decrease, no duplicates.
	int last = 0;
	for (size_t i = 0; i < a.cells.size(); ++i) {
		const int d = std::max(std::abs(a.cells[i].x - start.x), std::abs(a.cells[i].y - start.y));
		CHECK(d >= last);
		last = d;
		for (size_t j = 0; j < i; ++j) {
			CHECK_FALSE(a.cells[j] == a.cells[i]);
		}
	}
	// Same result again (the scratch marks are cleared), and from a corner of the block too.
	const WallPreview b = g.preview_upgrade_section(start, 2);
	CHECK(b.cells == a.cells);
	CHECK(g.preview_upgrade_section({ cp.x - 12, cp.y - 40 }, 2).cells.size() == static_cast<size_t>(UPGRADE_SECTION_MAX));
}

TEST_CASE("research: unlimited points test option keeps RP, CP and materials topped up") {
	Game g;
	g.new_game(42);
	CHECK_FALSE(g.unlimited_points());
	g.set_unlimited_points(true);
	CHECK(g.rp == doctest::Approx(UNLIMITED_POINTS));
	CHECK(g.cp == doctest::Approx(UNLIMITED_POINTS));
	CHECK(g.materials == UNLIMITED_MATERIALS);
	research_tent(g);
	CHECK(g.queue_research("wall_t3"));
	run(g, 1.0f);
	CHECK_FALSE(g.active_research().empty());
	CHECK(g.rp == doctest::Approx(UNLIMITED_POINTS)); // paid, then topped up again
	g.cp = 5.0f; // a spend between substeps is refilled on the next one
	g.materials = 3;
	run(g, 0.1f);
	CHECK(g.cp == doctest::Approx(UNLIMITED_POINTS));
	CHECK(g.materials == UNLIMITED_MATERIALS); // above the storage cap while on
	CHECK(g.materials > g.materials_cap());
	g.set_unlimited_points(false);
	g.cp = 5.0f;
	run(g, 0.1f);
	CHECK(g.cp == doctest::Approx(5.0f));
}

TEST_CASE("gate tiers: a gate takes its wall's tier and upgrades in place at double the wall price") {
	Game g;
	g.new_game(42);
	g.materials = 2000;
	g.complete_research_now("wall_t3");
	g.complete_research_now("wall_t4");
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 4, cp.y - 12 }, b{ cp.x + 4, cp.y - 12 };
	REQUIRE(g.build_wall_line(a, b, 3) == 9);
	const CellPos gc{ cp.x, cp.y - 12 };
	REQUIRE(g.place("gate", gc, 0));
	const Structure *gs = g.structure_at(gc);
	REQUIRE(gs);
	CHECK(gs->kind == Kind::Gate);
	CHECK(gs->tier == 3);
	const float hp3 = g.gate_max_hp(Kind::Gate, 3);
	CHECK(gs->max_hp == doctest::Approx(hp3));
	CHECK(hp3 > g.gate_max_hp(Kind::Gate, 1));
	// Section preview on the gate = the gate alone, double the wall cost difference.
	WallPreview p = g.preview_upgrade_section(gc, 4);
	REQUIRE(p.valid);
	REQUIRE(p.cells.size() == 1);
	CHECK(p.cells[0] == gc);
	CHECK(p.cost == (WALL_TIER_COST[4] - WALL_TIER_COST[3]) * GATE_UPGRADE_MULT);
	// A line upgrade over the wall includes the gate once.
	p = g.preview_upgrade(a, b, 4);
	CHECK(p.cells.size() == 9);
	CHECK(p.cost == 8 * (WALL_TIER_COST[4] - WALL_TIER_COST[3]) + (WALL_TIER_COST[4] - WALL_TIER_COST[3]) * GATE_UPGRADE_MULT);
	// Order only the gate; the crew finishes it; HP rises by the max-HP step, damage kept.
	g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index(gc))])].hp = hp3 - 50.0f;
	g.set_auto_repair(false); // keep the damage visible
	const int m0 = g.materials;
	REQUIRE(g.upgrade_section(gc, 4) == 1);
	CHECK(g.materials == m0 - (WALL_TIER_COST[4] - WALL_TIER_COST[3]) * GATE_UPGRADE_MULT);
	CHECK(g.upgrading() == 1);
	run(g, day_hours(1.0f));
	gs = g.structure_at(gc);
	REQUIRE(gs);
	CHECK(gs->kind == Kind::Gate);
	CHECK(gs->tier == 4);
	CHECK(gs->upgrade_to == 0);
	CHECK(gs->max_hp == doctest::Approx(g.gate_max_hp(Kind::Gate, 4)));
	CHECK(gs->hp == doctest::Approx(g.gate_max_hp(Kind::Gate, 4) - 50.0f));
}

namespace {
// First structure the dead run into when following the flow field from `start`.
const Structure *first_struct_on_flow(Game &g, CellPos start) {
	int c = g.cell_index(start);
	for (int guard = 0; guard < 4000 && c >= 0; ++guard) {
		const int32_t si = g.struct_at[static_cast<size_t>(c)];
		if (si >= 0) {
			return &g.structures[static_cast<size_t>(si)];
		}
		c = g.flow.next(c);
	}
	return nullptr;
}

void tier_ring(Game &g, CellPos c0, int n, int tier) {
	const CellPos c1{ c0.x + n - 1, c0.y + n - 1 };
	g.build_wall_line(c0, { c1.x, c0.y }, tier);
	g.build_wall_line({ c1.x, c0.y }, c1, tier);
	g.build_wall_line(c1, { c0.x, c1.y }, tier);
	g.build_wall_line({ c0.x, c1.y }, c0, tier);
}
} // namespace

TEST_CASE("tier 7: practically unbreakable, the dead go round to the gate") {
	Game g;
	g.new_game(42);
	g.materials = 20000;
	g.complete_research_now("wall_t7");
	const CellPos cp = g.command_post_cell();
	const CellPos c0{ cp.x - 10, cp.y - 10 };
	const int n = 21;
	tier_ring(g, c0, n, 7);
	// The gate sits in the south side; the dead come from the north.
	const CellPos gate{ cp.x, c0.y + n - 1 };
	REQUIRE(g.place("gate", gate, 0));
	REQUIRE(g.structure_at(gate)->tier == 7);
	g.rebuild_flow();
	const CellPos north{ cp.x, c0.y - 12 };
	const Structure *hit = first_struct_on_flow(g, north);
	REQUIRE(hit);
	CHECK(hit->kind == Kind::Gate);
	// A weaker stretch is a weak spot too: a T4 piece in the north wall draws them there instead.
	REQUIRE(g.demolish({ cp.x + 3, c0.y }));
	REQUIRE(g.build_wall_line({ cp.x + 3, c0.y }, { cp.x + 3, c0.y }, 4) == 1);
	g.rebuild_flow();
	hit = first_struct_on_flow(g, north);
	REQUIRE(hit);
	CHECK(hit->kind == Kind::Wall);
	CHECK(hit->tier == 4);
}
