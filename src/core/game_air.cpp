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

} // namespace

const char *air_kind_id(AirKind k) {
	switch (k) {
		case AirKind::Lure:
			return "lure_drop";
		case AirKind::Bomb:
			return "bomb_run";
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
	return AirKind::None;
}

void Game::reset_air() {
	scout_ = ScoutFlight();
	air_cooldown_ = 0.0f;
	lures_.clear();
	next_lure_id_ = 1;
	lure_attr_from_ = 0;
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
	AirCheck c;
	const AirKind k = air_kind_from_id(kind);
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
	} else if (scout_.phase > 0 || air_cooldown_ > 0.0f) {
		c.reason = "ERR_FLIGHT_BUSY";
	} else if (cp < static_cast<float>(c.cost)) {
		c.reason = "ERR_NO_CP";
	} else {
		c.ok = true;
	}
	return c;
}

bool Game::air_support(const std::string &kind, float x, float y) {
	const AirCheck c = can_air_support(kind, x, y);
	if (!c.ok) {
		return false;
	}
	cp -= static_cast<float>(c.cost);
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
	const float len = std::max(1e-3f, std::hypot(t.x - f.from.x, t.y - f.from.y));
	const float dx = (t.x - f.from.x) / len, dy = (t.y - f.from.y) / len, h = BOMB_SPACING_M * 0.5f;
	if (f.bombs == 0) {
		f.bombs = 1;
		drop_bomb(t.x - dx * h, t.y - dy * h);
	}
	if (f.bombs == 1 && f.t >= BOMB_GAP_S && !game_over) {
		f.bombs = 2;
		drop_bomb(t.x + dx * h, t.y + dy * h);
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

// A free roam slot for a lure group, else the oldest ordinary roaming group's (its walkers turn into
// ordinary walkers first; those near the lure join it right away). -1 when every slot holds a lure.
int Game::take_roam_slot(int lure_id, float x, float y) {
	int slot = -1;
	for (int g = 0; g < ROAM_SLOTS && slot < 0; ++g) {
		slot = roam_[g].active ? -1 : g;
	}
	if (slot < 0) {
		uint32_t oldest = 0;
		for (int g = 0; g < ROAM_SLOTS; ++g) {
			if (!roam_[g].lure_id && (slot < 0 || roam_[g].serial < oldest)) {
				slot = g;
				oldest = roam_[g].serial;
			}
		}
		if (slot < 0) {
			return -1;
		}
		for (size_t i = 0; i < horde.capacity(); ++i) {
			horde.roam[i] = horde.roam[i] == slot + 1 ? 0 : horde.roam[i];
		}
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
// wanderers and roaming hordes alike); counts the group. A decoy reports its group as a contact.
void Game::lure_scan(Lure &l) {
	if (l.slot >= 0 && !(roam_[l.slot].active && roam_[l.slot].lure_id == l.id)) {
		l.slot = -1; // the group died out (update_roaming freed the slot)
	}
	const float r2 = l.pull * l.pull;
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
		const float dx = horde.x[i] - l.x, dy = horde.y[i] - l.y;
		if (dx * dx + dy * dy > r2 || (r && roam_[r - 1].lure_id)) {
			continue;
		}
		if (l.slot < 0) {
			l.slot = take_roam_slot(l.id, l.x, l.y);
			if (l.slot < 0) {
				break;
			}
		}
		horde.roam[i] = static_cast<uint8_t>(l.slot + 1);
		++members;
	}
	l.members = members;
	if (l.decoy && members > 0) {
		add_contact(ContactSource::Decoy, l.x, l.y, members);
	}
}

// Gone quiet: its group roams on from here (fresh waypoints away from the base).
void Game::end_lure(const Lure &l) {
	if (l.slot >= 0 && roam_[l.slot].active && roam_[l.slot].lure_id == l.id) {
		roam_[l.slot].lure_id = 0;
		roam_route(roam_[l.slot], l.x, l.y);
	}
}

bool Game::loud_near(float px, float py) const {
	if (lure_attr_from_ >= attractors_.size()) {
		return attractor_near(px, py);
	}
	const float r2 = ZOMBIE_JOG_RADIUS * ZOMBIE_JOG_RADIUS;
	for (size_t k = 0; k < lure_attr_from_; ++k) {
		const float dx = attractors_[k].x - px, dy = attractors_[k].y - py;
		if (dx * dx + dy * dy < r2) {
			return true;
		}
	}
	return false;
}

void Game::update_air(float dt) {
	air_cooldown_ = std::max(0.0f, air_cooldown_ - dt);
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
