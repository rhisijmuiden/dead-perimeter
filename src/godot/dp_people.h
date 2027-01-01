#pragma once
// People: the human base mesh shared by the dead, the survivors and the bodies on the ground, the
// soldier model, their shaders and the look-seed -> outfit mapping (graphics phase 2).
//
// Walker mesh (rest pose: standing straight, arms hanging, feet at y = 0, facing -Z, ~1.78 m):
//   UV.x  = part: 0 trunk + neck + head, 1 left leg, 2 right leg, 3 left arm, 4 right arm
//   UV.y  = child weight: 0 thigh / upper arm / trunk, 1 shin + foot / forearm + hand / head,
//           blended over the knee, elbow and neck rings so joints bend smoothly
//   UV2.x = region: 0 skin, 1 torso, 2 arm, 3 leg, 4 shoe, 5 head, 6 hair shell (lod 0 only; the
//           shader picks hair style / sleeves / shorts / belt line per instance from the rest
//           position and UV2.y)
//   UV2.y = along the limb, 0 at the shoulder / hip, 1 at the wrist / ankle
//   COLOR = white, so the shader's COLOR is the instance colour.
// Walker instance colour = walker_outfit(look): rgb = top (shirt, hoodie, jacket...), a = code of
// the trousers palette entry ((index + 0.5) / 16). INSTANCE_CUSTOM is unchanged (see the shaders).

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <vector>

namespace people {

// lod 0: full mesh (~800 triangles, hair shell, ears); lod 1: cheap far mesh (same layout, fewer sides).
godot::Ref<godot::ArrayMesh> make_walker_mesh(const godot::Ref<godot::Material> &mat, int lod = 0);
// Soldier: rifleman (helmet, plate carrier, pack, rifle with optic) or sniper (ghillie hood, long rifle).
godot::Ref<godot::ArrayMesh> make_soldier_mesh(const godot::Ref<godot::Material> &mat, bool sniper);

// Walker animation (docs/ARCHITECTURE.md "Walker animation (VAT)"): hand-keyed clips baked in
// Blender (tools/blender/walker_anim.py) to a bone animation texture, res://assets/anim/walker_anim.*.
// Loaded once on first use; ok = false (missing / malformed files) keeps the procedural motion.
struct WalkerAnim {
	enum Clip { WALK_A, WALK_B, JOG, ATTACK, IDLE, CLIP_COUNT };
	bool ok = false;
	godot::Ref<godot::Image> img; // RGBA32F, 2 texels per bone, one row per frame (each user makes its texture)
	float row[CLIP_COUNT] = {}, frames[CLIP_COUNT] = {};
	float cycles[CLIP_COUNT] = {}; // gait cycles per loop (walk / jog)
	float seconds[CLIP_COUNT] = {}; // loop length (attack / idle)
	float walk_stride = 1.15f, jog_stride = 1.9f; // metres per gait cycle
};
const WalkerAnim &walker_anim();
void walker_anim_release(); // module teardown: drop the image while the engine is still up

// the dead (upright = 0) and survivors (upright = 1); far = the far-LOD variant (no per-pixel noise).
// anim (the dead only): animate from the clip texture (material parameter anim_tex) instead of the
// procedural sine gait; INSTANCE_CUSTOM.x is then the gait phase (2 pi per gait cycle, advanced by
// distance / stride), .y the attack blend 0..1, .w jog 0..1 or -idle 0..1.
godot::String walker_shader_code(bool far = false, const WalkerAnim *anim = nullptr);

// Survivor and body animation (docs/ARCHITECTURE.md "Survivor and body animation (VAT)"): hand-keyed
// clips on the walker's 16-bone rig (tools/blender/survivor_anim.py), baked like the soldiers' (a loop
// carries one extra row = frame 0): res://assets/anim/survivor_anim.* (living survivors) and
// body_anim.* (a killed walker falling into its lying pose). Loaded once on first use; ok = false
// (missing / malformed files) keeps the procedural survivor pose and the static lying pose.
struct HumanClips {
	static constexpr int BONES = 16;
	static constexpr int WIDTH = BONES * 2;
	static constexpr int MAX_CLIPS = 8;
	struct ClipInfo {
		bool loop = false;
		float row = 0.0f, frames = 0.0f; // first row, frames (a loop has one more row: frame 0 again)
		float seconds = 0.0f; // loop / one-shot length (time-driven clips)
		float stride = 0.0f; // metres per loop (gait clips)
	};
	bool ok = false;
	godot::Ref<godot::Image> img; // RGBA32F, WIDTH texels, one row per frame
	int height = 0;
	int count = 0;
	ClipInfo clip[MAX_CLIPS];
	// Absolute texture row (continuous) at clip time u: loops wrap u, one-shots clamp it to [0, 1].
	float row_at(int c, float u) const;
};
enum SurvivorClip { SURV_WALK, SURV_HURRY, SURV_IDLE, SURV_TEND, SURV_PUMP, SURV_HAMMER, SURV_CLIP_COUNT };
enum BodyClip { BODY_FWD, BODY_SPRAWL, BODY_BACK, BODY_SIT, BODY_KNEES, BODY_CLIP_COUNT };
const HumanClips &survivor_anim();
const HumanClips &body_anim();
void human_anim_release(); // module teardown

// Survivor from the clip texture (anim ok; material parameters anim_tex, upright = 1):
// INSTANCE_CUSTOM = (row a, row b, kb (weight of row b, the clip fading out), seed 0..1). Without
// anim: the procedural walker shader (walker_shader_code, upright = 1); MG gunners always use that.
godot::String survivor_shader_code(const HumanClips *anim);
// Fallen walkers. Static (anim null / not ok): INSTANCE_CUSTOM = (pose 0..1, sink 0..1, seed 0..1,
// face down 0/1), the instance transform lays the mesh down. Clips: INSTANCE_CUSTOM = (fall time
// 0..1, sink 0..1, seed 0..1, clip code (clip + 0.5) / 8), the transform stands the body upright at
// the spot where it fell and the clip lays it down.
godot::String body_shader_code(const HumanClips *anim = nullptr);

// Soldier animation (docs/ARCHITECTURE.md "Soldier animation (VAT)"): hand-keyed clips baked in
// Blender (tools/blender/soldier_anim.py) to a bone animation texture, res://assets/anim/soldier_anim.*,
// one clip set per rig (rifleman, sniper: the long rifle moves the hands). Loaded once on first use;
// ok = false (missing / malformed files) keeps the procedural soldier shader.
struct SoldierAnim {
	enum Rig { RIFLE, SNIPER, RIG_COUNT };
	enum Clip { PATROL, MOVE, IDLE, AIM, FIRE, KNEEL_AIM, KNEEL_FIRE, CLIP_COUNT };
	static constexpr int BONES = 18; // + one meta texel pair per row (aim layering weight)
	static constexpr int RIFLE_BONE = 17;
	static constexpr int WIDTH = (BONES + 1) * 2;
	struct ClipInfo {
		bool has = false, loop = false;
		float row = 0.0f, frames = 0.0f; // first row, frames (a loop has one more row: frame 0 again)
		float seconds = 0.0f; // loop / one-shot length (time-driven clips)
		float stride = 0.0f; // metres per gait cycle (patrol, move: one cycle per loop)
	};
	bool ok = false;
	godot::Ref<godot::Image> img; // RGBA32F, WIDTH texels, one row per frame (each user makes its texture)
	int height = 0;
	ClipInfo clip[RIG_COUNT][CLIP_COUNT];
	// CPU copy of the rifle bone and the meta texel per row (the muzzle): q xyzw, t xyz, aim weight.
	std::vector<float> rifle;
	// Absolute texture row (continuous) at clip time u: loops wrap u, one-shots clamp it to [0, 1].
	float row_at(int rig, int c, float u) const;
};
const SoldierAnim &soldier_anim();
void soldier_anim_release(); // module teardown

// The rifle's pose for one soldier instance, the CPU mirror of the clip shader (SOLDIER_MAIN_VAT):
// clip rows a and b (b fading out with weight kb) blended, then the aim pitch (times the clips' aim
// layering weight) about the rifle's shoulder pivot, then the lean over the parapet about HIP_PIVOT.
struct SoldierRifle {
	godot::Quaternion q;
	godot::Vector3 t;
	float aim = 0.0f; // aim layering weight
	// Rest point of the rifle (soldier mesh frame, unscaled) -> posed; dir: a rest direction.
	godot::Vector3 point(const godot::Vector3 &p, float pitch, float lean) const;
	godot::Vector3 dir(const godot::Vector3 &d, float pitch, float lean) const;
};
SoldierRifle soldier_rifle_pose(const SoldierAnim &a, float row_a, float row_b, float kb);

// Procedural soldier (anim null / not ok): INSTANCE_CUSTOM = (walk phase, 0 patrol / 1 + lean
// aiming, seed, aim pitch). Clip soldier: INSTANCE_CUSTOM = (row a, row b, 2 * seed code (0..1023)
// + kb, aim pitch), instance colour alpha = lean; material parameter anim_tex.
godot::String soldier_shader_code(const SoldierAnim *anim = nullptr);

// Instance colour of a walker / body from its look seed (top colour + trousers code in alpha).
godot::Color walker_outfit(uint32_t look);
// Survivors: living, cleaner civilian clothes; gunners in olive.
godot::Color survivor_outfit(uint32_t look, bool gunner);

// Rifle geometry (soldier mesh local frame, unscaled): bore axis at x = 0.13, y = 1.45, the arms +
// rifle piece pitches about the shoulder line (0, 1.42, -0.02).
extern const godot::Vector3 RIFLE_MUZZLE;
extern const godot::Vector3 SNIPER_MUZZLE;
// Soldier pose (must match the soldier shader). Aiming: the hands and rifle (UV.y = 1, the upper
// arms blended to 0 at the shoulder) are raised by AIM_LIFT into the shoulder / cheek, the optic
// at the eye, and the piece pitches about AIM_LIFT + SHOULDER_PIVOT; the upper body can lean
// forward over the parapet about the hips (HIP_PIVOT), the lean packed into INSTANCE_CUSTOM.y
// (0 patrol, 1 + lean aiming). Patrol: pitched to the `ready` angle about SHOULDER_PIVOT.
// Clip soldiers keep this contract: the aim clips hold the rifle bone at AIM_LIFT and the pitch /
// lean are layered on top (SoldierRifle, docs/ARCHITECTURE.md "Soldier animation (VAT)").
extern const godot::Vector3 AIM_LIFT;
extern const godot::Vector3 SHOULDER_PIVOT;
extern const godot::Vector3 HIP_PIVOT;

} // namespace people
