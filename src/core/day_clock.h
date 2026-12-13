// Day/night clock. Day 06:00-20:00 = 480 s, night 20:00-06:00 = 240 s at x1.
#pragma once

namespace dp {

constexpr float DAY_START_MIN = 6.0f * 60.0f;
constexpr float NIGHT_START_MIN = 20.0f * 60.0f;
constexpr float DAY_REAL_S = 480.0f;
constexpr float NIGHT_REAL_S = 240.0f;

struct DayClock {
	int day = 1;
	float minutes = 8.0f * 60.0f; // 0..1440

	bool is_night() const { return minutes >= NIGHT_START_MIN || minutes < DAY_START_MIN; }
	// In-game minutes per real second in the current phase.
	float rate() const {
		return is_night() ? (600.0f / NIGHT_REAL_S) : (840.0f / DAY_REAL_S);
	}
	float phase_progress() const {
		if (!is_night()) {
			return (minutes - DAY_START_MIN) / 840.0f;
		}
		float m = minutes - NIGHT_START_MIN;
		if (m < 0.0f) {
			m += 1440.0f;
		}
		return m / 600.0f;
	}

	struct Tick {
		bool dusk = false;
		bool dawn = false;
		float game_minutes = 0.0f;
	};

	// Advance dt real seconds (already scaled). Phase boundaries are not overshot in one call,
	// so the caller sees every transition.
	Tick advance(float dt) {
		Tick t;
		const bool was_night = is_night();
		const float boundary = was_night ? DAY_START_MIN : NIGHT_START_MIN;
		float to_boundary = boundary - minutes;
		if (to_boundary <= 0.0f) {
			to_boundary += 1440.0f;
		}
		float dm = dt * rate();
		if (dm >= to_boundary) {
			dm = to_boundary;
		}
		minutes += dm;
		if (minutes >= 1440.0f) {
			minutes -= 1440.0f;
		}
		t.game_minutes = dm;
		if (dm == to_boundary) {
			minutes = boundary; // snap exactly
			if (was_night) {
				t.dawn = true;
				++day;
			} else {
				t.dusk = true;
			}
		}
		return t;
	}
};

} // namespace dp
