// Step 3f: vehicles outside the fort. Garages / heavy hangars (bays, repair), vehicle requisitions
// delivered by road convoy, crews, grid A* routing, orders (move / patrol / sortie / guard / return /
// load / unload), weapons, fuel, headlights, the dead biting vehicles, crushing, wrecks. Contract:
// docs/ARCHITECTURE.md "Step 3f contract: vehicles outside the fort and roads".
#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace dp {

namespace {

constexpr int REQ_VEHICLE_FIRST = 3; // requisition kinds 3..9 (game_defence.cpp REQS)
constexpr float SQRT2 = 1.41421356f;

const VehicleInfo VEH[VEH_KINDS] = {
	// id, name, class, CP, crew, HP, armour, off-road, road, weapon, hit, noise move / idle, fuel/h, research,
	// hull length, turret rate, hull turn rate, crushes, width (playtest: > GATE_CLEARANCE_M needs a vehicle gate),
	// beam. Length / beam = the render models (dp_world_render.cpp VEH_LEN / VEH_WID): the hull capsule.
	{ "patrol_4x4", "Patrol", 0, 90, 2, 400.0f, 0.2f, 7.0f, 13.0f, 0, 0.35f, 25.0f, 8.0f, 2.0f, static_cast<int>(Research::MotorPool), 4.6f,
			150.0f * DEG, 120.0f * DEG, false, 1.9f, 2.0f },
	{ "mrap", "MRAP", 1, 160, 3, 900.0f, 0.5f, 5.0f, 11.0f, 0, 0.45f, 30.0f, 10.0f, 4.0f, static_cast<int>(Research::MotorPool), 5.6f,
			120.0f * DEG, 90.0f * DEG, false, 2.0f, 2.4f },
	{ "apc", "APC", 1, 220, 3, 1300.0f, 0.6f, 5.0f, 12.0f, 1, 0.0f, 35.0f, 12.0f, 4.0f, static_cast<int>(Research::MotorPool), 6.6f,
			60.0f * DEG, 80.0f * DEG, true, 2.9f, 2.8f },
	{ "mbt", "Tank", 2, 400, 4, 4000.0f, 0.9f, 4.0f, 8.0f, 2, 0.0f, 55.0f, 18.0f, 12.0f, static_cast<int>(Research::HeavyArmour), 7.4f,
			40.0f * DEG, 50.0f * DEG, true, 3.7f, 3.5f },
	{ "mlrs", "MLRS", 2, 350, 3, 600.0f, 0.3f, 5.0f, 12.0f, WEAPON_ROCKETS, 0.0f, 35.0f, 12.0f, 6.0f, static_cast<int>(Research::Mlrs), 7.6f,
			25.0f * DEG, 60.0f * DEG, false, 2.9f, 2.7f },
	{ "fuel_tanker", "Tanker", 1, 60, 1, 300.0f, 0.0f, 5.0f, 11.0f, WEAPON_NONE, 0.0f, 30.0f, 10.0f, 4.0f, static_cast<int>(Research::FuelRuns), 7.0f,
			60.0f * DEG, 80.0f * DEG, false, 2.0f, 2.4f },
	// Its machine gun is part of the unfolded post (no gun on the road).
	{ "outpost_kit", "Outpost", 1, 100, 5, 300.0f, 0.0f, 5.0f, 11.0f, 0, 0.3f, 30.0f, 10.0f, 4.0f, static_cast<int>(Research::OutpostKit), 7.0f,
			120.0f * DEG, 80.0f * DEG, false, 2.0f, 2.4f },
};

float weapon_range(int w) {
	switch (w) {
		case 1:
			return CANNON_RANGE;
		case 2:
			return TANK_RANGE;
		default:
			return HMG_RANGE;
	}
}

float turn_toward(float cur, float want, float max_step) {
	const float d = wrap_angle(want - cur);
	return std::fabs(d) <= max_step ? want : wrap_angle(cur + (d > 0.0f ? max_step : -max_step));
}

} // namespace

const VehicleInfo &vehicle_info(VehicleKind k) {
	const int i = static_cast<int>(k);
	return VEH[i >= 0 && i < VEH_KINDS ? i : 0];
}

HullCapsule vehicle_hull(VehicleKind k, float x, float y, float yaw) {
	const VehicleInfo &vi = vehicle_info(k);
	HullCapsule c;
	c.r = vi.beam * 0.5f;
	const float h = std::max(0.0f, vi.length * 0.5f - c.r);
	const Vec2 f = yaw_dir(yaw);
	c.ax = x + f.x * h;
	c.ay = y + f.y * h;
	c.bx = x - f.x * h;
	c.by = y - f.y * h;
	return c;
}

namespace {

// Closest points of segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection 5.1.9), 2D.
float seg_seg_dist(float p1x, float p1y, float q1x, float q1y, float p2x, float p2y, float q2x, float q2y, float &c1x, float &c1y, float &c2x,
		float &c2y) {
	const float d1x = q1x - p1x, d1y = q1y - p1y, d2x = q2x - p2x, d2y = q2y - p2y;
	const float rx = p1x - p2x, ry = p1y - p2y;
	const float a = d1x * d1x + d1y * d1y, e = d2x * d2x + d2y * d2y, f = d2x * rx + d2y * ry;
	constexpr float EPS = 1e-8f;
	float s = 0.0f, t = 0.0f;
	if (a <= EPS && e <= EPS) {
		s = t = 0.0f;
	} else if (a <= EPS) {
		t = clampf(f / e, 0.0f, 1.0f);
	} else {
		const float c = d1x * rx + d1y * ry;
		if (e <= EPS) {
			s = clampf(-c / a, 0.0f, 1.0f);
		} else {
			const float b = d1x * d2x + d1y * d2y;
			const float den = a * e - b * b;
			s = den > EPS ? clampf((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
			t = (b * s + f) / e;
			if (t < 0.0f) {
				t = 0.0f;
				s = clampf(-c / a, 0.0f, 1.0f);
			} else if (t > 1.0f) {
				t = 1.0f;
				s = clampf((b - c) / a, 0.0f, 1.0f);
			}
		}
	}
	c1x = p1x + d1x * s;
	c1y = p1y + d1y * s;
	c2x = p2x + d2x * t;
	c2y = p2y + d2y * t;
	return std::hypot(c2x - c1x, c2y - c1y);
}

} // namespace

float hull_clearance(const HullCapsule &a, const HullCapsule &b, float *nx, float *ny) {
	float c1x, c1y, c2x, c2y;
	const float d = seg_seg_dist(a.ax, a.ay, a.bx, a.by, b.ax, b.ay, b.bx, b.by, c1x, c1y, c2x, c2y);
	if (nx && ny) {
		if (d > 1e-4f) {
			*nx = (c2x - c1x) / d;
			*ny = (c2y - c1y) / d;
		} else { // segments cross: apart along the centres (else along x)
			const float cx = (b.ax + b.bx - a.ax - a.bx) * 0.5f, cy = (b.ay + b.by - a.ay - a.by) * 0.5f;
			const float cl = std::hypot(cx, cy);
			*nx = cl > 1e-4f ? cx / cl : 1.0f;
			*ny = cl > 1e-4f ? cy / cl : 0.0f;
		}
	}
	return d - a.r - b.r;
}

float hull_point_clearance(const HullCapsule &c, float px, float py, float *nx, float *ny) {
	const float dx = c.bx - c.ax, dy = c.by - c.ay;
	const float l2 = dx * dx + dy * dy;
	const float t = l2 > 1e-8f ? clampf(((px - c.ax) * dx + (py - c.ay) * dy) / l2, 0.0f, 1.0f) : 0.0f;
	const float qx = px - (c.ax + dx * t), qy = py - (c.ay + dy * t);
	const float d = std::sqrt(qx * qx + qy * qy);
	if (nx && ny) {
		*nx = d > 1e-4f ? qx / d : 1.0f;
		*ny = d > 1e-4f ? qy / d : 0.0f;
	}
	return d - c.r;
}

bool veh_wide(VehicleKind k) { return vehicle_info(k).width > GATE_CLEARANCE_M; }

int vehicle_kind_from_id(const std::string &id) {
	for (int i = 0; i < VEH_KINDS; ++i) {
		if (id == VEH[i].id) {
			return i;
		}
	}
	return -1;
}

const char *veh_order_name(VehOrder o) {
	switch (o) {
		case VehOrder::Move:
			return "move";
		case VehOrder::Patrol:
			return "patrol";
		case VehOrder::Sortie:
			return "sortie";
		case VehOrder::Guard:
			return "guard";
		case VehOrder::Load:
			return "load";
		case VehOrder::FuelRun:
			return "fuel_run";
		case VehOrder::Deploy:
			return "deploy";
		default:
			return "return";
	}
}

const char *veh_state_name(VehState s) {
	switch (s) {
		case VehState::Driving:
			return "driving";
		case VehState::Engaging:
			return "engaging";
		case VehState::Loading:
			return "loading";
		case VehState::Destroyed:
			return "destroyed";
		case VehState::Inbound:
			return "inbound";
		default:
			return "parked";
	}
}

// ---------------------------------------------------------------- setup

void Game::reset_vehicles() {
	vehicle_rng_ = Rng(seed * 0x9E6C63D0676A9A99ull + 404u);
	roads_.assign(static_cast<size_t>(terrain.w * terrain.h), 0);
	++roads_version_;
	road_cells_ = 0;
	vehicles_.clear();
	next_vehicle_id_ = 1;
	for (int &n : vehicle_numbers_) {
		n = 0;
	}
	wreck_noise_ = tank_gun_noise_ = 0.0f;
	veh_static_ok_ = veh_comp_ok_ = false; // new terrain; the version counters may repeat
	astar_runs_ = 0;
	// Convoy entry: the map-edge road cell nearest the post (fallback: the nearest passable edge cell),
	// on ground that connects to the post (not across a river without a bridge).
	const Vec2 c = cp_center();
	float best_road = 1e30f, best_any = 1e30f;
	Vec2 road_at_edge{ -1.0f, -1.0f }, any_at_edge{ c.x, 0.5f * CELL };
	const int W = terrain.w, H = terrain.h;
	const Vec2 park = post_parking_point();
	const int park_cell = nearest_veh_cell(park.x, park.y, -1, 3);
	ensure_vehicle_grid();
	const int32_t home_comp = park_cell >= 0 ? veh_comp_[0][static_cast<size_t>(park_cell)] : -1;
	auto consider = [&](int x, int y) {
		const int ci = y * W + x;
		if (veh_cell_cost(ci, -1) < 0.0f || (home_comp >= 0 && veh_comp_[0][static_cast<size_t>(ci)] != home_comp)) {
			return;
		}
		const Vec2 p = cell_center(x, y);
		const float d = (p.x - c.x) * (p.x - c.x) + (p.y - c.y) * (p.y - c.y);
		if (road_at(ci) > 0 && d < best_road) {
			best_road = d;
			road_at_edge = p;
		}
		if (d < best_any) {
			best_any = d;
			any_at_edge = p;
		}
	};
	for (int x = 0; x < W; ++x) {
		consider(x, 0);
		consider(x, H - 1);
	}
	for (int y = 1; y < H - 1; ++y) {
		consider(0, y);
		consider(W - 1, y);
	}
	convoy_entry_ = best_road < 1e29f ? road_at_edge : any_at_edge;
}

Vec2 Game::convoy_entry() const { return convoy_entry_; }

// ---------------------------------------------------------------- queries

const Vehicle *Game::vehicle(int id) const {
	for (const Vehicle &v : vehicles_) {
		if (v.id == id) {
			return &v;
		}
	}
	return nullptr;
}

Vehicle *Game::vehicle_mut(int id) {
	for (Vehicle &v : vehicles_) {
		if (v.id == id) {
			return &v;
		}
	}
	return nullptr;
}

int Game::vehicle_count() const {
	int n = 0;
	for (const Vehicle &v : vehicles_) {
		n += v.alive() && !v.inbound ? 1 : 0;
	}
	return n;
}

int Game::vehicles_out() const {
	int n = 0;
	for (const Vehicle &v : vehicles_) {
		if (!v.alive() || v.inbound || v.in_bay) {
			continue;
		}
		const int cx = std::max(0, std::min(terrain.w - 1, static_cast<int>(v.x / CELL)));
		const int cy = std::max(0, std::min(terrain.h - 1, static_cast<int>(v.y / CELL)));
		n += base_side(cy * terrain.w + cx) ? 0 : 1;
	}
	return n;
}

std::vector<std::string> Game::convoy_queue() const {
	std::vector<std::string> out;
	for (const Vehicle &v : vehicles_) {
		if (v.inbound && v.alive()) {
			out.emplace_back(vehicle_info(v.kind).id);
		}
	}
	return out;
}

int Game::vehicle_crew() const {
	int n = 0;
	for (const Vehicle &v : vehicles_) {
		n += v.alive() && !v.inbound ? static_cast<int>(v.crew.size()) : 0;
	}
	return n;
}

// ---------------------------------------------------------------- bays

bool Game::bay_fits(const Structure &s, VehicleKind k) const {
	if (s.kind == Kind::HeavyHangar) {
		return true;
	}
	return s.kind == Kind::Garage && vehicle_info(k).cls < 2;
}

// Bays sit side by side across the door side; vehicles park nose out (facing the doors).
Vec2 Game::bay_point(const Structure &s, int bay, float *yaw) const {
	const int q = (s.rotation / 2) % 4; // door: 0 north, 1 east, 2 south, 3 west
	const float x0 = static_cast<float>(s.x) * CELL, y0 = static_cast<float>(s.y) * CELL;
	const float w = static_cast<float>(s.w) * CELL, h = static_cast<float>(s.h) * CELL;
	const float f = (static_cast<float>(bay) + 0.5f) / static_cast<float>(VEH_BAYS);
	if (yaw) {
		*yaw = rotation_to_yaw(q * 2);
	}
	if (q % 2 == 0) {
		return Vec2{ x0 + w * f, y0 + h * 0.5f };
	}
	return Vec2{ x0 + w * 0.5f, y0 + h * f };
}

Vec2 Game::apron_point(const Structure &s, int bay) const {
	float yaw = 0.0f;
	const Vec2 p = bay_point(s, bay < 0 ? 0 : bay, &yaw);
	const Vec2 d = yaw_dir(yaw);
	const int q = (s.rotation / 2) % 4;
	const float depth = static_cast<float>(q % 2 == 0 ? s.h : s.w) * CELL;
	const float out = depth * 0.5f + 3.0f; // the middle of the second cell out from the door
	// Playtest: clamped onto the map (a building by the south / east edge; it has no exit there anyway).
	const float mw = static_cast<float>(terrain.w) * CELL - 0.5f, mh = static_cast<float>(terrain.h) * CELL - 0.5f;
	return Vec2{ clampf(p.x + d.x * out, 0.5f, mw), clampf(p.y + d.y * out, 0.5f, mh) };
}

Vec2 Game::apron_park_point(const Structure &s, int bay) const {
	float yaw = 0.0f;
	bay_point(s, 0, &yaw);
	const Vec2 d = yaw_dir(yaw), ap = apron_point(s, bay);
	const float mw = static_cast<float>(terrain.w) * CELL - 0.5f, mh = static_cast<float>(terrain.h) * CELL - 0.5f;
	return Vec2{ clampf(ap.x + d.x * 6.0f, 0.5f, mw), clampf(ap.y + d.y * 6.0f, 0.5f, mh) };
}

// Playtest: the cell `d` cells out in front of the door at the bay's lateral position, -1 off the map.
static int bay_front_cell(const Structure &s, int bay, int d, int W, int H) {
	const int q = (s.rotation / 2) % 4; // door: 0 north, 1 east, 2 south, 3 west
	const float f = (static_cast<float>(bay < 0 ? 0 : bay) + 0.5f) / static_cast<float>(VEH_BAYS);
	int x = 0, y = 0;
	if (q % 2 == 0) {
		x = s.x + static_cast<int>(std::floor(static_cast<float>(s.w) * f));
		y = q == 0 ? s.y - d : s.y + s.h - 1 + d;
	} else {
		y = s.y + static_cast<int>(std::floor(static_cast<float>(s.h) * f));
		x = q == 1 ? s.x + s.w - 1 + d : s.x - d;
	}
	return x >= 0 && y >= 0 && x < W && y < H ? y * W + x : -1;
}

int Game::bay_apron_cell(const Structure &s, int bay) const { return bay_front_cell(s, bay, 2, terrain.w, terrain.h); }

bool Game::bay_exit_cell(int cell) const {
	if (cell < 0) {
		return false;
	}
	for (const Structure &s : structures) {
		if (s.kind != Kind::Garage && s.kind != Kind::HeavyHangar) {
			continue;
		}
		for (int b = 0; b < VEH_BAYS; ++b) {
			if (bay_front_cell(s, b, 1, terrain.w, terrain.h) == cell || bay_front_cell(s, b, 2, terrain.w, terrain.h) == cell) {
				return true;
			}
		}
	}
	return false;
}

int Game::bay_building_at(float x, float y) const {
	if (!(x >= 0.0f && y >= 0.0f && x < static_cast<float>(terrain.w) * CELL && y < static_cast<float>(terrain.h) * CELL)) {
		return -1;
	}
	const int32_t si = struct_at[static_cast<size_t>(static_cast<int>(y / CELL) * terrain.w + static_cast<int>(x / CELL))];
	if (si < 0) {
		return -1;
	}
	const Kind k = structures[static_cast<size_t>(si)].kind;
	return k == Kind::Garage || k == Kind::HeavyHangar ? si : -1;
}

int Game::nearest_bay(const Structure &s, float x, float y) const {
	int best = 0;
	float best_d = 1e30f;
	for (int b = 0; b < VEH_BAYS; ++b) {
		const Vec2 p = bay_point(s, b);
		const float d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
		if (d < best_d) {
			best_d = d;
			best = b;
		}
	}
	return best;
}

// Bay fix: a vehicle standing inside a garage / hangar footprint without being parked in its bay (pushed
// there, or a new order came on its way in) used to get no route at all (its cell and every neighbour are
// building): unreachable, losing condition on the "apron", the bays still held. Now it drives straight out
// like one in its bay.
Vec2 Game::veh_route_start(const Vehicle &v, int *first) const {
	if (first) {
		*first = -1;
	}
	int si = -1, bay = -1;
	if (v.in_bay && v.home >= 0 && v.home < static_cast<int>(structures.size()) && structures[static_cast<size_t>(v.home)].alive()) {
		si = v.home;
		bay = v.bay;
	} else {
		si = bay_building_at(v.x, v.y);
		if (si >= 0) {
			bay = si == v.home && v.bay >= 0 ? v.bay : nearest_bay(structures[static_cast<size_t>(si)], v.x, v.y);
		}
	}
	if (si < 0) {
		return Vec2{ v.x, v.y };
	}
	const Structure &s = structures[static_cast<size_t>(si)];
	const int ac = bay_apron_cell(s, bay);
	if (ac >= 0 && veh_cell_cost(ac, -1, veh_wide(v.kind)) >= 0.0f) {
		if (first) {
			*first = ac;
		}
		return cell_center(ac % terrain.w, ac / terrain.w);
	}
	return apron_point(s, bay);
}

bool Game::vehicle_exit_ok(const Structure &s) const {
	ensure_vehicle_grid();
	const Vec2 park = post_parking_point();
	const int park_cell = nearest_veh_cell(park.x, park.y, -1, 3);
	const int32_t post_comp = park_cell >= 0 ? veh_comp_[0][static_cast<size_t>(park_cell)] : -1;
	const int32_t edge_comp = veh_comp_near(convoy_entry_.x, convoy_entry_.y);
	for (int b = 0; b < VEH_BAYS; ++b) {
		const int c1 = bay_front_cell(s, b, 1, terrain.w, terrain.h), c2 = bay_front_cell(s, b, 2, terrain.w, terrain.h);
		if (c1 < 0 || c2 < 0 || veh_cost_[0][static_cast<size_t>(c1)] < 0.0f || veh_cost_[0][static_cast<size_t>(c2)] < 0.0f) {
			return false; // straight out of the door: two drivable cells (a wall one cell away is no exit)
		}
		const int32_t comp = veh_comp_[0][static_cast<size_t>(c2)];
		if (comp != post_comp && comp != edge_comp) {
			return false; // a walled pocket: no way to the post or the map edge
		}
	}
	return true;
}

bool Game::bay_reachable(Vec2 from, const Structure &s, int bay, bool wide) const {
	const int ac = bay_apron_cell(s, bay);
	if (ac < 0) {
		return false;
	}
	const int32_t a = veh_comp_near(from.x, from.y, wide);
	return a >= 0 && veh_comp_[wide ? 1 : 0][static_cast<size_t>(ac)] == a;
}

int Game::bay_vehicle(int structure, int bay) const {
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && v.home == structure && v.bay == bay) {
			return v.id;
		}
	}
	return 0;
}

float Game::bay_repair(int structure, int bay) const {
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && v.home == structure && v.bay == bay && v.in_bay) {
			return v.hp_max > 0.0f ? clampf(v.hp / v.hp_max, 0.0f, 1.0f) : 0.0f;
		}
	}
	return -1.0f;
}

std::vector<int> Game::apron_vehicles(int structure) const {
	std::vector<int> out;
	for (const Vehicle &v : vehicles_) {
		if (v.alive() && v.home == structure && v.on_apron && !v.in_bay) {
			out.push_back(v.id);
		}
	}
	return out;
}

// Playtest: only bays whose apron the vehicle can drive to (an unreachable bay is skipped for another
// one). Light / medium: garages (M) first; hangar (L) bays only when no M bay is free and no heavy
// vehicle still needs one. No reachable bay: the apron of a reachable building, else by the post.
void Game::vehicle_pick_bay(Vehicle &v) {
	auto taken = [&](int si, int bay) {
		for (const Vehicle &o : vehicles_) {
			if (o.id != v.id && o.alive() && o.home == si && o.bay == bay) {
				return true;
			}
		}
		return false;
	};
	const bool wide = veh_wide(v.kind);
	const Vec2 from = veh_route_start(v); // bay fix: from inside a garage / hangar, its apron
	const bool in_own_bay = v.in_bay && v.home >= 0;
	if (v.home >= 0 && v.home < static_cast<int>(structures.size()) && v.bay >= 0 && bay_fits(structures[static_cast<size_t>(v.home)], v.kind) &&
			!taken(v.home, v.bay) && (in_own_bay || bay_reachable(from, structures[static_cast<size_t>(v.home)], v.bay, wide))) {
		return;
	}
	v.home = -1;
	v.bay = -1;
	int apron_home = -1;
	// L bays a light / medium vehicle may take: free hangar bays beyond those heavy vehicles still need.
	int spare_l = 0;
	if (vehicle_info(v.kind).cls < 2) {
		int free_l = 0, heavy_need = 0;
		for (size_t i = 0; i < structures.size(); ++i) {
			if (structures[i].kind == Kind::HeavyHangar) {
				for (int b = 0; b < VEH_BAYS; ++b) {
					free_l += taken(static_cast<int>(i), b) ? 0 : 1;
				}
			}
		}
		for (const Vehicle &o : vehicles_) {
			const bool has_l = o.home >= 0 && o.bay >= 0 && o.home < static_cast<int>(structures.size()) &&
					structures[static_cast<size_t>(o.home)].kind == Kind::HeavyHangar;
			heavy_need += o.id != v.id && o.alive() && vehicle_info(o.kind).cls == 2 && !has_l ? 1 : 0;
		}
		spare_l = free_l - heavy_need;
	}
	// Light / medium: garages first, then hangars (keep the big bays for tanks); heavy: hangars only.
	for (int pass = 0; pass < 2 && v.bay < 0; ++pass) {
		const Kind want = pass == 0 ? Kind::Garage : Kind::HeavyHangar;
		for (size_t i = 0; i < structures.size() && v.bay < 0; ++i) {
			const Structure &s = structures[i];
			if (s.kind != want || !bay_fits(s, v.kind)) {
				continue;
			}
			bool any_reach = false;
			for (int b = 0; b < VEH_BAYS; ++b) {
				if (!bay_reachable(from, s, b, wide)) {
					continue;
				}
				any_reach = true;
				if (!taken(static_cast<int>(i), b) && (want == Kind::Garage || vehicle_info(v.kind).cls == 2 || spare_l > 0)) {
					v.home = static_cast<int>(i);
					v.bay = b;
					break;
				}
			}
			if (any_reach && apron_home < 0) {
				apron_home = static_cast<int>(i);
			}
		}
	}
	if (v.bay < 0 && vehicle_info(v.kind).cls == 2) {
		// Playtest 2026-12-20: a 4x4 / MRAP / APC that took a hangar bay while no tank needed it kept it,
		// so the next tank stood on the apron for good. A tank now claims such a bay; the lighter vehicle
		// drives out and picks again (a garage bay, or the apron / the post).
		for (Vehicle &o : vehicles_) {
			if (o.id == v.id || !o.alive() || vehicle_info(o.kind).cls == 2 || o.home < 0 || o.bay < 0 ||
					o.home >= static_cast<int>(structures.size())) {
				continue;
			}
			if (o.in_bay && o.order != VehOrder::Return) {
				continue; // standing in the bay on another order (an APC waiting to load): it would stay put with no home
			}
			const Structure &h = structures[static_cast<size_t>(o.home)];
			if (h.kind != Kind::HeavyHangar || !bay_fits(h, v.kind) || !bay_reachable(from, h, o.bay, wide)) {
				continue;
			}
			v.home = o.home;
			v.bay = o.bay;
			o.home = -1;
			o.bay = -1;
			if (o.order == VehOrder::Return) {
				// Parked in that bay or on its way there: re-route now (out of the hangar first).
				o.has_goal = false;
				o.arrived = false;
				o.in_bay = false;
				o.on_apron = false;
				// No second "return" done when it re-parks. A convoy still inbound keeps done_sent false:
				// vehicle_parked must still clear `inbound`, drop its requisition and send VehicleArrived.
				o.done_sent = o.done_sent || !o.inbound;
			}
			break;
		}
	}
	if (v.bay < 0) {
		v.home = apron_home; // no free bay: parks on the apron in front (or by the post: -1)
	}
}

// ---------------------------------------------------------------- terrain and routing

float Game::slope_tan(int cell) const {
	const int x = cell % terrain.w, y = cell / terrain.w;
	const float h00 = terrain.corner(x, y), h10 = terrain.corner(x + 1, y), h01 = terrain.corner(x, y + 1), h11 = terrain.corner(x + 1, y + 1);
	const float gx = ((h10 + h11) - (h00 + h01)) / (2.0f * CELL), gy = ((h01 + h11) - (h00 + h10)) / (2.0f * CELL);
	return std::sqrt(gx * gx + gy * gy);
}

// Playtest: gates by clearance. A normal gate (2 m) passes narrow vehicles only; a vehicle gate passes
// narrow vehicles on all 3 cells and wide ones (APC, tank) through its middle cell only, so they line up
// with the opening instead of clipping the wall beside it.
static float gate_cell_cost(const Structure &s, int cell, int W, bool wide) {
	if (s.kind == Kind::Gate) {
		return wide ? -1.0f : 1.0f / ROAD_SPEED;
	}
	if (wide) {
		const int mx = s.x + s.w / 2, my = s.y + s.h / 2;
		if (cell != my * W + mx) {
			return -1.0f;
		}
	}
	return 1.0f / ROAD_SPEED;
}

float Game::veh_cell_cost(int cell, int own, bool wide) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return -1.0f;
	}
	const size_t i = static_cast<size_t>(cell);
	const int32_t si = struct_at[i];
	if (si >= 0) {
		const Structure &s = structures[static_cast<size_t>(si)];
		if (is_gate(s.kind)) {
			return gate_cell_cost(s, cell, terrain.w, wide); // own gates open as the vehicle passes
		}
		if (s.kind == Kind::Airstrip) {
			return 1.0f / ROAD_SPEED; // air wing: driven over like a road
		}
		return si == own ? 1.0f : -1.0f; // its own building (the bay)
	}
	if (!mines_.empty() && mines_[i] == 1) {
		return -1.0f; // own armed mines are avoided
	}
	if (!trench_.empty() && trench_[i] == 2) {
		return -1.0f; // a dug trench: no vehicle crosses it (filled with the dead or not)
	}
	const bool bridge = !terrain.bridge.empty() && terrain.bridge[i];
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water) {
		return bridge ? 1.0f / ROAD_SPEED : -1.0f;
	}
	if (t == Terrain::House) {
		return -1.0f;
	}
	static const float max_tan = std::tan(VEH_MAX_SLOPE_DEG * DEG);
	if (!bridge && slope_tan(cell) > max_tan) {
		return -1.0f;
	}
	const int road = road_at(cell);
	if (road == ROAD_ROAD) {
		return 1.0f / ROAD_SPEED;
	}
	if (road == ROAD_PATH) {
		return 1.0f / PATH_SPEED;
	}
	switch (t) {
		case Terrain::Sand:
			return 1.0f / SAND_SPEED;
		case Terrain::Forest:
			return 1.0f / FOREST_SPEED;
		default:
			return 1.0f;
	}
}

float Game::veh_speed_factor(const Vehicle &v, int cell) const {
	const VehicleInfo &vi = vehicle_info(v.kind);
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return vi.speed_off;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell)];
	const int road = road_at(cell);
	if (road == ROAD_ROAD || (si >= 0 && (is_gate(structures[static_cast<size_t>(si)].kind) || structures[static_cast<size_t>(si)].kind == Kind::Airstrip))) {
		return vi.speed_road;
	}
	if (road == ROAD_PATH) {
		return std::min(vi.speed_road, vi.speed_off * PATH_SPEED);
	}
	if (si >= 0) {
		return vi.speed_off * 0.4f; // inside its own building: crawl into the bay
	}
	switch (terrain.cells[static_cast<size_t>(cell)]) {
		case Terrain::Sand:
			return vi.speed_off * SAND_SPEED;
		case Terrain::Forest:
			return vi.speed_off * (v.kind == VehicleKind::Mbt ? TANK_FOREST_SPEED : FOREST_SPEED);
		default:
			return vi.speed_off;
	}
}

void Game::ensure_vehicle_grid() const {
	const int W = terrain.w, H = terrain.h;
	const size_t n = static_cast<size_t>(W * H);
	if (!veh_static_ok_ || veh_static_.size() != n || veh_static_roads_ != roads_version_ || veh_static_trees_ != trees_version) {
		veh_static_.resize(n);
		static const float max_tan = std::tan(VEH_MAX_SLOPE_DEG * DEG);
		for (size_t i = 0; i < n; ++i) {
			const int cell = static_cast<int>(i);
			const bool bridge = !terrain.bridge.empty() && terrain.bridge[i];
			const Terrain t = terrain.cells[i];
			float c = 1.0f;
			if (t == Terrain::Water) {
				c = bridge ? 1.0f / ROAD_SPEED : -1.0f;
			} else if (t == Terrain::House || (!bridge && slope_tan(cell) > max_tan)) {
				c = -1.0f;
			} else {
				const int road = road_at(cell);
				if (road == ROAD_ROAD) {
					c = 1.0f / ROAD_SPEED;
				} else if (road == ROAD_PATH) {
					c = 1.0f / PATH_SPEED;
				} else if (t == Terrain::Sand) {
					c = 1.0f / SAND_SPEED;
				} else if (t == Terrain::Forest) {
					c = 1.0f / FOREST_SPEED;
				}
			}
			veh_static_[i] = c;
		}
		veh_static_ok_ = true;
		veh_static_roads_ = roads_version_;
		veh_static_trees_ = trees_version;
		veh_comp_ok_ = false;
	}
	if (veh_comp_ok_ && veh_comp_[0].size() == n && veh_comp_struct_ == structures_version && veh_comp_mines_ == veh_block_ver()) {
		return;
	}
	// [0] narrow vehicles, [1] wide ones (normal gates closed to them, vehicle gates by the middle cell).
	bool any_gate = false;
	for (int g = 0; g < 2; ++g) {
		std::vector<float> &cost = veh_cost_[g];
		cost.resize(n);
		for (size_t i = 0; i < n; ++i) {
			const int32_t si = struct_at[i];
			if (si >= 0) {
				const Structure &s = structures[static_cast<size_t>(si)];
				const bool gate = is_gate(s.kind);
				any_gate = any_gate || gate;
				// Own gates open; the airstrip is driven over like a road.
				cost[i] = gate ? gate_cell_cost(s, static_cast<int>(i), W, g == 1) : (s.kind == Kind::Airstrip ? 1.0f / ROAD_SPEED : -1.0f);
			} else {
				// Own armed mines are avoided; dug trenches are closed to vehicles.
				cost[i] = (!mines_.empty() && mines_[i] == 1) || (!trench_.empty() && trench_[i] == 2) ? -1.0f : veh_static_[i];
			}
		}
		if (g == 1 && !any_gate) {
			veh_comp_[1] = veh_comp_[0]; // no gates at all: both grids are the same
			break;
		}
		std::vector<int32_t> &comp = veh_comp_[g];
		comp.assign(n, -1);
		veh_comp_queue_.clear();
		int32_t label = 0;
		for (size_t s0 = 0; s0 < n; ++s0) {
			if (comp[s0] >= 0 || cost[s0] < 0.0f) {
				continue;
			}
			comp[s0] = label;
			veh_comp_queue_.push_back(static_cast<int32_t>(s0));
			while (!veh_comp_queue_.empty()) {
				const int32_t c = veh_comp_queue_.back();
				veh_comp_queue_.pop_back();
				const int cx = c % W, cy = c / W;
				const int32_t nb[4] = { cx > 0 ? c - 1 : -1, cx + 1 < W ? c + 1 : -1, cy > 0 ? c - W : -1, cy + 1 < H ? c + W : -1 };
				for (const int32_t m : nb) {
					if (m >= 0 && comp[static_cast<size_t>(m)] < 0 && cost[static_cast<size_t>(m)] >= 0.0f) {
						comp[static_cast<size_t>(m)] = label;
						veh_comp_queue_.push_back(m);
					}
				}
			}
			++label;
		}
	}
	veh_comp_ok_ = true;
	veh_comp_struct_ = structures_version;
	veh_comp_mines_ = veh_block_ver();
}

int Game::nearest_veh_cell(float x, float y, int own, int radius, bool wide) const {
	const int cx = std::max(0, std::min(terrain.w - 1, static_cast<int>(x / CELL)));
	const int cy = std::max(0, std::min(terrain.h - 1, static_cast<int>(y / CELL)));
	int best = -1;
	int best_d = 0;
	for (int oy = -radius; oy <= radius; ++oy) {
		for (int ox = -radius; ox <= radius; ++ox) {
			const int gx = cx + ox, gy = cy + oy;
			if (!terrain.in_bounds(gx, gy) || veh_cell_cost(gy * terrain.w + gx, own, wide) < 0.0f) {
				continue;
			}
			const int d = ox * ox + oy * oy;
			if (best < 0 || d < best_d) {
				best = gy * terrain.w + gx;
				best_d = d;
			}
		}
	}
	return best;
}

int32_t Game::veh_comp_near(float x, float y, bool wide) const {
	ensure_vehicle_grid();
	const std::vector<int32_t> &veh_comp = veh_comp_[wide ? 1 : 0];
	const int W = terrain.w, H = terrain.h;
	const int cx = std::max(0, std::min(W - 1, static_cast<int>(x / CELL)));
	const int cy = std::max(0, std::min(H - 1, static_cast<int>(y / CELL)));
	if (veh_comp[static_cast<size_t>(cy * W + cx)] >= 0) {
		return veh_comp[static_cast<size_t>(cy * W + cx)];
	}
	for (int oy = -1; oy <= 1; ++oy) { // standing in its bay or a gateway being built: a drivable neighbour
		for (int ox = -1; ox <= 1; ++ox) {
			const int gx = cx + ox, gy = cy + oy;
			if (gx >= 0 && gy >= 0 && gx < W && gy < H && veh_comp[static_cast<size_t>(gy * W + gx)] >= 0) {
				return veh_comp[static_cast<size_t>(gy * W + gx)];
			}
		}
	}
	return -1;
}

bool Game::veh_reachable(Vec2 from, Vec2 to, bool wide) const {
	const int32_t a = veh_comp_near(from.x, from.y, wide);
	const int goal = nearest_veh_cell(to.x, to.y, -1, 3, wide);
	return a >= 0 && goal >= 0 && veh_comp_[wide ? 1 : 0][static_cast<size_t>(goal)] == a;
}

int Game::veh_nearest_reachable(float sx, float sy, float x, float y, bool wide) const {
	const int32_t comp = veh_comp_near(sx, sy, wide);
	if (comp < 0) {
		return -1;
	}
	const std::vector<int32_t> &veh_comp = veh_comp_[wide ? 1 : 0];
	const int W = terrain.w;
	int best = -1;
	float best_d = 0.0f;
	for (size_t i = 0; i < veh_comp.size(); ++i) {
		if (veh_comp[i] != comp) {
			continue;
		}
		const Vec2 p = cell_center(static_cast<int>(i) % W, static_cast<int>(i) / W);
		const float d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
		if (best < 0 || d < best_d) {
			best = static_cast<int>(i);
			best_d = d;
		}
	}
	return best;
}

Vec2 Game::post_parking_point() const {
	const Vec2 c = cp_center();
	return Vec2{ c.x, c.y + static_cast<float>(cp_idx_ >= 0 ? structures[static_cast<size_t>(cp_idx_)].h : 2) * CELL * 0.5f + 8.0f };
}

bool Game::veh_route(float sx, float sy, int goal, int own, std::vector<int32_t> &route, bool wide, const std::vector<int32_t> *avoid, bool tracked) const {
	route.clear();
	const int W = terrain.w, H = terrain.h;
	const size_t n = static_cast<size_t>(W * H);
	if (goal < 0 || goal >= W * H || veh_cell_cost(goal, own, wide) < 0.0f || !std::isfinite(sx) || !std::isfinite(sy)) {
		return false;
	}
	const std::vector<float> &veh_cost = veh_cost_[wide ? 1 : 0];
	const int scx = std::max(0, std::min(W - 1, static_cast<int>(sx / CELL)));
	const int scy = std::max(0, std::min(H - 1, static_cast<int>(sy / CELL)));
	const int start = scy * W + scx;
	if (start == goal) {
		return true;
	}
	ensure_vehicle_grid();
	{
		// Different 4-connected component from the start cell and all its neighbours: no route, no search.
		const std::vector<int32_t> &veh_comp = veh_comp_[wide ? 1 : 0];
		const int32_t gc = veh_comp[static_cast<size_t>(goal)];
		bool same = false;
		for (int oy = -1; oy <= 1 && !same; ++oy) {
			for (int ox = -1; ox <= 1 && !same; ++ox) {
				const int x = scx + ox, y = scy + oy;
				same = x >= 0 && y >= 0 && x < W && y < H && veh_comp[static_cast<size_t>(y * W + x)] == gc;
			}
		}
		if (!same) {
			return false;
		}
	}
	++astar_runs_;
	if (astar_g_.size() != n) {
		astar_g_.assign(n, 0.0f);
		astar_from_.assign(n, -1);
		astar_stamp_.assign(n, 0u);
		astar_gen_ = 0;
	}
	astar_gen_ += 2;
	if (astar_gen_ >= 0xFFFFFFF0u) {
		std::fill(astar_stamp_.begin(), astar_stamp_.end(), 0u);
		astar_gen_ = 2;
	}
	const uint32_t OPEN = astar_gen_, CLOSED = astar_gen_ + 1;
	// Playtest: cells around a blocking vehicle cost extra for this search (a way around it if there is one).
	uint32_t AVOID = 0;
	if (avoid && !avoid->empty()) {
		if (astar_avoid_.size() != n) {
			astar_avoid_.assign(n, 0u);
			astar_avoid_gen_ = 0;
		}
		if (++astar_avoid_gen_ == 0u) {
			std::fill(astar_avoid_.begin(), astar_avoid_.end(), 0u);
			astar_avoid_gen_ = 1;
		}
		AVOID = astar_avoid_gen_;
		for (const int32_t c : *avoid) {
			if (c >= 0 && static_cast<size_t>(c) < n) {
				astar_avoid_[static_cast<size_t>(c)] = AVOID;
			}
		}
	}
	const int gx = goal % W, gy = goal / W;
	// Octile distance at road cost, weighted by VEH_ASTAR_W: routes cost at most that much more than the
	// best one (roads are still taken), for far fewer cells searched on open ground.
	const float hmin = VEH_ASTAR_W / ROAD_SPEED;
	auto heur = [&](int c) {
		const int dx = std::abs(c % W - gx), dy = std::abs(c / W - gy);
		const int mn = std::min(dx, dy), mx = std::max(dx, dy);
		return (static_cast<float>(mx - mn) + SQRT2 * static_cast<float>(mn)) * hmin;
	};
	auto cmp = [](const AStarNode &a, const AStarNode &b) { return a.f > b.f; };
	astar_heap_.clear();
	astar_g_[static_cast<size_t>(start)] = 0.0f;
	astar_from_[static_cast<size_t>(start)] = -1;
	astar_stamp_[static_cast<size_t>(start)] = OPEN;
	astar_heap_.push_back({ heur(start), start });
	static const int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static const int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	bool found = false;
	while (!astar_heap_.empty()) {
		std::pop_heap(astar_heap_.begin(), astar_heap_.end(), cmp);
		const AStarNode cur = astar_heap_.back();
		astar_heap_.pop_back();
		const size_t ci = static_cast<size_t>(cur.cell);
		if (astar_stamp_[ci] == CLOSED) {
			continue;
		}
		astar_stamp_[ci] = CLOSED;
		if (cur.cell == goal) {
			found = true;
			break;
		}
		const int cx = cur.cell % W, cy = cur.cell / W;
		const float g0 = astar_g_[ci];
		for (int k = 0; k < 8; ++k) {
			const int nx = cx + DX[k], ny = cy + DY[k];
			if (nx < 0 || ny < 0 || nx >= W || ny >= H) {
				continue;
			}
			const int nc = ny * W + nx;
			if (astar_stamp_[static_cast<size_t>(nc)] == CLOSED) {
				continue;
			}
			float c = veh_cost[static_cast<size_t>(nc)];
			if (c < 0.0f) {
				continue;
			}
			if (tracked && c > 1.0f && terrain.cells[static_cast<size_t>(nc)] == Terrain::Forest) {
				c = 1.0f / TANK_FOREST_SPEED; // a tank goes through the trees, not round them
			}
			const bool diag = k >= 4;
			if (diag && (veh_cost[static_cast<size_t>(cy * W + nx)] < 0.0f || veh_cost[static_cast<size_t>(ny * W + cx)] < 0.0f)) {
				continue; // no corner cutting
			}
			if (AVOID != 0u && astar_avoid_[static_cast<size_t>(nc)] == AVOID && nc != goal) {
				c += VEH_AVOID_PENALTY;
			}
			const float g = g0 + c * (diag ? SQRT2 : 1.0f);
			const size_t ni = static_cast<size_t>(nc);
			if (astar_stamp_[ni] == OPEN && astar_g_[ni] <= g) {
				continue;
			}
			astar_stamp_[ni] = OPEN;
			astar_g_[ni] = g;
			astar_from_[ni] = cur.cell;
			astar_heap_.push_back({ g + heur(nc), nc });
			std::push_heap(astar_heap_.begin(), astar_heap_.end(), cmp);
		}
	}
	if (!found) {
		return false;
	}
	for (int c = goal; c != start && c >= 0; c = astar_from_[static_cast<size_t>(c)]) {
		route.push_back(c);
	}
	std::reverse(route.begin(), route.end());
	return true;
}

// Plans the route to (x, y). in_bay: the goal is a bay point (A* to its apron, then straight in).
// A vehicle in a bay first drives straight out to its apron.
bool Game::vehicle_set_goal(Vehicle &v, float x, float y, bool in_bay, const VehicleOrderCheck *planned, bool best_effort,
		const std::vector<int32_t> *avoid) {
	v.has_goal = true;
	v.gx = x;
	v.gy = y;
	v.goal_in_bay = in_bay;
	v.path.clear();
	v.path_i = 0;
	v.path_struct_ver = structures_version;
	v.path_mines_ver = veh_block_ver();
	v.stuck_t = 0.0f;
	v.stuck_ref = -1.0f; // playtest: the first sample of the new route is the reference (tries are kept)
	v.stuck_tries = 0;
	v.block_replans = 0; // SecPiet 3f: a new goal gets its own rounds (re-plans in vehicle_drive keep them)
	v.block_rounds = 0;
	v.arrived = false;
	const bool wide = veh_wide(v.kind);
	const bool home_ok = v.home >= 0 && v.home < static_cast<int>(structures.size()) && structures[static_cast<size_t>(v.home)].alive();
	if (v.in_bay && home_ok && in_bay && std::fabs(x - v.x) < 0.1f && std::fabs(y - v.y) < 0.1f) {
		return true; // already parked there
	}
	// In its bay (or anywhere inside a garage / hangar, bay fix): straight out of the doors to the apron cell
	// (2 cells out), then the route.
	int first = -1;
	const Vec2 st = veh_route_start(v, &first);
	const float sx = st.x, sy = st.y;
	if (first >= 0) {
		v.path.push_back(first);
	}
	int goal = -1;
	if (in_bay && home_ok) {
		// Playtest: the bay's own apron cell (straight in front of its door), not just any drivable cell near
		// the apron point (that could lie on the far side of a wall).
		goal = bay_apron_cell(structures[static_cast<size_t>(v.home)], v.bay);
		if (goal >= 0 && veh_cell_cost(goal, -1, wide) < 0.0f) {
			goal = -1;
		}
	} else {
		goal = nearest_veh_cell(x, y, -1, 3, wide);
	}
	std::vector<int32_t> route;
	bool ok = false;
	if (planned && !in_bay && planned->goal_cell == goal && !avoid) {
		route = planned->cells; // check_vehicle_order already searched this leg (same start, same goal)
		ok = true;
	} else {
		ok = goal >= 0 && veh_route(sx, sy, goal, -1, route, wide, avoid, v.kind == VehicleKind::Mbt);
	}
	v.unreachable = !ok;
	if (!ok && best_effort) {
		// Convoys and returns: drive as close as the roads allow (unreachable stays set: the UI flags it,
		// and a parked return tries again when structures or mines change).
		const int near = veh_nearest_reachable(sx, sy, x, y, wide);
		if (near >= 0 && veh_route(sx, sy, near, -1, route, wide, nullptr, v.kind == VehicleKind::Mbt)) {
			const Vec2 p = cell_center(near % terrain.w, near / terrain.w);
			v.gx = p.x;
			v.gy = p.y;
			v.goal_in_bay = false;
			v.path.insert(v.path.end(), route.begin(), route.end());
			return false;
		}
	}
	if (!ok) {
		v.path.clear();
		return false;
	}
	v.path.insert(v.path.end(), route.begin(), route.end());
	if (!in_bay && goal >= 0) {
		const int tc = static_cast<int>(y / CELL) * terrain.w + static_cast<int>(x / CELL);
		if (tc != goal) { // the point itself is not drivable: stop on the nearest drivable cell
			const Vec2 p = cell_center(goal % terrain.w, goal / terrain.w);
			v.gx = p.x;
			v.gy = p.y;
		}
	}
	return true;
}

// ---------------------------------------------------------------- requisitions and convoys

void Game::deliver_convoy(int req_kind) {
	const int k = req_kind - REQ_VEHICLE_FIRST;
	if (k < 0 || k >= VEH_KINDS) {
		return;
	}
	const int id = debug_spawn_vehicle(static_cast<VehicleKind>(k), convoy_entry_.x, convoy_entry_.y);
	Vehicle *v = vehicle_mut(id);
	v->inbound = true;
	v->req_kind = req_kind;
	v->state = VehState::Inbound;
	v->order = VehOrder::Return;
	v->arrived = false;
	v->done_sent = false;
	const Vec2 c = cp_center();
	v->yaw = yaw_of(c.x - v->x, c.y - v->y);
	vehicle_pick_bay(*v);
	float eta = 0.0f;
	const VehicleInfo &vi = vehicle_info(v->kind);
	if (v->home >= 0 && v->bay >= 0) {
		const Vec2 bp = bay_point(structures[static_cast<size_t>(v->home)], v->bay);
		vehicle_set_goal(*v, bp.x, bp.y, true, nullptr, true);
	} else {
		const Vec2 p = v->home >= 0 ? apron_park_point(structures[static_cast<size_t>(v->home)], v->id % VEH_BAYS) : post_parking_point();
		vehicle_set_goal(*v, p.x, p.y, false, nullptr, true);
	}
	stagger_convoys(*v); // playtest: convoys queue along the road behind each other
	if (!v->path.empty()) {
		eta = static_cast<float>(v->path.size()) * CELL * 1.1f / (vi.speed_road * 0.8f);
	} else {
		eta = std::hypot(c.x - v->x, c.y - v->y) / (vi.speed_road * 0.6f);
	}
	GameEvent e;
	e.type = GameEvent::RequisitionInbound;
	e.key = vi.id;
	e.f = eta;
	events.push_back(e);
}

// Playtest: a new convoy starts at the map edge; convoys already on their way that are still close to the
// edge move ahead along their own routes, so they drive in one behind the other CONVOY_SPACING_M apart
// instead of all on one spot.
void Game::stagger_convoys(Vehicle &fresh) {
	const Vec2 e{ fresh.x, fresh.y };
	std::vector<std::pair<float, Vehicle *>> near;
	for (Vehicle &o : vehicles_) {
		if (&o != &fresh && o.alive() && o.inbound) {
			const float d = std::hypot(o.x - e.x, o.y - e.y);
			if (d < CONVOY_SPACING_M * static_cast<float>(VEH_MAX)) {
				near.emplace_back(d, &o);
			}
		}
	}
	std::sort(near.begin(), near.end(), [](const std::pair<float, Vehicle *> &a, const std::pair<float, Vehicle *> &b) {
		return a.first < b.first || (a.first == b.first && a.second->id < b.second->id);
	});
	float need = CONVOY_SPACING_M;
	for (auto &nv : near) {
		Vehicle &o = *nv.second;
		float d = nv.first;
		for (size_t k = o.path_i; d < need && k < o.path.size(); ++k) {
			const Vec2 p = cell_center(o.path[k] % terrain.w, o.path[k] / terrain.w);
			o.x = p.x;
			o.y = p.y;
			o.path_i = k;
			d = std::hypot(p.x - e.x, p.y - e.y);
			if (k + 1 < o.path.size()) {
				const Vec2 q = cell_center(o.path[k + 1] % terrain.w, o.path[k + 1] / terrain.w);
				o.yaw = yaw_of(q.x - p.x, q.y - p.y);
			}
		}
		need = d + CONVOY_SPACING_M;
	}
}

int Game::debug_spawn_vehicle(VehicleKind k, float x, float y) {
	const VehicleInfo &vi = vehicle_info(k);
	Vehicle v;
	v.id = next_vehicle_id_++;
	v.kind = k;
	v.number = ++vehicle_numbers_[static_cast<int>(k)];
	v.name = std::string(vi.name) + " " + std::to_string(v.number);
	v.x = clampf(x, 0.5f, static_cast<float>(terrain.w) * CELL - 0.5f);
	v.y = clampf(y, 0.5f, static_cast<float>(terrain.h) * CELL - 0.5f);
	v.hp = v.hp_max = vi.hp;
	v.order = VehOrder::Move; // holds where it is
	v.a = Vec2{ v.x, v.y };
	v.b = v.a;
	v.arrived = true;
	v.done_sent = true;
	v.state = VehState::Parked;
	for (int i = 0; i < vi.crew; ++i) {
		v.crew.push_back(person_name(vehicle_rng_));
	}
	v.retarget = 0.05f * static_cast<float>(v.id % 8);
	vehicles_.push_back(v);
	jobs_dirty_ = true; // crews take beds
	return v.id;
}

// ---------------------------------------------------------------- orders

VehicleOrderCheck Game::check_vehicle_order(int id, const std::string &order, Vec2 a, Vec2 b) const {
	VehicleOrderCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	const Vehicle *v = vehicle(id);
	if (!v) {
		r.reason = "ERR_UNKNOWN_VEHICLE";
		return r;
	}
	if (!v->alive()) {
		r.reason = "ERR_DESTROYED";
		return r;
	}
	if (v->inbound) {
		r.reason = "ERR_INBOUND";
		return r;
	}
	const bool known = order == "return" || order == "move" || order == "patrol" || order == "sortie" || order == "guard" || order == "load" ||
			order == "unload" || order == "fuel_run" || order == "deploy";
	if (!known) {
		r.reason = "ERR_UNKNOWN_ORDER";
		return r;
	}
	if (order == "load" || order == "unload") {
		if (v->kind != VehicleKind::Apc) {
			r.reason = "ERR_NOT_APC";
			return r;
		}
		if (order == "unload") {
			if (v->squad_aboard == 0) {
				r.reason = "ERR_EMPTY";
				return r;
			}
			r.ok = true;
			return r;
		}
		if (v->squad_aboard != 0) {
			r.reason = "ERR_FULL";
			return r;
		}
		const float sid = b.x;
		const Squad *q = std::isfinite(sid) && std::fabs(sid) < 1e9f ? squad(static_cast<int>(sid)) : nullptr;
		if (!q || q->soldiers.empty()) {
			r.reason = "ERR_UNKNOWN_SQUAD";
			return r;
		}
		if (q->aboard) {
			r.reason = "ERR_FULL";
			return r;
		}
		float cx = 0.0f, cy = 0.0f;
		for (const Soldier &so : q->soldiers) {
			cx += so.x;
			cy += so.y;
		}
		cx /= static_cast<float>(q->soldiers.size());
		cy /= static_cast<float>(q->soldiers.size());
		if (std::hypot(cx - v->x, cy - v->y) > SQUAD_LOAD_RANGE) {
			r.reason = "ERR_SQUAD_FAR";
			return r;
		}
		r.ok = true;
		return r;
	}
	int station = -1;
	if (order == "fuel_run") { // `a`: a point at the petrol station
		if (v->kind != VehicleKind::FuelTanker) {
			r.reason = "ERR_NOT_TANKER";
			return r;
		}
		station = petrol_station_near(a.x, a.y);
		if (station < 0) {
			r.reason = "ERR_NO_STATION";
			return r;
		}
		if (petrol_[static_cast<size_t>(station)].fuel <= 0.0f) {
			r.reason = "ERR_STATION_EMPTY";
			return r;
		}
		a = terrain.stations[static_cast<size_t>(station)].bay(0);
	}
	if (order == "deploy") {
		if (v->kind != VehicleKind::OutpostKit) {
			r.reason = "ERR_NOT_OUTPOST";
			return r;
		}
		const Vec2 c = cp_center();
		if (std::hypot(a.x - c.x, a.y - c.y) < OUTPOST_MIN_BASE_M) { // NaN: ERR_OFF_MAP below
			r.reason = "ERR_NEAR_BASE";
			return r;
		}
		if (v->post.stage != PostStage::Folded && std::hypot(a.x - v->x, a.y - v->y) <= OUTPOST_HERE_M) {
			if (v->post.stage == PostStage::Pack) {
				r.ok = true; // stays after all
			} else {
				r.reason = "ERR_ALREADY_DEPLOYED";
			}
			return r;
		}
	}
	if (order != "return" && station < 0 && !(fuel > 0.0f)) { // a fuel run is what ends a drought
		r.reason = "ERR_NO_FUEL";
		return r;
	}
	if (order == "return") {
		r.ok = true;
		return r;
	}
	const float mw = static_cast<float>(terrain.w) * CELL, mh = static_cast<float>(terrain.h) * CELL;
	auto on_map = [&](Vec2 p) { return std::isfinite(p.x) && std::isfinite(p.y) && p.x >= 0.0f && p.y >= 0.0f && p.x < mw && p.y < mh; };
	if (!on_map(a) || (order == "patrol" && !on_map(b))) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	const Vec2 st = veh_route_start(*v); // in a bay / inside a garage or hangar: from its apron (bay fix)
	const float sx = st.x, sy = st.y;
	std::vector<int32_t> route;
	const bool wide = veh_wide(v->kind);
	// Playtest: an APC / tank whose only way runs through a normal gate (too narrow): its own reason.
	auto no_route = [&](float fx, float fy, Vec2 to) {
		const int narrow_goal = nearest_veh_cell(to.x, to.y, -1, 3, false);
		return wide && narrow_goal >= 0 && veh_comp_near(fx, fy, false) >= 0 && veh_comp_near(fx, fy, false) == veh_comp_[0][static_cast<size_t>(narrow_goal)] ?
				"ERR_GATE_TOO_NARROW" :
				"ERR_NO_ROUTE";
	};
	const int goal = nearest_veh_cell(a.x, a.y, -1, 3, wide);
	const bool tracked = v->kind == VehicleKind::Mbt;
	if (goal < 0 || !veh_route(sx, sy, goal, -1, route, wide, nullptr, tracked)) {
		r.reason = no_route(sx, sy, a); // step 3f review: vehicle wording (ERR_UNREACHABLE is the soldiers' walkway text)
		return r;
	}
	for (const int32_t c : route) {
		r.route.push_back(cell_center(c % terrain.w, c / terrain.w));
	}
	r.cells = route;
	r.goal_cell = goal;
	if (order == "patrol") {
		const int goal_b = nearest_veh_cell(b.x, b.y, -1, 3, wide);
		const Vec2 ga = cell_center(goal % terrain.w, goal / terrain.w);
		if (goal_b < 0 || !veh_route(ga.x, ga.y, goal_b, -1, route, wide, nullptr, tracked)) {
			r.reason = no_route(ga.x, ga.y, b);
			r.route.clear();
			r.cells.clear();
			return r;
		}
		for (const int32_t c : route) {
			r.route.push_back(cell_center(c % terrain.w, c / terrain.w));
		}
	}
	r.ok = true;
	return r;
}

bool Game::order_vehicle(int id, const std::string &order, Vec2 a, Vec2 b) {
	if (order.size() > 16) {
		return false;
	}
	const VehicleOrderCheck chk = check_vehicle_order(id, order, a, b);
	if (!chk.ok) {
		return false;
	}
	Vehicle &v = *vehicle_mut(id);
	if (v.post.stage != PostStage::Folded) { // an outpost first packs up; update_outpost gives the order again then
		if (order == "deploy" && std::hypot(a.x - v.x, a.y - v.y) <= OUTPOST_HERE_M) {
			v.post.stage = PostStage::Unfold;
			v.post.next.clear();
			return true;
		}
		v.post.stage = PostStage::Pack;
		v.post.next = order;
		v.post.next_a = a;
		v.post.next_b = b;
		return true;
	}
	if (order == "unload") {
		Squad *q = squad_mut(v.squad_aboard);
		v.squad_aboard = 0;
		if (q) {
			const Vec2 out = squad_off_vehicle(*q, &v);
			q->order = SquadOrder::Guard; // holds the spot; squad orders work again
			q->order_cells.clear();
			q->order_cells.push_back(CellPos{ static_cast<int>(out.x / CELL), static_cast<int>(out.y / CELL) });
			q->walk_cells.clear();
			q->walk_run.clear();
		}
		GameEvent e;
		e.type = GameEvent::VehicleOrderDone;
		e.a = v.id;
		e.key = "unload";
		events.push_back(e);
		return true;
	}
	if (v.squad_loading != 0) { // another order calls off a pending load: whoever climbed in gets out
		if (Squad *q = squad_mut(v.squad_loading)) {
			if (!q->aboard && q->vehicle == v.id) {
				squad_off_vehicle(*q, &v);
			}
		}
		v.squad_loading = 0;
	}
	if (v.mlrs.mission != 0) { // a drive order calls off the fire mission
		v.mlrs.mission = 0;
		v.mlrs.rounds_left = 0;
		v.mlrs.rolled = false;
	}
	v.tanker.leg = TankerLeg::None; // any order ends the fuel run (it keeps its load)
	v.tanker.station = -1;
	v.arrived = false;
	v.done_sent = false;
	v.sortie_back = false;
	v.quiet_t = 0.0f;
	v.patrol_leg = 0;
	v.on_apron = false;
	v.a = a;
	v.b = b;
	if (order == "load") {
		Squad *q = squad_mut(static_cast<int>(b.x));
		if (q->vehicle != 0 && q->vehicle != v.id) { // it was walking to another APC: that one stops waiting
			Vehicle *old = vehicle_mut(q->vehicle);
			if (old && old->squad_loading == q->id) {
				old->squad_loading = 0;
				vehicle_hold(*old);
			}
			squad_off_vehicle(*q, old);
		}
		v.order = VehOrder::Load;
		v.squad_loading = q->id;
		v.has_goal = false;
		v.path.clear();
		q->vehicle = v.id;
		for (Soldier &so : q->soldiers) {
			so.on_cell = -1;
			so.climbing = false;
			so.target = -1;
			so.path_tx = so.path_ty = -1.0f;
		}
		friendly_version_ = ~0u; // the APC may lie outside the friendly window
		return true;
	}
	if (order == "fuel_run") {
		v.tanker.station = petrol_station_near(a.x, a.y);
		v.tanker.bay = 0;
		v.tanker.leg = TankerLeg::Out;
		v.done_sent = true;
		if (clock.is_night() || v.tanker.load >= TANKER_LOAD_L - 0.01f) { // waits at home for the morning / brings its load in first
			tanker_go_home(v);
			return true;
		}
		v.order = VehOrder::FuelRun;
		v.a = v.b = terrain.stations[static_cast<size_t>(v.tanker.station)].bay(0);
		vehicle_set_goal(v, v.a.x, v.a.y, false, &chk);
		return true;
	}
	if (order == "return") {
		v.order = VehOrder::Return;
		v.has_goal = false; // picked in the update (bay)
		if (v.in_bay) {
			v.arrived = true;
			v.done_sent = true;
		}
		return true;
	}
	if (order == "deploy") {
		v.order = VehOrder::Deploy;
		vehicle_set_goal(v, a.x, a.y, false, &chk);
		return true;
	}
	v.order = order == "move" ? VehOrder::Move : (order == "patrol" ? VehOrder::Patrol : (order == "sortie" ? VehOrder::Sortie : VehOrder::Guard));
	vehicle_set_goal(v, a.x, a.y, false, &chk);
	return true;
}

void Game::vehicle_hold(Vehicle &v) {
	v.order = VehOrder::Move; // holds where it is
	v.a = v.b = Vec2{ v.x, v.y };
	v.has_goal = false;
	v.path.clear();
	v.path_i = 0;
	v.arrived = true;
	v.done_sent = true;
	v.squad_loading = 0;
}

Vec2 Game::squad_off_vehicle(Squad &q, const Vehicle *v) {
	float cx = v ? v->x : 0.0f, cy = v ? v->y : 0.0f;
	if (v && v->in_bay && v->home >= 0 && v->home < static_cast<int>(structures.size()) && structures[static_cast<size_t>(v->home)].alive()) {
		const Vec2 ap = apron_point(structures[static_cast<size_t>(v->home)], v->bay); // out through the doors
		cx = ap.x;
		cy = ap.y;
	}
	const size_t n = q.soldiers.size();
	for (size_t k = 0; k < n; ++k) {
		Soldier &so = q.soldiers[k];
		if (!so.aboard) {
			continue;
		}
		so.aboard = false;
		so.inside = false;
		so.path.clear();
		so.path_i = 0;
		so.path_tx = so.path_ty = -1.0f;
		so.on_cell = -1;
		so.climbing = false;
		so.at_post = false;
		so.target = -1;
		so.state = 0;
		if (!v) {
			continue; // vehicle gone: they stay where they are
		}
		const float ang = static_cast<float>(k) * 2.0f * PI / static_cast<float>(std::max<size_t>(1, n));
		float px = cx + std::cos(ang) * 3.0f, py = cy + std::sin(ang) * 3.0f;
		const int gx = std::max(0, std::min(terrain.w - 1, static_cast<int>(px / CELL)));
		const int gy = std::max(0, std::min(terrain.h - 1, static_cast<int>(py / CELL)));
		if (!survivor_walkable(gy * terrain.w + gx)) {
			px = cx;
			py = cy;
		}
		so.x = so.tx = so.gx = clampf(px, 0.5f, static_cast<float>(terrain.w) * CELL - 0.5f);
		so.y = so.ty = so.gy = clampf(py, 0.5f, static_cast<float>(terrain.h) * CELL - 0.5f);
	}
	q.vehicle = 0;
	q.aboard = false;
	friendly_version_ = ~0u;
	return Vec2{ cx, cy };
}

bool Game::vehicle_engine_on(const Vehicle &v) const {
	if (!v.alive() || v.in_bay || v.inbound) {
		return v.alive() && v.inbound; // convoys drive in with the engine running (their own fuel)
	}
	if (v.post.stage != PostStage::Folded) {
		return false; // an outpost runs on its panels and batteries
	}
	if (v.order == VehOrder::Return && v.state == VehState::Parked) {
		return false; // parked at home (apron / by the post)
	}
	return v.still_t < VEH_ENGINE_OFF_S; // silent watch: holding with nothing to shoot
}

bool Game::set_vehicle_lights(int id, bool on) {
	Vehicle *v = vehicle_mut(id);
	if (!v || !v->alive() || (on && v->post.stage != PostStage::Folded)) { // an outpost stays dark
		return false;
	}
	v->lights = on;
	return true;
}

// ---------------------------------------------------------------- update

void Game::update_vehicles(float dt, float game_hours) {
	wreck_noise_ = std::max(0.0f, wreck_noise_ - dt / VEH_WRECK_NOISE_S);
	tank_gun_noise_ = std::max(0.0f, tank_gun_noise_ - dt / TANK_GUN_NOISE_S);
	if (vehicles_.empty()) {
		return;
	}
	const bool night = clock.is_night();
	veh_replans_left_ = VEH_REPLANS_PER_STEP;
	if (zombie_hold_.size() < horde.capacity()) {
		zombie_hold_.resize(horde.capacity(), 0); // walkers biting a vehicle stand still next substep
	}
	// Gate lanes: who holds which lane, who waits how long on which side.
	gate_lanes_.clear();
	for (Vehicle &v : vehicles_) {
		const bool moving = v.alive() && v.has_goal && !v.arrived && !v.in_bay;
		for (int *c : { &v.lane_cell, &v.lane_wait_cell }) {
			const int32_t si = *c >= 0 && *c < static_cast<int>(struct_at.size()) ? struct_at[static_cast<size_t>(*c)] : -1;
			if (!moving || si < 0 || !is_gate(structures[static_cast<size_t>(si)].kind)) {
				*c = -1; // order done, gate gone
			} else {
				// SecPiet: keyed by the gate's anchor cell (a vehicle gate built over a normal gate covers
				// the old gate's cell: the vehicles in its lane share the lane with those claiming the new one)
				*c = cell_index(structures[static_cast<size_t>(si)].cell());
			}
		}
		if (v.lane_wait_cell < 0) {
			v.lane_wait_t = 0.0f;
		}
		// Bay fix: on its bay lane (see Vehicle::bay_lane).
		v.bay_lane = false;
		if (moving) {
			if (bay_building_at(v.x, v.y) >= 0) {
				v.bay_lane = true;
			} else if (v.home >= 0 && v.bay >= 0 && v.home < static_cast<int>(structures.size()) && (v.goal_in_bay || v.path_i == 0)) {
				const int c = static_cast<int>(v.y / CELL) * terrain.w + static_cast<int>(v.x / CELL);
				const Structure &hs = structures[static_cast<size_t>(v.home)];
				v.bay_lane = c == bay_front_cell(hs, v.bay, 1, terrain.w, terrain.h) || c == bay_front_cell(hs, v.bay, 2, terrain.w, terrain.h);
			}
		}
		if (v.lane_cell >= 0) {
			GateLane &l = gate_lane(v.lane_cell);
			++l.users;
			l.dir = v.lane_side;
			const Structure &gs = structures[static_cast<size_t>(struct_at[static_cast<size_t>(v.lane_cell)])];
			const Vec2 c = gs.center(), f = yaw_dir(gs.gate_yaw);
			const float d = (v.x - c.x) * -f.y + (v.y - c.y) * f.x;
			if ((d >= 0.0f ? 1 : -1) == v.lane_side) {
				l.last = std::max(l.last, std::fabs(d));
			}
		}
		if (v.lane_wait_cell >= 0) {
			GateLane &l = gate_lane(v.lane_wait_cell);
			float &w = l.wait[v.lane_side > 0 ? 1 : 0];
			w = std::max(w, v.lane_wait_t);
			const Structure &gs = structures[static_cast<size_t>(struct_at[static_cast<size_t>(v.lane_wait_cell)])];
			const Vec2 c = gs.center(), f = yaw_dir(gs.gate_yaw);
			float &nr = l.near[v.lane_side > 0 ? 1 : 0];
			nr = std::min(nr, std::fabs((v.x - c.x) * -f.y + (v.y - c.y) * f.x));
		}
	}
	for (size_t i = 0; i < vehicles_.size(); ++i) {
		update_vehicle(vehicles_[i], dt, game_hours, night);
		if (game_over) {
			return;
		}
	}
	flush_tanker_blasts();
	if (game_over) {
		return;
	}
	vehicle_separation(dt);
	vehicle_squads(dt);
	// Wrecks go after VEH_WRECK_S.
	vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [](const Vehicle &v) { return !v.alive() && v.wreck_t >= VEH_WRECK_S; }),
			vehicles_.end());
}

Game::GateLane &Game::gate_lane(int cell) {
	for (GateLane &l : gate_lanes_) {
		if (l.cell == cell) {
			return l;
		}
	}
	gate_lanes_.emplace_back();
	gate_lanes_.back().cell = cell;
	return gate_lanes_.back();
}

bool Game::vehicle_replan_ok() {
	if (veh_replans_left_ <= 0) {
		return false; // later substep: the conditions that asked for it still hold then
	}
	--veh_replans_left_;
	return true;
}

void Game::update_vehicle(Vehicle &v, float dt, float game_hours, bool night) {
	if (!v.alive()) {
		v.wreck_t += dt;
		v.speed = 0.0f;
		return;
	}
	v.flash = std::max(0.0f, v.flash - dt);
	v.gun_flash = std::max(0.0f, v.gun_flash - dt);
	v.impact_t += dt;
	v.firing = std::max(0.0f, v.firing - dt * 0.5f);
	vehicle_bay_unstick(v, dt);
	if (v.kind == VehicleKind::FuelTanker) {
		update_tanker(v, dt, night);
	}
	if (v.kind == VehicleKind::OutpostKit) {
		update_outpost(v, dt);
	}
	vehicle_goal(v, dt);
	vehicle_drive(v, dt, night);
	if (v.kind == VehicleKind::Mbt && !v.in_bay && v.speed > 0.2f) {
		// The hull (both tracks) and the ground just ahead of it: trees there go down.
		const Vec2 d = yaw_dir(v.yaw), sd{ -d.y, d.x };
		for (const float f : { 0.0f, 2.4f }) {
			for (const float sw : { -1.3f, 0.0f, 1.3f }) {
				tank_flatten(v.x + d.x * f + sd.x * sw, v.y + d.y * f + sd.y * sw);
			}
		}
	}
	if (!v.in_bay) {
		vehicle_contacts(v, dt);
		if (!v.alive()) {
			return;
		}
	} else {
		v.contacts = 0;
	}
	vehicle_weapons(v, dt);
	// Silent watch: standing still with no target and nowhere to go, the crew switches the engine off
	// after VEH_ENGINE_OFF_S (no idle noise or fuel); it starts again to drive or fire.
	if (v.speed > 0.3f || v.target >= 0 || v.coax_target >= 0 || v.firing > 0.5f || v.mlrs.mission != 0 || (v.has_goal && !v.arrived)) {
		v.still_t = 0.0f;
	} else {
		v.still_t = std::min(v.still_t + dt, 1e6f);
	}
	// A load order whose squad is gone (lost on the way, or given another order): stop waiting, hold.
	if (v.order == VehOrder::Load) {
		const Squad *lq = v.squad_loading != 0 ? squad(v.squad_loading) : nullptr;
		if (!lq || lq->vehicle != v.id) {
			vehicle_hold(v);
		}
	}
	// Fuel from the global pool (convoys bring their own; nothing in a bay or with the engine off).
	const VehicleInfo &vi = vehicle_info(v.kind);
	if (!v.inbound && vehicle_engine_on(v) && fuel > 0.0f) {
		fuel -= vi.fuel_h * game_hours * (v.speed > 0.3f ? 1.0f : VEH_IDLE_FUEL);
		if (fuel <= 0.0f) {
			fuel = 0.0f;
			if (!out_of_fuel_sent_) {
				out_of_fuel_sent_ = true;
				GameEvent e;
				e.type = GameEvent::OutOfFuel;
				events.push_back(e);
			}
		}
	}
	// Bay repair (2 % per in-game minute, 1 material per 5 %), apron wear (-1 % per in-game hour).
	const float game_min = game_hours * 60.0f;
	if (v.in_bay && v.hp < v.hp_max) {
		float pct = BAY_REPAIR_PCT_MIN * game_min;
		while (v.repair_left < pct && materials > 0) {
			--materials;
			v.repair_left += BAY_REPAIR_PCT_PER_MATERIAL;
		}
		pct = std::min(pct, v.repair_left);
		v.repair_left -= pct;
		v.hp = std::min(v.hp_max, v.hp + v.hp_max * pct * 0.01f);
	} else if (v.on_apron && v.state == VehState::Parked && v.hp > v.hp_max * APRON_DECAY_FLOOR) {
		v.hp = std::max(v.hp_max * APRON_DECAY_FLOOR, v.hp - v.hp_max * APRON_DECAY_PCT_H * 0.01f * game_hours);
	}
	// State for the UI.
	if (v.inbound) {
		v.state = VehState::Inbound;
	} else if (v.order == VehOrder::Load && v.squad_loading != 0) {
		v.state = VehState::Loading;
	} else if (v.target >= 0 || v.coax_target >= 0 || (v.mlrs.mission != 0 && launcher_standing(v))) {
		v.state = VehState::Engaging;
	} else if (v.speed > 0.3f || (v.has_goal && !v.arrived && !v.unreachable)) {
		v.state = VehState::Driving;
	} else {
		v.state = VehState::Parked;
	}
}

// Order retry round: a move / sortie / patrol that gave up (arrived, unreachable) while its target is still
// reachable on the map (only other vehicles made it give up: a crowd at a gate) plans again every
// VEH_RETURN_RETRY_S. True while it is in that state (gave up, but the way is open).
bool Game::vehicle_order_retry(Vehicle &v, float dt) {
	if (!v.arrived || !v.unreachable || v.in_bay) {
		v.retry_t = 0.0f;
		return false;
	}
	const Vec2 p = v.order == VehOrder::Patrol && v.patrol_leg != 0 ? v.b : v.a;
	if (!veh_reachable(veh_route_start(v), p, veh_wide(v.kind))) {
		v.retry_t = 0.0f;
		return false; // a real no-route: it holds
	}
	v.retry_t += dt;
	if (v.retry_t >= VEH_RETURN_RETRY_S && vehicle_replan_ok()) {
		v.retry_t = 0.0f;
		vehicle_set_goal(v, p.x, p.y, false); // fresh rounds (vehicle_set_goal resets them)
	}
	return true;
}

// Order logic: where the vehicle should be going now.
void Game::vehicle_goal(Vehicle &v, float dt) {
	if (v.order == VehOrder::Move || v.order == VehOrder::Sortie || v.order == VehOrder::Patrol || v.order == VehOrder::FuelRun ||
			v.order == VehOrder::Deploy) {
		if (vehicle_order_retry(v, dt) && v.order != VehOrder::Move) {
			return; // sortie: no quiet wait short of its target; patrol: keeps patrolling
		}
	} else {
		v.retry_t = 0.0f;
	}
	switch (v.order) {
		case VehOrder::Return: {
			if (v.arrived && (v.has_goal || !v.done_sent)) {
				v.on_apron = !v.in_bay;
				vehicle_parked(v); // just arrived: in a bay, on the apron or by the post
				return;
			}
			bool retry = false;
			if (v.in_bay || v.arrived) {
				// Parked short of home (no route): try again once structures or mines changed.
				// Bay fix round: or after VEH_RETURN_RETRY_S when the way home is open and only other vehicles
				// made it give up (a crowd at a gate: it stood outside for good).
				retry = v.arrived && !v.in_bay && v.unreachable &&
						(v.path_struct_ver != structures_version || v.path_mines_ver != veh_block_ver() ||
								(v.still_t > VEH_RETURN_RETRY_S && std::fmod(v.still_t, VEH_RETURN_RETRY_S) < dt && veh_return_open(v)));
				if (!retry) {
					return;
				}
			}
			if (v.home >= 0 && (v.home >= static_cast<int>(structures.size()) || !structures[static_cast<size_t>(v.home)].alive())) {
				v.home = -1;
				v.bay = -1;
				v.has_goal = false;
			}
			if (!v.has_goal) {
				if (!vehicle_replan_ok()) {
					return;
				}
				if (retry) {
					v.arrived = false; // done_sent stays set: no second "return" when it parks again
					v.on_apron = false;
				}
				vehicle_pick_bay(v);
				if (v.home >= 0 && v.bay >= 0) {
					const Vec2 bp = bay_point(structures[static_cast<size_t>(v.home)], v.bay);
					vehicle_set_goal(v, bp.x, bp.y, true, nullptr, true);
				} else {
					const Vec2 p = v.home >= 0 ? apron_park_point(structures[static_cast<size_t>(v.home)], v.id % VEH_BAYS) : post_parking_point();
					vehicle_set_goal(v, p.x, p.y, false, nullptr, true);
				}
			}
			return;
		}
		case VehOrder::Move:
			if (v.arrived && !v.done_sent) {
				v.done_sent = true;
				GameEvent e;
				e.type = GameEvent::VehicleOrderDone;
				e.a = v.id;
				e.key = "move";
				events.push_back(e);
			}
			return;
		case VehOrder::Patrol:
			if (v.arrived && v.unreachable) {
				v.order = VehOrder::Move; // the way is cut: stop patrolling and hold here
				v.done_sent = true;
			} else if (v.arrived && vehicle_replan_ok()) {
				v.patrol_leg = 1 - v.patrol_leg;
				const Vec2 p = v.patrol_leg == 0 ? v.a : v.b;
				vehicle_set_goal(v, p.x, p.y, false);
			}
			return;
		case VehOrder::Guard: {
			const float d = std::hypot(v.a.x - v.x, v.a.y - v.y);
			if (v.arrived && d > GUARD_VEH_R + 5.0f && vehicle_replan_ok()) {
				vehicle_set_goal(v, v.a.x, v.a.y, false); // pushed off its post: back
			} else if (!v.arrived && v.has_goal && d < GUARD_VEH_R * 0.3f) {
				v.arrived = true;
			}
			return;
		}
		case VehOrder::Sortie: {
			const bool low = static_cast<float>(ammo) < SORTIE_LOW * static_cast<float>(ammo_cap()) || fuel < std::min(SORTIE_LOW * fuel_cap(), SORTIE_LOW_FUEL_MAX);
			if (v.arrived) {
				// Checked every 0.5 s (staggered by id): any walker within SORTIE_QUIET_R resets the timer.
				const float before = v.quiet_t;
				v.quiet_t += dt;
				const float ph = 0.05f * static_cast<float>(v.id % 10);
				if (std::floor((before + ph) * 2.0f) != std::floor((v.quiet_t + ph) * 2.0f) && zombie_near(v.x, v.y, SORTIE_QUIET_R)) {
					v.quiet_t = 0.0f;
				}
			}
			if ((v.arrived && v.quiet_t >= SORTIE_QUIET_S) || low) {
				v.order = VehOrder::Return;
				v.sortie_back = true;
				v.has_goal = false;
				v.arrived = false;
				v.done_sent = false;
			}
			return;
		}
		case VehOrder::Load:
		case VehOrder::FuelRun: // update_tanker
		case VehOrder::Deploy: // update_outpost
			return;
	}
}

void Game::vehicle_parked(Vehicle &v) {
	v.has_goal = false;
	v.path.clear();
	v.path_i = 0;
	v.speed = 0.0f;
	if (v.done_sent) {
		return;
	}
	v.done_sent = true;
	if (v.inbound) {
		v.inbound = false;
		auto it = std::find(req_queue_.begin(), req_queue_.end(), v.req_kind);
		if (it != req_queue_.end()) {
			req_queue_.erase(it);
		}
		v.req_kind = -1;
		v.state = VehState::Parked;
		jobs_dirty_ = true; // the crew takes beds now
		GameEvent e;
		e.type = GameEvent::VehicleArrived;
		e.a = v.id;
		events.push_back(e);
		return;
	}
	GameEvent e;
	e.type = GameEvent::VehicleOrderDone;
	e.a = v.id;
	e.key = v.sortie_back ? "sortie" : "return";
	v.sortie_back = false;
	events.push_back(e);
}

// Bay fix round: its bay (or else any bay / the post) can be reached from where it stands, by the map alone.
bool Game::veh_return_open(const Vehicle &v) const {
	const bool wide = veh_wide(v.kind);
	const Vec2 from = veh_route_start(v);
	if (v.home >= 0 && v.home < static_cast<int>(structures.size()) && structures[static_cast<size_t>(v.home)].alive()) {
		return bay_reachable(from, structures[static_cast<size_t>(v.home)], v.bay < 0 ? 0 : v.bay, wide);
	}
	return veh_reachable(from, post_parking_point(), wide);
}

// Bay fix: a vehicle standing still inside a garage / hangar footprint, not parked in its bay, for
// VEH_BAY_STUCK_S (it used to stay there for good: unreachable, holding the bays, wearing on the "apron"):
// on its way into its own bay it is put in the bay; otherwise on the apron in front, and its order plans on
// from there.
void Game::vehicle_bay_unstick(Vehicle &v, float dt) {
	const int si = v.in_bay || v.inbound ? -1 : bay_building_at(v.x, v.y);
	if (si < 0 || v.speed > 0.2f) {
		v.inside_t = 0.0f;
		return;
	}
	v.inside_t += dt;
	if (v.inside_t < VEH_BAY_STUCK_S) {
		return;
	}
	v.inside_t = 0.0f;
	const Structure &s = structures[static_cast<size_t>(si)];
	v.path.clear();
	v.path_i = 0;
	v.speed = 0.0f;
	v.back_t = 0.0f;
	v.blocker = 0;
	v.block_t = 0.0f;
	v.block_stage = 0;
	v.pass_id = 0;
	v.unreachable = false;
	v.lane_cell = v.lane_wait_cell = -1;
	if (si == v.home && v.bay >= 0 && v.order == VehOrder::Return) {
		float yaw = v.yaw;
		const Vec2 bp = bay_point(s, v.bay, &yaw);
		v.x = bp.x;
		v.y = bp.y;
		v.yaw = yaw;
		v.in_bay = true;
		v.on_apron = false;
		v.arrived = true;
		v.has_goal = true; // vehicle_goal reports it parked
		return;
	}
	float yaw = v.yaw;
	const int bay = si == v.home && v.bay >= 0 ? v.bay : nearest_bay(s, v.x, v.y);
	bay_point(s, bay, &yaw);
	const Vec2 ap = apron_point(s, bay);
	v.x = ap.x;
	v.y = ap.y;
	v.yaw = yaw;
	v.arrived = false;
	switch (v.order) {
		case VehOrder::Return:
			v.has_goal = false; // picks its bay again from here
			v.on_apron = false;
			break;
		case VehOrder::Move:
		case VehOrder::Sortie:
		case VehOrder::Guard:
		case VehOrder::FuelRun:
		case VehOrder::Deploy:
		case VehOrder::Patrol: {
			const Vec2 p = v.order == VehOrder::Patrol && v.patrol_leg != 0 ? v.b : v.a;
			if (v.order == VehOrder::Sortie || v.has_goal || v.order == VehOrder::Patrol) {
				vehicle_set_goal(v, p.x, p.y, false, nullptr, true);
			} else {
				v.arrived = true; // a hold: holds on the apron
			}
			break;
		}
		case VehOrder::Load:
			v.has_goal = false;
			v.arrived = true;
			break;
	}
}

int Game::veh_priority(const Vehicle &v) const { return vehicle_info(v.kind).cls * 100000 - v.id; } // heavier first, then older

// A vehicle standing at a gate lane's holding line counts as stationary for the others (they drive round it,
// and a goal behind it counts as reached).
bool Game::veh_moving(const Vehicle &v) const {
	return v.alive() && !v.in_bay && ((v.has_goal && !v.arrived && !(v.lane_wait_cell >= 0 && v.speed < 0.2f)) || v.back_t > 0.0f);
}

void Game::vehicle_drive(Vehicle &v, float dt, bool night) {
	const VehicleInfo &vi = vehicle_info(v.kind);
	const bool wide = veh_wide(v.kind);
	v.vx = v.vy = 0.0f;
	if (!v.has_goal || v.arrived) {
		v.speed = 0.0f;
		v.blocker = 0;
		v.block_t = v.back_t = 0.0f;
		v.block_stage = 0;
		return;
	}
	const int own = v.home;
	// Structures / mines changed: re-plan only when a cell still ahead became impassable.
	// Re-plans are capped per substep (VEH_REPLANS_PER_STEP): without budget the versions stay stale and
	// the check runs again next substep, while the vehicle keeps driving (it never enters a blocked cell).
	if (v.path_struct_ver != structures_version || v.path_mines_ver != veh_block_ver()) {
		bool blocked = false;
		for (size_t k = v.path_i; k < v.path.size() && !blocked; ++k) {
			blocked = veh_cell_cost(v.path[k], own, wide) < 0.0f;
		}
		if (!blocked) {
			v.path_struct_ver = structures_version;
			v.path_mines_ver = veh_block_ver();
		} else if (vehicle_replan_ok()) {
			vehicle_set_goal(v, v.gx, v.gy, v.goal_in_bay);
		}
	}
	const int W = terrain.w;
	auto cell_of = [&](float px, float py) {
		const int gx = std::max(0, std::min(W - 1, static_cast<int>(px / CELL)));
		const int gy = std::max(0, std::min(terrain.h - 1, static_cast<int>(py / CELL)));
		return gy * W + gx;
	};
	// Gates on the way (current cell and the next 4 path cells) are held open; wait at a closed one.
	bool wait_gate = false;
	for (size_t k = v.path_i; k < v.path.size() && k < v.path_i + 4; ++k) {
		const int32_t si = struct_at[static_cast<size_t>(v.path[k])];
		if (si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind)) {
			Structure &g = structures[static_cast<size_t>(si)];
			if (!g.gate_open && g.veh_hold <= 0.0f) {
				g.veh_opened = true;
			}
			g.gate_open = true;
			g.veh_hold = 1.5f;
			if (k == v.path_i && g.gate_t < 0.9f) {
				wait_gate = true;
			}
		}
	}
	const int cur = cell_of(v.x, v.y);
	{
		const int32_t si = struct_at[static_cast<size_t>(cur)];
		if (si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind)) {
			structures[static_cast<size_t>(si)].veh_hold = 1.5f; // still in the gateway
		}
	}
	const float map_w = static_cast<float>(W) * CELL, map_h = static_cast<float>(terrain.h) * CELL;
	const int inside = bay_building_at(v.x, v.y); // bay fix: inside any garage / hangar it may drive out
	auto ok_cell = [&](float px, float py) {
		if (!(px >= 0.0f && py >= 0.0f && px < map_w && py < map_h)) {
			return false; // SecPiet 3f: cell_of clamps, so steering / backing off used to drive off the map edge
		}
		const int c = cell_of(px, py);
		if (c == cur) {
			return true;
		}
		const int32_t si = struct_at[static_cast<size_t>(c)];
		if (si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind) && structures[static_cast<size_t>(si)].gate_t < 0.9f) {
			return false; // the gate is still opening
		}
		return veh_cell_cost(c, own, wide) >= 0.0f || (inside >= 0 && struct_at[static_cast<size_t>(c)] == inside);
	};
	// Playtest: hard non-overlap. Hull fix: hulls are capsules (vehicle_hull). A pose (position and yaw) may
	// not make the hull overlap another one, unless they already overlap and it does not overlap more
	// (moving apart is fine).
	const float ra = vi.beam * 0.5f; // capsule radius
	const float bound = vehicle_bound_r(v.kind);
	auto pose_clear = [&](float px, float py, float pyaw) {
		const HullCapsule me = vehicle_hull(v.kind, px, py, pyaw);
		bool have_cur = false;
		HullCapsule cur_hull;
		for (const Vehicle &o : vehicles_) {
			if (&o == &v || !o.alive() || o.in_bay || v.bay_lane) {
				continue; // bay fix: on its bay lane it drives through
			}
			const float reach = bound + vehicle_bound_r(o.kind);
			if (std::fabs(o.x - px) >= reach || std::fabs(o.y - py) >= reach) {
				continue;
			}
			const HullCapsule oc = vehicle_hull(o);
			const float dn = hull_clearance(me, oc);
			if (dn >= 0.0f) {
				continue;
			}
			if (!have_cur) {
				cur_hull = vehicle_hull(v);
				have_cur = true;
			}
			// Clear of it now: no overlap at all (the 1e-4 rounding slack, meant for hulls already overlapping,
			// let two touching hulls slide into each other). Already overlapping: not more (within rounding).
			const float dc = hull_clearance(cur_hull, oc);
			if (dc >= 0.0f || dn < dc - 1e-4f) {
				return false;
			}
		}
		return true;
	};
	auto hull_clear = [&](float px, float py) { return pose_clear(px, py, v.yaw); };
	auto move_to = [&](float nx, float ny, float step) {
		const float moved = std::hypot(nx - v.x, ny - v.y);
		if (v.in_bay && moved > 0.0f) {
			v.in_bay = false; // driving out
		}
		v.vx = (nx - v.x) / dt;
		v.vy = (ny - v.y) / dt;
		v.x = nx;
		v.y = ny;
		// Playtest (fixed time steps): keep the speed it drove at; only a blocked step lowers it. Reading it
		// back as moved / dt zeroed it on tiny substeps (float rounding) and at every blocked frame.
		if (moved + 1e-4f < step) {
			v.speed = moved / dt;
		}
		return moved;
	};
	auto replan_around = [&](const Vehicle *blk) {
		if (!vehicle_replan_ok()) {
			return false;
		}
		std::vector<int32_t> avoid;
		if (blk) {
			// Cells our hull centre could not stand on without touching its hull (+ half a cell diagonal).
			const HullCapsule bc = vehicle_hull(*blk);
			const float rr = vehicle_bound_r(blk->kind) + ra;
			const int R = static_cast<int>(std::ceil(rr / CELL));
			const int bx = static_cast<int>(blk->x / CELL), by = static_cast<int>(blk->y / CELL);
			for (int oy = -R; oy <= R; ++oy) {
				for (int ox = -R; ox <= R; ++ox) {
					if (!terrain.in_bounds(bx + ox, by + oy)) {
						continue;
					}
					const Vec2 cc = cell_center(bx + ox, by + oy);
					if (hull_point_clearance(bc, cc.x, cc.y) < ra + CELL * 0.71f) {
						avoid.push_back((by + oy) * W + bx + ox);
					}
				}
			}
		}
		const int tries = v.stuck_tries, replans = v.block_replans, rounds = v.block_rounds;
		vehicle_set_goal(v, v.gx, v.gy, v.goal_in_bay, nullptr, false, avoid.empty() ? nullptr : &avoid);
		v.stuck_tries = tries;
		v.block_replans = replans;
		v.block_rounds = rounds;
		return true;
	};
	// Yielding: backing off / stepping aside for a while, then a route around the other one.
	if (v.back_t > 0.0f) {
		v.back_t -= dt;
		const float sp = std::min(2.0f, vi.speed_off * 0.5f);
		const float step = sp * dt;
		const float nx = v.x + v.back_x * step, ny = v.y + v.back_y * step;
		if (ok_cell(nx, ny) && hull_clear(nx, ny)) {
			v.speed = sp;
			move_to(nx, ny, step);
		} else {
			v.back_t = 0.0f;
			v.speed = 0.0f;
		}
		if (v.back_t <= 0.0f) {
			v.back_t = 0.0f;
			replan_around(vehicle(v.blocker));
		}
		v.stuck_t = 0.0f;
		return;
	}
	// Next waypoint. Playtest: a waypoint under a stationary vehicle is skipped (the next one leads around).
	auto occupied = [&](Vec2 p) {
		for (const Vehicle &o : vehicles_) {
			if (&o != &v && o.alive() && !o.in_bay && !v.bay_lane && !veh_moving(o) && std::hypot(p.x - o.x, p.y - o.y) < vehicle_bound_r(o.kind) + 0.5f &&
					hull_point_clearance(vehicle_hull(o), p.x, p.y) < 0.5f) {
				return true;
			}
		}
		return false;
	};
	float wx = v.gx, wy = v.gy;
	for (;;) {
		if (v.path_i < v.path.size()) {
			const int c = v.path[v.path_i];
			const Vec2 p = cell_center(c % W, c / W);
			const bool last = v.path_i + 1 == v.path.size();
			// Hull fix: also skipped once it is past it along the route (stepping aside for another vehicle it
			// rarely comes within 1.2 m of it, and turned back for it afterwards).
			bool past = false;
			if (!last) {
				const int c2 = v.path[v.path_i + 1];
				const Vec2 q = cell_center(c2 % W, c2 / W);
				past = (v.x - p.x) * (q.x - p.x) + (v.y - p.y) * (q.y - p.y) > 0.0f;
			}
			if (std::hypot(p.x - v.x, p.y - v.y) < (last ? 0.5f : 1.2f) || past || (!last && occupied(p))) {
				++v.path_i;
				continue;
			}
			wx = p.x;
			wy = p.y;
		}
		break;
	}
	const float dx = wx - v.x, dy = wy - v.y;
	const float dist = std::sqrt(dx * dx + dy * dy);
	auto arrive = [&]() {
		if (v.goal_in_bay && !v.unreachable && v.home >= 0) {
			float yaw = v.yaw;
			const Vec2 bp = bay_point(structures[static_cast<size_t>(v.home)], v.bay, &yaw);
			v.x = bp.x; // the last few metres into its bay
			v.y = bp.y;
			v.yaw = yaw;
			v.in_bay = true;
		}
		v.path_i = v.path.size();
		v.arrived = true;
		v.speed = 0.0f;
		v.blocker = 0;
		v.block_t = 0.0f;
		v.block_stage = 0;
	};
	if (v.path_i >= v.path.size() && (dist < (v.goal_in_bay ? 0.2f : VEH_ARRIVE_M) || v.unreachable)) {
		arrive();
		return;
	}
	// Target speed.
	float sp = veh_speed_factor(v, cur);
	if (night && !v.lights && road_at(cur) == 0) {
		sp *= VEH_BLACKOUT_MULT;
	}
	if (!vi.crushes && v.contacts > 0) {
		sp *= VEH_CROWD_MULT;
	}
	if (!(fuel > 0.0f) && !v.inbound && v.tanker.leg == TankerLeg::None && v.tanker.load <= 0.0f) { // a tanker on a run or with a load keeps its speed
		sp *= v.order == VehOrder::Return ? VEH_LIMP_MULT : 0.0f;
	}
	if (wait_gate) {
		sp = 0.0f;
	}
	// Gate lanes: take turns at a one-lane gate (see VEH_LANE_*).
	int lane_ahead = -1; // anchor cell of the first gate on the route ahead
	bool lane_hold = false;
	{
		const Structure *lg = nullptr;
		for (size_t k = v.path_i; k < v.path.size() && k < v.path_i + 12; ++k) {
			const int32_t si = struct_at[static_cast<size_t>(v.path[k])];
			if (si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind)) {
				lg = &structures[static_cast<size_t>(si)];
				break;
			}
		}
		auto gate_frame = [&](const Structure &s, float &dn, int &side) {
			const Vec2 c = s.center();
			const Vec2 f = yaw_dir(s.gate_yaw); // along the wall
			const float d = (v.x - c.x) * -f.y + (v.y - c.y) * f.x;
			dn = std::fabs(d);
			side = d >= 0.0f ? 1 : -1;
		};
		if (v.lane_cell >= 0) {
			const int32_t si = struct_at[static_cast<size_t>(v.lane_cell)];
			float dn = 0.0f;
			int side = 0;
			gate_frame(structures[static_cast<size_t>(si)], dn, side);
			const bool on_route = lg && lg->cell() == structures[static_cast<size_t>(si)].cell();
			if ((side != v.lane_side && dn > bound + 1.0f) || (!on_route && dn > bound + VEH_LANE_CLAIM_M)) {
				v.lane_cell = -1; // through (or no longer going that way): lane free for the others
			}
		}
		if (v.lane_cell < 0 && lg) {
			const int gc = cell_index(lg->cell());
			float dn = 0.0f;
			int side = 0;
			gate_frame(*lg, dn, side);
			if (dn < bound + VEH_LANE_CLAIM_M) {
				GateLane &l = gate_lane(gc);
				const float other = l.wait[side > 0 ? 0 : 1];
				// Bay fix round: the same way only in line, a hull length behind the last one not yet across the
				// gate line (side by side they made for the one middle cell together and gave up there). And the
				// one nearest the gate line first (one further back took the lane over the head of those waiting
				// in front of it, and stood behind them for good); the side that waited longest (as a side: its
				// first in line may not be the one that waited longest) goes when the lane is free.
				const bool first = dn <= l.near[side > 0 ? 1 : 0] + 0.5f;
				const bool in_line = l.last < 0.0f || dn > l.last + 2.0f * bound + 2.0f;
				const bool enter = first &&
						(l.users == 0 ? other <= std::max(v.lane_wait_t, l.wait[side > 0 ? 1 : 0]) + 0.5f : (l.dir == side && in_line && other < VEH_LANE_FAIR_S));
				if (enter) {
					v.lane_cell = gc;
					v.lane_side = side;
					v.lane_wait_cell = -1;
					v.lane_wait_t = 0.0f;
					++l.users;
					l.last = std::max(l.last, dn);
					l.dir = side;
				} else {
					v.lane_wait_cell = gc;
					v.lane_side = side;
					v.lane_wait_t += dt;
					float &w = l.wait[side > 0 ? 1 : 0];
					w = std::max(w, v.lane_wait_t);
					lane_hold = true;
					// Behind one going the same way: closer up (half the holding distance).
					const float hold = l.users > 0 && l.dir == side ? VEH_LANE_HOLD_M * 0.5f : VEH_LANE_HOLD_M;
					sp = std::min(sp, std::max(0.0f, (dn - bound - hold) / VEH_LOOK_S));
				}
			} else {
				v.lane_wait_cell = -1;
			}
			lane_ahead = gc;
		} else if (lg) {
			lane_ahead = cell_index(lg->cell());
		}
		if (!lg && v.lane_cell < 0) {
			v.lane_wait_cell = -1;
		}
	}
	// In front of a gate (within its holding zone): "close enough" does not count as arrived there, it would
	// park in the lane's mouth.
	auto in_gate_mouth = [&]() {
		const float rz = bound + VEH_LANE_HOLD_M;
		const int R = static_cast<int>(std::ceil(rz / CELL)) + 1;
		const int cx = static_cast<int>(v.x / CELL), cy = static_cast<int>(v.y / CELL);
		for (int oy = -R; oy <= R; ++oy) {
			for (int ox = -R; ox <= R; ++ox) {
				if (!terrain.in_bounds(cx + ox, cy + oy)) {
					continue;
				}
				const int32_t si = struct_at[static_cast<size_t>((cy + oy) * W + cx + ox)];
				if (si < 0 || !is_gate(structures[static_cast<size_t>(si)].kind)) {
					continue;
				}
				const Structure &gs = structures[static_cast<size_t>(si)];
				const Vec2 c = gs.center();
				const Vec2 f = yaw_dir(gs.gate_yaw);
				const float along = std::fabs((v.x - c.x) * f.x + (v.y - c.y) * f.y);
				const float across = std::fabs((v.x - c.x) * -f.y + (v.y - c.y) * f.x);
				if (across < rz && along < static_cast<float>(std::max(gs.w, gs.h)) * CELL * 0.5f + bound + VEH_LANE_HOLD_M * 0.5f) {
					return true;
				}
			}
		}
		return false;
	};
	const float sp_free = sp;
	// Queued in line for the gate lane ahead: without the lane, behind one waiting for it (SecPiet: the lane
	// holder never queues behind a waiter, it steers round / re-plans / backs off as usual). Bay fix round:
	// holding the lane, behind one of its own direction in the lane further across the gate line (two side
	// by side coming out of the gateway turned into each other's way and gave up there).
	auto queued_behind = [&](const Vehicle &o) {
		if (lane_ahead < 0) {
			return false;
		}
		if (v.lane_cell != lane_ahead) {
			return o.lane_wait_cell == lane_ahead;
		}
		if (o.lane_cell != lane_ahead || o.lane_side != v.lane_side) {
			return false;
		}
		const Structure &gs = structures[static_cast<size_t>(struct_at[static_cast<size_t>(lane_ahead)])];
		const Vec2 c = gs.center(), f = yaw_dir(gs.gate_yaw);
		const float across_v = -static_cast<float>(v.lane_side) * ((v.x - c.x) * -f.y + (v.y - c.y) * f.x);
		const float across_o = -static_cast<float>(o.lane_side) * ((o.x - c.x) * -f.y + (o.y - c.y) * f.x);
		// ... and ahead of it on its way (one beside it, both making for the middle cell, it steers round).
		const float ox = o.x - v.x, oy = o.y - v.y;
		const float ahead = dist > 1e-4f ? (ox * dx + oy * dy) / dist : 0.0f, lat = dist > 1e-4f ? std::fabs(ox * dy - oy * dx) / dist : 1e9f;
		return across_o > across_v + 0.5f && ahead > 0.0f && lat < ra + vehicle_info(o.kind).beam * 0.5f + VEH_GAP;
	};
	// Playtest: vehicle-vehicle avoidance. The nearest vehicle in its way (ahead, within hull + gap + a
	// short look ahead, and not passing clear to the side): follow one driving away along the same way;
	// otherwise brake to stop short of it and steer past (the lower-priority / smaller vehicle steers, the
	// other one too once it has waited a moment, or always for a stationary one): pass on the side away
	// from it, on the right when head-on, the other side when that one is not drivable.
	// Hull fix: the way it drives, for avoidance, is towards a route point VEH_WAY_AHEAD_M ahead (not the
	// next waypoint, which swings sideways as soon as it is off its line).
	float ux = dist > 1e-4f ? dx / dist : 0.0f, uy = dist > 1e-4f ? dy / dist : 0.0f;
	{
		float fx = v.gx, fy = v.gy;
		for (size_t k = v.path_i; k < v.path.size() && k < v.path_i + 8; ++k) {
			const Vec2 p = cell_center(v.path[k] % W, v.path[k] / W);
			fx = p.x;
			fy = p.y;
			if (std::hypot(p.x - v.x, p.y - v.y) >= VEH_WAY_AHEAD_M) {
				break;
			}
		}
		const float fl = std::hypot(fx - v.x, fy - v.y);
		if (fl > 1.0f) {
			ux = (fx - v.x) / fl;
			uy = (fy - v.y) / fl;
		}
	}
	const float wx0 = dist > 1e-4f ? dx / dist : 0.0f, wy0 = dist > 1e-4f ? dy / dist : 0.0f; // next waypoint
	// Hull fix: the own hull capsule is swept ahead along the way it drives; a vehicle is in the way when the
	// sweep comes closer than VEH_GAP to its capsule within the look-ahead (VEH_STEER_LOOK_S of the closing
	// speed: own speed + its speed towards us) and driving on brings the two closer (one passing clear
	// alongside is not). free_along: metres it can still drive that way until only VEH_GAP is left.
	const HullCapsule me0 = vehicle_hull(v);
	auto shifted = [](HullCapsule c, float sx, float sy) {
		c.ax += sx;
		c.bx += sx;
		c.ay += sy;
		c.by += sy;
		return c;
	};
	auto free_along = [&](const HullCapsule &oc, float dirx, float diry, float lk) {
		const float c0 = hull_clearance(me0, oc);
		const float c1 = hull_clearance(shifted(me0, dirx * lk, diry * lk), oc);
		if (c1 >= VEH_GAP || c1 >= c0 - 1e-3f) {
			return 1e30f; // not in the way
		}
		float lo = 0.0f; // c(lo) >= VEH_GAP, c(hi) < VEH_GAP
		if (c0 >= VEH_GAP) {
			float hi = lk;
			for (int it = 0; it < 7; ++it) {
				const float mid = 0.5f * (lo + hi);
				if (hull_clearance(shifted(me0, dirx * mid, diry * mid), oc) >= VEH_GAP) {
					lo = mid;
				} else {
					hi = mid;
				}
			}
		}
		return lo;
	};
	auto closing_of = [&](const Vehicle &o, float dirx, float diry) { return std::max(0.0f, -(o.vx * dirx + o.vy * diry)); };
	// Free distance towards o driving along dir, in the frame moving with o (relative velocity: own
	// speed along dir minus its velocity), looking VEH_STEER_LOOK_S ahead.
	// Also the plain sweep along dir over VEH_LOOK_S of own driving + VEH_FOLLOW_M (one ahead keeping pace,
	// or slower: followed at a distance).
	auto free_rel = [&](const Vehicle &o, const HullCapsule &oc, float dirx, float diry) {
		const float sv = std::max(v.speed, 1.0f);
		float f = free_along(oc, dirx, diry, sv * VEH_LOOK_S + VEH_GAP + VEH_FOLLOW_M);
		float rx = dirx * sv - o.vx, ry = diry * sv - o.vy;
		const float rl = std::sqrt(rx * rx + ry * ry);
		if (rl >= 0.2f) {
			rx /= rl;
			ry /= rl;
			f = std::min(f, free_along(oc, rx, ry, rl * VEH_STEER_LOOK_S + VEH_GAP));
		}
		return f;
	};
	const Vehicle *blk = nullptr;
	float blk_free = 1e30f, blk_rr = 0.0f;
	HullCapsule blk_hull;
	for (const Vehicle &o : vehicles_) {
		if (&o == &v || !o.alive() || o.in_bay || v.bay_lane) {
			continue;
		}
		const float ox = o.x - v.x, oy = o.y - v.y;
		const float lk = (std::max(v.speed, 1.0f) + std::hypot(o.vx, o.vy)) * VEH_STEER_LOOK_S + VEH_GAP;
		const float reach = bound + vehicle_bound_r(o.kind) + lk + VEH_GAP;
		if (ox * ox + oy * oy > reach * reach) {
			continue;
		}
		const HullCapsule oc = vehicle_hull(o);
		const float f = free_rel(o, oc, ux, uy);
		if (f < blk_free) {
			blk = &o;
			blk_free = f;
			blk_rr = bound + vehicle_bound_r(o.kind);
			blk_hull = oc;
		}
	}
	// A passing manoeuvre under way: the one it passes stays the vehicle in its way until its hull is behind
	// ours (or well off to the side).
	const Vehicle *pass = nullptr;
	if (v.pass_id != 0) {
		const Vehicle *p = vehicle(v.pass_id);
		bool keep = p && p->alive() && !p->in_bay && !v.bay_lane && dist > 1e-4f;
		if (keep) {
			const HullCapsule pc = vehicle_hull(*p);
			const float ea = (pc.ax - v.x) * ux + (pc.ay - v.y) * uy, eb = (pc.bx - v.x) * ux + (pc.by - v.y) * uy;
			const float lat = std::fabs((p->x - v.x) * uy - (p->y - v.y) * ux);
			keep = std::max(ea, eb) + pc.r > -bound - VEH_GAP && lat < ra + bound + vehicle_bound_r(p->kind) + 2.0f;
			if (keep && (!blk || blk == p)) {
				pass = p;
				if (!blk) {
					blk = p;
					blk_hull = pc;
					blk_rr = bound + vehicle_bound_r(p->kind);
				}
			}
		}
		if (!keep) {
			v.pass_id = 0;
			v.pass_side = 0.0f;
		}
	}
	// Speed that still stops VEH_GAP short within VEH_LOOK_S; an oncoming one brakes too (half each).
	auto brake_sp = [&](float free, float closing) { return free / VEH_LOOK_S * (closing > 0.5f ? 0.5f : 1.0f); };
	float mx = wx0, my = wy0;
	bool follow = false, steer = false;
	if (blk && dist > 1e-4f) {
		const float o_along = blk->vx * ux + blk->vy * uy;
		const float closing = closing_of(*blk, ux, uy);
		follow = !pass && veh_moving(*blk) && o_along > 0.5f;
		if (follow) {
			sp = std::min(sp, std::max(0.0f, o_along + (blk_free - VEH_FOLLOW_M) / VEH_LOOK_S)); // keep the distance
		} else {
			sp = std::min(sp, brake_sp(blk_free, closing));
			// Head-on (it comes towards us): both steer right at once. Else the lower-priority one steers,
			// the other one too once it has waited a moment, both always for a stationary one.
			const bool head_on = veh_moving(*blk) && closing > 0.5f;
			// Queued behind one waiting for the same gate lane: wait in line, no steering round it.
			const bool queued = queued_behind(*blk);
			const bool may_steer = !queued && (pass || !veh_moving(*blk) || head_on || veh_priority(v) < veh_priority(*blk) || v.block_t > 0.6f);
			if (may_steer) {
				const float rx = -uy, ry = ux; // right of the travel direction
				const float ox = blk->x - v.x, oy = blk->y - v.y;
				const float lat = ox * rx + oy * ry;
				const float side = pass ? v.pass_side : (head_on ? 1.0f : (lat > 0.25f ? -1.0f : 1.0f));
				// Aim beside the end of its hull nearest ahead of us (the near end of a long hull, not its
				// centre), out by both hull radii + its sideways extent + the gap.
				const HullCapsule &bc = blk_hull;
				float blk_nx = 0.0f, blk_ny = 0.0f;
				const float blk_c = hull_clearance(me0, bc, &blk_nx, &blk_ny);
				const float ea = (bc.ax - v.x) * ux + (bc.ay - v.y) * uy, eb = (bc.bx - v.x) * ux + (bc.by - v.y) * uy;
				float tx = blk->x, ty = blk->y;
				bool ahead = true;
				if (ea > 0.0f && (ea <= eb || eb <= 0.0f)) {
					tx = bc.ax;
					ty = bc.ay;
				} else if (eb > 0.0f) {
					tx = bc.bx;
					ty = bc.by;
				} else {
					ahead = false; // alongside, its hull ends behind our centre
				}
				const float ext = std::fabs((bc.ax - blk->x) * rx + (bc.ay - blk->y) * ry); // its half extent across our way
				const float off = ra + bc.r + ext + VEH_GAP + 0.4f;
				for (int attempt = 0; attempt < 2 && !steer; ++attempt) {
					const float sd = attempt == 0 ? side : -side;
					if (pass && attempt > 0) {
						break; // committed to its side
					}
					float ax = 0.0f, ay = 0.0f;
					if (ahead) {
						// Our centre has to be out there before our nose reaches its end: aim that far short of
						// it (at least 1 m ahead of us, i.e. sharply aside when it is close).
						const float back = bound + bc.r + VEH_GAP;
						const float ta = std::max(1.0f, (tx - v.x) * ux + (ty - v.y) * uy - back);
						// Out by `off` beside its end, never back towards it when it is already that far aside.
						const float tl = sd * std::max(0.0f, sd * ((tx - v.x) * rx + (ty - v.y) * ry) + off);
						ax = ux * ta + rx * tl;
						ay = uy * ta + ry * tl;
					} else {
						// Alongside: on along the way, never closer to it sideways.
						const float tow = -(ux * rx + uy * ry) * sd; // >0: the way leads towards it
						ax = ux + (tow > 0.0f ? tow * rx * sd : 0.0f);
						ay = uy + (tow > 0.0f ? tow * ry * sd : 0.0f);
					}
					const float al = std::sqrt(ax * ax + ay * ay);
					if (al < 1e-3f) {
						continue;
					}
					float sx = ax / al, sy = ay / al;
					// Close to it: slide along it, never towards it (the line from our hull to its).
					if (blk_c < VEH_PASS_SLIDE_M) {
						const float dn = sx * blk_nx + sy * blk_ny;
						if (dn > 0.0f) {
							sx -= dn * blk_nx;
							sy -= dn * blk_ny;
							const float sl = std::sqrt(sx * sx + sy * sy);
							if (sl < 0.2f) {
								continue;
							}
							sx /= sl;
							sy /= sl;
						}
					}
					const float px = v.x + sx * std::min(2.0f, al), py = v.y + sy * std::min(2.0f, al);
					if (ok_cell(px, py) && veh_cell_cost(cell_of(px, py), own, wide) >= 0.0f && hull_clear(v.x + sx * 0.2f, v.y + sy * 0.2f)) {
						mx = sx;
						my = sy;
						steer = true;
						v.pass_id = blk->id; // keep to this side until past it
						v.pass_side = sd;
						// Braking now along the way it steers (past it: no need to slow down).
						const float fs = free_rel(*blk, bc, sx, sy);
						sp = fs > 1e29f ? sp_free : std::min(sp_free, brake_sp(fs, closing_of(*blk, sx, sy)));
					}
				}
			}
		}
	}
	// Turn the hull toward where it drives; slow down for sharp turns.
	const float want_yaw = yaw_of(mx, my);
	const float err = std::fabs(wrap_angle(want_yaw - v.yaw));
	if (dist > 0.05f) {
		const float ny = turn_toward(v.yaw, want_yaw, vi.turn_rate * dt);
		if (pose_clear(v.x, v.y, ny)) { // hull fix: turning swings the nose and tail too
			v.yaw = ny;
		}
	}
	sp *= std::max(0.25f, std::cos(std::min(err, 1.5f)));
	if (v.speed < sp) {
		v.speed = std::min(sp, v.speed + 3.0f * dt);
	} else {
		v.speed = std::max(sp, v.speed - 6.0f * dt);
	}
	// Progress along the route (cells left + distance to the next one). No progress for 3 s while it
	// wants to move (not waiting at a gate or out of fuel, not held up by another vehicle) = stuck. Near the
	// goal that counts as arrived; else re-plan, and after VEH_STUCK_TRIES re-plans without progress it
	// holds where it is (unreachable).
	const float remain = static_cast<float>(v.path.size() - std::min(v.path_i, v.path.size())) * CELL + dist;
	if (v.stuck_ref < 0.0f) {
		v.stuck_ref = remain; // fresh route: first sample (stuck tries carry over a stuck re-plan)
		v.stuck_t = 0.0f;
	} else if (remain < v.stuck_ref - 1.0f) {
		v.stuck_t = 0.0f;
		v.stuck_ref = remain;
		v.stuck_tries = 0;
		v.block_replans = 0;
	} else if (sp_free <= 0.0f || (blk && v.block_t > 0.5f)) {
		// Waiting at a gate / for fuel, or held up by a vehicle (handled below). SecPiet 3f: only while it
		// really waits; steering to and fro beside a blocker without getting anywhere is stuck (it never
		// counted as blocked either, and kept the gate on its route open).
		v.stuck_t = 0.0f;
	} else if ((v.stuck_t += dt) > VEH_STUCK_S) {
		if (remain < bound + 3.5f && !in_gate_mouth()) {
			arrive();
			return;
		}
		if (v.stuck_tries >= VEH_STUCK_TRIES) {
			v.path_i = v.path.size();
			v.unreachable = true;
			v.arrived = true;
			v.speed = 0.0f;
			return;
		}
		if (vehicle_replan_ok()) {
			const int tries = v.stuck_tries + 1, replans = v.block_replans, rounds = v.block_rounds;
			vehicle_set_goal(v, v.gx, v.gy, v.goal_in_bay); // plan again from here
			v.stuck_tries = tries;
			v.block_replans = replans;
			v.block_rounds = rounds;
			return;
		}
	}
	float moved = 0.0f;
	if (v.speed > 0.0f && dist > 1e-4f) {
		const float step = std::min(v.speed * dt, dist);
		float nx = v.x + mx * step, ny = v.y + my * step;
		if (!ok_cell(nx, ny)) {
			if (ok_cell(nx, v.y)) {
				ny = v.y;
			} else if (ok_cell(v.x, ny)) {
				nx = v.x;
			} else {
				nx = v.x;
				ny = v.y;
			}
		}
		if (!hull_clear(nx, ny)) {
			// Refused by a hull it touches (towards the next waypoint it would overlap it, if only by float
			// rounding): drive along the way instead when that pose is clear. The avoidance sweep looks along
			// the way, so it did not count that one as in the way and nothing else got it moving: it stood
			// wedged there, not blocked, until its stuck re-plans gave up (unreachable; map 384: a returning
			// tank in the gate lane, wedged against the next one in line). Not while it steers round one or
			// waits for a gate lane.
			const float fx = v.x + ux * step, fy = v.y + uy * step;
			if (!steer && !lane_hold && (fx != nx || fy != ny) && ok_cell(fx, fy) && hull_clear(fx, fy)) {
				nx = fx;
				ny = fy;
			} else {
				nx = v.x;
				ny = v.y;
			}
		}
		// Hull fix: progress is what it drove along its way (sliding to and fro beside another hull is not).
		const float px0 = v.x, py0 = v.y;
		move_to(nx, ny, step);
		moved = (v.x - px0) * ux + (v.y - py0) * uy;
	} else {
		v.speed = std::max(0.0f, v.speed);
	}
	// Hull fix: progress is smoothed over ~0.5 s (sliding to and fro beside a hull nets nothing).
	v.progress += (moved / std::max(dt, 1e-4f) - v.progress) * std::min(1.0f, dt / 0.5f);
	// Held up by another vehicle: wait, then (the lower-priority one first; a vehicle blocked by a stationary
	// one at once) re-plan around it, then back off / step aside and re-plan; after VEH_STUCK_TRIES rounds it
	// holds (unreachable). Next to its goal, a stationary vehicle there just means "arrived".
	// Waiting for a gate lane (at the holding line, or in line behind one there) is not being held up.
	if (lane_hold || (blk && queued_behind(*blk))) {
		v.blocker = 0;
		v.block_t = 0.0f;
		v.block_stage = 0;
		v.stuck_t = 0.0f;
		return;
	}
	if (!blk || follow || v.progress > 0.3f) {
		v.blocker = blk && !follow ? blk->id : 0;
		v.block_t = std::max(0.0f, v.block_t - dt);
		if (v.block_t <= 0.0f) {
			v.block_stage = 0;
		}
		return;
	}
	v.blocker = blk->id;
	v.block_t += dt;
	const bool blk_still = !veh_moving(*blk);
	// Only parked (no goal, or arrived): one merely standing (waiting for a gate lane, queued) drives on,
	// and taking it as "spot taken" parked vehicles 8+ m off their goals (map 384, gate lanes).
	const bool blk_parked = blk_still && (!blk->has_goal || blk->arrived);
	if (blk_parked && remain < 1.5f * blk_rr + 3.0f && v.block_t > 1.0f && !in_gate_mouth()) {
		arrive(); // its spot is taken: close enough
		return;
	}
	const bool yields = blk_still || veh_priority(v) < veh_priority(*blk);
	const float slow = yields ? 1.0f : 2.0f; // the higher-priority one waits longer before it gives way too
	auto hold_here = [&]() {
		v.path_i = v.path.size();
		v.unreachable = true;
		v.arrived = true;
		v.speed = 0.0f;
	};
	if (v.block_stage == 0 && v.block_t > VEH_BLOCK_REPLAN_S * slow) {
		if (v.block_rounds >= VEH_BLOCK_ROUNDS_MAX) {
			hold_here(); // SecPiet 3f: re-planned / backed off too often for this goal (two parked blockers
			return; // sent it to and fro between them for ever)
		}
		if (replan_around(blk)) {
			++v.block_rounds;
			v.block_stage = 1;
			v.block_t = VEH_BLOCK_REPLAN_S * slow + 1e-3f; // re-planning resets nothing of the wait
			v.blocker = blk->id;
		}
		return;
	}
	if (v.block_t > VEH_BLOCK_BACK_S * slow) {
		if (++v.block_replans > VEH_STUCK_TRIES || ++v.block_rounds > VEH_BLOCK_ROUNDS_MAX) {
			hold_here();
			return;
		}
		// Hull fix: after backing off, try passing it on the other side (the committed side led back into it).
		if (v.pass_id == blk->id) {
			v.pass_side = -v.pass_side;
		}
		// Back off: away from it and a little to the right, else straight back, else to either side.
		const float ax = v.x - blk->x, ay = v.y - blk->y;
		const float al = std::max(1e-3f, std::sqrt(ax * ax + ay * ay));
		const float bx = ax / al, by = ay / al;
		const float cand[5][2] = { { bx * 0.7071f - by * 0.7071f, by * 0.7071f + bx * 0.7071f }, { bx, by }, { -by, bx }, { by, -bx },
			{ bx * 0.7071f + by * 0.7071f, by * 0.7071f - bx * 0.7071f } };
		for (const auto &c : cand) {
			const float px = v.x + c[0] * 3.0f, py = v.y + c[1] * 3.0f;
			if (ok_cell(px, py) && veh_cell_cost(cell_of(px, py), own, wide) >= 0.0f && ok_cell(v.x + c[0] * 1.0f, v.y + c[1] * 1.0f)) {
				v.back_x = c[0];
				v.back_y = c[1];
				v.back_t = VEH_BACK_TIME_S;
				break;
			}
		}
		v.block_t = 0.0f;
		v.block_stage = 0;
		if (v.back_t <= 0.0f) {
			replan_around(blk); // nowhere to back off to: at least look for another way
		}
	}
}

// Walkers touching the vehicle: bite it (3 HP/s each before armour), are crushed by tanks / APCs
// moving faster than 1 m/s, are pushed out of the hull. At night with lights on, walkers within
// VEH_LIGHT_LURE_R drift toward it.
void Game::vehicle_contacts(Vehicle &v, float dt) {
	const VehicleInfo &vi = vehicle_info(v.kind);
	// Hull fix: contact / crushing against the hull capsule (query circle: half the length + 0.6 m).
	const HullCapsule hull = vehicle_hull(v);
	const float reach = vehicle_bound_r(v.kind) + 0.6f;
	const bool crush = vi.crushes && v.speed > VEH_CRUSH_SPEED;
	float dmg = 0.0f;
	int contacts = 0, crushed = 0;
	const float mw = static_cast<float>(terrain.w) * CELL - 0.01f, mh = static_cast<float>(terrain.h) * CELL - 0.01f;
	auto touch = [&](int j) {
		const size_t i = static_cast<size_t>(j);
		if (!horde.alive[i]) {
			return;
		}
		const float dx = horde.x[i] - v.x, dy = horde.y[i] - v.y;
		const float d2 = dx * dx + dy * dy;
		if (d2 > reach * reach) {
			return;
		}
		float nx = 0.0f, ny = 0.0f;
		const float d = hull_point_clearance(hull, horde.x[i], horde.y[i], &nx, &ny); // < 0 under the hull
		if (d > 0.6f) {
			return;
		}
		if (crush && d < 0.0f) { // under the hull or tracks
			horde.kill(j);
			++crushed;
			return;
		}
		++contacts;
		dmg += VEH_TOUCH_DPS * dt;
		if (i < zombie_hold_.size()) {
			zombie_hold_[i] = 1;
		}
		horde.attacking[i] = 1;
		horde.heading[i] = yaw_of(-nx, -ny); // facing the hull
		if (d < 0.0f && horde.trench[i] < 0) { // pushed out of the hull (not into a blocked cell, not out of a trench)
			const float px = clampf(horde.x[i] + nx * (0.05f - d), 0.01f, mw), py = clampf(horde.y[i] + ny * (0.05f - d), 0.01f, mh);
			const int c = static_cast<int>(py / CELL) * terrain.w + static_cast<int>(px / CELL);
			if (!is_blocked(c)) {
				horde.x[i] = px;
				horde.y[i] = py;
			}
		}
	};
	if (horde_query_cheaper(reach)) {
		horde.query(v.x, v.y, reach, touch);
	} else {
		for (size_t i = 0; i < horde.capacity(); ++i) {
			touch(static_cast<int>(i));
		}
	}
	v.contacts = contacts;
	if (crushed > 0) {
		add_kills(crushed);
		dmg += v.hp_max * VEH_CRUSH_HP_PCT * 0.01f * static_cast<float>(crushed) / (1.0f - vi.armour); // gore: not reduced by armour
	}
	if (clock.is_night() && v.lights) {
		const float lr = VEH_LIGHT_LURE_R, st = VEH_LIGHT_LURE_SPEED * dt;
		auto lure = [&](int j) {
			const size_t i = static_cast<size_t>(j);
			if (!horde.alive[i] || horde.attacking[i] || horde.trench[i] >= 0) {
				return; // trapped in a trench: the lights cannot pull it out
			}
			const float dx = v.x - horde.x[i], dy = v.y - horde.y[i];
			const float d2 = dx * dx + dy * dy;
			if (d2 > lr * lr || d2 < reach * reach) {
				return;
			}
			const float d = std::sqrt(d2);
			const float px = clampf(horde.x[i] + dx / d * st, 0.01f, mw), py = clampf(horde.y[i] + dy / d * st, 0.01f, mh);
			const int c = static_cast<int>(py / CELL) * terrain.w + static_cast<int>(px / CELL);
			if (!is_blocked(c)) {
				horde.x[i] = px;
				horde.y[i] = py;
			}
		};
		if (horde_query_cheaper(lr)) {
			horde.query(v.x, v.y, lr, lure);
		} else {
			for (size_t i = 0; i < horde.capacity(); ++i) {
				lure(static_cast<int>(i));
			}
		}
	}
	if (dmg > 0.0f) {
		v.hp -= dmg * (1.0f - vi.armour);
		if (v.hp <= 0.0f) {
			vehicle_destroyed(v);
		}
	}
}

void Game::vehicle_destroyed(Vehicle &v) {
	v.hp = 0.0f;
	v.state = VehState::Destroyed;
	v.wreck_t = 0.0f;
	v.speed = 0.0f;
	v.lights = false;
	v.target = v.coax_target = -1;
	v.path.clear();
	v.has_goal = false;
	v.in_bay = false;
	v.home = v.bay = -1;
	wreck_noise_ = 1.0f;
	if (v.inbound) {
		auto it = std::find(req_queue_.begin(), req_queue_.end(), v.req_kind);
		if (it != req_queue_.end()) {
			req_queue_.erase(it);
		}
		v.inbound = false;
	}
	v.mlrs = LauncherState();
	if (v.kind == VehicleKind::FuelTanker && v.tanker.load >= 1.0f) {
		tanker_blasts_.push_back(Vec2{ v.x, v.y });
		wreck_noise_ = TANKER_NOISE;
	}
	v.tanker = TankerState();
	v.post = OutpostState();
	v.crew.clear(); // crew lost
	jobs_dirty_ = true;
	// A squad aboard goes down with it; one walking over just stops.
	for (Squad &q : squads_) {
		if (q.vehicle != v.id) {
			continue;
		}
		for (size_t k = q.soldiers.size(); k-- > 0;) {
			if (q.aboard || q.soldiers[k].aboard) { // inside the hull (also those already climbed in)
				lose_soldier(q, k);
			}
		}
		q.vehicle = 0;
		q.aboard = false;
	}
	squads_.erase(std::remove_if(squads_.begin(), squads_.end(), [](const Squad &q) { return q.soldiers.empty(); }), squads_.end());
	v.squad_aboard = v.squad_loading = 0;
	GameEvent e;
	e.type = GameEvent::VehicleLost;
	e.a = v.id;
	e.name = v.name;
	events.push_back(e);
}

void Game::vehicles_building_lost(int idx) {
	for (Vehicle &v : vehicles_) {
		if (v.home != idx) {
			continue;
		}
		v.home = -1;
		v.bay = -1;
		v.in_bay = false;
		v.on_apron = false;
		if (v.order == VehOrder::Return && v.alive()) {
			v.has_goal = false;
			v.arrived = false;
			v.done_sent = v.done_sent || !v.inbound; // no second "return" done when it just re-parks (an inbound convoy still arrives)
		}
	}
}

// Overlapping hulls (spawned on one spot, pushed by the dead) are pushed apart at VEH_SEPARATION_RATE
// (playtest: per second, not per substep, so fixed and variable time steps behave the same). Never into a
// cell the vehicle may not enter (a gate that is not open, a gate too narrow for it).
void Game::vehicle_separation(float dt) {
	const size_t n = vehicles_.size();
	const float mw = static_cast<float>(terrain.w) * CELL - 0.01f, mh = static_cast<float>(terrain.h) * CELL - 0.01f;
	auto try_move = [&](Vehicle &v, float px, float py) {
		if (v.post.stage != PostStage::Folded) {
			return; // an outpost is anchored: the other one gives way
		}
		px = clampf(px, 0.0f, mw);
		py = clampf(py, 0.0f, mh);
		const int c = static_cast<int>(py / CELL) * terrain.w + static_cast<int>(px / CELL);
		const int32_t si = struct_at[static_cast<size_t>(c)];
		const bool shut_gate = si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind) && structures[static_cast<size_t>(si)].gate_t < 0.9f;
		if (!shut_gate && veh_cell_cost(c, v.home, veh_wide(v.kind)) >= 0.0f) {
			v.x = px;
			v.y = py;
		}
	};
	for (size_t i = 0; i < n; ++i) {
		Vehicle &a = vehicles_[i];
		if (!a.alive() || a.in_bay) {
			continue;
		}
		for (size_t j = i + 1; j < n; ++j) {
			Vehicle &b = vehicles_[j];
			if (!b.alive() || b.in_bay || a.bay_lane || b.bay_lane) {
				continue; // bay fix: no pushing on a bay lane (it pushed vehicles off it, inside the building)
			}
			const float reach = vehicle_bound_r(a.kind) + vehicle_bound_r(b.kind);
			if (std::fabs(b.x - a.x) >= reach || std::fabs(b.y - a.y) >= reach) {
				continue;
			}
			// Hull fix: capsules; apart along the line between their closest points (crossing / exactly on
			// one spot: along the centres, else along x, deterministic).
			float ux = 1.0f, uy = 0.0f;
			const float c = hull_clearance(vehicle_hull(a), vehicle_hull(b), &ux, &uy);
			if (c >= 0.0f) {
				continue;
			}
			const float push = std::min(-c * 0.5f, VEH_SEPARATION_RATE * dt);
			// A moving vehicle is pushed half as much as a parked one (it keeps to its route).
			const bool am = veh_moving(a), bm = veh_moving(b);
			const float wa = am == bm ? 1.0f : (am ? 0.5f : 1.5f), wb = 2.0f - wa;
			try_move(a, a.x - ux * push * wa, a.y - uy * push * wa);
			try_move(b, b.x + ux * push * wb, b.y + uy * push * wb);
		}
	}
}

// ---------------------------------------------------------------- weapons

int Game::vehicle_pick_target(const Vehicle &v, float range, float min_range) const {
	thread_local std::vector<std::pair<float, int32_t>> cands;
	cands.clear();
	const float r2 = range * range, m2 = min_range * min_range;
	auto consider = [&](int j) {
		const size_t i = static_cast<size_t>(j);
		if (!horde.alive[i]) {
			return;
		}
		const float dx = horde.x[i] - v.x, dy = horde.y[i] - v.y;
		const float d2 = dx * dx + dy * dy;
		if (d2 > r2 || d2 < m2 || !walker_seen(i)) {
			return; // vehicles only fire at seen walkers
		}
		cands.emplace_back(d2, j);
	};
	if (horde_query_cheaper(range)) {
		horde.query(v.x, v.y, range, consider);
	} else {
		for (size_t i = 0; i < horde.capacity(); ++i) {
			consider(static_cast<int>(i));
		}
	}
	// Best first: only the nearest 12 are sorted (at most 12 rays). Smoke: not through dense smoke.
	const size_t m = std::min<size_t>(12, cands.size());
	std::partial_sort(cands.begin(), cands.begin() + static_cast<std::ptrdiff_t>(m), cands.end());
	const bool smoky = smoke_.any() && smoke_.near(v.x, v.y, range);
	for (size_t k = 0; k < m; ++k) {
		const size_t i = static_cast<size_t>(cands[k].second);
		if (line_of_sight(v.x, v.y, horde.x[i], horde.y[i]) && !(smoky && smoke_.blocks(v.x, v.y, horde.x[i], horde.y[i]))) {
			return cands[k].second;
		}
	}
	return -1;
}

void Game::vehicle_splash(Vehicle &v, float x, float y, float radius, float dmg_centre, float dmg_edge) {
	int kills = 0;
	auto hit = [&](int j) {
		const size_t i = static_cast<size_t>(j);
		if (!horde.alive[i]) {
			return;
		}
		const float dx = horde.x[i] - x, dy = horde.y[i] - y;
		const float d2 = dx * dx + dy * dy;
		if (d2 > radius * radius) {
			return;
		}
		const float t = std::sqrt(d2) / radius;
		horde.hp[i] -= dmg_centre + (dmg_edge - dmg_centre) * t;
		if (horde.hp[i] <= 0.0f) {
			horde.kill(j);
			++kills;
		}
	};
	if (horde_query_cheaper(radius)) {
		horde.query(x, y, radius, hit);
	} else {
		for (size_t i = 0; i < horde.capacity(); ++i) {
			hit(static_cast<int>(i));
		}
	}
	add_kills(kills);
	v.impact_x = x;
	v.impact_y = y;
	v.impact_t = 0.0f;
}

void Game::vehicle_weapons(Vehicle &v, float dt) {
	const VehicleInfo &vi = vehicle_info(v.kind);
	if (vi.weapon == WEAPON_NONE || (v.kind == VehicleKind::OutpostKit && v.post.stage != PostStage::Up)) {
		v.target = v.coax_target = -1;
		v.turret_yaw = v.yaw;
		return;
	}
	if (vi.weapon == WEAPON_ROCKETS) {
		update_launcher(v, dt); // no gun of its own: fire missions only (game_mlrs.cpp)
		return;
	}
	v.cooldown = std::max(0.0f, v.cooldown - dt);
	v.coax_cooldown = std::max(0.0f, v.coax_cooldown - dt);
	v.retarget -= dt;
	if (v.in_bay) {
		v.target = v.coax_target = -1;
		v.turret_yaw = turn_toward(v.turret_yaw, v.yaw, vi.turret_rate * dt);
		return;
	}
	const float range = weapon_range(vi.weapon);
	const float min_range = vi.weapon == 2 ? TANK_MIN_RANGE : 0.0f;
	auto valid = [&](int t, float rng, float mn) {
		if (t < 0 || static_cast<size_t>(t) >= horde.capacity() || !horde.alive[static_cast<size_t>(t)]) {
			return false;
		}
		const float dx = horde.x[static_cast<size_t>(t)] - v.x, dy = horde.y[static_cast<size_t>(t)] - v.y;
		const float d2 = dx * dx + dy * dy;
		return d2 <= rng * rng && d2 >= mn * mn;
	};
	const bool lost = (v.target >= 0 && !valid(v.target, range, min_range)) || (v.coax_target >= 0 && !valid(v.coax_target, COAX_RANGE, 0.0f));
	if (v.kind == VehicleKind::OutpostKit && v.post.alarm_t <= 0.0f) {
		v.target = -1; // nobody found it yet: it holds its fire and lets them pass
	} else if (lost || v.retarget <= 0.0f) {
		v.retarget = VEH_RETARGET_S + 0.03f * static_cast<float>(v.id % 5);
		v.target = vehicle_pick_target(v, range, min_range);
		v.coax_target = vi.weapon == 2 ? vehicle_pick_target(v, COAX_RANGE, 0.0f) : -1;
	}
	// The turret follows the main target; a tank reloading its gun turns to the coax target.
	int aim = v.target;
	if (vi.weapon == 2 && v.coax_target >= 0 && (v.target < 0 || v.cooldown > 1.0f)) {
		aim = v.coax_target;
	}
	if (aim < 0) {
		v.turret_yaw = turn_toward(v.turret_yaw, v.yaw, vi.turret_rate * 0.5f * dt); // back to the front
		v.turret_pitch *= 0.9f;
		return;
	}
	const size_t ti = static_cast<size_t>(aim);
	const float tx = horde.x[ti], ty = horde.y[ti];
	const float dx = tx - v.x, dy = ty - v.y;
	const float dist = std::sqrt(dx * dx + dy * dy);
	const float want = yaw_of(dx, dy);
	v.turret_yaw = turn_toward(v.turret_yaw, want, vi.turret_rate * dt);
	const float dh = (terrain.height_at(tx, ty) + 1.0f) - (terrain.height_at(v.x, v.y) + 2.2f);
	v.turret_pitch = std::atan2(dh, std::max(1.0f, dist));
	if (std::fabs(wrap_angle(v.turret_yaw - want)) > VEH_ALIGN_TOL) {
		return;
	}
	if (!line_of_sight(v.x, v.y, tx, ty)) {
		if (aim == v.target) {
			v.target = -1;
		} else {
			v.coax_target = -1;
		}
		v.retarget = 0.0f;
		return;
	}
	auto shot = [&](int wkind, float len, bool hit, bool tracer) {
		ShotEvent e;
		e.source = ShotEvent::Vehicle;
		e.turret = v.id;
		e.tier = wkind; // weapon: 0 .50 cal, 1 30 mm, 2 120 mm, 3 coax
		e.ox = v.x;
		e.oy = v.y;
		e.yaw = v.turret_yaw;
		e.length = len;
		e.tracer = tracer;
		e.hit = hit;
		shots.push_back(e);
	};
	if (aim == v.target && v.cooldown <= 0.0f && ammo >= AMMO_PER_SHOT[vi.weapon]) {
		ammo -= AMMO_PER_SHOT[vi.weapon];
		v.firing = 1.0f;
		v.flash = 0.06f;
		++v.rounds;
		if (vi.weapon == 0) {
			v.cooldown = HMG_INTERVAL;
			const bool hit = vehicle_rng_.chance(vi.hit * SmokeField::hit_mult(smoke_depth(v.x, v.y, tx, ty)));
			if (hit) {
				horde.hp[ti] -= HMG_DAMAGE;
				if (horde.hp[ti] <= 0.0f) {
					horde.kill(aim);
					add_kills(1);
					v.target = -1;
					v.retarget = 0.0f;
				}
			}
			shot(0, hit ? dist : range, hit, v.rounds % HMG_TRACER_EVERY == 0);
		} else if (vi.weapon == 1) {
			v.cooldown = CANNON_INTERVAL;
			vehicle_splash(v, tx, ty, CANNON_SPLASH, CANNON_DAMAGE, CANNON_DAMAGE);
			shot(1, dist, true, true);
			if (!horde.alive[ti]) {
				v.target = -1;
				v.retarget = 0.0f;
			}
		} else {
			v.cooldown = TANK_RELOAD;
			v.gun_flash = 0.3f;
			v.flash = 0.15f;
			tank_gun_noise_ = 1.0f;
			vehicle_splash(v, tx, ty, TANK_SPLASH, TANK_DMG_CENTRE, TANK_DMG_EDGE);
			shot(2, dist, true, true);
			if (!horde.alive[ti]) {
				v.target = -1;
				v.retarget = 0.0f;
			}
		}
		return;
	}
	if (vi.weapon == 2 && aim == v.coax_target && v.coax_cooldown <= 0.0f && ammo >= AMMO_PER_SHOT[3]) {
		ammo -= AMMO_PER_SHOT[3];
		v.coax_cooldown = COAX_INTERVAL;
		v.firing = 1.0f;
		v.flash = std::max(v.flash, 0.05f);
		++v.rounds;
		const bool hit = vehicle_rng_.chance(COAX_HIT * SmokeField::hit_mult(smoke_depth(v.x, v.y, tx, ty)));
		if (hit) {
			horde.hp[ti] -= COAX_DAMAGE;
			if (horde.hp[ti] <= 0.0f) {
				horde.kill(aim);
				add_kills(1);
				v.coax_target = -1;
				v.retarget = 0.0f;
			}
		}
		shot(3, hit ? dist : COAX_RANGE, hit, v.rounds % HMG_TRACER_EVERY == 0);
	}
}

// ---------------------------------------------------------------- APC squads

// Squads walking to an APC (load) board it within BOARD_DIST; aboard they ride along (hidden, safe).
void Game::vehicle_squads(float dt) {
	bool any = false;
	for (const Squad &q : squads_) {
		any = any || q.vehicle != 0;
	}
	if (!any) {
		return;
	}
	ensure_friendly();
	for (Squad &q : squads_) {
		if (q.vehicle == 0) {
			continue;
		}
		Vehicle *v = vehicle_mut(q.vehicle);
		if (!v || !v->alive()) {
			squad_off_vehicle(q, nullptr);
			continue;
		}
		if (q.aboard) {
			for (Soldier &so : q.soldiers) {
				so.x = v->x;
				so.y = v->y;
				so.heading = v->yaw;
				so.aboard = true;
				so.inside = true;
				so.state = 4;
				so.target = -1;
			}
			continue;
		}
		bool all = true;
		for (Soldier &so : q.soldiers) {
			if (so.aboard) {
				so.x = v->x;
				so.y = v->y;
				continue;
			}
			so.inside = false;
			so.state = 0;
			const float d = std::hypot(v->x - so.x, v->y - so.y);
			if (d < BOARD_DIST) {
				so.aboard = true;
				so.inside = true;
				so.x = v->x;
				so.y = v->y;
				so.path.clear();
				continue;
			}
			all = false;
			so.tx = v->x;
			so.ty = v->y;
			// Straight at it when the way is open (no building, wall, water or armed mine on the line),
			// else along the friendly field (through own gates).
			bool open = true;
			const int steps = static_cast<int>(d / (CELL * 0.5f)) + 1;
			for (int k = 1; k <= steps && open; ++k) {
				const float f = static_cast<float>(k) / static_cast<float>(steps);
				const int cx = std::max(0, std::min(terrain.w - 1, static_cast<int>((so.x + (v->x - so.x) * f) / CELL)));
				const int cy = std::max(0, std::min(terrain.h - 1, static_cast<int>((so.y + (v->y - so.y) * f) / CELL)));
				open = survivor_walkable(cy * terrain.w + cx) || d * (1.0f - f) < BOARD_DIST;
			}
			if (!open && (std::fabs(so.tx - so.path_tx) > 2.0f || std::fabs(so.ty - so.path_ty) > 2.0f || so.path_ver != friendly_seq_)) {
				plan_survivor_path(so); // friendly field: through own gates
			}
			float left = 0.0f;
			if (open || so.stuck) { // straight at it
				const float st = std::min(SOLDIER_WALK * dt, d);
				so.x += (v->x - so.x) / d * st;
				so.y += (v->y - so.y) / d * st;
				so.heading = yaw_of(v->x - so.x, v->y - so.y);
			} else {
				walk_agent(so, SOLDIER_WALK, dt, left);
			}
		}
		if (all) {
			q.aboard = true;
			v->squad_aboard = q.id;
			v->squad_loading = 0;
			v->order = VehOrder::Move; // holds where it is
			v->a = Vec2{ v->x, v->y };
			v->arrived = true;
			v->done_sent = true;
			v->has_goal = false;
			GameEvent e;
			e.type = GameEvent::VehicleOrderDone;
			e.a = v->id;
			e.key = "load";
			events.push_back(e);
		}
	}
}

// ---------------------------------------------------------------- noise

void Game::noise_parts_3f(float &vehs, float &tank_gun) const {
	vehs = NOISE_VEH_WRECK * wreck_noise_;
	for (const Vehicle &v : vehicles_) {
		if (!vehicle_engine_on(v)) {
			continue; // in a bay, parked at home, or on silent watch
		}
		const VehicleInfo &vi = vehicle_info(v.kind);
		vehs += v.speed > 0.3f ? vi.noise_move : vi.noise_idle;
	}
	tank_gun = NOISE_TANK_GUN * tank_gun_noise_;
}

} // namespace dp
