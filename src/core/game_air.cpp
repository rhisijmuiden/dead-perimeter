// Air support: the scout helicopter's payloads (decoy drop, bomb run), called in from High Command for
// CP once `heli_payload` is researched. Contract: docs/ARCHITECTURE.md "Air support: decoy drop and
// bomb run". Decoys and bomb sites are lures: walkers near them join a roam group (game_detect.cpp)
// that is held at the lure until it goes quiet, then roams on.
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

static_assert(SCOUT_OVER_S > BOMB_GAP_S, "the scout leaves after the second bomb");

namespace {

float smoothstep01(float t) {
	t = clampf(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float leg_s(const SupplyFlight &f) { return std::max(0.5f, std::hypot(f.landing.x - f.from.x, f.landing.y - f.from.y) / SCOUT_SPEED); }

// Bomb `k` (0 first, 1 second) of a run from `from` to target `t`: BOMB_SPACING_M apart along the
// flight line, centred on the target, clamped to the map (mw x mh). Shared by the drop and the order
// check, so the check tests exactly the points that are hit.
Vec2 bomb_point(Vec2 from, Vec2 t, int k, float mw, float mh) {
	const float len = std::max(1e-3f, std::hypot(t.x - from.x, t.y - from.y));
	const float dx = (t.x - from.x) / len, dy = (t.y - from.y) / len, h = BOMB_SPACING_M * (k == 0 ? -0.5f : 0.5f);
	return Vec2{ clampf(t.x + dx * h, 0.01f, mw - 0.01f), clampf(t.y + dy * h, 0.01f, mh - 0.01f) };
}

} // namespace

const char *air_kind_id(AirKind k) {
	switch (k) {
		case AirKind::Lure:
			return "lure_drop";
		case AirKind::Bomb:
			return "bomb_run";
		case AirKind::HeavyBomb:
			return "heavy_bomb_run";
		case AirKind::FuelAir:
			return "fuel_air_bomb";
		default:
			return "";
	}
}

AirKind air_kind_from_id(const std::string &id) {
	if (id == "lure_drop") {
		return AirKind::Lure;
	}
	if (id == "bomb_run") {
		return AirKind::Bomb;
	}
	if (id == "heavy_bomb_run") {
		return AirKind::HeavyBomb;
	}
	if (id == "fuel_air_bomb") {
		return AirKind::FuelAir;
	}
	return AirKind::None;
}

void Game::reset_air() {
	scout_ = ScoutFlight();
	air_cooldown_ = 0.0f;
	lures_.clear();
	next_lure_id_ = 1;
	lure_attr_from_ = 0;
	jet_ = JetFlight();
	jet_bombs_.clear();
	jet_cooldown_ = 0.0f;
	jet_noise_t_ = 0.0f;
	jet_noise_at_ = Vec2();
	jet_cut_.clear();
}

Vec2 Game::air_entry(float x, float y) const {
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const float dw = x, de = mw - x, dn = y, ds = mh - y;
	const float m = std::min(std::min(dw, de), std::min(dn, ds));
	if (m == dw) {
		return Vec2{ 0.0f, y };
	}
	if (m == de) {
		return Vec2{ mw, y };
	}
	if (m == dn) {
		return Vec2{ x, 0.0f };
	}
	return Vec2{ x, mh };
}

float Game::scout_eta() const { return scout_.phase == 1 ? std::max(0.0f, leg_s(scout_) - scout_.t) : 0.0f; }

Vec2 Game::roam_target(int slot) const {
	if (slot < 0 || slot >= ROAM_SLOTS || !roam_[slot].active || roam_[slot].wp >= roam_[slot].waypoints.size()) {
		return Vec2{ -1.0f, -1.0f };
	}
	return roam_[slot].waypoints[roam_[slot].wp];
}

AirCheck Game::can_air_support(const std::string &kind, float x, float y) const {
	const AirKind k = air_kind_from_id(kind);
	if (air_kind_is_jet(k)) {
		return can_jet_strike(k, x, y); // game_jet.cpp
	}
	AirCheck c;
	c.cost = k == AirKind::Bomb ? AIR_BOMB_CP : (k == AirKind::Lure ? AIR_LURE_CP : 0);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool on_map = std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh;
	if (on_map) {
		const Vec2 e = air_entry(x, y);
		c.eta = std::max(0.5f, std::hypot(x - e.x, y - e.y) / SCOUT_SPEED);
	}
	const Vec2 base = cp_center();
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (k == AirKind::None) {
		c.reason = "ERR_UNKNOWN_ORDER";
	} else if (!research_done(Research::HeliPayload)) {
		c.reason = "ERR_NOT_RESEARCHED";
	} else if (!on_map) {
		c.reason = "ERR_OFF_MAP";
	} else if (k == AirKind::Bomb && std::hypot(x - base.x, y - base.y) < BOMB_MIN_BASE_M) {
		c.reason = "ERR_TOO_CLOSE_TO_BASE";
	} else if (k == AirKind::Lure && std::hypot(x - base.x, y - base.y) < DECOY_MIN_BASE_M) {
		c.reason = "ERR_DECOY_TOO_CLOSE";
	} else if (k == AirKind::Bomb && bomb_hits_own(x, y)) {
		c.reason = "ERR_BOMB_HITS_OWN";
	} else if (scout_.phase > 0 || air_cooldown_ > 0.0f) {
		c.reason = "ERR_FLIGHT_BUSY";
	} else if (cp < static_cast<float>(c.cost)) {
		c.reason = "ERR_NO_CP";
	} else {
		c.ok = true;
	}
	return c;
}

// Would a bomb run on (x, y) hit anything of ours? Both bomb points along the approach from air_entry
// (bomb_point, as the drop): an own structure with a footprint cell centre within BOMB_STRUCT_R plus
// half a cell diagonal (blast_damage hits cell centres within BOMB_STRUCT_R; the margin covers the
// cell itself), a soldier on the ground, a survivor outside or a vehicle out in the field within
// BOMB_HURT_R.
bool Game::bomb_hits_own(float x, float y) const {
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const Vec2 from = air_entry(x, y), t{ x, y };
	const Vec2 pts[2] = { bomb_point(from, t, 0, mw, mh), bomb_point(from, t, 1, mw, mh) };
	return own_in_blasts(pts, 2, BOMB_STRUCT_R, BOMB_HURT_R);
}

// Anything of ours in any of the n blasts at p[0..n): an alive own structure with a footprint cell
// centre within struct_r + half a cell diagonal, a soldier on the ground, a survivor outside or a
// vehicle out in the field within hurt_r. Shared by bomb_run and the jet strikes. The UI asks this per
// mouse move while aiming, so it is one pass: the cells of the blasts' joint bounding box once, and
// every person / vehicle once against that box (the exact per-point test only inside it).
bool Game::own_in_blasts(const Vec2 *p, int n, float struct_r, float hurt_r) const {
	if (n <= 0) {
		return false;
	}
	const float sr = struct_r + CELL * 0.70710678f, hr = hurt_r;
	float x0 = p[0].x, y0 = p[0].y, x1 = p[0].x, y1 = p[0].y;
	for (int k = 1; k < n; ++k) {
		x0 = std::min(x0, p[k].x);
		y0 = std::min(y0, p[k].y);
		x1 = std::max(x1, p[k].x);
		y1 = std::max(y1, p[k].y);
	}
	// Structures: the cell window round each point (as a per-point scan would), merged into one box.
	const int rc = static_cast<int>(std::ceil(sr / CELL)) + 1;
	const int cx0 = std::max(0, static_cast<int>(x0 / CELL) - rc), cy0 = std::max(0, static_cast<int>(y0 / CELL) - rc);
	const int cx1 = std::min(terrain.w - 1, static_cast<int>(x1 / CELL) + rc), cy1 = std::min(terrain.h - 1, static_cast<int>(y1 / CELL) + rc);
	for (int cy = cy0; cy <= cy1; ++cy) {
		for (int cx = cx0; cx <= cx1; ++cx) {
			const int32_t si = struct_at[static_cast<size_t>(cell_index(CellPos{ cx, cy }))];
			if (si < 0 || !structures[static_cast<size_t>(si)].alive()) {
				continue;
			}
			const Vec2 q = cell_center(cx, cy);
			for (int k = 0; k < n; ++k) {
				if (std::hypot(q.x - p[k].x, q.y - p[k].y) <= sr) {
					return true;
				}
			}
		}
	}
	// People and vehicles: a cheap box reject first, the exact distance test only near the blasts.
	const float bx0 = x0 - hr, by0 = y0 - hr, bx1 = x1 + hr, by1 = y1 + hr;
	auto hit = [&](float x, float y) {
		if (x < bx0 || x > bx1 || y < by0 || y > by1) {
			return false;
		}
		for (int k = 0; k < n; ++k) {
			if (std::hypot(x - p[k].x, y - p[k].y) <= hr) {
				return true;
			}
		}
		return false;
	};
	for (const Squad &sq : squads_) {
		for (const Soldier &so : sq.soldiers) {
			if (!so.inside && !so.aboard && so.on_cell < 0 && hit(so.x, so.y)) {
				return true;
			}
		}
	}
	for (const Survivor &sv : survivors) {
		if (!sv.inside && hit(sv.x, sv.y)) {
			return true;
		}
	}
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && !v.in_bay && hit(v.x, v.y)) {
			return true;
		}
	}
	return false;
}

bool Game::air_support(const std::string &kind, float x, float y) {
	const AirCheck c = can_air_support(kind, x, y);
	if (!c.ok) {
		return false;
	}
	cp -= static_cast<float>(c.cost);
	if (air_kind_is_jet(air_kind_from_id(kind))) {
		start_jet(air_kind_from_id(kind), x, y, c.eta); // game_jet.cpp
		return true;
	}
	ScoutFlight f;
	f.kind = air_kind_from_id(kind);
	f.phase = 1;
	f.from = air_entry(x, y);
	f.landing = Vec2{ x, y };
	f.crate = true; // hovers over the drop point, rotor never idles
	scout_ = f;
	scout_pose();
	GameEvent e;
	e.type = GameEvent::AirSupportInbound;
	e.key = air_kind_id(f.kind);
	e.f = c.eta;
	events.push_back(e);
	return true;
}

// Straight in from the map edge (eases out over the target), hover and turn for home while it drops,
// straight out again (eases in). Same altitude all the way.
void Game::scout_pose() {
	ScoutFlight &f = scout_;
	const Vec2 a = f.from, b = f.landing;
	const float u = clampf(f.t / leg_s(f), 0.0f, 1.0f);
	const float in_yaw = yaw_of(b.x - a.x, b.y - a.y);
	float k = 1.0f;
	if (f.phase == 1) {
		k = 1.0f - (1.0f - u) * (1.0f - u);
		f.yaw = in_yaw;
	} else if (f.phase == 2) {
		f.yaw = wrap_angle(in_yaw + PI * smoothstep01(f.t / SCOUT_OVER_S));
	} else {
		k = 1.0f - u * u;
		f.yaw = wrap_angle(in_yaw + PI);
	}
	f.x = a.x + (b.x - a.x) * k;
	f.y = a.y + (b.y - a.y) * k;
	f.alt = SUPPLY_CRUISE_ALT;
}

// Over the target: the decoy at once; bombs BOMB_SPACING_M apart along the flight line, BOMB_GAP_S apart.
// `bombs` counts what is down (the decoy counts as one).
void Game::scout_drop() {
	ScoutFlight &f = scout_;
	const Vec2 t = f.landing;
	if (f.kind == AirKind::Lure) {
		if (f.bombs == 0) {
			f.bombs = 1;
			add_lure(t.x, t.y, DECOY_S, DECOY_PULL_M, true);
			GameEvent e;
			e.type = GameEvent::DecoyDropped;
			e.f = t.x;
			e.g = t.y;
			events.push_back(e);
		}
		return;
	}
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	if (f.bombs == 0) {
		f.bombs = 1;
		const Vec2 b = bomb_point(f.from, t, 0, mw, mh);
		drop_bomb(b.x, b.y);
	}
	if (f.bombs == 1 && f.t >= BOMB_GAP_S && !game_over) {
		f.bombs = 2;
		const Vec2 b = bomb_point(f.from, t, 1, mw, mh);
		drop_bomb(b.x, b.y);
		add_lure(t.x, t.y, BOMB_LURE_S, BOMB_PULL_M, false);
		GameEvent e;
		e.type = GameEvent::BombRunDone;
		e.a = f.kills;
		e.f = t.x;
		e.g = t.y;
		events.push_back(e);
	}
}

void Game::drop_bomb(float x, float y) {
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	x = clampf(x, 0.01f, mw - 0.01f);
	y = clampf(y, 0.01f, mh - 0.01f);
	const int kills = blast_damage(x, y, BOMB_KILL_R, BOMB_HURT_R, BOMB_HURT_DMG, true, BOMB_STRUCT_R, BOMB_STRUCT_DMG, "DEATH_BOMB");
	scout_.kills += kills;
	MineBlast b; // flash, dust and 3 s of light like a mine, without the 5 s mine lure
	b.x = x;
	b.y = y;
	b.bomb = true;
	blasts_.push_back(b);
	GameEvent e;
	e.type = GameEvent::BombBlast;
	e.f = x;
	e.g = y;
	e.a = kills;
	events.push_back(e);
}

void Game::add_lure(float x, float y, float life, float pull, bool decoy) {
	Lure l;
	l.id = next_lure_id_++;
	l.x = x;
	l.y = y;
	l.t_left = life;
	l.pull = pull;
	l.decoy = decoy;
	l.scan = 0.0f; // first join check this substep
	lures_.push_back(l);
}

// A free roam slot for a lure group, -1 when all ROAM_SLOTS are in use. Never releases a roaming group
// (its walkers would turn into ordinary walkers and march on the base): a lure without a slot pulls nobody.
int Game::take_roam_slot(int lure_id, float x, float y) {
	int slot = -1;
	for (int g = 0; g < ROAM_SLOTS && slot < 0; ++g) {
		slot = roam_[g].active ? -1 : g;
	}
	if (slot < 0) {
		return -1;
	}
	RoamGroup &g = roam_[slot];
	g = RoamGroup();
	g.active = true;
	g.fresh = true;
	g.lure_id = lure_id;
	g.serial = ++roam_serial_;
	g.waypoints.push_back(Vec2{ x, y });
	any_roam_ = true;
	return slot;
}

// Every walker within the pull radius that no other lure holds joins this lure's group (night horde, day
// wanderers and roaming hordes alike); counts the group. The siege is never pulled off: a walker that is
// attacking a structure or stands within LURE_SIEGE_M of the base does not join. A decoy reports its
// group as a contact.
void Game::lure_scan(Lure &l) {
	if (l.slot >= 0 && !(roam_[l.slot].active && roam_[l.slot].lure_id == l.id)) {
		l.slot = -1; // the group died out (update_roaming freed the slot)
	}
	const float r2 = l.pull * l.pull, s2 = LURE_SIEGE_M * LURE_SIEGE_M;
	const Vec2 base = cp_center();
	int members = 0;
	for (size_t i = 0; i < horde.capacity(); ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		const int r = horde.roam[i];
		if (l.slot >= 0 && r == l.slot + 1) {
			++members;
			continue;
		}
		// Light: the same FLARE_PULL_SHARE of the walkers for every flare (a hash of the slot).
		if (l.light && (static_cast<uint32_t>(i) * 2654435761u >> 16) >= static_cast<uint32_t>(FLARE_PULL_SHARE * 65536.0f)) {
			continue;
		}
		const float dx = horde.x[i] - l.x, dy = horde.y[i] - l.y;
		if (dx * dx + dy * dy > r2 || (r && (roam_[r - 1].lure_id || (roam_[r - 1].site && !l.decoy)))) { // only a decoy empties the coal plant
			continue;
		}
		const float bx = horde.x[i] - base.x, by = horde.y[i] - base.y;
		// The siege stays on: attackers, walkers near the base, and walkers nearer the base than the
		// decoy (they would walk straight through the base and wait at the far wall, unharmed).
		if (horde.attacking[i] || bx * bx + by * by < s2 || bx * bx + by * by < dx * dx + dy * dy) {
			continue;
		}
		if (l.slot < 0) {
			l.slot = take_roam_slot(l.id, l.x, l.y);
			if (l.slot < 0) {
				break;
			}
		}
		horde.lure_siege[i] = r == 0 ? 1 : 0;
		horde.roam[i] = static_cast<uint8_t>(l.slot + 1);
		++members;
	}
	l.members = members;
	if (l.decoy && members > 0) {
		add_contact(ContactSource::Decoy, l.x, l.y, members);
	}
}

// Gone quiet. By day its group roams on from here (fresh waypoints away from the base); at night its
// walkers are ordinary walkers again (flow field: they join the siege) and the slot is free.
void Game::end_lure(const Lure &l) {
	if (l.slot < 0 || !roam_[l.slot].active || roam_[l.slot].lure_id != l.id) {
		return;
	}
	if (clock.is_night()) {
		// Like dusk detection: only members within ROAM_JOIN_RADIUS of the base join the siege; a far
		// group keeps roaming (a decoy must never send a distant horde at the base).
		const uint8_t tag = static_cast<uint8_t>(l.slot + 1);
		const Vec2 base = cp_center();
		const float j2 = ROAM_JOIN_RADIUS * ROAM_JOIN_RADIUS;
		bool left = false;
		for (size_t i = 0; i < horde.capacity(); ++i) {
			if (horde.roam[i] != tag) {
				continue;
			}
			const float bx = horde.x[i] - base.x, by = horde.y[i] - base.y;
			// A flare gives back what it took: siege walkers march on again, however far out.
			if (!horde.alive[i] || bx * bx + by * by <= j2 || (l.light && horde.lure_siege[i])) {
				horde.roam[i] = 0;
			} else {
				left = true;
			}
		}
		if (!left) {
			roam_[l.slot] = RoamGroup();
			return;
		}
	}
	roam_[l.slot].lure_id = 0;
	roam_route(roam_[l.slot], l.x, l.y);
}

void Game::update_air(float dt) {
	air_cooldown_ = std::max(0.0f, air_cooldown_ - dt);
	update_jet(dt); // game_jet.cpp: its own sortie, cooldown and falling bombs
	if (game_over) {
		return;
	}
	ScoutFlight &f = scout_;
	if (f.phase > 0) {
		f.t += dt;
		if (f.phase == 1 && f.t >= leg_s(f)) {
			f.t -= leg_s(f);
			f.phase = 2;
		}
		if (f.phase == 2) {
			scout_drop();
			if (game_over) {
				return;
			}
			if (f.t >= SCOUT_OVER_S) { // both bombs are down by now (SCOUT_OVER_S > BOMB_GAP_S)
				f.t -= SCOUT_OVER_S;
				f.phase = 3;
			}
		}
		if (f.phase == 3 && f.t >= leg_s(f)) {
			scout_ = ScoutFlight(); // landed back: cooldown from now
			air_cooldown_ = AIR_COOLDOWN_S;
		} else {
			scout_pose();
		}
	}
	for (size_t i = 0; i < lures_.size();) {
		Lure &l = lures_[i];
		l.t_left -= dt;
		if (l.t_left <= 0.0f) {
			end_lure(l);
			lures_.erase(lures_.begin() + static_cast<std::ptrdiff_t>(i));
			continue;
		}
		l.scan -= dt;
		if (l.scan <= 0.0f) {
			l.scan += LURE_SCAN_S;
			lure_scan(l);
		}
		++i;
	}
}

} // namespace dp
