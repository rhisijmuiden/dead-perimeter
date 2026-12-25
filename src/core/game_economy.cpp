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

// A random first + last name from the shared list (survivors, step 3d soldiers).
std::string person_name(Rng &rng) {
	return std::string(FIRST_NAMES[rng.range_i(0, N_FIRST - 1)]) + " " + LAST_NAMES[rng.range_i(0, N_LAST - 1)];
}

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
	priority_[3] = JobCat::Research;
	priority_[4] = JobCat::Repair;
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
		sv.name = person_name(econ_rng_);
		const bool dup = std::any_of(survivors.begin(), survivors.end(), [&](const Survivor &o) { return o.name == sv.name; });
		if (!dup) {
			break;
		}
	}
	sv.portrait = static_cast<uint32_t>(econ_rng_.next() & 0x7FFFFFFFu);
	// Arrive at the first gate if there is one, else just south of the command post (2 m off its
	// south edge; the bunker is bigger).
	const Vec2 cpc = cp_center();
	const float cp_half_h = cp_idx_ >= 0 ? static_cast<float>(structures[static_cast<size_t>(cp_idx_)].h) * CELL * 0.5f : CELL;
	Vec2 p = Vec2{ cpc.x, cpc.y + cp_half_h + 2.0f };
	for (const Structure &s : structures) {
		if (is_gate(s.kind)) {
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
	// A missing "research" (old 4-entry orders) goes directly in front of "repair", its default place.
	const bool had_research = has(JobCat::Research);
	for (JobCat c : { JobCat::Defence, JobCat::Water, JobCat::Food, JobCat::Repair }) {
		if (!has(c)) {
			out[n++] = c;
		}
	}
	if (!had_research) {
		const int r = static_cast<int>(std::find(out, out + n, JobCat::Repair) - out);
		for (int i = n; i > r; --i) {
			out[i] = out[i - 1];
		}
		out[r] = JobCat::Research;
		++n;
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
	// Slots in priority order; within a category nearest the command post first (centre to centre,
	// ties in structure order), so the closest buildings are staffed first when hands are short.
	std::vector<JobSlot> &slots = slots_;
	slots.clear();
	const Vec2 cp = cp_center();
	auto cp_d2 = [&](int i) {
		const Vec2 c = structures[static_cast<size_t>(i)].center();
		return (c.x - cp.x) * (c.x - cp.x) + (c.y - cp.y) * (c.y - cp.y);
	};
	// With auto repair off the crew slots stay while the upgrade or clearing queue has work.
	crew_for_upgrades_ = !auto_repair_ && (!upgrade_queue_.empty() || !clear_queue_.empty() || !trench_queue_.empty());
	for (JobCat c : priority_) {
		if (c == JobCat::Repair) {
			if (auto_repair_ || crew_for_upgrades_) {
				for (int k = 0; k < REPAIR_CREW_SLOTS; ++k) {
					slots.push_back({ c, -1 });
				}
			}
			continue;
		}
		job_structs_.clear();
		for (size_t i = 0; i < structures.size(); ++i) {
			const Structure &st = structures[i];
			// The bunker's research slots count as category research (kind_info has no stage).
			const JobCat sc = is_research_site(st) ? JobCat::Research : kind_info(st.kind).cat;
			if (st.alive() && sc == c && jobs_of(st) > 0) {
				job_structs_.push_back(static_cast<int>(i));
			}
		}
		std::stable_sort(job_structs_.begin(), job_structs_.end(), [&](int a, int b) { return cp_d2(a) < cp_d2(b); });
		for (int i : job_structs_) {
			const int jobs = jobs_of(structures[static_cast<size_t>(i)]);
			for (int j = 0; j < jobs; ++j) {
				slots.push_back({ c, i });
			}
		}
	}
	if (creative_) {
		creative_people(slots.size());
		jobs_dirty_ = false;
	}
	if (slots.size() > survivors.size()) {
		slots.resize(survivors.size()); // only the top slots get filled
	}
	std::vector<uint8_t> &taken = slot_taken_, &placed = sv_placed_;
	taken.assign(slots.size(), 0);
	placed.assign(survivors.size(), 0);
	bool changed = false;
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
		const int old_job = sv.job;
		const JobCat old_cat = sv.cat;
		if (k < slots.size()) {
			taken[k] = 1;
			sv.cat = slots[k].cat;
			sv.job = slots[k].s;
		} else {
			sv.cat = JobCat::None;
			sv.job = -1;
		}
		sv.at_job = false;
		changed = changed || sv.job != old_job || sv.cat != old_cat;
	}
	for (Structure &s : structures) {
		s.jobs_filled = 0;
	}
	for (const Survivor &sv : survivors) {
		if (sv.job >= 0) {
			++structures[static_cast<size_t>(sv.job)].jobs_filled;
		}
	}
	// Housing (beds shared with step 3d soldiers): soldiers take barracks beds first, then tents, then
	// the post / bunker (assign_soldier_beds); survivors fill the beds left in tents and barracks in
	// structure order (4 / 8 each), the rest sleep at the command post / bunker.
	std::vector<int> &room = bed_room_;
	room.assign(structures.size(), 0);
	for (size_t i = 0; i < structures.size(); ++i) {
		room[i] = structures[i].kind == Kind::Tent ? tent_beds(structures[i].level) : (structures[i].kind == Kind::Barracks ? BARRACKS_HOUSING : 0);
	}
	assign_soldier_beds(room);
	size_t si = 0;
	for (Survivor &sv : survivors) {
		while (si < structures.size() && room[si] <= 0) {
			++si;
		}
		if (si < structures.size()) {
			sv.home = static_cast<int>(si);
			--room[si];
		} else {
			sv.home = -1;
		}
	}
	if (changed) {
		++survivors_version;
	}
}

Game::HousingParts Game::housing_parts() const {
	HousingParts h;
	h.post = housing_post();
	for (const Structure &s : structures) {
		h.tents += s.kind == Kind::Tent ? tent_beds(s.level) : 0;
		h.tent_count += s.kind == Kind::Tent ? 1 : 0;
		h.barracks += s.kind == Kind::Barracks ? BARRACKS_HOUSING : 0;
	}
	return h;
}

int Game::housing() const {
	const HousingParts h = housing_parts();
	return h.post + h.tents + h.barracks + (creative_ ? CREATIVE_BEDS : 0);
}

int Game::jobs_of(const Structure &s) const {
	if (s.kind == Kind::CommandPost) {
		return s.stage >= 2 ? HQ_RESEARCH_SLOTS : 0;
	}
	if (s.kind == Kind::MgNest && s.automatic) {
		return 0; // step 3d: an automatic turret needs no gunner
	}
	return kind_info(s.kind).jobs;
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
		c += s.kind == Kind::Warehouse ? WAREHOUSE_FOOD * storage_mult() : 0.0f;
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
		c += s.kind == Kind::Warehouse ? warehouse_materials() : 0;
	}
	return c;
}

int Game::ammo_cap() const {
	int c = BASE_AMMO_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? static_cast<int>(static_cast<float>(WAREHOUSE_AMMO) * storage_mult()) : 0;
	}
	return c;
}

float Game::fuel_cap() const {
	float c = BASE_FUEL_CAP;
	for (const Structure &s : structures) {
		c += s.kind == Kind::Warehouse ? WAREHOUSE_FUEL * storage_mult() : 0.0f;
	}
	return c;
}

void Game::clamp_to_caps() {
	if (!unlimited_points_) {
		materials = std::min(materials, materials_cap());
	}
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

// ---------------------------------------------------------------- balance pass 1: materials income

int Game::supply_depots() const {
	int n = 0;
	for (const Structure &s : structures) {
		n += s.kind == Kind::SupplyDepot ? 1 : 0;
	}
	return n;
}

void Game::materials_income(float dt) {
	// Whole materials only (the stock is an int); the fraction carries over. At a full store the
	// delivery is lost, like a full warehouse at the 10:00 heli.
	materials_acc_ += materials_per_min() * dt / 60.0f;
	if (materials_acc_ >= 1.0f) {
		const int whole = static_cast<int>(materials_acc_);
		materials_acc_ -= static_cast<float>(whole);
		add_materials_capped(whole);
	}
}

void Game::ammo_income(float dt) {
	// Balance pass 4: same as materials, whole rounds, lost at a full store.
	ammo_acc_ += ammo_per_min() * dt / 60.0f;
	if (ammo_acc_ >= 1.0f) {
		const int whole = static_cast<int>(ammo_acc_);
		ammo_acc_ -= static_cast<float>(whole);
		const int cap = ammo_cap();
		if (ammo < cap) {
			ammo = std::min(cap, ammo + whole);
		}
	}
}

void Game::fuel_income(float dt) {
	// Balance pass 6: whole litres, lost at a full store. An empty stock waits for FUEL_RESTART_L, so the
	// generators restart for a while instead of starting and stalling on every litre.
	fuel_acc_ += fuel_per_min() * dt / 60.0f;
	const float batch = fuel > 0.0f ? 1.0f : FUEL_RESTART_L;
	if (fuel_acc_ < batch) {
		return;
	}
	const float whole = std::floor(fuel_acc_);
	fuel_acc_ -= whole;
	const float cap = fuel_cap();
	if (fuel < cap) {
		if (fuel <= 0.0f) {
			power_dirty_ = true; // generators are sources again
		}
		fuel = std::min(cap, fuel + whole);
	}
}

// ---------------------------------------------------------------- balance pass 2: survivor flow

int Game::radio_masts() const {
	int n = 0;
	for (const Structure &s : structures) {
		n += s.kind == Kind::RadioMast ? 1 : 0;
	}
	return n;
}

int Game::radio_masts_on() const {
	int n = 0;
	for (const Structure &s : structures) {
		n += s.kind == Kind::RadioMast && s.powered ? 1 : 0;
	}
	return n;
}

float Game::noise_radio() const { return NOISE_RADIO * static_cast<float>(radio_masts_on()); }

float Game::survivors_per_day() const {
	const float n = SURVIVORS_PER_DAY + SURVIVORS_PER_RATING * static_cast<float>(command_rating_) +
			SURVIVORS_PER_RADIO * static_cast<float>(std::min(RADIO_MAX, radio_masts_on()));
	return std::min(SURVIVORS_PER_DAY_MAX, n);
}

void Game::schedule_arrivals(float from_min) {
	arrival_times_.clear();
	const int day = clock.day;
	death_days_.erase(std::remove_if(death_days_.begin(), death_days_.end(), [&](int d) { return d < day - 3; }), death_days_.end());
	float n = survivors_per_day() - static_cast<float>(death_days_.size());
	const float people_n = static_cast<float>(people());
	if (people_n > 0.0f && food < people_n * FOOD_PER_SURVIVOR_DAY) {
		n *= 0.5f; // word gets around: the base is going hungry
	}
	// Only the part of the day that is left (day 1 starts at 08:00).
	const float from = std::max(from_min, ARRIVAL_FROM_MIN);
	const float span = ARRIVAL_TO_MIN - ARRIVAL_FROM_MIN;
	n *= span > 0.0f ? clampf((ARRIVAL_TO_MIN - from) / span, 0.0f, 1.0f) : 0.0f;
	n = std::max(0.0f, n);
	arrivals_expected_ = n;
	int count = static_cast<int>(n);
	if (arrival_rng_.chance(n - static_cast<float>(count))) {
		++count;
	}
	for (int i = 0; i < count && from < ARRIVAL_TO_MIN; ++i) {
		arrival_times_.push_back(arrival_rng_.range(from, ARRIVAL_TO_MIN));
	}
}

void Game::survivor_arrival() {
	// A real free bed only (beds held for ordered soldiers count as taken): arrivals never push the
	// base into sleeping outside or block requisitions.
	if (free_beds() <= 0) {
		if (turned_away_day_ != clock.day) {
			turned_away_day_ = clock.day;
			turned_away_ = 0;
		}
		++turned_away_;
		GameEvent e;
		e.type = GameEvent::SurvivorTurnedAway;
		events.push_back(e);
		return;
	}
	add_survivor();
	if (arrival_rng_.chance(SPECIALIST_ARRIVAL_CHANCE)) {
		survivors.back().skill = 1; // a trained researcher turned up
	}
	GameEvent e;
	e.type = GameEvent::SurvivorArrived;
	e.name = survivors.back().name;
	events.push_back(e);
	ensure_jobs();
}

void Game::rating_up(const char *reason) {
	if (command_rating_ >= RATING_MAX) {
		return;
	}
	++command_rating_;
	GameEvent e;
	e.type = GameEvent::SupplyRatingUp;
	e.a = command_rating_;
	e.key = reason;
	events.push_back(e);
}

// ---------------------------------------------------------------- per step

float Game::farmhouse_boost(const Structure &field) const {
	float boost = 0.0f;
	for (const Structure &s : structures) {
		if (s.kind == Kind::Farmhouse && footprint_gap(field, s) <= FARMHOUSE_RANGE) {
			boost += FARMHOUSE_BOOST;
		}
	}
	return boost;
}

// Fields x farmhouses only when structures change (build, demolish, destroyed), not per step.
void Game::refresh_farm_boost() {
	farm_boost_version_ = structures_version;
	farm_boost_.assign(structures.size(), 0.0f);
	for (size_t i = 0; i < structures.size(); ++i) {
		if (structures[i].kind == Kind::Field) {
			farm_boost_[i] = farmhouse_boost(structures[i]);
		}
	}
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
	// Balance pass 8: a full water store stops the electric pumps (hysteresis to WATER_PUMP_RESTART).
	const float wcap = water_cap();
	if (water >= wcap - 0.01f) {
		water_pumps_idle_ = true;
	} else if (water < WATER_PUMP_RESTART * wcap) {
		water_pumps_idle_ = false;
	}
	if (farm_boost_version_ != structures_version || farm_boost_.size() != structures.size()) {
		refresh_farm_boost();
	}
	for (size_t si = 0; si < structures.size(); ++si) {
		Structure &s = structures[si];
		const int jobs = jobs_of(s);
		const float staff = jobs > 0 ? static_cast<float>(s.jobs_filled) / static_cast<float>(jobs) * ws : 0.0f;
		switch (s.kind) {
			case Kind::HandPump:
				s.production = HAND_PUMP_WATER_H * staff;
				water_prod += s.production;
				break;
			case Kind::WaterPump:
				s.production = s.powered && !water_pumps_idle_ ? WATER_PUMP_WATER_H * staff : 0.0f;
				water_prod += s.production;
				break;
			case Kind::Farmhouse:
				s.production = FARMHOUSE_FOOD_H * staff;
				food_prod += s.production;
				break;
			case Kind::Field:
				if (!night && water >= 1.0f && staff > 0.0f) {
					s.production = FIELD_FOOD_H * staff * (1.0f + farm_boost_[si] + (research_done(Research::Irrigation) ? IRRIGATION_BONUS : 0.0f));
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
	const float n = static_cast<float>(people()); // step 3d: soldiers eat and drink like survivors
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
	const float n = static_cast<float>(people());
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
		if (people() <= housing()) {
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
	// Balance pass 2: today's survivor arrivals, spread over the day.
	schedule_arrivals(ARRIVAL_FROM_MIN);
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
	const Structure &st = structures[static_cast<size_t>(idx)];
	const Kind k = st.kind;
	const CellPos cell = st.cell();
	auto die = [&](size_t i, const char *cause) {
		GameEvent e;
		e.type = GameEvent::SurvivorDied;
		e.name = survivors[i].name;
		e.key = cause;
		e.cell = cell;
		events.push_back(e);
		grief_ = std::max(-40.0f, grief_ + MORALE_PER_DEATH);
		death_days_.push_back(clock.day);
		survivors.erase(survivors.begin() + static_cast<std::ptrdiff_t>(i));
		jobs_dirty_ = true;
		++survivors_version;
	};
	for (size_t i = 0; i < survivors.size();) {
		Survivor &sv = survivors[i];
		if (sv.home == idx) {
			// Asleep in a tent that is destroyed: they die with it. Not yet in bed (walking home, by
			// day) or a demolished tent: they move to the command post.
			if (destroyed && sv.inside && (k == Kind::Tent || k == Kind::Barracks) && sv.cat != JobCat::Research) {
				die(i, "DEATH_BUILDING_LOST");
				continue;
			}
			sv.home = -1;
		}
		if (sv.job != idx) {
			++i;
			continue;
		}
		// Workers present in a destroyed structure die (gunners always are; at night the others
		// are at home and survive; researchers stay at the research tent at night).
		if (destroyed && (!sv.inside || sv.cat == JobCat::Research)) {
			die(i, k == Kind::MgNest ? "DEATH_TOWER_LOST" : "DEATH_BUILDING_LOST");
			continue;
		}
		sv.job = -1;
		sv.cat = JobCat::None;
		sv.at_job = false;
		jobs_dirty_ = true;
		++survivors_version;
		++i;
	}
}

// ---------------------------------------------------------------- survivors walking

void Game::pick_survivor_target(Survivor &sv, bool night) {
	const Vec2 cp = cp_center();
	// Offsets below were tuned for the 2x2 post (half height 2 m); the bunker is 4x4 (4 m).
	const float south = cp_idx_ >= 0 ? static_cast<float>(structures[static_cast<size_t>(cp_idx_)].h) * CELL * 0.5f - CELL : 0.0f;
	const Structure *job = sv.job >= 0 && sv.job < static_cast<int>(structures.size()) && structures[static_cast<size_t>(sv.job)].alive()
			? &structures[static_cast<size_t>(sv.job)]
			: nullptr;
	float ax = cp.x, ay = cp.y + 6.0f + south, rx = 4.0f, ry = 2.5f; // idle: loiter south of the command post
	if (job && job->kind == Kind::MgNest) {
		const Vec2 c = job->center();
		ax = c.x;
		ay = c.y;
		rx = ry = 0.0f;
	} else if (job && is_research_site(*job)) {
		// Researchers work in the tent (or the bunker) day and night (the one 24 h job).
		const Vec2 c = job->center();
		ax = c.x;
		ay = c.y;
		rx = ry = 0.0f;
	} else if (night) {
		const Structure *home = sv.home >= 0 && sv.home < static_cast<int>(structures.size()) ? &structures[static_cast<size_t>(sv.home)] : nullptr;
		const Vec2 h = home && (home->kind == Kind::Tent || home->kind == Kind::Barracks) ? home->center() : cp;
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
		const size_t ntargets = repair_targets_.size() + upgrade_targets_.size();
		if (ntargets > 0) {
			const size_t k = static_cast<size_t>(nth) % ntargets;
			const CellPos t = k < repair_targets_.size() ? repair_targets_[k] : upgrade_targets_[k - repair_targets_.size()];
			const Vec2 c = cell_center(t.x, t.y);
			ax = c.x;
			ay = c.y + 1.3f;
			rx = 0.6f;
			ry = 0.2f;
		} else {
			ax = cp.x - 3.0f;
			ay = cp.y + 3.5f + south;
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
	const bool planned = sv.path_tx == sv.tx && sv.path_ty == sv.ty;
	const float dx = sv.end_x - sv.x, dy = sv.end_y - sv.y;
	const bool reached = planned && (sv.stuck || (sv.path_i >= sv.path.size() && dx * dx + dy * dy < 0.09f));
	if (outside || (reached && sv.wander <= 0.0f)) {
		// A few tries for a spot survivors can stand on (not inside a building); else the last roll.
		for (int tries = 0; tries < 4; ++tries) {
			sv.tx = ax + econ_rng_.range(-rx, rx);
			sv.ty = ay + econ_rng_.range(-ry, ry);
			const int gx = static_cast<int>(sv.tx / CELL), gy = static_cast<int>(sv.ty / CELL);
			if (terrain.in_bounds(gx, gy) && survivor_walkable(gy * terrain.w + gx)) {
				break;
			}
		}
		sv.wander = econ_rng_.range(2.0f, 6.0f);
	}
}

// ---------------------------------------------------------------- survivor paths

bool Game::survivor_walkable(int cell) const {
	const size_t i = static_cast<size_t>(cell);
	const Terrain t = terrain.cells[i];
	if (t == Terrain::Water || t == Terrain::House) {
		return false;
	}
	if (!mines_.empty() && mines_[i] == 1) {
		return false; // step 3e: survivors and soldiers route around armed mines
	}
	const int32_t si = struct_at[i];
	if (si < 0) {
		return true;
	}
	const Kind k = structures[static_cast<size_t>(si)].kind;
	return k == Kind::Field || k == Kind::Stairs || k == Kind::Airstrip || is_gate(k); // own gates let survivors through, open or closed; stairs and the airstrip are walked over
}

int Game::friendly_local(int cell) const {
	if (friendly_.empty() || cell < 0) {
		return -1;
	}
	const int x = cell % terrain.w - friendly_x0_, y = cell / terrain.w - friendly_y0_;
	if (x < 0 || y < 0 || x >= friendly_.width() || y >= friendly_.height()) {
		return -1;
	}
	return y * friendly_.width() + x;
}

void Game::ensure_friendly() {
	if (friendly_version_ != structures_version || friendly_mines_ver_ != mines_route_ver_) {
		rebuild_friendly();
	}
}

// One Dijkstra over survivor-walkable cells (uniform cost) from the command post door, on the window
// covering every structure + FRIENDLY_MARGIN. Only structures change walkability (gates count as
// passable either way), so this runs on build/demolish/destroy, not per step.
void Game::rebuild_friendly() {
	friendly_version_ = structures_version;
	friendly_mines_ver_ = mines_route_ver_;
	++friendly_seq_;
	++friendly_rebuilds;
	int x0 = cp_cell_.x, y0 = cp_cell_.y, x1 = cp_cell_.x + 1, y1 = cp_cell_.y + 1; // widened by the structures below
	for (const Structure &s : structures) {
		if (s.alive()) {
			x0 = std::min(x0, s.x);
			y0 = std::min(y0, s.y);
			x1 = std::max(x1, s.x + s.w - 1);
			y1 = std::max(y1, s.y + s.h - 1);
		}
	}
	auto widen = [&](const PathAgent &a) {
		const int cx = static_cast<int>(a.x / CELL), cy = static_cast<int>(a.y / CELL);
		x0 = std::min(x0, cx);
		y0 = std::min(y0, cy);
		x1 = std::max(x1, cx);
		y1 = std::max(y1, cy);
	};
	for (const Survivor &sv : survivors) {
		widen(sv);
	}
	for (const Squad &q : squads_) { // step 3d: soldiers walk on the same field
		for (const Soldier &so : q.soldiers) {
			widen(so);
			PathAgent t;
			t.x = so.tx;
			t.y = so.ty;
			widen(t);
		}
	}
	x0 = std::max(0, x0 - FRIENDLY_MARGIN);
	y0 = std::max(0, y0 - FRIENDLY_MARGIN);
	x1 = std::min(terrain.w - 1, x1 + FRIENDLY_MARGIN);
	y1 = std::min(terrain.h - 1, y1 + FRIENDLY_MARGIN);
	friendly_x0_ = x0;
	friendly_y0_ = y0;
	const int w = x1 - x0 + 1, h = y1 - y0 + 1;
	friendly_window_w_ = w;
	friendly_window_h_ = h;
	const size_t n = static_cast<size_t>(w * h);
	friendly_cost_.resize(n);
	friendly_diag_.resize(n);
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const bool ok = survivor_walkable((y + y0) * terrain.w + x + x0);
			const size_t i = static_cast<size_t>(y * w + x);
			friendly_cost_[i] = ok ? 1.0f : -1.0f;
			friendly_diag_[i] = ok ? 0 : 1;
		}
	}
	// The door: the first walkable cell around the command post footprint (see find_door). A single
	// root keeps every survivor route on one tree (paths meet on their way to the door).
	find_door(friendly_cost_, friendly_goals_);
	friendly_ok_ = !friendly_goals_.empty();
	friendly_.compute(w, h, friendly_cost_, friendly_diag_, friendly_goals_);
	chain_mark_.assign(n, 0);
	chain_pos_.resize(n);
	chain_stamp_ = 0;
}

// The door on a window cost grid (friendly window): the first passable cell around the command post
// footprint (2x2 post, or the 4x4 bunker / construction site), south side first (west to east), then
// east and west (bottom up), north, then the corners.
void Game::find_door(const std::vector<float> &cost, std::vector<FlowGoal> &goals) const {
	goals.clear();
	const int x0 = friendly_x0_, y0 = friendly_y0_;
	const int w = friendly_window_w_, h = friendly_window_h_;
	int px = cp_cell_.x, py = cp_cell_.y, pw = 2, ph = 2;
	if (cp_idx_ >= 0 && structures[static_cast<size_t>(cp_idx_)].alive()) {
		const Structure &cps = structures[static_cast<size_t>(cp_idx_)];
		px = cps.x;
		py = cps.y;
		pw = cps.w;
		ph = cps.h;
	}
	auto try_door = [&](int ox, int oy) {
		if (!goals.empty()) {
			return;
		}
		const int cx = px + ox - x0, cy = py + oy - y0;
		if (cx >= 0 && cy >= 0 && cx < w && cy < h && cost[static_cast<size_t>(cy * w + cx)] > 0.0f) {
			goals.push_back({ cy * w + cx, 0.0f });
		}
	};
	for (int ox = 0; ox < pw; ++ox) {
		try_door(ox, ph); // south
	}
	for (int oy = ph - 1; oy >= 0; --oy) {
		try_door(pw, oy); // east
	}
	for (int oy = ph - 1; oy >= 0; --oy) {
		try_door(-1, oy); // west
	}
	for (int ox = 0; ox < pw; ++ox) {
		try_door(ox, -1); // north
	}
	try_door(-1, ph);
	try_door(pw, ph);
	try_door(pw, -1);
	try_door(-1, -1);
}

// Step 3d: the soldier field. Same window and door as the friendly field, but gates are closed:
// soldiers never route through a gate, so a closed ring (walls + gates) keeps every soldier route
// on the base side. Cells it reaches are the base side (Game::base_side). Built lazily, only while
// soldiers are about (squads or requisitions), once per friendly rebuild.
void Game::ensure_soldier_field() {
	ensure_friendly();
	if (soldier_seq_ == friendly_seq_ && !soldier_.empty()) {
		return;
	}
	soldier_seq_ = friendly_seq_;
	const int w = friendly_window_w_, h = friendly_window_h_;
	const size_t n = static_cast<size_t>(w * h);
	soldier_cost_.resize(n);
	soldier_diag_.resize(n);
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const size_t i = static_cast<size_t>(y * w + x);
			const int cell = (y + friendly_y0_) * terrain.w + x + friendly_x0_;
			const int32_t si = struct_at[static_cast<size_t>(cell)];
			const bool ok = friendly_cost_[i] > 0.0f && !(si >= 0 && is_gate(structures[static_cast<size_t>(si)].kind));
			soldier_cost_[i] = ok ? 1.0f : -1.0f;
			soldier_diag_[i] = ok ? 0 : 1;
		}
	}
	find_door(soldier_cost_, soldier_goals_);
	soldier_ok_ = !soldier_goals_.empty();
	soldier_.compute(w, h, soldier_cost_, soldier_diag_, soldier_goals_);
	// Open base: the field reaches the window's edge (no closed ring), so cells beyond the window
	// are on the base side too.
	soldier_open_ = false;
	for (int x = 0; x < w && !soldier_open_; ++x) {
		soldier_open_ = soldier_.reachable(x) || soldier_.reachable((h - 1) * w + x);
	}
	for (int y = 0; y < h && !soldier_open_; ++y) {
		soldier_open_ = soldier_.reachable(y * w) || soldier_.reachable(y * w + w - 1);
	}
}

bool Game::base_side(int cell) const {
	if (!soldier_ok_ || soldier_.empty() || cell < 0 || cell >= terrain.w * terrain.h) {
		return false;
	}
	const int l = friendly_local(cell);
	return l >= 0 ? soldier_.reachable(l) : soldier_open_;
}

// Reachable walkable cell for standing at / leaving `cell` (map index) on field `f` (the friendly
// field or the soldier field; same window): the cell itself, else the closest-to-the-door one among
// its 4 neighbours, then its 8 neighbours, then within `radius`. Returns a window-local index, -1 if
// none.
int Game::field_entry(const FlowField &f, int cell, int radius) const {
	const int l = friendly_local(cell);
	if (l >= 0 && f.reachable(l)) {
		return l;
	}
	const int cx = cell % terrain.w, cy = cell / terrain.w;
	int best = -1;
	float best_d = 0.0f;
	auto consider = [&](int x, int y) {
		if (!terrain.in_bounds(x, y)) {
			return;
		}
		const int c = friendly_local(y * terrain.w + x);
		if (c >= 0 && f.reachable(c) && (best < 0 || f.dist(c) < best_d)) {
			best = c;
			best_d = f.dist(c);
		}
	};
	consider(cx, cy - 1);
	consider(cx, cy + 1);
	consider(cx - 1, cy);
	consider(cx + 1, cy);
	for (int r = 1; r <= radius && best < 0; ++r) {
		for (int y = cy - r; y <= cy + r; ++y) {
			for (int x = cx - r; x <= cx + r; ++x) {
				if (std::max(std::abs(x - cx), std::abs(y - cy)) == r) {
					consider(x, y);
				}
			}
		}
	}
	return best;
}

int Game::path_entry_radius(int cell) const {
	// 2 cells reach every side of a 2x2 building from its centre cell; inside the 4x4 HQ bunker /
	// construction site it takes 3 (its centre cell is 2 cells from the south/east edges but 3 from
	// the west/north ones), else bunker researchers and sleepers get stuck when only the west/north
	// sides are open.
	return cp_idx_ >= 0 && struct_at[static_cast<size_t>(cell)] == cp_idx_ ? HQ_SIZE / 2 + 1 : 2;
}

// Appends the route on field `f` from local cell s to local cell t (map indices): down the tree from
// s until it meets t's own way to the door, then back up that way (reverse descent) to t.
bool Game::append_route(const FlowField &f, int s, int t, std::vector<int> &out) {
	chain_.clear();
	for (int c = t; c >= 0; c = f.next(c)) {
		chain_.push_back(c);
	}
	if (++chain_stamp_ == 0) { // wrapped: clear the marks once
		std::fill(chain_mark_.begin(), chain_mark_.end(), 0u);
		chain_stamp_ = 1;
	}
	for (size_t i = 0; i < chain_.size(); ++i) {
		chain_mark_[static_cast<size_t>(chain_[i])] = chain_stamp_;
		chain_pos_[static_cast<size_t>(chain_[i])] = static_cast<int32_t>(i);
	}
	int c = s;
	while (chain_mark_[static_cast<size_t>(c)] != chain_stamp_) {
		out.push_back(friendly_global(c));
		c = f.next(c);
		if (c < 0) { // cannot happen on one tree; be safe
			return false;
		}
	}
	for (int k = chain_pos_[static_cast<size_t>(c)]; k >= 0; --k) {
		out.push_back(friendly_global(chain_[static_cast<size_t>(k)]));
	}
	return true;
}

// Resets the agent's route for its current target. Returns false when it stands in its target cell
// (straight there, no path); sets sc / tc (map cells of agent and target).
bool Game::begin_path(PathAgent &a, int &sc, int &tc) const {
	a.path.clear();
	a.path_i = 0;
	a.path_tx = a.tx;
	a.path_ty = a.ty;
	a.path_ver = friendly_seq_;
	a.stuck = false;
	a.end_x = a.tx;
	a.end_y = a.ty;
	auto cell_of = [&](float px, float py) {
		const int gx = std::min(terrain.w - 1, std::max(0, static_cast<int>(px / CELL)));
		const int gy = std::min(terrain.h - 1, std::max(0, static_cast<int>(py / CELL)));
		return gy * terrain.w + gx;
	};
	sc = cell_of(a.x, a.y);
	tc = cell_of(a.tx, a.ty);
	return sc != tc;
}

// The target point is inside a building (job, tent, MG tower, wall) or off the field: stop at the
// reachable cell t next to it instead of walking in. The first path entry is the cell the agent
// stands in: skip it unless it has to step out of a building first.
void Game::finish_path(PathAgent &a, int sc, int tc, int t) const {
	if (friendly_local(tc) != t) {
		const int g = friendly_global(t);
		const Vec2 e = cell_center(g % terrain.w, g / terrain.w);
		a.end_x = e.x;
		a.end_y = e.y;
	}
	if (!a.path.empty() && a.path.front() == sc) {
		a.path_i = 1;
	}
}

// Plans the survivor's route on the friendly tree. Leaves sv.stuck set (and no path) when either end
// has no reachable cell nearby.
void Game::plan_survivor_path(PathAgent &sv) {
	int sc = 0, tc = 0;
	if (!begin_path(sv, sc, tc)) {
		return; // same cell: straight there
	}
	const int s = friendly_ok_ ? field_entry(friendly_, sc, path_entry_radius(sc)) : -1;
	const int t = friendly_ok_ ? field_entry(friendly_, tc, path_entry_radius(tc)) : -1;
	if (s < 0 || t < 0 || !append_route(friendly_, s, t, sv.path)) {
		sv.path.clear();
		sv.stuck = true;
		return;
	}
	finish_path(sv, sc, tc, t);
}

// Step 3d: a soldier's route on the soldier field (gates closed), so it stays on the base side and
// mounts a wall from the inside. A soldier who is not on the base side (outside a closed ring, e.g.
// dropped by the debug spawn) first follows the friendly field (through a gate) until it reaches the
// base side. A target off the base side (a bed outside the walls) falls back to the friendly field.
// Call with the soldier field current (ensure_soldier_field).
void Game::plan_soldier_path(PathAgent &so) {
	int sc = 0, tc = 0;
	if (!begin_path(so, sc, tc)) {
		return;
	}
	const int t = soldier_ok_ ? field_entry(soldier_, tc, path_entry_radius(tc)) : -1;
	if (t < 0) {
		plan_survivor_path(so); // the target lies off the base side: the friendly field (gates open)
		return;
	}
	int s = field_entry(soldier_, sc, path_entry_radius(sc));
	if (s < 0) {
		// Off the base side: down the friendly tree (toward the door, which is on the base side)
		// until the first base-side cell.
		int c = friendly_ok_ ? field_entry(friendly_, sc, path_entry_radius(sc)) : -1;
		while (c >= 0 && !soldier_.reachable(c)) {
			so.path.push_back(friendly_global(c));
			c = friendly_.next(c);
		}
		s = c;
	}
	if (s < 0 || !append_route(soldier_, s, t, so.path)) {
		so.path.clear();
		so.stuck = true;
		return;
	}
	finish_path(so, sc, tc, t);
}

// Can a soldier standing at map cell `cell` get to the base side (directly, or through a gate)?
bool Game::soldier_can_reach_base(int cell) const {
	if (!soldier_ok_) {
		return false;
	}
	if (field_entry(soldier_, cell, path_entry_radius(cell)) >= 0) {
		return true;
	}
	return friendly_ok_ && field_entry(friendly_, cell, path_entry_radius(cell)) >= 0;
}

// Walks an agent through its path's cell centres, then straight to the end point. d = distance
// left to the end point afterwards (1e9 while still on the path).
void Game::walk_agent(PathAgent &a, float speed, float dt, float &d) {
	float budget = a.stuck ? 0.0f : speed * dt;
	d = 0.0f;
	for (;;) {
		const bool on_path = a.path_i < a.path.size();
		float wx = a.end_x, wy = a.end_y;
		if (on_path) {
			const int c = a.path[a.path_i];
			const Vec2 cc = cell_center(c % terrain.w, c / terrain.w);
			wx = cc.x;
			wy = cc.y;
		}
		const float dx = wx - a.x, dy = wy - a.y;
		d = std::sqrt(dx * dx + dy * dy);
		if (d > 0.05f && budget > 0.0f) {
			const float step = std::min(budget, d);
			a.x += dx / d * step;
			a.y += dy / d * step;
			a.heading = yaw_of(dx, dy);
			a.anim += step * 2.6f;
			budget -= step;
			d -= step;
		}
		if (on_path && d <= 0.05f) {
			++a.path_i;
			continue; // waypoint reached: carry on with what is left of this step
		}
		if (on_path) {
			d = 1e9f; // still under way
		}
		break;
	}
}

void Game::update_survivors(float dt) {
	const bool night = clock.is_night();
	ensure_friendly(); // before targets are picked: paths compare against its version
	for (Survivor &sv : survivors) {
		pick_survivor_target(sv, night);
		if (sv.tx != sv.path_tx || sv.ty != sv.path_ty || sv.path_ver != friendly_seq_) {
			plan_survivor_path(sv);
		}
		const bool gunner = sv.cat == JobCat::Defence && sv.job >= 0;
		float d = 0.0f;
		walk_agent(sv, SURVIVOR_WALK, dt, d);
		if (sv.stuck || (d <= 0.05f && sv.path_i >= sv.path.size())) {
			sv.wander -= dt;
		}
		const bool there = !sv.stuck && sv.path_i >= sv.path.size() && d <= 0.3f;
		sv.at_job = there && sv.job >= 0;
		sv.inside = night && !gunner && there;
		if (gunner && there && sv.job < static_cast<int>(structures.size())) {
			sv.heading = structures[static_cast<size_t>(sv.job)].mg.yaw; // gunner faces the gun
		}
	}
}

} // namespace dp
