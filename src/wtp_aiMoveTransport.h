#pragma once

#include "main.h"
#include "engine.h"
#include "wtp_game.h"

void moveTranportStrategy();
bool healEmptyTransport(int vehicleId);
bool canPickupPassengers(int vehicleId);
void assignSeaTransportTasks(std::vector<int> const &seaTransportVehicleIds);
double getSeaTransportClearTurns(int seaCluster);
void moveAvailableSeaTransportStrategy(int vehicleId);
void popPodStrategy(int vehicleId);

