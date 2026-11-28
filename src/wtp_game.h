#pragma once

#include <vector>
#include <set>
#include <map>
#include <deque>
#include <string>
#include "wtp_robin_hood.h"

#include "main.h"

// tracing statements
#ifdef BUILD_DEBUG
	#define TRACE (DEBUG && false)
	#define trace(...) if (TRACE) { fprintf(debug_log, __VA_ARGS__); }
	#define trace_flush(...) if (TRACE) { fprintf(debug_log, __VA_ARGS__); fflush(debug_log); }
#else
	#define TRACE (false)
	#define trace(...) /* Nothing */
	#define trace_flush(...) /* Nothing */
#endif

extern char const NULLPTR_STRING[];

extern const std::array<Triad, 3> Triads;

// first level triad based defensive structure facilities
FacilityId constexpr TRIAD_DEFENSIVE_FACILITIES[] = {FAC_PERIMETER_DEFENSE, FAC_NAVAL_YARD, FAC_AEROSPACE_COMPLEX};
// all defensive structure facilities
FacilityId constexpr DEFENSIVE_FACILITIES[] = {FAC_PERIMETER_DEFENSE, FAC_NAVAL_YARD, FAC_AEROSPACE_COMPLEX, FAC_TACHYON_FIELD};

extern double const INF;

constexpr size_t TRIAD_COUNT = TRIAD_AIR + 1;
constexpr std::array<Triad, TRIAD_COUNT> TRIADS = {TRIAD_LAND, TRIAD_SEA, TRIAD_AIR};

// map get value or default
template<typename Map>
typename Map::mapped_type getOrDefault(Map const &map, typename Map::key_type const &key, typename Map::mapped_type const &defaultValue)
{
	auto iterator = map.find(key);
	return iterator != map.end() ? iterator->second : defaultValue;
}

// StaticVector
template<typename T, size_t N>
struct StaticVector
{
	std::array<T, N> data{};
	size_t count = 0;

	void clear() { count = 0; }
	void push_back(const T& v) { data[count++] = v; }

	// returns a reference to the next slot and advances size,
	// without requiring a fully-formed T to copy in
	T& push_back_direct() { return data[count++]; }

	[[nodiscard]] size_t size() const { return count; }
	T& operator[](size_t i) { return data[i]; }
	T* begin() { return data.data(); }
	T* end() { return data.data() + count; }

};

struct Profile
{
	std::string name;
	bool running = false;
	int executionCount = 0;
	clock_t startTime = 0;
	clock_t totalTime = 0;

	void start();
	void pause();
	void resume();
	void stop();

};
struct ProfileNode
{
	std::string name;
	Profile profile;
	std::vector<int> childIndexes;
};
class Profiling
{
private:

	static constexpr int NAME_LENGTH = 120;

	// deque keeps Profile pointers valid when nodes are appended
	static std::deque<ProfileNode> profiles;
	static std::vector<int> topIndexes;

	static std::vector<std::pair<int, int>> getOrderedNodes();
	static Profile *getProfile(std::string name);
	static Profile *addTopProfile(std::string name);
	static Profile *addChildProfile(std::string name, std::string parentName);

public:

	static void reset();
	static void start(std::string name);
	static void start(std::string name, std::string parentName);
	static void pause(std::string name);
	static void resume(std::string name);
	static void stop(std::string name);
	static void print();

};

struct IdIntValue
{
	int id;
	int value;
};

struct IdDoubleValue
{
	int id;
	double value;

};

struct MapIntValue
{
	MAP *tile = nullptr;
	int value = INT_MAX;

	MapIntValue(MAP *_tile, int _value)
	: tile(_tile), value(_value)
	{}

};

struct MapDoubleValue
{
	MAP *tile = nullptr;
	double value = INF;

	MapDoubleValue(MAP *_tile, double _value)
	: tile(_tile), value(_value)
	{}

};

/*
Information about defend economic effect and remaining health.
*/
struct VehicleDefendInfo
{
	double economicEffect;
	double relativeDamage;
};

/// surface type (land or sea)
enum SurfaceType
{
	ST_LAND,
	ST_SEA,
};
static constexpr int SurfaceTypeCount = ST_SEA + 1;

enum EngagementMode
{
	EM_MELEE,
	EM_ARTILLERY,
};
int const ENGAGEMENT_MODE_COUNT = EM_ARTILLERY + 1;
std::array<EngagementMode, ENGAGEMENT_MODE_COUNT> const ENGAGEMENT_MODES = {EM_MELEE, EM_ARTILLERY};

enum CombatMode
{
	CM_MELEE,
	CM_ARTILLERY_DUEL,
	CM_BOMBARDMENT,
};
static constexpr int CombatMode_COUNT = CM_BOMBARDMENT + 1;

enum COMBAT_TYPE
{
	CT_CON = 0,
	CT_PSI = 1,
};
static constexpr int COMBAT_TYPE_COUNT = CT_PSI + 1;

/// strength for psi/con against psi/con
struct CombatStrength
{
	// [attacker gear type (psi/con)][defender gear type (psi/con)]
	std::array<std::array<double, COMBAT_TYPE_COUNT>, COMBAT_TYPE_COUNT> values;

	void accumulate(CombatStrength &combatStrength, double multiplier = 1.0);
	double getAttackEffect(int vehicleId);

};

/**
Combination of factionId and unitId uniquely definining game unit properties.
*/
struct FactionUnit
{
	int factionId;
	int unitId;
	int key = -1;

	static int encodeKey(int factionId, int unitId);
	static int encodeKey(int vehicleId);

	FactionUnit(int _factionId, int _unitId);
	FactionUnit(int _key);
	int encodeKey();

};

/**
Combination of two faction-units and engagement mode identifying combat.
*/
struct FactionUnitCombat
{
	FactionUnit attackerFactionUnit;
	FactionUnit defenderFactionUnit;
	EngagementMode engagementMode;

	static int encodeKey(int attackerKey, int defenderKey, EngagementMode engagementMode);
	static int encodeKey(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode);

	FactionUnitCombat(FactionUnit _attackerFactionUnit, FactionUnit _defenderFactionUnit, EngagementMode _engagementMode);
	FactionUnitCombat(int _key);

};

/**
Combination of two faction/unit identifying combat with the combat effect attached.
*/
struct FactionUnitCombatEffect
{
	FactionUnitCombat factionUnitCombat;
	double effect;

	FactionUnitCombatEffect(FactionUnitCombat _factionUnitCombat, double effect);

};

int const MAX_RANGE = 40;
int const MAX_REACHABLE_LOCATION_RANGE = 40;
int const MAX_REACHABLE_LOCATION_COUNT = (1 + 2 * MAX_REACHABLE_LOCATION_RANGE) * (1 + 2 * MAX_REACHABLE_LOCATION_RANGE);

// extended triad
// - terrain/base/bunker defensive bonuses
// - base new unit morale
enum ExtendedTriad
{
	EXTENDED_TRIAD_LAND		= 0,
	EXTENDED_TRIAD_SEA		= 1,
	EXTENDED_TRIAD_AIR		= 2,
	EXTENDED_TRIAD_PSI		= 3,
	EXTENDED_TRIAD_PROBE	= 4,
};
constexpr size_t ATTACK_TRIAD_COUNT = EXTENDED_TRIAD_PSI + 1;
constexpr std::array<ExtendedTriad, ATTACK_TRIAD_COUNT> ATTACK_TRIADS = {EXTENDED_TRIAD_LAND, EXTENDED_TRIAD_SEA, EXTENDED_TRIAD_AIR, EXTENDED_TRIAD_PSI, };

/// alien units
const std::vector<int> ALIEN_UNITS
{
    BSC_MIND_WORMS,
    BSC_ISLE_OF_THE_DEEP,
    BSC_LOCUSTS_OF_CHIRON,
    BSC_SEALURK,
    BSC_SPORE_LAUNCHER,
    BSC_FUNGAL_TOWER,
};

enum MovementType
{
	MT_AIR,
	MT_SEA,
	MT_SEA_NATIVE,
	MT_LAND,
	MT_LAND_NATIVE,
	MT_LAND_EASY,
	MT_LAND_HOVER,
	MT_LAND_NATIVE_HOVER,
};
size_t const MOVEMENT_TYPE_COUNT = MT_LAND_NATIVE_HOVER + 1;
size_t const SEA_MOVEMENT_TYPE_FIRST = MT_SEA;
size_t const SEA_MOVEMENT_TYPE_LAST = MT_SEA_NATIVE;
size_t const SEA_MOVEMENT_TYPE_COUNT = SEA_MOVEMENT_TYPE_LAST - SEA_MOVEMENT_TYPE_FIRST + 1;
size_t const LAND_MOVEMENT_TYPE_FIRST = MT_LAND;
size_t const LAND_MOVEMENT_TYPE_LAST = MT_LAND_NATIVE_HOVER;
size_t const LAND_MOVEMENT_TYPE_COUNT = LAND_MOVEMENT_TYPE_LAST - LAND_MOVEMENT_TYPE_FIRST + 1;
// basic land movement ignores hovering
size_t const BASIC_LAND_MOVEMENT_TYPE_FIRST = MT_LAND;
size_t const BASIC_LAND_MOVEMENT_TYPE_LAST = MT_LAND_NATIVE;
size_t const BASIC_LAND_MOVEMENT_TYPE_COUNT = BASIC_LAND_MOVEMENT_TYPE_LAST - BASIC_LAND_MOVEMENT_TYPE_FIRST + 1;
std::array<MovementType, SEA_MOVEMENT_TYPE_COUNT> const SEA_MOVEMENT_TYPES {MT_SEA, MT_SEA_NATIVE};
std::array<MovementType, LAND_MOVEMENT_TYPE_COUNT> const LAND_MOVEMENT_TYPES {MT_LAND, MT_LAND_NATIVE, MT_LAND_EASY, MT_LAND_HOVER, MT_LAND_NATIVE_HOVER};
std::array<MovementType, BASIC_LAND_MOVEMENT_TYPE_COUNT> const BASIC_LAND_MOVEMENT_TYPES {MT_LAND, MT_LAND_NATIVE};

//// array structures
//template<class T, int N> class ArrayVector : public std::array<T,N>
//{
//private:
//	int size = 0;
//public:
//	void clear()
//	{
//		size = 0;
//	}
//	void push_back(T element)
//	{
//		if (size < N) this->at(size++) = element;
//	}
//	typename std::array<T,N>::iterator begin()
//	{
//		return this->begin();
//	}
//	typename std::array<T,N>::iterator end()
//	{
//		return this->begin() + size;
//	}
//};
//template<class T, int N> class ArrayView
//{
//private:
//	std::array<T,N> *a;
//	int b;
//	int e;
//public:
//	void set(std::array<T,N> *_a, int _b, int _e)
//	{
//		a = _a;
//		b = _b;
//		e = _e;
//	}
//	typename std::array<T,N>::iterator begin()
//	{
//		return a->begin() + b;
//	}
//	typename std::array<T,N>::iterator end()
//	{
//		return a->begin() + e;
//	}
//};

/// combination of angle and tile
struct MapAngle
{
	MAP *tile;
	int angle;
};

/**
coordinate location
*/
struct Location
{
	int x;
	int y;
	
	int minAbs() const { return std::min(std::abs(x), std::abs(y)); }
	int maxAbs() const { return std::max(std::abs(x), std::abs(y)); }
	int absDiff() const { return abs(abs(x) - abs(y)); }
	
	Location(int _x, int _y)
	: x(_x), y(_y)
	{}
	Location()
	: Location(-1, -1)
	{}
	
	bool isValid() const
	{
		return x != -1 && y != -1;
	}
	
	bool isOnMap() const
	{
		return x >= 0 && x < *MapAreaX && y >= 0 && y < *MapAreaY;
	}

};
bool operator==( Location &o1,  Location &o2);
bool operator!=( Location &o1,  Location &o2);

struct RepairInfo
{
	bool full;
	int damage;
	int time;
};

struct Budget
{
	int economy;
	int psych;
	int labs;
};

struct Resource
{
	double nutrient;
	double mineral;
	double energy;
	
	Resource(double _nutrient, double _mineral, double _energy)
	: nutrient(_nutrient), mineral(_mineral), energy(_energy)
	{}
	
	Resource()
	: Resource(0.0, 0.0, 0.0)
	{}
	
	static Resource combine(Resource o1, Resource o2)
	{
		return {o1.nutrient + o2.nutrient, o1.mineral + o2.mineral, o1.energy + o2.energy};
	}

	static bool isEqualOrInferior(Resource const &o1, Resource const &o2)
	{
		return
			o1.nutrient <= o2.nutrient && o1.mineral <= o2.mineral && o1.energy <= o2.energy
		;
	}
	
};

struct Income
{
	double income;
	double incomeGrowth;
	
	Income() : income(0.0), incomeGrowth(0.0) {}
	Income(double _income, double _incomeGrowth) : income(_income), incomeGrowth(_incomeGrowth) {}
	
};

struct RangeTile
{
	int dx;
	int dy;
	MAP *tile = nullptr;
};

class SummaryStatistics
{
private:
	double sumWeight = 0.0;
	double sumWeightValue = 0.0;
public:
	void clear()
	{
		this->sumWeight = 0.0;
		this->sumWeightValue = 0.0;
	}
	void add(double value, double weight = 1.0)
	{
		assert(weight >= 0.0);
		sumWeight += weight;
		sumWeightValue += weight * value;
	}
//	double sumWeight()
//	{
//		return sumWeight;
//	}
	double sum()
	{
		return sumWeightValue;
	}
	double mean()
	{
		return sumWeight <= 0.0 ? 0.0 : sumWeightValue / sumWeight;
	}
};

class HarmonicSummaryStatistics
{
private:
	double sumWeight = 0.0;
	double sumWeightValue = 0.0;
public:
	void clear()
	{
		this->sumWeight = 0.0;
		this->sumWeightValue = 0.0;
	}
	void add(double value, double weight = 1.0)
	{
		assert(weight >= 0.0);
		assert(value > 0.0);
		sumWeight += weight;
		sumWeightValue += weight * 1.0 / value;
	}
	double getWeight()
	{
		return sumWeight;
	}
	double getHarmonicSum()
	{
		return sumWeightValue;
	}
	double getHarmonicMean()
	{
		return sumWeight <= 0.0 || sumWeightValue <= 0.0 ? 0.0 : 1.0 / (sumWeightValue / sumWeight);
	}
};

// integer resource combination
struct ResourceYield
{
	int nutrient;
	int mineral;
	int energy;

	ResourceYield(int _nutrient, int _mineral, int _energy)
	: nutrient(_nutrient), mineral(_mineral), energy(_energy)
	{}

	ResourceYield()
	: ResourceYield(0, 0, 0)
	{}

	/*
	Compares yields.
	-1 : 1 is inferior to 2
	 0 : neither
	 1 : 1 is superior to 2
	*/
	static int compare(ResourceYield o1, ResourceYield o2)
	{
		return
			o1.nutrient == o2.nutrient && o1.mineral == o2.mineral && o1.energy == o2.energy
			? 0
			:
			o1.nutrient <= o2.nutrient && o1.mineral >= o2.mineral && o1.energy >= o2.energy
			? -1
			:
			o1.nutrient >= o2.nutrient && o1.mineral >= o2.mineral && o1.energy >= o2.energy
			? +1
			:  0
		;

	}

	// equal
	static bool isEqual(ResourceYield o1, ResourceYield o2)
	{
		return
			(o1.nutrient == o2.nutrient && o1.mineral == o2.mineral && o1.energy == o2.energy)
		;
	}

	// superior
	static bool isSuperior(ResourceYield o1, ResourceYield o2)
	{
		return
			(o1.nutrient >= o2.nutrient && o1.mineral >= o2.mineral && o1.energy >= o2.energy)
			&&
			(o1.nutrient > o2.nutrient || o1.mineral > o2.mineral || o1.energy > o2.energy)
		;

	}

	// equal or superior
	static bool isEqualOrSuperior(ResourceYield o1, ResourceYield o2)
	{
		return
			(o1.nutrient >= o2.nutrient && o1.mineral >= o2.mineral && o1.energy >= o2.energy)
		;
	}

	// inferior
	static bool isInferior(ResourceYield o1, ResourceYield o2)
	{
		return
			(o1.nutrient <= o2.nutrient && o1.mineral <= o2.mineral && o1.energy <= o2.energy)
			&&
			(o1.nutrient < o2.nutrient || o1.mineral < o2.mineral || o1.energy < o2.energy)
		;
	}

	// equal or inferior
	static bool isEqualOrInferior(ResourceYield o1, ResourceYield o2)
	{
		return
			(o1.nutrient <= o2.nutrient && o1.mineral <= o2.mineral && o1.energy <= o2.energy)
		;
	}

};

// =======================================================
// tile offsets
// =======================================================

constexpr int RANGE_OFFSET_COUNT[] = {1, 9, 25, 49, 81, 121, 169, 225, 289};
constexpr int ANGLE_COUNT = 8;
constexpr int RANGE2_TILE_COUNT = 25;
constexpr int OFFSETS[289][2] =
{
	{  0,  0},
	{  1, -1},
	{  2,  0},
	{  1,  1},
	{  0,  2},
	{ -1,  1},
	{ -2,  0},
	{ -1, -1},
	{  0, -2},
	{  2, -2},
	{  2,  2},
	{ -2,  2},
	{ -2, -2},
	{  1, -3},
	{  3, -1},
	{  3,  1},
	{  1,  3},
	{ -1,  3},
	{ -3,  1},
	{ -3, -1},
	{ -1, -3},
	{  4,  0},
	{ -4,  0},
	{  0,  4},
	{  0, -4},
	{  1, -5},
	{  2, -4},
	{  3, -3},
	{  4, -2},
	{  5, -1},
	{  5,  1},
	{  4,  2},
	{  3,  3},
	{  2,  4},
	{  1,  5},
	{ -1,  5},
	{ -2,  4},
	{ -3,  3},
	{ -4,  2},
	{ -5,  1},
	{ -5, -1},
	{ -4, -2},
	{ -3, -3},
	{ -2, -4},
	{ -1, -5},
	{  0,  6},
	{  6,  0},
	{  0, -6},
	{ -6,  0},
	{  0, -8},
	{  1, -7},
	{  2, -6},
	{  3, -5},
	{  4, -4},
	{  5, -3},
	{  6, -2},
	{  7, -1},
	{  8,  0},
	{  7,  1},
	{  6,  2},
	{  5,  3},
	{  4,  4},
	{  3,  5},
	{  2,  6},
	{  1,  7},
	{  0,  8},
	{ -1,  7},
	{ -2,  6},
	{ -3,  5},
	{ -4,  4},
	{ -5,  3},
	{ -6,  2},
	{ -7,  1},
	{ -8,  0},
	{ -7, -1},
	{ -6, -2},
	{ -5, -3},
	{ -4, -4},
	{ -3, -5},
	{ -2, -6},
	{ -1, -7},
	{  0,-10},
	{  1, -9},
	{  2, -8},
	{  3, -7},
	{  4, -6},
	{  5, -5},
	{  6, -4},
	{  7, -3},
	{  8, -2},
	{  9, -1},
	{ 10,  0},
	{  9,  1},
	{  8,  2},
	{  7,  3},
	{  6,  4},
	{  5,  5},
	{  4,  6},
	{  3,  7},
	{  2,  8},
	{  1,  9},
	{  0, 10},
	{ -1,  9},
	{ -2,  8},
	{ -3,  7},
	{ -4,  6},
	{ -5,  5},
	{ -6,  4},
	{ -7,  3},
	{ -8,  2},
	{ -9,  1},
	{-10,  0},
	{ -9, -1},
	{ -8, -2},
	{ -7, -3},
	{ -6, -4},
	{ -5, -5},
	{ -4, -6},
	{ -3, -7},
	{ -2, -8},
	{ -1, -9},
	{  0,-12},
	{  1,-11},
	{  2,-10},
	{  3, -9},
	{  4, -8},
	{  5, -7},
	{  6, -6},
	{  7, -5},
	{  8, -4},
	{  9, -3},
	{ 10, -2},
	{ 11, -1},
	{ 12,  0},
	{ 11,  1},
	{ 10,  2},
	{  9,  3},
	{  8,  4},
	{  7,  5},
	{  6,  6},
	{  5,  7},
	{  4,  8},
	{  3,  9},
	{  2, 10},
	{  1, 11},
	{  0, 12},
	{ -1, 11},
	{ -2, 10},
	{ -3,  9},
	{ -4,  8},
	{ -5,  7},
	{ -6,  6},
	{ -7,  5},
	{ -8,  4},
	{ -9,  3},
	{-10,  2},
	{-11,  1},
	{-12,  0},
	{-11, -1},
	{-10, -2},
	{ -9, -3},
	{ -8, -4},
	{ -7, -5},
	{ -6, -6},
	{ -5, -7},
	{ -4, -8},
	{ -3, -9},
	{ -2,-10},
	{ -1,-11},
	{  0,-14},
	{  1,-13},
	{  2,-12},
	{  3,-11},
	{  4,-10},
	{  5, -9},
	{  6, -8},
	{  7, -7},
	{  8, -6},
	{  9, -5},
	{ 10, -4},
	{ 11, -3},
	{ 12, -2},
	{ 13, -1},
	{ 14,  0},
	{ 13,  1},
	{ 12,  2},
	{ 11,  3},
	{ 10,  4},
	{  9,  5},
	{  8,  6},
	{  7,  7},
	{  6,  8},
	{  5,  9},
	{  4, 10},
	{  3, 11},
	{  2, 12},
	{  1, 13},
	{  0, 14},
	{ -1, 13},
	{ -2, 12},
	{ -3, 11},
	{ -4, 10},
	{ -5,  9},
	{ -6,  8},
	{ -7,  7},
	{ -8,  6},
	{ -9,  5},
	{-10,  4},
	{-11,  3},
	{-12,  2},
	{-13,  1},
	{-14,  0},
	{-13, -1},
	{-12, -2},
	{-11, -3},
	{-10, -4},
	{ -9, -5},
	{ -8, -6},
	{ -7, -7},
	{ -6, -8},
	{ -5, -9},
	{ -4,-10},
	{ -3,-11},
	{ -2,-12},
	{ -1,-13},
	{  0,-16},
	{  1,-15},
	{  2,-14},
	{  3,-13},
	{  4,-12},
	{  5,-11},
	{  6,-10},
	{  7, -9},
	{  8, -8},
	{  9, -7},
	{ 10, -6},
	{ 11, -5},
	{ 12, -4},
	{ 13, -3},
	{ 14, -2},
	{ 15, -1},
	{ 16,  0},
	{ 15,  1},
	{ 14,  2},
	{ 13,  3},
	{ 12,  4},
	{ 11,  5},
	{ 10,  6},
	{  9,  7},
	{  8,  8},
	{  7,  9},
	{  6, 10},
	{  5, 11},
	{  4, 12},
	{  3, 13},
	{  2, 14},
	{  1, 15},
	{  0, 16},
	{ -1, 15},
	{ -2, 14},
	{ -3, 13},
	{ -4, 12},
	{ -5, 11},
	{ -6, 10},
	{ -7,  9},
	{ -8,  8},
	{ -9,  7},
	{-10,  6},
	{-11,  5},
	{-12,  4},
	{-13,  3},
	{-14,  2},
	{-15,  1},
	{-16,  0},
	{-15, -1},
	{-14, -2},
	{-13, -3},
	{-12, -4},
	{-11, -5},
	{-10, -6},
	{ -9, -7},
	{ -8, -8},
	{ -7, -9},
	{ -6,-10},
	{ -5,-11},
	{ -4,-12},
	{ -3,-13},
	{ -2,-14},
	{ -1,-15},
}
;

int const OFFSET_COUNT_CENTER = 1;
int const OFFSET_COUNT_ADJACENT = 9;
int const OFFSET_COUNT_RADIUS = 21;
int const OFFSET_COUNT_RADIUS_SIDE = 37;
int const OFFSET_COUNT_RADIUS_CORNER = 45;

int const BASE_TILE_OFFSETS[OFFSET_COUNT_RADIUS_CORNER][2] =
{
	// center
	{+0,+0},
	// adjacent
	{+1,-1},
	{+2,+0},
	{+1,+1},
	{+0,+2},
	{-1,+1},
	{-2,+0},
	{-1,-1},
	{+0,-2},
	// base radius outer
	{+2,-2},
	{+2,+2},
	{-2,+2},
	{-2,-2},
	{+1,-3},
	{+3,-1},
	{+3,+1},
	{+1,+3},
	{-1,+3},
	{-3,+1},
	{-3,-1},
	{-1,-3},
	// base radius side
	{+3,-3},
	{+3,+3},
	{-3,+3},
	{-3,-3},
	{-0,-4},
	{+4,+0},
	{+0,+4},
	{-4,-0},
	{+2,-4},
	{+4,-2},
	{+4,+2},
	{+2,+4},
	{-2,+4},
	{-4,+2},
	{-4,-2},
	{-2,-4},
	// base radius adjacent
	{+5,-1},
	{+5,+1},
	{+1,+5},
	{-1,+5},
	{-5,+1},
	{-5,-1},
	{-1,-5},
	{+1,-5},
};

char const * getLocationString(Location location);
char const * getLocationString(int tileIndex);
char const * getLocationString(MAP const *tile);

int getOffsetIndex(int dx, int dy);
int getOffsetIndex(int x1, int y1, int x2, int y2);
int getOffsetIndex(MAP *tile1, MAP *tile2);

// =======================================================
// tile offsets - end
// =======================================================

struct VehicleFilter
{
	int factionId = -1;
	int triad = -1;
	int weaponType = -1;
};

// =======================================================
// MAP conversions
// =======================================================

bool isOnMap(MAP const* tile);
bool isOnMap(int x, int y);
Location getLocation(int tileIndex);
Location getLocation(MAP const* tile);
int getX(int tileIndex);
int getY(int tileIndex);
int getX(MAP const* tile);
int getY(MAP const* tile);
int getMapTileIndex(int x, int y);
MAP *getMapTile(int x, int y);
Location getDelta(MAP *tile1, MAP *tile2);
Location getRectangularCoordinates(Location diagonal, bool shift);
Location getRectangularCoordinates(Location diagonal);
Location getRectangularCoordinates(MAP *tile, bool shift);
Location getDiagonalCoordinates(Location rectangular);

// =======================================================
// MAP conversions - end
// =======================================================

// =======================================================
// iterating surrounding locations
// =======================================================

std::vector<MapAngle> const getAdjacentMapAngles(MAP *tile);
std::array<int, ANGLE_COUNT> getAdjacentTileIndexes(int tileIndex);
std::array<int, RANGE2_TILE_COUNT> getRange2TileIndexes(int tileIndex);
StaticVector<MAP *, 8> getAdjacentTiles(MAP const *tile);
std::vector<MAP *> getSideTiles(MAP const* tile);

std::vector<MAP *> getSquareOffsetTiles(MAP const* center, int beginIndex, int endIndex);
std::vector<MAP *> getSquareBlockRadiusTiles(MAP const* center, int minRadius, int maxRadius);
std::vector<MAP *> getRangeTiles(MAP const* center, int range, bool includeCenter);

std::vector<MAP *> getBaseOffsetTiles(int x, int y, int offsetBegin, int offsetEnd);
std::vector<MAP *> getBaseOffsetTiles(MAP *center, int offsetBegin, int offsetEnd);
std::vector<MAP *> getBaseAdjacentTiles(int x, int y, bool includeCenter);
std::vector<MAP *> getBaseAdjacentTiles(MAP *center, bool includeCenter);
std::vector<MAP *> getBaseRadiusTiles(int x, int y, bool includeCenter);
std::vector<MAP *> getBaseRadiusTiles(MAP *center, bool includeCenter);
std::vector<MAP *> getBaseExternalRadiusTiles(MAP *center);
std::vector<MAP *> getBaseRadiusSideTiles(MAP *center);
std::vector<MAP *> getBaseRadiusAdjacentTiles(MAP *center);

// =======================================================
// iterating surrounding locations - end
// =======================================================

bool has_armor(int factionId, int armorId);
bool has_reactor(int factionId, int reactorId);
int getBaseMineralCost(int baseId, int item);
int getBaseItemCost(int baseId, int item);
int veh_triad(int id);
int map_rainfall(MAP const *tile);
int map_level(MAP const *tile);
int map_elevation(MAP const *tile);
int map_rockiness(MAP const *tile);
bool map_base(MAP const *tile);
bool map_has_item(MAP const *tile, uint32_t item);
bool map_has_landmark(MAP const *tile, int landmark);
int isBonusAt(MAP const *tile);
int getNutrientBonus(MAP const *tile);
int getMineralBonus(MAP const *tile);
int getEnergyBonus(MAP const *tile);
bool isLandmarkBonus(MAP const *tile);
int veh_speed_without_roads(int id);
int unit_chassis_speed(int id);
int veh_chassis_speed(int id);
int unit_triad(int id);
double random_double(double scale);
bool isSeaBase(int baseId);
BASE *vehicle_home_base(VEH *vehicle);
MAP *base_square(BASE *base);
bool unit_has_ability(int id, int ability);
bool vehicle_has_ability(int vehicleId, int ability);
bool isBaseHasFacility(int base_id, int facility_id);
void setBaseFacility(int base_id, int facility_id, bool add);
bool has_facility_tech(int faction_id, int facility_id);
int getBaseDoctors(int id);
int getDoctorSpecialistType(int factionId);
int getBaseBuildingItem(int baseId);
bool isBaseBuildingUnit(int baseId);
bool isBaseBuildingFacility(int baseId);
bool isBaseBuildingProject(int baseId);
bool isBaseProductionWithinRetoolingExemption(int baseId);
int getBaseBuildingItemMineralCost(int baseId);
double getUnitPsiOffenseStrength(int factionId, int unitId);
double getUnitPsiDefenseStrength(int factionId, int unitId);
double getUnitConOffenseStrength(int unitId);
double getUnitConDefenseStrength(int unitId);
double getUnitConArtilleryDuelStrength(int unitId);
double getVehiclePsiOffenseStrength(int vehicleId, bool ignoreDamage = false);
double getVehiclePsiDefenseStrength(int vehicleId, bool ignoreDamage = false);
double getVehicleConOffenseStrength(int vehicleId, bool ignoreDamage = false);
double getVehicleConDefenseStrength(int vehicleId, bool ignoreDamage = false);
double getVehicleConArtilleryDuelStrength(int vehicleId);
double getVehicleConOffensePower(int vehicleId);
double getVehicleConDefensePower(int vehicleId);
double getFactionSEPlanetOffenseModifier(int factionId);
double getFactionSEPlanetDefenseModifier(int factionId);
double getPsiCombatBaseOdds(int triad);
bool isCombatUnit(int unitId);
bool isCombatVehicle(int vehicleId);
bool isUtilityVehicle(int vehicleId);
bool isOgreUnit(int unitId);
bool isOgreVehicle(int vehicleId);
bool isRepairableVehicle(int vehicleId);
bool isMonolithInteractingVehicle(int vehicleId);
bool isMonolithUpgradableVehicle(int vehicleId);
double calculatePsiDamageAttack(int id, int enemyId);
double calculatePsiDamageDefense(int id, int enemyId);
VehOrder getVehicleOrder(int vehicleId);
void setVehicleOrder(int vehicleId, int order);
int getBaseMapTileIndex(int baseId);
MAP *getBaseMapTile(int baseId);
int getVehicleMapTileIndex(int vehicleId);
MAP *getVehicleMapTile(int vehicleId);
bool isImprovedTile(MAP *tile);
bool isImprovedTile(int x, int y);
bool isSupplyUnit(int unitId);
bool isSupplyVehicle(int vehicleId);
bool isColonyUnit(int id);
bool isArtifactUnit(int unitId);
bool isArtifactVehicle(int id);
bool isColonyVehicle(int id);
bool isFormerUnit(int unitId);
bool isFormerVehicle(int vehicleId);
bool isFormerVehicle(VEH *vehicle);
bool isConvoyUnit(int unitId);
bool isConvoyVehicle(int vehicleId);
bool isTransportVehicle(VEH *vehicle);
bool isTransportUnit(int unitId);
bool isTransportVehicle(int vehicleId);
bool isSeaTransportUnit(int unitId);
bool isSeaTransportVehicle(int vehicleId);
bool isVehicleProbe(VEH *vehicle);
bool isVehicleIdle(int vehicleId);
bool isMeleeUnit(int unitId);
bool isMeleeVehicle(int vehicleId);
bool isArtilleryUnit(int unitId);
bool isArtilleryVehicle(int vehicleId);
bool isActiveArtilleryVehicle(int vehicleId);
bool isLandArtilleryUnit(int unitId);
bool isLandArtilleryVehicle(int vehicleId);
void computeBase(int baseId, bool resetWorkedTiles, MAP *excludedTile = nullptr);
robin_hood::unordered_flat_set<int> getBaseConnectedRegions(int id);
robin_hood::unordered_flat_set<int> getBaseConnectedOceanRegions(int baseId);
double evaluateUnitConDefenseEffectiveness(int id);
double evaluateUnitConOffenseEffectiveness(int id);
double evaluateUnitPsiDefenseEffectiveness(int id);
double evaluateUnitPsiOffenseEffectiveness(int id);
double getBaseDefenseMultiplier(int baseId, ExtendedTriad attackTriad);
double getBaseDefenseMultiplier(int baseId, int attackerUnitId, int defenderUnitId);
MAP *getBaseWorkerTile(int baseId, int workerNumber);
std::vector<MAP *> getBaseWorkableTiles(int baseId, bool startWithCenter);
std::vector<MAP *> getBaseWorkedTiles(int baseId);
int getBaseWorkerCount(int baseId);
bool isBaseWorkedTile(int baseId, int x, int y);
bool isBaseWorkedTile(int baseId, MAP *tile);
std::vector<int> getDesignedFactionUnitIds(int factionId, bool includeObsolete, bool includeNotPrototyped);
bool isVehicleNativeLand(int vehicleId);
bool isBaseBuildingColony(int baseId);
int getFacilityPopulationLimit(int factionId, int facilityId);
bool isBaseFacilityAvailable(int baseId, int facilityId);
bool isBaseConnectedToRegion(int baseId, int region);
bool isTileConnectedToRegion(int x, int y, int region);
std::vector<int> getRegionBases(int factionId, int region);
std::vector<int> getBaseGarrison(int baseId);
std::vector<int> getBaseInfantryDefenderGarrison(int baseId);
std::vector<int> getFactionBases(int factionId);
double estimateUnitBaseLandNativeProtection(int unitId, int factionId, bool ocean);
double getVehicleBaseNativeProtection(int baseId, int vehicleId);
double getFactionOffenseMultiplier(int factionId);
double getFactionDefenseMultiplier(int factionId);
double getFactionFanaticBonusMultiplier(int factionId);
double getVehicleBaseNativeProtectionPotential(int vehicleId);
double getVehicleBaseNativeProtectionEfficiency(int vehicleId);
int getBasePoliceRating(int baseId);
int getBasePolicePower(int baseId, bool police2x);
int getBaseAllowedPolice(int baseId);
int getBasePoliceCount(int baseId, bool police2x);
char *getVehicleUnitName(int vehicleId);
int getVehicleUnitPlan(int vehicleId);
double getBaseNativeProtection(int baseId);
bool isExploredEdge(int factionId, int x, int y);
bool isVehicleExploring(int vehicleId);
bool isVehicleCanHealAtThisLocation(int vehicleId);
robin_hood::unordered_flat_set<int> getAdjacentOceanRegions(int x, int y);
robin_hood::unordered_flat_set<int> getConnectedOceanRegions(int factionId, int x, int y);
void setMapTileVisibleToFaction(MAP *tile, int factionId);
bool isDiploStatus(int faction1Id, int faction2Id, int diploStatus);
void setDiploStatus(int faction1Id, int faction2Id, int diploStatus, bool on);
int getRemainingMinerals(int baseId);
std::vector<int> getStackVehicleIds(int vehicleId);
std::vector<int> getTileVehicleIds(MAP *tile);
void setTerraformingAction(int vehicleId, int action);
bool isCoast(MAP *tile);
bool isOceanRegionCoast(int x, int y, int oceanRegion);
std::vector<int> getLoadedVehicleIds(int vehicleId);
bool is_ocean_deep(MAP* sq);
bool isVehicleAtLocation(int vehicleId, int x, int y);
bool isVehicleAtLocation(int vehicleId, MAP *tile);
std::vector<int> getFactionLocationVehicleIds(int factionId, MAP *tile);
void hurryProduction(BASE* base, int minerals, int cost);
bool isVehicleOnTransport(int vehicleId);
bool isVehicleOnSeaTransport(int vehicleId);
bool isLandVehicleOnTransport(int vehicleId);
int getVehicleTransportId(int vehicleId);
bool isFriendlyTerritory(int factionId, MAP const *tile);
bool isUnfriendlyTerritory(int factionId, MAP* tile);
bool isNeutralTerritory(int factionId, MAP* tile);
bool isHostileTerritory(int factionId, MAP* tile);
bool isUnitHasAbility(int unitId, int ability);
bool isVehicleHasAbility(int vehicleId, int ability);
bool isScoutUnit(int unitId);
bool isScoutVehicle(int vehicleId);
bool isPodPoppingUnit(int unitId);
bool isPodPoppingVehicle(int vehicleId);
bool isTargettedLocation(MAP *tile);
bool isFactionTargettedLocation(MAP *tile, int factionId);
double getNativePsiAttackStrength(int triad);
double getMoraleMultiplier(int morale);
int getVehicleMorale(int vehicleId);
double getVehicleMoraleMultiplier(int vehicleId);
double getBaseIntrinsicPsiDefenseMultiplier();
bool isWithinFriendlySensorRange(int factionId, MAP *tile);
bool isOffenseSensorBonusApplicable(int factionId, MAP *tile);
bool isDefenseSensorBonusApplicable(int factionId, MAP *tile);
int getRegionPodCount(int x, int y, int range, int region);
MAP *getNearbyItemLocation(int x, int y, int range, int item);
bool isMapRangeHasItem(int x, int y, int range, uint32_t item);
bool isVehicleHealing(int vehicleId);
bool isVehicleInRegion(int vehicleId, int region);
bool isProbeUnit(int unitId);
bool isProbeVehicle(int vehicleId);
double battleCompute(int attackerVehicleId, int defenderVehicleId, bool longRangeCombat);
double battleComputeStack(int attackerVehicleId, int defenderVehicleId, bool longRangeCombat);
int getVehicleSpeedWithoutRoads(int id);
VehWeapon getFactionBestWeapon(int factionId);
VehWeapon getFactionBestWeapon(int factionId, int limit);
VehArmor getFactionBestArmor(int factionId);
VehArmor getFactionBestArmor(int factionId, int limit);
VehArmor getFactionBestPrototypedArmor(int factionId);
int getBaseIdAt(int x, int y);
bool isNativeUnit(int unitId);
bool isNativeVehicle(int vehicleId);
bool isRegularUnit(int unitId);
bool isRegularCombatUnit(int unitId);
bool isRegularVehicle(int vehicleId);
double getPercentageBonusMultiplier(double percentageBonus);
bool isMineBonus(MAP *tile);
std::vector<int> selectVehicles( VehicleFilter filter);
bool isNextToRegion(int x, int y, int region);
int getSeaTransportInStack(int vehicleId);
bool isSeaTransportInStack(int vehicleId);
bool isSeaTransportAt(MAP *tile, int factionId);
bool isAvailableSeaTransportAt(MAP *tile, int factionId);
int countPodsInBaseRadius(int x, int y);
bool isBlocked(int factionId, MAP *tile);
bool isZoc(int factionId, MAP *fromTile, MAP *toTile);
double getBattleOdds(int attackerVehicleId, int defenderVehicleId, int longRangeFire);
double getBattleOddsAt(int attackerVehicleId, int defenderVehicleId, bool longRangeCombat, MAP *battleTile);
double getBattleStackOdds(int attackerVehicleId, int defenderVehicleId, int longRangeCombat);
double getAttackEffect(int attackerVehicleId, int defenderVehicleId);
double getStackAttackEffect(int attackerVehicleId, std::vector<int> defenderVehicleIds, bool longRangeCombat);
int getUnitOffenseValue(int unitId);
int getUnitDefenseValue(int unitId);
int getVehicleOffenseValue(int vehicleId);
int getVehicleDefenseValue(int vehicleId);
bool isFactionSpecial(int factionId, int special);
bool isFactionHasBonus(int factionId, int bonusId);
double getAlienMoraleMultiplier();
MAP *getNearestLandTerritory(int x, int y, int factionId);
void killVehicle(int vehicleId);
bool isVehicleOnTransport(int vehicleId, int transportVehicleId);
void board(int vehicleId, int transportVehicleId);
void board(int vehicleId);
void unboard(int vehicleId);
int getTransportCapacity(int transportVehicleId);
int getTransportUsedCapacity(int transportVehicleId);
int getTransportRemainingCapacity(int transportVehicleId);
bool isTransportHasCapacity(int transportVehicleId);
int getVehicleMaxPower(int vehicleId);
int getVehiclePower(int vehicleId);
double getVehicleRelativeDamage(int vehicleId);
double getVehicleRelativeHealth(int vehicleId);
int getVehicleHitPoints(int vehicleId, bool psiCombat);
int getBaseGrowthRate(int baseId);
bool isCommlink(int factionId1, int factionId2);
bool isVendetta(int factionId1, int factionId2);
bool isPact(int factionId1, int factionId2);
bool isTreaty(int factionId1, int factionId2);
bool isFriendly(int factionId1, int factionId2);
bool isUnfriendly(int factionId1, int factionId2);
bool isHostile(int factionId1, int factionId2);
bool isNeutral(int factionId1, int factionId2);
int getVehicleMaxPsiHP(int vehicleId);
int getVehicleCurrentPsiHP(int vehicleId);
int getVehicleMaxConHP(int vehicleId);
int getVehicleCurrentConHP(int vehicleId);
int getUnitSlotById(int unitId);
int getUnitIdBySlot(int factionId, int slot);
int getUnitIndex(int factionId, int unitId);
int getBasePoliceSuppressedDrones(int baseId);
bool isReactorIgnoredInCombat(bool psiCombat);
bool isInfantryUnit(int unitId);
bool isInfantryVehicle(int vehicleId);
bool isPolice2xUnit(int unitId, int factionId);
bool isPolice2xVehicle(int vehicleId);
int getVehiclePoliceTypeIndex(int vehicleId);
bool isInfantryPolice2xUnit(int unitId, int factionId);
bool isInfantryPolice2xVehicle(int vehicleId);
bool isPsiCombat(int attackerUnitId, int defenderUnitId);
double getAlienTurnOffenseModifier();
double getAlienTurnDefenseModifier();
int getFactionMaintenance(int factionId);
int getFactionNetIncome(int factionId);
int getFactionGrossIncome(int factionId);
double getFactionTechPerTurn(int factionId);
bool isVehicleOnSentry(int vehicleId);
bool isVehicleOnAlert(int vehicleId);
bool isVehicleOnHold(int vehicleId);
bool isVehicleOnHold10Turns(int vehicleId);
void setVehicleOnSentry(int vehicleId);
void setVehicleOnAlert(int vehicleId);
void setVehicleOnHold(int vehicleId);
void setVehicleOnHold10Turns(int vehicleId);
int getDx(int x1, int x2);
int getDy(int y1, int y2);
int getAbilityProportionalCost(int abilityId);
int getAbilityFlatCost(int abilityId);
UNIT *getUnit(int unitId);
VEH *getVehicle(int vehicleId);
BASE *getBase(int baseId);
bool isBaseHasNativeRepairFacility(int baseId);
bool isBaseHasRegularRepairFacility(int baseId, int triad);
MFaction *getMFaction(int factionId);
Faction *getFaction(int factionId);
CChassis *getChassis(int chassisId);
CChassis *getUnitChassis(int unitId);
CChassis *getVehicleChassis(int vehicleId);
bool isNeedlejetUnit(int unitId);
bool isNeedlejetVehicle(int vehicleId);
bool isNeedlejetInFlightUnit(int unitId, MAP *tile);
bool isAircraftUnit(int unitId);
bool isAircrafttVehicle(int vehicleId);
bool isAircraftInFlightUnit(int unitId, MAP *tile);
bool isAircraftInFlightVehicle(int vehicleId);
bool isNeedlejetInFlightVehicle(int vehicleId);
void longRangeFire(int vehicleId, int offsetIndex);
void longRangeFire(int vehicleId, MAP *attackLocation);
RepairInfo getVehicleRepairInfo(int vehicleId, MAP *tile);
CAbility *getAbility(int abilityId);
void obsoleteUnit(int unitId, int factionId);
void reinstateUnit(int unitId, int factionId);
int divideIntegerRoundUp(int divident, int divisor);
CFacility *getFacility(int facilityId);
bool isAtArtilleryDamageLimit(int vehicleId);
CCitizen *getCitizen(int specialistType);
void setBaseSpecialist(int baseId, int specialistIndex, int specialistType);
bool removeBaseDoctor(int baseId);
void removeBaseDoctors(int baseId);
bool addBaseDoctor(int baseId);
int getVehicleMaxRebaseTurns(int vehicleId);
CTerraform *getTerraform(int terraformType);
int getBaseBDrones(int baseId);
bool isAllowedBaseLocation(int factionId, MAP *tile);
bool isMobileUnit(int unitId);
bool isAtAirbase(int vehicleId);
bool isUnitCanAttackNeedlejetInFlight(int unitId);
bool isUnitCanBombardAircraftInFlight(int unitId);
int getClosestHostileBaseRange(int factionId, MAP *tile);
double getEuclidianDistance(int x1, int y1, int x2, int y2);
int getVehicleUnitCost(int vehicleId);
bool isAllowedMove(int vehicleId, MAP *srcTile, MAP *dstTile);
bool isZocAffectedUnit(int unitId);
bool isZocAffectedVehicle(int vehicleId);
bool isZocIgnoringUnit(int unitId);
bool isZocIgnoringVehicle(int vehicleId);
int getBaseAt(MAP *tile);
bool isBaseAt(MAP const *tile);
bool isFactionBaseAt(MAP *tile, int factionId);
bool isFriendlyBaseAt(MAP *tile, int factionId);
bool isHostileBaseAt(MAP *tile, int factionId);
bool isNeutralBaseAt(MAP *tile, int factionId);
bool isUnfriendlyBaseAt(MAP *tile, int factionId);
bool isEmptyHostileBaseAt(MAP *tile, int factionId);
bool isEmptyNeutralBaseAt(MAP *tile, int factionId);
bool isBunkerAt(MAP const *tile);
bool isVehicleAt(MAP *tile);
bool isHostileVehicleAt(MAP *tile, int factionId);
bool isUnfriendlyVehicleAt(MAP *tile, int factionId);
bool isHostileSurfaceVehicleAt(MAP *tile, int factionId);
bool isUnitCanInitiateArtilleryDuel(int attackerUnitId, int defenderUnitId);
bool isUnitCanInitiateBombardment(int attackerUnitId, int defenderUnitId);
bool isAirbaseAt(MAP const *tile);
bool isArtilleryAt(MAP *tile);
std::vector<int> getTileSurfaceVehicleIds(MAP *tile);
bool isSurfaceUnit(int unitId);
bool isSurfaceVehicle(int vehicleId);
bool isBombardmentUnit(int unitId);
bool isBombardmentVehicle(int vehicleId);
void setVehicleWaypoints(int vehicleId,  std::vector<MAP *> waypoints);
MAP *getVehicleMoveToDestination(int vehicleId);
bool isHoveringLandUnit(int unitId);
bool isHoveringLandVehicle(int vehicleId);
bool isEasyFungusEnteringLandUnit(int unitId);
bool isEasyFungusEnteringVehicle(int vehicleId);
int getBaseMineralMultiplierNumerator(int baseId);
double getBaseMineralMultiplier(int baseId);
double getBaseEnergyEfficiencyCoefficient(int baseId);
double getBaseEnergyMultiplier(int baseId);
int getBaseEconomyMultiplierNumerator(int baseId);
double getBaseEconomyMultiplier(int baseId);
int getBasePsychMultiplierNumerator(int baseId);
double getBasePsychMultiplier(int baseId);
int getBaseLabsMultiplierNumerator(int baseId);
double getBaseLabsMultiplier(int baseId);
int getFactionEconomyAllocationPenalty(int factionId);
int getFactionLabsAllocationPenalty(int factionId);
bool isLandVechileMoveAllowed(int vehicleId, MAP *from, MAP *to);
int getRange(int x1, int y1, int x2, int y2);
int getRange(int tile1Index, int tile2Index);
int getRange(MAP const* tile1, MAP const* tile2);
int getVectorDist(int x1, int y1, int x2, int y2);
int getVectorDist(int tile1Index, int tile2Index);
int getVectorDist(MAP  *tile1, MAP  *tile2);
int getProximity(int x1, int y1, int x2, int y2);
double getEuqlideanDistanceSquared(MAP  *origin, MAP  *destination);
double getEuqlideanDistance(MAP  *origin, MAP  *destination);
int getDiagonalDistanceDoubled(MAP  *tile1, MAP  *tile2);
Location getLocationByAngle(int x, int y, int angle);
int getTileIndexByAngle(int tileIndex, int angle);
MAP *getTileByAngle(MAP  *tile, int angle);
int getAngleByTile(MAP  *tile, MAP  *anotherTile);
bool isPodAt(MAP const *tile);
std::vector<int> getTransportPassengers(int transportVehicleId);
double getMaxBombardmentDamage(Triad triad, MAP const *tile);
bool isLethalBombardment(Triad triad, MAP const *tile);
double getVehicleRemainingBombardmentDamage(int vehicleId, MAP const *tile);
int getBasePopulationLimit(int baseId);
bool isWithinBaseRadius(int x1, int y1, int x2, int y2);
bool isWithinBaseRadius(MAP  *tile1, MAP  *tile2);
bool isFactionHasProject(int factionId, int facilityId);
Budget getBaseBudgetIntake(int baseId);
Budget getBaseBudgetIntake2(int baseId);
double getBasePopulationGrowth(int baseId);
double getBasePopulationGrowthIncrease(int baseId, double nutrientSurplusIncrease);
double getBasePopulationGrowthRate(int baseId);
int getBaseTurnsToPopulation(int baseId, int population);
bool isInfantryDefensiveUnit(int unitId);
bool isInfantryDefensiveVehicle(int vehicleId);
bool isInfantryDefensivePolice2xUnit(int unitId, int factionId);
bool isInfantryDefensivePolice2xVehicle(int vehicleId);
bool isBaseDefenderVehicle(int vehicleId);
bool isInterceptorUnit(int unitId);
bool isInterceptorVehicle(int vehicleId);
bool isDefenseCandidateUnit(int unitId);
bool isDefenseCandidateVehicle(int vehicleId);
int getUnitSupport(int unitId);
bool getVehicleSupport(int vehicleId);
bool isUnitRequiresSupport(int unitId);
bool isVehicleRequiresSupport(int vehicleId);
bool isFactionHasAbility(int faction, VehAbl abl);
int getFactionTechCount(int factionId);
bool isUnprotectedArtifact(int vehicleId);
double average(std::vector<double> v);
bool isBattleOgreUnit(int unitId);
bool isBattleOgreVehicle(int unitId);
int getUnitMoveRate(int factionId, int unitId);
int getUnitSpeed(int factionId, int unitId);
int getVehicleMaxMoves(int vehicleId);
int getVehicleRemainingMoves(int vehicleId);
int getVehicleSpeed(int vehicleId);
bool isTileAccessesWater(MAP *tile);
bool isBaseAccessesWater(int baseId);
bool isBaseCanBuildShip(int baseId);
bool isBaseCanBuildUnit(int baseId, int unitId);
bool isBaseCanBuildFacility(int baseId, FacilityId facilityId);
bool isBaseCanBuildItem(int baseId, int itemId);
bool isUnitZocRestricted(int unitId);
bool isVehicleZocRestricted(int vehicleId);
std::vector<int> getBaseFacilities(int baseId);
std::vector<int> getBaseProjects(int baseId);
ResourceYield getTileResourceYield(MAP* tile, int baseId);
Resource getBaseResourceIntake2(int baseId);
bool isLandRegion(MAP *tile, bool includePolar = false);
bool isSeaRegion(MAP *tile, bool includePolar = false);
bool isPolarRegion(MAP *tile);
int getBaseNextUnitSupport(int baseId, int unitId);
int getBaseMoraleModifier(int baseId, ExtendedTriad extendedTriad);
bool isFactionCanBuildAirOffense(int factionId);
bool isFactionCanBuildAirDefense(int factionId);
bool isFactionCanBuildMelee(int factionId, int type, int triad);
bool isRoughTerrain(MAP *tile);
bool isOpenTerrain(MAP *tile);
std::set<int> getBaseSeaRegions(int baseId);
int getClosestNotOwnedTileRange(int factionId, MAP *tile, int minRadius, int maxRadius);
int getClosestNotOwnedOrSeaTileRange(int factionId, MAP *tile, int minRadius, int maxRadius);
ExtendedTriad getAttackTriad(int attackUnitId, int defendUnitId);
bool isUnitObsolete(int unitId, int factionId);
bool isUnitAvailable(int unitId, int factionId);
bool isUnitPsiOffense(int unitId);
bool isUnitPsiDefense(int unitId);
CombatMode getCombatMode(EngagementMode engagementMode, int defenderUnitId);
bool isMutualCombat(EngagementMode engagementMode, int defenderUnitId);
bool isBombardment(EngagementMode engagementMode, int defenderUnitId);
double getVehicleStrenghtMultiplier(int vehicleId);
double getVehicleBombardmentStrenghtMultiplier(int vehicleId);
bool isMapValueEmpty(robin_hood::unordered_flat_map<int, double>  &map, int key);
int getBaseDoctorCount(int baseId);
int getBaseSpecialistPsych(int baseId);
bool isFriendlyBaseInRangeHasFacility(int factionId, int x, int y, int range, FacilityId facilityId);
int getSupportCost(int factionId);
bool isRangedAirUnit(int unitId);
bool isRangedAirVehicle(int vehicleId);
bool isReturningAirVehicle(int vehicleId);
bool isCopterVehicle(int vehicleId);
char * getAbilitiesString(int unitType);
int getBaseItemBuildTime(int baseId, int item, bool countAccumulatedMinerals = false);
bool isVehicleConvoying(int vehicleId);
bool isVehicleTerraforming(VEH *vehicle);
bool isVehicleTerraforming(int vehicleId);
double getValueSum(robin_hood::unordered_flat_map<int, double> weights);
bool isValidFactionId(int factionId);
bool isValidUnitId(int unitId);
bool isValidVehicleId(int vehicleId);
void applyTerraforming(MAP *tile, FormerItem action);
int getTileHQDistance(int factionId, int x, int y, int MAX_HQ_DISTANCE);
int getBaseHQDistance(int baseId, int MAX_HQ_DISTANCE);

