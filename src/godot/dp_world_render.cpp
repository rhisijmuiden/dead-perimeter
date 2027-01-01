// DPWorld rendering: terrain, trees, houses, walls, structures, zombies, tracers, lighting.
// Primitive meshes + StandardMaterial3D only (no external assets).
#include "dp_world.h"
#include "core/crenels.h"
#include "dp_buildings.h"
#include "dp_mesh.h"
#include "dp_people.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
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
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/torus_mesh.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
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
// Searchlights (phase 5): cool white xenon, so the beams read as light, not as fire, against the
// warm sodium lamps and the blue night.
const Color C_SEARCH = hex(0xDCE8FF);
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

// Adds a merged MeshBuilder model (dp_mesh.h) as one mesh instance.
MeshInstance3D *add_built(Node3D *parent, const MeshBuilder &mb, const Ref<Material> &mat, const Vector3 &pos = Vector3(), bool shadows = true) {
	if (mb.v.is_empty()) {
		return nullptr;
	}
	MeshInstance3D *mi = add_mesh(parent, mb.build(mat), pos);
	if (!shadows) {
		mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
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

// Walker / survivor / body / soldier shaders and meshes: dp_people.cpp.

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

// Light shaft (searchlights, headlights; phase 5): a ray-marched volume, not a cone skin. The mesh is
// a bounding cone along local +Y (CylinderMesh: narrow end at the lamp, rotated so +Y points down the
// beam), drawn back faces only without the depth test, so every pixel is shaded once whether the
// camera is outside or inside the beam. Per pixel the view ray is clipped to the bounding cylinder,
// the beam's length and the scene depth, then `steps` jittered samples integrate a gaussian density
// across the beam (r0 / r1 = its 1/e^2.2 radius at the lamp / far end, mesh units) that falls off
// along it and is broken up by slow drifting dust. No polygon edge shows from any angle, the shaft
// ends softly where it meets the ground, and close to the eye it thins out instead of filling the
// screen. Additive, saturating (1 - exp), fog disabled (the night fog volume adds its own glow).
const char *BEAM_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, depth_test_disabled, cull_front, shadows_disabled, fog_disabled;
uniform vec4 col : source_color = vec4(0.84, 0.9, 1.0, 1.0);
uniform float energy = 0.5;
uniform float height = 28.0;
uniform float r0 = 0.16;
uniform float r1 = 4.94;
uniform float bound = 1.45; // mesh radius / visual radius
uniform int steps = 10;
uniform float dust = 0.5;
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D depth_tex : hint_depth_texture, filter_nearest;
global uniform float dp_thermal; // gunner thermal view: light shafts carry no heat
varying vec3 lamp_v;
varying vec3 axis_v;
varying float scale_v;
void vertex() {
	lamp_v = (MODELVIEW_MATRIX * vec4(0.0, -0.5 * height, 0.0, 1.0)).xyz;
	axis_v = (MODELVIEW_MATRIX * vec4(0.0, 0.5 * height, 0.0, 1.0)).xyz - lamp_v;
	scale_v = length(MODELVIEW_MATRIX[0].xyz);
}
void fragment() {
	float d = texture(depth_tex, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(SCREEN_UV, d) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, d);
#endif
	vec4 vpos = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
	float t_scene = length(vpos.xyz / vpos.w);
	vec3 rd = normalize(VERTEX);
	float L = length(axis_v);
	vec3 ax = axis_v / max(L, 1e-4);
	vec3 oc = -lamp_v; // camera relative to the lamp
	float so = dot(oc, ax), sd = dot(rd, ax);
	// Bounding cylinder (the cone's widest radius) ...
	float R = r1 * bound * scale_v;
	vec3 rp = rd - ax * sd;
	vec3 op = oc - ax * so;
	float qa = max(dot(rp, rp), 1e-6), qb = dot(rp, op), qc = dot(op, op) - R * R;
	float disc = qb * qb - qa * qc;
	if (disc <= 0.0) {
		discard;
	}
	float sq = sqrt(disc);
	float t0 = (-qb - sq) / qa, t1 = (-qb + sq) / qa;
	// ... the beam's length ...
	if (abs(sd) > 1e-5) {
		float ta = -so / sd, tb = (L - so) / sd;
		t0 = max(t0, min(ta, tb));
		t1 = min(t1, max(ta, tb));
	} else if (so < 0.0 || so > L) {
		discard;
	}
	// ... the cone where the density is not yet nil (2.2 radii), so the samples are not spread over
	// the whole cylinder: near the thin lens end they mostly missed the core and the few hits made a
	// bright dotted streak. Inside the double cone: f(t) >= 0; the slab keeps only the front nappe.
	{
		float k = 2.2 * scale_v * (r1 - r0) / max(L, 1e-4); // tan of the cone's half angle
		float s_apex = -r0 * L / max(r1 - r0, 1e-4);
		vec3 co = oc - ax * s_apex;
		float cos2 = 1.0 / (1.0 + k * k);
		float cs_ = dot(co, ax);
		float a = sd * sd - cos2, b = sd * cs_ - cos2 * dot(rd, co), c = cs_ * cs_ - cos2 * dot(co, co);
		float dc = b * b - a * c;
		if (dc <= 0.0) {
			if (a < 0.0) {
				discard;
			}
		} else if (abs(a) > 1e-6) {
			float sc = sqrt(dc);
			float ta = (-b - sc) / a, tb = (-b + sc) / a;
			float lo = min(ta, tb), hi = max(ta, tb);
			if (a < 0.0) {
				t0 = max(t0, lo);
				t1 = min(t1, hi);
			} else if (t1 <= lo || t0 >= hi) {
				// whole segment already outside [lo, hi]: inside the cone
			} else if (t0 < lo) {
				t1 = lo;
			} else {
				t0 = max(t0, hi);
			}
		}
	}
	// ... the eye and whatever the beam hits.
	t0 = max(t0, 0.0);
	t1 = min(t1, t_scene);
	if (t1 <= t0) {
		discard;
	}
	int n = max(steps, 2);
	float dt = (t1 - t0) / float(n);
	float jit = fract(52.9829189 * fract(dot(FRAGCOORD.xy, vec2(0.06711056, 0.00583715))));
	vec3 cam_w = INV_VIEW_MATRIX[3].xyz;
	vec3 rd_w = (INV_VIEW_MATRIX * vec4(rd, 0.0)).xyz;
	float sum = 0.0;
	for (int i = 0; i < n; i++) {
		float t = t0 + (float(i) + jit) * dt;
		vec3 q = oc + rd * t;
		float s = dot(q, ax);
		float u = clamp(s / max(L, 1e-4), 0.0, 1.0);
		float rad = (r0 + (r1 - r0) * u) * scale_v;
		vec3 perp = q - ax * s;
		float x2 = dot(perp, perp) / max(rad * rad, 1e-6);
		// Brightest at the lens, thinning with the spread, gone by the far end.
		float along = smoothstep(0.0, 0.04, u) * (1.0 - smoothstep(0.45, 1.0, u)) / (1.0 + 4.0 * u);
		float g = exp(-2.2 * x2) * along * smoothstep(0.4, 4.0, t);
		vec3 pw = cam_w + rd_w * t;
		float m = textureLod(noise_tex, pw.xz * 0.23 + vec2(pw.y * 0.11, TIME * 0.012), 1.0).r;
		sum += g * (1.0 - dust + dust * 2.0 * m * m);
	}
	sum *= dt;
	// Camera inside the shaft: everything in view lies along the beam and the integral grows long,
	// so the haze would veil the whole screen. Thin it by how deep inside the beam the eye is.
	float cs = clamp(so / max(L, 1e-4), 0.0, 1.0);
	float crad = (r0 + (r1 - r0) * cs) * scale_v;
	float cin = exp(-2.2 * dot(op, op) / max(crad * crad, 1e-6)) * step(-1.0, so) * step(so, L);
	ALBEDO = col.rgb * energy * (1.0 - exp(-sum * 0.35)) * (1.0 - 0.8 * cin) * (1.0 - dp_thermal);
}
)";

// Sky (phase 5): seen only from low angles (inside-the-beam views, the map edge), but it must not be
// a flat black band behind the tree line. Horizon haze in the depth-fog colour (so distant ground
// and sky meet without a seam), a darker zenith, the moon with a cold glow (or the sun's warm glow
// by day) in the key light's direction, and stars at night, not in the reflection cubemap. No TIME:
// the radiance map is only re-rendered when the colours move (dusk and dawn).
const char *SKY_SHADER = R"(
shader_type sky;
uniform vec3 zenith : source_color = vec3(0.02, 0.03, 0.06);
uniform vec3 horizon : source_color = vec3(0.085, 0.105, 0.15);
uniform float night = 1.0;
float hash13(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}
void sky() {
	vec3 d = normalize(EYEDIR);
	float h = d.y;
	vec3 col = mix(horizon, zenith, smoothstep(-0.02, 0.5, h));
	col = mix(col, horizon * 0.7, smoothstep(0.0, -0.25, h)); // below the horizon: haze over the land
	if (LIGHT0_ENABLED) {
		float c = max(dot(d, LIGHT0_DIRECTION), 0.0);
		vec3 moon = vec3(0.78, 0.86, 1.0);
		vec3 sun = vec3(1.0, 0.9, 0.75);
		vec3 lc = mix(sun, moon, night);
		col += lc * (pow(c, 900.0) * 0.12 + pow(c, 60.0) * 0.05 + pow(c, 8.0) * 0.025) * mix(4.0, 1.0, night);
		if (!AT_CUBEMAP_PASS) {
			col += moon * smoothstep(0.99985, 0.99992, c) * 2.2 * night; // the disc
		}
	}
	if (!AT_CUBEMAP_PASS && night > 0.01 && h > 0.0) {
		vec3 p = d * 260.0;
		vec3 cell = floor(p);
		float r = hash13(cell);
		if (r > 0.965) {
			vec3 sp = cell + 0.5 + (vec3(hash13(cell + 7.1), hash13(cell + 3.7), hash13(cell + 1.3)) - 0.5) * 0.6;
			float dd = length(p - sp);
			float tw = (r - 0.965) / 0.035;
			col += vec3(0.85, 0.9, 1.0) * exp(-dd * dd * 18.0) * (0.15 + 0.85 * tw * tw) * 0.6 * night * smoothstep(0.0, 0.25, h);
		}
	}
	COLOR = col;
}
)";

Ref<ShaderMaterial> shader_mat(const String &code) {
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(code);
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	return m;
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
// Light shaft bounding meshes are this much wider than the visible shaft (gaussian tails fit inside).
constexpr float BEAM_BOUND = 1.45f;

// Pole lamps lit at the same time (each is an OmniLight3D; see make_visual).
constexpr int POLE_LAMPS_MAX = 16;
constexpr float POLE_LAMP_ENERGY = 1.8f;
// Real shadows for the local lights nearest the camera focus, per preset (Low .. Ultra).
constexpr int SHADOW_LIGHTS_Q[4] = { 0, 0, 1, 3 }; // ~0.25-0.33 ms per shadowed light on an RTX 3060 (phase 5 GPU check)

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
	{
		Ref<Shader> sh;
		sh.instantiate();
		sh->set_code(SKY_SHADER);
		m_sky_.instantiate();
		m_sky_->set_shader(sh);
		Ref<Sky> sky;
		sky.instantiate();
		sky->set_material(m_sky_);
		sky->set_radiance_size(Sky::RADIANCE_SIZE_64);
		sky->set_process_mode(Sky::PROCESS_MODE_QUALITY);
		env_->set_sky(sky);
	}
	env_->set_background(Environment::BG_SKY);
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
	// Searchlight: a ray-marched light shaft in the night air (BEAM_SHADER).
	m_beam_ = shader_mat(BEAM_SHADER);
	m_beam_->set_shader_parameter("col", C_SEARCH);
	m_beam_->set_shader_parameter("energy", 0.32f);
	m_beam_->set_shader_parameter("height", BEAM_LENGTH);
	m_beam_->set_shader_parameter("r0", 0.12f);
	m_beam_->set_shader_parameter("r1", BEAM_LENGTH * std::tan(BEAM_HALF_ANGLE * dp::DEG));
	m_beam_->set_shader_parameter("bound", BEAM_BOUND);
	m_beam_->set_shader_parameter("steps", 10);
	m_beam_->set_shader_parameter("noise_tex", look_.noise_texture());
	m_smoke_ = make_mat(Color(1, 1, 1, 1), 1.0f);
	m_smoke_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	m_smoke_->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, make_puff_texture());
	m_smoke_->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	// Lit (wrapped diffuse, no specular, no received shadows): black soot by day, dark blue-grey under
	// the moon and bright where a lamp or searchlight hits it (albedo gain per time of day in
	// update_lighting), instead of an unshaded black hole at night.
	m_smoke_->set_shading_mode(BaseMaterial3D::SHADING_MODE_PER_PIXEL);
	m_smoke_->set_diffuse_mode(BaseMaterial3D::DIFFUSE_LAMBERT_WRAP);
	m_smoke_->set_specular_mode(BaseMaterial3D::SPECULAR_DISABLED);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_DONT_RECEIVE_SHADOWS, true);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_DISABLE_FOG, true); // fog lit it up grey; diesel soot stays black
	m_smoke_->set_billboard_mode(BaseMaterial3D::BILLBOARD_PARTICLES);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true);
	// Walkers: humanoid mesh animated in the vertex shader (walk phase per instance), clothes from
	// the instance colour, a faint cold self-light and rim at night for readable silhouettes.
	// Graphics phase 7: the dead move with hand-keyed clips from the bone animation texture
	// (people::walker_anim, docs/ARCHITECTURE.md "Walker animation (VAT)"); without it, procedurally.
	const people::WalkerAnim &anim = people::walker_anim();
	m_zombie_ = shader_mat(people::walker_shader_code(false, &anim));
	m_zombie_->set_shader_parameter("night", 0.0f);
	m_zombie_->set_shader_parameter("night_tint", hex(0x8FA0B8));
	// Far LOD walkers: same look without the per-pixel noise (grime / blood / tear masks).
	m_zombie_far_ = shader_mat(people::walker_shader_code(true, &anim));
	m_zombie_far_->set_shader_parameter("night", 0.0f);
	m_zombie_far_->set_shader_parameter("night_tint", hex(0x8FA0B8));
	if (anim.ok) {
		if (walker_anim_tex_.is_null()) {
			walker_anim_tex_ = ImageTexture::create_from_image(anim.img);
		}
		m_zombie_->set_shader_parameter("anim_tex", walker_anim_tex_);
		m_zombie_far_->set_shader_parameter("anim_tex", walker_anim_tex_);
	}
	// Survivors: same humanoid mesh and shader, upright pose and living skin.
	m_survivor_ = shader_mat(people::walker_shader_code());
	m_survivor_->set_shader_parameter("night", 0.0f);
	m_survivor_->set_shader_parameter("night_tint", hex(0xFFD9A0));
	m_survivor_->set_shader_parameter("upright", 1.0f);
	// Graphics phase 7 item 4: survivors walk, hurry, idle and work with hand-keyed clips
	// (people::survivor_anim); the gunners at their guns keep the procedural shader (arms on the grips).
	const people::HumanClips &sanim = people::survivor_anim();
	survivor_vat_ = sanim.ok;
	m_survivor_vat_ = shader_mat(people::survivor_shader_code(&sanim));
	m_survivor_vat_->set_shader_parameter("night", 0.0f);
	m_survivor_vat_->set_shader_parameter("night_tint", hex(0xFFD9A0));
	m_survivor_vat_->set_shader_parameter("upright", 1.0f);
	if (sanim.ok) {
		if (survivor_anim_tex_.is_null()) {
			survivor_anim_tex_ = ImageTexture::create_from_image(sanim.img);
		}
		m_survivor_vat_->set_shader_parameter("anim_tex", survivor_anim_tex_);
	}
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
	// Air wing: runway edge lights (night) and gunship shell streaks.
	m_strip_light_ = make_mat(hex(0xFFE7A8), 0.5f);
	m_strip_light_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_strip_light_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_strip_light_->set_albedo(Color(1, 1, 1));
	m_shell_streak_ = make_mat(hex(0xFFC870), 0.5f);
	m_shell_streak_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_shell_streak_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	m_shell_streak_->set_albedo(Color(1.0f, 0.8f, 0.45f, 0.85f));
	// Step 3c models: merged meshes with sRGB vertex colours (same palette as the flat materials).
	m_model_ = make_mat(Color(1, 1, 1), 0.92f);
	m_model_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_model_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
	m_glass_ = make_mat(hex(0x1A1F22), 0.15f, 0.4f);
	// Weathering overlay on the house-style building materials (dp_look.cpp).
	for (const Ref<StandardMaterial3D> &m : { m_concrete_, m_wood_, m_sandbag_, m_model_, m_canvas_, m_tin_ }) {
		look_.weather(m);
	}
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

	// World look (dp_look.cpp): biome maps, grass/clutter chunks, trees, fog volume, graphics preset.
	look_.build(content_, game_);
	look_.set_quality(look_.quality(), nullptr, env_.ptr(), sun_, is_inside_tree() ? get_viewport() : nullptr);
	build_terrain_mesh();
	build_water_mesh();
	build_houses();
	build_stations();
	build_plant();

	Ref<Material> vcol = m_vcol_;

	if (wall_meshes_[1].node.is_null()) {
		walls::build(wall_meshes_, scaffold_meshes_, scaffold_shadow_meshes_, look_.noise_texture());
		walls::set_detail(wall_meshes_, look_.quality());
	}
	// Visible wall meshes cast no shadow; low-poly inset proxies do (walls::TierMeshes), the
	// upgrade scaffolds too (standards, platforms, netting).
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
		for (int var = 0; var < walls::CAP_VARIANTS; ++var) {
			for (int side = 0; side < 2; ++side) {
				MMBatch &cb = wall_cap_[t][var][side];
				cb = MMBatch();
				if (wall_meshes_[t].cap[var][side].is_valid()) {
					cb.init(content_, wall_meshes_[t].cap[var][side], true, false, 0, false, true);
				}
			}
		}
	}
	for (int i = 0; i < SCAFFOLD_SIZES; ++i) {
		scaffold_[i].init(content_, scaffold_meshes_[i], true, false, 0, false, true);
		init_shadow(scaffold_sh_[i], scaffold_shadow_meshes_[i]);
	}
	seen_upgrades_ = ~0ull;
	Ref<BoxMesh> chunk = box(Vector3(0.7f, 0.25f, 0.5f), vcol);
	rubble_.init(content_, chunk, true, false);

	lines_.init(content_, box(Vector3(0.035f, 0.035f, 1.0f), m_cable_), false, false);
	tracers_mm_.init(content_, box(Vector3(0.09f, 0.09f, 1.0f), m_tracer_), false, false);

	if (walker_mesh_.is_null()) {
		walker_mesh_ = people::make_walker_mesh(m_zombie_);
		walker_far_mesh_ = people::make_walker_mesh(m_zombie_, 1);
		flash_mesh_ = make_flash_mesh(m_flash_);
		beam_mesh_ = cylinder(BEAM_LENGTH * std::tan(BEAM_HALF_ANGLE * dp::DEG) * BEAM_BOUND, 0.4f, BEAM_LENGTH, m_beam_, 16);
		// Caps on: from inside the bounding cone (or looking into its open end) the far cap is the
		// back face that carries the shaft; without it the view through the open end had no haze.
	}
	// No shadows from walkers: 2,000 of them doubled the primitive count for little visual gain
	// under a high camera; the night key light is too soft to sell them anyway.
	zombies_.init(content_, walker_mesh_, true, false, 2048, true, true); // GDD target: 2,000 visible
	zombies_far_.init(content_, walker_far_mesh_, true, false, 2048, true, true);
	zombies_far_.inst->set_material_override(m_zombie_far_);
	survivors_mm_.init(content_, walker_mesh_, true, true, 64, true, true);
	survivors_mm_.inst->set_material_override(m_survivor_);
	survivors_vat_mm_.init(content_, walker_mesh_, true, true, 64, true, true);
	survivors_vat_mm_.inst->set_material_override(m_survivor_vat_);
	survivors_vat_mm_.end(); // zero visible until the VAT path fills it (stays hidden on fallback)
	survivor_clip_.clear();
	walk_prev_.clear();
	walk_rate_.clear();
	walk_gait_.clear();
	walk_attack_.clear();
	walk_idle_.clear();
	tracers_mm_.double_buffer = true;
	build_bodies(); // step 3c models (end of file)
	build_supply_heli();
	build_soldiers(); // step 3d models (end of file)
	build_troop_heli();
	build_air_support(); // air support (end of file)
	build_attack_helis(); // air wing (end of file)
	build_gunship(); // air wing: Spectre gunship (end of file)
	build_detect(); // step 3e models (end of file)
	build_vehicles(); // step 3f models (end of file)
	build_clearing(); // forest clearing (end of file)
	build_trenches(); // trenches (end of file)
	init_fx(); // FX: pooled effects (dp_fx.cpp)
	build_fx2(); // graphics phase 6: collapses, ruins, shell streaks (dp_world_fx2.cpp)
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
	mesh->surface_set_material(0, look_.terrain_material()); // procedural ground (dp_look.cpp)
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name("Terrain");
	mi->set_mesh(mesh);
	content_->add_child(mi);

	// Land beyond the map edge (phase 5): the boundary extruded outwards in rings (4 m .. 700 m),
	// flat at the edge height (kept above the water), drawn with the terrain material, whose biome
	// map clamps at the border, so the edge biome simply carries on into the night haze. The old
	// flat dark plane below the terrain read as a black band with the edge trees cut out against it.
	struct Edge {
		float x, z, nx, nz;
	};
	std::vector<Edge> loop;
	const float MW = static_cast<float>(W) * dp::CELL, MH = static_cast<float>(H) * dp::CELL;
	auto side = [&](int n, float x0, float z0, float dx, float dz, float nx, float nz) {
		for (int i = 0; i <= n; ++i) {
			loop.push_back({ x0 + dx * static_cast<float>(i), z0 + dz * static_cast<float>(i), nx, nz });
		}
	};
	const float C = dp::CELL;
	side(W, 0.0f, 0.0f, C, 0.0f, 0.0f, -1.0f);
	loop.push_back({ MW, 0.0f, 1.0f, -1.0f });
	side(H, MW, 0.0f, 0.0f, C, 1.0f, 0.0f);
	loop.push_back({ MW, MH, 1.0f, 1.0f });
	side(W, MW, MH, -C, 0.0f, 0.0f, 1.0f);
	loop.push_back({ 0.0f, MH, -1.0f, 1.0f });
	side(H, 0.0f, MH, 0.0f, -C, -1.0f, 0.0f);
	loop.push_back({ 0.0f, 0.0f, -1.0f, -1.0f });
	loop.push_back(loop.front());
	static const float RING[] = { 0.0f, 4.0f, 14.0f, 40.0f, 120.0f, 700.0f };
	constexpr int NR = static_cast<int>(sizeof(RING) / sizeof(RING[0]));
	PackedVector3Array sv, sn;
	PackedInt32Array si;
	const int NL = static_cast<int>(loop.size());
	for (int i = 0; i < NL; ++i) {
		const Edge &e = loop[static_cast<size_t>(i)];
		const int cx = std::clamp(static_cast<int>(std::lround(e.x / C)), 0, W), cz = std::clamp(static_cast<int>(std::lround(e.z / C)), 0, H);
		const float h = t.corner(cx, cz);
		for (int r = 0; r < NR; ++r) {
			const float y = r == 0 ? h : std::max(h, t.water_level + 0.35f);
			sv.push_back(Vector3(e.x + e.nx * RING[r], y, e.z + e.nz * RING[r]));
			sn.push_back(Vector3(0, 1, 0));
		}
	}
	for (int i = 0; i + 1 < NL; ++i) {
		for (int r = 0; r + 1 < NR; ++r) {
			const int a0 = i * NR + r, a1 = a0 + 1, b0 = (i + 1) * NR + r, b1 = b0 + 1;
			si.append(a0);
			si.append(b0);
			si.append(a1);
			si.append(a1);
			si.append(b0);
			si.append(b1);
		}
	}
	Array sa;
	sa.resize(Mesh::ARRAY_MAX);
	sa[Mesh::ARRAY_VERTEX] = sv;
	sa[Mesh::ARRAY_NORMAL] = sn;
	sa[Mesh::ARRAY_INDEX] = si;
	Ref<ArrayMesh> skirt;
	skirt.instantiate();
	skirt->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, sa);
	skirt->surface_set_material(0, look_.terrain_material());
	MeshInstance3D *sk = memnew(MeshInstance3D);
	sk->set_name("Skirt");
	sk->set_mesh(skirt);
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
	mesh->surface_set_material(0, look_.water_material()); // animated water (dp_look.cpp)
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name("Water");
	mi->set_mesh(mesh);
	mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	content_->add_child(mi);
}

void DPWorld::build_houses() {
	// Merged per house (dp_buildings.cpp): plinth, walls, tiled gable roof with overhang, gutters,
	// downpipes, chimney, framed windows (some boarded up), door with porch, a few props. One
	// model draw call plus one for the panes; m_model_ carries the weathering overlay.
	static const uint32_t WALLS[4] = { 0x8A8172, 0x6F6A60, 0x7D5E4B, 0x5E6258 };
	static const uint32_t ROOFS[3] = { 0x5A2E26, 0x3B3C3E, 0x4A3B30 };
	for (const dp::House &h : game_.terrain.houses) {
		const float wx = static_cast<float>(h.w) * dp::CELL, wz = static_cast<float>(h.h) * dp::CELL;
		const float cx = static_cast<float>(h.x) * dp::CELL + wx * 0.5f, cz = static_cast<float>(h.y) * dp::CELL + wz * 0.5f;
		const float gy = game_.terrain.corner(h.x, h.y);
		Node3D *root = memnew(Node3D);
		root->set_position(Vector3(cx, gy, cz));
		content_->add_child(root);
		MeshBuilder mb, glass;
		bld::house(mb, glass, wx, wz, h.roof_height, hex(WALLS[h.color_seed % 4]), hex(ROOFS[(h.color_seed >> 8) % 3]), static_cast<uint32_t>(h.color_seed));
		add_built(root, mb, m_model_);
		add_built(root, glass, m_glass_, Vector3(), false);
	}
}

// Petrol stations: shop, forecourt with pumps under a canopy (dp_buildings.cpp), and a flag that goes
// up once the station is claimed.
void DPWorld::build_stations() {
	station_flags_.clear();
	static const float YAW[4] = { 0.0f, 0.5f * dp::PI, dp::PI, -0.5f * dp::PI }; // model +Z to the road
	for (size_t i = 0; i < game_.terrain.stations.size(); ++i) {
		const dp::PetrolStation &s = game_.terrain.stations[i];
		const dp::Vec2 c = s.center();
		Node3D *root = memnew(Node3D);
		root->set_position(Vector3(c.x, game_.terrain.corner(s.x, s.y), c.y));
		root->set_rotation(Vector3(0, YAW[s.side & 3], 0));
		content_->add_child(root);
		MeshBuilder mb, glass, flag;
		bld::petrol_station(mb, glass, static_cast<uint32_t>(s.x * 131 + s.y));
		add_built(root, mb, m_model_);
		add_built(root, glass, m_glass_, Vector3(), false);
		bld::station_flag(flag);
		Node3D *f = memnew(Node3D);
		root->add_child(f);
		add_built(f, flag, m_model_);
		f->set_visible(false);
		station_flags_.push_back(f);
	}
}

void DPWorld::update_stations() {
	for (size_t i = 0; i < station_flags_.size() && i < game_.petrol_sites().size(); ++i) {
		const bool on = game_.petrol_sites()[i].claimed;
		if (station_flags_[i]->is_visible() != on) {
			station_flags_[i]->set_visible(on);
		}
	}
}

// The coal plant (one merged model) and the pylons of the old high-voltage line, standing or fallen.
void DPWorld::build_plant() {
	plant_root_ = plant_flag_ = plant_lamps_ = nullptr;
	plant_puff_t_ = 0.0f;
	pylon_vis_.clear();
	const dp::CoalPlant &p = game_.terrain.plant;
	if (!p.exists()) {
		return;
	}
	const float cx = (static_cast<float>(p.x) + 0.5f * static_cast<float>(p.w)) * dp::CELL, cz = (static_cast<float>(p.y) + 0.5f * static_cast<float>(p.h)) * dp::CELL;
	plant_root_ = memnew(Node3D);
	plant_root_->set_position(Vector3(cx, ground(cx, cz), cz));
	content_->add_child(plant_root_);
	MeshBuilder mb, glass, lamps, flag;
	bld::coal_plant(mb, glass, static_cast<uint32_t>(p.x * 131 + p.y));
	bld::mirror(mb, p.flip_x, p.flip_y);
	bld::mirror(glass, p.flip_x, p.flip_y);
	add_built(plant_root_, mb, m_model_);
	add_built(plant_root_, glass, m_glass_, Vector3(), false);
	plant_lamps_ = memnew(Node3D);
	plant_root_->add_child(plant_lamps_);
	bld::coal_plant_lamps(lamps);
	bld::mirror(lamps, p.flip_x, p.flip_y);
	add_built(plant_lamps_, lamps, m_lamp_glow_, Vector3(), false);
	plant_lamps_->set_visible(false);
	plant_flag_ = memnew(Node3D);
	plant_flag_->set_position(Vector3(p.flip_x ? 15.0f : -7.0f, 16.0f, p.flip_y ? 9.0f : -5.0f)); // on the boiler house roof
	plant_root_->add_child(plant_flag_);
	bld::station_flag(flag);
	add_built(plant_flag_, flag, m_model_);
	plant_flag_->set_visible(false);
	const std::vector<dp::OldPylon> &line = game_.terrain.pylons;
	for (size_t i = 0; i < line.size(); ++i) {
		const dp::Vec2 c = line[i].center(), a = i == 0 ? p.gantry() : line[i - 1].center(), b = i + 1 < line.size() ? line[i + 1].center() : c;
		const float yaw = std::atan2(b.x - a.x, b.y - a.y); // cross-arms square to the line
		const float g = ground(c.x, c.y);
		PylonVisual v;
		v.standing = memnew(Node3D);
		v.standing->set_position(Vector3(c.x, g, c.y));
		v.standing->set_rotation(Vector3(0, yaw, 0));
		content_->add_child(v.standing);
		MeshBuilder up;
		bld::pylon(up, 2, false);
		add_built(v.standing, up, m_model_);
		// Fallen: the same tower on its side, lying along the ground, its feet torn out of the footing.
		const float fall = yaw + ((line[i].x * 7 + line[i].y) % 5 - 2) * 0.5f + 0.5f * dp::PI, len = 15.0f;
		const float ex = c.x + std::sin(fall) * len, ez = c.y + std::cos(fall) * len;
		const float drop = std::atan2(ground(ex, ez) + 0.5f - (g + 0.9f), len);
		v.fallen = memnew(Node3D);
		v.fallen->set_position(Vector3(c.x, g + 0.9f, c.y));
		v.fallen->set_basis(Basis(Vector3(0, 1, 0), fall) * Basis(Vector3(1, 0, 0), 0.5f * dp::PI - drop) * Basis(Vector3(0, 1, 0), 0.35f));
		content_->add_child(v.fallen);
		MeshBuilder down;
		bld::pylon(down, 2, false);
		add_built(v.fallen, down, m_model_);
		pylon_vis_.push_back(v);
	}
}

void DPWorld::update_plant_visuals(float dt) {
	if (!plant_root_) {
		return;
	}
	auto show = [](Node3D *n, bool on) {
		if (n->is_visible() != on) {
			n->set_visible(on);
		}
	};
	const dp::PlantSite &p = game_.plant();
	show(plant_flag_, p.held);
	show(plant_lamps_, p.on);
	for (size_t i = 0; i < pylon_vis_.size() && i < game_.pylons().size(); ++i) {
		show(pylon_vis_[i].standing, game_.pylons()[i].standing);
		show(pylon_vis_[i].fallen, !game_.pylons()[i].standing);
	}
	plant_puff_t_ += dt; // 0 while paused
	if (plant_puff_t_ < 0.28f) {
		return;
	}
	plant_puff_t_ = 0.0f;
	if (p.on) { // chimney smoke, steam over the cooling tower
		const Vector3 o = plant_root_->get_position(), k(game_.terrain.plant.flip_x ? -1.0f : 1.0f, 1.0f, game_.terrain.plant.flip_y ? -1.0f : 1.0f);
		fx_.stack_puff(o + k * Vector3(bld::PLANT_STACK[0], bld::PLANT_STACK[1], bld::PLANT_STACK[2]), false);
		fx_.stack_puff(o + k * Vector3(bld::PLANT_TOWER[0], bld::PLANT_TOWER[1], bld::PLANT_TOWER[2]), true);
	}
}

// ---------------------------------------------------------------- dynamic rebuilds

void DPWorld::rebuild_trees() {
	look_.rebuild_trees(game_); // chunked pine/broadleaf batches with shadow proxies (dp_look.cpp)
}

// trees_version moved. When every bump since the last look came from forest-clearing batches, only
// the chunks with newly felled cells are rebuilt (trees, grass, biome map); anything else (a building
// or road in a forest, a new map) rebuilds every tree batch as before. Felled cells always get their
// grass and biome map refreshed, also when a full tree rebuild runs alongside.
void DPWorld::sync_trees() {
	const uint32_t bumps = game_.trees_version - seen_trees_;
	const uint32_t flushes = game_.clear_flushes() - seen_clear_flushes_;
	seen_trees_ = game_.trees_version;
	seen_clear_flushes_ = game_.clear_flushes();
	const std::vector<int> &cut = game_.cleared_cells();
	const size_t done = std::min(game_.cleared_flushed(), cut.size());
	if (seen_cleared_ > done) {
		seen_cleared_ = 0; // a new game emptied the list
	}
	const bool only_clearing = seen_trees_valid_ && bumps == flushes && bumps > 0;
	seen_trees_valid_ = true;
	if (seen_cleared_ < done) {
		const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
		look_.forest_cleared(game_, cut.data() + seen_cleared_, done - seen_cleared_);
		stat_forest_usec_ = Time::get_singleton()->get_ticks_usec() - t0;
		stat_forest_cells_ = static_cast<int64_t>(done - seen_cleared_);
		++stat_forest_updates_;
		seen_cleared_ = done;
	}
	if (!only_clearing) {
		const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
		rebuild_trees();
		stat_trees_usec_ = Time::get_singleton()->get_ticks_usec() - t0;
	}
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
	static thread_local std::vector<Inst> caps[WALL_TIER_COUNT + 1][walls::CAP_VARIANTS][2];
	for (int t = 0; t <= WALL_TIER_COUNT; ++t) {
		segs[t][0].clear();
		segs[t][1].clear();
		nodes[t].clear();
		for (auto &cv : caps[t]) {
			cv[0].clear();
			cv[1].clear();
		}
	}
	auto is_wallish = [&](int x, int y) {
		const dp::Structure *s = game_.structure_at({ x, y });
		return s && (s->kind == dp::Kind::Wall || s->kind == dp::Kind::Gate || dp::is_wall_mount(*s) || is_vehicle_gate(s));
	};
	// Wall mounts (MG stand, CIWS) keep drawing the wall they sit on.
	auto draws_wall = [](const dp::Structure &s) { return s.kind == dp::Kind::Wall || dp::is_wall_mount(s); };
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
		range.seed = hash01(static_cast<uint32_t>(s.x) * 73856093u ^ static_cast<uint32_t>(s.y) * 19349663u);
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
			// Walkway end cap at this joint (see walls::TierMeshes::cap): a railing where the
			// walkway stops, a ladder up to a much higher one, a step block under a slightly
			// higher end. Same tier: the walkways simply continue.
			const float wh = walkway_height(t);
			if (wh > 0.0f) {
				int var = -1;
				if (!ns || !draws_wall(*ns)) {
					var = 0; // gate, vehicle gate
				} else if (clamp_tier(ns->tier) != t) {
					const float dh = walkway_height(clamp_tier(ns->tier)) - wh;
					if (walkway_height(clamp_tier(ns->tier)) <= 0.0f || dh < -0.35f) {
						var = 0;
					} else if (dh > 1.0f) {
						var = 1;
					} else if (dh < 0.0f) {
						var = 2;
					}
				}
				if (var >= 0 && wall_meshes_[t].cap[var][0].is_valid()) {
					Inst ci;
					ci.o = Vector3(c.x + hx, he, c.y + hy);
					ci.yaw = li.yaw;
					ci.shear = 0.0f;
					ci.c[0] = 0.0f;
					ci.c[1] = range.seed;
					ci.c[2] = 0.0f;
					ci.c[3] = 0.0f;
					caps[t][var][li.flipped ? 0 : 1].push_back(ci); // edge at local -Z unless flipped
				}
			}
			if (!have_node_yaw && !diag) {
				node_yaw = li.yaw;
				have_node_yaw = true;
			}
		}
		if (!have_node_yaw) {
			bool f = false;
			node_yaw = inward_yaw(dp::PI * 0.25f, cpx - c.x, cpy - c.y, f);
		}
		// Dead end: close the walkway at the cell centre (own walkway towards the only link).
		int only_link = -1;
		for (int k = 0; k < 8; ++k) {
			if (mask & (1 << k)) {
				only_link = only_link == -1 ? k : -2;
			}
		}
		if (walkway_height(t) > 0.0f && only_link >= 0) {
			const int k = only_link;
			const LinkInfo &li = info_cache[si][static_cast<size_t>(k)];
			if (wall_meshes_[t].cap[0][0].is_valid()) {
				Inst ci;
				ci.o = Vector3(c.x, hc, c.y);
				ci.yaw = li.yaw;
				ci.shear = 0.0f;
				ci.c[0] = 0.0f;
				ci.c[1] = range.seed;
				ci.c[2] = 0.0f;
				ci.c[3] = 0.0f;
				caps[t][0][li.flipped ? 1 : 0].push_back(ci);
			}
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
		for (int var = 0; var < walls::CAP_VARIANTS; ++var) {
			for (int side = 0; side < 2; ++side) {
				if (wall_cap_[t][var][side].mm.is_valid()) {
					MMBatch none;
					write(wall_cap_[t][var][side], none, caps[t][var][side]);
				}
			}
		}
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
		if (s.kind != dp::Kind::Wall && !dp::is_wall_mount(s)) {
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
				if (n && (n->kind == dp::Kind::Wall || n->kind == dp::Kind::Gate || is_vehicle_gate(n) || n->kind == dp::Kind::MgNest || (n->kind == dp::Kind::Ciws && n->on_wall) || ((n->kind == dp::Kind::MotionSensor || n->kind == dp::Kind::Searchlight) && n->on_wall))) {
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
		MMBatch &sh = scaffold_sh_[i];
		if (sh.mm.is_valid()) {
			float *ps = sh.begin(static_cast<int>(per[i].size()));
			std::copy(p, p + static_cast<int64_t>(per[i].size()) * b.stride(), ps);
			sh.end();
		}
	}
}

namespace {

// Height a power cable must keep above the ground where it crosses this structure: walls, gates
// and wall-mounted kit need the wall top plus a margin, and on walkway tiers a soldier's head
// room above the deck. 0 = cables may pass (ground buildings are not checked).
float cable_obstacle_height(const dp::Structure &s) {
	const bool gate = s.kind == dp::Kind::Gate || is_vehicle_gate(&s);
	if (s.kind != dp::Kind::Wall && !gate && !dp::is_wall_mount(s)) {
		return 0.0f;
	}
	const int t = s.tier > 0 ? s.tier : 3;
	float h = wall_top_height(t) + 0.3f;
	const float deck = walkway_height(t);
	if (deck > 0.0f) {
		h = std::max(h, deck + 2.0f);
	}
	return gate ? std::max(h, 3.6f) : h;
}

struct CableDsu {
	std::vector<int> p;
	explicit CableDsu(size_t n) : p(n) {
		for (size_t i = 0; i < n; ++i) {
			p[i] = static_cast<int>(i);
		}
	}
	int find(int x) {
		while (p[static_cast<size_t>(x)] != x) {
			x = p[static_cast<size_t>(x)] = p[static_cast<size_t>(p[static_cast<size_t>(x)])];
		}
		return x;
	}
	bool unite(int a, int b) {
		a = find(a);
		b = find(b);
		if (a == b) {
			return false;
		}
		p[static_cast<size_t>(a)] = b;
		return true;
	}
};

} // namespace

float DPWorld::cable_max_sag(const Vector3 &a, const Vector3 &b, int sa, int sb) const {
	// Samples the straight line between the attach points every half metre; returns how far the
	// middle may sag before the cable dips into a wall / walkway it crosses, or -1 when even a
	// taut cable would pass through one.
	const dp::Structure *ea = carrier_structure(sa);
	const dp::Structure *eb = carrier_structure(sb);
	const float dx = b.x - a.x, dz = b.z - a.z;
	const int n = std::max(2, static_cast<int>(std::ceil(std::sqrt(dx * dx + dz * dz) / 0.5f)));
	float smax = 1e9f;
	for (int i = 1; i < n; ++i) {
		const float t = static_cast<float>(i) / static_cast<float>(n);
		const float x = a.x + dx * t, z = a.z + dz * t;
		const dp::Structure *s = game_.structure_at({ static_cast<int>(std::floor(x / dp::CELL)), static_cast<int>(std::floor(z / dp::CELL)) });
		if (!s || s == ea || s == eb) {
			continue;
		}
		const float h = cable_obstacle_height(*s);
		if (h <= 0.0f) {
			continue;
		}
		const float clear = a.y + (b.y - a.y) * t - (ground(x, z) + h);
		if (clear < 0.0f) {
			return -1.0f;
		}
		smax = std::min(smax, clear / (4.0f * t * (1.0f - t)));
	}
	return smax;
}

void DPWorld::rebuild_power_lines() {
	// The core links every carrier pair within reach (that is the real grid); drawing all of them
	// is a web. Draw a tidy subset: a minimum spanning forest over the carrier links (short spans
	// first, spans that have to hop a wall only when nothing else joins the two parts), plus each
	// consumer's drop. Spans sag as a parabola, less where they cross a wall, and spans that would
	// cut through a wall or walkway even pulled taut are left out.
	struct Span {
		Vector3 a, b;
		int na, nb; // power node indices
		float w, sag;
	};
	std::vector<Span> carrier, drawn;
	const size_t nn = game_.power_nodes.size();
	for (const dp::PowerLink &l : game_.power_links) {
		if (l.a < 0 || l.b < 0 || static_cast<size_t>(l.a) >= nn || static_cast<size_t>(l.b) >= nn) {
			continue;
		}
		Span sp;
		sp.na = l.a;
		sp.nb = l.b;
		const int sa = game_.power_node_struct[static_cast<size_t>(l.a)];
		const int sb = game_.power_node_struct[static_cast<size_t>(l.b)];
		sp.a = attach_point(sa);
		sp.b = attach_point(sb);
		const float d = Vector2(sp.b.x - sp.a.x, sp.b.z - sp.a.z).length();
		const float room = cable_max_sag(sp.a, sp.b, sa, sb);
		if (room < 0.0f) {
			continue; // would run through a wall: not drawn
		}
		sp.sag = std::min(0.15f + d * 0.03f, room);
		const bool consumer = game_.power_nodes[static_cast<size_t>(l.a)].role == dp::PowerRole::Consumer ||
				game_.power_nodes[static_cast<size_t>(l.b)].role == dp::PowerRole::Consumer;
		if (consumer) {
			drawn.push_back(sp);
		} else {
			sp.w = d + (room < 1e8f ? 6.0f : 0.0f); // prefer spans that do not hop a wall
			carrier.push_back(sp);
		}
	}
	std::sort(carrier.begin(), carrier.end(), [](const Span &x, const Span &y) { return x.w < y.w; });
	CableDsu dsu(nn);
	for (const Span &sp : carrier) {
		if (dsu.unite(sp.na, sp.nb)) {
			drawn.push_back(sp);
		}
	}
	constexpr int SEGS = 4;
	float *p = lines_.begin(static_cast<int>(drawn.size()) * SEGS);
	for (size_t i = 0; i < drawn.size(); ++i) {
		const Span &sp = drawn[i];
		Vector3 prev = sp.a;
		for (int k = 1; k <= SEGS; ++k) {
			const float t = static_cast<float>(k) / static_cast<float>(SEGS);
			const Vector3 cur = sp.a.lerp(sp.b, t) - Vector3(0, 4.0f * sp.sag * t * (1.0f - t), 0);
			const Vector3 d = cur - prev;
			put_dir(p + (i * SEGS + static_cast<size_t>(k - 1)) * 12, d, Vector3(1, 1, d.length()), (prev + cur) * 0.5f);
			prev = cur;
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
	v.level = s.level;
	if (s.kind == dp::Kind::Wall || s.kind == dp::Kind::None) {
		return v; // walls are batched
	}
	Node3D *root = memnew(Node3D);
	v.root = root;
	const dp::Vec2 c = s.center(); // footprint centre (multi-cell structures)
	// Wall guns stand on a sponson just outside the wall face (core mount offset).
	root->set_position(world_pos(c.x + s.mount_ox, c.y + s.mount_oy));
	content_->add_child(root);
	if (is_vehicle_gate(&s)) { // step 3f (end of file); not a switch case: the kind may not exist
		make_vehicle_gate_visual(v, root, index);
		return v;
	}

	switch (s.kind) {
		case dp::Kind::MgNest: {
			// MG tower: timber legs with steel X-braces, a plank deck with a sandbag parapet, the gun
			// on a pintle and a searchlight beside it, so the muzzle sits well above the wall. On a
			// wall cell it is a lower steel stand straddling the wall (the wall panels stay drawn).
			// Static parts are one merged model (dp_buildings.cpp); turret, gun and lamp stay nodes.
			const bool ow = s.on_wall;
			const float deck = mg_deck_height(ow, s.tier);
			const bool sp = ow && (s.mount_ox != 0.0f || s.mount_oy != 0.0f); // on a sponson: legs to the ground
			const float leg = sp ? 0.55f : mg_leg_offset(ow, s.tier); // leg offset from the pivot
			const float base = sp ? 0.0f : mg_leg_base(ow, s.tier); // tier 7: the stand sits on the wall top
			const uint32_t seed = static_cast<uint32_t>(s.x) * 73856093u ^ static_cast<uint32_t>(s.y) * 19349663u;
			{
				MeshBuilder mb;
				bld::mg_tower(mb, ow, deck, leg, base, MG_PIVOT_ABOVE_DECK, seed);
				if (sp) {
					bld::sponson(mb, Vector3(-s.mount_ox, 0, -s.mount_oy), deck - 0.1f);
				}
				if (!ow) {
					bld::ground_ao(mb, 0.0f, 0.8f, 0.62f);
				}
				add_built(root, mb, m_model_);
			}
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
			{
				MeshBuilder mb;
				bld::mg_gun(mb, MG_GRIP_ABOVE, MG_GRIP_BEHIND); // spade grips where the gunner's hands go
				add_built(gun, mb, m_model_);
			}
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
			{
				MeshBuilder br, lm;
				bld::mg_lamp_bracket(br);
				add_built(turret, br, m_model_);
				bld::mg_lamp(lm);
				add_built(lamp, lm, m_model_);
			}
			// Cool white with a soft-edged pool (spot attenuation > 1 rolls the edge off); the fog
			// volume only gets a little of it, the shaft mesh draws the beam.
			v.searchlight = memnew(SpotLight3D);
			v.searchlight->set_color(C_SEARCH);
			v.searchlight->set_param(Light3D::PARAM_RANGE, 62.0f);
			v.searchlight->set_param(Light3D::PARAM_SPOT_ANGLE, BEAM_HALF_ANGLE + 4.0f);
			v.searchlight->set_param(Light3D::PARAM_SPOT_ATTENUATION, 1.25f);
			v.searchlight->set_param(Light3D::PARAM_ATTENUATION, 0.6f);
			v.searchlight->set_param(Light3D::PARAM_ENERGY, 22.0f);
			v.searchlight->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, 0.35f);
			v.searchlight->set_param(Light3D::PARAM_SHADOW_BIAS, 0.04f);
			// A little ahead of the lens: with shadows on (light budget) the lamp's own housing
			// must not shadow the beam.
			v.searchlight->set_position(Vector3(0, 0, -0.4f));
			v.searchlight->set_visible(false);
			lamp->add_child(v.searchlight);
			// Visible beam: cone along the lamp's -Z, narrow end at the lens.
			v.beam = add_mesh(lamp, beam_mesh_, Vector3(0, 0, -0.12f - BEAM_LENGTH * 0.5f), Vector3(-dp::PI * 0.5f, 0, 0));
			v.beam->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			v.beam->set_visible(false);
			break;
		}
		case dp::Kind::Generator: {
			{
				MeshBuilder mb;
				bld::generator(mb);
				add_built(root, mb, m_model_);
			}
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
			ramp->add_point(0.06f, Color(0.012f, 0.012f, 0.012f, 0.88f));
			ramp->add_point(0.4f, Color(0.025f, 0.025f, 0.025f, 0.62f));
			ramp->add_point(0.75f, Color(0.04f, 0.04f, 0.04f, 0.3f));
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
			{
				MeshBuilder mb;
				if (s.level > 0) {
					bld::pylon(mb, s.level); // building levels: power pylon / HV pylon
				} else {
					bld::pole(mb);
				}
				add_built(root, mb, m_model_);
			}
			// Many poles: cheap lights. Short range, faded out with distance, at most POLE_LAMPS_MAX
			// lit at once (update_structures); shadows only for the nearest few (light budget). A warm
			// pool on the ground under a glowing lamp; flickers while the grid is short of power.
			v.lamp = memnew(OmniLight3D);
			v.lamp->set_color(C_SODIUM);
			v.lamp->set_param(Light3D::PARAM_RANGE, 8.0f);
			v.lamp->set_param(Light3D::PARAM_ENERGY, POLE_LAMP_ENERGY);
			v.lamp->set_param(Light3D::PARAM_ATTENUATION, 1.3f);
			v.lamp->set_param(Light3D::PARAM_SIZE, 0.15f);
			v.lamp->set_param(Light3D::PARAM_SHADOW_BIAS, 0.06f);
			v.lamp->set_shadow_mode(OmniLight3D::SHADOW_DUAL_PARABOLOID);
			v.lamp->set_shadow(false);
			v.glow = memnew(Node3D);
			v.glow->set_visible(false);
			root->add_child(v.glow);
			add_mesh(v.glow, box(Vector3(0.12f, 0.025f, 0.26f), m_lamp_glow_), Vector3(0, 6.435f, -0.2f));
			v.flicker_seed = hash01(static_cast<uint32_t>(s.x * 7919 + s.y * 104729)) * 100.0f;
			v.lamp->set_enable_distance_fade(true);
			v.lamp->set_distance_fade_begin(90.0f);
			v.lamp->set_distance_fade_length(30.0f);
			v.lamp->set_position(Vector3(0, 6.3f, -0.3f));
			v.lamp->set_visible(false);
			root->add_child(v.lamp);
			break;
		}
		case dp::Kind::Gate: {
			root->set_rotation(Vector3(0, s.gate_yaw, 0));
			{
				MeshBuilder mb;
				bld::gate_frame(mb);
				add_built(root, mb, m_model_);
			}
			Node3D *hinge = memnew(Node3D);
			hinge->set_position(Vector3(0, 0, 0.88f));
			root->add_child(hinge);
			{
				MeshBuilder mb;
				bld::gate_leaf(mb, s.tier);
				add_built(hinge, mb, m_model_);
			}
			v.gate_hinge = hinge;
			v.tier = s.tier;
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
			MeshBuilder mb, glass;
			bld::farmhouse(mb, glass, W, H);
			add_built(root, mb, m_model_);
			add_built(root, glass, m_glass_, Vector3(), false);
			break;
		}
		case dp::Kind::Warehouse: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			{
				MeshBuilder mb;
				bld::warehouse(mb, W, H, s.w >= s.h);
				add_built(root, mb, m_model_);
			}
			break;
		}
		case dp::Kind::Stairs: { // Reinder 2026-12-20: timber steps up to the walkway beside it
			static const int N4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			int dx = 0, dy = -1;
			float top = 2.3f;
			for (const auto &d : N4) {
				const dp::Structure *n = game_.structure_at({ s.x + d[0], s.y + d[1] });
				if (n && n->kind == dp::Kind::MgNest && n->on_wall) {
					dx = d[0];
					dy = d[1];
					top = mg_deck_height(true, n->tier);
					break;
				}
				if (n && n->kind == dp::Kind::Wall && walkway_height(n->tier) > 0.0f) {
					dx = d[0];
					dy = d[1];
					top = walkway_height(n->tier);
					break;
				}
			}
			const int steps = std::max(4, static_cast<int>(std::ceil(top / 0.38f)));
			const float run = dp::CELL / static_cast<float>(steps), width = 1.3f;
			for (int i = 0; i < steps; ++i) {
				const float h = top * static_cast<float>(i + 1) / static_cast<float>(steps);
				const float along = -dp::CELL * 0.5f + (static_cast<float>(i) + 0.5f) * run;
				const Vector3 size = dx != 0 ? Vector3(run, h, width) : Vector3(width, h, run);
				add_mesh(root, box(size, m_wood_), Vector3(static_cast<float>(dx) * along, h * 0.5f, static_cast<float>(dy) * along));
			}
			// Hand rails on both sides, from the foot to the walkway.
			const Vector3 side = dx != 0 ? Vector3(0, 0, width * 0.5f) : Vector3(width * 0.5f, 0, 0);
			const float len = std::sqrt(dp::CELL * dp::CELL + top * top);
			const float pitch = std::atan2(top, dp::CELL);
			for (int k = -1; k <= 1; k += 2) {
				Vector3 rot = dx != 0 ? Vector3(0, 0, static_cast<float>(dx) * pitch) : Vector3(-static_cast<float>(dy) * pitch, 0, 0);
				const Vector3 size = dx != 0 ? Vector3(len, 0.08f, 0.08f) : Vector3(0.08f, 0.08f, len);
				add_mesh(root, box(size, m_wood_), side * static_cast<float>(k) + Vector3(0, top * 0.5f + 0.9f, 0), rot);
			}
			break;
		}
		case dp::Kind::RadioMast: { // balance pass 2
			MeshBuilder mb;
			bld::radio_mast(mb);
			add_built(root, mb, m_model_);
			break;
		}
		case dp::Kind::SupplyDepot: { // balance pass 1
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			MeshBuilder mb;
			bld::supply_depot(mb, W, H, static_cast<uint32_t>(s.x) * 73856093u ^ static_cast<uint32_t>(s.y) * 19349663u);
			add_built(root, mb, m_model_);
			break;
		}
		case dp::Kind::WaterTower: {
			{
				MeshBuilder mb;
				bld::water_tower(mb);
				add_built(root, mb, m_model_);
			}
			break;
		}
		case dp::Kind::Tent: {
			const float W = static_cast<float>(s.w) * dp::CELL, H = static_cast<float>(s.h) * dp::CELL;
			{
				MeshBuilder mb;
				if (s.level >= 2) {
					bld::prefab_hut(mb, W, H); // building levels: 12 beds
				} else {
					bld::tent(mb, W, H, s.level == 1 ? 2.7f : 1.9f); // large tent: 8 beds
				}
				add_built(root, mb, m_model_);
			}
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
			{
				MeshBuilder mb;
				bld::hand_pump(mb);
				add_built(root, mb, m_model_);
			}
			break;
		}
		case dp::Kind::WaterPump: {
			{
				MeshBuilder mb;
				bld::water_pump(mb);
				add_built(root, mb, m_model_);
			}
			break;
		}
		case dp::Kind::Windmill: {
			// Level 0/1: lattice mast (four tapered legs with braces), level 2: tubular wind-turbine
			// tower. The nacelle on top turns into the wind and carries a three-blade rotor; bigger
			// levels scale the head + rotor (blade 2.5 m -> 4 m -> 6.5 m).
			const int lvl = std::clamp(s.level, 0, dp::BUILDING_LEVEL_MAX);
			const float mast = lvl == 0 ? 8.0f : (lvl == 1 ? 13.0f : 20.0f);
			const float head_scale = lvl == 0 ? 1.0f : (lvl == 1 ? 1.6f : 2.6f);
			{
				MeshBuilder mb;
				if (lvl < 2) {
					bld::windmill_mast(mb, mast);
				} else {
					bld::turbine_tower(mb, mast);
				}
				add_built(root, mb, m_model_);
			}
			v.head = memnew(Node3D);
			v.head->set_position(Vector3(0, mast + 0.2f * head_scale, 0));
			v.head->set_scale(Vector3(head_scale, head_scale, head_scale));
			root->add_child(v.head);
			{
				MeshBuilder mb;
				bld::windmill_head(mb);
				add_built(v.head, mb, m_model_);
			}
			v.rotor = memnew(Node3D);
			v.rotor->set_position(Vector3(0, 0, -0.55f)); // rotor faces local -Z (into the wind)
			v.head->add_child(v.rotor);
			add_mesh(v.rotor, cylinder(0.12f, 0.16f, 0.3f, m_dark_metal_, 8), Vector3(), Vector3(dp::PI * 0.5f, 0, 0)); // hub
			Ref<ArrayMesh> blade_mesh;
			{
				MeshBuilder mb;
				bld::windmill_blade(mb);
				blade_mesh = mb.build(m_model_);
			}
			for (int b = 0; b < 3; ++b) {
				Node3D *arm = memnew(Node3D);
				arm->set_rotation(Vector3(0, 0, static_cast<float>(b) * 2.0f * dp::PI / 3.0f));
				v.rotor->add_child(arm);
				add_mesh(arm, blade_mesh, Vector3(), Vector3(0, 0.25f, 0));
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
			{
				MeshBuilder mb;
				bld::battery(mb);
				add_built(root, mb, m_model_);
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
		case dp::Kind::Ciws:
			make_ciws_visual(v, root, s); // step 3d models (end of file)
			break;
		case dp::Kind::MortarPit: // artillery (end of file)
		case dp::Kind::Howitzer:
			make_artillery_visual(v, root, s);
			break;
		case dp::Kind::Helipad: // air wing (end of file)
			make_helipad_visual(v, root, s);
			break;
		case dp::Kind::Airstrip: // air wing (end of file)
			make_airstrip_visual(v, root, s);
			break;
		case dp::Kind::MotionSensor: // step 3e models (end of file)
			make_sensor_visual(v, root, s);
			break;
		case dp::Kind::DroneStation:
			make_drone_station_visual(v, root, s);
			break;
		case dp::Kind::RadarTower:
			make_radar_visual(v, root, s);
			break;
		case dp::Kind::Searchlight: // power-grid pass (end of file)
			make_searchlight_visual(v, root, s);
			break;
		case dp::Kind::Garage: // step 3f models (end of file)
		case dp::Kind::HeavyHangar:
			make_vehicle_bay_visual(v, root, s);
			break;
		default:
			break;
	}
	return v;
}

void DPWorld::rebuild_structure_visuals() {
	const size_t n = game_.structures.size();
	for (size_t i = n; i < visuals_.size(); ++i) {
		if (visuals_[i].root && !start_collapse(visuals_[i])) {
			visuals_[i].root->queue_free();
		}
	}
	visuals_.resize(n);
	for (size_t i = 0; i < n; ++i) {
		const dp::Structure &s = game_.structures[i];
		StructVisual &v = visuals_[i];
		if (v.kind == s.kind && v.x == s.x && v.y == s.y && v.on_wall == s.on_wall && v.rot == s.rotation && v.tier == (s.on_wall ? s.tier : 0) &&
				v.stage == s.stage && v.level == s.level) {
			continue;
		}
		if (v.root && !start_collapse(v)) { // phase 6: a destroyed building's model comes down first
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
		sync_trees();
	}
	const bool structs_changed = seen_structures_ != game_.structures_version;
	if (structs_changed) {
		seen_structures_ = game_.structures_version;
		rebuild_structure_visuals();
		const uint64_t tw = Time::get_singleton()->get_ticks_usec();
		look_.structures_changed(game_); // worn ground, grass folds away under structures
		stat_worn_usec_ = Time::get_singleton()->get_ticks_usec() - tw;
		++stat_worn_updates_;
	}
	// A finished upgrade only changes a wall's tier (same layout): rebuild the wall geometry, nothing else.
	if (structs_changed || seen_wall_tiers_ != game_.walls_tier_version) {
		seen_wall_tiers_ = game_.walls_tier_version;
		if (!structs_changed) {
			rebuild_structure_visuals(); // wall-mounted MG towers / CIWS rise with the wall under them (diffed by tier)
		}
		// Vehicle gate posts follow the tier of the walls beside them.
		for (size_t i = 0; i < visuals_.size() && i < game_.structures.size(); ++i) {
			StructVisual &gv = visuals_[i];
			const dp::Structure &gs = game_.structures[i];
			const bool stale = (is_vehicle_gate(&gs) && gv.vg_tier != vehicle_gate_wall_tier(static_cast<int>(i)))
					|| (gs.kind == dp::Kind::Gate && gv.kind == dp::Kind::Gate && gv.tier != gs.tier); // upgraded gate
			if (gv.root && stale) {
				gv.root->queue_free();
				gv = make_visual(static_cast<int>(i));
			}
		}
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
	update_soldiers(real_dt); // step 3d models (before the tracers: rifle tracers start at its muzzles)
	update_vehicle_visuals(real_dt); // step 3f models
	update_outpost_visuals(real_dt);
	update_stations(); // flags of claimed petrol stations
	update_plant_visuals(real_dt * static_cast<float>(time_scale_));
	update_tracers(real_dt);
	update_supply_heli(real_dt);
	update_troop_heli(real_dt);
	update_air_support(real_dt); // air support: scout helicopter, decoy beacons
	update_attack_helis(real_dt); // air wing: attack helicopters
	{
		const uint64_t g0 = Time::get_singleton()->get_ticks_usec();
		update_gunship_visual(real_dt); // air wing: Spectre gunship
		stat_gunship_usec_ = Time::get_singleton()->get_ticks_usec() - g0;
	}
	update_detect_visuals(real_dt); // step 3e
	update_clearing_visuals(); // forest clearing: stakes on marked cells, stumps on felled ones
	update_trench_visuals(); // trenches: string outlines on marked cells, pits on dug ones
	update_bodies();
	const uint64_t tfx = Time::get_singleton()->get_ticks_usec();
	update_fx(real_dt); // FX: dp_fx.cpp
	stat_fx_usec_ = Time::get_singleton()->get_ticks_usec() - tfx;
	update_lighting();
	stat_sync_usec_ = Time::get_singleton()->get_ticks_usec() - t0;
}

void DPWorld::update_structures(float real_dt) {
	const bool night = game_.clock.is_night();
	bool any_running = false;
	for (const dp::Structure &s : game_.structures) {
		any_running = any_running || (s.kind == dp::Kind::Generator && s.running);
	}
	int pole_lamps = 0;
	// Brown-out: lamps flicker while the generators and wind cannot carry the demand, or the fuel
	// is nearly gone (0 = steady .. 1 = struggling).
	const float demand = game_.power_demand(), produced = game_.power_produced();
	float strain = demand > 0.1f ? std::clamp((demand - produced) / demand * 2.0f, 0.0f, 1.0f) : 0.0f;
	if (any_running) {
		strain = std::max(strain, std::clamp(1.0f - game_.fuel / 8.0f, 0.0f, 1.0f));
	}
	for (size_t i = 0; i < visuals_.size() && i < game_.structures.size(); ++i) {
		StructVisual &v = visuals_[i];
		const dp::Structure &s = game_.structures[i];
		if (!v.root) {
			continue;
		}
		if (is_vehicle_gate(&s) && v.kind == s.kind) {
			update_vehicle_gate_visual(v, s, real_dt);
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
				// Step 3d: an automatic one has no crew but lights up when powered, except in hold (dark).
				const bool lit = night && s.powered && (s.jobs_filled > 0 || (s.automatic && s.mode != dp::TurretMode::Hold));
				update_auto_marker(v, s);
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
				float k = 1.0f;
				if (lit && strain > 0.0f) {
					// Sagging voltage: a slow dim wander plus short dropouts, per lamp out of phase.
					const float t = anim_time_ + v.flicker_seed;
					const float wander = 0.5f + 0.5f * std::sin(t * 2.3f) * std::sin(t * 0.71f + 1.3f);
					const float drop = std::sin(t * 13.0f) * std::sin(t * 7.7f + 0.4f) > 0.55f ? 1.0f : 0.0f;
					k = 1.0f - strain * (0.4f * wander + 0.55f * drop);
				}
				if (lit && std::fabs(v.lamp->get_param(Light3D::PARAM_ENERGY) - POLE_LAMP_ENERGY * k) > 0.01f) {
					v.lamp->set_param(Light3D::PARAM_ENERGY, POLE_LAMP_ENERGY * k);
				}
				const bool bulb = lit && k > 0.5f;
				if (v.glow->is_visible() != bulb) {
					v.glow->set_visible(bulb);
				}
				break;
			}
			case dp::Kind::Helipad:
			case dp::Kind::Airstrip:
				if (v.glow && v.glow->is_visible() != night) {
					v.glow->set_visible(night);
				}
				break;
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
				update_hq_visual(v, s, real_dt, night);
				break;
			case dp::Kind::Ciws:
				update_ciws_visual(v, s, real_dt);
				break;
			case dp::Kind::MortarPit:
			case dp::Kind::Howitzer:
				update_artillery_visual(v, s, real_dt);
				break;
			case dp::Kind::MotionSensor:
				update_sensor_visual(v, s);
				break;
			case dp::Kind::RadarTower:
				update_radar_visual(v, s, night);
				break;
			case dp::Kind::Searchlight:
				update_searchlight_visual(v, s);
				break;
			case dp::Kind::DroneStation:
				update_drone_station_visual(v, s);
				break;
			case dp::Kind::Barracks: {
				// Windows lit at night when the barracks has power (it draws 2 kW for its lights).
				const bool lit = night && s.powered;
				if (v.glow && v.glow->is_visible() != lit) {
					v.glow->set_visible(lit);
				}
				if (v.lamp && v.lamp->is_visible() != lit) {
					v.lamp->set_visible(lit);
				}
				update_damage(v, s);
				break;
			}
			case dp::Kind::Garage: // step 3f
			case dp::Kind::HeavyHangar:
				update_vehicle_bay_visual(v, s, static_cast<int>(i), real_dt);
				break;
			default:
				break;
		}
	}
	stat_pole_lamps_ = static_cast<uint32_t>(pole_lamps);
	update_light_budget(real_dt);
}

Vector3 DPWorld::camera_focus() const {
	Vector3 focus(256, 0, 256);
	if (Viewport *vp = get_viewport()) {
		if (Camera3D *cam = vp->get_camera_3d()) {
			const Transform3D xf = cam->get_global_transform();
			const Vector3 fwd = -xf.basis.get_column(2);
			focus = fwd.y < -0.05f ? xf.origin + fwd * ((ground(xf.origin.x, xf.origin.z) - xf.origin.y) / fwd.y) : xf.origin;
		}
	}
	return focus;
}

// Phase 5: which local lights get real shadows. Candidates are the lit searchlights, flares, pole
// lamps and building lights; the nearest to the camera focus win (flares first, then searchlights,
// whose beams sweep the field), up to SHADOW_LIGHTS_Q by preset, none further than 90 m. Shadows are
// switched only when the choice changes (each switch re-packs the shadow atlas).
void DPWorld::update_light_budget(float real_dt) {
	light_budget_t_ -= real_dt;
	if (light_budget_t_ > 0.0f) {
		return;
	}
	light_budget_t_ = 0.25f;
	const Vector3 focus = camera_focus();
	light_cands_.clear();
	auto add = [&](Light3D *l, float weight) {
		if (!l) {
			return;
		}
		if (!l->is_visible_in_tree()) {
			if (l->has_shadow()) {
				l->set_shadow(false); // a hidden light must not come back later with a stale shadow
			}
			return;
		}
		const Vector3 p = l->get_global_position();
		const float d2 = Vector2(p.x - focus.x, p.z - focus.z).length_squared();
		// Hysteresis: a light that already casts a shadow scores 20 % better, so two sweeping or
		// swinging lights at similar distance don't swap shadows (and re-pack the atlas) every pass.
		const float keep = l->has_shadow() ? 0.8f : 1.0f;
		light_cands_.push_back({ l, d2 > 90.0f * 90.0f ? 1e30f : d2 * weight * keep });
	};
	for (const StructVisual &v : visuals_) {
		if (!v.root) {
			continue;
		}
		add(v.searchlight, 0.6f);
		if (v.kind == dp::Kind::Pole || v.kind == dp::Kind::Barracks || v.kind == dp::Kind::CommandPost || v.kind == dp::Kind::ResearchTent) {
			add(v.lamp, 1.0f);
		}
	}
	for (int i = 0; i < DPFx::MAX_FLARES; ++i) {
		add(fx_.flare_light(i), 0.3f);
	}
	std::sort(light_cands_.begin(), light_cands_.end(), [](const LightCand &a, const LightCand &b) { return a.score < b.score; });
	const int k = SHADOW_LIGHTS_Q[std::clamp(look_.quality(), 0, 3)];
	int on = 0;
	for (size_t i = 0; i < light_cands_.size(); ++i) {
		const bool want = static_cast<int>(i) < k && light_cands_[i].score < 1e29f;
		on += want ? 1 : 0;
		if (light_cands_[i].light->has_shadow() != want) {
			light_cands_[i].light->set_shadow(want);
		}
	}
	stat_shadow_lights_ = static_cast<uint32_t>(on);
	stat_light_cands_ = static_cast<uint32_t>(light_cands_.size());
}

void DPWorld::update_zombies(float real_dt) {
	const dp::Horde &h = game_.horde;
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	if (walk_prev_.size() < h.capacity()) {
		walk_prev_.resize(h.capacity(), 0.0f);
		walk_rate_.resize(h.capacity(), 0.0f);
		walk_gait_.resize(h.capacity(), 0.0f);
		walk_attack_.resize(h.capacity(), 0.0f);
		walk_idle_.resize(h.capacity(), 0.0f);
	}
	const people::WalkerAnim &anim = people::walker_anim();
	const float blend_k = std::min(1.0f, real_dt * 6.0f); // attack / idle blends settle in ~0.3 s
	// Near walkers get the full mesh, far ones (camera distance > WALKER_LOD_DIST) the cheap one:
	// at that range a walker is ~30 px tall and the two read the same (the far one also gets the
	// cheap shader without per-pixel noise: m_zombie_far_).
	constexpr float WALKER_LOD_DIST = 42.0f;
	Vector3 eye;
	bool have_eye = false; // no camera (headless tools): everything gets the full mesh
	if (is_inside_tree() && get_viewport()) {
		if (const Camera3D *cam = get_viewport()->get_camera_3d()) {
			eye = cam->get_global_position();
			have_eye = true;
		}
	}
	float *pn = zombies_.begin(h.alive_count);
	float *pf = zombies_far_.begin(h.alive_count);
	const int st = zombies_.stride();
	int k = 0, kn = 0, kf = 0;
	for (size_t i = 0; i < h.capacity() && k < h.alive_count; ++i) {
		if (!h.alive[i]) {
			continue;
		}
		// Step 3e fog of war: only seen walkers are drawn (the rest are packed out of the batch).
		if (!game_.walker_seen(i)) {
			walk_prev_[i] = h.anim[i]; // keeps the gait estimate sane when it comes back into view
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
		// Trenches: a walker trapped in a dug cell stands chest-deep in the pit, clawing (attack pose).
		const bool trapped = i < h.trench.size() && h.trench[i] >= 0;
		const bool attacking = h.attacking[i] || trapped;
		float c_phase = h.anim[i], c_attack = attacking ? 1.0f : 0.0f, c_gait = jog;
		if (anim.ok) {
			// Clip texture: the gait phase advances by distance / stride (the core adds 2.2 rad per
			// metre to anim), the stride lengthening into the jog, so planted feet do not skate.
			if (dph >= 0.0f && dph < 3.0f) {
				const float stride = anim.walk_stride + (anim.jog_stride - anim.walk_stride) * jog;
				walk_gait_[i] = std::fmod(walk_gait_[i] + dph / (2.2f * stride), 4.0f);
			}
			walk_attack_[i] += (c_attack - walk_attack_[i]) * blend_k;
			const float still = attacking ? 0.0f : std::clamp((0.9f - walk_rate_[i]) / 0.6f, 0.0f, 1.0f);
			walk_idle_[i] += (still - walk_idle_[i]) * blend_k;
			c_phase = walk_gait_[i] * 6.28318531f;
			c_attack = walk_attack_[i];
			c_gait = jog > 0.0f ? jog : -walk_idle_[i];
		}
		const Vector3 o(h.x[i], ground(h.x[i], h.y[i]) - (trapped ? 0.75f : 0.0f), h.y[i]);
		const bool full = !have_eye || (o - eye).length_squared() < WALKER_LOD_DIST * WALKER_LOD_DIST;
		float *q = full ? pn + (kn++) * st : pf + (kf++) * st;
		put_yaw(q, h.heading[i], Vector3(1, 1, 1), o);
		const uint32_t look = h.look[i];
		put_color(q, people::walker_outfit(look)); // top colour + trousers code (dp_people.h)
		q[16] = c_phase;
		q[17] = c_attack;
		q[18] = hash01(look * 2246822519u + 7u);
		q[19] = c_gait;
		++k;
	}
	zombies_.count = kn;
	zombies_.end();
	zombies_far_.count = kf;
	zombies_far_.end();
}

void DPWorld::update_survivors(float real_dt) {
	// Civilian clothes; gunners in olive (people::survivor_outfit). Survivors at home at night are not drawn.
	// Clip survivors (survivor_vat_): the gunners at their guns stay in the procedural batch.
	using people::HumanClips;
	const HumanClips &sa = people::survivor_anim();
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	survivor_clock_ = std::fmod(survivor_clock_ + sim_dt, 3600.0f);
	const bool night = game_.clock.is_night();
	if ((++survivor_frame_ & 63u) == 0u) { // forget survivors who left or died
		for (auto it = survivor_clip_.begin(); it != survivor_clip_.end();) {
			it = survivor_frame_ - it->second.seen > 8u ? survivor_clip_.erase(it) : std::next(it);
		}
	}
	const std::vector<dp::Survivor> &svs = game_.survivors;
	float *p = survivors_mm_.begin(static_cast<int>(svs.size()));
	float *pv = survivor_vat_ ? survivors_vat_mm_.begin(static_cast<int>(svs.size())) : nullptr;
	const int st = survivors_mm_.stride();
	const int stv = survivors_vat_mm_.stride();
	int k = 0, kv = 0;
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
		const uint32_t look = static_cast<uint32_t>(sv.portrait);
		const float seed = hash01(look * 2246822519u + 7u);
		if (survivor_vat_ && !(gunner && sv.at_job)) {
			// Clip survivor: walk (day) / hurry (night) while the core moves them, otherwise idle or
			// the work their job shows: tending a field, working a hand pump, hammering on a wall
			// cell being repaired. Cross-faded from the clip before.
			SurvivorClipState &cs = survivor_clip_[sv.id];
			cs.seen = survivor_frame_;
			cs.still = sv.anim != cs.last_anim ? 0.0f : cs.still + sim_dt;
			cs.last_anim = sv.anim;
			int want = people::SURV_IDLE;
			float u = 0.0f;
			if (cs.still < 0.15f) {
				want = night ? people::SURV_HURRY : people::SURV_WALK;
				u = sv.anim / 2.6f / (sa.clip[want].stride * 0.95f); // the core: 2.6 rad per metre; drawn at 0.95
			} else {
				if (job && sv.at_job && job->kind == dp::Kind::Field) {
					want = people::SURV_TEND;
				} else if (job && sv.at_job && job->kind == dp::Kind::HandPump) {
					want = people::SURV_PUMP;
					const dp::Vec2 c = job->center();
					heading = dp::yaw_of(c.x - x, c.y - y); // at the handle
				} else if (!job && sv.cat == dp::JobCat::Repair) {
					// The repair crew stands 1.3 m south of the cell it works on (Game::pick_survivor_target).
					const int gx = static_cast<int>(std::floor(x / dp::CELL)), gy = static_cast<int>(std::floor((y - 1.3f) / dp::CELL));
					if (game_.terrain.in_bounds(gx, gy) && game_.struct_at[static_cast<size_t>(gy * game_.terrain.w + gx)] >= 0) {
						want = people::SURV_HAMMER;
						heading = 0.0f; // facing north, at the wall
					}
				}
				u = (survivor_clock_ * (0.9f + 0.2f * seed) + seed * 37.0f) / sa.clip[want].seconds;
			}
			if (want != cs.cur) {
				if (cs.cur >= 0) {
					cs.prev = cs.cur;
					cs.prev_row = cs.cur_row;
					cs.fade = 0.0f;
					const bool gaits = cs.cur <= people::SURV_HURRY && want <= people::SURV_HURRY;
					cs.fade_len = gaits ? 0.45f : 0.3f;
				}
				cs.cur = want;
			}
			cs.cur_row = sa.row_at(want, u);
			cs.fade += sim_dt;
			float kb = 0.0f;
			if (cs.prev >= 0 && cs.fade < cs.fade_len) {
				const float f = 1.0f - cs.fade / cs.fade_len;
				kb = f * f * (3.0f - 2.0f * f);
			}
			float *q = pv + (kv++) * stv;
			put_yaw(q, heading, Vector3(0.95f, 0.95f, 0.95f), Vector3(x, ground(x, y), y));
			put_color(q, people::survivor_outfit(look, gunner));
			q[16] = cs.cur_row;
			q[17] = cs.prev >= 0 ? cs.prev_row : cs.cur_row;
			q[18] = kb;
			q[19] = seed;
			continue;
		}
		if (gunner && sv.at_job) {
			// On the deck behind the gun, facing where it points, hands on the spade grips: the
			// walker shader reaches the arms to (grip height, grip distance ahead) in its own
			// unscaled frame when custom.y < 0 (custom.y = -height, custom.w = distance).
			const bool ow = job->on_wall;
			const float behind = mg_gunner_behind(ow);
			const dp::Vec2 d = dp::yaw_dir(job->mg.yaw);
			const dp::Vec2 c{ job->mg.x, job->mg.y }; // the pivot (on a wall: out on the sponson)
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
		put_color(q, people::survivor_outfit(look, gunner));
		q[16] = phase;
		q[17] = pose_a;
		q[18] = seed;
		q[19] = pose_b;
		++k;
	}
	survivors_mm_.count = k;
	survivors_mm_.end();
	if (pv) {
		survivors_vat_mm_.count = kv;
		survivors_vat_mm_.end();
	}
}

void DPWorld::update_tracers(float real_dt) {
	// Visual speed only (the hit is already resolved in the core): slow enough that a 7 m streak
	// is seen over several frames at 60 fps.
	const float speed = 170.0f; // m/s
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	if (tracers_.size() > 256) {
		tracers_.erase(tracers_.begin(), tracers_.begin() + static_cast<long>(tracers_.size() - 256));
	}
	snap_new_tracers(); // step 3d: rifle muzzle / CIWS barrel tip, CIWS stream
	// Draw first, then advance: a new tracer shows on its first frame starting at the muzzle.
	float *p = tracers_mm_.begin(static_cast<int>(tracers_.size()));
	for (size_t i = 0; i < tracers_.size(); ++i) {
		const Tracer &t = tracers_[i];
		if (t.travelled + 0.9f <= 0.0f) {
			std::memset(p + i * 12, 0, 12 * sizeof(float)); // a CIWS stream round not out of the barrel yet
			continue;
		}
		const float head = std::clamp(t.travelled + 0.9f, 0.0f, t.length);
		const float tail = std::clamp(t.travelled + 0.9f - t.streak, 0.0f, head - 0.05f);
		const Vector3 centre = t.origin + t.dir * ((head + tail) * 0.5f);
		const float w = t.kind == 3 ? 1.8f : (t.kind == 2 ? 0.45f : (t.kind == 1 ? 0.7f : 1.0f)); // thin rifle tracers, thick tank shells
		put_dir(p + i * 12, t.dir, Vector3(w, w, std::max(0.05f, head - tail)), centre);
	}
	tracers_mm_.end();
	for (size_t i = 0; i < tracers_.size();) {
		tracers_[i].travelled += speed * sim_dt;
		if (tracers_[i].travelled + 0.9f - tracers_[i].streak >= tracers_[i].length) {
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
	daylight_ = f;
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
	const Color moon(0.67f, 0.76f, 0.95f);
	const Color day(1.0f, 0.93f, 0.80f);
	const Color orange(1.0f, 0.58f, 0.32f);
	sun_->set_color(moon.lerp(day, f).lerp(orange, dusk * 0.7f));
	// Moon lifted a touch (forest edges went to pure black outside the lamps), still clearly night.
	sun_->set_param(Light3D::PARAM_ENERGY, 0.62f + (1.55f - 0.62f) * f);
	// Night ambient: the brand night blue (#2A3A63) lifted and pulled towards neutral, so roofs and
	// faces turned away from the moon read as dark grey-blue instead of near-black.
	const Color amb_night = C_AMBIENT_NIGHT.lerp(Color(0.46f, 0.50f, 0.56f), 0.55f);
	const Color amb_day(0.52f, 0.58f, 0.66f);
	env_->set_ambient_light_color(amb_night.lerp(amb_day, f));
	env_->set_ambient_light_energy(1.3f - 0.8f * f);
	const Color sky = Color(0.025f, 0.04f, 0.075f).lerp(Color(0.56f, 0.62f, 0.66f), f).lerp(Color(0.60f, 0.40f, 0.30f), dusk * 0.5f);
	env_->set_bg_color(sky);
	env_->set_fog_density(0.0006f + 0.0016f * (1.0f - f)); // clear days, hazy nights
	if (m_zombie_.is_valid()) {
		m_zombie_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_zombie_far_.is_valid()) {
		m_zombie_far_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_blood_.is_valid()) {
		m_blood_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_survivor_.is_valid()) {
		m_survivor_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_survivor_vat_.is_valid()) {
		m_survivor_vat_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_body_.is_valid()) {
		m_body_->set_shader_parameter("night", 1.0f - f);
	}
	if (m_soldier_.is_valid()) {
		m_soldier_->set_shader_parameter("night", 1.0f - f);
	}
	// Night haze is moonlit, not black: a dark sky-coloured depth fog pulled far terrain and the
	// skirt down to a near-black band at the map edge.
	const Color haze = sky.lerp(Color(0.085f, 0.105f, 0.15f), 1.0f - f);
	env_->set_fog_light_color(haze);
	if (m_sky_.is_valid() && std::fabs(f - sky_sent_day_) > 0.01f) {
		sky_sent_day_ = f;
		m_sky_->set_shader_parameter("horizon", haze);
		m_sky_->set_shader_parameter("zenith", Color(0.012f, 0.02f, 0.045f).lerp(Color(0.42f, 0.52f, 0.62f), f));
		m_sky_->set_shader_parameter("night", 1.0f - f);
	}
	// Moon: a broader light source than the sun (softer shadow edges in the PCSS filter).
	const float lsize = 0.6f + 0.9f * (1.0f - f);
	if (std::fabs(lsize - sun_size_) > 0.02f) {
		sun_size_ = lsize;
		sun_->set_param(Light3D::PARAM_SIZE, lsize);
	}
	if (m_smoke_.is_valid()) {
		// Soot scatters more than its day look: x5 albedo at night so the moon and lamps show it.
		const float gain = 1.0f + 4.0f * (1.0f - f);
		if (std::fabs(gain - smoke_gain_) > 0.02f) {
			smoke_gain_ = gain;
			m_smoke_->set_albedo(Color(gain, gain, gain).linear_to_srgb());
		}
	}
	look_.update_lighting(game_, env_.ptr(), sun_, f, dusk);
}

// ---------------------------------------------------------------- step 3c models
// HQ bunker (and its construction site), barracks, supply helicopter, bodies and blood decals.
// Buildings are merged vertex-coloured meshes (one draw call for the body, one for the night glow),
// bodies and decals are two MultiMeshes with their own small shaders.

namespace {

// Lying walker: the walker mesh posed flat by people::body_shader_code() (dp_people.cpp), same
// outfit data as the walker it was.

// Blood pool: a procedural splat on a flat quad: irregular noise-edged pool with a few drops and
// smears, a dark glossy wet centre, a soaked-earth fringe, drying to brown and matte as it fades;
// darker at night. COLOR = (shape seed, unused, unused, life 1..0). The quad follows the terrain
// normal (update_bodies) and is pulled a little towards the camera in clip space, so it never
// z-fights with the ground on slopes.
const char *BLOOD_SHADER = R"(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, specular_schlick_ggx;
uniform float night = 0.0;
varying float v_seed;
varying float v_life;

void vertex() {
	v_seed = COLOR.r;
	v_life = COLOR.a;
	vec4 vp = MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	vp.z += 0.08;
	POSITION = PROJECTION_MATRIX * vp;
}

float bh(vec2 i) { return fract(sin(dot(i, vec2(127.1, 311.7))) * 43758.5453); }
float bn(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(bh(i), bh(i + vec2(1.0, 0.0)), f.x), mix(bh(i + vec2(0.0, 1.0)), bh(i + vec2(1.0, 1.0)), f.x), f.y);
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float s = v_seed * 40.0;
	vec2 o = vec2(s * 1.7, s * 2.3);
	// Slightly stretched along a random direction (the body fell that way).
	float a = s * 0.37;
	vec2 q = mat2(vec2(cos(a), sin(a)), vec2(-sin(a), cos(a))) * p;
	q.x *= 0.8 + 0.25 * fract(s * 0.13);
	// Two noise octaves (blood pools overlap a lot in a pile: keep the per-pixel cost low).
	float nl = bn(q * 2.4 + o);
	float nh = bn(q * 7.5 + o * 1.3);
	float shape = 0.82 - length(q) * 1.25 + (nl - 0.5) * 0.95 + (nh - 0.5) * 0.35;
	float pool = smoothstep(0.0, 0.09, shape);
	// Drops and short smears around the pool.
	pool = max(pool, smoothstep(0.8, 0.86, nh) * smoothstep(1.0, 0.55, length(q)));
	float soak = smoothstep(-0.22, 0.04, shape); // dark wet earth just outside the blood
	float core = smoothstep(0.08, 0.45, shape);
	float age = 1.0 - v_life;
	float dry = clamp(age * 1.7, 0.0, 1.0);
	vec3 wet = vec3(0.06, 0.008, 0.005);
	vec3 deep = vec3(0.024, 0.004, 0.003);
	vec3 brown = vec3(0.022, 0.01, 0.007); // dried: darker, browner
	vec3 c = mix(wet, deep, core * 0.75);
	c = mix(c, brown, dry * (1.0 - 0.3 * core));
	c *= 0.75 + 0.5 * nh;
	vec3 earth = vec3(0.03, 0.022, 0.016);
	ALBEDO = mix(earth, c, pool) * mix(1.0, 0.55, night);
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	ALBEDO *= 1.8; // darker lighting there (see the walker shader)
#endif
	// Wet: a liquid surface. The camera rarely sees the key light's mirror angle on a flat quad and
	// the plain-colour background gives no reflection to see, so it read matte: a meniscus bulge
	// at the rim (gradient of the low octave) and a slight ripple tilt the normal so highlights
	// catch, plus a mirror-smooth clear coat. Drying turns it matte and flat.
	float wetk = pool * (1.0 - dry) * (0.5 + 0.5 * core);
	vec2 e = vec2(0.03, 0.0);
	float gx = bn((q + e.xy) * 2.4 + o) - nl;
	float gy = bn((q + e.yx) * 2.4 + o) - nl;
	vec2 grad = vec2(gx, gy) / e.x * 0.95 * 0.08 - q * 0.15;
	vec2 tilt = (grad * (1.0 - core) * 1.0 + (vec2(nh, nl) - 0.5) * 0.2) * pool * (1.0 - 0.8 * dry);
	NORMAL_MAP = normalize(vec3(-tilt, 1.0)) * 0.5 + 0.5;
	ROUGHNESS = mix(0.9, mix(0.06, 0.75, dry), pool);
	SPECULAR = mix(0.5, 0.75, wetk);
	CLEARCOAT = wetk;
	CLEARCOAT_ROUGHNESS = 0.04;
	// A faint sheen of the sky at the glancing side of the pool (wet shine without a reflection probe).
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 4.0);
	EMISSION = vec3(0.30, 0.33, 0.38) * wetk * (0.02 + 0.25 * fres) * mix(1.0, 0.15, night);
	// Round window: the noisy pool and its soaked fringe reached the quad's border and showed it
	// as a straight-edged translucent square under the horde.
	float win = 1.0 - smoothstep(0.78, 0.98, length(p));
	ALPHA = max(pool * 0.96, soak * 0.5) * min(1.0, v_life * 1.4) * win;
}
)";

// Row-major 3x4 transform from a basis and an origin (MultiMesh buffer layout).
void put_basis(float *p, const Basis &b, const Vector3 &o) {
	for (int r = 0; r < 3; ++r) {
		p[r * 4 + 0] = b.rows[r][0];
		p[r * 4 + 1] = b.rows[r][1];
		p[r * 4 + 2] = b.rows[r][2];
		p[r * 4 + 3] = o[r];
	}
}


constexpr float BUNKER_HEIGHT = 4.0f; // helipad surface above the bunker's ground (core: "~4 m")
constexpr float BUNKER_HALF = 3.45f; // concrete block half size (berm runs out to the footprint edge)
constexpr float BUNKER_WALL_TOP = 3.7f;

// Palette (house style: muted military, concrete greys, sodium accents).
const Color K_CONCRETE = hex(0x7C7A72);
const Color K_CONCRETE_LT = hex(0x8E8C84);
const Color K_CONCRETE_DK = hex(0x5E5C56);
const Color K_SLIT = hex(0x111416);
const Color K_STEEL = hex(0x343835);
const Color K_DARK = hex(0x232523);
const Color K_BERM = hex(0x5E5538); // packed earth, browner than the grass
const Color K_BAG[3] = { hex(0x7A6E52), hex(0x86795A), hex(0x6B6148) };
const Color K_PAD = hex(0x3C3F40);
const Color K_MARK = hex(0xD9D5C8);
const Color K_OLIVE = hex(0x4E5536);
const Color K_OLIVE_DK = hex(0x3D4329);
const Color K_TIN = hex(0x66706F);
const Color K_TIMBER = hex(0x4A3A2A);
const Color K_PLY = hex(0x9A7A4E);
const Color K_TUBE = hex(0x949891);
const Color K_CRANE = hex(0xE0A62E);
const Color K_SOIL = hex(0x4A3C2A);
const Color K_GLASS = hex(0x26323A);
const Color K_HELI = hex(0x515A3A);
const Color K_HELI_DK = hex(0x3C4330);
const Color K_SOOT = hex(0x1C1B19);

Color vary(const Color &c, uint32_t h, float amt) {
	const float k = 1.0f + (hash01(h) - 0.5f) * 2.0f * amt;
	return Color(c.r * k, c.g * k, c.b * k, c.a);
}

// Axis-aligned box from its min / max corners.
void abox(MeshBuilder &mb, const Vector3 &lo, const Vector3 &hi, const Color &c, bool bottom = false) {
	const Vector3 h = (hi - lo) * 0.5f;
	mb.block(Vector3(lo.x + h.x, lo.y, lo.z + h.z), Vector2(h.x, h.z), Vector2(h.x, h.z), hi.y - lo.y, Vector3(), c, Vector2(), !bottom);
}

// Box turned about Y around its bottom centre, optionally tapered (top half sizes).
void ybox(MeshBuilder &mb, const Vector3 &b, const Vector2 &lo, const Vector2 &hi, float h, float yaw, const Color &col) {
	const float cs = std::cos(yaw), sn = std::sin(yaw);
	auto P = [&](float x, float y, float z) { return b + Vector3(x * cs + z * sn, y, -x * sn + z * cs); };
	const Vector3 k[8] = { P(-lo.x, 0, -lo.y), P(lo.x, 0, -lo.y), P(lo.x, 0, lo.y), P(-lo.x, 0, lo.y),
		P(-hi.x, h, -hi.y), P(hi.x, h, -hi.y), P(hi.x, h, hi.y), P(-hi.x, h, hi.y) };
	mb.hex(k, col, Vector2(), true);
}

void tube(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r, const Color &c) { mb.limb(a, b, r, r, c, Vector2()); }

// Flat polygon facing `up` (triangle fan around c).
void disc(MeshBuilder &mb, const Vector3 &c, float r, int n, const Color &col, float rot = 0.0f) {
	for (int i = 0; i < n; ++i) {
		const float a0 = rot + 2.0f * dp::PI * i / n, a1 = rot + 2.0f * dp::PI * (i + 1) / n;
		mb.tri(c, c + Vector3(std::cos(a0) * r, 0, std::sin(a0) * r), c + Vector3(std::cos(a1) * r, 0, std::sin(a1) * r), c - Vector3(0, 1, 0), col, Vector2());
	}
}

// Flat annulus facing up.
void ring(MeshBuilder &mb, const Vector3 &c, float r0, float r1, int n, const Color &col) {
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const Vector3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
		mb.quad(c + d0 * r0, c + d0 * r1, c + d1 * r1, c + d1 * r0, c - Vector3(0, 1, 0), col, Vector2());
	}
}

// Short vertical prism (pad): top disc plus sides.
void prism(MeshBuilder &mb, const Vector3 &b, float r, float h, int n, const Color &top, const Color &side) {
	disc(mb, b + Vector3(0, h, 0), r, n, top);
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const Vector3 d0(std::cos(a0) * r, 0, std::sin(a0) * r), d1(std::cos(a1) * r, 0, std::sin(a1) * r);
		mb.quad(b + d0, b + d1, b + d1 + Vector3(0, h, 0), b + d0 + Vector3(0, h, 0), b + Vector3(0, h * 0.5f, 0), side, Vector2());
	}
}

// Irregular flat patch on a vertical wall face (soot, breach): centre c on the face, outward
// normal nrm (horizontal), radius r.
void wall_patch(MeshBuilder &mb, const Vector3 &c, const Vector3 &nrm, float rx, float ry, uint32_t seed, const Color &col) {
	const Vector3 side = Vector3(0, 1, 0).cross(nrm).normalized();
	const int n = 9;
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const float k0 = 0.7f + 0.5f * hash01(seed + static_cast<uint32_t>(i)), k1 = 0.7f + 0.5f * hash01(seed + static_cast<uint32_t>((i + 1) % n));
		const Vector3 p0 = c + side * (std::cos(a0) * rx * k0) + Vector3(0, std::sin(a0) * ry * k0, 0);
		const Vector3 p1 = c + side * (std::cos(a1) * rx * k1) + Vector3(0, std::sin(a1) * ry * k1, 0);
		mb.tri(c, p0, p1, c - nrm, col, Vector2());
	}
}

// One sandbag: a pillow (tapered box) turned by yaw.
void sandbag(MeshBuilder &mb, const Vector3 &b, float yaw, uint32_t h) {
	ybox(mb, b, Vector2(0.29f, 0.17f), Vector2(0.25f, 0.13f), 0.17f, yaw, vary(K_BAG[h % 3], h * 7u + 1u, 0.06f));
}

// A sandbag wall from a to b (ground level), `rows` high, bricked (alternate rows offset).
void sandbag_wall(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, int rows, uint32_t seed) {
	const Vector3 d = b - a;
	const float len = d.length();
	const float yaw = std::atan2(-d.z, d.x);
	const int n = std::max(1, static_cast<int>(std::round(len / 0.56f)));
	for (int r = 0; r < rows; ++r) {
		const float off = (r & 1) ? 0.5f : 0.0f;
		for (int i = 0; i < n; ++i) {
			const float t = (static_cast<float>(i) + 0.5f + off * ((i == n - 1) ? 0.0f : 1.0f) - (r & 1 ? 0.25f : 0.0f)) / n;
			const Vector3 p = a + d * std::clamp(t, 0.03f, 0.97f) + Vector3(0, r * 0.165f, 0);
			sandbag(mb, p, yaw + (hash01(seed + static_cast<uint32_t>(r * 31 + i)) - 0.5f) * 0.12f, seed + static_cast<uint32_t>(r * 17 + i));
		}
	}
}

// Rubble chunks scattered in a band around a rectangle (hx, hz) at ground level.
void rubble_ring(MeshBuilder &mb, float hx, float hz, int count, float size, uint32_t seed, const Color &col) {
	for (int i = 0; i < count; ++i) {
		const uint32_t h = seed + static_cast<uint32_t>(i) * 977u;
		const int side = static_cast<int>(hash01(h) * 4.0f) & 3;
		const float t = hash01(h + 1u) * 2.0f - 1.0f;
		const float out = 0.15f + 0.6f * hash01(h + 2u);
		Vector3 p = side == 0 ? Vector3(t * hx, 0, hz + out) : side == 1 ? Vector3(t * hx, 0, -hz - out) : side == 2 ? Vector3(hx + out, 0, t * hz) : Vector3(-hx - out, 0, t * hz);
		const float s = size * (0.5f + hash01(h + 3u));
		ybox(mb, p + Vector3(0, -0.05f, 0), Vector2(s, s * 0.8f), Vector2(s * 0.6f, s * 0.5f), s * 0.9f, hash01(h + 4u) * 3.0f, vary(col, h + 5u, 0.12f));
	}
}

// Lattice between two parallel rails a0->a1 and b0->b1: zigzag diagonals, `n` bays.
void lattice(MeshBuilder &mb, const Vector3 &a0, const Vector3 &a1, const Vector3 &b0, const Vector3 &b1, int n, float r, const Color &c) {
	for (int i = 0; i < n; ++i) {
		const float t0 = static_cast<float>(i) / n, t1 = static_cast<float>(i + 1) / n;
		const Vector3 p = a0.lerp(a1, t0), q = b0.lerp(b1, t1);
		const Vector3 p2 = b0.lerp(b1, t0), q2 = a0.lerp(a1, t1);
		tube(mb, (i & 1) ? p2 : p, (i & 1) ? q2 : q, r, c);
	}
}

// The 2x2 command post body (step 2 look), centred on `parent`.
void post_body(Node3D *parent, const Ref<Material> &concrete, const Ref<Material> &olive, const Ref<Material> &metal, const Ref<Material> &bags) {
	add_mesh(parent, box(Vector3(3.4f, 0.3f, 3.4f), concrete), Vector3(0, 0.15f, 0));
	add_mesh(parent, box(Vector3(3.0f, 2.4f, 2.6f), olive), Vector3(0, 1.5f, 0));
	add_mesh(parent, box(Vector3(3.3f, 0.15f, 2.9f), metal), Vector3(0, 2.78f, 0));
	add_mesh(parent, box(Vector3(0.9f, 1.8f, 0.06f), metal), Vector3(0.6f, 1.2f, 1.31f)); // door
	add_mesh(parent, cylinder(0.03f, 0.05f, 6.0f, metal, 6), Vector3(-1.2f, 5.8f, -1.0f)); // antenna
	for (int i = 0; i < 4; ++i) { // sandbags at the corners
		const float sx = (i & 1) ? 1.55f : -1.55f, sz = (i & 2) ? 1.55f : -1.55f;
		add_mesh(parent, box(Vector3(0.8f, 0.5f, 0.4f), bags), Vector3(sx, 0.55f, sz), Vector3(0, (i & 1) ? 0.7f : -0.7f, 0));
	}
}

// ---- HQ bunker (stage 2), centred on the 4x4 footprint, ground at y = 0.
void build_bunker(MeshBuilder &mb, MeshBuilder &glow, MeshBuilder &red) {
	const float H = BUNKER_HALF, T = BUNKER_WALL_TOP;
	// Block (down into the ground for slopes), lighter roof cap with a drip edge, low parapet.
	abox(mb, Vector3(-H, -0.8f, -H), Vector3(H, T, H), K_CONCRETE);
	abox(mb, Vector3(-H - 0.08f, T, -H - 0.08f), Vector3(H + 0.08f, T + 0.15f, H + 0.08f), K_CONCRETE_LT);
	const float pt = T + 0.15f, ph = 0.32f, pw = 0.22f;
	abox(mb, Vector3(-H - 0.08f, pt, -H - 0.08f), Vector3(H + 0.08f, pt + ph, -H - 0.08f + pw), K_CONCRETE_LT);
	abox(mb, Vector3(-H - 0.08f, pt, H + 0.08f - pw), Vector3(H + 0.08f, pt + ph, H + 0.08f), K_CONCRETE_LT);
	abox(mb, Vector3(-H - 0.08f, pt, -H - 0.08f + pw), Vector3(-H - 0.08f + pw, pt + ph, H + 0.08f - pw), K_CONCRETE_LT);
	abox(mb, Vector3(H + 0.08f - pw, pt, -H - 0.08f + pw), Vector3(H + 0.08f, pt + ph, H + 0.08f - pw), K_CONCRETE_LT);
	// Formwork joints: two slightly darker bands around the block.
	for (float y : { 1.55f, 2.85f }) {
		abox(mb, Vector3(-H - 0.01f, y, -H - 0.01f), Vector3(H + 0.01f, y + 0.05f, H + 0.01f), K_CONCRETE_DK);
	}
	// Earth berm on all four sides up to ~1.1 m (split for the entrance on the south side).
	const float bo = 4.05f, bt = 1.1f, bb = -0.4f;
	auto berm = [&](const Vector3 &o0, const Vector3 &o1, const Vector3 &i0, const Vector3 &i1) {
		// Sloped top face plus the outer lip; the inner side is hidden in the wall.
		mb.quad(o0, o1, i1, i0, Vector3((o0.x + i1.x) * 0.5f, -5.0f, (o0.z + i1.z) * 0.5f), K_BERM, Vector2());
	};
	const float y0 = bb;
	berm(Vector3(-bo, y0, -bo), Vector3(bo, y0, -bo), Vector3(-H, bt, -H), Vector3(H, bt, -H)); // north
	berm(Vector3(bo, y0, -bo), Vector3(bo, y0, bo), Vector3(H, bt, -H), Vector3(H, bt, H)); // east
	berm(Vector3(-bo, y0, bo), Vector3(-bo, y0, -bo), Vector3(-H, bt, H), Vector3(-H, bt, -H)); // west
	const float ex = 1.35f; // portal half width
	berm(Vector3(bo, y0, bo), Vector3(ex, y0, bo), Vector3(H, bt, H), Vector3(ex, bt, H)); // south, east part
	berm(Vector3(-ex, y0, bo), Vector3(-bo, y0, bo), Vector3(-ex, bt, H), Vector3(-H, bt, H)); // south, west part
	// Entrance portal on the south side: concrete frame, recessed steel door, lintel, lamp.
	abox(mb, Vector3(-ex, -0.3f, H - 0.2f), Vector3(ex, 2.85f, 4.0f), K_CONCRETE);
	abox(mb, Vector3(-ex - 0.15f, 2.7f, H), Vector3(ex + 0.15f, 2.95f, 4.3f), K_CONCRETE_LT); // visor
	abox(mb, Vector3(-0.65f, 0.0f, 4.0f), Vector3(0.65f, 2.15f, 4.03f), K_STEEL);
	abox(mb, Vector3(-0.66f, 2.15f, 4.0f), Vector3(0.66f, 2.25f, 4.05f), K_DARK);
	abox(mb, Vector3(0.38f, 1.0f, 4.03f), Vector3(0.48f, 1.12f, 4.08f), K_DARK); // handle
	abox(mb, Vector3(-0.18f, 2.45f, 4.0f), Vector3(0.18f, 2.62f, 4.22f), K_DARK); // lamp housing
	abox(glow, Vector3(-0.14f, 2.42f, 4.05f), Vector3(0.14f, 2.45f, 4.2f), Color(1, 1, 1));
	// Sandbagged entrance: two L-shaped walls in front of the door (a chicane), three rows.
	sandbag_wall(mb, Vector3(-2.8f, 0.0f, 4.35f), Vector3(-1.05f, 0.0f, 4.35f), 3, 101u);
	sandbag_wall(mb, Vector3(1.05f, 0.0f, 4.35f), Vector3(2.8f, 0.0f, 4.35f), 3, 211u);
	sandbag_wall(mb, Vector3(-2.95f, 0.0f, 4.35f), Vector3(-2.95f, 0.0f, 3.95f), 3, 307u);
	sandbag_wall(mb, Vector3(2.95f, 0.0f, 4.35f), Vector3(2.95f, 0.0f, 3.95f), 3, 401u);
	// Slit windows with concrete visors: dark slit by day, warm glow at night.
	struct Slit {
		Vector3 c, n;
	};
	std::vector<Slit> slits;
	for (float t : { -1.7f, 1.7f }) {
		slits.push_back({ Vector3(t, 2.45f, -H), Vector3(0, 0, -1) });
		slits.push_back({ Vector3(H, 2.45f, t), Vector3(1, 0, 0) });
		slits.push_back({ Vector3(-H, 2.45f, t), Vector3(-1, 0, 0) });
	}
	for (float t : { -2.4f, 2.4f }) {
		slits.push_back({ Vector3(t, 2.45f, H), Vector3(0, 0, 1) });
	}
	for (const Slit &s : slits) {
		const Vector3 side = Vector3(0, 1, 0).cross(s.n).normalized();
		auto span_box = [&](MeshBuilder &m, const Vector3 &c, float half_w, float h0, float h1, float d0, float d1, const Color &col) {
			const Vector3 a = c - side * half_w + s.n * d0 + Vector3(0, h0, 0);
			const Vector3 b = c + side * half_w + s.n * d1 + Vector3(0, h1, 0);
			abox(m, Vector3(std::min(a.x, b.x), a.y, std::min(a.z, b.z)), Vector3(std::max(a.x, b.x), b.y, std::max(a.z, b.z)), col);
		};
		// Flush frame (no overhanging visor: from the camera's pitch it hid the slit).
		span_box(mb, s.c, 0.72f, -0.2f, 0.2f, -0.02f, 0.04f, K_CONCRETE_LT);
		span_box(mb, s.c, 0.6f, -0.12f, 0.12f, -0.02f, 0.05f, K_SLIT);
		span_box(glow, s.c, 0.55f, -0.08f, 0.08f, 0.0f, 0.056f, Color(1, 1, 1));
	}
	// Roof helipad: raised dark pad, white ring and H, eight edge lights.
	const float rt = T + 0.15f;
	prism(mb, Vector3(0, rt, 0), 3.05f, BUNKER_HEIGHT - rt, 24, K_PAD, K_CONCRETE_DK);
	const Vector3 top(0, BUNKER_HEIGHT + 0.004f, 0);
	ring(mb, top, 2.55f, 2.78f, 32, K_MARK);
	abox(mb, top + Vector3(-0.85f, 0, -1.05f), top + Vector3(-0.5f, 0.006f, 1.05f), K_MARK);
	abox(mb, top + Vector3(0.5f, 0, -1.05f), top + Vector3(0.85f, 0.006f, 1.05f), K_MARK);
	abox(mb, top + Vector3(-0.5f, 0, -0.17f), top + Vector3(0.5f, 0.006f, 0.17f), K_MARK);
	for (int i = 0; i < 8; ++i) {
		const float a = dp::PI * 0.125f + i * dp::PI * 0.25f;
		const Vector3 p(std::cos(a) * 2.92f, BUNKER_HEIGHT, std::sin(a) * 2.92f);
		abox(mb, p + Vector3(-0.11f, 0, -0.11f), p + Vector3(0.11f, 0.07f, 0.11f), K_DARK);
		abox(glow, p + Vector3(-0.09f, 0.07f, -0.09f), p + Vector3(0.09f, 0.12f, 0.09f), Color(1, 1, 1));
	}
	// Roof hatch (south-west corner), vents (south-east), dish (north-east).
	abox(mb, Vector3(-3.05f, rt, 2.2f), Vector3(-2.2f, rt + 0.45f, 3.05f), K_CONCRETE_DK);
	abox(mb, Vector3(-2.98f, rt + 0.45f, 2.27f), Vector3(-2.27f, rt + 0.5f, 2.98f), K_STEEL);
	// Louvred vent box (south-east corner).
	abox(mb, Vector3(2.35f, rt, 2.45f), Vector3(3.1f, rt + 0.38f, 3.05f), K_CONCRETE_DK);
	abox(mb, Vector3(2.4f, rt + 0.38f, 2.5f), Vector3(3.05f, rt + 0.44f, 3.0f), K_STEEL);
	for (int i = 0; i < 3; ++i) {
		abox(mb, Vector3(2.45f + i * 0.2f, rt + 0.1f, 2.43f), Vector3(2.57f + i * 0.2f, rt + 0.3f, 2.45f), K_DARK);
	}
	{
		const Vector3 b(2.65f, rt, -2.65f);
		abox(mb, b + Vector3(-0.35f, 0, -0.35f), b + Vector3(0.35f, 0.25f, 0.35f), K_CONCRETE_DK);
		tube(mb, b + Vector3(0, 0.25f, 0), b + Vector3(0, 0.95f, 0), 0.07f, K_STEEL);
		// Dish aimed up and to the south-west.
		const Vector3 c = b + Vector3(0, 1.15f, 0);
		const Vector3 ax = Vector3(-0.55f, 0.75f, 0.45f).normalized();
		const Vector3 u = ax.cross(Vector3(0, 1, 0)).normalized(), w = ax.cross(u).normalized();
		const int n = 12;
		const float r = 0.62f;
		const Vector3 front = c - ax * 0.12f, back = c - ax * 0.3f;
		for (int i = 0; i < n; ++i) {
			const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
			const Vector3 p0 = c + (u * std::cos(a0) + w * std::sin(a0)) * r, p1 = c + (u * std::cos(a1) + w * std::sin(a1)) * r;
			mb.tri(front, p0, p1, c - ax * 2.0f, K_MARK, Vector2()); // concave face, light
			mb.tri(back, p0, p1, c + ax * 2.0f, K_CONCRETE_DK, Vector2()); // back shell
		}
		tube(mb, front, c + ax * 0.55f, 0.025f, K_DARK);
		abox(mb, c + ax * 0.55f - Vector3(0.06f, 0.06f, 0.06f), c + ax * 0.55f + Vector3(0.06f, 0.06f, 0.06f), K_DARK);
	}
	// Antenna mast on the ground at the north-west corner, braced to the wall: a triangular
	// lattice (well outside the rotor disc over the pad) with a whip on top and a red light.
	// The helicopter sits down with its 9 m tail pointing south-east, away from it (core
	// Game::supply_landing, SupplyFlight::landing_yaw): keep the two in step if the mast moves.
	{
		const Vector3 b(-3.85f, -0.3f, -3.85f);
		abox(mb, b + Vector3(-0.35f, 0, -0.35f), b + Vector3(0.35f, 0.6f, 0.35f), K_CONCRETE_DK);
		const float mh = 9.5f, mr = 0.2f;
		Vector3 leg[3];
		for (int i = 0; i < 3; ++i) {
			const float a = 2.0f * dp::PI * i / 3.0f + 0.4f;
			leg[i] = Vector3(std::cos(a) * mr, 0, std::sin(a) * mr);
			tube(mb, b + leg[i] + Vector3(0, 0.6f, 0), b + leg[i] * 0.6f + Vector3(0, mh, 0), 0.028f, K_TUBE);
		}
		for (int i = 0; i < 3; ++i) {
			const int j = (i + 1) % 3;
			lattice(mb, b + leg[i] + Vector3(0, 0.6f, 0), b + leg[i] * 0.6f + Vector3(0, mh, 0), b + leg[j] + Vector3(0, 0.6f, 0), b + leg[j] * 0.6f + Vector3(0, mh, 0), 9, 0.014f, K_TUBE);
		}
		for (float y : { 2.2f, 3.4f }) {
			tube(mb, b + Vector3(0, y + 0.3f, 0), Vector3(-H, y, -H + 0.3f), 0.03f, K_STEEL);
			tube(mb, b + Vector3(0, y + 0.3f, 0), Vector3(-H + 0.3f, y, -H), 0.03f, K_STEEL);
		}
		tube(mb, b + Vector3(0, mh, 0), b + Vector3(0, mh + 2.4f, 0), 0.025f, K_DARK);
		for (int i = 0; i < 3; ++i) { // little dipoles
			const float y = mh - 0.6f - i * 1.2f;
			tube(mb, b + Vector3(-0.5f, y, 0.0f), b + Vector3(0.5f, y, 0.0f), 0.015f, K_DARK);
		}
		abox(red, b + Vector3(-0.08f, mh + 2.4f, -0.08f), b + Vector3(0.08f, mh + 2.58f, 0.08f), Color(1, 1, 1));
		// Cable from the mast into the wall.
		tube(mb, b + Vector3(0.1f, 0.9f, 0.1f), Vector3(-H, 0.9f, -H + 0.6f), 0.025f, K_DARK);
	}
}

// ---- Construction site pieces (stage 1). Walls are built to full height and scaled by progress.
constexpr float SITE_SLAB = 0.26f;
constexpr float SITE_WALL_H = BUNKER_WALL_TOP - SITE_SLAB;
constexpr float SITE_WALL_T = 0.45f;
constexpr float SITE_DOOR = 0.95f; // half width of the door gap in the south wall
constexpr float SCAF_IN = 3.62f, SCAF_OUT = 4.3f;
constexpr float SCAF_LEVEL[3] = { 1.45f, 2.65f, 3.85f };

// Calls f(x0, x1, z, normal_sign, along_x) for each wall run (south split by the door gap).
template <typename F>
void site_wall_runs(F f) {
	const float o = BUNKER_HALF, i = BUNKER_HALF - SITE_WALL_T;
	f(Vector3(-o, 0, -o), Vector3(o, 0, -i)); // north
	f(Vector3(-o, 0, i), Vector3(-SITE_DOOR, 0, o)); // south west of the door
	f(Vector3(SITE_DOOR, 0, i), Vector3(o, 0, o)); // south east
	f(Vector3(-o, 0, -i), Vector3(-i, 0, i)); // west
	f(Vector3(i, 0, -i), Vector3(o, 0, i)); // east
}

void build_site_walls(MeshBuilder &mb) {
	uint32_t k = 0;
	site_wall_runs([&](const Vector3 &lo, const Vector3 &hi) {
		abox(mb, lo, hi + Vector3(0, SITE_WALL_H, 0), vary(K_CONCRETE, 77u + k++, 0.03f));
	});
}

// Formwork riding on top of the wall (y = 0 at the current wall top): plywood shutters on both
// faces, walers, and rebar sticking up.
void build_site_band(MeshBuilder &mb) {
	uint32_t k = 0;
	site_wall_runs([&](const Vector3 &lo, const Vector3 &hi) {
		const bool along_x = (hi.x - lo.x) > (hi.z - lo.z);
		const float y0 = -0.95f, y1 = 0.22f, e = 0.05f;
		if (along_x) {
			abox(mb, Vector3(lo.x, y0, lo.z - e - 0.02f), Vector3(hi.x, y1, lo.z - 0.02f), vary(K_PLY, 11u + k, 0.08f));
			abox(mb, Vector3(lo.x, y0, hi.z + 0.02f), Vector3(hi.x, y1, hi.z + e + 0.02f), vary(K_PLY, 13u + k, 0.08f));
			for (float y : { -0.65f, -0.1f }) {
				abox(mb, Vector3(lo.x, y, lo.z - e - 0.1f), Vector3(hi.x, y + 0.09f, lo.z - e - 0.02f), K_TIMBER);
				abox(mb, Vector3(lo.x, y, hi.z + e + 0.02f), Vector3(hi.x, y + 0.09f, hi.z + e + 0.1f), K_TIMBER);
			}
			const float zc = (lo.z + hi.z) * 0.5f;
			for (float x = lo.x + 0.3f; x < hi.x - 0.1f; x += 0.55f) {
				tube(mb, Vector3(x, 0.0f, zc - 0.1f), Vector3(x, 0.55f, zc - 0.1f), 0.018f, K_DARK);
				tube(mb, Vector3(x + 0.27f, 0.0f, zc + 0.1f), Vector3(x + 0.27f, 0.48f, zc + 0.1f), 0.018f, K_DARK);
			}
		} else {
			abox(mb, Vector3(lo.x - e - 0.02f, y0, lo.z), Vector3(lo.x - 0.02f, y1, hi.z), vary(K_PLY, 17u + k, 0.08f));
			abox(mb, Vector3(hi.x + 0.02f, y0, lo.z), Vector3(hi.x + e + 0.02f, y1, hi.z), vary(K_PLY, 19u + k, 0.08f));
			for (float y : { -0.65f, -0.1f }) {
				abox(mb, Vector3(lo.x - e - 0.1f, y, lo.z), Vector3(lo.x - e - 0.02f, y + 0.09f, hi.z), K_TIMBER);
				abox(mb, Vector3(hi.x + e + 0.02f, y, lo.z), Vector3(hi.x + e + 0.1f, y + 0.09f, hi.z), K_TIMBER);
			}
			const float xc = (lo.x + hi.x) * 0.5f;
			for (float z = lo.z + 0.3f; z < hi.z - 0.1f; z += 0.55f) {
				tube(mb, Vector3(xc - 0.1f, 0.0f, z), Vector3(xc - 0.1f, 0.55f, z), 0.018f, K_DARK);
				tube(mb, Vector3(xc + 0.1f, 0.0f, z + 0.27f), Vector3(xc + 0.1f, 0.48f, z + 0.27f), 0.018f, K_DARK);
			}
		}
		++k;
	});
}

// One scaffold lift on the north and west sides (the far sides from the default camera, so the
// south and east faces show the concrete rising): standards up from the level below, ledgers and
// transoms, two boards per side, an outer guard rail on the top lift, diagonal braces.
void build_scaffold_lift(MeshBuilder &mb, int lift) {
	const float y0 = lift == 0 ? 0.0f : SCAF_LEVEL[lift - 1], y1 = SCAF_LEVEL[lift];
	const float top = y1 + 1.0f;
	const float r = 0.035f;
	auto path = [](float s, std::vector<Vector3> &out) { // NE corner -> NW -> SW
		for (int i = 0; i <= 8; ++i) {
			const float t = i <= 4 ? s - 2.0f * s * i / 4.0f : -s + 2.0f * s * (i - 4) / 4.0f;
			out.push_back(i <= 4 ? Vector3(t, 0, -s) : Vector3(-s, 0, t));
		}
	};
	std::vector<Vector3> outer, inner;
	path(SCAF_OUT, outer);
	path(SCAF_IN, inner);
	for (size_t i = 0; i < outer.size(); ++i) {
		tube(mb, outer[i] + Vector3(0, y0, 0), outer[i] + Vector3(0, lift == 2 ? top : y1 + 0.02f, 0), r, K_TUBE);
		tube(mb, inner[i] + Vector3(0, y0, 0), inner[i] + Vector3(0, y1 + 0.02f, 0), r, K_TUBE);
		tube(mb, inner[i] + Vector3(0, y1, 0), outer[i] + Vector3(0, y1, 0), r, K_TUBE); // transom
	}
	for (size_t i = 0; i + 1 < outer.size(); ++i) {
		const size_t j = i + 1;
		tube(mb, outer[i] + Vector3(0, y1, 0), outer[j] + Vector3(0, y1, 0), r, K_TUBE);
		tube(mb, inner[i] + Vector3(0, y1, 0), inner[j] + Vector3(0, y1, 0), r, K_TUBE);
		if (lift == 2) {
			tube(mb, outer[i] + Vector3(0, top, 0), outer[j] + Vector3(0, top, 0), r, K_TUBE); // guard rail
			tube(mb, outer[i] + Vector3(0, y1 + 0.5f, 0), outer[j] + Vector3(0, y1 + 0.5f, 0), r * 0.8f, K_TUBE);
		}
	}
	// Two weathered boards per side (the gap keeps the wall readable from above).
	const Color plank = hex(0x76664C);
	const float e = SCAF_OUT + 0.05f;
	for (int bdx = 0; bdx < 2; ++bdx) {
		const float a = SCAF_IN + 0.04f + bdx * 0.34f, b = a + 0.24f;
		const Color c = vary(plank, 5u + static_cast<uint32_t>(bdx + lift * 2), 0.08f);
		abox(mb, Vector3(-b, y1 + 0.03f, -b), Vector3(e, y1 + 0.07f, -a), c); // north
		abox(mb, Vector3(-b, y1 + 0.03f, -a), Vector3(-a, y1 + 0.07f, e), c); // west
	}
	// Diagonal braces on the outer faces.
	const float s = SCAF_OUT + 0.04f;
	tube(mb, Vector3(-s, y0, -s), Vector3(0, y1, -s), r, K_TUBE);
	tube(mb, Vector3(s, y0, -s), Vector3(0, y1, -s), r, K_TUBE);
	tube(mb, Vector3(-s, y0, s), Vector3(-s, y1, 0), r, K_TUBE);
	tube(mb, Vector3(-s, y0, -s), Vector3(-s, y1, 0), r, K_TUBE);
}

// Roof formwork deck (near the end): plywood on the wall tops with a rebar grid.
void build_site_deck(MeshBuilder &mb) {
	const float H = BUNKER_HALF, y = BUNKER_WALL_TOP;
	abox(mb, Vector3(-H, y, -H), Vector3(H, y + 0.05f, H), K_PLY);
	for (int i = 0; i < 9; ++i) {
		const float t = -H + 0.4f + i * (2.0f * H - 0.8f) / 8.0f;
		abox(mb, Vector3(t - 0.012f, y + 0.07f, -H + 0.2f), Vector3(t + 0.012f, y + 0.095f, H - 0.2f), hex(0x5A3A26));
		abox(mb, Vector3(-H + 0.2f, y + 0.095f, t - 0.012f), Vector3(H - 0.2f, y + 0.12f, t + 0.012f), hex(0x5A3A26));
	}
	abox(mb, Vector3(-H - 0.05f, y, -H - 0.05f), Vector3(H + 0.05f, y + 0.3f, -H + 0.02f), K_TIMBER); // edge boards
	abox(mb, Vector3(-H - 0.05f, y, H - 0.02f), Vector3(H + 0.05f, y + 0.3f, H + 0.05f), K_TIMBER);
	abox(mb, Vector3(-H - 0.05f, y, -H), Vector3(-H + 0.02f, y + 0.3f, H), K_TIMBER);
	abox(mb, Vector3(H - 0.02f, y, -H), Vector3(H + 0.05f, y + 0.3f, H), K_TIMBER);
}

constexpr float CRANE_MAST = 11.5f;

// Tower crane mast (fixed part) with its footing; base at (0, 0, 0).
void build_crane_mast(MeshBuilder &mb, MeshBuilder &glow) {
	abox(mb, Vector3(-0.75f, -0.4f, -0.75f), Vector3(0.75f, 0.42f, 0.75f), K_CONCRETE_DK);
	const float m = 0.42f;
	const Vector3 c[4] = { Vector3(-m, 0, -m), Vector3(m, 0, -m), Vector3(m, 0, m), Vector3(-m, 0, m) };
	const Vector3 up(0, CRANE_MAST, 0), lift(0, 0.42f, 0);
	for (int i = 0; i < 4; ++i) {
		tube(mb, c[i] + lift, c[i] + up, 0.05f, K_CRANE);
	}
	for (int i = 0; i < 4; ++i) {
		const int j = (i + 1) % 4;
		lattice(mb, c[i] + lift, c[i] + up, c[j] + lift, c[j] + up, 10, 0.025f, K_CRANE);
	}
	// Work lamp on the mast (lit at night) facing the plot.
	abox(mb, Vector3(-0.2f, 6.8f, -0.6f), Vector3(0.2f, 7.1f, -0.45f), K_DARK);
	abox(glow, Vector3(-0.17f, 6.83f, -0.63f), Vector3(0.17f, 7.07f, -0.6f), Color(1, 1, 1));
}

// Slewing part, at the mast top, jib along local +X.
void build_crane_jib(MeshBuilder &mb, MeshBuilder &red) {
	abox(mb, Vector3(-0.7f, 0.0f, -0.7f), Vector3(0.7f, 0.5f, 0.7f), K_CRANE * 0.8f);
	abox(mb, Vector3(-0.2f, 0.0f, 0.75f), Vector3(0.75f, 1.1f, 1.6f), K_CRANE); // cab
	abox(mb, Vector3(0.75f, 0.45f, 0.82f), Vector3(0.78f, 1.0f, 1.52f), K_GLASS);
	const Vector3 apex(0, 3.4f, 0);
	const float m = 0.42f;
	for (int i = 0; i < 4; ++i) {
		const Vector3 c((i & 1) ? m : -m, 0.5f, (i & 2) ? m : -m);
		tube(mb, c, apex, 0.045f, K_CRANE);
	}
	// Jib: triangular lattice, two bottom chords and one top chord, 15 m.
	const float L = 12.5f, w = 0.42f, h0 = 0.55f, h1 = 1.5f;
	const Vector3 bl0(0.6f, h0, -w), bl1(L, h0, -w * 0.6f), br0(0.6f, h0, w), br1(L, h0, w * 0.6f), t0(0.6f, h1, 0), t1(L, h0 + 0.5f, 0);
	tube(mb, bl0, bl1, 0.045f, K_CRANE);
	tube(mb, br0, br1, 0.045f, K_CRANE);
	tube(mb, t0, t1, 0.045f, K_CRANE);
	lattice(mb, bl0, bl1, t0, t1, 12, 0.022f, K_CRANE);
	lattice(mb, br0, br1, t0, t1, 12, 0.022f, K_CRANE);
	lattice(mb, bl0, bl1, br0, br1, 12, 0.018f, K_CRANE);
	// Counter-jib with a walkway and concrete counterweights.
	const float C = -5.6f;
	abox(mb, Vector3(C, h0 - 0.08f, -0.45f), Vector3(-0.6f, h0, 0.45f), K_DARK);
	tube(mb, Vector3(-0.6f, h0, -0.45f), Vector3(C, h0, -0.45f), 0.05f, K_CRANE);
	tube(mb, Vector3(-0.6f, h0, 0.45f), Vector3(C, h0, 0.45f), 0.05f, K_CRANE);
	for (int i = 0; i < 3; ++i) {
		const float x = C + 0.05f + i * 0.42f;
		abox(mb, Vector3(x, h0 - 1.1f, -0.7f), Vector3(x + 0.38f, h0 + 0.5f, 0.7f), vary(K_CONCRETE, 31u + static_cast<uint32_t>(i), 0.05f));
	}
	// Tie bars from the apex.
	tube(mb, apex, Vector3(10.0f, h0 + 0.5f + (h1 - h0 - 0.5f) * (1.0f - 10.0f / L), 0), 0.025f, K_DARK);
	tube(mb, apex, Vector3(C + 0.6f, h0, 0.0f), 0.025f, K_DARK);
	// Trolley, hook cable, hook block and a hanging concrete bucket.
	const float tx = 7.0f;
	abox(mb, Vector3(tx - 0.35f, h0 - 0.25f, -0.35f), Vector3(tx + 0.35f, h0, 0.35f), K_DARK);
	const float hook = -5.0f;
	tube(mb, Vector3(tx - 0.08f, h0 - 0.25f, 0), Vector3(tx - 0.08f, hook + 0.3f, 0), 0.012f, K_DARK);
	tube(mb, Vector3(tx + 0.08f, h0 - 0.25f, 0), Vector3(tx + 0.08f, hook + 0.3f, 0), 0.012f, K_DARK);
	abox(mb, Vector3(tx - 0.18f, hook, -0.1f), Vector3(tx + 0.18f, hook + 0.32f, 0.1f), K_CRANE);
	tube(mb, Vector3(tx, hook, 0), Vector3(tx - 0.3f, hook - 0.6f, 0), 0.012f, K_DARK);
	tube(mb, Vector3(tx, hook, 0), Vector3(tx + 0.3f, hook - 0.6f, 0), 0.012f, K_DARK);
	ybox(mb, Vector3(tx, hook - 1.35f, 0), Vector2(0.18f, 0.18f), Vector2(0.4f, 0.4f), 0.75f, 0.0f, K_CONCRETE_DK);
	// Aviation lights: jib tip, apex, counter-jib end.
	abox(red, Vector3(L - 0.1f, h0 + 0.5f, -0.1f), Vector3(L + 0.1f, h0 + 0.7f, 0.1f), Color(1, 1, 1));
	abox(red, apex + Vector3(-0.1f, 0, -0.1f), apex + Vector3(0.1f, 0.2f, 0.1f), Color(1, 1, 1));
}

// ---- Barracks: long olive prefab hut along local X (length L, depth D), door on +Z.
void build_barracks(MeshBuilder &mb, MeshBuilder &glow, float L, float D) {
	const float hx = L * 0.5f, hz = D * 0.5f;
	const float floor0 = 0.42f, wall_top = 2.55f, ridge = 3.25f;
	// Piers and floor platform.
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 2; ++j) {
			const Vector3 p(-hx + 0.35f + i * (L - 0.7f) / 3.0f, -0.5f, j ? hz - 0.3f : -hz + 0.3f);
			abox(mb, p + Vector3(-0.2f, 0, -0.2f), p + Vector3(0.2f, floor0 + 0.5f - 0.1f, 0.2f), K_CONCRETE_DK);
		}
	}
	abox(mb, Vector3(-hx - 0.05f, floor0 - 0.12f, -hz - 0.05f), Vector3(hx + 0.05f, floor0, hz + 0.05f), K_TIMBER);
	// Walls with vertical panel seams.
	abox(mb, Vector3(-hx, floor0, -hz), Vector3(hx, wall_top, hz), K_OLIVE);
	const int panels = std::max(3, static_cast<int>(L / 1.1f));
	for (int i = 1; i < panels; ++i) {
		const float x = -hx + L * i / panels;
		abox(mb, Vector3(x - 0.03f, floor0, hz), Vector3(x + 0.03f, wall_top, hz + 0.02f), K_OLIVE_DK);
		abox(mb, Vector3(x - 0.03f, floor0, -hz - 0.02f), Vector3(x + 0.03f, wall_top, -hz), K_OLIVE_DK);
	}
	abox(mb, Vector3(-hx - 0.02f, floor0, -hz - 0.02f), Vector3(hx + 0.02f, floor0 + 0.12f, hz + 0.02f), K_OLIVE_DK); // skirting
	// Gable ends (triangles) and a shallow tin roof with an overhang and ridge cap.
	for (int sgn = -1; sgn <= 1; sgn += 2) {
		const float x = sgn * hx;
		mb.tri(Vector3(x, wall_top, -hz), Vector3(x, wall_top, hz), Vector3(x, ridge - 0.05f, 0), Vector3(x - sgn, wall_top, 0), K_OLIVE, Vector2());
	}
	const float ov = 0.3f, th = 0.08f;
	const float ey = wall_top - ov * (ridge - wall_top) / hz;
	for (int sgn = -1; sgn <= 1; sgn += 2) {
		const float ze = sgn * (hz + ov);
		const Vector3 k[8] = { Vector3(-hx - ov, ey, ze), Vector3(hx + ov, ey, ze), Vector3(hx + ov, ridge, 0), Vector3(-hx - ov, ridge, 0),
			Vector3(-hx - ov, ey + th, ze), Vector3(hx + ov, ey + th, ze), Vector3(hx + ov, ridge + th, 0), Vector3(-hx - ov, ridge + th, 0) };
		mb.hex(k, K_TIN, Vector2(), false);
		// Corrugation ribs.
		for (int i = 0; i <= 8; ++i) {
			const float x = -hx - ov + 0.2f + i * (L + 2.0f * ov - 0.4f) / 8.0f;
			const Vector3 a(x, ey + th, ze), b(x, ridge + th, 0);
			tube(mb, a + Vector3(0, 0.01f, 0), b + Vector3(0, 0.01f, 0), 0.025f, K_TIN * 0.85f);
		}
	}
	abox(mb, Vector3(-hx - ov, ridge + th - 0.02f, -0.12f), Vector3(hx + ov, ridge + th + 0.06f, 0.12f), K_TIN * 0.8f);
	// Stove pipe and an air-con box on the west end.
	tube(mb, Vector3(hx * 0.45f, ridge - 0.3f, -hz * 0.4f), Vector3(hx * 0.45f, ridge + 0.75f, -hz * 0.4f), 0.07f, K_DARK);
	abox(mb, Vector3(hx * 0.45f - 0.12f, ridge + 0.75f, -hz * 0.4f - 0.12f), Vector3(hx * 0.45f + 0.12f, ridge + 0.82f, -hz * 0.4f + 0.12f), K_DARK);
	abox(mb, Vector3(-hx - 0.45f, 0.75f, -0.4f), Vector3(-hx, 1.35f, 0.4f), hex(0x8A8C86));
	abox(mb, Vector3(-hx - 0.46f, 0.82f, -0.3f), Vector3(-hx - 0.44f, 1.28f, 0.3f), K_DARK);
	// Door on the long +Z side, steps, a small awning and a lamp; windows either side.
	const float dz = hz;
	abox(mb, Vector3(-0.5f, floor0, dz), Vector3(0.5f, floor0 + 2.0f, dz + 0.04f), K_STEEL);
	abox(mb, Vector3(-0.58f, floor0 + 2.0f, dz), Vector3(0.58f, floor0 + 2.08f, dz + 0.06f), K_OLIVE_DK);
	abox(mb, Vector3(0.28f, floor0 + 0.95f, dz + 0.04f), Vector3(0.38f, floor0 + 1.05f, dz + 0.08f), K_DARK);
	abox(mb, Vector3(-0.7f, floor0 - 0.18f, dz), Vector3(0.7f, floor0 - 0.02f, dz + 0.45f), K_TIMBER);
	abox(mb, Vector3(-0.7f, floor0 - 0.38f, dz + 0.3f), Vector3(0.7f, floor0 - 0.22f, dz + 0.75f), K_TIMBER);
	{
		const Vector3 k[8] = { Vector3(-0.85f, floor0 + 2.3f, dz), Vector3(0.85f, floor0 + 2.3f, dz), Vector3(0.85f, floor0 + 2.1f, dz + 0.8f), Vector3(-0.85f, floor0 + 2.1f, dz + 0.8f),
			Vector3(-0.85f, floor0 + 2.36f, dz), Vector3(0.85f, floor0 + 2.36f, dz), Vector3(0.85f, floor0 + 2.16f, dz + 0.8f), Vector3(-0.85f, floor0 + 2.16f, dz + 0.8f) };
		mb.hex(k, K_TIN, Vector2(), false);
	}
	abox(glow, Vector3(-0.12f, floor0 + 2.15f, dz + 0.02f), Vector3(0.12f, floor0 + 2.22f, dz + 0.16f), Color(1, 1, 1));
	auto window = [&](const Vector3 &c, bool on_z) {
		const float w = 0.42f, h = 0.32f, y0 = c.y - h, y1 = c.y + h;
		if (on_z) {
			const float s = c.z > 0 ? 1.0f : -1.0f;
			abox(mb, Vector3(c.x - w - 0.07f, y0 - 0.07f, std::min(c.z, c.z + s * 0.03f)), Vector3(c.x + w + 0.07f, y1 + 0.07f, std::max(c.z, c.z + s * 0.03f)), K_OLIVE_DK);
			abox(mb, Vector3(c.x - w, y0, std::min(c.z, c.z + s * 0.04f)), Vector3(c.x + w, y1, std::max(c.z, c.z + s * 0.04f)), K_GLASS);
			abox(mb, Vector3(c.x - 0.025f, y0, std::min(c.z, c.z + s * 0.05f)), Vector3(c.x + 0.025f, y1, std::max(c.z, c.z + s * 0.05f)), K_OLIVE_DK);
			abox(glow, Vector3(c.x - w + 0.03f, y0 + 0.03f, std::min(c.z + s * 0.04f, c.z + s * 0.045f)), Vector3(c.x - 0.03f, y1 - 0.03f, std::max(c.z + s * 0.04f, c.z + s * 0.045f)), Color(1, 1, 1));
			abox(glow, Vector3(c.x + 0.03f, y0 + 0.03f, std::min(c.z + s * 0.04f, c.z + s * 0.045f)), Vector3(c.x + w - 0.03f, y1 - 0.03f, std::max(c.z + s * 0.04f, c.z + s * 0.045f)), Color(1, 1, 1));
		} else {
			const float s = c.x > 0 ? 1.0f : -1.0f;
			abox(mb, Vector3(std::min(c.x, c.x + s * 0.03f), y0 - 0.07f, c.z - w - 0.07f), Vector3(std::max(c.x, c.x + s * 0.03f), y1 + 0.07f, c.z + w + 0.07f), K_OLIVE_DK);
			abox(mb, Vector3(std::min(c.x, c.x + s * 0.04f), y0, c.z - w), Vector3(std::max(c.x, c.x + s * 0.04f), y1, c.z + w), K_GLASS);
			abox(glow, Vector3(std::min(c.x + s * 0.04f, c.x + s * 0.045f), y0 + 0.03f, c.z - w + 0.03f), Vector3(std::max(c.x + s * 0.04f, c.x + s * 0.045f), y1 - 0.03f, c.z + w - 0.03f), Color(1, 1, 1));
		}
	};
	const float wy = floor0 + 1.35f;
	for (float t : { -0.62f, -0.3f, 0.3f, 0.62f }) {
		if (std::fabs(t) * hx > 0.9f) {
			window(Vector3(t * hx, wy, hz), true);
		}
	}
	for (float t : { -0.6f, 0.0f, 0.6f }) {
		window(Vector3(t * hx, wy, -hz), true);
	}
	window(Vector3(hx, wy, 0.0f), false);
	// A few sandbags against the door side corners.
	sandbag_wall(mb, Vector3(hx - 1.1f, 0.0f, hz + 0.32f), Vector3(hx - 0.1f, 0.0f, hz + 0.32f), 2, 503u);
	sandbag_wall(mb, Vector3(-hx + 0.1f, 0.0f, hz + 0.32f), Vector3(-hx + 1.1f, 0.0f, hz + 0.32f), 2, 607u);
}

// Pallet with strapped crates and a cargo net look.
void build_pallet(MeshBuilder &mb) {
	abox(mb, Vector3(-0.7f, 0.0f, -0.55f), Vector3(0.7f, 0.14f, 0.55f), K_TIMBER, true);
	abox(mb, Vector3(-0.62f, 0.14f, -0.48f), Vector3(-0.02f, 0.62f, 0.48f), K_OLIVE);
	abox(mb, Vector3(0.02f, 0.14f, -0.48f), Vector3(0.62f, 0.56f, -0.02f), K_OLIVE_DK);
	abox(mb, Vector3(0.02f, 0.14f, 0.02f), Vector3(0.62f, 0.56f, 0.48f), hex(0x6A5A3C));
	abox(mb, Vector3(-0.5f, 0.62f, -0.36f), Vector3(-0.08f, 0.9f, 0.36f), hex(0x5A6040));
	for (float x : { -0.35f, 0.35f }) {
		abox(mb, Vector3(x - 0.04f, 0.14f, -0.5f), Vector3(x + 0.04f, 0.64f, 0.5f), hex(0xB49A3E));
	}
	abox(mb, Vector3(-0.08f, 0.62f, -0.12f), Vector3(0.6f, 0.6f + 0.04f, 0.12f), hex(0xB49A3E));
}

} // namespace

void DPWorld::add_damage_overlays(StructVisual &v, Node3D *root, float hx, float hz, float h, uint32_t seed, const Color &debris) {
	// Three cumulative layers: soot and chips (< 75 %), cracks, more soot and rubble (< 50 %),
	// breaches with rebar and heavy rubble (< 25 %). Flat patches sit 2-3 cm off the faces.
	const Vector3 faces[4][2] = { { Vector3(0, 0, hz), Vector3(0, 0, 1) }, { Vector3(0, 0, -hz), Vector3(0, 0, -1) }, { Vector3(hx, 0, 0), Vector3(1, 0, 0) }, { Vector3(-hx, 0, 0), Vector3(-1, 0, 0) } };
	for (int lvl = 0; lvl < 3; ++lvl) {
		MeshBuilder mb;
		const uint32_t s0 = seed * 131u + static_cast<uint32_t>(lvl) * 7919u;
		const int patches = 3 + lvl;
		for (int i = 0; i < patches; ++i) {
			const uint32_t hh = s0 + static_cast<uint32_t>(i) * 613u;
			const int f = static_cast<int>(hash01(hh) * 4.0f) & 3;
			const Vector3 n = faces[f][1];
			const float span = (f < 2 ? hx : hz) * 0.8f;
			const Vector3 side = Vector3(0, 1, 0).cross(n);
			const float off = 0.025f + 0.004f * lvl + 0.002f * i;
			const Vector3 c = faces[f][0] + side * ((hash01(hh + 1u) * 2.0f - 1.0f) * span) + Vector3(0, h * (0.3f + 0.55f * hash01(hh + 2u)), 0) + n * off;
			if (lvl < 2) {
				wall_patch(mb, c, n, 0.8f + 0.5f * hash01(hh + 3u), 0.5f + 0.4f * hash01(hh + 4u), hh, K_SOOT);
				if (lvl == 1) { // crack: a zigzag of thin dark strips
					Vector3 p = c + Vector3(0, 0.3f, 0);
					for (int k = 0; k < 4; ++k) {
						const Vector3 q = p + side * ((hash01(hh + 10u + k) - 0.5f) * 0.5f) + Vector3(0, -0.35f, 0);
						tube(mb, p + n * 0.01f, q + n * 0.01f, 0.025f, K_SOOT);
						p = q;
					}
				}
			} else {
				// Breach: black hole with a lighter broken rim and bent rebar.
				wall_patch(mb, c, n, 0.75f, 0.55f, hh, K_CONCRETE_LT);
				wall_patch(mb, c + n * 0.01f, n, 0.55f, 0.4f, hh + 1u, hex(0x0B0C0C));
				for (int k = 0; k < 4; ++k) {
					const Vector3 a = c + side * ((hash01(hh + 20u + k) - 0.5f) * 0.9f) + Vector3(0, (hash01(hh + 30u + k) - 0.5f) * 0.6f, 0);
					tube(mb, a, a + n * 0.35f + Vector3(0, -0.15f, 0) + side * 0.1f, 0.015f, hex(0x6A3A22));
				}
			}
		}
		rubble_ring(mb, hx, hz, 4 + lvl * 5, 0.14f + 0.05f * lvl, s0 + 99u, lvl == 2 ? debris * 0.8f : debris);
		if (lvl == 2) {
			// Heavy chunks fallen against the walls (bigger than the scattered rubble).
			rubble_ring(mb, hx - 0.1f, hz - 0.1f, 5, 0.38f, s0 + 501u, debris * 1.1f);
		}
		MeshInstance3D *mi = add_built(root, mb, m_model_, Vector3(), false);
		v.damage[lvl] = mi;
		if (mi) {
			mi->set_visible(false);
		}
	}
	v.damage_state = 0;
}

void DPWorld::update_damage(StructVisual &v, const dp::Structure &s) {
	const float f = s.max_hp > 0.0f ? std::clamp(s.hp / s.max_hp, 0.0f, 1.0f) : 1.0f;
	const int state = f < 0.25f ? 3 : (f < 0.5f ? 2 : (f < 0.75f ? 1 : 0));
	if (state == v.damage_state) {
		return;
	}
	v.damage_state = state;
	for (int i = 0; i < 3; ++i) {
		if (v.damage[i]) {
			v.damage[i]->set_visible(state > i);
		}
	}
}

void DPWorld::make_command_post_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	Vector3 lamp_pos(0, 3.6f, 1.6f);
	float lamp_range = 26.0f, lamp_energy = 2.6f;
	if (s.stage == 0) {
		post_body(root, m_concrete_, m_olive_, m_dark_metal_, m_sandbag_);
	} else if (s.stage == 1) {
		// The post where it stands inside the plot; around it the bunker going up: muddy ground,
		// foundation slab, walls rising with progress under travelling formwork, scaffold lifts
		// that follow the walls, roof formwork near the end, and a tower crane in the free corner.
		const dp::CellPos pc = game_.hq_post_cell();
		const dp::Vec2 c = s.center();
		const Vector3 post_off((static_cast<float>(pc.x) + 1.0f) * dp::CELL - c.x, 0, (static_cast<float>(pc.y) + 1.0f) * dp::CELL - c.y);
		Node3D *post = memnew(Node3D);
		post->set_position(post_off);
		root->add_child(post);
		post_body(post, m_concrete_, m_olive_, m_dark_metal_, m_sandbag_);
		v.site_post = post;
		MeshBuilder ground_mb;
		abox(ground_mb, Vector3(-4.0f, -0.6f, -4.0f), Vector3(4.0f, 0.1f, 4.0f), K_SOIL);
		abox(ground_mb, Vector3(-BUNKER_HALF - 0.1f, 0.1f, -BUNKER_HALF - 0.1f), Vector3(BUNKER_HALF + 0.1f, SITE_SLAB, BUNKER_HALF + 0.1f), K_CONCRETE_LT);
		// Crane corner: the quadrant away from the post.
		const float sx = post_off.x > 0.5f ? -1.0f : 1.0f, sz = post_off.z > 0.5f ? -1.0f : (post_off.z < -0.5f ? 1.0f : -1.0f);
		const Vector3 crane_pos(sx * 2.45f, SITE_SLAB, sz * 2.45f);
		add_built(root, ground_mb, m_model_);
		MeshBuilder walls;
		build_site_walls(walls);
		v.site_forms = memnew(Node3D);
		v.site_forms->set_position(Vector3(0, SITE_SLAB, 0));
		root->add_child(v.site_forms);
		add_built(v.site_forms, walls, m_model_);
		MeshBuilder band;
		build_site_band(band);
		v.site_band = memnew(Node3D);
		root->add_child(v.site_band);
		add_built(v.site_band, band, m_model_);
		for (int i = 0; i < 3; ++i) {
			MeshBuilder lift;
			build_scaffold_lift(lift, i);
			v.site_lifts[i] = memnew(Node3D);
			v.site_lifts[i]->set_visible(false);
			root->add_child(v.site_lifts[i]);
			add_built(v.site_lifts[i], lift, m_model_);
		}
		MeshBuilder deck;
		build_site_deck(deck);
		v.site_deck = memnew(Node3D);
		v.site_deck->set_visible(false);
		root->add_child(v.site_deck);
		add_built(v.site_deck, deck, m_model_);
		// Crane: mast, then the slewing part (v.head) turning slowly back and forth over the plot.
		MeshBuilder mast, mast_glow, jib, jib_red;
		build_crane_mast(mast, mast_glow);
		build_crane_jib(jib, jib_red);
		Node3D *crane = memnew(Node3D);
		crane->set_position(crane_pos);
		// Lamp side (-Z of the mast) faces the plot centre.
		crane->set_rotation(Vector3(0, std::atan2(sx, sz), 0));
		root->add_child(crane);
		add_built(crane, mast, m_model_);
		v.glow = memnew(Node3D);
		v.glow->set_visible(false);
		crane->add_child(v.glow);
		add_built(v.glow, mast_glow, m_lamp_glow_, Vector3(), false);
		v.head = memnew(Node3D);
		v.head->set_position(crane_pos + Vector3(0, CRANE_MAST, 0));
		root->add_child(v.head);
		add_built(v.head, jib, m_model_);
		v.beacon_mesh = add_built(v.head, jib_red, m_red_light_, Vector3(), false);
		if (v.beacon_mesh) {
			v.beacon_mesh->set_visible(false);
		}
		v.head_yaw = std::atan2(sz, -sx); // jib (+X) towards the plot centre
		v.spin = hash01(static_cast<uint32_t>(s.x * 31 + s.y)) * 20.0f;
		v.head->set_rotation(Vector3(0, v.head_yaw, 0));
		v.site_progress = -1.0f;
		lamp_pos = crane_pos + Vector3(-sx * 0.8f, 7.0f, -sz * 0.8f);
		lamp_range = 22.0f;
		lamp_energy = 2.2f;
	} else {
		MeshBuilder mb, glow, red;
		build_bunker(mb, glow, red);
		add_built(root, mb, m_model_);
		v.glow = memnew(Node3D);
		v.glow->set_visible(false);
		root->add_child(v.glow);
		add_built(v.glow, glow, m_lamp_glow_, Vector3(), false);
		v.beacon_mesh = add_built(root, red, m_red_light_, Vector3(), false);
		if (v.beacon_mesh) {
			v.beacon_mesh->set_visible(false);
		}
		add_damage_overlays(v, root, BUNKER_HALF, BUNKER_HALF, BUNKER_WALL_TOP, static_cast<uint32_t>(s.x * 73 + s.y * 151), K_CONCRETE);
		lamp_pos = Vector3(0, 3.1f, 5.0f);
		lamp_range = 16.0f;
		lamp_energy = 2.4f;
	}
	v.lamp = memnew(OmniLight3D);
	v.lamp->set_color(C_SODIUM);
	v.lamp->set_param(Light3D::PARAM_RANGE, lamp_range);
	v.lamp->set_param(Light3D::PARAM_ENERGY, lamp_energy);
	v.lamp->set_position(lamp_pos);
	v.lamp->set_visible(false);
	root->add_child(v.lamp);
}

void DPWorld::update_hq_visual(StructVisual &v, const dp::Structure &s, float real_dt, bool night) {
	if (v.lamp->is_visible() != night) {
		v.lamp->set_visible(night);
	}
	if (v.glow && v.glow->is_visible() != night) {
		v.glow->set_visible(night);
	}
	if (v.beacon_mesh) {
		const bool on = night && std::fmod(anim_time_, 1.6f) < 0.8f;
		if (v.beacon_mesh->is_visible() != on) {
			v.beacon_mesh->set_visible(on);
		}
	}
	if (v.site_forms) {
		const float pr = game_.hq_progress();
		if (std::fabs(pr - v.site_progress) > 0.002f) {
			v.site_progress = pr;
			const float k = std::max(0.04f, pr);
			const float top = SITE_SLAB + SITE_WALL_H * k;
			v.site_forms->set_scale(Vector3(1.0f, k, 1.0f));
			v.site_band->set_position(Vector3(0, top, 0));
			v.site_band->set_visible(pr < 0.97f);
			for (int i = 0; i < 3; ++i) {
				const bool show = top >= SCAF_LEVEL[i] - 0.45f;
				if (v.site_lifts[i]->is_visible() != show) {
					v.site_lifts[i]->set_visible(show);
				}
			}
			const bool deck = pr >= 0.85f;
			if (v.site_deck->is_visible() != deck) {
				v.site_deck->set_visible(deck);
				v.site_post->set_visible(!deck);
			}
		}
		// Crane slews slowly back and forth over the plot (game time, frozen while paused).
		const float dt = real_dt * static_cast<float>(time_scale_);
		if (dt > 0.0f && v.head) {
			v.spin += dt;
			v.head->set_rotation(Vector3(0, v.head_yaw + 0.75f * std::sin(v.spin * 0.12f), 0));
		}
	}
	if (s.stage == 2) {
		update_damage(v, s);
	}
}

void DPWorld::make_barracks_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Built along local X, turned with the rotation (odd rotations run along Z).
	const float L = static_cast<float>(std::max(s.w, s.h)) * dp::CELL - 0.5f;
	const float D = static_cast<float>(std::min(s.w, s.h)) * dp::CELL - 0.7f;
	Node3D *body = memnew(Node3D);
	body->set_rotation(Vector3(0, -static_cast<float>(s.rotation) * dp::PI * 0.5f, 0));
	root->add_child(body);
	MeshBuilder mb, glow;
	build_barracks(mb, glow, L, D);
	add_built(body, mb, m_model_);
	v.glow = memnew(Node3D);
	v.glow->set_visible(false);
	body->add_child(v.glow);
	add_built(v.glow, glow, m_lamp_glow_, Vector3(), false);
	// Warm window spill: a low light in front of the long side lays a pool on the ground (phase 5).
	v.lamp = memnew(OmniLight3D);
	v.lamp->set_color(C_SODIUM.lerp(Color(1, 1, 1), 0.2f));
	v.lamp->set_param(Light3D::PARAM_RANGE, std::max(L * 0.75f, 6.0f));
	v.lamp->set_param(Light3D::PARAM_ENERGY, 1.2f);
	v.lamp->set_param(Light3D::PARAM_SHADOW_BIAS, 0.06f);
	v.lamp->set_shadow_mode(OmniLight3D::SHADOW_DUAL_PARABOLOID);
	v.lamp->set_shadow(false);
	v.lamp->set_position(Vector3(0.0f, 1.6f, D * 0.5f + 1.2f));
	v.lamp->set_visible(false);
	body->add_child(v.lamp);
	add_damage_overlays(v, body, L * 0.5f, D * 0.5f, 2.4f, static_cast<uint32_t>(s.x * 97 + s.y * 13), K_OLIVE);
}

void DPWorld::build_bodies() {
	if (m_body_.is_null()) {
		// Graphics phase 7 item 4: a killed walker falls (hand-keyed fall clips, people::body_anim)
		// and lies where it landed; without the clip texture, the static lying pose.
		const people::HumanClips &banim = people::body_anim();
		body_vat_ = banim.ok;
		m_body_ = shader_mat(people::body_shader_code(&banim));
		m_body_->set_shader_parameter("night", 0.0f);
		m_body_->set_shader_parameter("night_tint", hex(0x8FA0B8));
		if (banim.ok) {
			if (body_anim_tex_.is_null()) {
				body_anim_tex_ = ImageTexture::create_from_image(banim.img);
			}
			m_body_->set_shader_parameter("anim_tex", body_anim_tex_);
		}
		m_blood_ = shader_mat(BLOOD_SHADER);
	}
	// Bodies: the walker mesh with the lying pose shader; colour + custom data (both needed for
	// custom data in the Compatibility renderer). No shadows.
	bodies_mm_.init(content_, walker_mesh_, true, false, dp::BODY_MAX, true, true);
	body_cache_.clear();
	decal_cache_.clear();
	bodies_mm_.inst->set_material_override(m_body_);
	Ref<PlaneMesh> quad;
	quad.instantiate();
	quad->set_size(Vector2(1.0f, 1.0f));
	quad->set_material(m_blood_);
	decals_mm_.init(content_, quad, true, false, dp::DECAL_MAX, true, false);
}

void DPWorld::update_bodies() {
	if (!bodies_mm_.inst) {
		return;
	}
	// Terrain normal from four height samples around (x, y).
	auto normal_at = [&](float x, float y, float d) {
		const float hx = ground(x + d, y) - ground(x - d, y);
		const float hz = ground(x, y + d) - ground(x, y - d);
		return Vector3(-hx, 2.0f * d, -hz).normalized();
	};
	auto tilt_to = [](const Vector3 &n) {
		const float c = n.y;
		if (c > 0.9999f) {
			return Basis();
		}
		const Vector3 axis = Vector3(0, 1, 0).cross(n).normalized();
		return Basis(axis, std::acos(std::clamp(c, -1.0f, 1.0f)));
	};
	auto bits = [](uint32_t u) {
		float f;
		std::memcpy(&f, &u, sizeof f);
		return f;
	};
	// Body cache slot: [0..3] key (x, y, yaw, look bits), [4..15] transform at sink 0,
	// [16..18] terrain normal, [19] pose hash, [20] face down (1) / up (0); with the fall clips
	// (body_vat_) [19] is the clip code and [20] 1 / the clip's length in seconds.
	constexpr int BC = 21;
	const std::vector<dp::Body> &bodies = game_.bodies();
	if (body_cache_.size() < bodies.size() * BC) {
		body_cache_.resize(bodies.size() * BC, std::nanf(""));
	}
	const Basis face_down(Vector3(1, 0, 0), -dp::PI * 0.5f);
	const Basis face_up(Vector3(1, 0, 0), dp::PI * 0.5f);
	float *p = bodies_mm_.begin(static_cast<int>(bodies.size()));
	const int st = bodies_mm_.stride();
	int k = 0;
	for (size_t i = 0; i < bodies.size(); ++i) {
		const dp::Body &b = bodies[i];
		if (!b.active) {
			continue;
		}
		float *c = body_cache_.data() + i * BC;
		const float lk = bits(b.look);
		if (!(c[0] == b.x && c[1] == b.y && c[2] == b.yaw && std::memcmp(&c[3], &lk, sizeof lk) == 0)) {
			// New body in this slot: face down (fell forward) or on its back (fell backward), yaw
			// jitter, a slight roll, a pose hash for the limbs; lies along the terrain with the
			// hips where the walker fell.
			const uint32_t h = mix32(b.look * 2654435761u ^ static_cast<uint32_t>(b.x * 64.0f) ^ (static_cast<uint32_t>(b.y * 64.0f) << 12));
			const Vector3 n = normal_at(b.x, b.y, 0.7f);
			if (body_vat_) {
				// Fall clip: stands where the walker was, facing its way (a little jitter), along the
				// terrain; the clip lays it down (about 3 in 5 forward). The lying pose rests on the
				// ground at the clip's end, so the sink below needs no change.
				const people::HumanClips &ba = people::body_anim();
				const float r = hash01(h);
				const int clip = r < 0.24f ? people::BODY_FWD : (r < 0.48f ? people::BODY_SPRAWL : (r < 0.62f ? people::BODY_KNEES : (r < 0.82f ? people::BODY_BACK : people::BODY_SIT)));
				const float yaw = b.yaw + (hash01(h + 1u) - 0.5f) * 0.3f;
				put_basis(c + 4, tilt_to(n) * Basis(Vector3(0, 1, 0), yaw), world_pos(b.x, b.y));
				c[19] = (static_cast<float>(clip) + 0.5f) / 8.0f;
				c[20] = 1.0f / std::max(ba.clip[clip].seconds, 0.05f);
			} else {
				const bool down = hash01(h) < 0.65f;
				const float yaw = b.yaw + (hash01(h + 1u) - 0.5f) * 0.9f;
				const float roll = (hash01(h + 2u) - 0.5f) * 0.3f;
				const Basis basis = tilt_to(n) * Basis(Vector3(0, 1, 0), yaw) * (down ? face_down : face_up) * Basis(Vector3(0, 1, 0), roll);
				const Vector3 hip = basis.xform(Vector3(0, 0.95f, 0));
				put_basis(c + 4, basis, world_pos(b.x, b.y) - hip + n * 0.12f);
				c[19] = hash01(h + 3u);
				c[20] = down ? 1.0f : 0.0f;
			}
			c[0] = b.x;
			c[1] = b.y;
			c[2] = b.yaw;
			std::memcpy(&c[3], &lk, sizeof lk);
			c[16] = n.x;
			c[17] = n.y;
			c[18] = n.z;
		}
		float *q = p + k * st;
		std::memcpy(q, c + 4, 12 * sizeof(float));
		const float sink = b.sink();
		if (sink > 0.0f) { // sinks along the terrain normal
			q[3] -= c[16] * 0.55f * sink;
			q[7] -= c[17] * 0.55f * sink;
			q[11] -= c[18] * 0.55f * sink;
		}
		put_color(q, people::walker_outfit(b.look));
		// Fall clips: (fall time 0..1, sink, seed, clip code); static: (pose hash, sink, seed, face down).
		q[16] = body_vat_ ? std::min(b.t * c[20], 1.0f) : c[19];
		q[17] = sink;
		q[18] = hash01(b.look * 2246822519u + 7u); // the walker's seed: same clothes, size, mirroring
		q[19] = body_vat_ ? c[19] : c[20];
		++k;
	}
	bodies_mm_.count = k;
	bodies_mm_.end();
	// Decal cache slot: [0..3] key (x, y, yaw, size), [4..15] transform, [16] shape seed.
	constexpr int DC = 17;
	const std::vector<dp::Decal> &decals = game_.decals();
	if (decal_cache_.size() < decals.size() * DC) {
		decal_cache_.resize(decals.size() * DC, std::nanf(""));
	}
	float *dq = decals_mm_.begin(static_cast<int>(decals.size()));
	const int ds = decals_mm_.stride();
	k = 0;
	for (size_t i = 0; i < decals.size(); ++i) {
		const dp::Decal &d = decals[i];
		if (!d.active) {
			continue;
		}
		float *c = decal_cache_.data() + i * DC;
		if (!(c[0] == d.x && c[1] == d.y && c[2] == d.yaw && c[3] == d.size)) {
			const Vector3 n = normal_at(d.x, d.y, 0.5f * d.size);
			const Basis basis = tilt_to(n) * Basis(Vector3(0, 1, 0), d.yaw) * Basis::from_scale(Vector3(d.size * 1.7f, 1.0f, d.size * 1.3f));
			put_basis(c + 4, basis, world_pos(d.x, d.y) + n * 0.03f);
			c[0] = d.x;
			c[1] = d.y;
			c[2] = d.yaw;
			c[3] = d.size;
			c[16] = hash01(mix32(static_cast<uint32_t>(d.x * 97.0f) ^ (static_cast<uint32_t>(d.y * 89.0f) << 11)));
		}
		float *q = dq + k * ds;
		std::memcpy(q, c + 4, 12 * sizeof(float));
		put_color(q, Color(c[16], 0.0f, 0.0f, d.alpha()));
		++k;
	}
	decals_mm_.count = k;
	decals_mm_.end();
}


// ---------------------------------------------------------------- step 3d models
// Soldiers (rifle squads and sniper teams), the CIWS, the automatic-turret sensor and the troop
// helicopter. Soldiers are two MultiMeshes (rifleman / sniper mesh) with their own small pose
// shader; their muzzle flashes a third. Rifle and CIWS tracers go through the MG tracer batch.

namespace {

const Color C_OLIVE_SOLDIER = hex(0x4A4F33); // house olive
const Color C_SNIPER = hex(0x4E5434); // ghillie / sniper base (greener than the rifle squads)
const Color C_AMBER = hex(0xFFA51F);
const Color C_CIWS_WHITE = hex(0xC8CBC6);
const Color C_CIWS_GREY = hex(0x8E938F);

// Soldier model and pose shader: dp_people.cpp (arms + rifle pitch about the shoulder line).
constexpr float SOLDIER_SCALE = 0.97f;
constexpr float SOLDIER_PIVOT_Y = 1.42f, SOLDIER_PIVOT_Z = -0.02f; // shoulder line (shader `sh`)
constexpr float SOLDIER_READY = -0.4f; // rifle pitch on patrol (shader `ready`)
constexpr float SOLDIER_PARAPET_INSET = 0.36f; // closest a soldier steps to the wall line for a steep shot
const Vector3 &RIFLE_MUZZLE = people::RIFLE_MUZZLE;
const Vector3 &SNIPER_MUZZLE = people::SNIPER_MUZZLE;
constexpr float CIWS_TIP = 1.6f; // barrel tip ahead of the elevation pivot (tracers start there)

// How far inside the wall's centre line soldiers stand on the walkway (walkway_height() in
// dp_world.h; middle of the boards; on tier 7 close to the parapet).
float walkway_inset(int tier) {
	switch (tier) {
		case 4:
			return 0.72f;
		case 6:
			return 0.92f;
		case 7:
			return 0.62f;
		default:
			return 0.6f;
	}
}

// Pitches a point of the rifle piece about the shoulder line (as the soldier shader does).
Vector3 soldier_pose(const Vector3 &p, float a) {
	const float c = std::cos(a), s = std::sin(a);
	const float ry = p.y - SOLDIER_PIVOT_Y, rz = p.z - SOLDIER_PIVOT_Z;
	return Vector3(p.x, SOLDIER_PIVOT_Y + c * ry - s * rz, SOLDIER_PIVOT_Z + s * ry + c * rz);
}

// Aiming pose of a point of the rifle (UV.y = 1): raised by AIM_LIFT, pitched by `a` about the
// raised shoulder pivot, the upper body leaned forward by `lean` about the hips (soldier shader).
Vector3 soldier_aim_pose(const Vector3 &p, float a, float lean) {
	const Vector3 L = people::AIM_LIFT;
	const Vector3 P = people::SHOULDER_PIVOT + L;
	const Vector3 q = p + L;
	const float c = std::cos(a), s = std::sin(a);
	const float ry = q.y - P.y, rz = q.z - P.z;
	Vector3 r(q.x, P.y + c * ry - s * rz, P.z + s * ry + c * rz);
	const Vector3 H = people::HIP_PIVOT;
	const float cl = std::cos(-lean), sl = std::sin(-lean);
	const float hy = r.y - H.y, hz = r.z - H.z;
	return Vector3(r.x, H.y + cl * hy - sl * hz, H.z + sl * hy + cl * hz);
}

// Local (put_yaw frame, unscaled) -> world offset.
Vector3 yaw_xform(const Vector3 &l, float yaw) {
	const float c = std::cos(yaw), s = std::sin(yaw);
	return Vector3(c * l.x + s * l.z, l.y, -s * l.x + c * l.z);
}

// Clip soldiers: turns the body (yaw) and pitches the rifle (a, relative to the leaned torso) so the
// drawn bore line, muzzle -> barrel direction as people::SoldierRifle gives it (the shader's pose),
// passes through aim_pt. base = the soldier's feet (world).
void solve_soldier_aim(const people::SoldierRifle &rp, const Vector3 &muzzle_l, const Vector3 &base, const Vector3 &aim_pt, float lean, float &yaw, float &a) {
	const Vector3 w = (aim_pt - base) / SOLDIER_SCALE;
	for (int it = 0; it < 4; ++it) {
		const Vector3 m = rp.point(muzzle_l, a, lean);
		const Vector3 d = rp.dir(Vector3(0, 0, -1), a, lean);
		const float c = std::cos(yaw), s = std::sin(yaw);
		const Vector3 to = Vector3(c * w.x - s * w.z, w.y, s * w.x + c * w.z) - m; // target in the body frame
		yaw = dp::wrap_angle(yaw + dp::wrap_angle(std::atan2(-to.x, -to.z) - std::atan2(-d.x, -d.z)));
		const float e = std::atan2(to.y, std::sqrt(to.x * to.x + to.z * to.z)) - std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z));
		// Down to ~80 degrees below the horizon at most, and within the arms' reach.
		a = std::clamp(a + e, std::max(-1.3f, lean - 1.4f), 0.45f);
	}
}

// Cross-fade length between two soldier clips (seconds).
float soldier_fade(int from, int to) {
	using SA = people::SoldierAnim;
	auto aimish = [](int c) { return c == SA::AIM || c == SA::FIRE || c == SA::KNEEL_AIM || c == SA::KNEEL_FIRE; };
	auto kneel = [](int c) { return c == SA::KNEEL_AIM || c == SA::KNEEL_FIRE; };
	if (aimish(from) && aimish(to)) {
		if (kneel(from) != kneel(to)) {
			return 0.45f; // down onto the knee / up
		}
		return to == SA::FIRE || to == SA::KNEEL_FIRE ? 0.04f : 0.1f; // the shot; settling back
	}
	if (aimish(to)) {
		return kneel(to) ? 0.45f : 0.2f; // bringing the rifle up
	}
	if (aimish(from)) {
		return 0.4f; // back to the low ready
	}
	return 0.3f;
}

bool is_wall_cell(const dp::Structure *s) {
	return s && (s->kind == dp::Kind::Wall || s->kind == dp::Kind::Gate || dp::is_wall_mount(*s) || is_vehicle_gate(s));
}

} // namespace

float DPWorld::soldier_muzzle_height(int tier, bool on_mg) const {
	const float deck = on_mg ? mg_deck_height(true, tier) : walkway_height(tier);
	return deck + RIFLE_MUZZLE.y * SOLDIER_SCALE;
}

Ref<ArrayMesh> DPWorld::debug_soldier_mesh(bool sniper) const {
	return people::make_soldier_mesh(Ref<Material>(), sniper);
}

Ref<ShaderMaterial> DPWorld::debug_soldier_material(bool clips) const {
	// game/dev/soldier_showcase.gd: the soldier material, from the clip texture (clips = true, as in
	// the game when it loads) or procedural (the fallback / the old pose shader).
	const people::SoldierAnim &anim = people::soldier_anim();
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(people::soldier_shader_code(clips ? &anim : nullptr));
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	m->set_shader_parameter("night", 0.0f);
	m->set_shader_parameter("ready", SOLDIER_READY);
	if (clips && anim.ok) {
		m->set_shader_parameter("anim_tex", ImageTexture::create_from_image(anim.img));
	}
	return m;
}

Dictionary DPWorld::debug_soldier_pose(bool sniper, const Dictionary &state) const {
	// game/dev/soldier_showcase.gd: one clip soldier posed as update_soldiers poses it. state: clip,
	// u (clip time 0..1), optional clip_b / u_b / kb (fading out), base (feet, world), yaw, lean,
	// seed, and either target (world point: yaw and pitch solved so the bore passes through it) or
	// pitch. Returns custom (INSTANCE_CUSTOM), alpha (instance colour alpha), yaw, pitch, muzzle and
	// dir (the drawn muzzle and barrel, world) and ok = false without the clip texture.
	Dictionary r;
	const people::SoldierAnim &sa = people::soldier_anim();
	r["ok"] = sa.ok;
	if (!sa.ok) {
		return r;
	}
	static const char *NAMES[people::SoldierAnim::CLIP_COUNT] = { "patrol", "move", "idle", "aim", "fire", "kneel_aim", "kneel_fire" };
	auto clip_of = [](const String &n) {
		for (int c = 0; c < people::SoldierAnim::CLIP_COUNT; ++c) {
			if (n == NAMES[c]) {
				return c;
			}
		}
		return static_cast<int>(people::SoldierAnim::IDLE);
	};
	const int rig = sniper ? people::SoldierAnim::SNIPER : people::SoldierAnim::RIFLE;
	const int ca = clip_of(state.get("clip", "idle"));
	const int cb = clip_of(state.get("clip_b", state.get("clip", "idle")));
	const float kb = std::clamp(static_cast<float>(state.get("kb", 0.0)), 0.0f, 0.999f);
	const float ra = sa.row_at(rig, ca, static_cast<float>(state.get("u", 0.0)));
	const float rb = sa.row_at(rig, cb, static_cast<float>(state.get("u_b", 0.0)));
	const Vector3 base = state.get("base", Vector3());
	float yaw = state.get("yaw", 0.0);
	const float lean = state.get("lean", 0.0);
	float a = state.get("pitch", 0.0);
	const float seed = state.get("seed", 0.5);
	const people::SoldierRifle rp = people::soldier_rifle_pose(sa, ra, rb, kb);
	const Vector3 &muzzle_l = sniper ? SNIPER_MUZZLE : RIFLE_MUZZLE;
	if (state.has("target")) {
		const Vector3 t = state["target"];
		a = std::atan2(t.y - base.y - (SOLDIER_PIVOT_Y + people::AIM_LIFT.y) * SOLDIER_SCALE, std::max(Vector2(t.x - base.x, t.z - base.z).length(), 0.3f)) + lean;
		yaw = dp::yaw_of(t.x - base.x, t.z - base.z);
		solve_soldier_aim(rp, muzzle_l, base, t, lean, yaw, a);
	}
	r["custom"] = Color(ra, rb, 2.0f * std::floor(seed * 1023.0f + 0.5f) + kb, a);
	r["alpha"] = lean;
	r["yaw"] = yaw;
	r["pitch"] = a;
	r["muzzle"] = base + yaw_xform(rp.point(muzzle_l, a, lean), yaw) * SOLDIER_SCALE;
	r["dir"] = yaw_xform(rp.dir(Vector3(0, 0, -1), a, lean), yaw);
	return r;
}

void DPWorld::build_soldiers() {
	if (m_soldier_.is_null()) {
		// Graphics phase 7: hand-keyed clips from the soldier clip texture (people::soldier_anim,
		// docs/ARCHITECTURE.md "Soldier animation (VAT)"); without it, the procedural pose shader.
		const people::SoldierAnim &anim = people::soldier_anim();
		soldier_vat_ = anim.ok;
		m_soldier_ = shader_mat(people::soldier_shader_code(&anim));
		m_soldier_->set_shader_parameter("night", 0.0f);
		m_soldier_->set_shader_parameter("ready", SOLDIER_READY);
		if (anim.ok) {
			if (soldier_anim_tex_.is_null()) {
				soldier_anim_tex_ = ImageTexture::create_from_image(anim.img);
			}
			m_soldier_->set_shader_parameter("anim_tex", soldier_anim_tex_);
		}
	}
	soldiers_mm_.init(content_, people::make_soldier_mesh(m_soldier_, false), true, true, 64, true, true);
	snipers_mm_.init(content_, people::make_soldier_mesh(m_soldier_, true), true, true, 16, true, true);
	soldier_flash_mm_.init(content_, flash_mesh_, false, false, 16, true, false);
	soldier_muzzles_.clear();
}

void DPWorld::update_soldiers(float real_dt) {
	const people::SoldierAnim &sa = people::soldier_anim();
	if ((++soldier_frame_ & 63u) == 0u) { // prune slots no soldier has used for a while
		for (auto it = soldier_who_.begin(); it != soldier_who_.end();) {
			if (soldier_frame_ - it->second.seen > 8u) {
				soldier_aim_.erase(it->first);
				soldier_clip_.erase(it->first);
				it = soldier_who_.erase(it);
			} else {
				++it;
			}
		}
	}
	int n_rifle = 0, n_sniper = 0, n_flash = 0;
	for (const dp::Squad &q : game_.squads()) {
		const int n = static_cast<int>(q.soldiers.size());
		(q.kind == dp::SquadKind::Sniper ? n_sniper : n_rifle) += n;
		for (const dp::Soldier &so : q.soldiers) {
			n_flash += so.flash > 0.0f && !so.inside ? 1 : 0;
		}
	}
	float *pr = soldiers_mm_.begin(n_rifle);
	float *ps = snipers_mm_.begin(n_sniper);
	float *pf = soldier_flash_mm_.begin(n_flash);
	const int st = soldiers_mm_.stride();
	int kr = 0, ks = 0, kf = 0;
	soldier_muzzles_.clear();
	// Rifle shots fired since the last frame (not yet moved onto a muzzle): core origin = the
	// soldier's position, end = the target's chest (or where a miss ends).
	struct NewShot {
		int squad;
		float x, y, yaw;
		bool hit;
		Vector3 end;
	};
	std::vector<NewShot> new_shots;
	for (const Tracer &t : tracers_) {
		if (!t.snapped && t.streak == 2.5f) {
			new_shots.push_back({ t.squad, t.origin.x, t.origin.z, t.shot_yaw, t.hit, t.origin + t.dir * t.length });
		}
	}
	const dp::CellPos cpc = game_.command_post_cell();
	const dp::Structure *cps = game_.structure_at(cpc);
	const dp::Vec2 cp = cps ? cps->center() : dp::cell_center(cpc.x, cpc.y);
	const int mw = game_.terrain.w;
	// Wall frame at a cell: along-wall unit u, inward unit n (towards the post, where walkways
	// are) and a factor for the inset (corners: along the inner diagonal).
	auto wall_frame = [&](int cx, int cy, Vector2 &u, Vector2 &nn) {
		auto wall = [&](int x, int y) { return is_wall_cell(game_.structure_at({ x, y })); };
		const dp::Vec2 c = dp::cell_center(cx, cy);
		const float tx = cp.x - c.x, ty = cp.y - c.y;
		const bool ew = wall(cx + 1, cy) || wall(cx - 1, cy);
		const bool ns = wall(cx, cy + 1) || wall(cx, cy - 1);
		if (ew && ns) {
			nn = Vector2(tx >= 0.0f ? 0.7071f : -0.7071f, ty >= 0.0f ? 0.7071f : -0.7071f);
			u = Vector2(-nn.y, nn.x);
			return 1.25f;
		}
		if (ew) {
			u = Vector2(1, 0);
		} else if (ns) {
			u = Vector2(0, 1);
		} else if (wall(cx + 1, cy + 1) || wall(cx - 1, cy - 1)) {
			u = Vector2(0.7071f, 0.7071f);
		} else if (wall(cx + 1, cy - 1) || wall(cx - 1, cy + 1)) {
			u = Vector2(0.7071f, -0.7071f);
		} else {
			const float d = std::sqrt(tx * tx + ty * ty);
			nn = d > 1e-3f ? Vector2(tx / d, ty / d) : Vector2(0, 1);
			u = Vector2(-nn.y, nn.x);
			return 1.0f;
		}
		nn = Vector2(-u.y, u.x);
		if (nn.x * tx + nn.y * ty < 0.0f) {
			nn = -nn;
		}
		return 1.0f;
	};
	for (const dp::Squad &q : game_.squads()) {
		const bool sniper = q.kind == dp::SquadKind::Sniper;
		const Vector3 &muzzle_l = sniper ? SNIPER_MUZZLE : RIFLE_MUZZLE;
		for (size_t i = 0; i < q.soldiers.size(); ++i) {
			const dp::Soldier &so = q.soldiers[i];
			if (so.inside) {
				continue;
			}
			// Walkway cell under the soldier, or the one it is climbing onto (lifted with progress).
			int cell = so.on_cell;
			float up = 1.0f;
			if (cell < 0 && so.climbing && (so.climb_cell >= 0 || !q.walk_cells.empty())) {
				// Up or down the stairs: lifted by the distance to the walkway cell they lead onto.
				cell = so.climb_cell >= 0 ? so.climb_cell : q.walk_cells[static_cast<size_t>(std::clamp(so.pi, 0, static_cast<int>(q.walk_cells.size()) - 1))];
				const dp::Vec2 p = dp::cell_center(cell % mw, cell / mw);
				const float d = std::sqrt((p.x - so.x) * (p.x - so.x) + (p.y - so.y) * (p.y - so.y));
				up = std::clamp(1.0f - d / (dp::CELL * 1.05f), 0.0f, 1.0f);
				up = up * up * (3.0f - 2.0f * up);
			}
			float x = so.x, y = so.y, feet = ground(so.x, so.y);
			float room = 0.0f; // how far the soldier may step towards the parapet for a steep shot
			// On a walkway (not an MG deck): the cell, its tier and wall frame (crenel firing spot).
			int wcx = -1, wcy = -1, wtier = 0;
			Vector2 wu, wn;
			bool wcorner = false;
			if (cell >= 0) {
				const int cx = cell % mw, cy = cell / mw;
				const dp::Structure *ws = game_.structure_at({ cx, cy });
				const bool on_mg = ws && ws->kind == dp::Kind::MgNest;
				const int tier = ws ? ws->tier : 0;
				Vector2 u, nn;
				const float k = wall_frame(cx, cy, u, nn);
				// On an MG deck: beside the gun, off its swing; on a walkway: on the boards, spread
				// along the wall when sharing a cell.
				const float inset = on_mg ? 0.3f : walkway_inset(tier) * k;
				const float side = on_mg ? (i % 2 ? 0.55f : -0.55f) : (static_cast<float>(i % 3) - 1.0f) * 0.3f;
				x += (nn.x * inset + u.x * side) * up;
				y += (nn.y * inset + u.y * side) * up;
				const dp::Vec2 c = dp::cell_center(cx, cy);
				const float deck = ground(c.x, c.y) + (on_mg ? mg_deck_height(true, tier) : walkway_height(tier));
				feet = ground(x, y) + (deck - ground(x, y)) * up;
				if (!on_mg && up >= 1.0f) {
					room = std::max(0.0f, inset - SOLDIER_PARAPET_INSET);
					wcx = cx;
					wcy = cy;
					wtier = tier;
					wu = u;
					wn = nn;
					wcorner = k > 1.1f;
				}
			}
			bool aiming = so.state == 2;
			const uint32_t key = static_cast<uint32_t>(q.id) * 64u + static_cast<uint32_t>(i);
			SoldierWho &sw = soldier_who_[key];
			{
				const uint32_t who = static_cast<uint32_t>(std::hash<std::string>{}(so.name)) | 1u;
				if (sw.who != who) { // a new soldier in this slot: forget the last one's aim and clip
					sw = SoldierWho();
					sw.who = who;
					soldier_aim_.erase(key);
					soldier_clip_.erase(key);
				}
				sw.seen = soldier_frame_;
			}
			const int rig = sniper ? people::SoldierAnim::SNIPER : people::SoldierAnim::RIFLE;
			// Clip soldiers: a sniper on the ground (no parapet to rest on) kneels to aim and fire.
			const bool kneel = soldier_vat_ && sniper && cell < 0;
			const int fire_clip = kneel ? people::SoldierAnim::KNEEL_FIRE : people::SoldierAnim::FIRE;
			// How long a fired shot holds the aim: the muzzle flash (procedural), the fire clip (clip
			// soldiers: the recoil / the sniper's bolt plays out on the shot's line, even after a kill).
			const float hold_for = soldier_vat_ ? std::max(0.3f, sa.clip[rig][fire_clip].seconds) : 0.3f;
			float since_shot = 1e9f;
			// What the rifle points at: the target's chest; from the frame a shot is fired until its
			// flash ends, the point that shot went to (a kill clears the core target at once). The
			// shot is matched by squad, position and the core aim yaw, so two soldiers sharing a cell
			// never take each other's shot, and a hold is only used while it is fresh.
			bool have = false;
			Vector3 aim_pt;
			auto chest = [&](int ti, Vector3 &out) {
				if (ti < 0 || static_cast<size_t>(ti) >= game_.horde.capacity() || !game_.horde.alive[static_cast<size_t>(ti)]) {
					return false;
				}
				const size_t t = static_cast<size_t>(ti);
				out = Vector3(game_.horde.x[t], ground(game_.horde.x[t], game_.horde.y[t]) + 1.1f, game_.horde.y[t]);
				return true;
			};
			if (aiming) {
				have = chest(so.target, aim_pt);
			}
			if (so.flash > 0.0f) {
				for (const NewShot &ns : new_shots) {
					if (ns.squad == q.id && (ns.x - so.x) * (ns.x - so.x) + (ns.y - so.y) * (ns.y - so.y) < 0.01f && std::fabs(ns.yaw - so.aim_yaw) < 1e-3f) {
						Vector3 tp;
						soldier_aim_[key] = { ns.hit || !chest(so.target, tp) ? ns.end : tp, anim_time_ };
						break;
					}
				}
			}
			if (so.flash > 0.0f || soldier_vat_) {
				const auto it = soldier_aim_.find(key);
				if (it != soldier_aim_.end() && anim_time_ - it->second.t < hold_for) {
					aim_pt = it->second.target;
					have = true;
					since_shot = anim_time_ - it->second.t;
				}
			}
			aiming = aiming && have;
			if (soldier_vat_ && !aiming && since_shot < hold_for) {
				aiming = true; // the fire clip plays out on the shot's line
			}
			// Firing spot on a walkway: step up to the parapet for a steep shot, in a crenel between
			// two merlons (the raised block every wall cell draws at its centre), where the shot's
			// line clears the stone (dp::crenel_spot). Drawn only: the sim keeps its position. The
			// drawn soldier eases there and back (no jump when the aim starts or ends).
			float want_x = 0.0f, want_z = 0.0f;
			Vector2 deck_axis; // along-wall axis the walkway height is taken along (0: the cell's deck)
			if (wcx >= 0) {
				const dp::Vec2 c = dp::cell_center(wcx, wcy);
				auto walk_on = [&](int nx, int ny) {
					const dp::Structure *ns = game_.structure_at({ nx, ny });
					return ns && ns->kind == dp::Kind::Wall && std::fabs(walkway_height(ns->tier) - walkway_height(wtier)) < 0.05f;
				};
				Vector2 au = wu, an = wn;
				float period = dp::CELL, mscale = 1.0f, s_lo = -1e9f, s_hi = 1e9f;
				bool have_axis = true;
				if (wcorner) {
					// Corner (or T-join): one of the two straight arms, the one whose parapet faces
					// the target (kept unless the other faces it clearly better).
					have_axis = false;
					if (aiming) {
						const float ex = walk_on(wcx + 1, wcy) && (!walk_on(wcx - 1, wcy) || aim_pt.x >= c.x) ? 1.0f : -1.0f;
						const float ey = walk_on(wcx, wcy + 1) && (!walk_on(wcx, wcy - 1) || aim_pt.z >= c.y) ? 1.0f : -1.0f;
						const float sx = wn.y >= 0.0f ? 1.0f : -1.0f, sy = wn.x >= 0.0f ? 1.0f : -1.0f;
						const float tx = aim_pt.x - c.x, tz = aim_pt.z - c.y;
						const float fx = -tz * sx, fy = -tx * sy; // outward-facing of the x / y arm
						const float tl = std::max(std::sqrt(tx * tx + tz * tz), 1e-3f);
						if (sw.arm == 0) {
							sw.arm = fx >= fy ? 1 : 2;
						} else if (sw.arm == 1 && fy > fx + 0.2f * tl) {
							sw.arm = 2;
						} else if (sw.arm == 2 && fx > fy + 0.2f * tl) {
							sw.arm = 1;
						}
						au = sw.arm == 1 ? Vector2(ex, 0.0f) : Vector2(0.0f, ey);
						an = sw.arm == 1 ? Vector2(0.0f, sx) : Vector2(sy, 0.0f);
						s_lo = 0.0f; // beyond the corner node there is no walkway on this arm
						have_axis = true;
					}
				} else {
					const bool diag = std::fabs(wu.x) > 0.1f && std::fabs(wu.y) > 0.1f;
					if (diag) {
						period = dp::CELL * 1.41421356f;
						mscale = 1.41421356f; // the square pilaster seen along a 45 degree wall
					}
					// Walkway ends (wall end, gate, another deck height): keep the body on the boards.
					const int ux = static_cast<int>(std::lround(wu.x / std::max(std::fabs(wu.x), std::fabs(wu.y))));
					const int uy = static_cast<int>(std::lround(wu.y / std::max(std::fabs(wu.x), std::fabs(wu.y))));
					if (!walk_on(wcx + ux, wcy + uy)) {
						s_hi = period * 0.5f - 0.3f;
					}
					if (!walk_on(wcx - ux, wcy - uy)) {
						s_lo = -(period * 0.5f - 0.3f);
					}
				}
				if (have_axis) {
					deck_axis = au;
				}
				if (aiming && have_axis && room > 0.0f) {
					const float tx = aim_pt.x - c.x, tz = aim_pt.z - c.y;
					const float rx = x - c.x, rz = y - c.y;
					// Step towards the parapet for a steep shot over it (as far as `room`).
					const float arm_in = walkway_inset(wtier);
					const float dist0 = std::sqrt((aim_pt.x - x) * (aim_pt.x - x) + (aim_pt.z - y) * (aim_pt.z - y));
					const float th0 = std::atan2((aim_pt.y - feet) / SOLDIER_SCALE - (SOLDIER_PIVOT_Y + people::AIM_LIFT.y), std::max(dist0, 0.3f) / SOLDIER_SCALE);
					const float steep = std::clamp((-th0 - 0.55f) / 0.6f, 0.0f, 1.0f);
					const float tn = tx * an.x + tz * an.y;
					const bool over = dist0 > 1e-3f && -(tn - (rx * an.x + rz * an.y)) > 0.5f * dist0;
					const float n_f = arm_in - (over ? std::max(0.0f, arm_in - SOLDIER_PARAPET_INSET) * steep : 0.0f);
					const dp::CrenelSpot sp = dp::crenel_spot(dp::crenel_spec(wtier), period, rx * au.x + rz * au.y, n_f, tx * au.x + tz * au.y, tn,
							(i % 2) ? 1 : -1, s_lo, s_hi, mscale);
					want_x = c.x + au.x * sp.s + an.x * n_f - x;
					want_z = c.y + au.y * sp.s + an.y * n_f - y;
				}
			}
			{
				const float ex = want_x - sw.off_x, ez = want_z - sw.off_z;
				const float el = std::sqrt(ex * ex + ez * ez), mv = 1.6f * real_dt; // about a walking pace
				const float f = el > mv ? mv / el : 1.0f;
				sw.off_x += ex * f;
				sw.off_z += ez * f;
				x += sw.off_x;
				y += sw.off_z;
				if (!aiming && sw.off_x == 0.0f && sw.off_z == 0.0f) {
					sw.arm = 0; // back on its patrol spot: the next engagement picks its corner arm afresh
				}
			}
			if (wcx >= 0 && deck_axis != Vector2()) {
				// Walkway height at the drawn spot: the deck follows the wall's half-links, sheared
				// linearly from the node (cell centre) to the cell edge (slopes).
				const dp::Vec2 c = dp::cell_center(wcx, wcy);
				const float diag = std::fabs(deck_axis.x) > 0.1f && std::fabs(deck_axis.y) > 0.1f ? 1.41421356f : 1.0f;
				const float half = dp::CELL * 0.5f * diag;
				const float s = (x - c.x) * deck_axis.x + (y - c.y) * deck_axis.y;
				const float sg = s >= 0.0f ? 1.0f : -1.0f, as = std::min(std::fabs(s), 2.0f * half);
				const float hc = ground(c.x, c.y);
				const float he = ground(c.x + deck_axis.x * sg * half, c.y + deck_axis.y * sg * half);
				float h;
				if (as <= half) {
					h = hc + (he - hc) * as / half;
				} else {
					const float hn = ground(c.x + deck_axis.x * sg * 2.0f * half, c.y + deck_axis.y * sg * 2.0f * half);
					h = hn + (he - hn) * (2.0f * half - as) / half;
				}
				feet = h + walkway_height(wtier);
			}
			float yaw = so.heading;
			float a = SOLDIER_READY, lean = 0.0f;
			Vector3 muzzle_p, barrel(0, 0, -1);
			const bool standing = aiming || so.state == 3 || so.state == 4 || (so.state == 1 && so.pause > 0.0f);
			const uint32_t h = static_cast<uint32_t>(q.id * 7919 + static_cast<int>(i) * 31);
			const float seed = hash01(h + 1u);
			float kb = 0.0f;
			SoldierClipState *cs = nullptr;
			if (aiming) {
				// Face the target from the drawn position, step up to the parapet and lean over it
				// for a steep shot, then pitch the rifle so the bore line (muzzle -> target) passes
				// through the aim point: the gun fires where the barrel points.
				float dx = aim_pt.x - x, dz = aim_pt.z - y;
				float dist = std::sqrt(dx * dx + dz * dz);
				const float dh = (aim_pt.y - feet) / SOLDIER_SCALE;
				const float th0 = std::atan2(dh - (SOLDIER_PIVOT_Y + people::AIM_LIFT.y), std::max(dist, 0.3f) / SOLDIER_SCALE);
				const float steep = std::clamp((-th0 - 0.55f) / 0.6f, 0.0f, 1.0f);
				lean = kneel ? 0.0f : 0.6f * steep;
				const float Dl = std::max(dist, 0.3f) / SOLDIER_SCALE;
				const float xb = muzzle_l.x + people::AIM_LIFT.x; // the bore is right of the body axis
				yaw = dp::yaw_of(dx, dz) + std::atan2(xb, std::sqrt(std::max(Dl * Dl - xb * xb, 0.01f)));
				a = th0 + lean;
				if (!soldier_vat_) {
					for (int it = 0; it < 3; ++it) {
						const Vector3 m = soldier_aim_pose(muzzle_l, a, lean);
						const float th = std::atan2(dh - m.y, std::max(Dl + m.z, 0.15f));
						// Down to ~80 degrees below the horizon at most, and within the arms' reach.
						a = std::clamp(th + lean, std::max(-1.3f, lean - 1.4f), 0.45f);
					}
					muzzle_p = soldier_aim_pose(muzzle_l, a, lean);
					barrel = Vector3(0.0f, std::sin(a - lean), -std::cos(a - lean));
				}
			} else if (!soldier_vat_) {
				muzzle_p = soldier_pose(muzzle_l, a);
				barrel = Vector3(0.0f, std::sin(a), -std::cos(a));
			}
			const Vector3 base(x, feet, y);
			if (soldier_vat_) {
				// Clip soldier: pick the clip and its frame, cross-fade from the last one, then the
				// muzzle from the rifle bone of exactly the rows the shader draws.
				using SA = people::SoldierAnim;
				SoldierClipState &cst = soldier_clip_[key];
				cs = &cst;
				cst.still = so.anim != cst.last_anim ? 0.0f : cst.still + real_dt;
				cst.last_anim = so.anim;
				int want;
				float u;
				if (aiming) {
					const SA::ClipInfo &fc = sa.clip[rig][fire_clip];
					if (since_shot < fc.seconds) {
						want = fire_clip;
						u = since_shot / fc.seconds;
					} else {
						want = kneel ? SA::KNEEL_AIM : SA::AIM;
						u = (anim_time_ * (0.9f + 0.2f * seed) + seed * 17.0f) / sa.clip[rig][want].seconds;
					}
				} else if (!standing && cst.still < 0.2f) {
					want = so.state == 1 ? SA::PATROL : SA::MOVE;
					u = so.anim / 2.6f / sa.clip[rig][want].stride; // the core: 2.6 rad of phase per metre
				} else {
					want = SA::IDLE;
					u = (anim_time_ + seed * 37.0f) / sa.clip[rig][want].seconds;
				}
				if (want != cst.cur) {
					if (cst.cur >= 0) {
						cst.prev = cst.cur;
						cst.prev_row = cst.cur_row;
						cst.fade = 0.0f;
						cst.fade_len = soldier_fade(cst.cur, want);
					}
					cst.cur = want;
				}
				cst.cur_row = sa.row_at(rig, want, u);
				cst.fade += real_dt;
				if (cst.prev >= 0 && cst.fade < cst.fade_len) {
					const float f = 1.0f - cst.fade / cst.fade_len;
					kb = std::min(f * f * (3.0f - 2.0f * f), 0.999f); // (packed beside the seed code)
				}
				const people::SoldierRifle rp = people::soldier_rifle_pose(sa, cst.cur_row, cst.prev_row, kb);
				if (aiming) {
					solve_soldier_aim(rp, muzzle_l, base, aim_pt, lean, yaw, a);
					cst.pitch = a;
					cst.lean = lean;
				} else {
					// Lowering the rifle: the pitch and lean it had, fading out with the aim clip.
					a = cst.pitch;
					lean = cst.lean * std::clamp(rp.aim, 0.0f, 1.0f); // fades with the aim clip, no snap
				}
				muzzle_p = rp.point(muzzle_l, a, lean);
				barrel = rp.dir(Vector3(0, 0, -1), a, lean);
			}
			const Vector3 muzzle = base + yaw_xform(muzzle_p, yaw) * SOLDIER_SCALE;
			const Vector3 bdir = yaw_xform(barrel, yaw);
			soldier_muzzles_.push_back({ q.id, so.x, so.y, so.aim_yaw, muzzle, bdir });
			float *qd = sniper ? ps + (ks++) * st : pr + (kr++) * st;
			put_yaw(qd, yaw, Vector3(SOLDIER_SCALE, SOLDIER_SCALE, SOLDIER_SCALE), base);
			// Camo base colour, linear (the shader adds the pattern); same olive as the survivor gunners.
			const Color c = (sniper ? C_SNIPER : C_OLIVE_SOLDIER).srgb_to_linear();
			const float shade = 0.92f + 0.16f * hash01(h);
			if (cs) {
				// Clip soldier: rows of clip a and b, seed code + b's weight, pitch; lean in alpha.
				put_color(qd, Color(c.r * shade, c.g * shade, c.b * shade, lean));
				qd[16] = cs->cur_row;
				qd[17] = cs->prev >= 0 ? cs->prev_row : cs->cur_row;
				qd[18] = 2.0f * std::floor(seed * 1023.0f + 0.5f) + kb;
				qd[19] = a;
			} else {
				put_color(qd, Color(c.r * shade, c.g * shade, c.b * shade, 1.0f));
				qd[16] = standing ? 0.0f : std::fmod(std::fabs(so.anim), 2.0f * dp::PI);
				qd[17] = aiming ? 1.0f + lean : 0.0f;
				qd[18] = seed;
				qd[19] = aiming ? a : 0.0f;
			}
			if (so.flash > 0.0f) {
				// Muzzle flash along the barrel, re-rolled every frame.
				const uint32_t fh = h ^ static_cast<uint32_t>(anim_time_ * 997.0f);
				const float sc = (sniper ? 0.55f : 0.42f) * (0.8f + 0.4f * hash01(fh));
				put_dir(pf + (kf++) * 12, bdir, Vector3(sc, sc, sc * (0.8f + 0.5f * hash01(fh + 1u))), muzzle);
			}
		}
	}
	soldiers_mm_.count = kr;
	soldiers_mm_.end();
	snipers_mm_.count = ks;
	snipers_mm_.end();
	soldier_flash_mm_.count = kf;
	soldier_flash_mm_.end();
}

void DPWorld::snap_new_tracers() {
	// Rifle tracers (core origin = the soldier's position, streak 2.5 m) start at the drawn rifle
	// muzzle; CIWS tracers (core origin = the mount at barrel height) at the barrel tip, with two
	// more rounds of the burst behind each so the stream reads as continuous.
	const size_t n0 = tracers_.size();
	for (size_t i = 0; i < n0; ++i) {
		if (tracers_[i].snapped) {
			continue;
		}
		Tracer t = tracers_[i];
		t.snapped = true;
		const Vector3 end = t.origin + t.dir * t.length;
		if (t.streak == 2.5f) {
			t.kind = 2;
			t.streak = 2.2f;
			const SoldierMuzzle *best = nullptr;
			float bd = 0.01f;
			for (const SoldierMuzzle &m : soldier_muzzles_) {
				if (m.squad != t.squad || std::fabs(m.yaw - t.shot_yaw) > 1e-3f) {
					continue; // another soldier (two can share a cell)
				}
				const float d2 = (m.cx - t.origin.x) * (m.cx - t.origin.x) + (m.cy - t.origin.z) * (m.cy - t.origin.z);
				if (d2 < bd) {
					bd = d2;
					best = &m;
				}
			}
			if (best) {
				// Out of the drawn muzzle along the drawn barrel (it is aimed at the shot's end
				// point): up to where the line passes the end point, or meets the ground first.
				const Vector3 &dir = best->dir;
				float len = (end - best->p).dot(dir);
				if (len > 0.3f) {
					for (float d = 0.5f; d < len; d += 0.5f) {
						const Vector3 q = best->p + dir * d;
						if (q.y <= ground(q.x, q.z)) {
							len = std::max(0.3f, d);
							break;
						}
					}
					t.origin = best->p;
					t.dir = dir;
					t.length = len;
				}
			}
			tracers_[i] = t;
			continue;
		}
		const dp::Structure *s = game_.structure_at({ static_cast<int>(std::floor(t.origin.x / dp::CELL)), static_cast<int>(std::floor(t.origin.z / dp::CELL)) });
		if (s && s->kind == dp::Kind::Ciws) {
			t.kind = 1;
			t.streak = 5.0f;
			const size_t si = static_cast<size_t>(s - game_.structures.data());
			const StructVisual *cv = si < visuals_.size() ? &visuals_[si] : nullptr;
			if (cv && cv->ciws_elev && cv->ciws_elev->is_inside_tree()) {
				// Playtest 3d: leave the drawn barrel tip along the barrel's drawn aim (yaw and
				// pitch), not along the core line. A miss has the full 60 m range and so flew
				// almost level over the horde while the barrels pointed down at it; now every
				// round follows the barrels: a hit ends at the target, a miss where the line meets
				// the ground behind it.
				const Transform3D xf = content_->get_global_transform().affine_inverse() * cv->ciws_elev->get_global_transform();
				const Vector3 tip = xf.xform(Vector3(0, 0, -CIWS_TIP));
				const Vector3 dir = (-xf.basis.get_column(2)).normalized();
				const float range = std::max(0.5f, t.length - CIWS_TIP);
				float len = range;
				const Vector3 plan = end - t.origin;
				if (std::sqrt(plan.x * plan.x + plan.z * plan.z) < dp::CIWS_RANGE - 0.05f) {
					// A hit (the core ends it at the target, short of the full range): stop where
					// the line passes the target.
					len = std::clamp((end - tip).dot(dir), 0.5f, range);
				}
				// Ground along the line (terrain and the walls' bases, not walls themselves).
				for (float d = 1.0f; d < len; d += 0.5f) {
					const Vector3 q = tip + dir * d;
					if (q.y <= ground(q.x, q.z)) {
						len = std::max(0.5f, d);
						break;
					}
				}
				t.origin = tip;
				t.dir = dir;
				t.length = len;
			} else {
				t.origin += t.dir * CIWS_TIP;
				t.length = std::max(0.5f, t.length - CIWS_TIP);
			}
		}
		tracers_[i] = t;
		if (t.kind == 1) {
			for (int k = 1; k <= 2; ++k) {
				const uint32_t h = static_cast<uint32_t>(i * 131 + k) ^ static_cast<uint32_t>(anim_time_ * 4099.0f);
				Tracer e = t;
				e.travelled = -5.7f * static_cast<float>(k);
				e.dir = (t.dir + Vector3(hash01(h) - 0.5f, (hash01(h + 1u) - 0.5f) * 0.5f, hash01(h + 2u) - 0.5f) * 0.03f).normalized();
				tracers_.push_back(e);
			}
		}
	}
}

void DPWorld::make_ciws_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Fixed support: a short concrete pedestal (tower), a steel stand straddling the T-wall
	// (tier 6) or a base plate on the poured wall (tier 7); a white base drum on top. The mount
	// (yaw) carries the yoke; the elevation node the gun housing, ammo drum, radar dome and the
	// 6-barrel cluster (spins with `spin`, glows with `heat`).
	const float barrel = ciws_barrel_height(s.on_wall, s.tier);
	const float yaw_y = barrel - 0.6f;
	Ref<StandardMaterial3D> white = make_mat(C_CIWS_WHITE, 0.6f);
	Ref<StandardMaterial3D> grey = make_mat(C_CIWS_GREY, 0.6f, 0.2f);
	float drum_lo = yaw_y - 0.35f;
	if (!s.on_wall) {
		const float ped = yaw_y - 0.35f;
		add_mesh(root, box(Vector3(1.7f, 0.25f, 1.7f), m_concrete_), Vector3(0, 0.12f, 0)); // footing
		add_mesh(root, box(Vector3(1.4f, ped - 0.25f, 1.4f), m_concrete_), Vector3(0, 0.25f + (ped - 0.25f) * 0.5f, 0));
		add_mesh(root, box(Vector3(1.5f, 0.08f, 1.5f), m_steel_), Vector3(0, ped - 0.04f, 0)); // deck plate
		for (int r = 0; r < 4; ++r) { // ladder rungs on the back
			add_mesh(root, box(Vector3(0.4f, 0.04f, 0.04f), m_steel_), Vector3(0, 0.45f + r * 0.32f, 0.73f));
		}
		drum_lo = ped;
	} else if (s.tier >= 7 && s.mount_ox == 0.0f && s.mount_oy == 0.0f) {
		const float top = wall_top_height(s.tier);
		add_mesh(root, box(Vector3(1.15f, 0.1f, 1.15f), m_steel_), Vector3(0, top + 0.05f, 0));
		drum_lo = top + 0.1f;
	} else {
		const float top = wall_top_height(s.tier);
		const float deck = top + 0.12f, leg = 0.55f;
		for (int i = 0; i < 4; ++i) {
			const float sx = (i & 1) ? leg : -leg, sz = (i & 2) ? leg : -leg;
			add_mesh(root, box(Vector3(0.1f, deck, 0.1f), m_steel_), Vector3(sx, deck * 0.5f, sz));
			add_mesh(root, box(Vector3(0.22f, 0.06f, 0.22f), m_steel_), Vector3(sx, 0.03f, sz));
		}
		for (int i = 0; i < 2; ++i) {
			add_mesh(root, box(Vector3(leg * 2.0f + 0.1f, 0.08f, 0.08f), m_steel_), Vector3(0, deck * 0.55f, i ? leg : -leg));
		}
		add_mesh(root, box(Vector3(1.4f, 0.12f, 1.4f), m_steel_), Vector3(0, deck - 0.06f, 0));
		drum_lo = deck;
		if (s.mount_ox != 0.0f || s.mount_oy != 0.0f) { // sponson out from the wall face
			MeshBuilder mb;
			bld::sponson(mb, Vector3(-s.mount_ox, 0, -s.mount_oy), deck - 0.06f);
			add_built(root, mb, m_model_);
		}
	}
	add_mesh(root, cylinder(0.48f, 0.55f, yaw_y - drum_lo, white, 14), Vector3(0, (yaw_y + drum_lo) * 0.5f, 0)); // base drum
	Node3D *turret = memnew(Node3D);
	turret->set_position(Vector3(0, yaw_y, 0));
	root->add_child(turret);
	v.turret = turret;
	add_mesh(turret, cylinder(0.52f, 0.52f, 0.1f, grey, 14), Vector3(0, 0.05f, 0)); // turntable
	for (int sd = 0; sd < 2; ++sd) { // yoke arms
		add_mesh(turret, box(Vector3(0.1f, 0.72f, 0.5f), white), Vector3(sd ? 0.33f : -0.33f, 0.44f, 0.05f));
	}
	Node3D *elev = memnew(Node3D);
	elev->set_position(Vector3(0, 0.6f, 0));
	turret->add_child(elev);
	v.ciws_elev = elev;
	add_mesh(elev, box(Vector3(0.5f, 0.42f, 0.7f), white), Vector3(0, -0.02f, 0.12f)); // gun housing
	add_mesh(elev, cylinder(0.17f, 0.17f, 0.36f, m_steel_, 12), Vector3(0, -0.2f, 0.5f), Vector3(dp::PI * 0.5f, 0, 0)); // ammo drum (under the housing)
	add_mesh(elev, cylinder(0.18f, 0.18f, 0.4f, white, 12), Vector3(0, 0, -0.4f), Vector3(dp::PI * 0.5f, 0, 0)); // barrel shroud
	// Radar: neck and the tall rounded dome above the gun, a dark tracking antenna on its face.
	add_mesh(elev, cylinder(0.27f, 0.31f, 0.24f, white, 14), Vector3(0, 0.32f, 0.12f));
	Ref<SphereMesh> dome;
	dome.instantiate();
	dome->set_radius(0.38f);
	dome->set_height(0.86f);
	dome->set_radial_segments(16);
	dome->set_rings(8);
	dome->set_material(white);
	add_mesh(elev, dome, Vector3(0, 0.76f, 0.12f));
	add_mesh(elev, box(Vector3(0.22f, 0.18f, 0.05f), m_dark_metal_), Vector3(0, 0.6f, -0.24f));
	v.heat_mat = make_mat(hex(0x2E302F), 0.45f, 0.7f);
	v.heat_mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	v.heat_mat->set_emission(hex(0xFF4E0A));
	v.heat_mat->set_emission_energy_multiplier(0.0f);
	Node3D *cluster = memnew(Node3D);
	cluster->set_position(Vector3(0, 0, -0.55f));
	elev->add_child(cluster);
	v.ciws_barrels = cluster;
	const float blen = CIWS_TIP - 0.55f;
	for (int i = 0; i < 6; ++i) {
		const float a = static_cast<float>(i) * dp::PI / 3.0f;
		add_mesh(cluster, cylinder(0.032f, 0.032f, blen, v.heat_mat, 6), Vector3(std::cos(a) * 0.095f, std::sin(a) * 0.095f, -blen * 0.5f), Vector3(dp::PI * 0.5f, 0, 0));
	}
	for (float z : { -0.45f, -blen + 0.04f }) { // barrel clamps
		add_mesh(cluster, cylinder(0.14f, 0.14f, 0.05f, m_dark_metal_, 10), Vector3(0, 0, z), Vector3(dp::PI * 0.5f, 0, 0));
	}
	v.flash_mesh = add_mesh(elev, flash_mesh_, Vector3(0, 0, -CIWS_TIP - 0.02f));
	v.flash_mesh->set_visible(false);
	v.flash_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.flash_light = memnew(OmniLight3D);
	v.flash_light->set_color(C_MUZZLE);
	v.flash_light->set_param(Light3D::PARAM_RANGE, 9.0f);
	v.flash_light->set_param(Light3D::PARAM_ENERGY, 4.0f);
	v.flash_light->set_shadow(false);
	v.flash_light->set_visible(false);
	v.flash_light->set_position(Vector3(0, 0, -CIWS_TIP - 0.3f));
	elev->add_child(v.flash_light);
	v.ciws_pitch = 0.0f;
	update_ciws_visual(v, s, 0.0f);
}

void DPWorld::update_ciws_visual(StructVisual &v, const dp::Structure &s, float real_dt) {
	if (!v.turret) {
		return;
	}
	const dp::CiwsState &c = s.ciws;
	// Yaw: the core slews within the arc; clamp anyway so the barrels never point at the base.
	float yaw = c.yaw;
	if (c.half_arc < dp::PI - 1e-3f) {
		yaw = c.yaw_center + std::clamp(dp::wrap_angle(c.yaw - c.yaw_center), -c.half_arc, c.half_arc);
	}
	v.turret->set_rotation(Vector3(0, yaw, 0));
	// Elevation: at the target's chest (same line the tracers take from the barrel tip).
	const float sim = real_dt * static_cast<float>(time_scale_);
	float want = v.ciws_pitch * 0.98f;
	if (c.target >= 0 && static_cast<size_t>(c.target) < game_.horde.capacity() && game_.horde.alive[static_cast<size_t>(c.target)]) {
		const size_t t = static_cast<size_t>(c.target);
		const dp::Vec2 cc{ c.x, c.y }; // the pivot (out on the sponson on a wall)
		const float dx = game_.horde.x[t] - cc.x, dy = game_.horde.y[t] - cc.y;
		const float dh = ground(game_.horde.x[t], game_.horde.y[t]) + 1.1f - (ground(cc.x, cc.y) + ciws_barrel_height(s.on_wall, s.tier));
		want = std::clamp(std::atan2(dh, std::max(std::sqrt(dx * dx + dy * dy), 1.0f)), -0.6f, 0.3f);
	}
	v.ciws_pitch += (want - v.ciws_pitch) * std::min(1.0f, sim * 8.0f);
	v.ciws_elev->set_rotation(Vector3(v.ciws_pitch, 0, 0));
	if (c.spin > 0.0f && sim > 0.0f) {
		v.barrel_spin = std::fmod(v.barrel_spin + sim * c.spin * 40.0f, 2.0f * dp::PI);
		v.ciws_barrels->set_rotation(Vector3(0, 0, v.barrel_spin));
	}
	const int hs = static_cast<int>(c.heat * 16.0f);
	if (hs != v.heat_state) {
		v.heat_state = hs;
		v.heat_mat->set_emission_energy_multiplier(c.heat * c.heat * 1.4f); // dull red to orange, never white
	}
	const bool flash = c.flash > 0.0f;
	if (flash) {
		const uint32_t h = static_cast<uint32_t>(s.x * 7919 + s.y) ^ static_cast<uint32_t>(anim_time_ * 1000.0f);
		// Kept compact: the tip already reaches into the next cell, and a full-size flash
		// clipped through a soldier standing on the adjacent walkway (playtest 3d).
		const float sc = 0.55f + 0.25f * hash01(h);
		v.flash_mesh->set_rotation(Vector3(0, 0, hash01(h + 1u) * dp::PI));
		v.flash_mesh->set_scale(Vector3(sc, sc, 0.5f + 0.3f * hash01(h + 2u)));
	}
	if (v.flash_mesh->is_visible() != flash) {
		v.flash_mesh->set_visible(flash);
		v.flash_light->set_visible(flash);
	}
}

void DPWorld::update_auto_marker(StructVisual &v, const dp::Structure &s) {
	if (!s.automatic || !v.turret) {
		return;
	}
	if (!v.auto_marker) {
		// Sensor head on a short post beside the gun: a camera housing with a dark lens and a
		// whip antenna, an amber beacon on top (dim housing always, bright bulb while alerted).
		Ref<StandardMaterial3D> white = make_mat(C_CIWS_WHITE, 0.6f);
		v.auto_marker = memnew(Node3D);
		v.auto_marker->set_position(Vector3(-0.26f, 0.15f, -0.12f));
		v.turret->add_child(v.auto_marker);
		add_mesh(v.auto_marker, box(Vector3(0.04f, 0.2f, 0.04f), m_dark_metal_), Vector3(0, 0.1f, 0)); // post
		add_mesh(v.auto_marker, box(Vector3(0.2f, 0.15f, 0.3f), white), Vector3(0, 0.27f, 0)); // housing
		add_mesh(v.auto_marker, box(Vector3(0.24f, 0.02f, 0.34f), white), Vector3(0, 0.355f, -0.02f)); // sun hood
		Ref<StandardMaterial3D> glass = make_mat(hex(0x101418), 0.15f, 0.3f);
		add_mesh(v.auto_marker, cylinder(0.055f, 0.055f, 0.05f, glass, 10), Vector3(0, 0.27f, -0.17f), Vector3(dp::PI * 0.5f, 0, 0)); // lens
		add_mesh(v.auto_marker, cylinder(0.006f, 0.006f, 0.5f, m_dark_metal_, 4), Vector3(0.07f, 0.6f, 0.1f)); // antenna
		Ref<StandardMaterial3D> dim = make_mat(hex(0x7A5418), 0.4f);
		add_mesh(v.auto_marker, cylinder(0.045f, 0.05f, 0.07f, dim, 8), Vector3(-0.04f, 0.4f, 0.06f));
		Ref<StandardMaterial3D> amber = make_mat(C_AMBER, 0.4f);
		amber->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		amber->set_emission(C_AMBER);
		amber->set_emission_energy_multiplier(4.0f);
		v.alert_lamp = add_mesh(v.auto_marker, cylinder(0.055f, 0.06f, 0.085f, amber, 8), Vector3(-0.04f, 0.4f, 0.06f));
		v.alert_lamp->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		v.alert_lamp->set_visible(false);
		v.alert_light = memnew(OmniLight3D);
		v.alert_light->set_color(C_AMBER);
		v.alert_light->set_param(Light3D::PARAM_RANGE, 5.0f);
		v.alert_light->set_param(Light3D::PARAM_ENERGY, 2.5f);
		v.alert_light->set_shadow(false);
		v.alert_light->set_visible(false);
		v.alert_light->set_position(Vector3(-0.04f, 0.55f, 0.06f));
		v.auto_marker->add_child(v.alert_light);
	}
	const bool on = s.auto_state == 1 && std::fmod(anim_time_, 0.5f) < 0.25f;
	if (v.alert_light->is_visible() != on) {
		v.alert_light->set_visible(on);
		v.alert_lamp->set_visible(on);
	}
}

// ---------------------------------------------------------------- step 3e models
// Detection slice: motion sensor (ground post / wall clamp), drone station pad + charging cabinet,
// quadcopter (batched airframe, spinning rotors, blinking IR light, ground shadow), radar lattice
// tower with a rotating reflector and a faint ground sweep, mine soil patches / craters, blast
// flash + dust puffs, contact rings with source badges, and the recon aerostat. Everything that
// can be many is a MultiMesh with transform + colour only (no custom data, so nothing is lost to
// the Compatibility renderer's half floats); buffers are reused, so no per-frame allocations.

namespace {

const Color K_SENSOR = hex(0x434A3A); // olive-grey housing
const Color K_GALV = hex(0x8C918A); // galvanised steel
const Color K_GALV_DK = hex(0x5A5F59);
const Color K_BONE = hex(0xE4DFD1); // brand Bone: PIR dome, markings
const Color K_SODIUM_MARK = hex(0xF2A33A); // brand Sodium: pad corner marks
const Color K_LED_IDLE = hex(0x3AD06A);
const Color K_LED_ALERT = hex(0xF2364D);
const Color K_LED_CHARGE = hex(0xF2A33A);
const Color K_CONTACT = hex(0xF2A33A); // Sodium rings
const Color K_ROAMING = hex(0xF2664D); // Flare: a roaming horde
const Color K_LAST_SEEN = hex(0xA8ABA6);
const Color K_BLACKOUT = hex(0x0F161B);
const Color K_RADAR_STEEL = hex(0x6B716C);
const Color K_RADAR_PANEL = hex(0xAEB2AB);
const Color K_ENVELOPE = hex(0xCDCFC8);
const Color K_ENVELOPE_DK = hex(0xA9ACA5);
const Color K_MINE_SOIL = hex(0x4A4F30); // barely off the grass: disturbed, not painted (playtest: read from afar)
const Color K_CRATER = hex(0x201E1A);
const Color K_CRATER_PIT = hex(0x141311);
const Color K_CRATER_RIM = hex(0x5A4D37);

// Drawn altitude per core metre. The camera looks down at 52° from 17-130 m up, so a drone at
// its real 35 m (or the aerostat at 120 m) would float far from its ground point or above the
// camera. The core keeps the real heights (vision, noise); only the picture is compressed.
constexpr float DRONE_VIS_ALT = 0.26f; // 35 m -> ~9 m
constexpr float AEROSTAT_VIS_ALT = 0.18f; // 120 m -> ~22 m
constexpr float DRONE_SCALE = 1.6f; // a 0.9 m quadcopter drawn at ~1.5 m so it reads at game zoom
constexpr float DRONE_MOTOR = 0.4f; // arm length (motor offset on X and Z), model units
constexpr float DRONE_ROTOR_Y = 0.235f;
constexpr float AEROSTAT_R = 4.0f; // hull radius (25 m long)
constexpr float RADAR_H = 12.0f;
constexpr float SWEEP_RADIUS = 26.0f; // ground sweep wedge: near the tower only
constexpr float SWEEP_ARC = 0.9f; // radians trailing the beam
constexpr int DUST_PER_BLAST = 6;
constexpr int DUST_MAX = 42; // big, alpha-blended billboards: cap the overdraw when a field goes off
constexpr float DUST_LIFE = 3.2f;
constexpr float FLASH_LIFE = 0.35f;

Ref<StandardMaterial3D> glow_mat(const Color &c, float energy) {
	Ref<StandardMaterial3D> m = make_mat(c, 0.4f);
	m->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m->set_emission(c);
	m->set_emission_energy_multiplier(energy);
	return m;
}

// Unshaded, alpha-blended, vertex/instance colour as albedo (rings, badges, shadows, sweep).
Ref<StandardMaterial3D> overlay_mat(bool additive = false) {
	Ref<StandardMaterial3D> m;
	m.instantiate();
	m->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
	m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
	m->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	if (additive) {
		m->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
	}
	return m;
}

// Vertex-coloured model material (sRGB palette) with an optional distance fade.
Ref<StandardMaterial3D> model_mat(float fade_a = 0.0f, float fade_b = 0.0f) {
	Ref<StandardMaterial3D> m = make_mat(Color(1, 1, 1), 0.92f);
	m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
	if (fade_a != fade_b) {
		// min > max: visible near, dithered away beyond fade_a (mines: "subtle, zoomed in").
		// min < max: invisible near the camera, solid beyond fade_b (the aerostat at close zoom).
		m->set_distance_fade(BaseMaterial3D::DISTANCE_FADE_PIXEL_DITHER);
		m->set_distance_fade_min_distance(fade_a);
		m->set_distance_fade_max_distance(fade_b);
	}
	return m;
}

const Vector3 UP(0, 1, 0);

// Flat annulus sector facing up; angles in radians (0 = +X, PI/2 = +Z). r0 = 0 gives a fan.
void sector(MeshBuilder &mb, const Vector3 &c, float r0, float r1, float a0, float a1, int n, const Color &col) {
	for (int i = 0; i < n; ++i) {
		const float t0 = a0 + (a1 - a0) * i / n, t1 = a0 + (a1 - a0) * (i + 1) / n;
		const Vector3 d0(std::cos(t0), 0, std::sin(t0)), d1(std::cos(t1), 0, std::sin(t1));
		if (r0 <= 0.0f) {
			mb.tri(c, c + d0 * r1, c + d1 * r1, c - UP, col, Vector2());
		} else {
			mb.quad(c + d0 * r0, c + d0 * r1, c + d1 * r1, c + d1 * r0, c - UP, col, Vector2());
		}
	}
}

// Flat strip from a to b (on the XZ plane at their height), width w, facing up.
void strip(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float w, const Color &col) {
	Vector3 d = b - a;
	d.y = 0.0f;
	const Vector3 side = Vector3(-d.z, 0, d.x).normalized() * (w * 0.5f);
	const Vector3 mid = (a + b) * 0.5f;
	mb.quad(a - side, a + side, b + side, b - side, mid - UP, col, Vector2());
}

// Irregular flat polygon facing up (soil patches, craters): n corners, radius r jittered by `jit`.
void blob(MeshBuilder &mb, const Vector3 &c, float r, int n, float jit, uint32_t seed, const Color &col) {
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const float k0 = 1.0f - jit + 2.0f * jit * hash01(seed + static_cast<uint32_t>(i));
		const float k1 = 1.0f - jit + 2.0f * jit * hash01(seed + static_cast<uint32_t>((i + 1) % n));
		mb.tri(c, c + Vector3(std::cos(a0) * r * k0, 0, std::sin(a0) * r * k0), c + Vector3(std::cos(a1) * r * k1, 0, std::sin(a1) * r * k1), c - UP, col,
				Vector2());
	}
}

// Irregular flat ring (crater rim) between r0 and r1.
void blob_ring(MeshBuilder &mb, const Vector3 &c, float r0, float r1, int n, float jit, uint32_t seed, const Color &col) {
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const float k0 = 1.0f - jit + 2.0f * jit * hash01(seed + static_cast<uint32_t>(i));
		const float k1 = 1.0f - jit + 2.0f * jit * hash01(seed + static_cast<uint32_t>((i + 1) % n));
		const Vector3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
		mb.quad(c + d0 * r0, c + d0 * (r1 * k0), c + d1 * (r1 * k1), c + d1 * r0, c - UP, col, Vector2());
	}
}

// Plain (unlit) mesh from triangles with per-vertex colours (alpha gradients: sweep, shadows).
struct ColorMesh {
	PackedVector3Array v;
	PackedColorArray c;
	void tri(const Vector3 &a, const Color &ca, const Vector3 &b, const Color &cb, const Vector3 &d, const Color &cd) {
		v.push_back(a);
		c.push_back(ca);
		v.push_back(b);
		c.push_back(cb);
		v.push_back(d);
		c.push_back(cd);
	}
	Ref<ArrayMesh> build(const Ref<Material> &mat) const {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_COLOR] = c;
		Ref<ArrayMesh> m;
		m.instantiate();
		m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		m->surface_set_material(0, mat);
		return m;
	}
};

// Soft elliptical blob shadow, unit radius: dark centre fading to the rim (instance colour = alpha).
Ref<ArrayMesh> make_blob_shadow_mesh(const Ref<Material> &mat) {
	ColorMesh cm;
	const int n = 20;
	const Color mid(0.02f, 0.03f, 0.03f, 0.55f), in(0.02f, 0.03f, 0.03f, 0.42f), out(0.02f, 0.03f, 0.03f, 0.0f);
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const Vector3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
		cm.tri(Vector3(), mid, d0 * 0.55f, in, d1 * 0.55f, in);
		cm.tri(d0 * 0.55f, in, d0, out, d1, out);
		cm.tri(d0 * 0.55f, in, d1, out, d1 * 0.55f, in);
	}
	return cm.build(mat);
}

// ---- Quadcopter (model units, skids at y = 0, nose along -Z); rotors are a separate batch.
Ref<ArrayMesh> make_drone_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const Color body = hex(0x4B5236), shell = hex(0x5C6444), arm = hex(0x1F2120), motor = hex(0x2A2C2B), cam = hex(0x101214), mark = K_BONE;
	mb.block(Vector3(0, 0.1f, 0.0f), Vector2(0.12f, 0.19f), Vector2(0.11f, 0.17f), 0.09f, Vector3(), body, Vector2(), false); // fuselage
	mb.block(Vector3(0, 0.19f, 0.02f), Vector2(0.09f, 0.13f), Vector2(0.06f, 0.09f), 0.05f, Vector3(), shell, Vector2()); // canopy / battery
	mb.block(Vector3(0, 0.235f, 0.06f), Vector2(0.035f, 0.02f), Vector2(0.035f, 0.02f), 0.004f, Vector3(), mark, Vector2()); // ID stripe
	for (int i = 0; i < 4; ++i) {
		const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
		mb.limb(Vector3(sx * 0.08f, 0.15f, sz * 0.1f), Vector3(sx * DRONE_MOTOR, 0.17f, sz * DRONE_MOTOR), 0.022f, 0.02f, arm, Vector2());
		mb.block(Vector3(sx * DRONE_MOTOR, 0.15f, sz * DRONE_MOTOR), Vector2(0.04f, 0.04f), Vector2(0.035f, 0.035f), 0.08f, Vector3(), motor, Vector2());
		// Rotor guard arc on the outer side of each motor (reads as a quadcopter from above).
		for (int k = 0; k < 3; ++k) {
			const float a0 = std::atan2(sz, sx) - 0.9f + 0.6f * k, a1 = a0 + 0.6f;
			const float R = 0.24f;
			mb.limb(Vector3(sx * DRONE_MOTOR + std::cos(a0) * R, 0.2f, sz * DRONE_MOTOR + std::sin(a0) * R),
					Vector3(sx * DRONE_MOTOR + std::cos(a1) * R, 0.2f, sz * DRONE_MOTOR + std::sin(a1) * R), 0.008f, 0.008f, arm, Vector2());
		}
	}
	for (int side = 0; side < 2; ++side) { // landing skids
		const float sx = side ? 0.14f : -0.14f;
		mb.limb(Vector3(sx * 0.6f, 0.11f, -0.08f), Vector3(sx, 0.01f, -0.1f), 0.012f, 0.012f, arm, Vector2());
		mb.limb(Vector3(sx * 0.6f, 0.11f, 0.08f), Vector3(sx, 0.01f, 0.1f), 0.012f, 0.012f, arm, Vector2());
		mb.limb(Vector3(sx, 0.01f, -0.17f), Vector3(sx, 0.01f, 0.17f), 0.012f, 0.012f, arm, Vector2());
	}
	mb.block(Vector3(0, 0.03f, -0.15f), Vector2(0.04f, 0.04f), Vector2(0.045f, 0.045f), 0.07f, Vector3(), cam, Vector2(), false); // IR gimbal
	return mb.build(mat);
}

// Two-blade prop, hub at the origin.
Ref<ArrayMesh> make_rotor_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const Color blade = hex(0x1A1C1B);
	mb.block(Vector3(0, -0.01f, 0), Vector2(0.02f, 0.02f), Vector2(0.018f, 0.018f), 0.03f, Vector3(), blade, Vector2(), false);
	for (int s = 0; s < 2; ++s) {
		const float d = s ? 1.0f : -1.0f;
		const Vector3 k[8] = { Vector3(d * 0.02f, 0.0f, -0.022f), Vector3(d * 0.21f, 0.0f, -0.012f), Vector3(d * 0.21f, 0.0f, 0.016f), Vector3(d * 0.02f, 0.0f, 0.026f),
			Vector3(d * 0.02f, 0.008f, -0.022f), Vector3(d * 0.21f, 0.006f, -0.012f), Vector3(d * 0.21f, 0.006f, 0.016f), Vector3(d * 0.02f, 0.008f, 0.026f) };
		mb.hex(k, blade, Vector2(), false);
	}
	return mb.build(mat);
}

// ---- Contact glyphs (flat on the ground, unit size, "up on screen" along -Z), white.
Ref<ArrayMesh> make_glyph_mesh(int which, const Ref<Material> &mat) {
	MeshBuilder mb;
	const Color w(1, 1, 1);
	const float H = dp::PI * 0.5f;
	switch (which) {
		case 0: // radar: sweep fan + arc
			sector(mb, Vector3(-0.25f, 0, 0.3f), 0.0f, 0.72f, -H, -H + 1.05f, 6, w);
			sector(mb, Vector3(-0.25f, 0, 0.3f), 0.84f, 0.98f, -H - 0.15f, -H + 1.3f, 8, w);
			sector(mb, Vector3(-0.25f, 0, 0.3f), 0.0f, 0.14f, 0.0f, 2.0f * dp::PI, 8, w);
			break;
		case 1: // motion sensor: dot with two waves
			sector(mb, Vector3(0, 0, 0.42f), 0.0f, 0.17f, 0.0f, 2.0f * dp::PI, 8, w);
			sector(mb, Vector3(0, 0, 0.42f), 0.36f, 0.48f, -H - 0.8f, -H + 0.8f, 6, w);
			sector(mb, Vector3(0, 0, 0.42f), 0.64f, 0.76f, -H - 0.8f, -H + 0.8f, 8, w);
			break;
		case 2: { // mine blast: 8-point star
			const int n = 16;
			for (int i = 0; i < n; ++i) {
				const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
				const float r0 = (i & 1) ? 0.32f : 0.8f, r1 = (i & 1) ? 0.8f : 0.32f;
				mb.tri(Vector3(), Vector3(std::cos(a0) * r0, 0, std::sin(a0) * r0), Vector3(std::cos(a1) * r1, 0, std::sin(a1) * r1), -UP, w, Vector2());
			}
			break;
		}
		default: // drone: X frame with rotor circles
			strip(mb, Vector3(-0.5f, 0, -0.5f), Vector3(0.5f, 0, 0.5f), 0.16f, w);
			strip(mb, Vector3(0.5f, 0, -0.5f), Vector3(-0.5f, 0, 0.5f), 0.16f, w);
			for (int i = 0; i < 4; ++i) {
				const Vector3 c((i & 1) ? 0.5f : -0.5f, 0, (i & 2) ? 0.5f : -0.5f);
				sector(mb, c, 0.16f, 0.28f, 0.0f, 2.0f * dp::PI, 10, w);
			}
			sector(mb, Vector3(), 0.0f, 0.18f, 0.0f, 2.0f * dp::PI, 8, w);
			break;
	}
	return mb.build(mat);
}

// Contact ring: solid (n = 0) or dashed (n dashes), unit radius, white.
Ref<ArrayMesh> make_ring_mesh(int dashes, float width, const Ref<Material> &mat) {
	MeshBuilder mb;
	if (dashes <= 0) {
		sector(mb, Vector3(), 1.0f - width, 1.0f, 0.0f, 2.0f * dp::PI, 56, Color(1, 1, 1));
	} else {
		const float step = 2.0f * dp::PI / dashes;
		for (int i = 0; i < dashes; ++i) {
			sector(mb, Vector3(), 1.0f - width, 1.0f, i * step, i * step + step * 0.55f, 2, Color(1, 1, 1));
		}
	}
	return mb.build(mat);
}

// ---- Mines: armed = a subtle patch of disturbed soil with a dull pressure plate; spent = crater.
Ref<ArrayMesh> make_mine_patch_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	blob(mb, Vector3(0, 0.02f, 0), 0.4f, 9, 0.25f, 11u, K_MINE_SOIL);
	blob(mb, Vector3(0.05f, 0.03f, -0.03f), 0.09f, 7, 0.1f, 23u, hex(0x3F422E)); // pressure plate
	for (int i = 0; i < 3; ++i) { // soil clods
		const float a = 1.3f + 2.1f * i, r = 0.3f + 0.08f * i;
		ybox(mb, Vector3(std::cos(a) * r, 0.0f, std::sin(a) * r), Vector2(0.045f, 0.035f), Vector2(0.03f, 0.02f), 0.03f, a, hex(0x45492D));
	}
	return mb.build(mat);
}

Ref<ArrayMesh> make_crater_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	blob_ring(mb, Vector3(0, 0.025f, 0), 0.9f, 1.35f, 12, 0.18f, 41u, K_CRATER_RIM); // thrown-out soil
	blob(mb, Vector3(0, 0.03f, 0), 1.0f, 12, 0.15f, 57u, K_CRATER); // scorch
	blob(mb, Vector3(0.06f, 0.035f, 0.04f), 0.48f, 9, 0.2f, 73u, K_CRATER_PIT); // pit
	for (int i = 0; i < 6; ++i) {
		const float a = 0.4f + 1.05f * i + 0.3f * hash01(91u + i), r = 1.25f + 0.35f * hash01(97u + i);
		const float sz = 0.06f + 0.06f * hash01(103u + i);
		ybox(mb, Vector3(std::cos(a) * r, 0.0f, std::sin(a) * r), Vector2(sz, sz * 0.8f), Vector2(sz * 0.6f, sz * 0.5f), sz, a, hex(0x4E4331));
	}
	return mb.build(mat);
}

// Camera-facing quad (dust puff), unit size, UV 0..1.
Ref<ArrayMesh> make_puff_quad(const Ref<Material> &mat) {
	PackedVector3Array v;
	PackedVector2Array uv;
	PackedVector3Array n;
	const Vector3 p[6] = { Vector3(-0.5f, -0.5f, 0), Vector3(0.5f, 0.5f, 0), Vector3(0.5f, -0.5f, 0), Vector3(-0.5f, -0.5f, 0), Vector3(-0.5f, 0.5f, 0),
		Vector3(0.5f, 0.5f, 0) };
	const Vector2 t[6] = { Vector2(0, 1), Vector2(1, 0), Vector2(1, 1), Vector2(0, 1), Vector2(0, 0), Vector2(1, 0) };
	for (int i = 0; i < 6; ++i) {
		v.push_back(p[i]);
		uv.push_back(t[i]);
		n.push_back(Vector3(0, 0, 1));
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = v;
	arrays[Mesh::ARRAY_NORMAL] = n;
	arrays[Mesh::ARRAY_TEX_UV] = uv;
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	m->surface_set_material(0, mat);
	return m;
}

// ---- Aerostat: hull of revolution along Z (nose at -Z), 4 fins in an X, gondola + sensor ball.
float aerostat_radius(float u) { // u: 0 nose .. 1 tail
	const float k = 4.0f * u * (1.0f - u);
	return AEROSTAT_R * std::pow(std::max(k, 0.0f), 0.42f) * (1.0f - 0.18f * u);
}

// Aerostat hull: the vertex-coloured model look plus a screen-door dither (opaque pass, works the
// same in Forward+ and Compatibility, where GeometryInstance3D transparency does not show).
// `fade` 0 = solid .. 1 = gone; also dithers away when the camera is right next to it.
const char *AEROSTAT_SHADER = R"(
shader_type spatial;
render_mode cull_back;
uniform float fade = 0.0;
uniform float near_a = 8.0;
uniform float near_b = 24.0;
void fragment() {
	vec3 c = COLOR.rgb;
	ALBEDO = mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, step(c, vec3(0.04045)));
	ROUGHNESS = 0.92;
	float a = clamp((length(VERTEX) - near_a) / (near_b - near_a), 0.0, 1.0) * (1.0 - fade);
	ivec2 p = ivec2(FRAGCOORD.xy) % 4;
	int i = p.x + p.y * 4;
	// 4x4 Bayer matrix.
	float b[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
	if (a < (b[i] + 0.5) / 16.0) {
		discard;
	}
}
)";

Ref<ArrayMesh> make_aerostat_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const float L = 25.0f;
	const int N = 16;
	static const float US[] = { 0.0f, 0.03f, 0.08f, 0.16f, 0.27f, 0.4f, 0.54f, 0.68f, 0.8f, 0.9f, 0.96f, 1.0f };
	const int R = static_cast<int>(sizeof(US) / sizeof(US[0]));
	for (int r = 0; r + 1 < R; ++r) {
		const float z0 = -L * 0.5f + L * US[r], z1 = -L * 0.5f + L * US[r + 1];
		const float r0 = aerostat_radius(US[r]), r1 = aerostat_radius(US[r + 1]);
		const Vector3 axis(0, 0, (z0 + z1) * 0.5f);
		for (int i = 0; i < N; ++i) {
			const float a0 = 2.0f * dp::PI * i / N, a1 = 2.0f * dp::PI * (i + 1) / N;
			const float am = (a0 + a1) * 0.5f;
			// Lower half a shade darker (belly in shade even under flat light); panel seams by vary().
			const Color base = std::sin(am) < -0.35f ? K_ENVELOPE_DK : K_ENVELOPE;
			const Color col = vary(base, static_cast<uint32_t>(r * 31 + i), 0.035f);
			const Vector3 p00(std::cos(a0) * r0, std::sin(a0) * r0, z0), p01(std::cos(a1) * r0, std::sin(a1) * r0, z0);
			const Vector3 p10(std::cos(a0) * r1, std::sin(a0) * r1, z1), p11(std::cos(a1) * r1, std::sin(a1) * r1, z1);
			if (r0 < 1e-3f) {
				mb.tri(p00, p10, p11, axis, col, Vector2());
			} else if (r1 < 1e-3f) {
				mb.tri(p00, p01, p10, axis, col, Vector2());
			} else {
				mb.quad(p00, p01, p11, p10, axis, col, Vector2());
			}
		}
	}
	// Fins (X tail), thick plates from the hull out.
	for (int f = 0; f < 4; ++f) {
		const float a = dp::PI * 0.25f + f * dp::PI * 0.5f;
		const Vector3 rad(std::cos(a), std::sin(a), 0), th(-std::sin(a) * 0.09f, std::cos(a) * 0.09f, 0);
		const float zr0 = 6.3f, zr1 = 11.9f; // root chord
		const float zt0 = 9.0f, zt1 = 12.4f; // tip chord
		const float rr0 = aerostat_radius((zr0 + L * 0.5f) / L) - 0.15f, rr1 = aerostat_radius((zr1 + L * 0.5f) / L) - 0.15f;
		const float rt = 6.6f;
		const Vector3 k[8] = { rad * rr0 + Vector3(0, 0, zr0) - th, rad * rr1 + Vector3(0, 0, zr1) - th, rad * rt + Vector3(0, 0, zt1) - th,
			rad * rt + Vector3(0, 0, zt0) - th, rad * rr0 + Vector3(0, 0, zr0) + th, rad * rr1 + Vector3(0, 0, zr1) + th, rad * rt + Vector3(0, 0, zt1) + th,
			rad * rt + Vector3(0, 0, zt0) + th };
		mb.hex(k, K_ENVELOPE_DK, Vector2(), false);
		// Sodium tip band (visibility marking).
		const Vector3 t[8] = { rad * (rt - 0.5f) + Vector3(0, 0, zt0 - 0.25f) - th * 1.2f, rad * (rt - 0.5f) + Vector3(0, 0, zt1 - 0.02f) - th * 1.2f,
			rad * (rt + 0.02f) + Vector3(0, 0, zt1 + 0.01f) - th * 1.2f, rad * (rt + 0.02f) + Vector3(0, 0, zt0 - 0.01f) - th * 1.2f,
			rad * (rt - 0.5f) + Vector3(0, 0, zt0 - 0.25f) + th * 1.2f, rad * (rt - 0.5f) + Vector3(0, 0, zt1 - 0.02f) + th * 1.2f,
			rad * (rt + 0.02f) + Vector3(0, 0, zt1 + 0.01f) + th * 1.2f, rad * (rt + 0.02f) + Vector3(0, 0, zt0 - 0.01f) + th * 1.2f };
		mb.hex(t, hex(0xD9932F), Vector2(), false);
	}
	// Gondola under the belly (forward third) with its thermal sensor ball, and a dark nose cone cap.
	const float gy = -aerostat_radius(0.4f) + 0.15f;
	mb.block(Vector3(0, gy - 0.55f, -2.6f), Vector2(0.55f, 1.5f), Vector2(0.45f, 1.3f), 0.55f, Vector3(), hex(0x3A3F34), Vector2(), false);
	mb.limb(Vector3(0, gy - 0.05f, -3.6f), Vector3(0, gy + 0.3f, -3.9f), 0.08f, 0.08f, hex(0x2A2C2A), Vector2());
	mb.limb(Vector3(0, gy - 0.05f, -1.6f), Vector3(0, gy + 0.3f, -1.3f), 0.08f, 0.08f, hex(0x2A2C2A), Vector2());
	mb.block(Vector3(0, gy - 1.05f, -3.5f), Vector2(0.22f, 0.22f), Vector2(0.3f, 0.3f), 0.5f, Vector3(), K_BLACKOUT, Vector2(), false); // sensor ball
	mb.block(Vector3(0, -0.6f, -12.55f), Vector2(0.6f, 0.08f), Vector2(0.6f, 0.08f), 1.2f, Vector3(), hex(0x8E918A), Vector2(), false); // nose battens
	return mb.build(mat);
}

} // namespace

// ---------------------------------------------------------------- 3e structure visuals

void DPWorld::make_sensor_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Ground: concrete footing, galvanised post, junction box, sensor head with a Bone PIR dome.
	// Wall: a steel collar clamped on the wall top with a short post. LED on the camera side.
	MeshBuilder mb;
	const float base = s.on_wall ? wall_top_height(s.tier) : 0.0f;
	const float post = s.on_wall ? 0.55f : 1.35f;
	const float top = base + post;
	if (!s.on_wall) {
		abox(mb, Vector3(-0.2f, -0.25f, -0.2f), Vector3(0.2f, 0.1f, 0.2f), K_CONCRETE);
		abox(mb, Vector3(-0.09f, 0.1f, -0.09f), Vector3(0.09f, 0.14f, 0.09f), K_GALV_DK); // base plate
		abox(mb, Vector3(-0.09f, 0.42f, 0.045f), Vector3(0.09f, 0.66f, 0.15f), K_GALV_DK); // junction box
		tube(mb, Vector3(0.0f, 0.1f, 0.1f), Vector3(0.0f, 0.42f, 0.1f), 0.018f, hex(0x2A2C2A)); // conduit
	} else {
		abox(mb, Vector3(-0.17f, base - 0.28f, -0.17f), Vector3(0.17f, base + 0.05f, 0.17f), K_GALV_DK); // collar
		for (int i = 0; i < 2; ++i) { // clamp bolts
			const float sx = i ? 0.19f : -0.19f;
			abox(mb, Vector3(sx - 0.03f, base - 0.2f, -0.06f), Vector3(sx + 0.03f, base - 0.06f, 0.06f), K_GALV);
		}
		tube(mb, Vector3(0.0f, base - 0.28f, 0.19f), Vector3(0.0f, base - 1.1f, 0.22f), 0.016f, hex(0x2A2C2A)); // cable down
	}
	tube(mb, Vector3(0, base, 0), Vector3(0, top, 0), 0.038f, K_GALV);
	mb.block(Vector3(0, top, 0), Vector2(0.15f, 0.13f), Vector2(0.14f, 0.12f), 0.22f, Vector3(), K_SENSOR, Vector2(), false); // head
	mb.block(Vector3(0, top + 0.22f, 0), Vector2(0.19f, 0.17f), Vector2(0.18f, 0.16f), 0.035f, Vector3(), hex(0x2C302A), Vector2()); // sunshield
	mb.block(Vector3(0, top + 0.255f, 0), Vector2(0.1f, 0.1f), Vector2(0.045f, 0.045f), 0.09f, Vector3(), K_BONE, Vector2()); // PIR dome
	mb.block(Vector3(0, top + 0.05f, 0.13f), Vector2(0.08f, 0.012f), Vector2(0.08f, 0.012f), 0.1f, Vector3(), hex(0x1A1C1E), Vector2()); // lens window
	add_built(root, mb, m_model_);
	v.led_mat = glow_mat(K_LED_IDLE, 1.2f);
	// LEDs cast no shadow (4 shadow-split draws each for a 10 cm box).
	add_mesh(root, box(Vector3(0.1f, 0.08f, 0.05f), v.led_mat), Vector3(0.08f, top + 0.17f, 0.14f))->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	add_mesh(root, box(Vector3(0.11f, 0.05f, 0.11f), v.led_mat), Vector3(0.0f, top + 0.37f, 0.0f)) // on the dome: reads from above
			->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.led_state = -1;
}

void DPWorld::update_sensor_visual(StructVisual &v, const dp::Structure &s) {
	// Off (unpowered) dark, idle green, blinking red for a few seconds after an alert and while walkers are in range.
	int state = 1;
	if (!s.powered) {
		state = 0;
	} else if (s.sensor_alert_t < 6.0f || s.sensor_count > 0) {
		state = std::fmod(anim_time_, 0.5f) < 0.25f ? 2 : 3;
	}
	if (state == v.led_state || v.led_mat.is_null()) {
		return;
	}
	v.led_state = state;
	const Color c = state == 0 ? hex(0x1A1C1A) : (state == 1 ? K_LED_IDLE : (state == 2 ? K_LED_ALERT : hex(0x401014)));
	v.led_mat->set_albedo(c);
	v.led_mat->set_emission(c);
	v.led_mat->set_emission_energy_multiplier(state == 0 || state == 3 ? 0.0f : (state == 2 ? 1.8f : 1.0f));
}

void DPWorld::make_drone_station_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	(void)s;
	// 2x2 concrete pad: Bone landing ring and ticks, Sodium corner marks, charging plate in the
	// middle; charging cabinet at the back corner (door and status lamp toward the camera), conduit
	// to the plate, whip antenna.
	MeshBuilder mb;
	const float T = 0.16f;
	abox(mb, Vector3(-1.85f, -0.35f, -1.85f), Vector3(1.85f, T - 0.03f, 1.85f), K_CONCRETE_DK);
	abox(mb, Vector3(-1.78f, T - 0.03f, -1.78f), Vector3(1.78f, T, 1.78f), K_CONCRETE);
	const Vector3 c(0, T + 0.004f, 0);
	sector(mb, c, 1.0f, 1.12f, 0.0f, 2.0f * dp::PI, 28, K_BONE);
	for (int i = 0; i < 4; ++i) {
		const float a = i * dp::PI * 0.5f;
		const Vector3 d(std::cos(a), 0, std::sin(a));
		strip(mb, c + d * 1.2f, c + d * 1.45f, 0.08f, K_BONE);
		// Corner L marks.
		const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
		const Vector3 k = c + Vector3(sx * 1.62f, 0, sz * 1.62f);
		strip(mb, k, k + Vector3(-sx * 0.45f, 0, 0), 0.1f, K_SODIUM_MARK);
		strip(mb, k, k + Vector3(0, 0, -sz * 0.45f), 0.1f, K_SODIUM_MARK);
	}
	abox(mb, Vector3(-0.32f, T, -0.32f), Vector3(0.32f, T + 0.03f, 0.32f), hex(0x2E3230)); // charging plate
	for (int i = 0; i < 3; ++i) {
		const float x = -0.18f + 0.18f * i;
		abox(mb, Vector3(x - 0.025f, T + 0.03f, -0.22f), Vector3(x + 0.025f, T + 0.036f, 0.22f), hex(0xB8873A)); // contacts
	}
	// Cabinet (back right corner).
	const Vector3 lo(0.85f, T, -1.72f), hi(1.72f, T + 1.35f, -1.12f);
	abox(mb, lo, hi, K_OLIVE);
	ybox(mb, Vector3((lo.x + hi.x) * 0.5f, hi.y, (lo.z + hi.z) * 0.5f), Vector2(0.5f, 0.38f), Vector2(0.46f, 0.3f), 0.1f, 0.0f, K_OLIVE_DK); // rain cap
	abox(mb, Vector3(lo.x + 0.08f, lo.y + 0.12f, hi.z), Vector3(hi.x - 0.08f, hi.y - 0.12f, hi.z + 0.02f), hex(0x454B30)); // door
	for (int i = 0; i < 4; ++i) { // louvres
		const float y = lo.y + 0.3f + 0.1f * i;
		abox(mb, Vector3(lo.x + 0.18f, y, hi.z + 0.02f), Vector3(hi.x - 0.38f, y + 0.035f, hi.z + 0.04f), K_OLIVE_DK);
	}
	abox(mb, Vector3(hi.x - 0.3f, lo.y + 0.55f, hi.z + 0.02f), Vector3(hi.x - 0.22f, lo.y + 0.75f, hi.z + 0.06f), K_STEEL); // handle
	abox(mb, Vector3(lo.x + 0.1f, hi.y - 0.42f, hi.z + 0.02f), Vector3(lo.x + 0.42f, hi.y - 0.22f, hi.z + 0.03f), K_BONE); // HV label
	tube(mb, Vector3(1.0f, T + 0.04f, -1.1f), Vector3(0.3f, T + 0.04f, -0.3f), 0.035f, hex(0x26282A)); // conduit to the plate
	tube(mb, Vector3(hi.x - 0.12f, hi.y + 0.1f, lo.z + 0.1f), Vector3(hi.x - 0.12f, hi.y + 1.5f, lo.z + 0.1f), 0.015f, K_STEEL); // antenna
	add_built(root, mb, m_model_);
	v.led_mat = glow_mat(K_LED_IDLE, 1.0f);
	add_mesh(root, box(Vector3(0.14f, 0.1f, 0.05f), v.led_mat), Vector3(lo.x + 0.6f, hi.y - 0.2f, hi.z + 0.04f))->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	add_mesh(root, box(Vector3(0.06f, 0.05f, 0.06f), v.led_mat), Vector3(hi.x - 0.12f, hi.y + 1.53f, lo.z + 0.1f)) // antenna tip
			->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.led_state = -1;
}

void DPWorld::update_drone_station_visual(StructVisual &v, const dp::Structure &s) {
	// Lamp: dark unpowered, amber blinking while charging, green when the drone is ready or out.
	int state = 1;
	if (!s.powered) {
		state = 0;
	} else if (s.drone.state == dp::DroneMode::Charging) {
		state = std::fmod(anim_time_, 1.0f) < 0.5f ? 2 : 3;
	}
	if (state == v.led_state || v.led_mat.is_null()) {
		return;
	}
	v.led_state = state;
	const Color c = state == 0 ? hex(0x1A1C1A) : (state == 1 ? K_LED_IDLE : (state == 2 ? K_LED_CHARGE : hex(0x3A2A10)));
	v.led_mat->set_albedo(c);
	v.led_mat->set_emission(c);
	v.led_mat->set_emission_energy_multiplier(state == 0 || state == 3 ? 0.0f : 1.1f);
}

void DPWorld::make_radar_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Four-legged steel lattice tower (~12 m): concrete footings, girts, X-bracing, a caged ladder
	// up the middle, railed platform, turntable; the reflector head turns (v.head, dish angle).
	MeshBuilder mb;
	const float H = RADAR_H, B = 1.55f, Tt = 0.55f;
	auto half = [&](float y) { return B + (Tt - B) * (y / H); };
	for (int i = 0; i < 4; ++i) {
		const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
		abox(mb, Vector3(sx * B - 0.32f, -0.4f, sz * B - 0.32f), Vector3(sx * B + 0.32f, 0.22f, sz * B + 0.32f), K_CONCRETE);
		tube(mb, Vector3(sx * B, 0.2f, sz * B), Vector3(sx * Tt, H, sz * Tt), 0.07f, K_RADAR_STEEL);
	}
	const int bays = 5;
	for (int b = 0; b <= bays; ++b) {
		const float y = 0.5f + (H - 0.5f) * b / bays;
		const float h = half(y);
		for (int side = 0; side < 4; ++side) {
			const float a0 = side * dp::PI * 0.5f + dp::PI * 0.25f, a1 = a0 + dp::PI * 0.5f;
			const float R = h * std::sqrt(2.0f);
			tube(mb, Vector3(std::cos(a0) * R, y, std::sin(a0) * R), Vector3(std::cos(a1) * R, y, std::sin(a1) * R), 0.035f, K_RADAR_STEEL);
		}
		if (b == bays) {
			break;
		}
		const float y1 = 0.5f + (H - 0.5f) * (b + 1) / bays;
		const float h1 = half(y1);
		for (int side = 0; side < 4; ++side) {
			const float a0 = side * dp::PI * 0.5f + dp::PI * 0.25f, a1 = a0 + dp::PI * 0.5f;
			const float R0 = h * std::sqrt(2.0f), R1 = h1 * std::sqrt(2.0f);
			const Vector3 p0(std::cos(a0) * R0, y, std::sin(a0) * R0), p1(std::cos(a1) * R0, y, std::sin(a1) * R0);
			const Vector3 q0(std::cos(a0) * R1, y1, std::sin(a0) * R1), q1(std::cos(a1) * R1, y1, std::sin(a1) * R1);
			tube(mb, p0, q1, 0.024f, K_RADAR_STEEL);
			tube(mb, p1, q0, 0.024f, K_RADAR_STEEL);
		}
	}
	// Ladder with a safety cage, up the middle.
	for (int r = 0; r < 2; ++r) {
		tube(mb, Vector3(r ? 0.2f : -0.2f, 0.0f, 0.0f), Vector3(r ? 0.2f : -0.2f, H, 0.0f), 0.022f, K_GALV);
	}
	for (float y = 0.35f; y < H; y += 0.42f) {
		tube(mb, Vector3(-0.2f, y, 0.0f), Vector3(0.2f, y, 0.0f), 0.014f, K_GALV);
	}
	for (float y = 2.4f; y < H; y += 1.6f) { // cage hoops (open square)
		tube(mb, Vector3(-0.32f, y, 0.0f), Vector3(-0.32f, y, 0.42f), 0.014f, K_GALV);
		tube(mb, Vector3(0.32f, y, 0.0f), Vector3(0.32f, y, 0.42f), 0.014f, K_GALV);
		tube(mb, Vector3(-0.32f, y, 0.42f), Vector3(0.32f, y, 0.42f), 0.014f, K_GALV);
	}
	// Platform, railing, toe board.
	abox(mb, Vector3(-1.05f, H - 0.05f, -1.05f), Vector3(1.05f, H + 0.08f, 1.05f), hex(0x3A3E3B));
	for (int side = 0; side < 4; ++side) {
		const float a0 = side * dp::PI * 0.5f + dp::PI * 0.25f, a1 = a0 + dp::PI * 0.5f;
		const float R = 1.0f * std::sqrt(2.0f);
		const Vector3 p0(std::cos(a0) * R, H + 0.08f, std::sin(a0) * R), p1(std::cos(a1) * R, H + 0.08f, std::sin(a1) * R);
		tube(mb, p0, p0 + Vector3(0, 1.0f, 0), 0.025f, K_SODIUM_MARK);
		tube(mb, p0 + Vector3(0, 1.0f, 0), p1 + Vector3(0, 1.0f, 0), 0.022f, K_SODIUM_MARK);
		tube(mb, p0 + Vector3(0, 0.5f, 0), p1 + Vector3(0, 0.5f, 0), 0.016f, K_SODIUM_MARK);
	}
	mb.block(Vector3(0, H + 0.08f, 0), Vector2(0.42f, 0.42f), Vector2(0.36f, 0.36f), 0.42f, Vector3(), hex(0x2F3331), Vector2()); // turntable housing
	// Equipment cabinet at the foot, cable up the leg.
	abox(mb, Vector3(-0.55f, 0.0f, 0.55f), Vector3(0.55f, 1.15f, 1.2f), K_OLIVE);
	abox(mb, Vector3(-0.6f, 1.15f, 0.5f), Vector3(0.6f, 1.24f, 1.25f), K_OLIVE_DK);
	abox(mb, Vector3(-0.42f, 0.1f, 1.2f), Vector3(0.42f, 1.0f, 1.22f), hex(0x454B30));
	tube(mb, Vector3(0.45f, 1.1f, 0.6f), Vector3(Tt - 0.06f, H, Tt - 0.06f), 0.03f, hex(0x26282A));
	// Aviation light mast on the platform corner.
	tube(mb, Vector3(-0.9f, H + 0.08f, -0.9f), Vector3(-0.9f, H + 2.2f, -0.9f), 0.03f, K_RADAR_STEEL);
	add_built(root, mb, m_model_);
	v.beacon_mesh = add_mesh(root, box(Vector3(0.16f, 0.14f, 0.16f), m_red_light_), Vector3(-0.9f, H + 2.28f, -0.9f));
	v.beacon_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.beacon_mesh->set_visible(false);

	// Rotating head: pedestal, curved reflector (seven tilted panels on an arc, concave toward -Z),
	// back truss, feed horn on a boom.
	Node3D *head = memnew(Node3D);
	head->set_position(Vector3(0, H + 0.5f, 0));
	// Building levels: heavy radar / phased array carry a bigger reflector.
	const float hs = s.level <= 0 ? 1.0f : (s.level == 1 ? 1.35f : 1.7f);
	head->set_scale(Vector3(hs, hs, hs));
	root->add_child(head);
	v.head = head;
	v.head_yaw = 1e9f;
	MeshBuilder hb;
	hb.block(Vector3(0, 0, 0), Vector2(0.26f, 0.26f), Vector2(0.2f, 0.2f), 0.45f, Vector3(), hex(0x3A3E3B), Vector2(), false);
	const int P = 7;
	const float W = 4.2f, ph = 1.5f, y0 = 0.55f, tilt = 0.35f;
	auto arc_z = [&](float x) { return -0.15f + 0.07f * x * x; };
	for (int j = 0; j < P; ++j) {
		const float xa = -W * 0.5f + W * j / P, xb = xa + W / P;
		const float za = arc_z(xa), zb = arc_z(xb);
		const Vector3 n0 = Vector3(0, 0, 0.05f);
		const Color col = vary(K_RADAR_PANEL, 300u + j, 0.04f);
		const Vector3 k[8] = { Vector3(xa, y0, za), Vector3(xb, y0, zb), Vector3(xb, y0, zb) + n0, Vector3(xa, y0, za) + n0, Vector3(xa, y0 + ph, za + tilt),
			Vector3(xb, y0 + ph, zb + tilt), Vector3(xb, y0 + ph, zb + tilt) + n0, Vector3(xa, y0 + ph, za + tilt) + n0 };
		hb.hex(k, col, Vector2(), false);
	}
	tube(hb, Vector3(-W * 0.5f, y0 + ph * 0.5f, arc_z(W * 0.5f) + tilt * 0.5f + 0.1f), Vector3(W * 0.5f, y0 + ph * 0.5f, arc_z(W * 0.5f) + tilt * 0.5f + 0.1f), 0.04f,
			K_RADAR_STEEL);
	for (int j = -1; j <= 1; ++j) {
		const float x = j * 1.3f;
		tube(hb, Vector3(0, 0.42f, 0.05f), Vector3(x, y0 + ph * 0.5f, arc_z(W * 0.5f) + tilt * 0.5f + 0.1f), 0.035f, K_RADAR_STEEL);
	}
	tube(hb, Vector3(0, 0.4f, -0.1f), Vector3(0, y0 + 0.45f, -1.55f), 0.035f, K_RADAR_STEEL); // feed boom
	hb.block(Vector3(0, y0 + 0.3f, -1.65f), Vector2(0.16f, 0.1f), Vector2(0.22f, 0.12f), 0.3f, Vector3(), hex(0x2A2D2B), Vector2(), false); // feed horn
	add_built(head, hb, m_model_);

	// Ground sweep: a faint Sodium wedge trailing the beam, near the tower only. Flat at the
	// highest ground under it (+ a little), so hills do not cut it.
	float gmax = -1e9f;
	const dp::Vec2 c = s.center();
	const float g0 = ground(c.x, c.y);
	for (int i = 0; i < 24; ++i) {
		const float a = 2.0f * dp::PI * i / 24.0f;
		for (float r : { 8.0f, 17.0f, SWEEP_RADIUS }) {
			gmax = std::max(gmax, ground(c.x + std::cos(a) * r, c.y + std::sin(a) * r));
		}
	}
	ColorMesh cm;
	const int AS = 14, RS = 5;
	auto at = [&](float phi, float r) { return Vector3(-std::sin(phi) * r, 0.0f, -std::cos(phi) * r); };
	auto alpha = [&](float phi, float r) {
		const float lead = 1.0f - phi / SWEEP_ARC; // 1 at the beam, 0 at the tail
		const float rad = std::clamp((r - 2.0f) / 4.0f, 0.0f, 1.0f) * std::clamp((SWEEP_RADIUS - r) / (SWEEP_RADIUS * 0.45f), 0.0f, 1.0f);
		return 0.15f * lead * lead * rad;
	};
	for (int ai = 0; ai < AS; ++ai) {
		const float p0 = SWEEP_ARC * ai / AS, p1 = SWEEP_ARC * (ai + 1) / AS;
		for (int ri = 0; ri < RS; ++ri) {
			const float r0 = 2.0f + (SWEEP_RADIUS - 2.0f) * ri / RS, r1 = 2.0f + (SWEEP_RADIUS - 2.0f) * (ri + 1) / RS;
			const Color k = K_CONTACT;
			auto col = [&](float phi, float r) { return Color(k.r, k.g, k.b, alpha(phi, r)); };
			cm.tri(at(p0, r0), col(p0, r0), at(p0, r1), col(p0, r1), at(p1, r1), col(p1, r1));
			cm.tri(at(p0, r0), col(p0, r0), at(p1, r1), col(p1, r1), at(p1, r0), col(p1, r0));
		}
	}
	Node3D *sweep = memnew(Node3D);
	sweep->set_position(Vector3(0, gmax - g0 + 0.25f, 0));
	root->add_child(sweep);
	if (m_sweep_.is_null()) {
		m_sweep_ = overlay_mat(false);
		m_sweep_->set_render_priority(-8);
	}
	MeshInstance3D *wedge = add_mesh(sweep, cm.build(m_sweep_), Vector3());
	wedge->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	sweep->set_visible(false);
	v.sweep = sweep;
}

void DPWorld::update_radar_visual(StructVisual &v, const dp::Structure &s, bool night) {
	if (v.head && std::fabs(dp::wrap_angle(s.dish - v.head_yaw)) > 1e-3f) {
		v.head_yaw = s.dish;
		v.head->set_rotation(Vector3(0, s.dish, 0));
		if (v.sweep) {
			v.sweep->set_rotation(Vector3(0, s.dish, 0));
		}
	}
	// The wedge only reads in the dark; by day it was a faint smear (and extra overdraw), so it
	// shows from dusk to dawn.
	const bool sweep_on = s.powered && daylight_ < 0.6f;
	if (v.sweep && v.sweep->is_visible() != sweep_on) {
		v.sweep->set_visible(sweep_on);
	}
	const bool blink = night && std::fmod(anim_time_ + static_cast<float>(s.x) * 0.13f, 1.6f) < 0.3f;
	if (v.beacon_mesh && v.beacon_mesh->is_visible() != blink) {
		v.beacon_mesh->set_visible(blink);
	}
}

// ---------------------------------------------------------------- 3e batches

void DPWorld::build_detect() {
	if (m_sweep_.is_null()) {
		// Radar ground sweep: drawn before every other transparent (smoke, dust, rings), so the
		// generator's smoke drawn over it is never tinted by the wedge.
		m_sweep_ = overlay_mat(false);
		m_sweep_->set_render_priority(-8);
	}
	if (m_ring_.is_null()) {
		m_ring_ = overlay_mat(false);
		m_ring_->set_render_priority(2);
		m_glyph_ = overlay_mat(false);
		m_glyph_->set_render_priority(4);
		m_blast_ = overlay_mat(true);
		m_shadow_ = overlay_mat(false);
		m_shadow_->set_render_priority(1);
		m_dust_puff_ = make_mat(Color(1, 1, 1), 1.0f);
		m_dust_puff_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		m_dust_puff_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		m_dust_puff_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
		m_dust_puff_->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
		m_dust_puff_->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
		m_dust_puff_->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, make_puff_texture());
		m_dust_puff_->set_render_priority(3);
	}
	// Drones.
	drone_body_mm_.init(content_, make_drone_mesh(m_model_), false, true, 8, true, false);
	drone_rotor_mm_.init(content_, make_rotor_mesh(m_model_), false, false, 32, true, false);
	// Phase 4: props in flight are soft blur discs (55 rad/s blades strobed at any frame rate).
	if (m_drone_blur_.is_null() && rotor_shader_.is_valid()) {
		m_drone_blur_.instantiate();
		m_drone_blur_->set_shader(rotor_shader_);
		m_drone_blur_->set_shader_parameter("blades", 2.0f);
		m_drone_blur_->set_shader_parameter("hub", 0.15f);
		m_drone_blur_->set_shader_parameter("strength", 1.3f);
		m_drone_blur_->set_render_priority(7);
	}
	{
		Ref<PlaneMesh> pm;
		pm.instantiate();
		pm->set_size(Vector2(0.46f, 0.46f));
		pm->set_material(m_drone_blur_);
		drone_blur_mm_.init(content_, pm, false, false, 32, true, false);
	}
	drone_shadow_mm_.init(content_, make_blob_shadow_mesh(m_shadow_), true, false, 8, true, false);
	Ref<StandardMaterial3D> ir = make_mat(K_LED_ALERT, 1.0f);
	ir->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	drone_ir_mm_.init(content_, box(Vector3(0.09f, 0.07f, 0.09f), ir), false, false, 8, true, false);
	// Mines: soil patches only at close zoom (solid within ~40 m of the camera, gone by ~62 m; the
	// default view is ~75 m out). The minefield tool draws its own markers on every mine, so the
	// field reads when you work on it, not from across the map. Craters always show.
	mines_armed_mm_.init(content_, make_mine_patch_mesh(model_mat(62.0f, 40.0f)), false, false, 64, false, false);
	mines_spent_mm_.init(content_, make_crater_mesh(m_model_), false, false, 64, false, false);
	seen_mines_ = 0xFFFFFFFFu;
	// Contacts.
	// Thin rings (2.5 % of the radius: 0.12 m on a small group, 0.55 m on the biggest).
	contacts_mm_.init(content_, make_ring_mesh(0, 0.025f, m_ring_), true, false, 32, true, false);
	contacts_dash_mm_.init(content_, make_ring_mesh(18, 0.025f, m_ring_), true, false, 16, true, false);
	MeshBuilder badge;
	sector(badge, Vector3(), 0.0f, 1.0f, 0.0f, 2.0f * dp::PI, 18, Color(1, 1, 1));
	sector(badge, Vector3(0, 0.001f, 0), 0.86f, 1.0f, 0.0f, 2.0f * dp::PI, 18, Color(1, 1, 1));
	contact_badge_mm_.init(content_, badge.build(m_ring_), true, false, 16, true, false);
	for (int g = 0; g < CONTACT_GLYPHS; ++g) {
		contact_glyph_mm_[g].init(content_, make_glyph_mesh(g, m_glyph_), true, false, 8, true, false);
	}
	// Blasts: additive fireball, pooled dust puffs, one shared flash light.
	Ref<SphereMesh> ball;
	ball.instantiate();
	ball->set_radius(1.0f);
	ball->set_height(2.0f);
	ball->set_radial_segments(10);
	ball->set_rings(5);
	ball->set_material(m_blast_);
	blast_mm_.init(content_, ball, true, false, 8, true, false);
	dust_mm_.init(content_, make_puff_quad(m_dust_puff_), true, false, 32, true, false);
	blast_light_ = memnew(OmniLight3D);
	blast_light_->set_color(hex(0xFFB45A));
	blast_light_->set_param(Light3D::PARAM_RANGE, 16.0f);
	blast_light_->set_param(Light3D::PARAM_ENERGY, 0.0f);
	blast_light_->set_shadow(false);
	blast_light_->set_visible(false);
	content_->add_child(blast_light_);
	// Aerostat (hull dithers away when the camera is right next to it), blob shadow, strobe.
	aerostat_ = memnew(Node3D);
	aerostat_->set_visible(false);
	content_->add_child(aerostat_);
	aerostat_body_ = memnew(Node3D);
	aerostat_->add_child(aerostat_body_);
	aerostat_mat_ = shader_mat(AEROSTAT_SHADER);
	aerostat_tr_ = -1.0f;
	MeshInstance3D *hull = add_mesh(aerostat_body_, make_aerostat_mesh(aerostat_mat_), Vector3());
	aerostat_hull_ = hull;
	hull->set_name("AerostatHull");
	aerostat_fade_ = 0.0f;
	hull->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF); // blob shadow instead (readable, no shadow-map smear)
	aerostat_strobe_ = add_mesh(aerostat_body_, box(Vector3(0.3f, 0.2f, 0.3f), glow_mat(hex(0xFFFFFF), 6.0f)), Vector3(0, AEROSTAT_R * 0.98f, -2.0f));
	aerostat_strobe_->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	aerostat_shadow_ = add_mesh(content_, make_blob_shadow_mesh(m_shadow_), Vector3());
	aerostat_shadow_->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	aerostat_shadow_->set_visible(false);
}

void DPWorld::update_detect_visuals(float real_dt) {
	const float sim = real_dt * static_cast<float>(time_scale_);
	// Camera: screen-up on the ground (badges sit at the top of their ring) and the billboard basis.
	Basis cam_basis;
	Vector3 fwd(0, 0, -1);
	Camera3D *cam = nullptr;
	if (Viewport *vp = get_viewport()) {
		cam = vp->get_camera_3d();
		if (cam) {
			cam_basis = cam->get_global_transform().basis;
			Vector3 f = -cam_basis.get_column(2);
			f.y = 0.0f;
			if (f.length_squared() > 1e-4f) {
				fwd = f.normalized();
			}
		}
	}
	const float glyph_yaw = std::atan2(-fwd.x, -fwd.z);

	// ---- Drones: airframe (nose down while cruising), 4 rotors, IR light, ground shadow.
	int nd = 0, nir = 0;
	for (const dp::Structure &s : game_.structures) {
		if (s.kind == dp::Kind::DroneStation) {
			++nd;
			nir += s.drone.flying() ? 1 : 0;
		}
	}
	drone_spin_ = std::fmod(drone_spin_ + sim * 55.0f, 2.0f * dp::PI);
	if (nir > 0 && m_drone_blur_.is_valid()) {
		m_drone_blur_->set_shader_parameter("spin", std::fmod(anim_time_ * 1.7f, 2.0f * dp::PI));
	}
	float *pb = drone_body_mm_.begin(nd);
	float *pr = drone_rotor_mm_.begin(nd * 4);
	float *pbl = drone_blur_mm_.begin(nd * 4);
	float *ps = drone_shadow_mm_.begin(nd);
	float *pi = drone_ir_mm_.begin(nir);
	int k = 0, kir = 0;
	for (const dp::Structure &s : game_.structures) {
		if (s.kind != dp::Kind::DroneStation) {
			continue;
		}
		const dp::DroneState &d = s.drone;
		const bool fly = d.flying();
		const float g = ground(d.x, d.y);
		const float alt = d.z * DRONE_VIS_ALT;
		const float y = g + 0.17f + alt + (fly && alt > 0.5f ? 0.12f * std::sin(anim_time_ * 2.6f + k) : 0.0f);
		const Vector3 o(d.x, y, d.y);
		const bool cruising = fly && d.state != dp::DroneMode::OnStation && d.z > 6.0f;
		const Basis rot = Basis(UP, d.yaw) * Basis(Vector3(1, 0, 0), cruising ? -0.16f : 0.0f);
		put_basis(pb + k * drone_body_mm_.stride(), rot.scaled_local(Vector3(DRONE_SCALE, DRONE_SCALE, DRONE_SCALE)), o);
		for (int r = 0; r < 4; ++r) {
			const float sx = (r & 1) ? DRONE_MOTOR : -DRONE_MOTOR, sz = (r & 2) ? DRONE_MOTOR : -DRONE_MOTOR;
			const Vector3 at = o + rot.xform(Vector3(sx, DRONE_ROTOR_Y, sz) * DRONE_SCALE);
			const float spin = fly ? drone_spin_ * ((r == 0 || r == 3) ? 1.0f : -1.0f) + r : 0.6f * r + 0.4f;
			const float ps = fly ? 0.0f : DRONE_SCALE, bs = fly ? DRONE_SCALE : 0.0f; // blades parked, a blur disc in flight
			put_basis(pr + (k * 4 + r) * drone_rotor_mm_.stride(), (rot * Basis(UP, spin)).scaled_local(Vector3(ps, ps, ps)), at);
			put_basis(pbl + (k * 4 + r) * drone_blur_mm_.stride(), rot.scaled_local(Vector3(bs, bs, bs)), at + rot.xform(Vector3(0, 0.004f, 0)));
		}
		if (fly && kir < nir) {
			const bool on = std::fmod(anim_time_ + 0.37f * k, 1.0f) < 0.14f;
			const Vector3 at = o + rot.xform(Vector3(0, 0.27f, 0.12f) * DRONE_SCALE);
			put_yaw(pi + kir * drone_ir_mm_.stride(), d.yaw, on ? Vector3(1, 1, 1) : Vector3(0, 0, 0), at);
			++kir;
		}
		// Blob shadow: only when the sun's real shadow is weak (night, dusk). By day the drone casts
		// a real shadow and the blob made a second one.
		const float h01 = std::clamp(alt / 10.0f, 0.0f, 1.0f);
		const float blob = std::clamp((0.75f - daylight_) / 0.5f, 0.0f, 1.0f);
		float *q = ps + k * drone_shadow_mm_.stride();
		const float sr = 0.75f + 0.5f * h01;
		put_yaw(q, d.yaw, Vector3(sr, 1.0f, sr), Vector3(d.x, g + 0.06f + (fly ? 0.0f : 0.12f), d.y));
		put_color(q, Color(1.0f, 1.0f, 1.0f, fly ? (1.0f - 0.45f * h01) * blob : 0.0f));
		++k;
	}
	drone_ir_mm_.count = kir;
	drone_body_mm_.end();
	drone_rotor_mm_.end();
	drone_blur_mm_.end();
	drone_shadow_mm_.end();
	drone_ir_mm_.end();

	// ---- Mines: rebuilt when the minefield or the roads change. On and next to a road the flat
	// patch / crater sits on top of the ground (playtest 3f: half of it stuck through the
	// asphalt, and next to a road the soft edge hid half the patch): lifted to the highest ground
	// under its rim plus a small lift (the road is painted by the terrain shader now; the lift keeps
	// the patch clear of the slope). A patch counts as on a road when one is within a cell of its
	// cell; a crater's rim reaches into the neighbouring cells, so one more ring for craters.
	const uint32_t mines_sig = game_.mines_version() * 2654435761u ^ (game_.roads_version() + 1u) * 40503u;
	if (seen_mines_ != mines_sig) {
		seen_mines_ = mines_sig;
		const std::vector<uint8_t> &m = game_.mines();
		const std::vector<uint8_t> &rd = game_.roads();
		float *pa = mines_armed_mm_.begin(game_.mines_armed());
		float *pz = mines_spent_mm_.begin(game_.mines_spent());
		int ka = 0, kz = 0;
		const int w = game_.terrain.w, hgt = game_.terrain.h;
		auto paved = [&](int x, int y) {
			if (x < 0 || y < 0 || x >= w || y >= hgt) {
				return false;
			}
			const size_t j = static_cast<size_t>(y * w + x);
			return (j < rd.size() && rd[j] != 0) || game_.terrain.at(x, y) == dp::Terrain::Road;
		};
		auto skinned = [&](int x, int y, int reach) {
			for (int oy = -reach; oy <= reach; ++oy) {
				for (int ox = -reach; ox <= reach; ++ox) {
					if (paved(x + ox, y + oy)) {
						return true;
					}
				}
			}
			return false;
		};
		auto lift_at = [&](float x, float y, float r, bool on_road) {
			if (!on_road) {
				return 0.0f;
			}
			const float g0 = ground(x, y);
			float gmax = g0;
			for (int k = 0; k < 8; ++k) {
				const float a = static_cast<float>(k) * dp::PI * 0.25f;
				gmax = std::max(gmax, ground(x + std::cos(a) * r, y + std::sin(a) * r));
			}
			return gmax - g0 + 0.045f;
		};
		for (size_t i = 0; i < m.size(); ++i) {
			if (m[i] == 0) {
				continue;
			}
			const int cx = static_cast<int>(i) % w, cy = static_cast<int>(i) / w;
			const dp::Vec2 c = dp::cell_center(cx, cy);
			const uint32_t h = mix32(static_cast<uint32_t>(i) * 2654435761u + 7u);
			const float yaw = hash01(h) * 6.2832f;
			const float ox = (hash01(h + 1u) - 0.5f) * 0.6f, oz = (hash01(h + 2u) - 0.5f) * 0.6f;
			const float sc = 0.85f + 0.3f * hash01(h + 3u);
			if (m[i] == 1 && ka < game_.mines_armed()) {
				const float lift = lift_at(c.x + ox, c.y + oz, 0.45f * sc, skinned(cx, cy, 1));
				put_yaw(pa + ka * mines_armed_mm_.stride(), yaw, Vector3(sc, 1, sc), world_pos(c.x + ox, c.y + oz, lift));
				++ka;
			} else if (m[i] == 2 && kz < game_.mines_spent()) {
				const float lift = lift_at(c.x, c.y, 1.4f * sc, skinned(cx, cy, 2));
				put_yaw(pz + kz * mines_spent_mm_.stride(), yaw, Vector3(sc, 1, sc), world_pos(c.x, c.y, lift));
				++kz;
			}
		}
		mines_armed_mm_.count = ka;
		mines_spent_mm_.count = kz;
		mines_armed_mm_.end();
		mines_spent_mm_.end();
	}

	// ---- Contacts: live = thin Sodium ring (Flare for a roaming horde) + a faint expanding ping, a
	// dark badge with the source glyph at the top of the ring; last seen = dashed grey ring, fading.
	// Contacts in sight get no ring: the walkers themselves are on screen (playtest: 60+ wide rings
	// covered the fort in a big attack). Each ring floats just above the highest ground under it so
	// it never sinks into a hillside.
	const std::vector<dp::Contact> &cs = game_.contacts();
	// The core's verdict (at least half the group lit; never for last_seen).
	auto in_sight = [](const dp::Contact &c) { return c.in_sight; };
	int nlive = 0, nstale = 0, nglyph[CONTACT_GLYPHS] = { 0, 0, 0, 0 };
	for (const dp::Contact &c : cs) {
		if (in_sight(c)) {
			continue;
		}
		if (c.source == dp::ContactSource::LastSeen) {
			++nstale;
		} else {
			++nlive;
			++nglyph[std::min(static_cast<int>(c.source), CONTACT_GLYPHS - 1)];
		}
	}
	float *pc = contacts_mm_.begin(nlive * 2);
	float *pd = contacts_dash_mm_.begin(nstale);
	float *pbg = contact_badge_mm_.begin(nlive);
	float *pg[CONTACT_GLYPHS];
	int kg[CONTACT_GLYPHS] = { 0, 0, 0, 0 };
	for (int gi = 0; gi < CONTACT_GLYPHS; ++gi) {
		pg[gi] = contact_glyph_mm_[gi].begin(nglyph[gi]);
	}
	int kl = 0, ks = 0;
	for (const dp::Contact &c : cs) {
		if (in_sight(c)) {
			continue;
		}
		// Same radius as the HUD's hover ring (get_contacts radius_m).
		const float radius = dp::contact_radius(c.count);
		const bool stale = c.source == dp::ContactSource::LastSeen;
		const float life = c.source == dp::ContactSource::Radar ? dp::CONTACT_RADAR_LIFE : dp::CONTACT_LIFE;
		const float fade = std::clamp((life - c.age) / std::min(10.0f, life * 0.5f), 0.0f, 1.0f) * std::clamp(c.age / 0.4f + 0.2f, 0.0f, 1.0f);
		// Drape: the highest ground on the rim and halfway in (12 + 6 samples), plus a little.
		float gmax = ground(c.x, c.y);
		for (int i = 0; i < 12; ++i) {
			const float a = 2.0f * dp::PI * i / 12.0f, ca = std::cos(a), sa = std::sin(a);
			gmax = std::max(gmax, ground(c.x + ca * radius, c.y + sa * radius));
			if ((i & 1) == 0) {
				gmax = std::max(gmax, ground(c.x + ca * radius * 0.5f, c.y + sa * radius * 0.5f));
			}
		}
		const Vector3 centre(c.x, gmax + 0.3f, c.y);
		if (stale) {
			float *q = pd + ks * contacts_dash_mm_.stride();
			put_yaw(q, anim_time_ * 0.05f + static_cast<float>(c.id), Vector3(radius, 1.0f, radius), centre);
			Color col = K_LAST_SEEN;
			col.a = 0.45f * fade;
			put_color(q, col);
			++ks;
			continue;
		}
		const Color base = c.roaming ? K_ROAMING : K_CONTACT;
		const float pulse = 0.97f + 0.03f * std::sin(anim_time_ * 4.0f + static_cast<float>(c.id));
		float *q = pc + (kl * 2) * contacts_mm_.stride();
		put_yaw(q, 0.0f, Vector3(radius * pulse, 1.0f, radius * pulse), centre);
		put_color(q, Color(base.r, base.g, base.b, 0.6f * fade));
		const float ping = std::fmod(anim_time_ * 0.55f + static_cast<float>(c.id) * 0.37f, 1.0f);
		q = pc + (kl * 2 + 1) * contacts_mm_.stride();
		const float pr2 = radius * (0.4f + 0.6f * ping);
		put_yaw(q, 0.0f, Vector3(pr2, 1.0f, pr2), centre);
		put_color(q, Color(base.r, base.g, base.b, 0.18f * (1.0f - ping) * fade));
		// Badge at the ring's top (screen-up), clamped to a readable size.
		const float bs = 1.2f;
		const Vector3 at = centre + fwd * radius + Vector3(0, 0.02f, 0);
		q = pbg + kl * contact_badge_mm_.stride();
		put_yaw(q, 0.0f, Vector3(bs, 1.0f, bs), at);
		put_color(q, Color(K_BLACKOUT.r, K_BLACKOUT.g, K_BLACKOUT.b, 0.78f * fade));
		const int gi = std::min(static_cast<int>(c.source), CONTACT_GLYPHS - 1);
		q = pg[gi] + kg[gi] * contact_glyph_mm_[gi].stride();
		put_yaw(q, glyph_yaw, Vector3(bs * 0.72f, 1.0f, bs * 0.72f), at + Vector3(0, 0.03f, 0));
		put_color(q, Color(base.r, base.g, base.b, fade));
		++kg[gi];
		++kl;
	}
	contacts_mm_.end();
	contacts_dash_mm_.end();
	contact_badge_mm_.end();
	for (int gi = 0; gi < CONTACT_GLYPHS; ++gi) {
		contact_glyph_mm_[gi].end();
	}

	// ---- Blasts: quick additive fireball, one shared flash light, pooled dust puffs that rise,
	// spread and thin out. Per-blast variation from its position (the core reorders the list).
	const std::vector<dp::MineBlast> &bl = game_.mine_blasts();
	int nb = 0, nact = 0;
	float newest = 1e9f;
	const dp::MineBlast *nb_blast = nullptr;
	const bool fx_fireball = fx_.ready(); // FX: DPFx draws the fireball and flash light (dust stays here)
	for (const dp::MineBlast &b : bl) {
		nb += !fx_fireball && b.t < FLASH_LIFE ? 1 : 0;
		nact += b.t < DUST_LIFE ? 1 : 0;
		if (b.t < newest) {
			newest = b.t;
			nb_blast = &b;
		}
	}
	const int per = std::clamp(DUST_MAX / std::max(nact, 1), 2, DUST_PER_BLAST);
	const int np = std::min(nact * per, std::max(DUST_MAX, nact * 2));
	float *pf = blast_mm_.begin(nb);
	float *pp = dust_mm_.begin(np);
	int kf = 0, kp = 0;
	const Basis bill = cam_basis.orthonormalized();
	for (const dp::MineBlast &b : bl) {
		const uint32_t h = mix32(static_cast<uint32_t>(b.x * 13.0f) * 73856093u ^ static_cast<uint32_t>(b.y * 13.0f) * 19349663u);
		if (!fx_fireball && b.t < FLASH_LIFE) {
			const float f = b.t / FLASH_LIFE;
			float *q = pf + kf * blast_mm_.stride();
			const float r = 0.9f + 3.2f * std::sqrt(f);
			put_yaw(q, 0.0f, Vector3(r, r * 0.75f, r), world_pos(b.x, b.y, 0.4f + 1.2f * f));
			put_color(q, Color(1.0f, 0.72f - 0.35f * f, 0.3f - 0.2f * f, (1.0f - f) * (1.0f - f)));
			++kf;
		}
		if (b.t >= DUST_LIFE) {
			continue;
		}
		const float f = b.t / DUST_LIFE;
		const float e = 1.0f - (1.0f - f) * (1.0f - f);
		const float g = ground(b.x, b.y);
		for (int i = 0; i < per && kp < np; ++i) {
			const float a = hash01(h + static_cast<uint32_t>(i) * 31u) * 6.2832f;
			const float spread = (0.6f + 2.6f * hash01(h + static_cast<uint32_t>(i) * 31u + 1u)) * b.scale; // jet bombs: bigger
			const float rise = (0.8f + 2.8f * hash01(h + static_cast<uint32_t>(i) * 31u + 2u)) * std::sqrt(b.scale);
			const Vector3 at(b.x + std::cos(a) * spread * e, g + 0.6f + rise * e, b.y + std::sin(a) * spread * e);
			const float sz = (1.4f + 3.2f * e * (0.7f + 0.6f * hash01(h + static_cast<uint32_t>(i) * 31u + 3u))) * std::sqrt(b.scale);
			float *q = pp + kp * dust_mm_.stride();
			put_basis(q, bill.scaled_local(Vector3(sz, sz, sz)), at);
			const float shade = 0.85f + 0.3f * hash01(h + static_cast<uint32_t>(i) * 31u + 4u);
			put_color(q, Color(0.42f * shade, 0.38f * shade, 0.31f * shade, 0.6f * std::pow(1.0f - f, 1.5f) * std::min(1.0f, b.t / 0.08f)));
			++kp;
		}
	}
	blast_mm_.end();
	dust_mm_.end();
	const bool lit = !fx_fireball && nb_blast && newest < 0.4f;
	if (lit) {
		blast_light_->set_position(world_pos(nb_blast->x, nb_blast->y, 1.5f));
		blast_light_->set_param(Light3D::PARAM_ENERGY, 7.0f * (1.0f - newest / 0.4f));
	}
	if (blast_light_->is_visible() != lit) {
		blast_light_->set_visible(lit);
	}

	// ---- Aerostat: scaled up from the landing point while inflating, then rises (drawn altitude
	// compressed), slow bob and roll, blob shadow straight below, strobe on top.
	const dp::AerostatState &a = game_.aerostat();
	if (aerostat_->is_visible() != a.present) {
		aerostat_->set_visible(a.present);
		aerostat_shadow_->set_visible(a.present);
	}
	if (a.present) {
		const float g = ground(a.x, a.y);
		const float sc = a.state == 0 ? std::clamp(a.inflate, 0.04f, 1.0f) : 1.0f;
		const float alt = a.z * AEROSTAT_VIS_ALT;
		const float bob = alt > 2.0f ? 0.45f * std::sin(anim_time_ * 0.55f) : 0.0f;
		// Sitting on its gondola while inflating (hull radius + gondola drop), then the climb.
		const float y = g + (AEROSTAT_R + 1.25f) * sc + alt + bob;
		aerostat_->set_position(Vector3(a.x, y, a.y));
		aerostat_->set_rotation(Vector3(0.015f * std::sin(anim_time_ * 0.4f), a.yaw, 0.025f * std::sin(anim_time_ * 0.31f)));
		aerostat_body_->set_scale(Vector3(sc, sc, sc));
		const float h01 = std::clamp(alt / 25.0f, 0.0f, 1.0f);
		aerostat_shadow_->set_position(Vector3(a.x, g + 0.08f, a.y));
		aerostat_shadow_->set_scale(Vector3((AEROSTAT_R + 0.8f + 1.5f * h01) * sc, 1.0f, (13.0f + 2.0f * h01) * sc));
		aerostat_shadow_->set_rotation(Vector3(0, a.yaw, 0));
		// Fainter the higher it floats, and only a hint at night (no sun to cast it).
		aerostat_shadow_->set_transparency(game_.clock.is_night() ? 0.85f : 0.35f + 0.4f * h01);
		// See-through when it hangs over what you are looking at: the hull's screen footprint over
		// the screen centre (camera focus) or over the command post, or the camera close to it.
		// Smoothed so it eases in and out instead of popping.
		float want = 0.0f;
		if (cam && aerostat_hull_) {
			const Vector3 hp = aerostat_->get_global_position();
			const Vector3 cp = cam->get_global_position();
			if (!cam->is_position_behind(hp)) {
				const Vector2 vs = cam->get_viewport()->get_visible_rect().size;
				const Vector2 sp = cam->unproject_position(hp);
				const Vector3 right = cam_basis.get_column(0).normalized();
				const float r_px = std::max(8.0f, (cam->unproject_position(hp + right * (12.5f * sc)) - sp).length());
				const float soft = 0.18f * vs.y;
				auto cover = [&](const Vector2 &target) { return 1.0f - std::clamp((sp.distance_to(target) - r_px * 0.8f) / soft, 0.0f, 1.0f); };
				want = cover(vs * 0.5f);
				const dp::CellPos cpc = game_.command_post_cell();
				const dp::Vec2 cpw = dp::cell_center(cpc.x, cpc.y);
				const Vector3 base = world_pos(cpw.x + dp::CELL * 0.5f, cpw.y + dp::CELL * 0.5f, 0.0f);
				if (!cam->is_position_behind(base)) {
					want = std::max(want, cover(cam->unproject_position(base)));
				}
			}
			want = std::max(want, 1.0f - std::clamp((cp.distance_to(hp) - 22.0f) / 25.0f, 0.0f, 1.0f));
		}
		aerostat_fade_ += (want - aerostat_fade_) * std::min(1.0f, real_dt * 4.0f);
		const float tr = aerostat_fade_ < 0.02f ? 0.0f : 0.65f * aerostat_fade_;
		if (aerostat_mat_.is_valid() && std::fabs(aerostat_tr_ - tr) > 0.01f) {
			aerostat_tr_ = tr;
			aerostat_mat_->set_shader_parameter("fade", tr);
		}
		const bool strobe = std::fmod(anim_time_, 1.5f) < 0.09f && sc > 0.9f;
		if (aerostat_strobe_->is_visible() != strobe) {
			aerostat_strobe_->set_visible(strobe);
		}
	}
}

// ============================================================================ step 3f models
// Garage / heavy hangar buildings with roll-up doors and an apron floodlight, and the
// four vehicles. Vehicles are batched (MultiMesh per kind for hull / turret / gun, shared batches
// for wheels, tank tracks, crew, flashes, headlights, dust and impacts); per-instance custom data
// is only used for the track scroll phase and wreck flag (0..1, safe as half floats).

namespace {

const Color K_TYRE = hex(0x1D1E1C);
const Color K_TYRE_LT = hex(0x2A2B28);
const Color K_TRACK = hex(0x34322E);
const Color K_MUD = hex(0x4E4434);
// Lamp glass: alpha < 1 tells the vehicle shader it is a lamp (0.5 head, 0.25 tail, 0.75 marker).
const Color K_HEADLAMP = Color(0.6f, 0.59f, 0.54f, 0.5f);
const Color K_TAILLAMP = Color(0.42f, 0.1f, 0.08f, 0.25f);
const Color K_STENCIL = hex(0xC4BFAE); // faded off-white stencil paint (brand Bone, weathered)
const Color K_UNIFORM = hex(0x58603F);
const Color K_VEST = hex(0x474D36);
const Color K_HELMET = hex(0x414830);
const Color K_SKIN = hex(0x8E6F58);
const Color K_RIB = hex(0x59625F); // corrugated steel, darker rib
const Color K_ROOF = hex(0x434947);
const Color K_HANGAR = hex(0x58605A); // weathered arched steel
const Color K_DOOR = hex(0x7C8382);
const Color K_HEADLIGHT = hex(0xFFF1D6);

// Hull length / width per kind (metres), turret pivot (hull local), gun trunnion (turret local) and
// muzzle distance ahead of the trunnion. Pivot heights match vehicle_turret_height().
constexpr float VEH_LEN[dp::VEH_KINDS] = { 4.6f, 5.6f, 6.6f, 7.4f, 7.6f, 7.0f, 7.0f };
constexpr float VEH_WID[dp::VEH_KINDS] = { 2.0f, 2.4f, 2.8f, 3.5f, 2.7f, 2.4f, 2.4f };
constexpr float VEH_TURRET_Z[dp::VEH_KINDS] = { 0.15f, 0.2f, -0.3f, 0.35f, 1.75f, 0.95f, -0.6f };
constexpr float VEH_TRUNNION_Z[dp::VEH_KINDS] = { -0.05f, 0.0f, -0.6f, -1.0f, 1.0f, 0.0f, 0.0f };
constexpr float VEH_MUZZLE[dp::VEH_KINDS] = { 1.47f, 1.42f, 2.45f, 5.6f, 4.1f, 0.0f, 1.47f };
constexpr float VEH_PARK_ELEV = 0.1f; // tank gun elevation while parked in its bay (rad)
// Roll-up doors hang in front of the guide rails (door panel back face at -hz - 0.30, shell
// local); a parked vehicle keeps its muzzle BAY_DOOR_CLEAR ahead of the bay centre at most + hz.
constexpr float BAY_DOOR_Z = 0.34f;
constexpr float BAY_DOOR_CLEAR = 0.22f;
const Vector3 VEH_COAX(0.42f, -0.08f, -0.8f); // tank coax muzzle (gun local)
// Headlight lamps (hull local, +x side; mirrored).
const Vector3 VEH_LAMP[dp::VEH_KINDS] = { Vector3(0.72f, 1.0f, -2.34f), Vector3(0.75f, 1.3f, -2.86f), Vector3(1.05f, 1.5f, -2.98f), Vector3(1.45f, 1.26f, -2.99f),
	Vector3(0.95f, 0.92f, -3.76f), Vector3(0.85f, 0.9f, -3.42f), Vector3(0.85f, 0.9f, -3.42f) };
// Crew figure (turret local, waist at the hatch rim); kinds without a visible crew have y > 50.
const Vector3 VEH_CREW[dp::VEH_KINDS] = { Vector3(0.0f, -0.42f, 0.42f), Vector3(0, 99, 0), Vector3(-0.3f, 0.2f, 0.4f), Vector3(0.6f, 0.44f, 0.45f), Vector3(0, 99, 0), Vector3(0, 99, 0), Vector3(0, 99, 0) };

struct WheelSet {
	int axles;
	float z[6];
	float x, y, r, w;
};
const WheelSet VEH_WHEELS[dp::VEH_KINDS] = {
	{ 2, { -1.45f, 1.45f }, 0.86f, 0.45f, 0.45f, 0.34f },
	{ 2, { -1.75f, 1.6f }, 1.0f, 0.58f, 0.58f, 0.42f },
	{ 4, { -2.35f, -1.05f, 0.95f, 2.25f }, 1.18f, 0.55f, 0.55f, 0.4f },
	{ 6, { -2.45f, -1.47f, -0.49f, 0.49f, 1.47f, 2.45f }, 1.44f, 0.4f, 0.36f, 0.5f },
	{ 3, { -2.55f, 1.15f, 2.45f }, 1.12f, 0.56f, 0.56f, 0.42f },
	{ 3, { -2.4f, 1.2f, 2.42f }, 0.98f, 0.52f, 0.52f, 0.4f },
	{ 3, { -2.4f, 1.2f, 2.42f }, 0.98f, 0.52f, 0.52f, 0.4f },
};
constexpr float MARK_STEP = 2.4f; // m driven per tyre / track print segment (per side)
constexpr int VEH_WHEELS_MAX = 16; // tank: 6 road wheels + idler + sprocket per side
constexpr float TRACK_X = 1.44f, TRACK_W = 0.62f, TRACK_PITCH = 0.32f;
constexpr float BEAM_LEN = 16.0f, BEAM_DEG = 17.0f;
// Phase 4: mud line (m above the ground) for the paint shader, exhaust outlet and direction
// (hull local), rear tyre / track contact (z) for dust and prints, gun run-back (m).
constexpr float VEH_MUD[dp::VEH_KINDS] = { 0.95f, 1.25f, 1.15f, 1.05f, 1.15f, 1.1f, 1.1f };
const Vector3 VEH_EXHAUST[dp::VEH_KINDS] = { Vector3(0.7f, 0.42f, 2.35f), Vector3(1.0f, 2.78f, -1.95f), Vector3(1.45f, 1.55f, 1.9f), Vector3(1.05f, 1.25f, 3.64f),
	Vector3(1.0f, 2.6f, -1.55f), Vector3(-0.95f, 2.55f, -1.62f), Vector3(-0.95f, 2.55f, -1.62f) };
const Vector3 VEH_EXHAUST_DIR[dp::VEH_KINDS] = { Vector3(0.1f, 0.15f, 1.0f), Vector3(0.0f, 1.0f, 0.1f), Vector3(1.0f, 0.3f, 0.2f), Vector3(0.0f, 0.5f, 1.0f), Vector3(0.0f, 1.0f, 0.1f), Vector3(0.0f, 1.0f, 0.1f), Vector3(0.0f, 1.0f, 0.1f) };
constexpr float VEH_REAR[dp::VEH_KINDS] = { 1.45f, 1.6f, 2.25f, 3.0f, 2.45f, 2.42f, 2.42f };
constexpr float VEH_RECOIL[dp::VEH_KINDS] = { 0.04f, 0.04f, 0.12f, 0.5f, 0.0f, 0.0f, 0.04f };
constexpr float VEH_SUSP_TRAVEL = 0.16f;
constexpr int VEH_SPOTS_Q[4] = { 2, 3, 4, 6 }; // headlight spot lights per quality (nearest the camera)

Color mixc(const Color &a, const Color &b, float t) { return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f); }
const Color K_OLIVE_MUD = mixc(hex(0x4E5536), hex(0x4E4434), 0.55f);

// Track belt: scrolling link plates along UV.y (metres around the loop), guide horns and grousers,
// caked mud on the lower run; INSTANCE_CUSTOM.x scroll phase, .y wreck.
const char *TRACK_SHADER = R"(
shader_type spatial;
render_mode cull_disabled;
uniform vec4 col : source_color = vec4(0.2, 0.196, 0.18, 1.0);
uniform vec4 mud : source_color = vec4(0.3, 0.25, 0.19, 1.0);
uniform float pitch = 0.32;
varying float phase;
varying float wreck;
varying float low;
void vertex() {
	phase = INSTANCE_CUSTOM.x;
	wreck = INSTANCE_CUSTOM.y;
	low = 1.0 - smoothstep(0.15, 0.7, VERTEX.y);
}
void fragment() {
	float s = fract(UV.y / pitch - phase);
	float plate = smoothstep(0.0, 0.08, s) * (1.0 - smoothstep(0.82, 0.9, s));
	float grouser = smoothstep(0.3, 0.36, s) * (1.0 - smoothstep(0.5, 0.56, s));
	float horn = 1.0 - smoothstep(0.05, 0.09, abs(UV.x - 0.5));
	vec3 c = col.rgb * mix(0.45, 1.0, plate) * mix(1.0, 1.25, grouser);
	c *= mix(1.0, 0.65, horn);
	// Mud packed into the links (more on the lower run and towards the edges), worn shiny grousers.
	float m = clamp(low * 0.7 + 0.25 * abs(UV.x - 0.5) * 2.0, 0.0, 1.0) * (1.0 - grouser * 0.6);
	c = mix(c, mud.rgb, m * 0.75);
	c = mix(c, vec3(0.025, 0.024, 0.022), wreck * 0.75);
	ALBEDO = c;
	ROUGHNESS = mix(0.55, 0.95, m);
	METALLIC = mix(0.5, 0.0, m) * (1.0 - wreck);
	NORMAL_MAP = vec3(0.5, 0.5 + (grouser - plate * 0.3) * 0.35, 1.0);
}
)";

// Vehicle paint (phase 4): one opaque pass for hulls, turrets, guns and wheels. Vertex colours
// (sRGB palette) times the instance tone; model-space grime so dirt sticks to the vehicle:
// mud splashed up from the ground to about the wheel arches, dust settled on upward faces, chipped
// paint showing worn metal, faint vertical streaks. Lamps are vertex colours with alpha < 1
// (0.5 headlamp, 0.25 tail lamp, 0.75 amber marker): they glow when INSTANCE_CUSTOM.x (lights on).
// INSTANCE_CUSTOM: x lights 0/1 + 2 when the engine runs (thermal view: warm hull), y wreck 0/1, z model origin height above the ground (m),
// w mud line (m above the ground).
const char *VEHICLE_SHADER = R"(
shader_type spatial;
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
#ifdef STATIC_MODEL
uniform vec4 static_custom = vec4(0.0, 0.0, 0.0, 0.0);
#endif
global uniform float dp_thermal; // gunner thermal view: running vehicles warm
varying vec3 v_lp;
varying vec3 v_ln;
varying vec4 v_c;
varying float v_lamp;
vec3 to_lin(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
float tri(vec3 p, vec3 n, int ch) {
	vec3 w = abs(n);
	w /= (w.x + w.y + w.z + 1e-4);
	vec4 a = texture(noise_tex, p.zy), b = texture(noise_tex, p.xz), c = texture(noise_tex, p.xy);
	return ch == 0 ? a.r * w.x + b.r * w.y + c.r * w.z : a.g * w.x + b.g * w.y + c.g * w.z;
}
void vertex() {
	v_lp = VERTEX;
	v_ln = NORMAL;
#ifdef STATIC_MODEL
	v_c = static_custom; // single meshes (helicopters): no per-instance data
#else
	v_c = INSTANCE_CUSTOM;
#endif
	v_lamp = COLOR.a;
}
void fragment() {
	vec3 base = to_lin(COLOR.rgb);
	float hy = v_lp.y + v_c.z;
	// Noise tile: 8 base cycles per UV unit (fbm, 5 octaves); scales here are per metre.
	float n = tri(v_lp * 0.07, v_ln, 0);
	float n2 = tri(v_lp * 0.3, v_ln, 1);
	float n3 = tri(v_lp * 0.85 + vec3(3.1, 1.7, 0.4), v_ln, 1);
	// Mud: thick at the bottom, splashed upward with a ragged noisy line.
	float line = v_c.w * (0.75 + 0.5 * n) + (n2 - 0.5) * 0.35;
	float mud = (1.0 - smoothstep(line - 0.25, line + 0.12, hy)) * 0.92;
	mud = max(mud, (1.0 - smoothstep(0.0, 0.5, hy)) * 0.95);
	// Dust settled on top faces; streaks running down the sides.
	float up = smoothstep(0.55, 0.95, v_ln.y);
	float dust = up * smoothstep(0.35, 0.85, n * 0.75 + n2 * 0.35) * 0.28;
	float streak = (1.0 - abs(v_ln.y)) * smoothstep(0.55, 0.8, texture(noise_tex, vec2((v_lp.x + v_lp.z) * 0.9, v_lp.y * 0.03)).g) * 0.18;
	// Chipped paint: small worn spots, more on upper edges where crews climb.
	float chip = smoothstep(0.85, 0.9, n3 + 0.12 * n2 + 0.05 * up) * (1.0 - mud);
	vec3 c = base;
	c *= 1.0 - streak;
	c = mix(c, to_lin(vec3(0.6, 0.55, 0.44)), dust);
	c = mix(c, mix(base * 0.8, to_lin(vec3(0.3, 0.3, 0.29)), 0.6), chip * 0.6);
	vec3 mudc = mix(to_lin(vec3(0.3, 0.25, 0.18)), to_lin(vec3(0.2, 0.16, 0.12)), smoothstep(0.3, 0.8, n2));
	c = mix(c, mudc, mud);
	// Wreck: burnt paint, soot over everything, some bare scorched metal.
	float burnt = v_c.y * (0.75 + 0.25 * n);
	c = mix(c, mix(vec3(0.012, 0.011, 0.01), vec3(0.06, 0.035, 0.02), smoothstep(0.55, 0.8, n2)), burnt);
	float rough = mix(0.78, 0.55, chip) + mud * 0.15;
	float metal = chip * 0.55;
	vec3 em = vec3(0.0);
	if (v_lamp < 0.95) {
		// Lamps: glass when off, glowing when on (head white, tail red, marker amber).
		float on = mod(v_c.x, 2.0) * (1.0 - v_c.y);
		vec3 lc = v_lamp > 0.6 ? vec3(1.0, 0.55, 0.12) : (v_lamp > 0.35 ? vec3(1.0, 0.93, 0.8) : vec3(1.0, 0.08, 0.04));
		float e = v_lamp > 0.6 ? 2.0 : (v_lamp > 0.35 ? 9.0 : 3.5);
		c = mix(base, base * 0.6, mud * 0.5);
		em = lc * e * on;
		rough = 0.15;
		metal = 0.0;
	}
	// Thermal: a running engine warms the hull, most at the bottom (engine, wheels, exhaust).
	float warm = step(1.5, v_c.x) * (1.0 - v_c.y) * (0.35 + 0.65 * (1.0 - smoothstep(0.4, 1.8, hy)));
	ALBEDO = c;
	ROUGHNESS = clamp(rough, 0.1, 1.0);
	METALLIC = metal;
	EMISSION = mix(em, vec3(1.6 * warm), dp_thermal);
}
)";

// Prism along a -> b with an n-gon section (radius r), side faces plus both caps.
void cyl(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r, int n, const Color &col, bool caps = true, const Color *alt = nullptr) {
	const Vector3 d = (b - a).normalized();
	Vector3 u = d.cross(Vector3(0, 1, 0));
	if (u.length_squared() < 1e-4f) {
		u = d.cross(Vector3(1, 0, 0));
	}
	u = u.normalized();
	const Vector3 w = d.cross(u).normalized();
	const Vector3 mid = (a + b) * 0.5f;
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const Vector3 o0 = (u * std::cos(a0) + w * std::sin(a0)) * r, o1 = (u * std::cos(a1) + w * std::sin(a1)) * r;
		const Color &c = (alt && (i & 1)) ? *alt : col;
		mb.quad(a + o0, b + o0, b + o1, a + o1, mid, c, Vector2());
		if (caps) {
			mb.tri(a, a + o0, a + o1, mid, col, Vector2());
			mb.tri(b, b + o1, b + o0, mid, col, Vector2());
		}
	}
}

// Ring-shaped prism (hatch rims, ring mounts) around c on the XZ plane, height h.
void annulus(MeshBuilder &mb, const Vector3 &c, float r0, float r1, float h, int n, const Color &col) {
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n;
		const Vector3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
		const Vector3 k[8] = { c + d0 * r0, c + d0 * r1, c + d1 * r1, c + d1 * r0, c + d0 * r0 + Vector3(0, h, 0), c + d0 * r1 + Vector3(0, h, 0),
			c + d1 * r1 + Vector3(0, h, 0), c + d1 * r0 + Vector3(0, h, 0) };
		mb.hex(k, col, Vector2(), true);
	}
}

// Hexahedron from a bottom and a top quad (same winding).
void hexk(MeshBuilder &mb, const Vector3 &b0, const Vector3 &b1, const Vector3 &b2, const Vector3 &b3, const Vector3 &t0, const Vector3 &t1, const Vector3 &t2,
		const Vector3 &t3, const Color &col, bool bottom = false) {
	const Vector3 k[8] = { b0, b1, b2, b3, t0, t1, t2, t3 };
	mb.hex(k, col, Vector2(), !bottom);
}

// Symmetric hexahedron: bottom at y0 (half width xb, z from zb0 to zb1), top at y1 (xt, zt0..zt1).
void slab(MeshBuilder &mb, float y0, float xb, float zb0, float zb1, float y1, float xt, float zt0, float zt1, const Color &col, bool bottom = false) {
	hexk(mb, Vector3(-xb, y0, zb0), Vector3(xb, y0, zb0), Vector3(xb, y0, zb1), Vector3(-xb, y0, zb1), Vector3(-xt, y1, zt0), Vector3(xt, y1, zt0),
			Vector3(xt, y1, zt1), Vector3(-xt, y1, zt1), col, bottom);
}

// Both sides: box mirrored in x (lo.x, hi.x > 0 give the +x copy).
void mbox(MeshBuilder &mb, const Vector3 &lo, const Vector3 &hi, const Color &c) {
	abox(mb, lo, hi, c);
	abox(mb, Vector3(-hi.x, lo.y, lo.z), Vector3(-lo.x, hi.y, hi.z), c);
}

// Wheel: unit radius, unit width along X (centred). Tyre with chunky alternating lugs and a bulged
// sidewall, a dished steel rim with a bead ring, hub and lug nuts on the outer face (both sides,
// the batch mirrors nothing). ~300 triangles.
Ref<ArrayMesh> make_wheel_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const int n = 16;
	const Color tread = K_TYRE, tread_lt = K_TYRE_LT, side = hex(0x232421), rim = K_OLIVE_DK, rim_lt = vary(K_OLIVE, 77u, 0.03f);
	for (int i = 0; i < n; ++i) {
		const float a0 = 2.0f * dp::PI * i / n, a1 = 2.0f * dp::PI * (i + 1) / n, am = 0.5f * (a0 + a1);
		const Vector3 d0(0, std::cos(a0), std::sin(a0)), d1(0, std::cos(a1), std::sin(a1));
		// Tread band: lug (r 1.0) on even, groove (0.93) on odd, offset per half (chevron look).
		for (int h = 0; h < 2; ++h) {
			const float x0 = h ? 0.0f : -0.46f, x1 = h ? 0.46f : 0.0f;
			const bool lug = ((i + h) & 1) == 0;
			const float r = lug ? 1.0f : 0.93f;
			mb.quad(Vector3(x0, 0, 0) + d0 * r, Vector3(x1, 0, 0) + d0 * r, Vector3(x1, 0, 0) + d1 * r, Vector3(x0, 0, 0) + d1 * r, Vector3(0.5f * (x0 + x1), 0, 0),
					lug ? tread : tread_lt, Vector2());
			if (lug) { // lug walls
				for (int e = 0; e < 2; ++e) {
					const Vector3 &dd = e ? d1 : d0;
					mb.quad(Vector3(x0, 0, 0) + dd * 0.93f, Vector3(x1, 0, 0) + dd * 0.93f, Vector3(x1, 0, 0) + dd * 1.0f, Vector3(x0, 0, 0) + dd * 1.0f,
							Vector3(0.5f * (x0 + x1), 0, 0) + Vector3(0, std::cos(am), std::sin(am)) * 0.96f, tread, Vector2());
				}
			}
		}
		for (int sd = -1; sd <= 1; sd += 2) {
			const float x = 0.46f * sd, xs = 0.5f * sd, xr = 0.44f * sd, xh = 0.52f * sd;
			const Vector3 c(xh, 0, 0);
			// Shoulder and bulged sidewall down to the rim bead.
			mb.quad(Vector3(x, 0, 0) + d0 * 0.96f, Vector3(xs, 0, 0) + d0 * 0.84f, Vector3(xs, 0, 0) + d1 * 0.84f, Vector3(x, 0, 0) + d1 * 0.96f, Vector3(0, 0, 0), side,
					Vector2());
			mb.quad(Vector3(xs, 0, 0) + d0 * 0.84f, Vector3(x, 0, 0) + d0 * 0.64f, Vector3(x, 0, 0) + d1 * 0.64f, Vector3(xs, 0, 0) + d1 * 0.84f, Vector3(0, 0, 0), side,
					Vector2());
			// Rim: bead ring, dish down into the wheel, flat centre disc.
			mb.quad(Vector3(x, 0, 0) + d0 * 0.64f, Vector3(xr, 0, 0) + d0 * 0.6f, Vector3(xr, 0, 0) + d1 * 0.6f, Vector3(x, 0, 0) + d1 * 0.64f, Vector3(0, 0, 0), rim_lt,
					Vector2());
			mb.quad(Vector3(xr, 0, 0) + d0 * 0.6f, Vector3(0.3f * sd, 0, 0) + d0 * 0.42f, Vector3(0.3f * sd, 0, 0) + d1 * 0.42f, Vector3(xr, 0, 0) + d1 * 0.6f,
					Vector3(0, 0, 0), rim, Vector2());
			mb.tri(Vector3(0.3f * sd, 0, 0) + d0 * 0.42f, Vector3(0.3f * sd, 0, 0), Vector3(0.3f * sd, 0, 0) + d1 * 0.42f, Vector3(0, 0, 0), (i & 1) ? rim : rim_lt,
					Vector2());
		}
	}
	for (int sd = -1; sd <= 1; sd += 2) {
		const float x = 0.3f * sd;
		cyl(mb, Vector3(x, 0, 0), Vector3(x + sd * 0.1f, 0, 0), 0.17f, 8, K_STEEL); // hub
		cyl(mb, Vector3(x + sd * 0.1f, 0, 0), Vector3(x + sd * 0.14f, 0, 0), 0.08f, 6, K_DARK);
		for (int l = 0; l < 8; ++l) { // lug nuts show the spin
			const float a = 2.0f * dp::PI * l / 8.0f;
			const Vector3 c(x + sd * 0.03f, std::cos(a) * 0.27f, std::sin(a) * 0.27f);
			abox(mb, c - Vector3(0.03f, 0.035f, 0.035f), c + Vector3(0.03f, 0.035f, 0.035f), K_DARK);
		}
	}
	return mb.build(mat);
}

// Tank track belts (both sides): UV.x across the belt, UV.y metres along the loop (bottom run
// front -> back, up the rear, top run back -> front, down the front).
Ref<ArrayMesh> make_track_mesh(const Ref<Material> &mat) {
	static const float P[][2] = { { -2.95f, 0.02f }, { 2.95f, 0.02f }, { 3.42f, 0.3f }, { 3.52f, 0.68f }, { 3.22f, 0.95f }, { -3.25f, 0.95f },
		{ -3.66f, 0.78f }, { -3.5f, 0.32f } };
	const int np = 8;
	PackedVector3Array v, nrm;
	PackedVector2Array uv;
	auto push = [&](const Vector3 &p, const Vector3 &n, const Vector2 &t) {
		v.push_back(p);
		nrm.push_back(n);
		uv.push_back(t);
	};
	for (int sd = -1; sd <= 1; sd += 2) {
		const float x0 = sd * TRACK_X - TRACK_W * 0.5f, x1 = sd * TRACK_X + TRACK_W * 0.5f;
		float along = 0.0f;
		for (int i = 0; i < np; ++i) {
			const float *a = P[i], *b = P[(i + 1) % np];
			const float dz = b[0] - a[0], dy = b[1] - a[1];
			const float len = std::sqrt(dz * dz + dy * dy);
			const Vector3 n2 = Vector3(0, -dz, dy).normalized(); // outward for this loop direction
			const Vector3 A0(x0, a[1], a[0]), A1(x1, a[1], a[0]), B0(x0, b[1], b[0]), B1(x1, b[1], b[0]);
			push(A0, n2, Vector2(0, along));
			push(A1, n2, Vector2(1, along));
			push(B1, n2, Vector2(1, along + len));
			push(A0, n2, Vector2(0, along));
			push(B1, n2, Vector2(1, along + len));
			push(B0, n2, Vector2(0, along + len));
			// Outer edge face (belt thickness 0.1 m) so the track reads from the side.
			const float xe = sd > 0 ? x1 : x0;
			const Vector3 e = Vector3(static_cast<float>(sd), 0, 0);
			const Vector3 ia = Vector3(xe, a[1], a[0]) - n2 * 0.1f, ib = Vector3(xe, b[1], b[0]) - n2 * 0.1f;
			push(Vector3(xe, a[1], a[0]), e, Vector2(0.02f, along));
			push(Vector3(xe, b[1], b[0]), e, Vector2(0.02f, along + len));
			push(ib, e, Vector2(0.02f, along + len));
			push(Vector3(xe, a[1], a[0]), e, Vector2(0.02f, along));
			push(ib, e, Vector2(0.02f, along + len));
			push(ia, e, Vector2(0.02f, along));
			along += len;
		}
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = v;
	arrays[Mesh::ARRAY_NORMAL] = nrm;
	arrays[Mesh::ARRAY_TEX_UV] = uv;
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	m->surface_set_material(0, mat);
	return m;
}

// Crew figure from the waist up (origin at the hatch rim, facing -Z, hands forward on the gun / rim).
Ref<ArrayMesh> make_crew_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	mb.block(Vector3(0, -0.3f, 0), Vector2(0.19f, 0.12f), Vector2(0.22f, 0.13f), 0.55f, Vector3(0, 0, -0.03f), K_UNIFORM, Vector2());
	mb.block(Vector3(0, -0.05f, -0.02f), Vector2(0.23f, 0.15f), Vector2(0.24f, 0.15f), 0.3f, Vector3(), K_VEST, Vector2()); // vest
	mb.limb(Vector3(-0.24f, 0.2f, -0.02f), Vector3(-0.17f, 0.05f, -0.36f), 0.055f, 0.045f, K_UNIFORM, Vector2());
	mb.limb(Vector3(0.24f, 0.2f, -0.02f), Vector3(0.17f, 0.05f, -0.36f), 0.055f, 0.045f, K_UNIFORM, Vector2());
	abox(mb, Vector3(-0.05f, 0.25f, -0.07f), Vector3(0.05f, 0.31f, 0.04f), K_SKIN); // neck
	mb.block(Vector3(0, 0.3f, -0.03f), Vector2(0.09f, 0.1f), Vector2(0.085f, 0.095f), 0.19f, Vector3(), K_SKIN, Vector2(), false);
	mb.block(Vector3(0, 0.42f, -0.02f), Vector2(0.135f, 0.15f), Vector2(0.09f, 0.1f), 0.14f, Vector3(), K_HELMET, Vector2(), false);
	return mb.build(mat);
}

// ---- Phase 4 detail kit (all into the hull / turret MeshBuilder: no extra draws).

// Jerrycan standing on `b` (bottom centre); `along_x`: the narrow side faces X (stands in a row along Z).
void jerrycan(MeshBuilder &mb, const Vector3 &b, bool along_x, const Color &col) {
	const float hw = along_x ? 0.085f : 0.17f, hd = along_x ? 0.17f : 0.085f;
	abox(mb, b + Vector3(-hw, 0, -hd), b + Vector3(hw, 0.44f, hd), col);
	// Pressed X ridges on the broad faces and the three-bar handle on top.
	const Color r = vary(col, 911u, 0.08f) * 0.86f;
	if (along_x) {
		abox(mb, b + Vector3(-hw - 0.012f, 0.08f, -0.012f), b + Vector3(hw + 0.012f, 0.36f, 0.012f), r);
		abox(mb, b + Vector3(-hw - 0.012f, 0.21f, -hd + 0.03f), b + Vector3(hw + 0.012f, 0.235f, hd - 0.03f), r);
		for (int i = -1; i <= 1; ++i) {
			abox(mb, b + Vector3(-0.02f, 0.44f, i * 0.06f - 0.012f), b + Vector3(0.02f, 0.5f, i * 0.06f + 0.012f), K_DARK);
		}
	} else {
		abox(mb, b + Vector3(-0.012f, 0.08f, -hd - 0.012f), b + Vector3(0.012f, 0.36f, hd + 0.012f), r);
		abox(mb, b + Vector3(-hw + 0.03f, 0.21f, -hd - 0.012f), b + Vector3(hw - 0.03f, 0.235f, hd + 0.012f), r);
		for (int i = -1; i <= 1; ++i) {
			abox(mb, b + Vector3(i * 0.06f - 0.012f, 0.44f, -0.02f), b + Vector3(i * 0.06f + 0.012f, 0.5f, 0.02f), K_DARK);
		}
	}
	abox(mb, b + Vector3(-0.025f, 0.44f, -0.025f) + Vector3(hw * 0.5f, 0, hd * 0.5f), b + Vector3(0.025f, 0.52f, 0.025f) + Vector3(hw * 0.5f, 0, hd * 0.5f), K_DARK);
}

// Flat panel (single quad) on a surface: centre c, half extents along `r` and `u`, facing `nrm`.
void panel(MeshBuilder &mb, const Vector3 &c, const Vector3 &r, const Vector3 &u, const Vector3 &nrm, const Color &col) {
	const Vector3 o = c + nrm * 0.006f;
	mb.quad(o - r - u, o + r - u, o + r + u, o - r + u, o - nrm, col, Vector2());
}

// Stencilled unit code (small, faded): `chars` blocky glyphs made of 7-segment bars, picked by seed.
// o = lower left corner on the surface, r / u unit axes along the surface, h = glyph height.
void stencil(MeshBuilder &mb, const Vector3 &o, const Vector3 &r, const Vector3 &u, const Vector3 &nrm, float h, int chars, uint32_t seed) {
	static const uint8_t GLYPH[12] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F, 0x77, 0x39 }; // 0-9, A, C
	const float w = h * 0.55f, t = h * 0.13f, step = w + h * 0.3f;
	const Color col = vary(K_STENCIL, seed, 0.05f);
	for (int j = 0; j < chars; ++j) {
		const uint8_t g = GLYPH[mix32(seed + 31u * static_cast<uint32_t>(j)) % 12u];
		const Vector3 b = o + r * (j * step);
		// Segments a..g: top, upper right, lower right, bottom, lower left, upper left, middle.
		const struct {
			float x0, y0, x1, y1;
		} seg[7] = { { 0, h - t, w, h }, { w - t, h * 0.5f, w, h }, { w - t, 0, w, h * 0.5f }, { 0, 0, w, t }, { 0, 0, t, h * 0.5f }, { 0, h * 0.5f, t, h },
			{ 0, h * 0.5f - t * 0.5f, w, h * 0.5f + t * 0.5f } };
		for (int k = 0; k < 7; ++k) {
			if (g & (1u << k)) {
				// Stencil bridges: leave a small gap in the long bars.
				const Vector3 c = b + r * (0.5f * (seg[k].x0 + seg[k].x1)) + u * (0.5f * (seg[k].y0 + seg[k].y1));
				panel(mb, c, r * (0.5f * (seg[k].x1 - seg[k].x0)), u * (0.5f * (seg[k].y1 - seg[k].y0)), nrm, col);
			}
		}
	}
}

// Same, centred on c (r must be the viewer's right on that face: -Z on +X sides, +X on the rear).
void stencil_c(MeshBuilder &mb, const Vector3 &c, const Vector3 &r, const Vector3 &u, const Vector3 &nrm, float h, int chars, uint32_t seed) {
	const float len = chars * (h * 0.85f) - h * 0.3f;
	stencil(mb, c - r * (0.5f * len) - u * (0.5f * h), r, u, nrm, h, chars, seed);
}

// Small square marker in brand Sodium (convoy / recognition accent), with a dark border.
void sodium_mark(MeshBuilder &mb, const Vector3 &c, const Vector3 &r, const Vector3 &u, const Vector3 &nrm, float hs) {
	panel(mb, c, r * (hs * 1.25f), u * (hs * 1.25f), nrm, K_DARK);
	panel(mb, c + nrm * 0.003f, r * hs, u * hs, nrm, K_SODIUM_MARK);
}

// Coiled tow cable lying on a deck (two loops of tube).
void tow_cable(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r, const Color &col) {
	const Vector3 d = b - a;
	tube(mb, a, b, r, col);
	tube(mb, a + Vector3(0, r * 2.2f, 0), b + Vector3(0, r * 2.2f, 0) - d * 0.06f, r, vary(col, 5u, 0.05f));
	abox(mb, b - Vector3(0.05f, 0.02f, 0.05f), b + Vector3(0.05f, 0.1f, 0.05f), K_STEEL); // shackle
}

// Hull details per kind (lamps, stowage, markings); appended to make_vehicle_body.
void vehicle_details(int k, MeshBuilder &mb) {
	const Vector3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
	const uint32_t seed = 4021u * static_cast<uint32_t>(k + 3);
	switch (k) {
		case 0: { // light tactical 4x4
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				// Door seams, handles, side step, light guard, tail lamp.
				abox(mb, Vector3(s * 0.97f - 0.012f, 1.0f, -0.48f), Vector3(s * 0.97f + 0.012f, 1.82f, -0.45f), K_DARK);
				abox(mb, Vector3(s * 0.96f - 0.012f, 1.0f, 0.36f), Vector3(s * 0.96f + 0.012f, 1.8f, 0.39f), K_DARK);
				abox(mb, Vector3(s * 0.99f - 0.02f, 1.3f, -0.36f), Vector3(s * 0.99f + 0.02f, 1.34f, -0.22f), K_DARK);
				abox(mb, Vector3(s * 0.85f, 0.5f, -0.95f), Vector3(s * 1.05f, 0.56f, 0.7f), K_STEEL);
				for (int b = 0; b < 3; ++b) {
					abox(mb, Vector3(s * 0.6f + s * b * 0.1f, 0.88f, -2.36f), Vector3(s * 0.62f + s * b * 0.1f, 1.1f, -2.34f), K_DARK);
				}
				abox(mb, Vector3(s * 0.88f - 0.08f, 1.0f, 2.25f), Vector3(s * 0.88f + 0.08f, 1.12f, 2.28f), K_TAILLAMP);
				// Jerrycans in brackets on the outside of the bed.
				for (int j = 0; j < 2; ++j) {
					jerrycan(mb, Vector3(s * 1.05f, 0.98f, 1.35f + j * 0.38f), true, vary(K_OLIVE_DK, seed + j + 7u * sd, 0.06f));
					abox(mb, Vector3(s * 0.96f, 0.98f, 1.15f + j * 0.38f), Vector3(s * 1.15f, 1.02f, 1.55f + j * 0.38f), K_DARK);
				}
				stencil_c(mb, Vector3(s * 0.985f, 1.12f, -0.62f), Z * -s, Y, X * s, 0.13f, 4, seed + 11u);
			}
			// Winch on the bumper, tow eyes, hood vent, a rolled tarp in the bed, recognition mark.
			abox(mb, Vector3(-0.35f, 0.5f, -2.56f), Vector3(0.35f, 0.72f, -2.42f), K_DARK);
			abox(mb, Vector3(-0.22f, 1.25f, -1.95f), Vector3(0.22f, 1.28f, -1.6f), K_DARK);
			cyl(mb, Vector3(-0.7f, 1.12f, 0.95f), Vector3(0.7f, 1.12f, 0.95f), 0.12f, 6, hex(0x5B5A44));
			stencil_c(mb, Vector3(0.0f, 1.257f, -1.62f), X, -Z, Y, 0.16f, 3, seed + 3u);
			sodium_mark(mb, Vector3(-0.62f, 1.25f, 2.256f), X * -1.0f, Y, Z, 0.055f);
			cyl(mb, Vector3(0.8f, 1.9f, 0.75f), Vector3(0.8f, 1.98f, 0.76f), 0.04f, 6, K_DARK); // antenna base
			break;
		}
		case 1: { // MRAP
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				for (float z : { -1.95f, -0.15f, 1.0f }) { // door seams
					abox(mb, Vector3(s * 1.165f - 0.012f, 1.5f, z), Vector3(s * 1.165f + 0.012f, 2.5f, z + 0.03f), K_DARK);
				}
				abox(mb, Vector3(s * 1.17f - 0.02f, 1.95f, -1.15f), Vector3(s * 1.17f + 0.03f, 2.0f, -0.95f), K_DARK);
				abox(mb, Vector3(s * 0.8f - 0.09f, 1.32f, 2.78f), Vector3(s * 0.8f + 0.09f, 1.46f, 2.81f), K_TAILLAMP);
				abox(mb, Vector3(s * 1.05f, 2.25f, -2.25f), Vector3(s * 1.4f, 2.29f, -2.2f), K_DARK); // mirror arm
				abox(mb, Vector3(s * 1.36f, 2.05f, -2.27f), Vector3(s * 1.44f, 2.38f, -2.18f), K_DARK);
				stencil_c(mb, Vector3(s * 1.175f, 1.7f, -1.05f), Z * -s, Y, X * s, 0.15f, 4, seed + 17u);
			}
			// Spare wheel on the rear door, jerrycan rack, ladder, light bar.
			cyl(mb, Vector3(0.0f, 1.95f, 2.78f), Vector3(0.0f, 1.95f, 3.06f), 0.5f, 12, K_TYRE);
			cyl(mb, Vector3(0.0f, 1.95f, 3.05f), Vector3(0.0f, 1.95f, 3.09f), 0.3f, 8, K_OLIVE_DK);
			for (int j = 0; j < 2; ++j) {
				jerrycan(mb, Vector3(-0.95f + j * 0.36f, 1.27f, 2.97f), false, vary(K_OLIVE_DK, seed + 30u + j, 0.06f));
			}
			abox(mb, Vector3(-1.15f, 1.25f, 2.78f), Vector3(-0.55f, 1.28f, 3.15f), K_STEEL);
			for (int r = 0; r < 4; ++r) {
				abox(mb, Vector3(0.65f, 1.4f + r * 0.28f, 2.8f), Vector3(1.0f, 1.43f + r * 0.28f, 2.86f), K_STEEL);
			}
			tube(mb, Vector3(0.66f, 1.35f, 2.83f), Vector3(0.66f, 2.6f, 2.83f), 0.02f, K_STEEL);
			tube(mb, Vector3(0.99f, 1.35f, 2.83f), Vector3(0.99f, 2.6f, 2.83f), 0.02f, K_STEEL);
			sodium_mark(mb, Vector3(-0.85f, 2.3f, 2.786f), X * -1.0f, Y, Z, 0.06f);
			stencil_c(mb, Vector3(0.0f, 2.606f, -1.55f), X, -Z, Y, 0.2f, 3, seed + 5u);
			break;
		}
		case 2: { // 8x8 APC
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				abox(mb, Vector3(s * 1.1f - 0.1f, 1.7f, 3.3f), Vector3(s * 1.1f + 0.1f, 1.86f, 3.34f), K_TAILLAMP);
				stencil_c(mb, Vector3(s * 1.505f, 1.39f, 0.9f), Z * -s, Y, X * s, 0.16f, 4, seed + 23u);
				// Tow cable along the upper side, periscope blocks.
				tow_cable(mb, Vector3(s * 1.2f, 2.14f, -1.6f), Vector3(s * 1.2f, 2.14f, 2.6f), 0.035f, hex(0x2B2A27));
				for (int j = 0; j < 3; ++j) {
					abox(mb, Vector3(s * 1.0f - 0.08f, 2.1f, 0.9f + j * 0.35f), Vector3(s * 1.0f + 0.08f, 2.22f, 1.0f + j * 0.35f), K_GLASS);
				}
			}
			for (int j = 0; j < 3; ++j) {
				jerrycan(mb, Vector3(-0.7f + j * 0.36f, 2.1f, 2.85f), false, vary(K_OLIVE_DK, seed + 40u + j, 0.06f));
			}
			abox(mb, Vector3(0.2f, 2.1f, 2.4f), Vector3(1.0f, 2.32f, 3.1f), vary(K_OLIVE_DK, seed + 3u, 0.08f)); // stowage box
			cyl(mb, Vector3(-0.9f, 2.25f, -0.9f), Vector3(-0.2f, 2.25f, -0.9f), 0.14f, 6, hex(0x5B5A44)); // tarp roll
			sodium_mark(mb, Vector3(0.55f, 1.5f, 3.386f), X * -1.0f, Y, Z, 0.06f);
			stencil_c(mb, Vector3(0.0f, 1.36f, -3.165f), X * -1.0f, Y, Z * -1.0f, 0.1f, 4, seed + 9u);
			break;
		}
		case 4: { // MLRS truck
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				abox(mb, Vector3(s * 1.1f - 0.1f, 0.95f, 3.74f), Vector3(s * 1.1f + 0.1f, 1.08f, 3.78f), K_TAILLAMP);
				abox(mb, Vector3(s * 1.255f - 0.012f, 1.05f, -2.62f), Vector3(s * 1.255f + 0.012f, 2.5f, -2.59f), K_DARK); // door seam
				abox(mb, Vector3(s * 1.255f - 0.02f, 1.6f, -2.5f), Vector3(s * 1.255f + 0.02f, 1.65f, -2.3f), K_DARK);
				abox(mb, Vector3(s * 1.25f, 1.75f, -3.5f), Vector3(s * 1.5f, 1.79f, -3.46f), K_DARK); // mirror
				abox(mb, Vector3(s * 1.44f, 1.6f, -3.52f), Vector3(s * 1.52f, 2.0f, -3.43f), K_DARK);
				stencil_c(mb, Vector3(s * 1.262f, 1.32f, -3.05f), Z * -s, Y, X * s, 0.15f, 4, seed + 31u);
				jerrycan(mb, Vector3(s * 1.12f, 0.98f, -1.1f), true, vary(K_OLIVE_DK, seed + 60u + sd, 0.06f));
				jerrycan(mb, Vector3(s * 1.12f, 0.98f, -0.72f), true, vary(K_OLIVE_DK, seed + 64u + sd, 0.06f));
				// Stabiliser jacks behind the rear axle.
				tube(mb, Vector3(s * 0.95f, 1.0f, 3.35f), Vector3(s * 0.95f, 0.42f, 3.35f), 0.07f, K_STEEL);
				abox(mb, Vector3(s * 0.95f - 0.16f, 0.36f, 3.19f), Vector3(s * 0.95f + 0.16f, 0.42f, 3.51f), K_DARK);
			}
			sodium_mark(mb, Vector3(-0.6f, 1.0f, 3.756f), X * -1.0f, Y, Z, 0.06f);
			stencil_c(mb, Vector3(0.0f, 1.32f, -3.79f), X * -1.0f, Y, Z * -1.0f, 0.14f, 4, seed + 15u);
			break;
		}
		case 5: // fuel tanker
		case 6: { // outpost kit: the same truck
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				abox(mb, Vector3(s * 0.95f - 0.1f, 0.82f, 3.46f), Vector3(s * 0.95f + 0.1f, 0.95f, 3.5f), K_TAILLAMP);
				abox(mb, Vector3(s * 1.125f - 0.012f, 1.05f, -2.42f), Vector3(s * 1.125f + 0.012f, 2.4f, -2.39f), K_DARK); // door seam
				abox(mb, Vector3(s * 1.12f, 1.65f, -3.2f), Vector3(s * 1.36f, 1.69f, -3.16f), K_DARK); // mirror
				abox(mb, Vector3(s * 1.3f, 1.5f, -3.22f), Vector3(s * 1.38f, 1.9f, -3.13f), K_DARK);
				if (k == 5) {
					tube(mb, Vector3(s * 1.0f, 0.7f, -1.2f), Vector3(s * 1.0f, 0.7f, 0.55f), 0.14f, hex(0x6A2B22)); // red hose tubes
				}
			}
			sodium_mark(mb, Vector3(-0.5f, 0.86f, 3.476f), X * -1.0f, Y, Z, 0.06f);
			stencil_c(mb, Vector3(0.0f, 1.3f, -3.47f), X * -1.0f, Y, Z * -1.0f, 0.13f, 4, seed + 15u);
			break;
		}
		default: { // MBT
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				abox(mb, Vector3(s * 1.45f - 0.1f, 1.18f, 3.6f), Vector3(s * 1.45f + 0.1f, 1.3f, 3.64f), K_TAILLAMP);
				// Headlamp guard bars, mud flaps at the rear of the skirts, tow cable on the deck edge.
				for (int b = 0; b < 3; ++b) {
					abox(mb, Vector3(s * (1.32f + b * 0.12f) - 0.012f, 1.15f, -3.02f), Vector3(s * (1.32f + b * 0.12f) + 0.012f, 1.36f, -2.99f), K_DARK);
				}
				abox(mb, Vector3(s * 1.15f, 0.25f, 3.45f), Vector3(s * 1.78f, 0.97f, 3.5f), hex(0x1F201D));
				tow_cable(mb, Vector3(s * 1.55f, 1.36f, -1.8f), Vector3(s * 1.55f, 1.36f, 1.6f), 0.04f, hex(0x2B2A27));
				stencil_c(mb, Vector3(s * 1.826f, 0.82f, -2.4f), Z * -s, Y, X * s, 0.18f, 4, seed + 29u);
				jerrycan(mb, Vector3(s * 1.3f, 1.42f, 2.95f), true, vary(K_OLIVE_DK, seed + 50u + sd, 0.06f));
			}
			sodium_mark(mb, Vector3(-1.05f, 1.2f, 3.686f), X * -1.0f, Y, Z, 0.07f);
			stencil_c(mb, Vector3(-0.75f, 1.12f, -3.56f), X * -1.0f, Y, Z * -1.0f, 0.12f, 3, seed + 13u);
			break;
		}
	}
}

// Turret details: stencils, stowage and antenna bases (appended to make_vehicle_turret).
void turret_details(int k, MeshBuilder &mb) {
	const Vector3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
	const uint32_t seed = 7717u * static_cast<uint32_t>(k + 5);
	if (k == 2) {
		for (int sd = -1; sd <= 1; sd += 2) {
			stencil_c(mb, Vector3(sd * 0.8f, -0.12f, 0.1f), Z * -static_cast<float>(sd), Y, X * static_cast<float>(sd), 0.11f, 3, seed + sd);
		}
		cyl(mb, Vector3(-0.55f, 0.25f, 0.65f), Vector3(-0.55f, 0.32f, 0.65f), 0.05f, 6, K_DARK);
	} else if (k == 3) {
		for (int sd = -1; sd <= 1; sd += 2) {
			const float s = static_cast<float>(sd);
			stencil_c(mb, Vector3(s * 1.43f, -0.2f, 0.1f), Z * -s, Y, X * s, 0.16f, 3, seed + sd);
		}
		// Bustle basket load: jerrycans, ammo boxes, a kit bag.
		for (int j = 0; j < 3; ++j) {
			jerrycan(mb, Vector3(0.35f + j * 0.36f, 0.18f, 2.2f), false, vary(K_OLIVE_DK, seed + 60u + j, 0.06f));
		}
		abox(mb, Vector3(-1.15f, 0.18f, 2.06f), Vector3(-0.75f, 0.42f, 2.32f), vary(K_OLIVE, seed + 70u, 0.08f));
		mb.block(Vector3(-0.45f, 0.18f, 2.2f), Vector2(0.22f, 0.15f), Vector2(0.18f, 0.12f), 0.26f, Vector3(), hex(0x56553F), Vector2());
		cyl(mb, Vector3(-1.0f, 0.38f, 1.6f), Vector3(-1.0f, 0.46f, 1.61f), 0.05f, 6, K_DARK);
		cyl(mb, Vector3(1.0f, 0.38f, 1.6f), Vector3(1.0f, 0.46f, 1.61f), 0.05f, 6, K_DARK);
	}
}

// Hull mesh (origin on the ground at the hull centre, nose towards -Z). Wheels / tracks are batched.
Ref<ArrayMesh> make_vehicle_body(int k, const Ref<Material> &mat) {
	MeshBuilder mb;
	const uint32_t seed = 977u * static_cast<uint32_t>(k + 1);
	auto vc = [&](const Color &c, uint32_t i) { return vary(c, seed + i, 0.05f); };
	switch (k) {
		case 0: { // light tactical 4x4: hood, armoured cab, open bed, roof ring
			abox(mb, Vector3(-0.7f, 0.32f, -2.0f), Vector3(0.7f, 0.6f, 2.0f), K_DARK); // chassis
			abox(mb, Vector3(-0.95f, 0.6f, -2.18f), Vector3(0.95f, 0.95f, 2.25f), K_OLIVE_MUD);
			abox(mb, Vector3(-1.0f, 0.45f, -2.44f), Vector3(1.0f, 0.75f, -2.18f), K_STEEL); // bumper
			mb.block(Vector3(0, 0.95f, -1.6f), Vector2(0.95f, 0.62f), Vector2(0.88f, 0.55f), 0.3f, Vector3(0, 0, 0.04f), vc(K_OLIVE, 1), Vector2());
			abox(mb, Vector3(-0.7f, 0.62f, -2.3f), Vector3(0.7f, 1.18f, -2.2f), K_DARK); // grille
			mbox(mb, Vector3(0.6f, 0.9f, -2.33f), Vector3(0.84f, 1.08f, -2.22f), K_HEADLAMP);
			for (int a = 0; a < 2; ++a) { // fender flares over the wheels
				const float z = VEH_WHEELS[0].z[a];
				mbox(mb, Vector3(0.62f, 0.95f, z - 0.6f), Vector3(1.04f, 1.06f, z + 0.6f), vc(K_OLIVE_DK, 2 + a));
				mbox(mb, Vector3(0.94f, 0.62f, z - 0.62f), Vector3(1.04f, 0.95f, z - 0.5f), K_OLIVE_MUD);
			}
			mb.block(Vector3(0, 0.95f, -0.12f), Vector2(0.97f, 0.95f), Vector2(0.86f, 0.75f), 0.95f, Vector3(0, 0, 0.1f), vc(K_OLIVE, 4), Vector2());
			{ // windshield (follows the cab's sloped front)
				const float zb = -1.07f + 0.35f / 0.95f * 0.3f, zt = -1.07f + 0.83f / 0.95f * 0.3f;
				hexk(mb, Vector3(-0.78f, 1.3f, zb - 0.03f), Vector3(0.78f, 1.3f, zb - 0.03f), Vector3(0.78f, 1.3f, zb + 0.02f), Vector3(-0.78f, 1.3f, zb + 0.02f),
						Vector3(-0.72f, 1.78f, zt - 0.03f), Vector3(0.72f, 1.78f, zt - 0.03f), Vector3(0.72f, 1.78f, zt + 0.02f), Vector3(-0.72f, 1.78f, zt + 0.02f), K_GLASS);
				abox(mb, Vector3(-0.03f, 1.3f, zb - 0.06f), Vector3(0.03f, 1.78f, zb + 0.0f), K_OLIVE_DK);
			}
			mbox(mb, Vector3(0.87f, 1.35f, -0.78f), Vector3(0.94f, 1.72f, -0.18f), K_GLASS);
			mbox(mb, Vector3(0.85f, 1.35f, 0.02f), Vector3(0.91f, 1.72f, 0.55f), K_GLASS);
			mbox(mb, Vector3(0.95f, 1.38f, -0.98f), Vector3(1.14f, 1.58f, -0.92f), K_DARK); // mirrors
			// Open bed with side walls, cargo and a spare wheel on the tailgate.
			abox(mb, Vector3(-0.85f, 0.95f, 0.88f), Vector3(0.85f, 1.0f, 2.15f), K_OLIVE_DK);
			mbox(mb, Vector3(0.85f, 0.95f, 0.85f), Vector3(0.96f, 1.42f, 2.25f), vc(K_OLIVE, 5));
			abox(mb, Vector3(-0.96f, 0.95f, 2.14f), Vector3(0.96f, 1.42f, 2.25f), vc(K_OLIVE, 6));
			abox(mb, Vector3(-0.7f, 1.0f, 1.45f), Vector3(-0.1f, 1.3f, 2.0f), vary(K_OLIVE_DK, seed + 7, 0.1f));
			abox(mb, Vector3(0.12f, 1.0f, 1.2f), Vector3(0.62f, 1.22f, 1.75f), K_TIMBER);
			for (int j = 0; j < 3; ++j) { // jerrycans
				abox(mb, Vector3(-0.72f + j * 0.2f, 1.0f, 1.0f), Vector3(-0.56f + j * 0.2f, 1.36f, 1.3f), K_OLIVE_DK);
			}
			cyl(mb, Vector3(0, 1.18f, 2.26f), Vector3(0, 1.18f, 2.48f), 0.38f, 10, K_TYRE);
			cyl(mb, Vector3(0, 1.18f, 2.47f), Vector3(0, 1.18f, 2.5f), 0.2f, 6, K_OLIVE_DK);
			// Roof ring mount for the gunner (the gun shield turns with the turret).
			annulus(mb, Vector3(0, 1.9f, VEH_TURRET_Z[0]), 0.5f, 0.62f, 0.12f, 12, K_STEEL);
			tube(mb, Vector3(0.8f, 1.9f, 0.75f), Vector3(0.82f, 3.3f, 0.8f), 0.012f, K_DARK); // whip antenna
			break;
		}
		case 1: { // MRAP: tall body on a V-hull, big wheels, armoured glass, roof weapon station
			slab(mb, 0.45f, 0.35f, -2.0f, 2.3f, 1.15f, 1.1f, -2.3f, 2.7f, K_MUD, true); // V-hull
			for (int a = 0; a < 2; ++a) {
				tube(mb, Vector3(-0.95f, 0.58f, VEH_WHEELS[1].z[a]), Vector3(0.95f, 0.58f, VEH_WHEELS[1].z[a]), 0.08f, K_DARK);
			}
			slab(mb, 1.15f, 1.18f, -2.15f, 2.75f, 1.45f, 1.16f, -2.13f, 2.73f, K_OLIVE_MUD);
			slab(mb, 1.45f, 1.16f, -2.13f, 2.73f, 2.6f, 1.07f, -2.03f, 2.65f, vc(K_OLIVE, 1));
			mb.block(Vector3(0, 1.0f, -2.38f), Vector2(1.02f, 0.45f), Vector2(0.94f, 0.36f), 0.82f, Vector3(0, 0, 0.1f), vc(K_OLIVE, 2), Vector2());
			abox(mb, Vector3(-0.75f, 1.05f, -2.84f), Vector3(0.75f, 1.6f, -2.8f), K_DARK); // grille
			// Thick windshield panes with a centre post, small armoured side windows.
			for (int sd = -1; sd <= 1; sd += 2) {
				const float x0 = sd * 0.06f, x1 = sd * 1.0f;
				hexk(mb, Vector3(x0, 1.85f, -2.12f), Vector3(x1, 1.85f, -2.12f), Vector3(x1, 1.85f, -2.06f), Vector3(x0, 1.85f, -2.06f), Vector3(x0, 2.42f, -2.03f),
						Vector3(sd * 0.95f, 2.42f, -2.03f), Vector3(sd * 0.95f, 2.42f, -1.98f), Vector3(x0, 2.42f, -1.98f), K_GLASS);
			}
			mbox(mb, Vector3(1.1f, 1.9f, -1.85f), Vector3(1.17f, 2.3f, -1.25f), K_GLASS);
			mbox(mb, Vector3(1.1f, 1.9f, -0.9f), Vector3(1.17f, 2.3f, -0.3f), K_GLASS);
			for (int a = 0; a < 2; ++a) { // wheel arches
				const float z = VEH_WHEELS[1].z[a];
				mbox(mb, Vector3(0.72f, 1.15f, z - 0.72f), Vector3(1.28f, 1.27f, z + 0.72f), vc(K_OLIVE_DK, 3 + a));
			}
			abox(mb, Vector3(-1.08f, 0.72f, -3.02f), Vector3(1.08f, 1.02f, -2.82f), K_STEEL); // brush guard
			for (int sd = -1; sd <= 1; sd += 2) {
				tube(mb, Vector3(sd * 0.55f, 1.0f, -2.95f), Vector3(sd * 0.55f, 1.65f, -2.86f), 0.04f, K_STEEL);
			}
			mbox(mb, Vector3(0.6f, 1.22f, -2.88f), Vector3(0.9f, 1.4f, -2.82f), K_HEADLAMP);
			abox(mb, Vector3(-0.55f, 1.25f, 2.65f), Vector3(0.55f, 2.45f, 2.78f), vc(K_OLIVE_DK, 5)); // rear door
			abox(mb, Vector3(-0.42f, 0.72f, 2.7f), Vector3(0.42f, 0.84f, 3.0f), K_STEEL); // step
			mbox(mb, Vector3(1.15f, 1.27f, -0.55f), Vector3(1.32f, 1.68f, 1.05f), vc(K_OLIVE_DK, 6)); // stowage
			mbox(mb, Vector3(1.07f, 2.0f, 1.3f), Vector3(1.24f, 2.12f, 2.5f), K_STEEL); // grab rails
			tube(mb, Vector3(1.0f, 1.8f, -1.95f), Vector3(1.0f, 2.75f, -1.95f), 0.06f, K_DARK); // exhaust stack
			abox(mb, Vector3(-0.45f, 2.6f, -0.25f), Vector3(0.45f, 2.7f, 0.65f), K_STEEL); // RWS base plate
			abox(mb, Vector3(-0.85f, 2.6f, 1.2f), Vector3(-0.25f, 2.66f, 1.8f), K_OLIVE_DK); // roof hatch
			tube(mb, Vector3(-0.95f, 2.6f, 2.4f), Vector3(-0.97f, 4.0f, 2.45f), 0.012f, K_DARK);
			break;
		}
		case 2: { // 8x8 APC: sloped lower hull, glacis, trim vane, rear ramp
			slab(mb, 0.45f, 0.95f, -2.9f, 3.2f, 1.15f, 1.4f, -3.3f, 3.3f, K_OLIVE_MUD, true);
			for (int a = 0; a < 4; ++a) {
				tube(mb, Vector3(-1.0f, 0.55f, VEH_WHEELS[2].z[a]), Vector3(1.0f, 0.55f, VEH_WHEELS[2].z[a]), 0.07f, K_DARK);
			}
			slab(mb, 1.15f, 1.4f, -2.2f, 3.3f, 2.1f, 1.25f, -2.2f, 3.3f, vc(K_OLIVE, 1));
			hexk(mb, Vector3(-1.4f, 1.15f, -3.3f), Vector3(1.4f, 1.15f, -3.3f), Vector3(1.4f, 1.15f, -2.2f), Vector3(-1.4f, 1.15f, -2.2f), Vector3(-1.25f, 2.1f, -2.26f),
					Vector3(1.25f, 2.1f, -2.26f), Vector3(1.25f, 2.1f, -2.2f), Vector3(-1.25f, 2.1f, -2.2f), vc(K_OLIVE, 2));
			abox(mb, Vector3(-1.1f, 1.3f, -3.16f), Vector3(1.1f, 1.42f, -3.0f), K_OLIVE_DK); // trim vane
			mbox(mb, Vector3(0.9f, 1.42f, -3.03f), Vector3(1.2f, 1.6f, -2.9f), K_HEADLAMP);
			mbox(mb, Vector3(1.36f, 1.18f, -1.6f), Vector3(1.5f, 1.6f, -0.2f), vc(K_OLIVE_DK, 3)); // side bins
			mbox(mb, Vector3(1.36f, 1.18f, 0.2f), Vector3(1.5f, 1.6f, 1.6f), vc(K_OLIVE_DK, 4));
			abox(mb, Vector3(-0.85f, 0.6f, 3.28f), Vector3(0.85f, 2.0f, 3.38f), vc(K_OLIVE_DK, 5)); // ramp
			abox(mb, Vector3(-0.9f, 0.55f, 3.25f), Vector3(0.9f, 0.68f, 3.42f), K_STEEL);
			abox(mb, Vector3(-0.9f, 2.1f, 1.0f), Vector3(-0.3f, 2.16f, 1.8f), K_OLIVE_DK); // troop hatches
			abox(mb, Vector3(0.3f, 2.1f, 1.0f), Vector3(0.9f, 2.16f, 1.8f), K_OLIVE_DK);
			abox(mb, Vector3(-1.05f, 2.1f, -2.05f), Vector3(-0.5f, 2.17f, -1.5f), K_OLIVE_DK); // driver hatch
			abox(mb, Vector3(-0.98f, 2.17f, -2.12f), Vector3(-0.57f, 2.27f, -2.03f), K_GLASS);
			abox(mb, Vector3(0.6f, 2.1f, -1.9f), Vector3(1.2f, 2.14f, -0.9f), K_DARK); // engine grille
			tube(mb, Vector3(-1.1f, 2.1f, 3.0f), Vector3(-1.12f, 3.6f, 3.05f), 0.012f, K_DARK);
			tube(mb, Vector3(1.1f, 2.1f, 3.0f), Vector3(1.12f, 3.4f, 3.05f), 0.012f, K_DARK);
			break;
		}
		case 4: { // MLRS: 6x6 truck, armoured cab, open frame under the rocket pod
			abox(mb, Vector3(-0.5f, 0.6f, -3.4f), Vector3(0.5f, 0.92f, 3.7f), K_DARK); // frame
			for (int a = 0; a < 3; ++a) {
				tube(mb, Vector3(-1.05f, 0.56f, VEH_WHEELS[4].z[a]), Vector3(1.05f, 0.56f, VEH_WHEELS[4].z[a]), 0.08f, K_DARK);
			}
			abox(mb, Vector3(-1.2f, 0.55f, -3.8f), Vector3(1.2f, 0.82f, -3.55f), K_STEEL); // bumper
			slab(mb, 1.0f, 1.25f, -3.74f, -1.75f, 1.55f, 1.25f, -3.74f, -1.75f, vc(K_OLIVE, 1), true); // cab, lower half
			slab(mb, 1.55f, 1.25f, -3.74f, -1.75f, 2.62f, 1.12f, -3.32f, -1.8f, vc(K_OLIVE, 2)); // cab, upper half
			abox(mb, Vector3(-0.85f, 0.85f, -3.78f), Vector3(0.85f, 1.2f, -3.72f), K_DARK); // grille
			mbox(mb, Vector3(0.8f, 0.83f, -3.83f), Vector3(1.1f, 1.0f, -3.76f), K_HEADLAMP);
			for (int sd = -1; sd <= 1; sd += 2) { // two armoured panes and the door windows
				const float x0 = sd * 0.06f, x1 = sd * 1.05f;
				hexk(mb, Vector3(x0, 1.72f, -3.72f), Vector3(x1, 1.72f, -3.72f), Vector3(x1, 1.72f, -3.62f), Vector3(x0, 1.72f, -3.62f), Vector3(x0, 2.4f, -3.45f),
						Vector3(sd * 0.98f, 2.4f, -3.45f), Vector3(sd * 0.98f, 2.4f, -3.36f), Vector3(x0, 2.4f, -3.36f), K_GLASS);
			}
			mbox(mb, Vector3(1.17f, 1.75f, -3.2f), Vector3(1.24f, 2.3f, -2.7f), K_GLASS);
			mbox(mb, Vector3(1.17f, 1.75f, -2.5f), Vector3(1.24f, 2.3f, -2.05f), K_GLASS);
			for (int a = 0; a < 3; ++a) { // mudguards
				const float z = VEH_WHEELS[4].z[a];
				if (a > 0) {
					mbox(mb, Vector3(0.86f, 1.17f, z - 0.62f), Vector3(1.35f, 1.24f, z + 0.62f), vc(K_OLIVE_DK, 3 + a));
				}
			}
			abox(mb, Vector3(-1.2f, 0.92f, -1.65f), Vector3(1.2f, 1.02f, 0.4f), vc(K_OLIVE_DK, 6)); // deck behind the cab
			mbox(mb, Vector3(0.62f, 0.5f, -1.55f), Vector3(1.25f, 0.95f, 0.35f), vc(K_OLIVE, 7)); // fuel tank and bins
			abox(mb, Vector3(-0.75f, 1.02f, -1.6f), Vector3(0.75f, 1.75f, -1.2f), vc(K_OLIVE_DK, 8)); // power pack
			tube(mb, Vector3(1.0f, 1.0f, -1.55f), Vector3(1.0f, 2.6f, -1.55f), 0.07f, K_DARK); // exhaust stack
			annulus(mb, Vector3(0, 0.92f, VEH_TURRET_Z[4]), 0.0f, 0.78f, 0.22f, 14, K_STEEL); // slewing ring
			abox(mb, Vector3(-1.2f, 0.6f, 3.6f), Vector3(1.2f, 0.92f, 3.74f), vc(K_OLIVE_DK, 9)); // rear beam
			tube(mb, Vector3(-0.95f, 2.6f, -1.95f), Vector3(-0.97f, 4.0f, -1.9f), 0.012f, K_DARK);
			break;
		}
		case 5: // fuel tanker: 6x6 truck, soft-skinned cab; the tank itself is the "turret" mesh
		case 6: { // outpost kit: the same truck with a container
			abox(mb, Vector3(-0.45f, 0.58f, -3.1f), Vector3(0.45f, 0.86f, 3.4f), K_DARK); // frame
			for (int a = 0; a < 3; ++a) {
				tube(mb, Vector3(-0.95f, 0.52f, VEH_WHEELS[5].z[a]), Vector3(0.95f, 0.52f, VEH_WHEELS[5].z[a]), 0.07f, K_DARK);
			}
			abox(mb, Vector3(-1.12f, 0.5f, -3.5f), Vector3(1.12f, 0.8f, -3.28f), K_STEEL); // bumper
			slab(mb, 0.95f, 1.12f, -3.42f, -1.72f, 1.5f, 1.12f, -3.42f, -1.72f, vc(K_OLIVE, 1), true);
			slab(mb, 1.5f, 1.12f, -3.42f, -1.72f, 2.45f, 1.02f, -3.12f, -1.76f, vc(K_OLIVE, 2));
			abox(mb, Vector3(-0.75f, 0.82f, -3.46f), Vector3(0.75f, 1.15f, -3.4f), K_DARK); // grille
			mbox(mb, Vector3(0.72f, 0.81f, -3.5f), Vector3(1.0f, 0.98f, -3.43f), K_HEADLAMP);
			hexk(mb, Vector3(-0.98f, 1.62f, -3.4f), Vector3(0.98f, 1.62f, -3.4f), Vector3(0.98f, 1.62f, -3.3f), Vector3(-0.98f, 1.62f, -3.3f), Vector3(-0.92f, 2.28f, -3.2f),
					Vector3(0.92f, 2.28f, -3.2f), Vector3(0.92f, 2.28f, -3.1f), Vector3(-0.92f, 2.28f, -3.1f), K_GLASS); // windscreen
			mbox(mb, Vector3(1.05f, 1.62f, -2.95f), Vector3(1.12f, 2.18f, -2.05f), K_GLASS);
			for (int a = 1; a < 3; ++a) { // mudguards
				const float z = VEH_WHEELS[5].z[a];
				mbox(mb, Vector3(0.74f, 1.08f, z - 0.58f), Vector3(1.19f, 1.14f, z + 0.58f), vc(K_OLIVE_DK, 3 + a));
			}
			tube(mb, Vector3(-0.95f, 0.95f, -1.62f), Vector3(-0.95f, 2.55f, -1.62f), 0.06f, K_DARK); // exhaust, up and away from the tank
			abox(mb, Vector3(-1.1f, 0.62f, 3.3f), Vector3(1.1f, 0.86f, 3.46f), vc(K_OLIVE_DK, 9)); // rear beam
			if (k == 6) {
				abox(mb, Vector3(-1.15f, 0.86f, -1.55f), Vector3(1.15f, 0.98f, 3.4f), K_DARK); // bed
				abox(mb, Vector3(-1.1f, 0.98f, -1.5f), Vector3(1.1f, 2.5f, 2.5f), vc(K_OLIVE, 10)); // container
				for (int sd = -1; sd <= 1; sd += 2) {
					const float x = static_cast<float>(sd) * 1.1f;
					for (int i = 0; i < 9; ++i) { // corrugated sides
						const float z = -1.25f + 0.43f * static_cast<float>(i);
						abox(mb, Vector3(x - 0.035f, 1.1f, z), Vector3(x + 0.035f, 2.38f, z + 0.18f), vc(K_OLIVE_DK, 20 + i));
					}
				}
				for (const float z : { -1.5f, 2.38f }) {
					abox(mb, Vector3(-1.14f, 2.42f, z), Vector3(1.14f, 2.54f, z + 0.12f), K_DARK); // corner castings' frame
				}
				tube(mb, Vector3(-0.75f, 2.62f, 0.6f), Vector3(-0.75f, 2.62f, 2.4f), 0.11f, K_GALV); // rolled netting and poles
				tube(mb, Vector3(-0.45f, 2.6f, 0.5f), Vector3(-0.45f, 2.6f, 2.45f), 0.09f, vc(K_OLIVE_DK, 31));
			}
			break;
		}
		default: { // MBT: low hull between the tracks, skirts, flat glacis, engine deck
			slab(mb, 0.35f, 1.12f, -3.2f, 3.3f, 1.0f, 1.12f, -3.5f, 3.5f, K_OLIVE_MUD, true);
			hexk(mb, Vector3(-1.8f, 1.0f, -3.55f), Vector3(1.8f, 1.0f, -3.55f), Vector3(1.8f, 1.0f, 3.55f), Vector3(-1.8f, 1.0f, 3.55f), Vector3(-1.75f, 1.42f, -2.35f),
					Vector3(1.75f, 1.42f, -2.35f), Vector3(1.75f, 1.42f, 3.5f), Vector3(-1.75f, 1.42f, 3.5f), vc(K_OLIVE, 1), true);
			mbox(mb, Vector3(1.72f, 0.52f, -3.45f), Vector3(1.81f, 0.7f, 3.35f), K_OLIVE_MUD); // side skirts
			mbox(mb, Vector3(1.72f, 0.7f, -3.45f), Vector3(1.81f, 1.04f, 3.35f), vc(K_OLIVE, 2));
			for (int j = 1; j < 6; ++j) { // skirt panel seams
				const float z = -3.45f + j * 6.8f / 6.0f;
				mbox(mb, Vector3(1.805f, 0.55f, z - 0.02f), Vector3(1.825f, 1.02f, z + 0.02f), K_OLIVE_DK);
			}
			mbox(mb, Vector3(1.13f, 0.97f, -3.78f), Vector3(1.78f, 1.02f, -3.45f), K_OLIVE); // mudguards
			mbox(mb, Vector3(1.3f, 1.18f, -2.98f), Vector3(1.6f, 1.32f, -2.84f), K_HEADLAMP);
			abox(mb, Vector3(-1.2f, 1.42f, 1.8f), Vector3(1.2f, 1.46f, 3.25f), K_DARK); // engine grilles
			for (int j = 0; j < 4; ++j) {
				abox(mb, Vector3(-1.15f, 1.46f, 1.9f + j * 0.34f), Vector3(1.15f, 1.48f, 2.04f + j * 0.34f), K_OLIVE_DK);
			}
			abox(mb, Vector3(0.25f, 1.42f, -2.2f), Vector3(0.8f, 1.5f, -1.7f), K_OLIVE_DK); // driver hatch
			abox(mb, Vector3(0.3f, 1.5f, -2.25f), Vector3(0.75f, 1.58f, -2.17f), K_GLASS);
			abox(mb, Vector3(-1.55f, 1.0f, 3.5f), Vector3(-0.65f, 1.4f, 3.68f), vc(K_OLIVE_DK, 3)); // rear bins
			abox(mb, Vector3(0.6f, 1.0f, 3.52f), Vector3(1.5f, 1.32f, 3.6f), K_DARK); // exhaust
			mbox(mb, Vector3(0.8f, 0.55f, -3.62f), Vector3(1.0f, 0.75f, -3.45f), K_STEEL); // tow hooks
			break;
		}
	}
	vehicle_details(k, mb);
	return mb.build(mat);
}

// Turret mesh around the pivot (origin = gun axis height, turret yaw centre).
Ref<ArrayMesh> make_vehicle_turret(int k, const Ref<Material> &mat) {
	MeshBuilder mb;
	switch (k) {
		case 0: { // ring mount pintle and a three-panel gun shield
			abox(mb, Vector3(-0.07f, -0.4f, -0.12f), Vector3(0.07f, -0.06f, 0.06f), K_STEEL);
			abox(mb, Vector3(-0.36f, -0.34f, -0.46f), Vector3(0.36f, 0.26f, -0.4f), K_OLIVE_DK);
			abox(mb, Vector3(-0.08f, -0.06f, -0.47f), Vector3(0.08f, 0.1f, -0.39f), K_DARK); // gun slot
			ybox(mb, Vector3(0.5f, -0.34f, -0.3f), Vector2(0.18f, 0.03f), Vector2(0.18f, 0.03f), 0.52f, -0.75f, K_OLIVE_DK);
			ybox(mb, Vector3(-0.5f, -0.34f, -0.3f), Vector2(0.18f, 0.03f), Vector2(0.18f, 0.03f), 0.52f, 0.75f, K_OLIVE_DK);
			break;
		}
		case 1: { // remote weapon station: base, yoke, sight box
			annulus(mb, Vector3(0, -0.25f, 0), 0.0f, 0.36f, 0.12f, 10, K_STEEL);
			mbox(mb, Vector3(0.24f, -0.13f, -0.14f), Vector3(0.32f, 0.18f, 0.14f), K_OLIVE_DK);
			abox(mb, Vector3(0.34f, -0.06f, -0.26f), Vector3(0.56f, 0.22f, 0.1f), K_OLIVE_DK);
			abox(mb, Vector3(0.37f, 0.0f, -0.28f), Vector3(0.53f, 0.17f, -0.25f), K_GLASS);
			break;
		}
		case 2: { // small two-man turret with sight and smoke launchers
			slab(mb, -0.3f, 0.85f, -0.62f, 0.9f, 0.25f, 0.66f, -0.45f, 0.78f, K_OLIVE);
			abox(mb, Vector3(-0.5f, 0.25f, 0.2f), Vector3(-0.1f, 0.3f, 0.6f), K_OLIVE_DK); // hatch rim
			abox(mb, Vector3(0.28f, 0.25f, 0.05f), Vector3(0.5f, 0.52f, 0.32f), K_OLIVE_DK); // panoramic sight
			abox(mb, Vector3(0.3f, 0.32f, 0.03f), Vector3(0.48f, 0.47f, 0.06f), K_GLASS);
			for (int sd = -1; sd <= 1; sd += 2) {
				for (int j = 0; j < 3; ++j) {
					const float z = -0.25f + j * 0.13f;
					tube(mb, Vector3(sd * 0.76f, -0.02f, z), Vector3(sd * 0.92f, 0.1f, z - 0.12f), 0.04f, K_DARK);
				}
			}
			break;
		}
		case 4: { // MLRS: turntable, two arms to the pod hinge at the back, lift rams
			abox(mb, Vector3(-0.8f, -0.66f, -0.8f), Vector3(0.8f, -0.5f, 1.2f), K_OLIVE_DK);
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				hexk(mb, Vector3(s * 0.62f, -0.5f, 0.4f), Vector3(s * 0.8f, -0.5f, 0.4f), Vector3(s * 0.8f, -0.5f, 1.25f), Vector3(s * 0.62f, -0.5f, 1.25f),
						Vector3(s * 0.62f, 0.02f, 0.82f), Vector3(s * 0.8f, 0.02f, 0.82f), Vector3(s * 0.8f, 0.02f, 1.18f), Vector3(s * 0.62f, 0.02f, 1.18f), K_OLIVE, true);
				cyl(mb, Vector3(s * 0.3f, -0.5f, -0.55f), Vector3(s * 0.3f, -0.14f, 0.1f), 0.09f, 8, K_STEEL); // ram
			}
			break;
		}
		case 5: { // the tank: an oval barrel on cradles, walkway, hazard diamonds (origin = frame height, tank centre)
			const int n = 16;
			const float hw = 1.12f, hh = 0.78f, cy = 0.95f, z0 = -2.45f, z1 = 2.4f;
			auto rim = [&](int i, float k, float z) {
				const float a = 2.0f * dp::PI * static_cast<float>(i) / static_cast<float>(n);
				return Vector3(std::cos(a) * hw * k, cy + std::sin(a) * hh * k, z);
			};
			for (int i = 0; i < n; ++i) {
				const Color c = vary(K_OLIVE, 900u + i, 0.03f);
				mb.quad(rim(i, 1, z0), rim(i + 1, 1, z0), rim(i + 1, 1, z1), rim(i, 1, z1), Vector3(0, cy, 0), c, Vector2());
				for (const float end : { z0, z1 }) { // domed ends
					const float o = end < 0.0f ? -0.14f : 0.14f;
					mb.quad(rim(i, 1, end), rim(i + 1, 1, end), rim(i + 1, 0.6f, end + o), rim(i, 0.6f, end + o), Vector3(0, cy, 0), K_OLIVE_DK, Vector2());
					mb.tri(rim(i, 0.6f, end + o), rim(i + 1, 0.6f, end + o), Vector3(0, cy, end + o * 1.15f), Vector3(0, cy, 0), K_OLIVE_DK, Vector2());
				}
				for (int r = 0; r < 4; ++r) { // bands
					const float z = z0 + 0.35f + 1.35f * static_cast<float>(r);
					mb.quad(rim(i, 1.03f, z), rim(i + 1, 1.03f, z), rim(i + 1, 1.03f, z + 0.1f), rim(i, 1.03f, z + 0.1f), Vector3(0, cy, z + 0.05f), K_OLIVE_DK, Vector2());
				}
			}
			for (const float z : { -1.7f, 0.0f, 1.7f }) {
				abox(mb, Vector3(-0.85f, -0.16f, z - 0.12f), Vector3(0.85f, 0.42f, z + 0.12f), K_DARK); // cradles
			}
			abox(mb, Vector3(-0.3f, cy + hh - 0.02f, z0 + 0.3f), Vector3(0.3f, cy + hh + 0.05f, z1 - 0.3f), K_STEEL); // walkway
			for (int sd = -1; sd <= 1; sd += 2) { // hazard diamond on each flank, without text
				const float x = static_cast<float>(sd) * (hw + 0.02f), r = 0.26f;
				const Vector3 a(x, cy - r, 0), b(x, cy, -r), c(x, cy + r, 0), d(x, cy, r);
				mb.quad(a, b, c, d, Vector3(0, cy, 0), hex(0xB4452F), Vector2());
			}
			break;
		}
		case 6: { // outpost kit: a gun mount in sandbags on the container roof (drawn once it is unfolding)
			cyl(mb, Vector3(0, -0.5f, 0), Vector3(0, -0.06f, 0), 0.05f, 6, K_DARK);
			annulus(mb, Vector3(0, -0.5f, 0), 0.62f, 0.9f, 0.32f, 14, K_BAG[0]);
			annulus(mb, Vector3(0, -0.18f, 0), 0.66f, 0.86f, 0.14f, 14, K_BAG[2]);
			break;
		}
		default: { // MBT: wedge turret, arrowhead add-on armour, bustle basket, cupola, sight
			slab(mb, -0.55f, 1.45f, -1.35f, 1.35f, 0.38f, 1.3f, -1.15f, 1.25f, K_OLIVE, true);
			for (int sd = -1; sd <= 1; sd += 2) {
				const float s = static_cast<float>(sd);
				hexk(mb, Vector3(s * 1.42f, -0.48f, -1.25f), Vector3(s * 0.46f, -0.48f, -1.9f), Vector3(s * 0.46f, -0.48f, -1.3f), Vector3(s * 1.4f, -0.48f, -1.2f),
						Vector3(s * 1.3f, 0.32f, -1.12f), Vector3(s * 0.46f, 0.32f, -1.62f), Vector3(s * 0.46f, 0.32f, -1.12f), Vector3(s * 1.28f, 0.32f, -1.08f),
						vary(K_OLIVE, 41u + sd, 0.04f), true);
			}
			abox(mb, Vector3(-1.2f, -0.42f, 1.25f), Vector3(1.2f, 0.3f, 2.02f), K_OLIVE); // bustle
			abox(mb, Vector3(-1.25f, -0.25f, 2.02f), Vector3(1.25f, 0.18f, 2.38f), K_OLIVE_DK); // stowage basket
			cyl(mb, Vector3(-1.0f, 0.3f, 2.2f), Vector3(0.2f, 0.3f, 2.2f), 0.13f, 6, hex(0x5B5A44)); // rolled tarp
			annulus(mb, Vector3(0.6f, 0.38f, 0.45f), 0.25f, 0.36f, 0.18f, 10, K_OLIVE_DK); // commander cupola
			abox(mb, Vector3(-0.92f, 0.38f, 0.2f), Vector3(-0.35f, 0.45f, 0.78f), K_OLIVE_DK); // loader hatch
			tube(mb, Vector3(-0.62f, 0.62f, 0.12f), Vector3(-0.62f, 0.62f, -0.6f), 0.025f, K_DARK); // loader MG
			abox(mb, Vector3(-0.66f, 0.45f, -0.02f), Vector3(-0.58f, 0.62f, 0.15f), K_DARK);
			abox(mb, Vector3(0.62f, 0.38f, -1.0f), Vector3(1.05f, 0.72f, -0.55f), K_OLIVE_DK); // gunner sight
			abox(mb, Vector3(0.66f, 0.44f, -1.03f), Vector3(1.01f, 0.66f, -0.99f), K_GLASS);
			for (int sd = -1; sd <= 1; sd += 2) {
				for (int j = 0; j < 4; ++j) {
					const float z = 0.55f + j * 0.14f;
					tube(mb, Vector3(sd * 1.32f, 0.05f, z), Vector3(sd * 1.5f, 0.2f, z - 0.1f), 0.045f, K_DARK);
				}
			}
			tube(mb, Vector3(-1.0f, 0.38f, 1.6f), Vector3(-1.02f, 2.2f, 1.65f), 0.012f, K_DARK);
			tube(mb, Vector3(1.0f, 0.38f, 1.6f), Vector3(1.02f, 1.9f, 1.65f), 0.012f, K_DARK);
			break;
		}
	}
	turret_details(k, mb);
	return mb.build(mat);
}

// Gun mesh: from the trunnion (pitch node) along -Z.
Ref<ArrayMesh> make_vehicle_gun(int k, const Ref<Material> &mat) {
	MeshBuilder mb;
	const float len = VEH_MUZZLE[k];
	switch (k) {
		case 0:
		case 6:
		case 1: { // .50 cal HMG: receiver, spade grips, perforated jacket, barrel, flash hider, ammo can
			abox(mb, Vector3(-0.07f, -0.07f, -0.25f), Vector3(0.07f, 0.09f, 0.45f), K_DARK);
			tube(mb, Vector3(-0.06f, 0.0f, 0.45f), Vector3(-0.06f, 0.0f, 0.58f), 0.022f, K_DARK);
			tube(mb, Vector3(0.06f, 0.0f, 0.45f), Vector3(0.06f, 0.0f, 0.58f), 0.022f, K_DARK);
			cyl(mb, Vector3(0, 0.01f, -0.25f), Vector3(0, 0.01f, -0.75f), 0.05f, 6, K_DARK);
			cyl(mb, Vector3(0, 0.01f, -0.75f), Vector3(0, 0.01f, -len + 0.08f), 0.026f, 6, K_DARK, false);
			cyl(mb, Vector3(0, 0.01f, -len + 0.08f), Vector3(0, 0.01f, -len), 0.036f, 6, K_DARK);
			abox(mb, Vector3(0.08f, -0.16f, -0.12f), Vector3(0.22f, 0.05f, 0.18f), K_OLIVE_DK);
			if (k == 1) {
				abox(mb, Vector3(-0.2f, -0.13f, -0.32f), Vector3(0.2f, 0.12f, 0.4f), K_OLIVE_DK); // RWS cradle
				abox(mb, Vector3(-0.42f, -0.16f, -0.2f), Vector3(-0.2f, 0.1f, 0.26f), K_OLIVE_DK); // ammo box
			}
			break;
		}
		case 2: { // 30 mm cannon: mantlet, barrel, muzzle brake
			abox(mb, Vector3(-0.2f, -0.15f, -0.25f), Vector3(0.2f, 0.15f, 0.32f), K_OLIVE_DK);
			cyl(mb, Vector3(0, 0, -0.25f), Vector3(0, 0, -0.75f), 0.085f, 8, K_OLIVE_DK);
			cyl(mb, Vector3(0, 0, -0.75f), Vector3(0, 0, -len + 0.18f), 0.052f, 8, K_DARK, false);
			cyl(mb, Vector3(0, 0, -len + 0.18f), Vector3(0, 0, -len), 0.08f, 8, K_DARK);
			break;
		}
		case 4: { // rocket pod: 3 x 4 tubes in a ribbed box, hinged near its tail
			const float x = 1.24f, y0 = 0.05f, y1 = 1.12f, zf = -len, zr = 0.55f;
			abox(mb, Vector3(-x, y0, zf + 0.06f), Vector3(x, y1, zr - 0.06f), K_OLIVE, true);
			for (int r = 0; r < 5; ++r) { // stiffener ribs round the box
				const float z = zf + 0.06f + (zr - zf - 0.24f) * static_cast<float>(r) / 4.0f;
				abox(mb, Vector3(-x - 0.05f, y0 - 0.04f, z), Vector3(x + 0.05f, y1 + 0.05f, z + 0.12f), K_OLIVE_DK, true);
			}
			for (int c = 0; c < 4; ++c) {
				for (int r = 0; r < 3; ++r) {
					const float tx = -0.9f + 0.6f * static_cast<float>(c), ty = 0.24f + 0.34f * static_cast<float>(r);
					cyl(mb, Vector3(tx, ty, zf + 0.07f), Vector3(tx, ty, zf - 0.02f), 0.155f, 10, K_STEEL); // tube mouth
					cyl(mb, Vector3(tx, ty, zf + 0.0f), Vector3(tx, ty, zf - 0.03f), 0.125f, 10, K_DARK);
					cyl(mb, Vector3(tx, ty, zr - 0.07f), Vector3(tx, ty, zr + 0.02f), 0.14f, 8, K_DARK); // nozzle end
				}
			}
			stencil_c(mb, Vector3(x + 0.003f, 0.6f, -1.6f), Vector3(0, 0, -1), Vector3(0, 1, 0), Vector3(1, 0, 0), 0.3f, 4, 97u);
			stencil_c(mb, Vector3(-x - 0.003f, 0.6f, -1.6f), Vector3(0, 0, 1), Vector3(0, 1, 0), Vector3(-1, 0, 0), 0.3f, 4, 97u);
			break;
		}
		case 5: { // on top of and behind the tank: two manholes, the pump cabinet, a hose reel, a ladder
			for (const float z : { -1.1f, 0.9f }) {
				cyl(mb, Vector3(0, 1.74f, z), Vector3(0, 1.9f, z), 0.24f, 10, K_OLIVE_DK);
				cyl(mb, Vector3(0, 1.9f, z), Vector3(0, 1.94f, z), 0.28f, 10, K_STEEL);
			}
			cyl(mb, Vector3(-0.3f, 0.2f, 2.5f), Vector3(0.3f, 0.2f, 2.5f), 0.27f, 12, K_DARK);
			for (int sd = -1; sd <= 1; sd += 2) {
				tube(mb, Vector3(0.62f + sd * 0.16f, 0.0f, 2.55f), Vector3(0.62f + sd * 0.16f, 1.6f, 2.55f), 0.025f, K_STEEL);
			}
			for (int j = 0; j < 5; ++j) {
				tube(mb, Vector3(0.46f, 0.25f + 0.3f * j, 2.55f), Vector3(0.78f, 0.25f + 0.3f * j, 2.55f), 0.02f, K_STEEL);
			}
			break;
		}
		default: { // 120 mm smoothbore: mantlet, thermal sleeve (olive), fume extractor, muzzle, coax
			abox(mb, Vector3(-0.42f, -0.3f, -0.55f), Vector3(0.42f, 0.3f, 0.25f), K_OLIVE);
			abox(mb, Vector3(-0.3f, -0.22f, -0.62f), Vector3(0.3f, 0.22f, -0.55f), K_OLIVE_DK);
			cyl(mb, Vector3(0, 0, -0.62f), Vector3(0, 0, -2.6f), 0.115f, 8, K_OLIVE, false);
			cyl(mb, Vector3(0, 0, -2.6f), Vector3(0, 0, -3.35f), 0.16f, 8, K_OLIVE_DK);
			cyl(mb, Vector3(0, 0, -3.35f), Vector3(0, 0, -len + 0.25f), 0.095f, 8, K_OLIVE, false);
			cyl(mb, Vector3(0, 0, -len + 0.25f), Vector3(0, 0, -len), 0.11f, 8, K_DARK);
			cyl(mb, Vector3(VEH_COAX.x, VEH_COAX.y, -0.5f), Vector3(VEH_COAX.x, VEH_COAX.y, VEH_COAX.z), 0.03f, 6, K_DARK);
			break;
		}
	}
	return mb.build(mat);
}

// Roll-up door: steel slats (alternate shades and small ribs) hanging down from y = 0, width w, height h.
Ref<ArrayMesh> make_rollup_door(float w, float h, const Ref<Material> &mat) {
	MeshBuilder mb;
	const int n = std::max(4, static_cast<int>(h / 0.22f));
	const float sh = h / n;
	for (int i = 0; i < n; ++i) {
		const float y1 = -i * sh, y0 = y1 - sh;
		abox(mb, Vector3(-w * 0.5f, y0, -0.04f), Vector3(w * 0.5f, y1, 0.04f), (i & 1) ? K_DOOR : vary(K_DOOR, 300u + i, 0.03f) * 0.92f, true);
		abox(mb, Vector3(-w * 0.5f, y0 + sh * 0.42f, -0.06f), Vector3(w * 0.5f, y0 + sh * 0.58f, -0.04f), K_RIB);
	}
	abox(mb, Vector3(-w * 0.5f, -h, -0.07f), Vector3(w * 0.5f, -h + 0.08f, 0.07f), K_DARK, true); // bottom bar
	return mb.build(mat);
}

// Corrugation ribs on a vertical wall face: from a to b (bottom corners) up to height h, normal n.
void ribs(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float y0, float y1, const Vector3 &n, float step) {
	const Vector3 d = b - a;
	const float len = d.length();
	const Vector3 u = d / len;
	for (float t = step * 0.5f; t < len; t += step) {
		const Vector3 c = a + u * t;
		const Vector3 lo = c - u * 0.05f, hi = c + u * 0.05f + n * 0.04f;
		abox(mb, Vector3(std::min(lo.x, hi.x), y0, std::min(lo.z, hi.z)), Vector3(std::max(lo.x, hi.x), y1, std::max(lo.z, hi.z)), K_RIB);
	}
}

} // namespace

void DPWorld::build_vehicles() {
	veh_vis_.clear();
	outpost_vis_.clear(); // their nodes go with content_
	veh_vis_.reserve(dp::VEH_MAX + 4);
	seen_roads_ = 0xFFFFFFFFu;
	if (veh_body_mesh_[0].is_null()) {
		if (m_vehicle_.is_null()) {
			m_vehicle_ = shader_mat(VEHICLE_SHADER);
			m_vehicle_->set_shader_parameter("noise_tex", look_.noise_texture());
		}
		for (int k = 0; k < VEH_KINDS; ++k) {
			veh_body_mesh_[k] = make_vehicle_body(k, m_vehicle_);
			veh_turret_mesh_[k] = make_vehicle_turret(k, m_vehicle_);
			veh_gun_mesh_[k] = make_vehicle_gun(k, m_vehicle_);
		}
		veh_wheel_mesh_ = make_wheel_mesh(m_vehicle_);
		m_track_ = shader_mat(TRACK_SHADER);
		m_track_->set_shader_parameter("col", K_TRACK);
		m_track_->set_shader_parameter("mud", K_MUD);
		m_track_->set_shader_parameter("pitch", TRACK_PITCH);
		veh_track_mesh_ = make_track_mesh(m_track_);
		veh_crew_mesh_ = make_crew_mesh(m_model_);
		// One soft shaft per vehicle between its two lamps (two overlapping cones stacked up into
		// hard wedges from above), faint: the light pool on the ground does the work.
		m_headbeam_ = shader_mat(BEAM_SHADER);
		m_headbeam_->set_shader_parameter("col", K_HEADLIGHT);
		m_headbeam_->set_shader_parameter("energy", 0.16f);
		m_headbeam_->set_shader_parameter("height", BEAM_LEN);
		m_headbeam_->set_shader_parameter("r0", 0.55f);
		m_headbeam_->set_shader_parameter("r1", BEAM_LEN * std::tan(BEAM_DEG * dp::DEG));
		m_headbeam_->set_shader_parameter("bound", BEAM_BOUND);
		m_headbeam_->set_shader_parameter("steps", 6);
		m_headbeam_->set_shader_parameter("dust", 0.3f);
		m_headbeam_->set_shader_parameter("noise_tex", look_.noise_texture());
		veh_beam_mesh_ = cylinder(BEAM_LEN * std::tan(BEAM_DEG * dp::DEG) * BEAM_BOUND, 0.55f * BEAM_BOUND, BEAM_LEN, m_headbeam_, 12);
	}
	// Hull / turret / gun / wheel batches carry custom data (lights, wreck, height, mud line).
	for (int k = 0; k < VEH_KINDS; ++k) {
		veh_body_mm_[k] = MMBatch();
		veh_body_mm_[k].init(content_, veh_body_mesh_[k], true, true, 4, true, true);
		veh_turret_mm_[k] = MMBatch();
		veh_turret_mm_[k].init(content_, veh_turret_mesh_[k], true, true, 4, true, true);
		veh_gun_mm_[k] = MMBatch();
		veh_gun_mm_[k].init(content_, veh_gun_mesh_[k], true, true, 4, true, true);
	}
	veh_wheel_mm_ = MMBatch();
	veh_wheel_mm_.init(content_, veh_wheel_mesh_, true, true, 32, true, true);
	veh_track_mm_ = MMBatch();
	veh_track_mm_.init(content_, veh_track_mesh_, false, true, 4, true, true);
	veh_crew_mm_ = MMBatch();
	veh_crew_mm_.init(content_, veh_crew_mesh_, false, true, 8, true, false);
	veh_flash_mm_ = MMBatch();
	veh_flash_mm_.init(content_, flash_mesh_, false, false, 8, true, false);
	veh_beam_mm_ = MMBatch();
	veh_beam_mm_.init(content_, veh_beam_mesh_, false, false, 8, true, false);
	Ref<SphereMesh> ball;
	ball.instantiate();
	ball->set_radius(1.0f);
	ball->set_height(2.0f);
	ball->set_radial_segments(10);
	ball->set_rings(5);
	ball->set_material(m_blast_);
	veh_impact_mm_ = MMBatch();
	veh_impact_mm_.init(content_, ball, true, false, 4, true, false);
	for (int i = 0; i < VEH_SPOTS; ++i) {
		SpotLight3D *l = memnew(SpotLight3D);
		l->set_color(K_HEADLIGHT);
		l->set_param(Light3D::PARAM_RANGE, 30.0f);
		l->set_param(Light3D::PARAM_ENERGY, 2.6f);
		l->set_param(Light3D::PARAM_SPOT_ANGLE, 34.0f);
		l->set_param(Light3D::PARAM_SPOT_ATTENUATION, 0.8f);
		l->set_shadow(false);
		l->set_visible(false);
		content_->add_child(l);
		veh_spot_[i] = l;
	}
	auto omni = [&](float range) {
		OmniLight3D *l = memnew(OmniLight3D);
		l->set_color(C_MUZZLE);
		l->set_param(Light3D::PARAM_RANGE, range);
		l->set_param(Light3D::PARAM_ENERGY, 0.0f);
		l->set_shadow(false);
		l->set_visible(false);
		content_->add_child(l);
		return l;
	};
	veh_flash_light_ = omni(14.0f);
	veh_impact_light_ = omni(18.0f);
	veh_impact_light_->set_color(hex(0xFFB45A));
}

// ---- Roads: drawn by the terrain shader from DPLook's road distance field (no decal mesh), which
// also folds the grass away on them and drops the trees on and beside them.

void DPWorld::rebuild_roads() {
	look_.set_roads(game_);
}

// ---- Garage / heavy hangar

void DPWorld::make_vehicle_bay_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	const bool hangar = s.kind == dp::Kind::HeavyHangar;
	const int q = (s.rotation / 2) % 4; // door side (core bay_point)
	const float yaw = dp::rotation_to_yaw(q * 2);
	const float W = static_cast<float>(q % 2 == 0 ? s.w : s.h) * dp::CELL; // across the doors
	const float D = static_cast<float>(q % 2 == 0 ? s.h : s.w) * dp::CELL; // depth
	const float hx = W * 0.5f, hz = D * 0.5f, t = 0.25f;
	const float wall_h = hangar ? 3.4f : 3.9f, door_h = hangar ? 3.4f : 3.35f;
	const uint32_t seed = static_cast<uint32_t>(s.x) * 73856093u ^ static_cast<uint32_t>(s.y) * 19349663u;
	Node3D *shell = memnew(Node3D);
	shell->set_rotation(Vector3(0, yaw, 0));
	root->add_child(shell);
	MeshBuilder mb, glow;
	// Slab, inside floor and the apron (expansion joints, oil stains).
	abox(mb, Vector3(-hx - 0.15f, -0.6f, -hz - 0.05f), Vector3(hx + 0.15f, 0.1f, hz + 0.1f), K_CONCRETE);
	abox(mb, Vector3(-hx + t, 0.1f, -hz + 0.05f), Vector3(hx - t, 0.12f, hz - t), K_CONCRETE_DK);
	// Short concrete threshold in front of the doors (the road / path the player lays meets it).
	const Color apron = vary(hex(0x6C6A64), seed, 0.03f);
	abox(mb, Vector3(-hx, -0.8f, -hz - 1.3f), Vector3(hx, 0.05f, -hz - 0.05f), apron);
	abox(mb, Vector3(-0.04f, 0.05f, -hz - 1.3f), Vector3(0.04f, 0.06f, -hz - 0.05f), K_CONCRETE_DK);
	for (int b = 0; b < 2; ++b) {
		const float bx = -hx + W * (b + 0.5f) / 2.0f;
		blob(mb, Vector3(bx + (hash01(seed + b) - 0.5f) * 0.8f, 0.125f, hz * 0.2f - hash01(seed + 5u + b) * hz * 0.5f), 0.45f + 0.3f * hash01(seed + 9u + b), 7, 0.35f,
				seed + 11u * b, hex(0x2E2D2A)); // oil stains on the bay floor
	}
	const float inner = hx - t; // doors share the front between the side piers and a centre pier
	const float dw = inner - 0.25f - 0.1f; // door width per bay
	if (!hangar) {
		// Garage: concrete plinth, corrugated steel walls, low gable roof, concrete door piers.
		const float plinth = 0.9f;
		abox(mb, Vector3(-hx, 0.1f, hz - t), Vector3(hx, plinth, hz), K_CONCRETE);
		mbox(mb, Vector3(hx - t, 0.1f, -hz), Vector3(hx, plinth, hz), K_CONCRETE);
		abox(mb, Vector3(-hx, plinth, hz - t), Vector3(hx, wall_h, hz), K_TIN);
		mbox(mb, Vector3(hx - t, plinth, -hz + 0.3f), Vector3(hx, wall_h, hz), K_TIN);
		ribs(mb, Vector3(-hx, 0, hz), Vector3(hx, 0, hz), plinth, wall_h, Vector3(0, 0, 1), 0.45f);
		ribs(mb, Vector3(hx, 0, -hz + 0.3f), Vector3(hx, 0, hz), plinth, wall_h, Vector3(1, 0, 0), 0.45f);
		ribs(mb, Vector3(-hx, 0, -hz + 0.3f), Vector3(-hx, 0, hz), plinth, wall_h, Vector3(-1, 0, 0), 0.45f);
		mbox(mb, Vector3(hx - 0.35f, 0.1f, -hz - 0.05f), Vector3(hx + 0.02f, wall_h, -hz + 0.35f), K_CONCRETE); // corner piers
		abox(mb, Vector3(-0.25f, 0.1f, -hz - 0.05f), Vector3(0.25f, wall_h, -hz + 0.35f), K_CONCRETE); // centre pier
		abox(mb, Vector3(-hx, door_h, -hz - 0.02f), Vector3(hx, wall_h, -hz + t), K_CONCRETE_LT); // lintel
		// Gable ends and roof (ridge along the depth), slight overhang.
		const float ridge = wall_h + 0.85f;
		for (int e = 0; e < 2; ++e) {
			const float z0 = e == 0 ? -hz : hz - t, z1 = z0 + t;
			hexk(mb, Vector3(-hx, wall_h, z0), Vector3(hx, wall_h, z0), Vector3(hx, wall_h, z1), Vector3(-hx, wall_h, z1), Vector3(-0.02f, ridge, z0), Vector3(0.02f, ridge, z0),
					Vector3(0.02f, ridge, z1), Vector3(-0.02f, ridge, z1), K_TIN);
		}
		for (int sd = -1; sd <= 1; sd += 2) {
			const float s1 = static_cast<float>(sd);
			const float xe = s1 * (hx + 0.35f), ye = wall_h - 0.12f;
			hexk(mb, Vector3(xe, ye, -hz - 0.35f), Vector3(0, ridge, -hz - 0.35f), Vector3(0, ridge, hz + 0.35f), Vector3(xe, ye, hz + 0.35f), Vector3(xe, ye + 0.1f, -hz - 0.35f),
					Vector3(0, ridge + 0.1f, -hz - 0.35f), Vector3(0, ridge + 0.1f, hz + 0.35f), Vector3(xe, ye + 0.1f, hz + 0.35f), vary(K_ROOF, seed + 20u + sd, 0.04f), true);
			for (int j = 1; j < 8; ++j) { // standing seams
				const float f = j / 8.0f;
				const float zz = -hz - 0.35f + (D + 0.7f) * f;
				hexk(mb, Vector3(xe, ye + 0.1f, zz - 0.03f), Vector3(0, ridge + 0.1f, zz - 0.03f), Vector3(0, ridge + 0.1f, zz + 0.03f), Vector3(xe, ye + 0.1f, zz + 0.03f),
						Vector3(xe, ye + 0.14f, zz - 0.03f), Vector3(0, ridge + 0.14f, zz - 0.03f), Vector3(0, ridge + 0.14f, zz + 0.03f), Vector3(xe, ye + 0.14f, zz + 0.03f), K_RIB);
			}
		}
		abox(mb, Vector3(-0.12f, ridge + 0.05f, -hz - 0.35f), Vector3(0.12f, ridge + 0.18f, hz + 0.35f), K_STEEL); // ridge cap
		prism(mb, Vector3(hx * 0.45f, wall_h + 0.42f, hz * 0.3f), 0.22f, 0.5f, 8, K_STEEL, K_GALV_DK); // roof vent
		// Side personnel door and a small window, downpipe at the front corner.
		abox(mb, Vector3(hx, 0.1f, hz - 2.2f), Vector3(hx + 0.06f, 2.1f, hz - 1.3f), K_OLIVE_DK);
		abox(mb, Vector3(hx, 1.5f, -0.6f), Vector3(hx + 0.05f, 2.3f, 0.6f), K_GLASS);
		tube(mb, Vector3(-hx - 0.12f, 0.1f, -hz + 0.1f), Vector3(-hx - 0.12f, wall_h, -hz + 0.1f), 0.06f, K_GALV_DK);
	} else {
		// Heavy hangar: arched corrugated steel vault on concrete side walls, framed every 2.5 m.
		const float plinth = 1.2f, rise = 2.6f;
		const int seg = 14;
		mbox(mb, Vector3(hx - t, 0.1f, -hz), Vector3(hx, plinth, hz), K_CONCRETE);
		mbox(mb, Vector3(hx - t + 0.03f, plinth, -hz), Vector3(hx - 0.03f, wall_h, hz), K_HANGAR);
		ribs(mb, Vector3(hx, 0, -hz), Vector3(hx, 0, hz), plinth, wall_h, Vector3(1, 0, 0), 0.5f);
		ribs(mb, Vector3(-hx, 0, -hz), Vector3(-hx, 0, hz), plinth, wall_h, Vector3(-1, 0, 0), 0.5f);
		auto arch = [&](float f, float r) { // f 0..1 across, point on the arch (outer radius scale r)
			const float a = dp::PI * (1.0f - f);
			return Vector2(std::cos(a) * hx * r, wall_h + std::sin(a) * rise * r);
		};
		for (int i = 0; i < seg; ++i) {
			const Vector2 p0 = arch(static_cast<float>(i) / seg, 1.0f), p1 = arch(static_cast<float>(i + 1) / seg, 1.0f);
			const Vector2 q0 = arch(static_cast<float>(i) / seg, 0.97f), q1 = arch(static_cast<float>(i + 1) / seg, 0.97f);
			const Color c = (i & 1) ? K_HANGAR : vary(K_HANGAR, seed + i, 0.04f) * 0.9f;
			hexk(mb, Vector3(q0.x, q0.y, -hz - 0.2f), Vector3(q1.x, q1.y, -hz - 0.2f), Vector3(q1.x, q1.y, hz + 0.2f), Vector3(q0.x, q0.y, hz + 0.2f),
					Vector3(p0.x, p0.y, -hz - 0.2f), Vector3(p1.x, p1.y, -hz - 0.2f), Vector3(p1.x, p1.y, hz + 0.2f), Vector3(p0.x, p0.y, hz + 0.2f), c);
			for (int fz = 0; fz <= 4; ++fz) { // arch frames
				const float z = -hz - 0.1f + (D + 0.2f) * fz / 4.0f;
				const Vector2 o0 = arch(static_cast<float>(i) / seg, 1.025f), o1 = arch(static_cast<float>(i + 1) / seg, 1.025f);
				hexk(mb, Vector3(p0.x, p0.y, z - 0.08f), Vector3(p1.x, p1.y, z - 0.08f), Vector3(p1.x, p1.y, z + 0.08f), Vector3(p0.x, p0.y, z + 0.08f), Vector3(o0.x, o0.y, z - 0.08f),
						Vector3(o1.x, o1.y, z - 0.08f), Vector3(o1.x, o1.y, z + 0.08f), Vector3(o0.x, o0.y, z + 0.08f), K_RIB);
			}
			// End walls: front above the doors, back full height.
			for (int e = 0; e < 2; ++e) {
				const float z0 = e == 0 ? -hz : hz - t, z1 = z0 + t;
				const float yb = e == 0 ? door_h : 0.1f;
				hexk(mb, Vector3(q0.x, yb, z0), Vector3(q1.x, yb, z0), Vector3(q1.x, yb, z1), Vector3(q0.x, yb, z1), Vector3(q0.x, q0.y, z0), Vector3(q1.x, q1.y, z0),
						Vector3(q1.x, q1.y, z1), Vector3(q0.x, q0.y, z1), e == 0 ? K_CONCRETE : K_HANGAR);
			}
		}
		abox(mb, Vector3(-hx, 0.1f, hz - t), Vector3(hx, wall_h, hz), K_HANGAR);
		mbox(mb, Vector3(hx - 0.3f, 0.1f, -hz - 0.05f), Vector3(hx + 0.02f, door_h, -hz + 0.35f), K_CONCRETE); // piers
		abox(mb, Vector3(-0.25f, 0.1f, -hz - 0.05f), Vector3(0.25f, door_h, -hz + 0.35f), K_CONCRETE);
		abox(mb, Vector3(-hx + 0.3f, door_h - 0.1f, -hz - 0.1f), Vector3(hx - 0.3f, door_h + 0.3f, -hz + 0.1f), K_CONCRETE_DK); // header beam
		prism(mb, Vector3(0, wall_h + rise - 0.05f, hz * 0.4f), 0.3f, 0.45f, 8, K_STEEL, K_GALV_DK); // ventilator
		prism(mb, Vector3(0, wall_h + rise - 0.05f, -hz * 0.3f), 0.3f, 0.45f, 8, K_STEEL, K_GALV_DK);
		abox(mb, Vector3(hx, 0.1f, hz - 2.4f), Vector3(hx + 0.06f, 2.1f, hz - 1.5f), K_OLIVE_DK); // personnel door
	}
	// Door housings (roll drums) and guide rails on the facade.
	for (int b = 0; b < 2; ++b) {
		const float bx = b == 0 ? -(0.25f + inner) * 0.5f : (0.25f + inner) * 0.5f;
		abox(mb, Vector3(bx - dw * 0.5f - 0.08f, door_h, -hz - 0.42f), Vector3(bx + dw * 0.5f + 0.08f, door_h + 0.42f, -hz + 0.02f), K_RIB);
		abox(mb, Vector3(bx - dw * 0.5f - 0.1f, 0.1f, -hz - BAY_DOOR_Z - 0.1f), Vector3(bx - dw * 0.5f, door_h, -hz + 0.02f), K_STEEL);
		abox(mb, Vector3(bx + dw * 0.5f, 0.1f, -hz - BAY_DOOR_Z - 0.1f), Vector3(bx + dw * 0.5f + 0.1f, door_h, -hz + 0.02f), K_STEEL);
	}
	// Floodlight above the centre pier (lens glows only while lit).
	const float fy = (hangar ? door_h + 1.1f : wall_h - 0.05f);
	abox(mb, Vector3(-0.08f, fy - 0.1f, -hz - 0.3f), Vector3(0.08f, fy + 0.05f, -hz), K_STEEL);
	abox(mb, Vector3(-0.3f, fy - 0.12f, -hz - 0.62f), Vector3(0.3f, fy + 0.16f, -hz - 0.3f), K_DARK);
	abox(glow, Vector3(-0.25f, fy - 0.14f, -hz - 0.58f), Vector3(0.25f, fy - 0.11f, -hz - 0.34f), Color(1, 1, 1), true);
	add_mesh(shell, mb.build(m_model_), Vector3());
	v.flood_lamp = add_mesh(shell, glow.build(glow_mat(hex(0xFFD9A0), 4.0f)), Vector3());
	v.flood_lamp->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.flood_lamp->set_visible(false);
	v.flood = memnew(SpotLight3D);
	v.flood->set_color(C_SODIUM);
	v.flood->set_param(Light3D::PARAM_RANGE, 18.0f);
	v.flood->set_param(Light3D::PARAM_ENERGY, 3.0f);
	v.flood->set_param(Light3D::PARAM_SPOT_ANGLE, 55.0f);
	v.flood->set_shadow(false);
	v.flood->set_visible(false);
	v.flood->set_position(Vector3(0, fy - 0.2f, -hz - 0.5f));
	v.flood->set_rotation(Vector3(-1.0f, 0, 0)); // down onto the apron
	shell->add_child(v.flood);
	// Roll-up doors: pivot at the top of the opening, scaled up into the drum as they open.
	const Ref<ArrayMesh> door_mesh = make_rollup_door(dw, door_h - 0.1f, m_model_);
	const dp::Vec2 c = s.center();
	const float cs = std::cos(yaw), sn = std::sin(yaw);
	for (int b = 0; b < dp::VEH_BAYS && b < 2; ++b) {
		const dp::Vec2 bp = game_.bay_point(s, b);
		const float dx = bp.x - c.x, dz = bp.y - c.y;
		const float lx = dx * cs - dz * sn; // world -> shell local (inverse yaw)
		const float bx = lx < 0.0f ? -(0.25f + inner) * 0.5f : (0.25f + inner) * 0.5f;
		Node3D *door = memnew(Node3D);
		door->set_position(Vector3(bx, door_h, -hz - BAY_DOOR_Z));
		shell->add_child(door);
		add_mesh(door, door_mesh, Vector3());
		v.bay_door[b] = door;
		v.bay_door_t[b] = 0.0f;
	}
}

void DPWorld::update_vehicle_bay_visual(StructVisual &v, const dp::Structure &s, int index, float real_dt) {
	const float D = static_cast<float>(((s.rotation / 2) % 2 == 0) ? s.h : s.w) * dp::CELL;
	bool moving = false;
	for (int b = 0; b < 2; ++b) {
		if (!v.bay_door[b]) {
			continue;
		}
		// Open while the bay's vehicle is near and not parked inside (driving in or out).
		bool open = false;
		const int id = game_.bay_vehicle(index, b);
		if (const dp::Vehicle *veh = id ? game_.vehicle(id) : nullptr) {
			const dp::Vec2 bp = game_.bay_point(s, b);
			const float dx = veh->x - bp.x, dy = veh->y - bp.y;
			const bool parked_in = veh->in_bay && veh->state == dp::VehState::Parked;
			open = veh->alive() && !parked_in && dx * dx + dy * dy < (D * 0.5f + 12.0f) * (D * 0.5f + 12.0f);
			moving = moving || (open && std::abs(veh->speed) > 0.2f);
		}
		const float target = open ? 1.0f : 0.0f;
		float &t = v.bay_door_t[b];
		if (t != target) {
			const float step = real_dt * static_cast<float>(std::max(1.0, time_scale_)) * 0.9f;
			t = open ? std::min(1.0f, t + step) : std::max(0.0f, t - step);
			v.bay_door[b]->set_scale(Vector3(1.0f, std::max(0.03f, 1.0f - 0.97f * t), 1.0f));
		}
		moving = moving || (t > 0.0f && t < 1.0f);
	}
	// Floodlight: off at night (blackout) unless a vehicle is moving through the doors.
	const bool lit = game_.clock.is_night() && moving;
	if (v.flood && v.flood->is_visible() != lit) {
		v.flood->set_visible(lit);
		v.flood_lamp->set_visible(lit);
	}
}

// ---- Vehicles

void DPWorld::update_vehicle_visuals(float real_dt) {
	if (seen_roads_ != game_.roads_version()) {
		seen_roads_ = game_.roads_version();
		rebuild_roads();
	}
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	const float follow = std::min(1.0f, real_dt * 8.0f);
	for (VehVisual &vv : veh_vis_) {
		vv.seen = false;
	}
	const std::vector<dp::Vehicle> &vehs = game_.vehicles();
	const int nv = static_cast<int>(vehs.size());
	const bool night = game_.clock.is_night();
	const float mid_m = 0.5f * static_cast<float>(dp::MAP_W) * dp::CELL;
	Vector3 focus(mid_m, 0, mid_m);
	if (Viewport *vp = get_viewport()) {
		if (Camera3D *cam = vp->get_camera_3d()) {
			const Transform3D xf = cam->get_global_transform();
			const Vector3 fwd = -xf.basis.get_column(2);
			focus = fwd.y < -0.05f ? xf.origin + fwd * ((ground(xf.origin.x, xf.origin.z) - xf.origin.y) / fwd.y) : xf.origin;
		}
	}
	// Upper bounds first (begin() only grows buffers); real counts are set before end().
	float *pb[VEH_KINDS], *pt[VEH_KINDS], *pg[VEH_KINDS];
	int nb[VEH_KINDS] = {}, ntu[VEH_KINDS] = {}, ng[VEH_KINDS] = {};
	for (int k = 0; k < VEH_KINDS; ++k) {
		pb[k] = veh_body_mm_[k].begin(nv);
		pt[k] = veh_turret_mm_[k].begin(nv);
		pg[k] = veh_gun_mm_[k].begin(nv);
	}
	float *pw = veh_wheel_mm_.begin(nv * VEH_WHEELS_MAX);
	float *ptr = veh_track_mm_.begin(nv);
	float *pc = veh_crew_mm_.begin(nv);
	float *pf = veh_flash_mm_.begin(nv);
	float *pbm = veh_beam_mm_.begin(nv * 2);
	float *pi = veh_impact_mm_.begin(nv);
	int nw = 0, ntr = 0, nc = 0, nf = 0, nbm = 0, ni = 0;
	const dp::Vehicle *flash_src = nullptr;
	Vector3 flash_at;
	float flash_best = 0.0f;
	const dp::Vehicle *impact_src = nullptr;
	// Headlight spot candidates (lit vehicles): the nearest to the camera focus get the pooled lights.
	struct SpotCand {
		float d2;
		Transform3D xf;
	};
	SpotCand cands[dp::VEH_MAX + 8];
	int ncand = 0;
	const bool fx_on = fx_.ready() && sim_dt > 0.0f;
	auto write_custom = [](float *p, int off, float a, float b, float c, float d) {
		p[off] = a;
		p[off + 1] = b;
		p[off + 2] = c;
		p[off + 3] = d;
	};
	for (const dp::Vehicle &veh : vehs) {
		VehVisual *vv = nullptr;
		for (VehVisual &e : veh_vis_) {
			if (e.id == veh.id) {
				vv = &e;
				break;
			}
		}
		if (!vv) {
			veh_vis_.push_back(VehVisual());
			vv = &veh_vis_.back();
			vv->id = veh.id;
		}
		vv->seen = true;
		const int k = std::clamp(static_cast<int>(veh.kind), 0, VEH_KINDS - 1);
		const bool alive = veh.alive();
		const dp::Vec2 f = dp::yaw_dir(veh.yaw);
		// Parked in its bay (core parks it facing the doors): turret straight ahead, the tank's gun
		// at a slight travel elevation, and the hull drawn back towards the rear wall as far as it
		// fits, so the barrel stays behind the shut door (playtest 3f: it poked through).
		bool bay_park = false;
		float bay_shift = 0.0f;
		if (alive && veh.in_bay && veh.state == dp::VehState::Parked && veh.home >= 0 && veh.home < static_cast<int>(game_.structures.size())) {
			const dp::Structure &hs = game_.structures[static_cast<size_t>(veh.home)];
			if (hs.kind == dp::Kind::Garage || hs.kind == dp::Kind::HeavyHangar) {
				bay_park = true;
				const float hz = static_cast<float>(((hs.rotation / 2) % 2 == 0) ? hs.h : hs.w) * dp::CELL * 0.5f;
				const float elev = k == 3 ? VEH_PARK_ELEV : 0.0f;
				const float muzzle_fwd = -(VEH_TURRET_Z[k] + VEH_TRUNNION_Z[k]) + VEH_MUZZLE[k] * std::cos(elev);
				const float fwd = std::max(VEH_LEN[k] * 0.5f, muzzle_fwd);
				const float room_back = std::max(0.0f, hz - 0.3f - VEH_LEN[k] * 0.5f);
				bay_shift = std::clamp(fwd - (hz + BAY_DOOR_CLEAR), 0.0f, room_back);
			}
		}
		const float vx = veh.x - f.x * bay_shift, vy = veh.y - f.y * bay_shift;
		// Motion state: smoothed acceleration and yaw rate (game time), steering from the turn rate.
		if (!vv->init) {
			vv->init = true;
			vv->prev_speed = veh.speed;
			vv->prev_yaw = veh.yaw;
		}
		if (sim_dt > 0.0f) {
			const float acc = std::clamp((veh.speed - vv->prev_speed) / sim_dt, -8.0f, 8.0f);
			const float yr = std::clamp(dp::wrap_angle(veh.yaw - vv->prev_yaw) / sim_dt, -2.0f, 2.0f);
			vv->accel += (acc - vv->accel) * std::min(1.0f, sim_dt * 4.0f);
			vv->yaw_rate += (yr - vv->yaw_rate) * std::min(1.0f, sim_dt * 5.0f);
			vv->prev_speed = veh.speed;
			vv->prev_yaw = veh.yaw;
		}
		const WheelSet &ws = VEH_WHEELS[k];
		const float wheelbase = ws.z[ws.axles - 1] - ws.z[0];
		const float steer_t = alive && veh.speed > 0.3f ? std::clamp(std::atan(vv->yaw_rate * wheelbase / std::max(veh.speed, 1.0f)), -0.55f, 0.55f) : vv->steer;
		vv->steer += (steer_t - vv->steer) * std::min(1.0f, real_dt * 6.0f);
		// Body on springs: nose up when accelerating, dips when braking, leans out of the turn;
		// tracked hulls barely move. Integrated in game time (frozen while paused), small steps.
		const float soft = k == 3 ? 0.35f : (k == 2 ? 0.7f : 1.0f);
		const float tp = alive ? std::clamp(vv->accel * 0.014f * soft, -0.05f, 0.05f) : 0.0f;
		const float tr = alive ? std::clamp(-vv->yaw_rate * veh.speed * 0.014f * soft, -0.06f, 0.06f) : 0.0f;
		for (float left = std::min(sim_dt, 0.25f); left > 1e-5f;) { // capped: a long stall must not run hundreds of sub-steps
			const float h = std::min(left, 1.0f / 60.0f);
			left -= h;
			const float w = 9.0f, z2 = 2.0f * 0.35f * w;
			vv->dpitch_v += (w * w * (tp - vv->dpitch) - z2 * vv->dpitch_v) * h;
			vv->droll_v += (w * w * (tr - vv->droll) - z2 * vv->droll_v) * h;
			vv->dpitch += vv->dpitch_v * h;
			vv->droll += vv->droll_v * h;
			vv->recoil = std::max(0.0f, vv->recoil - h * (k == 3 ? 1.6f : 7.0f));
		}
		// Hull: position, yaw, pitch / roll from the ground under the nose, tail and sides (smoothed).
		const float hl = VEH_LEN[k] * 0.45f, hw = VEH_WID[k] * 0.45f;
		const float g_front = ground(vx + f.x * hl, vy + f.y * hl), g_back = ground(vx - f.x * hl, vy - f.y * hl);
		const float rx = -f.y, ry = f.x; // right of the nose
		const float g_right = ground(vx + rx * hw, vy + ry * hw), g_left = ground(vx - rx * hw, vy - ry * hw);
		const float pitch = std::atan2(g_front - g_back, 2.0f * hl);
		const float roll = std::atan2(g_right - g_left, 2.0f * hw);
		vv->pitch += (pitch - vv->pitch) * follow;
		vv->roll += (roll - vv->roll) * follow;
		if (alive) {
			vv->dist += veh.speed * sim_dt;
		}
		const float wreck_tilt = alive ? 0.0f : 0.05f;
		const Basis bh = Basis::from_euler(Vector3(vv->pitch + vv->dpitch, veh.yaw, vv->roll + vv->droll + wreck_tilt));
		const Vector3 ph(vx, 0.25f * (g_front + g_back + g_left + g_right) - (alive ? 0.0f : 0.12f), vy);
		const Transform3D th(bh, ph);
		const float tone = 0.94f + 0.1f * hash01(static_cast<uint32_t>(veh.id) * 2654435761u);
		const Color col = alive ? Color(tone, tone, tone, 1.0f) : Color(0.42f, 0.4f, 0.38f, 1.0f);
		const bool lit = alive && night && veh.lights && !(veh.in_bay && veh.state == dp::VehState::Parked);
		// Lamps channel: + 2 while the engine runs (the paint shader's thermal view warms the hull).
		const bool running = alive && veh.state != dp::VehState::Parked;
		const float lamps = (lit ? 1.0f : 0.0f) + (running ? 2.0f : 0.0f), wreck = alive ? 0.0f : 1.0f;
		const float th_y = vehicle_turret_height(veh.kind);
		float *p = pb[k] + nb[k]++ * veh_body_mm_[k].stride();
		put_basis(p, th.basis, th.origin);
		put_color(p, col);
		write_custom(p, 16, lamps, wreck, 0.0f, VEH_MUD[k]);
		// Turret (yaw relative to the hull) and gun (pitch, run-back after a shot); a wreck's turret
		// is knocked askew.
		const float tyaw = bay_park ? 0.0f : (alive ? dp::wrap_angle(veh.turret_yaw - veh.yaw) : dp::wrap_angle(veh.turret_yaw - veh.yaw) + 0.35f);
		const Transform3D tt = th * Transform3D(Basis(Vector3(0, 1, 0), tyaw), Vector3(0, th_y, VEH_TURRET_Z[k]));
		const float gun_up = k == 6 ? std::clamp(veh.post.up * 3.0f - 0.6f, 0.0f, 1.0f) : 1.0f; // an outpost sets its gun up on the spot
		p = pt[k] + ntu[k]++ * veh_turret_mm_[k].stride();
		put_basis(p, tt.basis.scaled_local(Vector3(gun_up, gun_up, gun_up)), tt.origin);
		put_color(p, col);
		write_custom(p, 16, lamps, wreck, th_y, VEH_MUD[k]);
		const float gp = bay_park ? (k == 3 ? VEH_PARK_ELEV : 0.0f) : (alive ? veh.turret_pitch : -0.14f);
		const float rb = VEH_RECOIL[k] * vv->recoil * vv->recoil * (3.0f - 2.0f * vv->recoil); // fast back, eased return
		const Transform3D tg = tt * Transform3D(Basis(Vector3(1, 0, 0), gp), Vector3(0, 0, VEH_TRUNNION_Z[k] + rb));
		p = pg[k] + ng[k]++ * veh_gun_mm_[k].stride();
		put_basis(p, tg.basis.scaled_local(Vector3(gun_up, gun_up, gun_up)), tg.origin);
		put_color(p, col);
		write_custom(p, 16, lamps, wreck, th_y, VEH_MUD[k]);
		vv->muzzle = tg.xform(Vector3(0, k == 4 ? 0.58f : 0.0f, -VEH_MUZZLE[k]));
		vv->coax = k == 3 ? tg.xform(VEH_COAX) : vv->muzzle;
		vv->has_muzzle = true;
		// Wheels spin with the distance driven, front axles steer, each wheel follows the ground
		// under it within the suspension travel (tank: road wheels, idler and sprocket behind the skirts).
		for (int a = 0; a < ws.axles + (k == 3 ? 2 : 0); ++a) {
			float z, y, r;
			if (a < ws.axles) {
				z = ws.z[a];
				y = ws.y;
				r = ws.r;
			} else {
				z = a == ws.axles ? -3.22f : 3.18f;
				y = a == ws.axles ? 0.62f : 0.6f;
				r = a == ws.axles ? 0.3f : 0.34f;
			}
			const float steer_k = k == 3 ? 0.0f : (a == 0 ? 1.0f : (k == 2 && a == 1 ? 0.55f : 0.0f));
			const Basis spin = Basis(Vector3(1, 0, 0), -vv->dist / r).scaled(Vector3(ws.w, r, r));
			for (int sd = -1; sd <= 1; sd += 2) {
				float off = 0.0f;
				if (k != 3 && alive) {
					const int wi = a * 2 + (sd > 0 ? 1 : 0);
					const Vector3 cp = th.xform(Vector3(sd * ws.x, 0.0f, z));
					const float want = std::clamp(ground(cp.x, cp.z) - cp.y, -VEH_SUSP_TRAVEL, VEH_SUSP_TRAVEL);
					vv->wheel_off[wi] += (want - vv->wheel_off[wi]) * std::min(1.0f, real_dt * 14.0f);
					off = vv->wheel_off[wi];
				}
				const Basis bw = steer_k != 0.0f ? Basis(Vector3(0, 1, 0), vv->steer * steer_k) * spin : spin;
				const Transform3D tw = th * Transform3D(bw, Vector3(sd * ws.x, y + off, z));
				p = pw + nw++ * veh_wheel_mm_.stride();
				put_basis(p, tw.basis, tw.origin);
				put_color(p, col);
				write_custom(p, 16, 0.0f, wreck, 1.0f, 1.45f);
			}
		}
		if (k == 3) {
			p = ptr + ntr++ * veh_track_mm_.stride();
			put_basis(p, th.basis, th.origin);
			const float ph01 = vv->dist / TRACK_PITCH;
			p[12] = ph01 - std::floor(ph01);
			p[13] = alive ? 0.0f : 1.0f;
			p[14] = 0.0f;
			p[15] = 0.0f;
		}
		// Crew figure (gunner / commander) while the vehicle is alive.
		if (alive && VEH_CREW[k].y < 50.0f) {
			const Transform3D tc = tt * Transform3D(Basis(), VEH_CREW[k]);
			p = pc + nc++ * veh_crew_mm_.stride();
			put_basis(p, tc.basis, tc.origin);
		}
		// Muzzle flash: a new shot re-rolls the flash shape; the tank's main gun flash is big. Each
		// shot also blows smoke from the muzzle (by weapon size) and runs the gun back; the tank gun
		// rocks the hull and kicks dust off the ground in front.
		const bool main_flash = alive && veh.gun_flash > 0.0f;
		const bool small_flash = alive && veh.flash > 0.0f;
		const bool new_main = main_flash && veh.gun_flash > vv->last_gun_flash;
		const bool new_small = small_flash && veh.flash > vv->last_flash;
		if (new_main || new_small) {
			const uint32_t hsh = static_cast<uint32_t>(veh.id * 2654435761u) ^ static_cast<uint32_t>(anim_time_ * 1000.0f);
			vv->flash_rot = hash01(hsh + 1u) * dp::PI;
			vv->flash_scale = 0.8f + 0.4f * hash01(hsh);
			const Vector3 gdir = -tg.basis.get_column(2).normalized();
			if (new_main) {
				vv->recoil = 1.0f;
				const float rel = tyaw;
				vv->dpitch_v += 0.35f * std::cos(rel);
				vv->droll_v += 0.25f * std::sin(rel);
				if (fx_.ready()) {
					if (k == 4) { // rocket: the blast comes out of the back of the pod
						fx_.rocket_launch(vv->muzzle, tg.xform(Vector3(0, 0.6f, 0.6f)), gdir, ground(vx, vy));
					} else {
						fx_.muzzle_blast(vv->muzzle, gdir, 2, ground(vv->muzzle.x, vv->muzzle.z));
					}
				}
			} else {
				if (k != 3) {
					vv->recoil = 1.0f;
				}
				if (fx_.ready()) {
					fx_.muzzle_blast(k == 3 ? vv->coax : vv->muzzle, gdir, k == 2 ? 1 : 0, 0.0f);
				}
			}
		}
		vv->last_flash = veh.flash;
		vv->last_gun_flash = veh.gun_flash;
		if (main_flash || small_flash) {
			const bool coax = k == 3 && !main_flash;
			const float sc = main_flash ? 3.0f * vv->flash_scale : (k == 2 ? 1.3f : 0.8f) * vv->flash_scale;
			const Vector3 at = coax ? vv->coax : vv->muzzle;
			const Basis bf = (tg.basis * Basis(Vector3(0, 0, 1), vv->flash_rot)).scaled_local(Vector3(sc, sc, sc));
			p = pf + nf++ * veh_flash_mm_.stride();
			put_basis(p, bf, at + tg.basis.get_column(2) * -0.02f);
			const float pri = main_flash ? 10.0f + veh.gun_flash : veh.flash;
			if (pri > flash_best) {
				flash_best = pri;
				flash_src = &veh;
				flash_at = at;
			}
		}
		// Shell / 30 mm impact flash at the last splash point.
		const float imp_life = k == 3 ? 0.3f : 0.15f;
		if (alive && veh.impact_t < imp_life && (k == 3 || k == 2)) {
			const float fr = veh.impact_t / imp_life;
			const float r0 = (k == 3 ? 1.2f + 3.0f * std::sqrt(fr) : 0.4f + 0.9f * std::sqrt(fr));
			p = pi + ni++ * veh_impact_mm_.stride();
			put_yaw(p, 0.0f, Vector3(r0, r0 * 0.7f, r0), world_pos(veh.impact_x, veh.impact_y, 0.4f + 0.6f * fr));
			put_color(p, Color(1.0f, 0.75f - 0.35f * fr, 0.35f - 0.2f * fr, (1.0f - fr) * (1.0f - fr)));
			if (!impact_src || veh.impact_t < impact_src->impact_t) {
				impact_src = &veh;
			}
		}
		// Headlights: the lamps glow in the paint shader (custom.x); two soft cones; spot lights
		// for the lit vehicles nearest the camera (assigned below).
		if (lit) {
			const Basis bb = bh * Basis(Vector3(1, 0, 0), -dp::PI * 0.5f - 0.1f);
			const Vector3 lp = th.xform(Vector3(0.0f, VEH_LAMP[k].y, VEH_LAMP[k].z));
			p = pbm + nbm++ * veh_beam_mm_.stride();
			put_basis(p, bb, lp + bb.get_column(1) * (BEAM_LEN * 0.5f));
			if (ncand < dp::VEH_MAX + 8) {
				cands[ncand++] = { (ph - focus).length_squared(),
					Transform3D(bh * Basis(Vector3(1, 0, 0), -0.14f), th.xform(Vector3(0, VEH_LAMP[k].y + 0.2f, VEH_LAMP[k].z - 0.1f))) };
			}
		}
		// Exhaust, dust, tyre / track prints (pooled fx; game time, so nothing while paused).
		if (fx_on && alive && !veh.in_bay) {
			const Vector3 fwd3 = -th.basis.get_column(2).normalized();
			if (game_.vehicle_engine_on(veh)) {
				const float load = std::clamp(std::max(vv->accel, 0.0f) / 1.2f + veh.speed / 12.0f * 0.35f, 0.0f, 1.0f);
				vv->exhaust_acc += sim_dt * (1.5f + 9.0f * load);
				for (int i = 0; i < 2 && vv->exhaust_acc >= 1.0f; ++i) {
					vv->exhaust_acc -= 1.0f;
					fx_.exhaust(th.xform(VEH_EXHAUST[k]), th.basis.xform(VEH_EXHAUST_DIR[k]).normalized() * (1.0f + 2.0f * load) + fwd3 * (0.5f * veh.speed), load);
				}
				vv->exhaust_acc = std::min(vv->exhaust_acc, 1.0f);
			}
			const int cx = static_cast<int>(vx / dp::CELL), cy = static_cast<int>(vy / dp::CELL);
			const dp::TerrainMap &tm = game_.terrain;
			if (tm.in_bounds(cx, cy) && veh.speed > 0.3f) {
				const dp::Terrain ter = tm.at(cx, cy);
				const int road = game_.road_at(cy * tm.w + cx);
				const bool soft_ground = ter != dp::Terrain::Water && road < 2;
				if (soft_ground) {
					const bool sand = ter == dp::Terrain::Sand;
					const float wx = k == 3 ? TRACK_X : ws.x;
					// Dust behind the rear wheels / tracks: more with speed, less on gravel and at night.
					if (veh.speed > 1.2f) {
						const float rate = veh.speed * 1.1f * (night ? 0.45f : 1.0f) * (road == 1 ? 0.6f : 1.0f) * (sand ? 1.3f : 1.0f) * (k == 3 ? 1.4f : 1.0f);
						vv->dust_acc += sim_dt * rate;
						for (int i = 0; i < 3 && vv->dust_acc >= 1.0f; ++i) {
							vv->dust_acc -= 1.0f;
							const float sd = hash01(static_cast<uint32_t>(vv->dist * 97.0f) + static_cast<uint32_t>(i) * 7u) < 0.5f ? -1.0f : 1.0f;
							const Vector3 at = th.xform(Vector3(sd * wx, 0.6f, VEH_REAR[k] + 0.3f));
							const Vector3 side = th.basis.get_column(0).normalized() * sd;
							const float sz = (0.9f + 0.07f * veh.speed) * (k == 3 ? 1.4f : 1.0f);
							fx_.dust_trail(at, -fwd3 * (veh.speed * 0.3f) + Vector3(0, 0.8f, 0) + side * 0.6f, sz, 0.3f + 0.25f * std::min(1.0f, veh.speed / 10.0f));
						}
						vv->dust_acc = std::min(vv->dust_acc, 1.0f);
					} else {
						vv->dust_acc = 0.0f;
					}
					// Prints: one segment per side every 2.4 m (a little overlap), laid over the stretch just
					// driven; the grass along them is pressed flat (DPLook trample map, springs back).
					vv->mark_d += veh.speed * sim_dt;
					if (vv->mark_d >= MARK_STEP) {
						vv->mark_d = std::fmod(vv->mark_d, MARK_STEP);
						const bool grass = ter == dp::Terrain::Grass || ter == dp::Terrain::Forest;
						const float strength = sand ? 1.0f : (road == 1 ? 0.6f : (grass ? 0.85f : 0.9f));
						const float width = k == 3 ? TRACK_W : ws.w * (k == 2 ? 1.1f : 1.0f);
						for (int sd = -1; sd <= 1; sd += 2) {
							const Vector3 at = th.xform(Vector3(sd * wx, 0.0f, VEH_REAR[k] + 0.5f * MARK_STEP));
							fx_.track_mark(at, fwd3, width, MARK_STEP + 0.4f, k == 3 ? DPFx::MARK_TRACK : DPFx::MARK_TYRE, strength);
							if (road == 0) {
								const float tr = 0.5f * width + 0.25f;
								for (int q = -1; q <= 1; ++q) {
									const Vector3 c = at + fwd3 * (0.8f * static_cast<float>(q));
									look_.trample(c.x, c.z, tr, k >= 2 ? 1.0f : 0.8f);
								}
							}
						}
					}
				}
			}
		}
	}
	// Spot lights to the lit vehicles nearest the camera focus (count by graphics quality).
	const int spots = std::min(VEH_SPOTS, VEH_SPOTS_Q[std::clamp(look_.quality(), 0, 3)]);
	int nspot = 0;
	for (; nspot < spots && nspot < ncand; ++nspot) {
		int best = nspot;
		for (int j = nspot + 1; j < ncand; ++j) {
			if (cands[j].d2 < cands[best].d2) {
				best = j;
			}
		}
		std::swap(cands[nspot], cands[best]);
		SpotLight3D *sl = veh_spot_[nspot];
		sl->set_transform(cands[nspot].xf);
		if (!sl->is_visible()) {
			sl->set_visible(true);
		}
	}
	for (int i = nspot; i < VEH_SPOTS; ++i) {
		if (veh_spot_[i] && veh_spot_[i]->is_visible()) {
			veh_spot_[i]->set_visible(false);
		}
	}
	for (int k = 0; k < VEH_KINDS; ++k) {
		veh_body_mm_[k].count = nb[k];
		veh_body_mm_[k].end();
		veh_turret_mm_[k].count = ntu[k];
		veh_turret_mm_[k].end();
		veh_gun_mm_[k].count = ng[k];
		veh_gun_mm_[k].end();
	}
	veh_wheel_mm_.count = nw;
	veh_wheel_mm_.end();
	veh_track_mm_.count = ntr;
	veh_track_mm_.end();
	veh_crew_mm_.count = nc;
	veh_crew_mm_.end();
	veh_flash_mm_.count = nf;
	veh_flash_mm_.end();
	veh_beam_mm_.count = nbm;
	veh_beam_mm_.end();
	veh_impact_mm_.count = ni;
	veh_impact_mm_.end();
	// Pooled lights: one for the brightest muzzle flash, one for the newest shell impact.
	const bool fl = flash_src != nullptr;
	if (fl) {
		const bool big = flash_src->gun_flash > 0.0f;
		veh_flash_light_->set_position(flash_at);
		veh_flash_light_->set_param(Light3D::PARAM_RANGE, big ? 22.0f : 9.0f);
		veh_flash_light_->set_param(Light3D::PARAM_ENERGY, big ? 10.0f : 3.5f);
	}
	if (veh_flash_light_->is_visible() != fl) {
		veh_flash_light_->set_visible(fl);
	}
	const bool il = impact_src != nullptr;
	if (il) {
		const float big = impact_src->kind == dp::VehicleKind::Mbt ? 1.0f : 0.4f;
		veh_impact_light_->set_position(world_pos(impact_src->impact_x, impact_src->impact_y, 1.5f));
		veh_impact_light_->set_param(Light3D::PARAM_ENERGY, 8.0f * big * (1.0f - impact_src->impact_t / 0.3f));
	}
	if (veh_impact_light_->is_visible() != il) {
		veh_impact_light_->set_visible(il);
	}
	// Vehicle tracers start at the drawn muzzle (main gun or coax).
	for (Tracer &tr : tracers_) {
		if (tr.snapped || tr.veh == 0) {
			continue;
		}
		tr.snapped = true;
		for (const VehVisual &e : veh_vis_) {
			if (e.id != tr.veh || !e.has_muzzle) {
				continue;
			}
			const Vector3 end = tr.origin + tr.dir * tr.length;
			const Vector3 from = tr.coax ? e.coax : e.muzzle;
			const Vector3 span = end - from;
			const float len = span.length();
			if (len > 0.5f) {
				tr.origin = from;
				tr.dir = span / len;
				tr.length = len;
			}
			break;
		}
	}
	// Vehicles gone from the core (wrecks cleared): drop their state.
	for (size_t i = 0; i < veh_vis_.size();) {
		if (!veh_vis_[i].seen) {
			veh_vis_[i] = veh_vis_.back();
			veh_vis_.pop_back();
		} else {
			++i;
		}
	}
}

// ---- Vehicle gate (step 3f playtest): 6 m wide double gate in a wall line, 3 cells, the middle
// cell is the anchor. Two steel mesh leaves on posts that follow the tier of the walls beside it,
// swinging outwards (away from the command post) so they never clip walkways or vehicles. Built
// from the cells the core marks as this structure, so it does not depend on how the core stores
// the anchor; the open fraction is the gate's animated gate_t, like the small gate.

namespace {

// Cells of structure `index` around its anchor: min / max corner (inclusive).
void vgate_cells(const dp::Game &g, int index, dp::CellPos &lo, dp::CellPos &hi) {
	const dp::Structure &s = g.structures[static_cast<size_t>(index)];
	lo = { s.x, s.y };
	hi = { s.x, s.y };
	for (int dy = -3; dy <= 3; ++dy) {
		for (int dx = -3; dx <= 3; ++dx) {
			const int x = s.x + dx, y = s.y + dy;
			if (!g.terrain.in_bounds(x, y) || g.struct_at[static_cast<size_t>(g.cell_index({ x, y }))] != index) {
				continue;
			}
			lo = { std::min(lo.x, x), std::min(lo.y, y) };
			hi = { std::max(hi.x, x), std::max(hi.y, y) };
		}
	}
}

const Color K_VG_STEEL = hex(0x4A504C); // leaf frame, dark painted steel
const Color K_VG_MESH = hex(0x7E837D); // weld mesh bars
const Color K_VG_KICK = hex(0x3E4440);
const Color K_VG_HAZARD = hex(0xD9A62B); // same hazard yellow as the battery band
const Color K_VG_TIMBER = hex(0x5A4630);

} // namespace

int DPWorld::vehicle_gate_wall_tier(int index) const {
	if (index < 0 || index >= static_cast<int>(game_.structures.size())) {
		return 1;
	}
	if (game_.structures[static_cast<size_t>(index)].tier > 0) {
		return std::clamp(static_cast<int>(game_.structures[static_cast<size_t>(index)].tier), 1, 7); // own tier (upgrades in place)
	}
	dp::CellPos lo, hi;
	vgate_cells(game_, index, lo, hi);
	const bool ax = hi.x - lo.x >= hi.y - lo.y;
	const dp::CellPos ends[2] = { ax ? dp::CellPos{ lo.x - 1, lo.y } : dp::CellPos{ lo.x, lo.y - 1 }, ax ? dp::CellPos{ hi.x + 1, hi.y } : dp::CellPos{ hi.x, hi.y + 1 } };
	int tier = 0;
	for (const dp::CellPos &e : ends) {
		const dp::Structure *n = game_.structure_at(e);
		if (n && (n->kind == dp::Kind::Wall || dp::is_wall_mount(*n))) {
			tier = std::max(tier, static_cast<int>(n->tier));
		}
	}
	return std::clamp(tier == 0 ? 1 : tier, 1, 7);
}

void DPWorld::make_vehicle_gate_visual(StructVisual &v, Node3D *root, int index) {
	dp::CellPos lo, hi;
	vgate_cells(game_, index, lo, hi);
	const bool ax = hi.x - lo.x >= hi.y - lo.y; // wall runs along world x
	const float cxm = (static_cast<float>(lo.x + hi.x) * 0.5f + 0.5f) * dp::CELL;
	const float cym = (static_cast<float>(lo.y + hi.y) * 0.5f + 0.5f) * dp::CELL;
	const float span = static_cast<float>(ax ? hi.x - lo.x + 1 : hi.y - lo.y + 1) * dp::CELL; // 6 m
	root->set_position(world_pos(cxm, cym));
	// Local +X along the wall. Godot yaw -PI/2 turns local +X onto world +Z.
	const float yaw = ax ? 0.0f : -dp::PI * 0.5f;
	root->set_rotation(Vector3(0, yaw, 0));
	// Inward (towards the command post) as a sign on local Z.
	const dp::CellPos cpc = game_.command_post_cell();
	const dp::Structure *cps = game_.structure_at(cpc);
	const dp::Vec2 cp = cps ? cps->center() : dp::cell_center(cpc.x, cpc.y);
	const float lzx = std::sin(yaw), lzz = std::cos(yaw); // local +Z in world (x, z)
	const float in_s = ((cp.x - cxm) * lzx + (cp.y - cym) * lzz) >= 0.0f ? 1.0f : -1.0f;
	const int tier = vehicle_gate_wall_tier(index);
	v.vg_tier = tier;
	v.vg_open = -1.0f;
	const uint32_t seed = static_cast<uint32_t>(lo.x * 73856093) ^ static_cast<uint32_t>(lo.y * 19349663);

	// Posts per wall family: steel (crowd barrier / stakes / chain-link), heavy timber (palisade),
	// blue-grey steel box (steel wall), concrete pillars (T-walls, poured wall; tier 7 with a portal beam).
	float post_w, post_h;
	Color post_c, cap_c;
	if (tier <= 3) {
		post_w = 0.36f;
		post_h = std::max(2.9f, wall_top_height(tier) + 0.5f);
		post_c = K_GALV;
		cap_c = K_GALV_DK;
	} else if (tier == 4) {
		post_w = 0.5f;
		post_h = wall_top_height(tier) + 0.15f;
		post_c = K_VG_TIMBER;
		cap_c = K_TIMBER;
	} else if (tier == 5) {
		post_w = 0.5f;
		post_h = std::max(3.0f, wall_top_height(tier) + 0.3f);
		post_c = hex(0x5D6B73);
		cap_c = hex(0x46525A);
	} else {
		post_w = tier == 7 ? 0.9f : 0.75f;
		post_h = wall_top_height(tier) + (tier == 7 ? 0.0f : 0.25f);
		post_c = K_CONCRETE;
		cap_c = K_CONCRETE_LT;
	}
	const float half = span * 0.5f;
	const float face = half - post_w * 0.5f; // inner face of each post
	const float leaf_w = face - 0.06f;
	const float leaf_h = tier >= 6 ? 3.0f : 2.6f;
	MeshBuilder mb, glow;
	// Threshold: a concrete strip across the opening with a hazard edge on both sides, a centre stop.
	abox(mb, Vector3(-half, -0.4f, -0.75f), Vector3(half, 0.04f, 0.75f), vary(hex(0x6C6A64), seed, 0.03f));
	for (int sd = -1; sd <= 1; sd += 2) {
		const float z = sd * 0.68f;
		for (int i = 0; i < 12; ++i) {
			const float x0 = -face + (2.0f * face) * i / 12.0f;
			abox(mb, Vector3(x0, 0.04f, z - 0.05f), Vector3(x0 + face / 12.0f, 0.045f, z + 0.05f), (i & 1) ? K_DARK : K_VG_HAZARD);
		}
	}
	abox(mb, Vector3(-0.12f, 0.04f, -0.1f), Vector3(0.12f, 0.12f, 0.1f), K_STEEL); // centre stop
	// Posts with footings and caps; hinge pins on the inner face.
	for (int sd = -1; sd <= 1; sd += 2) {
		const float x = sd * half;
		const float hw = post_w * 0.5f;
		abox(mb, Vector3(x - hw - 0.12f, -0.3f, -hw - 0.12f), Vector3(x + hw + 0.12f, 0.16f, hw + 0.12f), K_CONCRETE_DK); // footing
		if (tier == 4) { // two lashed logs
			for (int k = -1; k <= 1; k += 2) {
				cyl(mb, Vector3(x, 0.1f, k * hw * 0.5f), Vector3(x, post_h, k * hw * 0.5f), hw * 0.55f, 7, vary(post_c, seed + 3u + sd + k, 0.06f));
			}
			for (int b = 0; b < 2; ++b) {
				const float y = post_h * (0.35f + 0.4f * b);
				abox(mb, Vector3(x - hw * 0.6f, y, -hw - 0.02f), Vector3(x + hw * 0.6f, y + 0.08f, hw + 0.02f), K_STEEL); // straps
			}
			cyl(mb, Vector3(x, post_h, 0), Vector3(x, post_h + 0.35f, 0), hw * 0.45f, 7, cap_c);
		} else {
			abox(mb, Vector3(x - hw, 0.1f, -hw), Vector3(x + hw, post_h, hw), vary(post_c, seed + 5u + sd, 0.04f));
			abox(mb, Vector3(x - hw - 0.05f, post_h, -hw - 0.05f), Vector3(x + hw + 0.05f, post_h + 0.12f, hw + 0.05f), cap_c);
			if (tier <= 3 || tier == 5) { // welded stiffener plates on steel posts
				for (int k = 0; k < 3; ++k) {
					const float y = 0.6f + k * (post_h - 0.9f) * 0.5f;
					abox(mb, Vector3(x - hw - 0.015f, y, -hw - 0.015f), Vector3(x + hw + 0.015f, y + 0.05f, hw + 0.015f), cap_c);
				}
			}
		}
		for (int k = 0; k < 2; ++k) { // hinge pins
			const float y = k == 0 ? 0.45f : leaf_h - 0.35f;
			abox(mb, Vector3(sd * face - 0.05f, y, -0.06f), Vector3(sd * face + 0.05f, y + 0.18f, 0.06f), K_DARK);
		}
	}
	// Motor box on one post (outside face) and an amber beacon on that post's cap.
	const float mx = half, hwp = post_w * 0.5f;
	abox(mb, Vector3(mx - 0.22f, 0.9f, -in_s * (hwp + 0.3f) - 0.2f), Vector3(mx + 0.22f, 1.5f, -in_s * (hwp + 0.3f) + 0.2f), K_OLIVE);
	abox(mb, Vector3(mx - 0.25f, 1.5f, -in_s * (hwp + 0.3f) - 0.23f), Vector3(mx + 0.25f, 1.56f, -in_s * (hwp + 0.3f) + 0.23f), K_OLIVE_DK);
	const float by = post_h + (tier == 4 ? 0.35f : 0.12f);
	abox(mb, Vector3(mx - 0.09f, by, -0.09f), Vector3(mx + 0.09f, by + 0.06f, 0.09f), K_DARK);
	abox(mb, Vector3(mx - 0.07f, by + 0.06f, -0.07f), Vector3(mx + 0.07f, by + 0.22f, 0.07f), hex(0x7A5418)); // lens (unlit)
	abox(glow, Vector3(-0.075f, 0.0f, -0.075f), Vector3(0.075f, 0.17f, 0.075f), Color(1, 1, 1), true);
	// Tier 7: steel portal beam between the pillars at the wall top.
	if (tier == 7) {
		abox(mb, Vector3(-half, post_h - 0.55f, -0.22f), Vector3(half, post_h - 0.1f, 0.22f), K_STEEL);
		abox(mb, Vector3(-half, post_h - 0.6f, -0.24f), Vector3(half, post_h - 0.55f, 0.24f), K_VG_HAZARD);
	}
	add_mesh(root, mb.build(m_model_), Vector3());
	v.vg_lamp = add_mesh(root, glow.build(glow_mat(hex(0xFFB347), 5.0f)), Vector3(mx, by + 0.055f, 0));
	v.vg_lamp->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.vg_lamp->set_visible(false);
	// Leaves: hinge node at the post face, leaf built along local -X (right leaf) / +X (left leaf).
	for (int l = 0; l < 2; ++l) {
		const float sd = l == 0 ? 1.0f : -1.0f; // hinge side
		MeshBuilder lb;
		auto X = [&](float d) { return -sd * d; }; // distance from the hinge towards the centre
		auto bx = [&](float d0, float d1, float y0, float y1, float t, const Color &c) {
			abox(lb, Vector3(std::min(X(d0), X(d1)), y0, -t), Vector3(std::max(X(d0), X(d1)), y1, t), c);
		};
		const float fr = 0.09f;
		bx(0.0f, fr, 0.12f, leaf_h, 0.06f, K_VG_STEEL); // hinge stile
		bx(leaf_w - fr, leaf_w, 0.12f, leaf_h, 0.06f, K_VG_STEEL); // meeting stile
		bx(0.0f, leaf_w, leaf_h - fr, leaf_h, 0.06f, K_VG_STEEL); // top rail
		bx(0.0f, leaf_w, 0.12f, 0.12f + fr, 0.06f, K_VG_STEEL); // bottom rail
		bx(0.0f, leaf_w, 0.8f, 0.8f + 0.07f, 0.05f, K_VG_STEEL); // mid rail over the kick plate
		// Kick plate with hazard chevrons on the outside face.
		bx(fr, leaf_w - fr, 0.12f + fr, 0.8f, 0.025f, K_VG_KICK);
		const float oz = -in_s * 0.027f;
		const int nstripe = 6;
		for (int i = 0; i < nstripe; ++i) {
			const float d0 = fr + (leaf_w - 2.0f * fr) * i / nstripe;
			const float d1 = d0 + (leaf_w - 2.0f * fr) / nstripe * 0.5f;
			const float y0 = 0.3f, y1 = 0.62f;
			const float zz = oz, zt = oz - in_s * 0.006f;
			hexk(lb, Vector3(X(d0), y0, zz), Vector3(X(d1), y0, zz), Vector3(X(d1), y0, zt), Vector3(X(d0), y0, zt), Vector3(X(d0 + 0.18f), y1, zz), Vector3(X(d1 + 0.18f), y1, zz),
					Vector3(X(d1 + 0.18f), y1, zt), Vector3(X(d0 + 0.18f), y1, zt), K_VG_HAZARD);
		}
		// Weld mesh above: vertical bars and two light horizontals.
		for (float d = fr + 0.14f; d < leaf_w - fr; d += 0.16f) {
			bx(d - 0.012f, d + 0.012f, 0.87f, leaf_h - fr, 0.012f, K_VG_MESH);
		}
		for (int k = 1; k <= 2; ++k) {
			const float y = 0.87f + (leaf_h - fr - 0.87f) * k / 3.0f;
			bx(fr, leaf_w - fr, y - 0.012f, y + 0.012f, 0.014f, K_VG_MESH);
		}
		// Diagonal brace (bottom at the hinge, top at the free end: the classic sag brace).
		tube(lb, Vector3(X(fr), 0.9f, 0.0f), Vector3(X(leaf_w - fr), leaf_h - fr - 0.05f, 0.0f), 0.035f, K_VG_STEEL);
		// Caster under the free end and a drop bolt on the meeting stile.
		bx(leaf_w - 0.32f, leaf_w - 0.16f, 0.0f, 0.12f, 0.05f, K_DARK);
		if (l == 0) {
			bx(leaf_w - 0.05f, leaf_w + 0.03f, 0.05f, 0.95f, 0.035f, K_STEEL);
		}
		Node3D *hinge = memnew(Node3D);
		hinge->set_position(Vector3(sd * face, 0.0f, 0.0f));
		root->add_child(hinge);
		add_mesh(hinge, lb.build(m_model_), Vector3());
		v.vg_leaf[l] = hinge;
	}
	v.vg_in = in_s;
}

void DPWorld::update_vehicle_gate_visual(StructVisual &v, const dp::Structure &s, float real_dt) {
	(void)real_dt;
	const float t = std::clamp(s.gate_t, 0.0f, 1.0f);
	if (std::abs(t - v.vg_open) > 1e-4f) {
		v.vg_open = t;
		const float e = t * t * (3.0f - 2.0f * t); // eased swing
		const float a = e * dp::PI * 0.5f * 0.97f;
		const float in_s = v.vg_in;
		// Right leaf (hinge +X) turns by -in_s * a, left leaf by +in_s * a: both swing outwards.
		if (v.vg_leaf[0]) {
			v.vg_leaf[0]->set_rotation(Vector3(0, -in_s * a, 0));
		}
		if (v.vg_leaf[1]) {
			v.vg_leaf[1]->set_rotation(Vector3(0, in_s * a, 0));
		}
	}
	// Beacon: lit while the leaves are moving.
	const bool moving = t > 0.001f && t < 0.999f;
	if (v.vg_lamp && v.vg_lamp->is_visible() != moving) {
		v.vg_lamp->set_visible(moving);
	}
}

// ============================================================================ phase 4 helicopters
// Supply and troop helicopters share one airframe (meshes built once) and update_heli(); the supply
// helicopter adds its pallet, the troop helicopter the fast-rope ropes and figures.

namespace {

// ---- Helicopters (medium utility transport), skids at y = 0, nose along -Z. Phase 4: lofted
// fuselage with a framed windscreen, open sliding doors with fast-rope hoist arms, engine cowling
// with intakes and exhausts, tail boom with fin, stabiliser and tail rotor gearbox, skids with
// steps; stencilled serial and a small Sodium tip band on the main blades.
constexpr float HELI_ROTOR_Y = 3.55f;
constexpr float HELI_ROTOR_R = 4.9f;
const Vector3 HELI_TAIL_ROTOR(-0.24f, 3.3f, 8.3f);
const Vector3 HELI_HOIST[2] = { Vector3(1.42f, 2.55f, -0.55f), Vector3(-1.42f, 2.55f, -0.55f) }; // rope anchors (right, left)

// One cross-section of the fuselage: chamfered rectangle at z (half width w, bottom y0, top y1, chamfer c).
struct LoftRing {
	float z, w, y0, y1, c;
};

void ring_points(const LoftRing &r, Vector3 out[8]) {
	const float ch = r.c * std::min(2.0f * r.w, r.y1 - r.y0) * 0.5f;
	out[0] = Vector3(-r.w + ch, r.y0, r.z);
	out[1] = Vector3(r.w - ch, r.y0, r.z);
	out[2] = Vector3(r.w, r.y0 + ch, r.z);
	out[3] = Vector3(r.w, r.y1 - ch, r.z);
	out[4] = Vector3(r.w - ch, r.y1, r.z);
	out[5] = Vector3(-r.w + ch, r.y1, r.z);
	out[6] = Vector3(-r.w, r.y1 - ch, r.z);
	out[7] = Vector3(-r.w, r.y0 + ch, r.z);
}

// Lofted shell through n rings; colour per (segment, edge): edge 0 belly, 1-2 right, 3-4 top right..
template <typename ColFn>
void loft(MeshBuilder &mb, const LoftRing *rings, int n, ColFn col, bool cap_front, bool cap_back) {
	Vector3 a[8], b[8];
	for (int i = 0; i + 1 < n; ++i) {
		ring_points(rings[i], a);
		ring_points(rings[i + 1], b);
		const Vector3 centre(0, 0.25f * (rings[i].y0 + rings[i].y1 + rings[i + 1].y0 + rings[i + 1].y1), 0.5f * (rings[i].z + rings[i + 1].z));
		for (int e = 0; e < 8; ++e) {
			const int f = (e + 1) % 8;
			mb.quad(a[e], a[f], b[f], b[e], centre, col(i, e), Vector2());
		}
	}
	for (int end = 0; end < 2; ++end) {
		if ((end == 0 && !cap_front) || (end == 1 && !cap_back)) {
			continue;
		}
		const LoftRing &r = rings[end == 0 ? 0 : n - 1];
		ring_points(r, a);
		const Vector3 c(0, 0.5f * (r.y0 + r.y1), r.z);
		const Vector3 inside = c + Vector3(0, 0, end == 0 ? 1.0f : -1.0f);
		for (int e = 0; e < 8; ++e) {
			mb.tri(c, a[e], a[(e + 1) % 8], inside, col(end == 0 ? 0 : n - 2, e), Vector2());
		}
	}
}

void build_heli_body(MeshBuilder &mb, MeshBuilder &lights, MeshBuilder &cabin) {
	const Color B = K_HELI, D = K_HELI_DK, BELLY = vary(K_HELI_DK, 3u, 0.03f) * 0.92f;
	const Vector3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
	// Skids: runners with upturned tips, arched cross tubes, boarding steps.
	for (int sgn = -1; sgn <= 1; sgn += 2) {
		const float x = sgn * 1.25f;
		tube(mb, Vector3(x, 0.06f, 2.1f), Vector3(x, 0.06f, -1.95f), 0.06f, K_DARK);
		tube(mb, Vector3(x, 0.06f, -1.95f), Vector3(x, 0.32f, -2.45f), 0.06f, K_DARK);
		for (float z : { -1.05f, 1.15f }) {
			tube(mb, Vector3(x, 0.06f, z), Vector3(x * 0.78f, 0.88f, z), 0.055f, K_DARK);
		}
		abox(mb, Vector3(x - 0.18f, 0.42f, -0.9f), Vector3(x + 0.18f, 0.46f, -0.3f), K_STEEL);
		tube(mb, Vector3(x * 0.85f, 0.44f, -0.85f), Vector3(x * 0.85f, 0.86f, -0.85f), 0.025f, K_STEEL);
	}
	for (float z : { -1.05f, 1.15f }) {
		tube(mb, Vector3(-0.98f, 0.88f, z), Vector3(0.98f, 0.88f, z), 0.055f, K_DARK);
	}
	// Fuselage loft: nose, cabin, tapering rear into the boom.
	static const LoftRing body[] = {
		{ -4.2f, 0.22f, 1.08f, 1.42f, 0.6f },
		{ -3.85f, 0.62f, 0.93f, 1.78f, 0.5f },
		{ -3.2f, 0.98f, 0.86f, 2.34f, 0.42f },
		{ -2.4f, 1.13f, 0.85f, 2.74f, 0.32f },
		{ -1.4f, 1.15f, 0.84f, 2.78f, 0.3f },
		{ 1.75f, 1.15f, 0.84f, 2.78f, 0.3f },
		{ 2.6f, 0.92f, 1.22f, 2.78f, 0.34f },
		{ 3.6f, 0.4f, 2.02f, 2.78f, 0.4f },
	};
	loft(mb, body, 8, [&](int seg, int e) -> Color {
		if (e == 0) {
			return BELLY;
		}
		// Windscreen: the whole upper nose, chin windows low on the sides of the first segments.
		if (seg <= 2 && e >= 3 && e <= 6) {
			return (seg == 2 && (e == 4 || e == 5)) ? (e == 4 ? K_GLASS : K_GLASS) : K_GLASS;
		}
		if (seg == 1 && (e == 2 || e == 7)) {
			return K_GLASS;
		}
		return seg == 3 ? vary(B, 11u + e, 0.02f) : B;
	}, true, false);
	// Windscreen frame: centre post and the roof edge bars.
	tube(mb, Vector3(0, 1.45f, -3.98f), Vector3(0, 2.36f, -3.18f), 0.035f, D);
	for (int s = -1; s <= 1; s += 2) {
		tube(mb, Vector3(s * 0.62f, 1.78f, -3.85f), Vector3(s * 1.0f, 2.36f, -3.2f), 0.03f, D);
		tube(mb, Vector3(s * 0.99f, 2.34f, -3.2f), Vector3(s * 1.14f, 2.74f, -2.4f), 0.03f, D);
	}
	// Tail boom, fin, stabiliser, gearbox, tail skid.
	static const LoftRing boom[] = {
		{ 3.6f, 0.4f, 2.02f, 2.78f, 0.4f },
		{ 6.2f, 0.24f, 2.25f, 2.7f, 0.45f },
		{ 8.0f, 0.15f, 2.36f, 2.66f, 0.5f },
		{ 8.45f, 0.1f, 2.42f, 2.62f, 0.5f },
	};
	loft(mb, boom, 4, [&](int, int e) -> Color { return e == 0 ? BELLY : D; }, false, true);
	{
		const Vector3 f[8] = { Vector3(-0.07f, 2.5f, 7.3f), Vector3(0.07f, 2.5f, 7.3f), Vector3(0.07f, 2.5f, 8.35f), Vector3(-0.07f, 2.5f, 8.35f),
			Vector3(-0.05f, 4.05f, 8.1f), Vector3(0.05f, 4.05f, 8.1f), Vector3(0.05f, 4.05f, 8.65f), Vector3(-0.05f, 4.05f, 8.65f) };
		mb.hex(f, D, Vector2(), false);
		const Vector3 st[8] = { Vector3(-1.15f, 2.48f, 6.2f), Vector3(1.15f, 2.48f, 6.2f), Vector3(1.15f, 2.48f, 6.75f), Vector3(-1.15f, 2.48f, 6.75f),
			Vector3(-1.1f, 2.56f, 6.28f), Vector3(1.1f, 2.56f, 6.28f), Vector3(1.1f, 2.56f, 6.72f), Vector3(-1.1f, 2.56f, 6.72f) };
		mb.hex(st, D, Vector2(), false);
		abox(mb, Vector3(-0.16f, 3.12f, 8.15f), Vector3(0.12f, 3.45f, 8.5f), K_DARK); // tail rotor gearbox
		tube(mb, Vector3(0, 2.45f, 7.7f), Vector3(0, 1.75f, 8.25f), 0.03f, K_DARK); // tail skid
	}
	// Engine cowling with intakes and exhausts, oil cooler grille, rotor mast and swashplate.
	const float ct = 2.78f;
	mb.block(Vector3(0, ct, 0.3f), Vector2(0.72f, 1.6f), Vector2(0.55f, 1.45f), 0.55f, Vector3(0, 0, 0.05f), D, Vector2());
	for (int s = -1; s <= 1; s += 2) {
		abox(mb, Vector3(s * 0.62f - 0.12f, ct + 0.12f, -1.33f), Vector3(s * 0.62f + 0.12f, ct + 0.45f, -1.27f), K_DARK); // intakes
		tube(mb, Vector3(s * 0.4f, ct + 0.32f, 1.75f), Vector3(s * 0.62f, ct + 0.48f, 2.25f), 0.12f, hex(0x2A2724)); // exhausts
		cyl(mb, Vector3(s * 0.62f, ct + 0.48f, 2.25f), Vector3(s * 0.66f, ct + 0.5f, 2.33f), 0.1f, 6, hex(0x141210));
		abox(mb, Vector3(s * 0.73f - 0.01f, ct + 0.12f, 0.2f), Vector3(s * 0.73f + 0.01f, ct + 0.42f, 1.0f), K_DARK); // grille
	}
	tube(mb, Vector3(0, ct + 0.55f, 0), Vector3(0, HELI_ROTOR_Y - 0.1f, 0), 0.12f, K_DARK);
	cyl(mb, Vector3(0, HELI_ROTOR_Y - 0.42f, 0), Vector3(0, HELI_ROTOR_Y - 0.32f, 0), 0.3f, 10, K_STEEL);
	// Doors: open on both sides (dark cabin), slid back over the rear fuselage; rails; hoist arms.
	for (int s = -1; s <= 1; s += 2) {
		const float x = s * 1.155f;
		panel(mb, Vector3(x, 1.72f, -0.5f), Z * 0.88f, Y * 0.78f, X * static_cast<float>(s), hex(0x121412));
		abox(mb, Vector3(s > 0 ? x : x - 0.06f, 0.92f, 0.45f), Vector3(s > 0 ? x + 0.06f : x, 2.55f, 1.95f), vary(B, 40u + s, 0.03f));
		abox(mb, Vector3(s > 0 ? x : x - 0.05f, 2.62f, -1.5f), Vector3(s > 0 ? x + 0.05f : x, 2.68f, 2.0f), K_DARK); // door rail
		// Window in the slid-back door, cabin windows behind the pilots.
		panel(mb, Vector3(s > 0 ? x + 0.062f : x - 0.062f, 2.05f, 1.2f), Z * 0.35f, Y * 0.25f, X * static_cast<float>(s), K_GLASS);
		panel(mb, Vector3(x, 2.05f, -2.0f), Z * 0.28f, Y * 0.3f, X * static_cast<float>(s), K_GLASS);
		tube(mb, Vector3(s * 1.1f, 2.6f, -0.55f), HELI_HOIST[s > 0 ? 0 : 1], 0.035f, K_STEEL);
		abox(mb, HELI_HOIST[s > 0 ? 0 : 1] - Vector3(0.05f, 0.08f, 0.05f), HELI_HOIST[s > 0 ? 0 : 1] + Vector3(0.05f, 0.02f, 0.05f), K_DARK);
		// Serial stencilled on the boom.
		stencil_c(mb, Vector3(s * 0.33f, 2.45f, 4.6f), Z * -static_cast<float>(s), Y, X * static_cast<float>(s), 0.16f, 4, 811u + s);
	}
	// Belly antenna, whip on the boom, pitot on the nose, cabin step light.
	abox(mb, Vector3(-0.02f, 0.62f, 0.4f), Vector3(0.02f, 0.85f, 0.75f), K_DARK);
	tube(mb, Vector3(0.0f, 2.7f, 5.2f), Vector3(0.05f, 3.5f, 5.5f), 0.012f, K_DARK);
	tube(mb, Vector3(0.35f, 1.3f, -4.0f), Vector3(0.4f, 1.3f, -4.55f), 0.015f, K_STEEL);
	// Lamps: nav red left / green right on the stabiliser tips, white tail light, landing light.
	abox(lights, Vector3(-1.2f, 2.46f, 6.35f), Vector3(-1.12f, 2.58f, 6.6f), hex(0xFF3B2F));
	abox(lights, Vector3(1.12f, 2.46f, 6.35f), Vector3(1.2f, 2.58f, 6.6f), hex(0x3AD06A));
	abox(lights, Vector3(-0.05f, 2.5f, 8.45f), Vector3(0.05f, 2.6f, 8.5f), hex(0xFFF4E0));
	abox(lights, Vector3(-0.14f, 0.84f, -3.3f), Vector3(0.14f, 0.86f, -3.0f), hex(0xFFF4E0));
	// Cabin glow at night (dim red tactical lighting) just inside the windows and open doors.
	for (int s = -1; s <= 1; s += 2) {
		panel(cabin, Vector3(s * 1.14f, 1.72f, -0.5f), Z * 0.8f, Y * 0.7f, X * static_cast<float>(s), hex(0xFF6040));
		panel(cabin, Vector3(s * 1.13f, 2.05f, -2.0f), Z * 0.24f, Y * 0.26f, X * static_cast<float>(s), hex(0xFF6040));
	}
	panel(cabin, Vector3(0, 2.3f, -3.0f), X * 0.7f, Y * 0.12f, Vector3(0, 0.4f, -1).normalized(), hex(0x7FB0FF)); // instrument glow
}

// Main rotor: hub with dampers, four slightly drooping blades with lighter tip caps and a small
// Sodium tip band (the only accent on the airframe).
void build_heli_rotor(MeshBuilder &mb) {
	ybox(mb, Vector3(0, -0.12f, 0), Vector2(0.3f, 0.3f), Vector2(0.2f, 0.2f), 0.24f, 0.0f, K_DARK);
	cyl(mb, Vector3(0, 0.1f, 0), Vector3(0, 0.22f, 0), 0.08f, 6, K_STEEL);
	for (int i = 0; i < 4; ++i) {
		const float a = i * dp::PI * 0.5f;
		const Vector3 d(std::cos(a), 0, std::sin(a)), s(-std::sin(a), 0, std::cos(a));
		tube(mb, d * 0.15f, d * 0.6f - Vector3(0, 0.02f, 0), 0.06f, K_STEEL); // grip
		const float c = 0.19f, t = 0.025f;
		auto seg = [&](float r0, float r1, const Color &col) {
			const Vector3 p0 = d * r0 + Vector3(0, -0.12f * r0 / HELI_ROTOR_R, 0), p1 = d * r1 + Vector3(0, -0.12f * r1 / HELI_ROTOR_R, 0);
			const Vector3 k[8] = { p0 - s * c, p1 - s * c, p1 + s * c, p0 + s * c, p0 - s * c + Vector3(0, t * 2, 0), p1 - s * c + Vector3(0, t * 2, 0),
				p1 + s * c + Vector3(0, t * 2, 0), p0 + s * c + Vector3(0, t * 2, 0) };
			mb.hex(k, col, Vector2(), false);
		};
		seg(0.55f, HELI_ROTOR_R - 0.5f, hex(0x1E201E));
		seg(HELI_ROTOR_R - 0.5f, HELI_ROTOR_R - 0.3f, K_SODIUM_MARK);
		seg(HELI_ROTOR_R - 0.3f, HELI_ROTOR_R, hex(0x2C2E2B));
	}
}

void build_heli_tail_rotor(MeshBuilder &mb) {
	cyl(mb, Vector3(-0.08f, 0, 0), Vector3(0.06f, 0, 0), 0.1f, 6, K_DARK);
	for (int i = 0; i < 2; ++i) {
		const float s = i ? 1.0f : -1.0f;
		abox(mb, Vector3(-0.02f, s > 0 ? 0.08f : -0.85f, -0.07f), Vector3(0.02f, s > 0 ? 0.85f : -0.08f, 0.07f), K_DARK, true);
		abox(mb, Vector3(-0.021f, s > 0 ? 0.68f : -0.78f, -0.071f), Vector3(0.021f, s > 0 ? 0.78f : -0.68f, 0.071f), K_SODIUM_MARK, true);
	}
}

// Fast-roping soldier (full figure, arms up on the rope; origin at the hands).
void build_slider(MeshBuilder &mb) {
	mb.limb(Vector3(-0.1f, -0.05f, 0.0f), Vector3(-0.17f, -0.55f, 0.05f), 0.045f, 0.055f, K_UNIFORM, Vector2());
	mb.limb(Vector3(0.1f, -0.05f, 0.0f), Vector3(0.17f, -0.55f, 0.05f), 0.045f, 0.055f, K_UNIFORM, Vector2());
	mb.block(Vector3(0, -1.2f, 0.12f), Vector2(0.19f, 0.12f), Vector2(0.22f, 0.13f), 0.62f, Vector3(), K_UNIFORM, Vector2(), false);
	mb.block(Vector3(0, -0.95f, 0.1f), Vector2(0.23f, 0.15f), Vector2(0.24f, 0.15f), 0.36f, Vector3(), K_VEST, Vector2());
	mb.block(Vector3(0, -0.6f, 0.1f), Vector2(0.09f, 0.1f), Vector2(0.085f, 0.095f), 0.2f, Vector3(), K_SKIN, Vector2(), false);
	mb.block(Vector3(0, -0.45f, 0.1f), Vector2(0.135f, 0.15f), Vector2(0.09f, 0.1f), 0.14f, Vector3(), K_HELMET, Vector2(), false);
	mb.limb(Vector3(-0.1f, -1.2f, 0.12f), Vector3(-0.14f, -1.95f, 0.2f), 0.07f, 0.06f, K_UNIFORM, Vector2());
	mb.limb(Vector3(0.1f, -1.2f, 0.12f), Vector3(0.12f, -1.9f, 0.0f), 0.07f, 0.06f, K_UNIFORM, Vector2());
	abox(mb, Vector3(-0.2f, -1.35f, 0.22f), Vector3(0.2f, -0.9f, 0.42f), K_OLIVE_DK); // pack
}

// Rotor blur disc: a faint lit grey circle (the blade tops catch the sky and sun, so it reads over
// the dark airframe and ground when looking down), blade smears trailing each blade ghost, fine
// concentric arcs and a darker tip ring. `spin` is a slow visual phase, so it never strobes at any
// frame rate. Seen edge-on the disc thickens a little (more blade overlap along the view).
// Drawn after the dust and smoke (render priority above the fx puffs): the wash under a hovering
// helicopter must not paint over its rotor.
const char *ROTOR_SHADER = R"(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled;
uniform float spin = 0.0;
uniform float blades = 4.0;
uniform float strength = 1.0;
uniform float hub = 0.12;
uniform vec4 tint : source_color = vec4(0.4, 0.41, 0.39, 1.0);
void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);
	float a = atan(p.y, p.x + 1e-6);
	float ph = fract(blades * (a - spin) / 6.2832);
	// Smear behind each blade: a short soft rise at the blade, a long fade behind it (continuous
	// across the wrap, so no hard radial lines).
	float smear = exp(-ph * 5.0) * smoothstep(0.0, 0.05, ph) + 0.6 * exp(-(1.0 - ph) * 25.0);
	float arcs = 0.5 + 0.5 * sin(r * 46.0);
	float body = smoothstep(hub, hub + 0.08, r) * (1.0 - smoothstep(0.93, 1.0, r));
	float tip = smoothstep(0.84, 0.93, r) * (1.0 - smoothstep(0.95, 1.0, r));
	float facing = abs(dot(NORMAL, VIEW));
	float alpha = strength * (body * (0.12 + 0.3 * smear + 0.02 * arcs) + tip * 0.3);
	alpha *= mix(1.5, 1.0, facing);
	ALBEDO = tint.rgb * (0.75 + 0.45 * smear) * (1.0 - 0.75 * tip);
	ROUGHNESS = 0.5;
	SPECULAR = 0.45;
	ALPHA = clamp(alpha, 0.0, 0.85);
}
)";


} // namespace

void DPWorld::make_heli(HeliVis &h, const char *name) {
	if (heli_body_mesh_.is_null()) {
		Ref<ShaderMaterial> paint = shader_mat(String("#define STATIC_MODEL\n") + VEHICLE_SHADER);
		paint->set_shader_parameter("noise_tex", look_.noise_texture());
		paint->set_shader_parameter("static_custom", Color(0.0f, 0.0f, 0.0f, 0.35f)); // a little dirt on the skids only
		MeshBuilder body, lights, cabin, rotor, tail, slider;
		build_heli_body(body, lights, cabin);
		build_heli_rotor(rotor);
		build_heli_tail_rotor(tail);
		build_slider(slider);
		heli_body_mesh_ = body.build(paint);
		m_heli_lights_ = make_mat(Color(1, 1, 1), 0.5f);
		m_heli_lights_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		m_heli_lights_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		heli_lights_mesh_ = lights.build(m_heli_lights_);
		m_heli_cabin_ = make_mat(Color(1, 1, 1), 0.5f);
		m_heli_cabin_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		m_heli_cabin_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		m_heli_cabin_->set_albedo(Color(0.8f, 0.8f, 0.8f));
		heli_cabin_mesh_ = cabin.build(m_heli_cabin_);
		heli_blades_mesh_ = rotor.build(paint);
		heli_tail_mesh_ = tail.build(paint);
		heli_slider_mesh_ = slider.build(m_model_);
		rotor_shader_.instantiate();
		rotor_shader_->set_code(ROTOR_SHADER);
		sn_spin_ = StringName("spin");
		sn_strength_ = StringName("strength");
		m_rope_ = make_mat(hex(0x2B2A24), 0.9f);
	}
	h = HeliVis();
	h.root = memnew(Node3D);
	h.root->set_name(name);
	content_->add_child(h.root);
	add_mesh(h.root, heli_body_mesh_, Vector3());
	add_mesh(h.root, heli_lights_mesh_, Vector3())->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	h.cabin = add_mesh(h.root, heli_cabin_mesh_, Vector3());
	h.cabin->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	h.cabin->set_visible(false);
	// Red anti-collision beacon on the engine housing (blinks).
	h.beacon = add_mesh(h.root, box(Vector3(0.16f, 0.12f, 0.16f), m_red_light_), Vector3(0, 3.4f, 1.5f));
	h.beacon->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	h.rotor = memnew(Node3D);
	h.rotor->set_position(Vector3(0, HELI_ROTOR_Y, 0));
	h.root->add_child(h.rotor);
	h.blades = add_mesh(h.rotor, heli_blades_mesh_, Vector3());
	auto make_disc = [&](Ref<ShaderMaterial> &mat, float r, float blades, float hub, bool side) {
		mat.instantiate();
		mat->set_shader(rotor_shader_);
		mat->set_shader_parameter("blades", blades);
		mat->set_shader_parameter("hub", hub);
		mat->set_render_priority(7); // after the fx dust (5) and sparks (6)
		Ref<PlaneMesh> pm;
		pm.instantiate();
		pm->set_size(Vector2(2.0f * r, 2.0f * r));
		if (side) {
			pm->set_orientation(PlaneMesh::FACE_X);
		}
		pm->set_material(mat);
		return pm;
	};
	h.disc = add_mesh(h.root, make_disc(h.disc_mat, HELI_ROTOR_R, 4.0f, 0.1f, false), Vector3(0, HELI_ROTOR_Y - 0.02f, 0));
	h.disc->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	// A flat plane has a zero-height box: give it some depth so culling never drops it at a tilt.
	h.disc->set_custom_aabb(AABB(Vector3(-HELI_ROTOR_R, -0.5f, -HELI_ROTOR_R), Vector3(2.0f * HELI_ROTOR_R, 1.0f, 2.0f * HELI_ROTOR_R)));
	h.tail_rotor = memnew(Node3D);
	h.tail_rotor->set_position(HELI_TAIL_ROTOR);
	h.root->add_child(h.tail_rotor);
	h.tail_blades = add_mesh(h.tail_rotor, heli_tail_mesh_, Vector3());
	h.tail_disc = add_mesh(h.root, make_disc(h.tail_disc_mat, 0.86f, 2.0f, 0.14f, true), HELI_TAIL_ROTOR + Vector3(-0.03f, 0, 0));
	h.tail_disc->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	// Landing light under the nose (night, low).
	h.landing = memnew(SpotLight3D);
	h.landing->set_color(hex(0xFFF1D6));
	h.landing->set_param(Light3D::PARAM_RANGE, 60.0f);
	h.landing->set_param(Light3D::PARAM_ENERGY, 3.0f);
	h.landing->set_param(Light3D::PARAM_SPOT_ANGLE, 30.0f);
	h.landing->set_param(Light3D::PARAM_SPOT_ATTENUATION, 0.7f);
	h.landing->set_shadow(false);
	h.landing->set_transform(Transform3D(Basis(Vector3(1, 0, 0), -0.62f), Vector3(0, 0.8f, -3.15f)));
	h.landing->set_visible(false);
	h.root->add_child(h.landing);
	// Fast-rope ropes and sliding figures (world space).
	Ref<CylinderMesh> rope = cylinder(0.025f, 0.025f, 1.0f, m_rope_, 5);
	for (int i = 0; i < 2; ++i) {
		h.rope[i] = add_mesh(content_, rope, Vector3());
		h.rope[i]->set_visible(false);
		h.slider[i] = add_mesh(content_, heli_slider_mesh_, Vector3());
		h.slider[i]->set_visible(false);
	}
	h.root->set_visible(false);
}

bool DPWorld::update_heli(HeliVis &h, const dp::SupplyFlight &f, int wash_slot, float real_dt, float beacon_phase, bool shut_down) {
	const bool show = f.phase > 0;
	if (h.root->is_visible() != show) {
		h.root->set_visible(show);
	}
	if (!show) {
		look_.set_wash(wash_slot, Vector3(), 0.0f, 0.0f);
		if (h.landing->is_visible()) {
			h.landing->set_visible(false);
		}
		h.has_prev = false;
		h.rpm = 1.0f;
		return false;
	}
	const float sim = real_dt * static_cast<float>(time_scale_);
	const float base = ground(f.landing.x, f.landing.y) + (f.on_helipad ? BUNKER_HEIGHT : 0.0f);
	const Vector3 pos(f.x, base + f.alt, f.y);
	// Attitude from the flight path: nose down with forward speed and acceleration, a flare when
	// slowing down over the landing, banking with sideways acceleration; level on the ground.
	if (h.has_prev && sim > 0.0f) {
		const Vector3 v = (pos - h.prev) / sim;
		const Vector3 nv = h.vel.lerp(v, std::min(1.0f, sim * 4.0f));
		const Vector3 acc = (nv - h.vel) / sim;
		h.vel = nv;
		const Vector3 fwd(-std::sin(f.yaw), 0.0f, -std::cos(f.yaw)), right(std::cos(f.yaw), 0.0f, -std::sin(f.yaw));
		const bool grounded = f.phase == 2 && f.alt < 0.3f;
		const float tp = grounded ? 0.0f : std::clamp(-(h.vel.dot(fwd) * 0.006f + acc.dot(fwd) * 0.035f), -0.2f, 0.16f);
		const float tr = grounded ? 0.0f : std::clamp(-acc.dot(right) * 0.05f, -0.22f, 0.22f);
		h.pitch += (tp - h.pitch) * std::min(1.0f, sim * 2.5f);
		h.roll += (tr - h.roll) * std::min(1.0f, sim * 2.5f);
	}
	h.prev = pos;
	h.has_prev = true;
	const Basis bas = Basis(Vector3(0, 1, 0), f.yaw) * Basis(Vector3(1, 0, 0), h.pitch) * Basis(Vector3(0, 0, 1), h.roll);
	h.root->set_transform(Transform3D(bas, pos));
	// Rotor speed: full in flight and in a hover, ground idle while unloading, back up before lift-off.
	const bool idle = f.phase == 2 && !f.crate && f.t > 2.5f && f.t < dp::SUPPLY_LEG_S - 4.0f;
	// Attack helicopters parked on their pad shut down: the rotor winds down to a stop (no wash).
	const float want = shut_down ? 0.0f : (idle ? 0.3f : 1.0f);
	h.rpm += (want - h.rpm) * std::min(1.0f, sim * (shut_down ? 0.35f : 0.9f));
	const float omega = 26.0f * h.rpm; // rad/s at the rotor
	h.spin = std::fmod(h.spin + sim * omega, 2.0f * dp::PI);
	h.tail_spin = std::fmod(h.tail_spin + sim * omega * 4.6f, 2.0f * dp::PI);
	h.ghost = std::fmod(h.ghost + real_dt * 1.3f, 2.0f * dp::PI);
	// Blades only while the per-frame step is small (no wagon-wheel strobing); a soft disc otherwise.
	const float step = omega * std::max(sim, 1.0f / 60.0f);
	const bool blades = h.rpm < 0.55f && step < 0.5f;
	const bool tail_blades = blades && step * 4.6f < 0.5f;
	if (blades != h.blades_shown) {
		h.blades_shown = blades;
		h.blades->set_visible(blades);
	}
	if (tail_blades != h.tail_blades->is_visible()) {
		h.tail_blades->set_visible(tail_blades);
	}
	if (blades) {
		h.rotor->set_rotation(Vector3(0, h.spin, 0));
	}
	if (tail_blades) {
		h.tail_rotor->set_rotation(Vector3(h.tail_spin, 0, 0));
	}
	const float strength = blades ? std::clamp((h.rpm - 0.15f) / 0.4f, 0.0f, 1.0f) * 0.6f : 1.0f;
	h.disc_mat->set_shader_parameter(sn_spin_, h.ghost);
	h.tail_disc_mat->set_shader_parameter(sn_spin_, h.ghost * 2.0f);
	if (std::fabs(strength - h.sent_strength) > 0.01f) {
		h.sent_strength = strength;
		h.disc_mat->set_shader_parameter(sn_strength_, strength);
		h.tail_disc_mat->set_shader_parameter(sn_strength_, tail_blades ? strength : 1.0f);
	}
	const bool beacon = std::fmod(anim_time_ + beacon_phase, 1.2f) < 0.15f;
	if (h.beacon->is_visible() != beacon) {
		h.beacon->set_visible(beacon);
	}
	// Night: dim cabin glow, landing light while low.
	const bool night = daylight_ < 0.35f;
	if (night != h.cabin_shown) {
		h.cabin_shown = night;
		h.cabin->set_visible(night);
	}
	const bool land_light = night && f.alt < 45.0f && f.phase != 3;
	if (h.landing->is_visible() != land_light) {
		h.landing->set_visible(land_light);
	}
	// Rotor wash: dust rolling out along the ground (pooled fx) and the grass pressed flat.
	const float wash = std::clamp(1.0f - f.alt / 16.0f, 0.0f, 1.0f) * std::clamp((h.rpm - 0.2f) / 0.6f, 0.0f, 1.0f);
	const Vector3 c(f.x, base, f.y);
	if (wash > 0.01f && sim > 0.0f) {
		fx_.rotor_wash(c, 9.0f, wash, sim, f.on_helipad);
	}
	look_.set_wash(wash_slot, c, 11.0f, f.on_helipad ? 0.0f : wash);
	return true;
}

void DPWorld::build_supply_heli() {
	make_heli(supply_vis_, "SupplyHelicopter");
	// The pallet it sets down (shown on the ground while the helicopter is there).
	MeshBuilder pallet;
	build_pallet(pallet);
	heli_crate_ = add_mesh(content_, pallet.build(m_model_), Vector3());
	heli_crate_->set_visible(false);
}

void DPWorld::update_supply_heli(float real_dt) {
	if (!supply_vis_.root) {
		return;
	}
	const dp::SupplyFlight &f = game_.supply_flight();
	const bool show = update_heli(supply_vis_, f, 0, real_dt, 0.0f);
	// Pallet: set down a moment after touchdown (beside the open door, or dropped from the hover
	// onto the post), then shrinks away into stock over the last seconds on the ground.
	float crate_k = 0.0f, crate_drop = 0.0f;
	if (show && f.phase == 2) {
		const float t = f.t;
		crate_k = std::clamp((t - 1.5f) / 0.4f, 0.0f, 1.0f) * std::clamp((dp::SUPPLY_LEG_S - 2.0f - t) / 3.0f, 0.0f, 1.0f);
		crate_drop = f.crate ? std::clamp((t - 1.5f) / 1.2f, 0.0f, 1.0f) : 1.0f;
	}
	const bool crate = crate_k > 0.0f;
	if (heli_crate_->is_visible() != crate) {
		heli_crate_->set_visible(crate);
	}
	if (!crate) {
		return;
	}
	const float gl = ground(f.landing.x, f.landing.y);
	const float base = gl + (f.on_helipad ? BUNKER_HEIGHT : 0.0f);
	Vector3 p;
	if (f.crate) {
		// Dropped onto the post roof from the hover.
		const float top = gl + 2.85f, from = base + f.alt - 0.2f;
		const float u = crate_drop * crate_drop;
		p = Vector3(f.landing.x, from + (top - from) * u, f.landing.y);
	} else {
		// Beside the open door (right side of the airframe).
		const float side = f.on_helipad ? 2.3f : 3.0f;
		const float px = f.landing.x + std::cos(f.yaw) * side, pz = f.landing.y - std::sin(f.yaw) * side;
		p = Vector3(px, f.on_helipad ? base : ground(px, pz), pz);
	}
	heli_crate_->set_position(p);
	heli_crate_->set_rotation(Vector3(0, f.yaw, 0));
	const float sc = 0.15f + 0.85f * crate_k;
	heli_crate_->set_scale(Vector3(sc, sc, sc));
}

void DPWorld::build_troop_heli() {
	// The squad steps out beside the door (update_soldiers), or fast-ropes down from a hover.
	make_heli(troop_vis_, "TroopHelicopter");
}

void DPWorld::update_troop_heli(float real_dt) {
	HeliVis &h = troop_vis_;
	if (!h.root) {
		return;
	}
	const dp::SupplyFlight &f = game_.troop_flight();
	const bool show = update_heli(h, f, 1, real_dt, 0.6f); // beacon out of step with the supply helicopter
	// Fast-rope (hover drop, no landing zone): ropes fall from the hoists over the last 3.5 s of the
	// approach, two soldiers slide down before the squad is on the ground, ropes stay a while.
	const float leg = dp::SUPPLY_LEG_S;
	const float drop0 = leg - 3.5f;
	const bool ropes = show && f.crate && ((f.phase == 1 && f.t > drop0) || (f.phase == 2 && f.t < 9.0f));
	const Transform3D xf = h.root->get_transform();
	for (int i = 0; i < 2; ++i) {
		if (h.rope[i]->is_visible() != ropes) {
			h.rope[i]->set_visible(ropes);
		}
		bool slide = false;
		if (ropes) {
			const Vector3 top = xf.xform(HELI_HOIST[i]);
			const float g = ground(top.x, top.z);
			const float full = std::max(0.5f, top.y - g);
			const float u = f.phase == 1 ? std::clamp((f.t - drop0) / 0.6f, 0.05f, 1.0f) : 1.0f;
			const float len = full * u;
			h.rope[i]->set_transform(Transform3D(Basis().scaled(Vector3(1.0f, len, 1.0f)), top - Vector3(0, len * 0.5f, 0)));
			if (f.phase == 1) {
				const float st = drop0 + 0.9f + static_cast<float>(i) * 0.8f;
				const float v = (f.t - st) / 1.4f;
				if (v > 0.0f && v < 1.0f) {
					slide = true;
					const float hands = top.y - 0.25f - (v * v) * std::max(0.0f, full - 2.2f);
					const float side = i == 0 ? 1.0f : -1.0f;
					const Vector3 out = xf.basis.get_column(0).normalized() * (0.12f * side);
					h.slider[i]->set_transform(Transform3D(Basis(Vector3(0, 1, 0), f.yaw + side * dp::PI * 0.5f), Vector3(top.x, hands, top.z) + out));
				}
			}
		}
		if (h.slider[i]->is_visible() != slide) {
			h.slider[i]->set_visible(slide);
		}
	}
}

// ---- Air support: the scout helicopter (same airframe as the supply / troop helicopter) and the decoy
// beacons it drops: a ~2.6 m tripod mast with a siren horn and an orange lamp that flashes while it wails.

namespace {

const Color K_DECOY_LAMP = hex(0xFF8A1E);

void build_decoy_mast(MeshBuilder &mb) {
	const Color steel = hex(0x4A4F52), dark = hex(0x2A2D2F), drab = hex(0x5C5A3E);
	const Vector2 u(0.5f, 0.5f);
	// Drop canister it came down in (squat drum), tripod legs, mast, siren horn, lamp housing.
	mb.block(Vector3(0, 0, 0), Vector2(0.32f, 0.32f), Vector2(0.28f, 0.28f), 0.45f, Vector3(), drab, u);
	for (int i = 0; i < 3; ++i) {
		const float a = static_cast<float>(i) * 2.0944f;
		mb.limb(Vector3(std::cos(a) * 0.9f, 0.0f, std::sin(a) * 0.9f), Vector3(0, 1.1f, 0), 0.03f, 0.03f, dark, u);
	}
	mb.limb(Vector3(0, 0.4f, 0), Vector3(0, 2.45f, 0), 0.045f, 0.035f, steel, u);
	mb.block(Vector3(0, 2.1f, 0.05f), Vector2(0.12f, 0.12f), Vector2(0.2f, 0.06f), 0.22f, Vector3(0, 0, 0.18f), dark, u); // horn
	mb.block(Vector3(0, 2.45f, 0), Vector2(0.11f, 0.11f), Vector2(0.11f, 0.11f), 0.06f, Vector3(), dark, u); // lamp base
}

} // namespace

void DPWorld::build_air_support() {
	make_heli(scout_vis_, "ScoutHelicopter");
	MeshBuilder mast;
	build_decoy_mast(mast);
	decoy_mast_mm_.init(content_, mast.build(m_model_), false, true, 4, true, false);
	Ref<StandardMaterial3D> lamp = make_mat(K_DECOY_LAMP, 1.0f);
	lamp->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	decoy_lamp_mm_.init(content_, box(Vector3(0.2f, 0.2f, 0.2f), lamp), false, false, 4, true, false);
	build_jet();
}

void DPWorld::update_air_support(float real_dt) {
	if (!scout_vis_.root) {
		return;
	}
	update_heli(scout_vis_, game_.scout_flight(), -1, real_dt, 0.3f); // no wash slot: it never comes low
	// Decoys: mast always (until it goes quiet), lamp on for 0.25 s of every 0.7 s, out of step per decoy.
	int n = 0, lit = 0;
	for (const dp::Lure &l : game_.lures()) {
		if (l.decoy) {
			++n;
			lit += std::fmod(anim_time_ + static_cast<float>(l.id) * 0.37f, 0.7f) < 0.25f ? 1 : 0;
		}
	}
	float *pm = decoy_mast_mm_.begin(n);
	float *pl = decoy_lamp_mm_.begin(lit);
	int km = 0, kl = 0;
	for (const dp::Lure &l : game_.lures()) {
		if (!l.decoy) {
			continue;
		}
		const float yaw = static_cast<float>(l.id) * 1.7f;
		const Vector3 g = world_pos(l.x, l.y);
		put_yaw(pm + km++ * decoy_mast_mm_.stride(), yaw, Vector3(1, 1, 1), g);
		if (std::fmod(anim_time_ + static_cast<float>(l.id) * 0.37f, 0.7f) < 0.25f) {
			put_yaw(pl + kl++ * decoy_lamp_mm_.stride(), yaw, Vector3(1, 1, 1), g + Vector3(0, 2.61f, 0));
		}
	}
	decoy_mast_mm_.end();
	decoy_lamp_mm_.end();
	update_jet(real_dt);
}

// ---- Jet strikes: a generic swept-wing ground-attack jet (~16 m, nose at -Z like the helicopters),
// grey, twin tail; an orange afterburner glow on the way out, two contrails once it climbs; the bombs
// it drops (olive, finned), pitched nose-down as they fall.

namespace {

// Flat swept panel (wing / stabiliser / fin) from a root chord to a tip chord, `th` thick.
// root: (x, y, z_front, z_back) at the root; tip the same at the tip.
void jet_panel(MeshBuilder &mb, const Vector4 &root, const Vector4 &tip, float th, const Color &c) {
	const Vector3 k[8] = {
		Vector3(root.x, root.y - th, root.z), Vector3(tip.x, tip.y - th, tip.z), Vector3(tip.x, tip.y - th, tip.w), Vector3(root.x, root.y - th, root.w),
		Vector3(root.x, root.y + th, root.z), Vector3(tip.x, tip.y + th, tip.z), Vector3(tip.x, tip.y + th, tip.w), Vector3(root.x, root.y + th, root.w)
	};
	mb.hex(k, c, Vector2(), false);
}

// Vertical fin: root chord on the fuselage at (x, y), tip `h` higher and `cant` outwards.
void jet_fin(MeshBuilder &mb, float x, float y, float zf, float zb, float h, float tzf, float tzb, float cant, const Color &c) {
	const float t = 0.08f;
	const Vector3 k[8] = {
		Vector3(x - t, y, zf), Vector3(x - t + cant, y + h, tzf), Vector3(x - t + cant, y + h, tzb), Vector3(x - t, y, zb),
		Vector3(x + t, y, zf), Vector3(x + t + cant, y + h, tzf), Vector3(x + t + cant, y + h, tzb), Vector3(x + t, y, zb)
	};
	mb.hex(k, c, Vector2(), false);
}

void build_jet_body(MeshBuilder &mb) {
	const Color grey = hex(0x7D848A), dark = hex(0x4E5459), glass = hex(0x2A3440), metal = hex(0x3A3A3A);
	const Vector2 u;
	// Fuselage, nose cone, canopy, intakes, engine nozzles.
	mb.limb(Vector3(0, 1.0f, 7.0f), Vector3(0, 1.0f, -5.5f), 0.75f, 0.7f, grey, u);
	mb.limb(Vector3(0, 1.0f, -5.5f), Vector3(0, 0.95f, -8.5f), 0.7f, 0.12f, grey, u);
	mb.limb(Vector3(0, 1.75f, -4.6f), Vector3(0, 1.65f, -2.4f), 0.36f, 0.3f, glass, u);
	for (const float sx : { -1.0f, 1.0f }) {
		mb.limb(Vector3(sx * 1.05f, 1.05f, -1.0f), Vector3(sx * 1.0f, 1.05f, 7.2f), 0.45f, 0.5f, dark, u); // engine pods
		mb.limb(Vector3(sx * 1.0f, 1.05f, 7.2f), Vector3(sx * 1.0f, 1.05f, 7.7f), 0.42f, 0.36f, metal, u); // nozzles
		// Swept wings (root chord -1.5..2.8 at the fuselage, tip 2.6..4.0 at 7 m span), slight dihedral.
		jet_panel(mb, Vector4(sx * 0.7f, 0.95f, -1.5f, 2.8f), Vector4(sx * 7.0f, 1.25f, 2.6f, 4.0f), 0.1f, grey);
		// Horizontal stabilisers.
		jet_panel(mb, Vector4(sx * 0.7f, 1.0f, 5.4f, 7.4f), Vector4(sx * 3.4f, 1.0f, 7.0f, 8.0f), 0.07f, grey);
		// Twin vertical tails, canted out.
		jet_fin(mb, sx * 1.15f, 1.4f, 4.6f, 7.4f, 3.0f, 6.9f, 8.3f, sx * 0.45f, dark);
		// Bomb pylons under the wings.
		mb.block(Vector3(sx * 3.0f, 0.55f, 0.4f), Vector2(0.08f, 0.6f), Vector2(0.08f, 0.6f), 0.4f, Vector3(), metal, u);
	}
}

void build_jet_bomb(MeshBuilder &mb) {
	const Color olive = hex(0x55573A), fin = hex(0x3F412C);
	const Vector2 u;
	// Nose at -Z, ~2.6 m long, fins at the tail.
	mb.limb(Vector3(0, 0, 1.0f), Vector3(0, 0, -0.9f), 0.22f, 0.22f, olive, u);
	mb.limb(Vector3(0, 0, -0.9f), Vector3(0, 0, -1.4f), 0.22f, 0.05f, olive, u);
	mb.limb(Vector3(0, 0, 1.0f), Vector3(0, 0, 1.25f), 0.22f, 0.12f, olive, u);
	for (int i = 0; i < 4; ++i) {
		const float a = static_cast<float>(i) * 1.5708f + 0.785f;
		mb.limb(Vector3(0, 0, 1.0f), Vector3(std::cos(a) * 0.42f, std::sin(a) * 0.42f, 1.25f), 0.03f, 0.03f, fin, u);
	}
}

} // namespace

void DPWorld::build_jet() {
	jet_vis_ = JetVis();
	MeshBuilder body;
	build_jet_body(body);
	jet_vis_.root = memnew(Node3D);
	jet_vis_.root->set_name("StrikeJet");
	content_->add_child(jet_vis_.root);
	add_mesh(jet_vis_.root, body.build(m_model_), Vector3());
	Ref<StandardMaterial3D> glow = make_mat(Color(1.0f, 0.55f, 0.2f), 1.0f);
	glow->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	glow->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	glow->set_albedo(Color(1.0f, 0.55f, 0.2f, 0.85f));
	// Afterburner: one glow block over both nozzles (two cones of flame read the same at this range).
	jet_vis_.burner = add_mesh(jet_vis_.root, box(Vector3(2.6f, 0.6f, 2.2f), glow), Vector3(0, 1.05f, 8.8f));
	jet_vis_.burner->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	jet_vis_.burner->set_visible(false);
	Ref<StandardMaterial3D> trail = make_mat(Color(1, 1, 1), 1.0f);
	trail->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	trail->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	trail->set_albedo(Color(0.95f, 0.96f, 1.0f, 0.35f));
	constexpr float TRAIL_LEN = 160.0f;
	for (int i = 0; i < 2; ++i) {
		const float sx = i == 0 ? -1.0f : 1.0f;
		jet_vis_.trail[i] = add_mesh(jet_vis_.root, box(Vector3(0.5f, 0.5f, TRAIL_LEN), trail), Vector3(sx * 7.0f, 1.25f, 4.0f + TRAIL_LEN * 0.5f));
		jet_vis_.trail[i]->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		jet_vis_.trail[i]->set_visible(false);
	}
	jet_vis_.root->set_visible(false);
	MeshBuilder bomb;
	build_jet_bomb(bomb);
	jet_bomb_mm_.init(content_, bomb.build(m_model_), false, true, 4, true, false);
}

void DPWorld::update_jet(float real_dt) {
	(void)real_dt;
	if (!jet_vis_.root) {
		return;
	}
	const dp::JetFlight &f = game_.jet_flight();
	const bool show = f.phase > 0;
	if (jet_vis_.root->is_visible() != show) {
		jet_vis_.root->set_visible(show);
	}
	if (show) {
		const float g = ground(f.target.x, f.target.y);
		// Level on the run in, nose up while it climbs out.
		const float pitch = f.phase == 3 ? std::min(0.35f, f.out_t * 0.25f) : 0.0f;
		const Basis bas = Basis(Vector3(0, 1, 0), f.yaw) * Basis(Vector3(1, 0, 0), pitch);
		jet_vis_.root->set_transform(Transform3D(bas, Vector3(f.x, g + f.alt, f.y)));
		const bool burner = f.phase == 3;
		if (jet_vis_.burner->is_visible() != burner) {
			jet_vis_.burner->set_visible(burner);
		}
		const bool trails = f.alt > dp::JET_ALT + 40.0f; // contrails once it has climbed
		for (MeshInstance3D *t : jet_vis_.trail) {
			if (t->is_visible() != trails) {
				t->set_visible(trails);
			}
		}
	}
	// Falling bombs, pitched nose-down along the flight line as they drop. None falling (no jet up,
	// or before the release / after the last impact): the batch is sent once more to hide it, then
	// left alone instead of re-uploading an empty buffer every frame.
	const std::vector<dp::JetBomb> &bombs = game_.jet_bombs();
	if (bombs.empty() && jet_bomb_mm_.visible == 0) {
		return;
	}
	float *p = jet_bomb_mm_.begin(static_cast<int>(bombs.size()));
	int k = 0;
	for (const dp::JetBomb &b : bombs) {
		const float yaw = dp::yaw_of(b.to.x - b.from.x, b.to.y - b.from.y);
		const float u = std::clamp(b.t / dp::JET_FALL_S, 0.0f, 1.0f);
		const Basis bas = Basis(Vector3(0, 1, 0), yaw) * Basis(Vector3(1, 0, 0), -0.2f - 1.1f * u);
		put_basis(p + k++ * jet_bomb_mm_.stride(), bas, Vector3(b.x, ground(b.to.x, b.to.y) + b.alt, b.y));
	}
	jet_bomb_mm_.end();
}

// ---------------------------------------------------------------- forest clearing

namespace {

const Color K_STAKE = hex(0x8A6A45); // raw wood
const Color K_TAPE = hex(0xF2664D); // brand Flare: survey tape
const Color K_STUMP = hex(0x5A4630);
const Color K_STUMP_CUT = hex(0xC9A877); // fresh cut face

// Survey stake with a band of tape at the top (one per marked cell, cheap: 2 boxes).
Ref<ArrayMesh> make_stake_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	mb.block(Vector3(0, -0.1f, 0), Vector2(0.035f, 0.035f), Vector2(0.025f, 0.025f), 0.85f, Vector3(), K_STAKE, Vector2());
	mb.block(Vector3(0, 0.55f, 0), Vector2(0.045f, 0.045f), Vector2(0.045f, 0.045f), 0.14f, Vector3(), K_TAPE, Vector2());
	ybox(mb, Vector3(0.09f, 0.6f, 0.0f), Vector2(0.09f, 0.012f), Vector2(0.07f, 0.008f), 0.05f, -0.5f, K_TAPE); // tail
	return mb.build(mat);
}

// Tree stump: a short tapered octagon-ish block with a pale cut face (unit: trunk of a 1.0 scale tree).
Ref<ArrayMesh> make_stump_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	mb.block(Vector3(0, -0.08f, 0), Vector2(0.2f, 0.2f), Vector2(0.15f, 0.15f), 0.38f, Vector3(), K_STUMP, Vector2());
	mb.block(Vector3(0, 0.3f, 0), Vector2(0.14f, 0.14f), Vector2(0.14f, 0.14f), 0.015f, Vector3(), K_STUMP_CUT, Vector2());
	for (int i = 0; i < 3; ++i) { // root flares
		const float a = 0.7f + 2.1f * static_cast<float>(i);
		ybox(mb, Vector3(std::cos(a) * 0.2f, -0.05f, std::sin(a) * 0.2f), Vector2(0.09f, 0.05f), Vector2(0.05f, 0.03f), 0.14f, a, K_STUMP);
	}
	return mb.build(mat);
}

} // namespace

void DPWorld::build_clearing() {
	// Stakes only at working zoom (gone by ~110 m; the clearing tool draws its own overlay too);
	// stumps fade a little sooner, they are ground detail.
	clear_marks_mm_.init(content_, make_stake_mesh(model_mat(110.0f, 80.0f)), false, false, 64, false, false);
	stumps_mm_.init(content_, make_stump_mesh(model_mat(90.0f, 60.0f)), false, true, 64, false, false);
	seen_clearing_ver_ = 0xFFFFFFFFu;
	seen_stumps_ = ~0ull;
	seen_cleared_ = game_.cleared_flushed();
	seen_clear_flushes_ = game_.clear_flushes();
	seen_trees_valid_ = false; // the first sync after a (re)build is a full one
}

void DPWorld::update_clearing_visuals() {
	const int w = game_.terrain.w;
	if (seen_clearing_ver_ != game_.clearing_version()) {
		seen_clearing_ver_ = game_.clearing_version();
		const int n = game_.clearing_queued();
		float *p = clear_marks_mm_.begin(n);
		int k = 0;
		game_.for_each_clearing([&](int cell, float) {
			if (k >= n) {
				return;
			}
			const uint32_t h = mix32(static_cast<uint32_t>(cell) * 2654435761u + 31u);
			const dp::Vec2 c = dp::cell_center(cell % w, cell / w);
			// Off-centre, so a marked block reads as a field of stakes rather than a grid.
			const float ox = (hash01(h) - 0.5f) * 1.1f, oz = (hash01(h + 1u) - 0.5f) * 1.1f;
			put_yaw(p + k * clear_marks_mm_.stride(), hash01(h + 2u) * 6.283f, Vector3(1, 0.85f + 0.3f * hash01(h + 3u), 1),
					world_pos(c.x + ox, c.y + oz, 0.0f));
			++k;
		});
		clear_marks_mm_.count = k;
		clear_marks_mm_.end();
	}
	// Stumps on felled cells that are still open ground (a building or road over them hides them).
	const std::vector<int> &cut = game_.cleared_cells();
	const size_t done = std::min(game_.cleared_flushed(), cut.size());
	const uint64_t sig = (static_cast<uint64_t>(done) << 32) ^ game_.structures_version ^ (static_cast<uint64_t>(game_.roads_version()) << 20);
	if (sig == seen_stumps_) {
		return;
	}
	seen_stumps_ = sig;
	const std::vector<dp::Tree> &trees = game_.terrain.trees;
	auto by_cell = [](const dp::Tree &t, int cell) { return t.cell < cell; };
	int total = 0;
	for (size_t i = 0; i < done; ++i) {
		const int c = cut[i];
		if (game_.struct_at[static_cast<size_t>(c)] >= 0 || game_.road_at(c) != 0 || game_.terrain.cells[static_cast<size_t>(c)] != dp::Terrain::Grass) {
			continue;
		}
		auto it = std::lower_bound(trees.begin(), trees.end(), c, by_cell);
		for (; it != trees.end() && it->cell == c; ++it) {
			++total;
		}
	}
	float *p = stumps_mm_.begin(total);
	int k = 0;
	for (size_t i = 0; i < done && k < total; ++i) {
		const int c = cut[i];
		if (game_.struct_at[static_cast<size_t>(c)] >= 0 || game_.road_at(c) != 0 || game_.terrain.cells[static_cast<size_t>(c)] != dp::Terrain::Grass) {
			continue;
		}
		auto it = std::lower_bound(trees.begin(), trees.end(), c, by_cell);
		for (; it != trees.end() && it->cell == c && k < total; ++it) {
			const uint32_t h = mix32(static_cast<uint32_t>(it - trees.begin()) * 2246822519u + 5u);
			const float sc = 0.8f + 0.5f * it->scale * 0.5f;
			put_yaw(p + k * stumps_mm_.stride(), hash01(h) * 6.283f, Vector3(sc, 0.7f + 0.6f * hash01(h + 1u), sc), world_pos(it->x, it->y, 0.0f));
			++k;
		}
	}
	stumps_mm_.count = k;
	stumps_mm_.end();
}

// ---------------------------------------------------------------- trenches

namespace {

const Color K_TRENCH_STRING = hex(0xE8DCC0); // pale survey string
const Color K_TRENCH_PEG = hex(0x8A6A45);
const Color K_TRENCH_SPOIL = hex(0x5C4A33); // thrown-up earth
const Color K_TRENCH_EMPTY = hex(0x17120D); // an empty pit reads as a hole
const Color K_TRENCH_FULL = hex(0x5A3A30); // full of the dead: bridged

// Outline of one marked cell (2 m): four thin strips of string just above the ground, pegs at the corners.
Ref<ArrayMesh> make_trench_mark_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	const float r = 0.85f, y = 0.05f, w = 0.05f;
	const Vector3 c[4] = { Vector3(-r, y, -r), Vector3(r, y, -r), Vector3(r, y, r), Vector3(-r, y, r) };
	for (int i = 0; i < 4; ++i) {
		strip(mb, c[i], c[(i + 1) % 4], w, K_TRENCH_STRING);
		mb.block(Vector3(c[i].x, -0.1f, c[i].z), Vector2(0.03f, 0.03f), Vector2(0.02f, 0.02f), 0.35f, Vector3(), K_TRENCH_PEG, Vector2());
	}
	return mb.build(mat);
}

// The pit of a dug cell: a flat slab slightly above the ground (white: the instance colour paints it).
Ref<ArrayMesh> make_trench_pit_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	mb.block(Vector3(0, -0.2f, 0), Vector2(0.92f, 0.92f), Vector2(0.92f, 0.92f), 0.26f, Vector3(), Color(1, 1, 1), Vector2());
	return mb.build(mat);
}

// Spoil around the pit: four low earth banks on the cell edge (neighbouring trench cells overlap them).
Ref<ArrayMesh> make_trench_rim_mesh(const Ref<Material> &mat) {
	MeshBuilder mb;
	for (int i = 0; i < 4; ++i) {
		const float a = static_cast<float>(i) * dp::PI * 0.5f;
		ybox(mb, Vector3(std::cos(a) * 0.95f, -0.1f, std::sin(a) * 0.95f), Vector2(0.14f, 1.0f), Vector2(0.06f, 0.95f), 0.26f, a, K_TRENCH_SPOIL);
	}
	return mb.build(mat);
}

} // namespace

namespace {
// Darker = emptier; fills towards a dull red-brown heap of bodies, bridged when full.
Color trench_pit_color(int fill) {
	const float f = static_cast<float>(fill) / static_cast<float>(dp::TRENCH_FILL);
	return K_TRENCH_EMPTY.lerp(K_TRENCH_FULL, std::clamp(f, 0.0f, 1.0f));
}
} // namespace

void DPWorld::build_trenches() {
	trench_marks_mm_.init(content_, make_trench_mark_mesh(model_mat()), false, false, 64, false, false);
	Ref<StandardMaterial3D> pit = model_mat();
	trench_pit_mm_.init(content_, make_trench_pit_mesh(pit), true, false, 64, false, false);
	trench_rim_mm_.init(content_, make_trench_rim_mesh(model_mat()), false, true, 64, false, false);
	seen_trench_ver_ = seen_trench_fill_ver_ = 0xFFFFFFFFu;
	seen_trench_dug_ver_ = 0xFFFFFFFFu; // a new game builds the splat map itself
}

void DPWorld::update_trench_visuals() {
	if (!trench_pit_mm_.inst) {
		return;
	}
	if (seen_trench_dug_ver_ != game_.trench_dug_version()) {
		// Cells dug or filled in: bare earth under them (worn-ground channel, grass folds away).
		const bool first = seen_trench_dug_ver_ == 0xFFFFFFFFu;
		seen_trench_dug_ver_ = game_.trench_dug_version();
		if (!first) {
			look_.structures_changed(game_);
		}
	}
	// Fill only (walkers falling in, bodies, clearing by day: nearly every frame at night): recolour the
	// pits in place. Marks, digs and fill-ins rebuild the three batches.
	if (seen_trench_ver_ == game_.trench_layout_version()) {
		if (seen_trench_fill_ver_ != game_.trench_fill_version()) {
			seen_trench_fill_ver_ = game_.trench_fill_version();
			const std::vector<int> &dug = game_.trench_cells();
			const int nd = std::min(static_cast<int>(dug.size()), trench_pit_mm_.count);
			for (int i = 0; i < nd; ++i) {
				const Color col = trench_pit_color(game_.trench_fill(dug[static_cast<size_t>(i)]));
				const float *q = trench_pit_mm_.bufs[trench_pit_mm_.cur].ptr() + i * trench_pit_mm_.stride() + 12;
				if (q[0] != col.r || q[1] != col.g || q[2] != col.b) {
					trench_pit_mm_.set_color(i, col);
				}
			}
		}
		return;
	}
	seen_trench_ver_ = game_.trench_layout_version();
	seen_trench_fill_ver_ = game_.trench_fill_version();
	const int w = game_.terrain.w;
	// Tilted to the terrain under the cell so slabs and strings follow the slope.
	auto basis_at = [&](float x, float y) {
		const float d = 0.9f;
		const float hx = ground(x + d, y) - ground(x - d, y), hz = ground(x, y + d) - ground(x, y - d);
		const Vector3 n = Vector3(-hx, 2.0f * d, -hz).normalized();
		if (n.y > 0.9999f) {
			return Basis();
		}
		return Basis(Vector3(0, 1, 0).cross(n).normalized(), std::acos(std::clamp(n.y, -1.0f, 1.0f)));
	};
	const int nq = game_.trench_queued();
	float *pm = trench_marks_mm_.begin(nq);
	int k = 0;
	game_.for_each_trench_job([&](int cell, float) {
		if (k >= nq) {
			return;
		}
		const dp::Vec2 c = dp::cell_center(cell % w, cell / w);
		put_basis(pm + k * trench_marks_mm_.stride(), basis_at(c.x, c.y), world_pos(c.x, c.y, 0.0f));
		++k;
	});
	trench_marks_mm_.count = k;
	trench_marks_mm_.end();
	const std::vector<int> &dug = game_.trench_cells();
	const int nd = static_cast<int>(dug.size());
	float *pp = trench_pit_mm_.begin(nd);
	float *pr = trench_rim_mm_.begin(nd);
	const int sp = trench_pit_mm_.stride(), sr = trench_rim_mm_.stride();
	for (int i = 0; i < nd; ++i) {
		const int cell = dug[static_cast<size_t>(i)];
		const dp::Vec2 c = dp::cell_center(cell % w, cell / w);
		const Basis b = basis_at(c.x, c.y);
		const Vector3 o = world_pos(c.x, c.y, 0.0f);
		put_basis(pp + i * sp, b, o);
		const Color col = trench_pit_color(game_.trench_fill(cell));
		float *q = pp + i * sp + 12;
		q[0] = col.r;
		q[1] = col.g;
		q[2] = col.b;
		q[3] = 1.0f;
		const uint32_t h = mix32(static_cast<uint32_t>(cell) * 2654435761u + 13u);
		put_basis(pr + i * sr, b * Basis::from_scale(Vector3(1.0f, 0.8f + 0.4f * hash01(h), 1.0f)), o);
	}
	trench_pit_mm_.count = nd;
	trench_rim_mm_.count = nd;
	trench_pit_mm_.end();
	trench_rim_mm_.end();
}

// ---------------------------------------------------------------- artillery (mortar pit, howitzer)

namespace {

// Barrel elevation for a target `d` metres out: a mortar lobs high (80 deg close .. 45 deg at max
// range), a howitzer climbs with range (5 .. 45 deg). Radians, positive = muzzle up.
float arty_pitch(dp::Kind k, float d) {
	const float u = std::clamp((d - dp::Game::arty_min_m(k)) / std::max(1.0f, dp::Game::arty_max_m(k) - dp::Game::arty_min_m(k)), 0.0f, 1.0f);
	return k == dp::Kind::Howitzer ? (5.0f + 40.0f * std::sqrt(u)) * dp::DEG : (80.0f - 35.0f * u) * dp::DEG;
}

} // namespace

void DPWorld::make_artillery_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	const bool how = s.kind == dp::Kind::Howitzer;
	const uint32_t seed = static_cast<uint32_t>(s.x) * 73856093u ^ static_cast<uint32_t>(s.y) * 19349663u;
	const float front = dp::rotation_to_yaw(s.rotation); // the gun's rest bearing
	const float back = dp::wrap_angle(front + dp::PI); // bearing of the open side (behind the gun)
	{
		MeshBuilder mb;
		if (!how) {
			// Mortar pit: an octagon of sandbags (3 rows) with a gap at the back, a dug floor, ammo
			// crates against the inner wall.
			const float r = 1.65f;
			for (int i = 0; i < 8; ++i) {
				const float a0 = back + (static_cast<float>(i) + 0.5f) * dp::PI / 4.0f, a1 = a0 + dp::PI / 4.0f;
				if (i == 7) {
					continue; // the entrance (straddles `back`)
				}
				const Vector3 p0(-std::sin(a0) * r, 0, -std::cos(a0) * r), p1(-std::sin(a1) * r, 0, -std::cos(a1) * r);
				sandbag_wall(mb, p0, p1, 3, seed + static_cast<uint32_t>(i) * 131u);
			}
			disc(mb, Vector3(0, 0.02f, 0), 1.45f, 12, hex(0x4A4232));
			for (int c = 0; c < 2; ++c) {
				const float a = back + (c ? 1.9f : -1.9f);
				const Vector3 b(-std::sin(a) * 1.1f, 0.02f, -std::cos(a) * 1.1f);
				ybox(mb, b, Vector2(0.28f, 0.17f), Vector2(0.28f, 0.17f), 0.22f, a, hex(0x4C5132));
				ybox(mb, b + Vector3(0, 0.22f, 0), Vector2(0.27f, 0.16f), Vector2(0.27f, 0.16f), 0.2f, a + 0.1f, hex(0x565B3A));
			}
		} else {
			// Howitzer position: a packed-earth berm all round a 5 m square with an entrance in the
			// back, a pad of planks under the gun, stacked shell crates by the entrance. Low enough
			// (0.9 m) for the barrel to clear it at any bearing.
			const float hx = 2.7f, bw = 0.55f, bh = 0.9f;
			const float cs = std::cos(front), sn = std::sin(front);
			auto P = [&](float x, float z) { return Vector3(x * cs + z * sn, 0, -x * sn + z * cs); };
			// Local frame (turned by `front`): -Z = front, +Z = back (entrance).
			ybox(mb, P(0, -hx), Vector2(hx + bw, bw), Vector2(hx + bw * 0.3f, bw * 0.3f), bh, front, K_BERM); // front
			for (int sd = 0; sd < 2; ++sd) {
				const float x = sd ? hx : -hx;
				ybox(mb, P(x, 0), Vector2(bw, hx - bw), Vector2(bw * 0.3f, hx - bw), bh, front, K_BERM); // sides
				const float xb = sd ? (hx + 1.0f) * 0.5f + 0.1f : -(hx + 1.0f) * 0.5f - 0.1f; // back, either side of the entrance
				ybox(mb, P(xb, hx), Vector2((hx - 1.0f) * 0.5f + bw, bw), Vector2((hx - 1.0f) * 0.5f + bw * 0.3f, bw * 0.3f), bh, front, K_BERM);
			}
			disc(mb, Vector3(0, 0.03f, 0), 2.2f, 10, hex(0x4E4535), front);
			for (int c = 0; c < 3; ++c) {
				ybox(mb, P(1.9f, 2.0f) + Vector3(0, c * 0.24f, 0), Vector2(0.4f, 0.2f), Vector2(0.4f, 0.2f), 0.24f, front + c * 0.15f, hex(0x4C5132));
			}
			for (int b = 0; b < 4; ++b) { // spent brass by the trail
				const Vector3 q = P(-1.6f + b * 0.18f, 1.7f + hash01(seed + b) * 0.4f);
				tube(mb, q + Vector3(0, 0.08f, 0), q + Vector3(0.05f, 0.08f, 0.55f), 0.075f, hex(0xA88A3C));
			}
		}
		add_built(root, mb, m_model_);
	}
	Node3D *turret = memnew(Node3D);
	turret->set_position(Vector3(0, how ? 0.0f : 0.05f, 0));
	turret->set_rotation(Vector3(0, s.arty.yaw, 0));
	root->add_child(turret);
	v.turret = turret;
	Node3D *elev = memnew(Node3D);
	Node3D *barrel = memnew(Node3D);
	float tip = 0.0f;
	if (!how) {
		// Mortar: baseplate, tube from the plate up the elevation, bipod to the tube's middle.
		add_mesh(turret, cylinder(0.32f, 0.36f, 0.06f, m_dark_metal_, 10), Vector3(0, 0.03f, 0.1f));
		elev->set_position(Vector3(0, 0.08f, 0.1f));
		turret->add_child(elev);
		elev->add_child(barrel);
		const float L = 1.3f;
		tip = L;
		add_mesh(barrel, cylinder(0.055f, 0.06f, L, m_olive_, 10), Vector3(0, 0, -L * 0.5f), Vector3(dp::PI * 0.5f, 0, 0));
		add_mesh(barrel, cylinder(0.075f, 0.075f, 0.08f, m_dark_metal_, 10), Vector3(0, 0, -L + 0.04f), Vector3(dp::PI * 0.5f, 0, 0));
		for (int sd = 0; sd < 2; ++sd) { // bipod legs (fixed: close enough at every elevation)
			add_mesh(turret, cylinder(0.02f, 0.02f, 0.75f, m_steel_, 5), Vector3(sd ? 0.16f : -0.16f, 0.34f, -0.18f), Vector3(-0.2f, 0, sd ? 0.25f : -0.25f));
		}
	} else {
		// Howitzer: split trails, two wheels on an axle, shield, cradle + recuperator, long barrel
		// with a muzzle brake. The barrel node slides back on recoil.
		for (int sd = 0; sd < 2; ++sd) {
			const float x = sd ? 0.35f : -0.35f;
			add_mesh(turret, box(Vector3(0.14f, 0.14f, 2.0f), m_olive_), Vector3(x * 1.6f, 0.25f, 1.1f), Vector3(0.15f, sd ? -0.22f : 0.22f, 0));
			add_mesh(turret, box(Vector3(0.4f, 0.3f, 0.06f), m_steel_), Vector3(x * 2.7f, 0.12f, 2.05f)); // spade
			add_mesh(turret, cylinder(0.48f, 0.48f, 0.22f, m_dark_metal_, 14), Vector3(sd ? 0.95f : -0.95f, 0.48f, 0), Vector3(0, 0, dp::PI * 0.5f));
			add_mesh(turret, cylinder(0.2f, 0.2f, 0.24f, m_olive_, 10), Vector3(sd ? 0.95f : -0.95f, 0.48f, 0), Vector3(0, 0, dp::PI * 0.5f));
		}
		add_mesh(turret, cylinder(0.07f, 0.07f, 1.9f, m_steel_, 8), Vector3(0, 0.48f, 0), Vector3(0, 0, dp::PI * 0.5f)); // axle
		add_mesh(turret, box(Vector3(0.7f, 0.35f, 0.9f), m_olive_), Vector3(0, 0.75f, 0.1f)); // carriage
		add_mesh(turret, box(Vector3(1.8f, 0.9f, 0.05f), m_olive_), Vector3(0, 1.15f, -0.45f), Vector3(-0.12f, 0, 0)); // shield
		elev->set_position(Vector3(0, 1.1f, 0.15f));
		turret->add_child(elev);
		add_mesh(elev, box(Vector3(0.42f, 0.36f, 1.5f), m_olive_), Vector3(0, -0.05f, -0.1f)); // cradle
		elev->add_child(barrel);
		const float L = 4.3f;
		tip = L - 0.6f;
		add_mesh(barrel, cylinder(0.085f, 0.11f, L, m_olive_, 12), Vector3(0, 0.08f, 0.6f - L * 0.5f), Vector3(dp::PI * 0.5f, 0, 0));
		add_mesh(barrel, cylinder(0.065f, 0.065f, 1.6f, m_steel_, 8), Vector3(0, -0.12f, -0.3f), Vector3(dp::PI * 0.5f, 0, 0)); // recuperator
		add_mesh(barrel, box(Vector3(0.3f, 0.2f, 0.38f), m_dark_metal_), Vector3(0, 0.08f, 0.6f - L + 0.12f)); // muzzle brake
		add_mesh(barrel, box(Vector3(0.36f, 0.34f, 0.5f), m_steel_), Vector3(0, 0.08f, 0.75f)); // breech
	}
	v.ciws_elev = elev;
	v.arty_barrel = barrel;
	const float flash_z = how ? -(tip) - 0.2f : -tip - 0.05f;
	v.flash_mesh = add_mesh(barrel, flash_mesh_, Vector3(0, how ? 0.08f : 0.0f, flash_z));
	v.flash_mesh->set_scale(how ? Vector3(2.4f, 2.4f, 1.6f) : Vector3(1.2f, 1.2f, 0.9f));
	v.flash_mesh->set_visible(false);
	v.flash_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.flash_light = memnew(OmniLight3D);
	v.flash_light->set_color(C_MUZZLE);
	v.flash_light->set_param(Light3D::PARAM_RANGE, how ? 22.0f : 10.0f);
	v.flash_light->set_param(Light3D::PARAM_ENERGY, how ? 8.0f : 4.0f);
	v.flash_light->set_shadow(false);
	v.flash_light->set_visible(false);
	v.flash_light->set_position(Vector3(0, 0.1f, flash_z - 0.4f));
	barrel->add_child(v.flash_light);
	v.arty_fired = s.arty.fired;
	v.ciws_pitch = arty_pitch(s.kind, how ? 400.0f : 120.0f);
	update_artillery_visual(v, s, 0.0f);
}

void DPWorld::update_artillery_visual(StructVisual &v, const dp::Structure &s, float real_dt) {
	if (!v.turret || !v.ciws_elev || !v.arty_barrel) {
		return;
	}
	const bool how = s.kind == dp::Kind::Howitzer;
	const float sim = real_dt * static_cast<float>(time_scale_);
	v.turret->set_rotation(Vector3(0, s.arty.yaw, 0));
	if (s.arty.rounds_left > 0) {
		const dp::Vec2 c = s.center();
		const float want = arty_pitch(s.kind, std::hypot(s.arty.tx - c.x, s.arty.ty - c.y));
		v.ciws_pitch += (want - v.ciws_pitch) * std::min(1.0f, sim * (how ? 1.5f : 4.0f));
	}
	v.ciws_elev->set_rotation(Vector3(v.ciws_pitch, 0, 0));
	if (s.arty.fired != v.arty_fired) {
		v.arty_fired = s.arty.fired;
		v.arty_recoil = 1.0f;
		const uint32_t h = static_cast<uint32_t>(s.x * 7919 + s.y) ^ static_cast<uint32_t>(anim_time_ * 1000.0f);
		v.flash_mesh->set_rotation(Vector3(0, 0, hash01(h) * dp::PI));
	}
	v.arty_recoil = std::max(0.0f, v.arty_recoil - sim * (how ? 1.2f : 4.0f));
	// Recoil: a hard kick back, a slow run-out (howitzer); the mortar tube barely moves.
	const float kick = v.arty_recoil * v.arty_recoil * (how ? 0.7f : 0.06f);
	v.arty_barrel->set_position(Vector3(0, 0, kick));
	const bool flash = s.arty.flash > 0.0f;
	if (v.flash_mesh->is_visible() != flash) {
		v.flash_mesh->set_visible(flash);
		v.flash_light->set_visible(flash);
	}
}

// ---- Power-grid pass: stand-alone searchlight. Ground: a 5 m timber light tower (four splayed legs,
// X-braces, a plank deck with a rail, ladder); wall: a steel post clamped on the wall top. The lamp
// head (MG searchlight model, bigger) turns with s.dish and is pitched at its pool of light.
void DPWorld::make_searchlight_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	MeshBuilder mb;
	const bool ow = s.on_wall;
	const float base = ow ? wall_top_height(s.tier) : 0.0f;
	const float deck = ow ? base + 1.1f : 5.0f;
	if (!ow) {
		const float B = 0.85f, Tt = 0.55f;
		for (int i = 0; i < 4; ++i) {
			const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
			abox(mb, Vector3(sx * B - 0.16f, -0.25f, sz * B - 0.16f), Vector3(sx * B + 0.16f, 0.1f, sz * B + 0.16f), K_CONCRETE);
			tube(mb, Vector3(sx * B, 0.0f, sz * B), Vector3(sx * Tt, deck, sz * Tt), 0.07f, hex(0x6B5A44));
		}
		for (int b = 0; b < 2; ++b) {
			const float y0 = 0.4f + b * 2.2f, y1 = y0 + 2.2f;
			auto half = [&](float y) { return B + (Tt - B) * (y / deck); };
			for (int side = 0; side < 4; ++side) {
				const float a0 = side * dp::PI * 0.5f + dp::PI * 0.25f, a1 = a0 + dp::PI * 0.5f;
				const float r0 = half(y0) * std::sqrt(2.0f), r1 = half(y1) * std::sqrt(2.0f);
				tube(mb, Vector3(std::cos(a0) * r0, y0, std::sin(a0) * r0), Vector3(std::cos(a1) * r1, y1, std::sin(a1) * r1), 0.03f, K_GALV_DK);
				tube(mb, Vector3(std::cos(a1) * r0, y0, std::sin(a1) * r0), Vector3(std::cos(a0) * r1, y1, std::sin(a0) * r1), 0.03f, K_GALV_DK);
			}
		}
		abox(mb, Vector3(-0.8f, deck - 0.12f, -0.8f), Vector3(0.8f, deck, 0.8f), hex(0x5E4E3A)); // plank deck
		for (int side = 0; side < 4; ++side) {
			const float a0 = side * dp::PI * 0.5f + dp::PI * 0.25f, a1 = a0 + dp::PI * 0.5f;
			const float R = 0.78f * std::sqrt(2.0f);
			const Vector3 p0(std::cos(a0) * R, deck, std::sin(a0) * R), p1(std::cos(a1) * R, deck, std::sin(a1) * R);
			tube(mb, p0, p0 + Vector3(0, 0.95f, 0), 0.025f, hex(0x6B5A44));
			tube(mb, p0 + Vector3(0, 0.95f, 0), p1 + Vector3(0, 0.95f, 0), 0.022f, hex(0x6B5A44));
		}
		for (float y = 0.3f; y < deck; y += 0.4f) { // ladder rungs on the south face
			tube(mb, Vector3(-0.2f, y, 0.95f - 0.05f * y), Vector3(0.2f, y, 0.95f - 0.05f * y), 0.015f, K_GALV);
		}
		abox(mb, Vector3(-0.2f, 1.0f, 0.65f), Vector3(0.2f, 1.45f, 0.85f), K_OLIVE); // switch box
	} else {
		abox(mb, Vector3(-0.2f, base - 0.3f, -0.2f), Vector3(0.2f, base + 0.06f, 0.2f), K_GALV_DK); // clamp collar
		tube(mb, Vector3(0.0f, base - 0.3f, 0.21f), Vector3(0.0f, base - 1.2f, 0.24f), 0.016f, hex(0x2A2C2A)); // cable down
	}
	tube(mb, Vector3(0, ow ? base : deck, 0), Vector3(0, deck + 0.75f, 0), 0.06f, K_GALV); // lamp post
	add_built(root, mb, m_model_);

	Node3D *turret = memnew(Node3D);
	turret->set_position(Vector3(0, deck + 0.85f, 0));
	turret->set_rotation(Vector3(0, s.dish, 0));
	root->add_child(turret);
	v.turret = turret;
	Node3D *lamp = memnew(Node3D);
	const float h = deck + 0.85f;
	lamp->set_rotation(Vector3(-std::atan2(h - 0.3f, dp::SEARCHLIGHT_REACH), 0, 0));
	lamp->set_scale(Vector3(1.6f, 1.6f, 1.6f));
	turret->add_child(lamp);
	{
		MeshBuilder lm;
		bld::mg_lamp(lm);
		add_built(lamp, lm, m_model_);
	}
	v.searchlight = memnew(SpotLight3D);
	v.searchlight->set_color(C_SEARCH);
	v.searchlight->set_param(Light3D::PARAM_RANGE, 62.0f);
	v.searchlight->set_param(Light3D::PARAM_SPOT_ANGLE, BEAM_HALF_ANGLE + 8.0f);
	v.searchlight->set_param(Light3D::PARAM_SPOT_ATTENUATION, 1.25f);
	v.searchlight->set_param(Light3D::PARAM_ATTENUATION, 0.5f);
	v.searchlight->set_param(Light3D::PARAM_ENERGY, 30.0f);
	v.searchlight->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, 0.45f);
	v.searchlight->set_param(Light3D::PARAM_SHADOW_BIAS, 0.04f);
	v.searchlight->set_position(Vector3(0, 0, -0.4f));
	v.searchlight->set_visible(false);
	lamp->add_child(v.searchlight);
	v.beam = add_mesh(lamp, beam_mesh_, Vector3(0, 0, -0.12f - BEAM_LENGTH * 0.5f), Vector3(-dp::PI * 0.5f, 0, 0));
	v.beam->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	v.beam->set_visible(false);
}

void DPWorld::update_searchlight_visual(StructVisual &v, const dp::Structure &s) {
	v.turret->set_rotation(Vector3(0, s.dish, 0));
	if (v.searchlight->is_visible() != s.running) {
		v.searchlight->set_visible(s.running);
		v.beam->set_visible(s.running);
	}
}

// ---------------------------------------------------------------- air wing (helipads, attack helicopters)

void DPWorld::make_helipad_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// A 5.6 m concrete slab with a painted circle and H, four corner lights (lit at night), a windsock.
	(void)s;
	MeshBuilder mb;
	abox(mb, Vector3(-2.8f, 0.0f, -2.8f), Vector3(2.8f, 0.14f, 2.8f), K_PAD);
	ring(mb, Vector3(0, 0.145f, 0), 2.0f, 2.25f, 32, K_MARK);
	abox(mb, Vector3(-0.85f, 0.14f, -1.0f), Vector3(-0.55f, 0.15f, 1.0f), K_MARK); // H
	abox(mb, Vector3(0.55f, 0.14f, -1.0f), Vector3(0.85f, 0.15f, 1.0f), K_MARK);
	abox(mb, Vector3(-0.55f, 0.14f, -0.15f), Vector3(0.55f, 0.15f, 0.15f), K_MARK);
	for (int c = 0; c < 4; ++c) {
		const float x = (c & 1) ? 2.6f : -2.6f, z = (c & 2) ? 2.6f : -2.6f;
		abox(mb, Vector3(x - 0.08f, 0.14f, z - 0.08f), Vector3(x + 0.08f, 0.3f, z + 0.08f), K_STEEL);
	}
	tube(mb, Vector3(2.75f, 0.14f, -2.75f), Vector3(2.75f, 2.6f, -2.75f), 0.04f, K_STEEL); // windsock mast
	add_built(root, mb, m_model_);
	Node3D *glow = memnew(Node3D);
	root->add_child(glow);
	for (int c = 0; c < 4; ++c) {
		const float x = (c & 1) ? 2.6f : -2.6f, z = (c & 2) ? 2.6f : -2.6f;
		add_mesh(glow, box(Vector3(0.14f, 0.08f, 0.14f), m_red_light_), Vector3(x, 0.34f, z))->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	glow->set_visible(false);
	v.glow = glow;
	add_mesh(root, cylinder(0.12f, 0.2f, 0.9f, make_mat(hex(0xE0782E), 0.8f), 8), Vector3(2.75f, 2.4f, -2.3f), Vector3(dp::PI * 0.5f, 0, 0)); // windsock
}

void DPWorld::build_attack_helis() {
	for (int i = 0; i < dp::HELIPAD_MAX; ++i) {
		make_heli(attack_vis_[i], "AttackHelicopter");
		// Stub wings with a rocket pod each and a chin gun.
		for (int sd = 0; sd < 2; ++sd) {
			const float x = sd ? 1.0f : -1.0f;
			add_mesh(attack_vis_[i].root, box(Vector3(1.3f, 0.08f, 0.55f), m_olive_), Vector3(x, 1.25f, 0.2f));
			add_mesh(attack_vis_[i].root, cylinder(0.2f, 0.2f, 1.2f, m_dark_metal_, 8), Vector3(x * 1.45f, 1.05f, 0.1f), Vector3(dp::PI * 0.5f, 0, 0));
		}
		add_mesh(attack_vis_[i].root, cylinder(0.05f, 0.05f, 1.1f, m_dark_metal_, 6), Vector3(0, 0.45f, -2.9f), Vector3(dp::PI * 0.5f, 0, 0));
		attack_vis_pad_[i] = -1;
	}
}

void DPWorld::update_attack_helis(float real_dt) {
	bool used[dp::HELIPAD_MAX] = {};
	// Keep each helicopter on the slot it had; free slots whose pad is gone.
	for (int i = 0; i < dp::HELIPAD_MAX; ++i) {
		const int p = attack_vis_pad_[i];
		if (p < 0 || static_cast<size_t>(p) >= game_.structures.size() || game_.structures[static_cast<size_t>(p)].kind != dp::Kind::Helipad ||
				!game_.heli_of(p).present()) {
			attack_vis_pad_[i] = -1;
		}
	}
	for (const int pi : game_.heli_pads()) { // cached pad indices: no walk over every structure per frame
		const size_t si = static_cast<size_t>(pi);
		const dp::Structure &s = game_.structures[si];
		if (s.kind != dp::Kind::Helipad || !game_.heli_of(s).present()) {
			continue;
		}
		int slot = -1;
		for (int i = 0; i < dp::HELIPAD_MAX && slot < 0; ++i) {
			slot = attack_vis_pad_[i] == static_cast<int>(si) ? i : -1;
		}
		for (int i = 0; i < dp::HELIPAD_MAX && slot < 0; ++i) {
			if (attack_vis_pad_[i] < 0) {
				slot = i;
				attack_vis_pad_[i] = static_cast<int>(si);
				attack_vis_[i].has_prev = false;
			}
		}
		if (slot < 0) {
			continue;
		}
		used[slot] = true;
		const dp::AttackHeli &h = game_.heli_of(s);
		dp::SupplyFlight f;
		const dp::Vec2 c = s.center();
		f.landing = c;
		f.x = h.x;
		f.y = h.y;
		f.yaw = h.yaw;
		// Height is drawn above the pad's ground: lift it by the local ground difference in flight.
		f.alt = h.alt + (h.flying() ? ground(h.x, h.y) - ground(c.x, c.y) : 0.0f) + 0.14f;
		f.phase = h.flying() ? 1 : 2;
		f.crate = false;
		f.t = h.flying() ? 0.0f : 5.0f; // on the pad: ground idle
		// Parked or rearming: engines off. Inbound/outbound/returning/on station: rotor up.
		const bool off = h.mode == dp::HeliMode::Parked || h.mode == dp::HeliMode::Rearming;
		update_heli(attack_vis_[slot], f, -1, real_dt, 0.15f * static_cast<float>(slot), off);
	}
	for (int i = 0; i < dp::HELIPAD_MAX; ++i) {
		if (!used[i]) {
			dp::SupplyFlight none;
			update_heli(attack_vis_[i], none, -1, real_dt, 0.0f);
		}
	}
}

// ---------------------------------------------------------------- air wing (airstrip, Spectre gunship)

void DPWorld::make_airstrip_visual(StructVisual &v, Node3D *root, const dp::Structure &s) {
	// Asphalt runway (10 m x 72 m) following the ground, white edge lines, threshold bars, centreline
	// dashes; a control shed and a windsock at the apron end (local -z); edge lights lit at night.
	const int q = (s.rotation / 2) % 4; // apron end: 0 north, 1 east, 2 south, 3 west (core strip_axis)
	const float yaw = dp::rotation_to_yaw(q * 2);
	const float W = static_cast<float>(q % 2 == 0 ? s.w : s.h) * dp::CELL; // across
	const float L = static_cast<float>(q % 2 == 0 ? s.h : s.w) * dp::CELL; // along
	const float hx = W * 0.5f, hz = L * 0.5f;
	const dp::Vec2 c = s.center();
	const float base = ground(c.x, c.y);
	const float cs = std::cos(yaw), sn = std::sin(yaw);
	// Ground height under a local point (the shell node turns by yaw about the root).
	constexpr int NZ = 19;
	float hl[NZ], hr[NZ];
	for (int i = 0; i < NZ; ++i) {
		const float z = -hz + L * static_cast<float>(i) / static_cast<float>(NZ - 1);
		for (int sd = 0; sd < 2; ++sd) {
			const float x = sd ? hx : -hx;
			const float wx = c.x + x * cs + z * sn, wy = c.y - x * sn + z * cs;
			(sd ? hr : hl)[i] = ground(wx, wy) - base;
		}
	}
	auto H = [&](float x, float z) {
		const float f = std::clamp((z + hz) / L * static_cast<float>(NZ - 1), 0.0f, static_cast<float>(NZ - 1) - 1e-3f);
		const int i = static_cast<int>(f);
		const float t = f - static_cast<float>(i), u = std::clamp((x + hx) / W, 0.0f, 1.0f);
		const float l = hl[i] + (hl[i + 1] - hl[i]) * t, r = hr[i] + (hr[i + 1] - hr[i]) * t;
		return l + (r - l) * u;
	};
	const Color ASPHALT = hex(0x2F3133), ASPHALT_LT = hex(0x37393B);
	Node3D *shell = memnew(Node3D);
	shell->set_rotation(Vector3(0, yaw, 0));
	root->add_child(shell);
	MeshBuilder mb;
	const Vector3 below(0, -50.0f, 0);
	for (int i = 0; i + 1 < NZ; ++i) {
		const float z0 = -hz + L * static_cast<float>(i) / static_cast<float>(NZ - 1), z1 = -hz + L * static_cast<float>(i + 1) / static_cast<float>(NZ - 1);
		const Vector3 a(-hx, hl[i] + 0.06f, z0), b(hx, hr[i] + 0.06f, z0), cc(hx, hr[i + 1] + 0.06f, z1), d(-hx, hl[i + 1] + 0.06f, z1);
		mb.quad(a, b, cc, d, (a + cc) * 0.5f + below, (i & 1) ? ASPHALT : ASPHALT_LT, Vector2());
		// Shoulders down into the ground.
		mb.quad(a, d, d - Vector3(0, 0.5f, 0), a - Vector3(0, 0.5f, 0), Vector3(0, a.y, (z0 + z1) * 0.5f), K_CONCRETE_DK, Vector2());
		mb.quad(b, cc, cc - Vector3(0, 0.5f, 0), b - Vector3(0, 0.5f, 0), Vector3(0, b.y, (z0 + z1) * 0.5f), K_CONCRETE_DK, Vector2());
	}
	for (int e = 0; e < 2; ++e) { // end caps
		const float z = e ? hz : -hz, y0 = H(-hx, z) + 0.06f, y1 = H(hx, z) + 0.06f;
		mb.quad(Vector3(-hx, y0, z), Vector3(hx, y1, z), Vector3(hx, y1 - 0.5f, z), Vector3(-hx, y0 - 0.5f, z), Vector3(0, y0, 0), K_CONCRETE_DK, Vector2());
	}
	// Painted markings: flat quads just above the asphalt, corners on the ground heights.
	auto paint = [&](float x0, float z0, float x1, float z1) {
		const Vector3 a(x0, H(x0, z0) + 0.075f, z0), b(x1, H(x1, z0) + 0.075f, z0), cc(x1, H(x1, z1) + 0.075f, z1), d(x0, H(x0, z1) + 0.075f, z1);
		mb.quad(a, b, cc, d, (a + cc) * 0.5f + below, K_MARK, Vector2());
	};
	for (int i = 0; i + 1 < NZ; ++i) { // edge lines (per segment so they follow the ground)
		const float z0 = -hz + L * static_cast<float>(i) / static_cast<float>(NZ - 1) + 0.4f * (i == 0), z1 = -hz + L * static_cast<float>(i + 1) / static_cast<float>(NZ - 1) - 0.4f * (i + 2 == NZ);
		paint(-hx + 0.35f, z0, -hx + 0.6f, z1);
		paint(hx - 0.6f, z0, hx - 0.35f, z1);
	}
	for (int e = 0; e < 2; ++e) { // threshold bars at both ends
		const float zs = e ? hz - 4.0f : -hz + 1.0f;
		for (int b = 0; b < 6; ++b) {
			const float x0 = -hx + 1.0f + static_cast<float>(b) * 1.35f + (b >= 3 ? 0.4f : 0.0f);
			paint(x0, zs, x0 + 0.8f, zs + 3.0f);
		}
	}
	for (float z = -hz + 14.0f; z < hz - 8.0f; z += 6.0f) { // centreline dashes
		paint(-0.15f, z, 0.15f, z + 3.0f);
	}
	// Control shed beside the apron end and a windsock mast on the other side.
	const float sy = H(hx - 1.0f, -hz + 1.2f);
	abox(mb, Vector3(hx - 1.9f, sy, -hz + 0.2f), Vector3(hx - 0.1f, sy + 2.4f, -hz + 2.4f), K_TIN);
	abox(mb, Vector3(hx - 2.0f, sy + 2.4f, -hz + 0.1f), Vector3(hx, sy + 2.55f, -hz + 2.5f), K_STEEL); // roof
	abox(mb, Vector3(hx - 1.5f, sy + 1.3f, -hz + 2.4f), Vector3(hx - 0.5f, sy + 1.9f, -hz + 2.43f), K_GLASS); // window
	abox(mb, Vector3(hx - 2.0f, sy, -hz + 0.6f), Vector3(hx - 1.93f, sy + 2.0f, -hz + 1.4f), K_TIMBER); // door
	const float wy = H(-hx + 0.5f, -hz + 1.0f);
	tube(mb, Vector3(-hx + 0.5f, wy, -hz + 1.0f), Vector3(-hx + 0.5f, wy + 3.4f, -hz + 1.0f), 0.05f, K_STEEL);
	// Edge light posts every 8 m on both sides.
	MeshBuilder lights;
	for (float z = -hz + 2.0f; z <= hz - 1.0f; z += 8.0f) {
		for (int sd = 0; sd < 2; ++sd) {
			const float x = sd ? hx - 0.15f : -hx + 0.15f, y = H(x, z) + 0.06f;
			abox(mb, Vector3(x - 0.06f, y, z - 0.06f), Vector3(x + 0.06f, y + 0.25f, z + 0.06f), K_STEEL);
			abox(lights, Vector3(x - 0.09f, y + 0.25f, z - 0.09f), Vector3(x + 0.09f, y + 0.4f, z + 0.09f), hex(0xFFE7A8));
		}
	}
	for (int e = 0; e < 2; ++e) { // threshold lights: green at the far end, red at the apron end
		const float z = e ? hz - 0.3f : -hz + 0.3f;
		for (int b = 0; b < 5; ++b) {
			const float x = -hx + 1.5f + static_cast<float>(b) * 1.75f, y = H(x, z) + 0.06f;
			abox(lights, Vector3(x - 0.1f, y, z - 0.08f), Vector3(x + 0.1f, y + 0.14f, z + 0.08f), e ? hex(0x52FF7A) : hex(0xFF4A3A));
		}
	}
	add_built(shell, mb, m_model_);
	Node3D *glow = memnew(Node3D);
	shell->add_child(glow);
	if (MeshInstance3D *mi = add_built(glow, lights, m_strip_light_)) {
		mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	glow->set_visible(false);
	v.glow = glow;
	add_mesh(shell, cylinder(0.14f, 0.24f, 1.1f, make_mat(hex(0xE0782E), 0.8f), 8), Vector3(-hx + 0.5f, wy + 3.15f, -hz + 1.6f), Vector3(dp::PI * 0.5f, 0, 0)); // windsock
}

namespace {

const float GUNSHIP_PROP_X[4] = { -8.2f, -4.3f, 4.3f, 8.2f };
constexpr float GUNSHIP_PROP_Y = 2.88f, GUNSHIP_PROP_Z = -3.05f;

// Gunship loft section: a rounded ring of n sides around (x, mid height) at z, half width w, bottom y0,
// top y1; flat > 0 squares off the lower half (cargo floor, flat belly). The heli loft() above is
// eight-sided and centred on x = 0, so the gunship has its own for the off-centre nacelles.
struct GsRing {
	float x, z, w, y0, y1, flat;
};

// Point k sits at angle (2k + 1) pi / n from the top, turning towards +x; edge e (points e, e + 1)
// faces 2 (e + 1) pi / n, so with 12 sides edge 5 is the belly and edge 11 the roof.
void gs_ring(const GsRing &r, int n, Vector3 *out) {
	const float cy = 0.5f * (r.y0 + r.y1), hh = 0.5f * (r.y1 - r.y0);
	for (int k = 0; k < n; ++k) {
		const float th = dp::PI * static_cast<float>(2 * k + 1) / static_cast<float>(n);
		const float s = std::sin(th), c = std::cos(th);
		const float p = c < 0.0f ? 1.0f / (1.0f + r.flat) : 1.0f;
		out[k] = Vector3(r.x + r.w * std::copysign(std::pow(std::fabs(s), p), s), cy + hh * std::copysign(std::pow(std::fabs(c), p), c), r.z);
	}
}

bool gs_edge_down(int e, int n) { return std::cos(2.0f * dp::PI * static_cast<float>(e + 1) / static_cast<float>(n)) < -0.6f; }

// Lofted shell through the rings (n <= 16 sides); colour per (segment, edge).
template <typename ColFn>
void gs_loft(MeshBuilder &mb, const GsRing *rings, int count, int n, ColFn col, bool cap_front, bool cap_back) {
	Vector3 a[16], b[16];
	for (int i = 0; i + 1 < count; ++i) {
		const GsRing &r0 = rings[i], &r1 = rings[i + 1];
		gs_ring(r0, n, a);
		gs_ring(r1, n, b);
		const Vector3 centre(0.5f * (r0.x + r1.x), 0.25f * (r0.y0 + r0.y1 + r1.y0 + r1.y1), 0.5f * (r0.z + r1.z));
		for (int e = 0; e < n; ++e) {
			const int f = (e + 1) % n;
			mb.quad(a[e], a[f], b[f], b[e], centre, col(i, e), Vector2());
		}
	}
	for (int end = 0; end < 2; ++end) {
		if ((end == 0 && !cap_front) || (end == 1 && !cap_back)) {
			continue;
		}
		const GsRing &r = rings[end == 0 ? 0 : count - 1];
		gs_ring(r, n, a);
		const Vector3 c(r.x, 0.5f * (r.y0 + r.y1), r.z);
		const Vector3 inside = c + Vector3(0, 0, end == 0 ? 1.0f : -1.0f);
		for (int e = 0; e < n; ++e) {
			mb.tri(c, a[e], a[(e + 1) % n], inside, col(end == 0 ? 0 : count - 2, e), Vector2());
		}
	}
}

// Round rod from a to b (radius r0 at a, r1 at b, n sides), both ends capped.
void gs_rod(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r0, float r1, int n, const Color &col) {
	const Vector3 d = (b - a).normalized();
	const Vector3 u = (std::fabs(d.y) < 0.9f ? d.cross(Vector3(0, 1, 0)) : d.cross(Vector3(1, 0, 0))).normalized();
	const Vector3 v = d.cross(u);
	const Vector3 mid = (a + b) * 0.5f;
	for (int k = 0; k < n; ++k) {
		const float t0 = 2.0f * dp::PI * static_cast<float>(k) / static_cast<float>(n), t1 = 2.0f * dp::PI * static_cast<float>(k + 1) / static_cast<float>(n);
		const Vector3 o0 = u * std::cos(t0) + v * std::sin(t0), o1 = u * std::cos(t1) + v * std::sin(t1);
		mb.quad(a + o0 * r0, a + o1 * r0, b + o1 * r1, b + o0 * r1, mid, col, Vector2());
		mb.tri(a, a + o0 * r0, a + o1 * r0, a + d * 0.01f, col, Vector2());
		mb.tri(b, b + o0 * r1, b + o1 * r1, b - d * 0.01f, col, Vector2());
	}
}

// Flying surface section: leading edge, chord (to the trailing edge) and thickness (to the upper or
// right side) vectors. Six points: LE, upper 25 % and 70 %, TE, lower 70 % and 25 %.
struct Foil {
	Vector3 le, chord, thick;
};

void foil_points(const Foil &f, bool cambered, Vector3 p[6]) {
	static const float FC[6] = { 0.0f, 0.25f, 0.7f, 1.0f, 0.7f, 0.25f };
	static const float FT_CAMBER[6] = { 0.0f, 0.62f, 0.36f, 0.03f, -0.14f, -0.38f };
	static const float FT_SYM[6] = { 0.0f, 0.5f, 0.3f, 0.0f, -0.3f, -0.5f };
	const float *ft = cambered ? FT_CAMBER : FT_SYM;
	for (int i = 0; i < 6; ++i) {
		p[i] = f.le + f.chord * FC[i] + f.thick * ft[i];
	}
}

// Surface through the sections, tip (last section) capped; colour per (segment, face): face 0-1 upper
// front, 2 upper control surface, 3 lower control surface, 4-5 lower front.
template <typename ColFn>
void foil_loft(MeshBuilder &mb, const Foil *s, int n, bool cambered, ColFn col) {
	Vector3 a[6], b[6];
	for (int i = 0; i + 1 < n; ++i) {
		foil_points(s[i], cambered, a);
		foil_points(s[i + 1], cambered, b);
		Vector3 centre;
		for (int k = 0; k < 6; ++k) {
			centre += a[k] + b[k];
		}
		centre /= 12.0f;
		for (int e = 0; e < 6; ++e) {
			const int f = (e + 1) % 6;
			mb.quad(a[e], a[f], b[f], b[e], centre, col(i, e), Vector2());
		}
	}
	foil_points(s[n - 1], cambered, a);
	Vector3 c;
	for (const Vector3 &p : a) {
		c += p;
	}
	c /= 6.0f;
	const Vector3 inward = (s[n - 2].le - s[n - 1].le).normalized() * 0.05f;
	for (int e = 0; e < 6; ++e) {
		mb.tri(c, a[e], a[(e + 1) % 6], c + inward, col(n - 2, e < 3 ? 0 : 5), Vector2());
	}
}

// Generic four-engine high-wing turboprop gunship (C-130 proportions at game scale: ~22 m span,
// ~17 m long), dark grey with a lighter belly, nose at -z, guns out of the left side (-x). Origin on
// the ground under the fuselage centre. ~2,300 triangles.
void build_gunship_body(MeshBuilder &mb) {
	const Color G = hex(0x3B3F43), GD = hex(0x2C2F32), GU = hex(0x4B5055), RAD = hex(0x26282B), CTRL = hex(0x34383C);
	auto panel = [&](const Color &c, int seg, int e, uint32_t salt) { return vary(c, salt + static_cast<uint32_t>(seg * 17 + e * 5), 0.035f); };
	// ---- Fuselage: blunt radome nose, cockpit, long parallel cabin, upswept rear with the ramp, tail cone.
	static const GsRing body[] = {
		{ 0.0f, -8.25f, 0.28f, 1.58f, 1.98f, 0.0f }, // radome tip
		{ 0.0f, -8.05f, 0.66f, 1.22f, 2.36f, 0.1f },
		{ 0.0f, -7.65f, 0.98f, 0.96f, 2.68f, 0.2f }, // radome joint
		{ 0.0f, -7.05f, 1.22f, 0.8f, 2.98f, 0.35f }, // windscreen
		{ 0.0f, -6.35f, 1.36f, 0.72f, 3.12f, 0.45f },
		{ 0.0f, -5.6f, 1.4f, 0.7f, 3.15f, 0.5f },
		{ 0.0f, -3.6f, 1.4f, 0.7f, 3.15f, 0.5f },
		{ 0.0f, -1.6f, 1.4f, 0.7f, 3.15f, 0.5f },
		{ 0.0f, 0.4f, 1.4f, 0.7f, 3.15f, 0.5f },
		{ 0.0f, 2.0f, 1.4f, 0.7f, 3.15f, 0.5f },
		{ 0.0f, 3.3f, 1.4f, 0.78f, 3.15f, 0.5f }, // ramp hinge, the rear sweeps up from here
		{ 0.0f, 5.0f, 1.18f, 1.55f, 3.2f, 0.45f },
		{ 0.0f, 6.7f, 0.8f, 2.35f, 3.3f, 0.35f },
		{ 0.0f, 8.0f, 0.42f, 2.85f, 3.38f, 0.2f },
		{ 0.0f, 8.6f, 0.16f, 3.05f, 3.32f, 0.0f }, // tail cone
	};
	constexpr int NB = static_cast<int>(sizeof(body) / sizeof(body[0]));
	static constexpr int RAMP = 10, FN = 12; // static: MSVC will not use a local constexpr inside a capture-less lambda
	gs_loft(mb, body, NB, FN, [&](int seg, int e) -> Color {
		if (seg <= 1) {
			return RAD;
		}
		// Window band: windscreen across the nose top, side windows wrapping round.
		if ((seg == 2 && (e >= 9 || e <= 1)) || (seg == 3 && (e == 9 || e == 1))) {
			return K_GLASS;
		}
		if (gs_edge_down(e, FN)) {
			return panel(GU, seg, e, seg >= RAMP ? 71u : 31u);
		}
		return panel(G, seg, e, 11u);
	}, true, true);
	// Cargo ramp outline under the upswept rear and the windscreen frame, slightly proud of the skin.
	{
		auto proud = [](const GsRing &r, int k) {
			Vector3 p[FN];
			gs_ring(r, FN, p);
			const Vector3 c(r.x, 0.5f * (r.y0 + r.y1), r.z);
			return c + (p[k] - c) * 1.015f;
		};
		for (int i = RAMP; i + 1 < NB - 1; ++i) {
			for (const int k : { 4, 7 }) {
				tube(mb, proud(body[i], k), proud(body[i + 1], k), 0.022f, K_DARK);
			}
		}
		for (int k = 4; k < 7; ++k) {
			tube(mb, proud(body[RAMP], k), proud(body[RAMP], k + 1), 0.022f, K_DARK);
		}
		for (const int k : { 0, 11, 9, 2 }) { // windscreen posts
			tube(mb, proud(body[2], k), proud(body[3], k), 0.02f, GD);
		}
		tube(mb, proud(body[3], 9), proud(body[4], 9), 0.02f, GD);
		tube(mb, proud(body[3], 2), proud(body[4], 2), 0.02f, GD);
	}
	// Sensor turret under the left side of the nose.
	{
		static const GsRing ball[] = {
			{ -0.85f, -6.55f, 0.08f, 0.62f, 0.78f, 0.0f },
			{ -0.85f, -6.42f, 0.24f, 0.46f, 0.92f, 0.0f },
			{ -0.85f, -6.12f, 0.24f, 0.46f, 0.92f, 0.0f },
			{ -0.85f, -5.98f, 0.08f, 0.62f, 0.78f, 0.0f },
		};
		gs_loft(mb, ball, 4, 8, [&](int seg, int e) -> Color { return seg == 0 && e >= 2 && e <= 4 ? K_GLASS : GD; }, true, true);
	}
	// Landing gear sponsons: long bulges low on both sides, main wheels in tandem underneath.
	for (int sd = -1; sd <= 1; sd += 2) {
		const float x = 1.28f * static_cast<float>(sd);
		const GsRing sp[] = {
			{ x, -2.2f, 0.25f, 0.7f, 1.3f, 0.3f },
			{ x, -1.6f, 0.56f, 0.46f, 1.58f, 0.6f },
			{ x, 1.8f, 0.56f, 0.46f, 1.58f, 0.6f },
			{ x, 2.6f, 0.25f, 0.72f, 1.3f, 0.3f },
		};
		gs_loft(mb, sp, 4, 10, [&](int seg, int e) -> Color { return gs_edge_down(e, 10) ? panel(GU, seg, e, 53u) : panel(G, seg, e, 59u); }, true, true);
		for (const float z : { -0.35f, 0.85f }) {
			const float wx = 1.52f * static_cast<float>(sd);
			gs_rod(mb, Vector3(wx - 0.17f, 0.42f, z), Vector3(wx + 0.17f, 0.42f, z), 0.42f, 0.42f, 8, K_DARK);
			gs_rod(mb, Vector3(wx + 0.17f * static_cast<float>(sd), 0.42f, z), Vector3(wx + 0.19f * static_cast<float>(sd), 0.42f, z), 0.2f, 0.2f, 6, K_STEEL);
		}
	}
	// Nose gear: strut and twin wheels.
	gs_rod(mb, Vector3(0, 0.3f, -6.72f), Vector3(0, 0.95f, -6.62f), 0.06f, 0.06f, 6, K_STEEL);
	for (int sd = -1; sd <= 1; sd += 2) {
		const float x = 0.16f * static_cast<float>(sd);
		gs_rod(mb, Vector3(x - 0.08f, 0.3f, -6.72f), Vector3(x + 0.08f, 0.3f, -6.72f), 0.3f, 0.3f, 8, K_DARK);
	}
	// ---- Wing-root fairing: the hump on the cabin roof the wing sits in.
	{
		static const GsRing hump[] = {
			{ 0.0f, -2.75f, 0.45f, 2.95f, 3.28f, 0.0f },
			{ 0.0f, -1.8f, 1.0f, 2.85f, 3.74f, 0.0f },
			{ 0.0f, 1.4f, 1.0f, 2.85f, 3.74f, 0.0f },
			{ 0.0f, 3.0f, 0.4f, 2.95f, 3.3f, 0.0f },
		};
		gs_loft(mb, hump, 4, 10, [&](int seg, int e) -> Color { return panel(G, seg, e, 97u); }, true, true);
	}
	// ---- High wing: constant chord centre section out past the inboard engines, tapered outer panels,
	// slight dihedral; flaps inboard and ailerons outboard in a slightly different tone.
	auto wing_y = [](float ax) { return 3.42f + std::max(0.0f, ax - 1.0f) * 0.026f; };
	for (int sd = -1; sd <= 1; sd += 2) {
		const float s = static_cast<float>(sd);
		const Foil w[] = {
			{ Vector3(0.0f, wing_y(0.0f), -1.45f), Vector3(0, 0, 2.6f), Vector3(0, 0.36f, 0) },
			{ Vector3(5.6f * s, wing_y(5.6f), -1.38f), Vector3(0, -0.01f, 2.5f), Vector3(0, 0.3f, 0) },
			{ Vector3(11.0f * s, wing_y(11.0f), -0.75f), Vector3(0, -0.02f, 1.2f), Vector3(0, 0.13f, 0) },
		};
		foil_loft(mb, w, 3, true, [&](int seg, int e) -> Color {
			if (e == 2 || e == 3) {
				return seg == 0 ? CTRL : vary(CTRL, 5u, 0.03f);
			}
			return e >= 4 ? panel(GU, seg, e, 113u) : panel(G, seg, e, 127u);
		});
	}
	// ---- Four engine nacelles under and ahead of the wing, with chin intakes, exhausts and spinners.
	for (int i = 0; i < 4; ++i) {
		const float x = GUNSHIP_PROP_X[i], wy = wing_y(std::fabs(x)) - 0.03f;
		const GsRing nac[] = {
			{ x, GUNSHIP_PROP_Z + 0.17f, 0.3f, 2.6f, 3.16f, 0.0f },
			{ x, -2.55f, 0.43f, 2.36f, 3.32f, 0.3f },
			{ x, -1.5f, 0.47f, 2.3f, wy, 0.4f },
			{ x, 0.9f, 0.41f, 2.45f, wy, 0.4f },
			{ x, 2.3f, 0.13f, 2.98f, wy - 0.12f, 0.0f },
		};
		gs_loft(mb, nac, 5, 8, [&](int seg, int e) -> Color {
			if (seg == 0) {
				return GD;
			}
			return gs_edge_down(e, 8) ? panel(GU, seg, e, 151u + static_cast<uint32_t>(i)) : panel(G, seg, e, 163u + static_cast<uint32_t>(i));
		}, true, true);
		abox(mb, Vector3(x - 0.17f, 2.3f, -2.72f), Vector3(x + 0.17f, 2.46f, -2.5f), K_DARK, true); // chin intake
		const float out = x < 0.0f ? -1.0f : 1.0f;
		gs_rod(mb, Vector3(x - 0.36f * out, 3.02f, -0.6f), Vector3(x - 0.44f * out, 2.98f, 0.55f), 0.09f, 0.1f, 6, K_DARK); // exhaust
		static const float SPIN[4][2] = { { 0.17f, 0.3f }, { 0.0f, 0.28f }, { -0.26f, 0.2f }, { -0.5f, 0.05f } }; // z offset, radius
		GsRing sp[4];
		for (int k = 0; k < 4; ++k) {
			sp[k] = { x, GUNSHIP_PROP_Z + SPIN[k][0], SPIN[k][1], GUNSHIP_PROP_Y - SPIN[k][1], GUNSHIP_PROP_Y + SPIN[k][1], 0.0f };
		}
		gs_loft(mb, sp, 4, 8, [&](int, int) -> Color { return K_STEEL; }, false, true);
	}
	// ---- Tail: tall fin with the rudder hinge line, dorsal fillet, tapered horizontal stabilisers with elevators.
	{
		const Foil fin[] = {
			{ Vector3(0, 3.15f, 4.4f), Vector3(0, 0, 4.2f), Vector3(0.3f, 0, 0) },
			{ Vector3(0, 5.3f, 6.15f), Vector3(0, 0, 2.62f), Vector3(0.2f, 0, 0) },
			{ Vector3(0, 7.35f, 7.3f), Vector3(0, 0, 1.55f), Vector3(0.1f, 0, 0) },
		};
		foil_loft(mb, fin, 3, false, [&](int seg, int e) -> Color { return e == 2 || e == 3 ? CTRL : panel(G, seg, e, 181u); });
		for (int sd = -1; sd <= 1; sd += 2) {
			for (int i = 0; i < 2; ++i) {
				const Vector3 a = fin[i].le + fin[i].chord * 0.7f + fin[i].thick * (0.31f * static_cast<float>(sd));
				const Vector3 b = fin[i + 1].le + fin[i + 1].chord * 0.7f + fin[i + 1].thick * (0.31f * static_cast<float>(sd));
				tube(mb, a, b, 0.018f, K_DARK);
			}
		}
		const Vector3 df[8] = { Vector3(-0.05f, 3.12f, 2.8f), Vector3(0.05f, 3.12f, 2.8f), Vector3(0.12f, 3.12f, 4.6f), Vector3(-0.12f, 3.12f, 4.6f),
			Vector3(-0.03f, 3.24f, 2.8f), Vector3(0.03f, 3.24f, 2.8f), Vector3(0.08f, 3.7f, 4.6f), Vector3(-0.08f, 3.7f, 4.6f) };
		mb.hex(df, G, Vector2(), true); // dorsal fillet
		for (int sd = -1; sd <= 1; sd += 2) {
			const float s = static_cast<float>(sd);
			const Foil st[] = {
				{ Vector3(0.0f, 3.3f, 6.45f), Vector3(0, 0, 2.05f), Vector3(0, 0.2f, 0) },
				{ Vector3(4.5f * s, 3.34f, 7.45f), Vector3(0, 0, 0.95f), Vector3(0, 0.08f, 0) },
			};
			foil_loft(mb, st, 2, false, [&](int seg, int e) -> Color {
				if (e == 2 || e == 3) {
					return CTRL;
				}
				return e >= 4 ? panel(GU, seg, e, 199u) : panel(G, seg, e, 211u);
			});
		}
	}
	// ---- Guns out of the left side: 25 mm Gatling forward of the wing, 40 mm Bofors and the big 105 mm
	// howitzer aft of it. Barrels end at GUNSHIP_MUZZLE, where the muzzle flash pops (fx_event).
	auto muzzle = [](int w) { return Vector3(GUNSHIP_MUZZLE[w][0], GUNSHIP_MUZZLE[w][1], GUNSHIP_MUZZLE[w][2]); };
	{
		const Vector3 m = muzzle(0), root(-1.32f, m.y + 0.1f, m.z), d = (m - root).normalized();
		abox(mb, Vector3(-1.5f, m.y - 0.2f, m.z - 0.28f), Vector3(-1.3f, m.y + 0.26f, m.z + 0.28f), GD, true); // gun port fairing
		for (int k = 0; k < 3; ++k) { // barrel cluster
			const float a = 2.0f * dp::PI * static_cast<float>(k) / 3.0f;
			const Vector3 o(0, std::cos(a) * 0.055f, std::sin(a) * 0.055f);
			gs_rod(mb, root + o, m + o, 0.025f, 0.025f, 4, K_DARK);
		}
		gs_rod(mb, root + d * 0.2f, root + d * 0.45f, 0.1f, 0.1f, 6, K_DARK); // breech housing
		gs_rod(mb, m - d * 0.18f, m - d * 0.1f, 0.09f, 0.09f, 6, K_DARK); // muzzle clamp
	}
	{
		const Vector3 m = muzzle(1), root(-1.34f, m.y + 0.15f, m.z), d = (m - root).normalized();
		abox(mb, Vector3(-1.48f, m.y - 0.22f, m.z - 0.3f), Vector3(-1.3f, m.y + 0.36f, m.z + 0.3f), GD, true);
		gs_rod(mb, root, m - d * 0.28f, 0.07f, 0.06f, 6, K_DARK);
		gs_rod(mb, m - d * 0.28f, m, 0.1f, 0.1f, 6, K_DARK); // flash hider
	}
	{
		const Vector3 m = muzzle(2), root(-1.3f, m.y + 0.2f, m.z), d = (m - root).normalized();
		const Vector3 mant[8] = { Vector3(-1.2f, m.y - 0.35f, m.z - 0.5f), Vector3(-1.2f, m.y - 0.35f, m.z + 0.5f), Vector3(-1.2f, m.y + 0.65f, m.z + 0.5f), Vector3(-1.2f, m.y + 0.65f, m.z - 0.5f),
			Vector3(-1.62f, m.y - 0.2f, m.z - 0.36f), Vector3(-1.62f, m.y - 0.2f, m.z + 0.36f), Vector3(-1.62f, m.y + 0.52f, m.z + 0.36f), Vector3(-1.62f, m.y + 0.52f, m.z - 0.36f) };
		mb.hex(mant, GD, Vector2(), true); // mantlet
		gs_rod(mb, root - d * 0.1f, m - d * 0.38f, 0.15f, 0.12f, 8, K_DARK);
		gs_rod(mb, m - d * 0.38f, m, 0.2f, 0.2f, 8, K_DARK); // muzzle brake
		gs_rod(mb, m - d * 0.26f, m - d * 0.12f, 0.215f, 0.215f, 8, K_STEEL);
	}
}

// Four paddle blades with a little twist, spun about z (the spinner is part of the body, so it stays
// when the blades give way to the blurred disc).
void build_prop_blades(MeshBuilder &mb) {
	const Vector3 Z(0, 0, 1);
	for (int i = 0; i < 4; ++i) {
		const float a = 0.5f * dp::PI * static_cast<float>(i);
		const Vector3 d(std::cos(a), std::sin(a), 0), s(-std::sin(a), std::cos(a), 0);
		auto sec = [&](float r, float chord, float pitch, float th, Vector3 *k) {
			const Vector3 cd = s * std::cos(pitch) + Z * std::sin(pitch), nd = Z * std::cos(pitch) - s * std::sin(pitch), c = d * r;
			k[0] = c - cd * (chord * 0.5f) - nd * th;
			k[1] = c + cd * (chord * 0.5f) - nd * th;
			k[2] = c + cd * (chord * 0.5f) + nd * th;
			k[3] = c - cd * (chord * 0.5f) + nd * th;
		};
		Vector3 k[8];
		sec(0.18f, 0.2f, 0.9f, 0.04f, k);
		sec(0.75f, 0.3f, 0.6f, 0.03f, k + 4);
		mb.hex(k, K_DARK, Vector2(), true);
		sec(0.75f, 0.3f, 0.6f, 0.03f, k);
		sec(1.62f, 0.17f, 0.3f, 0.015f, k + 4);
		mb.hex(k, K_DARK, Vector2(), true);
	}
}

} // namespace

void DPWorld::build_gunship() {
	GunshipVis &g = gunship_vis_;
	g = GunshipVis();
	g.root = memnew(Node3D);
	g.root->set_name("Gunship");
	content_->add_child(g.root);
	{
		MeshBuilder mb;
		build_gunship_body(mb);
		add_built(g.root, mb, m_model_);
	}
	MeshBuilder blades;
	build_prop_blades(blades);
	const Ref<ArrayMesh> blade_mesh = blades.build(m_model_);
	if (rotor_shader_.is_valid()) {
		g.disc_mat.instantiate();
		g.disc_mat->set_shader(rotor_shader_);
		g.disc_mat->set_shader_parameter("blades", 4.0f);
		g.disc_mat->set_shader_parameter("hub", 0.12f);
		g.disc_mat->set_render_priority(7);
	}
	Ref<PlaneMesh> pm;
	pm.instantiate();
	pm->set_size(Vector2(3.4f, 3.4f));
	pm->set_orientation(PlaneMesh::FACE_Z);
	if (g.disc_mat.is_valid()) {
		pm->set_material(g.disc_mat);
	}
	for (int i = 0; i < 4; ++i) {
		const Vector3 at(GUNSHIP_PROP_X[i], GUNSHIP_PROP_Y, GUNSHIP_PROP_Z);
		g.prop[i] = memnew(Node3D);
		g.prop[i]->set_position(at);
		g.root->add_child(g.prop[i]);
		add_mesh(g.prop[i], blade_mesh, Vector3());
		if (g.disc_mat.is_valid()) {
			g.disc[i] = add_mesh(g.root, pm, at + Vector3(0, 0, -0.1f));
			g.disc[i]->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			g.disc[i]->set_custom_aabb(AABB(Vector3(-1.7f, -1.7f, -0.5f), Vector3(3.4f, 3.4f, 1.0f)));
			g.disc[i]->set_visible(false);
		}
	}
	g.root->set_visible(false);
	const Ref<BoxMesh> streak = box(Vector3(0.14f, 0.14f, 1.0f), m_shell_streak_);
	for (MeshInstance3D *&m : g.streak) {
		m = add_mesh(content_, streak, Vector3());
		m->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		m->set_visible(false);
	}
}

void DPWorld::update_gunship_visual(float real_dt) {
	GunshipVis &v = gunship_vis_;
	if (!v.root) {
		return;
	}
	const int si = game_.gunship_strip();
	const dp::Gunship *g = si >= 0 ? &game_.gunship_of(si) : nullptr;
	const bool show = g != nullptr;
	if (v.root->is_visible() != show) {
		v.root->set_visible(show);
	}
	if (show) {
		const float sim = real_dt * static_cast<float>(time_scale_);
		// Strip surface is drawn 0.06 m above the ground; the climb-out pitches the nose up a little.
		const Vector3 pos(g->x, ground(g->x, g->y) + g->alt + 0.06f, g->y);
		const float pitch = g->mode == dp::HeliMode::Outbound && g->alt > 0.0f && g->alt < dp::GUNSHIP_ALT - 1.0f ? 0.12f : 0.0f;
		const Basis bas = Basis(Vector3(0, 1, 0), g->yaw) * Basis(Vector3(1, 0, 0), pitch) * Basis(Vector3(0, 0, 1), g->bank);
		v.root->set_transform(Transform3D(bas, pos));
		// Engines: off on the apron, running otherwise; blades while slow, a soft disc at speed.
		const bool running = g->flying();
		v.rpm += ((running ? 1.0f : 0.0f) - v.rpm) * std::min(1.0f, sim * (running ? 0.8f : 0.3f));
		const float omega = 60.0f * v.rpm;
		v.spin = std::fmod(v.spin + sim * omega, 2.0f * dp::PI);
		v.ghost = std::fmod(v.ghost + real_dt * 1.7f, 2.0f * dp::PI);
		const bool blades = v.disc_mat.is_null() || (v.rpm < 0.3f && omega * std::max(sim, 1.0f / 60.0f) < 0.5f);
		if (blades != v.blades_shown) {
			v.blades_shown = blades;
			for (int i = 0; i < 4; ++i) {
				v.prop[i]->set_visible(blades);
				if (v.disc[i]) {
					v.disc[i]->set_visible(!blades);
				}
			}
		}
		if (blades) {
			for (int i = 0; i < 4; ++i) {
				v.prop[i]->set_rotation(Vector3(0, 0, v.spin + 0.4f * static_cast<float>(i)));
			}
		} else if (v.disc_mat.is_valid()) {
			v.disc_mat->set_shader_parameter(sn_spin_, v.ghost);
			const float strength = std::clamp(v.rpm, 0.2f, 1.0f);
			if (std::fabs(strength - v.sent_strength) > 0.01f) {
				v.sent_strength = strength;
				v.disc_mat->set_shader_parameter(sn_strength_, strength);
			}
		}
	}
	// Shells in the air: a streak from where it was fired to where it lands.
	const std::vector<dp::GunshipShell> &shells = game_.gunship_shells();
	const size_t n = std::min(shells.size(), static_cast<size_t>(12));
	for (size_t i = 0; i < 12; ++i) {
		MeshInstance3D *m = v.streak[i];
		if (i >= n) {
			if (m->is_visible()) {
				m->set_visible(false);
			}
			continue;
		}
		const dp::GunshipShell &sh = shells[shells.size() - 1 - i]; // newest first
		const Vector3 from(sh.ox, ground(sh.ox, sh.oy) + sh.oz, sh.oy), to(sh.x, ground(sh.x, sh.y), sh.y);
		const float u = std::clamp(1.0f - sh.t / std::max(0.01f, sh.flight), 0.0f, 1.0f);
		const Vector3 span = to - from;
		const float len = span.length();
		if (len < 1.0f) {
			m->set_visible(false);
			continue;
		}
		const Vector3 dir = span / len;
		const float streak = sh.weapon == 2 ? 14.0f : (sh.weapon == 1 ? 9.0f : 6.0f);
		const float thick = sh.weapon == 2 ? 2.2f : (sh.weapon == 1 ? 1.4f : 0.8f);
		const Vector3 head = from + span * u;
		const Vector3 up = std::fabs(dir.y) > 0.95f ? Vector3(1, 0, 0) : Vector3(0, 1, 0);
		Basis b = Basis::looking_at(dir, up);
		b.scale_local(Vector3(thick, thick, streak));
		m->set_transform(Transform3D(b, head - dir * (streak * 0.5f)));
		if (!m->is_visible()) {
			m->set_visible(true);
		}
	}
}

} // namespace godot
