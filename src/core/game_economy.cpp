// Step 3a base economy: survivors and jobs, food and water, storage caps, morale, arrivals,
// departures, deaths and wind. Contract: docs/ARCHITECTURE.md "Step 3a contract: base economy".
#include "game.h"

#include <algorithm>
#include <cmath>

namespace dp {

namespace {

// EN/NL-neutral names (readable in both languages).
const char *const FIRST_NAMES[] = { "Anna", "Bram", "Daan", "Emma", "Eva", "Finn", "Fleur", "Hannah", "Isa", "Jan",
	"Jesse", "Julia", "Kees", "Lars", "Lena", "Lisa", "Lucas", "Luuk", "Maria", "Mark", "Max", "Mila", "Noah", "Nina",
	"Olivia", "Paul", "Peter", "Rosa", "Ruben", "Sam", "Sara", "Sem", "Sophie", "Thomas", "Tim", "Tom", "Vera",
	"Anouk", "Bas", "Chris", "David", "Eline", "Frank", "Gijs", "Hugo", "Iris", "Jasper", "Kim", "Lotte", "Marco",
	"Nora", "Otto", "Pim", "Quinn", "Rick", "Sanne", "Tess", "Victor", "Wout", "Yara", "Zoe", "Alex", "Ben", "Carla",
	"Dirk" };
const char *const LAST_NAMES[] = { "Bakker", "Visser", "Smit", "Meijer", "de Boer", "Mulder", "de Groot", "Bos", "Vos",
	"Peters", "Hendriks", "van Dijk", "Dekker", "Brouwer", "de Wit", "Dijkstra", "Smits", "de Graaf", "van der Meer",
	"Kok", "Jacobs", "de Haan", "Vermeulen", "van den Berg", "Janssen", "Koster", "Willems", "Prins", "Blom",
	"Huisman", "Peeters", "Kuiper", "Veenstra", "Kramer", "van Leeuwen", "Post", "Schouten", "Hoekstra", "Maas",
	"Verhoeven", "Koning", "Hermans", "Evers", "van Wijk", "Martens", "Brandt", "Wolff", "Fischer", "Walker", "Turner",
	"Carter", "Morgan", "Baker", "Hill", "Wood", "Clarke", "Hughes", "Shaw", "Hunt", "Fletcher", "Mason", "Palmer",
	"Reed", "Stone", "Fox", "Grant" };
constexpr int N_FIRST = static_cast<int>(sizeof(FIRST_NAMES) / sizeof(FIRST_NAMES[0]));
constexpr int N_LAST = static_cast<int>(sizeof(LAST_NAMES) / sizeof(LAST_NAMES[0]));
static_assert(N_FIRST >= 60 && N_LAST >= 60, "contract: at least 60 first and 60 last names");

uint64_t hash64(uint64_t x) {
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	return x ^ (x >> 31);
}

// Smooth 1D value noise in [0, 1): knots every `period` hours, smoothstep in between.
float value_noise(uint64_t seed, float t, float period, uint64_t salt) {
	const float u = t / period;
	const float fl = std::floor(u);
	const float f = u - fl;
	const int64_t i = static_cast<int64_t>(fl);
	auto knot = [&](int64_t k) {
		return static_cast<float>(hash64(seed * 31u + salt * 0x632BE59BD9B4E019ull + static_cast<uint64_t>(k)) >> 40) /
				static_cast<float>(1ull << 24);
	};
	const float s = f * f * (3.0f - 2.0f * f);
	return knot(i) + (knot(i + 1) - knot(i)) * s;
}

// Gap between two structure footprints in metres (0 when they touch or overlap).
float footprint_gap(const Structure &a, const Structure &b) {
	const int gx = std::max(0, std::max(a.x - (b.x + b.w), b.x - (a.x + a.w)));
	const int gy = std::max(0, std::max(a.y - (b.y + b.h), b.y - (a.y + a.h)));
	return std::sqrt(static_cast<float>(gx * gx + gy * gy)) * CELL;
}

} // namespace

// ---------------------------------------------------------------- setup

void Game::reset_economy() {
	econ_rng_ = Rng(seed * 0x9E3779B97F4A7C15ull + 101u);
	survivors.clear();
	food = START_FOOD;
	water = START_WATER;
	morale = MORALE_START;
	morale_reasons_.clear();
	grief_ = 0.0f;
	breach_penalty_ = 0.0f;
	death_days_.clear();
	food_rate_ = water_rate_ = 0.0f;
	food_short_h_ = water_short_h_ = 0.0f;
	food_short_sent_ = water_short_sent_ = false;
	wind_time_h_ = econ_rng_.range(0.0f, 1000.0f);
	quiet_nights_ = false;
	gen_threshold_ = GEN_THRESHOLD_DEFAULT;
	battery_kwh_ = battery_cap_ = 0.0f;
	generators_running_ = 0;
	wind_kw_ = generator_kw_ = battery_kw_ = 0.0f;
	priority_[0] = JobCat::Defence;
	priority_[1] = JobCat::Water;
	priority_[2] = JobCat::Food;
	priority_[3] = JobCat::Repair;
	next_survivor_id_ = 1;
	last_breaches_ = 0;
	base_powered_ = false;
	for (int i = 0; i < START_SURVIVORS; ++i) {
		add_survivor();
	}
	update_wind(0.0f);
	jobs_dirty_ = true;
	ensure_jobs();
	++survivors_version;
}

int Game::add_survivor() {
	Survivor sv;
	sv.id = next_survivor_id_++;
	// A name nobody in the base has yet (a few tries; duplicates are harmless).
	for (int tries = 0; tries < 20; ++tries) {
		sv.name = std::string(FIRST_NAMES[econ_rng_.range_i(0, N_FIRST - 1)]) + " " + LAST_NAMES[econ_rng_.range_i(0, N_LAST - 1)];
		const bool dup = std::any_of(survivors.begin(), survivors.end(), [&](const Survivor &o) { return o.name == sv.name; });
		if (!dup) {
			break;
		}
	}
	sv.portrait = static_cast<uint32_t>(econ_rng_.next() & 0x7FFFFFFFu);
	// Arrive at the first gate if there is one, else just south of the command post.
	Vec2 p = Vec2{ (static_cast<float>(cp_cell_.x) + 1.0f) * CELL, (static_cast<float>(cp_cell_.y) + 2.0f) * CELL + 2.0f };
	for (const Structure &s : structures) {
		if (s.kind == Kind::Gate) {
			p = s.center();
			break;
		}
	}
	sv.x = sv.tx = p.x + econ_rng_.range(-1.5f, 1.5f);
	sv.y = sv.ty = p.y + econ_rng_.range(-1.0f, 1.0f);
	sv.arrived_day = clock.day;
	survivors.push_back(sv);
	jobs_dirty_ = true;
	++survivors_version;
	return sv.id;
}

// ---------------------------------------------------------------- jobs

void Game::set_job_priority(const std::vector<std::string> &order) {
	JobCat out[JOB_CATS];
	int n = 0;
	auto has = [&](JobCat c) { return std::find(out, out + n, c) != out + n; };
	// Bounded: a hostile array of any size is read at most this far.
	for (size_t i = 0; i < order.size() && i < 64 && n < JOB_CATS; ++i) {
		const JobCat c = job_cat_from_name(order[i]);
		if (c != JobCat::None && !has(c)) {
			out[n++] = c;
		}
	}
	for (JobCat c : { JobCat::Defence, JobCat::Water, JobCat::Food, JobCat::Repair }) {
		if (!has(c)) {
			out[n++] = c;
		}
	}
	std::copy(out, out + JOB_CATS, priority_);
	jobs_dirty_ = true;
	ensure_jobs();
}

std::vector<std::string> Game::job_priority() const {
	std::vector<std::string> v;
	for (JobCat c : priority_) {
		v.push_back(job_cat_name(c));
	}
	return v;
}

void Game::ensure_jobs() {
	if (jobs_dirty_) {
		assign_jobs();
	}
}

void Game::assign_jobs() {
	jobs_dirty_ = false;
	struct Slot {
		JobCat cat;
		int s; // structure index, -1 for the repair crew
	};
	// Slots in priority order; within a category in structure order.
	// TODO(DevPiet): structure order, not distance to the command post; fine for small bases.
	std::vector<Slot> slots;
	for (JobCat c : priority_) {
		if (c == JobCat::Repair) {
			if (auto_repair_) {
				for (int k = 0; k < REPAIR_CREW_SLOTS; ++k) {
					slots.push_back({ c, -1 });
				}
			}
			continue;
		}
		for (size_t i = 0; i < structures.size(); ++i) {
			const KindInfo ki = kind_info(structures[i].kind);
			if (structures[i].alive() && ki.cat == c) {
				for (int j = 0; j < ki.jobs; ++j) {
					slots.push_back({ c, static_cast<int>(i) });
				}
			}
		}
	}
	if (slots.size() > survivors.size()) {
		slots.resize(survivors.size()); // only the top slots get filled
	}
	std::vector<uint8_t> taken(slots.size(), 0), placed(survivors.size(), 0);
	std::vector<int> old_job(survivors.size());
	std::vector<JobCat> old_cat(survivors.size());
	for (size_t i = 0; i < survivors.size(); ++i) {
		old_job[i] = survivors[i].job;
		old_cat[i] = survivors[i].cat;
	}
	// Pass 1: keep everyone whose current job is still among the slots to fill.
	for (size_t i = 0; i < survivors.size(); ++i) {
		const Survivor &sv = survivors[i];
		if (sv.cat == JobCat::None) {
			continue;
		}
		for (size_t k = 0; k < slots.size(); ++k) {
			if (!taken[k] && slots[k].cat == sv.cat && slots[k].s == sv.job) {
				taken[k] = 1;
				placed[i] = 1;
				break;
			}
		}
	}
	// Pass 2: everyone else fills the remaining slots in order.
	size_t k = 0;
	for (size_t i = 0; i < survivors.size(); ++i) {
		if (placed[i]) {
			continue;
		}
		while (k < slots.size() && taken[k]) {
			++k;
		}
		Survivor &sv = survivors[i];
		if (k < slots.size()) {
			taken[k] = 1;
			sv.cat = slots[k].cat;
			sv.job = slots[k].s;
		} else {
			sv.cat = JobCat::None;
			sv.job = -1;
		}
		sv.at_job = false;
	}
	for (Structure &s : structures) {
		s.jobs_filled = 0;
	}
	bool changed = false;
	for (size_t i = 0; i < survivors.size(); ++i) {
		const Survivor &sv = survivors[i];
		if (sv.job >= 0) {
			++structures[static_cast<size_t>(sv.job)].jobs_filled;
		}
		changed = changed || sv.job != old_job[i] || sv.cat != old_cat[i];
	}
	// Housing: tents first (4 each), the rest sleep at the command post.
	size_t si = 0;
	int room = 0;
	for (Survivor &sv : survivors) {
		while (room <= 0 && si < structures.size()) {
			if (structures[si].kind == Kind::Tent) {
				room = TENT_HOUSING;
			} else {
				++si;
			}
		}
		if (room > 0) {
			sv.home = static_cast<int>(si);
			if (--room == 0) {
				++si;
			}
		} else {
			sv.home = -1;
		}
	}
	if (changed) {
		++survivors_version;
	}
}

int Game::housing() const {
	int n = COMMAND_POST_HOUSING;
	for (const Structure &s : structures) {
		n += s.kind == Kind::Tent ? TENT_HOUSING : 0;
	}
	return n;
}

int Game::idle() const {
	int n = 0;
	for (const Survivor &sv : survivors) {
		n += sv.cat == JobCat::None ? 1 : 0;
	}
	return n;
}

// ---------------------------------------------------------------- storage

float Game::food_cap() const {
	float c = BASE_FOOD_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? WAREHOUSE_FOOD : 0.0f;
	}
	return c;
}

float Game::water_cap() const {
	float c = BASE_WATER_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::WaterTower ? WATER_TOWER_WATER : 0.0f;
	}
	return c;
}

int Game::materials_cap() const {
	int c = BASE_MATERIALS_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? WAREHOUSE_MATERIALS : 0;
	}
	return c;
}

int Game::ammo_cap() const {
	int c = BASE_AMMO_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? WAREHOUSE_AMMO : 0;
	}
	return c;
}

float Game::fuel_cap() const {
	float c = BASE_FUEL_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? WAREHOUSE_FUEL : 0.0f;
	}
	return c;
}

void Game::clamp_to_caps() {
	materials = std::min(materials, materials_cap());
	ammo = std::min(ammo, ammo_cap());
	fuel = std::min(fuel, fuel_cap());
	food = std::min(food, food_cap());
	water = std::min(water, water_cap());
}

void Game::add_materials_capped(int amount) {
	const int cap = materials_cap();
	if (materials < cap) {
		materials = std::min(cap, materials + amount);
	}
}

// ---------------------------------------------------------------- per step

float Game::farmhouse_boost(const Structure &field) const {
	// TODO(DevPiet): fields x farmhouses every substep; cache per structures_version if bases grow.
	float boost = 0.0f;
	for (const Structure &s : structures) {
		if (s.kind == Kind::Farmhouse && footprint_gap(field, s) <= FARMHOUSE_RANGE) {
			boost += FARMHOUSE_BOOST;
		}
	}
	return boost;
}

void Game::update_wind(float game_hours) {
	wind_time_h_ += game_hours;
	// Two octaves: a slow swell (knots every 2 h) and gusts (every 0.7 h).
	const float w = 0.7f * value_noise(seed, wind_time_h_, 2.0f, 1) + 0.3f * value_noise(seed, wind_time_h_, 0.7f, 2);
	wind_ = clampf(w, 0.0f, 1.0f);
	const float base = static_cast<float>(hash64(seed ^ 0xA5A5u) >> 40) / static_cast<float>(1ull << 24) * 2.0f * PI;
	wind_dir_ = wrap_angle(base + (value_noise(seed, wind_time_h_, 6.0f, 3) - 0.5f) * 2.4f);
}

void Game::update_economy(float dt, float game_hours) {
	update_wind(game_hours);
	const bool night = clock.is_night();
	const float ws = work_speed();
	float food_prod = 0.0f, water_prod = 0.0f, irrigation = 0.0f;
	for (Structure &s : structures) {
		const KindInfo ki = kind_info(s.kind);
		const float staff = ki.jobs > 0 ? static_cast<float>(s.jobs_filled) / static_cast<float>(ki.jobs) * ws : 0.0f;
		switch (s.kind) {
			case Kind::HandPump:
				s.production = HAND_PUMP_WATER_H * staff;
				water_prod += s.production;
				break;
			case Kind::WaterPump:
				s.production = s.powered ? WATER_PUMP_WATER_H * staff : 0.0f;
				water_prod += s.production;
				break;
			case Kind::Farmhouse:
				s.production = FARMHOUSE_FOOD_H * staff;
				food_prod += s.production;
				break;
			case Kind::Field:
				if (!night && water >= 1.0f && staff > 0.0f) {
					s.production = FIELD_FOOD_H * staff * (1.0f + farmhouse_boost(s));
					irrigation += FIELD_WATER_H * staff;
				} else {
					s.production = 0.0f;
				}
				food_prod += s.production;
				break;
			default:
				break;
		}
	}
	const float n = static_cast<float>(survivors.size());
	food_rate_ = food_prod - n * FOOD_PER_SURVIVOR_DAY / 24.0f;
	water_rate_ = water_prod - n * WATER_PER_SURVIVOR_DAY / 24.0f - irrigation;
	// Production never grows a stock past its cap (excess is lost); a stock already above the cap
	// (a storage building was lost) is clamped by clamp_to_caps, not here.
	auto apply = [&](float stock, float rate, float cap) {
		float v = stock + rate * game_hours;
		if (rate > 0.0f && v > cap) {
			v = std::max(stock, cap);
		}
		return v > 0.0f ? v : 0.0f;
	};
	food = apply(food, food_rate_, food_cap());
	water = apply(water, water_rate_, water_cap());

	// Shortages: signal once at 0; a full day at 0 makes one survivor leave.
	auto shortage = [&](float stock, float &hours, bool &sent, const char *res, const char *leave_key) {
		if (stock <= 0.0f && !survivors.empty()) {
			hours += game_hours;
			if (!sent) {
				sent = true;
				GameEvent e;
				e.type = GameEvent::Shortage;
				e.key = res;
				events.push_back(e);
			}
			if (hours >= SHORTAGE_LEAVE_HOURS) {
				hours = 0.0f;
				size_t pick = survivors.size() - 1;
				for (size_t i = 0; i < survivors.size(); ++i) {
					if (survivors[i].cat == JobCat::None) {
						pick = i;
						break;
					}
				}
				survivor_leaves(pick, leave_key);
			}
		} else {
			hours = 0.0f;
			if (stock >= 1.0f) {
				sent = false;
			}
		}
	};
	shortage(food, food_short_h_, food_short_sent_, "food", "SURVIVOR_LEFT_HUNGER");
	shortage(water, water_short_h_, water_short_sent_, "water", "SURVIVOR_LEFT_THIRST");

	update_morale(game_hours);
	ensure_jobs();
	update_survivors(dt);
}

void Game::update_morale(float game_hours) {
	if (walls_breached > last_breaches_) {
		breach_penalty_ = std::max(MORALE_BREACH_MAX, breach_penalty_ + MORALE_PER_BREACH * static_cast<float>(walls_breached - last_breaches_));
	}
	last_breaches_ = walls_breached;
	const float rec = MORALE_GRIEF_RECOVERY * game_hours / 24.0f;
	grief_ = std::min(0.0f, grief_ + rec);
	breach_penalty_ = std::min(0.0f, breach_penalty_ + rec);

	morale_reasons_.clear();
	const float n = static_cast<float>(survivors.size());
	if (n > 0.0f) {
		if (food <= 0.0f) {
			morale_reasons_.push_back({ "MORALE_FOOD_SHORT", MORALE_FOOD_SHORT });
		} else if (food > n * FOOD_PER_SURVIVOR_DAY) {
			morale_reasons_.push_back({ "MORALE_FOOD_OK", MORALE_FOOD_OK });
		}
		if (water <= 0.0f) {
			morale_reasons_.push_back({ "MORALE_WATER_SHORT", MORALE_WATER_SHORT });
		} else if (water > n * WATER_PER_SURVIVOR_DAY) {
			morale_reasons_.push_back({ "MORALE_WATER_OK", MORALE_WATER_OK });
		}
		if (base_powered_) {
			morale_reasons_.push_back({ "MORALE_POWERED", MORALE_POWERED });
		}
		if (static_cast<int>(survivors.size()) <= housing()) {
			morale_reasons_.push_back({ "MORALE_HOUSED", MORALE_HOUSED });
		} else {
			morale_reasons_.push_back({ "MORALE_SLEEPING_OUTSIDE", MORALE_SLEEP_OUTSIDE });
		}
	}
	if (grief_ < -0.05f) {
		morale_reasons_.push_back({ "MORALE_DEATHS", grief_ });
	}
	if (breach_penalty_ < -0.05f) {
		morale_reasons_.push_back({ "MORALE_BREACHES", breach_penalty_ });
	}
	float target = MORALE_BASE;
	for (const MoraleReason &r : morale_reasons_) {
		target += r.amount;
	}
	target = clampf(target, 0.0f, 100.0f);
	if (morale < target) {
		morale = std::min(target, morale + MORALE_RISE_H * game_hours);
	} else {
		morale = std::max(target, morale - MORALE_FALL_H * game_hours);
	}
}

void Game::economy_dawn() {
	// Very low morale: someone leaves (the idle first).
	if (morale < MORALE_LEAVE && !survivors.empty()) {
		size_t pick = survivors.size() - 1;
		for (size_t i = 0; i < survivors.size(); ++i) {
			if (survivors[i].cat == JobCat::None) {
				pick = i;
				break;
			}
		}
		survivor_leaves(pick, "SURVIVOR_LEFT_MORALE");
	}
	// A walker survivor may turn up at the gate.
	const int day = clock.day;
	death_days_.erase(std::remove_if(death_days_.begin(), death_days_.end(), [&](int d) { return d < day - 3; }), death_days_.end());
	const float n = static_cast<float>(survivors.size());
	const float food_days = n > 0.0f ? food / (n * FOOD_PER_SURVIVOR_DAY) : food;
	const float chance = clampf(0.25f + 0.1f * food_days - 0.15f * static_cast<float>(death_days_.size()), 0.0f, 0.9f);
	const bool room = static_cast<int>(survivors.size()) < housing() + SLEEP_OUTSIDE_MAX;
	if (econ_rng_.chance(chance) && room) {
		add_survivor();
		GameEvent e;
		e.type = GameEvent::SurvivorArrived;
		e.name = survivors.back().name;
		events.push_back(e);
		ensure_jobs();
	}
}

void Game::survivor_leaves(size_t idx, const char *reason) {
	if (idx >= survivors.size()) {
		return;
	}
	GameEvent e;
	e.type = GameEvent::SurvivorLeft;
	e.name = survivors[idx].name;
	e.key = reason;
	events.push_back(e);
	survivors.erase(survivors.begin() + static_cast<std::ptrdiff_t>(idx));
	jobs_dirty_ = true;
	++survivors_version;
}

void Game::structure_lost_crew(int idx, bool destroyed) {
	const Kind k = structures[static_cast<size_t>(idx)].kind;
	for (size_t i = 0; i < survivors.size();) {
		Survivor &sv = survivors[i];
		if (sv.home == idx) {
			sv.home = -1; // TODO(DevPiet): survivors asleep in a destroyed tent survive (no death yet)
		}
		if (sv.job != idx) {
			++i;
			continue;
		}
		// Workers present in a destroyed structure die (gunners always are; at night the others
		// are at home and survive).
		if (destroyed && !sv.inside) {
			GameEvent e;
			e.type = GameEvent::SurvivorDied;
			e.name = sv.name;
			e.key = k == Kind::MgNest ? "DEATH_TOWER_LOST" : "DEATH_BUILDING_LOST";
			e.cell = structures[static_cast<size_t>(idx)].cell();
			events.push_back(e);
			grief_ = std::max(-40.0f, grief_ + MORALE_PER_DEATH);
			death_days_.push_back(clock.day);
			survivors.erase(survivors.begin() + static_cast<std::ptrdiff_t>(i));
		} else {
			sv.job = -1;
			sv.cat = JobCat::None;
			sv.at_job = false;
			++i;
		}
		jobs_dirty_ = true;
		++survivors_version;
	}
}

// ---------------------------------------------------------------- survivors walking

void Game::pick_survivor_target(Survivor &sv, bool night) {
	const Vec2 cp{ (static_cast<float>(cp_cell_.x) + 1.0f) * CELL, (static_cast<float>(cp_cell_.y) + 1.0f) * CELL };
	const Structure *job = sv.job >= 0 && sv.job < static_cast<int>(structures.size()) && structures[static_cast<size_t>(sv.job)].alive()
			? &structures[static_cast<size_t>(sv.job)]
			: nullptr;
	float ax = cp.x, ay = cp.y + 6.0f, rx = 4.0f, ry = 2.5f; // idle: loiter south of the command post
	if (job && job->kind == Kind::MgNest) {
		const Vec2 c = job->center();
		ax = c.x;
		ay = c.y;
		rx = ry = 0.0f;
	} else if (night) {
		const Structure *home = sv.home >= 0 && sv.home < static_cast<int>(structures.size()) ? &structures[static_cast<size_t>(sv.home)] : nullptr;
		const Vec2 h = home && home->kind == Kind::Tent ? home->center() : cp;
		ax = h.x;
		ay = h.y;
		rx = ry = 0.0f;
	} else if (job && job->kind == Kind::Field) {
		const Vec2 c = job->center();
		ax = c.x;
		ay = c.y;
		rx = static_cast<float>(job->w) * CELL * 0.5f - 0.6f;
		ry = static_cast<float>(job->h) * CELL * 0.5f - 0.6f;
	} else if (job) {
		// Stand just south of the building, spread a little by id.
		const Vec2 c = job->center();
		ax = c.x + (static_cast<float>(sv.id % 3) - 1.0f) * 0.7f;
		ay = c.y + static_cast<float>(job->h) * CELL * 0.5f + 0.7f;
		rx = ry = 0.0f;
	} else if (sv.cat == JobCat::Repair) {
		// Walk to a cell being repaired (crew spread over the targets), else wait by the command post.
		int nth = 0;
		for (const Survivor &o : survivors) {
			if (&o == &sv) {
				break;
			}
			nth += o.cat == JobCat::Repair ? 1 : 0;
		}
		if (!repair_targets_.empty()) {
			const CellPos t = repair_targets_[static_cast<size_t>(nth) % repair_targets_.size()];
			const Vec2 c = cell_center(t.x, t.y);
			ax = c.x;
			ay = c.y + 1.3f;
			rx = 0.6f;
			ry = 0.2f;
		} else {
			ax = cp.x - 3.0f;
			ay = cp.y + 3.5f;
			rx = 1.5f;
			ry = 1.0f;
		}
	}
	if (rx <= 0.0f && ry <= 0.0f) {
		sv.tx = ax;
		sv.ty = ay;
		return;
	}
	const bool outside = std::fabs(sv.tx - ax) > rx + 0.01f || std::fabs(sv.ty - ay) > ry + 0.01f;
	const float dx = sv.tx - sv.x, dy = sv.ty - sv.y;
	const bool reached = dx * dx + dy * dy < 0.09f;
	if (outside || (reached && sv.wander <= 0.0f)) {
		sv.tx = ax + econ_rng_.range(-rx, rx);
		sv.ty = ay + econ_rng_.range(-ry, ry);
		sv.wander = econ_rng_.range(2.0f, 6.0f);
	}
}

void Game::update_survivors(float dt) {
	// TODO(DevPiet): straight-line walking, no pathing: survivors cross walls and buildings.
	const bool night = clock.is_night();
	for (Survivor &sv : survivors) {
		pick_survivor_target(sv, night);
		const float dx = sv.tx - sv.x, dy = sv.ty - sv.y;
		const float d = std::sqrt(dx * dx + dy * dy);
		const bool gunner = sv.cat == JobCat::Defence && sv.job >= 0;
		if (d > 0.05f) {
			const float step = std::min(SURVIVOR_WALK * dt, d);
			sv.x += dx / d * step;
			sv.y += dy / d * step;
			sv.heading = yaw_of(dx, dy);
			sv.anim += step * 2.6f;
		} else {
			sv.wander -= dt;
		}
		const bool there = d <= 0.3f;
		sv.at_job = there && sv.job >= 0;
		sv.inside = night && !gunner && there;
		if (gunner && there && sv.job < static_cast<int>(structures.size())) {
			sv.heading = structures[static_cast<size_t>(sv.job)].mg.yaw; // gunner faces the gun
		}
	}
}

} // namespace dp
