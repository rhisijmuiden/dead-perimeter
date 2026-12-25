// Quiet outposts: the outpost kit truck drives to a spot, unfolds into a small post with a radar, a look-out
// and one machine gun, and packs up again for any other order. Contract: docs/ARCHITECTURE.md "Quiet outposts".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

const char *post_stage_name(PostStage s) {
	static const char *const NAMES[4] = { "", "unfold", "up", "pack" };
	return NAMES[static_cast<int>(s) & 3];
}

float Game::outpost_notice_range(const Vehicle &v) const {
	const float r = v.post.stage == PostStage::Up && research_done(Research::CamouflageNetting) ? OUTPOST_NOTICE_NET : OUTPOST_NOTICE;
	return v.firing > 0.05f ? std::max(r, OUTPOST_NOTICE_FIRE) : r;
}

void Game::collect_outposts() {
	posts_seen_.clear();
	for (size_t i = 0; i < vehicles_.size(); ++i) {
		Vehicle &v = vehicles_[i];
		v.post.hunters = 0;
		if (v.alive() && v.post.stage != PostStage::Folded) {
			const float r = outpost_notice_range(v);
			posts_seen_.push_back(PostSeen{ i, v.x, v.y, r * r });
		}
	}
}

// Straight on foot, sampled every half cell: a wall, a house or water in between and they never notice it
// (so a post cannot pin the dead against the far side of a wall).
bool Game::walk_clear(float ax, float ay, float bx, float by) const {
	const float d = std::hypot(bx - ax, by - ay);
	const int n = std::max(1, static_cast<int>(std::ceil(d / (CELL * 0.5f))));
	int last = -1;
	for (int k = 0; k <= n; ++k) {
		const float t = static_cast<float>(k) / static_cast<float>(n);
		const CellPos c{ static_cast<int>((ax + (bx - ax) * t) / CELL), static_cast<int>((ay + (by - ay) * t) / CELL) };
		if (!in_bounds(c)) {
			return false;
		}
		const int i = cell_index(c);
		if (i != last && k > 0) {
			if (is_blocked(i)) {
				return false;
			}
			// The walkers' own rule: not between two blocked cells, nor past the corner of one.
			const CellPos p{ last % terrain.w, last / terrain.w };
			if (p.x != c.x && p.y != c.y && (is_blocked(cell_index(CellPos{ c.x, p.y })) || is_blocked(cell_index(CellPos{ p.x, c.y })))) {
				return false;
			}
		}
		last = i;
	}
	return true;
}

// Would a building of w x h cells at `cell` stand on a standing post?
bool Game::outpost_on(CellPos cell, int w, int h) const {
	for (const Vehicle &v : vehicles_) {
		if (!v.alive() || v.post.stage == PostStage::Folded) {
			continue;
		}
		const float x0 = static_cast<float>(cell.x) * CELL, y0 = static_cast<float>(cell.y) * CELL;
		const float dx = v.x - clampf(v.x, x0, x0 + static_cast<float>(w) * CELL);
		const float dy = v.y - clampf(v.y, y0, y0 + static_cast<float>(h) * CELL);
		if (dx * dx + dy * dy < OUTPOST_CLEAR_R * OUTPOST_CLEAR_R) {
			return true;
		}
	}
	return false;
}

int Game::outpost_noticed(float px, float py) const {
	int best = -1;
	float best_d = 1e30f;
	for (size_t k = 0; k < posts_seen_.size(); ++k) {
		const PostSeen &p = posts_seen_[k];
		const float dx = p.x - px, dy = p.y - py;
		const float d2 = dx * dx + dy * dy;
		if (d2 <= p.r2 && d2 < best_d && walk_clear(px, py, p.x, p.y)) {
			best = static_cast<int>(k);
			best_d = d2;
		}
	}
	return best;
}

// Arrived at the spot: stands still from here on.
void Game::outpost_deploy(Vehicle &v) {
	v.post.stage = PostStage::Unfold;
	v.post.next.clear();
	v.lights = false;
	v.has_goal = false;
	v.path.clear();
	v.path_i = 0;
	v.speed = 0.0f;
	v.done_sent = true;
}

void Game::update_outpost(Vehicle &v, float dt) {
	OutpostState &p = v.post;
	p.alarm_t = p.hunters > 0 || v.contacts > 0 ? OUTPOST_ALARM_S : std::max(0.0f, p.alarm_t - dt);
	p.found_t = std::max(0.0f, p.found_t - dt);
	if (p.stage == PostStage::Folded) {
		if (v.order == VehOrder::Deploy && v.arrived && !v.unreachable && !v.in_bay) {
			outpost_deploy(v);
		}
		return;
	}
	if (p.hunters > 0) {
		if (p.found_t <= 0.0f) {
			GameEvent e;
			e.type = GameEvent::OutpostFound;
			e.a = v.id;
			e.b = p.hunters;
			e.f = v.x;
			e.g = v.y;
			e.name = v.name;
			events.push_back(e);
		}
		p.found_t = OUTPOST_FOUND_QUIET_S;
	}
	if (p.stage == PostStage::Unfold) {
		if (v.contacts > 0) {
			return; // the crew has its hands full
		}
		p.up += dt / OUTPOST_UNFOLD_S;
		if (p.up >= 1.0f) {
			p.up = 1.0f;
			p.stage = PostStage::Up;
			GameEvent e;
			e.type = GameEvent::OutpostUp;
			e.a = v.id;
			e.f = v.x;
			e.g = v.y;
			e.name = v.name;
			events.push_back(e);
		}
	} else if (p.stage == PostStage::Pack) {
		p.up -= dt / OUTPOST_PACK_S;
		if (p.up <= 0.0f) {
			const std::string next = p.next;
			const Vec2 a = p.next_a, b = p.next_b;
			p = OutpostState();
			if (!order_vehicle(v.id, next, a, b)) { // the way got cut, or the fuel is gone
				vehicle_hold(v);
			}
		}
	}
}

} // namespace dp
