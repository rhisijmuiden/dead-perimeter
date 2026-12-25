// Smoke in the simulation (docs/ARCHITECTURE.md "Smoke in the simulation"): the cloud pool (depth,
// fade, expiry, cap, kept columns), shooters (no new target through dense smoke, hit penalty through
// thin smoke, thermal sights), the dead and bright lights, fog of war and drones, and the spawn hooks
// (impacts, burning buildings, wrecks).
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "game.h"
#include "smoke.h"
#include "turret.h"

using namespace dp;

namespace {

void settle(SmokeField &f) {
	f.update(SMOKE_FADE_IN_S + 0.01f, 0.0f, 0.0f); // past the fade-in, no wind
}

void run(Game &g, float seconds, bool clear_horde = true) {
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear_horde) {
			g.horde.clear();
		}
		g.events.clear();
		g.shots.clear();
	}
}

CellPos free_cell(const Game &g, int min_dist) {
	const CellPos cp = g.command_post_cell();
	for (int r = min_dist; r < 40; ++r) {
		for (int dy = -r; dy <= r; ++dy) {
			for (int dx = -r; dx <= r; ++dx) {
				if (std::abs(dx) != r && std::abs(dy) != r) {
					continue;
				}
				const CellPos c{ cp.x + dx, cp.y + dy };
				bool ok = true;
				for (int oy = -1; oy <= 1 && ok; ++oy) {
					for (int ox = -3; ox <= 3 && ok; ++ox) {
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

} // namespace

TEST_CASE("smoke field: depth through the centre, at an offset, summed, and the point depth") {
	SmokeField f;
	f.reset(768.0f, 768.0f);
	CHECK_FALSE(f.any());
	CHECK(f.depth(0.0f, 0.0f, 100.0f, 100.0f) == 0.0f);
	REQUIRE(f.spawn(100.0f, 100.0f, 5.0f, 1.2f, 60.0f, SmokeKind::Bank, 0.0f) >= 0);
	CHECK(f.count() == 1);
	// Fades in: nothing at spawn time.
	CHECK(f.depth(80.0f, 100.0f, 120.0f, 100.0f) == 0.0f);
	settle(f);
	CHECK(f.depth(80.0f, 100.0f, 120.0f, 100.0f) == doctest::Approx(1.2f).epsilon(0.01));
	CHECK(f.blocks(80.0f, 100.0f, 120.0f, 100.0f));
	// Offset 4 m on a 5 m cloud: 1.2 * sqrt(1 - 0.64) = 0.72.
	CHECK(f.depth(80.0f, 104.0f, 120.0f, 104.0f) == doctest::Approx(0.72f).epsilon(0.01));
	CHECK_FALSE(f.blocks(80.0f, 104.0f, 120.0f, 104.0f));
	// A segment that ends inside the cloud only counts what it crosses (half).
	CHECK(f.depth(80.0f, 100.0f, 100.0f, 100.0f) == doctest::Approx(0.6f).epsilon(0.01));
	// Missing it entirely, or far away.
	CHECK(f.depth(80.0f, 110.0f, 120.0f, 110.0f) == 0.0f);
	CHECK(f.depth(300.0f, 300.0f, 340.0f, 300.0f) == 0.0f);
	CHECK(f.point_depth(100.0f, 100.0f) == doctest::Approx(1.2f).epsilon(0.01));
	CHECK(f.point_depth(120.0f, 100.0f) == 0.0f);
	// Two thin clouds in a row add up past the threshold.
	SmokeField g;
	g.reset(768.0f, 768.0f);
	g.spawn(100.0f, 100.0f, 4.0f, 0.6f, 60.0f, SmokeKind::Bank, 0.0f);
	g.spawn(112.0f, 100.0f, 4.0f, 0.6f, 60.0f, SmokeKind::Bank, 0.0f);
	settle(g);
	CHECK(g.depth(90.0f, 100.0f, 100.0f, 100.0f) < SMOKE_BLOCK);
	CHECK(g.blocks(90.0f, 100.0f, 130.0f, 100.0f));
	// Hit multiplier: none below SMOKE_THIN, 1 - 0.5 depth up to the block threshold.
	CHECK(SmokeField::hit_mult(0.0f) == 1.0f);
	CHECK(SmokeField::hit_mult(SMOKE_THIN * 0.5f) == 1.0f);
	CHECK(SmokeField::hit_mult(0.5f) == doctest::Approx(0.75f));
	CHECK(SmokeField::hit_mult(5.0f) == doctest::Approx(1.0f - SMOKE_HIT_PENALTY));
	// Junk input is ignored.
	CHECK(f.spawn(NAN, 1.0f, 3.0f, 1.0f, 10.0f, SmokeKind::Bank) == -1);
	CHECK(f.spawn(1.0f, 1.0f, 0.0f, 1.0f, 10.0f, SmokeKind::Bank) == -1);
	CHECK(f.spawn(1.0f, 1.0f, 3.0f, 1.0f, -1.0f, SmokeKind::Bank) == -1);
	CHECK(f.depth(NAN, 0.0f, 100.0f, 100.0f) == 0.0f);
}

TEST_CASE("smoke field: clouds thin out, grow, drift and expire; the cap holds") {
	SmokeField f;
	f.reset(768.0f, 768.0f);
	REQUIRE(f.spawn(200.0f, 200.0f, 6.0f, 1.1f, 37.0f, SmokeKind::Bank) >= 0);
	settle(f);
	const float d0 = f.point_depth(200.0f, 200.0f);
	CHECK(d0 == doctest::Approx(1.1f).epsilon(0.01));
	// Wind east 2 m/s: drifts SMOKE_DRIFT * 2 m/s.
	for (int i = 0; i < 30 * 20; ++i) {
		f.update(1.0f / 30.0f, 2.0f, 0.0f);
	}
	const SmokeCloud &c = f.clouds()[0];
	REQUIRE(c.alive);
	CHECK(c.x == doctest::Approx(200.0f + 2.0f * SMOKE_DRIFT * (20.0f + SMOKE_FADE_IN_S + 0.01f) - 2.0f * SMOKE_DRIFT * (SMOKE_FADE_IN_S + 0.01f)).epsilon(0.01));
	CHECK(c.r > 6.0f);
	CHECK(c.dn < 1.1f); // past half its life: thinning
	for (int i = 0; i < 30 * 20; ++i) {
		f.update(1.0f / 30.0f, 2.0f, 0.0f);
	}
	CHECK(f.count() == 0);
	CHECK_FALSE(f.any());
	CHECK(f.depth(150.0f, 200.0f, 300.0f, 200.0f) == 0.0f);
	// Cap: 100 spawns leave SMOKE_MAX clouds; the newest replace the weakest.
	for (int i = 0; i < 100; ++i) {
		f.spawn(10.0f + 7.0f * static_cast<float>(i), 300.0f, 3.0f, 0.5f + 0.01f * static_cast<float>(i), 30.0f, SmokeKind::Bank);
		f.update(0.1f, 0.0f, 0.0f);
	}
	CHECK(f.count() == SMOKE_MAX);
	int alive = 0;
	bool newest = false;
	for (int i = 0; i < SMOKE_MAX; ++i) {
		alive += f.clouds()[i].alive ? 1 : 0;
		newest = newest || (f.clouds()[i].alive && std::fabs(f.clouds()[i].x - (10.0f + 7.0f * 99.0f)) < 0.01f);
	}
	CHECK(alive == SMOKE_MAX);
	CHECK(newest);
}

TEST_CASE("smoke field: a kept column follows its source and fades once the fire is out") {
	SmokeField f;
	f.reset(768.0f, 768.0f);
	for (int i = 0; i < 300; ++i) { // 10 s burning
		REQUIRE(f.keep(77u, 100.0f, 100.0f, 6.0f, 1.0f, SmokeKind::Column) >= 0);
		f.update(1.0f / 30.0f, 3.0f, 0.0f);
	}
	CHECK(f.count() == 1);
	CHECK(f.clouds()[0].x == doctest::Approx(100.0f)); // held in place while kept
	CHECK(f.point_depth(100.0f, 100.0f) == doctest::Approx(1.0f).epsilon(0.01));
	// Kept clouds are never evicted by free ones.
	for (int i = 0; i < 2 * SMOKE_MAX; ++i) {
		f.spawn(300.0f, 300.0f, 2.0f, 0.3f, 5.0f, SmokeKind::Bank);
	}
	f.keep(77u, 100.0f, 100.0f, 6.0f, 1.0f, SmokeKind::Column);
	f.update(1.0f / 30.0f, 3.0f, 0.0f);
	CHECK(f.point_depth(100.0f, 100.0f) == doctest::Approx(1.0f).epsilon(0.01));
	f.clear();
	f.keep(77u, 100.0f, 100.0f, 6.0f, 1.0f, SmokeKind::Column);
	settle(f);
	f.keep(77u, 100.0f, 100.0f, 6.0f, 1.0f, SmokeKind::Column);
	f.update(1.0f / 30.0f, 0.0f, 0.0f);
	// Out: no more keep() calls. The radius must not jump when the fire goes out.
	const float r_lit = f.clouds()[0].r;
	f.update(1.0f / 30.0f, 0.0f, 0.0f);
	CHECK(f.clouds()[0].r == doctest::Approx(r_lit).epsilon(0.02));
	for (int i = 0; i < static_cast<int>(SMOKE_KEPT_FADE_S * 0.5f * 30.0f); ++i) {
		f.update(1.0f / 30.0f, 0.0f, 0.0f);
	}
	CHECK(f.count() == 1);
	CHECK(f.point_depth(100.0f, 100.0f) < 0.6f);
	for (int i = 0; i < static_cast<int>(SMOKE_KEPT_FADE_S * 0.6f * 30.0f); ++i) {
		f.update(1.0f / 30.0f, 0.0f, 0.0f);
	}
	CHECK(f.count() == 0);
}

TEST_CASE("smoke: an MG cannot pick a target through dense smoke, can through thin smoke with a penalty") {
	// Walker 30 m north of the turret, in its arc.
	auto setup = [](Horde &h, MgTurret &t) {
		t.reset(100.0f, 100.0f, rotation_to_yaw(0));
		h.spawn(100.0f, 70.0f, 0.0f, 1);
	};
	SmokeField dense, thin;
	dense.reset(768.0f, 768.0f);
	thin.reset(768.0f, 768.0f);
	dense.spawn(100.0f, 85.0f, 5.0f, 1.3f, 120.0f, SmokeKind::Bank, 0.0f);
	thin.spawn(100.0f, 85.0f, 5.0f, 0.6f, 120.0f, SmokeKind::Bank, 0.0f);
	settle(dense);
	settle(thin);
	{
		Horde h;
		MgTurret t;
		setup(h, t);
		MgMods m;
		m.smoke = &dense;
		int ammo = 1000;
		Rng rng(3);
		for (int i = 0; i < 90; ++i) {
			t.update(1.0f / 30.0f, h, false, ammo, rng, nullptr, 0, m);
		}
		CHECK(t.target == -1);
		CHECK(ammo == 1000);
		// A second walker beside the cloud is picked instead.
		h.spawn(115.0f, 72.0f, 0.0f, 2);
		CHECK(t.pick_target(h, &dense) == 1);
		CHECK(t.pick_target(h) == 0); // without smoke: the nearer one
	}
	// Thin smoke: it fires, but hits less often than in clear air (same rng seed, many rounds).
	auto hits = [&](const SmokeField *smoke) {
		int total = 0, rounds = 0;
		for (int rep = 0; rep < 40; ++rep) {
			Horde h;
			MgTurret t;
			setup(h, t);
			h.hp[0] = 1e9f; // never dies
			MgMods m;
			m.smoke = smoke;
			int ammo = 100000;
			Rng rng(100u + static_cast<uint64_t>(rep));
			for (int i = 0; i < 300; ++i) {
				const MgTurret::Result r = t.update(1.0f / 30.0f, h, false, ammo, rng, nullptr, 0, m);
				total += r.hits;
				rounds += r.rounds;
			}
		}
		return static_cast<float>(total) / static_cast<float>(std::max(1, rounds));
	};
	const float clear = hits(nullptr), through = hits(&thin);
	CHECK(clear == doctest::Approx(MG_HIT_CHANCE).epsilon(0.08));
	CHECK(through == doctest::Approx(MG_HIT_CHANCE * SmokeField::hit_mult(0.6f)).epsilon(0.1));
	CHECK(through < clear * 0.85f);
}

TEST_CASE("smoke: soldiers in the game do not pick walkers behind dense smoke") {
	// A rifle squad guarding a spot, walkers held 20 m east of it; with and without a dense cloud between.
	auto scene = [](bool smoke) {
		Game g;
		g.new_game(42);
		g.set_fog_of_war(false);
		const CellPos c = free_cell(g, 8);
		REQUIRE(c.x >= 0);
		const Vec2 at = cell_center(c.x, c.y);
		const int sq = g.debug_spawn_squad(SquadKind::Rifle, at.x, at.y);
		REQUIRE(sq > 0);
		REQUIRE(g.order_squad(sq, "guard", c, { 0, 0 }));
		for (Soldier &so : g.squad_mut(sq)->soldiers) {
			so.x = so.tx = so.gx;
			so.y = so.ty = so.gy;
		}
		run(g, 1.0f);
		if (smoke) {
			g.debug_smoke(at.x + 10.0f, at.y, 6.0f, 2.0f, 600.0f);
			run(g, SMOKE_FADE_IN_S + 0.2f);
			CHECK(g.smoke_blocks(at.x, at.y, at.x + 20.0f, at.y));
		}
		int fired = 0;
		for (int i = 0; i < 120; ++i) {
			if (g.horde.alive_count < 5) {
				for (int k = 0; k < 5; ++k) {
					g.horde.spawn(at.x + 20.0f, at.y - 1.0f + 0.5f * static_cast<float>(k), 0.0f, 10u + static_cast<uint32_t>(k));
				}
			}
			g.step(1.0f / 30.0f);
			for (const ShotEvent &sh : g.shots) {
				fired += sh.source == ShotEvent::Soldier ? 1 : 0;
			}
			g.events.clear();
			g.shots.clear();
			for (size_t k = 0; k < g.horde.capacity(); ++k) { // hold them in place
				if (g.horde.alive[k]) {
					g.horde.x[k] = at.x + 20.0f;
					g.horde.y[k] = at.y - 1.0f + 0.5f * static_cast<float>(k % 5);
				}
			}
		}
		return fired;
	};
	CHECK(scene(false) > 0);
	CHECK(scene(true) == 0); // nothing fired through the smoke
}

TEST_CASE("smoke: a walker is not drawn to a searchlight behind dense smoke") {
	Game g;
	g.new_game(42);
	g.materials = 1000;
	const CellPos c = free_cell(g, 6);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("generator", c, 0));
	const CellPos l{ c.x + 2, c.y };
	REQUIRE(g.place("searchlight", l, 2)); // facing east
	g.skip_to_night();
	run(g, 2.0f);
	const Structure *s = g.structure_at(l);
	REQUIRE(s);
	REQUIRE(s->running);
	const Vec2 lc = s->center();
	const float wx = lc.x + 41.0f, wy = lc.y; // ~15-22 m past the pool, ~45 m from the generator
	CHECK(g.debug_drawn_to_light(wx, wy));
	// A dense cloud between the walker and the pool: the light is not seen.
	g.debug_smoke(lc.x + 34.0f, lc.y, 6.0f, 4.0f, 600.0f);
	run(g, SMOKE_FADE_IN_S + 0.2f);
	CHECK_FALSE(g.debug_drawn_to_light(wx, wy));
	// Sound is not stopped by smoke: next to the generator it still pulls.
	const Vec2 gc = g.structure_at(c)->center();
	g.debug_smoke(gc.x + 8.0f, gc.y, 6.0f, 4.0f, 600.0f);
	run(g, SMOKE_FADE_IN_S + 0.2f);
	CHECK(g.debug_drawn_to_light(gc.x + 16.0f, gc.y));
}

TEST_CASE("smoke: fog of war and drones do not see into dense smoke; motion sensors do") {
	Game g;
	g.new_game(42);
	g.set_fog_of_war(true);
	g.materials = 1000;
	const CellPos c = free_cell(g, 8);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("generator", c, 0));
	const Vec2 at = g.structure_at(c)->center();
	run(g, 1.0f);
	REQUIRE(g.point_seen(at.x, at.y)); // own structure: seen by day
	g.debug_smoke(at.x, at.y, 8.0f, 2.0f, 600.0f);
	run(g, SMOKE_FADE_IN_S + 0.5f);
	CHECK(g.smoke_hides(at.x, at.y));
	CHECK_FALSE(g.point_seen(at.x, at.y));
	// A powered motion sensor: sees movement through smoke.
	g.complete_research_now("motion_sensors");
	const PlaceCheck pc = g.can_place("motion_sensor", { c.x + 3, c.y }, 0);
	INFO(pc.reason);
	REQUIRE(pc.valid);
	REQUIRE(g.place("motion_sensor", { c.x + 3, c.y }, 0));
	run(g, 1.0f);
	REQUIRE(g.structure_at({ c.x + 3, c.y })->powered);
	CHECK(g.point_seen(at.x, at.y));
}

TEST_CASE("smoke: big impacts, burning buildings and wrecks spawn clouds where the FX draws smoke") {
	Game g;
	g.new_game(42);
	CHECK(g.smoke().count() == 0);
	auto impact = [&](GameEvent::Type t, Kind k, const char *key, float x, float y) {
		GameEvent e;
		e.type = t;
		e.kind = k;
		e.key = key;
		e.f = x;
		e.g = y;
		g.debug_smoke_event(e);
	};
	// The FX smoke banks: 105 mm and up, bombs; mortar a little; 40 mm / rockets none.
	impact(GameEvent::GunshipImpact, Kind::None, "g40", 300.0f, 300.0f);
	impact(GameEvent::GunshipImpact, Kind::None, "g25", 300.0f, 300.0f);
	impact(GameEvent::HeliRocket, Kind::None, "", 300.0f, 300.0f);
	CHECK(g.smoke().count() == 0);
	impact(GameEvent::ArtilleryImpact, Kind::Howitzer, "", 300.0f, 300.0f);
	impact(GameEvent::ArtilleryImpact, Kind::MortarPit, "", 400.0f, 300.0f);
	impact(GameEvent::GunshipImpact, Kind::None, "h105", 500.0f, 300.0f);
	impact(GameEvent::BombBlast, Kind::None, "fuel_air_bomb", 300.0f, 500.0f);
	CHECK(g.smoke().count() == 4);
	float r155 = 0.0f, rmortar = 0.0f, dmortar = 0.0f, rfae = 0.0f;
	for (int i = 0; i < SMOKE_MAX; ++i) {
		const SmokeCloud &cl = g.smoke().clouds()[i];
		if (!cl.alive) {
			continue;
		}
		if (cl.x == 300.0f && cl.y == 300.0f) {
			r155 = cl.r;
		} else if (cl.x == 400.0f) {
			rmortar = cl.r;
			dmortar = cl.density;
		} else if (cl.y == 500.0f) {
			rfae = cl.r;
		}
	}
	CHECK(r155 == doctest::Approx(SMOKE_155.r));
	CHECK(rmortar == doctest::Approx(SMOKE_MORTAR.r));
	CHECK(dmortar < SMOKE_BLOCK);
	CHECK(rfae == doctest::Approx(SMOKE_FAE.r));
	run(g, SMOKE_FAE.life + 1.0f);
	CHECK(g.smoke().count() == 0); // all expired
	// Illumination bursts high up: no ground smoke. An MLRS rocket lands like a 105 mm round.
	impact(GameEvent::ArtilleryImpact, Kind::Howitzer, "howitzer_illum", 300.0f, 300.0f);
	impact(GameEvent::ArtilleryImpact, Kind::MortarPit, "mortar_illum", 300.0f, 300.0f);
	CHECK(g.smoke().count() == 0);
	impact(GameEvent::ArtilleryImpact, Kind::None, "mlrs", 300.0f, 300.0f);
	CHECK(g.smoke().count() == 1);
	CHECK(g.smoke().clouds()[0].r == doctest::Approx(SMOKE_105.r));
	run(g, SMOKE_105.life + 1.0f);
	CHECK(g.smoke().count() == 0);
	// Burning building: a 2+ cell structure below 30 % HP (k > 0.3) makes a dense column downwind.
	g.materials = 5000;
	g.set_auto_repair(false);
	const CellPos c = free_cell(g, 8);
	REQUIRE(c.x >= 0);
	REQUIRE(g.place("tent", c, 0));
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	REQUIRE(si >= 0);
	Structure &t = g.structures[static_cast<size_t>(si)];
	REQUIRE(std::max(t.w, t.h) >= 2);
	t.hp = 0.05f * t.max_hp;
	run(g, 3.0f);
	CHECK(g.smoke().count() == 2); // column + plume
	const Vec2 tc = t.center();
	float best = 0.0f;
	for (int i = 0; i < SMOKE_MAX; ++i) {
		const SmokeCloud &cl = g.smoke().clouds()[i];
		if (cl.alive && cl.kind == SmokeKind::Column) {
			best = std::max(best, cl.dn);
			const float dx = cl.x - tc.x, dy = cl.y - tc.y;
			CHECK(std::sqrt(dx * dx + dy * dy) < 40.0f);
		}
	}
	CHECK(best >= SMOKE_BLOCK);
	// Repaired: the column stops being fed and is gone a while later.
	t.hp = t.max_hp;
	run(g, SMOKE_KEPT_FADE_S + 1.0f);
	CHECK(g.smoke().count() == 0);
	// Destroyed: a collapse cloud and a rooted wreck column (and the burning column fades).
	g.damage_structure(si, 1e9f);
	g.step(1.0f / 30.0f);
	int collapse = 0, wreck = 0;
	for (int i = 0; i < SMOKE_MAX; ++i) {
		const SmokeCloud &cl = g.smoke().clouds()[i];
		collapse += cl.alive && cl.kind == SmokeKind::Collapse ? 1 : 0;
		wreck += cl.alive && cl.kind == SmokeKind::Wreck ? 1 : 0;
	}
	CHECK(collapse == 1);
	CHECK(wreck == 1);
	// new_game clears it (transient: never saved).
	g.new_game(43);
	CHECK(g.smoke().count() == 0);
}

TEST_CASE("smoke: thermal sights (gunship view, attack helicopter gun) are not stopped by smoke") {
	Game g;
	g.new_game(42);
	const CellPos cp = g.command_post_cell();
	for (int y = cp.y - 60; y <= cp.y + 60; ++y) { // open ground for the strip and the orbit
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
	g.set_fog_of_war(true);
	g.complete_research_now("gunship");
	const CellPos at{ cp.x + 12, cp.y - 18 };
	g.materials = 5000;
	REQUIRE(g.place("airstrip", at, 0));
	run(g, 2.0f);
	g.cp = 1000.0f;
	REQUIRE(g.request_gunship(at).ok);
	const int si = g.struct_at[static_cast<size_t>(g.cell_index(at))];
	for (int i = 0; i < 180 * 30 && g.gunship_of(si).mode != HeliMode::Parked; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.gunship_of(si).mode == HeliMode::Parked);
	const float tx = (static_cast<float>(cp.x) + 1.0f) * CELL + 120.0f, ty = (static_cast<float>(cp.y) + 1.0f) * CELL;
	g.fuel = 1000.0f;
	REQUIRE(g.gunship_order(at, "orbit", tx, ty).ok);
	for (int i = 0; i < 120 * 30 && g.gunship_of(si).mode != HeliMode::OnStation; ++i) {
		g.step(1.0f / 30.0f);
		g.events.clear();
	}
	REQUIRE(g.gunship_of(si).mode == HeliMode::OnStation);
	g.horde.clear();
	run(g, 0.5f);
	REQUIRE(g.point_seen(tx, ty));
	// Dense smoke over the orbit centre: eyes would lose it, the thermal view does not.
	g.debug_smoke(tx, ty, 10.0f, 3.0f, 600.0f);
	run(g, SMOKE_FADE_IN_S + 0.5f);
	REQUIRE(g.smoke_hides(tx, ty));
	CHECK(g.point_seen(tx, ty));
	// The attack helicopter's gun: a quarter of the depth (a cloud of depth 1.2 costs 15 %, not 50 %).
	CHECK(SmokeField::hit_mult(1.2f * SMOKE_THERMAL_MULT) == doctest::Approx(0.85f));
	CHECK(SmokeField::hit_mult(1.2f) == doctest::Approx(1.0f - SMOKE_HIT_PENALTY));
}
