// Artillery (docs/ARCHITECTURE.md "Artillery: mortar pit and howitzer"): research gate, crew, range
// rings, spotting, ammo per round, the barrel turning to the bearing, HE kills that never hurt our own,
// mission done with a kill tally, cease fire, hostile input.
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

// Open grass around the post, no trees, no water. Returns the post centre.
Vec2 setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	const CellPos cp = g.command_post_cell();
	for (int y = cp.y - 60; y <= cp.y + 60; ++y) {
		for (int x = cp.x - 20; x <= std::min(g.terrain.w - 1, cp.x + 180); ++x) {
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

// Places a gun 6 cells west of the post, waits for its crew. Returns the structure index.
int gun(Game &g, const char *kind, int dy = 0) {
	const CellPos cp = g.command_post_cell();
	const CellPos at{ cp.x - 8, cp.y + dy };
	REQUIRE(g.place(kind, at, 0));
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	REQUIRE(si >= 0);
	run(g, 2.0f);
	return si;
}

std::vector<int> pack(Game &g, float x, float y, int n, float r) {
	std::vector<int> ids;
	for (int i = 0; i < n; ++i) {
		const float a = static_cast<float>(i) * 2.399f, rr = r * std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
		ids.push_back(g.horde.spawn(x + std::cos(a) * rr, y + std::sin(a) * rr, 0.0f, 300u + static_cast<uint32_t>(i)));
	}
	return ids;
}

} // namespace

TEST_CASE("artillery: research nodes (defence, mortar before howitzer)") {
	const int m = research_from_id("mortar_pit"), h = research_from_id("howitzer");
	REQUIRE(m == static_cast<int>(Research::MortarPit));
	REQUIRE(h == static_cast<int>(Research::Howitzer));
	CHECK(std::string(research_info(m).branch) == "defence");
	CHECK(std::string(research_info(h).branch) == "defence");
	CHECK(research_info(m).prereq == research_from_id("mg_drill"));
	CHECK(research_info(h).prereq == m);
	CHECK(std::string(research_info(m).unlocks) == "mortar_pit");
	CHECK(std::string(research_info(h).unlocks) == "howitzer");
	CHECK(research_for_kind(Kind::MortarPit) == m);
	CHECK(research_for_kind(Kind::Howitzer) == h);
	CHECK(kind_from_name("mortar_pit") == Kind::MortarPit);
	CHECK(kind_from_name("howitzer") == Kind::Howitzer);
	CHECK(kind_info(Kind::MortarPit).jobs == 2);
	CHECK(kind_info(Kind::Howitzer).jobs == 3);
	CHECK(kind_info(Kind::Howitzer).w == 3);
}

TEST_CASE("artillery: locked until researched, then needs a crewed gun") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	const float x = base.x + 150.0f, y = base.y;
	ArtyCheck c = g.can_fire_mission("mortar", x, y, 3);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.requires_node == "mortar_pit");
	CHECK(g.can_fire_mission("howitzer", -1.0f, -1.0f, 1).requires_node == "howitzer");
	CHECK(g.can_place("mortar_pit", g.command_post_cell(), 0).reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("mortar_pit");
	CHECK(g.can_fire_mission("mortar", x, y, 3).reason == "ERR_NO_GUNS");
	gun(g, "mortar_pit");
	c = g.can_fire_mission("mortar", x, y, 3);
	CHECK(c.ok);
	CHECK(c.guns == 1);
	CHECK(c.ammo == 3 * MORTAR_AMMO);
	CHECK(c.eta > MORTAR_FLIGHT_S);
	CHECK(c.min_m == doctest::Approx(MORTAR_MIN_M));
	CHECK(c.max_m == doctest::Approx(MORTAR_MAX_M));
	CHECK(g.can_fire_mission("bogus", x, y, 1).reason == "ERR_UNKNOWN_ORDER");
}

TEST_CASE("artillery: minimum and maximum range") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("howitzer");
	const int si = gun(g, "mortar_pit");
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	CHECK(g.can_fire_mission("mortar", p.x + MORTAR_MIN_M - 2.0f, p.y, 1).reason == "ERR_TOO_CLOSE");
	CHECK(g.can_fire_mission("mortar", p.x + MORTAR_MIN_M + 2.0f, p.y, 1).ok);
	CHECK(g.can_fire_mission("mortar", p.x + MORTAR_MAX_M + 5.0f, p.y, 1).reason == "ERR_OUT_OF_RANGE");
	(void)base;
}

TEST_CASE("artillery: no spotter, no shot") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("mortar_pit");
	gun(g, "mortar_pit");
	g.set_fog_of_war(true);
	const float x = base.x + 280.0f, y = base.y;
	g.rebuild_visibility();
	if (!g.point_seen(x, y)) {
		CHECK(g.can_fire_mission("mortar", x, y, 1).reason == "ERR_NOT_SPOTTED");
	}
	g.set_fog_of_war(false);
	CHECK(g.can_fire_mission("mortar", x, y, 1).ok);
}

TEST_CASE("artillery: a mortar mission turns the barrel, uses ammo per round and kills only the dead") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	const int si = gun(g, "mortar_pit");
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	const float x = p.x + 120.0f, y = p.y + 40.0f;
	const std::vector<int> ids = pack(g, x, y, 30, 3.0f);
	const std::vector<int> far = pack(g, x + 60.0f, y, 5, 2.0f);
	g.ammo = 1000;
	const int ammo0 = g.ammo, killed0 = g.zombies_killed;
	const int survivors0 = static_cast<int>(g.survivors.size());
	const ArtyCheck c = g.fire_mission("mortar", x, y, 6);
	REQUIRE(c.ok);
	CHECK(g.ammo == ammo0); // paid per round, when fired
	std::vector<GameEvent> evs;
	for (int i = 0; i < 90 * 30; ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		if (find(evs, GameEvent::FireMissionDone)) {
			break;
		}
	}
	CHECK(count(evs, GameEvent::ArtilleryFired) == 6);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == 6);
	// Paid per round (the steady ammo flow keeps coming in meanwhile).
	const int income = static_cast<int>(g.ammo_per_min() * 90.0f / 60.0f) + 1;
	CHECK(g.ammo <= ammo0 - 6 * MORTAR_AMMO + income);
	const GameEvent *done = find(evs, GameEvent::FireMissionDone);
	REQUIRE(done != nullptr);
	CHECK(done->kind == Kind::MortarPit);
	CHECK(done->a > 10);
	CHECK(g.zombies_killed - killed0 == done->a);
	for (const int i : far) {
		CHECK(g.horde.alive[static_cast<size_t>(i)]);
	}
	CHECK(static_cast<int>(g.survivors.size()) == survivors0);
	// The barrel points at the target.
	const float want = yaw_of(x - p.x, y - p.y);
	CHECK(std::fabs(wrap_angle(g.structures[static_cast<size_t>(si)].arty.yaw - want)) < ARTY_AIM_TOL + 1e-3f);
	CHECK(g.structures[static_cast<size_t>(si)].arty.rounds_left == 0);
	CHECK(g.shells().empty());
	(void)base;
	(void)ids;
}

TEST_CASE("artillery: shells never hurt own structures or people") {
	Game g;
	setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("howitzer");
	const int si = gun(g, "howitzer");
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	const float x = p.x + 150.0f, y = p.y;
	const CellPos wc{ static_cast<int>(x / CELL), static_cast<int>(y / CELL) };
	REQUIRE(g.place("wall", wc, 0));
	const int32_t wi = g.struct_at[static_cast<size_t>(g.cell_index(wc))];
	const float hp = g.structures[static_cast<size_t>(wi)].hp;
	g.ammo = 1000;
	REQUIRE(g.fire_mission("howitzer", x, y, 3).ok);
	run(g, 60.0f);
	CHECK(g.structures[static_cast<size_t>(wi)].hp == doctest::Approx(hp));
}

TEST_CASE("artillery: reload follows the crew, noise rises, cease fire stops the gun") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("howitzer");
	const int si = gun(g, "howitzer");
	const Structure &s = g.structures[static_cast<size_t>(si)];
	CHECK(s.jobs_filled >= 1);
	CHECK(Game::arty_reload_s(Kind::Howitzer, 3) < Game::arty_reload_s(Kind::Howitzer, 1));
	g.ammo = 1000;
	REQUIRE(g.fire_mission("howitzer", base.x + 300.0f, base.y, 6).ok);
	const auto evs = run(g, 25.0f);
	CHECK(count(evs, GameEvent::ArtilleryFired) >= 1);
	CHECK(g.arty_noise() > 0.0f);
	bool listed = false;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		listed = listed || std::string(n.kind) == "artillery";
	}
	CHECK(listed);
	CHECK(g.cease_fire("howitzer") == 1);
	CHECK(g.structures[static_cast<size_t>(si)].arty.rounds_left == 0);
	const int fired = g.structures[static_cast<size_t>(si)].arty.fired;
	run(g, 30.0f);
	CHECK(g.structures[static_cast<size_t>(si)].arty.fired == fired);
	CHECK(g.cease_fire("") == 0);
}

TEST_CASE("artillery: out of ammo ends the mission") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	const int si = gun(g, "mortar_pit");
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	const float x = p.x, y = p.y - 150.0f; // straight ahead (north): no turning, the first step fires
	g.ammo = MORTAR_AMMO - 1;
	CHECK(g.can_fire_mission("mortar", x, y, 1).reason == "ERR_NO_AMMO");
	g.ammo = MORTAR_AMMO;
	REQUIRE(g.fire_mission("mortar", x, y, 6).ok);
	g.ammo = MORTAR_AMMO - 1; // spent elsewhere before the gun got round to it
	g.step(1.0f / 30.0f);
	CHECK(g.structures[static_cast<size_t>(si)].arty.fired == 0);
	CHECK(g.structures[static_cast<size_t>(si)].arty.rounds_left == 0);
	(void)base;
}

TEST_CASE("artillery: hostile input") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("howitzer");
	gun(g, "mortar_pit");
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	CHECK(g.can_fire_mission("mortar", nan, base.y, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mortar", inf, inf, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mortar", -5.0f, 10.0f, 1).reason == "ERR_OFF_MAP");
	const ArtyCheck big = g.can_fire_mission("mortar", base.x + 150.0f, base.y, 1 << 30);
	CHECK(big.ammo == ARTY_MAX_ROUNDS * MORTAR_AMMO);
	const ArtyCheck neg = g.can_fire_mission("mortar", base.x + 150.0f, base.y, -7);
	CHECK(neg.ammo == MORTAR_AMMO);
	CHECK(g.cease_fire("nonsense") == 0);
}

TEST_CASE("artillery: new_game clears shells and missions") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	gun(g, "mortar_pit");
	g.ammo = 1000;
	REQUIRE(g.fire_mission("mortar", base.x + 150.0f, base.y, 3).ok);
	run(g, 3.0f);
	CHECK_FALSE(g.shells().empty());
	g.new_game(7);
	CHECK(g.shells().empty());
	CHECK(g.arty_noise() == doctest::Approx(0.0f));
}

TEST_CASE("artillery: a mission over two guns ends once, after both; a gun built later joins the next one") {
	Game g;
	setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	const int a = gun(g, "mortar_pit");
	const Vec2 p = g.structures[static_cast<size_t>(a)].center();
	const float x = p.x, y = p.y - 150.0f;
	g.ammo = 1000;
	REQUIRE(g.fire_mission("mortar", x, y, 1).ok);
	CHECK(count(run(g, 8.0f), GameEvent::FireMissionDone) == 1); // the gun list is built with one gun
	const int b = gun(g, "mortar_pit", 3); // a second gun after that: it must be seen
	g.ammo = 1000;
	const ArtyCheck c = g.fire_mission("mortar", x, y, 2);
	REQUIRE(c.ok);
	CHECK(c.guns == 2);
	const auto evs = run(g, 40.0f);
	CHECK(count(evs, GameEvent::ArtilleryFired) == 4);
	CHECK(count(evs, GameEvent::ArtilleryImpact) == 4);
	CHECK(count(evs, GameEvent::FireMissionDone) == 1);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ArtilleryFired) { // a = the firing gun's structure index
			CHECK((e.a == a || e.a == b));
		}
	}
}

TEST_CASE("artillery: a gun lost mid-mission; a new gun in its slot starts clean") {
	Game g;
	setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	const int si = gun(g, "mortar_pit");
	const CellPos at = g.structures[static_cast<size_t>(si)].cell();
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	g.ammo = 1000;
	REQUIRE(g.fire_mission("mortar", p.x, p.y - 150.0f, 12).ok);
	std::vector<GameEvent> evs;
	for (int i = 0; i < 30 * 30 && count(evs, GameEvent::ArtilleryFired) < 2; ++i) {
		const auto e = run(g, 1.0f / 30.0f);
		evs.insert(evs.end(), e.begin(), e.end());
	}
	REQUIRE(count(evs, GameEvent::ArtilleryFired) == 2);
	REQUIRE(g.demolish(at));
	const auto after = run(g, 30.0f);
	CHECK(count(after, GameEvent::ArtilleryFired) == 0);
	CHECK(count(after, GameEvent::ArtilleryImpact) + count(evs, GameEvent::ArtilleryImpact) == 2); // in the air still lands
	CHECK(count(after, GameEvent::FireMissionDone) + count(evs, GameEvent::FireMissionDone) == 1);
	CHECK(g.shells().empty());
	CHECK(g.cease_fire("") == 0);
	// Rebuilt on the same spot (slot reuse): no inherited mission, rounds, aim or recoil count.
	g.materials = 1000;
	REQUIRE(g.place("mortar_pit", at, 0));
	const int ni = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	REQUIRE(ni >= 0);
	const ArtyState &st = g.structures[static_cast<size_t>(ni)].arty;
	CHECK(st.mission == 0);
	CHECK(st.rounds_left == 0);
	CHECK(st.fired == 0);
	CHECK(count(run(g, 10.0f), GameEvent::ArtilleryFired) == 0);
}

TEST_CASE("artillery: no orders after game over") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("mortar_pit");
	gun(g, "mortar_pit");
	g.ammo = 1000;
	g.game_over = true;
	CHECK(g.can_fire_mission("mortar", base.x + 150.0f, base.y, 1).reason == "ERR_GAME_OVER");
	CHECK_FALSE(g.fire_mission("mortar", base.x + 150.0f, base.y, 1).ok);
	CHECK(g.shells().empty());
}
