#pragma once

#include <vector>

#include "robin_hood.h"
#include "wtp_aiMoveCombat.h"

void estimateProductionDemand(std::vector<CombatOption> const &options, robin_hood::unordered_flat_set<int> const &defenderVehicleIds);
