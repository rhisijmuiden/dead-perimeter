// DPLook: the "world look" layer of the renderer. Owns the procedural ground (terrain shader with a
// per-cell biome map), 3D grass and ground clutter, the tree models, the water shader, the night
// fog volume and the graphics quality preset. DPWorld owns one and calls into it from its render
// builders (dp_world_render.cpp); everything here is pure presentation (no gameplay state).
// Contract: docs/ARCHITECTURE.md "World look and graphics quality".
#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/fog_material.hpp>
#include <godot_cpp/classes/fog_volume.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>

#include <cstdint>
#include <vector>

#include "core/game.h"

namespace godot {

class DPLook {
public:
	// 0 Low, 1 Medium, 2 High (default; 1080p on an RTX 3060 class GPU), 3 Ultra.
	static constexpr int QUALITY_DEFAULT = 2;

	// Materials, textures and meshes that do not depend on the map (once).
	void init();
	// Per game: biome + height maps from the terrain, grass/clutter chunks and tree batches under
	// `parent` (DPWorld's content node, freed with it), the night fog volume.
	void build(Node3D *parent, const dp::Game &g);
	// Adds the shared weathering overlay (grime at the base, rain streaks, mottle) as next pass.
	void weather(const Ref<Material> &m);
	Ref<ShaderMaterial> terrain_material() const { return m_terrain_; }
	Ref<ShaderMaterial> water_material() const { return m_water_; }
	// Shared 512 px tiling noise (r/g fbm, b/a detail normal), for other procedural materials
	// (wall surfaces in dp_walls.cpp). Valid after init().
	Ref<ImageTexture> noise_texture() {
		init();
		return noise_tex_;
	}
	// Trees changed (cleared for building, later destroyed): rebuild the tree batches.
	void rebuild_trees(const dp::Game &g);
	// Forest clearing felled `cells` (now grass, trees dead): rebuilds the forest channel of the biome
	// map around them and only the chunks they lie in (grass, clutter, trees), not the whole map.
	void forest_cleared(const dp::Game &g, const int *cells, size_t n);
	// Structures added/removed (or trench cells dug / filled in): refresh the worn-ground channel (dirt
	// around buildings, walls and trenches; grass and clutter under and next to them fold away in the
	// shader, no mesh rebuild).
	void structures_changed(const dp::Game &g);
	// Per frame from update_lighting: shader uniforms (day factor, wind), night fog and grading.
	// Only writes values that changed.
	void update_lighting(const dp::Game &g, Environment *env, DirectionalLight3D *sun, float daylight, float dusk);
	// Environment/viewport/light settings for preset q; with a game built, grass is rebuilt at the
	// new density. Null env/sun/viewport are skipped.
	void set_quality(int q, const dp::Game *g, Environment *env, DirectionalLight3D *sun, Viewport *vp);
	int quality() const { return quality_; }
	// Rotor downwash on grass and bushes (phase 4): slot 0/1 (one per helicopter), ground point,
	// radius (m), strength 0..1 (0 switches it off). Sends the uniform only when it changes.
	void set_wash(int slot, const Vector3 &pos, float radius, float strength);
	// Player roads and paths changed: rebuilds the road distance field the terrain shader paints
	// asphalt / packed sand from (and grass folds away on), and the tree batches (no trees on or
	// overhanging a laid road).
	void set_roads(const dp::Game &g);
	// Grass pressed flat by a wheel or track at world (x, z), radius r (m), amount 0..1; springs
	// back over about a minute (update_trample).
	void trample(float x, float z, float r, float amount);
	// Per frame, game time: lets trampled grass recover and uploads the trample map (at most 4 Hz).
	void update_trample(float dt);
	// Phase 6: trees knocked over by a blast at world (x, z), looks only (the core's trees and forest
	// stay as they are). Trees of cells within r_full fall away from the blast (~80 deg), out to r_part
	// they lean less. Persists until the trees are felled or the game ends. Returns the cells touched.
	int knock_trees(const dp::Game &g, float x, float z, float r_full, float r_part);
	// Per frame, game time: uploads the lean map when it changed (at most 4 Hz).
	void update_lean(float dt);
	// Stats for debug_render_stats.
	int grass_instances() const { return grass_instances_; }
	int tree_instances() const { return tree_instances_; }
	int worn_rect_cells() const { return worn_rect_cells_; }
	int forest_chunks() const { return forest_chunks_; } // chunks rebuilt by the last forest_cleared

private:
	static constexpr int CHUNK = 32; // cells per chunk side (64 m)
	static constexpr int PINE_VARIANTS = 3, BROAD_VARIANTS = 3, TREE_VARIANTS = PINE_VARIANTS + BROAD_VARIANTS;
	// Grass is batched per quarter chunk (16x16 cells, 32 m): the vertex shader runs for every tuft
	// of every batch whose box touches the view, so smaller grass boxes cut the off-screen vertex work.
	static constexpr int GRASS_SUB = 2; // grass batches per chunk side
	struct Chunk {
		MultiMeshInstance3D *grass[GRASS_SUB * GRASS_SUB] = {};
		MultiMeshInstance3D *bush = nullptr, *rock = nullptr;
		MultiMeshInstance3D *tree[TREE_VARIANTS] = {};
		MultiMeshInstance3D *tree_shadow[2] = {}; // pine, broadleaf proxies (shadow only)
		MultiMeshInstance3D *tree_lod[2] = {}; // pine, broadleaf far LODs
		int grass_n = 0, tree_n = 0; // instances (stats)
	};

	void build_grass(const dp::Game &g);
	void build_grass_chunk(const dp::Game &g, int cx, int cy);
	// dirty: per chunk, 1 = rebuild; null = every chunk (and every tree).
	void rebuild_tree_chunks(const dp::Game &g, const std::vector<uint8_t> *dirty);
	void fill_splat(const dp::Game &g, bool worn_only);
	bool fill_roads(const dp::Game &g); // true if any player road is laid
	// Box: chunk (cx, cy), or with sub >= 0 its grass quarter `sub` (GRASS_SUB x GRASS_SUB grid).
	MultiMeshInstance3D *make_batch(Node3D *parent, const Ref<Mesh> &mesh, const PackedFloat32Array &buf, int count,
			bool colors, int cx, int cy, bool shadow_only, bool cast_shadow, MultiMeshInstance3D *reuse, int sub = -1);
	void apply_grass_uniforms();
	void apply_ranges();
	static Ref<ImageTexture> flat_heights();

	bool inited_ = false;
	int quality_ = QUALITY_DEFAULT;
	Node3D *parent_ = nullptr;
	int chunks_x_ = 0, chunks_y_ = 0;
	std::vector<Chunk> chunks_;
	Ref<Image> splat_img_;
	PackedByteArray splat_bytes_;
	Ref<ImageTexture> splat_tex_, height_tex_, noise_tex_, leaf_tex_;
	// Player roads (set_roads): ROAD_RES texels per cell side, texel i at world i * CELL / ROAD_RES.
	// r path / g paved: 1 - distance to the laid centre lines / ROAD_REACH (m); a: centre dash code.
	static constexpr int ROAD_RES = 4;
	Ref<Image> road_img_;
	PackedByteArray road_bytes_;
	Ref<ImageTexture> road_tex_;
	bool had_roads_ = false;
	// Trampled grass (1 texel per metre, 255 = flat), decays over ~a minute.
	std::vector<uint8_t> trample_;
	int trample_w_ = 0, trample_live_ = 0;
	float trample_acc_ = 0.0f, trample_up_ = 0.0f;
	bool trample_dirty_ = false;
	// Bounding boxes (phase 5 optimisation): the shaders skip the road / trample texture reads
	// outside them. Trample box in texels (empty while x0 > x1); road box sent in metres.
	int tb_x0_ = 1, tb_z0_ = 1, tb_x1_ = 0, tb_z1_ = 0;
	Vector4 sent_trample_box_ = Vector4(0, 0, 0, 0);
	Ref<Image> trample_img_;
	Ref<ImageTexture> trample_tex_;
	// Phase 6 tree lean map: one RG8 texel per cell (lean x / z, 128 = upright) and its box in cells.
	std::vector<uint8_t> lean_;
	int lean_w_ = 0, lb_x0_ = 1, lb_z0_ = 1, lb_x1_ = 0, lb_z1_ = 0;
	float lean_up_ = 0.0f;
	bool lean_dirty_ = false;
	Ref<Image> lean_img_;
	Ref<ImageTexture> lean_tex_;
	Ref<ShaderMaterial> m_tree_proxy_; // shadow proxies lean with their trees
	Ref<ShaderMaterial> m_terrain_, m_water_, m_grass_, m_bush_, m_rock_, m_tree_, m_tree_lod_mat_, m_grime_;
	Ref<ArrayMesh> grass_mesh_, bush_mesh_, rock_mesh_, tree_mesh_[TREE_VARIANTS], tree_proxy_[2], tree_lod_[2];
	FogVolume *fog_ = nullptr;
	Ref<FogMaterial> fog_mat_;
	// Last values sent (update_lighting writes only changes).
	float sent_day_ = -1.0f, sent_wind_ = -1.0f, sent_wind_dir_ = 1e9f, sent_fog_ = -1.0f;
	float sent_contrast_ = -1.0f, sent_saturation_ = -1.0f;
	float sent_shadow_ = -1.0f; // sun shadow max distance last set (follows the zoom)
	Color sent_wash_[2]; // rotor downwash last sent per slot
	StringName sn_wash_[2]; // "wash0" / "wash1" (set_wash runs every frame while a helicopter is up)
	std::vector<uint8_t> worn_src_; // worn-ground source per cell at the last refresh (0 / 230 house / 255 structure)
	int worn_rect_cells_ = 0; // cells rewritten by the last refresh (stats)
	int forest_chunks_ = 0;
	int vol_fog_on_ = -1;
	int grass_instances_ = 0, tree_instances_ = 0;
	uint64_t seed_ = 0;
};

} // namespace godot
