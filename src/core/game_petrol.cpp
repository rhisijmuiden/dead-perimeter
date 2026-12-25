// Petrol stations on the map and the fuel run: a fuel tanker drives to and fro between a claimed station
// and the base until the station is dry. Contract: docs/ARCHITECTURE.md "Petrol stations and the fuel run".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

void Game::reset_petrol() {
	petrol_.clear();
	petrol_t_ = 0.0f;
	tanker_blasts_.clear();
	Rng rng(seed * 0xC2B2AE3D27D4EB4Full + 91u); // own stream
	for (size_t i = 0; i < terrain.stations.size(); ++i) {
		PetrolSite p;
		p.fuel = p.fuel_max = static_cast<float>(50 * rng.range_i(STATION_FUEL_MIN / 50, STATION_FUEL_MAX / 50));
		petrol_.push_back(p);
	}
}

int Game::petrol_station_near(float x, float y, float r) const {
	int best = -1;
	float best_d = r;
	for (size_t i = 0; i < terrain.stations.size(); ++i) {
		const Vec2 c = terrain.stations[i].center();
		const float d = std::hypot(c.x - x, c.y - y); // NaN never passes
		if (d <= best_d) {
			best_d = d;
			best = static_cast<int>(i);
		}
	}
	return best;
}

int Game::petrol_tankers(int station) const {
	int n = 0;
	for (const Vehicle &v : vehicles_) {
		n += v.alive() && v.tanker.leg != TankerLeg::None && v.tanker.station == station ? 1 : 0;
	}
	return n;
}

bool Game::own_people_near(Vec2 c, float r) const {
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && !v.inbound && std::hypot(v.x - c.x, v.y - c.y) <= r) {
			return true;
		}
	}
	for (const Squad &q : squads_) {
		for (const Soldier &so : q.soldiers) {
			if (!so.inside && !so.aboard && std::hypot(so.x - c.x, so.y - c.y) <= r) {
				return true;
			}
		}
	}
	return false;
}

// Claims: own people or a vehicle at the station and no dead around for STATION_CLAIM_S.
void Game::update_petrol(float dt) {
	petrol_t_ += dt;
	if (petrol_t_ < STATION_CHECK_S) {
		return;
	}
	const float step = petrol_t_;
	petrol_t_ = 0.0f;
	for (size_t i = 0; i < petrol_.size(); ++i) {
		PetrolSite &p = petrol_[i];
		if (p.claimed) {
			continue;
		}
		const Vec2 c = terrain.stations[i].center();
		p.contested = false;
		if (!own_people_near(c, STATION_CLAIM_R)) {
			p.claim_t = 0.0f;
			continue;
		}
		if (zombie_near(c.x, c.y, STATION_CLEAR_R)) {
			p.contested = true; // the clock stands still until they are gone
			continue;
		}
		p.claim_t += step;
		if (p.claim_t >= STATION_CLAIM_S) {
			p.claimed = true;
			p.claim_t = STATION_CLAIM_S;
			GameEvent e;
			e.type = GameEvent::StationClaimed;
			e.a = static_cast<int>(i);
			e.f = c.x;
			e.g = c.y;
			events.push_back(e);
		}
	}
}

// Off to the station (first trip or the next one). False: no route search left this step, try again.
bool Game::tanker_depart(Vehicle &v) {
	if (!vehicle_replan_ok()) {
		return false;
	}
	TankerState &t = v.tanker;
	bool other = false; // is the first bay taken?
	for (const Vehicle &o : vehicles_) {
		other = other || (o.id != v.id && o.alive() && o.tanker.station == t.station && o.tanker.bay == 0 &&
								 (o.tanker.leg == TankerLeg::Out || o.tanker.leg == TankerLeg::Fill));
	}
	t.bay = other ? 1 : 0;
	t.leg = TankerLeg::Out;
	t.wait_t = 0.0f;
	v.order = VehOrder::FuelRun;
	v.a = v.b = terrain.stations[static_cast<size_t>(t.station)].bay(t.bay);
	v.arrived = false;
	v.done_sent = true;
	v.on_apron = false;
	vehicle_set_goal(v, v.a.x, v.a.y, false);
	return true;
}

void Game::tanker_go_home(Vehicle &v) {
	v.tanker.leg = TankerLeg::Home;
	v.order = VehOrder::Return;
	v.has_goal = false; // vehicle_goal picks the bay
	v.arrived = v.in_bay; // ordered while parked at night: it is home already
	v.unreachable = false;
	v.done_sent = true; // no "return" report on every trip
	v.sortie_back = false;
}

void Game::tanker_end_run(Vehicle &v, const char *why) {
	v.tanker.leg = TankerLeg::None;
	GameEvent e;
	e.type = GameEvent::FuelRunEnded;
	e.a = v.id;
	e.b = v.tanker.station;
	e.key = why;
	e.name = v.name;
	events.push_back(e);
	v.tanker.station = -1;
}

// The run, before vehicle_goal: Out (order fuel_run) -> Fill -> Home (order return) -> Drain -> Out ...
// It only sets out by day; at dusk it turns home with what it has.
void Game::update_tanker(Vehicle &v, float dt, bool night) {
	if (v.inbound) {
		return;
	}
	TankerState &t = v.tanker;
	const bool home = v.order == VehOrder::Return && v.arrived && !v.has_goal && !v.unreachable;
	auto drain = [&]() { // into the base stock, as far as it has room
		const float amount = std::min({ TANKER_LOAD_L / TANKER_DRAIN_S * dt, t.load, std::max(0.0f, fuel_cap() - fuel) });
		t.load -= amount;
		fuel += amount;
	};
	if (t.leg == TankerLeg::None) {
		if (home && t.load > 0.0f) {
			drain(); // brought back on a normal return order
		}
		return;
	}
	PetrolSite &p = petrol_[static_cast<size_t>(t.station)];
	const Vec2 c = terrain.stations[static_cast<size_t>(t.station)].center();
	switch (t.leg) {
		case TankerLeg::Out:
			if (night || p.fuel <= 0.0f) {
				tanker_go_home(v);
			} else if (v.arrived && std::hypot(v.x - c.x, v.y - c.y) <= STATION_REACH_M) {
				t.leg = TankerLeg::Fill;
				t.wait_t = 0.0f;
				v.unreachable = false; // next to the bay will do
			} else if (v.arrived && v.unreachable && (t.wait_t += dt) > 2.0f * TANKER_WAIT_S) {
				tanker_go_home(v); // the way was cut after the order
				tanker_end_run(v, "blocked");
			}
			return;
		case TankerLeg::Fill:
			if (!p.claimed) { // claiming takes a moment; the dead can keep it from happening at all
				t.wait_t += dt;
				if (t.wait_t > TANKER_WAIT_S) {
					tanker_go_home(v);
					tanker_end_run(v, "dead");
				}
				return;
			}
			{
				const float amount = std::min({ TANKER_LOAD_L / TANKER_FILL_S * dt, p.fuel, TANKER_LOAD_L - t.load });
				t.load += amount;
				p.fuel -= amount;
			}
			if (p.fuel < 0.01f) {
				p.fuel = 0.0f;
			}
			if (night || p.fuel <= 0.0f || t.load >= TANKER_LOAD_L - 0.01f) {
				tanker_go_home(v);
			}
			return;
		case TankerLeg::Home:
			if (home) {
				t.leg = TankerLeg::Drain;
			}
			return;
		case TankerLeg::Drain:
			drain();
			if (t.load > 0.01f) {
				return; // still draining, or the store is full: waits for room
			}
			t.load = 0.0f;
			if (p.fuel <= 0.0f) {
				tanker_end_run(v, "empty");
			} else if (!night) {
				tanker_depart(v);
			}
			return;
		default:
			return;
	}
}

// Tankers that went up with fuel aboard: a blast around the wreck. After the vehicle loop, because it can
// take other vehicles with it (which may add to the list). The cap is twice the vehicle limit: out of reach in play.
void Game::flush_tanker_blasts() {
	for (size_t i = 0; i < tanker_blasts_.size() && i < static_cast<size_t>(VEH_MAX) * 2; ++i) {
		const Vec2 b = tanker_blasts_[i];
		const int kills = blast_damage(b.x, b.y, TANKER_KILL_R, TANKER_HURT_R, TANKER_HURT_DMG, true, TANKER_STRUCT_R, TANKER_STRUCT_DMG, "DEATH_TANKER");
		for (Vehicle &v : vehicles_) {
			const float d = std::hypot(v.x - b.x, v.y - b.y);
			if (!v.alive() || v.in_bay || d >= TANKER_HURT_R) {
				continue;
			}
			v.hp -= TANKER_VEHICLE_DMG * (1.0f - d / TANKER_HURT_R) * (1.0f - vehicle_info(v.kind).armour);
			if (v.hp <= 0.0f) {
				vehicle_destroyed(v);
			}
		}
		GameEvent e;
		e.type = GameEvent::TankerExploded;
		e.a = kills;
		e.f = b.x;
		e.g = b.y;
		events.push_back(e);
	}
	tanker_blasts_.clear();
}

} // namespace dp
