// People: walker / survivor / body base mesh, soldier model, their shaders, look -> outfit.
// See dp_people.h for the vertex data layout.
#include "dp_people.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace godot;

namespace people {

const Vector3 RIFLE_MUZZLE(0.13f, 1.45f, -0.88f);
const Vector3 SNIPER_MUZZLE(0.13f, 1.45f, -1.2f);
const Vector3 AIM_LIFT(-0.045f, 0.13f, 0.03f);
const Vector3 SHOULDER_PIVOT(0.0f, 1.42f, -0.02f);
const Vector3 HIP_PIVOT(0.0f, 0.93f, 0.0f);

namespace {

constexpr float TAU_F = 6.28318530718f;

uint32_t mix32(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

float hash01(uint32_t h) { return static_cast<float>(mix32(h) & 0xFFFFu) / 65535.0f; }

Color hex(uint32_t rgb) {
	return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f);
}

// Walker regions (UV2.x).
constexpr float R_SKIN = 0, R_TORSO = 1, R_ARM = 2, R_LEG = 3, R_SHOE = 4, R_HEAD = 5;
// Soldier regions (UV2.x).
constexpr float S_SKIN = 0, S_CAMO = 1, S_GEAR = 2, S_METAL = 3, S_BOOT = 4, S_HELMET = 5, S_GHILLIE = 6, S_POLY = 7;

// One cross-section of a tube: centre, half width (rx, along the frame's X), half depth in front
// (rf, the -Z / "front" half) and behind (rb), child weight and along-limb value.
struct Ring {
	Vector3 c;
	float rx, rf, rb;
	float w = 0.0f;
	float along = 0.0f;
};

// Indexed, smooth-shaded mesh builder. Triangles are stored with their (b - a) x (c - a) pointing
// inwards (Godot's clockwise front faces); normals are the area-weighted average of the faces.
struct Builder {
	std::vector<Vector3> pos, nrm;
	std::vector<Vector2> uv, uv2;
	std::vector<int32_t> idx;
	float part = 0.0f, region = 0.0f;

	int vert(const Vector3 &p, float w, float along) {
		pos.push_back(p);
		nrm.push_back(Vector3());
		uv.push_back(Vector2(part, w));
		uv2.push_back(Vector2(region, along));
		return static_cast<int>(pos.size()) - 1;
	}
	void tri(int a, int b, int c, const Vector3 &inside) {
		Vector3 cr = (pos[b] - pos[a]).cross(pos[c] - pos[a]);
		const Vector3 mid = (pos[a] + pos[b] + pos[c]) / 3.0f;
		if (cr.dot(mid - inside) > 0.0f) {
			std::swap(b, c);
			cr = -cr;
		}
		idx.push_back(a);
		idx.push_back(b);
		idx.push_back(c);
		const Vector3 out = -cr;
		nrm[a] += out;
		nrm[b] += out;
		nrm[c] += out;
	}
	// Tube through rings; caps close the ends (cap_len > 0 pushes the cap centre out: rounded end).
	// jitter > 0 roughens the radii per vertex (ghillie).
	void tube(const std::vector<Ring> &rs, int sides, bool cap0, bool cap1, float cap_len0 = 0.0f, float cap_len1 = 0.0f,
			const Vector3 &xh = Vector3(1, 0, 0), float jitter = 0.0f, uint32_t jseed = 1u) {
		const int n = static_cast<int>(rs.size());
		std::vector<int> base(n);
		std::vector<Vector3> tang(n);
		for (int i = 0; i < n; ++i) {
			Vector3 t = i == 0 ? rs[1].c - rs[0].c : (i == n - 1 ? rs[n - 1].c - rs[n - 2].c : rs[i + 1].c - rs[i - 1].c);
			t.normalize();
			tang[i] = t;
			Vector3 X = xh - t * xh.dot(t);
			if (X.length_squared() < 1e-6f) {
				X = Vector3(0, 0, 1) - t * t.z;
			}
			X.normalize();
			const Vector3 Z = X.cross(t);
			base[i] = static_cast<int>(pos.size());
			for (int k = 0; k < sides; ++k) {
				const float a = TAU_F * static_cast<float>(k) / static_cast<float>(sides);
				const float ca = std::cos(a), sa = std::sin(a);
				float j = 1.0f;
				if (jitter > 0.0f) {
					j += jitter * (hash01(jseed * 7919u + static_cast<uint32_t>(i * 131 + k)) - 0.5f);
				}
				const Vector3 p = rs[i].c + X * (ca * rs[i].rx * j) + Z * (sa * (sa > 0.0f ? rs[i].rb : rs[i].rf) * j);
				vert(p, rs[i].w, rs[i].along);
			}
		}
		for (int i = 0; i + 1 < n; ++i) {
			const Vector3 in = (rs[i].c + rs[i + 1].c) * 0.5f;
			for (int k = 0; k < sides; ++k) {
				const int k1 = (k + 1) % sides;
				const int a = base[i] + k, b = base[i] + k1, c = base[i + 1] + k1, d = base[i + 1] + k;
				tri(a, b, c, in);
				tri(a, c, d, in);
			}
		}
		auto cap = [&](int i, float len, float dir) {
			const int c = vert(rs[i].c + tang[i] * (len * dir), rs[i].w, rs[i].along);
			const Vector3 in = rs[i].c - tang[i] * (0.01f * dir);
			for (int k = 0; k < sides; ++k) {
				tri(c, base[i] + k, base[i] + (k + 1) % sides, in);
			}
		};
		if (cap0) {
			cap(0, cap_len0, -1.0f);
		}
		if (cap1) {
			cap(n - 1, cap_len1, 1.0f);
		}
	}
	// Flat-shaded oriented box: centre, half extents, basis (columns = local axes).
	void box(const Vector3 &c, const Vector3 &h, const Basis &b, float w, bool bottom = true) {
		Vector3 k[8];
		for (int i = 0; i < 8; ++i) {
			const Vector3 l((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z);
			k[i] = c + b.xform(l);
		}
		static const int F[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
		for (int f = 0; f < 6; ++f) {
			if (!bottom && f == 0) {
				continue; // -Y face
			}
			const int a = vert(k[F[f][0]], w, 1.0f), bb = vert(k[F[f][1]], w, 1.0f), cc = vert(k[F[f][2]], w, 1.0f), d = vert(k[F[f][3]], w, 1.0f);
			tri(a, bb, cc, c);
			tri(a, cc, d, c);
		}
	}
	void box(const Vector3 &lo, const Vector3 &hi, float w = 0.0f) { box((lo + hi) * 0.5f, (hi - lo) * 0.5f, Basis(), w); }
	// Straight tube along an axis from a to b with constant radius.
	void rod(const Vector3 &a, const Vector3 &b, float r, int sides, float w = 0.0f, bool caps = true) {
		tube({ { a, r, r, r, w, 0.0f }, { b, r, r, r, w, 1.0f } }, sides, caps, caps);
	}
	int tris() const { return static_cast<int>(idx.size() / 3); }
	Ref<ArrayMesh> build(const Ref<Material> &mat) const {
		PackedVector3Array v, nn;
		PackedVector2Array t, t2;
		PackedColorArray col;
		PackedInt32Array ix;
		const int64_t n = static_cast<int64_t>(pos.size());
		v.resize(n);
		nn.resize(n);
		t.resize(n);
		t2.resize(n);
		col.resize(n);
		for (int64_t i = 0; i < n; ++i) {
			v.set(i, pos[i]);
			Vector3 q = nrm[i];
			nn.set(i, q.length_squared() > 1e-12f ? q.normalized() : Vector3(0, 1, 0));
			t.set(i, uv[i]);
			t2.set(i, uv2[i]);
			col.set(i, Color(1, 1, 1, 1));
		}
		ix.resize(static_cast<int64_t>(idx.size()));
		for (size_t i = 0; i < idx.size(); ++i) {
			ix.set(static_cast<int64_t>(i), idx[i]);
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_NORMAL] = nn;
		arrays[Mesh::ARRAY_COLOR] = col;
		arrays[Mesh::ARRAY_TEX_UV] = t;
		arrays[Mesh::ARRAY_TEX_UV2] = t2;
		arrays[Mesh::ARRAY_INDEX] = ix;
		Ref<ArrayMesh> m;
		m.instantiate();
		m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		m->surface_set_material(0, mat);
		return m;
	}
};

Vector3 V(float x, float y, float z) { return Vector3(x, y, z); }

// Shared body: legs (+ shoes), trunk, neck, head. Regions: walker or soldier set.
struct BodyLook {
	float leg, shoe, torso, skin, head;
};

void add_legs(Builder &b, bool lo, const BodyLook &L, bool soldier) {
	const int SIDES = lo ? 4 : 6;
	for (int s = 0; s < 2; ++s) {
		const float x = s == 0 ? -0.1f : 0.1f;
		b.part = s == 0 ? 1.0f : 2.0f;
		b.region = L.leg;
		auto al = [](float y) { return (0.97f - y) / 0.87f; };
		std::vector<Ring> leg;
		const float bot = soldier ? 0.16f : 0.1f; // soldiers: the boot shaft covers the ankle
		if (lo) {
			leg = { { V(x, 0.97f, 0), 0.085f, 0.09f, 0.095f, 0, 0 }, { V(x, 0.5f, -0.01f), 0.058f, 0.06f, 0.055f, 0.5f, al(0.5f) },
				{ V(x, bot, 0.01f), 0.042f, 0.042f, 0.045f, 1, 1 } };
		} else {
			leg = {
				{ V(x, 0.97f, 0), 0.085f, 0.09f, 0.095f, 0, 0 },
				{ V(x, 0.63f, -0.005f), 0.066f, 0.07f, 0.064f, 0, al(0.63f) },
				{ V(x, 0.50f, -0.01f), 0.056f, 0.058f, 0.052f, 0.5f, al(0.5f) },
				{ V(x, 0.40f, 0.0f), 0.056f, 0.054f, 0.068f, 1, al(0.4f) },
				{ V(x, 0.24f, 0.005f), 0.045f, 0.044f, 0.05f, 1, al(0.24f) },
				{ V(x, bot, 0.01f), 0.041f, 0.04f, 0.043f, 1, 1 },
			};
		}
		b.tube(leg, SIDES, false, true, 0.0f, 0.0f);
		// Shoe / boot along -Z: frame X = side, "back" half = top, "front" half = sole side.
		b.region = L.shoe;
		std::vector<Ring> foot;
		const float k = soldier ? 1.1f : 1.0f;
		if (lo) {
			foot = { { V(x, 0.05f, 0.07f), 0.042f * k, 0.05f, 0.04f * k, 1, 1 }, { V(x, 0.04f, -0.16f), 0.045f * k, 0.04f, 0.03f * k, 1, 1 } };
			b.tube(foot, 4, true, true, 0.0f, 0.0f);
		} else {
			foot = {
				{ V(x, 0.05f, 0.075f), 0.04f * k, 0.05f, 0.04f * k, 1, 1 },
				{ V(x, 0.05f, 0.02f), 0.048f * k, 0.05f, 0.06f * k, 1, 1 },
				{ V(x, 0.045f, -0.09f), 0.05f * k, 0.045f, 0.036f * k, 1, 1 },
				{ V(x, 0.036f, -0.165f), 0.042f * k, 0.036f, 0.024f * k, 1, 1 },
			};
			b.tube(foot, 6, true, true, 0.015f, 0.015f);
		}
		if (soldier) {
			// Boot shaft over the ankle, laced.
			b.tube({ { V(x, 0.03f, 0.01f), 0.05f, 0.052f, 0.055f, 1, 1 }, { V(x, 0.2f, 0.012f), 0.048f, 0.048f, 0.05f, 1, 1 } }, SIDES, false, true, 0.0f, 0.0f);
		}
	}
}

void add_trunk_head(Builder &b, bool lo, const BodyLook &L, bool hair = false) {
	b.part = 0.0f;
	b.region = L.torso;
	// Trunk up to broad, sloping shoulders: the deltoid rings (y 1.39 - 1.47) reach out over the
	// arm roots (x 0.235, radius 0.06) so the arms grow out of the shoulder instead of hanging
	// beside it; a trapezius ring slopes up into a short, thick neck.
	if (lo) {
		b.tube({ { V(0, 0.86f, 0), 0.135f, 0.085f, 0.095f }, { V(0, 1.1f, 0), 0.16f, 0.1f, 0.105f }, { V(0, 1.3f, 0), 0.185f, 0.11f, 0.1f },
					   { V(0, 1.44f, 0.01f), 0.235f, 0.085f, 0.085f }, { V(0, 1.505f, 0.01f), 0.12f, 0.065f, 0.065f } },
				6, true, false, 0.03f);
	} else {
		b.tube({
					   { V(0, 0.86f, 0), 0.135f, 0.085f, 0.095f },
					   { V(0, 0.96f, 0), 0.175f, 0.1f, 0.115f },
					   { V(0, 1.1f, 0), 0.155f, 0.095f, 0.095f },
					   { V(0, 1.27f, -0.005f), 0.178f, 0.115f, 0.1f },
					   { V(0, 1.38f, 0.0f), 0.215f, 0.105f, 0.098f },
					   { V(0, 1.445f, 0.008f), 0.24f, 0.082f, 0.085f },
					   { V(0, 1.49f, 0.012f), 0.17f, 0.07f, 0.072f },
					   { V(0, 1.52f, 0.008f), 0.09f, 0.06f, 0.06f },
			   },
				10, true, false, 0.03f);
	}
	// Neck: short and thick, blends into the head's turn.
	b.region = L.skin;
	b.tube({ { V(0, 1.5f, 0.005f), 0.062f, 0.058f, 0.06f, 0.0f, 0 }, { V(0, 1.585f, -0.008f), 0.054f, 0.05f, 0.054f, 0.7f, 0 } }, lo ? 4 : 6, false, false);
	// Head: chin, jaw, cheekbones, brow ridge, skull.
	b.region = L.head;
	if (lo) {
		b.tube({ { V(0, 1.575f, -0.035f), 0.05f, 0.05f, 0.03f, 1 }, { V(0, 1.665f, -0.008f), 0.075f, 0.092f, 0.08f, 1 }, { V(0, 1.775f, 0.005f), 0.075f, 0.08f, 0.085f, 1 } },
				5, true, true, 0.01f, 0.035f);
	} else {
		b.tube({
					   { V(0, 1.565f, -0.042f), 0.034f, 0.03f, 0.03f, 1 }, // chin
					   { V(0, 1.6f, -0.022f), 0.062f, 0.072f, 0.052f, 1 }, // jaw line
					   { V(0, 1.65f, -0.01f), 0.072f, 0.088f, 0.075f, 1 }, // cheekbones
					   { V(0, 1.705f, -0.004f), 0.076f, 0.096f, 0.088f, 1 }, // brow ridge
					   { V(0, 1.75f, 0.004f), 0.08f, 0.086f, 0.094f, 1 }, // skull
					   { V(0, 1.795f, 0.008f), 0.066f, 0.07f, 0.08f, 1 },
			   },
				8, true, true, 0.012f, 0.025f);
		b.region = L.skin;
		// Nose and ears: small capped tubes (a flat-shaded box costs 24 vertices).
		b.tube({ { V(0, 1.695f, -0.088f), 0.01f, 0.006f, 0.006f, 1 }, { V(0, 1.648f, -0.108f), 0.013f, 0.01f, 0.008f, 1 } }, 4, false, true, 0.0f, 0.006f);
		for (int s = 0; s < 2; ++s) {
			const float sx = s == 0 ? -1.0f : 1.0f;
			b.tube({ { V(sx * 0.07f, 1.655f, 0.014f), 0.014f, 0.006f, 0.006f, 1 }, { V(sx * 0.084f, 1.69f, 0.02f), 0.012f, 0.005f, 0.005f, 1 } }, 3, true, true, 0.0f, 0.004f,
					Vector3(0, 0, 1));
		}
		if (hair) {
			// Hair shell (region 6) hugging the skull: five rings that round off into a dome a
			// centimetre or two above the scalp (a straight-sided shell read as a bucket from above
			// and behind), a ragged lower edge (alternate strands hang lower) that follows a
			// hairline sloping from the forehead down to the nape and tucks in against the neck.
			// The shader shrinks it into the skull (bald) or drops the back to the collar (long).
			b.region = 6.0f;
			const int h0 = static_cast<int>(b.pos.size());
			constexpr int HS = 10;
			b.tube({
						   { V(0, 1.685f, 0.004f), 0.083f, 0.1f, 0.098f, 1, 0.0f },
						   { V(0, 1.73f, 0.006f), 0.086f, 0.097f, 0.102f, 1, 0.35f },
						   { V(0, 1.77f, 0.008f), 0.082f, 0.086f, 0.098f, 1, 0.6f },
						   { V(0, 1.8f, 0.01f), 0.068f, 0.072f, 0.083f, 1, 0.8f },
						   { V(0, 1.821f, 0.012f), 0.04f, 0.043f, 0.05f, 1, 1.0f },
				   },
					HS, false, true, 0.0f, 0.011f, Vector3(1, 0, 0), 0.06f, 311u);
			for (int i = h0; i < h0 + HS; ++i) {
				Vector3 &p = b.pos[static_cast<size_t>(i)];
				const float front = std::clamp(-p.z / 0.09f, -1.0f, 1.0f);
				const bool lo_strand = ((i - h0) & 1) == 0;
				p.y += front * 0.055f - 0.022f * hash01(static_cast<uint32_t>(i) * 613u) + (front > 0.5f ? 0.004f : (lo_strand ? -0.016f : -0.002f));
				if (front > 0.3f) {
					p.z += 0.012f; // forehead fringe sits on the brow, not out in the air
				} else if (front < 0.0f) {
					// Nape and sides: tuck the edge in against the narrower back of the head / neck.
					const float k = 1.0f + 0.16f * front;
					p.x *= k;
					p.z = 0.004f + (p.z - 0.004f) * k;
				}
			}
			// Tufts: small random in / out pushes on the upper rings, the crown a little up.
			const int h1 = static_cast<int>(b.pos.size());
			for (int i = h0 + HS; i < h1; ++i) {
				Vector3 &p = b.pos[static_cast<size_t>(i)];
				const float out = (hash01(static_cast<uint32_t>(i) * 977u) - 0.4f) * 0.012f;
				const Vector3 r(p.x, 0.0f, p.z - 0.008f);
				p += (r.length_squared() > 1e-6f ? r.normalized() : Vector3()) * out + Vector3(0, (i - h0) >= 3 * HS ? std::fabs(out) * 0.6f : 0.0f, 0);
			}
		}
	}
}

} // namespace

// ---------------------------------------------------------------- walker mesh

Ref<ArrayMesh> make_walker_mesh(const Ref<Material> &mat, int lod) {
	Builder b;
	const bool lo = lod > 0;
	const BodyLook L{ R_LEG, R_SHOE, R_TORSO, R_SKIN, R_HEAD };
	add_legs(b, lo, L, false);
	add_trunk_head(b, lo, L, !lo);
	// Arms hanging straight down at x = +-0.235 (rest pose); the shader raises and bends them.
	const int SIDES = lo ? 4 : 6;
	for (int s = 0; s < 2; ++s) {
		const float x = s == 0 ? -0.235f : 0.235f;
		b.part = s == 0 ? 3.0f : 4.0f;
		b.region = R_ARM;
		auto al = [](float y) { return (1.47f - y) / 0.53f; };
		if (lo) {
			b.tube({ { V(x, 1.47f, 0), 0.058f, 0.058f, 0.058f, 0, 0 }, { V(x, 1.165f, 0), 0.044f, 0.044f, 0.044f, 0.5f, al(1.165f) },
						   { V(x, 0.95f, 0), 0.034f, 0.034f, 0.034f, 1, 1 } },
					SIDES, true, false, 0.03f);
		} else {
			b.tube({
						   { V(x, 1.48f, 0.0f), 0.062f, 0.064f, 0.064f, 0, 0 },
						   { V(x, 1.42f, 0.0f), 0.066f, 0.066f, 0.066f, 0, al(1.42f) },
						   { V(x, 1.34f, 0.0f), 0.056f, 0.056f, 0.056f, 0, al(1.34f) },
						   { V(x, 1.24f, 0.0f), 0.046f, 0.048f, 0.048f, 0, al(1.24f) },
						   { V(x, 1.165f, 0.0f), 0.042f, 0.042f, 0.042f, 0.5f, al(1.165f) },
						   { V(x, 1.08f, 0.0f), 0.045f, 0.046f, 0.044f, 1, al(1.08f) },
						   { V(x, 0.95f, 0.0f), 0.033f, 0.033f, 0.033f, 1, 1 },
				   },
					SIDES, true, false, 0.03f);
		}
		// Hand: flat, palm facing the thigh.
		b.region = R_SKIN;
		if (lo) {
			b.tube({ { V(x, 0.95f, -0.005f), 0.022f, 0.04f, 0.035f, 1, 1 }, { V(x, 0.8f, -0.005f), 0.016f, 0.035f, 0.03f, 1, 1 } }, 4, false, true, 0.0f, 0.02f);
		} else {
			b.tube({ { V(x, 0.95f, -0.005f), 0.022f, 0.04f, 0.035f, 1, 1 }, { V(x, 0.865f, -0.008f), 0.022f, 0.046f, 0.04f, 1, 1 },
						   { V(x, 0.79f, -0.01f), 0.016f, 0.035f, 0.03f, 1, 1 } },
					6, false, true, 0.0f, 0.02f);
		}
	}
	return b.build(mat);
}

// ---------------------------------------------------------------- soldier mesh

Ref<ArrayMesh> make_soldier_mesh(const Ref<Material> &mat, bool sniper) {
	Builder b;
	const BodyLook L{ S_CAMO, S_BOOT, S_CAMO, S_SKIN, S_SKIN };
	add_legs(b, false, L, true);
	// Knee pads (move with the knee: half weight).
	for (int s = 0; s < 2; ++s) {
		const float x = s == 0 ? -0.1f : 0.1f;
		b.part = s == 0 ? 1.0f : 2.0f;
		b.region = S_GEAR;
		b.box(V(x, 0.5f, -0.058f), V(0.047f, 0.055f, 0.018f), Basis(), 0.5f);
	}
	add_trunk_head(b, false, L);
	b.part = 0.0f;
	// Belt with a dump pouch, plate carrier with mag pouches, admin pouch and radio, shoulder straps.
	b.region = S_GEAR;
	b.tube({ { V(0, 0.93f, 0), 0.182f, 0.106f, 0.12f }, { V(0, 0.995f, 0), 0.18f, 0.104f, 0.118f } }, 10, false, false);
	b.tube({ { V(0, 1.05f, -0.005f), 0.196f, 0.132f, 0.128f }, { V(0, 1.25f, -0.005f), 0.2f, 0.14f, 0.13f }, { V(0, 1.41f, 0.0f), 0.188f, 0.122f, 0.118f } }, 8, false, false);
	for (int k = 0; k < 3; ++k) {
		const float x = -0.1f + 0.1f * static_cast<float>(k);
		b.box(V(x, 1.15f, -0.158f), V(0.037f, 0.062f, 0.03f), Basis(), 0.0f);
	}
	b.box(V(0, 1.33f, -0.148f), V(0.075f, 0.045f, 0.022f), Basis(), 0.0f);
	b.box(V(0.205f, 1.17f, 0.04f), V(0.03f, 0.075f, 0.04f), Basis(), 0.0f);
	b.box(V(-0.205f, 1.12f, -0.02f), V(0.028f, 0.05f, 0.05f), Basis(), 0.0f);
	b.box(V(-0.13f, 0.97f, 0.125f), V(0.06f, 0.05f, 0.035f), Basis(), 0.0f);
	for (int s = 0; s < 2; ++s) {
		b.box(V(s == 0 ? -0.11f : 0.11f, 1.445f, 0.0f), V(0.042f, 0.018f, 0.125f), Basis(), 0.0f);
	}
	if (!sniper) {
		// Assault pack with a rolled mat on top.
		b.tube({ { V(0, 1.0f, 0.205f), 0.14f, 0.07f, 0.08f }, { V(0, 1.2f, 0.215f), 0.155f, 0.08f, 0.09f }, { V(0, 1.43f, 0.205f), 0.14f, 0.07f, 0.075f } }, 8, true, true, 0.02f,
				0.02f);
		b.box(V(0, 1.12f, 0.3f), V(0.09f, 0.08f, 0.02f), Basis(), 0.0f); // lid pocket
		b.region = S_CAMO;
		b.tube({ { V(-0.16f, 1.48f, 0.2f), 0.05f, 0.05f, 0.05f }, { V(0.16f, 1.48f, 0.2f), 0.05f, 0.05f, 0.05f } }, 6, true, true, 0.0f, 0.0f, Vector3(0, 1, 0));
		// Helmet (cover): raised at the front over the brow, headset cups, NVG mount.
		b.region = S_HELMET;
		const int h0 = static_cast<int>(b.pos.size());
		b.tube({
					   { V(0, 1.645f, -0.01f), 0.128f, 0.142f, 0.138f, 1 },
					   { V(0, 1.665f, -0.01f), 0.131f, 0.146f, 0.141f, 1 },
					   { V(0, 1.735f, -0.01f), 0.122f, 0.134f, 0.13f, 1 },
					   { V(0, 1.795f, -0.01f), 0.094f, 0.1f, 0.1f, 1 },
			   },
				10, false, true, 0.0f, 0.03f);
		for (size_t i = static_cast<size_t>(h0); i < b.pos.size(); ++i) {
			Vector3 &p = b.pos[i];
			if (p.y < 1.7f && p.z < 0.0f) {
				p.y += -p.z * 0.62f;
			}
		}
		b.region = S_POLY;
		for (int s = 0; s < 2; ++s) {
			b.box(V(s == 0 ? -0.09f : 0.09f, 1.665f, 0.005f), V(0.022f, 0.036f, 0.036f), Basis(), 1.0f);
		}
		b.region = S_METAL;
		b.box(V(0, 1.75f, -0.142f), V(0.026f, 0.024f, 0.012f), Basis(), 1.0f);
	} else {
		// Small pack and a ghillie hood + cape: shaggy, open at the face.
		b.tube({ { V(0, 1.02f, 0.18f), 0.12f, 0.06f, 0.065f }, { V(0, 1.3f, 0.185f), 0.125f, 0.06f, 0.065f } }, 6, true, true, 0.02f, 0.02f);
		b.region = S_GHILLIE;
		b.tube({
					   { V(0, 1.05f, 0.08f), 0.24f, 0.08f, 0.17f },
					   { V(0, 1.3f, 0.04f), 0.27f, 0.1f, 0.18f },
					   { V(0, 1.47f, 0.0f), 0.25f, 0.08f, 0.16f },
					   { V(0, 1.6f, 0.0f), 0.135f, 0.005f, 0.13f, 0.6f },
					   { V(0, 1.72f, 0.0f), 0.13f, 0.02f, 0.125f, 1 },
					   { V(0, 1.82f, 0.0f), 0.085f, 0.06f, 0.09f, 1 },
			   },
				10, false, true, 0.0f, 0.04f, Vector3(1, 0, 0), 0.32f, 77u);
	}
	// Arms (part 3 left, 4 right) and the rifle (part 5). The procedural shader turns all three as one
	// rigid piece about the shoulder line; the clip shader skins the arms to their bones (UV.y = elbow
	// weight) and the rifle to its prop bone. UV2.y on the arms = aim weight (see the end).
	b.region = S_CAMO;
	const float grip_z = sniper ? -0.3f : -0.235f, fore_z = sniper ? -0.64f : -0.56f;
	const Vector3 rs(0.215f, 1.43f, -0.01f), re(0.25f, 1.2f, sniper ? -0.14f : -0.1f), rh(0.13f, 1.37f, grip_z);
	const Vector3 ls(-0.215f, 1.43f, -0.01f), le(-0.13f, 1.22f, sniper ? -0.4f : -0.36f), lh(0.12f, 1.395f, fore_z);
	auto arm = [&](const Vector3 &s, const Vector3 &e, const Vector3 &h) {
		b.tube({ { s, 0.062f, 0.062f, 0.062f, 0.0f }, { s.lerp(e, 0.5f), 0.054f, 0.054f, 0.054f, 0.0f }, { e, 0.046f, 0.046f, 0.046f, 0.5f },
					   { e.lerp(h, 0.5f), 0.045f, 0.045f, 0.045f, 1.0f }, { h + (h - e).normalized() * -0.04f, 0.036f, 0.036f, 0.036f, 1.0f } },
				6, true, false, 0.03f);
	};
	const int arm0 = static_cast<int>(b.pos.size());
	b.part = 4.0f;
	arm(rs, re, rh);
	b.part = 3.0f;
	arm(ls, le, lh);
	const int arm1 = static_cast<int>(b.pos.size());
	b.region = S_BOOT; // gloves
	b.part = 4.0f;
	b.box(rh + V(0.0f, -0.008f, 0.0f), V(0.038f, 0.04f, 0.048f), Basis(), 1.0f);
	b.part = 3.0f;
	b.box(lh + V(0.0f, -0.012f, 0.0f), V(0.036f, 0.034f, 0.052f), Basis(), 1.0f);
	b.part = 5.0f;
	const float X = 0.13f, Y = 1.45f; // bore axis
	const Vector3 zx(0, 0, -1);
	auto along_z = [&](float z0, float z1, float y, float r, int sides) {
		b.tube({ { V(X, y, z0), r, r, r }, { V(X, y, z1), r, r, r } }, sides, true, true, 0.0f, 0.0f, Vector3(1, 0, 0));
	};
	if (sniper) {
		b.region = S_POLY;
		b.box(V(X, 1.42f, -0.08f), V(0.024f, 0.05f, 0.115f), Basis(), 0.0f); // stock
		b.box(V(X, 1.476f, -0.07f), V(0.02f, 0.012f, 0.07f), Basis(), 0.0f); // cheek riser
		b.box(V(X, 1.385f, -0.3f), V(0.014f, 0.045f, 0.02f), Basis(Vector3(1, 0, 0), 0.3f), 0.0f); // grip
		b.box(V(X, 1.39f, -0.41f), V(0.016f, 0.036f, 0.032f), Basis(), 0.0f); // magazine
		b.box(V(X, 1.447f, -0.67f), V(0.026f, 0.028f, 0.15f), Basis(), 0.0f); // fore-end
		b.region = S_METAL;
		b.box(V(X, 1.455f, -0.36f), V(0.027f, 0.035f, 0.16f), Basis(), 0.0f); // receiver
		b.tube({ { V(X, 1.535f, -0.17f), 0.026f, 0.026f, 0.026f }, { V(X, 1.535f, -0.22f), 0.019f, 0.019f, 0.019f }, { V(X, 1.535f, -0.46f), 0.019f, 0.019f, 0.019f },
					   { V(X, 1.535f, -0.5f), 0.031f, 0.031f, 0.031f }, { V(X, 1.535f, -0.56f), 0.031f, 0.031f, 0.031f } },
				8, true, true); // scope
		b.box(V(X, 1.5f, -0.27f), V(0.012f, 0.016f, 0.015f), Basis(), 0.0f);
		b.box(V(X, 1.5f, -0.42f), V(0.012f, 0.016f, 0.015f), Basis(), 0.0f);
		along_z(-0.82f, -1.14f, Y, 0.011f, 6); // barrel
		along_z(-1.135f, -1.2f, Y, 0.017f, 6); // muzzle brake
		for (int s = 0; s < 2; ++s) {
			b.box(V(X + (s == 0 ? -0.014f : 0.014f), 1.41f, -0.76f), V(0.005f, 0.006f, 0.1f), Basis(), 0.0f); // folded bipod
		}
	} else {
		b.region = S_POLY;
		b.box(V(X, 1.43f, -0.07f), V(0.022f, 0.046f, 0.1f), Basis(), 0.0f); // stock
		b.box(V(X, 1.385f, -0.235f), V(0.014f, 0.045f, 0.02f), Basis(Vector3(1, 0, 0), 0.3f), 0.0f); // grip
		b.box(V(X, 1.375f, -0.335f), V(0.015f, 0.05f, 0.03f), Basis(Vector3(1, 0, 0), -0.12f), 0.0f); // magazine
		b.box(V(X, 1.3f, -0.348f), V(0.015f, 0.035f, 0.029f), Basis(Vector3(1, 0, 0), -0.35f), 0.0f);
		b.region = S_METAL;
		b.box(V(X, 1.455f, -0.31f), V(0.026f, 0.038f, 0.14f), Basis(), 0.0f); // receiver
		b.box(V(X, 1.497f, -0.3f), V(0.012f, 0.01f, 0.04f), Basis(), 0.0f); // optic mount
		along_z(-0.36f, -0.235f, 1.522f, 0.021f, 8); // optic
		along_z(-0.45f, -0.71f, Y, 0.025f, 8); // handguard
		b.box(V(X - 0.028f, 1.45f, -0.63f), V(0.011f, 0.012f, 0.03f), Basis(), 0.0f); // weapon light
		along_z(-0.7f, -0.84f, Y, 0.009f, 6); // barrel
		along_z(-0.83f, -0.88f, Y, 0.014f, 6); // muzzle device
	}
	(void)zx;
	// Aim weight (UV2.y) of the arms + rifle: 1 for the hands and rifle (raised into the shoulder when
	// aiming), the upper arms blended from 0 at the shoulder to 1 near the elbow. The rifle is part 5
	// with UV.y = 1.
	for (int i = arm0; i < static_cast<int>(b.pos.size()); ++i) {
		float w = 1.0f;
		if (i < arm1) {
			const Vector3 &p = b.pos[static_cast<size_t>(i)];
			const float d = std::min(p.distance_to(rs), p.distance_to(ls));
			w = std::clamp((d - 0.03f) / 0.2f, 0.0f, 1.0f);
		} else {
			b.uv[static_cast<size_t>(i)].y = 1.0f;
		}
		b.uv2[static_cast<size_t>(i)].y = w;
	}
	return b.build(mat);
}

// ---------------------------------------------------------------- outfits

namespace {

// Tops by outfit family, sRGB hex, linearised once. Bottoms are indices into the shader's
// BOTTOMS palette (15 = the top's colour: overalls, scrubs, uniforms).
struct OutfitTables {
	static constexpr int N_CASUAL = 16, N_WORK = 6, N_SHIRT = 6, N_SCRUBS = 4, N_UNIFORM = 3;
	Color casual[N_CASUAL], work[N_WORK], shirt[N_SHIRT], scrubs[N_SCRUBS], uniform[N_UNIFORM], coat;
	OutfitTables() {
		// The dead wear what they died in, months ago: faded, sun-bleached, mud-soaked. No candy
		// colours; the brightest top (dingy shirt / white coat) stays a grey-beige well under the
		// ground's brightness so it never outshines the scene.
		static const uint32_t CASUAL[N_CASUAL] = { 0x5C5A55, 0x38383A, 0x2E3545, 0x5A302B, 0x3A4131, 0x6E6340, 0x7E786A, 0x232222, 0x573429,
			0x4E3C2E, 0x46505F, 0x6F6754, 0x44282A, 0x484834, 0x5B5E62, 0x2E4144 };
		static const uint32_t WORK[N_WORK] = { 0x74513A, 0x343E4B, 0x523D2F, 0x484A36, 0x67603F, 0x3A3A39 };
		static const uint32_t SHIRT[N_SHIRT] = { 0x667280, 0x7E796D, 0x726956, 0x75726B, 0x535E6C, 0x7A7064 };
		static const uint32_t SCRUBS[N_SCRUBS] = { 0x3C5557, 0x56666E, 0x4A5C4E, 0x363F55 };
		static const uint32_t UNIFORM[N_UNIFORM] = { 0x1E2638, 0x202022, 0x2C3440 };
		for (int i = 0; i < N_CASUAL; ++i) casual[i] = hex(CASUAL[i]).srgb_to_linear();
		for (int i = 0; i < N_WORK; ++i) work[i] = hex(WORK[i]).srgb_to_linear();
		for (int i = 0; i < N_SHIRT; ++i) shirt[i] = hex(SHIRT[i]).srgb_to_linear();
		for (int i = 0; i < N_SCRUBS; ++i) scrubs[i] = hex(SCRUBS[i]).srgb_to_linear();
		for (int i = 0; i < N_UNIFORM; ++i) uniform[i] = hex(UNIFORM[i]).srgb_to_linear();
		coat = hex(0x837E72).srgb_to_linear(); // once-white coat, now dingy grey-beige
	}
};

const OutfitTables &outfit_tables() {
	static const OutfitTables t;
	return t;
}

} // namespace

Color walker_outfit(uint32_t look) {
	static const int CASUAL_BOT[] = { 3, 4, 5, 6, 9, 13, 14 };
	static const int WORK_BOT[] = { 6, 7, 4, 13 };
	static const int SHIRT_BOT[] = { 8, 3, 5, 9 };
	const OutfitTables &T = outfit_tables();
	const uint32_t h = mix32(look * 0x9E3779B9u + 0x51u);
	const uint32_t r = mix32(h + 1u);
	const uint32_t o = h % 100u;
	Color top;
	int bot;
	if (o < 58u) { // civilians: hoodies, tees, jackets; jeans mostly
		top = T.casual[r % OutfitTables::N_CASUAL];
		bot = (r >> 8) % 10u < 6u ? static_cast<int>((r >> 12) % 3u) : CASUAL_BOT[(r >> 12) % 7u];
	} else if (o < 72u) { // work clothes, some overalls
		top = T.work[r % OutfitTables::N_WORK];
		bot = (r >> 8) % 3u == 0u ? 15 : WORK_BOT[(r >> 12) % 4u];
	} else if (o < 83u) { // shirts and slacks
		top = T.shirt[r % OutfitTables::N_SHIRT];
		bot = SHIRT_BOT[(r >> 12) % 4u];
	} else if (o < 90u) { // medical scrubs
		top = T.scrubs[r % OutfitTables::N_SCRUBS];
		bot = 15;
	} else if (o < 96u) { // police / security
		top = T.uniform[r % OutfitTables::N_UNIFORM];
		bot = (r >> 8) % 2u ? 15 : 11;
	} else {
		top = T.coat;
		bot = 8;
	}
	const float shade = 0.72f + 0.24f * static_cast<float>((r >> 3) & 0xFFFFu) / 65535.0f;
	// Faded towards grey, light tops pulled down hardest (dingy, never the brightest thing on screen).
	const float lum = 0.3f * top.r + 0.59f * top.g + 0.11f * top.b;
	const float k = shade / (1.0f + 3.0f * lum);
	const float fade = 0.3f;
	return Color((top.r + (lum - top.r) * fade) * k, (top.g + (lum - top.g) * fade) * k, (top.b + (lum - top.b) * fade) * k,
			(static_cast<float>(bot) + 0.5f) / 16.0f);
}

Color survivor_outfit(uint32_t look, bool gunner) {
	// Living, washed now and then, but months into the collapse: muted, no neon.
	static const uint32_t CLOTHES[] = { 0x3E5670, 0x7A6038, 0x66696C, 0x8A5232, 0x4A5838, 0x6A302B, 0x948E80, 0x34445A };
	const uint32_t h = mix32(look * 0x85EBCA6Bu + 3u);
	if (gunner) {
		const Color c = hex(0x4A4F33).srgb_to_linear();
		return Color(c.r, c.g, c.b, (7.0f + 0.5f) / 16.0f);
	}
	const float shade = 0.82f + 0.2f * hash01(h >> 4);
	const Color c = hex(CLOTHES[h % 8u]).srgb_to_linear();
	static const int BOT[] = { 0, 1, 2, 4, 6, 7, 13 };
	return Color(c.r * shade, c.g * shade, c.b * shade, (static_cast<float>(BOT[(h >> 9) % 7u]) + 0.5f) / 16.0f);
}

// ---------------------------------------------------------------- shaders

namespace {

const char *G_UTIL = R"(
mat3 rot_x(float a) { float c = cos(a), s = sin(a); return mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, c, s), vec3(0.0, -s, c)); }
mat3 rot_y(float a) { float c = cos(a), s = sin(a); return mat3(vec3(c, 0.0, -s), vec3(0.0, 1.0, 0.0), vec3(s, 0.0, c)); }
mat3 rot_z(float a) { float c = cos(a), s = sin(a); return mat3(vec3(c, s, 0.0), vec3(-s, c, 0.0), vec3(0.0, 0.0, 1.0)); }
void rotp(inout vec3 v, inout vec3 n, vec3 p, mat3 r) { v = p + r * (v - p); n = r * n; }
// Per-instance hash of the look seed (0..1), one stream per key k.
float hs(float s, float k) { return fract(sin(s * 91.3458 * k + k * 47.853) * 43758.5453); }
float h1(float n) { return fract(sin(n) * 43758.5453); }
float vn(vec3 p) {
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	float n = dot(i, vec3(1.0, 57.0, 113.0));
	return mix(mix(mix(h1(n), h1(n + 1.0), f.x), mix(h1(n + 57.0), h1(n + 58.0), f.x), f.y),
			mix(mix(h1(n + 113.0), h1(n + 114.0), f.x), mix(h1(n + 170.0), h1(n + 171.0), f.x), f.y), f.z);
}
)";

// Outfit palettes (sRGB, converted to linear in outfit()) and the per-instance build.
const char *G_OUTFIT = R"(
const vec3 BOTTOMS[16] = vec3[16](
	vec3(0.21, 0.25, 0.33), vec3(0.14, 0.16, 0.23), vec3(0.30, 0.34, 0.41), vec3(0.09, 0.09, 0.09),
	vec3(0.39, 0.35, 0.27), vec3(0.28, 0.28, 0.27), vec3(0.31, 0.24, 0.18), vec3(0.27, 0.28, 0.20),
	vec3(0.14, 0.15, 0.19), vec3(0.42, 0.38, 0.31), vec3(0.22, 0.29, 0.30), vec3(0.12, 0.13, 0.17),
	vec3(0.21, 0.25, 0.33), vec3(0.23, 0.23, 0.21), vec3(0.25, 0.22, 0.19), vec3(1.0, 1.0, 1.0));
const vec3 HAIRS[6] = vec3[6](vec3(0.07, 0.06, 0.055), vec3(0.17, 0.11, 0.07), vec3(0.32, 0.23, 0.15),
	vec3(0.46, 0.37, 0.23), vec3(0.40, 0.39, 0.36), vec3(0.42, 0.20, 0.10));
const vec3 SHOES[5] = vec3[5](vec3(0.08, 0.075, 0.07), vec3(0.24, 0.16, 0.10), vec3(0.40, 0.38, 0.34),
	vec3(0.25, 0.25, 0.26), vec3(0.40, 0.31, 0.20));

// ic = instance colour (linear top colour, alpha = bottoms code). a = (sleeve end, shorts end,
// belt height, hairline), b = (hair style 0 short / 1 long / 2 bald, blood, tears, seed).
void outfit(float seed, vec4 ic, float living, out vec3 top, out vec3 bot, out vec3 skin, out vec3 hair, out vec3 shoe, out vec4 a, out vec4 b) {
	top = ic.rgb;
	int bi = int(clamp(ic.a * 16.0, 0.0, 15.0));
	bot = bi == 15 ? top * 0.9 : pow(BOTTOMS[bi], vec3(2.2)) * (0.85 + 0.3 * hs(seed, 2.3));
	float t = hs(seed, 7.13);
	vec3 dead = mix(vec3(0.37, 0.40, 0.33), vec3(0.5, 0.5, 0.44), t);
	dead = mix(dead, vec3(0.40, 0.41, 0.40), step(0.78, hs(seed, 1.9)) * 0.55);
	vec3 alive = mix(vec3(0.36, 0.24, 0.17), vec3(0.88, 0.70, 0.58), t);
	skin = pow(mix(dead, alive, living), vec3(2.2));
	hair = pow(HAIRS[int(hs(seed, 4.7) * 5.99)] * mix(0.72, 1.0, living), vec3(2.2)); // the dead: matted, dirty
	shoe = pow(SHOES[int(hs(seed, 6.1) * 4.99)], vec3(2.2));
	float sl = hs(seed, 3.7);
	a.x = sl < 0.55 ? 1.2 : (sl < 0.85 ? 0.3 : 0.62);
	a.y = (hs(seed, 8.3) < 0.07 && bi != 15) ? 0.5 : 1.2;
	a.z = 0.99 + (hs(seed, 5.3) - 0.5) * 0.07;
	a.w = 1.748 + (hs(seed, 9.7) - 0.5) * 0.025 + step(0.85, hs(seed, 2.9)) * 0.03;
	float hb = hs(seed, 1.3);
	b.x = hb < mix(0.14, 0.1, living) ? 2.0 : (hb > 0.7 ? 1.0 : 0.0);
	b.y = (1.0 - living) * hs(seed, 6.7);
	b.z = (1.0 - living) * hs(seed, 3.3);
	b.w = seed;
}

// Heavier / thinner build (heavy -1..1): trunk and limb girth, belly, shoulder width.
vec3 shape(vec3 v, float part, float region, float heavy) {
	float g = 1.0 + 0.2 * heavy;
	if (part < 0.5) {
		if (v.y < 1.5) {
			// Squared by hand: pow() of the negative base below the belly is undefined (lavapipe: NaN holes).
			float bz = (v.y - 1.12) / 0.14;
			float belly = max(heavy, 0.0) * 0.08 * exp(-bz * bz) * smoothstep(0.0, -0.08, v.z);
			v.x *= g;
			v.z = v.z * (1.0 + 0.12 * heavy) - belly;
		}
	} else if (part < 2.5) {
		float sd = part < 1.5 ? -1.0 : 1.0;
		if (region < 3.5) {
			float ax = sd * 0.1;
			v.x = ax + (v.x - ax) * g;
			v.z *= g;
		}
		v.x += sd * 0.015 * max(heavy, 0.0);
	} else {
		float sd = part < 3.5 ? -1.0 : 1.0;
		float ax = sd * 0.235;
		v.x = ax + (v.x - ax) * (1.0 + 0.15 * heavy);
		v.z *= 1.0 + 0.15 * heavy;
		v.x += sd * 0.04 * heavy;
	}
	return v;
}
float build_of(float seed) { float h = hs(seed, 3.1) * 2.0 - 1.0; return h * abs(h); }
// Hair shell (region 6): bald -> tucked inside the skull, otherwise some volume per head; long
// hair drops the back of the ragged lower edge to the collar.
vec3 hair_shape(vec3 v, float region, float along, float style, float seed) {
	if (region > 5.5) {
		vec3 c = vec3(0.0, 1.71, 0.0);
		if (style > 1.5) {
			v = c + (v - c) * 0.68; // bald: well inside the skull (0.8 poked through at the crown)
		} else {
			// Messy strands: each shell vertex pushed out by its own small amount per head; the
			// volume stays close to the skull (thick shells read as a helmet / bucket).
			float tuft = h1(dot(v, vec3(113.1, 71.7, 37.3)) + seed * 97.0) - 0.35;
			v = c + (v - c) * vec3(1.0 + 0.04 * hs(seed, 5.9), 1.0 + 0.05 * hs(seed, 6.9), 1.0 + 0.035 * hs(seed, 5.9));
			v += normalize(v - c) * tuft * 0.016;
			v.y -= style * step(along, 0.25) * 0.12 * smoothstep(-0.03, 0.07, v.z);
		}
	}
	return v;
}
)";

const char *G_VARY = R"(
varying vec3 v_rest;
varying vec2 v_reg;
varying flat vec3 v_top;
varying flat vec3 v_bot;
varying flat vec3 v_skin;
varying flat vec3 v_hair;
varying flat vec3 v_shoe;
varying flat vec4 v_a;
varying flat vec4 v_b;
)";

// Fragment body shared by walkers and bodies; needs a float `living` in scope.
const char *G_FRAG = R"(
	float reg = v_reg.x;
	float along = v_reg.y;
	vec3 p = v_rest;
	float sd = v_b.w;
#ifdef FAR
	// Far LOD (~25 px tall): no per-pixel noise, flat grime / blood terms only.
	float n1 = 0.5;
	float n2 = 0.5;
#else
	float n1 = vn(p * 8.0 + sd * 37.0);
	float n2 = vn(p * 21.0 + sd * 13.0);
#endif
	vec3 col = v_skin;
	float cloth = 1.0;
	if (reg < 0.5) {
		cloth = 0.0;
	} else if (reg < 1.5) {
		col = p.y < v_a.z + (n2 - 0.5) * 0.02 ? v_bot : v_top;
	} else if (reg < 2.5) {
		if (along > v_a.x + (n2 - 0.5) * 0.08 * (1.0 - living)) {
			cloth = 0.0;
		} else {
			col = v_top;
		}
	} else if (reg < 3.5) {
		if (along > v_a.y) {
			cloth = 0.0;
		} else {
			col = v_bot;
		}
	} else if (reg < 4.5) {
		col = v_shoe;
		cloth = 0.5;
	} else if (reg < 5.5) {
		cloth = 0.0;
		float back = smoothstep(-0.04, 0.05, p.z);
		float line = mix(v_a.w, mix(1.665, 1.55, step(0.5, v_b.x)), back);
		float hair = step(line, p.y + (n2 - 0.5) * 0.016) * step(v_b.x, 1.5);
		col = mix(col, v_hair * (0.8 + 0.4 * n2), hair);
		// Bare scalp (bald heads, the crown above a receding line): dirty, blotchy skin, a shade
		// darker than the face, so a bald crown lit from above never reads as a pale patch.
		col *= 1.0 - (1.0 - hair) * smoothstep(1.73, 1.8, p.y) * (0.2 + 0.2 * n1);
		float face = smoothstep(-0.045, -0.075, p.z) * (1.0 - hair);
		vec2 e = vec2(abs(p.x) - 0.032, (p.y - 1.7) * 1.4);
		col *= 1.0 - face * smoothstep(0.026, 0.01, length(e)) * mix(0.8, 0.45, living);
		float mouth = face * smoothstep(0.03, 0.012, length(vec2(p.x, (p.y - 1.615) * 2.4)));
		col = mix(col, mix(vec3(0.03, 0.005, 0.004), col * 0.55, living), mouth * mix(0.9, 0.5, living));
	} else {
		// Hair shell: strands across the skull, darker at the roots.
		cloth = 0.0;
		col = v_hair * (0.35 + 1.1 * n2 * n1) * mix(0.7, 1.0, along);
	}
	col *= mix(0.84 + 0.3 * n1, 0.9 + 0.2 * n1, 1.0 - cloth);
	float blood = 0.0;
	{
		// Fade the cloth towards a muddy grey (the dead: months of sun and rain; survivors a little).
		float l = dot(col, vec3(0.3, 0.59, 0.11));
		col = mix(col, vec3(l) * vec3(1.06, 0.98, 0.84), mix(0.22, 0.1, living) * cloth);
		// Grime: mud from the shoes up to the thighs, dirty knees, dark sweat / dirt patches.
		float mud = smoothstep(0.8, 0.08, p.y + (n1 - 0.5) * 0.3);
		float knee = step(2.5, reg) * step(reg, 3.5) * smoothstep(0.1, 0.03, abs(p.y - 0.5 + (n2 - 0.5) * 0.06)) * smoothstep(0.0, -0.035, p.z);
#ifdef FAR
		float patchy = 0.0;
#else
		float patchy = smoothstep(0.58, 0.8, n1 * 0.7 + n2 * 0.45);
#endif
		float dirt = clamp(mud * 0.95 + knee * 0.75 + patchy * 0.55, 0.0, 1.0) * mix(1.0, 0.35, living);
		col = mix(col, col * vec3(0.4, 0.34, 0.26), dirt * mix(0.35, 1.0, cloth));
	}
	if (living < 0.5) {
		float bl = v_b.y;
		float front = smoothstep(0.0, -0.05, p.z);
		float upper = step(1.0, p.y) * (step(reg, 1.5) + step(4.5, reg) * step(reg, 5.5));
#ifdef FAR
		// One soft bib of blood under the mouth.
		blood = upper * front * smoothstep(0.1, 0.04, abs(p.x)) * smoothstep(1.2, 1.45, p.y) * smoothstep(1.66, 1.6, p.y) * step(0.3, bl) * 0.8;
#else
		// Torn cloth showing skin.
		float tear = cloth * smoothstep(0.92 - 0.2 * v_b.z, 1.0 - 0.2 * v_b.z, n2 * (0.55 + 0.6 * n1));
		col = mix(col, v_skin * 0.6, tear);
		// Drip streaks from the mouth over the chin down the chest: narrow at the chin, fanning out,
		// each streak running its own length (stretched noise), soft-edged.
		float st = vn(vec3(p.x * 44.0, p.y * 2.4, sd * 50.0 + p.z * 3.0));
		float below = 1.63 - p.y;
		float width = 0.03 + max(below, 0.0) * (0.2 + 0.25 * bl);
		float len = 0.1 + 0.42 * bl;
		float drip = upper * front * smoothstep(width, width * 0.45, abs(p.x)) * smoothstep(-0.02, 0.02, below)
				* smoothstep(len, len * 0.35, below + (0.55 - st) * 0.35) * smoothstep(0.32, 0.55, st + 0.12 * (1.0 - below));
		// Hands and forearms up to the sleeve ends, the cuff soaked.
		float lim = (reg > 1.5 && reg < 2.5) || (reg < 0.5 && p.y < 1.0) ? along : 0.0;
		float hands = smoothstep(0.78, 0.97, lim + (n2 - 0.5) * 0.3 + (st - 0.5) * 0.2) * step(0.25, bl);
		// Soaked patches on the clothes: soft edges, running down (stretched streak noise).
		float soak = smoothstep(0.74 - 0.14 * bl, 0.86 - 0.14 * bl, n1 * 0.75 + st * 0.45 - (n2 - 0.5) * 0.2) * cloth;
		blood = clamp(max(max(drip, hands), soak) * smoothstep(0.08, 0.2, bl), 0.0, 1.0);
#endif
		// Dark wet red-brown, drying darker at the edges; never black.
		vec3 bc = mix(vec3(0.085, 0.012, 0.008), vec3(0.045, 0.014, 0.009), clamp(n2 * 1.4 - 0.2, 0.0, 1.0));
		col = mix(col, bc, blood * 0.92);
	}
	ALBEDO = col;
	ROUGHNESS = mix(mix(0.92, mix(0.78, 0.6, living), 1.0 - cloth), 0.3, blood); // dead skin: dry, no shiny scalp
	SPECULAR = mix(0.4, 0.6, blood);
	// Low, albedo-tinted rim: a strong white rim lifted every top towards white from above.
	RIM = 0.22;
	RIM_TINT = 0.7;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	// The Compatibility renderer lights the scene darker (no SDFGI / SSAO balance): the dirty
	// palette went near-black there, so lift it and keep the old rim.
	ALBEDO *= mix(1.4, 2.4, cloth);
	RIM = 0.5;
	RIM_TINT = 0.4;
#endif
)";

// Walker / survivor. INSTANCE_CUSTOM = (walk phase rad, attacking 0/1, seed 0..1, jog 0..1);
// survivors at an MG: custom.y = -grip height, custom.w = grip distance ahead (arms reach the
// spade grips with a two-bone IK and the back leans in).
const char *WALKER_VERTEX = R"(
shader_type spatial;
render_mode cull_back, specular_schlick_ggx;
uniform float night = 0.0;
uniform vec3 night_tint : source_color = vec3(0.56, 0.63, 0.72);
// 1 = survivor: straight back, arms swinging, living skin, clean clothes.
uniform float upright = 0.0;
// Gunner thermal view (DPWorld::set_thermal): 1 = bodies glow hot white.
global uniform float dp_thermal;
)";

const char *WALKER_MAIN = R"(
void vertex() {
	float phase = INSTANCE_CUSTOM.x;
	float attack = INSTANCE_CUSTOM.y;
	float seed = INSTANCE_CUSTOM.z;
	float jog = INSTANCE_CUSTOM.w;
	float gun = upright * step(attack, -0.25);
	vec2 grip = vec2(-attack, jog);
	attack = max(attack, 0.0);
	jog *= 1.0 - gun;
	float zb = 1.0 - upright;
	float part = UV.x;
	float w = UV.y;
	v_rest = VERTEX;
	v_reg = UV2;
	vec3 o_top, o_bot, o_skin, o_hair, o_shoe;
	vec4 o_a, o_b;
	outfit(seed, COLOR, upright, o_top, o_bot, o_skin, o_hair, o_shoe, o_a, o_b);
	v_top = o_top;
	v_bot = o_bot;
	v_skin = o_skin;
	v_hair = o_hair;
	v_shoe = o_shoe;
	v_a = o_a;
	v_b = o_b;
	float heavy = build_of(seed);
	vec3 v = hair_shape(shape(VERTEX, part, UV2.x, heavy), UV2.x, UV2.y, o_b.x, seed);
	vec3 v0 = v;
	vec3 n = NORMAL;
	float st = sin(phase);
	float limp = zb * step(0.45, hs(seed, 6.3));
	float drag_side = hs(seed, 5.7) < 0.5 ? -1.0 : 1.0;
	float amp = mix(mix(0.30, 0.38, upright), 0.62, jog) * (1.0 - 0.75 * attack);
	if (part > 0.5 && part < 2.5) {
		// Leg: knee bends in the swing, the thigh swings about the hip. A dragging leg barely
		// lifts, stays stiff and turns its toes out.
		float side = part < 1.5 ? -1.0 : 1.0;
		float lp = phase + (side < 0.0 ? 0.0 : PI);
		float drag = limp * step(0.0, side * drag_side);
		float a = amp * mix(1.0, 0.4, drag) * sin(lp);
		float knee = mix(0.06, 0.14, zb) + mix(mix(0.45, 0.55, upright), 1.25, jog) * max(0.0, cos(lp - 0.5)) * mix(1.0, 0.15, drag) * (1.0 - attack);
		knee += attack * 0.25;
		float ax = side * (0.1 + 0.015 * max(heavy, 0.0));
		rotp(v, n, vec3(ax, 0.5, 0.0), rot_x(-knee * w));
		rotp(v, n, vec3(ax, 0.95, 0.0), rot_z(side * (0.03 + drag * 0.06)) * rot_y(-side * drag * 0.4) * rot_x(a));
	} else if (part > 2.5) {
		// Arms: the dead reach, dangle or carry one arm limp (per walker); claw when attacking,
		// flail when jogging. Survivors swing them against the stride.
		float side = part < 3.5 ? -1.0 : 1.0;
		float ap = phase + (side < 0.0 ? PI : 0.0);
		float r = hs(seed, 8.9);
		float reach = r < 0.3 ? 1.0 : (r < 0.72 ? 0.0 : step(0.0, side * (hs(seed, 4.4) - 0.5)) * 0.7);
		reach *= zb;
		float sh = mix(0.08 + 0.13 * sin(ap - 0.7), 1.22 + 0.06 * sin(ap * 2.0 + side), reach);
		float el = mix(0.16 + 0.08 * sin(ap), 0.28, reach);
		float cl = TIME * 7.0 + side * 1.9 + seed * 9.0;
		sh = mix(sh, 1.45 + 0.35 * sin(cl), attack);
		el = mix(el, 0.4 + 0.35 * sin(cl + 1.2), attack);
		sh = mix(sh, 0.5 + 0.6 * sin(ap), jog * zb);
		el = mix(el, 1.0, jog * zb);
		sh = mix(sh, 0.34 * sin(ap), upright);
		el = mix(el, 0.22 + 0.2 * max(0.0, sin(ap)), upright);
		float ab = 0.07 + zb * 0.1 * (1.0 - reach) * (1.0 - attack);
		vec3 S = vec3(side * (0.235 + 0.04 * heavy), 1.45, 0.0);
		// The top of the upper arm is skinned to the shoulder: the deltoid rings follow the swing
		// only partly, so the arm root stays inside the trunk's shoulder in every pose.
		float ws = mix(0.35, 1.0, smoothstep(0.0, 0.28, UV2.y));
		rotp(v, n, vec3(S.x, 1.165, 0.0), rot_x(el * w));
		rotp(v, n, S, rot_z(side * ab * ws) * rot_x(sh * ws));
	} else if (w > 0.0) {
		// Head lolls to one side and hangs forward (the dead), pushes forward when attacking.
		float tilt = zb * ((hs(seed, 9.2) - 0.5) * 0.8 + 0.07 * sin(phase));
		float droop = zb * (0.08 + 0.32 * hs(seed, 2.7)) - attack * 0.3;
		rotp(v, n, vec3(0.0, 1.52, 0.0), rot_z(tilt * w) * rot_x(-droop * w) * rot_y(zb * (hs(seed, 1.1) - 0.5) * 0.6 * w));
	}
	if (part < 0.5 || part > 2.5) {
		// Spine: hunch forward (the dead, more when attacking or jogging), lopsided roll,
		// lurch onto the stance leg, shoulder twist against the hips.
		float hunch = zb * (0.1 + 0.28 * hs(seed, 1.7)) + attack * 0.2 + jog * 0.22 + upright * 0.03 + gun * 0.13;
		float above = part > 2.5 ? 1.0 : clamp((VERTEX.y - 0.93) / 0.5, 0.0, 1.0);
		float roll = (st * mix(0.03, 0.06 + 0.06 * limp, zb) + zb * (hs(seed, 7.7) - 0.5) * 0.22) * above;
		float twist = st * 0.1 * above * (1.0 - gun);
		rotp(v, n, vec3(0.0, 0.93, 0.0), rot_z(roll) * rot_x(-hunch * above) * rot_y(twist));
	}
	if (gun > 0.5 && part > 2.5) {
		// Upper arm S0-E0 and forearm + hand E0-F0 of the rest pose re-aimed from the leaning
		// shoulder S through the elbow to the grip (two-bone IK), blended over the elbow ring.
		float side = part < 3.5 ? -1.0 : 1.0;
		vec3 S0 = vec3(side * (0.235 + 0.04 * heavy), 1.45, 0.0);
		vec3 E0 = vec3(S0.x, 1.165, 0.0);
		vec3 F0 = vec3(S0.x, 0.84, 0.0);
		float l1 = length(E0 - S0);
		float l2 = length(F0 - E0);
		vec3 P = vec3(0.0, 0.93, 0.0);
		vec3 S = P + rot_x(-0.16) * (S0 - P);
		vec3 T = vec3(side * 0.075, grip.x, -grip.y);
		float dist = clamp(length(T - S), 0.1, l1 + l2 - 0.002);
		vec3 dn = normalize(T - S);
		float ea = (l1 * l1 - l2 * l2 + dist * dist) / (2.0 * dist);
		float eh = sqrt(max(l1 * l1 - ea * ea, 0.0));
		vec3 pole = vec3(side * 0.35, -0.2, 1.0);
		pole = normalize(pole - dn * dot(pole, dn));
		vec3 elb = S + dn * ea + pole * eh;
		vec3 F = S + dn * dist;
		vec3 A = vec3(0.0, -1.0, 0.0);
		vec3 B1 = normalize(elb - S);
		vec3 B2 = normalize(F - elb);
		vec3 k1 = cross(A, B1);
		float c1 = dot(A, B1);
		vec3 k2 = cross(A, B2);
		float c2 = dot(A, B2);
		vec3 r1 = v0 - S0;
		vec3 r2 = v0 - E0;
		vec3 u = S + r1 * c1 + cross(k1, r1) + k1 * dot(k1, r1) / (1.0 + c1);
		vec3 f = elb + r2 * c2 + cross(k2, r2) + k2 * dot(k2, r2) / (1.0 + c2);
		v = mix(u, f, w);
		vec3 nu = NORMAL * c1 + cross(k1, NORMAL) + k1 * dot(k1, NORMAL) / (1.0 + c1);
		vec3 nf = NORMAL * c2 + cross(k2, NORMAL) + k2 * dot(k2, NORMAL) / (1.0 + c2);
		n = mix(nu, nf, w);
	}
	// Keep the stance foot on the ground (hip drops as the legs open), jog bounce.
	v.y += -0.93 * (1.0 - cos(amp * abs(st))) + jog * 0.05 * abs(cos(phase));
	v *= mix(0.94 + 0.12 * hs(seed, 4.9), 1.0, gun);
	VERTEX = v;
	NORMAL = normalize(n);
}

void fragment() {
	float living = upright;
)";

// Walker animated from the bone animation texture (WalkerAnim, docs/ARCHITECTURE.md "Walker animation
// (VAT)"). Each vertex follows two of the 16 bones (same rule as tools/blender/walker_anim.py
// vertex_bones), each bone pose = quaternion + translation applied to the rest position. Clips:
// walk (variant a or b per walker, mirrored for half of them), jog, attack and idle, blended per
// instance; the outfit, body shape, hair, fragment and thermal parts are the procedural walker's.
const char *VAT_HEAD = R"(
uniform sampler2D anim_tex : filter_nearest, repeat_disable;
vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
// Adds clip (first row r0, nf frames) at loop time u (0..1), weight k, for bones ba and bb.
void clip_add(float r0, float nf, float u, int ba, int bb, float k, inout vec4 qa, inout vec3 ta, inout vec4 qb, inout vec3 tb) {
	float f = fract(u) * nf;
	float f0 = floor(f);
	int y0 = int(r0 + mod(f0, nf));
#ifdef FAR
	// ~30 px tall: the nearest frame, half the fetches.
	qa += k * texelFetch(anim_tex, ivec2(ba * 2, y0), 0);
	ta += k * texelFetch(anim_tex, ivec2(ba * 2 + 1, y0), 0).xyz;
	qb += k * texelFetch(anim_tex, ivec2(bb * 2, y0), 0);
	tb += k * texelFetch(anim_tex, ivec2(bb * 2 + 1, y0), 0).xyz;
#else
	float a = f - f0;
	int y1 = int(r0 + mod(f0 + 1.0, nf));
	qa += k * mix(texelFetch(anim_tex, ivec2(ba * 2, y0), 0), texelFetch(anim_tex, ivec2(ba * 2, y1), 0), a);
	ta += k * mix(texelFetch(anim_tex, ivec2(ba * 2 + 1, y0), 0).xyz, texelFetch(anim_tex, ivec2(ba * 2 + 1, y1), 0).xyz, a);
	qb += k * mix(texelFetch(anim_tex, ivec2(bb * 2, y0), 0), texelFetch(anim_tex, ivec2(bb * 2, y1), 0), a);
	tb += k * mix(texelFetch(anim_tex, ivec2(bb * 2 + 1, y0), 0).xyz, texelFetch(anim_tex, ivec2(bb * 2 + 1, y1), 0).xyz, a);
#endif
}
)";

const char *G_SKIN16 = R"(
// Walker-mesh skinning rule shared by the clip shaders of the dead, the survivors and the bodies
// (= tools/blender/walker_anim.py vertex_bones): bone pair (ba, bb) and the weight of bb from the
// part (ps, after mirroring), region, child weight, rest height and position along the arm.
// Bones: pelvis 0, spine 1, chest 2, head 3, thigh / shin / foot L 4-6 R 7-9, upper arm / forearm /
// hand L 10-12 R 13-15.
void bone_pair16(float ps, float reg, float w, float y, float along, out int ba, out int bb, out float wb) {
	if (ps < 0.5) {
		if (abs(reg - 1.0) < 0.5) {
			if (y < 1.15) {
				ba = 0; bb = 1; wb = clamp((y - 0.95) / 0.2, 0.0, 1.0);
			} else {
				ba = 1; bb = 2; wb = clamp((y - 1.15) / 0.23, 0.0, 1.0);
			}
		} else {
			ba = 2; bb = 3; wb = clamp(w / 0.7, 0.0, 1.0);
		}
	} else if (ps < 2.5) {
		int o = ps < 1.5 ? 4 : 7;
		if (reg > 3.5 && reg < 4.5) {
			ba = o + 2; bb = o + 2; wb = 0.0;
		} else {
			ba = o; bb = o + 1; wb = w;
		}
	} else {
		int o = ps < 3.5 ? 10 : 13;
		if (reg < 0.5) {
			ba = o + 2; bb = o + 2; wb = 0.0;
		} else if (w > 0.0) {
			ba = o; bb = o + 1; wb = w;
		} else {
			ba = 2; bb = o; wb = mix(0.35, 1.0, smoothstep(0.0, 0.28, along));
		}
	}
}
)";

const char *WALKER_MAIN_VAT = R"(
void vertex() {
	float gait = INSTANCE_CUSTOM.x;
	float attack = clamp(INSTANCE_CUSTOM.y, 0.0, 1.0);
	float seed = INSTANCE_CUSTOM.z;
	float jog = clamp(INSTANCE_CUSTOM.w, 0.0, 1.0);
	float idle = clamp(-INSTANCE_CUSTOM.w, 0.0, 1.0);
	float part = UV.x;
	float w = UV.y;
	v_rest = VERTEX;
	v_reg = UV2;
	vec3 o_top, o_bot, o_skin, o_hair, o_shoe;
	vec4 o_a, o_b;
	outfit(seed, COLOR, 0.0, o_top, o_bot, o_skin, o_hair, o_shoe, o_a, o_b);
	v_top = o_top;
	v_bot = o_bot;
	v_skin = o_skin;
	v_hair = o_hair;
	v_shoe = o_shoe;
	v_a = o_a;
	v_b = o_b;
	float heavy = build_of(seed);
	vec3 v = hair_shape(shape(VERTEX, part, UV2.x, heavy), UV2.x, UV2.y, o_b.x, seed);
	vec3 n = NORMAL;
	// Heavy builds set the limbs further out: skin about the rest joints, put the offset back after.
	float side = (part > 0.5 && part < 1.5) || (part > 2.5 && part < 3.5) ? -1.0 : 1.0;
	vec3 shift = vec3(part > 2.5 ? side * 0.04 * heavy : (part > 0.5 ? side * 0.015 * max(heavy, 0.0) : 0.0), 0.0, 0.0);
	v -= shift;
	// Half the walkers play the clips mirrored (the other leg drags, the other arm reaches).
	float mir = step(0.5, hs(seed, 5.7));
	float sx = 1.0 - 2.0 * mir;
	v.x *= sx;
	n.x *= sx;
	float ps = part;
	if (mir > 0.5 && part > 0.5) {
		ps = part + (mod(floor(part + 0.5), 2.0) > 0.5 ? 1.0 : -1.0);
	}
	int ba;
	int bb;
	float wb;
	bone_pair16(ps, UV2.x, w, VERTEX.y, UV2.y, ba, bb, wb);
	// Clip weights and loop times. Walk and jog share the gait phase (one loop = CYCLES gait cycles);
	// attack and idle run on the clock, each walker at its own offset and pace.
	float k_att = attack;
	float k_idle = idle * (1.0 - attack);
	float k_move = 1.0 - k_att - k_idle;
	float k_jog = k_move * jog;
	float k_walk = k_move - k_jog;
	float u_gait = gait / (TAU * WALK_CYCLES);
	bool reacher = hs(seed, 8.9) < 0.38;
	vec4 qa = vec4(0.0);
	vec4 qb = vec4(0.0);
	vec3 ta = vec3(0.0);
	vec3 tb = vec3(0.0);
	if (k_walk > 0.001) {
		clip_add(reacher ? CLIP_WALK_B : CLIP_WALK_A, reacher ? N_WALK_B : N_WALK_A, u_gait, ba, bb, k_walk, qa, ta, qb, tb);
	}
	if (k_jog > 0.001) {
		clip_add(CLIP_JOG, N_JOG, gait / (TAU * JOG_CYCLES), ba, bb, k_jog, qa, ta, qb, tb);
	}
	if (k_att > 0.001) {
		clip_add(CLIP_ATTACK, N_ATTACK, TIME * (0.85 + 0.3 * hs(seed, 2.2)) / ATTACK_SEC + seed * 7.0, ba, bb, k_att, qa, ta, qb, tb);
	}
	if (k_idle > 0.001) {
		clip_add(CLIP_IDLE, N_IDLE, TIME * (0.8 + 0.4 * hs(seed, 3.9)) / IDLE_SEC + seed * 13.0, ba, bb, k_idle, qa, ta, qb, tb);
	}
	qa = normalize(qa);
	qb = normalize(qb);
	// Head: its own resting tilt / turn per walker on top of the clip (about the neck).
	vec3 vh = v;
	vec3 nh = n;
	if (bb == 3) {
		mat3 e = rot_z((hs(seed, 9.2) - 0.5) * 0.5) * rot_y((hs(seed, 1.1) - 0.5) * 0.6) * rot_x(-(hs(seed, 2.7) - 0.5) * 0.3);
		vec3 P = vec3(0.0, 1.52, 0.0);
		vh = P + e * (v - P);
		nh = e * n;
	}
	v = mix(qrot(qa, v) + ta, qrot(qb, vh) + tb, wb);
	n = mix(qrot(qa, n), qrot(qb, nh), wb);
	v.x *= sx;
	n.x *= sx;
	v += shift;
	// Per walker: more or less hunched, a lopsided roll of the upper body (about the hips).
	if (part < 0.5 || part > 2.5) {
		float above = part > 2.5 ? 1.0 : clamp((VERTEX.y - 0.93) / 0.5, 0.0, 1.0);
		float hunch = (hs(seed, 1.7) - 0.5) * 0.2 * above;
		float roll = (hs(seed, 7.7) - 0.5) * 0.16 * above;
		rotp(v, n, vec3(0.0, 0.93, 0.0), rot_z(roll) * rot_x(-hunch));
	}
	v *= 0.94 + 0.12 * hs(seed, 4.9);
	VERTEX = v;
	NORMAL = normalize(n);
}

void fragment() {
	float living = upright;
)";

const char *WALKER_END = R"(
	// Night: moonlight is seen desaturated and a little cool, but the outfits must keep their value
	// differences (a horde of identical black shapes read as a blob). Pull the colours partly
	// towards their grey, lift the dark palette, compress only the lightest tops; a cool fill on the
	// albedo keeps the shadow side varied, a faint fresnel edge separates walkers from the ground.
	// Searchlights, lamps and fire then light the lifted albedo properly.
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0);
	float lum = dot(ALBEDO, vec3(0.3, 0.59, 0.11));
	vec3 moon = mix(ALBEDO, vec3(lum) * vec3(0.93, 0.98, 1.06), mix(0.4, 0.25, upright) * (1.0 - 0.6 * blood));
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	moon *= 0.8 / (1.0 + 1.5 * lum);
#else
	moon *= mix(1.35, 1.15, upright) / (1.0 + 1.5 * lum);
#endif
	ALBEDO = mix(ALBEDO, moon, night);
	EMISSION = night * (night_tint * 0.04 * fres * (1.0 - 0.6 * upright) + ALBEDO * night_tint * 0.14);
	// Thermal: hot white, a little cooler at the silhouette edge (the post shader goes monochrome).
	ALBEDO = mix(ALBEDO, vec3(0.8), dp_thermal);
	EMISSION = mix(EMISSION, vec3(THERMAL_HOT * (1.0 - 0.35 * fres)), dp_thermal);
}
)";

// Fallen walker. INSTANCE_CUSTOM = (pose 0..1, sink 0..1, seed 0..1, face down 0/1): only 0..1
// values (half floats in the Compatibility renderer). Same outfit as the walker it was.
const char *BODY_HEAD = R"(
shader_type spatial;
render_mode cull_back, specular_schlick_ggx;
uniform float night = 0.0;
uniform vec3 night_tint : source_color = vec3(0.56, 0.63, 0.72);
varying float v_sink;
)";

const char *BODY_MAIN = R"(
void vertex() {
	float pose = INSTANCE_CUSTOM.x;
	float sink = INSTANCE_CUSTOM.y;
	float seed = INSTANCE_CUSTOM.z;
	float down = INSTANCE_CUSTOM.w;
	float h1 = fract(pose * 7.31 + 0.13), h2 = fract(pose * 13.7 + 0.71);
	float h3 = fract(pose * 29.3 + 0.37), h4 = fract(pose * 51.9 + 0.53);
	float part = UV.x;
	float w = UV.y;
	v_rest = VERTEX;
	v_reg = UV2;
	v_sink = sink;
	vec3 o_top, o_bot, o_skin, o_hair, o_shoe;
	vec4 o_a, o_b;
	outfit(seed, COLOR, 0.0, o_top, o_bot, o_skin, o_hair, o_shoe, o_a, o_b);
	v_top = o_top;
	v_bot = o_bot;
	v_skin = o_skin;
	v_hair = o_hair;
	v_shoe = o_shoe;
	v_a = o_a;
	v_b = o_b;
	v_b.y = max(o_b.y, 0.55);
	float heavy = build_of(seed);
	vec3 v = hair_shape(shape(VERTEX, part, UV2.x, heavy), UV2.x, UV2.y, o_b.x, seed);
	vec3 n = NORMAL;
	if (part > 0.5 && part < 2.5) {
		// Legs splayed in the body plane; face up: a knee raised, face down: shins lifted a little.
		float side = part < 1.5 ? -1.0 : 1.0;
		float ha = side < 0.0 ? h1 : h2;
		float hb = side < 0.0 ? h3 : h4;
		float thigh = (1.0 - down) * step(0.6, hb) * hb * 0.7;
		float knee = mix(thigh * 1.8, hb * 0.6, down);
		float ax = side * (0.1 + 0.015 * max(heavy, 0.0));
		rotp(v, n, vec3(ax, 0.5, 0.0), rot_x(-knee * w));
		rotp(v, n, vec3(ax, 0.95, 0.0), rot_z(side * mix(0.04, 0.42, ha)) * rot_x(thigh));
	} else if (part > 2.5) {
		// Arms flat in the body plane: along the side up to above the head, elbows bent.
		float side = part < 3.5 ? -1.0 : 1.0;
		float t = side < 0.0 ? h2 : h4;
		vec3 S = vec3(side * (0.235 + 0.04 * heavy), 1.45, 0.0);
		rotp(v, n, vec3(S.x, 1.165, 0.0), rot_z((h1 - 0.5) * 2.2 * w));
		rotp(v, n, S, rot_z(side * mix(0.15, 2.9, t)));
	} else if (w > 0.0) {
		rotp(v, n, vec3(0.0, 1.52, 0.0), rot_y((h1 - 0.5) * 2.4 * w) * rot_z((h3 - 0.5) * 0.6 * w));
	}
	if (part < 0.5 || part > 2.5) {
		float above = part > 2.5 ? 1.0 : clamp((VERTEX.y - 0.93) / 0.5, 0.0, 1.0);
		rotp(v, n, vec3(0.0, 0.93, 0.0), rot_z((h3 - 0.5) * 0.35 * above));
	}
	VERTEX = v;
	NORMAL = normalize(n);
}

void fragment() {
	float living = 0.0;
)";

const char *BODY_END = R"(
	float lum = dot(ALBEDO, vec3(0.3, 0.59, 0.11));
	vec3 moon = mix(ALBEDO, vec3(lum) * vec3(0.93, 0.98, 1.06), 0.4 * (1.0 - 0.6 * blood));
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	moon *= 0.8 / (1.0 + 1.5 * lum);
#else
	moon *= 1.25 / (1.0 + 1.5 * lum);
#endif
	ALBEDO = mix(ALBEDO, moon, night) * (0.85 - 0.35 * v_sink);
	EMISSION = night * (night_tint * 0.025 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0) + ALBEDO * night_tint * 0.12);
}
)";

// Survivor / body clip shaders (HumanClips, docs/ARCHITECTURE.md "Survivor and body animation (VAT)"):
// texture rows addressed absolutely (TEX_H rows), each bone pose blended between a row and the next.
const char *HUMAN_VAT_HEAD = R"(
uniform sampler2D anim_tex : filter_nearest, repeat_disable;
vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
// Texel tx at row position x (rows floor(x) and the next, blended by the fraction).
vec4 tex_at(int tx, float x) {
	float r0 = floor(x);
	int y0 = clamp(int(r0), 0, TEX_H - 1);
	int y1 = min(y0 + 1, TEX_H - 1);
	return mix(texelFetch(anim_tex, ivec2(tx, y0), 0), texelFetch(anim_tex, ivec2(tx, y1), 0), x - r0);
}
// Bone b's pose at rows xa and xb blended (kb = weight of xb).
void bone_pose(int b, float xa, float xb, float kb, out vec4 q, out vec3 t) {
	q = tex_at(b * 2, xa);
	t = tex_at(b * 2 + 1, xa).xyz;
	if (kb > 0.0005) {
		q = mix(q, tex_at(b * 2, xb), kb);
		t = mix(t, tex_at(b * 2 + 1, xb).xyz, kb);
	}
	q = q * inversesqrt(max(dot(q, q), 1e-8)); // normalize, safe for a zero quaternion
}
// Skins the (already shaped) rest vertex v / normal n with the clip pose; mirrored clips for
// mir = 1 (the other side leads). Heavy builds set the limbs further out: skinned about the rest
// joints, the offset put back after. head_e: an extra rotation of the head about the neck.
// part / reg / w / y / along: UV.x, UV2.x, UV.y, rest VERTEX.y, UV2.y.
void human_skin(inout vec3 v, inout vec3 n, float part, float reg, float w, float y, float along, float xa, float xb, float kb, float heavy, float mir, mat3 head_e) {
	float side = (part > 0.5 && part < 1.5) || (part > 2.5 && part < 3.5) ? -1.0 : 1.0;
	vec3 shift = vec3(part > 2.5 ? side * 0.04 * heavy : (part > 0.5 ? side * 0.015 * max(heavy, 0.0) : 0.0), 0.0, 0.0);
	v -= shift;
	float sx = 1.0 - 2.0 * mir;
	v.x *= sx;
	n.x *= sx;
	float ps = part;
	if (mir > 0.5 && part > 0.5) {
		ps = part + (mod(floor(part + 0.5), 2.0) > 0.5 ? 1.0 : -1.0);
	}
	int ba;
	int bb;
	float wb;
	bone_pair16(ps, reg, w, y, along, ba, bb, wb);
	vec4 qa;
	vec3 ta;
	bone_pose(ba, xa, xb, kb, qa, ta);
	vec4 qb = qa;
	vec3 tb = ta;
	if (bb != ba) {
		bone_pose(bb, xa, xb, kb, qb, tb);
	}
	vec3 vh = v;
	vec3 nh = n;
	if (bb == 3) {
		vec3 P = vec3(0.0, 1.52, 0.0);
		vh = P + head_e * (v - P);
		nh = head_e * n;
	}
	v = mix(qrot(qa, v) + ta, qrot(qb, vh) + tb, wb);
	n = mix(qrot(qa, n), qrot(qb, nh), wb);
	v.x *= sx;
	n.x *= sx;
	v += shift;
}
)";

// Living survivor from the clips: the walker mesh, outfit, body shape and hair of the procedural
// survivor (living = upright = 1), posed by the clip rows the CPU picks (DPWorld::update_survivors).
const char *SURVIVOR_MAIN_VAT = R"(
void vertex() {
	float xa = INSTANCE_CUSTOM.x;
	float xb = INSTANCE_CUSTOM.y;
	float kb = clamp(INSTANCE_CUSTOM.z, 0.0, 1.0);
	float seed = INSTANCE_CUSTOM.w;
	v_rest = VERTEX;
	v_reg = UV2;
	vec3 o_top, o_bot, o_skin, o_hair, o_shoe;
	vec4 o_a, o_b;
	outfit(seed, COLOR, 1.0, o_top, o_bot, o_skin, o_hair, o_shoe, o_a, o_b);
	v_top = o_top;
	v_bot = o_bot;
	v_skin = o_skin;
	v_hair = o_hair;
	v_shoe = o_shoe;
	v_a = o_a;
	v_b = o_b;
	float heavy = build_of(seed);
	vec3 v = hair_shape(shape(VERTEX, UV.x, UV2.x, heavy), UV2.x, UV2.y, o_b.x, seed);
	vec3 n = NORMAL;
	// Half the survivors play the clips mirrored; a slight resting head turn of their own.
	float mir = step(0.5, hs(seed, 5.7));
	mat3 e = rot_y((hs(seed, 1.1) - 0.5) * 0.3) * rot_z((hs(seed, 9.2) - 0.5) * 0.12);
	human_skin(v, n, UV.x, UV2.x, UV.y, VERTEX.y, UV2.y, xa, xb, kb, heavy, mir, e);
	v *= 0.94 + 0.12 * hs(seed, 4.9);
	VERTEX = v;
	NORMAL = normalize(n);
}

void fragment() {
	float living = upright;
)";

// Fallen walker from the fall clips: stands where it fell (instance transform), the clip lays it
// down and holds the lying pose (the last row) until it sinks. Same outfit, size and mirroring as
// the walker it was, so the swap from the walker to the body is not seen.
const char *BODY_MAIN_VAT = R"(
void vertex() {
	float u = clamp(INSTANCE_CUSTOM.x, 0.0, 1.0);
	float sink = INSTANCE_CUSTOM.y;
	float seed = INSTANCE_CUSTOM.z;
	int ci = clamp(int(INSTANCE_CUSTOM.w * 8.0), 0, BODY_CLIPS - 1);
	float x = FALL_ROW[ci] + u * (FALL_N[ci] - 1.0);
	v_rest = VERTEX;
	v_reg = UV2;
	v_sink = sink;
	vec3 o_top, o_bot, o_skin, o_hair, o_shoe;
	vec4 o_a, o_b;
	outfit(seed, COLOR, 0.0, o_top, o_bot, o_skin, o_hair, o_shoe, o_a, o_b);
	v_top = o_top;
	v_bot = o_bot;
	v_skin = o_skin;
	v_hair = o_hair;
	v_shoe = o_shoe;
	v_a = o_a;
	v_b = o_b;
	v_b.y = max(o_b.y, 0.55);
	float heavy = build_of(seed);
	vec3 v = hair_shape(shape(VERTEX, UV.x, UV2.x, heavy), UV2.x, UV2.y, o_b.x, seed);
	vec3 n = NORMAL;
	float mir = step(0.5, hs(seed, 5.7));
	// The head settles a little differently per body as it lands (about the neck).
	float k = smoothstep(0.6, 1.0, u);
	mat3 e = rot_y((hs(seed, 1.1) - 0.5) * 0.7 * k) * rot_z((hs(seed, 9.2) - 0.5) * 0.4 * k);
	human_skin(v, n, UV.x, UV2.x, UV.y, VERTEX.y, UV2.y, x, x, 0.0, heavy, mir, e);
	v *= 0.94 + 0.12 * hs(seed, 4.9);
	VERTEX = v;
	NORMAL = normalize(n);
}

void fragment() {
	float living = 0.0;
)";

// Soldier. Arms + rifle (UV.x = 3) are one rigid piece turned about the shoulder line: carried
// low on patrol, shouldered and pitched at the target when aiming. UV.x: 0 body, 1 left leg,
// 2 right leg, 3 left arm, 4 right arm, 5 rifle (turned together here); UV.y: knee / neck / elbow
// weight; UV2.y on the arms + rifle: the aim weight (see people::AIM_LIFT); UV2.x: region (0 skin, 1 camo uniform, 2 gear,
// 3 gun metal, 4 boots / gloves, 5 helmet cover, 6 ghillie, 7 polymer).
// INSTANCE_CUSTOM = (walk phase rad 0..2pi, 0 patrol / 1 + lean aiming, seed 0..1, aim pitch rad
// relative to the leaned torso); instance colour =
// camo base (linear).
const char *SOLDIER_HEAD = R"(
shader_type spatial;
render_mode cull_back, specular_schlick_ggx;
uniform float night = 0.0;
uniform vec3 night_tint : source_color = vec3(1.0, 0.85, 0.63);
uniform float ready = -0.4;
global uniform float dp_thermal; // gunner thermal view: bodies glow hot white
varying vec3 v_rest;
varying float v_reg;
varying flat vec4 v_inst;
varying flat vec3 v_skin;
)";

const char *SOLDIER_MAIN = R"(
void vertex() {
	float phase = INSTANCE_CUSTOM.x;
	float aim = step(0.5, INSTANCE_CUSTOM.y);
	float lean = max(INSTANCE_CUSTOM.y - 1.0, 0.0);
	float seed = INSTANCE_CUSTOM.z;
	float pitch = INSTANCE_CUSTOM.w;
	float part = UV.x;
	float w = UV.y;
	vec3 v = VERTEX;
	vec3 n = NORMAL;
	v_rest = VERTEX;
	v_reg = UV2.x;
	v_inst = vec4(COLOR.rgb, seed);
	v_skin = pow(mix(vec3(0.36, 0.24, 0.17), vec3(0.86, 0.68, 0.56), fract(seed * 7.13)), vec3(2.2));
	float st = sin(phase);
	float moving = step(0.0001, phase);
	if (part > 0.5 && part < 2.5) {
		float side = part < 1.5 ? -1.0 : 1.0;
		float lp = phase + (side < 0.0 ? 0.0 : PI);
		float knee = moving * (0.08 + 0.6 * max(0.0, cos(lp - 0.5)));
		float ax = side * 0.1;
		rotp(v, n, vec3(ax, 0.5, 0.0), rot_x(-knee * w));
		rotp(v, n, vec3(ax, 0.95, 0.0), rot_x(0.42 * sin(lp) * moving));
	} else if (part > 2.5) {
		// Aiming: hands and rifle up into the shoulder pocket, optic at the eye (the upper arms
		// stretch from the shoulder, elbows come up), then pitched about the raised stock.
		float aw = UV2.y; // aim weight: 0 at the shoulder, 1 for the forearms, hands and rifle
		vec3 lift = AIM_LIFT * aim;
		v += lift * aw;
		rotp(v, n, SHOULDER + lift * aw, rot_x(mix(ready + 0.04 * st, pitch, aim)));
	} else if (w > 0.0) {
		// Head (and helmet / hood): aiming, the cheek goes down onto the stock and the eye looks
		// along the optic, tilted with the barrel; on patrol a slight look down the wall.
		float hp = mix(-0.08, clamp(pitch * 0.9 - 0.14, -1.0, 0.3), aim);
		rotp(v, n, vec3(0.0, 1.5, -0.01), rot_y(-0.12 * aim * w) * rot_z(-0.3 * aim * w) * rot_x(hp * w));
	}
	if (part < 0.5 || part > 2.5) {
		// Lean over the parapet for steep shots: the upper body bends forward at the hips.
		float above = part > 2.5 ? 1.0 : clamp((VERTEX.y - 0.93) / 0.45, 0.0, 1.0);
		rotp(v, n, HIP, rot_x(-lean * above));
		mat3 b = rot_z(st * 0.035 * (1.0 - aim));
		v = b * v;
		n = b * n;
	}
	v.y += (abs(cos(phase)) - 1.0) * 0.04;
	VERTEX = v;
	NORMAL = normalize(n);
}

)";

const char *SOLDIER_FRAG = R"(
void fragment() {
	vec3 p = v_rest;
	float r = v_reg;
	float sd = v_inst.w;
	vec3 base = v_inst.rgb;
	vec3 col = base;
	float rough = 0.85;
	float metal = 0.0;
	float fabric = vn(p * vec3(40.0, 60.0, 40.0));
	if (r < 0.5) {
		// Skin; shaded eyes and brow under the helmet rim.
		float face = smoothstep(-0.05, -0.08, p.z) * step(1.6, p.y);
		col = v_skin * (1.0 - face * 0.55 * smoothstep(0.02, 0.0, abs(p.y - 1.705)));
		rough = 0.6;
	} else if (r < 1.5 || (r > 4.5 && r < 5.5)) {
		// Flat three-tone woodland-ish camo: olive base, dark brown-green blobs, tan splinters.
		float c1 = vn(p * vec3(6.5, 4.5, 6.5) + sd * 20.0);
		float c2 = vn(p * vec3(12.0, 8.0, 12.0) + 4.1 + sd * 7.0);
		col = mix(col, base * vec3(0.5, 0.5, 0.42), step(0.56, c1));
		col = mix(col, pow(vec3(0.46, 0.42, 0.31), vec3(2.2)), step(0.7, c2) * (1.0 - step(0.56, c1)));
		col *= (r > 4.5 ? 0.85 : 1.0) * (0.92 + 0.12 * fabric);
		rough = 0.9;
	} else if (r < 2.5) {
		col = base * vec3(1.12, 1.02, 0.78) * (0.9 + 0.15 * fabric);
		rough = 0.8;
	} else if (r < 3.5) {
		col = vec3(0.022, 0.023, 0.022);
		rough = 0.42;
		metal = 0.55;
	} else if (r < 4.5) {
		col = vec3(0.022, 0.018, 0.014);
		rough = 0.8;
	} else if (r < 6.5) {
		float s = vn(vec3(p.x * 55.0, p.y * 9.0, p.z * 55.0) + sd * 13.0);
		float s2 = vn(p * 13.0 + 2.0);
		col = mix(base * 0.45, mix(base * 1.05, pow(vec3(0.36, 0.33, 0.22), vec3(2.2)), step(0.6, s2)), s);
		rough = 1.0;
	} else {
		col = vec3(0.03, 0.028, 0.024);
		rough = 0.7;
	}
	ALBEDO = col;
	ROUGHNESS = rough;
	METALLIC = metal;
	RIM = 0.55;
	RIM_TINT = 0.3;
	EMISSION = night_tint * night * (0.008 + 0.05 * pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0)) * (1.0 - step(2.5, r) * step(r, 3.5));
	// Thermal: the body hot white, the rifle (r 3) stays cool.
	float body_heat = 1.0 - step(2.5, r) * step(r, 3.5) * 0.85;
	ALBEDO = mix(ALBEDO, vec3(0.8 * body_heat), dp_thermal);
	EMISSION = mix(EMISSION, vec3(THERMAL_HOT * body_heat), dp_thermal);
}
)";

// Soldier animated from the bone animation texture (SoldierAnim, docs/ARCHITECTURE.md "Soldier
// animation (VAT)"). Each vertex follows two of the 18 bones (same rule as tools/blender/
// soldier_anim.py vertex_bones); the instance gives two absolute texture rows (clip a, clip b fading
// out with weight kb), so the CPU picks clips and frames and can place the muzzle exactly. On top of
// the clip (times the rows' aim layering weight): the arms + rifle pitch to the target about the
// rifle's shoulder pivot, the head follows the stock; then the lean over the parapet about the hips.
// Bones: pelvis 0, spine 1, chest 2, neck 3, head 4, thigh / shin / foot L 5-7 R 8-10,
// upper arm / forearm / hand L 11-13 R 14-16, rifle 17; texel 36 = (aim layering weight, 0, 0, 0).
const char *SOLDIER_VAT_HEAD = R"(
uniform sampler2D anim_tex : filter_nearest, repeat_disable;
vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
// Texel tx at row position x (rows floor(x) and the next, blended by the fraction).
vec4 tex_at(int tx, float x) {
	float r0 = floor(x);
	int y0 = clamp(int(r0), 0, TEX_H - 1);
	int y1 = min(y0 + 1, TEX_H - 1);
	return mix(texelFetch(anim_tex, ivec2(tx, y0), 0), texelFetch(anim_tex, ivec2(tx, y1), 0), x - r0);
}
// Bone b's pose, clip rows a and b blended (kb = weight of b).
void bone_pose(int b, float xa, float xb, float kb, out vec4 q, out vec3 t) {
	q = tex_at(b * 2, xa);
	t = tex_at(b * 2 + 1, xa).xyz;
	if (kb > 0.0005) {
		q = mix(q, tex_at(b * 2, xb), kb);
		t = mix(t, tex_at(b * 2 + 1, xb).xyz, kb);
	}
	q = q * inversesqrt(max(dot(q, q), 1e-8)); // normalize, safe for a zero quaternion
}
)";

const char *SOLDIER_MAIN_VAT = R"(
void vertex() {
	float xa = INSTANCE_CUSTOM.x;
	float xb = INSTANCE_CUSTOM.y;
	float code = floor(INSTANCE_CUSTOM.z * 0.5);
	float kb = clamp(INSTANCE_CUSTOM.z - 2.0 * code, 0.0, 1.0);
	float seed = code / 1023.0;
	float pitch = INSTANCE_CUSTOM.w;
	float lean = COLOR.a;
	float part = UV.x;
	float w = UV.y;
	float reg = UV2.x;
	float y = VERTEX.y;
	v_rest = VERTEX;
	v_reg = reg;
	v_inst = vec4(COLOR.rgb, seed);
	v_skin = pow(mix(vec3(0.36, 0.24, 0.17), vec3(0.86, 0.68, 0.56), fract(seed * 7.13)), vec3(2.2));
	int ba;
	int bb;
	float wb = 0.0;
	if (part < 0.5) {
		if (w <= 0.0) {
			if (y < 1.15) {
				ba = 0; bb = 1; wb = clamp((y - 0.95) / 0.2, 0.0, 1.0);
			} else {
				ba = 1; bb = 2; wb = clamp((y - 1.15) / 0.23, 0.0, 1.0);
			}
		} else if (w < 0.99) {
			ba = 2; bb = 3; wb = clamp(w / 0.7, 0.0, 1.0);
		} else {
			ba = 4; bb = 4;
		}
	} else if (part < 2.5) {
		int o = part < 1.5 ? 5 : 8;
		if (reg > 3.5 && reg < 4.5) {
			ba = o + 1; bb = o + 2; wb = clamp((0.15 - y) / 0.08, 0.0, 1.0);
		} else {
			ba = o; bb = o + 1; wb = w;
		}
	} else if (part < 4.5) {
		int o = part < 3.5 ? 11 : 14;
		if (reg > 3.5 && reg < 4.5) {
			ba = o + 2; bb = o + 2;
		} else if (w > 0.0) {
			ba = o; bb = o + 1; wb = w;
		} else {
			ba = 2; bb = o; wb = 0.35 + 0.65 * UV2.y;
		}
	} else {
		ba = 17; bb = 17;
	}
	vec4 qa;
	vec3 ta;
	bone_pose(ba, xa, xb, kb, qa, ta);
	vec4 qb = qa;
	vec3 tb = ta;
	if (bb != ba) {
		bone_pose(bb, xa, xb, kb, qb, tb);
	}
	vec3 v = mix(qrot(qa, VERTEX) + ta, qrot(qb, VERTEX) + tb, wb);
	vec3 n = mix(qrot(qa, NORMAL), qrot(qb, NORMAL), wb);
	float kaim = mix(tex_at(36, xa).x, tex_at(36, xb).x, kb);
	if (kaim > 0.0005) {
		mat3 rp = rot_x(pitch * kaim);
		if (part > 2.5) {
			// Arms + rifle pitched to the target about the rifle's shoulder pivot (the upper arms
			// blended in from the shoulder, UV2.y).
			vec4 qr = qa;
			vec3 tr = ta;
			if (part < 4.5) {
				bone_pose(17, xa, xb, kb, qr, tr);
			}
			vec3 P = qrot(qr, SHOULDER) + tr;
			float aw = part > 4.5 ? 1.0 : UV2.y;
			v = mix(v, P + rp * (v - P), aw);
			n = mix(n, rp * n, aw);
		} else if (part < 0.5 && (ba == 4 || bb == 3)) {
			// The head stays down on the stock: it follows most of the pitch about its root.
			float wh = ba == 4 ? 1.0 : wb;
			vec3 P = ba == 4 ? qrot(qa, vec3(0.0, 1.6, -0.01)) + ta : qrot(qb, vec3(0.0, 1.5, 0.0)) + tb;
			mat3 rh = rot_x(pitch * kaim * 0.9 * wh);
			v = P + rh * (v - P);
			n = rh * n;
		}
	}
	if (part < 0.5 || part > 2.5) {
		// Lean over the parapet for steep shots: the upper body bends forward at the hips.
		float above = part > 2.5 ? 1.0 : clamp((y - 0.93) / 0.45, 0.0, 1.0);
		rotp(v, n, HIP, rot_x(-lean * above));
	}
	VERTEX = v;
	NORMAL = normalize(n);
}

)";

// Thermal view: emission of a hot body (walkers, survivors, soldiers), near white after tonemapping.
const char *THERMAL_CONST = "const float THERMAL_HOT = 4.0;\n";

} // namespace

String walker_shader_code(bool far, const WalkerAnim *anim) {
	const String head = String(WALKER_VERTEX) + THERMAL_CONST + (far ? "#define FAR\n" : "");
	if (!anim || !anim->ok) {
		return head + String(G_UTIL) + G_OUTFIT + G_VARY + WALKER_MAIN + G_FRAG + WALKER_END;
	}
	// Clip table from walker_anim.json, as constants.
	static const char *NAMES[WalkerAnim::CLIP_COUNT] = { "WALK_A", "WALK_B", "JOG", "ATTACK", "IDLE" };
	String consts;
	char buf[160];
	for (int c = 0; c < WalkerAnim::CLIP_COUNT; ++c) {
		std::snprintf(buf, sizeof buf, "const float CLIP_%s = %.1f;\nconst float N_%s = %.1f;\n", NAMES[c], anim->row[c], NAMES[c], anim->frames[c]);
		consts += buf;
	}
	std::snprintf(buf, sizeof buf, "const float WALK_CYCLES = %.3f;\nconst float JOG_CYCLES = %.3f;\nconst float ATTACK_SEC = %.3f;\nconst float IDLE_SEC = %.3f;\n",
			anim->cycles[WalkerAnim::WALK_A], anim->cycles[WalkerAnim::JOG], anim->seconds[WalkerAnim::ATTACK], anim->seconds[WalkerAnim::IDLE]);
	consts += buf;
	return head + consts + String(G_UTIL) + G_OUTFIT + G_VARY + VAT_HEAD + G_SKIN16 + WALKER_MAIN_VAT + G_FRAG + WALKER_END;
}

namespace {
WalkerAnim g_walker_anim;
bool g_walker_anim_tried = false;
} // namespace

void walker_anim_release() {
	g_walker_anim = WalkerAnim();
	g_walker_anim_tried = false;
}

const WalkerAnim &walker_anim() {
	WalkerAnim &a = g_walker_anim;
	bool &tried = g_walker_anim_tried;
	if (tried) {
		return a;
	}
	tried = true;
	const String dir = "res://assets/anim/";
	auto fail = [](const String &why) { UtilityFunctions::push_warning("walker animation texture not used (procedural motion): ", why); };
	const String js = FileAccess::get_file_as_string(dir + String("walker_anim.json"));
	const Variant parsed = JSON::parse_string(js);
	if (parsed.get_type() != Variant::DICTIONARY) {
		fail("walker_anim.json missing or malformed");
		return a;
	}
	const Dictionary d = parsed;
	// Read as double and range-check before any cast (a huge value must not hit int UB).
	const double wd = d.get("width", 0.0), hd = d.get("height", 0.0);
	if (!(wd == 32.0 && hd >= 1.0 && hd <= 4096.0 && std::floor(hd) == hd)) {
		fail("walker_anim.json: unexpected size");
		return a;
	}
	const int w = static_cast<int>(wd), h = static_cast<int>(hd);
	const Dictionary clips = d.get("clips", Dictionary());
	if (String(d.get("format", "")) != "dp-walker-anim-1" || w != 32 || h <= 0 || h > 4096) {
		fail("walker_anim.json: unexpected format / size");
		return a;
	}
	static const char *KEYS[WalkerAnim::CLIP_COUNT] = { "walk_a", "walk_b", "jog", "attack", "idle" };
	for (int c = 0; c < WalkerAnim::CLIP_COUNT; ++c) {
		const Dictionary e = clips.get(KEYS[c], Dictionary());
		const double row = e.get("row", -1.0), frames = e.get("frames", 0.0), cycles = e.get("cycles", 0.0), secs = e.get("seconds", 0.0);
		// Whole rows / frames inside the texture; timing finite and in a sane range (0 = not used by this clip).
		const bool whole = std::floor(row) == row && std::floor(frames) == frames;
		const bool timing = std::isfinite(cycles) && std::isfinite(secs) && cycles >= 0.0 && cycles <= 64.0 && secs >= 0.0 && secs <= 60.0;
		a.row[c] = static_cast<float>(row);
		a.frames[c] = static_cast<float>(frames);
		a.cycles[c] = static_cast<float>(cycles);
		a.seconds[c] = static_cast<float>(secs);
		if (!whole || !timing || !(row >= 0.0) || !(frames >= 2.0) || row + frames > hd) {
			fail(String("walker_anim.json: bad clip ") + KEYS[c]);
			return a;
		}
	}
	if (a.cycles[WalkerAnim::WALK_A] <= 0.0f || a.cycles[WalkerAnim::WALK_B] != a.cycles[WalkerAnim::WALK_A] || a.cycles[WalkerAnim::JOG] <= 0.0f ||
			a.seconds[WalkerAnim::ATTACK] <= 0.0f || a.seconds[WalkerAnim::IDLE] <= 0.0f) {
		fail("walker_anim.json: bad clip timing");
		return a;
	}
	const double ws = Dictionary(clips.get("walk_a", Dictionary())).get("stride_m", 1.15);
	const double js2 = Dictionary(clips.get("jog", Dictionary())).get("stride_m", 1.9);
	if (!(ws >= 0.1 && ws <= 10.0 && js2 >= 0.1 && js2 <= 10.0)) { // also rejects NaN
		fail("walker_anim.json: bad stride");
		return a;
	}
	a.walk_stride = static_cast<float>(ws);
	a.jog_stride = static_cast<float>(js2);
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(dir + String("walker_anim.bin"));
	if (bytes.size() != static_cast<int64_t>(w) * h * 16) {
		fail("walker_anim.bin missing or of the wrong size");
		return a;
	}
	Ref<Image> img = Image::create_from_data(w, h, false, Image::FORMAT_RGBAF, bytes);
	if (img.is_null() || img->is_empty()) {
		fail("walker_anim.bin: image not created");
		return a;
	}
	a.img = img;
	a.ok = true;
	return a;
}

// ---------------------------------------------------------------- soldier animation

namespace {
SoldierAnim g_soldier_anim;
bool g_soldier_anim_tried = false;
} // namespace

void soldier_anim_release() {
	g_soldier_anim = SoldierAnim();
	g_soldier_anim_tried = false;
}

float SoldierAnim::row_at(int rig, int c, float u) const {
	if (rig < 0 || rig >= RIG_COUNT || c < 0 || c >= CLIP_COUNT || !clip[rig][c].has || !std::isfinite(u)) {
		return 0.0f;
	}
	const ClipInfo &ci = clip[rig][c];
	if (ci.loop) {
		return ci.row + (u - std::floor(u)) * ci.frames; // the extra row (= frame 0) closes the loop
	}
	return ci.row + std::clamp(u, 0.0f, 1.0f) * (ci.frames - 1.0f);
}

const SoldierAnim &soldier_anim() {
	SoldierAnim &a = g_soldier_anim;
	if (g_soldier_anim_tried) {
		return a;
	}
	g_soldier_anim_tried = true;
	const String dir = "res://assets/anim/";
	auto fail = [&a](const String &why) {
		a = SoldierAnim();
		UtilityFunctions::push_warning("soldier animation texture not used (procedural soldiers): ", why);
	};
	const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(dir + String("soldier_anim.json")));
	if (parsed.get_type() != Variant::DICTIONARY) {
		fail("soldier_anim.json missing or malformed");
		return a;
	}
	const Dictionary d = parsed;
	// Every number is read as double and range-checked before any cast (a huge or NaN value must
	// never reach an int cast or the shader constants).
	const Variant wv = d.get("width", 0.0), hv = d.get("height", 0.0), rbv = d.get("rifle_bone", -1.0);
	const bool nums = (wv.get_type() == Variant::FLOAT || wv.get_type() == Variant::INT) && (hv.get_type() == Variant::FLOAT || hv.get_type() == Variant::INT) &&
			(rbv.get_type() == Variant::FLOAT || rbv.get_type() == Variant::INT);
	const double wd = nums ? static_cast<double>(wv) : 0.0, hd = nums ? static_cast<double>(hv) : 0.0, rbd = nums ? static_cast<double>(rbv) : -1.0;
	if (String(d.get("format", "")) != "dp-soldier-anim-1" || !(wd == SoldierAnim::WIDTH) || !(hd >= 2.0 && hd <= 4096.0 && std::floor(hd) == hd) ||
			!(rbd == SoldierAnim::RIFLE_BONE)) {
		fail("soldier_anim.json: unexpected format / size");
		return a;
	}
	static const char *BONE_NAMES[SoldierAnim::BONES] = { "pelvis", "spine", "chest", "neck", "head", "thigh_L", "shin_L", "foot_L", "thigh_R", "shin_R", "foot_R",
		"upperarm_L", "forearm_L", "hand_L", "upperarm_R", "forearm_R", "hand_R", "rifle" };
	const Variant bv = d.get("bones", Variant());
	if (bv.get_type() != Variant::ARRAY || Array(bv).size() != SoldierAnim::BONES) {
		fail("soldier_anim.json: bad bone list");
		return a;
	}
	const Array bones = bv;
	for (int b = 0; b < SoldierAnim::BONES; ++b) {
		if (bones[b].get_type() != Variant::STRING || String(bones[b]) != BONE_NAMES[b]) {
			fail("soldier_anim.json: bone order differs from the shader's");
			return a;
		}
	}
	const int h = static_cast<int>(hd);
	a.height = h;
	const Variant rv = d.get("rigs", Variant());
	if (rv.get_type() != Variant::DICTIONARY) {
		fail("soldier_anim.json: no rigs");
		return a;
	}
	const Dictionary rigs = rv;
	static const char *RIGS[SoldierAnim::RIG_COUNT] = { "rifle", "sniper" };
	static const char *CLIPS[SoldierAnim::CLIP_COUNT] = { "patrol", "move", "idle", "aim", "fire", "kneel_aim", "kneel_fire" };
	// Gait clips loop on distance (stride), the rest on the clock (seconds); fire clips play once.
	static const bool GAIT[SoldierAnim::CLIP_COUNT] = { true, true, false, false, false, false, false };
	static const bool LOOP[SoldierAnim::CLIP_COUNT] = { true, true, true, true, false, true, false };
	for (int r = 0; r < SoldierAnim::RIG_COUNT; ++r) {
		const Variant tv = rigs.get(RIGS[r], Variant());
		if (tv.get_type() != Variant::DICTIONARY) {
			fail(String("soldier_anim.json: no rig ") + RIGS[r]);
			return a;
		}
		const Dictionary table = tv;
		for (int c = 0; c < SoldierAnim::CLIP_COUNT; ++c) {
			const bool needed = r == SoldierAnim::SNIPER || c < SoldierAnim::KNEEL_AIM;
			const Variant ev = table.get(CLIPS[c], Variant());
			if (ev.get_type() != Variant::DICTIONARY) {
				if (needed) {
					fail(String("soldier_anim.json: missing clip ") + RIGS[r] + "/" + CLIPS[c]);
					return a;
				}
				continue;
			}
			const Dictionary e = ev;
			auto num = [&e](const char *k, double def) {
				const Variant v = e.get(k, def);
				return v.get_type() == Variant::FLOAT || v.get_type() == Variant::INT ? static_cast<double>(v) : std::nan("");
			};
			const double row = num("row", -1.0), frames = num("frames", 0.0), secs = num("seconds", 0.0), stride = num("stride_m", 0.0);
			const Variant lv = e.get("loop", Variant());
			const bool loop = lv.get_type() == Variant::BOOL && static_cast<bool>(lv);
			const double rows = frames + (loop ? 1.0 : 0.0);
			// Whole rows / frames inside the texture (NaN fails every comparison); timing finite and sane.
			const bool shape = row >= 0.0 && frames >= 2.0 && frames <= 4096.0 && std::floor(row) == row && std::floor(frames) == frames && row + rows <= hd;
			const bool timing = GAIT[c] ? (stride >= 0.1 && stride <= 10.0) : (secs >= 0.05 && secs <= 60.0);
			if (!shape || !timing || lv.get_type() != Variant::BOOL || loop != LOOP[c]) {
				fail(String("soldier_anim.json: bad clip ") + RIGS[r] + "/" + CLIPS[c]);
				return a;
			}
			SoldierAnim::ClipInfo &ci = a.clip[r][c];
			ci.has = true;
			ci.loop = loop;
			ci.row = static_cast<float>(row);
			ci.frames = static_cast<float>(frames);
			ci.seconds = static_cast<float>(secs);
			ci.stride = static_cast<float>(stride);
		}
	}
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(dir + String("soldier_anim.bin"));
	if (bytes.size() != static_cast<int64_t>(SoldierAnim::WIDTH) * h * 16) {
		fail("soldier_anim.bin missing or of the wrong size");
		return a;
	}
	// Every texel finite (a NaN would break the shader with no fallback); keep the rifle bone and the
	// meta texel per row for the CPU muzzle.
	const float *f = reinterpret_cast<const float *>(bytes.ptr());
	const size_t nf = static_cast<size_t>(SoldierAnim::WIDTH) * static_cast<size_t>(h) * 4u;
	for (size_t i = 0; i < nf; ++i) {
		if (!std::isfinite(f[i]) || std::fabs(f[i]) > 100.0f) {
			fail("soldier_anim.bin: non-finite or out-of-range value");
			return a;
		}
	}
	a.rifle.assign(static_cast<size_t>(h) * 8u, 0.0f);
	for (int y = 0; y < h; ++y) {
		const float *row = f + static_cast<size_t>(y) * SoldierAnim::WIDTH * 4u;
		const float *rb = row + SoldierAnim::RIFLE_BONE * 8;
		float *o = a.rifle.data() + static_cast<size_t>(y) * 8u;
		for (int k = 0; k < 7; ++k) {
			o[k] = rb[k]; // texel 2b = q xyzw, texel 2b + 1 = t xyz
		}
		o[7] = row[SoldierAnim::BONES * 8]; // meta texel .x
		const float ql = o[0] * o[0] + o[1] * o[1] + o[2] * o[2] + o[3] * o[3];
		if (!(ql > 0.9f && ql < 1.1f) || !(o[7] >= 0.0f && o[7] <= 1.0f)) {
			fail("soldier_anim.bin: bad rifle bone / meta row");
			return a;
		}
	}
	Ref<Image> img = Image::create_from_data(SoldierAnim::WIDTH, h, false, Image::FORMAT_RGBAF, bytes);
	if (img.is_null() || img->is_empty()) {
		fail("soldier_anim.bin: image not created");
		return a;
	}
	a.img = img;
	a.ok = true;
	return a;
}

namespace {
// Rifle bone pose and aim weight at a continuous row (the shader's tex_at on the CPU copy).
void rifle_row(const SoldierAnim &a, float x, float *out) {
	const int h = a.height;
	const float r0 = std::floor(x);
	const int y0 = std::clamp(static_cast<int>(std::clamp(r0, 0.0f, static_cast<float>(h - 1))), 0, h - 1);
	const int y1 = std::min(y0 + 1, h - 1);
	const float fr = x - r0;
	const float *p0 = a.rifle.data() + static_cast<size_t>(y0) * 8u;
	const float *p1 = a.rifle.data() + static_cast<size_t>(y1) * 8u;
	for (int k = 0; k < 8; ++k) {
		out[k] = p0[k] + (p1[k] - p0[k]) * fr;
	}
}

Vector3 rot_x(const Vector3 &v, float a) {
	const float c = std::cos(a), s = std::sin(a);
	return Vector3(v.x, c * v.y - s * v.z, s * v.y + c * v.z);
}
} // namespace

SoldierRifle soldier_rifle_pose(const SoldierAnim &a, float row_a, float row_b, float kb) {
	SoldierRifle r;
	if (!a.ok || a.height <= 0 || !std::isfinite(row_a) || !std::isfinite(row_b) || !std::isfinite(kb)) {
		return r;
	}
	float pa[8], pb[8];
	rifle_row(a, row_a, pa);
	rifle_row(a, row_b, pb);
	kb = std::clamp(kb, 0.0f, 1.0f);
	if (kb > 0.0005f) {
		for (int k = 0; k < 7; ++k) {
			pa[k] += (pb[k] - pa[k]) * kb;
		}
	}
	r.aim = pa[7] + (pb[7] - pa[7]) * kb;
	Quaternion q(pa[0], pa[1], pa[2], pa[3]);
	const real_t l = q.length();
	r.q = l > 1e-6f ? q / l : Quaternion();
	r.t = Vector3(pa[4], pa[5], pa[6]);
	return r;
}

Vector3 SoldierRifle::point(const Vector3 &p, float pitch, float lean) const {
	const Vector3 P = q.xform(SHOULDER_PIVOT) + t;
	const Vector3 v = P + rot_x(q.xform(p) + t - P, pitch * aim);
	return HIP_PIVOT + rot_x(v - HIP_PIVOT, -lean);
}

Vector3 SoldierRifle::dir(const Vector3 &d, float pitch, float lean) const {
	return rot_x(rot_x(q.xform(d), pitch * aim), -lean);
}

// ---------------------------------------------------------------- survivor / body animation

namespace {
HumanClips g_human_anim[2];
bool g_human_anim_tried[2] = { false, false };

// Loads <name>.json + .bin (the format of tools/blender/survivor_anim.py). Every JSON number is read
// as a double and range-checked before any cast; any failure leaves ok = false (procedural fallback).
void load_human_clips(HumanClips &a, const char *name, const char *format, const char *const *clips, const bool *loop, const bool *gait, int count) {
	const String dir = "res://assets/anim/";
	auto fail = [&a, name](const String &why) {
		a = HumanClips();
		UtilityFunctions::push_warning(String(name) + " texture not used (procedural fallback): ", why);
	};
	const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(dir + String(name) + ".json"));
	if (parsed.get_type() != Variant::DICTIONARY) {
		fail("json missing or malformed");
		return;
	}
	const Dictionary d = parsed;
	auto num_of = [](const Dictionary &e, const char *k) {
		const Variant v = e.get(k, Variant());
		return v.get_type() == Variant::FLOAT || v.get_type() == Variant::INT ? static_cast<double>(v) : std::nan("");
	};
	const double wd = num_of(d, "width"), hd = num_of(d, "height");
	if (String(d.get("format", "")) != format || !(wd == HumanClips::WIDTH) || !(hd >= 2.0 && hd <= 4096.0 && std::floor(hd) == hd)) {
		fail("unexpected format / size");
		return;
	}
	static const char *BONE_NAMES[HumanClips::BONES] = { "pelvis", "spine", "chest", "head", "thigh_L", "shin_L", "foot_L", "thigh_R", "shin_R", "foot_R",
		"upperarm_L", "forearm_L", "hand_L", "upperarm_R", "forearm_R", "hand_R" };
	const Variant bv = d.get("bones", Variant());
	if (bv.get_type() != Variant::ARRAY || Array(bv).size() != HumanClips::BONES) {
		fail("bad bone list");
		return;
	}
	const Array bones = bv;
	for (int b = 0; b < HumanClips::BONES; ++b) {
		if (bones[b].get_type() != Variant::STRING || String(bones[b]) != BONE_NAMES[b]) {
			fail("bone order differs from the shader's");
			return;
		}
	}
	const Variant cv = d.get("clips", Variant());
	if (cv.get_type() != Variant::DICTIONARY || count > HumanClips::MAX_CLIPS) {
		fail("no clip table");
		return;
	}
	const Dictionary table = cv;
	const int h = static_cast<int>(hd);
	for (int c = 0; c < count; ++c) {
		const Variant ev = table.get(clips[c], Variant());
		if (ev.get_type() != Variant::DICTIONARY) {
			fail(String("missing clip ") + clips[c]);
			return;
		}
		const Dictionary e = ev;
		const double row = num_of(e, "row"), frames = num_of(e, "frames");
		const double secs = e.has("seconds") ? num_of(e, "seconds") : 0.0, stride = e.has("stride_m") ? num_of(e, "stride_m") : 0.0;
		const Variant lv = e.get("loop", Variant());
		const bool lp = lv.get_type() == Variant::BOOL && static_cast<bool>(lv);
		const double rows = frames + (lp ? 1.0 : 0.0);
		// Whole rows / frames inside the texture (NaN fails every comparison); timing finite and sane.
		const bool shape = row >= 0.0 && frames >= 2.0 && frames <= 4096.0 && std::floor(row) == row && std::floor(frames) == frames && row + rows <= hd;
		const bool timing = gait[c] ? (stride >= 0.1 && stride <= 10.0) : (secs >= 0.05 && secs <= 60.0);
		if (!shape || !timing || lv.get_type() != Variant::BOOL || lp != loop[c]) {
			fail(String("bad clip ") + clips[c]);
			return;
		}
		HumanClips::ClipInfo &ci = a.clip[c];
		ci.loop = lp;
		ci.row = static_cast<float>(row);
		ci.frames = static_cast<float>(frames);
		ci.seconds = static_cast<float>(secs);
		ci.stride = static_cast<float>(stride);
	}
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(dir + String(name) + ".bin");
	if (bytes.size() != static_cast<int64_t>(HumanClips::WIDTH) * h * 16) {
		fail("bin missing or of the wrong size");
		return;
	}
	// Every texel finite and in range (a NaN would break the shader with no fallback), every
	// rotation a unit quaternion.
	const float *f = reinterpret_cast<const float *>(bytes.ptr());
	const size_t nf = static_cast<size_t>(HumanClips::WIDTH) * static_cast<size_t>(h) * 4u;
	for (size_t i = 0; i < nf; ++i) {
		if (!std::isfinite(f[i]) || std::fabs(f[i]) > 100.0f) {
			fail("bin: non-finite or out-of-range value");
			return;
		}
	}
	for (size_t i = 0; i < nf; i += 8) {
		const float ql = f[i] * f[i] + f[i + 1] * f[i + 1] + f[i + 2] * f[i + 2] + f[i + 3] * f[i + 3];
		if (!(ql > 0.9f && ql < 1.1f)) {
			fail("bin: bad rotation");
			return;
		}
	}
	Ref<Image> img = Image::create_from_data(HumanClips::WIDTH, h, false, Image::FORMAT_RGBAF, bytes);
	if (img.is_null() || img->is_empty()) {
		fail("image not created");
		return;
	}
	a.img = img;
	a.height = h;
	a.count = count;
	a.ok = true;
}
} // namespace

float HumanClips::row_at(int c, float u) const {
	if (!ok || c < 0 || c >= count || !std::isfinite(u)) {
		return 0.0f;
	}
	const ClipInfo &ci = clip[c];
	if (ci.loop) {
		return ci.row + (u - std::floor(u)) * ci.frames; // the extra row (= frame 0) closes the loop
	}
	return ci.row + std::clamp(u, 0.0f, 1.0f) * (ci.frames - 1.0f);
}

const HumanClips &survivor_anim() {
	if (!g_human_anim_tried[0]) {
		g_human_anim_tried[0] = true;
		static const char *CLIPS[SURV_CLIP_COUNT] = { "walk", "hurry", "idle", "tend", "pump", "hammer" };
		static const bool LOOP[SURV_CLIP_COUNT] = { true, true, true, true, true, true };
		static const bool GAIT[SURV_CLIP_COUNT] = { true, true, false, false, false, false };
		load_human_clips(g_human_anim[0], "survivor_anim", "dp-survivor-anim-1", CLIPS, LOOP, GAIT, SURV_CLIP_COUNT);
	}
	return g_human_anim[0];
}

const HumanClips &body_anim() {
	if (!g_human_anim_tried[1]) {
		g_human_anim_tried[1] = true;
		static const char *CLIPS[BODY_CLIP_COUNT] = { "fall_fwd", "fall_sprawl", "fall_back", "fall_sit", "fall_knees" };
		static const bool LOOP[BODY_CLIP_COUNT] = { false, false, false, false, false };
		static const bool GAIT[BODY_CLIP_COUNT] = { false, false, false, false, false };
		load_human_clips(g_human_anim[1], "body_anim", "dp-body-anim-1", CLIPS, LOOP, GAIT, BODY_CLIP_COUNT);
	}
	return g_human_anim[1];
}

void human_anim_release() {
	for (int i = 0; i < 2; ++i) {
		g_human_anim[i] = HumanClips();
		g_human_anim_tried[i] = false;
	}
}

String survivor_shader_code(const HumanClips *anim) {
	if (!anim || !anim->ok) {
		return walker_shader_code(false, nullptr);
	}
	char buf[64];
	std::snprintf(buf, sizeof buf, "const int TEX_H = %d;\n", anim->height);
	return String(WALKER_VERTEX) + THERMAL_CONST + buf + G_UTIL + G_OUTFIT + G_VARY + G_SKIN16 + HUMAN_VAT_HEAD + SURVIVOR_MAIN_VAT + G_FRAG + WALKER_END;
}

String body_shader_code(const HumanClips *anim) {
	if (!anim || !anim->ok || anim->count != BODY_CLIP_COUNT || BODY_CLIP_COUNT > 8) {
		return String(BODY_HEAD) + G_UTIL + G_OUTFIT + G_VARY + BODY_MAIN + G_FRAG + BODY_END;
	}
	// Fall clip table as constants (first row, frames per clip).
	String consts;
	char buf[96];
	std::snprintf(buf, sizeof buf, "const int TEX_H = %d;\nconst int BODY_CLIPS = %d;\n", anim->height, BODY_CLIP_COUNT);
	consts += buf;
	String rows = "const float FALL_ROW[BODY_CLIPS] = float[](", ns = "const float FALL_N[BODY_CLIPS] = float[](";
	for (int c = 0; c < BODY_CLIP_COUNT; ++c) {
		std::snprintf(buf, sizeof buf, "%s%.1f", c ? ", " : "", anim->clip[c].row);
		rows += buf;
		std::snprintf(buf, sizeof buf, "%s%.1f", c ? ", " : "", anim->clip[c].frames);
		ns += buf;
	}
	consts += rows + ");\n" + ns + ");\n";
	return String(BODY_HEAD) + consts + G_UTIL + G_OUTFIT + G_VARY + G_SKIN16 + HUMAN_VAT_HEAD + BODY_MAIN_VAT + G_FRAG + BODY_END;
}

String soldier_shader_code(const SoldierAnim *anim) {
	auto v3 = [](const char *name, const Vector3 &v) {
		char buf[128];
		std::snprintf(buf, sizeof buf, "const vec3 %s = vec3(%.4f, %.4f, %.4f);\n", name, v.x, v.y, v.z);
		return String(buf);
	};
	const String head = String(SOLDIER_HEAD) + THERMAL_CONST + v3("AIM_LIFT", AIM_LIFT) + v3("SHOULDER", SHOULDER_PIVOT) + v3("HIP", HIP_PIVOT);
	if (!anim || !anim->ok) {
		return head + String(G_UTIL) + SOLDIER_MAIN + SOLDIER_FRAG;
	}
	char buf[96];
	std::snprintf(buf, sizeof buf, "const int TEX_H = %d;\n", anim->height);
	return head + String(buf) + G_UTIL + SOLDIER_VAT_HEAD + SOLDIER_MAIN_VAT + SOLDIER_FRAG;
}

} // namespace people
