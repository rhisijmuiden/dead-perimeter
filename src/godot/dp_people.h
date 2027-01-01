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
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>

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
godot::String body_shader_code(); // fallen walkers lying on the ground
godot::String soldier_shader_code();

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
extern const godot::Vector3 AIM_LIFT;
extern const godot::Vector3 SHOULDER_PIVOT;
extern const godot::Vector3 HIP_PIVOT;

} // namespace people
