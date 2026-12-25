// Quiet outposts on screen: tent, panels, small windmill, battery, wire and a telescopic mast with a turning
// antenna round the outpost kit truck, and camouflage netting over it once that is researched. The truck and
// its gun are ordinary vehicle batches (dp_world_render.cpp).
#include "dp_world.h"

#include "dp_buildings.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>

#include <algorithm>
#include <cmath>

namespace godot {

namespace {

// 0..1 over the part of the unfolding between a and b, eased.
float phase(float up, float a, float b) {
	const float t = std::clamp((up - a) / (b - a), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

Node3D *part(Node3D *parent, const MeshBuilder &mb, const Ref<Material> &mat) {
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_mesh(mb.build(mat));
	parent->add_child(mi);
	return mi;
}

// Shown at size s along Y (or as a whole); a scale of 0 is not a valid basis, so it hides instead.
void grow(Node3D *n, float s, bool all = false) {
	if (!n) {
		return; // left out: a house stood there
	}
	const bool on = s > 0.01f;
	if (n->is_visible() != on) {
		n->set_visible(on);
	}
	if (on) {
		n->set_scale(all ? Vector3(s, s, s) : Vector3(1, s, 1));
	}
}

constexpr float WIRE_R = 8.0f;
constexpr int WIRE_N = 16;
constexpr float MAST_Z = 2.95f, MAST_Y = 0.98f; // on the truck bed behind the container

} // namespace

void DPWorld::make_outpost_visual(OutpostVisual &o, const dp::Vehicle &v) {
	o.root = memnew(Node3D);
	const float base = ground(v.x, v.y);
	o.root->set_position(Vector3(v.x, base, v.y));
	o.root->set_rotation(Vector3(0, v.yaw, 0));
	content_->add_child(o.root);
	const Transform3D t = o.root->get_transform();
	// Local spot on the ground there.
	auto foot = [&](float x, float z) {
		const Vector3 p = t.xform(Vector3(x, 0, z));
		return Vector3(x, ground(p.x, p.z) - base, z);
	};
	// Inside a house, r round the spot?
	auto housed = [&](const Vector3 &at, float r) {
		for (const Vector3 &d : { Vector3(), Vector3(r, 0, r), Vector3(r, 0, -r), Vector3(-r, 0, r), Vector3(-r, 0, -r) }) {
			const Vector3 p = t.xform(at + d);
			const int cx = static_cast<int>(p.x / dp::CELL), cy = static_cast<int>(p.z / dp::CELL);
			if (game_.terrain.in_bounds(cx, cy) && game_.terrain.at(cx, cy) == dp::Terrain::House) {
				return true;
			}
		}
		return false;
	};
	auto add = [&](const Vector3 &at, auto build, float r = 0.0f) -> Node3D * {
		if (r > 0.0f && housed(at, r)) {
			return nullptr;
		}
		MeshBuilder mb;
		build(mb);
		Node3D *n = part(o.root, mb, m_model_);
		n->set_position(at);
		return n;
	};
	o.tent = add(foot(-4.5f, -1.8f), [](MeshBuilder &mb) { bld::outpost_tent(mb); }, 1.4f);
	o.battery = add(foot(3.0f, 3.4f), [](MeshBuilder &mb) { bld::outpost_battery(mb); }, 0.6f);
	for (int i = 0; i < 3; ++i) {
		o.panel[i] = add(foot(4.6f, -2.2f + 2.2f * static_cast<float>(i)) + Vector3(0, 0.25f, 0), [](MeshBuilder &mb) { bld::outpost_panel(mb); }, 1.0f);
	}
	o.mill = add(foot(-4.4f, 3.2f), [](MeshBuilder &mb) { bld::outpost_windmill(mb); }, 0.3f);
	if (o.mill) {
		MeshBuilder mb;
		bld::outpost_rotor(mb);
		o.rotor = part(o.mill, mb, m_model_);
		o.rotor->set_position(Vector3(0, bld::OUTPOST_HUB_Y, -0.24f));
	}
	for (int i = 0; i < 3; ++i) {
		o.mast[i] = add(Vector3(0, MAST_Y, MAST_Z), [i](MeshBuilder &mb) { bld::outpost_mast(mb, i); });
	}
	o.antenna = add(Vector3(0, MAST_Y, MAST_Z), [](MeshBuilder &mb) { bld::outpost_antenna(mb); });
	// Wire: stretches from stake to stake, following the ground; the way in at the front stays open.
	for (int i = 1; i < WIRE_N; ++i) {
		auto stake = [&](int k) {
			const float a = 2.0f * dp::PI * (static_cast<float>(k) - 0.5f) / static_cast<float>(WIRE_N);
			return foot(std::sin(a) * WIRE_R, -std::cos(a) * WIRE_R);
		};
		const Vector3 a = stake(i), b = stake(i + 1);
		const Vector3 d = b - a;
		const float flat = std::sqrt(d.x * d.x + d.z * d.z);
		Node3D *n = add(a, [&](MeshBuilder &mb) { bld::outpost_wire(mb, d.length(), static_cast<uint32_t>(v.id * 31 + i)); }, 0.2f);
		if (!n) {
			continue;
		}
		n->set_rotation(Vector3(0, std::atan2(-d.z, d.x), std::atan2(d.y, flat)));
		o.wire.push_back(n);
	}
	o.net_on = game_.research_done(dp::Research::CamouflageNetting);
	if (o.net_on) {
		o.net = add(Vector3(), [&](MeshBuilder &mb) { bld::outpost_net(mb, static_cast<uint32_t>(v.id) * 977u); });
	}
}

void DPWorld::update_outpost_visuals(float real_dt) {
	for (OutpostVisual &o : outpost_vis_) {
		o.seen = false;
	}
	for (const dp::Vehicle &v : game_.vehicles()) {
		if (v.post.stage == dp::PostStage::Folded || !v.alive()) {
			continue;
		}
		OutpostVisual *o = nullptr;
		for (OutpostVisual &e : outpost_vis_) {
			o = e.id == v.id ? &e : o;
		}
		if (o && o->net_on != game_.research_done(dp::Research::CamouflageNetting)) { // netting arrives later: throw it over
			o->net_on = true;
			MeshBuilder mb;
			bld::outpost_net(mb, static_cast<uint32_t>(v.id) * 977u);
			o->net = part(o->root, mb, m_model_);
		}
		if (!o) {
			outpost_vis_.push_back(OutpostVisual());
			o = &outpost_vis_.back();
			o->id = v.id;
			make_outpost_visual(*o, v);
		}
		o->seen = true;
		const float up = v.post.up;
		for (size_t i = 0; i < o->wire.size(); ++i) { // rolled out one stretch after the other
			const float at = 0.3f * static_cast<float>(i) / static_cast<float>(o->wire.size());
			grow(o->wire[i], phase(up, at, at + 0.06f), true);
		}
		grow(o->tent, phase(up, 0.08f, 0.35f));
		grow(o->battery, phase(up, 0.2f, 0.3f), true);
		for (int i = 0; i < 3; ++i) {
			const float s = phase(up, 0.3f + 0.08f * static_cast<float>(i), 0.45f + 0.08f * static_cast<float>(i));
			if (!o->panel[i]) {
				continue;
			}
			o->panel[i]->set_rotation(Vector3(1.5f - 1.0f * s, 0, 0)); // stands folded, leans back to the sun
			grow(o->panel[i], std::min(1.0f, s * 3.0f), true);
		}
		grow(o->mill, phase(up, 0.45f, 0.7f));
		o->spin = std::fmod(o->spin + real_dt * static_cast<float>(time_scale_) * 5.0f * phase(up, 0.65f, 0.8f), 2.0f * dp::PI);
		if (o->rotor) {
			o->rotor->set_rotation(Vector3(0, 0, o->spin));
		}
		// The mast telescopes: sections start inside each other; the antenna rides on top.
		const float mast = phase(up, 0.5f, 0.92f);
		grow(o->mast[0], phase(up, 0.4f, 0.5f));
		for (int i = 1; i < 3; ++i) {
			o->mast[i]->set_position(Vector3(0, MAST_Y + mast * static_cast<float>(i) * (bld::OUTPOST_MAST_H - 0.25f), MAST_Z));
			o->mast[i]->set_visible(up > 0.5f);
		}
		o->antenna->set_position(Vector3(0, MAST_Y + bld::OUTPOST_MAST_H + 2.0f * mast * (bld::OUTPOST_MAST_H - 0.25f), MAST_Z));
		o->antenna->set_rotation(Vector3(0, v.post.dish - v.yaw, 0));
		o->antenna->set_visible(up > 0.5f);
		if (o->net) {
			grow(o->net, phase(up, 0.8f, 1.0f));
		}
	}
	for (size_t i = 0; i < outpost_vis_.size();) {
		if (!outpost_vis_[i].seen) {
			outpost_vis_[i].root->queue_free();
			outpost_vis_[i] = outpost_vis_.back();
			outpost_vis_.pop_back();
		} else {
			++i;
		}
	}
}

} // namespace godot
