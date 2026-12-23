#include "wtp_aiProductionDemand.h"

#include "wtp_autoplay.h"

/*
Estimates the demand the combat vehicles leave to the production: the attack targets and the pods nobody is going to take.
The pools of the vehicles are not exclusive, so there is no fact about who attacks what: the demand is an estimate.
Every vehicle that does not defend takes its best option, the best vehicle first:
a pod is taken by one vehicle, an attack is taken while its target needs damage and counts its expected damage in (as in the assignment).
A target that still needs damage is left to the production with the part of its value that is not covered.
It is an estimate only: it neither limits nor orders the tasks of the vehicles.
The result is in aiData.production: the attack requests and the pod requests left.
*/
void estimateProductionDemand(std::vector<CombatOption> const &options, robin_hood::unordered_flat_set<int> const &defenderVehicleIds)
{
	std::vector<PodRequest> &podRequests = aiData.production.podRequests;
	aiData.production.attackRequests.clear();

	robin_hood::unordered_flat_map<MAP const *, TargetDamage> targetDamages;

	for (AttackTarget const &attackTarget : aiData.attackTargets)
	{
		targetDamages.emplace(attackTarget.tile, TargetDamage(attackTarget));
	}

	robin_hood::unordered_flat_set<PodRequest const *> assignedPodRequests;
	robin_hood::unordered_flat_set<int> estimatedVehicleIds = defenderVehicleIds;

	// a pod and a repair are valued as the assignment valued them, an attack without the stickiness bonus and only while its target needs damage

	auto getEstimateGain = [&](CombatOption const &option)
	{
		if (option.attackedTarget == nullptr)
			return option.gain;

		if (!targetDamages.at(option.attackedTarget->tile).isNeeded(option))
			return 0.0;

		return (option.attackValue - option.attackLoss) * option.travelTimeCoefficient;

	};

	while (true)
	{
		CombatOption const *bestOption = nullptr;
		double bestGain = 0.0;

		for (CombatOption const &option : options)
		{
			if (option.defendData != nullptr || estimatedVehicleIds.contains(option.vehicleId))
				continue;

			if (option.podRequest != nullptr && assignedPodRequests.contains(option.podRequest))
				continue;

			double gain = getEstimateGain(option);

			if (gain > bestGain)
			{
				bestOption = &option;
				bestGain = gain;
			}

		}

		if (bestOption == nullptr)
			break;

		estimatedVehicleIds.insert(bestOption->vehicleId);

		if (bestOption->podRequest != nullptr)
		{
			assignedPodRequests.insert(bestOption->podRequest);
		}
		else if (bestOption->attackedTarget != nullptr)
		{
			targetDamages.at(bestOption->attackedTarget->tile).take(*bestOption);
		}

	}

	// keep the attack targets that still need damage for the production: the part of the value the vehicles do not cover

	for (AttackTarget const &attackTarget : aiData.attackTargets)
	{
		double requiredDamage = attackTarget.getRequiredDamage();
		double remainingDamage = targetDamages.at(attackTarget.tile).remaining;

		if (requiredDamage <= 0.0 || remainingDamage <= 0.0)
			continue;

		aiData.production.attackRequests.push_back({attackTarget, attackTarget.getCombatValue() * remainingDamage / requiredDamage});

	}

	// keep the pod requests without a vehicle for the production
	// the options point into the pod requests: they are not used after this

	std::vector<PodRequest> unassignedPodRequests;

	for (PodRequest const &podRequest : podRequests)
	{
		if (!assignedPodRequests.contains(&podRequest))
		{
			unassignedPodRequests.push_back(podRequest);
		}
	}

	podRequests = unassignedPodRequests;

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

		for (AttackRequest const &attackRequest : aiData.production.attackRequests)
		{
			autoplay_journal_unfulfilled(aiFactionId, attackRequest.target.getStack() == nullptr ? "capture" : "attack", getX(attackRequest.target.tile), getY(attackRequest.target.tile), attackRequest.gain);
		}

		for (PodRequest const &podRequest : podRequests)
		{
			autoplay_journal_unfulfilled(aiFactionId, "pod", getX(podRequest.tile), getY(podRequest.tile), podRequest.gain);
		}

	}

}
