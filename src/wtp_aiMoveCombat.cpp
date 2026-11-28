#pragma GCC diagnostic ignored "-Wshadow"

#include "wtp_aiMoveCombat.h"

#include "wtp_aiRoute.h"
#include "wtp_aiMove.h"
#include "wtp_ai.h"
#include "wtp_autoplay.h"

/*
Assigns the combat vehicles every faction turn.
*/
void moveCombatStrategy()
{
	Profiling::start("moveCombatStrategy", "moveStrategy");

	// assign the vehicles to the defended locations, the pods, the empty enemy bases, the repair places and the attack targets

	assignCombatVehicles();

	journalDefendLocations();
	journalAttackTargets();

	Profiling::stop("moveCombatStrategy");

}

/*
Assigns the vehicles to the combat requests every turn: the defended locations (bases and bunkers), the pods, the enemy stacks and bases to attack or capture and the repair and monolith places.
All requests compete for the vehicles by one metric: the gain of the vehicle at the request discounted by the travel time.
- The gain of a vehicle at a defended location is protection gain plus, for a base, police gain: the same vehicle serves both purposes, so they accumulate.
  The gain of the location is recomputed after every assignment.
- The gain of a pod is the pod bonus. A vehicle already moving to a pod gets a stickiness bonus.
  Pods are requested anywhere on the map: a pod on another land mass is reached by transport.
The vehicle and request pair with the highest gain is assigned first.
Vehicles not needed anywhere are left to the other strategies.
- A field stack, a garrisoned base and an empty base are one kind of target: its defenders (maybe none) and its base (maybe none).
  The gain of a capture of an empty base is the value of the base, discounted by the travel time to the attack position; the first capturer uses it up.
  A vehicle already moving to the target or to its attack position gets a stickiness bonus.
- The gain of an attack on an enemy stack is the value of one kill times the chance to win minus the expected loss of the attacker itself
  (the chance to lose times its destruction gain; bombardment risks nothing), discounted by the travel time to the attack position.
  A damaged vehicle has a lower chance to win and a lower net gain, so there is no cut-off by damage.
  The value of one kill is the average destroy value of the stack plus its share of the base capture value if the stack stands in a base.
  The value of the target (destroy plus capture) is counted once: the attackers share it, and the gain of the rest is capped by what is left.
- The gain of a repair is the value of the damage healed, discounted by the travel plus the repair time, at the best place within the repair distance;
  a monolith adds the value of the morale promotion.
Pod requests left without a vehicle are passed to the production.
*/
void assignCombatVehicles()
{
	Profiling::start("assignCombatVehicles", "moveCombatStrategy");

	debug("assignCombatVehicles - %s\n", MFactions[aiFactionId].noun_faction);

	// pod requests: pods in nobody's, own or allied territory that are not blocked

	std::vector<PodRequest> &podRequests = aiData.production.podRequests;
	podRequests.clear();

	double podGain = getGainBonus(conf.ai_production_pod_bonus);

	for (MAP *pod : aiData.pods)
	{
		if (!isFriendlyTerritory(aiFactionId, pod))
			continue;

		if (aiData.getTileInfo(pod).blocks.at(aiFactionId))
			continue;

		podRequests.push_back({pod, podGain});

	}

	// a needlejet out of fuel and a copter in the field return to an airbase first: they are not available for other requests
	// the return task has the highest priority: they move before the other vehicles

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);

		if (!isVehicleAvailable(vehicleId) || !isReturningAirVehicle(vehicleId))
			continue;

		if (getVehicleMapTile(vehicleId)->is_airbase())
			continue;

		if (!vehicle->need_refuel() && !isCopterVehicle(vehicleId))
			continue;

		setAirbaseReturnTask(vehicleId);

		if (!hasTask(vehicleId))
			continue;

		for (Task &task : getTaskHeap(vehicleId).tasks)
		{
			task.priority = 1.0e9;
		}

	}

	// vehicle and request pairs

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
		// the value this attack is expected to deliver before the target is capped and the time discounted
		double attackValue = 0.0;
		// the expected loss of the attacker itself
		double attackLoss = 0.0;
	};

	std::vector<CombatOption> options;

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);

		// available

		if (!isVehicleAvailable(vehicleId))
			continue;

		// defender stationed at a location: infantry, land artillery or interceptor

		if (isDefenseCandidateVehicle(vehicleId))
		{
			bool air = (vehicle->triad() == TRIAD_AIR);

			for (auto &[tile, defendData] : aiData.defendLocations)
			{
				// air vehicle cannot land at a bunker

				if (air && !aiData.getTileInfo(tile).base)
					continue;

				// reachable

				if (!isVehicleDestinationReachable(vehicleId, tile))
					continue;

				double travelTime = getVehicleTravelTime(vehicleId, tile, false);

				if (travelTime == INF)
					continue;

				double travelTimeCoefficient = getExponentialCoefficient(conf.ai_base_threat_travel_time_scale, travelTime);

				TileInfo &tileInfo = aiData.getTileInfo(tile);

				bool committed =
					(getVehicleMapTile(vehicleId) == tile)
					||
					(getVehicleMoveToDestination(vehicleId) == tile)
				;

				options.push_back({vehicleId, &defendData, (tileInfo.base ? tileInfo.baseId : -1), nullptr, travelTime, travelTimeCoefficient, 0.0, committed});

			}

		}

		// pod popper

		if (isPodPoppingVehicle(vehicleId) && !vehicle->need_heals())
		{
			bool seaVehicle = (vehicle->triad() == TRIAD_SEA);

			for (PodRequest &podRequest : podRequests)
			{
				// pod is on the surface of the vehicle triad

				if (aiData.getTileInfo(podRequest.tile).ocean != seaVehicle)
					continue;

				if (!isVehicleDestinationReachable(vehicleId, podRequest.tile))
					continue;

				double travelTime = getVehicleTravelTime(vehicleId, podRequest.tile, false);

				if (travelTime == INF)
					continue;

				double travelTimeCoefficient = getExponentialCoefficient(conf.ai_combat_travel_time_scale, travelTime);

				double gain = podRequest.gain * travelTimeCoefficient;

				// stickiness: a vehicle already moving to this pod gets a bonus so a competing request has to be meaningfully better
				// to redirect it, otherwise the far pods rotate between the vehicles and nobody arrives
				// (a vehicle queued for sea transport has the pickup tile as waypoint and does not get the bonus while it is ferried)

				if (getVehicleMoveToDestination(vehicleId) == podRequest.tile)
				{
					gain *= (1.0 + conf.ai_committedTargetGainMargin);
				}

				options.push_back({vehicleId, nullptr, -1, &podRequest, travelTime, travelTimeCoefficient, gain});

			}

		}

	}

	// repair and monolith: a damaged vehicle goes to the best place to heal, a vehicle that can be promoted may go to a monolith
	// one option per vehicle: the best place within the repair distance

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);

		if (!isVehicleAvailable(vehicleId))
			continue;

		if (!((isRepairableVehicle(vehicleId) && vehicle->damage_taken > 2) || isMonolithUpgradableVehicle(vehicleId)))
			continue;

		MAP *vehicleTile = getVehicleMapTile(vehicleId);
		int triad = vehicle->triad();
		bool rangedAir = isRangedAirVehicle(vehicleId);

		// the value of the repair and of the monolith promotion

		double unitMineralCost = static_cast<double>(Rules->mineral_cost_multi * vehicle->cost());
		double relativeDamage = getVehicleRelativeDamage(vehicleId);

		double fullRepairBonus = conf.ai_combat_strength_increase_value * std::max(0.0, relativeDamage) * unitMineralCost;
		double partRepairBonus = conf.ai_combat_strength_increase_value * std::max(0.0, relativeDamage - 0.2) * unitMineralCost;

		double relativeStrengthIncrease = getMoraleMultiplier(vehicle->morale + 1) / getMoraleMultiplier(vehicle->morale) - 1.0;
		double monolithUpgradeBonus = conf.ai_combat_strength_increase_value * relativeStrengthIncrease * unitMineralCost;

		// the best place

		MAP *bestTile = nullptr;
		double bestGain = 0.0;
		double bestTravelTime = 0.0;
		double bestTimeCoefficient = 0.0;

		for (MAP *tile : getRangeTiles(vehicleTile, MAX_REPAIR_DISTANCE, true))
		{
			TileInfo &tileInfo = aiData.getTileInfo(tile);
			bool here = (tile == vehicleTile);

			// suitable places: ranged air repairs at an airbase, other air at an airbase or in place, surface vehicle at a base, bunker or monolith or in place

			if (rangedAir)
			{
				if (!tile->is_airbase())
					continue;
			}
			else if (triad == TRIAD_AIR)
			{
				if (!tile->is_airbase() && !here)
					continue;
			}
			else
			{
				if (!(tile->is_base_or_bunker() || map_has_item(tile, BIT_MONOLITH)) && !here)
					continue;
			}

			// not blocked and not in the danger zone

			if (tileInfo.blocks.at(aiFactionId))
				continue;

			if (tileInfo.hostileDangerZone || tileInfo.artilleryDangerZone)
				continue;

			// reachable

			double travelTime = getVehicleTravelTime(vehicleId, tile, false);

			if (travelTime == INF)
				continue;

			// repair

			RepairInfo repairInfo = getVehicleRepairInfo(vehicleId, tile);

			double repairPriority = repairInfo.full ? conf.ai_combat_priority_repair : conf.ai_combat_priority_repair_partial;
			double totalTime = std::max(1.0, travelTime + static_cast<double>(repairInfo.time));
			double timeCoefficient = getExponentialCoefficient(conf.ai_combat_travel_time_scale, totalTime);

			double gain = getGainBonus(repairInfo.full ? fullRepairBonus : partRepairBonus) * timeCoefficient * repairPriority;

			// monolith promotion

			if (triad != TRIAD_AIR && map_has_item(tile, BIT_MONOLITH))
			{
				gain += getGainBonus(monolithUpgradeBonus) * timeCoefficient * conf.ai_combat_priority_monolith_upgrade;
			}

			if (gain > bestGain)
			{
				bestTile = tile;
				bestGain = gain;
				bestTravelTime = travelTime;
				bestTimeCoefficient = timeCoefficient;
			}

		}

		if (bestTile == nullptr)
			continue;

		options.push_back({vehicleId, nullptr, -1, nullptr, bestTravelTime, bestTimeCoefficient, bestGain, false, bestTile});

	}

	// attack: a vehicle attacks an enemy stack (melee, artillery duel or bombardment) or captures an empty enemy base
	// a field stack, a garrisoned base and an empty base are one kind of target: defenders (maybe none) and a base (maybe none)
	// the value of a target is the destroy value of its defenders plus the capture value of its base
	// it is counted once: the attackers share it
	// the value of an attack on defenders is the value of one kill, with its share of the base value, times the chance to win
	// minus the expected loss of the attacker itself: the chance to lose times its destruction gain (not for bombardment)
	// the value of a capture is the whole value of the target: nothing to win and nothing to lose
	// a vehicle already moving to the target or to its attack position keeps it unless another one is meaningfully better

	robin_hood::unordered_flat_map<MAP const *, double> remainingTargetGains;

	for (AttackTarget &attackTarget : aiData.attackTargets)
	{
		remainingTargetGains[attackTarget.tile] = attackTarget.getDestroyGain() + conf.ai_combat_attack_priority_base * std::max(0.0, attackTarget.getCaptureGain());
	}

	auto getAttackOptionGain = [&](CombatOption const &option)
	{
		double gain = (std::min(option.attackValue, remainingTargetGains.at(option.attackedTarget->tile)) - option.attackLoss) * option.travelTimeCoefficient;

		if (option.committed)
		{
			gain *= (1.0 + conf.ai_committedTargetGainMargin);
		}

		return gain;

	};

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);
		int unitId = vehicle->unit_id;
		int speed = getVehicleSpeed(vehicleId);

		if (!isVehicleAvailable(vehicleId))
			continue;

		MAP const *moveToDestination = getVehicleMoveToDestination(vehicleId);

		auto addAttackOption = [&](AttackTarget &attackTarget, MapDoubleValue const &position, TaskType taskType, double attackValue, double attackLoss)
		{
			double travelTime = position.value;

			CombatOption option = {vehicleId, nullptr, -1, nullptr, travelTime, getExponentialCoefficient(conf.ai_combat_travel_time_scale, travelTime), 0.0};
			option.committed = (moveToDestination == attackTarget.tile || moveToDestination == position.tile);
			option.attackedTarget = &attackTarget;
			option.attackPosition = position.tile;
			option.attackTaskType = taskType;
			option.attackValue = attackValue;
			option.attackLoss = attackLoss;
			option.gain = getAttackOptionGain(option);

			options.push_back(option);

		};

		for (AttackTarget &attackTarget : aiData.attackTargets)
		{
			EnemyStackInfo *stack = attackTarget.getStack();

			// an empty base: a vehicle that can capture it does so for the whole value of the target

			if (stack == nullptr)
			{
				double captureValue = remainingTargetGains.at(attackTarget.tile);

				if (captureValue <= 0.0 || !attackTarget.isUnitCanCapture(unitId))
					continue;

				MapDoubleValue capturePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);

				if (capturePosition.tile == nullptr || capturePosition.value == INF)
					continue;

				addAttackOption(attackTarget, capturePosition, TT_MELEE_ATTACK, captureValue, 0.0);

				continue;

			}

			// do not attack alien sea vehicles far from bases

			if (stack->alien && is_ocean(stack->tile) && stack->baseRange > 3)
				continue;

			// land artillery and ships do not attack fungal towers

			if (stack->alienFungalTower && (isLandArtilleryVehicle(vehicleId) || vehicle->triad() == TRIAD_SEA))
				continue;

			// attack positions

			MapDoubleValue meleePosition(nullptr, INF);
			MapDoubleValue artilleryPosition(nullptr, INF);

			if (attackTarget.isUnitCanMeleeAttack(unitId))
			{
				meleePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);
			}

			if (attackTarget.isUnitCanArtilleryAttack(unitId))
			{
				artilleryPosition = getVehicleArtilleryAttackPosition(vehicleId, attackTarget.tile);
			}

			if (meleePosition.tile == nullptr && artilleryPosition.tile == nullptr)
				continue;

			// worth chasing: a base or bunker, own territory, within a turn, or the vehicle is faster than the stack

			if
			(
				!stack->tileBaseOrBunker
				&&
				stack->tile->owner != aiFactionId
				&&
				meleePosition.value > 1.0
				&&
				artilleryPosition.value > 1.0
				&&
				speed <= stack->lowestSpeed
			)
				continue;

			// the modes

			struct AttackMode
			{
				MapDoubleValue position;
				TaskType taskType;
				CombatMode combatMode;
				bool bombardment;
			};

			std::vector<AttackMode> attackModes;

			if (meleePosition.tile != nullptr)
			{
				attackModes.push_back({meleePosition, TT_MELEE_ATTACK, CM_MELEE, false});
			}

			if (artilleryPosition.tile != nullptr && stack->artillery)
			{
				attackModes.push_back({artilleryPosition, TT_ARTILLERY_ATTACK, CM_ARTILLERY_DUEL, false});
			}

			if (artilleryPosition.tile != nullptr && !stack->artillery && stack->bombardment)
			{
				attackModes.push_back({artilleryPosition, TT_ARTILLERY_ATTACK, CM_BOMBARDMENT, true});
			}

			for (AttackMode &attackMode : attackModes)
			{
				double combatEffect = stack->getVehicleOffenseEffect(vehicleId, attackMode.combatMode);

				// bombardment cannot kill by itself: its effect is scaled up for the purpose of valuation

				if (attackMode.bombardment)
				{
					combatEffect = 1.0 + 4.0 * combatEffect;
				}

				// the value of one kill: the average destroy value of the stack and the share of the base capture value

				double baseShare = conf.ai_combat_attack_priority_base * std::max(0.0, attackTarget.getCaptureGain()) / static_cast<double>(stack->vehiclePad0s.size());
				double winningProbability = getWinningProbability(combatEffect);
				double attackValue = (stack->destructionGain + baseShare) * winningProbability;

				// the attacker risks itself in melee and artillery duel, but not in bombardment
				// a missile is destroyed by the attack whatever the outcome

				double attackLoss =
					attackMode.bombardment ? 0.0 :
					vehicle->is_missile() ? getVehicleDestructionGain(vehicleId) :
					(1.0 - winningProbability) * getVehicleDestructionGain(vehicleId)
				;

				addAttackOption(attackTarget, attackMode.position, attackMode.taskType, attackValue, attackLoss);

			}

		}

	}

	// protection gain and, for a base, police gain as in the defender production
	// police is not provided by ogres

	auto getDefendOptionGain = [](CombatOption const &option)
	{
		double protectionGain = option.defendData->getVehicleGain(option.vehicleId) * option.travelTimeCoefficient;

		double policeGain = 0.0;

		if (option.baseId != -1 && !isOgreVehicle(option.vehicleId))
		{
			BasePoliceData &basePoliceData = aiData.getBaseInfo(option.baseId).policeData;

			if (!basePoliceData.isSufficientForVehicle(option.vehicleId))
			{
				policeGain = conf.ai_production_priority_police * getGainDelay(basePoliceData.getVehiclePoliceGain(option.vehicleId), option.travelTime);
			}

		}

		double gain = protectionGain + policeGain;

		// stickiness: a defender staying at or moving to a location keeps it unless another location is meaningfully better

		if (option.committed)
		{
			gain *= (1.0 + conf.ai_committedTargetGainMargin);
		}

		return gain;

	};

	for (CombatOption &option : options)
	{
		if (option.defendData != nullptr)
		{
			option.gain = getDefendOptionGain(option);
		}
	}

	// assign the best pair until no vehicle is needed

	robin_hood::unordered_flat_set<int> assignedVehicleIds;

	// the vehicles assigned to an attack or a capture: the target tile and the priority of the primary task

	robin_hood::unordered_flat_map<int, std::pair<MAP const *, double>> attackPrimaries;

	while (true)
	{
		CombatOption *bestOption = nullptr;
		double bestGain = 0.0;

		for (CombatOption &option : options)
		{
			if (assignedVehicleIds.contains(option.vehicleId))
				continue;

			if (option.podRequest != nullptr && option.podRequest->assigned)
				continue;

			if (option.gain > bestGain)
			{
				bestOption = &option;
				bestGain = option.gain;
			}

		}

		if (bestOption == nullptr)
			break;

		// set the task

		MAP const *destination =
			bestOption->defendData != nullptr ? bestOption->defendData->tile :
			bestOption->podRequest != nullptr ? bestOption->podRequest->tile :
			bestOption->repairTile != nullptr ? bestOption->repairTile :
			bestOption->attackedTarget->tile
		;

		bool transit;

		if (bestOption->defendData != nullptr)
		{
			transit = transitVehicle(Task(bestOption->vehicleId, TT_HOLD, destination));
		}
		else if (bestOption->attackedTarget != nullptr)
		{
			transit = transitVehicle(Task(bestOption->vehicleId, bestOption->attackTaskType, bestOption->attackPosition, bestOption->attackedTarget->tile));
		}
		else if (bestOption->repairTile != nullptr)
		{
			// a monolith promotes the vehicle that stops on it: the move ends with skip, which triggers it
			// otherwise the vehicle holds to heal
			if (map_has_item(bestOption->repairTile, BIT_MONOLITH) && getVehicle(bestOption->vehicleId)->triad() != TRIAD_AIR)
			{
				transit = transitVehicle(Task(bestOption->vehicleId, TT_MOVE, destination));
			}
			else
			{
				transit = transitVehicle(Task(bestOption->vehicleId, TT_HOLD, destination));
			}
		}
		else
		{
			transit = transitVehicle(Task(bestOption->vehicleId, TT_MOVE, destination));
		}

		// the vehicle cannot get there

		if (!transit)
		{
			bestOption->gain = 0.0;
			continue;
		}

		assignedVehicleIds.insert(bestOption->vehicleId);

		if (bestOption->attackedTarget != nullptr)
		{
			attackPrimaries[bestOption->vehicleId] = {bestOption->attackedTarget->tile, bestGain};
		}

		// the priority of the vehicle tasks is the gain of the assignment: the vehicles with the highest gain move first

		for (Task &task : getTaskHeap(bestOption->vehicleId).tasks)
		{
			task.priority = bestGain;
		}

		if (bestOption->defendData != nullptr)
		{
			DefendData *assignedDefendData = bestOption->defendData;

			assignedDefendData->addDefenderVehicle(bestOption->vehicleId, bestOption->travelTime);

			// the vehicle provides police too
			if (bestOption->baseId != -1 && !isOgreVehicle(bestOption->vehicleId))
			{
				aiData.getBaseInfo(bestOption->baseId).policeData.addVehicle(bestOption->vehicleId);
			}

			autoplay_journal_assignment("defend", bestOption->vehicleId, getX(destination), getY(destination), bestGain, bestOption->travelTime);

			// the location has changed

			for (CombatOption &option : options)
			{
				if (option.defendData != assignedDefendData || assignedVehicleIds.contains(option.vehicleId))
					continue;

				option.gain = getDefendOptionGain(option);

			}

		}
		else if (bestOption->attackedTarget != nullptr)
		{
			// the attack uses up a part of the value of the target: the other attackers share the rest

			double &remainingTargetGain = remainingTargetGains.at(bestOption->attackedTarget->tile);
			remainingTargetGain = std::max(0.0, remainingTargetGain - bestOption->attackValue);

			for (CombatOption &option : options)
			{
				if (option.attackedTarget != bestOption->attackedTarget || assignedVehicleIds.contains(option.vehicleId))
					continue;

				option.gain = getAttackOptionGain(option);

			}

			autoplay_journal_assignment(bestOption->attackedTarget->getStack() == nullptr ? "capture" : "attack", bestOption->vehicleId, getX(destination), getY(destination), bestGain, bestOption->travelTime);

		}
		else if (bestOption->repairTile != nullptr)
		{
			autoplay_journal_assignment("repair", bestOption->vehicleId, getX(destination), getY(destination), bestGain, bestOption->travelTime);
		}
		else
		{
			bestOption->podRequest->assigned = true;

			autoplay_journal_assignment("pod", bestOption->vehicleId, getX(destination), getY(destination), bestGain, bestOption->travelTime);

		}

		debug
		(
			"\t[%4d] %s -> %s %s gain=%5.2f\n"
			, bestOption->vehicleId
			, getLocationString(getVehicleMapTile(bestOption->vehicleId))
			, getLocationString(destination)
			, bestOption->defendData != nullptr ? "defend" : bestOption->repairTile != nullptr ? "repair" : bestOption->attackedTarget != nullptr ? (bestOption->attackedTarget->getStack() == nullptr ? "capture" : "attack") : "pod"
			, bestGain
		);

	}

	// fallback attacks: the target of an attack or a capture may disappear during the faction turn
	// the vehicle then falls to the other attacks it can make this turn: the best target of the stack first, no limit on their number
	// the fallbacks are valued by their own gain, not capped by what the other attackers left, and rank below the primary task

	if (!attackPrimaries.empty())
	{
		struct Fallback
		{
			CombatOption const *option;
			double gain;
		};

		robin_hood::unordered_flat_map<int, std::vector<Fallback>> fallbacks;

		for (CombatOption const &option : options)
		{
			if (option.attackedTarget == nullptr || option.travelTime > 1.0)
				continue;

			auto primaryIterator = attackPrimaries.find(option.vehicleId);

			if (primaryIterator == attackPrimaries.end() || primaryIterator->second.first == option.attackedTarget->tile)
				continue;

			double gain = (option.attackValue - option.attackLoss) * option.travelTimeCoefficient;

			if (gain <= 0.0)
				continue;

			std::vector<Fallback> &vehicleFallbacks = fallbacks[option.vehicleId];

			// one fallback per target: the best mode

			bool found = false;

			for (Fallback &fallback : vehicleFallbacks)
			{
				if (fallback.option->attackedTarget == option.attackedTarget)
				{
					if (gain > fallback.gain)
					{
						fallback = {&option, gain};
					}
					found = true;
					break;
				}
			}

			if (!found)
			{
				vehicleFallbacks.push_back({&option, gain});
			}

		}

		for (auto &[vehicleId, vehicleFallbacks] : fallbacks)
		{
			double primaryPriority = attackPrimaries.at(vehicleId).second;

			double maxGain = 0.0;

			for (Fallback const &fallback : vehicleFallbacks)
			{
				maxGain = std::max(maxGain, fallback.gain);
			}

			for (Fallback const &fallback : vehicleFallbacks)
			{
				CombatOption const &option = *fallback.option;

				Task task(vehicleId, option.attackTaskType, option.attackPosition, option.attackedTarget->tile);
				task.fallback = true;
				task.priority = 0.5 * primaryPriority * fallback.gain / maxGain;
				setTask(task);

			}

		}

	}

	// keep the pod requests without a vehicle for the production

	podRequests.erase(std::remove_if(podRequests.begin(), podRequests.end(), [](PodRequest const &podRequest) { return podRequest.assigned; }), podRequests.end());

	// journal the requests left without a vehicle

	if (autoplay_journal_wanted())
	{
		for (auto &[tile, defendData] : aiData.defendLocations)
		{
			if (!defendData.isSufficient())
			{
				autoplay_journal_unfulfilled(aiFactionId, "defend", getX(tile), getY(tile), defendData.targetGain);
			}
		}

		for (AttackTarget const &attackTarget : aiData.attackTargets)
		{
			if (attackTarget.isBase() && attackTarget.getStack() == nullptr && attackTarget.getCaptureGain() > 0.0 && remainingTargetGains.at(attackTarget.tile) > 0.0)
			{
				autoplay_journal_unfulfilled(aiFactionId, "capture", getX(attackTarget.tile), getY(attackTarget.tile), attackTarget.getCaptureGain());
			}
		}

		for (PodRequest const &podRequest : podRequests)
		{
			autoplay_journal_unfulfilled(aiFactionId, "pod", getX(podRequest.tile), getY(podRequest.tile), podRequest.gain);
		}

	}

	Profiling::stop("assignCombatVehicles");

}

/*
Checks if unit available for orders.
*/
bool isVehicleAvailable(int vehicleId, bool notAvailableInWarzone)
{
	// should not have task and should not be notAvailableInWarzone
	return (!hasTask(vehicleId) && !(notAvailableInWarzone && aiData.getTileInfo(getVehicleMapTile(vehicleId)).hostileDangerZone));
}

/*
Checks if unit available for orders.
*/
bool isVehicleAvailable(int vehicleId)
{
	return isVehicleAvailable(vehicleId, false);
}

/*
Move faction combat vehicles.
*/
void aiEnemyMoveCombatVehicles()
{
	debug("aiEnemyMoveCombatVehicles - %s\n\n", aiMFaction->noun_faction);

	// move combat vehicles

	while (true)
	{
		// select highest priority task

		int bestVehicleId = -1;
		double bestVehicleTaskPriority = -DBL_MAX;

		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH &vehicle = Vehs[vehicleId];

			if (vehicle.faction_id != aiFactionId)
				continue;

			if (!isCombatVehicle(vehicleId))
				continue;

			if (getVehicleRemainingMoves(vehicleId) <= 0)
				continue;

			debug("\t%s\n", getVehiclePad0LocationNameString(vehicleId));

			Task *task = getTask(vehicleId);
			if (task == nullptr)
				continue;
			if (task->executed)
				continue;

			if (task->priority > bestVehicleTaskPriority)
			{
				bestVehicleId = vehicleId;
				bestVehicleTaskPriority = task->priority;
				debug("\t- best task\n");
			}
			else
			{
				debug("\n");
			}
			debug("\n");

		}

		if (bestVehicleId == -1)
			break;

		mod_enemy_veh(bestVehicleId);

	}
	
}

