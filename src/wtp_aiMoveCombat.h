#pragma once

#include <cfloat>

#include "main.h"
#include "engine.h"
#include "wtp_ai_game.h"
#include "wtp_aiTask.h"

const int MAX_REPAIR_DISTANCE = 6;

// a vehicle and request pair of the combat assignment: the facts about what the vehicle can do
// the assignment and the production demand estimate both value them by their own policy
struct CombatOption
{
	int vehicleId;
	// defended location; nullptr for a pod
	DefendData *defendData;
	// base id for police; -1 for a bunker and for a pod
	int baseId;
	// pod request; nullptr for a defended location
	PodRequest *podRequest;
	double travelTime;
	double travelTimeCoefficient;
	double gain;
	// the vehicle is already at the defended location or moving there
	bool committed = false;
	// the tile to repair at or to be promoted by a monolith at; nullptr for the other requests
	MAP const *repairTile = nullptr;
	// the enemy stack or empty base to attack; nullptr for the other requests
	AttackTarget const *attackedTarget = nullptr;
	// the tile to attack from and the task: melee or artillery attack
	MAP const *attackPosition = nullptr;
	TaskType attackTaskType = TT_MELEE_ATTACK;
	// the vehicle can reach the attack position and attack from it this turn
	// otherwise this is a multi turn approach to the target
	bool exact = false;
	// the value this attack is expected to deliver before the target is capped and the time discounted
	double attackValue = 0.0;
	// the expected loss of the attacker itself
	double attackLoss = 0.0;
};

void moveCombatStrategy();
void assignCombatVehicles();
bool isVehicleAvailable(int vehicleId, bool notAvailableInWarzone);
bool isVehicleAvailable(int vehicleId);
void aiEnemyMoveCombatVehicles();
