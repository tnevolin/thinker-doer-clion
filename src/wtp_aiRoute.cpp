
#include "wtp_aiRoute.h"

#include <exception>
#include <vector>
#include <set>
#include <queue>
#include <unordered_map>
#include "wtp_robin_hood.h"

// ways to find a travel time, used through getRuleTravelTime only
static double getGravshipTravelTime(int vechicleSpeed, MAP const* org, MAP const* dst);
static double getRangedAirTravelTime(int factionId, int chassisId, int unitSpeed, MAP const* org, MAP const* dst);
static double getSeaLApproachTime(int factionId, MovementType movementType, int unitSpeed, MAP const* org, std::vector<MAP const *> const &dsts);
static double getLandLApproachTime(int factionId, std::vector<int> const &clusters, std::array<std::vector<LandLandmark>, BASIC_LAND_MOVEMENT_TYPE_COUNT> &landLandmarks, MovementType movementType, int unitSpeed, MAP const* org, std::vector<MAP const *> const &dsts);
static void populateScreenCells();

// travel time cache: the final answer of getRouteTravelTime (landmark estimate and A* refinement together)
// The time depends on the unit speed and, for air units, on the chassis formula.
// [factionId][movementType][chassisId][speed][org][dst]
robin_hood::unordered_flat_map<long long, double> cachedUnitTravelTimes;
constexpr long long TRAVEL_TIME_CACHE_CHASSIS_RANGE = 16;
constexpr long long TRAVEL_TIME_CACHE_SPEED_RANGE = 64;
long long getUnitTravelTimeCacheKey(int factionId, MovementType movementType, int chassisId, int unitSpeed, MAP const* org, MAP const* dst)
{
	long long tileCount = *MapAreaTiles;
	long long orgIndex = org - *MapTiles;
	long long dstIndex = dst - *MapTiles;
	long long key = factionId;
	key = key * static_cast<long long>(MOVEMENT_TYPE_COUNT) + movementType;
	key = key * TRAVEL_TIME_CACHE_CHASSIS_RANGE + chassisId;
	key = key * TRAVEL_TIME_CACHE_SPEED_RANGE + std::min(unitSpeed, static_cast<int>(TRAVEL_TIME_CACHE_SPEED_RANGE) - 1);
	key = key * tileCount + orgIndex;
	key = key * tileCount + dstIndex;
	return key;
}

// other factions movement infos, by faction id; the one of the player faction is not used
std::array<OtherFactionMovementInfo, MaxPlayerNum> otherFactionMovementInfos;
// player faction movement info
PlayerFactionMovementInfo aiFactionMovementInfo;

// the map data of the faction: the storage differs for the player faction and for the other ones
static RouteMap &getRouteMap(int factionId)
{
	return factionId == aiFactionId ? aiFactionMovementInfo.routeMap : otherFactionMovementInfos.at(factionId).routeMap;
}

/**
Processing tiles marker array.
Tile value represent iteration level.
This way it is easy to distinguish inner, border, and new border tiles.
*/
std::vector<int> innerTiles;
std::vector<int> borderTiles;
std::vector<int> newBorderTiles;

//// ==================================================
//// A* cached travel times
//// ==================================================
//
//// [movementType][speed][originIndex][dstIndex]
//robin_hood::unordered_flat_map <long long, double> cachedATravelTimes;
//
// ==================================================
// Main operations
// ==================================================

void populateRouteData()
{
	Profiling::start("populateRouteData", "populateAIData");
	
	Profiling::start("cachedUnitTravelTimes.clear()", "populateRouteData");
	cachedUnitTravelTimes.clear();
	Profiling::stop("cachedUnitTravelTimes.clear()");
	
	// air clusters are computed on demand from the current airbases
	
	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		getRouteMap(factionId).airClusters.clear();
	}
	
	precomputeRouteData();
	
	Profiling::stop("populateRouteData");
	
}

/*
Fills the map data of the faction from its impediment field, which is populated before.
*/
static void populateRouteMap(int factionId)
{
	populateAirbases(factionId);
	populateSeaClusters(factionId);
	populateSeaTransportWaitTimes(factionId);
	populateLandTransportedClusters(factionId);
	populateSeaLandmarks(factionId);
	populateLandLandmarks(factionId);
}

void precomputeRouteData()
{
	Profiling::start("precomputeRouteData", "populateRouteData");
	
	debug("precomputeRouteData - %s\n", MFactions[aiFactionId].noun_faction);

	populateScreenCells();

	// other factions data

	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		if (factionId == aiFactionId)
			continue;
		
		populateOtherFactionImpediments(factionId);
		populateRouteMap(factionId);
		
	}
	
	// player faction data
	
	populatePlayerFactionImpediments();
	populateRouteMap(aiFactionId);
	
	populateSeaClusterAreas();
	populateLandClusters();
	populateLandOnlyLandmarks();
	populateTransfers(aiFactionId);
	
	populateSharedSeas();
	
	Profiling::stop("precomputeRouteData");
}

// [tileIndex] = the player faction base whose screen cell holds the tile, -1: none
static std::vector<int> screenCells;

/*
The base of the two at the same range from the tile that takes it: the parity of the tile and the two bases picks one,
so the cells share a tie line by turns and the choice is the same on every run.
*/
static int getScreenCellTieBase(int tileIndex, int baseId1, int baseId2)
{
	return (tileIndex + baseId1 + baseId2) % 2 == 0 ? std::min(baseId1, baseId2) : std::max(baseId1, baseId2);
}

/*
The screen cells of the player faction bases: each land tile within IMPEDIMENT_SCREEN_RANGE of a base goes to the nearest one.
An enemy walks into a cell freely, it takes the base down or slips by it to get out on the other side:
crossing a cell border costs half the fee of passing the base, so going through a cell costs the whole fee,
and a way to the base itself pays the half on the way in only.
*/
static void populateScreenCells()
{
	Profiling::start("populateScreenCells", "precomputeRouteData");

	screenCells.assign(*MapAreaTiles, -1);
	std::vector<int> screenCellRanges(*MapAreaTiles, INT_MAX);

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		if (Bases[baseId].faction_id != aiFactionId)
			continue;

		MAP *baseTile = getBaseMapTile(baseId);

		for (MAP *tile : getRangeTiles(baseTile, IMPEDIMENT_SCREEN_RANGE, true))
		{
			if (is_ocean(tile))
				continue;

			int tileIndex = tile - *MapTiles;
			int range = getRange(baseTile, tile);

			if (range < screenCellRanges[tileIndex])
			{
				screenCells[tileIndex] = baseId;
				screenCellRanges[tileIndex] = range;
			}
			else if (range == screenCellRanges[tileIndex])
			{
				screenCells[tileIndex] = getScreenCellTieBase(tileIndex, screenCells[tileIndex], baseId);
			}

		}

	}

	Profiling::stop("populateScreenCells");

}

// the distance in tiles at which the fee of passing a screen cell gives exactly the pass chance
// measured: with it the screened locations together keep the pass chance of the threat they would have without screening
static constexpr double SCREEN_REFERENCE_DISTANCE = 9.0;

/*
The fee of passing a screen cell in movement points: it turns ai_base_threat_screen_pass_chance into added travel time.
The threat to a location falls as the travel time to the minus power: the approach power plus the attraction power.
A fixed fee cuts a near threat more than a far one, so it gives the chance exactly at SCREEN_REFERENCE_DISTANCE only.
The movement points are those of a one tile per turn unit. A faster unit pays fewer turns, but its travel time is shorter as well.
*/
static double getScreenCellPassCost()
{
	double threatPower = conf.ai_base_threat_approach_power + conf.ai_base_threat_attraction_power;
	
	if (threatPower <= 0.0)
		return 0.0;
	
	return SCREEN_REFERENCE_DISTANCE * (pow(conf.ai_base_threat_screen_pass_chance, -1.0 / threatPower) - 1.0) * static_cast<double>(Rules->move_rate_roads);
	
}

// scratch of getImpedimentCutShare, by tile; a value is current when its stamp equals impedimentCutStamp
static int impedimentCutStamp;
static std::vector<int> impedimentCutAreaStamps;
static std::vector<int> impedimentCutBlockerZocStamps;
static std::array<std::vector<int>, 2> impedimentCutVisitStamps;
static std::array<std::vector<int>, 2> impedimentCutLabels;
static std::vector<int> impedimentCutQueue;

/*
The share of the ways past the tile that one more unit standing on it closes.
A way goes between two opposite tiles two steps from the tile, within IMPEDIMENT_CUT_RANGE of it,
over the tiles of the same realm free of standing obstacles, never from one zone of control tile to another.
On land the unit brings its zone of control.
*/
static double getImpedimentCutShare(ImpedimentField const &field, std::vector<char> const &standingBlocks, TileInfo &centerTileInfo)
{
	// a half of the tiles two steps away; the other half are the opposite ones
	static constexpr int RING_OFFSETS[8][2] = {{4,0},{3,1},{2,2},{1,3},{0,4},{-1,3},{-2,2},{-3,1}};
	
	bool const land = centerTileInfo.land;
	int const centerTileIndex = centerTileInfo.index;
	
	auto isOpen = [&](TileInfo const &tileInfo) { return tileInfo.land == land && !standingBlocks[tileInfo.index]; };
	
	// the tiles two steps away, -1 if not open; [i] and [i + 8] are opposite
	
	std::array<int, 16> ringTileIndexes;
	bool clearRing = true;
	for (int i = 0; i < 16; i++)
	{
		int sign = i < 8 ? +1 : -1;
		int x = wrap(centerTileInfo.x + sign * RING_OFFSETS[i % 8][0]);
		int y = centerTileInfo.y + sign * RING_OFFSETS[i % 8][1];
		
		ringTileIndexes[i] = -1;
		if (isOnMap(x, y))
		{
			int tileIndex = getMapTileIndex(x, y);
			if (isOpen(aiData.tileInfos[tileIndex]))
			{
				ringTileIndexes[i] = tileIndex;
			}
		}
		
		if (ringTileIndexes[i] == -1 || field.standingZocs[ringTileIndexes[i]])
		{
			clearRing = false;
		}
		
	}
	
	// nothing is closed when a way goes around: on land along the clear ring two steps away, at sea along the adjacent tiles
	
	if (land)
	{
		if (clearRing)
			return 0.0;
	}
	else
	{
		bool clearAdjacent = centerTileInfo.adjacentTileInfos.size() == ANGLE_COUNT;
		for (TileInfo *adjacentTileInfo : centerTileInfo.adjacentTileInfos)
		{
			if (!isOpen(*adjacentTileInfo))
			{
				clearAdjacent = false;
				break;
			}
		}
		
		if (clearAdjacent)
			return 0.0;
		
	}
	
	// the area and the zone of control of the unit
	
	int const stamp = ++impedimentCutStamp;
	
	for (MAP *tile : getRangeTiles(centerTileInfo.tile, IMPEDIMENT_CUT_RANGE, true))
	{
		int tileIndex = tile - *MapTiles;
		if (isOpen(aiData.tileInfos[tileIndex]))
		{
			impedimentCutAreaStamps[tileIndex] = stamp;
		}
	}
	
	if (land)
	{
		for (TileInfo *adjacentTileInfo : centerTileInfo.adjacentTileInfos)
		{
			if (adjacentTileInfo->land && !adjacentTileInfo->base)
			{
				impedimentCutBlockerZocStamps[adjacentTileInfo->index] = stamp;
			}
		}
	}
	
	// connected parts of the area as the ring tiles see them: [0] without the unit, [1] with it
	
	for (int blocked = 0; blocked < 2; blocked++)
	{
		std::vector<int> &visitStamps = impedimentCutVisitStamps[blocked];
		std::vector<int> &labels = impedimentCutLabels[blocked];
		
		auto isZoc = [&](int tileIndex) { return field.standingZocs[tileIndex] || (blocked == 1 && impedimentCutBlockerZocStamps[tileIndex] == stamp); };
		
		for (int i = 0; i < 16; i++)
		{
			int ringTileIndex = ringTileIndexes[i];
			
			if (ringTileIndex == -1 || visitStamps[ringTileIndex] == stamp)
				continue;
			
			visitStamps[ringTileIndex] = stamp;
			labels[ringTileIndex] = i;
			impedimentCutQueue.clear();
			impedimentCutQueue.push_back(ringTileIndex);
			
			for (size_t queueIndex = 0; queueIndex < impedimentCutQueue.size(); queueIndex++)
			{
				int currentTileIndex = impedimentCutQueue[queueIndex];
				bool currentZoc = isZoc(currentTileIndex);
				
				for (TileInfo *adjacentTileInfo : aiData.tileInfos[currentTileIndex].adjacentTileInfos)
				{
					int adjacentTileIndex = adjacentTileInfo->index;
					
					if (impedimentCutAreaStamps[adjacentTileIndex] != stamp || visitStamps[adjacentTileIndex] == stamp)
						continue;
					
					if (blocked == 1 && adjacentTileIndex == centerTileIndex)
						continue;
					
					if (currentZoc && isZoc(adjacentTileIndex))
						continue;
					
					visitStamps[adjacentTileIndex] = stamp;
					labels[adjacentTileIndex] = i;
					impedimentCutQueue.push_back(adjacentTileIndex);
					
				}
				
			}
			
		}
		
	}
	
	// the ways the unit closes, of those open without it
	
	int openCount = 0;
	int closedCount = 0;
	for (int i = 0; i < 8; i++)
	{
		int tileIndex1 = ringTileIndexes[i];
		int tileIndex2 = ringTileIndexes[i + 8];
		
		if (tileIndex1 == -1 || tileIndex2 == -1)
			continue;
		
		if (impedimentCutLabels[0][tileIndex1] != impedimentCutLabels[0][tileIndex2])
			continue;
		
		openCount++;
		
		if (impedimentCutLabels[1][tileIndex1] != impedimentCutLabels[1][tileIndex2])
		{
			closedCount++;
		}
		
	}
	
	return openCount == 0 ? 0.0 : static_cast<double>(closedCount) / static_cast<double>(openCount);
	
}

/**
Computes how much the unfriendly bases and units slow the faction vehicles down, as a field of movement points.

Standing obstacles are taken as they are: a base, a unit in a base or bunker, a crawler, a fungal tower.
The tile of one costs IMPEDIMENT_STANDING_TURNS to pass, a step from one tile of its zone of control to another
costs IMPEDIMENT_STANDING_ZOC_TURNS. A base alone has no zone of control.

A land tile owned by a faction at war with this one costs more: the enemy units there hold up a walk.
The moving units themselves are not priced: a price by their positions changes the time of a trip from turn to turn
and reads several times too long against real walks.

playerView: the field of the player faction, which plans its ways for several turns:
a tile where the terrain alone lets one unit close the way costs a share of IMPEDIMENT_CUT_TURNS outside friendly territory:
a strait or a neck of land is priced also when no unit is near it. The share is IMPEDIMENT_CUT_RISK,
and IMPEDIMENT_HOSTILE_CUT_RISK in the territory of a faction at war with the player faction.
The field of another faction tells how soon its units get to the player faction's places this turn:
the bases and units of the player faction are what it comes for, they do not block its way.
The player faction bases screen what lies behind them instead: going through a screen cell costs the fee of passing its base
(see populateScreenCells), and getRouteTravelTime takes back the half paid on the way into the cell of the destination.
*/
static void populateImpedimentField(int factionId, bool playerView)
{
	Profiling::start("populateImpediments", "precomputeRouteData");
	
	debug("populateImpediments aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	size_t const tileCount = *MapAreaTiles;
	double const moveCost = static_cast<double>(Rules->move_rate_roads);
	
	ImpedimentField &field = getRouteMap(factionId).impediments;
	field.costs.assign(tileCount, 0.0);
	field.standingZocs.assign(tileCount, 0);
	field.standingZocCost = IMPEDIMENT_STANDING_ZOC_TURNS * moveCost;

	if (playerView)
	{
		field.screenCells.clear();
		field.screenCellBorderCost = 0.0;
	}
	else
	{
		field.screenCells = screenCells;
		field.screenCellBorderCost = 0.5 * getScreenCellPassCost();
	}

	// [tileIndex] = a standing obstacle holds the tile
	std::vector<char> standingBlocks(tileCount, 0);
	
	// standing obstacles
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		if (isFriendly(factionId, Bases[baseId].faction_id))
			continue;
		
		if (!playerView && Bases[baseId].faction_id == aiFactionId)
			continue;
		
		standingBlocks[getBaseMapTile(baseId) - *MapTiles] = 1;
		
	}
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];
		int triad = vehicle.triad();
		TileInfo &vehicleTileInfo = aiData.getVehicleTileInfo(vehicleId);
		
		// friendly vehicle does not impede
		
		if (isFriendly(factionId, vehicle.faction_id))
			continue;
		
		if (!playerView && vehicle.faction_id == aiFactionId)
			continue;
		
		// a land vehicle over the ocean is cargo
		
		if (triad == TRIAD_LAND && vehicleTileInfo.ocean)
			continue;
		
		if (!vehicleTileInfo.base && !vehicleTileInfo.bunker && !isSupplyVehicle(vehicleId) && vehicle.unit_id != BSC_FUNGAL_TOWER)
			continue;
		
		standingBlocks[vehicleTileInfo.index] = 1;
		
		// zone of control: a visible vehicle on land over the adjacent land tiles without a base
		
		if (!vehicleTileInfo.land || (vehicle.flags & VFLAG_INVISIBLE))
			continue;
		
		for (TileInfo *adjacentTileInfo : vehicleTileInfo.adjacentTileInfos)
		{
			if (adjacentTileInfo->land && !adjacentTileInfo->base)
			{
				field.standingZocs[adjacentTileInfo->index] = 1;
			}
		}
		
	}
	
	// standing obstacles hold their tiles
	
	for (size_t tileIndex = 0; tileIndex < tileCount; tileIndex++)
	{
		if (standingBlocks[tileIndex])
		{
			field.costs[tileIndex] += IMPEDIMENT_STANDING_TURNS * moveCost;
		}
	}
	
	// enemy land holds up a walk
	
	double const hostileLandCost = (playerView ? IMPEDIMENT_HOSTILE_LAND : IMPEDIMENT_APPROACH_HOSTILE_LAND) * moveCost;
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		int owner = tileInfo.tile->owner;
		
		if (tileInfo.land && owner >= 0 && owner < MaxPlayerNum && owner != factionId && isHostile(factionId, owner))
		{
			field.costs[tileInfo.index] += hostileLandCost;
		}
		
	}
	
	if (!playerView)
	{
		Profiling::stop("populateImpediments");
		return;
	}
	
	// a passage narrow by the terrain alone is never safe from a stray unit outside friendly territory
	
	impedimentCutStamp = 0;
	impedimentCutAreaStamps.assign(tileCount, 0);
	impedimentCutBlockerZocStamps.assign(tileCount, 0);
	for (int blocked = 0; blocked < 2; blocked++)
	{
		impedimentCutVisitStamps[blocked].assign(tileCount, 0);
		impedimentCutLabels[blocked].assign(tileCount, -1);
	}
	
	ImpedimentField terrainField;
	terrainField.standingZocs.assign(tileCount, 0);
	std::vector<char> terrainBlocks(tileCount, 0);
	int cutRiskTileCount = 0;
	int hostileCutRiskTileCount = 0;
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		if (standingBlocks[tileInfo.index])
			continue;
		
		int owner = tileInfo.tile->owner;
		
		if (owner >= 0 && owner < MaxPlayerNum && isFriendly(factionId, owner))
			continue;
		
		bool hostileTerritory = owner >= 0 && owner < MaxPlayerNum && isHostile(factionId, owner);
		double cutRisk = hostileTerritory ? IMPEDIMENT_HOSTILE_CUT_RISK : IMPEDIMENT_CUT_RISK;
		double riskCost = cutRisk * getImpedimentCutShare(terrainField, terrainBlocks, tileInfo) * IMPEDIMENT_CUT_TURNS * moveCost;
		
		if (riskCost <= 0.0)
			continue;
		
		field.costs[tileInfo.index] += riskCost;
		cutRiskTileCount++;
		hostileCutRiskTileCount += hostileTerritory ? 1 : 0;
		
	}
	
	debug
	(
		"\tstandingTiles=%d standingZocTiles=%d cutRiskTiles=%d hostileCutRiskTiles=%d floods=%d\n",
		static_cast<int>(std::count(standingBlocks.begin(), standingBlocks.end(), 1)),
		static_cast<int>(std::count(field.standingZocs.begin(), field.standingZocs.end(), 1)),
		cutRiskTileCount, hostileCutRiskTileCount, impedimentCutStamp
	);
	
	Profiling::stop("populateImpediments");
	
}

/*
The field our vehicles and our production are planned by: plans last several turns,
so a passage one stray unit can close is priced for that risk also while it is open.
*/
void populatePlayerFactionImpediments()
{
	populateImpedimentField(aiFactionId, true);
}

/*
The field the other faction's units come to our places by: a view of this turn only, with no risk of a later one,
and with nothing of ours in their way.
*/
void populateOtherFactionImpediments(int factionId)
{
	populateImpedimentField(factionId, false);
}

/**
Airbases are collected every turn: airbase improvements, territory borders and carrier positions change without a base event.
*/
/*
Finds the nearest airbase of the faction (a base, an airbase or a carrier) by map range; nullptr if there is none.
*/
MAP *getNearestAirbase(int factionId, MAP const *tile)
{
	MAP *nearestAirbase = nullptr;
	int nearestRange = INT_MAX;

	for (MAP *airbase : getRouteMap(factionId).airbases)
	{
		int range = getRange(tile, airbase);

		if (range < nearestRange)
		{
			nearestAirbase = airbase;
			nearestRange = range;
		}

	}

	return nearestAirbase;

}

void populateAirbases(int factionId)
{
	Profiling::start("populateAirbases", "precomputeRouteData");
	
	debug("populateAirbases aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	std::vector<MAP *> &airbases = getRouteMap(factionId).airbases;
	airbases.clear();
	
	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		if (map_has_item(tile, BIT_BASE_IN_TILE | BIT_AIRBASE) && isFriendlyTerritory(factionId, tile))
		{
			airbases.push_back(tile);
		}
		
	}
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		
		if (vehicle_has_ability(vehicleId, ABL_CARRIER) && vehicle->faction_id == factionId)
		{
			airbases.push_back(getMapTile(vehicle->x, vehicle->y));
		}
		
	}
	
//	if (DEBUG)
//	{
//		for (MAP *airbase : airbases)
//		{
//			debug("\t%s\n", getLocationString(airbase));
//		}
//		
//	}
	
	Profiling::stop("populateAirbases");
	
}

void populateUnitAirClusters(int const factionId, int const chassisId, int const unitSpeed)
{
	Profiling::start("populateUnitAirClusters", "precomputeRouteData");

	debug("populateUnitAirClusters aiFactionId=%d factionId=%d chassisId=%d speed=%d\n", aiFactionId, factionId, chassisId, unitSpeed);

	std::vector<MAP *> const &airbases = getRouteMap(factionId).airbases;
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<int>>> &factionAirClusters = getRouteMap(factionId).airClusters;

	int range = (chassisId == CHS_COPTER ? 4 : Chassis[chassisId].range);

	// set collection

	if (factionAirClusters.find(chassisId) == factionAirClusters.end())
	{
		factionAirClusters.emplace(chassisId, robin_hood::unordered_flat_map<int, std::vector<int>>());
	}
	if (factionAirClusters.at(chassisId).find(unitSpeed) == factionAirClusters.at(chassisId).end())
	{
		factionAirClusters.at(chassisId).emplace(unitSpeed, std::vector<int>(*MapAreaTiles));
	}
	std::vector<int> &unitAirClusters = factionAirClusters.at(chassisId).at(unitSpeed);

	// gravship reaches everywhere

	if (chassisId == CHS_GRAVSHIP)
	{
		std::fill(unitAirClusters.begin(), unitAirClusters.end(), 0);
		Profiling::stop("populateUnitAirClusters");
		return;
	}

	// set default value = no cluster

	std::fill(unitAirClusters.begin(), unitAirClusters.end(), -1);

	// compute special ranges

	int const transferRange = range * unitSpeed;
	int const reachRange = unitSpeed - 1;

	// set available nodes

	robin_hood::unordered_flat_set<MAP *> availableNodes(airbases.begin(), airbases.end());

	int airClusterIndex = 0;

	while (!availableNodes.empty())
	{
		robin_hood::unordered_flat_set<MAP *> closedNodes;
		robin_hood::unordered_flat_set<MAP *> openNodes;
		robin_hood::unordered_flat_set<MAP *> newOpenNodes;

		openNodes.insert(*(availableNodes.begin()));
		availableNodes.erase(availableNodes.begin());

		while (!openNodes.empty())
		{
			for (MAP *openNode : openNodes)
			{
				for (MAP *availableNode : availableNodes)
				{
					int nodeRange = getRange(openNode, availableNode);

					if (nodeRange > transferRange)
						continue;

					newOpenNodes.insert(availableNode);

				}

				// erase openNodes from availableNodes

				for (MAP *newOpenNode : newOpenNodes)
				{
					availableNodes.erase(newOpenNode);
				}

				for (MAP *openNode : openNodes)
				{
					closedNodes.insert(openNode);
				}

				openNodes.swap(newOpenNodes);
				newOpenNodes.clear();

			}

		}

		// set air reach cluster

		for (MAP *closedNode : closedNodes)
		{
			for (MAP *tile : getRangeTiles(closedNode, reachRange, true))
			{
				factionAirClusters.at(chassisId).at(unitSpeed).at(tile - *MapTiles) = airClusterIndex;
			}

		}

		// increment airClusterIndex

		airClusterIndex++;

	}

	// if (DEBUG)
	// {
	// 	for (robin_hood::pair<int, robin_hood::unordered_flat_map<int, std::vector<int>>> const &airClusterEntry : factionAirClusters)
	// 	{
	// 		int chassisId = airClusterEntry.first;
	// 		robin_hood::unordered_flat_map<int, std::vector<int>> const &chassisAirClusters = airClusterEntry.second;
	//
	// 		debug("\tchassisId=%2d\n", chassisId);
	//
	// 		for (robin_hood::pair<int, std::vector<int>> const &chassisAirClusterEntry : chassisAirClusters)
	// 		{
	// 			int speed = chassisAirClusterEntry.first;
	// 			std::vector<int> const &chassisAirSpeedAirClusters = chassisAirClusterEntry.second;
	//
	// 			debug("\t\tspeed=%2d\n", speed);
	//
	// 			for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	// 			{
	// 				debug("\t\t\t%s %2d\n", getLocationString(*MapTiles + tileIndex), chassisAirSpeedAirClusters.at(tileIndex));
	// 			}
	//
	// 		}
	//
	// 	}
	//
	// }

	Profiling::stop("populateUnitAirClusters");

}

/*
The time a passenger waits for a transport, one for the whole sea: the average time the closest transport needs to get to a random place
when the transports are spread evenly over the sea, or the time to build one and to bring it from the closest shipyard if that is shorter.
For our own faction the wait also has the round trips the transports make for the passengers already waiting or aboard.
The passenger pays half of the wait entering the sea and half leaving it, so the travel time is the same both ways, as the landmarks need it.
*/
void populateSeaTransportWaitTimes(int factionId)
{
	Profiling::start("populateSeaTransportWaitTimes", "precomputeRouteData");
	
	debug("populateSeaTransportWaitTimes aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
	std::vector<int> const &seaClusters = getRouteMap(factionId).seaClusters;
	
	std::vector<double> &seaTransportWaitTimes = getRouteMap(factionId).seaTransportWaitTimes;
	seaTransportWaitTimes.resize(*MapAreaTiles); std::fill(seaTransportWaitTimes.begin(), seaTransportWaitTimes.end(), INF);
	
	robin_hood::unordered_flat_map<int, SeaTransportInfo> &seaTransportInfos = getRouteMap(factionId).seaTransportInfos;
	seaTransportInfos.clear();
	
	// size, transports and shipyards of every sea
	
	struct Sea : SeaTransportInfo
	{
		int passengerCount = 0;
		int buildTime = INT_MAX;
		int mineralSurplus = 0;
		double waitTime = INF;
	};
	
	std::map<int, Sea> seas;
	
	for (int seaCluster : seaClusters)
	{
		if (seaCluster != -1)
		{
			seas[seaCluster].size++;
		}
		
	}
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		if (Vehs[vehicleId].faction_id != factionId || !isSeaTransportVehicle(vehicleId))
			continue;
		
		Sea &sea = seas[seaClusters.at(getVehicleMapTile(vehicleId) - *MapTiles)];
		sea.transportCount++;
		sea.seatCount += getTransportCapacity(vehicleId);
		
	}
	
	bool transportAvailable = factionInfo.bestSeaTransportUnitId != -1 && factionInfo.bestSeaTransportUnitCapacity > 0;
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		if (Bases[baseId].faction_id != factionId || !transportAvailable || !isBaseCanBuildShip(baseId))
			continue;
		
		Sea &sea = seas[seaClusters.at(getBaseMapTile(baseId) - *MapTiles)];
		sea.shipyardCount++;
		sea.buildTime = std::min(sea.buildTime, getBaseItemBuildTime(baseId, factionInfo.bestSeaTransportUnitId, false));
		sea.mineralSurplus += std::max(0, Bases[baseId].mineral_surplus);
		
	}
	
	// the passengers of our faction: the land vehicles aboard and those who cannot walk to their target
	// a passenger on land counts for every sea of its landmass
	
	if (factionId == aiFactionId)
	{
		std::map<int, std::set<int>> &landmassSeas = getRouteMap(factionId).landmassSeas;
		landmassSeas.clear();
		
		for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
		{
			if (is_ocean(tile))
				continue;
			
			for (MAP *adjacentTile : getAdjacentTiles(tile))
			{
				int seaCluster = seaClusters.at(adjacentTile - *MapTiles);
				
				if (is_ocean(adjacentTile) && seaCluster != -1)
				{
					landmassSeas[tile->region].insert(seaCluster);
				}
				
			}
			
		}
		
		std::map<int, int> landmassVehicleCounts;
		
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			if (Vehs[vehicleId].faction_id != factionId || Vehs[vehicleId].triad() != TRIAD_LAND)
				continue;
			
			MAP *vehicleTile = getVehicleMapTile(vehicleId);
			MAP *target = getVehicleTarget(vehicleId);
			bool aboard = getVehicleTransportId(vehicleId) != -1;
			
			if (!aboard && is_ocean(vehicleTile))
			{
				seas[seaClusters.at(vehicleTile - *MapTiles)].awayVehicleCount++;
			}
			else if (!aboard)
			{
				landmassVehicleCounts[vehicleTile->region]++;
			}
			
			if (!aboard && (target == nullptr || target == vehicleTile || (!is_ocean(vehicleTile) && target->region == vehicleTile->region)))
				continue;
			
			if (is_ocean(vehicleTile))
			{
				Sea &sea = seas[seaClusters.at(vehicleTile - *MapTiles)];
				sea.passengerCount++;
				sea.aboardCount += aboard ? 1 : 0;
			}
			else
			{
				for (int seaCluster : landmassSeas[vehicleTile->region])
				{
					seas[seaCluster].passengerCount++;
				}
				
			}
			
		}
		
		// the vehicles away from the main land
		
		int mainLandVehicleCount = 0;
		
		for (auto const &[landmass, vehicleCount] : landmassVehicleCounts)
		{
			mainLandVehicleCount = std::max(mainLandVehicleCount, vehicleCount);
		}
		
		for (auto const &[landmass, vehicleCount] : landmassVehicleCounts)
		{
			// the first of the biggest ones is the main land
			
			if (vehicleCount == mainLandVehicleCount)
			{
				mainLandVehicleCount = INT_MAX;
				continue;
			}
			
			for (int seaCluster : landmassSeas[landmass])
			{
				seas[seaCluster].awayVehicleCount += vehicleCount;
			}
			
		}
		
		// the turns all the shipyards of the sea together need to build one transport
		
		for (auto &[seaCluster, sea] : seas)
		{
			if (sea.shipyardCount > 0)
			{
				sea.transportCostTurns = static_cast<double>(Rules->mineral_cost_multi * Units[factionInfo.bestSeaTransportUnitId].cost) / static_cast<double>(std::max(1, sea.mineralSurplus));
			}
			
		}
		
	}
	
	// wait times
	// the average distance to the closest of N places spread evenly over an area is 0.5 * sqrt(area / N)
	// a passenger does not wait for itself, so one of the passengers is not counted
	
	double speed = static_cast<double>(std::max(1, factionInfo.bestSeaTransportUnitSpeed));
	
	for (auto &[seaCluster, sea] : seas)
	{
		if (sea.transportCount > 0)
		{
			double roundTripTime = 2.0 * 0.5 * sqrt(static_cast<double>(sea.size)) / speed;
			double queueTime = static_cast<double>(std::max(0, sea.passengerCount - 1)) / static_cast<double>(std::max(1, sea.seatCount)) * roundTripTime;
			sea.waitTime = 0.5 * sqrt(static_cast<double>(sea.size) / static_cast<double>(sea.transportCount)) / speed + queueTime;
		}
		
		if (sea.shipyardCount > 0)
		{
			sea.waitTime = std::min(sea.waitTime, static_cast<double>(sea.buildTime) + 0.5 * sqrt(static_cast<double>(sea.size) / static_cast<double>(sea.shipyardCount)) / speed);
		}
		
		seaTransportInfos[seaCluster] = sea;
		
		if (factionId == aiFactionId && (sea.transportCount > 0 || sea.shipyardCount > 0))
		{
			debug
			(
				"\tsea %d size=%4d transports=%2d seats=%2d passengers=%2d aboard=%2d shipyards=%2d buildTime=%3d transportCostTurns=%5.1f waitTime=%5.1f\n"
				, seaCluster, sea.size, sea.transportCount, sea.seatCount, sea.passengerCount, sea.aboardCount, sea.shipyardCount
				, sea.shipyardCount > 0 ? sea.buildTime : -1, sea.transportCostTurns == INF ? -1.0 : sea.transportCostTurns
				, sea.waitTime == INF ? -1.0 : sea.waitTime
			);
		}
		
	}
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		if (seaClusters.at(tileIndex) != -1)
		{
			seaTransportWaitTimes.at(tileIndex) = seas.at(seaClusters.at(tileIndex)).waitTime;
		}
		
	}
	
	Profiling::stop("populateSeaTransportWaitTimes");
	
}

void populateSeaClusters(int factionId)
{
	Profiling::start("populateSeaClusters", "precomputeRouteData");
	
	debug("populateSeaClusters aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	std::vector<int> &seaClusters = getRouteMap(factionId).seaClusters;
	seaClusters.resize(*MapAreaTiles); std::fill(seaClusters.begin(), seaClusters.end(), -1);
	
	robin_hood::unordered_flat_set<int> openNodes;
	robin_hood::unordered_flat_set<int> newOpenNodes;
	
	// availableTiles
	
	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		int tileIndex = tile - *MapTiles;
		
		// sea
		
		if (!tile->is_sea())
			continue;
		
		// set available
		
		seaClusters.at(tileIndex) = -2;
		
	}
	
	// friendly ports
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = getBase(baseId);
		MAP *baseTile = getBaseMapTile(baseId);
		int baseTileIndex = baseTile - *MapTiles;
		
		// land
		
		if (!baseTile->is_land())
			continue;
		
		// friendly
		
		if (!isFriendly(factionId, base->faction_id))
			continue;
		
		// accesses to water
		
		if (!isBaseAccessesWater(baseId))
			continue;
		
		// set available
		
		seaClusters.at(baseTileIndex) = -2;
		
	}
	
	// process tiles
	
	int clusterIndex = 0;
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		// available
		
		if (seaClusters.at(tileIndex) != -2)
			continue;
		
		// reset collections
		
		openNodes.clear();
		newOpenNodes.clear();
		
		// set initial tile
		
		seaClusters.at(tileIndex) = clusterIndex;
		openNodes.insert(tileIndex);
		
		// expand cluster
		
		while (!openNodes.empty())
		{
			for (int currentTileIndex : openNodes)
			{
				TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
				
				for (TileTransit &tileTransit : currentTileInfo.tileTransits)
				{
					int adjacentTileIndex = tileTransit.tileInfo->index;
					
					// available
					
					if (seaClusters.at(adjacentTileIndex) != -2)
						continue;
					
					// insert adjacent tile
					
					seaClusters.at(adjacentTileIndex) = clusterIndex;
					newOpenNodes.insert(adjacentTileIndex);
					
				}
				
			}
			
			openNodes.clear();
			openNodes.swap(newOpenNodes);
			
		}
		
		// increment clusterIndex
		
		clusterIndex++;
			
	}
	
//	if (DEBUG)
//	{
//		for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
//		{
//			debug("\t%s %2d\n", getLocationString(*MapTiles + tileIndex), seaClusters.at(tileIndex));
//			
//		}
//		
//	}
	
	Profiling::stop("populateSeaClusters");
	
}

void populateLandTransportedClusters(int factionId)
{
	Profiling::start("populateLandTransportedClusters", "precomputeRouteData");
	
	debug("populateLandTransportedClusters aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	std::vector<double> &seaTransportWaitTimes = getRouteMap(factionId).seaTransportWaitTimes;
	std::vector<int> &landTransportedClusters = getRouteMap(factionId).landTransportedClusters;
	
	landTransportedClusters.resize(*MapAreaTiles); std::fill(landTransportedClusters.begin(), landTransportedClusters.end(), -1);
	
	// availableTileIndexes
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		// land or sea with finite wait time
		
		if (!(tileInfo.land || seaTransportWaitTimes.at(tileInfo.index) < INF))
			continue;
		
		// set available
		
		landTransportedClusters.at(tileInfo.index) = -2;
		
	}
	
	// process tiles
	
	std::vector<int> borderTiles;
	std::vector<int> newBorderTiles;
	
	int clusterIndex = 0;
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		// available
		
		if (landTransportedClusters.at(tileIndex) != -2)
			continue;
		
		// set collections
		
		borderTiles.clear();
		newBorderTiles.clear();
		
		// insert initial tile
		
		landTransportedClusters.at(tileIndex) = clusterIndex;
		
		borderTiles.push_back(tileIndex);
		
		// expand cluster
		
		while (!borderTiles.empty())
		{
			for (int currentTileIndex : borderTiles)
			{
				TileInfo &currentTileInfo = aiData.tileInfos[currentTileIndex];
				
				for (TileTransit &tileTransit : currentTileInfo.tileTransits)
				{
					int adjacentTileIndex = tileTransit.tileInfo->index;
					
					// available
					
					if (landTransportedClusters.at(adjacentTileIndex) != -2)
						continue;
					
					// insert adjacent tile
					
					landTransportedClusters.at(adjacentTileIndex) = clusterIndex;
					
					newBorderTiles.push_back(adjacentTileIndex);
					
				}
				
			}
			
			// swap border tiles and clear them
			
			borderTiles.swap(newBorderTiles);
			newBorderTiles.clear();
			
		}
		
		// increment clusterIndex
		
		clusterIndex++;
			
	}
	
//	if (DEBUG)
//	{
//		for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
//		{
//			debug("\t%s %2d\n", getLocationString(*MapTiles + tileIndex), landTransportedClusters.at(tileIndex));
//			
//		}
//		
//	}
	
	Profiling::stop("populateLandTransportedClusters");
	
}

void populateSeaLandmarks(int factionId)
{
	Profiling::start("populateSeaLandmarks", "precomputeRouteData");
	
	debug("populateSeaLandmarks - %s\n", aiMFaction->noun_faction);
	
	std::vector<int> &seaClusters = getRouteMap(factionId).seaClusters;
	ImpedimentField &impediments = getRouteMap(factionId).impediments;
	std::array<std::vector<SeaLandmark>, SEA_MOVEMENT_TYPE_COUNT> &seaLandmarks = getRouteMap(factionId).seaLandmarks;
	
	robin_hood::unordered_flat_set<size_t> openNodes;
	robin_hood::unordered_flat_set<size_t> newOpenNodes;
	robin_hood::unordered_flat_set<size_t> endNodes;
	
	// collect initialTiles
	
	std::map<int, int> initialTiles;
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		int seaCluster = seaClusters.at(tileIndex);
		
		if (seaCluster == -1)
			continue;
		
		if (initialTiles.find(seaCluster) != initialTiles.end())
			continue;
		
		initialTiles.emplace(seaCluster, tileIndex);
		
	}
	
	// iterate movementTypes
	
	for (size_t seaMovementTypeIndex = 0; seaMovementTypeIndex < SEA_MOVEMENT_TYPE_COUNT; seaMovementTypeIndex++)
	{
		MovementType movementType = SEA_MOVEMENT_TYPES.at(seaMovementTypeIndex);
		
		std::vector<SeaLandmark> &landmarks = seaLandmarks.at(seaMovementTypeIndex);
		landmarks.clear();
		
		// iterate seaClusters
		
		for (std::pair<int const, int> &initialTileEntry : initialTiles)
		{
			int seaCluster = initialTileEntry.first;
			int landmarkTileIndex = initialTileEntry.second;
			
			endNodes.clear();
			
			// generate landmarks
			
			// the first expansion from the cluster tile is a seed, it is not kept as a landmark
			// the tile farthest from the seed is the first landmark, every next one is the tile farthest from all landmarks before it:
			// they come to the corners of the cluster by themselves
			int clusterLandmarkCount = 0;
			bool seed = true;

			while (true)
			{
				// create landmark
				
				landmarks.emplace_back();
				SeaLandmark &landmark = landmarks.back();
				
				landmark.tileIndex = landmarkTileIndex;
				landmark.tileInfos.clear();
				landmark.tileInfos.resize(*MapAreaTiles);
				
				// populate initial open nodes
				
				openNodes.clear();
				newOpenNodes.clear();
				
				landmark.tileInfos.at(landmarkTileIndex).movementCost = 0.0;
				openNodes.insert(landmarkTileIndex);
				
				// time sensitive code - minimize function call and computations inside
				while (!openNodes.empty())
				{
					for (int currentTileIndex : openNodes)
					{
						TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
						SeaLandmarkTileInfo &currentTileSeaLandmarkTileInfo = landmark.tileInfos.at(currentTileIndex);
						
						bool endNode = true;
						
						for (TileTransit &tileTransit : currentTileInfo.tileTransits)
						{
							TileInfo *adjacentTileInfo = tileTransit.tileInfo;
							int adjacentTileIndex = adjacentTileInfo->index;
							int hexCost = tileTransit.averageHexCosts.at(movementType);
							
							if (hexCost == -1)
								continue;
							
							int adjacentTileSeaCluster = seaClusters.at(adjacentTileIndex);
							
							if (adjacentTileSeaCluster != seaCluster)
								continue;
							
							double stepCost = static_cast<double>(hexCost) + impediments.getStepCost(currentTileIndex, adjacentTileIndex);
							
							// update value
							
							SeaLandmarkTileInfo &adjacentTileSeaLandmarkTileInfo = landmark.tileInfos.at(adjacentTileIndex);
							
							double oldMovementCost = adjacentTileSeaLandmarkTileInfo.movementCost;
							double newMovementCost = currentTileSeaLandmarkTileInfo.movementCost + stepCost;
							
							if (newMovementCost < oldMovementCost)
							{
								adjacentTileSeaLandmarkTileInfo.movementCost = newMovementCost;
								newOpenNodes.insert(adjacentTileIndex);
								
								endNode = false;
								
							}
							
						}
						
						if (endNode)
						{
							endNodes.insert(currentTileIndex);
						}
						
					}
					
					openNodes.clear();
					openNodes.swap(newOpenNodes);
					
				}
				
				// select next landmark
				
				int farthestEndNodeTileIndex = -1;
				double farthestEndNodeMovementCost = 0.0;
				
				for (int otherEndNodeTileIndex : endNodes)
				{
					double nearestLandmarkMovementCost = INF;
					
					for (SeaLandmark &otherSeaLandmark : landmarks)
					{
						if (seaClusters.at(otherSeaLandmark.tileIndex) != seaCluster)
							continue;
						
						nearestLandmarkMovementCost = std::min(nearestLandmarkMovementCost, otherSeaLandmark.tileInfos.at(otherEndNodeTileIndex).movementCost);
						
					}
					
					if (nearestLandmarkMovementCost != INF && nearestLandmarkMovementCost > farthestEndNodeMovementCost)
					{
						farthestEndNodeTileIndex = otherEndNodeTileIndex;
						farthestEndNodeMovementCost = nearestLandmarkMovementCost;
					}
					
				}
				
				if (seed)
				{
					seed = false;
					
					// the only landmark of a cluster of one tile is its seed
					
					if (farthestEndNodeTileIndex != -1)
					{
						landmarks.pop_back();
					}
					
				}
				else
				{
					clusterLandmarkCount++;
				}
				
				if (farthestEndNodeTileIndex == -1 || clusterLandmarkCount >= LANDMARK_COUNT)
				{
					// exit cycle
					break;
				}
				
				// set new landmark
				
				landmarkTileIndex = farthestEndNodeTileIndex;
				endNodes.erase(landmarkTileIndex);
				
			}
			
		}
			
	}
	
//	if (DEBUG)
//	{
//		for (size_t seaMovementTypeIndex = 0; seaMovementTypeIndex < SEA_MOVEMENT_TYPE_COUNT; seaMovementTypeIndex++)
//		{
//			MovementType movementType = SEA_MOVEMENT_TYPES.at(seaMovementTypeIndex);
//			
//			debug("\tmovementType=%d\n", movementType);
//			
//			std::vector<SeaLandmark> &landmarks = landmarksArray.at(seaMovementTypeIndex);
//			
//			for (SeaLandmark &landmark : landmarks)
//			{
//				debug("\t\t%s\n", getLocationString(landmark.tileIndex));
//				for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
//				{
//					debug("\t\t\t%s %f %f\n", getLocationString(tileIndex), landmark.tileInfos.at(tileIndex).movementCost, landmark.tileInfos.at(tileIndex).seaMovementCost);
//				}
//			}
//			
//		}
//			
//	}
	
	Profiling::stop("populateSeaLandmarks");
	
}

/*
Populates the landmarks of a land unit over the given clusters: the tiles it can get to from one another,
with the transports of the faction (land transported clusters) or over the land alone (land clusters).
*/
static void populateLandLandmarkSet(int factionId, std::vector<int> const &clusters, std::array<std::vector<LandLandmark>, BASIC_LAND_MOVEMENT_TYPE_COUNT> &landLandmarks)
{
	Profiling::start("populateLandLandmarks", "precomputeRouteData");
	
	debug("populateLandLandmarks - aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
	
	std::vector<double> &seaTransportWaitTimes = getRouteMap(factionId).seaTransportWaitTimes;
	ImpedimentField &impediments = getRouteMap(factionId).impediments;
	
	robin_hood::unordered_flat_set<size_t> openNodes;
	robin_hood::unordered_flat_set<size_t> newOpenNodes;
	robin_hood::unordered_flat_set<size_t> endNodes;
	
	// collect initialTiles

	std::map<int, int> initialTiles;

	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		int landCluster = clusters.at(tileIndex);

		if (landCluster == -1)
			continue;

		if (initialTiles.find(landCluster) != initialTiles.end())
			continue;

		initialTiles.emplace(landCluster, tileIndex);

	}

	// iterate basic movementTypes

	for (size_t movementTypeIndex = 0; movementTypeIndex < BASIC_LAND_MOVEMENT_TYPE_COUNT; movementTypeIndex++)
	{
		MovementType movementType = BASIC_LAND_MOVEMENT_TYPES.at(movementTypeIndex);

		std::vector<LandLandmark> &landmarks = landLandmarks.at(movementTypeIndex);
		landmarks.clear();

		// iterate landClusters

		for (std::pair<int const, int> &initialTileEntry : initialTiles)
		{
			int landCluster = initialTileEntry.first;
			int landmarkTileIndex = initialTileEntry.second;

			endNodes.clear();

			// generate landmarks


			// the first expansion from the cluster tile is a seed, it is not kept as a landmark
			// the tile farthest from the seed is the first landmark, every next one is the tile farthest from all landmarks before it:
			// they come to the corners of the cluster by themselves
			int clusterLandmarkCount = 0;
			bool seed = true;

			while (true)
			{
				// create landmark

				landmarks.emplace_back();
				LandLandmark &landmark = landmarks.back();

				landmark.tileIndex = landmarkTileIndex;
				landmark.tileInfos.clear();
				landmark.tileInfos.resize(*MapAreaTiles);

				// populate initial open nodes

				openNodes.clear();
				newOpenNodes.clear();

				landmark.tileInfos.at(landmarkTileIndex).travelTime = 0.0;
				openNodes.insert(landmarkTileIndex);

				// time sensitive code - minimize function call and computations inside
				while (!openNodes.empty())
				{
					for (int currentTileIndex : openNodes)
					{
						TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
						LandLandmarkTileInfo &currentTileLandLandmarkTileInfo = landmark.tileInfos.at(currentTileIndex);

						bool endNode = true;

						for (TileTransit &tileTransit : currentTileInfo.tileTransits)
						{
							TileInfo *adjacentTileInfo = tileTransit.tileInfo;
							int adjacentTileIndex = adjacentTileInfo->index;

							// in the same cluster

							int adjacentTileLandCluster = clusters.at(adjacentTileIndex);
							if (adjacentTileLandCluster != landCluster)
								continue;

							// land-land
							if (currentTileInfo.land && adjacentTileInfo->land)
							{
								// sensible land movement cost

								int hexCost = tileTransit.averageHexCosts.at(movementType);
								if (hexCost == -1)
									continue;

								LandLandmarkTileInfo &adjacentTileLandLandmarkTileInfo = landmark.tileInfos.at(adjacentTileIndex);

								double stepCost = static_cast<double>(hexCost) + impediments.getStepCost(currentTileIndex, adjacentTileIndex);

								// update value

								double oldTravelTime = adjacentTileLandLandmarkTileInfo.travelTime;

								double newLandMovementCost = currentTileLandLandmarkTileInfo.landMovementCost + stepCost;
								double newTravelTime = currentTileLandLandmarkTileInfo.travelTime + stepCost / static_cast<double>(Rules->move_rate_roads);

								if (newTravelTime < oldTravelTime)
								{
									// the path components of the current tile carry over, the step adds its own
									adjacentTileLandLandmarkTileInfo.seaTransportWaitTime = currentTileLandLandmarkTileInfo.seaTransportWaitTime;
									adjacentTileLandLandmarkTileInfo.seaMovementCost = currentTileLandLandmarkTileInfo.seaMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = currentTileLandLandmarkTileInfo.landMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = newLandMovementCost;
									adjacentTileLandLandmarkTileInfo.travelTime = newTravelTime;
									newOpenNodes.insert(adjacentTileIndex);

									endNode = false;

								}

							}
							// land-sea
							else if (currentTileInfo.land && adjacentTileInfo->ocean)
							{
								LandLandmarkTileInfo &adjacentTileLandLandmarkTileInfo = landmark.tileInfos.at(adjacentTileIndex);

								// half of the wait is paid entering the sea
								double seaTransportWaitTime = 0.5 * seaTransportWaitTimes.at(adjacentTileIndex);
								double stepCost = static_cast<double>(Rules->move_rate_roads) + impediments.getStepCost(currentTileIndex, adjacentTileIndex);

								// update value

								double oldTravelTime = adjacentTileLandLandmarkTileInfo.travelTime;

								double newSeaTransportWaitTime = currentTileLandLandmarkTileInfo.seaTransportWaitTime + seaTransportWaitTime;
								double newLandMovementCost = currentTileLandLandmarkTileInfo.landMovementCost + stepCost;
								double newTravelTime = currentTileLandLandmarkTileInfo.travelTime + seaTransportWaitTime + stepCost / static_cast<double>(Rules->move_rate_roads);

								if (newTravelTime < oldTravelTime)
								{
									// the path components of the current tile carry over, the step adds its own
									adjacentTileLandLandmarkTileInfo.seaTransportWaitTime = currentTileLandLandmarkTileInfo.seaTransportWaitTime;
									adjacentTileLandLandmarkTileInfo.seaMovementCost = currentTileLandLandmarkTileInfo.seaMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = currentTileLandLandmarkTileInfo.landMovementCost;
									adjacentTileLandLandmarkTileInfo.seaTransportWaitTime = newSeaTransportWaitTime;
									adjacentTileLandLandmarkTileInfo.landMovementCost = newLandMovementCost;
									adjacentTileLandLandmarkTileInfo.travelTime = newTravelTime;
									newOpenNodes.insert(adjacentTileIndex);

									endNode = false;

								}

							}
							// sea-sea
							else if (currentTileInfo.ocean && adjacentTileInfo->ocean)
							{
								// sensible sea movement cost

								int hexCost = tileTransit.averageHexCosts.at(MT_SEA);
								if (hexCost == -1)
									continue;

								LandLandmarkTileInfo &adjacentTileLandLandmarkTileInfo = landmark.tileInfos.at(adjacentTileIndex);

								double stepCost = static_cast<double>(hexCost) + impediments.getStepCost(currentTileIndex, adjacentTileIndex);

								// update value

								double oldTravelTime = adjacentTileLandLandmarkTileInfo.travelTime;

								double newSeaMovementCost = currentTileLandLandmarkTileInfo.seaMovementCost + stepCost;
								double newTravelTime = currentTileLandLandmarkTileInfo.travelTime + stepCost / static_cast<double>(Rules->move_rate_roads * factionInfo.bestSeaTransportUnitSpeed);

								if (newTravelTime < oldTravelTime)
								{
									// the path components of the current tile carry over, the step adds its own
									adjacentTileLandLandmarkTileInfo.seaTransportWaitTime = currentTileLandLandmarkTileInfo.seaTransportWaitTime;
									adjacentTileLandLandmarkTileInfo.seaMovementCost = currentTileLandLandmarkTileInfo.seaMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = currentTileLandLandmarkTileInfo.landMovementCost;
									adjacentTileLandLandmarkTileInfo.seaMovementCost = newSeaMovementCost;
									adjacentTileLandLandmarkTileInfo.travelTime = newTravelTime;
									newOpenNodes.insert(adjacentTileIndex);

									endNode = false;

								}

							}
							// sea-land
							else if (currentTileInfo.ocean && adjacentTileInfo->land)
							{
								LandLandmarkTileInfo &adjacentTileLandLandmarkTileInfo = landmark.tileInfos.at(adjacentTileIndex);

								// half of the wait is paid leaving the sea
								double seaTransportWaitTime = 0.5 * seaTransportWaitTimes.at(currentTileIndex);
								double stepCost = static_cast<double>(Rules->move_rate_roads) + impediments.getStepCost(currentTileIndex, adjacentTileIndex);

								// update value

								double oldTravelTime = adjacentTileLandLandmarkTileInfo.travelTime;

								double newLandMovementCost = currentTileLandLandmarkTileInfo.landMovementCost + stepCost;
								double newTravelTime = currentTileLandLandmarkTileInfo.travelTime + seaTransportWaitTime + stepCost / static_cast<double>(Rules->move_rate_roads);

								if (newTravelTime < oldTravelTime)
								{
									// the path components of the current tile carry over, the step adds its own
									adjacentTileLandLandmarkTileInfo.seaTransportWaitTime = currentTileLandLandmarkTileInfo.seaTransportWaitTime + seaTransportWaitTime;
									adjacentTileLandLandmarkTileInfo.seaMovementCost = currentTileLandLandmarkTileInfo.seaMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = currentTileLandLandmarkTileInfo.landMovementCost;
									adjacentTileLandLandmarkTileInfo.landMovementCost = newLandMovementCost;
									adjacentTileLandLandmarkTileInfo.travelTime = newTravelTime;
									newOpenNodes.insert(adjacentTileIndex);

									endNode = false;

								}

							}

						}

						if (endNode)
						{
							endNodes.insert(currentTileIndex);
						}

					}

					openNodes.clear();
					openNodes.swap(newOpenNodes);

				}

				// select next landmark

				// far is measured by the travel time, not by tiles: a landmass across a strait is far

				int farthestEndNodeTileIndex = -1;
				double farthestEndNodeTravelTime = 0.0;

				for (int otherEndNodeTileIndex : endNodes)
				{
					double nearestLandmarkTravelTime = INF;

					for (LandLandmark &otherLandLandmark : landmarks)
					{
						if (clusters.at(otherLandLandmark.tileIndex) != landCluster)
							continue;

						nearestLandmarkTravelTime = std::min(nearestLandmarkTravelTime, otherLandLandmark.tileInfos.at(otherEndNodeTileIndex).travelTime);

					}

					if (nearestLandmarkTravelTime != INF && nearestLandmarkTravelTime > farthestEndNodeTravelTime)
					{
						farthestEndNodeTileIndex = otherEndNodeTileIndex;
						farthestEndNodeTravelTime = nearestLandmarkTravelTime;
					}

				}

				if (seed)
				{
					seed = false;

					// the only landmark of a cluster of one tile is its seed

					if (farthestEndNodeTileIndex != -1)
					{
						landmarks.pop_back();
					}

				}
				else
				{
					clusterLandmarkCount++;
				}

				if (farthestEndNodeTileIndex == -1 || clusterLandmarkCount >= LANDMARK_COUNT)
				{
					// exit cycle
					break;
				}

				// set new landmark

				landmarkTileIndex = farthestEndNodeTileIndex;
				endNodes.erase(landmarkTileIndex);

			}

		}

	}

//	if constexpr (DEBUG)
//	{
//		for (size_t landMovementTypeIndex = 0; landMovementTypeIndex < BASIC_LAND_MOVEMENT_TYPE_COUNT; landMovementTypeIndex++)
//		{
//			MovementType movementType = BASIC_LAND_MOVEMENT_TYPES.at(landMovementTypeIndex);
//
//			debug("\tmovementType=%d\n", movementType);
//
//			std::vector<LandLandmark> &landmarks = landLandmarks.at(landMovementTypeIndex);
//
//			for (LandLandmark &landmark : landmarks)
//			{
//				debug("\t\t%s\n", getLocationString(landmark.tileIndex));
//				for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
//				{
//					debug("\t\t\t%s %3.0f %3.0f %3.0f\n", getLocationString(tileIndex), landmark.tileInfos.at(tileIndex).seaTransportWaitTime, landmark.tileInfos.at(tileIndex).seaMovementCost, landmark.tileInfos.at(tileIndex).landMovementCost);
//				}
//			}
//
//		}
//
//	}
//
	Profiling::stop("populateLandLandmarks");
	
}

void populateLandLandmarks(int factionId)
{
	RouteMap &routeMap = getRouteMap(factionId);
	populateLandLandmarkSet(factionId, routeMap.landTransportedClusters, routeMap.landLandmarks);
}

/*
The landmarks of the player faction over the land alone:
they tell the time of walking apart from the time of the best way, which can go by sea.
*/
void populateLandOnlyLandmarks()
{
	populateLandLandmarkSet(aiFactionId, aiFactionMovementInfo.landClusters, aiFactionMovementInfo.landOnlyLandmarks);
}

/*
The count of the player faction seas and their areas.
*/
void populateSeaClusterAreas()
{
	std::vector<int> &seaClusters = aiFactionMovementInfo.routeMap.seaClusters;
	std::map<int, int> &seaClusterAreas = aiFactionMovementInfo.seaClusterAreas;
	
	seaClusterAreas.clear();
	aiFactionMovementInfo.seaClusterCount = 0;
	
	for (int seaCluster : seaClusters)
	{
		if (seaCluster < 0)
			continue;
		
		seaClusterAreas[seaCluster]++;
		aiFactionMovementInfo.seaClusterCount = std::max(aiFactionMovementInfo.seaClusterCount, seaCluster + 1);
		
	}
	
}

void populateLandClusters()
{
	Profiling::start("populateLandClusters", "precomputeRouteData");
	
	debug("populateLandClusters aiFactionId=%d\n", aiFactionId);
	
	std::vector<int> &landClusters = aiFactionMovementInfo.landClusters;
	std::map<int, int> &landClusterAreas = aiFactionMovementInfo.landClusterAreas;
	
	landClusters.resize(*MapAreaTiles); std::fill(landClusters.begin(), landClusters.end(), -1);
	landClusterAreas.clear();
	
	// availableTileIndexes
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);

		// land
		
		if (tileInfo.land)
		{
			landClusters.at(tileIndex) = -2;
		}
		
	}
	
	// process tiles
	
	std::vector<int> borderTiles;
	std::vector<int> newBorderTiles;
	
	int clusterIndex = aiFactionMovementInfo.seaClusterCount;
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		// available
		
		if (landClusters.at(tileIndex) != -2)
			continue;
		
		// set collections
		
		borderTiles.clear();
		newBorderTiles.clear();
		
		// insert initial tile
		
		landClusters.at(tileIndex) = clusterIndex;
		aiFactionMovementInfo.landClusterCount = clusterIndex + 1;
		
		borderTiles.push_back(tileIndex);
		
		// expand cluster
		
		while (!borderTiles.empty())
		{
			for (int currentTileIndex : borderTiles)
			{
				TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
				
				for (TileTransit &tileTransit : currentTileInfo.tileTransits)
				{
					TileInfo &adjacentAngleTileInfo = *tileTransit.tileInfo;
					int adjacentTileIndex = adjacentAngleTileInfo.index;
					
					// available
					
					if (landClusters.at(adjacentTileIndex) != -2)
						continue;
					
					// insert adjacent tile
					
					landClusters.at(adjacentTileIndex) = clusterIndex;
					
					newBorderTiles.push_back(adjacentTileIndex);
					
				}
				
			}
			
			// swap border tiles and clear them
			
			borderTiles.swap(newBorderTiles);
			newBorderTiles.clear();
			
		}
		
		// increment clusterIndex
		
		clusterIndex++;
			
	}
	
	// populate landClusterAreas
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		int landCluster = landClusters.at(tileIndex);
		
		if (landCluster >= 0)
		{
			landClusterAreas[landCluster]++;
		}
		
	}
	
//	if constexpr (DEBUG)
//	{
//		for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
//		{
//			debug("\t%s %2d\n", getLocationString(*MapTiles + tileIndex), landClusters.at(tileIndex));
//		}
//
//	}
	
	Profiling::stop("populateLandClusters");
	
}

void populateTransfers(int factionId)
{
	Profiling::start("populateTransfers", "precomputeRouteData");
	
	debug("populateTransfers aiFactionId=%d factionId=%d\n", aiFactionId, factionId);
	
	std::vector<int> &landClusters = aiFactionMovementInfo.landClusters;
	std::vector<int> &seaClusters = aiFactionMovementInfo.routeMap.seaClusters;
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<Transfer>>> &transfers = aiFactionMovementInfo.transfers;
	robin_hood::unordered_flat_map<MAP *, std::vector<Transfer>> &oceanBaseTransfers = aiFactionMovementInfo.oceanBaseTransfers;
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>> &connectedClusters = aiFactionMovementInfo.connectedClusters;
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>>> &firstConnectedClusters = aiFactionMovementInfo.firstConnectedClusters;
	
	Profiling::start("populateTransfers clear()", "populateTransfers");
	
	transfers.clear();
	oceanBaseTransfers.clear();
	connectedClusters.clear();
	firstConnectedClusters.clear();
	
	Profiling::stop("populateTransfers clear()");
	
	// land-sea transfers
	
	Profiling::start("land-sea transfers", "populateTransfers");
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		MAP *tile = *MapTiles + tileIndex;
		TileInfo &tileInfo = aiData.getTileInfo(tileIndex);
		int landClusterIndex = landClusters.at(tileIndex);
		
		// land
		
		if (!tileInfo.land)
			continue;
		
		// a passenger cannot stand on a tile an unfriendly unit holds this turn
		
		if (tileInfo.blocks.at(factionId))
			continue;
		
		// assigned cluster
		
		if (landClusterIndex == -1)
			continue;
		
		// iterate adjacent tiles
		
		for (TileTransit &tileTransit : tileInfo.tileTransits)
		{
			TileInfo &adjacentTileInfo = *tileTransit.tileInfo;
			int adjacentTileIndex = adjacentTileInfo.index;
			MAP *adjacentTile = adjacentTileInfo.tile;
			
			// sea
			
			if (!adjacentTileInfo.ocean)
				continue;
			
			int seaClusterIndex = seaClusters.at(adjacentTileIndex);
			
			// not blocked
			
			if (adjacentTileInfo.blocks.at(factionId))
				continue;
			
			// assigned cluster
			
			if (seaClusterIndex == -1)
				continue;
			
			// a transport can get there
			
			if (aiFactionMovementInfo.routeMap.seaTransportWaitTimes.at(adjacentTileIndex) == INF)
				continue;
			
			// populate collections
			
			transfers[landClusterIndex][seaClusterIndex].emplace_back(tile, adjacentTile);
			connectedClusters[landClusterIndex].insert(seaClusterIndex);
			connectedClusters[seaClusterIndex].insert(landClusterIndex);
			
		}
		
	}
	
	Profiling::stop("land-sea transfers");
	
	// ocean base transfers
	
	Profiling::start("ocean base transfers", "populateTransfers");
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = getBase(baseId);
		MAP *baseTile = getBaseMapTile(baseId);
		TileInfo &baseTileInfo = aiData.getBaseTileInfo(baseId);
		
		// faction base
		
		if (base->faction_id != factionId)
			continue;
		
		// ocean base
		
		if (!baseTileInfo.ocean)
			continue;
		
		// add base
		// there could be ocean base without any transfers
		
		oceanBaseTransfers.emplace(baseTile, std::vector<Transfer>());
		
		// process adjacent tiles
		
		for (TileTransit &tileTransit : baseTileInfo.tileTransits)
		{
			TileInfo *adjacentTileInfo = tileTransit.tileInfo;
			MAP *adjacentTile = adjacentTileInfo->tile;
			
			// ocean
			
			if (!adjacentTileInfo->ocean)
				continue;

			// not blocked

			if (adjacentTileInfo->blocks.at(factionId))
				continue;
			
			// a transport can get there
			
			if (aiFactionMovementInfo.routeMap.seaTransportWaitTimes.at(adjacentTileInfo->index) == INF)
				continue;

			// add transfer

			oceanBaseTransfers.at(baseTile).emplace_back(baseTile, adjacentTile);
			
		}
		
	}
	
	Profiling::stop("ocean base transfers");
	
	// connecting clusters
	
	Profiling::start("connecting clusters", "populateTransfers");
	
	struct RemoteConnection
	{
		int remoteCluster;
		int firstConnection;
	};
	
	std::vector<RemoteConnection> openNodes;
	std::vector<RemoteConnection> newOpenNodes;
	
	for (robin_hood::pair<int, robin_hood::unordered_flat_set<int>> connectedClusterEntry : connectedClusters)
	{
		int initialCluster = connectedClusterEntry.first;
		robin_hood::unordered_flat_set<int> &initialConnectedClusters = connectedClusterEntry.second;
		
		// initialize connections
		
		firstConnectedClusters.emplace(initialCluster, robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>>());
		robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>> &initialFirstConnectedClusters = firstConnectedClusters.at(initialCluster);
		
		// expand connections
		
		openNodes.clear();
		newOpenNodes.clear();
		
		// insert initial nodes
		
		for (int initialConnectedCluster : initialConnectedClusters)
		{
			initialFirstConnectedClusters[initialConnectedCluster].insert(initialConnectedCluster);
			openNodes.push_back({initialConnectedCluster, initialConnectedCluster});
		}
		
		while (!openNodes.empty())
		{
			for (RemoteConnection &openNode : openNodes)
			{
				for (int cluster : connectedClusters.at(openNode.remoteCluster))
				{
					// not initial
					
					if (cluster == initialCluster)
						continue;
					
					// not yet added
					
					if (initialFirstConnectedClusters.find(cluster) != initialFirstConnectedClusters.end())
						continue;
					
					// add new open node
					
					newOpenNodes.push_back({cluster, openNode.firstConnection});
					
				}
				
			}
			
			// store connections
			
			for (RemoteConnection newOpenNode : newOpenNodes)
			{
				initialFirstConnectedClusters[newOpenNode.remoteCluster].insert(newOpenNode.firstConnection);
			}
			
			openNodes.clear();
			openNodes.swap(newOpenNodes);
			
		}
		
	}
	
	Profiling::stop("connecting clusters");
	
//	if (DEBUG)
//	{
//		debug("transfers\n");
//		
//		for (robin_hood::pair<int, robin_hood::unordered_flat_map<int, std::vector<Transfer>>> &transferEntry : aiFactionMovementInfo.transfers)
//		{
//			int landCluster = transferEntry.first;
//			
//			for (robin_hood::pair<int, std::vector<Transfer>> &landClusterTransferEntry : transferEntry.second)
//			{
//				int seaCluster = landClusterTransferEntry.first;
//				
//				debug("\t%d -> %d\n", landCluster, seaCluster);
//				
//				for (Transfer &transfer : landClusterTransferEntry.second)
//				{
//					debug("\t\t%s -> %s\n", getLocationString(transfer.passengerStop), getLocationString(transfer.transportStop));
//				}
//				
//			}
//			
//		}
//		
//		debug("oceanBaseTransfers\n");
//		
//		for (robin_hood::pair<MAP *, std::vector<Transfer>> &oceanBaseTransferEntry : aiFactionMovementInfo.oceanBaseTransfers)
//		{
//			MAP *baseTile = oceanBaseTransferEntry.first;
//			
//			debug("\t%s\n", getLocationString(baseTile));
//			
//			for (Transfer &transfer : oceanBaseTransferEntry.second)
//			{
//				debug("\t\t%s -> %s\n", getLocationString(transfer.passengerStop), getLocationString(transfer.transportStop));
//			}
//			
//		}
//		
//		debug("connectedClusters\n");
//		
//		for (robin_hood::pair<int, robin_hood::unordered_flat_set<int>> &connectedClusterEntry : aiFactionMovementInfo.connectedClusters)
//		{
//			int cluster1 = connectedClusterEntry.first;
//			
//			debug("\t%d ->\n", cluster1);
//			
//			for (int cluster2 : connectedClusterEntry.second)
//			{
//				debug("\t\t%d\n", cluster2);
//			}
//			
//		}
//		
//	}
//	
//	if (DEBUG)
//	{
//		debug("firstConnectedClusters\n");
//		
//		for (robin_hood::pair<int, robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>>> &connectingClusterEntry : firstConnectedClusters)
//		{
//			int initialCluster = connectingClusterEntry.first;
//			robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>> &initialConnectingClusters = connectingClusterEntry.second;
//			
//			for (robin_hood::pair<int, robin_hood::unordered_flat_set<int>> &initialConnectingClusterEntry : initialConnectingClusters)
//			{
//				int terminalCluster = initialConnectingClusterEntry.first;
//				robin_hood::unordered_flat_set<int> &initialTerminslConnectingClusters = initialConnectingClusterEntry.second;
//				
//				for (int firstCluster : initialTerminslConnectingClusters)
//				{
//					debug("\tinitial=%2d terminal=%2d first=%2d\n", initialCluster, terminalCluster, firstCluster);
//				}
//				
//			}
//			
//		}
//		
//	}
	
	Profiling::stop("populateTransfers");
	
}

void populateSharedSeas()
{
	debug("populateSharedSeas aiFactionId=%d\n", aiFactionId);
	
	std::vector<bool> &sharedSeas = aiFactionMovementInfo.sharedSeas;
	sharedSeas.resize(*MapAreaTiles);
	std::fill(sharedSeas.begin(), sharedSeas.end(), false);
	
	std::vector<MAP *> openNodes;
	std::vector<MAP *> newOpenNodes;
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = getBase(baseId);
		MAP *baseTile = getBaseMapTile(baseId);
		
		// not player's
		
		if (base->faction_id == aiFactionId)
			continue;
		
		// mark and add to closed node
		
		if (is_ocean(baseTile))
		{
			sharedSeas.at(baseTile - *MapTiles) = true;
		}
		openNodes.push_back(baseTile);
		
	}
	
	// extend territory
	
	while (!openNodes.empty())
	{
		for (MAP *tile : openNodes)
		{
			for (MAP *adjacentTile : getAdjacentTiles(tile))
			{
				// sea or friendly base
				
				if (!(is_ocean(adjacentTile) || isFriendlyBaseAt(adjacentTile, aiFactionId)))
					continue;
				
				if (sharedSeas.at(adjacentTile - *MapTiles) == false)
				{
					sharedSeas.at(adjacentTile - *MapTiles) = true;
					newOpenNodes.push_back(adjacentTile);
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
}

double getVehicleApproachTime(int vehicleId, MAP const *dst)
{
	VEH *vehicle = &Vehs[vehicleId];
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	return getUnitApproachTime(vehicle->faction_id, vehicle->unit_id, vehicleTile, dst);
}
double getVehicleApproachTime(int vehicleId, MAP const *org, MAP const *dst)
{
	VEH *vehicle = &Vehs[vehicleId];
	return getUnitApproachTime(vehicle->faction_id, vehicle->unit_id, org, dst);
}
// the approach time as the landmarks and the direct formulas give it
// the estimate to the nearest of dsts; aircraft have one destination
static double getUnitEstimatedApproachTime(int factionId, int unitId, int unitSpeed, MovementType movementType, MAP const* org, std::vector<MAP const *> const &dsts)
{
	UNIT *unit = &Units[unitId];
	
	switch (unit->chassis_id)
	{
	case CHS_GRAVSHIP:
		return getGravshipTravelTime(unitSpeed, org, dsts.front());
	case CHS_NEEDLEJET:
	case CHS_COPTER:
	case CHS_MISSILE:
		return getRangedAirTravelTime(factionId, unit->chassis_id, unitSpeed, org, dsts.front());
	case CHS_CRUISER:
	case CHS_FOIL:
		return getSeaLApproachTime(factionId, movementType, unitSpeed, org, dsts);
	case CHS_HOVERTANK:
	case CHS_SPEEDER:
	case CHS_INFANTRY:
	{
		// the landmarks never measure more than the true time: the coefficient corrects their average error
		
		double approachTime = getLandLApproachTime(factionId, getRouteMap(factionId).landTransportedClusters, getRouteMap(factionId).landLandmarks, movementType, unitSpeed, org, dsts);
		return approachTime == INF ? INF : TRANSPORTED_LANDMARK_COEFFICIENT * approachTime;
		
	}
	}
	
	return INF;
	
}

/*
The tiles a unit comes to when it approaches dst: the tile itself or, when a surface unit approaches a base or a unit unfriendly to it,
the tiles next to it that it can stand on to attack from. A land unit does not attack from the sea.
*/
static std::vector<MAP const *> getApproachTiles(int factionId, int unitId, MAP const* dst)
{
	TileInfo &dstTileInfo = aiData.getTileInfo(dst);
	int triad = Units[unitId].triad();
	
	if (triad == TRIAD_AIR || !dstTileInfo.blocks.at(factionId))
		return {dst};
	
	bool landOnly = triad == TRIAD_LAND;
	
	std::vector<MAP const *> approachTiles;
	for (TileInfo *adjacentTileInfo : dstTileInfo.adjacentTileInfos)
	{
		if (landOnly && adjacentTileInfo->ocean)
			continue;
		
		approachTiles.push_back(adjacentTileInfo->tile);
		
	}
	
	return approachTiles;
	
}

/*
A* over the same ground as the landmarks, for the short times they are too rough for:
the terrain and the transports of the faction; unfriendly bases and vehicles stop nothing, they slow the way down (impediments).
approachTiles: dst or the tiles next to it (getApproachTiles), the nearest of them counts.
landOnly: a land unit of the player faction walks, it takes no transport.
INF if there is no way or it takes longer than maxTime.
*/
static double getATravelTime(int factionId, MovementType movementType, int unitSpeed, MAP const* org, MAP const* dst, std::vector<MAP const *> const &approachTiles, bool landOnly, double maxTime)
{
	Profiling::start("- getATravelTime");
	
	bool seaUnit = movementType >= SEA_MOVEMENT_TYPE_FIRST && movementType <= SEA_MOVEMENT_TYPE_LAST;
	RouteMap &routeMap = getRouteMap(factionId);
	std::vector<int> &clusters = seaUnit ? routeMap.seaClusters : landOnly ? aiFactionMovementInfo.landClusters : routeMap.landTransportedClusters;
	ImpedimentField &impediments = routeMap.impediments;
	int transportSpeed = aiData.factionInfos.at(factionId).bestSeaTransportUnitSpeed;
	
	int orgIndex = org - *MapTiles;
	int cluster = clusters.at(orgIndex);
	
	double unitTurnCost = static_cast<double>(Rules->move_rate_roads * unitSpeed);
	double approachTime = INF;
	
	robin_hood::unordered_flat_set<int> goalTileIndexes;
	for (MAP const *approachTile : approachTiles)
	{
		int approachTileIndex = approachTile - *MapTiles;
		
		if (cluster != -1 && clusters.at(approachTileIndex) == cluster)
		{
			goalTileIndexes.insert(approachTileIndex);
		}
		
	}
	
	// the approach tiles are next to dst unless dst itself is the one
	double goalDistance = approachTiles.size() == 1 && approachTiles.front() == dst ? 0.0 : 1.0;
	// the guess of the time left: a move for a tile at sea, a few road steps for a tile on land
	// a guess of a whole move on land stops at a straight way before a road around it is tried
	double guessTileCost = seaUnit ? 1.0 : std::min(1.0, A_GUESS_ROAD_STEPS / static_cast<double>(Rules->move_rate_roads));
	auto getRemainingTime = [&](MAP const *tile) { return guessTileCost * std::max(0.0, getRouteVectorDistance(tile, dst) - goalDistance) / static_cast<double>(unitSpeed); };
	
	robin_hood::unordered_flat_map<int, double> travelTimes;
	std::priority_queue<FValue, std::vector<FValue>, FValueComparator> openNodes;
	
	if (!goalTileIndexes.empty())
	{
		travelTimes[orgIndex] = 0.0;
		openNodes.push({orgIndex, getRemainingTime(org)});
	}
	
	while (!openNodes.empty())
	{
		int currentTileIndex = openNodes.top().tileIndex;
		openNodes.pop();
		
		double currentTileTravelTime = travelTimes.at(currentTileIndex);
		
		if (goalTileIndexes.find(currentTileIndex) != goalTileIndexes.end())
		{
			approachTime = currentTileTravelTime;
			break;
		}
		
		TileInfo &currentTileInfo = aiData.getTileInfo(currentTileIndex);
		
		for (TileTransit &tileTransit : currentTileInfo.tileTransits)
		{
			TileInfo &adjacentTileInfo = *tileTransit.tileInfo;
			int adjacentTileIndex = adjacentTileInfo.index;
			
			if (clusters.at(adjacentTileIndex) != cluster)
				continue;
			
			// the step costs are those of the landmarks
			
			double impediment = impediments.getStepCost(currentTileIndex, adjacentTileIndex);
			double stepTime;
			
			if (seaUnit || (!currentTileInfo.ocean && !adjacentTileInfo.ocean))
			{
				int hexCost = tileTransit.averageHexCosts.at(movementType);
				if (hexCost == -1)
					continue;
				
				stepTime = (static_cast<double>(hexCost) + impediment) / unitTurnCost;
				
			}
			else if (currentTileInfo.ocean && adjacentTileInfo.ocean)
			{
				int hexCost = tileTransit.averageHexCosts.at(MT_SEA);
				if (hexCost == -1 || transportSpeed <= 0)
					continue;
				
				stepTime = (static_cast<double>(hexCost) + impediment) / static_cast<double>(Rules->move_rate_roads * transportSpeed);
				
			}
			else
			{
				// half of the wait for a transport is paid entering the sea and half leaving it
				
				double waitTime = 0.5 * routeMap.seaTransportWaitTimes.at(adjacentTileInfo.ocean ? adjacentTileIndex : currentTileIndex);
				if (waitTime == INF)
					continue;
				
				stepTime = waitTime + (static_cast<double>(Rules->move_rate_roads) + impediment) / unitTurnCost;
				
			}
			
			double travelTime = currentTileTravelTime + stepTime;
			
			if (travelTime > maxTime)
				continue;
			
			if (travelTimes.find(adjacentTileIndex) == travelTimes.end() || travelTime < travelTimes.at(adjacentTileIndex))
			{
				travelTimes[adjacentTileIndex] = travelTime;
				openNodes.push({adjacentTileIndex, travelTime + getRemainingTime(adjacentTileInfo.tile)});
			}
			
		}
		
	}
	
	Profiling::stop("- getATravelTime");
	return approachTime;
	
}

/*
The one way every travel time is found, for the player faction and for the other ones alike:
1. the tiles the unit comes to: dst or the tiles next to it (getApproachTiles);
2. the landmarks (surface units) or the range (air units) over the map data of the unit's faction;
3. A* over the same map data for the short times, which the landmarks are too rough for.
Unfriendly units never close a way, they price it (impediments).
INF: there is no way by the terrain, the transports or the airbases.
*/
static double getRouteTravelTime(int factionId, int unitId, int unitSpeed, MAP const* org, MAP const* dst)
{
	if (unitSpeed <= 0)
		return INF;
	
	Profiling::start("- getRouteTravelTime");
	
	UNIT *unit = &Units[unitId];
	MovementType basicMovementType = getUnitBasicMovementType(factionId, unitId);
	MovementType movementType = getUnitMovementType(factionId, unitId);
	
	// every computed answer is cached, whether it comes from the landmarks or from A*
	
	long long cacheKey = getUnitTravelTimeCacheKey(factionId, movementType, unit->chassis_id, unitSpeed, org, dst);
	
	robin_hood::unordered_flat_map<long long, double>::const_iterator cachedTimeIterator = cachedUnitTravelTimes.find(cacheKey);
	if (cachedTimeIterator != cachedUnitTravelTimes.end())
	{
		Profiling::stop("- getRouteTravelTime");
		return cachedTimeIterator->second;
	}
	
	// approximate time to the nearest of the approach tiles
	
	std::vector<MAP const *> approachTiles = getApproachTiles(factionId, unitId, dst);
	
	double travelTime = approachTiles.empty() ? INF : getUnitEstimatedApproachTime(factionId, unitId, unitSpeed, basicMovementType, org, approachTiles);

	// a land unit coming from outside the screen cell of the destination pays half the fee on the way in:
	// the destination is what it comes for, only the cells it goes through screen it

	double screenCellEntryTime = 0.0;

	if (unit->triad() == TRIAD_LAND)
	{
		ImpedimentField const &impediments = getRouteMap(factionId).impediments;

		if (!impediments.screenCells.empty())
		{
			int dstCell = impediments.screenCells.at(dst - *MapTiles);

			if (dstCell != -1 && impediments.screenCells.at(org - *MapTiles) != dstCell)
			{
				screenCellEntryTime = impediments.screenCellBorderCost / static_cast<double>(Rules->move_rate_roads * unitSpeed);
			}

		}

	}

	if (travelTime != INF)
	{
		travelTime = std::max(0.0, travelTime - screenCellEntryTime);
	}

	// the landmarks are too rough for short ways

	double aThreshold = factionId == aiFactionId ? A_TRAVEL_TIME_THRESHOLD : A_APPROACH_TIME_THRESHOLD;

	if (unit->triad() != TRIAD_AIR && travelTime < aThreshold)
	{
		double aTravelTime = getATravelTime(factionId, movementType, unitSpeed, org, dst, approachTiles, false, INF);

		if (aTravelTime != INF)
		{
			travelTime = std::max(0.0, aTravelTime - screenCellEntryTime);
		}

	}
	
	cachedUnitTravelTimes[cacheKey] = travelTime;
	
	Profiling::stop("- getRouteTravelTime");
	return travelTime;
	
}

double getUnitApproachTime(int  factionId, int  unitId, MAP const* org, MAP const* dst)
{
	return getRouteTravelTime(factionId, unitId, getUnitSpeed(factionId, unitId), org, dst);
}

double getGravshipTravelTime(int vechicleSpeed, MAP const* org, MAP const* dst)
{
	assert(vechicleSpeed > 0);
	
	// approach time
	
	int range = getRange(org, dst);

	return static_cast<double>(range) / static_cast<double>(vechicleSpeed);

}

double getRangedAirTravelTime(int factionId, int chassisId, int unitSpeed, MAP const* org, MAP const* dst)
{
	assert(chassisId == CHS_NEEDLEJET || chassisId == CHS_COPTER || chassisId == CHS_MISSILE);
	assert(unitSpeed > 0);
	
	// same air cluster
	if (!isSameEnemyAirCluster(factionId, chassisId, unitSpeed, org, dst))
		return INF;
	
	// approach time
	int range = getRange(org, dst);
	double approachTime = RANGED_AIR_TRAVEL_TIME_COEFFICIENT * static_cast<double>(range) / static_cast<double>(unitSpeed);

	return approachTime;

}

double getSeaLApproachTime(int factionId, MovementType movementType, int unitSpeed, MAP const* org, std::vector<MAP const *> const &dsts)
{
	Profiling::start("- getSeaLApproachTime");
	
	assert(factionId >= 0 && factionId < MaxPlayerNum);
	assert(movementType >= SEA_MOVEMENT_TYPE_FIRST && movementType <= SEA_MOVEMENT_TYPE_LAST);
	assert(unitSpeed > 0);
	assert(isOnMap(org));
	
	RouteMap &routeMap = getRouteMap(factionId);
	std::vector<int> &clusters = routeMap.seaClusters;
	
	int seaMovementTypeIndex = movementType - SEA_MOVEMENT_TYPE_FIRST;
	
	int orgTileIndex = org - *MapTiles;
	
	int orgCluster = clusters.at(orgTileIndex);
	
	// destinations in the cluster of the origin
	
	std::array<int, ANGLE_COUNT> dstTileIndexes;
	int dstCount = 0;
	for (MAP const *dst : dsts)
	{
		assert(isOnMap(dst));
		assert(dstCount < ANGLE_COUNT);
		
		int dstTileIndex = dst - *MapTiles;
		if (orgCluster != -1 && clusters.at(dstTileIndex) == orgCluster)
		{
			dstTileIndexes.at(dstCount++) = dstTileIndex;
		}
		
	}
	
	if (dstCount == 0)
	{
		Profiling::stop("- getSeaLApproachTime");
		return INF;
	}
	
	// the largest landmark difference for each destination
	
	std::array<double, ANGLE_COUNT> maxLandmarkMovementCosts;
	maxLandmarkMovementCosts.fill(0.0);
	
	int landmarkCount = 0;
	
	for (SeaLandmark &landmark : routeMap.seaLandmarks.at(seaMovementTypeIndex))
	{
		int landmarkTileIndex = landmark.tileIndex;
		int landmarkCluster = clusters.at(landmarkTileIndex);
		
		// reachable landmark
		
		if (landmarkCluster == -1 || landmarkCluster != orgCluster)
			continue;
		
		// landmarkApproachTime
		
		double orgMovementCost = landmark.tileInfos.at(orgTileIndex).movementCost;
		
		for (int i = 0; i < dstCount; i++)
		{
			double landmarkMovementCost = abs(landmark.tileInfos.at(dstTileIndexes.at(i)).movementCost - orgMovementCost);
			maxLandmarkMovementCosts.at(i) = std::max(maxLandmarkMovementCosts.at(i), landmarkMovementCost);
		}
		
		landmarkCount++;
		
	}
	
	if (landmarkCount == 0)
	{
		debug("ERROR: no suitable landmark.\n");
		Profiling::stop("- getSeaLApproachTime");
		return INF;
	}

	double nearestMovementCost = *std::min_element(maxLandmarkMovementCosts.begin(), maxLandmarkMovementCosts.begin() + dstCount);
	double nearestTravelTime = nearestMovementCost / static_cast<double>(Rules->move_rate_roads * unitSpeed);

	Profiling::stop("- getSeaLApproachTime");
	return nearestTravelTime;

}

/*
The landmark time of a land unit between org and the nearest of dsts.
clusters, landLandmarks: the tiles the unit can get to from one another and the landmarks over them,
with the transports of the faction or over the land alone.
*/
double getLandLApproachTime(int factionId, std::vector<int> const &clusters, std::array<std::vector<LandLandmark>, BASIC_LAND_MOVEMENT_TYPE_COUNT> &landLandmarks, MovementType movementType, int unitSpeed, MAP const* org, std::vector<MAP const *> const &dsts)
{
	Profiling::start("- getLandLApproachTime");
	
	assert(factionId >= 0 && factionId < MaxPlayerNum);
	assert(movementType >= BASIC_LAND_MOVEMENT_TYPE_FIRST && movementType <= BASIC_LAND_MOVEMENT_TYPE_LAST);
	assert(unitSpeed > 0);
	assert(isOnMap(org));
	
	FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
	
	int landMovementTypeIndex = movementType - LAND_MOVEMENT_TYPE_FIRST;
	
	int orgTileIndex = org - *MapTiles;
	
	int orgCluster = clusters.at(orgTileIndex);
	
	// destinations in the cluster of the origin
	
	std::array<int, ANGLE_COUNT> dstTileIndexes;
	int dstCount = 0;
	for (MAP const *dst : dsts)
	{
		assert(isOnMap(dst));
		assert(dstCount < ANGLE_COUNT);
		
		int dstTileIndex = dst - *MapTiles;
		if (orgCluster != -1 && clusters.at(dstTileIndex) == orgCluster)
		{
			dstTileIndexes.at(dstCount++) = dstTileIndex;
		}
		
	}
	
	if (dstCount == 0)
	{
		Profiling::stop("- getLandLApproachTime");
		return INF;
	}
	
	// the time between a landmark and a tile; INF: the way takes a transport the faction does not have
	
	auto getLandmarkTravelTime = [&](LandLandmarkTileInfo const &tileInfo) -> double
	{
		double travelTime =
			+ tileInfo.seaTransportWaitTime
			+ tileInfo.landMovementCost / static_cast<double>(Rules->move_rate_roads * unitSpeed)
		;
		
		if (tileInfo.seaMovementCost > 0.0)
		{
			if (factionInfo.bestSeaTransportUnitSpeed <= 0)
			{
				debug("ERROR: bestSeaTransportUnitSpeed <= 0 AND seaMovementCost > 0.0.\n");
				return INF;
			}
			
			travelTime += tileInfo.seaMovementCost / static_cast<double>(Rules->move_rate_roads * factionInfo.bestSeaTransportUnitSpeed);
			
		}
		
		return travelTime;
		
	};
	
	// the largest landmark difference for each destination, negative until there is one
	
	std::array<double, ANGLE_COUNT> maxLandmarkTravelTimes;
	maxLandmarkTravelTimes.fill(-1.0);
	
	int landmarkCount = 0;
	
	for (LandLandmark &landmark : landLandmarks.at(landMovementTypeIndex))
	{
		int landmarkTileIndex = landmark.tileIndex;
		int landmarkCluster = clusters.at(landmarkTileIndex);
		
		// reachable landmark
		
		if (landmarkCluster == -1 || landmarkCluster != orgCluster)
			continue;
		
		// landmarkApproachTime
		
		double orgLandmarkTravelTime = getLandmarkTravelTime(landmark.tileInfos.at(orgTileIndex));
		if (orgLandmarkTravelTime == INF)
			continue;
		
		for (int i = 0; i < dstCount; i++)
		{
			double dstLandmarkTravelTime = getLandmarkTravelTime(landmark.tileInfos.at(dstTileIndexes.at(i)));
			if (dstLandmarkTravelTime == INF)
				continue;
			
			maxLandmarkTravelTimes.at(i) = std::max(maxLandmarkTravelTimes.at(i), abs(dstLandmarkTravelTime - orgLandmarkTravelTime));
			
		}
		
		landmarkCount++;
		
	}
	
	if (landmarkCount == 0)
	{
		debug("ERROR: no suitable landmark.\n");
		Profiling::stop("- getLandLApproachTime");
		return INF;
	}

	double nearestTravelTime = INF;
	for (int i = 0; i < dstCount; i++)
	{
		if (maxLandmarkTravelTimes.at(i) >= 0.0)
		{
			nearestTravelTime = std::min(nearestTravelTime, maxLandmarkTravelTimes.at(i));
		}
		
	}
	
	Profiling::stop("- getLandLApproachTime");
	return nearestTravelTime;
	
}

double getUnitTravelTime(int  factionId, int  unitId, int unitSpeed, MAP const* org, MAP const* dst)
{
	return getRouteTravelTime(factionId, unitId, unitSpeed, org, dst);
}

double getVehicleTravelTime(int vehicleId, MAP const *org, MAP const *dst)
{
	VEH &vehicle = Vehs[vehicleId];
	return getUnitTravelTime(vehicle.faction_id, vehicle.unit_id, getVehicleSpeed(vehicleId), org, dst);
}
double getVehicleTravelTime(int  vehicleId, MAP const* dst)
{
	return getVehicleTravelTime(vehicleId, getVehicleMapTile(vehicleId), dst);
}

/*
The time a land unit of the player faction takes to walk from org to dst with no transport,
found the way getRouteTravelTime finds its time: the landmarks over the land alone, A* for the short times.
INF: there is no way by land, or walking takes longer than maxTime.
*/
double getUnitLandTravelTime(int unitId, int unitSpeed, MAP const* org, MAP const* dst, double maxTime)
{
	assert(Units[unitId].triad() == TRIAD_LAND);
	
	if (unitSpeed <= 0)
		return INF;
	
	std::vector<MAP const *> approachTiles = getApproachTiles(aiFactionId, unitId, dst);
	
	if (approachTiles.empty())
		return INF;
	
	double travelTime = getLandLApproachTime
	(
		aiFactionId, aiFactionMovementInfo.landClusters, aiFactionMovementInfo.landOnlyLandmarks,
		getUnitBasicMovementType(aiFactionId, unitId), unitSpeed, org, approachTiles
	);
	
	if (travelTime < A_TRAVEL_TIME_THRESHOLD)
	{
		travelTime = getATravelTime(aiFactionId, getUnitMovementType(aiFactionId, unitId), unitSpeed, org, dst, approachTiles, true, maxTime);
	}
	
	return travelTime > maxTime ? INF : travelTime;
	
}
double getVehicleLandTravelTime(int vehicleId, MAP const* dst, double maxTime)
{
	return getUnitLandTravelTime(Vehs[vehicleId].unit_id, getVehicleSpeed(vehicleId), getVehicleMapTile(vehicleId), dst, maxTime);
}

//double getUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination)
//{
//	UNIT *unit = getUnit(unitId);
//	int chassisId = unit->chassis_id;
//	
//	if (speed <= 0)
//		return INF;
//	
//	double travelTime = INF;
//	
//	switch (chassisId)
//	{
//	case CHS_GRAVSHIP:
//		travelTime = getGravshipTravelTime(speed, org, dst, includeDestination);
//		break;
//	case CHS_NEEDLEJET:
//	case CHS_COPTER:
//	case CHS_MISSILE:
//		travelTime = getRangedAirTravelTime(aiFactionId, chassisId, speed, org, dst, includeDestination);
//		break;
//	case CHS_FOIL:
//	case CHS_CRUISER:
//		travelTime = getSeaUnitATravelTime(unitId, speed, org, dst, includeDestination);
//		break;
//	case CHS_INFANTRY:
//	case CHS_SPEEDER:
//	case CHS_HOVERTANK:
//		travelTime = getLandUnitATravelTime(unitId, speed, org, dst, includeDestination);
//		break;
//	}
//	
//	return travelTime;
//	
//}
//double getUnitATravelTime(int unitId, MAP *org, MAP *dst, bool attackDestination)
//{
//	int speed = getUnitSpeed(aiFactionId, unitId);
//	return getUnitATravelTime(unitId, speed, org, dst, includeDestination);
//}
//
//double getSeaUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination)
//{
//	MovementType movementType = getUnitMovementType(aiFactionId, unitId);
//	
//	// possible travel
//	
//	if (!isSameSeaCluster(org, dst))
//		return INF;
//	
//	// travelTime
//	
//	return getATravelTime(movementType, speed, org, dst, includeDestination);
//	
//}
//
//double getLandUnitATravelTime(int unitId, int speed, MAP *org, MAP *dst, bool attackDestination)
//{
//	MovementType movementType = getUnitMovementType(aiFactionId, unitId);
//	
//	// possible travel within land transported cluster
//	
//	if (!isSameLandTransportedCluster(org, dst))
//		return INF;
//	
//	// travelTime
//	
//	return getATravelTime(movementType, speed, org, dst, includeDestination);
//	
//}
//
//double getVehicleATravelTime(int vehicleId, MAP *origin, MAP *dst)
//{
//	VEH *vehicle = getVehicle(vehicleId);
//	int unitId = vehicle->unit_id;
//	int speed = getVehicleSpeed(vehicleId);
//	
//	return getUnitATravelTime(unitId, speed, origin, dst);
//	
//}
//
//double getVehicleATravelTime(int vehicleId, MAP *dst)
//{
//	MAP *vehicleTile = getVehicleMapTile(vehicleId);
//	
//	return getVehicleATravelTime(vehicleId, vehicleTile, dst);
//	
//}
//
// ============================================================
// Reachability
// ============================================================

/*
Whether a unit of the player faction can get from org to dst at all: by the terrain, the transports and the airbases.
Unfriendly units do not make a place unreachable: they price the way to it (getRouteTravelTime).
*/
bool isUnitDestinationReachable(int  unitId, MAP const* org, MAP const* dst)
{
	UNIT *unit = getUnit(unitId);
	int chassisId = unit->chassis_id;
	int speed = getUnitSpeed(aiFactionId, unitId);
	
	if (speed <= 0)
		return false;
	
	switch (chassisId)
	{
	case CHS_GRAVSHIP:
		return true;
	case CHS_NEEDLEJET:
	case CHS_COPTER:
	case CHS_MISSILE:
		return isSameAirCluster(chassisId, speed, org, dst);
	}
	
	// a surface unit comes to dst or next to it
	
	bool seaUnit = unit->triad() == TRIAD_SEA;
	
	for (MAP const *approachTile : getApproachTiles(aiFactionId, unitId, dst))
	{
		if (seaUnit ? isSameSeaCluster(org, approachTile) : isSameLandTransportedCluster(org, approachTile))
			return true;
	}
	
	return false;
	
}

bool isVehicleDestinationReachable(int  vehicleId, MAP const* org, MAP const* dst)
{
	VEH *vehicle = getVehicle(vehicleId);
	int unitId = vehicle->unit_id;
	
	return isUnitDestinationReachable(unitId, org, dst);
}

bool isVehicleDestinationReachable(int  vehicleId, MAP const* dst)
{
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	return isVehicleDestinationReachable(vehicleId, vehicleTile, dst);
}

// ============================================================
// Helper functions
// ============================================================

/**
Computes vector distance for path computation.
*/
double getRouteVectorDistance(MAP const* tile1, MAP const* tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int x1 = getX(tile1);
	int y1 = getY(tile1);
	int x2 = getX(tile2);
	int y2 = getY(tile2);
	
	int dx = abs(x1 - x2);
	int dy = abs(y1 - y2);

	if (!*MapToggleFlat)
	{
		if (dx > *MapHalfX)
		{
			dx = *MapAreaX - dx;
		}
	}
	
	return static_cast<double>(std::max(dx, dy) - ((((dx + dy) / 2) - std::min(dx, dy) + 1) / 2));
	
}

/**
Returns vehicle movement type.
Ignoring hovering unit ability.
*/
MovementType getUnitBasicMovementType(int factionId, int unitId)
{
	bool xenoempatyDome = isFactionHasProject(factionId, FAC_XENOEMPATHY_DOME);
	UNIT *unit = getUnit(unitId);
	int triad = unit->triad();
	
	MovementType movementType = MT_AIR;
	
	switch (triad)
	{
	case TRIAD_AIR:
		{
			movementType = MT_AIR;
		}
		break;
		
	case TRIAD_SEA:
		{
			bool native = xenoempatyDome || isNativeUnit(unitId);
			movementType = native ? MT_SEA_NATIVE : MT_SEA;
		}
		break;
		
	case TRIAD_LAND:
		{
			bool native = xenoempatyDome || isNativeUnit(unitId);
			movementType = native ? MT_LAND_NATIVE : MT_LAND;
		}
		break;
		
	}
	
	return movementType;
	
}

/**
Returns vehicle movement type.
*/
MovementType getUnitMovementType(int factionId, int unitId)
{
	UNIT &unit = Units[unitId];
	Faction &faction = Factions[factionId];
	
	MovementType movementType = getUnitBasicMovementType(factionId, unitId);
	
	switch (movementType)
	{
	case MT_LAND:
		{
			if (unit.chassis_id == CHS_HOVERTANK || has_abil(unitId, ABL_ANTIGRAV_STRUTS))
			{
				movementType = MT_LAND_HOVER;
			}
			else if (faction.SE_planet_pending >= 1 || isArtifactUnit(unitId) || isFormerUnit(unitId))
			{
				movementType = MT_LAND_EASY;
			}
		}
		break;
	case MT_LAND_NATIVE:
		{
			if (unit.chassis_id == CHS_HOVERTANK || has_abil(unitId, ABL_ANTIGRAV_STRUTS))
			{
				movementType = MT_LAND_NATIVE_HOVER;
			}
		}
		break;
	default:
		break;
	}
	
	return movementType;
	
}

MovementType getVehicleBasicMovementType(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	return getUnitBasicMovementType(vehicle->faction_id, vehicle->unit_id);
}

MovementType getVehicleMovementType(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	return getUnitMovementType(vehicle->faction_id, vehicle->unit_id);
}

int getAirCluster(int  chassisId, int  unitSpeed, MAP const* tile)
{
	assert(isOnMap(tile));

	int tileIndex = tile - *MapTiles;
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<int>>> const &airClusters = getRouteMap(aiFactionId).airClusters;

	if (airClusters.find(chassisId) == airClusters.end() || airClusters.at(chassisId).find(unitSpeed) == airClusters.at(chassisId).end())
	{
		populateUnitAirClusters(aiFactionId, chassisId, unitSpeed);
	}

	return airClusters.at(chassisId).at(unitSpeed).at(tileIndex);

}

int getUnitAirCluster(int unitId, MAP const *tile)
{
	UNIT &unit = Units[unitId];
	return getAirCluster(unit.chassis_id, unit.speed(), tile);
}

int getVehicleAirCluster(int vehicleId)
{
	return getAirCluster(getVehicle(vehicleId)->chassis_type(), getVehicleSpeed(vehicleId), getVehicleMapTile(vehicleId));
}

bool isSameAirCluster(int chassisId, int unitSpeed, MAP const* tile1, MAP const* tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1AirCluster = getAirCluster(chassisId, unitSpeed, tile1);
	int tile2AirCluster = getAirCluster(chassisId, unitSpeed, tile2);
	
	return tile1AirCluster != -1 && tile2AirCluster != -1 && tile1AirCluster == tile2AirCluster;
	
}

bool isVehicleSameAirCluster(int vehicleId, MAP const *dst)
{
	return isSameAirCluster(getVehicle(vehicleId)->chassis_type(), getVehicleSpeed(vehicleId), getVehicleMapTile(vehicleId), dst);
}

bool isMeleeAttackableFromAirCluster(int chassisId, int speed, MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	int originAirCluster = getAirCluster(chassisId, speed, origin);
	
	for (MAP *adjacentTile : getAdjacentTiles(target))
	{
		if (getAirCluster(chassisId, speed, adjacentTile) == originAirCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleMeleeAttackableFromAirCluster(int vehicleId, MAP const *target)
{
	return isMeleeAttackableFromAirCluster(getVehicle(vehicleId)->chassis_type(), getVehicleSpeed(vehicleId), getVehicleMapTile(vehicleId), target);
}

int getSeaCluster(MAP const* tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	return aiFactionMovementInfo.routeMap.seaClusters.at(tileIndex);
	
}

// the transportation of our faction in the sea
SeaTransportInfo getSeaTransportInfo(int seaCluster)
{
	auto &seaTransportInfos = aiFactionMovementInfo.routeMap.seaTransportInfos;
	auto iterator = seaTransportInfos.find(seaCluster);
	
	return iterator == seaTransportInfos.end() ? SeaTransportInfo() : iterator->second;
	
}

/*
How easily a land unit gets a place on a sea transport.
An artifact goes with the formers: aliens and rivals may take it while it lies outside of a base.
The same weight tells when the sea opens for the class (getSeaCrossingCoefficient) and how long the class may wait before production orders one more transport,
so a unit never waits for a transport production would not build for it.
*/
double getPassengerClassWeight(int unitId)
{
	return
		isColonyUnit(unitId) ? conf.ai_transport_class_weight_colony :
		isFormerUnit(unitId) || isArtifactUnit(unitId) ? conf.ai_transport_class_weight_former :
		conf.ai_transport_class_weight_other
	;
}

/*
The multiplier of the goal gain for crossing one sea.
It falls as a transport gets more expensive for the shipyards of the sea; 0 = the sea is closed for the unit.
The colonies always may go unless there is neither a transport nor a shipyard.
*/
static double getSeaCoefficient(int unitId, int seaCluster, double closingMargin)
{
	SeaTransportInfo seaTransportInfo = getSeaTransportInfo(seaCluster);
	
	if (seaTransportInfo.transportCount == 0 && seaTransportInfo.shipyardCount == 0)
		return 0.0;
	
	double closingTurns = conf.ai_transport_closing_turns * getPassengerClassWeight(unitId) * closingMargin;
	double coefficient = seaTransportInfo.transportCostTurns >= closingTurns ? 0.0 : 1.0 - seaTransportInfo.transportCostTurns / closingTurns;
	
	return isColonyUnit(unitId) ? std::max(conf.ai_transport_colony_min_coefficient, coefficient) : coefficient;
	
}

/*
The multiplier of the goal gain for crossing the seas between the tiles: the best sea both of them lie at, or one sea after another if there is none.
*/
static double getSeasCoefficient(int unitId, MAP const *origin, MAP const *destination, double closingMargin)
{
	std::map<int, std::set<int>> const &landmassSeas = aiFactionMovementInfo.routeMap.landmassSeas;
	
	auto getSeas = [&](MAP const *tile) -> std::set<int>
	{
		if (aiData.getTileInfo(tile).ocean)
			return {getSeaCluster(tile)};
		
		auto iterator = landmassSeas.find(tile->region);
		return iterator == landmassSeas.end() ? std::set<int>() : iterator->second;
		
	};
	
	std::set<int> originSeas = getSeas(origin);
	std::set<int> destinationSeas = getSeas(destination);
	
	double originCoefficient = 0.0;
	double destinationCoefficient = 0.0;
	double commonCoefficient = 0.0;
	
	for (int seaCluster : originSeas)
	{
		double coefficient = getSeaCoefficient(unitId, seaCluster, closingMargin);
		originCoefficient = std::max(originCoefficient, coefficient);
		
		if (destinationSeas.count(seaCluster) != 0)
		{
			commonCoefficient = std::max(commonCoefficient, coefficient);
		}
		
	}
	
	for (int seaCluster : destinationSeas)
	{
		destinationCoefficient = std::max(destinationCoefficient, getSeaCoefficient(unitId, seaCluster, closingMargin));
	}
	
	return std::max(commonCoefficient, originCoefficient * destinationCoefficient);
	
}

// whether a land unit cannot walk between the tiles
static bool isSeaCrossed(MAP const *origin, MAP const *destination)
{
	if (origin == destination)
		return false;
	
	if (aiData.getTileInfo(origin).ocean || aiData.getTileInfo(destination).ocean || origin->region != destination->region)
		return true;
	
	// a tile nobody can enter now has no cluster: it is approached from the same landmass
	
	int originLandCluster = getLandCluster(origin);
	int destinationLandCluster = getLandCluster(destination);
	return originLandCluster != -1 && destinationLandCluster != -1 && originLandCluster != destinationLandCluster;
	
}

/*
The multiplier of the gain of a goal a unit needs a sea transport for, 1 if it does not need one.
*/
double getUnitSeaCrossingCoefficient(int unitId, MAP const *origin, MAP const *destination)
{
	if (getUnit(unitId)->triad() != TRIAD_LAND || !isSeaCrossed(origin, destination))
		return 1.0;
	
	return getSeasCoefficient(unitId, origin, destination, 1.0);
	
}

/*
Same for the existing vehicle.
A vehicle on board finishes its trip, and the one on its way to the destination already keeps it a little longer when the sea is about to close.
*/
double getVehicleSeaCrossingCoefficient(int vehicleId, MAP const *destination)
{
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	if (vehicle->triad() != TRIAD_LAND || !isSeaCrossed(vehicleTile, destination) || getVehicleTransportId(vehicleId) != -1)
		return 1.0;
	
	return getSeasCoefficient(vehicle->unit_id, vehicleTile, destination, getVehicleTarget(vehicleId) == destination ? 1.25 : 1.0);
	
}

/*
Whether a goal of a combat unit (defense, pod, hunt) that needs a sea transport is too far to be taken.
Such goals are always replaced by others on a long way, so the unit would only occupy the transport; a local goal substitutes them.
The travel time includes the wait for the transport.
*/
bool isUnitSeaGoalTooFar(int unitId, MAP const *origin, MAP const *destination, double travelTime)
{
	return getUnit(unitId)->triad() == TRIAD_LAND && isSeaCrossed(origin, destination) && travelTime > conf.ai_transport_combat_goal_time;
}

/*
Same for the existing vehicle.
Any goal of a vehicle on board needs the transport. A vehicle on its way to the destination keeps it a little longer.
*/
bool isVehicleSeaGoalTooFar(int vehicleId, MAP const *destination, double travelTime)
{
	VEH *vehicle = getVehicle(vehicleId);
	
	if (vehicle->triad() != TRIAD_LAND || (getVehicleTransportId(vehicleId) == -1 && !isSeaCrossed(getVehicleMapTile(vehicleId), destination)))
		return false;
	
	return travelTime > conf.ai_transport_combat_goal_time * (getVehicleTarget(vehicleId) == destination ? 1.25 : 1.0);
	
}

/*
Whether the vehicle may take a sea transport to a destination it can walk to.
*/
bool isSeaOpenForVehicle(int vehicleId, MAP const *destination)
{
	return getSeasCoefficient(getVehicle(vehicleId)->unit_id, getVehicleMapTile(vehicleId), destination, getVehicleTarget(vehicleId) == destination ? 1.25 : 1.0) > 0.0;
}

int getVehicleSeaCluster(int vehicleId)
{
	return(getSeaCluster(getVehicleMapTile(vehicleId)));
}

int getBaseSeaCluster(MAP const *baseTile)
{
	int baseSeaCluster = -1;
	
	for (MAP *rangeTile : getRangeTiles(baseTile, 1, true))
	{
		int seaCluster = getSeaCluster(rangeTile);
		if (seaCluster == -1)
			continue;
		
		baseSeaCluster = seaCluster;
		break;
		
	}
	
	return baseSeaCluster;
	
}

bool isSameSeaCluster(int  tile1SeaCluster, MAP const *tile2)
{
	assert(isOnMap(tile2));
	
	int tile2SeaCluster = getSeaCluster(tile2);
	
	return tile1SeaCluster != -1 && tile2SeaCluster != -1 && tile1SeaCluster == tile2SeaCluster;
	
}

bool isSameSeaCluster(MAP const* tile1, MAP const* tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1SeaCluster = getSeaCluster(tile1);
	int tile2SeaCluster = getSeaCluster(tile2);
	
	return tile1SeaCluster != -1 && tile2SeaCluster != -1 && tile1SeaCluster == tile2SeaCluster;
	
}

bool isVehicleSameSeaCluster(int  vehicleId, MAP const *dst)
{
	return(isSameSeaCluster(getVehicleMapTile(vehicleId), dst));
}

bool isMeleeAttackableFromSeaCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	int originSeaCluster = getSeaCluster(origin);
	
	for (MAP *adjacentTile : getAdjacentTiles(target))
	{
		if (getSeaCluster(adjacentTile) == originSeaCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleMeleeAttackableFromSeaCluster(int  vehicleId, MAP const* target)
{
	return isMeleeAttackableFromSeaCluster(getVehicleMapTile(vehicleId), target);
}

bool isArtilleryAttackableFromSeaCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	int originSeaCluster = getSeaCluster(origin);
	
	for (TileInfo *rangeTileInfo : targetTileInfo.range2NoCenterTileInfos)
	{
		if (getSeaCluster(rangeTileInfo->tile) == originSeaCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleArtilleryAttackableFromSeaCluster(int  vehicleId, MAP const* target)
{
	return isArtilleryAttackableFromSeaCluster(getVehicleMapTile(vehicleId), target);
}

int getLandCluster(MAP const* tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	return aiFactionMovementInfo.landClusters.at(tileIndex);
	
}

int getVehicleLandCluster(int  vehicleId)
{
	return(getLandCluster(getVehicleMapTile(vehicleId)));
}

bool isSameLandCluster(MAP const *tile1, MAP const *tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1LandCluster = getLandCluster(tile1);
	int tile2LandCluster = getLandCluster(tile2);
	
	return tile1LandCluster != -1 && tile2LandCluster != -1 && tile1LandCluster == tile2LandCluster;
	
}

bool isVehicleSameLandCluster(int  vehicleId, MAP const *dst)
{
	return(isSameLandCluster(getVehicleMapTile(vehicleId), dst));
}

bool isMeleeAttackableFromLandCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	int originLandCluster = getLandCluster(origin);
	
	for (MAP *adjacentTile : getAdjacentTiles(target))
	{
		if (getLandCluster(adjacentTile) == originLandCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleMeleeAttackableFromLandCluster(int  vehicleId, MAP const* target)
{
	return isMeleeAttackableFromLandCluster(getVehicleMapTile(vehicleId), target);
}

bool isArtilleryAttackableFromLandCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	int originLandCluster = getLandCluster(origin);
	
	for (TileInfo *targetTileInfo : targetTileInfo.range2NoCenterTileInfos)
	{
		if (getLandCluster(targetTileInfo->tile) == originLandCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleArtilleryAttackableFromLandCluster(int  vehicleId, MAP const* target)
{
	return isArtilleryAttackableFromLandCluster(getVehicleMapTile(vehicleId), target);
}

int getLandTransportedCluster(MAP const* tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	return aiFactionMovementInfo.routeMap.landTransportedClusters.at(tileIndex);
	
}

int getVehicleLandTransportedCluster(int  vehicleId)
{
	return(getLandTransportedCluster(getVehicleMapTile(vehicleId)));
}

bool isSameLandTransportedCluster(MAP const* tile1, MAP const* tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1LandTransportedCluster = getLandTransportedCluster(tile1);
	int tile2LandTransportedCluster = getLandTransportedCluster(tile2);
	
	return tile1LandTransportedCluster != -1 && tile2LandTransportedCluster != -1 && tile1LandTransportedCluster == tile2LandTransportedCluster;
	
}

bool isVehicleSameLandTransportedCluster(int  vehicleId, MAP const *dst)
{
	return(isSameLandTransportedCluster(getVehicleMapTile(vehicleId), dst));
}

bool isMeleeAttackableFromLandTransportedCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	int originLandTransportedCluster = getLandTransportedCluster(origin);
	
	for (MAP *adjacentTile : getAdjacentTiles(target))
	{
		if (getLandTransportedCluster(adjacentTile) == originLandTransportedCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleMeleeAttackableFromLandTransportedCluster(int  vehicleId, MAP const* target)
{
	return isMeleeAttackableFromLandTransportedCluster(getVehicleMapTile(vehicleId), target);
}

bool isArtilleryAttackableFromLandTransportedCluster(MAP const* origin, MAP const* target)
{
	assert(isOnMap(origin));
	assert(isOnMap(target));
	
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	int originLandTransportedCluster = getLandTransportedCluster(origin);
	
	for (TileInfo *targetTileInfo : targetTileInfo.range2NoCenterTileInfos)
	{
		if (getLandTransportedCluster(targetTileInfo->tile) == originLandTransportedCluster)
			return true;
	}
	
	return false;
	
}

bool isVehicleArtilleryAttackableFromLandTransportedCluster(int  vehicleId, MAP const* target)
{
	return isArtilleryAttackableFromLandTransportedCluster(getVehicleMapTile(vehicleId), target);
}

/**
Gets cluster based on surface type.
*/
int getCluster(MAP const* tile)
{
	assert(isOnMap(tile));
	
	TileInfo &tileInfo = aiData.getTileInfo(tile);
	
	return (tileInfo.ocean ? getSeaCluster(tile) : getLandCluster(tile));
	
}

/**
Gets vehicle cluster based on triad.
*/
int getVehicleCluster(int  vehicleId)
{
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	int triad = vehicle->triad();
	
	int cluster = -1;
	
	switch (triad)
	{
	case TRIAD_SEA:
		cluster = getSeaCluster(vehicleTile);
		break;
		
	case TRIAD_LAND:
		cluster = getLandCluster(vehicleTile);
		break;
		
	}
	
	return cluster;
	
}

std::vector<Transfer> &getTransfers(int  landCluster, int  seaCluster)
{
	return aiFactionMovementInfo.transfers[landCluster][seaCluster];
}

std::vector<Transfer> &getOceanBaseTransfers(MAP  *baseTile)
{
	return aiFactionMovementInfo.oceanBaseTransfers[baseTile];
}

robin_hood::unordered_flat_set<int> &getConnectedClusters(int  cluster)
{
	return aiFactionMovementInfo.connectedClusters[cluster];
}

robin_hood::unordered_flat_set<int> &getConnectedSeaClusters(MAP  *landTile)
{
	int landCluster = getLandCluster(landTile);
	return getConnectedClusters(landCluster);
}

robin_hood::unordered_flat_set<int> &getConnectedLandClusters(MAP  *seaTile)
{
	int seaCluster = getSeaCluster(seaTile);
	return getConnectedClusters(seaCluster);
}

robin_hood::unordered_flat_set<int> &getFirstConnectedClusters(int  originCluster, int  dstCluster)
{
	return aiFactionMovementInfo.firstConnectedClusters[originCluster][dstCluster];
}

robin_hood::unordered_flat_set<int> &getFirstConnectedClusters(MAP  *origin, MAP  *dst)
{
	int originCluster = getCluster(origin);
	int dstCluster = getCluster(dst);
	
	return getFirstConnectedClusters(originCluster, dstCluster);
}

int getEnemyAirCluster(int  factionId, int  chassisId, int  speed, MAP const *tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_map<int, std::vector<int>>> &airClusters = getRouteMap(factionId).airClusters;
	
	// compute on demand
	
	if (airClusters.find(chassisId) == airClusters.end() || airClusters.at(chassisId).find(speed) == airClusters.at(chassisId).end())
	{
		populateUnitAirClusters(factionId, chassisId, speed);
	}
	
	// safely return -1 if out of range
	
	if (!(tileIndex >= 0 && tileIndex < static_cast<int>(airClusters.at(chassisId).at(speed).size())))
	{
		debug("ERROR: airCluster tile index out of range: factionId=%d chassisId=%d speed=%d tileIndex=%d\n", factionId, chassisId, speed, tileIndex);flushlog();
		return -1;
	}
	
	return airClusters.at(chassisId).at(speed).at(tileIndex);
	
}

bool isSameEnemyAirCluster(int factionId, int chassisId, int speed, MAP const *tile1, MAP const *tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1AirCluster = getEnemyAirCluster(factionId, chassisId, speed, tile1);
	int tile2AirCluster = getEnemyAirCluster(factionId, chassisId, speed, tile2);
	
	return tile1AirCluster != -1 && tile2AirCluster != -1 && tile1AirCluster == tile2AirCluster;
	
}

bool isSameEnemyAirCluster(int vehicleId, MAP const *tile2)
{
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	assert(isOnMap(tile2));
	
	VEH *vehicle = getVehicle(vehicleId);
	int factionId = vehicle->faction_id;
	int chassisId = vehicle->chassis_type();
	int speed = getVehicleSpeed(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	return isSameEnemyAirCluster(factionId, chassisId, speed, vehicleTile, tile2);
	
}

int getEnemySeaCluster(int factionId, MAP const *tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	return getRouteMap(factionId).seaClusters.at(tileIndex);
	
}

bool isSameEnemySeaCluster(int factionId, MAP const *tile1, MAP const *tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1SeaCluster = getEnemySeaCluster(factionId, tile1);
	int tile2SeaCluster = getEnemySeaCluster(factionId, tile2);
	
	return tile1SeaCluster != -1 && tile2SeaCluster != -1 && tile1SeaCluster == tile2SeaCluster;
	
}

bool isSameEnemySeaCluster(int vehicleId, MAP const *tile2)
{
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	assert(isOnMap(tile2));
	
	VEH &vehicle = Vehs[vehicleId];
	int factionId = vehicle.faction_id;
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	return isSameEnemySeaCluster(factionId, vehicleTile, tile2);
	
}

int getEnemyLandTransportedCluster(int factionId, MAP const *tile)
{
	assert(isOnMap(tile));
	
	int tileIndex = tile - *MapTiles;
	return getRouteMap(factionId).landTransportedClusters.at(tileIndex);
	
}

bool isSameEnemyLandTransportedCluster(int factionId, MAP const *tile1, MAP const *tile2)
{
	assert(isOnMap(tile1));
	assert(isOnMap(tile2));
	
	int tile1LandCluster = getEnemyLandTransportedCluster(factionId, tile1);
	int tile2LandCluster = getEnemyLandTransportedCluster(factionId, tile2);
	
	return tile1LandCluster != -1 && tile2LandCluster != -1 && tile1LandCluster == tile2LandCluster;
	
}

bool isSameEnemyLandTransportedCluster(int vehicleId, MAP const *tile2)
{
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	assert(isOnMap(tile2));
	
	VEH &vehicle = Vehs[vehicleId];
	int factionId = vehicle.faction_id;
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	return isSameEnemyLandTransportedCluster(factionId, vehicleTile, tile2);
	
}

bool isConnected(int cluster1, int cluster2)
{
	robin_hood::unordered_flat_map<int, robin_hood::unordered_flat_set<int>> &connectedClusters = aiFactionMovementInfo.connectedClusters;
	
	if (connectedClusters.find(cluster1) == connectedClusters.end())
		return false;
	
	if (connectedClusters.at(cluster1).find(cluster2) == connectedClusters.at(cluster1).end())
		return false;
	
	return true;
		
}

bool isSharedSea(MAP const* tile)
{
	return aiFactionMovementInfo.sharedSeas.at(tile - *MapTiles);
}

int getSeaClusterArea(int seaCluster)
{
	// no area for no cluster or a cluster that is not a sea one
	
	std::map<int, int> const &seaClusterAreas = aiFactionMovementInfo.seaClusterAreas;
	std::map<int, int>::const_iterator seaClusterAreaIterator = seaClusterAreas.find(seaCluster);
	
	return seaClusterAreaIterator == seaClusterAreas.end() ? 0 : seaClusterAreaIterator->second;
	
}

