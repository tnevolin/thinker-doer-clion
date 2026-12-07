#pragma GCC diagnostic ignored "-Wshadow"

#include "wtp_aiMoveCombat.h"

#include "wtp_aiRoute.h"
#include "wtp_aiMove.h"
#include "wtp_aiProductionDemand.h"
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
The production demand left by the vehicles is estimated separately (estimateProductionDemand).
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

				double travelTimeCoefficient = getBaseThreatTravelTimeCoefficient(travelTime);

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

				double travelTimeCoefficient = getCombatTravelTimeCoefficient(travelTime);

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
			double timeCoefficient = getCombatTravelTimeCoefficient(totalTime);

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
	// the value of an attack on defenders is the value of one kill, with its share of the base value, times the chance to win
	// minus the expected loss of the attacker itself: the chance to lose times its destruction gain (not for bombardment)
	// the value of a capture is the whole value of the target: nothing to win and nothing to lose
	// a vehicle already moving to the target or to its attack position keeps it unless another one is meaningfully better
	// every attack option of every vehicle becomes a task valued by its own gain, immediate or remote alike: the task pool orders them
	// a task on a target that is gone is dropped at execution, so the attackers do not need to be kept off a target
	// the assignment compares the attack options with the other options of the vehicle by the same gain the attack task gets in the pool
	// so the vehicle is counted for what its top task is: an attacker does not count as a defender or as a pod taker
	// the production demand is estimated apart from the assignment: it neither limits nor orders the attack tasks

	// the gain of an attack: what the attack itself delivers, discounted by the time to attack

	auto getAttackTaskGain = [&](CombatOption const &option)
	{
		double gain = (option.attackValue - option.attackLoss) * option.travelTimeCoefficient;

		if (option.committed)
		{
			gain *= (1.0 + conf.ai_committedTargetGainMargin);
		}

		return gain;

	};

	robin_hood::unordered_flat_set<MAP const *> attackTargetTiles;

	for (AttackTarget const &attackTarget : aiData.attackTargets)
	{
		attackTargetTiles.insert(attackTarget.tile);
	}

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);
		int unitId = vehicle->unit_id;
		int speed = getVehicleSpeed(vehicleId);

		if (!isVehicleAvailable(vehicleId))
			continue;

		MAP const *moveToDestination = getVehicleMoveToDestination(vehicleId);

		// the attacks the vehicle can make this turn: the position with the most movement points left for every target
		// a melee attack with less than a move left is hasty: it is weakened in proportion and valued so

		struct ExactPosition
		{
			MAP *tile = nullptr;
			int remainingMovementPoints = -1;
			double hastyCoefficient = 1.0;
		};

		robin_hood::unordered_flat_map<MAP const *, ExactPosition> exactMeleePositions;
		robin_hood::unordered_flat_map<MAP const *, ExactPosition> exactArtilleryPositions;

		for (AttackAction const &attackAction : getMeleeAttackActions(vehicleId, true, false, &attackTargetTiles))
		{
			ExactPosition &exactPosition = exactMeleePositions[attackAction.target];

			if (attackAction.remainingMovementPoints > exactPosition.remainingMovementPoints)
			{
				exactPosition.tile = attackAction.destination;
				exactPosition.remainingMovementPoints = attackAction.remainingMovementPoints;
				exactPosition.hastyCoefficient = attackAction.hastyCoefficient;
			}

		}

		for (AttackAction const &attackAction : getArtilleryAttackActions(vehicleId, true, true, &attackTargetTiles))
		{
			ExactPosition &exactPosition = exactArtilleryPositions[attackAction.target];

			if (attackAction.remainingMovementPoints > exactPosition.remainingMovementPoints)
			{
				exactPosition.tile = attackAction.destination;
				exactPosition.remainingMovementPoints = attackAction.remainingMovementPoints;
			}

		}

		auto addAttackOption = [&](AttackTarget &attackTarget, MapDoubleValue const &position, TaskType taskType, double attackValue, double attackLoss, bool exact)
		{
			// the time to attack: an attack this turn is not discounted, a multi turn approach is
			// the attack itself takes a full move after the arrival
			double travelTime = exact ? 0.0 : position.value + static_cast<double>(Rules->move_rate_roads) / static_cast<double>(std::max(1, getVehicleMaxMoves(vehicleId)));

			CombatOption option = {vehicleId, nullptr, -1, nullptr, travelTime, getCombatTravelTimeCoefficient(travelTime), 0.0};
			option.committed = (moveToDestination == attackTarget.tile || moveToDestination == position.tile);
			option.attackedTarget = &attackTarget;
			option.attackPosition = position.tile;
			option.attackTaskType = taskType;
			option.exact = exact;
			option.attackValue = attackValue;
			option.attackLoss = attackLoss;
			option.gain = getAttackTaskGain(option);

			options.push_back(option);

		};

		for (AttackTarget &attackTarget : aiData.attackTargets)
		{
			EnemyStackInfo *stack = attackTarget.getStack();

			// an empty base: a vehicle that can capture it does so for the whole value of the target

			if (stack == nullptr)
			{
				double captureValue = attackTarget.getCombatValue();

				if (captureValue <= 0.0 || !attackTarget.isUnitCanCapture(unitId))
					continue;

				auto exactIterator = exactMeleePositions.find(attackTarget.tile);

				if (exactIterator != exactMeleePositions.end())
				{
					addAttackOption(attackTarget, MapDoubleValue(exactIterator->second.tile, 0.0), TT_MELEE_ATTACK, captureValue, 0.0, true);
					continue;
				}

				MapDoubleValue capturePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);

				if (capturePosition.tile == nullptr || capturePosition.value == INF)
					continue;

				addAttackOption(attackTarget, capturePosition, TT_MELEE_ATTACK, captureValue, 0.0, false);

				continue;

			}

			// do not attack alien sea vehicles far from bases

			if (stack->alien && is_ocean(stack->tile) && stack->baseRange > 3)
				continue;

			// land artillery and ships do not attack fungal towers

			if (stack->alienFungalTower && (isLandArtilleryVehicle(vehicleId) || vehicle->triad() == TRIAD_SEA))
				continue;

			// attack positions

			// a mode with an attack this turn is exact, otherwise it is a multi turn approach
			// a target attackable this turn is not approached by the other mode

			MapDoubleValue meleePosition(nullptr, INF);
			MapDoubleValue artilleryPosition(nullptr, INF);
			bool meleeExact = false;
			bool artilleryExact = false;
			double meleeHastyCoefficient = 1.0;

			if (attackTarget.isUnitCanMeleeAttack(unitId))
			{
				auto exactIterator = exactMeleePositions.find(attackTarget.tile);

				if (exactIterator != exactMeleePositions.end())
				{
					meleePosition = MapDoubleValue(exactIterator->second.tile, 0.0);
					meleeExact = true;
					meleeHastyCoefficient = exactIterator->second.hastyCoefficient;
				}
				else
				{
					meleePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);
				}

			}

			if (attackTarget.isUnitCanArtilleryAttack(unitId))
			{
				auto exactIterator = exactArtilleryPositions.find(attackTarget.tile);

				if (exactIterator != exactArtilleryPositions.end())
				{
					artilleryPosition = MapDoubleValue(exactIterator->second.tile, 0.0);
					artilleryExact = true;
				}
				else
				{
					artilleryPosition = getVehicleArtilleryAttackPosition(vehicleId, attackTarget.tile);
				}

			}

			if (meleeExact || artilleryExact)
			{
				if (!meleeExact)
				{
					meleePosition = MapDoubleValue(nullptr, INF);
				}

				if (!artilleryExact)
				{
					artilleryPosition = MapDoubleValue(nullptr, INF);
				}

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
				bool exact;
				double hastyCoefficient;
			};

			std::vector<AttackMode> attackModes;

			if (meleePosition.tile != nullptr)
			{
				attackModes.push_back({meleePosition, TT_MELEE_ATTACK, CM_MELEE, false, meleeExact, meleeHastyCoefficient});
			}

			if (artilleryPosition.tile != nullptr && stack->artillery)
			{
				attackModes.push_back({artilleryPosition, TT_ARTILLERY_ATTACK, CM_ARTILLERY_DUEL, false, artilleryExact, 1.0});
			}

			if (artilleryPosition.tile != nullptr && !stack->artillery && stack->bombardment)
			{
				attackModes.push_back({artilleryPosition, TT_ARTILLERY_ATTACK, CM_BOMBARDMENT, true, artilleryExact, 1.0});
			}

			for (AttackMode &attackMode : attackModes)
			{
				double combatEffect = attackMode.hastyCoefficient * stack->getVehicleOffenseEffect(vehicleId, attackMode.combatMode);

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

				addAttackOption(attackTarget, attackMode.position, attackMode.taskType, attackValue, attackLoss, attackMode.exact);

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

	// the pool: the pod, repair and attack tasks of every vehicle, each valued by its own gain
	// a local task is carried out this turn, a remote task is a multi turn movement
	// a terminal task (a remote task or a repair) occupies the vehicle to the end of the turn: the pool is truncated below it
	// a yielding task (a local attack or pod) leaves the vehicle free to act again
	// the pool orders the tasks at execution: a pod task is dropped when another vehicle has claimed the pod, an attack task when the target is gone
	// a repair task is never dropped: it concerns the vehicle only

	robin_hood::unordered_flat_map<int, double> poolTopGains;
	robin_hood::unordered_flat_map<int, CombatOption const *> poolTopOptions;

	auto trackPoolTop = [&](CombatOption const &option, double gain)
	{
		auto topIterator = poolTopGains.find(option.vehicleId);

		if (topIterator == poolTopGains.end() || gain > topIterator->second)
		{
			poolTopGains[option.vehicleId] = gain;
			poolTopOptions[option.vehicleId] = &option;
		}

	};

	auto addPoolTask = [&](CombatOption const &option, Task task, double gain, bool transit)
	{
		int vehicleId = option.vehicleId;
		size_t taskCount = hasTask(vehicleId) ? getTaskHeap(vehicleId).tasks.size() : 0;

		task.priority = gain;

		if (transit)
		{
			if (!transitVehicle(task))
				return false;
		}
		else
		{
			setTask(task);
		}

		// the tasks that transit added all carry the gain

		std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;

		for (size_t index = taskCount; index < tasks.size(); index++)
		{
			tasks.at(index).priority = gain;
			tasks.at(index).terminal = task.terminal;
		}

		trackPoolTop(option, gain);

		return true;

	};

	// the attack tasks: one per target, the best mode
	// an attack this turn is a local task, a multi turn approach is a remote one: a movement to the attack position
	// the number of the targets is limited by the target budget

	{
		struct Candidate
		{
			CombatOption const *option;
			double gain;
		};

		robin_hood::unordered_flat_map<int, std::vector<Candidate>> vehicleCandidates;

		for (CombatOption const &option : options)
		{
			if (option.attackedTarget == nullptr)
				continue;

			double gain = option.gain;

			if (gain <= 0.0)
				continue;

			std::vector<Candidate> &candidates = vehicleCandidates[option.vehicleId];

			bool found = false;

			for (Candidate &candidate : candidates)
			{
				if (candidate.option->attackedTarget == option.attackedTarget)
				{
					if (gain > candidate.gain)
					{
						candidate = {&option, gain};
					}
					found = true;
					break;
				}
			}

			if (!found)
			{
				candidates.push_back({&option, gain});
			}

		}

		for (auto &[vehicleId, candidates] : vehicleCandidates)
		{
			for (Candidate const &candidate : candidates)
			{
				CombatOption const &option = *candidate.option;

				if (option.exact)
				{
					addPoolTask(option, Task(vehicleId, option.attackTaskType, option.attackPosition, option.attackedTarget->tile), candidate.gain, false);
				}
				else
				{
					Task task(vehicleId, TT_MOVE, option.attackPosition);
					task.terminal = true;
					task.remote = true;

					addPoolTask(option, task, candidate.gain, false);

				}

				debug("\t[%4d] attack task %s -> %s from %s %s gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile), getLocationString(option.attackPosition), option.exact ? "exact" : "approach", candidate.gain);

			}

		}

	}

	// the pod and repair tasks

	for (CombatOption &option : options)
	{
		if (option.gain <= 0.0)
			continue;

		if (option.podRequest != nullptr)
		{
			Task task(option.vehicleId, TT_MOVE, option.podRequest->tile);
			task.pod = true;

			// a pod beyond this turn is a remote task

			if (option.travelTime > 1.0)
			{
				task.terminal = true;
				task.remote = true;
				addPoolTask(option, task, option.gain, false);
			}
			else if (!addPoolTask(option, task, option.gain, true))
			{
				option.gain = 0.0;
			}

		}
		else if (option.repairTile != nullptr)
		{
			// a monolith promotes the vehicle that stops on it: the move ends with skip, which triggers it
			// otherwise the vehicle holds to heal

			bool monolith = map_has_item(option.repairTile, BIT_MONOLITH) && getVehicle(option.vehicleId)->triad() != TRIAD_AIR;

			// a repair occupies the vehicle: it is a terminal task
			// a repair place beyond this turn is a remote task: the vehicle only moves there

			if (option.travelTime > 1.0)
			{
				Task task(option.vehicleId, TT_MOVE, option.repairTile);
				task.terminal = true;
				task.remote = true;
				addPoolTask(option, task, option.gain, false);
			}
			else
			{
				Task task(option.vehicleId, monolith ? TT_MOVE : TT_HOLD, option.repairTile);
				task.terminal = true;

				if (!addPoolTask(option, task, option.gain, true))
				{
					option.gain = 0.0;
				}

			}

		}

	}

	// the defense is a single purpose task: a vehicle defends if the defense beats the best of its pool, and then it has no other task
	// otherwise the defense is not considered, so the vehicle does not count for the saturation of the location

	robin_hood::unordered_flat_set<int> defenderVehicleIds;

	while (true)
	{
		CombatOption *bestOption = nullptr;
		double bestGain = 0.0;

		for (CombatOption &option : options)
		{
			if (option.defendData == nullptr || defenderVehicleIds.contains(option.vehicleId))
				continue;

			auto topIterator = poolTopGains.find(option.vehicleId);
			double poolTopGain = (topIterator == poolTopGains.end() ? 0.0 : topIterator->second);

			if (option.gain <= poolTopGain)
				continue;

			if (option.gain > bestGain)
			{
				bestOption = &option;
				bestGain = option.gain;
			}

		}

		if (bestOption == nullptr)
			break;

		int vehicleId = bestOption->vehicleId;
		MAP const *destination = bestOption->defendData->tile;

		// replace the pool with the defend task

		std::vector<Task> poolTasks;

		if (hasTask(vehicleId))
		{
			poolTasks = getTaskHeap(vehicleId).tasks;
			getTaskHeap(vehicleId).tasks.clear();
		}

		// the vehicle cannot get there

		if (!transitVehicle(Task(vehicleId, TT_HOLD, destination)))
		{
			if (poolTasks.empty())
			{
				deleteVehicleTasks(vehicleId);
			}
			else
			{
				getTaskHeap(vehicleId).tasks = poolTasks;
			}

			bestOption->gain = 0.0;
			continue;

		}

		defenderVehicleIds.insert(vehicleId);

		for (Task &task : getTaskHeap(vehicleId).tasks)
		{
			task.priority = bestGain;
		}

		DefendData *assignedDefendData = bestOption->defendData;

		assignedDefendData->addDefenderVehicle(vehicleId, bestOption->travelTime);

		// the vehicle provides police too
		if (bestOption->baseId != -1 && !isOgreVehicle(vehicleId))
		{
			aiData.getBaseInfo(bestOption->baseId).policeData.addVehicle(vehicleId);
		}

		autoplay_journal_assignment("defend", vehicleId, getX(destination), getY(destination), bestGain, bestOption->travelTime);

		debug("\t[%4d] %s -> %s defend gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(destination), bestGain);

		// the location has changed

		for (CombatOption &option : options)
		{
			if (option.defendData != assignedDefendData || defenderVehicleIds.contains(option.vehicleId))
				continue;

			option.gain = getDefendOptionGain(option);

		}

	}

	// truncate the pools: a terminal task occupies the vehicle to the end of the turn, so the tasks below it are deleted
	// the pool of a defender is its defend task only

	for (int vehicleId : aiData.combatVehicleIds)
	{
		if (!hasTask(vehicleId))
			continue;

		std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;

		double terminalPriority = -INF;

		for (Task const &task : tasks)
		{
			if (task.terminal)
			{
				terminalPriority = std::max(terminalPriority, task.priority);
			}
		}

		if (terminalPriority == -INF)
			continue;

		tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [&](Task &task) { return task.priority < terminalPriority; }), tasks.end());

	}

	// translate the remote tasks: the transit turns a movement into the movement, boarding or unboarding the vehicle actually does
	// it needs no knowledge of the pool, only the task
	// a failed transit leaves the vehicle without the task

	for (int vehicleId : aiData.combatVehicleIds)
	{
		if (!hasTask(vehicleId))
			continue;

		std::vector<Task> remoteTasks;

		for (Task const &task : getTaskHeap(vehicleId).tasks)
		{
			if (task.remote)
			{
				remoteTasks.push_back(task);
			}
		}

		if (remoteTasks.empty())
			continue;

		std::vector<Task> &poolTasks = getTaskHeap(vehicleId).tasks;
		poolTasks.erase(std::remove_if(poolTasks.begin(), poolTasks.end(), [&](Task &task) { return task.remote; }), poolTasks.end());

		for (Task &task : remoteTasks)
		{
			double gain = task.priority;
			task.remote = false;

			size_t taskCount = getTaskHeap(vehicleId).tasks.size();

			if (!transitVehicle(task))
			{
				debug("\t[%4d] remote task %s -> %s cannot transit\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(task.destination));
				continue;
			}

			std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;

			for (size_t index = taskCount; index < tasks.size(); index++)
			{
				tasks.at(index).priority = gain;
				tasks.at(index).terminal = true;
			}

		}

		if (getTaskHeap(vehicleId).tasks.empty())
		{
			deleteVehicleTasks(vehicleId);
		}

	}

	// the best task of every other vehicle is what it tries first
	// the journal shows it, the production demand below is estimated from it

	for (auto &[vehicleId, option] : poolTopOptions)
	{
		if (defenderVehicleIds.contains(vehicleId))
			continue;

		MAP const *destination =
			option->podRequest != nullptr ? option->podRequest->tile :
			option->repairTile != nullptr ? option->repairTile :
			option->attackedTarget->tile
		;

		autoplay_journal_assignment
		(
			option->podRequest != nullptr ? "pod" : option->repairTile != nullptr ? "repair" : option->attackedTarget->getStack() == nullptr ? "capture" : "attack"
			, vehicleId, getX(destination), getY(destination), poolTopGains.at(vehicleId), option->travelTime
		);

	}

	// the demand left for the production is estimated from the options: the assignment does not know it

	estimateProductionDemand(options, defenderVehicleIds);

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

