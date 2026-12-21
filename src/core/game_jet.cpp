// Air support: jet strikes (heavy bomb run, fuel-air bomb), called in from High Command for CP once
// `jet_strikes` / `fuel_air_bomb` are researched. A fast jet, its own sortie and cooldown: the scout
// helicopter (game_air.cpp) can be under way at the same time. Contract: docs/ARCHITECTURE.md
// "Air support: jet strikes (heavy bomb run, fuel-air bomb)".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {

struct JetSpec {
	int count;
	float spacing, gap;
	float kill_r, hurt_r, hurt_dmg, struct_r, struct_dmg, tree_r, min_base;
	int cp;
	float scale; // MineBlast render scale (dust)
	Research research;
};

const JetSpec &spec(AirKind k) {
	static const JetSpec HEAVY = { HBOMB_COUNT, HBOMB_SPACING_M, HBOMB_GAP_S, HBOMB_KILL_R, HBOMB_HURT_R, HBOMB_HURT_DMG, HBOMB_STRUCT_R,
		HBOMB_STRUCT_DMG, HBOMB_TREE_R, HBOMB_MIN_BASE_M, HBOMB_CP, 2.0f, Research::JetStrikes };
	static const JetSpec FAE = { 1, 0.0f, 0.0f, FAE_KILL_R, FAE_HURT_R, FAE_HURT_DMG, FAE_STRUCT_R, FAE_STRUCT_DMG, FAE_TREE_R, FAE_MIN_BASE_M,
		FAE_CP, 3.5f, Research::FuelAirBomb };
	return k == AirKind::FuelAir ? FAE : HEAVY;
}

Vec2 unit(Vec2 from, Vec2 to) {
	const float dx = to.x - from.x, dy = to.y - from.y, len = std::hypot(dx, dy);
	if (len < 1e-3f) {
		return Vec2{ 1.0f, 0.0f }; // target on the map edge: any direction along it will do
	}
	return Vec2{ dx / len, dy / len };
}

// Impact point of bomb `k` of `n`: `spacing` apart along the flight line (dir), centred on the target,
// clamped to the map. Shared by the order check and the drop, so the check tests the points that are hit.
Vec2 jet_point(Vec2 t, Vec2 dir, int k, int n, float spacing, float mw, float mh) {
	const float h = (static_cast<float>(k) - 0.5f * static_cast<float>(n - 1)) * spacing;
	return Vec2{ clampf(t.x + dir.x * h, 0.01f, mw - 0.01f), clampf(t.y + dir.y * h, 0.01f, mh - 0.01f) };
}

// Order -> first release: flies in at JET_SPEED and lets go JET_RELEASE_LEAD_M before the target (at
// once when the target is closer than that to the map edge).
float inbound_s(Vec2 from, Vec2 t) { return std::max(0.0f, std::hypot(t.x - from.x, t.y - from.y) - JET_RELEASE_LEAD_M) / JET_SPEED; }

} // namespace

AirCheck Game::can_jet_strike(AirKind k, float x, float y) const {
	const JetSpec &s = spec(k);
	AirCheck c;
	c.cost = s.cp;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool on_map = std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh;
	if (on_map) {
		c.eta = inbound_s(air_entry(x, y), Vec2{ x, y }) + JET_FALL_S; // to the first impact
	}
	const Vec2 base = cp_center();
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!research_done(s.research)) {
		c.reason = "ERR_NOT_RESEARCHED";
	} else if (!on_map) {
		c.reason = "ERR_OFF_MAP";
	} else if (std::hypot(x - base.x, y - base.y) < s.min_base) {
		c.reason = "ERR_TOO_CLOSE_TO_BASE";
	} else if (jet_hits_own(k, x, y)) {
		c.reason = "ERR_BOMB_HITS_OWN";
	} else if (jet_.phase > 0 || jet_cooldown_ > 0.0f || !jet_bombs_.empty()) {
		c.reason = "ERR_FLIGHT_BUSY";
	} else if (cp < static_cast<float>(c.cost)) {
		c.reason = "ERR_NO_CP";
	} else {
		c.ok = true;
	}
	return c;
}

// Same rule as bomb_hits_own, per impact point with this kind's radii.
// TODO(DevPiet): the click tool calls can_air_support per mouse move; 4 points x (cells + every soldier,
// survivor, vehicle) is fine now, one pass over the people against all points would be cheaper.
bool Game::jet_hits_own(AirKind k, float x, float y) const {
	const JetSpec &s = spec(k);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const Vec2 t{ x, y }, dir = unit(air_entry(x, y), t);
	for (int i = 0; i < s.count; ++i) {
		if (own_in_blast(jet_point(t, dir, i, s.count, s.spacing, mw, mh), s.struct_r, s.hurt_r)) {
			return true;
		}
	}
	return false;
}

void Game::start_jet(AirKind k, float x, float y, float eta) {
	JetFlight f;
	f.kind = k;
	f.phase = 1;
	f.from = air_entry(x, y);
	f.target = Vec2{ x, y };
	f.dir = unit(f.from, f.target);
	f.in_s = inbound_s(f.from, f.target);
	f.count = spec(k).count;
	f.x = f.from.x;
	f.y = f.from.y;
	f.alt = JET_ALT;
	f.yaw = yaw_of(f.dir.x, f.dir.y);
	jet_ = f;
	GameEvent e;
	e.type = GameEvent::AirSupportInbound;
	e.key = air_kind_id(k);
	e.f = eta;
	events.push_back(e);
}

float Game::jet_eta() const { return jet_.phase == 1 ? std::max(0.0f, jet_.in_s + JET_FALL_S - jet_.t) : 0.0f; }

void Game::update_jet(float dt) {
	jet_cooldown_ = std::max(0.0f, jet_cooldown_ - dt);
	jet_noise_t_ = std::max(0.0f, jet_noise_t_ - dt);
	JetFlight &f = jet_;
	if (f.phase == 0) {
		return;
	}
	const JetSpec &s = spec(f.kind);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	f.t += dt;
	// Release: bomb k leaves the racks at in_s + k * gap, from where the jet is at that moment.
	while (f.released < f.count && f.t >= f.in_s + static_cast<float>(f.released) * s.gap) {
		const float tr = f.in_s + static_cast<float>(f.released) * s.gap;
		JetBomb b;
		b.from = Vec2{ f.from.x + f.dir.x * JET_SPEED * tr, f.from.y + f.dir.y * JET_SPEED * tr };
		b.to = jet_point(f.target, f.dir, f.released, f.count, s.spacing, mw, mh);
		b.t = f.t - tr;
		b.x = b.from.x;
		b.y = b.from.y;
		b.alt = JET_ALT;
		jet_bombs_.push_back(b);
		if (f.released == 0) { // the pass is loud: the dead hear it at the target
			jet_noise_t_ = JET_NOISE_S;
			jet_noise_at_ = f.target;
		}
		++f.released;
	}
	f.phase = f.released == 0 ? 1 : (f.released < f.count ? 2 : 3);
	if (f.phase == 3) {
		f.out_t += dt;
	}
	f.x = f.from.x + f.dir.x * JET_SPEED * f.t;
	f.y = f.from.y + f.dir.y * JET_SPEED * f.t;
	f.alt = JET_ALT + (f.phase == 3 ? JET_CLIMB_MS * f.out_t : 0.0f);
	// Falling bombs: along the flight line from the release point to the impact point, dropping
	// faster as they go; each goes off on its point after JET_FALL_S.
	for (size_t i = 0; i < jet_bombs_.size();) {
		JetBomb &b = jet_bombs_[i];
		b.t += dt;
		if (b.t < JET_FALL_S) {
			const float u = b.t / JET_FALL_S;
			b.x = b.from.x + (b.to.x - b.from.x) * u;
			b.y = b.from.y + (b.to.y - b.from.y) * u;
			b.alt = JET_ALT * (1.0f - u * u);
			++i;
			continue;
		}
		const Vec2 p = b.to;
		jet_bombs_.erase(jet_bombs_.begin() + static_cast<std::ptrdiff_t>(i));
		jet_blast(p.x, p.y);
		++f.landed;
		if (game_over) {
			return;
		}
		if (f.landed == f.count) {
			// The site holds the survivors of the strike for a while, like a bomb run.
			add_lure(f.target.x, f.target.y, BOMB_LURE_S, BOMB_PULL_M, false);
			GameEvent e;
			e.type = GameEvent::JetStrikeDone;
			e.key = air_kind_id(f.kind);
			e.a = f.kills;
			e.f = f.target.x;
			e.g = f.target.y;
			events.push_back(e);
		}
	}
	// Gone: past the map edge (or long enough out) with every bomb down. Cooldown from now.
	const bool off = f.x < -JET_EXIT_M || f.y < -JET_EXIT_M || f.x > mw + JET_EXIT_M || f.y > mh + JET_EXIT_M;
	if (f.phase == 3 && f.landed == f.count && (off || f.out_t >= JET_OUT_MAX_S)) {
		jet_ = JetFlight();
		jet_cooldown_ = JET_COOLDOWN_S;
	}
}

void Game::jet_blast(float x, float y) {
	const JetSpec &s = spec(jet_.kind);
	const int kills = blast_damage(x, y, s.kill_r, s.hurt_r, s.hurt_dmg, true, s.struct_r, s.struct_dmg, "DEATH_BOMB");
	jet_.kills += kills;
	fell_trees(x, y, s.tree_r);
	MineBlast b; // flash, dust and light like a bomb, bigger
	b.x = x;
	b.y = y;
	b.bomb = true;
	b.scale = s.scale;
	blasts_.push_back(b);
	GameEvent e;
	e.type = GameEvent::BombBlast;
	e.key = air_kind_id(jet_.kind);
	e.f = x;
	e.g = y;
	e.a = kills;
	events.push_back(e);
}

// Forest cells with a centre within r lose their trees (grass with stumps, as forest clearing; no wood).
// A marked clearing cell stays marked: the next repair scan drops it from the queue and refunds it.
int Game::fell_trees(float x, float y, float r) {
	const int rc = static_cast<int>(std::ceil(r / CELL)) + 1;
	const int cx = static_cast<int>(x / CELL), cy = static_cast<int>(y / CELL);
	int n = 0;
	for (int oy = -rc; oy <= rc; ++oy) {
		for (int ox = -rc; ox <= rc; ++ox) {
			const CellPos c{ cx + ox, cy + oy };
			if (!in_bounds(c)) {
				continue;
			}
			const size_t i = static_cast<size_t>(cell_index(c));
			const Vec2 q = cell_center(c.x, c.y);
			if (terrain.cells[i] != Terrain::Forest || std::hypot(q.x - x, q.y - y) > r) {
				continue;
			}
			terrain.clear_trees(c.x, c.y);
			if (clearing_[i] != 1) {
				clearing_[i] = 2;
			}
			cleared_cells_.push_back(static_cast<int>(i));
			++n;
		}
	}
	if (n > 0) {
		++clearing_version_;
		// TODO(DevPiet): also flushes the crew's pending batch early, and 4 heavy bombs flush 4 times in
		// one second (4 tree-chunk rebuilds in the renderer); one flush per strike would do.
		flush_clearing(); // trees_version + flow field at once (a blast, not a crew)
	}
	return n;
}

} // namespace dp
