// Jet strikes (docs/ARCHITECTURE.md "Air support: jet strikes (heavy bomb run, fuel-air bomb)"): the
// research gates, CP cost, refusals, its own sortie + cooldown next to the scout, blast kills and
// damage, felled trees, structure damage, noise at the target, fuel-air bigger than the heavy run.
#include "doctest.h"

#include <cmath>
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

// Runs until the jet has gone (cooldown started) or `max_s`.
std::vector<GameEvent> run_sortie(Game &g, float max_s = 60.0f) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(max_s * 30.0f) && g.jet_flight().phase > 0; ++i) {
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

// Open grass east of the post (strikes go out there), no trees, no water. Survivors stay inside so
// they never stand in a blast by chance.
Vec2 setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	const CellPos cp = g.command_post_cell();
	for (int y = cp.y - 60; y <= cp.y + 60; ++y) {
		for (int x = cp.x - 10; x <= std::min(g.terrain.w - 1, cp.x + 180); ++x) {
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
	g.complete_research_now("jet_strikes");
	g.complete_research_now("fuel_air_bomb");
	g.cp = 1000.0f;
}

int count(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

} // namespace

TEST_CASE("jet strikes: research nodes appended (intel, after heli_payload)") {
	const int j = research_from_id("jet_strikes"), f = research_from_id("fuel_air_bomb");
	REQUIRE(j == static_cast<int>(Research::JetStrikes));
	REQUIRE(f == static_cast<int>(Research::FuelAirBomb));
	CHECK(j == RESEARCH_COUNT - 2); // appended: saved ids stay put
	CHECK(f == RESEARCH_COUNT - 1);
	CHECK(std::string(research_info(j).branch) == "intel");
	CHECK(std::string(research_info(f).branch) == "intel");
	CHECK(research_info(j).prereq == research_from_id("heli_payload"));
	CHECK(research_info(f).prereq == j);
	CHECK(research_info(j).cost == 60);
	CHECK(research_info(j).hours == doctest::Approx(4.0f));
	CHECK(research_info(f).cost == 90);
	CHECK(research_info(f).hours == doctest::Approx(6.0f));
	CHECK(std::string(research_info(j).unlocks) == "heavy_bomb_run");
	CHECK(std::string(research_info(f).unlocks) == "fuel_air_bomb");
}

TEST_CASE("jet strikes: research gate, CP cost and refusal reasons") {
	Game g;
	const Vec2 base = setup(g);
	g.cp = 1000.0f;
	const float x = base.x + 220.0f, y = base.y;
	AirCheck c = g.can_air_support("heavy_bomb_run", x, y);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.cost == HBOMB_CP);
	CHECK(g.can_air_support("heavy_bomb_run", -1.0f, -1.0f).reason == "ERR_NOT_RESEARCHED"); // the UI's lock probe
	g.complete_research_now("heli_payload");
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_NOT_RESEARCHED"); // the scout's research is not enough
	g.complete_research_now("jet_strikes");
	CHECK(g.can_air_support("heavy_bomb_run", x, y).ok);
	c = g.can_air_support("fuel_air_bomb", x, y);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.cost == FAE_CP);
	g.complete_research_now("fuel_air_bomb");
	CHECK(g.can_air_support("fuel_air_bomb", x, y).ok);
	// Off the map, too near the base.
	CHECK(g.can_air_support("heavy_bomb_run", -5.0f, y).reason == "ERR_OFF_MAP");
	CHECK(g.can_air_support("heavy_bomb_run", base.x + HBOMB_MIN_BASE_M - 5.0f, y).reason == "ERR_TOO_CLOSE_TO_BASE");
	CHECK(g.can_air_support("heavy_bomb_run", base.x + HBOMB_MIN_BASE_M + 5.0f, y).ok);
	CHECK(g.can_air_support("fuel_air_bomb", base.x + FAE_MIN_BASE_M - 5.0f, y).reason == "ERR_TOO_CLOSE_TO_BASE");
	CHECK(g.can_air_support("fuel_air_bomb", base.x + FAE_MIN_BASE_M + 5.0f, y).ok);
	// Not enough CP.
	g.cp = static_cast<float>(HBOMB_CP) - 1.0f;
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_NO_CP");
	CHECK_FALSE(g.air_support("heavy_bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(static_cast<float>(HBOMB_CP) - 1.0f));
	g.cp = static_cast<float>(FAE_CP) - 1.0f;
	CHECK(g.can_air_support("fuel_air_bomb", x, y).reason == "ERR_NO_CP");
	// Ordered: paid, inbound event with the ETA to the first impact.
	g.cp = 500.0f;
	c = g.can_air_support("heavy_bomb_run", x, y);
	REQUIRE(c.ok);
	const Vec2 e = g.air_entry(x, y);
	const float d = std::hypot(x - e.x, y - e.y);
	CHECK(c.eta == doctest::Approx(std::max(0.0f, d - JET_RELEASE_LEAD_M) / JET_SPEED + JET_FALL_S));
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(500.0f - HBOMB_CP));
	const auto evs = run(g, 0.1f);
	const GameEvent *in = find(evs, GameEvent::AirSupportInbound);
	REQUIRE(in != nullptr);
	CHECK(in->key == "heavy_bomb_run");
	CHECK(in->f == doctest::Approx(c.eta));
	CHECK(g.jet_flight().kind == AirKind::HeavyBomb);
	CHECK(g.jet_flight().alt == doctest::Approx(JET_ALT));
	// One sortie at a time, then the cooldown.
	CHECK(g.can_air_support("fuel_air_bomb", x, y).reason == "ERR_FLIGHT_BUSY");
	CHECK_FALSE(g.air_support("heavy_bomb_run", x, y));
	run_sortie(g);
	CHECK(g.jet_flight().phase == 0);
	CHECK(g.jet_cooldown() == doctest::Approx(JET_COOLDOWN_S).epsilon(0.01));
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_FLIGHT_BUSY");
	run(g, JET_COOLDOWN_S - 1.0f);
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_FLIGHT_BUSY");
	run(g, 1.5f);
	CHECK(g.jet_cooldown() == doctest::Approx(0.0f));
	CHECK(g.can_air_support("heavy_bomb_run", x, y).ok);
}

TEST_CASE("jet strikes: separate from the scout (both can be up at once, own cooldowns)") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 220.0f, y = base.y;
	REQUIRE(g.air_support("lure_drop", base.x + 150.0f, base.y + 60.0f));
	CHECK(g.can_air_support("bomb_run", x, y).reason == "ERR_FLIGHT_BUSY");
	CHECK(g.can_air_support("heavy_bomb_run", x, y).ok); // the scout does not block the jet
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	run(g, 0.5f);
	CHECK(g.scout_flight().phase > 0);
	CHECK(g.jet_flight().phase > 0);
	// Scout home and cooling down: the jet's cooldown is its own, and vice versa.
	for (int i = 0; i < 90 * 30 && (g.scout_flight().phase > 0 || g.jet_flight().phase > 0); ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.air_support_cooldown() > 0.0f);
	REQUIRE(g.jet_cooldown() > 0.0f);
	CHECK(g.jet_cooldown() > g.air_support_cooldown()); // 180 s vs 60 s
	run(g, AIR_COOLDOWN_S + 1.0f);
	CHECK(g.air_support_cooldown() == doctest::Approx(0.0f));
	CHECK(g.can_air_support("bomb_run", x, y).ok); // jet still cooling down: the scout may fly
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_FLIGHT_BUSY");
}

TEST_CASE("jet strikes: heavy bombs kill within the radius, hurt further out, damage structures") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 220.0f, y = base.y;
	// From the east edge: four bombs 14 m apart along the line, centred on the target:
	// x + 21, x + 7, x - 7, x - 21.
	REQUIRE(g.air_entry(x, y).x == doctest::Approx(static_cast<float>(g.terrain.w) * CELL));
	std::vector<int> dead, hurt, far;
	for (int i = 0; i < 20; ++i) {
		const float a = static_cast<float>(i) * 0.9f, r = 1.0f + static_cast<float>(i % 12);
		dead.push_back(g.horde.spawn(x + std::cos(a) * r, y + std::sin(a) * r, 0.0f, 11u + static_cast<uint32_t>(i)));
	}
	// 25 m off the line next to the two middle bombs (~26 m from each: inside HBOMB_HURT_R, out of the kill radius).
	for (int i = 0; i < 3; ++i) {
		hurt.push_back(g.horde.spawn(x - 1.0f + static_cast<float>(i), y + 25.0f, 0.0f, 50u + static_cast<uint32_t>(i)));
	}
	for (int i = 0; i < 3; ++i) {
		far.push_back(g.horde.spawn(x, y - 60.0f - static_cast<float>(i) * 3.0f, 0.0f, 90u + static_cast<uint32_t>(i)));
	}
	const int kills0 = g.zombies_killed, rating0 = g.rating_kills();
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	// A wall built after the order (the check would refuse it before) next to the first bomb point.
	const CellPos wc{ static_cast<int>((x + 21.0f) / CELL), static_cast<int>((y + 4.0f) / CELL) };
	REQUIRE(g.place("wall", wc, 0));
	const int32_t wi = g.struct_at[static_cast<size_t>(g.cell_index(wc))];
	REQUIRE(wi >= 0);
	const float wall_hp = g.structures[static_cast<size_t>(wi)].hp;
	const auto evs = run_sortie(g);
	CHECK(count(evs, GameEvent::BombBlast) == HBOMB_COUNT);
	for (const GameEvent &e : evs) {
		if (e.type == GameEvent::BombBlast) {
			CHECK(e.key == "heavy_bomb_run");
		}
	}
	const GameEvent *done = find(evs, GameEvent::JetStrikeDone);
	REQUIRE(done != nullptr);
	CHECK(done->key == "heavy_bomb_run");
	CHECK(done->f == doctest::Approx(x));
	CHECK(done->g == doctest::Approx(y));
	CHECK(done->a >= 20);
	CHECK(find(evs, GameEvent::BombRunDone) == nullptr); // the scout's signal stays the scout's
	for (const int i : dead) {
		CHECK_FALSE(g.horde.alive[static_cast<size_t>(i)]);
	}
	for (const int i : hurt) {
		CHECK(g.horde.alive[static_cast<size_t>(i)]);
		CHECK(g.horde.hp[static_cast<size_t>(i)] < ZOMBIE_HP);
	}
	for (const int i : far) {
		CHECK(g.horde.alive[static_cast<size_t>(i)]);
		CHECK(g.horde.hp[static_cast<size_t>(i)] == doctest::Approx(ZOMBIE_HP));
	}
	CHECK(g.zombies_killed - kills0 == done->a);
	CHECK(g.rating_kills() - rating0 == done->a);
	CHECK(g.structures[static_cast<size_t>(wi)].hp <= wall_hp - HBOMB_STRUCT_DMG + 1e-3f);
	// The site holds the survivors like a bomb run.
	bool site = false;
	for (const Lure &l : g.lures()) {
		site = site || (!l.decoy && std::hypot(l.x - x, l.y - y) < 0.1f);
	}
	CHECK(site);
	CHECK(g.jet_bombs().empty());
}

TEST_CASE("jet strikes: bombs are seen falling onto their points") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 220.0f, y = base.y;
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	bool seen = false, release = false;
	float lowest = 1e9f;
	for (int i = 0; i < 60 * 30 && g.jet_flight().phase > 0; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
		release = release || g.jet_flight().phase == 2;
		for (const JetBomb &b : g.jet_bombs()) {
			seen = true;
			CHECK(b.alt <= JET_ALT + 1e-3f);
			CHECK(b.alt >= 0.0f);
			lowest = std::min(lowest, b.alt);
		}
	}
	CHECK(seen);
	CHECK(release);
	CHECK(lowest < 15.0f);
}

TEST_CASE("jet strikes: trees within the radius are felled (cleared cells)") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 260.0f, y = base.y;
	// A forest block round the target, 30 m either way.
	const int cx = static_cast<int>(x / CELL), cy = static_cast<int>(y / CELL);
	for (int oy = -15; oy <= 15; ++oy) {
		for (int ox = -15; ox <= 15; ++ox) {
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(cx + ox, cy + oy))] = Terrain::Forest;
		}
	}
	const uint32_t tv0 = g.trees_version;
	REQUIRE(g.air_support("fuel_air_bomb", x, y));
	const auto evs = run_sortie(g);
	REQUIRE(find(evs, GameEvent::JetStrikeDone) != nullptr);
	CHECK(g.trees_version != tv0);
	int felled = 0, standing = 0;
	for (int oy = -15; oy <= 15; ++oy) {
		for (int ox = -15; ox <= 15; ++ox) {
			const int c = g.terrain.idx(cx + ox, cy + oy);
			const Vec2 q = cell_center(cx + ox, cy + oy);
			const float d = std::hypot(q.x - x, q.y - y);
			const Terrain t = g.terrain.cells[static_cast<size_t>(c)];
			if (d <= FAE_TREE_R - 0.1f) {
				CHECK(t == Terrain::Grass);
				CHECK(g.clearing_at(c) == 2);
				felled += 1;
			} else if (d > FAE_TREE_R + 0.1f) {
				standing += t == Terrain::Forest ? 1 : 0;
			}
		}
	}
	CHECK(felled > 250);
	CHECK(standing > 100);
	CHECK(g.cleared_cells().size() >= static_cast<size_t>(felled));
	CHECK(g.cleared_flushed() == g.cleared_cells().size());
}

TEST_CASE("jet strikes: the pass is noise at the target, not base noise") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 220.0f, y = base.y;
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	CHECK(g.jet_noise() == doctest::Approx(0.0f));
	for (int i = 0; i < 30 * 30 && g.jet_flight().released == 0; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.jet_flight().released > 0);
	CHECK(g.jet_noise() == doctest::Approx(NOISE_JET));
	CHECK(g.jet_noise_at().x == doctest::Approx(x));
	CHECK(g.jet_noise_at().y == doctest::Approx(y));
	run(g, 0.1f); // the attractor list is rebuilt at the next horde update
	CHECK(g.attractor_count() >= 1);
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		CHECK(n.amount < NOISE_JET); // not added to the base's noise
	}
	run(g, JET_NOISE_S + 0.5f);
	CHECK(g.jet_noise() == doctest::Approx(0.0f));
}

TEST_CASE("jet strikes: refused on own things in the blast (ERR_BOMB_HITS_OWN)") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 220.0f, y = base.y;
	REQUIRE(g.can_air_support("heavy_bomb_run", x, y).ok);
	// A wall 10 m beside the outer bomb point (x + 21): inside HBOMB_STRUCT_R, but 31 m from the
	// target (outside a bomb_run's reach).
	const CellPos wc{ static_cast<int>((x + 21.0f) / CELL), static_cast<int>((y + 10.0f) / CELL) };
	REQUIRE(g.place("wall", wc, 0));
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_BOMB_HITS_OWN");
	CHECK(g.can_air_support("bomb_run", x, y).ok);
	CHECK(g.can_air_support("fuel_air_bomb", x, y).reason == "ERR_BOMB_HITS_OWN");
	CHECK_FALSE(g.air_support("heavy_bomb_run", x, y));
	CHECK(g.cp == doctest::Approx(1000.0f));
}

TEST_CASE("jet strikes: the fuel-air bomb reaches further than the heavy run") {
	CHECK(FAE_KILL_R > HBOMB_KILL_R);
	CHECK(FAE_HURT_R > HBOMB_HURT_R);
	CHECK(FAE_STRUCT_DMG > HBOMB_STRUCT_DMG);
	CHECK(FAE_TREE_R > HBOMB_TREE_R);
	CHECK(FAE_CP > HBOMB_CP);
	// A ring of walkers 24 m out, across the flight line (out of every heavy kill radius: the
	// nearest heavy bomb point is ~25 m away), dies to the fuel-air bomb only.
	auto ring_kills = [](const char *kind) {
		Game g;
		const Vec2 base = setup(g);
		ready(g);
		const float x = base.x + 220.0f, y = base.y;
		std::vector<int> ids;
		for (int i = 0; i < 6; ++i) {
			ids.push_back(g.horde.spawn(x - 1.0f + static_cast<float>(i) * 0.4f, y + 24.0f, 0.0f, 200u + static_cast<uint32_t>(i)));
			ids.push_back(g.horde.spawn(x - 1.0f + static_cast<float>(i) * 0.4f, y - 24.0f, 0.0f, 300u + static_cast<uint32_t>(i)));
		}
		REQUIRE(g.air_support(kind, x, y));
		run_sortie(g);
		int k = 0;
		for (const int i : ids) {
			k += g.horde.alive[static_cast<size_t>(i)] ? 0 : 1;
		}
		return k;
	};
	CHECK(ring_kills("fuel_air_bomb") == 12);
	CHECK(ring_kills("heavy_bomb_run") < 12);
}

TEST_CASE("jet strikes: new_game clears the sortie, bombs and cooldown") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	REQUIRE(g.air_support("fuel_air_bomb", base.x + 220.0f, base.y));
	run(g, 0.5f);
	REQUIRE(g.jet_flight().phase > 0);
	g.new_game(43);
	CHECK(g.jet_flight().phase == 0);
	CHECK(g.jet_bombs().empty());
	CHECK(g.jet_cooldown() == doctest::Approx(0.0f));
	CHECK(g.jet_noise() == doctest::Approx(0.0f));
}
