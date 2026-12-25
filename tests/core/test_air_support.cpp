// Air support (docs/ARCHITECTURE.md "Air support: decoy drop and bomb run"): the heli_payload research
// gate, CP cost, one scout flight at a time + cooldown, bombs refused near the base, bomb kills, the
// decoy pulling a group away from the base and letting it go after DECOY_S, hostile input.
#include "doctest.h"

#include <cmath>
#include <limits>
#include <string>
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

const GameEvent *find(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	for (const GameEvent &e : evs) {
		if (e.type == t) {
			return &e;
		}
	}
	return nullptr;
}

// Open grass east of the post (the tests drop out there), no trees, no water.
Vec2 setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	g.terrain.plant = CoalPlant(); // a bare range: no coal plant garrison next to it
	const CellPos cp = g.command_post_cell();
	for (int y = cp.y - 40; y <= cp.y + 40; ++y) {
		for (int x = cp.x - 10; x <= std::min(g.terrain.w - 1, cp.x + 140); ++x) {
			if (!g.terrain.in_bounds(x, y) || g.struct_at[static_cast<size_t>(g.cell_index({ x, y }))] >= 0) {
				continue;
			}
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Grass;
			g.terrain.bridge[static_cast<size_t>(g.terrain.idx(x, y))] = 0;
			g.terrain.clear_trees(x, y);
		}
	}
	g.rebuild_flow();
	g.set_auto_repair(false);
	g.events.clear();
	return Vec2{ (static_cast<float>(cp.x) + 1.0f) * CELL, (static_cast<float>(cp.y) + 1.0f) * CELL };
}

void ready(Game &g) {
	g.complete_research_now("heli_payload");
	g.cp = 500.0f;
}

const Lure *decoy(const Game &g) {
	for (const Lure &l : g.lures()) {
		if (l.decoy) {
			return &l;
		}
	}
	return nullptr;
}

float mean_dist(const Game &g, const std::vector<int> &ids, float x, float y) {
	float s = 0.0f;
	int n = 0;
	for (const int i : ids) {
		if (g.horde.alive[static_cast<size_t>(i)]) {
			s += std::hypot(g.horde.x[static_cast<size_t>(i)] - x, g.horde.y[static_cast<size_t>(i)] - y);
			++n;
		}
	}
	return n > 0 ? s / static_cast<float>(n) : 0.0f;
}

} // namespace

TEST_CASE("air support: heli_payload research node (intel, after drones)") {
	const int n = research_from_id("heli_payload");
	REQUIRE(n == static_cast<int>(Research::HeliPayload));
	CHECK(std::string(research_info(n).branch) == "intel");
	CHECK(research_info(n).prereq == research_from_id("drones"));
	CHECK(research_info(n).cost == 45);
	CHECK(research_info(n).hours == doctest::Approx(4.0f));
	CHECK(std::string(research_info(n).unlocks) == "lure_drop,bomb_run");
}

TEST_CASE("air support: research gate and CP cost") {
	Game g;
	const Vec2 base = setup(g);
	const float x = base.x + 150.0f, y = base.y;
	g.cp = 500.0f;
	AirCheck c = g.can_air_support("lure_drop", x, y);
	CHECK_FALSE(c.ok);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.cost == AIR_LURE_CP);
	CHECK_FALSE(g.air_support("lure_drop", x, y));
	CHECK(g.cp == doctest::Approx(500.0f));

	g.complete_research_now("heli_payload");
	g.cp = 29.0f;
	c = g.can_air_support("lure_drop", x, y);
	CHECK(c.reason == "ERR_NO_CP");
	CHECK(g.can_air_support("bomb_run", x, y).cost == AIR_BOMB_CP);
	g.cp = 30.0f;
	c = g.can_air_support("lure_drop", x, y);
	CHECK(c.ok);
	// ETA: straight in from the nearest map edge at SCOUT_SPEED.
	const Vec2 e = g.air_entry(x, y);
	CHECK(c.eta == doctest::Approx(std::hypot(x - e.x, y - e.y) / SCOUT_SPEED));
	CHECK(g.air_support("lure_drop", x, y));
	CHECK(g.cp == doctest::Approx(0.0f));
	const auto evs = run(g, 0.1f);
	const GameEvent *in = find(evs, GameEvent::AirSupportInbound);
	REQUIRE(in != nullptr);
	CHECK(in->key == "lure_drop");
	CHECK(in->f == doctest::Approx(c.eta));
	const ScoutFlight &f = g.scout_flight();
	CHECK(f.phase == 1);
	CHECK(f.kind == AirKind::Lure);
	CHECK(f.alt == doctest::Approx(SUPPLY_CRUISE_ALT));
}

TEST_CASE("air support: one flight at a time, then a cooldown") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 150.0f, y = base.y + 20.0f;
	REQUIRE(g.air_support("lure_drop", x, y));
	CHECK(g.can_air_support("bomb_run", x, y).reason == "ERR_FLIGHT_BUSY");
	CHECK_FALSE(g.air_support("lure_drop", x, y));
	// Flies in, drops, flies out to the same edge point.
	const Vec2 e = g.air_entry(x, y);
	bool over = false;
	float closest = 1e9f;
	for (int i = 0; i < 60 * 30 && g.scout_flight().phase > 0; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		over = over || g.scout_flight().phase == 2;
		closest = std::min(closest, std::hypot(g.scout_flight().x - x, g.scout_flight().y - y));
	}
	CHECK(over);
	CHECK(closest < 0.5f);
	CHECK(g.scout_flight().phase == 0);
	CHECK(g.air_support_cooldown() == doctest::Approx(AIR_COOLDOWN_S).epsilon(0.01));
	CHECK(g.can_air_support("lure_drop", x, y).reason == "ERR_FLIGHT_BUSY");
	run(g, AIR_COOLDOWN_S - 1.0f);
	CHECK(g.can_air_support("lure_drop", x, y).reason == "ERR_FLIGHT_BUSY");
	run(g, 1.5f);
	CHECK(g.air_support_cooldown() == doctest::Approx(0.0f));
	CHECK(g.can_air_support("bomb_run", x, y).ok);
	CHECK(e.x == doctest::Approx(static_cast<float>(g.terrain.w) * CELL)); // east of the post: east edge
}

TEST_CASE("air support: no bombs near the base, decoys only from 80 m") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + BOMB_MIN_BASE_M - 5.0f, y = base.y;
	const AirCheck c = g.can_air_support("bomb_run", x, y);
	CHECK_FALSE(c.ok);
	CHECK(c.reason == "ERR_TOO_CLOSE_TO_BASE");
	CHECK_FALSE(g.air_support("bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(500.0f));
	CHECK(g.scout_flight().phase == 0);
	CHECK(g.can_air_support("bomb_run", base.x + BOMB_MIN_BASE_M + 5.0f, y).ok);
	const AirCheck d = g.can_air_support("lure_drop", x, y); // 55 m: a decoy would park the dead at the wall
	CHECK_FALSE(d.ok);
	CHECK(d.reason == "ERR_DECOY_TOO_CLOSE");
	CHECK(g.can_air_support("lure_drop", base.x + DECOY_MIN_BASE_M + 5.0f, y).ok);
}

TEST_CASE("air support: a bomb run kills walkers in the radius and counts the kills") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 150.0f, y = base.y;
	// 20 standing walkers within 8 m of the target (dead), 5 at 40 m (untouched).
	std::vector<int> near, far;
	for (int i = 0; i < 20; ++i) {
		const float a = static_cast<float>(i) * 0.9f, r = 1.0f + static_cast<float>(i % 7);
		near.push_back(g.horde.spawn(x + std::cos(a) * r, y + std::sin(a) * r, 0.0f, 11u + static_cast<uint32_t>(i)));
	}
	for (int i = 0; i < 5; ++i) {
		far.push_back(g.horde.spawn(x - 40.0f, y + static_cast<float>(i) * 3.0f - 6.0f, 0.0f, 99u + static_cast<uint32_t>(i)));
	}
	const int killed0 = g.zombies_killed, rating_kills0 = g.rating_kills();
	REQUIRE(g.air_support("bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(500.0f - AIR_BOMB_CP));
	// A wall built while the scout is inbound (the order check would refuse it beforehand: see
	// ERR_BOMB_HITS_OWN) takes damage: the blast does not spare own structures. The scout comes from
	// the east edge, so the first bomb falls BOMB_SPACING_M / 2 east of the target; the wall cell holds
	// that point, its centre well inside BOMB_STRUCT_R.
	const Vec2 b1{ x + BOMB_SPACING_M * 0.5f, y };
	REQUIRE(g.air_entry(x, y).x == doctest::Approx(static_cast<float>(g.terrain.w) * CELL));
	const CellPos wc{ static_cast<int>(b1.x / CELL), static_cast<int>(b1.y / CELL) };
	const Vec2 wcc = cell_center(wc.x, wc.y);
	REQUIRE(std::hypot(wcc.x - b1.x, wcc.y - b1.y) < CELL); // ~1.4 m at most, far inside the 8 m
	REQUIRE(g.place("wall", wc, 0));
	const int32_t wi = g.struct_at[static_cast<size_t>(g.cell_index(wc))];
	REQUIRE(wi >= 0);
	const float wall_hp = g.structures[static_cast<size_t>(wi)].hp;
	std::vector<GameEvent> evs;
	for (int i = 0; i < 60 * 30 && g.scout_flight().phase > 0; ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	int blasts = 0;
	for (const GameEvent &e : evs) {
		blasts += e.type == GameEvent::BombBlast ? 1 : 0;
	}
	CHECK(blasts == 2);
	const GameEvent *done = find(evs, GameEvent::BombRunDone);
	REQUIRE(done != nullptr);
	CHECK(done->a >= 20);
	for (const int i : near) {
		CHECK_FALSE(g.horde.alive[static_cast<size_t>(i)]);
	}
	for (const int i : far) {
		CHECK(g.horde.alive[static_cast<size_t>(i)]);
	}
	CHECK(g.zombies_killed - killed0 == done->a);
	CHECK(g.rating_kills() - rating_kills0 == done->a);
	CHECK(g.structures[static_cast<size_t>(wi)].hp < wall_hp);
	// Survivors of the run are held at the site for BOMB_LURE_S (a short lure, not a decoy).
	bool site = false;
	for (const Lure &l : g.lures()) {
		site = site || (!l.decoy && std::hypot(l.x - x, l.y - y) < 0.1f);
	}
	CHECK(site);
}

TEST_CASE("air support: a decoy pulls a group away from the base, then lets it go") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float dx = base.x + 240.0f, dy = base.y;
	// 30 walkers 90 m from the decoy, 150 m from the base (nearer the decoy: they may be pulled).
	std::vector<int> ids;
	for (int i = 0; i < 30; ++i) {
		const float a = static_cast<float>(i) * 2.4f, r = 1.0f + static_cast<float>(i % 6);
		ids.push_back(g.horde.spawn(dx - 90.0f + std::cos(a) * r, dy + std::sin(a) * r, 1.0f, 300u + static_cast<uint32_t>(i)));
	}
	const float to_decoy0 = mean_dist(g, ids, dx, dy), to_base0 = mean_dist(g, ids, base.x, base.y);
	REQUIRE(g.air_support("lure_drop", dx, dy));
	std::vector<GameEvent> evs = run(g, 10.0f);
	const GameEvent *dropped = find(evs, GameEvent::DecoyDropped);
	REQUIRE(dropped != nullptr);
	CHECK(dropped->f == doctest::Approx(dx));
	const Lure *d = decoy(g);
	REQUIRE(d != nullptr);
	CHECK(d->members == 30);
	REQUIRE(d->slot >= 0);
	const int slot = d->slot;
	CHECK(g.roam_lure(slot) == d->id);
	bool contact = false;
	for (const Contact &c : g.contacts()) {
		contact = contact || c.source == ContactSource::Decoy;
	}
	CHECK(contact);
	run(g, 50.0f); // 60 s after the order
	const float to_decoy = mean_dist(g, ids, dx, dy), to_base = mean_dist(g, ids, base.x, base.y);
	CHECK(to_decoy < to_decoy0 - 60.0f);
	CHECK(to_decoy < DECOY_SPREAD_M + 10.0f);
	CHECK(to_base > to_base0 + 60.0f);
	for (const int i : ids) {
		CHECK(g.horde.roam[static_cast<size_t>(i)] == slot + 1);
	}
	// Quiet after DECOY_S: gone, and the group roams on (its next waypoint is not the decoy).
	REQUIRE(decoy(g) != nullptr);
	const float left = decoy(g)->t_left;
	run(g, left + 0.5f);
	CHECK(decoy(g) == nullptr);
	CHECK(g.roam_lure(slot) == 0);
	const Vec2 next = g.roam_target(slot);
	CHECK(std::hypot(next.x - dx, next.y - dy) > 1.0f);
	CHECK(std::hypot(next.x - base.x, next.y - base.y) > 50.0f);
	std::vector<float> px, py;
	for (const int i : ids) {
		px.push_back(g.horde.x[static_cast<size_t>(i)]);
		py.push_back(g.horde.y[static_cast<size_t>(i)]);
	}
	run(g, 90.0f);
	float moved = 0.0f;
	for (size_t k = 0; k < ids.size(); ++k) {
		moved += std::hypot(g.horde.x[static_cast<size_t>(ids[k])] - px[k], g.horde.y[static_cast<size_t>(ids[k])] - py[k]);
	}
	CHECK(moved / static_cast<float>(ids.size()) > 20.0f); // walking a new route, no longer standing at the decoy
}

TEST_CASE("air support: walkers that come within the pull radius later join; dusk does not take them") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	// The walker below stands 156 m from the base (beyond LURE_SIEGE_M, inside ROAM_JOIN_RADIUS) and
	// 100 m from the decoy (nearer the decoy than the base, so it may be pulled).
	const float dx = base.x + 120.0f, dy = base.y;
	REQUIRE(g.air_support("lure_drop", dx, dy));
	run(g, 10.0f);
	REQUIRE(decoy(g) != nullptr);
	CHECK(decoy(g)->members == 0);
	// One walker steps inside the pull radius: it joins within LURE_SCAN_S.
	const int w = g.horde.spawn(dx, dy + 100.0f, 1.0f, 77u);
	run(g, LURE_SCAN_S + 0.2f);
	CHECK(g.horde.roam[static_cast<size_t>(w)] != 0);
	CHECK(decoy(g)->members == 1);
	// A roaming horde within ROAM_JOIN_RADIUS of the base joins the siege at dusk; a lured group does not.
	g.skip_to_night();
	run(g, 1.0f);
	CHECK(g.horde.roam[static_cast<size_t>(w)] != 0);
}

TEST_CASE("air support: hostile input") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	const float x = base.x + 150.0f, y = base.y;
	for (const char *k : { "", "nuke", "LURE_DROP", "lure_drop\n", "bomb_run ", "aerostat" }) {
		const AirCheck c = g.can_air_support(k, x, y);
		CHECK_FALSE(c.ok);
		CHECK(c.reason == "ERR_UNKNOWN_ORDER");
		CHECK_FALSE(g.air_support(k, x, y));
	}
	const float bad[][2] = { { nan, y }, { x, nan }, { inf, y }, { x, -inf }, { -1.0f, y }, { x, 1e9f }, { -1e30f, 1e30f } };
	for (const auto &p : bad) {
		for (const char *k : { "lure_drop", "bomb_run" }) {
			const AirCheck c = g.can_air_support(k, p[0], p[1]);
			CHECK_FALSE(c.ok);
			CHECK(c.reason == "ERR_OFF_MAP");
			CHECK(std::isfinite(c.eta));
			CHECK_FALSE(g.air_support(k, p[0], p[1]));
		}
	}
	CHECK(g.cp == doctest::Approx(500.0f));
	CHECK(g.scout_flight().phase == 0);
	CHECK(g.lures().empty());
	// Map corners are fine.
	const float mw = static_cast<float>(g.terrain.w) * CELL, mh = static_cast<float>(g.terrain.h) * CELL;
	CHECK(g.can_air_support("lure_drop", 0.0f, 0.0f).ok);
	CHECK(g.can_air_support("bomb_run", mw, mh).ok);
	// Game over: refused.
	g.game_over = true;
	CHECK(g.can_air_support("lure_drop", x, y).reason == "ERR_GAME_OVER");
	CHECK_FALSE(g.air_support("lure_drop", x, y));
}

TEST_CASE("air support: new_game clears flight, cooldown and decoys") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	REQUIRE(g.air_support("lure_drop", base.x + 150.0f, base.y));
	run(g, 10.0f);
	REQUIRE(!g.lures().empty());
	g.new_game(43);
	CHECK(g.scout_flight().phase == 0);
	CHECK(g.air_support_cooldown() == doctest::Approx(0.0f));
	CHECK(g.lures().empty());
	CHECK(g.roaming_walkers() == 0);
}

TEST_CASE("air support: a decoy never pulls the siege off the base") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	// 40 walkers within LURE_SIEGE_M of the base, on the decoy's side (east), half of them already at
	// the post (attacking within a few seconds), the rest on their way in.
	std::vector<int> ids;
	for (int i = 0; i < 40; ++i) {
		const float a = -0.9f + static_cast<float>(i % 10) * 0.2f, r = i < 20 ? 3.0f + static_cast<float>(i % 3) : 30.0f + static_cast<float>(i % 20);
		REQUIRE(r < LURE_SIEGE_M);
		ids.push_back(g.horde.spawn(base.x + std::cos(a) * r, base.y + std::sin(a) * r, 1.0f, 500u + static_cast<uint32_t>(i)));
	}
	run(g, 3.0f);
	int attacking0 = 0;
	for (const int i : ids) {
		attacking0 += g.horde.attacking[static_cast<size_t>(i)] ? 1 : 0;
	}
	REQUIRE(attacking0 >= 10);
	// Decoy 85 m east: all 40 are within its 160 m pull radius.
	const float dx = base.x + 85.0f, dy = base.y;
	REQUIRE(g.air_support("lure_drop", dx, dy));
	const float eta = g.scout_eta();
	run(g, eta + 4.0f * LURE_SCAN_S);
	REQUIRE(decoy(g) != nullptr);
	CHECK(decoy(g)->members == 0);
	int attacking = 0, alive = 0;
	for (const int i : ids) {
		const size_t k = static_cast<size_t>(i);
		CHECK(g.horde.roam[k] == 0);
		CHECK(std::hypot(g.horde.x[k] - base.x, g.horde.y[k] - base.y) < LURE_SIEGE_M);
		alive += g.horde.alive[k] ? 1 : 0;
		attacking += g.horde.attacking[k] ? 1 : 0;
	}
	CHECK(attacking >= attacking0); // still biting (the others closed in)
	CHECK(alive == 40);
	CHECK_FALSE(g.game_over);
}

TEST_CASE("air support: a decoy that goes quiet at night hands its group back to the siege") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	// Within ROAM_JOIN_RADIUS of the base: the group rejoins the siege when the decoy goes quiet.
	const float dx = base.x + 130.0f, dy = base.y;
	std::vector<int> ids;
	for (int i = 0; i < 20; ++i) {
		const float a = static_cast<float>(i) * 2.4f, r = 1.0f + static_cast<float>(i % 6);
		ids.push_back(g.horde.spawn(dx - 30.0f + std::cos(a) * r, dy + std::sin(a) * r, 1.0f, 700u + static_cast<uint32_t>(i)));
	}
	REQUIRE(g.air_support("lure_drop", dx, dy));
	run(g, 10.0f);
	REQUIRE(decoy(g) != nullptr);
	REQUIRE(decoy(g)->members == 20);
	const int slot = decoy(g)->slot;
	g.skip_to_night();
	run(g, 1.0f);
	REQUIRE(g.clock.is_night());
	REQUIRE(decoy(g) != nullptr); // dusk leaves a lured group alone
	for (const int i : ids) {
		CHECK(g.horde.roam[static_cast<size_t>(i)] == slot + 1);
	}
	run(g, decoy(g)->t_left + 0.5f);
	REQUIRE(g.clock.is_night());
	CHECK(decoy(g) == nullptr);
	CHECK(g.roam_lure(slot) == 0);
	for (const int i : ids) {
		if (g.horde.alive[static_cast<size_t>(i)]) {
			CHECK(g.horde.roam[static_cast<size_t>(i)] == 0);
		}
	}
}

TEST_CASE("air support: a decoy that goes quiet at night leaves a far group roaming") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float dx = base.x + 300.0f, dy = base.y; // far beyond ROAM_JOIN_RADIUS
	std::vector<int> ids;
	for (int i = 0; i < 20; ++i) {
		const float a = static_cast<float>(i) * 2.4f, r = 1.0f + static_cast<float>(i % 6);
		ids.push_back(g.horde.spawn(dx - 40.0f + std::cos(a) * r, dy + std::sin(a) * r, 1.0f, 900u + static_cast<uint32_t>(i)));
	}
	REQUIRE(g.air_support("lure_drop", dx, dy));
	run(g, 10.0f);
	REQUIRE(decoy(g) != nullptr);
	REQUIRE(decoy(g)->members == 20);
	const int slot = decoy(g)->slot;
	g.skip_to_night();
	run(g, 1.0f);
	REQUIRE(decoy(g) != nullptr);
	run(g, decoy(g)->t_left + 0.5f);
	REQUIRE(g.clock.is_night());
	CHECK(decoy(g) == nullptr);
	int roaming = 0;
	for (const int i : ids) {
		roaming += g.horde.alive[static_cast<size_t>(i)] && g.horde.roam[static_cast<size_t>(i)] == slot + 1 ? 1 : 0;
	}
	CHECK(roaming == 20); // a decoy never sends a distant horde at the base
}

TEST_CASE("air support: walkers nearer the base than the decoy are not pulled through the base") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	// 70 m west of the base (outside LURE_SIEGE_M), decoy 85 m east: within the pull radius, but the
	// way to the decoy runs through the base. They stay on the siege.
	std::vector<int> ids;
	for (int i = 0; i < 20; ++i) {
		const float a = static_cast<float>(i) * 2.4f, r = 1.0f + static_cast<float>(i % 6);
		ids.push_back(g.horde.spawn(base.x - 70.0f + std::cos(a) * r, base.y + std::sin(a) * r, 1.0f, 950u + static_cast<uint32_t>(i)));
	}
	REQUIRE(g.air_support("lure_drop", base.x + 85.0f, base.y));
	run(g, 10.0f);
	for (const int i : ids) {
		CHECK(g.horde.roam[static_cast<size_t>(i)] == 0);
	}
}

namespace {

// Centre of the walkers in roam slot `slot` (x < 0: nobody).
Vec2 group_center(const Game &g, int slot) {
	float sx = 0.0f, sy = 0.0f;
	int n = 0;
	for (size_t i = 0; i < g.horde.capacity(); ++i) {
		if (g.horde.alive[i] && g.horde.roam[i] == slot + 1) {
			sx += g.horde.x[i];
			sy += g.horde.y[i];
			++n;
		}
	}
	return n > 0 ? Vec2{ sx / static_cast<float>(n), sy / static_cast<float>(n) } : Vec2{ -1.0f, -1.0f };
}

} // namespace

TEST_CASE("air support: a decoy never releases a roaming horde (no eviction)") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	for (int k = 0; k < 8; ++k) {
		REQUIRE(g.debug_spawn_roaming(50) == 50);
	}
	REQUIRE(g.roaming_walkers() == 400);
	// Decoy on the newest horde (an evicting lure would release the oldest one).
	const Vec2 c = group_center(g, 7);
	REQUIRE(c.x >= 0.0f);
	REQUIRE(std::hypot(c.x - base.x, c.y - base.y) > DECOY_MIN_BASE_M);
	REQUIRE(g.air_support("lure_drop", c.x, c.y));
	run(g, g.scout_eta() + 3.0f * LURE_SCAN_S);
	REQUIRE(decoy(g) != nullptr);
	CHECK(decoy(g)->members > 0);
	CHECK(decoy(g)->slot >= 8);
	CHECK(g.roaming_walkers() == 400);
	for (int s = 0; s < 8; ++s) {
		CHECK(g.roam_lure(s) == 0);
	}
}

TEST_CASE("air support: with every roam slot in use a decoy pulls nobody") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	for (int k = 0; k < ROAM_SLOTS; ++k) {
		REQUIRE(g.debug_spawn_roaming(20) == 20);
	}
	CHECK(g.debug_spawn_roaming(20) == 0); // no free slot
	const int roaming = g.roaming_walkers();
	REQUIRE(roaming == 20 * ROAM_SLOTS);
	const Vec2 c = group_center(g, ROAM_SLOTS - 1);
	REQUIRE(std::hypot(c.x - base.x, c.y - base.y) > DECOY_MIN_BASE_M);
	REQUIRE(g.air_support("lure_drop", c.x, c.y));
	run(g, g.scout_eta() + 3.0f * LURE_SCAN_S);
	REQUIRE(decoy(g) != nullptr);
	CHECK(decoy(g)->members == 0);
	CHECK(decoy(g)->slot == -1);
	CHECK(g.roaming_walkers() == roaming);
	for (int s = 0; s < ROAM_SLOTS; ++s) {
		CHECK(g.roam_lure(s) == 0);
	}
}

TEST_CASE("air support: no bomb run on own buildings or people (ERR_BOMB_HITS_OWN)") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	// Target 70 m east of the post (past BOMB_MIN_BASE_M). The scout comes from the east edge, so the
	// second bomb falls BOMB_SPACING_M / 2 west of the target, towards the base.
	const float x = base.x + 70.0f, y = base.y + 1.0f;
	REQUIRE(g.air_entry(x, y).x == doctest::Approx(static_cast<float>(g.terrain.w) * CELL));
	REQUIRE(g.can_air_support("bomb_run", x, y).ok);
	const Vec2 b1{ x + BOMB_SPACING_M * 0.5f, y }, b2{ x - BOMB_SPACING_M * 0.5f, y };
	const float reach = BOMB_STRUCT_R + CELL * 0.70710678f; // structure radius + half a cell diagonal
	// The westmost wall cell on the target's row whose centre is still within reach of the second bomb.
	const int row = static_cast<int>(y / CELL);
	int cx = static_cast<int>(b2.x / CELL);
	while (std::hypot(cell_center(cx - 1, row).x - b2.x, cell_center(cx - 1, row).y - b2.y) <= reach) {
		--cx;
	}
	const CellPos wc{ cx, row };
	const Vec2 wcc = cell_center(wc.x, wc.y);
	const float d2 = std::hypot(wcc.x - b2.x, wcc.y - b2.y), d1 = std::hypot(wcc.x - b1.x, wcc.y - b1.y);
	REQUIRE(d2 <= reach);
	REQUIRE(d2 > reach - CELL); // just inside
	REQUIRE(d1 > reach); // only the second bomb reaches it
	REQUIRE(std::hypot(wcc.x - base.x, wcc.y - base.y) > LURE_SIEGE_M - 10.0f);
	REQUIRE(g.place("wall", wc, 0));
	AirCheck c = g.can_air_support("bomb_run", x, y);
	CHECK_FALSE(c.ok);
	CHECK(c.reason == "ERR_BOMB_HITS_OWN");
	CHECK_FALSE(g.air_support("bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(500.0f));
	CHECK(g.scout_flight().phase == 0);
	// One cell further east: the wall is out of reach of both bombs.
	CHECK(g.can_air_support("bomb_run", x + CELL, y).ok);
	// A survivor out in the field within BOMB_HURT_R of a bomb point: refused too.
	const float fx = base.x + 150.0f;
	REQUIRE(g.can_air_support("bomb_run", fx, y).ok);
	REQUIRE(!g.survivors.empty());
	g.survivors[0].inside = false;
	g.survivors[0].x = fx - BOMB_SPACING_M * 0.5f - BOMB_HURT_R + 1.0f;
	g.survivors[0].y = y;
	CHECK(g.can_air_support("bomb_run", fx, y).reason == "ERR_BOMB_HITS_OWN");
	CHECK(g.can_air_support("bomb_run", fx + 2.0f * CELL, y).ok);
}
