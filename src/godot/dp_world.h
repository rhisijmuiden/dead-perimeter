// DPWorld: the only node the UI talks to. Wraps dp::Game and renders the world.
// Contract: docs/ARCHITECTURE.md.
#pragma once

#include <godot_cpp/classes/cpu_particles3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/spot_light3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <cmath>
#include <vector>

#include "core/game.h"

namespace godot {

// MG tower geometry (shared by the renderer, tracers, arc preview and cable attach points).
// A free-standing tower puts its deck at 3.4 m; a wall-mounted MG sits on a lower 1.9 m stand that
// straddles the wall. The turret pivots 0.55 m above the deck, the barrel axis is 0.15 m above
// the pivot and the gun is pitched slightly down so it covers the ground beyond the wall.
constexpr float MG_TOWER_DECK = 3.4f;
constexpr float MG_WALL_DECK = 1.9f;
constexpr float MG_PIVOT_ABOVE_DECK = 0.55f;
constexpr float MG_BARREL_ABOVE_PIVOT = 0.15f;
inline float mg_deck_height(bool on_wall) { return on_wall ? MG_WALL_DECK : MG_TOWER_DECK; }
inline float mg_gun_pitch(bool on_wall) { return on_wall ? 0.06f : 0.12f; } // radians, nose down
// Barrel axis height at the pivot above the cell's ground.
inline float mg_barrel_height(bool on_wall) { return mg_deck_height(on_wall) + MG_PIVOT_ABOVE_DECK + MG_BARREL_ABOVE_PIVOT; }
// Height of the barrel tip (core MG_MUZZLE_OFFSET ahead of the pivot), where tracers start.
inline float mg_muzzle_height(bool on_wall) { return mg_barrel_height(on_wall) - 1.2f * std::sin(mg_gun_pitch(on_wall)); }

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
	void set_time_scale(double scale);
	void skip_to_night();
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
	// Dev helper (debug builds): completes a research node and its prerequisites now, free.
	void debug_complete_research(const String &id);

	// Dev helper (smoke test): run the simulation for `seconds` game seconds right now.
	void debug_advance(double seconds);
	// Dev helpers (game/dev/render_bench.gd): spawn `count` zombies on a ring around the command post,
	// and render counters {sync_usec, wall_rebuilds, wall_color_updates, pole_lamps_lit}.
	int debug_spawn_zombies(int count, double min_radius, double max_radius);
	Dictionary debug_render_stats() const;

protected:
	static void _bind_methods();

private:
	struct StructVisual {
		dp::Kind kind = dp::Kind::None;
		int x = -1, y = -1;
		bool on_wall = false;
		int rot = 0;
		Node3D *root = nullptr;
		Node3D *turret = nullptr; // mg
		OmniLight3D *flash_light = nullptr; // mg
		MeshInstance3D *flash_mesh = nullptr; // mg
		SpotLight3D *searchlight = nullptr; // mg
		MeshInstance3D *beam = nullptr; // mg: additive searchlight cone
		float last_flash = 0.0f; // mg: to spot a new shot (re-roll the flash shape)
		Node3D *gate_hinge = nullptr; // gate
		CPUParticles3D *smoke = nullptr; // generator
		OmniLight3D *lamp = nullptr; // command post / generator lamp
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
	};

	struct Tracer {
		Vector3 origin;
		Vector3 dir;
		float length = 0.0f;
		float travelled = 0.0f;
	};

	// Simulation
	dp::Game game_;
	bool started_ = false;
	double time_scale_ = 1.0;
	float anim_time_ = 0.0f;

	// Rendering
	Node3D *content_ = nullptr; // everything per-game lives under here
	DirectionalLight3D *sun_ = nullptr;
	WorldEnvironment *world_env_ = nullptr;
	Ref<Environment> env_;
	MMBatch zombies_;
	MMBatch tree_crowns_, tree_trunks_;
	MMBatch wall_panels_, wall_posts_, wall_wire_, rubble_;
	MMBatch lines_;
	MMBatch tracers_mm_;
	MMBatch survivors_mm_; // humanoid mesh with the upright survivor material
	std::vector<StructVisual> visuals_;
	std::vector<Tracer> tracers_;
	std::vector<float> walk_prev_, walk_rate_; // per horde slot: last phase, smoothed phase rate
	uint32_t seen_structures_ = 0xFFFFFFFFu, seen_walls_hp_ = 0xFFFFFFFFu, seen_trees_ = 0xFFFFFFFFu, seen_power_ = 0xFFFFFFFFu,
			 seen_wall_tiers_ = 0xFFFFFFFFu;
	// Wall panel instances per wall structure (built by rebuild_walls), so damage only recolours.
	struct WallPanels {
		int structure = -1;
		int first = 0; // first panel instance
		int count = 0;
		int shade = -1; // quantised damage level last written
		int tier = 1; // wall tier (1..7) the panels were built for (per-tier meshes: DesignPiet)
	};
	std::vector<WallPanels> wall_panel_ranges_;
	// Dev counters (debug_render_stats).
	uint64_t stat_sync_usec_ = 0;
	uint32_t stat_wall_rebuilds_ = 0, stat_wall_color_updates_ = 0, stat_pole_lamps_ = 0;

	// Shared materials
	Ref<StandardMaterial3D> m_vcol_, m_olive_, m_dark_metal_, m_sandbag_, m_concrete_, m_smoke_, m_wire_, m_cable_, m_wood_, m_steel_;
	Ref<ShaderMaterial> m_zombie_, m_flash_, m_tracer_, m_beam_, m_survivor_;
	Ref<StandardMaterial3D> m_canvas_, m_soil_, m_tin_, m_white_, m_red_light_;
	Ref<ArrayMesh> flash_mesh_, walker_mesh_;
	Ref<CylinderMesh> beam_mesh_;

	void drain_events();
	void sync_visuals(float real_dt);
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
	void rebuild_trees();
	void rebuild_walls();
	void update_wall_colors();
	void rebuild_power_lines();
	void rebuild_structure_visuals();
	StructVisual make_visual(int index);
	void update_structures(float real_dt);
	void update_zombies(float real_dt);
	void update_survivors(float real_dt);
	void update_tracers(float real_dt);
	void update_lighting();
};

} // namespace godot
