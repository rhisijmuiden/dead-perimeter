// Small deterministic RNG (SplitMix64). Same seed -> same sequence on every platform.
#pragma once

#include <cstdint>

namespace dp {

struct Rng {
	uint64_t state = 0x9E3779B97F4A7C15ull;

	Rng() = default;
	explicit Rng(uint64_t seed) : state(seed) {}

	uint64_t next() {
		uint64_t z = (state += 0x9E3779B97F4A7C15ull);
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return z ^ (z >> 31);
	}
	// [0, 1)
	float uniform() { return static_cast<float>(next() >> 40) / static_cast<float>(1ull << 24); }
	float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }
	// [lo, hi] inclusive
	int range_i(int lo, int hi) {
		if (hi <= lo) {
			return lo;
		}
		return lo + static_cast<int>(next() % static_cast<uint64_t>(hi - lo + 1));
	}
	bool chance(float p) { return uniform() < p; }
};

} // namespace dp
