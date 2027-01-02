#pragma once

#include <map>
#include <set>
#include "wtp_robin_hood.h"

#include "main.h"
#include "engine.h"
#include "wtp_ai_game.h"

// the landmarks of every cluster: sea, land and land with transports, whatever the map size
constexpr int LANDMARK_COUNT = 8;
// the true travel time over the landmark one on average for land units with transports, by a simulation on real maps:
// their landmarks are shared by all landmasses and the seas between them; for the sea and for the land alone the error is a few percent
constexpr double TRANSPORTED_LANDMARK_COEFFICIENT = 1.25;
// persistent route data is rebuilt when nothing has triggered a rebuild for this many turns
// safety net for changes that are not tracked directly (roads, forests, fungus, borders)
constexpr double A_DISTANCE_TRESHOLD = 10.0;

const double RANGED_AIR_TRAVEL_TIME_COEFFICIENT = 1.5;

// impediment: what the unfriendly bases and units add to the travel time estimates, see populateImpedimentField
// standing obstacle (base, unit in a base or bunker, crawler, fungal tower):
// turns of a one tile per turn unit to pass its tile
static constexpr double IMPEDIMENT_STANDING_TURNS = 30.0;
// turns to move from one tile of its zone of control to another: the way around is a tile or two longer
// the price of the tile itself here makes the time of a walk jump by tens of turns as the walker moves
static constexpr double IMPEDIMENT_STANDING_ZOC_TURNS = 1.0;
// moves a land tile owned by a faction at war with the walking one adds to its cost:
// a walk into enemy land takes 1.3 to 2 times longer than the terrain alone tells
// the player faction takes the longer end for its own units and the shorter end for the units of the others
static constexpr double IMPEDIMENT_HOSTILE_LAND = 1.0;
static constexpr double IMPEDIMENT_APPROACH_HOSTILE_LAND = 0.5;
// turns a tile costs where one blocker closes the way, and the range a way around is looked for in
static constexpr double IMPEDIMENT_CUT_TURNS = 20.0;
static constexpr int IMPEDIMENT_CUT_RANGE = 5;
// a unit is taken to hold a passage narrow by the terrain alone with this weight:
// a stray one outside friendly territory, a defender in the territory of a faction at war with the player faction
static constexpr double IMPEDIMENT_CUT_RISK = 0.15;
static constexpr double IMPEDIMENT_HOSTILE_CUT_RISK = 1.0;
// screen cells: the land tiles within this range of a player faction base, each to the nearest base
static constexpr int IMPEDIMENT_SCREEN_RANGE = 3;

// A* refines the landmark time of a player faction unit below this many turns
// above it the landmark time stands: it reads a little short, and A* for the longer trips costs much of the turn time
static constexpr double A_TRAVEL_TIME_THRESHOLD = 5.0;
// the same for the other factions
static constexpr double A_APPROACH_TIME_THRESHOLD = 5.0;
// A* guesses the way left on land at this many road steps for a tile:
// the time found is never above this many times the best one, and the fewer the steps the wider the search
static constexpr double A_GUESS_ROAD_STEPS = 2.0;
// a land vehicle goes by sea within its landmass when walking takes this many times longer:
// the two times are estimates, a small difference between them means nothing
static constexpr double FERRY_ADVANTAGE = 1.5;

/// Route node for A* path search algorithm.
struct ANode
{
	MAP *previousTile;
	int movementCost;
	int f;
	
	ANode(MAP *_previousTile, int _movementCost, int _f)
	{
		this->previousTile = _previousTile;
		this->movementCost = _movementCost;
		this->f = _f;
	}
	
};

/// F value map element.
struct FValue
{
	int tileIndex;
	double f;
	
	FValue(int _tileIndex, double _f)
	: tileIndex(_tileIndex)
	, f(_f)
	{}
	
};

struct FValueComparator
{
	bool operator() (FValue  &o1, FValue  &o2)
	{
	   return o1.f > o2.f;
	}

};

struct SeaLandmarkTileInfo
{
	double movementCost = INF;
};
struct SeaLandmark
{
	int tileIndex;
	std::vector<SeaLandmarkTileInfo> tileInfos;
};
struct LandLandmarkTileInfo
{
	double travelTime = INF;
	double seaTransportWaitTime = 0.0;
	double seaMovementCost = 0.0;
	double landMovementCost = 0.0;
};
struct LandLandmark
{
	int tileIndex;
	std::vector<LandLandmarkTileInfo> tileInfos;
};

/**
Impediment field of the unfriendly bases and units, in movement points.
*/
struct ImpedimentField
{
	// [tileIndex] = movement points; a step takes the mean of its two ends
	std::vector<double> costs;
	// [tileIndex] = the tile is in the zone of control of a standing unfriendly unit
	std::vector<char> standingZocs;
	// movement points of a step from one such tile to another
	double standingZocCost = 0.0;
	// [tileIndex] = the player faction base whose screen cell holds the tile, -1: none; empty: the field has no screen cells
	std::vector<int> screenCells;
	// movement points of a step into or out of a screen cell: half the fee of passing the base
	double screenCellBorderCost = 0.0;

	double getStepCost(int tileIndex1, int tileIndex2) const
	{
		return
			0.5 * (costs[tileIndex1] + costs[tileIndex2])
			+ (standingZocs[tileIndex1] && standingZocs[tileIndex2] ? standingZocCost : 0.0)
			+ getScreenCellBorderCost(tileIndex1, tileIndex2)
		;
	}

	double getScreenCellBorderCost(int tileIndex1, int tileIndex2) const
	{
		if (screenCells.empty())
			return 0.0;

		int cell1 = screenCells[tileIndex1];
		int cell2 = screenCells[tileIndex2];

		if (cell1 == cell2)
			return 0.0;

		return static_cast<double>((cell1 != -1 ? 1 : 0) + (cell2 != -1 ? 1 : 0)) * screenCellBorderCost;

	}

};

/**
The transportation in one sea.
*/
struct SeaTransportInfo
{
	int size = 0;
	int transportCount = 0;
	int seatCount = 0;
	int shipyardCount = 0;
	// the passengers on board
	int aboardCount = 0;
	// our land vehicles around this sea but away from our main land: in the sea bases and on the other landmasses; for the player faction only
	// the main land is the landmass with most of our land vehicles
	int awayVehicleCount = 0;
	// the turns all the shipyards together need to build one transport, INF without shipyards; for the player faction only
	double transportCostTurns = INF;
};

/**
The map data the travel times of one faction are found from, as that faction sees the map.
The landmarks and A* read one of these and do not know whose it is.
*/
struct RouteMap
{
	// impediment field of the unfriendly bases and units
	ImpedimentField impediments;
	
	// airbases
	std::vector<MAP *> airbases;
	// airClusters
	// [chassisId][speed][tileIndex] = clusterIndex
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<int>>> airClusters;
	
	// the time until a transport can be at the tile; unfriendly units slow a transport down, they do not stop it
	// [tileIndex] = waitTime
	std::vector<double> seaTransportWaitTimes;
	// [clusterIndex]
	robin_hood::unordered_flat_map<int, SeaTransportInfo> seaTransportInfos;
	// the seas around every landmass; for the player faction only
	// [region]
	std::map<int, std::set<int>> landmassSeas;
	
	// the seas by the terrain; a friendly port is a part of its sea
	// [tileIndex] = clusterIndex
	std::vector<int> seaClusters;
	
	// the landmasses joined across the seas the faction's transports can get to
	// [tileIndex] = clusterIndex
	std::vector<int> landTransportedClusters;
	
	// seaLandmarks
	// [movementTypeIndex][landmarkIndex]
	std::array<std::vector<SeaLandmark>, SEA_MOVEMENT_TYPE_COUNT> seaLandmarks;
	
	// landLandmarks
	// [basic movementTypeIndex][landmarkIndex]
	std::array<std::vector<LandLandmark>, BASIC_LAND_MOVEMENT_TYPE_COUNT> landLandmarks;
	
};

/**
Other faction movement data: how soon its units can be at our places, as that faction sees the map this turn.
*/
struct OtherFactionMovementInfo
{
	RouteMap routeMap;
	
};

/**
Player faction movement data: where to send our vehicles and what to build.
*/
struct PlayerFactionMovementInfo
{
	RouteMap routeMap;
	
	// the count of the seas and their areas
	std::map<int, int> seaClusterAreas;
	int seaClusterCount;
	
	// the landmasses by the terrain
	// [tileIndex] = clusterIndex
	std::vector<int> landClusters;
	std::map<int, int> landClusterAreas;
	int landClusterCount;
	
	// the landmarks over the land alone: the time of walking, with no transport
	// [basic movementTypeIndex][landmarkIndex]
	std::array<std::vector<LandLandmark>, BASIC_LAND_MOVEMENT_TYPE_COUNT> landOnlyLandmarks;
	
	// transfers to connected sea transport cluster
	// [landClusterIndex][seaClusterIndex][transferIndex] = transfer
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<Transfer>>> transfers;
	robin_hood::unordered_flat_map<MAP *, std::vector<Transfer>> oceanBaseTransfers;
	
	// connected clusters
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>> connectedClusters;
	// firstConnectedClusters
	// [initial][terminal] = first connection
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>>> firstConnectedClusters;
	
	// sea clusters with other faction presense
	// [tileIndex] = false/true
	std::vector<bool> sharedSeas;
	
};

void populateRouteData();
void precomputeRouteData();

// ==================================================
// faction movement data
// ==================================================

void populatePlayerFactionImpediments();
void populateOtherFactionImpediments(int factionId);
void populateAirbases(int factionId);
MAP *getNearestAirbase(int factionId, MAP const *tile);
void populateUnitAirClusters(int factionId, int chassisId, int unitSpeed);
void populateSeaTransportWaitTimes(int factionId);
SeaTransportInfo getSeaTransportInfo(int seaCluster);
double getVehicleSeaCrossingCoefficient(int vehicleId, MAP const *destination);
double getUnitSeaCrossingCoefficient(int unitId, MAP const *origin, MAP const *destination);
bool isSeaOpenForVehicle(int vehicleId, MAP const *destination);
bool isUnitSeaGoalTooFar(int unitId, MAP const *origin, MAP const *destination, double travelTime);
bool isVehicleSeaGoalTooFar(int vehicleId, MAP const *destination, double travelTime);
double getPassengerClassWeight(int unitId);
void populateSeaClusters(int factionId);
void populateLandTransportedClusters(int factionId);
void populateSeaLandmarks(int factionId);
void populateLandLandmarks(int factionId);

void populateSeaClusterAreas();
void populateLandClusters();
void populateLandOnlyLandmarks();
void populateTransfers(int factionId);

void populateSharedSeas();

// ==================================================
// Travel time
// ==================================================

/*
All travel times are in turns and are found in one way (getRouteTravelTime), for the player faction
and for the other ones, each over its own map data.
Unfriendly units never close a way: they price it. INF: there is no way by the terrain, the transports or the airbases.
A surface unit going to a base or a unit unfriendly to it comes next to it, where it can attack from.
ApproachTime takes the nominal speed of the unit, TravelTime the given one (a damaged vehicle is slower).
*/

double getVehicleApproachTime(int vehicleId, MAP const *dst);
double getVehicleApproachTime(int vehicleId, MAP const *org, MAP const *dst);
double getUnitApproachTime(int factionId, int unitId, MAP const* org, MAP const* dst);

double getUnitTravelTime(int factionId, int unitId, int unitSpeed, MAP const* org, MAP const* dst);
double getVehicleTravelTime(int vehicleId, MAP const *org, MAP const *dst);
double getVehicleTravelTime(int vehicleId, MAP const* dst);

// the time of walking alone, for the land units of the player faction; INF also when it is longer than maxTime
double getUnitLandTravelTime(int unitId, int unitSpeed, MAP const* org, MAP const* dst, double maxTime);
double getVehicleLandTravelTime(int vehicleId, MAP const* dst, double maxTime);

//double getUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination);
//double getUnitATravelTime(int unitId, MAP *org, MAP *dst, bool attackDestination);
//double getSeaUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination);
//double getLandUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination);
//
//double getVehicleATravelTime(int vehicleId, MAP *org, MAP *dst);
//double getVehicleATravelTime(int vehicleId, MAP *dst);

// ============================================================
// Reachability
// ============================================================

bool isUnitDestinationReachable(int unitId, MAP const* org, MAP const* dst);
bool isVehicleDestinationReachable(int vehicleId, MAP const* org, MAP const* dst);
bool isVehicleDestinationReachable(int vehicleId, MAP const* dst);

// ==================================================
// Helper functions
// ==================================================

double getRouteVectorDistance(MAP const* tile1, MAP const* tile2);
MovementType getUnitBasicMovementType(int factionId, int unitId);
MovementType getUnitMovementType(int factionId, int unitId);
MovementType getVehicleBasicMovementType(int vehicleId);
MovementType getVehicleMovementType(int vehicleId);

int getAirCluster(int chassisId, int unitSpeed, MAP const* tile);
int getUnitAirCluster(int unitId, MAP const *tile);
int getVehicleAirCluster(int vehicleId);
bool isSameAirCluster(int chassisId, int unitSpeed, MAP const* tile1, MAP const* tile2);
bool isVehicleSameAirCluster(int vehicleId, MAP const *dst);
bool isMeleeAttackableFromAirCluster(int chassisId, int speed, MAP const* org, MAP const* target);
bool isVehicleMeleeAttackableFromAirCluster(int vehicleId, MAP const *target);
int getSeaCluster(MAP const* tile);
int getVehicleSeaCluster(int vehicleId);
int getBaseSeaCluster(MAP const *baseTile);
bool isSameSeaCluster(int tile1SeaCluster, MAP const *tile2);
bool isSameSeaCluster(MAP const* tile1, MAP const* tile2);
bool isVehicleSameSeaCluster(int vehicleId, MAP const *dst);
bool isMeleeAttackableFromSeaCluster(MAP const* org, MAP const* trg);
bool isVehicleMeleeAttackableFromSeaCluster(int vehicleId, MAP const* trg);
bool isArtilleryAttackableFromSeaCluster(MAP const* origin, MAP const* target);
bool isVehicleArtilleryAttackableFromSeaCluster(int vehicleId, MAP const* trg);
int getLandCluster(MAP const* tile);
int getVehicleLandCluster(int vehicleId);
bool isSameLandCluster(MAP const *tile1, MAP const *tile2);
bool isVehicleSameLandCluster(int vehicleId, MAP const *dst);
bool isMeleeAttackableFromLandCluster(MAP const* org, MAP const* trg);
bool isVehicleMeleeAttackableFromLandCluster(int vehicleId, MAP const* trg);
bool isArtilleryAttackableFromLandCluster(MAP const* origin, MAP const* target);
bool isVehicleArtilleryAttackableFromLandCluster(int vehicleId, MAP const* trg);
int getLandTransportedCluster(MAP const* tile);
int getVehicleLandTransportedCluster(int vehicleId);
bool isSameLandTransportedCluster(MAP const* tile1, MAP const* tile2);
bool isVehicleSameLandTransportedCluster(int vehicleId, MAP const *dst);
bool isMeleeAttackableFromLandTransportedCluster(MAP const* org, MAP const* trg);
bool isVehicleMeleeAttackableFromLandTransportedCluster(int vehicleId, MAP const* trg);
bool isArtilleryAttackableFromLandTransportedCluster(MAP const* origin, MAP const* target);
bool isVehicleArtilleryAttackableFromLandTransportedCluster(int vehicleId, MAP const* trg);

std::vector<Transfer> &getTransfers(int landCluster, int seaCluster);
std::vector<Transfer> &getOceanBaseTransfers(MAP  *baseTile);
robin_hood::unordered_flat_set<int> &getConnectedClusters(int cluster);
robin_hood::unordered_flat_set<int> &getConnectedSeaClusters(MAP  *landTile);
robin_hood::unordered_flat_set<int> &getConnectedLandClusters(MAP  *seaTile);
robin_hood::unordered_flat_set<int> &getFirstConnectedClusters(int orgCluster, int dstCluster);
robin_hood::unordered_flat_set<int> &getFirstConnectedClusters(MAP  *org, MAP  *dst);

int getEnemyAirCluster(int factionId, int chassisId, int speed, MAP const *tile);
bool isSameEnemyAirCluster(int factionId, int chassisId, int speed, MAP const *tile1, MAP const *tile2);
bool isSameEnemyAirCluster(int vehicleId, MAP const *tile2);
int getEnemySeaCluster(int factionId, MAP const *tile);
bool isSameEnemySeaCluster(int factionId, MAP const *tile1, MAP const *tile2);
bool isSameEnemySeaCluster(int vehicleId, MAP const *tile2);
int getEnemyLandTransportedCluster(int factionId, MAP const *tile);
bool isSameEnemyLandTransportedCluster(int factionId, MAP const *tile1, MAP const *tile2);
bool isSameEnemyLandTransportedCluster(int vehicleId, MAP const *tile2);
int getCluster(MAP const* tile);
int getVehicleCluster(int vehicleId);

bool isConnected(int cluster1, int cluster2);
bool isSharedSea(MAP const* tile);

int getSeaClusterArea(int seaCluster);

