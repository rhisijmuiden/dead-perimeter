// Step 3d (docs/ARCHITECTURE.md "Step 3d contract: defence on the walls"): requisitions and the troop
// helicopter, squads (orders, walkway patrols, line of sight, rifles and snipers, losses), automatic
// turrets, the CIWS, research nodes, hostile input.
#include "doctest.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "game.h"

using namespace dp;

namespace {

std::vector<GameEvent> run(Game &g, float seconds, bool clear_horde = true) {
	std::vector<GameEvent> evs;
	for (int i = 0; i < static_cast<int>(seconds * 30.0f); ++i) {
		g.step(1.0f / 30.0f);
		if (clear_horde) {
			g.horde.clear();
		}
		evs.insert(evs.end(), g.events.begin(), g.events.end());
		g.events.clear();
	}
	return evs;
}

int count(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	int n = 0;
	for (const GameEvent &e : evs) {
		n += e.type == t ? 1 : 0;
	}
	return n;
}

const GameEvent *find(const std::vector<GameEvent> &evs, GameEvent::Type t) {
	for (const GameEvent &e : evs) {
		if (e.type == t) {
			return &e;
		}
	}
	return nullptr;
}

// Open grass (no trees, houses or water) in a rectangle of cells around the post.
void flatten(Game &g, int x0, int y0, int x1, int y1) {
	for (int y = std::max(0, y0); y <= std::min(g.terrain.h - 1, y1); ++y) {
		for (int x = std::max(0, x0); x <= std::min(g.terrain.w - 1, x1); ++x) {
			if (g.struct_at[static_cast<size_t>(g.cell_index({ x, y }))] >= 0) {
				continue;
			}
			g.terrain.cells[static_cast<size_t>(g.terrain.idx(x, y))] = Terrain::Grass;
			g.terrain.bridge[static_cast<size_t>(g.terrain.idx(x, y))] = 0;
			g.terrain.clear_trees(x, y);
		}
	}
	g.rebuild_flow();
}

// A game on open ground round the post, every 3d node researched, plenty of stock.
CellPos setup(Game &g, uint64_t seed = 42) {
	g.new_game(seed);
	const CellPos cp = g.command_post_cell();
	flatten(g, cp.x - 40, cp.y - 40, cp.x + 40, cp.y + 40);
	g.materials = 100000;
	g.set_auto_repair(false);
	g.events.clear();
	return cp;
}

const Structure &at(const Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	REQUIRE(s != nullptr);
	return *s;
}

int struct_index(const Game &g, CellPos c) {
	const int32_t i = g.struct_at[static_cast<size_t>(g.cell_index(c))];
	REQUIRE(i >= 0);
	return i;
}

// A barracks (8 beds) somewhere free near the post.
void add_barracks(Game &g, int n = 1) {
	g.complete_research_now("barracks");
	const CellPos cp = g.command_post_cell();
	int placed = 0;
	for (int dy = 4; dy < 30 && placed < n; dy += 3) {
		for (int dx = -12; dx <= 12 && placed < n; dx += 4) {
			if (g.place("barracks", { cp.x + dx, cp.y + dy }, 0)) {
				++placed;
			}
		}
	}
	REQUIRE(placed == n);
}

// Stairs on `c` (beside a walkway wall), the only way up. Places them once; true when they stand.
bool add_stairs(Game &g, CellPos c) {
	const Structure *s = g.structure_at(c);
	if (s && s->kind == Kind::Stairs) {
		return true;
	}
	g.complete_research_now("wall_t4");
	return g.place("wall_stairs", c, 0);
}

int spawn_frozen(Game &g, float x, float y, float hp = ZOMBIE_HP) {
	const int z = g.horde.spawn(x, y, 0.0f, 7u);
	g.horde.hp[static_cast<size_t>(z)] = hp;
	return z;
}

bool has_noise(const Game &g, const char *kind) {
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		if (std::string(n.kind) == kind) {
			return true;
		}
	}
	return false;
}

} // namespace

// ---------------------------------------------------------------- requisitions

TEST_CASE("requisitions: costs, reasons (beds, CP, research, queue) and the order queue") {
	Game g;
	setup(g);
	std::vector<RequisitionView> r = g.requisitions();
	REQUIRE(r.size() == 10); // step 3e: + aerostat; step 3f: + 4 vehicles; MLRS; fuel tanker; outpost kit
	CHECK(std::string(r[2].id) == "aerostat");
	CHECK(std::string(r[0].id) == "rifle_squad");
	CHECK(r[0].cost == 40);
	CHECK(r[0].soldiers == 4);
	CHECK(std::string(r[1].id) == "sniper_team");
	CHECK(r[1].cost == 60);
	CHECK(r[1].soldiers == 2);
	// 6 survivors, the post sleeps 8: 2 free, a squad of 4 does not fit.
	CHECK(std::string(r[0].reason) == "ERR_NO_BEDS");
	CHECK(std::string(r[1].reason) == "ERR_NOT_RESEARCHED");
	CHECK(std::string(r[1].required) == "sniper_training");
	CHECK_FALSE(g.requisition("rifle_squad"));
	add_barracks(g);
	CHECK(g.free_beds() == 10);
	CHECK(std::string(g.requisitions()[0].reason) == "ERR_NO_CP"); // 20 CP at start
	g.debug_add_cp(1000.0f);
	CHECK(g.requisitions()[0].available);
	const float cp0 = g.cp;
	REQUIRE(g.requisition("rifle_squad"));
	CHECK(g.cp == doctest::Approx(cp0 - 40.0f));
	CHECK(g.requisition_queue().size() == 1);
	CHECK(g.free_beds() == 6); // the ordered soldiers already have their beds
	const GameEvent *in = find(g.events, GameEvent::RequisitionInbound);
	REQUIRE(in);
	CHECK(in->key == "rifle_squad");
	CHECK(in->f == doctest::Approx(20.0f));
	CHECK(g.troop_flight().phase == 1);
	// Queue: max 4 orders not yet delivered.
	add_barracks(g, 2);
	REQUIRE(g.requisition("rifle_squad"));
	REQUIRE(g.requisition("rifle_squad"));
	REQUIRE(g.requisition("rifle_squad"));
	CHECK(g.requisition_queue().size() == 4);
	CHECK(std::string(g.requisitions()[0].reason) == "ERR_QUEUE_FULL");
	CHECK_FALSE(g.requisition("rifle_squad"));
	// Sniper team after research.
	g.complete_research_now("sniper_training");
	CHECK(std::string(g.requisitions()[1].reason) == "ERR_QUEUE_FULL");
	// Unknown ids.
	CHECK_FALSE(g.requisition(""));
	CHECK_FALSE(g.requisition("tank"));
	CHECK_FALSE(g.requisition(std::string(1000, 'r')));
}

TEST_CASE("requisitions: the troop helicopter delivers after 20 s, one flight at a time, loud") {
	Game g;
	setup(g);
	add_barracks(g, 2);
	g.debug_add_cp(1000.0f);
	g.complete_research_now("sniper_training");
	REQUIRE(g.requisition("rifle_squad"));
	REQUIRE(g.requisition("sniper_team"));
	CHECK(g.troop_flight_squad_kind() == 0);
	std::vector<GameEvent> evs = run(g, 1.0f);
	CHECK(has_noise(g, "helicopter"));
	CHECK(g.squads().empty());
	evs = run(g, 19.5f);
	REQUIRE(count(evs, GameEvent::SquadArrived) == 1);
	REQUIRE(g.squads().size() == 1);
	const Squad &q = g.squads()[0];
	CHECK(q.kind == SquadKind::Rifle);
	CHECK(q.name == "Rifle Squad 1");
	CHECK(q.soldiers.size() == 4);
	CHECK(q.order == SquadOrder::Return); // default after arrival
	CHECK(q.experience == 0);
	for (const Soldier &so : q.soldiers) {
		CHECK_FALSE(so.name.empty());
		CHECK(so.hp == doctest::Approx(SOLDIER_HP));
		CHECK(so.home >= 0); // a barracks bed
		CHECK(g.structures[static_cast<size_t>(so.home)].kind == Kind::Barracks);
	}
	CHECK(g.soldier_count() == 4);
	CHECK(g.people() == 10);
	CHECK(g.requisition_queue().size() == 1); // the sniper team waits for the helicopter
	CHECK(g.troop_flight().phase == 2);
	// Second flight starts only when the first has left (ground 20 s + outbound 20 s).
	evs = run(g, 40.0f);
	CHECK(count(evs, GameEvent::RequisitionInbound) == 1);
	const GameEvent *in = find(evs, GameEvent::RequisitionInbound);
	REQUIRE(in);
	CHECK(in->key == "sniper_team");
	evs = run(g, 21.0f);
	CHECK(count(evs, GameEvent::SquadArrived) == 1);
	REQUIRE(g.squads().size() == 2);
	CHECK(g.squads()[1].name == "Sniper Team 1");
	CHECK(g.squads()[1].soldiers.size() == 2);
	CHECK(g.requisition_queue().empty());
}

TEST_CASE("rations and beds: soldiers eat like survivors and share housing") {
	Game g;
	setup(g);
	add_barracks(g);
	g.debug_spawn_squad(SquadKind::Rifle, g.command_post_cell().x * CELL, (g.command_post_cell().y + 6) * CELL);
	g.ensure_jobs();
	CHECK(g.people() == 10);
	CHECK(g.free_beds() == 6); // post 8 + barracks 8
	// Supply rations: 1.5 x (survivors + soldiers).
	g.food = 10.0f;
	g.events.clear();
	g.debug_supply_now();
	const GameEvent *e = find(g.events, GameEvent::SupplyDelivered);
	REQUIRE(e);
	CHECK(e->f == doctest::Approx(15.0f));
	// Consumption counts soldiers.
	run(g, 0.5f);
	CHECK(g.food_rate() == doctest::Approx(-10.0f / 24.0f).epsilon(0.01));
	// Soldiers take barracks beds first; 4 survivors share the rest of the barracks.
	int in_barracks = 0;
	for (const Survivor &sv : g.survivors) {
		in_barracks += sv.home >= 0 ? 1 : 0;
	}
	CHECK(in_barracks == 4);
}

// ---------------------------------------------------------------- orders and patrols

TEST_CASE("orders: man_wall needs a walkway (ERR_NO_WALKWAY), guard, return, bad input") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t7");
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 6.5f) * CELL);
	const CellPos a{ cp.x - 5, cp.y - 8 }, b{ cp.x + 5, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 1) == 11);
	OrderCheck c = g.check_order(id, "man_wall", a, b);
	CHECK_FALSE(c.valid);
	CHECK(c.reason == "ERR_NO_WALKWAY");
	CHECK(c.cells.size() == 11);
	CHECK(c.walkway.empty());
	CHECK_FALSE(g.order_squad(id, "man_wall", a, b));
	// Tier 4 has a walkway; 6 and 7 too, 5 not.
	for (int t = 2; t <= 7; ++t) {
		for (int x = a.x; x <= b.x; ++x) {
			REQUIRE(g.demolish({ x, a.y }));
		}
		REQUIRE(g.build_wall_line(a, b, t) == 11);
		if (WALL_TIER_WALKWAY[t] && !g.structure_at({ cp.x, cp.y - 7 })) {
			c = g.check_order(id, "man_wall", a, b);
			CHECK(c.reason == "ERR_NO_STAIRS"); // a walkway, but no way up yet
			REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
		}
		c = g.check_order(id, "man_wall", a, b);
		CHECK(c.valid == WALL_TIER_WALKWAY[t]);
		CHECK(c.walkway.size() == (WALL_TIER_WALKWAY[t] ? 11u : 0u));
	}
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	CHECK(g.squad(id)->order == SquadOrder::ManWall);
	CHECK(g.squad(id)->walk_cells.size() == 11);
	CHECK(g.squad(id)->order_cells.size() == 11);
	// Wall-mounted MG counts as walkway even on a low wall.
	const CellPos m0{ cp.x - 5, cp.y + 10 }, m1{ cp.x - 1, cp.y + 10 };
	REQUIRE(g.build_wall_line(m0, m1, 1) == 5);
	REQUIRE(g.place("mg_nest", { cp.x - 3, cp.y + 10 }, 4));
	REQUIRE(add_stairs(g, { cp.x - 3, cp.y + 9 }));
	c = g.check_order(id, "man_wall", m0, m1);
	CHECK(c.valid);
	CHECK(c.walkway.size() == 1);
	// Guard and return.
	CHECK(g.order_squad(id, "guard", { cp.x + 8, cp.y + 8 }, { 0, 0 }));
	CHECK(g.squad(id)->order == SquadOrder::Guard);
	CHECK(g.check_order(id, "guard", { -1, 5 }, { 0, 0 }).reason == "ERR_OFF_MAP");
	CHECK(g.order_squad(id, "return", { 0, 0 }, { 0, 0 }));
	CHECK(g.squad(id)->order == SquadOrder::Return);
	CHECK(g.check_order(id + 99, "return", { 0, 0 }, { 0, 0 }).reason == "ERR_UNKNOWN_SQUAD");
	CHECK(g.check_order(id, "dance", { 0, 0 }, { 0, 0 }).reason == "ERR_UNKNOWN_ORDER");
	CHECK_FALSE(g.order_squad(id, "dance", { 0, 0 }, { 0, 0 }));
	CHECK_FALSE(g.order_squad(id, std::string(5000, 'x'), { 0, 0 }, { 0, 0 }));
}

TEST_CASE("quick order: wall_run_at finds the straight walkway run under a click, capped and centred") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 10, cp.y - 8 }, b{ cp.x + 10, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 21);
	CellPos f, t;
	// On the wall: the run along x, capped at 12 and centred on the click.
	REQUIRE(g.wall_run_at({ cp.x, cp.y - 8 }, 12, f, t));
	CHECK(f.y == cp.y - 8);
	CHECK(t.y == cp.y - 8);
	CHECK(t.x - f.x + 1 == 12);
	CHECK(f.x <= cp.x);
	CHECK(t.x >= cp.x);
	CHECK(std::abs((cp.x - f.x) - (t.x - cp.x)) <= 1);
	// Near the end the run is cut by the wall's end, not shifted off it.
	REQUIRE(g.wall_run_at(b, 12, f, t));
	CHECK(t == b);
	CHECK(f.x == b.x - 11);
	// A click right beside the wall snaps onto it.
	REQUIRE(g.wall_run_at({ cp.x, cp.y - 7 }, 30, f, t));
	CHECK(f == a);
	CHECK(t == b);
	// The run is a valid man_wall order.
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	CHECK(g.check_order(id, "man_wall", f, t).valid);
	// Open ground and low walls (no walkway) give nothing.
	CHECK_FALSE(g.wall_run_at({ cp.x, cp.y + 12 }, 12, f, t));
	const CellPos c0{ cp.x - 5, cp.y + 14 }, c1{ cp.x + 5, cp.y + 14 };
	REQUIRE(g.build_wall_line(c0, c1, 1) == 11);
	CHECK_FALSE(g.wall_run_at({ cp.x, cp.y + 14 }, 12, f, t));
	CHECK_FALSE(g.wall_run_at({ -3, 5 }, 12, f, t));
	// Vertical walls work the same.
	const CellPos v0{ cp.x + 14, cp.y - 4 }, v1{ cp.x + 14, cp.y + 4 };
	REQUIRE(g.build_wall_line(v0, v1, 4) == 9);
	REQUIRE(g.wall_run_at({ cp.x + 14, cp.y }, 12, f, t));
	CHECK(f == v0);
	CHECK(t == v1);
}

TEST_CASE("stairs: the only way up and down; soldiers walk the wall from the stairs to their stretch") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 10, cp.y - 8 }, b{ cp.x + 10, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 21);
	// Placement: beside a walkway only, free ground, not on the wall.
	CHECK(g.can_place("wall_stairs", { cp.x, cp.y - 5 }, 0).reason == "ERR_STAIRS_NEED_WALKWAY");
	CHECK_FALSE(g.can_place("wall_stairs", { cp.x, cp.y - 8 }, 0).valid);
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	CHECK(g.check_order(id, "man_wall", a, b).reason == "ERR_NO_STAIRS");
	// Stairs at the west end: everyone goes up there, then along the wall.
	const CellPos sc{ a.x + 1, a.y + 1 };
	REQUIRE(add_stairs(g, sc));
	const int top = g.cell_index({ a.x + 1, a.y });
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	std::vector<int> prev(4, -1);
	std::vector<bool> up(4, false);
	for (int i = 0; i < 60 * 30; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
		const Squad *q = g.squad(id);
		REQUIRE(q);
		for (size_t k = 0; k < q->soldiers.size(); ++k) {
			const Soldier &so = q->soldiers[k];
			if (prev[k] < 0 && so.on_cell >= 0) {
				CHECK(so.on_cell == top); // first walkway cell: the top of the stairs
				up[k] = true;
			}
			prev[k] = so.on_cell;
		}
	}
	const Squad *q = g.squad(id);
	for (size_t k = 0; k < q->soldiers.size(); ++k) {
		CHECK(up[k]);
		CHECK(q->soldiers[k].on_cell >= 0);
		CHECK(q->soldiers[k].at_post);
	}
	// The east-most soldier really walked to the far end.
	CHECK(q->soldiers.back().x > (cp.x + 4) * CELL);
	// Return: down the same stairs (last walkway cell before the ground is the top of the stairs).
	REQUIRE(g.order_squad(id, "return", { 0, 0 }, { 0, 0 }));
	std::vector<int> last(4, -1);
	for (int i = 0; i < 40 * 30; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
		const Squad *r = g.squad(id);
		for (size_t k = 0; k < r->soldiers.size(); ++k) {
			const Soldier &so = r->soldiers[k];
			if (prev[k] >= 0 && so.on_cell < 0) {
				last[k] = prev[k];
			}
			prev[k] = so.on_cell;
		}
	}
	for (size_t k = 0; k < 4; ++k) {
		CHECK(last[k] == top);
		CHECK(g.squad(id)->soldiers[k].on_cell < 0);
	}
	// Without the stairs the wall cannot be manned.
	REQUIRE(g.demolish(sc));
	CHECK(g.check_order(id, "man_wall", a, b).reason == "ERR_NO_STAIRS");
}

TEST_CASE("patrol: soldiers climb onto the walkway, spread over the section and stay on walkway cells") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 8, cp.y - 8 }, b{ cp.x + 8, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 17);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 40.0f);
	const Squad *q = g.squad(id);
	REQUIRE(q);
	for (const Soldier &so : q->soldiers) {
		CHECK(so.on_cell >= 0);
		CHECK(so.at_post);
	}
	// Spread: different stretches.
	CHECK(q->soldiers[0].lo != q->soldiers[3].lo);
	// Keep patrolling: always on a walkway cell of the section, and they move.
	float moved = 0.0f;
	std::vector<float> px;
	for (const Soldier &so : q->soldiers) {
		px.push_back(so.x);
	}
	for (int i = 0; i < 30 * 30; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		q = g.squad(id);
		for (const Soldier &so : q->soldiers) {
			REQUIRE(so.on_cell >= 0);
			CHECK(g.walkway_cell(so.on_cell));
			const int cx = static_cast<int>(so.x / CELL), cy = static_cast<int>(so.y / CELL);
			CHECK(cy == a.y);
			CHECK(cx >= a.x);
			CHECK(cx <= b.x);
		}
	}
	for (size_t k = 0; k < q->soldiers.size(); ++k) {
		moved += std::fabs(q->soldiers[k].x - px[k]);
	}
	CHECK(moved > 1.0f);
	// Losing walkway (demolished cells): they step down; all walkway gone: the squad returns.
	for (int x = a.x; x <= b.x; ++x) {
		g.demolish({ x, a.y });
	}
	run(g, 1.0f);
	CHECK(g.squad(id)->order == SquadOrder::Return);
	CHECK(g.squad(id)->soldiers.size() == 4); // nobody lost by a demolition
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(so.on_cell < 0);
	}
}

// ---------------------------------------------------------------- line of sight

TEST_CASE("line of sight: solid tiers (4, 6, 7) and gates block ground fire, tier 5 costs 25 %") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t7");
	const CellPos w{ cp.x + 10, cp.y - 10 };
	const Vec2 p0 = cell_center(w.x - 5, w.y), p1 = cell_center(w.x + 5, w.y);
	CHECK(g.line_of_sight(p0.x, p0.y, p1.x, p1.y));
	for (int t = 1; t <= 7; ++t) {
		REQUIRE(g.build_wall_line(w, w, t) == 1);
		bool see = false;
		const bool los = g.line_of_sight(p0.x, p0.y, p1.x, p1.y, &see);
		CHECK(los == !WALL_TIER_SOLID[t]);
		CHECK(see == (t == 5));
		CHECK(g.solid_cell(g.cell_index(w)) == WALL_TIER_SOLID[t]);
		// Diagonal ray through the cell too.
		const Vec2 d0 = cell_center(w.x - 3, w.y - 3), d1 = cell_center(w.x + 3, w.y + 3);
		CHECK(g.line_of_sight(d0.x, d0.y, d1.x, d1.y) == !WALL_TIER_SOLID[t]);
		REQUIRE(g.demolish(w));
	}
	// Gates block (tier 1 wall + gate).
	REQUIRE(g.build_wall_line({ w.x, w.y - 1 }, { w.x, w.y + 1 }, 1) == 3);
	REQUIRE(g.place("gate", w, 0));
	CHECK_FALSE(g.line_of_sight(p0.x, p0.y, p1.x, p1.y));
	// The end cells themselves never block.
	CHECK(g.line_of_sight(cell_center(w.x, w.y).x, cell_center(w.x, w.y).y, p1.x, p1.y));
}

// ---------------------------------------------------------------- firing

TEST_CASE("rifles: hits use ammo and make noise; no fire through a solid wall from the ground") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	g.complete_research_now("wall_t4");
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 10.5f) * CELL);
	REQUIRE(g.order_squad(id, "guard", { cp.x, cp.y + 10 }, { 0, 0 }));
	for (Soldier &so : g.squad_mut(id)->soldiers) {
		so.x = so.tx = so.gx;
		so.y = so.ty = so.gy;
	}
	// Solid tier 4 wall between the guards and a walker: no shot.
	const CellPos w0{ cp.x - 10, cp.y + 16 }, w1{ cp.x + 10, cp.y + 16 };
	REQUIRE(g.build_wall_line(w0, w1, 4) == 21);
	const int ammo0 = g.ammo;
	const int z = spawn_frozen(g, (cp.x + 0.5f) * CELL, (cp.y + 20.5f) * CELL, 1e9f);
	run(g, 5.0f, false);
	CHECK(g.ammo == ammo0);
	CHECK_FALSE(has_noise(g, "rifles"));
	// Wall down to tier 1 (see-through): they fire.
	for (int x = w0.x; x <= w1.x; ++x) {
		g.demolish({ x, w0.y });
	}
	REQUIRE(g.build_wall_line(w0, w1, 1) == 21);
	std::vector<GameEvent> evs = run(g, 6.0f, false);
	const int fired = ammo0 - g.ammo;
	CHECK(fired >= 4 * 3); // 4 rifles, one shot per 1.4 s
	CHECK(fired <= 4 * 5);
	CHECK(has_noise(g, "rifles"));
	CHECK(g.horde.alive[static_cast<size_t>(z)]); // huge HP
	// Out of ammo: no more shots.
	g.ammo = 0;
	run(g, 3.0f, false);
	CHECK(g.ammo == 0);
	// Normal walkers die in one hit; kills count for the squad and the game.
	g.ammo = 1000;
	g.horde.clear();
	const int killed0 = g.zombies_killed;
	for (int i = 0; i < 5; ++i) {
		spawn_frozen(g, (cp.x + static_cast<float>(i) - 1.5f) * CELL, (cp.y + 20.5f) * CELL);
	}
	run(g, 25.0f, false);
	CHECK(g.horde.alive_count == 0);
	CHECK(g.zombies_killed == killed0 + 5);
	CHECK(g.squad(id)->kills == 5);
}

TEST_CASE("rifles: walkway gives range +15 % and fires over solid walls") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 7);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 30.0f);
	for (const Soldier &so : g.squad(id)->soldiers) {
		REQUIRE(so.on_cell >= 0);
	}
	const int ammo0 = g.ammo;
	// 38 m out (beyond 35, within 35 x 1.15 = 40.25) beyond the solid wall.
	const Vec2 c = cell_center(cp.x, a.y);
	spawn_frozen(g, c.x, c.y - 38.0f, 1e9f);
	run(g, 4.0f, false);
	CHECK(g.ammo < ammo0);
}

TEST_CASE("snipers: prefer the walker attacking a wall over a nearer one") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("sniper_training");
	const int id = g.debug_spawn_squad(SquadKind::Sniper, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "guard", { cp.x, cp.y + 5 }, { 0, 0 }));
	for (Soldier &so : g.squad_mut(id)->soldiers) {
		so.x = so.tx = so.gx;
		so.y = so.ty = so.gy;
	}
	// A wall south of the guards; walker B walks into it and attacks; walker A stands nearer.
	const CellPos w0{ cp.x - 30, cp.y + 20 }, w1{ cp.x + 30, cp.y + 20 };
	REQUIRE(g.build_wall_line(w0, w1, 1) == 61);
	const int za = spawn_frozen(g, (cp.x + 6.5f) * CELL, (cp.y + 11.5f) * CELL, 1e9f);
	const int zb = g.horde.spawn((cp.x + 0.5f) * CELL, (cp.y + 21.5f) * CELL, 1.0f, 9u);
	g.horde.hp[static_cast<size_t>(zb)] = 1e9f;
	g.ammo = 0; // aim only
	bool saw_b = false, saw_a = false;
	int attacking_for = 0; // substeps; targets are re-picked every 0.5-0.65 s
	for (int i = 0; i < 30 * 6; ++i) {
		g.step(1.0f / 30.0f);
		attacking_for = g.horde.attacking[static_cast<size_t>(zb)] ? attacking_for + 1 : 0;
		if (attacking_for > 25) {
			for (const Soldier &so : g.squad(id)->soldiers) {
				saw_b = saw_b || so.target == zb;
				saw_a = saw_a || so.target == za;
			}
		}
	}
	CHECK(g.horde.attacking[static_cast<size_t>(zb)]);
	CHECK(saw_b);
	CHECK_FALSE(saw_a);
	// Without anyone attacking: nearest.
	g.horde.clear();
	const int zn = spawn_frozen(g, (cp.x + 0.5f) * CELL, (cp.y + 12.5f) * CELL, 1e9f);
	spawn_frozen(g, (cp.x + 0.5f) * CELL, (cp.y - 20.5f) * CELL, 1e9f);
	run(g, 1.0f, false);
	CHECK(g.squad(id)->soldiers[0].target == zn);
}

TEST_CASE("experience: promotion after kills or nights raises the hit chance") {
	Game g;
	const CellPos cp = setup(g);
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	Squad *q = g.squad_mut(id);
	q->kills = 24;
	q->nights = 1;
	g.skip_to_night();
	std::vector<GameEvent> evs = run(g, 260.0f);
	REQUIRE(count(evs, GameEvent::DayStarted) == 1);
	CHECK(g.squad(id)->nights == 2);
	CHECK(g.squad(id)->experience == 1);
	const GameEvent *e = find(evs, GameEvent::SquadPromoted);
	REQUIRE(e);
	CHECK(e->a == id);
	CHECK(e->b == 1);
}

// ---------------------------------------------------------------- losses

TEST_CASE("losses: walkers bite soldiers on the ground; a squad with nobody left is removed") {
	Game g;
	const CellPos cp = setup(g);
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 12.5f) * CELL);
	REQUIRE(g.order_squad(id, "guard", { cp.x, cp.y + 12 }, { 0, 0 }));
	for (Soldier &so : g.squad_mut(id)->soldiers) {
		so.x = so.tx = so.gx;
		so.y = so.ty = so.gy;
	}
	g.ammo = 0; // they cannot shoot back
	const Soldier &s0 = g.squad(id)->soldiers[0];
	const int z = spawn_frozen(g, s0.x + 0.5f, s0.y, 1e9f);
	run(g, 1.0f, false);
	CHECK(g.squad(id)->soldiers[0].hp == doctest::Approx(SOLDIER_HP - SOLDIER_BITE_DPS).epsilon(0.05));
	CHECK(g.horde.attacking[static_cast<size_t>(z)]);
	// Walkers on every soldier: all lost, squad gone.
	for (const Soldier &so : g.squad(id)->soldiers) {
		for (int i = 0; i < 4; ++i) {
			spawn_frozen(g, so.x + 0.3f * std::cos(i * 1.5f), so.y + 0.3f * std::sin(i * 1.5f), 1e9f);
		}
	}
	std::vector<GameEvent> evs = run(g, 25.0f, false);
	CHECK(count(evs, GameEvent::SoldierLost) == 4);
	const GameEvent *e = find(evs, GameEvent::SoldierLost);
	REQUIRE(e);
	CHECK(e->a == id);
	CHECK_FALSE(e->name.empty());
	CHECK(g.squad(id) == nullptr);
	CHECK(g.soldier_count() == 0);
}

TEST_CASE("losses: soldiers on a wall are safe from bites, but fall with a destroyed wall cell") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 7);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 30.0f);
	g.ammo = 0;
	const Soldier &s0 = g.squad(id)->soldiers[0];
	REQUIRE(s0.on_cell >= 0);
	spawn_frozen(g, s0.x + 0.3f, s0.y + 0.3f, 1e9f);
	run(g, 2.0f, false);
	CHECK(g.squad(id)->soldiers[0].hp == doctest::Approx(SOLDIER_HP));
	g.horde.clear();
	// Destroy the cell under soldier 0.
	const int cell = g.squad(id)->soldiers[0].on_cell;
	const std::string name = g.squad(id)->soldiers[0].name;
	int others_there = 0;
	for (const Soldier &so : g.squad(id)->soldiers) {
		others_there += so.on_cell == cell ? 1 : 0;
	}
	g.events.clear();
	const int si = g.struct_at[static_cast<size_t>(cell)];
	g.damage_structure(si, 1e9f);
	CHECK(count(g.events, GameEvent::SoldierLost) == others_there);
	CHECK(count(g.events, GameEvent::WallBreached) == 1);
	CHECK(g.squad(id)->soldiers.size() == static_cast<size_t>(4 - others_there));
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(so.name != name);
	}
}

// ---------------------------------------------------------------- automatic turrets

TEST_CASE("automatic turret: research, cost, no gunner, 1 kW, alert + 2 s delay, one alert per 30 s") {
	Game g;
	const CellPos cp = setup(g);
	g.set_supply_line(false); // exact ammo counts (balance pass 4: ammo flows in steadily)
	const CellPos t{ cp.x + 6, cp.y };
	REQUIRE(g.place("mg_nest", t, 2)); // arc centred east
	run(g, 0.5f);
	CHECK(at(g, t).jobs_filled == 1); // gunner
	CHECK(g.can_upgrade_turret(t).reason == "ERR_NOT_RESEARCHED");
	CHECK(g.can_upgrade_turret(t).required == "auto_turret");
	CHECK(g.can_upgrade_turret({ cp.x + 20, cp.y + 20 }).reason == "ERR_NOT_TURRET");
	g.complete_research_now("auto_turret");
	g.materials = 59;
	CHECK(g.can_upgrade_turret(t).reason == "ERR_NO_MATERIALS");
	g.materials = 1000;
	REQUIRE(g.upgrade_turret(t));
	CHECK(g.materials == 940);
	CHECK(at(g, t).automatic);
	CHECK(g.can_upgrade_turret(t).reason == "ERR_ALREADY_AUTOMATIC");
	CHECK_FALSE(g.upgrade_turret(t));
	run(g, 0.5f);
	CHECK(at(g, t).jobs_filled == 0); // no gunner job
	CHECK(g.jobs_of(at(g, t)) == 0);
	// Unpowered: does not fire.
	const int ammo0 = g.ammo;
	spawn_frozen(g, (t.x + 10.5f) * CELL, (t.y + 0.5f) * CELL, 1e9f);
	std::vector<GameEvent> evs = run(g, 4.0f, false);
	CHECK(g.ammo == ammo0);
	CHECK(count(evs, GameEvent::TurretAlert) == 0);
	// Powered (generator next to it): 1 kW by day.
	g.horde.clear();
	REQUIRE(g.place("generator", { t.x, t.y + 3 }, 0));
	run(g, 0.5f);
	CHECK(at(g, t).powered);
	CHECK(g.power_demand() == doctest::Approx(AUTO_TURRET_KW));
	const int z = spawn_frozen(g, (t.x + 10.5f) * CELL, (t.y + 0.5f) * CELL, 1e9f);
	(void)z;
	evs = run(g, 1.8f, false);
	CHECK(count(evs, GameEvent::TurretAlert) == 1);
	const GameEvent *al = find(evs, GameEvent::TurretAlert);
	REQUIRE(al);
	CHECK(al->cell == t);
	CHECK(g.ammo == ammo0); // 2 s delay
	run(g, 1.0f, false);
	CHECK(g.ammo < ammo0); // firing now
	// Target gone for > 5 s, back: a new delay, but no second alert within 30 s.
	g.horde.clear();
	run(g, 6.0f);
	CHECK(at(g, t).auto_state == 0);
	const int ammo1 = g.ammo;
	spawn_frozen(g, (t.x + 10.5f) * CELL, (t.y + 0.5f) * CELL, 1e9f);
	evs = run(g, 1.5f, false);
	CHECK(count(evs, GameEvent::TurretAlert) == 0);
	CHECK(g.ammo == ammo1);
	run(g, 1.5f, false);
	CHECK(g.ammo < ammo1);
	// Hold mode: never fires.
	REQUIRE(g.set_turret_mode(t, "hold"));
	run(g, 0.2f, false);
	const int ammo2 = g.ammo;
	run(g, 2.0f, false);
	CHECK(g.ammo == ammo2);
	CHECK(at(g, t).mode == TurretMode::Hold);
	CHECK(g.power_demand() == doctest::Approx(0.0f)); // hold draws nothing
}

// ---------------------------------------------------------------- CIWS

TEST_CASE("ciws: placement rules (research, wall tier 6/7 or open ground), arcs, 8 kW") {
	Game g;
	const CellPos cp = setup(g);
	const CellPos tower{ cp.x + 8, cp.y + 8 };
	PlaceCheck pc = g.can_place("ciws", tower, 0);
	CHECK(pc.reason == "ERR_NOT_RESEARCHED");
	CHECK(pc.required == "ciws");
	CHECK(pc.cost == 250);
	g.complete_research_now("ciws");
	CHECK(g.research_done(Research::AutoTurret));
	CHECK(g.research_done(Research::WallT6));
	CHECK(g.can_place("ciws", tower, 0).valid);
	// Low walls: too low.
	const CellPos w0{ cp.x - 10, cp.y - 10 }, w1{ cp.x + 10, cp.y - 10 };
	REQUIRE(g.build_wall_line(w0, w1, 5) == 21);
	CHECK(g.can_place("ciws", { cp.x, cp.y - 10 }, 0).reason == "ERR_WALL_TOO_LOW");
	for (int x = w0.x; x <= w1.x; ++x) {
		g.demolish({ x, w0.y });
	}
	REQUIRE(g.build_wall_line(w0, w1, 6) == 21);
	const CellPos wc{ cp.x, cp.y - 10 };
	REQUIRE(g.can_place("ciws", wc, 0).valid);
	REQUIRE(g.place("ciws", wc, 0));
	const Structure &cw = at(g, wc);
	CHECK(cw.kind == Kind::Ciws);
	CHECK(cw.on_wall);
	CHECK(cw.tier == 6);
	CHECK(cw.max_hp == doctest::Approx(400.0f + 900.0f));
	CHECK(cw.ciws.half_arc == doctest::Approx(120.0f * DEG));
	CHECK(std::fabs(wrap_angle(cw.ciws.yaw_center - 0.0f)) < 0.3f); // outward = north of the post
	CHECK(g.check_order(-1, "man_wall", w0, w1).reason == "ERR_UNKNOWN_SQUAD");
	// Tower on open ground: 360.
	REQUIRE(g.place("ciws", tower, 0));
	CHECK_FALSE(at(g, tower).on_wall);
	CHECK(at(g, tower).ciws.half_arc == doctest::Approx(PI));
	// Occupied / water.
	CHECK(g.can_place("ciws", tower, 0).reason == "ERR_OCCUPIED");
	// Power: 8 kW each.
	REQUIRE(g.place("generator", { tower.x + 2, tower.y }, 0));
	REQUIRE(g.place("pole", { cp.x + 4, cp.y - 5 }, 0));
	run(g, 0.5f);
	CHECK(at(g, tower).powered);
	CHECK(g.power_demand() >= 8.0f - 1e-3f);
	// Losing the wall CIWS breaches the wall; demolishing it leaves the wall.
	REQUIRE(g.demolish(wc));
	CHECK(at(g, wc).kind == Kind::Wall);
	CHECK(at(g, wc).tier == 6);
	REQUIRE(g.place("ciws", wc, 0));
	g.events.clear();
	g.damage_structure(struct_index(g, wc), 1e9f);
	CHECK(count(g.events, GameEvent::WallBreached) == 1);
}

TEST_CASE("ciws: spin-up, 50 rounds/s at the densest group, overheat + cool-down, noise, power") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("ciws");
	const CellPos t{ cp.x + 8, cp.y + 8 };
	REQUIRE(g.place("ciws", t, 0));
	g.ammo = 100000;
	// Unpowered: never fires.
	const Vec2 c = cell_center(t.x, t.y);
	spawn_frozen(g, c.x + 20.0f, c.y, 1e9f);
	run(g, 3.0f, false);
	CHECK(g.ammo == 100000);
	CHECK(at(g, t).ciws.spin == doctest::Approx(0.0f));
	REQUIRE(g.place("generator", { t.x, t.y + 3 }, 0));
	g.horde.clear();
	run(g, 0.5f);
	REQUIRE(at(g, t).powered);
	// Densest group: 1 walker at 15 m east, 5 in one cell 40 m west.
	const int lone = spawn_frozen(g, c.x + 15.0f, c.y, 1e9f);
	std::vector<int> group;
	for (int i = 0; i < 5; ++i) {
		group.push_back(spawn_frozen(g, c.x - 40.0f + 0.2f * i, c.y + 0.1f * i, 1e9f));
	}
	run(g, 0.5f, false);
	const int tgt = at(g, t).ciws.target;
	CHECK(tgt != lone);
	CHECK(std::find(group.begin(), group.end(), tgt) != group.end());
	CHECK(g.ammo == 100000); // still spinning up
	run(g, 1.0f, false);
	CHECK(at(g, t).ciws.spin == doctest::Approx(1.0f));
	const int a0 = g.ammo;
	run(g, 2.0f, false);
	CHECK(a0 - g.ammo == doctest::Approx(100).epsilon(0.1)); // 50 rounds/s
	CHECK(has_noise(g, "ciws"));
	float ciws_noise = 0.0f;
	for (const NoiseSourceInfo &n : g.noise_sources()) {
		if (std::string(n.kind) == "ciws") {
			ciws_noise = n.amount;
		}
	}
	CHECK(ciws_noise == doctest::Approx(NOISE_CIWS).epsilon(0.05));
	// Overheat after 8 s of continuous fire, then 5 s without firing.
	run(g, 6.5f, false);
	CHECK(at(g, t).ciws.overheated);
	const int a1 = g.ammo;
	run(g, 4.5f, false);
	CHECK(g.ammo == a1);
	run(g, 2.5f, false); // cooled (5 s) and spun up again
	CHECK_FALSE(at(g, t).ciws.overheated);
	CHECK(g.ammo < a1);
	// Modes.
	REQUIRE(g.set_turret_mode(t, "hold"));
	run(g, 0.5f, false);
	int a2 = g.ammo;
	run(g, 2.0f, false);
	CHECK(g.ammo == a2);
	CHECK(g.power_demand() == doctest::Approx(0.0f));
	REQUIRE(g.set_turret_mode(t, "horde_alert")); // 6 walkers < 15
	run(g, 3.0f, false);
	CHECK(g.ammo == a2);
	for (int i = 0; i < 12; ++i) {
		spawn_frozen(g, c.x + 25.0f + 0.3f * i, c.y + 5.0f, 1e9f);
	}
	run(g, 3.0f, false);
	CHECK(g.ammo < a2);
	REQUIRE(g.set_turret_mode(t, "last_line"));
	run(g, 0.5f, false);
	a2 = g.ammo;
	run(g, 2.0f, false);
	CHECK(g.ammo == a2); // no damaged wall in range
	REQUIRE(g.build_wall_line({ t.x + 3, t.y - 2 }, { t.x + 3, t.y + 2 }, 1) == 5);
	g.damage_structure(struct_index(g, { t.x + 3, t.y }), 60.0f);
	run(g, 3.0f, false);
	CHECK(g.ammo < a2);
	CHECK(g.set_turret_mode(t, "auto"));
	CHECK_FALSE(g.set_turret_mode(t, "berserk"));
	CHECK_FALSE(g.set_turret_mode({ cp.x + 30, cp.y + 30 }, "auto"));
	// A manned (non-automatic) MG has no modes.
	REQUIRE(g.place("mg_nest", { cp.x - 6, cp.y }, 0));
	CHECK_FALSE(g.set_turret_mode({ cp.x - 6, cp.y }, "hold"));
}

TEST_CASE("ciws: kills walkers (30 damage x 30 %) and uses ammo fast") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("ciws");
	const CellPos t{ cp.x + 8, cp.y + 8 };
	REQUIRE(g.place("ciws", t, 0));
	REQUIRE(g.place("generator", { t.x, t.y + 3 }, 0));
	run(g, 0.5f);
	const Vec2 c = cell_center(t.x, t.y);
	for (int i = 0; i < 20; ++i) {
		spawn_frozen(g, c.x - 30.0f + 0.4f * (i % 5), c.y + 0.4f * (i / 5));
	}
	const int k0 = g.zombies_killed, a0 = g.ammo;
	run(g, 8.0f, false);
	CHECK(g.zombies_killed - k0 == 20);
	CHECK(a0 - g.ammo > 20 * 4 * 2); // ~11 rounds per kill
}

// ---------------------------------------------------------------- research

TEST_CASE("research: sniper_training, auto_turret, ciws nodes") {
	const int sn = research_from_id("sniper_training"), at_ = research_from_id("auto_turret"), cw = research_from_id("ciws");
	REQUIRE(sn >= 0);
	REQUIRE(at_ >= 0);
	REQUIRE(cw >= 0);
	CHECK(std::string(research_info(sn).branch) == "defence");
	CHECK(research_info(sn).cost == 25);
	CHECK(research_info(sn).hours == doctest::Approx(3.0f));
	CHECK(research_info(sn).prereq == static_cast<int>(Research::MgDrill));
	CHECK(research_info(at_).cost == 40);
	CHECK(research_info(at_).hours == doctest::Approx(4.0f));
	CHECK(research_info(at_).prereq == static_cast<int>(Research::FastTraverse));
	CHECK(research_info(cw).cost == 90);
	CHECK(research_info(cw).hours == doctest::Approx(6.0f));
	CHECK(research_info(cw).prereq == at_);
	CHECK(research_info(cw).prereq2 == static_cast<int>(Research::WallT6));
	CHECK(std::string(research_info(cw).unlocks) == "ciws");
	CHECK(research_for_kind(Kind::Ciws) == cw);
	CHECK(RESEARCH_COUNT == 55); // drone thermal: + 1; outposts: + 2; coal plant: + grid_repair, coal_power; petrol: + fuel_runs; illumination: + 2; step 3e: + 6 intel nodes; step 3f: + 3 vehicle nodes; air support: + heli_payload; building levels: + 8; artillery: + mortar_pit, howitzer; air wing: + attack_helicopters, airfield, gunship; jet strikes: + jet_strikes, fuel_air_bomb; MLRS: + mlrs, laser_designation
	Game g;
	g.new_game(42);
	g.rp = 1000.0f;
	// CIWS from scratch: mg_drill, fast_traverse, auto_turret, wall_t2..t6, ciws = 9 > 8 slots.
	CHECK_FALSE(g.queue_research("ciws"));
	g.complete_research_now("wall_t5");
	REQUIRE(g.queue_research("ciws"));
	CHECK(g.research_queue().size() == 5);
	CHECK(g.research_queue().back() == cw);
}

// ---------------------------------------------------------------- hostile input

TEST_CASE("defence: hostile input") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("ciws");
	g.complete_research_now("sniper_training");
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	const CellPos bad[] = { { INT_MIN, INT_MIN }, { INT_MAX, INT_MAX }, { -1, 0 }, { 0, -1 }, { MAP_W, MAP_H }, { INT_MIN, 5 } };
	for (const CellPos &a : bad) {
		for (const CellPos &b : bad) {
			CHECK_FALSE(g.order_squad(id, "man_wall", a, b));
			CHECK_FALSE(g.order_squad(id, "guard", a, b));
			CHECK(g.check_order(id, "man_wall", cp, b).walkway.empty());
		}
		CHECK_FALSE(g.upgrade_turret(a));
		CHECK_FALSE(g.set_turret_mode(a, "auto"));
		CHECK_FALSE(g.can_place("ciws", a, 0).valid);
		CHECK(g.order_squad(id, "return", a, a)); // return ignores the cells
	}
	CHECK_FALSE(g.order_squad(INT_MIN, "return", cp, cp));
	CHECK_FALSE(g.order_squad(INT_MAX, "return", cp, cp));
	CHECK_FALSE(g.order_squad(id, "", cp, cp));
	CHECK_FALSE(g.requisition(std::string("rifle_squad\0x", 13)));
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	CHECK_FALSE(g.line_of_sight(nan, 0.0f, 10.0f, 10.0f));
	CHECK_FALSE(g.line_of_sight(0.0f, 0.0f, inf, -inf));
	CHECK(g.line_of_sight(-1e9f, -1e9f, 1e9f, 1e9f)); // clamped to the map (open field diagonal)
	g.debug_add_cp(nan);
	g.debug_add_cp(-50.0f);
	g.debug_add_cp(inf);
	CHECK(std::isfinite(g.cp));
	g.cp = nan;
	CHECK(std::string(g.requisitions()[0].reason) != "");
	CHECK_FALSE(g.requisition("rifle_squad"));
	g.cp = 0.0f;
	// Game over: nothing goes.
	g.debug_add_cp(500.0f);
	g.game_over = true;
	CHECK_FALSE(g.requisition("rifle_squad"));
	CHECK_FALSE(g.order_squad(id, "return", cp, cp));
	CHECK(std::string(g.requisitions()[0].reason) == "ERR_GAME_OVER");
}

TEST_CASE("defence: barracks destroyed at night with soldiers in bed loses them") {
	Game g;
	const CellPos cp = setup(g);
	add_barracks(g);
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 3.5f) * CELL);
	g.skip_to_night();
	run(g, 25.0f);
	int inside = 0;
	for (const Soldier &so : g.squad(id)->soldiers) {
		inside += so.inside ? 1 : 0;
	}
	REQUIRE(inside == 4);
	const int b = g.squad(id)->soldiers[0].home;
	REQUIRE(b >= 0);
	g.events.clear();
	g.damage_structure(b, 1e9f);
	CHECK(count(g.events, GameEvent::SoldierLost) == 4);
	CHECK(g.squad(id) == nullptr);
}

// ---------------------------------------------------------------- DevPiet review (3d)

namespace {

// Runs until the upgrade queue is empty (crew upgrades by day); false when it never empties.
bool finish_upgrades(Game &g) {
	for (int i = 0; i < 60 && g.upgrading() > 0; ++i) {
		run(g, 10.0f);
	}
	return g.upgrading() == 0;
}

} // namespace

TEST_CASE("patrol: a wall upgrade that takes the walkway away re-spreads the squad (back to return)") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t5");
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 7);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 30.0f);
	for (const Soldier &so : g.squad(id)->soldiers) {
		REQUIRE(so.on_cell >= 0);
	}
	// Tier 4 -> 5 (gappy steel, no walkway): finished in place (walls_tier_version only).
	REQUIRE(g.upgrade_walls(a, b, 5) == 7);
	REQUIRE(finish_upgrades(g));
	REQUIRE(at(g, a).tier == 5);
	run(g, 0.5f);
	CHECK(g.squad(id)->order == SquadOrder::Return);
	CHECK(g.squad(id)->soldiers.size() == 4); // stepped down, nobody lost
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(so.on_cell < 0);
	}
}

TEST_CASE("patrol: a wall upgrade that adds walkway cells to the line spreads the squad over them") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t4");
	const CellPos a{ cp.x - 6, cp.y - 8 }, m{ cp.x - 4, cp.y - 8 }, m1{ cp.x - 3, cp.y - 8 }, b{ cp.x + 6, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, m, 4) == 3);
	REQUIRE(g.build_wall_line(m1, b, 1) == 10);
	REQUIRE(add_stairs(g, { cp.x - 5, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 1.0f);
	REQUIRE(g.squad(id)->walk_cells.size() == 3);
	REQUIRE(g.upgrade_walls(m1, b, 4) == 10);
	REQUIRE(finish_upgrades(g));
	run(g, 0.5f);
	const Squad *q = g.squad(id);
	CHECK(q->order == SquadOrder::ManWall);
	CHECK(q->walk_cells.size() == 13);
	CHECK(q->soldiers[3].hi == 12); // the last soldier's stretch ends on the new far end
}

TEST_CASE("line of sight: follows a wall tier upgrade in place (cached grid)") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t5");
	const CellPos w{ cp.x + 10, cp.y - 10 };
	const Vec2 p0 = cell_center(w.x - 5, w.y), p1 = cell_center(w.x + 5, w.y);
	REQUIRE(g.build_wall_line(w, w, 4) == 1);
	CHECK_FALSE(g.line_of_sight(p0.x, p0.y, p1.x, p1.y));
	REQUIRE(g.upgrade_walls(w, w, 5) == 1);
	REQUIRE(finish_upgrades(g));
	bool see = false;
	CHECK(g.line_of_sight(p0.x, p0.y, p1.x, p1.y, &see));
	CHECK(see);
	// Diagonal neighbours: the side cell the ray crosses between them still counts.
	const CellPos s{ w.x, w.y + 3 };
	REQUIRE(g.build_wall_line({ s.x + 1, s.y }, { s.x + 1, s.y }, 4) == 1);
	const float ax = static_cast<float>(s.x) * CELL + 1.9f, ay = static_cast<float>(s.y) * CELL + 0.5f;
	const float bx = static_cast<float>(s.x + 1) * CELL + 0.1f, by = static_cast<float>(s.y + 1) * CELL + 1.0f;
	CHECK_FALSE(g.line_of_sight(ax, ay, bx, by));
	CHECK(g.line_of_sight(ax, ay, bx, ay)); // into the wall cell itself: end cells never block
}

TEST_CASE("patrol: an MG put on (or demolished from) a manned wall cell keeps the soldier on it") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("wall_t7");
	g.complete_research_now("ciws");
	const CellPos a{ cp.x - 3, cp.y - 8 }, b{ cp.x + 3, cp.y - 8 };
	REQUIRE(g.build_wall_line(a, b, 4) == 7);
	REQUIRE(add_stairs(g, { cp.x, cp.y - 7 }));
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 5.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", a, b));
	run(g, 30.0f);
	// Freeze the patrol: everyone pauses on a cell centre.
	for (int i = 0; i < 300; ++i) {
		run(g, 1.0f / 30.0f);
		bool all = true;
		for (const Soldier &so : g.squad(id)->soldiers) {
			const Vec2 c = cell_center(so.on_cell % g.terrain.w, so.on_cell / g.terrain.w);
			all = all && so.on_cell >= 0 && so.pause > 0.5f && so.x == c.x && so.y == c.y;
		}
		if (all) {
			break;
		}
	}
	const int cell = g.squad(id)->soldiers[0].on_cell;
	REQUIRE(cell >= 0);
	const CellPos c{ cell % g.terrain.w, cell / g.terrain.w };
	REQUIRE(g.place("mg_nest", c, 0));
	CHECK(g.squad(id)->soldiers[0].on_cell == cell);
	run(g, 0.2f);
	CHECK(g.squad(id)->soldiers[0].on_cell == cell);
	CHECK(g.squad(id)->order == SquadOrder::ManWall);
	// Demolished: the tier 4 wall comes back under them, still a walkway.
	REQUIRE(g.demolish(c));
	CHECK(g.squad(id)->soldiers[0].on_cell == cell);
	// A CIWS is no walkway: they step down (not lost).
	REQUIRE(g.upgrade_walls(a, b, 6) == 7);
	REQUIRE(finish_upgrades(g));
	const int cell2 = g.squad(id)->soldiers[0].on_cell;
	REQUIRE(cell2 >= 0);
	REQUIRE(g.place("ciws", { cell2 % g.terrain.w, cell2 / g.terrain.w }, 0));
	CHECK(g.squad(id)->soldiers[0].on_cell < 0);
	CHECK(g.squad(id)->soldiers.size() == 4);
}

TEST_CASE("rifles: an idle soldier looks for targets every 0.5-0.65 s and engages a newcomer in time") {
	Game g;
	const CellPos cp = setup(g);
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 10.5f) * CELL);
	REQUIRE(g.order_squad(id, "guard", { cp.x, cp.y + 10 }, { 0, 0 }));
	for (Soldier &so : g.squad_mut(id)->soldiers) {
		so.x = so.tx = so.gx;
		so.y = so.ty = so.gy;
	}
	run(g, 2.0f); // at their spots, nothing to shoot
	const int z = spawn_frozen(g, (cp.x + 0.5f) * CELL, (cp.y + 20.5f) * CELL, 1e9f);
	int frames = 0;
	bool all = false;
	for (; frames < 30 && !all; ++frames) {
		run(g, 1.0f / 30.0f, false);
		all = true;
		for (const Soldier &so : g.squad(id)->soldiers) {
			all = all && so.target == z;
		}
	}
	CHECK(all);
	CHECK(frames <= 20); // within 0.65 s
}

// ---------------------------------------------------------------- base side (playtest fixes)

namespace {

// A closed square ring of tier-4 walls (walkway) at offset r round the post: cells cp-r .. cp+r.
void build_ring(Game &g, CellPos cp, int r) {
	g.complete_research_now("wall_t4");
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y - r }, { cp.x + r, cp.y - r }, 4) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r, cp.y - r + 1 }, { cp.x + r, cp.y + r }, 4) > 0);
	REQUIRE(g.build_wall_line({ cp.x + r - 1, cp.y + r }, { cp.x - r, cp.y + r }, 4) > 0);
	REQUIRE(g.build_wall_line({ cp.x - r, cp.y + r - 1 }, { cp.x - r, cp.y - r + 1 }, 4) > 0);
	REQUIRE(add_stairs(g, { cp.x - 3, cp.y - r + 1 })); // inside, against the north wall
}

int cell_of(const Game &g, float x, float y) {
	return static_cast<int>(y / CELL) * g.terrain.w + static_cast<int>(x / CELL);
}

} // namespace

TEST_CASE("troop helicopter: with no landing zone inside a closed ring it fast-ropes the squad down by the post door") {
	Game g;
	const CellPos cp = setup(g);
	g.complete_research_now("barracks");
	REQUIRE(g.place("barracks", { cp.x - 4, cp.y + 3 }, 0));
	build_ring(g, cp, 6); // interior too small for a landing zone (the post fills the middle)
	run(g, 0.1f);
	// The supply helicopter's nearest zone lies outside the ring (the old troop landing spot).
	const Vec2 out = g.supply_landing();
	g.debug_add_cp(1000.0f);
	REQUIRE(g.requisition("rifle_squad"));
	CHECK_FALSE(g.base_side(cell_of(g, out.x, out.y)));
	const SupplyFlight &f = g.troop_flight();
	CHECK(f.crate); // hovers, the squad fast-ropes down
	CHECK(g.base_side(cell_of(g, f.landing.x, f.landing.y)));
	CHECK(f.landing.x == doctest::Approx(cell_center(cp.x, cp.y + 2).x)); // the post door (south side)
	CHECK(f.landing.y == doctest::Approx(cell_center(cp.x, cp.y + 2).y));
	std::vector<GameEvent> evs = run(g, 20.5f);
	REQUIRE(count(evs, GameEvent::SquadArrived) == 1);
	const int id = g.squads()[0].id;
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(g.base_side(cell_of(g, so.x, so.y)));
	}
	// They can man the ring and get there.
	REQUIRE(g.order_squad(id, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }));
	run(g, 40.0f);
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(so.on_cell >= 0);
	}
}

TEST_CASE("troop helicopter: a landing zone inside a large ring is used even when one outside is as near") {
	Game g;
	const CellPos cp = setup(g);
	build_ring(g, cp, 13);
	g.complete_research_now("barracks");
	REQUIRE(g.place("barracks", { cp.x - 4, cp.y + 3 }, 0));
	g.debug_add_cp(1000.0f);
	REQUIRE(g.requisition("rifle_squad"));
	const SupplyFlight &f = g.troop_flight();
	CHECK_FALSE(f.crate);
	CHECK(g.base_side(cell_of(g, f.landing.x, f.landing.y)));
	run(g, 20.5f);
	REQUIRE(g.squads().size() == 1);
	for (const Soldier &so : g.squads()[0].soldiers) {
		CHECK(g.base_side(cell_of(g, so.x, so.y)));
	}
}

TEST_CASE("orders: a squad outside a closed ring is cut off; outside guard points and unreachable walkways are refused") {
	Game g;
	const CellPos cp = setup(g);
	build_ring(g, cp, 6);
	REQUIRE(g.build_wall_line({ cp.x - 4, cp.y - 12 }, { cp.x + 4, cp.y - 12 }, 4) == 9); // outside the ring
	REQUIRE(add_stairs(g, { cp.x, cp.y - 11 })); // stairs, but between the walls: outside the ring
	const int out = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 10.5f) * CELL);
	const int in = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 3.5f) * CELL);
	run(g, 0.1f);
	CHECK(g.check_order(out, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }).reason == "ERR_SQUAD_CUT_OFF");
	CHECK(g.check_order(out, "guard", { cp.x - 2, cp.y - 2 }, { 0, 0 }).reason == "ERR_SQUAD_CUT_OFF");
	CHECK_FALSE(g.order_squad(out, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }));
	CHECK(g.order_squad(out, "return", { 0, 0 }, { 0, 0 }));
	// The squad inside: the ring is fine, the outer wall and ground outside are not.
	CHECK(g.check_order(in, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }).valid);
	OrderCheck c = g.check_order(in, "man_wall", { cp.x - 4, cp.y - 12 }, { cp.x + 4, cp.y - 12 });
	CHECK_FALSE(c.valid);
	CHECK(c.reason == "ERR_UNREACHABLE");
	CHECK(g.check_order(in, "guard", { cp.x, cp.y + 14 }, { 0, 0 }).reason == "ERR_OUTSIDE_PERIMETER");
	CHECK(g.check_order(in, "guard", { cp.x - 3, cp.y - 3 }, { 0, 0 }).valid);
	// A line across the ring wall and the outer wall: only the reachable (ring) cells are walkway.
	c = g.check_order(in, "man_wall", { cp.x, cp.y - 4 }, { cp.x, cp.y - 13 });
	CHECK(c.valid);
	REQUIRE(c.walkway.size() == 1);
	CHECK(c.walkway[0].y == cp.y - 6);
	// With a gate in the ring the outside squad can come in (through the gate) and man the wall.
	REQUIRE(g.place("gate", { cp.x, cp.y + 6 }, 0));
	run(g, 0.1f);
	REQUIRE(g.order_squad(out, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }));
	run(g, 60.0f);
	for (const Soldier &so : g.squad(out)->soldiers) {
		CHECK(so.on_cell >= 0);
	}
}

TEST_CASE("patrol: soldiers never leave the base side through a gate on the way to a corner post") {
	Game g;
	const CellPos cp = setup(g);
	build_ring(g, cp, 6);
	REQUIRE(g.place("gate", { cp.x - 5, cp.y - 6 }, 0)); // next to the north-west corner
	const int id = g.debug_spawn_squad(SquadKind::Rifle, (cp.x + 0.5f) * CELL, (cp.y + 3.5f) * CELL);
	REQUIRE(g.order_squad(id, "man_wall", { cp.x - 6, cp.y - 6 }, { cp.x + 6, cp.y - 6 }));
	const int corner = g.cell_index({ cp.x - 6, cp.y - 6 });
	REQUIRE(g.squad(id)->walk_cells.front() == corner); // soldier 0's stretch starts at the corner
	for (int i = 0; i < 40 * 30; ++i) {
		g.step(1.0f / 30.0f);
		g.horde.clear();
		g.events.clear();
		for (const Soldier &so : g.squad(id)->soldiers) {
			const int c = cell_of(g, so.x, so.y);
			if (so.on_cell >= 0) {
				continue;
			}
			// On the ground: always a base-side cell (climbing: the foot cell or the wall cell itself).
			const bool wall = std::find(g.squad(id)->walk_cells.begin(), g.squad(id)->walk_cells.end(), c) != g.squad(id)->walk_cells.end();
			REQUIRE((g.base_side(c) || (so.climbing && wall)));
		}
	}
	for (const Soldier &so : g.squad(id)->soldiers) {
		CHECK(so.on_cell >= 0);
	}
	// Survivors still walk through own gates (friendly field unchanged).
	CHECK(g.survivor_walkable(g.cell_index({ cp.x - 5, cp.y - 6 })));
}

TEST_CASE("wall guns sit on a sponson outside the wall and sweep along it") {
	Game g;
	g.new_game(42);
	g.materials = 5000;
	g.complete_research_now("wall_t4");
	const CellPos cp = g.command_post_cell();
	const CellPos a{ cp.x - 10, cp.y - 10 }, b{ cp.x + 10, cp.y - 10 };
	REQUIRE(g.build_wall_line(a, b, 4) == 21);
	const CellPos cell{ cp.x, cp.y - 10 };
	REQUIRE(g.place("mg_nest", cell, 0));
	const Structure *s = g.structure_at(cell);
	REQUIRE(s);
	REQUIRE(s->on_wall);
	// The wall runs east-west north of the post: the sponson points north (away from the post).
	CHECK(s->mount_ox == doctest::Approx(0.0f));
	CHECK(s->mount_oy == doctest::Approx(-WALL_SPONSON_OUT));
	const Vec2 c = cell_center(cell.x, cell.y);
	CHECK(s->mg.y == doctest::Approx(c.y - WALL_SPONSON_OUT));
	// A walker at the foot of the wall 9 cells along it (outside) is in the arc both ways.
	const Vec2 east = cell_center(cell.x + 9, cell.y - 1), west = cell_center(cell.x - 9, cell.y - 1);
	CHECK(s->mg.in_arc(east.x, east.y));
	CHECK(s->mg.in_arc(west.x, west.y));
	// Inside the base, behind the gun: not in the arc.
	const Vec2 inside = cell_center(cell.x, cell.y + 6);
	CHECK_FALSE(s->mg.in_arc(inside.x, inside.y));
	// R moves it to the inner face.
	REQUIRE(g.rotate_structure(cell, 2));
	s = g.structure_at(cell);
	CHECK(s->mount_in);
	CHECK(s->mount_oy == doctest::Approx(WALL_SPONSON_OUT));
	CHECK(s->mg.in_arc(inside.x, inside.y));
}
