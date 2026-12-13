// Wall meshes per tier (step 3b), the shared wall shader and the upgrade scaffold.
// Built once from code (no assets); drawn by DPWorld::rebuild_walls() as MultiMeshes.
#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>

namespace godot {
namespace walls {

constexpr int TIERS = 7;
// A half-link runs from a cell centre to the cell edge (orthogonal) or corner (diagonal). Meshes
// are built for these lengths (a little overlap so links close), local frame: +Z along the link,
// +X across towards the inside of the base, +Y up, origin on the ground at the half-link middle.
constexpr float SEG_LEN[2] = { 1.02f, 1.434f };
constexpr int SCAFFOLD_SIZES = 3; // scaffold heights: 1, 2 or 3 lifts of 1.8 m

struct TierMeshes {
	Ref<ArrayMesh> seg[2]; // orthogonal, diagonal half-link
	Ref<ArrayMesh> node; // post / column at the cell centre
};

// Builds meshes for tiers 1..7 (out[0] unused) and the scaffold overlays.
// Instance custom data for every wall instance: x = damage 0..1, y = per-cell seed 0..1,
// z = which local Z end is the cell edge (-1 / +1, 0 for the node), w = half-link length.
void build(TierMeshes out[TIERS + 1], Ref<ArrayMesh> scaffold[SCAFFOLD_SIZES]);

// Main body colour of a tier (for UI previews and documentation).
uint32_t main_color(int tier);

} // namespace walls
} // namespace godot
