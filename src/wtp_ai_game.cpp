
#include "wtp_ai_game.h"

#include <cmath>
#include <cstring>
#include <float.h>
#include <numeric>

#include "wtp_mod.h"
#include "wtp_terranx.h"
#include "wtp_aiRoute.h"
#include "wtp_base.h"
#include "map.h"
#include "path.h"

/**
AI related common functions.
*/

// global variables

Data aiData;
int aiFactionId = -1;
MFaction *aiMFaction;
Faction *aiFaction;
FactionInfo *aiFactionInfo;

// CombatStrength

void CombatStrength::accumulate(CombatStrength &combatStrength, double multiplier)
{
	for (COMBAT_TYPE attackerCOMBAT_TYPE : {CT_PSI, CT_CON})
	{
		for (COMBAT_TYPE defenderCOMBAT_TYPE : {CT_PSI, CT_CON})
		{
			this->values.at(attackerCOMBAT_TYPE).at(defenderCOMBAT_TYPE) += multiplier * combatStrength.values.at(attackerCOMBAT_TYPE).at(defenderCOMBAT_TYPE);
		}
		
	}
	
}

double CombatStrength::getAttackEffect(int vehicleId)
{
	COMBAT_TYPE defenderCombatType = getArmorType(vehicleId);
	
	double effect = 0.0;
	
	switch (defenderCombatType)
	{
	case CT_PSI:
		
		{
			double psiDefenseStrength = getVehiclePsiDefenseStrength(vehicleId);
			
			effect =
				+ this->values.at(CT_PSI).at(CT_PSI) / psiDefenseStrength
				+ this->values.at(CT_CON).at(CT_PSI) / psiDefenseStrength
			;
			
		}
		
		break;
		
	case CT_CON:
		
		{
			double psiDefenseStrength = getVehiclePsiDefenseStrength(vehicleId);
			double conDefenseStrength = getVehicleConDefenseStrength(vehicleId);
			
			effect =
				+ this->values.at(CT_PSI).at(CT_CON) / psiDefenseStrength
				+ this->values.at(CT_CON).at(CT_CON) / conDefenseStrength
			;
			
		}
		
		break;
		
	default:
		
		break;
		
	}
	
	return effect;
	
}

// TileTransit

TileTransit::TileTransit(int _angle, TileInfo *_tileInfo)
: angle(_angle), tileInfo(_tileInfo)
{}

// TileInfo

double TileInfo::getOffenseMultiplier(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId)
{
	double offenseMultiplier = this->sensorOffenseMultipliers.at(attackerFactionId);
	if (this->fungus && (isNativeUnit(attackerUnitId) || has_project(FAC_XENOEMPATHY_DOME, attackerFactionId)) && !(isNativeUnit(defenderUnitId) || has_project(FAC_XENOEMPATHY_DOME, defenderFactionId)))
	{
		offenseMultiplier *= 1.5;
	}
	return offenseMultiplier;
}

double TileInfo::getDefenseMultiplier(int /*attackerFactionId*/, int attackerUnitId, int defenderFactionId, int defenderUnitId, bool atTile)
{
	double defenseMultiplier = this->sensorDefenseMultipliers.at(defenderFactionId);
	if (atTile)
	{
		int attackTriad = getAttackTriad(attackerUnitId, defenderUnitId);
		defenseMultiplier *= this->terrainDefenseMultipliers.at(attackTriad);
	}
	return defenseMultiplier;
}

// BasePoliceData

double BasePoliceData::getUnitPoliceGain(int unitId, int factionId) const
{
	return this->policeTypeGains.at(isPolice2xUnit(unitId, factionId));
}
double BasePoliceData::getVehiclePoliceGain(int vehicleId) const
{
	return this->policeTypeGains.at(isPolice2xVehicle(vehicleId));
}

void BasePoliceData::addVehicle(int vehicleId)
{
	// do not add vehicle if police is not allowed

	if (this->allowedPolice <= 0)
		return;

	// police type index

	int policeTypeIndex = isPolice2xVehicle(vehicleId) ? 1 : 0;

	// add unit police power to the pool

	this->providedPowers.push_back(this->policeTypePowers.at(policeTypeIndex));

	// sort provided powers descending

	std::sort(this->providedPowers.begin(), this->providedPowers.end(), [](int a, int b) { return a > b; });

	// truncate to allowed police

	if (static_cast<int>(this->providedPowers.size()) > this->allowedPolice)
	{
		this->providedPowers.resize(this->allowedPolice);
	}

}

bool BasePoliceData::isSufficientForType(int policeTypeIndex) const
{
	// sufficient if police is not allowed

	if (this->allowedPolice <= 0)
		return true;

	// sufficient if enough power

	int totalProvidedPower = std::accumulate(this->policeTypePowers.begin(), this->policeTypePowers.end(), 0);
	if (totalProvidedPower >= this->requiredPower)
		return true;

	// insufficient if not enough police

	if (static_cast<int>(this->providedPowers.size()) < this->allowedPolice)
		return false;

	// sufficient if this unit cannot add more power

	int unitPolicePower = this->policeTypePowers.at(policeTypeIndex);
	for (int providedPower : this->providedPowers)
	{
		if (unitPolicePower > providedPower)
			return false;
	}

	return true;

}
bool BasePoliceData::isSufficientForVehicle(int vehicleId) const
{
	return this->isSufficientForType(isPolice2xVehicle(vehicleId));
}

// Data

void Data::clear()
{
	// clear lists used in other functions

	production.clear();
	transportControl.clear();
	tasks.clear();
	taskedVehiclePad0s.clear();
	vehicleTargets.clear();

}

// access global data arrays

TileInfo &Data::getTileInfo(int tileIndex)
{
	assert(tileIndex >= 0 && tileIndex < *MapAreaTiles);
	return this->tileInfos.at(tileIndex);
}

TileInfo &Data::getTileInfo(MAP const* tile)
{
	assert(isOnMap(tile));
	return this->tileInfos.at(tile - *MapTiles);
}

TileInfo &Data::getBaseTileInfo(int baseId)
{
	assert(baseId >= 0 && baseId < *BaseCount);
	return this->tileInfos.at(getBaseMapTileIndex(baseId));
}

TileInfo &Data::getVehicleTileInfo(int vehicleId)
{
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	return this->tileInfos.at(getVehicleMapTileIndex(vehicleId));
}

bool Data::isSea(MAP const* tile)
{
	assert(isOnMap(tile));
	return this->tileInfos.at(tile - *MapTiles).ocean;
}

bool Data::isLand(MAP const* tile)
{
	assert(isOnMap(tile));
	return !this->tileInfos.at(tile - *MapTiles).ocean;
}

bool Data::isSeaUnitAllowed(MAP const* tile, int factionId)
{
	assert(isOnMap(tile));
	
	TileInfo &tileInfo = this->tileInfos.at(tile - *MapTiles);
	
	return tileInfo.ocean || (tileInfo.base && isFriendly(factionId, tile->owner));
	
}

bool Data::isLandUnitAllowed(MAP const* tile)
{
	assert(isOnMap(tile));
	
	TileInfo &tileInfo = this->tileInfos.at(tile - *MapTiles);
	
	return !tileInfo.ocean;
	
}

BaseInfo &Data::getBaseInfo(int baseId)
{
	assert(baseId >= 0 && baseId < *BaseCount);
	return this->baseInfos.at(baseId);
}

BunkerInfo &Data::getBunkerInfo(MAP const* tile)
{
	assert(isOnMap(tile));
	robin_hood::unordered_flat_map<MAP const*, BunkerInfo>::iterator bunkerInfoIterator = this->bunkerInfos.find(tile);
	if (bunkerInfoIterator == this->bunkerInfos.end())
	{
		debug("ERROR: No bunker at tile = %s\n", getLocationString(tile)); flushlog();
		exit(1);
	}
	return bunkerInfoIterator->second;
}

// CombatEffectTable

/*
Efficiency: enemy power destroyed per unit of own power lost.
Zero means the combattant cannot destroy anything: the engagement is impossible.
Otherwise the value is within EFFICIENCY_MIN (useless) and EFFICIENCY_MAX (indestructible).
*/
double getEfficiency(double enemyPowerDestroyed, double ownPowerLost)
{
	if (enemyPowerDestroyed <= EFFICIENCY_EPSILON)
		return 0.0;

	if (ownPowerLost <= EFFICIENCY_EPSILON)
		return EFFICIENCY_MAX;

	return std::clamp(enemyPowerDestroyed / ownPowerLost, EFFICIENCY_MIN, EFFICIENCY_MAX);

}

// statistics of how much the initial morale neutral combat effect differs from the one battle_compute gives
// [native involved: 0 none, 1 attacker, 2 defender][engagement mode]
namespace
{

struct MoraleShiftStatistics
{
	long long count = 0;
	double logSum = 0.0;
	double minShift = DBL_MAX;
	double maxShift = 0.0;
};

bool collectMoraleShift = false;
MoraleShiftStatistics moraleShiftStatistics[3][2];

}

/*
Computes combat effect using battle_compute.
The effect is neutral to the initial morale: battle_compute multiplies the strength of each side by its morale factor, the factors of the initial morale of the vehicles are removed here.
The initial morale is applied per vehicle.
The early alien weakness is included here: the engine applies it in the battle itself, not in battle_compute. It does not apply it to the bombardment.
Creates fake vehicles using units and optionally battle tile.
*/
double CombatEffectTable::computeUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile)
{
	UNIT &attackerUnit = Units[attackerUnitId];
	UNIT &defenderUnit = Units[defenderUnitId];
	
	CombatMode combatMode = getCombatMode(engagementMode, defenderUnitId);
	
	// fake vehicles
	
	int attackerVehicleId = conf.max_veh_num + 0;
	int defenderVehicleId = conf.max_veh_num + 1;
	createFakeVehicle(attackerVehicleId, attackerFactionId, attackerUnitId);
	createFakeVehicle(defenderVehicleId, defenderFactionId, defenderUnitId);
	
	// set battle tile if provided
	
	if (attackerTile != nullptr)
	{
		VEH &attackerVehicle = Vehs[attackerVehicleId];
		attackerVehicle.x = getX(attackerTile);
		attackerVehicle.y = getY(attackerTile);
	}
	if (defenderTile != nullptr)
	{
		VEH &defenderVehicle = Vehs[defenderVehicleId];
		defenderVehicle.x = getX(defenderTile);
		defenderVehicle.y = getY(defenderTile);
	}
	
	// build combat type
	
	int combat_type = 0;
	if (engagementMode == EM_ARTILLERY)
	{
		combat_type |= CT_CAN_ARTY;
	}
	if (combatMode == CM_ARTILLERY_DUEL)
	{
		combat_type |= CT_WEAPON_ONLY;
	}
	if (attackerUnit.is_air_not_missile() && defenderUnit.is_interceptor())
	{
        combat_type |= (CT_INTERCEPT|CT_AIR_DEFENSE|CT_WEAPON_ONLY);
	}
	
	// battle compute
	
	int attackerStrength;
	int defenderStrength;
	wtp_mod_battle_compute(attackerVehicleId, defenderVehicleId, &attackerStrength, &defenderStrength, combat_type);

	// remove the initial morale of the vehicles
	// morale changes made by the battle conditions (Soporific Gas) stay in the effect

	double attackerMoraleMultiplier = getMoraleMultiplier(getVehicleMorale(attackerVehicleId));
	double defenderMoraleMultiplier = getMoraleMultiplier(getVehicleMorale(defenderVehicleId));
	double attackerStrengthNeutral = static_cast<double>(attackerStrength) / attackerMoraleMultiplier;
	double defenderStrengthNeutral = static_cast<double>(defenderStrength) / defenderMoraleMultiplier;

	if (collectMoraleShift)
	{
		MoraleShiftStatistics &statistics = moraleShiftStatistics[attackerFactionId == 0 ? 1 : defenderFactionId == 0 ? 2 : 0][engagementMode];
		double shift = defenderMoraleMultiplier / attackerMoraleMultiplier;
		statistics.count++;
		statistics.logSum += std::log(shift);
		statistics.minShift = std::min(statistics.minShift, shift);
		statistics.maxShift = std::max(statistics.maxShift, shift);
	}
	
	// compute combat effect
	
	double combatEffect;
	if (combatMode == CM_BOMBARDMENT)
	{
		// convert bombardment damage to strength
		
		double off_value = std::max(1.0, attackerStrengthNeutral * Rules->artillery_dmg_numerator);
		double def_value = std::max(1.0, defenderStrengthNeutral * Rules->artillery_dmg_denominator);
		double damage_value = off_value / def_value;
		int maxHitPointCount = 10 * (conf.ignore_reactor_power ? 1 : defenderUnit.reactor_id);
		combatEffect = damage_value / static_cast<double>(maxHitPointCount);
		
	}
	else
	{
		// early alien weakness

		if (attackerFactionId == 0)
		{
			attackerStrengthNeutral *= getAlienTurnOffenseModifier();
		}
		if (defenderFactionId == 0)
		{
			defenderStrengthNeutral *= getAlienTurnDefenseModifier();
		}

		// mutual fight combat effect: the attacker efficiency
		combatEffect = getEfficiency(attackerStrengthNeutral, defenderStrengthNeutral);
	}
	
	// combattant without a tile inherits sensor bonus from the other combattant tile
	// this is not handled by battle_compute
	
	if (attackerTile == nullptr && defenderTile != nullptr)
	{
		combatEffect *= getSensorOffenseMultiplier(attackerFactionId, defenderTile);
	}
	if (defenderTile == nullptr && attackerTile != nullptr)
	{
		combatEffect /= getSensorDefenseMultiplier(defenderFactionId, attackerTile);
	}
	
	return combatEffect;
	
}

void CombatEffectTable::clear()
{
	if (conf.ai_combatEffectVerification && lookupCount > 0)
	{
		FILE *file = fopen("combat_effect_verify.log", "a");
		if (file != nullptr)
		{
			fprintf(file, "SUMMARY turn=%d faction=%d lookups=%lld computed=%lld tileKeyedComputed=%lld verified=%lld mismatches=%lld\n", *CurrentTurn, aiFactionId, lookupCount, computeCount, tileKeyedComputeCount, verifyCount, mismatchCount);

			for (int category = 0; category < 3; category++)
			{
				for (int mode = 0; mode < 2; mode++)
				{
					MoraleShiftStatistics const &statistics = moraleShiftStatistics[category][mode];

					if (statistics.count > 0)
					{
						fprintf(file, "MORALE_SHIFT native=%d mode=%d count=%lld geomean=%.4f min=%.4f max=%.4f\n", category, mode, statistics.count, std::exp(statistics.logSum / static_cast<double>(statistics.count)), statistics.minShift, statistics.maxShift);
					}

				}

			}

			fclose(file);
		}
	}

	for (auto &categoryStatistics : moraleShiftStatistics)
	{
		for (MoraleShiftStatistics &statistics : categoryStatistics)
		{
			statistics = MoraleShiftStatistics();
		}

	}

	combatEffects.clear();
	tileFactionProperties.clear();
	tileKeyedEffects.clear();
	lookupCount = 0;
	computeCount = 0;
	tileKeyedComputeCount = 0;
	verifyCount = 0;
	mismatchCount = 0;

}

// combat effect signatures
// A tile is represented by the properties battle_compute and its surroundings read from it.
// Properties of rules that are switched off do not influence combat and are not included.

namespace
{

bool isAltitudeCombatRelevant()
{
	return Rules->combat_bonus_atk_higher_elevation != 0 || Rules->combat_penalty_atk_lower_elevation != 0 || Rules->combat_artillery_bonus_altitude != 0;
}

bool isRoadCombatRelevant()
{
	return Rules->combat_bonus_atk_road != 0;
}

struct TileSignatureBuilder
{
	long long signature = 1;

	void add(long long value, int bits)
	{
		signature = (signature << bits) | (value & ((1LL << bits) - 1));
	}

};

}

/*
Collects faction dependent tile properties in the way battle_compute reads them.
*/
TileFactionCombatProperties CombatEffectTable::getTileFactionProperties(MAP const *tile, int factionId)
{
	int tileIndex = tile - *MapTiles;
	int key = tileIndex * MaxPlayerNum + factionId;

	if (auto iterator = tileFactionProperties.find(key); iterator != tileFactionProperties.end())
		return iterator->second;

	int x = getX(tile);
	int y = getY(tile);

	TileFactionCombatProperties properties;

	// defender sensor bonus

	if (factionId != 0)
	{
		for (MapTile const &rangeTile : iterate_tiles(x, y, 0, 25))
		{
			int value = is_sensor(rangeTile.x, rangeTile.y);

			if (value <= 0)
				continue;

			bool found = false;

			if (!conf.sensor_defense_ocean && is_ocean(rangeTile.sq))
			{
				int nearBaseId = base_find(rangeTile.x, rangeTile.y);
				found = (nearBaseId >= 0 && Bases[nearBaseId].faction_id == factionId);
			}
			else
			{
				found = (rangeTile.sq->owner < 0 || rangeTile.sq->owner == factionId);
			}

			if (found)
			{
				properties.sensorDefenseState |= 1;

				if (value > 1)
				{
					properties.sensorDefenseState |= 2;
					break;
				}

			}

		}

	}

	// sensor offense

	properties.withinFriendlySensorRange = isWithinFriendlySensorRange(factionId, const_cast<MAP *>(tile));

	// defense facilities extend their effect 2 tiles outside of the base

	for (int triad = 0; triad < 3; triad++)
	{
		properties.fieldFacilities.at(triad) = isFriendlyBaseInRangeHasFacility(factionId, x, y, 2, TRIAD_DEFENSIVE_FACILITIES[triad]);
	}
	properties.fieldFacilities.at(3) = isFriendlyBaseInRangeHasFacility(factionId, x, y, 2, FAC_TACHYON_FIELD);

	// flechette defense

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE &base = Bases[baseId];

		if (base.faction_id != factionId)
			continue;

		if (map_range(x, y, base.x, base.y) > FlechetteDefenseRange)
			continue;

		if (!has_fac_built(FAC_FLECHETTE_DEFENSE_SYS, baseId))
			continue;

		properties.flechetteCount++;

	}

	// AAA extended range

	if (conf.aaa_range >= 0)
	{
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH &vehicle = Vehs[vehicleId];

			if (vehicle.faction_id != factionId)
				continue;

			if (!isVehicleHasAbility(vehicleId, ABL_AAA))
				continue;

			if (map_range(x, y, vehicle.x, vehicle.y) > conf.aaa_range)
				continue;

			properties.aaaInRange = true;
			break;

		}

	}

	tileFactionProperties.emplace(key, properties);

	return properties;

}

long long CombatEffectTable::getAttackerTileSignature(MAP const *tile, int attackerFactionId, int defenderFactionId)
{
	// no tile

	if (tile == nullptr)
		return 0;

	MAP *tilePtr = const_cast<MAP *>(tile);
	TileInfo &tileInfo = aiData.getTileInfo(tile);

	TileSignatureBuilder builder;

	// base: its own facilities and morale

	builder.add(base_at(getX(tile), getY(tile)) + 1, 10);
	builder.add(is_ocean(tilePtr), 1);

	// sensor offense

	builder.add(getTileFactionProperties(tile, attackerFactionId).withinFriendlySensorRange, 1);

	// the defender without a tile inherits sensor defense bonus from this tile

	builder.add(tileInfo.sensorCoverages.at(defenderFactionId), 1);

	// optional rules

	if (isAltitudeCombatRelevant())
	{
		builder.add(std::clamp(tilePtr->alt_level(), 0, 15), 4);
	}
	if (isRoadCombatRelevant())
	{
		builder.add(map_has_item(tilePtr, BIT_BASE_IN_TILE | BIT_ROAD | BIT_MAGTUBE) ? 1 : 0, 1);
	}

	return builder.signature;

}

long long CombatEffectTable::getDefenderTileSignature(MAP const *tile, int attackerFactionId, int attackerUnitId, int defenderFactionId, EngagementMode engagementMode)
{
	// no tile

	if (tile == nullptr)
		return 0;

	MAP *tilePtr = const_cast<MAP *>(tile);
	TileInfo &tileInfo = aiData.getTileInfo(tile);
	UNIT &attackerUnit = Units[attackerUnitId];
	int attackerTriad = attackerUnit.triad();

	int baseId = base_at(getX(tile), getY(tile));
	bool base = (baseId >= 0);
	bool bunker = tilePtr->is_bunker();

	TileSignatureBuilder builder;

	// base: each base is its own tile

	builder.add(baseId + 1, 10);
	builder.add(bunker, 1);
	builder.add(is_ocean(tilePtr), 1);

	// terrain
	// bunker may nullify terrain, artillery does not get terrain bonus outside of base

	bool terrainIgnored = !base && ((bunker && conf.bunker_ignores_terrain) || engagementMode == EM_ARTILLERY);

	builder.add(terrainIgnored ? 0 : tilePtr->is_rocky(), 1);
	builder.add(terrainIgnored ? 0 : map_has_item(tilePtr, BIT_FOREST), 1);
	builder.add(terrainIgnored ? 0 : tilePtr->is_fungus(), 1);

	// sensors

	TileFactionCombatProperties defenderProperties = getTileFactionProperties(tile, defenderFactionId);
	TileFactionCombatProperties attackerProperties = getTileFactionProperties(tile, attackerFactionId);

	builder.add(defenderProperties.sensorDefenseState, 2);
	builder.add(defenderProperties.withinFriendlySensorRange, 1);
	builder.add(attackerProperties.withinFriendlySensorRange, 1);

	// the attacker without a tile inherits sensor offense bonus from this tile

	builder.add(tileInfo.sensorCoverages.at(attackerFactionId), 1);

	// defense facilities extend their effect 2 tiles outside of the base

	builder.add(defenderProperties.fieldFacilities.at(attackerTriad), 1);
	builder.add(defenderProperties.fieldFacilities.at(3), 1);

	// flechette defense works against missiles

	builder.add(attackerUnit.is_missile() ? std::min(defenderProperties.flechetteCount, 15) : 0, 4);

	// AAA extended range works against air attackers

	builder.add((conf.aaa_range >= 0 && attackerTriad == TRIAD_AIR) ? defenderProperties.aaaInRange : false, 1);

	// optional rules

	if (isAltitudeCombatRelevant())
	{
		builder.add(std::clamp(tilePtr->alt_level(), 0, 15), 4);
	}
	if (isRoadCombatRelevant())
	{
		builder.add(map_has_item(tilePtr, BIT_ROAD | BIT_MAGTUBE) ? 1 : 0, 1);
	}

	return builder.signature;

}

double CombatEffectTable::getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile)
{
	trace("CombatEffectTable::getCombatModeEffect( attackerFactionId=%d attackerUnitId=%d defenderFactionId=%d defenderUnitId=%d engagementMode=%d attackerTile=%s defenderTile=%s )\n", attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, getLocationString(attackerTile), getLocationString(defenderTile));
	
	lookupCount++;

	long long attackerTileSignature = getAttackerTileSignature(attackerTile, attackerFactionId, defenderFactionId);
	long long defenderTileSignature = getDefenderTileSignature(defenderTile, attackerFactionId, attackerUnitId, defenderFactionId, engagementMode);

	// count battle computations the tile keyed cache would need

	if (conf.ai_combatEffectVerification)
	{
		if (!tileKeyedEffects.contains(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTile, defenderTile))
		{
			tileKeyedEffects.emplace(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTile, defenderTile, 0);
			tileKeyedComputeCount++;
		}

	}

	if (!combatEffects.contains(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTileSignature, defenderTileSignature))
	{
		collectMoraleShift = (conf.ai_combatEffectVerification != 0);
		double combatEffect = computeUnitCombatEffect(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTile, defenderTile);
		collectMoraleShift = false;
		combatEffects.emplace(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTileSignature, defenderTileSignature, combatEffect);
		computeCount++;
		return combatEffect;
	}

	double combatEffect = combatEffects.at(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTileSignature, defenderTileSignature);

	// verify the cached value against the direct computation for these exact tiles

	if (conf.ai_combatEffectVerification)
	{
		verifyCount++;

		double directCombatEffect = computeUnitCombatEffect(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode, attackerTile, defenderTile);

		if (std::fabs(directCombatEffect - combatEffect) > 1e-9 * std::max(1.0, std::fabs(directCombatEffect)))
		{
			mismatchCount++;

			static int loggedMismatchCount = 0;
			if (loggedMismatchCount < 500)
			{
				loggedMismatchCount++;

				FILE *file = fopen("combat_effect_verify.log", "a");
				if (file != nullptr)
				{
					fprintf
					(
						file,
						"MISMATCH turn=%d faction=%d mode=%d attacker=%d/%s tile=(%d,%d) defender=%d/%s tile=(%d,%d) signatures=%lld/%lld cached=%.9f direct=%.9f\n",
						*CurrentTurn, aiFactionId, engagementMode,
						attackerFactionId, Units[attackerUnitId].name, attackerTile == nullptr ? -1 : getX(attackerTile), attackerTile == nullptr ? -1 : getY(attackerTile),
						defenderFactionId, Units[defenderUnitId].name, defenderTile == nullptr ? -1 : getX(defenderTile), defenderTile == nullptr ? -1 : getY(defenderTile),
						attackerTileSignature, defenderTileSignature, combatEffect, directCombatEffect
					);
					fclose(file);
				}

			}

		}

	}

	return combatEffect;

}

double CombatEffectTable::getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode)
{
	return getUnitCombatEffect(attackerFactionId, attackerUnitId, defenderFactionId, defenderUnitId, engagementMode,
							   nullptr, nullptr);
}

double CombatEffectTable::getVehicleCombatEffect(int attackerVehicleId, int defenderVehicleId, EngagementMode engagementMode, MAP const *attackerTile, MAP const *defenderTile)
{
	assert(isValidVehicleId(attackerVehicleId));
	assert(isValidVehicleId(defenderVehicleId));
	
	VEH &attackerVehicle = Vehs[attackerVehicleId];
	VEH &defenderVehicle = Vehs[defenderVehicleId];
	
	double unitCombatEffect = getUnitCombatEffect(attackerVehicle.faction_id, attackerVehicle.unit_id,
												  defenderVehicle.faction_id, defenderVehicle.unit_id, engagementMode,
												  const_cast<MAP *>(attackerTile), const_cast<MAP *>(defenderTile));
	
	return
		unitCombatEffect
		* getVehicleMoraleMultiplier(attackerVehicleId)
		/ getVehicleMoraleMultiplier(defenderVehicleId)
	;
	
}

double CombatEffectTable::getVehicleCombatEffect(int attackerVehicleId, int defenderVehicleId, EngagementMode engagementMode)
{
	return getVehicleCombatEffect(attackerVehicleId, defenderVehicleId, engagementMode, getVehicleMapTile(attackerVehicleId), getVehicleMapTile(defenderVehicleId));
}

Combattant::Combattant(int factionId, int unitId, double weight, bool airbase) : remainingHealth(0)
{
	assert(isValidFactionId(factionId));
	assert(isValidUnitId(unitId));
	assert(weight > 0.0);

	UNIT &unit = Units[unitId];

	this->factionId = factionId;
	this->unitId = unitId;
	this->key = FactionUnit::encodeKey(factionId, unitId);
	this->weight = weight;

	this->artillery = isArtilleryUnit(unitId);
	this->melee = isMeleeUnit(unitId);
	this->aircraftInFlight = !airbase && unit.is_air();
	this->needlejetInFlight = !airbase && unit.is_needlejet();
	this->canAttackNeedlejetInFlight = isUnitCanAttackNeedlejetInFlight(unitId);
	this->canBombardAircraftInFlight = isUnitCanBombardAircraftInFlight(unitId);

	this->pad0 = -1;
	this->strengthCoefficient = 1.0;
	this->health = 1.0;
}

Combattant::Combattant(int vehicleId, double weight, bool airbase)
: Combattant(Vehs[vehicleId].faction_id, Vehs[vehicleId].unit_id, weight, airbase)
{
	assert(isValidVehicleId(vehicleId));
	
	VEH &vehicle = Vehs[vehicleId];
	
	this->pad0 = vehicle.pad_0;
	this->strengthCoefficient = getVehicleMoraleMultiplier(vehicleId);
	this->health = getVehicleRelativeHealth(vehicleId);
	
}

void Combattant::initialize(robin_hood::unordered_flat_map<int, double>  &damageCoefficients)
{
	robin_hood::unordered_flat_map<int, double>::const_iterator damageCoefficientIterator = damageCoefficients.find(pad0);
	double damageCoefficient = damageCoefficientIterator == damageCoefficients.end() ? 0.0 : damageCoefficientIterator->second;
	assert(damageCoefficient >= 0.0 && damageCoefficient <= 1.0);
	this->remainingHealth = (1.0 - damageCoefficient) * this->health;
}

// CombatData

void CombatData::initialize(MAP const *_tile, bool _playerAssaults, double _targetGain)
{
	this->tile = const_cast<MAP *>(_tile);
	this->airbase = aiData.getTileInfo(_tile).airbase;
	this->playerAssaults = _playerAssaults;
	this->targetGain = _targetGain;
	
	this->assailants.clear();
	this->protectors.clear();
	
	this->remainingAssailantUnitWeights.clear();
	this->remainingAssailantUnitWeightSum = 0.0;
	this->remainingProtectorUnitWeights.clear();
	this->remainingProtectorUnitWeightSum = 0.0;
	
	this->computed = false;
	
}

double CombatData::getUnitCombatEffect(int attackerFactionId, int attackerUnitId, int defenderFactionId, int defenderUnitId, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile)
{
	return
		aiData.combatEffectTable.getUnitCombatEffect(attackerFactionId, attackerUnitId, defenderFactionId,
														defenderUnitId, engagementMode, attackerAtTile ? tile : nullptr,
														defenderAtTile ? tile : nullptr)
	;
}

double CombatData::getCombattantCombatEffect(Combattant  &attacker, Combattant  &defender, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile)
{
	return
		getUnitCombatEffect(attacker.factionId, attacker.unitId, defender.factionId, defender.unitId, engagementMode, attackerAtTile, defenderAtTile)
		* attacker.strengthCoefficient
		/ defender.strengthCoefficient
	;
}

Combattant &CombatData::addAssailant(int vehicleId, double weight)
{
	assailants.emplace_back(vehicleId, weight, /*airbase*/false);
	return assailants.back();
}
Combattant &CombatData::addProtector(int vehicleId, double weight)
{
	protectors.emplace_back(vehicleId, weight, /*airbase*/false);
	return protectors.back();
}

void CombatData::removeLastAssailant()
{
	assailants.pop_back();
}
void CombatData::removeLastProtector()
{
	protectors.pop_back();
}

double CombatData::getAssailantWeightSum()
{
	return std::accumulate(assailants.begin(), assailants.end(), 0.0, [](double sum, Combattant  &combattant) { return sum + combattant.weight; });
}

double CombatData::getProtectorWeightSum()
{
	return std::accumulate(protectors.begin(), protectors.end(), 0.0, [](double sum, Combattant  &combattant) { return sum + combattant.weight; });
}

double CombatData::getAssailantHealthSum(bool range)
{
	return std::accumulate(assailants.begin(), assailants.end(), 0.0, [range](double sum, Combattant  &combattant) { return sum + (!range || combattant.artillery ? combattant.health : 0.0); });
}

double CombatData::getProtectorHealthSum(bool range)
{
	return std::accumulate(protectors.begin(), protectors.end(), 0.0, [range](double sum, Combattant  &combattant) { return sum + (!range || combattant.artillery ? combattant.health : 0.0); });
}

double CombatData::getAssailantRemainingHealthSum(bool range)
{
	return std::accumulate(assailants.begin(), assailants.end(), 0.0, [range](double sum, Combattant  &combattant) { return sum + (!range || combattant.artillery ? combattant.remainingHealth : 0.0); });
}

double CombatData::getProtectorRemainingHealthSum(bool range)
{
	return std::accumulate(protectors.begin(), protectors.end(), 0.0, [range](double sum, Combattant  &combattant) { return sum + (!range || combattant.artillery ? combattant.remainingHealth : 0.0); });
}

double CombatData::getAssaultSufficiency(bool range)
{
	trace("CombatData::getAssaultSufficiency( range=%d )\n", range);
	
	if (assailants.empty())
	{
		// no assailants - zero sufficiency
		return 0.0;
	}
	if (protectors.empty())
	{
		// no protectors - full sufficiency
		return 1.0;
	}
	
	compute();
	
	double assailantHealthSum = getAssailantHealthSum(range);
	double protectorHealthSum = getProtectorHealthSum(range);
	double assailantRemainingHealthSum = getAssailantRemainingHealthSum(range);
	double protectorRemainingHealthSum = getProtectorRemainingHealthSum(range);
	double assailantDestroyedHealthSum = assailantHealthSum - assailantRemainingHealthSum;
	double protectorDestroyedHealthSum = protectorHealthSum - protectorRemainingHealthSum;
	trace("\tassailantHealthSum=%5.2f protectorHealthSum=%5.2f assailantRemainingHealthSum=%5.2f protectorRemainingHealthSum=%5.2f \n", assailantHealthSum, protectorHealthSum, assailantRemainingHealthSum, protectorRemainingHealthSum);
	
	if (assailantHealthSum <= 0.0)
	{
		return 0.0;
	}
	if (protectorHealthSum <= 0.0)
	{
		return 1.0;
	}
	
	// compute sufficiency
	
	double sufficiency;
	
	if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum <= 0.0)
	{
		// both parties are destroyed
		sufficiency = 1.0;
	}
	else if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum >= protectorHealthSum)
	{
		// no casualties in protectors while all assailants are destroyed
		sufficiency = 0.0;
	}
	else if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum > 0.0)
	{
		// protectors survived
		// ratio of actually destroyed opponent to what it should be
		sufficiency = protectorDestroyedHealthSum / protectorHealthSum;
	}
	else if (protectorRemainingHealthSum <= 0.0 && assailantRemainingHealthSum > assailantHealthSum)
	{
		// no casualties in assailants while all protectors are destroyed
		sufficiency = INF;
	}
	else if (protectorRemainingHealthSum <= 0.0 && assailantRemainingHealthSum > 0.0)
	{
		// assailants survived
		// ratio of initial aiplayer forces to destroyed ones
		sufficiency = assailantHealthSum / assailantDestroyedHealthSum;
	}
	else
	{
		debug("ERROR: assailantRemainingHealthSum > 0.0 && protectorRemainingHealthSum > 0.0 after compute.\n");
		sufficiency = 0.5;
	}
	
	return sufficiency;
	
}

double CombatData::getProtectSufficiency(bool artillery)
{
	trace("CombatData::getProtectSufficiency( artillery=%d )\n", artillery);
	
	if (assailants.empty())
	{
		// no assailants - full sufficiency
		trace("\tno assailants\n");
		trace("\tprotectSufficiency=1.0\n");
		return 1.0;
	}
	if (protectors.empty())
	{
		// no protectors - zero sufficiency
		trace("\tno protectors\n");
		trace("\tprotectSufficiency=0.0\n");
		return 0.0;
	}
	
	compute();
	
	if constexpr (TRACE)
	{
		trace("\tassailants\n")
		for (Combattant &assailant : assailants)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", assailant.pad0, assailant.weight, assailant.health, assailant.remainingHealth);
		}
		trace("\tprotectors\n")
		for (Combattant &protector : protectors)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", protector.pad0, protector.weight, protector.health, protector.remainingHealth);
		}
	}
	
	double assailantHealthSum = getAssailantHealthSum(artillery);
	double protectorHealthSum = getProtectorHealthSum(artillery);
	double assailantRemainingHealthSum = getAssailantRemainingHealthSum(artillery);
	double protectorRemainingHealthSum = getProtectorRemainingHealthSum(artillery);
	double assailantDestroyedHealthSum = assailantHealthSum - assailantRemainingHealthSum;
	double protectorDestroyedHealthSum = protectorHealthSum - protectorRemainingHealthSum;
	trace("\tassailantHealthSum=%5.2f protectorHealthSum=%5.2f assailantRemainingHealthSum=%5.2f protectorRemainingHealthSum=%5.2f \n", assailantHealthSum, protectorHealthSum, assailantRemainingHealthSum, protectorRemainingHealthSum);
	
	if (assailantHealthSum <= 0.0)
	{
		trace("\tprotectSufficiency=1.0\n");
		return 1.0;
	}
	if (protectorHealthSum <= 0.0)
	{
		trace("\tprotectSufficiency=0.0\n");
		return 0.0;
	}
	
	// compute sufficiency
	
	double sufficiency;
	
	if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum <= 0.0)
	{
		// both parties are destroyed
		sufficiency = 1.0;
	}
	else if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum >= protectorHealthSum)
	{
		// no casualties in protectors while all assailants are destroyed
		trace("\tprotectSufficiency=Inf\n");
		sufficiency = INF;
	}
	else if (assailantRemainingHealthSum <= 0.0 && protectorRemainingHealthSum > 0.0)
	{
		// protectors survived
		// ratio of initial aiplayer forces to destroyed ones
		sufficiency = protectorHealthSum / protectorDestroyedHealthSum;
	}
	else if (protectorRemainingHealthSum <= 0.0 && assailantRemainingHealthSum > assailantHealthSum)
	{
		// no casualties in assailants while all protectors are destroyed
		trace("\tprotectSufficiency=0.0\n");
		sufficiency = 0.0;
	}
	else if (protectorRemainingHealthSum <= 0.0 && assailantRemainingHealthSum > 0.0)
	{
		// assailants survived
		// ratio of actually destroyed opponent to what it should be
		sufficiency = assailantDestroyedHealthSum / assailantHealthSum;
	}
	else
	{
		debug("ERROR: assailantRemainingHealthSum=%5.2f protectorRemainingHealthSum=%5.2f after compute.\n", assailantRemainingHealthSum, protectorRemainingHealthSum);
		sufficiency = 0.5;
	}
	
	return sufficiency;
	
}

/*
Computes sufficiency contribution by comparing sufficiency with and without the combattant.
*/
double CombatData::getAssailantCombattantContribution(Combattant &combattant)
{
	double combattantHealth = combattant.health;
	
	// compute sufficiency without combattant
	
	combattant.health = 0.0;
	
	computed = false;
	double oldSufficiency = getAssaultSufficiency(false);
	double oldArtillerySufficiency = getAssaultSufficiency(true);
	
	// compute sufficiency with combattant
	
	combattant.health = combattantHealth;
	
	computed = false;
	double newSufficiency = getAssaultSufficiency(false);
	double newArtillerySufficiency = getAssaultSufficiency(true);
	
	// compute contribution
	
	computed = false;
	double contribution = newSufficiency - oldSufficiency;
	double artilleryContribution = newArtillerySufficiency - oldArtillerySufficiency;
	
	return std::max(contribution, artilleryContribution);
	
}

/*
Computes sufficiency contribution by comparing sufficiency with and without the combattant.
*/
double CombatData::getProtectorCombattantContribution(Combattant &combattant)
{
	double combattantHealth = combattant.health;
	
	// compute sufficiency without combattant
	
	combattant.health = 0.0;
	
	computed = false;
	double oldSufficiency = getProtectSufficiency(false);
	double oldArtillerySufficiency = getProtectSufficiency(true);
	
	// compute sufficiency with combattant
	
	combattant.health = combattantHealth;
	
	computed = false;
	double newSufficiency = getProtectSufficiency(false);
	double newArtillerySufficiency = getProtectSufficiency(true);
	
	// compute contribution
	
	double contribution = newSufficiency - oldSufficiency;
	double artilleryContribution = newArtillerySufficiency - oldArtillerySufficiency;
	
	return std::max(contribution, artilleryContribution);
	
}

double CombatData::getProtectorUnitContribution(int factionId, int unitId)
{
	protectors.emplace_back(factionId, unitId, 1.0, /*airbase*/airbase);
	Combattant &combattant = protectors.back();
	double contribution = getProtectorCombattantContribution(combattant);
	protectors.pop_back();
	return contribution;
}

double CombatData::getAssailantContribution(int vehicleId)
{
	Combattant &combattant = addAssailant(vehicleId);
	double contribution = getAssailantCombattantContribution(combattant);
	removeLastAssailant();
	return contribution;
}

double CombatData::getProtectorContribution(int vehicleId)
{
	Combattant &combattant = addProtector(vehicleId);
	double contribution = getProtectorCombattantContribution(combattant);
	removeLastProtector();
	return contribution;
}

bool CombatData::isSufficientAssault()
{
	trace("CombatData::isSufficientAssault()\n");
	return getAssaultSufficiency(false) >= 1.0;
}

bool CombatData::isSufficientProtect()
{
	trace("CombatData::isSufficientProtect()\n");
	return getProtectSufficiency(false) >= 1.0;
}

void CombatData::compute()
{
	return compute(robin_hood::unordered_flat_map<int, double>{}, robin_hood::unordered_flat_map<int, double>{});
}

void CombatData::compute(robin_hood::unordered_flat_map<int, double> assailantVehicleDamageCoefficients, robin_hood::unordered_flat_map<int, double> protectorVehicleDamageCoefficients)
{
	if (computed)
		return;
	
	trace("CombatData::compute( %s )\n", getLocationString(tile));
	
	// initialize combattants
	
	for (Combattant &assailant : assailants)
	{
		assailant.initialize(assailantVehicleDamageCoefficients);
	}
	for (Combattant &protector : protectors)
	{
		protector.initialize(protectorVehicleDamageCoefficients);
	}
	
	// set player and enemy combattants
	
	std::vector<Combattant>& playerCombattants = (playerAssaults ? assailants : protectors );
	std::vector<Combattant>& enemyCombattants = (playerAssaults ? protectors : assailants);
	
	// set advantage for the opponent
	
	double enemyRelativeHealthBonus = getEnemyRelativeHealthBonus(enemyCombattants);
	trace("\tenemyRelativeHealthBonus = %5.2f\n", enemyRelativeHealthBonus);
	
	for (Combattant &combattant : enemyCombattants)
	{
		combattant.remainingHealth *= (1.0 + enemyRelativeHealthBonus);
	}
	
	if constexpr (TRACE)
	{
		trace("\tassailants\n")
		for (Combattant &assailant : assailants)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", assailant.pad0, assailant.weight, assailant.health, assailant.remainingHealth);
		}
		trace("\tprotectors\n")
		for (Combattant &protector : protectors)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", protector.pad0, protector.weight, protector.health, protector.remainingHealth);
		}
	}
	
	// playerCombattantContributions
	
	robin_hood::unordered_flat_map<int, double> playerCombattantContributions;
	for (Combattant& combattant : playerCombattants)
	{
		playerCombattantContributions.emplace(combattant.pad0, 0.0);
	}
	
	// artillery combattants
	
	std::list<Combattant *> rangeAssailants;
	std::list<Combattant *> rangeProtectors;
	for (Combattant &assailant : assailants)
	{
		if (assailant.remainingHealth > 0.0 && assailant.artillery)
		{
			rangeAssailants.push_back(&assailant);
		}
	}
	for (Combattant &protector : protectors)
	{
		if (protector.remainingHealth > 0.0 && protector.artillery)
		{
			rangeProtectors.push_back(&protector);
		}
	}
	trace("\t\trangeAssailants.size()=%d rangeProtectors.size()=%d\n", rangeAssailants.size(), rangeProtectors.size());
	
	// artillery duels
	trace("\tartillery duels\n");
	
	while (!rangeAssailants.empty() && !rangeProtectors.empty())
	{
		CombattantEffect bestAssailantProtectorEffect = getBestCombattantEffect(rangeAssailants, rangeProtectors, EM_ARTILLERY, false, true);
		CombattantEffect bestProtectorAssailantEffect = getBestCombattantEffect(rangeProtectors, rangeAssailants, EM_ARTILLERY, true, false);
		if constexpr (TRACE)
		{
			if (bestAssailantProtectorEffect.attacker != nullptr && bestAssailantProtectorEffect.defender != nullptr)
			{
				trace
				(
					"\t\tbestAssailantProtectorEffect: effect=%5.2f attackerFactionId=%d attackerUnitId=%3d defenderFactionId=%d defenderUnitId=%3d\n"
					, bestAssailantProtectorEffect.effect
					, bestAssailantProtectorEffect.attacker->factionId, bestAssailantProtectorEffect.attacker->unitId
					, bestAssailantProtectorEffect.defender->factionId, bestAssailantProtectorEffect.defender->unitId
				);
			}
			else
			{
				trace("\t\tbestAssailantProtectorEffect: not found\n");
			}
			if (bestProtectorAssailantEffect.attacker != nullptr && bestProtectorAssailantEffect.defender != nullptr)
			{
				trace
				(
					"\t\tbestProtectorAssailantEffect: effect=%5.2f attackerFactionId=%d attackerUnitId=%3d defenderFactionId=%d defenderUnitId=%3d\n"
					, bestProtectorAssailantEffect.effect
					, bestProtectorAssailantEffect.attacker->factionId, bestProtectorAssailantEffect.attacker->unitId
					, bestProtectorAssailantEffect.defender->factionId, bestProtectorAssailantEffect.defender->unitId
				);
			}
			else
			{
				trace("\t\tbestProtectorAssailantEffect: not found\n");
			}
		}
		
		if (bestAssailantProtectorEffect.effect <= 0.0)
		{
			// assailant cannot attack and loses all their vehicles
			trace("\t\tassailant cannot attack\n");
			std::for_each(rangeAssailants.begin(), rangeAssailants.end(), [](Combattant *combattant) { combattant->remainingHealth = 0.0; });
		}
		else
		{
			Combattant* playerCombattant;
			Combattant* enemyCombattant;
			CombattantEffect* selectedCombattantEffect;
			
			if (bestProtectorAssailantEffect.effect >= 1.0 / bestAssailantProtectorEffect.effect)
			{
				// protector attacks because it is better than defend
				trace("\t\tprotector attacks because it is better than defend\n");
				
				playerCombattant = this->playerAssaults ? bestProtectorAssailantEffect.defender : bestProtectorAssailantEffect.attacker;
				enemyCombattant = this->playerAssaults ? bestProtectorAssailantEffect.attacker : bestProtectorAssailantEffect.defender;
				selectedCombattantEffect = &bestProtectorAssailantEffect;
				
			}
			else
			{
				// assailant attacks because protector does not want to
				trace("\t\tassailant attacks because protector does not want to\n");
				
				playerCombattant = this->playerAssaults ? bestProtectorAssailantEffect.attacker : bestProtectorAssailantEffect.defender;
				enemyCombattant = this->playerAssaults ? bestProtectorAssailantEffect.defender : bestProtectorAssailantEffect.attacker;
				selectedCombattantEffect = &bestAssailantProtectorEffect;
				
			}
			
			// compute player combattant contribution
			
			double enemyCombattantHealth = enemyCombattant->remainingHealth;
			resolveMutualCombat(*selectedCombattantEffect);
			double enemyCombattantHealthLoss = enemyCombattantHealth - enemyCombattant->remainingHealth;
			playerCombattantContributions.at(playerCombattant->pad0) += enemyCombattantHealthLoss;
			
		}
		
		// remove destroyed combattants
		
		rangeAssailants.remove_if([](Combattant *combattant) { return combattant->remainingHealth <= 0.0; });
		rangeProtectors.remove_if([](Combattant *combattant) { return combattant->remainingHealth <= 0.0; });
		
	}
	
	// no artillery at one side after artillery duels
	
	if (!rangeAssailants.empty() && !rangeProtectors.empty())
	{
		debug("ERROR: !rangeAssailants.empty() && !rangeProtectors.empty() - after artillery duels\n");
	}
	
	if constexpr (TRACE)
	{
		trace("\tassailants\n")
		for (Combattant &assailant : assailants)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", assailant.pad0, assailant.weight, assailant.health, assailant.remainingHealth);
		}
		trace("\tprotectors\n")
		for (Combattant &protector : protectors)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", protector.pad0, protector.weight, protector.health, protector.remainingHealth);
		}
	}
	
	// bombardment
	trace("\tbombardment\n");
	
	if (rangeAssailants.empty() && rangeProtectors.empty())
	{
		// Artillerys mutual destruction
		trace("\t\tartillery mutual destruction\n");
	}
	else if (!rangeAssailants.empty() && rangeProtectors.empty())
	{
		// TODO: select best bombarder and use it
		
		// assailants bombards protectors
		trace("\t\tassailants bombard protectors\n");
		
		bool rangeAssailantCanBombardAircraftInFlight = false;
		for (Combattant *rangeAssailant : rangeAssailants)
		{
			if (rangeAssailant->canBombardAircraftInFlight)
			{
				rangeAssailantCanBombardAircraftInFlight = true;
				break;
			}
			
		}
		
		double minBombardmentHealth = 1.0 - aiData.getTileInfo(this->tile).maxBombardmentDamage;
		
//		double totalProtectorLostHealth = 0.0;
		for (Combattant &protector : protectors)
		{
			if (protector.aircraftInFlight && !rangeAssailantCanBombardAircraftInFlight)
				continue;
			
			if (protector.remainingHealth <= minBombardmentHealth)
				continue;
			
			double protectorLostHealth = protector.remainingHealth - minBombardmentHealth;
//			totalProtectorLostHealth += protectorLostHealth;
			protector.remainingHealth -= protectorLostHealth;
			
		}
		
		// update player contribution if player is bombarder
		
		if (playerAssaults)
		{
			
		}
		
	}
	else if (rangeAssailants.empty() && !rangeProtectors.empty())
	{
		// protectors bombards assailants
		trace("\t\tprotectors bombard assailants\n");
		
		bool rangeProtectorCanBombardAircraftInFlight = false;
		for (Combattant *rangeProtector : rangeProtectors)
		{
			if (rangeProtector->canBombardAircraftInFlight)
			{
				rangeProtectorCanBombardAircraftInFlight = true;
				break;
			}
			
		}
		
		for (Combattant *rangeProtector : rangeProtectors)
		{
			for (Combattant &assailant : assailants)
			{
				if (assailant.aircraftInFlight && !rangeProtectorCanBombardAircraftInFlight)
					continue;
				
				double combatEffect = getCombattantCombatEffect(*rangeProtector, assailant, EM_ARTILLERY, true, false);
				assailant.remainingHealth = std::max(0.0, assailant.remainingHealth - combatEffect);
				
			}
			
		}
		
	}
	
	if constexpr (TRACE)
	{
		trace("\tassailants\n")
		for (Combattant &assailant : assailants)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", assailant.pad0, assailant.weight, assailant.health, assailant.remainingHealth);
		}
		trace("\tprotectors\n")
		for (Combattant &protector : protectors)
		{
			trace("\t\t[%4d] weight=%5.2f health=%5.2f remainingHealth=%5.2f\n", protector.pad0, protector.weight, protector.health, protector.remainingHealth);
		}
	}
	
	// melee combattants
	
	std::list<Combattant *> meleeAssailants;
	std::list<Combattant *> meleeProtectors;
	for (Combattant &assailant : assailants)
	{
		if (assailant.remainingHealth > 0.0)
		{
			meleeAssailants.push_back(&assailant);
		}
	}
	for (Combattant &protector : protectors)
	{
		if (protector.remainingHealth > 0.0)
		{
			meleeProtectors.push_back(&protector);
		}
	}
	trace("\t\tmeleeAssailants.size()=%d meleeProtectors.size()=%d\n", meleeAssailants.size(), meleeProtectors.size());
	
	// melee duels
	trace("\tmelee duels\n");
	
	while (!meleeAssailants.empty() && !meleeProtectors.empty())
	{
		CombattantEffect bestAssailantProtectorEffect = getBestCombattantEffect(meleeAssailants, meleeProtectors, EM_MELEE, false, true);
		CombattantEffect bestProtectorAssailantEffect = getBestCombattantEffect(meleeProtectors, meleeAssailants, EM_MELEE, true, false);
		if constexpr (TRACE)
		{
			if (bestAssailantProtectorEffect.attacker != nullptr && bestAssailantProtectorEffect.defender != nullptr)
			{
				trace
				(
					"\t\tbestAssailantProtectorEffect: effect=%5.2f attackerFactionId=%d attackerUnitId=%3d defenderFactionId=%d defenderUnitId=%3d\n"
					, bestAssailantProtectorEffect.effect
					, bestAssailantProtectorEffect.attacker->factionId, bestAssailantProtectorEffect.attacker->unitId
					, bestAssailantProtectorEffect.defender->factionId, bestAssailantProtectorEffect.defender->unitId
				);
			}
			else
			{
				trace("\t\tbestAssailantProtectorEffect: not found\n");
			}
			if (bestProtectorAssailantEffect.attacker != nullptr && bestProtectorAssailantEffect.defender != nullptr)
			{
				trace
				(
					"\t\tbestProtectorAssailantEffect: effect=%5.2f attackerFactionId=%d attackerUnitId=%3d defenderFactionId=%d defenderUnitId=%3d\n"
					, bestProtectorAssailantEffect.effect
					, bestProtectorAssailantEffect.attacker->factionId, bestProtectorAssailantEffect.attacker->unitId
					, bestProtectorAssailantEffect.defender->factionId, bestProtectorAssailantEffect.defender->unitId
				);
			}
			else
			{
				trace("\t\tbestProtectorAssailantEffect: not found\n");
			}
		}
		
		if (bestAssailantProtectorEffect.effect <= 0.0)
		{
			// assailant cannot attack and loses all their vehicles
			trace("\t\tassailant cannot attack\n");
			std::for_each(meleeAssailants.begin(), meleeAssailants.end(), [](Combattant *combattant) { combattant->remainingHealth = 0.0; });
		}
		else
		{
			Combattant* playerCombattant;
			Combattant* enemyCombattant;
			CombattantEffect* selectedCombattantEffect;
			
			if (bestProtectorAssailantEffect.effect >= 1.0 / bestAssailantProtectorEffect.effect)
			{
				// protector attacks because it is better than defend
				trace("\t\tprotector attacks because it is better than defend\n");
				
				playerCombattant = this->playerAssaults ? bestProtectorAssailantEffect.defender : bestProtectorAssailantEffect.attacker;
				enemyCombattant = this->playerAssaults ? bestProtectorAssailantEffect.attacker : bestProtectorAssailantEffect.defender;
				selectedCombattantEffect = &bestProtectorAssailantEffect;
				
			}
			else
			{
				// assailant attacks because protector does not want to
				trace("\t\tassailant attacks because protector does not want to\n");
				
				playerCombattant = this->playerAssaults ? bestAssailantProtectorEffect.attacker : bestAssailantProtectorEffect.defender;
				enemyCombattant = this->playerAssaults ? bestAssailantProtectorEffect.defender : bestAssailantProtectorEffect.attacker;
				selectedCombattantEffect = &bestAssailantProtectorEffect;
				
			}
			
			// compute player combattant contribution
			
			double enemyCombattantHealth = enemyCombattant->remainingHealth;
			resolveMutualCombat(*selectedCombattantEffect);
			double enemyCombattantHealthLoss = enemyCombattantHealth - enemyCombattant->remainingHealth;
			playerCombattantContributions.at(playerCombattant->pad0) += enemyCombattantHealthLoss;
			
		}
		
		// remove destroyed combattants
		
		meleeAssailants.remove_if([](Combattant  *combattant) { return combattant->remainingHealth <= 0.0; });
		meleeProtectors.remove_if([](Combattant  *combattant) { return combattant->remainingHealth <= 0.0; });
		
	}
	
	computed = true;
	
}

void CombatData::resolveMutualCombat(CombattantEffect &combattantEffect)
{
	trace("CombatData::resolveMutualCombat( combatEffect=%5.2f )\n", combattantEffect.effect);
	trace("\tattacker->weight=%5.2f defender->weight=%5.2f\n", combattantEffect.attacker->weight, combattantEffect.defender->weight);
	
	if (combattantEffect.attacker->remainingHealth <= 0.0 || combattantEffect.defender->remainingHealth <= 0.0)
	{
		trace("\tone of the combattants is dead\n");
		return;
	}
	
	// compute effect
	
	double weightedCombatEffect = combattantEffect.effect * combattantEffect.attacker->weight / combattantEffect.defender->weight;
	double equalCombatEffect = combattantEffect.defender->remainingHealth / combattantEffect.attacker->remainingHealth;
	trace("\tweightedCombatEffect=%5.2f equalCombatEffect=%5.2f\n", weightedCombatEffect, equalCombatEffect);
	
	trace("\told: attacker->remainingHealth=%5.2f defender->remainingHealth=%5.2f\n", combattantEffect.attacker->remainingHealth, combattantEffect.defender->remainingHealth);
	if (weightedCombatEffect == equalCombatEffect)
	{
		// both die
		combattantEffect.attacker->remainingHealth = 0.0;
		combattantEffect.defender->remainingHealth = 0.0;
	}
	else if (weightedCombatEffect > equalCombatEffect)
	{
		// defender dies
		double attackerDamage = combattantEffect.defender->remainingHealth / weightedCombatEffect;
		combattantEffect.attacker->remainingHealth -= attackerDamage;
		combattantEffect.defender->remainingHealth = 0.0;
	}
	else
	{
		double defenderDamage = combattantEffect.attacker->remainingHealth * weightedCombatEffect;
		combattantEffect.attacker->remainingHealth = 0.0;
		combattantEffect.defender->remainingHealth -= defenderDamage;
	}
	trace("\tnew: attacker->remainingHealth=%5.2f defender->remainingHealth=%5.2f\n", combattantEffect.attacker->remainingHealth, combattantEffect.defender->remainingHealth);
	
}


CombattantEffect CombatData::getBestCombattantEffect(std::list<Combattant *> &attackers, std::list<Combattant *> &defenders, EngagementMode engagementMode, bool attackerAtTile, bool defenderAtTile)
{
	trace("CombatData::getBestCombattantEffect( ... )\n");
	
	Combattant *bestAttacker = nullptr;
	Combattant *bestDefender = nullptr;
	double bestCombatEffect = 0.0;
	
	for (Combattant *attacker : attackers)
	{
		Combattant *bestAttackerDefender = nullptr;
		double bestAttackerDefenderCombatEffect = +DBL_MAX;
		
		for (Combattant *defender : defenders)
		{
			// able to attack
			
			switch (engagementMode)
			{
			case EM_ARTILLERY:
				if (!attacker->artillery)
					continue;
				if (defender->aircraftInFlight && !attacker->canBombardAircraftInFlight)
					continue;
				break;
			case EM_MELEE:
				if (!attacker->melee)
					continue;
				if (defender->needlejetInFlight && !attacker->canAttackNeedlejetInFlight)
					continue;
				break;
				
			default:
				
				break;
				
			}
			
			double combatEffect = getCombattantCombatEffect(*attacker, *defender, engagementMode, attackerAtTile, defenderAtTile);
			
			// defender looks for the lowest effect
			
			if (combatEffect < bestAttackerDefenderCombatEffect)
			{
				bestAttackerDefender = defender;
				bestAttackerDefenderCombatEffect = combatEffect;
			}
			
		}
		
		// no defender selected
		
		if (bestAttackerDefender == nullptr)
		{
			continue;
		}
		
		// attacker looks for the lowest effect
		
		if (bestAttackerDefenderCombatEffect > bestCombatEffect)
		{
			bestAttacker = attacker;
			bestDefender = bestAttackerDefender;
			bestCombatEffect = bestAttackerDefenderCombatEffect;
		}
		
	}
	
	if constexpr (TRACE)
	{
		if (bestAttacker != nullptr && bestDefender != nullptr)
		{
			trace("\tbestAttacker=[%4d] bestDefender=[%4d] bestCombatEffect=%5.2f\n", bestAttacker->pad0, bestDefender->pad0, bestCombatEffect);
		}
		else
		{
			trace("\tnot found\n");
		}
	}
	return {bestAttacker, bestDefender, bestCombatEffect};
	
}

/*
Computes opponent relative health bonus to ensure player 80% win chance sufficiency.
*/
double CombatData::getEnemyRelativeHealthBonus(std::vector<Combattant> opponentCombattants)
{
	double opponentTotalHealth = std::accumulate(opponentCombattants.begin(), opponentCombattants.end(), 0.0, [](double sum, Combattant  &combattant) { return sum + combattant.health; });
	double opponentTotalHP = std::max(1.0, 10.0 * opponentTotalHealth);
	
	return std::max(MIN_OPPONENT_RELATIVE_HEALTH_BONUS, sqrt(1.0 / opponentTotalHP));
	
}

// DefendData

namespace
{

constexpr double DEFEND_EPSILON = 1e-9;

/*
Working copy of attacker or defender used in defense computation.
*/
struct DefendFighter
{
	int factionId;
	int unitId;
	Triad triad;
	// expected number of vehicles: 1.0 for defender
	double count;
	// real relative health of one vehicle
	double health;
	double morale;
	// bombardment cannot reduce health below this
	double minHealth;
	bool melee;
	bool artillery;
	bool bombardAir;

	double getPower() const { return count * morale * health; }
	bool isAlive() const { return getPower() > DEFEND_EPSILON; }
	void setPower(double power) { health = (power > DEFEND_EPSILON ? power / (count * morale) : 0.0); }
};

struct DefendPair
{
	DefendFighter *shooter = nullptr;
	DefendFighter *target = nullptr;
	double effect = 0.0;
};

}

DefendData::DefendData(MAP const* _tile, double _targetGain)
	: tile(_tile), targetGain(_targetGain)
{
}

/*
Adds expected attacker vehicles; identical attackers are merged.
*/
void DefendData::addAttackerUnit(int factionId, int unitId, double count, double health, double morale)
{
	if (count <= 0.0 || health <= 0.0)
		return;

	this->invalidate();

	// merge with identical attacker

	for (DefendDataAttacker &attacker : this->attackers)
	{
		if (attacker.factionId == factionId && attacker.unitId == unitId && attacker.health == health && attacker.morale == morale)
		{
			attacker.count += count;
			return;
		}

	}

	auto triad = static_cast<Triad>(Units[unitId].triad());
	bool melee = isMeleeUnit(unitId);
	bool artillery = isArtilleryUnit(unitId);
	bool bombardAir = isUnitCanBombardAircraftInFlight(unitId);

	this->attackers.push_back({factionId, unitId, triad, count, health, morale, melee, artillery, bombardAir});

}

void DefendData::addAttackerVehicle(int vehicleId, double count)
{
	VEH &vehicle = Vehs[vehicleId];

	this->addAttackerUnit(vehicle.faction_id, vehicle.unit_id, count, getVehicleRelativeHealth(vehicleId), getVehicleMoraleMultiplier(vehicleId));

}

/*
Adds a hypothetical healthy defender with the given morale multiplier.
*/
void DefendData::addDefenderUnit(int factionId, int unitId, double morale)
{
	this->invalidate();

	this->defenders.push_back(this->createUnitDefender(factionId, unitId, morale));

}

void DefendData::addDefenderVehicle(int vehicleId, double arrivalTime)
{
	if (this->isDefenderVehicleExist(vehicleId))
		return;

	this->invalidate();

	this->defenders.push_back(this->createVehicleDefender(vehicleId));
	this->defenders.back().arrivalTime = arrivalTime;
	this->defenderVehicleIds.insert(vehicleId);

}

bool DefendData::isDefenderVehicleExist(int vehicleId)
{
	return this->defenderVehicleIds.contains(vehicleId);
}

/*
The attacker scales of the marks: the ends of the tolerance band around the threat.
*/
static double getLowMarkScale()
{
	return 1.0 - std::min(1.0, std::max(0.0, conf.ai_base_defense_band));
}
static double getHighMarkScale()
{
	return 1.0 + std::max(0.0, conf.ai_base_defense_band);
}

/*
Defenders are sufficient if they survive the attack or there is no attack.
Attackers that cannot attack any defender are not a threat.
The plan is sufficient at the high mark.
*/
bool DefendData::isSufficient()
{
	this->compute();
	return this->sufficient;
}

/*
Same for the present defense: the defenders standing at the location, at the low mark.
*/
bool DefendData::isPresentSufficient()
{
	this->computePresent();
	return this->presentSufficient;
}

/*
Same for the production view at the low mark: the assigned defenders that arrive within PRODUCTION_ARRIVAL_TIME.
*/
bool DefendData::isProductionSufficient()
{
	this->computeProduction();
	return this->productionSufficient;
}

/*
The multiple of the attacker counts the present defense is still sufficient against: 1 = exactly sufficient, 2 = holds twice the threat.
Found by doubling, then halving the interval. Capped at THREAT_MULTIPLE_MAX: a defense the attackers cannot hurt holds any multiple.
For the measurement of the defense (journal), not for decisions.
*/
double DefendData::getPresentThreatMultiple()
{
	constexpr double THREAT_MULTIPLE_MAX = 1024.0;
	constexpr int BISECTION_STEPS = 12;

	if (this->attackers.empty())
		return THREAT_MULTIPLE_MAX;

	auto isSufficientAt = [&](double multiple)
	{
		DefendData scaled = *this;
		for (DefendDataAttacker &attacker : scaled.attackers)
		{
			attacker.count *= multiple;
		}
		return scaled.isOutcomeSufficient(scaled.simulate(nullptr, -1, 0.0));
	};

	double low = 0.0;
	double high = 1.0;

	while (isSufficientAt(high))
	{
		low = high;
		high *= 2.0;

		if (high > THREAT_MULTIPLE_MAX)
			return THREAT_MULTIPLE_MAX;

	}

	for (int step = 0; step < BISECTION_STEPS; step++)
	{
		double middle = 0.5 * (low + high);

		if (isSufficientAt(middle))
		{
			low = middle;
		}
		else
		{
			high = middle;
		}

	}

	return 0.5 * (low + high);

}

/*
Same, but only defenders that are at the location or arrive within the given time defend it.
*/
bool DefendData::isSufficientWithin(double maxArrivalTime)
{
	DefendOutcome outcome = this->simulate(nullptr, -1, maxArrivalTime, getLowMarkScale());

	return this->isOutcomeSufficient(outcome);

}

/*
Strength of the defense by the defenders that are at the location or arrive within the given time: the attacker power they destroy.
A sufficient defense counts as destroying all of it, so two defenses are compared by this number alone.
*/
double DefendData::getDefenseStrength(double maxArrivalTime)
{
	DefendOutcome outcome = this->simulate(nullptr, -1, maxArrivalTime);

	if (!outcome.finished)
		return 0.0;

	if (this->isOutcomeSufficient(outcome))
		return this->getAttackerPower();

	return outcome.attackerPowerLost;

}

/*
Total power of all attackers.
*/
double DefendData::getAttackerPower() const
{
	double power = 0.0;

	for (DefendDataAttacker const &attacker : this->attackers)
	{
		power += attacker.getPower();
	}

	return power;

}

/*
Efficiency of a defender: attacker power destroyed per unit of its own power lost, within EFFICIENCY_MIN and EFFICIENCY_MAX.
Zero if the defender destroys nothing (the engagement is impossible).
Destroyed power is counted over what the defenders destroy without the candidate.
It does not depend on how much of the threat is left.
*/
static double computeDefendEfficiency(DefendOutcome const &outcomeWith, double attackerPowerLostWithout)
{
	return getEfficiency(outcomeWith.attackerPowerLost - attackerPowerLostWithout, outcomeWith.candidatePowerLost);
}

/*
Efficiency of the vehicle defending together with the other defenders.
Zero if the location is already sufficient.
*/
double DefendData::getVehicleEfficiency(int vehicleId)
{
	if (this->isSufficient())
		return 0.0;

	// the vehicle may be already among the defenders: then it is replaced by itself in the simulation
	bool exists = this->isDefenderVehicleExist(vehicleId);

	double attackerPowerLostWithout = this->attackerPowerLost;

	if (exists)
	{
		DefendOutcome outcomeWithout = this->simulate(nullptr, vehicleId, DBL_MAX, getHighMarkScale());

		if (!outcomeWithout.finished)
			return 0.0;

		attackerPowerLostWithout = outcomeWithout.attackerPowerLost;

	}

	DefendDataDefender candidate = this->createVehicleDefender(vehicleId);
	DefendOutcome outcomeWith = this->simulate(&candidate, exists ? vehicleId : -1, DBL_MAX, getHighMarkScale());

	if (!outcomeWith.finished)
		return 0.0;

	return computeDefendEfficiency(outcomeWith, attackerPowerLostWithout);

}

/*
Efficiency of a hypothetical healthy unit with the given morale multiplier, a unit to be built.
It is added to the production view at the high mark: a defender arriving later does not count, so a location covered only by a far defender keeps asking for one.
Zero if the production view is sufficient at the low mark.
*/
double DefendData::getUnitEfficiency(int factionId, int unitId, double morale)
{
	if (this->isProductionSufficient())
		return 0.0;

	auto key = std::make_tuple(factionId, unitId, morale);

	if (auto iterator = this->unitEfficiencies.find(key); iterator != this->unitEfficiencies.end())
		return iterator->second;

	DefendDataDefender candidate = this->createUnitDefender(factionId, unitId, morale);
	DefendOutcome outcomeWith = this->simulate(&candidate, -1, PRODUCTION_ARRIVAL_TIME, getHighMarkScale());

	double efficiency = outcomeWith.finished ? computeDefendEfficiency(outcomeWith, this->productionAttackerPowerLost) : 0.0;

	this->unitEfficiencies.emplace(key, efficiency);

	return efficiency;

}

/*
Location value times efficiency.
*/
double DefendData::getVehicleGain(int vehicleId)
{
	return this->targetGain * this->getVehicleEfficiency(vehicleId);
}

double DefendData::getUnitGain(int factionId, int unitId, double morale)
{
	return this->targetGain * this->getUnitEfficiency(factionId, unitId, morale);
}

DefendDataDefender DefendData::createVehicleDefender(int vehicleId) const
{
	VEH &vehicle = Vehs[vehicleId];

	auto triad = static_cast<Triad>(vehicle.triad());

	return
	{
		vehicleId,
		vehicle.faction_id,
		vehicle.unit_id,
		triad,
		getVehicleRelativeHealth(vehicleId),
		getVehicleMoraleMultiplier(vehicleId),
		isArtilleryVehicle(vehicleId),
		isUnitCanBombardAircraftInFlight(vehicle.unit_id),
		1.0 - getMaxBombardmentDamage(triad, this->tile),
	};

}

DefendDataDefender DefendData::createUnitDefender(int factionId, int unitId, double morale) const
{
	auto triad = static_cast<Triad>(Units[unitId].triad());

	return
	{
		-1,
		factionId,
		unitId,
		triad,
		1.0,
		morale,
		isArtilleryUnit(unitId),
		isUnitCanBombardAircraftInFlight(unitId),
		1.0 - getMaxBombardmentDamage(triad, this->tile),
	};

}

/*
The defense holds: the attack ends with a defender alive or no attacker alive.
*/
bool DefendData::isOutcomeSufficient(DefendOutcome const &outcome) const
{
	return outcome.finished && (outcome.defenderAlive || !outcome.attackerAlive);
}

void DefendData::invalidate()
{
	this->computed = false;
	this->presentComputed = false;
	this->productionComputed = false;
	this->unitEfficiencies.clear();
}

void DefendData::compute()
{
	if (this->computed)
		return;

	DefendOutcome outcome = this->simulate(nullptr, -1, DBL_MAX, getHighMarkScale());

	this->computed = true;
	this->attackerPowerLost = outcome.attackerPowerLost;

	if (!outcome.finished)
	{
		debug("ERROR: DefendData::compute did not finish.\n");
		this->sufficient = false;
		return;
	}

	this->sufficient = this->isOutcomeSufficient(outcome);

}

void DefendData::computePresent()
{
	if (this->presentComputed)
		return;

	DefendOutcome outcome = this->simulate(nullptr, -1, 0.0, getLowMarkScale());

	this->presentComputed = true;
	this->presentAttackerPowerLost = outcome.attackerPowerLost;

	if (!outcome.finished)
	{
		debug("ERROR: DefendData::computePresent did not finish.\n");
		this->presentSufficient = false;
		return;
	}

	this->presentSufficient = this->isOutcomeSufficient(outcome);

}

void DefendData::computeProduction()
{
	if (this->productionComputed)
		return;

	// the low mark tells whether to build, the high mark is what to build for

	DefendOutcome outcome = this->simulate(nullptr, -1, PRODUCTION_ARRIVAL_TIME, getLowMarkScale());
	DefendOutcome highMarkOutcome = this->simulate(nullptr, -1, PRODUCTION_ARRIVAL_TIME, getHighMarkScale());

	this->productionComputed = true;
	this->productionAttackerPowerLost = highMarkOutcome.attackerPowerLost;

	if (!outcome.finished || !highMarkOutcome.finished)
	{
		debug("ERROR: DefendData::computeProduction did not finish.\n");
		this->productionSufficient = false;
		return;
	}

	this->productionSufficient = this->isOutcomeSufficient(outcome);

}

/*
Simulates the attack on defenders, optionally with one more candidate defender or without one of the defender vehicles.
The attacker counts are scaled by the attacker scale: 1 for the threat itself, the mark scales for the marks.
Works on copies: attackers and defenders are not changed.

Strength model: damage is linear in strength, so attacker power and defender power (count * morale * health)
are compared directly: a shooter destroys the target if effect * shooter power >= target power.
Bombardment works in real health because it is limited by the floor of each vehicle.

Flow:
1. artillery duels, attackers initiate
2. attacker artillery bombards all defenders several times; defender artillery bombards all attackers once
3. melee attackers attack; interceptors answer air attackers before any other defender
   (the interceptor combat effect, weapon only with the air superiority bonus, comes from the combat effect table)
An interceptor is in range when it is assigned to the location; the assigning code does not assign interceptors to bunkers.
Every engagement is assumed to be repeatable: an interceptor fights once per turn in the game, but the attack is not split into turns here.
*/
DefendOutcome DefendData::simulate(DefendDataDefender const *candidate, int excludedVehicleId, double maxArrivalTime, double attackerScale)
{
	MAP const *defendTile = this->tile;

	// working copies

	std::vector<DefendFighter> attackerFighters;
	std::vector<DefendFighter> defenderFighters;

	double initialAttackerPower = 0.0;

	for (DefendDataAttacker const &attacker : this->attackers)
	{
		// attackers stand in the open
		double minHealth = 1.0 - getMaxBombardmentDamage(attacker.triad, nullptr);

		attackerFighters.push_back({attacker.factionId, attacker.unitId, attacker.triad, attackerScale * attacker.count, attacker.health, attacker.morale, minHealth, attacker.melee, attacker.artillery, attacker.bombardAir});
		initialAttackerPower += attackerScale * attacker.getPower();

	}

	auto addDefenderFighter = [&](DefendDataDefender const &defender)
	{
		defenderFighters.push_back({defender.factionId, defender.unitId, defender.triad, 1.0, defender.health, defender.morale, defender.minBombardmentHealth, false, defender.artillery, defender.bombardAir});
	};

	for (DefendDataDefender const &defender : this->defenders)
	{
		// hypothetical defenders have no vehicle id
		if (excludedVehicleId != -1 && defender.vehicleId == excludedVehicleId)
			continue;

		// defenders that arrive later do not defend yet
		if (defender.arrivalTime > maxArrivalTime)
			continue;

		addDefenderFighter(defender);

	}

	// the candidate is the last defender fighter
	double initialCandidatePower = 0.0;

	if (candidate != nullptr)
	{
		addDefenderFighter(*candidate);
		initialCandidatePower = defenderFighters.back().getPower();
	}

	// helpers

	auto getEffect = [&](DefendFighter const &shooter, bool shooterAtTile, DefendFighter const &target, bool targetAtTile, EngagementMode engagementMode)
	{
		return aiData.combatEffectTable.getUnitCombatEffect(shooter.factionId, shooter.unitId, target.factionId, target.unitId, engagementMode, shooterAtTile ? defendTile : nullptr, targetAtTile ? defendTile : nullptr);
	};

	// attackers initiate: each attacker selects the defender with the lowest effect, the attacker with the highest of those goes first
	// an air attacker is answered by an interceptor first when one is alive: other defenders are not considered
	auto findBestPair = [&](auto isShooter, auto isTarget, EngagementMode engagementMode, bool interceptorsFirst)
	{
		DefendPair bestPair;

		for (DefendFighter &attacker : attackerFighters)
		{
			if (!attacker.isAlive() || !isShooter(attacker))
				continue;

			bool interceptorsOnly = false;

			if (interceptorsFirst && Units[attacker.unitId].is_air_not_missile())
			{
				for (DefendFighter const &defender : defenderFighters)
				{
					if (defender.isAlive() && isTarget(defender) && Units[defender.unitId].is_interceptor())
					{
						interceptorsOnly = true;
						break;
					}

				}

			}

			DefendFighter *bestTarget = nullptr;
			double bestTargetEffect = +DBL_MAX;

			for (DefendFighter &defender : defenderFighters)
			{
				if (!defender.isAlive() || !isTarget(defender))
					continue;

				if (interceptorsOnly && !Units[defender.unitId].is_interceptor())
					continue;

				double effect = getEffect(attacker, false, defender, true, engagementMode);

				if (effect < bestTargetEffect)
				{
					bestTarget = &defender;
					bestTargetEffect = effect;
				}

			}

			if (bestTarget != nullptr && bestTargetEffect > bestPair.effect)
			{
				bestPair = {&attacker, bestTarget, bestTargetEffect};
			}

		}

		return bestPair;

	};

	// one side is destroyed, the other loses power proportionally
	auto resolveExchange = [](DefendPair const &pair)
	{
		double shooterPower = pair.shooter->getPower();
		double targetPower = pair.target->getPower();

		if (pair.effect * shooterPower >= targetPower)
		{
			pair.shooter->setPower(shooterPower - targetPower / pair.effect);
			pair.target->setPower(0.0);
		}
		else
		{
			pair.target->setPower(targetPower - pair.effect * shooterPower);
			pair.shooter->setPower(0.0);
		}

	};

	bool finished = true;

	// artillery duels
	// every exchange destroys at least one fighter

	{
		bool duelsFinished = false;

		for (size_t cycle = 0; cycle <= attackerFighters.size() + defenderFighters.size(); cycle++)
		{
			DefendPair pair = findBestPair([](DefendFighter const &fighter) { return fighter.artillery; }, [](DefendFighter const &fighter) { return fighter.artillery; }, EM_ARTILLERY, false);

			if (pair.shooter == nullptr)
			{
				duelsFinished = true;
				break;
			}

			resolveExchange(pair);

		}

		finished = finished && duelsFinished;

	}

	// artillery remains on one side only after the duels
	// attacker artillery cannot bombard while defender artillery survives, and defender artillery cannot while attacker artillery survives

	bool attackerArtilleryAlive = false;
	bool defenderArtilleryAlive = false;

	for (DefendFighter const &attacker : attackerFighters)
	{
		attackerArtilleryAlive = attackerArtilleryAlive || (attacker.artillery && attacker.isAlive());
	}

	for (DefendFighter const &defender : defenderFighters)
	{
		defenderArtilleryAlive = defenderArtilleryAlive || (defender.artillery && defender.isAlive());
	}

	// attacker artillery bombards defenders

	for (DefendFighter &attacker : attackerFighters)
	{
		if (!attacker.isAlive() || !attacker.artillery || defenderArtilleryAlive)
			continue;

		for (DefendFighter &defender : defenderFighters)
		{
			if (!defender.isAlive())
				continue;

			double effect = getEffect(attacker, false, defender, true, EM_ARTILLERY);
			double damage = conf.ai_base_threat_bombardment_rounds * effect * attacker.getPower() / defender.morale;
			double room = std::max(0.0, defender.health - defender.minHealth);
			defender.health -= std::min(room, damage);

		}

	}

	// defender artillery bombards attackers

	for (DefendFighter &defender : defenderFighters)
	{
		if (!defender.isAlive() || !defender.artillery || attackerArtilleryAlive)
			continue;

		for (DefendFighter &attacker : attackerFighters)
		{
			if (!attacker.isAlive())
				continue;

			// air attackers are in flight
			if (attacker.triad == TRIAD_AIR && !defender.bombardAir)
				continue;

			double effect = getEffect(defender, true, attacker, false, EM_ARTILLERY);
			double damage = effect * defender.getPower() / attacker.morale;
			double room = std::max(0.0, attacker.health - attacker.minHealth);
			attacker.health -= std::min(room, damage);

		}

	}

	// melee
	// every exchange destroys at least one fighter

	{
		bool meleeFinished = false;

		for (size_t cycle = 0; cycle <= attackerFighters.size() + defenderFighters.size(); cycle++)
		{
			DefendPair pair = findBestPair([](DefendFighter const &fighter) { return fighter.melee; }, [](DefendFighter const &) { return true; }, EM_MELEE, true);

			if (pair.shooter == nullptr)
			{
				meleeFinished = true;
				break;
			}

			resolveExchange(pair);

		}

		finished = finished && meleeFinished;

	}

	// outcome

	double finalAttackerPower = 0.0;
	bool attackerAlive = false;
	bool defenderAlive = false;

	for (DefendFighter const &attacker : attackerFighters)
	{
		finalAttackerPower += attacker.getPower();
		attackerAlive = attackerAlive || attacker.isAlive();
	}

	for (DefendFighter const &defender : defenderFighters)
	{
		defenderAlive = defenderAlive || defender.isAlive();
	}

	double candidatePowerLost = (candidate == nullptr ? 0.0 : initialCandidatePower - defenderFighters.back().getPower());

	return {finished, attackerAlive, defenderAlive, initialAttackerPower - finalAttackerPower, candidatePowerLost};

}

// EnemyStackInfo

void EnemyStackInfo::addVehicle(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);
	int vehiclePad0 = vehicle->pad_0;
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	int triad = vehicle->triad();
	
	// set stack tile
	
	if (tile == nullptr)
	{
		tile = vehicleTile;
	}
	else
	{
		if (tile != vehicleTile)
		{
			debug("ERROR: stack vehicles are on different tiles.");
			return;
		}
		
	}
	
	// add combat vehicle
	
	if (!isArtifactVehicle(vehicleId) && !(isProbeVehicle(vehicleId) && getVehicleDefenseValue(vehicleId) == 1))
	{
		vehiclePad0s.push_back(vehiclePad0);
		
		if (triad == TRIAD_AIR && !tileAirbase)
		{
			airVehiclePad0s.push_back(vehiclePad0);
		}
		else if (isArtilleryVehicle(vehicleId))
		{
			artilleryVehiclePad0s.push_back(vehiclePad0);
			artillery = true;
			targetable = true;
		}
		else
		{
			nonArtilleryVehiclePad0s.push_back(vehiclePad0);
			bombardment = true;
			targetable = true;
		}
		
		// add weight
		
		weight += getVehicleRelativeHealth(vehicleId);
		
	}
	
	// boolean flags
	
	hostile = isHostile(aiFactionId, vehicle->faction_id);
	
	if (!isHostile(aiFactionId, vehicle->faction_id))
	{
		breakTreaty = true;
	}
	
	if (vehicle->faction_id == 0)
	{
		alien = true;
		
		switch (vehicle->unit_id)
		{
		case BSC_MIND_WORMS:
			alienMelee = true;
			alienMindWorms = true;
			break;
		case BSC_SPORE_LAUNCHER:
			alienSporeLauncher = true;
			break;
		case BSC_FUNGAL_TOWER:
			alienFungalTower = true;
			break;
		case BSC_ISLE_OF_THE_DEEP:
		case BSC_SEALURK:
		case BSC_LOCUSTS_OF_CHIRON:
			alienMelee = true;
			break;
		default:
			break;
		}
		
	}
	
	if (isArtifactVehicle(vehicleId))
	{
		artifact = true;
	}
	
	// vehicleSpeed
	
	int vehicleSpeed = getVehicleSpeed(vehicleId);
	if (lowestSpeed == -1 || vehicleSpeed < lowestSpeed)
	{
		lowestSpeed = vehicleSpeed;
	}
	
}

bool EnemyStackInfo::isUnitCanMeleeAttackStack(int unitId, MAP *position) const
{
	UNIT *unit = getUnit(unitId);
	int triad = unit->triad();
	bool ocean = is_ocean(this->tile);

	// melee unit
	
	if (!isMeleeUnit(unitId))
		return false;
	
	// cannot attack needlejet in flight without air superiority
	
	if (this->needlejetInFlight && !isUnitCanAttackNeedlejetInFlight(unitId))
		return false;
	
	// check movement
	
	switch (triad)
	{
	case TRIAD_SEA:
		
		if (unitId == BSC_SEALURK)
		{
			// sealurk can melee attack land
		}
		else
		{
			// sea vehicle cannot attack enemy on land (except sealurk)
			
			if (!ocean)
				return false;
			
		}
		
		break;
		
	case TRIAD_LAND:
		
		if (isUnitHasAbility(unitId, ABL_AMPHIBIOUS))
		{
			// land amphibious vehicle can attack sea base but not open sea
			
			if (ocean && !tileBase)
				return false;
		
		}
		else
		{
			// land non-amphibious vehicle cannot attack enemy on ocean
			
			if (ocean)
				return false;
			
		}
		
		break;

	default:
		
		break;

	}
	
	// check position if given
	
	if (position != nullptr)
	{
		bool positionOcean = is_ocean(position);
		bool positionBase = map_has_item(position, BIT_BASE_IN_TILE);
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			// sea vehicle can attack from ocean or base
			
			if (!positionOcean && !positionBase)
				return false;
			
			break;
			
		case TRIAD_LAND:
			
			if (isUnitHasAbility(unitId, ABL_AMPHIBIOUS))
			{
				// land amphibious vehicle can attack from sea
			}
			else
			{
				// land non-amphibious can attack from land only
				
				if (positionOcean)
					return false;
				
			}
			
			break;

		default:
			
			break;

		}
		
	}
	
	// all checks passed
	
	return true;
	
}

bool EnemyStackInfo::isUnitCanArtilleryAttackStack(int unitId, MAP *position) const
{
	UNIT *unit = getUnit(unitId);
	int triad = unit->triad();
	
	// artillery unit
	
	if (!isArtilleryUnit(unitId))
		return false;
	
	// available attack targets
	
	if (!this->targetable)
		return false;
	
	// check position if given
	
	if (position != nullptr)
	{
		bool positionOcean = is_ocean(position);
		bool positionBase = map_has_item(position, BIT_BASE_IN_TILE);
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			// sea artillery can fire from ocean or base
			
			if (!positionOcean && !positionBase)
				return false;
			
			break;
			
		case TRIAD_LAND:
			
			// land artillery can fire from land or base
			
			if (positionOcean && !positionBase)
				return false;
			
			break;
			
		default:
			
			break;
			
		}
		
	}
	
	// all checks passed
	
	return true;
	
}

void EnemyStackInfo::setUnitOffenseEffect(int unitId, CombatMode combatMode, double effect)
{
	this->offenseEffects.at(getUnitSlotById(unitId)).at(combatMode) = effect;
}

double EnemyStackInfo::getUnitOffenseEffect(int unitId, CombatMode combatMode) const
{
	return this->offenseEffects.at(getUnitSlotById(unitId)).at(combatMode);
}

double EnemyStackInfo::getVehicleOffenseEffect(int vehicleId, CombatMode combatMode) const
{
	return this->getUnitOffenseEffect(getVehicle(vehicleId)->unit_id, combatMode) * getVehicleStrenghtMultiplier(vehicleId);
}

double EnemyStackInfo::getUnitBombardmentEffect(int unitId) const
{
	return this->getUnitOffenseEffect(unitId, CM_BOMBARDMENT);
}

double EnemyStackInfo::getVehicleBombardmentEffect(int vehicleId) const
{
	return this->getUnitBombardmentEffect(getVehicle(vehicleId)->unit_id) * getVehicleMoraleMultiplier(vehicleId);
}

double EnemyStackInfo::getUnitDirectEffect(int unitId) const
{
	return std::max(this->getUnitOffenseEffect(unitId, CM_ARTILLERY_DUEL), this->getUnitOffenseEffect(unitId, CM_MELEE));
}

double EnemyStackInfo::getVehicleDirectEffect(int vehicleId) const
{
	return this->getUnitDirectEffect(getVehicle(vehicleId)->unit_id) * getVehicleStrenghtMultiplier(vehicleId);
}

/**
Estimates total bombardment effect for n-turn bombardment.
*/
double EnemyStackInfo::getTotalBombardmentEffect() const
{
	if (artillery || !bombardment || combinedBombardmentEffect == 0.0)
		return 0.0;
	
	return std::min(maxBombardmentEffect, static_cast<double>(BOMBARDMENT_ROUNDS) * combinedBombardmentEffect);
	
}

/**
Estimates total bombardment effect for n-turn bombardment.
Ratio of bombardment effect to the weight.
*/
double EnemyStackInfo::getTotalBombardmentEffectRatio() const
{
	return getTotalBombardmentEffect() / weight;
}

/**
Computes required superiority melee effect.
*/
double EnemyStackInfo::getRequiredEffect() const
{
	double totalBombardmentEffect = getTotalBombardmentEffect();
	double requiredMeleeEffect = requiredSuperiority * (weight - totalBombardmentEffect + extraWeight);
	return requiredMeleeEffect;
}

/*
Returns total destruction ratio after bombardment if any.
*/
double EnemyStackInfo::getDestructionRatio() const
{
	double totalBombardmentEffect = getTotalBombardmentEffect();
	return combinedDirectEffect / (weight - totalBombardmentEffect + extraWeight);
}

/*
Checks sufficient destruction ratio.
*/
bool EnemyStackInfo::isSufficient(bool desired) const
{
	return getDestructionRatio() >= (desired ? desiredSuperiority : requiredSuperiority);
}


/**
Attempts adding vehicle to stack attackers.
Rejects artillery if provided desired artillery effect is already satisfied.
Rejects melee if provided desired melee effect is already satisfied.
Updates attack parameters.
Returns true if accepted.
*/
bool EnemyStackInfo::addAttacker(IdDoubleValue const &vehicleTravelTime)
{
	int vehicleId = vehicleTravelTime.id;
	
	bool accepted = false;
	
	double bombardmentEffect = getVehicleBombardmentEffect(vehicleId);
	double directEffect = getVehicleDirectEffect(vehicleId);
	
	if (bombardmentEffect > 0.0 && !artillery && bombardment && !bombardmentSufficient)
	{
		combinedBombardmentEffect += bombardmentEffect;
		bombardmentSufficient = static_cast<double>(BOMBARDMENT_ROUNDS) * combinedBombardmentEffect >= maxBombardmentEffect;
		bombardmentVechileTravelTimes.push_back(vehicleTravelTime);
		accepted = true;
	}
	else if (directEffect > 0.0 && !directSufficient)
	{
		combinedDirectEffect += directEffect;
		directSufficient = getDestructionRatio() >= desiredSuperiority;
		directVechileTravelTimes.push_back(vehicleTravelTime);
		accepted = true;
	}
	
	return accepted;
	
}

/**
Computes atttack parameters after all attackers are added.
*/
void EnemyStackInfo::computeAttackParameters()
{
	debug("enemyStack computeAttackParameters %s\n", getLocationString(tile));
	
	// sort direct ascending
	
	std::sort(directVechileTravelTimes.begin(), directVechileTravelTimes.end(), compareIdDoubleValueAscending);
	
	// find a coordinator travel time
	// the latest one to amount to the required superiority
	
	double requiredEffect = getRequiredEffect();
	double accumulatedEffect = 0.0;
	coordinatorTravelTime = INF;
	
	for (IdDoubleValue &vehicleTravelTime : directVechileTravelTimes)
	{
		int vehicleId = vehicleTravelTime.id;
		double travelTime = vehicleTravelTime.value;
		
		double effect = getVehicleDirectEffect(vehicleId);
		accumulatedEffect += effect;
		
		debug
		(
			"\t[%4d] %s"
			" travelTime=%7.2f"
			" requiredEffect=%5.2f"
			" effect=%5.2f"
			" accumulatedEffect=%5.2f"
			"\n"
			, vehicleTravelTime.id, getLocationString(getVehicleMapTile(vehicleTravelTime.id))
			, vehicleTravelTime.value
			, requiredEffect
			, effect
			, accumulatedEffect
		);
		
		if (accumulatedEffect >= requiredEffect)
		{
			coordinatorTravelTime = travelTime;
			break;
		}
		
	}
	
	debug("\tcoordinatorTravelTime=%5.2f\n", coordinatorTravelTime)

	// compute additional weight
	
	if (tileBaseId != -1)
	{
		BASE *base = getBase(tileBaseId);
		int factionId = base->faction_id;
		FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
		
		double scoutPatrolBuildTime = getBaseItemBuildTime(tileBaseId, BSC_SCOUT_PATROL);
		double extraScoutPatrols = scoutPatrolBuildTime <= 0.0 ? 0.0 : coordinatorTravelTime / scoutPatrolBuildTime;
		extraWeight = factionInfo.maxConDefenseValue <= 0 ? INF : extraScoutPatrols / static_cast<double>(factionInfo.maxConDefenseValue);
		
	}
	
	debug("\textraWeight=%5.2f\n", extraWeight);
	
	// recompute destructionRatio
	
	destructionRatio = getDestructionRatio();
	requiredSuperioritySatisfied = destructionRatio >= requiredSuperiority;
	
	debug("\tdestructionRatio=%5.2f requiredSuperioritySatisfied=%d\n", destructionRatio, requiredSuperioritySatisfied);
	
}

// AttackTarget

EnemyStackInfo *AttackTarget::getStack() const
{
	robin_hood::unordered_flat_map<MAP const*, EnemyStackInfo>::iterator stackIterator = aiData.enemyStacks.find(this->tile);

	if (stackIterator == aiData.enemyStacks.end() || stackIterator->second.vehiclePad0s.empty())
		return nullptr;

	return &(stackIterator->second);

}

int AttackTarget::getUnits() const
{
	EnemyStackInfo *stack = this->getStack();

	return (stack == nullptr ? 0 : static_cast<int>(stack->vehiclePad0s.size())) + (this->isBase() ? 1 : 0);

}

double AttackTarget::getDestroyGain() const
{
	EnemyStackInfo *stack = this->getStack();

	if (stack == nullptr)
		return 0.0;
	
	// the sum over the current defenders
	
	double destroyGain = 0.0;
	
	for (int vehiclePad0 : stack->vehiclePad0s)
	{
		int vehicleId = getVehicleIdByPad0(vehiclePad0);
		if (!(vehicleId >= 0 && vehicleId < *VehCount))
			continue;
		
		destroyGain += getVehicleDestructionGain(vehicleId);
		
	}
	
	return destroyGain;

}

/*
A base can be captured only if its owner is hostile and everybody in it is hostile or a pact partner of ours.
Pact units do not hold a base; anybody else who cannot be attacked does.
*/
static bool isBaseCapturable(int baseId)
{
	BASE *base = getBase(baseId);
	
	if (!isHostile(aiFactionId, base->faction_id))
		return false;
	
	int vehicleAtBase = veh_at(base->x, base->y);
	if (vehicleAtBase == -1)
		return true;
	
	for (int vehicleId = veh_top(vehicleAtBase); vehicleId >= 0; vehicleId = Vehs[vehicleId].next_veh_id_stack)
	{
		if (!isHostile(aiFactionId, Vehs[vehicleId].faction_id) && !has_pact(aiFactionId, Vehs[vehicleId].faction_id))
			return false;
	}
	
	return true;
	
}

double AttackTarget::getCaptureGain() const
{
	return this->isBase() && isBaseCapturable(this->baseId) ? aiData.getBaseInfo(this->baseId).captureGain : 0.0;
}

double AttackTarget::getCombatValue() const
{
	return this->getDestroyGain() + conf.ai_combat_attack_priority_base * std::max(0.0, this->getCaptureGain());
}

double AttackTarget::getGain() const
{
	return this->getDestroyGain() + this->getCaptureGain();
}

/*
The defenders the attackers are to destroy: all of them.
A vehicle attacks once per turn and keeps the health left after a won fight, so it takes about 1.5 equal attackers to destroy one defender.
The damage an attack is credited with accounts for that: it needs no safety margin on top.
An empty base needs a single capturer; a guarded one needs none: it is captured only by a vehicle that can do it this turn.
*/
double AttackTarget::getRequiredDamage() const
{
	EnemyStackInfo *stack = this->getStack();

	if (stack == nullptr)
		return this->guarded ? 0.0 : 1.0;

	return static_cast<double>(stack->vehiclePad0s.size());

}

double AttackTarget::getCaptureSlots() const
{
	return this->getStack() != nullptr && this->getCaptureGain() > 0.0 ? 1.0 : 0.0;
}

double AttackTarget::getBaseShare() const
{
	EnemyStackInfo *stack = this->getStack();
	double baseValue = conf.ai_combat_attack_priority_base * std::max(0.0, this->getCaptureGain());

	return stack == nullptr ? baseValue : baseValue / (static_cast<double>(stack->vehiclePad0s.size()) + this->getCaptureSlots());

}

double AttackTarget::getBombardmentDamage() const
{
	EnemyStackInfo *stack = this->getStack();

	return stack == nullptr ? 0.0 : 0.5 * static_cast<double>(stack->vehiclePad0s.size());

}

bool AttackTarget::isUnitCanMeleeAttack(int unitId, MAP *position) const
{
	EnemyStackInfo *stack = this->getStack();

	return stack != nullptr && stack->isUnitCanMeleeAttackStack(unitId, position);

}

bool AttackTarget::isUnitCanArtilleryAttack(int unitId, MAP *position) const
{
	EnemyStackInfo *stack = this->getStack();

	return stack != nullptr && stack->isUnitCanArtilleryAttackStack(unitId, position);

}

bool AttackTarget::isUnitCanCapture(int unitId) const
{
	return this->isBase() && isBaseCapturable(this->baseId) && isUnitCanCaptureBase(unitId, const_cast<MAP *>(this->tile));
}

// TerraformingRequest

TerraformingRequest::TerraformingRequest(MAP *_tile, TERRAFORMING_OPTION const *_option, FormerItem _action, double _incomeGain)
: tile(_tile), option(_option), action(_action), incomeGain(_incomeGain)
{
	this->terraformingTime = Terraform[this->action].rate;
	this->formerGain = getGainIncomeGrowth(this->incomeGain / static_cast<double>(this->terraformingTime));
}

// utility methods

// UnloadRequest

UnloadRequest::UnloadRequest(int _vehicleId, MAP *_destination, MAP *_unboardLocation)
{
	this->vehiclePad0 = getVehicle(_vehicleId)->pad_0;
	this->destination = _destination;
	this->unboardLocation = _unboardLocation;
}

int UnloadRequest::getVehicleId()
{
	return getVehicleIdByPad0(this->vehiclePad0);
}

// TransitRequest

TransitRequest::TransitRequest(int _vehicleId, MAP *_origin, MAP *_destination, double _priority, double _readyTime)
{
	this->vehiclePad0 = getVehicle(_vehicleId)->pad_0;
	this->origin = _origin;
	this->destination = _destination;
	this->priority = _priority;
	this->readyTime = _readyTime;
}

int TransitRequest::getVehicleId()
{
	return getVehicleIdByPad0(this->vehiclePad0);
}

void TransitRequest::setSeaTransportVehicleId(int seaTransportVehicleId)
{
	this->seaTransportVehiclePad0 = getVehicle(seaTransportVehicleId)->pad_0;
}

int TransitRequest::getSeaTransportVehicleId()
{
	return getVehicleIdByPad0(this->seaTransportVehiclePad0);
}

bool TransitRequest::isFulfilled()
{
	return this->seaTransportVehiclePad0 != -1;
}

// TransportControl

void TransportControl::clear()
{
	unloadRequests.clear();
	transitRequests.clear();
	upcomingRequests.clear();
}

void TransportControl::addUnloadRequest(int seaTransportVehicleId, int vehicleId, MAP *destination, MAP *unboardLocation)
{
	VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);
	this->unloadRequests[seaTransportVehicle->pad_0].emplace_back(vehicleId, destination, unboardLocation);
}

/*
Removes the requests of the vehicle: it is not going where it asked to be carried.
*/
void TransportControl::removeVehicleRequests(int vehicleId)
{
	int vehiclePad0 = getVehicle(vehicleId)->pad_0;

	auto isVehicleTransitRequest = [&](TransitRequest const &transitRequest) { return transitRequest.vehiclePad0 == vehiclePad0; };

	this->transitRequests.erase(std::remove_if(this->transitRequests.begin(), this->transitRequests.end(), isVehicleTransitRequest), this->transitRequests.end());
	this->upcomingRequests.erase(std::remove_if(this->upcomingRequests.begin(), this->upcomingRequests.end(), isVehicleTransitRequest), this->upcomingRequests.end());

	for (auto &[seaTransportVehiclePad0, seaTransportUnloadRequests] : this->unloadRequests)
	{
		seaTransportUnloadRequests.erase
		(
			std::remove_if(seaTransportUnloadRequests.begin(), seaTransportUnloadRequests.end(), [&](UnloadRequest const &unloadRequest) { return unloadRequest.vehiclePad0 == vehiclePad0; })
			, seaTransportUnloadRequests.end()
		);
	}

}

std::vector<UnloadRequest> TransportControl::getSeaTransportUnloadRequests(int seaTransportVehicleId)
{
	VEH *seaTransportVehicle = getVehicle(seaTransportVehicleId);
	return this->unloadRequests[seaTransportVehicle->pad_0];
}

bool isWarzone(MAP const *tile)
{
	return aiData.tileInfos.at(tile - *MapTiles).hostileDangerZone;
}

// MutualLoss

void MutualLoss::accumulate(MutualLoss &mutualLoss)
{
	own += mutualLoss.own;
	foe += mutualLoss.foe;
}

bool isVendettaStoppedWith(int enemyFactionId)
{
	return (aiFactionInfo->diplo_status[enemyFactionId] & DIPLO_VENDETTA) != 0 && (aiFaction->diplo_status[enemyFactionId] & DIPLO_VENDETTA) == 0;
}

double getVehicleDestructionGain(int vehicleId)
{
	VEH &vehicle = Vehs[vehicleId];
	
	// a fungal tower does not attack and nobody paid for it, but near a base it blocks its tile and spreads fungus: it is worth a part of the base
	
	if (vehicle.unit_id == BSC_FUNGAL_TOWER)
	{
		bool nearBase = aiData.getVehicleTileInfo(vehicleId).nearestBaseRanges.at(TRIAD_AIR).value <= conf.ai_hunt_radius;
		return nearBase ? conf.ai_combat_fungal_tower_value * aiData.factionInfos.at(aiFactionId).averageBaseValue : 0.0;
	}
	
	double vehicleDestructionGain = aiData.unitDestructionGains.at(vehicle.unit_id);
	
	// increase destruction gain for damaged vehicle preventing it from healing
	
	vehicleDestructionGain *= 1.00 + conf.ai_combat_damage_destruction_value_coefficient * getVehicleRelativeDamage(vehicleId);
	
	// destruction gain is discounted by the travel time to the player base
	
	if (isHostile(aiFactionId, vehicle.faction_id))
	{
		TileInfo &tileInfo = aiData.getVehicleTileInfo(vehicleId);
		
		int baseRange = tileInfo.baseRanges.at(vehicle.triad());
		
		double travelTime = static_cast<double>(baseRange) / static_cast<double>(getVehicleSpeed(vehicleId));
		double travelTimeCoefficient = getBaseThreatTravelTimeCoefficient(travelTime);
		
		vehicleDestructionGain *= travelTimeCoefficient;
		
		// destroying a combat vehicle close to player base also prevents its attacks there
		
		if (isCombatVehicle(vehicleId))
		{
			vehicleDestructionGain *= 1.0 + conf.ai_base_threat_kill_weight * getBaseThreatApproachCoefficient(travelTime);
		}
		
		// alien artillery near a base stays there and destroys the improvements: they are worth a part of the base
		
		if (vehicle.faction_id == 0 && isLandArtilleryVehicle(vehicleId) && tileInfo.nearestBaseRanges.at(TRIAD_AIR).value <= conf.ai_hunt_radius)
		{
			vehicleDestructionGain += conf.ai_combat_alien_artillery_value * aiData.factionInfos.at(aiFactionId).averageBaseValue;
		}
		
	}
	
	return vehicleDestructionGain;
	
}

/*
The chance that our surface unit captures the alien stack instead of fighting it, as the engine rolls it before a melee attack.
A faction with the PLANET bonus of its own surely captures the first unit of a kind, also with less than a full move left.
Otherwise the chance is PLANET / 4 with a full move left, lower when we already have many units of the kind. A stack is tried once.
Fungal towers are not captured.
*/
double getAlienCaptureChance(EnemyStackInfo const &stack, bool fullMove)
{
	if (!stack.alien || stack.alienFungalTower || stack.vehiclePad0s.empty() || aiFaction->SE_planet <= 0)
		return 0.0;

	int vehicleId = getVehicleIdByPad0(stack.vehiclePad0s.front());

	if (vehicleId == -1 || (Vehs[vehicleId].flags & VFLAG_UNK_2000) != 0)
		return 0.0;

	int unitCount = aiFaction->units_active[Vehs[vehicleId].unit_id];

	if (aiFaction->SE_planet_base > 0 && unitCount == 0)
		return 1.0;

	if (!fullMove)
		return 0.0;

	double planetChance = std::min(1.0, static_cast<double>(aiFaction->SE_planet) / 4.0);
	double manyUnitsChance = std::min(1.0, 10.0 * static_cast<double>(unitCount) / static_cast<double>(*CurrentTurn / 5 + 100));

	return planetChance * (1.0 - 0.9 * manyUnitsChance);

}

/*
The value of the alien stack captured: the cost of its units.
*/
double getAlienCaptureValue(EnemyStackInfo const &stack)
{
	double value = 0.0;

	for (int vehiclePad0 : stack.vehiclePad0s)
	{
		int vehicleId = getVehicleIdByPad0(vehiclePad0);

		if (vehicleId != -1)
		{
			value += aiData.unitDestructionGains.at(Vehs[vehicleId].unit_id);
		}

	}

	return value;

}

void clearPlayerFactionReferences()
{
	aiFactionId = -1;
	aiMFaction = nullptr;
	aiFaction = nullptr;
	aiFactionInfo = nullptr;
}

void setPlayerFactionReferences(int factionId)
{
	aiFactionId = factionId;
	aiMFaction = getMFaction(aiFactionId);
	aiFaction = getFaction(aiFactionId);
	aiFactionInfo = &(aiData.factionInfos.at(aiFactionId));
}

void computeUnitDestructionGains()
{
	debug("computeUnitDestructionGains - %s\n", aiMFaction->noun_faction);
	
	for (int unitId = 0; unitId < MaxProtoNum; unitId++)
	{
		UNIT &unit = Units[unitId];
		
		if (!unit.is_active())
		{
			aiData.unitDestructionGains.at(unitId) = 0.0;
			continue;
		}
		
		aiData.unitDestructionGains.at(unitId) = getUnitDestructionGain(unitId);
		
	}
	
//	if constexpr (DEBUG)
//	{
//		for (int unitId = 0; unitId < MaxProtoNum; unitId++)
//		{
//			UNIT *unit = getUnit(unitId);
//			
//			if (!unit->is_active())
//				continue;
//			
//			debug("\t%-32s %7.2f\n", unit->name, aiData.unitDestructionGains.at(unitId));
//			
//		}
//		
//	}
	
}

/*
Returns the vehicle id by its permanent identity or -1 if there is no such vehicle.
veh_kill moves every vehicle after the killed one down by one id: a kill that does not go through the wrapper leaves the map stale.
The entry is checked against the vehicle, and the map is rebuilt if it does not match.
*/
int getVehicleIdByPad0(int pad0)
{
	for (int attempt = 0; attempt < 2; attempt++)
	{
		robin_hood::unordered_flat_map<int, int>::iterator pad0VehicleIdIterator = aiData.pad0VehicleIds.find(pad0);
		
		if (pad0VehicleIdIterator == aiData.pad0VehicleIds.end())
			return -1;
		
		int vehicleId = pad0VehicleIdIterator->second;
		
		if (vehicleId >= 0 && vehicleId < *VehCount && Vehs[vehicleId].pad_0 == pad0)
			return vehicleId;
		
		debug("ERROR: stale vehicle identity map: pad0=%d vehicleId=%d VehCount=%d\n", pad0, vehicleId, *VehCount);
		populateVehiclePad0Map();
		
	}
	
	return -1;
	
}

VEH *getVehicleByPad0(int pad0)
{
	int vehicleId = getVehicleIdByPad0(pad0);
	return vehicleId == -1 ? nullptr : getVehicle(vehicleId);
}

MAP *getClosestPod(int vehicleId)
{
	MAP *closestPod = nullptr;
	double minTravelTime = DBL_MAX;
	
	for (MAP *tile : aiData.pods)
	{
		// pods in nobody's, own or allied territory
		
		if (!isFriendlyTerritory(aiFactionId, tile))
			continue;
		
		// a ship does not enter land: a pod ashore is not for it
		
		if (getVehicle(vehicleId)->triad() == TRIAD_SEA && !is_ocean(tile))
			continue;
		
		// reachable
		
		if (!isVehicleDestinationReachable(vehicleId, tile))
			continue;
		
		// get travel time
		
		double travelTime = getVehicleTravelTime(vehicleId, tile);
		if (travelTime == INF)
			continue;
		
		// update best
		
		if (travelTime < minTravelTime)
		{
			closestPod = tile;
			minTravelTime = travelTime;
		}
		
	}
	
	return closestPod;
	
}

int getFactionMaxConOffenseValue(int factionId)
{
	int bestWeaponOffenseValue = 0;

	for (int unitId : getDesignedFactionUnitIds(factionId, true, true))
	{
		UNIT *unit = &(Units[unitId]);

		// combat

		if (!isCombatUnit(unitId))
			continue;

		// weapon offense value

		int weaponOffenseValue = Weapon[unit->weapon_id].offense_value;

		// update best weapon offense value

		bestWeaponOffenseValue = std::max(bestWeaponOffenseValue, weaponOffenseValue);

	}

	return bestWeaponOffenseValue;

}

int getFactionMaxConDefenseValue(int factionId)
{
	int bestArmorDefenseValue = 0;

	for (int unitId : getDesignedFactionUnitIds(factionId, true, true))
	{
		UNIT *unit = &(Units[unitId]);

		// skip non combat units

		if (!isCombatUnit(unitId))
			continue;

		// get armor defense value

		int armorDefenseValue = Armor[unit->armor_id].defense_value;

		// update best armor defense value

		bestArmorDefenseValue = std::max(bestArmorDefenseValue, armorDefenseValue);

	}

	return bestArmorDefenseValue;

}

bool isWithinAlienArtilleryRange(int vehicleId)
{
	VEH *vehicle = getVehicle(vehicleId);

	for (int otherVehicleId = 0; otherVehicleId < *VehCount; otherVehicleId++)
	{
		VEH *otherVehicle = getVehicle(otherVehicleId);

		if (otherVehicle->faction_id == 0 && otherVehicle->unit_id == BSC_SPORE_LAUNCHER && map_range(vehicle->x, vehicle->y, otherVehicle->x, otherVehicle->y) <= 2)
			return true;

	}

	return false;

}

/*
Checks if faction is enabled to use WTP algorithms.
*/
bool isWtpEnabledFaction(int factionId)
{
	return (factionId != 0 && !is_human(factionId) && thinker_enabled(factionId) && conf.ai_useWTPAlgorithms && conf.wtp_enabled_factions[factionId]);
}

bool compareIdIntValueAscending( IdIntValue &a,  IdIntValue &b)
{
	return a.value < b.value;
}

bool compareMapIntValueAscending( MapIntValue &a,  MapIntValue &b)
{
	return a.value < b.value;
}

bool compareIdIntValueDescending( IdIntValue &a,  IdIntValue &b)
{
	return a.value > b.value;
}

bool compareIdDoubleValueAscending( IdDoubleValue &a,  IdDoubleValue &b)
{
	return a.value < b.value;
}

bool compareIdDoubleValueDescending( IdDoubleValue &a,  IdDoubleValue &b)
{
	return a.value > b.value;
}

bool isOffensiveUnit(int unitId, int factionId)
{
	UNIT *unit = getUnit(unitId);
	int offenseValue = getUnitOffenseValue(unitId);
	
	// non infantry unit is always offensive
	
	if (unit->chassis_id != CHS_INFANTRY)
		return true;
	
	// artillery unit is always offensive
	
	if (isArtilleryUnit(unitId))
		return true;
	
	// psi offense makes it offensive unit
	
	if (offenseValue < 0)
		return true;
	
	// conventional offense should be in higher range of this faction offense
	
	return offenseValue > aiData.factionInfos.at(factionId).maxConOffenseValue / 2;
	
}

bool isOffensiveVehicle(int vehicleId)
{
	return isOffensiveUnit(Vehs[vehicleId].unit_id, Vehs[vehicleId].faction_id);
}

double getExponentialCoefficient(double scale, double value)
{
	return exp(-value / scale);
}

/*
The discount of a value by the time it takes a vehicle to get to its target: the same for a vehicle that exists and for the one the production evaluates.
The time is fractional and counts from the next move: what the vehicle reaches this turn (up to one turn of travel) is not discounted.
*/
double getCombatTravelTimeCoefficient(double travelTime)
{
	return getExponentialCoefficient(conf.ai_combat_travel_time_scale, std::max(0.0, travelTime - 1.0));
}

/*
The discount of a base threat by the time it takes the enemy to get to the base, counted from the next move as above.
*/
double getBaseThreatTravelTimeCoefficient(double travelTime)
{
	return getExponentialCoefficient(conf.ai_base_threat_travel_time_scale, std::max(0.0, travelTime - 1.0));
}

/*
The share of an enemy vehicle at the given approach time counted in the threat to a location.
A vehicle that reaches the location within a turn counts fully: it can attack on its next move.
Beyond a turn the share falls as a power of the approach time: a far vehicle rarely joins the attack on this location,
and one arriving after the first wave meets a healed defender.
*/
double getBaseThreatApproachCoefficient(double approachTime)
{
	return approachTime <= 1.0 ? 1.0 : pow(approachTime, -conf.ai_base_threat_approach_power);
}

/*
The discount of a defender value by the time it takes the defender to get to the location it protects, counted from the next move as above.
Steeper than the combat discount: a defender is wanted near the place it protects, the strike forces relocate over long distances.
*/
double getDefenseTravelTimeCoefficient(double travelTime)
{
	return getExponentialCoefficient(conf.ai_defense_travel_time_scale, std::max(0.0, travelTime - 1.0));
}

/*
Collects the colonies of other factions: they compete with us for the base sites.
*/
std::vector<int> getRivalColonyVehicleIds()
{
	std::vector<int> rivalVehicleIds;

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		int factionId = Vehs[vehicleId].faction_id;

		if (factionId == 0 || factionId == aiFactionId)
			continue;

		if (!isColonyVehicle(vehicleId))
			continue;

		if (getVehicleSpeed(vehicleId) <= 0)
			continue;

		rivalVehicleIds.push_back(vehicleId);

	}

	return rivalVehicleIds;

}

/*
The time the closest rival needs to come within the given range of the tile; negative if it is already closer than that.
Without transports a land vehicle counts on its landmass only.
*/
double getRivalTravelTime(std::vector<int> const &rivalVehicleIds, MAP const *tile, int range, bool transportAllowed)
{
	bool ocean = aiData.getTileInfo(tile).ocean;
	double rivalTravelTime = INF;

	for (int vehicleId : rivalVehicleIds)
	{
		// vehicle of the tile surface

		if ((Vehs[vehicleId].triad() == TRIAD_SEA) != ocean)
			continue;

		if (!transportAllowed && !ocean && !isVehicleSameLandCluster(vehicleId, tile))
			continue;

		double travelTime = getVehicleApproachTime(vehicleId, tile);

		if (travelTime == INF)
			continue;

		rivalTravelTime = std::min(rivalTravelTime, travelTime - static_cast<double>(range) / static_cast<double>(std::max(1, getVehicleSpeed(vehicleId))));

	}

	return rivalTravelTime;

}

/*
A rival colony may claim the base site before we get there: it settles anywhere within the territory range of the site.
The rival claim time is when the closest rival colony comes that close.
A site in our territory is ours, and a site we reach this turn cannot be claimed before us.
A site a land colony needs a sea transport for is never given up: nobody knows who else heads for those shores,
and the transport takes the colony to another site quickly.
*/
bool isBuildSiteRaceLost(MAP const *origin, MAP const *tile, double travelTime, double rivalClaimTime)
{
	if (!aiData.getTileInfo(tile).ocean && !isSameLandCluster(origin, tile))
		return false;

	return tile->owner != aiFactionId && travelTime > 1.0 && travelTime > rivalClaimTime;
}

double getStatisticalBaseSize(double age)
{
	double adjustedAge = std::max(0.0, age - conf.ai_base_size_b);
	double baseSize = std::max(1.0, conf.ai_base_size_a * sqrt(adjustedAge) + conf.ai_base_size_c);
	return baseSize;
}

/*
Estimates base size based on statistics.
*/
double getBaseEstimatedSize(double currentSize, double currentAge, double futureAge)
{
	return currentSize * (getStatisticalBaseSize(futureAge) / getStatisticalBaseSize(currentAge));
}

double getBaseStatisticalWorkerCount(double age)
{
	double adjustedAge = std::max(0.0, age - conf.ai_base_size_b);
	return std::max(1.0, conf.ai_base_size_a * sqrt(adjustedAge) + conf.ai_base_size_c);
}

/*
Estimates base size based on statistics.
*/
double getBaseStatisticalProportionalWorkerCountIncrease(double currentAge, double futureAge)
{
	return getBaseStatisticalWorkerCount(futureAge) / getBaseStatisticalWorkerCount(currentAge);
}

/*
Projects base population in given number of turns.
*/
int getBaseProjectedSize(int baseId, int turns)
{
	BASE *base = &(Bases[baseId]);
	
	int nutrientCostFactor = mod_cost_factor(base->faction_id, RSC_NUTRIENT, baseId);
	int nutrientsAccumulated = base->nutrients_accumulated + base->nutrient_surplus * turns;
	int projectedPopulation = base->pop_size;
	
	while (nutrientsAccumulated >= nutrientCostFactor * (projectedPopulation + 1))
	{
		nutrientsAccumulated -= nutrientCostFactor * (projectedPopulation + 1);
		projectedPopulation++;
	}
	
	// do not go over population limit
	
	int populationLimit = getBasePopulationLimit(baseId);
	projectedPopulation = std::min(projectedPopulation, std::max(static_cast<int>(base->pop_size), populationLimit));
	
	return projectedPopulation;
	
}

/*
Estimates time for base to reach given population size.
*/
int getBaseGrowthTime(int baseId, int targetSize)
{
	BASE *base = &(Bases[baseId]);

	// already reached

	if (base->pop_size >= targetSize)
		return 0;

	// calculate total number of nutrient rows to fill

	int totalNutrientRows = (targetSize + base->pop_size + 1) * (targetSize - base->pop_size) / 2;

	// calculate total number of nutrients

	int totalNutrients = totalNutrientRows * mod_cost_factor(base->faction_id, RSC_NUTRIENT, baseId);

	// calculate time to accumulate these nutrients

	int projectedTime = (totalNutrients + (base->nutrient_surplus - 1)) / std::max(1, base->nutrient_surplus) + (targetSize - base->pop_size);

	return projectedTime;

}

/**
Generic resource weights: general AI decision making.
*/
ResourceWeights getResourceWeights()
{
	return {conf.ai_resource_score_nutrient, conf.ai_resource_score_mineral, conf.ai_resource_score_energy};
}

/**
Terraforming resource weights: the value of former work only.
*/
ResourceWeights getTerraformingResourceWeights()
{
	return {conf.ai_terraforming_nutrientWeight, conf.ai_terraforming_mineralWeight, conf.ai_terraforming_energyWeight};
}

/**
Calculates nutrient + minerals + energy resource score with given weights.
*/
double getResourceScore(ResourceWeights const &weights, double nutrient, double mineral, double energy)
{
	return
		+ weights.nutrient * nutrient
		+ weights.mineral * mineral
		+ weights.energy * energy
	;
}

double getResourceScore(ResourceWeights const &weights, double mineral, double energy)
{
	return getResourceScore(weights, 0, mineral, energy);
}

/**
Calculates nutrient + minerals + energy resource score.
*/
double getResourceScore(double nutrient, double mineral, double energy)
{
	return getResourceScore(getResourceWeights(), nutrient, mineral, energy);
}

/**
Calculates mineral + energy resource score.
*/
double getResourceScore(double mineral, double energy)
{
	return getResourceScore(0, mineral, energy);
}

int getBaseFoundingTurn(int baseId)
{
	BASE *base = getBase(baseId);

	return base->pad_1;

}

/*
Gets base age.
*/
int getBaseAge(int baseId)
{
	return *CurrentTurn - Bases[baseId].pad_1;
}

/*
Estimates base population size growth rate.
*/
double getBaseSizeGrowth(int baseId)
{
	BASE *base = getBase(baseId);
	double age = std::max(10.0, std::max(conf.ai_base_size_b, static_cast<double>(getBaseAge(baseId))));
	double sqrtValue = std::max(1.0, sqrt(age - conf.ai_base_size_b));
	double growthRatio =
		(conf.ai_base_size_a / 2.0 / sqrtValue)
		/
		std::max(1.0, (conf.ai_base_size_a * sqrtValue + conf.ai_base_size_c))
	;

	return growthRatio * base->pop_size;

}

/*
Estimates single action value diminishing with delay.
Example: colony is building a base.
*/
double getBonusDelayEffectCoefficient(double delay)
{
	return exp(- delay / aiData.developmentScale);
}

/*
Estimates multi action value diminishing with delay.
Example: base is building production.
*/
double getBuildTimeEffectCoefficient(double delay)
{
	return 1.0 / (exp(delay / aiData.developmentScale) - 1.0);
}

double getHarmonicMean(std::vector<std::vector<double>> parameters)
{
	int count = 0;
	double reciprocalSum = 0.0;

	for (std::vector<double> &fraction : parameters)
	{
		if (fraction.size() != 2)
			continue;

		double numerator = fraction.at(0);
		double denominator = fraction.at(1);

		if (numerator <= 0.0 || denominator <= 0.0)
			continue;

		double value = numerator / denominator;
		double reciprocal = 1.0 / value;

		count++;
		reciprocalSum += reciprocal;

	}

	if (count == 0)
		return 0.0;

	return 1.0 / (reciprocalSum / static_cast<double>(count));

}

std::vector<MoveAction> getMoveActions(MovementType movementType, MAP *origin, int initialMovementAllowance, bool regardObstacle, bool regardZoc)
{
	robin_hood::unordered_flat_map<int, int> movementAllowances;
	robin_hood::unordered_flat_set<int> openNodes;
	robin_hood::unordered_flat_set<int> newOpenNodes;
	
	// set initial values
	
	int originIndex = origin - *MapTiles;
	
	movementAllowances.emplace(originIndex, initialMovementAllowance);
	openNodes.insert(originIndex);
	
	// iterate locations
	
	while (!openNodes.empty())
	{
		for (int currentTileIndex : openNodes)
		{
			TileInfo &currentTileInfo = aiData.getTileInfo(currentTileIndex);
			int currentMovementAllowance = movementAllowances.at(currentTileIndex);
			
			for (TileTransit &tileTransit : currentTileInfo.tileTransits)
			{
				TileInfo *adjacentTileInfo = tileTransit.tileInfo;
				int adjacentTileIndex = adjacentTileInfo->tile - *MapTiles;
				
				// regard obstacle and ZoC
				
				if (regardObstacle)
				{
					if (adjacentTileInfo->blocks.at(aiFactionId))
						continue;
				}
				
				// regard ZOC
				
				if (regardZoc)
				{
					if (tileTransit.zocs.at(aiFactionId))
						continue;
				}
				
				// hexCost
				
				int hexCost = tileTransit.hexCosts.at(movementType);
				if (hexCost == -1)
					continue;
				
				// allowance change
				
				int adjacentMovementAllowance = std::max(0, currentMovementAllowance - hexCost);
				
				// update best
				
				if (movementAllowances.find(adjacentTileIndex) == movementAllowances.end())
				{
					movementAllowances.emplace(adjacentTileIndex, adjacentMovementAllowance);
				}
				else if (adjacentMovementAllowance > movementAllowances.at(adjacentTileIndex))
				{
					movementAllowances.at(adjacentTileIndex) = adjacentMovementAllowance;
				}
				else
				{
					// not a best path
					continue;
				}
				
				// add open node
				
				if (movementAllowances.at(adjacentTileIndex) > 0)
				{
					newOpenNodes.insert(adjacentTileIndex);
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
	std::vector<MoveAction> moveActions;
	
	for (robin_hood::pair<int, int> movementAllowanceEntry : movementAllowances)
	{
		int tileIndex = movementAllowanceEntry.first;
		int movementAllowance = movementAllowanceEntry.second;
		
		MAP *tile = *MapTiles + tileIndex;
		
		moveActions.push_back({tile, movementAllowance});
		
	}
	
	// The search fills the vector in container order. Sort it, so that the first of equally good actions is the same
	// in every build and the log reads in the same order: most movement points left first, then by tile index.

	std::sort
	(
		moveActions.begin(), moveActions.end(),
		[](MoveAction const &a, MoveAction const &b)
		{
			if (a.remainingMovementPoints != b.remainingMovementPoints)
				return a.remainingMovementPoints > b.remainingMovementPoints;
			return a.destination < b.destination;
		}
	);

	return moveActions;

}

/*
Returns vehicle available move destinations.
Player vehicles subtract current moves spent as they are currently moving.
*/
std::vector<MoveAction> getVehicleMoveActions(int vehicleId, bool regardObstacle)
{
	Profiling::start("- getVehicleMoveActions");
	
	VEH *vehicle = getVehicle(vehicleId);
	MAP *vehicleTile = getVehicleMapTile(vehicleId);
	MovementType movementType = getVehicleMovementType(vehicleId);
	int movementAllowance = getVehicleMaxMoves(vehicleId) - (vehicle->faction_id == aiFactionId ? vehicle->moves_spent : 0);
	bool regardZoc = regardObstacle ? isVehicleZocRestricted(vehicleId) : false;
	
	std::vector<MoveAction> moveActions = getMoveActions(movementType, vehicleTile, movementAllowance, regardObstacle, regardZoc);
	
	Profiling::stop("- getVehicleMoveActions");
	
	return moveActions;
	
}

/*
Searches for potentially enemy attackable locations.
*/
robin_hood::unordered_flat_map<MAP *, double> getPotentialMeleeAttackTargets(int vehicleId)
{
	robin_hood::unordered_flat_map<MAP *, double> attackTargets;
	
	// melee vehicle
	
	if (!isMeleeVehicle(vehicleId))
		return attackTargets;
	
	// explore reachable locations
	
	Profiling::start("- getPotentialMeleeAttackTargets");
	for (AttackAction &attackAction : getMeleeAttackActions(vehicleId, false, false))
	{
		MAP *target = attackAction.target;
		double hastyCoefficient = attackAction.hastyCoefficient;
		
		// add action
		
		if (attackTargets.find(target) == attackTargets.end())
		{
			attackTargets.emplace(target, hastyCoefficient);
		}
		else if (hastyCoefficient > attackTargets.at(target))
		{
			attackTargets.at(target) = hastyCoefficient;
		}
		
	}
	Profiling::stop("- getPotentialMeleeAttackTargets");
	
	return attackTargets;
	
}

/*
Searches for potentially attackable locations.
Path search excludes hostile vehicles.
*/
robin_hood::unordered_flat_map<MAP *, double> getPotentialArtilleryAttackTargets(int vehicleId)
{
	robin_hood::unordered_flat_map<MAP *, double> attackTargets;
	
	// artillery vehicle
	
	if (!isArtilleryVehicle(vehicleId))
		return attackTargets;
	
	// explore reachable locations
	
	Profiling::start("- getPotentialArtilleryAttackTargets");
	for (AttackAction &attackAction : getArtilleryAttackActions(vehicleId, false, false))
	{
		MAP *target = attackAction.target;
		
		// add action
		
		if (attackTargets.find(target) == attackTargets.end())
		{
			attackTargets.emplace(target, 1.0);
		}
		
	}
	Profiling::stop("- getPotentialArtilleryAttackTargets");
	
	return attackTargets;
	
}

/*
Searches for locations vehicle can melee attack at.
targetFilter, if given, limits the targets to its tiles.
*/
std::vector<AttackAction> getMeleeAttackActions(int vehicleId, bool regardObstacle, bool requireEnemy, robin_hood::unordered_flat_set<MAP const *> const *targetFilter)
{
	std::vector<AttackAction> attackActions;
	
	// melee vehicle
	
	if (!isMeleeVehicle(vehicleId))
		return attackActions;
	
	// explore reachable locations
	
	Profiling::start("- getMeleeAttackActions - getVehicleReachableLocations");
	for (MoveAction &moveAction : getVehicleMoveActions(vehicleId, regardObstacle))
	{
		MAP *tile = moveAction.destination;
		int remainingMovementPoints = moveAction.remainingMovementPoints;
		
		// need movement points to attack
		
		if (remainingMovementPoints <= 0)
			continue;
		
		double hastyCoefficient =
			remainingMovementPoints >= Rules->move_rate_roads ?
				1.0
				:
				static_cast<double>(remainingMovementPoints) / static_cast<double>(Rules->move_rate_roads)
		;
		
		// explore adjacent tiles
		
		for (TileTransit &tileTransit : aiData.getTileInfo(tile).tileTransits)
		{
			MAP *targetTile = tileTransit.tileInfo->tile;
			
			// enemy in tile if required
			
			if (requireEnemy && !aiData.hasEnemyStack(targetTile))
				continue;
			
			if (targetFilter != nullptr && !targetFilter->contains(targetTile))
				continue;
			
			// can melee attack tile
			
			if (!isVehicleCanMeleeAttack(vehicleId, tile, targetTile))
				continue;
			
			// add action
			
			attackActions.push_back({tile, targetTile, hastyCoefficient, remainingMovementPoints});
			
		}
		
	}
	Profiling::stop("- getMeleeAttackActions - getVehicleReachableLocations");
	
	return attackActions;
	
}

/**
Searches for locations vehicle can artillery attack at.
targetFilter, if given, limits the targets to its tiles.
*/
std::vector<AttackAction> getArtilleryAttackActions(int vehicleId, bool regardObstacle, bool requireEnemy, robin_hood::unordered_flat_set<MAP const *> const *targetFilter)
{
	std::vector<AttackAction> attackActions;
	
	// artillery vehicle
	
	if (!isArtilleryVehicle(vehicleId))
		return attackActions;
	
	// explore reachable locations
	
	Profiling::start("- getArtilleryAttackActions - getVehicleReachableLocations");
	for (MoveAction &moveAction : getVehicleMoveActions(vehicleId, regardObstacle))
	{
		MAP *tile = moveAction.destination;
		int remainingMovementPoints = moveAction.remainingMovementPoints;
		
		TileInfo &tileInfo = aiData.getTileInfo(tile);
		
		// need movement points to attack
		
		if (remainingMovementPoints <= 0)
			continue;
		
		// explore artillery tiles
		
		for (TileInfo *targetTileInfo : tileInfo.range2NoCenterTileInfos)
		{
			MAP *targetTile = targetTileInfo->tile;
			
			// enemy in tile if required
			
			if (requireEnemy && !aiData.hasEnemyStack(targetTile))
				continue;
			
			if (targetFilter != nullptr && !targetFilter->contains(targetTile))
				continue;
			
			// add action
			
			attackActions.push_back({tile, targetTile, 1.0, remainingMovementPoints});
			
		}
		
	}
	Profiling::stop("- getArtilleryAttackActions - getVehicleReachableLocations");
	
	return attackActions;
	
}

/**
Searches for locations vehicle can melee attack at.
*/
robin_hood::unordered_flat_map<int, double> getMeleeAttackLocations(int vehicleId)
{
	Profiling::start("- getMeleeAttackLocations");
	
	VEH &vehicle = Vehs[vehicleId];
	int vehicleTileIndex = getVehicleMapTileIndex(vehicleId);
	int factionId = vehicle.faction_id;
	int unitId = vehicle.unit_id;
	int movementAllowance = getVehicleMaxMoves(vehicleId) - (factionId == aiFactionId ? vehicle.moves_spent : 0);
	MovementType movementType = getUnitMovementType(factionId, unitId);
	
	robin_hood::unordered_flat_map<int, int> moveLocations;
	robin_hood::unordered_flat_map<int, double> attackLocations;
	
	// melee vehicle
	
	if (!isMeleeVehicle(vehicleId))
	{
		Profiling::stop("- getMeleeAttackLocations");
		return attackLocations;
	}
	
	// not on transport
	
	if (isVehicleOnTransport(vehicleId))
	{
		Profiling::stop("- getArtilleryAttackLocations");
		return attackLocations;
	}
	
	// has moves
	
	if (movementAllowance <= 0)
	{
		Profiling::stop("- getMeleeAttackLocations");
		return attackLocations;
	}
	
	// explore reachable locations
	
	robin_hood::unordered_flat_set<int> openNodes;
	robin_hood::unordered_flat_set<int> newOpenNodes;
	
	moveLocations.emplace(vehicleTileIndex, movementAllowance);
	openNodes.insert(vehicleTileIndex);
	
	while (!openNodes.empty())
	{
		for (int currentTileIndex : openNodes)
		{
			MAP *currentTile = *MapTiles + currentTileIndex;
			TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
			int currentTileMovementAllowance = moveLocations.at(currentTileIndex);
			
			// iterate adjacent tiles
			
			for (TileTransit &tileTransit : currentTileInfo.tileTransits)
			{
				TileInfo &adjacentTileInfo = *(tileTransit.tileInfo);
				int adjacentTileIndex = adjacentTileInfo.index;
				MAP *adjacentTile = *MapTiles + adjacentTileIndex;
				
				// not blocked
				
				if (adjacentTileInfo.blocks.at(vehicle.faction_id))
					continue;
				
				// hexCost
				
				int hexCost = tileTransit.hexCosts.at(movementType);
				if (hexCost == -1)
					continue;
				
				// new movementAllowance
				
				int adjacentTileMovementAllowance = currentTileMovementAllowance - hexCost;
				
				// update value
				
				if (moveLocations.find(adjacentTileIndex) == moveLocations.end() || adjacentTileMovementAllowance > moveLocations.at(adjacentTileIndex))
				{
					moveLocations[adjacentTileIndex] = adjacentTileMovementAllowance;
					
					if (adjacentTileMovementAllowance > 0)
					{
						newOpenNodes.insert(adjacentTileIndex);
					}
					
				}
				
				// can melee attack
				
				if (!isVehicleCanMeleeAttack(vehicleId, currentTile, adjacentTile))
					continue;
				
				// update attack
				
				double hastyCoefficient = currentTileMovementAllowance >= Rules->move_rate_roads ? 1.0 : static_cast<double>(currentTileMovementAllowance) / static_cast<double>(Rules->move_rate_roads);
				if (attackLocations.find(adjacentTileIndex) == attackLocations.end() || hastyCoefficient > attackLocations.at(adjacentTileIndex))
				{
					attackLocations[adjacentTileIndex] = hastyCoefficient;
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
	Profiling::stop("- getMeleeAttackLocations");
	return attackLocations;
	
}

/**
Searches for locations vehicle can melee attack at.
*/
robin_hood::unordered_flat_set<int> getArtilleryAttackLocations(int vehicleId)
{
	Profiling::start("- getArtilleryAttackLocations");
	
	VEH &vehicle = Vehs[vehicleId];
	int vehicleTileIndex = getVehicleMapTileIndex(vehicleId);
	int factionId = vehicle.faction_id;
	int unitId = vehicle.unit_id;
	int movementAllowance = getVehicleMaxMoves(vehicleId) - (factionId == aiFactionId ? vehicle.moves_spent : 0);
	MovementType movementType = getUnitMovementType(factionId, unitId);
	
	robin_hood::unordered_flat_map<int, int> moveLocations;
	robin_hood::unordered_flat_set<int> attackLocations;
	
	// artillery vehicle
	
	if (!isArtilleryVehicle(vehicleId))
	{
		Profiling::stop("- getArtilleryAttackLocations");
		return attackLocations;
	}
	
	// not on transport
	
	if (isVehicleOnTransport(vehicleId))
	{
		Profiling::stop("- getArtilleryAttackLocations");
		return attackLocations;
	}
	
	// has moves
	
	if (movementAllowance <= 0)
	{
		Profiling::stop("- getArtilleryAttackLocations");
		return attackLocations;
	}
	
	// explore reachable locations
	
	robin_hood::unordered_flat_set<int> openNodes;
	robin_hood::unordered_flat_set<int> newOpenNodes;
	
	moveLocations.emplace(vehicleTileIndex, movementAllowance);
	openNodes.insert(vehicleTileIndex);
	
	while (!openNodes.empty())
	{
		for (int currentTileIndex : openNodes)
		{
			MAP *currentTile = *MapTiles + currentTileIndex;
			TileInfo &currentTileInfo = aiData.tileInfos.at(currentTileIndex);
			int currentTileMovementAllowance = moveLocations.at(currentTileIndex);
			
			// update attack
			
			for (MAP *artilleryRangeTile : getRangeTiles(currentTile, Rules->artillery_max_rng, false))
			{
				int artilleryRangeTileIndex = artilleryRangeTile - *MapTiles;
				attackLocations.insert(artilleryRangeTileIndex);
			}
			
			// iterate adjacent tiles
			
			for (TileTransit &tileTransit : currentTileInfo.tileTransits)
			{
				TileInfo &adjacentTileInfo = *(tileTransit.tileInfo);
				int adjacentTileIndex = adjacentTileInfo.index;
				
				// not blocked
				
				if (adjacentTileInfo.blocks.at(vehicle.faction_id))
					continue;
				
				// hexCost
				
				int hexCost = tileTransit.hexCosts.at(movementType);
				if (hexCost == -1)
					continue;
				
				// new movementAllowance
				
				int adjacentTileMovementAllowance = currentTileMovementAllowance - hexCost;
				
				// update value
				
				if (moveLocations.find(adjacentTileIndex) == moveLocations.end() || adjacentTileMovementAllowance > moveLocations.at(adjacentTileIndex))
				{
					moveLocations[adjacentTileIndex] = adjacentTileMovementAllowance;
					
					if (adjacentTileMovementAllowance > 0)
					{
						newOpenNodes.insert(adjacentTileIndex);
					}
					
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
	Profiling::stop("- getArtilleryAttackLocations");
	return attackLocations;
	
}

/*
Disband unit to reduce support burden.
*/
void disbandOrversupportedVehicles(int factionId)
{
	debug("disbandOrversupportedVehicles - %s\n", MFactions[aiFactionId].noun_faction);

	// oversupported bases delete outside units then inside

	int sePolice = getFaction(aiFactionId)->SE_police_pending;
	int warWearinessLimit = (sePolice <= -4 ? 0 : (sePolice == -3 ? 1 : -1));

	std::vector<int> killVehicleIds;

	if (warWearinessLimit != -1)
	{
		debug("\tremove war weariness units outside\n");

		robin_hood::unordered_flat_map<int, std::vector<int>> outsideVehicles;

		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);
			int triad = vehicle->triad();
			MAP *vehicleTile = getVehicleMapTile(vehicleId);

			if (vehicle->faction_id != factionId)
				continue;

			if (!isCombatVehicle(vehicleId))
				continue;

			if (vehicle->home_base_id == -1)
				continue;

			BASE *base = getBase(vehicle->home_base_id);

			if ((triad == TRIAD_AIR || vehicleTile->owner != aiFactionId) && base->pop_size < 5)
			{
				outsideVehicles[vehicle->home_base_id].push_back(vehicleId);
				debug("\t\toutsideVehicles: %s\n", getLocationString(vehicleTile));
			}

		}

		for (robin_hood::pair<int, std::vector<int>> &outsideVehicleEntry : outsideVehicles)
		{
			std::vector<int> &baseOutsideVehicles = outsideVehicleEntry.second;

			for (unsigned int i = 0; i < baseOutsideVehicles.size() - warWearinessLimit; i++)
			{
				int vehicleId = baseOutsideVehicles.at(i);

				killVehicleIds.push_back(vehicleId);
				debug
				(
					"\t\t[%4d] %s : %-25s\n"
					, vehicleId, getLocationString(getVehicleMapTile(vehicleId)), getBase(getVehicle(vehicleId)->home_base_id)->name
				);

			}

		}

	}

	std::sort(killVehicleIds.begin(), killVehicleIds.end(), std::greater<int>());

	for (int vehicleId : killVehicleIds)
	{
		mod_veh_kill(vehicleId);
	}

}

/*
Disband unneeded vehicles.
*/
void disbandUnneededVehicles()
{
	debug("disbandUnneededVehicles - %s\n", MFactions[aiFactionId].noun_faction);

	// ship without task in internal sea

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		MAP *vehicleTile = getVehicleMapTile(vehicleId);

		if (vehicleTile == nullptr)
			continue;

		int triad = vehicle->triad();

		// ours

		if (vehicle->faction_id != aiFactionId)
			continue;

		// combat

		if (!isCombatVehicle(vehicleId))
			continue;

		// ship

		if (triad != TRIAD_SEA)
			continue;

		// does not have task

		if (hasBeenTasked(vehicleId))
			continue;

		// internal sea

		if (isSharedSea(vehicleTile))
			continue;

		// disband

		mod_veh_kill(vehicleId);

	}

}

/*
Disbands sea transports when our land vehicles cannot need that many any more.
The needed fleet does not come from the requests of this turn but from the number of land vehicles away from our main land, which changes slowly:
the traffic follows them and hardly depends on the number of vehicles at the main land.
One transport is always kept, the others are to carry each of these vehicles once in ai_transport_crossing_interval turns.
The traffic generally grows, so this is cautious: one transport per sea at most, and only every ai_transport_disband_interval turns.
A transport with passengers, or sent to load or unload them, stays.
Runs after the movement: the tasks are known and the next turn sees the smaller fleet.
*/
void disbandExcessSeaTransports()
{
	debug("disbandExcessSeaTransports - %s\n", MFactions[aiFactionId].noun_faction);

	if ((*CurrentTurn + aiFactionId) % std::max(1, conf.ai_transport_disband_interval) != 0)
		return;

	if (aiFactionInfo->bestSeaTransportUnitId == -1)
		return;

	double speed = static_cast<double>(std::max(1, aiFactionInfo->bestSeaTransportUnitSpeed));
	double capacity = static_cast<double>(std::max(1, aiFactionInfo->bestSeaTransportUnitCapacity));

	std::map<int, int> transportCounts;
	std::map<int, int> idleTransportPad0s;

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		if (Vehs[vehicleId].faction_id != aiFactionId || !isSeaTransportVehicle(vehicleId))
			continue;

		int seaCluster = getSeaCluster(getVehicleMapTile(vehicleId));
		transportCounts[seaCluster]++;

		if (getTransportUsedCapacity(vehicleId) > 0)
			continue;

		Task *task = getTask(vehicleId);

		if (task != nullptr && (task->type == TT_LOAD || task->type == TT_UNLOAD))
			continue;

		idleTransportPad0s.emplace(seaCluster, Vehs[vehicleId].pad_0);

	}

	for (auto const &[seaCluster, idleTransportPad0] : idleTransportPad0s)
	{
		SeaTransportInfo sea = getSeaTransportInfo(seaCluster);

		double roundTripTime = sqrt(static_cast<double>(sea.size)) / speed;
		double crossingCount = static_cast<double>(sea.awayVehicleCount) / std::max(1.0, conf.ai_transport_crossing_interval);
		int neededTransportCount = 1 + static_cast<int>(ceil(crossingCount * roundTripTime / capacity));

		debug("\tsea %d: transports=%2d needed=%2d awayVehicles=%3d roundTripTime=%5.1f\n", seaCluster, transportCounts[seaCluster], neededTransportCount, sea.awayVehicleCount, roundTripTime);

		if (transportCounts[seaCluster] <= neededTransportCount)
			continue;

		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			if (Vehs[vehicleId].faction_id == aiFactionId && Vehs[vehicleId].pad_0 == idleTransportPad0)
			{
				debug("\t\tdisband [%4d] %s\n", vehicleId, getLocationString(getVehicleMapTile(vehicleId)));
				mod_veh_kill(vehicleId);
				break;
			}

		}

	}

}

/**
Checks if unit can capture given base in general.
Follows the conquer rules of order_veh (veh_action.cpp) for a base of another faction:
- a unit without offense cannot capture (not a combat unit)
- an air unit with range cannot capture (needlejet, copter, missile)
- a sea unit captures only a sea base
- a land unit captures only a land base: the amphibious ability is not used, all land units are treated as not amphibious
*/
bool isUnitCanCaptureBase(int unitId, MAP *baseTile)
{
	UNIT *unit = getUnit(unitId);
	int triad = unit->triad();
	bool baseTileOcean = is_ocean(baseTile);
	
	// combat unit
	
	if (!isCombatUnit(unitId))
		return false;
	
	switch (triad)
	{
	case TRIAD_AIR:
		
		// air unit with range cannot capture base
		
		if (unit->range() != 0)
			return false;
		
		break;
	
	case TRIAD_SEA:
		
		// sea unit can capture only sea base
		
		if (!baseTileOcean)
			return false;
		
		break;
		
	case TRIAD_LAND:
		
		// land unit can capture only land base
		
		if (baseTileOcean)
			return false;
		
		break;
		
	default:
		
		break;

	}
	
	// all checks passed
	
	return true;
	
}

/**
Estimates unit combined cost and support.
- mineral row = 10
- combat unit lives 40 turns
*/
int getCombatUnitTrueCost(int unitId)
{
	return 10 * Units[unitId].cost + 40 * getUnitSupport(unitId);
}

int getCombatVehicleTrueCost(int vehicleId)
{
	return getCombatUnitTrueCost(Vehs[vehicleId].unit_id);
}

/**
Computes economical effect by given standard parameters.
delay:			how far from now the effect begins.
bonus:			one time economical bonus.
income:			income per turn.
incomeGrowth:	income growth per turn.
incomeGrowth2:	income growth growth per turn.
*/
double getGain(double bonus, double income, double incomeGrowth, double incomeGrowth2)
{
	double scale = aiData.developmentScale;
	return (bonus + income * scale + incomeGrowth * scale * scale + incomeGrowth2 * 2 * scale * scale * scale) / scale;
}

/**
Computes delayed gain.
gain:			economical gain without delay.
delay:			how far from now the effect begins.
*/
double getGainDelay(double gain, double delay)
{
	double scale = aiData.developmentScale;
	return exp(- delay / scale) * gain;
}

/**
Computes time interval gain.
gain:			economical gain without delay and lasting forever.
beginTime:		how far from now the effect begins.
endTime:		how far from now the effect ends.
*/
double getGainTimeInterval(double gain, double beginTime, double endTime)
{
	double scale = aiData.developmentScale;
	return (exp(- beginTime / scale) - exp(- endTime / scale)) * gain;
}

/**
Computes repetitive gain.
probability - the probability gain will be repeated next time
period - repetition period
*/
double getGainRepetion(double gain, double probability, double period)
{
//	period = std::max(1.0, period);
	double scale = aiData.developmentScale;
	return exp(- period / scale) / (1.0 - probability * exp(- period / scale)) * gain;
}

/**
Computes one time bonus gain.
*/
double getGainBonus(double bonus)
{
	double scale = aiData.developmentScale;
	return bonus / scale;
}

/**
Computes steady income gain.
*/
double getGainIncome(double income)
{
	return income;
}

/**
Computes linear income growth gain.
*/
double getGainIncomeGrowth(double incomeGrowth)
{
	double scale = aiData.developmentScale;
	return incomeGrowth * scale;
}

/**
Computes quadradic income growth gain.
*/
double getGainIncomeGrowth2(double incomeGrowth)
{
	double scale = aiData.developmentScale;
	return incomeGrowth * 2 * scale * scale;
}

/**
Computes base summary resource score before unit support is subtracted.
Citizens produce the whole mineral intake. Unit support is paid whatever they do, so it is not part of what they are worth.
*/
double getBaseIncome(int baseId)
{
	return getBaseIncome(baseId, getResourceWeights());
}

/**
Computes base summary resource score with given weights.
*/
double getBaseIncome(int baseId, ResourceWeights const &weights)
{
	BASE *base = getBase(baseId);
	return getResourceScore(weights, base->mineral_intake_2, base->economy_total + base->labs_total);
}

/**
Computes average base citizen income before unit support is subtracted.
The base square yields without a citizen, so its share of the intake is not part of what the citizens are worth.
*/
double getBaseCitizenIncome(int baseId)
{
	BASE *base = getBase(baseId);
	ResourceYield baseSquareYield = getTileResourceYield(getBaseMapTile(baseId), baseId);
	
	auto getCitizenShare = [](double baseSquareIntake, double intake) { return intake <= 0.0 ? 0.0 : std::clamp(1.0 - baseSquareIntake / intake, 0.0, 1.0); };
	double mineralIncome = base->mineral_intake_2 * getCitizenShare(baseSquareYield.mineral, base->mineral_intake);
	double energyIncome = (base->economy_total + base->labs_total) * getCitizenShare(baseSquareYield.energy, base->energy_intake);
	
	return getResourceScore(mineralIncome, energyIncome) / static_cast<double>(base->pop_size);
	
}

/**
Mean base income.
*/
double getMeanBaseIncome(double age)
{
	return
		getResourceScore
		(
			conf.ai_base_mineral_intake2_a * age + conf.ai_base_mineral_intake2_b,
			conf.ai_base_budget_intake2_a * age * age + conf.ai_base_budget_intake2_b * age + conf.ai_base_budget_intake2_c
		)
	;
}

/**
Estimates average new base gain from current age to eternity.
*/
double getMeanBaseGain(double age)
{
	return
		// mineral intake 2
		+ getGain
			(
				0.0,
				getResourceScore(conf.ai_base_mineral_intake2_a * age + conf.ai_base_mineral_intake2_b, 0.0),
				getResourceScore(conf.ai_base_mineral_intake2_a, 0.0),
				0.0
			)
		// budget intake 2
		+ getGain
			(
				0.0,
				getResourceScore(0.0, conf.ai_base_budget_intake2_a * age * age + conf.ai_base_budget_intake2_b * age + conf.ai_base_budget_intake2_c),
				getResourceScore(0.0, conf.ai_base_budget_intake2_a * 2 * age + conf.ai_base_budget_intake2_b),
				getResourceScore(0.0, conf.ai_base_budget_intake2_a)
			)
	;
}

/**
Estimates expected new base gain from inception to eternity.
*/
double getNewBaseGain()
{
	return getMeanBaseGain(0);
}

/**
Estimates expected colony gain accounting for travel time and colony maintenance.
*/
double getLandColonyGain()
{
	return getGainDelay(getNewBaseGain(), AVERAGE_LAND_COLONY_TRAVEL_TIME) + getGainTimeInterval(getGainIncome(getResourceScore(-1.0, 0.0)), 0.0, AVERAGE_LAND_COLONY_TRAVEL_TIME);
}

/**
Computes expected base gain adjusting for current base income.
*/
double getBaseGain(int  popSize, int  nutrientCostFactor, Resource  &baseIntake2)
{
	return getBaseGain(popSize, nutrientCostFactor, baseIntake2, getResourceWeights());
}

/**
Computes expected base gain adjusting for current base income with given resource weights.
*/
double getBaseGain(int  popSize, int  nutrientCostFactor, Resource  &baseIntake2, ResourceWeights const &weights)
{
	// gain

	double income = getResourceScore(weights, baseIntake2.mineral, baseIntake2.energy);
	double incomeGain = getGainIncome(income);

	double averageCitizenIncome = getResourceScore(weights, aiData.averageCitizenMineralIntake2, aiData.averageCitizenEconomyIntake2 + aiData.averageCitizenLabsIntake2);
	double popualtionGrowth = baseIntake2.nutrient / static_cast<double>(nutrientCostFactor * (1 + popSize));
	double incomeGrowth = averageCitizenIncome * popualtionGrowth;
	double incomeGrowthGain = getGainIncomeGrowth(incomeGrowth);
	
	double gain =
		+ incomeGain
		+ incomeGrowthGain
	;
	
//	if (DEBUG)
//	{
//		debug
//		(
//			"getBaseGain(popSize=%2d, nutrientCostFactor=%2d, baseIntake2=%f,%f,%f)\n"
//			, popSize, nutrientCostFactor, baseIntake2.nutrient, baseIntake2.mineral, baseIntake2.energy
//		);
//		
//		debug
//		(
//			"\tincome=%5.2f"
//			" incomeGain=%5.2f"
//			" averageCitizenResourceIncome=%5.2f"
//			" popualtionGrowth=%5.2f"
//			" incomeGrowth=%5.2f"
//			" incomeGrowthGain=%5.2f"
//			" gain=%5.2f"
//			"\n"
//			, income
//			, incomeGain
//			, aiData.averageCitizenResourceIncome
//			, popualtionGrowth
//			, incomeGrowth
//			, incomeGrowthGain
//			, gain
//		);
//		
//	}
	
	return gain;
	
}

double getBaseGain(int  baseId, Resource baseIntake2)
{
	return getBaseGain(baseId, baseIntake2, getResourceWeights());
}

double getBaseGain(int  baseId, Resource baseIntake2, ResourceWeights const &weights)
{
	BASE *base = getBase(baseId);
	int nutrientCostFactor = mod_cost_factor(aiFactionId, RSC_NUTRIENT, baseId);

	return getBaseGain(base->pop_size, nutrientCostFactor, baseIntake2, weights);

}

/**
Computes expected base gain adjusting for current base income.
*/
double getBaseGain(int  baseId)
{
	BASE *base = getBase(baseId);
	int nutrientCostFactor = mod_cost_factor(aiFactionId, RSC_NUTRIENT, baseId);
	Resource baseIntake2 = getBaseResourceIntake2(baseId);
	
	return getBaseGain(base->pop_size, nutrientCostFactor, baseIntake2);
	
}

/**
Computes strategic base value: what keeping or losing the base is worth, as a gain.
It is built on what the base has accumulated: citizens, facilities and projects.
The yield is not a part of it: it jumps when workers are relocated.
*/
double getBaseValue(int  baseId)
{
	BASE *base = getBase(baseId);
	
	// invested minerals
	// facilities granted by projects are not counted: they were not built here
	
	double mineralCost = 0.0;
	
	for (int facilityId = 1; facilityId <= Fac_ID_Last; facilityId++)
	{
		if (has_fac_built(static_cast<FacilityId>(facilityId), baseId))
		{
			mineralCost += Rules->mineral_cost_multi * getFacility(facilityId)->cost;
		}
		
	}
	
	for (int projectFacilityId : getBaseProjects(baseId))
	{
		mineralCost += PROJECT_VALUE_MULTIPLIER * Rules->mineral_cost_multi * getFacility(projectFacilityId)->cost;
	}
	
	return BASE_VALUE_CONSTANT + BASE_VALUE_CITIZEN * base->pop_size + getGainBonus(getResourceScore(mineralCost, 0.0));
	
}

/**
Computes expected base improvement gain adjusting for current base income.
Compares the mean base gain adjusted for current age with same but with improved growth.
*/
double getBaseImprovementGain(int baseId, Resource const &oldBaseIntake2, Resource const &newBaseIntake2)
{
	return getBaseImprovementGain(baseId, oldBaseIntake2, newBaseIntake2, getResourceWeights());
}

double getBaseImprovementGain(int baseId, Resource const &oldBaseIntake2, Resource const &newBaseIntake2, ResourceWeights const &weights)
{
	double oldGain = getBaseGain(baseId, oldBaseIntake2, weights);
	double newGain = getBaseGain(baseId, newBaseIntake2, weights);
	
	double improvementGain = newGain - oldGain;
	
	return improvementGain;
	
}

COMBAT_TYPE getWeaponType(int vehicleId)
{
	return (getVehicleOffenseValue(vehicleId) < 0 ? CT_PSI : CT_CON);
}

COMBAT_TYPE getArmorType(int vehicleId)
{
	return (getVehicleDefenseValue(vehicleId) < 0 ? CT_PSI : CT_CON);
}

CombatStrength getMeleeAttackCombatStrength(int vehicleId)
{
	COMBAT_TYPE attackerCOMBAT_TYPE = getWeaponType(vehicleId);
	
	CombatStrength combatStrength;
	
	// melee capable vehicle
	
	if (!isMeleeVehicle(vehicleId))
		return combatStrength;
		
	switch (attackerCOMBAT_TYPE)
	{
	case CT_PSI:
		
		{
			double psiOffenseStrength = getVehiclePsiOffenseStrength(vehicleId);
			
			// psi combat agains any armor
			
			combatStrength.values.at(CT_PSI).at(CT_PSI) = psiOffenseStrength;
			combatStrength.values.at(CT_PSI).at(CT_CON) = psiOffenseStrength;
			
		}
		
		break;
		
		
	case CT_CON:
		
		{
			double psiOffenseStrength = getVehiclePsiOffenseStrength(vehicleId);
			double conOffenseStrength = getVehicleConOffenseStrength(vehicleId);
			
			// psi combat agains psi armor
			// con combat agains con armor
			
			combatStrength.values.at(CT_CON).at(CT_PSI) = psiOffenseStrength;
			combatStrength.values.at(CT_CON).at(CT_CON) = conOffenseStrength;
			
		}
		
		break;
		
	default:
		
		break;
		
	}
	
	return combatStrength;
	
}

/*
Unit can attack enemy at the tile.
*/
bool isUnitCanMeleeAttack(int factionId, int unitId, MAP const *position, MAP const *target)
{
	UNIT *unit = getUnit(unitId);
	int triad = unit->triad();
	
	// non melee unit cannot melee attack
	
	if (!isMeleeUnit(unitId))
		return false;
	
	// check position if provided
	
	if (position != nullptr)
	{
		TileInfo &positionTileInfo = aiData.getTileInfo(position);
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			// sea unit cannot attack from land without a base
			
			if (!positionTileInfo.ocean && !map_has_item(const_cast<MAP *>(position), BIT_BASE_IN_TILE))
				return false;
			
			break;
			
		case TRIAD_LAND:
			
			if (isUnitHasAbility(unitId, ABL_AMPHIBIOUS))
			{
				// amphibious unit can attack from land and sea
			}
			else
			{
				// other land units cannot attack from sea
				
				if (positionTileInfo.ocean)
					return false;
				
			}
			
			break;

		default:
			
			break;

		}
			
	}
	
	// check target if provided
	
	if (target != nullptr)
	{
		TileInfo &targetTileInfo = aiData.getTileInfo(target);
		
		// cannot attack needlejet in flight without air superiority
		
		if (targetTileInfo.needlejetInFlight && !isUnitCanAttackNeedlejetInFlight(unitId))
			return false;
		
		// check movement
		
		switch (triad)
		{
		case TRIAD_SEA:
			
			if (unitId == BSC_SEALURK)
			{
				// sealurk can attack sea and land
			}
			else
			{
				// other sea units cannot attack land
					
				if (!targetTileInfo.ocean)
					return false;
				
			}
			
			break;
			
		case TRIAD_LAND:
			
			if (isUnitHasAbility(unitId, ABL_AMPHIBIOUS))
			{
				// amphibious unit cannot attack sea without a base
				
				if (targetTileInfo.ocean && !map_has_item(const_cast<MAP *>(target), BIT_BASE_IN_TILE))
					return false;
				
			}
			else
			{
				// other land units cannot attack sea
				
				if (targetTileInfo.ocean)
					return false;
				
			}
			
			break;

		default:
			
			break;

		}
		
	}
	
	// all checks passed
	
	return true;
	
}

/*
Vehilce can attack enemy at the tile.
*/
bool isVehicleCanMeleeAttack(int vehicleId, MAP const *position, MAP const *target)
{
	VEH &vehicle = Vehs[vehicleId];
	return isUnitCanMeleeAttack(vehicle.faction_id, vehicle.unit_id, position, target);
}

/*
Unit can attack enemy at the tile.
*/
bool isUnitCanArtilleryAttack(int unitId, MAP const *position)
{
	UNIT &unit = Units[unitId];
	int triad = unit.triad();
	
	// non artillery unit cannot artillery attack
	
	if (!isArtilleryUnit(unitId))
		return false;
	
	// additionally check position tile if provided
	
	if (position != nullptr)
	{
		TileInfo &positionTileInfo = aiData.getTileInfo(position);
		
		switch (triad)
		{
		case TRIAD_AIR:
			
			// air unit can attack from anywhere
			
			break;
			
		case TRIAD_SEA:
			
			// sea unit can attack from sea and a base
			
			if (!(positionTileInfo.ocean || positionTileInfo.base))
				return false;
			
			break;
			
		case TRIAD_LAND:
			
			if (isUnitHasAbility(unitId, ABL_AMPHIBIOUS))
			{
				// amphibious unit can attack from land and sea
			}
			else
			{
				// other land units cannot attack from sea
				
				if (positionTileInfo.ocean)
					return false;
				
			}
			
			break;

		default:
			
			break;

		}
			
	}
	
	// all checks passed
	
	return true;
	
}

/*
Checks if vehicle can use artillery.
*/
bool isVehicleCanArtilleryAttack(int vehicleId, MAP const *position)
{
	return isUnitCanArtilleryAttack(Vehs[vehicleId].unit_id, position);
}

double getBaseExtraWorkerGain(int baseId)
{
	// basic base gain
	
	Resource oldBaseIntake2 = getBaseResourceIntake2(baseId);
	double oldBaseGain = getBaseGain(baseId, oldBaseIntake2);
	
	// extra worker base gain
	
	Resource newBaseIntake2 =
		Resource::combine
		(
			oldBaseIntake2,
			{
				aiData.averageWorkerNutrientIntake2,
				aiData.averageWorkerMineralIntake2,
				aiData.averageWorkerEnergyIntake2,
 			}
		)
	;
	double newBaseGain = getBaseGain(baseId, newBaseIntake2);
	
	// extra worker gain
	
	double extraWorkerGain = std::max(0.0, newBaseGain - oldBaseGain);
	return extraWorkerGain;
	
}

MapDoubleValue getMeleeAttackPosition(int unitId, MAP const *origin, MAP const *target)
{
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	
	// find closest attack position
	
	MapDoubleValue closestAttackPosition(nullptr, INF);
	
	for (TileInfo *positionTileInfo : targetTileInfo.adjacentTileInfos)
	{
		MAP *positionTile = positionTileInfo->tile;
		
		// reachable
		
		if (!isUnitDestinationReachable(unitId, origin, positionTile))
			continue;
		
		// not blocked
		
		if (positionTileInfo->blocks.at(aiFactionId))
			continue;
		
		// can melee attack
		
		if (!isUnitCanMeleeAttack(aiFactionId, unitId, positionTile, target))
			continue;
		
		// travelTime
		
		double travelTime = getUnitApproachTime(aiFactionId, unitId, origin, positionTile);
		if (travelTime == INF)
			continue;
		
		// update best
		
		if (travelTime < closestAttackPosition.value)
		{
			closestAttackPosition.tile = positionTile;
			closestAttackPosition.value = travelTime;
		}
		
	}
	
	return closestAttackPosition;
	
}

MapDoubleValue getMeleeAttackPosition(int  vehicleId, MAP const *target)
{
	return getMeleeAttackPosition(getVehicle(vehicleId)->unit_id, getVehicleMapTile(vehicleId), target);
}

/*
Finds the attack position closest to the vehicle by its own travel time.
Unlike getMeleeAttackPosition, which estimates with the landmark approach time, it uses the travel time of our own vehicle:
the estimate refined by the A* path finding for short routes with blocks and ZoC.
*/
MapDoubleValue getVehicleMeleeAttackPosition(int vehicleId, MAP const *target)
{
	int unitId = getVehicle(vehicleId)->unit_id;
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	
	MapDoubleValue closestAttackPosition(nullptr, INF);
	
	for (TileInfo *positionTileInfo : targetTileInfo.adjacentTileInfos)
	{
		MAP *positionTile = positionTileInfo->tile;
		
		// not blocked
		
		if (positionTileInfo->blocks.at(aiFactionId))
			continue;
		
		// can melee attack
		
		if (!isUnitCanMeleeAttack(aiFactionId, unitId, positionTile, target))
			continue;
		
		// travelTime (infinite if not reachable)
		
		double travelTime = getVehicleTravelTime(vehicleId, positionTile);
		if (travelTime == INF)
			continue;
		
		// update best
		
		if (travelTime < closestAttackPosition.value)
		{
			closestAttackPosition.tile = positionTile;
			closestAttackPosition.value = travelTime;
		}
		
	}
	
	return closestAttackPosition;
	
}

/*
Finds the artillery attack position closest to the vehicle by its own travel time.
*/
MapDoubleValue getVehicleArtilleryAttackPosition(int vehicleId, MAP const *target)
{
	int unitId = getVehicle(vehicleId)->unit_id;
	TileInfo &targetTileInfo = aiData.getTileInfo(target);

	MapDoubleValue closestAttackPosition(nullptr, INF);

	for (TileInfo *positionTileInfo : targetTileInfo.range2NoCenterTileInfos)
	{
		MAP *positionTile = positionTileInfo->tile;

		// not blocked

		if (positionTileInfo->blocks.at(aiFactionId))
			continue;

		// can artillery attack

		if (!isUnitCanArtilleryAttack(unitId, positionTile))
			continue;

		// travelTime (infinite if not reachable)

		double travelTime = getVehicleTravelTime(vehicleId, positionTile);
		if (travelTime == INF)
			continue;

		// update best

		if (travelTime < closestAttackPosition.value)
		{
			closestAttackPosition.tile = positionTile;
			closestAttackPosition.value = travelTime;
		}

	}

	return closestAttackPosition;

}

MapDoubleValue getArtilleryAttackPosition(int unitId, MAP const *origin, MAP const *target)
{
	TileInfo &targetTileInfo = aiData.getTileInfo(target);
	
	// find closest attack position
	
	MapDoubleValue closestAttackPosition(nullptr, INF);
	
	for (TileInfo *positionTileInfo : targetTileInfo.range2NoCenterTileInfos)
	{
		MAP *positionTile = positionTileInfo->tile;
		
		// reachable
		
		if (!isUnitDestinationReachable(unitId, origin, positionTile))
			continue;
		
		// not blocked
		
		if (positionTileInfo->blocks.at(aiFactionId))
			continue;
		
		// can artillery attack
		
		if (!isUnitCanArtilleryAttack(unitId, positionTile))
			continue;
		
		// travelTime
		
		double travelTime = getUnitApproachTime(aiFactionId, unitId, origin, positionTile);
		if (travelTime == INF)
			continue;
		
		// update best
		
		if (travelTime < closestAttackPosition.value)
		{
			closestAttackPosition.tile = positionTile;
			closestAttackPosition.value = travelTime;
		}
		
	}
	
	return closestAttackPosition;
	
}

MapDoubleValue getArtilleryAttackPosition(int vehicleId, MAP const *target)
{
	return getArtilleryAttackPosition(getVehicle(vehicleId)->unit_id, getVehicleMapTile(vehicleId), target);
}

/*
Winning probability by combat effect.
*/
double getWinningProbability(double combatEffect)
{
	// div/0 is eliminated by condition
	return combatEffect <= 1.0 ? 0.5 * combatEffect * combatEffect : 1.0 - (0.5 * (1.0 / combatEffect) * (1.0 / combatEffect));
}

/*
Winning vehicle remaining heath ratio to initial one.
*/
double getWinningHealthRatio(double combatEffect)
{
	return 0.35 + 0.12* combatEffect;
}

double getSensorOffenseMultiplier(int factionId, MAP const *tile)
{
	assert(factionId >= 0 && factionId < MaxPlayerNum);
	
	TileInfo &tileInfo = aiData.getTileInfo(tile);
	
	return
		Rules->combat_defend_sensor != 0 && tileInfo.sensorCoverages.at(factionId) && (conf.sensor_offense && (!is_ocean(const_cast<MAP *>(tile)) || conf.sensor_offense_ocean)) ?
			getPercentageBonusMultiplier(Rules->combat_defend_sensor)
			:
			1.0
	;
	
}

double getSensorDefenseMultiplier(int factionId, MAP const *tile)
{
	assert(factionId >= 0 && factionId < MaxPlayerNum);
	
	TileInfo &tileInfo = aiData.getTileInfo(tile);
	
	return
		Rules->combat_defend_sensor != 0 && tileInfo.sensorCoverages.at(factionId) && ((!is_ocean(const_cast<MAP *>(tile)) || conf.sensor_offense_ocean)) ?
			getPercentageBonusMultiplier(Rules->combat_defend_sensor)
			:
			1.0
	;
	
}

/**
Determines number of drones could be quelled by police.
*/
int getBaseRequiredPolicePower(int baseId)
{
	BASE *base = getBase(baseId);

	// store base

	BASE storedBase = *base;
	
	// compute base without specialists

	Profiling::start("- getBasePoliceRequiredPower - computeBase");
	computeBase(baseId, true);
	Profiling::stop("- getBasePoliceRequiredPower - computeBase");
	
	// get drones (+ superdrones) currently quelled by police
	
	int quelledDrones = (*CURRENT_BASE_DRONES_FACILITIES + *CURRENT_BASE_SDRONES_FACILITIES) - (*CURRENT_BASE_DRONES_POLICE + *CURRENT_BASE_SDRONES_POLICE);

	// get drones left after projects applied
	
	int leftDrones = (*CURRENT_BASE_DRONES_PROJECTS + *CURRENT_BASE_SDRONES_PROJECTS);
	
	// calculate potential number of drones can be quelled with police
	
	int requiredPolicePower = quelledDrones + leftDrones - base->talent_total;
	
	// restore base
	
	*base = storedBase;

	// return required police power
	
	return requiredPolicePower;
	
}

/*
Estimates unit destruction gain.
*/
double getUnitDestructionGain(int unitId)
{
	UNIT &unit = Units[unitId];
	
	int mineralCost = Rules->mineral_cost_multi * unit.cost;
	double resourceScore = getResourceScore(0.0, static_cast<double>(mineralCost), 0.0);
	double destructionGain = getGainBonus(resourceScore);
	
	if (isCombatUnit(unitId))
	{
		// no change
	}
	else
	{
		switch (unit.weapon_id)
		{
		case WPN_PROBE_TEAM:
			// increase the cost for additional threat
			destructionGain *= 2.0;
			break;
		case WPN_ALIEN_ARTIFACT:
			// faction loss + capturer gain
			destructionGain *= 2.0;
			break;

		default:
			
			break;

		}
		
	}
	
	return destructionGain;
	
}

/*
Returns the proportion of the given value from the lowest (0.0) to the highest (1.0) value.
*/
double getProportionalCoefficient(double minValue, double maxValue, double value)
{
	if (minValue == maxValue)
		return 0.5;
	
	return std::max(0.0, std::min(1.0, (value - minValue) / (maxValue - minValue)));
	
}

/*
Populates pad0 -> vehicle map.
pad_0 is the permanent vehicle identity (veh_assign_identity): AI code reads it and never writes it.
Vehicles that were not given one at creation (saves from before the identity, engine created vehicles) get it here.
*/
void populateVehiclePad0Map()
{
	Profiling::start("- populateVehiclePad0Map");

	// assign missing identities

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		if (Vehs[vehicleId].pad_0 == 0)
		{
			veh_assign_identity(vehicleId);
		}

	}

	// populate map

	aiData.pad0VehicleIds.clear();

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];

		// a duplicate cannot be told from its twin: give it a new identity

		if (!aiData.pad0VehicleIds.emplace(vehicle.pad_0, vehicleId).second)
		{
			debug("ERROR: duplicate vehicle identity %d, vehicle %d gets a new one\n", vehicle.pad_0, vehicleId);
			veh_assign_identity(vehicleId);
			aiData.pad0VehicleIds.emplace(vehicle.pad_0, vehicleId);
		}

		aiData.savedVehicles.at(vehicleId) = vehicle;

	}

	Profiling::stop("- populateVehiclePad0Map");

}

/*
Evaluates combat gain for attacker.
Could be positive or negative.
*/
double getCombatGain(int  attackerVehicleId, int  defenderVehicleId, EngagementMode  engagementMode, MAP const *attackerTile, MAP const *defenderTile, double  attackerHealth, double  defenderHealth)
{
	int defenderUnitId = Vehs[defenderVehicleId].unit_id;
	Triad defenderTriad = static_cast<Triad>(Units[defenderUnitId].triad());
	
	// destruction gains
	
	double attackerDestructionGain = getVehicleDestructionGain(attackerVehicleId);
	double defenderDestructionGain = getVehicleDestructionGain(defenderVehicleId);
	
	// attacker is already destroyed
	
	if (attackerHealth <= 0.0)
	{
		// attacker get negative gain for own destruction
		return -attackerDestructionGain;
	}
	
	// defender is already destroyed
	
	if (defenderHealth <= 0.0)
	{
		// attacker get positive gain for enemy destruction
		return +defenderDestructionGain;
	}
	
	// combat mode
	
	CombatMode combatMode = getCombatMode(engagementMode, defenderUnitId);
	bool mutualCombat = combatMode != CM_BOMBARDMENT;
	
	// combatEffect
	
	double combatEffect = aiData.combatEffectTable.getVehicleCombatEffect(attackerVehicleId, defenderVehicleId, engagementMode, attackerTile, defenderTile);
	
	// compute gain
	
	double gain;
	
	if (mutualCombat)
	{
		// modify combatEffect with combattants health
		
		combatEffect =
			combatEffect
			* attackerHealth
			/ defenderHealth
		;
		
		// winning probability
		
		double winningProbability = getWinningProbability(combatEffect);
		
		// losses
		
		double attackerLoss = 1.0 - winningProbability;
		double defenderLoss = winningProbability;
		
		// gain
		
		gain =
			- attackerLoss * attackerDestructionGain
			+ defenderLoss * defenderDestructionGain
		;
		
	}
	else
	{
		// defender loss
		
		double defenderLoss = combatEffect;
		
		// gain
		
		gain =
			+ defenderLoss * defenderDestructionGain
		;
		
		// non lethal bombardment reduces loss
		
		if (defenderTile != nullptr)
		{
			if (!isLethalBombardment(defenderTriad, defenderTile))
			{
				gain *= 0.5;
			}
			
		}
		
	}
	
	return gain;

}

char const *getVehiclePad0LocationNameString(int vehicleId)
{
	static int constexpr BUFFER_COUNT = 10;
	static int constexpr BUFFER_SIZE = 100;
	
    static char buffers[BUFFER_COUNT][BUFFER_SIZE];
    static int index = 0;
	
	assert(vehicleId >= 0 && vehicleId < *VehCount);
	
	VEH &vehicle = Vehs[vehicleId];
	
    int i = index;
    index = (index + 1) % BUFFER_COUNT;
    
    snprintf
    (
		buffers[i], sizeof(buffers[i]),
		"{%4d} (%3d,%3d) %-32s"
		, vehicle.pad_0
		, vehicle.x, vehicle.y
		, vehicle.name()
	);
    
    return buffers[i];
    
}

/*
Approximates CND probability by shift from mean in standard deviations.
*/
double getCNDProbability(double value)
{
	double probability;
	
	if (value >= 0.0)
	{
		double baseValue = (- value / CND_APPROXIMATION_SCALE + 1 );
		probability = 1.0 - 0.5 * baseValue * baseValue;
	}
	else
	{
		double baseValue = (+ value / CND_APPROXIMATION_SCALE + 1 );
		probability = 0.0 + 0.5 * baseValue * baseValue;
	}
	
	return probability;
	
}

/*
A helper function to estimate win probability by given destroyed weights.
*/
double getWinProbability(double destroyedWeight1, double destroyedWeight2, double remainingWeight1)
{
	assert(destroyedWeight1 >= 0.0 && destroyedWeight2 >= 0.0 && remainingWeight1 >= 0.0);
	
	if (destroyedWeight1 == 0)
	{
		return 1.0;
	}
	else if (destroyedWeight2 == 0.0)
	{
		return 0.0;
	}
	
	double p = destroyedWeight2 / (destroyedWeight1 + destroyedWeight2);
	double q = 1.0 - p;
	double tryVariance = p * q;
	double tryCount = 10.0 * (destroyedWeight1 + destroyedWeight2);
	double totalVariance = tryVariance * tryCount;
	double totalSTD = sqrt(totalVariance);
	double shiftSTD = remainingWeight1 / totalSTD;
	return getCNDProbability(shiftSTD);
	
}

/*
Combat gain to attacker.
*/
double getMutualCombatGain(double attackerDestructionGain, double defenderDestructionGain, double combatEffect)
{
	double winningProbability = getWinningProbability(combatEffect);
	
	double attackerLoss = (1.0 - winningProbability);
	double defenderLoss = winningProbability;
	
	double attackerLossGain = attackerLoss * attackerDestructionGain;
	double defenderLossGain = defenderLoss * defenderDestructionGain;
	
	double gain =
		-attackerLossGain
		+defenderLossGain
	;
	
	return gain;
	
}

/*
Combat gain to attacker.
*/
double getBombardmentGain(double defenderDestructionGain, double relativeBombardmentDamage)
{
	double defenderLoss = relativeBombardmentDamage;
	double defenderLossGain = defenderLoss * defenderDestructionGain;
	
	double gain =
		+defenderLossGain
	;
	
	return gain;
	
}

double getAssignedTaskProtectDefendGain(int vehicleId)
{
	Task *task = getTask(vehicleId);
	
	if (task == nullptr)
		return 0.0;
	
	if (task->attackTarget != nullptr)
		return 0.0;
	
	TileInfo &tileInfo = aiData.getTileInfo(task->destination);
	
	CombatData *combatData;
	if (tileInfo.base)
	{
		combatData = &(aiData.getBaseInfo(tileInfo.baseId).combatData);
	}
	else if (tileInfo.bunker)
	{
		combatData = &(aiData.getBunkerInfo(task->destination).combatData);
	}
	else
	{
		return 0.0;
	}
	
	double protectGain = aiData.factionInfos.at(aiFactionId).averageBaseValue * combatData->getProtectorContribution(vehicleId);
	return protectGain;
	
}

void createFakeVehicle(int vehicleId, int factionId, int unitId)
{
	assert(vehicleId >= conf.max_veh_num && vehicleId < conf.max_veh_num + 2);
	veh_clear(vehicleId, unitId, factionId);
	// initial morale leaves room for the morale drop of Soporific Gas: morale cannot go below 0
	Vehs[vehicleId].morale = 2;
}

/*
Estimates optimal psych allocation without recomputing bases.

For a candidate psychAllocation the approximation assumes:
- the base's total raw (pre-multiplier) energy production stays the same; only the split between
  psych and economy/labs shifts, each rescaled by its own facility multiplier (psych and
  economy/labs can differ) before moving that share into/out of the energy score;
- diverting energy into psych suppresses drones/grows talents at the same rate the engine itself
  uses (psych / conf.base_psych_cost), which lets some doctor specialists go back to work (and the
  opposite when less psych is allocated); each doctor gained or lost changes nutrient/mineral/energy
  by the base's average per-worker output.
*/
int getOptimalPsychAllocation(int factionId)
{
	debug("getOptimalPsychAllocation - %s\n", MFactions[factionId].noun_faction);

	Profiling::start("- getOptimalPsychAllocation");

	Faction &faction = Factions[factionId];

	int currentPsychAllocation = faction.SE_alloc_psych;
	debug("\tcurrentPsychAllocation=%2d\n", currentPsychAllocation);

	double currentPsychFraction = static_cast<double>(currentPsychAllocation) / 10.0;

	// bases always assign their best-scoring psych specialist as a doctor, and which citizen
	// type that is depends only on faction tech (not on any particular base's population - a
	// non-psych specialist never outscores it here since econValue/labsValue are both 0), so
	// resolve it once instead of rederiving it for every base

	std::vector<int> availableSpecialistTypes = getAvailableSpecialistTypes(factionId, 999);
	int bestPsychSpecialistType = getBestSpecialistType(availableSpecialistTypes, 0, 0, 1);
	int bestPsychSpecialistPsychBonus = Citizen[bestPsychSpecialistType].psych_bonus;

	// accumulate approximated base intake gain for every candidate psychAllocation:
	// it trades off energy diverted into psych directly against doctors freed up or needed,
	// both folded into the same linear resource score as they are computed

	double baseIntakeGainByPsychAllocation[11] = {};

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE &base = Bases[baseId];

		if (base.faction_id != factionId)
			continue;

		// economy/labs/psych totals include every specialist's flat bonus, not just tile
		// workers' share of energy, so averages below are taken over pop_size minus doctors
		// (not minus all specialists): nutrient/mineral come only from tile workers, and since
		// non-doctor specialists contribute 0 of those, dividing by the whole non-doctor pool
		// already gives the correct expected per-citizen value without tracking who is which

		int currentDoctorCount = getBaseDoctorCount(baseId);

		// the specialist's own psych_bonus is a flat per-faction constant, but its actual
		// contribution to base.psych_total is still run through this base's own facility
		// multiplier (getBasePsychMultiplier is the same coeff_psych/4 ratio computeBase
		// applies), so that part still has to be resolved per base

		double basePsychMultiplier = getBasePsychMultiplier(baseId);
		double averageDoctorPsychBonus = static_cast<double>(bestPsychSpecialistPsychBonus) * basePsychMultiplier;
		double currentDoctorPsychTotal = static_cast<double>(currentDoctorCount) * averageDoctorPsychBonus;
		double nonDoctorCount = static_cast<double>(std::max(1, static_cast<int>(base.pop_size) - currentDoctorCount));

		double averageMineralPerWorker = static_cast<double>(base.mineral_intake_2) / nonDoctorCount;
		double averageNutrientPerWorker = static_cast<double>(base.nutrient_surplus) / nonDoctorCount;

		// tile-derived psych (psych_total minus doctors' own flat bonus) currently generated
		// by the non-doctor population; this is what a citizen stops contributing once turned
		// into a doctor, and what a freed doctor adds back

		double currentTileDerivedPsych = static_cast<double>(base.psych_total) - currentDoctorPsychTotal;
		double averageWorkerPsych = currentTileDerivedPsych / nonDoctorCount;

		// net drone suppression a doctor provides beyond what that citizen would already
		// contribute to psych while working a tile

		double doctorNetSuppression = std::max(0.1, (averageDoctorPsychBonus - averageWorkerPsych) / static_cast<double>(conf.base_psych_cost));

		// psych and economy/labs can have different facility multipliers, so shifting a share
		// of raw energy allocation does not translate into the same final-total shift for each:
		// reconstruct the base's raw (pre-multiplier) energy pool by dividing each final total
		// by its own coefficient (each is >= 1.0, so this is always safe) and summing, so psych
		// and economy/labs can each be rescaled by their own multiplier below

		double economyCoefficient = getBaseEconomyMultiplier(baseId);
		double labsCoefficient = getBaseLabsMultiplier(baseId);
		double totalRawEnergy = static_cast<double>(base.economy_total) / economyCoefficient + static_cast<double>(base.labs_total) / labsCoefficient + static_cast<double>(base.psych_total) / basePsychMultiplier;

		// economy and labs are blended into one economy/labs coefficient, weighted by their
		// current raw allocation ratio, which is assumed to hold as that ratio shifts

		int economyAllocation = 10 - faction.SE_alloc_labs - currentPsychAllocation;
		double labsRawFraction = static_cast<double>(faction.SE_alloc_labs) / 10.0;
		double econLabsRawFraction = 1.0 - currentPsychFraction;
		double econLabsCoefficient =
			faction.SE_alloc_labs > 0 || economyAllocation > 0 ?
				(economyCoefficient * static_cast<double>(economyAllocation) / 10.0 + labsCoefficient * labsRawFraction) / econLabsRawFraction
				:
				0.0
		;

		for (int psychAllocation = 0; psychAllocation <= 10; psychAllocation++)
		{
			double newPsychFraction = static_cast<double>(psychAllocation) / 10.0;

			double newTileDerivedPsych = basePsychMultiplier * newPsychFraction * totalRawEnergy;
			double newEconLabs = econLabsCoefficient * (1.0 - newPsychFraction) * totalRawEnergy;

			// a doctor conversion at this candidate allocation costs/refunds this candidate's
			// own per-worker economy/labs rate, not the current one - it shrinks the same way
			// newEconLabs does as more of the raw pool is diverted into psych

			double newAverageEnergyPerWorker = newEconLabs / nonDoctorCount;

			// drone suppression gained/lost purely from reallocating the base's existing
			// energy production toward/away from psych

			double deltaSuppressionFromPsych = (newTileDerivedPsych - currentTileDerivedPsych) / static_cast<double>(conf.base_psych_cost);

			// more suppression from psych means fewer doctors are needed to stay content, and vice versa

			double deltaDoctorCount = clamp(-deltaSuppressionFromPsych / doctorNetSuppression, static_cast<double>(-currentDoctorCount), nonDoctorCount);

			double newNutrient = static_cast<double>(base.nutrient_surplus) - deltaDoctorCount * averageNutrientPerWorker;
			double newMineral = static_cast<double>(base.mineral_intake_2) - deltaDoctorCount * averageMineralPerWorker;
			double newEnergy = newEconLabs - deltaDoctorCount * newAverageEnergyPerWorker;

			baseIntakeGainByPsychAllocation[psychAllocation] += getResourceScore(newNutrient, newMineral, newEnergy);

		}

	}

	// pick best candidate

	int bestPsychAllocation = currentPsychAllocation;
	double bestScore = -std::numeric_limits<double>::infinity();

	for (int psychAllocation = 0; psychAllocation <= 10; psychAllocation++)
	{
		double score = baseIntakeGainByPsychAllocation[psychAllocation];

		debug("\tpsychAllocation=%2d baseIntakeGain=%7.2f\n", psychAllocation, score);

		if (score > bestScore)
		{
			bestPsychAllocation = psychAllocation;
			bestScore = score;
		}

	}

	debug("\tbest psychAllocation=%2d\n", bestPsychAllocation);

	Profiling::stop("- getOptimalPsychAllocation");

	return bestPsychAllocation;

}

/*
Estimates optimal labs allocation without recomputing bases, holding the current psych allocation
fixed (this only balances labs against economy; see getOptimalPsychAllocation for the psych vs.
economy/labs decision).

For a candidate labsAllocation the approximation assumes:
- the base's total raw (pre-multiplier) energy production stays the same, and psych keeps its
  current share of it; only the remaining share is re-split between labs and economy, each
  rescaled by its own facility multiplier (getBaseEconomyMultiplier/getBaseLabsMultiplier);
- the same econ/labs allocation-imbalance penalty the engine applies is reapplied for each
  candidate split, read from the engine's own getFactionLabsAllocationPenalty/
  getFactionEconomyAllocationPenalty by briefly pointing the faction's labs slider at each
  candidate;
- labs are valued at their RESEARCH-rating-adjusted rate (the same percentage mod_base_research
  applies to labs_total when turning it into tech points, not stored back into labs_total itself),
  since that is what actually determines a lab point's worth relative to an economy point.

Candidates whose approximated total economy would fall below the faction's total expense are
skipped, the same net-income safeguard wtp_mod_allocate_energy applies after each real recompute.
Total expense (bureaucracy, unit support, facility maintenance, ...) is backed out of one real
getFactionNetIncome reading at the current allocation and held constant across candidates below,
since none of it depends on the labs/economy split - this avoids an energy_compute call per
candidate while still comparing against the engine's real number, not an approximation of it.
*/
int getOptimalLabsAllocation(int factionId)
{
	debug("getOptimalLabsAllocation - %s\n", MFactions[factionId].noun_faction);

	Profiling::start("- getOptimalLabsAllocation");

	Faction &faction = Factions[factionId];

	int currentPsychAllocation = faction.SE_alloc_psych;
	int currentLabsAllocation = faction.SE_alloc_labs;
	debug("\tcurrentLabsAllocation=%2d (psychAllocation=%2d held fixed)\n", currentLabsAllocation, currentPsychAllocation);

	int maxLabsAllocation = 10 - currentPsychAllocation;

	// faction-wide constants shared by every base and every candidate

	double researchMultiplier = (clamp(static_cast<double>(faction.SE_research_pending), -5.0, 5.0) + 10.0) / 10.0;

	// the imbalance penalty only depends on the faction's own sliders, not on any base, so read
	// the engine's exact formula once per candidate here by briefly pointing SE_alloc_labs at it,
	// rather than approximating it or recomputing it per base below

	double labsImbalanceMultiplierByAllocation[11];
	double economyImbalanceMultiplierByAllocation[11];
	for (int labsAllocation = 0; labsAllocation <= maxLabsAllocation; labsAllocation++)
	{
		faction.SE_alloc_labs = labsAllocation;
		labsImbalanceMultiplierByAllocation[labsAllocation] = (100 - getFactionLabsAllocationPenalty(factionId)) / 100.0;
		economyImbalanceMultiplierByAllocation[labsAllocation] = (100 - getFactionEconomyAllocationPenalty(factionId)) / 100.0;
	}
	faction.SE_alloc_labs = currentLabsAllocation;

	double currentLabsImbalanceMultiplier = labsImbalanceMultiplierByAllocation[currentLabsAllocation];
	double currentEconomyImbalanceMultiplier = economyImbalanceMultiplierByAllocation[currentLabsAllocation];

	// total faction expense (bureaucracy, unit support, facility maintenance, ...) does not depend
	// on the labs/economy split, so back it out of one real net income reading at the current
	// allocation (same net_income wtp_mod_allocate_energy checks after each real recompute) and
	// hold it constant below, instead of paying for an energy_compute call per candidate

	int currentNetIncome = getFactionNetIncome(factionId);

	double baseIntakeGainByLabsAllocation[11] = {};
	double totalEconomyByLabsAllocation[11] = {};
	double currentTotalEconomy = 0.0;

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE &base = Bases[baseId];

		if (base.faction_id != factionId)
			continue;

		currentTotalEconomy += static_cast<double>(base.economy_total);

		double economyCoefficient = getBaseEconomyMultiplier(baseId);
		double labsCoefficient = getBaseLabsMultiplier(baseId);
		double basePsychMultiplier = getBasePsychMultiplier(baseId);

		// back out the raw (pre-multiplier, pre-imbalance-penalty) energy pool so it can be
		// re-split by each candidate labsAllocation below; also undo the current imbalance
		// penalty on economy/labs (psych is never subject to it), since otherwise a currently
		// imbalanced base would understate its own raw energy pool

		double totalRawEnergy =
			static_cast<double>(base.economy_total) / (economyCoefficient * currentEconomyImbalanceMultiplier)
			+ static_cast<double>(base.labs_total) / (labsCoefficient * currentLabsImbalanceMultiplier)
			+ static_cast<double>(base.psych_total) / basePsychMultiplier
		;

		for (int labsAllocation = 0; labsAllocation <= maxLabsAllocation; labsAllocation++)
		{
			double labsFraction = static_cast<double>(labsAllocation) / 10.0;
			double economyFraction = static_cast<double>(maxLabsAllocation - labsAllocation) / 10.0;

			double newLabsTotal = labsCoefficient * labsImbalanceMultiplierByAllocation[labsAllocation] * labsFraction * totalRawEnergy;
			double newEconomyTotal = economyCoefficient * economyImbalanceMultiplierByAllocation[labsAllocation] * economyFraction * totalRawEnergy;

			// labs are only worth their RESEARCH-adjusted rate, not their face value, when
			// compared against economy for scoring purposes

			double energyEquivalent = newEconomyTotal + newLabsTotal * researchMultiplier;

			baseIntakeGainByLabsAllocation[labsAllocation] += getResourceScore(static_cast<double>(base.nutrient_surplus), static_cast<double>(base.mineral_intake_2), energyEquivalent);
			totalEconomyByLabsAllocation[labsAllocation] += newEconomyTotal;

		}

	}

	// pick best candidate

	double totalExpense = currentTotalEconomy - static_cast<double>(currentNetIncome);

	int bestLabsAllocation = currentLabsAllocation;
	double bestScore = -std::numeric_limits<double>::infinity();

	for (int labsAllocation = 0; labsAllocation <= maxLabsAllocation; labsAllocation++)
	{
		double score = baseIntakeGainByLabsAllocation[labsAllocation];

		// avoid negative net income

		if (totalEconomyByLabsAllocation[labsAllocation] < totalExpense)
		{
			debug("\tlabsAllocation=%2d totalEconomy=%7.2f totalExpense=%7.2f skipped (negative net income)\n", labsAllocation, totalEconomyByLabsAllocation[labsAllocation], totalExpense);
			continue;
		}

		debug("\tlabsAllocation=%2d baseIntakeGain=%7.2f\n", labsAllocation, score);

		if (score > bestScore)
		{
			bestLabsAllocation = labsAllocation;
			bestScore = score;
		}

	}

	debug("\tbest labsAllocation=%2d\n", bestLabsAllocation);

	Profiling::stop("- getOptimalLabsAllocation");

	return bestLabsAllocation;

}

