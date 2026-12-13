// DPWorld rendering: terrain, trees, houses, walls, structures, zombies, tracers, lighting.
// Primitive meshes + StandardMaterial3D only (no external assets).
#include "dp_world.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/prism_mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/torus_mesh.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace godot {

namespace {

Color hex(uint32_t rgb, float a = 1.0f) {
	return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, a);
}

// Palette (grimy military; world light colours from brand/tokens.json color.world).
const Color C_AMBIENT_NIGHT = hex(0x2A3A63);
const Color C_SODIUM = hex(0xFFB45A);
const Color C_MUZZLE = hex(0xFFE7A3);
const Color C_DAMAGE = hex(0xF2664D);
const Color C_GRASS = hex(0x4D5A30);
const Color C_FOREST_FLOOR = hex(0x323A22);
const Color C_ROAD = hex(0x45423C);
const Color C_SAND = hex(0x726750);
const Color C_RIVERBED = hex(0x2E2B23);
const Color C_HOUSE_GROUND = hex(0x4F4A40);
const Color C_BARRIER = hex(0x7E8176); // galvanised crowd barriers: light enough to read at night

uint32_t mix32(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

float hash01(uint32_t h) { return static_cast<float>(mix32(h) & 0xFFFFu) / 65535.0f; }

Color terrain_color(dp::Terrain t) {
	switch (t) {
		case dp::Terrain::Grass:
			return C_GRASS;
		case dp::Terrain::Forest:
			return C_FOREST_FLOOR;
		case dp::Terrain::Water:
			return C_RIVERBED;
		case dp::Terrain::Road:
			return C_ROAD;
		case dp::Terrain::House:
			return C_HOUSE_GROUND;
		case dp::Terrain::Sand:
			return C_SAND;
	}
	return C_GRASS;
}

// Writes a transform as rotation about Y (yaw) with per-axis scale.
void put_yaw(float *p, float yaw, const Vector3 &s, const Vector3 &o) {
	const float c = std::cos(yaw), sn = std::sin(yaw);
	p[0] = c * s.x;
	p[1] = 0.0f;
	p[2] = sn * s.z;
	p[3] = o.x;
	p[4] = 0.0f;
	p[5] = s.y;
	p[6] = 0.0f;
	p[7] = o.y;
	p[8] = -sn * s.x;
	p[9] = 0.0f;
	p[10] = c * s.z;
	p[11] = o.z;
}

// Writes a transform whose local -Z points along `dir` (any direction), scaled by s.
void put_dir(float *p, const Vector3 &dir, const Vector3 &s, const Vector3 &o) {
	const Vector3 z = (-dir).normalized();
	Vector3 x = Vector3(0, 1, 0).cross(z);
	if (x.length_squared() < 1e-6f) {
		x = Vector3(1, 0, 0);
	}
	x = x.normalized();
	const Vector3 y = z.cross(x);
	p[0] = x.x * s.x;
	p[1] = y.x * s.y;
	p[2] = z.x * s.z;
	p[3] = o.x;
	p[4] = x.y * s.x;
	p[5] = y.y * s.y;
	p[6] = z.y * s.z;
	p[7] = o.y;
	p[8] = x.z * s.x;
	p[9] = y.z * s.y;
	p[10] = z.z * s.z;
	p[11] = o.z;
}

void put_color(float *p, const Color &c) {
	p[12] = c.r;
	p[13] = c.g;
	p[14] = c.b;
	p[15] = c.a;
}

Ref<StandardMaterial3D> make_mat(const Color &c, float rough = 0.9f, float metal = 0.0f) {
	Ref<StandardMaterial3D> m;
	m.instantiate();
	m->set_albedo(c);
	m->set_roughness(rough);
	m->set_metallic(metal);
	return m;
}

Ref<BoxMesh> box(const Vector3 &size, const Ref<Material> &mat) {
	Ref<BoxMesh> b;
	b.instantiate();
	b->set_size(size);
	if (mat.is_valid()) {
		b->set_material(mat);
	}
	return b;
}

Ref<CylinderMesh> cylinder(float top, float bottom, float height, const Ref<Material> &mat, int segments = 10) {
	Ref<CylinderMesh> c;
	c.instantiate();
	c->set_top_radius(top);
	c->set_bottom_radius(bottom);
	c->set_height(height);
	c->set_radial_segments(segments);
	c->set_rings(1);
	if (mat.is_valid()) {
		c->set_material(mat);
	}
	return c;
}

MeshInstance3D *add_mesh(Node3D *parent, const Ref<Mesh> &mesh, const Vector3 &pos, const Vector3 &rot = Vector3()) {
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_mesh(mesh);
	mi->set_position(pos);
	mi->set_rotation(rot);
	parent->add_child(mi);
	return mi;
}

// Soft, slightly lumpy smoke puff (white; tinted by the particle colour ramp). Radial falloff times
// a little value noise so the puffs read as smoke rather than discs.
Ref<ImageTexture> make_puff_texture() {
	const int N = 64;
	Ref<Image> img = Image::create_empty(N, N, false, Image::FORMAT_RGBA8);
	auto vnoise = [](float x, float y) {
		const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
		const float fx = x - xi, fy = y - yi;
		auto h = [](int a, int b) { return hash01(static_cast<uint32_t>(a * 73856093) ^ static_cast<uint32_t>(b * 19349663)); };
		const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
		const float top = h(xi, yi) + (h(xi + 1, yi) - h(xi, yi)) * sx;
		const float bot = h(xi, yi + 1) + (h(xi + 1, yi + 1) - h(xi, yi + 1)) * sx;
		return top + (bot - top) * sy;
	};
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			const float u = (x + 0.5f) / N * 2.0f - 1.0f, v = (y + 0.5f) / N * 2.0f - 1.0f;
			const float r = std::sqrt(u * u + v * v);
			const float n = 0.6f * vnoise(u * 3.0f + 7.0f, v * 3.0f + 3.0f) + 0.4f * vnoise(u * 7.0f + 1.0f, v * 7.0f + 9.0f);
			float a = std::clamp(1.0f - (r + (n - 0.5f) * 0.45f), 0.0f, 1.0f);
			a = a * a * (3.0f - 2.0f * a);
			img->set_pixel(x, y, Color(1, 1, 1, a));
		}
	}
	img->generate_mipmaps();
	return ImageTexture::create_from_image(img);
}

// ---- shaders (spatial; all work in Forward+ and Compatibility)

// Walker: UV.x = body part (0 trunk/head, 1 left leg, 2 right leg, 3 left arm, 4 right arm),
// UV.y = 1 on skin. INSTANCE_CUSTOM = (walk phase rad, attacking 0/1, seed 0..1, jog 0..1).
// Legs swing about the hip, arms hang forward and bob (flail when attacking), the body rolls
// onto the stance leg and bobs; a per-walker lopsided tilt breaks up the crowd.
const char *WALKER_SHADER = R"(
shader_type spatial;
render_mode cull_back, specular_schlick_ggx;
uniform float night = 0.0;
uniform vec3 night_tint : source_color = vec3(0.56, 0.63, 0.72);
// 1 = survivor: straight back, arms hanging and swinging, no lopsided shamble, living skin.
uniform float upright = 0.0;
varying vec3 v_col;

mat3 rot_x(float a) { float c = cos(a), s = sin(a); return mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, c, s), vec3(0.0, -s, c)); }
mat3 rot_z(float a) { float c = cos(a), s = sin(a); return mat3(vec3(c, s, 0.0), vec3(-s, c, 0.0), vec3(0.0, 0.0, 1.0)); }

void vertex() {
	float phase = INSTANCE_CUSTOM.x;
	float attack = INSTANCE_CUSTOM.y;
	float seed = INSTANCE_CUSTOM.z;
	float jog = INSTANCE_CUSTOM.w;
	// Gunner (survivor at an MG): custom.y = -grip height, custom.w = grip distance ahead; the
	// arms reach the spade grips with bent elbows (two-bone IK below) and the back leans in.
	float gun = upright * step(attack, -0.25);
	vec2 grip = vec2(-attack, jog);
	attack = max(attack, 0.0);
	jog *= 1.0 - gun;
	float part = UV.x;
	vec3 v = VERTEX;
	vec3 n = NORMAL;
	float st = sin(phase);
	if (part > 0.5 && part < 2.5) {
		float side = part < 1.5 ? 1.0 : -1.0;
		mat3 r = rot_x(side * st * mix(0.32, 0.62, jog));
		vec3 hip = vec3(0.0, 0.9, 0.0);
		v = hip + r * (v - hip);
		n = r * n;
	} else if (part > 2.5) {
		float side = part < 3.5 ? 1.0 : -1.0;
		float a = 0.10 * sin(phase + side * 1.4 + seed * 6.28) - side * st * 0.12 * jog
			+ attack * 0.55 * sin(TIME * 8.0 + side * 1.9 + seed * 9.0);
		a = mix(a, -1.3 + 0.35 * side * st, upright); // arms down, swinging with the stride
		mat3 r = rot_x(a);
		vec3 sh = vec3(0.0, 1.42, -0.06);
		v = sh + r * (v - sh);
		n = r * n;
	}
	// Whole body: lean in when attacking, roll onto the stance leg, lopsided tilt, bob.
	float above = clamp((v.y - 0.85) / 0.9, 0.0, 1.0);
	mat3 body = rot_z((st * 0.07 + (seed - 0.5) * 0.16) * above * (1.0 - upright)) * rot_x(-attack * 0.22 * above + upright * 0.28 * above - gun * 0.16 * above);
	if (part < 2.5 && part > 0.5) {
		body = rot_z(st * 0.03);
	}
	v = body * v;
	n = body * n;
	if (gun > 0.5 && part > 2.5) {
		// Upper arm S0-E0 and forearm + hand E0-F0 of the rest mesh (make_walker_mesh), re-aimed
		// from the leaning shoulder S through the elbow E to the grip.
		float sx = part < 3.5 ? -0.25 : 0.25;
		vec3 S0 = vec3(sx, 1.42, -0.08);
		vec3 H0 = vec3(sx * 0.85, 1.28, -0.66);
		vec3 E0 = (S0 + H0) * 0.5;
		vec3 F0 = H0 + normalize(H0 - S0) * 0.13;
		float l1 = length(E0 - S0);
		float l2 = length(F0 - E0);
		vec3 S = rot_x((0.28 - 0.16) * clamp((1.42 - 0.85) / 0.9, 0.0, 1.0)) * S0;
		vec3 T = vec3(sx * 0.3, grip.x, -grip.y);
		float dist = clamp(length(T - S), 0.1, l1 + l2 - 0.002);
		vec3 dn = normalize(T - S);
		float ea = (l1 * l1 - l2 * l2 + dist * dist) / (2.0 * dist);
		float eh = sqrt(max(l1 * l1 - ea * ea, 0.0));
		vec3 pole = vec3(sign(sx) * 0.35, -0.2, 1.0); // elbows back and a little out
		pole = normalize(pole - dn * dot(pole, dn));
		vec3 elb = S + dn * ea + pole * eh;
		vec3 F = S + dn * dist;
		bool fore = fract(part) > 0.1;
		vec3 a0 = fore ? E0 : S0;
		vec3 b0 = fore ? F0 : E0;
		vec3 a1 = fore ? elb : S;
		vec3 b1 = fore ? F : elb;
		vec3 A = normalize(b0 - a0);
		vec3 B = normalize(b1 - a1);
		vec3 kx = cross(A, B);
		float cs = dot(A, B);
		vec3 r = VERTEX - a0;
		float al = dot(r, A);
		vec3 pp = r - A * al;
		v = a1 + pp * cs + cross(kx, pp) + kx * dot(kx, pp) / (1.0 + cs) + B * al * (length(b1 - a1) / length(b0 - a0));
		n = NORMAL * cs + cross(kx, NORMAL) + kx * dot(kx, NORMAL) / (1.0 + cs);
	}
	v.y += abs(cos(phase)) * mix(0.035, 0.07, jog) - 0.03;
	VERTEX = v;
	NORMAL = n;
	// COLOR = vertex tint (trousers darker) * instance colour (clothes); skin gets its own pallor.
	vec3 skin = mix(vec3(0.42, 0.46, 0.36), vec3(0.58, 0.57, 0.52), fract(seed * 7.13));
	skin = mix(skin, mix(vec3(0.45, 0.32, 0.24), vec3(0.86, 0.68, 0.55), fract(seed * 7.13)), upright);
	v_col = mix(COLOR.rgb, skin, UV.y);
}

void fragment() {
	ALBEDO = v_col;
	ROUGHNESS = 0.85;
	RIM = 0.6;
	RIM_TINT = 0.3;
	EMISSION = night_tint * night * (0.10 + 0.06 * UV.y) * (1.0 - 0.6 * upright);
}
)";

const char *FLASH_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled;
uniform vec4 col : source_color = vec4(1.0, 0.906, 0.639, 1.0);
uniform float energy = 7.0;
void fragment() {
	float a;
	if (COLOR.r > 0.5) {
		// Front-facing star: hot core plus four soft spikes.
		vec2 p = UV * 2.0 - 1.0;
		float r = length(p);
		float ang = atan(p.y, p.x);
		float spikes = pow(abs(cos(ang * 2.0)), 10.0) * max(0.0, 1.0 - r);
		a = exp(-r * r * 9.0) + spikes * 0.9;
	} else {
		// Side streak along the barrel: wide and hot at the muzzle, tapering to a point.
		float d = abs(UV.x * 2.0 - 1.0);
		float w = mix(0.95, 0.08, UV.y);
		a = smoothstep(w, 0.0, d) * pow(max(1.0 - UV.y, 0.0), 0.8); // max(): pow(<0) is NaN -> white bloom blotch
		a += exp(-d * d * 30.0) * (1.0 - UV.y) * 0.6;
	}
	ALBEDO = col.rgb * energy * a;
}
)";

const char *TRACER_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled;
uniform vec4 col : source_color = vec4(1.0, 0.906, 0.639, 1.0);
uniform float energy = 12.0;
varying float along;
void vertex() { along = clamp(0.5 - VERTEX.z, 0.0, 1.0); } // 1 at the head (local -Z), 0 at the tail
void fragment() { ALBEDO = col.rgb * energy * (0.08 + 0.92 * along * along); }
)";

// Cone along local +Y (CylinderMesh: narrow end at the lamp, rotated so +Y points down the beam).
const char *BEAM_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled;
uniform vec4 col : source_color = vec4(1.0, 0.706, 0.353, 1.0);
uniform float energy = 0.55;
uniform float height = 28.0;
uniform sampler2D depth_tex : hint_depth_texture, filter_nearest;
varying float along;
void vertex() { along = clamp(VERTEX.y / height + 0.5, 0.0, 1.0); } // 0 at the lamp (bottom), 1 at the far end
void fragment() {
	float edge = pow(abs(dot(normalize(NORMAL), normalize(VIEW))), 1.6);
	// max(): pow() of a negative base is NaN, which bloom smears into a white arc at the cone end.
	float fall = pow(max(1.0 - along, 0.0), 1.8) * smoothstep(0.0, 0.04, along);
	// Soft fade where the cone cuts into the ground/walls (no hard polygon edge).
	float d = texture(depth_tex, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(SCREEN_UV, d) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, d);
#endif
	vec4 vpos = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
	float soft = clamp((VERTEX.z - vpos.z / vpos.w) / 2.0, 0.0, 1.0);
	ALBEDO = col.rgb * energy * edge * fall * soft;
}
)";

Ref<ShaderMaterial> shader_mat(const char *code) {
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(String(code));
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	return m;
}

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

// Low-poly walker, ~1.78 m, feet at y = 0, facing -Z, hunched with arms reaching forward.
Ref<ArrayMesh> make_walker_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const Color shirt(1, 1, 1), pants(0.62f, 0.62f, 0.66f), skin(1, 1, 1);
	const Vector2 TRUNK(0, 0), SKIN(0, 1);
	for (int side = 0; side < 2; ++side) {
		const float sx = side == 0 ? -0.11f : 0.11f;
		const Vector2 part(side == 0 ? 1.0f : 2.0f, 0.0f);
		mb.block(Vector3(sx, 0.06f, 0.02f), Vector2(0.065f, 0.075f), Vector2(0.09f, 0.10f), 0.86f, Vector3(sx * 0.1f, 0, -0.02f), pants, part); // leg
		mb.block(Vector3(sx, 0.0f, -0.05f), Vector2(0.06f, 0.13f), Vector2(0.06f, 0.11f), 0.08f, Vector3(), pants * 0.6f, part); // boot
	}
	mb.block(Vector3(0, 0.84f, 0.0f), Vector2(0.18f, 0.11f), Vector2(0.19f, 0.12f), 0.2f, Vector3(0, 0, -0.01f), pants, TRUNK); // hips
	mb.block(Vector3(0, 1.02f, -0.01f), Vector2(0.18f, 0.11f), Vector2(0.23f, 0.13f), 0.48f, Vector3(0, 0, -0.12f), shirt, TRUNK); // hunched torso
	mb.block(Vector3(0, 1.5f, -0.2f), Vector2(0.095f, 0.11f), Vector2(0.085f, 0.1f), 0.24f, Vector3(0.02f, 0, -0.03f), skin, SKIN, false); // head, thrust forward
	for (int side = 0; side < 2; ++side) {
		const float sx = side == 0 ? -0.25f : 0.25f;
		const Vector2 part(side == 0 ? 3.0f : 4.0f, 0.0f);
		const Vector3 sh(sx, 1.42f, -0.08f);
		const Vector3 hand(sx * 0.85f, 1.28f, -0.66f);
		const Vector3 elbow = (sh + hand) * 0.5f;
		const Vector2 fore(part.x + 0.2f, 0.0f); // forearm + hand: UV.x = 3.2 / 4.2 (walker shader)
		mb.limb(sh, elbow, 0.06f, 0.0525f, shirt, part); // arm reaching forward, in two pieces so
		mb.limb(elbow, hand, 0.0525f, 0.045f, shirt, fore); // a gunner's elbows can bend
		mb.limb(hand, hand + (hand - sh).normalized() * 0.13f, 0.045f, 0.035f, skin, Vector2(fore.x, 1.0f)); // hand
	}
	return mb.build(mat);
}

// Muzzle flash: two crossed streak quads along -Z plus one star quad facing forward.
// COLOR.r = 1 marks the star (the shader draws the shape). Origin at the muzzle.
Ref<ArrayMesh> make_flash_mesh(const Ref<Material> &mat) {
	PackedVector3Array v;
	PackedColorArray c;
	PackedVector2Array uv;
	auto quad = [&](const Vector3 &a, const Vector3 &b, const Vector3 &cc, const Vector3 &d, float star) {
		const Vector3 p[6] = { a, b, cc, a, cc, d };
		const Vector2 t[6] = { Vector2(0, 0), Vector2(1, 0), Vector2(1, 1), Vector2(0, 0), Vector2(1, 1), Vector2(0, 1) };
		for (int i = 0; i < 6; ++i) {
			v.push_back(p[i]);
			c.push_back(Color(star, 0, 0, 1));
			uv.push_back(t[i]);
		}
	};
	const float w = 0.26f, L = 0.95f;
	quad(Vector3(-w, 0, 0), Vector3(w, 0, 0), Vector3(w, 0, -L), Vector3(-w, 0, -L), 0.0f);
	quad(Vector3(0, -w, 0), Vector3(0, w, 0), Vector3(0, w, -L), Vector3(0, -w, -L), 0.0f);
	const float s = 0.42f;
	quad(Vector3(-s, -s, -0.05f), Vector3(s, -s, -0.05f), Vector3(s, s, -0.05f), Vector3(-s, s, -0.05f), 1.0f);
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = v;
	arrays[Mesh::ARRAY_COLOR] = c;
	arrays[Mesh::ARRAY_TEX_UV] = uv;
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	m->surface_set_material(0, mat);
	return m;
}

// Searchlight beam cone: visible length and half angle (matches the SpotLight3D).
constexpr float BEAM_LENGTH = 28.0f; // BEAM_SHADER `height` must match
constexpr float BEAM_HALF_ANGLE = 10.0f; // degrees

// Pole lamps lit at the same time (each is an OmniLight3D; see make_visual).
constexpr int POLE_LAMPS_MAX = 16;

const AABB MAP_AABB(Vector3(-10, -20, -10), Vector3(dp::MAP_W *dp::CELL + 20, 80, dp::MAP_H *dp::CELL + 20));

} // namespace

// ---------------------------------------------------------------- MMBatch

void MMBatch::init(Node3D *parent, const Ref<Mesh> &mesh, bool use_colors, bool cast_shadows, int reserve, bool per_frame,
		bool use_custom) {
	colors = use_colors;
	custom = use_custom;
	capacity = 0;
	count = 0;
	visible = -1;
	cur = 0;
	double_buffer = per_frame;
	bufs[0] = PackedFloat32Array();
	bufs[1] = PackedFloat32Array();
	mm.instantiate();
	mm->set_transform_format(MultiMesh::TRANSFORM_3D);
	mm->set_use_colors(use_colors);
	mm->set_use_custom_data(use_custom);
	mm->set_mesh(mesh);
	inst = memnew(MultiMeshInstance3D);
	inst->set_multimesh(mm);
	inst->set_custom_aabb(MAP_AABB);
	inst->set_cast_shadows_setting(cast_shadows ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	parent->add_child(inst);
	if (reserve > 0) {
		begin(reserve);
		count = 0;
	}
}

float *MMBatch::begin(int n) {
	if (double_buffer) {
		cur ^= 1;
	}
	PackedFloat32Array &buf = bufs[cur];
	if (n > capacity) {
		capacity = std::max(std::max(n, capacity * 2), 64);
		mm->set_instance_count(capacity);
		visible = -1;
	}
	const int64_t size = static_cast<int64_t>(capacity) * stride();
	if (buf.size() != size) {
		buf.resize(size); // only after growth (or the first use of the second buffer)
	}
	count = n;
	return buf.ptrw();
}

void MMBatch::end() {
	if (capacity == 0) {
		return;
	}
	mm->set_buffer(bufs[cur]);
	if (visible != count) {
		mm->set_visible_instance_count(count);
		visible = count;
	}
}

void MMBatch::set_custom(int index, const Color &c) {
	if (!custom || index < 0 || index >= count) {
		return;
	}
	mm->set_instance_custom_data(index, c);
	float *p = bufs[cur].ptrw() + static_cast<int64_t>(index) * stride() + 12 + (colors ? 4 : 0);
	p[0] = c.r;
	p[1] = c.g;
	p[2] = c.b;
	p[3] = c.a;
}

void MMBatch::set_color(int index, const Color &c) {
	if (!colors || index < 0 || index >= count) {
		return;
	}
	mm->set_instance_color(index, c);
	float *p = bufs[cur].ptrw() + static_cast<int64_t>(index) * stride();
	p[12] = c.r;
	p[13] = c.g;
	p[14] = c.b;
	p[15] = c.a;
}

// ---------------------------------------------------------------- setup

void DPWorld::setup_environment() {
	if (sun_) {
		return;
	}
	sun_ = memnew(DirectionalLight3D);
	sun_->set_name("Sun");
	sun_->set_shadow(true);
	// Soft, stable sun shadows: 4 blended PSSM splits over the play distance, a little angular size
	// (PCSS penumbra in Forward+) and blur, so edges stop stair-stepping by day.
	sun_->set_shadow_mode(DirectionalLight3D::SHADOW_PARALLEL_4_SPLITS);
	sun_->set_blend_splits(true);
	sun_->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, 130.0f);
	sun_->set_param(Light3D::PARAM_SHADOW_SPLIT_1_OFFSET, 0.06f);
	sun_->set_param(Light3D::PARAM_SHADOW_SPLIT_2_OFFSET, 0.16f);
	sun_->set_param(Light3D::PARAM_SHADOW_SPLIT_3_OFFSET, 0.4f);
	sun_->set_param(Light3D::PARAM_SIZE, 0.6f);
	sun_->set_param(Light3D::PARAM_SHADOW_BLUR, 1.6f);
	sun_->set_param(Light3D::PARAM_SHADOW_NORMAL_BIAS, 1.4f);
	add_child(sun_);

	env_.instantiate();
	env_->set_background(Environment::BG_COLOR);
	env_->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	// AgX keeps the warm sodium/fire highlights from clipping and holds contrast by day.
	env_->set_tonemapper(Environment::TONE_MAPPER_AGX);
	env_->set_tonemap_exposure(1.0f);
	env_->set_glow_enabled(true);
	env_->set_glow_intensity(0.6f);
	env_->set_glow_hdr_bleed_threshold(1.2f);
	env_->set_ssao_enabled(true);
	env_->set_ssao_intensity(1.6f);
	env_->set_fog_enabled(true);
	env_->set_fog_density(0.0016f);
	env_->set_fog_sky_affect(0.0f);
	// Slight lift in saturation/contrast: grimy, not washed out. (Ignored by the Compatibility renderer.)
	env_->set_adjustment_enabled(true);
	env_->set_adjustment_contrast(1.08f);
	env_->set_adjustment_saturation(1.05f);
	world_env_ = memnew(WorldEnvironment);
	world_env_->set_name("Environment");
	world_env_->set_environment(env_);
	add_child(world_env_);
}

void DPWorld::build_materials() {
	if (m_vcol_.is_valid()) {
		return;
	}
	m_vcol_ = make_mat(Color(1, 1, 1), 0.95f);
	m_vcol_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_olive_ = make_mat(hex(0x4A4F33), 0.8f);
	m_dark_metal_ = make_mat(hex(0x2A2C2A), 0.55f, 0.6f);
	m_sandbag_ = make_mat(hex(0x7A6E52), 1.0f);
	m_concrete_ = make_mat(hex(0x6E6C66), 0.95f);
	m_wood_ = make_mat(hex(0x4A3A2A), 0.95f);
	m_wire_ = make_mat(hex(0x3A3B38), 0.5f, 0.7f);
	m_cable_ = make_mat(hex(0x161616), 0.6f);
	m_steel_ = make_mat(hex(0x3E4440), 0.5f, 0.55f);
	// Muzzle flash: crossed additive quads, shapes drawn in the shader (see make_flash_mesh).
	m_flash_ = shader_mat(FLASH_SHADER);
	m_flash_->set_shader_parameter("col", C_MUZZLE);
	m_flash_->set_shader_parameter("energy", 7.0f);
	// Tracers: hot head fading to a tail, additive, #FFE7A3.
	m_tracer_ = shader_mat(TRACER_SHADER);
	m_tracer_->set_shader_parameter("col", C_MUZZLE);
	m_tracer_->set_shader_parameter("energy", 6.0f);
	// Searchlight: soft additive cone so the beam reads in the night air.
	m_beam_ = shader_mat(BEAM_SHADER);
	m_beam_->set_shader_parameter("col", C_SODIUM);
	m_beam_->set_shader_parameter("energy", 0.55f);
	m_smoke_ = make_mat(Color(1, 1, 1, 1), 1.0f);
	m_smoke_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	m_smoke_->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, make_puff_texture());
	m_smoke_->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	m_smoke_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_DISABLE_FOG, true); // fog lit it up grey; diesel soot stays black
	m_smoke_->set_billboard_mode(BaseMaterial3D::BILLBOARD_PARTICLES);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true);
	// Walkers: humanoid mesh animated in the vertex shader (walk phase per instance), clothes from
	// the instance colour, a faint cold self-light and rim at night for readable silhouettes.
	m_zombie_ = shader_mat(WALKER_SHADER);
	m_zombie_->set_shader_parameter("night", 0.0f);
	m_zombie_->set_shader_parameter("night_tint", hex(0x8FA0B8));
	// Survivors: same humanoid mesh and shader, upright pose and living skin.
	m_survivor_ = shader_mat(WALKER_SHADER);
	m_survivor_->set_shader_parameter("night", 0.0f);
	m_survivor_->set_shader_parameter("night_tint", hex(0xFFD9A0));
	m_survivor_->set_shader_parameter("upright", 1.0f);
	// Step 3a building materials (house-style palette).
	m_canvas_ = make_mat(hex(0x4A563C), 1.0f); // tent canvas
	m_soil_ = make_mat(hex(0x4A3826), 1.0f); // tilled soil
	m_tin_ = make_mat(hex(0x5F6A6E), 0.6f, 0.4f); // corrugated warehouse sheet
	m_white_ = make_mat(hex(0xC9C6BC), 0.7f); // windmill blades, tank
	m_red_light_ = make_mat(hex(0xFF3B2F), 0.4f);
	m_red_light_->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m_red_light_->set_emission(hex(0xFF3B2F));
	m_red_light_->set_emission_energy_multiplier(3.0f);
	// Warm lamp light through canvas / a lantern bulb (research tent at night).
	m_lamp_glow_ = make_mat(hex(0xFFC27A), 0.8f);
	m_lamp_glow_->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m_lamp_glow_->set_emission(C_SODIUM);
	m_lamp_glow_->set_emission_energy_multiplier(2.6f);
}

void DPWorld::build_static_world() {
	if (content_) {
		remove_child(content_);
		content_->queue_free();
	}
	content_ = memnew(Node3D);
	content_->set_name("Content");
	add_child(content_);
	visuals_.clear();

	build_terrain_mesh();
	build_water_mesh();
	build_houses();

	Ref<Material> vcol = m_vcol_;
	Ref<CylinderMesh> crown = cylinder(0.0f, 1.3f, 3.6f, vcol, 7);
	Ref<CylinderMesh> trunk = cylinder(0.11f, 0.16f, 1.4f, m_wood_, 5);
	tree_crowns_.init(content_, crown, true);
	tree_trunks_.init(content_, trunk, false);

	if (wall_meshes_[1].node.is_null()) {
		walls::build(wall_meshes_, scaffold_meshes_);
	}
	// Visible wall meshes cast no shadow; low-poly inset proxies do (walls::TierMeshes). The
	// upgrade scaffolds (pipes, tape, netting) cast none at all.
	auto init_shadow = [&](MMBatch &b, const Ref<ArrayMesh> &m) {
		b = MMBatch();
		if (m.is_valid()) {
			b.init(content_, m, true, true, 0, false, true);
			b.inst->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY);
		}
	};
	for (int t = 1; t <= WALL_TIER_COUNT; ++t) {
		for (int v = 0; v < 2; ++v) {
			wall_seg_[t][v].init(content_, wall_meshes_[t].seg[v], true, false, 0, false, true);
			init_shadow(wall_seg_sh_[t][v], wall_meshes_[t].shadow_seg[v]);
		}
		wall_node_[t].init(content_, wall_meshes_[t].node, true, false, 0, false, true);
		init_shadow(wall_node_sh_[t], wall_meshes_[t].shadow_node);
	}
	for (int i = 0; i < SCAFFOLD_SIZES; ++i) {
		scaffold_[i].init(content_, scaffold_meshes_[i], true, false, 0, false, true);
	}
	seen_upgrades_ = ~0ull;
	Ref<BoxMesh> chunk = box(Vector3(0.7f, 0.25f, 0.5f), vcol);
	rubble_.init(content_, chunk, true, false);

	lines_.init(content_, box(Vector3(0.035f, 0.035f, 1.0f), m_cable_), false, false);
	tracers_mm_.init(content_, box(Vector3(0.09f, 0.09f, 1.0f), m_tracer_), false, false);

	if (walker_mesh_.is_null()) {
		walker_mesh_ = make_walker_mesh(m_zombie_);
		flash_mesh_ = make_flash_mesh(m_flash_);
		beam_mesh_ = cylinder(BEAM_LENGTH * std::tan(BEAM_HALF_ANGLE * dp::DEG), 0.16f, BEAM_LENGTH, m_beam_, 16);
		beam_mesh_->set_cap_top(false);
		beam_mesh_->set_cap_bottom(false);
	}
	// No shadows from walkers: 2,000 of them doubled the primitive count for little visual gain
	// under a high camera; the night key light is too soft to sell them anyway.
	zombies_.init(content_, walker_mesh_, true, false, 2048, true, true); // GDD target: 2,000 visible
	survivors_mm_.init(content_, walker_mesh_, true, true, 64, true, true);
	survivors_mm_.inst->set_material_override(m_survivor_);
	walk_prev_.clear();
	walk_rate_.clear();
	tracers_mm_.double_buffer = true;
	build_bodies(); // step 3c placeholders (end of file)
	build_supply_heli();
}

void DPWorld::build_terrain_mesh() {
	const dp::TerrainMap &t = game_.terrain;
	const int W = t.w, H = t.h;
	const int vw = W + 1;
	PackedVector3Array verts, normals;
	PackedColorArray colors;
	PackedInt32Array idx;
	verts.resize(static_cast<int64_t>(vw) * (H + 1));
	normals.resize(verts.size());
	colors.resize(verts.size());
	idx.resize(static_cast<int64_t>(W) * H * 6);
	Vector3 *vp = verts.ptrw();
	Vector3 *np = normals.ptrw();
	Color *cp = colors.ptrw();
	int32_t *ip = idx.ptrw();
	auto hc = [&](int x, int y) {
		x = std::clamp(x, 0, W);
		y = std::clamp(y, 0, H);
		return t.corner(x, y);
	};
	for (int y = 0; y <= H; ++y) {
		for (int x = 0; x <= W; ++x) {
			const int i = y * vw + x;
			vp[i] = Vector3(static_cast<float>(x) * dp::CELL, t.corner(x, y), static_cast<float>(y) * dp::CELL);
			np[i] = Vector3(hc(x - 1, y) - hc(x + 1, y), 2.0f * dp::CELL, hc(x, y - 1) - hc(x, y + 1)).normalized();
			// Average the (up to) 4 cells touching this corner.
			Color c(0, 0, 0, 0);
			float n = 0.0f;
			for (int oy = -1; oy <= 0; ++oy) {
				for (int ox = -1; ox <= 0; ++ox) {
					if (t.in_bounds(x + ox, y + oy)) {
						c += terrain_color(t.at(x + ox, y + oy));
						n += 1.0f;
					}
				}
			}
			c = c / n;
			const float j = 0.9f + 0.2f * hash01(static_cast<uint32_t>(i) * 2654435761u + static_cast<uint32_t>(game_.seed));
			// Darker in valleys, a bit lighter on hill tops.
			const float hshade = std::clamp(0.9f + t.corner(x, y) * 0.025f, 0.75f, 1.12f);
			cp[i] = Color(c.r * j * hshade, c.g * j * hshade, c.b * j * hshade, 1.0f);
		}
	}
	int k = 0;
	for (int y = 0; y < H; ++y) {
		for (int x = 0; x < W; ++x) {
			const int a = y * vw + x, b = a + 1, c = a + vw, d = c + 1;
			ip[k++] = a;
			ip[k++] = b;
			ip[k++] = d;
			ip[k++] = a;
			ip[k++] = d;
			ip[k++] = c;
		}
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_COLOR] = colors;
	arrays[Mesh::ARRAY_INDEX] = idx;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	Ref<StandardMaterial3D> mat = m_vcol_->duplicate();
	mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED); // winding-agnostic
	mesh->surface_set_material(0, mat);
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name("Terrain");
	mi->set_mesh(mesh);
	content_->add_child(mi);

	// Dark skirt beyond the map edge, a little below the lowest terrain, so the camera never shows
	// the empty background (grey void by day) at the map border.
	float lo = 1e9f;
	for (int y = 0; y <= H; ++y) {
		for (int x = 0; x <= W; ++x) {
			lo = std::min(lo, t.corner(x, y));
		}
	}
	Ref<PlaneMesh> skirt;
	skirt.instantiate();
	const float ext = 1400.0f;
	skirt->set_size(Vector2(static_cast<float>(W) * dp::CELL + ext, static_cast<float>(H) * dp::CELL + ext));
	Ref<StandardMaterial3D> sm = make_mat(Color(C_FOREST_FLOOR.r * 0.55f, C_FOREST_FLOOR.g * 0.55f, C_FOREST_FLOOR.b * 0.55f), 1.0f);
	skirt->set_material(sm);
	MeshInstance3D *sk = memnew(MeshInstance3D);
	sk->set_name("Skirt");
	sk->set_mesh(skirt);
	sk->set_position(Vector3(static_cast<float>(W) * dp::CELL * 0.5f, lo - 0.35f, static_cast<float>(H) * dp::CELL * 0.5f));
	sk->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	content_->add_child(sk);
}

void DPWorld::build_water_mesh() {
	const dp::TerrainMap &t = game_.terrain;
	PackedVector3Array verts, normals;
	const float wl = t.water_level;
	for (int y = 0; y < t.h; ++y) {
		for (int x = 0; x < t.w; ++x) {
			const float lo = std::min(std::min(t.corner(x, y), t.corner(x + 1, y)), std::min(t.corner(x, y + 1), t.corner(x + 1, y + 1)));
			if (lo >= wl) {
				continue;
			}
			const float x0 = static_cast<float>(x) * dp::CELL, x1 = x0 + dp::CELL;
			const float z0 = static_cast<float>(y) * dp::CELL, z1 = z0 + dp::CELL;
			const Vector3 a(x0, wl, z0), b(x1, wl, z0), c(x0, wl, z1), d(x1, wl, z1);
			verts.push_back(a);
			verts.push_back(b);
			verts.push_back(d);
			verts.push_back(a);
			verts.push_back(d);
			verts.push_back(c);
			for (int i = 0; i < 6; ++i) {
				normals.push_back(Vector3(0, 1, 0));
			}
		}
	}
	if (verts.is_empty()) {
		return;
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	Ref<StandardMaterial3D> mat = make_mat(hex(0x23353A, 0.82f), 0.12f, 0.2f);
	mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
	mesh->surface_set_material(0, mat);
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name("Water");
	mi->set_mesh(mesh);
	mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	content_->add_child(mi);
}

void DPWorld::build_houses() {
	static const uint32_t WALLS[4] = { 0x8A8172, 0x6F6A60, 0x7D5E4B, 0x5E6258 };
	static const uint32_t ROOFS[3] = { 0x5A2E26, 0x3B3C3E, 0x4A3B30 };
	Ref<StandardMaterial3D> wm[4], rm[3];
	for (int i = 0; i < 4; ++i) {
		wm[i] = make_mat(hex(WALLS[i]), 0.95f);
	}
	for (int i = 0; i < 3; ++i) {
		rm[i] = make_mat(hex(ROOFS[i]), 0.85f);
	}
	Ref<StandardMaterial3D> window = make_mat(hex(0x15181A), 0.3f, 0.3f);
	for (const dp::House &h : game_.terrain.houses) {
		const float wx = static_cast<float>(h.w) * dp::CELL, wz = static_cast<float>(h.h) * dp::CELL;
		const float cx = static_cast<float>(h.x) * dp::CELL + wx * 0.5f, cz = static_cast<float>(h.y) * dp::CELL + wz * 0.5f;
		const float gy = game_.terrain.corner(h.x, h.y);
		Node3D *root = memnew(Node3D);
		root->set_position(Vector3(cx, gy, cz));
		content_->add_child(root);
		const float wall_h = 2.8f;
		add_mesh(root, box(Vector3(wx - 0.4f, wall_h, wz - 0.4f), wm[h.color_seed % 4]), Vector3(0, wall_h * 0.5f, 0));
		Ref<PrismMesh> roof;
		roof.instantiate();
		roof->set_size(Vector3(wx, h.roof_height, wz));
		roof->set_material(rm[(h.color_seed >> 8) % 3]);
		add_mesh(root, roof, Vector3(0, wall_h + h.roof_height * 0.5f, 0));
		// Dark windows on the long sides.
		const int nwin = std::max(1, h.h - 1);
		for (int i = 0; i < nwin; ++i) {
			const float z = -wz * 0.5f + 0.2f + (static_cast<float>(i) + 0.5f) * (wz - 0.4f) / static_cast<float>(nwin);
			add_mesh(root, box(Vector3(0.05f, 0.8f, 0.7f), window), Vector3(wx * 0.5f - 0.18f, 1.6f, z));
			add_mesh(root, box(Vector3(0.05f, 0.8f, 0.7f), window), Vector3(-wx * 0.5f + 0.18f, 1.6f, z));
		}
	}
}

// ---------------------------------------------------------------- dynamic rebuilds

void DPWorld::rebuild_trees() {
	const std::vector<dp::Tree> &trees = game_.terrain.trees;
	int n = 0;
	for (const dp::Tree &t : trees) {
		n += t.alive ? 1 : 0;
	}
	float *cp = tree_crowns_.begin(n);
	float *tp = tree_trunks_.begin(n);
	int i = 0;
	for (size_t k = 0; k < trees.size(); ++k) {
		const dp::Tree &t = trees[k];
		if (!t.alive) {
			continue;
		}
		const float g = ground(t.x, t.y);
		const float yaw = hash01(static_cast<uint32_t>(k) * 7919u) * 6.283f;
		const float s = t.scale;
		put_yaw(cp + i * 16, yaw, Vector3(s, s, s), Vector3(t.x, g + 1.0f * s + 1.8f * s, t.y));
		const float shade = 0.75f + 0.5f * hash01(static_cast<uint32_t>(k) * 104729u);
		put_color(cp + i * 16, Color(0.13f * shade, 0.20f * shade, 0.11f * shade, 1.0f));
		put_yaw(tp + i * 12, yaw, Vector3(s, s, s), Vector3(t.x, g + 0.7f * s, t.y));
		++i;
	}
	tree_crowns_.end();
	tree_trunks_.end();
}

namespace {
// Wall damage is quantised so a wall under attack is rewritten a few dozen times over its life,
// not every frame. The wall shader tints by it and switches damage states at 75/50/25 % HP.
constexpr int WALL_SHADES = 32;
int wall_shade(const dp::Structure &s) {
	const float dmg = 1.0f - std::clamp(s.hp / s.max_hp, 0.0f, 1.0f);
	return static_cast<int>(std::lround(dmg * static_cast<float>(WALL_SHADES)));
}
float shade_damage(int shade) { return static_cast<float>(shade) / static_cast<float>(WALL_SHADES); }
int clamp_tier(int t) { return t < 1 ? 1 : (t > 7 ? 7 : t); }
} // namespace

// Full rebuild of wall geometry: only when structures are added/removed or a wall changes tier
// (walls_tier_version, finished upgrades). Damage goes through update_wall_colors(), which only
// rewrites the custom data of walls whose damage level changed.
//
// Each wall cell is drawn as half-links from its centre towards every wall-ish neighbour (8
// directions; a diagonal is skipped when an orthogonal pair already closes the corner) plus a
// post / column at the centre. Each tier has its own meshes (dp_walls.cpp). Half-links are turned
// so their local +X faces the command post: walkways and scaffolds end up on the inside.
void DPWorld::rebuild_walls() {
	++stat_wall_rebuilds_;
	wall_panel_ranges_.clear();
	// Instance layout: transform, colour (white; the Compatibility renderer misreads custom data
	// without a colour slot), custom (see walls::build).
	struct Inst {
		Vector3 o;
		float yaw;
		float shear; // basis Z's Y component: the half-link follows the ground slope
		float c[4];
	};
	static thread_local std::vector<Inst> segs[WALL_TIER_COUNT + 1][2], nodes[WALL_TIER_COUNT + 1];
	for (int t = 0; t <= WALL_TIER_COUNT; ++t) {
		segs[t][0].clear();
		segs[t][1].clear();
		nodes[t].clear();
	}
	auto is_wallish = [&](int x, int y) {
		const dp::Structure *s = game_.structure_at({ x, y });
		return s && (s->kind == dp::Kind::Wall || s->kind == dp::Kind::Gate || (s->kind == dp::Kind::MgNest && s->on_wall));
	};
	auto draws_wall = [](const dp::Structure &s) { return s.kind == dp::Kind::Wall || (s.kind == dp::Kind::MgNest && s.on_wall); };
	const dp::CellPos cp = game_.command_post_cell();
	const float cpx = (static_cast<float>(cp.x) + 1.0f) * dp::CELL, cpy = (static_cast<float>(cp.y) + 1.0f) * dp::CELL;
	// Local +X of put_yaw(yaw) in plan is (cos yaw, -sin yaw); flip by PI to face (ix, iy).
	auto inward_yaw = [](float yaw, float ix, float iy, bool &flipped) {
		flipped = std::cos(yaw) * ix - std::sin(yaw) * iy < 0.0f;
		return flipped ? yaw + dp::PI : yaw;
	};
	static const int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static const int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	static const int OPP[8] = { 1, 0, 3, 2, 7, 6, 5, 4 };
	// Links of a wall cell: bit k = half-link towards direction k. A diagonal is skipped when an
	// orthogonal pair already closes the corner; a lone cell gets a short east-west piece.
	auto links_of = [&](int x, int y) {
		int m = 0;
		for (int k = 0; k < 8; ++k) {
			if (!is_wallish(x + DX[k], y + DY[k])) {
				continue;
			}
			if (k >= 4 && (is_wallish(x + DX[k], y) || is_wallish(x, y + DY[k]))) {
				continue;
			}
			m |= 1 << k;
		}
		return m ? m : 3;
	};
	// Per link: yaw (walkway side towards the command post), its walkway-side unit vector and the
	// corner mitre k = cot(theta / 2), theta = angle from this link to the next link of the same
	// cell turning towards the walkway side (no other link: k = 0).
	struct LinkInfo {
		float yaw = 0.0f, bx = 0.0f, by = 0.0f, k = 0.0f;
		bool flipped = false;
	};
	auto link_info = [&](int x, int y, int mask, int k) {
		LinkInfo li;
		const dp::Vec2 c = dp::cell_center(x, y);
		const float hx = static_cast<float>(DX[k]) * dp::CELL * 0.5f, hy = static_cast<float>(DY[k]) * dp::CELL * 0.5f;
		li.yaw = inward_yaw(dp::yaw_of(hx, hy), cpx - (c.x + hx * 0.5f), cpy - (c.y + hy * 0.5f), li.flipped);
		li.bx = std::cos(li.yaw);
		li.by = -std::sin(li.yaw);
		const float ul = std::sqrt(static_cast<float>(DX[k] * DX[k] + DY[k] * DY[k]));
		const float ux = static_cast<float>(DX[k]) / ul, uy = static_cast<float>(DY[k]) / ul;
		const float sense = ux * li.by - uy * li.bx >= 0.0f ? 1.0f : -1.0f;
		float theta = 10.0f;
		for (int j = 0; j < 8; ++j) {
			if (j == k || !(mask & (1 << j))) {
				continue;
			}
			const float ol = std::sqrt(static_cast<float>(DX[j] * DX[j] + DY[j] * DY[j]));
			const float ox = static_cast<float>(DX[j]) / ol, oy = static_cast<float>(DY[j]) / ol;
			float ang = std::atan2(ux * oy - uy * ox, ux * ox + uy * oy) * sense;
			if (ang <= 1e-4f) {
				ang += 2.0f * dp::PI;
			}
			theta = std::min(theta, ang);
		}
		li.k = theta > 7.0f ? 0.0f : std::cos(theta * 0.5f) / std::sin(theta * 0.5f);
		return li;
	};
	// Masks and link infos per wall structure, computed once (each is also read by neighbours).
	static thread_local std::vector<int> mask_cache;
	static thread_local std::vector<std::array<LinkInfo, 8>> info_cache;
	mask_cache.assign(game_.structures.size(), -1);
	info_cache.resize(game_.structures.size());
	auto cached = [&](size_t si) {
		if (mask_cache[si] < 0) {
			const dp::Structure &cs = game_.structures[si];
			const int m = links_of(cs.x, cs.y);
			mask_cache[si] = m;
			for (int k = 0; k < 8; ++k) {
				if (m & (1 << k)) {
					info_cache[si][static_cast<size_t>(k)] = link_info(cs.x, cs.y, m, k);
				}
			}
		}
		return mask_cache[si];
	};
	for (size_t si = 0; si < game_.structures.size(); ++si) {
		const dp::Structure &s = game_.structures[si];
		if (!draws_wall(s)) {
			continue; // a wall-mounted MG keeps drawing its wall underneath
		}
		const dp::Vec2 c = dp::cell_center(s.x, s.y);
		const float hc = ground(c.x, c.y);
		WallPanels range;
		range.structure = static_cast<int>(si);
		range.tier = clamp_tier(s.tier);
		range.shade = wall_shade(s);
		range.seed = hash01(static_cast<uint32_t>(s.x * 73856093) ^ static_cast<uint32_t>(s.y * 19349663));
		const int t = range.tier;
		const float dmg = shade_damage(range.shade);
		range.first[0] = static_cast<int>(segs[t][0].size());
		range.first[1] = static_cast<int>(segs[t][1].size());
		float node_yaw = 0.0f;
		bool have_node_yaw = false;
		const int mask = cached(si);
		for (int k = 0; k < 8; ++k) {
			if (!(mask & (1 << k))) {
				continue;
			}
			const bool diag = k >= 4;
			const float hx = static_cast<float>(DX[k]) * dp::CELL * 0.5f, hy = static_cast<float>(DY[k]) * dp::CELL * 0.5f;
			const float d = std::sqrt(hx * hx + hy * hy);
			const LinkInfo &li = info_cache[si][static_cast<size_t>(k)];
			// The neighbour's corner (one link further on) can reach into this link when its
			// walkway is wider than a half cell: its mitre in this link's frame.
			float kn = 0.0f;
			const dp::Structure *ns = game_.structure_at({ s.x + DX[k], s.y + DY[k] });
			if (ns && draws_wall(*ns)) {
				const size_t ni = static_cast<size_t>(ns - game_.structures.data());
				if (cached(ni) & (1 << OPP[k])) {
					const LinkInfo &nl = info_cache[ni][static_cast<size_t>(OPP[k])];
					kn = nl.bx * li.bx + nl.by * li.by >= 0.0f ? nl.k : -nl.k;
				}
			}
			const float he = ground(c.x + hx, c.y + hy);
			const float bz = li.flipped ? 1.0f : -1.0f; // local -Z points at the cell edge unless flipped
			Inst in;
			in.o = Vector3(c.x + hx * 0.5f, (hc + he) * 0.5f, c.y + hy * 0.5f);
			in.yaw = li.yaw;
			in.shear = (he - hc) * bz / d;
			in.c[0] = dmg;
			in.c[1] = range.seed;
			in.c[2] = bz * d;
			in.c[3] = walls::encode_mitre(li.k, kn);
			segs[t][diag ? 1 : 0].push_back(in);
			if (!have_node_yaw && !diag) {
				node_yaw = li.yaw;
				have_node_yaw = true;
			}
		}
		if (!have_node_yaw) {
			bool f = false;
			node_yaw = inward_yaw(dp::PI * 0.25f, cpx - c.x, cpy - c.y, f);
		}
		range.count[0] = static_cast<int>(segs[t][0].size()) - range.first[0];
		range.count[1] = static_cast<int>(segs[t][1].size()) - range.first[1];
		range.node = static_cast<int>(nodes[t].size());
		Inst nd;
		nd.o = Vector3(c.x, hc, c.y);
		nd.yaw = node_yaw;
		nd.shear = 0.0f;
		nd.c[0] = dmg;
		nd.c[1] = range.seed;
		nd.c[2] = 0.0f;
		nd.c[3] = 0.0f;
		nodes[t].push_back(nd);
		wall_panel_ranges_.push_back(range);
	}
	auto tris = [](const Ref<ArrayMesh> &m) {
		int64_t n = 0;
		if (m.is_valid()) {
			for (int i = 0; i < m->get_surface_count(); ++i) {
				n += m->surface_get_array_len(i) / 3;
			}
		}
		return n;
	};
	stat_wall_tris_ = 0;
	stat_wall_shadow_tris_ = 0;
	auto write = [&](MMBatch &b, MMBatch &sh, const std::vector<Inst> &v) {
		float *p = b.begin(static_cast<int>(v.size()));
		const int st = b.stride();
		for (size_t i = 0; i < v.size(); ++i) {
			float *q = p + static_cast<int64_t>(i) * st;
			put_yaw(q, v[i].yaw, Vector3(1, 1, 1), v[i].o);
			q[6] = v[i].shear;
			put_color(q, Color(1, 1, 1, 1));
			q[16] = v[i].c[0];
			q[17] = v[i].c[1];
			q[18] = v[i].c[2];
			q[19] = v[i].c[3];
		}
		b.end();
		stat_wall_tris_ += tris(b.mm->get_mesh()) * static_cast<int64_t>(v.size());
		if (sh.mm.is_valid()) {
			float *ps = sh.begin(static_cast<int>(v.size()));
			std::copy(p, p + static_cast<int64_t>(v.size()) * st, ps);
			sh.end();
			stat_wall_shadow_tris_ += tris(sh.mm->get_mesh()) * static_cast<int64_t>(v.size());
		}
	};
	for (int t = 1; t <= WALL_TIER_COUNT; ++t) {
		write(wall_seg_[t][0], wall_seg_sh_[t][0], segs[t][0]);
		write(wall_seg_[t][1], wall_seg_sh_[t][1], segs[t][1]);
		write(wall_node_[t], wall_node_sh_[t], nodes[t]);
	}

	// Rubble: 4 chunks per destroyed cell.
	const int nr = static_cast<int>(game_.rubble.size()) * 4;
	float *rp = rubble_.begin(nr);
	for (size_t i = 0; i < game_.rubble.size(); ++i) {
		const dp::CellPos &r = game_.rubble[i];
		const dp::Vec2 c = dp::cell_center(r.x, r.y);
		for (int k = 0; k < 4; ++k) {
			const uint32_t h = static_cast<uint32_t>(r.x * 73856093) ^ static_cast<uint32_t>(r.y * 19349663) ^ static_cast<uint32_t>(k * 83492791);
			const float ox = (hash01(h) - 0.5f) * 1.4f, oy = (hash01(h + 1u) - 0.5f) * 1.4f;
			float *p = rp + (i * 4 + static_cast<size_t>(k)) * 16;
			put_yaw(p, hash01(h + 2u) * 6.283f, Vector3(1, 0.6f + hash01(h + 3u), 1), world_pos(c.x + ox, c.y + oy, 0.08f));
			put_color(p, hex(0x5A5348).lerp(hex(0x3A3630), hash01(h + 4u)));
		}
	}
	rubble_.end();
	seen_upgrades_ = ~0ull; // structure indices may have moved: redo the scaffolds too
}

void DPWorld::update_wall_colors() {
	for (WallPanels &r : wall_panel_ranges_) {
		const dp::Structure &s = game_.structures[static_cast<size_t>(r.structure)];
		if (s.kind != dp::Kind::Wall && !(s.kind == dp::Kind::MgNest && s.on_wall)) {
			continue; // destroyed: a structures_version bump rebuilds the layout this frame
		}
		const int shade = wall_shade(s);
		if (shade == r.shade) {
			continue;
		}
		r.shade = shade;
		const float dmg = shade_damage(shade);
		const int t = r.tier;
		for (int v = 0; v < 2; ++v) {
			MMBatch &b = wall_seg_[t][v];
			for (int k = 0; k < r.count[v]; ++k) {
				const int idx = r.first[v] + k;
				const float *q = b.bufs[b.cur].ptr() + static_cast<int64_t>(idx) * b.stride();
				const Color cd(dmg, r.seed, q[18], q[19]);
				b.set_custom(idx, cd);
				if (wall_seg_sh_[t][v].mm.is_valid()) {
					wall_seg_sh_[t][v].set_custom(idx, cd); // the proxy leans with the wall
				}
			}
		}
		wall_node_[t].set_custom(r.node, Color(dmg, r.seed, 0.0f, 0.0f));
		if (wall_node_sh_[t].mm.is_valid()) {
			wall_node_sh_[t].set_custom(r.node, Color(dmg, r.seed, 0.0f, 0.0f));
		}
		++stat_wall_color_updates_;
	}
}

// Scaffold + hazard tape over every wall cell in the upgrade queue, sized for the target tier.
void DPWorld::rebuild_scaffolds() {
	struct Inst {
		Vector3 o;
		float yaw;
	};
	static thread_local std::vector<Inst> per[SCAFFOLD_SIZES];
	for (auto &v : per) {
		v.clear();
	}
	const dp::CellPos cp = game_.command_post_cell();
	const float cpx = (static_cast<float>(cp.x) + 1.0f) * dp::CELL, cpy = (static_cast<float>(cp.y) + 1.0f) * dp::CELL;
	for (int idx : game_.upgrade_queue()) {
		if (idx < 0 || idx >= static_cast<int>(game_.structures.size())) {
			continue;
		}
		const dp::Structure &s = game_.structures[static_cast<size_t>(idx)];
		if (s.kind != dp::Kind::Wall) {
			continue;
		}
		const float top = std::max(wall_top_height(s.tier), wall_top_height(s.upgrade_to));
		const int lifts = std::clamp(static_cast<int>(std::ceil((top - 0.6f) / 1.8f)), 1, SCAFFOLD_SIZES);
		// Along the wall: the first orthogonal wall-ish neighbour, else the diagonal one.
		float yaw = 0.0f;
		bool found = false;
		for (int pass = 0; pass < 2 && !found; ++pass) {
			for (int k = 0; k < 4 && !found; ++k) {
				static const int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
				static const int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
				const int kk = pass * 4 + k;
				const dp::Structure *n = game_.structure_at({ s.x + DX[kk], s.y + DY[kk] });
				if (n && (n->kind == dp::Kind::Wall || n->kind == dp::Kind::Gate || n->kind == dp::Kind::MgNest)) {
					yaw = dp::yaw_of(static_cast<float>(DX[kk]), static_cast<float>(DY[kk]));
					found = true;
				}
			}
		}
		const dp::Vec2 c = dp::cell_center(s.x, s.y);
		if (std::cos(yaw) * (cpx - c.x) - std::sin(yaw) * (cpy - c.y) < 0.0f) {
			yaw += dp::PI;
		}
		per[lifts - 1].push_back({ world_pos(c.x, c.y, 0.0f), yaw });
	}
	for (int i = 0; i < SCAFFOLD_SIZES; ++i) {
		MMBatch &b = scaffold_[i];
		float *p = b.begin(static_cast<int>(per[i].size()));
		for (size_t k = 0; k < per[i].size(); ++k) {
			float *q = p + static_cast<int64_t>(k) * b.stride();
			put_yaw(q, per[i][k].yaw, Vector3(1, 1, 1), per[i][k].o);
			put_color(q, Color(1, 1, 1, 1));
			q[16] = 0.0f;
			q[17] = 0.5f;
			q[18] = 0.0f;
			q[19] = 1.0f;
		}
		b.end();
	}
}

void DPWorld::rebuild_power_lines() {
	// Each link drawn as two straight spans with a little sag.
	const int n = static_cast<int>(game_.power_links.size()) * 2;
	float *p = lines_.begin(n);
	for (size_t i = 0; i < game_.power_links.size(); ++i) {
		const dp::PowerLink &l = game_.power_links[i];
		const Vector3 a = attach_point(game_.power_node_struct[static_cast<size_t>(l.a)]);
		const Vector3 b = attach_point(game_.power_node_struct[static_cast<size_t>(l.b)]);
		const Vector3 mid = (a + b) * 0.5f - Vector3(0, 0.25f + a.distance_to(b) * 0.02f, 0);
		const Vector3 spans[2][2] = { { a, mid }, { mid, b } };
		for (int k = 0; k < 2; ++k) {
			const Vector3 d = spans[k][1] - spans[k][0];
			put_dir(p + (i * 2 + static_cast<size_t>(k)) * 12, d, Vector3(1, 1, d.length()), (spans[k][0] + spans[k][1]) * 0.5f);
		}
	}
	lines_.end();
}

DPWorld::StructVisual DPWorld::make_visual(int index) {
	const dp::Structure &s = game_.structures[static_cast<size_t>(index)];
	StructVisual v;
	v.kind = s.kind;
	v.x = s.x;
	v.y = s.y;
	v.on_wall = s.on_wall;
	v.rot = s.rotation;
	v.tier = s.on_wall ? s.tier : 0;
	v.stage = s.stage;
	if (s.kind == dp::Kind::Wall || s.kind == dp::Kind::None) {
		return v; // walls are batched
	}
	Node3D *root = memnew(Node3D);
	v.root = root;
	const dp::Vec2 c = s.center(); // footprint centre (multi-cell structures)
	root->set_position(world_pos(c.x, c.y));
	content_->add_child(root);

	switch (s.kind) {
		case dp::Kind::MgNest: {
			// MG tower: timber legs with steel X-braces, a deck with a sandbag parapet, the gun on a
			// pintle and a searchlight beside it, so the muzzle sits well above the wall. On a wall
			// cell it is a lower steel stand straddling the wall (the wall panels stay drawn).
			const bool ow = s.on_wall;
			const float deck = mg_deck_height(ow, s.tier);
			const float leg = mg_leg_offset(ow, s.tier); // leg offset from the cell centre
			const float base = mg_leg_base(ow, s.tier); // tier 7: the stand sits on the wall top
			const Ref<Material> leg_mat = ow ? Ref<Material>(m_steel_) : Ref<Material>(m_wood_);
			const float lw = ow ? 0.1f : 0.16f;
			for (int i = 0; i < 4; ++i) {
				const float sx = (i & 1) ? leg : -leg, sz = (i & 2) ? leg : -leg;
				// Slight splay: feet a little wider than the deck.
				const float splay = ow ? 0.0f : 0.1f;
				MeshInstance3D *l = add_mesh(root, box(Vector3(lw, deck - base, lw), leg_mat), Vector3(sx * (1.0f + splay * 0.5f), (deck + base) * 0.5f, sz * (1.0f + splay * 0.5f)));
				l->set_rotation(Vector3((i & 2 ? -1.0f : 1.0f) * splay * leg / deck, 0, (i & 1 ? 1.0f : -1.0f) * splay * leg / deck));
				add_mesh(root, box(Vector3(base > 0.0f ? 0.2f : 0.36f, 0.16f, base > 0.0f ? 0.2f : 0.36f), base > 0.0f ? Ref<Material>(m_steel_) : Ref<Material>(m_concrete_)),
						Vector3(sx * (1.0f + splay), base + 0.08f, sz * (1.0f + splay))); // footing / base plate
			}
			if (!ow) {
				// X-braces on all four sides plus a mid-height ring beam.
				const float span = leg * 2.0f, rise = deck - 0.5f;
				const float diag = std::sqrt(span * span + rise * rise);
				const float tilt = std::atan2(rise, span);
				for (int side = 0; side < 4; ++side) {
					Node3D *face = memnew(Node3D);
					face->set_rotation(Vector3(0, side * dp::PI * 0.5f, 0));
					root->add_child(face);
					for (int d = 0; d < 2; ++d) {
						add_mesh(face, box(Vector3(diag, 0.07f, 0.05f), m_steel_), Vector3(0, 0.3f + rise * 0.5f, leg + 0.06f), Vector3(0, 0, d ? tilt : -tilt));
					}
					add_mesh(face, box(Vector3(span + 0.2f, 0.1f, 0.1f), m_wood_), Vector3(0, deck * 0.45f, leg));
				}
				// Ladder up the back.
				for (int r = 0; r < 2; ++r) {
					add_mesh(root, box(Vector3(0.05f, deck + 0.3f, 0.05f), m_wood_), Vector3(r ? 0.22f : -0.22f, (deck + 0.3f) * 0.5f, leg + 0.32f));
				}
				for (int r = 0; r < 7; ++r) {
					add_mesh(root, box(Vector3(0.44f, 0.04f, 0.04f), m_wood_), Vector3(0, 0.35f + r * 0.45f, leg + 0.32f));
				}
			} else {
				const float yb = base + (deck - base) * 0.55f;
				add_mesh(root, box(Vector3(leg * 2.0f + 0.1f, 0.08f, 0.08f), m_steel_), Vector3(0, yb, leg));
				add_mesh(root, box(Vector3(leg * 2.0f + 0.1f, 0.08f, 0.08f), m_steel_), Vector3(0, yb, -leg));
			}
			// Deck and sandbag ring roomy enough for the gunner to stand inside, behind the gun.
			const float dsz = ow ? 1.84f : std::max(leg * 2.0f + 0.36f, 1.96f);
			add_mesh(root, box(Vector3(dsz, 0.14f, dsz), ow ? Ref<Material>(m_steel_) : Ref<Material>(m_wood_)), Vector3(0, deck - 0.07f, 0)); // deck
			Ref<TorusMesh> ring;
			ring.instantiate();
			ring->set_inner_radius(0.7f);
			ring->set_outer_radius(0.96f);
			ring->set_rings(14);
			ring->set_ring_segments(6);
			ring->set_material(m_sandbag_);
			const float rs = ow ? 0.93f : 1.0f;
			MeshInstance3D *r1 = add_mesh(root, ring, Vector3(0, deck + 0.17f, 0));
			r1->set_scale(Vector3(rs, 1.3f, rs));
			MeshInstance3D *r2 = add_mesh(root, ring, Vector3(0, deck + 0.42f, 0));
			r2->set_scale(Vector3(rs * 0.93f, 1.1f, rs * 0.93f));
			// Junction box where the power cable lands (attach_point), with a conduit up to the deck.
			add_mesh(root, box(Vector3(0.24f, 0.3f, 0.14f), m_olive_), Vector3(leg + 0.1f, deck - 0.28f, leg + 0.1f));
			add_mesh(root, cylinder(0.025f, 0.025f, 0.5f, m_cable_, 6), Vector3(leg + 0.1f, deck + 0.05f, leg + 0.1f));
			add_mesh(root, cylinder(0.07f, 0.1f, MG_PIVOT_ABOVE_DECK, m_dark_metal_, 8), Vector3(0, deck + MG_PIVOT_ABOVE_DECK * 0.5f, 0)); // pintle
			Node3D *turret = memnew(Node3D);
			turret->set_position(Vector3(0, deck + MG_PIVOT_ABOVE_DECK, 0));
			turret->set_rotation(Vector3(0, s.mg.yaw, 0));
			root->add_child(turret);
			v.turret = turret;
			// Gun on a slightly nose-down cradle; barrel tip 1.2 m ahead of the pivot (core MG_MUZZLE_OFFSET).
			Node3D *gun = memnew(Node3D);
			gun->set_position(Vector3(0, MG_BARREL_ABOVE_PIVOT, 0));
			gun->set_rotation(Vector3(-mg_gun_pitch(ow), 0, 0));
			turret->add_child(gun);
			add_mesh(gun, box(Vector3(0.2f, 0.2f, 0.6f), m_dark_metal_), Vector3(0, 0, -0.05f));
			add_mesh(gun, box(Vector3(0.75f, 0.45f, 0.04f), m_olive_), Vector3(0, 0.03f, -0.38f)); // shield
			add_mesh(gun, box(Vector3(0.16f, 0.14f, 0.24f), m_olive_), Vector3(0.18f, -0.05f, 0.05f)); // ammo can
			// Back plate with two spade grips: where the gunner's hands go (MG_GRIP_*).
			add_mesh(gun, box(Vector3(0.2f, 0.16f, 0.08f), m_dark_metal_), Vector3(0, 0, 0.28f));
			for (int g = 0; g < 2; ++g) {
				add_mesh(gun, box(Vector3(0.04f, 0.13f, 0.04f), m_dark_metal_), Vector3(g ? 0.075f : -0.075f, MG_GRIP_ABOVE - 0.01f, MG_GRIP_BEHIND - 0.02f));
			}
			add_mesh(gun, cylinder(0.035f, 0.035f, 1.0f, m_dark_metal_, 8), Vector3(0, 0, -0.7f), Vector3(dp::PI * 0.5f, 0, 0));
			add_mesh(gun, cylinder(0.05f, 0.05f, 0.12f, m_dark_metal_, 8), Vector3(0, 0, -1.16f), Vector3(dp::PI * 0.5f, 0, 0));
			v.flash_mesh = add_mesh(gun, flash_mesh_, Vector3(0, 0, -1.22f));
			v.flash_mesh->set_visible(false);
			v.flash_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			v.flash_light = memnew(OmniLight3D);
			v.flash_light->set_color(C_MUZZLE);
			v.flash_light->set_param(Light3D::PARAM_RANGE, 8.0f);
			v.flash_light->set_param(Light3D::PARAM_ENERGY, 5.0f);
			v.flash_light->set_shadow(false);
			v.flash_light->set_visible(false);
			v.flash_light->set_position(Vector3(0, 0, -1.45f));
			gun->add_child(v.flash_light);
			// Searchlight on its own bracket beside the gun, aimed down at the ground ahead (not at
			// our own wall); it turns with the turret.
			Node3D *lamp = memnew(Node3D);
			lamp->set_position(Vector3(0.36f, 0.42f, -0.12f));
			const float lamp_h = deck + MG_PIVOT_ABOVE_DECK + 0.42f;
			lamp->set_rotation(Vector3(-std::atan2(lamp_h - 0.3f, ow ? 18.0f : 22.0f), 0, 0));
			turret->add_child(lamp);
			add_mesh(turret, box(Vector3(0.06f, 0.4f, 0.06f), m_dark_metal_), Vector3(0.36f, 0.2f, -0.1f)); // bracket
			add_mesh(lamp, cylinder(0.16f, 0.12f, 0.3f, m_dark_metal_, 12), Vector3(0, 0, 0.05f), Vector3(dp::PI * 0.5f, 0, 0));
			v.searchlight = memnew(SpotLight3D);
			v.searchlight->set_color(C_SODIUM);
			v.searchlight->set_param(Light3D::PARAM_RANGE, 62.0f);
			v.searchlight->set_param(Light3D::PARAM_SPOT_ANGLE, BEAM_HALF_ANGLE + 1.5f);
			v.searchlight->set_param(Light3D::PARAM_SPOT_ATTENUATION, 0.6f);
			v.searchlight->set_param(Light3D::PARAM_ATTENUATION, 0.6f);
			v.searchlight->set_param(Light3D::PARAM_ENERGY, 16.0f);
			v.searchlight->set_position(Vector3(0, 0, -0.12f));
			v.searchlight->set_visible(false);
			lamp->add_child(v.searchlight);
			// Visible beam: cone along the lamp's -Z, narrow end at the lens.
			v.beam = add_mesh(lamp, beam_mesh_, Vector3(0, 0, -0.12f - BEAM_LENGTH * 0.5f), Vector3(-dp::PI * 0.5f, 0, 0));
			v.beam->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			v.beam->set_visible(false);
			break;
		}
		case dp::Kind::Generator: {
			add_mesh(root, box(Vector3(0.9f, 0.18f, 1.7f), m_dark_metal_), Vector3(0, 0.09f, 0)); // skid
			add_mesh(root, box(Vector3(0.85f, 1.0f, 1.5f), m_olive_), Vector3(0, 0.68f, 0));
			add_mesh(root, box(Vector3(0.6f, 0.08f, 0.5f), m_dark_metal_), Vector3(0, 1.22f, -0.35f)); // vent
			add_mesh(root, box(Vector3(0.05f, 0.3f, 0.4f), make_mat(hex(0x8C7A2A))), Vector3(0.44f, 0.75f, 0.3f)); // panel
			add_mesh(root, cylinder(0.06f, 0.06f, 0.9f, m_dark_metal_, 8), Vector3(0.25f, 1.6f, 0.5f)); // exhaust
			// Black diesel smoke: soft round puffs that start small and dense at the exhaust, then grow,
			// thin out and drift downwind (GDD 2.2).
			CPUParticles3D *smoke = memnew(CPUParticles3D);
			smoke->set_position(Vector3(0.25f, 2.08f, 0.5f));
			smoke->set_amount(64);
			smoke->set_lifetime(7.0);
			smoke->set_randomness_ratio(0.4f);
			smoke->set_emitting(false);
			smoke->set_direction(Vector3(0, 1, 0));
			smoke->set_spread(12.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_INITIAL_LINEAR_VELOCITY, 1.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_INITIAL_LINEAR_VELOCITY, 1.7f);
			smoke->set_param_min(CPUParticles3D::PARAM_DAMPING, 0.25f);
			smoke->set_param_max(CPUParticles3D::PARAM_DAMPING, 0.45f);
			smoke->set_gravity(Vector3(0.55f, 0.1f, 0.22f)); // buoyant, drifting with the wind
			smoke->set_param_min(CPUParticles3D::PARAM_ANGLE, 0.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_ANGLE, 360.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_ANGULAR_VELOCITY, -10.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_ANGULAR_VELOCITY, 10.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_SCALE, 0.8f);
			smoke->set_param_max(CPUParticles3D::PARAM_SCALE, 1.2f);
			Ref<Curve> grow;
			grow.instantiate();
			grow->add_point(Vector2(0.0f, 0.2f));
			grow->add_point(Vector2(0.3f, 0.62f));
			grow->add_point(Vector2(1.0f, 1.0f));
			smoke->set_param_curve(CPUParticles3D::PARAM_SCALE, grow);
			// Black diesel soot (GDD hard rule): near-black throughout, dense early, thinning late.
			Ref<Gradient> ramp;
			ramp.instantiate();
			ramp->set_color(0, Color(0.015f, 0.015f, 0.015f, 0.0f));
			ramp->set_color(1, Color(0.05f, 0.05f, 0.05f, 0.0f));
			ramp->add_point(0.06f, Color(0.012f, 0.012f, 0.012f, 0.96f));
			ramp->add_point(0.4f, Color(0.025f, 0.025f, 0.025f, 0.82f));
			ramp->add_point(0.75f, Color(0.04f, 0.04f, 0.04f, 0.45f));
			smoke->set_color_ramp(ramp);
			Ref<QuadMesh> quad;
			quad.instantiate();
			quad->set_size(Vector2(3.0f, 3.0f));
			quad->set_material(m_smoke_);
			smoke->set_mesh(quad);
			smoke->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			root->add_child(smoke);
			v.smoke = smoke;
			break;
		}
		case dp::Kind::Pole: {
			add_mesh(root, cylinder(0.08f, 0.11f, 6.0f, m_wood_, 6), Vector3(0, 3.0f, 0));
			add_mesh(root, box(Vector3(1.3f, 0.09f, 0.09f), m_wood_), Vector3(0, 5.6f, 0));
			add_mesh(root, box(Vector3(0.16f, 0.1f, 0.3f), m_dark_metal_), Vector3(0, 5.2f, -0.2f)); // lamp head
			// Many poles: cheap lights. No shadows, short range, faded out with distance, and at most
			// POLE_LAMPS_MAX lit at once (update_structures).
			v.lamp = memnew(OmniLight3D);
			v.lamp->set_color(C_SODIUM);
			v.lamp->set_param(Light3D::PARAM_RANGE, 9.0f);
			v.lamp->set_param(Light3D::PARAM_ENERGY, 1.4f);
			v.lamp->set_shadow(false);
			v.lamp->set_enable_distance_fade(true);
			v.lamp->set_distance_fade_begin(90.0f);
			v.lamp->set_distance_fade_length(30.0f);
			v.lamp->set_position(Vector3(0, 5.0f, -0.3f));
			v.lamp->set_visible(false);
			root->add_child(v.lamp);
			break;
		}
		case dp::Kind::Gate: {
			root->set_rotation(Vector3(0, s.gate_yaw, 0));
			add_mesh(root, box(Vector3(0.22f, 2.2f, 0.22f), m_dark_metal_), Vector3(0, 1.1f, 0.95f));
			add_mesh(root, box(Vector3(0.22f, 2.2f, 0.22f), m_dark_metal_), Vector3(0, 1.1f, -0.95f));
			add_mesh(root, box(Vector3(0.3f, 0.3f, 0.3f), m_olive_), Vector3(0.2f, 0.4f, 0.95f)); // motor
			Node3D *hinge = memnew(Node3D);
			hinge->set_position(Vector3(0, 0, 0.88f));
			root->add_child(hinge);
			add_mesh(hinge, box(Vector3(0.08f, 1.6f, 1.76f), m_olive_), Vector3(0, 0.95f, -0.88f));
			add_mesh(hinge, box(Vector3(0.1f, 0.1f, 2.2f), m_dark_metal_), Vector3(0, 0.95f, -0.88f), Vector3(0.72f, 0, 0)); // brace
			v.gate_hinge = hinge;
			break;
		}
		// ------------------------------------------------ step 3a economy buildings
		case dp::Kind::Field: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			// On a slope a flat plate sank into the hill. Make it a raised bed instead: the top sits
			// level with the highest corner of the footprint and the soil block reaches down past
			// the lowest one, so its earth bank shows on the low side.
			float lo = 1e9f, hi = -1e9f;
			for (int cy = 0; cy <= s.h; ++cy) {
				for (int cx = 0; cx <= s.w; ++cx) {
					const float g = game_.terrain.corner(s.x + cx, s.y + cy);
					lo = std::min(lo, g);
					hi = std::max(hi, g);
				}
			}
			const float base = root->get_position().y;
			const float top = std::max(hi - base, 0.0f) + 0.07f;
			const float bottom = std::min(lo - base, 0.0f) - 0.25f;
			add_mesh(root, box(Vector3(W - 0.2f, top - bottom, H - 0.2f), m_soil_), Vector3(0, (top + bottom) * 0.5f, 0)); // tilled bed
			Node3D *bed = memnew(Node3D);
			bed->set_position(Vector3(0, top - 0.07f, 0));
			root->add_child(bed);
			root = bed; // crops and furrows sit on the bed top
			// Crop rows across the field (direction follows the rotation); one own material so the
			// colour can follow growth and trampling.
			v.crop_mat = make_mat(hex(0x5E7A2E), 0.95f);
			v.crops = memnew(Node3D);
			v.crops->set_position(Vector3(0, 0.07f, 0));
			root->add_child(v.crops);
			const bool along_x = (s.rotation / 2) % 2 == 0;
			const int rows = 6;
			const float span = (along_x ? H : W) - 0.8f;
			const float len = (along_x ? W : H) - 0.6f;
			for (int r = 0; r < rows; ++r) {
				const float o = -span * 0.5f + span * (static_cast<float>(r) + 0.5f) / static_cast<float>(rows);
				add_mesh(v.crops, box(along_x ? Vector3(len, 0.6f, 0.32f) : Vector3(0.32f, 0.6f, len), v.crop_mat),
						along_x ? Vector3(0, 0.3f, o) : Vector3(o, 0.3f, 0));
				add_mesh(root, box(along_x ? Vector3(len, 0.06f, 0.18f) : Vector3(0.18f, 0.06f, len), m_wood_),
						along_x ? Vector3(0, 0.08f, o + span / rows * 0.5f) : Vector3(o + span / rows * 0.5f, 0.08f, 0)); // furrow
			}
			break;
		}
		case dp::Kind::Farmhouse: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			Ref<StandardMaterial3D> wall = make_mat(hex(0x8A8172), 0.95f);
			add_mesh(root, box(Vector3(W - 0.6f, 2.4f, H - 0.6f), wall), Vector3(0, 1.2f, 0));
			Ref<PrismMesh> roof;
			roof.instantiate();
			roof->set_size(Vector3(W - 0.2f, 1.6f, H - 0.2f));
			roof->set_material(make_mat(hex(0x5A2E26), 0.85f));
			add_mesh(root, roof, Vector3(0, 2.4f + 0.8f, 0));
			add_mesh(root, box(Vector3(0.9f, 1.8f, 0.06f), m_wood_), Vector3(0.5f, 0.9f, H * 0.5f - 0.28f)); // door
			add_mesh(root, box(Vector3(0.7f, 0.6f, 0.05f), make_mat(hex(0x15181A), 0.3f, 0.3f)), Vector3(-0.8f, 1.5f, H * 0.5f - 0.28f));
			add_mesh(root, box(Vector3(0.4f, 1.0f, 0.4f), m_concrete_), Vector3(-0.9f, 3.5f, -0.5f)); // chimney
			break;
		}
		case dp::Kind::Warehouse: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			add_mesh(root, box(Vector3(W - 0.3f, 0.2f, H - 0.3f), m_concrete_), Vector3(0, 0.1f, 0)); // slab
			add_mesh(root, box(Vector3(W - 0.5f, 3.0f, H - 0.5f), m_tin_), Vector3(0, 1.6f, 0));
			add_mesh(root, box(Vector3(W - 0.3f, 0.15f, H - 0.3f), m_dark_metal_), Vector3(0, 3.15f, 0)); // roof
			const bool long_x = s.w >= s.h;
			add_mesh(root, box(long_x ? Vector3(2.2f, 2.3f, 0.06f) : Vector3(0.06f, 2.3f, 2.2f), m_olive_),
					long_x ? Vector3(0, 1.25f, H * 0.5f - 0.24f) : Vector3(W * 0.5f - 0.24f, 1.25f, 0)); // roller door
			for (int i = 0; i < 3; ++i) { // crates by the door
				add_mesh(root, box(Vector3(0.6f, 0.6f, 0.6f), m_wood_),
						long_x ? Vector3(1.6f + 0.1f * i, 0.4f + 0.6f * (i == 2), H * 0.5f + 0.25f) : Vector3(W * 0.5f + 0.25f, 0.4f + 0.6f * (i == 2), 1.6f + 0.1f * i));
			}
			break;
		}
		case dp::Kind::WaterTower: {
			const float leg = 1.2f, top = 5.0f;
			for (int i = 0; i < 4; ++i) {
				const float sx = (i & 1) ? leg : -leg, sz = (i & 2) ? leg : -leg;
				add_mesh(root, box(Vector3(0.14f, top, 0.14f), m_steel_), Vector3(sx, top * 0.5f, sz));
			}
			for (int side = 0; side < 2; ++side) { // cross braces
				add_mesh(root, box(Vector3(leg * 2.0f, 0.06f, 0.06f), m_steel_), Vector3(0, top * 0.5f, side ? leg : -leg), Vector3(0, 0, 0.9f));
				add_mesh(root, box(Vector3(0.06f, 0.06f, leg * 2.0f), m_steel_), Vector3(side ? leg : -leg, top * 0.5f, 0), Vector3(0.9f, 0, 0));
			}
			add_mesh(root, cylinder(1.5f, 1.5f, 2.2f, m_white_, 16), Vector3(0, top + 1.1f, 0)); // tank
			add_mesh(root, cylinder(0.1f, 1.6f, 0.7f, m_dark_metal_, 16), Vector3(0, top + 2.55f, 0)); // cone roof
			add_mesh(root, cylinder(0.08f, 0.08f, top, m_dark_metal_, 6), Vector3(0.4f, top * 0.5f, 0.4f)); // pipe
			break;
		}
		case dp::Kind::Tent: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			Ref<PrismMesh> tent;
			tent.instantiate();
			tent->set_size(Vector3(W - 0.5f, 1.9f, H - 0.3f));
			tent->set_material(m_canvas_);
			add_mesh(root, tent, Vector3(0, 0.95f, 0));
			add_mesh(root, box(Vector3(0.7f, 1.2f, 0.04f), make_mat(hex(0x2A3020), 1.0f)), Vector3(0, 0.6f, H * 0.5f - 0.13f)); // flap
			add_mesh(root, cylinder(0.03f, 0.03f, 2.1f, m_wood_, 5), Vector3(0, 1.05f, H * 0.5f - 0.1f)); // pole
			break;
		}
		case dp::Kind::ResearchTent: {
			// Olive army tent (2x2 cells): sidewalls, a gabled roof with ridge pole and guy ropes,
			// the door end (+Z) under an awning with a field table (radio, maps) and a lantern, an
			// antenna mast with guy wires behind. At night the doorway, windows and lantern glow.
			Ref<StandardMaterial3D> canvas = make_mat(hex(0x4C5634), 1.0f);
			Ref<StandardMaterial3D> canvas_dark = make_mat(hex(0x363D25), 1.0f);
			Ref<StandardMaterial3D> opening = make_mat(hex(0x1A1E14), 1.0f);
			Ref<StandardMaterial3D> paper = make_mat(hex(0xD9D3BF), 0.9f);
			Ref<StandardMaterial3D> rope = make_mat(hex(0x8C8268), 1.0f);
			const float bw = 3.2f, bd = 2.6f, bz = -0.45f, wall_h = 1.05f, roof_h = 1.3f;
			const float zf = bz + bd * 0.5f; // front (door) end
			add_mesh(root, box(Vector3(bw, wall_h, bd), canvas), Vector3(0, wall_h * 0.5f, bz));
			Ref<PrismMesh> roof;
			roof.instantiate();
			roof->set_size(Vector3(bw + 0.3f, roof_h, bd + 0.12f));
			roof->set_material(canvas);
			add_mesh(root, roof, Vector3(0, wall_h + roof_h * 0.5f, bz));
			add_mesh(root, box(Vector3(0.09f, 0.09f, bd + 0.3f), m_wood_), Vector3(0, wall_h + roof_h + 0.02f, bz)); // ridge pole
			// Darker canvas reinforcement bands over the roof (the frame arches).
			const float slope = std::atan2(roof_h, bw * 0.5f + 0.15f);
			const float rlen = std::sqrt(roof_h * roof_h + (bw * 0.5f + 0.15f) * (bw * 0.5f + 0.15f));
			for (int k = 0; k < 3; ++k) {
				const float z = bz - bd * 0.5f + 0.3f + static_cast<float>(k) * (bd - 0.6f) * 0.5f;
				for (int sd = 0; sd < 2; ++sd) {
					const float sx = sd ? 1.0f : -1.0f;
					add_mesh(root, box(Vector3(rlen, 0.03f, 0.12f), canvas_dark),
							Vector3(sx * (bw * 0.5f + 0.15f) * 0.5f, wall_h + roof_h * 0.5f + 0.02f, z), Vector3(0, 0, -sx * slope));
				}
			}
			// Door end: dark opening with a rolled-up flap above it.
			add_mesh(root, box(Vector3(0.9f, 1.55f, 0.03f), opening), Vector3(0.35f, 0.78f, zf + 0.01f));
			add_mesh(root, cylinder(0.09f, 0.09f, 1.0f, canvas_dark, 8), Vector3(0.35f, 1.62f, zf + 0.06f), Vector3(0, 0, dp::PI * 0.5f));
			// Side windows (+X, the side the camera sees first).
			for (int k = 0; k < 2; ++k) {
				add_mesh(root, box(Vector3(0.03f, 0.32f, 0.55f), opening), Vector3(bw * 0.5f + 0.01f, 0.68f, bz - 0.55f + k * 1.1f));
			}
			// Guy ropes and pegs along both long sides.
			for (int sd = 0; sd < 2; ++sd) {
				const float sx = sd ? 1.0f : -1.0f;
				for (int k = 0; k < 3; ++k) {
					const float z = bz - bd * 0.5f + 0.3f + static_cast<float>(k) * (bd - 0.6f) * 0.5f;
					const Vector3 a(sx * (bw * 0.5f + 0.12f), wall_h + 0.05f, z), g(sx * (bw * 0.5f + 0.42f), 0.02f, z);
					const Vector3 d = g - a;
					MeshInstance3D *r = add_mesh(root, box(Vector3(0.025f, d.length(), 0.025f), rope), (a + g) * 0.5f);
					r->set_rotation(Vector3(0, 0, -std::atan2(d.x, -d.y)));
					add_mesh(root, box(Vector3(0.05f, 0.14f, 0.05f), m_wood_), g + Vector3(0, 0.05f, 0));
				}
			}
			// Awning over the front, on two poles.
			const float aw_len = 1.05f, aw_drop = 0.3f;
			add_mesh(root, box(Vector3(2.6f, 0.04f, std::sqrt(aw_len * aw_len + aw_drop * aw_drop)), canvas),
					Vector3(0, 1.95f - aw_drop * 0.5f, zf + aw_len * 0.5f), Vector3(std::atan2(aw_drop, aw_len), 0, 0));
			for (int sd = 0; sd < 2; ++sd) {
				add_mesh(root, cylinder(0.025f, 0.025f, 1.66f, m_wood_, 5), Vector3(sd ? 1.22f : -1.22f, 0.83f, zf + aw_len - 0.05f));
			}
			// Field table with a radio, maps and papers, a crate as a seat.
			const Vector3 tc(-0.55f, 0.76f, zf + 0.5f);
			add_mesh(root, box(Vector3(1.2f, 0.05f, 0.6f), m_wood_), tc);
			for (int k = 0; k < 4; ++k) {
				add_mesh(root, box(Vector3(0.04f, 0.74f, 0.04f), m_dark_metal_), tc + Vector3((k & 1) ? 0.54f : -0.54f, -0.38f, (k & 2) ? 0.25f : -0.25f));
			}
			add_mesh(root, box(Vector3(0.36f, 0.22f, 0.26f), m_olive_), tc + Vector3(-0.32f, 0.135f, -0.08f)); // radio
			add_mesh(root, box(Vector3(0.22f, 0.08f, 0.02f), m_dark_metal_), tc + Vector3(-0.32f, 0.16f, 0.06f)); // dial panel
			add_mesh(root, cylinder(0.008f, 0.008f, 0.5f, m_dark_metal_, 4), tc + Vector3(-0.44f, 0.5f, -0.12f)); // whip
			add_mesh(root, box(Vector3(0.5f, 0.012f, 0.38f), paper), tc + Vector3(0.2f, 0.03f, 0.02f), Vector3(0, 0.15f, 0)); // map
			add_mesh(root, box(Vector3(0.2f, 0.014f, 0.28f), paper), tc + Vector3(0.42f, 0.04f, -0.05f), Vector3(0, -0.3f, 0));
			add_mesh(root, box(Vector3(0.45f, 0.4f, 0.35f), m_olive_), tc + Vector3(0.1f, -0.56f, 0.55f)); // crate seat
			// Antenna mast behind the tent (-X/-Z corner) with three guy wires.
			const Vector3 mb(-bw * 0.5f - 0.15f, 0.0f, bz - bd * 0.5f - 0.05f);
			const float mast_h = 5.6f;
			add_mesh(root, box(Vector3(0.3f, 0.12f, 0.3f), m_concrete_), mb + Vector3(0, 0.06f, 0));
			add_mesh(root, cylinder(0.03f, 0.045f, mast_h, m_dark_metal_, 6), mb + Vector3(0, mast_h * 0.5f, 0));
			add_mesh(root, box(Vector3(0.8f, 0.03f, 0.03f), m_dark_metal_), mb + Vector3(0, mast_h - 0.35f, 0)); // dipole
			add_mesh(root, box(Vector3(0.03f, 0.03f, 0.55f), m_dark_metal_), mb + Vector3(0, mast_h - 0.8f, 0));
			for (int k = 0; k < 3; ++k) {
				const float a = 0.6f + static_cast<float>(k) * 2.094f;
				const Vector3 top = mb + Vector3(0, mast_h * 0.75f, 0);
				const Vector3 g = mb + Vector3(std::cos(a) * 1.3f, 0.02f, std::sin(a) * 1.3f);
				const Vector3 d = top - g;
				MeshInstance3D *w = add_mesh(root, cylinder(0.006f, 0.006f, d.length(), m_cable_, 3), (top + g) * 0.5f);
				// Align the cylinder's Y with d.
				const Vector3 yax = d.normalized();
				Vector3 xax = yax.cross(Vector3(0, 0, 1));
				if (xax.length_squared() < 1e-4f) {
					xax = Vector3(1, 0, 0);
				}
				xax = xax.normalized();
				w->set_basis(Basis(xax, yax, xax.cross(yax)));
				w->set_position((top + g) * 0.5f);
			}
			v.beacon_mesh = add_mesh(root, cylinder(0.05f, 0.05f, 0.08f, m_red_light_, 6), mb + Vector3(0, mast_h + 0.04f, 0));
			v.beacon_mesh->set_visible(false);
			// Night glow: lit doorway and windows, lantern under the awning, a warm light.
			v.glow = memnew(Node3D);
			root->add_child(v.glow);
			add_mesh(v.glow, box(Vector3(0.84f, 1.48f, 0.02f), m_lamp_glow_), Vector3(0.35f, 0.76f, zf + 0.03f));
			for (int k = 0; k < 2; ++k) {
				add_mesh(v.glow, box(Vector3(0.02f, 0.28f, 0.5f), m_lamp_glow_), Vector3(bw * 0.5f + 0.03f, 0.68f, bz - 0.55f + k * 1.1f));
			}
			const Vector3 lantern(-0.25f, 1.55f, zf + 0.55f);
			add_mesh(root, cylinder(0.006f, 0.006f, 0.22f, m_cable_, 3), lantern + Vector3(0, 0.2f, 0));
			add_mesh(root, cylinder(0.07f, 0.09f, 0.04f, m_dark_metal_, 8), lantern + Vector3(0, 0.1f, 0));
			add_mesh(v.glow, cylinder(0.06f, 0.06f, 0.14f, m_lamp_glow_, 8), lantern);
			v.lamp = memnew(OmniLight3D);
			v.lamp->set_color(C_SODIUM);
			v.lamp->set_param(Light3D::PARAM_RANGE, 6.5f);
			v.lamp->set_param(Light3D::PARAM_ENERGY, 1.8f);
			v.lamp->set_shadow(false);
			v.lamp->set_position(lantern + Vector3(0, -0.15f, 0.1f));
			v.glow->add_child(v.lamp);
			v.glow->set_visible(false);
			break;
		}
		case dp::Kind::HandPump: {
			add_mesh(root, box(Vector3(1.2f, 0.15f, 1.2f), m_concrete_), Vector3(0, 0.08f, 0));
			add_mesh(root, cylinder(0.12f, 0.15f, 1.0f, m_dark_metal_, 8), Vector3(0, 0.65f, 0));
			add_mesh(root, cylinder(0.04f, 0.04f, 0.4f, m_dark_metal_, 6), Vector3(0, 0.9f, -0.25f), Vector3(dp::PI * 0.5f, 0, 0)); // spout
			add_mesh(root, box(Vector3(0.06f, 0.06f, 0.9f), m_dark_metal_), Vector3(0, 1.2f, 0.35f), Vector3(-0.35f, 0, 0)); // handle
			add_mesh(root, cylinder(0.25f, 0.22f, 0.3f, m_wood_, 10), Vector3(0, 0.3f, -0.55f)); // bucket
			break;
		}
		case dp::Kind::WaterPump: {
			add_mesh(root, box(Vector3(1.6f, 0.15f, 1.6f), m_concrete_), Vector3(0, 0.08f, 0));
			add_mesh(root, box(Vector3(1.2f, 1.3f, 1.0f), m_olive_), Vector3(0, 0.8f, 0)); // pump house
			add_mesh(root, box(Vector3(1.35f, 0.08f, 1.15f), m_dark_metal_), Vector3(0, 1.49f, 0));
			add_mesh(root, cylinder(0.09f, 0.09f, 1.4f, m_steel_, 8), Vector3(0.75f, 0.5f, 0), Vector3(0, 0, dp::PI * 0.5f)); // pipe
			break;
		}
		case dp::Kind::Windmill: {
			// Lattice mast: four tapered legs with braces; nacelle on top turns into the wind and
			// carries a three-blade rotor.
			const float mast = 8.0f, base = 0.7f, topw = 0.18f;
			for (int i = 0; i < 4; ++i) {
				const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
				const float mid = (base + topw) * 0.5f;
				const float tilt = std::atan2(base - topw, mast);
				add_mesh(root, box(Vector3(0.07f, mast, 0.07f), m_steel_), Vector3(sx * mid, mast * 0.5f, sz * mid), Vector3(-sz * tilt, 0, sx * tilt));
			}
			for (int k = 1; k < 5; ++k) {
				const float y = mast * static_cast<float>(k) / 5.0f;
				const float wdt = (base + (topw - base) * (y / mast)) * 2.0f;
				add_mesh(root, box(Vector3(wdt, 0.04f, 0.04f), m_steel_), Vector3(0, y, wdt * 0.5f));
				add_mesh(root, box(Vector3(wdt, 0.04f, 0.04f), m_steel_), Vector3(0, y, -wdt * 0.5f));
				add_mesh(root, box(Vector3(0.04f, 0.04f, wdt), m_steel_), Vector3(wdt * 0.5f, y, 0));
				add_mesh(root, box(Vector3(0.04f, 0.04f, wdt), m_steel_), Vector3(-wdt * 0.5f, y, 0));
			}
			add_mesh(root, box(Vector3(0.5f, 0.6f, 0.4f), m_olive_), Vector3(0.0f, 1.3f, base + 0.05f)); // junction box (cable)
			v.head = memnew(Node3D);
			v.head->set_position(Vector3(0, mast + 0.2f, 0));
			root->add_child(v.head);
			add_mesh(v.head, box(Vector3(0.35f, 0.35f, 1.1f), m_white_), Vector3(0, 0, 0.1f)); // nacelle
			add_mesh(v.head, box(Vector3(0.04f, 0.6f, 0.5f), m_white_), Vector3(0, 0.1f, 0.8f)); // tail vane
			v.rotor = memnew(Node3D);
			v.rotor->set_position(Vector3(0, 0, -0.55f)); // rotor faces local -Z (into the wind)
			v.head->add_child(v.rotor);
			add_mesh(v.rotor, cylinder(0.12f, 0.16f, 0.3f, m_dark_metal_, 8), Vector3(), Vector3(dp::PI * 0.5f, 0, 0)); // hub
			for (int b = 0; b < 3; ++b) {
				Node3D *arm = memnew(Node3D);
				arm->set_rotation(Vector3(0, 0, static_cast<float>(b) * 2.0f * dp::PI / 3.0f));
				v.rotor->add_child(arm);
				add_mesh(arm, box(Vector3(0.22f, 2.4f, 0.04f), m_white_), Vector3(0.05f, 1.3f, 0), Vector3(0, 0.25f, 0));
			}
			v.beacon_mesh = add_mesh(v.head, cylinder(0.07f, 0.07f, 0.12f, m_red_light_, 8), Vector3(0, 0.25f, 0.2f));
			v.beacon_mesh->set_visible(false);
			v.beacon = memnew(OmniLight3D);
			v.beacon->set_color(hex(0xFF3B2F));
			v.beacon->set_param(Light3D::PARAM_RANGE, 3.0f);
			v.beacon->set_param(Light3D::PARAM_ENERGY, 1.2f);
			v.beacon->set_shadow(false);
			v.beacon->set_position(Vector3(0, 0.4f, 0.2f));
			v.beacon->set_visible(false);
			v.head->add_child(v.beacon);
			break;
		}
		case dp::Kind::Battery: {
			add_mesh(root, box(Vector3(1.5f, 0.12f, 1.1f), m_concrete_), Vector3(0, 0.06f, 0));
			// Light grey cabinet with a yellow hazard band, so it does not read as the olive generator.
			add_mesh(root, box(Vector3(1.3f, 1.1f, 0.9f), make_mat(hex(0x9A9C98), 0.6f, 0.3f)), Vector3(0, 0.67f, 0));
			add_mesh(root, box(Vector3(1.32f, 0.14f, 0.92f), make_mat(hex(0xD9A62B), 0.6f)), Vector3(0, 1.02f, 0));
			for (int i = 0; i < 4; ++i) { // ribs
				add_mesh(root, box(Vector3(0.05f, 1.0f, 0.94f), m_dark_metal_), Vector3(-0.5f + i * 0.33f, 0.67f, 0));
			}
			v.led_mat = make_mat(hex(0x3AD06A), 0.4f);
			v.led_mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
			v.led_mat->set_emission(hex(0x3AD06A));
			v.led_mat->set_emission_energy_multiplier(2.5f);
			add_mesh(root, box(Vector3(0.12f, 0.08f, 0.04f), v.led_mat), Vector3(0.4f, 1.0f, 0.47f));
			break;
		}
		case dp::Kind::CommandPost:
			make_command_post_visual(v, root, s); // stage-aware (3c), end of file
			break;
		case dp::Kind::Barracks:
			make_barracks_visual(v, root, s);
			break;
		default:
			break;
	}
	return v;
}

void DPWorld::rebuild_structure_visuals() {
	const size_t n = game_.structures.size();
	for (size_t i = n; i < visuals_.size(); ++i) {
		if (visuals_[i].root) {
			visuals_[i].root->queue_free();
		}
	}
	visuals_.resize(n);
	for (size_t i = 0; i < n; ++i) {
		const dp::Structure &s = game_.structures[i];
		StructVisual &v = visuals_[i];
		if (v.kind == s.kind && v.x == s.x && v.y == s.y && v.on_wall == s.on_wall && v.rot == s.rotation && v.tier == (s.on_wall ? s.tier : 0) &&
				v.stage == s.stage) {
			continue;
		}
		if (v.root) {
			v.root->queue_free();
		}
		v = make_visual(static_cast<int>(i));
	}
}

// ---------------------------------------------------------------- per-frame

void DPWorld::sync_visuals(float real_dt) {
	if (!content_) {
		return;
	}
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	anim_time_ += real_dt;
	if (seen_trees_ != game_.trees_version) {
		seen_trees_ = game_.trees_version;
		rebuild_trees();
	}
	const bool structs_changed = seen_structures_ != game_.structures_version;
	if (structs_changed) {
		seen_structures_ = game_.structures_version;
		rebuild_structure_visuals();
	}
	// A finished upgrade only changes a wall's tier (same layout): rebuild the wall geometry, nothing else.
	if (structs_changed || seen_wall_tiers_ != game_.walls_tier_version) {
		seen_wall_tiers_ = game_.walls_tier_version;
		seen_walls_hp_ = game_.walls_hp_version;
		rebuild_walls();
	} else if (seen_walls_hp_ != game_.walls_hp_version) {
		seen_walls_hp_ = game_.walls_hp_version;
		update_wall_colors();
	}
	{
		// Upgrade queue signature (orders carry no version): queue entries and their targets.
		uint64_t sig = 1469598103934665603ull ^ static_cast<uint64_t>(game_.upgrade_queue().size());
		for (int idx : game_.upgrade_queue()) {
			const int to = idx >= 0 && idx < static_cast<int>(game_.structures.size()) ? game_.structures[static_cast<size_t>(idx)].upgrade_to : 0;
			sig = (sig ^ static_cast<uint64_t>(idx * 8 + to)) * 1099511628211ull;
		}
		if (sig != seen_upgrades_) {
			seen_upgrades_ = sig;
			rebuild_scaffolds();
		}
	}
	if (structs_changed || seen_power_ != game_.power_version) {
		seen_power_ = game_.power_version;
		rebuild_power_lines();
	}
	update_structures(real_dt);
	update_zombies(real_dt);
	update_survivors(real_dt);
	update_tracers(real_dt);
	update_supply_heli(real_dt);
	update_bodies();
	update_lighting();
	stat_sync_usec_ = Time::get_singleton()->get_ticks_usec() - t0;
}

void DPWorld::update_structures(float real_dt) {
	(void)real_dt;
	const bool night = game_.clock.is_night();
	bool any_running = false;
	for (const dp::Structure &s : game_.structures) {
		any_running = any_running || (s.kind == dp::Kind::Generator && s.running);
	}
	int pole_lamps = 0;
	for (size_t i = 0; i < visuals_.size() && i < game_.structures.size(); ++i) {
		StructVisual &v = visuals_[i];
		const dp::Structure &s = game_.structures[i];
		if (!v.root) {
			continue;
		}
		switch (v.kind) {
			case dp::Kind::MgNest: {
				v.turret->set_rotation(Vector3(0, s.mg.yaw, 0));
				const bool flash = s.mg.flash > 0.0f;
				if (flash && s.mg.flash > v.last_flash) {
					// New round: re-roll the flash so no two look alike.
					const uint32_t h = static_cast<uint32_t>(i * 2654435761u) ^ static_cast<uint32_t>(anim_time_ * 1000.0f);
					const float sc = 0.7f + 0.6f * hash01(h);
					v.flash_mesh->set_rotation(Vector3(0, 0, hash01(h + 1u) * dp::PI));
					v.flash_mesh->set_scale(Vector3(sc, sc, 0.75f + 0.6f * hash01(h + 2u)));
					v.flash_light->set_param(Light3D::PARAM_ENERGY, 4.0f + 3.0f * hash01(h + 3u));
				}
				v.last_flash = s.mg.flash;
				if (v.flash_mesh->is_visible() != flash) {
					v.flash_mesh->set_visible(flash);
				}
				// Hidden instead of energy 0, so an idle muzzle light costs nothing.
				if (v.flash_light->is_visible() != flash) {
					v.flash_light->set_visible(flash);
				}
				// Only a manned tower lights up: an empty one looked crewed while it never fires.
				const bool lit = night && s.powered && s.jobs_filled > 0;
				if (v.searchlight->is_visible() != lit) {
					v.searchlight->set_visible(lit);
					v.beam->set_visible(lit);
				}
				break;
			}
			case dp::Kind::Gate:
				v.gate_hinge->set_rotation(Vector3(0, s.gate_t * dp::PI * 0.5f, 0));
				break;
			case dp::Kind::Generator:
				if (v.smoke->is_emitting() != s.running) {
					v.smoke->set_emitting(s.running);
				}
				// Smoke drifts downwind (wind_dir = direction the wind blows towards).
				if (std::fabs(dp::wrap_angle(game_.wind_dir() - v.smoke_dir)) > 0.1f) {
					v.smoke_dir = game_.wind_dir();
					const dp::Vec2 d = dp::yaw_dir(v.smoke_dir);
					const float k = 0.25f + 0.6f * game_.wind();
					v.smoke->set_gravity(Vector3(d.x * k, 0.1f, d.y * k));
				}
				break;
			case dp::Kind::Field: {
				// Crops grow over the day (harvested overnight), flatten and brown when trampled.
				const float m = game_.clock.minutes;
				// Ripe through the night, fresh rows again at dawn.
				const float growth = game_.clock.is_night() ? 1.0f : std::clamp((m - dp::DAY_START_MIN) / (dp::NIGHT_START_MIN - dp::DAY_START_MIN), 0.0f, 1.0f);
				const float health = s.max_hp > 0.0f ? std::clamp(s.hp / s.max_hp, 0.0f, 1.0f) : 1.0f;
				const int state = static_cast<int>(growth * 20.0f) * 32 + static_cast<int>(health * 20.0f);
				if (state != v.crop_state) {
					v.crop_state = state;
					const float h = (0.12f + 0.88f * growth) * (0.15f + 0.85f * health);
					v.crops->set_scale(Vector3(1.0f, std::max(0.05f, h), 0.6f + 0.4f * growth));
					const Color young = hex(0x6E9A34), ripe = hex(0xB49A3E), flat = hex(0x5A4630);
					v.crop_mat->set_albedo(young.lerp(ripe, growth * growth).lerp(flat, 1.0f - health));
				}
				break;
			}
			case dp::Kind::Windmill: {
				// Rotor faces into the wind (upwind = wind_dir + PI) and spins with the wind speed.
				// Node calls only when something moved (wind direction drifts slowly; a calm or paused
				// rotor stands still).
				const float head_yaw = dp::wrap_angle(game_.wind_dir() + dp::PI);
				if (std::fabs(dp::wrap_angle(head_yaw - v.head_yaw)) > 0.002f) {
					v.head_yaw = head_yaw;
					v.head->set_rotation(Vector3(0, head_yaw, 0));
				}
				const float w = game_.wind();
				const float dspin = real_dt * static_cast<float>(time_scale_) * (w > 0.04f ? 1.0f + 7.0f * w : 0.0f);
				if (dspin > 0.0f) {
					v.spin = std::fmod(v.spin + dspin, 2.0f * dp::PI);
					v.rotor->set_rotation(Vector3(0, 0, v.spin));
				}
				// Aviation-red light at night, slow blink.
				const bool on = night && std::fmod(anim_time_, 2.0f) < 1.2f;
				if (v.beacon->is_visible() != on) {
					v.beacon->set_visible(on);
					v.beacon_mesh->set_visible(on);
				}
				break;
			}
			case dp::Kind::Battery: {
				// Status LED: green > 50 %, amber > 10 %, red below.
				const float f = s.charge / dp::BATTERY_KWH;
				const int state = f > 0.5f ? 2 : (f > 0.1f ? 1 : 0);
				if (state != v.led_state) {
					v.led_state = state;
					const Color c = state == 2 ? hex(0x3AD06A) : (state == 1 ? hex(0xFFB45A) : hex(0xF2664D));
					v.led_mat->set_albedo(c);
					v.led_mat->set_emission(c);
				}
				break;
			}
			case dp::Kind::Pole: {
				const bool lit = night && s.connected && any_running && pole_lamps < POLE_LAMPS_MAX;
				pole_lamps += lit ? 1 : 0;
				if (v.lamp->is_visible() != lit) {
					v.lamp->set_visible(lit);
				}
				break;
			}
			case dp::Kind::ResearchTent: {
				if (v.glow->is_visible() != night) {
					v.glow->set_visible(night);
				}
				const bool blink = night && std::fmod(anim_time_, 2.4f) < 0.25f;
				if (v.beacon_mesh->is_visible() != blink) {
					v.beacon_mesh->set_visible(blink);
				}
				break;
			}
			case dp::Kind::CommandPost:
				if (v.lamp->is_visible() != night) {
					v.lamp->set_visible(night);
				}
				if (v.site_forms) {
					// Construction: the bunker walls rise with progress (placeholder).
					const float pr = game_.hq_progress();
					if (std::fabs(pr - v.site_progress) > 0.005f) {
						v.site_progress = pr;
						v.site_forms->set_scale(Vector3(1.0f, std::max(0.05f, pr), 1.0f));
					}
				}
				break;
			case dp::Kind::Barracks:
				if (v.glow && v.glow->is_visible() != night) {
					v.glow->set_visible(night);
				}
				break;
			default:
				break;
		}
	}
	stat_pole_lamps_ = static_cast<uint32_t>(pole_lamps);
}

void DPWorld::update_zombies(float real_dt) {
	static const uint32_t CLOTHES[6] = { 0x4E4A3E, 0x3C4148, 0x5A4636, 0x46503C, 0x5E5A52, 0x3A3030 };
	const dp::Horde &h = game_.horde;
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	if (walk_prev_.size() < h.capacity()) {
		walk_prev_.resize(h.capacity(), 0.0f);
		walk_rate_.resize(h.capacity(), 0.0f);
	}
	float *p = zombies_.begin(h.alive_count);
	const int st = zombies_.stride();
	int k = 0;
	for (size_t i = 0; i < h.capacity() && k < h.alive_count; ++i) {
		if (!h.alive[i]) {
			continue;
		}
		// Gait speed from how fast the walk phase advances (2.2 rad per metre in the core):
		// shambling ~2.4 rad/s, jogging ~5.3 rad/s. Smoothed so the stride does not twitch.
		const float dph = h.anim[i] - walk_prev_[i];
		walk_prev_[i] = h.anim[i];
		if (sim_dt > 1e-4f && dph >= 0.0f && dph < 3.0f) {
			walk_rate_[i] += (dph / sim_dt - walk_rate_[i]) * std::min(1.0f, sim_dt * 4.0f);
		}
		const float jog = std::clamp((walk_rate_[i] - 3.0f) / 2.3f, 0.0f, 1.0f);
		const Vector3 o(h.x[i], ground(h.x[i], h.y[i]), h.y[i]);
		float *q = p + k * st;
		put_yaw(q, h.heading[i], Vector3(1, 1, 1), o);
		const uint32_t look = h.look[i];
		const float shade = 0.75f + 0.45f * hash01(look);
		const Color c = hex(CLOTHES[look % 6]);
		put_color(q, Color(c.r * shade, c.g * shade, c.b * shade, 1.0f));
		q[16] = h.anim[i];
		q[17] = h.attacking[i] ? 1.0f : 0.0f;
		q[18] = hash01(look * 2246822519u + 7u);
		q[19] = jog;
		++k;
	}
	zombies_.count = k;
	zombies_.end();
}

void DPWorld::update_survivors(float real_dt) {
	(void)real_dt;
	// Work clothes; gunners in olive. Survivors at home at night are not drawn.
	static const uint32_t CLOTHES[5] = { 0x3E5C7A, 0x8A6A3A, 0x6E7276, 0xB0562E, 0x4F5E3A };
	const std::vector<dp::Survivor> &svs = game_.survivors;
	float *p = survivors_mm_.begin(static_cast<int>(svs.size()));
	const int st = survivors_mm_.stride();
	int k = 0;
	for (const dp::Survivor &sv : svs) {
		if (sv.inside) {
			continue;
		}
		float x = sv.x, y = sv.y, lift = 0.0f, phase = sv.anim;
		const dp::Structure *job = sv.job >= 0 && sv.job < static_cast<int>(game_.structures.size())
				? &game_.structures[static_cast<size_t>(sv.job)]
				: nullptr;
		const bool gunner = job && job->kind == dp::Kind::MgNest;
		float heading = sv.heading, pose_a = 0.0f, pose_b = 0.0f;
		if (gunner && sv.at_job) {
			// On the deck behind the gun, facing where it points, hands on the spade grips: the
			// walker shader reaches the arms to (grip height, grip distance ahead) in its own
			// unscaled frame when custom.y < 0 (custom.y = -height, custom.w = distance).
			const bool ow = job->on_wall;
			const float behind = mg_gunner_behind(ow);
			const dp::Vec2 d = dp::yaw_dir(job->mg.yaw);
			const dp::Vec2 c = job->center();
			x = c.x - d.x * behind;
			y = c.y - d.y * behind;
			lift = ground(c.x, c.y) - ground(x, y) + mg_deck_height(ow, job->tier);
			phase = 0.0f;
			heading = job->mg.yaw;
			const float pitch = mg_gun_pitch(ow);
			const float grip_h = MG_PIVOT_ABOVE_DECK + MG_BARREL_ABOVE_PIVOT + MG_GRIP_ABOVE * std::cos(pitch) + MG_GRIP_BEHIND * std::sin(pitch);
			const float grip_d = behind - (MG_GRIP_BEHIND * std::cos(pitch) - MG_GRIP_ABOVE * std::sin(pitch));
			pose_a = -grip_h / 0.95f;
			pose_b = grip_d / 0.95f;
		}
		float *q = p + k * st;
		put_yaw(q, heading, Vector3(0.95f, 0.95f, 0.95f), Vector3(x, ground(x, y) + lift, y));
		const uint32_t look = static_cast<uint32_t>(sv.portrait);
		const Color c = gunner ? hex(0x4A5A30) : hex(CLOTHES[look % 5]);
		const float shade = 0.85f + 0.3f * hash01(look * 3u + 1u);
		put_color(q, Color(c.r * shade, c.g * shade, c.b * shade, 1.0f));
		q[16] = phase;
		q[17] = pose_a;
		q[18] = hash01(look * 2246822519u + 7u);
		q[19] = pose_b;
		++k;
	}
	survivors_mm_.count = k;
	survivors_mm_.end();
}

void DPWorld::update_tracers(float real_dt) {
	// Visual speed only (the hit is already resolved in the core): slow enough that a 7 m streak
	// is seen over several frames at 60 fps.
	const float speed = 170.0f; // m/s
	const float streak = 7.0f;
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	if (tracers_.size() > 256) {
		tracers_.erase(tracers_.begin(), tracers_.begin() + static_cast<long>(tracers_.size() - 256));
	}
	// Draw first, then advance: a new tracer shows on its first frame starting at the muzzle.
	float *p = tracers_mm_.begin(static_cast<int>(tracers_.size()));
	for (size_t i = 0; i < tracers_.size(); ++i) {
		const Tracer &t = tracers_[i];
		const float head = std::clamp(t.travelled + 0.9f, 0.0f, t.length);
		const float tail = std::clamp(t.travelled + 0.9f - streak, 0.0f, head - 0.05f);
		const Vector3 centre = t.origin + t.dir * ((head + tail) * 0.5f);
		put_dir(p + i * 12, t.dir, Vector3(1, 1, std::max(0.05f, head - tail)), centre);
	}
	tracers_mm_.end();
	for (size_t i = 0; i < tracers_.size();) {
		tracers_[i].travelled += speed * sim_dt;
		if (tracers_[i].travelled + 0.9f - streak >= tracers_[i].length) {
			tracers_[i] = tracers_.back();
			tracers_.pop_back();
		} else {
			++i;
		}
	}
}

void DPWorld::update_lighting() {
	if (!sun_ || !env_.is_valid()) {
		return;
	}
	const float m = game_.clock.minutes;
	auto sstep = [](float e0, float e1, float v) {
		const float t = std::clamp((v - e0) / (e1 - e0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	};
	// Daylight factor: 0 at night, 1 by day, smooth dawn/dusk.
	const float f = std::min(sstep(5.5f * 60.0f, 7.0f * 60.0f, m), 1.0f - sstep(19.0f * 60.0f, 20.5f * 60.0f, m));
	const float dusk = 4.0f * f * (1.0f - f);
	// Sun arc by day, a fixed high moon by night; blend the two by the daylight factor so the key
	// light never grazes the horizon (which made dusk pitch black) and shadows swing smoothly.
	const Vector3 moon_rot(-0.85f, 2.4f, 0);
	Vector3 sun_rot = moon_rot;
	if (m > 5.0f * 60.0f && m < 21.0f * 60.0f) {
		const float t = std::clamp((m - 5.5f * 60.0f) / (15.0f * 60.0f), 0.0f, 1.0f);
		const float elev = std::sin(t * dp::PI) * 1.05f + 0.2f;
		const float az = 1.2f - t * 2.4f;
		sun_rot = Vector3(-elev, az, 0);
	}
	sun_->set_rotation(moon_rot.lerp(sun_rot, f));
	// Night: a cool moonlit key plus the brand night ambient (#2A3A63), bright enough that walls,
	// structures and walkers read as silhouettes; warmth comes only from sodium lamps and fire.
	// Day: warm sun against a cooler, lower ambient for contrast; dusk tints everything orange.
	// Moon kept only slightly cool: a strongly blue key turned sand/road into purple-blue blotches.
	const Color moon(0.70f, 0.77f, 0.92f);
	const Color day(1.0f, 0.93f, 0.80f);
	const Color orange(1.0f, 0.58f, 0.32f);
	sun_->set_color(moon.lerp(day, f).lerp(orange, dusk * 0.7f));
	sun_->set_param(Light3D::PARAM_ENERGY, 0.5f + (1.55f - 0.5f) * f);
	// Night ambient: the brand night blue (#2A3A63) lifted and pulled towards neutral, so roofs and
	// faces turned away from the moon read as dark grey-blue instead of near-black.
	const Color amb_night = C_AMBIENT_NIGHT.lerp(Color(0.46f, 0.50f, 0.56f), 0.55f);
	const Color amb_day(0.52f, 0.58f, 0.66f);
	env_->set_ambient_light_color(amb_night.lerp(amb_day, f));
	env_->set_ambient_light_energy(1.15f - 0.65f * f);
	const Color sky = Color(0.025f, 0.04f, 0.075f).lerp(Color(0.56f, 0.62f, 0.66f), f).lerp(Color(0.60f, 0.40f, 0.30f), dusk * 0.5f);
	env_->set_bg_color(sky);
	env_->set_fog_density(0.0006f + 0.0016f * (1.0f - f)); // clear days, hazy nights
	if (m_zombie_.is_valid()) {
		m_zombie_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_survivor_.is_valid()) {
		m_survivor_->set_shader_parameter("night", 1.0f - f);
	}
	env_->set_fog_light_color(sky);
}

// ---------------------------------------------------------------- step 3c placeholders
// Minimal looks for the HQ bunker (and its construction site), barracks, supply helicopter, bodies
// and blood decals, so slice 3c is playable and testable. DesignPiet replaces these functions with
// the real models; nothing else depends on their insides.

namespace {

// Walker clothes colour from its look seed (same as update_zombies, so a body matches its walker).
Color walker_clothes(uint32_t look) {
	static const uint32_t CLOTHES[6] = { 0x4E4A3E, 0x3C4148, 0x5A4636, 0x46503C, 0x5E5A52, 0x3A3030 };
	const float shade = 0.75f + 0.45f * hash01(look);
	const Color c = hex(CLOTHES[look % 6]);
	return Color(c.r * shade, c.g * shade, c.b * shade, 1.0f);
}

// Row-major 3x4 transform from a basis and an origin (MultiMesh buffer layout).
void put_basis(float *p, const Basis &b, const Vector3 &o) {
	for (int r = 0; r < 3; ++r) {
		p[r * 4 + 0] = b.rows[r][0];
		p[r * 4 + 1] = b.rows[r][1];
		p[r * 4 + 2] = b.rows[r][2];
		p[r * 4 + 3] = o[r];
	}
}

constexpr float BUNKER_HEIGHT = 4.0f; // roof (helipad) height of the placeholder bunker

} // namespace

void DPWorld::make_command_post_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// The 2x2 post body (step 2 look), centred on `parent`.
	auto post_body = [&](Node3D *parent) {
		add_mesh(parent, box(Vector3(3.4f, 0.3f, 3.4f), m_concrete_), Vector3(0, 0.15f, 0));
		add_mesh(parent, box(Vector3(3.0f, 2.4f, 2.6f), m_olive_), Vector3(0, 1.5f, 0));
		add_mesh(parent, box(Vector3(3.3f, 0.15f, 2.9f), m_dark_metal_), Vector3(0, 2.78f, 0));
		add_mesh(parent, box(Vector3(0.9f, 1.8f, 0.06f), m_dark_metal_), Vector3(0.6f, 1.2f, 1.31f)); // door
		add_mesh(parent, cylinder(0.03f, 0.05f, 6.0f, m_dark_metal_, 6), Vector3(-1.2f, 5.8f, -1.0f)); // antenna
		for (int i = 0; i < 4; ++i) { // sandbags at the corners
			const float sx = (i & 1) ? 1.55f : -1.55f, sz = (i & 2) ? 1.55f : -1.55f;
			add_mesh(parent, box(Vector3(0.8f, 0.5f, 0.4f), m_sandbag_), Vector3(sx, 0.55f, sz), Vector3(0, (i & 1) ? 0.7f : -0.7f, 0));
		}
	};
	const float half = static_cast<float>(s.w) * dp::CELL * 0.5f;
	Vector3 lamp_pos(0, 3.6f, 1.6f);
	if (s.stage == 0) {
		post_body(root);
	} else if (s.stage == 1) {
		// Post where it stands, plus the construction site over the rest of the 4x4: a slab, walls
		// that rise with progress (update_structures scales `site_forms`) and a crane mast.
		const dp::CellPos pc = game_.hq_post_cell();
		const dp::Vec2 c = s.center();
		Node3D *post = memnew(Node3D);
		post->set_position(Vector3((static_cast<float>(pc.x) + 1.0f) * dp::CELL - c.x, 0, (static_cast<float>(pc.y) + 1.0f) * dp::CELL - c.y));
		root->add_child(post);
		post_body(post);
		add_mesh(root, box(Vector3(half * 2.0f, 0.2f, half * 2.0f), m_concrete_), Vector3(0, 0.1f, 0));
		v.site_forms = memnew(Node3D);
		root->add_child(v.site_forms);
		const float t = 0.35f; // wall thickness
		const Ref<BoxMesh> wall_x = box(Vector3(half * 2.0f - 0.2f, BUNKER_HEIGHT, t), m_concrete_);
		const Ref<BoxMesh> wall_z = box(Vector3(t, BUNKER_HEIGHT, half * 2.0f - 0.2f), m_concrete_);
		add_mesh(v.site_forms, wall_x, Vector3(0, BUNKER_HEIGHT * 0.5f, -half + 0.3f));
		add_mesh(v.site_forms, wall_x, Vector3(0, BUNKER_HEIGHT * 0.5f, half - 0.3f));
		add_mesh(v.site_forms, wall_z, Vector3(-half + 0.3f, BUNKER_HEIGHT * 0.5f, 0));
		add_mesh(v.site_forms, wall_z, Vector3(half - 0.3f, BUNKER_HEIGHT * 0.5f, 0));
		v.site_progress = -1.0f;
		const Ref<StandardMaterial3D> crane = make_mat(hex(0xD9A62B), 0.6f, 0.3f);
		add_mesh(root, box(Vector3(0.4f, 11.0f, 0.4f), crane), Vector3(-half + 0.5f, 5.5f, -half + 0.5f));
		add_mesh(root, box(Vector3(half * 2.0f, 0.3f, 0.3f), crane), Vector3(0.0f, 11.0f, -half + 0.5f));
	} else {
		// Bunker: low concrete block, sandbagged entrance south (+Z), antenna, roof helipad.
		add_mesh(root, box(Vector3(half * 2.0f - 0.2f, BUNKER_HEIGHT, half * 2.0f - 0.2f), m_concrete_), Vector3(0, BUNKER_HEIGHT * 0.5f, 0));
		add_mesh(root, box(Vector3(1.4f, 2.0f, 0.08f), m_dark_metal_), Vector3(0, 1.0f, half - 0.06f)); // door
		for (int i = -1; i <= 1; i += 2) {
			add_mesh(root, box(Vector3(0.6f, 0.9f, 1.4f), m_sandbag_), Vector3(i * 1.2f, 0.45f, half + 0.5f));
		}
		add_mesh(root, cylinder(0.04f, 0.06f, 7.0f, m_dark_metal_, 6), Vector3(-half + 0.6f, BUNKER_HEIGHT + 3.5f, -half + 0.6f));
		add_mesh(root, cylinder(2.6f, 2.6f, 0.05f, m_dark_metal_, 24), Vector3(0, BUNKER_HEIGHT + 0.03f, 0)); // helipad
		add_mesh(root, box(Vector3(0.3f, 0.02f, 2.2f), m_white_), Vector3(-0.6f, BUNKER_HEIGHT + 0.07f, 0)); // H
		add_mesh(root, box(Vector3(0.3f, 0.02f, 2.2f), m_white_), Vector3(0.6f, BUNKER_HEIGHT + 0.07f, 0));
		add_mesh(root, box(Vector3(1.2f, 0.02f, 0.3f), m_white_), Vector3(0, BUNKER_HEIGHT + 0.07f, 0));
		lamp_pos = Vector3(0, BUNKER_HEIGHT + 1.0f, half + 0.6f);
	}
	v.lamp = memnew(OmniLight3D);
	v.lamp->set_color(C_SODIUM);
	v.lamp->set_param(Light3D::PARAM_RANGE, 26.0f);
	v.lamp->set_param(Light3D::PARAM_ENERGY, 2.6f);
	v.lamp->set_position(lamp_pos);
	v.lamp->set_visible(false);
	root->add_child(v.lamp);
}

void DPWorld::make_barracks_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Long olive prefab hut along the long side of the footprint, door and windows lit at night.
	const float lx = static_cast<float>(s.w) * dp::CELL - 0.4f, lz = static_cast<float>(s.h) * dp::CELL - 0.4f;
	add_mesh(root, box(Vector3(lx + 0.2f, 0.2f, lz + 0.2f), m_concrete_), Vector3(0, 0.1f, 0));
	add_mesh(root, box(Vector3(lx, 2.4f, lz), m_olive_), Vector3(0, 1.4f, 0));
	add_mesh(root, box(Vector3(lx + 0.3f, 0.12f, lz + 0.3f), m_tin_), Vector3(0, 2.66f, 0));
	v.glow = memnew(Node3D);
	root->add_child(v.glow);
	const bool long_x = s.w >= s.h;
	for (int i = -1; i <= 1; ++i) {
		const Vector3 p = long_x ? Vector3(i * lx * 0.3f, 1.6f, lz * 0.5f + 0.02f) : Vector3(lx * 0.5f + 0.02f, 1.6f, i * lz * 0.3f);
		add_mesh(v.glow, box(long_x ? Vector3(0.6f, 0.4f, 0.04f) : Vector3(0.04f, 0.4f, 0.6f), m_lamp_glow_), p);
	}
	v.glow->set_visible(false);
}

void DPWorld::build_supply_heli() {
	// Medium transport helicopter placeholder: fuselage, tail boom, skids, main + tail rotor.
	heli_ = memnew(Node3D);
	heli_->set_name("SupplyHelicopter");
	content_->add_child(heli_);
	const Ref<StandardMaterial3D> body = make_mat(hex(0x3F4630), 0.7f, 0.2f);
	add_mesh(heli_, box(Vector3(2.0f, 2.0f, 5.0f), body), Vector3(0, 1.6f, 0));
	add_mesh(heli_, box(Vector3(0.5f, 0.6f, 5.0f), body), Vector3(0, 2.1f, 4.5f)); // tail boom (+Z = back)
	add_mesh(heli_, box(Vector3(0.12f, 1.4f, 1.0f), body), Vector3(0, 2.7f, 6.8f)); // fin
	for (int i = -1; i <= 1; i += 2) {
		add_mesh(heli_, box(Vector3(0.1f, 0.1f, 4.2f), m_dark_metal_), Vector3(i * 1.1f, 0.05f, 0)); // skids
		add_mesh(heli_, box(Vector3(0.08f, 0.6f, 0.08f), m_dark_metal_), Vector3(i * 1.1f, 0.35f, -1.0f));
		add_mesh(heli_, box(Vector3(0.08f, 0.6f, 0.08f), m_dark_metal_), Vector3(i * 1.1f, 0.35f, 1.0f));
	}
	heli_rotor_ = memnew(Node3D);
	heli_rotor_->set_position(Vector3(0, 2.8f, 0));
	heli_->add_child(heli_rotor_);
	add_mesh(heli_rotor_, box(Vector3(0.3f, 0.05f, 11.0f), m_dark_metal_), Vector3());
	add_mesh(heli_rotor_, box(Vector3(11.0f, 0.05f, 0.3f), m_dark_metal_), Vector3());
	heli_tail_rotor_ = memnew(Node3D);
	heli_tail_rotor_->set_position(Vector3(0.2f, 2.7f, 7.0f));
	heli_->add_child(heli_tail_rotor_);
	add_mesh(heli_tail_rotor_, box(Vector3(0.04f, 1.6f, 0.15f), m_dark_metal_), Vector3());
	// The crate / pallet it sets down (shown on the ground while the helicopter is there).
	heli_crate_ = add_mesh(content_, box(Vector3(1.4f, 0.9f, 1.4f), m_wood_), Vector3());
	heli_crate_->set_visible(false);
	heli_->set_visible(false);
	heli_spin_ = 0.0f;
}

void DPWorld::update_supply_heli(float real_dt) {
	if (!heli_) {
		return;
	}
	const dp::SupplyFlight &f = game_.supply_flight();
	const bool show = f.phase > 0;
	if (heli_->is_visible() != show) {
		heli_->set_visible(show);
	}
	const bool crate = show && f.phase >= 2 && !f.on_helipad;
	if (heli_crate_->is_visible() != crate) {
		heli_crate_->set_visible(crate);
	}
	if (!show) {
		return;
	}
	const float roof = f.on_helipad ? BUNKER_HEIGHT : 0.0f;
	const float base = ground(f.landing.x, f.landing.y) + roof;
	heli_->set_position(Vector3(f.x, base + f.alt, f.y));
	heli_->set_rotation(Vector3(0, f.yaw, 0)); // nose = -Z
	heli_spin_ = std::fmod(heli_spin_ + real_dt * static_cast<float>(time_scale_) * 24.0f, 2.0f * dp::PI);
	heli_rotor_->set_rotation(Vector3(0, heli_spin_, 0));
	heli_tail_rotor_->set_rotation(Vector3(heli_spin_ * 1.7f, 0, 0));
	if (crate) {
		const float off = f.crate ? 0.0f : 3.2f; // beside the skids in a landing zone, on the post for a drop
		heli_crate_->set_position(world_pos(f.landing.x + off, f.landing.y, f.crate ? 2.8f + 0.45f : 0.45f));
	}
}

void DPWorld::build_bodies() {
	if (m_decal_.is_null()) {
		m_decal_ = make_mat(hex(0x3A0A08), 1.0f);
		m_decal_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		m_decal_->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, make_puff_texture());
		m_decal_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		m_decal_->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	}
	// Bodies: the walker mesh and shader (clothes and skin from the same look data), no shadows.
	bodies_mm_.init(content_, walker_mesh_, true, false, dp::BODY_MAX, false, true);
	Ref<PlaneMesh> quad;
	quad.instantiate();
	quad->set_size(Vector2(1.0f, 1.0f));
	quad->set_material(m_decal_);
	decals_mm_.init(content_, quad, true, false, dp::DECAL_MAX, false, false);
}

void DPWorld::update_bodies() {
	if (!bodies_mm_.inst) {
		return;
	}
	// Lying flat: the walker's up axis (+Y) turned to point along its heading (face down), then
	// lowered so the torso rests on the ground; it sinks over the last BODY_SINK_S seconds.
	const std::vector<dp::Body> &bodies = game_.bodies();
	float *p = bodies_mm_.begin(static_cast<int>(bodies.size()));
	const int st = bodies_mm_.stride();
	int k = 0;
	const Basis lie = Basis(Vector3(1, 0, 0), -dp::PI * 0.5f);
	for (const dp::Body &b : bodies) {
		if (!b.active) {
			continue;
		}
		float *q = p + k * st;
		const Basis basis = Basis(Vector3(0, 1, 0), b.yaw) * lie;
		put_basis(q, basis, world_pos(b.x, b.y, 0.14f - 0.5f * b.sink()));
		put_color(q, walker_clothes(b.look));
		q[16] = 0.0f;
		q[17] = 0.0f;
		q[18] = hash01(b.look * 2246822519u + 7u);
		q[19] = 0.0f;
		++k;
	}
	bodies_mm_.count = k;
	bodies_mm_.end();
	const std::vector<dp::Decal> &decals = game_.decals();
	float *dq = decals_mm_.begin(static_cast<int>(decals.size()));
	const int ds = decals_mm_.stride();
	k = 0;
	for (const dp::Decal &d : decals) {
		if (!d.active) {
			continue;
		}
		float *q = dq + k * ds;
		put_yaw(q, d.yaw, Vector3(d.size * 1.6f, 1.0f, d.size), world_pos(d.x, d.y, 0.04f));
		put_color(q, Color(1, 1, 1, 0.85f * d.alpha()));
		++k;
	}
	decals_mm_.count = k;
	decals_mm_.end();
}

} // namespace godot
