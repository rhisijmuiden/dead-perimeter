// MeshBuilder: flat-shaded, vertex-coloured triangle soup for merged building models (one draw
// call per model instead of a node per box). Shared by dp_world_render.cpp and dp_buildings.cpp.
#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace godot {

// Builds triangles for a hexahedron from 8 corners (bottom 4 then top 4, both in the same order
// around the side), flat shaded, outward normals, clockwise front faces (Godot convention).
struct MeshBuilder {
	PackedVector3Array v, n;
	PackedColorArray c;
	PackedVector2Array uv;
	void tri(const Vector3 &a, const Vector3 &b, const Vector3 &d, const Vector3 &centre, const Color &col, const Vector2 &u) {
		Vector3 nn = (b - a).cross(d - a).normalized();
		const Vector3 mid = (a + b + d) / 3.0f;
		Vector3 p0 = a, p1 = b, p2 = d;
		if (nn.dot(mid - centre) > 0.0f) {
			std::swap(p1, p2); // cross product pointed outward: flip so the front face is clockwise
		} else {
			nn = -nn;
		}
		const Vector3 ps[3] = { p0, p1, p2 };
		for (const Vector3 &p : ps) {
			v.push_back(p);
			n.push_back(nn);
			c.push_back(col);
			uv.push_back(u);
		}
	}
	void quad(const Vector3 &a, const Vector3 &b, const Vector3 &cc, const Vector3 &d, const Vector3 &centre, const Color &col, const Vector2 &u) {
		tri(a, b, cc, centre, col, u);
		tri(a, cc, d, centre, col, u);
	}
	// k: corners; skip_bottom drops the bottom face (hidden ones save 2 tris each).
	void hex(const Vector3 k[8], const Color &col, const Vector2 &u, bool skip_bottom = true) {
		Vector3 centre;
		for (int i = 0; i < 8; ++i) {
			centre += k[i];
		}
		centre /= 8.0f;
		for (int i = 0; i < 4; ++i) {
			const int j = (i + 1) % 4;
			quad(k[i], k[j], k[j + 4], k[i + 4], centre, col, u);
		}
		quad(k[4], k[5], k[6], k[7], centre, col, u);
		if (!skip_bottom) {
			quad(k[0], k[1], k[2], k[3], centre, col, u);
		}
	}
	// Axis-aligned tapered block: bottom centre b, bottom/top half sizes (x, z), height h, top shifted by shear.
	void block(const Vector3 &b, const Vector2 &lo, const Vector2 &hi, float h, const Vector3 &shear, const Color &col, const Vector2 &u, bool skip_bottom = true) {
		const Vector3 t = b + Vector3(0, h, 0) + shear;
		const Vector3 k[8] = {
			b + Vector3(-lo.x, 0, -lo.y), b + Vector3(lo.x, 0, -lo.y), b + Vector3(lo.x, 0, lo.y), b + Vector3(-lo.x, 0, lo.y),
			t + Vector3(-hi.x, 0, -hi.y), t + Vector3(hi.x, 0, -hi.y), t + Vector3(hi.x, 0, hi.y), t + Vector3(-hi.x, 0, hi.y)
		};
		hex(k, col, u, skip_bottom);
	}
	// Square-section limb from a to b (thickness r at a, r2 at b).
	void limb(const Vector3 &a, const Vector3 &b, float r, float r2, const Color &col, const Vector2 &u) {
		const Vector3 d = (b - a).normalized();
		Vector3 side = d.cross(Vector3(0, 1, 0));
		if (side.length_squared() < 1e-4f) {
			side = Vector3(1, 0, 0);
		}
		side = side.normalized();
		const Vector3 up = side.cross(d).normalized();
		const Vector3 k[8] = {
			a + (-side - up) * r, a + (side - up) * r, a + (side + up) * r, a + (-side + up) * r,
			b + (-side - up) * r2, b + (side - up) * r2, b + (side + up) * r2, b + (-side + up) * r2
		};
		hex(k, col, u, false);
	}
	Ref<ArrayMesh> build(const Ref<Material> &mat) const {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_NORMAL] = n;
		arrays[Mesh::ARRAY_COLOR] = c;
		arrays[Mesh::ARRAY_TEX_UV] = uv;
		Ref<ArrayMesh> m;
		m.instantiate();
		m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		m->surface_set_material(0, mat);
		return m;
	}
};

} // namespace godot
