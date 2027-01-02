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
Whether the target is hunted: approached by itself over several turns.
It is an alien stack or a lone unit of an enemy faction in the open within ai_hunt_radius tiles from an own base.
An enemy army is not hunted: it is met at the bases.
*/
static bool isHuntTarget(AttackTarget const &attackTarget)
{
	EnemyStackInfo const *stack = attackTarget.getStack();

	if (stack == nullptr || attackTarget.isBase() || stack->tileBaseOrBunker || stack->tileAirbase || stack->baseRange > conf.ai_hunt_radius)
		return false;

	if (stack->alien)
		return true;

	// lone: no other enemy faction unit within this many tiles

	constexpr int LONE_UNIT_RANGE = 3;

	if (stack->vehiclePad0s.size() != 1)
		return false;

	for (auto const &[otherTile, otherStack] : aiData.enemyStacks)
	{
		if (otherTile != attackTarget.tile && !otherStack.alien && getRange(otherTile, attackTarget.tile) <= LONE_UNIT_RANGE)
			return false;
	}

	return true;

}

/*
Whether the vehicle is close enough to hunt the target: one that stays in place (alien artillery, a fungal tower) is worth any way the travel time discount leaves,
one that moves is hunted from ai_hunt_radius tiles only.
*/
static bool isHuntedFrom(AttackTarget const &attackTarget, MAP const *tile)
{
	EnemyStackInfo const *stack = attackTarget.getStack();
	return (stack->alien && !stack->alienMelee) || getRange(tile, attackTarget.tile) <= conf.ai_hunt_radius;
}

/*
Assigns the vehicles to the combat requests every turn: the defended locations (bases and bunkers), the pods, the enemy stacks and bases to attack or capture and the repair and monolith places.
The defended locations take their defenders first. The other requests compete for the vehicles left by one metric: the gain of the vehicle at the request discounted by the travel time.
- The defenders of the plan are the garrisons (armored infantry without a weapon), which only defend, the scout patrols and the interceptors (isDefenseCandidateUnit).
  All other vehicles are field units: they defend a location only as temporary defenders.
- The gain of a vehicle at a defended location is protection gain plus, for a base, police gain: the same vehicle serves both purposes, so they accumulate.
  The gain of the location is recomputed after every assignment.
  The defenders are planned first: where every defender should be, whether it stands there or has to travel.
  A location keeps the defenders it had the last turn, standing there or on the way, up to the high mark of the tolerance band.
  When they reach the low mark the location is solid: the plan leaves it alone, whatever its threat did within the band. Otherwise the plan fills it up to the high mark.
  The defenders above the high mark are free: the plan moves them to the locations below the low mark. The police is checked apart: a solid base still takes the police it needs.
  The first land defender of every location is planned before the further ones: the one with the highest gain there over its best gain elsewhere.
  The further defenders are planned by gain: the vehicle and location pair with the highest gain first.
  A location whose present defense is short also takes the other land combat vehicles standing at it as temporary defenders for this turn,
  each when its gain there beats its best other task; the plan and the production do not count them.
  A temporary defender holds the location and fights from it: it attacks this turn the enemies that can attack the location next turn.
  A land artillery defender standing at its location fires from it at the enemies that can attack the location next turn, then holds.
- The gain of a pod is the pod bonus. A vehicle already going to a pod gets a stickiness bonus.
  One vehicle goes to a pod, the one that gains the most from it.
  Pods are requested anywhere on the map: a pod on another land mass is reached by transport.
Vehicles not needed anywhere are left to the other strategies.
- A field stack, a garrisoned base and an empty base are one kind of target: its defenders (maybe none) and its base (maybe none).
  The gain of a capture of an empty base is the value of the base, discounted by the travel time to the attack position.
  A vehicle already going to the target, waiting for others near it or being ferried to it gets a stickiness bonus.
- The gain of an attack on an enemy stack is the value of one kill times the chance to win minus the expected loss of the attacker itself
  (the chance to lose times its destruction gain; bombardment risks nothing), discounted by the travel time to the attack position.
  A damaged vehicle has a lower chance to win and a lower net gain, so there is no cut-off by damage.
  The value of one kill is the average destroy value of the stack plus its share of the base capture value if the stack stands in a base:
  the base value is divided equally between the kills of all defenders and the capture.
  A bombardment is worth the share of a kill equal to the health it removes from all vehicles of the stack, down to the limit of the bombardment damage.
- A target takes the attackers it needs and no more: they are expected to destroy its defenders (AttackTarget::getRequiredDamage).
  A guarded base needs one more vehicle able to capture it (AttackTarget::getCaptureSlots): it comes last, enters the emptied base or attacks what is left.
  An attack with combat efficiency e is expected to destroy 1 - exp(-e) defenders: a lost fight still wears the defender down, a won one destroys one.
  The attacks this turn count first.
  An empty base needs one capturer. An empty base an armed hostile vehicle can reach within a turn needs none: only an attack this turn captures it.
- A target that is not struck this turn is not approached by itself: until the vehicle comes there the enemies move, die and get replaced.
  The exception is the hunt: an alien stack or a lone enemy unit in the open near an own base (isHuntTarget).
  Otherwise the vehicle heads for a base instead, enemy or own, valued as one imagined base with all the enemy targets around it, their weight fading to nothing at the radius.
  The vehicle takes a part of every target it counts, so the targets take their attackers whatever base these head for.
  A base all its vehicles together do not cover gets none. The vehicles of an enemy base gather in an own base first and march from it once there are enough of them.
  A vehicle with no base to head for is left to the other strategies.
- The strikes this turn are planned first, then vetoed by the retaliation: the hostile attacks next turn on the vehicles where they end this turn.
  A target is struck only if its strike gains more than the expected loss it adds to all the exposed vehicles (RetaliationField).
  An attack outside the plan pays the retaliation it adds at execution.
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

	double landPodGain = getGainBonus(conf.ai_production_pod_bonus);
	double seaPodGain = getGainBonus(conf.ai_production_pod_bonus_sea);

	for (MAP *pod : aiData.pods)
	{
		if (!isFriendlyTerritory(aiFactionId, pod))
			continue;

		if (aiData.getTileInfo(pod).blocks.at(aiFactionId))
			continue;

		podRequests.push_back({pod, aiData.getTileInfo(pod).ocean ? seaPodGain : landPodGain});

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

	// the location a vehicle defended the last turn is its target with the defend task type
	// the other targets are not defended: a pod, an enemy, a base the vehicle covers as a mobile reserve
	// no vehicle has a target in a save made without them: then a vehicle defends the location it moves to or stands at
	// a new vehicle has no target yet: it is free for the location it was built for

	bool targetsRemembered = std::any_of(aiData.combatVehicleIds.begin(), aiData.combatVehicleIds.end(), [](int vehicleId) { return getVehicleTarget(vehicleId) != nullptr; });

	auto getDefendedLocation = [&](int vehicleId) -> MAP const *
	{
		if (targetsRemembered)
		{
			int taskType = getVehicleTargetTaskType(vehicleId);
			return taskType == TT_DEFEND || taskType == TT_NONE ? getVehicleTarget(vehicleId) : nullptr;
		}

		MAP const *destination = getVehicleMoveToDestination(vehicleId);
		return destination != nullptr ? destination : getVehicleMapTile(vehicleId);

	};

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);

		// available

		if (!isVehicleAvailable(vehicleId))
			continue;

		// defender stationed at a location: garrison, scout patrol or interceptor

		if (isDefenseCandidateVehicle(vehicleId))
		{
			bool air = (vehicle->triad() == TRIAD_AIR);
			MAP const *defendedLocation = getDefendedLocation(vehicleId);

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

				double seaCrossingCoefficient = getVehicleSeaCrossingCoefficient(vehicleId, tile);

				if (seaCrossingCoefficient <= 0.0)
					continue;

				if (isVehicleSeaGoalTooFar(vehicleId, tile, travelTime))
					continue;

				double travelTimeCoefficient = getDefenseTravelTimeCoefficient(travelTime) * seaCrossingCoefficient;

				TileInfo &tileInfo = aiData.getTileInfo(tile);

				bool committed = (defendedLocation == tile);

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

				double seaCrossingCoefficient = getVehicleSeaCrossingCoefficient(vehicleId, podRequest.tile);

				if (seaCrossingCoefficient <= 0.0 || isVehicleSeaGoalTooFar(vehicleId, podRequest.tile, travelTime))
					continue;

				double travelTimeCoefficient = getCombatTravelTimeCoefficient(travelTime) * seaCrossingCoefficient;

				double gain = podRequest.gain * travelTimeCoefficient;

				// stickiness: a vehicle already moving to this pod gets a bonus over the competing requests

				if (getVehicleTarget(vehicleId) == podRequest.tile)
				{
					gain *= (1.0 + conf.ai_committedTargetGainMargin_pod);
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

			double seaCrossingCoefficient = getVehicleSeaCrossingCoefficient(vehicleId, tile);

			if (seaCrossingCoefficient <= 0.0)
				continue;

			// repair

			RepairInfo repairInfo = getVehicleRepairInfo(vehicleId, tile);

			double repairPriority = repairInfo.full ? conf.ai_combat_priority_repair : conf.ai_combat_priority_repair_partial;
			double totalTime = std::max(1.0, travelTime + static_cast<double>(repairInfo.time));
			double timeCoefficient = getExponentialCoefficient(conf.ai_combat_travel_time_scale, totalTime - 1.0) * seaCrossingCoefficient;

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

	// the stacks not worth chasing by themselves: they only add to the value of a base to march to

	std::vector<CombatOption> areaOptions;

	robin_hood::unordered_flat_set<MAP const *> attackTargetTiles;
	robin_hood::unordered_flat_set<MAP const *> huntTargetTiles;

	for (AttackTarget const &attackTarget : aiData.attackTargets)
	{
		attackTargetTiles.insert(attackTarget.tile);

		if (isHuntTarget(attackTarget))
		{
			huntTargetTiles.insert(attackTarget.tile);
		}

	}

	for (int vehicleId : aiData.combatVehicleIds)
	{
		VEH *vehicle = getVehicle(vehicleId);
		int unitId = vehicle->unit_id;
		int speed = getVehicleSpeed(vehicleId);

		if (!isVehicleAvailable(vehicleId))
			continue;

		// a garrison only defends

		if (isGarrisonVehicle(vehicleId))
			continue;

		MAP const *lastTarget = getVehicleTarget(vehicleId);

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

		// the target being valued is not worth chasing by itself

		bool areaOnly = false;

		auto addAttackOption = [&](AttackTarget &attackTarget, MapDoubleValue const &position, TaskType taskType, double attackValue, double attackLoss, bool exact, double damage, bool bombardment, double killValue, double effectCoefficient, double alienCaptureGain = 0.0)
		{
			// the time to attack: an attack this turn is not discounted, a multi turn approach is
			// the attack itself takes a full move after the arrival
			double travelTime = exact ? 0.0 : position.value + static_cast<double>(Rules->move_rate_roads) / static_cast<double>(std::max(1, getVehicleMaxMoves(vehicleId)));

			double seaCrossingCoefficient = exact ? 1.0 : getVehicleSeaCrossingCoefficient(vehicleId, position.tile);

			if (seaCrossingCoefficient <= 0.0)
				return;

			// a stack in the open is hunted from nearby only, an attack on a base may come from far away

			if (!exact && !attackTarget.isBase() && isVehicleSeaGoalTooFar(vehicleId, position.tile, travelTime))
				return;

			CombatOption option = {vehicleId, nullptr, -1, nullptr, travelTime, getCombatTravelTimeCoefficient(travelTime) * seaCrossingCoefficient, 0.0};
			option.committed = (lastTarget == attackTarget.tile);
			option.attackedTarget = &attackTarget;
			option.attackPosition = position.tile;
			option.attackTaskType = taskType;
			option.exact = exact;
			option.attackValue = attackValue;
			option.attackLoss = attackLoss;
			option.alienCaptureGain = alienCaptureGain;
			option.damage = damage;
			option.bombardment = bombardment;
			option.killValue = killValue;
			option.ownValue = getVehicleDestructionGain(vehicleId);
			option.effectCoefficient = effectCoefficient;
			option.capturer = taskType == TT_MELEE_ATTACK && attackTarget.getCaptureSlots() > 0.0 && attackTarget.isUnitCanCapture(unitId);
			option.gain = getAttackTaskGain(option);

			(areaOnly ? areaOptions : options).push_back(option);

		};

		for (AttackTarget &attackTarget : aiData.attackTargets)
		{
			EnemyStackInfo *stack = attackTarget.getStack();
			areaOnly = false;

			// an empty base: a vehicle that can capture it does so for the whole value of the target

			if (stack == nullptr)
			{
				double captureValue = attackTarget.getCombatValue();

				if (captureValue <= 0.0 || !attackTarget.isUnitCanCapture(unitId))
					continue;

				auto exactIterator = exactMeleePositions.find(attackTarget.tile);

				if (exactIterator != exactMeleePositions.end())
				{
					addAttackOption(attackTarget, MapDoubleValue(exactIterator->second.tile, 0.0), TT_MELEE_ATTACK, captureValue, 0.0, true, 1.0, false, captureValue, exactIterator->second.hastyCoefficient);
					continue;
				}

				MapDoubleValue capturePosition = getVehicleMeleeAttackPosition(vehicleId, attackTarget.tile);

				if (capturePosition.tile == nullptr || capturePosition.value == INF)
					continue;

				addAttackOption(attackTarget, capturePosition, TT_MELEE_ATTACK, captureValue, 0.0, false, 1.0, false, captureValue, 1.0);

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
			// another stack counts for a march only, an alien one does not count at all

			areaOnly =
				!(huntTargetTiles.contains(attackTarget.tile) && isHuntedFrom(attackTarget, getVehicleMapTile(vehicleId)))
				&&
				!stack->tileBaseOrBunker
				&&
				stack->tile->owner != aiFactionId
				&&
				meleePosition.value > 1.0
				&&
				artilleryPosition.value > 1.0
				&&
				speed <= stack->lowestSpeed
			;

			if (areaOnly && stack->alien)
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

				// an alien stack may be captured instead: without a fight and a loss, and its units are ours

				double alienCaptureChance = attackMode.combatMode == CM_MELEE && vehicle->triad() != TRIAD_AIR ? getAlienCaptureChance(*stack, attackMode.hastyCoefficient >= 1.0) : 0.0;
				double alienCaptureGain = alienCaptureChance <= 0.0 ? 0.0 : alienCaptureChance * getAlienCaptureValue(*stack);
				damage = alienCaptureChance + (1.0 - alienCaptureChance) * damage;

				// the value of one kill: the average destroy value of the stack and the share of the base capture value

				double baseShare = attackTarget.getBaseShare();
				double winningProbability = alienCaptureChance + (1.0 - alienCaptureChance) * getWinningProbability(combatEffect);

				// bombardment does not kill: it is worth the health it removes from the stack, in vehicles

				double destroyedVehicles = attackMode.bombardment ? combatEffect : winningProbability;
				double attackValue = (stack->destructionGain + baseShare) * destroyedVehicles + alienCaptureGain;
				double killValue = destroyedVehicles <= 0.0 ? 0.0 : attackValue / destroyedVehicles;

				// the attacker risks itself in melee and artillery duel, but not in bombardment
				// a missile is destroyed by the attack whatever the outcome

				double attackLoss =
					attackMode.bombardment ? 0.0 :
					vehicle->is_missile() ? getVehicleDestructionGain(vehicleId) :
					(1.0 - winningProbability) * getVehicleDestructionGain(vehicleId)
				;

				addAttackOption(attackTarget, attackMode.position, attackMode.taskType, attackValue, attackLoss, attackMode.exact, damage, attackMode.bombardment, killValue, attackMode.hastyCoefficient, alienCaptureGain);

			}

		}

	}

	// protection gain and, for a base, police gain as in the defender production
	// police is not provided by ogres

	// a solid location needs no more protection

	robin_hood::unordered_flat_set<DefendData const *> solidLocations;

	auto getDefendOptionGain = [&solidLocations](CombatOption const &option)
	{
		double protectionGain = solidLocations.contains(option.defendData) ? 0.0 : option.defendData->getVehicleGain(option.vehicleId) * option.travelTimeCoefficient;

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

		// stickiness: a defender of a location keeps it unless another location is meaningfully better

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

		Task defendTask(vehicleId, TT_HOLD, destination);
		defendTask.targetTaskType = TT_DEFEND;

		if (!transitVehicle(defendTask))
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

	// kept defenders: a location keeps the defenders it had the last turn, best first, until they reach the high mark and the police is sufficient
	// the location is solid when those there within PRODUCTION_ARRIVAL_TIME hold the low mark: the threat moves within the band and the defenders stay
	// a solid location takes no more protection, so it does not draw the free vehicles

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		while (true)
		{
			CombatOption *keptOption = nullptr;

			for (CombatOption &option : options)
			{
				if (option.defendData != &defendData || !option.committed || option.gain <= 0.0 || defenderVehicleIds.contains(option.vehicleId))
					continue;

				if (keptOption == nullptr || option.gain > keptOption->gain)
				{
					keptOption = &option;
				}

			}

			if (keptOption == nullptr)
				break;

			if (!assignDefender(*keptOption, keptOption->gain))
			{
				keptOption->gain = 0.0;
				continue;
			}

			if (getVehicle(keptOption->vehicleId)->triad() == TRIAD_LAND)
			{
				firstDefenderLocations.insert(&defendData);
			}

		}

		if (defendData.isProductionSufficient())
		{
			solidLocations.insert(&defendData);
		}

	}

	for (CombatOption &option : options)
	{
		if (option.defendData != nullptr && solidLocations.contains(option.defendData) && !defenderVehicleIds.contains(option.vehicleId))
		{
			option.gain = getDefendOptionGain(option);
		}
	}

	debug("\tsolid locations %d of %d\n", static_cast<int>(solidLocations.size()), static_cast<int>(aiData.defendLocations.size()));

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

	// a garrison not needed anywhere holds the nearest location: the one it stands at, if any

	{
		robin_hood::unordered_flat_map<int, CombatOption *> nearestOptions;

		for (CombatOption &option : options)
		{
			if (option.defendData == nullptr || defenderVehicleIds.contains(option.vehicleId) || !isGarrisonVehicle(option.vehicleId))
				continue;

			CombatOption *&nearestOption = nearestOptions[option.vehicleId];

			if (nearestOption == nullptr || option.travelTime < nearestOption->travelTime)
			{
				nearestOption = &option;
			}

		}

		for (auto &[vehicleId, nearestOption] : nearestOptions)
		{
			assignDefender(*nearestOption, nearestOption->defendData->getVehicleGain(vehicleId));
		}

	}

	// one vehicle per pod: the pairs of a vehicle and a pod are taken from the best one down
	// a second vehicle on the way to the same pod arrives for nothing, across the sea it takes a ferry for that
	// a vehicle takes any pods it reaches this turn and one beyond, none below its repair

	{
		robin_hood::unordered_flat_map<int, double> repairGains;
		std::vector<CombatOption *> podOptions;

		for (CombatOption &option : options)
		{
			if (option.gain <= 0.0)
				continue;

			if (option.repairTile != nullptr)
			{
				double &repairGain = repairGains[option.vehicleId];
				repairGain = std::max(repairGain, option.gain);
			}
			else if (option.podRequest != nullptr)
			{
				podOptions.push_back(&option);
			}

		}

		std::stable_sort(podOptions.begin(), podOptions.end(), [](CombatOption const *option1, CombatOption const *option2) { return option1->gain > option2->gain; });

		robin_hood::unordered_flat_set<MAP const *> takenPods;
		robin_hood::unordered_flat_set<int> remotePodVehicleIds;

		for (CombatOption *option : podOptions)
		{
			bool remote = option->travelTime > 1.0;
			auto repairGainIterator = repairGains.find(option->vehicleId);

			if
			(
				defenderVehicleIds.contains(option->vehicleId)
				|| takenPods.contains(option->podRequest->tile)
				|| (remote && remotePodVehicleIds.contains(option->vehicleId))
				|| (repairGainIterator != repairGains.end() && repairGainIterator->second > option->gain)
			)
			{
				option->gain = 0.0;
				continue;
			}

			takenPods.insert(option->podRequest->tile);

			if (remote)
			{
				remotePodVehicleIds.insert(option->vehicleId);
			}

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
	// the options the marching vehicles are reported by
	std::deque<CombatOption> marchOptions;

	robin_hood::unordered_flat_set<int> plannedVehicleIds;

	auto trackPoolTop = [&](CombatOption const &option, double gain)
	{
		// a vehicle in a planned strike attacks first
		if (plannedVehicleIds.contains(option.vehicleId))
			return;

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

		// a pod and the center of a march are remembered; an attack this turn and a repair are not

		if (option.podRequest != nullptr)
		{
			task.target = option.podRequest->tile;
			task.targetTaskType = TT_POD;
		}
		else if (option.attackedTarget != nullptr && task.type != TT_MELEE_ATTACK && task.type != TT_ARTILLERY_ATTACK)
		{
			task.target = option.attackedTarget->tile;
			task.targetTaskType = option.attackTaskType;
		}
		else if (option.marchTile != nullptr)
		{
			task.target = option.marchTile;
			task.targetTaskType = option.marchTaskType;
		}

		setTask(task);
		trackPoolTop(option, gain);
	};

	// the attack tasks: one per target, the best mode
	// an attack this turn is a local task, a march is a remote one
	// the number of the targets is limited by the target budget
	// a target takes the attackers it needs and no more: the defenders they are expected to destroy
	// first the strikes this turn: the attacks this turn that together cover a target
	// then the march: the vehicles left head for the bases, enemy or own, valued by all the enemies and bases around them
	// the other attacks this turn are tasks too, made only if they pay against the defender they meet
	// a waiting vehicle does not attack its target alone, it only bombards it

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

		// the planned strikes: the attacks this turn that together destroy a target
		// the candidates are the attacks this turn of the vehicles that do not defend, the best mode per target, whatever their own gain:
		// an attack that does not pay alone may pay in a strike
		// an attack in a strike is worth the share of the target value its damage covers, minus its expected loss
		// the artillery is assigned first: a bombardment costs the attacker nothing and the artillery clears the way for the melee
		// a target that all its candidates together do not cover is closed first: it would only draw attackers away from the possible ones
		// a target takes attackers by that gain until the damage it needs is covered
		// then the least filled target that is not covered is dropped and its attackers are assigned again to the rest,
		// until every target with attackers is covered
		// a dropped target gets a second chance: the vehicles left free may cover it together
		// a planned attack is made whatever defender it meets, the artillery first, then the melee, before any other task

		// the gain of an attack in a strike: the share of the target value its damage covers, minus its expected loss
		// 0 for a target that needs no damage or has no value

		auto getStrikeGain = [&](CombatOption const &option)
		{
			double requiredDamage = option.attackedTarget->getRequiredDamage();
			double targetValue = option.attackedTarget->getCombatValue();

			if (requiredDamage <= 0.0 || targetValue <= 0.0)
				return 0.0;

			// the base value is shared with the capturer

			double destroyValue = option.attackedTarget->getDestroyGain();
			double unitDamageValue = destroyValue / requiredDamage + (targetValue - destroyValue) / (requiredDamage + option.attackedTarget->getCaptureSlots());

			return unitDamageValue * option.damage + option.alienCaptureGain - option.attackLoss;

		};

		struct StrikeCandidate
		{
			CombatOption const *option;
			double gain;
			bool artillery;
		};

		std::vector<StrikeCandidate> strikeCandidates;

		{
			robin_hood::unordered_flat_map<int, std::vector<CombatOption const *>> vehicleExactOptions;

			for (CombatOption const &option : options)
			{
				if (option.attackedTarget == nullptr || !option.exact || defenderVehicleIds.contains(option.vehicleId))
					continue;

				std::vector<CombatOption const *> &exactOptions = vehicleExactOptions[option.vehicleId];

				bool found = false;

				for (CombatOption const *&exactOption : exactOptions)
				{
					if (exactOption->attackedTarget == option.attackedTarget)
					{
						if (option.gain > exactOption->gain)
						{
							exactOption = &option;
						}
						found = true;
						break;
					}
				}

				if (!found)
				{
					exactOptions.push_back(&option);
				}

			}

			for (auto const &[vehicleId, exactOptions] : vehicleExactOptions)
			{
				for (CombatOption const *option : exactOptions)
				{
					double gain = getStrikeGain(*option);

					// a pod or repair task worth more keeps the vehicle: a damaged vehicle repairs rather than strikes

					if (gain <= 0.0 || gain <= getOtherTerminalGain(vehicleId))
						continue;

					strikeCandidates.push_back({option, gain, option->attackTaskType == TT_ARTILLERY_ATTACK});
				}

			}

		}

		std::sort
		(
			strikeCandidates.begin(),
			strikeCandidates.end(),
			[](StrikeCandidate const &a, StrikeCandidate const &b)
			{
				return
					a.artillery != b.artillery ? a.artillery :
					a.gain != b.gain ? a.gain > b.gain :
					a.option->vehicleId != b.option->vehicleId ? a.option->vehicleId < b.option->vehicleId :
					a.option->attackedTarget->tile < b.option->attackedTarget->tile
				;
			}
		);

		robin_hood::unordered_flat_map<MAP const *, TargetDamage> strikeDamages;
		robin_hood::unordered_flat_map<int, StrikeCandidate const *> strikeAssignments;
		// the targets left uncovered by the assignment: they may be covered later
		robin_hood::unordered_flat_set<MAP const *> droppedTargetTiles;
		// the targets not to strike: impossible to cover or vetoed
		robin_hood::unordered_flat_set<MAP const *> closedTargetTiles;

		robin_hood::unordered_flat_map<MAP const *, std::vector<StrikeCandidate const *>> targetStrikeCandidates;

		for (StrikeCandidate const &candidate : strikeCandidates)
		{
			targetStrikeCandidates[candidate.option->attackedTarget->tile].push_back(&candidate);
		}

		// a strike on one target by the vehicles that do not strike yet: they are taken by gain while the target needs them

		struct TargetStrike
		{
			std::vector<StrikeCandidate const *> candidates;
			TargetDamage damage;
			double gain = 0.0;
		};

		auto getTargetStrike = [&](MAP const *targetTile)
		{
			std::vector<StrikeCandidate const *> const &candidates = targetStrikeCandidates.at(targetTile);

			TargetStrike strike;
			strike.damage = TargetDamage(*candidates.front()->option->attackedTarget);

			for (StrikeCandidate const *candidate : candidates)
			{
				CombatOption const &option = *candidate->option;

				if (strikeAssignments.contains(option.vehicleId) || !strike.damage.isNeeded(option))
					continue;

				strike.damage.take(option);
				strike.candidates.push_back(candidate);
				strike.gain += candidate->gain;

			}

			return strike;

		};

		// close the targets that all the vehicles in reach together do not cover

		for (auto const &[targetTile, candidates] : targetStrikeCandidates)
		{
			if (!getTargetStrike(targetTile).damage.isCovered())
			{
				closedTargetTiles.insert(targetTile);
				debug("\t%s strike impossible, vehicles in reach=%d\n", getLocationString(targetTile), static_cast<int>(candidates.size()));
			}
		}

		auto assignStrikes = [&]()
		{
			for (StrikeCandidate const &candidate : strikeCandidates)
			{
				CombatOption const &option = *candidate.option;

				if (strikeAssignments.contains(option.vehicleId))
					continue;

				if (closedTargetTiles.contains(option.attackedTarget->tile) || droppedTargetTiles.contains(option.attackedTarget->tile))
					continue;

				auto damageIterator = strikeDamages.find(option.attackedTarget->tile);

				if (damageIterator == strikeDamages.end())
				{
					damageIterator = strikeDamages.emplace(option.attackedTarget->tile, TargetDamage(*option.attackedTarget)).first;
				}

				if (!damageIterator->second.isNeeded(option))
					continue;

				damageIterator->second.take(option);
				strikeAssignments.emplace(option.vehicleId, &candidate);

			}

		};

		auto releaseStrikeVehicles = [&](MAP const *targetTile)
		{
			for (auto iterator = strikeAssignments.begin(); iterator != strikeAssignments.end(); )
			{
				if (iterator->second->option->attackedTarget->tile == targetTile)
				{
					iterator = strikeAssignments.erase(iterator);
				}
				else
				{
					++iterator;
				}
			}

		};

		// assigns the strikes and drops the targets left uncovered, the least filled first, until every target with attackers is covered
		// then the free vehicles strike the dropped targets they cover together, the target with the highest total gain first

		auto settleStrikes = [&]()
		{
			assignStrikes();

			while (true)
			{
				// the least filled target with attackers that is not covered

				MAP const *leastFilledTile = nullptr;
				double leastFilledShare = DBL_MAX;

				for (auto const &[vehicleId, candidate] : strikeAssignments)
				{
					AttackTarget const &attackTarget = *candidate->option->attackedTarget;
					TargetDamage const &targetDamage = strikeDamages.at(attackTarget.tile);

					if (targetDamage.isCovered())
						continue;

					double filledShare = 1.0 - targetDamage.getRemainingShare();

					if (filledShare < leastFilledShare || (filledShare == leastFilledShare && attackTarget.tile < leastFilledTile))
					{
						leastFilledTile = attackTarget.tile;
						leastFilledShare = filledShare;
					}

				}

				if (leastFilledTile == nullptr)
					break;

				droppedTargetTiles.insert(leastFilledTile);
				releaseStrikeVehicles(leastFilledTile);
				assignStrikes();

			}

			while (true)
			{
				MAP const *bestTile = nullptr;
				TargetStrike bestStrike;

				for (MAP const *targetTile : droppedTargetTiles)
				{
					TargetStrike strike = getTargetStrike(targetTile);

					if (strike.candidates.empty() || !strike.damage.isCovered())
						continue;

					if (bestTile == nullptr || strike.gain > bestStrike.gain || (strike.gain == bestStrike.gain && targetTile < bestTile))
					{
						bestTile = targetTile;
						bestStrike = strike;
					}

				}

				if (bestTile == nullptr)
					break;

				for (StrikeCandidate const *candidate : bestStrike.candidates)
				{
					strikeAssignments.emplace(candidate->option->vehicleId, candidate);
				}

				strikeDamages.at(bestTile) = bestStrike.damage;
				droppedTargetTiles.erase(bestTile);

				debug("\t%s strike second chance gain=%5.2f vehicles=%d\n", getLocationString(bestTile), bestStrike.gain, static_cast<int>(bestStrike.candidates.size()));

			}

		};

		settleStrikes();

		// the retaliation veto: the hostile vehicles attack next turn the vehicles where they end this turn
		// a strike leaves its attackers at their attack positions (a capturer in the captured base, a missile is gone) and destroys its target
		// a target is struck only if its strike gains more than the expected loss it adds to all the exposed vehicles:
		// the total loss with the strike against the total loss without it, its attackers staying where they stand and the target alive
		// the target that pays the least below zero is dropped and its attackers are assigned again, then the plan is checked again

		robin_hood::unordered_flat_map<int, MAP const *> const standingTiles = getCombatVehicleTiles(aiFactionId);

		auto getStrikeEndTiles = [&](MAP const *exceptTargetTile)
		{
			robin_hood::unordered_flat_map<int, MAP const *> endTiles = standingTiles;

			for (auto const &[vehicleId, candidate] : strikeAssignments)
			{
				CombatOption const &option = *candidate->option;

				if (option.attackedTarget->tile == exceptTargetTile)
					continue;

				if (getVehicle(vehicleId)->is_missile())
				{
					endTiles.erase(vehicleId);
					continue;
				}

				endTiles[vehicleId] = option.attackedTarget->getStack() == nullptr ? option.attackedTarget->tile : option.attackPosition;

			}

			return endTiles;

		};

		auto getStrikeDestroyedTiles = [&](MAP const *exceptTargetTile)
		{
			robin_hood::unordered_flat_set<MAP const *> destroyedTiles;

			for (auto const &[vehicleId, candidate] : strikeAssignments)
			{
				AttackTarget const &attackTarget = *candidate->option->attackedTarget;

				if (attackTarget.tile == exceptTargetTile || attackTarget.getStack() == nullptr)
					continue;

				destroyedTiles.insert(attackTarget.tile);

			}

			return destroyedTiles;

		};

		RetaliationField retaliationField;

		while (true)
		{
			robin_hood::unordered_flat_map<MAP const *, double> targetStrikeGains;

			for (auto const &[vehicleId, candidate] : strikeAssignments)
			{
				targetStrikeGains[candidate->option->attackedTarget->tile] += candidate->gain;
			}

			robin_hood::unordered_flat_map<int, MAP const *> planEndTiles = getStrikeEndTiles(nullptr);
			retaliationField.build(aiFactionId, planEndTiles, getStrikeDestroyedTiles(nullptr));
			double planLoss = retaliationField.getTotalLoss(planEndTiles);

			MAP const *worstTargetTile = nullptr;
			double worstNetGain = 0.0;
			double worstStrikeGain = 0.0;
			double worstAddedLoss = 0.0;

			for (auto const &[targetTile, strikeGain] : targetStrikeGains)
			{
				robin_hood::unordered_flat_map<int, MAP const *> endTiles = getStrikeEndTiles(targetTile);
				RetaliationField field;
				field.build(aiFactionId, endTiles, getStrikeDestroyedTiles(targetTile));

				double addedLoss = planLoss - field.getTotalLoss(endTiles);
				double netGain = strikeGain - addedLoss;

				debug("\t%s strike gain=%5.2f retaliation=%5.2f net=%5.2f\n", getLocationString(targetTile), strikeGain, addedLoss, netGain);

				if (netGain < worstNetGain || (netGain == worstNetGain && worstTargetTile != nullptr && targetTile < worstTargetTile))
				{
					worstTargetTile = targetTile;
					worstNetGain = netGain;
					worstStrikeGain = strikeGain;
					worstAddedLoss = addedLoss;
				}

			}

			if (worstTargetTile == nullptr)
				break;

			debug("\t%s strike vetoed\n", getLocationString(worstTargetTile));
			autoplay_journal_strike_veto(aiFactionId, getX(worstTargetTile), getY(worstTargetTile), worstStrikeGain, worstAddedLoss);

			closedTargetTiles.insert(worstTargetTile);
			releaseStrikeVehicles(worstTargetTile);
			settleStrikes();

		}

		// the capturer of every base is its weakest attacker able to enter: it comes last

		robin_hood::unordered_flat_map<MAP const *, CombatOption const *> strikeCapturers;

		for (auto const &[vehicleId, candidate] : strikeAssignments)
		{
			CombatOption const &option = *candidate->option;

			if (!option.capturer)
				continue;

			CombatOption const *&capturer = strikeCapturers[option.attackedTarget->tile];

			if (capturer == nullptr || option.damage < capturer->damage || (option.damage == capturer->damage && option.vehicleId < capturer->vehicleId))
			{
				capturer = &option;
			}

		}

		for (auto const &[vehicleId, candidate] : strikeAssignments)
		{
			CombatOption const &option = *candidate->option;
			auto capturerIterator = strikeCapturers.find(option.attackedTarget->tile);
			bool last = capturerIterator != strikeCapturers.end() && capturerIterator->second == &option;

			Task task(vehicleId, option.attackTaskType, option.attackPosition, option.attackedTarget->tile);
			task.planned = true;
			task.priority = (candidate->artillery ? 2.0 : last ? 0.5 : 1.0) * PLANNED_STRIKE_PRIORITY + candidate->gain;
			setTask(task);

			poolTopGains[vehicleId] = candidate->gain;
			poolTopOptions[vehicleId] = &option;
			plannedVehicleIds.insert(vehicleId);

			// the strike covers the target: no approach is needed

			targetDamages.at(option.attackedTarget->tile).take(option);

			debug("\t[%4d] attack task %s -> %s from %s strike gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile), getLocationString(option.attackPosition), candidate->gain);

		}

		// the march: the vehicles that neither defend nor strike this turn head for a base, enemy or own
		// a base is the center of an area: the enemy vehicles around it (and around an enemy base the enemy bases, too) count as if they stood in it,
		// their weight fading linearly from 1 at the center to 0 at the radius; the combat odds stay those of the real place
		// the gain is that of one attack in this imagined base, the same as in a strike when the radius is 0:
		//   the average part of a defender an attack destroys * (the average kill value + the base values shared by all the attacks and one capturer) - the average loss of an attack
		//   where less than one enemy counts, the gain slides to that of an empty base: the base values with no loss
		// the bases around an own base do not count: what the enemies near it can do to us is in their kill value
		// the enemies change every turn, the bases do not: the vehicles keep their direction

		struct MarchTarget
		{
			CombatOption const *option;
			double strikeGain;
			int index;
			double units;
			double destroyValue;
			double baseValue;
			bool canCapture;
		};

		struct MarchCenter
		{
			MAP const *tile;
			// nullptr for an own base
			AttackTarget const *attackTarget;
			// a single enemy stack in the open: approached directly and valued without the area around
			bool hunt = false;
		};

		struct MarchWeight
		{
			MarchTarget const *target;
			double weight;
		};

		// a vehicle at a center

		struct MarchChoice
		{
			int center;
			// the attack on the center base; nullptr for an own base
			CombatOption const *option;
			double commitment;
			std::vector<MarchWeight> weights;
			// the part of the need of the center one such vehicle covers, and the part of it lost if the vehicle is the capturer
			double coverage;
			double captureCoverage;
			bool canCapture;
			// for the sea to cross on the way to the center
			double seaCrossingCoefficient = 1.0;
		};

		struct MarchVehicle
		{
			int vehicleId;
			std::vector<MarchTarget> targets;
			std::vector<MarchChoice> choices;
			MarchChoice const *choice = nullptr;
			double gain = 0.0;
			int version = -1;
		};

		struct MarchValue
		{
			double gain = 0.0;
			double units = 0.0;
			double damage = 1.0;
			double presence = 0.0;
			double travelTime = 0.0;
		};

		double const marchRadius = conf.ai_march_radius;

		// a hunted target takes vehicles until they are expected to destroy this part of it: one vehicle with a good chance to win or two with a fair one

		constexpr double HUNT_COVERAGE = 0.8;

		auto getMarchWeight = [&](MAP const *tile1, MAP const *tile2)
		{
			double range = static_cast<double>(getRange(tile1, tile2));
			return range == 0.0 ? 1.0 : range >= marchRadius ? 0.0 : 1.0 - range / marchRadius;
		};

		std::vector<MarchCenter> marchCenters;
		robin_hood::unordered_flat_map<MAP const *, int> attackTargetIndexes;
		std::vector<TargetDamage> initialMarchDamages;

		for (AttackTarget const &attackTarget : aiData.attackTargets)
		{
			attackTargetIndexes.emplace(attackTarget.tile, static_cast<int>(initialMarchDamages.size()));
			initialMarchDamages.push_back(targetDamages.at(attackTarget.tile));

			// an empty base with an enemy next to it: the enemy counts in the area, so the base value does, too

			if (attackTarget.isBase() && attackTarget.getStack() == nullptr && attackTarget.guarded)
			{
				initialMarchDamages.back().remaining = 1.0;
				initialMarchDamages.back().required = 1.0;
			}

			if (attackTarget.isBase())
			{
				marchCenters.push_back({attackTarget.tile, &attackTarget});
			}
			else if (huntTargetTiles.contains(attackTarget.tile))
			{
				marchCenters.push_back({attackTarget.tile, &attackTarget, true});
				initialMarchDamages.back().remaining -= (1.0 - HUNT_COVERAGE) * initialMarchDamages.back().required;
			}

		}

		for (int baseId : aiData.baseIds)
		{
			marchCenters.push_back({getBaseMapTile(baseId), nullptr});
		}

		std::vector<TargetDamage> marchDamages = initialMarchDamages;

		auto getMarchValue = [&](MarchChoice const &choice)
		{
			MarchValue value;

			double destroyValue = 0.0;
			double captureValue = 0.0;
			double noCaptureValue = 0.0;
			double damageSum = 0.0;
			double lossSum = 0.0;
			double travelTimeSum = 0.0;

			for (MarchWeight const &marchWeight : choice.weights)
			{
				MarchTarget const &target = *marchWeight.target;

				if (!marchDamages.at(target.index).isNeeded(*target.option))
					continue;

				double unitWeight = marchWeight.weight * target.units;

				value.units += unitWeight;
				destroyValue += marchWeight.weight * target.destroyValue;
				damageSum += unitWeight * target.option->damage;
				lossSum += unitWeight * target.option->attackLoss;
				travelTimeSum += unitWeight * target.option->travelTime;

				if (choice.option != nullptr)
				{
					(target.canCapture ? captureValue : noCaptureValue) += marchWeight.weight * target.baseValue;
				}

			}

			value.presence = std::min(1.0, value.units);
			double loss = 0.0;

			if (value.units > 0.0)
			{
				value.damage = 1.0 - value.presence * (1.0 - damageSum / value.units);
				loss = value.presence * lossSum / value.units;
				value.travelTime = travelTimeSum / value.units;
			}

			// an own base: the time to attack the enemies around it, an enemy one: the time to attack it

			if (choice.option != nullptr)
			{
				value.travelTime = choice.option->travelTime;
			}

			value.gain = value.damage * (destroyValue / std::max(1.0, value.units) + (captureValue + value.presence * noCaptureValue) / (value.units + 1.0)) - loss;

			return value;

		};

		// the weight of an alien stack for an own base: aliens wander until they meet something to attack, so their threat to the base falls sharply with their approach time
		// an alien this many turns away or farther does not count; alien artillery is no threat to a base at any distance

		constexpr double ALIEN_COVER_TIME = 4.0;

		std::map<std::pair<int, int>, double> alienCoverWeights;

		auto getAlienCoverWeight = [&](int center, MarchTarget const &target)
		{
			auto [iterator, inserted] = alienCoverWeights.emplace(std::make_pair(center, target.index), 0.0);

			if (!inserted)
				return iterator->second;

			double approachTime = INF;

			for (int alienVehiclePad0 : target.option->attackedTarget->getStack()->vehiclePad0s)
			{
				int alienVehicleId = getVehicleIdByPad0(alienVehiclePad0);

				if (alienVehicleId == -1 || !isMeleeVehicle(alienVehicleId))
					continue;

				approachTime = std::min(approachTime, getVehicleApproachTime(alienVehicleId, marchCenters.at(center).tile));

			}

			iterator->second = approachTime >= ALIEN_COVER_TIME ? 0.0 : getBaseThreatApproachCoefficient(approachTime);

			return iterator->second;

		};

		// the vehicles and the centers they can choose

		std::vector<MarchVehicle> marchVehicles;

		{
			robin_hood::unordered_flat_map<int, std::vector<MarchTarget>> vehicleMarchTargets;

			for (std::vector<CombatOption> const *optionList : {&options, &areaOptions})
			{
				for (CombatOption const &option : *optionList)
				{
					int vehicleId = option.vehicleId;

					if (option.attackedTarget == nullptr || defenderVehicleIds.contains(vehicleId) || temporaryDefenderVehicleIds.contains(vehicleId) || strikeAssignments.contains(vehicleId))
						continue;

					// the best mode of the vehicle against the target

					AttackTarget const &attackTarget = *option.attackedTarget;
					EnemyStackInfo *stack = attackTarget.getStack();

					MarchTarget marchTarget =
					{
						&option,
						getStrikeGain(option),
						attackTargetIndexes.at(attackTarget.tile),
						stack == nullptr ? 0.0 : static_cast<double>(stack->vehiclePad0s.size()),
						stack == nullptr ? 0.0 : attackTarget.getDestroyGain(),
						attackTarget.getCombatValue() - attackTarget.getDestroyGain(),
						attackTarget.isUnitCanCapture(getVehicle(vehicleId)->unit_id)
					};

					std::vector<MarchTarget> &targets = vehicleMarchTargets[vehicleId];

					if (!targets.empty() && targets.back().option->attackedTarget == option.attackedTarget)
					{
						if (marchTarget.strikeGain > targets.back().strikeGain)
						{
							targets.back() = marchTarget;
						}
					}
					else
					{
						targets.push_back(marchTarget);
					}

				}

			}

			for (int vehicleId : aiData.combatVehicleIds)
			{
				auto iterator = vehicleMarchTargets.find(vehicleId);

				if (iterator != vehicleMarchTargets.end())
				{
					marchVehicles.push_back({vehicleId, iterator->second, {}});
				}

			}

		}

		for (MarchVehicle &marchVehicle : marchVehicles)
		{
			int vehicleId = marchVehicle.vehicleId;
			int triad = getVehicle(vehicleId)->triad();

			// a pod near a base does not commit the vehicle to the base

			MAP const *lastTarget = getVehicleTargetTaskType(vehicleId) == TT_POD ? nullptr : getVehicleTarget(vehicleId);

			for (int center = 0; center < static_cast<int>(marchCenters.size()); center++)
			{
				MarchCenter const &marchCenter = marchCenters.at(center);

				MarchChoice choice = {center, nullptr, lastTarget == nullptr ? 0.0 : getMarchWeight(lastTarget, marchCenter.tile), {}, 0.0, 0.0, false};

				if (marchCenter.attackTarget != nullptr)
				{
					for (MarchTarget const &target : marchVehicle.targets)
					{
						if (target.option->attackedTarget == marchCenter.attackTarget)
						{
							choice.option = target.option;
							choice.canCapture = target.canCapture;
						}
					}

					if (choice.option == nullptr)
						continue;

					if (marchCenter.hunt)
					{
						// a target attackable this turn has its attack task

						if (choice.option->exact || !isHuntedFrom(*marchCenter.attackTarget, getVehicleMapTile(vehicleId)))
							continue;

						// a vehicle keeps its target, also when the target has moved a tile

						choice.commitment = lastTarget != nullptr && getRange(lastTarget, marchCenter.tile) <= 1 ? 1.0 : 0.0;

					}

				}

				MAP const *centerPosition = choice.option == nullptr ? marchCenter.tile : choice.option->attackPosition;

				choice.seaCrossingCoefficient = getVehicleSeaCrossingCoefficient(vehicleId, centerPosition);

				if (choice.seaCrossingCoefficient <= 0.0)
					continue;

				for (MarchTarget const &target : marchVehicle.targets)
				{
					// an empty enemy base does not threaten an own one

					if (choice.option == nullptr && target.units == 0.0)
						continue;

					if (marchCenter.hunt && target.option != choice.option)
						continue;

					double weight = getMarchWeight(marchCenter.tile, target.option->attackedTarget->tile);

					if (choice.option == nullptr && target.option->attackedTarget->getStack()->alien)
					{
						weight = std::min(weight, getAlienCoverWeight(center, target));
					}

					if (weight <= 0.0)
						continue;

					// a target attacked from another land or sea cluster is not a part of the area

					if (target.option != choice.option)
					{
						if (triad == TRIAD_SEA && !isSameSeaCluster(centerPosition, target.option->attackPosition))
							continue;

						if (triad == TRIAD_LAND && !isSameLandCluster(centerPosition, target.option->attackPosition))
							continue;
					}

					choice.weights.push_back({&target, weight});

				}

				if (choice.weights.empty())
					continue;

				MarchValue value = getMarchValue(choice);

				assert(marchRadius > 0.0 || choice.option == nullptr || !targetDamages.at(marchCenter.tile).isNeeded(*choice.option) || fabs(value.gain - getStrikeGain(*choice.option)) < 1e-6);

				if (value.gain <= 0.0)
					continue;

				// an enemy base needs the vehicles to destroy its garrison and the field units around by their weight: these can join the fight, the garrisons around stay in their bases
				// an own base needs them for all the enemies around

				if (choice.option == nullptr)
				{
					choice.coverage = value.damage / std::max(0.01, value.units);
				}
				else
				{
					double units = 0.0;
					double damageSum = 0.0;

					for (MarchWeight const &marchWeight : choice.weights)
					{
						MarchTarget const &target = *marchWeight.target;

						if (target.option != choice.option && target.option->attackedTarget->isBase())
							continue;

						units += marchWeight.weight * target.units;
						damageSum += marchWeight.weight * target.units * target.option->damage;

					}

					double presence = std::min(1.0, units);
					double damage = units > 0.0 ? 1.0 - presence * (1.0 - damageSum / units) : 1.0;
					choice.coverage = damage / std::max(0.01, units);
					choice.captureCoverage = presence * choice.coverage;
				}

				marchVehicle.choices.push_back(choice);

			}

		}

		// the vehicles are taken by gain, each takes its part of every enemy and base it counts: one with enough attackers is out for the next vehicles
		// the gains change only when that happens: a vehicle is valued again when it comes up with an outdated gain
		// a center all its vehicles together do not cover is dropped, the least filled first, and the vehicles are assigned again
		// an enemy base needs one more vehicle, able to capture it

		robin_hood::unordered_flat_set<int> droppedMarchCenters;

		auto isMarchCovered = [&](std::vector<MarchChoice const *> const &choices, double requiredCoverage, double &coverage)
		{
			coverage = 0.0;
			double minCaptureCoverage = INF;

			for (MarchChoice const *choice : choices)
			{
				coverage += choice->coverage;

				if (choice->canCapture)
				{
					minCaptureCoverage = std::min(minCaptureCoverage, choice->captureCoverage);
				}
			}

			if (!choices.empty() && marchCenters.at(choices.front()->center).hunt)
			{
				// a single mobile alien is hunted one by one: it hardly heals; a fungal tower heals every turn and a faction unit may, so they need enough vehicles at once

				EnemyStackInfo const *stack = marchCenters.at(choices.front()->center).attackTarget->getStack();
				return (stack->alien && !stack->alienFungalTower && stack->vehiclePad0s.size() == 1) || coverage >= HUNT_COVERAGE;
			}

			if (!choices.empty() && marchCenters.at(choices.front()->center).attackTarget != nullptr)
			{
				if (minCaptureCoverage == INF)
					return false;

				coverage -= minCaptureCoverage;

			}

			return coverage >= requiredCoverage;

		};

		auto selectMarchChoice = [&](MarchVehicle &marchVehicle)
		{
			marchVehicle.choice = nullptr;
			marchVehicle.gain = 0.0;

			for (MarchChoice const &choice : marchVehicle.choices)
			{
				if (droppedMarchCenters.contains(choice.center))
					continue;

				MarchValue value = getMarchValue(choice);
				double gain = value.gain * choice.seaCrossingCoefficient * getCombatTravelTimeCoefficient(value.travelTime) * (1.0 + conf.ai_committedTargetGainMargin * choice.commitment);

				if (gain > marchVehicle.gain)
				{
					marchVehicle.choice = &choice;
					marchVehicle.gain = gain;
				}

			}

			if (marchVehicle.gain <= getOtherTerminalGain(marchVehicle.vehicleId))
			{
				marchVehicle.choice = nullptr;
			}

		};

		std::vector<std::vector<MarchVehicle const *>> centerVehicles;

		while (true)
		{
			marchDamages = initialMarchDamages;
			centerVehicles.assign(marchCenters.size(), {});

			std::vector<MarchVehicle *> freeVehicles;
			int version = 0;

			for (MarchVehicle &marchVehicle : marchVehicles)
			{
				selectMarchChoice(marchVehicle);
				marchVehicle.version = version;
				freeVehicles.push_back(&marchVehicle);
			}

			while (true)
			{
				size_t bestIndex = freeVehicles.size();

				for (size_t index = 0; index < freeVehicles.size(); index++)
				{
					if (freeVehicles.at(index)->choice != nullptr && (bestIndex == freeVehicles.size() || freeVehicles.at(index)->gain > freeVehicles.at(bestIndex)->gain))
					{
						bestIndex = index;
					}
				}

				if (bestIndex == freeVehicles.size())
					break;

				MarchVehicle &marchVehicle = *freeVehicles.at(bestIndex);

				if (marchVehicle.version < version)
				{
					selectMarchChoice(marchVehicle);
					marchVehicle.version = version;
					continue;
				}

				MarchChoice const &choice = *marchVehicle.choice;
				double units = getMarchValue(choice).units;

				for (MarchWeight const &marchWeight : choice.weights)
				{
					MarchTarget const &target = *marchWeight.target;
					TargetDamage &targetDamage = marchDamages.at(target.index);

					if (!targetDamage.isNeeded(*target.option))
						continue;

					double share = target.units > 0.0 ? marchWeight.weight * target.units / std::max(1.0, units) : marchWeight.weight / (units + 1.0);
					targetDamage.take(*target.option, share);

					if (!targetDamage.isNeeded(*target.option))
					{
						version++;
					}

				}

				centerVehicles.at(choice.center).push_back(&marchVehicle);
				freeVehicles.erase(freeVehicles.begin() + static_cast<std::ptrdiff_t>(bestIndex));

			}

			int leastFilledCenter = -1;
			double leastCoverage = INF;

			for (int center = 0; center < static_cast<int>(marchCenters.size()); center++)
			{
				if (centerVehicles.at(center).empty())
					continue;

				std::vector<MarchChoice const *> choices;

				for (MarchVehicle const *marchVehicle : centerVehicles.at(center))
				{
					choices.push_back(marchVehicle->choice);
				}

				double coverage;

				if (!isMarchCovered(choices, 1.0, coverage) && coverage < leastCoverage)
				{
					leastFilledCenter = center;
					leastCoverage = coverage;
				}

			}

			if (leastFilledCenter == -1)
				break;

			debug("\t%s march dropped vehicles=%d coverage=%4.2f\n", getLocationString(marchCenters.at(leastFilledCenter).tile), static_cast<int>(centerVehicles.at(leastFilledCenter).size()), leastCoverage);

			droppedMarchCenters.insert(leastFilledCenter);

		}

		// the vehicles of an own base go into it
		// the vehicles of an enemy base gather in one own base, one per triad: the one with the least total way of the group through it, the closest to the target among about equal ones
		// they march once those gathered cover the garrison of the target and the field units around it together
		// a vehicle on the road past the gathering base counts as gathered; the farther the group is on the road the less it takes to go on
		// if there are not enough the vehicles on the road go back to the gathering base; those across the sea hold where they stand
		// a marching vehicle in reach of the target waits there for the strike

		robin_hood::unordered_flat_map<int, MAP const *> waitingTargetTiles;

		auto addMarchTask = [&](MarchVehicle const &marchVehicle, Task task, TaskType marchTaskType)
		{
			int vehicleId = marchVehicle.vehicleId;
			MAP const *centerTile = marchCenters.at(marchVehicle.choice->center).tile;

			task.terminal = true;

			if (task.type != TT_HOLD)
			{
				task.remote = true;
				task.transit = true;
			}

			CombatOption marchOption = {vehicleId, nullptr, -1, nullptr, getMarchValue(*marchVehicle.choice).travelTime, 1.0, marchVehicle.gain};
			marchOption.marchTaskType = marchTaskType;
			marchOption.marchTile = centerTile;
			marchOptions.push_back(marchOption);

			addPoolTask(marchOptions.back(), task, marchVehicle.gain);

			debug("\t[%4d] march task %s -> %s at %s %s gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(centerTile), getLocationString(task.destination), Task::getTaskTypeName(marchTaskType), marchVehicle.gain);

		};

		// a way that does not exist or takes longer counts as this many turns

		double const MAX_MARCH_TIME = 100.0;

		auto getMarchTime = [&](int vehicleId, MAP const *org, MAP const *dst)
		{
			return org == dst ? 0.0 : std::min(MAX_MARCH_TIME, getVehicleTravelTime(vehicleId, org, dst));
		};

		for (int center = 0; center < static_cast<int>(marchCenters.size()); center++)
		{
			MarchCenter const &marchCenter = marchCenters.at(center);
			std::vector<MarchVehicle const *> const &vehicles = centerVehicles.at(center);

			if (vehicles.empty())
				continue;

			if (marchCenter.attackTarget == nullptr)
			{
				for (MarchVehicle const *marchVehicle : vehicles)
				{
					addMarchTask(*marchVehicle, Task(marchVehicle->vehicleId, getVehicleMapTile(marchVehicle->vehicleId) == marchCenter.tile ? TT_HOLD : TT_MOVE, marchCenter.tile), TT_COVER);
				}

				autoplay_journal_march(aiFactionId, getX(marchCenter.tile), getY(marchCenter.tile), true, static_cast<int>(vehicles.size()), 0, 0.0, 0.0, false);

				continue;

			}

			if (marchCenter.hunt)
			{
				for (MarchVehicle const *marchVehicle : vehicles)
				{
					addMarchTask(*marchVehicle, Task(marchVehicle->vehicleId, TT_MOVE, marchVehicle->choice->option->attackPosition), TT_HUNT);
				}

				continue;

			}

			// the gathering base of every triad

			std::array<MAP const *, 3> gatheringTiles = {};

			for (int triad = 0; triad < 3; triad++)
			{
				struct GatheringBase
				{
					MAP const *tile;
					double totalTime;
					double targetTime;
				};

				std::vector<GatheringBase> gatheringBases;
				double minTotalTime = INF;
				int count = 0;

				for (int baseId : aiData.baseIds)
				{
					MAP const *baseTile = getBaseMapTile(baseId);
					GatheringBase gatheringBase = {baseTile, 0.0, 0.0};
					bool reachable = false;
					count = 0;

					for (MarchVehicle const *marchVehicle : vehicles)
					{
						int vehicleId = marchVehicle->vehicleId;

						if (getVehicle(vehicleId)->triad() != triad)
							continue;

						count++;
						double baseTime = getMarchTime(vehicleId, getVehicleMapTile(vehicleId), baseTile);
						double targetTime = getMarchTime(vehicleId, baseTile, marchCenter.tile);

						reachable = reachable || (baseTime < MAX_MARCH_TIME && targetTime < MAX_MARCH_TIME);
						gatheringBase.totalTime += baseTime + targetTime;
						gatheringBase.targetTime += targetTime;

					}

					if (count == 0)
						break;

					if (!reachable)
						continue;

					gatheringBases.push_back(gatheringBase);
					minTotalTime = std::min(minTotalTime, gatheringBase.totalTime);

				}

				double bestTargetTime = INF;

				for (GatheringBase const &gatheringBase : gatheringBases)
				{
					// about equal: within a turn per vehicle

					if (gatheringBase.totalTime <= minTotalTime + static_cast<double>(count) && gatheringBase.targetTime < bestTargetTime)
					{
						gatheringTiles.at(triad) = gatheringBase.tile;
						bestTargetTime = gatheringBase.targetTime;
					}
				}

			}

			// the vehicles gathered

			std::vector<MarchChoice const *> gatheredChoices;
			robin_hood::unordered_flat_set<int> gatheredVehicleIds;
			robin_hood::unordered_flat_set<int> ferriedVehicleIds;
			double roadCommitment = 0.0;

			for (MarchVehicle const *marchVehicle : vehicles)
			{
				int vehicleId = marchVehicle->vehicleId;
				MAP const *vehicleTile = getVehicleMapTile(vehicleId);
				MAP const *gatheringTile = gatheringTiles.at(getVehicle(vehicleId)->triad());

				if (gatheringTile != nullptr && vehicleTile != gatheringTile && getMarchTime(vehicleId, vehicleTile, gatheringTile) < MAX_MARCH_TIME)
				{
					if (isBaseAt(vehicleTile) || getMarchTime(vehicleId, vehicleTile, marchCenter.tile) > getMarchTime(vehicleId, gatheringTile, marchCenter.tile))
						continue;

					roadCommitment = std::max(roadCommitment, marchVehicle->choice->commitment);

				}

				gatheredChoices.push_back(marchVehicle->choice);
				gatheredVehicleIds.insert(vehicleId);

				if (getVehicle(vehicleId)->triad() == TRIAD_LAND && (getVehicleTransportId(vehicleId) != -1 || aiData.getVehicleTileInfo(vehicleId).ocean) && !isBaseAt(vehicleTile))
				{
					ferriedVehicleIds.insert(vehicleId);
				}

			}

			double requiredCoverage = 1.0 - (1.0 - conf.ai_march_commitment) * roadCommitment;
			double coverage = 0.0;
			bool march = isMarchCovered(gatheredChoices, requiredCoverage, coverage);

			autoplay_journal_march(aiFactionId, getX(marchCenter.tile), getY(marchCenter.tile), false, static_cast<int>(vehicles.size()), static_cast<int>(gatheredChoices.size()), coverage, requiredCoverage, march);

			debug("\t%s march vehicles=%d gathered=%d coverage=%4.2f required=%4.2f\n", getLocationString(marchCenter.tile), static_cast<int>(vehicles.size()), static_cast<int>(gatheredChoices.size()), coverage, requiredCoverage);

			for (MarchVehicle const *marchVehicle : vehicles)
			{
				int vehicleId = marchVehicle->vehicleId;
				MAP const *vehicleTile = getVehicleMapTile(vehicleId);
				MAP const *gatheringTile = gatheringTiles.at(getVehicle(vehicleId)->triad());
				CombatOption const &option = *marchVehicle->choice->option;

				waitingTargetTiles.emplace(vehicleId, marchCenter.tile);

				// a vehicle on the water is carried on

				if ((march && gatheredVehicleIds.contains(vehicleId)) || ferriedVehicleIds.contains(vehicleId))
				{
					if (option.exact)
					{
						addMarchTask(*marchVehicle, Task(vehicleId, TT_HOLD, vehicleTile), TT_WAIT);
					}
					else
					{
						addMarchTask(*marchVehicle, Task(vehicleId, TT_MOVE, option.attackPosition), TT_MARCH);
					}
				}
				else
				{
					bool acrossSea = gatheringTile != nullptr && getVehicle(vehicleId)->triad() == TRIAD_LAND && gatheredVehicleIds.contains(vehicleId) && !isSameLandCluster(vehicleTile, gatheringTile);

					if (gatheringTile == nullptr || vehicleTile == gatheringTile || acrossSea)
					{
						addMarchTask(*marchVehicle, Task(vehicleId, TT_HOLD, vehicleTile), TT_GATHER);
					}
					else
					{
						addMarchTask(*marchVehicle, Task(vehicleId, TT_MOVE, gatheringTile), TT_GATHER);
					}
				}

			}

		}

		// the other attacks this turn: all are tasks, made at execution only if they pay against the defender they meet
		// they come after the planned attack of the vehicle and before an approach or a pod or repair task below them

		for (auto &[vehicleId, candidates] : vehicleCandidates)
		{
			auto strikeIterator = strikeAssignments.find(vehicleId);
			MAP const *strikeTargetTile = strikeIterator == strikeAssignments.end() ? nullptr : strikeIterator->second->option->attackedTarget->tile;

			for (Candidate const &candidate : candidates)
			{
				CombatOption const &option = *candidate.option;

				if (!option.exact)
					continue;

				if (option.attackedTarget->tile == strikeTargetTile)
					continue;

				// a waiting vehicle does not attack the target it waits for before the others come, a bombardment risks nothing

				auto waitingIterator = waitingTargetTiles.find(vehicleId);

				if (waitingIterator != waitingTargetTiles.end() && waitingIterator->second == option.attackedTarget->tile && !option.bombardment)
					continue;

				Task task(vehicleId, option.attackTaskType, option.attackPosition, option.attackedTarget->tile);
				task.killValue = option.killValue;
				task.ownValue = option.ownValue;
				task.effectCoefficient = option.effectCoefficient;

				// the retaliation the attack adds: the attacker ends at the attack position (a capturer in the captured base) instead of where it stands,
				// a destroying attack leaves its target out of the attackers next turn; a missile is gone and a bombardment destroys nothing

				if (!getVehicle(vehicleId)->is_missile())
				{
					bool capture = option.attackedTarget->getStack() == nullptr;
					MAP const *endTile = capture ? option.attackedTarget->tile : option.attackPosition;
					MAP const *destroyedTile = capture || option.bombardment ? nullptr : option.attackedTarget->tile;
					task.retaliationLoss = retaliationField.getLoss(vehicleId, endTile, destroyedTile) - retaliationField.getLoss(vehicleId, getVehicleMapTile(vehicleId));
				}

				addPoolTask(option, task, candidate.gain);

				debug("\t[%4d] attack task %s -> %s from %s exact gain=%5.2f\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(option.attackedTarget->tile), getLocationString(option.attackPosition), candidate.gain);

			}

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
		// the target remembered is that of the terminal task

		MAP const *target = nullptr;
		TaskType targetTaskType = TT_NONE;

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
					target = task.target;
					targetTaskType = task.targetTaskType;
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
				target = task.target;
				targetTaskType = task.targetTaskType;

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

		// a passenger without a goal gets off at the closest own base: it must not occupy the transport

		if (!hasTask(vehicleId) && getVehicleTransportId(vehicleId) != -1 && !isBaseAt(getVehicleMapTile(vehicleId)))
		{
			MAP *closestBaseTile = nullptr;
			double closestBaseTravelTime = INF;

			for (int baseId : aiData.baseIds)
			{
				MAP *baseTile = getBaseMapTile(baseId);

				if (!isVehicleDestinationReachable(vehicleId, baseTile))
					continue;

				double travelTime = getVehicleTravelTime(vehicleId, baseTile);

				if (travelTime < closestBaseTravelTime)
				{
					closestBaseTile = baseTile;
					closestBaseTravelTime = travelTime;
				}

			}

			if (closestBaseTile != nullptr && transitVehicle(Task(vehicleId, TT_MOVE, closestBaseTile)))
			{
				target = closestBaseTile;
				targetTaskType = TT_MOVE;
				debug("\t[%4d] %s gets off at %s\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getLocationString(closestBaseTile));
			}

		}

		// a defender keeps its location

		if (!defenderVehicleIds.contains(vehicleId))
		{
			aiData.vehicleTargets[Vehs[vehicleId].pad_0] = {target, targetTaskType};
		}

	}

	// the best task of every other vehicle is what it tries first
	// the journal shows it, the production demand below is estimated from it

	for (auto &[vehicleId, option] : poolTopOptions)
	{
		if (defenderVehicleIds.contains(vehicleId))
			continue;

		MAP const *destination =
			option->marchTile != nullptr ? option->marchTile :
			option->podRequest != nullptr ? option->podRequest->tile :
			option->repairTile != nullptr ? option->repairTile :
			option->attackedTarget->tile
		;

		autoplay_journal_assignment
		(
			option->marchTile != nullptr ? Task::getTaskTypeName(option->marchTaskType) : option->podRequest != nullptr ? "pod" : option->repairTile != nullptr ? "repair" : plannedVehicleIds.contains(vehicleId) ? "strike" : option->attackedTarget->getStack() == nullptr ? "capture" : "attack"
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

robin_hood::unordered_flat_map<int, MAP const *> getCombatVehicleTiles(int factionId)
{
	robin_hood::unordered_flat_map<int, MAP const *> vehicleTiles;

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);

		if (vehicle->faction_id != factionId || !isCombatVehicle(vehicleId) || isVehicleOnTransport(vehicleId))
			continue;

		vehicleTiles.emplace(vehicleId, getVehicleMapTile(vehicleId));

	}

	return vehicleTiles;

}

bool isRetaliationExposed(int factionId, MAP const *tile)
{
	// an own base, or a bunker on whatever land

	return map_has_item(tile, BIT_BASE_IN_TILE) ? tile->owner != factionId : !map_has_item(tile, BIT_BUNKER);
}

/*
Counts, per hostile vehicle, the exposed vehicles of the faction it can attack next turn from where they end this turn.
A vehicle counts once per hostile vehicle, whatever the ways it can be attacked.
*/
void RetaliationField::build(int _factionId, robin_hood::unordered_flat_map<int, MAP const *> const &endTiles, robin_hood::unordered_flat_set<MAP const *> const &_destroyedTiles)
{
	factionId = _factionId;
	destroyedTiles = _destroyedTiles;
	exposedVehicleCounts.clear();

	robin_hood::unordered_flat_set<int> attackerPad0s;

	for (auto const &[vehicleId, tile] : endTiles)
	{
		if (!isRetaliationExposed(factionId, tile))
			continue;

		attackerPad0s.clear();

		for (PotentialAttack const &potentialAttack : aiData.getTileInfo(tile).potentialAttacks)
		{
			attackerPad0s.insert(potentialAttack.vehiclePad0);
		}

		for (int pad0 : attackerPad0s)
		{
			exposedVehicleCounts[pad0]++;
		}

	}

}

/*
The chance that the vehicle is destroyed next turn on the tile by the hostile vehicles that can attack it there.
Every hostile vehicle counts, wherever it stands, except the ones on the destroyed tiles: its reach ignores the obstacles.
Its attack falls on the vehicle with the share: one over the exposed vehicles it can attack.
- A bombardment (an artillery attack on a vehicle that is not artillery) is made whenever it falls on the vehicle.
  Its damage relative to the full health is the combat effect, the morale of both sides applied; the bombardments add up to the damage limit of the tile.
  Where the limit reaches zero health (sea, air) the damage destroys the vehicle in proportion to its health.
- A melee attack or an artillery duel is made with the chance to win and wins with it: share * p * p destroys the vehicle.
  The hasty attacker is weakened in proportion. The vehicle defends with the health the bombardments leave.
The damage of a lost fight is not counted: a damaged vehicle that survives is expected to retreat and repair.
*/
double RetaliationField::getLossProbability(int vehicleId, MAP const *tile, MAP const *destroyedTile) const
{
	if (tile == nullptr)
		return 0.0;

	VEH &vehicle = Vehs[vehicleId];
	bool artillery = can_arty(vehicle.unit_id, true);
	double health = getVehicleRelativeHealth(vehicleId);

	if (health <= 0.0)
		return 1.0;

	struct DirectAttack
	{
		// the combat effect against the vehicle at full health
		double effect;
		double share;
	};

	std::vector<DirectAttack> directAttacks;
	double bombardmentDamage = 0.0;

	for (PotentialAttack const &potentialAttack : aiData.getTileInfo(tile).potentialAttacks)
	{
		int enemyVehicleId = getVehicleIdByPad0(potentialAttack.vehiclePad0);

		if (enemyVehicleId < 0)
			continue;

		MAP *enemyTile = getVehicleMapTile(enemyVehicleId);

		if (enemyTile == destroyedTile || destroyedTiles.contains(enemyTile))
			continue;

		VEH &enemyVehicle = Vehs[enemyVehicleId];

		if (!countGarrisons && enemyTile->is_base_or_bunker() && enemyTile->owner == enemyVehicle.faction_id)
			continue;

		if (!countBombardments && potentialAttack.engagementMode == EM_ARTILLERY && !artillery)
			continue;

		auto countIterator = exposedVehicleCounts.find(potentialAttack.vehiclePad0);
		double share = 1.0 / static_cast<double>(countIterator == exposedVehicleCounts.end() ? 1 : std::max(1, countIterator->second));

		double unitEffect = aiData.combatEffectTable.getUnitCombatEffect(enemyVehicle.faction_id, enemyVehicle.unit_id, vehicle.faction_id, vehicle.unit_id, potentialAttack.engagementMode, enemyTile, tile);

		if (potentialAttack.engagementMode == EM_ARTILLERY && !artillery)
		{
			bombardmentDamage += share * unitEffect * getVehicleBombardmentStrenghtMultiplier(enemyVehicleId) / getVehicleBombardmentStrenghtMultiplier(vehicleId);
		}
		else
		{
			double effect = unitEffect * getVehicleStrenghtMultiplier(enemyVehicleId) * potentialAttack.hastyCoefficient / getVehicleMoraleMultiplier(vehicleId);
			directAttacks.push_back({effect, share});
		}

	}

	// the bombardments: the damage up to the limit of the tile, destroying where the limit reaches zero health

	double bombardmentLimit = getVehicleRemainingBombardmentDamage(vehicleId, tile);
	double bombardmentDestruction = bombardmentLimit >= health - 1e-9 ? std::min(1.0, bombardmentDamage / health) : 0.0;
	double remainingHealth = health - std::min(bombardmentDamage, bombardmentLimit);

	if (bombardmentDestruction >= 1.0 || remainingHealth <= 0.0)
		return 1.0;

	// the melee attacks and the artillery duels against the health left

	double survivalProbability = 1.0 - bombardmentDestruction;

	for (DirectAttack const &directAttack : directAttacks)
	{
		double winningProbability = getWinningProbability(directAttack.effect / remainingHealth);
		survivalProbability *= 1.0 - directAttack.share * winningProbability * winningProbability;
	}

	return 1.0 - survivalProbability;

}

double RetaliationField::getLoss(int vehicleId, MAP const *tile, MAP const *destroyedTile) const
{
	if (tile == nullptr || !isRetaliationExposed(factionId, tile))
		return 0.0;

	return getVehicleDestructionGain(vehicleId) * getLossProbability(vehicleId, tile, destroyedTile);

}

double RetaliationField::getTotalLoss(robin_hood::unordered_flat_map<int, MAP const *> const &endTiles) const
{
	double totalLoss = 0.0;

	for (auto const &[vehicleId, tile] : endTiles)
	{
		totalLoss += getLoss(vehicleId, tile);
	}

	return totalLoss;

}

