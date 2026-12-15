// Wall meshes per tier (step 3b), the shared wall shader and the upgrade scaffold.
// Built once from code (no assets); drawn by DPWorld::rebuild_walls() as MultiMeshes.
#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <cmath>

namespace godot {
namespace walls {

constexpr int TIERS = 7;
// A half-link runs from a cell centre to the cell edge (orthogonal) or corner (diagonal). Meshes
// are built for these lengths (a little overlap so links close), local frame: +Z along the link,
// +X across towards the inside of the base, +Y up, origin on the ground at the half-link middle.
constexpr float SEG_LEN[2] = { 1.02f, 1.434f };
constexpr int SCAFFOLD_SIZES = 3; // scaffold heights: 1, 2 or 3 lifts of 1.8 m
// Walkway end caps: 0 closure railing, 1 ladder up to the tier-7 deck, 2 step block.
constexpr int CAP_VARIANTS = 3;

struct TierMeshes {
	Ref<ArrayMesh> seg[2]; // orthogonal, diagonal half-link
	Ref<ArrayMesh> node; // post / column at the cell centre
	// Shadow proxies (drawn shadows-only with the same instance data): a few inset boxes per
	// piece, no wire, mesh, rails or pipes. The visible meshes cast no shadow. Insetting the
	// proxy 1.5-2 cm behind every visible face also keeps the walls free of shadow acne.
	// A null proxy (tier 3 links) means the piece casts no shadow at all.
	Ref<ArrayMesh> shadow_seg[2];
	Ref<ArrayMesh> shadow_node;
	// Walkway end caps (tiers 4, 6, 7; null elsewhere), [variant][side]: placed at the joint
	// (origin on the ground at the cell edge, or the cell centre for a dead end) with the link's
	// yaw; side 0 has the own walkway on local -Z, side 1 on +Z. Rigid, no shadow.
	Ref<ArrayMesh> cap[CAP_VARIANTS][2];
};

// Builds meshes for tiers 1..7 (out[0] unused), the scaffold overlays and their shadow proxies.
// `noise` is the shared tiling noise of DPLook (procedural surface detail in the wall shader).
// Instance custom data for every wall instance:
//   x = damage 0..1, y = per-cell seed 0..1,
//   z = e * d: e = which local Z end is the cell edge (-1 / +1), d = centre-to-edge distance
//       (1 m orthogonal, 1.414 m diagonal); 0 for the node,
//   w = corner mitres, encode_mitre(kc, kn) (small integer): walkway and railing parts (vertex UV2.x = 1) are
//       cut along `along = k * across` at a corner (kc: at this cell's centre; kn: at the
//       neighbour's centre one link further on). k = cot(theta / 2), theta = angle to the next
//       link on the walkway side: 1 at a 90 degree inside corner (trim), -1 outside (extend).
//       Posts (UV2.x = 2) slide out of the other link's walkway or drop out.
// The instance transform may carry a shear (basis Z has a Y component) so a half-link runs from
// the ground height at the cell centre to the one at the cell edge.
void build(TierMeshes out[TIERS + 1], Ref<ArrayMesh> scaffold[SCAFFOLD_SIZES], Ref<ArrayMesh> scaffold_shadow[SCAFFOLD_SIZES],
		const Ref<Texture2D> &noise);

// Graphics preset (0 Low .. 3 Ultra): Low drops the procedural surface detail (grain, pores,
// rust, bumps), keeping colour, AO, grime and the damage states.
void set_detail(const TierMeshes meshes[TIERS + 1], int quality);

// Small integers only (<= 1052): the Compatibility renderer stores instance custom data as half
// floats. kc in 1/16 steps over [-2.5, 2.5], kn (only trimming matters) in 1/4 steps over [0, 3].
inline float encode_mitre(float kc, float kn) {
	const int qc = static_cast<int>(std::lround(std::fmin(std::fmax(kc, -2.5f), 2.5f) * 16.0f)) + 40;
	const int qn = static_cast<int>(std::lround(std::fmin(std::fmax(kn, 0.0f), 3.0f) * 4.0f));
	return static_cast<float>(qc + 81 * qn);
}

// Main body colour of a tier (for UI previews and documentation).
uint32_t main_color(int tier);

} // namespace walls
} // namespace godot
