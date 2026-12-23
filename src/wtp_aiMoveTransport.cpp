	#include "wtp_aiMoveTransport.h"

#include <float.h>

#include "wtp_ai_game.h"
#include "wtp_aiRoute.h"
#include "wtp_aiMove.h"
#include "wtp_autoplay.h"
#include "move.h"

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

		// water the transport can sail to

		if (!isSameSeaCluster(vehicleTile, tile))
			continue;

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

	// all transports are planned together so that the result does not depend on their order

	assignSeaTransportTasks(seaTransportVehicleIds);

	for (int vehicleId : seaTransportVehicleIds)
	{
		if (!hasTask(vehicleId))
		{
			moveAvailableSeaTransportStrategy(vehicleId);
		}
	}
	
	// journal the transport requests
	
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
Whether the sea transport may take more passengers on its way: it carries no artifact at sea.
*/
bool canPickupPassengers(int vehicleId)
{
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

namespace
{

// the turns a transport may always go out of its way for passengers
constexpr double SEA_TRANSPORT_DETOUR_TOLERANCE = 1.0;
// beyond that, the share of its route it may add for one passenger, divided between them if there are more
constexpr double SEA_TRANSPORT_DETOUR_RATIO = 0.5;

struct Waiting
{
	int firstTurn;
	int lastTurn;
};

// the passengers asking for a transport by their permanent vehicle id
robin_hood::unordered_flat_map<int, Waiting> waitingPassengers;

// the turns the passenger has been asking for a transport without a break
int getWaitingTurns(int passengerPad0)
{
	auto iterator = waitingPassengers.find(passengerPad0);

	if (iterator == waitingPassengers.end() || iterator->second.lastTurn < *CurrentTurn - 1 || iterator->second.firstTurn > *CurrentTurn)
		return 0;

	return *CurrentTurn - iterator->second.firstTurn;

}

void recordWaiting(int passengerPad0)
{
	int waitingTurns = getWaitingTurns(passengerPad0);
	waitingPassengers[passengerPad0] = {*CurrentTurn - waitingTurns, *CurrentTurn};
}

// the sea tile the passenger of the request leaves the transport at, the origin if it is not known
MAP *getRequestDropoffStop(TransitRequest &transitRequest, int transportSpeed)
{
	int passengerVehicleId = transitRequest.getVehicleId();

	if (passengerVehicleId == -1)
		return transitRequest.origin;

	Transfer transfer = getOptimalDropoffTransferForSpeed(transitRequest.origin, transitRequest.destination, passengerVehicleId, transportSpeed);

	return transfer.valid() ? transfer.transportStop : transitRequest.origin;

}

}

/*
The turns the transports of the sea cluster need to deliver everybody waiting, aboard or on the way to the shore:
the tiles the passengers have to go over the seat-tiles the transports make in a turn. Seats are partly filled and the way
back is empty, so the share of the seat-tiles that carry somebody falls from a half for 2 seats to a quarter for 16.
A passenger waiting long counts for more. INF if there are passengers and no transport.
*/
double getSeaTransportClearTurns(int seaCluster)
{
	int unitId = aiData.factionInfos.at(aiFactionId).bestSeaTransportUnitId;

	if (unitId == -1)
		return 0.0;

	int unitSpeed = getUnitSpeed(aiFactionId, unitId);
	double work = 0.0;

	auto addWork = [&](MAP *origin, MAP *destination, double weight)
	{
		double travelTime = origin == destination ? 0.0 : getUnitTravelTime(aiFactionId, unitId, unitSpeed, origin, destination);

		if (travelTime != INF)
		{
			work += weight * travelTime * unitSpeed;
		}

	};

	// Thinker's naval invasion: the troops march to the staging base, board there and sail to the landing

	AIPlans const &plan = plans[aiFactionId];
	MAP *invasionStartTile = plan.naval_start_x < 0 ? nullptr : getMapTile(plan.naval_start_x, plan.naval_start_y);
	MAP *invasionEndTile = plan.naval_end_x < 0 ? nullptr : getMapTile(plan.naval_end_x, plan.naval_end_y);

	if (invasionStartTile == nullptr || getSeaCluster(invasionStartTile) != seaCluster)
	{
		invasionStartTile = nullptr;
		invasionEndTile = nullptr;
	}

	// the transports and the passengers aboard

	double capacity = 0.0;

	for (int vehicleId : aiData.seaTransportVehicleIds[seaCluster])
	{
		MAP *vehicleTile = getVehicleMapTile(vehicleId);
		int seats = getTransportCapacity(vehicleId);
		capacity += seats * getVehicleSpeed(vehicleId) * 0.5 * cbrt(2.0 / std::max(2, seats));

		int troops = getTransportUsedCapacity(vehicleId);

		for (UnloadRequest &unloadRequest : aiData.transportControl.getSeaTransportUnloadRequests(vehicleId))
		{
			addWork(vehicleTile, unloadRequest.destination, 1.0);
			troops--;
		}

		// the troops Thinker carries have no unload request: they go to the landing

		if (invasionEndTile != nullptr && troops > 0)
		{
			addWork(vehicleTile, invasionEndTile, troops);
		}

	}

	// the passengers at the shore and on the way there

	std::vector<TransitRequest> requests = aiData.transportControl.transitRequests;
	requests.insert(requests.end(), aiData.transportControl.upcomingRequests.begin(), aiData.transportControl.upcomingRequests.end());

	for (TransitRequest &transitRequest : requests)
	{
		if (getSeaCluster(transitRequest.origin) != seaCluster)
			continue;

		double weight = 1.0 + getWaitingTurns(transitRequest.vehiclePad0) / std::max(1.0, conf.ai_production_transport_clear_turns);
		addWork(transitRequest.origin, getRequestDropoffStop(transitRequest, unitSpeed), weight);

	}

	// the invasion troops still on land, those with a task are moved by WTP and are not Thinker's troops

	if (invasionStartTile != nullptr && invasionEndTile != nullptr)
	{
		for (int vehicleId : aiData.vehicleIds)
		{
			if (getVehicle(vehicleId)->triad() == TRIAD_LAND && (isCombatVehicle(vehicleId) || isProbeVehicle(vehicleId)) && invasion_unit(vehicleId) && !hasTask(vehicleId))
			{
				addWork(invasionStartTile, invasionEndTile, 1.0);
			}

		}

	}

	if (work <= 0.0)
		return 0.0;

	return capacity <= 0.0 ? INF : work / capacity;

}

/**
Assigns the load and unload tasks to the sea transports without a task.
Only the next stop is executed and everything is chosen anew every turn.

A transport with passengers aboard heads for their nearest drop-off, a colony first.
A waiting passenger is taken on the way if its pickup and drop-off together add little to the route (the detour limits above).
A transport without passengers takes the waiting passenger of the highest value for the time to reach it, then others on the way.
The value grows with the waiting turns, so nobody waits forever.

A transport already sailing to a stop is sticky: the time of its first leg is inflated in proportion to how far the stop turns it
from the course, so it does not jerk between stops and arrive at none.
*/
void assignSeaTransportTasks(std::vector<int> const &seaTransportVehicleIds)
{
	struct Passenger
	{
		TransitRequest *request;
		double value;
		MAP *dropoffStop = nullptr;
	};

	struct Stop
	{
		MAP *tile;
		bool pickup;
	};

	struct Plan
	{
		int vehicleId;
		// the free seats
		int room = 0;
		// where the transport is sailing and how far it is, nullptr if it has arrived or is idle
		MAP *courseDestination = nullptr;
		double courseTravelTime = 0.0;
		// the transport tile followed by the stops
		std::vector<Stop> stops;
		// nothing is inserted before this position: the transport tile and the colony drop-offs
		size_t fixed = 1;
		// the passengers and the length of the route before anybody is taken on the way, and what those taken have added
		int baseCount = 0;
		double baseTime = 0.0;
		double extraTime = 0.0;
	};

	struct Insertion
	{
		double extraTime = DBL_MAX;
		size_t pickupPosition = 0;
		size_t dropoffPosition = 0;
	};

	// the passengers waiting

	std::vector<Passenger> passengers;

	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		recordWaiting(transitRequest.vehiclePad0);

		if (transitRequest.isFulfilled())
			continue;

		int passengerVehicleId = transitRequest.getVehicleId();
		double baseValue =
			passengerVehicleId == -1 ? 1.0 :
			isColonyVehicle(passengerVehicleId) ? 4.0 :
			isCombatVehicle(passengerVehicleId) ? 1.0 :
			2.0
		;

		passengers.push_back({&transitRequest, baseValue + getWaitingTurns(transitRequest.vehiclePad0)});

	}

	std::stable_sort(passengers.begin(), passengers.end(), [](Passenger const &a, Passenger const &b) { return a.value > b.value; });

	auto getTravelTime = [](Plan const &plan, MAP *origin, MAP *destination)
	{
		return origin == destination ? 0.0 : getVehicleTravelTime(plan.vehicleId, origin, destination);
	};

	// the time from a stop of the route to a tile, inflated on the first leg for turning off the course
	auto getLegTime = [&](Plan const &plan, size_t fromPosition, MAP *destination)
	{
		double legTime = getTravelTime(plan, plan.stops.at(fromPosition).tile, destination);

		if (fromPosition == 0 && legTime != INF && plan.courseDestination != nullptr)
		{
			// no change is free, a change of twice the distance left or more is a full reversal
			// the distance is not less than a turn: a transport about to arrive does not penalize a stop next to its destination

			double courseChange = getTravelTime(plan, plan.courseDestination, destination);
			double courseChangeRatio = courseChange == INF ? 1.0 : std::min(1.0, courseChange / (2.0 * std::max(1.0, plan.courseTravelTime)));
			legTime *= 1.0 + conf.ai_committedTargetGainMargin * courseChangeRatio;

		}

		return legTime;

	};

	// the cheapest places for the pickup and, not before it, the drop-off
	auto findInsertion = [&](Plan const &plan, MAP *pickupStop, MAP *dropoffStop)
	{
		Insertion best;
		double bestPickupExtra = DBL_MAX;
		size_t bestPickupPosition = 0;

		for (size_t position = plan.fixed; position <= plan.stops.size(); position++)
		{
			// the time added by sailing through the two tiles between the previous stop and the one at the position
			auto getExtraTime = [&](MAP *first, MAP *last) -> double
			{
				double toTime = getLegTime(plan, position - 1, first);
				double throughTime = getTravelTime(plan, first, last);

				if (toTime == INF || throughTime == INF)
					return DBL_MAX;

				if (position == plan.stops.size())
					return toTime + throughTime;

				double onwardTime = getTravelTime(plan, last, plan.stops.at(position).tile);

				if (onwardTime == INF)
					return DBL_MAX;

				return toTime + throughTime + onwardTime - getLegTime(plan, position - 1, plan.stops.at(position).tile);

			};

			double togetherExtra = getExtraTime(pickupStop, dropoffStop);

			if (togetherExtra < best.extraTime)
			{
				best = {togetherExtra, position, position};
			}

			if (bestPickupExtra != DBL_MAX)
			{
				double dropoffExtra = getExtraTime(dropoffStop, dropoffStop);

				if (dropoffExtra != DBL_MAX && bestPickupExtra + dropoffExtra < best.extraTime)
				{
					best = {bestPickupExtra + dropoffExtra, bestPickupPosition, position};
				}

			}

			double pickupExtra = getExtraTime(pickupStop, pickupStop);

			if (pickupExtra < bestPickupExtra)
			{
				bestPickupExtra = pickupExtra;
				bestPickupPosition = position;
			}

		}

		return best;

	};

	int transportSpeed = 0;
	std::vector<Plan> transportPlans;

	for (int vehicleId : seaTransportVehicleIds)
	{
		if (hasTask(vehicleId))
			continue;

		Plan plan;
		plan.vehicleId = vehicleId;
		plan.stops.push_back({getVehicleMapTile(vehicleId), false});
		transportSpeed = std::max(transportSpeed, getVehicleSpeed(vehicleId));

		if (canPickupPassengers(vehicleId))
		{
			plan.room = getTransportCapacity(vehicleId) - getTransportUsedCapacity(vehicleId);
		}

		MAP *destination = getVehicleMoveToDestination(vehicleId);

		if (destination != nullptr && destination != getVehicleMapTile(vehicleId))
		{
			double travelTime = getVehicleTravelTime(vehicleId, destination);

			if (travelTime != INF)
			{
				plan.courseDestination = destination;
				plan.courseTravelTime = travelTime;
			}

		}

		// the drop-offs of the passengers aboard: the nearest next, a colony first; one the transport cannot reach is left out

		std::vector<std::pair<MAP *, bool>> dropoffs;

		for (UnloadRequest &unloadRequest : aiData.transportControl.getSeaTransportUnloadRequests(vehicleId))
		{
			int passengerVehicleId = unloadRequest.getVehicleId();
			dropoffs.push_back({unloadRequest.destination, passengerVehicleId != -1 && isColonyVehicle(passengerVehicleId)});
		}

		while (!dropoffs.empty())
		{
			size_t bestIndex = 0;
			double bestTime = INF;
			bool bestColony = false;

			for (size_t index = 0; index < dropoffs.size(); index++)
			{
				double legTime = getLegTime(plan, plan.stops.size() - 1, dropoffs.at(index).first);
				bool colony = dropoffs.at(index).second;

				if (legTime != INF && (bestTime == INF || (colony && !bestColony) || (colony == bestColony && legTime < bestTime)))
				{
					bestIndex = index;
					bestTime = legTime;
					bestColony = colony;
				}

			}

			if (bestTime == INF)
				break;

			plan.stops.push_back({dropoffs.at(bestIndex).first, false});
			plan.baseTime += bestTime;
			plan.baseCount++;

			if (bestColony)
			{
				plan.fixed = plan.stops.size();
			}

			dropoffs.erase(dropoffs.begin() + bestIndex);

		}

		transportPlans.push_back(plan);

	}

	if (transportPlans.empty())
		return;

	for (Passenger &passenger : passengers)
	{
		passenger.dropoffStop = getRequestDropoffStop(*passenger.request, transportSpeed);
	}

	// every waiting passenger that is little out of the way of a transport with a route, the most valuable first
	auto takeOnTheWay = [&]()
	{
		for (Passenger &passenger : passengers)
		{
			if (passenger.request->isFulfilled())
				continue;

			Plan *bestPlan = nullptr;
			Insertion bestInsertion;

			for (Plan &plan : transportPlans)
			{
				if (plan.room <= 0 || plan.stops.size() == 1)
					continue;

				Insertion insertion = findInsertion(plan, passenger.request->origin, passenger.dropoffStop);

				if (insertion.extraTime >= bestInsertion.extraTime)
					continue;

				double extraTime = plan.extraTime + insertion.extraTime;

				if (extraTime > SEA_TRANSPORT_DETOUR_TOLERANCE && extraTime * plan.baseCount > SEA_TRANSPORT_DETOUR_RATIO * plan.baseTime)
					continue;

				bestPlan = &plan;
				bestInsertion = insertion;

			}

			if (bestPlan == nullptr)
				continue;

			// the drop-off goes in first: the pickup position is not after it
			bestPlan->stops.insert(bestPlan->stops.begin() + bestInsertion.dropoffPosition, {passenger.dropoffStop, false});
			bestPlan->stops.insert(bestPlan->stops.begin() + bestInsertion.pickupPosition, {passenger.request->origin, true});
			bestPlan->extraTime += bestInsertion.extraTime;
			bestPlan->room--;
			passenger.request->setSeaTransportVehicleId(bestPlan->vehicleId);

		}

	};

	while (true)
	{
		takeOnTheWay();

		// the next transport without a route: the best pair of it and a waiting passenger

		Plan *bestPlan = nullptr;
		Passenger *bestPassenger = nullptr;
		double bestScore = 0.0;

		for (Plan &plan : transportPlans)
		{
			if (plan.room <= 0 || plan.stops.size() > 1)
				continue;

			for (Passenger &passenger : passengers)
			{
				if (passenger.request->isFulfilled())
					continue;

				double reachTime = getLegTime(plan, 0, passenger.request->origin);

				if (reachTime == INF || getTravelTime(plan, passenger.request->origin, passenger.dropoffStop) == INF)
					continue;

				double score = passenger.value / (1.0 + std::max(reachTime, passenger.request->readyTime));

				if (score > bestScore)
				{
					bestPlan = &plan;
					bestPassenger = &passenger;
					bestScore = score;
				}

			}

		}

		if (bestPlan == nullptr)
			break;

		MAP *pickupStop = bestPassenger->request->origin;
		bestPlan->baseTime = getLegTime(*bestPlan, 0, pickupStop) + getTravelTime(*bestPlan, pickupStop, bestPassenger->dropoffStop);
		bestPlan->baseCount = 1;
		bestPlan->stops.push_back({pickupStop, true});
		bestPlan->stops.push_back({bestPassenger->dropoffStop, false});
		bestPlan->room--;
		bestPassenger->request->setSeaTransportVehicleId(bestPlan->vehicleId);

	}

	// the transport sails to its first stop

	for (Plan &plan : transportPlans)
	{
		if (plan.stops.size() == 1)
			continue;

		Stop const &nextStop = plan.stops.at(1);

		setTask(Task(plan.vehicleId, nextStop.pickup ? TT_LOAD : TT_UNLOAD, nextStop.tile));
		trace("\t%s task [%4d]: %s\n", nextStop.pickup ? "load" : "unload", plan.vehicleId, getLocationString(nextStop.tile));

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

void popPodStrategy(int transportVehicleId)
{
	MAP *nearestPodLocation = getClosestPod(transportVehicleId);

	if (nearestPodLocation == nullptr)
		return;

	// go to destination

	setTask(Task(transportVehicleId, TT_MOVE, nearestPodLocation));

}

