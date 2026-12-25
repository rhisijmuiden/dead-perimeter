// Graphics phase 6 (FX 2), the DPWorld side: burning buildings (fires that grow as the HP falls,
// smoke columns, soot on the model), collapses of destroyed buildings (the visual sinks and tilts
// into a dust cloud and leaves a ruin), incoming artillery shell streaks and trees knocked over by
// blasts. Everything here is presentation: it reads the core, never changes it. The effects
// themselves live in DPFx (dp_fx.cpp) and DPLook (tree lean, dp_look.cpp).
#include "dp_world.h"

#include "dp_mesh.h"

#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <algorithm>
#include <cmath>

namespace godot {

namespace {

// Soot multiplied onto a burning structure (material_overlay, blend_mul): blotches and streaks
// rising up the faces in world space, darker with `amount`. Unshaded, no fog: it only darkens.
const char *CHAR_SHADER = R"(
shader_type spatial;
render_mode unshaded, blend_mul, depth_draw_never, cull_back, shadows_disabled, fog_disabled, specular_disabled;
uniform float amount = 0.5;
varying vec3 v_wp;
float h21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
	vec2 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(h21(i), h21(i + vec2(1.0, 0.0)), f.x), mix(h21(i + vec2(0.0, 1.0)), h21(i + vec2(1.0, 1.0)), f.x), f.y);
}
void vertex() {
	v_wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	float n = vnoise(v_wp.xz * 0.9 + v_wp.y * 0.35) * 0.6 + vnoise(v_wp.xz * 2.7 - v_wp.y) * 0.4;
	float streak = vnoise(vec2((v_wp.x + v_wp.z) * 1.8, v_wp.y * 0.25)); // soot climbing the walls
	float k = clamp(amount * (0.45 + 0.8 * n) * (0.75 + 0.5 * streak), 0.0, 0.9);
	ALBEDO = mix(vec3(1.0), vec3(0.16, 0.14, 0.12), k);
}
)";

bool timber_kind(dp::Kind k) {
	switch (k) {
		case dp::Kind::Tent:
		case dp::Kind::ResearchTent:
		case dp::Kind::Farmhouse:
		case dp::Kind::Barracks:
		case dp::Kind::MgNest:
		case dp::Kind::SupplyDepot:
		case dp::Kind::Searchlight:
		case dp::Kind::Field:
			return true;
		default:
			return false;
	}
}

// Kinds whose model comes down when destroyed (flat or batched ones just vanish as before).
bool collapses(dp::Kind k) {
	switch (k) {
		case dp::Kind::None:
		case dp::Kind::Wall:
		case dp::Kind::Gate:
		case dp::Kind::VehicleGate:
		case dp::Kind::Field:
		case dp::Kind::Helipad:
		case dp::Kind::Airstrip:
		case dp::Kind::Stairs:
		case dp::Kind::MotionSensor:
		case dp::Kind::Pole:
			return false;
		default:
			return true;
	}
}

// Rough model heights (m): where flames sit, how far a collapse sinks, how tall a ruin heaps up.
float model_height(dp::Kind k, int level) {
	switch (k) {
		case dp::Kind::CommandPost: return 3.4f;
		case dp::Kind::Barracks: return 3.2f;
		case dp::Kind::Warehouse: return 4.0f;
		case dp::Kind::Farmhouse: return 4.5f;
		case dp::Kind::Tent: return level > 0 ? 2.8f : 2.2f;
		case dp::Kind::ResearchTent: return 2.6f;
		case dp::Kind::Generator: return 1.8f;
		case dp::Kind::Battery: return 1.6f;
		case dp::Kind::WaterTower: return 6.0f;
		case dp::Kind::Windmill: return level >= 2 ? 18.0f : (level == 1 ? 12.0f : 8.0f);
		case dp::Kind::RadarTower: return 8.0f;
		case dp::Kind::RadioMast: return 12.0f;
		case dp::Kind::DroneStation: return 2.2f;
		case dp::Kind::Garage: return 3.5f;
		case dp::Kind::HeavyHangar: return 5.0f;
		case dp::Kind::SupplyDepot: return 2.5f;
		case dp::Kind::MgNest: return 4.0f;
		case dp::Kind::Ciws: return 2.5f;
		case dp::Kind::MortarPit: return 1.0f;
		case dp::Kind::Howitzer: return 1.6f;
		case dp::Kind::Searchlight: return 5.0f;
		default: return 1.5f;
	}
}

// Masts and towers burn at the foot; buildings on (and through) the roof.
float flame_lift(dp::Kind k, int level) {
	switch (k) {
		case dp::Kind::Windmill:
		case dp::Kind::RadarTower:
		case dp::Kind::RadioMast:
		case dp::Kind::WaterTower:
		case dp::Kind::Searchlight:
			return 0.6f;
		default:
			return model_height(k, level) * 0.8f;
	}
}

float h01(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
}

Color vary(const Color &c, uint32_t h, float amt) {
	const float k = 1.0f + (h01(h) - 0.5f) * 2.0f * amt;
	return Color(c.r * k, c.g * k, c.b * k, 1.0f);
}

// Box turned by yaw about Y and tipped by `tip` about its local X (rubble lying at an angle).
void rubble_box(MeshBuilder &mb, const Vector3 &c, const Vector3 &half, float yaw, float tip, const Color &col) {
	const Basis b = Basis(Vector3(0, 1, 0), yaw) * Basis(Vector3(1, 0, 0), tip);
	Vector3 k[8];
	const float sx[4] = { -1, 1, 1, -1 }, sz[4] = { -1, -1, 1, 1 };
	for (int i = 0; i < 4; ++i) {
		k[i] = c + b.xform(Vector3(sx[i] * half.x, -half.y, sz[i] * half.z));
		k[i + 4] = c + b.xform(Vector3(sx[i] * half.x, half.y, sz[i] * half.z));
	}
	mb.hex(k, col, Vector2(), true);
}

// A heap of debris on a hx x hz footprint: a low mound, broken blocks, charred beams (timber) or
// slabs and bent members (concrete / steel). Scorched dark.
void build_ruin(MeshBuilder &mb, float hx, float hz, float height, bool timber, uint32_t seed) {
	const Color soot(0.07f, 0.065f, 0.06f);
	const Color base = timber ? Color(0.2f, 0.16f, 0.12f) : Color(0.36f, 0.35f, 0.33f);
	const float mh = std::clamp(height * 0.22f, 0.35f, 1.3f);
	mb.block(Vector3(0, -0.05f, 0), Vector2(hx * 0.9f, hz * 0.9f), Vector2(hx * 0.45f, hz * 0.4f), mh, Vector3((h01(seed) - 0.5f) * hx * 0.3f, 0, 0),
			base.lerp(soot, 0.55f), Vector2());
	const int n = 8 + static_cast<int>(4.0f * (hx + hz));
	for (int i = 0; i < n; ++i) {
		const uint32_t h = seed + static_cast<uint32_t>(i) * 977u;
		const float x = (h01(h) * 2.0f - 1.0f) * hx * 1.05f, z = (h01(h + 1u) * 2.0f - 1.0f) * hz * 1.05f;
		const float r = std::sqrt((x * x) / (hx * hx + 0.01f) + (z * z) / (hz * hz + 0.01f));
		const float s = (0.18f + 0.35f * h01(h + 2u)) * (timber ? 0.8f : 1.0f);
		const float y = std::max(0.0f, mh * (1.0f - r)) + s * 0.4f;
		const Color c = vary(h01(h + 3u) < 0.45f ? soot : base, h + 4u, 0.25f);
		rubble_box(mb, Vector3(x, y, z), Vector3(s, s * 0.6f, s * 0.8f), h01(h + 5u) * 6.28f, (h01(h + 6u) - 0.5f) * 1.2f, c);
	}
	// Beams / slabs across the heap.
	const int beams = timber ? 6 : 3;
	for (int i = 0; i < beams; ++i) {
		const uint32_t h = seed + 5003u + static_cast<uint32_t>(i) * 613u;
		const float a = h01(h) * 6.28f;
		const float len = std::max(hx, hz) * (0.8f + 0.6f * h01(h + 1u));
		const Vector3 c((h01(h + 2u) - 0.5f) * hx, mh * (0.4f + 0.5f * h01(h + 3u)), (h01(h + 4u) - 0.5f) * hz);
		const Vector3 d(std::cos(a) * len * 0.5f, (h01(h + 5u) - 0.5f) * 0.8f, std::sin(a) * len * 0.5f);
		if (timber) {
			mb.limb(c - d, c + d, 0.09f, 0.07f, vary(Color(0.09f, 0.07f, 0.055f), h + 6u, 0.3f), Vector2());
		} else {
			rubble_box(mb, c, Vector3(len * 0.35f, 0.09f, len * 0.22f), a, (h01(h + 7u) - 0.5f) * 0.9f, vary(base.lerp(soot, 0.3f), h + 8u, 0.15f));
		}
	}
}

void hide_lights(Node *n) {
	if (!n) {
		return;
	}
	if (Light3D *l = Object::cast_to<Light3D>(n)) {
		l->set_visible(false);
	}
	for (int i = 0; i < n->get_child_count(); ++i) {
		hide_lights(n->get_child(i));
	}
}

void overlay_tree(Node *n, const Ref<Material> &mat) {
	if (GeometryInstance3D *g = Object::cast_to<GeometryInstance3D>(n)) {
		// Glow sprites, beams and flashes are drawn without shadows: leave those alone.
		if (g->get_cast_shadows_setting() != GeometryInstance3D::SHADOW_CASTING_SETTING_OFF) {
			g->set_material_overlay(mat);
		}
	}
	for (int i = 0, c = n->get_child_count(); i < c; ++i) {
		overlay_tree(n->get_child(i), mat);
	}
}

} // namespace

void DPWorld::build_fx2() {
	collapses_.clear();
	ruins_.clear();
	pending_collapse_.clear();
	ruins_version_ = 0xFFFFFFFFu;
	if (m_incoming_.is_null()) {
		// Incoming shell: a short grey motion-blur streak (warm at night: the base fuze glows faintly).
		m_incoming_.instantiate();
		m_incoming_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		m_incoming_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		m_incoming_->set_albedo(Color(0.42f, 0.4f, 0.37f, 0.7f));
		m_incoming_->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
		Ref<Shader> sh;
		sh.instantiate();
		sh->set_code(CHAR_SHADER);
		for (int i = 0; i < 3; ++i) {
			m_char_[i].instantiate();
			m_char_[i]->set_shader(sh);
			m_char_[i]->set_shader_parameter("amount", 0.55f + 0.2f * static_cast<float>(i));
		}
	}
	Ref<BoxMesh> streak;
	streak.instantiate();
	streak->set_size(Vector3(0.22f, 0.22f, 1.0f));
	streak->set_material(m_incoming_);
	for (MeshInstance3D *&m : arty_streak_) {
		m = memnew(MeshInstance3D);
		m->set_mesh(streak);
		m->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		m->set_visible(false);
		content_->add_child(m);
	}
}

void DPWorld::set_char(StructVisual &v, int level) {
	level = std::clamp(level, 0, 3);
	if (level == v.char_level || !v.root) {
		return;
	}
	v.char_level = level;
	overlay_tree(v.root, level > 0 ? Ref<Material>(m_char_[level - 1]) : Ref<Material>());
}

void DPWorld::knock_trees(float x, float z, float r_full, float r_part) {
	const int cells = look_.knock_trees(game_, x, z, r_full, r_part);
	if (cells > 0) {
		fx_.tree_splinters(Vector3(x, ground(x, z), z), r_full + 1.0f, std::min(12, 2 + cells));
	}
}

void DPWorld::update_burning() {
	// Damaged structures (below 30 % HP) burn; walls and gates are left out (hundreds of cells; their
	// damage shows in the wall shader). Phase 6: the fire grows as the HP falls, big buildings catch
	// in two or three places and send up a smoke column, and the model chars (soot overlay).
	if (fx_burn_version_ != game_.structures_version || fx_burn_count_ != game_.structures.size()) {
		fx_burn_version_ = game_.structures_version;
		fx_burn_count_ = game_.structures.size();
		fx_burn_candidates_.clear();
		for (size_t i = 0; i < game_.structures.size(); ++i) {
			const dp::Kind k = game_.structures[i].kind;
			if (k != dp::Kind::None && k != dp::Kind::Wall && k != dp::Kind::Gate && k != dp::Kind::Pole) {
				fx_burn_candidates_.push_back(static_cast<int>(i));
			}
		}
	}
	for (int idx : fx_burn_candidates_) {
		const dp::Structure &s = game_.structures[static_cast<size_t>(idx)];
		StructVisual *v = static_cast<size_t>(idx) < visuals_.size() ? &visuals_[static_cast<size_t>(idx)] : nullptr;
		if (!s.alive() || s.kind == dp::Kind::Wall || s.kind == dp::Kind::Gate || s.kind == dp::Kind::Pole || s.max_hp <= 0.0f ||
				s.hp >= 0.3f * s.max_hp) {
			if (v && v->char_level > 0 && s.alive()) {
				set_char(*v, 0); // repaired
			}
			continue;
		}
		const float k = std::clamp((0.3f * s.max_hp - s.hp) / (0.3f * s.max_hp), 0.0f, 1.0f); // 0 just caught .. 1 nearly gone
		const dp::Vec2 c = s.center();
		float y = ground(c.x, c.y) + 0.1f;
		if (s.kind == dp::Kind::MgNest) {
			y += mg_deck_height(s.on_wall, s.tier) - 0.4f; // on the deck
		} else if (s.kind != dp::Kind::Airstrip && s.kind != dp::Kind::Helipad && s.kind != dp::Kind::Field) {
			y += flame_lift(s.kind, s.level) * (1.0f - 0.35f * k); // the roof sags as it burns
		}
		const int big = std::max(s.w, s.h);
		const float sz0 = std::clamp(0.45f + 0.18f * static_cast<float>(big), 0.5f, 1.3f);
		const float sz = sz0 * (0.75f + 0.85f * k);
		const bool column = big >= 2 && k > 0.3f;
		const uint32_t key = static_cast<uint32_t>(s.x) * 65536u + static_cast<uint32_t>(s.y) + 1u;
		fx_.keep_fire(key, Vector3(c.x, y, c.y), sz, column);
		const float hx = 0.5f * static_cast<float>(s.w) * dp::CELL, hz = 0.5f * static_cast<float>(s.h) * dp::CELL;
		if (big >= 3 && k > 0.35f) { // spreads to a second corner
			fx_.keep_fire(key ^ 0x40000000u, Vector3(c.x + 0.45f * hx, y - 0.3f, c.y - 0.4f * hz), sz * 0.75f);
		}
		if (big >= 4 && k > 0.65f) {
			fx_.keep_fire(key ^ 0x20000000u, Vector3(c.x - 0.45f * hx, y - 0.4f, c.y + 0.45f * hz), sz * 0.7f);
		}
		if (v) {
			set_char(*v, 1 + std::min(2, static_cast<int>(k * 3.0f)));
		}
	}
}

bool DPWorld::start_collapse(StructVisual &v) {
	if (!v.root || !collapses(v.kind) || pending_collapse_.empty()) {
		return false;
	}
	auto it = std::find_if(pending_collapse_.begin(), pending_collapse_.end(), [&](const dp::CellPos &c) { return c.x == v.x && c.y == v.y; });
	if (it == pending_collapse_.end()) {
		return false;
	}
	pending_collapse_.erase(it);
	int w = 1, h = 1, level = v.level;
	for (const dp::Structure &s : game_.structures) {
		if (!s.alive() && s.x == v.x && s.y == v.y) {
			w = s.w;
			h = s.h;
			break;
		}
	}
	Collapse c;
	c.root = v.root;
	c.xf0 = v.root->get_transform();
	c.x = v.x;
	c.y = v.y;
	c.w = w;
	c.h = h;
	c.hx = 0.5f * static_cast<float>(w) * dp::CELL;
	c.hz = 0.5f * static_cast<float>(h) * dp::CELL;
	c.height = model_height(v.kind, level);
	c.timber = timber_kind(v.kind);
	const uint32_t seed = static_cast<uint32_t>(v.x) * 73856093u ^ static_cast<uint32_t>(v.y) * 19349663u;
	const float a = h01(seed) * 6.2832f;
	c.axis = Vector3(std::cos(a), 0.0f, std::sin(a));
	// Tall thin things topple further; buildings sag and lean a little.
	const float slender = c.height / std::max(0.8f, std::max(c.hx, c.hz));
	c.tilt = slender > 2.5f ? 1.2f : 0.12f + 0.12f * h01(seed + 1u);
	c.dur = slender > 2.5f ? 2.2f : 2.0f + 0.4f * std::min(c.hx, c.hz) / 3.0f;
	if (fx_.ready()) {
		const Vector3 p = c.xf0.origin;
		fx_.collapse_dust(Vector3(p.x, ground(p.x, p.z), p.z), c.hx, c.hz, c.height, c.timber);
	}
	hide_lights(v.root); // alert lights, floods and searchlights die with the building
	if (v.char_level == 0) {
		overlay_tree(v.root, m_char_[1]); // it was burning or blown apart: the falling model is sooted
	}
	collapses_.push_back(c);
	v.root = nullptr;
	return true;
}

void DPWorld::finish_collapse(const Collapse &c) {
	if (c.root) {
		c.root->queue_free();
	}
	// The ruin stays until something is built on its cells (or the cap drops the oldest).
	MeshBuilder mb;
	const uint32_t seed = static_cast<uint32_t>(c.x) * 2654435761u ^ static_cast<uint32_t>(c.y) * 40503u;
	build_ruin(mb, c.hx, c.hz, c.height, c.timber, seed);
	Node3D *node = memnew(Node3D);
	node->set_position(c.xf0.origin);
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_mesh(mb.build(m_model_));
	node->add_child(mi);
	content_->add_child(node);
	Ruin r;
	r.node = node;
	r.x = c.x;
	r.y = c.y;
	r.w = c.w;
	r.h = c.h;
	ruins_.push_back(r);
	ruins_version_ = 0xFFFFFFFFu; // re-check next frame: the player may have built here during the fall
	constexpr size_t RUINS_MAX = 64;
	if (ruins_.size() > RUINS_MAX) {
		ruins_.front().node->queue_free();
		ruins_.erase(ruins_.begin());
	}
	if (fx_.ready()) {
		const Vector3 p = c.xf0.origin;
		fx_.scorch(Vector3(p.x, ground(p.x, p.z), p.z), std::max(c.hx, c.hz) + 1.0f, 600.0f);
	}
}

static constexpr float ROCKET_BURN_S = 2.2f; // render: motor glow and trail after the launch

void DPWorld::update_arty_streaks(float sim) {
	// Incoming shells: drawn only for the last ~1.4 s (the whistle), a short streak along the arc
	// stretched by its speed. Newest shells first; at most ARTY_STREAKS.
	const std::vector<dp::Shell> &shells = game_.shells();
	if (m_incoming_.is_valid()) { // unshaded, so follow the daylight: a dim warm smear at night, not a grey bar
		const float d = std::clamp(daylight_, 0.0f, 1.0f);
		const Color c = Color(0.13f, 0.085f, 0.06f, 0.45f).lerp(Color(0.42f, 0.4f, 0.37f, 0.7f), d);
		if (!c.is_equal_approx(m_incoming_->get_albedo())) {
			m_incoming_->set_albedo(c);
		}
	}
	// Rockets: a white trail while the motor burns (fixed steps along the arc, so it does not depend on the frame rate).
	for (const dp::Shell &sh : shells) {
		constexpr float STEP_S = 1.0f / 30.0f;
		if (!dp::is_rocket(sh.type) || sim <= 0.0f || sh.t - sim > ROCKET_BURN_S || sh.flight <= 0.0f || !fx_.ready()) {
			continue;
		}
		const float g0 = ground(sh.x0, sh.y0);
		auto at = [&](float t) {
			const float u = std::clamp(t / sh.flight, 0.0f, 1.0f);
			return Vector3(sh.x0 + (sh.x1 - sh.x0) * u, g0 + 3.5f + 4.0f * sh.apex * u * (1.0f - u), sh.y0 + (sh.y1 - sh.y0) * u);
		};
		const int n1 = static_cast<int>(std::min(sh.t, ROCKET_BURN_S) / STEP_S), n0 = static_cast<int>(std::max(0.0f, sh.t - sim) / STEP_S);
		for (int i = std::max(n0 + 1, n1 - 5); i <= n1; ++i) {
			const float t = static_cast<float>(i) * STEP_S;
			fx_.rocket_trail(at(t), at(t + 0.05f) - at(t), i == n1);
		}
	}
	int used = 0;
	for (size_t k = shells.size(); k-- > 0 && used < ARTY_STREAKS;) {
		const dp::Shell &sh = shells[k];
		const float left = sh.flight - sh.t;
		if (left > 1.4f || left < 0.0f || sh.flight <= 0.0f || sh.type == dp::ShellType::Illum) { // a flare bursts high up
			continue;
		}
		auto at = [&](float t) {
			const float u = std::clamp(t / sh.flight, 0.0f, 1.0f);
			const float x = sh.x0 + (sh.x1 - sh.x0) * u, z = sh.y0 + (sh.y1 - sh.y0) * u;
			const float g0 = ground(sh.x0, sh.y0), g1 = ground(sh.x1, sh.y1);
			return Vector3(x, g0 + (g1 - g0) * u + 4.0f * sh.apex * u * (1.0f - u) + 1.0f, z);
		};
		const Vector3 head = at(sh.t);
		const Vector3 vel = (at(sh.t + 0.05f) - head) / 0.05f;
		const float speed = vel.length();
		if (speed < 1.0f) {
			continue;
		}
		const Vector3 dir = vel / speed;
		const bool how = sh.kind == dp::Kind::Howitzer || dp::is_rocket(sh.type);
		// Exaggerated on purpose: a real shell is a blur a few centimetres wide, too thin to see at the
		// game's camera distance.
		const float len = std::clamp(speed * 0.08f, 4.0f, 18.0f);
		const float thick = how ? 3.2f : 2.3f;
		const Vector3 up = std::fabs(dir.y) > 0.95f ? Vector3(1, 0, 0) : Vector3(0, 1, 0);
		Basis b = Basis::looking_at(dir, up);
		b.scale_local(Vector3(thick, thick, len));
		MeshInstance3D *m = arty_streak_[used++];
		m->set_transform(Transform3D(b, head - dir * (len * 0.5f)));
		if (!m->is_visible()) {
			m->set_visible(true);
		}
	}
	for (int i = used; i < ARTY_STREAKS; ++i) {
		if (arty_streak_[i] && arty_streak_[i]->is_visible()) {
			arty_streak_[i]->set_visible(false);
		}
	}
}

void DPWorld::update_fx2(float real_dt) {
	const float sim = real_dt * static_cast<float>(time_scale_);
	// Collapses: hold for a beat (it shudders), then sink faster and faster while it tips over.
	for (size_t i = 0; i < collapses_.size();) {
		Collapse &c = collapses_[i];
		c.t += sim;
		const float u = std::clamp(c.t / c.dur, 0.0f, 1.0f);
		if (u >= 1.0f) {
			finish_collapse(c);
			collapses_.erase(collapses_.begin() + static_cast<long>(i));
			continue;
		}
		const float s = std::clamp((u - 0.12f) / 0.88f, 0.0f, 1.0f);
		const float fall = s * s;
		Vector3 jit;
		if (u < 0.2f) {
			const float ph = c.t * 47.0f;
			jit = Vector3(std::sin(ph), 0.0f, std::cos(ph * 1.3f)) * (0.05f * (1.0f - u / 0.2f));
		}
		const float sink = (c.height * 0.85f + 0.3f) * fall;
		const Basis tipped = Basis(c.axis, c.tilt * fall) * Basis().scaled(Vector3(1.0f, 1.0f - 0.3f * fall, 1.0f));
		c.root->set_transform(Transform3D(tipped * c.xf0.basis, c.xf0.origin + jit - Vector3(0, sink, 0)));
		if (!c.second && u > 0.6f) {
			c.second = true; // the roof hits the ground: a second, lower dust wave
			if (fx_.ready()) {
				const Vector3 p = c.xf0.origin;
				fx_.collapse_dust(Vector3(p.x, ground(p.x, p.z), p.z), c.hx * 0.8f, c.hz * 0.8f, c.height * 0.3f, c.timber);
			}
		}
		++i;
	}
	// Ruins under new buildings go (checked when the structures change).
	if (ruins_version_ != game_.structures_version) {
		ruins_version_ = game_.structures_version;
		for (size_t i = 0; i < ruins_.size();) {
			const Ruin &r = ruins_[i];
			bool built = false;
			for (int oy = 0; oy < r.h && !built; ++oy) {
				for (int ox = 0; ox < r.w && !built; ++ox) {
					const dp::Structure *s = game_.structure_at(dp::CellPos{ r.x + ox, r.y + oy });
					built = s && s->alive();
				}
			}
			if (built) {
				r.node->queue_free();
				ruins_.erase(ruins_.begin() + static_cast<long>(i));
			} else {
				++i;
			}
		}
	}
	pending_collapse_.clear(); // a destroyed structure whose visual was not rebuilt this frame just vanishes
	update_arty_streaks(sim);
	look_.update_lean(sim);
}

} // namespace godot
