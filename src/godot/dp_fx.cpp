// DPFx: pooled hot effects (see dp_fx.h for the design), plus the DPWorld glue that feeds it
// (sim events and shots -> effects, damaged structures -> fires, camera shake, debug triggers).
#include "dp_fx.h"

#include "dp_world.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>

#include "core/game.h"
#include "core/terrain.h"

namespace godot {

namespace {

// Pool sizes (fixed at the Ultra maximum; quality scales how many get spawned).
constexpr int PUFFS = 4096; // one-shot billboards: fireball, smoke, dust, mist, flash, shock ring, dirt
constexpr int SPARKS = 2048; // one-shot streaks: sparks, embers, blood drops, flecks
constexpr int CHUNKS = 768; // lit debris: clods, stones, splinters, shards
constexpr int CASINGS = 512;
constexpr int DECALS = 256; // scorch marks and charred ground (minutes)
constexpr int TRACK_MARKS = 2048; // tyre / track print segments (phase 4)
constexpr int MAX_FIRES = 24;
constexpr int FIRE_FLAMES = 10, FIRE_SMOKE = 20, FIRE_EMBERS = 8; // per fire slot (looping instances)
constexpr int FIRE_PUFFS = FIRE_FLAMES + FIRE_SMOKE;
// Phase 6: smoke column puffs per fire slot (only written for column fires; stored after every
// slot's flames and smoke in the same looping pool).
constexpr int COLUMN_PUFFS = 18;
constexpr int COLUMN_BASE = MAX_FIRES * FIRE_PUFFS;
constexpr int MAX_LIGHTS = 12;
// The fx clock is a float uniform: once it reaches REBASE_AT it is shifted back by REBASE_BY (a power
// of two, so every live start time shifts exactly and no particle moves), keeping it below 8192 s
// (precision better than 1 ms) however long the session runs.
constexpr float REBASE_AT = 8192.0f, REBASE_BY = 4096.0f;

// Per quality level 0 Low .. 3 Ultra.
constexpr float Q_SPAWN[4] = { 0.35f, 0.6f, 1.0f, 1.4f };
constexpr float Q_DENSITY[4] = { 0.45f, 0.7f, 1.0f, 1.0f }; // share of each fire's looping particles drawn
constexpr int Q_LIGHTS[4] = { 2, 4, 8, 12 };
constexpr int Q_FIRES[4] = { 6, 10, 16, 24 };
constexpr int Q_IMPACTS[4] = { 4, 8, 16, 24 }; // per frame
constexpr int Q_CASINGS[4] = { 2, 4, 8, 12 }; // per frame
constexpr float Q_MARK_LIFE[4] = { 0.0f, 25.0f, 50.0f, 80.0f }; // tyre / track prints (s); none on Low
// Phase 6. Explosion sizes per frame before the next blasts spawn fewer particles (a 12-round salvo
// landing in one frame, a heavy bomb stick): beyond it counts scale by budget / load (>= 0.3).
constexpr float Q_BLAST_BUDGET[4] = { 3.0f, 5.0f, 8.0f, 12.0f };
constexpr int Q_COLUMNS[4] = { 2, 3, 5, 8 }; // fires with a smoke column at once
constexpr int Q_BANKS[4] = { 1, 2, 3, 4 }; // smoke banks started per frame
constexpr float Q_CRATER_LIFE[4] = { 90.0f, 180.0f, 300.0f, 420.0f };

// Particle types (shader constants; keep in sync with the shaders below).
// P_GROUND_DUST: dust rolling along the ground (rotor wash, wheel dust); z = ground height under it,
// so the sprite fades out above the ground instead of cutting into it (all qualities).
// P_HAZE (phase 6): low lingering smoke / dust bank, barely rising, slow fade in and out.
// P_COLUMN (phase 6): looping fire smoke of a burning building's column (as P_FIRE_SMOKE, no glow).
enum PuffType { P_FIREBALL = 0, P_SMOKE = 1, P_DUST = 2, P_MIST = 3, P_FLASH = 4, P_SHOCK = 5, P_FLAME = 6, P_FIRE_SMOKE = 7, P_DIRT = 8, P_GROUND_DUST = 9, P_HAZE = 10,
	P_COLUMN = 11 };
enum SparkType { S_SPARK = 0, S_EMBER = 1, S_DROP = 2, S_FIRE_EMBER = 3, S_FLECK = 4 };
enum ChunkType { C_CLOD = 0, C_STONE = 1, C_SPLINTER = 2, C_CASING = 3, C_SHARD = 4 };
enum DecalType { D_SCORCH = 0, D_CHAR = 1, D_CRATER = 2 };

const AABB FX_AABB(Vector3(-50, -50, -50), Vector3(dp::MAP_W *dp::CELL + 100, 200, dp::MAP_H *dp::CELL + 100));

// ---- shaders. Per-instance data lives in the instance transform (full float in both renderers):
//   MODEL_MATRIX[3].xyz origin, [0].xyz velocity (decals: ground normal),
//   [1].xyz = (start time, life, size), [2].xyz = (type, seed 0..1, z)
//   z = ground height (one-shot sparks/chunks), fire end time (looping fire types), grow time (decals).
// COLOR = instance tint (alpha: opacity; chunks: 1 - metallic).
// Looping fire particles: start = fire start, life = loop period; each particle's current cycle is
// born at (now - age), and only cycles born while the fire burns are drawn, so the fire ramps up,
// burns down over the last 45 % and its last smoke drifts off after the end.

#define FX_COMMON                                                                                   \
	"uniform float fx_time = 0.0;\n"                                                              \
	"uniform vec3 wind = vec3(0.0);\n"                                                            \
	"uniform vec3 ambient = vec3(1.0);\n"                                                         \
	"uniform float density = 1.0;\n"                                                              \
	"global uniform float dp_thermal; /* gunner thermal view: fire hot, smoke thin */\n"         \
	"float loop_age(float t0, float period, float seed, float fire_end, out float env, out bool ok) {\n" \
	"	float since = fx_time - t0;\n"                                                            \
	"	float age = mod(since + seed * period, period);\n"                                        \
	"	float born = since - age;\n"                                                              \
	"	float dur = max(fire_end - t0, 0.01);\n"                                                  \
	"	env = smoothstep(0.0, 2.0, born) * mix(1.0, 0.15, smoothstep(0.55, 1.0, born / dur));\n"  \
	"	ok = born >= 0.0 && born <= dur && fract(seed * 7.13) <= density;\n"                     \
	"	return age;\n"                                                                            \
	"}\n"                                                                                         \
	"vec3 hot(float h) {\n"                                                                       \
	"	vec3 c = mix(vec3(0.45, 0.04, 0.0), vec3(1.0, 0.36, 0.05), smoothstep(0.0, 0.4, h));\n"   \
	"	c = mix(c, vec3(1.0, 0.76, 0.34), smoothstep(0.4, 0.75, h));\n"                          \
	"	return mix(c, vec3(1.0, 0.97, 0.86), smoothstep(0.82, 1.0, h));\n"                        \
	"}\n"

// Puffs are lit (custom light(): wrapped diffuse plus forward scattering), so smoke takes the moon,
// lamps, searchlights and the fx lights in Forward+ and Compatibility alike. Everything that glows
// (fireball, flash, flames, blood mist) goes through EMISSION and is unaffected by the lights.
// ALBEDO and EMISSION are written premultiplied by alpha (lighting is linear in albedo), matching
// blend_premul_alpha.
const char *PUFF_SHADER = "shader_type spatial;\n"
						  "render_mode blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, skip_vertex_transform, fog_disabled, specular_disabled;\n" FX_COMMON R"(
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform float night = 0.0; // 0 day .. 1 night
#ifdef SOFT_PARTICLES
uniform sampler2D depth_tex : hint_depth_texture, filter_nearest;
#endif
varying vec4 v_a; // age01, type, seed, age (s)
varying float v_env;
varying vec4 v_col;
varying vec2 v_rot; // billboard spin (cos, sin)
varying float v_hg; // ground dust: height of this point of the sprite above the ground (m)
varying vec2 v_szn; // sprite half-size (m), fade near the camera (0 = touching it .. 1)

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 vel = MODEL_MATRIX[0].xyz;
	float t0 = MODEL_MATRIX[1].x, life = MODEL_MATRIX[1].y, size = MODEL_MATRIX[1].z;
	int ty = int(MODEL_MATRIX[2].x + 0.5);
	float seed = MODEL_MATRIX[2].y, zz = MODEL_MATRIX[2].z;
	float age = fx_time - t0;
	float env = 1.0;
	bool alive = life > 0.0;
	if (ty == 6 || ty == 7 || ty == 11) {
		bool ok;
		age = loop_age(t0, life, seed, zz, env, ok);
		alive = alive && ok;
	}
	alive = alive && age >= 0.0 && age <= life;
	float f = clamp(age / max(life, 0.001), 0.0, 1.0);
	float k = 0.0, g = 0.0, wk = 0.0, sz = size;
	if (ty == 0) { k = 2.6; g = -1.6; wk = 0.25; sz *= 0.35 + 0.9 * sqrt(f); }
	else if (ty == 1) { k = 0.9; g = -0.25; wk = 0.9; sz *= 0.45 + 1.5 * f; }
	else if (ty == 2 || ty == 9) { k = 3.2; g = -0.12; wk = 0.5; sz *= 0.45 + 1.2 * sqrt(f); }
	else if (ty == 3) { k = 3.5; g = 2.0; wk = 0.1; sz *= 0.4 + 1.0 * sqrt(f); }
	else if (ty == 4) { sz *= 0.8 + 0.5 * f; }
	else if (ty == 6) { sz *= env * (1.0 - 0.5 * f); }
	else if (ty == 7 || ty == 11) { k = 0.7; g = -0.2; wk = 1.0; sz *= (0.5 + 1.6 * f) * mix(0.55, 1.0, env); }
	else if (ty == 8) { k = 1.4; g = 7.0; wk = 0.15; sz *= 0.5 + 0.9 * sqrt(f); }
	else if (ty == 10) { k = 0.45; g = -0.015; wk = 0.6; sz *= 0.55 + 0.9 * sqrt(f); }
	vec3 drift = k > 0.0 ? vel * ((1.0 - exp(-k * age)) / k) : vel * age;
	vec3 pos = o + drift + vec3(0.0, -0.5 * g * age * age, 0.0) + wind * (wk * age);
	v_a = vec4(f, float(ty), seed, age);
	v_env = env;
	v_col = COLOR;
	v_rot = vec2(1.0, 0.0);
	v_hg = 100.0;
	v_szn = vec2(max(sz, 0.01), 1.0);
	NORMAL = vec3(0.0, 0.0, 1.0);
	if (!alive || sz <= 0.0) {
		VERTEX = vec3(0.0);
	} else if (ty == 5) {
		// Shock ring: flat on the ground, expanding fast then slowing.
		float r = sz * (0.15 + 0.85 * (1.0 - pow(1.0 - f, 3.0)));
		VERTEX = (VIEW_MATRIX * vec4(o + vec3(VERTEX.x, 0.0, VERTEX.y) * (2.0 * r), 1.0)).xyz;
		NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	} else {
		vec2 q = VERTEX.xy;
		if (ty == 6) {
			q = (q + vec2(0.0, 0.42)) * vec2(1.0, 1.75); // flame: base at the particle, tall
		} else {
			float a = seed * 6.2832 + age * (fract(seed * 3.7) - 0.5) * 0.8;
			v_rot = vec2(cos(a), sin(a));
			q = mat2(vec2(v_rot.x, v_rot.y), vec2(-v_rot.y, v_rot.x)) * q;
		}
		vec3 cv = (VIEW_MATRIX * vec4(pos, 1.0)).xyz;
		VERTEX = cv + vec3(q * sz, 0.0);
		// A big translucent sprite whose centre comes within a few sprite sizes of the camera (dirt
		// fountains rising past a close-up camera) fades out instead of washing over the screen.
		v_szn.y = smoothstep(0.6 * sz + 0.5, 2.2 * sz + 3.0, -cv.z);
		if (ty == 9) {
			v_hg = (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).y - zz;
		}
	}
}

// View-space normal of a lumpy ball seen face on: the puff reads as a volume lit from one side.
vec3 puff_normal(vec2 p, float n, float n2) {
	vec2 q = mat2(vec2(v_rot.x, v_rot.y), vec2(-v_rot.y, v_rot.x)) * vec2(p.x, -p.y);
	q += vec2(n - 0.5, n2 - 0.5) * 0.9;
	return normalize(vec3(q * 0.85, 0.7));
}

void fragment() {
	int ty = int(v_a.y + 0.5);
	float f = v_a.x, seed = v_a.z, age = v_a.w;
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);
	vec2 nuv = UV * 0.55 + vec2(seed * 7.31, seed * 3.17);
	float n = texture(noise_tex, nuv + vec2(0.0, age * 0.12)).r;
	float n2 = texture(noise_tex, nuv * 2.3 - vec2(age * 0.07, 0.0)).g;
	vec3 tint = v_col.rgb;
	vec3 alb = vec3(0.0); // lit part (premultiplied)
	vec3 col = vec3(0.0); // emitted part (premultiplied)
	float a = 0.0;
	vec3 nv = vec3(0.0, 0.0, 1.0);
	// Soot scatters more light than its daytime look suggests: at night the smoke must read
	// dark blue-grey under the moon and catch the searchlights, never a black hole.
	float smoke_gain = mix(0.8, 4.5, night);
	// Dust is light brown: lit it would glare, so it is held a little below its tint. At night it
	// also takes the cool, dim ambient: under the blasts' own lights a salvo's dust curtain otherwise
	// turned the whole close-up view beige.
	vec3 dust_gain = 0.62 * mix(vec3(1.0), clamp(ambient * 1.25, vec3(0.0), vec3(1.0)), night);
	if (ty == 0) {
		// Fireball: a white-hot core only for the first ~0.1 s, yellow-orange to ~0.4 s, deep
		// orange-red to ~1 s, then soot. Temperature falls with age (not with life), so big blasts
		// never sit white.
		// The first ~2 frames ramp in (no flat white ball on the blast's first frame) and the core
		// peaks hot yellow, white only in its noisy centre.
		float T = exp(-age * 1.5);
		float ramp = smoothstep(0.0, 0.05, age);
		float m = smoothstep(0.0, 0.7, 1.0 - r * 1.05 + (n - 0.5) * 0.9 + (n2 - 0.5) * 0.35);
		float core = clamp(1.15 - r * 1.1 + (n2 - 0.5) * 0.8, 0.0, 1.0);
		float heat = clamp(T * (0.32 + 0.6 * core * core) * mix(0.75, 1.0, ramp), 0.0, 1.0);
		float cool = smoothstep(0.25, 0.8, 1.0 - T);
		float sm = m * mix(0.3, 0.85, cool) * (1.0 - smoothstep(0.55, 1.0, f));
		nv = puff_normal(p, n, n2);
		// Soot inside the hot ball is barely lit (lit grey soot over the glow read pale and muddy).
		alb = mix(vec3(0.012, 0.011, 0.01), vec3(0.03, 0.027, 0.024), n) * mix(0.8, 1.8, night) * sm * (1.0 - 0.8 * heat);
		// Energy drops with temperature, so the late orange phase stays below the glow threshold.
		// The ramp is held saturated below white heat (AgX bleaches bright orange to peach): less green
		// and blue in the orange phase, and the deep-red phase keeps a glow floor of its own.
		vec3 fc = hot(heat) * vec3(1.0, mix(0.66, 1.0, smoothstep(0.75, 1.0, heat)), mix(0.3, 1.0, smoothstep(0.8, 1.0, heat)));
		col = fc * (heat + 0.18 * smoothstep(0.04, 0.3, T)) * m * (0.55 + 1.9 * T * T * T) * mix(0.45, 1.0, ramp) * (0.55 + 0.9 * n) * tint;
		a = sm * (1.0 - heat * 0.6);
	} else if (ty == 1 || ty == 7 || ty == 10 || ty == 11) {
		// Thick black smoke (explosions, fire columns): dense soft core, thin ragged edges, thinning
		// as it rises and ages; fire smoke glows from below near the flames.
		float e = 1.0 - r + (n - 0.5) * 0.85 + (n2 - 0.5) * 0.35;
		float m = smoothstep(0.0, 0.75, e);
		m *= 1.6 - 0.6 * m; // dense core, soft ragged rim
		// Radial falloff under the noise: however dense the core, the rim thins out well inside the
		// quad (no circle or square outline in a thick bank of overlapping puffs).
		m *= 1.0 - smoothstep(0.2, 0.9, r * r);
		float fade = smoothstep(0.0, 0.12, f) * (1.0 - smoothstep(0.4, 1.0, f));
		if (ty == 7 || ty == 11) { fade *= mix(0.4, 1.0, v_env); }
		if (ty == 10) { fade = smoothstep(0.0, 0.2, f) * (1.0 - smoothstep(0.5, 1.0, f)); }
		a = m * fade * mix(1.0, 0.5, f) * v_col.a;
		nv = puff_normal(p, n, n2);
		alb = tint * mix(0.7, 1.2, n) * smoke_gain * a;
		if (ty == 7) {
			vec3 nw = (INV_VIEW_MATRIX * vec4(nv, 0.0)).xyz;
			float below = 0.5 + 0.7 * clamp(-nw.y, 0.0, 1.0);
			col = vec3(1.0, 0.35, 0.08) * 1.3 * (1.0 - smoothstep(0.0, 0.25, f)) * v_env * m * below * max(0.0, 1.0 - r);
		}
	} else if (ty == 2 || ty == 8) {
		float m = smoothstep(0.0, 0.5, 1.0 - r + (n - 0.5) * 0.8);
		m *= 1.0 - smoothstep(0.1, 0.8, r * r); // radial falloff: a dust curtain is no flat brown disc
		float fade = smoothstep(0.0, 0.06, f) * (1.0 - smoothstep(0.3, 1.0, f));
		a = m * fade * v_col.a;
		nv = puff_normal(p, n, n2);
		alb = tint * mix(0.75, 1.15, n2) * dust_gain * a;
	} else if (ty == 9) {
		// Ground dust: a soft gaussian blob broken up by the noise, gone well inside the quad, and
		// faded out over the lowest 0.6 m above the ground, so a sprite that dips into the terrain
		// (looking down on a landing helicopter) leaves no straight cut and no visible plane.
		float m = exp(-r * r * 3.2) * (0.55 + 0.9 * n) - 0.06 + (n2 - 0.5) * 0.12;
		m = clamp(m * 1.55, 0.0, 1.0) * (1.0 - smoothstep(0.45, 0.82, r));
		float fade = smoothstep(0.0, 0.08, f) * (1.0 - smoothstep(0.3, 1.0, f));
		a = m * fade * v_col.a * smoothstep(-0.1, 0.6, v_hg);
		nv = puff_normal(p, n, n2);
		alb = tint * mix(0.75, 1.15, n2) * dust_gain * a;
	} else if (ty == 3) {
		float m = smoothstep(0.0, 0.5, 1.0 - r + (n - 0.5) * 0.9);
		a = m * (1.0 - f) * (1.0 - f) * 0.85;
		col = vec3(0.42, 0.03, 0.02) * mix(0.7, 1.0, ambient.r) * a;
	} else if (ty == 4) {
		// Flash: a hot yellow-orange burst, broken up by the noise, white-hot only in a small core;
		// it ramps in over ~2 frames (a full-size uniform white disc on frame 1 read flat).
		float ramp = 0.3 + 0.7 * smoothstep(0.0, 0.3, f); // 0.04 s of a blast's flash, shorter for bullet flashes
		float h = exp(-r * r * mix(9.0, 5.0, ramp)) * (0.55 + 0.9 * n2) * (1.0 - f);
		h *= 1.0 - smoothstep(0.55, 0.95, r);
		col = hot(clamp(0.4 + 0.45 * h, 0.0, 0.85)) * h * 3.0 * ramp * tint;
	} else if (ty == 5) {
		float band = exp(-pow((r - 0.82) / 0.1, 2.0)) + 0.35 * exp(-pow((r - 0.55) / 0.25, 2.0)) * (1.0 - f);
		band *= (0.6 + 0.8 * n) * pow(1.0 - f, 1.6) * step(r, 1.0);
		a = clamp(band * 0.55 * v_col.a, 0.0, 1.0);
		nv = NORMAL;
		alb = tint * dust_gain * a;
		col = hot(0.6) * band * max(0.0, 1.0 - f * 6.0) * 0.8;
	} else {
		// Flame tongue: noise scrolled upwards bends and tears a teardrop; hot at the base.
		float y = 1.0 - UV.y;
		float fn = texture(noise_tex, vec2(p.x * 0.35 + seed * 5.0, y * 0.5 - age * 1.4)).r;
		float fn2 = texture(noise_tex, vec2(p.x * 0.8 + seed * 9.0, y * 1.1 - age * 2.3)).g;
		float w = mix(1.0, 0.22, pow(y, 1.1));
		float d = abs(p.x + (fn - 0.5) * 0.6 * y) / w;
		float h = (1.0 - d * d) * (1.1 - y) * 1.3 + (fn2 - 0.5) * 0.6 - f * 0.5;
		h = clamp(h, 0.0, 1.0) * smoothstep(0.0, 0.15, y + 0.05);
		// Mostly orange body, yellow-white only in the hottest core (many flames overlap additively).
		col = hot(h * 0.72) * h * 0.75 * tint;
		a = h * 0.18;
	}
	if (ty != 6) {
		// Round window: the noise pushes the puff shapes out to (and past) the quad's border, which
		// cut dust / smoke / mist off along straight lines, a hard-edged translucent square over the
		// horde. Every puff now fades out before the edge of its quad.
		float win = 1.0 - smoothstep(ty == 2 || ty == 8 ? 0.55 : 0.7, ty == 2 || ty == 8 ? 0.9 : 0.98, r);
		win *= v_szn.y; // near the camera
		a *= win;
		alb *= win;
		col *= win;
	}
#ifdef SOFT_PARTICLES
	// Soft edge where the sprite cuts into the ground or a wall (High and Ultra). The Low/Medium
	// variant is compiled without the depth texture, so it never asks for a depth copy either.
	// GPU knob: if the depth reads under heavy smoke overdraw cost on the target GPU, move High to
	// the hard variant in DPFx::set_quality (quality_ >= 3).
	{
		float d = texture(depth_tex, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, d) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, d);
#endif
		vec4 vpos = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		// The fade depth grows with the sprite: a 0.8 m fade on a 10 m smoke-bank puff still left a hard
		// straight line where it cut the ground or a wall.
		float s = clamp((VERTEX.z - vpos.z / vpos.w) / max(ty == 9 || ty == 2 ? 1.6 : 0.8, 0.4 * v_szn.x), 0.0, 1.0);
		s *= s * (3.0 - 2.0 * s);
		col *= s;
		alb *= s;
		a *= s;
	}
#endif
	// Thermal view: whatever glows (fireball, flames, embers' light) reads hotter; soot and dust are
	// thin in the infrared, so the gunner sees the fire and the dead through the smoke.
	float thin = (ty == 1 || ty == 2 || ty == 7 || ty == 8 || ty == 9 || ty == 10 || ty == 11) ? 0.35 : 1.0;
	col *= 1.0 + 1.5 * dp_thermal;
	alb *= mix(1.0, thin, dp_thermal);
	a *= mix(1.0, thin, dp_thermal);
	NORMAL = nv;
	ALBEDO = alb;
	EMISSION = col;
	// No reflectance at all: specular_disabled only drops the direct lights' specular, the sky's
	// ambient reflection (F0 0.04) was still added over the whole quad regardless of ALPHA (premul
	// blending adds it), which drew faint bluish straight-edged squares inside thick smoke by day.
	SPECULAR = 0.0;
	ALPHA = clamp(a, 0.0, 1.0);
}

// Forward+ passes LIGHT_COLOR with the PI factor of its BRDFs; Compatibility does not.
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
#define LIGHT_NORM 1.0
#else
#define LIGHT_NORM (1.0 / PI)
#endif

// Smoke is a volume, not a surface: wrapped diffuse (light reaches round the far side) plus
// forward scattering when the light is behind the puff (searchlight beams through smoke).
void light() {
	float wrap = clamp((dot(NORMAL, LIGHT) + 0.75) / 1.75, 0.0, 1.0);
	float fwd = pow(clamp(dot(-LIGHT, VIEW), 0.0, 1.0), 6.0) * 0.8;
	// Each light is capped: a blast's own flash light (energy ~25 a few metres away) otherwise turns
	// its soot and dust pale pink and drowns the fireball; searchlights and lamps stay well below.
	vec3 l = LIGHT_COLOR * ATTENUATION * LIGHT_NORM;
	l *= min(1.0, 1.6 / max(max(l.r, l.g), max(l.b, 0.001)));
	DIFFUSE_LIGHT += l * (wrap + fwd);
}
)";

const char *SPARK_SHADER = "shader_type spatial;\n"
						   "render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, skip_vertex_transform, fog_disabled;\n" FX_COMMON R"(
varying vec4 v_a; // age01, type, along (0 tail .. 1 head), flicker
varying float v_env;
varying vec4 v_col;

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 vel = MODEL_MATRIX[0].xyz;
	float t0 = MODEL_MATRIX[1].x, life = MODEL_MATRIX[1].y, size = MODEL_MATRIX[1].z;
	int ty = int(MODEL_MATRIX[2].x + 0.5);
	float seed = MODEL_MATRIX[2].y, zz = MODEL_MATRIX[2].z;
	float age = fx_time - t0;
	float env = 1.0;
	bool alive = life > 0.0;
	if (ty == 3) {
		bool ok;
		age = loop_age(t0, life, seed, zz, env, ok);
		alive = alive && ok;
	}
	alive = alive && age >= 0.0 && age <= life;
	float f = clamp(age / max(life, 0.001), 0.0, 1.0);
	float k = 1.2, g = 9.8, wk = 0.0, w = 0.05, stretch = 0.035;
	if (ty == 1) { k = 1.6; g = -0.6; wk = 0.8; w = 0.07; stretch = 0.05; }
	else if (ty == 2) { k = 0.6; w = 0.06; stretch = 0.03; }
	else if (ty == 3) { k = 0.8; g = -0.9; wk = 1.0; w = 0.06; stretch = 0.06; }
	else if (ty == 4) { k = 0.8; w = 0.07; stretch = 0.015; }
	w *= size;
	float e = (1.0 - exp(-k * age)) / k;
	vec3 pos = o + vel * e + vec3(0.0, -0.5 * g * age * age, 0.0) + wind * (wk * age);
	vec3 v = vel * exp(-k * age) + vec3(0.0, -g * age, 0.0) + wind * wk;
	if (ty == 1 || ty == 3) {
		pos += vec3(sin(age * 5.0 + seed * 40.0), 0.0, cos(age * 4.3 + seed * 23.0)) * (0.25 * min(age, 1.0));
	} else if (pos.y < zz + 0.02) {
		pos.y = zz + 0.02; // skids along the ground
		v = vec3(v.x, 0.0, v.z) * 0.3;
	}
	vec3 hv = (VIEW_MATRIX * vec4(pos, 1.0)).xyz;
	vec3 tv = (VIEW_MATRIX * vec4(pos - v * stretch, 1.0)).xyz;
	vec2 ax = hv.xy - tv.xy;
	float L = length(ax);
	vec2 d2 = L > 0.0001 ? ax / L : vec2(0.0, 1.0);
	float along = VERTEX.y + 0.5;
	vec3 c = mix(tv, hv, along);
	c.xy += d2 * ((along - 0.5) * w);
	VERTEX = alive ? c + vec3(vec2(-d2.y, d2.x) * (VERTEX.x * w), 0.0) : vec3(0.0);
	v_a = vec4(f, float(ty), along, 0.7 + 0.3 * sin(age * 23.0 + seed * 71.0));
	v_env = env;
	v_col = COLOR;
}

void fragment() {
	int ty = int(v_a.y + 0.5);
	float f = v_a.x;
	float d = abs(UV.x * 2.0 - 1.0);
	float core = (1.0 - d * d) * smoothstep(0.0, 0.35, v_a.z);
	vec3 col = vec3(0.0);
	float a = 0.0;
	if (ty == 0) {
		col = vec3(1.0, 0.85, 0.55) * 7.0 * core * (1.0 - f) * v_col.rgb;
	} else if (ty == 1 || ty == 3) {
		col = vec3(1.0, 0.42, 0.1) * 4.0 * core * (1.0 - f * f) * v_a.w * v_env * v_col.rgb;
	} else if (ty == 2) {
		a = core * (1.0 - smoothstep(0.7, 1.0, f));
		col = vec3(0.2, 0.01, 0.01) * a * mix(0.5, 1.0, ambient.r);
	} else {
		a = core * (1.0 - smoothstep(0.7, 1.0, f)) * v_col.a;
		col = v_col.rgb * ambient * a;
	}
	if (ty < 2 || ty == 3) {
		col *= 1.0 + 1.5 * dp_thermal; // sparks and embers: hot in the thermal view
	}
	ALBEDO = col;
	ALPHA = clamp(a, 0.0, 1.0);
}
)";

const char *CHUNK_SHADER = "shader_type spatial;\n"
						   "render_mode skip_vertex_transform, cull_back;\n"
						   "uniform float fx_time = 0.0;\n"
						   R"(
varying vec3 v_col;
varying float v_metal;

mat3 rot_axis(vec3 a, float ang) {
	float c = cos(ang), s = sin(ang), t = 1.0 - c;
	return mat3(vec3(t * a.x * a.x + c, t * a.x * a.y + s * a.z, t * a.x * a.z - s * a.y),
			vec3(t * a.x * a.y - s * a.z, t * a.y * a.y + c, t * a.y * a.z + s * a.x),
			vec3(t * a.x * a.z + s * a.y, t * a.y * a.z - s * a.x, t * a.z * a.z + c));
}

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 vel = MODEL_MATRIX[0].xyz;
	float t0 = MODEL_MATRIX[1].x, life = MODEL_MATRIX[1].y, size = MODEL_MATRIX[1].z;
	int ty = int(MODEL_MATRIX[2].x + 0.5);
	float seed = MODEL_MATRIX[2].y, gy = MODEL_MATRIX[2].z;
	float age = fx_time - t0;
	bool alive = life > 0.0 && age >= 0.0 && age <= life;
	// Ballistic arc, one bounce (velocity kept 35 % along, 30 % up), then rests on the ground.
	const float G = 9.8;
	float lift = size * 0.25;
	float h0 = max(o.y - gy - lift, 0.0);
	float t1 = (vel.y + sqrt(vel.y * vel.y + 2.0 * G * h0)) / G;
	vec3 pos;
	float tmove;
	if (age < t1) {
		pos = o + vel * age;
		pos.y -= 0.5 * G * age * age;
		tmove = age;
	} else {
		vec3 p1 = o + vel * t1;
		p1.y = gy + lift;
		vec3 v2 = vec3(vel.x * 0.35, -(vel.y - G * t1) * 0.3, vel.z * 0.35);
		float t2 = 2.0 * v2.y / G;
		float tb = age - t1;
		if (tb < t2) {
			pos = p1 + v2 * tb;
			pos.y -= 0.5 * G * tb * tb;
			tmove = age;
		} else {
			pos = p1 + vec3(v2.x, 0.0, v2.z) * t2;
			tmove = t1 + t2;
		}
	}
	vec3 axis = normalize(vec3(sin(seed * 91.0), cos(seed * 37.0), sin(seed * 13.0) + 0.2));
	float spin = (ty == 3 ? 25.0 : 9.0) * (0.5 + fract(seed * 5.3));
	mat3 R = rot_axis(axis, seed * 6.2832 + spin * tmove);
	vec3 scl = vec3(1.0);
	if (ty == 0) { scl = vec3(1.0, 0.75, 0.9); }
	else if (ty == 1) { scl = vec3(1.0, 0.6, 0.8); }
	else if (ty == 2) { scl = vec3(0.3, 0.25, 1.6); }
	else if (ty == 3) { scl = vec3(0.3, 0.3, 1.0); }
	else if (ty == 4) { scl = vec3(1.0, 0.18, 0.7); }
	float shrink = 1.0 - smoothstep(life - 0.8, life, age);
	vec3 world = pos + R * (VERTEX * scl * (size * shrink));
	VERTEX = alive ? (VIEW_MATRIX * vec4(world, 1.0)).xyz : vec3(0.0);
	NORMAL = normalize(mat3(VIEW_MATRIX) * (R * (NORMAL / scl)));
	v_col = COLOR.rgb;
	v_metal = 1.0 - COLOR.a;
}

void fragment() {
	ALBEDO = v_col;
	METALLIC = v_metal;
	ROUGHNESS = mix(0.95, 0.35, v_metal);
}
)";

const char *DECAL_SHADER = "shader_type spatial;\n"
						   "render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, skip_vertex_transform, fog_disabled;\n"
						   "uniform float fx_time = 0.0;\n"
						   R"(
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
uniform float light_level = 1.0; // unshaded: lighter craters rims follow the daylight (dark at night)
varying vec4 v_a; // grow 0..1, fade, glow, seed
varying float v_type;

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 nrm = normalize(MODEL_MATRIX[0].xyz + vec3(0.0, 0.001, 0.0));
	float t0 = MODEL_MATRIX[1].x, life = MODEL_MATRIX[1].y, size = MODEL_MATRIX[1].z;
	float ty = MODEL_MATRIX[2].x, seed = MODEL_MATRIX[2].y, grow_t = MODEL_MATRIX[2].z;
	float age = fx_time - t0;
	bool alive = life > 0.0 && age >= 0.0 && age <= life;
	float grow = clamp(age / max(grow_t, 0.05), 0.0, 1.0);
	float fade = 1.0 - smoothstep(life * 0.5, life, age);
	// Scorch: embers glow for a few seconds; charred ground glows while it grows (fire burning).
	float glow = ty < 0.5 ? 1.0 - smoothstep(0.0, 5.0, age) : (1.0 - smoothstep(0.8, 1.0, grow)) * smoothstep(0.0, 2.0, age);
	if (ty > 1.5) { glow = 1.0 - smoothstep(0.0, 3.0, age); } // crater: the bowl glows for a moment
	vec3 tng = normalize(cross(nrm, vec3(0.0, 0.0, 1.0)));
	vec3 bit = cross(tng, nrm);
	float a = seed * 6.2832;
	vec2 q = mat2(vec2(cos(a), sin(a)), vec2(-sin(a), cos(a))) * VERTEX.xy;
	vec3 world = o + (tng * q.x + bit * q.y) * (2.0 * size);
	VERTEX = alive ? (VIEW_MATRIX * vec4(world, 1.0)).xyz : vec3(0.0);
	v_a = vec4(sqrt(grow), fade, glow, seed);
	v_type = ty;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p) / max(v_a.x, 0.05);
	float n = texture(noise_tex, UV * 0.8 + v_a.w * 5.0).r;
	float n2 = texture(noise_tex, UV * 2.6 + v_a.w * 9.0).g;
	if (v_type > 1.5) {
		// Crater (phase 6): a dark bowl of torn earth, a brown rim of thrown-out soil and rays of
		// spatter beyond it; the rim tone follows the daylight (unshaded decal), the bowl stays dark.
		float rr = length(p) / max(v_a.x, 0.05);
		float ang = atan(p.y, p.x + 1e-6);
		float ray = texture(noise_tex, vec2(ang * 0.9 + v_a.w * 7.0, 0.31 + v_a.w)).r;
		float bowl = smoothstep(0.6, 0.3, rr + (n - 0.5) * 0.3);
		float rq = (rr - 0.66 - (n - 0.5) * 0.14) / 0.15;
		float rim = exp(-rq * rq);
		float rays = smoothstep(0.52, 0.78, ray) * smoothstep(1.15, 0.62, rr) * smoothstep(0.5, 0.7, rr) * (0.5 + 0.5 * n2);
		float edge = 1.0 - smoothstep(0.8, 0.98, length(p));
		vec3 deep = mix(vec3(0.028, 0.022, 0.018), vec3(0.05, 0.04, 0.03), n2);
		vec3 soil = mix(vec3(0.15, 0.115, 0.08), vec3(0.23, 0.18, 0.125), n2);
		// Unshaded, so do the night by hand: the soil loses its colour under the moon (cool grey, as the
		// night grade does to the terrain) and goes dark; the rim and rays thin out so the ground shows.
		float ll = clamp(light_level, 0.0, 1.0);
		vec3 moon = vec3(dot(soil, vec3(0.3, 0.59, 0.11))) * vec3(0.85, 0.95, 1.1);
		soil = mix(moon * 0.35, soil, smoothstep(0.1, 0.7, ll));
		deep *= mix(0.6, 1.0, ll);
		float ab = bowl * 0.94;
		float ar = max(rim * 0.8, rays * 0.65) * (1.0 - bowl) * mix(0.55, 1.0, ll);
		float ac = clamp(ab + ar, 0.0, 1.0) * edge * v_a.y;
		vec3 cc = mix(soil, deep, smoothstep(0.0, 0.8, bowl));
		float n3c = texture(noise_tex, UV * 5.0 + v_a.w * 13.0).g;
		vec3 emb = vec3(1.0, 0.33, 0.05) * v_a.z * smoothstep(0.7, 0.86, n3c) * bowl * 2.0;
		ALBEDO = cc * ac + emb * ac;
		ALPHA = ac;
	} else {
	float m = smoothstep(0.95, 0.3, r + (n - 0.5) * 0.7) * (1.0 - smoothstep(0.75, 0.98, length(p))); // never cut by the quad edge
	float a = m * 0.88 * v_a.y;
	vec3 col = mix(vec3(0.012, 0.01, 0.009), vec3(0.06, 0.05, 0.04), n2) * a;
	float n3 = texture(noise_tex, UV * 5.0 + v_a.w * 13.0).g;
	float ember = v_a.z * smoothstep(0.72, 0.86, n3) * smoothstep(0.8, 0.15, r) * m;
	col += vec3(1.0, 0.33, 0.05) * ember * 2.2;
	ALBEDO = col;
	ALPHA = clamp(a, 0.0, 1.0);
	}
}
)";

// Tyre and track prints (phase 4): a flat strip on the ground along `dir`, multiplied onto the
// terrain (darkens it the same by day and by night, no lighting). Instance data as the decals:
//   [0] ground normal, [1] (start, life, half length), [2] (kind, direction angle, half width),
//   COLOR.a strength. Soft ends so consecutive segments overlap without seams.
const char *MARK_SHADER = "shader_type spatial;\n"
						  "render_mode unshaded, blend_mul, depth_draw_never, cull_disabled, shadows_disabled, skip_vertex_transform, fog_disabled;\n"
						  "uniform float fx_time = 0.0;\n"
						  R"(
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable;
varying vec4 v_a; // fade, kind, length (m), strength
varying vec2 v_w; // world xz

void vertex() {
	vec3 o = MODEL_MATRIX[3].xyz;
	vec3 nrm = normalize(MODEL_MATRIX[0].xyz + vec3(0.0, 0.001, 0.0));
	float t0 = MODEL_MATRIX[1].x, life = MODEL_MATRIX[1].y, hl = MODEL_MATRIX[1].z;
	float kind = MODEL_MATRIX[2].x, ang = MODEL_MATRIX[2].y, hw = MODEL_MATRIX[2].z;
	float age = fx_time - t0;
	bool alive = life > 0.0 && age >= 0.0 && age <= life;
	vec3 d = vec3(cos(ang), 0.0, sin(ang));
	vec3 t = normalize(d - nrm * dot(d, nrm));
	vec3 b = cross(nrm, t);
	vec3 world = o + b * (VERTEX.x * 2.0 * hw) + t * (VERTEX.y * 2.0 * hl);
	VERTEX = alive ? (VIEW_MATRIX * vec4(world, 1.0)).xyz : vec3(0.0);
	// Fresh prints are darkest (moist soil turned over), then dry out and fade.
	float fade = (1.0 - smoothstep(life * 0.25, life, age)) * mix(1.0, 0.75, smoothstep(0.0, 20.0, age));
	v_a = vec4(fade, kind, hl * 2.0, COLOR.a);
	v_w = world.xz;
}

void fragment() {
	float x = UV.x, y = 1.0 - UV.y; // across 0..1, along 0..1 (back to front)
	float side = smoothstep(0.0, 0.18, x) * (1.0 - smoothstep(0.82, 1.0, x));
	float ends = smoothstep(0.0, 0.15, y) * (1.0 - smoothstep(0.85, 1.0, y));
	float along = y * v_a.z;
	float pat;
	if (v_a.y > 0.5) {
		// Track: link plates with grousers across the belt, a guide groove in the middle.
		float g = fract(along / 0.32);
		pat = mix(0.68, 1.0, smoothstep(0.08, 0.16, g) * (1.0 - smoothstep(0.52, 0.6, g)));
		pat *= mix(1.0, 0.6, 1.0 - smoothstep(0.03, 0.07, abs(x - 0.5)));
	} else {
		// Tyre: chevron lugs, a solid centre rib.
		float g = fract((along + abs(x - 0.5) * 0.55) / 0.26);
		pat = mix(0.62, 1.0, smoothstep(0.1, 0.2, g) * (1.0 - smoothstep(0.55, 0.65, g)));
		pat = mix(pat, 0.8, 1.0 - smoothstep(0.06, 0.1, abs(x - 0.5)));
	}
	float n = texture(noise_tex, v_w * 0.21).r;
	float n2 = texture(noise_tex, v_w * 0.9).g;
	float a = side * ends * v_a.x * v_a.w * pat * mix(0.62, 1.0, smoothstep(0.2, 0.65, n * 0.7 + n2 * 0.5));
	// Multiply blend: 1 keeps the ground, the darkest print keeps ~28 % (wet, compacted, browner):
	// reads on pale sand, on dirt and through the pressed-down grass alike.
	ALBEDO = mix(vec3(1.0), vec3(0.3, 0.27, 0.23), clamp(a, 0.0, 1.0));
	ALPHA = 1.0;
}
)";

// Flare star: camera-facing quad, white-hot core plus a soft warm halo (additive; bloom and, in
// Forward+, the night fog round the flare light do the rest). Size rides on the node scale.
const char *FLARE_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled;
void vertex() {
	MODELVIEW_MATRIX = VIEW_MATRIX * mat4(INV_VIEW_MATRIX[0] * length(MODEL_MATRIX[0].xyz), INV_VIEW_MATRIX[1] * length(MODEL_MATRIX[1].xyz),
			INV_VIEW_MATRIX[2], MODEL_MATRIX[3]);
}
void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r2 = dot(p, p);
	float core = exp(-r2 * 140.0);
	float halo = exp(-r2 * 7.0) * max(1.0 - r2, 0.0);
	ALBEDO = vec3(1.0, 0.92, 0.78) * (core * 24.0 + halo * 0.45) + vec3(1.0) * exp(-r2 * 600.0) * 20.0;
}
)";

Ref<ShaderMaterial> fx_mat(const char *code) {
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(String(code));
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(sh);
	return m;
}

uint32_t hash_u32(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352dU;
	h ^= h >> 15;
	h *= 0x846ca68bU;
	h ^= h >> 16;
	return h;
}

// Tileable fbm value noise: R low frequency, G higher frequency (flames, smoke, scorch).
Ref<Texture2D> make_noise_texture() {
	const int N = 128;
	auto lattice = [](int x, int y, int period, uint32_t salt) {
		x = ((x % period) + period) % period;
		y = ((y % period) + period) % period;
		return static_cast<float>(hash_u32(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ salt) & 0xFFFFu) / 65535.0f;
	};
	auto vnoise = [&](float x, float y, int period, uint32_t salt) {
		const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
		const float fx = x - xi, fy = y - yi;
		const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
		const float a = lattice(xi, yi, period, salt), b = lattice(xi + 1, yi, period, salt);
		const float c = lattice(xi, yi + 1, period, salt), d = lattice(xi + 1, yi + 1, period, salt);
		return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
	};
	auto fbm = [&](float u, float v, int base, uint32_t salt) {
		float sum = 0.0f, amp = 0.5f, norm = 0.0f;
		int freq = base;
		for (int o = 0; o < 4; ++o) {
			sum += amp * vnoise(u * freq, v * freq, freq, salt + static_cast<uint32_t>(o) * 101u);
			norm += amp;
			amp *= 0.5f;
			freq *= 2;
		}
		return sum / norm;
	};
	Ref<Image> img = Image::create_empty(N, N, false, Image::FORMAT_RGBA8);
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			const float u = static_cast<float>(x) / N, v = static_cast<float>(y) / N;
			// Stretch the contrast a little (fbm bunches up around 0.5).
			const float r = std::clamp((fbm(u, v, 4, 17u) - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f);
			const float g = std::clamp((fbm(u, v, 8, 911u) - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f);
			img->set_pixel(x, y, Color(r, g, 0.0f, 1.0f));
		}
	}
	img->generate_mipmaps();
	return ImageTexture::create_from_image(img);
}

Ref<ArrayMesh> arrays_mesh(const PackedVector3Array &v, const PackedVector3Array &n, const PackedVector2Array &uv, const Ref<Material> &mat) {
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = v;
	if (n.size() > 0) {
		arrays[Mesh::ARRAY_NORMAL] = n;
	}
	if (uv.size() > 0) {
		arrays[Mesh::ARRAY_TEX_UV] = uv;
	}
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	m->surface_set_material(0, mat);
	return m;
}

// Unit quad in XY (billboards, decals): UV (0,0) at the top left.
Ref<ArrayMesh> make_quad(const Ref<Material> &mat) {
	PackedVector3Array v;
	PackedVector2Array uv;
	const Vector3 p[4] = { Vector3(-0.5f, -0.5f, 0), Vector3(0.5f, -0.5f, 0), Vector3(0.5f, 0.5f, 0), Vector3(-0.5f, 0.5f, 0) };
	const Vector2 t[4] = { Vector2(0, 1), Vector2(1, 1), Vector2(1, 0), Vector2(0, 0) };
	const int idx[6] = { 0, 2, 1, 0, 3, 2 };
	for (int i : idx) {
		v.push_back(p[i]);
		uv.push_back(t[i]);
	}
	return arrays_mesh(v, PackedVector3Array(), uv, mat);
}

// Flat-shaded closed mesh from triangles; each face is turned to point away from `centre`
// (clockwise front faces, the Godot convention).
struct SolidBuilder {
	PackedVector3Array v, n;
	void tri(Vector3 a, Vector3 b, Vector3 c, const Vector3 &centre) {
		Vector3 nn = (b - a).cross(c - a).normalized();
		if (nn.dot((a + b + c) / 3.0f - centre) > 0.0f) {
			std::swap(b, c);
		} else {
			nn = -nn;
		}
		v.push_back(a);
		v.push_back(b);
		v.push_back(c);
		for (int i = 0; i < 3; ++i) {
			n.push_back(nn);
		}
	}
};

// Lumpy chunk about 1 m across (scaled per instance): a box with jittered corners.
Ref<ArrayMesh> make_chunk_mesh(const Ref<Material> &mat) {
	Vector3 k[8];
	for (int i = 0; i < 8; ++i) {
		const float j = 0.18f;
		const uint32_t h = hash_u32(static_cast<uint32_t>(i) * 977u + 5u);
		k[i] = Vector3((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f) +
				Vector3(((h & 255u) / 255.0f - 0.5f) * j, (((h >> 8) & 255u) / 255.0f - 0.5f) * j, (((h >> 16) & 255u) / 255.0f - 0.5f) * j);
	}
	const int faces[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
	SolidBuilder sb;
	for (const auto &f : faces) {
		sb.tri(k[f[0]], k[f[1]], k[f[2]], Vector3());
		sb.tri(k[f[0]], k[f[2]], k[f[3]], Vector3());
	}
	return arrays_mesh(sb.v, sb.n, PackedVector2Array(), mat);
}

// Casing: hexagonal prism along Z, radius 0.5, length 1 (scaled per instance to a few cm).
Ref<ArrayMesh> make_casing_mesh(const Ref<Material> &mat) {
	SolidBuilder sb;
	const int S = 6;
	for (int i = 0; i < S; ++i) {
		const float a0 = 6.2832f * i / S, a1 = 6.2832f * (i + 1) / S;
		const Vector3 p0(std::cos(a0) * 0.5f, std::sin(a0) * 0.5f, -0.5f), p1(std::cos(a1) * 0.5f, std::sin(a1) * 0.5f, -0.5f);
		const Vector3 q0 = p0 + Vector3(0, 0, 1), q1 = p1 + Vector3(0, 0, 1);
		sb.tri(p0, p1, q1, Vector3());
		sb.tri(p0, q1, q0, Vector3());
		sb.tri(Vector3(0, 0, -0.5f), p0, p1, Vector3());
		sb.tri(Vector3(0, 0, 0.5f), q0, q1, Vector3());
	}
	return arrays_mesh(sb.v, sb.n, PackedVector2Array(), mat);
}

} // namespace

// ---------------------------------------------------------------- DPFx

void DPFx::init(Node3D *parent, const dp::TerrainMap *terrain) {
	if (m_puff_.is_null()) {
		sn_fx_time_ = StringName("fx_time");
		sn_wind_ = StringName("wind");
		sn_ambient_ = StringName("ambient");
		sn_density_ = StringName("density");
		noise_ = make_noise_texture();
		m_puff_ = fx_mat(PUFF_SHADER);
		sh_puff_hard_ = m_puff_->get_shader();
		sh_puff_soft_.instantiate();
		sh_puff_soft_->set_code(String("#define SOFT_PARTICLES\n") + PUFF_SHADER);
		m_puff_->set_shader_parameter("noise_tex", noise_);
		m_spark_ = fx_mat(SPARK_SHADER);
		m_chunk_ = fx_mat(CHUNK_SHADER);
		m_decal_ = fx_mat(DECAL_SHADER);
		m_decal_->set_shader_parameter("noise_tex", noise_);
		m_mark_ = fx_mat(MARK_SHADER);
		m_mark_->set_shader_parameter("noise_tex", noise_);
		m_mark_->set_render_priority(-5); // under the scorch marks
		// Draw order among transparents: decals on the ground first, then smoke, then sparks on top.
		m_decal_->set_render_priority(-4);
		m_puff_->set_render_priority(5);
		m_spark_->set_render_priority(6);
	}
	parent_ = parent;
	terrain_ = terrain;
	auto make_ring = [&](Ring &r, int size, const Ref<Mesh> &mesh) {
		r = Ring();
		r.size = size;
		r.mm.instantiate();
		r.mm->set_transform_format(MultiMesh::TRANSFORM_3D);
		r.mm->set_use_colors(true);
		r.mm->set_mesh(mesh);
		r.mm->set_instance_count(size); // all zero = life 0 = not drawn
		r.rid = r.mm->get_rid();
		r.buf.resize(static_cast<int64_t>(size) * Ring::STRIDE);
		r.buf.fill(0.0f);
		r.dirty.reserve(64);
		// Pull the instance data into the CPU-side cache now (first per-instance write), not on the
		// first explosion.
		r.mm->set_instance_color(0, Color(0, 0, 0, 0));
		r.inst = memnew(MultiMeshInstance3D);
		r.inst->set_name("Fx");
		r.inst->set_multimesh(r.mm);
		r.inst->set_custom_aabb(FX_AABB);
		r.inst->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		parent->add_child(r.inst);
		r.inst->set_visible(false); // nothing alive yet (update() shows a pool while it has live particles)
		r.shown = false;
	};
	const Ref<ArrayMesh> quad_puff = make_quad(m_puff_), quad_spark = make_quad(m_spark_), quad_decal = make_quad(m_decal_);
	make_ring(marks_, TRACK_MARKS, make_quad(m_mark_));
	make_ring(decals_, DECALS, quad_decal);
	make_ring(puffs_, PUFFS, quad_puff);
	make_ring(fire_puffs_, MAX_FIRES * (FIRE_PUFFS + COLUMN_PUFFS), quad_puff);
	make_ring(sparks_, SPARKS, quad_spark);
	make_ring(fire_sparks_, MAX_FIRES * FIRE_EMBERS, quad_spark);
	make_ring(chunks_, CHUNKS, make_chunk_mesh(m_chunk_));
	make_ring(casings_, CASINGS, make_casing_mesh(m_chunk_));
	fires_.assign(MAX_FIRES, FireSlot());
	light_srcs_.clear();
	lights_.clear();
	for (int i = 0; i < MAX_LIGHTS; ++i) {
		OmniLight3D *l = memnew(OmniLight3D);
		l->set_name("FxLight");
		l->set_shadow(false);
		l->set_visible(false);
		l->set_param(Light3D::PARAM_ATTENUATION, 1.4f);
		parent->add_child(l);
		lights_.push_back(l);
	}
	// Flares: a camera-facing white-hot point with a soft halo (bloom does the rest) and a strong
	// warm-white light each, hidden while the slot is free.
	if (m_flare_.is_null()) {
		m_flare_ = fx_mat(FLARE_SHADER);
	}
	Ref<QuadMesh> fq;
	fq.instantiate();
	fq->set_size(Vector2(3.0f, 3.0f));
	fq->set_material(m_flare_);
	for (Flare &f : flares_) {
		f = Flare();
		f.light = memnew(OmniLight3D);
		f.light->set_name("FlareLight");
		f.light->set_color(Color(1.0f, 0.93f, 0.8f));
		f.light->set_param(Light3D::PARAM_RANGE, 60.0f);
		f.light->set_param(Light3D::PARAM_ATTENUATION, 0.6f); // reaches the ground from 35-60 m up
		f.light->set_param(Light3D::PARAM_SIZE, 0.4f);
		f.light->set_param(Light3D::PARAM_SHADOW_BIAS, 0.08f);
		f.light->set_shadow_mode(OmniLight3D::SHADOW_DUAL_PARABOLOID);
		f.light->set_shadow(false);
		f.light->set_visible(false);
		parent->add_child(f.light);
		f.glow = memnew(MeshInstance3D);
		f.glow->set_mesh(fq);
		f.glow->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		f.glow->set_visible(false);
		parent->add_child(f.glow);
	}
	shake_ = 0.0f;
	set_quality(quality_);
}

void DPFx::set_quality(int q) {
	quality_ = std::clamp(q, 0, 3);
	if (m_puff_.is_valid()) {
		const Ref<Shader> &want = quality_ >= 2 ? sh_puff_soft_ : sh_puff_hard_;
		if (m_puff_->get_shader() != want) {
			m_puff_->set_shader(want);
			// Re-send everything the new shader reads (render may happen before the next update()).
			m_puff_->set_shader_parameter("noise_tex", noise_);
			m_puff_->set_shader_parameter(sn_fx_time_, time_);
			sent_wind_ = Vector3(1e9f, 0, 0);
			sent_amb_ = Vector3(-1, -1, -1);
			m_puff_->set_shader_parameter(sn_wind_, last_wind_);
			m_puff_->set_shader_parameter(sn_ambient_, last_amb_);
			sent_day_ = -1.0f;
		}
		m_puff_->set_shader_parameter(sn_density_, Q_DENSITY[quality_]);
		m_spark_->set_shader_parameter(sn_density_, Q_DENSITY[quality_]);
	}
	// Fires beyond the cap keep their slots but the oldest are let go when a new one starts.
}

float DPFx::rnd() {
	rng_ ^= rng_ << 13;
	rng_ ^= rng_ >> 17;
	rng_ ^= rng_ << 5;
	return static_cast<float>(rng_ & 0xFFFFFFu) / 16777215.0f;
}

Vector3 DPFx::rnd_dir(float up_min) {
	const float y = rnd(up_min, 1.0f);
	const float a = rnd(0.0f, 6.2832f);
	const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
	return Vector3(std::cos(a) * r, y, std::sin(a) * r);
}

float DPFx::ground(float x, float z) const {
	if (!terrain_ || terrain_->w == 0) {
		return 0.0f;
	}
	return terrain_->height_at(x, z);
}

Vector3 DPFx::ground_normal(float x, float z) const {
	const float e = 1.0f;
	const float dx = ground(x + e, z) - ground(x - e, z), dz = ground(x, z + e) - ground(x, z - e);
	return Vector3(-dx, 2.0f * e, -dz).normalized();
}

void DPFx::emit(Ring &r, const Vector3 &o, const Vector3 &vel, float t0, float life, float size, float type, float seed, float z,
		const Color &col) {
	if (!r.mm.is_valid()) {
		return;
	}
	put(r, r.take(), o, vel, t0, life, size, type, seed, z, col);
	r.alive_until = std::max(r.alive_until, t0 + life);
}

void DPFx::put(Ring &r, int i, const Vector3 &o, const Vector3 &vel, float t0, float life, float size, float type, float seed, float z,
		const Color &col) {
	// Godot's MultiMesh buffer layout: the 3x4 transform by rows, then the colour. The shaders read
	// the basis columns: [0] velocity, [1] (start, life, size), [2] (type, seed, z).
	float *d = r.buf.ptrw() + static_cast<int64_t>(i) * Ring::STRIDE;
	d[0] = vel.x, d[1] = t0, d[2] = type, d[3] = o.x;
	d[4] = vel.y, d[5] = life, d[6] = seed, d[7] = o.y;
	d[8] = vel.z, d[9] = size, d[10] = z, d[11] = o.z;
	// Tints are authored in sRGB (like the palette); the shaders work in linear.
	const Color lin = col.srgb_to_linear();
	d[12] = lin.r, d[13] = lin.g, d[14] = lin.b, d[15] = col.a;
	if (!r.all_dirty) {
		r.dirty.push_back(i);
	}
	if (!r.shown) {
		// Spawned into a hidden pool (e.g. from a script after this frame's update): draw it this frame.
		r.shown = true;
		r.inst->set_visible(true);
	}
}

void DPFx::flush_ring(Ring &r) {
	if (!r.mm.is_valid() || (!r.all_dirty && r.dirty.empty())) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (r.all_dirty) {
		rs->multimesh_set_buffer(r.rid, r.buf);
		++flush_buffer_uploads_;
	} else {
		const float *b = r.buf.ptr();
		for (int i : r.dirty) {
			const float *d = b + static_cast<int64_t>(i) * Ring::STRIDE;
			rs->multimesh_instance_set_transform(r.rid, i, Transform3D(d[0], d[1], d[2], d[4], d[5], d[6], d[8], d[9], d[10], d[3], d[7], d[11]));
			rs->multimesh_instance_set_color(r.rid, i, Color(d[12], d[13], d[14], d[15]));
		}
		flush_instance_writes_ += static_cast<int>(r.dirty.size());
	}
	r.all_dirty = false;
	r.dirty.clear();
}

void DPFx::flush() {
	if (!ready()) {
		return;
	}
	for (Ring *r : rings()) {
		flush_ring(*r);
	}
}

void DPFx::explosion(const Vector3 &pos, float size) {
	if (!ready()) {
		return;
	}
	const float s = std::clamp(size, 0.2f, 6.0f); // up to the jet's fuel-air bomb (~5)
	// Phase 6 budget: a salvo or a bomb stick landing in one frame shares one particle budget, so a
	// barrage costs about as much to draw as a few blasts instead of growing without bound.
	blast_load_ += s;
	const float bscale = budget_scale();
	const float m = Q_SPAWN[quality_] * bscale;
	const float rs = std::sqrt(s);
	const float g = ground(pos.x, pos.z);
	const Vector3 base(pos.x, std::max(pos.y, g), pos.z);
	const Vector3 up(0, 1, 0);
	const float t = time_;
	// Small blasts (a wall section) are mostly dust and debris; the fireball grows in with size.
	const float fire_k = std::clamp((s - 0.25f) / 0.6f, 0.15f, 1.0f);
	auto count = [&](float n) { return std::max(1, static_cast<int>(std::lround(n * m))); };

	emit(puffs_, base + up * (0.6f * s), Vector3(), t, 0.14f, 3.2f * s, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
	// Shockwave along the ground: ring plus dust pushed outwards.
	emit(puffs_, Vector3(base.x, g + 0.15f, base.z), Vector3(), t, 0.5f + 0.1f * s, 5.5f * s, P_SHOCK, rnd(), 0.0f, Color(0.5f, 0.45f, 0.36f, 1.0f));
	for (int i = 0, n = count(8.0f + 6.0f * s); i < n; ++i) {
		const float a = 6.2832f * i / n + rnd(0.0f, 0.4f);
		const Vector3 vel = Vector3(std::cos(a), 0.12f, std::sin(a)) * rnd(7.0f, 12.0f) * rs;
		const float sh = rnd(0.85f, 1.1f);
		emit(puffs_, Vector3(base.x, g + 0.4f, base.z), vel, t + rnd(0.0f, 0.05f), rnd(1.5f, 2.6f), rnd(1.0f, 1.6f) * rs, P_DUST, rnd(), 0.0f,
				Color(0.46f * sh, 0.41f * sh, 0.33f * sh, 0.75f));
	}
	// Dirt thrown straight up.
	for (int i = 0, n = count(4.0f + 4.0f * s); i < n; ++i) {
		const Vector3 vel = Vector3(rnd(-2.0f, 2.0f), rnd(6.0f, 11.0f), rnd(-2.0f, 2.0f)) * rs;
		emit(puffs_, base + up * 0.3f, vel, t, rnd(0.9f, 1.5f), rnd(0.6f, 1.0f) * rs, P_DIRT, rnd(), 0.0f, Color(0.3f, 0.25f, 0.18f, 0.9f));
	}
	// Fireball after the dust and dirt (instances draw in spawn order, so it sits on top of them),
	// then the smoke that rises out of it.
	for (int i = 0, n = count((6.0f + 8.0f * s) * fire_k); i < n; ++i) {
		Vector3 d = rnd_dir(-0.3f);
		d.y = std::fabs(d.y) * 0.8f + 0.2f;
		const Vector3 vel = d.normalized() * rnd(2.5f, 6.5f) * rs;
		emit(puffs_, base + up * (0.4f * s) + d * (0.3f * s), vel, t + rnd(0.0f, 0.06f), rnd(1.4f, 2.4f) * rs, rnd(1.2f, 1.9f) * s * (0.6f + 0.4f * fire_k),
				P_FIREBALL, rnd(), 0.0f, Color(1, 1, 1, 1));
	}
	// Rising black smoke after the fireball collapses (wind takes it).
	for (int i = 0, n = count(4.0f + 6.0f * s); i < n; ++i) {
		const Vector3 vel(rnd(-0.8f, 0.8f) * s, rnd(1.5f, 3.0f) * rs, rnd(-0.8f, 0.8f) * s);
		const Vector3 o = base + up * (0.8f * s) + Vector3(rnd(-0.5f, 0.5f), 0.0f, rnd(-0.5f, 0.5f)) * s;
		const float sh = rnd(0.1f, 0.17f);
		emit(puffs_, o, vel, t + rnd(0.15f, 0.7f), rnd(6.0f, 10.0f) * std::pow(s, 0.3f), rnd(1.6f, 2.4f) * s, P_SMOKE, rnd(), 0.0f,
				Color(sh, sh * 0.93f, sh * 0.86f, 0.92f * (0.5f + 0.5f * fire_k)));
	}
	// Debris and clods on ballistic arcs (lit, bounce once).
	for (int i = 0, n = count(8.0f + 10.0f * s); i < n; ++i) {
		const Vector3 vel = rnd_dir(0.35f) * rnd(5.0f, 13.0f) * rs;
		const bool stone = rnd() < 0.35f;
		const float sh = rnd(0.8f, 1.15f);
		const Color c = stone ? Color(0.42f * sh, 0.41f * sh, 0.38f * sh, 1.0f) : Color(0.24f * sh, 0.19f * sh, 0.13f * sh, 1.0f);
		emit(chunks_, base + up * 0.3f, vel, t, rnd(4.0f, 7.0f), rnd(0.12f, 0.3f) * (0.7f + 0.3f * s), stone ? C_STONE : C_CLOD, rnd(), g, c);
	}
	// Sparks and embers.
	for (int i = 0, n = count((12.0f + 14.0f * s) * fire_k); i < n; ++i) {
		emit(sparks_, base + up * 0.5f, rnd_dir(0.1f) * rnd(9.0f, 24.0f), t, rnd(0.35f, 0.9f), 1.0f, S_SPARK, rnd(), g, Color(1, 1, 1, 1));
	}
	for (int i = 0, n = count((6.0f + 8.0f * s) * fire_k); i < n; ++i) {
		emit(sparks_, base + up * 1.0f, rnd_dir(0.3f) * rnd(2.0f, 6.0f) + up * 2.0f, t + rnd(0.0f, 0.3f), rnd(1.8f, 3.2f), 1.0f, S_EMBER, rnd(), g,
				Color(1, 1, 1, 1));
	}
	scorch(base, 1.5f * s + 0.6f, 240.0f);
	if (bscale > 0.45f) { // far over budget the pooled lights are taken anyway; skip the extra sort entries
		// A short flash, not a lingering floodlight: a close-up salvo at night lit the whole screen
		// orange-beige for 0.6 s (energy 24 over 29 m per 155 mm round). Lower energy, reach and life,
		// and blasts of one frame share it (x budget share).
		add_light(base + up * (1.5f * s), Color(1.0f, 0.62f, 0.3f), (2.0f + 5.0f * s * fire_k) * bscale, 8.0f + 5.0f * s, 0.2f + 0.1f * s, 100.0f + s);
	}
	// Camera shake: stronger for bigger and closer blasts (distance to the camera's ground focus).
	const float d = (base - focus_).length();
	const float fall = std::clamp(1.0f - d / (70.0f + 30.0f * s), 0.0f, 1.0f);
	shake_ = std::min(1.0f, shake_ + 0.35f * s * fall);
}

void DPFx::impact(const Vector3 &pos, const Vector3 &normal, int surface, float delay) {
	if (!ready() || impacts_this_frame_ >= Q_IMPACTS[quality_]) {
		return;
	}
	++impacts_this_frame_;
	const float t = time_ + std::max(0.0f, delay);
	const float g = ground(pos.x, pos.z);
	const Vector3 n = normal.length_squared() > 1e-6f ? normal.normalized() : Vector3(0, 1, 0);
	auto jitter = [&](float a) { return Vector3(rnd(-a, a), rnd(-a, a), rnd(-a, a)); };
	switch (surface) {
		case SURF_FLESH:
			for (int i = 0; i < 2; ++i) {
				emit(puffs_, pos, n * rnd(0.8f, 2.0f) + jitter(0.6f), t, rnd(0.5f, 0.8f), rnd(0.55f, 0.85f), P_MIST, rnd(), 0.0f, Color(1, 1, 1, 1));
			}
			for (int i = 0; i < 4; ++i) {
				emit(sparks_, pos, n * 2.0f + jitter(2.5f) + Vector3(0, 1.5f, 0), t, rnd(0.5f, 0.9f), 1.4f, S_DROP, rnd(), g, Color(1, 1, 1, 1));
			}
			break;
		case SURF_METAL:
			emit(puffs_, pos + n * 0.05f, Vector3(), t, 0.06f, 0.45f, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
			for (int i = 0, k = 5 + static_cast<int>(rnd() * 4.0f); i < k; ++i) {
				emit(sparks_, pos, n * rnd(2.0f, 6.0f) + jitter(4.0f), t, rnd(0.2f, 0.55f), 0.7f, S_SPARK, rnd(), g, Color(1, 1, 1, 1));
			}
			break;
		case SURF_CONCRETE:
			for (int i = 0; i < 2; ++i) {
				emit(puffs_, pos, n * rnd(0.6f, 1.6f) + jitter(0.5f), t, rnd(1.0f, 1.6f), rnd(0.55f, 0.85f), P_DUST, rnd(), 0.0f, Color(0.58f, 0.57f, 0.53f, 0.7f));
			}
			for (int i = 0; i < 4; ++i) {
				emit(sparks_, pos, n * rnd(3.0f, 6.0f) + jitter(2.0f), t, rnd(0.6f, 1.0f), 1.0f, S_FLECK, rnd(), g, Color(0.55f, 0.54f, 0.5f, 1.0f));
			}
			if (quality_ >= 2) {
				emit(chunks_, pos, n * rnd(2.0f, 4.0f) + jitter(1.5f) + Vector3(0, 2.0f, 0), t, rnd(2.0f, 3.0f), rnd(0.05f, 0.09f), C_STONE, rnd(), g,
						Color(0.5f, 0.49f, 0.46f, 1.0f));
			}
			break;
		case SURF_WOOD:
			emit(puffs_, pos, n * rnd(0.6f, 1.2f), t, rnd(0.8f, 1.2f), rnd(0.3f, 0.45f), P_DUST, rnd(), 0.0f, Color(0.55f, 0.45f, 0.32f, 0.6f));
			if (quality_ >= 1) {
				for (int i = 0; i < 2; ++i) {
					emit(chunks_, pos, n * rnd(2.0f, 4.0f) + jitter(1.5f) + Vector3(0, 2.0f, 0), t, rnd(2.0f, 3.0f), rnd(0.08f, 0.14f), C_SPLINTER, rnd(), g,
							Color(0.5f, 0.38f, 0.24f, 1.0f));
				}
			}
			break;
		default: // SURF_DIRT
			for (int i = 0; i < 2; ++i) {
				emit(puffs_, pos, n * rnd(1.5f, 3.0f) + jitter(0.8f), t, rnd(0.6f, 0.9f), rnd(0.45f, 0.7f), P_DIRT, rnd(), 0.0f, Color(0.33f, 0.27f, 0.2f, 0.85f));
			}
			emit(puffs_, pos, n * 0.5f + jitter(0.3f), t, rnd(1.2f, 1.8f), rnd(0.7f, 1.0f), P_DUST, rnd(), 0.0f, Color(0.5f, 0.45f, 0.36f, 0.6f));
			for (int i = 0; i < 3; ++i) {
				emit(sparks_, pos, n * rnd(3.0f, 6.0f) + jitter(2.0f), t, rnd(0.5f, 0.9f), 1.4f, S_FLECK, rnd(), g, Color(0.22f, 0.18f, 0.13f, 1.0f));
			}
			break;
	}
}

void DPFx::scorch(const Vector3 &pos, float radius, float life) {
	if (!ready()) {
		return;
	}
	const float g = ground(pos.x, pos.z);
	emit(decals_, Vector3(pos.x, g + 0.06f + 0.01f * radius, pos.z), ground_normal(pos.x, pos.z), time_, life, radius, D_SCORCH, rnd(), 0.15f,
			Color(1, 1, 1, 1));
}

// ---------------------------------------------------------------- phase 6: artillery, air strikes, collapses

namespace {
// Per calibre: blast size (explosion()), crater radius (m, 0 = none), dirt fountain strength, smoke
// bank radius (m, 0 = none), extra camera shake (on top of the blast's own).
struct CalInfo {
	float blast, crater, fountain, bank, shake;
};
constexpr CalInfo CAL_INFO[DPFx::CAL_COUNT] = {
	{ 0.2f, 0.0f, 0.0f, 0.0f, 0.0f }, // 25 mm Gatling burst
	{ 0.55f, 0.8f, 0.25f, 0.0f, 0.0f }, // 40 mm Bofors
	{ 1.1f, 1.1f, 0.4f, 0.0f, 0.04f }, // helicopter rocket
	{ 1.2f, 1.3f, 0.5f, 0.0f, 0.05f }, // 81 mm mortar
	{ 2.0f, 2.1f, 1.0f, 5.0f, 0.15f }, // 105 mm (gunship howitzer)
	{ 2.4f, 2.6f, 1.3f, 6.0f, 0.2f }, // 155 mm howitzer
	{ 2.2f, 2.8f, 1.2f, 6.0f, 0.2f }, // scout helicopter bomb
	{ 3.2f, 4.5f, 2.2f, 9.0f, 0.35f }, // heavy bomb
	{ 5.0f, 0.0f, 0.0f, 16.0f, 0.5f }, // fuel-air bomb (no crater: it bursts above the ground)
};
} // namespace

void DPFx::shell_impact(const Vector3 &pos, int calibre, float boost) {
	if (!ready()) {
		return;
	}
	const int cal = std::clamp(calibre, 0, static_cast<int>(CAL_COUNT) - 1);
	const CalInfo &c = CAL_INFO[cal];
	const float g = ground(pos.x, pos.z);
	const Vector3 base(pos.x, g, pos.z);
	const Vector3 up(0, 1, 0);
	const float t = time_;
	explosion(base, c.blast + boost);
	const float m = Q_SPAWN[quality_] * budget_scale();
	auto count = [&](float n) { return std::max(1, static_cast<int>(std::lround(n * m))); };
	if (cal == CAL_25) {
		// The rest of the 30-round burst kicking up dirt round the aim point.
		for (int i = 0; i < 4; ++i) {
			const float a = 1.7f * static_cast<float>(i) + pos.x * 0.37f, r = 1.0f + 0.6f * static_cast<float>(i);
			const float x = pos.x + std::cos(a) * r, z = pos.z + std::sin(a) * r;
			impact(Vector3(x, ground(x, z) + 0.05f, z), up, SURF_DIRT, 0.04f * static_cast<float>(i + 1));
		}
		return;
	}
	if (cal == CAL_FAE) {
		// Fuel-air: a second burst as the cloud lights, a pressure ring of dust, a wide scorch.
		explosion(base + up * 4.0f, 3.5f);
		for (int i = 0, n = count(32.0f); i < n; ++i) {
			const float a = 6.2832f * static_cast<float>(i) / static_cast<float>(n);
			const Vector3 d(std::cos(a), 0.0f, std::sin(a));
			emit(puffs_, base + d * 6.0f + up * 0.5f, d * 22.0f, t, rnd(1.6f, 2.6f), 4.0f * rnd(0.8f, 1.2f), P_GROUND_DUST, rnd(), g, Color(0.52f, 0.46f, 0.36f, 0.8f));
		}
		emit(puffs_, Vector3(base.x, g + 0.2f, base.z), Vector3(), t + 0.05f, 0.45f, 60.0f, P_SHOCK, rnd(), 0.0f, Color(0.6f, 0.55f, 0.45f, 0.7f));
		scorch(base, 22.0f, 300.0f);
	}
	if (c.crater > 0.0f) {
		crater(base, c.crater * rnd(0.9f, 1.1f), Q_CRATER_LIFE[quality_]);
	}
	if (c.fountain > 0.0f) {
		// Dirt fountain: the shell buries itself before it bursts, so a column of dark soil shoots up
		// and falls back, clods fly high and a curtain of dust hangs where it came down.
		const float fr = std::sqrt(c.fountain);
		for (int i = 0, n = count(5.0f + 9.0f * c.fountain); i < n; ++i) {
			const Vector3 vel(rnd(-1.6f, 1.6f) * fr, rnd(16.0f, 26.0f) * fr, rnd(-1.6f, 1.6f) * fr);
			const float sh = rnd(0.8f, 1.1f);
			emit(puffs_, base + up * 0.4f, vel, t + rnd(0.0f, 0.1f), rnd(1.3f, 2.1f) * fr, rnd(0.9f, 1.4f) * (0.6f + 0.5f * c.fountain), P_DIRT, rnd(), 0.0f,
					Color(0.31f * sh, 0.25f * sh, 0.18f * sh, 0.8f));
		}
		for (int i = 0, n = count(4.0f + 8.0f * c.fountain); i < n; ++i) {
			const Vector3 vel = rnd_dir(0.75f) * rnd(10.0f, 18.0f) * fr;
			const float sh = rnd(0.8f, 1.15f);
			emit(chunks_, base + up * 0.5f, vel, t, rnd(5.0f, 7.0f), rnd(0.15f, 0.32f) * (0.7f + 0.3f * c.fountain), C_CLOD, rnd(), g, Color(0.22f * sh, 0.17f * sh, 0.12f * sh, 1.0f));
		}
		// The curtain is spread out round the column and kept thin: stacked concentric on the blast
		// (drawn over its smoke) it read as a flat brown disc.
		for (int i = 0, n = count(2.0f + 3.0f * c.fountain); i < n; ++i) {
			const float ca = rnd(0.0f, 6.2832f), cd = rnd(0.8f, 2.6f) * fr;
			const Vector3 o = base + Vector3(std::cos(ca) * cd, rnd(2.0f, 5.0f) * fr, std::sin(ca) * cd);
			emit(puffs_, o, Vector3(std::cos(ca) * 0.6f, rnd(-0.4f, 0.2f), std::sin(ca) * 0.6f), t + rnd(0.5f, 0.9f), rnd(3.0f, 4.5f), rnd(1.6f, 2.3f) * fr, P_DUST, rnd(), 0.0f,
					Color(0.42f, 0.36f, 0.28f, 0.42f));
		}
	}
	if (cal >= CAL_105) {
		// Pressure ring: a faint, fast, wide shock running out ahead of the dust.
		emit(puffs_, Vector3(base.x, g + 0.2f, base.z), Vector3(), t, 0.35f, 8.5f * c.blast, P_SHOCK, rnd(), 0.0f, Color(0.6f, 0.55f, 0.45f, 0.55f));
	}
	if (c.bank > 0.0f) {
		smoke_bank(base, c.bank, 22.0f + 2.5f * c.bank, cal == CAL_FAE ? 0.8f : 0.45f);
	}
	if (c.shake > 0.0f) {
		const float d = (base - focus_).length();
		const float fall = std::clamp(1.0f - d / (90.0f + 40.0f * c.blast), 0.0f, 1.0f);
		shake_ = std::min(1.0f, shake_ + c.shake * fall);
	}
}

void DPFx::crater(const Vector3 &pos, float radius, float life) {
	if (!ready() || radius <= 0.0f) {
		return;
	}
	const float g = ground(pos.x, pos.z);
	emit(decals_, Vector3(pos.x, g + 0.08f + 0.01f * radius, pos.z), ground_normal(pos.x, pos.z), time_, life, radius, D_CRATER, rnd(), 0.08f, Color(1, 1, 1, 1));
}

void DPFx::smoke_bank(const Vector3 &pos, float radius, float life, float darkness) {
	if (!ready() || banks_this_frame_ >= Q_BANKS[quality_]) {
		return;
	}
	++banks_this_frame_;
	const int n = std::max(3, static_cast<int>(std::lround((4.0f + 0.7f * radius) * Q_SPAWN[quality_])));
	const float sz = std::clamp(radius / 6.0f, 0.7f, 1.8f);
	const float k = std::clamp(darkness, 0.0f, 1.0f);
	for (int i = 0; i < n; ++i) {
		const float a = rnd(0.0f, 6.2832f), d = std::sqrt(rnd()) * radius;
		Vector3 o(pos.x + std::cos(a) * d, 0.0f, pos.z + std::sin(a) * d);
		o.y = ground(o.x, o.z) + rnd(1.2f, 2.8f) * sz;
		const Vector3 vel(rnd(-0.7f, 0.7f), rnd(0.1f, 0.5f), rnd(-0.7f, 0.7f));
		const float sh = (0.24f - 0.13f * k) * rnd(0.85f, 1.1f); // light dust .. dark smoke
		emit(puffs_, o, vel, time_ + rnd(0.3f, 1.6f), life * rnd(0.75f, 1.1f), rnd(3.2f, 4.6f) * sz, P_HAZE, rnd(), 0.0f, Color(sh, sh * 0.95f, sh * 0.87f, 0.72f));
	}
}

void DPFx::collapse_dust(const Vector3 &pos, float hx, float hz, float height, bool timber) {
	if (!ready()) {
		return;
	}
	const float m = Q_SPAWN[quality_];
	auto count = [&](float n) { return std::max(2, static_cast<int>(std::lround(n * m))); };
	const float g = ground(pos.x, pos.z);
	const Vector3 base(pos.x, g, pos.z);
	const float t = time_;
	const Color dust = timber ? Color(0.44f, 0.38f, 0.29f, 0.8f) : Color(0.52f, 0.5f, 0.46f, 0.8f);
	// Dust rolling out along the ground from the whole footprint edge.
	for (int i = 0, n = count(14.0f + 2.5f * (hx + hz)); i < n; ++i) {
		const float a = 6.2832f * static_cast<float>(i) / static_cast<float>(n) + rnd(0.0f, 0.3f);
		const Vector3 d(std::cos(a), 0.0f, std::sin(a));
		const Vector3 o = base + Vector3(d.x * hx, 0.5f, d.z * hz);
		const float sh = rnd(0.88f, 1.06f);
		emit(puffs_, o, d * rnd(4.0f, 9.0f), t + rnd(0.0f, 0.25f), rnd(3.0f, 5.0f), rnd(2.0f, 3.2f), P_GROUND_DUST, rnd(), g,
				Color(dust.r * sh, dust.g * sh, dust.b * sh, dust.a));
	}
	// A cloud rising out of the ruin.
	for (int i = 0, n = count(8.0f + 1.5f * (hx + hz)); i < n; ++i) {
		const Vector3 o = base + Vector3(rnd(-hx, hx), rnd(0.5f, std::max(1.0f, height)), rnd(-hz, hz));
		const float sh = rnd(0.85f, 1.05f);
		emit(puffs_, o, Vector3(rnd(-1.2f, 1.2f), rnd(1.0f, 3.0f), rnd(-1.2f, 1.2f)), t + rnd(0.05f, 0.6f), rnd(4.0f, 7.0f), rnd(2.2f, 3.6f), P_DUST, rnd(), 0.0f,
				Color(dust.r * sh, dust.g * sh, dust.b * sh, 0.75f));
	}
	// Stones, splinters and planks thrown off the top.
	for (int i = 0, n = count(8.0f + 2.0f * (hx + hz)); i < n; ++i) {
		const Vector3 o = base + Vector3(rnd(-hx, hx), height * rnd(0.4f, 1.0f), rnd(-hz, hz));
		const bool wood = timber ? rnd() < 0.7f : rnd() < 0.25f;
		const float sh = rnd(0.8f, 1.15f);
		const Color c = wood ? Color(0.3f * sh, 0.22f * sh, 0.14f * sh, 1.0f) : Color(0.45f * sh, 0.44f * sh, 0.41f * sh, 1.0f);
		emit(chunks_, o, rnd_dir(0.15f) * rnd(2.0f, 6.0f), t + rnd(0.0f, 0.4f), rnd(4.0f, 6.0f), rnd(0.15f, 0.35f), wood ? C_SPLINTER : C_STONE, rnd(), g, c);
	}
	smoke_bank(base, std::max(hx, hz) + 3.0f, 30.0f, timber ? 0.35f : 0.15f);
	const float d = (base - focus_).length();
	shake_ = std::min(1.0f, shake_ + 0.25f * std::clamp(1.0f - d / 60.0f, 0.0f, 1.0f));
}

void DPFx::tree_splinters(const Vector3 &pos, float radius, int n) {
	if (!ready() || n <= 0) {
		return;
	}
	const float t = time_;
	const int k = std::max(1, static_cast<int>(std::lround(static_cast<float>(n) * Q_SPAWN[quality_] * budget_scale())));
	for (int i = 0; i < k; ++i) {
		const float a = rnd(0.0f, 6.2832f), d = std::sqrt(rnd()) * radius;
		const float x = pos.x + std::cos(a) * d, z = pos.z + std::sin(a) * d;
		const float g = ground(x, z);
		const Vector3 o(x, g + rnd(2.0f, 6.0f), z);
		const Vector3 out = Vector3(std::cos(a), 0.4f, std::sin(a)).normalized();
		const float sh = rnd(0.8f, 1.15f);
		emit(chunks_, o, out * rnd(3.0f, 9.0f) + rnd_dir(0.0f) * 2.0f, t + rnd(0.0f, 0.1f), rnd(4.0f, 6.0f), rnd(0.12f, 0.28f), C_SPLINTER, rnd(), g,
				Color(0.42f * sh, 0.31f * sh, 0.19f * sh, 1.0f));
		for (int j = 0; j < 2; ++j) { // leaves / needles
			emit(sparks_, o + rnd_dir(-1.0f) * 1.0f, out * rnd(2.0f, 6.0f) + Vector3(0, rnd(0.0f, 3.0f), 0), t, rnd(1.5f, 2.5f), 1.2f, S_FLECK, rnd(), g,
					Color(0.16f * sh, 0.24f * sh, 0.09f * sh, 1.0f));
		}
	}
}

// ---------------------------------------------------------------- phase 4: vehicles and helicopters

void DPFx::dust_trail(const Vector3 &pos, const Vector3 &vel, float size, float alpha) {
	if (!ready() || rnd() > std::min(1.0f, Q_SPAWN[quality_])) {
		return;
	}
	const float sh = rnd(0.88f, 1.08f);
	emit(puffs_, pos, vel, time_, rnd(1.6f, 2.6f), size * rnd(0.8f, 1.2f), P_GROUND_DUST, rnd(), ground(pos.x, pos.z), Color(0.52f * sh, 0.46f * sh, 0.36f * sh, alpha));
}

void DPFx::exhaust(const Vector3 &pos, const Vector3 &vel, float strength) {
	if (!ready() || rnd() > std::min(1.0f, Q_SPAWN[quality_] + 0.25f)) {
		return;
	}
	const float k = std::clamp(strength, 0.0f, 1.0f);
	const float sh = rnd(0.16f, 0.24f) - 0.06f * k; // blacker under load
	emit(puffs_, pos, vel + Vector3(rnd(-0.2f, 0.2f), rnd(0.3f, 0.7f), rnd(-0.2f, 0.2f)), time_, rnd(1.1f, 1.8f) + k, rnd(0.28f, 0.4f) * (1.0f + 0.6f * k),
			P_SMOKE, rnd(), 0.0f, Color(sh, sh * 0.97f, sh * 0.93f, 0.22f + 0.3f * k));
}

void DPFx::stack_puff(const Vector3 &pos, bool steam) {
	if (!ready() || rnd() > Q_SPAWN[quality_]) {
		return;
	}
	const float sp = steam ? 1.6f : 0.4f, sh = steam ? rnd(0.62f, 0.72f) : rnd(0.2f, 0.27f);
	emit(puffs_, pos + Vector3(rnd(-sp, sp), 0.0f, rnd(-sp, sp)), Vector3(rnd(-0.3f, 0.3f), rnd(2.0f, 3.2f), rnd(-0.3f, 0.3f)), time_, rnd(9.0f, 13.0f),
			steam ? rnd(3.4f, 4.4f) : rnd(1.6f, 2.2f), P_SMOKE, rnd(), 0.0f, Color(sh, sh, sh * (steam ? 1.02f : 0.97f), steam ? 0.34f : 0.5f));
}

void DPFx::track_mark(const Vector3 &pos, const Vector3 &dir, float width, float length, int kind, float strength) {
	float life = Q_MARK_LIFE[quality_];
	if (!ready() || life <= 0.0f) {
		return;
	}
	// The ring holds TRACK_MARKS prints: with many fast vehicles it would wrap before the prints
	// fade (2048 / ~190 per s = 11 s) and old prints would vanish mid-fade. Shorten the life to what
	// the ring holds at the current laying rate, so every print has faded before it is reused.
	++marks_frame_;
	life = std::min(life, 0.8f * static_cast<float>(TRACK_MARKS) / std::max(mark_rate_, 1.0f));
	const float g = ground(pos.x, pos.z);
	const float ang = std::atan2(dir.z, dir.x);
	emit(marks_, Vector3(pos.x, g + 0.035f, pos.z), ground_normal(pos.x, pos.z), time_, life * rnd(0.88f, 1.0f), 0.5f * length,
			static_cast<float>(kind), ang, 0.5f * width, Color(1, 1, 1, std::clamp(strength, 0.0f, 1.0f)));
}

void DPFx::rotor_wash(const Vector3 &center, float radius, float strength, float dt, bool hard) {
	if (!ready() || strength <= 0.01f || dt <= 0.0f) {
		return;
	}
	// ~40 puffs/s at full strength on High: a low rolling ring, not a wall.
	wash_acc_ += dt * 40.0f * strength * Q_SPAWN[quality_] * (hard ? 0.45f : 1.0f);
	int n = static_cast<int>(wash_acc_);
	wash_acc_ -= static_cast<float>(n);
	n = std::min(n, 8);
	for (int i = 0; i < n; ++i) {
		const float a = rnd(0.0f, 6.2832f);
		const Vector3 d(std::cos(a), 0.0f, std::sin(a));
		const float r0 = radius * rnd(0.25f, 0.5f);
		// Drag k = 3.2 for dust: a puff thrown at v travels v / 3.2 m; push it out to the rim.
		const float v = radius * rnd(1.4f, 2.4f) * (0.6f + 0.4f * strength);
		const float gy = hard ? center.y : ground(center.x + d.x * r0, center.z + d.z * r0);
		const Vector3 o(center.x + d.x * r0, gy + rnd(0.8f, 1.4f), center.z + d.z * r0);
		const float sh = rnd(0.9f, 1.06f);
		const Color c = hard ? Color(0.56f * sh, 0.55f * sh, 0.52f * sh, 0.3f * strength) : Color(0.55f * sh, 0.48f * sh, 0.37f * sh, 0.46f * strength);
		// Big, thin, overlapping puffs read as one rolling sheet rather than separate balls.
		emit(puffs_, o, d * v + Vector3(0, rnd(0.3f, 1.2f), 0), time_, rnd(1.3f, 2.2f), rnd(1.8f, 3.0f) * (0.7f + 0.3f * strength), P_GROUND_DUST, rnd(), gy, c);
	}
}

void DPFx::muzzle_blast(const Vector3 &pos, const Vector3 &dir, int size, float ground_y) {
	if (!ready()) {
		return;
	}
	const Vector3 d = dir.length_squared() > 1e-6f ? dir.normalized() : Vector3(0, 0, -1);
	const float t = time_;
	if (size <= 0) {
		if (rnd() < 0.5f * Q_SPAWN[quality_]) { // light grey wisp, every other round or so
			emit(puffs_, pos + d * 0.2f, d * rnd(1.0f, 2.0f), t, rnd(0.5f, 0.8f), rnd(0.18f, 0.26f), P_SMOKE, rnd(), 0.0f, Color(0.45f, 0.44f, 0.42f, 0.35f));
		}
		return;
	}
	if (size == 1) {
		emit(puffs_, pos + d * 0.3f, d * rnd(3.0f, 5.0f), t, rnd(0.7f, 1.1f), rnd(0.35f, 0.5f), P_SMOKE, rnd(), 0.0f, Color(0.4f, 0.39f, 0.37f, 0.5f));
		return;
	}
	// Tank gun: a big forward cone of smoke, side jets from the muzzle brake, and the blast raising
	// dust off the ground in front of the hull.
	const Vector3 up(0, 1, 0);
	Vector3 side = d.cross(up);
	side = side.length_squared() > 1e-6f ? side.normalized() : Vector3(1, 0, 0);
	emit(puffs_, pos + d * 0.6f, Vector3(), t, 0.12f, 2.4f, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
	const int n = std::max(3, static_cast<int>(std::lround(9.0f * Q_SPAWN[quality_])));
	for (int i = 0; i < n; ++i) {
		const Vector3 v = (d * rnd(5.0f, 16.0f) + side * rnd(-2.0f, 2.0f) + up * rnd(0.0f, 1.5f));
		const float sh = rnd(0.42f, 0.55f);
		emit(puffs_, pos + d * rnd(0.3f, 1.2f), v, t + rnd(0.0f, 0.05f), rnd(1.6f, 2.8f), rnd(0.8f, 1.3f), P_SMOKE, rnd(), 0.0f, Color(sh, sh * 0.97f, sh * 0.92f, 0.55f));
	}
	for (int s = -1; s <= 1; s += 2) {
		emit(puffs_, pos, side * (static_cast<float>(s) * rnd(5.0f, 8.0f)) + d * 2.0f, t, rnd(0.9f, 1.4f), rnd(0.5f, 0.7f), P_SMOKE, rnd(), 0.0f, Color(0.5f, 0.49f, 0.46f, 0.5f));
	}
	if (pos.y - ground_y < 4.5f) {
		const Vector3 gp(pos.x + d.x * 2.5f, ground_y + 0.15f, pos.z + d.z * 2.5f);
		emit(puffs_, gp, Vector3(), t, 0.55f, 6.5f, P_SHOCK, rnd(), 0.0f, Color(0.5f, 0.45f, 0.36f, 1.0f));
		const int m = std::max(4, static_cast<int>(std::lround(12.0f * Q_SPAWN[quality_])));
		for (int i = 0; i < m; ++i) {
			const float a = 6.2832f * static_cast<float>(i) / static_cast<float>(m) + rnd(0.0f, 0.4f);
			const Vector3 v = Vector3(std::cos(a), 0.06f, std::sin(a)) * rnd(10.0f, 18.0f) + d * 6.0f;
			const float sh = rnd(0.88f, 1.06f);
			emit(puffs_, gp + up * 0.3f, v, t + rnd(0.0f, 0.06f), rnd(1.8f, 2.8f), rnd(1.3f, 2.0f), P_DUST, rnd(), 0.0f, Color(0.5f * sh, 0.45f * sh, 0.35f * sh, 0.6f));
		}
	}
}

void DPFx::rocket_launch(const Vector3 &mouth, const Vector3 &tail, const Vector3 &dir, float ground_y) {
	if (!ready()) {
		return;
	}
	const Vector3 d = dir.length_squared() > 1e-6f ? dir.normalized() : Vector3(0, 0, -1);
	const float t = time_;
	emit(puffs_, mouth + d * 0.5f, Vector3(), t, 0.12f, 1.8f, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
	emit(puffs_, tail - d * 0.6f, Vector3(), t, 0.16f, 2.2f, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
	const int n = std::max(3, static_cast<int>(std::lround(14.0f * Q_SPAWN[quality_])));
	const Vector3 back = Vector3(-d.x, 0.0f, -d.z).normalized();
	for (int i = 0; i < n; ++i) { // back blast: hits the ground behind the pod and rolls out low
		const Vector3 v = back * rnd(5.0f, 14.0f) + Vector3(rnd(-6.0f, 6.0f), rnd(0.0f, 1.2f), rnd(-6.0f, 6.0f));
		const float sh = rnd(0.72f, 0.86f);
		emit(puffs_, Vector3(tail.x, std::max(ground_y + 0.8f, tail.y - 1.0f), tail.z) + back * rnd(0.5f, 3.0f), v, t + rnd(0.0f, 0.08f), rnd(4.0f, 7.0f), rnd(2.4f, 4.0f), i % 3 == 0 ? P_GROUND_DUST : P_SMOKE, rnd(), ground_y,
				Color(sh, sh * 0.98f, sh * 0.94f, 0.8f));
	}
}

void DPFx::rocket_trail(const Vector3 &pos, const Vector3 &vel, bool head) {
	if (!ready()) {
		return;
	}
	const Vector3 d = vel.length_squared() > 1e-6f ? vel.normalized() : Vector3(0, 1, 0);
	if (head) {
		emit(puffs_, pos, vel * 20.0f, time_, 0.06f, 0.8f, P_FLASH, rnd(), 0.0f, Color(1, 1, 1, 1));
	}
	if (rnd() <= std::min(1.0f, Q_SPAWN[quality_])) {
		const float sh = rnd(0.78f, 0.9f);
		emit(puffs_, pos - d * rnd(0.6f, 1.6f), -d * 2.0f + rnd_dir(-1.0f) * 0.4f, time_, rnd(7.0f, 11.0f), rnd(2.0f, 3.0f), P_SMOKE, rnd(), 0.0f,
				Color(sh, sh, sh * 0.98f, 0.85f));
	}
}

void DPFx::write_fire(int slot) {
	const FireSlot &f = fires_[static_cast<size_t>(slot)];
	// Deterministic per fire (re-written on extinguish without the flames jumping).
	uint32_t st = hash_u32(static_cast<uint32_t>(f.seed * 16777215.0f) + 1u);
	auto r = [&](float a, float b) {
		st ^= st << 13;
		st ^= st >> 17;
		st ^= st << 5;
		return a + (b - a) * (static_cast<float>(st & 0xFFFFFFu) / 16777215.0f);
	};
	const float s = f.size;
	const Vector3 up(0, 1, 0);
	auto put = [&](Ring &ring, int i, const Vector3 &o, const Vector3 &vel, float period, float sz, float type, float seed, const Color &c) {
		this->put(ring, i, o, vel, f.t0, period, sz, type, seed, f.end, c);
	};
	const int p0 = slot * FIRE_PUFFS;
	for (int i = 0; i < FIRE_FLAMES; ++i) {
		const float a = r(0.0f, 6.2832f), d = std::sqrt(r(0.0f, 1.0f)) * 0.55f * s;
		const Vector3 o = f.pos + Vector3(std::cos(a) * d, 0.0f, std::sin(a) * d);
		const float hh = 1.0f - d / (0.6f * s + 0.01f); // centre flames taller
		put(fire_puffs_, p0 + i, o, up * r(0.4f, 0.9f) * std::sqrt(s), r(0.7f, 1.1f), r(0.8f, 1.3f) * s * (0.7f + 0.4f * hh), P_FLAME,
				(i + r(0.0f, 0.9f)) / FIRE_FLAMES, Color(1, 1, 1, 1));
	}
	for (int i = 0; i < FIRE_SMOKE; ++i) {
		const Vector3 o = f.pos + up * (0.9f * s) + Vector3(r(-0.4f, 0.4f), 0.0f, r(-0.4f, 0.4f)) * s;
		const Vector3 vel(r(-0.3f, 0.3f), r(1.5f, 2.3f) * std::sqrt(s), r(-0.3f, 0.3f));
		const float sh = r(0.09f, 0.15f);
		put(fire_puffs_, p0 + FIRE_FLAMES + i, o, vel, r(6.0f, 9.0f), r(1.4f, 2.0f) * s, P_FIRE_SMOKE, (i + r(0.0f, 0.9f)) / FIRE_SMOKE,
				Color(sh, sh * 0.92f, sh * 0.85f, 0.92f));
	}
	// Phase 6: a burning building's smoke column. Big, slow, long-lived puffs from above the flames:
	// ~35-40 m tall, widening as it climbs and bending with the wind (black by day, blue-grey under
	// the moon via the puff shader's night gain). Started at col_t0, so it builds up puff by puff.
	const int c0 = COLUMN_BASE + slot * COLUMN_PUFFS;
	for (int i = 0; i < COLUMN_PUFFS; ++i) {
		if (!f.column) {
			this->put(fire_puffs_, c0 + i, f.pos, Vector3(), f.t0, 0.0f, 0.0f, P_COLUMN, 0.0f, f.end, Color(0, 0, 0, 0)); // life 0: not drawn
			continue;
		}
		const Vector3 o = f.pos + up * (1.3f * s + 0.5f) + Vector3(r(-0.6f, 0.6f), 0.0f, r(-0.6f, 0.6f)) * s;
		const Vector3 vel(r(-0.4f, 0.4f), r(2.2f, 3.2f) * std::sqrt(s), r(-0.4f, 0.4f));
		const float sh = r(0.06f, 0.1f);
		this->put(fire_puffs_, c0 + i, o, vel, f.col_t0, r(14.0f, 19.0f), r(2.4f, 3.4f) * std::sqrt(s) * 1.3f, P_COLUMN, (i + r(0.0f, 0.9f)) / COLUMN_PUFFS, f.end,
				Color(sh, sh * 0.93f, sh * 0.87f, 0.95f));
	}
	const int e0 = slot * FIRE_EMBERS;
	for (int i = 0; i < FIRE_EMBERS; ++i) {
		const Vector3 o = f.pos + up * (0.4f * s) + Vector3(r(-0.4f, 0.4f), 0.0f, r(-0.4f, 0.4f)) * s;
		const Vector3 vel(r(-0.8f, 0.8f), r(1.5f, 3.0f), r(-0.8f, 0.8f));
		put(fire_sparks_, e0 + i, o, vel, r(1.5f, 2.6f), 1.0f, S_FIRE_EMBER, (i + r(0.0f, 0.9f)) / FIRE_EMBERS, Color(1, 1, 1, 1));
	}
}

bool DPFx::column_free(int except) const {
	int n = 0;
	for (int i = 0; i < MAX_FIRES; ++i) {
		const FireSlot &f = fires_[static_cast<size_t>(i)];
		n += (i != except && f.used && f.column && time_ < f.end) ? 1 : 0;
	}
	return n < Q_COLUMNS[quality_];
}

float DPFx::budget_scale() const {
	const float over = blast_load_ / Q_BLAST_BUDGET[quality_];
	return over > 1.0f ? std::max(0.3f, 1.0f / over) : 1.0f;
}

int DPFx::fire(const Vector3 &pos, float size, float duration, bool column) {
	if (!ready()) {
		return -1;
	}
	// Free slot under the quality cap, else the oldest temporary fire gives way.
	int active = 0, slot = -1, oldest = -1;
	for (int i = 0; i < MAX_FIRES; ++i) {
		const FireSlot &f = fires_[static_cast<size_t>(i)];
		if (f.used) {
			++active;
			if (!f.kept && (oldest < 0 || f.t0 < fires_[static_cast<size_t>(oldest)].t0)) {
				oldest = i;
			}
		} else if (slot < 0) {
			slot = i;
		}
	}
	if (slot < 0 || active >= Q_FIRES[quality_]) {
		slot = oldest;
	}
	if (slot < 0) {
		return -1;
	}
	FireSlot &f = fires_[static_cast<size_t>(slot)];
	f = FireSlot();
	f.used = true;
	f.size = std::clamp(size, 0.2f, 4.0f);
	f.pos = Vector3(pos.x, std::max(pos.y, ground(pos.x, pos.z)), pos.z);
	f.t0 = time_;
	f.end = time_ + std::max(1.0f, duration);
	f.seed = rnd();
	f.column = column && column_free(slot);
	f.col_t0 = time_;
	write_fire(slot);
	// Charred ground: spreads while the fire burns, glows, stays for minutes.
	emit(decals_, Vector3(f.pos.x, ground(f.pos.x, f.pos.z) + 0.05f, f.pos.z), ground_normal(f.pos.x, f.pos.z), time_, duration + 300.0f,
			0.9f * f.size + 0.4f, D_CHAR, rnd(), std::min(duration * 0.4f, 25.0f), Color(1, 1, 1, 1));
	return slot;
}

void DPFx::extinguish(int handle, float fade) {
	if (handle < 0 || handle >= MAX_FIRES || !fires_[static_cast<size_t>(handle)].used) {
		return;
	}
	FireSlot &f = fires_[static_cast<size_t>(handle)];
	const float end = time_ + std::max(0.5f, fade);
	if (end < f.end) {
		f.end = end;
		write_fire(handle);
	}
	f.kept = false;
}

void DPFx::keep_fire(uint32_t key, const Vector3 &pos, float size, bool column) {
	if (!ready()) {
		return;
	}
	for (int i = 0; i < MAX_FIRES; ++i) {
		FireSlot &f = fires_[static_cast<size_t>(i)];
		if (f.used && f.kept && f.key == key) {
			f.seen_frame = frame_;
			// Phase 6: the fire grows as the building burns down (rewritten only on a real change;
			// the instances keep their phases, so the flames do not restart).
			const float want = std::clamp(size, 0.2f, 4.0f);
			const bool col = column && (f.column || column_free(i));
			if (std::fabs(want - f.size) > 0.15f * f.size || col != f.column || pos.distance_squared_to(f.pos) > 0.25f) {
				if (col && !f.column) {
					f.col_t0 = time_;
				}
				f.size = want;
				f.column = col;
				f.pos = Vector3(pos.x, std::max(pos.y, ground(pos.x, pos.z)), pos.z);
				write_fire(i);
			}
			return;
		}
	}
	const int h = fire(pos, size, 1e5f, column);
	if (h < 0) {
		return;
	}
	FireSlot &f = fires_[static_cast<size_t>(h)];
	f.kept = true;
	f.key = key;
	f.seen_frame = frame_;
}

void DPFx::casing(const Vector3 &pos, const Vector3 &side, int kind) {
	if (!ready() || casings_this_frame_ >= Q_CASINGS[quality_]) {
		return;
	}
	++casings_this_frame_;
	const Vector3 vel = side * rnd(1.4f, 2.6f) + Vector3(rnd(-0.4f, 0.4f), rnd(1.5f, 2.6f), rnd(-0.4f, 0.4f));
	// Drawn larger than life (a real 7.62 case is 5 cm; this reads as a brass glint at play zoom).
	const float size = kind == CASING_CIWS ? 0.13f : (kind == CASING_RIFLE ? 0.07f : 0.09f);
	emit(casings_, pos, vel, time_, rnd(2.2f, 3.2f), size, C_CASING, rnd(), ground(pos.x, pos.z), Color(0.86f, 0.63f, 0.27f, 0.15f));
}

void DPFx::muzzle_light(const Vector3 &pos, float strength) {
	if (!ready() || pops_this_frame_ >= 2) {
		return;
	}
	++pops_this_frame_;
	add_light(pos, Color(1.0f, 0.906f, 0.639f), 3.0f * strength, 6.0f + 2.0f * strength, 0.06f, 10.0f * strength);
}

void DPFx::add_light(const Vector3 &pos, const Color &col, float energy, float range, float life, float priority) {
	if (light_srcs_.size() >= 32) {
		// Drop the weakest (pool of light requests is bounded too).
		auto it = std::min_element(light_srcs_.begin(), light_srcs_.end(), [](const LightSrc &a, const LightSrc &b) { return a.priority < b.priority; });
		if (it->priority > priority) {
			return;
		}
		light_srcs_.erase(it);
	}
	LightSrc l;
	l.pos = pos;
	l.col = col;
	l.t0 = time_;
	l.life = life;
	l.energy = energy;
	l.range = range;
	l.priority = priority;
	light_srcs_.push_back(l);
}

void DPFx::update_lights() {
	struct Cand {
		Vector3 pos;
		Color col;
		float energy, range, score;
	};
	Cand cands[64];
	int nc = 0;
	for (size_t i = 0; i < light_srcs_.size();) {
		const LightSrc &l = light_srcs_[i];
		const float f = (time_ - l.t0) / std::max(l.life, 1e-3f);
		if (f >= 1.0f) {
			light_srcs_[i] = light_srcs_.back();
			light_srcs_.pop_back();
			continue;
		}
		const float e = l.energy * (1.0f - f) * (1.0f - f);
		if (nc < 64) {
			cands[nc++] = { l.pos, l.col, e, l.range, l.priority + e }; // newest/biggest first
		}
		++i;
	}
	for (const FireSlot &f : fires_) {
		if (!f.used || time_ > f.end || nc >= 64) {
			continue;
		}
		const float born = time_ - f.t0, dur = std::max(f.end - f.t0, 0.01f);
		const float sstep = std::clamp(born / 2.0f, 0.0f, 1.0f);
		const float env = sstep * sstep * (3.0f - 2.0f * sstep) * (1.0f - 0.85f * std::clamp((born / dur - 0.55f) / 0.45f, 0.0f, 1.0f));
		const float flick = 0.78f + 0.22f * std::sin(time_ * 11.0f + f.seed * 30.0f) * std::sin(time_ * 7.3f + f.seed * 9.0f);
		const float e = 2.2f * f.size * env * flick;
		// Fires rank below fresh explosions; nearer the camera focus first.
		const float near = 1.0f / (1.0f + (f.pos - focus_).length() * 0.02f);
		cands[nc++] = { f.pos + Vector3(0, 1.2f * f.size, 0), Color(1.0f, 0.55f, 0.22f), e, 7.0f + 4.0f * f.size, 20.0f * near + f.size };
	}
	std::sort(cands, cands + nc, [](const Cand &a, const Cand &b) { return a.score > b.score; });
	const int cap = std::min(Q_LIGHTS[quality_], static_cast<int>(lights_.size()));
	for (int i = 0; i < static_cast<int>(lights_.size()); ++i) {
		OmniLight3D *l = lights_[static_cast<size_t>(i)];
		const bool on = i < cap && i < nc && cands[i].energy > 0.02f;
		if (on) {
			l->set_position(cands[i].pos);
			l->set_color(cands[i].col);
			l->set_param(Light3D::PARAM_ENERGY, cands[i].energy);
			l->set_param(Light3D::PARAM_RANGE, cands[i].range);
		}
		if (l->is_visible() != on) {
			l->set_visible(on);
		}
	}
}

void DPFx::update(float dt, const Vector3 &cam, const Vector3 &focus, float daylight, const Vector3 &wind) {
	if (!ready()) {
		return;
	}
	time_ += std::max(0.0f, dt);
	if (time_ >= REBASE_AT) {
		rebase(REBASE_BY);
	}
	cam_ = cam;
	focus_ = focus;
	// Track prints laid per game second (smoothed over ~2 s), for track_mark's life cap.
	if (dt > 0.0f) {
		const float k = 1.0f - std::exp(-dt / 2.0f);
		mark_rate_ += (static_cast<float>(marks_frame_) / dt - mark_rate_) * k;
		marks_frame_ = 0;
	}
	// Kept fires not refreshed this frame go out; finished fires free their slot.
	for (int i = 0; i < MAX_FIRES; ++i) {
		FireSlot &f = fires_[static_cast<size_t>(i)];
		if (!f.used) {
			continue;
		}
		if (f.kept && f.seen_frame != frame_) {
			extinguish(i, 4.0f);
		}
		if (time_ > f.end + 10.0f) {
			f.used = false;
		}
	}
	const float day = std::clamp(daylight, 0.0f, 1.0f);
	const Vector3 amb = Vector3(0.3f, 0.33f, 0.4f).lerp(Vector3(1.0f, 0.97f, 0.92f), day);
	last_wind_ = wind;
	last_amb_ = amb;
	// Pools with nothing alive are hidden: no draw call, no vertex work for thousands of dead
	// instances, and no depth copy for the soft puffs while no smoke is up. Same pixels.
	bool any_fire = false;
	for (const FireSlot &f : fires_) {
		any_fire = any_fire || f.used;
	}
	for (Ring *r : rings()) {
		const bool fire_pool = r == &fire_puffs_ || r == &fire_sparks_;
		const bool show = fire_pool ? any_fire : time_ <= r->alive_until;
		if (show != r->shown) {
			r->shown = show;
			r->inst->set_visible(show);
		}
	}
	// The clock every frame (a hidden pool can be shown by a spawn before the next update);
	// wind/ambient only when they change.
	m_puff_->set_shader_parameter(sn_fx_time_, time_);
	m_spark_->set_shader_parameter(sn_fx_time_, time_);
	m_chunk_->set_shader_parameter(sn_fx_time_, time_);
	m_decal_->set_shader_parameter(sn_fx_time_, time_);
	m_mark_->set_shader_parameter(sn_fx_time_, time_);
	if (!wind.is_equal_approx(sent_wind_)) {
		sent_wind_ = wind;
		m_puff_->set_shader_parameter(sn_wind_, wind);
		m_spark_->set_shader_parameter(sn_wind_, wind);
	}
	if (!amb.is_equal_approx(sent_amb_)) {
		sent_amb_ = amb;
		m_puff_->set_shader_parameter(sn_ambient_, amb);
		m_spark_->set_shader_parameter(sn_ambient_, amb);
	}
	if (std::fabs(day - sent_day_) > 0.005f) {
		sent_day_ = day;
		m_puff_->set_shader_parameter("night", 1.0f - day);
		m_decal_->set_shader_parameter("light_level", day);
	}
	update_lights();
	update_flares(dt);
	shake_ = std::max(0.0f, shake_ - std::max(0.0f, dt) * 0.8f);
	impacts_this_frame_ = casings_this_frame_ = pops_this_frame_ = 0;
	blast_load_ = 0.0f;
	banks_this_frame_ = 0;
	++frame_;
}

void DPFx::flare(const Vector3 &pos, float burn, float radius) {
	if (!ready()) {
		return;
	}
	Flare *slot = &flares_[0];
	for (Flare &f : flares_) { // a free slot, else the oldest
		if (!f.used) {
			slot = &f;
			break;
		}
		if (f.t0 < slot->t0) {
			slot = &f;
		}
	}
	slot->used = true;
	slot->pos0 = pos;
	slot->t0 = time_;
	slot->burn = std::max(burn, 3.0f);
	slot->seed = rnd(0.0f, 6.2831853f);
	slot->trail_acc = 0.0f;
	slot->radius = radius;
	const float height = std::max(1.0f, pos.y - ground(pos.x, pos.z));
	slot->fall = std::min(2.0f, std::max(0.0f, height - 8.0f) / slot->burn);
	slot->energy = 28.0f * std::max(1.0f, 0.75f * radius / 40.0f);
	if (slot->light) { // far enough for the rim of the pool from the burst height
		slot->light->set_param(Light3D::PARAM_RANGE, 1.15f * std::sqrt(radius * radius + height * height));
	}
	// The burst: a small pop of smoke where the shell opened.
	for (int i = 0; i < 6; ++i) {
		emit(puffs_, pos, rnd_dir(-1.0f) * rnd(0.6f, 1.6f), time_, rnd(3.0f, 5.0f), rnd(0.5f, 0.8f), P_SMOKE, rnd(), 0.0f,
				Color(0.62f, 0.6f, 0.58f, 0.3f));
	}
}

// Flares sink at up to 2 m/s and drift a little with the wind (the pool of light itself stays put); the burning star hangs ~1 m under the canopy and swings
// (two slow out-of-phase pendulums), so the light and every shadow it casts sway. Ignites over half a
// second, flickers a little, dies over the last 2.5 s; the trail keeps drifting a few seconds more.
void DPFx::update_flares(float dt) {
	for (Flare &f : flares_) {
		if (!f.used || !f.light) {
			continue;
		}
		const float age = time_ - f.t0;
		if (age > f.burn + 0.1f) {
			f.used = false;
			f.light->set_visible(false);
			f.glow->set_visible(false);
			continue;
		}
		Vector3 c = f.pos0 + (last_wind_ * (0.8f * age)).limit_length(0.15f * f.radius) + Vector3(0.0f, -f.fall * age, 0.0f);
		c.y = std::max(c.y, ground(c.x, c.z) + 1.4f);
		const Vector3 sw(std::sin(age * 1.7f + f.seed) * 0.8f, 0.0f, std::cos(age * 1.25f + f.seed * 1.3f) * 0.55f);
		const Vector3 lp = c + sw - Vector3(0.0f, 1.0f + 0.1f * sw.length(), 0.0f);
		const float ign = std::clamp(age / 0.5f, 0.0f, 1.0f);
		const float fade = 1.0f - std::clamp((age - (f.burn - 2.5f)) / 2.5f, 0.0f, 1.0f);
		const float flick = 0.9f + 0.1f * std::sin(time_ * 23.0f + f.seed * 5.0f) * std::sin(time_ * 17.3f + f.seed);
		const float k = ign * fade;
		f.light->set_position(lp);
		f.light->set_param(Light3D::PARAM_ENERGY, f.energy * k * flick);
		if (!f.light->is_visible()) {
			f.light->set_visible(true);
			f.glow->set_visible(true);
		}
		f.glow->set_position(lp);
		const float gs = 0.25f + 0.75f * k * (0.95f + 0.05f * flick);
		f.glow->set_scale(Vector3(gs, gs, gs));
		// Pale smoke trail from the burning star, lit by the flare itself.
		if (dt > 0.0f && fade > 0.05f) {
			f.trail_acc += dt * 10.0f * Q_SPAWN[quality_];
			for (int i = 0; i < 4 && f.trail_acc >= 1.0f; ++i) {
				f.trail_acc -= 1.0f;
				emit(puffs_, lp + Vector3(0.0f, 0.25f, 0.0f), Vector3(rnd(-0.15f, 0.15f), rnd(0.15f, 0.45f), rnd(-0.15f, 0.15f)), time_,
						rnd(5.0f, 8.0f), rnd(0.32f, 0.48f), P_SMOKE, rnd(), 0.0f, Color(0.36f, 0.355f, 0.34f, 0.2f));
			}
		}
	}
}

void DPFx::rebase(float d) {
	// Every stored time is a float; d is a power of two no larger than the clock, so for any start time
	// t0 >= d the shift t0 - d is exact and (fx_time - t0) - the particle's age - stays bit-identical.
	// Older start times only belong to particles long dead, and to the looping instances of a fire
	// burning since before the last rebase (rounded by < 0.25 ms of loop phase: invisible).
	const float t_old = time_;
	time_ -= d;
	for (Flare &f : flares_) {
		f.t0 -= d;
	}
	for (Ring *r : rings()) {
		if (!r->mm.is_valid()) {
			continue;
		}
		const bool fire_pool = r == &fire_puffs_ || r == &fire_sparks_;
		float *b = r->buf.ptrw();
		for (int i = 0; i < r->size; ++i) {
			float *p = b + static_cast<int64_t>(i) * Ring::STRIDE;
			if (p[5] <= 0.0f) {
				continue; // never written
			}
			const float t0_old = p[1];
			const float age_old = t_old - t0_old;
			p[1] = t0_old - d;
			if (fire_pool) {
				p[10] -= d; // fire end time
			}
			// Self-check (stats): live particles started at or after d keep their exact age.
			const bool live = fire_pool || age_old <= p[5];
			if (live && t0_old >= d && time_ - p[1] != age_old) {
				++rebase_mismatch_;
			}
		}
		r->alive_until -= d;
		r->all_dirty = true;
		r->dirty.clear();
	}
	for (LightSrc &l : light_srcs_) {
		l.t0 -= d;
	}
	for (FireSlot &f : fires_) {
		f.t0 -= d;
		f.end -= d;
		f.col_t0 -= d;
	}
	++rebases_;
	// Re-send the clock now (a render may come before the next update()).
	m_puff_->set_shader_parameter(sn_fx_time_, time_);
	m_spark_->set_shader_parameter(sn_fx_time_, time_);
	m_chunk_->set_shader_parameter(sn_fx_time_, time_);
	m_decal_->set_shader_parameter(sn_fx_time_, time_);
	m_mark_->set_shader_parameter(sn_fx_time_, time_);
}

float DPFx::debug_skip_time(float seconds) {
	if (ready() && seconds > 0.0f) {
		time_ += std::min(seconds, REBASE_AT);
		if (time_ >= REBASE_AT) {
			rebase(REBASE_BY);
		}
	}
	return time_;
}

Dictionary DPFx::stats() const {
	Dictionary d;
	int fires = 0, kept = 0, lights = 0;
	for (const FireSlot &f : fires_) {
		fires += f.used ? 1 : 0;
		kept += f.used && f.kept ? 1 : 0;
	}
	for (OmniLight3D *l : lights_) {
		lights += l->is_visible() ? 1 : 0;
	}
	d["quality"] = quality_;
	d["time"] = time_;
	d["fires"] = fires;
	d["kept_fires"] = kept;
	d["lights"] = lights;
	d["puffs_spawned"] = puffs_.spawned;
	d["sparks_spawned"] = sparks_.spawned;
	d["chunks_spawned"] = chunks_.spawned;
	d["casings_spawned"] = casings_.spawned;
	d["decals_spawned"] = decals_.spawned;
	d["marks_spawned"] = marks_.spawned;
	d["shake"] = shake_;
	d["rebases"] = rebases_;
	d["rebase_mismatch"] = rebase_mismatch_;
	d["flush_instance_writes"] = flush_instance_writes_;
	d["flush_buffer_uploads"] = flush_buffer_uploads_;
	int shown = 0;
	for (const Ring *r : { &puffs_, &sparks_, &chunks_, &casings_, &decals_, &fire_puffs_, &fire_sparks_, &marks_ }) {
		shown += r->shown ? 1 : 0;
	}
	d["pools_drawn"] = shown;
	return d;
}

// ---------------------------------------------------------------- DPWorld glue (FX)

void DPWorld::bind_fx_methods() {
	ClassDB::bind_method(D_METHOD("get_camera_shake"), &DPWorld::get_camera_shake);
	ClassDB::bind_method(D_METHOD("set_fx_quality", "quality"), &DPWorld::set_fx_quality);
	ClassDB::bind_method(D_METHOD("get_fx_quality"), &DPWorld::get_fx_quality);
	ClassDB::bind_method(D_METHOD("get_fx_stats"), &DPWorld::get_fx_stats);
	ClassDB::bind_method(D_METHOD("fx_explosion", "pos", "size"), &DPWorld::fx_explosion);
#ifdef DEBUG_ENABLED
	ClassDB::bind_method(D_METHOD("debug_fx", "kind", "pos"), &DPWorld::debug_fx);
#endif
}

double DPWorld::get_camera_shake() const { return fx_.camera_shake(); }
void DPWorld::set_fx_quality(int q) { fx_.set_quality(q); }
int DPWorld::get_fx_quality() const { return fx_.quality(); }
Dictionary DPWorld::get_fx_stats() const { return fx_.stats(); }
void DPWorld::fx_explosion(const Vector3 &pos, double size) {
	fx_.explosion(pos, static_cast<float>(size));
	fx_.flush(); // script call: may come after this frame's update_fx
}

void DPWorld::init_fx() { fx_.init(content_, &game_.terrain); }

void DPWorld::update_fx(float real_dt) {
	if (!fx_.ready()) {
		return;
	}
	update_burning(); // phase 6 (dp_world_fx2.cpp): damaged structures burn, fires grow, models char
	const float mid_m = 0.5f * static_cast<float>(dp::MAP_W) * dp::CELL;
	Vector3 cam(mid_m, 80, mid_m), focus(mid_m, 0, mid_m);
	if (Viewport *vp = get_viewport()) {
		if (Camera3D *c = vp->get_camera_3d()) {
			const Transform3D xf = c->get_global_transform();
			cam = xf.origin;
			const Vector3 fwd = -xf.basis.get_column(2);
			focus = fwd.y < -0.05f ? cam + fwd * ((ground(cam.x, cam.z) - cam.y) / fwd.y) : cam;
		}
	}
	const dp::Vec2 wd = dp::yaw_dir(game_.wind_dir());
	const float ws = 0.5f + 2.5f * game_.wind();
	fx_.update(real_dt * static_cast<float>(time_scale_), cam, focus, daylight_, Vector3(wd.x * ws, 0.0f, wd.y * ws));
	look_.update_trample(real_dt * static_cast<float>(time_scale_)); // grass flattened by wheels springs back
	update_fx2(real_dt); // phase 6: collapses, ruins, incoming shell streaks, tree lean upload
	fx_.flush(); // this frame's events (drained before sync_visuals) and fires, in one go
}

void DPWorld::fx_shot(const dp::ShotEvent &s) {
	if (!fx_.ready()) {
		return;
	}
	const dp::Vec2 d = dp::yaw_dir(s.yaw);
	const Vector3 fwd(d.x, 0.0f, d.y);
	const Vector3 side(-d.y, 0.0f, d.x); // right of the barrel: ejection port side
	// Where the round ends: on a hit the walker (chest height, blood), on a miss the ground at the
	// end of its range (dirt). Delayed by the tracer's flight time (update_tracers: 170 m/s).
	const float ex = s.ox + d.x * s.length, ey = s.oy + d.y * s.length;
	const float delay = s.length / 170.0f;
	if (s.hit) {
		fx_.impact(Vector3(ex, ground(ex, ey) + 1.1f, ey), -fwd + Vector3(0, 0.3f, 0), DPFx::SURF_FLESH, delay);
	} else {
		fx_.impact(Vector3(ex, ground(ex, ey) + 0.05f, ey), Vector3(0, 1, 0), DPFx::SURF_DIRT, delay);
	}
	// Air wing chin gun: 20 mm HE, small bursts where it lands, a light pop under the nose.
	if (s.source == dp::ShotEvent::Heli) {
		fx_.explosion(Vector3(ex, ground(ex, ey), ey), 0.3f);
		fx_.muzzle_light(Vector3(s.ox, ground(s.ox, s.oy) + s.oz, s.oy) + fwd * 0.8f, 0.9f);
		return;
	}
	// Step 3f vehicle guns: 120 mm HE bursts as a real explosion where the shell lands, 30 mm as
	// a small one; .50 cal / coax only get the impacts above. A light pop at the muzzle.
	if (s.source == dp::ShotEvent::Vehicle) {
		if (s.tier == 2) {
			fx_.explosion(Vector3(ex, ground(ex, ey), ey), 1.6f);
		} else if (s.tier == 1) {
			fx_.explosion(Vector3(ex, ground(ex, ey), ey), 0.35f);
		}
		fx_.muzzle_light(Vector3(s.ox, ground(s.ox, s.oy) + 2.2f, s.oy) + fwd * 0.5f, s.tier == 2 ? 2.5f : 0.8f);
		return;
	}
	// Casings and a light pop at the gun (MG towers have their own flash light).
	if (s.source == dp::ShotEvent::Soldier) {
		const Vector3 m(s.ox, ground(s.ox, s.oy) + soldier_muzzle_height(s.tier, s.on_mg), s.oy);
		fx_.casing(m - fwd * 0.4f, side, DPFx::CASING_RIFLE);
		fx_.muzzle_light(m + fwd * 0.6f, 0.6f);
		return;
	}
	if (s.turret < 0 || s.turret >= static_cast<int>(game_.structures.size())) {
		return;
	}
	const dp::Structure &st = game_.structures[static_cast<size_t>(s.turret)];
	const dp::Vec2 c = dp::cell_center(st.x, st.y);
	const float g = ground(c.x, c.y);
	if (s.source == dp::ShotEvent::Ciws) {
		const Vector3 m(s.ox, g + ciws_barrel_height(st.on_wall, st.tier), s.oy);
		fx_.casing(Vector3(c.x, m.y - 0.3f, c.y), side, DPFx::CASING_CIWS);
		fx_.muzzle_light(m + fwd * 1.6f, 1.0f);
	} else {
		// Receiver ~1 m behind the muzzle (the core gives the barrel tip in plan).
		const Vector3 r(s.ox - d.x * 1.0f, g + mg_barrel_height(st.on_wall, st.tier), s.oy - d.y * 1.0f);
		fx_.casing(r, side, DPFx::CASING_MG);
	}
}

void DPWorld::fx_event(const dp::GameEvent &e) {
	if (!fx_.ready()) {
		return;
	}
	if (e.type == dp::GameEvent::MineBlast) {
		const dp::Vec2 c = dp::cell_center(e.cell.x, e.cell.y);
		fx_.explosion(Vector3(c.x, ground(c.x, c.y), c.y), 1.0f + 0.03f * static_cast<float>(std::min(e.a, 10)));
		return;
	}
	if (e.type == dp::GameEvent::BombBlast) { // air support (phase 6: by calibre, craters, trees)
		const Vector3 p(e.f, ground(e.f, e.g), e.g);
		const float boost = 0.05f * static_cast<float>(std::min(e.a, 10));
		if (e.key == "fuel_air_bomb") {
			fx_.shell_impact(p, DPFx::CAL_FAE);
			knock_trees(e.f, e.g, 24.0f, 40.0f); // the core fells the inner 20 m itself
		} else if (e.key == "heavy_bomb_run") {
			fx_.shell_impact(p, DPFx::CAL_HEAVY_BOMB, boost);
			fx_.scorch(p, 9.0f, 300.0f);
			knock_trees(e.f, e.g, 11.0f, 22.0f); // inside 8 m the core fells them
		} else {
			fx_.shell_impact(p, DPFx::CAL_BOMB, boost);
			knock_trees(e.f, e.g, 5.0f, 12.0f);
		}
		return;
	}
	if (e.type == dp::GameEvent::ArtilleryImpact && e.kind == dp::Kind::None) { // MLRS rocket
		fx_.shell_impact(Vector3(e.f, ground(e.f, e.g), e.g), DPFx::CAL_105, 0.03f * static_cast<float>(std::min(e.a, 10)));
		knock_trees(e.f, e.g, 5.0f, 11.0f);
		return;
	}
	if (e.type == dp::GameEvent::ArtilleryFired && e.kind == dp::Kind::None) {
		return; // update_vehicle_visuals draws the launch at the pod
	}
	if (e.type == dp::GameEvent::ArtilleryImpact && (e.key == "mortar_illum" || e.key == "howitzer_illum")) { // bursts high up
		const bool how = e.kind == dp::Kind::Howitzer;
		fx_.flare(Vector3(e.f, ground(e.f, e.g) + (how ? 60.0f : 35.0f), e.g), how ? dp::HOWITZER_FLARE_S : dp::MORTAR_FLARE_S,
				how ? dp::HOWITZER_FLARE_R : dp::MORTAR_FLARE_R);
		return;
	}
	if (e.type == dp::GameEvent::ArtilleryImpact) { // HE shell: 81 mm mortar or 155 mm howitzer
		const bool how = e.kind == dp::Kind::Howitzer;
		fx_.shell_impact(Vector3(e.f, ground(e.f, e.g), e.g), how ? DPFx::CAL_155 : DPFx::CAL_MORTAR, 0.03f * static_cast<float>(std::min(e.a, 10)));
		knock_trees(e.f, e.g, how ? 5.0f : 2.2f, how ? 11.0f : 5.0f);
		return;
	}
	if (e.type == dp::GameEvent::HeliRocket) { // attack heli rocket: between a mortar and a howitzer shell
		fx_.shell_impact(Vector3(e.f, ground(e.f, e.g), e.g), DPFx::CAL_ROCKET, 0.03f * static_cast<float>(std::min(e.a, 10)));
		knock_trees(e.f, e.g, 1.8f, 4.5f);
		return;
	}
	if (e.type == dp::GameEvent::GunshipImpact) { // gunship: 25 mm bursts, 40 mm, 105 mm
		const Vector3 p(e.f, ground(e.f, e.g), e.g);
		const int w = dp::gunship_gun_from_id(e.key);
		const float boost = w == 0 ? 0.0f : 0.03f * static_cast<float>(std::min(e.a, 10));
		fx_.shell_impact(p, w == 2 ? DPFx::CAL_105 : (w == 1 ? DPFx::CAL_40 : DPFx::CAL_25), boost);
		if (w == 2) {
			knock_trees(e.f, e.g, 4.0f, 9.0f);
		}
		return;
	}
	if (e.type == dp::GameEvent::GunshipFired) { // gunship: a light pop and a smoke puff at that gun on the left side
		const int w = dp::gunship_gun_from_id(e.key);
		Vector3 p(e.f, ground(e.f, e.g) + dp::GUNSHIP_ALT, e.g);
		Vector3 aim(0, -1, 0);
		if (e.a >= 0 && static_cast<size_t>(e.a) < game_.structures.size() && game_.structures[static_cast<size_t>(e.a)].kind == dp::Kind::Airstrip) {
			const dp::Gunship &g = game_.gunship_of(e.a);
			const int gi = std::clamp(w, 0, 2);
			// Same pose as update_gunship_visual (no climb-out pitch: the guns only fire in the orbit).
			const Basis bas = Basis(Vector3(0, 1, 0), g.yaw) * Basis(Vector3(0, 0, 1), g.bank);
			p = Vector3(g.x, ground(g.x, g.y) + g.alt + 0.06f, g.y) + bas.xform(Vector3(GUNSHIP_MUZZLE[gi][0], GUNSHIP_MUZZLE[gi][1], GUNSHIP_MUZZLE[gi][2]));
			const Vector3 tgt(g.tx, ground(g.tx, g.ty), g.ty);
			const Vector3 d = tgt - p;
			if (d.length_squared() > 1e-6f) {
				aim = d.normalized();
			}
		}
		fx_.muzzle_light(p, w == 2 ? 2.5f : (w == 1 ? 1.4f : 1.0f));
		fx_.muzzle_blast(p, aim, w == 2 ? 1 : 0, -1000.0f);
		return;
	}
	if (e.type == dp::GameEvent::ArtilleryFired) { // muzzle blast: flash, smoke along the barrel, dust ring round the gun
		const bool how = e.kind == dp::Kind::Howitzer;
		const Vector3 p(e.f, ground(e.f, e.g), e.g);
		Vector3 tip = p + Vector3(0, how ? 2.0f : 1.2f, 0), dir(0, 1, 0);
		if (e.a >= 0 && static_cast<size_t>(e.a) < visuals_.size()) {
			const StructVisual &v = visuals_[static_cast<size_t>(e.a)];
			if (v.flash_mesh && v.arty_barrel && v.flash_mesh->is_inside_tree()) {
				tip = v.flash_mesh->get_global_position();
				dir = -v.arty_barrel->get_global_transform().basis.get_column(2).normalized();
			}
		}
		fx_.muzzle_light(tip, how ? 2.5f : 1.2f);
		fx_.muzzle_blast(tip, dir, how ? 2 : 1, p.y);
		const int n = how ? 10 : 5;
		for (int i = 0; i < n; ++i) {
			const float a = 2.0f * dp::PI * static_cast<float>(i) / static_cast<float>(n);
			const Vector3 d(std::cos(a), 0.0f, std::sin(a));
			fx_.dust_trail(p + d * (how ? 2.0f : 1.0f) + Vector3(0, 0.2f, 0), d * (how ? 6.0f : 3.0f), how ? 1.6f : 0.8f, 0.5f);
		}
		return;
	}
	if (e.type == dp::GameEvent::VehicleLost) { // step 3f: the wreck blows up and burns ~60 s
		if (const dp::Vehicle *v = game_.vehicle(e.a)) {
			const bool heavy = dp::vehicle_info(v->kind).cls == 2 || v->kind == dp::VehicleKind::Apc;
			const Vector3 p(v->x, ground(v->x, v->y), v->y);
			fx_.explosion(p, heavy ? 2.2f : 1.5f);
			fx_.fire(p + Vector3(0, 0.8f, 0), heavy ? 1.4f : 1.0f, 60.0f);
		}
		return;
	}
	if (e.type == dp::GameEvent::TankerExploded) { // a tanker that still had fuel aboard
		const Vector3 p(e.f, ground(e.f, e.g), e.g);
		fx_.explosion(p, 3.2f);
		fx_.scorch(p, 7.0f, 300.0f);
		fx_.fire(p + Vector3(0, 0.5f, 0), 2.4f, 120.0f);
		knock_trees(e.f, e.g, 6.0f, 13.0f);
		return;
	}
	if (e.type != dp::GameEvent::StructureDestroyed) {
		return; // WallBreached comes with a StructureDestroyed for the same cell
	}
	// The core keeps the destroyed entry (kind None) with its footprint and tier.
	int w = 1, h = 1, tier = 0;
	for (const dp::Structure &s : game_.structures) {
		if (!s.alive() && s.x == e.cell.x && s.y == e.cell.y) {
			w = s.w;
			h = s.h;
			tier = s.tier;
			break;
		}
	}
	const float cx = (static_cast<float>(e.cell.x) + 0.5f * w) * dp::CELL, cy = (static_cast<float>(e.cell.y) + 0.5f * h) * dp::CELL;
	const Vector3 p(cx, ground(cx, cy), cy);
	float boom = 0.7f, fire = 0.0f, burn = 90.0f;
	switch (e.kind) {
		case dp::Kind::Wall:
		case dp::Kind::Gate:
			boom = 0.45f;
			fire = (tier == 2 || tier == 4) ? 0.6f : 0.0f; // stakes and palisade are timber
			burn = 30.0f;
			break;
		case dp::Kind::Generator: // diesel: big fireball, long black-smoke fire
			boom = 2.2f;
			fire = 2.0f;
			burn = 150.0f;
			break;
		case dp::Kind::CommandPost:
			boom = 2.0f;
			fire = 1.8f;
			burn = 180.0f;
			break;
		case dp::Kind::Battery:
			boom = 1.2f;
			fire = 1.0f;
			burn = 60.0f;
			break;
		case dp::Kind::MgNest: // timber tower, ammunition
			boom = 0.9f;
			fire = 0.8f;
			burn = 45.0f;
			break;
		case dp::Kind::Ciws:
			boom = 1.1f;
			fire = 0.7f;
			burn = 30.0f;
			break;
		case dp::Kind::Tent:
		case dp::Kind::ResearchTent:
		case dp::Kind::Farmhouse:
		case dp::Kind::Warehouse:
		case dp::Kind::Barracks:
		case dp::Kind::SupplyDepot:
		case dp::Kind::Field:
			boom = 0.7f;
			fire = std::clamp(0.6f + 0.2f * static_cast<float>(std::max(w, h)), 0.8f, 1.6f);
			burn = 90.0f;
			break;
		case dp::Kind::Windmill:
		case dp::Kind::RadarTower:
		case dp::Kind::RadioMast:
		case dp::Kind::DroneStation:
			boom = 0.8f;
			fire = 0.7f;
			burn = 40.0f;
			break;
		default: // pumps, water tower, poles, sensors
			boom = 0.5f;
			break;
	}
	fx_.explosion(p, boom);
	if (fire > 0.0f) {
		fx_.fire(p, fire, burn, std::max(w, h) >= 2); // phase 6: big ones send up a smoke column
	}
	// Phase 6: its model comes down (rebuild_structure_visuals hands it to start_collapse).
	if (e.kind != dp::Kind::Wall && !dp::is_gate(e.kind)) {
		pending_collapse_.push_back(e.cell);
	}
}

bool DPWorld::debug_fx(const String &kind, const Vector3 &pos) {
	if (!fx_.ready()) {
		return false;
	}
	const Vector3 p(pos.x, ground(pos.x, pos.z), pos.z);
	if (kind == "explosion") {
		fx_.explosion(p, 1.0f);
	} else if (kind == "explosion_small") {
		fx_.explosion(p, 0.45f);
	} else if (kind == "explosion_big") {
		fx_.explosion(p, 2.5f);
	} else if (kind == "fire") {
		fx_.fire(p, 1.0f, 60.0f);
	} else if (kind == "fire_big") {
		fx_.fire(p, 2.0f, 150.0f);
	} else if (kind.begins_with("impact")) {
		int surf = DPFx::SURF_DIRT;
		if (kind.ends_with("concrete")) {
			surf = DPFx::SURF_CONCRETE;
		} else if (kind.ends_with("metal")) {
			surf = DPFx::SURF_METAL;
		} else if (kind.ends_with("flesh")) {
			surf = DPFx::SURF_FLESH;
		} else if (kind.ends_with("wood")) {
			surf = DPFx::SURF_WOOD;
		}
		const Vector3 at = surf == DPFx::SURF_DIRT ? p + Vector3(0, 0.05f, 0) : p + Vector3(0, 1.1f, 0);
		fx_.impact(at, Vector3(0, 1, 0), surf);
	} else if (kind == "barrage") {
		// A burst of hits spread over a few metres and half a second (bypasses nothing: per-frame cap applies).
		for (int i = 0; i < 12; ++i) {
			const float a = i * 2.4f, r = 1.0f + 0.4f * i;
			const Vector3 q(p.x + std::cos(a) * r, 0.0f, p.z + std::sin(a) * r);
			fx_.impact(Vector3(q.x, ground(q.x, q.z) + (i % 3 == 0 ? 1.1f : 0.05f), q.z), Vector3(0, 1, 0), i % 3 == 0 ? DPFx::SURF_FLESH : DPFx::SURF_DIRT,
					0.04f * i);
		}
	} else if (kind == "casing") {
		for (int i = 0; i < 6; ++i) {
			fx_.casing(p + Vector3(0, 3.0f, 0), Vector3(1, 0, 0), DPFx::CASING_MG);
		}
	} else if (kind == "scorch") {
		fx_.scorch(p, 2.0f);
	} else if (kind == "minefield") { // dev: 20 big blasts in one frame (one flush), the burst worst case
		for (int i = 0; i < 20; ++i) {
			const Vector3 q(p.x + std::cos(static_cast<float>(i)) * 20.0f, 0.0f, p.z + std::sin(static_cast<float>(i)) * 20.0f);
			fx_.explosion(Vector3(q.x, ground(q.x, q.z), q.z), 2.0f);
		}
	} else if (kind == "shell_mortar") { // phase 6: impacts by calibre (as the sim events draw them)
		fx_.shell_impact(p, DPFx::CAL_MORTAR);
		knock_trees(p.x, p.z, 2.2f, 5.0f);
	} else if (kind == "shell_155") {
		fx_.shell_impact(p, DPFx::CAL_155);
		knock_trees(p.x, p.z, 5.0f, 11.0f);
	} else if (kind == "rocket") {
		fx_.shell_impact(p, DPFx::CAL_ROCKET);
	} else if (kind == "bomb") {
		fx_.shell_impact(p, DPFx::CAL_BOMB);
		knock_trees(p.x, p.z, 5.0f, 12.0f);
	} else if (kind == "heavy_bomb") {
		fx_.shell_impact(p, DPFx::CAL_HEAVY_BOMB);
		knock_trees(p.x, p.z, 11.0f, 22.0f);
	} else if (kind == "fae") {
		fx_.shell_impact(p, DPFx::CAL_FAE);
		knock_trees(p.x, p.z, 24.0f, 40.0f);
	} else if (kind == "gunship_105") {
		fx_.shell_impact(p, DPFx::CAL_105);
		knock_trees(p.x, p.z, 4.0f, 9.0f);
	} else if (kind == "gunship_40") {
		fx_.shell_impact(p, DPFx::CAL_40);
	} else if (kind == "gunship_25") {
		fx_.shell_impact(p, DPFx::CAL_25);
	} else if (kind == "salvo") { // 12 rounds of 155 in one frame round the point (budget worst case)
		for (int i = 0; i < 12; ++i) {
			const float a = static_cast<float>(i) * 2.4f, r = 6.0f + 2.5f * static_cast<float>(i);
			const float x = p.x + std::cos(a) * r, z = p.z + std::sin(a) * r;
			fx_.shell_impact(Vector3(x, ground(x, z), z), DPFx::CAL_155);
		}
	} else if (kind == "smoke_bank") {
		fx_.smoke_bank(p, 8.0f, 30.0f, 0.6f);
	} else if (kind == "flare") { // phase 5: illumination flare bursting 30 m over the point
		fx_.flare(p + Vector3(0, 30.0f, 0), 25.0f);
	} else if (kind == "time_skip") { // dev: fx clock + pos.x seconds (tests the clock rebase)
		fx_.debug_skip_time(static_cast<float>(pos.x));
	} else {
		return false;
	}
	fx_.flush();
	return true;
}

} // namespace godot
