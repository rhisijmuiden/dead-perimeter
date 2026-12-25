// Artillery: mortar pits and howitzers fire HE missions on a spotted point. Contract:
// docs/ARCHITECTURE.md "Artillery: mortar pit and howitzer (fire missions)". The player calls every
// mission; a gun turns to the bearing, fires a round per reload while it has crew and ammo, and the
// shell lands after its flight time, scattered around the target. Shells only hurt the dead.
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

const char *arty_kind_id(Kind k) {
	switch (k) {
		case Kind::MortarPit:
			return "mortar";
		case Kind::Howitzer:
			return "howitzer";
		default:
			return "";
	}
}

const char *fire_kind_id(Kind k, ShellType t) {
	switch (t) {
		case ShellType::Rocket:
			return "mlrs";
		case ShellType::GuidedRocket:
			return "mlrs_guided";
		case ShellType::Illum:
			return k == Kind::Howitzer ? "howitzer_illum" : "mortar_illum";
		default:
			return arty_kind_id(k);
	}
}

Kind flare_kind_from_id(const std::string &id) {
	return id == "mortar_illum" ? Kind::MortarPit : (id == "howitzer_illum" ? Kind::Howitzer : Kind::None);
}

bool rocket_type_from_id(const std::string &id, ShellType &t) {
	if (id == "mlrs" || id == "mlrs_guided") {
		t = id == "mlrs" ? ShellType::Rocket : ShellType::GuidedRocket;
		return true;
	}
	return false;
}

Kind arty_kind_from_id(const std::string &id) {
	if (id == "mortar" || id == "mortar_pit") {
		return Kind::MortarPit;
	}
	if (id == "howitzer") {
		return Kind::Howitzer;
	}
	return Kind::None;
}

float Game::arty_reload_s(Kind k, int crew) {
	const int i = std::clamp(crew, 1, 3) - 1;
	return k == Kind::Howitzer ? HOWITZER_RELOAD_S[i] : MORTAR_RELOAD_S[i];
}

float Game::arty_flight_s(Kind k, float d) {
	return k == Kind::Howitzer ? HOWITZER_FLIGHT_S + d / HOWITZER_FLIGHT_MS : MORTAR_FLIGHT_S + d / MORTAR_FLIGHT_MS;
}

void Game::reset_artillery() {
	shells_.clear();
	flares_.clear();
	arty_noise_ = 0.0f;
	mlrs_noise_ = 0.0f;
	next_mission_ = 1;
	missions_.clear();
	arty_idx_.clear();
	arty_idx_ver_ = ~0u;
	arty_rng_ = Rng(seed * 0xA24BAED4963EE407ull + 707u);
}

bool Game::target_spotted(float x, float y) const {
	if (point_seen(x, y)) {
		return true;
	}
	for (const Contact &c : contacts_) {
		const float r = contact_radius(c.count) + ARTY_SPOT_MARGIN_M;
		const float dx = c.x - x, dy = c.y - y;
		if (dx * dx + dy * dy <= r * r) {
			return true;
		}
	}
	return false;
}

ArtyCheck Game::can_fire_mission(const std::string &kind, float x, float y, int rounds) const {
	ShellType rocket = ShellType::Rocket;
	if (rocket_type_from_id(kind, rocket)) {
		return check_rockets(rocket, x, y, rounds);
	}
	if (const Kind fk = flare_kind_from_id(kind); fk != Kind::None) {
		return check_flare(fk, x, y);
	}
	ArtyCheck c;
	const Kind k = arty_kind_from_id(kind);
	rounds = std::clamp(rounds, 1, ARTY_MAX_ROUNDS);
	c.rounds = rounds;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool on_map = std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh;
	if (k != Kind::None) {
		c.min_m = arty_min_m(k);
		c.max_m = arty_max_m(k);
	}
	int built = 0, crewed = 0, too_close = 0;
	float nearest = 1e30f;
	if (k != Kind::None && on_map) {
		for (const Structure &s : structures) {
			if (s.kind != k) {
				continue;
			}
			++built;
			if (s.jobs_filled <= 0) {
				continue;
			}
			++crewed;
			const Vec2 g = s.center();
			const float d = std::hypot(x - g.x, y - g.y);
			if (d < c.min_m) {
				++too_close;
			} else if (d <= c.max_m) {
				++c.guns;
				nearest = std::min(nearest, d);
			}
		}
	}
	const int per = k == Kind::Howitzer ? HOWITZER_AMMO : MORTAR_AMMO;
	c.ammo = c.guns * rounds * per;
	if (c.guns > 0) {
		c.eta = arty_flight_s(k, nearest);
	}
	const int node = k == Kind::Howitzer ? static_cast<int>(Research::Howitzer) : static_cast<int>(Research::MortarPit);
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (k == Kind::None) {
		c.reason = "ERR_UNKNOWN_ORDER";
	} else if (!research_done(static_cast<Research>(node))) {
		c.reason = "ERR_NOT_RESEARCHED";
		c.requires_node = research_info(node).id;
	} else if (!on_map) {
		c.reason = "ERR_OFF_MAP";
	} else if (built == 0) {
		c.reason = "ERR_NO_GUNS";
	} else if (crewed == 0) {
		c.reason = "ERR_NO_CREW";
	} else if (c.guns == 0) {
		c.reason = too_close > 0 ? "ERR_TOO_CLOSE" : "ERR_OUT_OF_RANGE";
	} else if (!target_spotted(x, y)) {
		c.reason = "ERR_NOT_SPOTTED";
	} else if (ammo < per) {
		c.reason = "ERR_NO_AMMO";
	} else {
		c.ok = true;
	}
	return c;
}

ArtyCheck Game::fire_mission(const std::string &kind, float x, float y, int rounds) {
	ShellType rocket = ShellType::Rocket;
	if (rocket_type_from_id(kind, rocket)) {
		return fire_rockets(rocket, x, y, rounds);
	}
	if (const Kind fk = flare_kind_from_id(kind); fk != Kind::None) {
		return fire_flare(fk, x, y);
	}
	ArtyCheck c = can_fire_mission(kind, x, y, rounds);
	if (!c.ok) {
		return c;
	}
	const Kind k = arty_kind_from_id(kind);
	rounds = std::clamp(rounds, 1, ARTY_MAX_ROUNDS);
	const int id = next_mission_++;
	MissionTally m;
	m.id = id;
	m.kind = k;
	m.x = x;
	m.y = y;
	missions_.push_back(m);
	for (Structure &s : structures) {
		if (s.kind != k || s.jobs_filled <= 0) {
			continue;
		}
		const Vec2 g = s.center();
		const float d = std::hypot(x - g.x, y - g.y);
		if (d < c.min_m || d > c.max_m) {
			continue;
		}
		s.arty.mission = id;
		s.arty.rounds_left = rounds;
		s.arty.tx = x;
		s.arty.ty = y;
	}
	return c;
}

int Game::cease_fire(const std::string &kind) {
	const Kind fk = flare_kind_from_id(kind); // "mortar_illum": only the flares still to be fired
	const Kind k = fk != Kind::None ? fk : arty_kind_from_id(kind);
	ShellType rocket = ShellType::Rocket;
	const bool rockets = rocket_type_from_id(kind, rocket);
	if (!kind.empty() && k == Kind::None && !rockets) {
		return 0;
	}
	int n = 0;
	for (Vehicle &v : vehicles_) {
		if (v.mlrs.rounds_left > 0 && (kind.empty() || (rockets && v.mlrs.type == rocket))) {
			v.mlrs.rounds_left = 0; // the update closes the mission and sends it back to its bay
			++n;
		}
	}
	if (rockets) {
		return n;
	}
	for (Structure &s : structures) {
		if (!is_artillery(s.kind) || (!kind.empty() && s.kind != k)) {
			continue;
		}
		if (s.arty.flare || (fk == Kind::None && s.arty.rounds_left > 0)) {
			++n;
		}
		s.arty.flare = false;
		if (fk == Kind::None) {
			s.arty.rounds_left = 0;
		}
	}
	return n;
}

// Structure indices of every gun, rebuilt when structures were added or removed (update_artillery
// runs every substep; walking all structures for a handful of guns is the bulk of its cost).
const std::vector<int> &Game::arty_guns() {
	if (arty_idx_ver_ != structures_version || (!arty_idx_.empty() && static_cast<size_t>(arty_idx_.back()) >= structures.size())) {
		arty_idx_ver_ = structures_version;
		arty_idx_.clear();
		for (size_t i = 0; i < structures.size(); ++i) {
			if (is_artillery(structures[i].kind)) {
				arty_idx_.push_back(static_cast<int>(i));
			}
		}
	}
	return arty_idx_;
}

void Game::shell_impact(const Shell &sh) {
	const bool how = sh.kind == Kind::Howitzer;
	int kills = 0;
	if (sh.type == ShellType::Illum) { // bursts above the point: light, no blast
		Flare f;
		f.kind = sh.kind;
		f.x = sh.x1;
		f.y = sh.y1;
		f.r = how ? HOWITZER_FLARE_R : MORTAR_FLARE_R;
		f.burn = f.t_left = how ? HOWITZER_FLARE_S : MORTAR_FLARE_S;
		flares_.push_back(f);
		add_lure(f.x, f.y, f.burn, how ? HOWITZER_FLARE_PULL_M : MORTAR_FLARE_PULL_M, false);
		lures_.back().light = true;
	} else if (is_rocket(sh.type)) {
		kills = blast_damage(sh.x1, sh.y1, MLRS_KILL_R, MLRS_HURT_R, MLRS_HURT_DMG, true, MLRS_STRUCT_R, MLRS_STRUCT_DMG, "DEATH_ROCKET");
		rocket_hits_vehicles(sh.x1, sh.y1);
		fell_trees(sh.x1, sh.y1, MLRS_TREE_R);
	} else {
		kills = how ? walker_blast(sh.x1, sh.y1, HOWITZER_KILL_R, HOWITZER_HURT_R, HOWITZER_HURT_DMG, true)
					: walker_blast(sh.x1, sh.y1, MORTAR_KILL_R, MORTAR_HURT_R, MORTAR_HURT_DMG, true);
	}
	GameEvent e;
	e.type = GameEvent::ArtilleryImpact;
	e.kind = sh.kind;
	e.key = fire_kind_id(sh.kind, sh.type);
	e.a = kills;
	e.f = sh.x1;
	e.g = sh.y1;
	events.push_back(e);
	for (MissionTally &m : missions_) {
		if (m.id == sh.mission) {
			m.kills += kills;
			break;
		}
	}
}

int Game::flares_out() const {
	int n = static_cast<int>(flares_.size());
	for (const Shell &sh : shells_) {
		n += sh.type == ShellType::Illum ? 1 : 0;
	}
	for (const Structure &s : structures) {
		n += is_artillery(s.kind) && s.arty.flare ? 1 : 0;
	}
	return n;
}

// One flare over any point on the map: that is what it is for, so no spotter. Fired by the nearest crewed
// gun in range, preferring one without a fire mission.
ArtyCheck Game::check_flare(Kind k, float x, float y, int *gun) const {
	const bool how = k == Kind::Howitzer;
	ArtyCheck c;
	c.rounds = 1;
	c.min_m = arty_min_m(k);
	c.max_m = arty_max_m(k);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool on_map = std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh;
	int built = 0, crewed = 0, too_close = 0, in_range = 0, best = -1;
	float best_d = 0.0f;
	bool best_busy = false;
	int promised = 0; // ammo for flares still waiting to be fired
	for (const Structure &s : structures) {
		if (s.arty.flare) {
			promised += s.kind == Kind::Howitzer ? HOWITZER_FLARE_AMMO : MORTAR_FLARE_AMMO;
		}
	}
	for (size_t i = 0; on_map && i < structures.size(); ++i) {
		const Structure &s = structures[i];
		if (s.kind != k) {
			continue;
		}
		++built;
		if (s.jobs_filled <= 0) {
			continue;
		}
		++crewed;
		const Vec2 g = s.center();
		const float d = std::hypot(x - g.x, y - g.y);
		if (d < c.min_m) {
			++too_close;
			continue;
		}
		if (d > c.max_m) {
			continue;
		}
		++in_range;
		if (s.arty.flare) {
			continue; // still has one to fire
		}
		const bool busy = s.arty.rounds_left > 0;
		if (best < 0 || (busy != best_busy ? !busy : d < best_d)) {
			best = static_cast<int>(i);
			best_d = d;
			best_busy = busy;
		}
	}
	const int per = how ? HOWITZER_FLARE_AMMO : MORTAR_FLARE_AMMO;
	if (best >= 0) {
		c.guns = 1;
		c.ammo = per;
		c.eta = arty_flight_s(k, best_d);
	}
	const int node = static_cast<int>(how ? Research::LongBurnIllumination : Research::IlluminationRounds);
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!research_done(static_cast<Research>(node))) {
		c.reason = "ERR_NOT_RESEARCHED";
		c.requires_node = research_info(node).id;
	} else if (!on_map) {
		c.reason = "ERR_OFF_MAP";
	} else if (!clock.is_night()) {
		c.reason = "ERR_FLARE_DAY";
	} else if (built == 0) {
		c.reason = "ERR_NO_GUNS";
	} else if (crewed == 0) {
		c.reason = "ERR_NO_CREW";
	} else if (in_range == 0) {
		c.reason = too_close > 0 ? "ERR_TOO_CLOSE" : "ERR_OUT_OF_RANGE";
	} else if (flares_out() >= FLARES_MAX) {
		c.reason = "ERR_FLARES_MAX";
	} else if (best < 0) {
		c.reason = "ERR_FLARE_BUSY";
	} else if (ammo < promised + per) {
		c.reason = "ERR_NO_AMMO";
	} else {
		c.ok = true;
	}
	if (gun) {
		*gun = best;
	}
	return c;
}

ArtyCheck Game::fire_flare(Kind k, float x, float y) {
	int gun = -1;
	const ArtyCheck c = check_flare(k, x, y, &gun);
	if (c.ok) {
		ArtyState &a = structures[static_cast<size_t>(gun)].arty;
		a.flare = true;
		a.fx = x;
		a.fy = y;
	}
	return c;
}

bool Game::in_flare(float x, float y) const {
	if (flares_.empty() || !clock.is_night()) {
		return false;
	}
	for (const Flare &f : flares_) {
		const float dx = x - f.x, dy = y - f.y;
		if (dx * dx + dy * dy <= f.r * f.r) {
			return true;
		}
	}
	return false;
}

void Game::update_flares(float dt) {
	for (size_t i = 0; i < flares_.size();) {
		flares_[i].t_left -= dt;
		if (flares_[i].t_left <= 0.0f) {
			flares_.erase(flares_.begin() + static_cast<std::ptrdiff_t>(i));
		} else {
			++i;
		}
	}
}

void Game::launch_shell(int gun, ShellType type, float tx, float ty) {
	Structure &s = structures[static_cast<size_t>(gun)];
	ArtyState &a = s.arty;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool how = s.kind == Kind::Howitzer;
	const Vec2 g = s.center();
	++a.fired;
	a.reload = arty_reload_s(s.kind, s.jobs_filled);
	a.flash = 0.12f;
	arty_noise_ = std::min(1.0f, arty_noise_ + (how ? ARTY_NOISE_HOWITZER : ARTY_NOISE_MORTAR));
	const float d = std::hypot(tx - g.x, ty - g.y);
	const float sr = how ? HOWITZER_SCATTER_M + HOWITZER_SCATTER_F * d : MORTAR_SCATTER_M + MORTAR_SCATTER_F * d;
	const float ang = arty_rng_.range(-PI, PI), rr = sr * std::sqrt(arty_rng_.uniform());
	Shell sh;
	sh.kind = s.kind;
	sh.type = type;
	sh.mission = type == ShellType::Illum ? 0 : a.mission; // a flare has no kill report
	sh.x0 = g.x;
	sh.y0 = g.y;
	sh.x1 = clampf(tx + std::cos(ang) * rr, 0.01f, mw - 0.01f);
	sh.y1 = clampf(ty + std::sin(ang) * rr, 0.01f, mh - 0.01f);
	sh.flight = arty_flight_s(s.kind, d);
	sh.apex = how ? 40.0f + d * 0.12f : 25.0f + d * 0.25f;
	shells_.push_back(sh);
	GameEvent e;
	e.type = GameEvent::ArtilleryFired;
	e.kind = s.kind;
	e.key = fire_kind_id(s.kind, type);
	e.a = gun;
	e.f = g.x;
	e.g = g.y;
	events.push_back(e);
}

void Game::update_artillery(float dt) {
	update_flares(dt);
	arty_noise_ = std::max(0.0f, arty_noise_ - dt / ARTY_NOISE_S);
	mlrs_noise_ = std::max(0.0f, mlrs_noise_ - dt / ARTY_NOISE_S);
	const std::vector<int> &guns = arty_guns();
	for (const int i : guns) {
		Structure &s = structures[static_cast<size_t>(i)];
		if (!is_artillery(s.kind)) {
			continue; // removed since the list was built (a stale list only ever misses a new gun)
		}
		ArtyState &a = s.arty;
		a.flash = std::max(0.0f, a.flash - dt);
		a.reload = std::max(0.0f, a.reload - dt);
		if (a.rounds_left <= 0 && !a.flare) {
			continue;
		}
		if (s.jobs_filled <= 0) {
			a.rounds_left = 0; // the crew left: the mission is over for this gun
			a.flare = false;
			continue;
		}
		if (a.flare && !clock.is_night()) {
			a.flare = false; // ordered just before dawn: not fired in daylight
		}
		if (!a.flare && a.rounds_left <= 0) {
			continue;
		}
		const float tx = a.flare ? a.fx : a.tx, ty = a.flare ? a.fy : a.ty; // a flare goes first
		const bool how = s.kind == Kind::Howitzer;
		const Vec2 g = s.center();
		const float want = yaw_of(tx - g.x, ty - g.y);
		const float diff = wrap_angle(want - a.yaw);
		const float step = (how ? HOWITZER_TURN : MORTAR_TURN) * dt;
		a.yaw = std::fabs(diff) <= step ? want : wrap_angle(a.yaw + (diff > 0.0f ? step : -step));
		if (std::fabs(wrap_angle(want - a.yaw)) > ARTY_AIM_TOL || a.reload > 0.0f) {
			continue;
		}
		if (a.flare) {
			a.flare = false;
			const int cost = how ? HOWITZER_FLARE_AMMO : MORTAR_FLARE_AMMO;
			if (ammo >= cost) {
				ammo -= cost;
				launch_shell(i, ShellType::Illum, tx, ty);
			}
			continue;
		}
		const int per = how ? HOWITZER_AMMO : MORTAR_AMMO;
		if (ammo < per) {
			a.rounds_left = 0; // out of ammo: OutOfAmmo comes from the usual check
			continue;
		}
		ammo -= per;
		--a.rounds_left;
		launch_shell(i, ShellType::He, tx, ty);
		for (MissionTally &m : missions_) {
			if (m.id == a.mission) {
				++m.fired;
				break;
			}
		}
	}
	for (size_t i = 0; i < shells_.size();) {
		Shell &sh = shells_[i];
		sh.t += dt;
		if (sh.t < sh.flight) {
			++i;
			continue;
		}
		const Shell done = sh;
		shells_.erase(shells_.begin() + static_cast<std::ptrdiff_t>(i));
		shell_impact(done);
		if (game_over) {
			return;
		}
	}
	// A mission is done when no gun still has rounds for it and none of its shells is in the air.
	for (size_t m = 0; m < missions_.size();) {
		const MissionTally &t = missions_[m];
		bool live = is_rocket(t.type) && launcher_live(t.id);
		for (const int i : guns) {
			const Structure &s = structures[static_cast<size_t>(i)];
			if (is_artillery(s.kind) && s.arty.mission == t.id && s.arty.rounds_left > 0) {
				live = true;
				break;
			}
		}
		for (size_t k = 0; !live && k < shells_.size(); ++k) {
			live = shells_[k].mission == t.id;
		}
		if (live) {
			++m;
			continue;
		}
		if (is_rocket(t.type) && t.fired > 0) {
			flush_jet_trees(); // what the salvo knocked down, in one go
			if (t.type == ShellType::Rocket) { // a dozen bangs in one place: the dead come and look
				add_lure(t.x, t.y, BOMB_LURE_S, BOMB_PULL_M, false);
			}
		}
		if (t.fired > 0) { // a mission replaced (or ceased) before its first round leaves no report
			GameEvent e;
			e.type = GameEvent::FireMissionDone;
			e.kind = t.kind;
			e.key = fire_kind_id(t.kind, t.type);
			e.a = t.kills;
			e.f = t.x;
			e.g = t.y;
			events.push_back(e);
		}
		missions_.erase(missions_.begin() + static_cast<std::ptrdiff_t>(m));
	}
}

} // namespace dp
