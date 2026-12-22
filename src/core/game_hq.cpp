// Step 3c HQ and logistics: HQ bunker upgrade of the command post, daily supply helicopter from High
// Command, bodies and blood decals. Contract: docs/ARCHITECTURE.md "Step 3c contract: HQ and logistics".
// (Barracks, the self_sufficiency lock and the whole-wall upgrade live with their 3a/3b code.)
#include <cstdlib>
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {

uint32_t mix32(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

float hash01(uint32_t h) { return static_cast<float>(mix32(h) & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu); }

float smooth(float t) {
	t = clampf(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

} // namespace

// ---------------------------------------------------------------- setup

void Game::reset_hq() {
	cp_idx_ = -1;
	hq_anchor_ = CellPos{ -1, -1 };
	hq_post_cell_ = CellPos{ -1, -1 };
	hq_hours_ = 0.0f;
	supply_ = SupplyFlight();
	supply_day_ = 0;
	supply_signal_day_ = 0;
	supply_delivered_day_ = 0;
	supply_signalled_ = false;
	landing_version_ = ~0u;
	bodies_.clear();
	decals_.clear();
	bodies_.reserve(static_cast<size_t>(BODY_MAX)); // no reallocation in the middle of a mass kill
	decals_.reserve(static_cast<size_t>(DECAL_MAX));
	body_head_ = decal_head_ = 0;
	bodies_active_ = decals_active_ = 0;
	body_seq_ = 0;
}

Vec2 Game::cp_center() const {
	if (cp_idx_ >= 0 && structures[static_cast<size_t>(cp_idx_)].alive()) {
		return structures[static_cast<size_t>(cp_idx_)].center();
	}
	return Vec2{ (static_cast<float>(cp_cell_.x) + 1.0f) * CELL, (static_cast<float>(cp_cell_.y) + 1.0f) * CELL };
}

// The helicopter comes straight in from the map edge closest to the road cell nearest the post (no
// road: the edge closest to the post). Roads never change, so this runs once per game.
void Game::find_supply_entry() {
	const Vec2 cp = cp_center();
	const int pcx = static_cast<int>(cp.x / CELL), pcy = static_cast<int>(cp.y / CELL);
	int best = -1;
	int64_t best_d = 0;
	for (int y = 0; y < terrain.h; ++y) {
		for (int x = 0; x < terrain.w; ++x) {
			if (terrain.at(x, y) != Terrain::Road) {
				continue;
			}
			const int64_t d = static_cast<int64_t>(x - pcx) * (x - pcx) + static_cast<int64_t>(y - pcy) * (y - pcy);
			if (best < 0 || d < best_d) {
				best = y * terrain.w + x;
				best_d = d;
			}
		}
	}
	const float rx = best >= 0 ? cell_center(best % terrain.w, best / terrain.w).x : cp.x;
	const float ry = best >= 0 ? cell_center(best % terrain.w, best / terrain.w).y : cp.y;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	const float d_w = rx, d_e = mw - rx, d_n = ry, d_s = mh - ry;
	const float m = std::min(std::min(d_w, d_e), std::min(d_n, d_s));
	if (m == d_w) {
		supply_entry_ = Vec2{ 0.0f, ry };
	} else if (m == d_e) {
		supply_entry_ = Vec2{ mw, ry };
	} else if (m == d_n) {
		supply_entry_ = Vec2{ rx, 0.0f };
	} else {
		supply_entry_ = Vec2{ rx, mh };
	}
}

// ---------------------------------------------------------------- HQ bunker

bool Game::hq_site_cell(CellPos c) const {
	if (hq_stage() != 1) {
		return false;
	}
	const bool in_site = c.x >= hq_anchor_.x && c.y >= hq_anchor_.y && c.x < hq_anchor_.x + HQ_SIZE && c.y < hq_anchor_.y + HQ_SIZE;
	const bool in_post = c.x >= hq_post_cell_.x && c.y >= hq_post_cell_.y && c.x < hq_post_cell_.x + 2 && c.y < hq_post_cell_.y + 2;
	return in_site && !in_post;
}

Game::HqPreview Game::preview_hq(CellPos anchor) const {
	HqPreview p;
	// Any int from script: compare in 64 bit, and list the footprint only near the map.
	const int64_t ax = anchor.x, ay = anchor.y;
	if (ax >= -HQ_SIZE && ay >= -HQ_SIZE && ax <= terrain.w && ay <= terrain.h) {
		for (int oy = 0; oy < HQ_SIZE; ++oy) {
			for (int ox = 0; ox < HQ_SIZE; ++ox) {
				p.cells.push_back(CellPos{ anchor.x + ox, anchor.y + oy });
			}
		}
	}
	if (game_over || cp_idx_ < 0) {
		p.reason = "ERR_GAME_OVER";
		return p;
	}
	if (hq_stage() != 0) {
		p.reason = "ERR_HQ_ALREADY";
		return p;
	}
	if (!research_done(Research::HqBunker)) {
		p.reason = "ERR_NOT_RESEARCHED";
		p.required = research_info(static_cast<int>(Research::HqBunker)).id;
		return p;
	}
	const CellPos post = cp_cell_;
	// The 4x4 must contain all four post cells: anchor in [post - 2, post] on both axes.
	if (ax < static_cast<int64_t>(post.x) - (HQ_SIZE - 2) || ax > post.x || ay < static_cast<int64_t>(post.y) - (HQ_SIZE - 2) || ay > post.y) {
		p.reason = "ERR_HQ_MUST_COVER_POST";
		return p;
	}
	for (const CellPos &c : p.cells) {
		const bool post_cell = c.x >= post.x && c.y >= post.y && c.x < post.x + 2 && c.y < post.y + 2;
		if (!post_cell && !cell_buildable(c)) {
			p.reason = "ERR_FOOTPRINT_BLOCKED";
			return p;
		}
	}
	if (materials < p.cost) {
		p.reason = "ERR_NO_MATERIALS";
		return p;
	}
	p.valid = true;
	return p;
}

bool Game::upgrade_hq(CellPos anchor) {
	const HqPreview p = preview_hq(anchor);
	if (!p.valid) {
		return false;
	}
	materials -= p.cost;
	Structure &s = structures[static_cast<size_t>(cp_idx_)];
	hq_anchor_ = anchor;
	hq_post_cell_ = cp_cell_;
	hq_hours_ = 0.0f;
	// One HP pool: the post plus the construction site (the site cells point at the post, so walkers
	// attacking the site damage it, and losing it ends the game as before).
	s.stage = 1;
	s.x = anchor.x;
	s.y = anchor.y;
	s.w = s.h = HQ_SIZE;
	s.max_hp += HQ_SITE_HP;
	s.hp += HQ_SITE_HP;
	for (const CellPos &c : p.cells) {
		struct_at[static_cast<size_t>(cell_index(c))] = cp_idx_;
		if (terrain.clear_trees(c.x, c.y)) {
			++trees_version;
		}
		rubble.erase(std::remove(rubble.begin(), rubble.end(), c), rubble.end());
	}
	flow_dirty_ = true;
	jobs_dirty_ = true;
	++structures_version;
	++walls_hp_version;
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	ensure_jobs();
	return true;
}

void Game::update_hq(float game_hours) {
	if (cp_idx_ < 0 || hq_stage() != 1 || !(game_hours > 0.0f)) {
		return;
	}
	hq_hours_ += game_hours;
	if (hq_hours_ + 1e-4f < HQ_BUILD_HOURS) {
		return;
	}
	Structure &s = structures[static_cast<size_t>(cp_idx_)];
	const float frac = s.max_hp > 0.0f ? clampf(s.hp / s.max_hp, 0.0f, 1.0f) : 1.0f;
	s.stage = 2;
	s.max_hp = HQ_BUNKER_HP;
	s.hp = std::max(1.0f, frac * HQ_BUNKER_HP); // damage kept as a fraction
	s.repair_hp = 0.0f;
	s.repair_paid = 0;
	hq_hours_ = HQ_BUILD_HOURS;
	cp_cell_ = hq_anchor_; // get_command_post_cell(): top-left of the bunker
	flow_dirty_ = true;
	jobs_dirty_ = true; // housing 8 and the research slots
	landing_version_ = ~0u; // the next helicopter lands on the roof
	++structures_version;
	++walls_hp_version;
	GameEvent e;
	e.type = GameEvent::HqCompleted;
	e.cell = hq_anchor_;
	events.push_back(e);
	ensure_jobs();
}

// ---------------------------------------------------------------- supplies

// Nearest landing zone round the post (see supply_landing); base_only: its centre must be on the
// base side of the perimeter (step 3d troop flights; the soldier field must be current). False when
// there is none.
bool Game::find_landing_zone(bool base_only, Vec2 &at, float &yaw) const {
	const Vec2 cp = cp_center();
	// Nearest landing zone: free open ground (grass, sand or road; no trees, water, houses or
	// structures) whose centre is within SUPPLY_ZONE_RANGE cells of the post's centre.
	// Airframe (render): rotor disc r 4.9 m, nose 4 m ahead, tail boom + tail rotor 9 m
	// behind. So no structure within SUPPLY_ZONE_CLEAR cells all round (7x7: rotor, nose),
	// open ground within SUPPLY_ZONE_OPEN cells (5x5), and one of eight headings whose tail
	// strip (4 m wide, SUPPLY_ZONE_TAIL cells = 10 m long) is free of structures, trees and
	// houses. The tail points toward the most open of those sides.
	const int pcx = static_cast<int>(cp.x / CELL), pcy = static_cast<int>(cp.y / CELL);
	const float range = static_cast<float>(SUPPLY_ZONE_RANGE) * CELL;
	const float tail_len = static_cast<float>(SUPPLY_ZONE_TAIL) * CELL;
	const float look_len = 2.0f * tail_len; // openness is measured this far out
	const Vec2 to_entry{ supply_entry_.x - cp.x, supply_entry_.y - cp.y };
	const float te_len = std::sqrt(to_entry.x * to_entry.x + to_entry.y * to_entry.y);
	// Free length behind (x, y) along direction (dx, dy), up to look_len (0 when blocked at once).
	auto free_len = [&](const Vec2 &c, float dx, float dy) {
		// Stabiliser span 2.2 m: sample 2 m to each side (1 m apart, so no 2 m cell slips between).
		const float side[5] = { -2.0f, -1.0f, 0.0f, 1.0f, 2.0f };
		for (float d = 0.0f; d <= look_len; d += 0.5f) {
			for (const float o : side) {
				const float px = c.x + dx * d - dy * o, py = c.y + dy * d + dx * o;
				const CellPos n{ static_cast<int>(std::floor(px / CELL)), static_cast<int>(std::floor(py / CELL)) };
				if (!in_bounds(n) || struct_at[static_cast<size_t>(cell_index(n))] >= 0) {
					return d;
				}
				const Terrain t = terrain.at(n.x, n.y);
				if (t == Terrain::Forest || t == Terrain::House) {
					return d;
				}
			}
		}
		return look_len;
	};
	bool found = false;
	float best = 0.0f;
	for (int cy = pcy - SUPPLY_ZONE_RANGE; cy <= pcy + SUPPLY_ZONE_RANGE; ++cy) {
		for (int cx = pcx - SUPPLY_ZONE_RANGE; cx <= pcx + SUPPLY_ZONE_RANGE; ++cx) {
			const Vec2 c = cell_center(cx, cy);
			const float d2 = (c.x - cp.x) * (c.x - cp.x) + (c.y - cp.y) * (c.y - cp.y);
			if (d2 > range * range || (found && d2 >= best)) {
				continue;
			}
			bool ok = true;
			for (int oy = -SUPPLY_ZONE_CLEAR; oy <= SUPPLY_ZONE_CLEAR && ok; ++oy) {
				for (int ox = -SUPPLY_ZONE_CLEAR; ox <= SUPPLY_ZONE_CLEAR && ok; ++ox) {
					const CellPos n{ cx + ox, cy + oy };
					if (!in_bounds(n) || struct_at[static_cast<size_t>(cell_index(n))] >= 0) {
						ok = false;
						break;
					}
					if (std::abs(ox) <= SUPPLY_ZONE_OPEN && std::abs(oy) <= SUPPLY_ZONE_OPEN) {
						const Terrain t = terrain.at(n.x, n.y);
						ok = t == Terrain::Grass || t == Terrain::Sand || t == Terrain::Road;
					}
				}
			}
			if (!ok || (base_only && !base_side(cy * terrain.w + cx))) {
				continue;
			}
			// Tail heading: the most open side; ties go to the side the flight comes from
			// (least turning on the way in).
			float best_score = -1.0f, tail_x = 0.0f, tail_y = 0.0f;
			for (int k = 0; k < 8; ++k) {
				const float a = static_cast<float>(k) * PI * 0.25f;
				const float dx = std::cos(a), dy = std::sin(a);
				const float fl = free_len(c, dx, dy);
				if (fl < tail_len) {
					continue;
				}
				const float toward = te_len > 0.0f ? (dx * to_entry.x + dy * to_entry.y) / te_len : 0.0f;
				const float score = fl + 0.25f * toward;
				if (score > best_score) {
					best_score = score;
					tail_x = dx;
					tail_y = dy;
				}
			}
			if (best_score < 0.0f) {
				continue;
			}
			found = true;
			best = d2;
			at = c;
			yaw = yaw_of(-tail_x, -tail_y); // nose opposite the tail
		}
	}
	return found;
}

Vec2 Game::supply_landing(bool *on_helipad, bool *crate, float *yaw) const {
	if (landing_version_ != structures_version) {
		landing_version_ = structures_version;
		landing_pad_ = false;
		landing_crate_ = false;
		landing_yaw_ = 0.0f;
		const Vec2 cp = cp_center();
		if (helipads() > 0) {
			landing_cache_ = cp;
			landing_pad_ = true;
			// Roof pad: the antenna mast stands on the ground at the bunker's north-west corner
			// (-x, -y; render), 5.4 m from the pad centre. The tail (9 m) points south-east, away
			// from it; nose (4 m) and rotor disc (4.9 m) stay short of the mast.
			landing_yaw_ = yaw_of(-1.0f, -1.0f);
		} else if (!find_landing_zone(false, landing_cache_, landing_yaw_)) {
			landing_cache_ = cp; // drops a crate on the post
			landing_crate_ = true;
		}
	}
	if (on_helipad) {
		*on_helipad = landing_pad_;
	}
	if (crate) {
		*crate = landing_crate_;
	}
	if (yaw) {
		*yaw = landing_yaw_;
	}
	return landing_cache_;
}

const char *Game::supply_phase_name() const {
	switch (supply_.phase) {
		case 1:
			return "inbound";
		case 2:
			return "landed";
		case 3:
			return "outbound";
		default:
			return "idle";
	}
}

float Game::supply_eta_hours() const {
	const float now = clock.minutes;
	const bool today = supply_day_ != clock.day && now < SUPPLY_TOUCHDOWN_MIN;
	if (supply_.phase == 1 && !supply_.delivered) {
		return std::max(0.0f, (SUPPLY_LEG_S - supply_.t) * clock.rate() / 60.0f);
	}
	if (today) {
		return (SUPPLY_TOUCHDOWN_MIN - now) / 60.0f;
	}
	return (1440.0f - now + SUPPLY_TOUCHDOWN_MIN) / 60.0f;
}

void Game::start_supply_flight() {
	SupplyFlight f;
	f.phase = 1;
	f.t = 0.0f;
	f.from = supply_entry_;
	f.landing = supply_landing(&f.on_helipad, &f.crate, &f.landing_yaw);
	f.x = f.from.x;
	f.y = f.from.y;
	f.alt = SUPPLY_CRUISE_ALT;
	f.yaw = yaw_of(f.landing.x - f.from.x, f.landing.y - f.from.y);
	if (f.crate) {
		f.landing_yaw = f.yaw; // hovers over the post: no turn
	}
	supply_ = f;
}

void Game::deliver_supply() {
	// Step 3d: rations scale with survivors + soldiers.
	const float food_add = std::max(0.0f, std::min(SUPPLY_FOOD_PER_SURVIVOR * static_cast<float>(people()), food_cap() - food));
	const int ammo_add = std::max(0, std::min(supply_ammo_today(), ammo_cap() - ammo));
	const float fuel_add = std::max(0.0f, std::min(supply_fuel_today(), fuel_cap() - fuel));
	food += food_add;
	ammo += ammo_add;
	if (fuel_add > 0.0f && fuel <= 0.0f) {
		power_dirty_ = true; // generators are sources again
	}
	fuel += fuel_add;
	GameEvent e;
	e.type = GameEvent::SupplyDelivered;
	e.f = food_add;
	e.a = ammo_add;
	e.g = fuel_add;
	events.push_back(e);
}

void Game::debug_supply_now() {
	if (game_over) {
		return;
	}
	deliver_supply();
	if (supply_.phase == 0) {
		start_supply_flight();
		supply_.delivered = true; // the goods are already in; the flight is for show (and noise)
	}
}

void Game::update_supply(float dt) {
	if (game_over) {
		return;
	}
	const float now = clock.minutes;
	const int day = clock.day;
	// Inbound flight starts SUPPLY_LEG_S before 10:00 touchdown (by day the clock runs at a fixed rate).
	const float leg_min = SUPPLY_LEG_S * (840.0f / DAY_REAL_S);
	if (supply_signal_day_ != day && now >= SUPPLY_SIGNAL_MIN && now < SUPPLY_TOUCHDOWN_MIN) {
		supply_signal_day_ = day;
		supply_signalled_ = true;
		GameEvent e;
		e.type = GameEvent::SupplyInbound;
		e.f = (SUPPLY_TOUCHDOWN_MIN - now) / clock.rate(); // game seconds to touchdown
		events.push_back(e);
	}
	if (supply_day_ != day && now >= SUPPLY_TOUCHDOWN_MIN - leg_min && now < SUPPLY_TOUCHDOWN_MIN + leg_min) {
		supply_day_ = day;
		if (supply_.phase != 0 && !supply_.delivered) {
			deliver_supply(); // a debug flight was still under way: hand its goods in now
		}
		start_supply_flight();
		supply_.scheduled = true;
	}
	if (supply_.phase == 0) {
		return;
	}
	if (supply_.phase == 1 && supply_.scheduled) {
		// Inbound leg of the 10:00 flight runs on the clock (also when a big step started it late),
		// so touchdown is the first substep at or after 10:00 exactly. Accumulating dt instead
		// counted the start substep twice and drifted against the float clock by about a substep.
		supply_.t = std::max(0.0f, (now - (SUPPLY_TOUCHDOWN_MIN - leg_min)) / clock.rate());
	} else {
		supply_.t += dt;
	}
	// Phase changes (one substep is far shorter than a leg, but loop to be safe).
	while (supply_.phase > 0 && supply_.t >= SUPPLY_LEG_S) {
		supply_.t -= SUPPLY_LEG_S;
		if (supply_.phase == 1 && !supply_.delivered) {
			supply_.delivered = true;
			deliver_supply();
			if (supply_.scheduled) {
				supply_delivered_day_ = day;
			}
		}
		if (++supply_.phase > 3) {
			supply_ = SupplyFlight();
			supply_signalled_ = false;
			return;
		}
	}
	supply_signalled_ = false;
	flight_pose(supply_);
}

// Pose from phase and t: glide in and descend, sit (or hover for a crate drop), climb out the way it
// came. Shared by the supply and the troop helicopter (step 3d); legs are SUPPLY_LEG_S long.
void Game::flight_pose(SupplyFlight &f) {
	const float u = clampf(f.t / SUPPLY_LEG_S, 0.0f, 1.0f);
	const Vec2 a = f.from, b = f.landing;
	const float hover = f.crate ? 8.0f : 0.0f;
	if (f.phase == 1) {
		const float k = 1.0f - (1.0f - u) * (1.0f - u); // ease out: slows down over the landing
		f.x = a.x + (b.x - a.x) * k;
		f.y = a.y + (b.y - a.y) * k;
		f.alt = hover + (SUPPLY_CRUISE_ALT - hover) * (1.0f - smooth((u - 0.45f) / 0.55f));
		// Pedal turn onto the landing heading during the descent, done well before touchdown, so
		// the tail swings round high and sits down over the open side.
		const float in_yaw = yaw_of(b.x - a.x, b.y - a.y);
		f.yaw = wrap_angle(in_yaw + wrap_angle(f.landing_yaw - in_yaw) * smooth((u - 0.5f) / 0.38f));
	} else if (f.phase == 2) {
		f.x = b.x;
		f.y = b.y;
		f.alt = hover;
		f.yaw = f.landing_yaw;
	} else {
		const float k = u * u; // ease in
		f.x = b.x + (a.x - b.x) * k;
		f.y = b.y + (a.y - b.y) * k;
		f.alt = hover + (SUPPLY_CRUISE_ALT - hover) * smooth(u / 0.5f);
		// Lifts off on the landing heading, turns out once clear of the ground.
		const float out_yaw = yaw_of(a.x - b.x, a.y - b.y);
		f.yaw = wrap_angle(f.landing_yaw + wrap_angle(out_yaw - f.landing_yaw) * smooth((u - 0.08f) / 0.3f));
	}
}

// ---------------------------------------------------------------- bodies

void Game::drain_kills() {
	for (const int32_t k : horde.killed) {
		const size_t i = static_cast<size_t>(k);
		if (k >= 0 && i < horde.capacity()) {
			add_body(horde.x[i], horde.y[i], horde.heading[i], horde.look[i]);
			trench_on_kill(i); // a body in a trench fills it (game_trench.cpp)
		}
	}
	horde.killed.clear();
}

void Game::add_body(float x, float y, float yaw, uint32_t look) {
	// Per-body lifetime from a hash (not rng_: bodies must not shift horde spawns or hit rolls).
	const uint32_t h = mix32(look ^ (++body_seq_ * 0x9E3779B9u) ^ static_cast<uint32_t>(seed));
	Body b;
	b.x = x;
	b.y = y;
	b.yaw = yaw;
	b.look = look;
	b.t = 0.0f;
	b.life = BODY_LIFE_MIN + (BODY_LIFE_MAX - BODY_LIFE_MIN) * hash01(h);
	b.active = true;
	if (bodies_.size() < static_cast<size_t>(BODY_MAX)) {
		bodies_.push_back(b);
		++bodies_active_;
	} else {
		bodies_active_ += bodies_[body_head_].active ? 0 : 1;
		bodies_[body_head_] = b; // the oldest slot is reused first
		body_head_ = (body_head_ + 1) % static_cast<size_t>(BODY_MAX);
	}
	Decal d;
	d.x = x + (hash01(h + 1u) - 0.5f) * 0.4f;
	d.y = y + (hash01(h + 2u) - 0.5f) * 0.4f;
	d.yaw = hash01(h + 3u) * 2.0f * PI;
	d.size = 0.8f + 0.7f * hash01(h + 4u);
	d.active = true;
	if (decals_.size() < static_cast<size_t>(DECAL_MAX)) {
		decals_.push_back(d);
		++decals_active_;
	} else {
		decals_active_ += decals_[decal_head_].active ? 0 : 1;
		decals_[decal_head_] = d;
		decal_head_ = (decal_head_ + 1) % static_cast<size_t>(DECAL_MAX);
	}
}

void Game::update_bodies(float dt) {
	// Nothing visible (most of the day): skip the walk over the ring buffers.
	if (bodies_active_ > 0) {
		for (Body &b : bodies_) {
			if (b.active) {
				b.t += dt;
				if (!(b.t < b.life)) {
					b.active = false;
					--bodies_active_;
				}
			}
		}
	}
	if (decals_active_ > 0) {
		for (Decal &d : decals_) {
			if (d.active) {
				d.t += dt;
				if (!(d.t < DECAL_LIFE)) {
					d.active = false;
					--decals_active_;
				}
			}
		}
	}
}

} // namespace dp
