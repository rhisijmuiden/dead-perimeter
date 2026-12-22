// Air wing: the airstrip and its Spectre gunship (part 1: orbit + automatic fire; part 2: the gunner
// seat, manned fire). Contracts: docs/ARCHITECTURE.md "Air wing: airstrip and Spectre gunship (part 1:
// orbit + automatic fire)" and "Air wing: Spectre gunner seat (part 2: ...)". One
// airstrip holds one gunship, requisitioned from High Command for CP; it flies in from the map edge,
// lands and parks on the apron. Orders: orbit an area (circle it left-handed, the three guns on the left
// side fire on their own), return. Shells only hurt the dead; back on the strip the ground crew rearms
// it from the ammo stock.
#include "game.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace dp {

namespace {

float dist2(float ax, float ay, float bx, float by) {
	const float dx = ax - bx, dy = ay - by;
	return dx * dx + dy * dy;
}

// id, ammo, per shot, reload, flight, scatter, kill r, hurt r, dmg, group, group r
const GunshipGunInfo GUNS[GUNSHIP_GUNS] = {
	{ "g25", GUNSHIP_AMMO[0], 30, 1.2f, 1.5f, 2.0f, 2.5f, 5.0f, 70.0f, 0, 0.0f },
	{ "g40", GUNSHIP_AMMO[1], 1, 1.0f, 1.8f, 2.0f, 3.0f, 6.0f, 80.0f, 4, 8.0f },
	{ "h105", GUNSHIP_AMMO[2], 1, 6.0f, 2.5f, 3.0f, 7.0f, 15.0f, 120.0f, 12, 15.0f },
};
// Ammo stock per round used on a rearm: g25 used / 10, g40 x 2, h105 x 6.
int rearm_cost(const int used[GUNSHIP_GUNS]) { return (used[0] + 9) / 10 + used[1] * 2 + used[2] * 6; }

constexpr float NO_TARGET_RETRY_S = 0.25f; // a gun without a target looks again after this
constexpr int GROUP_CHECKS_MAX = 200; // candidates tested for the group rules per pick
constexpr float TURN_RATE = 0.9f; // rad/s: the drawn heading follows the flight path
constexpr float ACCEL = 10.0f; // m/s^2 in the air

// Rotate `from` towards `to` by at most `step` radians.
float turn_to(float from, float to, float step) {
	const float d = wrap_angle(to - from);
	return wrap_angle(from + std::clamp(d, -step, step));
}

} // namespace

const GunshipGunInfo &gunship_gun(int w) { return GUNS[w >= 0 && w < GUNSHIP_GUNS ? w : 0]; }

int gunship_gun_from_id(const std::string &id) {
	for (int w = 0; w < GUNSHIP_GUNS; ++w) {
		if (id == GUNS[w].id) {
			return w;
		}
	}
	return -1;
}

// ---------------------------------------------------------------- air wing side table
// Helipads and airstrips are a handful; walls are thousands. The aircraft state lives here, one entry
// per helipad / airstrip (Structure::air), not on every Structure.

const AttackHeli &Game::heli_of(const Structure &s) const {
	return s.air >= 0 && s.kind == Kind::Helipad ? air_[static_cast<size_t>(s.air)].heli : air_none_.heli;
}

AttackHeli &Game::heli_of(Structure &s) {
	if (s.air >= 0 && s.kind == Kind::Helipad) {
		return air_[static_cast<size_t>(s.air)].heli;
	}
	air_none_ = AirSlot();
	return air_none_.heli;
}

const Gunship &Game::gunship_of(const Structure &s) const {
	return s.air >= 0 && s.kind == Kind::Airstrip ? air_[static_cast<size_t>(s.air)].gunship : air_none_.gunship;
}

Gunship &Game::gunship_of(Structure &s) {
	if (s.air >= 0 && s.kind == Kind::Airstrip) {
		return air_[static_cast<size_t>(s.air)].gunship;
	}
	air_none_ = AirSlot();
	return air_none_.gunship;
}

int Game::air_alloc(int owner) {
	size_t i = 0;
	while (i < air_.size() && air_[i].owner >= 0) {
		++i;
	}
	if (i == air_.size()) {
		air_.emplace_back();
	}
	air_[i] = AirSlot();
	air_[i].owner = owner;
	return static_cast<int>(i);
}

void Game::air_free(int idx) {
	Structure &s = structures[static_cast<size_t>(idx)];
	if (s.air >= 0 && static_cast<size_t>(s.air) < air_.size()) {
		air_[static_cast<size_t>(s.air)] = AirSlot();
	}
	s.air = -1;
	if (s.kind == Kind::Airstrip) {
		// Shells still in the air land as before, but credit no sortie: a strip built later in the
		// same structure slot must not count them.
		for (GunshipShell &sh : gunship_shells_) {
			if (sh.strip == idx) {
				sh.strip = -1;
			}
		}
	}
}

void Game::reset_gunship() {
	gunship_shells_.clear();
	gunship_noise_ = 0.0f;
	strip_idx_.clear();
	strip_idx_ver_ = ~0u;
	gunship_rng_ = Rng(seed * 0x9E3779B97F4A7C15ull + 1105u);
}

// Structure indices of every airstrip, rebuilt when structures were added or removed (same pattern as
// heli_pads()). Callers still check the kind.
const std::vector<int> &Game::airstrips() const {
	if (strip_idx_ver_ != structures_version || (!strip_idx_.empty() && static_cast<size_t>(strip_idx_.back()) >= structures.size())) {
		strip_idx_ver_ = structures_version;
		strip_idx_.clear();
		for (size_t i = 0; i < structures.size(); ++i) {
			if (structures[i].kind == Kind::Airstrip) {
				strip_idx_.push_back(static_cast<int>(i));
			}
		}
	}
	return strip_idx_;
}

int Game::airstrips_built() const {
	int n = 0;
	for (const int i : airstrips()) {
		n += structures[static_cast<size_t>(i)].kind == Kind::Airstrip ? 1 : 0;
	}
	return n;
}

int Game::gunship_strip() const {
	for (const int i : airstrips()) {
		const Structure &s = structures[static_cast<size_t>(i)];
		if (s.kind == Kind::Airstrip && gunship_of(s).present()) {
			return i;
		}
	}
	return -1;
}

int Game::airstrip_index(CellPos cell) const {
	if (!in_bounds(cell)) {
		return -1;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(cell))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::Airstrip) {
		return -1;
	}
	return static_cast<int>(si);
}

namespace {

// Strip geometry: unit vector from the centre to the apron end (north at rotation 0) and the length.
void strip_axis(const Structure &s, Vec2 &to_apron, float &len) {
	const int q = (s.rotation / 2) % 4;
	to_apron = yaw_dir(rotation_to_yaw(q * 2));
	len = static_cast<float>(q % 2 == 0 ? s.h : s.w) * CELL;
}

} // namespace

Vec2 Game::airstrip_apron(const Structure &s, float *yaw) const {
	Vec2 a;
	float len = 0.0f;
	strip_axis(s, a, len);
	const Vec2 c = s.center();
	if (yaw) {
		*yaw = yaw_of(-a.x, -a.y); // nose down the strip
	}
	const float k = len * 0.5f - GUNSHIP_APRON_M;
	return Vec2{ c.x + a.x * k, c.y + a.y * k };
}

float Game::gunship_noise() const {
	float n = NOISE_GUNSHIP * gunship_noise_;
	for (const int i : airstrips()) {
		const Structure &s = structures[static_cast<size_t>(i)];
		if (s.kind == Kind::Airstrip && gunship_of(s).flying()) {
			n += NOISE_GUNSHIP;
		}
	}
	return n;
}

HeliCheck Game::can_request_gunship(CellPos cell) const {
	HeliCheck c;
	c.cost = GUNSHIP_CP;
	const int si = airstrip_index(cell);
	if (si >= 0) {
		const Structure &s = structures[static_cast<size_t>(si)];
		const Vec2 p = airstrip_apron(s);
		const Vec2 e = air_entry(p.x, p.y);
		Vec2 a;
		float len = 0.0f;
		strip_axis(s, a, len);
		// Cruise to the final gate (roughly), then final, roll and turn round.
		c.eta = (std::hypot(p.x - e.x, p.y - e.y) + GUNSHIP_FINAL_M) / GUNSHIP_SPEED + GUNSHIP_FINAL_M / GUNSHIP_FINAL_MS +
				2.0f * len / GUNSHIP_FINAL_MS + GUNSHIP_TURN_S;
	}
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!research_done(Research::Gunship)) {
		c.reason = "ERR_NOT_RESEARCHED";
		c.requires_node = research_info(static_cast<int>(Research::Gunship)).id;
	} else if (si < 0) {
		c.reason = "ERR_NOT_AIRSTRIP";
	} else if (gunship_of(si).present()) {
		c.reason = "ERR_PAD_TAKEN";
	} else if (cp < static_cast<float>(GUNSHIP_CP)) {
		c.reason = "ERR_NO_CP";
	} else {
		c.ok = true;
	}
	return c;
}

HeliCheck Game::request_gunship(CellPos cell) {
	HeliCheck c = can_request_gunship(cell);
	if (!c.ok) {
		return c;
	}
	cp -= static_cast<float>(GUNSHIP_CP);
	Structure &s = structures[static_cast<size_t>(airstrip_index(cell))];
	const Vec2 p = airstrip_apron(s);
	Gunship g;
	g.mode = HeliMode::Inbound;
	g.from = air_entry(p.x, p.y);
	g.x = g.from.x;
	g.y = g.from.y;
	g.alt = GUNSHIP_ALT;
	g.speed = GUNSHIP_SPEED;
	g.yaw = yaw_of(p.x - g.x, p.y - g.y);
	g.leg = 0;
	gunship_of(s) = g;
	return c;
}

HeliCheck Game::can_gunship_order(CellPos cell, const std::string &order, float x, float y) const {
	HeliCheck c;
	const int si = airstrip_index(cell);
	const bool orbit = order == "orbit", ret = order == "return";
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const Gunship *g = si >= 0 ? &gunship_of(si) : nullptr;
	const bool airborne = g && g->flying() && g->alt > 0.0f;
	if (g && g->present() && orbit) {
		const float d = std::hypot(x - g->x, y - g->y);
		c.eta = std::isfinite(d) ? std::max(0.0f, d - GUNSHIP_ORBIT_R) / GUNSHIP_SPEED + (airborne ? 0.0f : GUNSHIP_ALT / GUNSHIP_CLIMB * 0.5f) : -1.0f;
	}
	// On the ground and still rolling (landing roll, turn round) counts as busy, like inbound / rearming.
	const bool rolling = g && g->mode == HeliMode::Returning && g->leg >= 2;
	if (game_over) {
		c.reason = "ERR_GAME_OVER";
	} else if (!orbit && !ret) {
		c.reason = "ERR_UNKNOWN_ORDER";
	} else if (si < 0) {
		c.reason = "ERR_NOT_AIRSTRIP";
	} else if (!g->present()) {
		c.reason = "ERR_NO_GUNSHIP";
	} else if (g->mode == HeliMode::Inbound || g->mode == HeliMode::Rearming || rolling) {
		c.reason = "ERR_HELI_BUSY";
	} else if (orbit && !(std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh)) {
		c.reason = "ERR_OFF_MAP";
	} else if (orbit && !g->flying() && fuel < GUNSHIP_FUEL) {
		c.reason = "ERR_NO_FUEL";
	} else if (orbit && !g->flying() && !g->rearmed) {
		c.reason = "ERR_NO_CREW"; // parked, not rearmed: the rearm waits for ground crew
	} else {
		c.ok = true;
	}
	return c;
}

HeliCheck Game::gunship_order(CellPos cell, const std::string &order, float x, float y) {
	HeliCheck c = can_gunship_order(cell, order, x, y);
	if (!c.ok) {
		return c;
	}
	Gunship &g = gunship_of(airstrip_index(cell));
	if (order == "return") {
		if (g.flying() && g.mode != HeliMode::Returning) {
			g.mode = HeliMode::Returning;
			g.leg = 0;
			g.leg_t = 0.0f;
		}
		g.gunner = false;
		return c;
	}
	if (!g.flying()) {
		fuel = std::max(0.0f, fuel - GUNSHIP_FUEL); // take-off: a flat amount
		g.leg = 0; // take-off roll
		g.leg_t = 0.0f;
		g.speed = 0.0f;
		g.kills = 0;
	} else if (g.alt > 0.0f || g.mode != HeliMode::Outbound) {
		g.leg = 1; // re-tasked in the air
	}
	g.orbit_order = true;
	g.tx = x;
	g.ty = y;
	// A new sortie starts a full station time; a re-task in the air keeps what is left of it, so
	// repeated orders cannot keep the gunship up forever as a free scout.
	if (!g.flying() || g.mode == HeliMode::Returning || g.station <= 0.0f) {
		g.station = GUNSHIP_STATION_S;
	}
	g.mode = HeliMode::Outbound;
	g.gunner = false; // re-tasked: off station until it reaches the new orbit
	return c;
}

namespace {

// Calls fn(slot) for every slot hashed in the buckets horde.query(x, y, r - slack) visits (the same
// box, built the same way), one contiguous bucket_items range per hash row; fn returns false to stop.
// Callers check `alive` and the distance.
template <typename Fn>
void for_hash_box(const Horde &h, float x, float y, float r, Fn fn) {
	const float cell = h.hash_cell;
	int x0 = static_cast<int>((x - r) / cell), x1 = static_cast<int>((x + r) / cell);
	int y0 = static_cast<int>((y - r) / cell), y1 = static_cast<int>((y + r) / cell);
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 >= h.hash_w ? h.hash_w - 1 : x1;
	y1 = y1 >= h.hash_h ? h.hash_h - 1 : y1;
	if (x0 > x1) {
		return;
	}
	for (int by = y0; by <= y1; ++by) {
		const size_t b = static_cast<size_t>(by) * static_cast<size_t>(h.hash_w);
		const int k1 = h.bucket_start[b + static_cast<size_t>(x1) + 1];
		for (int k = h.bucket_start[b + static_cast<size_t>(x0)]; k < k1; ++k) {
			if (!fn(h.bucket_items[static_cast<size_t>(k)])) {
				return;
			}
		}
	}
}

} // namespace

int Game::walkers_within(float x, float y, float r, int skip, int enough) const {
	const float r2 = r * r;
	int n = 0;
	auto look = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (j != skip && horde.alive[k] && dist2(horde.x[k], horde.y[k], x, y) <= r2) {
			++n;
		}
		return n < enough;
	};
	if (horde_query_cheaper(r)) {
		for_hash_box(horde, x, y, r + horde.hash_slack(), look);
	} else {
		for (size_t k = 0; k < horde.capacity() && look(static_cast<int>(k)); ++k) {
		}
	}
	return n;
}

// g25: the walker nearest the orbit centre. g40 / h105: the walker nearest the centre that has at least
// `group` others within `group_r` (exact distances), trying the GROUP_CHECKS_MAX nearest. Only walkers
// within GUNSHIP_ZONE_R count; equal distances go to the lowest slot.
//
// Cost with a big horde in the zone (thousands): candidates are taken in distance bands (a quarter, a
// half, then all of the zone), each band gathered one hash row at a time (no per-bucket walk, no scan
// of every slot) and heap-ordered instead of sorted; a dense horde passes on the first candidate of the
// first band. Each group count stops as soon as it reaches `group`. The order of the candidates tried
// is exactly the (distance, slot) order of one full sort.
int Game::gunship_target(int weapon, float cx, float cy) const {
	if (!std::isfinite(cx) || !std::isfinite(cy) || weapon < 0 || weapon >= GUNSHIP_GUNS) {
		return -1;
	}
	const GunshipGunInfo &gi = GUNS[weapon];
	if (gi.group <= 0) {
		return nearest_walker(cx, cy, GUNSHIP_ZONE_R, true);
	}
	const float r2 = GUNSHIP_ZONE_R * GUNSHIP_ZONE_R;
	const bool hashed = horde.hash_valid() && horde.hash_cell > 0.0f;
	// Inner bands: the band's box plus a hash cell of margin (walkers sit within slack of where they were
	// hashed; vehicles nudge a few centimetres more, see nearest_walker). The whole zone: the horde.query
	// box when that query is the cheaper one, else (it stood for a scan of every slot) with the margin.
	const bool narrow = hashed && horde_query_cheaper(GUNSHIP_ZONE_R);
	const float bands[3] = { GUNSHIP_ZONE_R * 0.25f, GUNSHIP_ZONE_R * 0.5f, GUNSHIP_ZONE_R };
	std::vector<std::pair<float, int>> &cand = gunship_cand_;
	const auto later = std::greater<std::pair<float, int>>();
	int checks = 0;
	float lo2 = -1.0f; // the bands before took every candidate with q <= lo2
	for (int band = hashed ? 0 : 2; band < 3; ++band) {
		const float hi2 = band == 2 ? r2 : bands[band] * bands[band];
		cand.clear();
		auto look = [&](int j) {
			const size_t k = static_cast<size_t>(j);
			if (horde.alive[k]) {
				const float q = dist2(horde.x[k], horde.y[k], cx, cy);
				if (q > lo2 && q <= hi2) {
					cand.emplace_back(q, j);
				}
			}
			return true;
		};
		if (!hashed) {
			for (size_t k = 0; k < horde.capacity(); ++k) {
				look(static_cast<int>(k));
			}
		} else {
			const float box = bands[band] + horde.hash_slack() + (band == 2 && narrow ? 0.0f : horde.hash_cell);
			for_hash_box(horde, cx, cy, box, look);
		}
		std::make_heap(cand.begin(), cand.end(), later);
		while (!cand.empty()) {
			if (checks++ >= GROUP_CHECKS_MAX) {
				return -1;
			}
			std::pop_heap(cand.begin(), cand.end(), later);
			const int j = cand.back().second;
			cand.pop_back();
			const size_t k = static_cast<size_t>(j);
			if (walkers_within(horde.x[k], horde.y[k], gi.group_r, j, gi.group) >= gi.group) {
				return j;
			}
		}
		lo2 = hi2;
	}
	return -1;
}

// One shot (g25: a burst) of gun `w` at (x, y): ammo, reload, a shell landing after its flight time
// with scatter, and the muzzle event.
void Game::gunship_shoot(int strip, Gunship &g, int w, float x, float y) {
	const GunshipGunInfo &gi = GUNS[w];
	g.ammo[w] -= std::min(gi.per_shot, g.ammo[w]);
	g.cd[w] = gi.reload;
	const float a = gunship_rng_.range(0.0f, 2.0f * PI), r = gi.scatter * std::sqrt(gunship_rng_.range(0.0f, 1.0f));
	GunshipShell sh;
	sh.strip = strip;
	sh.weapon = w;
	sh.ox = g.x;
	sh.oy = g.y;
	sh.oz = g.alt;
	sh.x = x + std::cos(a) * r;
	sh.y = y + std::sin(a) * r;
	sh.t = sh.flight = gi.flight;
	gunship_shells_.push_back(sh);
	GameEvent e;
	e.type = GameEvent::GunshipFired;
	e.key = gi.id;
	e.f = g.x;
	e.g = g.y;
	e.a = strip;
	events.push_back(e);
}

// The three guns, each on its own reload, picking their own targets. A manned gunship only counts
// the reloads down: the player fires (gunship_fire).
void Game::gunship_auto_fire(int strip, Gunship &g, float dt) {
	for (int w = 0; w < GUNSHIP_GUNS; ++w) {
		g.cd[w] = std::max(0.0f, g.cd[w] - dt);
		if (g.gunner || g.ammo[w] <= 0 || g.cd[w] > 0.0f) {
			continue;
		}
		const int t = gunship_target(w, g.tx, g.ty);
		if (t < 0) {
			g.cd[w] = NO_TARGET_RETRY_S;
			continue;
		}
		gunship_shoot(strip, g, w, horde.x[static_cast<size_t>(t)], horde.y[static_cast<size_t>(t)]);
	}
}

bool Game::gunship_gunner(CellPos cell, bool on) {
	const int si = airstrip_index(cell);
	if (si < 0 || !gunship_of(si).present()) {
		return false;
	}
	Gunship &g = gunship_of(si);
	if (!on) {
		g.gunner = false;
		return true;
	}
	if (game_over || g.mode != HeliMode::OnStation) {
		return false;
	}
	if (!g.gunner) {
		// Automatic fire leaves a short no-target retry on idle guns; the gunner should not see that
		// as a reload. A real reload (a shot just fired) is kept.
		for (int w = 0; w < GUNSHIP_GUNS; ++w) {
			if (g.cd[w] <= NO_TARGET_RETRY_S) {
				g.cd[w] = 0.0f;
			}
		}
	}
	g.gunner = true;
	return true;
}

HeliCheck Game::gunship_fire(CellPos cell, const std::string &weapon, float x, float y) {
	HeliCheck c;
	const int si = airstrip_index(cell);
	const int w = gunship_gun_from_id(weapon);
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	if (w >= 0) {
		c.eta = GUNS[w].flight;
	}
	Gunship *g = si >= 0 ? &gunship_of(si) : nullptr;
	// TODO(DevPiet): the contract lists no ERR_GAME_OVER here; a game-over game no longer steps, and
	// the DPWorld wrapper answers ERR_GAME_OVER before the game starts.
	if (si < 0) {
		c.reason = "ERR_NOT_AIRSTRIP";
	} else if (!g->present()) {
		c.reason = "ERR_NO_GUNSHIP";
	} else if (!g->gunner || g->mode != HeliMode::OnStation) {
		c.reason = "ERR_NOT_MANNED";
	} else if (w < 0) {
		c.reason = "ERR_UNKNOWN_WEAPON";
	} else if (!(std::isfinite(x) && std::isfinite(y) && x >= 0.0f && y >= 0.0f && x <= mw && y <= mh)) {
		c.reason = "ERR_OFF_MAP";
	} else if (g->cd[w] > 0.0f) {
		c.reason = "ERR_RELOADING";
	} else if (g->ammo[w] <= 0) {
		c.reason = "ERR_NO_AMMO";
	} else if (dist2(x, y, g->tx, g->ty) > GUNSHIP_AIM_R * GUNSHIP_AIM_R) {
		c.reason = "ERR_OUT_OF_RANGE";
	} else {
		c.ok = true;
	}
	if (c.ok) {
		gunship_shoot(si, *g, w, x, y);
	}
	return c;
}

// Flight: inbound / returning fly to the final gate, a straight-in final, touchdown at the far end, roll
// back to the apron and turn round. Outbound: take-off roll down the strip, then climb out to the orbit.
// On station: round the orbit counter-clockwise (seen from above), banked left.
void Game::gunship_fly(const Structure &s, Gunship &g, float dt) {
	Vec2 a;
	float len = 0.0f;
	strip_axis(s, a, len);
	float park_yaw = 0.0f;
	const Vec2 apron = airstrip_apron(s, &park_yaw);
	const Vec2 c = s.center();
	const float far_k = len * 0.5f - 6.0f;
	const Vec2 touch{ c.x - a.x * far_k, c.y - a.y * far_k }; // far end
	const Vec2 gate{ touch.x - a.x * GUNSHIP_FINAL_M, touch.y - a.y * GUNSHIP_FINAL_M };
	const float roll_len = std::max(1.0f, std::sqrt(dist2(touch.x, touch.y, apron.x, apron.y)));
	const float roll_acc = GUNSHIP_FINAL_MS * GUNSHIP_FINAL_MS / (2.0f * roll_len);
	g.leg_t += dt;
	float want_bank = 0.0f;
	auto move_to = [&](float gx, float gy, float want_speed, bool air) -> float {
		if (air) {
			g.speed = g.speed < want_speed ? std::min(want_speed, g.speed + ACCEL * dt) : std::max(want_speed, g.speed - ACCEL * dt);
		}
		const float dd = std::sqrt(dist2(g.x, g.y, gx, gy));
		if (dd > 1e-3f) {
			const float st = std::min(dd, g.speed * dt);
			g.x += (gx - g.x) / dd * st;
			g.y += (gy - g.y) / dd * st;
			if (dd > 1.0f) {
				g.yaw = turn_to(g.yaw, yaw_of(gx - g.x, gy - g.y), TURN_RATE * dt * (air ? 1.0f : 10.0f));
			}
			return dd - st;
		}
		return 0.0f;
	};
	auto climb_to = [&](float want) {
		g.alt = g.alt < want ? std::min(want, g.alt + GUNSHIP_CLIMB * dt) : std::max(want, g.alt - GUNSHIP_CLIMB * dt);
	};
	switch (g.mode) {
		case HeliMode::Inbound:
		case HeliMode::Returning:
			if (g.leg == 0) {
				climb_to(GUNSHIP_FINAL_ALT);
				if (move_to(gate.x, gate.y, GUNSHIP_SPEED, true) < 1.0f) {
					g.leg = 1;
					g.leg_t = 0.0f;
				}
			} else if (g.leg == 1) {
				const float left = move_to(touch.x, touch.y, GUNSHIP_FINAL_MS, true);
				const float glide = GUNSHIP_FINAL_ALT * std::clamp(left / GUNSHIP_FINAL_M, 0.0f, 1.0f);
				g.alt = g.alt > glide ? std::max(glide, g.alt - 25.0f * dt) : glide;
				if (left < 0.5f) {
					g.alt = 0.0f;
					g.leg = 2;
					g.leg_t = 0.0f;
					g.speed = GUNSHIP_FINAL_MS;
				}
			} else if (g.leg == 2) {
				g.alt = 0.0f;
				const float rem = std::sqrt(dist2(g.x, g.y, apron.x, apron.y));
				g.speed = std::max(3.0f, std::sqrt(2.0f * roll_acc * rem)); // even braking to the apron
				if (move_to(apron.x, apron.y, g.speed, false) < 0.05f) {
					g.x = apron.x;
					g.y = apron.y;
					g.speed = 0.0f;
					g.leg = 3;
					g.leg_t = 0.0f;
				}
			} else {
				g.yaw = turn_to(g.yaw, park_yaw, PI / GUNSHIP_TURN_S * dt * 1.05f);
				if (g.leg_t >= GUNSHIP_TURN_S) {
					g.yaw = park_yaw;
					g.leg = 4; // done: update_gunship parks it
				}
			}
			break;
		case HeliMode::Outbound: {
			if (g.leg == 0) {
				// Take-off roll down the strip from the apron, nose first.
				g.yaw = park_yaw;
				g.speed = std::min(GUNSHIP_FINAL_MS, g.speed + roll_acc * dt);
				const Vec2 d = yaw_dir(park_yaw);
				g.x += d.x * g.speed * dt;
				g.y += d.y * g.speed * dt;
				if (g.speed >= GUNSHIP_FINAL_MS || g.leg_t > 2.0f * roll_len / GUNSHIP_FINAL_MS + 1.0f) {
					g.leg = 1;
					g.leg_t = 0.0f;
					g.alt = 0.5f;
				}
				break;
			}
			climb_to(GUNSHIP_ALT);
			// Head for the nearest point of the orbit; on it, start circling.
			const float dc = std::sqrt(dist2(g.x, g.y, g.tx, g.ty));
			const float ux = dc > 1e-3f ? (g.x - g.tx) / dc : 1.0f, uy = dc > 1e-3f ? (g.y - g.ty) / dc : 0.0f;
			const float ex = g.tx + ux * GUNSHIP_ORBIT_R, ey = g.ty + uy * GUNSHIP_ORBIT_R;
			if (move_to(ex, ey, GUNSHIP_SPEED, true) < 2.0f) {
				g.x = ex;
				g.y = ey;
				g.mode = HeliMode::OnStation;
				g.orbit = std::atan2(g.y - g.ty, g.x - g.tx);
			}
			break;
		}
		case HeliMode::OnStation: {
			climb_to(GUNSHIP_ALT);
			g.speed = GUNSHIP_ORBIT_MS;
			g.orbit = wrap_angle(g.orbit - GUNSHIP_ORBIT_MS / GUNSHIP_ORBIT_R * dt);
			g.x = g.tx + std::cos(g.orbit) * GUNSHIP_ORBIT_R;
			g.y = g.ty + std::sin(g.orbit) * GUNSHIP_ORBIT_R;
			g.yaw = turn_to(g.yaw, yaw_of(std::sin(g.orbit), -std::cos(g.orbit)), TURN_RATE * dt);
			want_bank = GUNSHIP_BANK;
			break;
		}
		default:
			break;
	}
	g.bank += std::clamp(want_bank - g.bank, -0.4f * dt, 0.4f * dt);
}

void Game::update_gunship(float dt) {
	gunship_noise_ = std::max(0.0f, gunship_noise_ - dt / GUNSHIP_NOISE_S);
	for (size_t r = 0; r < gunship_shells_.size();) {
		GunshipShell &k = gunship_shells_[r];
		k.t -= dt;
		if (k.t > 0.0f) {
			++r;
			continue;
		}
		const GunshipShell done = k;
		gunship_shells_.erase(gunship_shells_.begin() + static_cast<std::ptrdiff_t>(r));
		const GunshipGunInfo &gi = gunship_gun(done.weapon);
		const int kills = walker_blast(done.x, done.y, gi.kill_r, gi.hurt_r, gi.dmg, true);
		if (done.strip >= 0 && static_cast<size_t>(done.strip) < structures.size() && structures[static_cast<size_t>(done.strip)].kind == Kind::Airstrip) {
			gunship_of(done.strip).kills += kills;
		}
		if (done.weapon == 2) {
			gunship_noise_ = std::min(1.0f, gunship_noise_ + GUNSHIP_NOISE_H105);
		}
		GameEvent e;
		e.type = GameEvent::GunshipImpact;
		e.key = gi.id;
		e.f = done.x;
		e.g = done.y;
		e.a = kills;
		events.push_back(e);
	}
	for (const int si : airstrips()) {
		const size_t i = static_cast<size_t>(si);
		Structure &s = structures[i];
		if (s.kind != Kind::Airstrip || !gunship_of(s).present()) {
			continue; // removed since the list was built
		}
		Gunship &g = gunship_of(s);
		if (g.mode == HeliMode::Parked || g.mode == HeliMode::Rearming) {
			float park_yaw = 0.0f;
			const Vec2 p = airstrip_apron(s, &park_yaw);
			g.x = p.x;
			g.y = p.y;
			g.alt = 0.0f;
			g.yaw = park_yaw;
			g.bank = 0.0f;
			g.speed = 0.0f;
			const bool crew = s.jobs_filled >= 1;
			if (g.mode == HeliMode::Parked && !g.rearmed && crew) {
				g.mode = HeliMode::Rearming;
				if (g.rearm <= 0.0f) {
					g.rearm = GUNSHIP_REARM_S;
				}
			} else if (g.mode == HeliMode::Rearming && !crew) {
				g.mode = HeliMode::Parked; // the crew left: the rearm waits (time kept)
			} else if (g.mode == HeliMode::Rearming) {
				g.rearm -= dt;
				if (g.rearm <= 0.0f) {
					// Rounds used come out of the ammo stock (as far as it goes, every gun the same share).
					int used[GUNSHIP_GUNS];
					for (int w = 0; w < GUNSHIP_GUNS; ++w) {
						used[w] = GUNSHIP_AMMO[w] - g.ammo[w];
					}
					const int need = rearm_cost(used);
					const int take = std::min(need, std::max(0, ammo));
					ammo -= take;
					for (int w = 0; w < GUNSHIP_GUNS; ++w) {
						const int got = take >= need ? used[w] : static_cast<int>(static_cast<int64_t>(used[w]) * take / std::max(1, need));
						g.ammo[w] = std::min(GUNSHIP_AMMO[w], g.ammo[w] + got);
					}
					g.rearm = 0.0f;
					g.rearmed = true;
					g.mode = HeliMode::Parked;
				}
			}
			continue;
		}
		gunship_fly(s, g, dt);
		if (g.mode == HeliMode::OnStation) {
			g.station -= dt;
			bool empty = true;
			for (int w = 0; w < GUNSHIP_GUNS; ++w) {
				empty = empty && g.ammo[w] <= 0;
			}
			if (g.station <= 0.0f || empty) {
				g.mode = HeliMode::Returning;
				g.leg = 0;
				g.leg_t = 0.0f;
			} else {
				gunship_auto_fire(static_cast<int>(i), g, dt);
			}
		}
		if (g.mode != HeliMode::OnStation) {
			g.gunner = false; // station over, re-tasked, flying home or landed: the seat is dropped
		}
		if ((g.mode == HeliMode::Inbound || g.mode == HeliMode::Returning) && g.leg >= 4) {
			const bool sortie = g.mode == HeliMode::Returning;
			g.leg = 0;
			g.leg_t = 0.0f;
			GameEvent e;
			e.cell = s.cell();
			if (sortie) {
				e.type = GameEvent::GunshipDone;
				e.a = g.kills;
				g.kills = 0;
				g.orbit_order = false;
				bool used = false;
				for (int w = 0; w < GUNSHIP_GUNS; ++w) {
					used = used || g.ammo[w] < GUNSHIP_AMMO[w];
				}
				g.rearmed = !used;
				g.rearm = used ? GUNSHIP_REARM_S : 0.0f;
				g.mode = used && s.jobs_filled >= 1 ? HeliMode::Rearming : HeliMode::Parked;
			} else {
				e.type = GameEvent::GunshipArrived;
				g.mode = HeliMode::Parked;
			}
			events.push_back(e);
		}
	}
}

} // namespace dp
