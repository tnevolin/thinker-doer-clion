#pragma once

#include "engine.h"

enum TaskType
{
	TT_NONE,					//  0
	TT_KILL,					//  1
	TT_SKIP,					//  2
	TT_BUILD,					// 	3
	TT_LOAD,					//  4
	TT_BOARD,					//  5
	TT_UNLOAD,					//  6
	TT_UNBOARD,					//  7
	TT_TERRAFORM,				//  8
	TT_HOLD,					//  9
	TT_ALERT,					// 10
	TT_MOVE,					// 11
	TT_ARTIFACT_CONTRIBUTE,		// 12
	TT_MELEE_ATTACK,			// 13
	TT_ARTILLERY_ATTACK,		// 14
	TT_CONVOY,					// 15
	// what a combat vehicle goes to its target for: these are stored with the target only, the vehicle executes hold, move or attack
	TT_DEFEND,					// 16
	TT_COVER,					// 17
	TT_GATHER,					// 18
	TT_MARCH,					// 19
	TT_WAIT,					// 20
	TT_HUNT,					// 21
	TT_POD,						// 22
};

// where a vehicle goes over several turns and what it does there
struct VehicleTarget
{
	MAP const *tile = nullptr;
	TaskType taskType = TT_NONE;
};

struct Task;

struct TaskHeap
{
	std::vector<Task> tasks {};

	void add(Task &task);
	Task *get();

};

struct Task
{
	int vehiclePad0;
	TaskType type;
	MAP *destination;
	MAP *attackTarget;
	int parameter;
	double priority = 0.0;
	int baseId = -1;
	bool executed = false;
	// a move to a pod: dropped if another vehicle has claimed the pod
	bool pod = false;
	// planning: the task occupies the vehicle to the end of the turn, so the tasks below it in the pool are never reached
	bool terminal = false;
	// planning: a multi turn movement
	bool remote = false;
	// planning: the transit translates the task after the selection into the movement, boarding or unboarding the vehicle actually does
	bool transit = false;
	// planning: where the vehicle goes over several turns, remembered for the next turn; nullptr if there is nothing to remember
	MAP const *target = nullptr;
	// what the vehicle goes to the target for, if it is more exact than the type
	TaskType targetTaskType = TT_NONE;
	// an attack in a planned strike: it is made whatever defender it meets
	// any other attack is made only if it pays against the defender it meets: the value of one kill, the destruction gain of the attacker, the hasty weakening
	bool planned = false;
	double killValue = 0.0;
	double ownValue = 0.0;
	double effectCoefficient = 1.0;
	double retaliationLoss = 0.0;

	Task(int _vehicleId, TaskType _type, MAP const *_destination, MAP const *_attackTarget, int _parameter);
	Task(int _vehicleId, TaskType _type, MAP const *_destination, MAP const *_attackTarget);
	Task(int _vehicleId, TaskType _type, MAP const *_destination, int _parameter);
	Task(int _vehicleId, TaskType _type, MAP const *_destination);
	Task(int _vehicleId, TaskType _type);

	bool operator<(Task  &other);

	static char const *getTaskTypeName(TaskType taskType);
	char const *typeName();
	int getVehicleId();
	VEH *getTaskVehicle();
	void clearDestination();
	void setDestination(MAP  *_destination);
	MAP *getDestination();
	MAP *getAttackTarget();
	int getDestinationRange();
	char *toString();

	// removes this task from the heap of its vehicle: the task must not be used afterwards
	void complete();
	// moves the vehicle into the empty base to capture it and completes this task
	void captureBase(int vehicleId);

	int execute();
	int execute(int vehicleId);
	int executeAction(int vehicleId);
	int executeNone(int vehicleId);
	int executeKill(int vehicleId);
	int executeSkip(int vehicleId);
	int executeBuild(int vehicleId);
	int executeLoad(int vehicleId);
	int executeBoard(int vehicleId);
	int executeUnload(int vehicleId);
	int executeUnboard(int vehicleId);
	int executeTerraformingAction(int vehicleId);
	int executeHold(int vehicleId);
	int executeAlert(int vehicleId);
	int executeMove(int vehicleId);
	int executeArtifactContribute(int vehicleId);
	bool isAttackPaying(int vehicleId, int defenderVehicleId, bool artillery) const;
	int executeAttack(int vehicleId);
	int executeLongRangeFire(int vehicleId);
	int executeConvoy(int vehicleId);

};

TaskHeap &getTaskHeap(int  vehicleId);
void setTask(Task task);
void checkRefusedMeleeAttack(int vehicleId);
bool hasTask(int vehicleId);
// the vehicle was given a task this turn, even if it has completed it
bool hasBeenTasked(int vehicleId);
void setAirbaseReturnTask(int vehicleId);
void deleteVehicleTasks(int vehicleId);
Task *getTask(int vehicleId);

