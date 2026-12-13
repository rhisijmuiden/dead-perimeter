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
#include <godot_cpp/classes/prism_mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/torus_mesh.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>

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

// Pole lamps lit at the same time (each is an OmniLight3D; see make_visual).
constexpr int POLE_LAMPS_MAX = 16;

const AABB MAP_AABB(Vector3(-10, -20, -10), Vector3(dp::MAP_W *dp::CELL + 20, 80, dp::MAP_H *dp::CELL + 20));

} // namespace

// ---------------------------------------------------------------- MMBatch

void MMBatch::init(Node3D *parent, const Ref<Mesh> &mesh, bool use_colors, bool cast_shadows, int reserve, bool per_frame) {
	colors = use_colors;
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

void MMBatch::set_color(int index, const Color &c) {
	if (!colors || index < 0 || index >= count) {
		return;
	}
	mm->set_instance_color(index, c);
	float *p = bufs[cur].ptrw() + static_cast<int64_t>(index) * 16;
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
	sun_->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, 160.0f);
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
	m_muzzle_ = make_mat(C_MUZZLE);
	m_muzzle_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_muzzle_->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m_muzzle_->set_emission(C_MUZZLE);
	m_muzzle_->set_emission_energy_multiplier(6.0f);
	m_tracer_ = make_mat(hex(0xFFD27A));
	m_tracer_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_tracer_->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m_tracer_->set_emission(hex(0xFFC060));
	m_tracer_->set_emission_energy_multiplier(8.0f);
	m_smoke_ = make_mat(Color(1, 1, 1, 1), 1.0f);
	m_smoke_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	m_smoke_->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, make_puff_texture());
	m_smoke_->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	m_smoke_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_smoke_->set_billboard_mode(BaseMaterial3D::BILLBOARD_PARTICLES);
	m_smoke_->set_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true);
	// Walkers: vertex-coloured clothes plus a faint cold self-light and rim so the silhouettes
	// stay readable in the moonlight without looking lit by anything in particular.
	m_zombie_ = make_mat(Color(1, 1, 1), 0.85f);
	m_zombie_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	m_zombie_->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	m_zombie_->set_emission(hex(0x8FA0B8));
	m_zombie_->set_emission_energy_multiplier(0.0f); // driven by update_lighting (night only)
	m_zombie_->set_feature(BaseMaterial3D::FEATURE_RIM, true);
	m_zombie_->set_rim(0.6f);
	m_zombie_->set_rim_tint(0.3f);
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

	Ref<BoxMesh> panel = box(Vector3(0.1f, 1.0f, 1.0f), vcol);
	Ref<BoxMesh> post = box(Vector3(0.14f, 1.25f, 0.14f), m_dark_metal_);
	Ref<BoxMesh> wire = box(Vector3(0.32f, 0.2f, 1.0f), m_wire_);
	Ref<BoxMesh> chunk = box(Vector3(0.7f, 0.25f, 0.5f), vcol);
	wall_panels_.init(content_, panel, true);
	wall_posts_.init(content_, post, false);
	wall_wire_.init(content_, wire, false, false);
	rubble_.init(content_, chunk, true, false);

	lines_.init(content_, box(Vector3(0.035f, 0.035f, 1.0f), m_cable_), false, false);
	tracers_mm_.init(content_, box(Vector3(0.06f, 0.06f, 1.0f), m_tracer_), false, false);

	Ref<CapsuleMesh> body;
	body.instantiate();
	body->set_radius(0.25f);
	body->set_height(1.75f);
	body->set_radial_segments(8);
	body->set_rings(2);
	body->set_material(m_zombie_);
	zombies_.init(content_, body, true, true, 2048, true); // GDD target: 2,000 visible
	tracers_mm_.double_buffer = true;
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
// Wall damage tint is quantised so a wall under attack is recoloured a few dozen times over its
// life, not every frame.
constexpr int WALL_SHADES = 32;
int wall_shade(const dp::Structure &s) {
	const float dmg = 1.0f - std::clamp(s.hp / s.max_hp, 0.0f, 1.0f);
	return static_cast<int>(std::lround(dmg * static_cast<float>(WALL_SHADES)));
}
Color wall_color(int shade) {
	return C_BARRIER.lerp(C_DAMAGE, static_cast<float>(shade) / static_cast<float>(WALL_SHADES));
}
} // namespace

// Full rebuild of wall geometry: only when structures are added/removed. Damage goes through
// update_wall_colors(), which touches just the panels of walls whose tint changed.
void DPWorld::rebuild_walls() {
	++stat_wall_rebuilds_;
	wall_panel_ranges_.clear();
	struct Seg {
		Vector3 mid;
		float yaw;
		float len;
		Color col;
	};
	std::vector<Seg> segs;
	std::vector<Vector3> posts;
	auto is_wallish = [&](int x, int y) {
		const dp::Structure *s = game_.structure_at({ x, y });
		return s && (s->kind == dp::Kind::Wall || s->kind == dp::Kind::Gate);
	};
	for (size_t si = 0; si < game_.structures.size(); ++si) {
		const dp::Structure &s = game_.structures[si];
		if (s.kind != dp::Kind::Wall) {
			continue;
		}
		const dp::Vec2 c = dp::cell_center(s.x, s.y);
		WallPanels range;
		range.structure = static_cast<int>(si);
		range.first = static_cast<int>(segs.size());
		range.shade = wall_shade(s);
		const Color col = wall_color(range.shade);
		posts.push_back(world_pos(c.x, c.y, 0.62f));
		bool any = false;
		static const int DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
		static const int DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
		for (int k = 0; k < 8; ++k) {
			const int nx = s.x + DX[k], ny = s.y + DY[k];
			if (!is_wallish(nx, ny)) {
				continue;
			}
			if (k >= 4 && (is_wallish(s.x + DX[k], s.y) || is_wallish(s.x, s.y + DY[k]))) {
				continue; // orthogonal links already close this corner
			}
			any = true;
			const float hx = static_cast<float>(DX[k]) * dp::CELL * 0.5f, hy = static_cast<float>(DY[k]) * dp::CELL * 0.5f;
			const float mx = c.x + hx * 0.5f, my = c.y + hy * 0.5f;
			Seg sg;
			sg.mid = world_pos(mx, my, 0.58f);
			sg.yaw = dp::yaw_of(hx, hy);
			sg.len = std::sqrt(hx * hx + hy * hy) + 0.02f;
			sg.col = col;
			segs.push_back(sg);
		}
		if (!any) {
			Seg sg;
			sg.mid = world_pos(c.x, c.y, 0.58f);
			sg.yaw = dp::yaw_of(1.0f, 0.0f);
			sg.len = 1.8f;
			sg.col = col;
			segs.push_back(sg);
		}
		range.count = static_cast<int>(segs.size()) - range.first;
		wall_panel_ranges_.push_back(range);
	}
	float *pp = wall_panels_.begin(static_cast<int>(segs.size()));
	float *wp = wall_wire_.begin(static_cast<int>(segs.size()));
	for (size_t i = 0; i < segs.size(); ++i) {
		const Seg &s = segs[i];
		put_yaw(pp + i * 16, s.yaw, Vector3(1, 1, s.len), s.mid);
		put_color(pp + i * 16, s.col);
		put_yaw(wp + i * 12, s.yaw, Vector3(1, 1, s.len), s.mid + Vector3(0, 0.62f, 0));
	}
	wall_panels_.end();
	wall_wire_.end();
	float *op = wall_posts_.begin(static_cast<int>(posts.size()));
	for (size_t i = 0; i < posts.size(); ++i) {
		put_yaw(op + i * 12, 0.0f, Vector3(1, 1, 1), posts[i]);
	}
	wall_posts_.end();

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
}

void DPWorld::update_wall_colors() {
	for (WallPanels &r : wall_panel_ranges_) {
		const dp::Structure &s = game_.structures[static_cast<size_t>(r.structure)];
		if (s.kind != dp::Kind::Wall) {
			continue; // destroyed: a structures_version bump rebuilds the layout this frame
		}
		const int shade = wall_shade(s);
		if (shade == r.shade) {
			continue;
		}
		r.shade = shade;
		const Color col = wall_color(shade);
		for (int k = 0; k < r.count; ++k) {
			wall_panels_.set_color(r.first + k, col);
		}
		++stat_wall_color_updates_;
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
	if (s.kind == dp::Kind::Wall || s.kind == dp::Kind::None) {
		return v; // walls are batched
	}
	Node3D *root = memnew(Node3D);
	v.root = root;
	dp::Vec2 c = dp::cell_center(s.x, s.y);
	if (s.kind == dp::Kind::CommandPost) {
		c.x += dp::CELL * 0.5f;
		c.y += dp::CELL * 0.5f;
	}
	root->set_position(world_pos(c.x, c.y));
	content_->add_child(root);

	switch (s.kind) {
		case dp::Kind::MgNest: {
			// Two stacked sandbag rings.
			Ref<TorusMesh> ring;
			ring.instantiate();
			ring->set_inner_radius(0.62f);
			ring->set_outer_radius(1.0f);
			ring->set_rings(16);
			ring->set_ring_segments(6);
			ring->set_material(m_sandbag_);
			MeshInstance3D *r1 = add_mesh(root, ring, Vector3(0, 0.2f, 0));
			r1->set_scale(Vector3(1, 1.3f, 1));
			MeshInstance3D *r2 = add_mesh(root, ring, Vector3(0, 0.52f, 0));
			r2->set_scale(Vector3(0.93f, 1.2f, 0.93f));
			add_mesh(root, cylinder(0.07f, 0.1f, 1.0f, m_dark_metal_, 8), Vector3(0, 0.5f, 0)); // pintle post
			Node3D *turret = memnew(Node3D);
			turret->set_position(Vector3(0, 1.0f, 0));
			turret->set_rotation(Vector3(0, s.mg.yaw, 0));
			root->add_child(turret);
			v.turret = turret;
			// Gun body, shield, barrel along -Z (barrel tip at z = -1.2 = core MG_MUZZLE_OFFSET).
			add_mesh(turret, box(Vector3(0.2f, 0.2f, 0.6f), m_dark_metal_), Vector3(0, 0.15f, -0.05f));
			add_mesh(turret, box(Vector3(0.75f, 0.45f, 0.04f), m_olive_), Vector3(0, 0.18f, -0.38f));
			add_mesh(turret, box(Vector3(0.16f, 0.14f, 0.24f), m_olive_), Vector3(0.18f, 0.1f, 0.05f)); // ammo can
			add_mesh(turret, cylinder(0.035f, 0.035f, 1.0f, m_dark_metal_, 8), Vector3(0, 0.15f, -0.7f), Vector3(dp::PI * 0.5f, 0, 0));
			add_mesh(turret, cylinder(0.05f, 0.05f, 0.12f, m_dark_metal_, 8), Vector3(0, 0.15f, -1.16f), Vector3(dp::PI * 0.5f, 0, 0));
			Ref<SphereMesh> flash;
			flash.instantiate();
			flash->set_radius(0.16f);
			flash->set_height(0.42f);
			flash->set_material(m_muzzle_);
			v.flash_mesh = add_mesh(turret, flash, Vector3(0, 0.15f, -1.38f));
			v.flash_mesh->set_visible(false);
			v.flash_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			v.flash_light = memnew(OmniLight3D);
			v.flash_light->set_color(C_MUZZLE);
			v.flash_light->set_param(Light3D::PARAM_RANGE, 7.0f);
			v.flash_light->set_param(Light3D::PARAM_ENERGY, 5.0f);
			v.flash_light->set_shadow(false);
			v.flash_light->set_visible(false);
			v.flash_light->set_position(Vector3(0, 0.15f, -1.4f));
			turret->add_child(v.flash_light);
			// Searchlight rides on the turret, so it always points where the barrel points.
			add_mesh(turret, cylinder(0.12f, 0.1f, 0.22f, m_dark_metal_, 10), Vector3(0.28f, 0.36f, -0.1f), Vector3(dp::PI * 0.5f, 0, 0));
			v.searchlight = memnew(SpotLight3D);
			v.searchlight->set_color(C_SODIUM);
			v.searchlight->set_param(Light3D::PARAM_RANGE, 48.0f);
			v.searchlight->set_param(Light3D::PARAM_SPOT_ANGLE, 13.0f);
			v.searchlight->set_param(Light3D::PARAM_ENERGY, 9.0f);
			v.searchlight->set_position(Vector3(0.28f, 0.36f, -0.22f));
			v.searchlight->set_rotation(Vector3(-0.06f, 0, 0));
			v.searchlight->set_visible(false);
			turret->add_child(v.searchlight);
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
			smoke->set_amount(40);
			smoke->set_lifetime(6.0);
			smoke->set_randomness_ratio(0.4f);
			smoke->set_emitting(false);
			smoke->set_direction(Vector3(0, 1, 0));
			smoke->set_spread(10.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_INITIAL_LINEAR_VELOCITY, 1.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_INITIAL_LINEAR_VELOCITY, 1.6f);
			smoke->set_param_min(CPUParticles3D::PARAM_DAMPING, 0.25f);
			smoke->set_param_max(CPUParticles3D::PARAM_DAMPING, 0.45f);
			smoke->set_gravity(Vector3(0.45f, 0.12f, 0.18f)); // buoyant, drifting with the wind
			smoke->set_param_min(CPUParticles3D::PARAM_ANGLE, 0.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_ANGLE, 360.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_ANGULAR_VELOCITY, -12.0f);
			smoke->set_param_max(CPUParticles3D::PARAM_ANGULAR_VELOCITY, 12.0f);
			smoke->set_param_min(CPUParticles3D::PARAM_SCALE, 0.7f);
			smoke->set_param_max(CPUParticles3D::PARAM_SCALE, 1.1f);
			Ref<Curve> grow;
			grow.instantiate();
			grow->add_point(Vector2(0.0f, 0.18f));
			grow->add_point(Vector2(0.35f, 0.6f));
			grow->add_point(Vector2(1.0f, 1.0f));
			smoke->set_param_curve(CPUParticles3D::PARAM_SCALE, grow);
			Ref<Gradient> ramp;
			ramp.instantiate();
			ramp->set_color(0, Color(0.05f, 0.05f, 0.05f, 0.0f));
			ramp->set_color(1, Color(0.16f, 0.16f, 0.16f, 0.0f));
			ramp->add_point(0.08f, Color(0.04f, 0.04f, 0.04f, 0.85f));
			ramp->add_point(0.45f, Color(0.09f, 0.09f, 0.09f, 0.45f));
			smoke->set_color_ramp(ramp);
			Ref<QuadMesh> quad;
			quad.instantiate();
			quad->set_size(Vector2(2.6f, 2.6f));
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
		case dp::Kind::CommandPost: {
			add_mesh(root, box(Vector3(3.4f, 0.3f, 3.4f), m_concrete_), Vector3(0, 0.15f, 0));
			add_mesh(root, box(Vector3(3.0f, 2.4f, 2.6f), m_olive_), Vector3(0, 1.5f, 0));
			add_mesh(root, box(Vector3(3.3f, 0.15f, 2.9f), m_dark_metal_), Vector3(0, 2.78f, 0));
			add_mesh(root, box(Vector3(0.9f, 1.8f, 0.06f), m_dark_metal_), Vector3(0.6f, 1.2f, 1.31f)); // door
			add_mesh(root, cylinder(0.03f, 0.05f, 6.0f, m_dark_metal_, 6), Vector3(-1.2f, 5.8f, -1.0f)); // antenna
			// Sandbags at the corners.
			for (int i = 0; i < 4; ++i) {
				const float sx = (i & 1) ? 1.55f : -1.55f, sz = (i & 2) ? 1.55f : -1.55f;
				add_mesh(root, box(Vector3(0.8f, 0.5f, 0.4f), m_sandbag_), Vector3(sx, 0.55f, sz), Vector3(0, (i & 1) ? 0.7f : -0.7f, 0));
			}
			v.lamp = memnew(OmniLight3D);
			v.lamp->set_color(C_SODIUM);
			v.lamp->set_param(Light3D::PARAM_RANGE, 26.0f);
			v.lamp->set_param(Light3D::PARAM_ENERGY, 2.6f);
			v.lamp->set_position(Vector3(0, 3.6f, 1.6f));
			v.lamp->set_visible(false);
			root->add_child(v.lamp);
			break;
		}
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
		if (v.kind == s.kind && v.x == s.x && v.y == s.y) {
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
	if (structs_changed) {
		seen_walls_hp_ = game_.walls_hp_version;
		rebuild_walls();
	} else if (seen_walls_hp_ != game_.walls_hp_version) {
		seen_walls_hp_ = game_.walls_hp_version;
		update_wall_colors();
	}
	if (structs_changed || seen_power_ != game_.power_version) {
		seen_power_ = game_.power_version;
		rebuild_power_lines();
	}
	update_structures(real_dt);
	update_zombies();
	update_tracers(real_dt);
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
				v.flash_mesh->set_visible(flash);
				if (flash) {
					v.flash_mesh->set_rotation(Vector3(0, 0, anim_time_ * 37.0f));
				}
				// Hidden instead of energy 0, so an idle muzzle light costs nothing.
				if (v.flash_light->is_visible() != flash) {
					v.flash_light->set_visible(flash);
				}
				v.searchlight->set_visible(night && s.powered);
				break;
			}
			case dp::Kind::Gate:
				v.gate_hinge->set_rotation(Vector3(0, s.gate_t * dp::PI * 0.5f, 0));
				break;
			case dp::Kind::Generator:
				if (v.smoke->is_emitting() != s.running) {
					v.smoke->set_emitting(s.running);
				}
				break;
			case dp::Kind::Pole: {
				const bool lit = night && s.connected && any_running && pole_lamps < POLE_LAMPS_MAX;
				pole_lamps += lit ? 1 : 0;
				if (v.lamp->is_visible() != lit) {
					v.lamp->set_visible(lit);
				}
				break;
			}
			case dp::Kind::CommandPost:
				v.lamp->set_visible(night);
				break;
			default:
				break;
		}
	}
	stat_pole_lamps_ = static_cast<uint32_t>(pole_lamps);
}

void DPWorld::update_zombies() {
	static const uint32_t CLOTHES[6] = { 0x4E4A3E, 0x3C4148, 0x5A4636, 0x46503C, 0x5E5A52, 0x3A3030 };
	const dp::Horde &h = game_.horde;
	float *p = zombies_.begin(h.alive_count);
	int k = 0;
	for (size_t i = 0; i < h.capacity() && k < h.alive_count; ++i) {
		if (!h.alive[i]) {
			continue;
		}
		const float bob = std::fabs(std::sin(h.anim[i])) * 0.06f;
		const float lean = h.attacking[i] ? 0.2f : 0.0f;
		const dp::Vec2 fwd = dp::yaw_dir(h.heading[i]);
		const Vector3 o(h.x[i] + fwd.x * lean * 0.4f, ground(h.x[i], h.y[i]) + 0.85f + bob, h.y[i] + fwd.y * lean * 0.4f);
		put_yaw(p + k * 16, h.heading[i], Vector3(1, 1, 1), o);
		const uint32_t look = h.look[i];
		const float shade = 0.75f + 0.45f * hash01(look);
		const Color c = hex(CLOTHES[look % 6]);
		put_color(p + k * 16, Color(c.r * shade, c.g * shade, c.b * shade, 1.0f));
		++k;
	}
	zombies_.count = k;
	zombies_.end();
}

void DPWorld::update_tracers(float real_dt) {
	const float speed = 320.0f; // m/s, visual only
	const float sim_dt = real_dt * static_cast<float>(time_scale_);
	for (size_t i = 0; i < tracers_.size();) {
		tracers_[i].travelled += speed * sim_dt;
		if (tracers_[i].travelled > tracers_[i].length + 1.5f) {
			tracers_[i] = tracers_.back();
			tracers_.pop_back();
		} else {
			++i;
		}
	}
	if (tracers_.size() > 256) {
		tracers_.erase(tracers_.begin(), tracers_.begin() + static_cast<long>(tracers_.size() - 256));
	}
	float *p = tracers_mm_.begin(static_cast<int>(tracers_.size()));
	for (size_t i = 0; i < tracers_.size(); ++i) {
		const Tracer &t = tracers_[i];
		const float len = std::min(3.0f, std::max(0.2f, t.travelled));
		const float head = std::min(t.travelled, t.length);
		const Vector3 centre = t.origin + t.dir * (head - len * 0.5f);
		put_dir(p + i * 12, t.dir, Vector3(1, 1, len), centre);
	}
	tracers_mm_.end();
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
	const Color moon(0.58f, 0.68f, 1.0f);
	const Color day(1.0f, 0.93f, 0.80f);
	const Color orange(1.0f, 0.58f, 0.32f);
	sun_->set_color(moon.lerp(day, f).lerp(orange, dusk * 0.7f));
	sun_->set_param(Light3D::PARAM_ENERGY, 0.42f + (1.55f - 0.42f) * f);
	const Color amb_day(0.52f, 0.58f, 0.66f);
	env_->set_ambient_light_color(C_AMBIENT_NIGHT.lerp(amb_day, f));
	env_->set_ambient_light_energy(1.25f - 0.75f * f);
	const Color sky = Color(0.025f, 0.04f, 0.075f).lerp(Color(0.56f, 0.62f, 0.66f), f).lerp(Color(0.60f, 0.40f, 0.30f), dusk * 0.5f);
	env_->set_bg_color(sky);
	env_->set_fog_density(0.0006f + 0.0016f * (1.0f - f)); // clear days, hazy nights
	if (m_zombie_.is_valid()) {
		m_zombie_->set_emission_energy_multiplier(0.13f * (1.0f - f));
	}
	env_->set_fog_light_color(sky);
}

} // namespace godot
