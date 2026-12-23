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
The defended locations take their defenders first. The other requests compete for the vehicles left by one metric: the gain of the vehicle at the request discounted by the travel time.
- The gain of a vehicle at a defended location is protection gain plus, for a base, police gain: the same vehicle serves both purposes, so they accumulate.
  The gain of the location is recomputed after every assignment.
  The defenders are planned first: where every defender should be, whether it stands there or has to travel.
  The plan fills a location up to the reserved mark; the present defense is kept up to the required mark, the reserved mark less the reserve:
  the defenders above the required mark are a reserve the plan moves to a location whose need rises.
  The first land defender of every location is planned before the further ones: the one with the highest gain there over its best gain elsewhere.
  The further defenders are planned by gain: the vehicle and location pair with the highest gain first.
  A location whose present defense is short also takes the other land combat vehicles standing at it as temporary defenders for this turn,
  each when its gain there beats its best other task; the plan and the production do not count them.
  A temporary defender holds the location and fights from it: it attacks this turn the enemies that can attack the location next turn.
  A land artillery defender standing at its location fires from it at the enemies that can attack the location next turn, then holds.
- The gain of a pod is the pod bonus. A vehicle already moving to a pod gets a stickiness bonus.
  Pods are requested anywhere on the map: a pod on another land mass is reached by transport.
Vehicles not needed anywhere are left to the other strategies.
- A field stack, a garrisoned base and an empty base are one kind of target: its defenders (maybe none) and its base (maybe none).
  The gain of a capture of an empty base is the value of the base, discounted by the travel time to the attack position.
  A vehicle already moving to the target or to its attack position gets a stickiness bonus.
- The gain of an attack on an enemy stack is the value of one kill times the chance to win minus the expected loss of the attacker itself
  (the chance to lose times its destruction gain; bombardment risks nothing), discounted by the travel time to the attack position.
  A damaged vehicle has a lower chance to win and a lower net gain, so there is no cut-off by damage.
  The value of one kill is the average destroy value of the stack plus its share of the base capture value if the stack stands in a base.
- A target takes the attackers it needs and no more: they are expected to destroy its defenders with a margin (AttackTarget::getRequiredDamage).
  An attack with combat efficiency e is expected to destroy 1 - exp(-e) defenders: a lost fight still wears the defender down, a won one destroys one.
  The attacks this turn count first. The multi turn approaches are taken by gain while the target needs damage.
  An empty base needs one capturer. An empty base an armed hostile vehicle can reach within a turn needs none: only an attack this turn captures it.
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

				double travelTime = getVehicleTravelTime(vehicleId, tile);

				if (travelTime == INF)
					continue;

				double travelTimeCoefficient = getDefenseTravelTimeCoefficient(travelTime);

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

				double travelTime = getVehicleTravelTime(vehicleId, podRequest.tile);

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

			double travelTime = getVehicleTravelTime(vehicleId, tile);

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

		auto addAttackOption = [&](AttackTarget &attackTarget, MapDoubleValue const &position, TaskType taskType, double attackValue, double attackLoss, bool exact, double damage, bool bombardment)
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
			option.damage = damage;
			option.bombardment = bombardment;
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
					addAttackOption(attackTarget, MapDoubleValue(exactIterator->second.tile, 0.0), TT_MELEE_ATTACK, captureValue, 0.0, true, 1.0, false);
					continue;
				}

				MapDoubleValue capturePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);

				if (capturePosition.tile == nullptr || capturePosition.value == INF)
					continue;

				addAttackOption(attackTarget, capturePosition, TT_MELEE_ATTACK, captureValue, 0.0, false, 1.0, false);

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
				// bombardment damage does not depend on the health of either side: the attacker is never hit and the health of the defender only caps the damage

				double combatEffect =
					attackMode.bombardment ?
						stack->getVehicleBombardmentEffect(vehicleId)
						:
						attackMode.hastyCoefficient * stack->getVehicleOffenseEffect(vehicleId, attackMode.combatMode)
				;

				// the defenders the attack is expected to destroy: a lost fight still wears the defender down, a won one destroys one
				// 1 - exp(-e) fits a round by round combat simulation within 8%, on the low side for strong attackers

				double damage = 1.0 - exp(-combatEffect);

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

				addAttackOption(attackTarget, attackMode.position, attackMode.taskType, attackValue, attackLoss, attackMode.exact, damage, attackMode.bombardment);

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

	// the defense is assigned before any other task: a defender has no other task, so the pod, repair and attack tasks are made for the vehicles it leaves

	robin_hood::unordered_flat_set<int> defenderVehicleIds;

	// the planned defenders in the order of assignment

	struct DefenderAssignment
	{
		int vehicleId;
		MAP const *destination;
		double gain;
		double travelTime;
	};

	std::vector<DefenderAssignment> defenderAssignments;
	robin_hood::unordered_flat_map<int, size_t> defenderAssignmentIndexes;

	// assigns the vehicle to the defended location of the option
	// false if the vehicle cannot get there

	auto assignDefender = [&](CombatOption &assignedOption, double gain)
	{
		int vehicleId = assignedOption.vehicleId;
		MAP const *destination = assignedOption.defendData->tile;

		if (!transitVehicle(Task(vehicleId, TT_HOLD, destination)))
		{
			deleteVehicleTasks(vehicleId);
			return false;
		}

		defenderVehicleIds.insert(vehicleId);

		for (Task &task : getTaskHeap(vehicleId).tasks)
		{
			task.priority = gain;
		}

		DefendData *assignedDefendData = assignedOption.defendData;

		// a vehicle standing at the location is a present defender: it has no arrival time

		bool present = (getVehicleMapTile(vehicleId) == destination);

		assignedDefendData->addDefenderVehicle(vehicleId, present ? 0.0 : assignedOption.travelTime);

		// the vehicle provides police too
		if (assignedOption.baseId != -1 && !isOgreVehicle(vehicleId))
		{
			aiData.getBaseInfo(assignedOption.baseId).policeData.addVehicle(vehicleId);
		}

		defenderAssignmentIndexes[vehicleId] = defenderAssignments.size();
		defenderAssignments.push_back({vehicleId, destination, gain, assignedOption.travelTime});

		debug("\t[%4d] %s -> %s defend gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(destination), gain);

		// the location has changed

		for (CombatOption &option : options)
		{
			if (option.defendData != assignedDefendData || defenderVehicleIds.contains(option.vehicleId))
				continue;

			option.gain = getDefendOptionGain(option);

		}

		return true;

	};

	// the defense comes first: a defense candidate defends as long as some location needs it, whatever else it could do
	// the gain at a location falls to zero when the location is sufficient, so the vehicles not needed are left to their other tasks
	// this is the plan: where every defender should be, whether it stands there or has to travel
	// the first land defender of every location goes before the further defenders of any location:
	// an empty location falls to any unit that comes by, and a higher need elsewhere does not take its only defender
	// the first defender is the vehicle with the highest gain at the location over its best gain at another location:
	// the gain weighs how well the vehicle suits the location against how late it arrives, the other gain is what it gives up elsewhere
	// the further defenders are assigned by gain

	robin_hood::unordered_flat_set<DefendData const *> firstDefenderLocations;

	// pinned defenders: a vehicle standing at a location stays there while the location without it is short in the present view
	// a short location does not give its defenders to another short location: the others are filled from the free vehicles
	// the vehicles standing there are pinned by their gain at the location, best first, until the present defense is sufficient
	// the rest of them are free for the plan below

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		while (!defendData.isPresentSufficient())
		{
			CombatOption *pinnedOption = nullptr;

			for (CombatOption &option : options)
			{
				if (option.defendData != &defendData || option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId))
					continue;

				if (getVehicleMapTile(option.vehicleId) != tile)
					continue;

				if (pinnedOption == nullptr || option.gain > pinnedOption->gain)
				{
					pinnedOption = &option;
				}

			}

			if (pinnedOption == nullptr)
				break;

			if (!assignDefender(*pinnedOption, pinnedOption->gain))
			{
				pinnedOption->gain = 0.0;
				continue;
			}

			if (getVehicle(pinnedOption->vehicleId)->triad() == TRIAD_LAND)
			{
				firstDefenderLocations.insert(&defendData);
			}

		}

	}

	while (true)
	{
		// the best and the second best gain of every vehicle over its locations

		robin_hood::unordered_flat_map<int, std::pair<double, double>> vehicleTopGains;

		for (CombatOption const &option : options)
		{
			if (option.defendData == nullptr || option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId))
				continue;

			std::pair<double, double> &topGains = vehicleTopGains[option.vehicleId];

			if (option.gain > topGains.first)
			{
				topGains.second = topGains.first;
				topGains.first = option.gain;
			}
			else if (option.gain > topGains.second)
			{
				topGains.second = option.gain;
			}

		}

		CombatOption *firstOption = nullptr;
		double firstNetGain = 0.0;

		CombatOption *bestOption = nullptr;
		double bestGain = 0.0;

		for (CombatOption &option : options)
		{
			if (option.defendData == nullptr || option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId))
				continue;

			if (option.gain > bestGain)
			{
				bestOption = &option;
				bestGain = option.gain;
			}

			if (getVehicle(option.vehicleId)->triad() != TRIAD_LAND || firstDefenderLocations.contains(option.defendData))
				continue;

			std::pair<double, double> const &topGains = vehicleTopGains.at(option.vehicleId);

			double otherGain = (option.gain == topGains.first ? topGains.second : topGains.first);
			double netGain = option.gain - otherGain;

			if (firstOption == nullptr || netGain > firstNetGain)
			{
				firstOption = &option;
				firstNetGain = netGain;
			}

		}

		CombatOption *assignedOption = (firstOption != nullptr ? firstOption : bestOption);

		if (assignedOption == nullptr)
			break;

		if (!assignDefender(*assignedOption, assignedOption->gain))
		{
			assignedOption->gain = 0.0;
			continue;
		}

		if (getVehicle(assignedOption->vehicleId)->triad() == TRIAD_LAND)
		{
			firstDefenderLocations.insert(assignedOption->defendData);
		}

	}

	// the best pod, repair or attack option of every vehicle

	robin_hood::unordered_flat_map<int, double> otherOptionGains;

	for (CombatOption const &option : options)
	{
		if (option.defendData != nullptr || option.gain <= 0.0)
			continue;

		double &otherOptionGain = otherOptionGains[option.vehicleId];
		otherOptionGain = std::max(otherOptionGain, option.gain);

	}

	// temporary defense: the land combat vehicles that do not defend, standing at a location whose present defense is short, close the gap for this turn
	// they are not part of the plan: the location does not count them, so the planned defense, its routing and its production stay as they are
	// a vehicle joins when its gain at the location beats its best other task, the one that gains the most over that first,
	// until the present defense together with the temporary defenders is sufficient
	// a vehicle that does not stand at the location is not drawn to it: the plan sends the defenders that travel

	struct TemporaryDefender
	{
		int vehicleId;
		double gain;
	};

	std::vector<std::pair<DefendData *, std::vector<TemporaryDefender>>> locationTemporaryDefenders;
	robin_hood::unordered_flat_set<int> temporaryDefenderVehicleIds;

	{
		robin_hood::unordered_flat_map<MAP const *, std::vector<int>> standingVehicleIds;

		for (int vehicleId : aiData.combatVehicleIds)
		{
			if (!isVehicleAvailable(vehicleId) || getVehicle(vehicleId)->triad() != TRIAD_LAND)
				continue;

			MAP const *vehicleTile = getVehicleMapTile(vehicleId);

			if (aiData.defendLocations.find(vehicleTile) == aiData.defendLocations.end())
				continue;

			standingVehicleIds[vehicleTile].push_back(vehicleId);

		}

		for (auto &[tile, vehicleIds] : standingVehicleIds)
		{
			DefendData &defendData = aiData.defendLocations.at(tile);

			if (defendData.isPresentSufficient())
				continue;

			// the present defense: the planned defenders standing at the location

			DefendData combinedDefendData(defendData.tile, defendData.targetGain);
			combinedDefendData.attackers = defendData.attackers;

			for (DefendDataDefender const &defender : defendData.defenders)
			{
				if (defender.arrivalTime <= 0.0 && defender.vehicleId >= 0)
				{
					combinedDefendData.addDefenderVehicle(defender.vehicleId, 0.0);
				}
			}

			std::vector<TemporaryDefender> temporaryDefenders;

			while (!combinedDefendData.isPresentSufficient())
			{
				int bestVehicleId = -1;
				double bestGain = 0.0;
				double bestNetGain = 0.0;

				for (int vehicleId : vehicleIds)
				{
					if (temporaryDefenderVehicleIds.contains(vehicleId))
						continue;

					double gain = combinedDefendData.getVehicleGain(vehicleId);
					auto otherOptionGainIterator = otherOptionGains.find(vehicleId);
					double otherGain = (otherOptionGainIterator == otherOptionGains.end() ? 0.0 : otherOptionGainIterator->second);
					double netGain = gain - otherGain;

					if (netGain > bestNetGain)
					{
						bestVehicleId = vehicleId;
						bestGain = gain;
						bestNetGain = netGain;
					}

				}

				if (bestVehicleId == -1)
					break;

				combinedDefendData.addDefenderVehicle(bestVehicleId, 0.0);
				temporaryDefenders.push_back({bestVehicleId, bestGain});
				temporaryDefenderVehicleIds.insert(bestVehicleId);

				debug("\t[%4d] %s temporary defender gain=%5.2f net=%5.2f\n", bestVehicleId, getLocationString(tile), bestGain, bestNetGain);

			}

			if (!temporaryDefenders.empty())
			{
				locationTemporaryDefenders.push_back({&defendData, temporaryDefenders});
			}

		}

	}

	// the journal: a planned defender that goes or stays where it is planned defends

	for (DefenderAssignment const &defenderAssignment : defenderAssignments)
	{
		autoplay_journal_assignment
		(
			"defend", defenderAssignment.vehicleId, getX(defenderAssignment.destination), getY(defenderAssignment.destination), defenderAssignment.gain, defenderAssignment.travelTime
		);
	}

	for (auto const &[defendData, temporaryDefenders] : locationTemporaryDefenders)
	{
		for (TemporaryDefender const &temporaryDefender : temporaryDefenders)
		{
			autoplay_journal_assignment("temporary", temporaryDefender.vehicleId, getX(defendData->tile), getY(defendData->tile), temporaryDefender.gain, 0.0);
		}
	}

	// the pool: the pod, repair and attack tasks of every vehicle that does not defend, each valued by its own gain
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

	auto addPoolTask = [&](CombatOption const &option, Task task, double gain)
	{
		task.priority = gain;
		setTask(task);
		trackPoolTop(option, gain);
	};

	// the attack tasks: one per target, the best mode
	// an attack this turn is a local task, a multi turn approach is a remote one: a movement to the attack position
	// the number of the targets is limited by the target budget
	// a target takes the attackers it needs and no more: the defenders they are expected to destroy, with a margin
	// the attacks this turn count first: a target they cover takes no approaching attackers
	// the approaches are taken by gain while the target needs damage
	// an approach to a covered target is not made a task: the vehicle takes its next option

	{
		struct Candidate
		{
			CombatOption const *option;
			double gain;
		};

		robin_hood::unordered_flat_map<int, std::vector<Candidate>> vehicleCandidates;

		for (CombatOption const &option : options)
		{
			if (option.attackedTarget == nullptr || defenderVehicleIds.contains(option.vehicleId))
				continue;

			// a temporary defender attacks this turn only: it does not approach a target

			if (!option.exact && temporaryDefenderVehicleIds.contains(option.vehicleId))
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

		// the best pod or repair task of a vehicle: an attack below it is not what the vehicle does

		robin_hood::unordered_flat_map<int, double> otherTerminalGains;

		for (CombatOption const &option : options)
		{
			if (option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId) || temporaryDefenderVehicleIds.contains(option.vehicleId))
				continue;

			if (!((option.podRequest != nullptr && option.travelTime > 1.0) || option.repairTile != nullptr))
				continue;

			double &otherTerminalGain = otherTerminalGains[option.vehicleId];
			otherTerminalGain = std::max(otherTerminalGain, option.gain);

		}

		auto getOtherTerminalGain = [&](int vehicleId)
		{
			auto iterator = otherTerminalGains.find(vehicleId);
			return iterator == otherTerminalGains.end() ? 0.0 : iterator->second;
		};

		robin_hood::unordered_flat_map<MAP const *, TargetDamage> targetDamages;

		for (AttackTarget const &attackTarget : aiData.attackTargets)
		{
			targetDamages.emplace(attackTarget.tile, TargetDamage(attackTarget));
		}

		// the attacks this turn: all are tasks, the target is checked at execution
		// the best one of a vehicle is the attack it makes first unless an approach or a pod or repair task is above it: it wears the target down

		std::vector<Candidate> remoteCandidates;

		for (auto &[vehicleId, candidates] : vehicleCandidates)
		{
			Candidate const *bestExactCandidate = nullptr;
			double bestRemoteGain = 0.0;

			for (Candidate const &candidate : candidates)
			{
				CombatOption const &option = *candidate.option;

				if (!option.exact)
				{
					remoteCandidates.push_back(candidate);
					bestRemoteGain = std::max(bestRemoteGain, candidate.gain);
					continue;
				}

				addPoolTask(option, Task(vehicleId, option.attackTaskType, option.attackPosition, option.attackedTarget->tile), candidate.gain);

				debug("\t[%4d] attack task %s -> %s from %s exact gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile), getLocationString(option.attackPosition), candidate.gain);

				if (bestExactCandidate == nullptr || candidate.gain > bestExactCandidate->gain)
				{
					bestExactCandidate = &candidate;
				}

			}

			if (bestExactCandidate != nullptr && bestExactCandidate->gain > std::max(bestRemoteGain, getOtherTerminalGain(vehicleId)))
			{
				targetDamages.at(bestExactCandidate->option->attackedTarget->tile).take(*bestExactCandidate->option);
			}

		}

		// the approaches: by gain, one per vehicle, while the target needs damage

		std::sort
		(
			remoteCandidates.begin(),
			remoteCandidates.end(),
			[](Candidate const &a, Candidate const &b)
			{
				return
					a.gain != b.gain ? a.gain > b.gain :
					a.option->vehicleId != b.option->vehicleId ? a.option->vehicleId < b.option->vehicleId :
					a.option->attackedTarget->tile < b.option->attackedTarget->tile
				;
			}
		);

		robin_hood::unordered_flat_set<int> approachingVehicleIds;

		for (Candidate const &candidate : remoteCandidates)
		{
			CombatOption const &option = *candidate.option;
			int vehicleId = option.vehicleId;

			if (approachingVehicleIds.contains(vehicleId))
				continue;

			// a pod or repair task above it occupies the vehicle

			if (candidate.gain <= getOtherTerminalGain(vehicleId))
				continue;

			TargetDamage &targetDamage = targetDamages.at(option.attackedTarget->tile);

			if (!targetDamage.isNeeded(option))
			{
				debug("\t[%4d] attack task %s -> %s covered\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile));
				continue;
			}

			Task task(vehicleId, TT_MOVE, option.attackPosition);
			task.terminal = true;
			task.remote = true;
			task.transit = true;

			addPoolTask(option, task, candidate.gain);

			targetDamage.take(option);
			approachingVehicleIds.insert(vehicleId);

			debug("\t[%4d] attack task %s -> %s from %s approach gain=%5.2f damage=%4.2f remaining=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile), getLocationString(option.attackPosition), candidate.gain, option.damage, targetDamage.remaining);

		}

	}

	// the pod and repair tasks: not for a temporary defender

	for (CombatOption &option : options)
	{
		if (option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId) || temporaryDefenderVehicleIds.contains(option.vehicleId))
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
			}

			task.transit = true;
			addPoolTask(option, task, option.gain);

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
				task.transit = true;
				addPoolTask(option, task, option.gain);
			}
			else
			{
				Task task(option.vehicleId, monolith ? TT_MOVE : TT_HOLD, option.repairTile);
				task.terminal = true;
				task.transit = true;
				addPoolTask(option, task, option.gain);
			}

		}

	}

	// the defenders fight from their location: they make the attacks this turn on the enemies that can attack the location next turn
	// - a temporary defender attacks from the location or from another tile, by the gain as any other attack; the hold brings it back when it has moves left;
	//   a capture is not a defense: it leaves the location; the other tasks of the vehicle are dropped
	// - a land artillery defender standing at its location fires from it before it holds

	{
		robin_hood::unordered_flat_map<MAP const *, AttackTarget const *> attackTargetsByTile;

		for (AttackTarget const &attackTarget : aiData.attackTargets)
		{
			attackTargetsByTile[attackTarget.tile] = &attackTarget;
		}

		// an enemy stack can attack the location next turn: one of its vehicles has the location within its moves, roads assumed

		auto isThreateningTarget = [&](MAP const *targetTile, MAP const *tile)
		{
			auto attackTargetIterator = attackTargetsByTile.find(targetTile);
			EnemyStackInfo *stack = (attackTargetIterator == attackTargetsByTile.end() ? nullptr : attackTargetIterator->second->getStack());

			if (stack == nullptr)
				return false;

			for (int pad0 : stack->vehiclePad0s)
			{
				int enemyVehicleId = getVehicleIdByPad0(pad0);

				if (enemyVehicleId == -1)
					continue;

				int maxRange = (Vehs[enemyVehicleId].triad() == TRIAD_LAND ? getVehicleMaxMoves(enemyVehicleId) : getVehicleSpeed(enemyVehicleId));

				if (getRange(getVehicleMapTile(enemyVehicleId), tile) <= maxRange)
					return true;

			}

			return false;

		};

		// the hold comes after the attacks

		auto placeHoldLast = [](std::vector<Task> &tasks, double holdPriority)
		{
			for (Task const &task : tasks)
			{
				if (task.type != TT_HOLD)
				{
					holdPriority = std::min(holdPriority, 0.5 * task.priority);
				}
			}

			for (Task &task : tasks)
			{
				if (task.type == TT_HOLD)
				{
					task.priority = holdPriority;
				}
			}

		};

		for (auto const &[defendData, temporaryDefenders] : locationTemporaryDefenders)
		{
			MAP const *tile = defendData->tile;

			for (TemporaryDefender const &temporaryDefender : temporaryDefenders)
			{
				int vehicleId = temporaryDefender.vehicleId;

				// the tasks: the attacks this turn on the threatening enemies and the hold

				std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;

				tasks.erase
				(
					std::remove_if
					(
						tasks.begin(), tasks.end(),
						[&](Task const &task)
						{
							return !((task.type == TT_MELEE_ATTACK || task.type == TT_ARTILLERY_ATTACK) && !task.remote && task.attackTarget != nullptr && isThreateningTarget(task.attackTarget, tile));
						}
					),
					tasks.end()
				);

				aiData.transportControl.removeVehicleRequests(vehicleId);

				Task task(vehicleId, TT_HOLD, tile);
				task.terminal = true;
				setTask(task);

				placeHoldLast(getTaskHeap(vehicleId).tasks, temporaryDefender.gain);

				debug("\t[%4d] %s temporary defender attacks=%d\n", vehicleId, getLocationString(tile), static_cast<int>(getTaskHeap(vehicleId).tasks.size()) - 1);

			}

		}

		// the land artillery defenders standing at their location: their artillery attacks from it

		for (CombatOption const &option : options)
		{
			int vehicleId = option.vehicleId;

			if (option.attackedTarget == nullptr || !option.exact || option.attackTaskType != TT_ARTILLERY_ATTACK || option.gain <= 0.0)
				continue;

			if (!defenderVehicleIds.contains(vehicleId) || !isLandArtilleryVehicle(vehicleId))
				continue;

			MAP const *tile = getVehicleMapTile(vehicleId);

			if (option.attackPosition != tile || !hasTask(vehicleId))
				continue;

			// it holds where it stands

			std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;

			if (!std::all_of(tasks.begin(), tasks.end(), [&](Task const &task) { return task.type == TT_ARTILLERY_ATTACK || (task.type == TT_HOLD && task.destination == tile); }))
				continue;

			if (!isThreateningTarget(option.attackedTarget->tile, tile))
				continue;

			// one attack per target, valued by its better mode

			auto sameTargetIterator = std::find_if(tasks.begin(), tasks.end(), [&](Task const &task) { return task.type == TT_ARTILLERY_ATTACK && task.attackTarget == option.attackedTarget->tile; });

			if (sameTargetIterator != tasks.end())
			{
				sameTargetIterator->priority = std::max(sameTargetIterator->priority, option.gain);
			}
			else
			{
				Task task(vehicleId, TT_ARTILLERY_ATTACK, tile, option.attackedTarget->tile);
				task.priority = option.gain;
				setTask(task);
			}

			double holdPriority = INF;

			for (Task const &holdTask : getTaskHeap(vehicleId).tasks)
			{
				if (holdTask.type == TT_HOLD)
				{
					holdPriority = std::min(holdPriority, holdTask.priority);
				}
			}

			placeHoldLast(getTaskHeap(vehicleId).tasks, holdPriority);

			debug("\t[%4d] %s artillery defender fires at %s gain=%5.2f\n", vehicleId, getLocationString(tile), getLocationString(option.attackedTarget->tile), option.gain);

		}

	}

	// a terminal task occupies the vehicle to the end of the turn, so the tasks below it are deleted
	// the pool of a defender is its defend task only
	// the tasks marked for transit (remote tasks, local pod and repair tasks) are translated once the pool is decided:
	// the transit turns a movement into the movement, boarding or unboarding the vehicle actually does and registers the ferry requests
	// so a task deleted below the terminal one leaves no ferry request behind
	// it needs no knowledge of the pool, only the task
	// a task that cannot transit is dropped and the next terminal task of the pool is tried, so the vehicle is not left empty handed
	// the tasks below the terminal task are deleted only once the vehicle has one

	for (int vehicleId : aiData.combatVehicleIds)
	{
		while (hasTask(vehicleId))
		{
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
				break;

			std::vector<Task> remoteTasks;

			for (Task const &task : tasks)
			{
				if (task.transit && task.priority == terminalPriority)
				{
					remoteTasks.push_back(task);
				}
			}

			tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [&](Task &task) { return task.transit && task.priority == terminalPriority; }), tasks.end());

			bool occupied = false;

			for (Task const &task : tasks)
			{
				if (task.terminal && task.priority == terminalPriority)
				{
					occupied = true;
				}
			}

			for (Task &task : remoteTasks)
			{
				double gain = task.priority;
				task.remote = false;
				task.transit = false;

				size_t taskCount = getTaskHeap(vehicleId).tasks.size();

				if (!transitVehicle(task))
				{
					debug("\t[%4d] task %s -> %s cannot transit\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(task.destination));
					continue;
				}

				std::vector<Task> &transitTasks = getTaskHeap(vehicleId).tasks;

				for (size_t index = taskCount; index < transitTasks.size(); index++)
				{
					transitTasks.at(index).priority = gain;
					transitTasks.at(index).terminal = true;
				}

				occupied = true;

			}

			if (occupied)
			{
				std::vector<Task> &occupiedTasks = getTaskHeap(vehicleId).tasks;
				occupiedTasks.erase(std::remove_if(occupiedTasks.begin(), occupiedTasks.end(), [&](Task &task) { return task.priority < terminalPriority; }), occupiedTasks.end());
				break;
			}

		}

		// the tasks left above the terminal one are translated too: a local pod on the way of a ferry

		if (hasTask(vehicleId))
		{
			std::vector<Task> &tasks = getTaskHeap(vehicleId).tasks;
			std::vector<Task> transitTasks;

			std::copy_if(tasks.begin(), tasks.end(), std::back_inserter(transitTasks), [](Task const &task) { return task.transit; });
			tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](Task const &task) { return task.transit; }), tasks.end());

			for (Task &task : transitTasks)
			{
				task.transit = false;

				size_t taskCount = getTaskHeap(vehicleId).tasks.size();

				if (!transitVehicle(task))
				{
					debug("\t[%4d] task %s -> %s cannot transit\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(task.destination));
					continue;
				}

				std::vector<Task> &translatedTasks = getTaskHeap(vehicleId).tasks;

				for (size_t index = taskCount; index < translatedTasks.size(); index++)
				{
					translatedTasks.at(index).priority = task.priority;
					translatedTasks.at(index).terminal = task.terminal;
				}

			}

		}

		if (hasTask(vehicleId) && getTaskHeap(vehicleId).tasks.empty())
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

