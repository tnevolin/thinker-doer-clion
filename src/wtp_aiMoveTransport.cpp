	#include "wtp_aiMoveTransport.h"

#include <float.h>
#include <map>

#include "wtp_ai_game.h"
#include "wtp_aiRoute.h"
#include "wtp_aiMove.h"
#include "wtp_autoplay.h"

/*
Assigns a healing task to a damaged, empty transport.
Caller guarantees the transport is empty and damaged.

At base, any damage at all is worth holding to heal - it's free, no travel cost.
In the field, only bother relocating if damage exceeds what field healing can already
fix on its own: field healing caps at 8 HP, only base/bunker or Nano Factory reach 10.
*/
bool healEmptyTransport(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);

	// at base

	if (map_has_item(vehicleTile, BIT_BASE_IN_TILE))
	{
		// exclude under alien artillery bombardment

		if (isWithinAlienArtilleryRange(vehicleId))
			return false;

		// heal

		setTask(Task(vehicleId, TT_HOLD));

		return true;

	}

	// in the field

	// exclude irrepairable

	if (vehicle->damage_taken <= (isFactionHasProject(aiFactionId, FAC_NANO_FACTORY) ? 0 : 2 * vehicle->reactor_type()))
		return false;

	// find nearest monolith

	MAP *nearestMonolith = getNearestMonolith(vehicle->x, vehicle->y, vehicle->triad());

	if (nearestMonolith != nullptr && map_range(vehicle->x, vehicle->y, getX(nearestMonolith), getY(nearestMonolith)) <= 10)
	{
		setTask(Task(vehicleId, TT_MOVE, nearestMonolith));
		return true;
	}

	// find nearest base

	MAP *nearestBase = getNearestFriendlyBase(vehicleId);

	if (nearestBase != nullptr && map_range(vehicle->x, vehicle->y, getX(nearestBase), getY(nearestBase)) <= 10)
	{
		setTask(Task(vehicleId, TT_HOLD, nearestBase));
		return true;
	}

	// find nearest not warzone tile

	MAP *healingTile = nullptr;

	for (MAP *tile : getRangeTiles(vehicleTile, 8, true))
	{
		TileInfo &tileInfo = aiData.getTileInfo(tile);

		// exclude warzone

		if (tileInfo.hostileDangerZone)
			continue;

		// select healingTile

		healingTile = tile;
		break;

	}

	if (healingTile == nullptr)
	{
		healingTile = vehicleTile;
	}

	// heal

	return transitVehicle(Task(vehicleId, TT_HOLD, healingTile));

}

void moveTranportStrategy()
{
	Profiling::start("moveTranportStrategy", "moveStrategy");
	
	debug("moveTranportStrategy - %s\n", getMFaction(aiFactionId)->noun_faction);

	// sea transports

	std::vector<int> seaTransportVehicleIds;

	for (robin_hood::pair<int, std::vector<int>> const &seaTransportVehicleIdEntry : aiData.seaTransportVehicleIds)
	{
		for (int vehicleId : seaTransportVehicleIdEntry.second)
		{
			// ReSharper disable once CppTooWideScopeInitStatement
			VEH *vehicle = getVehicle(vehicleId);

			// exclude empty damaged transport - let it heal instead of sending it out on a new assignment
			// only if a healing task was actually assigned; otherwise fall through to normal duty

			if (vehicle->damage_taken > 0 && getTransportUsedCapacity(vehicleId) == 0 && healEmptyTransport(vehicleId))
				continue;

			seaTransportVehicleIds.push_back(vehicleId);

		}

	}

	// the steps are separate so that the result does not depend on the order of the transports

	for (int vehicleId : seaTransportVehicleIds)
	{
		assignSeaTransportUnloadTask(vehicleId);
	}

	assignSeaTransportLoadTasks(seaTransportVehicleIds);

	for (int vehicleId : seaTransportVehicleIds)
	{
		assignSeaTransportPickupOnTheWayTask(vehicleId);
	}

	for (int vehicleId : seaTransportVehicleIds)
	{
		if (!hasTask(vehicleId))
		{
			moveAvailableSeaTransportStrategy(vehicleId);
		}
	}
	
	// generate transport requests
	
	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		if (autoplay_journal_wanted() && transitRequest.getVehicleId() != -1)
		{
			int passengerId = transitRequest.getVehicleId();
			char const *passengerClass =
				isColonyVehicle(passengerId) ? "colony" :
				isFormerVehicle(passengerId) ? "former" :
				isArtifactVehicle(passengerId) ? "artifact" :
				isSupplyVehicle(passengerId) ? "supply" :
				isProbeVehicle(passengerId) ? "probe" :
				isCombatVehicle(passengerId) ? "combat" :
				"other"
			;
			autoplay_journal_transit
			(
				passengerId,
				passengerClass,
				getX(transitRequest.origin), getY(transitRequest.origin),
				getX(transitRequest.destination), getY(transitRequest.destination),
					transitRequest.priority,
				transitRequest.isFulfilled() ? transitRequest.getSeaTransportVehicleId() : -1
			);
		}

		if (transitRequest.isFulfilled())
			continue;

		int seaTransportCluster = getSeaCluster(transitRequest.origin);
		
		debug
		(
			"addSeaTransportRequest unfullfilled request"
			" seaTransportCluster=%2d"
			" [%4d] %s->%s"
			"\n"
			, seaTransportCluster
			, transitRequest.getVehicleId()
			, getLocationString(transitRequest.origin)
			, getLocationString(transitRequest.destination)
		);
		
		aiData.addSeaTransportRequest(seaTransportCluster);
		
	}
	
//	if (DEBUG)
//	{
//		debug("\t=== Transportation requests ===\n");
//		debug("\t\tunloadRequests\n");
//		for (robin_hood::pair<int, std::vector<UnloadRequest>> &unloadRequestEntry : aiData.transportControl.unloadRequests)
//		{
//			int seaTransportVehiclePad0 = unloadRequestEntry.first;
//			std::vector<UnloadRequest> &transportUnloadRequests = unloadRequestEntry.second;
//			int seaTransportVehicleId = getVehicleIdByPad0(seaTransportVehiclePad0);
//			VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);
//			
//			debug("\t\t\t[%4d] %s\n", seaTransportVehicleId, getLocationString({seaTransportVehicle->x, seaTransportVehicle->y}));
//			
//			for (UnloadRequest unloadRequest : transportUnloadRequests)
//			{
//				int vehicleId = unloadRequest.getVehicleId();
//				debug
//				(
//					"\t\t\t\t[%4d]->%s*>%s\n"
//					, vehicleId
//					, getLocationString(unloadRequest.destination)
//					, getLocationString(unloadRequest.unboardLocation)
//				);
//				
//			}
//			
//		}
//		
//		debug("\t\ttransitRequests\n");
//		for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
//		{
//			int vehicleId = transitRequest.getVehicleId();
//			
//			debug
//			(
//				"\t\t\t[%4d] %s->%s\n"
//				, vehicleId
//				, getLocationString(transitRequest.origin)
//				, getLocationString(transitRequest.destination)
//			);
//			
//			if (transitRequest.isFulfilled())
//			{
//				int seaTransportVehicleId = transitRequest.getSeaTransportVehicleId();
//				VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);
//				
//				debug
//				(
//					"\t\t\t\t[%4d] %s\n"
//					, seaTransportVehicleId
//					, getLocationString({seaTransportVehicle->x, seaTransportVehicle->y})
//				);
//				
//			}
//			
//		}
//		
//	}
	
	Profiling::stop("moveTranportStrategy");
	
}

/**
Assigns the unload task to a sea transport carrying passengers: the closest unload request, a colony first.
*/
void assignSeaTransportUnloadTask(int vehicleId)
{
	debug("assignSeaTransportUnloadTask [%4d] %s\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)));

	MAP *closestUnloadLocation = nullptr;
	int closestUnloadLocationPreference = -1;
	double closestUnloadLocationTravelTime = DBL_MAX;

	for (UnloadRequest &unloadRequest : aiData.transportControl.getSeaTransportUnloadRequests(vehicleId))
	{
		int passengerVehicleId = unloadRequest.getVehicleId();

		double travelTime = getVehicleTravelTime(vehicleId, unloadRequest.destination, false);
		if (travelTime == INF)
			continue;

		// preference: a colony founds a base on arrival, any other passenger is delivered to the closest drop-off

		int preference = isColonyVehicle(passengerVehicleId) ? 1 : 0;

		// update best

		if
		(
			preference > closestUnloadLocationPreference
			||
			(preference == closestUnloadLocationPreference && travelTime < closestUnloadLocationTravelTime)
		)
		{
			closestUnloadLocation = unloadRequest.destination;
			closestUnloadLocationPreference = preference;
			closestUnloadLocationTravelTime = travelTime;
		}

	}

	if (closestUnloadLocation != nullptr)
	{
		setTask(Task(vehicleId, TT_UNLOAD, closestUnloadLocation));
		trace("\tunload task: %s\n", getLocationString(closestUnloadLocation));
	}

}

/**
Whether the sea transport may take more passengers: it has room and carries no artifact at sea.
*/
bool canLoadPassengers(int vehicleId)
{
	if (getTransportRemainingCapacity(vehicleId) == 0)
		return false;

	if (!isBaseAt(getVehicleMapTile(vehicleId)))
	{
		for (int passengerVehicleId : getTransportPassengers(vehicleId))
		{
			if (isArtifactVehicle(passengerVehicleId))
				return false;
		}
	}

	return true;

}

/**
Assigns the load tasks to the sea transports without a task.
Requests are served in the order of their value, not by what is closest to some transport:
	- passengers other than combat ones (colony, former, ...) carry no priority and go first,
	- combat passengers go by the priority of the task they are transited for, the highest first.
Each request takes the closest available transport.
*/
void assignSeaTransportLoadTasks(std::vector<int> const &seaTransportVehicleIds)
{
	std::vector<int> availableVehicleIds;

	for (int vehicleId : seaTransportVehicleIds)
	{
		if (!hasTask(vehicleId) && canLoadPassengers(vehicleId))
		{
			availableVehicleIds.push_back(vehicleId);
		}
	}

	if (availableVehicleIds.empty())
		return;

	struct RankedRequest
	{
		TransitRequest *request;
		bool combat;
	};
	std::vector<RankedRequest> rankedRequests;

	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		if (transitRequest.isFulfilled())
			continue;

		int passengerVehicleId = transitRequest.getVehicleId();
		rankedRequests.push_back({&transitRequest, passengerVehicleId != -1 && isCombatVehicle(passengerVehicleId)});

	}

	std::stable_sort
	(
		rankedRequests.begin(),
		rankedRequests.end(),
		[](RankedRequest const &a, RankedRequest const &b)
		{
			if (a.combat != b.combat)
				return !a.combat;
			return a.request->priority > b.request->priority;
		}
	);

	for (RankedRequest &rankedRequest : rankedRequests)
	{
		TransitRequest &transitRequest = *rankedRequest.request;

		size_t closestIndex = availableVehicleIds.size();
		double closestTravelTime = INF;

		for (size_t index = 0; index < availableVehicleIds.size(); index++)
		{
			double travelTime = std::max(getVehicleTravelTime(availableVehicleIds.at(index), transitRequest.origin, false), transitRequest.readyTime);

			if (travelTime < closestTravelTime)
			{
				closestIndex = index;
				closestTravelTime = travelTime;
			}

		}

		if (closestIndex == availableVehicleIds.size())
			continue;

		int vehicleId = availableVehicleIds.at(closestIndex);

		setTask(Task(vehicleId, TT_LOAD, transitRequest.origin));
		transitRequest.setSeaTransportVehicleId(vehicleId);
		trace("\tload task [%4d]: %s priority=%7.2f\n", vehicleId, getLocationString(transitRequest.origin), transitRequest.priority);

		availableVehicleIds.erase(availableVehicleIds.begin() + closestIndex);

		if (availableVehicleIds.empty())
			break;

	}

}

/**
A sea transport on its way to deliver passengers takes one more request if it is within 150% of the current travel time.
The requests left after the transports without a task are served.
*/
void assignSeaTransportPickupOnTheWayTask(int vehicleId)
{
	if (!hasTask(vehicleId) || !canLoadPassengers(vehicleId))
		return;

	Task *task = getTask(vehicleId);

	if (task == nullptr)
		return;

	// for now don't bother mixing load tasks

	if (task->type == TT_LOAD)
		return;

	// a colony on board is delivered first, no pickups on the way

	for (int passengerVehicleId : getTransportPassengers(vehicleId))
	{
		if (isColonyVehicle(passengerVehicleId))
			return;
	}

	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	MAP *destination = task->getDestination();
	double currentTravelTime = getVehicleTravelTime(vehicleId, destination, false);
	if (currentTravelTime == INF)
		return;

	TransitRequest *closestTransitRequest = nullptr;
	double closestLoadLocationTravelTime = currentTravelTime * 150 / 100;

	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		// not yet fulfilled

		if (transitRequest.isFulfilled())
			continue;

		// the ferry reaches the pickup

		if (!isVehicleDestinationReachable(vehicleId, vehicleTile, transitRequest.origin))
			continue;

		// combined travel time

		double travelTime =
			+ std::max(getVehicleTravelTime(vehicleId, vehicleTile, transitRequest.origin, false), transitRequest.readyTime)
			+ getVehicleTravelTime(vehicleId, transitRequest.origin, destination, false)
		;

		if (travelTime < closestLoadLocationTravelTime)
		{
			closestTransitRequest = &transitRequest;
			closestLoadLocationTravelTime = travelTime;
		}

	}

	if (closestTransitRequest != nullptr)
	{
		setTask(Task(vehicleId, TT_LOAD, closestTransitRequest->origin));
		closestTransitRequest->setSeaTransportVehicleId(vehicleId);
		trace("\tload task: %s\n", getLocationString(closestTransitRequest->origin));
	}

}

void moveAvailableSeaTransportStrategy(int vehicleId)
{
	// pop pod

	popPodStrategy(vehicleId);

	if (hasTask(vehicleId))
		return;

	// no WTP work for this transport - leave it task-less rather than disbanding it.
	// It falls through to Thinker/vanilla dispatch, which may still put it to use
	// (e.g. fetching land units waiting for a naval invasion pickup).

}

void moveLoadedSeaTransportStrategy(int vehicleId, int passengerId)
{
	VEH *vehicle = getVehicle(vehicleId);

	// find nearest owned land

	MAP *nearestLandTerritory = getNearestLandTerritory(vehicle->x, vehicle->y, aiFactionId);

	if (nearestLandTerritory == nullptr)
		return;

	// set task

	transitVehicle(Task(passengerId, TT_MOVE, nearestLandTerritory));

}

int getCarryingArtifactVehicleId(int transportVehicleId)
{
	int carriedVehicleId = -1;

	for (int loadedVehicleId : getLoadedVehicleIds(transportVehicleId))
	{
		if (isArtifactVehicle(loadedVehicleId))
		{
			carriedVehicleId = loadedVehicleId;
		}
	}

	return carriedVehicleId;

}

bool isCarryingArtifact(int vehicleId)
{
	return getCarryingArtifactVehicleId(vehicleId) >= 0;
}

int getCarryingColonyVehicleId(int transportVehicleId)
{
	int carriedVehicleId = -1;

	for (int loadedVehicleId : getLoadedVehicleIds(transportVehicleId))
	{
		if (isColonyVehicle(loadedVehicleId))
		{
			carriedVehicleId = loadedVehicleId;
		}
	}

	return carriedVehicleId;

}

bool isCarryingColony(int vehicleId)
{
	return getCarryingColonyVehicleId(vehicleId) >= 0;
}

int getCarryingFormerVehicleId(int transportVehicleId)
{
	int carriedVehicleId = -1;

	for (int loadedVehicleId : getLoadedVehicleIds(transportVehicleId))
	{
		if (isFormerVehicle(loadedVehicleId))
		{
			carriedVehicleId = loadedVehicleId;
		}
	}

	return carriedVehicleId;

}

bool isCarryingFormer(int vehicleId)
{
	return getCarryingFormerVehicleId(vehicleId) >= 0;
}

bool isCarryingVehicle(int vehicleId)
{
	return getLoadedVehicleIds(vehicleId).size() >= 1;
}

bool deliverArtifact(int transportVehicleId, int artifactVehicleId)
{
	VEH *transportVehicle = &(Vehs[transportVehicleId]);

	// find base in need of artifact (building project or closest)

	MAP *baseLocation = nullptr;
	int minRange = INT_MAX;

	for (int baseId : aiData.baseIds)
	{
		BASE *base = &(Bases[baseId]);

		if(isBaseBuildingProject(baseId))
		{
			baseLocation = getBaseMapTile(baseId);
			minRange = 0;
		}
		else
		{
			int range = map_range(transportVehicle->x, transportVehicle->y, base->x, base->y);

			if (range < minRange)
			{
				baseLocation = getBaseMapTile(baseId);
				minRange = range;
			}

		}

	}

	// not found

	if (minRange == INT_MAX)
		return false;

	// deliver vehicle

	transitVehicle(Task(artifactVehicleId, TT_HOLD, baseLocation));

	return true;

}

bool deliverFormer(int transportVehicleId, int formerVehicleId)
{
	VEH *transportVehicle = &(Vehs[transportVehicleId]);
	MAP *transportVehicleTile = getVehicleMapTile(transportVehicleId);
	
	debug("\ndeliverFormer %s\n", getLocationString({transportVehicle->x, transportVehicle->y}));
	
	// search for reachable regions
	
	robin_hood::unordered_flat_set<int> reachableRegions;
	
	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		int mapX = getX(tile);
		int mapY = getY(tile);
		
		// reachable coast only
		
		if (!isOceanRegionCoast(mapX, mapY, transportVehicleTile->region))
			continue;
		
		// add reachable region
		
		reachableRegions.insert(tile->region);
		
	}
	
	// populate region former ratios
	
	robin_hood::unordered_flat_map<int, int> regionBaseCounts;
	robin_hood::unordered_flat_map<int, int> regionFormerCounts;
	robin_hood::unordered_flat_map<int, BASE *> regionClosestBases;
	robin_hood::unordered_flat_map<int, int> regionClosestBaseRanges;
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = &(Bases[baseId]);
		MAP *baseTile = getBaseMapTile(baseId);
		
		// only own bases
		
		if (base->faction_id != transportVehicle->faction_id)
			continue;
		
		// only reachable regions
		
		if (reachableRegions.count(baseTile->region) == 0)
			continue;
		
		// count base in region
		
		if (regionBaseCounts.count(baseTile->region) == 0)
		{
			regionBaseCounts[baseTile->region] = 0;
		}
		
		regionBaseCounts[baseTile->region]++;
		
		// update closest base range
		
		if (regionClosestBaseRanges.count(baseTile->region) == 0)
		{
			regionClosestBaseRanges[baseTile->region] = INT_MAX;
		}
		
		int range = map_range(transportVehicle->x, transportVehicle->y, base->x, base->y);
		
		if (range < regionClosestBaseRanges[baseTile->region])
		{
			regionClosestBases[baseTile->region] = base;
			regionClosestBaseRanges[baseTile->region] = range;
		}
		
	}
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		MAP *vehicleTile = getVehicleMapTile(vehicleId);
		
		// only own vehicles
		
		if (vehicle->faction_id != transportVehicle->faction_id)
			continue;
		
		// only count regions where our bases are
		
		if (regionBaseCounts.count(vehicleTile->region) == 0)
			continue;
		
		// count former in region
		
		if (regionFormerCounts.count(vehicleTile->region) == 0)
		{
			regionFormerCounts[vehicleTile->region] = 0;
		}
		
		regionFormerCounts[vehicleTile->region]++;
		
	}
	
	// search for most demanding region
	
	int mostDemandingRegion = -1;
	double minFormerRatio = DBL_MAX;
	
	for (auto &kv : regionBaseCounts)
	{
		int region = kv.first;
		int baseCount = kv.second;
		int formerCount = (regionFormerCounts.count(region) == 0 ? 0 : regionFormerCounts[region]);
		
		double formerRatio = static_cast<double>(formerCount) / static_cast<double>(baseCount);
		
		if (mostDemandingRegion == -1 || formerRatio < minFormerRatio)
		{
			mostDemandingRegion = region;
			minFormerRatio = formerRatio;
		}
		
	}
	
	// no regions with bases ?
	
	if (mostDemandingRegion == -1)
		return false;
	
	// find nearest base in most demanding region
	
	// retrive destination location
	
	BASE *regionClosestBase = regionClosestBases[mostDemandingRegion];
	
	debug("\tdestinationLocation=%s\n", getLocationString({regionClosestBase->x, regionClosestBase->y}));
	
	// transport vehicles
	
	transitVehicle(Task(formerVehicleId, TT_HOLD, getMapTile(regionClosestBase->x, regionClosestBase->y)));
	
	return true;
	
}

bool deliverScout(int transportVehicleId, int scoutVehicleId)
{
	VEH *transportVehicle = &(Vehs[transportVehicleId]);

	debug("\ndeliverScount %s\n", getLocationString({transportVehicle->x, transportVehicle->y}));

	// find nearest pod

	MAP *nearestPodLocation = nullptr;
	int minRange = INT_MAX;

	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		int mapX = getX(tile);
		int mapY = getY(tile);

		// exclude targetted maps

		if (isTargettedLocation(tile))
			continue;

		if (mod_goody_at(mapX, mapY) != 0)
		{
			int range = map_range(transportVehicle->x, transportVehicle->y, mapX, mapY);

			if (range < minRange)
			{
				nearestPodLocation = tile;
				minRange = range;
			}

		}

	}

	// not found

	if (nearestPodLocation == nullptr)
		return false;

	// deliver scout

	transitVehicle(Task(scoutVehicleId, TT_MOVE, nearestPodLocation));

	return true;

}

bool pickupColony(int transportVehicleId)
{
	VEH *transportVehicle = &(Vehs[transportVehicleId]);
	MAP *transportVehicleTile = getVehicleMapTile(transportVehicleId);

	// search for nearest colony need ferry

	MAP *pickupLocation = nullptr;
	int minRange = INT_MAX;

	for (int otherVehicleId = 0; otherVehicleId < *VehCount; otherVehicleId++)
	{
		VEH *otherVehicle = getVehicle(otherVehicleId);
		MAP *otherVehicleTile = getVehicleMapTile(otherVehicleId);

		if
		(
			// own transportVehicle
			otherVehicle->faction_id == transportVehicle->faction_id
			&&
			// colony
			isColonyVehicle(otherVehicleId)
			&&
			// land colony
			veh_triad(otherVehicleId) == TRIAD_LAND
			&&
			// in base
			map_has_item(otherVehicleTile, BIT_BASE_IN_TILE)
			&&
			// on ocean
			is_ocean(otherVehicleTile)
			&&
			// same region
			otherVehicleTile->region == transportVehicleTile->region
		)
		{
			int range = map_range(transportVehicle->x, transportVehicle->y, otherVehicle->x, otherVehicle->y);

			if (range < minRange)
			{
				pickupLocation = getMapTile(otherVehicle->x, otherVehicle->y);
				minRange = range;
			}

		}

	}

	if (minRange == INT_MAX)
	{
		// not found
		return false;
	}
	else
	{
		// at destination - pickup colonies
		if (isVehicleAtLocation(transportVehicleId, pickupLocation))
		{
			// load

			for (int otherVehicleId : getFactionLocationVehicleIds(transportVehicle->faction_id, pickupLocation))
			{
				if
				(
					isColonyVehicle(otherVehicleId)
					&&
					veh_triad(otherVehicleId) == TRIAD_LAND
				)
				{
					set_board_to(otherVehicleId, transportVehicleId);
				}

			}

			// move transport right away

//			moveSeaTransport(transportVehicleId);

		}
		// not at destination - go to destination
		else
		{
			setMoveTo(transportVehicleId, pickupLocation);
		}

		// colony found
		return true;

	}

}

bool pickupFormer(int transportVehicleId)
{
	VEH *transportVehicle = &(Vehs[transportVehicleId]);
	MAP *transportVehicleTile = getVehicleMapTile(transportVehicleId);

	// search for nearest Former need ferry

	MAP *pickupLocation = nullptr;
	int minRange = INT_MAX;

	for (int otherVehicleId = 0; otherVehicleId < *VehCount; otherVehicleId++)
	{
		VEH *otherVehicle = getVehicle(otherVehicleId);
		MAP *otherVehicleTile = getVehicleMapTile(otherVehicleId);

		if
		(
			// own transportVehicle
			otherVehicle->faction_id == transportVehicle->faction_id
			&&
			// Former
			isFormerVehicle(otherVehicleId)
			&&
			// land Former
			veh_triad(otherVehicleId) == TRIAD_LAND
			&&
			// in base
			map_has_item(otherVehicleTile, BIT_BASE_IN_TILE)
			&&
			// on ocean
			is_ocean(otherVehicleTile)
			&&
			// same region
			otherVehicleTile->region == transportVehicleTile->region
		)
		{
			int range = map_range(transportVehicle->x, transportVehicle->y, otherVehicle->x, otherVehicle->y);

			if (range < minRange)
			{
				pickupLocation = getMapTile(otherVehicle->x, otherVehicle->y);
				minRange = range;
			}

		}

	}

	if (minRange == INT_MAX)
	{
		// not found
		return false;
	}
	else
	{
		// at destination - pickup
		if (isVehicleAtLocation(transportVehicleId, pickupLocation))
		{
			// load

			for (int otherVehicleId : getFactionLocationVehicleIds(transportVehicle->faction_id, pickupLocation))
			{
				if
				(
					isFormerVehicle(otherVehicleId)
					&&
					veh_triad(otherVehicleId) == TRIAD_LAND
				)
				{
					set_board_to(otherVehicleId, transportVehicleId);
				}

			}

			// move transport right away

//			moveSeaTransport(transportVehicleId);

		}
		// not at destination - go to destination
		else
		{
			setMoveTo(transportVehicleId, pickupLocation);
		}

		// Former found
		return true;

	}

}

void popPodStrategy(int transportVehicleId)
{
	MAP *nearestPodLocation = getClosestPod(transportVehicleId);

	if (nearestPodLocation == nullptr)
		return;

	// go to destination

	setTask(Task(transportVehicleId, TT_MOVE, nearestPodLocation));

}

