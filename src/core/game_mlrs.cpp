// MLRS: the rocket launcher truck (VehicleKind::Mlrs) and its two fire missions, "mlrs" (the whole pod
// over an area) and "mlrs_guided" (single rockets on a marked point). Contract: docs/ARCHITECTURE.md
// "Artillery: MLRS". The rockets fly and land in game_artillery.cpp like the other shells.
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

bool Game::launcher_standing(const Vehicle &v) {
	return !v.in_bay && !v.inbound && v.speed < 0.1f && (!v.has_goal || v.arrived) && v.back_t <= 0.0f;
}

Vec2 Game::launch_point(const Vehicle &v) const {
	if (v.in_bay && v.home >= 0 && v.home < static_cast<int>(structures.size())) {
		return apron_park_point(structures[static_cast<size_t>(v.home)], v.bay);
	}
	return Vec2{ v.x, v.y };
}

bool Game::launcher_live(int mission) const {
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && v.mlrs.mission == mission && v.mlrs.rounds_left > 0) {
			return true;
		}
	}
	return false;
}

bool Game::laser_marked(float x, float y) const {
	if (!fog_) {
		return true;
	}
	for (const Structure &s : structures) {
		if (s.kind == Kind::DroneStation && s.drone.flying() && std::hypot(s.drone.x - x, s.drone.y - y) <= DRONE_VIS) {
			return true;
		}
		if (s.kind == Kind::Helipad && heli_of(s).flying() && std::hypot(heli_of(s).x - x, heli_of(s).y - y) <= AHELI_VISION) {
			return true;
		}
	}
	if (!point_seen(x, y)) {
		return false; // a sniper has to see it, at night too
	}
	for (const Squad &q : squads_) {
		if (q.kind != SquadKind::Sniper) {
			continue;
		}
		for (const Soldier &so : q.soldiers) {
			if (!so.inside && !so.aboard && std::hypot(so.x - x, so.y - y) <= SNIPER_RANGE && line_of_sight(so.x, so.y, x, y)) {
				return true;
			}
		}
	}
	return false;
}

void Game::rocket_hits_vehicles(float x, float y) {
	for (Vehicle &v : vehicles_) {
		const float d = std::hypot(v.x - x, v.y - y);
		if (!v.alive() || v.in_bay || d >= MLRS_HURT_R) {
			continue;
		}
		v.hp -= MLRS_VEHICLE_DMG * (1.0f - d / MLRS_HURT_R) * (1.0f - vehicle_info(v.kind).armour);
		if (v.hp <= 0.0f) {
			vehicle_destroyed(v);
		}
	}
}

ArtyCheck Game::check_rockets(ShellType t, float x, float y, int rounds) const {
	const bool guided = t == ShellType::GuidedRocket;
	const int per = guided ? MLRS_GUIDED_AMMO : MLRS_AMMO;
	ArtyCheck c;
	c.min_m = MLRS_MIN_M;
	c.max_m = MLRS_MAX_M;
	rounds = guided ? std::clamp(rounds, 1, MLRS_GUIDED_MAX) : MLRS_ROCKETS;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const bool on_map = std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh;
	const int node = static_cast<int>(guided ? Research::LaserDesignation : Research::Mlrs);
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
		return c;
	}
	if (!research_done(static_cast<Research>(node))) {
		c.reason = "ERR_NOT_RESEARCHED";
		c.requires_node = research_info(node).id;
		return c;
	}
	if (!on_map) {
		c.reason = "ERR_OFF_MAP";
		return c;
	}
	// The nearest launcher that can fire takes the mission; without one, the reason of the one that came
	// furthest (order: driving, busy, empty, too close / too far).
	static const char *const WHY[6] = { "ERR_NO_LAUNCHER", "ERR_LAUNCHER_MOVING", "ERR_LAUNCHER_BUSY", "ERR_RELOADING", "ERR_OUT_OF_RANGE",
		"ERR_TOO_CLOSE" };
	int why = 0;
	const Vehicle *best = nullptr;
	std::string roll_why; // a launcher in range, but it cannot get out of its bay
	float best_d = 1e30f;
	for (const Vehicle &v : vehicles_) {
		if (v.kind != VehicleKind::Mlrs || !v.alive() || v.inbound) {
			continue;
		}
		if (!v.in_bay && !launcher_standing(v) && v.mlrs.mission == 0) {
			why = std::max(why, 1);
			continue;
		}
		if (v.mlrs.mission != 0) {
			why = std::max(why, 2);
			continue;
		}
		if (v.mlrs.loaded < (guided ? rounds : MLRS_AREA_MIN)) {
			why = std::max(why, 3);
			continue;
		}
		const Vec2 g = launch_point(v);
		const float d = std::hypot(x - g.x, y - g.y);
		if (d < MLRS_MIN_M || d > MLRS_MAX_M) {
			why = std::max(why, d < MLRS_MIN_M ? 5 : 4);
			continue;
		}
		if (d < best_d) {
			if (v.in_bay) { // it has to get out onto the apron (and back)
				const VehicleOrderCheck o = check_vehicle_order(v.id, "move", g, Vec2{});
				if (!o.ok) {
					roll_why = o.reason;
					continue;
				}
			}
			best_d = d;
			best = &v;
		}
	}
	if (!best) {
		c.reason = roll_why.empty() ? std::string(WHY[why]) : roll_why;
		return c;
	}
	c.launcher = best->id;
	c.guns = 1;
	c.rounds = guided ? rounds : best->mlrs.loaded;
	c.ammo = c.rounds * per;
	const Vec2 g = launch_point(*best);
	const float turn = std::fabs(wrap_angle(yaw_of(x - g.x, y - g.y) - best->turret_yaw)) / vehicle_info(best->kind).turret_rate;
	c.eta = MLRS_FLIGHT_S + best_d / MLRS_FLIGHT_MS + std::max(MLRS_SETUP_S, turn) + (best->in_bay ? MLRS_ROLL_OUT_S : 0.0f);
	const float sr = guided ? MLRS_GUIDED_SCATTER_M : MLRS_SCATTER_M;
	const Vec2 at{ x, y };
	c.danger = own_in_blasts(&at, 1, sr + MLRS_STRUCT_R, sr + MLRS_HURT_R);
	if (guided ? !laser_marked(x, y) : !target_spotted(x, y)) {
		c.reason = guided ? "ERR_NOT_MARKED" : "ERR_NOT_SPOTTED";
	} else if (ammo < per) {
		c.reason = "ERR_NO_AMMO";
	} else {
		c.ok = true;
	}
	return c;
}

ArtyCheck Game::fire_rockets(ShellType t, float x, float y, int rounds) {
	const ArtyCheck c = check_rockets(t, x, y, rounds);
	Vehicle *v = c.ok ? vehicle_mut(c.launcher) : nullptr;
	if (!v) {
		return c;
	}
	const bool roll = v->in_bay;
	if (roll && !order_vehicle(v->id, "move", launch_point(*v), Vec2{})) {
		ArtyCheck no = c;
		no.ok = false;
		no.reason = "ERR_NO_ROUTE";
		return no;
	}
	if (!roll) {
		vehicle_hold(*v); // a sortie or patrol order must not drive it off in the middle of the salvo
	} else {
		v->done_sent = true; // part of the fire mission: no "order done" report for the few metres
	}
	LauncherState &l = v->mlrs;
	l.mission = next_mission_++;
	l.type = t;
	l.rounds_left = c.rounds;
	l.tx = x;
	l.ty = y;
	l.setup = MLRS_SETUP_S;
	l.gap = 0.0f;
	l.roll_t = 0.0f;
	l.rolled = roll;
	MissionTally m;
	m.id = l.mission;
	m.type = t;
	m.x = x;
	m.y = y;
	missions_.push_back(m);
	return c;
}

// Per substep, from vehicle_weapons (a launcher has no gun of its own).
void Game::update_launcher(Vehicle &v, float dt) {
	const float rate = vehicle_info(v.kind).turret_rate * dt;
	LauncherState &l = v.mlrs;
	auto turn_to = [&](float want) {
		const float d = wrap_angle(want - v.turret_yaw);
		v.turret_yaw = std::fabs(d) <= rate ? want : wrap_angle(v.turret_yaw + (d > 0.0f ? rate : -rate));
	};
	auto lift_to = [&](float want) { v.turret_pitch += clampf(want - v.turret_pitch, -0.5f * dt, 0.5f * dt); };
	if (v.in_bay && l.loaded < MLRS_ROCKETS) {
		l.load_t += dt;
		if (l.load_t >= MLRS_LOAD_S) {
			l.load_t -= MLRS_LOAD_S;
			++l.loaded;
		}
	} else {
		l.load_t = 0.0f;
	}
	if (l.mission != 0 && l.rounds_left <= 0) { // done, ceased or out of ammo
		const bool back = l.rolled;
		l.mission = 0;
		l.rolled = false;
		if (back) {
			order_vehicle(v.id, "return", Vec2{}, Vec2{});
			v.done_sent = true;
		}
	}
	if (l.mission == 0) {
		turn_to(v.yaw); // pod down and forward
		lift_to(0.0f);
		return;
	}
	if (!launcher_standing(v)) {
		l.setup = MLRS_SETUP_S;
		l.roll_t += dt;
		if (l.roll_t > MLRS_ROLL_MAX_S || v.unreachable) {
			l.rounds_left = 0; // it cannot get out: called off next substep
		}
		return;
	}
	const float want = yaw_of(l.tx - v.x, l.ty - v.y);
	turn_to(want);
	lift_to(MLRS_ELEVATION);
	l.setup = std::max(0.0f, l.setup - dt);
	l.gap = std::max(0.0f, l.gap - dt);
	if (l.setup > 0.0f || l.gap > 0.0f || std::fabs(wrap_angle(want - v.turret_yaw)) > ARTY_AIM_TOL) {
		return;
	}
	const bool guided = l.type == ShellType::GuidedRocket;
	const int per = guided ? MLRS_GUIDED_AMMO : MLRS_AMMO;
	if (ammo < per || l.loaded <= 0) {
		l.rounds_left = 0;
		return;
	}
	ammo -= per;
	--l.loaded;
	--l.rounds_left;
	l.gap = guided ? MLRS_GUIDED_GAP_S : MLRS_RIPPLE_S;
	v.firing = 1.0f;
	v.flash = 0.15f;
	v.gun_flash = 0.3f;
	++v.rounds;
	mlrs_noise_ = std::min(1.0f, mlrs_noise_ + MLRS_NOISE_ROCKET);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const float d = std::hypot(l.tx - v.x, l.ty - v.y);
	const float sr = guided ? MLRS_GUIDED_SCATTER_M : MLRS_SCATTER_M;
	const float ang = arty_rng_.range(-PI, PI), rr = sr * std::sqrt(arty_rng_.uniform());
	Shell sh;
	sh.type = l.type;
	sh.mission = l.mission;
	sh.x0 = v.x;
	sh.y0 = v.y;
	sh.x1 = clampf(l.tx + std::cos(ang) * rr, 0.01f, mw - 0.01f);
	sh.y1 = clampf(l.ty + std::sin(ang) * rr, 0.01f, mh - 0.01f);
	sh.flight = MLRS_FLIGHT_S + d / MLRS_FLIGHT_MS;
	sh.apex = 50.0f + d * 0.2f;
	shells_.push_back(sh);
	for (MissionTally &m : missions_) {
		if (m.id == l.mission) {
			++m.fired;
			break;
		}
	}
	GameEvent e;
	e.type = GameEvent::ArtilleryFired;
	e.key = fire_kind_id(Kind::None, l.type);
	e.a = v.id;
	e.f = v.x;
	e.g = v.y;
	events.push_back(e);
}

} // namespace dp
