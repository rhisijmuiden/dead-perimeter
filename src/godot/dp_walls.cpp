// Wall meshes per tier (step 3b): built from boxes and prisms in code, flat shaded, one merged
// mesh per half-link / node so a whole wall tier is three MultiMesh draws. See dp_walls.h.
//
// Vertex colour = base colour; vertex alpha = how much the part takes the damage tint (1 for the
// wall body, 0 for wire, hardware); UV = (metallic, roughness) on solid parts, metres on the
// patterned parts (chain-link, razor coil, barrier bars), which the shader cuts out procedurally;
// UV2 = (corner-mitre role, material id + break height), see WALL_SHADER.
#include "dp_walls.h"

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace godot {
namespace walls {

namespace {

constexpr float PI_F = 3.14159265f;

Color hx(uint32_t rgb) {
	return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f);
}

float jit(uint32_t h) { // deterministic 0..1
	h ^= h >> 16;
	h *= 0x7feb352dU;
	h ^= h >> 15;
	h *= 0x846ca68bU;
	h ^= h >> 16;
	return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

// Shared wall shader.
//
// Surface detail is procedural (no textures beyond the shared 512 px noise tile of dp_look.cpp):
// every solid vertex carries a material id in UV2.y (see Mat), and the fragment shader adds wood
// grain, concrete pores / mottle / rain streaks / panel seams, paint and rust on steel, zinc
// spangle, fabric weave, plus ground grime, moss and a cheap height / underside AO. Damage
// (INSTANCE_CUSTOM.x) tints towards Flare a little and adds per material wear: cracks and spalls
// on concrete, splinters on wood, dents, scrapes and rust on steel, soot everywhere; at 50 % and
// 25 % HP left the cell's wall also leans outward (pivoting at the cell edge, so neighbours stay
// joined), and wooden stakes / logs marked with a break height (UV2.y, Mat) snap off one by one.
// `detail` = 0 (Low preset) keeps only the AO, grime and damage tint.
const char *WALL_SHADER = R"(
shader_type spatial;
render_mode %CULL%;
uniform int pattern = 0; // 0 solid, 1 chain-link diamonds, 2 concertina razor coil, 3 barrier bars
uniform float pat_metal = 0.6;
uniform float pat_rough = 0.45;
uniform vec3 damage_col = vec3(0.949, 0.4, 0.302);
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform float detail = 1.0;
varying float v_dmg;
varying float v_seed;
varying vec3 v_wpos;
varying vec3 v_wn;
varying vec3 v_lpos;
varying float v_edge;
varying flat float v_mat;

float h31(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}
float bayer4(vec2 fc) {
	const float B[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
	ivec2 p = ivec2(mod(fc, 4.0));
	return (B[p.y * 4 + p.x] + 0.5) / 16.0;
}

void vertex() {
	v_dmg = INSTANCE_CUSTOM.x;
	v_seed = INSTANCE_CUSTOM.y;
	float ez = INSTANCE_CUSTOM.z;
	float bz = ez > 0.0 ? 1.0 : (ez < 0.0 ? -1.0 : 0.0); // local Z end at the cell edge, 0 = node
	float d = max(abs(ez), 0.01); // centre-to-edge distance
	// Material id and break height (walls::Mat): UV2.y = mat + 16 * round(break_height * 50).
	float q = floor(UV2.y / 16.0 + 0.001);
	v_mat = UV2.y - q * 16.0;
	float brk = q / 50.0;
	// Corner mitres (see walls::build): walkway parts (UV2.x = 1) end on the line
	// along = k * across through the corner; posts (UV2.x = 2) slide out of the other link's
	// walkway, or drop out (all vertices on one point) when there is no room left in this link.
	if (bz != 0.0 && UV2.x > 0.5) {
		float code = INSTANCE_CUSTOM.w;
		float hi = floor((code + 0.5) / 81.0); // walls::encode_mitre
		float kc = (floor(code + 0.5) - hi * 81.0 - 40.0) / 16.0;
		float kn = hi / 4.0;
		float x = VERTEX.x;
		float along = VERTEX.z * bz + d * 0.5; // metres from the cell centre towards the edge
		float far_end = min(d + 0.01, 2.0 * d - kn * x);
		if (UV2.x < 1.5) {
			float a = along < d * 0.5 ? along + kc * x : along;
			VERTEX.z = (min(a, far_end) - d * 0.5) * bz;
		} else if (kc * x > far_end) {
			VERTEX = vec3(0.0, -20.0, 0.0);
		} else {
			VERTEX.z = (clamp(along, kc * x, far_end) - d * 0.5) * bz;
		}
	}
	// Snapped stakes / logs: below half HP more and more of them break off at a random height
	// with a slanted cut (the whole piece above the cut folds down onto it, the cone tip
	// becomes the cap). The hash is per piece: its break height is jittered per log.
	if (brk > 0.0 && v_dmg > 0.35) {
		float h = fract(sin(brk * 91.7 + v_seed * 47.3) * 43758.547);
		if (h < (v_dmg - 0.3) * 1.6) {
			float cut = brk - 0.15 - 0.9 * fract(h * 13.7);
			float slant = (fract(h * 7.31) - 0.5) * 1.2;
			VERTEX.y = min(VERTEX.y, cut + slant * (VERTEX.x + VERTEX.z));
		}
	}
	// Chain-link (tier 3) damage: the mesh, its rails and the coil sag between the posts (most
	// mid-span, at the cell edge) and bulge; the posts (mat 7 on nodes) bend over.
	if ((pattern == 1 || pattern == 2 || v_mat > 6.5) && v_dmg > 0.3) {
		float k = smoothstep(0.3, 0.85, v_dmg) * (0.65 + 0.7 * v_seed);
		if (bz != 0.0) {
			float along = VERTEX.z * bz + d * 0.5;
			float mid = sin(1.5708 * clamp(along / d, 0.0, 1.0));
			float hy = clamp(VERTEX.y / 2.2, 0.0, 1.0);
			VERTEX.y -= 0.55 * k * mid * hy;
			VERTEX.x -= 0.22 * k * (1.0 - mid) * hy * hy * 0.91; // follows the bent post
			VERTEX.x += 0.22 * k * mid * sin(3.1416 * hy) * (v_seed > 0.5 ? 1.0 : -1.0);
		} else if (v_mat > 6.5) {
			float hy = max(VERTEX.y, 0.0) / 2.3;
			VERTEX.x -= 0.22 * k * hy * hy;
			VERTEX.y -= 0.06 * k * hy * hy;
		}
	}
	v_lpos = VERTEX;
	v_edge = bz == 0.0 ? 9.0 : d * 0.5 - VERTEX.z * bz; // metres from the cell edge (panel seams)
	float w = bz == 0.0 ? 1.0 : clamp(0.5 - VERTEX.z * bz / d, 0.0, 1.0);
	float lean = (step(0.5, v_dmg) * 0.03 + step(0.75, v_dmg) * 0.045) * (0.7 + 0.6 * v_seed);
	VERTEX.x -= lean * w * max(VERTEX.y, 0.0);
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wn = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

// Dominant-axis planar projection of the world position (cheaper than a 3-way blend; the
// switch is hidden on box faces, which are flat).
vec2 tri_uv(vec3 p, vec3 n) {
	vec3 a = abs(n);
	if (a.y > a.x && a.y > a.z) {
		return p.xz;
	}
	return a.x > a.z ? p.zy : p.xy;
}

// Bends the (view space) normal by a world-space offset in the surface plane.
vec3 bump(vec3 nrm_view, vec3 wn, vec2 d, float k, mat4 view) {
	vec3 t = abs(wn.y) < 0.9 ? normalize(cross(wn, vec3(0.0, 1.0, 0.0))) : vec3(1.0, 0.0, 0.0);
	vec3 b = cross(wn, t);
	vec3 o = (t * d.x + b * d.y) * k;
	return normalize(nrm_view + (view * vec4(o, 0.0)).xyz);
}

void fragment() {
	// Vertex colours are authored in sRGB like the StandardMaterial albedos of other buildings.
	vec3 base = pow(COLOR.rgb, vec3(2.2));
	float tw = COLOR.a;
	float metal = UV.x;
	float rough = UV.y;
	int mat = int(v_mat + 0.5);
	vec3 wn = normalize(v_wn);
	float hb = v_lpos.y; // height above the ground line (the mesh origin follows the terrain)
	if (pattern > 0) {
		// Wire is round: light it like an up-facing surface (tilted to the viewer's side) so the
		// mesh and coil stay bright from either side of the fence instead of going black when
		// the sun is behind them.
		vec3 nf = FRONT_FACING ? NORMAL : -NORMAL;
		vec3 up_v = normalize((VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz);
		NORMAL = normalize(nf * 0.45 + up_v);
	}
	if (pattern == 1) {
		vec2 g = vec2(UV.x + UV.y, UV.x - UV.y) * 9.0;
		vec2 f = abs(fract(g) - 0.5);
		float dist = 0.5 - max(f.x, f.y);
		float fw = max(max(fwidth(g.x), fwidth(g.y)), 1e-4); // 0 on flat derivatives: keep the edges apart
		// Galvanised wire a touch thicker than life and a denser far-off average so the mesh
		// still reads against grass by day; a grazing sheen picks out the diamonds.
		float cov = 1.0 - smoothstep(0.085 - fw * 0.5, 0.085 + fw * 0.5, dist);
		cov = mix(cov, 0.52, clamp(fw * 1.6 - 0.45, 0.0, 1.0));
		// Damage tears holes into the mesh (ragged noise blobs that grow with damage), the wire
		// around them frayed and dark.
		float tear = smoothstep(0.3, 0.85, v_dmg);
		float fray = 0.0;
		if (tear > 0.0) {
			float hn = texture(noise_tex, UV * 0.21 + v_seed * 5.1).r + 0.22 * (texture(noise_tex, UV * 1.9 + 0.3).g - 0.5);
			float edge = 0.86 - 0.3 * tear;
			cov *= 1.0 - step(edge, hn);
			fray = smoothstep(edge - 0.08, edge, hn);
		}
		if (cov < bayer4(FRAGCOORD.xy)) {
			discard;
		}
		metal = mix(pat_metal, 0.2, fray);
		rough = mix(pat_rough, 0.9, fray);
		RIM = 0.45 * (1.0 - fray);
		RIM_TINT = 0.55;
		base *= 1.0 - 0.6 * fray - 0.25 * tear;
	} else if (pattern == 2) {
		float a = UV.x + UV.y * 3.2;
		float b = UV.x - UV.y * 3.2 + 0.5;
		float da = 0.5 - abs(fract(a) - 0.5);
		float db = 0.5 - abs(fract(b) - 0.5);
		float dist = min(da, db);
		float fw = max(max(fwidth(a), fwidth(b)), 1e-4);
		float barb = 0.035 * step(0.82, fract(UV.y * 11.0 + UV.x * 3.0));
		float wire = 0.045 + barb;
		float cov = 1.0 - smoothstep(wire - fw * 0.5, wire + fw * 0.5, dist);
		cov = mix(cov, 0.4, clamp(fw * 2.0 - 0.5, 0.0, 1.0));
		if (cov < bayer4(FRAGCOORD.xy)) {
			discard;
		}
		metal = pat_metal;
		rough = pat_rough;
	} else if (pattern == 3) {
		// Crowd barrier infill: vertical round bars every 11 cm (UV in metres along / up).
		float u = UV.x / 0.11;
		float dist = abs(fract(u) - 0.5) * 0.11;
		float fw = max(fwidth(u) * 0.11, 1e-4);
		float cov = 1.0 - smoothstep(0.012 - fw * 0.5, 0.012 + fw * 0.5, dist);
		cov = mix(cov, 0.24, clamp(fw * 14.0 - 0.5, 0.0, 1.0));
		if (cov < bayer4(FRAGCOORD.xy)) {
			discard;
		}
		metal = pat_metal;
		rough = pat_rough;
		RIM = 0.3;
		RIM_TINT = 0.5;
		mat = 5;
	}
	vec3 c = base;
	vec2 tp = tri_uv(v_wpos, wn);
	float big = texture(noise_tex, tp * 0.11 + v_seed * 3.7).r;
	float side = 1.0 - abs(wn.y);
	// Ground grime and damp band (all materials): darker, a bit browner up to ~0.3-0.8 m.
	float low = 1.0 - smoothstep(-0.1, 0.3 + 0.55 * big, hb);
	c *= mix(vec3(1.0), vec3(0.62, 0.56, 0.47), low * 0.85);
	// Cheap AO: towards the ground and on faces looking down (walkway undersides, beam bottoms).
	float ao = mix(0.62, 1.0, smoothstep(-0.25, 0.85, hb)) * (wn.y < -0.5 ? 0.62 : 1.0);
	vec2 bd = vec2(0.0);
	float bk = 0.0;
	if (detail > 0.5 && pattern != 1 && pattern != 2) {
		if (mat == 1 || mat == 2) {
			// Wood: grain along the piece (mat 1 vertical stakes / logs, 2 boards along the link).
			vec3 lp = v_lpos + v_seed * 5.3;
			vec2 g = mat == 1 ? vec2(lp.x * 0.7 + lp.z, lp.y) : vec2(lp.x + lp.y * 0.7, lp.z);
			vec4 gr = texture(noise_tex, vec2(g.x * 1.6, g.y * 0.09));
			float fine = texture(noise_tex, vec2(g.x * 5.0, g.y * 0.3)).g;
			c *= 0.7 + 0.42 * gr.r + 0.18 * (fine - 0.5);
			float knot = smoothstep(0.88, 0.94, texture(noise_tex, vec2(g.x * 2.6, g.y * 1.1) + 0.37).r);
			c *= 1.0 - 0.35 * knot;
			// Old timber greys out where sun and rain hit it (tops most), stays browner below.
			float lum = dot(c, vec3(0.3, 0.55, 0.15));
			c = mix(c, vec3(lum) * vec3(1.02, 0.97, 0.9) * 1.1, 0.1 + 0.25 * max(wn.y, 0.0));
			// Rot and moss low down.
			float moss = (1.0 - smoothstep(0.0, 0.45 + 0.6 * big, hb)) * smoothstep(0.4, 0.62, fine);
			c = mix(c, vec3(0.045, 0.06, 0.025), moss * 0.55);
			bd = (gr.ba * 2.0 - 1.0) * vec2(1.0, 0.2) + vec2(fine - 0.5, 0.0) * 0.8;
			bk = 0.32;
			rough = max(rough, 0.86);
		} else if (mat == 3) {
			// Painted steel: paint mottle, rust blooming from low down, edges and damage, with
			// rust runs down the faces.
			float med = texture(noise_tex, tp * 0.9 + 0.21).g;
			float run = texture(noise_tex, vec2((v_wpos.x + v_wpos.z) * 2.3, v_wpos.y * 0.09)).r;
			float r = big * 0.55 + med * 0.5 + low * 0.38 + v_dmg * 0.35 + smoothstep(0.62, 0.85, run) * side * 0.25;
			float rm = smoothstep(0.66, 0.84, r);
			vec3 rust = mix(vec3(0.12, 0.06, 0.03), vec3(0.24, 0.12, 0.06), med);
			c *= 0.88 + 0.22 * med;
			c = mix(c, rust, rm);
			// Chipped paint: little grey primer spots.
			float chip = smoothstep(0.8, 0.86, texture(noise_tex, tp * 3.1 + 0.5).r);
			c = mix(c, vec3(0.2, 0.21, 0.2), chip * (1.0 - rm) * 0.6);
			metal = mix(metal, 0.05, rm);
			rough = mix(rough, 0.95, rm);
			bd = vec2(med - 0.5, big - 0.5) * rm;
			bk = 0.6;
		} else if (mat == 4) {
			// Concrete: mottle, aggregate pores, rain streaks from the top, moss in the damp band,
			// a dark groove where two panels meet at the cell edge.
			vec4 pr = texture(noise_tex, tp * 0.85 + 0.13);
			float speck = texture(noise_tex, tp * 3.3).r;
			c *= 0.82 + 0.34 * big + 0.14 * (pr.g - 0.5);
			c *= 1.0 - 0.3 * smoothstep(0.74, 0.9, speck);
			float run = texture(noise_tex, vec2((v_wpos.x + v_wpos.z) * 0.85, v_wpos.y * 0.035)).g;
			float streak = smoothstep(0.52, 0.8, run) * side * smoothstep(0.2, 2.2, hb);
			c *= 1.0 - 0.26 * streak;
			float moss = low * smoothstep(0.45, 0.66, pr.g);
			c = mix(c, vec3(0.05, 0.065, 0.028), moss * 0.6);
			float seam = (1.0 - smoothstep(0.012, 0.03, v_edge)) * side;
			c *= 1.0 - 0.6 * seam;
			ao *= 1.0 - 0.3 * seam;
			bd = pr.ba * 2.0 - 1.0;
			bk = 0.16;
		} else if (mat == 5 || mat == 7) {
			// Galvanised steel: zinc spangle, dull grey where weathered, a few white-rust spots.
			float sp = texture(noise_tex, tp * 2.4 + 0.71).g;
			c *= 0.84 + 0.3 * sp;
			c = mix(c, vec3(dot(c, vec3(0.33))), 0.3);
			float wr = smoothstep(0.78, 0.9, texture(noise_tex, tp * 1.3 + 0.3).r);
			c = mix(c, vec3(0.42, 0.41, 0.38), wr * 0.5);
			rough = mix(rough, 0.75, big * 0.6);
		} else if (mat == 8) {
			// Old rust runs / hazard-ish paint: dull and patchy, broken up by chips where the plate
			// paint shows through, fading out along the run.
			float n1 = texture(noise_tex, vec2((v_lpos.z + v_lpos.x) * 5.0, v_lpos.y * 0.7) + v_seed * 2.3).r;
			float n2 = texture(noise_tex, tp * 2.7 + 0.17).g;
			c = mix(c, vec3(dot(c, vec3(0.3, 0.59, 0.11))), 0.4) * (0.55 + 0.55 * n1);
			c = mix(c, vec3(0.15, 0.17, 0.18), smoothstep(0.56, 0.68, n2) * 0.85);
			rough = 0.95;
		} else if (mat == 6) {
			// Sandbag / canvas: weave and dirt.
			float wv = texture(noise_tex, tp * 4.0).g;
			c *= 0.82 + 0.3 * wv + 0.2 * (big - 0.5);
			bd = vec2(wv - 0.5, big - 0.5);
			bk = 0.25;
			rough = 1.0;
		}
	}
	// Damage wear.
	c = mix(c, damage_col * 0.5, v_dmg * tw * 0.16);
	float st = step(0.25, v_dmg) + step(0.5, v_dmg) + step(0.75, v_dmg);
	if (st > 0.0 && tw > 0.5) {
		vec4 dn = texture(noise_tex, tp * 0.33 + v_seed * 7.1);
		float pch = smoothstep(0.8 - 0.05 * st, 0.86 - 0.05 * st, dn.g);
		if (mat == 4) {
			// Cracks (thin dark lines along noise ridges) and spalled patches with exposed
			// aggregate; at heavy damage rust stains from the rebar.
			// Line width in pixels from the noise's screen gradient: thin crisp cracks at any zoom.
			float cn = texture(noise_tex, tp * 0.45 + v_seed * 3.1).r;
			float cr = 1.0 - smoothstep(0.6, 1.6, abs(cn - 0.5) / max(fwidth(cn), 1e-4));
			cr *= smoothstep(0.74 - 0.06 * st, 0.86 - 0.06 * st, texture(noise_tex, tp * 0.12 + 0.6).g);
			c = mix(c, vec3(0.03), cr * 0.7);
			// Spalls: fewer and closer to the concrete tone than on the other materials.
			pch = smoothstep(0.81 - 0.025 * st, 0.86 - 0.025 * st, dn.g);
			c = mix(c, c * 0.55 + vec3(0.12, 0.115, 0.1) * (0.7 + 0.5 * dn.a), pch * 0.75);
			c = mix(c, vec3(0.2, 0.08, 0.03), pch * step(2.5, st) * smoothstep(0.6, 0.8, dn.b) * 0.7);
			bd += (dn.ba * 2.0 - 1.0) * pch * 2.0;
			bk = max(bk, 0.4 * pch);
		} else if (mat == 1 || mat == 2) {
			// Splinters: fresh pale wood torn out along the grain, charred spots.
			vec3 lp = v_lpos;
			float sp = texture(noise_tex, vec2((mat == 1 ? lp.x + lp.z : lp.y) * 2.4, (mat == 1 ? lp.y : lp.z) * 0.25) + v_seed).r;
			float spl = smoothstep(0.78 - 0.07 * st, 0.82 - 0.07 * st, sp);
			// Torn-out splinters: pale raw wood, darker in the gouge.
			c = mix(c, mix(vec3(0.62, 0.45, 0.26), vec3(0.2, 0.13, 0.07), smoothstep(0.9, 1.0, sp)), spl);
			// Char: big soot-black burns with brown scorched rims, from half damage on.
			float chn = texture(noise_tex, tp * 0.06 + v_seed * 4.3).b + 0.12 * (dn.r - 0.5);
			float ch_t = 0.8 - 0.05 * st;
			float charr = smoothstep(ch_t, ch_t + 0.05, chn) * step(1.5, st);
			float scorch = smoothstep(ch_t - 0.08, ch_t, chn) * step(1.5, st);
			c = mix(c, c * vec3(0.45, 0.3, 0.2), scorch * 0.8);
			c = mix(c, vec3(0.018, 0.016, 0.014), max(charr * 0.85, pch * 0.5));
			rough = mix(rough, 1.0, charr);
			bd += vec2(sp - 0.5, 0.0) * spl * 4.0;
			bk = max(bk, 0.5);
		} else if (mat == 3 || mat == 5) {
			// Dents (bent normals), scraped bare steel, more rust.
			bd += (dn.ba * 2.0 - 1.0) * 1.8 * st;
			bk = max(bk, 0.35);
			float scr = smoothstep(0.82 - 0.05 * st, 0.86 - 0.05 * st, texture(noise_tex, vec2(tp.x * 3.0, tp.y * 0.5) + 0.4).r);
			c = mix(c, vec3(0.32, 0.33, 0.33), scr);
			metal = mix(metal, 0.85, scr);
			rough = mix(rough, 0.35, scr);
			c = mix(c, vec3(0.03, 0.028, 0.025), pch * 0.6);
		} else {
			c = mix(c, vec3(0.03, 0.028, 0.025), pch * 0.75);
		}
	}
	if (bk > 0.0) {
		NORMAL = bump(NORMAL, wn, bd, bk, VIEW_MATRIX);
	}
	ALBEDO = c * mix(1.0, ao, 0.55);
	AO = ao;
	METALLIC = metal;
	ROUGHNESS = rough;
}
)";

Ref<ShaderMaterial> wall_mat(bool cull_off, int pattern, const Ref<Texture2D> &noise, float metal = 0.6f, float rough = 0.45f) {
	String code = String(WALL_SHADER).replace("%CULL%", cull_off ? "cull_disabled" : "cull_back");
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(code);
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	m->set_shader_parameter("pattern", pattern);
	m->set_shader_parameter("pat_metal", metal);
	m->set_shader_parameter("pat_rough", rough);
	m->set_shader_parameter("noise_tex", noise);
	return m;
}

enum Surface { SOLID = 0, CHAIN = 1, COIL = 2, BARS = 3, SURFACES = 4 };

// Surface material ids for the wall shader (UV2.y, see WALL_SHADER).
// GALV_BENT: galvanised parts that sag / bend with damage (tier 3); RUST_RUN: dull, chipped rust
// streaks (tier 5).
enum Mat { PLAIN = 0, WOOD_V = 1, WOOD_L = 2, PAINT = 3, CONCRETE = 4, GALV = 5, FABRIC = 6, GALV_BENT = 7, RUST_RUN = 8 };

// Flat-shaded triangle soup, up to four surfaces (solid, chain-link, coil, barrier bars).
struct WB {
	struct Surf {
		PackedVector3Array v, n;
		PackedColorArray c;
		PackedVector2Array uv, uv2;
	} s[SURFACES];
	// Corner-mitre role of the parts being added (UV2.x, see walls::build): 0 rigid, 1 walkway /
	// railing run (ends cut on the mitre), 2 post (slides along the link or drops out).
	float flag = 0.0f;
	// Current part attributes for the solid surface.
	Color col = Color(1, 1, 1);
	float tint = 1.0f, metal = 0.0f, rough = 0.9f;
	int mat = PLAIN;
	float brk = 0.0f; // break height of the current stake / log (0 = never snaps), see WALL_SHADER
	float zs = 1.0f; // -1 mirrors everything added in Z (walkway end caps for either side)

	void set(uint32_t rgb, float t, float m = 0.0f, float r = 0.9f, int mt = PLAIN) {
		col = hx(rgb);
		tint = t;
		metal = m;
		rough = r;
		mat = mt;
		brk = 0.0f;
	}
	void set(const Color &c, float t, float m = 0.0f, float r = 0.9f, int mt = PLAIN) {
		col = c;
		tint = t;
		metal = m;
		rough = r;
		mat = mt;
		brk = 0.0f;
	}
	float code() const { return static_cast<float>(mat) + 16.0f * std::round(std::max(brk, 0.0f) * 50.0f); }
	// Triangle facing away from `inside` (Godot front faces are clockwise).
	void tri(const Vector3 &a_in, const Vector3 &b_in, const Vector3 &c_in, const Vector3 &inside_in) {
		const Vector3 m(1.0f, 1.0f, zs);
		const Vector3 a = a_in * m, b = b_in * m, c = c_in * m, inside = inside_in * m;
		Vector3 nn = (b - a).cross(c - a);
		if (nn.length_squared() < 1e-12f) {
			return;
		}
		nn = nn.normalized();
		Vector3 p1 = b, p2 = c;
		if (nn.dot((a + b + c) / 3.0f - inside) > 0.0f) {
			std::swap(p1, p2);
		} else {
			nn = -nn;
		}
		Surf &o = s[SOLID];
		const Color cc(col.r, col.g, col.b, tint);
		const Vector3 ps[3] = { a, p1, p2 };
		const float cd = code();
		for (const Vector3 &p : ps) {
			o.v.push_back(p);
			o.n.push_back(nn);
			o.c.push_back(cc);
			o.uv.push_back(Vector2(metal, rough));
			o.uv2.push_back(Vector2(flag, cd));
		}
	}
	void quad(const Vector3 &a, const Vector3 &b, const Vector3 &c, const Vector3 &d, const Vector3 &inside) {
		tri(a, b, c, inside);
		tri(a, c, d, inside);
	}
	// Hexahedron: bottom 4 corners then top 4, same winding.
	void hexa(const Vector3 k[8], bool bottom = false) {
		Vector3 ctr;
		for (int i = 0; i < 8; ++i) {
			ctr += k[i];
		}
		ctr /= 8.0f;
		for (int i = 0; i < 4; ++i) {
			const int j = (i + 1) % 4;
			quad(k[i], k[j], k[j + 4], k[i + 4], ctr);
		}
		quad(k[4], k[5], k[6], k[7], ctr);
		if (bottom) {
			quad(k[0], k[1], k[2], k[3], ctr);
		}
	}
	// Axis-aligned box from min to max corner. Mitred walkway parts are cut into strips where the
	// mitre line meets a link end (x = 1 m, 1.414 m): the shader moves vertices only, so a strip
	// spanning that kink would leave a wedge-shaped gap at the corner.
	void box(const Vector3 &lo, const Vector3 &hi, bool bottom = false) {
		if (flag == 1.0f) {
			for (float cut : { 1.0f, 1.414f }) {
				if (lo.x < cut - 0.03f && hi.x > cut + 0.03f) {
					box(lo, Vector3(cut, hi.y, hi.z), bottom);
					box(Vector3(cut, lo.y, lo.z), hi, bottom);
					return;
				}
			}
		}
		const Vector3 k[8] = {
			Vector3(lo.x, lo.y, lo.z), Vector3(hi.x, lo.y, lo.z), Vector3(hi.x, lo.y, hi.z), Vector3(lo.x, lo.y, hi.z),
			Vector3(lo.x, hi.y, lo.z), Vector3(hi.x, hi.y, lo.z), Vector3(hi.x, hi.y, hi.z), Vector3(lo.x, hi.y, hi.z)
		};
		hexa(k, bottom);
	}
	// Centre/half-size box.
	void cbox(const Vector3 &c, const Vector3 &h, bool bottom = false) { box(c - h, c + h, bottom); }
	// Box whose X/Z half-size tapers from bottom (y0) to top (y1), top optionally shifted in X.
	void taper(float y0, float y1, float x0lo, float x0hi, float x1lo, float x1hi, float z0, float z1) {
		const Vector3 k[8] = {
			Vector3(x0lo, y0, z0), Vector3(x0hi, y0, z0), Vector3(x0hi, y0, z1), Vector3(x0lo, y0, z1),
			Vector3(x1lo, y1, z0), Vector3(x1hi, y1, z0), Vector3(x1hi, y1, z1), Vector3(x1lo, y1, z1)
		};
		hexa(k);
	}
	// Box along Z with its four long edges chamfered by `ch` (an octagonal section): catches a
	// highlight along every edge instead of a hard CG corner.
	void bevel_z(float x0, float x1, float y0, float y1, float z0, float z1, float ch) {
		const float xs[8] = { x0 + ch, x1 - ch, x1, x1, x1 - ch, x0 + ch, x0, x0 };
		const float ys[8] = { y0, y0, y0 + ch, y1 - ch, y1, y1, y1 - ch, y0 + ch };
		const Vector3 ctr((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f);
		for (int i = 0; i < 8; ++i) {
			const int j = (i + 1) % 8;
			if (i == 0) {
				continue; // bottom face sits on / in the ground
			}
			quad(Vector3(xs[i], ys[i], z0), Vector3(xs[j], ys[j], z0), Vector3(xs[j], ys[j], z1), Vector3(xs[i], ys[i], z1), ctr);
		}
	}
	// n-sided prism (or cone when r1 = 0) from a to b; caps optional.
	void prism(const Vector3 &a, const Vector3 &b, float r0, float r1, int n, float phase = 0.0f, bool cap0 = false, bool cap1 = true) {
		Vector3 d = b - a;
		if (d.length_squared() < 1e-10f) {
			return;
		}
		d = d.normalized();
		// Budget: thin members get 4 sides; horizontal members (rails, ledgers) lose their end
		// caps, which sit against the next link or post anyway.
		if (r0 < 0.035f && r1 < 0.035f) {
			n = std::min(n, 4);
		}
		if (std::fabs(d.y) < 0.5f) {
			cap0 = cap1 = false;
		}
		Vector3 u = std::fabs(d.y) < 0.95f ? d.cross(Vector3(0, 1, 0)) : d.cross(Vector3(1, 0, 0));
		u = u.normalized();
		const Vector3 w = d.cross(u).normalized();
		const Vector3 ctr = (a + b) * 0.5f;
		for (int i = 0; i < n; ++i) {
			const float t0 = phase + 2.0f * PI_F * static_cast<float>(i) / static_cast<float>(n);
			const float t1 = phase + 2.0f * PI_F * static_cast<float>(i + 1) / static_cast<float>(n);
			const Vector3 e0 = u * std::cos(t0) + w * std::sin(t0);
			const Vector3 e1 = u * std::cos(t1) + w * std::sin(t1);
			const Vector3 a0 = a + e0 * r0, a1 = a + e1 * r0, b0 = b + e0 * r1, b1 = b + e1 * r1;
			if (r1 > 1e-4f) {
				quad(a0, a1, b1, b0, ctr);
			} else {
				tri(a0, a1, b, ctr);
			}
			if (cap0 && r0 > 1e-4f) {
				tri(a, a1, a0, b);
			}
			if (cap1 && r1 > 1e-4f) {
				tri(b, b0, b1, a);
			}
		}
	}
	// One-sided quad in the YZ plane at x, facing +X (side > 0) or -X: surface details (stains,
	// seams, lines) for 2 triangles instead of a 10-triangle box.
	void decal(float x, float side, float y0, float y1, float z0, float z1) {
		const Vector3 inside(x - side, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f);
		quad(Vector3(x, y0, z0), Vector3(x, y1, z0), Vector3(x, y1, z1), Vector3(x, y0, z1), inside);
	}
	// Double-sided patterned quad in the YZ plane at x (chain-link, barrier bars), UV in metres.
	void pattern_quad(Surface sf, float x, float y0, float y1, float z0, float z1) {
		Surf &o = s[sf];
		const Color cc(col.r, col.g, col.b, tint);
		const Vector3 p[6] = { Vector3(x, y0, z0), Vector3(x, y1, z0), Vector3(x, y1, z1), Vector3(x, y0, z0), Vector3(x, y1, z1), Vector3(x, y0, z1) };
		for (const Vector3 &q : p) {
			o.v.push_back(q);
			o.n.push_back(Vector3(1, 0, 0));
			o.c.push_back(cc);
			o.uv.push_back(Vector2(q.z, q.y));
			o.uv2.push_back(Vector2());
		}
	}
	void chain(float x, float y0, float y1, float z0, float z1) { pattern_quad(CHAIN, x, y0, y1, z0, z1); }
	void bars(float x, float y0, float y1, float z0, float z1) { pattern_quad(BARS, x, y0, y1, z0, z1); }
	// Open cylinder along Z (razor coil), UV = (around 0..1, metres along).
	void coil(const Vector3 &c, float r, float z0, float z1, int n) {
		Surf &o = s[COIL];
		const Color cc(col.r, col.g, col.b, tint);
		for (int i = 0; i < n; ++i) {
			const float u0 = static_cast<float>(i) / static_cast<float>(n), u1 = static_cast<float>(i + 1) / static_cast<float>(n);
			const float t0 = u0 * 2.0f * PI_F, t1 = u1 * 2.0f * PI_F;
			const Vector3 e0(std::cos(t0), std::sin(t0), 0), e1(std::cos(t1), std::sin(t1), 0);
			const Vector3 p[6] = { c + e0 * r + Vector3(0, 0, z0), c + e1 * r + Vector3(0, 0, z0), c + e1 * r + Vector3(0, 0, z1),
				c + e0 * r + Vector3(0, 0, z0), c + e1 * r + Vector3(0, 0, z1), c + e0 * r + Vector3(0, 0, z1) };
			const Vector2 t[6] = { Vector2(u0, z0), Vector2(u1, z0), Vector2(u1, z1), Vector2(u0, z0), Vector2(u1, z1), Vector2(u0, z1) };
			const Vector3 nn[6] = { e0, e1, e1, e0, e1, e0 };
			for (int k = 0; k < 6; ++k) {
				o.v.push_back(p[k]);
				o.n.push_back(nn[k]);
				o.c.push_back(cc);
				o.uv.push_back(t[k]);
				o.uv2.push_back(Vector2());
			}
		}
	}
	// A sandbag: a pillow (tapered box) along Z centred at c, length 2*hl.
	void sandbag(const Vector3 &c, float hl, uint32_t h) {
		static constexpr uint32_t BAGS[3] = { 0x7A6E52, 0x86795A, 0x6B6148 };
		const float k = 0.92f + 0.16f * jit(h);
		Color bc = hx(BAGS[h % 3]);
		bc = Color(bc.r * k, bc.g * k, bc.b * k);
		set(bc, 0.0f, 0.0f, 1.0f, FABRIC);
		const float wd = 0.17f, ht = 0.16f;
		const Vector3 k8[8] = { c + Vector3(-wd, 0, -hl), c + Vector3(wd, 0, -hl), c + Vector3(wd, 0, hl), c + Vector3(-wd, 0, hl),
			c + Vector3(-wd * 0.8f, ht, -hl * 0.88f), c + Vector3(wd * 0.8f, ht, -hl * 0.88f), c + Vector3(wd * 0.8f, ht, hl * 0.88f),
			c + Vector3(-wd * 0.8f, ht, hl * 0.88f) };
		hexa(k8);
	}
	Ref<ArrayMesh> build(const Ref<Material> mats[SURFACES]) const {
		Ref<ArrayMesh> m;
		m.instantiate();
		for (int i = 0; i < SURFACES; ++i) {
			if (s[i].v.is_empty()) {
				continue;
			}
			Array arrays;
			arrays.resize(Mesh::ARRAY_MAX);
			arrays[Mesh::ARRAY_VERTEX] = s[i].v;
			arrays[Mesh::ARRAY_NORMAL] = s[i].n;
			arrays[Mesh::ARRAY_COLOR] = s[i].c;
			arrays[Mesh::ARRAY_TEX_UV] = s[i].uv;
			arrays[Mesh::ARRAY_TEX_UV2] = s[i].uv2;
			m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			m->surface_set_material(m->get_surface_count() - 1, mats[i]);
		}
		return m;
	}
};

// ------------------------------------------------------------------ palette
constexpr uint32_t T1_BARRIER = 0xB4B8B2, T1_WIRE = 0x77746C, T1_POST = 0x4A4D4A;
constexpr uint32_t T2_WOOD = 0x7A5C3A, T2_WOOD_B = 0x6A4F33, T2_TIP = 0xC4A576, T2_RAIL = 0x4E3C29, T2_ROPE = 0x2E2A22;
constexpr uint32_t T3_POST = 0xA7ADAA, T3_MESH = 0xCDD4D1, T3_COIL = 0xB2B8B6;
constexpr uint32_t T4_LOG_A = 0x7A5D3E, T4_LOG_B = 0x6C5236, T4_LOG_C = 0x846641, T4_TIP = 0x9C805C, T4_BEAM = 0x3E3022,
				   T4_DECK_A = 0x8F7550, T4_DECK_B = 0x806844, T4_IRON = 0x2A2826;
constexpr uint32_t T5_PLATE = 0x7A8890, T5_RIB = 0x66747C, T5_SEAM = 0x3A4348, T5_RUST = 0x6A4A36, T5_RUST_D = 0x54402F,
				   T5_POST = 0x56626A, T5_BOLT = 0x2E3236;
constexpr uint32_t T6_CONC = 0xA3A099, T6_CONC_D = 0x8C8981, T6_HOLE = 0x3A3936, T6_PIPE = 0x7B8387, T6_BOARD_A = 0x8C7A5C,
				   T6_BOARD_B = 0x7D6D52;
constexpr uint32_t T7_CONC = 0x8A867C, T7_CONC_TOP = 0x9E9A90, T7_LINE = 0x625F57, T7_STAIN = 0x5E5B53, T7_RAIL = 0x4C5254,
				   T7_PILLAR = 0x7F7B71;

// Even spacing along a half-link: count and centre of item i.
int count_for(float len, float pitch) { return std::max(1, static_cast<int>(std::lround(len / pitch))); }
float slot(float len, int n, int i) { return -len * 0.5f + len * (static_cast<float>(i) + 0.5f) / static_cast<float>(n); }

// ------------------------------------------------------------------ tier 1: crowd barriers + wire
// Galvanised crowd-control barrier (tube frame, bar infill) with concertina wire along the
// outside at the foot; at the cell centre the barrier's end frame on two flat feet, a sandbag on
// the outer foot and a picket holding the coil.
void t1_seg(WB &b, float L) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.set(T1_BARRIER, 1.0f, 0.5f, 0.5f, GALV);
	b.prism(Vector3(0, 1.08f, z0), Vector3(0, 1.08f, z1), 0.026f, 0.026f, 6);
	b.prism(Vector3(0, 0.2f, z0), Vector3(0, 0.2f, z1), 0.022f, 0.022f, 5);
	b.prism(Vector3(0, 0.64f, z0), Vector3(0, 0.64f, z1), 0.012f, 0.012f, 4);
	b.bars(0.0f, 0.2f, 1.08f, z0, z1);
	b.set(T1_WIRE, 0.0f);
	b.coil(Vector3(-0.6f, 0.4f, 0), 0.38f, z0, z1, 10);
}
void t1_node(WB &b) {
	b.set(T1_BARRIER, 1.0f, 0.5f, 0.5f, GALV);
	b.prism(Vector3(0, 0.05f, 0), Vector3(0, 1.1f, 0), 0.03f, 0.03f, 6, 0.0f, false, true);
	b.prism(Vector3(0.0f, 0.06f, 0), Vector3(0.0f, 0.2f, 0), 0.02f, 0.02f, 4);
	b.set(T1_POST, 0.0f, 0.4f, 0.6f, GALV);
	b.box(Vector3(-0.42f, 0.0f, -0.04f), Vector3(0.42f, 0.05f, 0.04f)); // flat feet
	b.box(Vector3(-0.02f, 0.05f, -0.03f), Vector3(0.02f, 0.1f, 0.03f));
	b.sandbag(Vector3(-0.28f, 0.05f, 0.0f), 0.22f, 7u);
	b.set(T1_POST, 0.0f, 0.4f, 0.6f, PAINT);
	b.prism(Vector3(-0.6f, -0.1f, 0), Vector3(-0.6f, 0.86f, 0), 0.02f, 0.02f, 4); // coil picket
}

// ------------------------------------------------------------------ tier 2: angled sharpened stakes
void t2_seg(WB &b, float L, uint32_t seed) {
	const int n = count_for(L, 0.3f);
	const float tilt = 0.55f; // ~31 degrees outward
	// Rails on the inner side, lashed across the stakes.
	auto stake_x = [&](float y, float a) { return 0.28f - std::tan(a) * (y + 0.25f); };
	b.set(T2_RAIL, 1.0f, 0.0f, 0.95f, WOOD_L);
	b.prism(Vector3(stake_x(0.4f, tilt) + 0.08f, 0.4f, -L * 0.5f), Vector3(stake_x(0.4f, tilt) + 0.08f, 0.4f, L * 0.5f), 0.06f, 0.06f, 6);
	b.prism(Vector3(stake_x(1.0f, tilt) + 0.08f, 1.0f, -L * 0.5f), Vector3(stake_x(1.0f, tilt) + 0.08f, 1.0f, L * 0.5f), 0.055f, 0.055f, 6);
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed * 131u + static_cast<uint32_t>(i) * 7919u;
		const float a = tilt + (jit(h) - 0.5f) * 0.16f;
		const float len = 2.1f + (jit(h + 1u) - 0.5f) * 0.3f;
		const float z = slot(L, n, i) + (jit(h + 2u) - 0.5f) * 0.05f;
		const Vector3 base(0.28f, -0.25f, z);
		const Vector3 dir(-std::sin(a), std::cos(a), (jit(h + 3u) - 0.5f) * 0.12f);
		const Vector3 shaft = base + dir * (len - 0.34f);
		b.set(jit(h + 4u) < 0.5f ? T2_WOOD : T2_WOOD_B, 1.0f, 0.0f, 0.95f, WOOD_V);
		b.brk = shaft.y;
		b.prism(base, shaft, 0.068f, 0.062f, 5, jit(h + 5u) * 2.0f, false, false); // the tip closes it
		b.set(T2_TIP, 1.0f, 0.0f, 0.9f, WOOD_V);
		b.brk = shaft.y;
		b.prism(shaft, base + dir * len, 0.062f, 0.0f, 5, jit(h + 5u) * 2.0f);
		// Rope lashing where the stake crosses the upper rail.
		b.set(T2_ROPE, 0.0f, 0.0f, 1.0f, FABRIC);
		const float t = (1.0f + 0.25f) / dir.y;
		b.prism(base + dir * (t - 0.06f), base + dir * (t + 0.06f), 0.075f, 0.075f, 5, 0.0f, false, false);
	}
	// Short spikes between the stakes, pointing out at knee height.
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed * 977u + static_cast<uint32_t>(i) * 104729u;
		const float z = slot(L, n, i) + L / static_cast<float>(n) * 0.5f;
		if (z > L * 0.5f - 0.05f) {
			continue;
		}
		const float a = 1.0f + (jit(h) - 0.5f) * 0.2f;
		const Vector3 base(0.25f, -0.1f, z);
		const Vector3 dir(-std::sin(a), std::cos(a), 0.0f);
		b.set(T2_WOOD_B, 1.0f, 0.0f, 0.95f, WOOD_V);
		b.prism(base, base + dir * 0.85f, 0.05f, 0.045f, 5, 0.0f, false, false);
		b.set(T2_TIP, 1.0f, 0.0f, 0.9f, WOOD_V);
		b.prism(base + dir * 0.85f, base + dir * 1.1f, 0.045f, 0.0f, 5);
	}
	// Prop behind, braced against the upper rail.
	b.set(T2_RAIL, 1.0f, 0.0f, 0.95f, WOOD_L);
	b.prism(Vector3(1.0f, -0.1f, 0), Vector3(stake_x(1.0f, tilt) + 0.12f, 1.0f, 0), 0.05f, 0.05f, 4);
}
void t2_node(WB &b) {
	b.set(T2_RAIL, 1.0f, 0.0f, 0.95f, WOOD_V);
	b.brk = 1.45f;
	b.prism(Vector3(0, -0.2f, 0), Vector3(0, 1.45f, 0), 0.11f, 0.1f, 6, 0.0f, false, false);
	b.set(T2_TIP, 1.0f, 0.0f, 0.9f, WOOD_V);
	b.brk = 1.45f;
	b.prism(Vector3(0, 1.45f, 0), Vector3(0, 1.75f, 0), 0.1f, 0.0f, 6);
	b.set(T2_ROPE, 0.0f, 0.0f, 1.0f, FABRIC);
	b.prism(Vector3(0, 0.88f, 0), Vector3(0, 1.0f, 0), 0.118f, 0.118f, 6);
}

// ------------------------------------------------------------------ tier 3: chain-link + razor coil
void t3_seg(WB &b, float L) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.set(T3_MESH, 1.0f);
	b.chain(0.0f, 0.06f, 2.2f, z0, z1);
	b.set(T3_POST, 1.0f, 0.15f, 0.45f, GALV_BENT);
	b.prism(Vector3(0, 2.2f, z0), Vector3(0, 2.2f, z1), 0.032f, 0.032f, 6);
	b.prism(Vector3(0, 0.07f, z0), Vector3(0, 0.07f, z1), 0.014f, 0.014f, 4);
	b.prism(Vector3(0, 1.15f, z0), Vector3(0, 1.15f, z1), 0.01f, 0.01f, 4);
	// Arm wires carrying the coil, then the coil itself.
	b.prism(Vector3(-0.22f, 2.5f, z0), Vector3(-0.22f, 2.5f, z1), 0.008f, 0.008f, 3);
	b.set(T3_COIL, 0.0f);
	b.coil(Vector3(-0.06f, 2.47f, 0), 0.27f, z0, z1, 10);
}
void t3_node(WB &b) {
	b.set(0x8E8B83, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.box(Vector3(-0.16f, -0.2f, -0.16f), Vector3(0.16f, 0.07f, 0.16f)); // concrete footing
	b.set(T3_POST, 1.0f, 0.15f, 0.45f, GALV_BENT);
	b.prism(Vector3(0, -0.1f, 0), Vector3(0, 2.32f, 0), 0.05f, 0.05f, 8);
	b.prism(Vector3(0, 2.32f, 0), Vector3(0, 2.38f, 0), 0.062f, 0.062f, 8, 0.0f, true, true);
	b.prism(Vector3(0, 2.3f, 0), Vector3(-0.26f, 2.58f, 0), 0.025f, 0.025f, 4); // outward coil arm
	b.prism(Vector3(0, 2.3f, 0), Vector3(0.12f, 2.5f, 0), 0.022f, 0.022f, 4);
	b.prism(Vector3(0.0f, 0.4f, 0), Vector3(0.62f, -0.15f, 0), 0.022f, 0.022f, 4); // brace strut
}

// ------------------------------------------------------------------ tier 4: log palisade + walkway
// The logs stop at ~2.8-3.0 m with short points (max ~3.3 m): a soldier on the 2.3 m walkway
// leans over them without his rifle passing through the tips.
constexpr float T4_TOP = 2.92f, T4_TOP_JIT = 0.2f, T4_TIP_LEN = 0.26f;
void t4_seg(WB &b, float L, uint32_t seed) {
	const int n = count_for(L, 0.3f);
	const uint32_t logs[3] = { T4_LOG_A, T4_LOG_B, T4_LOG_C };
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed * 7u + static_cast<uint32_t>(i) * 2654435761u;
		const float r = 0.155f + (jit(h) - 0.5f) * 0.03f;
		const float top = T4_TOP + (jit(h + 1u) - 0.5f) * T4_TOP_JIT;
		const float z = slot(L, n, i);
		const float ph = jit(h + 2u) * 1.0f;
		b.set(logs[(i + seed) % 3], 1.0f, 0.0f, 0.95f, WOOD_V);
		b.brk = top;
		b.prism(Vector3(0, -0.3f, z), Vector3(0, top, z), r, r * 0.95f, 6, ph, false, false);
		b.set(T4_TIP, 1.0f, 0.0f, 0.9f, WOOD_V);
		b.brk = top;
		b.prism(Vector3(0, top, z), Vector3(0, top + T4_TIP_LEN, z), r * 0.95f, 0.03f, 6, ph);
		// Iron bolt heads through the binding beams.
		b.set(T4_IRON, 0.0f, 0.6f, 0.6f, PAINT);
		b.decal(0.262f, 1.0f, 0.9f, 0.97f, z - 0.035f, z + 0.035f);
		b.decal(0.262f, 1.0f, 2.07f, 2.14f, z - 0.035f, z + 0.035f);
		b.decal(-0.252f, -1.0f, 1.45f, 1.52f, z - 0.035f, z + 0.035f);
	}
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	// Binding beams on both faces.
	b.set(T4_BEAM, 1.0f, 0.0f, 0.95f, WOOD_L);
	b.bevel_z(0.14f, 0.26f, 0.85f, 1.03f, z0, z1, 0.02f);
	b.bevel_z(0.14f, 0.26f, 2.02f, 2.2f, z0, z1, 0.02f);
	b.bevel_z(-0.25f, -0.14f, 1.4f, 1.56f, z0, z1, 0.02f);
	// Walkway on the inside at 2.3 m: three boards on joists, a post with a hand rail and a knee
	// brace. Boards, kick board and rails are mitred at corners, the post slides out of the
	// neighbouring walkway.
	b.flag = 1.0f;
	for (int k = 0; k < 3; ++k) {
		b.set(k == 1 ? T4_DECK_B : T4_DECK_A, 1.0f, 0.0f, 0.9f, WOOD_L);
		const float x0 = 0.2f + static_cast<float>(k) * 0.34f;
		b.box(Vector3(x0, 2.23f, z0), Vector3(x0 + 0.32f, 2.3f, z1));
	}
	b.set(T4_BEAM, 1.0f, 0.0f, 0.95f, WOOD_L);
	b.box(Vector3(1.16f, 2.3f, z0), Vector3(1.24f, 2.42f, z1)); // kick board on the inner edge
	b.prism(Vector3(1.2f, 3.28f, z0), Vector3(1.2f, 3.28f, z1), 0.04f, 0.04f, 5); // hand rail
	b.prism(Vector3(1.2f, 2.85f, z0), Vector3(1.2f, 2.85f, z1), 0.03f, 0.03f, 4); // knee rail
	b.flag = 2.0f;
	b.set(T4_BEAM, 1.0f, 0.0f, 0.95f, WOOD_V);
	b.prism(Vector3(1.17f, -0.15f, 0), Vector3(1.17f, 3.34f, 0), 0.07f, 0.06f, 6);
	b.flag = 0.0f;
	b.set(T4_BEAM, 1.0f, 0.0f, 0.95f, WOOD_L);
	b.box(Vector3(0.15f, 2.11f, -0.07f), Vector3(1.24f, 2.23f, 0.07f));
	b.prism(Vector3(0.24f, 1.2f, 0), Vector3(0.95f, 2.12f, 0), 0.05f, 0.05f, 4);
}
void t4_node(WB &b) {
	b.set(T4_LOG_B, 1.0f, 0.0f, 0.95f, WOOD_V);
	b.brk = 3.05f;
	b.prism(Vector3(0, -0.3f, 0), Vector3(0, 3.05f, 0), 0.2f, 0.19f, 7, 0.0f, false, false);
	b.set(T4_TIP, 1.0f, 0.0f, 0.9f, WOOD_V);
	b.brk = 3.05f;
	b.prism(Vector3(0, 3.05f, 0), Vector3(0, 3.33f, 0), 0.19f, 0.03f, 7);
	b.set(T4_IRON, 0.0f, 0.6f, 0.6f, PAINT);
	b.prism(Vector3(0, 1.62f, 0), Vector3(0, 1.72f, 0), 0.205f, 0.205f, 7, 0.0f, false, false); // iron band
}

// ------------------------------------------------------------------ tier 5: welded steel panels
void t5_seg(WB &b, float L, uint32_t seed) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.set(T5_PLATE, 1.0f, 0.2f, 0.6f, PAINT);
	b.box(Vector3(-0.03f, -0.1f, z0), Vector3(0.03f, 1.9f, z1));
	b.set(T5_RIB, 1.0f, 0.2f, 0.55f, PAINT);
	b.box(Vector3(-0.09f, 0.5f, z0), Vector3(-0.03f, 0.62f, z1)); // outer stiffeners
	b.box(Vector3(-0.09f, 1.35f, z0), Vector3(-0.03f, 1.47f, z1));
	b.box(Vector3(-0.05f, 1.88f, z0), Vector3(0.05f, 1.96f, z1)); // top band
	b.box(Vector3(-0.035f, 2.38f, z0), Vector3(0.035f, 2.44f, z1)); // picket rail
	// Upper gaps: flat-bar pickets with points.
	const int np = count_for(L, 0.17f);
	for (int i = 0; i < np; ++i) {
		const float z = slot(L, np, i);
		b.set(T5_RIB, 1.0f, 0.2f, 0.55f, PAINT);
		b.box(Vector3(-0.02f, 1.96f, z - 0.035f), Vector3(0.02f, 2.52f, z + 0.035f));
		b.prism(Vector3(0, 2.52f, z), Vector3(0, 2.68f, z), 0.05f, 0.0f, 4, PI_F * 0.25f);
		// Bolt heads on the stiffeners and the inner face.
		b.set(T5_BOLT, 0.0f, 0.5f, 0.5f, PAINT);
		b.decal(-0.093f, -1.0f, 0.54f, 0.58f, z - 0.02f, z + 0.02f);
		b.decal(-0.093f, -1.0f, 1.39f, 1.43f, z - 0.02f, z + 0.02f);
		b.decal(0.033f, 1.0f, 1.8f, 1.84f, z - 0.02f, z + 0.02f);
		b.decal(0.033f, 1.0f, 0.12f, 0.16f, z - 0.02f, z + 0.02f);
	}
	// Weld seams.
	b.set(T5_SEAM, 0.0f, 0.2f, 0.6f);
	b.decal(0.034f, 1.0f, -0.05f, 1.88f, -0.016f, 0.016f);
	b.decal(-0.034f, -1.0f, -0.05f, 1.88f, -0.016f, 0.016f);
	// Rust streaks run down from the top band and the ribs, both faces; a rust splash at the foot.
	for (int side = 0; side < 2; ++side) {
		const float sx = side ? 1.0f : -1.0f;
		const float face = sx * 0.031f;
		for (int k = 0; k < 3; ++k) {
			const uint32_t h = seed * 31u + static_cast<uint32_t>(side * 5 + k) * 6151u;
			const float z = z0 + 0.12f + (L - 0.24f) * jit(h);
			const float w = 0.03f + 0.05f * jit(h + 1u);
			const float top = (side == 0 && jit(h + 2u) < 0.5f) ? 1.35f : 1.88f;
			const float len = 0.35f + 0.9f * jit(h + 3u);
			const float off = face;
			b.set(jit(h + 4u) < 0.5f ? T5_RUST : T5_RUST_D, 1.0f, 0.1f, 0.95f, RUST_RUN);
			b.decal(off + sx * 0.004f, sx, top - len, top, z - w, z + w);
		}
		b.set(T5_RUST_D, 1.0f, 0.1f, 0.95f, RUST_RUN);
		b.decal(sx * 0.035f, sx, -0.05f, 0.22f, z0, z1);
	}
	// Sandbags weighing the foot down on the outside.
	const int nb = count_for(L, 0.5f);
	for (int i = 0; i < nb; ++i) {
		const uint32_t h = seed * 53u + static_cast<uint32_t>(i) * 977u;
		b.sandbag(Vector3(-0.27f + (jit(h) - 0.5f) * 0.06f, -0.02f, slot(L, nb, i)), L / static_cast<float>(nb) * 0.5f - 0.02f, h);
	}
}
void t5_node(WB &b) {
	b.set(T5_POST, 1.0f, 0.25f, 0.55f, PAINT);
	b.box(Vector3(-0.12f, -0.1f, -0.12f), Vector3(0.12f, 2.8f, -0.09f)); // flanges
	b.box(Vector3(-0.12f, -0.1f, 0.09f), Vector3(0.12f, 2.8f, 0.12f));
	b.box(Vector3(-0.018f, -0.1f, -0.09f), Vector3(0.018f, 2.8f, 0.09f)); // web
	b.box(Vector3(-0.15f, 2.8f, -0.15f), Vector3(0.15f, 2.84f, 0.15f)); // cap
	b.box(Vector3(-0.2f, -0.02f, -0.2f), Vector3(0.2f, 0.04f, 0.2f)); // base plate
	b.set(T5_BOLT, 0.0f, 0.5f, 0.5f, PAINT);
	for (int k = 0; k < 4; ++k) {
		const float sx = (k & 1) ? 0.15f : -0.15f, sz = (k & 2) ? 0.15f : -0.15f;
		b.box(Vector3(sx - 0.025f, 0.04f, sz - 0.025f), Vector3(sx + 0.025f, 0.08f, sz + 0.025f)); // anchor nuts
	}
	b.set(T5_RUST, 1.0f, 0.1f, 0.95f, RUST_RUN);
	b.box(Vector3(0.121f, 1.6f, -0.05f), Vector3(0.126f, 2.8f, 0.0f));
	b.box(Vector3(-0.126f, 1.1f, 0.02f), Vector3(-0.121f, 2.8f, 0.07f));
}

// ------------------------------------------------------------------ tier 6: concrete T-walls + scaffold
// The blocks run to the link ends without a gap (the shader draws the joint as a dark groove at
// the cell edge) and their foot reaches 0.6 m into the ground, so no light shows between or
// under them on slopes.
void t6_seg(WB &b, float L) {
	const float z0 = -L * 0.5f - 0.004f, z1 = L * 0.5f + 0.004f;
	b.set(T6_CONC, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.box(Vector3(-0.62f, -0.6f, z0), Vector3(0.62f, 0.32f, z1)); // foot
	b.taper(0.32f, 0.55f, -0.3f, 0.3f, -0.19f, 0.19f, z0, z1); // fillet
	b.taper(0.55f, 3.42f, -0.19f, 0.19f, -0.14f, 0.14f, z0, z1); // slab
	b.taper(3.42f, 3.6f, -0.14f, 0.14f, -0.08f, 0.08f, z0, z1); // chamfered top
	b.set(T6_CONC_D, 1.0f, 0.0f, 1.0f, CONCRETE);
	b.decal(0.625f, 1.0f, -0.05f, 0.3f, z0, z1); // dirt on the foot
	b.decal(-0.625f, -1.0f, -0.05f, 0.3f, z0, z1);
	b.set(T6_HOLE, 0.0f, 0.0f, 1.0f);
	b.decal(0.153f, 1.0f, 3.12f, 3.24f, -0.07f, 0.07f); // lifting holes
	b.decal(-0.153f, -1.0f, 3.12f, 3.24f, -0.07f, 0.07f);
	// Stencilled block number on the outer face (Bone, worn by the shader's grime).
	b.set(0xC9C3B3, 0.0f, 0.0f, 0.9f, CONCRETE);
	b.decal(-0.1695f, -1.0f, 2.2f, 2.32f, -0.16f, -0.02f);
	// Scaffold walkway behind (inside): standards, ledgers, transom, boards, guard rail, brace.
	// Standards and the brace are posts (slide / drop out at corners), ledgers, rails and boards
	// are mitred, so two walkways meet in a clean L with the guard rail only on the open edge.
	const float xa = 0.55f, xb = 1.42f, zl0 = -L * 0.5f, zl1 = L * 0.5f;
	b.set(T6_PIPE, 0.0f, 0.3f, 0.5f, GALV);
	b.flag = 2.0f;
	b.prism(Vector3(xa, -0.05f, 0), Vector3(xa, 3.35f, 0), 0.03f, 0.03f, 6);
	b.prism(Vector3(xb, -0.05f, 0), Vector3(xb, 3.45f, 0), 0.03f, 0.03f, 6);
	b.prism(Vector3(xb, 0.05f, zl0), Vector3(xb, 2.35f, zl1), 0.02f, 0.02f, 4); // face brace
	b.set(0x5A5E5C, 0.0f, 0.4f, 0.5f, GALV);
	b.box(Vector3(xa - 0.08f, -0.06f, -0.08f), Vector3(xa + 0.08f, 0.0f, 0.08f)); // base plates
	b.box(Vector3(xb - 0.08f, -0.06f, -0.08f), Vector3(xb + 0.08f, 0.0f, 0.08f));
	b.set(T6_PIPE, 0.0f, 0.3f, 0.5f, GALV);
	b.flag = 1.0f;
	for (float y : { 1.2f, 2.35f }) {
		b.prism(Vector3(xa, y, zl0), Vector3(xa, y, zl1), 0.024f, 0.024f, 5);
		b.prism(Vector3(xb, y, zl0), Vector3(xb, y, zl1), 0.024f, 0.024f, 5);
	}
	b.prism(Vector3(xb, 3.4f, zl0), Vector3(xb, 3.4f, zl1), 0.024f, 0.024f, 5); // guard rail
	b.prism(Vector3(xb, 2.95f, zl0), Vector3(xb, 2.95f, zl1), 0.02f, 0.02f, 5);
	b.flag = 0.0f;
	b.prism(Vector3(xa - 0.1f, 2.38f, 0), Vector3(xb + 0.1f, 2.38f, 0), 0.026f, 0.026f, 5);
	b.flag = 1.0f;
	for (int k = 0; k < 3; ++k) {
		b.set(k == 1 ? T6_BOARD_B : T6_BOARD_A, 1.0f, 0.0f, 0.9f, WOOD_L);
		const float x0 = 0.42f + static_cast<float>(k) * 0.35f;
		b.box(Vector3(x0, 2.41f, zl0), Vector3(x0 + 0.33f, 2.47f, zl1));
	}
	b.set(T6_BOARD_B, 1.0f, 0.0f, 0.9f, WOOD_L);
	b.box(Vector3(xb - 0.02f, 2.47f, zl0), Vector3(xb + 0.02f, 2.62f, zl1)); // toe board
	b.flag = 0.0f;
}
void t6_node(WB &b) {
	b.set(T6_CONC, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.box(Vector3(-0.62f, -0.6f, -0.62f), Vector3(0.62f, 0.3f, 0.62f));
	b.taper(0.3f, 3.42f, -0.18f, 0.18f, -0.14f, 0.14f, -0.18f, 0.18f);
	b.taper(3.42f, 3.6f, -0.14f, 0.14f, -0.08f, 0.08f, -0.14f, 0.14f);
}

// ------------------------------------------------------------------ tier 7: poured wall, parapet, wide walkway
void t7_seg(WB &b, float L) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	const float yb = -0.6f, yt = 4.4f;
	const float hb = 0.44f, ht = 0.37f;
	auto xo = [&](float y) { return -(hb + (ht - hb) * (y - yb) / (yt - yb)); }; // outer face x at y
	b.set(T7_CONC, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.box(Vector3(-0.55f, -0.6f, z0), Vector3(0.55f, 0.35f, z1)); // plinth
	b.taper(yb, yt, -hb, hb, -ht, ht, z0, z1); // body
	// Parapet on the outer edge, one firing slit per link; coping with a drip edge.
	b.set(T7_CONC, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.box(Vector3(-ht, yt, z0), Vector3(-0.07f, 5.0f, z1));
	b.set(T7_CONC_TOP, 1.0f, 0.0f, 0.9f, CONCRETE);
	b.bevel_z(-ht - 0.05f, -0.04f, 5.0f, 5.09f, z0, z1, 0.025f);
	b.set(0x2C2B28, 0.0f, 0.0f, 1.0f);
	b.decal(-ht - 0.006f, -1.0f, 4.62f, 4.86f, -0.06f, 0.06f);
	// Weep holes at the foot of the outer face.
	b.decal(xo(0.5f) - 0.006f, -1.0f, 0.46f, 0.54f, -0.05f, 0.05f);
	// Wide walkway slab, cantilevered inward on a corbel; mitred at corners.
	b.set(T7_CONC_TOP, 1.0f, 0.0f, 0.9f, CONCRETE);
	b.flag = 1.0f;
	b.box(Vector3(-0.07f, 4.24f, z0), Vector3(1.78f, 4.42f, z1));
	b.flag = 0.0f;
	b.set(T7_CONC, 1.0f, 0.0f, 0.95f, CONCRETE);
	{
		const Vector3 k[8] = { Vector3(0.36f, 2.7f, -0.2f), Vector3(0.42f, 2.7f, -0.2f), Vector3(0.42f, 2.7f, 0.2f), Vector3(0.36f, 2.7f, 0.2f),
			Vector3(0.36f, 4.24f, -0.2f), Vector3(1.55f, 4.24f, -0.2f), Vector3(1.55f, 4.24f, 0.2f), Vector3(0.36f, 4.24f, 0.2f) };
		b.hexa(k);
	}
	// Formwork lines and rain stains on the outer face; lines on the inner face.
	b.set(T7_LINE, 1.0f, 0.0f, 1.0f, CONCRETE);
	for (float y : { 1.2f, 2.4f, 3.6f }) {
		const float x = xo(y);
		b.decal(x - 0.006f, -1.0f, y - 0.025f, y + 0.025f, z0, z1);
		b.decal(-x + 0.006f, 1.0f, y - 0.025f, y + 0.025f, z0, z1);
	}
	b.set(T7_STAIN, 1.0f, 0.0f, 1.0f, CONCRETE);
	b.decal(xo(3.0f) - 0.008f, -1.0f, 3.0f, 4.4f, -0.1f, 0.1f);
	b.decal(xo(0.35f) - 0.008f, -1.0f, 0.35f, 1.6f, z1 - 0.3f, z1 - 0.18f);
	// Railing on the inner edge of the walkway.
	b.set(T7_RAIL, 0.0f, 0.3f, 0.5f, PAINT);
	b.flag = 2.0f;
	b.prism(Vector3(1.72f, 4.42f, 0), Vector3(1.72f, 5.4f, 0), 0.03f, 0.03f, 6);
	b.flag = 1.0f;
	b.prism(Vector3(1.72f, 5.4f, z0), Vector3(1.72f, 5.4f, z1), 0.028f, 0.028f, 6);
	b.prism(Vector3(1.72f, 4.92f, z0), Vector3(1.72f, 4.92f, z1), 0.022f, 0.022f, 5);
	b.set(0x3A3E3E, 0.0f, 0.2f, 0.7f, PAINT);
	b.box(Vector3(1.66f, 4.42f, z0), Vector3(1.78f, 4.5f, z1)); // kick plate
	b.flag = 0.0f;
}
void t7_node(WB &b) {
	// Pilaster at the joint: just proud of the wall faces, up to the parapet top.
	b.set(T7_PILLAR, 1.0f, 0.0f, 0.95f, CONCRETE);
	b.taper(-0.6f, 5.0f, -0.47f, 0.47f, -0.4f, 0.4f, -0.47f, 0.47f);
	b.set(T7_CONC_TOP, 1.0f, 0.0f, 0.9f, CONCRETE);
	b.box(Vector3(-0.44f, 5.0f, -0.44f), Vector3(0.44f, 5.09f, 0.44f));
}

// ------------------------------------------------------------------ upgrade scaffold + hazard tape
void scaffold(WB &b, int lifts) {
	const float h = 1.8f * static_cast<float>(lifts) + 0.9f;
	const float xs[2] = { -0.85f, 0.85f }, zs[2] = { -0.88f, 0.88f };
	b.set(T6_PIPE, 0.0f, 0.3f, 0.5f, GALV);
	for (float x : xs) {
		for (float z : zs) {
			b.prism(Vector3(x, -0.05f, z), Vector3(x, h, z), 0.03f, 0.03f, 6);
		}
	}
	for (int l = 1; l <= lifts; ++l) {
		const float y = 1.8f * static_cast<float>(l);
		for (float x : xs) {
			b.prism(Vector3(x, y, zs[0] - 0.08f), Vector3(x, y, zs[1] + 0.08f), 0.024f, 0.024f, 5);
			if (l == lifts) {
				b.prism(Vector3(x, y + 0.9f, zs[0] - 0.08f), Vector3(x, y + 0.9f, zs[1] + 0.08f), 0.02f, 0.02f, 5); // guard rail
			}
		}
		for (float z : zs) {
			b.prism(Vector3(xs[0] - 0.08f, y, z), Vector3(xs[1] + 0.08f, y, z), 0.024f, 0.024f, 5);
		}
		// Work platform on the inner face (the outer face carries the netting).
		b.set(l % 2 ? T6_BOARD_A : T6_BOARD_B, 0.0f, 0.0f, 0.9f, WOOD_L);
		b.box(Vector3(0.4f, y + 0.03f, zs[0]), Vector3(0.88f, y + 0.09f, zs[1]));
		b.set(T6_PIPE, 0.0f, 0.3f, 0.5f, GALV);
		const float y0 = 1.8f * static_cast<float>(l - 1);
		b.prism(Vector3(xs[0], y0 + 0.05f, zs[0]), Vector3(xs[0], y, zs[1]), 0.02f, 0.02f, 4); // face braces
		b.prism(Vector3(xs[1], y0 + 0.05f, zs[1]), Vector3(xs[1], y, zs[0]), 0.02f, 0.02f, 4);
	}
	// Materials stacked at the foot: a pallet of cement bags / planks on the inside.
	b.set(0x6E5A3E, 0.0f, 0.0f, 0.95f, WOOD_L);
	b.box(Vector3(0.95f, 0.0f, -0.55f), Vector3(1.55f, 0.12f, 0.15f));
	b.set(0x9A968C, 0.0f, 0.0f, 1.0f, FABRIC);
	b.box(Vector3(1.0f, 0.12f, -0.5f), Vector3(1.5f, 0.42f, 0.1f));
	// Hazard tape on pegs around the work area at hip height, yellow / black stripes.
	const float tx = 1.0f, tz = 0.97f;
	b.set(0xD8D2C0, 0.0f, 0.0f, 0.8f);
	const float px[2] = { -tx, tx }, pz[2] = { -tz, tz };
	for (float x : px) {
		for (float z : pz) {
			b.prism(Vector3(x, -0.05f, z), Vector3(x, 1.0f, z), 0.025f, 0.02f, 4);
		}
	}
	auto tape = [&](const Vector3 &a, const Vector3 &c) {
		const float len = a.distance_to(c);
		const int n = std::max(2, static_cast<int>(len / 0.24f));
		for (int i = 0; i < n; ++i) {
			const Vector3 p0 = a.lerp(c, static_cast<float>(i) / static_cast<float>(n));
			const Vector3 p1 = a.lerp(c, static_cast<float>(i + 1) / static_cast<float>(n));
			b.set(i % 2 ? 0x161616 : 0xF2B51D, 0.0f, 0.0f, 0.7f);
			for (float ty : { 0.55f, 0.95f }) {
				const Vector3 lo(std::min(p0.x, p1.x) - 0.01f, ty - 0.07f, std::min(p0.z, p1.z) - 0.01f);
				const Vector3 hi(std::max(p0.x, p1.x) + 0.01f, ty + 0.07f, std::max(p0.z, p1.z) + 0.01f);
				b.box(lo, hi, true);
			}
		}
	};
	tape(Vector3(-tx, 0, -tz), Vector3(-tx, 0, tz));
	tape(Vector3(tx, 0, -tz), Vector3(tx, 0, tz));
	// Green debris netting on the outer face.
	b.set(0x4F6A3A, 0.0f);
	b.chain(-0.9f, 0.15f, h - 0.3f, -0.85f, 0.85f);
}

// ------------------------------------------------------------------ walkway end caps
// Where a walkway ends (wall end, gate, a tier without a walkway or with one at another height)
// the open end gets a closure: a railing across it (variant 0), a ladder up to the tier-7 deck
// from a lower walkway (1), or a timber / concrete step block under the end of a walkway that
// sits a little higher than its neighbour's (2). Built with the own walkway on the -Z side of
// the joint plane z = 0; mirrored (zs = -1) for the other side.
void cap(WB &b, int t, int variant) {
	struct Walk {
		float x0, x1, deck, hi, lo;
		uint32_t col;
		int mat;
		float r;
	};
	const Walk w = t == 4 ? Walk{ 0.2f, 1.24f, 2.3f, 3.28f, 2.85f, T4_BEAM, WOOD_L, 0.04f }
			: t == 6 ? Walk{ 0.42f, 1.47f, 2.47f, 3.4f, 2.95f, T6_PIPE, GALV, 0.026f }
					 : Walk{ -0.05f, 1.76f, 4.42f, 5.4f, 4.92f, T7_RAIL, PAINT, 0.028f };
	const float z = -0.07f;
	if (variant == 2) {
		b.set(t == 4 ? T4_BEAM : (t == 6 ? T6_BOARD_B : T7_CONC), 1.0f, 0.0f, 0.95f, t == 7 ? CONCRETE : WOOD_L);
		b.box(Vector3(w.x0, w.deck - 0.3f, -0.34f), Vector3(w.x1, w.deck - 0.004f, -0.004f));
		return;
	}
	b.set(w.col, 0.0f, t == 4 ? 0.0f : 0.3f, t == 4 ? 0.95f : 0.5f, t == 4 ? WOOD_V : w.mat);
	const float px0 = w.x0 + 0.06f, px1 = w.x1 - 0.06f;
	b.prism(Vector3(px0, w.deck, z), Vector3(px0, w.hi + 0.04f, z), w.r * 1.25f, w.r * 1.25f, 6, 0.0f, false, true);
	b.prism(Vector3(px1, w.deck, z), Vector3(px1, w.hi + 0.04f, z), w.r * 1.25f, w.r * 1.25f, 6, 0.0f, false, true);
	b.set(w.col, 0.0f, t == 4 ? 0.0f : 0.3f, t == 4 ? 0.95f : 0.5f, w.mat);
	const float xm = (w.x0 + w.x1) * 0.5f;
	if (variant == 0) {
		for (float y : { w.hi, w.lo }) {
			b.prism(Vector3(px0, y, z), Vector3(px1, y, z), w.r, w.r, 5);
		}
		return;
	}
	// Ladder up to the tier-7 walkway, leaning on its end; the rail leaves a gap for it.
	b.prism(Vector3(px0, w.hi, z), Vector3(xm - 0.32f, w.hi, z), w.r, w.r, 5);
	b.prism(Vector3(xm + 0.32f, w.hi, z), Vector3(px1, w.hi, z), w.r, w.r, 5);
	b.set(0x5E625F, 0.0f, 0.4f, 0.55f, GALV);
	const Vector3 bot(xm, w.deck, -0.62f), top(xm, 4.42f + 0.95f, -0.1f);
	for (float sx : { -0.22f, 0.22f }) {
		b.prism(bot + Vector3(sx, 0, 0), top + Vector3(sx, 0, 0), 0.026f, 0.026f, 4);
	}
	const int rungs = static_cast<int>((top.y - bot.y) / 0.3f);
	for (int i = 1; i < rungs; ++i) {
		const Vector3 p = bot.lerp(top, static_cast<float>(i) / static_cast<float>(rungs));
		b.prism(p + Vector3(-0.22f, 0, 0), p + Vector3(0.22f, 0, 0), 0.016f, 0.016f, 4);
	}
}

// ------------------------------------------------------------------ shadow proxies
// Shadows-only stand-ins (see TierMeshes): inset boxes / low prisms, no thin parts. The insets
// keep every visible face 1.5-2 cm in front of the caster, which removes self-shadow acne (the
// sawtooth on thin tier-1 panels on diagonals) without raising the light's global bias.
constexpr float IN = 0.02f;

// Tier 1: the barrier's top and bottom rails and a thin band for the bar infill (stippled bars
// in the shadow map broke into dots).
void p1_seg(WB &b, float L) {
	b.cbox(Vector3(0, 1.08f, 0), Vector3(0.012f, 0.012f, L * 0.5f));
	b.cbox(Vector3(0, 0.2f, 0), Vector3(0.01f, 0.01f, L * 0.5f));
	b.cbox(Vector3(0, 0.64f, 0), Vector3(0.006f, 0.05f, L * 0.5f));
}
void p1_node(WB &b) { b.cbox(Vector3(0, 0.56f, 0), Vector3(0.02f, 0.53f, 0.02f)); }

// Tier 2: the stakes cast as one slanted board up to ~1.3 m plus a 3-sided spike per stake. The
// old per-stake spikes (radius 5 cm) were thinner than a shadow texel further out and broke into
// a dotted line.
void p2_seg(WB &b, float L, uint32_t seed) {
	const int n = count_for(L, 0.3f);
	const float tilt = 0.55f;
	const Vector3 dir(-std::sin(tilt), std::cos(tilt), 0.0f);
	const float band = 1.55f;
	{
		const Vector3 b0(0.28f, -0.25f, 0.0f), t0 = b0 + dir * band;
		const float hz = L * 0.5f, th = 0.035f;
		const Vector3 k[8] = { Vector3(b0.x - th, b0.y, -hz), Vector3(b0.x + th, b0.y, -hz), Vector3(b0.x + th, b0.y, hz), Vector3(b0.x - th, b0.y, hz),
			Vector3(t0.x - th, t0.y, -hz), Vector3(t0.x + th, t0.y, -hz), Vector3(t0.x + th, t0.y, hz), Vector3(t0.x - th, t0.y, hz) };
		b.hexa(k);
	}
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed * 131u + static_cast<uint32_t>(i) * 7919u;
		const float a = tilt + (jit(h) - 0.5f) * 0.16f;
		const float len = 2.1f + (jit(h + 1u) - 0.5f) * 0.3f;
		const float z = slot(L, n, i) + (jit(h + 2u) - 0.5f) * 0.05f;
		const Vector3 base(0.28f, -0.25f, z);
		const Vector3 d(-std::sin(a), std::cos(a), (jit(h + 3u) - 0.5f) * 0.12f);
		b.prism(base + d * (band - 0.1f), base + d * (len - 0.05f), 0.075f, 0.0f, 3, 0.0f, false, false);
	}
}
void p2_node(WB &b) { b.prism(Vector3(0, -0.2f, 0), Vector3(0, 1.7f, 0), 0.085f, 0.0f, 4, PI_F * 0.25f); }

void p3_node(WB &b) { b.prism(Vector3(0, -0.1f, 0), Vector3(0, 2.36f, 0), 0.035f, 0.035f, 4, PI_F * 0.25f, false, true); }

void p4_seg(WB &b, float L, uint32_t seed) {
	// Palisade as one slab, then each log's top and point (same jitter as t4_seg): the jagged
	// shadow edge stays. Walkway deck as one mitred board, the hand rail as a thin bar.
	const int n = count_for(L, 0.3f);
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.box(Vector3(-0.135f, -0.3f, z0), Vector3(0.135f, T4_TOP - 0.2f, z1));
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed * 7u + static_cast<uint32_t>(i) * 2654435761u;
		const float r = 0.155f + (jit(h) - 0.5f) * 0.03f - IN;
		const float top = T4_TOP + (jit(h + 1u) - 0.5f) * T4_TOP_JIT;
		const float z = slot(L, n, i);
		b.prism(Vector3(0, T4_TOP - 0.2f, z), Vector3(0, top, z), r, r, 4, PI_F * 0.25f, false, false);
		b.prism(Vector3(0, top, z), Vector3(0, top + T4_TIP_LEN - 0.02f, z), r, 0.0f, 4, PI_F * 0.25f);
	}
	b.flag = 1.0f;
	b.box(Vector3(0.2f + IN, 2.23f + IN, z0), Vector3(1.24f - IN, 2.3f - 0.01f, z1));
	b.box(Vector3(1.18f, 3.25f, z0), Vector3(1.22f, 3.3f, z1));
	b.flag = 0.0f;
}
void p4_node(WB &b) {
	b.prism(Vector3(0, -0.3f, 0), Vector3(0, 3.05f, 0), 0.18f, 0.17f, 4, PI_F * 0.25f, false, false);
	b.prism(Vector3(0, 3.05f, 0), Vector3(0, 3.31f, 0), 0.17f, 0.0f, 4, PI_F * 0.25f);
}

void p5_seg(WB &b, float L) { b.box(Vector3(-0.015f, -0.1f, -L * 0.5f), Vector3(0.015f, 1.94f, L * 0.5f)); }
void p5_node(WB &b) { b.box(Vector3(-0.1f, -0.1f, -0.1f), Vector3(0.1f, 2.82f, 0.1f)); }

void p6_seg(WB &b, float L) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.box(Vector3(-0.62f + IN, -0.6f, z0), Vector3(0.62f - IN, 0.32f - IN, z1));
	b.taper(0.3f, 3.58f, -0.19f + IN, 0.19f - IN, -0.08f + IN, 0.08f - IN, z0, z1);
	b.flag = 1.0f;
	b.box(Vector3(0.42f + IN, 2.41f + IN, -L * 0.5f), Vector3(1.47f - IN, 2.47f - 0.01f, L * 0.5f));
	b.flag = 0.0f;
}
void p6_node(WB &b) {
	b.box(Vector3(-0.62f + IN, -0.6f, -0.62f + IN), Vector3(0.62f - IN, 0.3f - IN, 0.62f - IN));
	b.taper(0.28f, 3.58f, -0.18f + IN, 0.18f - IN, -0.08f + IN, 0.08f - IN, -0.18f + IN, 0.18f - IN);
}

void p7_seg(WB &b, float L) {
	const float z0 = -L * 0.5f, z1 = L * 0.5f;
	b.box(Vector3(-0.55f + IN, -0.6f, z0), Vector3(0.55f - IN, 0.35f - IN, z1));
	b.taper(-0.6f, 4.4f, -0.44f + IN, 0.44f - IN, -0.37f + IN, 0.37f - IN, z0, z1);
	b.box(Vector3(-0.37f + IN, 4.38f, z0), Vector3(-0.07f - IN, 5.05f, z1));
	b.flag = 1.0f;
	b.box(Vector3(-0.07f, 4.24f + IN, z0), Vector3(1.78f - IN, 4.42f - IN, z1));
	b.flag = 0.0f;
	const Vector3 k[8] = { Vector3(0.38f, 2.72f, -0.18f), Vector3(0.4f, 2.72f, -0.18f), Vector3(0.4f, 2.72f, 0.18f), Vector3(0.38f, 2.72f, 0.18f),
		Vector3(0.38f, 4.25f, -0.18f), Vector3(1.53f, 4.25f, -0.18f), Vector3(1.53f, 4.25f, 0.18f), Vector3(0.38f, 4.25f, 0.18f) };
	b.hexa(k);
}
void p7_node(WB &b) { b.taper(-0.6f, 5.05f, -0.47f + IN, 0.47f - IN, -0.4f + IN, 0.4f - IN, -0.47f + IN, 0.47f - IN); }

// Scaffold shadow: standards, the lift ledgers and platforms and the debris netting (dense mesh
// fabric: in the sun it casts a real, if soft, shadow). The old scaffold cast none at all.
void p_scaffold(WB &b, int lifts) {
	const float h = 1.8f * static_cast<float>(lifts) + 0.9f;
	const float xs[2] = { -0.85f, 0.85f }, zs[2] = { -0.88f, 0.88f };
	for (float x : xs) {
		for (float z : zs) {
			b.prism(Vector3(x, -0.05f, z), Vector3(x, h - 0.02f, z), 0.045f, 0.045f, 4, PI_F * 0.25f, false, true);
		}
	}
	for (int l = 1; l <= lifts; ++l) {
		const float y = 1.8f * static_cast<float>(l);
		b.box(Vector3(0.42f, y + 0.04f, zs[0]), Vector3(0.86f, y + 0.08f, zs[1]));
		b.box(Vector3(xs[1] - 0.03f, y - 0.03f, zs[0]), Vector3(xs[1] + 0.03f, y + 0.03f, zs[1]));
		b.box(Vector3(xs[1] - 0.03f, y + 0.87f, zs[0]), Vector3(xs[1] + 0.03f, y + 0.93f, zs[1]));
	}
	b.box(Vector3(-0.915f, 0.17f, -0.84f), Vector3(-0.895f, h - 0.32f, 0.84f)); // netting
}

} // namespace

uint32_t main_color(int tier) {
	static constexpr uint32_t C[8] = { T1_BARRIER, T1_BARRIER, T2_WOOD, T3_MESH, T4_LOG_A, T5_PLATE, T6_CONC, T7_CONC };
	return C[tier < 1 ? 1 : (tier > 7 ? 7 : tier)];
}

void set_detail(const TierMeshes meshes[TIERS + 1], int quality) {
	// All tiers share the four surface materials; walking every mesh is cheap and only happens
	// when the preset changes. (No static material list: it would outlive the engine at exit.)
	const float d = quality <= 0 ? 0.0f : 1.0f;
	for (int t = 1; t <= TIERS; ++t) {
		const Ref<ArrayMesh> ms[3] = { meshes[t].seg[0], meshes[t].seg[1], meshes[t].node };
		for (const Ref<ArrayMesh> &m : ms) {
			if (m.is_null()) {
				continue;
			}
			for (int i = 0; i < m->get_surface_count(); ++i) {
				Ref<ShaderMaterial> sm = m->surface_get_material(i);
				if (sm.is_valid()) {
					sm->set_shader_parameter("detail", d);
				}
			}
		}
	}
}

void build(TierMeshes out[TIERS + 1], Ref<ArrayMesh> scaffold_out[SCAFFOLD_SIZES], Ref<ArrayMesh> scaffold_shadow[SCAFFOLD_SIZES],
		const Ref<Texture2D> &noise) {
	const Ref<Material> mats[SURFACES] = { wall_mat(false, 0, noise), wall_mat(true, 1, noise, 0.25f, 0.35f), wall_mat(true, 2, noise, 0.15f, 0.4f),
		wall_mat(true, 3, noise, 0.5f, 0.45f) };
	for (int t = 1; t <= TIERS; ++t) {
		for (int v = 0; v < 2; ++v) {
			const float L = SEG_LEN[v];
			const uint32_t seed = static_cast<uint32_t>(t * 17 + v * 5);
			WB b;
			switch (t) {
				case 1: t1_seg(b, L); break;
				case 2: t2_seg(b, L, seed); break;
				case 3: t3_seg(b, L); break;
				case 4: t4_seg(b, L, seed); break;
				case 5: t5_seg(b, L, seed); break;
				case 6: t6_seg(b, L); break;
				default: t7_seg(b, L); break;
			}
			out[t].seg[v] = b.build(mats);
			WB p;
			switch (t) {
				case 1: p1_seg(p, L); break;
				case 2: p2_seg(p, L, seed); break;
				case 3: break; // chain-link, wire, rails: no shadow
				case 4: p4_seg(p, L, seed); break;
				case 5: p5_seg(p, L); break;
				case 6: p6_seg(p, L); break;
				default: p7_seg(p, L); break;
			}
			out[t].shadow_seg[v] = p.s[SOLID].v.is_empty() ? Ref<ArrayMesh>() : p.build(mats);
		}
		WB n;
		switch (t) {
			case 1: t1_node(n); break;
			case 2: t2_node(n); break;
			case 3: t3_node(n); break;
			case 4: t4_node(n); break;
			case 5: t5_node(n); break;
			case 6: t6_node(n); break;
			default: t7_node(n); break;
		}
		out[t].node = n.build(mats);
		WB pn;
		switch (t) {
			case 1: p1_node(pn); break;
			case 2: p2_node(pn); break;
			case 3: p3_node(pn); break;
			case 4: p4_node(pn); break;
			case 5: p5_node(pn); break;
			case 6: p6_node(pn); break;
			default: p7_node(pn); break;
		}
		out[t].shadow_node = pn.build(mats);
		if (t == 4 || t == 6 || t == 7) {
			for (int var = 0; var < CAP_VARIANTS; ++var) {
				if (var == 1 && t == 7) {
					continue; // nothing higher to climb to
				}
				for (int side = 0; side < 2; ++side) {
					WB c;
					c.zs = side ? -1.0f : 1.0f;
					cap(c, t, var);
					out[t].cap[var][side] = c.build(mats);
				}
			}
		}
	}
	for (int i = 0; i < SCAFFOLD_SIZES; ++i) {
		WB b;
		scaffold(b, i + 1);
		scaffold_out[i] = b.build(mats);
		WB p;
		p_scaffold(p, i + 1);
		scaffold_shadow[i] = p.build(mats);
	}
}

} // namespace walls
} // namespace godot
