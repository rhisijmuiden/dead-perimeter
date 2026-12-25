// Smoke in the simulation (docs/ARCHITECTURE.md "Smoke in the simulation"). Clouds come from the same
// events and the same rules the FX uses for its smoke banks and columns (dp_fx.cpp CAL_INFO,
// DPWorld::update_burning, DPWorld::fx_event): big impacts, collapses, burning structures, wreck
// fires. Transient: not saved, cleared by new_game. No RNG: nothing here shifts a random stream.
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {

// Wreck fire of a destroyed structure, as DPWorld::fx_event (fire size > 0 and burn time).
float wreck_burn_s(Kind k) {
	switch (k) {
		case Kind::Generator:
			return 150.0f;
		case Kind::CommandPost:
			return 180.0f;
		case Kind::Battery:
			return 60.0f;
		case Kind::MgNest:
			return 45.0f;
		case Kind::Ciws:
			return 30.0f;
		case Kind::Tent:
		case Kind::ResearchTent:
		case Kind::Farmhouse:
		case Kind::Warehouse:
		case Kind::Barracks:
		case Kind::SupplyDepot:
		case Kind::Field:
			return 90.0f;
		case Kind::Windmill:
		case Kind::RadarTower:
		case Kind::RadioMast:
		case Kind::DroneStation:
			return 40.0f;
		default:
			return 0.0f; // walls, gates, pumps, poles, sensors: no lasting fire
	}
}

// Kinds whose model comes down in a dust cloud (DPWorld collapses()).
bool collapses(Kind k) {
	switch (k) {
		case Kind::Wall:
		case Kind::Gate:
		case Kind::VehicleGate:
		case Kind::Field:
		case Kind::Helipad:
		case Kind::Airstrip:
		case Kind::Stairs:
		case Kind::MotionSensor:
		case Kind::Pole:
		case Kind::None:
			return false;
		default:
			return true;
	}
}

void spawn_spec(SmokeField &f, float x, float y, const SmokeSpec &s) { f.spawn(x, y, s.r, s.density, s.life, SmokeKind::Bank); }

} // namespace

void Game::smoke_from_event(const GameEvent &e) {
	switch (e.type) {
		case GameEvent::ArtilleryImpact:
			if (e.key == "mortar_illum" || e.key == "howitzer_illum") {
				break; // a flare bursts high up: light, no ground smoke
			}
			if (e.key == "mlrs" || e.key == "mlrs_guided") {
				spawn_spec(smoke_, e.f, e.g, SMOKE_105); // drawn as a 105 mm impact
				break;
			}
			spawn_spec(smoke_, e.f, e.g, e.kind == Kind::Howitzer ? SMOKE_155 : SMOKE_MORTAR);
			break;
		case GameEvent::GunshipImpact:
			if (gunship_gun_from_id(e.key) == 2) {
				spawn_spec(smoke_, e.f, e.g, SMOKE_105); // 25 / 40 mm: no bank
			}
			break;
		case GameEvent::BombBlast:
			spawn_spec(smoke_, e.f, e.g, e.key == "fuel_air_bomb" ? SMOKE_FAE : (e.key == "heavy_bomb_run" ? SMOKE_HEAVY_BOMB : SMOKE_BOMB));
			break;
		case GameEvent::VehicleLost:
			if (const Vehicle *v = vehicle(e.a)) {
				const bool heavy = v->kind == VehicleKind::Mbt || v->kind == VehicleKind::Apc;
				smoke_.spawn(v->x, v->y, heavy ? 5.0f : 4.0f, heavy ? SMOKE_VEH_WRECK_HEAVY_DENSITY : SMOKE_VEH_WRECK_DENSITY, SMOKE_VEH_WRECK_LIFE,
						SmokeKind::Wreck, 0.0f);
			}
			break;
		case GameEvent::StructureDestroyed: {
			const float burn = wreck_burn_s(e.kind);
			if (burn <= 0.0f && !collapses(e.kind)) {
				return; // wall breaches: hundreds of cells, no lasting smoke
			}
			int w = 1, h = 1; // the core keeps the dead entry (kind None) with its footprint
			for (const Structure &s : structures) {
				if (!s.alive() && s.x == e.cell.x && s.y == e.cell.y) {
					w = s.w;
					h = s.h;
					break;
				}
			}
			const float cx = (static_cast<float>(e.cell.x) + 0.5f * static_cast<float>(w)) * CELL;
			const float cy = (static_cast<float>(e.cell.y) + 0.5f * static_cast<float>(h)) * CELL;
			const int big = std::max(w, h);
			if (collapses(e.kind)) {
				smoke_.spawn(cx, cy, 0.5f * static_cast<float>(big) * CELL + 3.0f, SMOKE_COLLAPSE_DENSITY, SMOKE_COLLAPSE_LIFE, SmokeKind::Collapse);
			}
			if (burn > 0.0f) {
				// Rooted column leaning downwind (the FX column bends with the wind from the wreck).
				const float r = big >= 2 ? SMOKE_COLUMN_R + SMOKE_COLUMN_R_PER_CELL * static_cast<float>(big) : SMOKE_FIRE_R + SMOKE_FIRE_R_PER_CELL;
				const Vec2 wd = yaw_dir(wind_dir_);
				const float off = big >= 2 ? r * (0.4f + 0.8f * wind_) : 0.0f;
				smoke_.spawn(cx + wd.x * off, cy + wd.y * off, r, big >= 2 ? SMOKE_WRECK_DENSITY : SMOKE_WRECK_SMALL_DENSITY, burn, SmokeKind::Wreck, 0.0f);
			}
			break;
		}
		default:
			break;
	}
}

void Game::update_smoke(float dt) {
	// New events since the last substep (substep() resets the mark when the list was drained between
	// steps, so events pushed outside a step, e.g. by tests or dev tools, count too).
	for (size_t i = std::min(smoke_ev_seen_, events.size()); i < events.size(); ++i) {
		smoke_from_event(events[i]);
	}
	smoke_ev_seen_ = events.size();
	// Burning structures (the FX rule: alive, not a wall / gate / pole, below 30 % HP). Kept clouds
	// follow the fire; a repaired or destroyed one stops refreshing its cloud and it fades.
	const Vec2 wd = yaw_dir(wind_dir_);
	for (const Structure &s : structures) {
		if (!s.alive() || s.kind == Kind::Wall || s.kind == Kind::Gate || s.kind == Kind::Pole || !(s.max_hp > 0.0f) || s.hp >= 0.3f * s.max_hp) {
			continue;
		}
		const float k = clampf((0.3f * s.max_hp - s.hp) / (0.3f * s.max_hp), 0.0f, 1.0f);
		const int big = std::max(s.w, s.h);
		const Vec2 c = s.center();
		const uint32_t key = (static_cast<uint32_t>(s.x) * 65536u + static_cast<uint32_t>(s.y) + 1u) & 0x7FFFFFFFu;
		if (big >= 2 && k > 0.3f) {
			// Smoke column: a dense cloud over the roof pushed downwind, a wider thinner plume beyond it.
			const float r = SMOKE_COLUMN_R + SMOKE_COLUMN_R_PER_CELL * static_cast<float>(big);
			const float d = SMOKE_COLUMN_DENSITY + SMOKE_COLUMN_DENSITY_K * k;
			const float lean = 0.4f + 0.8f * wind_;
			smoke_.keep(key, c.x + wd.x * r * lean, c.y + wd.y * r * lean, r, d, SmokeKind::Column);
			const float far = r * (1.0f + 2.0f * lean);
			smoke_.keep(key | 0x80000000u, c.x + wd.x * far, c.y + wd.y * far, r * SMOKE_PLUME_R_MULT, d * SMOKE_PLUME_DENSITY_MULT, SmokeKind::Column);
		} else {
			smoke_.keep(key, c.x, c.y, SMOKE_FIRE_R + SMOKE_FIRE_R_PER_CELL * static_cast<float>(big), SMOKE_FIRE_DENSITY + SMOKE_FIRE_DENSITY_K * k,
					SmokeKind::Column);
		}
	}
	if (smoke_.any()) {
		const float ws = 0.5f + 2.5f * wind_; // the FX wind velocity (DPWorld::update_fx)
		smoke_.update(dt, wd.x * ws, wd.y * ws);
	}
}

// A bright light with smoke near it: does the walker at (px, py) see it? Within ZOMBIE_JOG_RADIUS and
// less than SMOKE_BLOCK of smoke in between.
bool Game::smoky_light_near(float px, float py) const {
	const float r2 = ZOMBIE_JOG_RADIUS * ZOMBIE_JOG_RADIUS;
	for (const Vec2 &l : smoky_lights_) {
		const float dx = l.x - px, dy = l.y - py;
		if (dx * dx + dy * dy < r2 && !smoke_.blocks(px, py, l.x, l.y)) {
			return true;
		}
	}
	return false;
}

} // namespace dp
