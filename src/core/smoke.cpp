#include "smoke.h"

#include <algorithm>
#include <cmath>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace dp {

namespace {
inline int lowest_bit(uint64_t m) {
#if defined(_MSC_VER)
	unsigned long i = 0;
	_BitScanForward64(&i, m);
	return static_cast<int>(i);
#else
	return __builtin_ctzll(m);
#endif
}
} // namespace

float SmokeCloud::now_density() const {
	if (!alive) {
		return 0.0f;
	}
	const float fin = std::min(1.0f, t / SMOKE_FADE_IN_S);
	if (key != 0) {
		return density * fin; // held by its source: full while the fire burns
	}
	const float fout = fade_s > 0.0f ? clampf((life - t) / fade_s, 0.0f, 1.0f) : 1.0f;
	return density * fin * fout;
}

void SmokeField::reset(float map_w_m, float map_h_m) {
	gw_ = std::max(1, static_cast<int>(std::ceil(map_w_m / SMOKE_GRID_M)));
	gh_ = std::max(1, static_cast<int>(std::ceil(map_h_m / SMOKE_GRID_M)));
	grid_.assign(static_cast<size_t>(gw_ * gh_), 0);
	clear();
}

void SmokeField::clear() {
	for (SmokeCloud &c : clouds_) {
		c = SmokeCloud();
	}
	alive_ = 0;
	std::fill(grid_.begin(), grid_.end(), 0);
}

namespace {
bool sane(float x, float y, float r, float density, float life) {
	return std::isfinite(x) && std::isfinite(y) && std::isfinite(r) && std::isfinite(density) && std::isfinite(life) && r > 0.0f && density > 0.0f &&
			life > 0.0f;
}
} // namespace

int SmokeField::spawn(float x, float y, float r, float density, float life, SmokeKind kind, float drift) {
	if (!sane(x, y, r, density, life)) {
		return -1;
	}
	int slot = -1;
	float weakest = 0.0f;
	for (int i = 0; i < SMOKE_MAX; ++i) {
		const SmokeCloud &c = clouds_[i];
		if (!c.alive) {
			slot = i;
			break;
		}
		if (c.key != 0) {
			continue; // a burning source keeps its cloud
		}
		const float left = c.dn * std::max(0.0f, c.life - c.t);
		if (slot < 0 || left < weakest) {
			slot = i;
			weakest = left;
		}
	}
	if (slot < 0) {
		return -1;
	}
	SmokeCloud &c = clouds_[slot];
	if (!c.alive) {
		++alive_;
	}
	c = SmokeCloud();
	c.alive = true;
	c.x = x;
	c.y = y;
	c.r = c.r0 = r;
	c.density = density;
	c.life = life;
	c.fade_s = life * SMOKE_FADE_FRAC;
	c.kind = kind;
	c.drift = std::isfinite(drift) ? clampf(drift, 0.0f, 1.0f) : 0.0f;
	c.dn = 0.0f;
	rebuild_grid();
	return slot;
}

int SmokeField::keep(uint32_t key, float x, float y, float r, float density, SmokeKind kind) {
	if (key == 0 || !sane(x, y, r, density, 1.0f)) {
		return -1;
	}
	for (int i = 0; i < SMOKE_MAX; ++i) {
		SmokeCloud &c = clouds_[i];
		if (c.alive && c.key == key) {
			c.x = x;
			c.y = y;
			c.r = c.r0 = r;
			c.density = density;
			c.kind = kind;
			c.seen = true;
			return i;
		}
	}
	const int slot = spawn(x, y, r, density, 1.0f, kind);
	if (slot >= 0) {
		clouds_[slot].key = key;
		clouds_[slot].seen = true;
	}
	return slot;
}

void SmokeField::update(float dt, float wind_vx, float wind_vy) {
	if (alive_ == 0) {
		return;
	}
	if (!(dt > 0.0f)) {
		dt = 0.0f;
	}
	const float vx = std::isfinite(wind_vx) ? wind_vx * SMOKE_DRIFT : 0.0f, vy = std::isfinite(wind_vy) ? wind_vy * SMOKE_DRIFT : 0.0f;
	int n = 0;
	for (SmokeCloud &c : clouds_) {
		if (!c.alive) {
			continue;
		}
		c.t += dt;
		if (c.key != 0) {
			if (!c.seen) {
				// The fire went out (repaired, burnt down, slot reused): drift off and thin out.
				c.key = 0;
				c.life = c.t + SMOKE_KEPT_FADE_S;
				c.fade_s = SMOKE_KEPT_FADE_S;
			}
			c.seen = false;
		}
		if (c.key == 0) {
			if (c.t >= c.life) {
				c = SmokeCloud();
				continue;
			}
			c.x += vx * c.drift * dt;
			c.y += vy * c.drift * dt;
			c.r = c.r0 * (1.0f + SMOKE_GROW * std::min(1.0f, c.t / c.life));
		}
		c.dn = c.now_density();
		++n;
	}
	alive_ = n;
	rebuild_grid();
}

void SmokeField::rebuild_grid() {
	std::fill(grid_.begin(), grid_.end(), 0);
	if (gw_ <= 0) {
		return;
	}
	for (int i = 0; i < SMOKE_MAX; ++i) {
		const SmokeCloud &c = clouds_[i];
		if (!c.alive) {
			continue;
		}
		const int x0 = std::clamp(static_cast<int>(std::floor((c.x - c.r) / SMOKE_GRID_M)), 0, gw_ - 1);
		const int x1 = std::clamp(static_cast<int>(std::floor((c.x + c.r) / SMOKE_GRID_M)), 0, gw_ - 1);
		const int y0 = std::clamp(static_cast<int>(std::floor((c.y - c.r) / SMOKE_GRID_M)), 0, gh_ - 1);
		const int y1 = std::clamp(static_cast<int>(std::floor((c.y + c.r) / SMOKE_GRID_M)), 0, gh_ - 1);
		const uint64_t bit = uint64_t(1) << i;
		for (int gy = y0; gy <= y1; ++gy) {
			for (int gx = x0; gx <= x1; ++gx) {
				grid_[static_cast<size_t>(gy * gw_ + gx)] |= bit;
			}
		}
	}
}

uint64_t SmokeField::mask_box(float x0, float y0, float x1, float y1) const {
	if (alive_ == 0 || gw_ <= 0 || !(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1))) {
		return 0;
	}
	const int gx0 = std::clamp(static_cast<int>(std::floor(std::min(x0, x1) / SMOKE_GRID_M)), 0, gw_ - 1);
	const int gx1 = std::clamp(static_cast<int>(std::floor(std::max(x0, x1) / SMOKE_GRID_M)), 0, gw_ - 1);
	const int gy0 = std::clamp(static_cast<int>(std::floor(std::min(y0, y1) / SMOKE_GRID_M)), 0, gh_ - 1);
	const int gy1 = std::clamp(static_cast<int>(std::floor(std::max(y0, y1) / SMOKE_GRID_M)), 0, gh_ - 1);
	uint64_t m = 0;
	for (int gy = gy0; gy <= gy1; ++gy) {
		const uint64_t *row = &grid_[static_cast<size_t>(gy * gw_)];
		for (int gx = gx0; gx <= gx1; ++gx) {
			m |= row[gx];
		}
	}
	return m;
}

bool SmokeField::near(float x, float y, float r) const {
	return mask_box(x - r, y - r, x + r, y + r) != 0;
}

float SmokeField::depth(float ax, float ay, float bx, float by) const {
	uint64_t m = mask_box(ax, ay, bx, by);
	if (m == 0) {
		return 0.0f;
	}
	++queries_;
	const float dx = bx - ax, dy = by - ay;
	const float len = std::sqrt(dx * dx + dy * dy);
	if (len < 0.01f) {
		return point_depth(ax, ay);
	}
	const float ux = dx / len, uy = dy / len;
	float sum = 0.0f;
	while (m) {
		const int i = lowest_bit(m);
		m &= m - 1;
		const SmokeCloud &c = clouds_[i];
		if (c.dn <= 0.0f) {
			continue;
		}
		const float cx = c.x - ax, cy = c.y - ay;
		const float along = cx * ux + cy * uy;
		const float perp = cx * uy - cy * ux;
		const float r2 = c.r * c.r, p2 = perp * perp;
		if (p2 >= r2) {
			continue;
		}
		const float half = std::sqrt(r2 - p2);
		const float s0 = std::max(0.0f, along - half), s1 = std::min(len, along + half);
		if (s1 > s0) {
			sum += c.dn * (s1 - s0) / (2.0f * c.r);
		}
	}
	return sum;
}

float SmokeField::point_depth(float x, float y) const {
	uint64_t m = mask_box(x, y, x, y);
	float sum = 0.0f;
	while (m) {
		const int i = lowest_bit(m);
		m &= m - 1;
		const SmokeCloud &c = clouds_[i];
		const float dx = x - c.x, dy = y - c.y, d2 = dx * dx + dy * dy, r2 = c.r * c.r;
		if (d2 < r2) {
			sum += c.dn * std::sqrt(1.0f - d2 / r2);
		}
	}
	return sum;
}

float SmokeField::hit_mult(float depth) {
	if (!(depth >= SMOKE_THIN)) {
		return 1.0f;
	}
	return std::max(1.0f - SMOKE_HIT_PENALTY, 1.0f - SMOKE_HIT_PENALTY * depth);
}

} // namespace dp
