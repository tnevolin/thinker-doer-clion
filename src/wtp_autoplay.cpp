#include "wtp_autoplay.h"

#include <cstdarg>
#include <cstring>
#include <map>
#include <algorithm>
#include <vector>

#include "patch.h"
#include "savegame.h"
#include "wtp_ai_game.h"

AutoplayState autoplay;

static FILE* logFile = nullptr;
static FILE* statsFile = nullptr;
static DWORD startTick = 0;
static int startTurn = 0;
// human control and watched faction of the loaded save, restored in the save written at the end
static int startHumanMask = 0;
static int startWatchedFaction = 0;
static int suppressedPopups = 0;

// animations skipped: explosions and unit slides
static int skippedBooms = 0;
static int skippedScoots = 0;

// pacing delays the game asked for through clock_wait, by the address that asked: calls and milliseconds
static std::map<uintptr_t, std::pair<int, long long>> requestedDelays;
static bool stopRequested = false;
static bool finished = false;

static void finish(const char* reason);

void autoplay_log(const char* format, ...)
{
	if (!logFile)
	{
		logFile = fopen("autoplay.log", "a");
		if (!logFile)
			return;
	}
	fprintf(logFile, "[%8lu ms] ", (GetTickCount() - startTick));
	va_list args;
	va_start(args, format);
	vfprintf(logFile, format, args);
	va_end(args);
	fputc('\n', logFile);
	fflush(logFile);
}

/*
Combat statistics, summed over the whole run. [victim][inflicter], faction 0 is the natives.
real: HP of damage the engine applied.
expected: HP the fights were expected to cost both sides, computed from the strengths and HP of the two vehicles when the fight starts,
so the luck of the dice is not in it.
fights: [attacker][defender] battles (a bombardment counts once for every defender it hits).
healed: HP the vehicles of a faction healed back.
*/
static long long combatReal[MaxPlayerNum][MaxPlayerNum];
static double combatExpected[MaxPlayerNum][MaxPlayerNum];
static long long combatFights[MaxPlayerNum][MaxPlayerNum];
static long long combatHealed[MaxPlayerNum];

static void resetCombatStats()
{
	memset(combatReal, 0, sizeof(combatReal));
	memset(combatExpected, 0, sizeof(combatExpected));
	memset(combatFights, 0, sizeof(combatFights));
	memset(combatHealed, 0, sizeof(combatHealed));
}

static bool combatFactionsValid(int firstFactionId, int secondFactionId)
{
	return autoplay.active
		&& firstFactionId >= 0 && firstFactionId < MaxPlayerNum
		&& secondFactionId >= 0 && secondFactionId < MaxPlayerNum
		&& firstFactionId != secondFactionId;
}

void autoplay_battle_damage(int victimFactionId, int inflicterFactionId, int hp)
{
	if (hp <= 0 || !combatFactionsValid(victimFactionId, inflicterFactionId))
		return;
	combatReal[victimFactionId][inflicterFactionId] += hp;
}

/*
Every round the attacker loses with probability defense / (offense + defense), the defender otherwise.
A loss costs the vehicle its hit value, the fight ends when one of them has no HP left.
Walks the distribution over the hits both vehicles have left.
*/
void autoplay_battle_expected_melee(int attackerFactionId, int defenderFactionId, int attackerHp, int attackerHit, int defenderHp, int defenderHit, int offense, int defense)
{
	if (!combatFactionsValid(attackerFactionId, defenderFactionId) || attackerHp <= 0 || defenderHp <= 0)
		return;

	attackerHit = std::max(1, attackerHit);
	defenderHit = std::max(1, defenderHit);
	offense = std::max(1, offense);
	defense = std::max(1, defense);

	int attackerHits = (attackerHp + attackerHit - 1) / attackerHit;
	int defenderHits = (defenderHp + defenderHit - 1) / defenderHit;
	double attackerLosesRound = static_cast<double>(defense) / static_cast<double>(offense + defense);

	// probability to have attackerLeft and defenderLeft hits left
	std::vector<double> probabilities((attackerHits + 1) * (defenderHits + 1), 0.0);
	auto at = [&](int attackerLeft, int defenderLeft) -> double&
	{
		return probabilities[attackerLeft * (defenderHits + 1) + defenderLeft];
	};
	at(attackerHits, defenderHits) = 1.0;

	double attackerLoss = 0.0;
	double defenderLoss = 0.0;

	for (int attackerLeft = attackerHits; attackerLeft >= 1; attackerLeft--)
	{
		for (int defenderLeft = defenderHits; defenderLeft >= 1; defenderLeft--)
		{
			double probability = at(attackerLeft, defenderLeft);

			if (probability == 0.0)
				continue;

			double attackerHpLeft = attackerHp - (attackerHits - attackerLeft) * attackerHit;
			double defenderHpLeft = defenderHp - (defenderHits - defenderLeft) * defenderHit;

			attackerLoss += probability * attackerLosesRound * std::min(static_cast<double>(attackerHit), attackerHpLeft);
			defenderLoss += probability * (1.0 - attackerLosesRound) * std::min(static_cast<double>(defenderHit), defenderHpLeft);
			at(attackerLeft - 1, defenderLeft) += probability * attackerLosesRound;
			at(attackerLeft, defenderLeft - 1) += probability * (1.0 - attackerLosesRound);

		}

	}

	combatExpected[attackerFactionId][defenderFactionId] += attackerLoss;
	combatExpected[defenderFactionId][attackerFactionId] += defenderLoss;
	combatFights[attackerFactionId][defenderFactionId]++;

}

/*
The bombardment damage is offense / defense in whole HP plus one more with the probability of the remainder.
The attacker takes no damage.
*/
void autoplay_battle_expected_bombardment(int attackerFactionId, int defenderFactionId, int defenderHp, int damageLimit, int offenseValue, int defenseValue, int reactor)
{
	if (!combatFactionsValid(attackerFactionId, defenderFactionId))
		return;

	defenseValue = std::max(1, defenseValue);
	offenseValue = std::max(1, offenseValue);
	int damageCap = std::max(0, defenderHp - damageLimit);
	int wholeDamage = offenseValue / defenseValue;
	double extraProbability = static_cast<double>(offenseValue % defenseValue) / static_cast<double>(defenseValue);

	double expectedDamage =
		(1.0 - extraProbability) * std::min(wholeDamage * reactor, damageCap)
		+ extraProbability * std::min((wholeDamage + 1) * reactor, damageCap);

	combatExpected[defenderFactionId][attackerFactionId] += expectedDamage;
	combatFights[attackerFactionId][defenderFactionId]++;

}

void autoplay_battle_heal(int factionId, int hp)
{
	if (!autoplay.active || hp <= 0 || factionId < 0 || factionId >= MaxPlayerNum)
		return;
	combatHealed[factionId] += hp;
}

static double combatBalance(double dealt, double taken)
{
	return dealt + taken > 0.0 ? (dealt - taken) / (dealt + taken) : 0.0;
}

/*
Per faction, against all the other factions (not natives):
matchup: the balance of the expected damage dealt and taken, no luck and no healing.
healing: the HP the enemies healed back, split over their attackers in proportion to the damage each dealt to them over the whole run,
as a share of the damage the faction dealt (lower is better); the faction's own healed share of the damage it took beside it.
*/
static void logCombatSummary()
{
	int experimentFactionId = conf.ai_experimentFaction;
	bool anyHealing = false;
	for (int factionId = 0; factionId < MaxPlayerNum; factionId++)
		anyHealing = anyHealing || combatHealed[factionId] > 0;

	autoplay_log("combat statistics (HP, whole run), experiment faction %d%s", experimentFactionId, anyHealing ? "" : ", no healing recorded");

	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		if (experimentFactionId > 0 && factionId != experimentFactionId)
			continue;

		double dealtReal = 0.0, dealtExpected = 0.0, takenReal = 0.0, takenExpected = 0.0;
		long long fights = 0;
		double enemyHealedAttributed = 0.0;

		for (int otherFactionId = 1; otherFactionId < MaxPlayerNum; otherFactionId++)
		{
			if (otherFactionId == factionId)
				continue;

			dealtReal += static_cast<double>(combatReal[otherFactionId][factionId]);
			dealtExpected += combatExpected[otherFactionId][factionId];
			takenReal += static_cast<double>(combatReal[factionId][otherFactionId]);
			takenExpected += combatExpected[factionId][otherFactionId];
			fights += combatFights[factionId][otherFactionId] + combatFights[otherFactionId][factionId];

			// share of the enemy healing that belongs to this faction
			double enemyTaken = 0.0;
			for (int inflicterFactionId = 1; inflicterFactionId < MaxPlayerNum; inflicterFactionId++)
			{
				if (inflicterFactionId != otherFactionId)
					enemyTaken += static_cast<double>(combatReal[otherFactionId][inflicterFactionId]);
			}
			if (enemyTaken > 0.0)
				enemyHealedAttributed += static_cast<double>(combatHealed[otherFactionId]) * static_cast<double>(combatReal[otherFactionId][factionId]) / enemyTaken;

		}

		if (fights == 0)
			continue;

		autoplay_log("\tfaction %d %s: fights %lld | dealt real %.0f expected %.1f | taken real %.0f expected %.1f"
			" | matchup %.3f (real %.3f) | luck dealt %.0f taken %.0f",
			factionId, MFactions[factionId].noun_faction, fights, dealtReal, dealtExpected, takenReal, takenExpected,
			combatBalance(dealtExpected, takenExpected), combatBalance(dealtReal, takenReal),
			dealtReal - dealtExpected, takenReal - takenExpected);

		if (anyHealing)
		{
			autoplay_log("\t\tconcentration: enemy healed back %.1f of %.0f dealt = %.3f (lower is better) | own healed %lld of %.0f taken = %.3f",
				enemyHealedAttributed, dealtReal, dealtReal > 0.0 ? enemyHealedAttributed / dealtReal : 0.0,
				combatHealed[factionId], takenReal, takenReal > 0.0 ? static_cast<double>(combatHealed[factionId]) / takenReal : 0.0);
		}

	}

}

/*
Map redraw functions are stateless blits. Autoplay does not need the screen to follow the game.
All of them are cdecl, so a single argument-less stub is stack safe.
*/
static void __cdecl autoplayNoopDraw()
{
}

/*
Every modal dialog funnels into BasePop::exec. In autoplay nobody can answer, so each dialog
is logged with its caller address (resolve it against the IDA export) and answered with 0.
*/
static bool readableString(const char* text)
{
	if (reinterpret_cast<uintptr_t>(text) < 0x10000 || IsBadReadPtr(text, 4))
		return false;
	for (int i = 0; i < 40; i++)
	{
		if (IsBadReadPtr(text + i, 1))
			return false;
		if (text[i] == 0)
			return i > 1;
		if (static_cast<unsigned char>(text[i]) < 32 || static_cast<unsigned char>(text[i]) > 126)
			return false;
	}
	return true;
}

/*
Original code uses ebp frames. Walks them and logs each return address together with the first two
stack arguments of that frame when they look like strings (popup file and label, e.g. "SCRIPT", "WONLOST").
*/
static int __thiscall autoplayPopupExec(void* UNUSED(This), int UNUSED(a2), int UNUSED(a3))
{
	suppressedPopups++;
	char trace[512] = {};
	uintptr_t* frame = static_cast<uintptr_t*>(__builtin_frame_address(0));
	for (int level = 0; level < 4 && frame && !IsBadReadPtr(frame, 16); level++)
	{
		// this function's own frame holds the saved ebp of its caller first
		uintptr_t* callerFrame = reinterpret_cast<uintptr_t*>(frame[0]);
		if (!callerFrame || IsBadReadPtr(callerFrame, 16))
			break;
		size_t length = strlen(trace);
		snprintf(trace + length, sizeof(trace) - length, " <-%08X", callerFrame[1]);
		const char* arg0 = reinterpret_cast<const char*>(callerFrame[2]);
		const char* arg1 = reinterpret_cast<const char*>(callerFrame[3]);
		if (readableString(arg0))
		{
			length = strlen(trace);
			snprintf(trace + length, sizeof(trace) - length, "(%s", arg0);
			if (readableString(arg1))
			{
				length = strlen(trace);
				snprintf(trace + length, sizeof(trace) - length, ",%s", arg1);
			}
			length = strlen(trace);
			snprintf(trace + length, sizeof(trace) - length, ")");
		}
		frame = callerFrame;
	}
	autoplay_log("popup suppressed, turn %d, exec caller %p,%s", *CurrentTurn, __builtin_return_address(0), trace);
	return 0;
}

/*
The new-technology window of the faction that is shown on screen (MapWin->cOwner) is a separate modal window
that does not go through BasePop::exec. In autoplay the faction that was human in the save keeps that role on screen,
and its window waits for a click on OK, which nobody gives.
*/
static void __thiscall autoplayNewTechExec(void* UNUSED(This), int UNUSED(a2), int UNUSED(a3))
{
	suppressedPopups++;
	autoplay_log("new technology window suppressed, turn %d", *CurrentTurn);
}

/*
The faction that was human in the save keeps the player role on screen, so the engine shows it full-screen windows
that wait for a click: the Datalinks page of a secret project it completes and the story interludes.
Nobody gives that click in autoplay.
*/
static void __cdecl autoplayNoopHelpProject(int UNUSED(item_id))
{
	suppressedPopups++;
	autoplay_log("project help window suppressed, turn %d", *CurrentTurn);
}

static void __cdecl autoplayNoopInterlude(int event_id, const char* UNUSED(text), int UNUSED(a3), int UNUSED(a4))
{
	suppressedPopups++;
	autoplay_log("interlude %d suppressed, turn %d", event_id, *CurrentTurn);
}

/*
The Planetary Council session (CouncWin::init) shows the vote screen to the watched faction and waits for a click
on VOTE. Autoplay skips the session, so no resolution is passed. Only the voting itself is skipped:
the call announcement and the convened flag are set by the caller.
*/
static void __thiscall autoplayNoopCouncil(void* UNUSED(This), int UNUSED(proposal), int UNUSED(faction))
{
	suppressedPopups++;
	autoplay_log("planetary council session suppressed, turn %d", *CurrentTurn);
}

/*
clock_wait(ms) is the game's pacing delay: it redraws and pumps messages until the time has passed. Animations,
random event effects and the visible moves of other factions use it. Autoplay never waits, and the requested
time is summed per caller to report how much real time the delays would have taken.
*/
static void __cdecl autoplayClockWait(int milliseconds)
{
	std::pair<int, long long>& entry = requestedDelays[reinterpret_cast<uintptr_t>(__builtin_return_address(0))];
	entry.first++;
	entry.second += milliseconds;
}

static int __cdecl autoplayBoom(int UNUSED(x), int UNUSED(y), int UNUSED(type))
{
	skippedBooms++;
	return 0;
}

static void __cdecl autoplayVehScoot(int UNUSED(vehicleId), int UNUSED(x), int UNUSED(y), int UNUSED(offset), int UNUSED(flag))
{
	skippedScoots++;
}

void autoplay_install_hooks()
{
	if (autoplay.stubDraws)
	{
		write_jump(0x46AEF0, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_radius
		write_jump(0x46AF40, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_tile
		write_jump(0x46AF90, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_tile_fixup
		write_jump(0x46B040, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_tile_fixup_2
		write_jump(0x46B140, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_tiles
		write_jump(0x46B190, reinterpret_cast<int32_t>(autoplayNoopDraw)); // draw_map
	}
	write_jump(0x602600, reinterpret_cast<int32_t>(autoplayPopupExec)); // BasePop::exec
	write_jump(0x483F90, reinterpret_cast<int32_t>(autoplayNewTechExec)); // NewTechWin::exec
	write_jump(0x50DD90, reinterpret_cast<int32_t>(autoplayClockWait)); // clock_wait
	write_jump(0x504AA0, reinterpret_cast<int32_t>(autoplayBoom)); // boom
	write_jump(0x55A150, reinterpret_cast<int32_t>(autoplayVehScoot)); // veh_scoot
	write_jump(0x44C9E0, reinterpret_cast<int32_t>(autoplayNoopHelpProject)); // help_project
	write_jump(0x5230E0, reinterpret_cast<int32_t>(autoplayNoopInterlude)); // interlude
	write_jump(0x427230, reinterpret_cast<int32_t>(autoplayNoopCouncil)); // CouncWin::init
}

/*
Same effect as the player preferences but forced for the session only.
Game*Preferences are copies of the values in Alpha Centauri.ini and are never written back.
*/
static void applyQuietPreferences()
{
	*GamePreferences &= ~(PREF_AV_SECRET_PROJECT_MOVIES | PREF_AV_MAP_ANIMATIONS | PREF_AV_SLIDING_WINDOWS
		| PREF_BSC_PAUSE_END_TURN | PREF_BSC_AUTOSAVE_EACH_TURN | PREF_BSC_TUTORIAL_MSGS
		| PREF_BSC_DONT_QUICK_MOVE_ENEMY_VEH | PREF_BSC_DONT_QUICK_MOVE_ALLY_VEH);
	*GamePreferences |= PREF_ADV_FAST_BATTLE_RESOLUTION | PREF_AV_INTERLUDES_DISABLED;
	*GameMorePreferences &= ~MPREF_ADV_PAUSE_AFTER_BATTLES;
	*GameMorePreferences |= MPREF_ADV_QUICK_MOVE_ALL_VEH | MPREF_AV_MONUMENTS_DISABLED;
	conf.autosave_interval = 0;
}

/*
Formers that travel have ORDER_MOVE_TO with the destination in the first waypoint (set by the former AI every turn).
The destination of the previous round is remembered per vehicle to see formers that give up a trip.
*/
struct FormerTrip
{
	int turn;
	int x;
	int y;
	bool traveling;
};
static std::map<int, FormerTrip> formerTrips;

static void collectFormerActivity(int vehicleId, FactionStats& stats)
{
	VEH* vehicle = &Vehs[vehicleId];
	bool terraforming = isVehicleTerraforming(vehicle);
	bool traveling = vehicle->order == ORDER_MOVE_TO && isOnMap(vehicle->waypoint_x[0], vehicle->waypoint_y[0]);

	if (terraforming)
		stats.formerWorking++;
	else if (traveling)
		stats.formerMoving++;
	else
		stats.formerIdle++;

	FormerTrip& trip = formerTrips[vehicleId];
	if (trip.turn == *CurrentTurn)
		return;
	// previous trip not completed and not continued: the former was redirected, or dropped the trip
	if (trip.turn != 0 && trip.traveling && !(vehicle->x == trip.x && vehicle->y == trip.y)
		&& !(traveling && vehicle->waypoint_x[0] == trip.x && vehicle->waypoint_y[0] == trip.y))
	{
		stats.formerRetargets++;
	}
	trip.turn = *CurrentTurn;
	trip.traveling = traveling;
	trip.x = traveling ? vehicle->waypoint_x[0] : -1;
	trip.y = traveling ? vehicle->waypoint_y[0] : -1;
}

FactionStats collectFactionStats(int factionId)
{
	FactionStats stats;
	stats.factionId = factionId;
	stats.alive = is_alive(factionId);

	if (!stats.alive)
		return stats;

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE* base = &Bases[baseId];
		if (base->faction_id != factionId)
			continue;
		stats.bases++;
		stats.population += base->pop_size;
		stats.nutrientSurplus += base->nutrient_surplus;
		stats.mineralSurplus += base->mineral_surplus;
		stats.mineralIntake += base->mineral_intake_2;
		stats.baseRockiness += map_rockiness(getBaseMapTile(baseId));

		int item = base->item();
		if (item >= 0)
		{
			if (isColonyUnit(item))
				stats.buildColony++;
			else if (isFormerUnit(item))
				stats.buildFormer++;
			else if (isSupplyUnit(item))
				stats.buildSupply++;
			else if (isProbeUnit(item))
				stats.buildProbe++;
			else if (isCombatUnit(item))
				stats.buildCombat++;
			else
				stats.buildOtherUnit++;
		}
		else if (-item >= SP_ID_First && -item <= SP_ID_Last)
			stats.buildProject++;
		else
			stats.buildFacility++;
		stats.energySurplus += base->energy_surplus;
		stats.economy += base->economy_total;
		stats.psych += base->psych_total;
		stats.labs += base->labs_total;
	}
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		if (Vehs[vehicleId].faction_id != factionId)
			continue;
		stats.units++;
		if (isColonyVehicle(vehicleId))
			stats.unitsColony++;
		else if (isFormerVehicle(vehicleId))
		{
			stats.unitsFormer++;
			collectFormerActivity(vehicleId, stats);
		}
		else if (isSupplyVehicle(vehicleId))
			stats.unitsSupply++;
		else if (isProbeVehicle(vehicleId))
			stats.unitsProbe++;
		else if (isCombatVehicle(vehicleId))
			stats.unitsCombat++;
		else
			stats.unitsOther++;
	}
	for (int mapIndex = 0; mapIndex < *MapAreaTiles; mapIndex++)
	{
		MAP *tile = *MapTiles + mapIndex;
		if (tile->owner != factionId)
			continue;
		if (tile->items & BIT_FARM)
			stats.tileFarm++;
		if (tile->items & BIT_MINE)
			stats.tileMine++;
		if (tile->items & BIT_SOLAR)
			stats.tileSolar++;
		if (tile->items & BIT_FOREST)
			stats.tileForest++;
		if (tile->items & BIT_ROAD)
			stats.tileRoad++;
	}
	for (int techId = 0; techId < MaxTechnologyNum; techId++)
	{
		if (has_tech(techId, factionId))
			stats.techs++;
	}
	// a secret project holds the id of the base that built it, or a negative value when not built
	for (int i = 0; i <= SP_ID_Last - SP_ID_First; i++)
	{
		int baseId = SecretProjects[i];
		if (baseId >= 0 && baseId < *BaseCount && Bases[baseId].faction_id == factionId)
			stats.secretProjects++;
	}
	stats.energyCredits = Factions[factionId].energy_credits;

	// compute_score writes through both pointers beyond the first int; keep the buffer away from other locals
	static int scoreBuffer[32];
	memset(scoreBuffer, 0, sizeof(scoreBuffer));
	compute_score(factionId, &scoreBuffer[0], &scoreBuffer[16], 1);
	stats.gameScore = scoreBuffer[0];
	stats.gameScoreOther = scoreBuffer[16];

	return stats;
}

double positionScore(const FactionStats& stats, const ScoreWeights& weights)
{
	if (!stats.alive)
		return 0.0;

	return
		weights.base * stats.bases
		+ weights.population * stats.population
		+ weights.unit * stats.units
		+ weights.tech * stats.techs
		+ weights.secretProject * stats.secretProjects
		+ weights.energyCredit * stats.energyCredits
		+ weights.nutrientSurplus * stats.nutrientSurplus
		+ weights.mineralSurplus * stats.mineralSurplus
		+ weights.energySurplus * stats.energySurplus
	;
}

/*
Collects all factions, logs the position scores and writes the optional CSV.
*/
static void recordStats(const char* phase)
{
	char scores[256] = {};
	double nutrientSum = 0.0;
	double mineralSum = 0.0;
	double energySum = 0.0;
	int combatSum = 0, colonySum = 0, formerSum = 0, supplySum = 0, probeSum = 0, otherSum = 0;
	int buildSum[8] = {};
	int tileSum[5] = {};
	int rockinessSum = 0;
	int baseSum = 0;
	int formerActivitySum[4] = {};
	int yieldCount = 0;

	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		FactionStats stats = collectFactionStats(factionId);
		double score = positionScore(stats, autoplay.weights);

		if (stats.alive)
		{
			// Yield of the bases before spending: gross mineral intake (unit support is a decision of its own),
			// economy and labs (facility maintenance is the same), and the nutrient surplus (feeding citizens is
			// not a choice, and every citizen brings a tile).
			nutrientSum += stats.nutrientSurplus;
			mineralSum += stats.mineralIntake;
			energySum += stats.economy + stats.labs;
			combatSum += stats.unitsCombat;
			colonySum += stats.unitsColony;
			formerSum += stats.unitsFormer;
			supplySum += stats.unitsSupply;
			probeSum += stats.unitsProbe;
			otherSum += stats.unitsOther;
			buildSum[0] += stats.buildColony;
			buildSum[1] += stats.buildFormer;
			buildSum[2] += stats.buildCombat;
			buildSum[3] += stats.buildSupply;
			buildSum[4] += stats.buildProbe;
			buildSum[5] += stats.buildOtherUnit;
			buildSum[6] += stats.buildFacility;
			buildSum[7] += stats.buildProject;
			tileSum[0] += stats.tileFarm;
			tileSum[1] += stats.tileMine;
			tileSum[2] += stats.tileSolar;
			tileSum[3] += stats.tileForest;
			tileSum[4] += stats.tileRoad;
			rockinessSum += stats.baseRockiness;
			formerActivitySum[0] += stats.formerWorking;
			formerActivitySum[1] += stats.formerMoving;
			formerActivitySum[2] += stats.formerIdle;
			formerActivitySum[3] += stats.formerRetargets;
			baseSum += stats.bases;
			yieldCount++;
		}

		size_t length = strlen(scores);
		snprintf(scores + length, sizeof(scores) - length, " %d=%.1f", factionId, score);

		if (statsFile)
		{
			fprintf(statsFile, "%s,%d,%d,%lu,%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
				phase,
				*CurrentTurn,
				*CurrentMissionYear,
				(GetTickCount() - startTick),
				factionId,
				MFactions[factionId].noun_faction,
				stats.alive ? 1 : 0,
				isWtpEnabledFaction(factionId) ? 1 : 0,
				stats.bases,
				stats.population,
				stats.units,
				stats.unitsCombat,
				stats.unitsColony,
				stats.unitsFormer,
				stats.unitsSupply,
				stats.unitsProbe,
				stats.unitsOther,
				stats.techs,
				stats.secretProjects,
				stats.energyCredits,
				stats.nutrientSurplus,
				stats.mineralSurplus,
				stats.mineralIntake,
				stats.energySurplus,
				stats.economy,
				stats.psych,
				stats.labs,
				stats.gameScore,
				stats.gameScoreOther,
				score,
				stats.buildColony,
				stats.buildFormer,
				stats.buildCombat,
				stats.buildSupply,
				stats.buildProbe,
				stats.buildOtherUnit,
				stats.buildFacility,
				stats.buildProject,
				stats.tileFarm,
				stats.tileMine,
				stats.tileSolar,
				stats.tileForest,
				stats.tileRoad,
				stats.baseRockiness,
				stats.formerWorking,
				stats.formerMoving,
				stats.formerIdle,
				stats.formerRetargets
			);
		}
	}

	if (statsFile)
	{
		fflush(statsFile);
	}
	autoplay_log("position score %s, turn %d:%s", phase, *CurrentTurn, scores);
	if (yieldCount > 0)
	{
		double nutrient = nutrientSum / yieldCount;
		double mineral = mineralSum / yieldCount;
		double energy = energySum / yieldCount;
		const YieldWeights& yieldWeights = autoplay.yieldWeights;
		double yieldScore = yieldWeights.nutrient * nutrient + yieldWeights.mineral * mineral + yieldWeights.energy * energy;
		autoplay_log("yield %s, turn %d: nutrient %.3f mineral %.3f energy %.3f score %.3f (means per faction over %d factions, weights %.2f/%.2f/%.2f)",
			phase, *CurrentTurn, nutrient, mineral, energy, yieldScore, yieldCount, yieldWeights.nutrient, yieldWeights.mineral, yieldWeights.energy);
		autoplay_log("units %s, turn %d: combat %.3f colony %.3f former %.3f supply %.3f probe %.3f other %.3f (means per faction over %d factions)",
			phase, *CurrentTurn, (double)combatSum / yieldCount, (double)colonySum / yieldCount, (double)formerSum / yieldCount,
			(double)supplySum / yieldCount, (double)probeSum / yieldCount, (double)otherSum / yieldCount, yieldCount);
		autoplay_log("builds %s, turn %d: colony %.3f former %.3f combat %.3f supply %.3f probe %.3f other %.3f facility %.3f project %.3f (bases building, means per faction)",
			phase, *CurrentTurn, (double)buildSum[0] / yieldCount, (double)buildSum[1] / yieldCount, (double)buildSum[2] / yieldCount,
			(double)buildSum[3] / yieldCount, (double)buildSum[4] / yieldCount, (double)buildSum[5] / yieldCount,
			(double)buildSum[6] / yieldCount, (double)buildSum[7] / yieldCount);
		autoplay_log("tiles %s, turn %d: farm %.3f mine %.3f solar %.3f forest %.3f road %.3f, base rockiness %.3f (means per faction, rockiness per base)",
			phase, *CurrentTurn, (double)tileSum[0] / yieldCount, (double)tileSum[1] / yieldCount, (double)tileSum[2] / yieldCount,
			(double)tileSum[3] / yieldCount, (double)tileSum[4] / yieldCount, baseSum > 0 ? (double)rockinessSum / baseSum : 0.0);
		autoplay_log("formers %s, turn %d: working %.3f moving %.3f idle %.3f retargets %.3f (means per faction)",
			phase, *CurrentTurn, (double)formerActivitySum[0] / yieldCount, (double)formerActivitySum[1] / yieldCount,
			(double)formerActivitySum[2] / yieldCount, (double)formerActivitySum[3] / yieldCount);
	}
}

/*
Journal: what every faction, base and vehicle looks like after a round, one tab-separated record per line.
It is read by scripts and by a reviewer looking for suspicious AI decisions, so values are raw and names are included.
F	turn faction name alive | social engineering (politics economics values future) | pending choice of the same | psych labs allocation
	| energy credits | techs | researching, accumulated, cost | bases pop | pods opened, artifacts, earthquakes, techs | atrocities
	| treaty bits toward factions 1-7 | units lost (all kinds)
B	turn faction base name x y pop | building, mineral cost, minerals accumulated | nutrient/mineral/energy surplus | mineral intake
	| drones talents specialists | facilities | nutrients accumulated | founding turn | eco damage
V	turn faction vehicle name x y | order, waypoint x y, waypoint count | damage morale | home base | moves spent | identity (pad_0)
S	turn project base faction (a secret project got a builder base)
P	turn x y (a supply pod on the tile)
D	turn faction base name | item in the queue before the production strategy, its build time, development scale, overridden (0/1)
		| chosen item | number of listed candidates | candidate and priority pairs, best first (written during the faction turn)
T	turn faction base name | attacker kinds, total attacker power | defenders assigned to the base, defense sufficient (0/1)
		| best defensive unit the base can build, its efficiency (attacker power destroyed per own power lost) (written during the faction turn)
E	turn faction | expected bombardment rounds, attacker artillery share, defenders (0/1), sufficient (0/1) | candidate role, unit | efficiency (-defenseexperiment)
M	turn phase x y | altitude, rocky, moisture climate bits, owner, contour, items, landmarks
W	turn victim inflicter | HP of damage the engine applied, HP the fights were expected to cost, fights (summed from the start, faction 0 is the natives)
H	turn faction | HP healed back (summed from the start)
G	turn faction x y | base id (-1 for a field stack), defenders, enemy units counted by the budget, range from our bases | destroy gain, capture gain (written during the faction turn)
A	turn faction type vehicle name x y | request x y | gain, travel time | identity (pad_0) (a vehicle assignment, written during the faction turn)
K	turn faction identity name | kind (melee/fire) x y | target x y | result | defender identity, defender name
	(an attack task execution; result: attack, fire, capture, or skip-copter-unsafe/skip-not-hostile,
	or refused: the engine refused the melee attack without a move; a task on a target that is gone is dropped without a row)
	The vehicle identity (pad_0) stays the same for the life of a vehicle and is the key across turns and kills: vehicle ids shift.
*/
static FILE* journalFile = nullptr;

/*
The latest threat evaluation of every base tile, kept for the real attacks that follow it.
*/
struct JournalBaseReference
{
	int turn;
	int factionId;
	int unitId;
	double threatMultiple;
	double referenceThreatMultiple;
};

static std::map<std::pair<int, int>, JournalBaseReference> journalBaseReferences;

/*
A real attack on a base tile in this round: the attacker as it was before the combat and the evaluation of the base before the attack.
*/
struct JournalBaseAttack
{
	int x;
	int y;
	int ownerFactionId;
	bool hasReference;
	JournalBaseReference reference;
	int attackerFactionId;
	int unitId;
	double health;
	double morale;
	int pad0;
};

static std::vector<JournalBaseAttack> journalBaseAttacks;

// the defenders standing at an attacked base before the first attack on it in this round
static std::map<std::pair<int, int>, std::vector<DefendDataDefender>> journalBaseGarrisons;

static const char* socialName(int category, int model)
{
	if (category < 0 || category > 3 || model < 0 || model > 3)
		return "?";
	const char* name = SocialField[category].soc_name[model];
	return name ? name : "?";
}

static const char* techName(int techId)
{
	if (techId < 0 || techId >= MaxTechnologyNum)
		return "-";
	const char* name = Tech[techId].name;
	return name ? name : "?";
}

static void writeJournalMap(const char* phase)
{
	if (!journalFile)
		return;
	for (int mapIndex = 0; mapIndex < *MapAreaTiles; mapIndex++)
	{
		MAP* tile = *MapTiles + mapIndex;
		if (tile->alt_level() < ALT_SHORE_LINE)
			continue;
		fprintf(journalFile, "M\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%08X\t%08X\n",
			*CurrentTurn, phase, getX(mapIndex), getY(mapIndex), tile->alt_level(), tile->rocky_level(), tile->climate & 0x18,
			tile->owner, tile->contour, tile->items, tile->landmarks);
	}
}

static void recordJournal()
{
	if (!journalFile)
		return;

	int turn = *CurrentTurn;

	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
	{
		if (!is_alive(factionId))
			continue;
		Faction* faction = &Factions[factionId];
		int bases = 0;
		int population = 0;
		for (int baseId = 0; baseId < *BaseCount; baseId++)
		{
			if (Bases[baseId].faction_id != factionId)
				continue;
			bases++;
			population += Bases[baseId].pop_size;
		}
		int unitsLost = 0;
		for (int unitId = 0; unitId < 512; unitId++)
			unitsLost += faction->units_lost[unitId];

		fprintf(journalFile, "F\t%d\t%d\t%s\t1\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d",
			turn, factionId, MFactions[factionId].noun_faction,
			socialName(0, faction->SE_Politics), socialName(1, faction->SE_Economics),
			socialName(2, faction->SE_Values), socialName(3, faction->SE_Future),
			socialName(0, faction->SE_Politics_pending), socialName(1, faction->SE_Economics_pending),
			socialName(2, faction->SE_Values_pending), socialName(3, faction->SE_Future_pending),
			faction->SE_alloc_psych, faction->SE_alloc_labs, faction->energy_credits, faction->tech_achieved,
			techName(faction->tech_research_id), faction->tech_accumulated, faction->tech_cost,
			bases, population,
			faction->goody_opened, faction->goody_artifact, faction->goody_earthquake, faction->goody_tech,
			faction->atrocities + faction->major_atrocities);
		for (int otherId = 1; otherId < MaxPlayerNum; otherId++)
			fprintf(journalFile, "\t%X", faction->diplo_status[otherId]);
		fprintf(journalFile, "\t%d\n", unitsLost);
	}

	for (int baseId = 0; baseId < *BaseCount; baseId++)
	{
		BASE* base = &Bases[baseId];
		if (base->faction_id <= 0 || !is_alive(base->faction_id))
			continue;
		int item = base->item();
		int facilities = 0;
		for (int facilityId = 1; facilityId <= Fac_ID_Last; facilityId++)
		{
			if (base->has_fac_built(static_cast<FacilityId>(facilityId)))
				facilities++;
		}
		fprintf(journalFile, "B\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
			turn, base->faction_id, baseId, base->name, base->x, base->y, base->pop_size,
			prod_name(item), getBaseMineralCost(baseId, item), base->minerals_accumulated,
			base->nutrient_surplus, base->mineral_surplus, base->energy_surplus, base->mineral_intake_2,
			base->drone_total, base->talent_total, base->specialist_total, facilities,
			base->nutrients_accumulated, getBaseFoundingTurn(baseId), base->eco_damage);
	}

	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		VEH* vehicle = &Vehs[vehicleId];
		fprintf(journalFile, "V\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
			turn, vehicle->faction_id, vehicleId, vehicle->name(), vehicle->x, vehicle->y,
			vehicle->order, vehicle->waypoint_x[0], vehicle->waypoint_y[0], vehicle->waypoint_count,
			vehicle->damage_taken, vehicle->morale, vehicle->home_base_id, vehicle->moves_spent, vehicle->pad_0);
	}

	// secret projects: reported when the builder base changes (a project is built once, it can change hands with the base)
	static int projectBases[SP_ID_Last - SP_ID_First + 1];
	static bool projectBasesInitialized = false;
	if (!projectBasesInitialized)
	{
		for (int& value : projectBases)
			value = -2;
		projectBasesInitialized = true;
	}
	for (int i = 0; i <= SP_ID_Last - SP_ID_First; i++)
	{
		int baseId = SecretProjects[i];
		if (baseId == projectBases[i])
			continue;
		projectBases[i] = baseId;
		if (baseId >= 0 && baseId < *BaseCount)
			fprintf(journalFile, "S\t%d\t%s\t%d\t%d\n", turn, Facility[SP_ID_First + i].name, baseId, Bases[baseId].faction_id);
	}

	// territory: ocean and land tiles, total and not owned by any faction (what is left for colonies to claim)
	{
		int landTiles = 0, landFree = 0, seaTiles = 0, seaFree = 0;
		for (int mapIndex = 0; mapIndex < *MapAreaTiles; mapIndex++)
		{
			MAP* tile = *MapTiles + mapIndex;
			if (tile->is_pole_tile())
				continue;
			if (tile->alt_level() < ALT_SHORE_LINE)
			{
				seaTiles++;
				if (!tile->is_owned())
					seaFree++;
			}
			else
			{
				landTiles++;
				if (!tile->is_owned())
					landFree++;
			}
		}
		fprintf(journalFile, "O\t%d\t%d\t%d\t%d\t%d\n", turn, landTiles, landFree, seaTiles, seaFree);
	}

	// supply pods that are still on the map; what a pod gives is luck, the routing of the scouts to them is the decision
	for (int mapIndex = 0; mapIndex < *MapAreaTiles; mapIndex++)
	{
		MAP* tile = *MapTiles + mapIndex;
		if (tile->alt_level() < ALT_SHORE_LINE)
			continue;
		if (goody_at(getX(mapIndex), getY(mapIndex)))
			fprintf(journalFile, "P\t%d\t%d\t%d\n", turn, getX(mapIndex), getY(mapIndex));
	}

	for (int victimFactionId = 0; victimFactionId < MaxPlayerNum; victimFactionId++)
	{
		for (int inflicterFactionId = 0; inflicterFactionId < MaxPlayerNum; inflicterFactionId++)
		{
			if (combatReal[victimFactionId][inflicterFactionId] == 0 && combatExpected[victimFactionId][inflicterFactionId] == 0.0)
				continue;
			fprintf(journalFile, "W\t%d\t%d\t%d\t%lld\t%.2f\t%lld\n", turn, victimFactionId, inflicterFactionId,
				combatReal[victimFactionId][inflicterFactionId], combatExpected[victimFactionId][inflicterFactionId],
				combatFights[inflicterFactionId][victimFactionId]);
		}

		if (combatHealed[victimFactionId] > 0)
			fprintf(journalFile, "H\t%d\t%d\t%lld\n", turn, victimFactionId, combatHealed[victimFactionId]);

	}

	// the real assaults on bases this round: every attacking vehicle once, against the reference defender of the base
	// E row: turn, owner before the attack, x, y, attacking vehicles, first attacker faction, evaluation turn,
	// threat multiple of the present defense and of the reference defender against the expected threat,
	// threat multiple of the reference defender against the real attackers, owner at the end of the round (-1 = destroyed),
	// garrison size before the first attack, threat multiple of that garrison against the real attackers of the round

	std::map<std::pair<int, int>, std::vector<JournalBaseAttack const*>> baseAttacks;

	for (JournalBaseAttack const& attack : journalBaseAttacks)
	{
		baseAttacks[{attack.x, attack.y}].push_back(&attack);
	}

	// the threat simulation needs the AI tile data, which only exists after a WTP faction moved

	if (aiData.tileInfos.empty())
	{
		baseAttacks.clear();
	}

	for (auto const& [location, attacks] : baseAttacks)
	{
		JournalBaseAttack const& first = *attacks.front();

		DefendData defendData(getMapTile(location.first, location.second), 0.0);
		std::vector<int> attackerPad0s;

		for (JournalBaseAttack const* attack : attacks)
		{
			if (std::find(attackerPad0s.begin(), attackerPad0s.end(), attack->pad0) != attackerPad0s.end())
				continue;
			attackerPad0s.push_back(attack->pad0);
			defendData.addAttackerUnit(attack->attackerFactionId, attack->unitId, 1.0, attack->health, attack->morale);
		}

		double realThreatMultiple = -1.0;

		if (first.hasReference && first.reference.unitId >= 0)
		{
			defendData.addDefenderUnit(first.reference.factionId, first.reference.unitId, 1.0);
			realThreatMultiple = defendData.getPresentThreatMultiple();
		}

		DefendData garrisonData(getMapTile(location.first, location.second), 0.0);
		garrisonData.attackers = defendData.attackers;
		std::vector<DefendDataDefender> const &garrison = journalBaseGarrisons[location];
		garrisonData.defenders = garrison;
		double garrisonThreatMultiple = garrisonData.getPresentThreatMultiple();

		int baseId = base_at(location.first, location.second);
		int ownerNow = (baseId >= 0 ? Bases[baseId].faction_id : -1);

		fprintf(journalFile, "E\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%.4f\t%.4f\t%.4f\t%d\t%d\t%.4f\n",
			turn, first.ownerFactionId, location.first, location.second, static_cast<int>(attackerPad0s.size()), first.attackerFactionId,
			first.reference.turn, first.reference.threatMultiple, first.reference.referenceThreatMultiple, realThreatMultiple, ownerNow,
			static_cast<int>(garrison.size()), garrisonThreatMultiple);

	}

	journalBaseAttacks.clear();
	journalBaseGarrisons.clear();

	fflush(journalFile);
}

bool autoplay_journal_wanted()
{
	return journalFile != nullptr;
}

void autoplay_journal_production(int baseId, int currentChoice, int currentBuildTime, int developmentScale, bool override, int choice,
	const int* items, const double* priorities, int count)
{
	if (!journalFile)
		return;

	BASE* base = &Bases[baseId];
	fprintf(journalFile, "D\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%s\t%d",
		*CurrentTurn, base->faction_id, baseId, base->name, prod_name(currentChoice), currentBuildTime, developmentScale, override ? 1 : 0,
		prod_name(choice), count);
	for (int i = 0; i < count; i++)
		fprintf(journalFile, "\t%s\t%.4f", prod_name(items[i]), priorities[i]);
	fprintf(journalFile, "\n");
}

void autoplay_journal_defend(int baseId, int attackerKinds, double attackerPower, int defenders, bool sufficient, int probeUnitId, double probeEfficiency,
	double threatMultiple, double referenceThreatMultiple)
{
	if (!journalFile)
		return;

	BASE* base = &Bases[baseId];
	fprintf(journalFile, "T\t%d\t%d\t%d\t%s\t%d\t%.4f\t%d\t%d\t%s\t%.4f\t%.4f\t%.4f\n",
		*CurrentTurn, base->faction_id, baseId, base->name, attackerKinds, attackerPower, defenders, sufficient ? 1 : 0,
		probeUnitId >= 0 ? Units[probeUnitId].name : "-", probeEfficiency, threatMultiple, referenceThreatMultiple);

	journalBaseReferences[{base->x, base->y}] = {*CurrentTurn, base->faction_id, probeUnitId, threatMultiple, referenceThreatMultiple};

}

void autoplay_journal_bunker_removed(int factionId, int tileOwner, int x, int y, double gain)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "X\t%d\t%d\t%d\t%d\t%d\t%.4f\n", *CurrentTurn, factionId, tileOwner, x, y, gain);
}

void autoplay_journal_threat(int factionId, int x, int y, double const *bands, double count)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "N\t%d\t%d\t%d\t%d\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\n", *CurrentTurn, factionId, x, y, bands[0], bands[1], bands[2], bands[3], count);
}

void autoplay_journal_threat_attacker(int factionId, int vehicleId, int locations, double countSum, double countMax)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "Y\t%d\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%.4f\t%.4f\n", *CurrentTurn, factionId, vehicle->faction_id, vehicle->pad_0, vehicle->name(), vehicle->x, vehicle->y, locations, countSum, countMax);
}

void autoplay_journal_threat_pair(int factionId, int vehicleId, int x, int y, double approachTime, double count)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "Z\t%d\t%d\t%d\t%d\t%d\t%d\t%.2f\t%.4f\n", *CurrentTurn, factionId, vehicle->faction_id, vehicle->pad_0, x, y, approachTime, count);
}

void autoplay_journal_assignment(char const* type, int vehicleId, int requestX, int requestY, double gain, double travelTime)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "A\t%d\t%d\t%s\t%d\t%s\t%d\t%d\t%d\t%d\t%.4f\t%.2f\t%d\n",
		*CurrentTurn, vehicle->faction_id, type, vehicleId, vehicle->name(), vehicle->x, vehicle->y, requestX, requestY, gain, travelTime, vehicle->pad_0);
}

/*
The predicted chance that a combat vehicle is destroyed next turn where it ends its faction turn, whether the tile is an own base or bunker, and its relative health.
The vehicle is identified by pad_0; its actual loss shows in the vehicle rows of the next turn.
*/
void autoplay_journal_retaliation(int vehicleId, double lossProbability, bool protectedTile, double health, double noGarrisonProbability, double noBombardmentProbability)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "L\t%d\t%d\t%d\t%s\t%d\t%d\t%.4f\t%d\t%.2f\t%.4f\t%.4f\n",
		*CurrentTurn, vehicle->faction_id, vehicle->pad_0, vehicle->name(), vehicle->x, vehicle->y, lossProbability, protectedTile ? 1 : 0, health, noGarrisonProbability, noBombardmentProbability);
}

/*
A target dropped from the strike plan: the expected loss its strike adds to the exposed vehicles exceeds the strike gain.
*/
void autoplay_journal_strike_veto(int factionId, int x, int y, double strikeGain, double addedLoss)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "J\t%d\t%d\t%d\t%d\t%.4f\t%.4f\n", *CurrentTurn, factionId, x, y, strikeGain, addedLoss);
}

/*
A base the combat vehicles head for: the vehicles, those gathered, the part of the enemies around they cover and the part they need to march.
The gathered ones are not counted for an own base.
*/
void autoplay_journal_march(int factionId, int x, int y, bool own, int vehicleCount, int gatheredCount, double coverage, double requiredCoverage, bool march)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "C\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%.2f\t%.2f\t%d\n", *CurrentTurn, factionId, x, y, own ? 1 : 0, vehicleCount, gatheredCount, coverage, requiredCoverage, march ? 1 : 0);
}

/*
A vehicle hit by an enemy, identified by pad_0; written before the damage applies.
*/
void autoplay_journal_hit(int vehicleId, int inflicterFactionId, char kind)
{
	if (!journalFile || vehicleId < 0)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "I\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%c\n",
		*CurrentTurn, vehicle->faction_id, vehicle->pad_0, vehicle->name(), vehicle->x, vehicle->y, inflicterFactionId, kind);
}

/*
An attack task execution: the vehicle and what it did about its target.
The vehicle and the defender are identified by pad_0 (the permanent vehicle identity), vehicle ids shift when a vehicle dies.
The combat itself happens in the move that follows, its outcome shows in the vehicle rows.
*/
void autoplay_journal_attack(int vehicleId, char const* kind, char const* result, int targetX, int targetY, int defenderVehicleId)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	VEH* defender = (defenderVehicleId >= 0 ? &Vehs[defenderVehicleId] : nullptr);
	fprintf(journalFile, "K\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%s\t%d\t%s\n",
		*CurrentTurn, vehicle->faction_id, vehicle->pad_0, vehicle->name(), kind, vehicle->x, vehicle->y, targetX, targetY, result,
		defender ? defender->pad_0 : 0, defender ? defender->name() : "-");

	// a real attack on a base: melee, artillery fire, or walking into an empty base

	bool executed = (strcmp(result, "attack") == 0 || strcmp(result, "fire") == 0 || strcmp(result, "capture") == 0);
	int baseId = base_at(targetX, targetY);

	if (executed && baseId >= 0)
	{
		// the garrison as it stands before the first attack of the round (the journal call precedes the attack)

		if (journalBaseGarrisons.find({targetX, targetY}) == journalBaseGarrisons.end())
		{
			std::vector<DefendDataDefender> &garrison = journalBaseGarrisons[{targetX, targetY}];
			DefendData garrisonData(getMapTile(targetX, targetY), 0.0);

			for (int garrisonVehicleId = 0; garrisonVehicleId < *VehCount; garrisonVehicleId++)
			{
				VEH* garrisonVehicle = &Vehs[garrisonVehicleId];
				if (garrisonVehicle->x != targetX || garrisonVehicle->y != targetY || garrisonVehicle->faction_id == vehicle->faction_id)
					continue;
				garrison.push_back(garrisonData.createVehicleDefender(garrisonVehicleId));
				garrison.back().vehicleId = -1;
			}

		}

		auto referenceIterator = journalBaseReferences.find({targetX, targetY});
		bool hasReference = (referenceIterator != journalBaseReferences.end() && referenceIterator->second.factionId == Bases[baseId].faction_id);

		journalBaseAttacks.push_back
		({
			targetX, targetY, Bases[baseId].faction_id,
			hasReference, hasReference ? referenceIterator->second : JournalBaseReference{-1, -1, -1, 0.0, 0.0},
			vehicle->faction_id, vehicle->unit_id, getVehicleRelativeHealth(vehicleId), getVehicleMoraleMultiplier(vehicleId), vehicle->pad_0,
		});

	}
}

void autoplay_journal_target(int factionId, int x, int y, int baseId, int defenders, int units, int baseRange, double destroyGain, double captureGain)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "G\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%.4f\t%.4f\n",
		*CurrentTurn, factionId, x, y, baseId, defenders, units, baseRange, destroyGain, captureGain);
}

void autoplay_journal_unfulfilled(int factionId, char const* type, int requestX, int requestY, double gain)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "U\t%d\t%d\t%s\t%d\t%d\t%.4f\n",
		*CurrentTurn, factionId, type, requestX, requestY, gain);
}

void autoplay_journal_transit(int vehicleId, char const* passengerClass, int originX, int originY, int destinationX, int destinationY, double priority, int transportId)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "Q\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%.4f\t%d\n",
		*CurrentTurn, vehicle->faction_id, vehicleId, vehicle->name(), passengerClass, originX, originY, destinationX, destinationY, priority, transportId);
}

void autoplay_journal_transfer(int passengerVehicleId, int seaTransportVehicleId, bool boarding, bool byTransport)
{
	if (!journalFile)
		return;

	VEH* passenger = &Vehs[passengerVehicleId];
	fprintf(journalFile, "R\t%d\t%d\t%d\t%s\t%d\t%s\t%s\n",
		*CurrentTurn, passenger->faction_id, passengerVehicleId, passenger->name(), seaTransportVehicleId, boarding ? "board" : "unboard", byTransport ? "transport" : "passenger");
}

void autoplay_journal_garrison(int vehicleId, int kind, int destinationX, int destinationY)
{
	if (!journalFile)
		return;

	VEH* vehicle = &Vehs[vehicleId];
	fprintf(journalFile, "H\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\n",
		*CurrentTurn, vehicle->faction_id, vehicleId, vehicle->name(), vehicle->x, vehicle->y, kind, destinationX, destinationY);
}

void autoplay_journal_experiment(int factionId, double rounds, double artilleryShare, int defenders, bool sufficient, char const* role, char const* unitName, double efficiency)
{
	if (!journalFile)
		return;

	fprintf(journalFile, "E\t%d\t%d\t%.2f\t%.2f\t%d\t%d\t%s\t%s\t%.4f\n", *CurrentTurn, factionId, rounds, artilleryShare, defenders, sufficient ? 1 : 0, role, unitName, efficiency);
}

void autoplay_after_load()
{
	startTick = GetTickCount();
	startTurn = *CurrentTurn;
	stopRequested = false;
	finished = false;
	resetCombatStats();

	if (!autoplay.statsPath.empty())
	{
		statsFile = fopen(autoplay.statsPath.c_str(), "w");
		if (statsFile)
		{
			fprintf(statsFile, "phase,turn,year,elapsed_ms,faction,name,alive,wtp,bases,pop,units,combat,colony,former,supply,probe,other,techs,projects,"
				"energy_credits,nutrient_surplus,mineral_surplus,mineral_intake,energy_surplus,economy,psych,labs,"
				"game_score,game_score_other,position_score,"
				"build_colony,build_former,build_combat,build_supply,build_probe,build_other_unit,build_facility,build_project,"
				"tile_farm,tile_mine,tile_solar,tile_forest,tile_road,base_rockiness,"
					"former_working,former_moving,former_idle,former_retargets\n");
		}
		else
		{
			autoplay_log("cannot open stats file %s", autoplay.statsPath.c_str());
		}
	}

	if (!autoplay.journalPath.empty())
	{
		journalFile = fopen(autoplay.journalPath.c_str(), "w");
		if (!journalFile)
			autoplay_log("cannot open journal file %s", autoplay.journalPath.c_str());
	}

	// every faction becomes AI, including the one that was human in the save
	autoplay_log("autoplay start: turn %d, human mask was 0x%02X, playing %d turns, stats csv: %s",
		*CurrentTurn, FactionStatus[0], autoplay.turns, statsFile ? autoplay.statsPath.c_str() : "none");
	startHumanMask = FactionStatus[0];
	startWatchedFaction = *CurrentPlayerFaction;
	FactionStatus[0] = 0;
	// The watched faction (MapWin->cOwner) is the one the engine shows windows to, whatever its control.
	// Faction 0 is the natives, which no window is meant for. -1 is not an option: range checks assert on it.
	// The animations of native combat and moves are skipped by their own stubs.
	*CurrentPlayerFaction = 0;
	for (const std::string& override : autoplay.overrides)
	{
		autoplay_log("option override: %s", override.c_str());
	}

	applyQuietPreferences();
	recordStats("load");
	writeJournalMap("start");
	// the start vehicle rows carry identities even if the save has none
	populateVehiclePad0Map();
	recordJournal();
}

static void pumpMessages()
{
	MSG msg;
	while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
	{
		// player input must not reach the game while AI is moving
		if ((msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST)
			|| (msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST))
			continue;
		if (msg.message == WM_QUIT)
		{
			stopRequested = true;
			continue;
		}
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
}

void autoplay_poll()
{
	// the game resets preferences from the ini on some UI paths
	applyQuietPreferences();

	pumpMessages();

	if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_CANCEL) & 0x8000))
		stopRequested = true;
	if (GetFileAttributesA("autoplay.stop") != INVALID_FILE_ATTRIBUTES)
	{
		stopRequested = true;
		DeleteFileA("autoplay.stop");
	}
	if (stopRequested)
	{
		finish("stop requested");
	}
}

/*
The save is opened later as a normal game, so it gets the human faction back.
*/
static void savePlayableGame(const std::string& path)
{
	int autoplayHumanMask = FactionStatus[0];
	int autoplayWatchedFaction = *CurrentPlayerFaction;
	FactionStatus[0] = startHumanMask;
	*CurrentPlayerFaction = startWatchedFaction;
	int status = mod_save_daemon(path.c_str());
	FactionStatus[0] = autoplayHumanMask;
	*CurrentPlayerFaction = autoplayWatchedFaction;
	autoplay_log("game saved to %s, status %d", path.c_str(), status);
}

static void saveCheckpoint()
{
	std::string runName = !autoplay.journalPath.empty() ? autoplay.journalPath : autoplay.savePath;
	runName = runName.substr(runName.find_last_of("/\\") + 1);
	runName = runName.substr(0, runName.find_last_of('.'));
	if (runName.empty())
		runName = "autoplay";
	CreateDirectoryA("saves/checkpoint", nullptr);
	savePlayableGame("saves/checkpoint/" + runName + "_T" + std::to_string(*CurrentTurn) + ".SAV");
}

static void finish(const char* reason)
{
	if (finished)
		return;
	finished = true;
	autoplay_log("autoplay finished (%s): turn %d, %d popups suppressed", reason, *CurrentTurn, suppressedPopups);
	{
		long long totalMilliseconds = 0;
		std::vector<std::pair<long long, uintptr_t>> byTime;
		for (const auto& item : requestedDelays)
		{
			totalMilliseconds += item.second.second;
			byTime.push_back(std::make_pair(item.second.second, item.first));
		}
		std::sort(byTime.rbegin(), byTime.rend());
		autoplay_log("pacing delays skipped: %lld ms over %d callers; %d explosions and %d unit slides skipped",
			totalMilliseconds, static_cast<int>(byTime.size()), skippedBooms, skippedScoots);
		for (size_t i = 0; i < byTime.size() && i < 12; i++)
		{
			const std::pair<int, long long>& entry = requestedDelays[byTime[i].second];
			autoplay_log("	caller %p: %d calls, %lld ms", reinterpret_cast<void*>(byTime[i].second), entry.first, entry.second);
		}
	}
	logCombatSummary();
	if (statsFile)
	{
		fclose(statsFile);
		statsFile = nullptr;
	}
	if (journalFile)
	{
		writeJournalMap("end");
		fclose(journalFile);
		journalFile = nullptr;
	}
	if (!autoplay.savePath.empty())
	{
		savePlayableGame(autoplay.savePath);
	}
	*ControlTurnA = 1;
}

/*
Replaces Console::human_turn at the end of every round. Repeats only the state resets that function does
and has nothing to wait for.
*/
void autoplay_end_of_round()
{
	*ControlTurnMove = 0;
	for (int vehicleId = 0; vehicleId < *VehCount; vehicleId++)
	{
		Vehs[vehicleId].state &= ~VSTATE_UNK_8000000;
	}

	recordStats("round");
	recordJournal();
	if ((*CurrentTurn - startTurn + 1) % 50 == 0)
		writeJournalMap("round");
	autoplay_log("round done: turn %d", *CurrentTurn);
	if (autoplay.checkpointInterval > 0 && (*CurrentTurn - startTurn + 1) % autoplay.checkpointInterval == 0)
		saveCheckpoint();

	autoplay_poll();

	if (*CurrentTurn - startTurn + 1 >= autoplay.turns)
	{
		finish("turn limit");
	}
}

void autoplay_game_over()
{
	recordStats("gameover");
	autoplay_log("game over: victory type %d", *GameVictoryType);
	finish("game over");
}
