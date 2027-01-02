#pragma once

#include <cfloat>

#include "main.h"
#include "engine.h"
#include "wtp_ai_game.h"
#include "wtp_aiTask.h"

const int MAX_REPAIR_DISTANCE = 6;

// the expected losses of the faction's combat vehicles to the hostile attacks next turn, from the tiles where they end this turn
// a vehicle in an own base or in a bunker is protected by the defense of the location: it is not exposed and loses nothing
struct RetaliationField
{
	int factionId = -1;
	// the enemy tiles destroyed this turn: their vehicles do not attack
	robin_hood::unordered_flat_set<MAP const *> destroyedTiles;
	// per hostile vehicle pad_0: the number of the faction's exposed vehicles it can attack; its attack is shared among them
	robin_hood::unordered_flat_map<int, int> exposedVehicleCounts;
	// calibration variants: the garrisons in their own base or bunker and the bombardments counted or not
	bool countGarrisons = true;
	bool countBombardments = true;

	void build(int _factionId, robin_hood::unordered_flat_map<int, MAP const *> const &endTiles, robin_hood::unordered_flat_set<MAP const *> const &_destroyedTiles);
	// the chance that the vehicle is destroyed next turn on the tile; the vehicles on destroyedTile do not attack either
	double getLossProbability(int vehicleId, MAP const *tile, MAP const *destroyedTile = nullptr) const;
	// the expected loss of the vehicle next turn on the tile: its destruction gain times the chance
	double getLoss(int vehicleId, MAP const *tile, MAP const *destroyedTile = nullptr) const;
	// the expected loss of all the vehicles at their end tiles
	double getTotalLoss(robin_hood::unordered_flat_map<int, MAP const *> const &endTiles) const;
};
// the faction's combat vehicles not on a transport and the tiles they stand at
robin_hood::unordered_flat_map<int, MAP const *> getCombatVehicleTiles(int factionId);
// a vehicle of the faction on the tile can be attacked next turn: the tile is neither an own base nor a bunker
bool isRetaliationExposed(int factionId, MAP const *tile);

// the task priority layer of a planned strike attack, above any gain: the artillery gets twice this, the melee once
const double PLANNED_STRIKE_PRIORITY = 1e6;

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
	// the part of the attack value for the chance to capture the alien stack instead of destroying it
	double alienCaptureGain = 0.0;
	// the defenders the attack is expected to destroy, at most one; a capture counts as one
	double damage = 0.0;
	// bombardment: it wears the defenders down but does not destroy them
	bool bombardment = false;
	// the value of one kill (a capture: the whole target), the destruction gain of the attacker and the hasty weakening of its effect
	// an attack outside a planned strike is checked with them against the defender it actually meets
	double killValue = 0.0;
	double ownValue = 0.0;
	double effectCoefficient = 1.0;
	// the attack is made on the defenders of a base and the vehicle can enter the base once they are destroyed
	bool capturer = false;
	// the march: the base the vehicle heads for and what it does this turn, for the journal; nullptr for the other requests
	MAP const *marchTile = nullptr;
	TaskType marchTaskType = TT_NONE;
};

// what a target still needs: the defenders the attackers are still to destroy and, for a guarded base, one more vehicle to capture it
// an attack is counted in only while the target needs damage, a bombardment only while the part bombardment may cover is not used up
// the capture slot is held by the weakest attacker able to enter: its own damage is not counted, it attacks last and only if somebody is left
struct TargetDamage
{
	double remaining = 0.0;
	double bombardmentRemaining = 0.0;
	double captureRemaining = 0.0;
	double capturerDamage = 0.0;
	double required = 0.0;

	TargetDamage() = default;

	explicit TargetDamage(AttackTarget const &attackTarget)
	: remaining(attackTarget.getRequiredDamage()), bombardmentRemaining(attackTarget.getBombardmentDamage()), captureRemaining(attackTarget.getCaptureSlots()), required(remaining + captureRemaining)
	{}

	// the target needs nobody else

	bool isCovered() const
	{
		return remaining <= 0.0 && captureRemaining <= 0.0;
	}

	// the part of the needs not covered yet

	double getRemainingShare() const
	{
		return required <= 0.0 ? 0.0 : (std::max(0.0, remaining) + std::max(0.0, captureRemaining)) / required;
	}

	bool isNeeded(CombatOption const &option) const
	{
		return (remaining > 0.0 && (!option.bombardment || bombardmentRemaining > 0.0)) || (captureRemaining > 0.0 && option.capturer);
	}

	// share: the part of the attack that goes to this target
	void take(CombatOption const &option, double share = 1.0)
	{
		// the capture slot is filled first

		if (option.capturer && captureRemaining > 0.0)
		{
			double captureShare = std::min(share, captureRemaining);
			captureRemaining -= captureShare;
			share -= captureShare;
			capturerDamage = option.damage;
		}

		// a weaker vehicle takes the slot over and frees the stronger one for the attack

		else if (option.capturer && share >= 1.0 && option.damage < capturerDamage)
		{
			remaining -= capturerDamage;
			capturerDamage = option.damage;
			return;
		}

		double damage = share * option.damage;

		if (option.bombardment)
		{
			damage = std::min(damage, bombardmentRemaining);
		}

		remaining -= damage;

		if (option.bombardment)
		{
			bombardmentRemaining -= damage;
		}

	}

};

void moveCombatStrategy();
void assignCombatVehicles();
bool isVehicleAvailable(int vehicleId, bool notAvailableInWarzone);
bool isVehicleAvailable(int vehicleId);
void aiEnemyMoveCombatVehicles();
