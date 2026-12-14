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

constexpr int REQ_VEHICLE_FIRST = 3; // requisition kinds 3..6 (game_defence.cpp REQS)
constexpr float SQRT2 = 1.41421356f;

const VehicleInfo VEH[VEH_KINDS] = {
	// id, name, class, CP, crew, HP, armour, off-road, road, weapon, hit, noise move / idle, fuel/h, research,
	// radius, turret rate, hull turn rate, crushes
	{ "patrol_4x4", "Patrol", 0, 90, 2, 400.0f, 0.2f, 7.0f, 13.0f, 0, 0.35f, 25.0f, 8.0f, 2.0f, static_cast<int>(Research::MotorPool), 1.4f,
			150.0f * DEG, 120.0f * DEG, false },
	{ "mrap", "MRAP", 1, 160, 3, 900.0f, 0.5f, 5.0f, 11.0f, 0, 0.45f, 30.0f, 10.0f, 4.0f, static_cast<int>(Research::MotorPool), 1.6f,
			120.0f * DEG, 90.0f * DEG, false },
	{ "apc", "APC", 1, 220, 3, 1300.0f, 0.6f, 5.0f, 12.0f, 1, 0.0f, 35.0f, 12.0f, 4.0f, static_cast<int>(Research::MotorPool), 1.9f,
			60.0f * DEG, 80.0f * DEG, true },
	{ "mbt", "Tank", 2, 400, 4, 4000.0f, 0.9f, 4.0f, 8.0f, 2, 0.0f, 55.0f, 18.0f, 12.0f, static_cast<int>(Research::HeavyArmour), 2.2f,
			40.0f * DEG, 50.0f * DEG, true },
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
	const int32_t home_comp = park_cell >= 0 ? veh_comp_[static_cast<size_t>(park_cell)] : -1;
	auto consider = [&](int x, int y) {
		const int ci = y * W + x;
		if (veh_cell_cost(ci, -1) < 0.0f || (home_comp >= 0 && veh_comp_[static_cast<size_t>(ci)] != home_comp)) {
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
	const float out = depth * 0.5f + 3.0f;
	return Vec2{ p.x + d.x * out, p.y + d.y * out };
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

void Game::vehicle_pick_bay(Vehicle &v) {
	auto taken = [&](int si, int bay) {
		for (const Vehicle &o : vehicles_) {
			if (o.id != v.id && o.alive() && o.home == si && o.bay == bay) {
				return true;
			}
		}
		return false;
	};
	if (v.home >= 0 && v.home < static_cast<int>(structures.size()) && v.bay >= 0 && bay_fits(structures[static_cast<size_t>(v.home)], v.kind) &&
			!taken(v.home, v.bay)) {
		return;
	}
	v.home = -1;
	v.bay = -1;
	int apron_home = -1;
	// Light / medium: garages first, then hangars (keep the big bays for tanks); heavy: hangars only.
	for (int pass = 0; pass < 2 && v.bay < 0; ++pass) {
		const Kind want = pass == 0 ? Kind::Garage : Kind::HeavyHangar;
		for (size_t i = 0; i < structures.size() && v.bay < 0; ++i) {
			const Structure &s = structures[i];
			if (s.kind != want || !bay_fits(s, v.kind)) {
				continue;
			}
			apron_home = apron_home < 0 ? static_cast<int>(i) : apron_home;
			for (int b = 0; b < VEH_BAYS; ++b) {
				if (!taken(static_cast<int>(i), b)) {
					v.home = static_cast<int>(i);
					v.bay = b;
					break;
				}
			}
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

float Game::veh_cell_cost(int cell, int own) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return -1.0f;
	}
	const size_t i = static_cast<size_t>(cell);
	const int32_t si = struct_at[i];
	if (si >= 0) {
		const Structure &s = structures[static_cast<size_t>(si)];
		if (s.kind == Kind::Gate) {
			return 1.0f / ROAD_SPEED; // own gates open as the vehicle passes
		}
		return si == own ? 1.0f : -1.0f; // its own building (the bay)
	}
	if (!mines_.empty() && mines_[i] == 1) {
		return -1.0f; // own armed mines are avoided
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
	if (road == ROAD_ROAD || (si >= 0 && structures[static_cast<size_t>(si)].kind == Kind::Gate)) {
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
			return vi.speed_off * FOREST_SPEED;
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
	if (veh_comp_ok_ && veh_comp_.size() == n && veh_comp_struct_ == structures_version && veh_comp_mines_ == mines_version_) {
		return;
	}
	veh_cost_.resize(n);
	for (size_t i = 0; i < n; ++i) {
		const int32_t si = struct_at[i];
		if (si >= 0) {
			veh_cost_[i] = structures[static_cast<size_t>(si)].kind == Kind::Gate ? 1.0f / ROAD_SPEED : -1.0f; // own gates open
		} else {
			veh_cost_[i] = !mines_.empty() && mines_[i] == 1 ? -1.0f : veh_static_[i]; // own armed mines are avoided
		}
	}
	veh_comp_.assign(n, -1);
	veh_comp_queue_.clear();
	int32_t label = 0;
	for (size_t s0 = 0; s0 < n; ++s0) {
		if (veh_comp_[s0] >= 0 || veh_cost_[s0] < 0.0f) {
			continue;
		}
		veh_comp_[s0] = label;
		veh_comp_queue_.push_back(static_cast<int32_t>(s0));
		while (!veh_comp_queue_.empty()) {
			const int32_t c = veh_comp_queue_.back();
			veh_comp_queue_.pop_back();
			const int cx = c % W, cy = c / W;
			const int32_t nb[4] = { cx > 0 ? c - 1 : -1, cx + 1 < W ? c + 1 : -1, cy > 0 ? c - W : -1, cy + 1 < H ? c + W : -1 };
			for (const int32_t m : nb) {
				if (m >= 0 && veh_comp_[static_cast<size_t>(m)] < 0 && veh_cost_[static_cast<size_t>(m)] >= 0.0f) {
					veh_comp_[static_cast<size_t>(m)] = label;
					veh_comp_queue_.push_back(m);
				}
			}
		}
		++label;
	}
	veh_comp_ok_ = true;
	veh_comp_struct_ = structures_version;
	veh_comp_mines_ = mines_version_;
}

int Game::nearest_veh_cell(float x, float y, int own, int radius) const {
	const int cx = std::max(0, std::min(terrain.w - 1, static_cast<int>(x / CELL)));
	const int cy = std::max(0, std::min(terrain.h - 1, static_cast<int>(y / CELL)));
	int best = -1;
	int best_d = 0;
	for (int oy = -radius; oy <= radius; ++oy) {
		for (int ox = -radius; ox <= radius; ++ox) {
			const int gx = cx + ox, gy = cy + oy;
			if (!terrain.in_bounds(gx, gy) || veh_cell_cost(gy * terrain.w + gx, own) < 0.0f) {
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

int32_t Game::veh_comp_near(float x, float y) const {
	ensure_vehicle_grid();
	const int W = terrain.w, H = terrain.h;
	const int cx = std::max(0, std::min(W - 1, static_cast<int>(x / CELL)));
	const int cy = std::max(0, std::min(H - 1, static_cast<int>(y / CELL)));
	if (veh_comp_[static_cast<size_t>(cy * W + cx)] >= 0) {
		return veh_comp_[static_cast<size_t>(cy * W + cx)];
	}
	for (int oy = -1; oy <= 1; ++oy) { // standing in its bay or a gateway being built: a drivable neighbour
		for (int ox = -1; ox <= 1; ++ox) {
			const int gx = cx + ox, gy = cy + oy;
			if (gx >= 0 && gy >= 0 && gx < W && gy < H && veh_comp_[static_cast<size_t>(gy * W + gx)] >= 0) {
				return veh_comp_[static_cast<size_t>(gy * W + gx)];
			}
		}
	}
	return -1;
}

bool Game::veh_reachable(Vec2 from, Vec2 to) const {
	const int32_t a = veh_comp_near(from.x, from.y);
	const int goal = nearest_veh_cell(to.x, to.y, -1, 3);
	return a >= 0 && goal >= 0 && veh_comp_[static_cast<size_t>(goal)] == a;
}

int Game::veh_nearest_reachable(float sx, float sy, float x, float y) const {
	const int32_t comp = veh_comp_near(sx, sy);
	if (comp < 0) {
		return -1;
	}
	const int W = terrain.w;
	int best = -1;
	float best_d = 0.0f;
	for (size_t i = 0; i < veh_comp_.size(); ++i) {
		if (veh_comp_[i] != comp) {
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

bool Game::veh_route(float sx, float sy, int goal, int own, std::vector<int32_t> &route) const {
	route.clear();
	const int W = terrain.w, H = terrain.h;
	const size_t n = static_cast<size_t>(W * H);
	if (goal < 0 || goal >= W * H || veh_cell_cost(goal, own) < 0.0f || !std::isfinite(sx) || !std::isfinite(sy)) {
		return false;
	}
	const int scx = std::max(0, std::min(W - 1, static_cast<int>(sx / CELL)));
	const int scy = std::max(0, std::min(H - 1, static_cast<int>(sy / CELL)));
	const int start = scy * W + scx;
	if (start == goal) {
		return true;
	}
	ensure_vehicle_grid();
	{
		// Different 4-connected component from the start cell and all its neighbours: no route, no search.
		const int32_t gc = veh_comp_[static_cast<size_t>(goal)];
		bool same = false;
		for (int oy = -1; oy <= 1 && !same; ++oy) {
			for (int ox = -1; ox <= 1 && !same; ++ox) {
				const int x = scx + ox, y = scy + oy;
				same = x >= 0 && y >= 0 && x < W && y < H && veh_comp_[static_cast<size_t>(y * W + x)] == gc;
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
			const float c = veh_cost_[static_cast<size_t>(nc)];
			if (c < 0.0f) {
				continue;
			}
			const bool diag = k >= 4;
			if (diag && (veh_cost_[static_cast<size_t>(cy * W + nx)] < 0.0f || veh_cost_[static_cast<size_t>(ny * W + cx)] < 0.0f)) {
				continue; // no corner cutting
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
bool Game::vehicle_set_goal(Vehicle &v, float x, float y, bool in_bay, const VehicleOrderCheck *planned, bool best_effort) {
	v.has_goal = true;
	v.gx = x;
	v.gy = y;
	v.goal_in_bay = in_bay;
	v.path.clear();
	v.path_i = 0;
	v.path_struct_ver = structures_version;
	v.path_mines_ver = mines_version_;
	v.stuck_t = 0.0f;
	v.stuck_ref = 1e30f;
	v.stuck_tries = 0;
	v.arrived = false;
	float sx = v.x, sy = v.y;
	if (v.in_bay && v.home >= 0 && v.home < static_cast<int>(structures.size())) {
		const Vec2 ap = apron_point(structures[static_cast<size_t>(v.home)], v.bay);
		if (in_bay && std::fabs(x - v.x) < 0.1f && std::fabs(y - v.y) < 0.1f) {
			return true; // already parked there
		}
		sx = ap.x;
		sy = ap.y;
		const int ac = nearest_veh_cell(ap.x, ap.y, v.home, 0);
		if (ac >= 0) {
			v.path.push_back(ac);
		}
	}
	int goal = -1;
	if (in_bay && v.home >= 0 && v.home < static_cast<int>(structures.size())) {
		const Vec2 ap = apron_point(structures[static_cast<size_t>(v.home)], v.bay);
		goal = nearest_veh_cell(ap.x, ap.y, -1, 3);
	} else {
		goal = nearest_veh_cell(x, y, -1, 3);
	}
	std::vector<int32_t> route;
	bool ok = false;
	if (planned && !in_bay && planned->goal_cell == goal) {
		route = planned->cells; // check_vehicle_order already searched this leg (same start, same goal)
		ok = true;
	} else {
		ok = goal >= 0 && veh_route(sx, sy, goal, -1, route);
	}
	v.unreachable = !ok;
	if (!ok && best_effort) {
		// Convoys and returns: drive as close as the roads allow (unreachable stays set: the UI flags it,
		// and a parked return tries again when structures or mines change).
		const int near = veh_nearest_reachable(sx, sy, x, y);
		if (near >= 0 && veh_route(sx, sy, near, -1, route)) {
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
		const Vec2 p = v->home >= 0 ? apron_point(structures[static_cast<size_t>(v->home)], 0) : post_parking_point();
		vehicle_set_goal(*v, p.x, p.y, false, nullptr, true);
	}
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
			order == "unload";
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
	if (order != "return" && !(fuel > 0.0f)) {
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
	float sx = v->x, sy = v->y;
	if (v->in_bay && v->home >= 0 && v->home < static_cast<int>(structures.size())) {
		const Vec2 ap = apron_point(structures[static_cast<size_t>(v->home)], v->bay);
		sx = ap.x;
		sy = ap.y;
	}
	std::vector<int32_t> route;
	const int goal = nearest_veh_cell(a.x, a.y, -1, 3);
	if (goal < 0 || !veh_route(sx, sy, goal, -1, route)) {
		r.reason = "ERR_NO_ROUTE"; // step 3f review: vehicle wording (ERR_UNREACHABLE is the soldiers' walkway text)
		return r;
	}
	for (const int32_t c : route) {
		r.route.push_back(cell_center(c % terrain.w, c / terrain.w));
	}
	r.cells = route;
	r.goal_cell = goal;
	if (order == "patrol") {
		const int goal_b = nearest_veh_cell(b.x, b.y, -1, 3);
		const Vec2 ga = cell_center(goal % terrain.w, goal / terrain.w);
		if (goal_b < 0 || !veh_route(ga.x, ga.y, goal_b, -1, route)) {
			r.reason = "ERR_NO_ROUTE";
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
	if (order == "return") {
		v.order = VehOrder::Return;
		v.has_goal = false; // picked in the update (bay)
		if (v.in_bay) {
			v.arrived = true;
			v.done_sent = true;
		}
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
	if (v.order == VehOrder::Return && v.state == VehState::Parked) {
		return false; // parked at home (apron / by the post)
	}
	return v.still_t < VEH_ENGINE_OFF_S; // silent watch: holding with nothing to shoot
}

bool Game::set_vehicle_lights(int id, bool on) {
	Vehicle *v = vehicle_mut(id);
	if (!v || !v->alive()) {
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
	for (size_t i = 0; i < vehicles_.size(); ++i) {
		update_vehicle(vehicles_[i], dt, game_hours, night);
		if (game_over) {
			return;
		}
	}
	vehicle_separation();
	vehicle_squads(dt);
	// Wrecks go after VEH_WRECK_S.
	vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [](const Vehicle &v) { return !v.alive() && v.wreck_t >= VEH_WRECK_S; }),
			vehicles_.end());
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
	vehicle_goal(v, dt);
	vehicle_drive(v, dt, night);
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
	if (v.speed > 0.3f || v.target >= 0 || v.coax_target >= 0 || v.firing > 0.5f || (v.has_goal && !v.arrived)) {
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
	} else if (v.target >= 0 || v.coax_target >= 0) {
		v.state = VehState::Engaging;
	} else if (v.speed > 0.3f || (v.has_goal && !v.arrived && !v.unreachable)) {
		v.state = VehState::Driving;
	} else {
		v.state = VehState::Parked;
	}
}

// Order logic: where the vehicle should be going now.
void Game::vehicle_goal(Vehicle &v, float dt) {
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
				retry = v.arrived && !v.in_bay && v.unreachable && (v.path_struct_ver != structures_version || v.path_mines_ver != mines_version_);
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
					const Vec2 p = v.home >= 0 ? apron_point(structures[static_cast<size_t>(v.home)], v.id % VEH_BAYS) : post_parking_point();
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
			const bool low = static_cast<float>(ammo) < SORTIE_LOW * static_cast<float>(ammo_cap()) || fuel < SORTIE_LOW * fuel_cap();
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

void Game::vehicle_drive(Vehicle &v, float dt, bool night) {
	const VehicleInfo &vi = vehicle_info(v.kind);
	if (!v.has_goal || v.arrived) {
		v.speed = 0.0f;
		return;
	}
	const int own = v.home;
	// Structures / mines changed: re-plan only when a cell still ahead became impassable.
	// Re-plans are capped per substep (VEH_REPLANS_PER_STEP): without budget the versions stay stale and
	// the check runs again next substep, while the vehicle keeps driving (it never enters a blocked cell).
	if (v.path_struct_ver != structures_version || v.path_mines_ver != mines_version_) {
		bool blocked = false;
		for (size_t k = v.path_i; k < v.path.size() && !blocked; ++k) {
			blocked = veh_cell_cost(v.path[k], own) < 0.0f;
		}
		if (!blocked) {
			v.path_struct_ver = structures_version;
			v.path_mines_ver = mines_version_;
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
		if (si >= 0 && structures[static_cast<size_t>(si)].kind == Kind::Gate) {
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
	{
		const int32_t si = struct_at[static_cast<size_t>(cell_of(v.x, v.y))];
		if (si >= 0 && structures[static_cast<size_t>(si)].kind == Kind::Gate) {
			structures[static_cast<size_t>(si)].veh_hold = 1.5f; // still in the gateway
		}
	}
	// Next waypoint.
	float wx = v.gx, wy = v.gy;
	for (;;) {
		if (v.path_i < v.path.size()) {
			const int c = v.path[v.path_i];
			const Vec2 p = cell_center(c % W, c / W);
			const bool last = v.path_i + 1 == v.path.size();
			if (std::hypot(p.x - v.x, p.y - v.y) < (last ? 0.5f : 1.2f)) {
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
	if (v.path_i >= v.path.size() && (dist < (v.goal_in_bay ? 0.2f : VEH_ARRIVE_M) || v.unreachable)) {
		if (v.goal_in_bay && !v.unreachable && v.home >= 0) {
			float yaw = v.yaw;
			const Vec2 bp = bay_point(structures[static_cast<size_t>(v.home)], v.bay, &yaw);
			v.x = bp.x;
			v.y = bp.y;
			v.yaw = yaw;
			v.in_bay = true;
		}
		v.arrived = true;
		v.speed = 0.0f;
		return;
	}
	// Target speed.
	const int cur = cell_of(v.x, v.y);
	float sp = veh_speed_factor(v, cur);
	if (night && !v.lights && road_at(cur) == 0) {
		sp *= VEH_BLACKOUT_MULT;
	}
	if (!vi.crushes && v.contacts > 0) {
		sp *= VEH_CROWD_MULT;
	}
	if (!(fuel > 0.0f) && !v.inbound) {
		sp *= v.order == VehOrder::Return ? VEH_LIMP_MULT : 0.0f;
	}
	if (wait_gate) {
		sp = 0.0f;
	}
	// Turn the hull toward the waypoint; slow down for sharp turns.
	const float want_yaw = yaw_of(dx, dy);
	const float err = std::fabs(wrap_angle(want_yaw - v.yaw));
	if (dist > 0.05f) {
		v.yaw = turn_toward(v.yaw, want_yaw, vi.turn_rate * dt);
	}
	sp *= std::max(0.25f, std::cos(std::min(err, 1.5f)));
	if (v.speed < sp) {
		v.speed = std::min(sp, v.speed + 3.0f * dt);
	} else {
		v.speed = std::max(sp, v.speed - 6.0f * dt);
	}
	// Progress along the route (cells left + distance to the next one). No progress for 3 s while it
	// wants to move (not waiting at a gate or out of fuel) = stuck: another vehicle holds the goal, or
	// separation keeps pushing it back. Near the goal that counts as arrived; else re-plan, and after
	// VEH_STUCK_TRIES re-plans without progress it holds where it is (unreachable).
	const float remain = static_cast<float>(v.path.size() - std::min(v.path_i, v.path.size())) * CELL + dist;
	if (sp <= 0.0f) {
		v.stuck_t = 0.0f;
		v.stuck_ref = remain;
	} else if (remain < v.stuck_ref - 1.0f) {
		v.stuck_t = 0.0f;
		v.stuck_ref = remain;
		v.stuck_tries = 0;
	} else if ((v.stuck_t += dt) > VEH_STUCK_S) {
		if (remain < 2.0f * vi.radius + 3.0f) {
			if (v.goal_in_bay && v.home >= 0) {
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
			const int tries = v.stuck_tries + 1;
			vehicle_set_goal(v, v.gx, v.gy, v.goal_in_bay); // plan again from here
			v.stuck_tries = tries;
			return;
		}
	}
	if (v.speed <= 0.0f || dist <= 1e-4f) {
		v.speed = std::max(0.0f, v.speed);
		return;
	}
	const float step = std::min(v.speed * dt, dist);
	float nx = v.x + dx / dist * step, ny = v.y + dy / dist * step;
	auto ok_cell = [&](float px, float py) {
		const int c = cell_of(px, py);
		if (c == cur) {
			return true;
		}
		const int32_t si = struct_at[static_cast<size_t>(c)];
		if (si >= 0 && structures[static_cast<size_t>(si)].kind == Kind::Gate && structures[static_cast<size_t>(si)].gate_t < 0.9f) {
			return false; // the gate is still opening
		}
		return veh_cell_cost(c, own) >= 0.0f;
	};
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
	const float moved = std::hypot(nx - v.x, ny - v.y);
	if (v.in_bay && moved > 0.0f) {
		v.in_bay = false; // driving out
	}
	v.x = nx;
	v.y = ny;
	v.speed = moved / dt;
}

// Walkers touching the vehicle: bite it (3 HP/s each before armour), are crushed by tanks / APCs
// moving faster than 1 m/s, are pushed out of the hull. At night with lights on, walkers within
// VEH_LIGHT_LURE_R drift toward it.
void Game::vehicle_contacts(Vehicle &v, float dt) {
	const VehicleInfo &vi = vehicle_info(v.kind);
	const float r = vi.radius;
	const float reach = r + 0.6f;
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
		const float d = std::sqrt(d2);
		if (crush && d < r) { // under the hull or tracks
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
		horde.heading[i] = yaw_of(-dx, -dy);
		if (d < r && d > 1e-3f) { // pushed out of the hull (not into a blocked cell)
			const float px = clampf(v.x + dx / d * (r + 0.05f), 0.01f, mw), py = clampf(v.y + dy / d * (r + 0.05f), 0.01f, mh);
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
			if (!horde.alive[i] || horde.attacking[i]) {
				return;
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
			v.done_sent = true; // no second "return" done when it just re-parks
		}
	}
}

void Game::vehicle_separation() {
	const size_t n = vehicles_.size();
	for (size_t i = 0; i < n; ++i) {
		Vehicle &a = vehicles_[i];
		if (!a.alive() || a.in_bay) {
			continue;
		}
		for (size_t j = i + 1; j < n; ++j) {
			Vehicle &b = vehicles_[j];
			if (!b.alive() || b.in_bay) {
				continue;
			}
			const float dx = b.x - a.x, dy = b.y - a.y;
			const float rr = vehicle_info(a.kind).radius + vehicle_info(b.kind).radius;
			const float d2 = dx * dx + dy * dy;
			if (d2 >= rr * rr) {
				continue;
			}
			const float d = std::sqrt(d2);
			const float ux = d > 1e-3f ? dx / d : 1.0f, uy = d > 1e-3f ? dy / d : 0.0f;
			const float push = std::min(0.5f, (rr - d) * 0.25f);
			auto try_move = [&](Vehicle &v, float px, float py) {
				const int c = static_cast<int>(clampf(py, 0.0f, static_cast<float>(terrain.h) * CELL - 0.01f) / CELL) * terrain.w +
						static_cast<int>(clampf(px, 0.0f, static_cast<float>(terrain.w) * CELL - 0.01f) / CELL);
				const int32_t si = struct_at[static_cast<size_t>(c)];
				const bool shut_gate = si >= 0 && structures[static_cast<size_t>(si)].kind == Kind::Gate && structures[static_cast<size_t>(si)].gate_t < 0.9f;
				if (!shut_gate && veh_cell_cost(c, v.home) >= 0.0f) {
					v.x = px;
					v.y = py;
				}
			};
			try_move(a, a.x - ux * push, a.y - uy * push);
			try_move(b, b.x + ux * push, b.y + uy * push);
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
	// Best first: only the nearest 12 are sorted (at most 12 rays).
	const size_t m = std::min<size_t>(12, cands.size());
	std::partial_sort(cands.begin(), cands.begin() + static_cast<std::ptrdiff_t>(m), cands.end());
	for (size_t k = 0; k < m; ++k) {
		const size_t i = static_cast<size_t>(cands[k].second);
		if (line_of_sight(v.x, v.y, horde.x[i], horde.y[i])) {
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
	if (lost || v.retarget <= 0.0f) {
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
			const bool hit = vehicle_rng_.chance(vi.hit);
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
		const bool hit = vehicle_rng_.chance(COAX_HIT);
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
