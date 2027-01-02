#pragma GCC diagnostic ignored "-Wshadow"

#include "wtp_aiMove.h"

#include <algorithm>

#include "wtp_aiRoute.h"
#include "wtp_aiMoveArtifact.h"
#include "wtp_aiMoveCombat.h"
#include "wtp_aiMoveProbe.h"
#include "wtp_aiMoveColony.h"
#include "wtp_aiMoveFormer.h"
#include "wtp_aiMoveCrawler.h"
#include "wtp_aiMoveTransport.h"

/**
Generic vehicle move related functions.
*/

// SeaTransit

void SeaTransit::set(Transfer *_boardTransfer, Transfer *_unboardTransfer, double _travelTime)
{
	this->valid = true;
	this->boardTransfer = _boardTransfer;
	this->unboardTransfer = _unboardTransfer;
	this->travelTime = _travelTime;
}

void SeaTransit::copy(SeaTransit &seaTransit)
{
	this->boardTransfer = seaTransit.boardTransfer;
	this->unboardTransfer = seaTransit.unboardTransfer;
	this->travelTime = seaTransit.travelTime;
}

// AI functions

void moveStrategy()
{
	Profiling::start("moveStrategy", "strategy");
	
	debug("moveStrategy - %s\n", MFactions[aiFactionId].noun_faction);
	
	// vanilla fix for transport dropoff
	
	fixUndesiredTransportDropoff();
	
	moveArtifactStrategy();
	moveCombatStrategy();
	moveProbeStrategy();
	moveColonyStrategy();
	moveFormerStrategy();
	moveCrawlerStrategy();
	
	// transport
	
	moveTranportStrategy();
	
	// remember the final targets for the next turn
	
	for (int vehicleId : aiData.vehicleIds)
	{
		auto targetIterator = aiData.vehicleTargets.find(getVehicle(vehicleId)->pad_0);
		VehicleTarget vehicleTarget = targetIterator == aiData.vehicleTargets.end() ? VehicleTarget() : targetIterator->second;
		setVehicleTarget(vehicleId, vehicleTarget.tile, vehicleTarget.taskType);
	}
	
	Profiling::stop("moveStrategy");
	
}

/*
vanilla enemy_strategy clears up SENTRY/BOARD status from ground unit in land port
restore boarded units order back to SENTRY/BOARD so they be able to coninue transported
*/
void fixUndesiredTransportDropoff()
{
	Profiling::start("fixUndesiredTransportDropoff", "moveStrategy");
	
	for (int vehicleId : aiData.vehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);

		// verify transportVehicleId is set

		if (!((vehicle->state & VSTATE_IN_TRANSPORT) != 0 && vehicle->waypoint_y[0] == 0 && vehicle->waypoint_x[0] >= 0))
			continue;

		// get transportVehicleId

		int transportVehicleId = vehicle->waypoint_x[0];

		// verify transportVehicleId is within range

		if (!(transportVehicleId >= 0 && transportVehicleId < *VehCount))
			continue;

		// get transport vehicle

		VEH *transportVehicle = &(Vehs[transportVehicleId]);

		// verify transportVehicle is in same location

		if (!(transportVehicle->x == vehicle->x && transportVehicle->y == vehicle->y))
			continue;

		// restore status

		setVehicleOrder(vehicleId, ORDER_SENTRY_BOARD);

	}

	Profiling::stop("fixUndesiredTransportDropoff");
	
}

/*
AI transport picks up idle units from port
set their order to hold to prevent this
*/
void fixUndesiredTransportPickup()
{
	Profiling::start("fixUndesiredTransportPickup", "");
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		MAP *vehicleTile = getVehicleMapTile(vehicleId);
		
		// AI vehicle
		
		if (vehicle->faction_id != aiFactionId)
			continue;
		
		// verify vehicle is at own base
		
		if (!(vehicleTile->owner == aiFactionId && map_has_item(vehicleTile, BIT_BASE_IN_TILE)))
			continue;
		
		// verify vehicle is idle
		
		if (!(vehicle->order == ORDER_NONE))
			continue;
		
		// put vehicle on hold
		
		setVehicleOrder(vehicleId, ORDER_HOLD);
		
	}
	
	Profiling::stop("fixUndesiredTransportPickup");
	
}

/*
Top level AI enemy move entry point

Transporting land vehicles by sea transports idea.

- Land vehicle not on transport
Land vehicle moves wherever it wants regardless if destination is reachable.
Land vehicle waits ferry pickup when it is at ocean or at the coast and wants to get to another land region.

- Empty transport
Empty transport rushes to nearest higher priority vehicle waiting for ferry.
When at or next to awaiting land vehicle it stops and explicitly commands passenger to board.

- Land vehicle on transport
Land vehicle on transport is not controlled by this AI code.

- Loaded transport
Loaded transport selects highest priority passenger.
Loaded transport then request highest priority passenger to generate desired destination.
Loaded transport then computes unload location closest to passenger destination location.
When at or next unload location it stops and explicitly commands passenger to unboard to unload location.

*/
int finishVehicleTurn(int vehicleId)
{
	mod_veh_skip(vehicleId);
	return EM_DONE;
}

int carryOutVehicleOrder()
{
	return EM_SYNC;
}

int leaveVehicleForNow()
{
	return EM_DONE;
}

int lastEnemyMoveVehicleId = -1;
int lastEnemyMoveVehicleX = -1;
int lastEnemyMoveVehicleY = -1;
int enemyMoveVehicle(int vehicleId)
{
	debug("enemyMoveVehicle %s remaningMoves=%2d\n", getVehiclePad0LocationNameString(vehicleId), getVehicleRemainingMoves(vehicleId));

	VEH *vehicle = getVehicle(vehicleId);

	// a melee attack refused by the engine is dropped

	checkRefusedMeleeAttack(vehicleId);

	// fall over to default if vehicle did not move since last iteration
	
	if (vehicle->order == ORDER_MOVE_TO && vehicleId == lastEnemyMoveVehicleId && vehicle->x == lastEnemyMoveVehicleX && vehicle->y == lastEnemyMoveVehicleY)
	{
		return mod_enemy_move(vehicleId);
	}
	
	// set last values
	
	lastEnemyMoveVehicleId = vehicleId;
	lastEnemyMoveVehicleX = vehicle->x;
	lastEnemyMoveVehicleY = vehicle->y;
	
	// execute tasks: a task that has nothing to do removes itself and the next one takes over
	
	bool returnTaskSet = false;

	while (true)
	{
		Task * task = getTask(vehicleId);

		if (task == nullptr || task->type == TT_NONE)
		{
			// a copter does not stay in the field: it flies back to an airbase with the moves it has left

			if (!returnTaskSet && isCopterVehicle(vehicleId) && !getVehicleMapTile(vehicleId)->is_airbase())
			{
				returnTaskSet = true;
				setAirbaseReturnTask(vehicleId);
				continue;
			}

			// a defensive probe stays put: Thinker would send it away from the base it protects

			if (isDefensiveProbeVehicle(vehicleId))
			{
				setVehicleOrder(vehicleId, ORDER_HOLD);
				return finishVehicleTurn(vehicleId);
			}

			break;

		}
		
		int returnValue = task->execute();
		
		if (returnValue != EM_NEXT)
			return returnValue;
		
		// the vehicle has no moves left: it is done
		
		if (getVehicleRemainingMoves(vehicleId) <= 0)
			return leaveVehicleForNow();
		
	}
	
	// no more tasks: fall to default
	
	return mod_enemy_move(vehicleId);
	
}

/**
Creates tasks to transit vehicle to destination.
The destination is the final target of the vehicle: it is remembered even if the vehicle goes to a transport first.
Returns true on successful task creation.
*/
// pass copy
bool transitVehicle(Task  task)
{
	int vehicleId = task.getVehicleId();
	aiData.vehicleTargets[getVehicle(vehicleId)->pad_0] = {task.getDestination(), task.targetTaskType == TT_NONE ? task.type : task.targetTaskType};
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	MAP *destination = task.getDestination();

	if (destination == nullptr)
		return false;

	if constexpr (TRACE)
	{
		debug
		(
			"transitVehicle"
			" [%4d]"
			" %s->%s"
			"\n"
			, vehicleId
			, getLocationString(vehicleTile), getLocationString(destination)
		);
	}

	// vehicle is already at destination

	if (vehicleTile == destination)
	{
		if constexpr (TRACE)
		{
			debug("\tat destination\n");
		}
		setTask(task);
		return true;
	}

	// process triads

	bool success = false;

	// sea and air units do not need sophisticated transportation algorithms

	switch (vehicle->triad())
	{
	case TRIAD_AIR:
		{
			if constexpr (TRACE)
			{
				debug("\tair unit\n");
			}
			setTask(task);
			success = true;
		}
		break;

	case TRIAD_SEA:
		{
			if constexpr (TRACE)
			{
				debug("\tsea unit\n");
			}
			if (isSameSeaCluster(vehicleTile, destination))
			{
				if constexpr (TRACE)
				{
					debug("\t\tsame sea cluster\n");
				}
				setTask(task);
				success = true;
			}
			else
			{
				if constexpr (TRACE)
				{
					debug("\t\tdifferent sea cluster\n");
				}
				success = false;
			}
		}
		break;

	case TRIAD_LAND:
		success = transitLandVehicle(task);
		break;

	}

	return success;

}

/*
Whether the vehicle gets to the destination clearly sooner by sea than by walking.
The travel time is that of the best way, by land or by sea.
*/
static bool isFerryFaster(int vehicleId, MAP const *destination)
{
	if (!isSeaOpenForVehicle(vehicleId, destination))
		return false;
	
	double travelTime = getVehicleTravelTime(vehicleId, destination);
	
	if (travelTime == INF)
		return false;
	
	return getVehicleLandTravelTime(vehicleId, destination, FERRY_ADVANTAGE * travelTime) == INF;
	
}

// pass copy
/*
The land vehicle gets to the destination by a sea transport: it is on board or in the sea base, the destination is on another landmass or the sea is clearly faster.
*/
bool isFerryNeeded(int vehicleId, MAP const *destination)
{
	if (getVehicle(vehicleId)->triad() != TRIAD_LAND)
		return false;
	
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	if (getVehicleTransportId(vehicleId) != -1 || aiData.getVehicleTileInfo(vehicleId).ocean)
		return true;
	
	return !isSameLandCluster(vehicleTile, destination) || isFerryFaster(vehicleId, destination);
	
}

bool transitLandVehicle(Task task)
{
	int vehicleId = task.getVehicleId();
	MAP *destination = task.getDestination();
	
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	assert(destination >= *MapTiles && destination < *MapTiles + *MapAreaTiles);
	
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	TileInfo &vehicleTileInfo = aiData.getVehicleTileInfo(vehicleId);
	
	// land vehicle
	
	if (vehicle->triad() != TRIAD_LAND)
		return false;
	
	// valid destination
	
	if (destination == nullptr)
		return false;
	
	// transport
	
	int transportId = getVehicleTransportId(vehicleId);
	
	if (transportId != -1)
	{
		// sea transport
		
		if (!isSeaTransportVehicle(transportId))
			return false;
		
		// find dropoff transfer
		
		Transfer transfer = getOptimalDropoffTransfer(vehicleTile, destination, vehicleId, transportId);
		
		if (!transfer.valid())
			return false;
		
		// set unboarding task and add unload request
		
		setTask(Task(vehicleId, TT_UNBOARD, transfer.passengerStop));
		aiData.transportControl.addUnloadRequest(transportId, vehicleId, transfer.transportStop, transfer.passengerStop);
		
		return true;
		
	}
	
	// the vehicle is on the landmass of the destination: it walks unless the sea is clearly faster
	
	bool sameLandmass = !vehicleTileInfo.ocean && isSameLandCluster(vehicleTile, destination);
	
	if (sameLandmass && !isFerryFaster(vehicleId, destination))
	{
		setTask(task);
		return true;
	}
	else // requires transportation
	{
		// sometimes game may leave land vehicle in the water without transport - ignore this case
		
		if (!vehicleTileInfo.landAllowed)
			return false;
		
		// find pickup transfer
		
		Transfer transfer = getOptimalPickupTransfer(vehicleTile, destination);

		if (!transfer.valid())
		{
			// no ferry: the vehicle walks if it can
			
			if (sameLandmass)
			{
				setTask(task);
				return true;
			}
			
			return false;
			
		}
		
		// handle transit
		
		setTask(Task(vehicleId, TT_BOARD, transfer.passengerStop));
		
		// request transportation if the passenger reaches the stop this turn: the transport does not wait a turn for the request
		// a passenger further away does not ask for a transport yet, otherwise the transports travel for passengers that are far from ready
		
		double readyTime = vehicleTile == transfer.passengerStop ? 0.0 : getVehicleTravelTime(vehicleId, transfer.passengerStop);
		
		if (readyTime <= 1.0)
		{
			aiData.transportControl.transitRequests.emplace_back
			(
				vehicleId,
				transfer.transportStop,
				destination,
				task.priority,
				readyTime
			);
		}
		else if (readyTime != INF)
		{
			aiData.transportControl.upcomingRequests.emplace_back
			(
				vehicleId,
				transfer.transportStop,
				destination,
				task.priority,
				readyTime
			);
		}
		
		return true;
		
	}
	
	return false;
	
}

/**
Redistributes vehicle between bases to proportinally burden them with support.
*/
void balanceVehicleSupport()
{
	Profiling::start("balanceVehicleSupport", "");
	
	debug("balanceVehicleSupport - %s\n", aiMFaction->noun_faction);
	
	// find base with lowest/highest mineral surplus
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = getBase(baseId);
		
		// player faction base
		
		if (base->faction_id != aiFactionId)
			continue;
		
		int support = base->mineral_intake_2 - base->mineral_surplus;
		
		if (support > 0 && base->mineral_surplus <= 1)
		{
			// find vehicle to reassign
			
			int reassignVehicleId = -1;
			
			for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
			{
				VEH *vehicle = getVehicle(vehicleId);

				// exclude supply vehicles

				if (isSupplyVehicle(vehicleId))
					continue;

				// this home base
				
				if (vehicle->home_base_id != baseId)
					continue;
				
				reassignVehicleId = vehicleId;
				break;
				
			}
			
			// not found
			
			if (reassignVehicleId == -1)
				continue;
			
			// find base to reassign to
			
			for (int otherBaseId = 0; otherBaseId < *BaseCount; otherBaseId++)
			{
				BASE *otherBase = getBase(otherBaseId);
				
				// player faction base
				
				if (otherBase->faction_id != aiFactionId)
					continue;
				
				// exclude self
				
				if (otherBaseId == baseId)
					continue;
				
				// exclude project base
				
				if (isBaseBuildingProject(otherBaseId))
					continue;
				
				// compute relative support
				
				double otherBaseRelativeSupport = 1.0 - static_cast<double>(otherBase->mineral_surplus) / static_cast<double>(otherBase->mineral_intake_2);
				
				// check support/surplus
				
				if (otherBase->mineral_surplus >= 4 && otherBaseRelativeSupport < conf.ai_production_support_ratio)
				{
					// reassign

					getVehicle(reassignVehicleId)->home_base_id = static_cast<int16_t>(otherBaseId);
					
					// compute both bases
					
					Profiling::start("- balanceVehicleSupport - computeBase");
					computeBase(baseId, false);
					computeBase(otherBaseId, false);
					Profiling::stop("- balanceVehicleSupport - computeBase");
					
					// exit cycle
					
					break;
					
				}
				
			}
			
		}
		
	}
	
	Profiling::stop("balanceVehicleSupport");
	
}

// ==================================================
// enemy_move entry point
// ==================================================

/*
Modified vehicle movement.
*/
int aiEnemyMove( int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	
	int returnValue;
	
	// choose AI logic
	
	if (isWtpEnabledFaction(vehicle->faction_id))
	{
		// run WTP AI code for AI enabled factions
		
		Profiling::start("| enemyMoveVehicle");
		returnValue = enemyMoveVehicle(vehicleId);
		Profiling::stop("| enemyMoveVehicle");
		
	}
	else
	{
		// default
		
		Profiling::start("~ mod_enemy_move");
		returnValue = mod_enemy_move(vehicleId);
		Profiling::stop("~ mod_enemy_move");
		
	}
	
	// return
	
	return returnValue;
	
}

/*
Searches for allied base where vehicle can get into.
*/
MAP *getNearestFriendlyBase(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	int triad = vehicle->triad();
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	MAP *nearestBaseLocation = nullptr;
	
	// iterate bases
	
	int minRange = INT_MAX;
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = &(Bases[baseId]);
		MAP *baseTile = getBaseMapTile(baseId);
		
		// friendly base only
		
		if (!isFriendly(aiFactionId, base->faction_id))
			continue;
		
		// same cluster for surface vehicle
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			if (!isSameSeaCluster(vehicleTile, baseTile))
				continue;
			
			break;
			
		case TRIAD_LAND:
			
			if (!isSameLandCluster(vehicleTile, baseTile))
				continue;
			
			break;
			
		}
		
		int range = map_range(vehicle->x, vehicle->y, base->x, base->y);
		
		if (range < minRange)
		{
			nearestBaseLocation = baseTile;
			minRange = range;
		}
		
	}
	
	return nearestBaseLocation;
	
}

/*
Searches for nearest accessible monolith on non-enemy territory.
*/
MAP *getNearestMonolith(int x, int y, int triad)
{
	MAP *startingTile = getMapTile(x, y);
	bool ocean = is_ocean(startingTile);

	MAP *nearestMonolithLocation = nullptr;

	// search only for realm unit can move on

	if (!(triad == TRIAD_AIR || triad == (ocean ? TRIAD_SEA : TRIAD_LAND)))
		return nullptr;

	int minRange = INT_MAX;
	for (MAP* tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		int mapX = getX(tile);
		int mapY = getY(tile);

		// same region for non-air units

		if (triad != TRIAD_AIR && tile->region != startingTile->region)
			continue;

		// friendly territory only

		if (tile->owner != -1 && tile->owner != aiFactionId && isVendetta(tile->owner, aiFactionId))
			continue;

		// monolith

		if (!map_has_item(tile, BIT_MONOLITH))
			continue;

		int range = map_range(x, y, mapX, mapY);

		if (range < minRange)
		{
			nearestMonolithLocation = tile;
			minRange = range;
		}

	}

	return nearestMonolithLocation;

}

Transfer getOptimalPickupTransfer(MAP  *org, MAP  *dst)
{
	debug("getOptimalPickupTransfer %s -> %s\n", getLocationString(org), getLocationString(dst));
	
	TileInfo &orgTileInfo = aiData.getTileInfo(org);
	
	// populate available transfers
	
	std::vector<Transfer> transfers;
	
	if (orgTileInfo.ocean && orgTileInfo.base) // org is sea base
	{
		std::vector<Transfer> &oceanBaseTransfers = getOceanBaseTransfers(org);
		transfers.insert(transfers.end(), oceanBaseTransfers.begin(), oceanBaseTransfers.end());
		
	}
	else if (!orgTileInfo.ocean) // org is land
	{
		int orgCluster = getCluster(org);
		
		// to another landmass: the seas on the way to it; within the landmass: every sea it touches
		
		robin_hood::unordered_flat_set<int> &pickupSeaClusters = orgCluster == getCluster(dst) ? getConnectedClusters(orgCluster) : getFirstConnectedClusters(org, dst);
		
		for (int firstConnectedCluster : pickupSeaClusters)
		{
			std::vector<Transfer> &firstConnectedClusterTransfers = getTransfers(orgCluster, firstConnectedCluster);
			transfers.insert(transfers.end(), firstConnectedClusterTransfers.begin(), firstConnectedClusterTransfers.end());
		}
		
	}
	
	// select best transfer
	
	Transfer bestTransfer;
	int bestTransferTotalRange = INT_MAX;
	
	for (Transfer &transfer : transfers)
	{
		int passengerStopRange = getRange(org, transfer.passengerStop);
		int transportStopRange = getRange(transfer.transportStop, dst);
		int totalRange = passengerStopRange + transportStopRange;
		
		if (totalRange < bestTransferTotalRange)
		{
			bestTransfer = transfer;
			bestTransferTotalRange = totalRange;
		}
		
	}
	
	return bestTransfer;
	
}

Transfer getOptimalDropoffTransfer(MAP  *org, MAP  *dst, int  passengerVehicleId, int  transportVehicleId)
{
	return getOptimalDropoffTransferForSpeed(org, dst, passengerVehicleId, getVehicleSpeed(transportVehicleId));
}

/*
The transport is given by its speed only: it does not have to exist.
*/
Transfer getOptimalDropoffTransferForSpeed(MAP  *org, MAP  *dst, int  passengerVehicleId, int  transportSpeed)
{
	debug("getOptimalDropoffTransfer %s -> %s\n", getLocationString(org), getLocationString(dst));
	
	TileInfo &dstTileInfo = aiData.getTileInfo(dst);
	int passengerSpeed = getVehicleSpeed(passengerVehicleId);
	
	// populate available transfers
	
	std::vector<Transfer> transfers;
	
	if (isSameSeaCluster(org, dst) && dstTileInfo.ocean && dstTileInfo.base) // dst is in same sea cluster and dst is sea base
	{
		std::vector<Transfer> &oceanBaseTransfers = getOceanBaseTransfers(dst);
		transfers.insert(transfers.end(), oceanBaseTransfers.begin(), oceanBaseTransfers.end());
		
	}
	else // all other cases
	{
		// the origin is where the transport is: a port is a part of its sea
		
		int orgCluster = getSeaCluster(org);
		
		for (int firstConnectedCluster : getFirstConnectedClusters(orgCluster, getCluster(dst)))
		{
			std::vector<Transfer> &firstConnectedClusterTransfers = getTransfers(firstConnectedCluster, orgCluster);
			transfers.insert(transfers.end(), firstConnectedClusterTransfers.begin(), firstConnectedClusterTransfers.end());
		}
		
	}
	
	// select best transfer
	
	Transfer bestTransfer;
	double bestTransferTotalTravelTime = DBL_MAX;
	
	for (Transfer &transfer : transfers)
	{
		// range to corresponding stops
		
		int transportStopRange = getRange(org, transfer.transportStop);
		int passengerStopRange = getRange(transfer.passengerStop, dst);
		
		// estimated travel time
		
		double transportTravelTime = static_cast<double>(transportStopRange) / static_cast<double>(transportSpeed);
		double passengerTravelTime = static_cast<double>(passengerStopRange) / static_cast<double>(passengerSpeed);
		
		double totalTravelTime = transportTravelTime + passengerTravelTime;
		
		if (totalTravelTime < bestTransferTotalTravelTime)
		{
			bestTransfer = transfer;
			bestTransferTotalTravelTime = totalTravelTime;
		}
		
		debug
		(
			"\t%s -> %s"
			" transportStopRange=%3d"
			" passengerStopRange=%3d"
			" transportTravelTime=%5.2f"
			" passengerTravelTime=%5.2f"
			" totalTravelTime=%5.2f"
			"\n"
			, getLocationString(transfer.transportStop), getLocationString(transfer.passengerStop)
			, transportStopRange
			, passengerStopRange
			, transportTravelTime
			, passengerTravelTime
			, totalTravelTime
		);
		
	}
	
	return bestTransfer;
	
}

/**
Searches for item closest to origin within given realm withing given range.
realm: 0 = land, 1 = ocean, 2 = both
Ignore blocked locations and warzones if requested.
factionId = aiFactionId
*/
MapDoubleValue findClosestMonolith(int vehicleId, int maxSearchRange, bool avoidWarzone)
{
	Profiling::start("- findClosestMonolith");
	
	VEH *vehicle = getVehicle(vehicleId);
	int triad = vehicle->triad();
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	
	MAP const *closestMonolith = nullptr;
	double closestMonolithTravelTime = INF;
	
	for (MAP const *tile : aiData.monoliths)
	{
		TileInfo &tileInfo = aiData.getTileInfo(tile);
		int range = getRange(vehicleTile, tile);
		
		if (range > maxSearchRange)
			continue;

		// corresponding realm
		
		if ((triad == TRIAD_LAND && !tileInfo.land) || (triad == TRIAD_SEA && !tileInfo.ocean))
			continue;
		
		// item
		
		if (!map_has_item(tile, BIT_MONOLITH))
			continue;
		
		// exclude blocked location
		
		if (tileInfo.blocks.at(aiFactionId))
			continue;
		
		// exclude warzone if requested
		
		if (avoidWarzone && isWarzone(const_cast<MAP *>(tile)))
			continue;
		
		// get travel time
		
		double travelTime = getVehicleTravelTime(vehicleId, tile);
		if (travelTime == INF)
			continue;
		
		// update best
		
		if (travelTime < closestMonolithTravelTime)
		{
			closestMonolith = tile;
			closestMonolithTravelTime = travelTime;
		}
		
	}
	
	Profiling::stop("- findClosestMonolith");
	return {const_cast<MAP *>(closestMonolith), closestMonolithTravelTime};
	
}

/*
Searches for closest friendly base or not blocked bunker.
If none found, searches for any closest safe location (from unfriendly or hostile).
*/
MAP *getSafeLocation(int vehicleId, bool unfriendly)
{
	Profiling::start("- getSafeLocation");
	
	VEH &vehicle = Vehs[vehicleId];
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	int triad = vehicle.triad();
	
	// artifact or colony
	
	if (!(isArtifactVehicle(vehicleId) || isColonyVehicle(vehicleId)))
	{
		Profiling::stop("- getSafeLocation");
		return nullptr;
	}
	
	// exclude transported land vehicle
	
	if (isLandVehicleOnTransport(vehicleId))
	{
		Profiling::stop("- getSafeLocation");
		return nullptr;
	}
	
	// search closest safe location
	
	for (MAP *tile : getRangeTiles(vehicleTile, MAX_SAFE_LOCATION_SEARCH_RANGE, true))
	{
		TileInfo &tileInfo = aiData.getTileInfo(tile);
		
		// in same cluster for surface vechile
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			if (!isSameSeaCluster(vehicleTile, tile))
				continue;
			
			break;
			
		case TRIAD_LAND:
			
			if (!isSameLandCluster(vehicleTile, tile))
				continue;
			
			break;
			
		}
		
		if (map_has_item(tile, BIT_BASE_IN_TILE) && isFriendly(vehicle.faction_id, tile->owner))
		{
			// base is a best safe location
			Profiling::stop("- getSafeLocation");
			return tile;
		}
		
		if ((triad == TRIAD_LAND || triad == TRIAD_SEA) && map_has_item(tile, BIT_BUNKER) && !tileInfo.blocks.at(vehicle.faction_id))
		{
			// not blocked bunker is a safe location for surface vehicle
			Profiling::stop("- getSafeLocation");
			return tile;
		}
		
		// not fungus
		
		if (map_has_item(tile, BIT_FUNGUS))
			continue;
		
		// not blocked
		
		if (tileInfo.blocks.at(aiFactionId))
			continue;
		
		// not danger zone
		
		if (unfriendly ? tileInfo.unfriendlyDangerZone : tileInfo.hostileDangerZone)
			continue;
		
		Profiling::stop("- getSafeLocation");
		return tile;
		
	}
	
	// nothing found
	
	Profiling::stop("- getSafeLocation");
	return nullptr;
	
}

int setMoveTo(int vehicleId, MAP const *destination)
{
	assert(isOnMap(destination));

    VEH *vehicle = getVehicle(vehicleId);
	int factionId = vehicle->faction_id;
    MAP *vehicleTile = getVehicleMapTile(vehicleId);
    int vehicleSpeed1 = (getVehicleSpeed(vehicleId) == 1 ? 1 : 0);
	int x = getX(destination);
	int y = getY(destination);
	bool vehicleTileOcean = is_ocean(vehicleTile);
	bool destinationOcean = is_ocean(const_cast<MAP *>(destination));

    debug("setMoveTo %s -> %s\n", getLocationString({vehicle->x, vehicle->y}), getLocationString(destination));

    vehicle->waypoint_x[0] = x;
    vehicle->waypoint_y[0] = y;
    vehicle->waypoint_count = 0;
    vehicle->order = ORDER_MOVE_TO;
    vehicle->status_icon = 'G';
    vehicle->movement_turns = 0;

    // vanilla bug fix for adjacent tile move

    int vehicleTileRangeToDestination = getRange(vehicleTile, destination);

    int destinationVehicleFactionId = veh_who(x, y);
    bool destinationBlocked = destinationVehicleFactionId == -1 ? false : !isFriendly(factionId, destinationVehicleFactionId);

    if (vehicle->triad() == TRIAD_LAND && !vehicleTileOcean && !destinationOcean && vehicleTileRangeToDestination == 1 && !destinationBlocked)
	{
		int directMoveHexCost = mod_hex_cost(vehicle->unit_id, vehicle->faction_id, vehicle->x, vehicle->y, x, y, vehicleSpeed1);
		bool destinationZoc = isZoc(factionId, vehicleTile, const_cast<MAP *>(destination));

		// set direct move to infinite cost if zoc

		if (destinationZoc)
		{
			directMoveHexCost = INT_MAX;
		}

		// search optimal waypoint

		MAP *waypoint = nullptr;
		int waypointMoveHexCost = directMoveHexCost;

		for (MAP *adjacentTile : getAdjacentTiles(vehicleTile))
		{
			bool adjacentTileOcean = is_ocean(adjacentTile);
			int adjacentTileRangeToDestination = getRange(adjacentTile, destination);
			int adjacentTileX = getX(adjacentTile);
			int adjacentTileY = getY(adjacentTile);
			bool adjacentTileBlocked = isBlocked(factionId, adjacentTile);
			bool adjacentTileZoc = isZoc(factionId, vehicleTile, adjacentTile);

			// land

			if (adjacentTileOcean)
				continue;

			// adjacent tile should be also adjacent to destination

			if (adjacentTileRangeToDestination != 1)
				continue;

			// not blocked

			if (adjacentTileBlocked)
				continue;

			// not zoc

			if (adjacentTileZoc)
				continue;

			// compute cost

			int hexCost1 = mod_hex_cost(vehicle->unit_id, vehicle->faction_id, vehicle->x, vehicle->y, adjacentTileX, adjacentTileY, vehicleSpeed1);
			int hexCost2 = mod_hex_cost(vehicle->unit_id, vehicle->faction_id, adjacentTileX, adjacentTileY, x, y, vehicleSpeed1);
			int hexCost = hexCost1 + hexCost2;

			if (hexCost >= directMoveHexCost)
				continue;

			if (hexCost < waypointMoveHexCost)
			{
				waypoint = adjacentTile;
				waypointMoveHexCost = hexCost;
			}

		}

		if (waypoint != nullptr)
		{
			vehicle->waypoint_x[0] = getX(waypoint);
			vehicle->waypoint_y[0] = getY(waypoint);
			vehicle->waypoint_x[1] = x;
			vehicle->waypoint_y[1] = y;
			vehicle->waypoint_count = 1;
			debug("setWaypoint %s\n", getLocationString(waypoint));
		}

	}

    return EM_SYNC;

}

/*
Move faction vehicles.
*/
void aiEnemyMoveVehicles()
{
	debug("aiEnemyMoveVehicles - %s\n", aiMFaction->noun_faction);

	Profiling::start("aiEnemyMoveVehicles", "");

	// move combat vehicles

	aiEnemyMoveCombatVehicles();

	Profiling::stop("aiEnemyMoveVehicles");

}

