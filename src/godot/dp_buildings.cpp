// Merged building models (graphics phase 3), see dp_buildings.h. House style: muted military
// olive, concrete greys, timber, galvanised steel; Sodium #F2A33A only as small markings.
#include "dp_buildings.h"

#include <cmath>

namespace godot {
namespace bld {

namespace {

constexpr float PI_F = 3.14159265f;

Color hx(uint32_t rgb) {
	return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f);
}

float h01(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352dU;
	h ^= h >> 15;
	h *= 0x846ca68bU;
	h ^= h >> 16;
	return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

Color vary(const Color &c, uint32_t h, float amt) {
	const float k = 1.0f + (h01(h) - 0.5f) * 2.0f * amt;
	return Color(c.r * k, c.g * k, c.b * k, c.a);
}

const Color C_TIMBER = hx(0x4A3A2A);
const Color C_TIMBER_LT = hx(0x5E4A34);
const Color C_PLANK = hx(0x6B5739);
const Color C_OLIVE = hx(0x4A4F33);
const Color C_OLIVE_DK = hx(0x3B402A);
const Color C_DARK = hx(0x2A2C2A);
const Color C_STEEL = hx(0x3E4440);
const Color C_GALV = hx(0x8A8E88);
const Color C_CONC = hx(0x6E6C66);
const Color C_CONC_LT = hx(0x85837B);
const Color C_BAG[3] = { hx(0x7A6E52), hx(0x86795A), hx(0x6B6148) };
const Color C_TIN = hx(0x5F6A6E);
const Color C_WHITE = hx(0xC9C6BC);
const Color C_CABLE = hx(0x161616);
const Color C_SODIUM = hx(0xF2A33A);
const Color C_HAZ_DK = hx(0x1C1C1A);
const Color C_RUST = hx(0x6E3F22);

void abox(MeshBuilder &mb, const Vector3 &lo, const Vector3 &hi, const Color &c, bool bottom = false) {
	const Vector3 h = (hi - lo) * 0.5f;
	mb.block(Vector3(lo.x + h.x, lo.y, lo.z + h.z), Vector2(h.x, h.z), Vector2(h.x, h.z), hi.y - lo.y, Vector3(), c, Vector2(), !bottom);
}

// n-sided cylinder from a to b (any direction), optional caps.
void cyl(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r0, float r1, int n, const Color &col, bool caps = true) {
	Vector3 d = b - a;
	if (d.length_squared() < 1e-10f) {
		return;
	}
	d = d.normalized();
	Vector3 u = std::fabs(d.y) < 0.95f ? d.cross(Vector3(0, 1, 0)) : d.cross(Vector3(1, 0, 0));
	u = u.normalized();
	const Vector3 w = d.cross(u).normalized();
	const Vector3 ctr = (a + b) * 0.5f;
	for (int i = 0; i < n; ++i) {
		const float t0 = 2.0f * PI_F * static_cast<float>(i) / static_cast<float>(n);
		const float t1 = 2.0f * PI_F * static_cast<float>(i + 1) / static_cast<float>(n);
		const Vector3 e0 = u * std::cos(t0) + w * std::sin(t0), e1 = u * std::cos(t1) + w * std::sin(t1);
		if (r1 > 1e-4f) {
			mb.quad(a + e0 * r0, a + e1 * r0, b + e1 * r1, b + e0 * r1, ctr, col, Vector2());
		} else {
			mb.tri(a + e0 * r0, a + e1 * r0, b, ctr, col, Vector2());
		}
		if (caps) {
			mb.tri(a, a + e1 * r0, a + e0 * r0, b, col, Vector2());
			if (r1 > 1e-4f) {
				mb.tri(b, b + e0 * r1, b + e1 * r1, a, col, Vector2());
			}
		}
	}
}

// Square-section beam from a to b (half thickness r).
void beam(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, float r, const Color &c) { mb.limb(a, b, r, r, c, Vector2()); }

// One-sided quad facing `out` (stencils, panes, seams): corners p, p+u, p+u+v, p+v.
void face(MeshBuilder &mb, const Vector3 &p, const Vector3 &u, const Vector3 &v, const Vector3 &out, const Color &c) {
	const Vector3 ctr = p + (u + v) * 0.5f - out * 0.1f;
	mb.quad(p, p + u, p + u + v, p + v, ctr, c, Vector2());
}

// A sandbag: pillow turned by yaw, bottom centre b.
void sandbag(MeshBuilder &mb, const Vector3 &b, float yaw, float hl, float hw, float ht, uint32_t h) {
	const float cs = std::cos(yaw), sn = std::sin(yaw);
	auto P = [&](float x, float y, float z) { return b + Vector3(x * cs + z * sn, y, -x * sn + z * cs); };
	const Color col = vary(C_BAG[h % 3], h * 7u + 1u, 0.07f);
	const Vector3 k[8] = { P(-hl, 0, -hw), P(hl, 0, -hw), P(hl, 0, hw), P(-hl, 0, hw), P(-hl * 0.86f, ht, -hw * 0.75f), P(hl * 0.86f, ht, -hw * 0.75f),
		P(hl * 0.86f, ht, hw * 0.75f), P(-hl * 0.86f, ht, hw * 0.75f) };
	mb.hex(k, col, Vector2(), true);
}

// Ring of sandbags round (0, y, 0): `rows` courses, bricked.
void bag_ring(MeshBuilder &mb, float y, float r, int rows, int per_row, uint32_t seed) {
	for (int row = 0; row < rows; ++row) {
		const float rr = r - 0.02f * static_cast<float>(row);
		const float off = (row & 1) ? 0.5f : 0.0f;
		for (int i = 0; i < per_row; ++i) {
			const float a = 2.0f * PI_F * (static_cast<float>(i) + off) / static_cast<float>(per_row);
			const uint32_t h = seed + static_cast<uint32_t>(row * 37 + i);
			const float hl = PI_F * rr / static_cast<float>(per_row) + 0.02f;
			sandbag(mb, Vector3(std::cos(a) * rr, y + 0.17f * static_cast<float>(row), std::sin(a) * rr), -a + PI_F * 0.5f + (h01(h) - 0.5f) * 0.1f, hl, 0.14f, 0.18f, h);
		}
	}
}

// Ladder: two stiles from a to b (bottom / top centre), rungs every `pitch`, width 2 * hw along `side`.
void ladder(MeshBuilder &mb, const Vector3 &a, const Vector3 &b, const Vector3 &side, float hw, float r, float pitch, const Color &c) {
	beam(mb, a - side * hw, b - side * hw, r, c);
	beam(mb, a + side * hw, b + side * hw, r, c);
	const int n = std::max(1, static_cast<int>((b - a).length() / pitch));
	for (int i = 1; i < n; ++i) {
		const Vector3 p = a.lerp(b, static_cast<float>(i) / static_cast<float>(n));
		beam(mb, p - side * hw, p + side * hw, r * 0.6f, c);
	}
}

// Hazard stripes (alternating dark / colour) on a face: p origin, u along, v up, n stripes.
void hazard(MeshBuilder &mb, const Vector3 &p, const Vector3 &u, const Vector3 &v, const Vector3 &out, int n, const Color &c) {
	for (int i = 0; i < n; ++i) {
		face(mb, p + u * (static_cast<float>(i) / n) + out * 0.004f, u / static_cast<float>(n), v, out, (i & 1) ? C_HAZ_DK : c);
	}
}

} // namespace

void ground_ao(MeshBuilder &mb, float y0, float y1, float k) {
	const int64_t n = mb.v.size();
	Color *c = mb.c.ptrw();
	const Vector3 *v = mb.v.ptr();
	for (int64_t i = 0; i < n; ++i) {
		const float t = std::clamp((v[i].y - y0) / (y1 - y0), 0.0f, 1.0f);
		const float f = k + (1.0f - k) * t * t * (3.0f - 2.0f * t);
		c[i] = Color(c[i].r * f, c[i].g * f, c[i].b * f, c[i].a);
	}
}

// ------------------------------------------------------------------ MG tower
void sponson(MeshBuilder &mb, const Vector3 &to, float y) {
	const Vector3 flat(to.x, 0.0f, to.z);
	const float len = flat.length();
	if (len < 0.1f) {
		return;
	}
	const Vector3 dir = flat / len, side = Vector3(-dir.z, 0.0f, dir.x) * 0.45f, up(0, 1, 0);
	const Vector3 p = -side + Vector3(0, y, 0);
	face(mb, p, flat, side * 2.0f, up, C_STEEL); // deck plate, top
	face(mb, p - Vector3(0, 0.06f, 0), side * 2.0f, flat, -up, C_DARK); // underside
	for (float sg : { -1.0f, 1.0f }) {
		const Vector3 e = side * sg;
		beam(mb, e + Vector3(0, y - 0.03f, 0), e + flat + Vector3(0, y - 0.03f, 0), 0.05f, C_DARK); // stringer
		beam(mb, e + Vector3(0, y + 0.95f, 0), e + flat * 0.62f + Vector3(0, y + 0.95f, 0), 0.025f, C_STEEL); // hand rail
		for (float t : { 0.0f, 0.31f, 0.62f }) {
			beam(mb, e + flat * t + Vector3(0, y, 0), e + flat * t + Vector3(0, y + 0.95f, 0), 0.022f, C_STEEL);
		}
		// Strut from the wall face, well below the deck, out to under the stand.
		beam(mb, e + flat * 0.62f + Vector3(0, y - 1.5f, 0), e + flat * 0.08f + Vector3(0, y - 0.06f, 0), 0.04f, C_STEEL);
	}
}

void mg_tower(MeshBuilder &mb, bool ow, float deck, float leg, float base, float piv, uint32_t seed) {
	const Color leg_c = ow ? C_STEEL : C_TIMBER;
	const float lw = ow ? 0.05f : 0.08f;
	const float splay = ow ? 0.0f : 0.1f;
	const float top_y = deck - 0.14f;
	auto leg_at = [&](float sx, float sz, float y) {
		const float t = std::clamp((y - base) / std::max(top_y - base, 0.01f), 0.0f, 1.0f);
		const float s = leg * (1.0f + splay * (1.0f - t));
		return Vector3(sx * s, y, sz * s);
	};
	for (int i = 0; i < 4; ++i) {
		const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
		beam(mb, leg_at(sx, sz, base), leg_at(sx, sz, top_y), lw, vary(leg_c, seed + static_cast<uint32_t>(i), 0.08f));
		const Vector3 f = leg_at(sx, sz, base);
		if (base > 0.0f) {
			abox(mb, f + Vector3(-0.11f, 0, -0.11f), f + Vector3(0.11f, 0.03f, 0.11f), C_DARK); // base plate
		} else {
			abox(mb, f + Vector3(-0.2f, -0.2f, -0.2f), f + Vector3(0.2f, 0.12f, 0.2f), vary(C_CONC, seed + 9u + i, 0.05f)); // footing
			abox(mb, f + Vector3(-0.1f, 0.12f, -0.1f), f + Vector3(0.1f, 0.16f, 0.1f), C_DARK); // shoe
		}
	}
	if (!ow) {
		// X-braces (steel) on all four faces, a timber ring beam, a ladder up the back (+Z).
		const float y0 = 0.35f, y1 = top_y - 0.25f, ym = deck * 0.45f;
		for (int side = 0; side < 4; ++side) {
			auto P = [&](float t, float y) {
				const float sgn = side < 2 ? (side == 0 ? -1.0f : 1.0f) : (side == 2 ? -1.0f : 1.0f);
				return side < 2 ? leg_at(t, sgn, y) : leg_at(sgn, t, y);
			};
			const Vector3 in_off = side < 2 ? Vector3(0, 0, side == 0 ? -0.09f : 0.09f) : Vector3(side == 2 ? -0.09f : 0.09f, 0, 0);
			beam(mb, P(-1.0f, y0) + in_off, P(1.0f, ym) + in_off, 0.03f, C_STEEL);
			beam(mb, P(1.0f, y0) + in_off, P(-1.0f, ym) + in_off, 0.03f, C_STEEL);
			beam(mb, P(-1.0f, ym) + in_off, P(1.0f, y1) + in_off, 0.03f, C_STEEL);
			beam(mb, P(1.0f, ym) + in_off, P(-1.0f, y1) + in_off, 0.03f, C_STEEL);
			beam(mb, P(-1.08f, ym) + in_off * 0.6f, P(1.08f, ym) + in_off * 0.6f, 0.05f, vary(C_TIMBER, seed + 20u + side, 0.06f));
		}
		ladder(mb, Vector3(0, 0.0f, leg + 0.42f), Vector3(0, deck + 0.5f, leg + 0.3f), Vector3(1, 0, 0), 0.22f, 0.025f, 0.3f, C_TIMBER_LT);
	} else {
		const float yb = base + (deck - base) * 0.55f;
		for (float z : { -leg, leg }) {
			beam(mb, Vector3(-leg - 0.05f, yb, z), Vector3(leg + 0.05f, yb, z), 0.04f, C_STEEL);
			beam(mb, Vector3(-leg, base + 0.15f, z), Vector3(leg, yb, z), 0.025f, C_STEEL);
		}
		for (float x : { -leg, leg }) {
			beam(mb, Vector3(x, yb, -leg), Vector3(x, yb, leg), 0.035f, C_STEEL);
		}
		// Steps up from the walkway side (+X inside is unknown here: short ladder on +Z).
		ladder(mb, Vector3(0, base, leg + 0.12f), Vector3(0, deck, leg + 0.06f), Vector3(1, 0, 0), 0.18f, 0.02f, 0.3f, C_GALV);
	}
	// Deck: joists and planks (steel chequer plate on the wall stand).
	const float ds = (ow ? 1.84f : std::max(leg * 2.0f + 0.36f, 1.96f)) * 0.5f;
	if (ow) {
		abox(mb, Vector3(-ds, deck - 0.14f, -ds), Vector3(ds, deck, ds), C_STEEL, true);
		for (int k = 0; k < 6; ++k) {
			const float z = -ds + 0.15f + k * (2.0f * ds - 0.3f) / 5.0f;
			face(mb, Vector3(-ds + 0.05f, deck + 0.002f, z), Vector3(2.0f * ds - 0.1f, 0, 0), Vector3(0, 0, 0.02f), Vector3(0, 1, 0), C_DARK);
		}
	} else {
		for (float z : { -ds + 0.12f, ds - 0.12f }) {
			abox(mb, Vector3(-ds, deck - 0.3f, z - 0.06f), Vector3(ds, deck - 0.12f, z + 0.06f), C_TIMBER, true);
		}
		const int np = 7;
		for (int k = 0; k < np; ++k) {
			const float z0 = -ds + 2.0f * ds * static_cast<float>(k) / np, z1 = -ds + 2.0f * ds * static_cast<float>(k + 1) / np - 0.015f;
			const float over = (h01(seed + 40u + k) - 0.5f) * 0.08f;
			abox(mb, Vector3(-ds - 0.04f + over, deck - 0.12f, z0), Vector3(ds + 0.04f + over, deck, z1), vary(C_PLANK, seed + 50u + k, 0.1f), true);
		}
	}
	// Sandbag parapet: three courses of single bags.
	bag_ring(mb, deck, ow ? 0.79f : 0.84f, 3, 10, seed * 13u + 5u);
	// Junction box where the power cable lands (attach_point), conduit up to the deck.
	abox(mb, Vector3(leg - 0.02f, deck - 0.43f, leg + 0.03f), Vector3(leg + 0.22f, deck - 0.13f, leg + 0.17f), C_OLIVE);
	face(mb, Vector3(leg + 0.04f, deck - 0.24f, leg + 0.172f), Vector3(0.1f, 0, 0), Vector3(0, 0.05f, 0), Vector3(0, 0, 1), C_SODIUM); // warning label
	cyl(mb, Vector3(leg + 0.1f, deck - 0.2f, leg + 0.1f), Vector3(leg + 0.1f, deck + 0.3f, leg + 0.1f), 0.025f, 0.025f, 5, C_CABLE, false);
	// Pintle on a base plate.
	abox(mb, Vector3(-0.16f, deck, -0.16f), Vector3(0.16f, deck + 0.03f, 0.16f), C_DARK);
	cyl(mb, Vector3(0, deck + 0.03f, 0), Vector3(0, deck + piv, 0), 0.1f, 0.07f, 8, C_DARK);
	// Ammo boxes stacked against the parapet inside.
	abox(mb, Vector3(-0.62f, deck, -0.2f), Vector3(-0.36f, deck + 0.16f, 0.12f), C_OLIVE_DK);
	abox(mb, Vector3(-0.6f, deck + 0.16f, -0.16f), Vector3(-0.38f, deck + 0.3f, 0.1f), C_OLIVE);
}

void mg_gun(MeshBuilder &mb, float ga, float gb) {
	abox(mb, Vector3(-0.1f, -0.1f, -0.35f), Vector3(0.1f, 0.1f, 0.25f), C_DARK, true); // receiver
	abox(mb, Vector3(-0.07f, 0.1f, -0.25f), Vector3(0.07f, 0.13f, 0.1f), C_STEEL); // feed cover
	beam(mb, Vector3(0, 0.17f, -0.2f), Vector3(0, 0.17f, 0.05f), 0.012f, C_DARK); // carry handle
	abox(mb, Vector3(-0.375f, -0.19f, -0.4f), Vector3(0.375f, 0.26f, -0.36f), C_OLIVE, true); // shield
	abox(mb, Vector3(-0.39f, 0.24f, -0.41f), Vector3(0.39f, 0.27f, -0.35f), C_OLIVE_DK); // shield rim
	abox(mb, Vector3(0.1f, -0.12f, -0.07f), Vector3(0.26f, 0.02f, 0.17f), C_OLIVE); // ammo can
	face(mb, Vector3(0.261f, -0.08f, -0.03f), Vector3(0, 0, 0.16f), Vector3(0, 0.03f, 0), Vector3(1, 0, 0), C_SODIUM);
	abox(mb, Vector3(-0.1f, -0.08f, 0.24f), Vector3(0.1f, 0.08f, 0.32f), C_DARK); // back plate
	for (int g = 0; g < 2; ++g) {
		const float x = g ? 0.075f : -0.075f;
		abox(mb, Vector3(x - 0.02f, ga - 0.075f, gb - 0.04f), Vector3(x + 0.02f, ga + 0.055f, gb), C_DARK); // spade grips
	}
	cyl(mb, Vector3(0, 0, -0.35f), Vector3(0, 0, -0.7f), 0.05f, 0.05f, 8, C_STEEL, false); // barrel jacket
	cyl(mb, Vector3(0, 0, -0.7f), Vector3(0, 0, -1.1f), 0.035f, 0.035f, 8, C_DARK, false); // barrel
	cyl(mb, Vector3(0, 0, -1.1f), Vector3(0, 0, -1.22f), 0.05f, 0.045f, 8, C_DARK); // flash hider
	abox(mb, Vector3(-0.008f, 0.035f, -1.05f), Vector3(0.008f, 0.09f, -1.02f), C_DARK); // front sight
}

void mg_lamp_bracket(MeshBuilder &mb) { abox(mb, Vector3(0.33f, 0.0f, -0.13f), Vector3(0.39f, 0.4f, -0.07f), C_DARK); }

void mg_lamp(MeshBuilder &mb) {
	cyl(mb, Vector3(0, 0, 0.2f), Vector3(0, 0, -0.08f), 0.12f, 0.16f, 12, C_DARK);
	cyl(mb, Vector3(0, 0, -0.08f), Vector3(0, 0, -0.11f), 0.17f, 0.17f, 12, C_STEEL); // bezel
	for (int k = 0; k < 3; ++k) { // cooling fins on the back
		cyl(mb, Vector3(0, 0, 0.06f + k * 0.05f), Vector3(0, 0, 0.08f + k * 0.05f), 0.15f - k * 0.01f, 0.15f - k * 0.01f, 12, C_STEEL, false);
	}
	face(mb, Vector3(-0.1f, -0.1f, -0.112f), Vector3(0.2f, 0, 0), Vector3(0, 0.2f, 0), Vector3(0, 0, -1), hx(0xD9D6C8)); // lens
	beam(mb, Vector3(-0.17f, 0, 0), Vector3(0.17f, 0, 0), 0.02f, C_DARK); // yoke pin
}

// ------------------------------------------------------------------ gate
void gate_frame(MeshBuilder &mb) {
	for (float z : { -0.95f, 0.95f }) {
		abox(mb, Vector3(-0.26f, -0.3f, z - 0.26f), Vector3(0.26f, 0.06f, z + 0.26f), C_CONC); // footing
		abox(mb, Vector3(-0.11f, 0.06f, z - 0.11f), Vector3(0.11f, 2.2f, z + 0.11f), C_STEEL); // post
		abox(mb, Vector3(-0.14f, 2.2f, z - 0.14f), Vector3(0.14f, 2.25f, z + 0.14f), C_DARK); // cap
		hazard(mb, Vector3(-0.112f, 0.06f, z - 0.11f), Vector3(0, 0.6f, 0), Vector3(0, 0, 0.22f), Vector3(-1, 0, 0), 4, C_SODIUM);
		hazard(mb, Vector3(0.112f, 0.06f, z - 0.11f), Vector3(0, 0.6f, 0), Vector3(0, 0, 0.22f), Vector3(1, 0, 0), 4, C_SODIUM);
	}
	// Motor housing with vents beside the hinge post, a cable conduit, an amber warning lamp.
	abox(mb, Vector3(0.12f, 0.06f, 0.8f), Vector3(0.44f, 0.62f, 1.12f), C_OLIVE);
	for (int k = 0; k < 4; ++k) {
		face(mb, Vector3(0.441f, 0.3f + k * 0.06f, 0.86f), Vector3(0, 0, 0.2f), Vector3(0, 0.025f, 0), Vector3(1, 0, 0), C_OLIVE_DK);
	}
	cyl(mb, Vector3(0.28f, 0.62f, 0.95f), Vector3(0.28f, 2.1f, 0.95f), 0.025f, 0.025f, 5, C_CABLE, false);
	cyl(mb, Vector3(0, 2.25f, 0.95f), Vector3(0, 2.33f, 0.95f), 0.07f, 0.07f, 8, C_DARK);
	cyl(mb, Vector3(0, 2.33f, 0.95f), Vector3(0, 2.45f, 0.95f), 0.06f, 0.045f, 8, C_SODIUM); // lamp dome
	// Kerb stones across the opening.
	abox(mb, Vector3(-0.2f, -0.1f, -0.84f), Vector3(0.2f, 0.04f, 0.84f), C_CONC_LT);
}

void gate_leaf(MeshBuilder &mb, int tier) {
	const float L = 1.76f, y0 = 0.18f, y1 = 1.75f;
	if (tier >= 3) {
		// Upgraded gates: the bars are closed with steel sheet, then plate, then a blast door.
		const float th = tier >= 7 ? 0.09f : (tier >= 5 ? 0.06f : 0.025f);
		const float top = tier >= 5 ? 2.25f : y1 + 0.12f;
		const Color plate = tier >= 7 ? hx(0x7C7A73) : (tier >= 5 ? hx(0x4A4F45) : C_OLIVE);
		abox(mb, Vector3(-th, y0 - 0.06f, -L + 0.02f), Vector3(th, top, -0.03f), vary(plate, 11u + static_cast<uint32_t>(tier), 0.05f), true);
		// Horizontal ribs on both faces (more on heavier tiers), hinges, a sign plate.
		const int ribs = tier >= 5 ? 4 : 2;
		for (int i = 0; i < ribs; ++i) {
			const float y = y0 + (top - y0) * (static_cast<float>(i) + 0.5f) / static_cast<float>(ribs);
			abox(mb, Vector3(-th - 0.035f, y - 0.05f, -L + 0.05f), Vector3(th + 0.035f, y + 0.05f, -0.06f), C_DARK);
		}
		abox(mb, Vector3(-th - 0.02f, y0 - 0.06f, -L + 0.02f), Vector3(th + 0.02f, top, -L + 0.12f), C_DARK); // lock stile
		for (float y : { 0.4f, top - 0.35f }) {
			abox(mb, Vector3(-th - 0.06f, y - 0.07f, -0.08f), Vector3(th + 0.06f, y + 0.07f, 0.04f), C_DARK);
		}
		if (tier >= 7) { // hazard band along the foot of the blast door
			for (int k = 0; k < 8; ++k) {
				const float z0 = -0.08f - (L - 0.16f) * static_cast<float>(k) / 8.0f, z1 = z0 - (L - 0.16f) / 8.0f;
				const Color c = k % 2 == 0 ? hx(0xF2A33A) : hx(0x15191C);
				face(mb, Vector3(th + 0.002f, y0, z0), Vector3(0, 0, z1 - z0), Vector3(0, 0.16f, 0), Vector3(1, 0, 0), c);
				face(mb, Vector3(-th - 0.002f, y0, z1), Vector3(0, 0, z0 - z1), Vector3(0, 0.16f, 0), Vector3(-1, 0, 0), c);
			}
		}
		face(mb, Vector3(th + 0.003f, 1.1f, -1.15f), Vector3(0, 0, 0.36f), Vector3(0, 0.24f, 0), Vector3(1, 0, 0), hx(0xD9D3C2));
		face(mb, Vector3(-th - 0.003f, 1.1f, -0.79f), Vector3(0, 0, -0.36f), Vector3(0, 0.24f, 0), Vector3(-1, 0, 0), hx(0xD9D3C2));
		return;
	}
	// Frame: rails and stiles (box section), a diagonal brace.
	beam(mb, Vector3(0, y0, -0.02f), Vector3(0, y0, -L), 0.04f, C_OLIVE);
	beam(mb, Vector3(0, y1, -0.02f), Vector3(0, y1, -L), 0.04f, C_OLIVE);
	beam(mb, Vector3(0, 0.97f, -0.02f), Vector3(0, 0.97f, -L), 0.03f, C_OLIVE);
	beam(mb, Vector3(0, y0 - 0.04f, -0.04f), Vector3(0, y1 + 0.04f, -0.04f), 0.04f, C_OLIVE);
	beam(mb, Vector3(0, y0 - 0.04f, -L), Vector3(0, y1 + 0.04f, -L), 0.04f, C_OLIVE);
	beam(mb, Vector3(0, y0 + 0.05f, -0.1f), Vector3(0, y1 - 0.05f, -L + 0.08f), 0.03f, C_DARK);
	// Lower anti-climb sheet, upper bars.
	abox(mb, Vector3(-0.015f, y0, -L + 0.03f), Vector3(0.015f, 0.95f, -0.05f), vary(C_OLIVE, 3u, 0.06f), true);
	const int nb = 13;
	for (int i = 1; i < nb; ++i) {
		const float z = -0.04f - (L - 0.04f) * static_cast<float>(i) / nb;
		beam(mb, Vector3(0, 0.97f, z), Vector3(0, y1 + 0.18f, z), 0.012f, C_DARK);
	}
	// Hinges, a rust patch, a small sign plate (Bone on Flare-free dark).
	for (float y : { 0.4f, 1.5f }) {
		abox(mb, Vector3(-0.06f, y - 0.05f, -0.06f), Vector3(0.06f, y + 0.05f, 0.04f), C_DARK);
	}
	face(mb, Vector3(0.017f, 0.25f, -1.4f), Vector3(0, 0, 0.5f), Vector3(0, 0.35f, 0), Vector3(1, 0, 0), C_RUST);
	face(mb, Vector3(0.018f, 0.5f, -1.15f), Vector3(0, 0, 0.36f), Vector3(0, 0.24f, 0), Vector3(1, 0, 0), hx(0xD9D3C2));
	face(mb, Vector3(-0.018f, 0.5f, -0.79f), Vector3(0, 0, -0.36f), Vector3(0, 0.24f, 0), Vector3(-1, 0, 0), hx(0xD9D3C2));
}

// ------------------------------------------------------------------ house
void house(MeshBuilder &mb, MeshBuilder &glass, float wx, float wz, float roof_h, const Color &wall, const Color &roof, uint32_t seed) {
	const float hx2 = wx * 0.5f - 0.2f, hz2 = wz * 0.5f - 0.2f; // wall half sizes
	const float wh = 2.8f;
	const Color plinth = vary(C_CONC, seed, 0.06f);
	abox(mb, Vector3(-hx2 - 0.06f, -0.4f, -hz2 - 0.06f), Vector3(hx2 + 0.06f, 0.4f, hz2 + 0.06f), plinth);
	abox(mb, Vector3(-hx2, 0.4f, -hz2), Vector3(hx2, wh, hz2), wall);
	// Gables (ridge along Z).
	const float ov = 0.3f; // roof overhang
	for (float sz : { -1.0f, 1.0f }) {
		const float z = sz * hz2;
		mb.tri(Vector3(-hx2, wh, z), Vector3(hx2, wh, z), Vector3(0, wh + roof_h * (hx2 / (hx2 + ov)), z), Vector3(0, wh, 0), wall, Vector2());
	}
	// Roof: two slabs from the eaves to the ridge, banded into tile courses; a ridge cap.
	const float ex = hx2 + ov, ey = wh - 0.05f, ry = wh + roof_h, zz = hz2 + ov;
	const int courses = std::max(4, static_cast<int>(std::sqrt(ex * ex + roof_h * roof_h) / 0.32f));
	for (float sx : { -1.0f, 1.0f }) {
		for (int k = 0; k < courses; ++k) {
			const float t0 = static_cast<float>(k) / courses, t1 = static_cast<float>(k + 1) / courses;
			const Vector3 a(sx * ex * (1.0f - t0), ey + (ry - ey) * t0, -zz), b(sx * ex * (1.0f - t1), ey + (ry - ey) * t1, -zz);
			const Color cc = vary(roof, seed * 31u + static_cast<uint32_t>(k) * 7u + (sx > 0 ? 3u : 0u), 0.07f);
			// Each course slightly overlaps the next (a lip catches light like tiles).
			mb.quad(a, b + Vector3(0, 0.03f, 0), b + Vector3(0, 0.03f, 2.0f * zz), a + Vector3(0, 0, 2.0f * zz), Vector3(0, ry - 2.0f, 0), cc, Vector2());
		}
		// Underside / fascia so the overhang has thickness.
		mb.quad(Vector3(sx * ex, ey, -zz), Vector3(sx * ex, ey - 0.16f, -zz), Vector3(sx * ex, ey - 0.16f, zz), Vector3(sx * ex, ey, zz), Vector3(0, ey, 0), hx(0x3A3632), Vector2());
		// Gutter and a downpipe.
		cyl(mb, Vector3(sx * (ex + 0.05f), ey - 0.1f, -zz), Vector3(sx * (ex + 0.05f), ey - 0.1f, zz), 0.06f, 0.06f, 5, hx(0x55585A), false);
		const float pz = (h01(seed + (sx > 0 ? 5u : 9u)) < 0.5f ? -1.0f : 1.0f) * (zz - 0.15f);
		cyl(mb, Vector3(sx * (ex + 0.05f), ey - 0.1f, pz), Vector3(sx * (hx2 + 0.06f), 0.1f, pz), 0.04f, 0.04f, 5, hx(0x55585A), false);
	}
	for (float sz : { -1.0f, 1.0f }) { // gable end boards
		mb.quad(Vector3(-ex, ey, sz * zz), Vector3(0, ry + 0.02f, sz * zz), Vector3(0, ry - 0.14f, sz * zz), Vector3(-ex, ey - 0.16f, sz * zz), Vector3(0, ey, 0), hx(0x3A3632), Vector2());
		mb.quad(Vector3(ex, ey, sz * zz), Vector3(0, ry + 0.02f, sz * zz), Vector3(0, ry - 0.14f, sz * zz), Vector3(ex, ey - 0.16f, sz * zz), Vector3(0, ey, 0), hx(0x3A3632), Vector2());
	}
	beam(mb, Vector3(0, ry + 0.03f, -zz), Vector3(0, ry + 0.03f, zz), 0.07f, vary(roof, seed + 77u, 0.15f) * 0.8f);
	// Chimney (brick) through the roof near the ridge.
	{
		const float cz = (h01(seed + 11u) - 0.5f) * wz * 0.5f, cx = (h01(seed + 12u) < 0.5f ? -1.0f : 1.0f) * ex * 0.3f;
		const Color brick = vary(hx(0x6A3E30), seed + 13u, 0.08f);
		abox(mb, Vector3(cx - 0.25f, wh + roof_h * 0.3f, cz - 0.25f), Vector3(cx + 0.25f, ry + 0.6f, cz + 0.25f), brick);
		abox(mb, Vector3(cx - 0.29f, ry + 0.6f, cz - 0.29f), Vector3(cx + 0.29f, ry + 0.68f, cz + 0.29f), C_CONC);
		face(mb, Vector3(cx - 0.12f, ry + 0.681f, cz - 0.12f), Vector3(0.24f, 0, 0), Vector3(0, 0, 0.24f), Vector3(0, 1, 0), hx(0x141414));
	}
	// Windows on the long sides: frame, sill, pane (glass batch); some boarded up.
	const int nwin = std::max(1, static_cast<int>((wz - 0.4f) / 2.0f));
	const Color frame = hx(0xB9B3A4), board = hx(0x6E5B40);
	for (float sx : { -1.0f, 1.0f }) {
		const Vector3 out(sx, 0, 0);
		const float x = sx * (hx2 + 0.005f);
		for (int i = 0; i < nwin; ++i) {
			const float z = -hz2 + (static_cast<float>(i) + 0.5f) * (2.0f * hz2) / static_cast<float>(nwin);
			const uint32_t h = seed * 97u + static_cast<uint32_t>(i) * 13u + (sx > 0 ? 1u : 0u);
			abox(mb, Vector3(x - 0.04f, 1.12f, z - 0.45f), Vector3(x + 0.04f, 1.18f, z + 0.45f), C_CONC_LT); // sill
			abox(mb, Vector3(x - 0.03f, 1.18f, z - 0.42f), Vector3(x + 0.03f, 2.12f, z - 0.36f), frame);
			abox(mb, Vector3(x - 0.03f, 1.18f, z + 0.36f), Vector3(x + 0.03f, 2.12f, z + 0.42f), frame);
			abox(mb, Vector3(x - 0.03f, 2.06f, z - 0.42f), Vector3(x + 0.03f, 2.12f, z + 0.42f), frame);
			abox(mb, Vector3(x - 0.02f, 1.62f, z - 0.36f), Vector3(x + 0.02f, 1.66f, z + 0.36f), frame); // transom
			face(glass, Vector3(x + sx * 0.005f, 1.18f, z - 0.36f), Vector3(0, 0, 0.72f), Vector3(0, 0.88f, 0), out, Color(1, 1, 1));
			if (h01(h) < 0.35f) { // boarded up
				for (int b = 0; b < 3; ++b) {
					const float y = 1.3f + b * 0.28f + (h01(h + b) - 0.5f) * 0.06f;
					const float tilt = (h01(h + 7u + b) - 0.5f) * 0.18f;
					abox(mb, Vector3(x + sx * 0.03f - 0.02f, y - 0.07f + tilt, z - 0.5f), Vector3(x + sx * 0.03f + 0.02f, y + 0.07f - tilt, z + 0.5f), vary(board, h + b, 0.12f));
				}
			}
		}
	}
	// Door on the +Z gable with a frame, step and a small porch roof.
	{
		const float z = hz2 + 0.005f, dx = (h01(seed + 21u) - 0.5f) * (hx2 - 0.7f);
		abox(mb, Vector3(dx - 0.5f, 0.4f, z - 0.03f), Vector3(dx + 0.5f, 2.3f, z + 0.04f), frame);
		abox(mb, Vector3(dx - 0.42f, 0.4f, z + 0.04f), Vector3(dx + 0.42f, 2.22f, z + 0.07f), vary(hx(0x4E3A2A), seed + 22u, 0.12f));
		abox(mb, Vector3(dx + 0.25f, 1.2f, z + 0.07f), Vector3(dx + 0.31f, 1.26f, z + 0.11f), C_DARK); // handle
		abox(mb, Vector3(dx - 0.6f, 0.0f, z), Vector3(dx + 0.6f, 0.3f, z + 0.5f), C_CONC_LT); // step
		abox(mb, Vector3(dx - 0.7f, 2.45f, z), Vector3(dx + 0.7f, 2.52f, z + 0.7f), vary(roof, seed + 23u, 0.1f)); // porch roof
	}
	// Props: a rain barrel by a downpipe, a woodpile or bins against the -Z gable.
	{
		const float bx = (h01(seed + 31u) < 0.5f ? -1.0f : 1.0f) * (hx2 + 0.35f);
		cyl(mb, Vector3(bx, 0.0f, hz2 - 0.4f), Vector3(bx, 0.85f, hz2 - 0.4f), 0.3f, 0.3f, 10, vary(hx(0x3F4A3C), seed + 32u, 0.1f));
		if (h01(seed + 33u) < 0.5f) {
			for (int k = 0; k < 6; ++k) {
				const float y = 0.1f + (k / 3) * 0.2f, x = -0.6f + (k % 3) * 0.22f + (k / 3) * 0.11f;
				cyl(mb, Vector3(x, y, -hz2 - 0.1f), Vector3(x, y, -hz2 - 0.7f), 0.1f, 0.1f, 6, vary(C_TIMBER_LT, seed + 40u + k, 0.15f));
			}
		} else {
			abox(mb, Vector3(-0.9f, 0.0f, -hz2 - 0.75f), Vector3(-0.3f, 1.0f, -hz2 - 0.15f), vary(hx(0x3E4A44), seed + 41u, 0.08f));
			abox(mb, Vector3(-0.2f, 0.0f, -hz2 - 0.75f), Vector3(0.4f, 1.0f, -hz2 - 0.15f), vary(hx(0x5A4E3A), seed + 42u, 0.08f));
		}
	}
	ground_ao(mb, 0.0f, 1.0f, 0.62f);
}

// ------------------------------------------------------------------ power, storage, water
void petrol_station(MeshBuilder &mb, MeshBuilder &glass, uint32_t seed) {
	const Color wall = vary(hx(0x9A9484), seed, 0.06f), trim = hx(0x7A3A28), dirty = hx(0xA9A597);
	// Shop: x +-5.4, z -4.8 .. -1.3.
	const float zf = -1.3f, zb = -4.8f, w = 5.4f, h = 3.1f;
	abox(mb, Vector3(-w - 0.1f, -0.4f, zb - 0.1f), Vector3(w + 0.1f, 0.12f, zf + 0.5f), C_CONC); // slab and pavement
	abox(mb, Vector3(-w, 0.12f, zb), Vector3(w, h, zf), wall);
	abox(mb, Vector3(-w - 0.12f, h, zb - 0.12f), Vector3(w + 0.12f, h + 0.42f, zf + 0.12f), trim); // parapet band
	abox(mb, Vector3(-w + 0.1f, h + 0.36f, zb + 0.1f), Vector3(w - 0.1f, h + 0.44f, zf - 0.1f), C_CONC); // roof gravel
	abox(mb, Vector3(1.6f, h + 0.44f, -3.9f), Vector3(2.9f, h + 1.15f, -2.9f), C_GALV); // air conditioner
	cyl(mb, Vector3(2.25f, h + 1.15f, -3.4f), Vector3(2.25f, h + 1.2f, -3.4f), 0.42f, 0.42f, 10, C_DARK);
	cyl(mb, Vector3(-3.4f, h + 0.4f, -4.0f), Vector3(-3.4f, h + 1.1f, -4.0f), 0.12f, 0.12f, 6, C_TIN); // vent
	const Vector3 out(0, 0, 1);
	for (int i = 0; i < 4; ++i) { // shop windows: some boarded up
		const float x = -4.9f + 1.75f * static_cast<float>(i) + (i > 1 ? 1.5f : 0.0f);
		abox(mb, Vector3(x - 0.06f, 0.55f, zf - 0.02f), Vector3(x + 1.61f, 2.5f, zf + 0.05f), C_DARK);
		face(glass, Vector3(x, 0.62f, zf + 0.06f), Vector3(1.55f, 0, 0), Vector3(0, 1.8f, 0), out, Color(1, 1, 1));
		if (h01(seed + 50u + static_cast<uint32_t>(i)) < 0.5f) {
			for (int b = 0; b < 4; ++b) {
				const float y = 0.8f + 0.45f * static_cast<float>(b), t = (h01(seed + static_cast<uint32_t>(i * 7 + b)) - 0.5f) * 0.12f;
				abox(mb, Vector3(x - 0.1f, y - 0.1f + t, zf + 0.06f), Vector3(x + 1.65f, y + 0.12f + t, zf + 0.11f), vary(hx(0x6E5B40), seed + static_cast<uint32_t>(b + i * 5), 0.12f));
			}
		}
	}
	abox(mb, Vector3(-0.95f, 0.12f, zf), Vector3(0.35f, 2.5f, zf + 0.06f), C_DARK); // door, one leaf hanging open
	abox(mb, Vector3(-0.98f, 0.14f, zf + 0.05f), Vector3(-0.92f, 2.4f, zf + 0.65f), C_GALV);
	abox(mb, Vector3(w - 1.1f, 0.12f, zf + 0.06f), Vector3(w - 0.2f, 1.25f, zf + 0.46f), hx(0x4F6A78)); // ice box
	for (int k = 0; k < 4; ++k) { // tyre stack
		cyl(mb, Vector3(-w + 0.45f, 0.12f + 0.2f * k, zf + 0.42f), Vector3(-w + 0.45f, 0.3f + 0.2f * k, zf + 0.42f), 0.34f, 0.34f, 12, vary(hx(0x232322), seed + 60u + static_cast<uint32_t>(k), 0.15f));
	}
	// Canopy over the island and both lanes: two posts, a flat box with a coloured band.
	const float cy = 4.3f;
	for (const float x : { -1.55f, 1.55f }) {
		cyl(mb, Vector3(x, 0.0f, 2.0f), Vector3(x, cy, 2.0f), 0.16f, 0.16f, 8, dirty);
	}
	abox(mb, Vector3(-4.7f, cy, -0.5f), Vector3(4.7f, cy + 0.55f, 4.6f), dirty, true);
	abox(mb, Vector3(-4.74f, cy + 0.14f, -0.54f), Vector3(4.74f, cy + 0.36f, 4.64f), C_SODIUM * 0.72f);
	for (const float x : { -3.0f, 0.0f, 3.0f }) {
		abox(mb, Vector3(x - 0.5f, cy - 0.05f, 1.75f), Vector3(x + 0.5f, cy, 2.25f), hx(0x55585A), true); // dead strip lights
	}
	for (int k = 0; k < 3; ++k) { // leaves and grime on the roof
		const float x = -3.5f + 3.0f * static_cast<float>(k);
		abox(mb, Vector3(x, cy + 0.55f, 0.4f + k * 0.9f), Vector3(x + 1.6f, cy + 0.575f, 1.9f + k * 0.8f), hx(0x6B6A52));
	}
	// Pump island.
	abox(mb, Vector3(-1.95f, -0.1f, 1.45f), Vector3(1.95f, 0.18f, 2.55f), C_CONC_LT);
	for (const float x : { -0.75f, 0.75f }) {
		abox(mb, Vector3(x - 0.36f, 0.18f, 1.72f), Vector3(x + 0.36f, 1.75f, 2.28f), vary(trim, seed + static_cast<uint32_t>(x > 0), 0.1f));
		abox(mb, Vector3(x - 0.38f, 1.75f, 1.7f), Vector3(x + 0.38f, 1.95f, 2.3f), dirty);
		for (const float sz : { -1.0f, 1.0f }) {
			abox(mb, Vector3(x - 0.25f, 1.2f, 2.0f + sz * 0.285f - 0.015f), Vector3(x + 0.25f, 1.55f, 2.0f + sz * 0.285f + 0.015f), C_DARK); // display
			beam(mb, Vector3(x + 0.38f, 1.4f, 2.0f + sz * 0.15f), Vector3(x + 0.46f, 0.55f, 2.0f + sz * 0.25f), 0.03f, C_CABLE); // hose
			beam(mb, Vector3(x + 0.46f, 0.55f, 2.0f + sz * 0.25f), Vector3(x + 0.38f, 0.95f, 2.0f + sz * 0.12f), 0.03f, C_CABLE);
		}
	}
	for (const float x : { -1.8f, 1.8f }) { // bollards
		cyl(mb, Vector3(x, 0.18f, 2.0f), Vector3(x, 0.95f, 2.0f), 0.08f, 0.08f, 8, C_SODIUM * 0.8f);
	}
	for (const float x : { 3.0f, 3.9f }) { // tank covers in the forecourt
		cyl(mb, Vector3(x, 0.0f, 0.1f), Vector3(x, 0.05f, 0.1f), 0.32f, 0.32f, 12, C_STEEL);
	}
	// Price sign by the corner of the shop.
	cyl(mb, Vector3(5.6f, 0.0f, -0.85f), Vector3(5.6f, 5.6f, -0.85f), 0.1f, 0.1f, 8, C_GALV);
	abox(mb, Vector3(4.75f, 3.7f, -0.98f), Vector3(5.9f, 5.7f, -0.72f), trim, true);
	for (int k = 0; k < 3; ++k) {
		for (const float sz : { -1.0f, 1.0f }) {
			const float z = -0.85f + sz * 0.135f;
			abox(mb, Vector3(4.88f, 3.85f + 0.42f * k, z - 0.01f), Vector3(5.77f, 4.15f + 0.42f * k, z + 0.01f), C_DARK);
		}
	}
	abox(mb, Vector3(4.8f, 5.15f, -1.0f), Vector3(5.85f, 5.6f, -0.7f), C_SODIUM * 0.72f, true);
	ground_ao(mb, 0.0f, 1.0f, 0.65f);
}

// The buildings, by plot cell (2 m, corner at -18 / -14): hall u 1-9 v 1-5, cooling tower u 11-16 v 0-5,
// chimney u 2-3 v 9-10, coal heap u 5-10 v 10-12, switchyard u 13-16 v 9-12.
void coal_plant(MeshBuilder &mb, MeshBuilder &glass, uint32_t seed) {
	const Color brick = vary(hx(0x6B4A3C), seed, 0.06f), clad = hx(0x7C8285), clad_dk = hx(0x5C6164), coal = hx(0x1D1D1F);
	const Vector3 out(0, 0, 1);
	// Boiler house: tall, brick below, corrugated cladding above.
	abox(mb, Vector3(-16.0f, -0.6f, -12.0f), Vector3(-7.0f, 7.0f, -2.0f), brick);
	abox(mb, Vector3(-15.9f, 7.0f, -11.9f), Vector3(-7.1f, 19.0f, -2.1f), clad);
	abox(mb, Vector3(-16.1f, 19.0f, -12.1f), Vector3(-6.9f, 19.5f, -1.9f), clad_dk);
	for (int i = 0; i < 9; ++i) { // cladding ribs, some sheets gone rusty
		const float x = -15.4f + 1.0f * static_cast<float>(i);
		abox(mb, Vector3(x, 7.0f, -2.1f), Vector3(x + 0.12f, 19.0f, -2.02f), clad_dk);
		abox(mb, Vector3(x, 7.0f, -11.98f), Vector3(x + 0.12f, 19.0f, -11.9f), clad_dk);
		if (h01(seed + 90u + static_cast<uint32_t>(i)) < 0.45f) {
			const float y = 8.0f + 7.0f * h01(seed + 120u + static_cast<uint32_t>(i));
			face(mb, Vector3(x + 0.14f, y, -2.08f), Vector3(0.84f, 0, 0), Vector3(0, 3.2f, 0), out, vary(C_RUST, seed + static_cast<uint32_t>(i), 0.2f));
		}
	}
	for (const float y : { 9.0f, 14.0f }) { // window strips
		abox(mb, Vector3(-14.6f, y - 0.1f, -2.1f), Vector3(-8.4f, y + 1.9f, -2.04f), C_DARK);
		for (int i = 0; i < 6; ++i) {
			face(glass, Vector3(-14.5f + 1.02f * static_cast<float>(i), y, -2.02f), Vector3(0.94f, 0, 0), Vector3(0, 1.8f, 0), out, Color(1, 1, 1));
		}
	}
	for (const float x : { -14.0f, -11.5f, -9.0f }) { // roof ventilators
		cyl(mb, Vector3(x, 19.5f, -7.0f), Vector3(x, 20.6f, -7.0f), 0.55f, 0.55f, 10, C_GALV);
		cyl(mb, Vector3(x, 20.6f, -7.0f), Vector3(x, 21.0f, -7.0f), 0.8f, 0.2f, 10, C_TIN);
	}
	// Turbine hall: lower, a sawtooth roof, a row of tall windows and a big door.
	abox(mb, Vector3(-7.0f, -0.6f, -12.0f), Vector3(2.0f, 9.0f, -2.0f), vary(brick, seed + 3u, 0.05f));
	abox(mb, Vector3(-7.0f, 9.0f, -12.1f), Vector3(2.1f, 9.4f, -1.9f), C_CONC);
	for (int i = 0; i < 3; ++i) {
		const float x = -6.7f + 2.9f * static_cast<float>(i);
		const Vector3 k[8] = { Vector3(x, 9.4f, -11.6f), Vector3(x + 2.7f, 9.4f, -11.6f), Vector3(x + 2.7f, 9.4f, -2.4f), Vector3(x, 9.4f, -2.4f),
			Vector3(x, 11.0f, -11.6f), Vector3(x + 0.25f, 11.0f, -11.6f), Vector3(x + 0.25f, 11.0f, -2.4f), Vector3(x, 11.0f, -2.4f) };
		mb.hex(k, clad_dk, Vector2(), true);
	}
	for (int i = 0; i < 4; ++i) {
		const float x = -6.4f + 1.5f * static_cast<float>(i);
		abox(mb, Vector3(x - 0.08f, 2.9f, -2.0f), Vector3(x + 1.08f, 7.6f, -1.94f), C_DARK);
		face(glass, Vector3(x, 3.0f, -1.92f), Vector3(1.0f, 0, 0), Vector3(0, 4.5f, 0), out, Color(1, 1, 1));
		for (const float y : { 4.1f, 5.6f }) {
			abox(mb, Vector3(x, y, -1.94f), Vector3(x + 1.0f, y + 0.07f, -1.9f), C_STEEL);
		}
	}
	abox(mb, Vector3(-0.4f, 0.0f, -2.0f), Vector3(1.6f, 3.6f, -1.92f), C_GALV); // roller door
	hazard(mb, Vector3(-0.4f, 0.0f, -1.92f), Vector3(2.0f, 0, 0), Vector3(0, 0.25f, 0), out, 8, C_SODIUM * 0.8f);
	// Cooling tower: a waisted shell on slanted legs, open at the top.
	const Vector3 tc(10.0f, 0.0f, -8.0f);
	auto radius = [](float y) { // waist at 18 m
		const float t = (y - 18.0f) / 18.0f;
		return 3.7f * std::sqrt(1.0f + (t < 0.0f ? 1.25f : 2.4f) * t * t);
	};
	const int seg = 28;
	for (int i = 0; i < seg; ++i) {
		const float a = 2.0f * PI_F * static_cast<float>(i) / seg, b = a + ((i & 1) ? 1.0f : -1.0f) * 2.0f * PI_F / seg;
		beam(mb, tc + Vector3(std::cos(a) * 5.9f, -0.4f, std::sin(a) * 5.9f), tc + Vector3(std::cos(b) * 5.5f, 2.2f, std::sin(b) * 5.5f), 0.12f, C_CONC);
	}
	abox(mb, tc + Vector3(-4.6f, -0.3f, -4.6f), tc + Vector3(4.6f, 0.25f, 4.6f), hx(0x3A4446)); // basin
	const float ys[8] = { 2.2f, 5.5f, 9.0f, 12.5f, 16.0f, 19.0f, 22.0f, 25.0f };
	for (int k = 0; k < 7; ++k) {
		const float r0 = radius(ys[k]), r1 = radius(ys[k + 1]);
		cyl(mb, tc + Vector3(0, ys[k], 0), tc + Vector3(0, ys[k + 1], 0), r0, r1, seg, vary(C_CONC_LT, seed + 200u + static_cast<uint32_t>(k), 0.05f), false);
		if (k >= 4) { // inside of the rim, seen from above
			for (int i = 0; i < seg; ++i) {
				const float a = 2.0f * PI_F * static_cast<float>(i) / seg, b = 2.0f * PI_F * static_cast<float>(i + 1) / seg;
				const Vector3 e0(std::cos(a), 0, std::sin(a)), e1(std::cos(b), 0, std::sin(b));
				const Vector3 y0(0, ys[k], 0), y1(0, ys[k + 1], 0);
				const float in = 0.2f;
				mb.quad(tc + y0 + e0 * (r0 - in), tc + y0 + e1 * (r0 - in), tc + y1 + e1 * (r1 - in), tc + y1 + e0 * (r1 - in),
						tc + (y0 + y1) * 0.5f + (e0 + e1) * r1, C_CONC * (0.45f + 0.12f * static_cast<float>(k - 4)), Vector2());
			}
		}
	}
	const float rim = radius(25.0f);
	for (int i = 0; i < seg; ++i) { // rim, and the dark inside
		const float a = 2.0f * PI_F * static_cast<float>(i) / seg, b = 2.0f * PI_F * static_cast<float>(i + 1) / seg;
		const Vector3 e0(std::cos(a), 0, std::sin(a)), e1(std::cos(b), 0, std::sin(b)), t = tc + Vector3(0, 25.0f, 0), d = tc + Vector3(0, 16.0f, 0);
		mb.quad(t + e0 * (rim - 0.2f), t + e1 * (rim - 0.2f), t + e1 * rim, t + e0 * rim, t - Vector3(0, 1, 0) + e0 * rim, C_CONC_LT, Vector2());
		mb.tri(d, d + e0 * 3.7f, d + e1 * 3.7f, d - Vector3(0, 1, 0), C_DARK * 0.6f, Vector2());
	}
	// Chimney with two warning bands, and the flue from the boiler house.
	const Vector3 st(PLANT_STACK[0], 0.0f, PLANT_STACK[2]);
	auto sr = [](float y) { return 1.7f - 0.7f * y / 44.0f; };
	const float sy[7] = { -0.6f, 14.0f, 32.0f, 35.0f, 38.0f, 41.0f, 44.0f };
	for (int k = 0; k < 6; ++k) {
		const Color c = k == 2 || k == 4 ? hx(0x8E3A2C) : (k == 0 ? C_CONC : C_CONC_LT);
		cyl(mb, st + Vector3(0, sy[k], 0), st + Vector3(0, sy[k + 1], 0), sr(sy[k]), sr(sy[k + 1]), 18, k == 5 ? C_DARK : c, k == 5);
	}
	abox(mb, Vector3(-12.9f, 5.0f, -2.0f), Vector3(-11.1f, 7.2f, 4.8f), C_RUST, true);
	ladder(mb, st + Vector3(1.75f, 0.0f, 0), st + Vector3(1.08f, 43.0f, 0), Vector3(0, 0, 1), 0.25f, 0.03f, 1.2f, C_STEEL);
	// Coal heap and the conveyor up to the boiler house.
	const struct {
		float x, z, r, h;
	} heap[5] = { { -5.2f, 9.2f, 2.9f, 3.0f }, { -2.0f, 9.0f, 3.2f, 3.6f }, { 1.4f, 9.3f, 2.8f, 2.7f }, { -3.6f, 10.4f, 2.0f, 1.9f }, { 0.0f, 10.3f, 2.1f, 2.1f } };
	for (int k = 0; k < 5; ++k) {
		const Vector3 c(heap[k].x, -0.3f, heap[k].z);
		cyl(mb, c, c + Vector3(0, heap[k].h * 0.7f, 0), heap[k].r, heap[k].r * 0.42f, 9, vary(coal, seed + 300u + static_cast<uint32_t>(k), 0.25f), false);
		cyl(mb, c + Vector3(0, heap[k].h * 0.7f, 0), c + Vector3(0, heap[k].h, 0), heap[k].r * 0.42f, 0.1f, 9, vary(coal, seed + 310u + static_cast<uint32_t>(k), 0.25f), true);
	}
	const Vector3 c0(-3.5f, 3.6f, 8.0f), c1(-8.6f, 14.5f, -2.6f);
	beam(mb, c0, c1, 0.75f, clad_dk);
	for (const float t : { 0.25f, 0.6f }) {
		const Vector3 p = c0.lerp(c1, t);
		for (const float s : { -0.6f, 0.6f }) {
			beam(mb, Vector3(p.x + s, -0.4f, p.z), Vector3(p.x + s * 0.7f, p.y, p.z), 0.1f, C_STEEL);
		}
	}
	// Switchyard: gravel, fence posts, two transformers, the gantry where the line starts.
	abox(mb, Vector3(8.1f, -0.4f, 4.1f), Vector3(15.9f, 0.08f, 11.9f), hx(0x77746B));
	for (int i = 0; i < 5; ++i) {
		const float t = 8.2f + 1.9f * static_cast<float>(i);
		for (const float z : { 4.2f, 11.8f }) {
			cyl(mb, Vector3(t, 0, z), Vector3(t, 2.1f, z), 0.04f, 0.04f, 5, C_GALV);
			cyl(mb, Vector3(z == 4.2f ? 8.2f : 15.8f, 0, t - 4.0f), Vector3(z == 4.2f ? 8.2f : 15.8f, 2.1f, t - 4.0f), 0.04f, 0.04f, 5, C_GALV);
		}
	}
	for (const float y : { 0.9f, 2.0f }) {
		for (const float z : { 4.2f, 11.8f }) {
			beam(mb, Vector3(8.2f, y, z), Vector3(15.8f, y, z), 0.02f, C_GALV);
			beam(mb, Vector3(z == 4.2f ? 8.2f : 15.8f, y, 4.2f), Vector3(z == 4.2f ? 8.2f : 15.8f, y, 11.8f), 0.02f, C_GALV);
		}
	}
	for (const float x : { 10.0f, 14.0f }) {
		abox(mb, Vector3(x - 1.0f, 0.08f, 5.2f), Vector3(x + 1.0f, 2.3f, 6.8f), C_OLIVE);
		for (int i = 0; i < 5; ++i) { // cooling fins
			abox(mb, Vector3(x - 0.9f + 0.4f * static_cast<float>(i), 0.3f, 6.8f), Vector3(x - 0.75f + 0.4f * static_cast<float>(i), 2.0f, 7.15f), C_OLIVE_DK);
		}
		for (const float o : { -0.6f, 0.0f, 0.6f }) {
			cyl(mb, Vector3(x + o, 2.3f, 6.0f), Vector3(x + o, 3.1f, 6.0f), 0.1f, 0.06f, 6, hx(0x6E7A6C));
			beam(mb, Vector3(x + o, 3.1f, 6.0f), Vector3(x + o, PLANT_LINE_Y, 8.0f), 0.012f, C_CABLE);
		}
	}
	for (const float x : { 9.0f, 15.0f }) {
		beam(mb, Vector3(x, -0.3f, 7.5f), Vector3(x, 10.8f, 8.0f), 0.09f, C_GALV);
		beam(mb, Vector3(x, -0.3f, 8.5f), Vector3(x, 10.8f, 8.0f), 0.09f, C_GALV);
		for (int i = 1; i < 6; ++i) {
			const float y = 1.8f * static_cast<float>(i), d = 0.5f * (1.0f - y / 10.8f);
			beam(mb, Vector3(x, y, 8.0f - d), Vector3(x, y, 8.0f + d), 0.04f, C_GALV);
		}
	}
	beam(mb, Vector3(9.0f, 10.8f, 8.0f), Vector3(15.0f, 10.8f, 8.0f), 0.12f, C_GALV);
	for (const float x : { 10.5f, 12.0f, 13.5f }) {
		cyl(mb, Vector3(x, 10.7f, 8.0f), Vector3(x, PLANT_LINE_Y, 8.0f), 0.08f, 0.08f, 6, hx(0x6E7A6C));
	}
	// The yard: a wrecked trolley, drums, pallets.
	for (int k = 0; k < 6; ++k) {
		const float x = 3.4f + 0.75f * static_cast<float>(k % 3), z = -1.0f + 0.75f * static_cast<float>(k / 3);
		cyl(mb, Vector3(x, 0, z), Vector3(x, 0.9f, z), 0.3f, 0.3f, 9, vary(k % 2 ? C_RUST : hx(0x3E5560), seed + 400u + static_cast<uint32_t>(k), 0.15f));
	}
	abox(mb, Vector3(-17.2f, 0.0f, -0.6f), Vector3(-14.6f, 1.2f, 1.4f), vary(C_PLANK, seed + 77u, 0.1f));
	ground_ao(mb, 0.0f, 1.4f, 0.65f);
}

void mirror(MeshBuilder &mb, bool x, bool z) {
	const Vector3 k(x ? -1.0f : 1.0f, 1.0f, z ? -1.0f : 1.0f);
	Vector3 *v = mb.v.ptrw(), *n = mb.n.ptrw();
	Color *c = mb.c.ptrw();
	Vector2 *uv = mb.uv.ptrw();
	const int64_t count = mb.v.size();
	for (int64_t i = 0; i < count; ++i) {
		v[i] *= k;
		n[i] *= k;
	}
	if (x != z) { // one mirror turns the triangles inside out
		for (int64_t i = 0; i + 2 < count; i += 3) {
			std::swap(v[i + 1], v[i + 2]);
			std::swap(n[i + 1], n[i + 2]);
			std::swap(c[i + 1], c[i + 2]);
			std::swap(uv[i + 1], uv[i + 2]);
		}
	}
}

void coal_plant_lamps(MeshBuilder &mb) {
	const Vector3 out(0, 0, 1);
	const Color c(1, 1, 1);
	for (int i = 0; i < 4; ++i) {
		face(mb, Vector3(-6.4f + 1.5f * static_cast<float>(i), 3.0f, -1.9f), Vector3(1.0f, 0, 0), Vector3(0, 4.5f, 0), out, c);
	}
	for (const int i : { 0, 1, 3, 4 }) {
		face(mb, Vector3(-14.5f + 1.02f * static_cast<float>(i), 9.0f, -2.0f), Vector3(0.94f, 0, 0), Vector3(0, 1.8f, 0), out, c);
	}
	for (const float a : { 0.0f, 0.5f * PI_F, PI_F, 1.5f * PI_F }) { // chimney top
		const Vector3 p(PLANT_STACK[0] + std::cos(a) * 1.15f, 42.4f, PLANT_STACK[2] + std::sin(a) * 1.15f);
		abox(mb, p - Vector3(0.14f, 0.14f, 0.14f), p + Vector3(0.14f, 0.14f, 0.14f), c, true);
	}
	abox(mb, Vector3(0.2f, 4.0f, -1.9f), Vector3(1.0f, 4.2f, -1.5f), c, true); // over the roller door
}

void station_flag(MeshBuilder &mb) {
	const Vector3 b(-4.6f, 3.4f, -2.0f);
	cyl(mb, b, b + Vector3(0, 3.6f, 0), 0.05f, 0.04f, 6, C_GALV);
	const Vector3 p = b + Vector3(0.05f, 2.6f, 0);
	for (int i = 0; i < 4; ++i) { // cloth in the wind: four panels, zigzag
		const float x0 = 0.42f * static_cast<float>(i), z0 = (i & 1) ? 0.12f : 0.0f, z1 = (i & 1) ? 0.0f : 0.12f;
		const Vector3 u(0.42f, -0.03f, z1 - z0), v(0, 0.95f, 0);
		const Vector3 q = p + Vector3(x0, -0.03f * static_cast<float>(i), z0);
		face(mb, q, u, v, Vector3(0, 0, 1), C_SODIUM);
		face(mb, q, u, v, Vector3(0, 0, -1), C_SODIUM * 0.9f);
	}
}

void outpost_mast(MeshBuilder &mb, int section) {
	const float r = 0.13f - 0.03f * static_cast<float>(section);
	cyl(mb, Vector3(), Vector3(0, OUTPOST_MAST_H, 0), r, r, 8, section == 0 ? C_OLIVE_DK : C_GALV);
	cyl(mb, Vector3(0, OUTPOST_MAST_H - 0.14f, 0), Vector3(0, OUTPOST_MAST_H, 0), r + 0.035f, r + 0.035f, 8, C_DARK); // collar
}

void outpost_antenna(MeshBuilder &mb) {
	cyl(mb, Vector3(0, 0, 0), Vector3(0, 0.3f, 0), 0.12f, 0.09f, 8, C_DARK);
	abox(mb, Vector3(-0.85f, 0.3f, -0.1f), Vector3(0.85f, 0.95f, 0.06f), C_OLIVE); // flat panel antenna
	for (int i = 0; i < 6; ++i) {
		const float x = -0.78f + 0.26f * static_cast<float>(i);
		face(mb, Vector3(x, 0.35f, -0.101f), Vector3(0.22f, 0, 0), Vector3(0, 0.55f, 0), Vector3(0, 0, -1), C_GALV * 0.8f);
	}
	abox(mb, Vector3(-0.3f, 0.36f, 0.06f), Vector3(0.3f, 0.8f, 0.26f), C_OLIVE_DK);
}

void outpost_tent(MeshBuilder &mb) { // ridge tent, 3.4 x 2.6 m, ridge along Z, the flap open towards -Z
	const float w = 1.3f, l = 1.7f, h = 1.75f, e = 0.45f;
	const Vector3 c(0, 0.7f, 0);
	for (int sd = -1; sd <= 1; sd += 2) {
		const float s = static_cast<float>(sd);
		for (int i = 0; i < 4; ++i) { // cloth in strips, sagging a little in between
			const float z0 = -l + 0.85f * static_cast<float>(i), z1 = z0 + 0.85f;
			const Color col = vary(C_OLIVE, 60u + static_cast<uint32_t>(i * 2 + sd), 0.05f);
			mb.quad(Vector3(0, h, z0), Vector3(0, h - 0.03f, z1), Vector3(s * w, e, z1), Vector3(s * w, e, z0), c, col, Vector2());
			mb.quad(Vector3(s * w, e, z0), Vector3(s * w, e, z1), Vector3(s * (w + 0.08f), 0, z1), Vector3(s * (w + 0.08f), 0, z0), c, C_OLIVE_DK, Vector2());
		}
		for (const float z : { -l, 0.0f, l }) {
			beam(mb, Vector3(s * w, e, z), Vector3(s * (w + 0.75f), 0, z), 0.012f, C_CABLE); // guy lines
		}
		mb.tri(Vector3(0, h, -l), Vector3(s * w, e, -l), Vector3(s * 0.45f, 0, -l), c, C_OLIVE_DK, Vector2());
		mb.tri(Vector3(s * w, e, -l), Vector3(s * (w + 0.08f), 0, -l), Vector3(s * 0.45f, 0, -l), c, C_OLIVE_DK, Vector2());
		mb.quad(Vector3(0, h, l), Vector3(s * w, e, l), Vector3(s * (w + 0.08f), 0, l), Vector3(0, 0, l), c, C_OLIVE_DK, Vector2());
	}
	mb.tri(Vector3(0, h - 0.08f, -l + 0.05f), Vector3(-0.5f, 0, -l + 0.05f), Vector3(0.5f, 0, -l + 0.05f), c, hx(0x12130F), Vector2()); // dark inside
	beam(mb, Vector3(0, 0, -l - 0.02f), Vector3(0, h + 0.12f, -l - 0.02f), 0.03f, C_TIMBER);
}

void outpost_battery(MeshBuilder &mb) {
	abox(mb, Vector3(-0.6f, 0.0f, -0.4f), Vector3(0.6f, 0.12f, 0.4f), C_TIMBER); // pallet
	abox(mb, Vector3(-0.52f, 0.12f, -0.34f), Vector3(0.52f, 0.8f, 0.34f), C_OLIVE);
	abox(mb, Vector3(-0.55f, 0.8f, -0.37f), Vector3(0.55f, 0.86f, 0.37f), C_OLIVE_DK);
	face(mb, Vector3(-0.4f, 0.6f, -0.341f), Vector3(0.8f, 0, 0), Vector3(0, 0.07f, 0), Vector3(0, 0, -1), C_SODIUM);
	abox(mb, Vector3(0.7f, 0.0f, -0.25f), Vector3(1.1f, 0.42f, 0.25f), C_OLIVE_DK); // jerrycans and a crate
	abox(mb, Vector3(0.72f, 0.42f, -0.2f), Vector3(1.05f, 0.7f, 0.16f), C_PLANK);
}

void outpost_panel(MeshBuilder &mb) {
	const float w = 0.95f, l = 1.5f;
	abox(mb, Vector3(-w, -0.03f, -l), Vector3(w, 0.03f, 0), C_GALV, true);
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 3; ++j) {
			const Vector3 p(-w + 0.05f + 0.465f * static_cast<float>(i), 0.031f, -l + 0.05f + 0.475f * static_cast<float>(j));
			face(mb, p, Vector3(0.43f, 0, 0), Vector3(0, 0, 0.44f), Vector3(0, 1, 0), vary(hx(0x1B2A40), static_cast<uint32_t>(i * 3 + j), 0.06f));
		}
	}
}

void outpost_windmill(MeshBuilder &mb) {
	cyl(mb, Vector3(), Vector3(0, OUTPOST_HUB_Y, 0), 0.06f, 0.045f, 6, C_GALV);
	for (int i = 0; i < 3; ++i) {
		const float a = 2.0f * 3.14159265f * static_cast<float>(i) / 3.0f;
		beam(mb, Vector3(0, 3.1f, 0), Vector3(std::cos(a) * 1.5f, 0, std::sin(a) * 1.5f), 0.012f, C_CABLE);
	}
	cyl(mb, Vector3(0, OUTPOST_HUB_Y, -0.22f), Vector3(0, OUTPOST_HUB_Y, 0.25f), 0.11f, 0.09f, 8, C_OLIVE);
	beam(mb, Vector3(0, OUTPOST_HUB_Y, 0.25f), Vector3(0, OUTPOST_HUB_Y, 0.95f), 0.02f, C_GALV);
	abox(mb, Vector3(-0.012f, OUTPOST_HUB_Y - 0.2f, 0.75f), Vector3(0.012f, OUTPOST_HUB_Y + 0.24f, 1.2f), C_OLIVE); // tail
}

void outpost_rotor(MeshBuilder &mb) { // about its own Z axis
	cyl(mb, Vector3(0, 0, -0.1f), Vector3(0, 0, 0.02f), 0.06f, 0.09f, 8, C_DARK);
	for (int i = 0; i < 3; ++i) {
		const float a = 2.0f * 3.14159265f * static_cast<float>(i) / 3.0f;
		const Vector3 d(std::cos(a), std::sin(a), 0), s(-std::sin(a), std::cos(a), 0);
		const Vector3 p = d * 0.08f, q = d * 1.05f;
		const Vector3 k[8] = { p - s * 0.07f + Vector3(0, 0, -0.03f), p + s * 0.07f + Vector3(0, 0, 0.01f), p + s * 0.07f + Vector3(0, 0, 0.03f), p - s * 0.07f + Vector3(0, 0, -0.01f),
			q - s * 0.03f + Vector3(0, 0, -0.01f), q + s * 0.03f, q + s * 0.03f + Vector3(0, 0, 0.015f), q - s * 0.03f + Vector3(0, 0, 0.005f) };
		mb.hex(k, C_WHITE * 0.75f, Vector2(), false);
	}
}

void outpost_wire(MeshBuilder &mb, float len, uint32_t seed) {
	beam(mb, Vector3(), Vector3(0, 0.95f, 0), 0.025f, C_RUST);
	const int n = std::max(8, static_cast<int>(len / 0.085f));
	const float r = 0.36f;
	Vector3 last;
	for (int i = 0; i <= n; ++i) { // one long coil, six turns a metre squeezed flat
		const float t = static_cast<float>(i) / static_cast<float>(n);
		const float a = static_cast<float>(i) * 0.92f + static_cast<float>(seed % 7u);
		const Vector3 p(t * len, 0.38f + std::sin(a) * r, std::cos(a) * r);
		if (i > 0) {
			beam(mb, last, p, 0.009f, vary(C_GALV, seed + static_cast<uint32_t>(i), 0.12f));
		}
		last = p;
	}
}

void outpost_net(MeshBuilder &mb, uint32_t seed) { // over the truck: from a ridge rope down to low poles all round
	const Color cols[3] = { hx(0x4A5231), hx(0x5B5A38), hx(0x363F26) };
	const float X = 3.6f, Z0 = -4.6f, Z1 = 4.4f;
	auto at = [&](float x, float z) {
		const float fx = std::fabs(x) / X, fz = std::max(z < 0.0f ? z / Z0 : z / Z1, 0.0f);
		const float sag = 0.12f * std::sin(x * 2.3f + z * 1.7f);
		return Vector3(x, 3.75f - 2.3f * fx * fx - 0.9f * fz * fz + sag, z);
	};
	const int NX = 18, NZ = 22;
	const float dx = 2.0f * X / static_cast<float>(NX), dz = (Z1 - Z0) / static_cast<float>(NZ);
	for (int i = 0; i < NX; ++i) {
		for (int j = 0; j < NZ; ++j) {
			uint32_t h = (seed + static_cast<uint32_t>(i * 97 + j * 1013)) * 2654435761u;
			h ^= h >> 15;
			const float x = -X + dx * static_cast<float>(i), z = Z0 + dz * static_cast<float>(j);
			if (std::fabs(x + 0.5f * dx) < 0.9f && z > 2.2f) {
				continue; // the mast goes through here
			}
			if (h % 100u < 38u) {
				continue; // a hole
			}
			const float ox = 0.1f * static_cast<float>((h >> 8) % 5u), oz = 0.1f * static_cast<float>((h >> 12) % 5u);
			const Vector3 a = at(x + ox * dx, z), b = at(x + dx, z + oz * dz), c = at(x + (1.0f - ox) * dx, z + dz), d = at(x, z + (1.0f - oz) * dz);
			const Color col = vary(cols[(h >> 20) % 3u], h >> 4, 0.08f);
			const Vector3 mid = (a + b + c + d) * 0.25f;
			mb.quad(a, b, c, d, mid - Vector3(0, 1, 0), col, Vector2());
			mb.quad(a, b, c, d, mid + Vector3(0, 1, 0), col * 0.6f, Vector2());
		}
	}
	for (int sd = -1; sd <= 1; sd += 2) {
		const float s = static_cast<float>(sd);
		for (const float z : { Z0 * 0.95f, -1.4f, 1.6f, Z1 * 0.95f }) {
			const Vector3 top = at(s * X * 0.97f, z);
			beam(mb, Vector3(s * X, -0.2f, z), top, 0.03f, C_TIMBER);
			beam(mb, top, Vector3(s * (X + 0.9f), -0.1f, z), 0.01f, C_CABLE);
		}
	}
}

void generator(MeshBuilder &mb) {
	abox(mb, Vector3(-0.47f, 0.0f, -0.87f), Vector3(0.47f, 0.18f, 0.87f), C_DARK); // skid
	for (float x : { -0.38f, 0.38f }) { // fork pockets
		face(mb, Vector3(x - 0.1f, 0.04f, 0.871f), Vector3(0.2f, 0, 0), Vector3(0, 0.1f, 0), Vector3(0, 0, 1), hx(0x0E0F0E));
	}
	abox(mb, Vector3(-0.425f, 0.18f, -0.75f), Vector3(0.425f, 1.18f, 0.75f), C_OLIVE); // canopy
	abox(mb, Vector3(-0.44f, 1.18f, -0.77f), Vector3(0.44f, 1.22f, 0.77f), C_OLIVE_DK); // roof lip
	// Louvres on both long sides, door seams, a control panel with an amber label.
	for (float sx : { -1.0f, 1.0f }) {
		const Vector3 out(sx, 0, 0);
		for (int k = 0; k < 6; ++k) {
			face(mb, Vector3(sx * 0.426f, 0.75f + k * 0.065f, -0.62f), Vector3(0, 0, 0.5f), Vector3(0, 0.03f, 0), out, C_OLIVE_DK);
		}
		face(mb, Vector3(sx * 0.427f, 0.25f, 0.0f), Vector3(0, 0, 0.012f), Vector3(0, 0.88f, 0), out, C_OLIVE_DK);
		face(mb, Vector3(sx * 0.427f, 0.25f, 0.6f), Vector3(0, 0, 0.012f), Vector3(0, 0.88f, 0), out, C_OLIVE_DK);
	}
	abox(mb, Vector3(0.425f, 0.55f, 0.12f), Vector3(0.47f, 0.95f, 0.52f), hx(0x8C7A2A)); // panel
	face(mb, Vector3(0.471f, 0.86f, 0.2f), Vector3(0, 0, 0.24f), Vector3(0, 0.05f, 0), Vector3(1, 0, 0), C_SODIUM);
	abox(mb, Vector3(-0.3f, 1.22f, -0.6f), Vector3(0.3f, 1.3f, -0.1f), C_DARK); // vent
	// Exhaust: pipe with a rain cap and a soot stain on the roof.
	cyl(mb, Vector3(0.25f, 1.15f, 0.5f), Vector3(0.25f, 2.05f, 0.5f), 0.06f, 0.06f, 8, C_DARK, false);
	cyl(mb, Vector3(0.25f, 2.05f, 0.5f), Vector3(0.25f, 2.1f, 0.5f), 0.08f, 0.08f, 8, hx(0x1A1A19), false);
	face(mb, Vector3(0.05f, 1.222f, 0.3f), Vector3(0.4f, 0, 0), Vector3(0, 0, 0.42f), Vector3(0, 1, 0), hx(0x22241E));
	// Fuel can and a drip tray beside it.
	abox(mb, Vector3(-0.75f, 0.0f, 0.3f), Vector3(-0.55f, 0.42f, 0.6f), hx(0x5B2A20));
	abox(mb, Vector3(-0.8f, 0.0f, 0.25f), Vector3(-0.5f, 0.03f, 0.65f), C_DARK);
	ground_ao(mb, 0.0f, 0.7f, 0.6f);
}

void battery(MeshBuilder &mb) {
	abox(mb, Vector3(-0.75f, 0.0f, -0.55f), Vector3(0.75f, 0.12f, 0.55f), C_CONC);
	const Color grey = hx(0x9A9C98);
	abox(mb, Vector3(-0.65f, 0.12f, -0.45f), Vector3(0.65f, 1.22f, 0.45f), grey);
	abox(mb, Vector3(-0.67f, 1.22f, -0.47f), Vector3(0.67f, 1.27f, 0.47f), hx(0x7E807C)); // lid
	hazard(mb, Vector3(-0.651f, 0.95f, 0.451f), Vector3(1.302f, 0, 0), Vector3(0, 0.14f, 0), Vector3(0, 0, 1), 10, hx(0xD9A62B));
	hazard(mb, Vector3(-0.651f, 0.95f, -0.451f), Vector3(1.302f, 0, 0), Vector3(0, 0.14f, 0), Vector3(0, 0, -1), 10, hx(0xD9A62B));
	for (int i = 0; i < 4; ++i) { // ribs
		abox(mb, Vector3(-0.525f + i * 0.33f, 0.17f, -0.47f), Vector3(-0.475f + i * 0.33f, 1.17f, 0.47f), C_DARK);
	}
	for (int i = 0; i < 3; ++i) { // door handles, vents
		abox(mb, Vector3(-0.38f + i * 0.33f, 0.6f, 0.45f), Vector3(-0.34f + i * 0.33f, 0.75f, 0.48f), C_DARK);
		face(mb, Vector3(-0.44f + i * 0.33f, 0.25f, 0.452f), Vector3(0.2f, 0, 0), Vector3(0, 0.12f, 0), Vector3(0, 0, 1), hx(0x5E605C));
	}
	cyl(mb, Vector3(-0.5f, 1.27f, 0.2f), Vector3(-0.5f, 1.45f, 0.2f), 0.03f, 0.03f, 6, C_CABLE); // cable gland
	ground_ao(mb, 0.0f, 0.6f, 0.62f);
}

void windmill_mast(MeshBuilder &mb, float mast) {
	const float base = 0.7f, topw = 0.18f;
	auto L = [&](float sx, float sz, float y) {
		const float w = base + (topw - base) * (y / mast);
		return Vector3(sx * w, y, sz * w);
	};
	for (int i = 0; i < 4; ++i) {
		const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
		beam(mb, L(sx, sz, 0.0f), L(sx, sz, mast), 0.04f, C_GALV);
		abox(mb, L(sx, sz, 0.0f) + Vector3(-0.18f, -0.25f, -0.18f), L(sx, sz, 0.0f) + Vector3(0.18f, 0.1f, 0.18f), C_CONC);
	}
	const int bays = 5;
	for (int k = 0; k < bays; ++k) {
		const float y0 = mast * k / bays, y1 = mast * (k + 1) / bays;
		for (int f = 0; f < 4; ++f) {
			const float a = (f == 0 || f == 3) ? -1.0f : 1.0f;
			const bool along_x = f < 2;
			auto P = [&](float t, float y) { return along_x ? L(t, a, y) : L(a, t, y); };
			beam(mb, P(-1.0f, y0), P(1.0f, y1), 0.02f, C_GALV);
			beam(mb, P(1.0f, y0), P(-1.0f, y1), 0.02f, C_GALV);
			beam(mb, P(-1.0f, y1), P(1.0f, y1), 0.022f, C_GALV);
		}
	}
	// Junction box (cable attach point), a ladder up the south face, a work platform under the head.
	abox(mb, Vector3(-0.25f, 1.0f, 0.55f), Vector3(0.25f, 1.6f, 0.95f), C_OLIVE);
	face(mb, Vector3(-0.1f, 1.45f, 0.951f), Vector3(0.2f, 0, 0), Vector3(0, 0.06f, 0), Vector3(0, 0, 1), C_SODIUM);
	ladder(mb, Vector3(0, 0.0f, base + 0.08f), Vector3(0, mast - 0.2f, topw + 0.08f), Vector3(1, 0, 0), 0.15f, 0.015f, 0.35f, C_GALV);
	abox(mb, Vector3(-0.5f, mast - 0.3f, -0.5f), Vector3(0.5f, mast - 0.24f, 0.5f), C_STEEL, true);
	for (float s : { -0.5f, 0.5f }) {
		beam(mb, Vector3(s, mast - 0.24f, -0.5f), Vector3(s, mast + 0.5f, -0.5f), 0.015f, C_GALV);
		beam(mb, Vector3(s, mast - 0.24f, 0.5f), Vector3(s, mast + 0.5f, 0.5f), 0.015f, C_GALV);
		beam(mb, Vector3(s, mast + 0.5f, -0.5f), Vector3(s, mast + 0.5f, 0.5f), 0.015f, C_GALV);
		beam(mb, Vector3(-0.5f, mast + 0.5f, s), Vector3(0.5f, mast + 0.5f, s), 0.015f, C_GALV);
	}
	ground_ao(mb, 0.0f, 0.6f, 0.65f);
}

void turbine_tower(MeshBuilder &mb, float mast) {
	// Building level 2 wind turbine: tapered steel tube on a concrete pad, door + junction box at
	// the foot, a darker band where the sections bolt together, yaw deck under the nacelle.
	abox(mb, Vector3(-0.95f, -0.25f, -0.95f), Vector3(0.95f, 0.15f, 0.95f), C_CONC);
	const float r0 = 0.72f, r1 = 0.36f;
	const int secs = 3;
	for (int k = 0; k < secs; ++k) {
		const float y0 = mast * k / secs, y1 = mast * (k + 1) / secs;
		const float a = r0 + (r1 - r0) * (y0 / mast), b = r0 + (r1 - r0) * (y1 / mast);
		cyl(mb, Vector3(0, y0 + 0.15f, 0), Vector3(0, y1, 0), a, b, 14, vary(C_WHITE, k, 0.03f), k == secs - 1);
		if (k > 0) {
			cyl(mb, Vector3(0, y0 - 0.05f, 0), Vector3(0, y0 + 0.05f, 0), a + 0.02f, a + 0.02f, 14, hx(0x9A968C), false);
		}
	}
	// Door (south face) and the cable junction box beside it.
	face(mb, Vector3(-0.22f, 0.2f, r0 + 0.005f), Vector3(0.44f, 0, 0), Vector3(0, 1.6f, 0), Vector3(0, 0, 1), hx(0x5C6266));
	abox(mb, Vector3(-0.25f, 1.0f, 0.62f), Vector3(0.25f, 1.6f, 0.95f), C_OLIVE);
	face(mb, Vector3(-0.1f, 1.45f, 0.951f), Vector3(0.2f, 0, 0), Vector3(0, 0.06f, 0), Vector3(0, 0, 1), C_SODIUM);
	cyl(mb, Vector3(0, mast - 0.05f, 0), Vector3(0, mast + 0.08f, 0), r1 + 0.12f, r1 + 0.12f, 14, C_STEEL);
}

void windmill_head(MeshBuilder &mb) {
	// Nacelle (rounded by chamfered corners), tail boom and vane, hub cone.
	cyl(mb, Vector3(0, 0, 0.65f), Vector3(0, 0, -0.45f), 0.2f, 0.18f, 8, C_WHITE);
	cyl(mb, Vector3(0, 0, -0.45f), Vector3(0, 0, -0.55f), 0.18f, 0.12f, 8, C_WHITE);
	beam(mb, Vector3(0, 0.05f, 0.6f), Vector3(0, 0.1f, 1.15f), 0.03f, C_GALV);
	abox(mb, Vector3(-0.02f, -0.15f, 0.9f), Vector3(0.02f, 0.45f, 1.3f), C_WHITE);
	face(mb, Vector3(0.021f, 0.3f, 1.0f), Vector3(0, 0, 0.25f), Vector3(0, 0.06f, 0), Vector3(1, 0, 0), C_SODIUM);
	cyl(mb, Vector3(0, -0.2f, 0.1f), Vector3(0, -0.5f, 0.1f), 0.09f, 0.11f, 8, C_STEEL); // yaw bearing
	face(mb, Vector3(-0.08f, 0.15f, 0.2f), Vector3(0.16f, 0, 0), Vector3(0, 0, 0.3f), Vector3(0, 1, 0), hx(0x9A968C)); // grime on top
}

void windmill_blade(MeshBuilder &mb) {
	// Slightly twisted, tapering blade along +Y from the hub (arm frame), with a darker root.
	cyl(mb, Vector3(0, 0.0f, 0), Vector3(0, 0.35f, 0), 0.06f, 0.05f, 6, C_STEEL, false);
	const Vector3 k[8] = { Vector3(-0.09f, 0.3f, -0.03f), Vector3(0.13f, 0.3f, -0.01f), Vector3(0.13f, 0.3f, 0.02f), Vector3(-0.09f, 0.3f, 0.02f),
		Vector3(-0.02f, 2.5f, -0.012f), Vector3(0.06f, 2.5f, 0.0f), Vector3(0.06f, 2.5f, 0.012f), Vector3(-0.02f, 2.5f, 0.012f) };
	mb.hex(k, C_WHITE, Vector2(), true);
	abox(mb, Vector3(-0.02f, 2.2f, -0.02f), Vector3(0.07f, 2.5f, 0.02f), hx(0xB34A33)); // tip marking
}

void warehouse(MeshBuilder &mb, float W, float H, bool long_x) {
	const float hx2 = W * 0.5f - 0.25f, hz2 = H * 0.5f - 0.25f, wh = 3.1f;
	abox(mb, Vector3(-W * 0.5f + 0.15f, -0.2f, -H * 0.5f + 0.15f), Vector3(W * 0.5f - 0.15f, 0.2f, H * 0.5f - 0.15f), C_CONC); // slab
	abox(mb, Vector3(-hx2, 0.2f, -hz2), Vector3(hx2, wh, hz2), C_TIN);
	// Corrugation: vertical ribs on all four walls, a darker base rail.
	auto ribs = [&](const Vector3 &a, const Vector3 &b, const Vector3 &out) {
		const float len = (b - a).length();
		const int n = static_cast<int>(len / 0.25f);
		const Vector3 d = (b - a) / len;
		for (int i = 1; i < n; ++i) {
			const Vector3 p = a + d * (len * i / n) + out * 0.01f;
			face(mb, p - d * 0.04f + Vector3(0, 0.25f, 0), d * 0.08f, Vector3(0, wh - 0.3f, 0), out, vary(hx(0x566064), i, 0.05f));
		}
		face(mb, a + out * 0.012f + Vector3(0, 0.2f, 0), b - a, Vector3(0, 0.25f, 0), out, hx(0x3E4446));
	};
	ribs(Vector3(-hx2, 0, hz2), Vector3(hx2, 0, hz2), Vector3(0, 0, 1));
	ribs(Vector3(hx2, 0, -hz2), Vector3(-hx2, 0, -hz2), Vector3(0, 0, -1));
	ribs(Vector3(hx2, 0, hz2), Vector3(hx2, 0, -hz2), Vector3(1, 0, 0));
	ribs(Vector3(-hx2, 0, -hz2), Vector3(-hx2, 0, hz2), Vector3(-1, 0, 0));
	// Low-pitched roof with an overhang, ridge vents, rust streaks.
	const float ov = 0.25f;
	const bool rx = W >= H; // ridge along the long axis
	const float ra = (rx ? hx2 : hz2) + ov, rb = (rx ? hz2 : hx2) + ov;
	auto R = [&](float a, float b, float y) { return rx ? Vector3(a, y, b) : Vector3(b, y, a); };
	for (float s : { -1.0f, 1.0f }) {
		mb.quad(R(-ra, s * rb, wh), R(ra, s * rb, wh), R(ra, 0, wh + 0.5f), R(-ra, 0, wh + 0.5f), Vector3(0, wh - 1.0f, 0), hx(0x4C5456), Vector2());
		mb.quad(R(-ra, s * rb, wh), R(ra, s * rb, wh), R(ra, s * rb, wh - 0.1f), R(-ra, s * rb, wh - 0.1f), Vector3(0, wh, 0), hx(0x333A3C), Vector2());
	}
	for (float s : { -1.0f, 1.0f }) {
		const float a = s * (rx ? hx2 : hz2);
		mb.tri(R(a, -rb + ov, wh), R(a, rb - ov, wh), R(a, 0, wh + 0.5f), Vector3(0, wh, 0), C_TIN, Vector2());
	}
	for (int k = -1; k <= 1; ++k) {
		const Vector3 c = R(k * ra * 0.5f, 0, wh + 0.5f);
		cyl(mb, c, c + Vector3(0, 0.35f, 0), 0.16f, 0.16f, 8, C_GALV);
		cyl(mb, c + Vector3(0, 0.35f, 0), c + Vector3(0, 0.45f, 0), 0.22f, 0.05f, 8, C_STEEL);
	}
	// Roller door with frame, slats and a guide; a side door; crates, a pallet, drums.
	const float dz = long_x ? hz2 : hx2;
	auto D = [&](float a, float y, float b) { return long_x ? Vector3(a, y, b) : Vector3(b, y, a); };
	const Vector3 dout = long_x ? Vector3(0, 0, 1) : Vector3(1, 0, 0);
	abox(mb, D(-1.2f, 0.2f, dz) - dout * 0.02f + (long_x ? Vector3(0, 0, 0) : Vector3(0, 0, 0)), D(1.2f, 2.55f, dz) + dout * 0.06f, hx(0x2E3432));
	{
		const Vector3 lo = D(-1.1f, 0.2f, dz) + dout * 0.06f;
		const Vector3 u = long_x ? Vector3(2.2f, 0, 0) : Vector3(0, 0, 2.2f);
		for (int k = 0; k < 11; ++k) {
			face(mb, lo + Vector3(0, k * 0.21f, 0) + dout * 0.002f, u, Vector3(0, 0.19f, 0), dout, vary(C_OLIVE, k * 3u + 1u, 0.05f));
		}
		face(mb, lo + Vector3(0, 0.0f, 0) + dout * 0.004f + (long_x ? Vector3(0.9f, 0, 0) : Vector3(0, 0, 0.9f)), long_x ? Vector3(0.4f, 0, 0) : Vector3(0, 0, 0.4f),
				Vector3(0, 0.08f, 0), dout, C_SODIUM); // kick strip
	}
	abox(mb, D(-1.32f, 2.55f, dz), D(1.32f, 2.8f, dz) + dout * 0.3f, hx(0x3A4244)); // drum housing
	abox(mb, D(1.6f, 0.2f, dz) + dout * 0.0f, D(2.4f, 2.2f, dz) + dout * 0.04f, hx(0x485052)); // side door
	for (int i = 0; i < 3; ++i) {
		const Vector3 p = D(-2.4f + 0.1f * i, 0.0f + 0.6f * (i == 2), dz + 0.55f);
		abox(mb, p - Vector3(0.3f, 0, 0.3f), p + Vector3(0.3f, 0.6f, 0.3f), vary(hx(0x6B5536), 60u + i, 0.1f));
		face(mb, p + Vector3(-0.2f, 0.2f, 0.301f), Vector3(0.4f, 0, 0), Vector3(0, 0.2f, 0), Vector3(0, 0, 1), hx(0x3F3020));
	}
	for (int i = 0; i < 2; ++i) {
		const Vector3 p = D(2.8f + 0.6f * i, 0.0f, dz + 0.5f);
		cyl(mb, p, p + Vector3(0, 0.88f, 0), 0.28f, 0.28f, 10, i ? hx(0x2F4A5A) : hx(0x6A2A20));
	}
	ground_ao(mb, 0.0f, 0.9f, 0.62f);
}

void water_tower(MeshBuilder &mb) {
	const float leg = 1.2f, top = 5.0f;
	for (int i = 0; i < 4; ++i) {
		const float sx = (i & 1) ? leg : -leg, sz = (i & 2) ? leg : -leg;
		beam(mb, Vector3(sx * 1.08f, 0.0f, sz * 1.08f), Vector3(sx, top, sz), 0.07f, C_STEEL);
		abox(mb, Vector3(sx * 1.08f - 0.22f, -0.2f, sz * 1.08f - 0.22f), Vector3(sx * 1.08f + 0.22f, 0.15f, sz * 1.08f + 0.22f), C_CONC);
	}
	for (int k = 0; k < 2; ++k) {
		const float y0 = 0.4f + k * 2.3f, y1 = y0 + 2.2f;
		for (int f = 0; f < 4; ++f) {
			const float a = (f & 1) ? leg : -leg;
			if (f < 2) {
				beam(mb, Vector3(-leg, y0, a), Vector3(leg, y1, a), 0.03f, C_STEEL);
				beam(mb, Vector3(leg, y0, a), Vector3(-leg, y1, a), 0.03f, C_STEEL);
			} else {
				beam(mb, Vector3(a, y0, -leg), Vector3(a, y1, leg), 0.03f, C_STEEL);
				beam(mb, Vector3(a, y0, leg), Vector3(a, y1, -leg), 0.03f, C_STEEL);
			}
		}
	}
	// Catwalk ring with a rail, tank with bands, cone roof with a hatch, ladder, down pipe.
	abox(mb, Vector3(-1.75f, top - 0.08f, -1.75f), Vector3(1.75f, top, 1.75f), C_STEEL, true);
	for (float s : { -1.75f, 1.75f }) {
		beam(mb, Vector3(-1.75f, top + 0.9f, s), Vector3(1.75f, top + 0.9f, s), 0.02f, C_GALV);
	}
	for (float s : { -1.75f, 1.75f }) {
		beam(mb, Vector3(s, top + 0.9f, -1.75f), Vector3(s, top + 0.9f, 1.75f), 0.02f, C_GALV);
		for (float t : { -1.75f, 1.75f }) {
			beam(mb, Vector3(s, top, t), Vector3(s, top + 0.9f, t), 0.02f, C_GALV);
		}
	}
	cyl(mb, Vector3(0, top, 0), Vector3(0, top + 2.2f, 0), 1.5f, 1.5f, 16, C_WHITE);
	for (float y : { top + 0.55f, top + 1.65f }) {
		cyl(mb, Vector3(0, y, 0), Vector3(0, y + 0.06f, 0), 1.52f, 1.52f, 16, hx(0x9E9B92), false);
	}
	cyl(mb, Vector3(0, top + 2.2f, 0), Vector3(0, top + 2.9f, 0), 1.6f, 0.1f, 16, C_DARK);
	face(mb, Vector3(-0.4f, top + 1.0f, 1.505f), Vector3(0.8f, 0, 0), Vector3(0, 0.5f, 0), Vector3(0, 0, 1), hx(0x8E7F64)); // rust bloom
	ladder(mb, Vector3(0, 0.0f, leg + 0.15f), Vector3(0, top + 0.9f, leg + 0.15f), Vector3(1, 0, 0), 0.2f, 0.02f, 0.3f, C_GALV);
	cyl(mb, Vector3(0.4f, 0.0f, 0.4f), Vector3(0.4f, top, 0.4f), 0.08f, 0.08f, 6, C_DARK, false);
	abox(mb, Vector3(0.2f, 0.0f, 0.2f), Vector3(0.6f, 0.5f, 0.6f), C_OLIVE); // valve box
	ground_ao(mb, 0.0f, 0.8f, 0.62f);
}

void prefab_hut(MeshBuilder &mb, float W, float H) {
	// Building level 2 tent: prefab accommodation hut on blocks. Insulated panel walls with
	// vertical seams, a shallow pitched tin roof with overhang, door + steps at +Z, small windows,
	// AC box and a vent stack.
	const float hw = W * 0.5f - 0.2f, hd = H * 0.5f - 0.2f, wh = 2.5f, base = 0.3f;
	for (float sx : { -1.0f, 1.0f }) {
		for (float sz : { -1.0f, 1.0f }) {
			abox(mb, Vector3(sx * (hw - 0.3f) - 0.15f, -0.2f, sz * (hd - 0.3f) - 0.15f), Vector3(sx * (hw - 0.3f) + 0.15f, base, sz * (hd - 0.3f) + 0.15f), C_CONC);
		}
	}
	const Color panel = hx(0x8A8C7A), panel_dk = hx(0x6C6E5E);
	abox(mb, Vector3(-hw, base, -hd), Vector3(hw, base + wh, hd), panel);
	for (int i = 1; i < 6; ++i) { // panel seams
		const float x = -hw + 2.0f * hw * i / 6.0f;
		face(mb, Vector3(x - 0.02f, base, hd + 0.005f), Vector3(0.04f, 0, 0), Vector3(0, wh, 0), Vector3(0, 0, 1), panel_dk);
		face(mb, Vector3(x + 0.02f, base, -hd - 0.005f), Vector3(-0.04f, 0, 0), Vector3(0, wh, 0), Vector3(0, 0, -1), panel_dk);
	}
	// Roof: two shallow slopes over an overhang.
	const float rh = base + wh, ridge = rh + 0.45f, oh = 0.25f;
	for (float sx : { -1.0f, 1.0f }) {
		mb.quad(Vector3(sx * (hw + oh), rh - 0.05f, -hd - oh), Vector3(0, ridge, -hd - oh), Vector3(0, ridge, hd + oh), Vector3(sx * (hw + oh), rh - 0.05f, hd + oh),
				Vector3(0, 0.0f, 0), hx(0x5E6466), Vector2());
	}
	for (float sz : { -1.0f, 1.0f }) {
		mb.tri(Vector3(-hw, rh, sz * hd), Vector3(hw, rh, sz * hd), Vector3(0, ridge - 0.05f, sz * hd), Vector3(0, rh, 0), panel_dk, Vector2());
	}
	// Door, steps, windows.
	face(mb, Vector3(-0.42f, base, hd + 0.01f), Vector3(0.84f, 0, 0), Vector3(0, 2.0f, 0), Vector3(0, 0, 1), hx(0x3E4A3A));
	abox(mb, Vector3(-0.6f, 0.0f, hd), Vector3(0.6f, 0.18f, hd + 0.55f), C_TIMBER);
	abox(mb, Vector3(-0.6f, 0.0f, hd + 0.55f), Vector3(0.6f, 0.09f, hd + 0.85f), C_TIMBER);
	for (float sx : { -1.0f, 1.0f }) {
		face(mb, Vector3(sx * (hw + 0.005f), base + 1.2f, -0.5f), Vector3(0, 0, 1.0f), Vector3(0, 0.6f, 0), Vector3(sx, 0, 0), hx(0x23292B));
		face(mb, Vector3(sx * 1.1f - 0.35f, base + 1.2f, hd + 0.01f), Vector3(0.7f, 0, 0), Vector3(0, 0.6f, 0), Vector3(0, 0, 1), hx(0x23292B));
	}
	abox(mb, Vector3(hw - 0.05f, base + 1.6f, -hd + 0.4f), Vector3(hw + 0.4f, base + 2.2f, -hd + 1.2f), hx(0xB8B4A6)); // AC box
	cyl(mb, Vector3(-hw + 0.6f, ridge - 0.25f, -hd + 0.8f), Vector3(-hw + 0.6f, ridge + 0.5f, -hd + 0.8f), 0.08f, 0.08f, 6, C_STEEL); // vent
	sandbag(mb, Vector3(hw + 0.12f, 0.0f, hd - 0.3f), 1.57f, 0.24f, 0.13f, 0.15f, 5u);
}

void tent(MeshBuilder &mb, float W, float H, float ht) {
	const float hw = W * 0.5f - 0.25f, hd = H * 0.5f - 0.15f, wall = 0.5f + (ht - 1.9f) * 0.6f;
	const Color can = hx(0x4A563C), can_dk = hx(0x3A4430);
	// Low side walls, a ridge roof in two slopes, end walls, ridge pole, door flap rolled up.
	for (float sx : { -1.0f, 1.0f }) {
		mb.quad(Vector3(sx * hw, 0.0f, -hd), Vector3(sx * hw, wall, -hd), Vector3(sx * hw, wall, hd), Vector3(sx * hw, 0.0f, hd), Vector3(0, 0.5f, 0), can_dk, Vector2());
		mb.quad(Vector3(sx * (hw + 0.1f), wall - 0.05f, -hd - 0.1f), Vector3(0, ht, -hd - 0.1f), Vector3(0, ht, hd + 0.1f), Vector3(sx * (hw + 0.1f), wall - 0.05f, hd + 0.1f), Vector3(0, 0.0f, 0), can, Vector2());
	}
	for (float sz : { -1.0f, 1.0f }) {
		const Vector3 c(0, 0.6f, 0);
		mb.quad(Vector3(-hw, 0.0f, sz * hd), Vector3(hw, 0.0f, sz * hd), Vector3(hw, wall, sz * hd), Vector3(-hw, wall, sz * hd), c, can_dk, Vector2());
		mb.tri(Vector3(-hw, wall, sz * hd), Vector3(hw, wall, sz * hd), Vector3(0, ht, sz * hd), c, can_dk, Vector2());
	}
	face(mb, Vector3(-0.35f, 0.0f, hd + 0.005f), Vector3(0.7f, 0, 0), Vector3(0, 1.2f, 0), Vector3(0, 0, 1), hx(0x1E2318)); // doorway
	cyl(mb, Vector3(-0.4f, 1.25f, hd + 0.06f), Vector3(0.4f, 1.25f, hd + 0.06f), 0.08f, 0.08f, 6, can_dk); // rolled flap
	beam(mb, Vector3(0, ht + 0.02f, -hd - 0.2f), Vector3(0, ht + 0.02f, hd + 0.2f), 0.035f, C_TIMBER);
	for (float sz : { -1.0f, 1.0f }) {
		beam(mb, Vector3(0, 0.0f, sz * (hd + 0.12f)), Vector3(0, ht + 0.05f, sz * (hd + 0.12f)), 0.03f, C_TIMBER);
		beam(mb, Vector3(0, ht, sz * (hd + 0.12f)), Vector3(0, 0.02f, sz * (hd + 0.9f)), 0.008f, hx(0x8C8268)); // guy rope
	}
	// Seams over the roof (darker bands), pegs and ropes along the sides, a sandbag on the skirt.
	for (int k = 0; k < 3; ++k) {
		const float z = -hd + 0.25f + k * (2.0f * hd - 0.5f) * 0.5f;
		for (float sx : { -1.0f, 1.0f }) {
			face(mb, Vector3(sx * (hw + 0.1f), wall - 0.04f, z - 0.04f) + Vector3(0, 0.01f, 0), Vector3(-sx * (hw + 0.1f), ht - wall + 0.04f, 0), Vector3(0, 0, 0.08f),
					Vector3(sx * 0.7f, 0.7f, 0).normalized(), can_dk);
			beam(mb, Vector3(sx * (hw + 0.1f), wall, z), Vector3(sx * (hw + 0.5f), 0.02f, z), 0.008f, hx(0x8C8268));
			abox(mb, Vector3(sx * (hw + 0.5f) - 0.03f, 0.0f, z - 0.03f), Vector3(sx * (hw + 0.5f) + 0.03f, 0.12f, z + 0.03f), C_TIMBER);
		}
	}
	sandbag(mb, Vector3(hw + 0.12f, 0.0f, -hd + 0.3f), 1.57f, 0.24f, 0.13f, 0.15f, 3u);
	sandbag(mb, Vector3(-hw - 0.12f, 0.0f, hd - 0.4f), 1.57f, 0.24f, 0.13f, 0.15f, 4u);
	ground_ao(mb, 0.0f, 0.6f, 0.66f);
}

void hand_pump(MeshBuilder &mb) {
	abox(mb, Vector3(-0.6f, -0.1f, -0.6f), Vector3(0.6f, 0.15f, 0.6f), C_CONC);
	face(mb, Vector3(-0.4f, 0.151f, -0.55f), Vector3(0.6f, 0, 0), Vector3(0, 0, 0.5f), Vector3(0, 1, 0), hx(0x4E4C46)); // wet patch
	cyl(mb, Vector3(0, 0.15f, 0), Vector3(0, 1.15f, 0), 0.15f, 0.12f, 8, C_DARK);
	cyl(mb, Vector3(0, 1.15f, 0), Vector3(0, 1.25f, 0), 0.14f, 0.08f, 8, C_DARK);
	cyl(mb, Vector3(0, 0.9f, -0.05f), Vector3(0, 0.88f, -0.45f), 0.04f, 0.035f, 6, C_DARK);
	beam(mb, Vector3(0, 1.2f, -0.05f), Vector3(0, 1.45f, 0.75f), 0.03f, C_DARK);
	cyl(mb, Vector3(0, 0.15f, -0.55f), Vector3(0, 0.45f, -0.55f), 0.22f, 0.25f, 10, C_TIMBER_LT);
	ground_ao(mb, 0.0f, 0.5f, 0.65f);
}

void water_pump(MeshBuilder &mb) {
	abox(mb, Vector3(-0.8f, -0.1f, -0.8f), Vector3(0.8f, 0.15f, 0.8f), C_CONC);
	abox(mb, Vector3(-0.6f, 0.15f, -0.5f), Vector3(0.6f, 1.45f, 0.5f), C_OLIVE);
	abox(mb, Vector3(-0.675f, 1.45f, -0.575f), Vector3(0.675f, 1.53f, 0.575f), C_DARK);
	face(mb, Vector3(-0.25f, 0.2f, 0.501f), Vector3(0.5f, 0, 0), Vector3(0, 1.0f, 0), Vector3(0, 0, 1), C_OLIVE_DK); // door
	face(mb, Vector3(-0.15f, 1.2f, 0.502f), Vector3(0.3f, 0, 0), Vector3(0, 0.08f, 0), Vector3(0, 0, 1), C_SODIUM);
	cyl(mb, Vector3(0.6f, 0.5f, 0), Vector3(1.45f, 0.5f, 0), 0.09f, 0.09f, 8, C_STEEL, false);
	cyl(mb, Vector3(0.9f, 0.5f, 0), Vector3(0.9f, 0.85f, 0), 0.06f, 0.06f, 6, C_STEEL); // valve stem
	cyl(mb, Vector3(0.9f, 0.88f, 0), Vector3(0.9f, 0.9f, 0), 0.14f, 0.14f, 8, hx(0x7A2A20)); // red hand wheel
	ground_ao(mb, 0.0f, 0.6f, 0.62f);
}

void farmhouse(MeshBuilder &mb, MeshBuilder &glass, float W, float H) {
	// Same build as the map houses, a little smaller (keeps the old 2.4 m wall feel close enough).
	house(mb, glass, W - 0.2f, H - 0.2f, 1.6f, hx(0x8A8172), hx(0x5A2E26), 0x5EEDu);
}

void pole(MeshBuilder &mb) {
	// Tall enough that the cables (attach_point 6.9 m) clear the tier 7 wall walkway with a soldier
	// on it (DPWorld::cable_max_sag).
	cyl(mb, Vector3(0, -0.3f, 0), Vector3(0, 7.3f, 0), 0.12f, 0.08f, 7, C_TIMBER);
	abox(mb, Vector3(-0.65f, 6.85f, -0.045f), Vector3(0.65f, 6.94f, 0.045f), C_TIMBER);
	for (float x : { -0.55f, 0.0f, 0.55f }) {
		cyl(mb, Vector3(x, 6.94f, 0), Vector3(x, 7.08f, 0), 0.035f, 0.025f, 6, hx(0x6E7A6C)); // insulators
	}
	beam(mb, Vector3(0, 5.9f, 0), Vector3(-0.5f, 6.85f, 0), 0.025f, C_TIMBER); // brace
	beam(mb, Vector3(0, 6.55f, 0.0f), Vector3(0, 6.55f, -0.3f), 0.02f, C_DARK); // lamp arm
	abox(mb, Vector3(-0.08f, 6.45f, -0.35f), Vector3(0.08f, 6.55f, -0.05f), C_DARK); // lamp head
	abox(mb, Vector3(-0.15f, 2.6f, 0.1f), Vector3(0.15f, 3.0f, 0.24f), C_OLIVE); // fuse box
	beam(mb, Vector3(0, 3.0f, 0.17f), Vector3(0, 6.8f, 0.1f), 0.012f, C_CABLE);
	face(mb, Vector3(-0.08f, 1.6f, 0.11f), Vector3(0.16f, 0, 0), Vector3(0, 0.08f, 0), Vector3(0, 0, 1), C_SODIUM); // number tag
}


void pylon(MeshBuilder &mb, int level, bool lamp) {
	// Building levels. Level 1 power pylon: 10 m concrete pole, wide cross-arm, stay wire.
	// Level 2 HV pylon: 16 m galvanised lattice tower with two cross-arms and hanging insulator
	// strings. Both keep the street lamp at 6.5 m (same arm as bld::pole) and a fuse box.
	if (level <= 1) {
		cyl(mb, Vector3(0, -0.3f, 0), Vector3(0, 10.2f, 0), 0.17f, 0.1f, 8, C_CONC);
		abox(mb, Vector3(-1.1f, 9.55f, -0.06f), Vector3(1.1f, 9.7f, 0.06f), C_STEEL);
		for (float x : { -0.95f, -0.35f, 0.35f, 0.95f }) {
			cyl(mb, Vector3(x, 9.7f, 0), Vector3(x, 9.9f, 0), 0.045f, 0.03f, 6, hx(0x6E7A6C));
		}
		beam(mb, Vector3(0, 8.7f, 0), Vector3(-0.9f, 9.55f, 0), 0.03f, C_STEEL);
		beam(mb, Vector3(0, 8.7f, 0), Vector3(0.9f, 9.55f, 0), 0.03f, C_STEEL);
		beam(mb, Vector3(0, 9.0f, 0), Vector3(0, 0.0f, 2.6f), 0.008f, C_CABLE); // stay wire
		abox(mb, Vector3(-0.1f, -0.1f, 2.5f), Vector3(0.1f, 0.1f, 2.7f), C_CONC);
	} else {
		const float top = 16.0f, base = 0.85f, topw = 0.3f;
		auto L = [&](float sx, float sz, float y) {
			const float w = base + (topw - base) * std::min(1.0f, y / (top - 2.0f));
			return Vector3(sx * w, y, sz * w);
		};
		for (int i = 0; i < 4; ++i) {
			const float sx = (i & 1) ? 1.0f : -1.0f, sz = (i & 2) ? 1.0f : -1.0f;
			beam(mb, L(sx, sz, 0.0f), L(sx, sz, top), 0.05f, C_GALV);
			abox(mb, L(sx, sz, 0.0f) + Vector3(-0.2f, -0.3f, -0.2f), L(sx, sz, 0.0f) + Vector3(0.2f, 0.12f, 0.2f), C_CONC);
		}
		const int bays = 7;
		for (int k = 0; k < bays; ++k) {
			const float y0 = top * k / bays, y1 = top * (k + 1) / bays;
			for (int f = 0; f < 4; ++f) {
				const float a = (f == 0 || f == 3) ? -1.0f : 1.0f;
				const bool along_x = f < 2;
				auto P = [&](float t, float y) { return along_x ? L(t, a, y) : L(a, t, y); };
				beam(mb, P(-1.0f, y0), P(1.0f, y1), 0.022f, C_GALV);
				beam(mb, P(1.0f, y0), P(-1.0f, y1), 0.022f, C_GALV);
				beam(mb, P(-1.0f, y1), P(1.0f, y1), 0.025f, C_GALV);
			}
		}
		// Two cross-arms (lower one wider) with insulator strings, an earth-wire peak.
		for (const float y : { 12.6f, 14.6f }) {
			const float span = y < 13.0f ? 2.4f : 1.8f;
			beam(mb, Vector3(-span, y, 0), Vector3(span, y, 0), 0.05f, C_GALV);
			beam(mb, Vector3(-span, y, 0), Vector3(-0.3f, y + 0.8f, 0), 0.025f, C_GALV);
			beam(mb, Vector3(span, y, 0), Vector3(0.3f, y + 0.8f, 0), 0.025f, C_GALV);
			for (float x : { -span + 0.15f, span - 0.15f }) {
				cyl(mb, Vector3(x, y, 0), Vector3(x, y - 0.75f, 0), 0.06f, 0.06f, 6, hx(0x6E7A6C));
			}
		}
		beam(mb, L(-1, 0, top), Vector3(0, top + 1.2f, 0), 0.03f, C_GALV);
		beam(mb, L(1, 0, top), Vector3(0, top + 1.2f, 0), 0.03f, C_GALV);
		// Danger plate and anti-climb band.
		face(mb, Vector3(-0.15f, 2.2f, base * 0.86f + 0.02f), Vector3(0.3f, 0, 0), Vector3(0, 0.3f, 0), Vector3(0, 0, 1), C_SODIUM);
		abox(mb, Vector3(-0.8f, 3.0f, -0.8f), Vector3(0.8f, 3.08f, 0.8f), C_DARK, true);
	}
	if (!lamp) {
		return;
	}
	beam(mb, Vector3(0, 6.55f, 0.0f), Vector3(0, 6.55f, -0.45f), 0.02f, C_DARK); // lamp arm
	abox(mb, Vector3(-0.08f, 6.45f, -0.5f), Vector3(0.08f, 6.55f, -0.2f), C_DARK); // lamp head
	abox(mb, Vector3(-0.15f, 2.6f, 0.12f), Vector3(0.15f, 3.0f, 0.26f), C_OLIVE); // fuse box
}

// Balance pass 1: supply depot. Fenced gravel yard where High Command's convoys drop building
// loads: a concrete pad, chain-link fence on posts with an open gateway, pallets of cement bags,
// lumber stacks, a 20 ft container with sodium stripes, a forklift-ish tug and drums.
void supply_depot(MeshBuilder &mb, float W, float H, uint32_t seed) {
	const float hx2 = W * 0.5f - 0.15f, hz2 = H * 0.5f - 0.15f;
	abox(mb, Vector3(-hx2, -0.2f, -hz2), Vector3(hx2, 0.06f, hz2), hx(0x77746B)); // gravel pad
	abox(mb, Vector3(-hx2 + 0.6f, 0.06f, -hz2 + 0.6f), Vector3(hx2 - 0.6f, 0.1f, -0.2f), C_CONC); // unloading slab
	// Fence: posts every ~1.5 m, two rails, a gap of 2.4 m in the +Z side (gateway).
	auto fence = [&](const Vector3 &a, const Vector3 &b, float gap_lo, float gap_hi) {
		const float len = (b - a).length();
		const Vector3 d = (b - a) / len;
		const int n = std::max(2, static_cast<int>(len / 1.5f));
		for (int i = 0; i <= n; ++i) {
			const float t = len * static_cast<float>(i) / static_cast<float>(n);
			if (t > gap_lo + 0.05f && t < gap_hi - 0.05f) {
				continue;
			}
			const Vector3 p = a + d * t;
			cyl(mb, p, p + Vector3(0, 1.9f, 0), 0.05f, 0.05f, 6, C_GALV);
		}
		auto rail = [&](float t0, float t1) {
			if (t1 - t0 < 0.1f) {
				return;
			}
			for (const float y : { 0.15f, 1.85f }) {
				const Vector3 p0 = a + d * t0 + Vector3(0, y, 0), p1 = a + d * t1 + Vector3(0, y, 0);
				cyl(mb, p0, p1, 0.03f, 0.03f, 5, C_GALV, false);
			}
			// Mesh panel: a thin dark face both ways (reads as chain-link from the game camera).
			const Vector3 out(-d.z, 0, d.x);
			const Vector3 p = a + d * t0 + Vector3(0, 0.15f, 0);
			face(mb, p, d * (t1 - t0), Vector3(0, 1.7f, 0), out, hx(0x4E534F));
			face(mb, p + d * (t1 - t0), -d * (t1 - t0), Vector3(0, 1.7f, 0), -out, hx(0x4E534F));
		};
		rail(0.0f, std::min(len, gap_lo));
		rail(std::max(0.0f, gap_hi), len);
	};
	const float gx = W * 0.5f - 0.3f; // gateway centred on +Z
	fence(Vector3(-hx2, 0, -hz2), Vector3(hx2, 0, -hz2), 1e9f, 1e9f);
	fence(Vector3(hx2, 0, -hz2), Vector3(hx2, 0, hz2), 1e9f, 1e9f);
	fence(Vector3(-hx2, 0, hz2), Vector3(-hx2, 0, -hz2), 1e9f, 1e9f);
	fence(Vector3(-hx2, 0, hz2), Vector3(hx2, 0, hz2), gx - 1.2f, gx + 1.2f);
	// Container along -X with door bars and sodium hazard stripes.
	const Vector3 c0(-hx2 + 0.4f, 0.06f, -hz2 + 0.5f), c1(-hx2 + 2.85f, 2.65f, -hz2 + 0.5f + 1.2f * 0 + 4.2f);
	abox(mb, c0, c1, hx(0x4F5A3C));
	for (int k = 1; k < 14; ++k) {
		const float z = c0.z + (c1.z - c0.z) * static_cast<float>(k) / 14.0f;
		face(mb, Vector3(c1.x + 0.01f, 0.2f, z - 0.05f), Vector3(0, 0, 0.1f), Vector3(0, 2.3f, 0), Vector3(1, 0, 0), hx(0x434D33));
	}
	for (int k = 0; k < 6; ++k) {
		face(mb, Vector3(c0.x + 0.25f + 0.4f * k, 2.66f, c1.z - 0.35f), Vector3(0.2f, 0, 0), Vector3(0, 0, 0.3f), Vector3(0, 1, 0), k % 2 ? C_HAZ_DK : C_SODIUM);
	}
	// Pallets of cement bags and lumber stacks, varied per depot.
	uint32_t h = seed * 2654435761u + 17u;
	auto rnd = [&]() { h = h * 1664525u + 1013904223u; return static_cast<float>((h >> 8) & 0xFFFF) / 65535.0f; };
	for (int i = 0; i < 4; ++i) {
		const float x = -0.2f + 1.3f * static_cast<float>(i % 2), z = -hz2 + 0.9f + 1.4f * static_cast<float>(i / 2);
		abox(mb, Vector3(x - 0.55f, 0.1f, z - 0.55f), Vector3(x + 0.55f, 0.25f, z + 0.55f), C_PLANK); // pallet
		const int layers = 2 + static_cast<int>(rnd() * 3.0f);
		for (int l = 0; l < layers; ++l) {
			abox(mb, Vector3(x - 0.5f, 0.25f + 0.22f * l, z - 0.5f), Vector3(x + 0.5f, 0.45f + 0.22f * l, z + 0.5f), vary(C_BAG[(i + l) % 3], h, 0.06f));
		}
	}
	for (int i = 0; i < 2; ++i) {
		const float x = hx2 - 1.0f, z = -hz2 + 1.0f + 2.0f * static_cast<float>(i);
		const int layers = 3 + static_cast<int>(rnd() * 3.0f);
		for (int l = 0; l < layers; ++l) {
			abox(mb, Vector3(x - 0.15f, 0.1f + 0.06f + 0.16f * l, z - 0.75f), Vector3(x + 0.6f, 0.1f + 0.06f + 0.16f * l + 0.04f, z + 0.75f), C_TIMBER_LT); // bearer
			for (int b = 0; b < 4; ++b) {
				const float bx = x - 0.1f + 0.17f * b;
				abox(mb, Vector3(bx, 0.1f + 0.1f + 0.16f * l, z - 0.9f), Vector3(bx + 0.14f, 0.1f + 0.22f + 0.16f * l, z + 0.9f), vary(C_PLANK, h + b + l * 7u, 0.08f));
			}
		}
	}
	// Drums and a small site tug by the gateway.
	for (int i = 0; i < 3; ++i) {
		const Vector3 p(hx2 - 0.5f - 0.6f * i, 0.06f, hz2 - 0.6f);
		cyl(mb, p, p + Vector3(0, 0.9f, 0), 0.29f, 0.29f, 10, i == 1 ? C_RUST : hx(0x3E5A3A));
	}
	abox(mb, Vector3(-1.2f, 0.35f, hz2 - 2.2f), Vector3(0.0f, 1.0f, hz2 - 1.2f), C_SODIUM); // tug body
	abox(mb, Vector3(-1.1f, 1.0f, hz2 - 2.1f), Vector3(-0.5f, 1.9f, hz2 - 1.3f), C_DARK); // cab
	for (const float x : { -1.05f, -0.15f }) {
		for (const float z : { hz2 - 2.15f, hz2 - 1.25f }) {
			cyl(mb, Vector3(x, 0.3f, z), Vector3(x + 0.0f, 0.3f, z) + Vector3(0, 0, z > hz2 - 1.7f ? 0.1f : -0.1f), 0.28f, 0.28f, 10, C_DARK);
		}
	}
	ground_ao(mb, 0.0f, 0.9f, 0.6f);
}


// Balance pass 2: radio mast. Concrete foot, triangular lattice mast (~11 m) with guy wires,
// whip antennas, a pair of horn loudspeakers, a small equipment hut and a red beacon cap.
void radio_mast(MeshBuilder &mb) {
	abox(mb, Vector3(-0.85f, -0.2f, -0.85f), Vector3(0.85f, 0.15f, 0.85f), C_CONC);
	const float H = 11.0f, r = 0.32f;
	Vector3 leg[3];
	for (int i = 0; i < 3; ++i) {
		const float a = static_cast<float>(i) * 2.0943951f + 0.5f;
		leg[i] = Vector3(std::cos(a) * r, 0.0f, std::sin(a) * r);
		cyl(mb, leg[i] + Vector3(0, 0.15f, 0), leg[i] * 0.55f + Vector3(0, H, 0), 0.035f, 0.03f, 5, C_GALV, false);
	}
	// Zig-zag bracing between the legs every metre.
	for (int k = 0; k < 11; ++k) {
		const float y0 = 0.3f + static_cast<float>(k), y1 = y0 + 1.0f;
		const float s0 = 1.0f - 0.45f * y0 / H, s1 = 1.0f - 0.45f * y1 / H;
		for (int i = 0; i < 3; ++i) {
			const Vector3 a = leg[i] * s0 + Vector3(0, y0, 0), b = leg[(i + 1) % 3] * s1 + Vector3(0, y1, 0);
			cyl(mb, a, b, 0.015f, 0.015f, 4, C_GALV, false);
		}
	}
	// Guy wires to three anchors.
	for (int i = 0; i < 3; ++i) {
		const float a = static_cast<float>(i) * 2.0943951f + 0.5f;
		const Vector3 anchor(std::cos(a) * 2.6f, 0.05f, std::sin(a) * 2.6f);
		abox(mb, anchor - Vector3(0.15f, 0.1f, 0.15f), anchor + Vector3(0.15f, 0.12f, 0.15f), C_CONC_LT);
		cyl(mb, anchor + Vector3(0, 0.1f, 0), Vector3(0, H * 0.72f, 0) + leg[i] * 0.6f, 0.008f, 0.008f, 3, C_CABLE, false);
	}
	// Whip antennas, a dish-less panel and the beacon.
	cyl(mb, Vector3(0, H, 0), Vector3(0, H + 2.2f, 0), 0.03f, 0.01f, 5, C_STEEL, false);
	cyl(mb, Vector3(0.12f, H - 0.4f, 0), Vector3(0.12f, H + 1.2f, 0.0f), 0.02f, 0.008f, 4, C_STEEL, false);
	abox(mb, Vector3(-0.08f, H - 2.4f, 0.16f), Vector3(0.08f, H - 1.2f, 0.3f), C_WHITE); // panel antenna
	cyl(mb, Vector3(0, H + 2.2f, 0), Vector3(0, H + 2.42f, 0), 0.09f, 0.07f, 8, hx(0xC23A26)); // beacon
	// Horn loudspeakers facing two ways, 6 m up.
	for (const float d : { -1.0f, 1.0f }) {
		const Vector3 base(0, 6.2f, 0);
		cyl(mb, base + Vector3(d * 0.1f, 0, 0), base + Vector3(d * 0.7f, -0.12f, 0), 0.07f, 0.26f, 8, hx(0x8F928A));
	}
	// Equipment hut beside the foot, with a cable tray up the mast.
	abox(mb, Vector3(0.55f, 0.15f, -0.95f), Vector3(1.0f, 1.25f, -0.35f), C_OLIVE);
	abox(mb, Vector3(0.5f, 1.25f, -1.0f), Vector3(1.05f, 1.33f, -0.3f), C_OLIVE_DK);
	cyl(mb, Vector3(0.6f, 1.1f, -0.4f), Vector3(0.05f, 3.0f, 0.0f), 0.025f, 0.025f, 4, C_CABLE, false);
	ground_ao(mb, 0.0f, 0.8f, 0.6f);
}

} // namespace bld
} // namespace godot
