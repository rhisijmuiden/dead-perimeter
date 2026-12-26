// Step 3e detection: fog of war (visibility grid), contacts (clustering), motion sensors, drones,
// radar towers, minefields, the recon aerostat and the roaming horde. Contract: docs/ARCHITECTURE.md
// "Step 3e contract: detection" and "Contract changes (3e, C++)".
#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dp {

const char *drone_state_name(DroneMode m) {
	switch (m) {
		case DroneMode::Charging:
			return "charging";
		case DroneMode::Outbound:
			return "outbound";
		case DroneMode::OnStation:
			return "on_station";
		case DroneMode::Returning:
			return "returning";
		default:
			return "docked";
	}
}

const char *contact_source_name(ContactSource s) {
	switch (s) {
		case ContactSource::Sensor:
			return "sensor";
		case ContactSource::Mine:
			return "mine";
		case ContactSource::Drone:
			return "drone";
		case ContactSource::LastSeen:
			return "last_seen";
		case ContactSource::Decoy:
			return "decoy";
		default:
			return "radar";
	}
}

const char *aerostat_state_name(int state) {
	static const char *const NAMES[3] = { "inflating", "moving", "holding" };
	return state >= 0 && state < 3 ? NAMES[state] : "inflating";
}

int count_estimate(int n) {
	if (n <= 0) {
		return 0;
	}
	if (n <= 7) {
		return 5;
	}
	if (n <= 17) {
		return 10;
	}
	if (n <= 37) {
		return 25;
	}
	if (n <= 75) {
		return 50;
	}
	return 100;
}

float contact_radius(int count) {
	return std::clamp(4.0f + std::sqrt(static_cast<float>(std::max(count, 1))) * 1.6f, CONTACT_RING_MIN, CONTACT_RING_MAX);
}

namespace {

float dist(float ax, float ay, float bx, float by) {
	const float dx = bx - ax, dy = by - ay;
	return std::sqrt(dx * dx + dy * dy);
}

} // namespace

// ---------------------------------------------------------------- setup

void Game::reset_detect() {
	light_pools_.clear(); // no pools from the previous map
	detect_rng_ = Rng(seed * 0x9E6C63D0676A9A99ull + 505u);
	// fog_ is a setting (New-game screen): it survives new_game.
	vis_w_ = static_cast<int>(std::ceil(static_cast<float>(terrain.w) * CELL / VIS_CELL));
	vis_h_ = static_cast<int>(std::ceil(static_cast<float>(terrain.h) * CELL / VIS_CELL));
	vis_.assign(static_cast<size_t>(vis_w_ * vis_h_), 0);
	++vis_version_;
	vis_timer_ = 0.0f;
	seen_walkers_ = 0;
	contacts_.clear();
	next_contact_id_ = 1;
	contact_timer_ = 0.0f;
	clusters_.clear();
	groups_.clear();
	clusters_fresh_ = false;
	seen_groups_.clear();
	seen_group_counts_.clear();
	seen_group_roam_.clear();
	drone_alerts_.clear();
	drone_alert_serial_ = 0;
	drone_handled_.clear();
	mines_.assign(static_cast<size_t>(terrain.w * terrain.h), 0);
	mines_armed_ = mines_spent_ = 0;
	++mines_version_;
	++mines_route_ver_;
	blasts_.clear();
	mine_noise_ = 0.0f;
	last_blast_t_ = 1e9f;
	aerostat_ = AerostatState();
	roam_time_ = -1.0f;
	for (RoamGroup &g : roam_) {
		g = RoamGroup();
	}
	any_roam_ = false;
	roam_serial_ = 0;
	reset_air(); // air support lures hold roam slots: reset with them
	reset_artillery();
	reset_helis();
	reset_gunship();
}

void Game::set_fog_of_war(bool on) {
	fog_ = on;
	if (vis_w_ > 0) {
		rebuild_visibility();
	}
}

// ---------------------------------------------------------------- per substep

void Game::update_detect(float dt) {
	clusters_fresh_ = false;
	for (size_t i = 0; i < blasts_.size();) {
		blasts_[i].t += dt;
		if (blasts_[i].t > std::max(MINE_LIGHT_S, MINE_LURE_S)) {
			blasts_[i] = blasts_.back();
			blasts_.pop_back();
		} else {
			++i;
		}
	}
	mine_noise_ = std::max(0.0f, mine_noise_ - dt / MINE_NOISE_S);
	last_blast_t_ += dt;
	update_mines(dt);
	if (game_over) {
		return;
	}
	update_air(dt); // air support: scout flight, drops, lures (before update_roaming: a new lure group is `fresh`)
	if (game_over) {
		return;
	}
	update_artillery(dt);
	if (game_over) {
		return;
	}
	update_helis(dt);
	if (game_over) {
		return;
	}
	update_gunship(dt);
	if (game_over) {
		return;
	}
	update_roaming(dt);
	update_drones(dt);
	update_radar(dt);
	update_searchlights(dt); // power-grid pass: before the visibility rebuild (pools are seen)
	update_aerostat(dt);
	vis_timer_ -= dt;
	const bool scan = vis_timer_ <= 0.0f;
	if (scan) {
		vis_timer_ = std::max(0.0f, vis_timer_ + VIS_REBUILD_S);
		rebuild_visibility();
	}
	update_sensors(dt, scan);
	update_contacts(dt);
}

void Game::noise_parts_3e(float &drones, float &mines) const {
	drones = NOISE_DRONE * static_cast<float>(drones_flying());
	mines = NOISE_MINE * mine_noise_;
}

// ---------------------------------------------------------------- fog of war

// Every source stamps a disc of lit cells (cell centre within the radius). A per-cell record of the
// largest radius already stamped from that cell skips duplicates (wall runs: up to 4 wall cells per
// visibility cell, all with the same radius).
void Game::rebuild_visibility() {
	++vis_version_;
	if (vis_w_ <= 0) {
		return;
	}
	std::fill(vis_.begin(), vis_.end(), 0);
	if (!fog_) {
		std::fill(vis_.begin(), vis_.end(), 1);
		seen_walkers_ = horde.alive_count;
		return;
	}
	const int W = vis_w_, H = vis_h_;
	thread_local std::vector<uint8_t> src_r;
	src_r.assign(vis_.size(), 0);
	auto fill = [&](float x, float y, float r) {
		const float rc = r / VIS_CELL; // radius in cells
		const float fx = x / VIS_CELL - 0.5f, fy = y / VIS_CELL - 0.5f; // source in cell-centre coordinates
		const int y0 = std::max(0, static_cast<int>(std::ceil(fy - rc))), y1 = std::min(H - 1, static_cast<int>(std::floor(fy + rc)));
		for (int gy = y0; gy <= y1; ++gy) {
			const float dy = static_cast<float>(gy) - fy;
			const float hw = std::sqrt(std::max(0.0f, rc * rc - dy * dy));
			const int x0 = std::max(0, static_cast<int>(std::ceil(fx - hw))), x1 = std::min(W - 1, static_cast<int>(std::floor(fx + hw)));
			if (x0 <= x1) {
				std::fill(vis_.begin() + gy * W + x0, vis_.begin() + gy * W + x1 + 1, static_cast<uint8_t>(1));
			}
		}
	};
	auto stamp = [&](float x, float y, float r) {
		if (!(r > 0.0f) || !std::isfinite(x) || !std::isfinite(y)) {
			return;
		}
		const int cx = static_cast<int>(clampf(x / VIS_CELL, 0.0f, static_cast<float>(W - 1)));
		const int cy = static_cast<int>(clampf(y / VIS_CELL, 0.0f, static_cast<float>(H - 1)));
		const uint8_t rq = static_cast<uint8_t>(std::min(255.0f, std::ceil(r)));
		uint8_t &done = src_r[static_cast<size_t>(cy * W + cx)];
		if (done >= rq) {
			return;
		}
		done = rq;
		fill(x, y, r);
	};
	// Smoke: sources that do not look (motion sensors) or look in thermal (attack helicopter, gunship)
	// are stamped after dense smoke has been cut out of what the eyes see.
	const bool smoky = smoke_.any();
	const bool drone_thermal = research_done(Research::DroneThermal);
	const bool night = clock.is_night();
	for (const Structure &s : structures) {
		if (!s.alive()) {
			continue;
		}
		float r = night ? VIS_STRUCT_NIGHT : VIS_STRUCT_DAY;
		if (s.kind == Kind::MgNest || s.kind == Kind::Ciws) {
			const bool lit = s.kind == Kind::MgNest && s.powered && (s.jobs_filled > 0 || (s.automatic && s.mode != TurretMode::Hold));
			r = night && !lit ? VIS_TURRET_NIGHT : VIS_TURRET_DAY;
		} else if (s.kind == Kind::MotionSensor && s.powered && !smoky) {
			r = std::max(r, SENSOR_RANGE);
		}
		const Vec2 c = s.center();
		stamp(c.x, c.y, r);
	}
	for (const Survivor &sv : survivors) {
		if (!sv.inside) {
			stamp(sv.x, sv.y, night ? VIS_SURVIVOR_NIGHT : VIS_SURVIVOR_DAY);
		}
	}
	for (const Squad &q : squads_) {
		for (const Soldier &so : q.soldiers) {
			if (!so.inside) {
				stamp(so.x, so.y, (night ? VIS_SOLDIER_NIGHT : VIS_SOLDIER_DAY) * (so.on_cell >= 0 ? VIS_ELEVATED_MULT : 1.0f));
			}
		}
	}
	for (const Structure &s : structures) {
		if (s.kind == Kind::DroneStation && s.drone.flying()) {
			stamp(s.drone.x, s.drone.y, DRONE_VIS);
		} else if (s.kind == Kind::Helipad && heli_of(s).flying() && !smoky) {
			stamp(heli_of(s).x, heli_of(s).y, AHELI_VISION);
		} else if (s.kind == Kind::Airstrip && gunship_of(s).mode == HeliMode::OnStation && !smoky) {
			stamp(gunship_of(s).tx, gunship_of(s).ty, GUNSHIP_VISION); // it sees the orbit centre
		}
	}
	if (aerostat_.present) {
		stamp(aerostat_.x, aerostat_.y, (night ? AEROSTAT_VIS_NIGHT : AEROSTAT_VIS_DAY) * clampf(aerostat_.z / AEROSTAT_ALT, 0.0f, 1.0f));
	}
	for (const MineBlast &b : blasts_) {
		if (b.t < MINE_LIGHT_S) {
			stamp(b.x, b.y, MINE_LIGHT_R);
		}
	}
	// Power-grid pass: searchlight pools (the lamp itself stamps like any structure, above).
	for (const Vec2 &p : light_pools_) {
		stamp(p.x, p.y, SEARCHLIGHT_POOL_R);
	}
	if (night) {
		for (const Flare &f : flares_) {
			stamp(f.x, f.y, f.r);
		}
	}
	// Step 3f: vehicles (inbound convoys too; not parked in a bay: the building stamps its own disc).
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && !v.in_bay) {
			stamp(v.x, v.y, v.post.stage == PostStage::Up ? OUTPOST_VIS : (night ? (v.lights ? VEH_VIS_LIGHTS : VEH_VIS_NIGHT) : VEH_VIS_DAY));
		}
	}
	if (smoky) {
		// Dense smoke hides what is in it from every eye (cell centre at or over SMOKE_BLOCK seen from above).
		const SmokeCloud *cl = smoke_.clouds();
		for (int k = 0; k < SMOKE_MAX; ++k) {
			const SmokeCloud &c = cl[k];
			if (!c.alive || c.dn <= 0.0f) {
				continue;
			}
			const int x0 = std::max(0, static_cast<int>((c.x - c.r) / VIS_CELL)), x1 = std::min(W - 1, static_cast<int>((c.x + c.r) / VIS_CELL));
			const int y0 = std::max(0, static_cast<int>((c.y - c.r) / VIS_CELL)), y1 = std::min(H - 1, static_cast<int>((c.y + c.r) / VIS_CELL));
			for (int gy = y0; gy <= y1; ++gy) {
				for (int gx = x0; gx <= x1; ++gx) {
					uint8_t &v = vis_[static_cast<size_t>(gy * W + gx)];
					if (v && smoke_.point_depth((static_cast<float>(gx) + 0.5f) * VIS_CELL, (static_cast<float>(gy) + 0.5f) * VIS_CELL) >= SMOKE_BLOCK) {
						v = 0;
					}
				}
			}
		}
		// Then the senses smoke does not stop (no dedupe: their discs were not stamped above).
		for (const Structure &s : structures) {
			if (s.kind == Kind::MotionSensor && s.powered) {
				const Vec2 c = s.center();
				fill(c.x, c.y, SENSOR_RANGE);
			} else if (s.kind == Kind::Helipad && heli_of(s).flying()) {
				fill(heli_of(s).x, heli_of(s).y, AHELI_VISION); // thermal sight
			} else if (s.kind == Kind::Airstrip && gunship_of(s).mode == HeliMode::OnStation) {
				fill(gunship_of(s).tx, gunship_of(s).ty, GUNSHIP_VISION); // thermal view
			} else if (s.kind == Kind::DroneStation && s.drone.flying() && drone_thermal) {
				fill(s.drone.x, s.drone.y, DRONE_VIS); // drone thermal camera (research)
			}
		}
	}
	int seen = 0;
	for (size_t i = 0; i < horde.capacity(); ++i) {
		seen += horde.alive[i] && walker_seen(i) ? 1 : 0;
	}
	seen_walkers_ = seen;
}

bool Game::point_seen(float x, float y) const {
	if (!fog_) {
		return true;
	}
	if (vis_w_ <= 0 || !std::isfinite(x) || !std::isfinite(y)) {
		return false;
	}
	const int gx = static_cast<int>(clampf(x / VIS_CELL, 0.0f, static_cast<float>(vis_w_ - 1)));
	const int gy = static_cast<int>(clampf(y / VIS_CELL, 0.0f, static_cast<float>(vis_h_ - 1)));
	return vis_[static_cast<size_t>(gy * vis_w_ + gx)] != 0;
}

// ---------------------------------------------------------------- contacts

// Walkers binned on a CONTACT_CLUSTER_M grid; the densest bin not yet taken forms a group with its
// untaken 8 neighbours (so a group is at most 36 m across and a ring-shaped siege does not become one
// blob at the base centre). O(walkers + bins).
void Game::cluster_walkers() {
	if (clusters_fresh_) {
		return;
	}
	clusters_fresh_ = true;
	clusters_.clear();
	const float bc = CONTACT_CLUSTER_M;
	bin_w_ = static_cast<int>(std::ceil(static_cast<float>(terrain.w) * CELL / bc));
	bin_h_ = static_cast<int>(std::ceil(static_cast<float>(terrain.h) * CELL / bc));
	const size_t nb = static_cast<size_t>(bin_w_ * bin_h_);
	bin_count_.assign(nb, 0);
	bin_seen_.assign(nb, 0);
	bin_roam_.assign(nb, 0);
	bin_label_.assign(nb, 0); // 1 = taken
	bin_sx_.assign(nb, 0.0f);
	bin_sy_.assign(nb, 0.0f);
	bin_stack_.clear();
	for (size_t i = 0; i < horde.capacity(); ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		const int bx = static_cast<int>(clampf(horde.x[i] / bc, 0.0f, static_cast<float>(bin_w_ - 1)));
		const int by = static_cast<int>(clampf(horde.y[i] / bc, 0.0f, static_cast<float>(bin_h_ - 1)));
		const size_t b = static_cast<size_t>(by * bin_w_ + bx);
		if (bin_count_[b]++ == 0) {
			bin_stack_.push_back(static_cast<int32_t>(b));
		}
		bin_seen_[b] += walker_seen(i) ? 1 : 0;
		bin_roam_[b] += horde.roam[i] ? 1 : 0;
		bin_sx_[b] += horde.x[i];
		bin_sy_[b] += horde.y[i];
	}
	std::sort(bin_stack_.begin(), bin_stack_.end(), [&](int32_t a, int32_t b) {
		return bin_count_[static_cast<size_t>(a)] != bin_count_[static_cast<size_t>(b)] ? bin_count_[static_cast<size_t>(a)] > bin_count_[static_cast<size_t>(b)] : a < b;
	});
	for (const int32_t b0 : bin_stack_) {
		if (bin_label_[static_cast<size_t>(b0)]) {
			continue;
		}
		Cluster c;
		float sx = 0.0f, sy = 0.0f;
		const int bx = b0 % bin_w_, by = b0 / bin_w_;
		for (int oy = -1; oy <= 1; ++oy) {
			for (int ox = -1; ox <= 1; ++ox) {
				const int nx = bx + ox, ny = by + oy;
				if (nx < 0 || ny < 0 || nx >= bin_w_ || ny >= bin_h_) {
					continue;
				}
				const size_t b = static_cast<size_t>(ny * bin_w_ + nx);
				if (bin_label_[b] || bin_count_[b] == 0) {
					continue;
				}
				bin_label_[b] = 1;
				c.count += bin_count_[b];
				c.seen += bin_seen_[b];
				c.roaming += bin_roam_[b];
				sx += bin_sx_[b];
				sy += bin_sy_[b];
			}
		}
		c.x = sx / static_cast<float>(c.count);
		c.y = sy / static_cast<float>(c.count);
		clusters_.push_back(c);
	}
}

// Greedy ring merge over clusters_ (largest first): a group absorbs every other group whose ring
// overlaps its own (centres closer than r1 + r2, radii from the rounded counts), summing counts, as
// long as all member centres stay within CONTACT_RING_MAX of the merged centroid. O(groups^2) once
// per contact scan; a few hundred groups at most.
void Game::merge_groups() {
	groups_.clear();
	const size_t n = clusters_.size();
	group_order_.resize(n);
	for (size_t i = 0; i < n; ++i) {
		group_order_[i] = static_cast<int32_t>(i);
	}
	std::sort(group_order_.begin(), group_order_.end(), [&](int32_t a, int32_t b) {
		const int ca = clusters_[static_cast<size_t>(a)].count, cb = clusters_[static_cast<size_t>(b)].count;
		return ca != cb ? ca > cb : a < b;
	});
	group_taken_.assign(n, 0);
	const float reach = 2.0f * CONTACT_RING_MAX, span2 = CONTACT_RING_MAX * CONTACT_RING_MAX;
	for (size_t oi = 0; oi < n; ++oi) {
		const size_t i = static_cast<size_t>(group_order_[oi]);
		if (group_taken_[i]) {
			continue;
		}
		group_taken_[i] = 1;
		Cluster g = clusters_[i];
		group_members_.clear();
		group_members_.push_back(static_cast<int32_t>(i));
		for (bool grew = true; grew;) {
			grew = false;
			const float rg = contact_radius(count_estimate(g.count));
			for (size_t oj = oi + 1; oj < n; ++oj) {
				const size_t j = static_cast<size_t>(group_order_[oj]);
				if (group_taken_[j]) {
					continue;
				}
				const Cluster &c = clusters_[j];
				const float dx = c.x - g.x, dy = c.y - g.y;
				if (std::fabs(dx) >= reach || std::fabs(dy) >= reach) {
					continue;
				}
				const float rr = rg + contact_radius(count_estimate(c.count));
				if (dx * dx + dy * dy >= rr * rr) {
					continue;
				}
				const float tot = static_cast<float>(g.count + c.count);
				const float nx = (g.x * static_cast<float>(g.count) + c.x * static_cast<float>(c.count)) / tot;
				const float ny = (g.y * static_cast<float>(g.count) + c.y * static_cast<float>(c.count)) / tot;
				bool ok = (c.x - nx) * (c.x - nx) + (c.y - ny) * (c.y - ny) <= span2;
				for (size_t k = 0; ok && k < group_members_.size(); ++k) {
					const Cluster &m = clusters_[static_cast<size_t>(group_members_[k])];
					ok = (m.x - nx) * (m.x - nx) + (m.y - ny) * (m.y - ny) <= span2;
				}
				if (!ok) {
					continue;
				}
				group_taken_[j] = 1;
				group_members_.push_back(static_cast<int32_t>(j));
				g.x = nx;
				g.y = ny;
				g.count += c.count;
				g.seen += c.seen;
				g.roaming += c.roaming;
				grew = true;
				break; // the radius changed: rescan with the new one
			}
		}
		groups_.push_back(g);
	}
}

// At least half of a merged group near the contact is lit (last_seen: never).
bool Game::contact_in_sight(const Contact &c) const {
	if (c.source == ContactSource::LastSeen) {
		return false;
	}
	const float r = std::max(CONTACT_MERGE_M, contact_radius(c.count));
	for (const Cluster &g : groups_) {
		if (g.seen * 2 >= g.count && dist(g.x, g.y, c.x, c.y) < r) {
			return true;
		}
	}
	return false;
}

// A walker group (last contact scan) has its centroid within r of (x, y).
bool Game::walkers_near(float x, float y, float r) const {
	const float r2 = r * r;
	for (const Cluster &g : clusters_) {
		const float dx = g.x - x, dy = g.y - y;
		if (dx * dx + dy * dy <= r2) {
			return true;
		}
	}
	return false;
}

// A report within CONTACT_MERGE_M of a contact of the same source, or whose ring overlaps it, refreshes
// the nearest such contact (same id, age 0, the new position and count) instead of stacking a second ring.
void Game::add_contact(ContactSource src, float x, float y, int count, bool roaming) {
	const int est = count_estimate(count);
	if (est <= 0) {
		return;
	}
	const float r = contact_radius(est);
	Contact *hit = nullptr;
	float hit_d = 1e30f;
	for (Contact &c : contacts_) {
		if (c.source != src) {
			continue;
		}
		const float d = dist(c.x, c.y, x, y);
		if ((d < CONTACT_MERGE_M || d < r + contact_radius(c.count)) && d < hit_d) {
			hit = &c;
			hit_d = d;
		}
	}
	if (hit) {
		hit->x = x;
		hit->y = y;
		hit->count = est;
		hit->age = 0.0f;
		hit->roaming = hit->roaming || roaming;
		hit->in_sight = contact_in_sight(*hit);
		return;
	}
	if (contacts_.size() >= static_cast<size_t>(CONTACT_MAX)) {
		// Full: the oldest goes.
		size_t oldest = 0;
		for (size_t i = 1; i < contacts_.size(); ++i) {
			if (contacts_[i].age > contacts_[oldest].age) {
				oldest = i;
			}
		}
		contacts_.erase(contacts_.begin() + static_cast<std::ptrdiff_t>(oldest));
	}
	Contact c;
	c.id = next_contact_id_++;
	c.x = x;
	c.y = y;
	c.count = est;
	c.source = src;
	c.roaming = roaming;
	c.in_sight = contact_in_sight(c);
	contacts_.push_back(c);
}

// Ages and drops contacts; every CONTACT_SCAN_S re-clusters and turns seen groups that left vision
// into last_seen contacts (a last_seen contact goes again once a seen group is back on it).
void Game::update_contacts(float dt) {
	for (size_t i = 0; i < contacts_.size();) {
		Contact &c = contacts_[i];
		c.age += dt;
		const float life = c.source == ContactSource::Radar ? CONTACT_RADAR_LIFE : CONTACT_LIFE;
		if (c.age > life) {
			contacts_.erase(contacts_.begin() + static_cast<std::ptrdiff_t>(i));
		} else {
			++i;
		}
	}
	for (DroneAlert &a : drone_alerts_) {
		a.age += dt;
	}
	drone_alerts_.erase(std::remove_if(drone_alerts_.begin(), drone_alerts_.end(), [](const DroneAlert &a) { return a.age > DRONE_ALERT_LIFE; }),
			drone_alerts_.end());
	contact_timer_ -= dt;
	if (contact_timer_ > 0.0f) {
		return;
	}
	contact_timer_ = CONTACT_SCAN_S;
	cluster_walkers();
	merge_groups();
	thread_local std::vector<Vec2> now;
	thread_local std::vector<int> now_count;
	thread_local std::vector<uint8_t> now_roam;
	now.clear();
	now_count.clear();
	now_roam.clear();
	for (const Cluster &c : groups_) {
		if (c.seen > 0) {
			now.push_back(Vec2{ c.x, c.y });
			now_count.push_back(c.count);
			now_roam.push_back(c.roaming > 0 ? 1 : 0);
		}
	}
	auto near_now = [&](float x, float y) {
		for (const Vec2 &p : now) {
			if (dist(p.x, p.y, x, y) < CONTACT_MERGE_M) {
				return true;
			}
		}
		return false;
	};
	// A seen group that is gone from vision leaves a last_seen contact only when walkers are still
	// there (an unseen group close to where it was): a group wiped out in plain view leaves nothing.
	const float gone_r2 = CONTACT_GONE_M * CONTACT_GONE_M;
	for (size_t k = 0; k < seen_groups_.size(); ++k) {
		const Vec2 &p = seen_groups_[k];
		if (near_now(p.x, p.y)) {
			continue;
		}
		int left = 0;
		bool roam = seen_group_roam_[k] != 0;
		for (const Cluster &c : clusters_) {
			const float dx = c.x - p.x, dy = c.y - p.y;
			if (c.seen == 0 && dx * dx + dy * dy <= gone_r2) {
				left += c.count;
				roam = roam || c.roaming > 0;
			}
		}
		if (left > 0) {
			add_contact(ContactSource::LastSeen, p.x, p.y, std::min(left, seen_group_counts_[k]), roam);
		}
	}
	contacts_.erase(std::remove_if(contacts_.begin(), contacts_.end(),
							[&](const Contact &c) { return c.source == ContactSource::LastSeen && c.age > 0.0f && near_now(c.x, c.y); }),
			contacts_.end());
	// Stale (not last_seen): the spot is observed (lit, or in a powered sensor's disc) and no group is
	// there any more (wiped out or moved on). Survivors get their in_sight flag refreshed.
	thread_local std::vector<Vec2> sensors;
	sensors.clear();
	for (const Structure &s : structures) {
		if (s.kind == Kind::MotionSensor && s.powered) {
			sensors.push_back(s.center());
		}
	}
	const float sr2 = SENSOR_RANGE * SENSOR_RANGE;
	size_t kept = 0;
	for (size_t i = 0; i < contacts_.size(); ++i) {
		Contact &c = contacts_[i];
		bool observed = false;
		// last_seen keeps its own rules: it marks where a group went into the fog (usually at the edge of
		// vision), so an empty, lit centre is expected.
		if (c.source != ContactSource::LastSeen && c.age >= CONTACT_STALE_GRACE_S) {
			observed = point_seen(c.x, c.y);
			for (size_t k = 0; !observed && k < sensors.size(); ++k) {
				const float dx = sensors[k].x - c.x, dy = sensors[k].y - c.y;
				observed = dx * dx + dy * dy <= sr2;
			}
		}
		if (observed && !walkers_near(c.x, c.y, CONTACT_GONE_M)) {
			continue;
		}
		c.in_sight = contact_in_sight(c);
		if (kept != i) {
			contacts_[kept] = c;
		}
		++kept;
	}
	contacts_.resize(kept);
	seen_groups_.swap(now);
	seen_group_counts_.swap(now_count);
	seen_group_roam_.swap(now_roam);
}

// ---------------------------------------------------------------- motion sensors

void Game::update_sensors(float dt, bool scan) {
	const bool use_hash = horde_query_cheaper(SENSOR_RANGE);
	for (Structure &s : structures) {
		if (s.kind != Kind::MotionSensor) {
			continue;
		}
		s.sensor_cooldown = std::max(0.0f, s.sensor_cooldown - dt);
		s.sensor_alert_t += dt;
		if (!scan) {
			continue;
		}
		const int before = s.sensor_count;
		int n = 0, roam = 0;
		float sx = 0.0f, sy = 0.0f;
		if (s.powered) {
			const Vec2 c = s.center();
			const float r2 = SENSOR_RANGE * SENSOR_RANGE;
			auto check = [&](int j) {
				const size_t k = static_cast<size_t>(j);
				if (!horde.alive[k]) {
					return;
				}
				const float dx = horde.x[k] - c.x, dy = horde.y[k] - c.y;
				if (dx * dx + dy * dy <= r2) {
					++n;
					roam += horde.roam[k] ? 1 : 0;
					sx += horde.x[k];
					sy += horde.y[k];
				}
			};
			if (use_hash) {
				horde.query(c.x, c.y, SENSOR_RANGE, check);
			} else {
				for (size_t k = 0; k < horde.capacity(); ++k) {
					check(static_cast<int>(k));
				}
			}
		}
		s.sensor_count = n;
		if (n > 0 && before == 0 && s.sensor_cooldown <= 0.0f) {
			s.sensor_cooldown = SENSOR_COOLDOWN;
			s.sensor_alert_t = 0.0f;
			GameEvent e;
			e.type = GameEvent::SensorAlert;
			e.cell = s.cell();
			e.a = n;
			events.push_back(e);
			const float gx = sx / static_cast<float>(n), gy = sy / static_cast<float>(n);
			add_contact(ContactSource::Sensor, gx, gy, n, roam > 0);
			add_drone_alert(gx, gy, 0);
		}
	}
}

// ---------------------------------------------------------------- drones

int Game::drones_flying() const {
	int n = 0;
	for (const Structure &s : structures) {
		n += s.kind == Kind::DroneStation && s.drone.flying() ? 1 : 0;
	}
	return n;
}

// True when a drone already takes care of (x, y): one is flying to or hovering over a spot within
// CONTACT_MERGE_M, or reported on one less than DRONE_HANDLED_S ago.
bool Game::drone_spot_handled(float x, float y) const {
	for (const Structure &s : structures) {
		const DroneState &d = s.drone;
		if (s.kind == Kind::DroneStation && (d.state == DroneMode::Outbound || d.state == DroneMode::OnStation) &&
				dist(d.tx, d.ty, x, y) < CONTACT_MERGE_M) {
			return true;
		}
	}
	for (const DroneHandled &h : drone_handled_) {
		if (dist(h.x, h.y, x, y) < CONTACT_MERGE_M) {
			return true;
		}
	}
	return false;
}

void Game::add_drone_alert(float x, float y, int kind) {
	if (drone_spot_handled(x, y)) {
		return;
	}
	for (DroneAlert &a : drone_alerts_) {
		if (!a.taken && dist(a.x, a.y, x, y) < CONTACT_MERGE_M) {
			a.x = x;
			a.y = y;
			a.age = 0.0f;
			a.kind = std::min(a.kind, kind); // a sensor or mine alert is not demoted to a radar one
			if (kind != 2) {
				a.serial = ++drone_alert_serial_; // a fresh sensor / mine event is news (radar re-sweeps are not)
			}
			return;
		}
	}
	if (drone_alerts_.size() >= 32) {
		drone_alerts_.erase(drone_alerts_.begin());
	}
	DroneAlert a;
	a.x = x;
	a.y = y;
	a.kind = kind;
	a.serial = ++drone_alert_serial_;
	drone_alerts_.push_back(a);
}

// Seconds of flight for a trip from where the drone is to (x, y) and home: the climb, both legs, the
// hover (auto-investigate), the descent onto the pad and the reserve.
float Game::drone_trip_s(const DroneState &d, Vec2 home, float x, float y, bool hover) const {
	const float climb = (d.flying() ? std::max(0.0f, DRONE_ALT - d.z) : DRONE_ALT) / DRONE_CLIMB;
	return (dist(d.x, d.y, x, y) + dist(x, y, home.x, home.y)) / DRONE_SPEED + climb + DRONE_ALT / DRONE_CLIMB + DRONE_RESERVE_S +
			(hover ? DRONE_HOVER_S : 0.0f);
}

// An idle (or just reported) drone with auto-investigate takes the nearest alert it can reach and
// come back from with its battery.
void Game::drone_takes_alerts(Structure &s) {
	DroneState &d = s.drone;
	if (!d.auto_investigate || (!d.flying() && d.battery < DRONE_MIN_CHARGE)) {
		return;
	}
	// Recalled: stays on the pad until full, then only takes alerts raised after the recall.
	if (d.recalled && (d.flying() || d.battery < 1.0f)) {
		return;
	}
	const Vec2 home = s.center();
	const float flight_s = d.battery * DRONE_ENDURANCE_S;
	int best = -1;
	float best_d = 1e30f;
	for (size_t i = 0; i < drone_alerts_.size(); ++i) {
		const DroneAlert &a = drone_alerts_[i];
		if (a.taken || (a.kind == 2 && !d.auto_radar) || (d.recalled && a.serial <= d.recall_serial)) {
			continue;
		}
		const float out = dist(d.x, d.y, a.x, a.y);
		if (out >= best_d || drone_trip_s(d, home, a.x, a.y, true) > flight_s) {
			continue;
		}
		best = static_cast<int>(i);
		best_d = out;
	}
	if (best < 0) {
		return;
	}
	drone_alerts_[static_cast<size_t>(best)].taken = true;
	d.recalled = false;
	d.tx = drone_alerts_[static_cast<size_t>(best)].x;
	d.ty = drone_alerts_[static_cast<size_t>(best)].y;
	d.hover = DRONE_HOVER_S;
	d.state = DroneMode::Outbound;
}

bool Game::can_drone_investigate(CellPos station, float x, float y, std::string *reason) const {
	auto fail = [&](const char *r) {
		if (reason) {
			*reason = r;
		}
		return false;
	};
	if (game_over) {
		return fail("ERR_GAME_OVER");
	}
	if (!in_bounds(station)) {
		return fail("ERR_NO_DRONE");
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(station))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::DroneStation) {
		return fail("ERR_NO_DRONE");
	}
	const Structure &s = structures[static_cast<size_t>(si)];
	const DroneState &d = s.drone;
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	if (!(x >= 0.0f && y >= 0.0f && x < mw && y < mh)) { // NaN fails too
		return fail("ERR_OUT_OF_RANGE");
	}
	if (!d.flying() && d.battery < DRONE_MIN_CHARGE) {
		return fail("ERR_NOT_CHARGED");
	}
	if (drone_trip_s(d, s.center(), x, y, false) > d.battery * DRONE_ENDURANCE_S) {
		return fail("ERR_OUT_OF_RANGE");
	}
	if (reason) {
		reason->clear();
	}
	return true;
}

bool Game::drone_investigate(CellPos station, float x, float y, std::string *reason) {
	if (!can_drone_investigate(station, x, y, reason)) {
		return false;
	}
	DroneState &d = structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(station))])].drone;
	d.tx = x;
	d.ty = y;
	d.hover = DRONE_HOVER_S;
	d.state = DroneMode::Outbound;
	d.recalled = false;
	return true;
}

bool Game::drone_recall(CellPos station) {
	if (!in_bounds(station)) {
		return false;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(station))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::DroneStation) {
		return false;
	}
	DroneState &d = structures[static_cast<size_t>(si)].drone;
	if (!d.flying()) {
		return false;
	}
	d.state = DroneMode::Returning;
	d.recalled = true;
	d.recall_serial = drone_alert_serial_;
	return true;
}

bool Game::set_drone_auto(CellPos station, bool on) {
	if (!in_bounds(station)) {
		return false;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(station))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::DroneStation) {
		return false;
	}
	DroneState &d = structures[static_cast<size_t>(si)].drone;
	if (on && !d.auto_investigate) {
		d.recalled = false; // switching auto back on is a fresh go-ahead
	}
	d.auto_investigate = on;
	return true;
}

bool Game::set_drone_auto_radar(CellPos station, bool on) {
	if (!in_bounds(station)) {
		return false;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell_index(station))];
	if (si < 0 || structures[static_cast<size_t>(si)].kind != Kind::DroneStation) {
		return false;
	}
	structures[static_cast<size_t>(si)].drone.auto_radar = on;
	return true;
}

// drone_report(station_cell, x, y, count): count = rounded walkers in its IR disc (0 = nothing), plus
// a "drone" contact. The spot counts as handled for DRONE_HANDLED_S.
void Game::drone_report(Structure &s) {
	DroneState &d = s.drone;
	int n = 0, roam = 0;
	const float r2 = DRONE_VIS * DRONE_VIS;
	// Smoke: a walker in dense smoke is not seen by the drone camera, unless it has gone thermal.
	const bool smoky = smoke_.any() && smoke_.near(d.x, d.y, DRONE_VIS) && !research_done(Research::DroneThermal);
	auto check = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		const float dx = horde.x[k] - d.x, dy = horde.y[k] - d.y;
		if (horde.alive[k] && dx * dx + dy * dy <= r2 && !(smoky && smoke_.point_depth(horde.x[k], horde.y[k]) >= SMOKE_BLOCK)) {
			++n;
			roam += horde.roam[k] ? 1 : 0;
		}
	};
	if (horde_query_cheaper(DRONE_VIS)) {
		horde.query(d.x, d.y, DRONE_VIS, check);
	} else {
		for (size_t k = 0; k < horde.capacity(); ++k) {
			check(static_cast<int>(k));
		}
	}
	GameEvent e;
	e.type = GameEvent::DroneReport;
	e.cell = s.cell();
	e.f = d.x;
	e.g = d.y;
	e.a = count_estimate(n);
	events.push_back(e);
	add_contact(ContactSource::Drone, d.x, d.y, n, roam > 0);
	if (drone_handled_.size() >= 16) {
		drone_handled_.erase(drone_handled_.begin());
	}
	drone_handled_.push_back(DroneHandled{ d.tx, d.ty, 0.0f });
}

void Game::update_drones(float dt) {
	for (size_t i = 0; i < drone_handled_.size();) {
		drone_handled_[i].age += dt;
		if (drone_handled_[i].age > DRONE_HANDLED_S) {
			drone_handled_.erase(drone_handled_.begin() + static_cast<std::ptrdiff_t>(i));
		} else {
			++i;
		}
	}
	for (Structure &s : structures) {
		if (s.kind != Kind::DroneStation) {
			continue;
		}
		DroneState &d = s.drone;
		const Vec2 home = s.center();
		if (!d.flying()) {
			d.x = home.x;
			d.y = home.y;
			d.z = 0.0f;
			if (d.battery < 1.0f) {
				d.state = DroneMode::Charging;
				if (s.powered) {
					d.battery = std::min(1.0f, d.battery + dt / DRONE_RECHARGE_S);
				}
			}
			if (d.battery >= 1.0f) {
				d.state = DroneMode::Docked;
			}
			if (!drone_alerts_.empty()) {
				drone_takes_alerts(s);
			}
			if (!d.flying()) {
				continue;
			}
		}
		d.battery = std::max(0.0f, d.battery - dt / DRONE_ENDURANCE_S);
		// Turns home when what is left only just covers the way back (and the descent). Cut short on
		// station, it still reports what it saw.
		if (d.state != DroneMode::Returning) {
			const float need = dist(d.x, d.y, home.x, home.y) / DRONE_SPEED + DRONE_RESERVE_S + d.z / DRONE_CLIMB;
			if (d.battery * DRONE_ENDURANCE_S <= need) {
				if (d.state == DroneMode::OnStation) {
					drone_report(s);
				}
				d.state = DroneMode::Returning;
			}
		}
		const bool back = d.state == DroneMode::Returning;
		const float gx = back ? home.x : d.tx, gy = back ? home.y : d.ty;
		const float dd = dist(d.x, d.y, gx, gy);
		// Climb to cruise height first near the pad, then fly level; descend only over the pad.
		const float want_z = back && dd < 1.0f ? 0.0f : DRONE_ALT;
		d.z = d.z < want_z ? std::min(want_z, d.z + DRONE_CLIMB * dt) : std::max(want_z, d.z - DRONE_CLIMB * dt);
		if (dd > 1e-3f && d.z > 5.0f) {
			const float st = std::min(dd, DRONE_SPEED * dt);
			d.x += (gx - d.x) / dd * st;
			d.y += (gy - d.y) / dd * st;
			d.yaw = yaw_of(gx - d.x, gy - d.y);
		}
		const float left = dist(d.x, d.y, gx, gy);
		switch (d.state) {
			case DroneMode::Outbound:
				if (left < 1.0f) {
					d.state = DroneMode::OnStation;
				}
				break;
			case DroneMode::OnStation:
				d.hover -= dt;
				if (d.hover <= 0.0f) {
					drone_report(s);
					d.state = DroneMode::Returning;
					drone_takes_alerts(s); // the next alert, straight from here
				}
				break;
			case DroneMode::Returning:
				if (left < 1.0f && d.z <= 0.0f) {
					d.x = home.x;
					d.y = home.y;
					d.z = 0.0f;
					d.state = d.battery < 1.0f ? DroneMode::Charging : DroneMode::Docked;
				}
				break;
			default:
				break;
		}
		// Walkers under a flying drone look up and drift toward it (they cannot reach it).
		if (d.flying() && d.z > 5.0f) {
			const float r2 = DRONE_LURE_RADIUS * DRONE_LURE_RADIUS;
			auto lure = [&](int j) {
				const size_t k = static_cast<size_t>(j);
				if (!horde.alive[k] || horde.trench[k] >= 0) {
					return; // trapped in a trench: stays down there
				}
				const float dx = d.x - horde.x[k], dy = d.y - horde.y[k];
				const float q = dx * dx + dy * dy;
				if (q > r2 || q < 1.0f) {
					return;
				}
				const float l = std::sqrt(q);
				const float nx = horde.x[k] + dx / l * DRONE_LURE_SPEED * dt, ny = horde.y[k] + dy / l * DRONE_LURE_SPEED * dt;
				const int gxc = static_cast<int>(nx / CELL), gyc = static_cast<int>(ny / CELL);
				if (terrain.in_bounds(gxc, gyc) && !is_blocked(gyc * terrain.w + gxc)) {
					horde.x[k] = nx;
					horde.y[k] = ny;
				}
			};
			if (horde_query_cheaper(DRONE_LURE_RADIUS)) {
				horde.query(d.x, d.y, DRONE_LURE_RADIUS, lure);
			} else {
				for (size_t k = 0; k < horde.capacity(); ++k) {
					lure(static_cast<int>(k));
				}
			}
		}
	}
}

// ---------------------------------------------------------------- radar

int Game::radar_towers() const {
	int n = 0;
	for (const Structure &s : structures) {
		n += s.kind == Kind::RadarTower ? 1 : 0;
	}
	return n;
}

// The dish turns once per RADAR_SWEEP_S (clockwise seen from above); a walker group in range is
// reported when the dish passes its bearing. Groups come from the last contact scan (at most
// CONTACT_SCAN_S old), so the sweep itself costs a few bearings per substep.
void Game::update_radar(float dt) {
	bool auto_radar = false;
	bool any = false;
	for (const Structure &o : structures) {
		auto_radar = auto_radar || (o.kind == Kind::DroneStation && o.drone.auto_radar);
		any = any || (o.kind == Kind::RadarTower && o.powered);
	}
	for (const Vehicle &v : vehicles_) {
		any = any || v.post.stage == PostStage::Up;
	}
	if (!any) {
		return;
	}
	auto turn_dish = [&](Vec2 c, float range, float sweep_s, float &dish, float &sweep) {
		const float r2 = range * range;
		const float turn = 2.0f * PI / sweep_s * dt;
		const float from = dish;
		dish = wrap_angle(dish - turn);
		sweep = std::fmod(sweep + dt, sweep_s);
		// Passed this substep: the bearing lies in (dish, from], measured clockwise from `from`.
		auto passed = [&](float dx, float dy) {
			float off = wrap_angle(from - yaw_of(dx, dy));
			if (off < 0.0f) {
				off += 2.0f * PI;
			}
			return off < turn;
		};
		for (const Cluster &g : groups_) {
			const float dx = g.x - c.x, dy = g.y - c.y;
			if (dx * dx + dy * dy > r2 || !passed(dx, dy)) {
				continue;
			}
			add_contact(ContactSource::Radar, g.x, g.y, g.count, g.roaming > 0);
			if (auto_radar) {
				add_drone_alert(g.x, g.y, 2);
			}
		}
		// A radar contact the dish passes with no group left there goes (a group killed or gone).
		contacts_.erase(std::remove_if(contacts_.begin(), contacts_.end(),
								[&](const Contact &k) {
									if (k.source != ContactSource::Radar || k.age <= 0.0f) {
										return false;
									}
									const float dx = k.x - c.x, dy = k.y - c.y;
									return dx * dx + dy * dy <= r2 && passed(dx, dy) && !walkers_near(k.x, k.y, CONTACT_GONE_M);
								}),
				contacts_.end());
	};
	for (Structure &s : structures) {
		if (s.kind == Kind::RadarTower && s.powered) {
			// Building levels: each tower has its own range and sweep time.
			turn_dish(s.center(), radar_range(s), RADAR_LEVEL_SWEEP_S[std::clamp(s.level, 0, BUILDING_LEVEL_MAX)], s.dish, s.sweep);
		}
	}
	for (Vehicle &v : vehicles_) {
		if (v.post.stage == PostStage::Up) {
			turn_dish(Vec2{ v.x, v.y }, outpost_radar_range(), OUTPOST_SWEEP_S, v.post.dish, v.post.sweep);
		}
	}
}

// ---------------------------------------------------------------- aerostat

void Game::deliver_aerostat() {
	aerostat_ = AerostatState();
	aerostat_.present = true;
	aerostat_.x = aerostat_.tx = troop_.landing.x;
	aerostat_.y = aerostat_.ty = troop_.landing.y;
	aerostat_.yaw = troop_.landing_yaw;
	GameEvent e;
	e.type = GameEvent::AerostatArrived;
	events.push_back(e);
}

void Game::debug_spawn_aerostat(float x, float y) {
	const SupplyFlight keep = troop_;
	troop_.landing = Vec2{ clampf(x, 0.5f, static_cast<float>(terrain.w) * CELL - 0.5f), clampf(y, 0.5f, static_cast<float>(terrain.h) * CELL - 0.5f) };
	troop_.landing_yaw = 0.0f;
	deliver_aerostat();
	troop_ = keep;
}

bool Game::move_aerostat(float x, float y) {
	if (!aerostat_.present || game_over) {
		return false;
	}
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	if (!(x >= 0.0f && y >= 0.0f && x <= mw && y <= mh)) { // NaN fails too
		return false;
	}
	aerostat_.tx = x;
	aerostat_.ty = y;
	if (aerostat_.state != 0) {
		aerostat_.state = 1;
	}
	return true;
}

void Game::update_aerostat(float dt) {
	AerostatState &a = aerostat_;
	if (!a.present) {
		return;
	}
	if (a.state == 0) {
		if (a.inflate < 1.0f) {
			a.inflate = std::min(1.0f, a.inflate + dt / AEROSTAT_INFLATE_S);
			return;
		}
		a.z = std::min(AEROSTAT_ALT, a.z + AEROSTAT_CLIMB * dt);
		if (a.z < AEROSTAT_ALT) {
			return;
		}
		a.state = 2;
	}
	const float dd = dist(a.x, a.y, a.tx, a.ty);
	if (dd < 0.5f) {
		a.state = 2;
		return;
	}
	a.state = 1;
	const float st = std::min(dd, AEROSTAT_SPEED * dt);
	a.x += (a.tx - a.x) / dd * st;
	a.y += (a.ty - a.y) / dd * st;
	const float want = yaw_of(a.tx - a.x, a.ty - a.y);
	const float off = wrap_angle(want - a.yaw), turn = AEROSTAT_YAW_RATE * dt;
	a.yaw = std::fabs(off) <= turn ? want : wrap_angle(a.yaw + (off > 0.0f ? turn : -turn));
}

// ---------------------------------------------------------------- minefields

// Rectangle from..to (any order, any int): false with ERR_TOO_LARGE past MINE_RECT_MAX a side,
// ERR_OFF_MAP when nothing of it is on the map; else clipped to the map.
bool Game::mine_rect(CellPos from, CellPos to, int &x0, int &y0, int &x1, int &y1, std::string &reason) const {
	const int64_t ax = std::min<int64_t>(from.x, to.x), bx = std::max<int64_t>(from.x, to.x);
	const int64_t ay = std::min<int64_t>(from.y, to.y), by = std::max<int64_t>(from.y, to.y);
	if (bx - ax + 1 > MINE_RECT_MAX || by - ay + 1 > MINE_RECT_MAX) {
		reason = "ERR_TOO_LARGE";
		return false;
	}
	const int64_t cx0 = std::max<int64_t>(ax, 0), cy0 = std::max<int64_t>(ay, 0);
	const int64_t cx1 = std::min<int64_t>(bx, terrain.w - 1), cy1 = std::min<int64_t>(by, terrain.h - 1);
	if (cx0 > cx1 || cy0 > cy1) {
		reason = "ERR_OFF_MAP";
		return false;
	}
	x0 = static_cast<int>(cx0);
	y0 = static_cast<int>(cy0);
	x1 = static_cast<int>(cx1);
	y1 = static_cast<int>(cy1);
	return true;
}

bool Game::dead_near_rect(int x0, int y0, int x1, int y1) const {
	const float lx = static_cast<float>(x0) * CELL, ly = static_cast<float>(y0) * CELL;
	const float hx = static_cast<float>(x1 + 1) * CELL, hy = static_cast<float>(y1 + 1) * CELL;
	const float r2 = MINE_DEAD_RADIUS * MINE_DEAD_RADIUS;
	bool near = false;
	auto check = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (near || !horde.alive[k]) {
			return;
		}
		const float dx = std::max(0.0f, std::max(lx - horde.x[k], horde.x[k] - hx));
		const float dy = std::max(0.0f, std::max(ly - horde.y[k], horde.y[k] - hy));
		near = dx * dx + dy * dy < r2;
	};
	const float cx = (lx + hx) * 0.5f, cy = (ly + hy) * 0.5f;
	const float rad = dist(lx, ly, hx, hy) * 0.5f + MINE_DEAD_RADIUS;
	if (horde_query_cheaper(rad)) {
		horde.query(cx, cy, rad, check);
	} else {
		for (size_t k = 0; k < horde.capacity() && !near; ++k) {
			check(static_cast<int>(k));
		}
	}
	return near;
}

MineCheck Game::can_place_mines(CellPos from, CellPos to) const {
	MineCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (!research_done(Research::Minefields)) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(static_cast<int>(Research::Minefields)).id;
		return r;
	}
	int x0, y0, x1, y1;
	if (!mine_rect(from, to, x0, y0, x1, y1, r.reason)) {
		return r;
	}
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const int i = y * terrain.w + x;
			// Hull fix round: not on the cells in front of a garage / hangar door (vehicles avoid own mines).
			r.count += cell_buildable({ x, y }) && !terrain.bridge[static_cast<size_t>(i)] && !bay_exit_cell(i) ? 1 : 0;
		}
	}
	r.cost = r.count * MINE_COST;
	if (r.count == 0) {
		r.reason = "ERR_NOT_BUILDABLE";
		return r;
	}
	if (dead_near_rect(x0, y0, x1, y1)) {
		r.reason = "ERR_DEAD_NEARBY";
		return r;
	}
	if (r.cost > materials) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.ok = true;
	return r;
}

int Game::place_mines(CellPos from, CellPos to) {
	const MineCheck c = can_place_mines(from, to);
	if (!c.ok) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	mine_rect(from, to, x0, y0, x1, y1, reason);
	int laid = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const size_t i = static_cast<size_t>(y * terrain.w + x);
			if (cell_buildable({ x, y }) && !terrain.bridge[i] && !bay_exit_cell(static_cast<int>(i))) {
				mines_[i] = 1;
				++laid;
			}
		}
	}
	mines_armed_ += laid;
	materials -= laid * MINE_COST;
	++mines_version_;
	++mines_route_ver_;
	return laid;
}

MineCheck Game::can_rearm_mines(CellPos from, CellPos to) const {
	MineCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (!research_done(Research::Minefields)) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(static_cast<int>(Research::Minefields)).id;
		return r;
	}
	int x0, y0, x1, y1;
	if (!mine_rect(from, to, x0, y0, x1, y1, r.reason)) {
		return r;
	}
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			r.count += mines_[static_cast<size_t>(y * terrain.w + x)] == 2 ? 1 : 0;
		}
	}
	r.cost = r.count * MINE_COST;
	if (r.count == 0) {
		r.reason = "ERR_NO_SPENT_MINES";
		return r;
	}
	if (dead_near_rect(x0, y0, x1, y1)) {
		r.reason = "ERR_DEAD_NEARBY";
		return r;
	}
	if (r.cost > materials) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.ok = true;
	return r;
}

int Game::rearm_mines(CellPos from, CellPos to) {
	const MineCheck c = can_rearm_mines(from, to);
	if (!c.ok) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	mine_rect(from, to, x0, y0, x1, y1, reason);
	int n = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			uint8_t &m = mines_[static_cast<size_t>(y * terrain.w + x)];
			if (m == 2) {
				m = 1;
				++n;
			}
		}
	}
	mines_armed_ += n;
	mines_spent_ -= n;
	materials -= n * MINE_COST;
	++mines_version_;
	++mines_route_ver_;
	return n;
}

int Game::clear_mines(CellPos from, CellPos to) {
	if (game_over) {
		return 0;
	}
	int x0, y0, x1, y1;
	std::string reason;
	if (!mine_rect(from, to, x0, y0, x1, y1, reason)) {
		return 0;
	}
	int n = 0, refund = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			uint8_t &m = mines_[static_cast<size_t>(y * terrain.w + x)];
			if (m == 1) {
				--mines_armed_;
				refund += MINE_COST / 2;
			} else if (m == 2) {
				--mines_spent_;
			} else {
				continue;
			}
			m = 0;
			++n;
		}
	}
	if (n > 0) {
		++mines_version_;
		++mines_route_ver_;
		add_materials_capped(refund);
	}
	return n;
}

void Game::update_mines(float dt) {
	(void)dt;
	if (mines_armed_ <= 0) {
		return;
	}
	const int w = terrain.w, h = terrain.h;
	for (size_t i = 0; i < horde.capacity(); ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		const int gx = static_cast<int>(horde.x[i] / CELL), gy = static_cast<int>(horde.y[i] / CELL);
		if (gx < 0 || gy < 0 || gx >= w || gy >= h) {
			continue;
		}
		const int c = gy * w + gx;
		if (mines_[static_cast<size_t>(c)] == 1) {
			detonate(c);
			if (game_over || mines_armed_ <= 0) {
				return;
			}
		}
	}
}

// One blast at (px, py) (mines, air support bombs): walkers within kill_r die, within hurt_r they take
// hurt_dmg (falling off linearly to 0 at hurt_r when `falloff`); soldiers on the ground the same (lost
// within kill_r), survivors outside within kill_r die (`death_key`); own structures with a footprint cell
// centre within struct_r take struct_dmg once. Counts the kills (add_kills) and returns them.
int Game::walker_blast(float px, float py, float kill_r, float hurt_r, float hurt_dmg, bool falloff) {
	const float span = std::max(1e-3f, hurt_r - kill_r);
	auto hurt_at = [&](float d) { return falloff ? hurt_dmg * clampf(1.0f - (d - kill_r) / span, 0.0f, 1.0f) : hurt_dmg; };
	plant_shock(px, py);
	int kills = 0;
	const float kr2 = kill_r * kill_r, hr2 = hurt_r * hurt_r;
	auto hit = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		if (!horde.alive[k]) {
			return;
		}
		const float dx = horde.x[k] - px, dy = horde.y[k] - py;
		const float q = dx * dx + dy * dy;
		if (q > hr2) {
			return;
		}
		if (q <= kr2) {
			horde.hp[k] = 0.0f;
		} else {
			horde.hp[k] -= hurt_at(std::sqrt(q));
		}
		if (horde.hp[k] <= 0.0f) {
			horde.kill(j);
			++kills;
		}
	};
	if (horde_query_cheaper(hurt_r)) {
		horde.query(px, py, hurt_r, hit);
	} else {
		for (size_t k = 0; k < horde.capacity(); ++k) {
			hit(static_cast<int>(k));
		}
	}
	add_kills(kills);
	return kills;
}

int Game::blast_damage(float px, float py, float kill_r, float hurt_r, float hurt_dmg, bool falloff, float struct_r, float struct_dmg,
		const char *death_key) {
	const Vec2 p{ px, py };
	const float span = std::max(1e-3f, hurt_r - kill_r);
	auto hurt_at = [&](float d) { return falloff ? hurt_dmg * clampf(1.0f - (d - kill_r) / span, 0.0f, 1.0f) : hurt_dmg; };
	const int kills = walker_blast(px, py, kill_r, hurt_r, hurt_dmg, falloff);
	const CellPos cc{ static_cast<int>(clampf(p.x / CELL, 0.0f, static_cast<float>(terrain.w - 1))),
		static_cast<int>(clampf(p.y / CELL, 0.0f, static_cast<float>(terrain.h - 1))) };
	// Own people: soldiers on the ground within hurt_r (lost within kill_r), survivors outside within
	// kill_r die (they route around armed mines, so a mine death is rare).
	for (Squad &q : squads_) {
		for (size_t k = q.soldiers.size(); k-- > 0;) {
			Soldier &so = q.soldiers[k];
			if (so.inside || so.on_cell >= 0) {
				continue;
			}
			const float d = dist(so.x, so.y, p.x, p.y);
			if (d > hurt_r) {
				continue;
			}
			so.hp -= d <= kill_r ? so.hp : hurt_at(d);
			if (so.hp <= 0.0f) {
				lose_soldier(q, k);
			}
		}
	}
	squads_.erase(std::remove_if(squads_.begin(), squads_.end(), [](const Squad &q) { return q.soldiers.empty(); }), squads_.end());
	for (size_t i = 0; i < survivors.size();) {
		const Survivor &sv = survivors[i];
		if (sv.inside || dist(sv.x, sv.y, p.x, p.y) > kill_r) {
			++i;
			continue;
		}
		GameEvent e;
		e.type = GameEvent::SurvivorDied;
		e.name = sv.name;
		e.key = death_key;
		e.cell = cc;
		events.push_back(e);
		grief_ = std::max(-40.0f, grief_ + MORALE_PER_DEATH);
		death_days_.push_back(clock.day);
		survivors.erase(survivors.begin() + static_cast<std::ptrdiff_t>(i));
		jobs_dirty_ = true;
		++survivors_version;
	}
	// Own structures with a footprint cell centre within struct_r (each hit once).
	thread_local std::vector<int> hit_structs;
	hit_structs.clear();
	const int rc = static_cast<int>(std::ceil(struct_r / CELL)) + 1;
	for (int oy = -rc; oy <= rc; ++oy) {
		for (int ox = -rc; ox <= rc; ++ox) {
			const CellPos c{ cc.x + ox, cc.y + oy };
			if (!in_bounds(c)) {
				continue;
			}
			const Vec2 q = cell_center(c.x, c.y);
			if (dist(q.x, q.y, p.x, p.y) > struct_r + 1e-3f) {
				continue;
			}
			const int32_t si = struct_at[static_cast<size_t>(cell_index(c))];
			if (si >= 0 && std::find(hit_structs.begin(), hit_structs.end(), si) == hit_structs.end()) {
				hit_structs.push_back(si);
			}
		}
	}
	for (const int si : hit_structs) {
		if (structures[static_cast<size_t>(si)].alive()) {
			damage_structure(si, struct_dmg);
			if (game_over) {
				break;
			}
		}
	}
	return kills;
}

void Game::detonate(int cell) {
	mines_[static_cast<size_t>(cell)] = 2;
	--mines_armed_;
	++mines_spent_;
	++mines_version_;
	const CellPos cc{ cell % terrain.w, cell / terrain.w };
	const Vec2 p = cell_center(cc.x, cc.y);
	// The dead: killed within MINE_KILL_R, MINE_HURT_DMG within MINE_HURT_R; own people and structures too.
	const int kills = blast_damage(p.x, p.y, MINE_KILL_R, MINE_HURT_R, MINE_HURT_DMG, false, MINE_STRUCT_R, MINE_STRUCT_DMG, "DEATH_MINE");
	// Walkers left around the blast (for the contact estimate).
	int around = kills;
	auto count_near = [&](int j) {
		const size_t k = static_cast<size_t>(j);
		around += horde.alive[k] && dist(horde.x[k], horde.y[k], p.x, p.y) < CONTACT_CLUSTER_M ? 1 : 0;
	};
	if (horde_query_cheaper(CONTACT_CLUSTER_M)) {
		horde.query(p.x, p.y, CONTACT_CLUSTER_M, count_near);
	} else {
		for (size_t k = 0; k < horde.capacity(); ++k) {
			count_near(static_cast<int>(k));
		}
	}
	MineBlast b;
	b.x = p.x;
	b.y = p.y;
	blasts_.push_back(b);
	mine_noise_ = 1.0f;
	GameEvent e;
	e.type = GameEvent::MineBlast;
	e.cell = cc;
	e.a = kills;
	events.push_back(e);
	add_contact(ContactSource::Mine, p.x, p.y, std::max(1, around));
	// One drone alert per cluster of blasts (MINE_ALERT_MERGE_S / _M).
	if (!(last_blast_t_ < MINE_ALERT_MERGE_S && dist(last_blast_.x, last_blast_.y, p.x, p.y) < MINE_ALERT_MERGE_M)) {
		add_drone_alert(p.x, p.y, 1);
		last_blast_ = p;
		last_blast_t_ = 0.0f;
	}
}

// ---------------------------------------------------------------- roaming horde

void Game::detect_dawn() {
	roam_time_ = clock.day >= ROAM_FIRST_DAY ? detect_rng_.range(ROAM_FROM_MIN, ROAM_TO_MIN) : -1.0f;
}

void Game::detect_dusk() {
	if (!any_roam_) {
		return;
	}
	const Vec2 base = cp_center();
	for (size_t i = 0; i < horde.capacity(); ++i) {
		// A group held at a decoy stays there (the decoy pulls harder than the base); it joins at the
		// next dusk if it is still close then.
		if (horde.alive[i] && horde.roam[i] && !roam_[horde.roam[i] - 1].lure_id && !roam_[horde.roam[i] - 1].site &&
				dist(horde.x[i], horde.y[i], base.x, base.y) <= ROAM_JOIN_RADIUS) {
			horde.roam[i] = 0; // joins the siege (flow field)
		}
	}
}

int Game::roaming_walkers() const {
	int n = 0;
	if (!any_roam_) {
		return 0;
	}
	for (size_t i = 0; i < horde.capacity(); ++i) {
		n += horde.alive[i] && horde.roam[i] ? 1 : 0;
	}
	return n;
}

int Game::debug_spawn_roaming(int n) {
	const int before = horde.alive_count;
	spawn_roaming(std::max(1, std::min(n, 2000)));
	return horde.alive_count - before;
}

bool Game::spawn_roaming(int n) {
	int slot = -1;
	for (int g = 0; g < ROAM_SLOTS; ++g) {
		if (!roam_[g].active) {
			slot = g;
			break;
		}
	}
	if (slot < 0) {
		return false;
	}
	if (n <= 0) {
		return true;
	}
	if (flow.empty()) {
		rebuild_flow();
	}
	const Vec2 base = cp_center();
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	auto open_at = [&](float x, float y) {
		const int gx = static_cast<int>(x / CELL), gy = static_cast<int>(y / CELL);
		if (x < 0.0f || y < 0.0f || !terrain.in_bounds(gx, gy)) {
			return false;
		}
		const int ci = terrain.idx(gx, gy);
		return !is_blocked(ci) && flow.reachable(ci);
	};
	// Entry point on a random map edge.
	Vec2 start;
	bool found = false;
	for (int tries = 0; tries < 40 && !found; ++tries) {
		const int side = detect_rng_.range_i(0, 3);
		const float t = detect_rng_.range(0.05f, 0.95f);
		const float m = 6.0f;
		start = side == 0 ? Vec2{ t * mw, m } : (side == 1 ? Vec2{ t * mw, mh - m } : (side == 2 ? Vec2{ m, t * mh } : Vec2{ mw - m, t * mh }));
		found = open_at(start.x, start.y);
	}
	if (!found) {
		return true;
	}
	RoamGroup &g = roam_[slot];
	g = RoamGroup();
	g.active = true;
	g.fresh = true;
	g.serial = ++roam_serial_;
	for (int k = 0; k < ROAM_WAYPOINTS; ++k) {
		for (int tries = 0; tries < 30; ++tries) {
			const Vec2 w{ detect_rng_.range(0.1f, 0.9f) * mw, detect_rng_.range(0.1f, 0.9f) * mh };
			if (open_at(w.x, w.y) && dist(w.x, w.y, base.x, base.y) > 50.0f) {
				g.waypoints.push_back(w);
				break;
			}
		}
	}
	if (g.waypoints.empty()) {
		g.waypoints.push_back(Vec2{ mw - start.x, mh - start.y });
	}
	if (plant_.on) { // a running coal plant is heard all over the map: they pass by it first
		g.waypoints[0] = terrain.plant.yard();
	}
	for (int i = 0; i < n; ++i) {
		Vec2 p = start;
		for (int tries = 0; tries < 12; ++tries) {
			const float a = detect_rng_.range(0.0f, 2.0f * PI), r = detect_rng_.range(0.0f, HORDE_GROUP_RADIUS);
			const Vec2 q{ clampf(start.x + std::cos(a) * r, 0.5f, mw - 0.5f), clampf(start.y + std::sin(a) * r, 0.5f, mh - 0.5f) };
			if (open_at(q.x, q.y)) {
				p = q;
				break;
			}
		}
		const int idx = horde.spawn(p.x, p.y, detect_rng_.range(0.85f, 1.15f), static_cast<uint32_t>(detect_rng_.next()));
		horde.roam[static_cast<size_t>(idx)] = static_cast<uint8_t>(slot + 1);
	}
	any_roam_ = true;
	return true;
}

void Game::update_roaming(float dt) {
	// Today's roaming horde. Every slot in use (roaming groups, lure groups): it waits until one frees
	// up that day instead of being skipped.
	const int before = horde.alive_count;
	if (hordes_on() && roam_time_ >= 0.0f && !clock.is_night() && clock.minutes >= roam_time_ &&
			spawn_roaming(std::min(ROAM_MAX, ROAM_BASE + ROAM_PER_DAY * clock.day))) {
		roam_time_ = -1.0f;
		if (horde.alive_count > before) {
			GameEvent e;
			e.type = GameEvent::RoamingHordeSpawned;
			events.push_back(e);
		}
	}
	if (!any_roam_) {
		return;
	}
	bool any = false;
	for (RoamGroup &g : roam_) {
		if (!g.active) {
			continue;
		}
		if (g.fresh) {
			g.fresh = false;
			any = true;
			continue;
		}
		if (g.n == 0) {
			g = RoamGroup(); // nobody left on the route
			continue;
		}
		any = true;
		if (g.lure_id || g.site) { // held at a lure (game_air.cpp): no waypoints until it goes quiet
			g.sx = g.sy = 0.0f;
			g.n = 0;
			continue;
		}
		const float cx = g.sx / static_cast<float>(g.n), cy = g.sy / static_cast<float>(g.n);
		g.wp_t += dt;
		const Vec2 &w = g.waypoints[g.wp];
		const float d = dist(cx, cy, w.x, w.y);
		// Next waypoint when there, or when stuck (far longer than the walk should take).
		if (d < ROAM_ARRIVE_M || g.wp_t > 1200.0f) {
			g.wp_t = 0.0f;
			if (++g.wp >= g.waypoints.size()) {
				roam_route(g, cx, cy); // keeps wandering (no new RNG per substep, only per lap)
			}
		}
		g.sx = g.sy = 0.0f;
		g.n = 0;
	}
	any_roam_ = any;
}

// A fresh lap of ROAM_WAYPOINTS random waypoints, each on open, reachable ground more than 50 m from the
// base (the group's own spot (cx, cy) when none is found).
void Game::roam_route(RoamGroup &g, float cx, float cy) {
	const Vec2 base = cp_center();
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	g.waypoints.clear();
	for (int k = 0; k < ROAM_WAYPOINTS; ++k) {
		const Vec2 p{ detect_rng_.range(0.1f, 0.9f) * mw, detect_rng_.range(0.1f, 0.9f) * mh };
		const int gx = static_cast<int>(p.x / CELL), gy = static_cast<int>(p.y / CELL);
		if (terrain.in_bounds(gx, gy) && !is_blocked(terrain.idx(gx, gy)) && flow.reachable(terrain.idx(gx, gy)) &&
				dist(p.x, p.y, base.x, base.y) > 50.0f) {
			g.waypoints.push_back(p);
		}
	}
	if (g.waypoints.empty()) {
		g.waypoints.push_back(Vec2{ cx, cy });
	}
	g.wp = 0;
	g.wp_t = 0.0f;
}

} // namespace dp
