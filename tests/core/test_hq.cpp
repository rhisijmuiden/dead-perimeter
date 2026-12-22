// Step 3c (docs/ARCHITECTURE.md "Step 3c contract: HQ and logistics"): HQ bunker upgrade, barracks,
// supplies from High Command, the self_sufficiency lock, whole-wall upgrade, bodies and decals,
// hostile input.
#include "doctest.h"

#include <climits>
#include <cmath>
#include <limits>
#include <algorithm>
#include <set>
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

// Runs until the clock reaches `minutes` (same day, by day), collecting events.
std::vector<GameEvent> run_to(Game &g, float minutes) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 * 720 && g.clock.minutes < minutes; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

int count(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

const GameEvent *find(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	for (const GameEvent &e : evs) {
		if (e.type == t) {
			return &e;
		}
	}
	return nullptr;
}

float day_hours(float h) { return h * 60.0f * 480.0f / 840.0f; }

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

int cp_index(const Game &g) {
	const int32_t i = g.struct_at[static_cast<size_t>(g.cell_index(g.command_post_cell()))];
	REQUIRE(i >= 0);
	return i;
}

const Structure &cp_struct(const Game &g) { return g.structures[static_cast<size_t>(cp_index(g))]; }

// First anchor around the post whose 4x4 is valid (the post spot is chosen in open ground).
CellPos valid_anchor(const Game &g) {
	const CellPos cp = g.command_post_cell();
	for (int dy = -2; dy <= 0; ++dy) {
		for (int dx = -2; dx <= 0; ++dx) {
			const CellPos a{ cp.x + dx, cp.y + dy };
			if (g.preview_hq(a).valid) {
				return a;
			}
		}
	}
	return { -1, -1 };
}

// A game with hq_bunker researched and the upgrade ordered.
CellPos start_hq(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	g.complete_research_now("hq_bunker");
	g.events.clear();
	const CellPos a = valid_anchor(g);
	REQUIRE(a.x >= 0);
	REQUIRE(g.upgrade_hq(a));
	return a;
}

// A square wall ring (side n cells) at distance d from the post, tier 1. Returns its corners.
void wall_ring(Game &g, CellPos c0, int n) {
	g.materials = 100000;
	REQUIRE(g.build_wall_line(c0, { c0.x + n - 1, c0.y }, 1) > 0);
	REQUIRE(g.build_wall_line({ c0.x + n - 1, c0.y }, { c0.x + n - 1, c0.y + n - 1 }, 1) > 0);
	REQUIRE(g.build_wall_line({ c0.x + n - 1, c0.y + n - 1 }, { c0.x, c0.y + n - 1 }, 1) > 0);
	REQUIRE(g.build_wall_line({ c0.x, c0.y + n - 1 }, c0, 1) > 0);
}

} // namespace

// ---------------------------------------------------------------- HQ bunker

TEST_CASE("hq: research node, preview validity (cover the post, blocked cells, research, cost)") {
	Game g;
	g.new_game(42);
	const int n = research_from_id("hq_bunker");
	REQUIRE(n >= 0);
	CHECK(std::string(research_info(n).branch) == "construction");
	CHECK(research_info(n).cost == 40);
	CHECK(research_info(n).hours == doctest::Approx(4.0f));
	CHECK(research_info(n).prereq == static_cast<int>(Research::WallT2));
	CHECK(g.hq_stage() == 0);
	CHECK(g.helipads() == 0);

	const CellPos cp = g.command_post_cell();
	Game::HqPreview p = g.preview_hq({ cp.x - 1, cp.y - 1 });
	CHECK_FALSE(p.valid);
	CHECK(p.reason == "ERR_NOT_RESEARCHED");
	CHECK(p.required == "hq_bunker");
	CHECK(p.cost == HQ_COST);
	CHECK(p.cells.size() == 16);
	CHECK_FALSE(g.upgrade_hq({ cp.x - 1, cp.y - 1 }));

	g.complete_research_now("hq_bunker");
	CHECK(g.research_done(Research::WallT2)); // prerequisite comes along
	const CellPos a = valid_anchor(g);
	REQUIRE(a.x >= 0);
	// The footprint must contain all four post cells.
	for (const CellPos bad : { CellPos{ cp.x - 3, cp.y }, CellPos{ cp.x + 1, cp.y }, CellPos{ cp.x, cp.y - 3 }, CellPos{ cp.x, cp.y + 1 },
				 CellPos{ cp.x + 5, cp.y + 5 } }) {
		CHECK(g.preview_hq(bad).reason == "ERR_HQ_MUST_COVER_POST");
	}
	// Blocked: a building in one of the 12 new cells.
	{
		Game b;
		b.new_game(42);
		b.complete_research_now("hq_bunker");
		CellPos block{ -1, -1 };
		for (int oy = 0; oy < 4 && block.x < 0; ++oy) {
			for (int ox = 0; ox < 4; ++ox) {
				const CellPos c{ a.x + ox, a.y + oy };
				if (b.structure_at(c) == nullptr && b.can_place("hand_pump", c, 0).valid) {
					block = c;
					break;
				}
			}
		}
		REQUIRE(block.x >= 0);
		REQUIRE(b.place("hand_pump", block, 0));
		CHECK(b.preview_hq(a).reason == "ERR_FOOTPRINT_BLOCKED");
		CHECK_FALSE(b.upgrade_hq(a));
	}
	// Cost.
	g.materials = HQ_COST - 1;
	CHECK(g.preview_hq(a).reason == "ERR_NO_MATERIALS");
	CHECK_FALSE(g.upgrade_hq(a));
	g.materials = HQ_COST + 50;
	p = g.preview_hq(a);
	CHECK(p.valid);
	CHECK(p.reason.empty());
	REQUIRE(g.upgrade_hq(a));
	CHECK(g.materials == 50);
	CHECK(g.hq_stage() == 1);
	CHECK(g.hq_anchor() == a);
	CHECK(g.preview_hq(a).reason == "ERR_HQ_ALREADY");
	CHECK_FALSE(g.upgrade_hq(a));
	// Off-map anchors: no cells, never valid.
	Game h;
	h.new_game(42);
	h.complete_research_now("hq_bunker");
	CHECK(h.preview_hq({ -100, -100 }).cells.empty());
	CHECK_FALSE(h.preview_hq({ -100, -100 }).valid);
}

TEST_CASE("hq: construction site, timer and completion (housing 8, research slots, helipad, HP fraction)") {
	Game g;
	const CellPos post = [&] {
		Game t;
		t.new_game(42);
		return t.command_post_cell();
	}();
	const CellPos a = start_hq(g);
	const int ci = cp_index(g);
	CHECK(g.command_post_cell() == post); // still the post while building
	CHECK(g.hq_post_cell() == post);
	// Every footprint cell belongs to the command post; 12 of them are the construction site.
	int site = 0;
	for (int oy = 0; oy < 4; ++oy) {
		for (int ox = 0; ox < 4; ++ox) {
			const CellPos c{ a.x + ox, a.y + oy };
			CHECK(g.struct_at[static_cast<size_t>(g.cell_index(c))] == ci);
			CHECK(g.is_blocked(g.cell_index(c)));
			CHECK_FALSE(g.cell_buildable(c));
			site += g.hq_site_cell(c) ? 1 : 0;
		}
	}
	CHECK(site == 12);
	CHECK_FALSE(g.hq_site_cell(post));
	const Structure &s = g.structures[static_cast<size_t>(ci)];
	CHECK(s.kind == Kind::CommandPost);
	CHECK(s.stage == 1);
	CHECK(s.max_hp == doctest::Approx(1500.0f + HQ_SITE_HP));
	CHECK(s.hp == doctest::Approx(1500.0f + HQ_SITE_HP));
	CHECK(g.housing() == COMMAND_POST_HOUSING); // the post keeps working as before
	CHECK(g.jobs_of(s) == 0);
	CHECK(g.helipads() == 0);
	CHECK(g.demolish({ a.x, a.y }) == false);

	run(g, day_hours(3.0f));
	CHECK(g.hq_progress() == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(g.hq_stage() == 1);
	// Damage to half the pool: the bunker keeps the fraction.
	g.damage_structure(ci, g.structures[static_cast<size_t>(ci)].max_hp * 0.5f);
	g.set_auto_repair(false);
	const float frac = g.structures[static_cast<size_t>(ci)].hp / g.structures[static_cast<size_t>(ci)].max_hp;
	const std::vector<GameEvent> evs = run(g, day_hours(3.1f));
	CHECK(count(evs, GameEvent::HqCompleted) == 1);
	CHECK(g.hq_stage() == 2);
	CHECK(g.hq_progress() == doctest::Approx(1.0f));
	CHECK(s.max_hp == doctest::Approx(HQ_BUNKER_HP));
	CHECK(s.hp / s.max_hp == doctest::Approx(frac).epsilon(0.01));
	CHECK(s.w == 4);
	CHECK(s.h == 4);
	CHECK(g.command_post_cell() == a);
	CHECK(g.housing() == HQ_BUNKER_HOUSING);
	CHECK(g.housing_post() == HQ_BUNKER_HOUSING);
	CHECK(g.helipads() == 1);
	CHECK(g.jobs_of(s) == HQ_RESEARCH_SLOTS);
	CHECK_FALSE(g.hq_site_cell(post));
}

TEST_CASE("hq: the bunker's research slots work like a research tent") {
	Game g;
	start_hq(g);
	g.set_auto_repair(false);
	run(g, day_hours(6.2f));
	REQUIRE(g.hq_stage() == 2);
	const Structure &s = cp_struct(g);
	CHECK(s.jobs_filled == HQ_RESEARCH_SLOTS); // 6 survivors, nothing else to do
	CHECK(g.researchers() == HQ_RESEARCH_SLOTS);
	g.rp = 100.0f;
	REQUIRE(g.queue_research("mg_drill"));
	run(g, 1.0f);
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].tent == g.command_post_cell());
	CHECK(g.active_research()[0].rate == doctest::Approx(4.0f)); // 4 novices
	run(g, day_hours(0.6f));
	CHECK(g.research_done(Research::MgDrill));
	// Researchers stay in the bunker at night and are safe there.
	g.skip_to_night();
	run(g, 60.0f);
	CHECK(g.researchers() == HQ_RESEARCH_SLOTS);
}

TEST_CASE("hq: losing the post during construction ends the game (site and post share one HP pool)") {
	Game g;
	const CellPos a = start_hq(g);
	const int ci = cp_index(g);
	// Damage through a site cell: it is the same structure.
	CellPos site{ -1, -1 };
	for (int oy = 0; oy < 4 && site.x < 0; ++oy) {
		for (int ox = 0; ox < 4; ++ox) {
			if (g.hq_site_cell({ a.x + ox, a.y + oy })) {
				site = { a.x + ox, a.y + oy };
				break;
			}
		}
	}
	REQUIRE(site.x >= 0);
	CHECK(g.structure_at(site) == &g.structures[static_cast<size_t>(ci)]);
	g.damage_structure(ci, 1e6f);
	CHECK(g.game_over);
	bool over = false;
	for (const GameEvent &e : g.events) {
		over = over || (e.type == GameEvent::GameOver && e.key == "GAME_OVER_COMMAND_POST_LOST");
	}
	CHECK(over);
	CHECK(g.preview_hq(a).reason == "ERR_GAME_OVER");
}

TEST_CASE("hq: losing the bunker ends the game") {
	Game g;
	start_hq(g);
	run(g, day_hours(6.2f));
	REQUIRE(g.hq_stage() == 2);
	g.damage_structure(cp_index(g), 1e6f);
	CHECK(g.game_over);
}

TEST_CASE("hq: survivors still find the door (south side) of the bigger footprint") {
	Game g;
	const CellPos a = start_hq(g);
	g.set_auto_repair(false);
	g.materials = 5000;
	const CellPos pump = free_spot(g, 1, 1, 8);
	REQUIRE(g.place("hand_pump", pump, 0));
	auto check_door = [&]() {
		const FlowField &ff = g.friendly_field();
		// The door is the first walkable cell south of the footprint, west to east.
		int door = -1;
		for (int ox = 0; ox < 4 && door < 0; ++ox) {
			const int c = g.cell_index({ a.x + ox, a.y + 4 });
			if (g.survivor_walkable(c)) {
				door = c;
			}
		}
		REQUIRE(door >= 0);
		const int l = g.friendly_local(door);
		REQUIRE(l >= 0);
		CHECK(ff.reachable(l));
		CHECK(ff.dist(l) == doctest::Approx(0.0f));
		const int pl = g.friendly_local(g.cell_index(pump));
		CHECK((pl < 0 || !ff.reachable(pl))); // the pump itself blocks
	};
	check_door();
	run(g, day_hours(1.0f));
	for (const Survivor &sv : g.survivors) {
		CHECK_FALSE(sv.stuck);
	}
	run(g, day_hours(5.2f));
	REQUIRE(g.hq_stage() == 2);
	check_door();
	run(g, day_hours(1.0f));
	for (const Survivor &sv : g.survivors) {
		CHECK_FALSE(sv.stuck);
	}
}

// ---------------------------------------------------------------- barracks

TEST_CASE("barracks: locked behind research, houses 8, blocks, draws 2 kW at night") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const KindInfo ki = kind_info(Kind::Barracks);
	CHECK(std::string(ki.name) == "barracks");
	CHECK(ki.cost == 120);
	CHECK(ki.hp == doctest::Approx(400.0f));
	CHECK(ki.w == 3);
	CHECK(ki.h == 2);
	CHECK(ki.jobs == 0);
	const int n = research_from_id("barracks");
	REQUIRE(n >= 0);
	CHECK(std::string(research_info(n).branch) == "defence");
	CHECK(research_info(n).cost == 25);
	CHECK(research_info(n).hours == doctest::Approx(3.0f));
	const CellPos b = free_spot(g, 3, 2, 5);
	const PlaceCheck pc = g.can_place("barracks", b, 0);
	CHECK(pc.reason == "ERR_NOT_RESEARCHED");
	CHECK(pc.required == "barracks");
	g.complete_research_now("barracks");
	const int h0 = g.housing();
	REQUIRE(g.place("barracks", b, 0));
	CHECK(g.housing() == h0 + BARRACKS_HOUSING);
	CHECK(g.is_blocked(g.cell_index(b)));
	REQUIRE(g.place("tent", free_spot(g, 2, 2, 5), 0));
	CHECK(g.housing() == COMMAND_POST_HOUSING + TENT_HOUSING + BARRACKS_HOUSING);
	// Sleepers: the barracks (built first) takes all six.
	const int bi = g.struct_at[static_cast<size_t>(g.cell_index(b))];
	for (const Survivor &sv : g.survivors) {
		CHECK(sv.home == bi);
	}
	// Power: a generator next to it; the lights draw only at night.
	REQUIRE(g.place("generator", free_spot(g, 1, 1, 5), 0));
	run(g, 1.0f);
	CHECK(g.power_demand() == doctest::Approx(0.0f));
	g.skip_to_night();
	run(g, 1.0f);
	bool connected = g.structures[static_cast<size_t>(bi)].connected;
	if (connected) {
		CHECK(g.power_demand() == doctest::Approx(BARRACKS_KW));
		CHECK(g.structures[static_cast<size_t>(bi)].powered);
	}
	// Destroyed at night with sleepers inside: they die with it.
	run(g, 20.0f);
	int inside = 0;
	for (const Survivor &sv : g.survivors) {
		inside += sv.inside && sv.home == bi ? 1 : 0;
	}
	const size_t before = g.survivors.size();
	g.damage_structure(bi, 1e6f);
	CHECK(g.survivors.size() == before - static_cast<size_t>(inside));
}

// ---------------------------------------------------------------- supplies

TEST_CASE("supply: 10:00 delivery, inbound signal at 09:30, amounts, noise window, next day") {
	Game g;
	g.new_game(42);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	g.set_auto_repair(false);
	g.fuel = 100.0f;
	CHECK(g.supply_eta_hours() == doctest::Approx(2.0f));
	std::vector<GameEvent> evs = run_to(g, 9.0f * 60.0f);
	CHECK(count(evs, GameEvent::SupplyInbound) == 0);
	CHECK(g.supply_flight().phase == 0);
	CHECK_FALSE(g.supply_inbound());
	// The flight enters the map 20 s before touchdown (09:25), loud from then on.
	evs = run_to(g, 9.0f * 60.0f + 26.0f);
	CHECK(g.supply_flight().phase == 1);
	CHECK(g.supply_inbound());
	bool heli = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		heli = heli || (std::string(n.kind) == "helicopter" && n.amount == doctest::Approx(NOISE_HELICOPTER));
	}
	CHECK(heli);
	evs = run_to(g, 9.5f * 60.0f + 1.0f);
	const GameEvent *in = find(evs, GameEvent::SupplyInbound);
	REQUIRE(in != nullptr);
	CHECK(in->f == doctest::Approx(30.0f / (840.0f / 480.0f)).epsilon(0.05)); // ~17 s at x1
	const float food0 = g.food, fuel0 = g.fuel;
	const int ammo0 = g.ammo;
	const int surv = static_cast<int>(g.survivors.size());
	evs = run_to(g, 10.0f * 60.0f + 1.0f);
	const GameEvent *del = find(evs, GameEvent::SupplyDelivered);
	REQUIRE(del != nullptr);
	CHECK(del->f == doctest::Approx(SUPPLY_FOOD_PER_SURVIVOR * static_cast<float>(surv)));
	CHECK(del->a == SUPPLY_AMMO);
	CHECK(del->g == doctest::Approx(SUPPLY_FUEL));
	CHECK(g.ammo == ammo0 + SUPPLY_AMMO);
	CHECK(g.fuel == doctest::Approx(fuel0 + SUPPLY_FUEL).epsilon(0.01));
	CHECK(g.food == doctest::Approx(food0 + del->f).epsilon(0.01));
	CHECK(g.supply_flight().phase == 2); // on the ground
	// Ground 20 s + outbound 20 s, then quiet (11:10).
	evs = run_to(g, 11.0f * 60.0f);
	CHECK(g.supply_flight().phase == 3);
	evs = run_to(g, 11.0f * 60.0f + 12.0f);
	CHECK(g.supply_flight().phase == 0);
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		CHECK(std::string(n.kind) != "helicopter");
	}
	CHECK(count(evs, GameEvent::SupplyDelivered) == 0);
	CHECK(g.supply_eta_hours() == doctest::Approx((1440.0f - g.clock.minutes + 600.0f) / 60.0f));
	// Next day again, once.
	int delivered = 0;
	for (int i = 0; i < 30 * 720 && !(g.clock.day == 2 && g.clock.minutes > 11.5f * 60.0f); ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		for (const GameEvent &e : g.events) {
			if (e.type == GameEvent::SupplyDelivered) {
				++delivered;
				CHECK(e.a == SUPPLY_AMMO + SUPPLY_AMMO_PER_DAY); // balance pass 4: day 2 brings more
				CHECK(e.g == doctest::Approx(SUPPLY_FUEL + SUPPLY_FUEL_PER_DAY)); // balance pass 6: fuel too
			}
		}
		g.events.clear();
	}
	CHECK(delivered == 1);
}

TEST_CASE("supply: storage caps, the flight path and the noise window length") {
	Game g;
	g.new_game(7);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	g.ammo = g.ammo_cap() - 100;
	g.fuel = g.fuel_cap();
	g.food = g.food_cap() - 2.0f;
	std::vector<GameEvent> evs = run_to(g, 9.0f * 60.0f + 20.0f);
	// Count the loud window: substeps with the helicopter as a noise source.
	int loud = 0;
	for (int i = 0; i < 30 * 120; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		for (const NoiseSourceInfo &n : g.noise_sources()) {
			loud += std::string(n.kind) == "helicopter" ? 1 : 0;
		}
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	CHECK(loud == doctest::Approx(60.0f * 30.0f).epsilon(0.01));
	const GameEvent *del = find(evs, GameEvent::SupplyDelivered);
	REQUIRE(del != nullptr);
	CHECK(del->a == 100);
	CHECK(del->g == doctest::Approx(0.0f));
	CHECK(del->f > 1.9f); // the room left: 2 minus what was eaten since
	CHECK(del->f < 3.0f);
	CHECK(g.food <= g.food_cap() + 1e-3f);
	CHECK(g.ammo == g.ammo_cap());
	// Entry on a map edge.
	const Vec2 e = g.supply_entry();
	const float mw = MAP_W * CELL, mh = MAP_H * CELL;
	CHECK((e.x == 0.0f || e.y == 0.0f || e.x == doctest::Approx(mw) || e.y == doctest::Approx(mh)));
}

TEST_CASE("supply: landing on the helipad, the landing zone, or a crate on the post") {
	Game g;
	g.new_game(42);
	bool pad = true, crate = true;
	const Vec2 lz = g.supply_landing(&pad, &crate);
	CHECK_FALSE(pad);
	CHECK_FALSE(crate);
	// A free 3x3 of open ground within 20 cells of the post.
	const int cx = static_cast<int>(lz.x / CELL), cy = static_cast<int>(lz.y / CELL);
	for (int oy = -1; oy <= 1; ++oy) {
		for (int ox = -1; ox <= 1; ++ox) {
			const CellPos c{ cx + ox, cy + oy };
			REQUIRE(g.in_bounds(c));
			CHECK(g.structure_at(c) == nullptr);
			const Terrain t = g.terrain.at(c.x, c.y);
			CHECK((t == Terrain::Grass || t == Terrain::Sand || t == Terrain::Road));
		}
	}
	const CellPos cp = g.command_post_cell();
	const float dx = lz.x - (cp.x + 1) * CELL, dy = lz.y - (cp.y + 1) * CELL;
	CHECK(std::sqrt(dx * dx + dy * dy) <= SUPPLY_ZONE_RANGE * CELL + 0.01f);
	// Building on it moves the zone.
	g.materials = 5000;
	REQUIRE(g.place("tent", { cx - 1, cy - 1 }, 0));
	const Vec2 lz2 = g.supply_landing();
	CHECK((lz2.x != lz.x || lz2.y != lz.y));

	// No open ground near the post at all: a crate on the post.
	Game c;
	c.new_game(42);
	const CellPos p = c.command_post_cell();
	for (int y = p.y - 25; y <= p.y + 25; ++y) {
		for (int x = p.x - 25; x <= p.x + 25; ++x) {
			if (c.in_bounds({ x, y }) && c.structure_at({ x, y }) == nullptr) {
				c.terrain.cells[static_cast<size_t>(c.cell_index({ x, y }))] = Terrain::Forest;
			}
		}
	}
	++c.structures_version; // terrain edits carry no version; nudge the cache
	const Vec2 drop = c.supply_landing(&pad, &crate);
	CHECK(crate);
	CHECK_FALSE(pad);
	CHECK(drop.x == doctest::Approx((p.x + 1) * CELL));
	CHECK(drop.y == doctest::Approx((p.y + 1) * CELL));

	// Bunker: the roof helipad.
	Game b;
	start_hq(b);
	run(b, day_hours(6.2f));
	REQUIRE(b.hq_stage() == 2);
	const Vec2 roof = b.supply_landing(&pad, &crate);
	CHECK(pad);
	CHECK_FALSE(crate);
	const Structure &s = cp_struct(b);
	CHECK(roof.x == doctest::Approx(s.center().x));
	CHECK(roof.y == doctest::Approx(s.center().y));
	// Roof pad: the tail points south-east, away from the antenna mast at the north-west corner.
	float roof_yaw = 0.0f;
	b.supply_landing(nullptr, nullptr, &roof_yaw);
	const Vec2 nose = yaw_dir(roof_yaw);
	CHECK(nose.x < -0.5f);
	CHECK(nose.y < -0.5f);
}

TEST_CASE("supply: landing zone heading keeps the 9 m tail clear of structures") {
	// The tail of the airframe reaches ~9 m behind the landing point: whatever is built around
	// the post, the strip behind the chosen heading holds no structure for SUPPLY_ZONE_TAIL cells.
	Game g;
	g.new_game(42);
	g.materials = 50000;
	auto tail_clear = [&](const Game &gm) {
		float yaw = 0.0f;
		bool pad = false, crate = false;
		const Vec2 lz = gm.supply_landing(&pad, &crate, &yaw);
		if (pad || crate) {
			return true;
		}
		const Vec2 n = yaw_dir(yaw); // tail = -n
		for (float d = 0.0f; d <= SUPPLY_ZONE_TAIL * CELL; d += 0.5f) {
			for (const float o : { -2.0f, -1.0f, 0.0f, 1.0f, 2.0f }) {
				const float px = lz.x - n.x * d - n.y * o, py = lz.y - n.y * d + n.x * o;
				const CellPos c{ static_cast<int>(std::floor(px / CELL)), static_cast<int>(std::floor(py / CELL)) };
				if (!gm.in_bounds(c) || gm.structure_at(c) != nullptr) {
					return false;
				}
			}
		}
		// Rotor disc (r 4.9 m) all round: no structure within SUPPLY_ZONE_CLEAR cells.
		const int cx = static_cast<int>(lz.x / CELL), cy = static_cast<int>(lz.y / CELL);
		for (int oy = -SUPPLY_ZONE_CLEAR; oy <= SUPPLY_ZONE_CLEAR; ++oy) {
			for (int ox = -SUPPLY_ZONE_CLEAR; ox <= SUPPLY_ZONE_CLEAR; ++ox) {
				if (gm.structure_at({ cx + ox, cy + oy }) != nullptr) {
					return false;
				}
			}
		}
		return true;
	};
	CHECK(tail_clear(g));
	// Ring the first landing zone with barracks/tents 4 cells out on three sides: the zone either
	// moves or turns its tail to the open side, never over a roof.
	const Vec2 lz = g.supply_landing();
	const int cx = static_cast<int>(lz.x / CELL), cy = static_cast<int>(lz.y / CELL);
	int placed = 0;
	for (int k = -3; k <= 3; k += 3) {
		placed += g.place("tent", { cx + k, cy - 5 }, 0) ? 1 : 0;
		placed += g.place("tent", { cx + 4, cy + k }, 0) ? 1 : 0;
		placed += g.place("tent", { cx - 5, cy + k }, 0) ? 1 : 0;
	}
	CHECK(placed > 0);
	CHECK(tail_clear(g));
}

TEST_CASE("supply: debug_supply_now delivers at once and the 10:00 delivery still comes") {
	Game g;
	g.new_game(42);
	g.fuel = 0.0f;
	g.debug_supply_now();
	REQUIRE(find(g.events, GameEvent::SupplyDelivered) != nullptr);
	CHECK(g.fuel == doctest::Approx(SUPPLY_FUEL));
	CHECK(g.supply_flight().phase == 1);
	g.events.clear();
	g.debug_supply_now(); // during a flight: goods only
	CHECK(count(g.events, GameEvent::SupplyDelivered) == 1);
	g.events.clear();
	const std::vector<GameEvent> evs = run_to(g, 10.0f * 60.0f + 5.0f);
	CHECK(count(evs, GameEvent::SupplyDelivered) == 1); // only the 10:00 one (the debug flight landed with nothing)
}

// ---------------------------------------------------------------- self_sufficiency

TEST_CASE("self_sufficiency: field and farmhouse locked at start; irrigation needs both prerequisites") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	const CellPos f = free_spot(g, 3, 3, 5);
	PlaceCheck pc = g.can_place("field", f, 0);
	CHECK(pc.reason == "ERR_NOT_RESEARCHED");
	CHECK(pc.required == "self_sufficiency");
	CHECK(g.can_place("farmhouse", f, 0).required == "self_sufficiency");
	const int ss = research_from_id("self_sufficiency"), irr = research_from_id("irrigation");
	REQUIRE(ss >= 0);
	CHECK(std::string(research_info(ss).branch) == "economy");
	CHECK(research_info(ss).cost == 30);
	CHECK(research_info(ss).hours == doctest::Approx(4.0f));
	CHECK(std::string(research_info(ss).unlocks) == "field,farmhouse");
	CHECK(research_info(irr).prereq == static_cast<int>(Research::GroundwaterPumps));
	CHECK(research_info(irr).prereq2 == static_cast<int>(Research::SelfSufficiency));
	for (int i = 0; i < RESEARCH_COUNT; ++i) {
		CHECK(research_info(i).prereq2 < i);
	}
	// Queueing irrigation brings both prerequisites, in tree order.
	REQUIRE(g.queue_research("irrigation"));
	std::vector<int> q = g.research_queue();
	REQUIRE(q.size() == 3);
	CHECK(q[0] == static_cast<int>(Research::GroundwaterPumps));
	CHECK(q[1] == static_cast<int>(Research::SelfSufficiency));
	CHECK(q[2] == irr);
	// Dequeuing either prerequisite drops irrigation too.
	REQUIRE(g.dequeue_research("self_sufficiency"));
	CHECK(g.research_queue().size() == 1);
	CHECK(g.research_tree()[static_cast<size_t>(irr)].state == std::string("locked"));
	g.complete_research_now("groundwater_pumps");
	CHECK(g.research_tree()[static_cast<size_t>(irr)].state == std::string("locked")); // still needs self_sufficiency
	g.complete_research_now("self_sufficiency");
	CHECK(g.research_tree()[static_cast<size_t>(irr)].state == std::string("available"));
	pc = g.can_place("field", f, 0);
	CHECK(pc.valid);
	// complete_research_now pulls in both prerequisites.
	Game h;
	h.new_game(1);
	h.complete_research_now("irrigation");
	CHECK(h.research_done(Research::GroundwaterPumps));
	CHECK(h.research_done(Research::SelfSufficiency));
	CHECK(h.kind_unlocked(Kind::Field));
}

TEST_CASE("self_sufficiency: a researched tent cannot start irrigation before both prerequisites are done") {
	Game g;
	g.new_game(42);
	g.complete_research_now("groundwater_pumps");
	g.rp = 1000.0f;
	const CellPos t = free_spot(g, 2, 2, 5);
	REQUIRE(g.place("research_tent", t, 0));
	REQUIRE(g.queue_research("irrigation"));
	run(g, 1.0f);
	REQUIRE(g.active_research().size() == 1);
	CHECK(g.active_research()[0].node == static_cast<int>(Research::SelfSufficiency));
}

// ---------------------------------------------------------------- whole-wall upgrade

TEST_CASE("upgrade loop: connected through gates and wall MGs, 10 % cheaper, ordered along the wall") {
	Game g;
	g.new_game(42);
	g.complete_research_now("wall_t3");
	const CellPos cp = g.command_post_cell();
	const CellPos c0{ cp.x - 8, cp.y - 8 };
	const int n = 18;
	wall_ring(g, c0, n);
	const int walls = 4 * (n - 1);
	// A gate is its own section but comes along in the loop; a wall-mounted MG is upgraded with the wall
	// (it rises with it), so it neither breaks the section nor is skipped.
	const CellPos gate{ c0.x + 5, c0.y };
	const CellPos mg{ c0.x + n - 1, c0.y + 6 };
	REQUIRE(g.place("gate", gate, 0));
	REQUIRE(g.place("mg_nest", mg, 2));
	const CellPos start{ c0.x + 2, c0.y };
	const WallPreview sec = g.preview_upgrade_section(start, 2);
	const WallPreview p = g.preview_upgrade_loop(start, 2);
	CHECK(sec.cells.size() < p.cells.size()); // the gate is its own section
	CHECK(p.cells.size() == static_cast<size_t>(walls)); // every wall cell, the MG on the wall and the gate
	CHECK(std::find(p.cells.begin(), p.cells.end(), mg) != p.cells.end());
	CHECK(p.valid);
	CHECK(p.tier == 2);
	const int step = WALL_TIER_COST[2] - WALL_TIER_COST[1];
	const int sum = (walls - 1) * step + step * GATE_UPGRADE_MULT; // the gate costs double
	CHECK(p.cost == (sum * 9 + 9) / 10); // ceil(0.9 x sum)
	CHECK(p.cost < sum);
	// Starts at the cell and runs along the wall: consecutive cells touch (one jump over the gate/MG).
	CHECK(p.cells.front() == start);
	int jumps = 0;
	std::set<int> seen;
	for (size_t i = 0; i < p.cells.size(); ++i) {
		seen.insert(g.cell_index(p.cells[i]));
		if (i > 0) {
			const int d = std::max(std::abs(p.cells[i].x - p.cells[i - 1].x), std::abs(p.cells[i].y - p.cells[i - 1].y));
			jumps += d > 1 ? 1 : 0;
		}
	}
	CHECK(seen.size() == p.cells.size()); // no duplicates
	CHECK(jumps <= 3);
	// Order it: paid at once, queued, and the per-cell shares add up to the price (refunds).
	const int m0 = g.materials;
	CHECK(g.upgrade_loop(start, 2) == static_cast<int>(p.cells.size()));
	CHECK(g.materials == m0 - p.cost);
	CHECK(g.upgrading() == static_cast<int>(p.cells.size()));
	int paid = 0;
	for (int idx : g.upgrade_queue()) {
		paid += g.structures[static_cast<size_t>(idx)].upgrade_paid;
	}
	CHECK(paid == p.cost);
	CHECK(g.structure_at(p.cells.front())->upgrade_to == 2);
	CHECK(g.upgrade_queue().front() == g.struct_at[static_cast<size_t>(g.cell_index(start))]);
	// Already queued: nothing more at tier 2; tier 3 is a new order for every cell (filter by tier).
	CHECK(g.preview_upgrade_loop(start, 2).cells.empty());
	CHECK_FALSE(g.preview_upgrade_loop(start, 2).valid);
	// A removed queued cell refunds its discounted share.
	const int share = g.structure_at(p.cells.back())->upgrade_paid;
	g.materials = 100; // below the cap, so the refund is not cut
	REQUIRE(g.demolish(p.cells.back()));
	CHECK(g.materials == 100 + share + WALL_TIER_COST[1] / 2);
}

TEST_CASE("upgrade loop: tier filter, research and materials, cap 4096") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	const CellPos c0{ cp.x - 6, cp.y - 6 };
	wall_ring(g, c0, 14);
	CHECK(g.preview_upgrade_loop(c0, 3).reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("wall_t3");
	// Two cells are tier 2 already: a loop to 2 skips them, a loop to 3 takes them at their difference.
	for (const CellPos c : { CellPos{ c0.x + 3, c0.y }, CellPos{ c0.x + 4, c0.y } }) {
		Structure &w = g.structures[static_cast<size_t>(g.struct_at[static_cast<size_t>(g.cell_index(c))])];
		w.tier = 2;
		w.max_hp = w.hp = WALL_TIER_HP[2];
	}
	const int walls = 4 * 13;
	const WallPreview p2 = g.preview_upgrade_loop(c0, 2);
	CHECK(p2.cells.size() == static_cast<size_t>(walls - 2));
	const WallPreview p3 = g.preview_upgrade_loop(c0, 3);
	CHECK(p3.cells.size() == static_cast<size_t>(walls));
	const int sum3 = (walls - 2) * (WALL_TIER_COST[3] - WALL_TIER_COST[1]) + 2 * (WALL_TIER_COST[3] - WALL_TIER_COST[2]);
	CHECK(p3.cost == (sum3 * 9 + 9) / 10);
	// Best researched by default.
	CHECK(g.preview_upgrade_loop(c0, -1).tier == 3);
	g.materials = p3.cost - 1;
	CHECK(g.preview_upgrade_loop(c0, 3).reason == "ERR_NO_MATERIALS");
	CHECK(g.upgrade_loop(c0, 3) == 0);
	// Not a wall: nothing.
	CHECK(g.preview_upgrade_loop({ cp.x + 30, cp.y + 30 }, 3).cells.empty());

	// Cap: a solid block of 70 x 70 wall cells.
	Game big;
	big.new_game(42);
	big.complete_research_now("wall_t2");
	big.materials = 10000000;
	const CellPos b0{ 20, 20 };
	for (int y = b0.y; y < b0.y + 70; ++y) {
		for (int x = b0.x; x < b0.x + 70; ++x) {
			REQUIRE(big.structure_at({ x, y }) == nullptr);
			big.terrain.cells[static_cast<size_t>(big.cell_index({ x, y }))] = Terrain::Grass;
		}
	}
	int built = 0;
	for (int y = 0; y < 70; ++y) {
		built += big.build_wall_line({ b0.x, b0.y + y }, { b0.x + 69, b0.y + y }, 1);
	}
	REQUIRE(built > UPGRADE_LOOP_MAX);
	const WallPreview pb = big.preview_upgrade_loop({ b0.x + 1, b0.y + 1 }, 2);
	CHECK(pb.cells.size() == static_cast<size_t>(UPGRADE_LOOP_MAX));
	// The scratch buffer is clean again: a second call gives the same result.
	CHECK(big.preview_upgrade_loop({ b0.x + 1, b0.y + 1 }, 2).cells.size() == pb.cells.size());
	CHECK(big.preview_upgrade_section({ b0.x + 1, b0.y + 1 }, 2).cells.size() == static_cast<size_t>(UPGRADE_SECTION_MAX));
}

// ---------------------------------------------------------------- bodies

TEST_CASE("bodies: a kill leaves a body and a decal; lifetime 30-60 s, sinking at the end, decal 120 s") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	const Vec2 at = cell_center(cp.x + 30, cp.y + 30);
	const int z = g.horde.spawn(at.x, at.y, 1.0f, 12345u);
	g.horde.heading[static_cast<size_t>(z)] = 1.0f;
	g.horde.kill(z);
	g.step(1.0f / 30.0f);
	REQUIRE(g.body_count() == 1);
	CHECK(g.decal_count() == 1);
	const Body &b = g.bodies()[0];
	CHECK(b.x == doctest::Approx(at.x));
	CHECK(b.y == doctest::Approx(at.y));
	CHECK(b.yaw == doctest::Approx(1.0f));
	CHECK(b.look == 12345u);
	CHECK(b.life >= BODY_LIFE_MIN);
	CHECK(b.life <= BODY_LIFE_MAX);
	CHECK(b.sink() == doctest::Approx(0.0f));
	// Paused: nothing ages.
	const float t0 = b.t;
	g.step(0.0f);
	CHECK(b.t == doctest::Approx(t0));
	// Time scale: step() takes scaled seconds, so x3 ages three times as fast per real second.
	g.step(1.0f);
	CHECK(b.t == doctest::Approx(t0 + 1.0f).epsilon(0.001));
	run(g, b.life - b.t - BODY_SINK_S * 0.5f, false);
	CHECK(b.active);
	CHECK(b.sink() == doctest::Approx(0.5f).epsilon(0.05));
	run(g, BODY_SINK_S, false);
	CHECK_FALSE(b.active);
	CHECK(g.body_count() == 0);
	CHECK(g.decal_count() == 1);
	CHECK(g.decals()[0].alpha() > 0.0f);
	run(g, DECAL_LIFE - BODY_LIFE_MIN + 1.0f, false);
	CHECK(g.decal_count() == 0);
}

TEST_CASE("bodies: ring buffers reuse the oldest; lifetimes vary; MG kills leave bodies") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	const Vec2 at = cell_center(cp.x + 40, cp.y);
	// In batches of 50: spawn all, kill all, step (a killed slot is reused by the next spawn, so the
	// kills of a batch must be drained before the next batch spawns).
	for (int batch = 0; batch < (BODY_MAX + 100) / 50; ++batch) {
		std::vector<int> zs;
		for (int i = 0; i < 50; ++i) {
			zs.push_back(g.horde.spawn(at.x, at.y, 1.0f, static_cast<uint32_t>(batch * 50 + i)));
		}
		for (int z : zs) {
			g.horde.kill(z);
		}
		g.step(1.0f / 30.0f);
	}
	CHECK(g.bodies().size() == static_cast<size_t>(BODY_MAX));
	CHECK(g.decals().size() == static_cast<size_t>(DECAL_MAX));
	CHECK(g.body_count() == BODY_MAX);
	// The first 100 slots hold the newest bodies (looks 600..699).
	for (int i = 0; i < 100; ++i) {
		CHECK(g.bodies()[static_cast<size_t>(i)].look == static_cast<uint32_t>(BODY_MAX + i));
	}
	CHECK(g.bodies()[100].look == 100u);
	float lo = 1e9f, hi = 0.0f;
	for (const Body &b : g.bodies()) {
		lo = std::min(lo, b.life);
		hi = std::max(hi, b.life);
	}
	CHECK(lo >= BODY_LIFE_MIN);
	CHECK(hi <= BODY_LIFE_MAX);
	CHECK(hi - lo > 20.0f);

	// MG kills: a manned tower and walkers in front of it.
	Game m;
	m.new_game(42);
	m.materials = 5000;
	const CellPos mc = m.command_post_cell();
	const CellPos t{ mc.x + 4, mc.y };
	REQUIRE(m.place("mg_nest", t, 2)); // facing east
	m.ensure_jobs();
	for (int i = 0; i < 10; ++i) {
		const Vec2 p = cell_center(t.x + 8 + i % 3, t.y - 1 + i / 4);
		m.horde.spawn(p.x, p.y, 1.0f, static_cast<uint32_t>(100 + i));
	}
	run(m, 20.0f, false);
	CHECK(m.zombies_killed > 0);
	CHECK(m.body_count() == m.zombies_killed);
}

// ---------------------------------------------------------------- hostile input

TEST_CASE("hostile input: HQ anchors, loop cells and tiers, debug supply") {
	const int EXT[] = { INT_MIN, INT_MIN + 1, -1000000, -5, -1, 0, 1, MAP_W - 3, MAP_W - 1, MAP_W, 1000000, INT_MAX - 1, INT_MAX };
	Game g;
	g.new_game(7);
	g.materials = 100000;
	g.complete_research_now("hq_bunker");
	g.complete_research_now("wall_t7");
	for (int x : EXT) {
		for (int y : EXT) {
			const CellPos c{ x, y };
			const Game::HqPreview p = g.preview_hq(c);
			CHECK((p.cells.empty() || p.cells.size() == 16));
			if (!g.in_bounds(c)) {
				CHECK_FALSE(g.upgrade_hq(c));
			}
			for (int t : { INT_MIN, -1, 0, 1, 3, 7, 8, INT_MAX }) {
				const WallPreview w = g.preview_upgrade_loop(c, t);
				CHECK(w.tier >= 1);
				CHECK(w.tier <= WALL_TIERS);
				CHECK(g.upgrade_loop(c, t) == 0); // no walls anywhere
			}
		}
	}
	CHECK(g.hq_stage() == 0);
	for (int i = 0; i < 100; ++i) {
		g.debug_supply_now();
	}
	CHECK(g.ammo <= g.ammo_cap());
	CHECK(g.fuel <= g.fuel_cap() + 1e-3f);
	CHECK(g.food <= g.food_cap() + 1e-3f);
	// After game over nothing more.
	g.damage_structure(cp_index(g), 1e9f);
	REQUIRE(g.game_over);
	const int ammo = g.ammo;
	g.debug_supply_now();
	CHECK(g.ammo == ammo);
	CHECK(g.preview_hq(g.command_post_cell()).reason == "ERR_GAME_OVER");
	// NaN / huge steps keep bodies sane.
	Game b;
	b.new_game(3);
	const int z = b.horde.spawn(10.0f, 10.0f, 1.0f, 1u);
	b.horde.kill(z);
	b.step(std::numeric_limits<float>::quiet_NaN());
	b.step(1e30f);
	CHECK(b.body_count() <= 1);
}

// ---------------------------------------------------------------- review fixes (DevPiet)

TEST_CASE("hq review: bunker occupants are not stuck when only the west/north sides are open") {
	// The bunker centre is 2 cells from its south/east edges but 3 from its west/north edges: a
	// survivor heading for (or leaving) the bunker must still find the open sides.
	Game g;
	const CellPos a = start_hq(g);
	g.set_auto_repair(false);
	run(g, day_hours(6.2f));
	REQUIRE(g.hq_stage() == 2);
	g.materials = 100000;
	// An L of walls hugging the south and east sides (one cell gap-free, corners included).
	REQUIRE(g.build_wall_line({ a.x - 1, a.y + 4 }, { a.x + 4, a.y + 4 }, 1) == 6);
	REQUIRE(g.build_wall_line({ a.x + 4, a.y - 1 }, { a.x + 4, a.y + 3 }, 1) == 5);
	g.rp = 1000.0f;
	REQUIRE(g.queue_research("mg_drill"));
	REQUIRE(g.queue_research("large_storage"));
	run(g, 30.0f);
	int researchers = 0;
	for (const Survivor &sv : g.survivors) {
		if (sv.cat == JobCat::Research) {
			++researchers;
			CHECK_FALSE(sv.stuck);
			CHECK(sv.at_job);
		}
	}
	CHECK(researchers == HQ_RESEARCH_SLOTS);
	// At night the others sleep in the bunker (no tents): inside, not stuck at the wall.
	g.skip_to_night();
	run(g, 40.0f);
	for (const Survivor &sv : g.survivors) {
		CHECK_FALSE(sv.stuck);
		CHECK(sv.inside);
	}
}

TEST_CASE("supply review: touchdown (and the goods) never come before 10:00") {
	for (const uint64_t seed : { 42ull, 7ull, 3ull }) {
		Game g;
		g.new_game(seed);
		g.set_auto_repair(false);
		run_to(g, 9.0f * 60.0f);
		float at = -1.0f;
		int loud = 0;
		for (int i = 0; i < 30 * 200 && g.clock.minutes < 11.5f * 60.0f; ++i) {
			g.step(1.0f / 30.0f);
			g.horde.clear();
			loud += g.supply_flight().phase > 0 ? 1 : 0;
			if (at < 0.0f && find(g.events, GameEvent::SupplyDelivered)) {
				at = g.clock.minutes;
			}
			g.events.clear();
		}
		CHECK(at >= SUPPLY_TOUCHDOWN_MIN - 1e-3f);
		CHECK(at < SUPPLY_TOUCHDOWN_MIN + 840.0f / 480.0f / 30.0f + 1e-3f); // within one substep after
		CHECK(loud == doctest::Approx(60.0f * 30.0f).epsilon(0.002)); // 1800 substeps, +-3
	}
	// Started late (the clock jumped into the window): still lands at 10:00, already part way in.
	Game l;
	l.new_game(42);
	l.clock.minutes = 9.0f * 60.0f + 50.0f;
	l.step(1.0f / 30.0f);
	REQUIRE(l.supply_flight().phase == 1);
	CHECK(l.supply_flight().t == doctest::Approx((50.0f - 25.0f + 840.0f / 480.0f / 30.0f) / (840.0f / 480.0f)).epsilon(0.01));
	float at = -1.0f;
	for (int i = 0; i < 30 * 30 && at < 0.0f; ++i) {
		l.step(1.0f / 30.0f);
		l.horde.clear();
		if (find(l.events, GameEvent::SupplyDelivered)) {
			at = l.clock.minutes;
		}
		l.events.clear();
	}
	CHECK(at >= SUPPLY_TOUCHDOWN_MIN - 1e-3f);
	CHECK(at < SUPPLY_TOUCHDOWN_MIN + 840.0f / 480.0f / 30.0f + 1e-3f);
}

TEST_CASE("supply: phase names and delivered_today (get_state.supply.phase / delivered_today)") {
	Game g;
	g.new_game(42);
	g.set_auto_repair(false);
	CHECK(std::string(g.supply_phase_name()) == "idle");
	CHECK_FALSE(g.supply_delivered_today());
	{
		Game d;
		d.new_game(42);
		d.debug_supply_now(); // a show flight: inbound, but not the daily delivery
		CHECK(std::string(d.supply_phase_name()) == "inbound");
		run(d, 30.0f);
		CHECK(std::string(d.supply_phase_name()) == "landed");
		CHECK_FALSE(d.supply_delivered_today());
	}
	run_to(g, 9.0f * 60.0f);
	CHECK(std::string(g.supply_phase_name()) == "idle");
	run_to(g, 9.0f * 60.0f + 40.0f);
	CHECK(std::string(g.supply_phase_name()) == "inbound");
	CHECK_FALSE(g.supply_delivered_today());
	run_to(g, 10.0f * 60.0f + 1.0f);
	CHECK(std::string(g.supply_phase_name()) == "landed");
	CHECK(g.supply_delivered_today());
	run_to(g, 10.0f * 60.0f + 40.0f);
	CHECK(std::string(g.supply_phase_name()) == "outbound");
	run_to(g, 11.0f * 60.0f + 15.0f);
	CHECK(std::string(g.supply_phase_name()) == "idle");
	CHECK(g.supply_delivered_today());
	// Next day: false again until 10:00.
	for (int i = 0; i < 30 * 720 && g.clock.day == 1; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
	}
	REQUIRE(g.clock.day == 2);
	CHECK_FALSE(g.supply_delivered_today());
	run_to(g, 10.0f * 60.0f + 1.0f);
	CHECK(g.supply_delivered_today());
}
