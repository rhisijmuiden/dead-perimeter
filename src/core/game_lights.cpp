// Power-grid pass: stand-alone searchlights. A searchlight sits on a wall cell or on its own light
// tower, faces its build rotation and sweeps slowly round it. At night, powered and allowed by its
// mode (auto: always, horde alert: walkers near, hold: dark) it is lit (Structure::running): its pool
// of light is seen, soldiers hit better in it and it draws the dead (game.cpp attractors).
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

Vec2 Game::searchlight_pool(const Structure &s) const {
	const Vec2 c = s.center();
	const Vec2 d = yaw_dir(s.dish);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	return Vec2{ clampf(c.x + d.x * SEARCHLIGHT_REACH, 0.0f, mw), clampf(c.y + d.y * SEARCHLIGHT_REACH, 0.0f, mh) };
}

bool Game::in_searchlight(float x, float y) const {
	const float r2 = SEARCHLIGHT_POOL_R * SEARCHLIGHT_POOL_R;
	for (const Vec2 &p : light_pools_) {
		const float dx = x - p.x, dy = y - p.y;
		if (dx * dx + dy * dy <= r2) {
			return true;
		}
	}
	return false;
}

void Game::update_searchlights(float dt) {
	light_pools_.clear();
	const bool night = clock.is_night();
	const float t = clock.minutes * 60.0f; // in-game seconds: the sweep follows game time
	for (size_t i = 0; i < structures.size(); ++i) {
		Structure &s = structures[i];
		if (s.kind != Kind::Searchlight) {
			continue;
		}
		// Slow sweep round the build facing; every lamp has its own phase.
		const float phase = static_cast<float>((s.x * 7 + s.y * 13) % 17);
		s.dish = wrap_angle(rotation_to_yaw(s.rotation) + SEARCHLIGHT_SWEEP * std::sin(2.0f * PI * t / (SEARCHLIGHT_SWEEP_S * 60.0f) + phase));
		const bool allowed = turret_mode_allows(s, SEARCHLIGHT_ALERT_R, dt);
		s.running = night && s.powered && allowed;
		if (s.running) {
			light_pools_.push_back(searchlight_pool(s));
		}
	}
}

} // namespace dp
