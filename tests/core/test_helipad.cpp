// Air wing (docs/ARCHITECTURE.md "Air wing: helipads and attack helicopters"): research gate, one
// helicopter per pad, CP cost, flight in from the edge, orders, kills only the dead, rearm from the
// ammo stock, pad limit, hostile input.
#include "doctest.h"

#include <algorithm>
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

CellPos pad(Game &g, int dy = 0) {
	const CellPos cp = g.command_post_cell();
	const CellPos at{ cp.x - 10, cp.y + dy };
	REQUIRE(g.place("helipad", at, 0));
	return at;
}

// Requests a helicopter for the pad and flies it in. Returns the pad's structure index.
int ready_heli(Game &g, CellPos at) {
	g.cp = 1000.0f;
	REQUIRE(g.request_heli(at).ok);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	for (int i = 0; i < 120 * 30 && g.structures[static_cast<size_t>(si)].heli.mode != HeliMode::Parked; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.structures[static_cast<size_t>(si)].heli.mode == HeliMode::Parked);
	return si;
}

} // namespace

TEST_CASE("air wing: research node and helipad kind") {
	const int n = research_from_id("attack_helicopters");
	REQUIRE(n == static_cast<int>(Research::AttackHelicopters));
	CHECK(std::string(research_info(n).branch) == "intel");
	CHECK(research_info(n).prereq == research_from_id("heli_payload"));
	CHECK(std::string(research_info(n).unlocks) == "helipad,attack_heli");
	CHECK(research_for_kind(Kind::Helipad) == n);
	CHECK(kind_from_name("helipad") == Kind::Helipad);
	CHECK(kind_info(Kind::Helipad).w == 3);
	CHECK(kind_info(Kind::Helipad).cost == HELIPAD_COST);
}

TEST_CASE("air wing: request needs research, a pad, a free pad and CP; it flies in and lands") {
	Game g;
	setup(g);
	const CellPos cp = g.command_post_cell();
	g.cp = 1000.0f;
	HeliCheck c = g.can_request_heli(cp);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.requires_node == "attack_helicopters");
	g.complete_research_now("attack_helicopters");
	CHECK(g.can_request_heli(cp).reason == "ERR_NOT_HELIPAD");
	const CellPos at = pad(g);
	g.cp = AHELI_CP - 1.0f;
	CHECK(g.can_request_heli({ at.x + 2, at.y + 2 }).reason == "ERR_NO_CP");
	g.cp = static_cast<float>(AHELI_CP);
	c = g.request_heli({ at.x + 1, at.y + 1 }); // any cell of the pad
	REQUIRE(c.ok);
	CHECK(c.eta > 0.0f);
	CHECK(g.cp == doctest::Approx(0.0f));
	g.cp = 1000.0f;
	CHECK(g.can_request_heli(at).reason == "ERR_PAD_TAKEN");
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	CHECK(g.structures[static_cast<size_t>(si)].heli.mode == HeliMode::Inbound);
	CHECK(g.can_heli_order(at, "attack", 10.0f, 10.0f).reason == "ERR_HELI_BUSY");
	std::vector<GameEvent> evs;
	for (int i = 0; i < 120 * 30 && !find(evs, GameEvent::HeliArrived); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	REQUIRE(find(evs, GameEvent::HeliArrived) != nullptr);
	CHECK(find(evs, GameEvent::HeliArrived)->cell == at);
	const AttackHeli &h = g.structures[static_cast<size_t>(si)].heli;
	CHECK(h.mode == HeliMode::Parked);
	const Vec2 p = g.structures[static_cast<size_t>(si)].center();
	CHECK(h.x == doctest::Approx(p.x));
	CHECK(h.alt == doctest::Approx(0.0f));
}

TEST_CASE("air wing: an attack sortie kills only the dead, comes back and rearms from the stock") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("attack_helicopters");
	const CellPos at = pad(g);
	const int si = ready_heli(g, at);
	const float x = base.x + 200.0f, y = base.y;
	for (int i = 0; i < 60; ++i) {
		const float a = static_cast<float>(i) * 2.399f, r = 12.0f * std::sqrt((static_cast<float>(i) + 0.5f) / 60.0f);
		g.horde.spawn(x + std::cos(a) * r, y + std::sin(a) * r, 0.0f, 500u + static_cast<uint32_t>(i));
	}
	const int survivors0 = static_cast<int>(g.survivors.size());
	g.fuel = 400.0f;
	const float fuel0 = g.fuel;
	const int killed0 = g.zombies_killed;
	REQUIRE(g.heli_order(at, "attack", x, y).ok);
	CHECK(g.structures[static_cast<size_t>(si)].heli.mode == HeliMode::Outbound);
	std::vector<GameEvent> evs;
	bool on_station = false, noisy = false;
	for (int i = 0; i < 220 * 30 && !find(evs, GameEvent::HeliOrderDone); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		on_station = on_station || g.structures[static_cast<size_t>(si)].heli.mode == HeliMode::OnStation;
		noisy = noisy || g.heli_noise() > 0.0f;
	}
	CHECK(on_station);
	CHECK(noisy);
	const GameEvent *done = find(evs, GameEvent::HeliOrderDone);
	REQUIRE(done != nullptr);
	CHECK(done->key == "attack");
	CHECK(done->a > 20);
	CHECK(g.zombies_killed - killed0 >= done->a);
	CHECK(find(evs, GameEvent::HeliRocket) != nullptr);
	CHECK(static_cast<int>(g.survivors.size()) == survivors0);
	CHECK(g.fuel < fuel0);
	AttackHeli &h = g.structures[static_cast<size_t>(si)].heli;
	CHECK(h.mode == HeliMode::Rearming);
	CHECK(h.rounds < AHELI_ROUNDS);
	CHECK(g.can_heli_order(at, "guard", 0.0f, 0.0f).reason == "ERR_HELI_BUSY");
	g.ammo = 5000;
	run(g, AHELI_REARM_S + 1.0f);
	CHECK(h.mode == HeliMode::Parked);
	CHECK(h.rounds == AHELI_ROUNDS);
	CHECK(h.rockets == AHELI_ROCKETS);
	CHECK(g.ammo < 5000 + 200); // paid from the stock (the steady flow adds a little)
}

TEST_CASE("air wing: guard circles the base until recalled; return brings it home") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("attack_helicopters");
	const CellPos at = pad(g);
	const int si = ready_heli(g, at);
	g.fuel = 400.0f;
	REQUIRE(g.heli_order(at, "guard", 0.0f, 0.0f).ok);
	run(g, AHELI_STATION_S + 30.0f); // longer than an attack station: guard does not time out
	const AttackHeli &h = g.structures[static_cast<size_t>(si)].heli;
	CHECK(h.mode == HeliMode::OnStation);
	const Vec2 c = g.base_center();
	CHECK(std::hypot(h.x - c.x, h.y - c.y) == doctest::Approx(AHELI_GUARD_R).epsilon(0.1));
	REQUIRE(g.heli_order(at, "return", 0.0f, 0.0f).ok);
	CHECK(h.mode == HeliMode::Returning);
	run(g, 40.0f);
	CHECK((h.mode == HeliMode::Parked || h.mode == HeliMode::Rearming));
	(void)base;
}

TEST_CASE("air wing: no fuel, no take-off; pad limit; hostile input") {
	Game g;
	setup(g);
	g.complete_research_now("attack_helicopters");
	const CellPos at = pad(g);
	ready_heli(g, at);
	g.fuel = 0.0f;
	CHECK(g.can_heli_order(at, "guard", 0.0f, 0.0f).reason == "ERR_NO_FUEL");
	g.fuel = 100.0f;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(g.can_heli_order(at, "attack", nan, 5.0f).reason == "ERR_OFF_MAP");
	CHECK(g.can_heli_order(at, "attack", -1.0f, 5.0f).reason == "ERR_OFF_MAP");
	CHECK(g.can_heli_order(at, "dance", 5.0f, 5.0f).reason == "ERR_UNKNOWN_ORDER");
	CHECK(g.can_heli_order({ -5, 99999 }, "guard", 0.0f, 0.0f).reason == "ERR_NOT_HELIPAD");
	CHECK(g.can_request_heli({ -5, 99999 }).reason == "ERR_NOT_HELIPAD");
	g.materials = 5000;
	for (int k = 1; k < HELIPAD_MAX; ++k) {
		pad(g, k * 5);
	}
	const CellPos cp = g.command_post_cell();
	CHECK(g.can_place("helipad", { cp.x - 10, cp.y + 30 }, 0).reason == "ERR_LIMIT_REACHED");
}

TEST_CASE("air wing: losing the pad loses its helicopter; new_game clears rockets") {
	Game g;
	setup(g);
	g.complete_research_now("attack_helicopters");
	const CellPos at = pad(g);
	const int si = ready_heli(g, at);
	g.damage_structure(si, 1e9f);
	run(g, 1.0f);
	CHECK(g.helipads_built() == 0);
	CHECK(g.heli_noise() == doctest::Approx(0.0f));
	g.new_game(3);
	CHECK(g.heli_rockets().empty());
}

namespace {

// The chin gun's search as it was before the row-range version: the horde.query box in bucket order
// when that is cheaper than a scan of every slot, else every slot in order; first met wins a tie.
int ref_gun_target(const Game &g, float hx, float hy) {
	const Horde &h = g.horde;
	const float r2 = AHELI_GUN_RANGE * AHELI_GUN_RANGE;
	float best = r2;
	int t = -1;
	auto look = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (!h.alive[k]) {
			return;
		}
		const float dx = h.x[k] - hx, dy = h.y[k] - hy;
		const float q = dx * dx + dy * dy;
		if (q < best) {
			best = q;
			t = j;
		}
	};
	bool cheaper = false;
	if (h.hash_valid() && h.hash_cell > 0.0f) {
		const float side = 2.0f * (AHELI_GUN_RANGE + h.hash_slack()) / h.hash_cell + 1.0f;
		cheaper = side * side < static_cast<float>(h.capacity()) + 2.0f * static_cast<float>(h.alive_count);
	}
	if (cheaper) {
		h.query(hx, hy, AHELI_GUN_RANGE, look);
	} else {
		for (size_t k = 0; k < h.capacity(); ++k) {
			look(static_cast<int>(k));
		}
	}
	return t;
}

int ref_alive_in_box(const Game &g, float x, float y, float r) {
	int n = 0;
	g.horde.query(x, y, r, [&](int j) { n += g.horde.alive[static_cast<size_t>(j)] ? 1 : 0; });
	return n;
}

// Spawns n walkers around (cx, cy) (some on the map edge), steps once so the hash is built, then
// stacks some walkers onto a neighbour in the same hash bucket so equal distances happen. Returns
// probe points with two walkers at exactly the same distance in different buckets, the higher slot
// in the bucket met first (bucket order and slot order disagree there); the hash is rebuilt for them.
std::vector<Vec2> crowd(Game &g, Rng &rng, int n, float cx, float cy, float spread) {
	const float mw = static_cast<float>(g.terrain.w) * CELL, mh = static_cast<float>(g.terrain.h) * CELL;
	for (int k = 0; k < n; ++k) {
		float x = cx + rng.range(-spread, spread), y = cy + rng.range(-spread, spread);
		if (k % 50 == 0) {
			x = 0.01f; // map edge: the edge bucket
		}
		g.horde.spawn(std::clamp(x, 0.01f, mw - 0.01f), std::clamp(y, 0.01f, mh - 0.01f), 1.0f, static_cast<uint32_t>(k));
	}
	g.step(1.0f / 30.0f);
	g.events.clear();
	const Horde &h = g.horde;
	for (size_t b = 0; b + 1 < h.bucket_start.size(); b += 3) {
		const int k0 = h.bucket_start[b], k1 = h.bucket_start[b + 1];
		if (k1 - k0 >= 2) {
			const size_t a = static_cast<size_t>(h.bucket_items[static_cast<size_t>(k0)]);
			const size_t c = static_cast<size_t>(h.bucket_items[static_cast<size_t>(k1 - 1)]);
			g.horde.x[c] = g.horde.x[a];
			g.horde.y[c] = g.horde.y[a];
		}
	}
	std::vector<Vec2> probes;
	const float bx = std::floor(cx / 2.0f) * 2.0f + 1.0f, by = std::floor(cy / 2.0f) * 2.0f + 1.0f; // odd metres
	for (int t = 0; t < 6; ++t) {
		const size_t lo = static_cast<size_t>(2 * t), hi = static_cast<size_t>(2 * t + 1);
		const float px = bx + 160.0f, py = by - 100.0f + 40.0f * static_cast<float>(t); // off the crowd
		g.horde.x[hi] = px - 1.0f;
		g.horde.y[hi] = py - 1.0f;
		g.horde.x[lo] = px + 1.0f;
		g.horde.y[lo] = py + 1.0f;
		probes.push_back(Vec2{ px, py });
	}
	g.horde.build_hash(g.terrain.w, g.terrain.h, CELL);
	return probes;
}

} // namespace

TEST_CASE("air wing: the gun's target search picks what a full search picks (ties too)") {
	for (const int n : { 60, 600, 4000 }) {
		Game g;
		const Vec2 c = setup(g);
		Rng rng(1234u + static_cast<uint32_t>(n));
		const std::vector<Vec2> ties = crowd(g, rng, n, c.x, c.y, 120.0f);
		REQUIRE(g.horde.hash_valid());
		for (const Vec2 &t : ties) {
			const int want = ref_gun_target(g, t.x, t.y);
			REQUIRE(want >= 0);
			CHECK(g.heli_gun_target(t.x, t.y) == want);
		}
		int found = 0;
		for (int p = 0; p < 400; ++p) {
			float px = c.x + rng.range(-180.0f, 180.0f), py = c.y + rng.range(-180.0f, 180.0f);
			if (p % 40 == 0) {
				px = -3.0f; // off the map edge (helicopters fly in from there)
			}
			if (p % 7 == 0) { // right over a walker: tied neighbours
				const size_t k = static_cast<size_t>(rng.range_i(0, static_cast<int>(g.horde.capacity()) - 1));
				px = g.horde.x[k];
				py = g.horde.y[k];
			}
			const int want = ref_gun_target(g, px, py);
			CHECK(g.heli_gun_target(px, py) == want);
			found += want >= 0 ? 1 : 0;
			const float r = p % 2 ? AHELI_ROCKET_GROUP_R : 0.5f;
			CHECK(g.horde_alive_in_box(px, py, r) == ref_alive_in_box(g, px, py, r));
		}
		CHECK(found > 50);
		// A spawn invalidates the hash: the plain scan of every slot.
		g.horde.spawn(c.x + 3.0f, c.y + 3.0f, 1.0f, 7u);
		REQUIRE_FALSE(g.horde.hash_valid());
		for (int p = 0; p < 50; ++p) {
			const float px = c.x + rng.range(-100.0f, 100.0f), py = c.y + rng.range(-100.0f, 100.0f);
			CHECK(g.heli_gun_target(px, py) == ref_gun_target(g, px, py));
		}
	}
}

TEST_CASE("air wing: the pad list follows building and losing pads") {
	Game g;
	setup(g);
	g.complete_research_now("attack_helicopters");
	CHECK(g.heli_pads().empty());
	const CellPos a = pad(g);
	const int sa = ready_heli(g, a); // the list is built and used by now
	REQUIRE(g.heli_pads().size() == 1);
	CHECK(g.heli_pads()[0] == sa);
	const CellPos b = pad(g, 6); // added after: picked up
	const int sb = ready_heli(g, b);
	CHECK(g.helipads_built() == 2);
	REQUIRE(g.heli_order(b, "guard", 0.0f, 0.0f).ok);
	run(g, 3.0f);
	CHECK(g.structures[static_cast<size_t>(sb)].heli.flying());
	CHECK(g.heli_noise() == doctest::Approx(NOISE_HELICOPTER));
	g.damage_structure(sa, 1e9f);
	run(g, 0.5f);
	CHECK(g.helipads_built() == 1);
	REQUIRE(g.heli_pads().size() == 1);
	CHECK(g.heli_pads()[0] == sb);
	// The freed slot is reused by another kind: not a pad.
	g.materials = 5000;
	const CellPos cp = g.command_post_cell();
	REQUIRE(g.place("wall", { cp.x - 10, cp.y }, 0));
	CHECK(g.helipads_built() == 1);
	for (const int i : g.heli_pads()) {
		CHECK(g.structures[static_cast<size_t>(i)].kind == Kind::Helipad);
	}
}
