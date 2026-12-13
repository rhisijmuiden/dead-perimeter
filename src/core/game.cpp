#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace dp {

KindInfo kind_info(Kind k) {
	switch (k) {
		case Kind::Wall:
			return { 5, 100.0f, "wall" };
		case Kind::Gate:
			return { 20, 150.0f, "gate" };
		case Kind::MgNest:
			return { 80, 200.0f, "mg_nest" };
		case Kind::Generator:
			return { 60, 150.0f, "generator" };
		case Kind::Pole:
			return { 4, 40.0f, "pole" };
		case Kind::CommandPost:
			return { 0, 500.0f, "command_post" };
		default:
			return { 0, 0.0f, "" };
	}
}

Kind kind_from_name(const std::string &name) {
	if (name == "wall") {
		return Kind::Wall;
	}
	if (name == "gate") {
		return Kind::Gate;
	}
	if (name == "mg_nest") {
		return Kind::MgNest;
	}
	if (name == "generator") {
		return Kind::Generator;
	}
	if (name == "pole") {
		return Kind::Pole;
	}
	return Kind::None;
}

const char *terrain_name(Terrain t) {
	switch (t) {
		case Terrain::Grass:
			return "grass";
		case Terrain::Forest:
			return "forest";
		case Terrain::Water:
			return "water";
		case Terrain::Road:
			return "road";
		case Terrain::House:
			return "house";
		case Terrain::Sand:
			return "grass"; // contract has no "sand"; banks behave like grass
	}
	return "grass";
}

namespace {

bool blocks_movement(Kind k, const Structure &s) {
	switch (k) {
		case Kind::Wall:
		case Kind::MgNest:
		case Kind::Generator:
		case Kind::CommandPost:
			return true;
		case Kind::Gate:
			return !(s.gate_open && s.gate_t > 0.9f);
		default:
			return false;
	}
}

float terrain_cost(Terrain t) {
	switch (t) {
		case Terrain::Grass:
			return 1.0f;
		case Terrain::Forest:
			return 1.5f;
		case Terrain::Sand:
			return 1.2f;
		case Terrain::Road:
			return 0.9f;
		default:
			return -1.0f;
	}
}

} // namespace

// ---------------------------------------------------------------- setup

void Game::new_game(uint64_t p_seed) {
	seed = p_seed;
	rng_ = Rng(p_seed * 0x2545F4914F6CDD1Dull + 17u);
	generate_terrain(terrain, p_seed);
	horde.clear();
	structures.clear();
	struct_at.assign(static_cast<size_t>(terrain.w * terrain.h), -1);
	rubble.clear();
	power_nodes.clear();
	power_node_struct.clear();
	power_links.clear();
	events.clear();
	shots.clear();
	clock = DayClock();
	noise = NoiseLevel();
	materials = START_MATERIALS;
	fuel = START_FUEL;
	ammo = START_AMMO;
	zombies_killed = 0;
	walls_breached = 0;
	game_over = false;
	flow_dirty_ = true;
	power_dirty_ = true;
	gate_auto_ = true;
	construction_ = 0.0f;
	out_of_ammo_sent_ = false;
	out_of_fuel_sent_ = false;
	wanderer_times_.clear();
	place_command_post();
	// A few wanderers for the rest of day 1.
	const int n = rng_.range_i(2, 6);
	for (int i = 0; i < n; ++i) {
		wanderer_times_.push_back(rng_.range(clock.minutes + 30.0f, NIGHT_START_MIN - 60.0f));
	}
	++structures_version;
	++trees_version;
	++power_version;
	rebuild_flow();
}

void Game::place_command_post() {
	// Most open buildable spot near the centre: count buildable cells around candidates.
	// TODO(DevPiet): brute force ~900 candidates x 625 cells; fine once per game.
	const int cx = terrain.w / 2, cy = terrain.h / 2;
	float best_score = -1e9f;
	CellPos best{ cx, cy };
	for (int y = cy - 30; y <= cy + 30; y += 2) {
		for (int x = cx - 30; x <= cx + 30; x += 2) {
			bool ok = true;
			for (int oy = 0; oy < 2 && ok; ++oy) {
				for (int ox = 0; ox < 2 && ok; ++ox) {
					const Terrain t = terrain.at(x + ox, y + oy);
					ok = t == Terrain::Grass || t == Terrain::Sand;
				}
			}
			if (!ok) {
				continue;
			}
			int open = 0;
			for (int oy = -12; oy <= 12; ++oy) {
				for (int ox = -12; ox <= 12; ++ox) {
					if (!terrain.in_bounds(x + ox, y + oy)) {
						continue;
					}
					const Terrain t = terrain.at(x + ox, y + oy);
					if (t == Terrain::Grass || t == Terrain::Sand || t == Terrain::Road) {
						++open;
					}
				}
			}
			const float d = std::sqrt(static_cast<float>((x - cx) * (x - cx) + (y - cy) * (y - cy)));
			const float score = static_cast<float>(open) - d * 3.0f;
			if (score > best_score) {
				best_score = score;
				best = CellPos{ x, y };
			}
		}
	}
	cp_cell_ = best;
	const int idx = add_structure(Kind::CommandPost, best, 0);
	Structure &s = structures[static_cast<size_t>(idx)];
	s.w = 2;
	s.h = 2;
	for (int oy = 0; oy < 2; ++oy) {
		for (int ox = 0; ox < 2; ++ox) {
			terrain.clear_trees(best.x + ox, best.y + oy);
			struct_at[static_cast<size_t>(cell_index({ best.x + ox, best.y + oy }))] = idx;
		}
	}
}

// ---------------------------------------------------------------- structures

const Structure *Game::structure_at(CellPos c) const {
	if (!in_bounds(c)) {
		return nullptr;
	}
	const int32_t i = struct_at[static_cast<size_t>(cell_index(c))];
	return i >= 0 ? &structures[static_cast<size_t>(i)] : nullptr;
}

bool Game::cell_buildable(CellPos c) const {
	if (!in_bounds(c)) {
		return false;
	}
	const size_t i = static_cast<size_t>(cell_index(c));
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water || t == Terrain::House) {
		return false;
	}
	return struct_at[i] < 0;
}

int Game::add_structure(Kind k, CellPos c, int rotation) {
	Structure s;
	s.kind = k;
	s.x = c.x;
	s.y = c.y;
	s.rotation = ((rotation % 8) + 8) % 8;
	s.max_hp = kind_info(k).hp;
	s.hp = s.max_hp;
	if (k == Kind::MgNest) {
		const Vec2 p = cell_center(c.x, c.y);
		s.mg.reset(p.x, p.y, rotation_to_yaw(s.rotation));
	}
	// Reuse a dead slot.
	int idx = -1;
	for (size_t i = 0; i < structures.size(); ++i) {
		if (!structures[i].alive()) {
			idx = static_cast<int>(i);
			break;
		}
	}
	if (idx < 0) {
		idx = static_cast<int>(structures.size());
		structures.push_back(s);
	} else {
		structures[static_cast<size_t>(idx)] = s;
	}
	struct_at[static_cast<size_t>(cell_index(c))] = idx;
	if (terrain.clear_trees(c.x, c.y)) {
		++trees_version;
	}
	rubble.erase(std::remove(rubble.begin(), rubble.end(), c), rubble.end());
	flow_dirty_ = true;
	++structures_version;
	rebuild_power_nodes(); // so get_power_links() is right immediately, even while paused
	return idx;
}

void Game::remove_structure(int idx, bool destroyed) {
	Structure &s = structures[static_cast<size_t>(idx)];
	const Kind k = s.kind;
	for (int oy = 0; oy < s.h; ++oy) {
		for (int ox = 0; ox < s.w; ++ox) {
			struct_at[static_cast<size_t>(cell_index({ s.x + ox, s.y + oy }))] = -1;
		}
	}
	const CellPos c = s.cell();
	s.kind = Kind::None;
	flow_dirty_ = true;
	++structures_version;
	rebuild_power_nodes();
	if (destroyed) {
		if (k == Kind::Wall || k == Kind::Gate) {
			rubble.push_back(c);
			++walls_breached;
			GameEvent e;
			e.type = GameEvent::WallBreached;
			e.cell = c;
			events.push_back(e);
		}
		GameEvent e;
		e.type = GameEvent::StructureDestroyed;
		e.cell = c;
		e.kind = k;
		events.push_back(e);
		if (k == Kind::CommandPost) {
			trigger_game_over("GAME_OVER_COMMAND_POST_LOST");
		}
	}
}

void Game::damage_structure(int idx, float dmg) {
	Structure &s = structures[static_cast<size_t>(idx)];
	s.hp -= dmg;
	++walls_hp_version;
	flow_hp_dirty_ = true;
	if (s.hp <= 0.0f) {
		remove_structure(idx, true);
	}
}

WallPreview Game::preview_wall_line(CellPos from, CellPos to) const {
	WallPreview p;
	int dx = to.x - from.x, dy = to.y - from.y;
	const int adx = std::abs(dx), ady = std::abs(dy);
	int n, sx = 0, sy = 0;
	// Snap to straight or 45 degrees.
	if (adx > 2 * ady) {
		n = adx;
		sx = dx > 0 ? 1 : -1;
	} else if (ady > 2 * adx) {
		n = ady;
		sy = dy > 0 ? 1 : -1;
	} else {
		n = (adx + ady) / 2;
		sx = dx > 0 ? 1 : -1;
		sy = dy > 0 ? 1 : -1;
	}
	p.valid = !game_over;
	for (int i = 0; i <= n; ++i) {
		const CellPos c{ from.x + sx * i, from.y + sy * i };
		if (!in_bounds(c)) {
			p.valid = false;
			break;
		}
		const Structure *s = structure_at(c);
		if (s && (s->kind == Kind::Wall || s->kind == Kind::Gate)) {
			continue; // already walled: free
		}
		p.cells.push_back(c);
		if (!cell_buildable(c)) {
			p.valid = false;
		}
		p.cost += kind_info(Kind::Wall).cost;
	}
	if (p.cells.empty()) {
		p.valid = false;
	}
	return p;
}

int Game::build_wall_line(CellPos from, CellPos to) {
	const WallPreview p = preview_wall_line(from, to);
	if (!p.valid || p.cost > materials) {
		return 0;
	}
	for (const CellPos &c : p.cells) {
		add_structure(Kind::Wall, c, 0);
	}
	materials -= p.cost;
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	return static_cast<int>(p.cells.size());
}

PlaceCheck Game::can_place(const std::string &kind_name, CellPos cell, int rotation) const {
	(void)rotation;
	PlaceCheck r;
	const Kind k = kind_from_name(kind_name);
	if (game_over) {
		r.reason = "ERR_GAME_OVER";
		return r;
	}
	if (k == Kind::None) {
		r.reason = "ERR_UNKNOWN_KIND";
		return r;
	}
	r.cost = kind_info(k).cost;
	if (!in_bounds(cell)) {
		r.reason = "ERR_OFF_MAP";
		return r;
	}
	if (k == Kind::Gate) {
		const Structure *s = structure_at(cell);
		if (!s || s->kind != Kind::Wall) {
			r.reason = "ERR_GATE_NEEDS_WALL";
			return r;
		}
	} else {
		const Terrain t = terrain.at(cell.x, cell.y);
		if (t == Terrain::Water || t == Terrain::House) {
			r.reason = "ERR_NOT_BUILDABLE";
			return r;
		}
		if (structure_at(cell)) {
			r.reason = "ERR_OCCUPIED";
			return r;
		}
	}
	if (materials < r.cost) {
		r.reason = "ERR_NO_MATERIALS";
		return r;
	}
	r.valid = true;
	return r;
}

bool Game::place(const std::string &kind_name, CellPos cell, int rotation) {
	if (!can_place(kind_name, cell, rotation).valid) {
		return false;
	}
	const Kind k = kind_from_name(kind_name);
	materials -= kind_info(k).cost;
	if (k == Kind::Gate) {
		remove_structure(struct_at[static_cast<size_t>(cell_index(cell))], false);
	}
	const int idx = add_structure(k, cell, rotation);
	Structure &s = structures[static_cast<size_t>(idx)];
	if (k == Kind::Gate) {
		// Gate runs along the wall: look at neighbouring wall cells.
		auto wall = [&](int ox, int oy) {
			const Structure *n = structure_at({ cell.x + ox, cell.y + oy });
			return n && (n->kind == Kind::Wall || n->kind == Kind::Gate);
		};
		if (wall(-1, 0) || wall(1, 0)) {
			s.gate_yaw = yaw_of(1.0f, 0.0f);
		} else if (wall(0, -1) || wall(0, 1)) {
			s.gate_yaw = yaw_of(0.0f, 1.0f);
		} else if (wall(1, 1) || wall(-1, -1)) {
			s.gate_yaw = yaw_of(1.0f, 1.0f);
		} else if (wall(1, -1) || wall(-1, 1)) {
			s.gate_yaw = yaw_of(1.0f, -1.0f);
		} else {
			s.gate_yaw = rotation_to_yaw(rotation);
		}
	}
	if (!clock.is_night()) {
		construction_ = 1.0f;
	}
	return true;
}

bool Game::demolish(CellPos cell) {
	const Structure *s = structure_at(cell);
	if (!s || s->kind == Kind::CommandPost || game_over) {
		return false;
	}
	materials += kind_info(s->kind).cost / 2;
	remove_structure(struct_at[static_cast<size_t>(cell_index(cell))], false);
	return true;
}

bool Game::toggle_gate(CellPos cell) {
	if (!in_bounds(cell)) {
		return false;
	}
	const int32_t i = struct_at[static_cast<size_t>(cell_index(cell))];
	if (i < 0 || structures[static_cast<size_t>(i)].kind != Kind::Gate) {
		return false;
	}
	Structure &s = structures[static_cast<size_t>(i)];
	s.gate_open = !s.gate_open;
	flow_dirty_ = true;
	return s.gate_open;
}

void Game::skip_to_night() {
	if (!clock.is_night()) {
		clock.minutes = NIGHT_START_MIN - 0.01f;
	}
}

// ---------------------------------------------------------------- flow field

bool Game::is_blocked(int cell) const {
	const size_t i = static_cast<size_t>(cell);
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water || t == Terrain::House) {
		return true;
	}
	const int32_t s = struct_at[i];
	return s >= 0 && blocks_movement(structures[static_cast<size_t>(s)].kind, structures[static_cast<size_t>(s)]);
}

void Game::rebuild_flow() {
	const size_t n = static_cast<size_t>(terrain.w * terrain.h);
	// TODO(DevPiet): these two arrays are reallocated every rebuild; could be members.
	std::vector<float> cost(n);
	std::vector<uint8_t> diag(n);
	std::vector<FlowGoal> goals;
	for (size_t i = 0; i < n; ++i) {
		float c = terrain_cost(terrain.cells[i]);
		uint8_t d = c < 0.0f ? 1 : 0;
		const int32_t si = struct_at[i];
		if (si >= 0) {
			const Structure &s = structures[static_cast<size_t>(si)];
			switch (s.kind) {
				case Kind::Wall:
				case Kind::MgNest:
					c = 1.0f + s.hp * WALL_COST_PER_HP;
					d = 1;
					break;
				case Kind::Gate:
					if (blocks_movement(s.kind, s)) {
						c = 1.0f + s.hp * WALL_COST_PER_HP;
						d = 1;
					}
					break;
				case Kind::Generator:
					c = 1.0f;
					d = 1;
					goals.push_back({ static_cast<int>(i), s.running ? 0.0f : 25.0f });
					break;
				case Kind::CommandPost:
					c = 1.0f;
					d = 1;
					goals.push_back({ static_cast<int>(i), 15.0f });
					break;
				default:
					break;
			}
		}
		// Bridges are road on water: walkable.
		if (terrain.bridge[i]) {
			c = si >= 0 ? c : terrain_cost(Terrain::Road);
			d = si >= 0 ? d : 0;
		}
		cost[i] = c;
		diag[i] = d;
	}
	flow.compute(terrain.w, terrain.h, cost, diag, goals);
	++flow_rebuilds;
	flow_dirty_ = false;
	flow_hp_dirty_ = false;
	flow_hp_timer_ = 0.0f;
}

// ---------------------------------------------------------------- power

void Game::rebuild_power_nodes() {
	power_nodes.clear();
	power_node_struct.clear();
	for (size_t i = 0; i < structures.size(); ++i) {
		const Structure &s = structures[i];
		PowerNode n;
		const Vec2 p = cell_center(s.x, s.y);
		n.x = p.x;
		n.y = p.y;
		if (s.kind == Kind::Generator) {
			n.role = PowerRole::Generator;
			n.source_active = fuel > 0.0f;
		} else if (s.kind == Kind::Pole) {
			n.role = PowerRole::Pole;
		} else if (s.kind == Kind::MgNest || s.kind == Kind::Gate) {
			n.role = PowerRole::Consumer;
		} else {
			continue;
		}
		power_nodes.push_back(n);
		power_node_struct.push_back(static_cast<int32_t>(i));
	}
	power_links = compute_power(power_nodes);
	for (size_t k = 0; k < power_nodes.size(); ++k) {
		structures[static_cast<size_t>(power_node_struct[k])].connected = power_nodes[k].connected;
	}
	power_dirty_ = false;
	++power_version;
}

void Game::update_power(float game_hours) {
	if (power_dirty_) {
		rebuild_power_nodes();
	}
	const bool night = clock.is_night();
	float demand = 0.0f;
	int gens = 0;
	for (Structure &s : structures) {
		if (!s.connected) {
			continue;
		}
		if (s.kind == Kind::MgNest && night) {
			demand += SEARCHLIGHT_KW;
		} else if (s.kind == Kind::Gate) {
			demand += GATE_MOTOR_KW;
		} else if (s.kind == Kind::Generator) {
			++gens;
		}
	}
	const bool has_fuel = fuel > 0.0f;
	const float capacity = has_fuel ? GENERATOR_KW * static_cast<float>(gens) : 0.0f;
	const bool run = has_fuel && demand > 0.0f && gens > 0;
	bool run_changed = false;
	for (Structure &s : structures) {
		if (s.kind == Kind::Generator) {
			const bool r = run && s.connected;
			if (r != s.running) {
				run_changed = true;
			}
			s.running = r;
		}
	}
	if (run_changed) {
		flow_dirty_ = true; // running generators attract harder
		++power_version;
	}
	// Greedy allocation in structure order.
	float left = run ? capacity : 0.0f;
	for (Structure &s : structures) {
		if (s.kind != Kind::MgNest && s.kind != Kind::Gate) {
			continue;
		}
		const float need = s.kind == Kind::Gate ? GATE_MOTOR_KW : (night ? SEARCHLIGHT_KW : 0.0f);
		const bool ok = s.connected && run && left >= need;
		s.powered = ok;
		if (ok) {
			left -= need;
		}
	}
	power_demand_ = demand;
	power_produced_ = run ? std::min(capacity, demand) : 0.0f;
	if (run) {
		// TODO(DevPiet): burn assumes every connected generator runs at full; no load sharing yet.
		int running = 0;
		for (const Structure &s : structures) {
			running += s.kind == Kind::Generator && s.running ? 1 : 0;
		}
		fuel -= GENERATOR_L_PER_HOUR * static_cast<float>(running) * game_hours;
		if (fuel <= 0.0f) {
			fuel = 0.0f;
			power_dirty_ = true;
			if (!out_of_fuel_sent_) {
				out_of_fuel_sent_ = true;
				GameEvent e;
				e.type = GameEvent::OutOfFuel;
				events.push_back(e);
			}
		}
	}
	if (fuel > 0.0f) {
		out_of_fuel_sent_ = false;
	}
}

// ---------------------------------------------------------------- horde

bool Game::find_spawn_point(float cx, float cy, float rmin, float rmax, Vec2 &out) {
	for (int tries = 0; tries < 40; ++tries) {
		const float a = rng_.range(0.0f, 2.0f * PI);
		const float r = rng_.range(rmin, rmax);
		const float px = cx + std::cos(a) * r, py = cy + std::sin(a) * r;
		const int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
		if (!terrain.in_bounds(gx, gy)) {
			continue;
		}
		const int ci = terrain.idx(gx, gy);
		if (is_blocked(ci) || !flow.reachable(ci)) {
			continue;
		}
		out = Vec2{ px, py };
		return true;
	}
	return false;
}

void Game::spawn_night_horde(int count) {
	const Vec2 base = cell_center(cp_cell_.x, cp_cell_.y);
	const int groups = rng_.range_i(2, 3);
	for (int g = 0; g < groups; ++g) {
		Vec2 centre;
		if (!find_spawn_point(base.x, base.y, HORDE_SPAWN_MIN, HORDE_SPAWN_MAX, centre)) {
			continue;
		}
		const int n = count / groups + (g < count % groups ? 1 : 0);
		for (int i = 0; i < n; ++i) {
			Vec2 p;
			if (!find_spawn_point(centre.x, centre.y, 0.0f, 10.0f, p)) {
				p = centre;
			}
			horde.spawn(p.x, p.y, rng_.range(0.85f, 1.15f), static_cast<uint32_t>(rng_.next()));
		}
	}
}

void Game::spawn_wanderer() {
	// From a random map edge.
	for (int tries = 0; tries < 30; ++tries) {
		int gx, gy;
		const int side = rng_.range_i(0, 3);
		const int t = rng_.range_i(0, terrain.w - 1);
		if (side == 0) {
			gx = t;
			gy = 0;
		} else if (side == 1) {
			gx = t;
			gy = terrain.h - 1;
		} else if (side == 2) {
			gx = 0;
			gy = t;
		} else {
			gx = terrain.w - 1;
			gy = t;
		}
		const int ci = terrain.idx(gx, gy);
		if (is_blocked(ci) || !flow.reachable(ci)) {
			continue;
		}
		const Vec2 p = cell_center(gx, gy);
		horde.spawn(p.x, p.y, rng_.range(0.85f, 1.15f), static_cast<uint32_t>(rng_.next()));
		return;
	}
}

bool Game::attractor_near(float px, float py) const {
	const float r2 = ZOMBIE_JOG_RADIUS * ZOMBIE_JOG_RADIUS;
	for (const Vec2 &a : attractors_) {
		const float dx = a.x - px, dy = a.y - py;
		if (dx * dx + dy * dy < r2) {
			return true;
		}
	}
	return false;
}

void Game::trigger_game_over(const char *key) {
	if (game_over) {
		return;
	}
	game_over = true;
	GameEvent e;
	e.type = GameEvent::GameOver;
	e.key = key;
	events.push_back(e);
}

void Game::update_horde(float dt) {
	const int w = terrain.w, h = terrain.h;
	const float max_x = static_cast<float>(w) * CELL - 0.01f, max_y = static_cast<float>(h) * CELL - 0.01f;
	auto cell_of = [&](float px, float py) {
		int gx = static_cast<int>(px / CELL), gy = static_cast<int>(py / CELL);
		gx = gx < 0 ? 0 : (gx >= w ? w - 1 : gx);
		gy = gy < 0 ? 0 : (gy >= h ? h - 1 : gy);
		return gy * w + gx;
	};
	// Can an agent step from cell a to cell b?
	auto can_step = [&](int a, int b) {
		if (a == b) {
			return true;
		}
		if (is_blocked(b)) {
			return false;
		}
		const int ax = a % w, ay = a / w, bx = b % w, by = b / w;
		if (ax != bx && ay != by) {
			// Diagonal corner: both side cells must be free (no slipping between diagonal walls).
			if (is_blocked(ay * w + bx) || is_blocked(by * w + ax)) {
				return false;
			}
		}
		return true;
	};

	// Attractors: running generators, recently firing MGs, lit searchlights.
	attractors_.clear();
	const bool night = clock.is_night();
	for (const Structure &s : structures) {
		if ((s.kind == Kind::Generator && s.running) || (s.kind == Kind::MgNest && (s.mg.firing > 0.05f || (night && s.powered)))) {
			attractors_.push_back(cell_center(s.x, s.y));
		}
	}

	const size_t cap = horde.capacity();
	for (size_t i = 0; i < cap; ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		horde.attacking[i] = 0;
		const float px = horde.x[i], py = horde.y[i];
		const int cur = cell_of(px, py);
		const int nxt = flow.next(cur);
		if (nxt < 0) {
			continue; // unreachable or standing on a goal
		}
		const int32_t si = struct_at[static_cast<size_t>(nxt)];
		const Vec2 tc = cell_center(nxt % w, nxt / w);
		const float dx = tc.x - px, dy = tc.y - py;
		const float d = std::sqrt(dx * dx + dy * dy);
		if (si >= 0) {
			Structure &s = structures[static_cast<size_t>(si)];
			if (blocks_movement(s.kind, s)) {
				if (s.kind == Kind::Generator || s.kind == Kind::CommandPost) {
					if (d < 2.2f) {
						trigger_game_over("GAME_OVER_OVERRUN");
						return;
					}
				} else if (d < 1.9f) {
					horde.attacking[i] = 1;
					horde.heading[i] = yaw_of(dx, dy);
					damage_structure(si, ZOMBIE_ATTACK_DPS * dt);
					continue;
				}
			}
		}
		if (d < 1e-4f) {
			continue;
		}
		const float speed = (attractor_near(px, py) ? ZOMBIE_JOG : ZOMBIE_SHAMBLE) * horde.speed_mul[i];
		const float step = std::min(speed * dt, d);
		float nx = clampf(px + dx / d * step, 0.01f, max_x), ny = clampf(py + dy / d * step, 0.01f, max_y);
		if (!can_step(cur, cell_of(nx, ny))) {
			if (can_step(cur, cell_of(nx, py))) {
				ny = py;
			} else if (can_step(cur, cell_of(px, ny))) {
				nx = px;
			} else {
				nx = px;
				ny = py;
			}
		}
		horde.x[i] = nx;
		horde.y[i] = ny;
		horde.heading[i] = yaw_of(dx, dy);
		horde.anim[i] += step * 2.2f;
	}

	// Separation, then undo pushes into blocked cells.
	prev_x_ = horde.x;
	prev_y_ = horde.y;
	horde.build_hash(w, h, CELL);
	horde.separate(0.8f);
	for (size_t i = 0; i < cap; ++i) {
		if (!horde.alive[i]) {
			continue;
		}
		horde.x[i] = clampf(horde.x[i], 0.01f, max_x);
		horde.y[i] = clampf(horde.y[i], 0.01f, max_y);
		if (!can_step(cell_of(prev_x_[i], prev_y_[i]), cell_of(horde.x[i], horde.y[i]))) {
			horde.x[i] = prev_x_[i];
			horde.y[i] = prev_y_[i];
		}
	}
}

void Game::update_gates(float dt) {
	gate_scan_timer_ -= dt;
	const bool scan = gate_scan_timer_ <= 0.0f;
	if (scan) {
		gate_scan_timer_ = 0.5f;
	}
	for (Structure &s : structures) {
		if (s.kind != Kind::Gate) {
			continue;
		}
		if (scan && gate_auto_ && s.powered && s.gate_open) {
			const Vec2 p = cell_center(s.x, s.y);
			bool near = false;
			horde.query(p.x, p.y, GATE_AUTO_RADIUS, [&](int j) {
				const float dx = horde.x[static_cast<size_t>(j)] - p.x, dy = horde.y[static_cast<size_t>(j)] - p.y;
				if (dx * dx + dy * dy < GATE_AUTO_RADIUS * GATE_AUTO_RADIUS) {
					near = true;
				}
			});
			if (near) {
				s.gate_open = false;
				flow_dirty_ = true;
			}
		}
		const float target = s.gate_open ? 1.0f : 0.0f;
		const bool was_passable = !blocks_movement(s.kind, s);
		if (s.gate_t < target) {
			s.gate_t = std::min(target, s.gate_t + dt * 0.8f);
		} else if (s.gate_t > target) {
			s.gate_t = std::max(target, s.gate_t - dt * 0.8f);
		}
		if (was_passable != !blocks_movement(s.kind, s)) {
			flow_dirty_ = true;
		}
	}
}

void Game::on_dusk() {
	walls_breached = 0;
	if (gate_auto_) {
		for (Structure &s : structures) {
			if (s.kind == Kind::Gate && s.powered && s.gate_open) {
				s.gate_open = false;
				flow_dirty_ = true;
			}
		}
	}
	const int n = horde_size(noise.level, clock.day);
	if (flow_dirty_) {
		rebuild_flow();
	}
	spawn_night_horde(n);
	GameEvent e;
	e.type = GameEvent::NightStarted;
	e.a = clock.day;
	e.b = n;
	events.push_back(e);
}

void Game::on_dawn() {
	wanderer_times_.clear();
	const int n = rng_.range_i(2, 6);
	for (int i = 0; i < n; ++i) {
		wanderer_times_.push_back(rng_.range(DAY_START_MIN + 30.0f, NIGHT_START_MIN - 60.0f));
	}
	GameEvent e;
	e.type = GameEvent::DayStarted;
	e.a = clock.day;
	events.push_back(e);
}

// ---------------------------------------------------------------- step

void Game::step(float dt) {
	if (game_over || dt <= 0.0f) {
		return;
	}
	// Substep so x3 speed stays stable.
	const float max_dt = 1.0f / 30.0f;
	while (dt > 0.0f && !game_over) {
		const float s = std::min(dt, max_dt);
		substep(s);
		dt -= s;
	}
}

void Game::substep(float dt) {
	const DayClock::Tick tick = clock.advance(dt);
	const float game_hours = tick.game_minutes / 60.0f;
	if (tick.dusk) {
		on_dusk();
	}
	if (tick.dawn) {
		on_dawn();
	}
	if (!clock.is_night()) {
		for (size_t i = 0; i < wanderer_times_.size();) {
			if (clock.minutes >= wanderer_times_[i]) {
				spawn_wanderer();
				wanderer_times_[i] = wanderer_times_.back();
				wanderer_times_.pop_back();
			} else {
				++i;
			}
		}
	}

	update_power(game_hours);

	if (flow_hp_dirty_) {
		flow_hp_timer_ += dt;
	}
	// TODO(DevPiet): HP-only changes recompute the whole field every 3 s while walls are under attack.
	if (flow_dirty_ || (flow_hp_dirty_ && flow_hp_timer_ > 3.0f)) {
		rebuild_flow();
	}

	update_horde(dt);
	if (game_over) {
		return;
	}
	update_gates(dt);

	// Turrets.
	const bool night = clock.is_night();
	for (size_t i = 0; i < structures.size(); ++i) {
		Structure &s = structures[i];
		if (s.kind != Kind::MgNest) {
			continue;
		}
		const MgTurret::Result r = s.mg.update(dt, horde, night && s.powered, ammo, rng_, &shots, static_cast<int>(i));
		zombies_killed += r.kills;
	}
	if (ammo <= 0 && !out_of_ammo_sent_) {
		out_of_ammo_sent_ = true;
		GameEvent e;
		e.type = GameEvent::OutOfAmmo;
		events.push_back(e);
	} else if (ammo > 0) {
		out_of_ammo_sent_ = false;
	}

	// Noise.
	construction_ = std::max(0.0f, construction_ - dt / 15.0f);
	float target = 0.0f;
	for (const NoiseSourceInfo &n : noise_sources()) {
		target += n.amount;
	}
	noise.update(target, dt, game_hours);
}

std::vector<NoiseSourceInfo> Game::noise_sources() const {
	float gen = 0.0f, mg = 0.0f;
	for (const Structure &s : structures) {
		if (s.kind == Kind::Generator && s.running) {
			gen += NOISE_GENERATOR;
		} else if (s.kind == Kind::MgNest) {
			mg += NOISE_MG * s.mg.firing;
		}
	}
	std::vector<NoiseSourceInfo> out;
	if (gen > 0.0f) {
		out.push_back({ "generator", gen });
	}
	if (mg > 0.0f) {
		out.push_back({ "mg_nest", mg });
	}
	if (construction_ > 0.0f && !clock.is_night()) {
		out.push_back({ "construction", NOISE_CONSTRUCTION * construction_ });
	}
	return out;
}

int Game::next_horde_estimate() const {
	// During the night, the coming horde is the next night's (day increments at dawn).
	return horde_size(noise.level, clock.is_night() ? clock.day + 1 : clock.day);
}

} // namespace dp
