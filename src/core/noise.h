// Noise Level (0..100) and the horde size formula.
#pragma once

#include <cmath>

namespace dp {

constexpr float NOISE_GENERATOR = 30.0f;
constexpr float NOISE_MG = 25.0f;
constexpr float NOISE_CONSTRUCTION = 10.0f;
constexpr float NOISE_DECAY_PER_HOUR = 5.0f;

// horde_size = round((10 + 1.2*noise) * (1 + 0.35*(night-1))), minimum 8.
inline int horde_size(float noise, int night) {
	if (night < 1) {
		night = 1;
	}
	const float v = (10.0f + 1.2f * noise) * (1.0f + 0.35f * static_cast<float>(night - 1));
	const int n = static_cast<int>(std::lround(v));
	return n < 8 ? 8 : n;
}

struct NoiseLevel {
	float level = 0.0f;

	// target: sum of active sources right now. Rises fast towards it, decays slowly (per in-game hour).
	void update(float target, float dt_real, float game_hours) {
		if (target > 100.0f) {
			target = 100.0f;
		}
		if (target > level) {
			const float k = dt_real * 1.5f;
			level += (target - level) * (k > 1.0f ? 1.0f : k);
		} else {
			level -= NOISE_DECAY_PER_HOUR * game_hours;
			if (level < target) {
				level = target;
			}
		}
		if (level < 0.0f) {
			level = 0.0f;
		}
	}
};

} // namespace dp
