// The coal plant and the old high-voltage line. The dead hold the plant until it is cleared; the pylons that
// fell are repaired by whoever is sent there. Contract: docs/ARCHITECTURE.md "Coal plant and the old
// high-voltage line".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {
float dist(float ax, float ay, float bx, float by) { return std::hypot(ax - bx, ay - by); }
} // namespace

void Game::reset_plant() {
	plant_ = PlantSite();
	pylons_.clear();
	plant_rng_ = Rng(seed * 0xD6E8FEB86659FD93ull + 13u);
	plant_t_ = 0.0f;
	plant_target_on_ = false;
	plant_connected_ = false;
	plant_kw_ = 0.0f;
	if (terrain.plant.exists()) {
		plant_.garrison = PLANT_DEAD;
	}
	for (const OldPylon &p : terrain.pylons) {
		PylonSite s;
		s.standing = !p.broken;
		pylons_.push_back(s);
	}
	power_dirty_ = true;
}

bool Game::plant_company(float r) const {
	const Vec2 y = terrain.plant.yard();
	if (own_people_near(y, r)) {
		return true;
	}
	for (const Structure &s : structures) {
		if (s.kind == Kind::DroneStation && s.drone.state != DroneMode::Docked && s.drone.state != DroneMode::Charging &&
				dist(s.drone.x, s.drone.y, y.x, y.y) <= r) {
			return true;
		}
		if (s.kind == Kind::MgNest || s.kind == Kind::Ciws) { // guns built out there
			const Vec2 c = s.center();
			if (dist(c.x, c.y, y.x, y.y) <= r) {
				return true;
			}
		}
	}
	return false;
}

// The garrison steps onto the map, spread over the free ground round the yard.
void Game::plant_wake() {
	if (plant_.garrison <= 0) {
		return;
	}
	drain_kills(); // before their slots are used again (bodies)
	const Vec2 y = terrain.plant.yard();
	const int slot = take_roam_slot(0, y.x, y.y);
	if (slot < 0) {
		return; // every group slot is in use: next check
	}
	roam_[slot].site = true;
	plant_.slot = slot;
	plant_.awake = 0;
	for (int i = 0; i < plant_.garrison; ++i) {
		Vec2 p = y;
		for (int tries = 0; tries < 12; ++tries) {
			const float a = plant_rng_.range(0.0f, 2.0f * PI), r = PLANT_SPREAD_M * std::sqrt(plant_rng_.uniform());
			const Vec2 q{ y.x + std::cos(a) * r, y.y + std::sin(a) * r };
			const CellPos c{ static_cast<int>(q.x / CELL), static_cast<int>(q.y / CELL) };
			if (q.x > 0.0f && q.y > 0.0f && in_bounds(c) && !is_blocked(cell_index(c))) {
				p = q;
				break;
			}
		}
		const int k = horde.spawn(p.x, p.y, plant_rng_.range(0.85f, 1.15f), static_cast<uint32_t>(plant_rng_.next()));
		horde.heading[static_cast<size_t>(k)] = plant_rng_.range(-PI, PI);
		horde.roam[static_cast<size_t>(k)] = static_cast<uint8_t>(slot + 1);
		++plant_.awake;
	}
	plant_.garrison = 0;
}

// Nobody of ours near for a while: whoever is left goes back to a number.
void Game::plant_sleep() {
	int n = 0;
	for (size_t i = 0; i < horde.capacity(); ++i) {
		if (horde.alive[i] && horde.roam[i] == plant_.slot + 1) {
			horde.roam[i] = 0;
			horde.remove(static_cast<int>(i));
			++n;
		}
	}
	plant_.garrison = n;
	plant_.awake = 0;
	roam_[plant_.slot] = RoamGroup();
	plant_.slot = -1;
}

void Game::plant_shock(float x, float y) {
	if (!terrain.plant.exists() || plant_.held) {
		return;
	}
	const Vec2 c = terrain.plant.yard();
	if (dist(x, y, c.x, c.y) > PLANT_SHELL_WAKE_M) {
		return;
	}
	if (plant_.slot < 0) {
		plant_wake();
	}
	plant_.quiet_t = std::min(plant_.quiet_t, PLANT_SLEEP_S - PLANT_SHELL_AWAKE_S);
}

void Game::update_plant(float dt) {
	plant_t_ += dt;
	if (plant_t_ < PLANT_CHECK_S) {
		return;
	}
	const float step = plant_t_;
	plant_t_ = 0.0f;
	// The old line: own people next to a fallen pylon put it back up.
	if (research_done(Research::GridRepair)) {
		for (size_t i = 0; i < pylons_.size(); ++i) {
			PylonSite &p = pylons_[i];
			if (p.standing) {
				continue;
			}
			const Vec2 c = terrain.pylons[i].center();
			p.contested = false;
			if (!own_people_near(c, PYLON_FIX_R)) {
				continue; // half-done work stays
			}
			if (zombie_near(c.x, c.y, PYLON_CLEAR_R)) {
				p.contested = true;
				continue;
			}
			if (materials < PYLON_FIX_COST) {
				continue;
			}
			p.fix_t += step;
			if (p.fix_t < PYLON_FIX_S) {
				continue;
			}
			materials -= PYLON_FIX_COST;
			p.standing = true;
			power_dirty_ = true;
			GameEvent e;
			e.type = GameEvent::PylonRepaired;
			e.a = static_cast<int>(i);
			for (const PylonSite &o : pylons_) {
				e.b += o.standing ? 0 : 1;
			}
			e.f = c.x;
			e.g = c.y;
			events.push_back(e);
		}
	}
	if (!terrain.plant.exists()) {
		return;
	}
	const Vec2 y = terrain.plant.yard();
	// Garrison: on the map only while there is somebody to see or meet it.
	plant_target_on_ = false;
	if (plant_.slot >= 0) {
		if (!roam_[plant_.slot].active || !roam_[plant_.slot].site) {
			plant_.slot = -1; // all dead or led away (update_roaming freed the slot)
			plant_.awake = 0;
		} else {
			plant_.awake = 0;
			for (size_t i = 0; i < horde.capacity(); ++i) {
				plant_.awake += horde.alive[i] && horde.roam[i] == plant_.slot + 1 ? 1 : 0;
			}
		}
	}
	const bool near = !fog_ || plant_company(plant_.slot >= 0 ? PLANT_SLEEP_M : PLANT_WAKE_M);
	if (plant_.slot < 0 && plant_.garrison > 0) {
		bool decoy = false; // a decoy in earshot leads them away
		for (const Lure &l : lures_) {
			decoy = decoy || (l.decoy && dist(l.x, l.y, y.x, y.y) <= l.pull);
		}
		if (near || decoy) {
			plant_wake();
			plant_.quiet_t = 0.0f;
		}
	} else if (plant_.slot >= 0) {
		plant_.quiet_t = near ? std::min(plant_.quiet_t, 0.0f) : plant_.quiet_t + step;
		if (plant_.quiet_t >= PLANT_SLEEP_S) {
			plant_sleep();
			plant_.quiet_t = 0.0f;
		} else { // whoever of ours is nearest the yard
			float best = PLANT_CHASE_M;
			auto look = [&](float x, float z) {
				const float d = dist(x, z, y.x, y.y);
				if (d < best) {
					best = d;
					plant_target_ = Vec2{ x, z };
					plant_target_on_ = true;
				}
			};
			for (const Vehicle &v : vehicles_) {
				// A standing outpost goes unseen here too, until it is in contact or fires.
				const bool hidden = v.post.stage != PostStage::Folded && v.contacts == 0 && v.firing <= 0.05f;
				if (v.alive() && !v.inbound && !hidden) {
					look(v.x, v.y);
				}
			}
			for (const Squad &q : squads_) {
				for (const Soldier &so : q.soldiers) {
					if (!so.inside && !so.aboard) {
						look(so.x, so.y);
					}
				}
			}
		}
	}
	auto report = [&](GameEvent::Type t) {
		GameEvent e;
		e.type = t;
		e.f = y.x;
		e.g = y.y;
		events.push_back(e);
	};
	if (!plant_.held) {
		plant_.contested = false;
		if (!own_people_near(y, PLANT_CLAIM_R)) {
			plant_.claim_t = 0.0f;
			return;
		}
		if (plant_dead() > 0 || zombie_near(y.x, y.y, PLANT_CLEAR_R)) {
			plant_.contested = true; // the clock stands still until they are gone
			return;
		}
		plant_.claim_t += step;
		if (plant_.claim_t < PLANT_CLAIM_S) {
			return;
		}
		plant_.held = true;
		plant_.claim_t = plant_.lose_t = 0.0f;
		power_dirty_ = true;
		if (!plant_.taken_once) {
			plant_.taken_once = true;
			cp += PLANT_CP;
			rp += PLANT_RP;
		}
		report(GameEvent::PlantTaken);
		return;
	}
	// Held: the dead take it back when enough of them stand round it and nobody of ours is there.
	int dead = 0;
	horde.query(y.x, y.y, PLANT_LOSE_R, [&](int j) {
		const size_t k = static_cast<size_t>(j);
		dead += horde.alive[k] && dist(horde.x[k], horde.y[k], y.x, y.y) <= PLANT_LOSE_R ? 1 : 0;
	});
	if (dead < PLANT_LOSE_DEAD || plant_company(PLANT_GUARD_R)) {
		plant_.lose_t = 0.0f;
		return;
	}
	plant_.lose_t += step;
	if (plant_.lose_t >= PLANT_LOSE_S) {
		plant_.held = false;
		plant_.on = false;
		plant_.lose_t = 0.0f;
		plant_.garrison = PLANT_DEAD_RETAKEN;
		power_dirty_ = true;
		report(GameEvent::PlantLost);
	}
}

const char *Game::check_plant() const {
	if (!terrain.plant.exists()) {
		return "ERR_NO_PLANT";
	}
	if (!research_done(Research::CoalPower)) {
		return "ERR_NOT_RESEARCHED";
	}
	if (!plant_.held) {
		return "ERR_PLANT_NOT_HELD";
	}
	if (!plant_.started && materials < PLANT_START_COST) {
		return "ERR_NO_MATERIALS";
	}
	return "";
}

bool Game::set_plant(bool on) {
	if (game_over || on == plant_.on) {
		return false;
	}
	if (on) {
		if (check_plant()[0] != 0) {
			return false;
		}
		if (!plant_.started) {
			materials -= PLANT_START_COST;
			plant_.started = true;
		}
	}
	plant_.on = on;
	power_dirty_ = true;
	return true;
}

// Restored territory: a plant that powers the base impresses High Command every morning.
void Game::plant_dawn() {
	if (plant_.on && plant_connected_ && plant_.run_min >= PLANT_DAWN_MIN) {
		rating_up("RATING_TERRITORY");
	}
}

void Game::debug_take_plant() {
	if (!terrain.plant.exists()) {
		return;
	}
	if (plant_.slot >= 0 && roam_[plant_.slot].active && roam_[plant_.slot].site) {
		plant_sleep();
	}
	plant_.slot = -1;
	plant_.awake = 0;
	plant_.garrison = 0;
	plant_.held = true;
	for (PylonSite &p : pylons_) {
		p.standing = true;
	}
	power_dirty_ = true;
}

} // namespace dp
