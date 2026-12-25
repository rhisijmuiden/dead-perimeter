// Step 3d defence on the walls: requisitions (Command Points) and the troop helicopter, squads of
// soldiers (man_wall / guard / return, walkway patrols, line of sight, rifles and snipers,
// experience, losses), automatic MG turrets and the CIWS. Contract: docs/ARCHITECTURE.md "Step 3d
// contract: defence on the walls".
#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

namespace dp {

static_assert(TROOP_LEG_S == SUPPLY_LEG_S, "the troop helicopter uses the supply flight model (flight_pose)");

namespace {

struct ReqInfo {
	const char *id;
	int cost;
	int soldiers;
	int research; // -1 = none
};
constexpr int REQ_COUNT = 10;
constexpr int REQ_AEROSTAT = 2; // step 3e: not a squad (no soldiers, max 1)
constexpr int REQ_VEHICLE_FIRST = 3; // step 3f: 3..9 = vehicles (VehicleKind + 3), delivered by road convoy
// Vehicles: `soldiers` = crew (they need beds and rations like soldiers).
const ReqInfo REQS[REQ_COUNT] = {
	{ "rifle_squad", REQ_RIFLE_COST, REQ_RIFLE_SIZE, -1 },
	{ "sniper_team", REQ_SNIPER_COST, REQ_SNIPER_SIZE, static_cast<int>(Research::SniperTraining) },
	{ "aerostat", REQ_AEROSTAT_COST, 0, static_cast<int>(Research::Aerostat) },
	{ "patrol_4x4", 90, 2, static_cast<int>(Research::MotorPool) },
	{ "mrap", 160, 3, static_cast<int>(Research::MotorPool) },
	{ "apc", 220, 3, static_cast<int>(Research::MotorPool) },
	{ "mbt", 400, 4, static_cast<int>(Research::HeavyArmour) },
	{ "mlrs", 350, 3, static_cast<int>(Research::Mlrs) },
	{ "fuel_tanker", 60, 1, static_cast<int>(Research::FuelRuns) },
	{ "outpost_kit", 100, 5, static_cast<int>(Research::OutpostKit) },
};

int req_from_id(const std::string &id) {
	if (id.size() > static_cast<size_t>(REQ_ID_MAX_LEN)) {
		return -1;
	}
	for (int i = 0; i < REQ_COUNT; ++i) {
		if (id == REQS[i].id) {
			return i;
		}
	}
	return -1;
}

int experience_for(int kills, int nights) {
	int lvl = 0;
	for (int i = 0; i < 3; ++i) {
		if (kills >= EXP_KILLS[i] || nights >= EXP_NIGHTS[i]) {
			lvl = i + 1;
		}
	}
	return lvl;
}

bool adjacent(int a, int b, int w) {
	return std::abs(a % w - b % w) <= 1 && std::abs(a / w - b / w) <= 1;
}

} // namespace

const char *squad_kind_id(SquadKind k) { return REQS[k == SquadKind::Sniper ? 1 : 0].id; }

const char *requisition_id(int k) { return k >= 0 && k < REQ_COUNT ? REQS[k].id : ""; }

const char *squad_order_name(SquadOrder o) {
	switch (o) {
		case SquadOrder::ManWall:
			return "man_wall";
		case SquadOrder::Guard:
			return "guard";
		default:
			return "return";
	}
}

const char *turret_mode_name(TurretMode m) {
	switch (m) {
		case TurretMode::HordeAlert:
			return "horde_alert";
		case TurretMode::LastLine:
			return "last_line";
		case TurretMode::Hold:
			return "hold";
		default:
			return "auto";
	}
}

const char *soldier_state_name(int state) {
	static const char *const NAMES[5] = { "moving", "patrol", "firing", "guard", "reserve" };
	return state >= 0 && state < 5 ? NAMES[state] : "moving";
}

// ---------------------------------------------------------------- setup

void Game::reset_defence() {
	defence_rng_ = Rng(seed * 0xD1B54A32D192ED03ull + 303u);
	req_queue_.clear();
	troop_ = SupplyFlight();
	troop_kind_ = -1;
	squads_.clear();
	next_squad_id_ = 1;
	squad_numbers_[0] = squad_numbers_[1] = 0;
	zombie_hold_.clear();
}

void Game::debug_add_cp(float amount) {
	if (amount > 0.0f && std::isfinite(amount)) {
		cp = std::min(cp + std::min(amount, 1e6f), 1e6f);
	}
}

void Game::add_kills(int n) {
	if (n > 0) {
		zombies_killed += n;
		add_points(POINTS_PER_KILL * static_cast<float>(n));
		// Balance pass 1: High Command rewards results with a faster supply line.
		rating_kills_ += n;
		while (rating_kills_ >= RATING_KILLS_PER_LEVEL) {
			rating_kills_ -= RATING_KILLS_PER_LEVEL;
			rating_up("RATING_KILLS");
		}
	}
}

// ---------------------------------------------------------------- requisitions

int Game::soldier_count() const {
	int n = vehicle_crew(); // step 3f: vehicle crews are soldiers (beds, rations)
	for (const Squad &q : squads_) {
		n += static_cast<int>(q.soldiers.size());
	}
	return n;
}

int Game::free_beds() const {
	int pending = 0;
	for (const int k : req_queue_) {
		pending += REQS[k].soldiers;
	}
	return housing() - static_cast<int>(survivors.size()) - soldier_count() - pending;
}

std::vector<RequisitionView> Game::requisitions() const {
	std::vector<RequisitionView> out;
	const int beds = free_beds();
	const bool aerostat_taken = aerostat_.present || std::find(req_queue_.begin(), req_queue_.end(), REQ_AEROSTAT) != req_queue_.end();
	// Step 3f: vehicles need a heavy hangar for the tank, and a way in when the base is walled.
	bool hangar = false, gate = false;
	for (const Structure &s : structures) {
		hangar = hangar || s.kind == Kind::HeavyHangar;
		gate = gate || is_gate(s.kind);
	}
	bool walled = false;
	if (!gate && !game_over) {
		const_cast<Game *>(this)->ensure_soldier_field(); // lazily rebuilt cache (logically const)
		walled = soldier_ok_ && !soldier_open_;
	}
	// Step 3f review: a convoy needs a drivable route from the map edge to the apron of a vehicle building
	// it fits or the parking spot by the post (cached routing components: no search). Gates count as open.
	// Playtest: wide vehicles (APC, tank) only through vehicle gates: ERR_GATE_TOO_NARROW when only the
	// narrow way exists.
	auto convoy_route = [&](bool wide, bool heavy) {
		if (veh_reachable(convoy_entry_, post_parking_point(), wide)) {
			return true;
		}
		for (const Structure &s : structures) {
			if ((s.kind == Kind::HeavyHangar || (s.kind == Kind::Garage && !heavy))) {
				for (int b = 0; b < VEH_BAYS; ++b) {
					if (bay_reachable(convoy_entry_, s, b, wide)) {
						return true;
					}
				}
			}
		}
		return false;
	};
	const int veh_slots = static_cast<int>(vehicles_.size()); // alive, inbound and wrecks
	for (int i = 0; i < REQ_COUNT; ++i) {
		const ReqInfo &r = REQS[i];
		RequisitionView v{ r.id, r.cost, r.soldiers, false, "", "" };
		const bool heavy = i >= REQ_VEHICLE_FIRST && vehicle_info(static_cast<VehicleKind>(i - REQ_VEHICLE_FIRST)).cls == 2;
		if (game_over) {
			v.reason = "ERR_GAME_OVER";
		} else if (!research_done(r.research)) {
			v.reason = "ERR_NOT_RESEARCHED";
			v.required = research_info(r.research).id;
		} else if (i == REQ_AEROSTAT && aerostat_taken) {
			v.reason = "ERR_LIMIT_REACHED"; // step 3e: max 1 aerostat (present or on order)
		} else if (heavy && !hangar) {
			v.reason = "ERR_NO_BAY_TYPE"; // step 3f: heavy vehicles need a heavy hangar
		} else if (i >= REQ_VEHICLE_FIRST && walled) {
			v.reason = "ERR_NO_GATE"; // walled base without a gate: a convoy cannot get in
		} else if (i >= REQ_VEHICLE_FIRST && !convoy_route(veh_wide(static_cast<VehicleKind>(i - REQ_VEHICLE_FIRST)), heavy)) {
			// Step 3f review: no drivable way from the map edge to the base; playtest: or only through a
			// normal gate, too narrow for an APC / tank.
			v.reason = veh_wide(static_cast<VehicleKind>(i - REQ_VEHICLE_FIRST)) &&
							convoy_route(false, heavy) ?
					"ERR_GATE_TOO_NARROW" :
					"ERR_NO_ROUTE";
		} else if (i >= REQ_VEHICLE_FIRST && veh_slots >= VEH_MAX) {
			v.reason = "ERR_LIMIT_REACHED";
		} else if (static_cast<int>(req_queue_.size()) >= REQ_QUEUE_MAX) {
			v.reason = "ERR_QUEUE_FULL";
		} else if (r.soldiers > 0 && beds < r.soldiers) { // step 3e: the aerostat needs no beds
			v.reason = "ERR_NO_BEDS";
		} else if (!(cp >= static_cast<float>(r.cost))) { // NaN never affords
			v.reason = "ERR_NO_CP";
		} else {
			v.available = true;
		}
		out.push_back(v);
	}
	return out;
}

bool Game::requisition(const std::string &id) {
	const int k = req_from_id(id);
	if (k < 0 || !requisitions()[static_cast<size_t>(k)].available) {
		return false;
	}
	cp -= static_cast<float>(REQS[k].cost);
	req_queue_.push_back(k);
	if (k >= REQ_VEHICLE_FIRST) {
		deliver_convoy(k); // step 3f: the convoy sets off at once (parallel to the helicopter)
		return true;
	}
	if (troop_.phase == 0) {
		start_troop_flight(); // dispatched at once
	}
	return true;
}

int Game::heli_queue_index() const {
	for (size_t i = 0; i < req_queue_.size(); ++i) {
		if (req_queue_[i] < REQ_VEHICLE_FIRST) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

void Game::start_troop_flight() {
	const int qi = heli_queue_index(); // step 3f: convoys share the queue but not the helicopter
	if (qi < 0 || troop_.phase != 0) {
		return;
	}
	SupplyFlight f;
	f.phase = 1;
	f.from = supply_entry_;
	f.landing = troop_landing(&f.on_helipad, &f.crate, &f.landing_yaw);
	f.x = f.from.x;
	f.y = f.from.y;
	f.alt = SUPPLY_CRUISE_ALT;
	f.yaw = yaw_of(f.landing.x - f.from.x, f.landing.y - f.from.y);
	if (f.crate) {
		f.landing_yaw = f.yaw; // no landing zone on the base side: hovers by the post door, the squad fast-ropes down
	}
	troop_ = f;
	troop_kind_ = req_queue_[static_cast<size_t>(qi)];
	GameEvent e;
	e.type = GameEvent::RequisitionInbound;
	e.key = REQS[troop_kind_].id;
	e.f = TROOP_LEG_S;
	events.push_back(e);
}

// Where the troop helicopter sets the squad down: the roof pad, else the nearest landing zone on the
// base side of the perimeter (never outside a closed ring: the squad could not get in), else it
// hovers over the command post door (a base-side cell next to the post) and the squad fast-ropes
// down (*hover set).
Vec2 Game::troop_landing(bool *on_helipad, bool *hover, float *yaw) {
	ensure_soldier_field();
	bool pad = false, crate = false;
	float y = 0.0f;
	Vec2 at = supply_landing(&pad, &crate, &y);
	const int cell = static_cast<int>(at.y / CELL) * terrain.w + static_cast<int>(at.x / CELL);
	if (!pad && (crate || !base_side(cell))) {
		crate = !find_landing_zone(true, at, y);
		if (crate) {
			at = cp_center();
			if (soldier_ok_) {
				const int g = friendly_global(soldier_goals_[0].cell);
				at = cell_center(g % terrain.w, g / terrain.w);
			}
		}
	}
	*on_helipad = pad;
	*hover = crate;
	*yaw = y;
	return at;
}

void Game::update_troops(float dt) {
	if (troop_.phase == 0) {
		start_troop_flight();
		return;
	}
	troop_.t += dt;
	while (troop_.phase > 0 && troop_.t >= TROOP_LEG_S) {
		troop_.t -= TROOP_LEG_S;
		if (troop_.phase == 1 && !troop_.delivered) {
			troop_.delivered = true;
			deliver_squad();
		}
		if (++troop_.phase > 3) {
			troop_ = SupplyFlight();
			troop_kind_ = -1;
			start_troop_flight(); // the next order, if any (one flight at a time)
			return;
		}
	}
	flight_pose(troop_);
}

void Game::deliver_squad() {
	const int qi = heli_queue_index();
	if (qi < 0) {
		return;
	}
	const int k = req_queue_[static_cast<size_t>(qi)];
	req_queue_.erase(req_queue_.begin() + qi);
	if (k == REQ_AEROSTAT) {
		deliver_aerostat(); // step 3e (game_detect.cpp)
		return;
	}
	Squad q;
	q.id = next_squad_id_++;
	q.kind = k == 1 ? SquadKind::Sniper : SquadKind::Rifle;
	q.number = ++squad_numbers_[k];
	q.name = std::string(k == 1 ? "Sniper Team " : "Rifle Squad ") + std::to_string(q.number);
	q.order = SquadOrder::Return; // default after arrival
	const Vec2 at = troop_.landing;
	// Beside the door (right side of the airframe); straight down on the pad or on the ropes.
	const float side = troop_.on_helipad || troop_.crate ? 0.0f : 3.0f;
	const float bx = at.x + std::cos(troop_.yaw) * side, by = at.y - std::sin(troop_.yaw) * side;
	for (int i = 0; i < REQS[k].soldiers; ++i) {
		Soldier so;
		so.name = person_name(defence_rng_);
		const float a = static_cast<float>(i) * 2.0f * PI / static_cast<float>(REQS[k].soldiers);
		so.x = so.tx = clampf(bx + std::cos(a) * 0.8f, 0.5f, static_cast<float>(terrain.w) * CELL - 0.5f);
		so.y = so.ty = clampf(by + std::sin(a) * 0.8f, 0.5f, static_cast<float>(terrain.h) * CELL - 0.5f);
		so.path_tx = so.path_ty = -1.0f;
		so.heading = troop_.yaw;
		q.soldiers.push_back(so);
	}
	squads_.push_back(q);
	jobs_dirty_ = true; // beds
	friendly_version_ = ~0u; // the landing point may lie outside the friendly field's window
	GameEvent e;
	e.type = GameEvent::SquadArrived;
	e.a = q.id;
	events.push_back(e);
}

// Beds: barracks first, then tents, then the command post / bunker (survivors get what is left).
void Game::assign_soldier_beds(std::vector<int> &room) {
	for (Squad &q : squads_) {
		for (Soldier &so : q.soldiers) {
			so.home = -1;
			for (int pass = 0; pass < 2 && so.home < 0; ++pass) {
				const Kind want = pass == 0 ? Kind::Barracks : Kind::Tent;
				for (size_t i = 0; i < structures.size(); ++i) {
					if (structures[i].kind == want && room[i] > 0) {
						--room[i];
						so.home = static_cast<int>(i);
						break;
					}
				}
			}
		}
	}
}

int Game::debug_spawn_squad(SquadKind kind, float x, float y) {
	const int k = kind == SquadKind::Sniper ? 1 : 0;
	const SupplyFlight keep = troop_;
	troop_ = SupplyFlight();
	troop_.landing = Vec2{ clampf(x, 0.5f, static_cast<float>(terrain.w) * CELL - 0.5f), clampf(y, 0.5f, static_cast<float>(terrain.h) * CELL - 0.5f) };
	troop_.on_helipad = true; // no door offset
	req_queue_.insert(req_queue_.begin(), k);
	deliver_squad();
	troop_ = keep;
	return squads_.back().id;
}

Squad *Game::squad_mut(int id) {
	for (Squad &q : squads_) {
		if (q.id == id) {
			return &q;
		}
	}
	return nullptr;
}

const Squad *Game::squad(int id) const {
	for (const Squad &q : squads_) {
		if (q.id == id) {
			return &q;
		}
	}
	return nullptr;
}

// ---------------------------------------------------------------- walls, line of sight

bool Game::walkway_cell(int cell) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return false;
	}
	const int32_t si = struct_at[static_cast<size_t>(cell)];
	if (si < 0) {
		return false;
	}
	const Structure &s = structures[static_cast<size_t>(si)];
	const int t = std::max(0, std::min(WALL_TIERS, s.tier));
	// Step 3e: a motion sensor clamped on a walkway wall leaves the walkway usable.
	return ((s.kind == Kind::Wall || ((s.kind == Kind::MotionSensor || s.kind == Kind::Searchlight) && s.on_wall)) && WALL_TIER_WALKWAY[t]) ||
			(s.kind == Kind::MgNest && s.on_wall);
}

bool Game::solid_cell(int cell) const {
	const int32_t si = struct_at[static_cast<size_t>(cell)];
	if (si < 0) {
		return false;
	}
	const Structure &s = structures[static_cast<size_t>(si)];
	const int t = std::max(0, std::min(WALL_TIERS, s.tier));
	if (is_gate(s.kind)) {
		return true;
	}
	return (s.kind == Kind::Wall || is_wall_mount(s)) && WALL_TIER_SOLID[t];
}

const uint8_t *Game::los_grid() const {
	const size_t n = static_cast<size_t>(terrain.w) * static_cast<size_t>(terrain.h);
	if (los_ver_ != structures_version || los_tier_ver_ != walls_tier_version || los_grid_.size() != n) {
		los_ver_ = structures_version;
		los_tier_ver_ = walls_tier_version;
		los_grid_.assign(n, 0);
		for (size_t si = 0; si < structures.size(); ++si) {
			const Structure &s = structures[si];
			if (!(s.kind == Kind::Wall || is_gate(s.kind) || is_wall_mount(s))) {
				continue; // only walls, gates and wall mounts can block or thin a ray
			}
			for (int oy = 0; oy < s.h; ++oy) {
				for (int ox = 0; ox < s.w; ++ox) {
					const int c = (s.y + oy) * terrain.w + s.x + ox;
					if (c < 0 || static_cast<size_t>(c) >= n || struct_at[static_cast<size_t>(c)] != static_cast<int32_t>(si)) {
						continue;
					}
					los_grid_[static_cast<size_t>(c)] =
							solid_cell(c) ? 1 : ((s.kind == Kind::Wall || ((s.kind == Kind::MotionSensor || s.kind == Kind::Searchlight) && s.on_wall)) && s.tier == 5 ? 2 : 0);
				}
			}
		}
	}
	return los_grid_.data();
}

bool Game::line_of_sight(float ax, float ay, float bx, float by, bool *see_through) const {
	if (see_through) {
		*see_through = false;
	}
	if (!(std::isfinite(ax) && std::isfinite(ay) && std::isfinite(bx) && std::isfinite(by))) {
		return false;
	}
	const float mw = static_cast<float>(terrain.w) * CELL - 0.001f, mh = static_cast<float>(terrain.h) * CELL - 0.001f;
	ax = clampf(ax, 0.0f, mw);
	ay = clampf(ay, 0.0f, mh);
	bx = clampf(bx, 0.0f, mw);
	by = clampf(by, 0.0f, mh);
	int cx = static_cast<int>(ax / CELL), cy = static_cast<int>(ay / CELL);
	const int ex = static_cast<int>(bx / CELL), ey = static_cast<int>(by / CELL);
	if (std::abs(ex - cx) + std::abs(ey - cy) <= 1) {
		return true; // same or side-by-side cells: nothing strictly between the end cells
	}
	const uint8_t *grid = los_grid();
	const float dx = bx - ax, dy = by - ay;
	const int sx = dx > 0.0f ? 1 : -1, sy = dy > 0.0f ? 1 : -1;
	const float inf = 1e30f;
	const float tdx = dx != 0.0f ? CELL / std::fabs(dx) : inf, tdy = dy != 0.0f ? CELL / std::fabs(dy) : inf;
	float tmx = dx != 0.0f ? ((sx > 0 ? static_cast<float>(cx + 1) * CELL - ax : ax - static_cast<float>(cx) * CELL) / std::fabs(dx)) : inf;
	float tmy = dy != 0.0f ? ((sy > 0 ? static_cast<float>(cy + 1) * CELL - ay : ay - static_cast<float>(cy) * CELL) / std::fabs(dy)) : inf;
	const int max_steps = std::abs(ex - cx) + std::abs(ey - cy) + 2;
	bool thin = false;
	for (int i = 0; i < max_steps && !(cx == ex && cy == ey); ++i) {
		if (tmx < tmy) {
			tmx += tdx;
			cx += sx;
		} else {
			tmy += tdy;
			cy += sy;
		}
		if (cx == ex && cy == ey) {
			break;
		}
		if (!terrain.in_bounds(cx, cy)) {
			break;
		}
		const uint8_t g = grid[cy * terrain.w + cx];
		if (g == 1) {
			return false;
		}
		thin = thin || g == 2;
	}
	if (see_through) {
		*see_through = thin;
	}
	return true;
}

// ---------------------------------------------------------------- orders

OrderCheck Game::check_order(int squad_id, const std::string &order, CellPos from, CellPos to) const {
	OrderCheck r;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (!squad(squad_id)) {
		r.reason = "ERR_UNKNOWN_SQUAD";
		return r;
	}
	if (squad(squad_id)->aboard) {
		r.reason = "ERR_ABOARD"; // step 3f: unload the APC first
		return r;
	}
	if (order == "return") {
		r.valid = true;
		return r;
	}
	if (order != "man_wall" && order != "guard") {
		r.reason = "ERR_UNKNOWN_ORDER";
		return r;
	}
	if (!in_bounds(from)) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	// Soldiers route on the base side only (soldier field, gates closed). Refresh that cache here so
	// the answer matches what the soldiers will do (logically const: a lazily rebuilt cache).
	const_cast<Game *>(this)->ensure_soldier_field();
	// A squad that cannot get to the base side at all (outside a closed ring, no gate) is cut off:
	// say so instead of accepting an order nobody can carry out.
	bool reach = false;
	for (const Soldier &so : squad(squad_id)->soldiers) {
		const int cx = std::max(0, std::min(terrain.w - 1, static_cast<int>(so.x / CELL)));
		const int cy = std::max(0, std::min(terrain.h - 1, static_cast<int>(so.y / CELL)));
		reach = reach || so.on_cell >= 0 || soldier_can_reach_base(cy * terrain.w + cx);
	}
	if (!reach) {
		r.reason = "ERR_SQUAD_CUT_OFF";
		return r;
	}
	if (order == "man_wall") {
		std::vector<CellPos> line;
		bool any_walkway = false, any_stairs = false;
		ensure_stairs();
		line_cells(from, to, line);
		for (const CellPos &c : line) {
			if (!in_bounds(c)) {
				break; // the line simply stops at the map edge
			}
			r.cells.push_back(c);
			if (walkway_cell(cell_index(c))) {
				any_walkway = true;
				for (const StairsEntry &e : stairs_) {
					any_stairs = any_stairs || e.comp == walk_comp(cell_index(c));
				}
				if (walkway_reachable(cell_index(c))) {
					r.walkway.push_back(c);
				}
			}
		}
		if (r.walkway.empty()) {
			// Walkway only on the far side of a closed ring (or none at all).
			r.reason = !any_walkway ? "ERR_NO_WALKWAY" : (any_stairs ? "ERR_UNREACHABLE" : "ERR_NO_STAIRS");
			return r;
		}
		r.valid = true;
		return r;
	}
	// guard: some open ground within GUARD_RADIUS, on the base side.
	bool ground = false;
	for (int oy = -GUARD_RADIUS; oy <= GUARD_RADIUS && !r.valid; ++oy) {
		for (int ox = -GUARD_RADIUS; ox <= GUARD_RADIUS && !r.valid; ++ox) {
			const CellPos c{ from.x + ox, from.y + oy };
			if (in_bounds(c) && ox * ox + oy * oy <= GUARD_RADIUS * GUARD_RADIUS && survivor_walkable(cell_index(c))) {
				ground = true;
				r.valid = base_side(cell_index(c));
			}
		}
	}
	if (!r.valid) {
		r.reason = ground ? "ERR_OUTSIDE_PERIMETER" : "ERR_NO_GROUND";
	}
	r.cells.push_back(from);
	return r;
}

bool Game::wall_run_at(CellPos at, int max_len, CellPos &from, CellPos &to) const {
	if (!in_bounds(at) || max_len < 1) {
		return false;
	}
	auto walk = [&](int x, int y) { return in_bounds(CellPos{ x, y }) && walkway_cell(cell_index(CellPos{ x, y })); };
	// The clicked cell, else the nearest walkway cell around it (a click just beside the wall).
	CellPos c = at;
	if (!walk(c.x, c.y)) {
		bool found = false;
		for (int r = 1; r <= 1 && !found; ++r) {
			for (int oy = -r; oy <= r && !found; ++oy) {
				for (int ox = -r; ox <= r && !found; ++ox) {
					if (walk(at.x + ox, at.y + oy)) {
						c = CellPos{ at.x + ox, at.y + oy };
						found = true;
					}
				}
			}
		}
		if (!found) {
			return false;
		}
	}
	// Longest straight run through c over the four line directions (walls run in 8 directions).
	static const int DIRS[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
	int best = -1, bfw = 0, bbw = 0, bd = 0;
	for (int d = 0; d < 4; ++d) {
		const int dx = DIRS[d][0], dy = DIRS[d][1];
		int fw = 0, bw = 0;
		while (fw < 256 && walk(c.x + (fw + 1) * dx, c.y + (fw + 1) * dy)) {
			++fw;
		}
		while (bw < 256 && walk(c.x - (bw + 1) * dx, c.y - (bw + 1) * dy)) {
			++bw;
		}
		if (fw + bw > best) {
			best = fw + bw;
			bfw = fw;
			bbw = bw;
			bd = d;
		}
	}
	// Cap at max_len cells, centred on the click as far as the run allows.
	while (bfw + bbw + 1 > max_len) {
		if (bfw >= bbw) {
			--bfw;
		} else {
			--bbw;
		}
	}
	const int dx = DIRS[bd][0], dy = DIRS[bd][1];
	from = CellPos{ c.x - bbw * dx, c.y - bbw * dy };
	to = CellPos{ c.x + bfw * dx, c.y + bfw * dy };
	return true;
}

// A walkway cell soldiers can climb onto from the base side (a base-side cell within reach of its
// foot). The soldier field must be current.
bool Game::walkway_reachable(int cell) const {
	// Reinder 2026-12-20: stairs are the only way up. A walkway cell counts when its network has
	// stairs whose foot is on the base side.
	const int c = walk_comp(cell);
	return c >= 0 && static_cast<size_t>(c) < walk_comp_ok_.size() && walk_comp_ok_[static_cast<size_t>(c)] != 0;
}

bool Game::stairs_site(CellPos c) const {
	if (!in_bounds(c) || struct_at[static_cast<size_t>(cell_index(c))] >= 0) {
		return false;
	}
	static const int N4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	for (const auto &d : N4) {
		const CellPos n{ c.x + d[0], c.y + d[1] };
		if (in_bounds(n) && walkway_cell(cell_index(n))) {
			return true;
		}
	}
	return false;
}

void Game::ensure_stairs() const {
	Game *self = const_cast<Game *>(this); // lazily rebuilt caches (logically const)
	self->ensure_soldier_field();
	const size_t n = static_cast<size_t>(terrain.w) * static_cast<size_t>(terrain.h);
	if (stairs_ver_ == structures_version && stairs_tier_ver_ == walls_tier_version && stairs_seq_ == soldier_seq_ && walk_comp_.size() == n) {
		return;
	}
	stairs_ver_ = structures_version;
	stairs_tier_ver_ = walls_tier_version;
	stairs_seq_ = soldier_seq_;
	walk_comp_.assign(n, -1);
	walk_comp_ok_.clear();
	stairs_.clear();
	// Label walkway networks (8-connected) only around walls: start from every walkway cell.
	std::vector<int32_t> stack;
	int comps = 0;
	for (size_t si = 0; si < structures.size(); ++si) {
		const Structure &st = structures[si];
		if (!st.alive() || !(st.kind == Kind::Wall || is_wall_mount(st))) {
			continue;
		}
		const int c0 = cell_index({ st.x, st.y });
		if (walk_comp_[static_cast<size_t>(c0)] >= 0 || !walkway_cell(c0)) {
			continue;
		}
		walk_comp_[static_cast<size_t>(c0)] = comps;
		stack.assign(1, c0);
		while (!stack.empty()) {
			const int c = stack.back();
			stack.pop_back();
			const int cx = c % terrain.w, cy = c / terrain.w;
			for (int oy = -1; oy <= 1; ++oy) {
				for (int ox = -1; ox <= 1; ++ox) {
					if ((ox | oy) == 0 || !terrain.in_bounds(cx + ox, cy + oy)) {
						continue;
					}
					const int nc = (cy + oy) * terrain.w + cx + ox;
					if (walk_comp_[static_cast<size_t>(nc)] < 0 && walkway_cell(nc)) {
						walk_comp_[static_cast<size_t>(nc)] = comps;
						stack.push_back(nc);
					}
				}
			}
		}
		++comps;
	}
	walk_comp_ok_.assign(static_cast<size_t>(comps), 0);
	static const int N4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	for (const Structure &st : structures) {
		if (!st.alive() || st.kind != Kind::Stairs) {
			continue;
		}
		const int sc = cell_index({ st.x, st.y });
		const bool foot = soldier_ok_ && field_entry(soldier_, sc, 1) >= 0 && base_side(sc);
		for (const auto &d : N4) {
			const CellPos nc{ st.x + d[0], st.y + d[1] };
			if (!in_bounds(nc)) {
				continue;
			}
			const int wc = cell_index(nc);
			const int comp = walk_comp_[static_cast<size_t>(wc)];
			if (comp < 0) {
				continue;
			}
			stairs_.push_back({ sc, wc, comp });
			if (foot) {
				walk_comp_ok_[static_cast<size_t>(comp)] = 1;
			}
		}
	}
}

int Game::walk_comp(int cell) const {
	if (cell < 0 || cell >= terrain.w * terrain.h) {
		return -1;
	}
	ensure_stairs();
	return walk_comp_[static_cast<size_t>(cell)];
}

int Game::nearest_stairs(int cell, float x, float y) const {
	const int comp = walk_comp(cell);
	if (comp < 0) {
		return -1;
	}
	int best = -1;
	float best_d = 0.0f;
	for (size_t i = 0; i < stairs_.size(); ++i) {
		const StairsEntry &e = stairs_[i];
		if (e.comp != comp || !(soldier_ok_ && base_side(e.cell))) {
			continue;
		}
		const Vec2 p = cell_center(e.cell % terrain.w, e.cell / terrain.w);
		const float d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
		if (best < 0 || d < best_d) {
			best = static_cast<int>(i);
			best_d = d;
		}
	}
	return best;
}

bool Game::walkway_route(int from, int to, std::vector<int32_t> &out) const {
	out.clear();
	if (from == to) {
		out.push_back(to);
		return true;
	}
	const int comp = walk_comp(from);
	if (comp < 0 || walk_comp(to) != comp) {
		return false;
	}
	// BFS over the network (small: one ring of wall), parents in a local map.
	std::vector<int32_t> queue{ from };
	std::unordered_map<int32_t, int32_t> parent{ { from, -1 } };
	auto parent_of = [&](int c) -> int {
		const auto it = parent.find(c);
		return it == parent.end() ? -2 : it->second;
	};
	bool found = false;
	for (size_t qi = 0; qi < queue.size() && !found; ++qi) {
		const int c = queue[qi];
		const int cx = c % terrain.w, cy = c / terrain.w;
		// Straight neighbours first, so routes follow the wall instead of zig-zagging.
		static const int N8[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 } };
		for (const auto &d : N8) {
			if (!terrain.in_bounds(cx + d[0], cy + d[1])) {
				continue;
			}
			const int nc = (cy + d[1]) * terrain.w + cx + d[0];
			if (walk_comp_[static_cast<size_t>(nc)] != comp || parent_of(nc) != -2) {
				continue;
			}
			parent.emplace(nc, c);
			queue.push_back(nc);
			if (nc == to) {
				found = true;
				break;
			}
		}
	}
	if (!found) {
		return false;
	}
	for (int c = to; c >= 0; c = parent_of(c)) {
		out.push_back(c);
	}
	std::reverse(out.begin(), out.end());
	return true;
}

bool Game::order_squad(int squad_id, const std::string &order, CellPos from, CellPos to) {
	if (order.size() > 16) {
		return false;
	}
	const OrderCheck chk = check_order(squad_id, order, from, to);
	if (!chk.valid) {
		return false;
	}
	Squad *q = nullptr;
	for (Squad &s : squads_) {
		if (s.id == squad_id) {
			q = &s;
		}
	}
	if (q->vehicle != 0) { // step 3f: a new order calls off boarding an APC; whoever climbed in gets out
		Vehicle *v = vehicle_mut(q->vehicle);
		if (v && v->squad_loading == q->id) {
			v->squad_loading = 0;
			if (v->order == VehOrder::Load) {
				vehicle_hold(*v);
			}
		}
		squad_off_vehicle(*q, v);
	}
	for (Soldier &so : q->soldiers) {
		so.target = -1;
		if (so.on_cell < 0) {
			so.climbing = false; // half way up / down the stairs: start from the ground again
			so.climb_cell = -1;
			so.leaving = false;
		}
		so.wpath.clear();
		so.wpath_i = 0;
		so.at_post = false;
		so.pause = 0.0f;
	}
	q->order_cells.clear();
	q->walk_cells.clear();
	q->walk_run.clear();
	if (order == "man_wall") {
		q->order = SquadOrder::ManWall;
		q->order_cells = chk.cells;
		layout_squad(*q);
	} else if (order == "guard") {
		q->order = SquadOrder::Guard;
		q->order_cells.push_back(from);
		// Spots spread round the guard point (about 2 cells out), each on the nearest walkable cell
		// within GUARD_RADIUS.
		const size_t n = q->soldiers.size();
		for (size_t k = 0; k < n; ++k) {
			Soldier &so = q->soldiers[k];
			const float a = static_cast<float>(k) * 2.0f * PI / static_cast<float>(n) + 0.4f;
			const int wx = from.x + static_cast<int>(std::lround(std::cos(a) * (n > 1 ? 2.0f : 0.0f)));
			const int wy = from.y + static_cast<int>(std::lround(std::sin(a) * (n > 1 ? 2.0f : 0.0f)));
			CellPos best = from;
			int best_d = -1;
			for (int oy = -GUARD_RADIUS; oy <= GUARD_RADIUS; ++oy) {
				for (int ox = -GUARD_RADIUS; ox <= GUARD_RADIUS; ++ox) {
					const CellPos c{ from.x + ox, from.y + oy };
					if (!in_bounds(c) || ox * ox + oy * oy > GUARD_RADIUS * GUARD_RADIUS || !survivor_walkable(cell_index(c)) || !base_side(cell_index(c))) {
						continue;
					}
					const int d = (c.x - wx) * (c.x - wx) + (c.y - wy) * (c.y - wy);
					if (best_d < 0 || d < best_d) {
						best_d = d;
						best = c;
					}
				}
			}
			const Vec2 p = cell_center(best.x, best.y);
			so.gx = p.x;
			so.gy = p.y;
		}
	} else {
		q->order = SquadOrder::Return;
	}
	friendly_version_ = ~0u; // targets may lie outside the friendly window (it widens to them)
	return true;
}

// Walkway cells of a man_wall line as they stand now, split into runs of adjacent cells; each
// soldier gets a stretch of one run to patrol. No walkway left: the squad returns.
void Game::layout_squad(Squad &q) {
	q.layout_ver = structures_version;
	q.layout_tier_ver = walls_tier_version;
	q.walk_cells.clear();
	q.walk_run.clear();
	int run = -1, prev = -1;
	for (const CellPos &c : q.order_cells) {
		const int idx = cell_index(c);
		if (!walkway_cell(idx) || !walkway_reachable(idx)) {
			prev = -1;
			continue;
		}
		if (prev < 0 || !adjacent(prev, idx, terrain.w)) {
			++run;
		}
		q.walk_cells.push_back(idx);
		q.walk_run.push_back(run);
		prev = idx;
	}
	if (q.walk_cells.empty()) {
		q.order = SquadOrder::Return;
		q.order_cells.clear();
		for (Soldier &so : q.soldiers) {
			so.leaving = so.on_cell >= 0; // down the stairs, if any are left (soldier_descend)
			so.at_post = false;
		}
		return;
	}
	const int m = static_cast<int>(q.walk_cells.size()), n = std::max(1, static_cast<int>(q.soldiers.size()));
	for (int k = 0; k < static_cast<int>(q.soldiers.size()); ++k) {
		Soldier &so = q.soldiers[static_cast<size_t>(k)];
		int lo = k * m / n, hi = (k + 1) * m / n - 1;
		if (hi < lo) {
			hi = lo = std::min(m - 1, lo);
		}
		const int r = q.walk_run[static_cast<size_t>(lo)];
		while (hi > lo && q.walk_run[static_cast<size_t>(hi)] != r) {
			--hi;
		}
		so.lo = lo;
		so.hi = hi;
		so.dir = 1;
		if (so.on_cell >= 0) {
			// Still on the wall: walk along the run to its stretch if it stands on the same run.
			int j = -1;
			for (int i = 0; i < m; ++i) {
				if (q.walk_cells[static_cast<size_t>(i)] == so.on_cell) {
					j = i;
					break;
				}
			}
			if (j >= 0 && q.walk_run[static_cast<size_t>(j)] == r) {
				so.pi = j;
				so.wpath.clear();
				so.wpath_i = 0;
			} else if (walkway_route(so.on_cell, q.walk_cells[static_cast<size_t>(lo)], so.wpath)) {
				so.wpath_i = 0; // along the wall to its new stretch
				so.pi = lo;
			} else {
				so.leaving = true; // another wall: down the stairs and round
				so.wpath.clear();
				so.pi = lo;
			}
		}
		if (so.on_cell < 0 && !so.leaving) {
			so.pi = lo;
			so.climbing = false;
			so.climb_cell = -1;
		}
	}
}

bool Game::soldier_walk_wpath(Soldier &so, float dt) {
	while (so.wpath_i < so.wpath.size()) {
		const int c = so.wpath[so.wpath_i];
		if (!walkway_cell(c)) {
			so.wpath.clear(); // the wall under the route went: the layout sorts it out
			so.wpath_i = 0;
			return false;
		}
		const Vec2 p = cell_center(c % terrain.w, c / terrain.w);
		const float dx = p.x - so.x, dy = p.y - so.y, d = std::sqrt(dx * dx + dy * dy);
		const float step = SOLDIER_WALK * dt;
		if (d <= step + 0.02f) {
			so.x = p.x;
			so.y = p.y;
			so.on_cell = c;
			++so.wpath_i;
			continue;
		}
		so.x += dx / d * step;
		so.y += dy / d * step;
		so.heading = yaw_of(dx, dy);
		so.anim += step * 2.6f;
		if (d - step < CELL * 0.5f) {
			so.on_cell = c;
		}
		return true;
	}
	so.wpath.clear();
	so.wpath_i = 0;
	return false;
}

bool Game::soldier_descend(Soldier &so, float dt) {
	if (so.on_cell >= 0 && !so.climbing) {
		// Along the wall to the nearest stairs of this network, then down them.
		if (so.wpath.empty()) {
			const int e = nearest_stairs(so.on_cell, so.x, so.y);
			if (e < 0) {
				so.on_cell = -1; // no stairs left: climbs down where it stands
				so.leaving = false;
				so.climb_cell = -1;
				return false;
			}
			const StairsEntry st = stairs_[static_cast<size_t>(e)];
			if (!walkway_route(so.on_cell, st.wall, so.wpath)) {
				so.wpath.assign(1, st.wall);
			}
			so.wpath_i = 0;
		}
		if (soldier_walk_wpath(so, dt)) {
			return true;
		}
		const int e = nearest_stairs(so.on_cell, so.x, so.y);
		if (e < 0 || stairs_[static_cast<size_t>(e)].wall != so.on_cell) {
			so.wpath.clear();
			if (e >= 0) {
				return true; // the stairs moved on (rebuilt): route again next step
			}
			so.on_cell = -1;
			so.leaving = false;
			return false;
		}
		so.climb_cell = so.on_cell;
		so.on_cell = -1;
		so.climbing = true; // stepping down onto the stairs
		const Vec2 foot = cell_center(stairs_[static_cast<size_t>(e)].cell % terrain.w, stairs_[static_cast<size_t>(e)].cell / terrain.w);
		so.tx = foot.x; // the foot of the stairs (the next order sets its own target)
		so.ty = foot.y;
		return true;
	}
	if (so.climbing && so.leaving) {
		const float dx = so.tx - so.x, dy = so.ty - so.y, d = std::sqrt(dx * dx + dy * dy);
		const float step = SOLDIER_WALK * dt;
		if (d > step + 0.05f) {
			so.x += dx / d * step;
			so.y += dy / d * step;
			so.heading = yaw_of(dx, dy);
			so.anim += step * 2.6f;
			return true;
		}
		so.x = so.tx;
		so.y = so.ty;
	}
	so.climbing = false;
	so.climb_cell = -1;
	so.leaving = false;
	so.wpath.clear();
	so.wpath_i = 0;
	so.path.clear();
	so.path_i = 0;
	so.path_tx = so.path_ty = -1.0f; // plan afresh from the foot of the stairs
	return false;
}

// ---------------------------------------------------------------- soldiers

bool Game::horde_query_cheaper(float radius) const {
	if (!horde.hash_valid() || horde.hash_cell <= 0.0f) {
		return false;
	}
	// Buckets visited by the query against slots read by the scan (dead slots are cheap, live ones
	// cost a distance each: weigh them double).
	const float side = 2.0f * (radius + horde.hash_slack()) / horde.hash_cell + 1.0f;
	return side * side < static_cast<float>(horde.capacity()) + 2.0f * static_cast<float>(horde.alive_count);
}

// Rifles take the nearest walker in range, snipers the nearest attacking one first (equal distances:
// lowest slot). From the ground the walker must also be in sight: candidates are tried best first
// (a heap), so only the walkers ahead of the first visible one cost a ray.
void Game::soldier_target(Soldier &so, const Squad &q, float range, bool elevated) {
	const bool sniper = q.kind == SquadKind::Sniper;
	const float r2 = range * range;
	const bool hash = horde_query_cheaper(range);
	// Smoke near: the elevated pick goes through the candidate heap too (a ray per candidate tried).
	const bool smoky = smoke_.any() && smoke_.near(so.x, so.y, range);
	if (elevated && !smoky) {
		int best = -1;
		float best_d2 = r2;
		bool best_attacking = false;
		auto consider = [&](int j) {
			const size_t i = static_cast<size_t>(j);
			if (!horde.alive[i]) {
				return;
			}
			const float dx = horde.x[i] - so.x, dy = horde.y[i] - so.y;
			const float d2 = dx * dx + dy * dy;
			if (d2 > r2) {
				return;
			}
			const bool att = sniper && horde.attacking[i];
			bool better;
			if (best < 0) {
				better = true;
			} else if (att != best_attacking) {
				better = att;
			} else {
				better = d2 < best_d2 || (d2 == best_d2 && j < best);
			}
			if (better) {
				best = j;
				best_d2 = d2;
				best_attacking = att;
			}
		};
		if (hash) {
			horde.query(so.x, so.y, range, consider);
		} else {
			for (size_t i = 0; i < horde.capacity(); ++i) {
				consider(static_cast<int>(i));
			}
		}
		so.target = best;
		return;
	}
	std::vector<LosCandidate> &cands = los_cands_;
	cands.clear();
	auto collect = [&](int j) {
		const size_t i = static_cast<size_t>(j);
		if (!horde.alive[i]) {
			return;
		}
		const float dx = horde.x[i] - so.x, dy = horde.y[i] - so.y;
		const float d2 = dx * dx + dy * dy;
		if (d2 <= r2) {
			cands.push_back(LosCandidate{ d2, j, sniper && horde.attacking[i] != 0 });
		}
	};
	if (hash) {
		horde.query(so.x, so.y, range, collect);
	} else {
		for (size_t i = 0; i < horde.capacity(); ++i) {
			collect(static_cast<int>(i));
		}
	}
	// Max-heap on preference: attacking first (snipers), then nearer, then the lower slot.
	auto worse = [](const LosCandidate &a, const LosCandidate &b) {
		if (a.att != b.att) {
			return b.att;
		}
		return a.d2 > b.d2 || (a.d2 == b.d2 && a.j > b.j);
	};
	std::make_heap(cands.begin(), cands.end(), worse);
	so.target = -1;
	while (!cands.empty()) {
		const LosCandidate c = cands.front();
		std::pop_heap(cands.begin(), cands.end(), worse);
		cands.pop_back();
		const size_t i = static_cast<size_t>(c.j);
		if ((elevated || line_of_sight(so.x, so.y, horde.x[i], horde.y[i])) && !(smoky && smoke_.blocks(so.x, so.y, horde.x[i], horde.y[i]))) {
			so.target = c.j;
			return;
		}
	}
}

void Game::update_soldier(Squad &q, Soldier &so, size_t k, float dt, bool night) {
	so.firing = std::max(0.0f, so.firing - dt * 0.5f);
	so.flash = std::max(0.0f, so.flash - dt);
	so.cooldown = std::max(0.0f, so.cooldown - dt);
	so.retarget -= dt;
	bool can_fire = false;
	auto go_to = [&](float tx, float ty) {
		if (so.tx != tx || so.ty != ty) {
			so.tx = tx;
			so.ty = ty;
		}
		if (so.tx != so.path_tx || so.ty != so.path_ty || so.path_ver != friendly_seq_) {
			plan_soldier_path(so); // base side only: never out through a gate
		}
		float d = 0.0f;
		walk_agent(so, SOLDIER_WALK, dt, d);
		return !so.stuck && so.path_i >= so.path.size() && d <= 0.3f;
	};
	so.inside = false;
	// Off the wall by the stairs first: any order but man_wall, or a stretch on another wall.
	if ((q.order != SquadOrder::ManWall && (so.on_cell >= 0 || so.climbing)) || so.leaving) {
		so.leaving = true;
		if (soldier_descend(so, dt)) {
			so.state = 0;
			so.at_post = false;
			so.target = -1;
			return;
		}
	}
	switch (q.order) {
		case SquadOrder::Return: {
			so.on_cell = -1;
			so.climbing = false;
			so.target = -1;
			const Structure *home = so.home >= 0 && so.home < static_cast<int>(structures.size()) && structures[static_cast<size_t>(so.home)].alive()
					? &structures[static_cast<size_t>(so.home)]
					: nullptr;
			const Vec2 c = home ? home->center() : cp_center();
			const float half_h = home ? static_cast<float>(home->h) * CELL * 0.5f
									 : (cp_idx_ >= 0 ? static_cast<float>(structures[static_cast<size_t>(cp_idx_)].h) * CELL * 0.5f : CELL);
			// By day they wait in front of their bed building (south side), at night they sleep in it.
			const float tx = night ? c.x : c.x + (static_cast<float>(k % 4) - 1.5f) * 0.8f;
			const float ty = night ? c.y : c.y + half_h + 0.9f + static_cast<float>(k / 4) * 0.8f;
			so.at_post = go_to(tx, ty);
			so.inside = night && so.at_post;
			so.state = so.at_post ? 4 : 0;
			return;
		}
		case SquadOrder::Guard: {
			so.on_cell = -1;
			so.climbing = false;
			so.at_post = go_to(so.gx, so.gy);
			can_fire = so.at_post;
			so.state = so.at_post ? 3 : 0;
			break;
		}
		case SquadOrder::ManWall: {
			if (q.walk_cells.empty()) {
				return;
			}
			const int m = static_cast<int>(q.walk_cells.size());
			so.lo = std::max(0, std::min(m - 1, so.lo));
			so.hi = std::max(so.lo, std::min(m - 1, so.hi));
			so.pi = std::max(0, std::min(m - 1, so.pi));
			if (so.on_cell < 0 && !so.climbing) {
				// Up the stairs that serve the stretch (nearest to the soldier), then along the wall.
				const int goal = q.walk_cells[static_cast<size_t>(so.lo)];
				const int e = nearest_stairs(goal, so.x, so.y);
				so.state = 0;
				if (e < 0) {
					break; // no stairs left: the next layout sends the squad back
				}
				const StairsEntry st = stairs_[static_cast<size_t>(e)];
				const Vec2 p = cell_center(st.cell % terrain.w, st.cell / terrain.w);
				if (go_to(p.x, p.y)) {
					so.climbing = true; // at the foot of the stairs: up
					so.climb_cell = st.wall;
					so.pi = so.lo;
					if (!walkway_route(st.wall, goal, so.wpath)) {
						so.wpath.assign(1, goal);
					}
					so.wpath_i = 0;
				}
				break;
			}
			if (so.climbing) {
				const int c = so.climb_cell >= 0 ? so.climb_cell : q.walk_cells[static_cast<size_t>(so.pi)];
				const Vec2 p = cell_center(c % terrain.w, c / terrain.w);
				const float dx = p.x - so.x, dy = p.y - so.y, d = std::sqrt(dx * dx + dy * dy);
				const float step = SOLDIER_WALK * dt;
				if (d <= step + 0.05f) {
					so.x = p.x;
					so.y = p.y;
					so.on_cell = c;
					so.climbing = false;
					so.climb_cell = -1;
					so.path.clear();
					so.path_i = 0;
				} else {
					so.x += dx / d * step;
					so.y += dy / d * step;
					so.heading = yaw_of(dx, dy);
					so.anim += step * 2.6f;
				}
				so.state = 0;
				break;
			}
			// On the wall, still walking from the stairs (or another stretch) to its own.
			if (soldier_walk_wpath(so, dt)) {
				so.state = 0;
				break;
			}
			// On the wall: patrol the stretch, pausing at its ends and to fire.
			so.at_post = true;
			can_fire = true;
			so.state = 1;
			const bool engaged = so.target >= 0 && static_cast<size_t>(so.target) < horde.capacity() && horde.alive[static_cast<size_t>(so.target)];
			if (engaged) {
				break;
			}
			if (so.pause > 0.0f) {
				so.pause -= dt;
				break;
			}
			const int c = q.walk_cells[static_cast<size_t>(so.pi)];
			const Vec2 p = cell_center(c % terrain.w, c / terrain.w);
			const float dx = p.x - so.x, dy = p.y - so.y, d = std::sqrt(dx * dx + dy * dy);
			const float step = SOLDIER_WALK * 0.6f * dt; // patrol pace
			if (d > step + 0.02f) {
				so.x += dx / d * step;
				so.y += dy / d * step;
				so.heading = yaw_of(dx, dy);
				so.anim += step * 2.6f;
				if (d - step < CELL * 0.5f) {
					so.on_cell = c; // past half way: standing on the next cell
				}
				break;
			}
			so.x = p.x;
			so.y = p.y;
			so.on_cell = c;
			if (so.pi < so.lo) {
				++so.pi;
				so.dir = 1;
			} else if (so.pi > so.hi) {
				--so.pi;
				so.dir = -1;
			} else if (so.lo == so.hi) {
				so.pause = PATROL_PAUSE_S;
			} else {
				if ((so.dir > 0 && so.pi >= so.hi) || (so.dir < 0 && so.pi <= so.lo)) {
					so.dir = -so.dir;
					so.pause = PATROL_PAUSE_S;
				}
				so.pi += so.dir;
			}
			break;
		}
	}
	if (!can_fire) {
		so.target = -1;
		return;
	}
	// Fire: rifle / sniper, walkway or tower bonus, line of sight from the ground.
	const bool elevated = so.on_cell >= 0;
	const bool sniper = q.kind == SquadKind::Sniper;
	const float range = (sniper ? SNIPER_RANGE : RIFLE_RANGE) * (elevated ? WALKWAY_RANGE_MULT : 1.0f);
	bool ok = so.target >= 0 && static_cast<size_t>(so.target) < horde.capacity() && horde.alive[static_cast<size_t>(so.target)];
	if (ok) {
		const size_t t = static_cast<size_t>(so.target);
		const float dx = horde.x[t] - so.x, dy = horde.y[t] - so.y;
		ok = dx * dx + dy * dy <= range * range;
	}
	// A lost target (dead, out of range) is replaced at once; with none the soldier looks again
	// when its timer runs out (a search that found nothing is not repeated every substep).
	if ((so.target >= 0 && !ok) || so.retarget <= 0.0f) {
		// Staggered per soldier so a squad does not search in the same substep.
		so.retarget = SOLDIER_RETARGET_S + 0.05f * static_cast<float>(k % 4);
		soldier_target(so, q, range, elevated);
	}
	if (so.target < 0) {
		return;
	}
	const size_t t = static_cast<size_t>(so.target);
	const float dx = horde.x[t] - so.x, dy = horde.y[t] - so.y;
	const float dist = std::sqrt(dx * dx + dy * dy);
	so.aim_yaw = yaw_of(dx, dy);
	so.heading = so.aim_yaw;
	so.state = 2;
	if (so.cooldown > 0.0f || ammo <= 0) {
		return;
	}
	bool see_through = false;
	if (!elevated && !line_of_sight(so.x, so.y, horde.x[t], horde.y[t], &see_through)) {
		so.target = -1; // the walker moved behind a solid wall: look for another next substep
		so.retarget = 0.0f;
		return;
	}
	so.cooldown = sniper ? SNIPER_INTERVAL : RIFLE_INTERVAL;
	--ammo;
	so.firing = 1.0f;
	so.flash = 0.08f;
	float chance = (sniper ? SNIPER_HIT : RIFLE_HIT) + EXP_HIT_PER_LEVEL * static_cast<float>(q.experience) + (elevated ? WALKWAY_HIT_BONUS : 0.0f);
	if (see_through) {
		chance *= SEE_THROUGH_HIT_MULT;
	}
	if ((!light_pools_.empty() && in_searchlight(horde.x[t], horde.y[t])) || in_flare(horde.x[t], horde.y[t])) {
		chance *= SEARCHLIGHT_SOLDIER_MULT; // power-grid pass: a walker caught in a searchlight or under a flare
	}
	chance *= SmokeField::hit_mult(smoke_depth(so.x, so.y, horde.x[t], horde.y[t])); // thin smoke in the line of fire
	chance = clampf(chance, 0.0f, 1.0f);
	const bool hit = defence_rng_.chance(chance);
	if (hit) {
		horde.hp[t] -= sniper ? SNIPER_DAMAGE : RIFLE_DAMAGE;
		if (horde.hp[t] <= 0.0f) {
			horde.kill(so.target);
			add_kills(1);
			++q.kills;
			so.target = -1;
			so.retarget = 0.0f; // next target at once
			const int lvl = experience_for(q.kills, q.nights);
			if (lvl > q.experience) {
				q.experience = lvl;
				GameEvent pe;
				pe.type = GameEvent::SquadPromoted;
				pe.a = q.id;
				pe.b = lvl;
				events.push_back(pe);
			}
		}
	}
	ShotEvent e;
	e.source = ShotEvent::Soldier;
	e.turret = q.id;
	const int32_t on = elevated ? struct_at[static_cast<size_t>(so.on_cell)] : -1;
	e.tier = on >= 0 ? structures[static_cast<size_t>(on)].tier : 0;
	e.on_mg = on >= 0 && structures[static_cast<size_t>(on)].kind == Kind::MgNest; // on a wall-mounted MG deck
	e.ox = so.x;
	e.oy = so.y;
	e.yaw = so.aim_yaw;
	e.length = hit ? dist : range;
	e.tracer = true;
	e.hit = hit;
	shots.push_back(e);
}

void Game::soldier_bites(float dt) {
	const size_t cap = horde.capacity();
	zombie_hold_.assign(cap, 0);
	const float r2 = SOLDIER_BITE_RANGE * SOLDIER_BITE_RANGE;
	for (Squad &q : squads_) {
		for (Soldier &so : q.soldiers) {
			if (so.on_cell >= 0 || so.inside) {
				continue; // on a wall or in bed: out of reach
			}
			auto bite = [&](int j) {
				const size_t i = static_cast<size_t>(j);
				if (!horde.alive[i]) {
					return;
				}
				const float dx = so.x - horde.x[i], dy = so.y - horde.y[i];
				if (dx * dx + dy * dy > r2) {
					return;
				}
				zombie_hold_[i] = 1;
				horde.attacking[i] = 1;
				horde.heading[i] = yaw_of(dx, dy);
				so.hp -= SOLDIER_BITE_DPS * dt;
			};
			if (horde.hash_valid()) {
				horde.query(so.x, so.y, SOLDIER_BITE_RANGE, bite);
			} else {
				for (size_t i = 0; i < cap; ++i) {
					bite(static_cast<int>(i));
				}
			}
		}
	}
	for (Squad &q : squads_) {
		for (size_t k = 0; k < q.soldiers.size();) {
			if (q.soldiers[k].hp <= 0.0f) {
				lose_soldier(q, k);
			} else {
				++k;
			}
		}
	}
}

void Game::lose_soldier(Squad &q, size_t k) {
	GameEvent e;
	e.type = GameEvent::SoldierLost;
	e.a = q.id;
	e.name = q.soldiers[k].name;
	events.push_back(e);
	q.soldiers.erase(q.soldiers.begin() + static_cast<std::ptrdiff_t>(k));
	jobs_dirty_ = true; // a bed is free again
	if (q.order == SquadOrder::ManWall) {
		q.layout_ver = ~0u; // re-spread the rest over the section
	}
}

void Game::update_soldiers(float dt) {
	if (squads_.empty()) {
		if (!zombie_hold_.empty()) {
			zombie_hold_.clear();
		}
		return;
	}
	ensure_soldier_field();
	const bool night = clock.is_night();
	for (Squad &q : squads_) {
		if (q.order == SquadOrder::ManWall && (q.layout_ver != structures_version || q.layout_tier_ver != walls_tier_version)) {
			layout_squad(q);
		}
		if (q.vehicle != 0) {
			continue; // step 3f: boarding / riding an APC (vehicle_squads, game_vehicles.cpp)
		}
		for (size_t k = 0; k < q.soldiers.size(); ++k) {
			update_soldier(q, q.soldiers[k], k, dt, night);
		}
	}
	soldier_bites(dt);
	squads_.erase(std::remove_if(squads_.begin(), squads_.end(), [](const Squad &q) { return q.soldiers.empty(); }), squads_.end());
}

// A structure is being removed (struct_at already cleared): soldiers on a destroyed wall cell fall
// and are lost, on a demolished one they step down; soldiers asleep in a destroyed bed building are
// lost with it.
void Game::soldiers_lost_with(int idx, bool destroyed) {
	if (squads_.empty()) {
		return;
	}
	const Structure &s = structures[static_cast<size_t>(idx)];
	for (Squad &q : squads_) {
		for (size_t k = 0; k < q.soldiers.size();) {
			Soldier &so = q.soldiers[k];
			bool lost = false;
			if (so.on_cell >= 0) {
				const int cx = so.on_cell % terrain.w, cy = so.on_cell / terrain.w;
				if (cx >= s.x && cy >= s.y && cx < s.x + s.w && cy < s.y + s.h) {
					if (destroyed) {
						lost = true;
					} else {
						so.on_cell = -1;
						so.climbing = false;
						so.at_post = false;
					}
				}
			}
			if (so.home == idx) {
				lost = lost || (destroyed && so.inside && !so.aboard); // step 3f: riding in an APC, not in bed
				so.home = -1;
			}
			if (lost) {
				lose_soldier(q, k);
			} else {
				++k;
			}
		}
	}
	squads_.erase(std::remove_if(squads_.begin(), squads_.end(), [](const Squad &q) { return q.soldiers.empty(); }), squads_.end());
}

std::vector<std::pair<size_t, size_t>> Game::soldiers_on_cell(int cell) const {
	std::vector<std::pair<size_t, size_t>> who;
	for (size_t qi = 0; qi < squads_.size(); ++qi) {
		for (size_t k = 0; k < squads_[qi].soldiers.size(); ++k) {
			if (squads_[qi].soldiers[k].on_cell == cell) {
				who.emplace_back(qi, k);
			}
		}
	}
	return who;
}

void Game::soldiers_back_on_cell(int cell, const std::vector<std::pair<size_t, size_t>> &who) {
	if (!walkway_cell(cell)) {
		return; // e.g. a CIWS on the wall, or a low wall back under a demolished MG: they stay down
	}
	for (const auto &w : who) {
		if (w.first < squads_.size() && w.second < squads_[w.first].soldiers.size()) {
			Soldier &so = squads_[w.first].soldiers[w.second];
			so.on_cell = cell;
			so.at_post = true;
		}
	}
}

void Game::defence_dawn() {
	for (Squad &q : squads_) {
		++q.nights;
		const int lvl = experience_for(q.kills, q.nights);
		if (lvl > q.experience) {
			q.experience = lvl;
			GameEvent e;
			e.type = GameEvent::SquadPromoted;
			e.a = q.id;
			e.b = lvl;
			events.push_back(e);
		}
	}
}

// ---------------------------------------------------------------- automatic turrets and CIWS

PlaceCheck Game::can_upgrade_turret(CellPos cell) const {
	PlaceCheck r;
	r.cost = AUTO_TURRET_COST;
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	const Structure *s = structure_at(cell);
	if (!in_bounds(cell)) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	if (!s || s->kind != Kind::MgNest) {
		r.reason = "ERR_NOT_TURRET";
		return r;
	}
	if (s->automatic) {
		r.reason = "ERR_ALREADY_AUTOMATIC";
		return r;
	}
	if (!research_done(Research::AutoTurret)) {
		r.reason = "ERR_NOT_RESEARCHED";
		r.required = research_info(static_cast<int>(Research::AutoTurret)).id;
		return r;
	}
	if (materials < AUTO_TURRET_COST) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.valid = true;
	return r;
}

bool Game::upgrade_turret(CellPos cell) {
	if (!can_upgrade_turret(cell).valid) {
		return false;
	}
	materials -= AUTO_TURRET_COST;
	Structure &s = structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(cell))])];
	s.automatic = true;
	s.auto_state = 0;
	s.auto_t = 0.0f;
	s.mode = TurretMode::Auto;
	s.mode_ok = true;
	jobs_dirty_ = true; // the gunner slot goes (the gunner is reassigned, not hurt)
	ensure_jobs();
	return true;
}

bool Game::set_turret_mode(CellPos cell, const std::string &mode) {
	if (game_over || mode.size() > 16) {
		return false;
	}
	const Structure *cs = structure_at(cell);
	if (!cs || !(cs->kind == Kind::Ciws || cs->kind == Kind::Searchlight || (cs->kind == Kind::MgNest && cs->automatic))) {
		return false;
	}
	TurretMode m;
	if (mode == "auto") {
		m = TurretMode::Auto;
	} else if (mode == "horde_alert") {
		m = TurretMode::HordeAlert;
	} else if (mode == "last_line") {
		m = TurretMode::LastLine;
	} else if (mode == "hold") {
		m = TurretMode::Hold;
	} else {
		return false;
	}
	Structure &s = structures[static_cast<size_t>(struct_at[static_cast<size_t>(cell_index(cell))])];
	s.mode = m;
	s.mode_timer = 0.0f;
	s.mode_ok = m == TurretMode::Auto;
	return true;
}

bool Game::turret_mode_allows(Structure &s, float range, float dt) {
	switch (s.mode) {
		case TurretMode::Auto:
			return true;
		case TurretMode::Hold:
			return false;
		default:
			break;
	}
	s.mode_timer -= dt;
	if (s.mode_timer > 0.0f) {
		return s.mode_ok;
	}
	s.mode_timer = MODE_CHECK_S;
	const Vec2 c = s.center();
	const float r2 = range * range;
	if (s.mode == TurretMode::HordeAlert) {
		int n = 0;
		auto count = [&](int j) {
			const size_t i = static_cast<size_t>(j);
			if (horde.alive[i]) {
				const float dx = horde.x[i] - c.x, dy = horde.y[i] - c.y;
				n += dx * dx + dy * dy <= r2 ? 1 : 0;
			}
		};
		if (horde_query_cheaper(range)) {
			horde.query(c.x, c.y, range, count);
		} else {
			for (size_t i = 0; i < horde.capacity() && n < HORDE_ALERT_COUNT; ++i) {
				count(static_cast<int>(i));
			}
		}
		s.mode_ok = n >= HORDE_ALERT_COUNT;
	} else {
		bool low = false;
		for (const Structure &w : structures) {
			if (low || !(w.kind == Kind::Wall || is_gate(w.kind) || is_wall_mount(w))) {
				continue;
			}
			const Vec2 p = w.center();
			const float dx = p.x - c.x, dy = p.y - c.y;
			low = dx * dx + dy * dy <= r2 && w.hp < LAST_LINE_HP * w.max_hp;
		}
		s.mode_ok = low;
	}
	return s.mode_ok;
}

Vec2 Game::wall_outward(CellPos c, bool flip) const {
	auto wall = [&](int ox, int oy) {
		const Structure *n = structure_at({ c.x + ox, c.y + oy });
		return n && (n->kind == Kind::Wall || is_gate(n->kind) || is_wall_mount(*n));
	};
	const bool ew = wall(-1, 0) || wall(1, 0), ns = wall(0, -1) || wall(0, 1);
	const Vec2 p = cell_center(c.x, c.y), cp = cp_center();
	const float ax = p.x - cp.x, ay = p.y - cp.y; // away from the post
	constexpr float R2 = 0.70710678f;
	Vec2 n{ 0.0f, 0.0f };
	if (ew && !ns) {
		n = { 0.0f, 1.0f };
	} else if (ns && !ew) {
		n = { 1.0f, 0.0f };
	} else if (!ew && !ns && (wall(1, 1) || wall(-1, -1)) != (wall(1, -1) || wall(-1, 1))) {
		n = (wall(1, 1) || wall(-1, -1)) ? Vec2{ R2, -R2 } : Vec2{ R2, R2 }; // a 45 degree wall
	} else {
		// Corner, T-join or a lone cell: the 45 degree direction nearest to "away from the post".
		const float a = (ax == 0.0f && ay == 0.0f) ? 0.0f : std::atan2(ay, ax);
		const float snapped = std::round(a / (PI * 0.25f)) * (PI * 0.25f);
		n = { std::cos(snapped), std::sin(snapped) };
	}
	if (n.x * ax + n.y * ay < 0.0f) {
		n = { -n.x, -n.y };
	}
	return flip ? Vec2{ -n.x, -n.y } : n;
}

void Game::mount_setup(Structure &s) {
	if (!s.on_wall) {
		s.mount_ox = s.mount_oy = 0.0f;
		s.mount_in = false;
		return;
	}
	if (s.kind == Kind::Ciws) {
		ciws_setup(s);
		return;
	}
	if (s.kind != Kind::MgNest) {
		return;
	}
	const Vec2 p = cell_center(s.x, s.y);
	const Vec2 n = wall_outward({ s.x, s.y }, s.mount_in);
	s.mount_ox = n.x * WALL_SPONSON_OUT;
	s.mount_oy = n.y * WALL_SPONSON_OUT;
	const int rounds = s.mg.round_counter;
	s.mg.reset(p.x + s.mount_ox, p.y + s.mount_oy, yaw_of(n.x, n.y));
	s.mg.half_arc = MG_WALL_HALF_ARC;
	s.mg.round_counter = rounds;
}

void Game::ciws_setup(Structure &s) {
	CiwsState &c = s.ciws;
	const Vec2 p = cell_center(s.x, s.y);
	c = CiwsState();
	c.x = p.x;
	c.y = p.y;
	if (s.on_wall) {
		// 240 degrees centred outward, on a sponson outside the wall face (mount_setup).
		const Vec2 n = wall_outward({ s.x, s.y }, s.mount_in);
		s.mount_ox = n.x * WALL_SPONSON_OUT;
		s.mount_oy = n.y * WALL_SPONSON_OUT;
		c.x = p.x + s.mount_ox;
		c.y = p.y + s.mount_oy;
		c.yaw_center = yaw_of(n.x, n.y);
		c.half_arc = CIWS_WALL_HALF_ARC;
	} else {
		c.yaw_center = rotation_to_yaw(s.rotation);
		c.half_arc = PI; // tower: all round
	}
	c.yaw = c.yaw_center;
}

void Game::update_ciws(Structure &s, int idx, float dt) {
	CiwsState &c = s.ciws;
	c.firing = std::max(0.0f, c.firing - dt * 0.5f);
	c.flash = std::max(0.0f, c.flash - dt);
	if (c.overheated) {
		c.heat -= dt / CIWS_COOL_S;
		if (c.heat <= 0.0f) {
			c.heat = 0.0f;
			c.overheated = false;
		}
	}
	const bool allowed = s.powered && !c.overheated && turret_mode_allows(s, CIWS_RANGE, dt);
	const float r2 = CIWS_RANGE * CIWS_RANGE;
	// Arc test without atan2: the angle to the centre line is within half_arc when
	// dot(d, u) >= |d| cos(half_arc), compared squared.
	const bool full = c.half_arc >= PI;
	const Vec2 u = yaw_dir(c.yaw_center);
	const float ch = std::cos(c.half_arc), ch2 = ch * ch;
	auto in_arc = [&](float px, float py) {
		const float dx = px - c.x, dy = py - c.y;
		const float d2 = dx * dx + dy * dy;
		if (!(d2 <= r2 && d2 > 0.01f)) {
			return false;
		}
		if (full) {
			return true;
		}
		const float dot = dx * u.x + dy * u.y;
		return dot >= 0.0f ? (ch <= 0.0f || dot * dot >= ch2 * d2) : (ch < 0.0f && dot * dot <= ch2 * d2);
	};
	auto valid = [&](int t) {
		return t >= 0 && static_cast<size_t>(t) < horde.capacity() && horde.alive[static_cast<size_t>(t)] && in_arc(horde.x[static_cast<size_t>(t)], horde.y[static_cast<size_t>(t)]);
	};
	// Densest group: the grid cell with the most walkers in range and arc (ties: nearest); the
	// target is the nearest walker in that cell.
	// Smoke: a group whose nearest walker is behind dense smoke is not picked (one ray per group).
	const bool smoky = smoke_.any() && smoke_.near(c.x, c.y, CIWS_RANGE);
	auto hidden = [&](int j) { return smoky && smoke_.blocks(c.x, c.y, horde.x[static_cast<size_t>(j)], horde.y[static_cast<size_t>(j)]); };
	auto pick = [&]() {
		int best_target = -1, best_n = 0;
		float best_d2 = 0.0f;
		const int w = terrain.w;
		if (horde.hash_valid() && horde.hash_w == terrain.w && horde.hash_cell == CELL) {
			const float rad = CIWS_RANGE + horde.hash_slack();
			const int x0 = std::max(0, static_cast<int>((c.x - rad) / CELL)), x1 = std::min(horde.hash_w - 1, static_cast<int>((c.x + rad) / CELL));
			const int y0 = std::max(0, static_cast<int>((c.y - rad) / CELL)), y1 = std::min(horde.hash_h - 1, static_cast<int>((c.y + rad) / CELL));
			for (int by = y0; by <= y1; ++by) {
				// Buckets outside the widened circle hold nobody in range: clip the row to it.
				const float ry0 = static_cast<float>(by) * CELL - c.y, ry1 = ry0 + CELL;
				const float ny = ry0 > 0.0f ? ry0 : (ry1 < 0.0f ? -ry1 : 0.0f);
				const float span2 = rad * rad - ny * ny;
				if (span2 < 0.0f) {
					continue;
				}
				const float span = std::sqrt(span2);
				const int bx0 = std::max(x0, static_cast<int>((c.x - span) / CELL)), bx1 = std::min(x1, static_cast<int>((c.x + span) / CELL));
				for (int bx = bx0; bx <= bx1; ++bx) {
					const size_t b = static_cast<size_t>(by * horde.hash_w + bx);
					const int k0 = horde.bucket_start[b], k1 = horde.bucket_start[b + 1];
					if (k1 - k0 < std::max(1, best_n)) {
						continue; // cannot beat the best
					}
					int n = 0, near = -1;
					float near_d2 = 0.0f;
					for (int k = k0; k < k1; ++k) {
						const int j = horde.bucket_items[static_cast<size_t>(k)];
						const size_t i = static_cast<size_t>(j);
						if (!horde.alive[i] || !in_arc(horde.x[i], horde.y[i])) {
							continue;
						}
						++n;
						const float dx = horde.x[i] - c.x, dy = horde.y[i] - c.y, d2 = dx * dx + dy * dy;
						if (near < 0 || d2 < near_d2) {
							near = j;
							near_d2 = d2;
						}
					}
					if ((n > best_n || (n == best_n && n > 0 && near_d2 < best_d2)) && !hidden(near)) {
						best_n = n;
						best_d2 = near_d2;
						best_target = near;
					}
				}
			}
			return best_target;
		}
		// No hash (few walkers): count per grid cell over the walkers in range.
		std::vector<int32_t> &sc = query_scratch_;
		sc.clear();
		for (size_t i = 0; i < horde.capacity(); ++i) {
			if (horde.alive[i] && in_arc(horde.x[i], horde.y[i])) {
				sc.push_back(static_cast<int32_t>(i));
			}
		}
		auto cell_of = [&](int32_t j) { return static_cast<int>(horde.y[static_cast<size_t>(j)] / CELL) * w + static_cast<int>(horde.x[static_cast<size_t>(j)] / CELL); };
		std::sort(sc.begin(), sc.end(), [&](int32_t a, int32_t b) {
			const int ca = cell_of(a), cb = cell_of(b);
			return ca != cb ? ca < cb : a < b;
		});
		for (size_t a = 0; a < sc.size();) {
			size_t b = a;
			int near = -1;
			float near_d2 = 0.0f;
			while (b < sc.size() && cell_of(sc[b]) == cell_of(sc[a])) {
				const size_t i = static_cast<size_t>(sc[b]);
				const float dx = horde.x[i] - c.x, dy = horde.y[i] - c.y, d2 = dx * dx + dy * dy;
				if (near < 0 || d2 < near_d2) {
					near = sc[b];
					near_d2 = d2;
				}
				++b;
			}
			const int n = static_cast<int>(b - a);
			if ((n > best_n || (n == best_n && near_d2 < best_d2)) && !hidden(near)) {
				best_n = n;
				best_d2 = near_d2;
				best_target = near;
			}
			a = b;
		}
		return best_target;
	};
	c.retarget -= dt;
	if (!allowed) {
		c.target = -1;
	} else if ((c.target >= 0 && !valid(c.target)) || c.retarget <= 0.0f) {
		// Every 0.5 s, or at once when the target is lost; an empty search waits for the timer.
		c.target = pick();
		c.retarget = 0.5f;
	}
	const bool engaged = allowed && c.target >= 0;
	c.spin = clampf(c.spin + (engaged ? dt / CIWS_SPIN_UP_S : -dt / CIWS_SPIN_DOWN_S), 0.0f, 1.0f);
	bool fired = false;
	if (engaged) {
		size_t t = static_cast<size_t>(c.target);
		const float want = yaw_of(horde.x[t] - c.x, horde.y[t] - c.y);
		const float diff = wrap_angle(want - c.yaw), step = CIWS_YAW_RATE * dt;
		c.yaw = std::fabs(diff) <= step ? want : wrap_angle(c.yaw + (diff > 0.0f ? step : -step));
		if (c.spin >= 1.0f && std::fabs(wrap_angle(want - c.yaw)) <= CIWS_ALIGN_TOL && ammo > 0) {
			fired = true;
			c.fire_acc += dt * CIWS_ROUNDS_PER_S;
			int kills = 0;
			const float hit_p = smoky ? CIWS_HIT * SmokeField::hit_mult(smoke_.depth(c.x, c.y, horde.x[t], horde.y[t])) : CIWS_HIT;
			while (c.fire_acc >= 1.0f && ammo > 0) {
				if (!horde.alive[t]) {
					// Next walker in the same group: nearest to the old target, if still in reach.
					const float ox = horde.x[t], oy = horde.y[t];
					int nb = -1;
					float nd2 = 9.0f;
					auto near = [&](int j) {
						const size_t i = static_cast<size_t>(j);
						if (horde.alive[i] && in_arc(horde.x[i], horde.y[i])) {
							const float dx = horde.x[i] - ox, dy = horde.y[i] - oy, d2 = dx * dx + dy * dy;
							if (d2 < nd2) {
								nd2 = d2;
								nb = j;
							}
						}
					};
					if (horde.hash_valid()) {
						horde.query(ox, oy, 3.0f, near);
					} else {
						for (size_t i = 0; i < horde.capacity(); ++i) {
							near(static_cast<int>(i));
						}
					}
					if (nb < 0) {
						c.target = -1;
						c.retarget = 0.0f; // the group is gone: pick the next one next substep
						break;
					}
					c.target = nb;
					t = static_cast<size_t>(nb);
				}
				c.fire_acc -= 1.0f;
				--ammo;
				++c.round_counter;
				const bool hit = defence_rng_.chance(hit_p); // own stream: CIWS fire must not shift horde spawns
				if (hit) {
					horde.hp[t] -= CIWS_DAMAGE;
					if (horde.hp[t] <= 0.0f) {
						horde.kill(static_cast<int>(t));
						++kills;
					}
				}
				if (c.round_counter % CIWS_TRACER_EVERY == 0) {
					const float dx = horde.x[t] - c.x, dy = horde.y[t] - c.y;
					ShotEvent e;
					e.source = ShotEvent::Ciws;
					e.turret = idx;
					e.ox = c.x;
					e.oy = c.y;
					e.yaw = c.yaw;
					e.tracer = true;
					e.hit = hit;
					e.length = hit ? std::sqrt(dx * dx + dy * dy) : CIWS_RANGE;
					shots.push_back(e);
				}
			}
			add_kills(kills);
			c.firing = 1.0f;
			c.flash = 0.06f;
			c.heat += dt / CIWS_OVERHEAT_S;
			if (c.heat >= 1.0f) {
				c.heat = 1.0f;
				c.overheated = true; // CIWS_COOL_S to cool down, no fire meanwhile
			}
		}
	}
	if (!fired) {
		c.fire_acc = 0.0f;
		if (!c.overheated) {
			c.heat = std::max(0.0f, c.heat - dt / CIWS_COOL_S);
		}
	}
}

void Game::noise_parts_3d(float &rifles, float &ciws) const {
	rifles = ciws = 0.0f;
	for (const Squad &q : squads_) {
		const float per = q.kind == SquadKind::Sniper ? NOISE_SNIPER : NOISE_RIFLE;
		for (const Soldier &so : q.soldiers) {
			rifles += per * so.firing;
		}
	}
	for (const Structure &s : structures) {
		if (s.kind == Kind::Ciws) {
			ciws += NOISE_CIWS * s.ciws.firing;
		}
	}
}

} // namespace dp
