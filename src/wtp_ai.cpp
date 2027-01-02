#pragma GCC diagnostic ignored "-Wshadow"

#include "wtp_ai.h"

#include <cfloat>
#include "wtp_robin_hood.h"

#include "wtp_ai_game.h"
#include "wtp_aiRoute.h"
#include "wtp_aiHurry.h"
#include "wtp_aiMove.h"
#include "wtp_aiMoveCombat.h"
#include "wtp_aiProduction.h"
#include "wtp_autoplay.h"

/**
Top level AI strategy class. Contains AI methods entry points and global AI variable precomputations.
Faction uses WTP AI algorithms if configured. Otherwise, it falls back to Thinker.
Move strategy prepares demands for production strategy.
Production is set not on vanilla hooks but at the end of enemy_turn phase for all bases one time.

--- control flow ---

faction_upkeep -> modifiedFactionUpkeep [WTP] (substitute)
-> aiFactionUpkeep [WTP]
	-> considerHurryingProduction [WTP]
	-> faction_upkeep
		-> mod_faction_upkeep [Thinker]
			-> production_phase

enemy_turn -> wtp_mod_enemy_turn [WTP] (substitute)
-> moveStrategy [WTP]
	-> all kind of specific move strategies [WTP]
	-> productionStrategy [WTP]
	-> setProduction [WTP]
	-> enemy_turn

*/

/**
AI Faction upkeep entry point.
This is called for WTP AI enabled factions only.
This is an additional code and DOES NOT invoke original function!
*/
void aiFactionUpkeep( int factionId)
{
	debug("aiFactionUpkeep - %s\n", MFactions[factionId].noun_faction);
	
	// set AI faction id for global reference
	
	setPlayerFactionReferences(factionId);
	
	// consider hurrying production in all bases
	
	considerHurryingProduction(factionId);
	
}

/**
Movement phase entry point.
*/
void __cdecl wtp_mod_enemy_turn(int factionId)
{
	debug("wtp_mod_enemy_turn - %s\n", getMFaction(factionId)->noun_faction);
	
	// set AI faction id for global reference

	setPlayerFactionReferences(factionId);
	
	// run WTP AI code for AI enabled factions
	
	if (isWtpEnabledFaction(factionId))
	{
		// vanilla fix for transpoft pickup

		fixUndesiredTransportPickup();

		// balance vehicle support
		
		balanceVehicleSupport();
		
		// execute unit movement strategy
		
		try
		{
			strategy();
		}
		catch(std::exception &e)
		{
			debug(e.what());debug("\n");flushlog();
			std::rethrow_exception(std::current_exception());
		}
		
		// move vehicles

		aiEnemyMoveVehicles();

	}
	
	// execute original code
	
	debug("enemy_turn - %s - end\n", getMFaction(factionId)->noun_faction);
	
	Profiling::start("~ enemy_turn");
	mod_enemy_turn(factionId);
	Profiling::stop("~ enemy_turn");
	
	debug("wtp_mod_enemy_turn - %s - end\n", getMFaction(factionId)->noun_faction);
	
	// run WTP AI code for AI enabled factions
	
	if (isWtpEnabledFaction(factionId))
	{
		// exhaust all units movement points
		
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);
			uint8_t vehicleMaxMove = (uint8_t)getVehicleMaxMoves(vehicleId);
			
			if (vehicle->faction_id != factionId)
				continue;
			
			vehicle->moves_spent = std::max(vehicle->moves_spent, vehicleMaxMove);
			
		}
		
		// disband oversupported vehicles
		
		disbandOrversupportedVehicles(factionId);
		
		// disband unneeded vehicles
		
		disbandUnneededVehicles();
		
		// disband sea transports the faction cannot need any more
		
		disbandExcessSeaTransports();
		
		// journal the predicted retaliation where the combat vehicles end the turn
		// the vehicles destroyed this turn shifted the vehicle ids: the identity map is rebuilt first
		// after the disbanding: a vehicle missing next turn was destroyed

		if (autoplay_journal_wanted())
		{
			populateVehiclePad0Map();

			robin_hood::unordered_flat_map<int, MAP const *> vehicleTiles = getCombatVehicleTiles(factionId);
			RetaliationField retaliationField;
			retaliationField.build(factionId, vehicleTiles, {});

			RetaliationField noGarrisonField = retaliationField;
			noGarrisonField.countGarrisons = false;
			RetaliationField noBombardmentField = retaliationField;
			noBombardmentField.countBombardments = false;

			for (auto const &[vehicleId, tile] : vehicleTiles)
			{
				autoplay_journal_retaliation(vehicleId, retaliationField.getLossProbability(vehicleId, tile), !isRetaliationExposed(factionId, tile), getVehicleRelativeHealth(vehicleId), noGarrisonField.getLossProbability(vehicleId, tile), noBombardmentField.getLossProbability(vehicleId, tile));
			}

		}

	}
	
}

void strategy()
{
	Profiling::start("strategy", "");
	
	// design units
	designUnits();

	// populate data
	populateAIData();

	// move strategy
	moveStrategy();
	
	// compute production demands
	
	productionStrategy();
	
//	if constexpr (DEBUG)
//	{
//		debug("Tasks - %s\n", MFactions[aiFactionId].noun_faction);
//		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
//		{
//			Task *task = getTask(vehicleId);
//			if (task == nullptr)
//				continue;
//
//			debug("\t%s\n", task->toString());
//
//		}
//		debug("\n");
//
//	}

//	// execute tasks
//
//	executeTasks();
//
	Profiling::stop("strategy");
	
}

void populateAIData()
{
	Profiling::start("populateAIData", "strategy");

	// clear aiData
	
	Profiling::start("aiData.clear()", "populateAIData");
	aiData.clear();
	Profiling::stop("aiData.clear()");
	
	// global

	populateGlobalVariables();

	// map of tile infos
	
	populateTileInfos();
	populateTileInfoBaseRanges();
	populateRegionAreas();
	
	// basic info
	// not dependent on other computations
	
	populateFactionInfos();
	populateBaseInfos();
	populateBunkerInfos();

	// route data
	// dependent on faction info (bestSeaTransport)
	
	populateRouteData();
	
	// player faction info
	
	populatePlayerGlobalVariables();
	populatePlayerBaseIds();
	populatePlayerBaseRanges();
	populateUnits();
	populateVehicles();
	populateDangerZones();
	populatePlayerFactionIncome();
	populateMaxMineralSurplus();
	populateBasePoliceData();
	
	// other computations
	
	computeUnitDestructionGains();
	populateCombatEffects();

	// enemy faction info
	
	populateEnemyBaseInfos();
	populateAttackTargets();

	// evaluate defense

	evaluateDefendLocations();
	evaluateBaseProbeDefense();
	
	Profiling::stop("populateAIData");
	
}

void populateGlobalVariables()
{
	aiData.developmentScale = getDevelopmentScale();
	aiData.podGain = getGainBonus(conf.ai_production_pod_bonus);
	aiData.newBaseGain = getNewBaseGain();

	// psi vehicle ratio

	int combatVehicleCount = 0;
	int combatPsiGearCount = 0;
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);

		if (!isCombatVehicle(vehicleId))
			continue;

		if (isUnitPsiOffense(vehicle->unit_id))
		{
			combatPsiGearCount++;
		}
		if (isUnitPsiDefense(vehicle->unit_id))
		{
			combatPsiGearCount++;
		}

		combatVehicleCount++;

	}

	aiData.psiVehicleRatio = combatVehicleCount == 0 ? 0.0 : (combatPsiGearCount / 2.0) / combatVehicleCount;

}

void populateTileInfos()
{
	Profiling::start("populateTileInfos", "populateAIData");
	
	debug("populateTileInfos - %s\n", aiMFaction->noun_faction);

	// clear tileInfos
	// resize tileInfos to map size

	aiData.tileInfos.clear();
	aiData.tileInfos.resize(*MapAreaTiles, {});

	// ocean, surface type, coast
	
	Profiling::start("tile info", "populateTileInfos");
	
	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		int tileIndex = tile - *MapTiles;
		TileInfo &tileInfo = aiData.getTileInfo(tile);

		// set tileIndex

		tileInfo.index = tileIndex;
		tileInfo.x = getX(tileIndex);
		tileInfo.y = getY(tileIndex);
		tileInfo.tile = tile;

		// set ocean

		if (is_ocean(tile))
		{
			tileInfo.land = false;
			tileInfo.ocean = true;
			tileInfo.surfaceType = ST_SEA;
			tileInfo.coast = false;
			tileInfo.rough = false;
		}
		else
		{
			tileInfo.land = true;
			tileInfo.ocean = false;
			tileInfo.surfaceType = ST_LAND;
			tileInfo.coast = false;
			tileInfo.rough = tile->is_rocky() || map_has_item(tile, BIT_FOREST);
			tileInfo.fungus = tile->is_fungus();
		}

		tileInfo.adjacentSeaRegions.clear();
		for (MAP *adjacentTile : getAdjacentTiles(tile))
		{
			// sea
			if (!adjacentTile->is_sea())
				continue;

			// not polar
			if (adjacentTile->is_pole_tile())
				continue;

			tileInfo.adjacentSeaRegions.insert(adjacentTile->region);

		}

		tileInfo.coast = tileInfo.land && !tileInfo.adjacentSeaRegions.empty();

	}
	
	Profiling::stop("tile info");
	
	// base
	
	Profiling::start("base", "populateTileInfos");
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		MAP *baseTile = getBaseMapTile(baseId);
		BaseInfo &baseInfo  = aiData.getBaseInfo(baseId);
		TileInfo &baseTileInfo = aiData.getTileInfo(baseTile);
		
		baseTileInfo.baseId = baseId;
		baseTileInfo.base = true;
		
		// port
		
		bool port = (!is_ocean(baseTile) && isBaseAccessesWater(baseId));
		
		baseInfo.port = port;
		baseTileInfo.port = port;
		
	}
	
	Profiling::stop("base");
	
	// bunkers and airbases
	
	Profiling::start("bunkers and airbases", "populateTileInfos");
	
	aiData.bunkerInfos.clear();
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		MAP *tile = *MapTiles + tileIndex;
		TileInfo &tileInfo = aiData.getTileInfo(tile);
		
		tileInfo.bunker = map_has_item(tile, BIT_BUNKER);
		tileInfo.airbase = map_has_item(tile, BIT_BASE_IN_TILE | BIT_AIRBASE);
		
		if (tileInfo.bunker && tile->owner == aiFactionId)
		{
			aiData.bunkerInfos.emplace(tile, BunkerInfo());
		}
		
	}
	
	Profiling::stop("bunkers and airbases");
	
	// land vehicle allowed
	
	Profiling::start("land vehicle allowed", "populateTileInfos");
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		MAP *tile = *MapTiles + tileIndex;
		TileInfo &tileInfo = aiData.getTileInfo(tile);
		
		tileInfo.landAllowed = !tileInfo.ocean || tileInfo.base;
		
	}
	
	Profiling::stop("land vehicle allowed");
	
	// vehicles
	
	Profiling::start("vehicles", "populateTileInfos");
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		tileInfo.vehicleIds.clear();
		tileInfo.playerVehicleIds.clear();
		tileInfo.needlejetInFlight = false;
	}
		
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];
		TileInfo &tileInfo = aiData.getVehicleTileInfo(vehicleId);
		
		tileInfo.vehicleIds.push_back(vehicleId);
		
		if (Vehs[vehicleId].faction_id == aiFactionId)
		{
			tileInfo.playerVehicleIds.push_back(vehicleId);
		}

		if (!tileInfo.airbase && isNeedlejetVehicle(vehicleId))
		{
			tileInfo.needlejetInFlight = true;
		}
		
	}
	
	// a carrier lets anyone attack the needlejets on its tile
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		if (isUnitHasAbility(Vehs[vehicleId].unit_id, ABL_CARRIER))
		{
			aiData.getVehicleTileInfo(vehicleId).needlejetInFlight = false;
		}
	}
	
	Profiling::stop("vehicles");
	
	// adjacent tiles
	
	Profiling::start("adjacent tiles", "populateTileInfos");
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);

		tileInfo.adjacentTileInfos.clear();
		for (int adjacentTileIndex : getAdjacentTileIndexes(tileIndex))
		{
			if (adjacentTileIndex == -1)
				continue;

			TileInfo &adjacentTileInfo = aiData.tileInfos.at(adjacentTileIndex);
			tileInfo.adjacentTileInfos.push_back(&adjacentTileInfo);

		}

	}
	
	Profiling::stop("adjacent tiles");
	
	// range tiles
	
	Profiling::start("range tiles", "populateTileInfos");
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);

		tileInfo.range2CenterTileInfos.clear();
		tileInfo.range2NoCenterTileInfos.clear();
		for (int range2TileIndex : getRange2TileIndexes(tileIndex))
		{
			if (range2TileIndex == -1)
				continue;

			TileInfo &rangeTileInfo = aiData.tileInfos.at(range2TileIndex);
			tileInfo.range2CenterTileInfos.push_back(&rangeTileInfo);
			if (range2TileIndex != tileIndex)
			{
				tileInfo.range2NoCenterTileInfos.push_back(&rangeTileInfo);
			}

		}

	}

	Profiling::stop("range tiles");

	// tile transits

	Profiling::start("tile transits", "populateTileInfos");

	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);

		tileInfo.tileTransits.clear();

		std::array<int, ANGLE_COUNT> adjacentTileIndexes = getAdjacentTileIndexes(tileIndex);
		for (int angle = 0; angle < ANGLE_COUNT; angle++)
		{
			int adjacentTileIndex = adjacentTileIndexes.at(angle);
			if (adjacentTileIndex == -1)
				continue;

			TileInfo &adjacentTileInfo = aiData.tileInfos.at(adjacentTileIndex);

			TileTransit &tileTransit = tileInfo.tileTransits.push_back_direct();
			tileTransit.angle = angle;
			tileTransit.tileInfo = &adjacentTileInfo;

		}

	}

	Profiling::stop("tile transits");

	// hexCosts
	
	Profiling::start("hexCosts", "populateTileInfos");
	
	// helper values

	int approximateSeaFungusHexCost = divideIntegerRoundUp(Rules->move_rate_roads * 5, 2);
	int approximateLandRoughHexCost = divideIntegerRoundUp(Rules->move_rate_roads * 5, 4);
	int approximateLandFungusHexCost = Rules->move_rate_roads * 3;

	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		int tileX = getX(tileIndex);
		int tileY = getY(tileIndex);
		TileInfo &tileInfo = aiData.getTileInfo(tileIndex);
		
		for (TileTransit &tileTransit : tileInfo.tileTransits)
		{
			// clear values

			tileTransit.hexCosts.fill(-1);
			tileTransit.averageHexCosts.fill(-1);
		
			TileInfo &adjacentTileInfo = *tileTransit.tileInfo;
			MAP *adjacentTile = adjacentTileInfo.tile;
			int adjacentTileX = getX(adjacentTile);
			int adjacentTileY = getY(adjacentTile);

			// air movement type
			
			int airHexCost = Rules->move_rate_roads;
			
			tileTransit.hexCosts.at(MT_AIR)			= airHexCost;

			tileTransit.averageHexCosts.at(MT_AIR)	= airHexCost;
			
			// sea vehicle moves on ocean or from/to base
			if ((tileInfo.ocean || tileInfo.base) && (adjacentTileInfo.ocean || adjacentTileInfo.base))
			{
				int seaHexCost = mod_hex_cost(BSC_UNITY_GUNSHIP, -1, tileX, tileY, adjacentTileX, adjacentTileY, 0);
				int seaNativeHexCost = mod_hex_cost(BSC_ISLE_OF_THE_DEEP, 0, tileX, tileY, adjacentTileX, adjacentTileY, 0);
				
				int approximateSeaHexCost = adjacentTile->is_fungus() ? approximateSeaFungusHexCost : seaHexCost;
				
				tileTransit.hexCosts.at(MT_SEA)					= seaHexCost;
				tileTransit.hexCosts.at(MT_SEA_NATIVE)			= seaNativeHexCost;

				tileTransit.averageHexCosts.at(MT_SEA)			= approximateSeaHexCost;
				tileTransit.averageHexCosts.at(MT_SEA_NATIVE)	= seaNativeHexCost;
				
			}
			// land vehicle moves on land
			if (tileInfo.land && adjacentTileInfo.land)
			{
				int landHexCost = mod_hex_cost(BSC_UNITY_ROVER, -1, tileX, tileY, adjacentTileX, adjacentTileY, 0);
				int landNativeHexCost = mod_hex_cost(BSC_MIND_WORMS, 0, tileX, tileY, adjacentTileX, adjacentTileY, 0);
				int landEasyHexCost = mod_hex_cost(BSC_FORMERS, -1, tileX, tileY, adjacentTileX, adjacentTileY, 0);
				int landHoverHexCost = std::min(Rules->move_rate_roads, landHexCost);
				int landNativeHoverHexCost = std::min(landHoverHexCost, landNativeHexCost);
				
				int approximateLandHexCost = (adjacentTile->is_rocky() || map_has_item(adjacentTile, BIT_FOREST)) ? approximateLandRoughHexCost : landHexCost;
				int approximateLandNativeHexCost = (adjacentTile->is_rocky() || map_has_item(adjacentTile, BIT_FOREST)) ? approximateLandRoughHexCost : landNativeHexCost;
				int approximateLandEasyHexCost = adjacentTile->is_fungus() ? approximateLandFungusHexCost : landEasyHexCost;
				
				tileTransit.hexCosts.at(MT_LAND)						= landHexCost;
				tileTransit.hexCosts.at(MT_LAND_NATIVE)				= landNativeHexCost;
				tileTransit.hexCosts.at(MT_LAND_EASY)				= landEasyHexCost;
				tileTransit.hexCosts.at(MT_LAND_HOVER)				= landHoverHexCost;
				tileTransit.hexCosts.at(MT_LAND_NATIVE_HOVER)		= landNativeHoverHexCost;

				tileTransit.averageHexCosts.at(MT_LAND)				= approximateLandHexCost;
				tileTransit.averageHexCosts.at(MT_LAND_NATIVE)		= approximateLandNativeHexCost;
				tileTransit.averageHexCosts.at(MT_LAND_EASY)			= approximateLandEasyHexCost;
				tileTransit.averageHexCosts.at(MT_LAND_HOVER)		= landHoverHexCost;
				tileTransit.averageHexCosts.at(MT_LAND_NATIVE_HOVER)	= landNativeHoverHexCost;
				
			}
			
		}
		
	}
	
	Profiling::stop("hexCosts");
	
	// block and zoc

	Profiling::start("block and zoc", "populateTileInfos");
	
	// block

	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		tileInfo.blocks.fill(false);

		for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
		{
			// unfriendly base blocks

			if (tileInfo.base && isUnfriendly(factionId, Bases[tileInfo.baseId].faction_id))
			{
				tileInfo.blocks.at(factionId) = true;
			}

			// unfriendly vehicle blocks

			for (int vehicleId : tileInfo.vehicleIds)
			{
				if (isUnfriendly(factionId, Vehs[vehicleId].faction_id))
				{
					tileInfo.blocks.at(factionId) = true;
					break;
				}

			}

		}

	}

	// zoc

	for (TileInfo &srcTileInfo : aiData.tileInfos)
	{
		for (TileTransit &tileTransit : srcTileInfo.tileTransits)
		{
			tileTransit.zocs.fill(false);
		}
	}

	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		std::vector<bool> srcZocs;
		std::vector<bool> dstZocs;
		srcZocs.resize(*MapAreaTiles, false);
		dstZocs.resize(*MapAreaTiles, false);

		// unfriendly vehicle exerts ZoC
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH &vehicle = Vehs[vehicleId];
			MAP *vehicleTile = getVehicleMapTile(vehicleId);
			int vehicleTileIndex = vehicleTile - *MapTiles;

			// unfriendly
			if (isFriendly(factionId, vehicle.faction_id))
				continue;

			// not invisible
			if (Vehs[vehicleId].flags & VFLAG_INVISIBLE)
				continue;

			// land
			if (!vehicleTile->is_land())
				continue;

			// iterate adjacent tiles
			for (int adjacentTileIndex : getAdjacentTileIndexes(vehicleTileIndex))
			{
				if (adjacentTileIndex == -1)
					continue;

				TileInfo &adjacentTileInfo = aiData.tileInfos.at(adjacentTileIndex);

				// not base
				if (adjacentTileInfo.base)
					continue;

				// land
				if (!adjacentTileInfo.land)
					continue;

				// set ZoC
				srcZocs.at(adjacentTileIndex) = true;
				dstZocs.at(adjacentTileIndex) = true;

			}

		}

		// friendly vehicle clears dst ZoC
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH &vehicle = Vehs[vehicleId];
			MAP *vehicleTile = getVehicleMapTile(vehicleId);
			int vehicleTileIndex = vehicleTile - *MapTiles;

			// friendly
			if (!isFriendly(factionId, vehicle.faction_id))
				continue;

			// clear dst ZoC
			dstZocs.at(vehicleTileIndex) = false;

		}

		// set transit ZoC
		for (TileInfo &srcTileInfo : aiData.tileInfos)
		{
			int srcTileIndex = srcTileInfo.index;

			for (TileTransit &tileTransit : srcTileInfo.tileTransits)
			{
				TileInfo &dstTileInfo = *tileTransit.tileInfo;
				int dstTileIndex = dstTileInfo.index;

				tileTransit.zocs.at(factionId) = srcZocs.at(srcTileIndex) && dstZocs.at(dstTileIndex);

			}

		}

	}

	Profiling::stop("block and zoc");
	
	// sensors
	
	Profiling::start("sensors", "populateTileInfos");
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		if (!map_has_item(tileInfo.tile, BIT_SENSOR))
			continue;
		
		if (tileInfo.tile->owner >= 0 && tileInfo.tile->owner < MaxPlayerNum)
		{
			for (TileInfo *rangeTileInfo : tileInfo.range2CenterTileInfos)
			{
				rangeTileInfo->sensorCoverages.at(tileInfo.tile->owner) = true;
			}
		}
		else
		{
			for (TileInfo *rangeTileInfo : tileInfo.range2CenterTileInfos)
			{
				rangeTileInfo->sensorCoverages.fill(true);
			}
		}
		
	}
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		MAP *baseTile = getBaseMapTile(baseId);
		int baseTileIndex = baseTile - *MapTiles;
		TileInfo &baseTileInfo = aiData.tileInfos.at(baseTileIndex);
		
		if (!has_facility(FAC_GEOSYNC_SURVEY_POD, baseId))
			continue;
		
		if (baseTile->owner >= 0 && baseTile->owner < MaxPlayerNum)
		{
			for (TileInfo *rangeTileInfo : baseTileInfo.range2CenterTileInfos)
			{
				rangeTileInfo->sensorCoverages.at(baseTile->owner) = true;
			}
		}
		else
		{
			for (TileInfo *rangeTileInfo : baseTileInfo.range2CenterTileInfos)
			{
				rangeTileInfo->sensorCoverages.fill(true);
			}
		}
		
	}
	
	Profiling::stop("sensors");
	
	// monoliths
	
	Profiling::start("monoliths", "populateTileInfos");
	
	aiData.monoliths.clear();
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);
		
		if (!map_has_item(tileInfo.tile, BIT_MONOLITH))
			continue;
		
		aiData.monoliths.push_back(tileInfo.tile);
		
	}
	
	Profiling::stop("monoliths");
	
	// pods
	
	Profiling::start("pods", "populateTileInfos");
	
	aiData.pods.clear();
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo &tileInfo = aiData.tileInfos.at(tileIndex);
		
		if (!mod_goody_at(getX(tileInfo.index), getY(tileInfo.index)))
			continue;
		
		aiData.pods.push_back(tileInfo.tile);
		
	}
	
	Profiling::stop("pods");
	
	Profiling::start("strength multipliers");

	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		// bombardment damage

		int maxBombardmentDamagePercent = (tileInfo.base || tileInfo.bunker) ? Rules->max_dmg_percent_arty_base_bunker : tileInfo.land ? Rules->max_dmg_percent_arty_open : Rules->max_dmg_percent_arty_sea;
		tileInfo.maxBombardmentDamage = static_cast<double>(maxBombardmentDamagePercent) / 100.0;

		// strength multipliers

		for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
		{
			tileInfo.sensorOffenseMultipliers.at(factionId) = getSensorOffenseMultiplier(factionId, tileInfo.tile);
			tileInfo.sensorDefenseMultipliers.at(factionId) = getSensorDefenseMultiplier(factionId, tileInfo.tile);
		}

		// terrain defense bonuses

		if (tileInfo.base)
		{
			for (ExtendedTriad attackTriad : ATTACK_TRIADS)
			{
				tileInfo.terrainDefenseMultipliers.at(attackTriad)		= getBaseDefenseMultiplier(tileInfo.baseId, attackTriad);
			}
		}
		else if (tileInfo.bunker)
		{
			tileInfo.terrainDefenseMultipliers.at(EXTENDED_TRIAD_LAND)	= getPercentageBonusMultiplier(conf.bunker_bonus_surface);
			tileInfo.terrainDefenseMultipliers.at(EXTENDED_TRIAD_SEA)		= getPercentageBonusMultiplier(conf.bunker_bonus_surface);
			tileInfo.terrainDefenseMultipliers.at(EXTENDED_TRIAD_AIR)		= getPercentageBonusMultiplier(conf.bunker_bonus_aerial);
			tileInfo.terrainDefenseMultipliers.at(EXTENDED_TRIAD_PSI)		= 1.0;
		}
		else
		{
			for (ExtendedTriad attackTriad : ATTACK_TRIADS)
			{
				tileInfo.terrainDefenseMultipliers.at(attackTriad)		= 1.0;
			}
		}

	}

	Profiling::stop("strength multipliers");

//	if (DEBUG)
//	{
//		debug("\t\tblocked\n");
//		
//		for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
//		{
//			if (isBlocked(tile))
//			{
//				debug("\t\t\t%s\n", getLocationString(tile));
//			}
//			
//		}
//		
//		debug("\t\tzoc\n");
//		
//		for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
//		{
//			if (isZoc(tile))
//			{
//				debug("\t\t\t%s\n", getLocationString(tile));
//			}
//			
//		}
//		
//	}
	
	Profiling::stop("populateTileInfos");
	
}

void populateTileInfoBaseRanges()
{
	Profiling::start("populateTileInfoBaseRanges", "populateAIData");
	
	debug("populateTileInfoBaseRanges - %s\n", aiMFaction->noun_faction);
	
	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		int tileX = getX(tileIndex);
		int tileY = getY(tileIndex);
		MAP *tile = *MapTiles + tileIndex;
		TileInfo &tileInfo = aiData.getTileInfo(tileIndex);
		
		// reset ranges
		
		for (Triad triad : Triads)
		{
			tileInfo.nearestBaseRanges.at(triad).id = -1;
			tileInfo.nearestBaseRanges.at(triad).value = INT_MAX;
		}
		
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE &base = Bases[baseId];
			MAP *baseTile = getBaseMapTile(baseId);
			
			if (base.faction_id != aiFactionId)
				continue;
			
			int range = map_range(tileX, tileY, base.x, base.y);
			
			if (range < tileInfo.nearestBaseRanges.at(TRIAD_AIR).value)
			{
				tileInfo.nearestBaseRanges.at(TRIAD_AIR).id = baseId;
				tileInfo.nearestBaseRanges.at(TRIAD_AIR).value = range;
			}
			
			if (is_ocean(tile) && is_ocean(baseTile) && tile->region == baseTile->region)
			{
				if (range < tileInfo.nearestBaseRanges.at(TRIAD_SEA).value)
				{
					tileInfo.nearestBaseRanges.at(TRIAD_SEA).id = baseId;
					tileInfo.nearestBaseRanges.at(TRIAD_SEA).value = range;
				}
			}
			
			if (!is_ocean(tile) && !is_ocean(baseTile) && tile->region == baseTile->region)
			{
				if (range < tileInfo.nearestBaseRanges.at(TRIAD_SEA).value)
				{
					tileInfo.nearestBaseRanges.at(TRIAD_SEA).id = baseId;
					tileInfo.nearestBaseRanges.at(TRIAD_SEA).value = range;
				}
			}
			
		}
		
	}
	
//	if (DEBUG)
//	{
//		for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
//		{
//			TileInfo &tileInfo = aiData.getTileInfo(tile);
//			
//			debug("\t%s", getLocationString(tile));
//			for (int i = 0; i < 3; i ++)
//			{
//				debug(" [%3d] %4d", tileInfo.nearestBaseRanges.at(i).id, tileInfo.nearestBaseRanges.at(i).id == -1 ? -1 : tileInfo.nearestBaseRanges.at(i).value);
//			}
//			debug("\n");
//			
//		}
//		
//	}
	
	Profiling::stop("populateTileInfoBaseRanges");
	
}

void populateRegionAreas()
{
	Profiling::start("populateRegionAreas", "populateAIData");
	
	debug("populateRegionAreas - %s\n", aiMFaction->noun_faction);
	
	robin_hood::unordered_flat_map<int, int> &regionAreas = aiData.regionAreas;
	regionAreas.clear();
	
	for (MAP *tile = *MapTiles; tile < *MapTiles + *MapAreaTiles; tile++)
	{
		// not polar
		if (tile->is_pole_tile())
			continue;
		
		// accumulate region area
		if (!regionAreas.contains(tile->region))
		{
			regionAreas.emplace(tile->region, 0);
		}
		regionAreas.at(tile->region)++;
		
	}
	
	// enemyRegions
	
	aiData.enemyRegions.clear();
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE &base = Bases[baseId];
		MAP *baseTile = getBaseMapTile(baseId);
		
		if (base.faction_id == aiFactionId)
			continue;
		
		aiData.enemyRegions.insert(baseTile->region);
		
	}
	
//	if (DEBUG)
//	{
//		debug("\tseaRegionAreas\n");
//		
//		for (std::pair<int, int> &seaRegionAreaEntry : aiData.seaRegionAreas)
//		{
//			int seaRegion = seaRegionAreaEntry.first;
//			int seaRegionArea = seaRegionAreaEntry.second;
//			debug("\t\t%2d %4d\n", seaRegion, seaRegionArea);
//		}
//		
//		debug("\tadjacentSeaRegions\n");
//		
//		for (TileInfo &tileInfo : aiData.tileInfos)
//		{
//			if (tileInfo.adjacentSeaRegions.empty())
//				continue;
//			
//			debug("\t\t%s %d\n", getLocationString(tileInfo.tile), tileInfo.adjacentSeaRegions.size());
//			
//		}
//		
//	}
	
	Profiling::stop("populateRegionAreas");
	
}

void populatePlayerBaseIds()
{
	Profiling::start("populatePlayerBaseIds", "populateAIData");

	aiData.baseIds.clear();
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = &(Bases[baseId]);
		BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
		TileInfo &baseTileInfo = aiData.getBaseTileInfo(baseId);

		// player base
		
		if (base->faction_id != aiFactionId)
			continue;
			
		// add base to player baseIds
		
		aiData.baseIds.push_back(baseId);

		// set base artillery
		
		baseInfo.artillery = false;
		
		for (int vehicleId : baseTileInfo.vehicleIds)
		{
			if (isArtilleryVehicle(vehicleId))
			{
				baseInfo.artillery = true;
				break;
			}
			
		}
		
	}
	
	Profiling::stop("populatePlayerBaseIds");
	
}

void populatePlayerBaseRanges()
{
	Profiling::start("populatePlayerBaseRanges", "populateAIData");
	
	debug("populatePlayerBaseRanges - %s\n", aiMFaction->noun_faction);
	
	for (TileInfo &tileInfo : aiData.tileInfos)
	{
		for (Triad triad : TRIADS)
		{
			tileInfo.baseRanges.at(triad) = INT_MAX;
//			tileInfo.baseDistances.at(triad) = DBL_MAX;
		}
	}

	std::vector<MAP *> openNodes;
	std::vector<MAP *> newOpenNodes;
	
	int baseRange = 0;

	// air baseRange
	
	openNodes.clear();	
	newOpenNodes.clear();
	
	baseRange = 0;

	for (int baseId : aiData.baseIds)
	{
		MAP *baseTile = getBaseMapTile(baseId);
		TileInfo &baseTileInfo = aiData.getTileInfo(baseTile);

		baseTileInfo.baseRanges.at(TRIAD_AIR) = 0;
//		baseTileInfo.baseDistances.at(TRIAD_AIR) = 0.0;
		openNodes.push_back(baseTile);

	}

	while (openNodes.size() > 0)
	{
		baseRange++;

		for (MAP *tile : openNodes)
		{
			TileInfo &tileInfo = aiData.getTileInfo(tile);

			for (TileTransit &tileTransit : tileInfo.tileTransits)
			{
				TileInfo *adjacentTileInfo = tileTransit.tileInfo;

				if (baseRange < adjacentTileInfo->baseRanges.at(TRIAD_AIR))
				{
					adjacentTileInfo->baseRanges.at(TRIAD_AIR) = baseRange;
					newOpenNodes.push_back(adjacentTileInfo->tile);
				}

			}

		}

		openNodes.clear();
		openNodes.swap(newOpenNodes);

	}

	// seaBaseRange

	openNodes.clear();
	newOpenNodes.clear();

	baseRange = 0;

	for (int baseId : aiData.baseIds)
	{
		MAP *baseTile = getBaseMapTile(baseId);
		TileInfo &baseTileInfo = aiData.getTileInfo(baseTile);

		// sea base

		if (!is_ocean(baseTile))
			continue;

		baseTileInfo.baseRanges.at(TRIAD_SEA) = 0;
//		baseTileInfo.baseDistances.at(TRIAD_SEA) = 0.0;
		openNodes.push_back(baseTile);

	}

	while (openNodes.size() > 0)
	{
		baseRange++;

		for (MAP *tile : openNodes)
		{
			TileInfo &tileInfo = aiData.getTileInfo(tile);

			for (TileTransit &tileTransit : tileInfo.tileTransits)
			{
				TileInfo *adjacentTileInfo = tileTransit.tileInfo;

				if (baseRange < adjacentTileInfo->baseRanges.at(TRIAD_SEA))
				{
					adjacentTileInfo->baseRanges.at(TRIAD_SEA) = baseRange;
					newOpenNodes.push_back(adjacentTileInfo->tile);
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
	// landBaseRange
	
	openNodes.clear();	
	newOpenNodes.clear();
	
	baseRange = 0;
	
	for (int baseId : aiData.baseIds)
	{
		MAP *baseTile = getBaseMapTile(baseId);
		TileInfo &baseTileInfo = aiData.getTileInfo(baseTile);
		
		// land base

		if (is_ocean(baseTile))
			continue;
		
		baseTileInfo.baseRanges.at(TRIAD_LAND) = 0;
//		baseTileInfo.baseDistances.at(TRIAD_LAND) = 0.0;
		openNodes.push_back(baseTile);
		
	}
	
	while (openNodes.size() > 0)
	{
		baseRange++;
		
		for (MAP *tile : openNodes)
		{
			TileInfo &tileInfo = aiData.getTileInfo(tile);

			for (TileTransit &tileTransit : tileInfo.tileTransits)
			{
				TileInfo *adjacentTileInfo = tileTransit.tileInfo;
				
				if (baseRange < adjacentTileInfo->baseRanges.at(TRIAD_LAND))
				{
					adjacentTileInfo->baseRanges.at(TRIAD_LAND) = baseRange;
					newOpenNodes.push_back(adjacentTileInfo->tile);
				}
				
			}
			
		}
		
		openNodes.clear();
		openNodes.swap(newOpenNodes);
		
	}
	
//	if constexpr (DEBUG)
//	{
//		for (TileInfo &tileInfo : aiData.tileInfos)
//		{
//			debug("\t%s", getLocationString(tileInfo.tile));
//			int range;
//			if ((range = tileInfo.baseRanges.at(TRIAD_AIR))		== INT_MAX) { debug(" INF"); } else { debug(" %3d", range); }
//			if ((range = tileInfo.baseRanges.at(TRIAD_SEA))		== INT_MAX) { debug(" INF"); } else { debug(" %3d", range); }
//			if ((range = tileInfo.baseRanges.at(TRIAD_LAND))	== INT_MAX) { debug(" INF"); } else { debug(" %3d", range); }
//			debug("\n");
//		}
//
//	}

	Profiling::stop("populatePlayerBaseRanges");
	
}

void populateFactionInfos()
{
	Profiling::start("populateFactionInfos", "populateAIData");
	
	debug("populateFactionInfos - %s\n", aiMFaction->noun_faction);

	aiData.maxConOffenseValue = 0;
	aiData.maxConDefenseValue = 0;
	
	// iterate factions
	
	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		FactionInfo &factionInfo = aiData.factionInfos[factionId];

		factionInfo.baseIds.clear();
		factionInfo.seaClusterFormerCounts.clear();
		factionInfo.landTransportedClusterFormerCounts.clear();
		factionInfo.availableUnitIds.clear();
		factionInfo.buildableUnitIds.clear();
		factionInfo.combatUnitIds.clear();
		factionInfo.combatVehicleIds.clear();

		Faction &faction = Factions[factionId];

		// can build unit types
		
		for (int type = 0; type < 2; type++)
		{
			for (int triad = 0; triad < 3; triad++)
			{
				factionInfo.canBuildMelee.at(type).at(triad) = isFactionCanBuildMelee(factionId, type, triad);
			}
			
		}
		
		// combat modifiers
		
		factionInfo.offenseMultiplier = getFactionOffenseMultiplier(factionId);
		factionInfo.defenseMultiplier = getFactionDefenseMultiplier(factionId);
		factionInfo.fanaticBonusMultiplier = getFactionFanaticBonusMultiplier(factionId);
		
		debug
		(
			"\t%-24s: offenseMultiplier=%4.2f, defenseMultiplier=%4.2f, fanaticBonusMultiplier=%4.2f\n",
			MFactions[factionId].noun_faction,
			factionInfo.offenseMultiplier,
			factionInfo.defenseMultiplier,
			factionInfo.fanaticBonusMultiplier
		);
		
		// best combat item values
		
		factionInfo.maxConOffenseValue = getFactionMaxConOffenseValue(factionId);
		factionInfo.maxConDefenseValue = getFactionMaxConDefenseValue(factionId);
		
		aiData.maxConOffenseValue = std::max(aiData.maxConOffenseValue, factionInfo.maxConOffenseValue);
		aiData.maxConDefenseValue = std::max(aiData.maxConDefenseValue, factionInfo.maxConDefenseValue);
		
		// threat koefficient
		
		double threatCoefficient;
		
		if (factionId == aiFactionId)
		{
			threatCoefficient = 0.0;
		}
		else if (factionId == 0 || isVendetta(aiFactionId, factionId))
		{
			threatCoefficient = conf.ai_production_threat_coefficient_vendetta;
		}
		else if (isPact(aiFactionId, factionId))
		{
			threatCoefficient = conf.ai_production_threat_coefficient_pact;
		}
		else if (isTreaty(aiFactionId, factionId))
		{
			threatCoefficient = conf.ai_production_threat_coefficient_treaty;
		}
		else
		{
			threatCoefficient = conf.ai_production_threat_coefficient_other;
		}
		
		if (is_human(factionId))
		{
			threatCoefficient *= conf.ai_production_threat_coefficient_human;
		}
		
		factionInfo.threatCoefficient = threatCoefficient;
		
		debug("\t%-24s threatCoefficient=%4.2f\n", MFactions[factionId].noun_faction, threatCoefficient);
		
		// enemy count
		
		factionInfo.enemyCount = 0;
		
		for (int otherFactionId = 1; otherFactionId < MaxPlayerNum; otherFactionId++)
		{
			// others
			
			if (otherFactionId == factionId)
				continue;
				
			if (isVendetta(factionId, otherFactionId))
			{
				factionInfo.enemyCount++;
			}
			
		}
		
		// totalVendettaCount
		
		factionInfo.totalVendettaCount = 0;
		
		for (int otherFactionId = 1; otherFactionId < MaxPlayerNum; otherFactionId++)
		{
			// exclude self
			
			if (otherFactionId == factionId)
				continue;
			
			// exclude player
			
			if (otherFactionId == aiFactionId)
				continue;
			
			// vendetta
			
			if (!isVendetta(factionId, otherFactionId))
				continue;
			
			factionInfo.totalVendettaCount++;
			
		}
		
		// productionPower
		
		factionInfo.productionPower = 1.0;
		
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE *base = getBase(baseId);
			
			// faction base
			
			if (base->faction_id != factionId)
				continue;
			
			// base production power
			
			double baseProductionPower = getResourceScore(base->mineral_intake_2, base->economy_total);
			
			factionInfo.productionPower += baseProductionPower;
			
		}
		
		// sea transport
		
		factionInfo.bestSeaTransportUnitId = -1;
		factionInfo.bestSeaTransportUnitSpeed = 0;
		factionInfo.bestSeaTransportUnitCapacity = 0;
		
		for (int unitId : getDesignedFactionUnitIds(factionId, false, true))
		{
			// sea transport
			
			if (!isSeaTransportUnit(unitId))
				continue;
			
			// update value
			
			UNIT *unit = getUnit(unitId);
			int speed = getUnitSpeed(factionId, unitId);
			int capacity = unit->carry_capacity;
			
			if (speed > factionInfo.bestSeaTransportUnitSpeed || (speed == factionInfo.bestSeaTransportUnitSpeed && capacity > factionInfo.bestSeaTransportUnitCapacity))
			{
				factionInfo.bestSeaTransportUnitId = unitId;
				factionInfo.bestSeaTransportUnitSpeed = speed;
				factionInfo.bestSeaTransportUnitCapacity = capacity;
			}
			
		}
		
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);
			
			// this faction
			
			if (vehicle->faction_id != factionId)
				continue;
			
			// sea transport
			
			if (!isSeaTransportVehicle(vehicleId))
				continue;
			
			// update value
			
			int speed = getVehicleSpeed(vehicleId);
			int capacity = Units[vehicle->unit_id].carry_capacity;
			
			if (speed > factionInfo.bestSeaTransportUnitSpeed || (speed == factionInfo.bestSeaTransportUnitSpeed && capacity > factionInfo.bestSeaTransportUnitCapacity))
			{
				factionInfo.bestSeaTransportUnitId = vehicle->unit_id;
				factionInfo.bestSeaTransportUnitSpeed = speed;
				factionInfo.bestSeaTransportUnitCapacity = capacity;
			}
			
		}
		
		// save diplo_status
		
		std::copy(std::begin(faction.diplo_status), std::end(faction.diplo_status), std::begin(factionInfo.diplo_status));
		
		// units

		for (int unitId : getDesignedFactionUnitIds(factionId, true, true))
		{
			// available

			factionInfo.availableUnitIds.push_back(unitId);

			// buildable (not obsolete)

			if (!isUnitObsolete(unitId, aiFactionId))
			{
				factionInfo.buildableUnitIds.push_back(unitId);
			}

		}

//		if constexpr (DEBUG)
//		{
//			debug("\tavailableUnitIds\n");
//			for (int unitId : factionInfo.availableUnitIds)
//			{
//				debug("\t\t[%4d] %-32s\n", unitId, Units[unitId].name);
//			}
//
//			debug("\tbuildableUnitIds\n");
//			for (int unitId : factionInfo.buildableUnitIds)
//			{
//				debug("\t\t[%4d] %-32s\n", unitId, Units[unitId].name);
//			}
//
//		}

	}
	
	// average conventional values
	
	int countConOffenseValue = 0;
	int sumConOffenseValue = 0;
	int countConDefenseValue = 0;
	int sumConDefenseValue = 0;
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		// combat
		
		if (!isCombatVehicle(vehicleId))
			continue;
		
		// values
		
		int offenseValue = getVehicleOffenseValue(vehicleId);
		int defenseValue = getVehicleDefenseValue(vehicleId);
		
		// accumulate
		
		if (offenseValue > 0)
		{
			countConOffenseValue++;
			sumConOffenseValue += offenseValue;
		}
		
		if (defenseValue > 0)
		{
			countConDefenseValue++;
			sumConDefenseValue += defenseValue;
		}
		
	}
	
	aiData.avgConOffenseValue = countConOffenseValue == 0 ? 1.0 : static_cast<double>(sumConOffenseValue) / static_cast<double>(countConOffenseValue);
	aiData.avgConDefenseValue = countConDefenseValue == 0 ? 1.0 : static_cast<double>(sumConDefenseValue) / static_cast<double>(countConDefenseValue);

	// stolenTechnologyGain
	// = 0.5 * most expensive stoleable tech cost
	// 0.5 coefficient is because the advantafe of having not stolen tech not always can be converted to tangible bonus

	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		// find most expensive cheapest stoleable tech cost among all other factions

		int expensivestCheapestStoleableTechCost = 0;

		for (int otherFactionId = 1; otherFactionId < MaxPlayerNum; otherFactionId++)
		{
			if (otherFactionId == factionId)
				continue;

			// find cheapest stoleable tech cost by other faction

			int cheapestStoleableTechCost = INT_MAX;

			for (int techId = 0; techId < MaxTechnologyNum; techId++)
			{
				if (!(has_tech(techId, factionId) && !has_tech(techId, otherFactionId)))
					continue;

				int techCost = tech_alt_cost(techId, factionId);

				if (techCost < cheapestStoleableTechCost)
				{
					cheapestStoleableTechCost = techCost;
				}

			}

			if (cheapestStoleableTechCost != INT_MAX && cheapestStoleableTechCost > expensivestCheapestStoleableTechCost)
			{
				expensivestCheapestStoleableTechCost = cheapestStoleableTechCost;
			}

		}

		aiData.factionInfos.at(factionId).stolenTechnologyGain = 0.5 * getGainBonus(getResourceScore(0.0, expensivestCheapestStoleableTechCost));

	}

	Profiling::stop("populateFactionInfos");
	
}

void populateBaseInfos()
{
	Profiling::start("populateBaseInfos", "populateAIData");
	
	debug("populateBaseInfos - %s\n", aiMFaction->noun_faction);
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BaseInfo &baseInfo = aiData.baseInfos.at(baseId);

		// clear
		baseInfo.protectorUnitWeights.clear();

		BASE *base = getBase(baseId);
		
		// store base snapshot
		
        memcpy(&baseInfo.snapshot, base, sizeof(BASE));
		
		// base info
		
		baseInfo.id = baseId;
		baseInfo.tile = getBaseMapTile(baseId);
		baseInfo.factionId = base->faction_id;
		
		// morale
		
		for (int extendedTriad = 0; extendedTriad <= 4; extendedTriad++)
		{
			baseInfo.moraleMultipliers.at(extendedTriad) = getMoraleMultiplier(getBaseMoraleModifier(baseId, static_cast<ExtendedTriad>(extendedTriad)));
		}

		// strategic value
		
		baseInfo.value = getBaseValue(baseId);
		
		debug("\t%-25s value=%5.2f\n", base->name, baseInfo.value);
		
	}
	
	// populate faction average base value
	
	SummaryStatistics baseValueSummary;
	
	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
		
		debug("averageBaseValue - %s\n", MFactions[factionId].noun_faction);
		
		baseValueSummary.clear();
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE *base = getBase(baseId);
			BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
			
			// this faction
			
			if (base->faction_id != factionId)
				continue;
			
			debug("\t%-25s value=%7.2f\n", base->name, baseInfo.value);
			
			// accumulate
			
			baseValueSummary.add(baseInfo.value);
			
		}
		
		factionInfo.averageBaseValue = baseValueSummary.mean();
		debug("\t%-25s value=%7.2f\n", "--- average ---", factionInfo.averageBaseValue);
		
	}
	
	Profiling::stop("populateBaseInfos");
	
}

/*
Selects bunkers the faction keeps or takes as defend locations:
bunkers in own territory and checkpoints: bunkers in hostile territory no deeper than 2 tiles from own territory.
In both cases the bunker is empty or occupied by friendlies only.
A bunker deeper in hostile territory cannot be supported by other forces.
*/
bool isDefendableBunker(MAP *tile)
{
	constexpr int CHECKPOINT_DEPTH_MAX = 2;

	TileInfo &tileInfo = aiData.getTileInfo(tile);

	// own territory or hostile territory close to own territory

	if (tile->owner != aiFactionId)
	{
		if (tile->owner < 0 || !isHostile(aiFactionId, tile->owner))
			return false;

		bool nearOwnTerritory = false;

		for (MAP *rangeTile : getRangeTiles(tile, CHECKPOINT_DEPTH_MAX, false))
		{
			if (rangeTile->owner == aiFactionId)
			{
				nearOwnTerritory = true;
				break;
			}
		}

		if (!nearOwnTerritory)
			return false;

	}

	// empty or occupied by friendlies

	for (int vehicleId : tileInfo.vehicleIds)
	{
		if (!isFriendly(aiFactionId, Vehs[vehicleId].faction_id))
			return false;
	}

	return true;

}

void populateBunkerInfos()
{
	Profiling::start("populateBunkerInfos", "populateAIData");

	debug("populateBunkerInfos - %s\n", aiMFaction->noun_faction);

	aiData.bunkerInfos.clear();

	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		MAP *tile = *MapTiles + tileIndex;
		TileInfo &tileInfo = aiData.getTileInfo(tile);

		if (tileInfo.bunker && isDefendableBunker(tile))
		{
			aiData.bunkerInfos.emplace(tile, BunkerInfo());
			aiData.getBunkerInfo(tile).tile = tile;

			// player territory - not block
			if (tile->owner == aiFactionId && !tileInfo.blocks.at(aiFactionId))
			{
				aiData.getBunkerInfo(tile).playerTerritory = true;
			}
			// hostile territory - not block
			else if (isHostile(aiFactionId, tile->owner) && !tileInfo.blocks.at(aiFactionId))
			{
				aiData.getBunkerInfo(tile).playerTerritory = false;
			}

		}

	}

	// bunker gain

	SummaryStatistics baseValueSummary;

	for (robin_hood::pair<MAP const*, BunkerInfo> &bunkerInfoEntry : aiData.bunkerInfos)
	{
		BunkerInfo &bunkerInfo = bunkerInfoEntry.second;

		int bunkerX = getX(bunkerInfo.tile);
		int bunkerY = getY(bunkerInfo.tile);

		if (bunkerInfo.playerTerritory)
		{
			baseValueSummary.clear();

			for (int baseId = 0; baseId < *BaseCount; baseId++)
			{
				BASE &base = Bases[baseId];
				BaseInfo &baseInfo = aiData.baseInfos.at(baseId);

				// player base

				if (base.faction_id != aiFactionId)
					continue;

				// within the range

				if (getRange(bunkerX, bunkerY, base.x, base.y) > 4)
					continue;

				// value

				baseValueSummary.add(baseInfo.value);

			}

			bunkerInfo.gain = baseValueSummary.mean();

		}
		else
		{
			baseValueSummary.clear();

			for (int baseId = 0; baseId < *BaseCount; baseId++)
			{
				BASE &base = Bases[baseId];
				BaseInfo &baseInfo = aiData.baseInfos.at(baseId);

				// non player base

				if (base.faction_id == aiFactionId)
					continue;

				// within the range

				if (getRange(bunkerX, bunkerY, base.x, base.y) > 4)
					continue;

				// value

				baseValueSummary.add(baseInfo.value);

			}

			bunkerInfo.gain = baseValueSummary.mean();

		}

	}

	Profiling::stop("populateBunkerInfos");

}

void populatePlayerGlobalVariables()
{
	Profiling::start("populatePlayerGlobalVariables", "populateAIData");
	
	// police2xUnitAvailable
	
	aiData.police2xUnitAvailable = false;
	
	for (int unitId : aiFactionInfo->availableUnitIds)
	{
		// police2xUnit
		
		if (isInfantryDefensivePolice2xUnit(unitId, aiFactionId))
		{
			aiData.police2xUnitAvailable = true;
		}
		
	}

	// average values
	
	{
		int citizenCount = 0;
		double citizenMineralIntakeSum = 0.0;
		double citizenEconomyIntakeSum = 0.0;
		double citizenLabsIntakeSum = 0.0;
		double citizenPsychIntakeSum = 0.0;
		double citizenMineralIntake2Sum = 0.0;
		double citizenEconomyIntake2Sum = 0.0;
		double citizenLabsIntake2Sum = 0.0;
		double citizenPsychIntake2Sum = 0.0;
		double citizenResourceIncomeSum = 0.0;
		
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE *base = getBase(baseId);
			
			// faction base
			
			if (base->faction_id != aiFactionId)
				continue;
			
			// base resource
			
			double energyEfficiencyCoefficient = getBaseEnergyEfficiencyCoefficient(baseId);
			
			double economyAllocation = static_cast<double>(10 - aiFaction->SE_alloc_labs + aiFaction->SE_alloc_psych) / 10.0;
			double labsAllocation = static_cast<double>(aiFaction->SE_alloc_labs) / 10.0;
			double psychAllocation = static_cast<double>(aiFaction->SE_alloc_psych) / 10.0;
			
			double mineralMultiplier = getBaseMineralMultiplier(baseId);
			double economyMultiplier = getBaseEconomyMultiplier(baseId);
			double labsMultiplier = getBaseLabsMultiplier(baseId);
			double psychMultiplier = getBasePsychMultiplier(baseId);
			
			double baseSquareMineralIntake = static_cast<double>(ResInfo->base_sq.mineral) * 1.0;
			double baseSquareEconomyIntake = static_cast<double>(ResInfo->base_sq.energy) * energyEfficiencyCoefficient * economyAllocation;
			double baseSquareLabsIntake = static_cast<double>(ResInfo->base_sq.energy) * energyEfficiencyCoefficient * labsAllocation;
			double baseSquarePsychIntake = static_cast<double>(ResInfo->base_sq.energy) * energyEfficiencyCoefficient * psychAllocation;
			
			double baseCitizensMineralIntake = base->mineral_intake - baseSquareMineralIntake;
			double baseCitizensEconomyIntake = base->energy_intake_2 * energyEfficiencyCoefficient * economyAllocation - baseSquareEconomyIntake;
			double baseCitizensLabsIntake = base->energy_intake_2 * energyEfficiencyCoefficient * labsAllocation - baseSquareLabsIntake;
			double baseCitizensPsychIntake = base->energy_intake_2 * energyEfficiencyCoefficient * psychAllocation - baseSquarePsychIntake;
			
			double baseCitizensMineralIntake2 = baseCitizensMineralIntake * mineralMultiplier;
			double baseCitizensEconomyIntake2 = baseCitizensEconomyIntake * economyMultiplier;
			double baseCitizensLabsIntake2 = baseCitizensLabsIntake * labsMultiplier;
			double baseCitizensPsychIntake2 = baseCitizensPsychIntake * psychMultiplier;
			
			double baseCitizensResourceIncome = getResourceScore(baseCitizensMineralIntake2, baseCitizensEconomyIntake2 + baseCitizensLabsIntake2);
			
			citizenCount += base->pop_size;
			citizenMineralIntakeSum += baseCitizensMineralIntake;
			citizenEconomyIntakeSum += baseCitizensEconomyIntake;
			citizenLabsIntakeSum += baseCitizensLabsIntake;
			citizenPsychIntakeSum += baseCitizensPsychIntake;
			citizenMineralIntake2Sum += baseCitizensMineralIntake2;
			citizenEconomyIntake2Sum += baseCitizensEconomyIntake2;
			citizenLabsIntake2Sum += baseCitizensLabsIntake2;
			citizenPsychIntake2Sum += baseCitizensPsychIntake2;
			citizenResourceIncomeSum += baseCitizensResourceIncome;
			
		}
		
		aiData.averageCitizenMineralIntake = citizenCount == 0 ? 0.0 : citizenMineralIntakeSum / static_cast<double>(citizenCount);
		aiData.averageCitizenEconomyIntake = citizenCount == 0 ? 0.0 : citizenEconomyIntakeSum / static_cast<double>(citizenCount);
		aiData.averageCitizenLabsIntake = citizenCount == 0 ? 0.0 : citizenLabsIntakeSum / static_cast<double>(citizenCount);
		aiData.averageCitizenPsychIntake = citizenCount == 0 ? 0.0 : citizenPsychIntakeSum / static_cast<double>(citizenCount);
		aiData.averageCitizenMineralIntake2 = citizenCount == 0 ? 0.0 : citizenMineralIntake2Sum / static_cast<double>(citizenCount);
		aiData.averageCitizenEconomyIntake2 = citizenCount == 0 ? 0.0 : citizenEconomyIntake2Sum / static_cast<double>(citizenCount);
		aiData.averageCitizenLabsIntake2 = citizenCount == 0 ? 0.0 : citizenLabsIntake2Sum / static_cast<double>(citizenCount);
		aiData.averageCitizenPsychIntake2 = citizenCount == 0 ? 0.0 : citizenPsychIntake2Sum / static_cast<double>(citizenCount);
		aiData.averageCitizenResourceIncome = citizenCount == 0 ? 0.0 : citizenResourceIncomeSum / static_cast<double>(citizenCount);
		
	}
	
	// averageWorkerNutrientIntake
	
	{
		int workerCount = 0;
		double workerNutrientIntake2Sum = 0.0;
		
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE *base = getBase(baseId);
			
			// faction base
			
			if (base->faction_id != aiFactionId)
				continue;
			
			for(MAP *tile : getBaseWorkedTiles(baseId))
			{
				int nutrientYield = mod_crop_yield(aiFactionId, baseId, getX(tile), getY(tile), 0);
				double nutrientIntake2 = static_cast<double>(nutrientYield - Rules->nutrient_intake_req_citizen);
				
				workerCount++;
				workerNutrientIntake2Sum += nutrientIntake2;
				
			}
			
		}
		
		aiData.averageWorkerNutrientIntake2 = workerCount == 0 ? 0.0 : workerNutrientIntake2Sum / static_cast<double>(workerCount);
		
	}
	
	// averageWorkerResourceIncome
	
	{
		int workerCount = 0;
		double workerMineralIntake2Sum = 0.0;
		double workerEnergyIntake2Sum = 0.0;
		
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			BASE *base = getBase(baseId);
			
			double mineralCoefficient = getBaseMineralMultiplier(baseId);
			double energyCoefficient = getBaseEnergyEfficiencyCoefficient(baseId) * getBaseEnergyMultiplier(baseId);
			
			// faction base
			
			if (base->faction_id != aiFactionId)
				continue;
			
			for(MAP *tile : getBaseWorkedTiles(baseId))
			{
				int mineralYield = mod_mine_yield(aiFactionId, baseId, getX(tile), getY(tile), 0);
				int energyYield = mod_energy_yield(aiFactionId, baseId, getX(tile), getY(tile), 0);
				
				double mineralIntake2 = mineralCoefficient * static_cast<double>(mineralYield);
				double energyIntake2 = energyCoefficient * static_cast<double>(energyYield);
				
				workerCount++;
				workerMineralIntake2Sum += mineralIntake2;
				workerEnergyIntake2Sum += energyIntake2;
				
			}
			
		}
		
		aiData.averageWorkerMineralIntake2 = workerCount == 0 ? 0.0 : workerMineralIntake2Sum / static_cast<double>(workerCount);
		aiData.averageWorkerEnergyIntake2 = workerCount == 0 ? 0.0 : workerEnergyIntake2Sum / static_cast<double>(workerCount);
		aiData.averageWorkerResourceIncome = getResourceScore(aiData.averageWorkerMineralIntake2, aiData.averageWorkerEnergyIntake2);
		
	}
	
	Profiling::stop("populatePlayerGlobalVariables");
	
}

/*
Populates faction data dependent on geography data.
*/
void populatePlayerFactionIncome()
{
	Profiling::start("populatePlayerFactionIncome", "populateAIData");
	
	aiData.netIncome = getFactionNetIncome(aiFactionId);
	aiData.grossIncome = getFactionGrossIncome(aiFactionId);
	
	Profiling::stop("populatePlayerFactionIncome");
	
}

/*
Checks if the list contains not obsolete unit made of the same components.
*/
bool isSameUnitListed(int unitId, std::vector<int> const &unitIds)
{
	UNIT const &unit = Units[unitId];
	
	return std::any_of
	(
		unitIds.begin(), unitIds.end(),
		[&unit](int listedUnitId)
		{
			UNIT const &listedUnit = Units[listedUnitId];
			return
				!isUnitObsolete(listedUnitId, aiFactionId)
				&& listedUnit.chassis_id == unit.chassis_id
				&& listedUnit.weapon_id == unit.weapon_id
				&& listedUnit.armor_id == unit.armor_id
				&& listedUnit.reactor_id == unit.reactor_id
				&& listedUnit.ability_flags == unit.ability_flags
			;
		}
	);
	
}

void populateUnits()
{
	Profiling::start("populateUnits", "populateAIData");
	
	debug("populateUnits - %s\n", getMFaction(aiFactionId)->noun_faction);

	aiData.colonyUnitIds.clear();
	aiData.formerUnitIds.clear();
	aiData.landColonyUnitIds.clear();
	aiData.seaColonyUnitIds.clear();
	aiData.airColonyUnitIds.clear();
	aiData.combatUnitIds.clear();
	aiData.landCombatUnitIds.clear();
	aiData.landAndAirCombatUnitIds.clear();
	aiData.seaCombatUnitIds.clear();
	aiData.seaAndAirCombatUnitIds.clear();
	aiData.airCombatUnitIds.clear();

    for (int unitId : aiFactionInfo->availableUnitIds)
	{
		UNIT *unit = &(Units[unitId]);
		int unitOffenseValue = getUnitOffenseValue(unitId);
		int unitDefenseValue = getUnitDefenseValue(unitId);
		
		debug("\t[%3d] %-32s\n", unitId, unit->name);

		// add colony units
		
		// predefined units may repeat the designed ones: one of the same units is enough
		
		if (isColonyUnit(unitId) && !isSameUnitListed(unitId, aiData.colonyUnitIds))
		{
			debug("\t\tcolony\n");
			
			aiData.colonyUnitIds.push_back(unitId);
			
			switch (unit->triad())
			{
			case TRIAD_LAND:
				aiData.landColonyUnitIds.push_back(unitId);
				break;
			
			case TRIAD_SEA:
				aiData.seaColonyUnitIds.push_back(unitId);
				break;
			
			case TRIAD_AIR:
				aiData.airColonyUnitIds.push_back(unitId);
				break;
			
			}
			
		}
		
		// add former units
		// no air formers: the bases value land and sea improvements separately, each for its own formers
		
		if (isFormerUnit(unitId) && Units[unitId].triad() != TRIAD_AIR)
		{
			debug("\t\tformer\n");
			
			aiData.formerUnitIds.push_back(unitId);
			
		}
		
		// add combat unit
		// either psi or anti psi unit or conventional with best weapon/armor
		
		if
		(
			// combat
			isCombatUnit(unitId)
			&&
			(
				(unitOffenseValue < 0 || unitDefenseValue < 0)
				||
				(isFactionHasAbility(aiFactionId, ABL_ID_TRANCE) ? isUnitHasAbility(unitId, ABL_TRANCE) : unitOffenseValue == 1 && unitDefenseValue == 1)
				||
				(isFactionHasAbility(aiFactionId, ABL_ID_EMPATH) ? isUnitHasAbility(unitId, ABL_EMPATH) : unitOffenseValue == 1 && unitDefenseValue == 1)
				||
				(unitOffenseValue >= aiData.factionInfos[aiFactionId].maxConOffenseValue)
				||
				(unitDefenseValue >= aiData.factionInfos[aiFactionId].maxConDefenseValue)
			)
		)
		{
			debug("\t\tcombat\n");
			
			// combat units
			
			aiData.combatUnitIds.push_back(unitId);
			
			// populate specific triads
			
			switch (unit->triad())
			{
			case TRIAD_LAND:
				aiData.landCombatUnitIds.push_back(unitId);
				aiData.landAndAirCombatUnitIds.push_back(unitId);
				break;
			case TRIAD_SEA:
				aiData.seaCombatUnitIds.push_back(unitId);
				aiData.seaAndAirCombatUnitIds.push_back(unitId);
				break;
			case TRIAD_AIR:
				aiData.airCombatUnitIds.push_back(unitId);
				aiData.landAndAirCombatUnitIds.push_back(unitId);
				aiData.seaAndAirCombatUnitIds.push_back(unitId);
				break;
			}
			
		}
		
	}
	
	Profiling::stop("populateUnits");
	
}

void populateBasePoliceData()
{
	Profiling::start("populateBasePoliceData", "populateAIData");
	
	debug("populateBasePoliceData - %s\n", aiMFaction->noun_faction);
	
	for (int baseId : aiData.baseIds)
	{
		BasePoliceData &basePoliceData = aiData.getBaseInfo(baseId).policeData;
		
		debug("\t%-25s\n", getBase(baseId)->name);
		
		basePoliceData.providedPowers.resize(0);
		basePoliceData.allowedPolice = getBaseAllowedPolice(baseId);
		basePoliceData.requiredPower = getBaseRequiredPolicePower(baseId);

		double extraWorkerGain = getBaseExtraWorkerGain(baseId);
		for (int policeTypeIndex = 0; policeTypeIndex < 2; policeTypeIndex++)
		{
			basePoliceData.policeTypePowers.at(policeTypeIndex) = getBasePolicePower(baseId, policeTypeIndex);
			// improved psych makes police less effective by suppressing drones and superdrones separately
			basePoliceData.policeTypeGains.at(policeTypeIndex) = (conf.base_psych_improved ? 0.75 : 1.00) * basePoliceData.policeTypePowers.at(policeTypeIndex) * extraWorkerGain;
		}

		// self aware colony provides virtual regular police unit

		if (has_project(FAC_SELF_AWARE_COLONY, Bases[baseId].faction_id))
		{
			basePoliceData.providedPowers.push_back(basePoliceData.policeTypePowers.at(0));
		}
		
		debug
		(
			"\t\tallowedPolice=%d"
			" providedPowers.size()=%d"
			" requiredPower=%d"
			" policeTypePowers={%d,%d}"
			" policeTypeGains={%5.2f,%5.2f}"
			"\n"
			, basePoliceData.allowedPolice
			, static_cast<int>(basePoliceData.providedPowers.size())
			, basePoliceData.requiredPower
			, basePoliceData.policeTypePowers.at(0), basePoliceData.policeTypePowers.at(1)
			, basePoliceData.policeTypeGains.at(0), basePoliceData.policeTypeGains.at(1)
		);
		
	}
	
	Profiling::stop("populateBasePoliceData");
	
}

void populateMaxMineralSurplus()
{
	Profiling::start("populateMaxMineralSurplus", "populateAIData");
	
	aiData.totalMineralIntake2 = 0;
	aiData.maxMineralIntake2 = 1;
	
	for (int baseId : aiData.baseIds)
	{
		BASE *base = &(Bases[baseId]);
		
		aiData.totalMineralIntake2 += base->mineral_intake_2;
		
		aiData.maxMineralIntake2 = std::max(aiData.maxMineralIntake2, base->mineral_intake_2);
		
	}
	
	Profiling::stop("populateMaxMineralSurplus");
	
}

void populateVehicles()
{
	Profiling::start("populateVehicles", "populateAIData");
	
	debug("populate vehicles - %s\n", MFactions[aiFactionId].noun_faction);

	// populate vehicle pad0 map

	populateVehiclePad0Map();

	// process vehicles

	aiData.vehicleIds.clear();
	aiData.combatVehicleIds.clear();
	aiData.scoutVehicleIds.clear();
	aiData.outsideCombatVehicleIds.clear();
	aiData.colonyVehicleIds.clear();
	aiData.formerVehicleIds.clear();
	aiData.airFormerVehicleIds.clear();
	aiData.landFormerVehicleIds.clear();
	aiData.seaFormerVehicleIds.clear();
	aiData.seaTransportVehicleIds.clear();
	aiData.regionSurfaceCombatVehicleIds.clear();
	aiData.regionSurfaceScoutVehicleIds.clear();

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		int triad = vehicle->triad();
		MAP *vehicleTile = getVehicleMapTile(vehicleId);
		int vehicleLandTransportedCluster = getLandTransportedCluster(vehicleTile);
		int vehicleSeaCluster = getSeaCluster(vehicleTile);

		// further process only own vehicles

		if (vehicle->faction_id != aiFactionId)
			continue;

		debug("\t[%4d] %s region = %3d\n", vehicleId, getLocationString(vehicleTile), vehicleTile->region);

		// add vehicle

		aiData.vehicleIds.push_back(vehicleId);

		// combat vehicles

		if (isCombatVehicle(vehicleId))
		{
			// add vehicle to global list

			aiData.combatVehicleIds.push_back(vehicleId);

			// scout and native

			if (isScoutVehicle(vehicleId) || isNativeVehicle(vehicleId))
			{
				aiData.scoutVehicleIds.push_back(vehicleId);
			}

			// add surface vehicle to region list
			// except land unit in ocean

			if (vehicle->triad() != TRIAD_AIR && !(vehicle->triad() == TRIAD_LAND && is_ocean(vehicleTile)))
			{
				if (aiData.regionSurfaceCombatVehicleIds.count(vehicleTile->region) == 0)
				{
					aiData.regionSurfaceCombatVehicleIds[vehicleTile->region] = std::vector<int>();
				}
				aiData.regionSurfaceCombatVehicleIds[vehicleTile->region].push_back(vehicleId);

				// add scout to region list

				if (isScoutVehicle(vehicleId))
				{
					if (aiData.regionSurfaceScoutVehicleIds.count(vehicleTile->region) == 0)
					{
						aiData.regionSurfaceScoutVehicleIds[vehicleTile->region] = std::vector<int>();
					}
					aiData.regionSurfaceScoutVehicleIds[vehicleTile->region].push_back(vehicleId);
				}

			}

			// find if vehicle is at base

			if (!isFactionBaseAt(vehicleTile, aiFactionId))
			{
				// add outside vehicle

				aiData.outsideCombatVehicleIds.push_back(vehicleId);

			}

		}
		else if (isColonyVehicle(vehicleId))
		{
			aiData.colonyVehicleIds.push_back(vehicleId);
		}
		else if (isFormerVehicle(vehicleId))
		{
			aiData.formerVehicleIds.push_back(vehicleId);
			switch (triad)
			{
			case TRIAD_AIR:
				aiData.airFormerVehicleIds.push_back(vehicleId);
				break;
			case TRIAD_LAND:
				aiData.landFormerVehicleIds[vehicleLandTransportedCluster].push_back(vehicleId);
				break;
			case TRIAD_SEA:
				aiData.seaFormerVehicleIds[vehicleSeaCluster].push_back(vehicleId);
				break;
			}
		}
		else if (isSeaTransportVehicle(vehicleId))
		{
			int vehicleSeaCluster = getSeaCluster(vehicleTile);
			aiData.seaTransportVehicleIds[vehicleSeaCluster].push_back(vehicleId);
		}

	}

	// psi unit proportion

	int psiCounts[2][3] = {};

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];

		if (!isCombatVehicle(vehicleId))
			continue;

		int sideIndex;
		if (vehicle.faction_id == aiFactionId)
		{
			sideIndex = 0;
		}
		else if (isHostile(aiFactionId, vehicle.faction_id))
		{
			sideIndex = 1;
		}
		else
		{
			continue;
		}

		psiCounts[sideIndex][0]++;

		if (vehicle.offense_value() < 0)
		{
			psiCounts[sideIndex][1]++;
		}

		if (vehicle.defense_value() < 0)
		{
			psiCounts[sideIndex][2]++;
		}

	}

	if (psiCounts[0][0] > 0)
	{
		aiData.playerPsiOffenseProportion = psiCounts[0][1] / psiCounts[0][0];
		aiData.playerPsiDefenseProportion = psiCounts[0][2] / psiCounts[0][0];
	}
	else
	{
		aiData.playerPsiOffenseProportion = 0.5;
		aiData.playerPsiDefenseProportion = 0.5;
	}

	if (psiCounts[1][0] > 0)
	{
		aiData.enemyPsiOffenseProportion = psiCounts[1][1] / psiCounts[1][0];
		aiData.enemyPsiDefenseProportion = psiCounts[1][2] / psiCounts[1][0];
	}
	else
	{
		aiData.enemyPsiOffenseProportion = 0.5;
		aiData.enemyPsiDefenseProportion = 0.5;
	}

	Profiling::stop("populateVehicles");
	
}

void populateDangerZones()
{
	Profiling::start("populateDangerZones", "populateAIData");
	
	debug("populateDangerZones - %s\n", getMFaction(aiFactionId)->noun_faction);
	
	aiData.unfriendlyEndangeredVehicleIds.clear();
	aiData.hostileEndangeredVehicleIds.clear();
	aiData.artilleryEndangeredVehicleIds.clear();

	// unfriendly (artifact and colony)
	
	std::vector<int> unfriendlyAffectedVehicleIds;
	
	for (int vehicleId : aiData.vehicleIds)
	{
		// artifact or colony
		
		if (!(isArtifactVehicle(vehicleId) || isColonyVehicle(vehicleId)))
			continue;
		
		// not on transport
		
		if (isVehicleOnTransport(vehicleId))
			continue;
		
		// collect vehicle
		
		unfriendlyAffectedVehicleIds.push_back(vehicleId);
		
	}
	
	// reaching unfriendly vehicles
	
	robin_hood::unordered_flat_set<int> reachingUnfriendlyVehicleIds;
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];
		UNIT &unit = Units[vehicle.unit_id];
		CChassis &chassis = Chassis[unit.chassis_id];
		int triad = chassis.triad;
		
		// not player
		
		if (vehicle.faction_id == aiFactionId)
			continue;
		
		// unfriendly
		
		if (!isUnfriendly(aiFactionId, vehicle.faction_id))
			continue;
		
		// combat melee
		
		if (!isMeleeVehicle(vehicleId))
			continue;
		
		// triad
		
		switch (triad)
		{
		case TRIAD_AIR:
			{
				if (chassis.range > 0 && vehicle.movement_turns + 1 >= chassis.range)
				{
					// too long out of base
					continue;
				}
			}
			break;
			
		case TRIAD_SEA:
			{
			}
			break;
			
		case TRIAD_LAND:
			{
				// not on transport
				
				if (isVehicleOnTransport(vehicleId))
					continue;
				
			}
			break;
			
		}
		
		// verify reach intersection
		
		int vehicleMaxRange = (triad == TRIAD_LAND ? getVehicleMaxMoves(vehicleId) : getVehicleSpeed(vehicleId));
		
		for (int unfriendlyAffectedVehicleId : unfriendlyAffectedVehicleIds)
		{
			VEH &unfriendlyAffectedVehicle = Vehs[unfriendlyAffectedVehicleId];
			int unfriendlyAffectedVehicleTriad = unfriendlyAffectedVehicle.triad();
			
			// able to attack
			
			if ((unfriendlyAffectedVehicleTriad == TRIAD_LAND && triad == TRIAD_SEA) || (unfriendlyAffectedVehicleTriad == TRIAD_SEA && triad == TRIAD_LAND))
				continue;
			
			// range
			
			int unfriendlyAffectedVehicleMaxRange = (unfriendlyAffectedVehicleTriad == TRIAD_LAND ? getVehicleMaxMoves(unfriendlyAffectedVehicleId) : getVehicleSpeed(unfriendlyAffectedVehicleId));
			int combinedMaxRange = unfriendlyAffectedVehicleMaxRange + vehicleMaxRange;
			
			int range = map_range(vehicle.x, vehicle.y, unfriendlyAffectedVehicle.x, unfriendlyAffectedVehicle.y);
			
			if (range <= combinedMaxRange)
			{
				reachingUnfriendlyVehicleIds.insert(vehicleId);
				aiData.unfriendlyEndangeredVehicleIds.insert(unfriendlyAffectedVehicleId);
			}
			
		}
		
	}
	
	// generate unfriendly danger zones
	
	for (int vehicleId : reachingUnfriendlyVehicleIds)
	{
		for (MoveAction &moveAction : getVehicleMoveActions(vehicleId, false))
		{
			TileInfo &tileInfo = aiData.getTileInfo(moveAction.destination);
			tileInfo.unfriendlyDangerZone = true;
		}
		
	}
	
	// hostile (other types)
	
	std::vector<int> hostileAffectedVehicleIds;
	
	for (int vehicleId : aiData.vehicleIds)
	{
		// not artifact or colony
		
		if ((isArtifactVehicle(vehicleId) || isColonyVehicle(vehicleId)))
			continue;
		
		// not on transport
		
		if (isVehicleOnTransport(vehicleId))
			continue;
		
		// collect vehicle
		
		hostileAffectedVehicleIds.push_back(vehicleId);
		
	}
	
	// reaching hostile vehicles
	
	robin_hood::unordered_flat_set<int> reachingHostileVehicleIds;
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];
		UNIT &unit = Units[vehicle.unit_id];
		CChassis &chassis = Chassis[unit.chassis_id];
		int triad = chassis.triad;
		
		// not this AI faction
		
		if (vehicle.faction_id == aiFactionId)
			continue;
		
		// not alien
		// alien should not scare combat unit moving next to them
		
		if (vehicle.faction_id == 0)
			continue;
		
		// hostile
		
		if (!isHostile(aiFactionId, vehicle.faction_id))
			continue;
		
		// combat melee
		
		if (!isMeleeVehicle(vehicleId))
			continue;
		
		// triad
		
		switch (triad)
		{
		case TRIAD_AIR:
			{
				if (chassis.range > 0 && vehicle.movement_turns + 1 >= chassis.range)
				{
					// too long out of base
					continue;
				}
			}
			break;
			
		case TRIAD_SEA:
			{
			}
			break;
			
		case TRIAD_LAND:
			{
				// not on transport
				
				if (isVehicleOnTransport(vehicleId))
					continue;
				
			}
			break;
			
		}
		
		// verify reach intersection
		
		int vehicleMaxRange = (triad == TRIAD_LAND ? getVehicleMaxMoves(vehicleId) : getVehicleSpeed(vehicleId));
		
		for (int hostileAffectedVehicleId : hostileAffectedVehicleIds)
		{
			VEH &hostileAffectedVehicle = Vehs[hostileAffectedVehicleId];
			int hostileAffectedVehicleTriad = hostileAffectedVehicle.triad();
			
			// able to attack
			
			if ((hostileAffectedVehicleTriad == TRIAD_LAND && triad == TRIAD_SEA) || (hostileAffectedVehicleTriad == TRIAD_SEA && triad == TRIAD_LAND))
				continue;
			
			// range
			
			int hostileAffectedVehicleMaxRange = (hostileAffectedVehicleTriad == TRIAD_LAND ? getVehicleMaxMoves(hostileAffectedVehicleId) : getVehicleSpeed(hostileAffectedVehicleId));
			int combinedMaxRange = hostileAffectedVehicleMaxRange + vehicleMaxRange;
			
			int range = map_range(vehicle.x, vehicle.y, hostileAffectedVehicle.x, hostileAffectedVehicle.y);
			
			if (range <= combinedMaxRange)
			{
				reachingHostileVehicleIds.insert(vehicleId);
				aiData.hostileEndangeredVehicleIds.insert(hostileAffectedVehicleId);
			}
			
		}
		
	}
	
	// generate hostile danger zones
	
	for (int vehicleId : reachingHostileVehicleIds)
	{
		for (MoveAction &moveAction : getVehicleMoveActions(vehicleId, true))
		{
			TileInfo &tileInfo = aiData.getTileInfo(moveAction.destination);
			tileInfo.hostileDangerZone = true;
		}
		
	}
	
	// artillery (combat types)
	
	std::vector<int> artilleryAffectedVehicleIds;
	
	for (int vehicleId : aiData.vehicleIds)
	{
		// combat
		
		if (!isCombatVehicle(vehicleId))
			continue;
		
		// not on transport
		
		if (isVehicleOnTransport(vehicleId))
			continue;
		
		// collect vehicle
		
		artilleryAffectedVehicleIds.push_back(vehicleId);
		
	}
	
	// reaching artillery vehicles
	
	robin_hood::unordered_flat_set<int> reachingArtilleryVehicleIds;
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH &vehicle = Vehs[vehicleId];
		UNIT &unit = Units[vehicle.unit_id];
		CChassis &chassis = Chassis[unit.chassis_id];
		int triad = chassis.triad;
		
		// not player
		
		if (vehicle.faction_id == aiFactionId)
			continue;
		
		// hostile
		
		if (!isHostile(aiFactionId, vehicle.faction_id))
			continue;
		
		// combat artillery
		
		if (!isArtilleryVehicle(vehicleId))
			continue;
		
		// verify reach intersection
		
		int vehicleMaxRange = (triad == TRIAD_LAND ? getVehicleMaxMoves(vehicleId) : getVehicleSpeed(vehicleId));
		
		for (int artilleryAffectedVehicleId : artilleryAffectedVehicleIds)
		{
			VEH &artilleryAffectedVehicle = Vehs[artilleryAffectedVehicleId];
			int artilleryAffectedVehicleTriad = artilleryAffectedVehicle.triad();
			
			// able to attack
			
			if ((artilleryAffectedVehicleTriad == TRIAD_LAND && triad == TRIAD_SEA) || (artilleryAffectedVehicleTriad == TRIAD_SEA && triad == TRIAD_LAND))
				continue;
			
			// range
			
			int artilleryAffectedVehicleMaxRange = (artilleryAffectedVehicleTriad == TRIAD_LAND ? getVehicleMaxMoves(artilleryAffectedVehicleId) : getVehicleSpeed(artilleryAffectedVehicleId));
			int combinedMaxRange = artilleryAffectedVehicleMaxRange + vehicleMaxRange;
			
			int range = map_range(vehicle.x, vehicle.y, artilleryAffectedVehicle.x, artilleryAffectedVehicle.y);
			
			if (range <= combinedMaxRange)
			{
				reachingArtilleryVehicleIds.insert(vehicleId);
				aiData.artilleryEndangeredVehicleIds.insert(artilleryAffectedVehicleId);
			}
			
		}
		
	}
	
	// generate artillery danger zones
	
	for (int vehicleId : reachingArtilleryVehicleIds)
	{
		for (MoveAction &moveAction : getVehicleMoveActions(vehicleId, true))
		{
			TileInfo &tileInfo = aiData.getTileInfo(moveAction.destination);
			tileInfo.artilleryDangerZone = true;
		}

	}

	// enemy attacks

	for (int tileIndex = 0; tileIndex < *MapAreaTiles; tileIndex++)
	{
		TileInfo *tileInfo = &aiData.tileInfos.at(tileIndex);
		tileInfo->potentialAttacks.clear();
	}

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);

		// hostile

		if (!isHostile(aiFactionId, vehicle->faction_id))
			continue;

		if (isMeleeVehicle(vehicleId))
		{
			for (robin_hood::pair<MAP *, double> &potentialMeleeAttackTarget : getPotentialMeleeAttackTargets(vehicleId))
			{
				MAP *tile = potentialMeleeAttackTarget.first;
				double hastyCoefficient = potentialMeleeAttackTarget.second;

				TileInfo &tileInfo = aiData.getTileInfo(tile);

				tileInfo.potentialAttacks.push_back({vehicle->pad_0, hastyCoefficient, EM_MELEE});

			}

		}

		if (isArtilleryVehicle(vehicleId))
		{
			for (robin_hood::pair<MAP *, double> &potentialArtilleryAttackTarget : getPotentialArtilleryAttackTargets(vehicleId))
			{
				MAP *tile = potentialArtilleryAttackTarget.first;
				TileInfo &tileInfo = aiData.getTileInfo(tile);

				tileInfo.potentialAttacks.push_back({vehicle->pad_0, 1.0, EM_ARTILLERY});

			}

		}
		
	}
	
	Profiling::stop("populateDangerZones");
	
}

/*
Collects the hostile vehicles into stacks by tile and populates the tile values of the stacks.
Part of populateAttackTargets.
*/
void populateTargetStacks()
{
	Profiling::start("populateTargetStacks", "populateAttackTargets");
	
	debug("populateTargetStacks - %s\n", MFactions[aiFactionId].noun_faction);

	// clear enemyStacks

	aiData.enemyStacks.clear();

	// add enemy vehicles to stacks
	
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		MAP *vehicleTile = getVehicleMapTile(vehicleId);

		if (vehicleTile == nullptr)
			continue;

		TileInfo &vehicleTileInfo = aiData.tileInfos.at(vehicleTile - *MapTiles);
		
		// ignore sea aliens
		
		if (vehicle->faction_id == 0 && is_ocean(vehicleTile))
			continue;
		
		// ignore land aliens too far from player bases or colonies (if there are no bases)

		if (vehicle->faction_id == 0 && !is_ocean(vehicleTile))
		{
			if (aiFaction->base_count > 0)
			{
				if (vehicleTileInfo.baseRanges.at(TRIAD_LAND) > 6)
					continue;
			}
			else
			{
				int colonyRange = INT_MAX;
				for (int colonyVehicleId : aiData.colonyVehicleIds)
				{
					MAP *colonyVehicleTile = getVehicleMapTile(colonyVehicleId);
					int range = getRange(vehicleTile, colonyVehicleTile);
					colonyRange = std::min(colonyRange, range);
				}
				if (colonyRange > 6)
					continue;
			}
		}
		
		// hostile
		
		if (!isHostile(aiFactionId, vehicle->faction_id))
			continue;
		
		// exclude land vehicle on transport
		
		if (isVehicleOnTransport(vehicleId))
			continue;
		
		// add enemy vehicle
		
		aiData.enemyStacks[vehicleTile].addVehicle(vehicleId);
		
	}
	
	std::vector<MAP *> emptyEnemyStacks;
	
	for (robin_hood::pair<MAP const*, EnemyStackInfo> &enemyStackEntry : aiData.enemyStacks)
	{
		MAP const *enemyStackTile = enemyStackEntry.first;
		EnemyStackInfo &enemyStackInfo = enemyStackEntry.second;
		
		if (enemyStackInfo.vehiclePad0s.size() == 0)
		{
			emptyEnemyStacks.push_back(const_cast<MAP *>(enemyStackTile));
		}
		
	}
	
	for (MAP *stackTile : emptyEnemyStacks)
	{
		aiData.enemyStacks.erase(stackTile);
	}
	
	// select enemy stacks by base range
	
	for (robin_hood::pair<MAP const*, EnemyStackInfo> &enemyStackEntry : aiData.enemyStacks)
	{
		MAP const *enemyStackTile = enemyStackEntry.first;
		EnemyStackInfo &enemyStackInfo = enemyStackEntry.second;
		
		assert(isOnMap(enemyStackTile));
		
		debug("\t\t%s\n", getLocationString(enemyStackTile));
		
		// populate baseRange
		
		enemyStackInfo.baseRange = aiData.getTileInfo(enemyStackTile).nearestBaseRanges.at(TRIAD_AIR).value;
		
		// populate base/bunker/airbase
		
		enemyStackInfo.tileBase = isBaseAt(enemyStackTile);
		enemyStackInfo.tileBaseOrBunker = isBaseAt(enemyStackTile) || isBunkerAt(enemyStackTile);
		enemyStackInfo.tileAirbase = isAirbaseAt(enemyStackTile);
		enemyStackInfo.needlejetInFlight = aiData.getTileInfo(enemyStackTile).needlejetInFlight;
		enemyStackInfo.tileBaseId = base_at(getX(enemyStackTile), getY(enemyStackTile));
		
		// bombardmentDestructive
		
		enemyStackInfo.bombardmentDestructive = getMaxBombardmentDamage(TRIAD_LAND, enemyStackInfo.tile) == 1.0;
		
	}
	
	Profiling::stop("populateTargetStacks");
	
}

/*
Checks if the base is a hostile base without any vehicle.
*/
static bool isEmptyEnemyBase(int baseId)
{
	BASE *base = getBase(baseId);
	return isHostile(aiFactionId, base->faction_id) && !non_pact_unit_at(base->x, base->y, aiFactionId);
}

/*
Selects the attack targets: the enemy stacks and the empty enemy bases in one list.
The targets are taken in the order of the range from our bases until the budget counted in enemy vehicles plus bases is used up.
A target is never split: the one that crosses the budget stays, the following ones are dropped.
The dropped stacks are removed from the enemy stacks to skip their evaluation.
Part of populateAttackTargets.
*/
void selectAttackTargets()
{
	Profiling::start("selectAttackTargets", "populateAttackTargets");

	debug("selectAttackTargets - %s\n", MFactions[aiFactionId].noun_faction);

	// candidates

	std::vector<AttackTarget> candidates;

	for (robin_hood::pair<MAP const*, EnemyStackInfo> &enemyStackEntry : aiData.enemyStacks)
	{
		MAP const *enemyStackTile = enemyStackEntry.first;
		EnemyStackInfo &enemyStackInfo = enemyStackEntry.second;

		candidates.emplace_back(enemyStackTile, enemyStackInfo.tileBaseId, enemyStackInfo.baseRange);

	}

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		if (!isEmptyEnemyBase(baseId))
			continue;

		MAP const *baseTile = getBaseMapTile(baseId);

		candidates.emplace_back(baseTile, baseId, aiData.getTileInfo(baseTile).nearestBaseRanges.at(TRIAD_AIR).value);

	}

	// order by range from our bases

	std::sort
	(
		candidates.begin(),
		candidates.end(),
		[](AttackTarget const &a, AttackTarget const &b)
		{
			return a.baseRange != b.baseRange ? a.baseRange < b.baseRange : a.tile < b.tile;
		}
	);

	// select by budget

	aiData.attackTargets.clear();

	int units = 0;
	std::vector<MAP const *> droppedStackTiles;

	for (AttackTarget &candidate : candidates)
	{
		if (units >= conf.ai_combat_target_budget)
		{
			if (candidate.getStack() != nullptr)
			{
				droppedStackTiles.push_back(candidate.tile);
			}
			continue;
		}

		units += candidate.getUnits();
		aiData.attackTargets.push_back(candidate);

	}

	for (MAP const *droppedStackTile : droppedStackTiles)
	{
		aiData.enemyStacks.erase(droppedStackTile);
	}

	debug("\tcandidates=%d targets=%d units=%d budget=%d\n", (int)candidates.size(), (int)aiData.attackTargets.size(), units, conf.ai_combat_target_budget);

	Profiling::stop("selectAttackTargets");

}

/*
Populates the attack targets: the enemy stacks and the empty enemy bases in one list, each with its values.
Must follow populateEnemyBaseInfos and populateCombatEffects.
*/
void populateAttackTargets()
{
	Profiling::start("populateAttackTargets", "populateAIData");

	debug("populateAttackTargets - %s\n", MFactions[aiFactionId].noun_faction);

	populateTargetStacks();
	selectAttackTargets();
	evaluateAttackTargets();
	markGuardedAttackTargets();

	Profiling::stop("populateAttackTargets");

}

void populateCombatEffects()
{
	Profiling::start("populateCombatEffects", "populateAIData");
	
	debug("populateCombatEffects - %s\n", MFactions[aiFactionId].noun_faction);
	
	// reset combatEffects
	
	aiData.combatEffectTable.clear();
	
	// populate lists
	
	std::vector<int> &rivalFactionIds = aiData.rivalFactionIds;
	std::vector<int> &unfriendlyFactionIds = aiData.unfriendlyFactionIds;
	std::vector<int> &hostileFactionIds = aiData.hostileFactionIds;
	std::array<FactionInfo, MaxPlayerNum> &factionInfos = aiData.factionInfos;
	
	rivalFactionIds.clear();
	unfriendlyFactionIds.clear();
	hostileFactionIds.clear();
	for (FactionInfo &factionInfo : factionInfos)
	{
		factionInfo.combatUnitIds.clear();
		factionInfo.combatVehicleIds.clear();
	}
		
	// populate factions

	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		// exclude player
		
		if (factionId == aiFactionId)
			continue;
		
		rivalFactionIds.push_back(factionId);
		
		// add unfriendly faction

		if (isUnfriendly(aiFactionId, factionId))
		{
			unfriendlyFactionIds.push_back(factionId);
		}
		
		// add hostile faction
		
		if (isHostile(aiFactionId, factionId))
		{
			hostileFactionIds.push_back(factionId);
		}

	}

	// populate active units

	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		FactionInfo &factionInfo = factionInfos.at(factionId);

		for (int unitId : factionInfo.availableUnitIds)
		{
			// add to combat list
			
			if (isCombatUnit(unitId))
			{
				factionInfo.combatUnitIds.push_back(unitId);
			}
			
		}
		
	}

	// populate vehicles

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH *vehicle = getVehicle(vehicleId);
		int factionId = vehicle->faction_id;
		
		// add to combat list
		
		if (isCombatVehicle(vehicleId))
		{
			factionInfos.at(factionId).combatVehicleIds.push_back(vehicleId);
		}

	}
	
	// do not compute combatEffects
	// they are computed on demand and cached
	
	Profiling::stop("populateCombatEffects");
	
}

void populateEnemyBaseInfos()
{
	Profiling::start("populateEnemyBaseInfos", "populateAIData");
	
	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
	{
		aiData.factionInfos.at(factionId).baseIds.clear();
	}

	populateEnemyBaseCaptureGains();
	populateEnemyBaseProtectorWeights();
	
	Profiling::stop("populateEnemyBaseInfos");
	
}

void populateEnemyBaseCaptureGains()
{
	Profiling::start("populateEnemyBaseCaptureGains", "populateEnemyBaseInfos");
	
	debug("populateEnemyBaseCaptureGains - %s\n", MFactions[aiFactionId].noun_faction);

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE *base = getBase(baseId);
		int baseFactionId = base->faction_id;
		BaseInfo &baseInfo = aiData.baseInfos.at(baseId);
		
		// exclude player faction
		
		if (baseFactionId == aiFactionId)
			continue;
		
		// add to faction bases
		
		aiData.factionInfos.at(baseFactionId).baseIds.push_back(baseId);
		
		// captureGain

		baseInfo.captureGain = BASE_CAPTURE_GAIN_COEFFICIENT * baseInfo.value;

	}
	
//	if (DEBUG)
//	{
//		for (int baseId = 0; baseId < *BaseCount; baseId++)
//		{
//			BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
//			
//			debug("\t%-25s\n", getBase(baseId)->name);
//			
//			debug("\t\tcaptureGain=%7.2f\n", baseInfo.captureGain);
//			
//		}
//		
//	}
	
	Profiling::stop("populateEnemyBaseCaptureGains");
	
}

void populateEnemyBaseProtectorWeights()
{
	Profiling::start("populateEnemyBaseProtectorWeights", "populateEnemyBaseInfos");
	
	debug("populateEnemyBaseProtectorWeights - %s\n", MFactions[aiFactionId].noun_faction);
	
	// reset base values
	
	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
		baseInfo.protectorUnitWeights.clear();
	}
	
	// iterate protectors
	
	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		FactionInfo &factionInfo = aiData.factionInfos.at(factionId);
		
		// exclude player
		
		if (factionId == aiFactionId)
			continue;
		
		// faction vehicles
		
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);
			MAP *vehicleTile = getVehicleMapTile(vehicleId);
			int chassisId = vehicle->chassis_type();
			int speed = getVehicleSpeed(vehicleId);
			TileInfo &vehicleTileInfo = aiData.getVehicleTileInfo(vehicleId);
			
			// this faction
			
			if (vehicle->faction_id != factionId)
				continue;
			
			// combat
			
			if (!isCombatVehicle(vehicleId))
				continue;
			
			// land infrantry defensive unit stationed at base
			
			int stationedBase = (isBaseDefenderVehicle(vehicleId) ? vehicleTileInfo.baseId : -1);
			
			// list base weights by distance
			
			std::vector<IdDoubleValue> baseWeights;
			double sumWeight = 0.0;
			
			for (int baseId : factionInfo.baseIds)
			{
				MAP *baseTile = getBaseMapTile(baseId);
				TileInfo &baseTileInfo = aiData.getBaseTileInfo(baseId);
				
				// skip not stationed base
				
				if (stationedBase != -1 && baseId != stationedBase)
					continue;
				
				// check reachable and set defenseRange
				
				double defenseRange;
				
				switch (chassisId)
				{
				case CHS_GRAVSHIP:
					
					// always reachable
					
					defenseRange = BASE_DEFENSE_RANGE_AIR;
					
					break;
					
				case CHS_NEEDLEJET:
				case CHS_COPTER:
				case CHS_MISSILE:
					
					// same airCluster
					
					if (!isSameEnemyAirCluster(factionId, chassisId, speed, vehicleTile, baseTile))
						continue;
					
					defenseRange = BASE_DEFENSE_RANGE_AIR;
					
					break;
					
				case CHS_FOIL:
				case CHS_CRUISER:
					
					// sea base
					
					if (!baseTileInfo.ocean)
						continue;
					
					// same seaCluster
					
					if (!isSameEnemySeaCluster(factionId, vehicleTile, baseTile))
						continue;
					
					defenseRange = BASE_DEFENSE_RANGE_SEA;
					
					break;
					
				case CHS_INFANTRY:
				case CHS_SPEEDER:
				case CHS_HOVERTANK:
					
					// exclude transported
					
					if (vehicleTileInfo.ocean && !vehicleTileInfo.base)
						continue;
					
					// either land base or sea base where vehicle is located
					
					if (!(!baseTileInfo.ocean || baseTile == vehicleTile))
						continue;
					
					// same landTransportedCluster
					
					if (!isSameEnemyLandTransportedCluster(factionId, vehicleTile, baseTile))
						continue;
					
					defenseRange = BASE_DEFENSE_RANGE_LAND;
					
					break;
					
				default:
					
					debug("ERROR: unknown chassis.");
					exit(1);
					
				}
				
				int range = getRange(vehicleTile, baseTile);
				double weight = 1.0 / (2.0 + static_cast<double>(range) / defenseRange);
				baseWeights.push_back({baseId, weight});
				
				sumWeight += weight;
				
			}
			
			for (IdDoubleValue &baseWeight : baseWeights)
			{
				int baseId = baseWeight.id;
				double weight = baseWeight.value;
				BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
				
				// normalize by weight
				
				double normalizedWeight = weight / sumWeight;
				
				// add weighted protector
				
				double vehicleStrengthMultiplier = getVehicleStrenghtMultiplier(vehicleId);
				double vehicleWeight = normalizedWeight * vehicleStrengthMultiplier;
				
				if (baseInfo.protectorUnitWeights.find(vehicle->faction_id) == baseInfo.protectorUnitWeights.end())
				{
					baseInfo.protectorUnitWeights.emplace(vehicle->faction_id, robin_hood::unordered_flat_map<int, double>());
				}
				if (baseInfo.protectorUnitWeights.at(vehicle->faction_id).find(vehicle->unit_id) == baseInfo.protectorUnitWeights.at(vehicle->faction_id).end())
				{
					baseInfo.protectorUnitWeights.at(vehicle->faction_id).emplace(vehicle->unit_id, 0.0);
				}
				baseInfo.protectorUnitWeights.at(vehicle->faction_id).at(vehicle->unit_id) += vehicleWeight;
				
			}
			
		}
		
//		if (DEBUG)
//		{
//			debug("\tfactionId=%d\n", factionId);
//			
//			for (int baseId : factionInfo.baseIds)
//			{
//				BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
//				
//				debug("\t\t%-25s\n", Bases[baseId].name);
//				
//				for (robin_hood::pair<int, robin_hood::unordered_flat_map<int, double>> &protectorUnitWeightEntry : baseInfo.protectorUnitWeights)
//				{
//					int factionId = protectorUnitWeightEntry.first;
//					robin_hood::unordered_flat_map<int, double> &factionProtectorUnitWeights = protectorUnitWeightEntry.second;
//
//					for (robin_hood::pair<int, double> &factionProtectorUnitWeightEntry : factionProtectorUnitWeights)
//					{
//						int unitId = factionProtectorUnitWeightEntry.first;
//						double weight = factionProtectorUnitWeightEntry.second;
//
//						debug("\t\t\t%-24s %-32s weight=%5.2f\n", MFactions[factionId].noun_faction, Units[unitId].name, weight);
//
//					}
//					
//				}
//				
//			}
//			
//		}
		
	}
	
	Profiling::stop("populateEnemyBaseProtectorWeights");
	
}

/*
Evaluates the enemy stacks of the attack targets: unit cost, destruction gain, superiorities, combat effects.
Part of populateAttackTargets.
*/
void evaluateAttackTargets()
{
	Profiling::start("evaluateAttackTargets", "populateAttackTargets");
	
	debug("evaluateAttackTargets - %s\n", MFactions[aiFactionId].noun_faction);
	
	std::array<FactionInfo, MaxPlayerNum> &factionInfos = aiData.factionInfos;
	
	for (robin_hood::pair<MAP const*, EnemyStackInfo> &stackInfoEntry : aiData.enemyStacks)
	{
		MAP const *enemyStackTile = stackInfoEntry.first;
		EnemyStackInfo &enemyStackInfo = stackInfoEntry.second;
		
		assert(isOnMap(enemyStackTile));
		
		CombatData &combatData = enemyStackInfo.combatData;

		// ignore stacks without vehicles
		
		if (enemyStackInfo.vehiclePad0s.empty())
			continue;

		debug("\t%s\n", getLocationString(enemyStackTile));

		// averageUnitCost

		SummaryStatistics unitCostSummary;
		for (int vehiclePad0 : enemyStackInfo.vehiclePad0s)
		{
			VEH *vehicle = getVehicleByPad0(vehiclePad0);
			if (vehicle == nullptr)
				continue;

			unitCostSummary.add(vehicle->cost());

		}
		enemyStackInfo.averageUnitCost = unitCostSummary.mean();
		debug("\t\taverageUnitCost=%5.2f\n", enemyStackInfo.averageUnitCost);

		// destructionGain

		Profiling::start("calculate destructionGain", "evaluateAttackTargets");

		SummaryStatistics destructionGainSummary;
		destructionGainSummary.clear();
		for (int vehiclePad0 : enemyStackInfo.vehiclePad0s)
		{
			int vehicleId = getVehicleIdByPad0(vehiclePad0);
			if (!(vehicleId >= 0 && vehicleId < *VehCount))
				continue;

			double destructionGain = getVehicleDestructionGain(vehicleId);
			destructionGainSummary.add(destructionGain);

		}
		double averageDestructionGain = destructionGainSummary.mean();
		enemyStackInfo.destructionGain = averageDestructionGain;
		debug("\t\tdestructionGain=%5.2f\n", enemyStackInfo.destructionGain);

		Profiling::stop("calculate destructionGain");
		
		// initialize combatData

		combatData.initialize(enemyStackTile, true, enemyStackInfo.destructionGain);

		// superiorities
		
		Profiling::start("superiorities", "evaluateAttackTargets");
		
		if (isBaseAt(enemyStackTile))
		{
			   enemyStackInfo.requiredSuperiority	= 1.0 + 1.0 * conf.ai_combat_advantage;
			   enemyStackInfo.desiredSuperiority	= 1.0 + 2.0 * conf.ai_combat_advantage;
		}
		// attacking aliens (except tower) does not require minimal superiority
		else if (enemyStackInfo.alien && !enemyStackInfo.alienFungalTower)
		{
			   enemyStackInfo.requiredSuperiority	= 0.0;
			   enemyStackInfo.desiredSuperiority	= 1.0 + 2.0 * conf.ai_combat_advantage;
		}
		else
		{
			   enemyStackInfo.requiredSuperiority	= 1.0 + 1.0 * conf.ai_combat_advantage;
			   enemyStackInfo.desiredSuperiority	= 1.0 + 2.0 * conf.ai_combat_advantage;
		}
		
		Profiling::stop("superiorities");
		
		// maxTotalBombardmentEffect
		
		Profiling::start("maxTotalBombardmentEffect", "evaluateAttackTargets");
		
		debug("\t\tmaxBombardmentTotalEffect\n");
		
		double maxBombardmentDamage = getMaxBombardmentDamage(TRIAD_LAND, enemyStackTile);
		
		double maxBombardmentEffect = 0.0;
		
		for (int vehiclePad0 : enemyStackInfo.vehiclePad0s)
		{
			int vehicleId = getVehicleIdByPad0(vehiclePad0);
			if (!(vehicleId >= 0 && vehicleId < *VehCount))
				continue;

			VEH *vehicle = getVehicle(vehicleId);
			int triad = vehicle->triad();
			
			// not air in flight
			
			if (triad == TRIAD_AIR && !enemyStackInfo.tileAirbase)
				continue;
			
			// not artillery
			
			if (isArtilleryVehicle(vehicleId))
				continue;
			
			// find remaining bombardment damage
			
			double vehicleRelativeDamage = getVehicleRelativeDamage(vehicleId);
			double vehicleMaxBombardmentDamage = maxBombardmentDamage - vehicleRelativeDamage;
			
			maxBombardmentEffect += vehicleMaxBombardmentDamage;
			
			debug
			(
				"\t\t\t(%3d,%3d) %-25s %-32s"
				" vehicleMaxBombardmentDamage=%5.2f"
				"\n"
				, vehicle->x, vehicle->y, getMFaction(vehicle->faction_id)->noun_faction, vehicle->name()
				, vehicleMaxBombardmentDamage
			);
			
		}
		
		enemyStackInfo.maxBombardmentEffect = maxBombardmentEffect;
		
		debug
		(
			"\t\trequiredSuperiority=%5.2f desiredSuperiority=%5.2f"
			" maxBombardmentEffect=%5.2f"
			"\n"
			, enemyStackInfo.requiredSuperiority, enemyStackInfo.desiredSuperiority
			, enemyStackInfo.maxBombardmentEffect
		);
		
		Profiling::stop("maxTotalBombardmentEffect");

		// calculate unit offense effects
		
		Profiling::start("calculate unit offense effects", "evaluateAttackTargets");
		
		debug("\t\tunit offense effects\n");
		
		for (int ownUnitId : factionInfos.at(aiFactionId).combatUnitIds)
		{
			debug("\t\t\t[%3d] %-32s\n", ownUnitId, getUnit(ownUnitId)->name);
			
			// melee
			
			if (enemyStackInfo.isUnitCanMeleeAttackStack(ownUnitId))
			{
				int battleCount = 0;
				double totalLoss = 0.0;
				
				for (int foeVehiclePad0 : enemyStackInfo.vehiclePad0s)
				{
					int foeVehicleId = getVehicleIdByPad0(foeVehiclePad0);
					if (!(foeVehicleId >= 0 && foeVehicleId < *VehCount))
						continue;

					VEH *foeVehicle = getVehicle(foeVehicleId);
					
					double effect = combatData.getUnitCombatEffect(aiFactionId, ownUnitId, foeVehicle->faction_id, foeVehicle->unit_id, EM_MELEE, false, true);
					if (effect <= 0.0)
						continue;
					
					// the table effect is per unit and includes the tile effects, the foe vehicle morale and health come on top
					
					double foeVehicleStrengthMultiplier = getVehicleStrenghtMultiplier(foeVehicleId);
					
					effect /= foeVehicleStrengthMultiplier;
					
					// accumulate values
					
					battleCount++;
					
					double loss = 1.0 / effect;
					totalLoss += loss;
					
				}
				
				double averageLoss = (battleCount <= 0 ? 0.0 : totalLoss / static_cast<double>(battleCount));
				double averageEffect = (averageLoss <= 0.0 ? 0.0 : 1.0 / averageLoss);
				debug("\t\t\t\t%-15s %5.2f\n", "melee", averageEffect);
				
				enemyStackInfo.setUnitOffenseEffect(ownUnitId, CM_MELEE, averageEffect);
				
			}
			
			// artillery duel
			
			if (isArtilleryUnit(ownUnitId) && enemyStackInfo.artillery)
			{
				int battleCount = 0;
				double totalLoss = 0.0;
				
				for (int foeVehiclePad0 : enemyStackInfo.artilleryVehiclePad0s)
				{
					int foeVehicleId = getVehicleIdByPad0(foeVehiclePad0);
					if (!(foeVehicleId >= 0 && foeVehicleId < *VehCount))
						continue;

					VEH *foeVehicle = getVehicle(foeVehicleId);
					
					double effect = combatData.getUnitCombatEffect(aiFactionId, ownUnitId, foeVehicle->faction_id, foeVehicle->unit_id, EM_ARTILLERY, false, true);
					if (effect <= 0.0)
						continue;
					
					// the table effect is per unit and includes the tile effects, the foe vehicle morale and health come on top
					
					double foeVehicleStrengthMultiplier = getVehicleStrenghtMultiplier(foeVehicleId);
					
					effect /= foeVehicleStrengthMultiplier;
					
					// accumulate values
					
					battleCount++;
					
					double loss = 1.0 / effect;
					totalLoss += loss;
					
				}
				
				double averageLoss = (battleCount <= 0 ? 0.0 : totalLoss / static_cast<double>(battleCount));
				double averageEffect = (averageLoss <= 0.0 ? 0.0 : 1.0 / averageLoss);
				debug("\t\t\t\t%-15s %5.2f\n", "artilleryDuel", averageEffect);
				
				enemyStackInfo.setUnitOffenseEffect(ownUnitId, CM_ARTILLERY_DUEL, averageEffect);
				
			}
			
			// bombardment
			
			if (isArtilleryUnit(ownUnitId) && !enemyStackInfo.artillery && enemyStackInfo.bombardment)
			{
				double totalEffect = 0.0;
				
				for (int foeVehiclePad0 : enemyStackInfo.nonArtilleryVehiclePad0s)
				{
					int foeVehicleId = getVehicleIdByPad0(foeVehiclePad0);
					if (!(foeVehicleId >= 0 && foeVehicleId < *VehCount))
						continue;

					VEH *foeVehicle = getVehicle(foeVehicleId);
					
					double effect = combatData.getUnitCombatEffect(aiFactionId, ownUnitId, foeVehicle->faction_id, foeVehicle->unit_id, EM_ARTILLERY, false, true);
					
					if (effect <= 0.0)
						continue;
					
					// the table effect is per unit and includes the tile effects, the foe vehicle morale and health come on top
					
					double foeVehicleStrengthMultiplier = getVehicleMoraleMultiplier(foeVehicleId);
					
					effect /= foeVehicleStrengthMultiplier;
					
					// bombardment does not wear the vehicle down below its limit
					
					double minHealth = 1.0 - getMaxBombardmentDamage(static_cast<Triad>(foeVehicle->triad()), enemyStackTile);
					effect = std::min(effect, std::max(0.0, getVehicleRelativeHealth(foeVehicleId) - minHealth));
					
					// accumulate values: the health removed from the whole stack by one bombardment, in vehicles
					
					totalEffect += effect;
					
				}
				
				debug("\t\t\t\t%-15s %5.2f\n", "bombardment", totalEffect);
				
				enemyStackInfo.setUnitOffenseEffect(ownUnitId, CM_BOMBARDMENT, totalEffect);
				
			}
			
		}
		
		Profiling::stop("calculate unit offense effects");
		
		// populate protectors

		Profiling::start("populate protectors", "evaluateAttackTargets");

		for (int vehiclePad0 : enemyStackInfo.vehiclePad0s)
		{
			int vehicleId = getVehicleIdByPad0(vehiclePad0);
			if (!(vehicleId >= 0 && vehicleId < *VehCount))
				continue;

			combatData.addProtector(vehicleId);

		}

		Profiling::stop("populate protectors");
		
	}
	
	Profiling::stop("evaluateAttackTargets");
	
}

// added to the approach time in the attraction of a target:
// near the targets a turn more or less does not change the attraction much; the divisor is never below it
static constexpr double ATTRACTION_TIME_SMOOTHING = 2.0;

/*
The attraction of a target to an enemy vehicle: hostility / (approach time + smoothing) ^ ai_base_threat_attraction_power.
It depends on the ratio of the approach times, not their difference: 100 and 110 turns attract alike, 5 and 15 do not.
The threat of the vehicle to a target is this attraction relative to its most attractive target times the travel time decay at that target:
the decay falls with the approach time too, so it is part of the effective target choice.
*/
static double getTargetAttraction(double hostility, double approachTime)
{
	return hostility / pow(approachTime + ATTRACTION_TIME_SMOOTHING, conf.ai_base_threat_attraction_power);
}

/*
Whether the unit can threaten what stands on the tile: a ship (other than a sealurk) cannot attack land,
a land unit cannot attack the sea. Bombardment takes nothing and does not count.
*/
static bool isUnitThreateningTile(int unitId, MAP const *tile)
{
	bool ocean = aiData.getTileInfo(tile).ocean;
	
	switch (Units[unitId].triad())
	{
	case TRIAD_SEA:
		return ocean || unitId == BSC_SEALURK;
	case TRIAD_LAND:
		return !ocean;
	}
	
	return true;
	
}

/*
Marks the empty enemy bases an armed hostile vehicle can reach within a turn: such a base is not empty for a capturer coming later.
Part of populateAttackTargets.
*/
void markGuardedAttackTargets()
{
	for (AttackTarget &attackTarget : aiData.attackTargets)
	{
		if (attackTarget.getStack() != nullptr)
			continue;

		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);

			if (!isHostile(aiFactionId, vehicle->faction_id) || !isCombatVehicle(vehicleId))
				continue;

			if (!isUnitThreateningTile(vehicle->unit_id, attackTarget.tile))
				continue;

			// a vehicle farther than its movement points cannot be there within a turn even by roads

			if (getRange(getVehicleMapTile(vehicleId), attackTarget.tile) > getVehicleMaxMoves(vehicleId))
				continue;

			if (getVehicleApproachTime(vehicleId, attackTarget.tile) > 1.0)
				continue;

			attackTarget.guarded = true;
			debug("\tguarded %s by [%4d] %s\n", getLocationString(attackTarget.tile), vehicleId, getVehicle(vehicleId)->name());
			break;

		}

	}

}

/*
The loss of a base to an alien attack event of the given size, as a one time loss.
Every won alien attack takes one citizen and the last citizen takes the base.
A citizen is regrown in the time the nutrient box takes to refill, a base is lost for good.
*/
static double getAlienEventLoss(int baseId, int alienCount)
{
	BASE &base = Bases[baseId];
	double scale = aiData.developmentScale;

	if (alienCount >= base.pop_size)
		return scale * getBaseValue(baseId);

	int nutrientCostFactor = mod_cost_factor(aiFactionId, RSC_NUTRIENT, baseId);
	double regrowTime = std::min(scale, static_cast<double>(nutrientCostFactor * base.pop_size) / static_cast<double>(std::max(1, base.nutrient_surplus)));

	return static_cast<double>(alienCount) * getBaseExtraWorkerGain(baseId) * regrowTime;
}

/*
The worms of a fungal pop each base defends against, by base id.
The engine pops the fungus with the chance of the base eco-damage per turn and brings the worms from the 7th pop of the faction on:
the pop count over 3 of them, not more than the base size.
The base defends against them when the expected loss per turn (the chance times the loss) exceeds the cost of a defender per turn
(the mineral cost of the cheapest land combat unit over the development scale).
*/
static robin_hood::unordered_flat_map<int, int> getFungalPopWormCounts()
{
	robin_hood::unordered_flat_map<int, int> wormCounts;

	int fungalPopCount = aiFaction->clean_minerals_modifier;
	int fungalPopWormCount = fungalPopCount < 7 || project_base(FAC_VOICE_OF_PLANET) != SP_Unbuilt ? 0 : fungalPopCount / 3;

	if (fungalPopWormCount == 0)
		return wormCounts;

	int defenderMineralCost = INT_MAX;

	for (int unitId : aiData.combatUnitIds)
	{
		if (Units[unitId].triad() != TRIAD_LAND)
			continue;

		defenderMineralCost = std::min(defenderMineralCost, Rules->mineral_cost_multi * Units[unitId].cost);
	}

	if (defenderMineralCost == INT_MAX)
		return wormCounts;

	double defenderCost = getGainBonus(getResourceScore(static_cast<double>(defenderMineralCost), 0.0));

	for (int baseId : aiData.baseIds)
	{
		BASE &base = Bases[baseId];

		if (base.eco_damage <= 0)
			continue;

		int wormCount = std::min(fungalPopWormCount, static_cast<int>(base.pop_size));
		double fungalPopChance = std::min(1.0, static_cast<double>(base.eco_damage) / 100.0);
		double expectedLoss = fungalPopChance * getAlienEventLoss(baseId, wormCount);

		debug("\t%-25s fungal pop wormCount=%d chance=%5.2f expectedLoss=%5.2f defenderCost=%5.2f\n", base.name, wormCount, fungalPopChance, expectedLoss, defenderCost);

		if (expectedLoss >= defenderCost)
		{
			wormCounts.emplace(baseId, wormCount);
		}

	}

	return wormCounts;

}

/*
The alien floor: every base faces at least ai_base_threat_alien_floor random aliens, so a base is never left without a defender.
The other attackers and the fungal pop worms count toward it: the floor only tops the threat up to that count.
The floor aliens have the alien morale, and they are shaped with the rest of the threat.
*/
static void addAlienFloorThreats(robin_hood::unordered_flat_map<int, int> const &fungalPopWormCounts)
{
	double moraleMultiplier = getAlienMoraleMultiplier();

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		TileInfo &tileInfo = aiData.getTileInfo(defendData.tile);

		if (!tileInfo.base)
			continue;

		double count = 0.0;

		for (DefendDataAttacker const &attacker : defendData.attackers)
		{
			count += attacker.count;
		}

		if (auto iterator = fungalPopWormCounts.find(tileInfo.baseId); iterator != fungalPopWormCounts.end())
		{
			count += static_cast<double>(iterator->second);
		}

		double floorCount = conf.ai_base_threat_alien_floor;

		if (count >= floorCount)
			continue;

		int alienUnitId = tileInfo.ocean ? BSC_ISLE_OF_THE_DEEP : BSC_MIND_WORMS;
		defendData.addAttackerUnit(0, alienUnitId, floorCount - count, 1.0, moraleMultiplier);

	}

}

/*
Adds the fungal pop worms to the threat of the bases. They come with a known size, so they are not shaped: the base holds against all of them.
*/
static void addFungalPopThreats(robin_hood::unordered_flat_map<int, int> const &fungalPopWormCounts)
{
	double moraleMultiplier = getAlienMoraleMultiplier();

	for (auto const &[baseId, wormCount] : fungalPopWormCounts)
	{
		MAP *baseTile = getBaseMapTile(baseId);

		if (!aiData.defendLocations.contains(baseTile))
			continue;

		int alienUnitId = is_ocean(baseTile) ? BSC_ISLE_OF_THE_DEEP : BSC_MIND_WORMS;
		aiData.defendLocations.at(baseTile).addAttackerUnit(0, alienUnitId, static_cast<double>(wormCount), 1.0, moraleMultiplier);

	}

}

void evaluateDefendLocations()
{
	debug("evaluateDefendLocations - %s\n", MFactions[aiFactionId].noun_faction);

	Profiling::start("evaluateDefendLocation", "populateAIData");

	// clear container
	aiData.defendLocations.clear();

	// bases

	for (int baseId : aiData.baseIds)
	{
		MAP *tile = getBaseMapTile(baseId);
		BaseInfo &baseInfo = aiData.getBaseInfo(baseId);

		aiData.defendLocations.emplace(std::piecewise_construct, std::forward_as_tuple(tile), std::forward_as_tuple(tile, baseInfo.value));

	}
	
	// bunkers

	for (robin_hood::pair<MAP const*, BunkerInfo> &bunkerInfoEntry : aiData.bunkerInfos)
	{
		MAP const *tile = bunkerInfoEntry.first;
		BunkerInfo &bunkerInfo = bunkerInfoEntry.second;

		aiData.defendLocations.emplace(std::piecewise_construct, std::forward_as_tuple(tile), std::forward_as_tuple(tile, bunkerInfo.gain));

	}

	// no defend locations - no further processing
	if (aiData.defendLocations.empty())
	{
		Profiling::stop("evaluateDefendLocation");
		return;
	}

	// collect each faction other potential targets
	// only hostile targets included for other factions

	std::array<std::vector<MAP const *>, MaxPlayerNum> factionOtherAttackTargets;

	for (int factionId = 0; factionId < MaxPlayerNum; ++factionId)
	{
		// unfriendly
		if (isFriendly(aiFactionId,factionId))
			continue;

		// other faction bases
		for (int baseId = 0; baseId < *BaseCount; ++baseId)
		{
			BASE const &base = Bases[baseId];
			MAP *baseTile = getBaseMapTile(baseId);

			// other faction
			if (base.faction_id == aiFactionId)
				continue;

			// hostile to other faction
			if (!isHostile(factionId, base.faction_id))
				continue;

			factionOtherAttackTargets[factionId].push_back(baseTile);

		}

	}

	// evaluate threat

	Profiling::start("evaluate threat", "evaluateDefendLocation");

	// journal: the raw count of every location by the approach time of its attackers (up to 1, 3, 8 turns and beyond)

	bool journalThreat = autoplay_journal_wanted();
	robin_hood::unordered_flat_map<MAP const *, std::array<double, 4>> journalThreatBands;

	debug("vehicles\n");
	for (int vehicleId = 0; vehicleId < *VehCount; ++vehicleId)
	{
		VEH &vehicle = Vehs[vehicleId];
		MAP *vehicleTile = getVehicleMapTile(vehicleId);

		// unfriendly
		if (isFriendly(aiFactionId, vehicle.faction_id))
			continue;

		// combat
		if (!isCombatVehicle(vehicleId))
			continue;

		// ignore infantry defensive vehicle at base
		if (isInfantryDefensiveVehicle(vehicleId) && map_base(vehicleTile))
			continue;

		// alien artillery acts alone: a bombardment neither destroys the units in a base nor captures it
		if (vehicle.faction_id == 0 && isLandArtilleryVehicle(vehicleId))
			continue;

		// threat coefficient
		double threatCoefficient = aiData.factionInfos[vehicle.faction_id].threatCoefficient;

		// find approach times and attractions
		// the vehicle is not split between targets: a deliberate enemy picks one of them, so every target it can reach is at risk of all of it
		// a target counts relative to the most attractive one, ours or another faction's: a vehicle nearer another front counts less here

		robin_hood::unordered_flat_map<MAP const *, double> defendLocationApproachTimes;
		robin_hood::unordered_flat_map<MAP const *, double> defendLocationApproachTimeCoefficients;
		robin_hood::unordered_flat_map<MAP const *, double> defendLocationAttractions;
		double maxAttraction = 0.0;

		for (auto const &[tile, defendData] : aiData.defendLocations)
		{
			// an alien sealurk may attack the units ashore, but it does not capture a land base
			bool threatening = isUnitThreateningTile(vehicle.unit_id, defendData.tile) && !(vehicle.faction_id == 0 && vehicle.triad() == TRIAD_SEA && !aiData.getTileInfo(defendData.tile).ocean);

			double approachTime = threatening ? getVehicleApproachTime(vehicleId, defendData.tile) : INF;
			defendLocationApproachTimes[defendData.tile] = approachTime;
			double approachTimeCoefficient = approachTime == INF ? 0.0 : getBaseThreatApproachCoefficient(approachTime);
			defendLocationApproachTimeCoefficients[defendData.tile] = approachTimeCoefficient;

			if (approachTime == INF)
			{
				defendLocationAttractions[defendData.tile] = 0.0;
			}
			else
			{
				double attractionThreatCoeficient = isHostile(aiFactionId, vehicle.faction_id) ? 1.0 : isNeutral(aiFactionId, vehicle.faction_id) ? 0.1 : 0.0;
				double attraction = getTargetAttraction(attractionThreatCoeficient, approachTime);
				defendLocationAttractions[defendData.tile] = attraction;

				maxAttraction = std::max(maxAttraction, attraction);

			}

		}

		for (MAP const *attackTarget : factionOtherAttackTargets[vehicle.faction_id])
		{
			if (!isUnitThreateningTile(vehicle.unit_id, attackTarget))
				continue;
			
			double approachTime = getVehicleApproachTime(vehicleId, attackTarget);
			if (approachTime == INF)
				continue;

			// attractionCoeficient = 1.0: hostile other targets only
			double attractionThreatCoeficient = 1.0;
			double attraction = getTargetAttraction(attractionThreatCoeficient, approachTime);

			maxAttraction = std::max(maxAttraction, attraction);

		}

		// the vehicle threatens nobody: it can reach nothing, or it is not hostile to us and has nothing else to attack
		if (maxAttraction == 0.0)
			continue;

		// find attraction coefficients

		robin_hood::unordered_flat_map<MAP const *, double> defendLocationAttractionCoefficients;

		for (auto const &[tile, defendData] : aiData.defendLocations)
		{
			defendLocationAttractionCoefficients[defendData.tile] = defendLocationAttractions.contains(defendData.tile) ? defendLocationAttractions.at(defendData.tile) / maxAttraction : 0.0;
		}

		// collect defend location attackers

		int journalLocations = 0;
		double journalCountSum = 0.0;
		double journalCountMax = 0.0;

		debug("\t%s %-24s %-32s\n", getLocationString(getVehicleMapTile(vehicleId)), MFactions[vehicle.faction_id].noun_faction, Units[vehicle.unit_id].name);
		for (auto &[tile, defendData] : aiData.defendLocations)
		{
			if (!defendLocationApproachTimes.contains(defendData.tile) || !defendLocationApproachTimeCoefficients.contains(defendData.tile) || !defendLocationAttractionCoefficients.contains(defendData.tile))
				continue;

			double approachTime = defendLocationApproachTimes.at(defendData.tile);
			double approachTimeCoefficient = defendLocationApproachTimeCoefficients.at(defendData.tile);
			double attractionCoefficient = defendLocationAttractionCoefficients.at(defendData.tile);

			// expected presence of the vehicle at the location; its health and morale are accounted for in the vehicle
			double count = threatCoefficient * approachTimeCoefficient * attractionCoefficient;
			defendData.addAttackerVehicle(vehicleId, count);

			if (journalThreat && count > 0.0)
			{
				int band = approachTime <= 1.0 ? 0 : approachTime <= 3.0 ? 1 : approachTime <= 8.0 ? 2 : 3;
				journalThreatBands[defendData.tile][band] += count;
				journalLocations++;
				journalCountSum += count;
				journalCountMax = std::max(journalCountMax, count);
				autoplay_journal_threat_pair(aiFactionId, vehicleId, getX(defendData.tile), getY(defendData.tile), approachTime, count);
			}

			if constexpr (TRACE)
			{
				debug
				(
					"\t\t%s count=%5.2f threatCoefficient=%5.2f approachTime=%5.2f approachTimeCoefficient=%5.2f attractionCoefficient=%5.2f\n"
					, getLocationString(defendData.tile), count, threatCoefficient, approachTime, approachTimeCoefficient, attractionCoefficient
				);
			}

		}

		if (journalThreat && journalLocations > 0)
		{
			autoplay_journal_threat_attacker(aiFactionId, vehicleId, journalLocations, journalCountSum, journalCountMax);
		}

	}

	// reduce not hostile threats to max one

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		// compute not hostile threats

		robin_hood::unordered_flat_map<int, double> notHostileFactionThreats;

		for (DefendDataAttacker const &attacker : defendData.attackers)
		{
			// not hostile
			if (isHostile(aiFactionId, attacker.factionId))
				continue;

			notHostileFactionThreats[attacker.factionId] += attacker.getPower();

		}

		// no not hostile threats
		if (notHostileFactionThreats.empty())
			continue;

		// select max not hostile threat
		auto maxNotHostileFactionThreatIterator = std::max_element(notHostileFactionThreats.begin(), notHostileFactionThreats.end(), [](auto const &a, auto const &b) { return a.second < b.second; });
		int maxNotHostileFactionThreatFactionId = maxNotHostileFactionThreatIterator->first;

		// remove sub max non hostile threats

		for (auto iterator = defendData.attackers.begin(); iterator != defendData.attackers.end(); )
		{
			DefendDataAttacker const &attacker = *iterator;

			// not hostile
			if (isHostile(aiFactionId, attacker.factionId))
			{
				++iterator;
				continue;
			}

			// not max not hostile
			if (attacker.factionId == maxNotHostileFactionThreatFactionId)
			{
				++iterator;
				continue;
			}

			// erase element — returns next valid iterator
			iterator = defendData.attackers.erase(iterator);

		}

	}

	// drop negligible attackers after the expected counts of the vehicles are accumulated and merged

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		defendData.attackers.erase
		(
			std::remove_if(defendData.attackers.begin(), defendData.attackers.end(), [](DefendDataAttacker const &attacker) { return attacker.count < DEFEND_MIN_ATTACKER_COUNT; }),
			defendData.attackers.end()
		);

	}

	if (journalThreat)
	{
		for (auto const &[tile, defendData] : aiData.defendLocations)
		{
			double rawCount = 0.0;

			for (DefendDataAttacker const &attacker : defendData.attackers)
			{
				rawCount += attacker.count;
			}

			std::array<double, 4> bands {};

			if (journalThreatBands.contains(tile))
			{
				bands = journalThreatBands.at(tile);
			}

			autoplay_journal_threat(aiFactionId, getX(tile), getY(tile), bands.data(), rawCount);

		}

	}

	// alien floor: every base faces at least a few random aliens, shaped with the rest of the threat

	robin_hood::unordered_flat_map<int, int> fungalPopWormCounts = getFungalPopWormCounts();
	addAlienFloorThreats(fungalPopWormCounts);

	// threat shape: the expected attacker count N of a location becomes multiplier * N + margin * N^exponent, every attacker in proportion, so the attacker mix is kept
	// the threat evaluation overstates the mean of the attacks that really come: the multiplier is the mean correction (ai_base_threat_multiplier)
	// the attacks scatter around their mean: the margin with the exponent 0.5 is a Poisson allowance in standard deviations, relatively large for a small threat

	for (auto &[tile, defendData] : aiData.defendLocations)
	{
		double expectedCount = 0.0;

		for (DefendDataAttacker const &attacker : defendData.attackers)
		{
			expectedCount += attacker.count;
		}

		if (expectedCount <= 0.0)
			continue;

		double shapeMultiplier = conf.ai_base_threat_multiplier + conf.ai_base_threat_margin * pow(expectedCount, conf.ai_base_threat_exponent - 1.0);

		for (DefendDataAttacker &attacker : defendData.attackers)
		{
			attacker.count *= shapeMultiplier;
		}

		debug("\t%s expectedCount=%5.2f shapeMultiplier=%5.2f\n", getLocationString(defendData.tile), expectedCount, shapeMultiplier);

	}

	// fungal pop worms: they come with a known size, so they are not shaped

	addFungalPopThreats(fungalPopWormCounts);

	Profiling::stop("evaluate threat");

	Profiling::stop("evaluateDefendLocation");

//	if constexpr (DEBUG)
//	{
//		debug("defend locations\n");
//		for (auto const &[tile, defendData] : aiData.defendLocations)
//		{
//			debug("\t%s\n", getLocationString(defendData.tile));
//
//			for (DefendDataAttacker const &attacker : defendData.attackers)
//			{
//				debug("\t\t%-24s %-32s %5.2f\n", MFactions[attacker.factionId].noun_faction, Units[attacker.unitId].name, attacker.health);
//			}
//
//		}
//
//	}
	
}

/*
Defense experiment (-defenseexperiment): how the defender efficiency depends on the share of attacker artillery
and on the expected number of bombardment rounds.
The location is the first base of the faction, attacked by proxies of the best melee and the best artillery unit of the faction.
Written once per faction as E records as soon as all needed units exist.
*/
static void runDefenseExperiment()
{
	static robin_hood::unordered_flat_set<int> doneFactionIds;

	if (doneFactionIds.contains(aiFactionId) || aiData.baseIds.empty())
		return;

	// find the units

	int attackerMeleeUnitId = -1;
	int attackerArtilleryUnitId = -1;
	int infantryUnitId = -1;
	int armoredArtilleryUnitId = -1;
	int weakArtilleryUnitId = -1;

	for (int unitId : aiData.combatUnitIds)
	{
		UNIT *unit = getUnit(unitId);
		int offenseValue = unit->offense_value();
		int defenseValue = unit->defense_value();

		// conventional units only
		if (offenseValue <= 0 || defenseValue <= 0)
			continue;

		if (isLandArtilleryUnit(unitId))
		{
			if (attackerArtilleryUnitId == -1 || offenseValue > getUnit(attackerArtilleryUnitId)->offense_value())
			{
				attackerArtilleryUnitId = unitId;
			}

			if (armoredArtilleryUnitId == -1 || defenseValue > getUnit(armoredArtilleryUnitId)->defense_value())
			{
				armoredArtilleryUnitId = unitId;
			}

			if (weakArtilleryUnitId == -1 || defenseValue < getUnit(weakArtilleryUnitId)->defense_value())
			{
				weakArtilleryUnitId = unitId;
			}

		}
		else if (isInfantryDefensiveUnit(unitId))
		{
			if (infantryUnitId == -1 || defenseValue > getUnit(infantryUnitId)->defense_value())
			{
				infantryUnitId = unitId;
			}

		}
		else if (isMeleeUnit(unitId) && unit->triad() == TRIAD_LAND)
		{
			if (attackerMeleeUnitId == -1 || offenseValue > getUnit(attackerMeleeUnitId)->offense_value())
			{
				attackerMeleeUnitId = unitId;
			}

		}

	}

	if (attackerMeleeUnitId == -1 || attackerArtilleryUnitId == -1 || infantryUnitId == -1 || armoredArtilleryUnitId == -1 || weakArtilleryUnitId == -1)
		return;

	// wait for different artillery units to compare unless the game is long
	if (armoredArtilleryUnitId == weakArtilleryUnitId && *CurrentTurn < 150)
		return;

	doneFactionIds.insert(aiFactionId);

	// list the land artillery designs: offense, defense, chassis, cost
	for (int unitId : aiData.combatUnitIds)
	{
		if (isLandArtilleryUnit(unitId))
		{
			UNIT *unit = getUnit(unitId);
			autoplay_journal_experiment(aiFactionId, unit->offense_value(), unit->defense_value(), unit->chassis_id, false, "design", unit->name, unit->cost);
		}

	}

	MAP const *tile = getBaseMapTile(aiData.baseIds.front());

	// total attacker power

	constexpr double THREAT = 1.5;

	std::array<std::pair<int, char const *>, 3> candidates
	{{
		{infantryUnitId, "infantry"},
		{armoredArtilleryUnitId, "armored artillery"},
		{weakArtilleryUnitId, "weak artillery"},
	}};

	double savedRounds = conf.ai_base_threat_bombardment_rounds;

	for (double rounds : {1.0, 2.0, 3.0, 5.0})
	{
		conf.ai_base_threat_bombardment_rounds = rounds;

		for (double artilleryShare : {0.0, 0.25, 0.5, 0.75, 1.0})
		{
			for (int defenders : {0, 1})
			{
				DefendData defendData(tile, 1.0);

				defendData.addAttackerUnit(aiFactionId, attackerMeleeUnitId, (1.0 - artilleryShare) * THREAT, 1.0, 1.0);
				defendData.addAttackerUnit(aiFactionId, attackerArtilleryUnitId, artilleryShare * THREAT, 1.0, 1.0);

				if (defenders > 0)
				{
					defendData.addDefenderUnit(aiFactionId, infantryUnitId, 1.0);
				}

				bool sufficient = defendData.isSufficient();

				for (auto const &[unitId, name] : candidates)
				{
					autoplay_journal_experiment(aiFactionId, rounds, artilleryShare, defenders, sufficient, name, getUnit(unitId)->name, defendData.getUnitEfficiency(aiFactionId, unitId, 1.0));
				}

			}

		}

	}

	conf.ai_base_threat_bombardment_rounds = savedRounds;

}

/*
Writes the attack targets to the journal.
*/
void journalAttackTargets()
{
	if (!autoplay_journal_wanted())
		return;

	for (AttackTarget const &attackTarget : aiData.attackTargets)
	{
		EnemyStackInfo *stack = attackTarget.getStack();

		autoplay_journal_target
		(
			aiFactionId,
			getX(attackTarget.tile),
			getY(attackTarget.tile),
			attackTarget.baseId,
			stack == nullptr ? 0 : static_cast<int>(stack->vehiclePad0s.size()),
			attackTarget.getUnits(),
			attackTarget.baseRange,
			attackTarget.getDestroyGain(),
			attackTarget.getCaptureGain()
		);

	}

}

/*
Writes the defense computation of every base to the journal.
Called after defenders are assigned.
*/
void journalDefendLocations()
{
	if (!autoplay_journal_wanted())
		return;

	for (int baseId : aiData.baseIds)
	{
		auto defendDataIterator = aiData.defendLocations.find(getBaseMapTile(baseId));
		if (defendDataIterator == aiData.defendLocations.end())
			continue;
		DefendData &defendData = defendDataIterator->second;

		double attackerPower = defendData.getAttackerPower();

		int probeUnitId = -1;
		for (int unitId : aiData.combatUnitIds)
		{
			if (isInfantryDefensiveUnit(unitId) && isBaseCanBuildUnit(baseId, unitId) && (probeUnitId == -1 || getUnit(unitId)->defense_value() > getUnit(probeUnitId)->defense_value()))
			{
				probeUnitId = unitId;
			}

		}

		double probeEfficiency = probeUnitId == -1 ? 0.0 : defendData.getUnitEfficiency(aiFactionId, probeUnitId, 1.0);

		// the multiple of the expected threat the present defense holds, and one reference defender (the probe unit) alone

		double threatMultiple = defendData.getPresentThreatMultiple();
		double referenceThreatMultiple = -1.0;

		if (probeUnitId != -1)
		{
			DefendData referenceDefendData(defendData.tile, 0.0);
			referenceDefendData.attackers = defendData.attackers;
			referenceDefendData.addDefenderUnit(aiFactionId, probeUnitId, 1.0);
			referenceThreatMultiple = referenceDefendData.getPresentThreatMultiple();
		}

		// readiness: the present defense
		autoplay_journal_defend(baseId, static_cast<int>(defendData.attackers.size()), attackerPower, static_cast<int>(defendData.defenders.size()), defendData.isPresentSufficient(), probeUnitId, probeEfficiency,
			threatMultiple, referenceThreatMultiple);

	}


	if (autoplay.defenseExperiment)
	{
		runDefenseExperiment();
	}

}

void evaluateBaseProbeDefense()
{
	Profiling::start("evaluateBaseDefense", "populateAIData");
	
	debug("evaluateBaseProbeDefense - %s\n", MFactions[aiFactionId].noun_faction);
	
	// evaluate base threat
	
	Profiling::start("evaluate base threat", "evaluateBaseDefense");
	
	for (int baseId : aiData.baseIds)
	{
		BASE *base = &(Bases[baseId]);
		MAP *baseTile = getBaseMapTile(baseId);
		bool baseTileOcean = is_ocean(baseTile);
		BaseInfo &baseInfo = aiData.getBaseInfo(baseId);
		
		BaseProbeData &baseProbeData = baseInfo.probeData;
		baseProbeData.clear();
		
		debug
		(
			"\t%-25s"
			"\n"
			, base->name
		);
		
		// calculate foe strength
		
		Profiling::start("calculate foe strength", "evaluate base threat");
		
		debug("\t\tbase foeMilitaryStrength\n");

		double safeTime = DBL_MAX;
		double totalWeight = 0.0;
		
		for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
		{
			VEH *vehicle = getVehicle(vehicleId);
			MAP *vehicleTile = getVehicleMapTile(vehicleId);
			int chassisId = vehicle->chassis_type();
			UNIT *unit = &(Units[vehicle->unit_id]);
			CChassis *chassis = &(Chassis[unit->chassis_id]);
			int triad = chassis->triad;
			int speed = getVehicleSpeed(vehicleId);
			
			// other faction
			
			if (vehicle->faction_id == aiFactionId)
				continue;
			
			// probe
			
			if (!isProbeVehicle(vehicleId))
				continue;
			
			// ocean base
			if (baseTileOcean)
			{
				switch (triad)
				{
				case TRIAD_AIR:
					
					// same enemy air combat cluster for air vehicle
					
					if (!isSameEnemyAirCluster(vehicle->faction_id, chassisId, speed, vehicleTile, baseTile))
						continue;
					
					break;
					
				case TRIAD_SEA:
					
					// same enemy sea combat cluster for sea vehicle
					
					if (!isSameEnemySeaCluster(vehicle->faction_id, vehicleTile, baseTile))
						continue;
					
					break;
					
				case TRIAD_LAND:
					
					if (vehicle_has_ability(vehicleId, ABL_AMPHIBIOUS))
					{
						// same land combat cluster for amphibious land vehicle
						
						if (!isSameEnemyLandTransportedCluster(vehicle->faction_id, vehicleTile, baseTile))
							continue;
						
					}
					else
					{
						// non-amphibious land vehicle cannot attack ocean base
						
						continue;
						
					}
					
				}
				
			}
			// land base
			else
			{
				switch (triad)
				{
				case TRIAD_AIR:
					
					// same enemy air combat cluster for air vehicle
					
					if (!isSameEnemyAirCluster(vehicle->faction_id, chassisId, speed, vehicleTile, baseTile))
						continue;
					
					break;
					
				case TRIAD_SEA:
					
					// sea vehicle need to get next to coast base
					
					{
						bool accessible = false;
						for (MAP *adjacentTile : getAdjacentTiles(baseTile))
						{
							if (isSameEnemySeaCluster(vehicle->faction_id, vehicleTile, adjacentTile))
							{
								accessible = true;
								break;
							}
						}
						
						if (!accessible)
							continue;
						
					}
					
					break;
					
				case TRIAD_LAND:
					
					// same land combat cluster for land vehicle
					
					if (!isSameEnemyLandTransportedCluster(vehicle->faction_id, vehicleTile, baseTile))
						continue;
					
				}
				
			}
			
			// threat coefficient
			
			double threatCoefficient = aiData.factionInfos[vehicle->faction_id].threatCoefficient;
			
			// offense multiplier
			
			double offenseMultiplier = getVehicleStrenghtMultiplier(vehicleId);
			
			// defense multiplier
			
			double defenseMultiplier = 1.0 / (getBaseDefenseMultiplier(baseId, static_cast<ExtendedTriad>(4)) * getSensorDefenseMultiplier(aiFactionId, baseTile));
			
			if (defenseMultiplier <= 0.0)
			{
				debug("ERROR: defenseMultiplier <= 0.0\n");
				continue;
			}
			
			// approach time coefficient
			
			double approachTime = getVehicleApproachTime(vehicleId, baseTile);
			if (approachTime == INF)
				continue;
			
			double approachTimeCoefficient = getBaseThreatTravelTimeCoefficient(approachTime);

			// safeTime

			safeTime = std::min(safeTime, approachTime);

			// weight
			
			double weight = threatCoefficient * offenseMultiplier * defenseMultiplier * approachTimeCoefficient;
			totalWeight += weight;
			
			debug
			(
				"\t\t\t(%3d,%3d) %-32s"
				" weight=%5.2f"
				" offenseMultiplier=%5.2f"
				" defenseMultiplier=%5.2f"
				" approachTime=%7.2f approachTimeCoefficient=%5.2f"
				" safeTime=%7.2f"
				"\n"
				, vehicle->x, vehicle->y, Units[vehicle->unit_id].name
				, weight
				, offenseMultiplier
				, defenseMultiplier
				, approachTime, approachTimeCoefficient
				, safeTime
			);
			
		}
		
		Profiling::stop("calculate foe strength");
		
		// compute required protection
		
		Profiling::start("compute required protection", "evaluate base threat");
		
		double requiredEffect = sqrt(totalWeight);
		baseInfo.probeData.requiredEffect = requiredEffect;
		baseInfo.probeData.safeTime = safeTime;
		
		debug
		(
			"\t\trequiredEffect=%5.2f"
			" conf.ai_combat_advantage=%5.2f"
			" totalWeight=%5.2f"
			" safeTime=%7.2f"
			"\n"
			, requiredEffect
			, conf.ai_combat_advantage
			, totalWeight
			, safeTime
		);
		
		Profiling::stop("compute required protection");
		
	}
	
	Profiling::stop("evaluate base threat");
	
	Profiling::stop("evaluateBaseDefense");
	
}

/*
Designs units.
This function works before AI Data are populated and should not rely on them.
*/
void designUnits()
{
	Profiling::start("designUnits", "strategy");
	
	// get best values
	
	VehWeapon bestWeapon = getFactionBestWeapon(aiFactionId);
	VehArmor bestArmor = getFactionBestArmor(aiFactionId);
	VehArmor bestPrototypedArmor = getFactionBestPrototypedArmor(aiFactionId);
	VehArmor attackerArmor = getFactionBestArmor(aiFactionId, bestWeapon);
	VehWeapon defenderWeapon = getFactionBestWeapon(aiFactionId, (bestArmor + 1) / 2);
	VehChassis fastLandChassis = (has_chassis(aiFactionId, CHS_HOVERTANK) ? CHS_HOVERTANK : CHS_SPEEDER);
	VehChassis fastSeaChassis = (has_chassis(aiFactionId, CHS_CRUISER) ? CHS_CRUISER : CHS_FOIL);
	VehReactor bestReactor = best_reactor(aiFactionId);
	
	// fast colony
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastLandChassis, fastSeaChassis},
		{WPN_COLONY_MODULE},
		{ARM_NO_ARMOR},
		{
			{},
		},
		bestReactor,
		PLAN_COLONY,
		nullptr
	);
	
	// former: land and sea only, an air former is not used (see populateUnits)

	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastLandChassis, fastSeaChassis},
		{WPN_TERRAFORMING_UNIT},
		{ARM_NO_ARMOR},
		{
			{ABL_ID_SUPER_TERRAFORMER, ABL_ID_CLEAN_REACTOR, ABL_ID_FUNGICIDAL, ABL_ID_TRANCE, },
		},
		bestReactor,
		PLAN_TERRAFORM,
		nullptr
	);
	
	// protected crawler
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY, CHS_FOIL},
		{WPN_SUPPLY_TRANSPORT},
		{bestArmor},
		{
			{ABL_ID_CLEAN_REACTOR, ABL_ID_TRANCE, },
		},
		bestReactor,
		PLAN_SUPPLY,
		nullptr
	);
	
	// police defender
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{defenderWeapon},
		{bestArmor},
		{
			{ABL_ID_POLICE_2X, ABL_ID_CLEAN_REACTOR, ABL_ID_AAA, ABL_ID_TRANCE, },
		},
		bestReactor,
		PLAN_DEFENSE,
		nullptr
	);
	
	// regular defender
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{defenderWeapon},
		{bestArmor},
		{
			{ABL_ID_AAA, ABL_ID_CLEAN_REACTOR, },
			{ABL_ID_COMM_JAMMER, ABL_ID_CLEAN_REACTOR, },
			{ABL_ID_TRANCE, ABL_ID_CLEAN_REACTOR, },
		},
		bestReactor,
		PLAN_DEFENSE,
		nullptr
	);
	
	// land armored infantry attackers
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{bestWeapon},
		{attackerArmor},
		{
			// plain
			{},
			// protected against fast and air units
			{ABL_ID_COMM_JAMMER},
			{ABL_ID_AAA},
			// fast and deadly in field
			{ABL_ID_SOPORIFIC_GAS, ABL_ID_ANTIGRAV_STRUTS},
			// fast and deadly against bases
			{ABL_ID_BLINK_DISPLACER, ABL_ID_ANTIGRAV_STRUTS},
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);
	
	// land fast attackers
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastLandChassis},
		{bestWeapon},
		{attackerArmor},
		{
			// plain
			{},
			// anti native
			{ABL_ID_EMPATH, },
			// next to shore sea base attacker
			{ABL_ID_AMPHIBIOUS, ABL_ID_BLINK_DISPLACER, },
			// fast and deadly in field
			{ABL_ID_SOPORIFIC_GAS, ABL_ID_ANTIGRAV_STRUTS, },
			// fast and deadly against bases
			{ABL_ID_BLINK_DISPLACER, ABL_ID_ANTIGRAV_STRUTS, },
			// anti air
			{ABL_ID_AIR_SUPERIORITY, ABL_ID_ANTIGRAV_STRUTS, },
			// anti anti fast
			{ABL_ID_DISSOCIATIVE_WAVE, ABL_ID_BLINK_DISPLACER, },
		},
		bestReactor,
		PLAN_OFFENSE,
		nullptr
	);
	
	// land artillery
	// location defenders do not need speed: the infantry chassis is the cheapest
	// armored for counter battery and melee defense, unarmored as a cheaper counter battery specialist
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{bestWeapon},
		{bestArmor, ARM_NO_ARMOR},
		{
			{ABL_ID_ARTILLERY, },
		},
		bestReactor,
		PLAN_OFFENSE,
		nullptr
	);
	
	// land paratroopers
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{bestWeapon},
		{bestArmor},
		{
			{ABL_ID_DROP_POD, ABL_ID_BLINK_DISPLACER, },
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);
	
	// ships
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastSeaChassis},
		{bestWeapon},
		{attackerArmor},
		{
			// plain
			{},
			// air defended
			{ABL_ID_AAA, ABL_ID_SOPORIFIC_GAS, },
			// anti air
			{ABL_ID_AIR_SUPERIORITY, ABL_ID_SOPORIFIC_GAS, },
			// anti base
			{ABL_ID_BLINK_DISPLACER, ABL_ID_SOPORIFIC_GAS, },
			// pirates
			{ABL_ID_MARINE_DETACHMENT, ABL_ID_SOPORIFIC_GAS, },
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);
	
	// armored transport
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastSeaChassis},
		{WPN_TROOP_TRANSPORT},
		{bestArmor},
		{
			// heavy
			{ABL_ID_HEAVY_TRANSPORT, ABL_ID_CLEAN_REACTOR, },
			// air protected
			{ABL_ID_HEAVY_TRANSPORT, ABL_ID_AAA, ABL_ID_CLEAN_REACTOR, },
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);
	
	// defensive probe
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{CHS_INFANTRY},
		{WPN_PROBE_TEAM},
		{ARM_NO_ARMOR},
		{
			{},
		},
		bestReactor,
		PLAN_COMBAT,
		"Infantry Probe Team"
	);
	
	// armored land probe
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastLandChassis},
		{WPN_PROBE_TEAM},
		{bestPrototypedArmor},
		{
			// air protected
			{ABL_ID_AAA, ABL_ID_ANTIGRAV_STRUTS, },
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);
	
	// armored sea probe
	
	proposeMultiplePrototypes
	(
		aiFactionId,
		{fastSeaChassis},
		{WPN_PROBE_TEAM},
		{bestPrototypedArmor},
		{
			// air protected
			{ABL_ID_AAA, ABL_ID_ANTIGRAV_STRUTS, },
		},
		bestReactor,
		PLAN_COMBAT,
		nullptr
	);

	// gravship probe: the only air probe

	if (has_chassis(aiFactionId, CHS_GRAVSHIP))
	{
		proposeMultiplePrototypes
		(
			aiFactionId,
			{CHS_GRAVSHIP},
			{WPN_PROBE_TEAM},
			{bestPrototypedArmor},
			{
				{},
			},
			bestReactor,
			PLAN_COMBAT,
			nullptr
		);
	}

	
	// --------------------------------------------------
	// reinstate units
	// --------------------------------------------------
	
	// find Trance Scout Patrol
	
	int tranceScoutPatrolUnitId = -1;
	
	for (int unitId : aiFactionInfo->availableUnitIds)
	{
		UNIT *unit = getUnit(unitId);
		int unitOffenseValue = getUnitOffenseValue(unitId);
		int unitDefenseValue = getUnitDefenseValue(unitId);
		
		if (unit->chassis_id == CHS_INFANTRY && unitOffenseValue == 1 && unitDefenseValue == 1 && isUnitHasAbility(unitId, ABL_ID_TRANCE))
		{
			tranceScoutPatrolUnitId = unitId;
			break;
		}
		
	}
	
	if (tranceScoutPatrolUnitId == -1)
	{
		// reinstate Scout Patrol if Trance Scout Patrol is not available to faction
		
		reinstateUnit(BSC_SCOUT_PATROL, aiFactionId);
		
	}
	else
	{
		// reinstate Trance Scout Patrol
		
		reinstateUnit(tranceScoutPatrolUnitId, aiFactionId);
		
	}
	
	Profiling::stop("designUnits");
	
}

/*
Propose multiple prototype combinations.
*/
void proposeMultiplePrototypes(int factionId, std::vector<VehChassis> chassisIds, std::vector<VehWeapon> weaponIds, std::vector<VehArmor> armorIds, std::vector<std::vector<VehAbl>> potentialAbilityIdSets, VehReactor reactor, VehPlan plan, char const *name)
{
	size_t allowedAbilityCount = (has_tech(Rules->tech_preq_allow_2_spec_abil, factionId) ? 2U : 1U);
	
	for (VehChassis chassisId : chassisIds)
	{
		if (!has_chassis(factionId, chassisId))
			continue;
		
		for (VehWeapon weaponId : weaponIds)
		{
			if (!has_weapon(factionId, weaponId))
				continue;
			
			for (VehArmor armorId : armorIds)
			{
				if (!has_armor(factionId, armorId))
					continue;
				
				for (std::vector<VehAbl> potentialAbilityIdSet : potentialAbilityIdSets)
				{
					std::vector<VehAbl> abilityIdSets;
					
					for (VehAbl potentialAbilityId : potentialAbilityIdSet)
					{
						if (!has_tech(Ability[potentialAbilityId].preq_tech, factionId))
							continue;
						
						abilityIdSets.push_back(potentialAbilityId);
						
						if (abilityIdSets.size() >= allowedAbilityCount)
							break;
						
					}
					
					checkAndProposePrototype(factionId, chassisId, weaponId, armorId, abilityIdSets, reactor, plan, name);
					
				}

			}

		}

	}

}

/*
Verify proposed prototype is allowed and propose it if yes.
Verifies all technologies are available and abilities area allowed.
*/
void checkAndProposePrototype(int factionId, VehChassis chassisId, VehWeapon weaponId, VehArmor armorId, std::vector<VehAbl> abilityIdSet, VehReactor reactor, VehPlan plan, char const *name)
{
	size_t allowedAbilityCount = (has_tech(Rules->tech_preq_allow_2_spec_abil, factionId) ? 2U : 1U);
	
	// build abilities
	
	uint32_t abilities = 0;
	
	for (size_t i = 0; i < std::min(allowedAbilityCount, abilityIdSet.size()); i++)
	{
		VehAbl abilityId = abilityIdSet.at(i);
		abilities |= ((uint32_t)1 << abilityId);
	}
	
	// propose prototype
	
	char prototypeName[32];
	if (name != nullptr)
	{
		strcpy(prototypeName, name);
	}
	int unitId = mod_propose_proto(factionId, chassisId, weaponId, armorId, (VehAblFlag) abilities, reactor, plan, name == nullptr ? nullptr : prototypeName);
	
	debug("checkAndProposePrototype - %s\n", MFactions[aiFactionId].noun_faction);
	debug("\treactor=%d, chassisId=%d, weaponId=%d, armorId=%d, abilities=%s\n", reactor, chassisId, weaponId, armorId, getAbilitiesString(abilities));
	debug("\tunitId=%d\n", unitId);
	
}

/*
Updates AI precomputed data after vehicle kill.
*/
void vehicleKill(int vehicleId)
{
	// do nothing if AI faction is not set
	if (aiFactionId == -1)
	{
		return;
	}

	VEH &vehicle = aiData.savedVehicles.at(vehicleId);
	int vehiclePad0 = vehicle.pad_0;
	MAP *vehicleTile = getMapTile(vehicle.x, vehicle.y);

	if (isHostile(aiFactionId, vehicle.faction_id))
	{
		// update location enemy stack

		if (aiData.hasEnemyStack(vehicleTile))
		{
			EnemyStackInfo &enemyStackInfo = aiData.getEnemyStackInfo(vehicleTile);

			// remove vehicle from stack

			enemyStackInfo.vehiclePad0s.erase(std::remove(enemyStackInfo.vehiclePad0s.begin(), enemyStackInfo.vehiclePad0s.end(), vehiclePad0), enemyStackInfo.vehiclePad0s.end());

			// remove stack if no more vehicles

			if (enemyStackInfo.vehiclePad0s.empty())
			{
				aiData.enemyStacks.erase(vehicleTile);
			}

		}

		// remove potential attack
		// TODO

	}
	
}

