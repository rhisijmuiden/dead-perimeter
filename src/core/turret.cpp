#include "turret.h"

#include <cmath>

namespace dp {

bool MgTurret::in_arc(float px, float py) const {
	const float dx = px - x, dy = py - y;
	const float d2 = dx * dx + dy * dy;
	if (d2 > MG_RANGE * MG_RANGE || d2 < 0.01f) {
		return false;
	}
	return std::fabs(wrap_angle(yaw_of(dx, dy) - yaw_center)) <= half_arc;
}

int MgTurret::pick_target(const Horde &horde, const SmokeField *smoke) const {
	if (smoke && !smoke->near(x, y, MG_RANGE)) {
		smoke = nullptr; // no cloud anywhere in reach: the plain pick
	}
	// Nearest live zombie in the arc; equal distances go to the lowest index, so the hash query
	// and the linear scan pick the same target.
	int best = -1;
	float best_d2 = MG_RANGE * MG_RANGE;
	auto consider = [&](int j) {
		const size_t i = static_cast<size_t>(j);
		if (!horde.alive[i]) {
			return;
		}
		const float dx = horde.x[i] - x, dy = horde.y[i] - y;
		const float d2 = dx * dx + dy * dy;
		if ((d2 < best_d2 || (d2 == best_d2 && best >= 0 && j < best)) && in_arc(horde.x[i], horde.y[i]) &&
				!(smoke && smoke->blocks(x, y, horde.x[i], horde.y[i]))) {
			best_d2 = d2;
			best = j;
		}
	};
	if (horde.hash_valid() && horde.alive_count > Horde::QUERY_MIN_ALIVE) {
		horde.query(x, y, MG_RANGE, consider);
	} else {
		for (size_t i = 0; i < horde.capacity(); ++i) {
			consider(static_cast<int>(i));
		}
	}
	return best;
}

MgTurret::Result MgTurret::update(float dt, Horde &horde, bool lit, int &ammo, Rng &rng, std::vector<ShotEvent> *shots, int id, const MgMods &mods) {
	Result r;
	firing -= dt * 0.5f;
	if (firing < 0.0f) {
		firing = 0.0f;
	}
	flash -= dt;
	if (flash < 0.0f) {
		flash = 0.0f;
	}

	// Validate / reacquire target.
	retarget_timer -= dt;
	const bool target_ok = target >= 0 && static_cast<size_t>(target) < horde.capacity() &&
			horde.alive[static_cast<size_t>(target)] && in_arc(horde.x[static_cast<size_t>(target)], horde.y[static_cast<size_t>(target)]);
	if (!target_ok || retarget_timer <= 0.0f) {
		target = pick_target(horde, mods.smoke);
		retarget_timer = 0.5f;
	}
	if (target < 0) {
		fire_acc = 0.0f;
		return r;
	}

	const size_t t = static_cast<size_t>(target);
	const float dx = horde.x[t] - x, dy = horde.y[t] - y;
	const float want = yaw_of(dx, dy);
	const float diff = wrap_angle(want - yaw);
	const float step = mods.yaw_rate * dt;
	yaw = std::fabs(diff) <= step ? want : wrap_angle(yaw + (diff > 0.0f ? step : -step));
	// Never leave the arc.
	const float off = wrap_angle(yaw - yaw_center);
	if (off > half_arc) {
		yaw = wrap_angle(yaw_center + half_arc);
	} else if (off < -half_arc) {
		yaw = wrap_angle(yaw_center - half_arc);
	}

	const float aim_err = std::fabs(wrap_angle(want - yaw));
	if (aim_err > MG_ALIGN_TOL || ammo <= 0) {
		fire_acc = 0.0f;
		return r;
	}

	fire_acc += dt * MG_ROUNDS_PER_S;
	const float base_hit = MG_HIT_CHANCE + mods.hit_bonus;
	float hit_chance = lit ? base_hit * mods.lit_mult : base_hit;
	if (mods.smoke && mods.smoke->any()) {
		hit_chance *= SmokeField::hit_mult(mods.smoke->depth(x, y, horde.x[t], horde.y[t]));
	}
	const float dist = std::sqrt(dx * dx + dy * dy);
	const Vec2 dir = yaw_dir(yaw);
	while (fire_acc >= 1.0f && ammo > 0 && horde.alive[t]) {
		fire_acc -= 1.0f;
		--ammo;
		++r.rounds;
		++round_counter;
		firing = 1.0f;
		flash = 0.06f;
		const bool hit = rng.chance(hit_chance);
		if (hit) {
			++r.hits;
			horde.hp[t] -= MG_DAMAGE;
			if (horde.hp[t] <= 0.0f) {
				horde.kill(target);
				++r.kills;
			}
		}
		if (shots) {
			ShotEvent s;
			s.turret = id;
			s.ox = x + dir.x * MG_MUZZLE_OFFSET;
			s.oy = y + dir.y * MG_MUZZLE_OFFSET;
			s.yaw = yaw; // tracers follow the barrel, never the target
			s.tracer = (round_counter % MG_TRACER_EVERY) == 0;
			s.hit = hit;
			s.length = hit ? dist - MG_MUZZLE_OFFSET : MG_RANGE;
			shots->push_back(s);
		}
	}
	if (!horde.alive[t]) {
		target = -1;
	}
	return r;
}

} // namespace dp
