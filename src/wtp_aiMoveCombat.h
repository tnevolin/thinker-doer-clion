#pragma once

#include <cfloat>

#include "main.h"
#include "engine.h"
#include "wtp_ai_game.h"

const int MAX_REPAIR_DISTANCE = 6;

void moveCombatStrategy();
void assignCombatVehicles();
bool isVehicleAvailable(int vehicleId, bool notAvailableInWarzone);
bool isVehicleAvailable(int vehicleId);
void aiEnemyMoveCombatVehicles();
