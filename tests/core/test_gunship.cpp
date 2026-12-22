// Air wing part 2 (docs/ARCHITECTURE.md "Air wing: airstrip and Spectre gunship (part 1: orbit +
// automatic fire)"): research gate, one gunship per strip, CP cost, flight in and landing, orbit order,
// each gun's target rule, kills only the dead, rearm by the ground crew from the ammo stock, take-off
// fuel, reasons in order, losing the strip, strip limit.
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

int count(const std::vector<GameEvent> &evs, GameEvent::Type t, const char *key = nullptr) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t && (!key || e.key == key) ? 1 : 0;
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

CellPos strip(Game &g) {
	const CellPos cp = g.command_post_cell();
	const CellPos at{ cp.x + 12, cp.y - 18 };
	g.materials = std::max(g.materials, 2000);
	const PlaceCheck pc = g.can_place("airstrip", at, 0);
	INFO(pc.reason);
	REQUIRE(pc.valid);
	REQUIRE(g.place("airstrip", at, 0));
	run(g, 2.0f); // ground crew walks over
	return at;
}

// Requests the gunship for the strip and flies it in. Returns the strip's structure index.
int ready_gunship(Game &g, CellPos at) {
	g.cp = 1000.0f;
	INFO(g.can_request_gunship(at).reason);
	REQUIRE(g.request_gunship(at).ok);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	for (int i = 0; i < 180 * 30 && g.gunship_of(si).mode != HeliMode::Parked; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.gunship_of(si).mode == HeliMode::Parked);
	return si;
}

void pack(Game &g, float x, float y, int n, float r, uint32_t look = 500u) {
	for (int i = 0; i < n; ++i) {
		const float a = static_cast<float>(i) * 2.399f, rr = r * std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
		g.horde.spawn(x + std::cos(a) * rr, y + std::sin(a) * rr, 0.0f, look + static_cast<uint32_t>(i));
	}
}

} // namespace

TEST_CASE("gunship: research nodes and the airstrip kind") {
	const int af = research_from_id("airfield"), gs = research_from_id("gunship");
	REQUIRE(af == static_cast<int>(Research::Airfield));
	REQUIRE(gs == static_cast<int>(Research::Gunship));
	CHECK(std::string(research_info(af).branch) == "intel");
	CHECK(std::string(research_info(gs).branch) == "intel");
	CHECK(research_info(af).prereq == research_from_id("attack_helicopters"));
	CHECK(research_info(gs).prereq == af);
	CHECK(research_info(af).cost == 60);
	CHECK(research_info(gs).cost == 90);
	CHECK(std::string(research_info(af).unlocks) == "airstrip");
	CHECK(std::string(research_info(gs).unlocks) == "gunship");
	CHECK(research_for_kind(Kind::Airstrip) == af);
	CHECK(kind_from_name("airstrip") == Kind::Airstrip);
	const KindInfo ki = kind_info(Kind::Airstrip);
	CHECK(ki.w == 5);
	CHECK(ki.h == 36);
	CHECK(ki.cost == AIRSTRIP_COST);
	CHECK(ki.jobs == 2);
	CHECK(ki.cat == JobCat::Defence);
	int w = 0, h = 0;
	footprint(Kind::Airstrip, 2, w, h);
	CHECK(w == 36);
	CHECK(h == 5);
	CHECK(gunship_gun_from_id("h105") == 2);
	CHECK(gunship_gun_from_id("nope") == -1);
}

TEST_CASE("gunship: request reasons in order; it flies in, lands and parks on the apron") {
	Game g;
	setup(g);
	const CellPos cp = g.command_post_cell();
	g.cp = 1000.0f;
	HeliCheck c = g.can_request_gunship(cp);
	CHECK(c.reason == "ERR_NOT_RESEARCHED");
	CHECK(c.requires_node == "gunship");
	CHECK(g.can_place("airstrip", { cp.x + 12, cp.y - 18 }, 0).reason == "ERR_NOT_RESEARCHED");
	g.complete_research_now("gunship");
	CHECK(g.can_request_gunship(cp).reason == "ERR_NOT_AIRSTRIP");
	const CellPos at = strip(g);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	CHECK(g.can_gunship_order(at, "orbit", 10.0f, 10.0f).reason == "ERR_NO_GUNSHIP");
	g.cp = GUNSHIP_CP - 1.0f;
	CHECK(g.can_request_gunship({ at.x + 2, at.y + 30 }).reason == "ERR_NO_CP");
	g.cp = static_cast<float>(GUNSHIP_CP);
	c = g.request_gunship({ at.x + 1, at.y + 20 }); // any cell of the strip
	REQUIRE(c.ok);
	CHECK(c.eta > 0.0f);
	CHECK(g.cp == doctest::Approx(0.0f));
	g.cp = 1000.0f;
	CHECK(g.can_request_gunship(at).reason == "ERR_PAD_TAKEN");
	CHECK(g.gunship_of(si).mode == HeliMode::Inbound);
	CHECK(g.can_gunship_order(at, "orbit", 10.0f, 10.0f).reason == "ERR_HELI_BUSY");
	CHECK(g.gunship_noise() == doctest::Approx(NOISE_GUNSHIP));
	std::vector<GameEvent> evs;
	float t = 0.0f;
	for (int i = 0; i < 180 * 30 && !find(evs, GameEvent::GunshipArrived); ++i) {
		g.step(1.0f / 30.0f);
		t += 1.0f / 30.0f;
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	REQUIRE(find(evs, GameEvent::GunshipArrived) != nullptr);
	CHECK(find(evs, GameEvent::GunshipArrived)->cell == at);
	CHECK(t < c.eta + 20.0f);
	const Gunship &gs = g.gunship_of(si);
	CHECK(gs.mode == HeliMode::Parked);
	CHECK(gs.alt == doctest::Approx(0.0f));
	float yaw = 0.0f;
	const Vec2 ap = g.airstrip_apron(g.structures[static_cast<size_t>(si)], &yaw);
	CHECK(gs.x == doctest::Approx(ap.x));
	CHECK(gs.y == doctest::Approx(ap.y));
	// Rotation 0: the apron is the low-y end, the nose points down the strip (+y).
	CHECK(ap.y < g.structures[static_cast<size_t>(si)].center().y);
	const Vec2 nose = yaw_dir(yaw);
	CHECK(nose.y > 0.99f);
	CHECK(g.gunship_strip() == si);
	CHECK(g.gunship_noise() == doctest::Approx(0.0f));
}

TEST_CASE("gunship: the three guns' target rules") {
	Game g;
	const Vec2 base = setup(g);
	const float cx = base.x + 250.0f, cy = base.y;
	// A lone walker near the centre, a group of 5 (4 others within 8 m) and a group of 14 further out,
	// one walker beyond the target zone.
	g.horde.spawn(cx + 5.0f, cy, 0.0f, 1u);
	pack(g, cx + 40.0f, cy + 30.0f, 5, 3.0f, 100u);
	pack(g, cx - 60.0f, cy - 50.0f, 14, 6.0f, 200u);
	g.horde.spawn(cx + GUNSHIP_ZONE_R + 10.0f, cy, 0.0f, 2u);
	const int g25 = g.gunship_target(0, cx, cy), g40 = g.gunship_target(1, cx, cy), h105 = g.gunship_target(2, cx, cy);
	REQUIRE(g25 >= 0);
	REQUIRE(g40 >= 0);
	REQUIRE(h105 >= 0);
	CHECK(g.horde.x[static_cast<size_t>(g25)] == doctest::Approx(cx + 5.0f));
	CHECK(std::hypot(g.horde.x[static_cast<size_t>(g40)] - (cx + 40.0f), g.horde.y[static_cast<size_t>(g40)] - (cy + 30.0f)) < 4.0f);
	CHECK(std::hypot(g.horde.x[static_cast<size_t>(h105)] - (cx - 60.0f), g.horde.y[static_cast<size_t>(h105)] - (cy - 50.0f)) < 7.0f);
	// Nothing in the zone but the far walker: nobody to shoot at.
	CHECK(g.gunship_target(0, cx + 400.0f, cy + 300.0f) == -1);
	CHECK(g.gunship_target(0, cx + GUNSHIP_ZONE_R + 10.0f + GUNSHIP_ZONE_R + 1.0f, cy) == -1);
	// Groups too small for g40 / h105 do not draw fire.
	Game h;
	setup(h);
	pack(h, cx, cy, 4, 3.0f);
	CHECK(h.gunship_target(0, cx, cy) >= 0);
	CHECK(h.gunship_target(1, cx, cy) == -1);
	CHECK(h.gunship_target(2, cx, cy) == -1);
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(h.gunship_target(0, nan, cy) == -1);
	CHECK(h.gunship_target(7, cx, cy) == -1);
}

TEST_CASE("gunship: an orbit sortie kills the dead with all three guns, returns and the crew rearms it") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	REQUIRE(g.structures[static_cast<size_t>(si)].jobs_filled >= 1);
	const float x = base.x + 260.0f, y = base.y;
	pack(g, x, y, 120, 14.0f);
	const int survivors0 = static_cast<int>(g.survivors.size());
	g.fuel = 400.0f;
	const int killed0 = g.zombies_killed;
	REQUIRE(g.gunship_order(at, "orbit", x, y).ok);
	CHECK(g.fuel == doctest::Approx(400.0f - GUNSHIP_FUEL).epsilon(0.01));
	const Gunship &gs = g.gunship_of(si);
	CHECK(gs.mode == HeliMode::Outbound);
	std::vector<GameEvent> evs;
	bool on_station = false, banked = false, ring = true;
	for (int i = 0; i < 400 * 30 && !find(evs, GameEvent::GunshipDone); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
		if (gs.mode == HeliMode::OnStation) {
			on_station = true;
			banked = banked || gs.bank > 0.3f;
			ring = ring && std::fabs(std::hypot(gs.x - x, gs.y - y) - GUNSHIP_ORBIT_R) < 1.0f;
		}
	}
	CHECK(on_station);
	CHECK(banked);
	CHECK(ring);
	const GameEvent *done = find(evs, GameEvent::GunshipDone);
	REQUIRE(done != nullptr);
	CHECK(done->cell == at);
	CHECK(done->a > 40);
	CHECK(g.zombies_killed - killed0 >= done->a);
	CHECK(count(evs, GameEvent::GunshipImpact, "g25") > 0);
	CHECK(count(evs, GameEvent::GunshipImpact, "g40") > 0);
	CHECK(count(evs, GameEvent::GunshipImpact, "h105") > 0);
	CHECK(count(evs, GameEvent::GunshipFired) >= count(evs, GameEvent::GunshipImpact));
	CHECK(count(evs, GameEvent::SurvivorDied) == 0); // only the dead are hurt
	CHECK(static_cast<int>(g.survivors.size()) >= survivors0);
	CHECK(gs.mode == HeliMode::Rearming);
	CHECK(gs.ammo[1] < GUNSHIP_AMMO[1]);
	CHECK(g.can_gunship_order(at, "orbit", x, y).reason == "ERR_HELI_BUSY");
	g.ammo = 5000;
	run(g, GUNSHIP_REARM_S + 1.0f);
	CHECK(gs.mode == HeliMode::Parked);
	for (int w = 0; w < GUNSHIP_GUNS; ++w) {
		CHECK(gs.ammo[w] == GUNSHIP_AMMO[w]);
	}
	CHECK(g.ammo < 5000 + 200); // paid from the stock (the steady flow adds a little)
}

TEST_CASE("gunship: order reasons in order; no crew blocks the rearm; short ammo rearms partly") {
	Game g;
	setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	Structure &s = g.structures[static_cast<size_t>(si)];
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(g.can_gunship_order(at, "dance", 5.0f, 5.0f).reason == "ERR_UNKNOWN_ORDER");
	CHECK(g.can_gunship_order({ -5, 99999 }, "orbit", 5.0f, 5.0f).reason == "ERR_NOT_AIRSTRIP");
	CHECK(g.can_request_gunship({ -5, 99999 }).reason == "ERR_NOT_AIRSTRIP");
	CHECK(g.can_gunship_order(at, "orbit", nan, 5.0f).reason == "ERR_OFF_MAP");
	CHECK(g.can_gunship_order(at, "orbit", -1.0f, 5.0f).reason == "ERR_OFF_MAP");
	g.fuel = GUNSHIP_FUEL - 1.0f;
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).reason == "ERR_NO_FUEL");
	CHECK(g.can_gunship_order(at, "return", 0.0f, 0.0f).ok); // parked: nothing to do, not refused
	g.fuel = 1000.0f;
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).ok);
	// Back from a sortie with guns used, short stock: 30 x 6 + 20 x 2 = 220 needed, 110 there -> half of each.
	Gunship &gs = g.gunship_of(s);
	REQUIRE(s.jobs_filled >= 1);
	gs.ammo[2] = 0;
	gs.ammo[1] = 100;
	gs.rearmed = false;
	g.step(1.0f / 30.0f);
	CHECK(gs.mode == HeliMode::Rearming);
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).reason == "ERR_HELI_BUSY");
	run(g, GUNSHIP_REARM_S - 1.0f);
	g.ammo = 110; // the steady ammo flow topped the stock up meanwhile
	run(g, 2.0f);
	CHECK(gs.mode == HeliMode::Parked);
	CHECK(gs.rearmed);
	CHECK(gs.ammo[2] == 15);
	CHECK(gs.ammo[1] == 110);
	CHECK(g.ammo < 30);
	// Guns used and no ground crew: parked, not rearmed, the order is refused.
	gs.ammo[2] = 0;
	gs.rearmed = false;
	g.survivors.clear();
	s.jobs_filled = 0;
	run(g, 1.0f);
	REQUIRE(s.jobs_filled == 0);
	CHECK(gs.mode == HeliMode::Parked);
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).reason == "ERR_NO_CREW");
	g.fuel = 0.0f;
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).reason == "ERR_NO_FUEL"); // fuel is checked first
	g.game_over = true;
	CHECK(g.can_gunship_order(at, "orbit", 5.0f, 5.0f).reason == "ERR_GAME_OVER");
	CHECK(g.can_request_gunship(at).reason == "ERR_GAME_OVER");
}

TEST_CASE("gunship: re-task in the air, return; losing the strip loses the gunship; one strip") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	const Gunship &gs = g.gunship_of(si);
	g.fuel = 1000.0f;
	REQUIRE(g.gunship_order(at, "orbit", base.x + 100.0f, base.y + 100.0f).ok);
	run(g, 30.0f);
	CHECK(gs.flying());
	CHECK(gs.alt > 50.0f);
	const float fuel = g.fuel;
	REQUIRE(g.gunship_order(at, "orbit", base.x - 50.0f, base.y + 50.0f).ok);
	CHECK(g.fuel == doctest::Approx(fuel)); // no second take-off charge
	run(g, 30.0f);
	CHECK(gs.mode == HeliMode::OnStation);
	CHECK(gs.tx == doctest::Approx(base.x - 50.0f));
	REQUIRE(g.gunship_order(at, "return", 0.0f, 0.0f).ok);
	CHECK(gs.mode == HeliMode::Returning);
	const auto evs = run(g, 90.0f);
	CHECK(find(evs, GameEvent::GunshipDone) != nullptr);
	CHECK((gs.mode == HeliMode::Parked || gs.mode == HeliMode::Rearming));
	// One airstrip only.
	const CellPos cp = g.command_post_cell();
	g.materials = 5000;
	CHECK(g.can_place("airstrip", { cp.x + 30, cp.y - 18 }, 0).reason == "ERR_LIMIT_REACHED");
	// In the air when the strip goes: diverted (gone).
	REQUIRE(g.gunship_order(at, "orbit", base.x + 100.0f, base.y).ok);
	run(g, 10.0f);
	g.damage_structure(si, 1e9f);
	run(g, 1.0f);
	CHECK(g.airstrips_built() == 0);
	CHECK(g.gunship_strip() == -1);
	CHECK(g.gunship_noise() < NOISE_GUNSHIP);
	g.new_game(3);
	CHECK(g.gunship_shells().empty());
}

TEST_CASE("gunship: a parked gunship is lost with its strip; walkers and vehicles cross the strip") {
	Game g;
	setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	CHECK(g.survivor_walkable(g.cell_index({ at.x + 2, at.y + 10 })));
	g.damage_structure(si, 1e9f);
	run(g, 0.5f);
	CHECK(g.gunship_strip() == -1);
	CHECK(g.airstrips_built() == 0);
}

namespace {

bool ref_cheaper(const Horde &h, float r) {
	if (!h.hash_valid() || h.hash_cell <= 0.0f) {
		return false;
	}
	const float side = 2.0f * (r + h.hash_slack()) / h.hash_cell + 1.0f;
	return side * side < static_cast<float>(h.capacity()) + 2.0f * static_cast<float>(h.alive_count);
}

template <typename Fn>
void ref_visit(const Horde &h, float x, float y, float r, Fn fn) {
	if (ref_cheaper(h, r)) {
		h.query(x, y, r, fn);
	} else {
		for (size_t k = 0; k < h.capacity(); ++k) {
			fn(static_cast<int>(k));
		}
	}
}

// The first version of the gunship target pick (one full sort, one full group count per candidate), kept
// as the reference the faster pick must match exactly.
int ref_gunship_target(const Game &g, int weapon, float cx, float cy) {
	const Horde &h = g.horde;
	if (!std::isfinite(cx) || !std::isfinite(cy) || weapon < 0 || weapon >= GUNSHIP_GUNS) {
		return -1;
	}
	const GunshipGunInfo &gi = gunship_gun(weapon);
	const float r2 = GUNSHIP_ZONE_R * GUNSHIP_ZONE_R;
	auto d2 = [](float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); };
	std::vector<std::pair<float, int>> cand;
	int best_j = -1;
	float best = r2;
	ref_visit(h, cx, cy, GUNSHIP_ZONE_R, [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (!h.alive[k]) {
			return;
		}
		const float q = d2(h.x[k], h.y[k], cx, cy);
		if (q > r2) {
			return;
		}
		if (gi.group <= 0) {
			if (q < best || (q == best && j < best_j)) {
				best = q;
				best_j = j;
			}
		} else {
			cand.emplace_back(q, j);
		}
	});
	if (gi.group <= 0) {
		return best_j;
	}
	std::sort(cand.begin(), cand.end());
	const size_t n = std::min(cand.size(), static_cast<size_t>(200));
	for (size_t i = 0; i < n; ++i) {
		const int j = cand[i].second;
		const size_t k = static_cast<size_t>(j);
		const float gr2 = gi.group_r * gi.group_r;
		int others = 0;
		ref_visit(h, h.x[k], h.y[k], gi.group_r, [&](int o) {
			const size_t u = static_cast<size_t>(o);
			if (o != j && h.alive[u] && d2(h.x[u], h.y[u], h.x[k], h.y[k]) <= gr2) {
				++others;
			}
		});
		if (others >= gi.group) {
			return j;
		}
	}
	return -1;
}

} // namespace

TEST_CASE("gunship: the fast target pick matches the reference pick with big hordes, ties and no hash") {
	Rng rng(2026);
	for (const int n : { 60, 900, 3000, 9000 }) {
		Game g;
		const Vec2 base = setup(g, 7);
		const float cx = base.x + 250.0f, cy = base.y;
		const float mw = static_cast<float>(g.terrain.w) * CELL, mh = static_cast<float>(g.terrain.h) * CELL;
		// Mixed: a dense core, loose groups, a sparse 9 m grid (no g40 / h105 group), map-edge walkers.
		for (int k = 0; k < n; ++k) {
			float x, y;
			const int kind = k % 4;
			if (kind == 0) {
				const float a = rng.range(0.0f, 2.0f * PI), rr = 25.0f * std::sqrt(rng.range(0.0f, 1.0f));
				x = cx + 30.0f + std::cos(a) * rr;
				y = cy - 20.0f + std::sin(a) * rr;
			} else if (kind == 1) {
				x = cx + rng.range(-130.0f, 130.0f);
				y = cy + rng.range(-130.0f, 130.0f);
			} else if (kind == 2) {
				const int i = k / 4;
				x = cx - 100.0f + static_cast<float>(i % 23) * 9.0f;
				y = cy - 100.0f + static_cast<float>((i / 23) % 23) * 9.0f;
			} else {
				x = k % 8 == 3 ? 0.01f : rng.range(0.0f, mw);
				y = rng.range(0.0f, mh);
			}
			g.horde.spawn(std::clamp(x, 0.01f, mw - 0.01f), std::clamp(y, 0.01f, mh - 0.01f), 0.0f, static_cast<uint32_t>(k));
		}
		// Not hashed yet (spawned since the last build): the scan path.
		REQUIRE_FALSE(g.horde.hash_valid());
		for (int w = 0; w < GUNSHIP_GUNS; ++w) {
			CHECK(g.gunship_target(w, cx, cy) == ref_gunship_target(g, w, cx, cy));
		}
		g.step(1.0f / 30.0f); // hashed (walkers moved a little: slack > 0)
		g.events.clear();
		REQUIRE(g.horde.hash_valid());
		// Exact ties: copy walkers onto mirror points round a probe centre.
		const Horde &h = g.horde;
		for (int p = 0; p < 120; ++p) {
			float px = cx + rng.range(-200.0f, 200.0f), py = cy + rng.range(-200.0f, 200.0f);
			if (p % 10 == 0) {
				px = 1.0f; // near the map edge
			}
			if (p % 5 == 1) { // right over a walker
				const size_t k = static_cast<size_t>(rng.range_i(0, static_cast<int>(h.capacity()) - 1));
				px = h.x[k];
				py = h.y[k];
			}
			for (int w = 0; w < GUNSHIP_GUNS; ++w) {
				INFO("n = " << n << " probe " << p << " gun " << w);
				CHECK(g.gunship_target(w, px, py) == ref_gunship_target(g, w, px, py));
			}
		}
	}
	// Equal distances: two walkers mirrored round the centre (exact in float), the lower slot in the
	// bucket met later: the lowest slot still wins.
	Game t;
	const Vec2 base = setup(t, 9);
	const float cx = base.x + 250.0f, cy = base.y;
	const int right = t.horde.spawn(cx + 20.0f, cy, 0.0f, 1u);
	const int left = t.horde.spawn(cx - 20.0f, cy, 0.0f, 2u);
	REQUIRE(right < left);
	REQUIRE((cx + 20.0f) - cx == cx - (cx - 20.0f));
	pack(t, cx + 20.0f, cy + 40.0f, 14, 3.0f, 50u); // a group for g40 / h105
	for (const bool hashed : { false, true }) {
		if (hashed) {
			t.horde.build_hash(t.terrain.w, t.terrain.h, CELL);
		}
		for (int w = 0; w < GUNSHIP_GUNS; ++w) {
			CHECK(t.gunship_target(w, cx, cy) == ref_gunship_target(t, w, cx, cy));
		}
		CHECK(t.gunship_target(0, cx, cy) == right);
	}
}

TEST_CASE("gunship: walkers on the strip wear it at AIRSTRIP_WEAR_DPS each") {
	Game g;
	setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	Structure &s = g.structures[static_cast<size_t>(si)];
	REQUIRE(s.hp == doctest::Approx(AIRSTRIP_HP));
	// Ten walkers standing still on the middle of the strip (speed 0: they stay on their cells).
	const Vec2 c = s.center();
	for (int i = 0; i < 10; ++i) {
		g.horde.spawn(c.x - 3.0f + 0.6f * static_cast<float>(i), c.y + static_cast<float>(i % 3), 0.0f, 900u + static_cast<uint32_t>(i));
	}
	int on = 0;
	const float hp0 = s.hp;
	for (int i = 0; i < 60; ++i) {
		on = 0;
		for (size_t k = 0; k < g.horde.capacity(); ++k) {
			on += g.horde.alive[k] && g.struct_at[static_cast<size_t>(g.cell_index({ static_cast<int>(g.horde.x[k] / CELL), static_cast<int>(g.horde.y[k] / CELL) }))] == si ? 1 : 0;
		}
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(on == 10);
	CHECK(hp0 - s.hp == doctest::Approx(10 * AIRSTRIP_WEAR_DPS * 2.0f).epsilon(0.05));
	CHECK(AIRSTRIP_WEAR_DPS < FIELD_TRAMPLE_DPS); // a paved strip wears slower than a field
}

TEST_CASE("gunship: aircraft state lives in a side table; a strip built later starts empty and gets no old credit") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	CHECK(sizeof(Structure) + sizeof(AttackHeli) + sizeof(Gunship) > sizeof(Structure) + 150); // what walls no longer carry
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	CHECK(g.air_slots() == 1);
	// Any other structure reads as "no aircraft".
	const int cp = g.struct_at[static_cast<size_t>(g.cell_index(g.command_post_cell()))];
	REQUIRE(cp >= 0);
	CHECK_FALSE(g.gunship_of(cp).present());
	CHECK_FALSE(g.heli_of(cp).present());
	CHECK_FALSE(g.heli_of(si).present()); // a strip has no helicopter
	g.gunship_of(cp).kills = 99; // a scratch value: goes nowhere
	CHECK(g.gunship_of(cp).kills == 0);
	// Fire, then lose the strip while shells are in the air.
	const float x = base.x + 200.0f, y = base.y;
	pack(g, x, y, 150, 12.0f);
	g.fuel = 1000.0f;
	REQUIRE(g.gunship_order(at, "orbit", x, y).ok);
	for (int i = 0; i < 120 * 30 && g.gunship_shells().empty(); ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE_FALSE(g.gunship_shells().empty());
	const int killed0 = g.zombies_killed;
	g.damage_structure(si, 1e9f);
	CHECK(g.gunship_strip() == -1);
	for (const GunshipShell &sh : g.gunship_shells()) {
		CHECK(sh.strip == -1);
	}
	// A new strip in the same place takes the same structure slot and the freed table entry.
	g.materials = 5000;
	REQUIRE(g.place("airstrip", at, 0));
	const int si2 = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	CHECK(si2 == si);
	CHECK(g.air_slots() == 1);
	CHECK_FALSE(g.gunship_of(si2).present());
	run(g, 3.0f); // the old shells land: kills count for the rating, not for a sortie
	CHECK(g.zombies_killed > killed0);
	CHECK(g.gunship_of(si2).kills == 0);
	CHECK(g.gunship_shells().empty());
	g.new_game(5);
	CHECK(g.air_slots() == 0);
}

TEST_CASE("gunship: a re-task in the air keeps the remaining station time") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const int si = ready_gunship(g, at);
	const Gunship &gs = g.gunship_of(si);
	g.fuel = 1000.0f;
	REQUIRE(g.gunship_order(at, "orbit", base.x + 100.0f, base.y).ok);
	for (int i = 0; i < 120 * 30 && gs.mode != HeliMode::OnStation; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(gs.mode == HeliMode::OnStation);
	run(g, 20.0f);
	CHECK(gs.station < GUNSHIP_STATION_S - 15.0f);
	const float left = gs.station;
	REQUIRE(g.gunship_order(at, "orbit", base.x + 120.0f, base.y).ok);
	CHECK(gs.station == doctest::Approx(left));
}

// ---------------------------------------------------------------- part 2: the gunner seat
// docs/ARCHITECTURE.md "Air wing: Spectre gunner seat (part 2: thermal view, manual fire, sound)".

namespace {

// A gunship on station over (x, y) (requested first when the strip has none). Returns the strip's
// structure index.
int on_station(Game &g, CellPos at, float x, float y) {
	const int si0 = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	const int si = g.gunship_of(si0).present() ? si0 : ready_gunship(g, at);
	g.fuel = 1000.0f;
	REQUIRE(g.gunship_order(at, "orbit", x, y).ok);
	for (int i = 0; i < 120 * 30 && g.gunship_of(si).mode != HeliMode::OnStation; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.gunship_of(si).mode == HeliMode::OnStation);
	return si;
}

// Steps until gun w of the gunship is reloaded (at most 10 s).
void reload(Game &g, int si, int w) {
	for (int i = 0; i < 300 && g.gunship_of(si).cd[w] > 0.0f; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.gunship_of(si).cd[w] <= 0.0f);
}

} // namespace

TEST_CASE("gunship gunner: the seat only on station; no automatic fire while manned") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	CHECK_FALSE(g.gunship_gunner(at, true)); // no gunship yet
	const int si = ready_gunship(g, at);
	CHECK_FALSE(g.gunship_gunner(at, true)); // parked
	CHECK_FALSE(g.gunship_of(si).gunner);
	const float x = base.x + 260.0f, y = base.y;
	on_station(g, at, x, y);
	pack(g, x, y, 80, 12.0f);
	REQUIRE(g.gunship_gunner(at, true));
	CHECK(g.gunship_of(si).gunner);
	const int ammo[3] = { g.gunship_of(si).ammo[0], g.gunship_of(si).ammo[1], g.gunship_of(si).ammo[2] };
	const std::vector<GameEvent> evs = run(g, 15.0f);
	CHECK(count(evs, GameEvent::GunshipFired) == 0);
	for (int w = 0; w < GUNSHIP_GUNS; ++w) {
		CHECK(g.gunship_of(si).ammo[w] == ammo[w]);
	}
	// Leaving the seat: the guns pick their own targets again.
	REQUIRE(g.gunship_gunner(at, false));
	CHECK_FALSE(g.gunship_of(si).gunner);
	CHECK(count(run(g, 5.0f), GameEvent::GunshipFired) > 0);
	CHECK_FALSE(g.gunship_gunner({ -3, -3 }, true));
}

TEST_CASE("gunship gunner: manned fire hits where aimed, reloads and uses ammo") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const float x = base.x + 260.0f, y = base.y;
	const int si = on_station(g, at, x, y);
	// Two groups inside the zone: the automatic rule would pick the bigger one at the centre; the
	// gunner aims at the small one off-centre.
	pack(g, x, y, 60, 10.0f);
	const float ax = x + 60.0f, ay = y - 40.0f;
	pack(g, ax, ay, 6, 2.0f, 9000u);
	REQUIRE(g.gunship_gunner(at, true));
	const Gunship &gs = g.gunship_of(si);
	for (int w = 0; w < GUNSHIP_GUNS; ++w) {
		reload(g, si, w);
	}
	const int survivors0 = static_cast<int>(g.survivors.size());
	const int h0 = gs.ammo[2];
	const HeliCheck c = g.gunship_fire(at, "h105", ax, ay);
	INFO(c.reason);
	REQUIRE(c.ok);
	CHECK(c.eta == doctest::Approx(gunship_gun(2).flight));
	CHECK(gs.ammo[2] == h0 - 1);
	CHECK(gs.cd[2] == doctest::Approx(gunship_gun(2).reload));
	CHECK(g.gunship_fire(at, "h105", ax, ay).reason == "ERR_RELOADING");
	REQUIRE(!g.gunship_shells().empty());
	const GunshipShell &sh = g.gunship_shells().back();
	CHECK(std::hypot(sh.x - ax, sh.y - ay) <= gunship_gun(2).scatter + 1e-3f);
	std::vector<GameEvent> evs = run(g, 3.0f);
	const GameEvent *imp = find(evs, GameEvent::GunshipImpact);
	REQUIRE(imp != nullptr);
	CHECK(imp->key == "h105");
	CHECK(std::hypot(imp->f - ax, imp->g - ay) <= gunship_gun(2).scatter + 1e-3f);
	CHECK(imp->a >= 4); // the small group is gone
	int big = 0;
	for (size_t k = 0; k < g.horde.capacity(); ++k) {
		big += g.horde.alive[k] && std::hypot(g.horde.x[k] - x, g.horde.y[k] - y) <= 12.0f ? 1 : 0;
	}
	CHECK(big >= 55); // the big one is untouched (no automatic fire while manned)
	CHECK(gs.kills >= imp->a);
	CHECK(count(evs, GameEvent::SurvivorDied) == 0);
	CHECK(static_cast<int>(g.survivors.size()) >= survivors0);
	// g25: a burst of 30 per call.
	const int g0 = gs.ammo[0];
	REQUIRE(g.gunship_fire(at, "g25", x, y).ok);
	CHECK(gs.ammo[0] == g0 - 30);
	CHECK(gs.cd[0] == doctest::Approx(gunship_gun(0).reload));
	// Out of ammo.
	reload(g, si, 1);
	g.gunship_of(si).ammo[1] = 0;
	CHECK(g.gunship_fire(at, "g40", x, y).reason == "ERR_NO_AMMO");
}

TEST_CASE("gunship gunner: fire reasons in order") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float x = base.x + 260.0f, y = base.y;
	CHECK(g.gunship_fire({ -5, 99999 }, "g40", x, y).reason == "ERR_NOT_AIRSTRIP");
	CHECK(g.gunship_fire(at, "g40", x, y).reason == "ERR_NO_GUNSHIP");
	const int si = on_station(g, at, x, y);
	CHECK(g.gunship_fire(at, "g40", x, y).reason == "ERR_NOT_MANNED");
	REQUIRE(g.gunship_gunner(at, true));
	CHECK(g.gunship_fire(at, "nuke", nan, y).reason == "ERR_UNKNOWN_WEAPON");
	CHECK(g.gunship_fire(at, "g40", nan, y).reason == "ERR_OFF_MAP");
	CHECK(g.gunship_fire(at, "g40", -1.0f, y).reason == "ERR_OFF_MAP");
	g.gunship_of(si).cd[1] = 0.5f;
	g.gunship_of(si).ammo[1] = 0;
	CHECK(g.gunship_fire(at, "g40", x - 200.0f, y).reason == "ERR_RELOADING");
	g.gunship_of(si).cd[1] = 0.0f;
	CHECK(g.gunship_fire(at, "g40", x - 200.0f, y).reason == "ERR_NO_AMMO");
	g.gunship_of(si).ammo[1] = 10;
	CHECK(g.gunship_fire(at, "g40", x - GUNSHIP_AIM_R - 1.0f, y).reason == "ERR_OUT_OF_RANGE");
	CHECK(g.gunship_fire(at, "g40", x - GUNSHIP_AIM_R + 1.0f, y).ok); // farther than the zone, inside the aim radius
	CHECK(g.gunship_of(si).ammo[1] == 9);
}

TEST_CASE("gunship gunner: the seat drops on return, at the end of the station and on landing") {
	Game g;
	const Vec2 base = setup(g);
	g.complete_research_now("gunship");
	const CellPos at = strip(g);
	const float x = base.x + 260.0f, y = base.y;
	const int si = on_station(g, at, x, y);
	const Gunship &gs = g.gunship_of(si);
	// Return order.
	REQUIRE(g.gunship_gunner(at, true));
	REQUIRE(g.gunship_order(at, "return", 0.0f, 0.0f).ok);
	CHECK_FALSE(gs.gunner);
	CHECK(g.gunship_fire(at, "g40", x, y).reason == "ERR_NOT_MANNED");
	CHECK_FALSE(g.gunship_gunner(at, true)); // not on station
	// Re-tasked back out: on station again, then the station time runs out.
	REQUIRE(g.gunship_order(at, "orbit", x, y).ok);
	for (int i = 0; i < 120 * 30 && gs.mode != HeliMode::OnStation; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(gs.mode == HeliMode::OnStation);
	REQUIRE(g.gunship_gunner(at, true));
	g.gunship_of(si).station = 0.5f;
	run(g, 1.0f);
	CHECK(gs.mode == HeliMode::Returning);
	CHECK_FALSE(gs.gunner);
	// Home: still not manned after landing.
	std::vector<GameEvent> evs;
	for (int i = 0; i < 300 * 30 && !find(evs, GameEvent::GunshipDone); ++i) {
		g.step(1.0f / 30.0f);
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	REQUIRE(find(evs, GameEvent::GunshipDone) != nullptr);
	CHECK_FALSE(gs.gunner);
	CHECK(g.gunship_fire(at, "g40", x, y).reason == "ERR_NOT_MANNED");
}
