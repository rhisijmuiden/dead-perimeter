// DPLook: procedural ground, grass and clutter, trees, water, night fog and the graphics presets.
// See dp_look.h. No external assets: textures (noise, biome and height maps) and meshes are made here.
#include "dp_look.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>
#include <map>

namespace godot {

namespace {

// ---------------------------------------------------------------- shaders

// Shared by the terrain and the grass/clutter shaders, so tufts take exactly the colour of the
// ground they stand on and fold away where the ground shows dirt, road, shore or worn earth.
// noise_tex (512 px, tiling): r, g = fbm value noise (8 lattice cells per tile, 5 octaves);
// b, a = detail normal x/z of a finer fbm height. splat (one texel per 2 m cell): r forest,
// g road, b sand, a worn ground (structures and a soft ring round them).
const char *GROUND_COMMON = R"(
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D splat : filter_linear, repeat_disable;
// Player roads (DPLook::set_roads): r path, g paved = 1 - distance to the laid centre line / 2.5 m,
// a = centre dash code of the cell. Texel i sits at world i * 0.5 m (the cell centre on a texel).
uniform sampler2D road_tex : hint_default_black, filter_linear, repeat_disable;
uniform float road_res = 1024.0;
// Bounds of everything written into road_tex (min x, min z, max x, max z; metres): outside it the
// read is skipped (the terrain pixels and every grass / clutter vertex away from roads).
uniform vec4 road_box = vec4(1e9, 1e9, -1e9, -1e9);
uniform float map_size = 512.0;
uniform float water_level = -0.25;
uniform float day = 1.0;
// The scene's light levels were tuned on bright, unconverted vertex colours: lift the
// linear palette to match (keeps night ambient and shadow fill readable).
uniform float albedo_gain = 1.45;

vec3 lin3(vec3 c) { return c * c * (c * 0.305306 + 0.682171) + c * 0.012523; }

vec2 ground_warp(vec2 xz) { return (textureLod(noise_tex, xz / 14.0, 0.0).rg - 0.5) * 2.4; }

vec4 player_road(vec2 xz) {
	if (any(lessThan(xz, road_box.xy)) || any(greaterThan(xz, road_box.zw))) {
		return vec4(0.0);
	}
	return textureLod(road_tex, (xz * 2.0 + 0.5) / road_res, 0.0);
}

// x: bare dirt patch, y: worn ground (structures), z: road, w: shore.
vec4 ground_masks(vec2 xz, float h) {
	vec2 w = ground_warp(xz);
	vec4 sp = textureLod(splat, (xz + w) / map_size, 0.0);
	float road = textureLod(splat, (xz + w * 0.3) / map_size, 0.0).g;
	float meso = textureLod(noise_tex, xz / 48.0, 0.0).g;
	float patch = textureLod(noise_tex, xz / 150.0 + vec2(0.37, 0.61), 0.0).g;
	float dirt = smoothstep(0.75, 0.83, patch + (meso - 0.5) * 0.3);
	float worn = smoothstep(0.22, 0.5, sp.a + (meso - 0.5) * 0.35);
	float shore = 1.0 - smoothstep(water_level + 0.1, water_level + 0.5 + meso * 0.45, h);
	// Player roads: no grass within ~1.5 m of the centre line (the road and its worn verge).
	vec4 pr = player_road(xz);
	float laid = smoothstep(0.4, 0.6, max(pr.r, pr.g) + (meso - 0.5) * 0.12);
	return vec4(dirt, worn, max(smoothstep(0.1, 0.32, road), laid), max(shore, smoothstep(0.25, 0.6, sp.b)));
}

float forest_at(vec2 xz) { return textureLod(splat, (xz + ground_warp(xz)) / map_size, 0.0).r; }

// Meadow colour: lush / dry by a 30 m macro noise, darker clumps at 6 m, mossy in forest.
vec3 grass_tint(vec2 xz, float forest) {
	float macro = textureLod(noise_tex, xz / 260.0, 0.0).r;
	float meso = textureLod(noise_tex, xz / 48.0, 0.0).g;
	float dry = smoothstep(0.56, 0.84, macro * 0.75 + meso * 0.35);
	vec3 c = mix(lin3(vec3(0.32, 0.37, 0.20)), lin3(vec3(0.47, 0.45, 0.29)), dry);
	c = mix(c, lin3(vec3(0.24, 0.28, 0.16)), smoothstep(0.42, 0.2, meso) * 0.5);
	return mix(c, lin3(vec3(0.24, 0.28, 0.15)), forest * 0.65);
}

// Slow cloud shadows drifting over the map by day (1 = sunlit).
float cloud_shade(vec2 xz, float t) {
	float c = textureLod(noise_tex, xz / 560.0 + t * vec2(0.0018, 0.0008), 0.0).r;
	return 1.0 - smoothstep(0.6, 0.76, c) * 0.2 * day;
}
)";

const char *TERRAIN_SHADER_HEAD = R"(
shader_type spatial;
render_mode cull_disabled;
)";

const char *TERRAIN_SHADER_BODY = R"(
varying vec3 v_wpos;
varying vec3 v_wnrm;

void vertex() {
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wnrm = (MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz;
}

void fragment() {
	vec2 xz = v_wpos.xz;
	float h = v_wpos.y;
	vec2 w = ground_warp(xz);
	vec4 sp = texture(splat, (xz + w) / map_size);
	vec4 m = ground_masks(xz, h);
	float fine = texture(noise_tex, xz / 6.1).r;
	float fine2 = texture(noise_tex, xz / 2.3 + vec2(0.5, 0.2)).g;
	float meso = textureLod(noise_tex, xz / 48.0, 0.0).g;
	float slope = 1.0 - clamp(normalize(v_wnrm).y, 0.0, 1.0);

	vec3 col = grass_tint(xz, sp.r) * (0.8 + 0.4 * fine) * (0.9 + 0.2 * fine2);
	float rough = 0.93;
	float bump = 1.0;
	// Forest floor: needle and leaf litter between mossy patches.
	vec3 litter = lin3(vec3(0.29, 0.24, 0.17)) * (0.75 + 0.5 * fine2);
	col = mix(col, litter, sp.r * smoothstep(0.3, 0.7, meso + (fine - 0.5) * 0.5) * 0.85);
	// Bare dirt patches in the meadows and trampled earth round structures and walls.
	vec3 dirt = lin3(vec3(0.35, 0.30, 0.24)) * (0.78 + 0.44 * fine2);
	col = mix(col, dirt, max(m.x * 0.7, m.y * 0.95));
	// Rock on steep slopes.
	float rock = smoothstep(0.2, 0.34, slope + (meso - 0.5) * 0.16);
	vec3 rockc = mix(lin3(vec3(0.30, 0.30, 0.28)), lin3(vec3(0.48, 0.47, 0.44)), fine);
	col = mix(col, rockc, rock);
	bump += rock * 1.5;
	// Sand cells and the dry shore band.
	vec3 sandc = lin3(vec3(0.55, 0.50, 0.39)) * (0.86 + 0.26 * fine2);
	col = mix(col, sandc, m.w * 0.85);
	// Wet band at the waterline, silt and mud below it.
	float wet = 1.0 - smoothstep(water_level - 0.02, water_level + 0.28 + fine * 0.14, h);
	col = mix(col, col * 0.5, wet);
	rough = mix(rough, 0.32, wet);
	float under = 1.0 - smoothstep(water_level - 0.7, water_level - 0.05, h);
	col = mix(col, lin3(vec3(0.19, 0.17, 0.13)) * (0.8 + 0.4 * fine), under);
	// Road: worn asphalt with lighter wheel tracks, cracks and a gravel shoulder.
	float rw = texture(splat, (xz + w * 0.3) / map_size).g;
	float shoulder = smoothstep(0.1, 0.3, rw);
	float tarmac = smoothstep(0.36, 0.54, rw);
	vec3 gravel = lin3(vec3(0.43, 0.40, 0.34)) * (0.75 + 0.5 * fine2);
	float cn = textureLod(noise_tex, xz / 9.0 + vec2(0.13, 0.71), 0.0).r;
	float cw = fwidth(cn);
	float crack = (1.0 - smoothstep(0.0, cw * 1.5 + 0.006, abs(cn - 0.5))) * (1.0 - smoothstep(0.01, 0.05, cw));
	vec3 asphalt = lin3(vec3(0.26, 0.255, 0.245)) * (0.82 + 0.3 * fine) * (1.0 - crack * 0.6);
	asphalt *= 1.0 + 0.12 * smoothstep(0.55, 0.8, texture(noise_tex, xz / 31.0 + vec2(0.7, 0.2)).g);
	col = mix(col, gravel, shoulder * (1.0 - tarmac));
	col = mix(col, asphalt, tarmac);
	rough = mix(rough, 0.82, tarmac);
	bump = mix(bump, 0.35, tarmac);

	// Player-laid paths and roads, from their distance fields (metres to the laid centre line).
	vec4 pr = player_road(xz);
	if (pr.r + pr.g > 0.002) {
		float en = (texture(noise_tex, xz / 2.7 + vec2(0.31, 0.17)).r - 0.5) * 0.5 + (fine2 - 0.5) * 0.2;
		float grit = texture(noise_tex, xz * 0.93 + vec2(0.7, 0.3)).r;
		float grit2 = texture(noise_tex, xz * 2.1 + vec2(0.2, 0.9)).g;
		// Dirt path: packed brown sand and fine gravel, two darker wheel ruts, a softly frayed edge.
		float dp = (1.0 - pr.r) * 2.5;
		float pm = 1.0 - smoothstep(0.75, 1.45, dp + en * 0.9);
		float rut = exp(-pow((dp - 0.52) / 0.17, 2.0)) * (0.7 + 0.3 * fine);
		vec3 sandy = lin3(vec3(0.42, 0.355, 0.27)) * (0.82 + 0.3 * fine2) * mix(0.92, 1.08, grit);
		sandy = mix(sandy, lin3(vec3(0.52, 0.49, 0.43)), smoothstep(0.66, 0.74, grit2) * 0.6); // pale stones
		sandy = mix(sandy, lin3(vec3(0.24, 0.2, 0.15)), smoothstep(0.7, 0.78, 1.0 - grit2) * 0.35); // dark grit
		sandy = mix(sandy, lin3(vec3(0.29, 0.23, 0.17)) * (0.85 + 0.25 * fine), rut * 0.75);
		col = mix(col, sandy, pm * 0.95);
		rough = mix(rough, 0.97, pm);
		bump = mix(bump, 0.7 - rut * 0.3, pm);
		// Paved road: worn dark asphalt with cracks, darker patch repairs, polished wheel paths,
		// faded centre paint, crumbling edges and dirt washed onto the margins.
		float dr = (1.0 - pr.g) * 2.5;
		float verge = 1.0 - smoothstep(0.95, 1.75, dr + en * 1.2);
		float tar = 1.0 - smoothstep(1.0, 1.1, dr + en * 0.35 + (grit2 - 0.5) * 0.12);
		vec3 shoulder = mix(lin3(vec3(0.36, 0.3, 0.23)), lin3(vec3(0.42, 0.4, 0.35)), grit) * (0.8 + 0.3 * fine2);
		col = mix(col, shoulder, verge * (1.0 - tar) * 0.9);
		vec3 asp = lin3(vec3(0.235, 0.232, 0.225)) * (0.86 + 0.22 * fine) * mix(0.93, 1.07, grit2);
		float wheel = exp(-pow((dr - 0.55) / 0.2, 2.0));
		asp *= 1.0 + 0.16 * wheel * (0.6 + 0.4 * fine2);
		// Repair patches: blocky (0.8 x 1.1 m steps), a shade darker and smoother than the old surface.
		float pn = textureLod(noise_tex, floor(xz / vec2(0.8, 1.1)) * vec2(0.8, 1.1) / 9.0 + vec2(0.21, 0.57), 0.0).g;
		float patchm = step(0.69, pn);
		asp = mix(asp, lin3(vec3(0.17, 0.17, 0.168)) * (0.95 + 0.08 * fine2), patchm * 0.8);
		float cn2 = textureLod(noise_tex, xz / 4.3 + vec2(0.57, 0.11), 0.0).g;
		float cw2 = fwidth(cn2);
		float crack2 = (1.0 - smoothstep(0.0, cw2 * 1.5 + 0.005, abs(cn2 - 0.5))) * (1.0 - smoothstep(0.01, 0.05, cw2));
		float edge = smoothstep(0.65, 1.05, dr + (grit - 0.5) * 0.4);
		asp *= 1.0 - max(crack, crack2) * (0.55 - 0.3 * patchm);
		asp = mix(asp, lin3(vec3(0.32, 0.29, 0.24)) * (0.8 + 0.3 * fine2), edge * smoothstep(0.4, 0.75, grit) * 0.5);
		// Centre dash (straight runs, every other cell): exact line from the cell centre.
		vec2 cell = floor(xz * 0.5);
		float code = texelFetch(road_tex, ivec2(cell * 4.0 + 2.0), 0).a * 255.0;
		if (code > 25.0) {
			int k = int(code / 50.0 + 0.5);
			vec2 u = k == 1 ? vec2(1.0, 0.0) : (k == 2 ? vec2(0.0, 1.0) : (k == 3 ? vec2(0.7071, 0.7071) : vec2(0.7071, -0.7071)));
			vec2 q = xz - (cell * 2.0 + 1.0);
			float half_len = k >= 3 ? 0.7 : 0.5;
			float line = (1.0 - smoothstep(0.055, 0.075, abs(dot(q, vec2(-u.y, u.x))))) * (1.0 - smoothstep(half_len - 0.06, half_len, abs(dot(q, u))));
			float worn_paint = mix(0.25, 1.0, smoothstep(0.35, 0.6, texture(noise_tex, xz * 0.7 + vec2(0.4, 0.8)).r));
			asp = mix(asp, lin3(vec3(0.56, 0.54, 0.47)), line * worn_paint * 0.6 * (1.0 - patchm * 0.6));
		}
		col = mix(col, asp, tar);
		rough = mix(rough, 0.86, tar);
		bump = mix(bump, 0.3, tar);
	}

	col *= cloud_shade(xz, TIME);
	ALBEDO = col * albedo_gain;
	ROUGHNESS = rough;
	SPECULAR = 0.3;
	vec2 dn = (texture(noise_tex, xz / 3.3).ba - 0.5) * 0.8 + (texture(noise_tex, xz / 11.0 + vec2(0.3, 0.8)).ba - 0.5) * 0.6;
	vec3 nw = normalize(normalize(v_wnrm) + vec3(dn.x, 0.0, dn.y) * bump);
	NORMAL = normalize((VIEW_MATRIX * vec4(nw, 0.0)).xyz);
}
)";

// Grass tufts, bushes and rocks (MultiMesh per 64 m chunk). Tufts take the ground colour; all
// three shrink away with camera distance and where the ground mask says dirt/road/worn/shore.
// UV.y: height fraction (sway and the dark-root gradient), UV.x: per-blade random.
const char *CLUTTER_SHADER_HEAD = R"(
shader_type spatial;
render_mode cull_disabled, world_vertex_coords;
)";

const char *CLUTTER_SHADER_BODY = R"(
uniform float fade_start = 110.0;
uniform float fade_end = 150.0;
uniform vec2 wind_dir = vec2(1.0, 0.0);
uniform float wind = 0.5;
uniform float sway = 1.0;
uniform float ground_tint = 1.0;
uniform float kill_soft = 1.0; // also fold away on dirt patches and shore (grass)
uniform float normal_up = 0.75;
// Rotor downwash (phase 4): up to two helicopters, (x, z, radius, strength 0..1).
uniform vec4 wash0 = vec4(0.0);
uniform vec4 wash1 = vec4(0.0);
// Grass pressed flat by wheels and tracks (DPLook::trample; 1 texel per metre, grass only).
uniform sampler2D trample_tex : hint_default_black, filter_linear, repeat_disable;
uniform vec4 trample_box = vec4(1e9, 1e9, -1e9, -1e9); // pressed texels (metres); no read outside
#ifdef FOLIAGE
uniform sampler2D leaf_tex : filter_linear_mipmap, repeat_enable;
#endif
varying vec3 v_col;
varying vec3 v_nrm;
#ifdef FOLIAGE
varying vec3 v_wp;
varying vec3 v_bn;
#endif

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 cam = INV_VIEW_MATRIX[3].xyz;
	float fade = 1.0 - smoothstep(fade_start, fade_end, distance(o, cam));
	float s = 0.0;
	if (fade > 0.0) { // past the fade end: skip the ground lookups (the whole instance takes this branch)
		vec4 m = ground_masks(o.xz, o.y);
		float kill = max(max(m.y, m.z), max(m.x, m.w) * kill_soft);
		s = fade * (1.0 - smoothstep(0.35, 0.75, kill));
	}
	if (s <= 0.0) {
		// Faded out or folded away: collapse to the root point (zero-area triangles, as before)
		// without the sway and colour lookups.
		VERTEX = o;
		v_col = vec3(0.0);
		v_nrm = vec3(0.0, 1.0, 0.0);
		NORMAL = v_nrm;
#ifdef FOLIAGE
		v_wp = o;
		v_bn = v_nrm;
#endif
	} else {
	vec3 local = (VERTEX - o) * s;
	float h01 = UV.y;
	float gust = textureLod(noise_tex, o.xz / 90.0 - wind_dir * TIME * 0.045, 0.0).r;
	float wave = sin(TIME * (1.4 + wind * 1.6) + dot(o.xz, vec2(0.21, 0.17)) + UV.x * 2.5);
	float bend = (wind * (0.15 + gust * 0.85) + wave * 0.1 * (0.35 + wind)) * sway * h01 * h01;
#ifdef FOLIAGE
	v_wp = o + local; // rest pose: the leaf pattern rides on the swaying bush
#endif
	local.xz += wind_dir * bend * max(local.y, 0.0);
	local.y -= abs(bend) * bend * 0.25 * max(local.y, 0.0);
	// Downwash: blades pressed flat and outwards under a helicopter, buffeting fast.
	for (int wi = 0; wi < 2; wi++) {
		vec4 w = wi == 0 ? wash0 : wash1;
		if (w.w > 0.0) {
			vec2 dv = o.xz - w.xy;
			float dl = length(dv);
			float k = w.w * (1.0 - smoothstep(w.z * 0.3, w.z, dl));
			if (k > 0.0) {
				float buf = 0.75 + 0.25 * sin(TIME * 23.0 + dl * 1.7 + UV.x * 6.0);
				vec2 dir = dl > 0.01 ? dv / dl : wind_dir;
				float hy = max(local.y, 0.0);
				local.xz += dir * hy * k * 1.1 * buf;
				local.y = mix(local.y, local.y * 0.35, k * buf);
			}
		}
	}
	float flat_k = 0.0;
	if (ground_tint > 0.5 && all(greaterThanEqual(o.xz, trample_box.xy)) && all(lessThanEqual(o.xz, trample_box.zw))) {
		// Laid over along a vehicle's path: blades bent down and pushed out, darker and crushed.
		flat_k = textureLod(trample_tex, o.xz / map_size, 0.0).r;
		if (flat_k > 0.0) {
			float hy = max(local.y, 0.0);
			vec2 ld = normalize(vec2(sin(UV.x * 31.0 + o.x), cos(UV.x * 17.0 + o.z)));
			local.xz += ld * hy * flat_k * 0.9;
			local.y = mix(local.y, local.y * 0.18, flat_k);
		}
	}
	VERTEX = o + local;
	vec3 base = ground_tint > 0.5 ? grass_tint(o.xz, forest_at(o.xz)) : COLOR.rgb;
	if (ground_tint > 0.5) {
		base *= mix(1.0, 0.72, flat_k);
		base *= mix(0.85, 1.2, h01) * (0.9 + 0.2 * UV.x);
		base = mix(base, base * vec3(1.15, 1.08, 0.8), h01 * h01 * 0.6); // sun-bleached tips
	}
	v_col = base * cloud_shade(o.xz, TIME);
#ifdef FOLIAGE
	v_bn = NORMAL;
#endif
	v_nrm = normalize(mix(NORMAL, vec3(0.0, 1.0, 0.0), normal_up));
	NORMAL = v_nrm;
	}
}

void fragment() {
	// Same normal on both faces of a blade (cull is off; Godot would flip it on the back face
	// and blades seen from behind would go black).
	vec3 n = v_nrm;
	vec3 col = v_col * albedo_gain;
#ifdef FOLIAGE
	// Bushes: the trees' foliage look, cheaper (two planar noise reads): soft leaf mottling and
	// relief faded by the pixel footprint, and a ragged leafy outline instead of a smooth ball.
	float fp = length(fwidth(v_wp));
	float fl = 1.0 - smoothstep(0.03, 0.1, fp);
	vec4 lobe = texture(noise_tex, v_wp.xz * 0.5 + v_wp.y * vec2(0.3, -0.2));
	vec4 lc = texture(leaf_tex, (v_wp.xz + v_wp.y * vec2(0.6, -0.4)) * 0.75);
	float body = smoothstep(0.0, 0.7, lc.r);
	col *= mix(0.84, 1.1, smoothstep(0.1, 0.9, lobe.r) * 0.55 + lc.g * 0.45) * mix(0.7, 1.05, body);
	vec2 nb = (lobe.ba - 0.5) * 0.9 + (lc.ba - 0.5) * 2.2 * fl;
	n = normalize(n + vec3(nb.x, 0.0, nb.y));
	float c = abs(dot(normalize(v_bn), normalize(CAMERA_POSITION_WORLD - v_wp)));
	if (mix(lobe.g, lc.r * 0.7 + lobe.g * 0.5, fl) < smoothstep(0.55, 1.0, sqrt(1.0 - c * c)) * 0.8) {
		discard;
	}
	if (!FRONT_FACING) {
		// Inner leaves seen through a gap (cull is off): shaded foliage, not the black back side.
		n = normalize(CAMERA_POSITION_WORLD - v_wp);
		col *= 0.55;
	}
	AO = mix(0.85, mix(0.62, 1.0, body), fl);
	AO_LIGHT_AFFECT = 0.25;
#endif
	NORMAL = normalize((VIEW_MATRIX * vec4(n, 0.0)).xyz);
	ALBEDO = col;
	ROUGHNESS = 0.88;
	SPECULAR = 0.25;
}
)";

// Trees: vertex colours (linear, with baked AO) times the instance tint (brightness and the
// variant's hue); COLOR.a = sway weight (0 at the root). Broadleaf lobes carry their unit direction
// (UV, UV2.x; UV2.y = 1 on lobes). The fragment adds soft multi-scale leaf mottling from the
// mipmapped noise texture (no procedural cells: those gave hard scale-like borders and aliased),
// faded by the pixel footprint, and tears the lobe rims into ragged leafy edges with small gaps.
// The mottling averages to 1, so the full models and the far LODs (same shader) match in tone.
// light() wraps the light smoothly round the crown, lets it shine through thin foliage, keeps
// foliage shadows soft and at night adds a cold moon sheen on the canopy tops.
// Near/far LOD swap per tree around `lod_dist` without a screen-door: inside the band both are drawn,
// the far LOD grows in inside the full crown, then the full crown sinks into it and drops out.
// Phase 6: trees knocked over by blasts (DPLook::knock_trees). lean_tex holds per cell the lean of
// its trees (xz, 0.5 = upright), read only inside lean_box (metres). The tree turns about its foot.
#define TREE_LEAN_GLSL                                                                                   \
	"uniform sampler2D lean_tex : hint_default_black, filter_nearest, repeat_disable;\n"                   \
	"uniform vec4 lean_box = vec4(1e9, 1e9, -1e9, -1e9);\n"                                             \
	"uniform float lean_map = 768.0;\n"                                                                 \
	"vec3 lean_rot(vec3 p, vec3 k, float c, float s) { return p * c + cross(k, p) * s + k * dot(k, p) * (1.0 - c); }\n" \
	"float tree_lean(vec3 o, out vec3 axis) {\n"                                                        \
	"	axis = vec3(1.0, 0.0, 0.0);\n"                                                                     \
	"	if (any(lessThan(o.xz, lean_box.xy)) || any(greaterThan(o.xz, lean_box.zw))) { return 0.0; }\n"   \
	"	vec2 ln = textureLod(lean_tex, o.xz / lean_map, 0.0).rg * 2.0 - 1.0;\n"                            \
	"	float amt = length(ln);\n"                                                                         \
	"	if (amt < 0.03) { return 0.0; }\n"                                                                 \
	"	ln /= amt;\n"                                                                                      \
	"	axis = vec3(ln.y, 0.0, -ln.x);\n"                                                                  \
	"	return min(amt, 1.0) * 1.42;\n"                                                                    \
	"}\n"

const char *TREE_PROXY_SHADER = "shader_type spatial;\nrender_mode world_vertex_coords, unshaded;\n" TREE_LEAN_GLSL R"(
void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 axis;
	float a = tree_lean(o, axis);
	if (a > 0.0) {
		VERTEX = o + lean_rot(VERTEX - o, axis, cos(a), sin(a));
	}
}
void fragment() {
	ALBEDO = vec3(1.0);
}
)";

const char *TREE_SHADER = "shader_type spatial;\nrender_mode world_vertex_coords;\n" TREE_LEAN_GLSL R"(
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D leaf_tex : filter_linear_mipmap, repeat_enable;
uniform vec2 wind_dir = vec2(1.0, 0.0);
uniform float wind = 0.5;
uniform float albedo_gain = 1.7;
uniform float lod_dist = 120.0; // camera distance of the near -> far LOD swap
uniform float lod_band = 6.0; // swap width per tree
uniform float lod_spread = 18.0; // per-tree offset range of the swap distance (staggers the swap)
uniform float lod_side = 0.0; // 0 the full model, 1 the far LOD
uniform float night = 0.0;
varying vec3 v_col;
varying vec3 v_wp;
varying vec3 v_wn;
varying vec3 v_cn; // lobe direction (world); zero off the lobes
varying float v_far; // 0 near .. 1 far (narrower sun-shadow range in light())

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	float sc = length(MODEL_MATRIX[1].xyz);
	float hsh = fract(sin(dot(o.xz, vec2(12.9898, 78.233))) * 43758.5453);
	float d = distance(CAMERA_POSITION_WORLD, o) + (hsh - 0.5) * lod_spread;
	float t = clamp((d - lod_dist) / lod_band + 0.5, 0.0, 1.0);
	v_far = max(smoothstep(55.0, 130.0, d), lod_side * 0.6);
	float k = lod_side > 0.5 ? mix(0.8, 1.0, smoothstep(0.0, 0.55, t)) : mix(1.0, 0.86, smoothstep(0.45, 1.0, t));
	vec3 pivot = o + vec3(0.0, 4.4 * sc, 0.0);
	vec3 v = pivot + (VERTEX - pivot) * k;
	float w = COLOR.a;
	// Gusts and swing are slow and small: a crown edge that moves every frame reads as flicker.
	float gust = textureLod(noise_tex, o.xz / 120.0 - wind_dir * TIME * 0.02, 0.0).r;
	float ph = TIME * (0.6 + wind * 0.6) + dot(o.xz, vec2(0.13, 0.09));
	float bend = (wind * (0.15 + gust * 0.3) + sin(ph) * 0.02 * (0.4 + wind)) * w;
	// Leaf flutter: small and slow (fast per-vertex jitter made crown edges crawl, i.e. flicker).
	float flutter = sin(TIME * 1.6 + dot(o.xz, vec2(0.7, 0.4)) + dot(VERTEX - o, vec3(0.9, 1.3, 0.7))) * 0.005 * w * (0.3 + wind);
	v.xz += wind_dir * bend + vec2(flutter, -flutter * 0.7);
	bool gone = lod_side > 0.5 ? t <= 0.0 : t >= 1.0;
	vec3 lax;
	float la = tree_lean(o, lax);
	if (la > 0.0) {
		// Knocked over (phase 6): turned about its foot, no more sway.
		float lc = cos(la), ls = sin(la);
		v = o + lean_rot(v - o - vec3(wind_dir.x, 0.0, wind_dir.y) * bend, lax, lc, ls);
		NORMAL = lean_rot(NORMAL, lax, lc, ls);
	}
	// Texture space is the rest pose: the leaf pattern rides on the swaying crown instead of swimming.
	v_wp = VERTEX;
	VERTEX = gone ? o : v; // swapped out: collapse (no raster work)
	v_wn = NORMAL;
	v_col = COLOR.rgb;
	v_cn = mat3(MODEL_MATRIX) * vec3(UV.x, UV2.x, UV.y) * UV2.y;
}

void fragment() {
	vec3 nw = normalize(v_wn);
	vec3 bw = pow(abs(nw), vec3(4.0));
	bw /= (bw.x + bw.y + bw.z);
	// Metres per pixel: leaf relief fades out before it gets small enough to shimmer.
	float fp = length(fwidth(v_wp));
	float fl = 1.0 - smoothstep(0.03, 0.1, fp);
	// Leaf masses (~0.6 m, value noise) and leaf clusters (soft domes, 1.7 m tile), three ways.
	vec3 pn = v_wp * 0.2 + vec3(0.31, 0.17, 0.57);
	vec4 lobe = texture(noise_tex, pn.zy) * bw.x + texture(noise_tex, pn.xz) * bw.y + texture(noise_tex, pn.xy) * bw.z;
	vec3 pl = v_wp * 0.6;
	vec4 lx = texture(leaf_tex, pl.zy), ly = texture(leaf_tex, pl.xz), lz = texture(leaf_tex, pl.xy);
	vec4 lc = lx * bw.x + ly * bw.y + lz * bw.z;
	float h = lc.r; // 0 in the gaps between clusters
	float tone = smoothstep(0.1, 0.9, lobe.r) * 0.55 + lc.g * 0.45;
	float body = smoothstep(0.0, 0.7, h);
	vec3 col = v_col * albedo_gain * mix(0.74, 1.04, tone) * mix(0.6, 1.0, body);
	// Cluster relief: each plane's normal map turned into world space, faded with the footprint.
	vec2 nx = lx.ba - 0.5, ny = ly.ba - 0.5, nz = lz.ba - 0.5;
	vec3 off = vec3(0.0, nx.y, nx.x) * bw.x + vec3(ny.x, 0.0, ny.y) * bw.y + vec3(nz.x, nz.y, 0.0) * bw.z;
	vec2 nl = lobe.ba - 0.5;
	nw = normalize(nw + off * 2.2 * fl + vec3(nl.x, 0.0, nl.y) * 0.45);
	if (dot(v_cn, v_cn) > 1e-4) {
		// Ragged lobe rims: towards a lobe's outline the gaps between leaf clusters open up (the
		// darker clumps and core show through), so the clumps lose their polygon outline.
		float c = abs(dot(normalize(v_cn), normalize(CAMERA_POSITION_WORLD - v_wp)));
		float r = sqrt(1.0 - c * c); // projected distance from the lobe centre (0 centre, 1 outline)
		float e = mix(lobe.g, h * 0.7 + lobe.g * 0.5, fl);
		if (e < smoothstep(0.55, 1.0, r) * 0.8) {
			discard;
		}
		col *= mix(1.0, 0.8, smoothstep(0.6, 1.0, r)); // rims turn into the shade of the crown
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(nw, 0.0)).xyz);
	ALBEDO = col;
	AO = mix(mix(0.85, 1.0, tone), mix(0.62, 1.0, body), fl);
	AO_LIGHT_AFFECT = 0.25;
	ROUGHNESS = 0.9;
	SPECULAR = 0.25;
}

// Forward+ passes LIGHT_COLOR with the PI factor of its BRDFs; Compatibility does not (measured:
// the same light() came out ~3x darker there), so the normalisation differs per renderer.
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
#define LIGHT_NORM 1.0
#else
#define LIGHT_NORM (1.0 / PI)
#endif

void light() {
	float ndl = dot(NORMAL, LIGHT);
	// Smooth wrap (half-Lambert squared): light reaches round the crown, no terminator to alias.
	float wrap = ndl * 0.5 + 0.5;
	wrap *= wrap;
	float att = ATTENUATION;
	if (LIGHT_IS_DIRECTIONAL) {
		// Foliage shadows stay soft and never black (light leaks through gaps between clumps); the
		// shallower range also keeps the soft-shadow filter's grain off the crowns. Far away (coarser
		// shadow splits, the far LOD) the range narrows further: the grain read as dotted shadows on
		// distant pines (phase 5).
		att = mix(mix(0.3, 0.68, v_far), 1.0, att);
	}
	// Thin foliage glows when lit from behind.
	float back = pow(clamp(dot(VIEW, -LIGHT), 0.0, 1.0), 3.0) * 0.35 + clamp(-ndl, 0.0, 1.0) * 0.12;
	vec3 l = LIGHT_COLOR * att * LIGHT_NORM;
	DIFFUSE_LIGHT += l * (wrap + back * vec3(0.85, 1.0, 0.55));
	if (LIGHT_IS_DIRECTIONAL && night > 0.0) {
		// Moonlit canopy tops: a cold blue-grey sheen independent of the dark leaf albedo, so forest
		// edges read as shapes at night; shaded and inner foliage keeps its darkness.
		// Written through DIFFUSE_LIGHT divided by the albedo (the renderer multiplies it back), so it
		// comes out the same in Forward+ and Compatibility (their specular paths scale differently).
		float top = clamp(ndl, 0.0, 1.0);
		vec3 sheen = vec3(0.72, 0.84, 1.0) * (top * top * att * att * 0.035 * night);
		DIFFUSE_LIGHT += l * (wrap * 0.25 * night + sheen / max(ALBEDO, vec3(0.02)));
	}
}
)";

// Water: depth from the terrain height map (no depth texture, so both renderers agree), murky
// green-brown shallows to dark deep water, two scrolling detail-normal layers for the sun/moon
// glint, and a broken foam line that breathes along the shore.
const char *WATER_SHADER = R"(
shader_type spatial;
render_mode blend_mix, cull_disabled, depth_draw_opaque;
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D heights : filter_linear, repeat_disable;
uniform float water_level = -0.25;
uniform float corners = 257.0;
uniform float cell = 2.0;
uniform float day = 1.0;
uniform vec3 sky_col = vec3(0.3, 0.34, 0.37);
varying vec3 v_wpos;

vec3 lin3(vec3 c) { return c * c * (c * 0.305306 + 0.682171) + c * 0.012523; }

// Cubic B-spline height from four bilinear taps: bilinear heights bent the shoreline (and the
// foam drawn along it) into kinks at every 2 m grid corner, visible close up (phase 5).
vec4 bspline(float v) {
	vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v;
	vec4 s = n * n * n;
	float x = s.x, y = s.y - 4.0 * s.x, z = s.z - 4.0 * s.y + 6.0 * s.x;
	return vec4(x, y, z, 6.0 - x - y - z) * (1.0 / 6.0);
}
float height_smooth(vec2 coord) { // coord in texels (corner i at i + 0.5)
	vec2 tc = coord - 0.5;
	vec2 f = fract(tc);
	tc -= f;
	vec4 xc = bspline(f.x), yc = bspline(f.y);
	vec4 c = tc.xxyy + vec2(-0.5, 1.5).xyxy;
	vec4 sw = vec4(xc.xz + xc.yw, yc.xz + yc.yw);
	vec4 o = (c + vec4(xc.yw, yc.yw) / sw) / corners;
	float s0 = texture(heights, o.xz).r, s1 = texture(heights, o.yz).r, s2 = texture(heights, o.xw).r, s3 = texture(heights, o.yw).r;
	float sx = sw.x / (sw.x + sw.y), sy = sw.z / (sw.z + sw.w);
	return mix(mix(s3, s2, sx), mix(s1, s0, sx), sy);
}

void vertex() {
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec2 xz = v_wpos.xz;
	float ground = height_smooth(xz / cell + 0.5);
	float depth = max(water_level - ground, 0.0);
	vec2 flow = vec2(0.018, 0.011);
	vec2 n1 = texture(noise_tex, xz / 7.0 + TIME * flow).ba - 0.5;
	vec2 n2 = texture(noise_tex, xz / 2.9 - TIME * flow * 1.7 + vec2(0.4, 0.1)).ba - 0.5;
	vec2 dn = (n1 * 0.6 + n2 * 0.4) * 0.5;
	vec3 nw = normalize(vec3(dn.x, 1.0, dn.y));
	NORMAL = normalize((VIEW_MATRIX * vec4(nw, 0.0)).xyz);
	float dk = smoothstep(0.0, 1.4, depth);
	vec3 col = mix(lin3(vec3(0.25, 0.29, 0.23)), lin3(vec3(0.10, 0.17, 0.19)), dk);
	float a = mix(0.42, 0.9, dk);
	// Shore foam: depth warped by two noise scales (the 2 m height grid must not show as straight
	// segments), a soft gradient towards the shore, ripples lapping in, torn into lace by noise.
	float fn = texture(noise_tex, xz / 2.2 + TIME * vec2(0.012, -0.016)).r;
	// Lace from a coarser, mip-filtered noise and wide ramps: soft clouds of foam, no small sharp curls.
	float fn2 = texture(noise_tex, xz / 1.7 - TIME * vec2(0.021, 0.013)).g;
	float fd = depth + (fn - 0.5) * 0.22 + (fn2 - 0.5) * 0.07;
	float shore = 1.0 - smoothstep(0.0, 0.6, fd);
	float wave = 0.5 + 0.5 * sin(fd * 14.0 - TIME * 1.5 + fn * 5.0);
	float lace = smoothstep(0.3, 0.95, fn2 * 0.6 + wave * 0.4 + shore * 0.2);
	float edge = (1.0 - smoothstep(0.0, 0.14, fd)) * smoothstep(0.25, 0.8, fn2);
	float foam = clamp(shore * shore * lace * 0.9 + edge * 0.5, 0.0, 1.0);
	col = mix(col, lin3(vec3(0.68, 0.68, 0.64)), foam * 0.8);
	// The waterline itself fades in over the first centimetres (no hard cut against the bank).
	a *= smoothstep(-0.02, 0.12, fd);
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 4.0);
	// Cheap sky reflection (the background is a flat colour, so there is little to reflect).
	EMISSION = sky_col * (0.08 + 0.5 * fres) * (1.0 - foam);
	ALBEDO = col;
	ALPHA = clamp(max(a, foam * 0.75 * smoothstep(-0.02, 0.06, fd)) + fres * 0.25 * a, 0.0, 1.0);
	ROUGHNESS = mix(0.05, 0.6, foam);
	SPECULAR = 0.6;
}
)";

// Weathering overlay (next_pass of the house-style building materials): multiplies the lit
// surface by grime splashed up from the ground (height above the terrain from the height map),
// rain streaks on walls and a triplanar mottle, so flat palette colours read as used material.
// Never brightens, never changes hue much: the palette stays.
const char *GRIME_SHADER = R"(
shader_type spatial;
render_mode blend_mul, unshaded, depth_draw_never, fog_disabled, shadows_disabled;
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D heights : filter_linear, repeat_disable;
uniform float corners = 257.0;
uniform float cell = 2.0;
uniform float strength = 1.0;
varying vec3 v_wpos;
varying vec3 v_wn;

void vertex() {
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wn = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	float ground = texture(heights, (v_wpos.xz / cell + 0.5) / corners).r;
	float hb = v_wpos.y - ground;
	vec3 bw = pow(abs(v_wn), vec3(4.0));
	bw /= (bw.x + bw.y + bw.z);
	vec2 px = v_wpos.zy, py = v_wpos.xz, pz = v_wpos.xy;
	float n = texture(noise_tex, px / 3.0).r * bw.x + texture(noise_tex, py / 3.0).r * bw.y + texture(noise_tex, pz / 3.0).r * bw.z;
	float fine = texture(noise_tex, px / 0.8).g * bw.x + texture(noise_tex, py / 0.8).g * bw.y + texture(noise_tex, pz / 0.8).g * bw.z;
	float side = 1.0 - bw.y;
	float base = 1.0 - smoothstep(0.02, 0.35 + n * 0.6, hb);
	float run = texture(noise_tex, vec2((v_wpos.x + v_wpos.z) / 1.4, v_wpos.y / 10.0)).g;
	float streak = smoothstep(0.58, 0.82, run) * side * smoothstep(0.3, 1.5, hb);
	float k = 1.0 - base * 0.42 - streak * 0.14;
	k *= 0.9 + 0.16 * fine;
	vec3 tint = mix(vec3(1.0), vec3(0.93, 0.88, 0.8), base);
	ALBEDO = mix(vec3(1.0), vec3(k) * tint, strength);
}
)";

Ref<ShaderMaterial> make_shader(const String &code) {
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(code);
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	return m;
}

// ---------------------------------------------------------------- noise

uint32_t mix32(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

float hash01(uint32_t h) { return static_cast<float>(mix32(h) & 0xFFFFFFu) / 16777215.0f; }

float lattice(int x, int y, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	return hash01(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ seed * 83492791u);
}

// Tiling value noise on [0,1)^2 with `period` lattice cells per tile.
float vnoise(float u, float v, int period, uint32_t seed) {
	const float x = u * static_cast<float>(period), y = v * static_cast<float>(period);
	const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
	const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
	const float sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
	const float a = lattice(xi, yi, period, seed), b = lattice(xi + 1, yi, period, seed);
	const float c = lattice(xi, yi + 1, period, seed), d = lattice(xi + 1, yi + 1, period, seed);
	return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

float fbm(float u, float v, int period, int octaves, uint32_t seed) {
	float s = 0.0f, amp = 0.5f, norm = 0.0f;
	for (int i = 0; i < octaves; ++i) {
		s += amp * vnoise(u, v, period << i, seed + static_cast<uint32_t>(i) * 101u);
		norm += amp;
		amp *= 0.5f;
	}
	return s / norm;
}

Ref<ImageTexture> make_noise_texture() {
	const int N = 512;
	std::vector<float> r(N * N), g(N * N), hgt(N * N);
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			const float u = static_cast<float>(x) / N, v = static_cast<float>(y) / N;
			const int i = y * N + x;
			// fbm clusters round 0.5: stretch so thresholds in the shaders have range.
			r[i] = std::clamp((fbm(u, v, 8, 5, 11u) - 0.5f) * 1.9f + 0.5f, 0.0f, 1.0f);
			g[i] = std::clamp((fbm(u, v, 8, 5, 23u) - 0.5f) * 1.9f + 0.5f, 0.0f, 1.0f);
			hgt[i] = fbm(u, v, 16, 4, 37u);
		}
	}
	PackedByteArray bytes;
	bytes.resize(N * N * 4);
	uint8_t *p = bytes.ptrw();
	const float k = 9.0f; // detail normal strength
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			const int i = y * N + x;
			const float dx = hgt[y * N + (x + 1) % N] - hgt[y * N + (x + N - 1) % N];
			const float dy = hgt[((y + 1) % N) * N + x] - hgt[((y + N - 1) % N) * N + x];
			Vector3 n(-dx * k * N / 64.0f, 1.0f, -dy * k * N / 64.0f);
			n = n.normalized();
			p[i * 4 + 0] = static_cast<uint8_t>(r[i] * 255.0f + 0.5f);
			p[i * 4 + 1] = static_cast<uint8_t>(g[i] * 255.0f + 0.5f);
			p[i * 4 + 2] = static_cast<uint8_t>(std::clamp(n.x * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
			p[i * 4 + 3] = static_cast<uint8_t>(std::clamp(n.z * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
	}
	Ref<Image> img = Image::create_from_data(N, N, false, Image::FORMAT_RGBA8, bytes);
	img->generate_mipmaps();
	return ImageTexture::create_from_image(img);
}

// Leaf clusters (256 px tile): overlapping soft domes of two sizes (big clusters and small leaf
// bunches), combined by max so neighbours meet in soft valleys instead of drawn borders.
// r = height (0 in the gaps), g = tone (per-dome shade blended by height, no hard switch at the
// valleys), b, a = normal x/z of the height. Mipmapped: far away it averages out, nothing shimmers.
Ref<ImageTexture> make_leaf_texture() {
	const int N = 256;
	std::vector<float> hgt(N * N, 0.0f), tw(N * N, 0.0f), ws(N * N, 0.0f);
	auto domes = [&](int count, float r0, float r1, uint32_t seed) {
		for (int d = 0; d < count; ++d) {
			const uint32_t ud = static_cast<uint32_t>(d);
			const float cx = hash01(seed + ud * 3u) * N, cy = hash01(seed + ud * 3u + 1u) * N;
			const float r = r0 + (r1 - r0) * hash01(seed + ud * 3u + 2u);
			const float a = 0.65f + 0.35f * hash01(seed * 7u + ud);
			const float tone = hash01(seed * 13u + ud);
			const int ir = static_cast<int>(std::ceil(r));
			for (int y = -ir; y <= ir; ++y) {
				for (int x = -ir; x <= ir; ++x) {
					const float dx = std::floor(cx) + static_cast<float>(x) - cx, dy = std::floor(cy) + static_cast<float>(y) - cy;
					const float q = 1.0f - (dx * dx + dy * dy) / (r * r);
					if (q <= 0.0f) {
						continue;
					}
					const int px = ((static_cast<int>(cx) + x) % N + N) % N, py = ((static_cast<int>(cy) + y) % N + N) % N;
					const size_t i = static_cast<size_t>(py * N + px);
					const float h = a * std::sqrt(q);
					hgt[i] = std::max(hgt[i], h);
					const float w = h * h * h * h;
					tw[i] += w * tone;
					ws[i] += w;
				}
			}
		}
	};
	domes(60, 16.0f, 30.0f, 101u);
	domes(260, 6.0f, 13.0f, 977u);
	PackedByteArray bytes;
	bytes.resize(N * N * 4);
	uint8_t *p = bytes.ptrw();
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			const size_t i = static_cast<size_t>(y * N + x);
			const float dx = hgt[static_cast<size_t>(y * N + (x + 1) % N)] - hgt[static_cast<size_t>(y * N + (x + N - 1) % N)];
			const float dy = hgt[static_cast<size_t>(((y + 1) % N) * N + x)] - hgt[static_cast<size_t>(((y + N - 1) % N) * N + x)];
			Vector3 n(-dx * 4.0f, 1.0f, -dy * 4.0f);
			n = n.normalized();
			const float tone = ws[i] > 1e-6f ? tw[i] / ws[i] : 0.5f;
			p[i * 4 + 0] = static_cast<uint8_t>(std::clamp(hgt[i], 0.0f, 1.0f) * 255.0f + 0.5f);
			p[i * 4 + 1] = static_cast<uint8_t>(tone * 255.0f + 0.5f);
			p[i * 4 + 2] = static_cast<uint8_t>(std::clamp(n.x * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
			p[i * 4 + 3] = static_cast<uint8_t>(std::clamp(n.z * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
	}
	Ref<Image> img = Image::create_from_data(N, N, false, Image::FORMAT_RGBA8, bytes);
	img->generate_mipmaps();
	return ImageTexture::create_from_image(img);
}

// ---------------------------------------------------------------- meshes

Color lin(uint32_t rgb, float a = 1.0f) {
	return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, a)
			.srgb_to_linear();
}

Color scale_rgb(const Color &c, float k) { return Color(c.r * k, c.g * k, c.b * k, c.a); }

// Indexed mesh builder with smooth normals. tri() fixes the winding from the intended outward
// direction (Godot: clockwise front faces).
struct MB {
	PackedVector3Array v, n;
	PackedColorArray c;
	PackedVector2Array uv, uv2;
	PackedInt32Array idx;
	bool has_uv2 = false;
	int add(const Vector3 &p, const Vector3 &nn, const Color &col, const Vector2 &u = Vector2(), const Vector2 &u2 = Vector2()) {
		v.push_back(p);
		n.push_back(nn.normalized());
		c.push_back(col);
		uv.push_back(u);
		uv2.push_back(u2);
		return static_cast<int>(v.size()) - 1;
	}
	void tri(int a, int b, int d, const Vector3 &out) {
		const Vector3 cr = (v[b] - v[a]).cross(v[d] - v[a]);
		if (cr.dot(out) > 0.0f) {
			std::swap(b, d);
		}
		idx.push_back(a);
		idx.push_back(b);
		idx.push_back(d);
	}
	void tri_n(int a, int b, int d) { tri(a, b, d, n[a] + n[b] + n[d]); }
	Ref<ArrayMesh> build(const Ref<Material> &mat) const {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_NORMAL] = n;
		arrays[Mesh::ARRAY_COLOR] = c;
		arrays[Mesh::ARRAY_TEX_UV] = uv;
		if (has_uv2) {
			arrays[Mesh::ARRAY_TEX_UV2] = uv2;
		}
		arrays[Mesh::ARRAY_INDEX] = idx;
		Ref<ArrayMesh> m;
		m.instantiate();
		m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		if (mat.is_valid()) {
			m->surface_set_material(0, mat);
		}
		return m;
	}
};

// Unit icosphere (subdivided `sub` times): positions on the sphere and triangles.
void icosphere(int sub, std::vector<Vector3> &pts, std::vector<int> &tris) {
	const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
	pts = { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t }, { 0, -1, -t }, { 0, 1, -t },
		{ t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } };
	for (Vector3 &p : pts) {
		p = p.normalized();
	}
	tris = { 0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3, 9, 4, 3, 4, 2,
		3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1 };
	for (int s = 0; s < sub; ++s) {
		std::map<uint64_t, int> mid;
		auto midpoint = [&](int a, int b) {
			const uint64_t key = (static_cast<uint64_t>(std::min(a, b)) << 32) | static_cast<uint64_t>(std::max(a, b));
			auto it = mid.find(key);
			if (it != mid.end()) {
				return it->second;
			}
			pts.push_back(((pts[a] + pts[b]) * 0.5f).normalized());
			const int i = static_cast<int>(pts.size()) - 1;
			mid[key] = i;
			return i;
		};
		std::vector<int> out;
		for (size_t i = 0; i < tris.size(); i += 3) {
			const int a = tris[i], b = tris[i + 1], c = tris[i + 2];
			const int ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
			const int nt[12] = { a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca };
			out.insert(out.end(), nt, nt + 12);
		}
		tris.swap(out);
	}
}

// Lumpy blob: icosphere jittered by `lump`, scaled by `r` (x, y, z radii) at `c`. Colour from
// `col_fn(local unit position)`; normals blend the blob normal with the direction from `crown`
// (one soft volume instead of separate balls). alpha = sway weight from `sway_fn(y)`. `vjit`: random
// shade per vertex (small on foliage lobes: per-vertex blotches read as facets). `lobe`: foliage
// lobe, writes its own unit direction to UV (x, z) and UV2 (y, 1) for the tree shader's ragged rims.
template <typename ColFn, typename SwayFn>
void blob(MB &mb, const Vector3 &c, const Vector3 &r, float lump, uint32_t seed, int sub, const Vector3 &crown, ColFn col_fn, SwayFn sway_fn,
		float vjit = 0.28f, bool lobe = false) {
	std::vector<Vector3> pts;
	std::vector<int> tris;
	icosphere(sub, pts, tris);
	const int base = static_cast<int>(mb.v.size());
	for (size_t i = 0; i < pts.size(); ++i) {
		const Vector3 &u = pts[i];
		const float j = 1.0f + lump * (hash01(seed * 977u + static_cast<uint32_t>(i) * 131u) - 0.5f);
		const Vector3 p = c + Vector3(u.x * r.x, u.y * r.y, u.z * r.z) * j;
		Vector3 to_crown = p - crown;
		if (to_crown.length_squared() < 1e-6f) {
			to_crown = u;
		}
		const Vector3 nn = (u.normalized() * 0.4f + to_crown.normalized() * 0.6f + Vector3(0, 0.2f, 0)).normalized();
		Color col = scale_rgb(col_fn(u), 1.0f + vjit * (hash01(seed * 389u + static_cast<uint32_t>(i) * 7u) - 0.5f));
		col.a = sway_fn(p.y);
		if (lobe) {
			mb.has_uv2 = true;
			mb.add(p, nn, col, Vector2(u.x, u.z), Vector2(u.y, 1.0f));
		} else {
			mb.add(p, nn, col);
		}
	}
	for (size_t i = 0; i < tris.size(); i += 3) {
		const int a = base + tris[i], b = base + tris[i + 1], d = base + tris[i + 2];
		const Vector3 centre = (mb.v[a] + mb.v[b] + mb.v[d]) / 3.0f;
		mb.tri(a, b, d, centre - c);
	}
}

// Tapered trunk: n-sided, radius r0 at y0 to r1 at y1. Colour darker at the root.
void trunk(MB &mb, float y0, float y1, float r0, float r1, int n, const Color &col, float h_total) {
	const int base = static_cast<int>(mb.v.size());
	for (int ring = 0; ring < 2; ++ring) {
		const float y = ring ? y1 : y0, r = ring ? r1 : r0;
		for (int i = 0; i < n; ++i) {
			const float a = static_cast<float>(i) / n * 6.2831853f;
			const Vector3 d(std::cos(a), 0, std::sin(a));
			Color cc = scale_rgb(col, ring ? 1.0f : 0.7f);
			cc.a = std::clamp(y / h_total, 0.0f, 1.0f) * 0.4f;
			mb.add(Vector3(d.x * r, y, d.z * r), d, cc);
		}
	}
	for (int i = 0; i < n; ++i) {
		const int j = (i + 1) % n;
		const Vector3 out = mb.n[base + i] + mb.n[base + j];
		mb.tri(base + i, base + j, base + n + j, out);
		mb.tri(base + i, base + n + j, base + n + i, out);
	}
}

// Shared foliage palette (linear). Every variant is built from it and gets its hue from the instance
// colour (rebuild_trees), so the far LODs, built from the same palette with the same shading rules,
// match the full models exactly and the LOD swap never changes a tree's colour.
Color pine_dark() { return lin(0x1E2C1B); }
Color pine_mid() { return lin(0x34492A); }
Color pine_tip() { return lin(0x617C45); }
Color leaf_low() { return lin(0x25331C); }
Color leaf_mid() { return lin(0x3D542F); }
Color leaf_top() { return lin(0x4F6636); }

// Tree variant sizes (height, crown radius) and the reference the shadow proxies are built for.
constexpr float PINE_REF_H = 6.0f, PINE_REF_R = 1.8f, BROAD_REF_H = 6.9f, BROAD_REF_R = 2.25f;
float pine_h(int v) { return 6.0f + 0.8f * static_cast<float>(v); }
float pine_r(int v) { return 1.8f + 0.2f * static_cast<float>(v % 2); }
float broad_h(int v) { return 6.2f + 0.7f * static_cast<float>(v); }
float broad_r(int v) { return 2.0f + 0.25f * static_cast<float>(v); }

float sway_at(float y, float h) { return std::pow(std::clamp(y / h, 0.0f, 1.0f), 1.5f); }

// One drooping pine tier: K branches as a star-shaped skirt. Each branch is a ridge from the tier's
// top at the trunk, arching out and drooping to its tip; the notches between branches sit higher and
// further in (dark inner needles). Tips light, notches and underside dark (vertex AO); `shade`
// darkens whole lower tiers (shadowed by the ones above). 4 tris per branch, 6 with the underside.
void pine_tier(MB &mb, float y_top, float y_tip, float r, int K, float yaw0, uint32_t seed, float h, float shade, bool under) {
	auto col = [&](const Color &c, float k, float y) {
		Color o = scale_rgb(c, k * shade);
		o.a = sway_at(y, h);
		return o;
	};
	const float drop = y_top - y_tip;
	const int A = mb.add(Vector3(0, y_top, 0), Vector3(0, 1, 0), col(pine_mid().lerp(pine_tip(), 0.35f), 0.95f, y_top));
	std::vector<int> M(static_cast<size_t>(K)), T(static_cast<size_t>(K)), N(static_cast<size_t>(K));
	for (int i = 0; i < K; ++i) {
		const uint32_t ui = static_cast<uint32_t>(i);
		const float a = yaw0 + (static_cast<float>(i) + (hash01(seed * 17u + ui) - 0.5f) * 0.35f) / static_cast<float>(K) * 6.2831853f;
		const Vector3 d(std::cos(a), 0, std::sin(a));
		const float rr = r * (0.84f + 0.32f * hash01(seed * 31u + ui));
		const float ty = y_tip - r * 0.14f * hash01(seed * 7u + ui);
		const Vector3 cone_n = (d * drop + Vector3(0, rr, 0)).normalized();
		const float tk = 0.88f + 0.26f * hash01(seed * 13u + ui);
		const Vector3 mid = d * (rr * 0.5f) + Vector3(0, y_top - drop * 0.36f, 0);
		M[static_cast<size_t>(i)] = mb.add(mid, cone_n + Vector3(0, 0.35f, 0), col(pine_mid(), tk, mid.y));
		const Vector3 tip = d * rr + Vector3(0, ty, 0);
		T[static_cast<size_t>(i)] = mb.add(tip, cone_n + d * 0.45f, col(pine_tip(), tk, tip.y));
		const float an = a + 3.14159265f / static_cast<float>(K);
		const Vector3 dn(std::cos(an), 0, std::sin(an));
		const Vector3 notch = dn * (rr * 0.5f) + Vector3(0, y_top - drop * 0.58f, 0);
		N[static_cast<size_t>(i)] = mb.add(notch, (dn * drop + Vector3(0, rr, 0)).normalized(), col(pine_dark(), 0.9f, notch.y));
	}
	for (int i = 0; i < K; ++i) {
		const size_t c = static_cast<size_t>(i), p = static_cast<size_t>((i + K - 1) % K);
		mb.tri_n(A, M[c], N[c]);
		mb.tri_n(M[c], T[c], N[c]);
		mb.tri_n(A, N[p], M[c]);
		mb.tri_n(M[c], N[p], T[c]);
	}
	if (under) {
		const int U = mb.add(Vector3(0, y_tip + drop * 0.35f, 0), Vector3(0, -1, 0), col(pine_dark(), 0.45f, y_tip));
		for (int i = 0; i < K; ++i) {
			const size_t c = static_cast<size_t>(i), p = static_cast<size_t>((i + K - 1) % K);
			mb.tri(T[c], N[c], U, Vector3(0, -1, 0));
			mb.tri(N[p], T[c], U, Vector3(0, -1, 0));
		}
	}
}

// Pine (spruce/fir): trunk and 6-7 tiers of drooping branches, wide and dark low, narrow and light
// at the spire. ~330 tris. `tiers`/`K` scale down for the far LOD with the same shape and colours.
void pine_crown(MB &mb, float h, float R, int tiers, int K, uint32_t seed, bool under) {
	for (int l = 0; l < tiers; ++l) {
		const float t = static_cast<float>(l) / static_cast<float>(tiers - 1);
		const float y_tip = h * (0.16f + 0.66f * t);
		const float drop = h * (0.27f - 0.11f * t);
		const float r = R * (1.0f - 0.8f * t) * (0.9f + 0.2f * hash01(seed + static_cast<uint32_t>(l)));
		const float shade = 0.74f + 0.34f * t;
		const int k = t > 0.75f ? std::max(5, K - 2) : K;
		pine_tier(mb, std::min(y_tip + drop, h), y_tip, r, k, hash01(seed * 3u + static_cast<uint32_t>(l)) * 6.2831853f,
				seed * 101u + static_cast<uint32_t>(l), h, shade, under && t < 0.8f);
	}
}

Ref<ArrayMesh> make_pine(int variant, const Ref<Material> &mat) {
	MB mb;
	const uint32_t seed = 1000u + static_cast<uint32_t>(variant) * 7919u;
	const float h = pine_h(variant);
	const float R = pine_r(variant);
	trunk(mb, -0.3f, h * 0.7f, 0.17f, 0.06f, 6, lin(0x4A3B2C), h);
	pine_crown(mb, h, R, 6 + (variant == 1 ? 1 : 0), 8, seed, true);
	return mb.build(mat);
}

// Broadleaf crown: a dark core and many small faceted clumps on an ellipsoid shell (flatter below),
// each with its own shade (upper and outer clumps lighter, lower and inner ones darker: vertex AO)
// and a small hue jitter. Silhouette reads as layered foliage, not a ball.
void broad_crown(MB &mb, const Vector3 &C, float R, int clumps, uint32_t seed, float h, float clump_scale = 1.0f) {
	auto sway = [h](float y) { return sway_at(y, h); };
	blob(mb, C, Vector3(R * 0.62f, R * 0.48f, R * 0.62f), 0.3f, seed, 0, C,
			[](const Vector3 &u) { return scale_rgb(leaf_low(), 0.75f + 0.2f * (u.y * 0.5f + 0.5f)); }, sway);
	for (int c = 0; c < clumps; ++c) {
		const uint32_t uc = static_cast<uint32_t>(c);
		float y = 1.0f - 2.0f * (static_cast<float>(c) + 0.5f) / static_cast<float>(clumps);
		y = y * 0.8f + 0.15f; // fewer clumps underneath
		const float az = static_cast<float>(c) * 2.39996f + hash01(seed * 5u + uc) * 0.7f;
		const float rxz = std::sqrt(std::max(0.0f, 1.0f - y * y));
		const Vector3 dir(std::cos(az) * rxz, y, std::sin(az) * rxz);
		const float dist = 0.6f + 0.22f * hash01(seed * 7u + uc);
		const Vector3 cc = C + Vector3(dir.x * R, dir.y * R * 0.75f, dir.z * R) * dist;
		const float rr = R * (0.3f + 0.13f * hash01(seed * 11u + uc)) * clump_scale;
		const float up = std::clamp(dir.y * 0.5f + 0.5f, 0.0f, 1.0f);
		// Value varies more between clumps than within one (the shader adds the soft leaf mottling).
		const float shade = (0.62f + 0.36f * up) * (0.8f + 0.4f * hash01(seed * 13u + uc));
		const float hue = hash01(seed * 17u + uc) - 0.5f; // + yellower, - bluer
		auto col = [&](const Vector3 &u) {
			const float k = std::clamp(u.y * 0.5f + 0.5f, 0.0f, 1.0f);
			Color c0 = leaf_low().lerp(leaf_mid(), k).lerp(leaf_top(), k * k * up);
			c0 = Color(c0.r * (1.0f + hue * 0.25f), c0.g, c0.b * (1.0f - hue * 0.3f), 1.0f);
			return scale_rgb(c0, shade);
		};
		blob(mb, cc, Vector3(rr, rr * 0.85f, rr), 0.5f, seed + uc * 31u, 0, C, col, sway, 0.08f, true);
	}
}

// Broadleaf: trunk, three limbs and a crown of ~20 clumps (~470 tris).
Ref<ArrayMesh> make_broadleaf(int variant, const Ref<Material> &mat) {
	MB mb;
	const uint32_t seed = 5000u + static_cast<uint32_t>(variant) * 104729u;
	const float h = broad_h(variant);
	const float R = broad_r(variant);
	const Color bark = lin(0x4D4235);
	trunk(mb, -0.3f, h * 0.62f, 0.22f, 0.1f, 7, bark, h);
	const Vector3 crown(0.0f, h * 0.66f, 0.0f);
	broad_crown(mb, crown, R, 18 + (variant % 2) * 4, seed, h);
	for (int b = 0; b < 3; ++b) {
		// Limbs from the trunk into the crown (seen through gaps between clumps).
		const float a = static_cast<float>(b) * 2.1f + hash01(seed + static_cast<uint32_t>(b)) * 0.8f;
		const Vector3 a0(0, h * 0.45f, 0), a1 = crown + Vector3(std::cos(a) * R * 0.55f, R * 0.1f, std::sin(a) * R * 0.55f);
		const Vector3 d = (a1 - a0).normalized();
		Vector3 sd = d.cross(Vector3(0, 1, 0));
		if (sd.length_squared() < 1e-4f) {
			sd = Vector3(1, 0, 0);
		}
		sd = sd.normalized() * 0.07f;
		const Vector3 up = sd.cross(d).normalized() * 0.07f;
		Color cb = bark;
		cb.a = 0.3f;
		const int i0 = mb.add(a0 - sd - up, -sd - up, cb), i1 = mb.add(a0 + sd - up, sd - up, cb), i2 = mb.add(a0 + up, up, cb);
		const int j0 = mb.add(a1 - sd * 0.5f - up * 0.5f, -sd - up, cb), j1 = mb.add(a1 + sd * 0.5f - up * 0.5f, sd - up, cb),
				  j2 = mb.add(a1 + up * 0.5f, up, cb);
		const int ia[3] = { i0, i1, i2 }, ja[3] = { j0, j1, j2 };
		for (int k = 0; k < 3; ++k) {
			const int m = (k + 1) % 3;
			const Vector3 out = mb.n[ia[k]] + mb.n[ia[m]];
			mb.tri(ia[k], ia[m], ja[m], out);
			mb.tri(ia[k], ja[m], ja[k], out);
		}
	}
	return mb.build(mat);
}

// Far LODs (one per tree type, beyond the preset's tree_lod distance): the same crown builders with
// fewer tiers/branches/clumps, same palette and shading rules, so colours match the full models.
Ref<ArrayMesh> make_pine_lod(const Ref<Material> &mat) {
	MB mb;
	pine_crown(mb, 6.8f, 1.9f, 3, 6, 1777u, false);
	return mb.build(mat);
}

Ref<ArrayMesh> make_broad_lod(const Ref<Material> &mat) {
	MB mb;
	const float h = 6.9f, R = 2.25f;
	broad_crown(mb, Vector3(0.0f, h * 0.66f, 0.0f), R, 10, 4242u, h, 1.22f); // fewer, larger clumps: same cover
	return mb.build(mat);
}

// Shadow proxies (cast only). Kept well inside the visible crowns (~70 % of the crown radius at
// every height, tip below the tree's tip), so a tree's own proxy never shades the sunlit side of its
// crown: a proxy surface close to or outside the crown gave jagged, dotted self-shadow on the crowns
// (the old pine proxy reached 7.9 m over 6 m pines). Built for a reference tree (pine h 6 m, R 1.8;
// broadleaf h 6.9 m, R 2.25) and stretched per variant by the instance transform (proxy_xf).
// Pine: two stacked cones (a tiered shadow); broadleaf: one lumpy ball and a stem.

Ref<ArrayMesh> make_pine_proxy(const Ref<Material> &mat) {
	MB mb;
	const int n = 7;
	const float ys[2] = { 1.0f, 3.0f }, tops[2] = { 4.3f, 5.5f }, rs[2] = { 1.4f, 0.85f };
	for (int l = 0; l < 2; ++l) {
		const int base = static_cast<int>(mb.v.size());
		const int apex = mb.add(Vector3(0, tops[l], 0), Vector3(0, 1, 0), Color(1, 1, 1));
		for (int i = 0; i < n; ++i) {
			const float a = static_cast<float>(i) / n * 6.2831853f + static_cast<float>(l) * 0.45f;
			mb.add(Vector3(std::cos(a) * rs[l], ys[l], std::sin(a) * rs[l]), Vector3(std::cos(a), 0.5f, std::sin(a)), Color(1, 1, 1));
		}
		const int c = mb.add(Vector3(0, ys[l], 0), Vector3(0, -1, 0), Color(1, 1, 1));
		for (int i = 0; i < n; ++i) {
			const int a = base + 1 + i, b = base + 1 + (i + 1) % n;
			mb.tri(a, b, apex, mb.n[a] + mb.n[b]);
			mb.tri(a, b, c, Vector3(0, -1, 0));
		}
	}
	return mb.build(mat);
}

Ref<ArrayMesh> make_broad_proxy(const Ref<Material> &mat) {
	MB mb;
	auto col = [](const Vector3 &) { return Color(1, 1, 1); };
	auto sway = [](float) { return 0.0f; };
	const float cy = BROAD_REF_H * 0.66f;
	blob(mb, Vector3(0, cy, 0), Vector3(1.85f, 1.35f, 1.85f), 0.2f, 1u, 0, Vector3(0, cy, 0), col, sway);
	// Thin trunk box (2 quads, crossing) so the shadow has a stem.
	const Color w(1, 1, 1);
	for (int k = 0; k < 2; ++k) {
		const Vector3 sv = k ? Vector3(0.12f, 0, 0) : Vector3(0, 0, 0.12f);
		const Vector3 nrm = k ? Vector3(0, 0, 1) : Vector3(1, 0, 0);
		const int a = mb.add(-sv, nrm, w), b = mb.add(sv, nrm, w), c = mb.add(sv + Vector3(0, cy - 0.6f, 0), nrm, w), d = mb.add(-sv + Vector3(0, cy - 0.6f, 0), nrm, w);
		mb.tri(a, b, c, nrm);
		mb.tri(a, c, d, nrm);
	}
	return mb.build(mat);
}

// Grass tuft: `blades` curved blades leaning outwards, ~0.45 m tall at scale 1. Normals up (the
// shader blends them further up so tufts light like the ground under them).
Ref<ArrayMesh> make_tuft(const Ref<Material> &mat) {
	MB mb;
	const int blades = 8;
	for (int b = 0; b < blades; ++b) {
		const float rnd = hash01(4242u + static_cast<uint32_t>(b) * 97u);
		const float a = static_cast<float>(b) / blades * 6.2831853f + rnd * 0.9f;
		const Vector3 d(std::cos(a), 0, std::sin(a));
		const Vector3 side(-d.z, 0, d.x);
		const float r0 = 0.04f + 0.12f * hash01(4242u + static_cast<uint32_t>(b) * 131u);
		const float hh = 0.32f + 0.22f * hash01(4242u + static_cast<uint32_t>(b) * 173u);
		const float lean = 0.25f + 0.35f * rnd;
		const float wdt = 0.05f;
		const Vector3 root = d * r0;
		const Vector3 mid = root + d * (hh * lean * 0.35f) + Vector3(0, hh * 0.55f, 0);
		const Vector3 tip = root + d * (hh * lean) + Vector3(0, hh, 0);
		const Vector3 up(0, 1, 0);
		const Color c(1, 1, 1);
		const int i0 = mb.add(root - side * wdt, up, c, Vector2(rnd, 0.0f));
		const int i1 = mb.add(root + side * wdt, up, c, Vector2(rnd, 0.0f));
		const int i2 = mb.add(mid - side * wdt * 0.7f, up, c, Vector2(rnd, 0.55f));
		const int i3 = mb.add(mid + side * wdt * 0.7f, up, c, Vector2(rnd, 0.55f));
		const int i4 = mb.add(tip, up, c, Vector2(rnd, 1.0f));
		const Vector3 face = -d; // cull is off; any consistent winding
		mb.tri(i0, i1, i3, face);
		mb.tri(i0, i3, i2, face);
		mb.tri(i2, i3, i4, face);
	}
	return mb.build(mat);
}

Ref<ArrayMesh> make_bush(const Ref<Material> &mat) {
	MB mb;
	const Color top = lin(0x56653A), low = lin(0x24301B);
	auto sway = [](float y) { return std::clamp(y / 1.1f, 0.0f, 1.0f); };
	const Vector3 centre(0, 0.45f, 0);
	const Vector3 cs[3] = { Vector3(0, 0.45f, 0), Vector3(0.42f, 0.32f, 0.15f), Vector3(-0.3f, 0.3f, -0.32f) };
	const float rs[3] = { 0.55f, 0.4f, 0.42f };
	for (int b = 0; b < 3; ++b) {
		auto col = [&](const Vector3 &u) {
			const float k = std::clamp(u.y * 0.5f + 0.5f, 0.0f, 1.0f);
			return low.lerp(top, k);
		};
		blob(mb, cs[b], Vector3(rs[b], rs[b] * 0.8f, rs[b]), 0.4f, 77u + static_cast<uint32_t>(b) * 13u, 1, centre, col, sway);
	}
	// UV.y carries the sway weight for the clutter shader.
	for (int64_t i = 0; i < mb.v.size(); ++i) {
		mb.uv.set(i, Vector2(0.5f, mb.c[i].a));
	}
	return mb.build(mat);
}

Ref<ArrayMesh> make_rock(const Ref<Material> &mat) {
	MB mb;
	const Color a = lin(0x55544F), b = lin(0x3A3936);
	auto col = [&](const Vector3 &u) { return b.lerp(a, std::clamp(u.y * 0.5f + 0.6f, 0.0f, 1.0f)); };
	auto sway = [](float) { return 0.0f; };
	blob(mb, Vector3(0, 0.12f, 0), Vector3(0.5f, 0.32f, 0.42f), 0.55f, 9u, 1, Vector3(0, 0.12f, 0), col, sway);
	return mb.build(mat);
}

// Writes a 3x4 transform (rotation about Y, uniform scale s, per-axis stretch) into p.
void put_xf(float *p, float yaw, float s, float sy, const Vector3 &o) {
	const float c = std::cos(yaw), sn = std::sin(yaw);
	p[0] = c * s;
	p[1] = 0.0f;
	p[2] = sn * s;
	p[3] = o.x;
	p[4] = 0.0f;
	p[5] = s * sy;
	p[6] = 0.0f;
	p[7] = o.y;
	p[8] = -sn * s;
	p[9] = 0.0f;
	p[10] = c * s;
	p[11] = o.z;
}

struct Preset {
	float grass_per_cell;
	float grass_fade0, grass_fade1;
	float clutter_fade0, clutter_fade1;
	bool vol_fog;
	int vol_size, vol_depth;
	bool ssao;
	int ssao_quality; // RenderingServer::EnvironmentSSAOQuality
	bool ssil;
	float shadow_dist;
	bool four_splits;
	int shadow_atlas;
	int soft_quality; // RenderingServer::ShadowQuality (1 soft very low .. 3 soft medium)
	int msaa; // Viewport::MSAA
	bool fxaa;
	float scale3d;
	float tree_lod; // m from the camera to a chunk centre where trees switch to the far LOD
};

const Preset PRESETS[4] = {
	// Low: sparse short-range grass, no volumetrics/SSAO, 2 shadow splits, FSR at 77 %.
	{ 3.0f, 50.0f, 70.0f, 80.0f, 110.0f, false, 64, 64, false, 0, false, 90.0f, false, 2048, 1, 0, true, 0.77f, 75.0f },
	// Medium: half-density grass, lighter fog volume, half-size SSAO, FXAA.
	{ 5.0f, 80.0f, 105.0f, 120.0f, 160.0f, true, 64, 64, true, 1, false, 115.0f, true, 4096, 2, 0, true, 1.0f, 95.0f },
	// High (default, 1080p / RTX 3060): full grass, fog volume, SSAO + SSIL, MSAA 2x.
	{ 8.0f, 110.0f, 145.0f, 170.0f, 220.0f, true, 64, 96, true, 2, true, 135.0f, true, 4096, 2, 1, false, 1.0f, 120.0f },
	// Ultra: dense long-range grass, finer fog, high SSAO/SSIL, 8k shadow atlas, MSAA 4x.
	{ 12.0f, 160.0f, 210.0f, 230.0f, 300.0f, true, 96, 128, true, 3, true, 170.0f, true, 8192, 3, 2, false, 1.0f, 170.0f },
};

// Per-tree near/far LOD swap: crossfade width plus the spread of the per-tree offset (m), and what
// the chunk visibility ranges must add on each side to cover them.
constexpr float TREE_FADE = 6.0f, TREE_SPREAD = 18.0f, TREE_BAND = (TREE_FADE + TREE_SPREAD) * 0.5f;

// Moon light share in the night fog volume (lamps and searchlights: 1).
constexpr float MOON_FOG = 0.9f;
constexpr float FOG_DENSITY = 0.028f; // night ground fog at full night (was 0.04)
const Color FOG_ALBEDO(0.88f, 0.9f, 0.86f);

bool forward_plus() {
	RenderingServer *rs = RenderingServer::get_singleton();
	return rs && rs->get_current_rendering_method() != String("gl_compatibility");
}

} // namespace

// ---------------------------------------------------------------- setup

void DPLook::init() {
	if (inited_) {
		return;
	}
	inited_ = true;
	sn_wash_[0] = StringName("wash0");
	sn_wash_[1] = StringName("wash1");
	noise_tex_ = make_noise_texture();
	leaf_tex_ = make_leaf_texture();
	m_terrain_ = make_shader(String(TERRAIN_SHADER_HEAD) + GROUND_COMMON + TERRAIN_SHADER_BODY);
	m_terrain_->set_shader_parameter("noise_tex", noise_tex_);
	m_water_ = make_shader(WATER_SHADER);
	m_water_->set_shader_parameter("noise_tex", noise_tex_);
	m_water_->set_render_priority(1);
	const String clutter = String(CLUTTER_SHADER_HEAD) + GROUND_COMMON + CLUTTER_SHADER_BODY;
	m_grass_ = make_shader(clutter);
	m_bush_ = make_shader(String(CLUTTER_SHADER_HEAD) + "#define FOLIAGE\n" + GROUND_COMMON + CLUTTER_SHADER_BODY);
	m_bush_->set_shader_parameter("sway", 0.25f);
	m_bush_->set_shader_parameter("ground_tint", 0.0f);
	m_bush_->set_shader_parameter("kill_soft", 0.0f);
	m_bush_->set_shader_parameter("normal_up", 0.2f);
	m_rock_ = make_shader(clutter);
	m_rock_->set_shader_parameter("sway", 0.0f);
	m_rock_->set_shader_parameter("ground_tint", 0.0f);
	m_rock_->set_shader_parameter("kill_soft", 0.0f);
	m_rock_->set_shader_parameter("normal_up", 0.0f);
	for (const Ref<ShaderMaterial> &m : { m_grass_, m_bush_, m_rock_ }) {
		m->set_shader_parameter("noise_tex", noise_tex_);
	}
	m_grime_ = make_shader(GRIME_SHADER);
	m_grime_->set_shader_parameter("noise_tex", noise_tex_);
	m_grime_->set_shader_parameter("heights", flat_heights());
	m_tree_ = make_shader(TREE_SHADER);
	m_tree_->set_shader_parameter("noise_tex", noise_tex_);
	m_tree_->set_shader_parameter("leaf_tex", leaf_tex_);
	m_tree_lod_mat_ = make_shader(TREE_SHADER);
	m_tree_lod_mat_->set_shader_parameter("noise_tex", noise_tex_);
	m_tree_lod_mat_->set_shader_parameter("leaf_tex", leaf_tex_);
	m_bush_->set_shader_parameter("leaf_tex", leaf_tex_);
	m_tree_lod_mat_->set_shader_parameter("lod_side", 1.0f);

	grass_mesh_ = make_tuft(m_grass_);
	bush_mesh_ = make_bush(m_bush_);
	rock_mesh_ = make_rock(m_rock_);
	for (int v = 0; v < PINE_VARIANTS; ++v) {
		tree_mesh_[v] = make_pine(v, m_tree_);
	}
	for (int v = 0; v < BROAD_VARIANTS; ++v) {
		tree_mesh_[PINE_VARIANTS + v] = make_broadleaf(v, m_tree_);
	}
	tree_lod_[0] = make_pine_lod(m_tree_lod_mat_);
	tree_lod_[1] = make_broad_lod(m_tree_lod_mat_);
	m_tree_proxy_ = make_shader(TREE_PROXY_SHADER);
	tree_proxy_[0] = make_pine_proxy(m_tree_proxy_);
	tree_proxy_[1] = make_broad_proxy(m_tree_proxy_);
}

void DPLook::build(Node3D *parent, const dp::Game &g) {
	init();
	parent_ = parent;
	seed_ = g.seed;
	const dp::TerrainMap &t = g.terrain;
	chunks_x_ = (t.w + CHUNK - 1) / CHUNK;
	chunks_y_ = (t.h + CHUNK - 1) / CHUNK;
	chunks_.assign(static_cast<size_t>(chunks_x_ * chunks_y_), Chunk());

	// Biome map (one texel per cell) and corner heights for the water depth.
	fill_splat(g, false);
	{
		const int cw = t.w + 1, chh = t.h + 1;
		Ref<Image> img = Image::create_empty(cw, chh, false, Image::FORMAT_RH);
		for (int y = 0; y < chh; ++y) {
			for (int x = 0; x < cw; ++x) {
				img->set_pixel(x, y, Color(t.corner(x, y), 0, 0, 1));
			}
		}
		height_tex_ = ImageTexture::create_from_image(img);
	}
	const float map_m = static_cast<float>(t.w) * dp::CELL;
	for (const Ref<ShaderMaterial> &m : { m_terrain_, m_grass_, m_bush_, m_rock_ }) {
		m->set_shader_parameter("splat", splat_tex_);
		m->set_shader_parameter("map_size", map_m);
		m->set_shader_parameter("water_level", t.water_level);
	}
	m_water_->set_shader_parameter("heights", height_tex_);
	m_grime_->set_shader_parameter("heights", height_tex_);
	m_grime_->set_shader_parameter("corners", static_cast<float>(t.w + 1));
	m_grime_->set_shader_parameter("cell", dp::CELL);
	m_water_->set_shader_parameter("water_level", t.water_level);
	m_water_->set_shader_parameter("corners", static_cast<float>(t.w + 1));
	m_water_->set_shader_parameter("cell", dp::CELL);

	// Player roads (none yet in a new game; a loaded one may have some) and the trample map.
	road_img_.unref();
	had_roads_ = fill_roads(g);
	trample_w_ = static_cast<int>(map_m);
	trample_.assign(static_cast<size_t>(trample_w_) * static_cast<size_t>(trample_w_), 0);
	trample_live_ = 0;
	trample_dirty_ = false;
	tb_x0_ = tb_z0_ = 1;
	tb_x1_ = tb_z1_ = 0;
	sent_trample_box_ = Vector4(1e9f, 1e9f, -1e9f, -1e9f);
	m_grass_->set_shader_parameter("trample_box", sent_trample_box_);
	trample_acc_ = trample_up_ = 0.0f;
	{
		PackedByteArray tb;
		tb.resize(static_cast<int64_t>(trample_.size()));
		tb.fill(0);
		trample_img_ = Image::create_from_data(trample_w_, trample_w_, false, Image::FORMAT_R8, tb);
		trample_tex_ = ImageTexture::create_from_image(trample_img_);
		m_grass_->set_shader_parameter("trample_tex", trample_tex_);
	}
	// Phase 6 lean map: everything upright.
	lean_w_ = t.w;
	lean_.assign(static_cast<size_t>(lean_w_) * static_cast<size_t>(lean_w_) * 2u, 128);
	lb_x0_ = lb_z0_ = 1;
	lb_x1_ = lb_z1_ = 0;
	lean_dirty_ = false;
	lean_up_ = 0.0f;
	{
		PackedByteArray lb;
		lb.resize(static_cast<int64_t>(lean_.size()));
		lb.fill(128);
		lean_img_ = Image::create_from_data(lean_w_, lean_w_, false, Image::FORMAT_RG8, lb);
		lean_tex_ = ImageTexture::create_from_image(lean_img_);
		for (const Ref<ShaderMaterial> &m : { m_tree_, m_tree_lod_mat_, m_tree_proxy_ }) {
			m->set_shader_parameter("lean_tex", lean_tex_);
			m->set_shader_parameter("lean_map", map_m);
			m->set_shader_parameter("lean_box", Vector4(1e9f, 1e9f, -1e9f, -1e9f));
		}
	}
	build_grass(g);
	rebuild_trees(g);

	// Night ground fog: a box over the map whose density falls off with height, so searchlight
	// beams and lamps catch the air near the ground without veiling the high camera's view.
	fog_ = nullptr;
	fog_mat_.unref();
	if (forward_plus()) { // fog shaders do not exist in the Compatibility renderer
		fog_mat_.instantiate();
		fog_mat_->set_density(0.0f);
		// Phase 5: a bright, neutral albedo (the moon and the blue ambient tint the haze cold anyway),
		// thinner. With the old blue-grey albedo (0.62, 0.68, 0.78) at 0.04 the fog took ~15 % off the
		// open grass at night and turned it blue. Measured on open grass (fog / no fog): 0.85 -> 1.01.
		fog_mat_->set_albedo(FOG_ALBEDO);
		fog_mat_->set_height_falloff(0.12f);
		fog_mat_->set_edge_fade(0.05f);
		fog_ = memnew(FogVolume);
		fog_->set_name("NightFog");
		fog_->set_shape(RenderingServer::FOG_VOLUME_SHAPE_BOX);
		fog_->set_size(Vector3(map_m + 900.0f, 24.0f, map_m + 900.0f)); // over the forest skirt beyond the edge too
		fog_->set_position(Vector3(map_m * 0.5f, 9.0f, map_m * 0.5f));
		fog_->set_material(fog_mat_);
		parent->add_child(fog_);
	}
	sent_fog_ = -1.0f;
	sent_contrast_ = sent_saturation_ = -1.0f;
	sent_day_ = -1.0f;
	sent_wind_ = -1.0f;
	sent_wind_dir_ = 1e9f;
	vol_fog_on_ = -1;
}

Ref<ImageTexture> DPLook::flat_heights() {
	// Placeholder until the first map exists (materials are made before new_game).
	Ref<Image> img = Image::create_empty(2, 2, false, Image::FORMAT_RH);
	img->fill(Color(0, 0, 0, 1));
	return ImageTexture::create_from_image(img);
}

void DPLook::weather(const Ref<Material> &m) {
	init();
	if (m.is_valid()) {
		m->set_next_pass(m_grime_);
	}
}

void DPLook::fill_splat(const dp::Game &g, bool worn_only) {
	const dp::TerrainMap &t = g.terrain;
	const int W = t.w, H = t.h;
	const size_t n = static_cast<size_t>(W) * static_cast<size_t>(H);
	if (splat_bytes_.size() != static_cast<int64_t>(n * 4)) {
		splat_bytes_.resize(static_cast<int64_t>(n * 4));
		worn_only = false;
	}
	uint8_t *p = splat_bytes_.ptrw();
	if (!worn_only) {
		// Biome masks, softened by a [1 2 1] blur so bilinear filtering gives round contours
		// instead of cell staircases (the shader's noise warp breaks them up further).
		std::vector<float> ch[3];
		for (std::vector<float> &c : ch) {
			c.assign(n, 0.0f);
		}
		for (size_t i = 0; i < n; ++i) {
			const dp::Terrain tt = t.cells[i];
			ch[0][i] = tt == dp::Terrain::Forest ? 1.0f : 0.0f;
			ch[1][i] = (tt == dp::Terrain::Road || (i < t.bridge.size() && t.bridge[i])) ? 1.0f : 0.0f;
			ch[2][i] = tt == dp::Terrain::Sand ? 1.0f : 0.0f;
		}
		for (int k = 0; k < 3; ++k) {
			std::vector<float> tmp(n);
			for (int y = 0; y < H; ++y) {
				for (int x = 0; x < W; ++x) {
					const float l = ch[k][static_cast<size_t>(y * W + std::max(x - 1, 0))], r = ch[k][static_cast<size_t>(y * W + std::min(x + 1, W - 1))];
					tmp[static_cast<size_t>(y * W + x)] = (l + 2.0f * ch[k][static_cast<size_t>(y * W + x)] + r) * 0.25f;
				}
			}
			for (int y = 0; y < H; ++y) {
				for (int x = 0; x < W; ++x) {
					const float u = tmp[static_cast<size_t>(std::max(y - 1, 0) * W + x)], d = tmp[static_cast<size_t>(std::min(y + 1, H - 1) * W + x)];
					p[static_cast<size_t>(y * W + x) * 4 + static_cast<size_t>(k)] =
							static_cast<uint8_t>(std::clamp((u + 2.0f * tmp[static_cast<size_t>(y * W + x)] + d) * 0.25f, 0.0f, 1.0f) * 255.0f + 0.5f);
				}
			}
		}
	}
	// Worn ground: structures and dug trenches (255) and houses (230), then a soft ring of trampled earth round them
	// (value - 95 per cell step, two steps: a 4-neighbour max dilation applied twice). Only cells
	// within two steps of a changed source cell can change, so a structure change rewrites that
	// rectangle instead of the whole map.
	std::vector<uint8_t> src(n, 0);
	for (size_t i = 0; i < n; ++i) {
		if (i < g.struct_at.size() && g.struct_at[i] >= 0) {
			src[i] = 255;
		} else if (t.cells[i] == dp::Terrain::House) {
			src[i] = 230;
		} else if (g.trench_at(static_cast<int>(i)) == 2) {
			src[i] = 255; // a dug trench: bare earth, grass folds away (spoil ring round it)
		}
	}
	int x0 = 0, y0 = 0, x1 = W - 1, y1 = H - 1;
	if (worn_only && worn_src_.size() == n) {
		x0 = W, y0 = H, x1 = -1, y1 = -1;
		for (int y = 0; y < H; ++y) {
			const uint8_t *a = src.data() + static_cast<size_t>(y) * W, *b = worn_src_.data() + static_cast<size_t>(y) * W;
			if (std::equal(a, a + W, b)) {
				continue;
			}
			for (int x = 0; x < W; ++x) {
				if (a[x] != b[x]) {
					x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
				}
			}
		}
		if (x1 < 0) {
			return; // same footprint (e.g. a tier change): nothing to redraw
		}
		x0 = std::max(x0 - 2, 0), y0 = std::max(y0 - 2, 0), x1 = std::min(x1 + 2, W - 1), y1 = std::min(y1 + 2, H - 1);
	}
	worn_src_.swap(src);
	static constexpr int OFF[13][3] = { { 0, 0, 0 }, { -1, 0, 1 }, { 1, 0, 1 }, { 0, -1, 1 }, { 0, 1, 1 }, { -2, 0, 2 }, { 2, 0, 2 }, { 0, -2, 2 },
		{ 0, 2, 2 }, { -1, -1, 2 }, { 1, -1, 2 }, { -1, 1, 2 }, { 1, 1, 2 } };
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			int m = 0;
			for (const auto &o : OFF) {
				const int xx = x + o[0], yy = y + o[1];
				if (xx >= 0 && xx < W && yy >= 0 && yy < H) {
					m = std::max(m, static_cast<int>(worn_src_[static_cast<size_t>(yy * W + xx)]) - 95 * o[2]);
				}
			}
			p[static_cast<size_t>(y * W + x) * 4 + 3] = static_cast<uint8_t>(m);
		}
	}
	if (splat_img_.is_null() || splat_img_->get_width() != W || splat_img_->get_height() != H) {
		splat_img_ = Image::create_from_data(W, H, false, Image::FORMAT_RGBA8, splat_bytes_);
		splat_tex_ = ImageTexture::create_from_image(splat_img_);
	} else {
		splat_img_->set_data(W, H, false, Image::FORMAT_RGBA8, splat_bytes_);
		splat_tex_->update(splat_img_);
	}
	worn_rect_cells_ = (x1 - x0 + 1) * (y1 - y0 + 1);
}

// Player roads as distance fields at ROAD_RES texels per cell: for each texel near a laid cell, the
// distance to the drawn centre lines (half-segments from each road cell's centre towards every
// connected road / map-road neighbour; diagonals only on a clean diagonal), per kind. The shader
// draws the road surface, ruts, wheel paths and the frayed verge from it, so a 2 m strip gets soft,
// ragged edges at any zoom instead of a cell-stepped decal. Rebuilt only when roads change.
bool DPLook::fill_roads(const dp::Game &g) {
	const dp::TerrainMap &t = g.terrain;
	const int W = t.w, H = t.h, RW = W * ROAD_RES, RH = H * ROAD_RES;
	const std::vector<uint8_t> &r = g.roads();
	const size_t n = static_cast<size_t>(RW) * static_cast<size_t>(RH) * 4;
	if (road_bytes_.size() != static_cast<int64_t>(n)) {
		road_bytes_.resize(static_cast<int64_t>(n));
	}
	road_bytes_.fill(0);
	uint8_t *p = road_bytes_.ptrw();
	const bool any = r.size() == static_cast<size_t>(W * H) && std::any_of(r.begin(), r.end(), [](uint8_t v) { return v != 0; });
	if (any) {
		auto road = [&](int x, int y) -> int { return (x >= 0 && y >= 0 && x < W && y < H) ? r[static_cast<size_t>(y * W + x)] : 0; };
		auto map_road = [&](int x, int y) { return t.in_bounds(x, y) && t.at(x, y) == dp::Terrain::Road; };
		static const int DX[8] = { 1, -1, 0, 0, 1, -1, 1, -1 }, DY[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
		auto connects = [&](int x, int y, int d) {
			const int nx = x + DX[d], ny = y + DY[d];
			if (!road(nx, ny) && !map_road(nx, ny)) {
				return false;
			}
			if (d >= 4) {
				return !road(x + DX[d], y) && !road(x, y + DY[d]) && !map_road(x + DX[d], y) && !map_road(x, y + DY[d]);
			}
			return true;
		};
		constexpr float REACH = 2.5f; // metres covered by the field (road half width ~1 m + verge)
		const float step = dp::CELL / static_cast<float>(ROAD_RES);
		std::vector<uint8_t> done(static_cast<size_t>(W * H), 0);
		for (int y = 0; y < H; ++y) {
			for (int x = 0; x < W; ++x) {
				if (!road(x, y)) {
					continue;
				}
				for (int cy = std::max(0, y - 2); cy <= std::min(H - 1, y + 2); ++cy) {
					for (int cx = std::max(0, x - 2); cx <= std::min(W - 1, x + 2); ++cx) {
						uint8_t &dn = done[static_cast<size_t>(cy * W + cx)];
						if (dn) {
							continue;
						}
						dn = 1;
						for (int j = 0; j < ROAD_RES; ++j) {
							for (int i = 0; i < ROAD_RES; ++i) {
								const int tx = cx * ROAD_RES + i, ty = cy * ROAD_RES + j;
								const float px = static_cast<float>(tx) * step, py = static_cast<float>(ty) * step;
								float best[3] = { 1e9f, 1e9f, 1e9f };
								for (int qy = cy - 2; qy <= cy + 2; ++qy) {
									for (int qx = cx - 2; qx <= cx + 2; ++qx) {
										const int k = road(qx, qy);
										if (!k) {
											continue;
										}
										const float ax = (qx + 0.5f) * dp::CELL, ay = (qy + 0.5f) * dp::CELL;
										float b = (px - ax) * (px - ax) + (py - ay) * (py - ay);
										for (int d = 0; d < 8; ++d) {
											if (!connects(qx, qy, d)) {
												continue;
											}
											const float vx = DX[d] * dp::CELL * 0.5f, vy = DY[d] * dp::CELL * 0.5f;
											const float tt = std::clamp(((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
											const float ex = ax + vx * tt - px, ey = ay + vy * tt - py;
											b = std::min(b, ex * ex + ey * ey);
										}
										best[k] = std::min(best[k], b);
									}
								}
								uint8_t *o = p + (static_cast<size_t>(ty) * RW + tx) * 4;
								for (int k = 1; k <= 2; ++k) {
									const float v = 1.0f - std::sqrt(best[k]) / REACH;
									o[k - 1] = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
								}
							}
						}
					}
				}
				// Faded centre dash on straight one-cell asphalt runs (every other cell), as a per-cell
				// code (1 x, 2 y, 3 / 4 the diagonals) the shader draws the line from.
				if (road(x, y) != dp::ROAD_ROAD) {
					continue;
				}
				static const int PAIR[4][2] = { { 0, 1 }, { 2, 3 }, { 4, 7 }, { 5, 6 } };
				int links = 0, code = 0;
				for (int dd = 0; dd < 8; ++dd) {
					links += road(x + DX[dd], y + DY[dd]) ? 1 : 0;
				}
				for (int pp = 0; pp < 4 && links == 2; ++pp) {
					if (road(x + DX[PAIR[pp][0]], y + DY[PAIR[pp][0]]) >= dp::ROAD_ROAD && road(x + DX[PAIR[pp][1]], y + DY[PAIR[pp][1]]) >= dp::ROAD_ROAD) {
						code = pp + 1;
					}
				}
				const int along = code == 2 ? y : x;
				if (code == 0 || (along & 1)) {
					continue;
				}
				for (int j = 0; j < ROAD_RES; ++j) {
					for (int i = 0; i < ROAD_RES; ++i) {
						p[(static_cast<size_t>(y * ROAD_RES + j) * RW + static_cast<size_t>(x * ROAD_RES + i)) * 4 + 3] = static_cast<uint8_t>(code * 50);
					}
				}
			}
		}
	}
	// Box round every road cell plus the two cells the field reaches (and a texel of filtering).
	// Vector4, not Color: a Color sent to a vec4 uniform came out wrong (no road drawn at all).
	Vector4 box(1e9f, 1e9f, -1e9f, -1e9f);
	if (any) {
		for (int y = 0; y < H; ++y) {
			for (int x = 0; x < W; ++x) {
				if (r[static_cast<size_t>(y * W + x)]) {
					box.x = std::min(box.x, static_cast<float>(x - 3) * dp::CELL);
					box.y = std::min(box.y, static_cast<float>(y - 3) * dp::CELL);
					box.z = std::max(box.z, static_cast<float>(x + 4) * dp::CELL);
					box.w = std::max(box.w, static_cast<float>(y + 4) * dp::CELL);
				}
			}
		}
	}
	for (const Ref<ShaderMaterial> &m : { m_terrain_, m_grass_, m_bush_, m_rock_ }) {
		m->set_shader_parameter("road_box", box);
	}
	if (road_img_.is_null() || road_img_->get_width() != RW || road_img_->get_height() != RH) {
		road_img_ = Image::create_from_data(RW, RH, false, Image::FORMAT_RGBA8, road_bytes_);
		road_tex_ = ImageTexture::create_from_image(road_img_);
		for (const Ref<ShaderMaterial> &m : { m_terrain_, m_grass_, m_bush_, m_rock_ }) {
			m->set_shader_parameter("road_tex", road_tex_);
			m->set_shader_parameter("road_res", static_cast<float>(RW));
		}
	} else {
		road_img_->set_data(RW, RH, false, Image::FORMAT_RGBA8, road_bytes_);
		road_tex_->update(road_img_);
	}
	return any;
}

void DPLook::set_roads(const dp::Game &g) {
	if (!parent_) {
		return;
	}
	const bool had = had_roads_;
	if (!had && !std::any_of(g.roads().begin(), g.roads().end(), [](uint8_t v) { return v != 0; })) {
		return; // still no roads (new game): nothing to redraw
	}
	had_roads_ = fill_roads(g);
	rebuild_trees(g); // trees on and overhanging the new road go
}

void DPLook::trample(float x, float z, float r, float amount) {
	if (trample_w_ <= 0 || amount <= 0.0f) {
		return;
	}
	const int W = trample_w_;
	const int x0 = std::max(0, static_cast<int>(std::floor(x - r))), x1 = std::min(W - 1, static_cast<int>(std::floor(x + r)));
	const int z0 = std::max(0, static_cast<int>(std::floor(z - r))), z1 = std::min(W - 1, static_cast<int>(std::floor(z + r)));
	const uint8_t v = static_cast<uint8_t>(std::clamp(amount, 0.0f, 1.0f) * 255.0f);
	for (int zz = z0; zz <= z1; ++zz) {
		for (int xx = x0; xx <= x1; ++xx) {
			const float dx = static_cast<float>(xx) + 0.5f - x, dz = static_cast<float>(zz) + 0.5f - z;
			if (dx * dx + dz * dz > r * r) {
				continue;
			}
			uint8_t &c = trample_[static_cast<size_t>(zz * W + xx)];
			if (c < v) {
				trample_live_ += c == 0 ? 1 : 0;
				c = v;
				trample_dirty_ = true;
				if (tb_x0_ > tb_x1_) {
					tb_x0_ = tb_x1_ = xx;
					tb_z0_ = tb_z1_ = zz;
				}
				tb_x0_ = std::min(tb_x0_, xx);
				tb_x1_ = std::max(tb_x1_, xx);
				tb_z0_ = std::min(tb_z0_, zz);
				tb_z1_ = std::max(tb_z1_, zz);
			}
		}
	}
}

void DPLook::update_trample(float dt) {
	if (trample_w_ <= 0 || dt <= 0.0f) {
		return;
	}
	// Recovery: -2 per half second (255 -> 0 in about a minute), only while anything is pressed.
	trample_acc_ += dt;
	if (trample_acc_ >= 0.5f) {
		trample_acc_ = std::fmod(trample_acc_, 0.5f);
		if (trample_live_ > 0) {
			// Only the box of pressed texels; it empties once everything has sprung back.
			int live = 0;
			for (int zz = tb_z0_; zz <= tb_z1_; ++zz) {
				uint8_t *row = trample_.data() + static_cast<size_t>(zz) * static_cast<size_t>(trample_w_);
				for (int xx = tb_x0_; xx <= tb_x1_; ++xx) {
					uint8_t &c = row[xx];
					if (c) {
						c = c > 2 ? static_cast<uint8_t>(c - 2) : 0;
						live += c ? 1 : 0;
					}
				}
			}
			trample_live_ = live;
			trample_dirty_ = true;
			if (live == 0) {
				tb_x0_ = tb_z0_ = 1;
				tb_x1_ = tb_z1_ = 0;
			}
		}
	}
	trample_up_ += dt;
	if (trample_dirty_ && trample_up_ >= 0.25f) {
		trample_up_ = 0.0f;
		trample_dirty_ = false;
		PackedByteArray b;
		b.resize(static_cast<int64_t>(trample_.size()));
		std::copy(trample_.begin(), trample_.end(), b.ptrw());
		trample_img_->set_data(trample_w_, trample_w_, false, Image::FORMAT_R8, b);
		trample_tex_->update(trample_img_);
		// Shader box in metres, one texel of filtering margin.
		const Vector4 box = tb_x0_ > tb_x1_ ? Vector4(1e9f, 1e9f, -1e9f, -1e9f)
										  : Vector4(static_cast<float>(tb_x0_ - 1), static_cast<float>(tb_z0_ - 1), static_cast<float>(tb_x1_ + 2),
													static_cast<float>(tb_z1_ + 2));
		if (box != sent_trample_box_) {
			sent_trample_box_ = box;
			m_grass_->set_shader_parameter("trample_box", box);
		}
	}
}

int DPLook::knock_trees(const dp::Game &g, float x, float z, float r_full, float r_part) {
	const dp::TerrainMap &t = g.terrain;
	if (lean_w_ <= 0 || lean_w_ != t.w || t.h != t.w || r_part <= 0.0f) { // the lean map is square
		return 0;
	}
	const int c0x = std::max(0, static_cast<int>(std::floor((x - r_part) / dp::CELL)));
	const int c1x = std::min(t.w - 1, static_cast<int>(std::floor((x + r_part) / dp::CELL)));
	const int c0z = std::max(0, static_cast<int>(std::floor((z - r_part) / dp::CELL)));
	const int c1z = std::min(t.h - 1, static_cast<int>(std::floor((z + r_part) / dp::CELL)));
	int touched = 0;
	for (int cz = c0z; cz <= c1z; ++cz) {
		for (int cx = c0x; cx <= c1x; ++cx) {
			const float dx = (static_cast<float>(cx) + 0.5f) * dp::CELL - x, dz = (static_cast<float>(cz) + 0.5f) * dp::CELL - z;
			const float d = std::sqrt(dx * dx + dz * dz);
			if (d > r_part) {
				continue;
			}
			const int c = t.idx(cx, cz);
			auto it = std::lower_bound(t.trees.begin(), t.trees.end(), c, [](const dp::Tree &tr, int cell) { return tr.cell < cell; });
			bool any = false;
			for (; it != t.trees.end() && it->cell == c; ++it) {
				any = any || it->alive;
			}
			if (!any) {
				continue;
			}
			// Full fall inside r_full (a little scatter per cell), a lean of 0.35 .. 0.1 beyond it.
			const uint32_t hsh = static_cast<uint32_t>(c) * 2654435761u;
			const float jit = static_cast<float>(hsh >> 24) / 255.0f;
			const float amt = d <= r_full ? 0.85f + 0.15f * jit : 0.35f - 0.25f * (d - r_full) / std::max(0.01f, r_part - r_full);
			float ux = d > 0.01f ? dx / d : 1.0f, uz = d > 0.01f ? dz / d : 0.0f;
			const float ja = (jit - 0.5f) * 0.6f; // fall direction spread
			const float rx = ux * std::cos(ja) - uz * std::sin(ja), rz = ux * std::sin(ja) + uz * std::cos(ja);
			uint8_t *px = lean_.data() + static_cast<size_t>(c) * 2u;
			const float ox = (static_cast<float>(px[0]) - 128.0f) / 127.0f, oz = (static_cast<float>(px[1]) - 128.0f) / 127.0f;
			if (amt * amt <= ox * ox + oz * oz) {
				continue; // already leaning further
			}
			px[0] = static_cast<uint8_t>(std::clamp(128.0f + rx * amt * 127.0f, 0.0f, 255.0f));
			px[1] = static_cast<uint8_t>(std::clamp(128.0f + rz * amt * 127.0f, 0.0f, 255.0f));
			lb_x0_ = std::min(lb_x0_ > lb_x1_ ? cx : lb_x0_, cx);
			lb_z0_ = std::min(lb_z0_ > lb_z1_ ? cz : lb_z0_, cz);
			lb_x1_ = std::max(lb_x1_, cx);
			lb_z1_ = std::max(lb_z1_, cz);
			lean_dirty_ = true;
			++touched;
		}
	}
	return touched;
}

void DPLook::update_lean(float dt) {
	lean_up_ += std::max(0.0f, dt);
	if (!lean_dirty_ || lean_up_ < 0.25f || lean_tex_.is_null()) {
		return;
	}
	lean_up_ = 0.0f;
	lean_dirty_ = false;
	PackedByteArray b;
	b.resize(static_cast<int64_t>(lean_.size()));
	std::copy(lean_.begin(), lean_.end(), b.ptrw());
	lean_img_->set_data(lean_w_, lean_w_, false, Image::FORMAT_RG8, b);
	lean_tex_->update(lean_img_);
	// Box in metres (whole cells; nearest filtering needs no margin beyond the cells themselves).
	const Vector4 box(static_cast<float>(lb_x0_) * dp::CELL, static_cast<float>(lb_z0_) * dp::CELL, static_cast<float>(lb_x1_ + 1) * dp::CELL,
			static_cast<float>(lb_z1_ + 1) * dp::CELL);
	for (const Ref<ShaderMaterial> &m : { m_tree_, m_tree_lod_mat_, m_tree_proxy_ }) {
		m->set_shader_parameter("lean_box", box);
	}
}

void DPLook::structures_changed(const dp::Game &g) {
	if (!parent_ || splat_tex_.is_null()) {
		return;
	}
	fill_splat(g, true);
}

void DPLook::forest_cleared(const dp::Game &g, const int *cells, size_t n) {
	if (!parent_ || splat_tex_.is_null() || n == 0) {
		return;
	}
	const dp::TerrainMap &t = g.terrain;
	const int W = t.w, H = t.h;
	std::vector<uint8_t> dirty(chunks_.size(), 0);
	int x0 = W, y0 = H, x1 = -1, y1 = -1;
	for (size_t k = 0; k < n; ++k) {
		const int c = cells[k];
		if (c < 0 || c >= W * H) {
			continue;
		}
		const int x = c % W, y = c / W;
		x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
		// Grass tufts sit inside their cell; a tree's crown never leaves its chunk's batch box.
		dirty[static_cast<size_t>((y / CHUNK) * chunks_x_ + x / CHUNK)] = 1;
	}
	if (x1 < 0) {
		return;
	}
	// Forest channel of the biome map: the same [1 2 1] x [1 2 1] blur fill_splat applies (clamped at
	// the edges), recomputed only for the changed cells and their neighbours.
	uint8_t *p = splat_bytes_.ptrw();
	auto forest = [&](int x, int y) {
		x = std::clamp(x, 0, W - 1);
		y = std::clamp(y, 0, H - 1);
		return t.cells[static_cast<size_t>(y * W + x)] == dp::Terrain::Forest ? 1.0f : 0.0f;
	};
	for (int y = std::max(y0 - 1, 0); y <= std::min(y1 + 1, H - 1); ++y) {
		for (int x = std::max(x0 - 1, 0); x <= std::min(x1 + 1, W - 1); ++x) {
			// Horizontal pass, then vertical, with fill_splat's operations in fill_splat's order.
			auto row = [&](int yy) { return (forest(x - 1, yy) + 2.0f * forest(x, yy) + forest(x + 1, yy)) * 0.25f; };
			const float v = (row(y - 1) + 2.0f * row(y) + row(y + 1)) * 0.25f;
			p[static_cast<size_t>(y * W + x) * 4] = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
	}
	splat_img_->set_data(W, H, false, Image::FORMAT_RGBA8, splat_bytes_);
	splat_tex_->update(splat_img_);
	// Grass and clutter (forest has a third of the grass and more bushes) and the trees, per chunk.
	int nd = 0;
	for (int cy = 0; cy < chunks_y_; ++cy) {
		for (int cx = 0; cx < chunks_x_; ++cx) {
			if (dirty[static_cast<size_t>(cy * chunks_x_ + cx)]) {
				build_grass_chunk(g, cx, cy);
				++nd;
			}
		}
	}
	grass_instances_ = 0;
	for (const Chunk &ch : chunks_) {
		grass_instances_ += ch.grass_n;
	}
	rebuild_tree_chunks(g, &dirty); // calls apply_ranges for the new batches
	forest_chunks_ = nd;
}

MultiMeshInstance3D *DPLook::make_batch(Node3D *parent, const Ref<Mesh> &mesh, const PackedFloat32Array &buf, int count,
		bool colors, int cx, int cy, bool shadow_only, bool cast_shadow, MultiMeshInstance3D *reuse, int sub) {
	if (count <= 0) {
		if (reuse) {
			reuse->queue_free();
		}
		return nullptr;
	}
	Ref<MultiMesh> mm;
	mm.instantiate();
	mm->set_transform_format(MultiMesh::TRANSFORM_3D);
	mm->set_use_colors(colors);
	mm->set_mesh(mesh);
	mm->set_instance_count(count);
	mm->set_buffer(buf);
	MultiMeshInstance3D *inst = reuse;
	if (!inst) {
		inst = memnew(MultiMeshInstance3D);
		parent->add_child(inst);
	}
	inst->set_multimesh(mm);
	// Chunk bounds (instances never leave their 64 m chunk; trees reach 14 m up and sway < 1 m).
	const float s = static_cast<float>(CHUNK) * dp::CELL;
	float x0 = static_cast<float>(cx) * s, z0 = static_cast<float>(cy) * s, side = s;
	if (sub >= 0) {
		side = s / GRASS_SUB;
		x0 += static_cast<float>(sub % GRASS_SUB) * side;
		z0 += static_cast<float>(sub / GRASS_SUB) * side;
	}
	inst->set_custom_aabb(AABB(Vector3(x0 - 4.0f, -30.0f, z0 - 4.0f), Vector3(side + 8.0f, 80.0f, side + 8.0f)));
	inst->set_cast_shadows_setting(shadow_only ? GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY
											   : (cast_shadow ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF));
	return inst;
}

void DPLook::build_grass(const dp::Game &g) {
	if (!parent_) {
		return;
	}
	for (int cy = 0; cy < chunks_y_; ++cy) {
		for (int cx = 0; cx < chunks_x_; ++cx) {
			build_grass_chunk(g, cx, cy);
		}
	}
	grass_instances_ = 0;
	for (const Chunk &ch : chunks_) {
		grass_instances_ += ch.grass_n;
	}
	apply_ranges();
	apply_grass_uniforms();
}

void DPLook::build_grass_chunk(const dp::Game &g, int cx, int cy) {
	const dp::TerrainMap &t = g.terrain;
	const Preset &q = PRESETS[quality_];
	const float wl = t.water_level;
	Chunk &ch = chunks_[static_cast<size_t>(cy * chunks_x_ + cx)];
	std::vector<float> grass[GRASS_SUB * GRASS_SUB], bush, rock;
	constexpr int SUB_CELLS = CHUNK / GRASS_SUB;
	for (int y = cy * CHUNK; y < std::min(t.h, (cy + 1) * CHUNK); ++y) {
		for (int x = cx * CHUNK; x < std::min(t.w, (cx + 1) * CHUNK); ++x) {
			const dp::Terrain tt = t.at(x, y);
			if (tt == dp::Terrain::Water || tt == dp::Terrain::Road || tt == dp::Terrain::House) {
				continue;
			}
			const float c00 = t.corner(x, y), c10 = t.corner(x + 1, y), c01 = t.corner(x, y + 1), c11 = t.corner(x + 1, y + 1);
			const float lo = std::min(std::min(c00, c10), std::min(c01, c11));
			if (lo < wl + 0.05f) {
				continue;
			}
			const float slope = std::max(std::fabs(c10 - c00 + c11 - c01), std::fabs(c01 - c00 + c11 - c10)) * 0.5f / dp::CELL;
			const uint32_t cell_seed = static_cast<uint32_t>(y * t.w + x) * 2654435761u ^ static_cast<uint32_t>(seed_ * 40503u);
			float dens = q.grass_per_cell;
			if (tt == dp::Terrain::Forest) {
				dens *= 0.35f;
			} else if (tt == dp::Terrain::Sand) {
				dens *= 0.15f;
			}
			if (slope > 0.3f) {
				dens *= 0.2f; // rock
			}
			const int nt = static_cast<int>(dens) + (hash01(cell_seed) < dens - std::floor(dens) ? 1 : 0);
			std::vector<float> &gq = grass[((y - cy * CHUNK) / SUB_CELLS) * GRASS_SUB + (x - cx * CHUNK) / SUB_CELLS];
			for (int i = 0; i < nt; ++i) {
				const uint32_t h = cell_seed + static_cast<uint32_t>(i) * 0x9E3779B9u;
				const float px = (static_cast<float>(x) + hash01(h * 3u + 1u)) * dp::CELL;
				const float pz = (static_cast<float>(y) + hash01(h * 5u + 2u)) * dp::CELL;
				const float s = 0.75f + 0.6f * hash01(h * 7u + 3u);
				float xf[12];
				put_xf(xf, hash01(h * 11u + 4u) * 6.2831853f, s, 0.8f + 0.5f * hash01(h * 13u + 5u), Vector3(px, t.height_at(px, pz) - 0.03f, pz));
				gq.insert(gq.end(), xf, xf + 12);
			}
			// Bushes at forest edges and scattered in meadows; rocks on slopes and in forest.
			const float pb = tt == dp::Terrain::Forest ? 0.1f : 0.012f;
			if (hash01(cell_seed * 17u + 9u) < pb) {
				const float px = (static_cast<float>(x) + 0.2f + 0.6f * hash01(cell_seed * 19u)) * dp::CELL;
				const float pz = (static_cast<float>(y) + 0.2f + 0.6f * hash01(cell_seed * 23u)) * dp::CELL;
				float xf[16];
				put_xf(xf, hash01(cell_seed * 29u) * 6.2831853f, 0.7f + 0.7f * hash01(cell_seed * 31u), 1.0f, Vector3(px, t.height_at(px, pz) - 0.05f, pz));
				bush.insert(bush.end(), xf, xf + 12);
			}
			const float pr = (slope > 0.22f ? 0.25f : 0.0f) + (tt == dp::Terrain::Forest ? 0.04f : 0.006f) + (lo < wl + 0.6f ? 0.08f : 0.0f);
			if (hash01(cell_seed * 37u + 11u) < pr) {
				const float px = (static_cast<float>(x) + hash01(cell_seed * 41u)) * dp::CELL;
				const float pz = (static_cast<float>(y) + hash01(cell_seed * 43u)) * dp::CELL;
				float xf[12];
				put_xf(xf, hash01(cell_seed * 47u) * 6.2831853f, 0.4f + 1.1f * hash01(cell_seed * 53u), 0.8f + 0.6f * hash01(cell_seed * 59u),
						Vector3(px, t.height_at(px, pz) - 0.08f, pz));
				rock.insert(rock.end(), xf, xf + 12);
			}
		}
	}
	auto upload = [&](std::vector<float> &v, const Ref<ArrayMesh> &mesh, MultiMeshInstance3D *old, int sub) {
		PackedFloat32Array buf;
		buf.resize(static_cast<int64_t>(v.size()));
		if (!v.empty()) {
			std::copy(v.begin(), v.end(), buf.ptrw());
		}
		return make_batch(parent_, mesh, buf, static_cast<int>(v.size() / 12), false, cx, cy, false, false, old, sub);
	};
	ch.grass_n = 0;
	for (int k = 0; k < GRASS_SUB * GRASS_SUB; ++k) {
		ch.grass[k] = upload(grass[k], grass_mesh_, ch.grass[k], k);
		ch.grass_n += static_cast<int>(grass[k].size() / 12);
	}
	ch.bush = upload(bush, bush_mesh_, ch.bush, -1);
	ch.rock = upload(rock, rock_mesh_, ch.rock, -1);
}

void DPLook::apply_grass_uniforms() {
	const Preset &q = PRESETS[quality_];
	m_grass_->set_shader_parameter("fade_start", q.grass_fade0);
	m_grass_->set_shader_parameter("fade_end", q.grass_fade1);
	for (const Ref<ShaderMaterial> &m : { m_bush_, m_rock_ }) {
		m->set_shader_parameter("fade_start", q.clutter_fade0);
		m->set_shader_parameter("fade_end", q.clutter_fade1);
	}
}

void DPLook::rebuild_trees(const dp::Game &g) { rebuild_tree_chunks(g, nullptr); }

void DPLook::rebuild_tree_chunks(const dp::Game &g, const std::vector<uint8_t> *dirty) {
	if (!parent_) {
		return;
	}
	const std::vector<dp::Tree> &trees = g.terrain.trees;
	const size_t nch = chunks_.size();
	// No tree on a laid road (the core clears its cell) or with its crown reaching over one: a trunk
	// 1.6 m away still closed its canopy over the road through a forest (phase 5). A tree is kept
	// only when its crown (radius by variant and scale, 85 %) stays off every road cell.
	const std::vector<uint8_t> &rd = g.roads();
	const int tw = g.terrain.w, th = g.terrain.h;
	const bool roads = rd.size() == static_cast<size_t>(tw * th);
	auto near_road = [&](float x, float y, float reach) {
		if (!roads) {
			return false;
		}
		const int cx = static_cast<int>(x / dp::CELL), cy = static_cast<int>(y / dp::CELL);
		const int n = static_cast<int>(std::ceil(reach / dp::CELL));
		for (int oy = -n; oy <= n; ++oy) {
			for (int ox = -n; ox <= n; ++ox) {
				const int qx = cx + ox, qy = cy + oy;
				if (qx < 0 || qy < 0 || qx >= tw || qy >= th) {
					continue;
				}
				if (!rd[static_cast<size_t>(qy * tw + qx)]) {
					// The airstrip is kept clear like a road: no crown over the asphalt.
					const dp::Structure *st = g.structure_at(dp::CellPos{ qx, qy });
					if (!st || st->kind != dp::Kind::Airstrip) {
						continue;
					}
				}
				const float ex = std::max({ qx * dp::CELL - x, 0.0f, x - (qx + 1) * dp::CELL });
				const float ey = std::max({ qy * dp::CELL - y, 0.0f, y - (qy + 1) * dp::CELL });
				if (ex * ex + ey * ey < reach * reach) {
					return true;
				}
			}
		}
		return false;
	};
	std::vector<std::vector<float>> per(nch * TREE_VARIANTS), shadow(nch * 2), lod(nch * 2);
	std::vector<int> count(nch, 0);
	auto add_tree = [&](size_t k) {
		const dp::Tree &tr = trees[k];
		if (!tr.alive) {
			return;
		}
		const uint32_t h = static_cast<uint32_t>(k) * 2654435761u + 77u;
		// Mostly pines; broadleaves cluster where a slow noise says so (stands, not salt and pepper).
		const float stand = std::sin(tr.x * 0.021f + 1.3f) * std::cos(tr.y * 0.017f - 0.4f);
		const bool broad = hash01(h) < 0.22f + 0.45f * std::max(stand, 0.0f);
		const int variant = broad ? PINE_VARIANTS + static_cast<int>(hash01(h * 3u) * BROAD_VARIANTS) % BROAD_VARIANTS
								  : static_cast<int>(hash01(h * 5u) * PINE_VARIANTS) % PINE_VARIANTS;
		const float crown = (broad ? broad_r(variant - PINE_VARIANTS) : pine_r(variant)) * tr.scale;
		if (near_road(tr.x, tr.y, std::max(1.6f, crown * 0.85f))) {
			return;
		}
		const int cx = std::clamp(static_cast<int>(tr.x / dp::CELL) / CHUNK, 0, chunks_x_ - 1);
		const int cy = std::clamp(static_cast<int>(tr.y / dp::CELL) / CHUNK, 0, chunks_y_ - 1);
		const size_t ci = static_cast<size_t>(cy * chunks_x_ + cx);
		const float yaw = hash01(h * 7u) * 6.2831853f;
		const float s = tr.scale;
		const Vector3 o(tr.x, g.terrain.height_at(tr.x, tr.y), tr.y);
		float xf[16];
		put_xf(xf, yaw, s, 1.0f, o);
		const float b = 0.82f + 0.32f * hash01(h * 11u);
		const float warm = (hash01(h * 13u) - 0.5f) * 0.12f;
		// Variant hue rides on the instance colour (the meshes share one palette), so the far LOD,
		// drawn with the same instance colour, is exactly the same colour as the full model.
		static const float HUE[TREE_VARIANTS][3] = { { 1.0f, 1.0f, 1.0f }, { 0.92f, 1.0f, 0.97f }, { 1.04f, 1.0f, 0.9f },
			{ 0.88f, 0.97f, 0.9f }, { 1.0f, 1.0f, 1.0f }, { 1.15f, 0.97f, 0.82f } };
		const float *hue = HUE[variant];
		xf[12] = b * (1.0f + warm) * hue[0];
		xf[13] = b * hue[1];
		xf[14] = b * (1.0f - warm) * hue[2];
		xf[15] = 1.0f;
		std::vector<float> &dst = per[ci * TREE_VARIANTS + static_cast<size_t>(variant)];
		dst.insert(dst.end(), xf, xf + 16);
		// Proxy fitted to this variant: crown radius sets the width, tree height the height.
		{
			const int pv = broad ? variant - PINE_VARIANTS : variant;
			const float kr = broad ? broad_r(pv) / BROAD_REF_R : pine_r(pv) / PINE_REF_R;
			const float kh = broad ? broad_h(pv) / BROAD_REF_H : pine_h(pv) / PINE_REF_H;
			float pxf[12];
			put_xf(pxf, yaw, s * kr, kh / kr, o);
			std::vector<float> &sd = shadow[ci * 2 + (broad ? 1 : 0)];
			sd.insert(sd.end(), pxf, pxf + 12);
		}
		std::vector<float> &ld = lod[ci * 2 + (broad ? 1 : 0)];
		ld.insert(ld.end(), xf, xf + 16);
		++count[ci];
	};
	if (!dirty) {
		for (size_t k = 0; k < trees.size(); ++k) {
			add_tree(k);
		}
	} else {
		// Only the dirty chunks' trees: terrain keeps trees sorted by cell, so each chunk row is one
		// run found by binary search (a 64 m chunk costs ~32 searches instead of a pass over the map).
		const int tw = g.terrain.w;
		auto by_cell = [](const dp::Tree &t, int cell) { return t.cell < cell; };
		for (int cy = 0; cy < chunks_y_; ++cy) {
			for (int cx = 0; cx < chunks_x_; ++cx) {
				if (!(*dirty)[static_cast<size_t>(cy * chunks_x_ + cx)]) {
					continue;
				}
				const int x0 = cx * CHUNK, x1 = std::min(g.terrain.w, (cx + 1) * CHUNK);
				for (int y = cy * CHUNK; y < std::min(g.terrain.h, (cy + 1) * CHUNK); ++y) {
					const int end = y * tw + x1;
					auto it = std::lower_bound(trees.begin(), trees.end(), y * tw + x0, by_cell);
					for (; it != trees.end() && it->cell < end; ++it) {
						add_tree(static_cast<size_t>(it - trees.begin()));
					}
				}
			}
		}
	}
	tree_instances_ = 0;
	for (int cy = 0; cy < chunks_y_; ++cy) {
		for (int cx = 0; cx < chunks_x_; ++cx) {
			const size_t ci = static_cast<size_t>(cy * chunks_x_ + cx);
			Chunk &ch = chunks_[ci];
			if (dirty && !(*dirty)[ci]) {
				tree_instances_ += ch.tree_n;
				continue;
			}
			ch.tree_n = count[ci];
			tree_instances_ += ch.tree_n;
			for (int v = 0; v < TREE_VARIANTS; ++v) {
				std::vector<float> &src = per[ci * TREE_VARIANTS + static_cast<size_t>(v)];
				PackedFloat32Array buf;
				buf.resize(static_cast<int64_t>(src.size()));
				if (!src.empty()) {
					std::copy(src.begin(), src.end(), buf.ptrw());
				}
				ch.tree[v] = make_batch(parent_, tree_mesh_[v], buf, static_cast<int>(src.size() / 16), true, cx, cy, false, false, ch.tree[v]);
			}
			for (int k = 0; k < 2; ++k) {
				std::vector<float> &src = shadow[ci * 2 + static_cast<size_t>(k)];
				PackedFloat32Array buf;
				buf.resize(static_cast<int64_t>(src.size()));
				if (!src.empty()) {
					std::copy(src.begin(), src.end(), buf.ptrw());
				}
				ch.tree_shadow[k] = make_batch(parent_, tree_proxy_[k], buf, static_cast<int>(src.size() / 12), false, cx, cy, true, true, ch.tree_shadow[k]);
				std::vector<float> &lsrc = lod[ci * 2 + static_cast<size_t>(k)];
				PackedFloat32Array lbuf;
				lbuf.resize(static_cast<int64_t>(lsrc.size()));
				if (!lsrc.empty()) {
					std::copy(lsrc.begin(), lsrc.end(), lbuf.ptrw());
				}
				ch.tree_lod[k] = make_batch(parent_, tree_lod_[k], lbuf, static_cast<int>(lsrc.size() / 16), true, cx, cy, false, false, ch.tree_lod[k]);
			}
		}
	}
	apply_ranges();
}

void DPLook::apply_ranges() {
	for (const Ref<ShaderMaterial> &m : { m_tree_, m_tree_lod_mat_ }) {
		if (m.is_valid()) {
			m->set_shader_parameter("lod_dist", PRESETS[quality_].tree_lod);
			m->set_shader_parameter("lod_band", TREE_FADE);
			m->set_shader_parameter("lod_spread", TREE_SPREAD);
		}
	}
	// Whole chunks swap between the full tree models and the far LODs at the chunk centre's
	// distance; grass batches drop out once even their nearest corner is past the fade end.
	const Preset &q = PRESETS[quality_];
	for (Chunk &ch : chunks_) {
		// Per tree the shader crossfades over TREE_BAND around tree_lod; the chunk ranges only have to
		// cover every tree of the chunk (centre to corner 46 m) for the whole band.
		for (MultiMeshInstance3D *mi : ch.tree) {
			if (mi) {
				mi->set_visibility_range_end(q.tree_lod + TREE_BAND + 46.0f);
			}
		}
		for (MultiMeshInstance3D *mi : ch.tree_lod) {
			if (mi) {
				mi->set_visibility_range_begin(std::max(0.0f, q.tree_lod - TREE_BAND - 46.0f));
			}
		}
		for (MultiMeshInstance3D *mi : ch.grass) {
			if (mi) {
				// Box centre to its farthest tuft < 32 m (half diagonal 23 m, height), as for whole chunks.
				mi->set_visibility_range_end(q.grass_fade1 + 32.0f);
			}
		}
		for (MultiMeshInstance3D *mi : { ch.bush, ch.rock }) {
			if (mi) {
				mi->set_visibility_range_end(q.clutter_fade1 + 32.0f);
			}
		}
	}
}

// ---------------------------------------------------------------- per frame

void DPLook::update_lighting(const dp::Game &g, Environment *env, DirectionalLight3D *sun, float daylight, float dusk) {
	if (!parent_) {
		return;
	}
	if (std::fabs(daylight - sent_day_) > 0.005f) {
		sent_day_ = daylight;
		m_terrain_->set_shader_parameter("day", daylight);
		// Night: drop the albedo lift a little so the moonlit ground sits darker than by day.
		const float gain = 1.2f + 0.25f * daylight;
		m_terrain_->set_shader_parameter("albedo_gain", gain);
		m_grass_->set_shader_parameter("albedo_gain", gain);
		m_grass_->set_shader_parameter("day", daylight);
		m_bush_->set_shader_parameter("day", daylight);
		m_rock_->set_shader_parameter("day", daylight);
		m_water_->set_shader_parameter("day", daylight);
		m_tree_->set_shader_parameter("night", 1.0f - daylight);
		m_tree_lod_mat_->set_shader_parameter("night", 1.0f - daylight);
		if (env) {
			const Color bg = env->get_bg_color().srgb_to_linear();
			m_water_->set_shader_parameter("sky_col", Vector3(bg.r, bg.g, bg.b));
		}
	}
	const float wind = g.wind();
	const float wdir = g.wind_dir();
	if (std::fabs(wind - sent_wind_) > 0.01f || std::fabs(dp::wrap_angle(wdir - sent_wind_dir_)) > 0.02f) {
		sent_wind_ = wind;
		sent_wind_dir_ = wdir;
		const dp::Vec2 d = dp::yaw_dir(wdir);
		const Vector2 wd(d.x, d.y);
		for (const Ref<ShaderMaterial> &m : { m_grass_, m_bush_, m_tree_, m_tree_lod_mat_ }) {
			m->set_shader_parameter("wind_dir", wd);
			m->set_shader_parameter("wind", wind);
		}
	}
	if (!env) {
		return;
	}
	const float night = 1.0f - daylight;
	// Grading: a touch more contrast and less saturation at night (cold, grim), warm and full by day.
	// (Written only when it moves: each Environment setter re-sends the whole adjustment block.)
	const float contrast = 1.06f + 0.06f * night, saturation = 1.0f - 0.2f * night + 0.08f * dusk;
	if (std::fabs(contrast - sent_contrast_) > 0.0005f || std::fabs(saturation - sent_saturation_) > 0.0005f) {
		sent_contrast_ = contrast;
		sent_saturation_ = saturation;
		env->set_adjustment_contrast(contrast);
		env->set_adjustment_saturation(saturation);
	}
	// Night fog volume: on only after dusk (saves its cost by day), denser in the small hours.
	const Preset &q = PRESETS[quality_];
	const bool want = q.vol_fog && forward_plus() && night > 0.35f;
	if (static_cast<int>(want) != vol_fog_on_) {
		vol_fog_on_ = want ? 1 : 0;
		env->set_volumetric_fog_enabled(want);
		if (fog_) {
			fog_->set_visible(want);
		}
	}
	// Thin: the haze must scatter (glow in the moonlight, clearly in the beams and round fires), not
	// absorb. At 0.045 with forward-only scattering it took ~30 % off the moonlit ground seen from
	// the high camera.
	const float fog = want ? FOG_DENSITY * std::clamp((night - 0.35f) / 0.4f, 0.0f, 1.0f) : 0.0f;
	if (std::fabs(fog - sent_fog_) > 0.0005f && fog_mat_.is_valid()) {
		sent_fog_ = fog;
		fog_mat_->set_density(fog);
	}
	if (sun) {
		// Shadow reach follows the zoom: the narrow camera sees ground from ~0.8x to ~1.35x its focus
		// distance, so a fixed max distance cut every shadow at once when zooming out past ~110 m.
		// Capped at 1.5x the preset (shadow pass cost; beyond it shadows fade out towards the top).
		float reach = q.shadow_dist;
		Viewport *vp = parent_->get_viewport();
		Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
		if (cam) {
			const Transform3D tf = cam->get_global_transform();
			const Vector3 fwd = -tf.basis.get_column(2);
			if (fwd.y < -0.2f) {
				const float t = tf.origin.y / -fwd.y;
				reach = std::clamp(1.4f * t + 10.0f, q.shadow_dist, q.shadow_dist * 1.5f);
			}
		}
		reach = std::round(reach / 5.0f) * 5.0f;
		if (reach != sent_shadow_) {
			sent_shadow_ = reach;
			sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, reach);
		}
	}
	if (sun && sun->get_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY) != MOON_FOG) {
		// The moon lights the haze enough that it adds as much light as it takes (a faint cold glow
		// over the ground, no darkening); lamps and searchlights stay far brighter in it.
		sun->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, MOON_FOG);
	}
}

void DPLook::set_quality(int q, const dp::Game *g, Environment *env, DirectionalLight3D *sun, Viewport *vp) {
	init(); // materials may not exist yet (called before _ready/new_game): apply_grass_uniforms needs them
	q = std::clamp(q, 0, 3);
	const bool changed = q != quality_;
	quality_ = q;
	const Preset &p = PRESETS[q];
	const bool fwd = forward_plus();
	RenderingServer *rs = RenderingServer::get_singleton();
	if (env) {
		env->set_ssao_enabled(p.ssao);
		env->set_ssil_enabled(p.ssil && fwd);
		env->set_ssil_intensity(0.8f);
		env->set_ssil_radius(4.0f);
		// Global volumetric density stays 0: only the ground fog volume has density.
		env->set_volumetric_fog_density(0.0f);
		env->set_volumetric_fog_albedo(FOG_ALBEDO);
		env->set_volumetric_fog_length(280.0f);
		env->set_volumetric_fog_detail_spread(1.6f);
		// A mild forward lobe: lamps and fires still halo, but the high camera also gets the moonlight
		// scattered back up (at 0.45 almost none came back, so the fog only darkened the ground).
		env->set_volumetric_fog_anisotropy(0.3f);
		// Ambient lights the haze (cool blue), so the fog adds air instead of darkening the ground; less
		// than before (0.8) so it does not turn the grass blue.
		env->set_volumetric_fog_ambient_inject(0.4f);
		// The fog box veils the sky too: low rays cross it for hundreds of metres, so the horizon gets
		// the same moonlit haze as the tree line in front of it (sky_affect 0 left a black band with
		// the trees cut out against it); higher up the box is thin and the stars show.
		env->set_volumetric_fog_sky_affect(1.0f); // 0.6 brought back a dark step above the tree line at low angles
		env->set_volumetric_fog_temporal_reprojection_enabled(true);
		vol_fog_on_ = -1; // update_lighting re-decides
		if (rs) {
			rs->environment_set_volumetric_fog_volume_size(p.vol_size, p.vol_depth);
			rs->environment_set_ssao_quality(static_cast<RenderingServer::EnvironmentSSAOQuality>(p.ssao_quality), q <= 1, 0.5f, 2, 50.0f, 300.0f);
			rs->environment_set_ssil_quality(static_cast<RenderingServer::EnvironmentSSILQuality>(std::max(p.ssao_quality - 1, 0)), q <= 2, 0.5f, 4, 50.0f, 300.0f);
		}
	}
	if (rs) {
		rs->directional_shadow_atlas_set_size(p.shadow_atlas, true);
		rs->directional_soft_shadow_filter_set_quality(static_cast<RenderingServer::ShadowQuality>(p.soft_quality));
		rs->positional_soft_shadow_filter_set_quality(static_cast<RenderingServer::ShadowQuality>(p.soft_quality));
	}
	if (sun) {
		sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, p.shadow_dist);
		sent_shadow_ = p.shadow_dist;
		sun->set_shadow_mode(p.four_splits ? DirectionalLight3D::SHADOW_PARALLEL_4_SPLITS : DirectionalLight3D::SHADOW_PARALLEL_2_SPLITS);
	}
	if (vp) {
		vp->set_msaa_3d(static_cast<Viewport::MSAA>(p.msaa));
		if (fwd) {
			// Compatibility has no screen-space AA (Godot warns on every preset change there).
			vp->set_screen_space_aa(p.fxaa ? Viewport::SCREEN_SPACE_AA_FXAA : Viewport::SCREEN_SPACE_AA_DISABLED);
			vp->set_scaling_3d_mode(p.scale3d < 0.99f ? Viewport::SCALING_3D_MODE_FSR : Viewport::SCALING_3D_MODE_BILINEAR);
			vp->set_scaling_3d_scale(p.scale3d);
		}
	}
	if (changed && parent_ && g) {
		build_grass(*g); // density per cell changed
	}
	apply_ranges();
	apply_grass_uniforms();
}

void DPLook::set_wash(int slot, const Vector3 &pos, float radius, float strength) {
	if (slot < 0 || slot > 1 || m_grass_.is_null()) {
		return;
	}
	const Color w = strength > 0.01f ? Color(pos.x, pos.z, radius, std::min(strength, 1.0f)) : Color(0, 0, 0, 0);
	Color &sent = sent_wash_[slot];
	if (w.is_equal_approx(sent)) {
		return;
	}
	sent = w;
	const StringName &name = sn_wash_[slot];
	const Vector4 v(w.r, w.g, w.b, w.a); // vec4 uniforms take a Vector4: a Color comes out wrong
	m_grass_->set_shader_parameter(name, v);
	m_bush_->set_shader_parameter(name, v);
}

} // namespace godot
