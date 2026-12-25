// Illumination flares (docs/ARCHITECTURE.md "Artillery: illumination flares"): research, night only, no
// spotter, one gun and one flare per order, light (fog of war, hit chance), the lure and its limits.
#include "doctest.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

void run(Game &g, float seconds, std::vector<GameEvent> *evs = nullptr) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (evs) {
			evs->insert(evs->end(), g.events.begin(), g.events.end());
		}
		g.events.clear();
	}
}

// Open grass around the post, by day. Returns the post centre.
Vec2 setup(Game &g) {
	g.new_game(42);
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
	g.ammo = 1000;
	g.clock.minutes = 10.0f * 60.0f;
	g.events.clear();
	return g.base_center();
}

// Places a gun west of the post and waits for its crew. Returns the structure index.
int gun(Game &g, const char *kind, int dy = 0) {
	const CellPos cp = g.command_post_cell();
	const CellPos at{ cp.x - 8, cp.y + dy };
	REQUIRE(g.place(kind, at, 0));
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	REQUIRE(si >= 0);
	run(g, 2.0f);
	REQUIRE(g.structures[static_cast<size_t>(si)].jobs_filled > 0);
	return si;
}

std::vector<size_t> pack(Game &g, float x, float y, int n, float r, float speed) {
	std::vector<size_t> ids;
	for (int i = 0; i < n; ++i) {
		const float a = static_cast<float>(i) * 2.399f, rr = r * std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
		ids.push_back(static_cast<size_t>(g.horde.spawn(x + std::cos(a) * rr, y + std::sin(a) * rr, speed, 300u + static_cast<uint32_t>(i))));
	}
	return ids;
}

void to_night(Game &g) {
	g.clock.minutes = 23.0f * 60.0f;
	run(g, 0.1f);
}

} // namespace

TEST_CASE("flares: research, night only, any point on the map, hostile input") {
	Game g;
	const Vec2 base = setup(g);
	const float x = base.x + 200.0f, y = base.y;
	CHECK(g.can_fire_mission("mortar_illum", x, y, 1).requires_node == "illumination_rounds");
	CHECK(g.can_fire_mission("howitzer_illum", x, y, 1).requires_node == "long_burn_illumination");
	g.complete_research_now("illumination_rounds");
	CHECK(g.can_fire_mission("mortar_illum", -1.0f, -1.0f, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mortar_illum", std::numeric_limits<float>::quiet_NaN(), y, 1).reason == "ERR_OFF_MAP");
	CHECK(g.can_fire_mission("mortar_illum", x, y, 1).reason == "ERR_FLARE_DAY");
	const int si = gun(g, "mortar_pit");
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	to_night(g);
	g.set_fog_of_war(true);
	g.rebuild_visibility();
	REQUIRE_FALSE(g.point_seen(x, y));
	CHECK(g.can_fire_mission("mortar", x, y, 1).reason == "ERR_NOT_SPOTTED");
	const ArtyCheck c = g.can_fire_mission("mortar_illum", x, y, 12); // dark ground is the whole point
	CHECK(c.ok);
	CHECK(c.guns == 1);
	CHECK(c.rounds == 1);
	CHECK(c.ammo == MORTAR_FLARE_AMMO);
	CHECK(g.can_fire_mission("mortar_illum", p.x + MORTAR_MIN_M - 2.0f, p.y, 1).reason == "ERR_TOO_CLOSE");
	CHECK(g.can_fire_mission("mortar_illum", p.x + MORTAR_MAX_M + 5.0f, p.y, 1).reason == "ERR_OUT_OF_RANGE");
	g.ammo = MORTAR_FLARE_AMMO - 1;
	CHECK(g.can_fire_mission("mortar_illum", x, y, 1).reason == "ERR_NO_AMMO");
}

TEST_CASE("flares: bursts without a blast, lights the ground, burns out") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("illumination_rounds");
	gun(g, "mortar_pit");
	to_night(g);
	g.set_fog_of_war(true);
	const float x = base.x + 200.0f, y = base.y;
	const std::vector<size_t> ids = pack(g, x, y, 20, 3.0f, 0.0f);
	std::vector<GameEvent> evs;
	REQUIRE(g.fire_mission("mortar_illum", x, y, 1).ok);
	CHECK(g.flares_out() == 1);
	run(g, 10.0f, &evs);
	REQUIRE(g.flares().size() == 1);
	const Flare f = g.flares()[0];
	CHECK(f.r == doctest::Approx(MORTAR_FLARE_R));
	CHECK(std::hypot(f.x - x, f.y - y) < 12.0f);
	CHECK(g.in_flare(x, y));
	CHECK_FALSE(g.in_flare(f.x + MORTAR_FLARE_R + 1.0f, f.y));
	g.rebuild_visibility();
	CHECK(g.point_seen(x, y));
	int fired = 0, burst = 0;
	for (const GameEvent &e : evs) {
		fired += e.type == GameEvent::ArtilleryFired && e.key == "mortar_illum" ? 1 : 0;
		burst += e.type == GameEvent::ArtilleryImpact && e.key == "mortar_illum" ? 1 : 0;
		CHECK(e.type != GameEvent::FireMissionDone);
	}
	CHECK(fired == 1);
	CHECK(burst == 1);
	for (const size_t i : ids) {
		CHECK(g.horde.alive[i]);
		CHECK(g.horde.hp[i] == doctest::Approx(ZOMBIE_HP));
	}
	g.clock.minutes = 12.0f * 60.0f;
	CHECK_FALSE(g.in_flare(x, y)); // daylight: nothing to light up
	g.clock.minutes = 23.5f * 60.0f;
	run(g, MORTAR_FLARE_S);
	CHECK(g.flares().empty());
	CHECK(g.lures().empty());
	CHECK(g.flares_out() == 0);
}

TEST_CASE("flares: goes first, the running mission carries on; cease fire; at most FLARES_MAX") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("illumination_rounds");
	const int si = gun(g, "mortar_pit");
	to_night(g);
	const float x = base.x + 200.0f, y = base.y;
	REQUIRE(g.fire_mission("mortar", x, y, 6).ok);
	REQUIRE(g.fire_mission("mortar_illum", base.x, base.y + 150.0f, 1).ok);
	CHECK(g.can_fire_mission("mortar_illum", x, y, 1).reason == "ERR_FLARE_BUSY"); // one gun, one flare waiting
	std::vector<GameEvent> evs;
	run(g, 60.0f, &evs);
	int he = 0, illum = 0, first = -1;
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::ArtilleryFired) {
			he += e.key == "mortar" ? 1 : 0;
			illum += e.key == "mortar_illum" ? 1 : 0;
			first = first < 0 ? (e.key == "mortar_illum" ? 1 : 0) : first;
		}
	}
	CHECK(he == 6);
	CHECK(illum == 1);
	CHECK(first == 1);

	// Cease fire takes a waiting flare back; the flare kind leaves the fire mission alone.
	ArtyState &a = g.structures[static_cast<size_t>(si)].arty;
	REQUIRE(g.fire_mission("mortar", x, y, 3).ok);
	REQUIRE(g.fire_mission("mortar_illum", x, y, 1).ok);
	CHECK(g.cease_fire("mortar_illum") == 1);
	CHECK_FALSE(a.flare);
	CHECK(a.rounds_left == 3);
	CHECK(g.cease_fire("howitzer_illum") == 0);
	CHECK(g.cease_fire("mortar") == 1);
	CHECK(a.rounds_left == 0);

	run(g, 60.0f);
	g.clock.minutes = 23.0f * 60.0f;
	for (int i = 0; i < FLARES_MAX; ++i) {
		REQUIRE(g.fire_mission("mortar_illum", x, y, 1).ok);
		run(g, 5.0f);
	}
	CHECK(g.flares_out() == FLARES_MAX);
	CHECK(g.can_fire_mission("mortar_illum", x, y, 1).reason == "ERR_FLARES_MAX");
}

TEST_CASE("flares: the howitzer's burns longer and wider") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("long_burn_illumination");
	gun(g, "howitzer");
	to_night(g);
	const ArtyCheck c = g.fire_mission("howitzer_illum", base.x + 250.0f, base.y, 1);
	REQUIRE(c.ok);
	CHECK(c.ammo == HOWITZER_FLARE_AMMO);
	run(g, 20.0f);
	REQUIRE(g.flares().size() == 1);
	CHECK(g.flares()[0].r == doctest::Approx(HOWITZER_FLARE_R));
	CHECK(g.flares()[0].t_left > 100.0f);
}

TEST_CASE("flares: about half of the walkers around come to the light, and the siege gets them back") {
	Game g;
	const Vec2 base = setup(g);
	g.set_fog_of_war(false);
	g.complete_research_now("illumination_rounds");
	gun(g, "mortar_pit");
	to_night(g);
	const float x = base.x + 250.0f, y = base.y;
	const std::vector<size_t> ids = pack(g, x, y, 200, 40.0f, 1.0f);
	const std::vector<size_t> near = pack(g, base.x + LURE_SIEGE_M - 15.0f, y, 20, 5.0f, 1.0f);
	REQUIRE(g.fire_mission("mortar_illum", x, y, 1).ok);
	run(g, 12.0f);
	REQUIRE(g.flares().size() == 1);
	int pulled = 0;
	for (const size_t i : ids) {
		pulled += g.horde.alive[i] && g.horde.roam[i] ? 1 : 0;
	}
	CHECK(pulled > 70);
	CHECK(pulled < 130);
	for (const size_t i : near) {
		CHECK((!g.horde.alive[i] || g.horde.roam[i] == 0)); // the siege is never pulled off
	}
	run(g, MORTAR_FLARE_S + 1.0f);
	REQUIRE(g.flares().empty());
	REQUIRE(g.clock.is_night());
	for (const size_t i : ids) { // 250 m out is past ROAM_JOIN_RADIUS: a decoy would let them wander off
		CHECK((!g.horde.alive[i] || g.horde.roam[i] == 0));
	}
}

TEST_CASE("flares: an MG without power hits better under one") {
	int kills[2] = { 0, 0 };
	for (int lit = 0; lit < 2; ++lit) {
		Game g;
		const Vec2 base = setup(g);
		g.set_fog_of_war(false);
		g.complete_research_now("illumination_rounds");
		gun(g, "mortar_pit");
		const CellPos cp = g.command_post_cell();
		REQUIRE(g.place("mg_nest", { cp.x + 6, cp.y }, 1));
		const int mi = g.struct_at[static_cast<size_t>(g.cell_index({ cp.x + 6, cp.y }))];
		run(g, 2.0f);
		to_night(g);
		REQUIRE_FALSE(g.structures[static_cast<size_t>(mi)].powered);
		const Vec2 m = g.structures[static_cast<size_t>(mi)].center();
		const Vec2 d = yaw_dir(g.structures[static_cast<size_t>(mi)].mg.yaw_center);
		if (lit) {
			REQUIRE(g.fire_mission("mortar_illum", m.x + d.x * 45.0f, m.y + d.y * 45.0f, 1).ok);
		}
		run(g, 7.0f);
		REQUIRE(static_cast<int>(g.flares().size()) == lit);
		const std::vector<size_t> ids = pack(g, m.x + d.x * 30.0f, m.y + d.y * 30.0f, 200, 4.0f, 0.0f);
		run(g, 15.0f);
		for (const size_t i : ids) {
			kills[lit] += g.horde.alive[i] ? 0 : 1;
		}
		(void)base;
	}
	CHECK(kills[0] > 0);
	CHECK(kills[1] * 10 > kills[0] * 15);
}

TEST_CASE("flares: one still waiting at dawn is not fired, and waiting ones have their ammo set aside") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("illumination_rounds");
	const int si = gun(g, "mortar_pit");
	to_night(g);
	REQUIRE(g.fire_mission("mortar_illum", base.x + 200.0f, base.y, 1).ok);
	g.clock.minutes = 12.0f * 60.0f;
	const int ammo = g.ammo;
	std::vector<GameEvent> evs;
	run(g, 1.0f, &evs);
	CHECK_FALSE(g.structures[static_cast<size_t>(si)].arty.flare);
	for (const GameEvent &e : evs) {
		CHECK(e.type != GameEvent::ArtilleryFired);
	}
	CHECK(g.ammo >= ammo);
	CHECK(g.flares_out() == 0);

	g.clock.minutes = 23.0f * 60.0f;
	Structure other = g.structures[static_cast<size_t>(si)]; // a second pit with a flare waiting
	other.arty.flare = true;
	g.structures.push_back(other);
	g.ammo = 2 * MORTAR_FLARE_AMMO - 1;
	CHECK(g.can_fire_mission("mortar_illum", base.x + 200.0f, base.y, 1).reason == "ERR_NO_AMMO");
	g.ammo = 2 * MORTAR_FLARE_AMMO;
	CHECK(g.can_fire_mission("mortar_illum", base.x + 200.0f, base.y, 1).ok);
}
