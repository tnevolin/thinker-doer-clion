#pragma once

#include "wtp_ai_game.h"

enum ENEMY_MOVE_RETURN_VALUE
{
	EM_SYNC = 0,
	EM_DONE = 1,
	// internal: the task found nothing to do and removed itself: the vehicle goes on to its next task or to the default move
	// never returned to the engine
	EM_NEXT = 2,
};

struct SeaTransit
{
	bool valid = false;
	Transfer *boardTransfer = nullptr;
	Transfer *unboardTransfer = nullptr;
	double travelTime = INF;
	
	void set(Transfer *_boardTransfer, Transfer *_unboardTransfer, double _travelTime);
	void copy(SeaTransit &seaTransit);
	
};

struct VehicleDestination
{
	int vehicleId;
	MAP *destination;
};

void moveStrategy();
void fixUndesiredTransportDropoff();
void fixUndesiredTransportPickup();
int enemyMoveVehicle(int vehicleId);
bool transitVehicle(Task  task);
bool transitLandVehicle(Task  task);
void balanceVehicleSupport();
int aiEnemyMove(int vehicleId);
MAP *getNearestFriendlyBase(int vehicleId);
MAP *getNearestMonolith(int x, int y, int triad);
Transfer getOptimalPickupTransfer(MAP  *org, MAP  *dst);
Transfer getOptimalDropoffTransfer(MAP  *org, MAP  *dst, int passengerVehicleId, int transportVehicleId);
void setSafeMoveTo(int vehicleId, MAP const *destination);
MapDoubleValue findClosestMonolith(int vehicleId, int maxSearchRange, bool avoidWarzone);
MAP *getSafeLocation(int vehicleId, bool hostile);
int setMoveTo(int vehicleId, MAP const *destination);
int setMoveTo(int vehicleId,  std::vector<MAP *> waypoints);
void aiEnemyMoveVehicles();

