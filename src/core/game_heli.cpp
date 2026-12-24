// Air wing: helipads and their attack helicopters. Contract: docs/ARCHITECTURE.md "Air wing:
// helipads and attack helicopters". A helipad holds one helicopter, requisitioned from High Command
// for CP; it flies in from the map edge and lands. Orders: attack an area (circle it for a while),
// guard the base (circle it until recalled), return. In the air its chain gun and rockets hit only
// the dead; back on the pad it rearms from the ammo stock.
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {

float dist2(float ax, float ay, float bx, float by) {
	const float dx = ax - bx, dy = ay - by;
	return dx * dx + dy * dy;
}

} // namespace

const char *heli_mode_name(HeliMode m) {
	switch (m) {
		case HeliMode::Inbound:
			return "inbound";
		case HeliMode::Parked:
			return "parked";
		case HeliMode::Rearming:
			return "rearming";
		case HeliMode::Outbound:
			return "outbound";
		case HeliMode::OnStation:
			return "on_station";
		case HeliMode::Returning:
			return "returning";
		default:
			return "none";
	}
}

const char *heli_order_name(HeliOrder o) {
	switch (o) {
		case HeliOrder::Attack:
			return "attack";
		case HeliOrder::Guard:
			return "guard";
		default:
			return "";
	}
}

void Game::reset_helis() {
	heli_rockets_.clear();
	heli_rng_ = Rng(seed * 0xD6E8FEB86659FD93ull + 909u);
}

// Structure indices of every helipad, rebuilt when structures were added or removed. update_helis and
// heli_noise run every substep and the render reads it every frame: walking all structures (walls
// included) for at most HELIPAD_MAX pads was the bulk of their cost. Callers still check the kind.
const std::vector<int> &Game::heli_pads() const {
	if (heli_idx_ver_ != structures_version || (!heli_idx_.empty() && static_cast<size_t>(heli_idx_.back()) >= structures.size())) {
		heli_idx_ver_ = structures_version;
		heli_idx_.clear();
		for (size_t i = 0; i < structures.size(); ++i) {
			if (structures[i].kind == Kind::Helipad) {
				heli_idx_.push_back(static_cast<int>(i));
			}
		}
	}
	return heli_idx_;
}

int Game::helipads_built() const {
	int n = 0;
	for (const int i : heli_pads()) {
		n += structures[static_cast<size_t>(i)].kind == Kind::Helipad ? 1 : 0;
	}
	return n;
}

int Game::helipad_index(CellPos cell) const {
	if (!in_bounds(cell)) {
		return -1;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(cell))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::Helipad) {
		return -1;
	}
	return static_cast<int>(si);
}

float Game::heli_noise() const {
	float n = 0.0f;
	for (const int i : heli_pads()) {
		const Structure &s = structures[static_cast<size_t>(i)];
		if (s.kind == Kind::Helipad && heli_of(s).flying()) {
			n += NOISE_HELICOPTER;
		}
	}
	return n;
}

HeliCheck Game::can_request_heli(CellPos cell) const {
	HeliCheck c;
	c.cost = AHELI_CP;
	const int pi = helipad_index(cell);
	if (pi >= 0) {
		const Vec2 p = structures[static_cast<size_t>(pi)].center();
		const Vec2 e = air_entry(p.x, p.y);
		c.eta = std::hypot(p.x - e.x, p.y - e.y) / AHELI_SPEED + AHELI_ALT / AHELI_CLIMB;
	}
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!research_done(Research::AttackHelicopters)) {
		c.reason = "ERR_NOT_RESEARCHED";
		c.requires_node = research_info(static_cast<int>(Research::AttackHelicopters)).id;
	} else if (pi < 0) {
		c.reason = "ERR_NOT_HELIPAD";
	} else if (heli_of(pi).present()) {
		c.reason = "ERR_PAD_TAKEN";
	} else if (cp < static_cast<float>(AHELI_CP)) {
		c.reason = "ERR_NO_CP";
	} else {
		c.ok = true;
	}
	return c;
}

HeliCheck Game::request_heli(CellPos cell) {
	HeliCheck c = can_request_heli(cell);
	if (!c.ok) {
		return c;
	}
	cp -= static_cast<float>(AHELI_CP);
	Structure &s = structures[static_cast<size_t>(helipad_index(cell))];
	const Vec2 p = s.center();
	AttackHeli h;
	h.mode = HeliMode::Inbound;
	h.from = air_entry(p.x, p.y);
	h.x = h.from.x;
	h.y = h.from.y;
	h.alt = AHELI_ALT;
	h.yaw = yaw_of(p.x - h.x, p.y - h.y);
	heli_of(s) = h;
	return c;
}

HeliCheck Game::can_heli_order(CellPos cell, const std::string &order, float x, float y) const {
	HeliCheck c;
	const int pi = helipad_index(cell);
	const bool attack = order == "attack", guard = order == "guard", ret = order == "return";
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const AttackHeli *h = pi >= 0 ? &heli_of(pi) : nullptr;
	if (h && h->present() && (attack || guard)) {
		const Vec2 t = attack ? Vec2{ x, y } : cp_center();
		const float d = std::hypot(t.x - h->x, t.y - h->y);
		c.eta = std::isfinite(d) ? d / AHELI_SPEED + (h->flying() ? 0.0f : AHELI_ALT / AHELI_CLIMB) : -1.0f;
	}
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!attack && !guard && !ret) {
		c.reason = "ERR_UNKNOWN_ORDER";
	} else if (pi < 0) {
		c.reason = "ERR_NOT_HELIPAD";
	} else if (!h->present()) {
		c.reason = "ERR_NO_HELI";
	} else if (h->mode == HeliMode::Inbound || h->mode == HeliMode::Rearming) {
		c.reason = "ERR_HELI_BUSY";
	} else if (attack && !(std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh)) {
		c.reason = "ERR_OFF_MAP";
	} else if (!ret && !h->flying() && fuel <= 0.0f) {
		c.reason = "ERR_NO_FUEL";
	} else {
		c.ok = true;
	}
	return c;
}

HeliCheck Game::heli_order(CellPos cell, const std::string &order, float x, float y) {
	HeliCheck c = can_heli_order(cell, order, x, y);
	if (!c.ok) {
		return c;
	}
	AttackHeli &h = heli_of(helipad_index(cell));
	if (order == "return") {
		if (h.flying()) {
			h.mode = HeliMode::Returning;
		}
		return c;
	}
	h.order = order == "attack" ? HeliOrder::Attack : HeliOrder::Guard;
	const Vec2 t = h.order == HeliOrder::Attack ? Vec2{ x, y } : cp_center();
	h.tx = t.x;
	h.ty = t.y;
	h.station = AHELI_STATION_S;
	h.mode = HeliMode::Outbound;
	h.target = -1;
	return c;
}

// Nearest live walker within AHELI_GUN_RANGE of (hx, hy), -1 none. Same pick as a full scan: equal
// distances go to the walker the old search met first (bucket order of the horde.query box when that
// query is cheaper than a scan of every slot, else the lowest slot).
int Game::heli_gun_target(float hx, float hy) const { return nearest_walker(hx, hy, AHELI_GUN_RANGE, false); }

// Nearest live walker within `range` of (hx, hy) (exactly `range` is out), -1 none. Candidates are
// the walkers horde.query(range) would visit when that query is cheaper than a scan of every slot,
// else every slot. Equal distances: `slot_ties` = lowest slot always; otherwise the bucket order of
// the query box in the first case and the lowest slot in the second. Buckets of one hash row are
// contiguous in bucket_items, so a row is one range; rows go outward from (hx, hy) and both the rows
// and each row's width shrink with the best distance so far. With nobody near that is a few dozen
// empty ranges instead of thousands of buckets (or every slot).
int Game::nearest_walker(float hx, float hy, float range, bool slot_ties) const {
	if (!std::isfinite(hx) || !std::isfinite(hy) || !(range > 0.0f)) {
		return -1;
	}
	const float r2 = range * range;
	if (!horde.hash_valid() || !(horde.hash_cell > 0.0f)) {
		int best_j = -1;
		float best = r2;
		for (size_t k = 0; k < horde.capacity(); ++k) {
			if (!horde.alive[k]) {
				continue;
			}
			const float q = dist2(horde.x[k], horde.y[k], hx, hy);
			if (q < best) {
				best = q;
				best_j = static_cast<int>(k);
			}
		}
		return best_j;
	}
	const bool wide = !horde_query_cheaper(range); // stands for a scan of every slot
	const bool by_slot = wide || slot_ties;
	const float cell = horde.hash_cell, slack = horde.hash_slack(), inv_cell = 1.0f / cell;
	// A walker may be up to `slack` from where it was hashed (separation); vehicles can nudge a few
	// more centimetres after the hash: one extra cell of margin on every bound below.
	const float margin = slack + cell;
	// Candidate buckets: exactly horde.query's box when that is what the pick stood for; a margin
	// wider when it stood for a scan of every slot.
	const float qr = range + (wide ? margin : slack);
	const int hw = horde.hash_w, hh = horde.hash_h;
	int x0 = static_cast<int>((hx - qr) / cell), x1 = static_cast<int>((hx + qr) / cell);
	int y0 = static_cast<int>((hy - qr) / cell), y1 = static_cast<int>((hy + qr) / cell);
	x0 = std::max(0, x0);
	y0 = std::max(0, y0);
	x1 = std::min(hw - 1, x1);
	y1 = std::min(hh - 1, y1);
	if (x0 > x1 || y0 > y1) {
		return -1;
	}
	const std::vector<int32_t> &starts = horde.bucket_start;
	const std::vector<int32_t> &items = horde.bucket_items;
	float best = r2;
	int64_t best_key = -1; // q == r2 is out of range, as before
	int best_j = -1;
	auto row = [&](int by) {
		// Nearest a walker hashed in this row can be in y (edge rows hold everything past the edge).
		const float lo = by == 0 ? -INFINITY : static_cast<float>(by) * cell;
		const float hi = by == hh - 1 ? INFINITY : static_cast<float>(by + 1) * cell;
		const float gap = std::max(0.0f, std::max(lo - hy, hy - hi) - margin);
		const float g2 = gap * gap;
		if (g2 > best) {
			return false; // this row and every row beyond it are out
		}
		const int b = by * hw;
		if (starts[static_cast<size_t>(b + x0)] == starts[static_cast<size_t>(b + x1 + 1)]) {
			return true; // nobody hashed in this row of the box: two loads, no clipping
		}
		const float w = std::sqrt(best - g2) + margin;
		const int bx0 = std::max(x0, static_cast<int>(std::floor((hx - w) * inv_cell)));
		const int bx1 = std::min(x1, static_cast<int>(std::floor((hx + w) * inv_cell)));
		if (bx0 > bx1) {
			return true;
		}
		const int k1 = starts[static_cast<size_t>(b + bx1 + 1)];
		for (int k = starts[static_cast<size_t>(b + bx0)]; k < k1; ++k) {
			const int j = items[static_cast<size_t>(k)];
			const size_t u = static_cast<size_t>(j);
			if (!horde.alive[u]) {
				continue;
			}
			const float q = dist2(horde.x[u], horde.y[u], hx, hy);
			if (q > best) {
				continue;
			}
			const int64_t key = by_slot ? j : k;
			if (q < best || key < best_key) {
				best = q;
				best_key = key;
				best_j = j;
			}
		}
		return true;
	};
	const int cy = std::clamp(static_cast<int>(hy / cell), y0, y1);
	bool up = row(cy), down = up;
	for (int d = 1; up || down; ++d) {
		if (up) {
			up = cy - d >= y0 && row(cy - d);
		}
		if (down) {
			down = cy + d <= y1 && row(cy + d);
		}
	}
	return best_j;
}

// Live walkers in the buckets horde.query(x, y, radius) would visit (no distance check, as the rocket
// group count always was), one contiguous range per hash row.
int Game::horde_alive_in_box(float px, float py, float radius) const {
	if (horde.bucket_start.empty() || !std::isfinite(px) || !std::isfinite(py) || !std::isfinite(radius)) {
		return 0;
	}
	radius += horde.hash_slack();
	const float cell = horde.hash_cell;
	int x0 = static_cast<int>((px - radius) / cell), x1 = static_cast<int>((px + radius) / cell);
	int y0 = static_cast<int>((py - radius) / cell), y1 = static_cast<int>((py + radius) / cell);
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 >= horde.hash_w ? horde.hash_w - 1 : x1;
	y1 = y1 >= horde.hash_h ? horde.hash_h - 1 : y1;
	int n = 0;
	for (int by = y0; by <= y1; ++by) {
		if (x0 > x1) {
			break;
		}
		const int b = by * horde.hash_w;
		const int k1 = horde.bucket_start[static_cast<size_t>(b + x1 + 1)];
		for (int k = horde.bucket_start[static_cast<size_t>(b + x0)]; k < k1; ++k) {
			n += horde.alive[static_cast<size_t>(horde.bucket_items[static_cast<size_t>(k)])] ? 1 : 0;
		}
	}
	return n;
}

// Chain gun on the nearest walker within reach of the ground point under the helicopter; a rocket
// at a dense group. Only the dead are hurt.
void Game::heli_fire(int pad, AttackHeli &h, float dt) {
	h.gun_cd = std::max(0.0f, h.gun_cd - dt);
	h.rocket_cd = std::max(0.0f, h.rocket_cd - dt);
	if (h.target >= 0 && (static_cast<size_t>(h.target) >= horde.capacity() || !horde.alive[static_cast<size_t>(h.target)] ||
								 dist2(horde.x[static_cast<size_t>(h.target)], horde.y[static_cast<size_t>(h.target)], h.x, h.y) > AHELI_GUN_RANGE * AHELI_GUN_RANGE)) {
		h.target = -1;
	}
	if (h.target < 0 && (h.gun_cd <= 0.0f || h.rocket_cd <= 0.0f)) {
		h.target = heli_gun_target(h.x, h.y);
	}
	if (h.target < 0) {
		return;
	}
	const size_t t = static_cast<size_t>(h.target);
	const float tx = horde.x[t], ty = horde.y[t];
	h.gun_yaw = yaw_of(tx - h.x, ty - h.y);
	if (h.rockets > 0 && h.rocket_cd <= 0.0f) {
		const int near = horde_alive_in_box(tx, ty, AHELI_ROCKET_GROUP_R);
		if (near - 1 >= AHELI_ROCKET_GROUP) {
			--h.rockets;
			h.rocket_cd = AHELI_ROCKET_S;
			HeliRocket r;
			r.pad = pad;
			r.x = tx;
			r.y = ty;
			r.t = AHELI_ROCKET_FLIGHT_S;
			heli_rockets_.push_back(r);
		}
	}
	if (h.rounds > 0 && h.gun_cd <= 0.0f) {
		--h.rounds;
		h.gun_cd += AHELI_GUN_S;
		// Thermal sight looking down: smoke over the target costs a quarter of what it costs a gunner on the ground.
		const float smoke = smoke_.any() ? smoke_.point_depth(tx, ty) * SMOKE_THERMAL_MULT : 0.0f;
		const bool hit = heli_rng_.chance(AHELI_GUN_HIT * SmokeField::hit_mult(smoke));
		float ex = tx, ey = ty;
		if (hit) {
			h.kills += walker_blast(tx, ty, AHELI_GUN_KILL_R, AHELI_GUN_HURT_R, AHELI_GUN_DMG, true);
		} else {
			ex += heli_rng_.range(-3.0f, 3.0f);
			ey += heli_rng_.range(-3.0f, 3.0f);
		}
		ShotEvent s;
		s.source = ShotEvent::Heli;
		s.turret = pad;
		s.ox = h.x;
		s.oy = h.y;
		s.oz = h.alt - 0.8f;
		s.yaw = yaw_of(ex - h.x, ey - h.y);
		s.length = std::sqrt(dist2(ex, ey, h.x, h.y));
		s.tracer = h.rounds % 3 == 0;
		s.hit = hit;
		shots.push_back(s);
	}
}

void Game::update_helis(float dt) {
	for (size_t r = 0; r < heli_rockets_.size();) {
		HeliRocket &k = heli_rockets_[r];
		k.t -= dt;
		if (k.t > 0.0f) {
			++r;
			continue;
		}
		const HeliRocket done = k;
		heli_rockets_.erase(heli_rockets_.begin() + static_cast<std::ptrdiff_t>(r));
		const int kills = walker_blast(done.x, done.y, AHELI_ROCKET_KILL_R, AHELI_ROCKET_HURT_R, AHELI_ROCKET_DMG, true);
		if (done.pad >= 0 && static_cast<size_t>(done.pad) < structures.size() && structures[static_cast<size_t>(done.pad)].kind == Kind::Helipad) {
			heli_of(done.pad).kills += kills;
		}
		GameEvent e;
		e.type = GameEvent::HeliRocket;
		e.f = done.x;
		e.g = done.y;
		e.a = kills;
		events.push_back(e);
	}
	for (const int pi : heli_pads()) {
		const size_t i = static_cast<size_t>(pi);
		Structure &s = structures[i];
		if (s.kind != Kind::Helipad || !heli_of(s).present()) {
			continue; // removed since the list was built (a stale list only ever misses a new pad)
		}
		AttackHeli &h = heli_of(s);
		const Vec2 pad = s.center();
		if (h.mode == HeliMode::Parked || h.mode == HeliMode::Rearming) {
			h.x = pad.x;
			h.y = pad.y;
			h.alt = 0.0f;
			if (h.mode == HeliMode::Rearming) {
				h.rearm -= dt;
				if (h.rearm <= 0.0f) {
					// Rounds and rockets used come out of the ammo stock (as far as it goes).
					const int need = (AHELI_ROUNDS - h.rounds) + (AHELI_ROCKETS - h.rockets) * AHELI_ROCKET_AMMO;
					const int take = std::min(need, std::max(0, ammo));
					ammo -= take;
					const int rocket_need = (AHELI_ROCKETS - h.rockets) * AHELI_ROCKET_AMMO;
					const int rockets_got = std::min(rocket_need, take) / AHELI_ROCKET_AMMO;
					h.rockets += rockets_got;
					h.rounds = std::min(AHELI_ROUNDS, h.rounds + (take - rockets_got * AHELI_ROCKET_AMMO));
					h.mode = HeliMode::Parked;
				}
			}
			continue;
		}
		fuel = std::max(0.0f, fuel - AHELI_FUEL_PER_S * dt);
		// Where to: the pad (inbound / returning), the order centre, or round the orbit.
		const bool home = h.mode == HeliMode::Inbound || h.mode == HeliMode::Returning;
		float gx = home ? pad.x : h.tx, gy = home ? pad.y : h.ty;
		const float orbit_r = h.order == HeliOrder::Guard ? AHELI_GUARD_R : AHELI_ORBIT_R;
		if (h.mode == HeliMode::OnStation) {
			h.orbit = wrap_angle(h.orbit + AHELI_ORBIT_MS / orbit_r * dt);
			gx = h.tx + std::cos(h.orbit) * orbit_r;
			gy = h.ty + std::sin(h.orbit) * orbit_r;
		}
		const float want_alt = home && dist2(h.x, h.y, gx, gy) < 1.0f ? 0.0f : AHELI_ALT;
		h.alt = h.alt < want_alt ? std::min(want_alt, h.alt + AHELI_CLIMB * dt) : std::max(want_alt, h.alt - AHELI_CLIMB * dt);
		const float dd = std::sqrt(dist2(h.x, h.y, gx, gy));
		const float speed = h.mode == HeliMode::OnStation ? AHELI_SPEED * 0.6f : AHELI_SPEED;
		if (dd > 1e-3f && (h.alt > 5.0f || !home)) {
			const float st = std::min(dd, speed * dt);
			h.x += (gx - h.x) / dd * st;
			h.y += (gy - h.y) / dd * st;
			if (dd > 0.5f) {
				h.yaw = yaw_of(gx - h.x, gy - h.y);
			}
		}
		switch (h.mode) {
			case HeliMode::Outbound:
				if (std::sqrt(dist2(h.x, h.y, h.tx, h.ty)) <= orbit_r + 1.0f) {
					h.mode = HeliMode::OnStation;
					h.orbit = std::atan2(h.y - h.ty, h.x - h.tx);
				}
				break;
			case HeliMode::OnStation:
				if (h.order == HeliOrder::Attack) {
					h.station -= dt;
				}
				if (h.station <= 0.0f || (h.rounds <= 0 && h.rockets <= 0)) {
					h.mode = HeliMode::Returning;
				}
				break;
			case HeliMode::Inbound:
			case HeliMode::Returning:
				if (dd < 1.0f && h.alt <= 0.0f) {
					const bool sortie = h.mode == HeliMode::Returning;
					h.x = pad.x;
					h.y = pad.y;
					h.target = -1;
					if (sortie) {
						GameEvent e;
						e.type = GameEvent::HeliOrderDone;
						e.cell = s.cell();
						e.key = heli_order_name(h.order);
						e.a = h.kills;
						events.push_back(e);
						h.kills = 0;
						h.order = HeliOrder::None;
						const bool used = h.rounds < AHELI_ROUNDS || h.rockets < AHELI_ROCKETS;
						h.mode = used ? HeliMode::Rearming : HeliMode::Parked;
						h.rearm = used ? AHELI_REARM_S : 0.0f;
					} else {
						h.mode = HeliMode::Parked;
						GameEvent e;
						e.type = GameEvent::HeliArrived;
						e.cell = s.cell();
						events.push_back(e);
					}
				}
				break;
			default:
				break;
		}
		if (h.mode == HeliMode::Outbound || h.mode == HeliMode::OnStation || (h.mode == HeliMode::Returning && h.alt > 10.0f)) {
			heli_fire(static_cast<int>(i), h, dt);
		}
	}
}

} // namespace dp
