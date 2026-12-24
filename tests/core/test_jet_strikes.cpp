// Jet strikes (docs/ARCHITECTURE.md "Air support: jet strikes (heavy bomb run, fuel-air bomb)"): the
// research gates, CP cost, refusals, its own sortie + cooldown next to the scout, blast kills and
// damage, felled trees, structure damage, noise at the target, fuel-air bigger than the heavy run.
#include "doctest.h"

#include <algorithm>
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
	CHECK(j == static_cast<int>(Research::JetStrikes)); // appended: saved ids stay put
	CHECK(f == j + 1);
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

// DevPiet: jet_hits_own runs one pass over the people for every bomb point (the click tool asks it
// per mouse move). Same answer as the per-point rule: a survivor outside within the hurt radius of
// ANY impact point refuses the order, also one by the outer bombs only, and nothing else does.
TEST_CASE("jet strikes: own people near any bomb point refuse, the one-pass check matches per point") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	REQUIRE(!g.survivors.empty());
	for (Survivor &s : g.survivors) {
		s.inside = true;
	}
	const float mw = static_cast<float>(g.terrain.w) * CELL, mh = static_cast<float>(g.terrain.h) * CELL;
	// Reference: the contract rule written out per impact point.
	auto points = [&](const char *kind, float x, float y) {
		const bool heavy = std::string(kind) == "heavy_bomb_run";
		const int n = heavy ? HBOMB_COUNT : 1;
		const Vec2 from = g.air_entry(x, y);
		const float len = std::hypot(x - from.x, y - from.y);
		const Vec2 dir{ (x - from.x) / len, (y - from.y) / len };
		std::vector<Vec2> pts;
		for (int k = 0; k < n; ++k) {
			const float h = (static_cast<float>(k) - 0.5f * static_cast<float>(n - 1)) * HBOMB_SPACING_M;
			pts.push_back(Vec2{ std::clamp(x + dir.x * h, 0.01f, mw - 0.01f), std::clamp(y + dir.y * h, 0.01f, mh - 0.01f) });
		}
		return pts;
	};
	const float x = base.x + 230.0f, y = base.y + 10.0f;
	REQUIRE(g.can_air_support("heavy_bomb_run", x, y).ok);
	Survivor &sv = g.survivors[0];
	sv.inside = false;
	// Beyond the outer (last) heavy bomb point along the flight line: inside its hurt radius only.
	const std::vector<Vec2> hp = points("heavy_bomb_run", x, y);
	const Vec2 last = hp.back();
	const Vec2 dir{ (last.x - x) / std::hypot(last.x - x, last.y - y), (last.y - y) / std::hypot(last.x - x, last.y - y) };
	sv.x = last.x + dir.x * (HBOMB_HURT_R - 1.0f);
	sv.y = last.y + dir.y * (HBOMB_HURT_R - 1.0f);
	CHECK(std::hypot(sv.x - x, sv.y - y) > HBOMB_HURT_R); // not near the target itself
	CHECK(g.can_air_support("heavy_bomb_run", x, y).reason == "ERR_BOMB_HITS_OWN");
	sv.x = last.x + dir.x * (HBOMB_HURT_R + 1.0f);
	sv.y = last.y + dir.y * (HBOMB_HURT_R + 1.0f);
	CHECK(g.can_air_support("heavy_bomb_run", x, y).ok);
	// Sweep: one survivor on a grid round the target, both kinds, the answer as the per-point rule.
	int refused = 0, checked = 0;
	for (const char *kind : { "heavy_bomb_run", "fuel_air_bomb" }) {
		const bool heavy = std::string(kind) == "heavy_bomb_run";
		const float hr = heavy ? HBOMB_HURT_R : FAE_HURT_R;
		const std::vector<Vec2> pts = points(kind, x, y);
		for (float oy = -80.0f; oy <= 80.0f; oy += 7.0f) {
			for (float ox = -80.0f; ox <= 80.0f; ox += 7.0f) {
				sv.x = x + ox;
				sv.y = y + oy;
				bool want = false;
				for (const Vec2 &p : pts) {
					want = want || std::hypot(sv.x - p.x, sv.y - p.y) <= hr;
				}
				const AirCheck c = g.can_air_support(kind, x, y);
				CHECK(c.ok == !want);
				if (want) {
					CHECK(c.reason == "ERR_BOMB_HITS_OWN");
				}
				refused += want ? 1 : 0;
				++checked;
			}
		}
	}
	CHECK(refused > 50);
	CHECK(refused < checked);
}

// DevPiet: the felled cells of a whole heavy run reach the caches once (one trees_version bump, one
// clearing flush: one tree-chunk rebuild in the renderer), when the last bomb is down.
TEST_CASE("jet strikes: a heavy run over forest flushes the felled trees once") {
	Game g;
	const Vec2 base = setup(g);
	ready(g);
	const float x = base.x + 260.0f, y = base.y;
	const int cx = static_cast<int>(x / CELL), cy = static_cast<int>(y / CELL);
	for (int oy = -25; oy <= 25; ++oy) {
		for (int ox = -25; ox <= 25; ++ox) {
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(cx + ox, cy + oy))] = Terrain::Forest;
		}
	}
	const uint32_t tv0 = g.trees_version, fl0 = g.clear_flushes();
	REQUIRE(g.air_support("heavy_bomb_run", x, y));
	int blasts = 0;
	bool flushed_before_last = false;
	for (int i = 0; i < 60 * 30 && g.jet_flight().phase > 0; ++i) {
		g.step(1.0f / 30.0f);
		for (const GameEvent &e : g.events) {
			blasts += e.type == GameEvent::BombBlast ? 1 : 0;
		}
		g.events.clear();
		if (blasts > 0 && blasts < HBOMB_COUNT && g.clear_flushes() != fl0) {
			flushed_before_last = true;
		}
	}
	CHECK(blasts == HBOMB_COUNT);
	CHECK_FALSE(flushed_before_last);
	CHECK(g.clear_flushes() - fl0 == 1u);
	CHECK(g.trees_version - tv0 == 1u);
	// Every felled cell is in the flushed list, once; every bomb point's centre cell is grass.
	CHECK(g.cleared_flushed() == g.cleared_cells().size());
	std::vector<int> cut = g.cleared_cells();
	std::sort(cut.begin(), cut.end());
	CHECK(std::adjacent_find(cut.begin(), cut.end()) == cut.end());
	CHECK(cut.size() >= 4u * 40u);
	for (const int c : cut) {
		CHECK(g.terrain.cells[static_cast<size_t>(c)] == Terrain::Grass);
		CHECK(g.clearing_at(c) == 2);
	}
}

// DevPiet: a target on the map edge is its own entry point; the jet flies along that edge, so the
// stick lies on the map instead of half of it piling up on the clamp (east / west edge).
TEST_CASE("jet strikes: a heavy run on the map edge keeps its bombs apart") {
	for (const bool east : { true, false }) {
		Game g;
		const Vec2 base = setup(g);
		ready(g);
		const float mw = static_cast<float>(g.terrain.w) * CELL;
		const float x = east ? mw : 0.0f, y = base.y + 40.0f;
		REQUIRE(g.can_air_support("heavy_bomb_run", x, y).ok);
		REQUIRE(g.air_support("heavy_bomb_run", x, y));
		std::vector<float> ys;
		for (int i = 0; i < 60 * 30 && g.jet_flight().phase > 0; ++i) {
			g.step(1.0f / 30.0f);
			for (const GameEvent &e : g.events) {
				if (e.type == GameEvent::BombBlast) {
					ys.push_back(e.g);
					CHECK(std::fabs(e.f - x) < 0.02f);
				}
			}
			g.events.clear();
		}
		REQUIRE(ys.size() == static_cast<size_t>(HBOMB_COUNT));
		std::sort(ys.begin(), ys.end());
		for (size_t i = 1; i < ys.size(); ++i) {
			CHECK(ys[i] - ys[i - 1] == doctest::Approx(HBOMB_SPACING_M).epsilon(0.01));
		}
		CHECK(g.jet_flight().phase == 0);
	}
}
