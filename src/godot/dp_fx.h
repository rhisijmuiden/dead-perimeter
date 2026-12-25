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
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <array>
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
	// `column`: a big fire (a burning building) also sends up a tall, wide black smoke column
	// (thick enough to hide what is behind it; looks only, the fog of war ignores it).
	int fire(const Vector3 &pos, float size, float duration, bool column = false);
	// Lets a fire die down over `fade` seconds.
	void extinguish(int handle, float fade = 4.0f);
	// Persistent fire keyed by `key` (e.g. a damaged structure's cell): call every frame while it
	// should burn; a key not refreshed during a frame goes out by itself.
	// A kept fire grows (or shrinks) with `size` while it burns (rewritten when it changes > 15 %).
	void keep_fire(uint32_t key, const Vector3 &pos, float size, bool column = false);
	// Brass casing thrown from `pos` towards `side` (unit, horizontal), bounces once, fades.
	void casing(const Vector3 &pos, const Vector3 &side, int kind = CASING_MG);
	// Short muzzle light pop (where a weapon has no light of its own).
	void muzzle_light(const Vector3 &pos, float strength = 1.0f);
	// Scorch mark on the ground (fades over `life` seconds).
	void scorch(const Vector3 &pos, float radius, float life = 240.0f);

	// Phase 4 (vehicles and helicopters). All one-shot pooled particles; callers own the rates.
	enum MarkKind { MARK_TYRE = 0, MARK_TRACK = 1 };
	// Dust kicked up behind a wheel or track (light brown, drifts with the wind).
	void dust_trail(const Vector3 &pos, const Vector3 &vel, float size, float alpha);
	// Exhaust puff (grey-black diesel smoke, `strength` 0..1 = idle .. full throttle).
	void exhaust(const Vector3 &pos, const Vector3 &vel, float strength);
	// One puff of a power station's chimney (grey smoke) or cooling tower (`steam`: white, wide).
	void stack_puff(const Vector3 &pos, bool steam);
	// One tyre / track print segment on the ground: centred at pos, along the unit XZ direction `dir`,
	// `width` x `length` metres, darkening by `strength` 0..1; fades over up to 80 s (life by quality,
	// none on Low; shortened while many are laid, so a print has faded before the ring of
	// TRACK_MARKS reuses it).
	void track_mark(const Vector3 &pos, const Vector3 &dir, float width, float length, int kind, float strength);
	// Rotor downwash: dust pushed out along the ground from `center` (ground point), reaching about
	// `radius`, for one frame of `dt` seconds at `strength` 0..1. `hard` = concrete pad (grey, less).
	void rotor_wash(const Vector3 &center, float radius, float strength, float dt, bool hard);
	// Muzzle blast smoke along `dir` (unit) by weapon size: 0 HMG wisp, 1 autocannon, 2 tank gun (with
	// a flash, a ground shock ring and dust when `ground_y` is within reach).
	void muzzle_blast(const Vector3 &pos, const Vector3 &dir, int size, float ground_y);

	// MLRS: a rocket leaves the pod (flash at the mouth, flame and a rolling dust cloud behind the
	// launcher), and one step of its white smoke trail while the motor burns (`head`: the motor glow, at the rocket itself).
	void rocket_launch(const Vector3 &mouth, const Vector3 &tail, const Vector3 &dir, float ground_y);
	void rocket_trail(const Vector3 &pos, const Vector3 &vel, bool head);

	// Phase 6 (FX 2): shell, rocket and bomb impacts scaled by calibre. Explosion plus a crater
	// decal (pooled, fades), a dirt fountain, clods thrown high, a second shock ring and a lingering
	// smoke / dust bank for the big ones; camera shake grows with calibre (the rig drops it with
	// reduce motion). Per frame the blasts share a particle budget (see explosion()).
	enum Calibre { CAL_25 = 0, CAL_40, CAL_ROCKET, CAL_MORTAR, CAL_105, CAL_155, CAL_BOMB, CAL_HEAVY_BOMB, CAL_FAE, CAL_COUNT };
	void shell_impact(const Vector3 &pos, int calibre, float boost = 0.0f);
	// Crater decal: dark bowl, lighter thrown-out rim with rays (pooled with the scorch marks).
	void crater(const Vector3 &pos, float radius, float life);
	// Low, slow, wide bank of smoke and dust that lingers `life` seconds and drifts with the wind
	// (after big blasts and collapses). Looks only: sight and fog of war are not affected.
	void smoke_bank(const Vector3 &pos, float radius, float life, float darkness = 0.5f);
	// A building comes down: dust rolling out along the ground round a hx x hz footprint, a rising
	// dust cloud, stones and splinters (`timber` = more splinters, browner dust).
	void collapse_dust(const Vector3 &pos, float hx, float hz, float height, bool timber);
	// Splinters and leaves torn off trees by a blast (dp_look knocks the trees over).
	void tree_splinters(const Vector3 &pos, float radius, int count);

	// Phase 5: illumination flare under a parachute, burst at `pos` (in the air): a white-hot point
	// swinging under its canopy as it drifts down with the wind, a pale smoke trail and a strong
	// light (shadows when DPWorld's light budget gives it one), burning `burn` game seconds.
	// Fired by the ArtilleryImpact of a "*_illum" shell (dev trigger: debug_fx("flare", pos)).
	static constexpr int MAX_FLARES = 4;
	// pos = the burst; it sinks to a few metres above the ground over its burn. radius = the pool it lights.
	void flare(const Vector3 &pos, float burn = 25.0f, float radius = 40.0f);
	// The flare's light (hidden when the slot is free), for the light budget.
	OmniLight3D *flare_light(int i) const { return i >= 0 && i < MAX_FLARES ? flares_[static_cast<size_t>(i)].light : nullptr; }

	// Per frame. dt = game-time step (0 while paused); cam = camera position and its ground focus;
	// daylight 0..1; wind = drift velocity of smoke (m/s, world XZ).
	void update(float dt, const Vector3 &cam, const Vector3 &focus, float daylight, const Vector3 &wind);

	// Sends this frame's new particles to the RenderingServer. DPWorld calls it at the end of its
	// frame (after events and update()); the script entry points call it themselves.
	void flush();
	// Dev: jump the fx clock forward (tests the clock rebase); returns the new time.
	float debug_skip_time(float seconds);

	// 0..1 camera shake (decays); the camera rig reads it through DPWorld::get_camera_shake().
	float camera_shake() const { return shake_; }
	Dictionary stats() const;

private:
	// One MultiMesh pool. Instance data is written into a CPU mirror (`buf`, Godot's buffer layout:
	// 12 floats transform rows + 4 colour) and sent to the RenderingServer once per frame in flush(),
	// instance by instance (measured: a 20-blast minefield, ~3,800 particles, costs ~0.26 ms either
	// way in GLES3, and per-instance writes keep the renderer's dirty-region uploads small); the
	// whole buffer goes up only after a clock rebase, which the mirror makes exact without reading
	// anything back from the renderer.
	struct Ring {
		static constexpr int STRIDE = 16;
		Ref<MultiMesh> mm;
		RID rid;
		MultiMeshInstance3D *inst = nullptr;
		int size = 0;
		int next = 0;
		int spawned = 0; // total, for stats
		PackedFloat32Array buf;
		std::vector<int> dirty; // instances written since the last flush (until `all_dirty`)
		bool all_dirty = false;
		float alive_until = -1.0f; // fx time after which nothing in the pool is drawn (one-shot pools)
		bool shown = true;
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
		bool column = false; // tall smoke column (burning building)
		float col_t0 = 0.0f; // when the column started (its puffs come up one by one from then)
	};

	void emit(Ring &r, const Vector3 &o, const Vector3 &vel, float t0, float life, float size, float type, float seed, float z,
			const Color &col);
	// Writes instance i of r into the mirror (col in sRGB) and queues it for flush().
	void put(Ring &r, int i, const Vector3 &o, const Vector3 &vel, float t0, float life, float size, float type, float seed, float z,
			const Color &col);
	void flush_ring(Ring &r);
	void update_flares(float dt);
	// Shifts the fx clock and every stored time back by `d` seconds (exact for live particles).
	void rebase(float d);
	void write_fire(int slot);
	bool column_free(int except) const; // under the per-quality smoke-column cap
	float budget_scale() const; // 1 .. 0.3: share of particles a blast spawns this frame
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
	float blast_load_ = 0.0f; // sum of explosion sizes this frame (particle budget, see explosion())
	int banks_this_frame_ = 0;
	int rebases_ = 0, rebase_mismatch_ = 0; // stats: clock rebases, live particles whose age changed
	int flush_instance_writes_ = 0, flush_buffer_uploads_ = 0; // stats
	Vector3 sent_wind_ = Vector3(1e9f, 0, 0), sent_amb_ = Vector3(-1, -1, -1); // last values sent to the shaders
	Vector3 last_wind_, last_amb_ = Vector3(1, 1, 1);
	float sent_day_ = -1.0f; // last daylight sent to the puff shader (`night`)

	Ring puffs_, sparks_, chunks_, casings_, decals_, fire_puffs_, fire_sparks_, marks_;
	static constexpr int RING_COUNT = 8;
	std::array<Ring *, RING_COUNT> rings() { return { &puffs_, &sparks_, &chunks_, &casings_, &decals_, &fire_puffs_, &fire_sparks_, &marks_ }; }
	float wash_acc_ = 0.0f; // fractional rotor-wash puffs carried between frames
	float mark_rate_ = 0.0f; // track prints laid per game second (smoothed)
	int marks_frame_ = 0; // track prints laid since the last update()
	std::vector<FireSlot> fires_;
	std::vector<LightSrc> light_srcs_;
	std::vector<OmniLight3D *> lights_;
	struct Flare {
		bool used = false;
		Vector3 pos0;
		float t0 = 0.0f, burn = 0.0f, seed = 0.0f, trail_acc = 0.0f;
		float fall = 2.0f, radius = 40.0f, energy = 14.0f;
		OmniLight3D *light = nullptr;
		MeshInstance3D *glow = nullptr;
	};
	std::array<Flare, MAX_FLARES> flares_;
	Ref<ShaderMaterial> m_flare_;

	// Shared across games (built once).
	Ref<ShaderMaterial> m_puff_, m_spark_, m_chunk_, m_decal_, m_mark_;
	Ref<Shader> sh_puff_soft_, sh_puff_hard_; // with / without the soft-particle depth read (High+ / Low-Medium)
	Ref<Texture2D> noise_;
	StringName sn_fx_time_, sn_wind_, sn_ambient_, sn_density_;
};

} // namespace godot
