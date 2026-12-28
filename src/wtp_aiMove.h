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

/*
What the move routine answers the game about a vehicle.
The game goes through the vehicles of a faction several times a turn and asks every vehicle that has moves left and is not aboard a transport.
*/
// the vehicle is finished for this turn: its moves are spent, so the game does not ask it again
int finishVehicleTurn(int vehicleId);
// the vehicle has an order: the game carries it out and asks the vehicle again
int carryOutVehicleOrder();
// nothing to do for the vehicle on this visit: it keeps its moves and the game asks it again later in the turn
int leaveVehicleForNow();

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
bool isFerryNeeded(int vehicleId, MAP const *destination);
void balanceVehicleSupport();
int aiEnemyMove(int vehicleId);
MAP *getNearestFriendlyBase(int vehicleId);
MAP *getNearestMonolith(int x, int y, int triad);
Transfer getOptimalPickupTransfer(MAP  *org, MAP  *dst);
Transfer getOptimalDropoffTransfer(MAP  *org, MAP  *dst, int passengerVehicleId, int transportVehicleId);
Transfer getOptimalDropoffTransferForSpeed(MAP  *org, MAP  *dst, int passengerVehicleId, int transportSpeed);
MapDoubleValue findClosestMonolith(int vehicleId, int maxSearchRange, bool avoidWarzone);
MAP *getSafeLocation(int vehicleId, bool hostile);
int setMoveTo(int vehicleId, MAP const *destination);
void aiEnemyMoveVehicles();

