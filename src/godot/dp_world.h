// DPWorld: the only node the UI talks to. Wraps dp::Game and renders the world.
// Contract: docs/ARCHITECTURE.md.
#pragma once

#include <godot_cpp/classes/image.hpp>

#include <godot_cpp/classes/cpu_particles3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/spot_light3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "core/game.h"
#include <type_traits>
#include "dp_fx.h"
#include "dp_look.h"
#include "dp_walls.h"

namespace godot {

// Step 3f vehicle gate (wide gate, 3 cells in a wall line). The render side builds against cores
// with and without the kind: dp::Kind::VehicleGate once the core has it, else Kind::Count, which no
// built structure ever has.
template <typename K, typename = void>
struct VehicleGateKind {
	static constexpr K value = K::Count;
};
template <typename K>
struct VehicleGateKind<K, std::void_t<decltype(K::VehicleGate)>> {
	static constexpr K value = K::VehicleGate;
};
inline constexpr dp::Kind KIND_VEHICLE_GATE = VehicleGateKind<dp::Kind>::value;
inline bool is_vehicle_gate(const dp::Structure *s) { return s && KIND_VEHICLE_GATE != dp::Kind::Count && s->kind == KIND_VEHICLE_GATE; }

// Visual top of a wall of each tier above the ground (dp_walls.cpp builds the meshes to these).
// 1 crowd barriers, 2 stakes, 3 chain-link + coil, 4 palisade, 5 steel, 6 T-walls, 7 poured wall.
inline float wall_top_height(int tier) {
	static constexpr float TOP[8] = { 1.3f, 1.3f, 1.8f, 2.75f, 3.35f, 2.68f, 3.6f, 5.05f };
	return TOP[tier < 1 ? 1 : (tier > 7 ? 7 : tier)];
}

// Walkway deck surface above the ground per wall tier (dp_walls.cpp: tier 4 boards at 2.3 m,
// tier 6 scaffold boards 2.47 m, tier 7 slab 4.42 m); 0 for tiers without a walkway.
// Shared by the soldier renderer and get_cell_info ("deck_height", for the order previews).
inline float walkway_height(int tier) {
	switch (tier) {
		case 4:
			return 2.3f;
		case 6:
			return 2.47f;
		case 7:
			return 4.42f;
		default:
			return 0.0f;
	}
}

// MG tower geometry (shared by the renderer, tracers, arc preview and cable attach points).
// A free-standing tower puts its deck at 3.4 m; a wall-mounted MG sits on a steel stand that
// straddles the wall, 1.9 m on low walls and just above the wall top on taller tiers (tier 7:
// 5.2 m), so the gun always clears the wall and the gunner stands on the deck. The turret pivots
// 0.7 m above the deck (spade grips at the gunner's hands, gun clear of the sandbags), the barrel axis is 0.15 m above the pivot and the gun is pitched slightly
// down so it covers the ground beyond the wall.
constexpr float MG_TOWER_DECK = 3.4f;
constexpr float MG_WALL_DECK = 1.9f;
constexpr float MG_PIVOT_ABOVE_DECK = 0.7f;
// Gunner figure on the deck: standing this far behind the pivot (inside the sandbag ring), hands
// on the spade grips MG_GRIP_BEHIND behind the pivot and MG_GRIP_ABOVE above the barrel axis.
constexpr float MG_GRIP_BEHIND = 0.37f;
constexpr float MG_GRIP_ABOVE = 0.05f;
inline float mg_gunner_behind(bool on_wall) { return on_wall ? 0.5f : 0.54f; }
constexpr float MG_BARREL_ABOVE_PIVOT = 0.15f;
// Spectre gunship gun muzzles in the aircraft frame (nose -z, left -x, origin under the fuselage
// centre): 25 mm, 40 mm, 105 mm. The model's barrels end here and the muzzle flash pops here.
// Global shader parameter (float 0/1) read by the people, vehicle and fire materials: the gunner's
// thermal view (DPWorld::set_thermal).
inline constexpr const char *THERMAL_PARAM = "dp_thermal";
inline constexpr float GUNSHIP_MUZZLE[3][3] = { { -2.45f, 1.5f, -4.2f }, { -2.95f, 1.72f, 2.9f }, { -3.85f, 1.7f, 4.0f } };
inline float mg_deck_height(bool on_wall, int tier = 1) {
	return on_wall ? std::max(MG_WALL_DECK, wall_top_height(tier) + 0.15f) : MG_TOWER_DECK;
}
// Wall-mounted stand: leg offset from the cell centre and where the legs start. On the tier 7
// wall the stand sits on the wall top (legs inside the wall's width); lower tiers stand on the ground.
inline float mg_leg_offset(bool on_wall, int tier = 1) { return on_wall ? (tier >= 7 ? 0.3f : 0.55f) : 0.78f; }
inline float mg_leg_base(bool on_wall, int tier = 1) { return on_wall && tier >= 7 ? 4.4f : 0.0f; }
inline float mg_gun_pitch(bool on_wall) { return on_wall ? 0.06f : 0.12f; } // radians, nose down
// Step 3f: height of a vehicle's gun axis (turret pivot) above the ground; the vehicle models are
// built to these (tracers then start at the drawn muzzle, see update_vehicle_visuals).
inline float vehicle_turret_height(dp::VehicleKind k) {
	static constexpr float H[dp::VEH_KINDS] = { 2.3f, 2.95f, 2.4f, 2.0f, 1.8f, 1.0f, 3.0f }; // 4x4, MRAP, APC, tank, MLRS pod pivot, tanker (its tank), outpost kit (gun on its roof)
	const int i = static_cast<int>(k);
	return H[i < 0 ? 0 : (i >= dp::VEH_KINDS ? dp::VEH_KINDS - 1 : i)];
}
// Step 3d CIWS: barrel cluster height above the cell's ground (tower on a short pedestal, or on the
// wall top for a wall mount).
inline float ciws_barrel_height(bool on_wall, int tier = 1) { return on_wall ? wall_top_height(tier) + 0.9f : 2.6f; }
// Barrel axis height at the pivot above the cell's ground.
inline float mg_barrel_height(bool on_wall, int tier = 1) { return mg_deck_height(on_wall, tier) + MG_PIVOT_ABOVE_DECK + MG_BARREL_ABOVE_PIVOT; }
// Height of the barrel tip (core MG_MUZZLE_OFFSET ahead of the pivot), where tracers start.
inline float mg_muzzle_height(bool on_wall, int tier = 1) { return mg_barrel_height(on_wall, tier) - 1.2f * std::sin(mg_gun_pitch(on_wall)); }

// A MultiMesh written through one float buffer per update. The buffer only grows (doubling), so
// steady-state frames do no allocation; only visible_instance_count changes with the count.
// Per-frame batches can use two buffers in turn (`double_buffer`), so writing this frame never
// hits copy-on-write on an array the rendering server may still hold from the previous frame.
struct MMBatch {
	MultiMeshInstance3D *inst = nullptr;
	Ref<MultiMesh> mm;
	PackedFloat32Array bufs[2];
	int cur = 0;
	int capacity = 0;
	int count = 0;
	int visible = -1; // last visible_instance_count sent
	bool colors = false;
	bool custom = false; // per-instance INSTANCE_CUSTOM (4 floats after the colour)
	bool double_buffer = false;

	void init(Node3D *parent, const Ref<Mesh> &mesh, bool use_colors, bool cast_shadows = true, int reserve = 0,
			bool per_frame = false, bool use_custom = false);
	int stride() const { return 12 + (colors ? 4 : 0) + (custom ? 4 : 0); }
	// Starts a new frame of `n` instances; returns write pointer.
	float *begin(int n);
	void end();
	// Changes one instance colour in place (no full buffer upload). Keeps the CPU copy in sync.
	void set_color(int index, const Color &c);
	// Changes one instance's custom data in place (same idea as set_color).
	void set_custom(int index, const Color &c);
};

class DPWorld : public Node3D {
	GDCLASS(DPWorld, Node3D)

public:
	DPWorld();
	~DPWorld() override;

	void _ready() override;
	void _process(double delta) override;

	// --- Contract API
	void new_game(int64_t seed);
	Vector2i world_to_cell(const Vector3 &pos) const;
	Vector3 cell_to_world(const Vector2i &cell) const;
	Vector2i get_map_size() const;
	Vector2i get_command_post_cell() const; // top-left cell of the 2x2 command post
	Vector2 get_base_center() const; // centre of the post / bunker footprint in metres (x, y = world x, z); (-1, -1) before start
	Dictionary get_cell_info(const Vector2i &cell) const;
	Dictionary preview_wall_line(const Vector2i &from, const Vector2i &to, int tier = -1) const;
	int build_wall_line(const Vector2i &from, const Vector2i &to, int tier = -1);
	Dictionary can_place(const String &kind, const Vector2i &cell, int rotation) const;
	bool place(const String &kind, const Vector2i &cell, int rotation);
	bool demolish(const Vector2i &cell);
	bool toggle_gate(const Vector2i &cell);
	bool rotate_structure(const Vector2i &cell, int rotation); // MG nest only, free
	void set_gate_auto(bool enabled);
	void set_auto_repair(bool enabled);
	Array get_power_links() const;
	Dictionary get_mg_arc(const Vector2i &cell) const;
	Dictionary get_mg_arc_preview(const Vector2i &cell, int rotation) const;
	// Wall-mount placement (MG tower, CIWS, motion sensor): the wall cell the mouse ray really hits,
	// counting the wall's height, so pointing at a wall top picks that wall and not the ground behind
	// it; else a wall cell right next to the ground hit (snap). (-1, -1): no wall there.
	Vector2i pick_wall_cell(const Vector3 &origin, const Vector3 &dir, const Vector3 &ground) const;
	// Wall cells within `radius` cells of `center` where `kind` can be mounted ("ok") and, for a
	// CIWS, walls that are too low ("low"); world points on the wall top, for the build preview.
	Dictionary get_wall_mount_cells(const String &kind, const Vector2i &center, int radius) const;
	void set_time_scale(double scale);
	void skip_to_night();
	void skip_to_day();
	Dictionary get_state() const;
	static String get_version();
	// Step 3a economy
	Array get_survivors() const;
	void set_job_priority(const PackedStringArray &order);
	void set_power_rule(const String &rule, const Variant &value);
	Vector2i get_footprint(const String &kind, int rotation) const; // rotated size in cells, (1,1) for unknown
	// Step 3b research + wall tiers
	Array get_research_tree() const;
	bool queue_research(const String &id);
	bool dequeue_research(const String &id);
	Array get_wall_tiers() const;
	Dictionary preview_upgrade(const Vector2i &from, const Vector2i &to, int tier = -1) const;
	int upgrade_walls(const Vector2i &from, const Vector2i &to, int tier = -1);
	Dictionary preview_upgrade_section(const Vector2i &cell, int tier = -1) const;
	int upgrade_section(const Vector2i &cell, int tier = -1);
	// Step 3c HQ and logistics
	Dictionary preview_hq(const Vector2i &anchor) const;
	bool upgrade_hq(const Vector2i &anchor);
	Dictionary preview_upgrade_loop(const Vector2i &cell, int tier = -1) const;
	int upgrade_loop(const Vector2i &cell, int tier = -1);
	// Step 3d defence on the walls
	Array get_requisitions() const;
	bool requisition(const String &id);
	Array get_squads() const;
	bool order_squad(int squad_id, const String &order, const Vector2i &from, const Vector2i &to);
	// Minimap: one pixel per cell (terrain, hill shading, roads, buildings, walls), RGB8.
	Ref<Image> get_minimap_image() const;
	int get_minimap_version() const;
	Array wall_run_at(const Vector2i &cell, int max_len) const;
	Dictionary preview_squad_order(int squad_id, const String &order, const Vector2i &from, const Vector2i &to) const;
	Dictionary can_upgrade_turret(const Vector2i &cell) const;
	bool upgrade_turret(const Vector2i &cell);
	// Building levels (windmill): next level of the building on `cell`; every building of a kind.
	Dictionary can_upgrade_building(const Vector2i &cell) const;
	bool upgrade_building(const Vector2i &cell);
	Dictionary preview_upgrade_all(const String &kind) const;
	int upgrade_all_buildings(const String &kind);
	bool set_turret_mode(const Vector2i &cell, const String &mode);
	Dictionary get_ciws_arc_preview(const Vector2i &cell) const;
	// Step 3e detection
	void set_fog_of_war(bool enabled);
	void set_unlimited_points(bool enabled);
	// Creative mode (docs/ARCHITECTURE.md "Creative mode"), set right after new_game.
	void set_creative(bool enabled);
	void set_creative_hordes(bool enabled);
	int creative_horde(int count);
	int creative_clear_dead();
	Array get_contacts() const;
	Array get_smoke_clouds() const; // smoke in the simulation (dev / tests)
	double get_smoke_depth(const Vector3 &from, const Vector3 &to) const;
	Array get_drones() const;
	// Coal plant: {} when the map has none, else {pos, x, y, held, started, on, connected, kw, kw_max, start_cost,
	// dead, contested, claim, pylons, pylons_down, reason ("" = can be switched on)}.
	Dictionary get_coal_plant() const;
	bool set_coal_plant(bool on);
	Array get_old_pylons() const; // [{x, y, pos, standing, fix (0..1), contested}]
	void debug_take_plant(); // debug builds
	Array get_petrol_stations() const; // [{id, pos, x, y, fuel, fuel_max, claimed, contested, claim, tankers}]
	bool drone_investigate(const Vector2i &station_cell, double x, double y);
	Dictionary can_drone_investigate(const Vector2i &station_cell, double x, double y) const;
	bool drone_recall(const Vector2i &station_cell);
	bool set_drone_auto(const Vector2i &station_cell, bool enabled);
	bool set_drone_auto_radar(const Vector2i &station_cell, bool enabled);
	Dictionary can_place_mines(const Vector2i &from, const Vector2i &to) const;
	int place_mines(const Vector2i &from, const Vector2i &to);
	Dictionary can_rearm_mines(const Vector2i &from, const Vector2i &to) const;
	int rearm_mines(const Vector2i &from, const Vector2i &to);
	int clear_mines(const Vector2i &from, const Vector2i &to);
	PackedInt32Array get_mines() const; // cell_index * 4 + state (1 armed, 2 spent)
	int get_mines_version() const;
	// Forest clearing (rectangles a..b, max CLEAR_RECT_MAX cells a side).
	Dictionary can_mark_clearing(const Vector2i &a, const Vector2i &b) const; // {ok, reason, count, cost, eta}
	int mark_clearing(const Vector2i &a, const Vector2i &b);
	int cancel_clearing(const Vector2i &a, const Vector2i &b);
	PackedInt32Array get_clearing() const; // marked cells in queue order: cell_index * 4 + (1 queued, 2 being felled)
	int get_clearing_version() const;
	// Trenches (rectangles a..b, max TRENCH_RECT_MAX cells a side).
	Dictionary can_mark_trench(const Vector2i &a, const Vector2i &b) const; // {ok, reason, count, cost, eta}
	int mark_trench(const Vector2i &a, const Vector2i &b);
	int cancel_trench(const Vector2i &a, const Vector2i &b); // marks cancelled (refund) + dug cells filled in
	// cell_index * 16 + code: 1 marked, 2 being dug, 3 + fill (0..TRENCH_FILL) dug.
	PackedInt32Array get_trenches() const;
	int get_trench_version() const;
	bool move_aerostat(double x, double y);
	// Air support: kind "lure_drop" / "bomb_run" (scout heli), "heavy_bomb_run" / "fuel_air_bomb" (jet), target in metres.
	bool air_support(const String &kind, double x, double y);
	Dictionary can_air_support(const String &kind, double x, double y) const; // {ok, reason, cost, eta}
	// Artillery: kind "mortar" / "howitzer" / "mlrs" / "mlrs_guided"; {ok, reason, guns, rounds, ammo, eta, danger,
	// min_m, max_m[, requires][, launcher]} (danger: rockets that may hit our own people or buildings).
	Dictionary fire_mission(const String &kind, double x, double y, int rounds);
	Dictionary can_fire_mission(const String &kind, double x, double y, int rounds) const;
	int cease_fire(const String &kind);
	// Air wing: helipads and attack helicopters (`cell` = any cell of the pad).
	Dictionary can_request_heli(const Vector2i &cell) const;
	Dictionary request_heli(const Vector2i &cell);
	Dictionary can_heli_order(const Vector2i &cell, const String &order, double x, double y) const;
	Dictionary heli_order(const Vector2i &cell, const String &order, double x, double y);
	Dictionary heli_dict(const dp::Structure &s) const;
	// Air wing: airstrip and Spectre gunship (`cell` = any cell of the strip).
	Dictionary can_request_gunship(const Vector2i &cell) const;
	Dictionary request_gunship(const Vector2i &cell);
	Dictionary can_gunship_order(const Vector2i &cell, const String &order, double x, double y) const;
	Dictionary gunship_order(const Vector2i &cell, const String &order, double x, double y);
	Dictionary gunship_dict(const dp::Structure &s) const;
	// Gunner seat (part 2): take / leave the seat, manned fire, the gunner camera, thermal view.
	bool gunship_gunner(const Vector2i &cell, bool on);
	Dictionary gunship_fire(const Vector2i &cell, const String &weapon, double x, double y);
	Dictionary gunship_view() const; // {pos, look} or {} when no gunship is in the air
	void set_thermal(bool on);
	PackedByteArray get_visibility() const; // vis_w x vis_h bytes, 1 = lit (4 m cells)
	Vector2i get_visibility_size() const;
	// Step 3f vehicles and roads
	Dictionary can_place_road(const Vector2i &from, const Vector2i &to, const String &kind) const;
	int place_road(const Vector2i &from, const Vector2i &to, const String &kind);
	Dictionary can_remove_road(const Vector2i &from, const Vector2i &to) const;
	int remove_road(const Vector2i &from, const Vector2i &to);
	PackedByteArray get_roads() const; // player-laid road kind per cell (0 none, 1 path, 2 road), row-major
	int get_roads_version() const;
	Array get_vehicles() const;
	bool order_vehicle(int id, const String &order, const Vector2 &a, const Vector2 &b);
	Dictionary check_vehicle_order(int id, const String &order, const Vector2 &a, const Vector2 &b) const;
	bool set_vehicle_lights(int id, bool on);
	// Dev helper (debug builds): a delivered vehicle of `kind` at a world point now; returns its id (0 on failure).
	int debug_spawn_vehicle(const String &kind, const Vector3 &pos);
	// Dev helpers (debug builds): a roaming horde of `count` now; an aerostat at a world point now.
	int debug_spawn_roaming(int count);
	void debug_spawn_aerostat(const Vector3 &pos);
	// Dev helper (debug builds): add command points.
	void debug_add_cp(double amount);
	// Dev helper (debug builds): a supply delivery now (goods at once, plus a flight for show).
	void debug_supply_now();
	// Dev helper (debug builds): completes a research node and its prerequisites now, free.
	void debug_complete_research(const String &id);
	// Dev helpers (debug builds, visual testing): add materials past the cap; damage a structure
	// by a fraction of its max HP.
	void debug_add_materials(int amount);
	void debug_damage(const Vector2i &cell, double hp_fraction_lost);

	// Dev helper (smoke test): run the simulation for `seconds` game seconds right now.
	void debug_advance(double seconds);
	void debug_set_supply_line(bool on); // tests: stop the steady materials/ammo/fuel income
	// Dev helpers (game/dev/render_bench.gd): spawn `count` zombies on a ring around the command post,
	// and render counters {sync_usec, wall_rebuilds, wall_color_updates, pole_lamps_lit}.
	int debug_spawn_zombies(int count, double min_radius, double max_radius);
	Dictionary debug_render_stats() const;
	// Dev helper (game/dev/dump_walker_mesh.gd): the walker base mesh, lod 0 (near) or 1 (far).
	Ref<ArrayMesh> debug_walker_mesh(int lod) const;
	// Dev helper (game/dev/walker_showcase.gd): a walker material, clip texture or procedural motion.
	Ref<ShaderMaterial> debug_walker_material(bool clips, bool far) const;
	// game/dev/survivor_showcase.gd: the survivor / body material (clip texture or procedural) and
	// the clip table {name: {row, frames, loop, seconds, stride}} (empty without the texture).
	Ref<ShaderMaterial> debug_human_material(bool body, bool clips) const;
	Dictionary debug_human_clips(bool body) const;
	// game/dev/dump_soldier_mesh.gd, soldier_showcase.gd: the soldier mesh, a soldier material (clip
	// texture or procedural) and one soldier's instance data + drawn muzzle for a given clip state.
	Ref<ArrayMesh> debug_soldier_mesh(bool sniper) const;
	Ref<ShaderMaterial> debug_soldier_material(bool clips) const;
	Dictionary debug_soldier_pose(bool sniper, const Dictionary &state) const;
	// FX (dp_fx.cpp): camera shake 0..1 for the camera rig, effect quality 0 Low .. 3 Ultra,
	// an explosion anywhere (e.g. a tank shell), counters, and dev triggers for the effects
	// (kind: explosion, explosion_small, explosion_big, fire, fire_big, impact_dirt / _concrete /
	// _metal / _flesh / _wood, barrage, casing, scorch; pos: world point, y snapped to the ground).
	double get_camera_shake() const;
	void set_fx_quality(int q);
	int get_fx_quality() const;
	Dictionary get_fx_stats() const;
	void fx_explosion(const Vector3 &pos, double size);
	bool debug_fx(const String &kind, const Vector3 &pos);
	// Graphics preset 0 Low, 1 Medium, 2 High (default), 3 Ultra (dp_look.cpp; docs/ARCHITECTURE.md).
	void set_graphics_quality(int quality);
	int get_graphics_quality() const;

protected:
	static void _bind_methods();

private:
	struct StructVisual {
		dp::Kind kind = dp::Kind::None;
		int x = -1, y = -1;
		bool on_wall = false;
		int rot = 0;
		int tier = 0; // wall-mounted MG: tier of its wall (deck height)
		Node3D *root = nullptr;
		Node3D *turret = nullptr; // mg
		OmniLight3D *flash_light = nullptr; // mg
		MeshInstance3D *flash_mesh = nullptr; // mg
		SpotLight3D *searchlight = nullptr; // mg
		MeshInstance3D *beam = nullptr; // mg: additive searchlight cone
		float last_flash = 0.0f; // mg: to spot a new shot (re-roll the flash shape)
		Node3D *gate_hinge = nullptr; // gate
		CPUParticles3D *smoke = nullptr; // generator
		OmniLight3D *lamp = nullptr; // command post / generator lamp / pole lamp / barracks window spill
		float flicker_seed = 0.0f; // pole: phase of its brown-out flicker
		float smoke_dir = 1e9f; // generator: wind direction the smoke drift was last set for
		// Step 3a
		Node3D *crops = nullptr; // field: crop rows, scaled by growth / trampling
		Ref<StandardMaterial3D> crop_mat; // field (own material: colour follows growth)
		int crop_state = -1; // field: quantised growth/trample last written
		Node3D *head = nullptr; // windmill: nacelle, faces the wind
		Node3D *rotor = nullptr; // windmill: blades, spin with the wind
		float spin = 0.0f; // windmill: rotor angle
		float head_yaw = 1e9f; // windmill: nacelle yaw last written
		OmniLight3D *beacon = nullptr; // windmill: aviation light (night)
		MeshInstance3D *beacon_mesh = nullptr;
		Ref<StandardMaterial3D> led_mat; // battery status LED
		int led_state = -1;
		Node3D *glow = nullptr; // research tent: lit doorway/windows and lantern (night)
		// Step 3c
		int stage = 0; // command post: 0 post, 1 building the bunker, 2 bunker (rebuilt on change)
		int level = 0; // building level (windmill size; rebuilt on change)
		Node3D *site_forms = nullptr; // command post stage 1: rising walls, scaled with progress
		float site_progress = -1.0f;
		Node3D *site_band = nullptr; // stage 1: formwork + rebar riding on top of the walls
		Node3D *site_lifts[3] = { nullptr, nullptr, nullptr }; // stage 1: scaffold lifts, shown as the walls rise
		Node3D *site_deck = nullptr; // stage 1: roof formwork, near the end
		Node3D *site_post = nullptr; // stage 1: the old post inside the plot (hidden under the roof formwork)
		// Damage overlays (bunker, barracks): cumulative at < 75 / 50 / 25 % HP. Crane slew uses
		// head (slewing unit) and spin (phase); bunker mast light uses beacon_mesh.
		Node3D *damage[3] = { nullptr, nullptr, nullptr };
		int damage_state = -1;
		// Step 3d: automatic MG marker (sensor box + amber alert light), CIWS barrel cluster.
		Node3D *auto_marker = nullptr;
		OmniLight3D *alert_light = nullptr;
		MeshInstance3D *alert_lamp = nullptr;
		Node3D *ciws_barrels = nullptr;
		Node3D *ciws_elev = nullptr; // CIWS: elevation (pitch) node carrying cluster + dome
		Ref<StandardMaterial3D> heat_mat;
		float barrel_spin = 0.0f;
		float ciws_pitch = 0.0f;
		// Artillery: barrel node (recoil slides it back), rounds fired last seen, recoil 0..1.
		Node3D *arty_barrel = nullptr;
		int arty_fired = -1;
		float arty_recoil = 0.0f;
		int heat_state = -1;
		// Step 3e: radar ground sweep wedge (turns with the dish, hidden when unpowered).
		Node3D *sweep = nullptr;
		// Step 3f: garage / heavy hangar roller doors (one per bay), 0 shut .. 1 open.
		Node3D *bay_door[2] = { nullptr, nullptr };
		float bay_door_t[2] = { 0.0f, 0.0f };
		SpotLight3D *flood = nullptr; // apron floodlight: on at night while a bay's vehicle moves
		MeshInstance3D *flood_lamp = nullptr;
		// Step 3f vehicle gate: two sliding leaves (local +/-X along the wall), amber motor lamp,
		// tier of the walls it was built between (posts follow it), last open fraction written.
		Node3D *vg_leaf[2] = { nullptr, nullptr };
		MeshInstance3D *vg_lamp = nullptr;
		int vg_tier = -1;
		float vg_open = -1.0f;
		float vg_in = 1.0f; // +1: the command post is on local +Z (leaves swing to -Z)
		int char_level = 0; // graphics phase 6: soot overlay on a burning structure (0 none .. 3)
	};

	struct Tracer {
		Vector3 origin;
		Vector3 dir;
		float length = 0.0f;
		float travelled = 0.0f;
		float streak = 7.0f; // step 3d: rifle tracers are shorter
		// Step 3d (update_tracers): origin moved onto the rifle muzzle / CIWS barrel tip once;
		// kind 0 MG, 1 CIWS, 2 rifle (thickness).
		bool snapped = false;
		uint8_t kind = 0;
		int veh = 0; // step 3f: vehicle id (snapped onto its drawn muzzle), 0 none
		bool coax = false; // step 3f: fired by the tank's coax MG
		// Rifle shots: firing squad, the core's aim yaw and hit flag (matched to the soldier who fired).
		int squad = -1;
		float shot_yaw = 0.0f;
		bool hit = false;
	};

	// Simulation
	dp::Game game_;
	bool started_ = false;
	bool thermal_ = false; // gunner thermal view (global shader parameter THERMAL_PARAM)
	double time_scale_ = 1.0;
	float anim_time_ = 0.0f;

	// Rendering
	Node3D *content_ = nullptr; // everything per-game lives under here
	DirectionalLight3D *sun_ = nullptr;
	WorldEnvironment *world_env_ = nullptr;
	Ref<Environment> env_;
	MMBatch zombies_;
	MMBatch zombies_far_; // same instance data, cheap mesh (people::make_walker_mesh lod 1) beyond WALKER_LOD_DIST
	DPLook look_; // ground, grass, trees, water, night fog, graphics presets (dp_look.cpp)
	// Walls: per tier (index 1..7) one batch for orthogonal half-links, one for diagonal half-links
	// and one for the post/column at each cell centre; plus the upgrade scaffolds (by height).
	static constexpr int WALL_TIER_COUNT = 7;
	static constexpr int SCAFFOLD_SIZES = 3;
	MMBatch wall_seg_[WALL_TIER_COUNT + 1][2], wall_node_[WALL_TIER_COUNT + 1];
	// Shadow-only proxies with the same instance data (the batches above cast no shadow); an
	// invalid mm means that piece casts none (tier 3 links).
	MMBatch wall_seg_sh_[WALL_TIER_COUNT + 1][2], wall_node_sh_[WALL_TIER_COUNT + 1];
	MMBatch wall_cap_[WALL_TIER_COUNT + 1][walls::CAP_VARIANTS][2]; // walkway end caps (invalid mm: none)
	MMBatch scaffold_[SCAFFOLD_SIZES], scaffold_sh_[SCAFFOLD_SIZES]; // visible / shadow-only proxy
	walls::TierMeshes wall_meshes_[WALL_TIER_COUNT + 1];
	Ref<ArrayMesh> scaffold_meshes_[SCAFFOLD_SIZES], scaffold_shadow_meshes_[SCAFFOLD_SIZES];
	MMBatch rubble_;
	MMBatch lines_;
	MMBatch tracers_mm_;
	MMBatch survivors_mm_; // humanoid mesh with the upright survivor material (procedural: MG gunners, fallback)
	// Survivors from the clip texture (people::survivor_anim, docs/ARCHITECTURE.md "Survivor and body
	// animation (VAT)"): everyone but the gunners at their guns. Per survivor (by id) the clip playing,
	// the one fading out and the fade; the gait comes from the core's walk phase.
	MMBatch survivors_vat_mm_;
	Ref<ShaderMaterial> m_survivor_vat_;
	Ref<ImageTexture> survivor_anim_tex_, body_anim_tex_;
	bool survivor_vat_ = false, body_vat_ = false;
	struct SurvivorClipState {
		int cur = -1, prev = -1;
		float cur_row = 0.0f, prev_row = 0.0f;
		float fade = 1.0f, fade_len = 0.3f;
		float last_anim = 0.0f, still = 1.0f; // core walk phase last frame, game seconds without a step
		uint32_t seen = 0;
	};
	std::unordered_map<int, SurvivorClipState> survivor_clip_;
	uint32_t survivor_frame_ = 0;
	float survivor_clock_ = 0.0f; // game seconds (frozen while paused): time-driven clips
	// Step 3c: bodies (walker mesh lying down, same look data) and blood decals (flat quads).
	MMBatch bodies_mm_, decals_mm_;
	Ref<ShaderMaterial> m_body_, m_blood_;
	// Per ring-buffer slot: the key (position, yaw, look / size) and the transform built for it, so a
	// frame only re-writes cached floats (plus sink / fade) instead of re-sampling the terrain.
	std::vector<float> body_cache_, decal_cache_;
	// Step 3c models: vertex-coloured, sRGB vertex colours (same palette as the flat materials).
	Ref<StandardMaterial3D> m_model_;
	// Window panes of the merged houses (dark, glossy; phase 3).
	Ref<StandardMaterial3D> m_glass_;
	// Helicopters (step 3c supply, 3d troop; phase 4 look): one node tree each, shown while a flight
	// is under way. Body tilts with acceleration; main / tail rotors spin as blades at low rotor speed
	// and as a soft blur disc at flight speed (never strobing); rotor wash goes to the pooled fx dust
	// and the grass shader; cabin glow, nav / beacon lights and a pooled landing light at night;
	// fast-rope ropes and sliding figures for a hover drop (troop helicopter).
	struct HeliVis {
		Node3D *root = nullptr;
		Node3D *rotor = nullptr, *tail_rotor = nullptr;
		MeshInstance3D *blades = nullptr, *tail_blades = nullptr, *disc = nullptr, *tail_disc = nullptr;
		MeshInstance3D *beacon = nullptr, *cabin = nullptr;
		Ref<ShaderMaterial> disc_mat, tail_disc_mat;
		SpotLight3D *landing = nullptr;
		MeshInstance3D *rope[2] = {}, *slider[2] = {};
		float spin = 0.0f, tail_spin = 0.0f, ghost = 0.0f, rpm = 1.0f;
		float pitch = 0.0f, roll = 0.0f;
		Vector3 prev, vel;
		bool has_prev = false, blades_shown = true, disc_shown = true, cabin_shown = false;
		float sent_strength = -1.0f;
	};
	HeliVis supply_vis_, troop_vis_, scout_vis_; // scout: air support flight (no rotor wash: it stays at cruise height)
	// Air wing: one attack helicopter visual per slot, bound to a helipad structure index (-1 free).
	HeliVis attack_vis_[dp::HELIPAD_MAX];
	int attack_vis_pad_[dp::HELIPAD_MAX] = { -1, -1, -1, -1 };
	void build_attack_helis();
	void update_attack_helis(float real_dt);
	void make_helipad_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	// Air wing: the airstrip and the gunship (one at most; built once, posed per frame from the core).
	struct GunshipVis {
		Node3D *root = nullptr;
		Node3D *prop[4] = {}; // blades, spun about Z
		MeshInstance3D *disc[4] = {};
		Ref<ShaderMaterial> disc_mat;
		MeshInstance3D *streak[12] = {}; // shells in the air
		float spin = 0.0f, ghost = 0.0f, rpm = 0.0f, sent_strength = -1.0f;
		bool blades_shown = true;
	};
	GunshipVis gunship_vis_;
	Ref<StandardMaterial3D> m_strip_light_, m_shell_streak_;
	void build_gunship();
	void update_gunship_visual(float real_dt);
	void make_airstrip_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	MeshInstance3D *heli_crate_ = nullptr;
	Ref<ArrayMesh> heli_body_mesh_, heli_lights_mesh_, heli_blades_mesh_, heli_tail_mesh_, heli_cabin_mesh_, heli_slider_mesh_;
	Ref<Shader> rotor_shader_;
	StringName sn_spin_, sn_strength_; // rotor disc uniforms, set every frame
	Ref<StandardMaterial3D> m_heli_lights_, m_heli_cabin_, m_rope_;
	void make_heli(HeliVis &h, const char *name);
	// Shared per-frame pose, rotors, lights and rotor wash; returns false while hidden.
	bool update_heli(HeliVis &h, const dp::SupplyFlight &f, int wash_slot, float real_dt, float beacon_phase, bool shut_down = false);
	std::vector<StructVisual> visuals_;
	std::vector<Tracer> tracers_;
	std::vector<float> walk_prev_, walk_rate_; // per horde slot: last phase, smoothed phase rate
	// Per horde slot, for the walker clip texture (people::walker_anim): gait phase in cycles (wraps
	// at 4), attack blend 0..1, idle blend 0..1.
	std::vector<float> walk_gait_, walk_attack_, walk_idle_;
	Ref<ImageTexture> walker_anim_tex_; // the clip texture (people::walker_anim)
	uint32_t seen_structures_ = 0xFFFFFFFFu, seen_walls_hp_ = 0xFFFFFFFFu, seen_trees_ = 0xFFFFFFFFu, seen_power_ = 0xFFFFFFFFu,
			 seen_wall_tiers_ = 0xFFFFFFFFu;
	// Wall instances per wall structure (built by rebuild_walls), so damage only rewrites their
	// custom data (damage level for the wall shader).
	struct WallPanels {
		int structure = -1;
		int first[2] = { 0, 0 }; // first half-link instance in wall_seg_[tier][orthogonal/diagonal]
		int count[2] = { 0, 0 };
		int node = 0; // instance in wall_node_[tier]
		int shade = -1; // quantised damage level last written
		int tier = 1; // wall tier (1..7) the instances were built for
		float seed = 0.0f;
	};
	std::vector<WallPanels> wall_panel_ranges_;
	// Upgrade scaffolds: rebuilt when the queue (or a queued cell's target) changes.
	uint64_t seen_upgrades_ = ~0ull;
	void rebuild_scaffolds();
	// Dev counters (debug_render_stats).
	uint64_t stat_sync_usec_ = 0;
	uint64_t stat_gunship_usec_ = 0; // last frame: update_gunship_visual (airstrip gunship + shell streaks)
	uint64_t stat_fx_usec_ = 0, stat_drain_usec_ = 0; // last frame: update_fx, drain_events (sim events -> FX, tracers)
	uint64_t stat_worn_usec_ = 0, stat_worn_updates_ = 0; // last / count of worn-ground refreshes
	uint32_t stat_wall_rebuilds_ = 0, stat_wall_color_updates_ = 0, stat_pole_lamps_ = 0;
	uint32_t stat_shadow_lights_ = 0, stat_light_cands_ = 0; // light budget: shadowed / candidate local lights
	int64_t stat_wall_tris_ = 0, stat_wall_shadow_tris_ = 0; // per drawn copy, after the last rebuild

	// Shared materials
	float smoke_gain_ = -1.0f; // diesel smoke albedo gain last sent (update_lighting)
	float sun_size_ = -1.0f; // sun / moon angular size last sent (update_lighting)
	float sky_sent_day_ = -1.0f; // daylight the sky uniforms were last set for
	Ref<ShaderMaterial> m_sky_;
	Ref<StandardMaterial3D> m_vcol_, m_olive_, m_dark_metal_, m_sandbag_, m_concrete_, m_smoke_, m_wire_, m_cable_, m_wood_, m_steel_;
	Ref<ShaderMaterial> m_zombie_, m_zombie_far_, m_flash_, m_tracer_, m_beam_, m_survivor_;
	Ref<StandardMaterial3D> m_canvas_, m_soil_, m_tin_, m_white_, m_red_light_, m_lamp_glow_;
	Ref<ArrayMesh> flash_mesh_, walker_mesh_, walker_far_mesh_;
	Ref<CylinderMesh> beam_mesh_;

	void drain_events();
	void sync_visuals(float real_dt);
	// FX (dp_fx.cpp): pooled explosions, impacts, fires, casings; fed from events and shots.
	DPFx fx_;
	static void bind_fx_methods();
	void init_fx();
	void update_fx(float real_dt);
	// Structures that can burn when damaged (not walls/gates/poles), rebuilt on structures_version.
	std::vector<int> fx_burn_candidates_;
	uint32_t fx_burn_version_ = 0xFFFFFFFFu;
	size_t fx_burn_count_ = 0;
	void fx_shot(const dp::ShotEvent &s);
	void fx_event(const dp::GameEvent &e);
	// Graphics phase 6 (dp_world_fx2.cpp): burning buildings grow fires and char, destroyed ones come
	// down (sink, tilt, dust) and leave a ruin; artillery shells streak in; trees fall near blasts.
	// Render side only: no core state.
	struct Collapse {
		Node3D *root = nullptr;
		Transform3D xf0; // the visual's transform when it started to fall
		Vector3 axis = Vector3(1, 0, 0);
		float t = 0.0f, dur = 2.4f, height = 3.0f, hx = 1.0f, hz = 1.0f, tilt = 0.2f;
		bool timber = false, second = false;
		int x = 0, y = 0, w = 1, h = 1;
	};
	struct Ruin {
		Node3D *node = nullptr;
		int x = 0, y = 0, w = 1, h = 1;
	};
	std::vector<Collapse> collapses_;
	std::vector<Ruin> ruins_;
	std::vector<dp::CellPos> pending_collapse_; // destroyed this frame: their visuals fall instead of vanishing
	static constexpr int ARTY_STREAKS = 16;
	MeshInstance3D *arty_streak_[ARTY_STREAKS] = {};
	Ref<StandardMaterial3D> m_incoming_;
	Ref<ShaderMaterial> m_char_[3];
	uint32_t ruins_version_ = 0xFFFFFFFFu;
	void build_fx2();
	void update_fx2(float real_dt);
	void update_burning(); // damaged structures: fires that grow, smoke columns, soot overlay
	bool start_collapse(StructVisual &v); // rebuild_structure_visuals: true = the root is taken over
	void finish_collapse(const Collapse &c);
	void set_char(StructVisual &v, int level);
	void update_arty_streaks(float sim);
	void knock_trees(float x, float z, float r_full, float r_part); // dp_look lean + splinters
	float ground(float x, float y) const;
	Vector3 world_pos(float x, float y, float lift = 0.0f) const;
	Vector3 attach_point(int structure_index) const;
	Dictionary arc_dict(int cx, int cy, int rotation) const;
	Dictionary wall_preview_dict(const dp::WallPreview &p) const;
	// Research node strings, built once (get_research_tree / get_state run every frame with the panel
	// open). The packed arrays are copy-on-write, so handing them to script is safe.
	struct ResearchStrings {
		String id, branch;
		PackedStringArray prereq, unlocks;
	};
	mutable std::vector<ResearchStrings> research_strings_;
	const ResearchStrings &research_strings(int node) const;

	// Render builders (dp_world_render.cpp)
	void setup_environment();
	void build_materials();
	void build_static_world();
	void build_terrain_mesh();
	void build_water_mesh();
	void build_houses();
	void build_stations();
	void update_stations();
	void build_plant(); // coal plant and the old high-voltage line
	void update_plant_visuals(float dt);
	Node3D *plant_root_ = nullptr, *plant_flag_ = nullptr, *plant_lamps_ = nullptr;
	float plant_puff_t_ = 0.0f;
	struct PylonVisual {
		Node3D *standing = nullptr, *fallen = nullptr;
	};
	std::vector<PylonVisual> pylon_vis_; // in the core's order
	const dp::Structure *carrier_structure(int node_struct) const; // null: the coal plant or an old pylon
	std::vector<Node3D *> station_flags_; // per petrol station, shown once claimed (children of content_)
	void rebuild_trees();
	void rebuild_walls();
	void update_wall_colors();
	void rebuild_power_lines();
	float cable_max_sag(const Vector3 &a, const Vector3 &b, int sa, int sb) const;
	void rebuild_structure_visuals();
	StructVisual make_visual(int index);
	void update_structures(float real_dt);
	void update_zombies(float real_dt);
	void update_survivors(float real_dt);
	void update_tracers(float real_dt);
	void update_lighting();
	// Phase 5 light budget: real shadows only for the few local lights (searchlights, flares, lamps)
	// nearest the camera focus, per quality preset (re-ranked 4x a second).
	struct LightCand {
		Light3D *light;
		float score;
	};
	std::vector<LightCand> light_cands_;
	float light_budget_t_ = 0.0f;
	void update_light_budget(float real_dt);
	Vector3 camera_focus() const;
	// Step 3c models (dp_world_render.cpp, end of file).
	void make_command_post_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void make_barracks_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void build_supply_heli();
	void update_supply_heli(float real_dt);
	void build_bodies();
	void update_bodies();
	void update_hq_visual(StructVisual &v, const dp::Structure &s, float real_dt, bool night);
	void add_damage_overlays(StructVisual &v, Node3D *root, float hx, float hz, float h, uint32_t seed, const Color &debris);
	void update_damage(StructVisual &v, const dp::Structure &s);
	// Step 3d models (dp_world_render.cpp, section "step 3d models" at the end).
	MMBatch soldiers_mm_, snipers_mm_, soldier_flash_mm_;
	Ref<ShaderMaterial> m_soldier_;
	// Rifle muzzles drawn this frame (core position -> world muzzle), so rifle tracers start there.
	struct SoldierMuzzle {
		int squad = -1;
		float cx = 0.0f, cy = 0.0f, yaw = 0.0f; // core position and aim yaw (to match its shots)
		Vector3 p; // drawn muzzle
		Vector3 dir; // drawn barrel direction
	};
	std::vector<SoldierMuzzle> soldier_muzzles_;
	// Aim held from the frame a soldier fires until its muzzle flash ends (key: squad id * 64 +
	// soldier index): a killing shot clears the core target at once, and the rifle must not snap
	// level while its flash and tracer still leave the muzzle along the shot line.
	struct AimHold {
		Vector3 target; // where the shot went
		float t = 0.0f; // anim_time_ when it was fired
	};
	std::unordered_map<uint32_t, AimHold> soldier_aim_;
	// Clip soldiers (people::soldier_anim, docs/ARCHITECTURE.md "Soldier animation (VAT)"): per
	// soldier (same key) the clip playing (row in the clip texture), the one fading out, the fade and
	// the last aim pitch / lean (held while the rifle comes down).
	struct SoldierClipState {
		int cur = -1, prev = -1;
		float cur_row = 0.0f, prev_row = 0.0f;
		float fade = 1.0f, fade_len = 0.25f;
		float last_anim = 0.0f, still = 1.0f; // core walk phase last frame, seconds without a step
		float pitch = 0.0f, lean = 0.0f;
	};
	std::unordered_map<uint32_t, SoldierClipState> soldier_clip_;
	// Who holds a squad slot key (name hash): when a soldier dies the ones after him shift up a slot,
	// so per-slot aim / clip state is dropped when the holder changes; stale slots are pruned.
	struct SoldierWho {
		uint32_t who = 0, seen = 0;
		// Drawn offset from the sim's position on a walkway (metres, world x / z): eases towards
		// the firing spot in a crenel while aiming (dp::crenel_spot), back to zero after.
		float off_x = 0.0f, off_z = 0.0f;
		int arm = 0; // corner cell: the arm it fires from (1 = along x, 2 = along y), 0 = none yet
	};
	std::unordered_map<uint32_t, SoldierWho> soldier_who_;
	uint32_t soldier_frame_ = 0;
	Ref<ImageTexture> soldier_anim_tex_; // the clip texture (people::soldier_anim)
	bool soldier_vat_ = false; // soldiers drawn from the clip texture
	void build_soldiers();
	void update_soldiers(float real_dt);
	float soldier_muzzle_height(int tier, bool on_mg) const; // above the cell's ground
	void make_ciws_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void update_ciws_visual(StructVisual &v, const dp::Structure &s, float real_dt);
	void make_artillery_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void update_artillery_visual(StructVisual &v, const dp::Structure &s, float real_dt);
	void update_auto_marker(StructVisual &v, const dp::Structure &s);
	void build_troop_heli();
	void update_troop_heli(float real_dt);
	// Air support (end of dp_world_render.cpp): the scout helicopter and the decoy beacons (mast + siren
	// with a flashing orange lamp; batched, one draw each).
	MMBatch decoy_mast_mm_, decoy_lamp_mm_;
	void build_air_support();
	void update_air_support(float real_dt);
	// Jet strikes: one jet (swept wings, twin tail, grey; afterburner glow on the way out, contrails at
	// altitude) and its falling bombs (batched).
	struct JetVis {
		Node3D *root = nullptr;
		MeshInstance3D *burner = nullptr;
		MeshInstance3D *trail[2] = {};
	};
	JetVis jet_vis_;
	MMBatch jet_bomb_mm_;
	void build_jet();
	void update_jet(float real_dt);
	// Forest clearing (dp_world_render.cpp, end of file).
	void build_clearing();
	void update_clearing_visuals();
	void sync_trees();
	MMBatch clear_marks_mm_, stumps_mm_;
	uint32_t seen_clearing_ver_ = 0xFFFFFFFFu, seen_clear_flushes_ = 0;
	uint64_t seen_stumps_ = ~0ull;
	size_t seen_cleared_ = 0;
	bool seen_trees_valid_ = false;
	uint64_t stat_forest_usec_ = 0, stat_forest_updates_ = 0; // last / count of per-chunk forest rebuilds
	// Trenches (dp_world_render.cpp, end of file): string outline per marked cell, a dark pit (instance
	// colour = fill) plus a spoil rim per dug cell; rebuilt when the trench layout changes, pit colours
	// recoloured in place when only the fill changes.
	void build_trenches();
	void update_trench_visuals();
	MMBatch trench_marks_mm_, trench_pit_mm_, trench_rim_mm_;
	uint32_t seen_trench_ver_ = 0xFFFFFFFFu, seen_trench_fill_ver_ = 0xFFFFFFFFu, seen_trench_dug_ver_ = 0xFFFFFFFFu;
	int64_t stat_forest_cells_ = 0; // cells in the last one
	uint64_t stat_trees_usec_ = 0; // last full tree rebuild (every chunk), for comparison
	void snap_new_tracers();
	// Step 3e models (dp_world_render.cpp, section "step 3e models" at the end). Sensors, drone
	// stations and radar towers are structure visuals; drones, mines, contacts, blasts and the
	// aerostat are batched (MultiMesh) or single nodes. Per-instance data is transform + colour
	// only (no custom data).
	MMBatch drone_body_mm_, drone_rotor_mm_, drone_shadow_mm_, drone_ir_mm_, drone_blur_mm_;
	Ref<ShaderMaterial> m_drone_blur_; // phase 4: prop blur discs (rotor shader)
	MMBatch mines_armed_mm_, mines_spent_mm_;
	// Contacts: solid ring + expanding ping (live), dashed ring (last seen), dark badge and one
	// glyph batch per source (radar, sensor, mine, drone).
	static constexpr int CONTACT_GLYPHS = 4;
	MMBatch contacts_mm_, contacts_dash_mm_, contact_badge_mm_, contact_glyph_mm_[CONTACT_GLYPHS];
	MMBatch blast_mm_, dust_mm_;
	OmniLight3D *blast_light_ = nullptr;
	Node3D *aerostat_ = nullptr;
	Node3D *aerostat_body_ = nullptr;
	MeshInstance3D *aerostat_shadow_ = nullptr;
	MeshInstance3D *aerostat_strobe_ = nullptr;
	MeshInstance3D *aerostat_hull_ = nullptr;
	Ref<ShaderMaterial> aerostat_mat_;
	float aerostat_tr_ = -1.0f; // last `fade` sent to the hull shader
	float aerostat_fade_ = 0.0f; // 0 solid .. 1 most see-through (over the base / camera focus / close)
	float daylight_ = 1.0f; // 0 night .. 1 day (update_lighting), for day-only visuals
	uint32_t seen_mines_ = 0xFFFFFFFFu;
	float drone_spin_ = 0.0f;
	Ref<StandardMaterial3D> m_ring_, m_blast_, m_shadow_, m_glyph_, m_dust_puff_, m_sweep_;
	void build_detect();
	void update_detect_visuals(float real_dt);
	void make_sensor_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void make_searchlight_visual(StructVisual &v, Node3D *root, const dp::Structure &s); // power-grid pass
	void update_searchlight_visual(StructVisual &v, const dp::Structure &s);
	void make_drone_station_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void make_radar_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void update_sensor_visual(StructVisual &v, const dp::Structure &s);
	void update_radar_visual(StructVisual &v, const dp::Structure &s, bool night);
	void update_drone_station_visual(StructVisual &v, const dp::Structure &s);

	// Step 3f models (end of dp_world_render.cpp): player roads, vehicle bays, vehicles.
	// Vehicles are batched per kind (hull, turret, gun) plus shared batches for wheels, tank
	// tracks, crew figures, muzzle flashes, headlight lamps / cones, dust and impact flashes.
	// VehVisual only keeps per-vehicle animation state (no nodes).
	struct VehVisual {
		int id = 0;
		float dist = 0.0f; // metres driven (wheel spin, track scroll)
		float pitch = 0.0f, roll = 0.0f; // smoothed hull tilt (ground)
		float last_flash = 0.0f, last_gun_flash = 0.0f;
		float flash_rot = 0.0f, flash_scale = 1.0f;
		Vector3 muzzle, coax; // drawn muzzle positions this frame (vehicle tracers start there)
		bool has_muzzle = false;
		bool seen = false;
		// Phase 4 motion: smoothed speed / acceleration / yaw rate, steering, body pitch and roll on
		// springs (accelerating, braking, cornering, gun recoil), per-wheel suspension, fx emitters.
		bool init = false;
		float prev_speed = 0.0f, prev_yaw = 0.0f, accel = 0.0f, yaw_rate = 0.0f, steer = 0.0f;
		float dpitch = 0.0f, dpitch_v = 0.0f, droll = 0.0f, droll_v = 0.0f;
		float recoil = 0.0f; // 0..1 gun run-back (main gun / cannon)
		float wheel_off[12] = {}; // smoothed suspension offset per wheel (2 sides x up to 6 axles)
		float exhaust_acc = 0.0f, dust_acc = 0.0f, mark_d = 0.0f;
	};
	static constexpr int VEH_KINDS = dp::VEH_KINDS;
	static constexpr int VEH_SPOTS = 6; // headlight spot lights, nearest the camera (+ 2 flash lights = 8 vehicle lights)
	std::vector<VehVisual> veh_vis_;
	MMBatch veh_body_mm_[VEH_KINDS], veh_turret_mm_[VEH_KINDS], veh_gun_mm_[VEH_KINDS];
	MMBatch veh_wheel_mm_, veh_track_mm_, veh_crew_mm_, veh_flash_mm_, veh_beam_mm_;
	MMBatch veh_impact_mm_;
	Ref<ShaderMaterial> m_vehicle_; // phase 4 vehicle paint (grime, wear, lamps)
	SpotLight3D *veh_spot_[VEH_SPOTS] = {};
	OmniLight3D *veh_flash_light_ = nullptr, *veh_impact_light_ = nullptr;
	Ref<ArrayMesh> veh_body_mesh_[VEH_KINDS], veh_turret_mesh_[VEH_KINDS], veh_gun_mesh_[VEH_KINDS];
	Ref<ArrayMesh> veh_wheel_mesh_, veh_track_mesh_, veh_crew_mesh_;
	Ref<CylinderMesh> veh_beam_mesh_;
	Ref<ShaderMaterial> m_track_, m_headbeam_;
	// Roads: the terrain shader paints them from DPLook's road field (set_roads) when the grid changes.
	uint32_t seen_roads_ = 0xFFFFFFFFu;
	void build_vehicles();
	void rebuild_roads();
	void update_vehicle_visuals(float real_dt);
	// Unfolded outposts (dp_world_outpost.cpp): the parts round the truck, moved by OutpostState::up.
	struct OutpostVisual {
		int id = 0;
		bool seen = false, net_on = false;
		Node3D *root = nullptr, *tent = nullptr, *battery = nullptr, *mill = nullptr, *rotor = nullptr, *antenna = nullptr, *net = nullptr;
		Node3D *mast[3] = {}, *panel[3] = {};
		std::vector<Node3D *> wire;
		float spin = 0.0f;
	};
	std::vector<OutpostVisual> outpost_vis_;
	void make_outpost_visual(OutpostVisual &o, const dp::Vehicle &v);
	void update_outpost_visuals(float real_dt);
	void make_vehicle_bay_visual(StructVisual &v, Node3D *root, const dp::Structure &s);
	void update_vehicle_bay_visual(StructVisual &v, const dp::Structure &s, int index, float real_dt);
	// Step 3f vehicle gate (kind vehicle_gate, 3 cells in a wall line; tolerant of a core without it).
	void make_vehicle_gate_visual(StructVisual &v, Node3D *root, int index);
	void update_vehicle_gate_visual(StructVisual &v, const dp::Structure &s, float real_dt);
	int vehicle_gate_wall_tier(int index) const;
};

} // namespace godot
