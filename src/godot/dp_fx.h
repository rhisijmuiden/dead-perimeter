// DPFx: pooled "hot" effects (explosions, bullet impacts, fires, shell casings, light pops).
//
// Design: stateless shader particles. Every particle is one MultiMesh instance written ONCE when it
// is spawned (start time, life, velocity, size, type, seed packed into its transform); the vertex
// shader computes where it is and how it looks from `fx_time`. So the CPU does no per-frame work
// per particle, nothing is allocated per event (fixed ring buffers, oldest overwritten), and it
// runs the same in Forward+ and Compatibility (no GPUParticles3D process shaders, which differ
// between the renderers and need a node per emitter).
// Fires are looping instances in fixed slots (no CPU work while they burn); explosion and fire
// lights come from a small pooled set of OmniLight3D, newest/biggest first.
#pragma once

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <cstdint>
#include <vector>

namespace dp {
struct TerrainMap;
}

namespace godot {

class DPFx {
public:
	enum Surface { SURF_DIRT = 0, SURF_CONCRETE = 1, SURF_METAL = 2, SURF_FLESH = 3, SURF_WOOD = 4 };
	enum CasingKind { CASING_MG = 0, CASING_CIWS = 1, CASING_RIFLE = 2 };

	// (Re)creates the effect nodes under `parent` (DPWorld rebuilds its content per game).
	void init(Node3D *parent, const dp::TerrainMap *terrain);
	bool ready() const { return parent_ != nullptr; }

	// 0 Low .. 3 Ultra (default 2 High): particle counts, active fires, light cap, soft particles.
	void set_quality(int q);
	int quality() const { return quality_; }

	// Fireball, rising black smoke, ground shockwave + dust, debris and clods, sparks and embers,
	// pooled flash light, scorch decal, camera shake. size 1 = a mine; 0.4 a wall section; 2-3 a
	// fuel/generator blast or a tank shell.
	void explosion(const Vector3 &pos, float size);
	// Bullet hit (cheap, many per second). `delay` (s) lets the puff appear when the tracer arrives.
	void impact(const Vector3 &pos, const Vector3 &normal, int surface, float delay = 0.0f);
	// Flames, embers, a thick black smoke column drifting with the wind, a flickering warm light;
	// burns down and out over `duration` seconds and leaves charred ground. Returns a handle (or -1).
	int fire(const Vector3 &pos, float size, float duration);
	// Lets a fire die down over `fade` seconds.
	void extinguish(int handle, float fade = 4.0f);
	// Persistent fire keyed by `key` (e.g. a damaged structure's cell): call every frame while it
	// should burn; a key not refreshed during a frame goes out by itself.
	void keep_fire(uint32_t key, const Vector3 &pos, float size);
	// Brass casing thrown from `pos` towards `side` (unit, horizontal), bounces once, fades.
	void casing(const Vector3 &pos, const Vector3 &side, int kind = CASING_MG);
	// Short muzzle light pop (where a weapon has no light of its own).
	void muzzle_light(const Vector3 &pos, float strength = 1.0f);
	// Scorch mark on the ground (fades over `life` seconds).
	void scorch(const Vector3 &pos, float radius, float life = 240.0f);

	// Per frame. dt = game-time step (0 while paused); cam = camera position and its ground focus;
	// daylight 0..1; wind = drift velocity of smoke (m/s, world XZ).
	void update(float dt, const Vector3 &cam, const Vector3 &focus, float daylight, const Vector3 &wind);

	// 0..1 camera shake (decays); the camera rig reads it through DPWorld::get_camera_shake().
	float camera_shake() const { return shake_; }
	Dictionary stats() const;

private:
	struct Ring {
		Ref<MultiMesh> mm;
		MultiMeshInstance3D *inst = nullptr;
		int size = 0;
		int next = 0;
		int spawned = 0; // total, for stats
		int take() {
			const int i = next;
			next = (next + 1) % size;
			++spawned;
			return i;
		}
	};
	struct LightSrc {
		Vector3 pos;
		Color col;
		float t0 = 0.0f, life = 0.0f; // flash: energy falls off over life
		float energy = 0.0f, range = 0.0f;
		float priority = 0.0f;
	};
	struct FireSlot {
		bool used = false;
		bool kept = false; // keep_fire()
		uint32_t key = 0;
		uint32_t seen_frame = 0;
		Vector3 pos;
		float size = 1.0f;
		float t0 = 0.0f, end = 0.0f; // flames die at `end`; the slot is free after end + smoke period
		float seed = 0.0f;
	};

	void emit(Ring &r, const Vector3 &o, const Vector3 &vel, float t0, float life, float size, float type, float seed, float z,
			const Color &col);
	void write_fire(int slot);
	void add_light(const Vector3 &pos, const Color &col, float energy, float range, float life, float priority);
	void update_lights();
	float ground(float x, float z) const;
	Vector3 ground_normal(float x, float z) const;
	float rnd(); // 0..1
	float rnd(float a, float b) { return a + (b - a) * rnd(); }
	Vector3 rnd_dir(float up_min); // random unit vector with y >= up_min

	Node3D *parent_ = nullptr;
	const dp::TerrainMap *terrain_ = nullptr;
	int quality_ = 2;
	float time_ = 1.0f; // fx clock (game seconds)
	uint32_t frame_ = 0;
	uint32_t rng_ = 0x9E3779B9u;
	float shake_ = 0.0f;
	Vector3 cam_, focus_;
	int impacts_this_frame_ = 0, casings_this_frame_ = 0, pops_this_frame_ = 0;

	Ring puffs_, sparks_, chunks_, casings_, decals_, fire_puffs_, fire_sparks_;
	std::vector<FireSlot> fires_;
	std::vector<LightSrc> light_srcs_;
	std::vector<OmniLight3D *> lights_;

	// Shared across games (built once).
	Ref<ShaderMaterial> m_puff_, m_spark_, m_chunk_, m_decal_;
	Ref<Texture2D> noise_;
};

} // namespace godot
