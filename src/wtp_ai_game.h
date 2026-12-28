#pragma once

#include <cfloat>
#include <vector>
#include <set>
#include <map>
#include <tuple>

#include "wtp_robin_hood.h"
#include "multikey_map.h"

#include "main.h"
#include "engine.h"
#include "wtp_aiTask.h"
#include "wtp_game.h"

constexpr int MAX_SAFE_LOCATION_SEARCH_RANGE = 6;

// estimated average land colony travel time
constexpr double AVERAGE_LAND_COLONY_TRAVEL_TIME = 10.0;

// strategic base value: income gain of the base itself and of each citizen
constexpr double BASE_VALUE_CONSTANT = 4.0;
constexpr double BASE_VALUE_CITIZEN = 3.0;
// project value multiplier comparing to mineral cost: a lost facility can be rebuilt, a lost project cannot
constexpr double PROJECT_VALUE_MULTIPLIER = 2.0;
// captured base value comparing to own base value
constexpr double BASE_CAPTURE_GAIN_COEFFICIENT = 0.75;

// base defense weight for remote vehicles
constexpr double BASE_DEFENSE_RANGE_AIR		= 10.0;
constexpr double BASE_DEFENSE_RANGE_SEA		=  5.0;
constexpr double BASE_DEFENSE_RANGE_LAND	=  3.0;

// cumulative normal distribution approximation
constexpr double CND_APPROXIMATION_SCALE = +2.30;

// minimal opponent relative health bonus to use in sufficiency computation
static constexpr double MIN_OPPONENT_RELATIVE_HEALTH_BONUS = 0.1;

// attackers with smaller expected number of vehicles are dropped at the end of defend location evaluation
constexpr double DEFEND_MIN_ATTACKER_COUNT = 0.01;
// efficiency range: enemy power destroyed per own power lost
// above the maximum the combattant is indestructible, below the minimum it is useless
// zero is not in the range: it means the engagement is impossible
constexpr double EFFICIENCY_MIN = 0.1;
constexpr double EFFICIENCY_MAX = 10.0;
// powers below this are zero
constexpr double EFFICIENCY_EPSILON = 1e-9;
double getEfficiency(double enemyPowerDestroyed, double ownPowerLost);

// forward declarations

struct TileInfo;

/*
Available vehicle move action.
*/
struct MoveAction
{
	MAP *destination;
	int remainingMovementPoints;
};
/*
Available vehicle attack action.
*/
struct AttackAction
{
	MAP *destination;
	MAP *target;
	double hastyCoefficient;
	// movement points left after reaching the destination
	int remainingMovementPoints = 0;
};

/// land-unload transfer
struct Transfer
{
	MAP *passengerStop = nullptr;
	MAP *transportStop = nullptr;
	
	Transfer() {}
	
	Transfer(MAP *_passengerStop, MAP *_transportStop)
	: passengerStop{_passengerStop}
	, transportStop{_transportStop}
	{}
	
	bool valid() const
	{
		return passengerStop != nullptr && transportStop != nullptr;
	}
	
};

struct PotentialAttack
{
	int vehiclePad0;
	double hastyCoefficient;
	EngagementMode engagementMode;
};

/*
Combat related properties of a tile that depend on the faction.
*/
struct TileFactionCombatProperties
{
	// defender sensor bonus state: bit 0 sensor, bit 1 GSP
	int sensorDefenseState = 0;
	// sensor offense range for the faction
	bool withinFriendlySensorRange = false;
	// friendly base within 2 tiles has defensive facility: land, sea, air, tachyon
	std::array<bool, 4> fieldFacilities {};
	// own bases with flechette defense in range
	int flechetteCount = 0;
	// friendly AAA vehicle in range
	bool aaaInRange = false;
};

/*
all unit-to-unit combat effects
*/
struct CombatEffectTable
{
private:
	
	// each to each unit combat effects, they are initial morale neutral: the initial morale is applied per vehicle
	// a tile is represented by the signature of its properties that influence combat: tiles with the same signature give the same combat effect
	// [attackerFactionId][attackerUnitId][defenderFactionId][defenderUnitId][engagementMode][attackerTileSignature][defenderTileSignature] = combatEffect
    MultiKeyMap<double, int, int, int, int, EngagementMode, long long, long long> combatEffects;

	// faction dependent tile properties, valid for one turn
	// [tileIndex * MaxPlayerNum + factionId]
	robin_hood::unordered_flat_map<int, TileFactionCombatProperties> tileFactionProperties;

	// statistics and verification
	MultiKeyMap<char, int, int, int, int, EngagementMode, MAP const *, MAP const *> tileKeyedEffects;
	long long lookupCount = 0;
	long long computeCount = 0;
	long long tileKeyedComputeCount = 0;
	long long verifyCount = 0;
	long long mismatchCount = 0;

	TileFactionCombatProperties getTileFactionProperties(MAP const *tile, int factionId);
	long long getAttackerTileSignature(MAP const *tile, int attackerFactionId, int defenderFactionId);
	long long getDefenderTileSignature(MAP const *tile, int attackerFactionId, int attackerUnitId, int defenderFactionId, EngagementMode engagementMode);

	static double computeUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile);
	
public:

	void clear();
	double getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile);
	double getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode);
	double getVehicleCombatEffect(int attackerVehicleId, int defenderVehicleId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile);
	double getVehicleCombatEffect(int attackerVehicleId, int defenderVehicleId, EngagementMode engagementMode);
	
};

struct Combattant
{
	int pad0;
	int factionId;
	int unitId;
	int key;
	bool melee;
	bool artillery;
	bool aircraftInFlight;
	bool needlejetInFlight;
	bool canAttackNeedlejetInFlight;
	bool canBombardAircraftInFlight;
	double strengthCoefficient;
	double health;
	double weight;
	double remainingHealth;
	
	Combattant(int factionId, int unitId, double weight, bool airbase);
	Combattant(int vehicleId, double weight, bool airbase);
	void initialize(robin_hood::unordered_flat_map<int, double>  &damageCoefficients);
	
};
struct CombattantEffect
{
	Combattant *attacker;
	Combattant *defender;
	double effect;
};

struct CombatData
{
private:
	
	MAP *tile = nullptr;
	bool airbase = false;
	bool playerAssaults = false;
	double targetGain = 0.0;
	
	std::vector<Combattant> assailants;
	std::vector<Combattant> protectors;
	
	robin_hood::unordered_flat_map<int, double> assailantGains;
	robin_hood::unordered_flat_map<int, double> protectorGains;
	
public:
	
	void initialize(MAP const *_tile, bool _playerAssaults, double _targetGain);
	
	double getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile);
	double getCombattantCombatEffect(Combattant  &attacker, Combattant  &defender, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile);
	
	Combattant &addAssailant(int vehicleId, double weight = 1.0);
	Combattant &addProtector(int vehicleId, double weight = 1.0);
	void removeLastAssailant();
	void removeLastProtector();
	
	double getAssailantWeightSum();
	double getProtectorWeightSum();
	double getAssailantHealthSum(bool range);
	double getProtectorHealthSum(bool range);
	double getAssailantRemainingHealthSum(bool range);
	double getProtectorRemainingHealthSum(bool range);
	
	// units and their remaining summary weights
	
	// [FactionUnitKey]
	robin_hood::unordered_flat_map<int, double> remainingAssailantUnitWeights;
	double remainingAssailantUnitWeightSum;
	// [FactionUnitKey]
	robin_hood::unordered_flat_map<int, double> remainingProtectorUnitWeights;
	double remainingProtectorUnitWeightSum;
	
	bool computed = false;
	bool sufficientAssault;
	bool sufficientProtect;
	
	double getAssaultSufficiency(bool artillery);
	double getProtectSufficiency(bool artillery);
	
	double getAssailantCombattantContribution(Combattant &combattant);
	double getProtectorCombattantContribution(Combattant &combattant);
	double getProtectorUnitContribution(int factionId, int unitId);
	double getAssailantContribution(int vehicleId);
	double getProtectorContribution(int vehicleId);
	
	bool isSufficientAssault();
	bool isSufficientProtect();
	
	void compute();
	void compute(robin_hood::unordered_flat_map<int, double> assailantVehicleDamageCoefficients, robin_hood::unordered_flat_map<int, double> protectorVehicleDamageCoefficients);
	static void resolveMutualCombat(CombattantEffect &combattantEffect);
	CombattantEffect getBestCombattantEffect(std::list<Combattant *> &attackers, std::list<Combattant *> &defenders, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile);

	static double getEnemyRelativeHealthBonus(std::vector<Combattant> opponentCombattants);
	
};

/*
Expected attacker vehicles of the same kind.
count is the expected number of such vehicles (presence weight); health and morale are per vehicle.
*/
struct DefendDataAttacker
{
	int factionId;
	int unitId;
	Triad triad;
	double count;
	double health;
	double morale;
	bool melee;
	bool artillery;
	bool bombardAir;

	// combined strength: morale and health scale the damage linearly
	double getPower() const { return count * morale * health; }
};
/*
Defender vehicle or hypothetical unit (vehicleId = -1).
*/
struct DefendDataDefender
{
	int vehicleId;
	int factionId;
	int unitId;
	Triad triad;
	double health;
	double morale;
	bool artillery;
	bool bombardAir;
	double minBombardmentHealth;
	// turns until the defender is at the location: zero for a defender already there
	double arrivalTime = 0.0;

	double getPower() const { return morale * health; }
};
struct DefendOutcome
{
	// all combat phases came to a natural end
	bool finished;
	bool attackerAlive;
	bool defenderAlive;
	// total attacker power destroyed by defenders
	double attackerPowerLost;
	// power the candidate defender lost (zero without a candidate)
	double candidatePowerLost;
};
/*
Threat evaluation for one defended location.
Attackers are expected hostile vehicles (count is a presence weight, 1.0 = one healthy vehicle next to the location).
Defenders are the vehicles assigned to the location: the plan, whether they stand there or travel.
Three views:
the plan counts the assigned defenders wherever they are (movement: whether to send another one),
the present defense counts the assigned defenders standing at the location (readiness),
the production counts the assigned defenders that arrive within PRODUCTION_ARRIVAL_TIME.
Two marks:
the threat is shaped, ai_base_threat_multiplier * N + ai_base_threat_margin * N^ai_base_threat_exponent of the expected attacker count N, and the marks are the ends of the tolerance band around it,
the low mark is the threat times (1 - ai_base_defense_band): a location above it is solid, nothing is done about its defense; the present defense, the hurry and the production are checked against it,
the high mark is the threat times (1 + ai_base_defense_band): a location below the low mark is filled up to it, and the defenders above it are free.
Combat flow: artillery duels, bombardment, melee.
*/
struct DefendData
{
	// a defender assigned to the location counts for the production when it arrives within this many turns
	static constexpr double PRODUCTION_ARRIVAL_TIME = 2.0;

	MAP const *tile = nullptr;
	double targetGain = 0.0;

	std::vector<DefendDataAttacker> attackers;
	std::vector<DefendDataDefender> defenders;
	robin_hood::unordered_flat_set<int> defenderVehicleIds;

	DefendData(MAP const* _tile, double _targetGain);

	void addAttackerUnit(int factionId, int unitId, double count, double health, double morale);
	void addAttackerVehicle(int vehicleId, double count);
	void addDefenderVehicle(int vehicleId, double arrivalTime = 0.0);
	void addDefenderUnit(int factionId, int unitId, double morale);
	bool isDefenderVehicleExist(int vehicleId);
	bool isSufficient();
	bool isSufficientWithin(double maxArrivalTime);
	bool isPresentSufficient();
	bool isProductionSufficient();
	double getPresentThreatMultiple();
	DefendDataDefender createVehicleDefender(int vehicleId) const;
	double getDefenseStrength(double maxArrivalTime = DBL_MAX);
	double getAttackerPower() const;
	double getVehicleEfficiency(int vehicleId);
	double getUnitEfficiency(int factionId, int unitId, double morale);
	double getVehicleGain(int vehicleId);
	double getUnitGain(int factionId, int unitId, double morale);

private:

	bool computed = false;
	bool sufficient = false;
	double attackerPowerLost = 0.0;
	bool presentComputed = false;
	bool presentSufficient = false;
	double presentAttackerPowerLost = 0.0;
	bool productionComputed = false;
	bool productionSufficient = false;
	double productionAttackerPowerLost = 0.0;
	std::map<std::tuple<int, int, double>, double> unitEfficiencies;

	DefendDataDefender createUnitDefender(int factionId, int unitId, double morale) const;
	void invalidate();
	bool isOutcomeSufficient(DefendOutcome const &outcome) const;
	void compute();
	void computePresent();
	void computeProduction();
	DefendOutcome simulate(DefendDataDefender const *candidate, int excludedVehicleId, double maxArrivalTime = DBL_MAX, double attackerScale = 1.0);

};

struct TileTransit
{
	int angle;
	TileInfo *tileInfo;
	std::array<int, MOVEMENT_TYPE_COUNT> hexCosts {};
	std::array<int, MOVEMENT_TYPE_COUNT> averageHexCosts {};
	// exact game rule: both tiles are in ZoC and the destination holds no friendly vehicle (directional)
	std::array<bool, MaxPlayerNum> zocs {};

	TileTransit() = default;
	TileTransit(int _angle, TileInfo *_tileInfo);

};

struct TileInfo
{
	int index;
	int x;
	int y;
	MAP *tile;
	
	// surface type (in boolean and numeric form)
	bool land;
	bool ocean;
	SurfaceType surfaceType;
	bool rough;
	bool fungus;
	std::set<int> adjacentSeaRegions;
	bool coast;

	// items
	int baseId = -1;
	bool base = false;
	bool bunker = false;
	bool airbase = false;
	bool port = false;
	// sensor coverage
	std::array<bool, MaxPlayerNum> sensorCoverages {};
	// player base range
	std::array<int, TRIAD_COUNT> baseRanges;
//	std::array<double, TRIAD_COUNT> baseDistances;

	// land vehicle is allowed here without transport
	bool landAllowed = false;
	
	// vehicles at tile
	
	std::vector<int> vehicleIds;
	std::vector<int> playerVehicleIds;
	// a needlejet of any faction that only units able to reach it can melee attack the tile: no base, airbase or carrier there
	bool needlejetInFlight = false;
	
	// adjacent tiles
	StaticVector<TileInfo*, ANGLE_COUNT> adjacentTileInfos;
	// range tiles
	StaticVector<TileInfo*, RANGE2_TILE_COUNT> range2CenterTileInfos;
	StaticVector<TileInfo*, RANGE2_TILE_COUNT> range2NoCenterTileInfos;


	// blocks
	std::array<bool, MaxPlayerNum> blocks;
	// tile transits
	StaticVector<TileTransit, ANGLE_COUNT> tileTransits;
	
	// danger zones
	// artifact or empty base can be captured
	bool unfriendlyDangerZone;
	// units can be attacked by hostiles
	bool hostileDangerZone;
	// units can be bombarded by hostiles
	bool artilleryDangerZone;
	// possible enemy attacks
	std::vector<PotentialAttack> potentialAttacks;
	
	// nearest bases
	std::array<IdIntValue, 3> nearestBaseRanges;
	
	// combat data
	double maxBombardmentDamage;
	std::array<double, MaxPlayerNum> sensorOffenseMultipliers;
	std::array<double, MaxPlayerNum> sensorDefenseMultipliers;
	std::array<double, ATTACK_TRIAD_COUNT> terrainDefenseMultipliers;
	double getOffenseMultiplier(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId);
	double getDefenseMultiplier(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, bool atTile);
	
};

struct BasePoliceData
{
	std::array<int, 2> policeTypePowers;
	std::array<double, 2> policeTypeGains;
	int allowedPolice;
	int requiredPower;
	std::vector<int> providedPowers;

	double getUnitPoliceGain(int unitId, int factionId) const;
	double getVehiclePoliceGain(int vehicleId) const;
	void addVehicle(int vehicleId);
	bool isSufficientForType(int policeTypeIndex) const;
	bool isSufficientForVehicle(int vehicleId) const;

};

struct BaseProbeData
{
	double safeTime = 0.0;
	double requiredEffect = 0.0;
	double providedEffect = 0.0;
	double providedEffectPresent = 0.0;
	
	void clear()
	{
		requiredEffect = 0.0;
		providedEffect = 0.0;
		providedEffectPresent = 0.0;
	}
	
	void reset()
	{
		providedEffect = 0.0;
		providedEffectPresent = 0.0;
	}
	
	void addVehicle(int  vehicleId, bool  present)
	{
		double vehicleEffect = getVehicleMoraleMultiplier(vehicleId);
		
		providedEffect += vehicleEffect;
		
		if (present)
		{
			providedEffectPresent += vehicleEffect;
		}
		
	}
	
	bool isSatisfied(bool  present) const
	{
		return (present ? providedEffectPresent : providedEffect) >= requiredEffect;
	}
	
	double getDemand(bool  present) const
	{
		double required = requiredEffect;
		double provided = (present ? providedEffectPresent : providedEffect);
		return ((required > 0.0 && provided < required) ? 1.0 - provided / required : 0.0);
	}
	
};

struct BaseInfo
{
	BASE snapshot;
	int id;
	MAP *tile;
	int factionId;
	bool port;
	int enemyAirbaseDistance;
	
	// strategic value: what keeping or losing the base is worth
	double value;
	
	// police data	
	BasePoliceData policeData;
	
	// combat data
	std::array<double, 5> moraleMultipliers;
	bool artillery;
	CombatData combatData;
	BaseProbeData probeData;
	
	// enemy base data
	
	// total gain received from capturing base
	// includes combat unit expenses (build, support)
	double captureGain;
	
	// protector unit weights
	// [factionId][unitId]
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, double>> protectorUnitWeights;
	
	// reset base
	
	void reset()
	{
		Profiling::start("- BaseInfo::reset");
        memcpy(&Bases[id], &snapshot, sizeof(BASE));
		Profiling::stop("- BaseInfo::reset");
	}
	
	// protector operations
	
	void addProtector(int vehicleId)
	{
		policeData.addVehicle(vehicleId);
		combatData.addProtector(vehicleId);
	}
	bool isSufficient()
	{
		return policeData.isSufficientForType(0) && combatData.isSufficientProtect();
	}
	bool isSufficientForPoliceType(int policeTypeIndex)
	{
		return policeData.isSufficientForType(policeTypeIndex) && combatData.isSufficientProtect();
	}

};

struct BunkerInfo
{
	MAP *tile;
	
	bool playerTerritory = false;
	
	// combat data
	CombatData combatData;
	
	// economical data
	double gain;
	
};

/// faction data for all factions
struct FactionInfo
{
	std::vector<int> baseIds;
	
	std::array<std::array<bool, 3>, 2> canBuildMelee;
	double offenseMultiplier;
	double defenseMultiplier;
	double fanaticBonusMultiplier;
	int maxConOffenseValue;
	int maxConDefenseValue;
	std::array<int, 3> fastestTriadChassisIds;
	double threatCoefficient;
	int enemyCount;
	int bestSeaTransportUnitId;
	int bestSeaTransportUnitSpeed;
	int bestSeaTransportUnitCapacity;
	
	// economical data
	
	double averageBaseValue;
	double stolenTechnologyGain;

	// terraforming data
	
	int airFormerCount;
	robin_hood::unordered_flat_map<int, int> seaClusterFormerCounts;
	robin_hood::unordered_flat_map<int, int> landTransportedClusterFormerCounts;
	
	// combat data
	
	int totalVendettaCount; // excluding aliens and player
	double productionPower;
	std::vector<int> availableUnitIds;
	std::vector<int> buildableUnitIds;
	std::vector<int> combatUnitIds;
	std::vector<int> combatVehicleIds;
	
	// diplomacy
	
    int32_t diplo_status[8];
	
};

struct OffenseEffect
{
	EngagementMode engagementMode;
	double effect;
};

struct EnemyStackInfo
{
private:
	
	static constexpr int BOMBARDMENT_ROUNDS = 5;
//	std::array<double, 2 * MaxProtoFactionNum * CombatMode_COUNT> offenseEffects;	// including location bonuses
//	std::array<double, 2 * MaxProtoFactionNum> defenseEffects;						// excluding location bonuses
//	std::vector<CombatEffect> unitEffects = std::vector<CombatEffect>(2 * MaxProtoFactionNum * CombatMode_COUNT);
//	std::array<double, 2 * MaxProtoFactionNum> effects;
	
public:
	
	MAP *tile = nullptr;
	
	std::vector<int> vehiclePad0s;
	std::vector<int> airVehiclePad0s;
	std::vector<int> artilleryVehiclePad0s;
	std::vector<int> nonArtilleryVehiclePad0s;
	
	int baseRange;
	bool tileBase;
	bool tileBaseOrBunker;
	bool tileAirbase;
	int tileBaseId;
	
	bool hostile = false;
	bool breakTreaty = false;
	bool alien = false;
	bool alienMelee = false;
	bool alienMindWorms = false;
	bool alienSporeLauncher = false;
	bool alienFungalTower = false;
	bool needlejetInFlight = false;
	bool artifact = false;
	int lowestSpeed = -1;
	bool artillery = false;
	bool bombardment = false;
	bool targetable = false;
	bool bombardmentDestructive = false;
	double averageUnitCost = 0.0;
	
	// combat data
	
	CombatData combatData;
	std::array<std::array<double, CombatMode_COUNT>, 2 * MaxProtoFactionNum> offenseEffects;	// including location bonuses
	double destructionGain;
	
	double requiredSuperiority;
	double desiredSuperiority;
	// sum of relative powers
	double weight;
	// max relative power that can be destroyed by bombardment
	double maxBombardmentEffect;
	
	void addVehicle(int vehicleId);
	bool isUnitCanMeleeAttackStack(int unitId, MAP *position = nullptr) const;
	bool isUnitCanArtilleryAttackStack(int unitId, MAP *position = nullptr) const;
	
	// unit effects
	
	void setUnitOffenseEffect(int unitId, CombatMode combatMode, double effect);
	double getUnitOffenseEffect(int unitId, CombatMode combatMode) const;
	double getVehicleOffenseEffect(int vehicleId, CombatMode combatMode) const;
	double getUnitBombardmentEffect(int unitId) const;
	double getVehicleBombardmentEffect(int vehicleId) const;
	double getUnitDirectEffect(int unitId) const;
	double getVehicleDirectEffect(int vehicleId) const;
	
	// attack variables
	
	std::vector<IdDoubleValue> bombardmentVechileTravelTimes;
	std::vector<IdDoubleValue> directVechileTravelTimes;
	double combinedBombardmentEffect;	// one turn relative destruction of nonArtillery part of the stack
	double combinedDirectEffect;		// one to one combat effect: either artillery duel or melee
	bool bombardmentSufficient;
	bool directSufficient;
	// time until attackers gather required superiority
	double coordinatorTravelTime;
	// extra weight that can be added by building or pulling in
	double extraWeight;
	// 
	double destructionRatio;
	bool requiredSuperioritySatisfied;
	
	void resetAttackParameters()
	{
		bombardmentVechileTravelTimes.clear();
		directVechileTravelTimes.clear();
		combinedBombardmentEffect = 0.0;
		combinedDirectEffect = 0.0;
		bombardmentSufficient = false;
		directSufficient = false;
		coordinatorTravelTime = 0.0;
		extraWeight = 0.0;
		destructionRatio = 0.0;
		requiredSuperioritySatisfied = false;
	}
	
	double getTotalBombardmentEffect() const;
	double getTotalBombardmentEffectRatio() const;
	double getRequiredEffect() const;
	double getDestructionRatio() const;
	bool isSufficient(bool desired) const;
	bool addAttacker(IdDoubleValue const &vehicleTravelTime);
	void computeAttackParameters();
	
};

/*
Attack target: an enemy location to destroy the defenders at and, if it is a base, to capture.
It joins an enemy stack and an enemy base: a field stack has no base, an empty base has no stack.
The destroy and the capture values are counted once per target and shared by the vehicles that take part.
The stack is looked up by the tile, so the target stays valid when the defenders are killed during the move:
a base left without defenders becomes a capture only target.
*/
struct AttackTarget
{
	MAP const *tile;
	// -1 for a field stack
	int baseId;
	// range from the nearest base of ours
	int baseRange;
	// an empty base an armed hostile vehicle can reach within a turn: it is not empty for a capturer coming later
	bool guarded = false;

	AttackTarget(MAP const *_tile, int _baseId, int _baseRange)
	: tile(_tile), baseId(_baseId), baseRange(_baseRange)
	{}

	// the defenders: nullptr if there are none
	EnemyStackInfo *getStack() const;
	bool isBase() const { return baseId >= 0; }
	// enemy vehicles plus the base: the unit of the target budget
	int getUnits() const;
	// available after the enemy stacks are evaluated
	double getDestroyGain() const;
	double getCaptureGain() const;
	// what the attackers share: the destroy gain plus the capture gain scaled by the attack priority of a base
	double getCombatValue() const;
	double getGain() const;
	// the defenders the attackers are to destroy
	double getRequiredDamage() const;
	// one more attacker to capture the base once its defenders are destroyed; 0 for a field stack and an empty base
	double getCaptureSlots() const;
	// the part of the base value one attacker gets: the attackers of all defenders and the capturer share it equally
	double getBaseShare() const;
	// the part of it bombardment may cover: bombardment does not destroy
	double getBombardmentDamage() const;
	// the unit can attack the defenders; false if there are none
	bool isUnitCanMeleeAttack(int unitId, MAP *position = nullptr) const;
	bool isUnitCanArtilleryAttack(int unitId, MAP *position = nullptr) const;
	// the unit can capture the base once there are no defenders
	bool isUnitCanCapture(int unitId) const;

};

struct TERRAFORMING_OPTION
{
	// recognizable name
	char const *name;
	// land or ocean
	bool ocean;
	// applies to rocky tile only
	bool rocky;
	// area effect
	bool areaEffect;
	// requires base yield computation
	bool yield;
	// main action that is required to be discovered
	FormerItem requiredAction;
	// list of actions
	std::set<FormerItem> actions;
};

// terraforming request assigned to formers
struct TerraformingRequest
{
	MAP *tile;
	TERRAFORMING_OPTION const *option;
	FormerItem action;
	double incomeGain;
	int terraformingTime;
	double formerGain;
	mutable bool assigned = false;

	TerraformingRequest(MAP *_tile, TERRAFORMING_OPTION const *_option, FormerItem _action, double _incomeGain);

	// // compare by formerGain descending
	// bool operator<(TerraformingRequest const & other) const;

};

struct ConvoyRequest
{
	MAP *tile;
	double gain;
};

// pod to be popped by a vehicle
struct PodRequest
{
	MAP const *tile;
	double gain;
	// the time the closest rival needs to get to the pod
	double rivalTravelTime;
};

// attack target whose value is not covered by the vehicles assigned to it
struct AttackRequest
{
	AttackTarget target;
	// the value left
	double gain;
};

struct Production
{
	robin_hood::unordered_flat_set<MAP *> unavailableBuildSites;
	
	std::vector<TerraformingRequest> terraformingRequests;
	std::vector<ConvoyRequest> convoyRequests;
	// pods not assigned to any vehicle
	std::vector<PodRequest> podRequests;
	
	// combat unit demands
	
	robin_hood::unordered_flat_map<int, double> basePoliceGains;
	robin_hood::unordered_flat_map<int, double> baseProtectionGains;
	// attack targets left not sufficiently attacked after the combat assignment
	std::vector<AttackRequest> attackRequests;
	
	void clear()
	{
		unavailableBuildSites.clear();
		basePoliceGains.clear();
		baseProtectionGains.clear();
		attackRequests.clear();
	}
	
};

struct UnloadRequest
{
	int vehiclePad0;
	MAP *destination;
	MAP *unboardLocation;
	
	UnloadRequest(int _vehicleId, MAP *_destination, MAP *_unboardLocation);
	int getVehicleId();
	
};
struct TransitRequest
{
	int vehiclePad0;
	MAP *origin;
	MAP *destination;
	// priority of the task the passenger is transited for
	double priority;
	// time for the passenger to reach the passenger stop: the request is made before the passenger gets there
	double readyTime;
	int seaTransportVehiclePad0 = -1;
	
	TransitRequest(int _vehicleId, MAP *_origin, MAP *_destination, double _priority, double _readyTime);
	int getVehicleId();
	void setSeaTransportVehicleId(int seaTransportVehicleId);
	int getSeaTransportVehicleId();
	bool isFulfilled();
	
};
struct TransportControl
{
	robin_hood::unordered_flat_map<int, std::vector<UnloadRequest>> unloadRequests;
	std::vector<TransitRequest> transitRequests;
	// passengers still on their way to the stop: they ask for no transport yet but they are demand for one
	std::vector<TransitRequest> upcomingRequests;
	
	void clear();
	void addUnloadRequest(int seaTransportVehicleId, int vehicleId, MAP *destination, MAP *unboardLocation);
	void removeVehicleRequests(int vehicleId);
	std::vector<UnloadRequest> getSeaTransportUnloadRequests(int seaTransportVehicleId);
	
};

struct Data
{
	// global variables
	
	double podGain;
	double newBaseGain;
	double psiVehicleRatio;

	// map data
	
	std::vector<TileInfo> tileInfos;
	robin_hood::unordered_flat_map<int, int> regionAreas;
	robin_hood::unordered_flat_set<int> enemyRegions;
	std::vector<MAP *> monoliths;
	std::vector<MAP *> pods;
	
	// pad_0 is the permanent vehicle identity: unique among live vehicles, set at creation, never changed by AI code
	// pad_0 to vehicleId mapping
	// [pad0] = vehicleId
	robin_hood::unordered_flat_map<int, int> pad0VehicleIds;
	// current vehicles
	// [pad0] = vehicle
	std::array<VEH, MaxVehModNum> savedVehicles;
	
	// bases, bunkers, defenseLocations
	
	std::array<BaseInfo, MaxBaseNum> baseInfos;
	void resetBase(int  baseId)
	{
		baseInfos.at(baseId).reset();
	}
	robin_hood::unordered_flat_map<MAP const *, BunkerInfo> bunkerInfos;
	robin_hood::unordered_flat_map<MAP const *, DefendData> defendLocations;

	// faction infos
	
	std::array<FactionInfo, MaxPlayerNum> factionInfos;
	double playerPsiOffenseProportion;
	double playerPsiDefenseProportion;
	double enemyPsiOffenseProportion;
	double enemyPsiDefenseProportion;
	
	// statistical data
	
	double averageCitizenMineralIntake;
	double averageCitizenEconomyIntake;
	double averageCitizenLabsIntake;
	double averageCitizenPsychIntake;
	double averageCitizenMineralIntake2;
	double averageCitizenEconomyIntake2;
	double averageCitizenLabsIntake2;
	double averageCitizenPsychIntake2;
	double averageCitizenResourceIncome;
	
	double averageWorkerNutrientIntake2;
	double averageWorkerMineralIntake2;
	double averageWorkerEnergyIntake2;
	double averageWorkerResourceIncome;
	
	// development parameters
	
	double developmentScale;
	
	// global combat values
	
	int maxConOffenseValue;
	int maxConDefenseValue;
	double avgConOffenseValue;
	double avgConDefenseValue;
	
	// transports assigned passengers and capacity
	// Engine has passenger -> transport relationship but for transport it is pretty difficult to find its passengers. Here is the cashed passengers.
	
	robin_hood::unordered_flat_map<int, std::vector<int>> allTransportPassengers;
	
	// player combat data
	
	// combat data
	
	std::array<double, MaxProtoNum> unitDestructionGains;
	std::vector<int> rivalFactionIds;
	std::vector<int> unfriendlyFactionIds;
	std::vector<int> hostileFactionIds;
	// each to each unit combat effects
	// [attackerFactionId][attackerUnitId][defenderFactionId][defenderUnitId][combatMode] = combatEffect
	CombatEffectTable combatEffectTable;
	
	// enemy stacks
	robin_hood::unordered_flat_map<MAP const*, EnemyStackInfo> enemyStacks;
	bool hasEnemyStack(MAP const* tile) const
	{
		return enemyStacks.find(tile) != enemyStacks.end();
	}
	bool isEnemyStackAt(MAP const* tile) const
	{
		return enemyStacks.find(tile) != enemyStacks.end();
	}
	EnemyStackInfo &getEnemyStackInfo(MAP const* tile)
	{
		return enemyStacks.at(tile);
	}
	
	// attack targets: enemy stacks and empty enemy bases limited by the budget, ordered by range from our bases
	std::vector<AttackTarget> attackTargets;

	// best units
	robin_hood::unordered_flat_map<int, double> unitWeightedEffects;
	std::vector<double> globalAverageUnitEffects = std::vector<double>(2 * MaxProtoFactionNum);
	
	// other global variables
	
	std::vector<int> baseIds;
	std::vector<int> vehicleIds;
	std::vector<int> combatVehicleIds;
	std::vector<int> scoutVehicleIds;
	std::vector<int> outsideCombatVehicleIds;
	std::vector<int> combatUnitIds;
	std::vector<int> colonyUnitIds;
	std::vector<int> formerUnitIds;
	std::vector<int> landColonyUnitIds;
	std::vector<int> seaColonyUnitIds;
	std::vector<int> airColonyUnitIds;
	std::vector<int> colonyVehicleIds;
	std::vector<int> formerVehicleIds;
	std::vector<int> airFormerVehicleIds;
	robin_hood::unordered_flat_set<int> unfriendlyEndangeredVehicleIds;
	robin_hood::unordered_flat_set<int> hostileEndangeredVehicleIds;
	robin_hood::unordered_flat_set<int> artilleryEndangeredVehicleIds;
	robin_hood::unordered_flat_map<int, std::vector<int>> landFormerVehicleIds;
	robin_hood::unordered_flat_map<int, std::vector<int>> seaFormerVehicleIds;
	// sea transports by clusters
	robin_hood::unordered_flat_map<int, std::vector<int>> seaTransportVehicleIds;
	robin_hood::unordered_flat_map<int, std::vector<int>> regionSurfaceCombatVehicleIds;
	robin_hood::unordered_flat_map<int, std::vector<int>> regionSurfaceScoutVehicleIds;
	int totalMineralIntake2;
	int maxMineralIntake2;
	int bestLandUnitId;
	int bestSeaUnitId;
	int bestAirUnitId;
	std::vector<int> landCombatUnitIds;
	std::vector<int> seaCombatUnitIds;
	std::vector<int> airCombatUnitIds;
	std::vector<int> landAndAirCombatUnitIds;
	std::vector<int> seaAndAirCombatUnitIds;
	TransportControl transportControl;
	robin_hood::unordered_flat_map<int, TaskHeap> tasks;
	// pad_0 of the vehicles that were given a task this turn, including the ones that completed it
	robin_hood::unordered_flat_set<int> taskedVehiclePad0s;
	// the final targets chosen this turn, by pad_0; they are stored in the vehicles once all are chosen: until then the vehicles keep those of the last turn
	robin_hood::unordered_flat_map<int, MAP const *> vehicleTargets;
	Production production;
	int netIncome;
	int grossIncome;
	
	// police 2x unit available
	
	bool police2xUnitAvailable;
	
	// reset all variables
	
	void clear();
	
	// access global data arrays

	TileInfo &getTileInfo(int tileIndex);
	TileInfo &getTileInfo(MAP const* tile);
	TileInfo &getBaseTileInfo(int baseId);
	TileInfo &getVehicleTileInfo(int vehicleId);
	bool isSea(MAP const* tile);
	bool isLand(MAP const* tile);
	bool isSeaUnitAllowed(MAP const* tile, int factionId);
	bool isLandUnitAllowed(MAP const* tile);

	BaseInfo &getBaseInfo(int baseId);
	BunkerInfo &getBunkerInfo(MAP const* tile);
	
	// utility methods
	
	
};

extern Data aiData;
extern int aiFactionId;
extern MFaction *aiMFaction;
extern Faction *aiFaction;
extern FactionInfo *aiFactionInfo;

bool isWarzone(MAP const *tile);

struct MutualLoss
{
	double own = 0.0;
	double foe = 0.0;
	
	void accumulate(MutualLoss &mutualLoss);
	
};

bool isVendettaStoppedWith(int enemyFactionId);
double getVehicleDestructionGain(int vehicleId);



void clearPlayerFactionReferences();
void setPlayerFactionReferences(int factionId);

void computeUnitDestructionGains();

int getVehicleIdByPad0(int pad0);
VEH *getVehicleByPad0(int pad0);
MAP *getClosestPod(int vehicleId);
int getFactionMaxConOffenseValue(int factionId);
int getFactionMaxConDefenseValue(int factionId);
std::array<int, 3> getFactionFastestTriadChassisIds(int factionId);
bool isWithinAlienArtilleryRange(int vehicleId);
bool isWtpEnabledFaction(int factionId);
bool compareIdIntValueAscending( IdIntValue &a,  IdIntValue &b);
bool compareMapIntValueAscending( MapIntValue &a,  MapIntValue &b);
bool compareIdIntValueDescending( IdIntValue &a,  IdIntValue &b);
bool compareIdDoubleValueAscending( IdDoubleValue &a,  IdDoubleValue &b);
bool compareIdDoubleValueDescending( IdDoubleValue &a,  IdDoubleValue &b);
bool isOffensiveUnit(int unitId, int factionId);
bool isOffensiveVehicle(int vehicleId);
double getExponentialCoefficient(double scale, double value);
// the discount of a value by the travel time of a vehicle to its target (the combat scale), shared by the movement and the production
double getCombatTravelTimeCoefficient(double travelTime);
// the discount of a base threat by the enemy travel time to the base
double getBaseThreatTravelTimeCoefficient(double travelTime);
double getBaseThreatApproachCoefficient(double approachTime);
// the discount of a defender value by its travel time to the location it protects, shared by the movement and the production
double getDefenseTravelTimeCoefficient(double travelTime);
// the chance that a trip of this length is carried through, applies to all trips
double getTravelRiskCoefficient(double travelTime);
// the race against the vehicles of other factions for the pods or for the base sites
std::vector<int> getRivalVehicleIds(bool baseSite);
double getRivalTravelTime(std::vector<int> const &rivalVehicleIds, MAP const *tile);
bool isRaceLost(double travelTime, double rivalTravelTime);
double getStatisticalBaseSize(double age);
double getBaseEstimatedSize(double currentSize, double currentAge, double futureAge);
double getBaseStatisticalWorkerCount(double age);
double getBaseStatisticalProportionalWorkerCountIncrease(double currentAge, double futureAge);
int getBaseProjectedSize(int baseId, int turns);
int getBaseGrowthTime(int baseId, int targetSize);
struct ResourceWeights
{
	double nutrient;
	double mineral;
	double energy;
};
ResourceWeights getResourceWeights();
ResourceWeights getTerraformingResourceWeights();
double getResourceScore(ResourceWeights const &weights, double nutrient, double mineral, double energy);
double getResourceScore(ResourceWeights const &weights, double mineral, double energy);
double getResourceScore(double nutrient, double mineral, double energy);
double getResourceScore(double mineral, double energy);
int getBaseFoundingTurn(int baseId);
int getBaseAge(int baseId);
double getBaseSizeGrowth(int baseId);
double getBonusDelayEffectCoefficient(double delay);
double getBuildTimeEffectCoefficient(double delay);
int getUnitGroup(int unitId, bool airbase);
double getHarmonicMean(std::vector<std::vector<double>> parameters);
std::vector<MoveAction> getMoveActions(MovementType movementType, MAP *origin, int initialMovementAllowance, bool regardObstacle, bool regardZoc);
std::vector<MoveAction> getVehicleMoveActions(int vehicleId, bool regardObstacle);
robin_hood::unordered_flat_map<MAP *, double> getPotentialMeleeAttackTargets(int vehicleId);
robin_hood::unordered_flat_map<MAP *, double> getPotentialArtilleryAttackTargets(int vehicleId);
std::vector<AttackAction> getMeleeAttackActions(int vehicleId, bool regardObstacle, bool requireEnemy, robin_hood::unordered_flat_set<MAP const *> const *targetFilter = nullptr);
std::vector<AttackAction> getArtilleryAttackActions(int vehicleId, bool regardObstacle, bool requireEnemy, robin_hood::unordered_flat_set<MAP const *> const *targetFilter = nullptr);
robin_hood::unordered_flat_map<int, double> getMeleeAttackLocations(int vehicleId);
robin_hood::unordered_flat_set<int> getArtilleryAttackLocations(int vehicleId);
void disbandOrversupportedVehicles(int factionId);
void disbandUnneededVehicles();
void disbandExcessEmptyTransports();
bool isUnitCanCaptureBase(int unitId, MAP *baseTile);
int getCombatUnitTrueCost(int unitId);
int getCombatVehicleTrueCost(int vehicleId);
double getGain(double bonus, double income, double incomeGrowth, double incomeGrowth2);
double getGainDelay(double gain, double delay);
double getGainTimeInterval(double gain, double beginTime, double endTime);
double getGainRepetion(double gain, double probability, double period);
double getGainBonus(double bonus);
double getGainIncome(double income);
double getGainIncomeGrowth(double incomeGrowth);
double getGainIncomeGrowth2(double incomeGrowth2);
double getBaseIncome(int baseId);
double getBaseIncome(int baseId, ResourceWeights const &weights);
double getBaseCitizenIncome(int baseId);
double getMeanBaseIncome(double age);
double getMeanBaseGain(double age);
double getNewBaseGain();
double getLandColonyGain();
double getBaseGain(int popSize, int nutrientCostFactor, Resource & baseIntake2);
double getBaseGain(int popSize, int nutrientCostFactor, Resource & baseIntake2, ResourceWeights const &weights);
double getBaseGain(int baseId, Resource baseIntake2);
double getBaseGain(int baseId, Resource baseIntake2, ResourceWeights const &weights);
double getBaseGain(int baseId);
double getBaseValue(int baseId);
double getBaseImprovementGain(int baseId, Resource const &oldBaseIntake2, Resource const &newBaseIntake2);
double getBaseImprovementGain(int baseId, Resource const &oldBaseIntake2, Resource const &newBaseIntake2, ResourceWeights const &weights);
COMBAT_TYPE getWeaponType(int vehicleId);
COMBAT_TYPE getArmorType(int vehicleId);
CombatStrength getMeleeAttackCombatStrength(int vehicleId);
bool isUnitCanMeleeAttack(int factionId, int unitId, MAP const *position, MAP const *target);
bool isVehicleCanMeleeAttack(int vehicleId, MAP const *position, MAP const *target);
bool isUnitCanArtilleryAttack(int unitId, MAP const *position);
bool isVehicleCanArtilleryAttack(int vehicleId, MAP const *position);
double getBaseExtraWorkerGain(int baseId);
MapDoubleValue getMeleeAttackPosition(int unitId, MAP const *origin, MAP const *target);
MapDoubleValue getMeleeAttackPosition(int vehicleId, MAP const *target);
MapDoubleValue getVehicleMeleeAttackPosition(int vehicleId, MAP const *target);
MapDoubleValue getVehicleArtilleryAttackPosition(int vehicleId, MAP const *target);
MapDoubleValue getArtilleryAttackPosition(int unitId, MAP const *origin, MAP const *target);
MapDoubleValue getArtilleryAttackPosition(int vehicleId, MAP const *target);
double getWinningProbability(double combatEffect);
double getWinningHealthRatio(double combatEffect);
double getSensorOffenseMultiplier(int factionId, MAP const *tile);
double getSensorDefenseMultiplier(int factionId, MAP const *tile);
int getBaseRequiredPolicePower(int baseId);
double getUnitDestructionGain(int unitId);
double getProportionalCoefficient(double minValue, double maxValue, double value);
void populateVehiclePad0Map();
double getCombatGain(int attackerVehicleId, int defenderVehicleId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile, double attackerHealth, double defenderHealth);
char const *getVehiclePad0LocationNameString(int vehicleId);
double getCNDProbability(double value);
double getWinProbability(double destroyedWeight1, double destroyedWeight2, double remainingWeight1);
double getMutualCombatGain(double attackerDestructionGain, double defenderDestructionGain, double combatEffect);
double getBombardmentGain(double defenderDestructionGain, double relativeBombardmentDamage);
double getAssignedTaskProtectDefendGain(int vehicleId);
void createFakeVehicle(int vehicleId, int factionId, int unitId);
int getOptimalPsychAllocation(int factionId);
int getOptimalLabsAllocation(int factionId);

