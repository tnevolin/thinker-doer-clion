
#include "wtp_aiTask.h"

#include "wtp_game.h"
#include "wtp_mod.h"
#include "wtp_aiMove.h"
#include "wtp_aiMoveCombat.h"
#include "wtp_aiRoute.h"
#include "wtp_autoplay.h"

static char const *taskTypeNames[]
{
	"NONE",				//  0
	"KILL",				//  1
	"SKIP",				//  2
	"BUIL",				// 	3
	"LOAD",				//  4
	"BOAR",				//  5
	"UNLO",				//  6
	"UNBO",				//  7
	"TERR",				//  8
	"HOLD",				//  9
	"ALER",				// 10
	"MOVE",				// 11
	"ARTC",				// 12
	"MELE",				// 13
	"ARTI",				// 14
	"CONV",				// 15
	"defend",			// 16
	"cover",			// 17
	"gather",			// 18
	"march",			// 19
	"wait",				// 20
	"hunt",				// 21
	"pod",				// 22
};

// TaskHeap

void TaskHeap::add(Task  &task)
{
	tasks.push_back(task);
}

Task *TaskHeap::get()
{
	if (tasks.empty())
		return nullptr;

	Task &highestPriorityTask = *std::max_element(tasks.begin(), tasks.end());
	return &highestPriorityTask;

}

// Task

// the relative health below which a copter does not attack if it cannot return to an airbase the same turn
// it loses health every turn in the field: a weaker one would not survive the turn
static double constexpr COPTER_FIELD_MIN_RELATIVE_HEALTH = 0.7;

/*
A copter attack costs one move. The copter attacks if it can still return to an airbase the same turn
or is healthy enough to spend the turn in the field.
*/
static bool isCopterAttackSafe(int vehicleId)
{
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	MAP *airbase = getNearestAirbase(aiFactionId, vehicleTile);

	if (airbase != nullptr)
	{
		int returnMoves = getRange(vehicleTile, airbase) * Rules->move_rate_roads;

		if (getVehicleRemainingMoves(vehicleId) - Rules->move_rate_roads >= returnMoves)
			return true;

	}

	return getVehicleRelativeHealth(vehicleId) >= COPTER_FIELD_MIN_RELATIVE_HEALTH;

}

Task::Task(int  _vehicleId, TaskType  _type, MAP const *_destination, MAP const *_attackTarget, int  _parameter)
: vehiclePad0(Vehs[_vehicleId].pad_0), type(_type), destination(const_cast<MAP *>(_destination)), attackTarget(const_cast<MAP *>(_attackTarget)), parameter(_parameter)
{}
Task::Task(int  _vehicleId, TaskType  _type, MAP const *_destination, MAP const *_attackTarget)
: Task(_vehicleId, _type, _destination, _attackTarget, -1)
{}
Task::Task(int  _vehicleId, TaskType  _type, MAP const *_destination, int _parameter)
: Task(_vehicleId, _type, _destination, nullptr, _parameter)
{}
Task::Task(int  _vehicleId, TaskType  _type, MAP const *_destination)
: Task(_vehicleId, _type, _destination, nullptr, -1)
{}
Task::Task(int  _vehicleId, TaskType  _type)
: Task(_vehicleId, _type, nullptr, nullptr, -1)
{}

bool Task::operator<(Task  &other)
{
	return priority < other.priority;
}

char const *Task::getTaskTypeName(TaskType  taskType)
{
	return taskTypeNames[taskType];
}

char const *Task::typeName()
{
	return taskTypeNames[this->type];
}

int Task::getVehicleId()
{
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		
		if (vehicle->pad_0 == vehiclePad0)
		{
			return vehicleId;
		}
		
	}
	
	return -1;
	
}

VEH *Task::getTaskVehicle()
{
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);

		if (vehicle->pad_0 == vehiclePad0)
		{
			return vehicle;
		}

	}

	return nullptr;

}

void Task::clearDestination()
{
	destination = nullptr;
	attackTarget = nullptr;
}

void Task::setDestination(MAP  *_destination)
{
	assert(_destination >= *MapTiles && _destination < *MapTiles + *MapAreaTiles);
	this->destination = _destination;
}

/**
Returns vehicle destination if specified.
Otherwise, current vehicle location.
*/
MAP *Task::getDestination()
{
	int vehicleId = getVehicleId();
	
	// unknown vehicle
	
	if (vehicleId == -1)
		return nullptr;
	
	// return destination if set
	
	if (destination != nullptr)
	{
		return destination;
	}
	
	// otherwise, return vehicle location
	
	return getVehicleMapTile(vehicleId);
	
}

MAP *Task::getAttackTarget()
{
	int vehicleId = getVehicleId();

	if (vehicleId == -1)
		return nullptr;
	
	if (attackTarget != nullptr)
	{
		return attackTarget;
	}
	else
	{
		return nullptr;
	}
	
}

int Task::getDestinationRange()
{
	// no range for no destination

	if (destination == nullptr)
		return 0;

	assert(isOnMap(destination));
	
	int x = getX(destination);
	int y = getY(destination);

	int vehicleId = getVehicleId();

	if (vehicleId == -1)
	{
		debug("Task::getDestinationRange()\n");
		debug("\tERROR: cannot find vehicle id by pad_0.\n");
		return 0;
	}

	VEH *vehicle = getVehicle(vehicleId);

	return map_range(vehicle->x, vehicle->y, x, y);

}

/*
returns reference to static buffer
not thread-safe, not reentrant
uses rotating buffers to allow up to 10 calls withing a single debug statement
*/
char *Task::toString()
{
	static int constexpr BUFFER_COUNT = 10;
	static int constexpr BUFFER_SIZE = 100;
	
    static char buffers[BUFFER_COUNT][BUFFER_SIZE];
    static int index = 0;
    
    int i = index;
    index = (index + 1) % BUFFER_COUNT;
    
    int vehicleId = getVehicleIdByPad0(vehiclePad0);
    
	if (vehicleId == -1)
	{
		snprintf(buffers[i], sizeof(buffers[i]), "ERROR: vehicleId is not found for pad0: {%4d}", vehiclePad0);
	}
	else
	{
		VEH &vehicle = Vehs[vehicleId];
		snprintf
		(
			buffers[i],
			sizeof(buffers[i]),
			"{%4d} (%3d,%3d) %-32s %-4s -> %s/%s"
			, vehiclePad0, vehicle.x, vehicle.y, vehicle.name()
			, typeName()
			, getLocationString(destination)
			, getLocationString(attackTarget)
		);
	}
	
    return buffers[i];
    
}

static char const *getAttackSkipResult(int vehicleId, MAP *target);

/**
A transfer between a land passenger and a sea transport costs the passenger one road move, as much as it has left.
*/
static void spendTransferMoves(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	vehicle->moves_spent += std::min(Rules->move_rate_roads, std::max(0, getVehicleRemainingMoves(vehicleId)));
}

/**
Puts the passenger on the sea transport if they are adjacent (or in the same tile) and the transport has room.
Returns true if the passenger is aboard.
Nothing changes otherwise: a passenger is never left at sea without a transport.
Either side can call it, so the result does not depend on who comes to the rendezvous first.
byTransport only tells the journal who completed the transfer.
*/
static bool boardPassenger(int passengerVehicleId, int seaTransportVehicleId, bool byTransport)
{
	VEH *passengerVehicle = getVehicle(passengerVehicleId);
	VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);

	if (isVehicleOnTransport(passengerVehicleId, seaTransportVehicleId))
		return true;

	// a land unit, wherever it stands: on land or in a sea base

	if (passengerVehicle->triad() != TRIAD_LAND)
		return false;

	if (map_range(passengerVehicle->x, passengerVehicle->y, seaTransportVehicle->x, seaTransportVehicle->y) > 1)
		return false;

	if (getTransportRemainingCapacity(seaTransportVehicleId) == 0)
	{
		debug("\ttransport [%3d] is full, passenger [%3d] waits\n", seaTransportVehicleId, passengerVehicleId);
		return false;
	}

	debug("\tboard passenger: [%3d] %s->%s\n", passengerVehicleId, getLocationString({passengerVehicle->x, passengerVehicle->y}), getLocationString({seaTransportVehicle->x, seaTransportVehicle->y}));
	veh_put(passengerVehicleId, seaTransportVehicle->x, seaTransportVehicle->y);
	board(passengerVehicleId, seaTransportVehicleId);

	if (!isVehicleOnTransport(passengerVehicleId, seaTransportVehicleId))
	{
		debug("ERROR: passenger [%3d] is not aboard transport [%3d] after boarding\n", passengerVehicleId, seaTransportVehicleId);
		return false;
	}

	spendTransferMoves(passengerVehicleId);
	autoplay_journal_transfer(passengerVehicleId, seaTransportVehicleId, true, byTransport);

	return true;

}

/**
Puts the passenger from the sea transport onto the land stop if the transport is adjacent to it and the stop is not held by an enemy.
Returns true if the passenger is on the stop (or was already off the transport).
Nothing changes otherwise: the passenger stays aboard.
Either side can call it, so the result does not depend on who comes to the rendezvous first.
*/
static bool disembarkPassenger(int passengerVehicleId, int seaTransportVehicleId, MAP *landStop, bool byTransport)
{
	VEH *passengerVehicle = getVehicle(passengerVehicleId);
	VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);

	if (!isVehicleOnTransport(passengerVehicleId, seaTransportVehicleId))
		return false;

	if (map_range(seaTransportVehicle->x, seaTransportVehicle->y, getX(landStop), getY(landStop)) > 1)
		return false;

	int occupantFactionId = veh_who(getX(landStop), getY(landStop));

	if (occupantFactionId != -1 && !isFriendly(passengerVehicle->faction_id, occupantFactionId))
	{
		debug("\tlanding stop %s is held by an enemy, passenger [%3d] stays aboard\n", getLocationString(landStop), passengerVehicleId);
		return false;
	}

	debug("\tunboard passenger: [%3d] %s->%s\n", passengerVehicleId, getLocationString({passengerVehicle->x, passengerVehicle->y}), getLocationString(landStop));
	veh_put(passengerVehicleId, getX(landStop), getY(landStop));
	unboard(passengerVehicleId);
	spendTransferMoves(passengerVehicleId);
	autoplay_journal_transfer(passengerVehicleId, seaTransportVehicleId, false, byTransport);

	return true;

}

int Task::execute()
{
	debug("Task::execute()\n");

	int vehicleId = getVehicleId();

	if (vehicleId == -1)
	{
		debug("ERROR: cannot find vehicle id by pad_0.\n");
		return leaveVehicleForNow();
	}

	// the task may remove itself, so it is marked before it runs
	this->executed = true;
	return execute(vehicleId);

}

int Task::execute(int vehicleId)
{
	debug("Task::execute(%d)\n", vehicleId);

	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);

	// a pod task is dropped before the vehicle moves if another vehicle has claimed the pod: it is moving there or has it for the final target,
	// as a vehicle that walks to a transport or rides it
	// an attack on a target that is gone is dropped before the vehicle moves: its moves are left to the other tasks

	if (pod && destination != nullptr && vehicleTile != destination)
	{
		// the vehicle table is scanned: the turn start vehicle lists are stale after a vehicle is killed during the turn

		for (int otherVehicleId = 0; otherVehicleId < *VehCount; otherVehicleId++)
		{
			if (otherVehicleId == vehicleId || Vehs[otherVehicleId].faction_id != aiFactionId || !isCombatVehicle(otherVehicleId))
				continue;

			if (getVehicleMoveToDestination(otherVehicleId) == destination || getVehicleTarget(otherVehicleId) == destination)
			{
				complete();
				return EM_NEXT;
			}

		}

	}

	if ((type == TT_MELEE_ATTACK || type == TT_ARTILLERY_ATTACK) && attackTarget != nullptr && destination != nullptr && vehicleTile != destination)
	{
		char const *skipResult = getAttackSkipResult(vehicleId, attackTarget);

		if (skipResult != nullptr)
		{
			// a task on a target that is gone is the common case: no row for it
			if (strcmp(skipResult, "skip-empty") != 0)
			{
				autoplay_journal_attack(vehicleId, type == TT_MELEE_ATTACK ? "melee" : "fire", skipResult, getX(attackTarget), getY(attackTarget), -1);
			}

			complete();
			return EM_NEXT;
		}

	}

	// a passenger that is aboard has boarded: a move order to the pickup stop would release it from the transport

	if (type == TT_BOARD && getVehicleTransportId(vehicleId) != -1)
	{
		complete();
		return leaveVehicleForNow();
	}

	// a passenger aboard steps ashore when the transport is at the drop-off and waits aboard until then
	// a move order from the sea would release it from the transport

	if (type == TT_UNBOARD && destination != nullptr)
	{
		int seaTransportVehicleId = getVehicleTransportId(vehicleId);

		if (seaTransportVehicleId != -1)
		{
			if (disembarkPassenger(vehicleId, seaTransportVehicleId, destination, false))
			{
				complete();
			}

			return leaveVehicleForNow();
		}

	}

	// move

	if (destination != nullptr && vehicleTile != destination)
	{
		// proceed to destination

		debug("[%4d] %s -> %s\n", vehicleId, getLocationString({vehicle->x, vehicle->y}), getLocationString(destination));

		setMoveTo(vehicleId, destination);

		// make sure to declare vendetta if moving into neutral base

		if (getRange(vehicleTile, destination) == 1 && getVehicleRemainingMoves(vehicleId) >= Rules->move_rate_roads && isBaseAt(destination))
		{
			int destinationOwner = static_cast<uint8_t>(destination->owner);

			if (destinationOwner != -1 && isNeutral(vehicle->faction_id, destinationOwner))
			{
				enemies_war(vehicle->faction_id, destinationOwner);
			}

		}

		return carryOutVehicleOrder();

	}

	// execute action

	return executeAction(vehicleId);

}

int Task::executeAction(int  vehicleId)
{
	debug("Task::executeAction(%d)\n", vehicleId);
	
	switch (type)
	{
	case TT_NONE:
		return executeNone(vehicleId);

	case TT_KILL:
		return executeKill(vehicleId);

	case TT_SKIP:
		return executeSkip(vehicleId);

	case TT_BUILD:
		return executeBuild(vehicleId);

	case TT_LOAD:
		return executeLoad(vehicleId);

	case TT_BOARD:
		return executeBoard(vehicleId);

	case TT_UNLOAD:
		return executeUnload(vehicleId);

	case TT_UNBOARD:
		return executeUnboard(vehicleId);

	case TT_TERRAFORM:
		return executeTerraformingAction(vehicleId);

	case TT_HOLD:
		return executeHold(vehicleId);

	case TT_ALERT:
		return executeAlert(vehicleId);

	case TT_MOVE:
		return executeMove(vehicleId);

	case TT_ARTIFACT_CONTRIBUTE:
		return executeArtifactContribute(vehicleId);

	case TT_MELEE_ATTACK:
		return executeAttack(vehicleId);

	case TT_ARTILLERY_ATTACK:
		return executeLongRangeFire(vehicleId);

	case TT_CONVOY:
		return executeConvoy(vehicleId);

	default:
		return leaveVehicleForNow();
	
	}
	
}

void Task::complete()
{
	robin_hood::unordered_flat_map<int, TaskHeap>::iterator heapIterator = aiData.tasks.find(this->vehiclePad0);

	if (heapIterator == aiData.tasks.end())
		return;

	std::vector<Task> &heapTasks = heapIterator->second.tasks;

	for (std::vector<Task>::iterator taskIterator = heapTasks.begin(); taskIterator != heapTasks.end(); taskIterator++)
	{
		if (&*taskIterator == this)
		{
			heapTasks.erase(taskIterator);
			break;
		}
	}

	if (heapTasks.empty())
	{
		aiData.tasks.erase(heapIterator);
	}

}

void Task::captureBase(int vehicleId)
{
	setMoveTo(vehicleId, attackTarget);

	// the move captures the base and completes the task: the vehicle goes on to its next task or to the default move

	complete();

}

/*
Checks if the faction of the vehicle is hostile to any of the vehicles at the attack target or, if there are none, to the base.
Own and pact vehicles do not count: a tile with nobody else is empty.
Relations can change during the turn and attacking a non hostile faction triggers a vendetta.
A target with nobody there is left to the attack logic.
*/
static bool isAttackTargetHostile(int vehicleId, MAP const *target)
{
	int factionId = getVehicle(vehicleId)->faction_id;
	if (non_pact_unit_at(getX(target), getY(target), factionId))
	{
		int vehicleAtTarget = veh_at(getX(target), getY(target));
		// the vehicles of one tile can be of different factions, the attack goes to the hostile ones
		return is_attack_hostile(factionId, Vehs[stack_attack_target(vehicleAtTarget, factionId)].faction_id);
	}

	int baseId = base_at(getX(target), getY(target));

	return baseId == -1 || isHostile(factionId, Bases[baseId].faction_id);

}

/*
Checks if an attack on the target is still worth it: the target is hostile and there is somebody to attack or a base to capture.
Returns the journal result of the attack that is skipped or nullptr if the attack goes on.
*/
static char const *getAttackSkipResult(int vehicleId, MAP *target)
{
	if (!isAttackTargetHostile(vehicleId, target))
		return "skip-not-hostile";

	if (non_pact_unit_at(getX(target), getY(target), getVehicle(vehicleId)->faction_id))
		return nullptr;

	if (map_has_item(target, BIT_BASE_IN_TILE) && isUnitCanCaptureBase(getVehicle(vehicleId)->unit_id, target))
		return nullptr;

	return "skip-empty";

}

// the melee attack ordered last: the engine may refuse it without any move
static struct
{
	int vehiclePad0 = -1;
	int x = -1;
	int y = -1;
	int movesSpent = 0;
	MAP *target = nullptr;
} pendingMeleeAttack;

/*
Called when the engine asks for the next move of the vehicle.
A melee attack that left the vehicle where it was with the moves it had was refused by the engine: the task is dropped.
Otherwise the engine would ask for the same attack again and again.
*/
void checkRefusedMeleeAttack(int vehicleId)
{
	VEH &vehicle = Vehs[vehicleId];

	if (pendingMeleeAttack.vehiclePad0 != vehicle.pad_0)
		return;

	pendingMeleeAttack.vehiclePad0 = -1;

	if (vehicle.x != pendingMeleeAttack.x || vehicle.y != pendingMeleeAttack.y || vehicle.moves_spent != pendingMeleeAttack.movesSpent)
		return;

	MAP *target = pendingMeleeAttack.target;
	autoplay_journal_attack(vehicleId, "melee", "refused", getX(target), getY(target), -1);

	TaskHeap &taskHeap = getTaskHeap(vehicleId);

	for (Task &task : taskHeap.tasks)
	{
		if (task.type == TT_MELEE_ATTACK && task.attackTarget == target)
		{
			task.complete();
			break;
		}
	}

}

int Task::executeNone(int)
{
	debug("Task::executeNone\n");

	return leaveVehicleForNow();

}

int Task::executeKill(int vehicleId)
{
	debug("Task::executeKill\n");

	// the vehicle is gone

	complete();
	mod_veh_kill(vehicleId);
	return EM_DONE;

}

int Task::executeSkip(int vehicleId)
{
	debug("Task::executeSkip\n");

	complete();
	return finishVehicleTurn(vehicleId);

}

int Task::executeBuild(int vehicleId)
{
	debug("Task::executeBuild\n");

	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);

	// check there is no adjacent bases

	for (MAP *adjacentTile : getBaseAdjacentTiles(vehicle->x, vehicle->y, true))
	{
		// base in tile

		if (map_has_item(adjacentTile, BIT_BASE_IN_TILE))
		{
			complete();
			return finishVehicleTurn(vehicleId);
		}

	}

	// remove fungus and rocks if any before building

	vehicleTile->items &= ~((uint32_t)BIT_FUNGUS);
	if (map_rockiness(vehicleTile) == 2)
	{
		vehicleTile->val3 &= ~((byte)TILE_ROCKY);
		vehicleTile->val3 |= (byte)TILE_ROLLING;
	}

	// make all tiles visible around base

	for (MAP *tile : getBaseRadiusTiles(vehicle->x, vehicle->y, true))
	{
		setMapTileVisibleToFaction(tile, vehicle->faction_id);
	}

	// build base

	// the colony is consumed: the vehicle is gone

	complete();
	action_build(vehicleId, 0);

	return EM_DONE;

}

/**
The sea transport takes aboard the passengers of its transit requests that are already adjacent.
The other passengers are boarded by themselves when they come (executeBoard).
*/
int Task::executeLoad(int seaTransportVehicleId)
{
	debug("Task::executeLoad\n");

	bool allAboard = true;

	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		if (transitRequest.getSeaTransportVehicleId() != seaTransportVehicleId)
			continue;

		int passengerVehicleId = transitRequest.getVehicleId();

		if (passengerVehicleId == -1)
		{
			debug("\tpassenger is not found\n");
			continue;
		}

		if (!boardPassenger(passengerVehicleId, seaTransportVehicleId, true))
		{
			allAboard = false;
		}

	}

	// the transport keeps its moves while passengers are still coming

	if (!allAboard)
		return leaveVehicleForNow();

	return finishVehicleTurn(seaTransportVehicleId);

}

/**
The passenger waits at the pickup stop to be taken aboard.
If the transport assigned to it is already adjacent, it boards.
*/
int Task::executeBoard(int vehicleId)
{
	debug("Task::executeBoard\n");

	int vehiclePad0 = getVehicle(vehicleId)->pad_0;

	for (TransitRequest &transitRequest : aiData.transportControl.transitRequests)
	{
		if (transitRequest.vehiclePad0 != vehiclePad0 || !transitRequest.isFulfilled())
			continue;

		int seaTransportVehicleId = transitRequest.getSeaTransportVehicleId();

		if (seaTransportVehicleId != -1 && boardPassenger(vehicleId, seaTransportVehicleId, false))
		{
			complete();
			return leaveVehicleForNow();
		}

	}

	return finishVehicleTurn(vehicleId);

}

int Task::executeUnload(int vehicleId)
{
	debug("Task::executeUnload\n");

	MAP *vehicleTile = getVehicleMapTile(vehicleId);

	// put the passengers ashore at the drop-off: the ones that were not taken off here are taken off by their own unboard task

	for (UnloadRequest &unloadRequest : aiData.transportControl.getSeaTransportUnloadRequests(vehicleId))
	{
		// correct location

		if (unloadRequest.destination != vehicleTile)
			continue;

		// passenger

		int passengerVehicleId = unloadRequest.getVehicleId();

		if (passengerVehicleId == -1)
			continue;

		disembarkPassenger(passengerVehicleId, vehicleId, unloadRequest.unboardLocation, true);

	}

	// wait

	return finishVehicleTurn(vehicleId);

}

int Task::executeUnboard(int vehicleId)
{
	debug("Task::executeUnboard\n");

	// ashore at the landing stop
	complete();
	return finishVehicleTurn(vehicleId);

}

int Task::executeTerraformingAction(int vehicleId)
{
	debug("Task::executeTerraformingAction\n");

	// execute terraforming action

	int action = this->parameter;
	complete();
	setTerraformingAction(vehicleId, action);
	return carryOutVehicleOrder();

}

int Task::executeHold(int vehicleId)
{
	debug("Task::executeHold\n");

	MAP *vehicleTile = getVehicleMapTile(vehicleId);

	// set order

	setVehicleOrder(vehicleId, ORDER_HOLD);

	if (isLandArtilleryVehicle(vehicleId) && map_has_item(vehicleTile, BIT_BASE_IN_TILE))
	{
		// set land artillery on alert

		setVehicleOnAlert(vehicleId);

	}

	complete();
	return finishVehicleTurn(vehicleId);

}

int Task::executeAlert(int vehicleId)
{
	debug("Task::executeAlert\n");

	// set order

	setVehicleOnAlert(vehicleId);

	complete();
	return finishVehicleTurn(vehicleId);

}

int Task::executeMove(int vehicleId)
{
	debug("Task::executeMove\n");

	// at the destination

	complete();
	return finishVehicleTurn(vehicleId);

}

int Task::executeArtifactContribute(int vehicleId)
{
	debug("Task::executeArtifactContribute\n");

	MAP *vechileTile = getVehicleMapTile(vehicleId);

	// in own base

	int baseId = getBaseAt(vechileTile);
	if (baseId != -1)
	{
		BASE *base = getBase(baseId);

		if (base->faction_id == aiFactionId)
		{
			// base is building project

			if (isBaseBuildingProject(baseId))
			{
				// destroy vehicle and contribute to project

				int mineralContribution = getArtifactMineralContribution(vehicleId);
				// the vehicle is gone

				complete();
				killVehicle(vehicleId);
				base->minerals_accumulated += mineralContribution;

				return EM_DONE;

			}

		}

	}

	// otherwise, skip

	complete();
	return finishVehicleTurn(vehicleId);

}

/*
An attack outside a planned strike is made only if it pays against the defender it meets:
the value of one kill times the chance to win, minus the expected loss of the attacker (a missile is lost whatever the outcome)
and minus the retaliation the attack adds next turn (negative where the attack position is safer than where the attacker stands).
The effect is the one the planning uses, with the actual defender instead of the average one.
*/
bool Task::isAttackPaying(int vehicleId, int defenderVehicleId, bool artillery) const
{
	if (planned || killValue <= 0.0 || defenderVehicleId < 0)
		return true;

	VEH &vehicle = Vehs[vehicleId];
	VEH &defenderVehicle = Vehs[defenderVehicleId];

	double combatEffect =
		aiData.combatEffectTable.getUnitCombatEffect(vehicle.faction_id, vehicle.unit_id, defenderVehicle.faction_id, defenderVehicle.unit_id, artillery ? EM_ARTILLERY : EM_MELEE, destination, attackTarget)
		* getVehicleStrenghtMultiplier(vehicleId) / getVehicleStrenghtMultiplier(defenderVehicleId)
		* effectCoefficient
	;

	// an alien stack may be captured instead: without a fight and a loss

	double alienCaptureChance = 0.0;
	auto enemyStackIterator = aiData.enemyStacks.find(attackTarget);

	if (!artillery && vehicle.triad() != TRIAD_AIR && enemyStackIterator != aiData.enemyStacks.end())
	{
		alienCaptureChance = getAlienCaptureChance(enemyStackIterator->second, effectCoefficient >= 1.0);
	}

	double winningProbability = alienCaptureChance + (1.0 - alienCaptureChance) * getWinningProbability(combatEffect);
	double loss = vehicle.is_missile() ? ownValue : (1.0 - winningProbability) * ownValue;

	return killValue * winningProbability - loss - retaliationLoss > 0.0;

}

int Task::executeAttack(int vehicleId)
{
	debug("Task::executeAttack\n");

	// check attackLocation

	if (attackTarget == nullptr)
	{
		complete();
		return EM_NEXT;
	}

	// a copter does not attack if it would be stuck in the field too weak to survive it

	if (isCopterVehicle(vehicleId) && !isCopterAttackSafe(vehicleId))
	{
		autoplay_journal_attack(vehicleId, "melee", "skip-copter-unsafe", getX(attackTarget), getY(attackTarget), -1);
		complete();
		return EM_NEXT;
	}

	assert(isOnMap(attackTarget));

	// the target may not be hostile anymore

	if (!isAttackTargetHostile(vehicleId, attackTarget))
	{
		autoplay_journal_attack(vehicleId, "melee", "skip-not-hostile", getX(attackTarget), getY(attackTarget), -1);
		complete();
		return EM_NEXT;
	}

	// get base and vehicle at attackLocation

	bool baseAtAttackLocation = map_has_item(attackTarget, BIT_BASE_IN_TILE);
	bool vehicleAtAttackLocation = non_pact_unit_at(getX(attackTarget), getY(attackTarget), getVehicle(vehicleId)->faction_id);

	// nobody is there

	if (!vehicleAtAttackLocation)
	{
		// empty base - capture it if the unit can

		if (baseAtAttackLocation && isUnitCanCaptureBase(getVehicle(vehicleId)->unit_id, attackTarget))
		{
			autoplay_journal_attack(vehicleId, "melee", "capture", getX(attackTarget), getY(attackTarget), -1);
			captureBase(vehicleId);
			return carryOutVehicleOrder();
		}

		// nothing to attack - the task is complete and the next one takes over

		complete();
		return EM_NEXT;

	}

	// get defender

	int defenderVehicleId = stack_attack_target(veh_at(getX(attackTarget), getY(attackTarget)), getVehicle(vehicleId)->faction_id);

	if (defenderVehicleId == -1)
	{
		complete();
		return EM_NEXT;
	}

	// the defender the engine sends against this attacker

	int bestDefenderVehicleId = wtp_find_defender(defenderVehicleId, vehicleId, 0);

	if (!isAttackPaying(vehicleId, bestDefenderVehicleId, false))
	{
		autoplay_journal_attack(vehicleId, "melee", "skip-not-paying", getX(attackTarget), getY(attackTarget), bestDefenderVehicleId);
		complete();
		return EM_NEXT;
	}

	// proceed with attack

	autoplay_journal_attack(vehicleId, "melee", "attack", getX(attackTarget), getY(attackTarget), defenderVehicleId);

	VEH *vehicle = getVehicle(vehicleId);
	pendingMeleeAttack = {vehicle->pad_0, vehicle->x, vehicle->y, vehicle->moves_spent, attackTarget};

	setMoveTo(vehicleId, attackTarget);
	return carryOutVehicleOrder();

}

int Task::executeLongRangeFire(int vehicleId)
{
	debug("Task::executeLongRangeFire\n");

	// check attackLocation

	if (attackTarget == nullptr)
	{
		complete();
		return EM_NEXT;
	}

	debug("\t^ %s\n", getLocationString(attackTarget));

	// the target may not be hostile anymore

	if (!isAttackTargetHostile(vehicleId, attackTarget))
	{
		autoplay_journal_attack(vehicleId, "fire", "skip-not-hostile", getX(attackTarget), getY(attackTarget), -1);
		complete();
		return EM_NEXT;
	}

	// get base and vehicle at attackLocation

	bool baseAtAttackLocation = map_has_item(attackTarget, BIT_BASE_IN_TILE);
	bool vehicleAtAttackLocation = non_pact_unit_at(getX(attackTarget), getY(attackTarget), getVehicle(vehicleId)->faction_id);

	// nobody is there

	if (!vehicleAtAttackLocation)
	{
		// empty base - capture it if the unit can

		if (baseAtAttackLocation && isUnitCanCaptureBase(getVehicle(vehicleId)->unit_id, attackTarget))
		{
			autoplay_journal_attack(vehicleId, "fire", "capture", getX(attackTarget), getY(attackTarget), -1);
			captureBase(vehicleId);
			return carryOutVehicleOrder();
		}

		// nothing to attack - the task is complete and the next one takes over

		complete();
		return EM_NEXT;

	}

	// an artillery duel risks the attacker: the defender the engine sends is the artillery of the stack if it has one
	// a bombardment risks nothing

	int defenderVehicleId = stack_attack_target(veh_at(getX(attackTarget), getY(attackTarget)), getVehicle(vehicleId)->faction_id);
	int bestDefenderVehicleId = defenderVehicleId == -1 ? -1 : wtp_find_defender(defenderVehicleId, vehicleId, 1);

	if (bestDefenderVehicleId >= 0 && can_arty(Vehs[bestDefenderVehicleId].unit_id, true) && !isAttackPaying(vehicleId, bestDefenderVehicleId, true))
	{
		autoplay_journal_attack(vehicleId, "fire", "skip-not-paying", getX(attackTarget), getY(attackTarget), bestDefenderVehicleId);
		complete();
		return EM_NEXT;
	}

	// long range fire

	autoplay_journal_attack(vehicleId, "fire", "fire", getX(attackTarget), getY(attackTarget), veh_at(getX(attackTarget), getY(attackTarget)));
	longRangeFire(vehicleId, attackTarget);
	return carryOutVehicleOrder();

}

int Task::executeConvoy(int vehicleId)
{
	debug("Task::executeConvoy\n");

	// set order

	// set_convoy uses ResType which is 1 bigger than BaseResType
	int resourceType = parameter + 1;
	complete();
	set_convoy(vehicleId, static_cast<ResType>(resourceType));
	setVehicleOrder(vehicleId, ORDER_CONVOY);
	return finishVehicleTurn(vehicleId);

}

// static functions

bool compareTaskPriorityDescending(Task  &a, Task  &b)
{
	return a.priority > b.priority;
}

// pass copy
void setTask(Task task)
{
	int vehicleId = task.getVehicleId();
	VEH &vehicle = Vehs[vehicleId];
	debug("setTask( vehicleId=%4d type=%2d )\n", vehicleId, task.type);

	if (aiData.tasks.find(vehicle.pad_0) == aiData.tasks.end())
	{
		aiData.tasks.emplace(vehicle.pad_0, TaskHeap());
	}

	TaskHeap &vehicleTaskHeap = aiData.tasks.at(vehicle.pad_0);
	vehicleTaskHeap.add(task);

	aiData.taskedVehiclePad0s.insert(vehicle.pad_0);

}

/*
Sends a needlejet or copter to the nearest airbase.
*/
void setAirbaseReturnTask(int vehicleId)
{
	MAP *airbase = getNearestAirbase(aiFactionId, getVehicleMapTile(vehicleId));

	if (airbase == nullptr)
		return;

	if (getVehicleMapTile(vehicleId) == airbase)
	{
		setTask(Task(vehicleId, TT_HOLD, airbase));
	}
	else
	{
		setTask(Task(vehicleId, TT_MOVE, airbase));
	}

}

bool hasBeenTasked(int  vehicleId)
{
	return aiData.taskedVehiclePad0s.contains(Vehs[vehicleId].pad_0);
}

bool hasTask(int  vehicleId)
{
	return (aiData.tasks.find(Vehs[vehicleId].pad_0) != aiData.tasks.end());
}

void deleteVehicleTasks(int  vehicleId)
{
	VEH &vehicle = Vehs[vehicleId];
	aiData.tasks.erase(vehicle.pad_0);
}

// returns vehicle task heap
// automatically constructs TaskHeap if was not exist
TaskHeap &getTaskHeap(int  vehicleId)
{
	int vehiclePad0 = Vehs[vehicleId].pad_0;

	if (aiData.tasks.find(vehiclePad0) == aiData.tasks.end())
	{
		aiData.tasks.emplace(vehiclePad0, TaskHeap());
	}

	return aiData.tasks.at(vehiclePad0);

}

// returns highest priority task
Task *getTask(int  vehicleId)
{
	int vehiclePad0 = Vehs[vehicleId].pad_0;

	if (aiData.tasks.find(vehiclePad0) == aiData.tasks.end())
		return nullptr;

	return aiData.tasks.at(vehiclePad0).get();

}

