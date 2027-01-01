/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2003-2025 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

#include "TurnBasedCombatManager.h"

#include "ie_stats.h"

#include "DisplayMessage.h"
#include "Game.h"
#include "GameData.h"
#include "Interface.h"
#include "Map.h"
#include "Projectile.h"
#include "RNG.h"
#include "TileMap.h"

#include "GUI/GameControl.h"
#include "GameScript/GSUtils.h"
#include "GameScript/GameScript.h"
#include "Logging/Logging.h"
#include "Scriptable/Actor.h"
#include "Scriptable/Container.h"
#include "Strings/Translation.h"
#include "Tactics/Awareness.h"
#include "Tactics/Narrator.h"
#include "Tactics/Planner.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace GemRB {

static FILE* TBXFile()
{
	static FILE* file = nullptr;
	static bool tried = false;
	if (!tried) {
		tried = true;
		const char* path = getenv("GEMRB_TBXLOG");
		if (path && *path) file = fopen(path, "a");
	}
	return file;
}

bool TBXEnabled()
{
	return TBXFile() != nullptr;
}

void TBXLog(const std::string& line)
{
	FILE* file = TBXFile();
	if (!file) return;
	const Game* game = core->GetGame();
	const TurnBasedCombatManager& tbc = core->tbcManager;
	fprintf(file, "%u %u r%d l%d %s\n", game ? game->GetGameTimeReal() : 0, tbc.timeTurnBased, tbc.roundTurnBased, tbc.currentTurnBasedList, line.c_str());
	fflush(file);
}

std::string TBXActor(Scriptable* who)
{
	if (!who) return "-";
	Actor* actor = Scriptable::As<Actor>(who);
	const Holder<Action> current = who->GetCurrentAction();
	std::string target = "-";
	if (who->objects.LastTarget && core->GetGame()) {
		const Actor* tar = core->GetGame()->GetActorByGlobalID(who->objects.LastTarget);
		if (tar) target = fmt::format("{}#{}", tar->GetScriptName().c_str(), tar->GetGlobalID());
	}
	return fmt::format("{}#{} ea={} hp={} pos={}.{} inlist={} cur={} spell={} tgt={} st={:x}", who->GetScriptName().c_str(), who->GetGlobalID(),
			   actor ? (int) actor->GetStat(IE_EA) : -1, actor ? (int) actor->GetStat(IE_HITPOINTS) : -1, who->Pos.x, who->Pos.y,
			   actor && actor->InInitiativeList() ? 1 : 0, current ? (int) current->actionID : -1,
			   who->SpellResRef.IsEmpty() ? "-" : who->SpellResRef.c_str(), target, actor ? (unsigned int) actor->GetStat(IE_STATE_ID) : 0u);
}

static std::string TBXSlot(const InitiativeSlot* slot)
{
	if (!slot) return "slot=none";
	return fmt::format("moves={:.2f} main={} free={} delay={} init={}", slot->movesleft, slot->haveaction ? 1 : 0, slot->havefreeaction ? 1 : 0, slot->delayaction ? 1 : 0, slot->initiative);
}

// =============================================================================
// Slot Access Methods
// =============================================================================

InitiativeSlot* TurnBasedCombatManager::GetCurrentTurnBasedSlot()
{
	if (currentTurnBasedList < 0 || currentTurnBasedList >= MAX_ATTACK_LISTS) {
		return nullptr;
	}

	if (initiatives[currentTurnBasedList].empty()) {
		return nullptr;
	}

	if (currentTurnBasedSlot < 0) {
		return nullptr;
	}

	size_t slot = static_cast<size_t>(currentTurnBasedSlot);
	if (slot >= initiatives[currentTurnBasedList].size()) {
		return nullptr;
	}

	return &initiatives[currentTurnBasedList][slot];
}

const InitiativeSlot* TurnBasedCombatManager::GetCurrentTurnBasedSlot() const
{
	if (currentTurnBasedList < 0 || currentTurnBasedList >= MAX_ATTACK_LISTS) {
		return nullptr;
	}

	if (initiatives[currentTurnBasedList].empty()) {
		return nullptr;
	}

	if (currentTurnBasedSlot < 0) {
		return nullptr;
	}

	size_t slot = static_cast<size_t>(currentTurnBasedSlot);
	if (slot >= initiatives[currentTurnBasedList].size()) {
		return nullptr;
	}

	return &initiatives[currentTurnBasedList][slot];
}

InitiativeSlot* TurnBasedCombatManager::GetTurnBasedSlot(Actor* actor)
{
	if (!actor->InInitiativeList()) {
		actor->MoveToInitiativeList();
	}

	for (int list = 0; list < MAX_ATTACK_LISTS; list++) {
		for (auto& slot : initiatives[list]) {
			if (slot.actor == actor) {
				return &slot;
			}
		}
	}

	return nullptr;
}

InitiativeSlot* TurnBasedCombatManager::GetTurnBasedSlotWithAttack(Actor* actor)
{
	if (actor->AuraCooldown) {
		return nullptr;
	}
	for (int list = 0; list < MAX_ATTACK_LISTS; list++) {
		for (auto& slot : initiatives[list]) {
			if (slot.actor == actor && slot.haveaction) {
				return &slot;
			}
		}
	}
	return nullptr;
}

bool TurnBasedCombatManager::EnemyInMeleeRange(const Actor* actor) const
{
	const ITMExtHeader* header = actor->GetWeapon(false);
	if (header && header->AttackType != ITEM_AT_MELEE) {
		return false;
	}
	unsigned int reach = actor->GetWeaponRange(false);
	for (const auto& slot : initiatives[0]) {
		const Actor* enemy = slot.actor;
		if (!enemy || enemy == actor || enemy->GetCurrentArea() != actor->GetCurrentArea()) {
			continue;
		}
		if ((enemy->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP)) || (enemy->GetStat(IE_STATE_ID) & STATE_DEAD)) {
			continue;
		}
		if (EARelation(actor, enemy) == EAR_HOSTILE && !enemy->IsInvisibleTo(actor) && WithinPersonalRange(actor, enemy, reach)) {
			return true;
		}
	}
	return false;
}

// The lane shows a later phase only after the phase before permits it (docs/RULES.md, B63)
void TurnBasedCombatManager::AddNextPhase(int list, const InitiativeSlot& slot)
{
	int next = list + 1;
	Actor* actor = slot.actor;
	if (next >= MAX_ATTACK_LISTS || !actor || !slot.meleeAttack) {
		return;
	}
	if (actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP)) {
		return;
	}
	auto order = [this](const Actor* act) {
		for (size_t idx = 0; idx < initiatives[0].size(); idx++) {
			if (initiatives[0][idx].actor == act) {
				return idx;
			}
		}
		return initiatives[0].size();
	};
	size_t first = order(actor);
	if (first >= initiatives[0].size() || initiatives[0][first].laterPhases < next) {
		return;
	}
	for (const auto& other : initiatives[next]) {
		if (other.actor == actor) {
			return;
		}
	}
	if (!EnemyInMeleeRange(actor)) {
		return;
	}

	InitiativeSlot phase = initiatives[0][first];
	phase.movesleft = 0.0f;
	phase.haveaction = true;
	phase.havefreeaction = false;
	phase.delayaction = false;
	phase.delayCount = 0;
	phase.meleeAttack = false;
	phase.laterPhases = 0;
	phase.volleyTarget = 0;
	// Keep the order of list 0
	auto pos = std::find_if(initiatives[next].begin(), initiatives[next].end(), [&order, first](const InitiativeSlot& other) {
		return order(other.actor) > first;
	});
	initiatives[next].insert(pos, phase);
}

// An actor that walks has no second attack in the round (docs/RULES.md, B114)
void TurnBasedCombatManager::DropLaterPhases(const Actor* actor)
{
	for (auto& slot : initiatives[0]) {
		if (slot.actor == actor) {
			slot.laterPhases = 0;
			slot.laterPhasesLost = true;
		}
	}
}

bool TurnBasedCombatManager::IsAttackAbility(const ResRef& spell)
{
	static const std::array<ResRef, 14> abilities { {
		"SPCL121", // Called Shot
		"SPCL144", // Kai
		"SPCL423", // Poison Weapon
		"SPCL521", // Offensive Spin
		"SPCL522", // Defensive Spin
		"SPCL811", // Stunning Blow
		"SPCL820", // Quivering Palm
		"SPCL900", // Whirlwind Attack
		"SPCL901", // Greater Whirlwind Attack
		"SPCL902", // Deathblow
		"SPCL905", // Critical Strike
		"SPCL906", // Power Attack
		"SPCL909", // Smite
		"SPCL916", // Assassination
	} };
	return std::find(abilities.begin(), abilities.end(), spell) != abilities.end();
}

void TurnBasedCombatManager::NoteAttackAbility(Actor* actor)
{
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	if (!slot || slot->actor != actor || slot->attackAbility) {
		return;
	}
	slot->attackAbility = true;
	// The turn of an enemy stays open for the attack
	actor->lastInit = core->GetGame()->GetGameTimeReal();
}

// 0: no change of the speed, -1: slowed, 1 to 3: the types of haste
static int GetHasteState(const Actor* actor)
{
	ieDword state = actor->GetStat(IE_STATE_ID);
	if (state & STATE_HASTED) {
		return 2 + static_cast<int>(actor->GetStat(IE_IMPROVEDHASTE));
	}
	return state & STATE_SLOWED ? -1 : 0;
}

static void CountAttacksAgain(InitiativeSlot& slot)
{
	slot.actor->CountAttacks();
	slot.laterPhases = slot.laterPhasesLost ? 0 : Clamp(slot.actor->attackcount - 1, 0, TurnBasedCombatManager::MAX_ATTACK_LISTS - 1);
	slot.hasteState = GetHasteState(slot.actor);
}

void TurnBasedCombatManager::UpdateAttacks(Actor* actor)
{
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	if (!slot || slot->actor != actor || currentTurnBasedList != 0 || !(slot->attackAbility || slot->attackAbilityEnded) || FreeAttackRuns()) {
		return;
	}
	CountAttacksAgain(*slot);
}

void TurnBasedCombatManager::NoteShot(const Actor* actor, ieDword targetID)
{
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	if (!slot || slot->actor != actor || currentTurnBasedList != 0 || FreeAttackRuns()) {
		return;
	}
	// The extra attack of the second weapon is no missile
	if (slot->volleyTarget || actor->IsDualWielding()) {
		slot->laterPhases = std::max(slot->laterPhases - 1, 0);
	}
	slot->volleyTarget = targetID;
}

bool TurnBasedCombatManager::VolleyRuns(const Actor* actor) const
{
	if (!actor || actor != currentTurnBasedActor || currentTurnBasedList != 0 || FreeAttackRuns() || IsDead(actor)) {
		return false;
	}
	const InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	return slot && slot->actor == actor && slot->volleyTarget && slot->laterPhases > 0;
}

void TurnBasedCombatManager::UpdateVolley()
{
	Actor* actor = currentTurnBasedActor;
	if (!VolleyRuns(actor)) {
		return;
	}
	const Game* game = core->GetGame();
	uint32_t now = game->GetGameTimeReal();
	if (actor->InAttack() || actor->BlowIsPending()) {
		actor->lastInit = now;
		return;
	}
	const Actor* target = game->GetActorByGlobalID(GetCurrentTurnBasedSlot()->volleyTarget);
	bool ordered = actor->GetCurrentAction() || actor->GetNextAction();
	// The script of a creature can give the next order a moment later
	if (!target || IsDead(target) || (actor->ObeysPlayer() && !ordered) || now - actor->lastInit > 20) {
		DropLaterPhases(actor);
	}
}

bool TurnBasedCombatManager::ExtraPhaseAllowed(int list, const InitiativeSlot& slot) const
{
	if (list <= 0) {
		return true;
	}
	if (!slot.actor || list >= MAX_ATTACK_LISTS) {
		return false;
	}
	for (const auto& prev : initiatives[list - 1]) {
		if (prev.actor == slot.actor) {
			return prev.meleeAttack && EnemyInMeleeRange(slot.actor);
		}
	}
	return false;
}

// The number of opportunity attacks in one round (docs/RULES.md, B33): warriors and monsters 3,
// all other characters 1, and 1 more for each 5 levels or Hit Dice.
static int OpportunityAttackLimit(const Actor* actor)
{
	bool warrior = actor->IsWarrior() || !actor->HasPlayerClass();
	return (warrior ? 3 : 1) + static_cast<int>(actor->GetXPLevel(true)) / 5;
}

// The part of the rule that is the same for each target
static bool HasOpportunityAttack(const TurnBasedCombatManager& tbc, const Actor* attacker)
{
	if (tbc.rules.freeAttacks == TurnRules::FreeAttacks::Off || attacker->AuraCooldown) {
		return false;
	}
	// The attack ends Sanctuary, Invisibility and Hide in Shadows. A protected party member does not
	// attack by itself (docs/RULES.md, B290).
	if (attacker->IsInExtendedParty() && attacker->IsInvisibleTo(nullptr)) {
		return false;
	}
	const auto& attacks = tbc.opportunityAttacks;
	const auto count = std::count_if(attacks.begin(), attacks.end(), [attacker](const std::pair<ieDword, ieDword>& attack) {
		return attack.first == attacker->GetGlobalID();
	});
	return count < OpportunityAttackLimit(attacker);
}

// The body and the weapon permit an opportunity attack
static bool CanStrike(const Actor* attacker)
{
	// can attack?
	if (attacker->GetStance() == IE_ANI_DIE ||
	    attacker->GetStance() == IE_ANI_TWITCH ||
	    attacker->GetStance() == IE_ANI_SLEEP ||
	    attacker->GetStance() == IE_ANI_CAST) {
		return false;
	}
	// can move?
	if (attacker->Immobile() ||
	    (attacker->Modified[IE_STATE_ID] & (STATE_CANTMOVE | STATE_PANIC)) ||
	    (attacker->GetBase(IE_STATE_ID) & (STATE_CANTMOVE | STATE_PANIC))) {
		return false;
	}
	// melee weapon only
	const ITMExtHeader* header = attacker->GetWeapon(false);
	return !header || header->AttackType == ITEM_AT_MELEE;
}

// The attacker sees an enemy
static bool SeesEnemy(const Actor* attacker, const Actor* target)
{
	// enemy?
	if (attacker == target || (target->IsPC() && attacker->IsPC()) || EARelation(target, attacker) != EAR_HOSTILE) {
		return false;
	}
	// current area?
	if (attacker->GetCurrentArea() != target->GetCurrentArea()) {
		return false;
	}
	// can see?
	return !target->IsInvisibleTo(attacker) && CanSee(attacker, target, true, 0);
}

bool TurnBasedCombatManager::CanMakeOpportunityAttack(const Actor* attacker, const Actor* target) const
{
	// one opportunity attack against one opponent in each round
	const auto attack = std::make_pair(attacker->GetGlobalID(), target->GetGlobalID());
	return HasOpportunityAttack(*this, attacker) &&
		std::find(opportunityAttacks.begin(), opportunityAttacks.end(), attack) == opportunityAttacks.end();
}

bool TurnBasedCombatManager::HasThreatRange(const Actor* actor) const
{
	// a neutral creature has no enemies
	const ieDword side = actor->GetStat(IE_EA);
	if (side > EA_GOODCUTOFF && side < EA_EVILCUTOFF) return false;
	return !IsDead(actor) && CanStrike(actor) && HasOpportunityAttack(*this, actor);
}

bool TurnBasedCombatManager::IsInThreatRange(const Actor* actor, const Actor* target) const
{
	return !IsDead(target) && SeesEnemy(actor, target) && WithinPersonalRange(actor, target, actor->GetWeaponRange(false));
}

bool TurnBasedCombatManager::ReadyForOpportunityAttack(Actor* enemy, Actor* target) const
{
	// The attack is free: the enemy needs no attack of the round, only an opportunity attack
	// that is left (docs/RULES.md, B33).
	return enemy && CanStrike(enemy) && SeesEnemy(enemy, target) && CanMakeOpportunityAttack(enemy, target);
}

bool TurnBasedCombatManager::ProvokeByAction(Actor* actor)
{
	if (!ActionsProvoke() || !actor || actor != currentTurnBasedActor || FreeAttackRuns() || opportunity) {
		return false;
	}
	std::vector<ieDword> enemies = EnemiesInReach(actor);
	if (enemies.empty()) {
		return false;
	}
	opportunists = std::move(enemies);
	opportunity = actor->GetGlobalID();
	return true;
}

std::vector<ieDword> TurnBasedCombatManager::EnemiesInReach(Actor* target) const
{
	std::vector<ieDword> enemies;
	for (const InitiativeSlot& slot : initiatives[0]) {
		Actor* enemy = slot.actor;
		if (ReadyForOpportunityAttack(enemy, target) && WithinPersonalRange(enemy, target, enemy->GetWeaponRange(false))) {
			enemies.push_back(enemy->GetGlobalID());
		}
	}
	return enemies;
}

bool TurnBasedCombatManager::ExitWaits(Actor* actor, std::vector<Actor*> travellers)
{
	if (!IsTurnBased() || !actor->InInitiativeList()) {
		return false;
	}
	if (IsDead(actor)) {
		actor->UseExit(0);
		return true;
	}
	// a free attack can kill or hold a traveller. A held traveller stays, and the others stay with it.
	for (const Actor* traveller : travellers) {
		ieDword state = traveller->Modified[IE_STATE_ID] | traveller->GetBase(IE_STATE_ID);
		if (!IsDead(traveller) && (traveller->Immobile() || (state & STATE_CANTMOVE))) {
			actor->UseExit(0);
			return true;
		}
	}
	if (opportunity || FreeAttackRuns()) {
		return true;
	}
	// The free attacks are against one traveller at a time. The exit asks again after them.
	std::stable_partition(travellers.begin(), travellers.end(), [actor](const Actor* traveller) {
		return traveller == actor;
	});
	for (Actor* traveller : travellers) {
		std::vector<ieDword> enemies;
		if (!IsDead(traveller)) {
			enemies = EnemiesInReach(traveller);
		}
		if (enemies.empty()) {
			continue;
		}
		// Free attacks interrupt the turn of a party member. If there is no such turn, the exit waits for it.
		if (currentTurnBasedActor && currentTurnBasedActor->IsPC()) {
			opportunists = std::move(enemies);
			opportunity = traveller->GetGlobalID();
			actor->ClearPath(true);
		}
		return true;
	}
	return false;
}

void TurnBasedCombatManager::OrderOpportunityAttack(Actor* opportunist)
{
	const Actor* target = core->GetGame()->GetActorByGlobalID(opportunity);
	Holder<Action> attack = target ? GenerateActionDirect("Attack([-1])", target) : nullptr;
	if (!attack) {
		return;
	}
	// The attack comes first. The current action continues after the opportunity attack.
	Holder<Action> current = opportunist->GetCurrentAction();
	if (current) {
		opportunist->AddActionInFront(current);
		opportunist->ReleaseCurrentAction();
	}
	opportunist->AddActionInFront(attack);
	opportunistAction = attack;
}

void TurnBasedCombatManager::ReleaseOpportunityAttack()
{
	if (!opportunistAction) {
		return;
	}
	Actor* opportunist = opportunistID && core->GetGame() ? core->GetGame()->GetActorByGlobalID(opportunistID) : nullptr;
	if (opportunist && opportunist->GetCurrentAction() == opportunistAction) {
		opportunist->ReleaseCurrentAction();
	} else if (opportunist && opportunist->GetNextAction() == opportunistAction) {
		opportunist->PopNextAction();
	}
	opportunistAction = nullptr;
}

void TurnBasedCombatManager::RestoreOpportunist()
{
	if (!opportunistID) {
		return;
	}
	ReleaseOpportunityAttack();
	if (currentTurnBasedActor && currentTurnBasedActor->GetGlobalID() == opportunistID) {
		InitiativeSlot* slot = GetCurrentTurnBasedSlot();
		if (slot && slot->actor == currentTurnBasedActor) {
			slot->haveaction = opportunistHadAction;
			slot->movesleft = opportunistMovesLeft;
		}
		currentTurnBasedActor->attackcount = opportunistAttackCount;
	}
	opportunistID = 0;
}

// =============================================================================
// Search for the party (docs/RULES.md, B109)
// =============================================================================

// A hostile creature that is awake, can move and is not afraid
static bool CanSearch(const Actor* enemy)
{
	ieDword state = enemy->Modified[IE_STATE_ID] | enemy->GetBase(IE_STATE_ID);
	return enemy->Modified[IE_EA] >= EA_EVILCUTOFF && !TurnBasedCombatManager::IsDead(enemy) && !enemy->Immobile() &&
		!(state & (STATE_CANTMOVE | STATE_CANTSEE | STATE_PANIC));
}

bool TurnBasedCombatManager::UpdatePartySightings()
{
	Game* game = core->GetGame();
	bool found = false;
	for (const InitiativeSlot& slot : initiatives[0]) {
		Actor* enemy = slot.actor;
		if (!enemy || enemy->Modified[IE_EA] < EA_EVILCUTOFF) continue;

		// The party sees a bit farther than most enemies. An enemy that the party sees also knows
		// where the party is. If not, a walk back at the start of a fight stops turn-based mode.
		const Actor* seen = nullptr;
		bool inView = false;
		const Map* area = enemy->GetCurrentArea();
		if (area && CanSearch(enemy)) {
			bool visible = area->IsVisible(enemy->Pos) && !(enemy->Modified[IE_STATE_ID] & STATE_BLIND);
			for (const Actor* pc : game->GetPCs()) {
				if (pc->GetCurrentArea() != area || IsDead(pc) || pc->IsInvisibleTo(enemy)) continue;
				if (CanSee(enemy, pc, true, 0)) {
					seen = pc;
					inView = true;
					break;
				}
				if (visible && (!seen || SquaredDistance(enemy->Pos, pc->Pos) < SquaredDistance(enemy->Pos, seen->Pos))) {
					seen = pc;
				}
			}
		}
		// an enemy that did not notice the fight does not know where the party is
		if (seen && Tactics::IsAware(enemy)) {
			partySeen[enemy->GetGlobalID()].pos = seen->Pos;
		}
		auto it = partySeen.find(enemy->GetGlobalID());
		if (it != partySeen.end()) {
			it->second.inView = inView;
		}
		// An invisible enemy that sees the party must also act. If not, the fight does not end (B119).
		bool acts = enemy->InMove() || enemy->InAttack() || enemy->CurrentActionState > 0;
		found = found || (inView && (acts || !IsHidden(enemy)));
	}
	return found;
}

bool TurnBasedCombatManager::SideSees(const Actor* actor, const Scriptable* target) const
{
	const Map* area = actor->GetCurrentArea();
	if (!area || !target || target->GetCurrentArea() != area) return false;
	if (CanSee(actor, target, true, 0)) return true;
	if (actor->GetStat(IE_STATE_ID) & STATE_BLIND) return false;
	// the player can select each target that the map shows
	if (actor->GetStat(IE_EA) <= EA_GOODCUTOFF && area->IsVisible(target->Pos)) return true;
	for (const InitiativeSlot& slot : initiatives[0]) {
		const Actor* other = slot.actor;
		if (!other || other == actor || IsDead(other) || EARelation(actor, other) != EAR_FRIEND) continue;
		if (other->GetStat(IE_STATE_ID) & (STATE_CANTSEE | STATE_BLIND)) continue;
		if (CanSee(other, target, true, 0)) return true;
	}
	return false;
}

bool TurnBasedCombatManager::PartySearched() const
{
	for (const InitiativeSlot& slot : initiatives[0]) {
		const Actor* enemy = slot.actor;
		if (enemy && HasParty(enemy->GetCurrentArea()) && CanSearch(enemy) && partySeen.count(enemy->GetGlobalID())) {
			return true;
		}
	}
	return false;
}

bool TurnBasedCombatManager::RoundComplete() const
{
	return roundTurnBased && !currentTurnBasedActor && !turnActorGone && timeTurnBased >= timeTurnBasedNeed;
}

bool TurnBasedCombatManager::SearchContinues(bool enemyPresent)
{
	bool found = UpdatePartySightings();
	// The search is a part of a fight. It does not start a fight.
	if (!roundTurnBased) {
		return false;
	}
	if (enemyPresent || found) {
		roundPartyLost = 0;
		return found;
	}
	if (!roundPartyLost) {
		roundPartyLost = roundTurnBased;
	}
	if (RoundComplete() && roundTurnBased >= roundPartyLost + SEARCH_ROUNDS) {
		return false;
	}
	return PartySearched();
}

void TurnBasedCombatManager::OrderSearch()
{
	Actor* enemy = currentTurnBasedActor;
	if (!enemy || currentTurnBasedList != 0 || FreeAttackRuns()) {
		return;
	}
	auto seen = partySeen.find(enemy->GetGlobalID());
	if (seen == partySeen.end() || !CanSearch(enemy)) {
		return;
	}
	uint32_t now = core->GetGame()->GetGameTimeReal();
	const Map* area = enemy->GetCurrentArea();
	if (seen->second.inView) {
		// The enemy found the party. Its script gets the time to give an order.
		if (searchAction && enemy->GetCurrentAction() == searchAction) {
			enemy->ClearPath(true);
			enemy->lastInit = now;
		}
		ReleaseSearch();
		return;
	}
	// The script of the enemy comes first: an attack continues to the target.
	// The party can see an enemy that does not see the party. This enemy also searches.
	if (searchOrdered || !area || now - enemy->lastInit < 8 || enemy->InMove() || enemy->InAttack() || enemy->CurrentActionState > 0) {
		return;
	}
	searchOrdered = true;

	// An archer shoots at a character that only its side sees (docs/RULES.md, B183)
	const Actor* target = nullptr;
	for (const Actor* pc : core->GetGame()->GetPCs()) {
		if (IsDead(pc) || !enemy->HasLongShot(pc) || !CanSee(enemy, pc, false, GA_NO_DEAD | GA_NO_HIDDEN)) continue;
		if (!WithinPersonalRange(enemy, pc, enemy->GetWeaponRange(false, pc))) continue;
		if (!target || SquaredDistance(enemy->Pos, pc->Pos) < SquaredDistance(enemy->Pos, target->Pos)) {
			target = pc;
		}
	}
	if (target) {
		OrderInTurn(enemy, GenerateActionDirect("AttackOneRound([-1])", target));
		return;
	}

	// Go to the last known position. If the enemy is there, or if the way is blocked, look around it.
	const Point& last = seen->second.pos;
	int range = enemy->GetVisualRange() * 8;
	for (int i = 0; i < 8; i++) {
		Point dest = last;
		if (i > 0) {
			dest.x += RAND(-range, range);
			dest.y += RAND(-range, range) * 3 / 4;
		}
		if (Distance(dest, enemy->Pos) < 48 || FindRoute(enemy, dest, 0).Empty()) {
			continue;
		}
		Holder<Action> walk = GenerateAction("MoveToPoint([0.0])");
		if (!walk) return;
		walk->pointParameter = dest;
		OrderInTurn(enemy, walk);
		return;
	}
}

void TurnBasedCombatManager::OrderInTurn(Actor* enemy, Holder<Action> order)
{
	if (!order) return;
	// The current action continues after the order
	Holder<Action> current = enemy->GetCurrentAction();
	if (current) {
		enemy->AddActionInFront(current);
		enemy->ReleaseCurrentAction();
	}
	enemy->SetWait(0);
	enemy->AddActionInFront(order);
	searchAction = std::move(order);
	searchActorID = enemy->GetGlobalID();
	enemy->lastInit = core->GetGame()->GetGameTimeReal();
}

void TurnBasedCombatManager::ReleaseSearch()
{
	if (!searchAction) {
		return;
	}
	Actor* enemy = core->GetGame() ? core->GetGame()->GetActorByGlobalID(searchActorID) : nullptr;
	if (enemy && enemy->GetCurrentAction() == searchAction) {
		enemy->ReleaseCurrentAction();
	} else if (enemy && enemy->GetNextAction() == searchAction) {
		enemy->PopNextAction();
	}
	searchAction = nullptr;
}

// =============================================================================
// Turn Management
// =============================================================================

void TurnBasedCombatManager::InitTurnBasedSlot()
{
	ReleaseSearch();
	searchOrdered = false;
	rules = TurnRules::Read(core->GetDictionary());
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	currentTurnBasedActor = slot ? slot->actor : nullptr;
	lastTurnBasedTarget = 0;
	equipmentPaidBy = nullptr;
	lootPaidBy = nullptr;
	groundActionPaidBy = nullptr;
	groundFreePaidBy = nullptr;
	givePaidBy = nullptr;
	scriptMessageShown = false;
	if (currentTurnBasedActor) {
		RNG::getInstance().reseedRules((3ULL << 60) | TurnKey(currentTurnBasedActor));
	}
	castOrderID = 0;

	if (slot && !slot->delayaction) {
		if (currentTurnBasedList == 0) {
			slot->movesleft = slot->movesKept;
			slot->havefreeaction = !slot->freeActionKept;
		} else {
			// A later phase is an attack only: no movement (docs/RULES.md, B63)
			slot->movesleft = 0.0f;
		}
	}

	// The delayed attack is being played out now, so consume the flag. Nothing else
	// ever clears it: leaving it set would keep the actor out of the movesleft /
	// free-action grant for the rest of the combat, and make it ineligible for a
	// further delay, because EndTurn refuses to re-delay a slot that is already marked.
	if (slot) {
		slot->delayaction = false;
	}

	// No slot means no current actor (empty list, or currentTurnBasedList out of range).
	// Everything below dereferences the actor, so stop here and let the caller's own
	// null check decide what to do; the environment phase reaches this legitimately.
	if (!currentTurnBasedActor) {
		return;
	}
	// Haste or Slow before the turn changes the attacks of this turn (docs/RULES.md, B348)
	if (currentTurnBasedList == 0 && slot->haveaction && slot->hasteState != GetHasteState(currentTurnBasedActor)) {
		CountAttacksAgain(*slot);
	}
	if (TBXEnabled()) TBXLog(fmt::format("TURN-START {} {} queue={}", TBXActor(currentTurnBasedActor), TBXSlot(slot), currentTurnBasedActor->GetNextAction() ? 1 : 0));

	if (currentTurnBasedActor->IsPC() && currentTurnBasedActor->GetStance() != IE_ANI_CAST && !currentTurnBasedActor->TurnBasedSpell) {
		currentTurnBasedActor->ClearPath(true);
		currentTurnBasedActor->ClearActions();
	}
	currentTurnBasedActor->lastInit = core->GetGame()->GetGameTimeReal();
	if (currentTurnBasedList == 0) {
		Tactics::TurnStart(currentTurnBasedActor);
		Tactics::UpdateAwareness(true);
		Tactics::Shout(currentTurnBasedActor);
	}

	GameControl* gc = core->GetGameControl();
	if (gc) gc->NewCameraTurn(currentTurnBasedActor);

	currentTurnBasedActor->StartCharmedTurn();
	// A later phase is an attack only
	currentTurnBasedActor->StartConfusedTurn(currentTurnBasedList > 0);
	currentTurnBasedActor->StartPanickedTurn();
	currentTurnBasedActor->StartBerserkTurn();
}

// A new round for this slot. Actor::InitRound comes first.
static void ResetSlot(InitiativeSlot& slot)
{
	slot.haveaction = true;
	slot.havefreeaction = true;
	slot.freeActionKept = false;
	slot.delayaction = false;
	slot.delayCount = 0;
	slot.movesleft = 1.0f;
	slot.movesKept = 1.0f;
	slot.meleeAttack = false;
	slot.volleyTarget = 0;
	slot.laterPhasesLost = false;
	slot.attackAbilityEnded = slot.attackAbility;
	slot.attackAbility = false;
	// The later phases come only after a melee attack (docs/RULES.md, B63)
	slot.laterPhases = std::min(std::max(slot.actor->attackcount - 1, 0), TurnBasedCombatManager::MAX_ATTACK_LISTS - 1);
	slot.hasteState = GetHasteState(slot.actor);
}

// The option "Round messages"
static bool LogsRounds()
{
	return core->GetDictionary().Get("TB Round Log", 1) != 0;
}

void TurnBasedCombatManager::FirstRoundStart()
{
	currentTurnBasedSlot = 0;
	currentTurnBasedList = 0;
	opportunity = 0;
	opportunityAttacks.clear();
	opportunistID = 0;
	summonedInRound.clear();
	if (roundTurnBased == 0) {
		AddAllies();
	}
	joinedInRound.clear();
	roundTurnBased++;
	RNG::getInstance().reseedRules((2ULL << 60) | static_cast<uint64_t>(roundTurnBased));

	if (roundTurnBased == 1) {
		timeTurnBased = core->GetGame()->GetGameTimeReal();
		// timeTurnBased counts GameTime ticks, so the delta baseline must start here
		// or the first update would add the whole elapsed game time in one step.
		lastRealTime = timeTurnBased;
	}
	// The option "Turn order": all creatures roll again. Round 1 also starts when turn-based mode goes off and on:
	// the rolls stay.
	rules = TurnRules::Read(core->GetDictionary());
	if (rules.order == TurnRules::Order::EachRound && roundTurnBased > 1) {
		initiativeRolls.clear();
	}
	// No new roll: only Haste and Slow change the number (docs/RULES.md, F218)
	for (InitiativeSlot& slot : initiatives[0]) {
		if (!IsDead(slot.actor)) {
			slot.initiative = GetInitiative(slot.actor);
		}
	}

	// A dead party member keeps its place in the order (B59). Sort only the other slots.
	std::vector<InitiativeSlot> living;
	for (const InitiativeSlot& slot : initiatives[0]) {
		if (!IsDead(slot.actor)) {
			living.push_back(slot);
		}
	}
	std::sort(living.begin(), living.end(), [this](const InitiativeSlot& a, const InitiativeSlot& b) {
		if (a.initiative != b.initiative) {
			return a.initiative < b.initiative;
		}
		return initiativeRolls[a.actor->GetGlobalID()].order < initiativeRolls[b.actor->GetGlobalID()].order;
	});
	auto nextLiving = living.begin();
	for (InitiativeSlot& slot : initiatives[0]) {
		if (!IsDead(slot.actor)) {
			slot = *nextLiving++;
		}
	}
	// A dead party member gets no turn: the round starts with the first slot after it
	while (currentTurnBasedSlot < static_cast<int>(initiatives[0].size()) && KeepsDeadSlot(initiatives[0][currentTurnBasedSlot].actor)) {
		currentTurnBasedSlot++;
	}

	for (size_t idx = 0; idx < initiatives[0].size(); idx++) {
		if (!IsDead(initiatives[0][idx].actor)) {
			initiatives[0][idx].actor->InitRound(timeTurnBased);
		}
		ResetSlot(initiatives[0][idx]);
		// Stop all movement at combat start
		if (roundTurnBased == 1) {
			Actor* actor = initiatives[0][idx].actor;
			actor->ClearPath(true);
			// A spell that started before the fight stays and uses the action of round 1 (docs/RULES.md, B313, B358).
			// A long spell gets the status "Casting". A short spell takes effect in the turn of the caster.
			if (actor->SpellCountdown && !actor->TurnBasedSpell) {
				// only the spell stays, not the orders after it
				actor->CurrentActionInterruptible = false;
				actor->ClearActions(3);
				actor->TurnBasedSpell = true;
				actor->SpellBeforeFight = true;
				// an object like [PC] is empty when the caster does not see the target now
				if (core->GetGame()->GetActorByGlobalID(actor->objects.LastSpellTarget)) {
					actor->CurrentActionTarget = actor->objects.LastSpellTarget;
				}
				if (actor->RoundSpell) {
					actor->CastingSpell = true;
					actor->HoldCastingGlow(true);
				}
				if (!SpellNeedsNoAction(actor->SpellResRef, actor)) {
					initiatives[0][idx].haveaction = false;
				}
			}
			// A spell of the fight stays when turn-based mode goes off and on (B213)
			if (!actor->TurnBasedSpell) {
				actor->ClearActions();
			}
			// The fight clock does not count down the item and spell delay of real time.
			// RestoreSpentActions marks a potion of the last round as the free action (B43).
			initiatives[0][idx].actor->AuraCooldown = 0;
		}
	}

	// AddNextPhase fills the later lists in the round
	for (size_t attacks = 1; attacks < static_cast<size_t>(MAX_ATTACK_LISTS); attacks++) {
		initiatives[attacks].clear();
	}

	if (roundTurnBased == 1) {
		RestoreSpentActions();
	}

	if (TBXEnabled()) {
		std::string order;
		for (const auto& s : initiatives[0]) order += fmt::format(" {}#{}:{}", s.actor->GetScriptName().c_str(), s.actor->GetGlobalID(), s.initiative);
		TBXLog("ROUND" + order);
	}
	InitTurnBasedSlot();

	if (LogsRounds()) {
		String rollLog = Translate(1060, roundTurnBased);
		displaymsg->DisplayString(std::move(rollLog), GUIColors::GOLD, 0);
	}
	// Tell the player who acts first, also when it is an enemy. The turn of an actor that cannot act
	// (stunned, held, asleep, charmed, in the maze) ends without action, so name the first actor that can act
	// (B35, B221, B542).
	const Actor* first = currentTurnBasedActor ? currentTurnBasedActor : initiatives[0][0].actor;
	for (const InitiativeSlot& slot : initiatives[0]) {
		const Actor* actor = slot.actor;
		if (actor && !IsDead(actor) && !actor->Immobile() && !actor->GetStat(IE_AVATARREMOVAL) && !(actor->GetStat(IE_STATE_ID) & STATE_CANTMOVE) && !actor->LosesTurnToCharm()) {
			first = actor;
			break;
		}
	}
	// The turn of an invisible enemy is hidden (docs/RULES.md, B119)
	if (LogsRounds() && !IsHidden(first)) {
		String firstLog = Translate(1061, first->GetShortName());
		displaymsg->DisplayString(std::move(firstLog), GUIColors::GOLD, 0);
	}

	core->GetGame()->SelectActor(nullptr, false, SELECT_REPLACE);
	if (currentTurnBasedActor && (currentTurnBasedActor->IsInExtendedParty() || currentTurnBasedActor->ObeysPlayer())) {
		core->GetGame()->SelectActor(currentTurnBasedActor, true, SELECT_REPLACE);
	}
}

// Write the message only into the message log.
static void LogTurnBased(const String& text)
{
	displaymsg->DisplayMarkupString(fmt::format(u"[p][color={:08X}]{}[/color][/p]", displaymsg->GetColor(GUIColors::GOLD).Packed(), text));
}

bool TurnBasedCombatManager::TalkRuns() const
{
	const GameControl* gc = core->GetGameControl();
	return gc && gc->InDialog() && !initiatives[0].empty();
}

void TurnBasedCombatManager::NoteCastOrder(const Actor* actor)
{
	castOrderID = actor->GetGlobalID();
	castOrderTime = core->GetGame()->GetGameTimeReal();
}

bool TurnBasedCombatManager::ShortSpellPlays(const Actor* caster) const
{
	if (SpellCountsDownInTurn(caster) || FlameBurns(caster)) {
		return true;
	}
	const Map* area = caster->GetCurrentArea();
	if (caster->CastingSpell || castOrderID != caster->GetGlobalID() || !area) {
		return false;
	}
	// The action starts a moment after the order. An action that cannot start must not hold the turn.
	bool ordered = caster->GetCurrentAction() || caster->GetNextAction();
	if (ordered && core->GetGame()->GetGameTimeReal() - castOrderTime <= 8) {
		return true;
	}
	proIterator iter;
	size_t count = area->GetProjectileCount(iter);
	while (count--) {
		const Projectile* pro = area->GetNextProjectile(iter++);
		if (pro && pro->FliesFrom(castOrderID)) {
			return true;
		}
	}
	return false;
}

void TurnBasedCombatManager::EndTurn()
{
	if (TalkRuns()) return;

	if (!currentTurnBasedActor ||
	    currentTurnBasedActor->InAttack() || currentTurnBasedActor->BlowIsPending() || FlameBurns(currentTurnBasedActor) ||
	    VolleyRuns(currentTurnBasedActor)) {
		return;
	}
	FinishTurn();
}

void TurnBasedCombatManager::FinishTurn()
{
	RestoreOpportunist();

	// currentTurnBasedActorOld is a raw Actor* held across frames while the opportunist
	// acts. RemoveActor clears it when the actor is deleted. Only restore if it is still alive.
	if (TBXEnabled()) {
		InitiativeSlot* tbxSlot = nullptr;
		if (currentTurnBasedList >= 0 && currentTurnBasedList < MAX_ATTACK_LISTS) {
			for (auto& s : initiatives[currentTurnBasedList]) {
				if (s.actor == currentTurnBasedActor) tbxSlot = &s;
			}
		}
		TBXLog(fmt::format("{} {} {} queue={}", currentTurnBasedActorOld ? "OPP-END" : "TURN-END", TBXActor(currentTurnBasedActor), TBXSlot(tbxSlot), currentTurnBasedActor && currentTurnBasedActor->GetNextAction() ? 1 : 0));
	}
	if (currentTurnBasedActorOld && !(currentTurnBasedActorOld->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP))) {
		if (currentTurnBasedActor && currentTurnBasedActor->IsPC()) {
			core->GetGame()->SelectActor(currentTurnBasedActor, false, SELECT_REPLACE);
		}

		currentTurnBasedActor = currentTurnBasedActorOld;
		currentTurnBasedList = currentTurnBasedListOld;
		currentTurnBasedSlot = currentTurnBasedSlotOld;
		currentTurnBasedActorOld = nullptr;
		currentTurnBasedListOld = 0;
		currentTurnBasedSlotOld = 0;
		currentTurnBasedSaved = false;
		currentTurnBasedActor->lastInit = core->GetGame()->GetGameTimeReal();

		if (currentTurnBasedActor->IsPC()) {
			core->GetGame()->SelectActor(currentTurnBasedActor, true, SELECT_REPLACE);
			// The selected characters can have one order together, for example to an exit (B159)
			for (ieDword id : selectedOld) {
				Actor* selectee = core->GetGame()->GetActorByGlobalID(id);
				if (selectee && !IsDead(selectee)) {
					core->GetGame()->SelectActor(selectee, true, SELECT_NORMAL);
				}
			}
			selectedOld.clear();
		}

		return;
	}

	Actor* actor = currentTurnBasedActor;
	if (actor && !IsDead(actor)) {
		actor->EndCharmedTurn();
	}

	// A target mode (spell, item, Guard, Thieving, Attack, Talk) belongs to the turn that ends.
	// The next character must not use it (B135, B173).
	GameControl* gc = core->GetGameControl();
	if (gc) {
		gc->ResetTargetMode();
	}

	if (currentTurnBasedSaved) {
		// The opportunity attack killed the saved actor (B59). Continue with the slot after
		// the saved slot, not after the slot of the opportunist. Do not delay the opportunist.
		// The saved slot holds the next actor when the dead actor is already erased.
		const Actor* dead = currentTurnBasedActorOld;
		currentTurnBasedList = currentTurnBasedListOld;
		currentTurnBasedSlot = currentTurnBasedSlotOld;
		currentTurnBasedActorOld = nullptr;
		currentTurnBasedListOld = 0;
		currentTurnBasedSlotOld = 0;
		currentTurnBasedSaved = false;
		const auto& slots = initiatives[currentTurnBasedList];
		if (dead && static_cast<size_t>(currentTurnBasedSlot) < slots.size() && slots[currentTurnBasedSlot].actor == dead) {
			currentTurnBasedSlot++;
		}
	} else if (actor && actor->InInitiativeList()) {
		size_t listSize = initiatives[currentTurnBasedList].size();
		currentTurnBasedSlot = 0;
		for (size_t idx = 0; idx < listSize; idx++) {
			if (initiatives[currentTurnBasedList][idx].actor == currentTurnBasedActor) {
				currentTurnBasedSlot = idx;
				break;
			}
		}

		if (currentTurnBasedSlot < static_cast<int>(listSize) && initiatives[currentTurnBasedList][currentTurnBasedSlot].actor == actor) {
			AddNextPhase(currentTurnBasedList, initiatives[currentTurnBasedList][currentTurnBasedSlot]);
		}

		// The turn ends also when the actor did not use its main action. There is no delay (B54).
		currentTurnBasedSlot++;
	}

	if (TimeStopRuns() && !timeStop.started) {
		StartTimeStop();
		return;
	}
	NextTurn();
}

void TurnBasedCombatManager::NextTurn()
{
	const Game* game = core->GetGame();
	// A later phase that the rules do not permit is skipped (docs/RULES.md, B63)
	for (;;) {
		if (currentTurnBasedSlot >= static_cast<int>(initiatives[currentTurnBasedList].size())) {
			currentTurnBasedSlot = 0;

			while (currentTurnBasedList < MAX_ATTACK_LISTS) {
				currentTurnBasedList++;

				if (!timeTurnBasedNeed) {
					timeTurnBasedNeed = timeTurnBased;
				}

				timeTurnBasedNeed += (core->Time.defaultTicksPerSec * core->Time.round_sec) / 10;
				if (currentTurnBasedList == MAX_ATTACK_LISTS) {
					timeTurnBasedNeed += (core->Time.defaultTicksPerSec * core->Time.round_sec) % 10;
				}

				for (size_t idx = 0; idx < initiatives[0].size(); idx++) {
					Actor* act = initiatives[0][idx].actor;
					if (TimeStopRuns() && game->TimeStoppedFor(act)) continue;
					// AuraCooldown
					if (act->AuraCooldown) {
						act->AuraCooldown -= (core->Time.defaultTicksPerSec * core->Time.round_sec) / 10;
						if (currentTurnBasedList == MAX_ATTACK_LISTS) {
							act->AuraCooldown -= (core->Time.defaultTicksPerSec * core->Time.round_sec) % 10;
						}
						if ((int) act->AuraCooldown < 0) {
							act->AuraCooldown = 0;
						}
					}
					// CurrentActionState
					// A spell with the status "Casting" counts down only at the end of the round,
					// so it takes effect after all other turns of the round.
					if (act->CurrentActionState && act->CastingSpell) {
						if (currentTurnBasedList == MAX_ATTACK_LISTS) {
							initiatives[0][idx].CurrentActionStateDescrease += core->Time.defaultTicksPerSec * core->Time.round_sec;
						}
					} else if (act->CurrentActionState) {
						initiatives[0][idx].CurrentActionStateDescrease += (core->Time.defaultTicksPerSec * core->Time.round_sec) / 10;
						if (currentTurnBasedList == MAX_ATTACK_LISTS) {
							initiatives[0][idx].CurrentActionStateDescrease += (core->Time.defaultTicksPerSec * core->Time.round_sec) % 10;
						}
					}
					// The spell of an item that waits for a different spell also counts down (B418)
					if (act->waitingItemSpell) {
						act->waitingItemSpell->timeLeft -= (core->Time.defaultTicksPerSec * core->Time.round_sec) / 10;
						if (currentTurnBasedList == MAX_ATTACK_LISTS) {
							act->waitingItemSpell->timeLeft -= (core->Time.defaultTicksPerSec * core->Time.round_sec) % 10;
						}
					}
					// IdleTicks
					act->IdleTicks += (core->Time.defaultTicksPerSec * core->Time.round_sec) / 10;
					if (currentTurnBasedList == MAX_ATTACK_LISTS) {
						act->IdleTicks += (core->Time.defaultTicksPerSec * core->Time.round_sec) % 10;
					}
				}

				// currentTurnBasedList was just incremented and can be MAX_ATTACK_LISTS here;
				// initiatives only has MAX_ATTACK_LISTS elements, so reading it unguarded is OOB.
				if (currentTurnBasedList < MAX_ATTACK_LISTS && initiatives[currentTurnBasedList].size()) {
					// Copy havefreeaction from previous phase for each actor
					for (auto& slot : initiatives[currentTurnBasedList]) {
						for (const auto& prevSlot : initiatives[currentTurnBasedList - 1]) {
							if (prevSlot.actor == slot.actor) {
								slot.havefreeaction = prevSlot.havefreeaction;
								break;
							}
						}
					}
					break;
				}
			}

			if (currentTurnBasedList == MAX_ATTACK_LISTS) {
				currentTurnBasedList = 0;
				currentTurnBasedSlot = 0;
				currentTurnBasedActor = nullptr;

				TBXLog("ENV-PHASE");
				if (LogsRounds()) {
					String rollLog = Translate(1062);
					displaymsg->DisplayString(std::move(rollLog), GUIColors::GOLD, 0);
				}
				return;
			}
		}
		InitiativeSlot& next = initiatives[currentTurnBasedList][currentTurnBasedSlot];
		// Only the caster has turns in a Time Stop (B244)
		if (timeStop.started && next.actor->GetGlobalID() != timeStop.casterID) {
			currentTurnBasedSlot++;
			continue;
		}
		// A dead party member keeps its slot but gets no turn (B59)
		if (currentTurnBasedList == 0 && KeepsDeadSlot(next.actor)) {
			currentTurnBasedSlot++;
			continue;
		}
		// A creature that joined in this round gets its first turn in the next round (F218), also a summoned
		// creature (B108) and a character that left the party and came back (B167).
		if (currentTurnBasedList == 0 && joinedInRound.count(next.actor->GetGlobalID())) {
			currentTurnBasedSlot++;
			continue;
		}
		if (ExtraPhaseAllowed(currentTurnBasedList, next)) {
			break;
		}
		initiatives[currentTurnBasedList].erase(initiatives[currentTurnBasedList].begin() + currentTurnBasedSlot);
	}

	if (currentTurnBasedActor && currentTurnBasedActor->IsPC()) {
		core->GetGame()->SelectActor(currentTurnBasedActor, false, SELECT_REPLACE);
	}

	InitTurnBasedSlot();

	if (currentTurnBasedActor && currentTurnBasedActor->IsPC()) {
		core->GetGame()->SelectActor(currentTurnBasedActor, true, SELECT_REPLACE);
	}
}

// =============================================================================
// Time Stop (docs/RULES.md, B244)
// =============================================================================

uint64_t TurnBasedCombatManager::TurnKey(const Actor* actor) const
{
	return (static_cast<uint64_t>(timeStop.turn & 15) << 56) | (static_cast<uint64_t>(roundTurnBased) << 40) |
		(static_cast<uint64_t>(currentTurnBasedList) << 32) | actor->GetGlobalID();
}

bool TurnBasedCombatManager::NoteTimeStop(Actor* caster, uint32_t length)
{
	if (!caster || !roundTurnBased || initiatives[0].empty()) {
		return false;
	}
	caster->MoveToInitiativeList();
	if (!caster->InInitiativeList()) {
		return false;
	}
	timeStop.casterID = caster->GetGlobalID();
	timeStop.turnsLeft = TIME_STOP_TURNS;
	timeStop.length = length;
	return true;
}

void TurnBasedCombatManager::StartTimeStop()
{
	timeStop.started = true;
	timeStop.environment = !currentTurnBasedActor && !turnActorGone;
	timeStop.list = timeStop.environment ? 0 : currentTurnBasedList;
	timeStop.timeLeft = timeTurnBasedNeed > timeTurnBased ? timeTurnBasedNeed - timeTurnBased : 0;
	if (!timeStop.environment) {
		const auto& slots = initiatives[currentTurnBasedList];
		for (size_t idx = currentTurnBasedSlot; idx < slots.size(); idx++) {
			timeStop.waiting.push_back(slots[idx].actor->GetGlobalID());
		}
	}
	for (int list = 1; list < MAX_ATTACK_LISTS; list++) {
		for (const InitiativeSlot& slot : initiatives[list]) {
			timeStop.laterSlots.push_back({ slot.actor->GetGlobalID(), list, slot });
		}
	}
	for (const InitiativeSlot& slot : initiatives[0]) {
		if (slot.actor->GetGlobalID() != timeStop.casterID) continue;
		timeStop.casterSlot = { timeStop.casterID, 0, slot };
		timeStop.casterAttacks = slot.actor->attackcount;
		timeStop.casterCooldown = slot.actor->AuraCooldown;
	}
	NextTimeStopTurn();
}

void TurnBasedCombatManager::NextTimeStopTurn()
{
	Game* game = core->GetGame();
	Actor* caster = game->GetActorByGlobalID(timeStop.casterID);
	auto slot = std::find_if(initiatives[0].begin(), initiatives[0].end(), [caster](const InitiativeSlot& other) {
		return other.actor == caster;
	});
	if (!timeStop.turnsLeft || !caster || IsDead(caster) || slot == initiatives[0].end()) {
		EndTimeStop();
		return;
	}

	timeStop.turnsLeft--;
	timeStop.turn++;
	timeTurnBasedNeed = 0;
	for (int list = 1; list < MAX_ATTACK_LISTS; list++) {
		initiatives[list].clear();
	}
	currentTurnBasedList = 0;
	currentTurnBasedSlot = static_cast<int>(slot - initiatives[0].begin());
	caster->InitRound(timeTurnBased);
	caster->AuraCooldown = 0;
	ResetSlot(*slot);
	InitTurnBasedSlot();

	int turn = TIME_STOP_TURNS - timeStop.turnsLeft;
	String turnLog = Translate(1063, turn, int(TIME_STOP_TURNS));
	displaymsg->DisplayString(std::move(turnLog), GUIColors::GOLD, 0);

	game->SelectActor(nullptr, false, SELECT_REPLACE);
	if (caster->IsInExtendedParty() || caster->ObeysPlayer()) {
		game->SelectActor(caster, true, SELECT_REPLACE);
	}
}

void TurnBasedCombatManager::EndTimeStop()
{
	const TimeStopState held = std::move(timeStop);
	timeStop = TimeStopState();
	Game* game = core->GetGame();
	game->TimeStop(nullptr, 0);

	for (int list = 1; list < MAX_ATTACK_LISTS; list++) {
		initiatives[list].clear();
	}
	for (const HeldSlot& later : held.laterSlots) {
		Actor* actor = game->GetActorByGlobalID(later.actorID);
		if (!actor || IsDead(actor)) continue;
		initiatives[later.list].push_back(later.slot);
		initiatives[later.list].back().actor = actor;
	}
	for (InitiativeSlot& slot : initiatives[0]) {
		if (slot.actor->GetGlobalID() != held.casterSlot.actorID) continue;
		InitiativeSlot current = slot;
		slot = held.casterSlot.slot;
		slot.actor = current.actor;
		slot.image = current.image;
		slot.CurrentActionStateDescrease = current.CurrentActionStateDescrease;
		slot.actor->attackcount = held.casterAttacks;
		slot.actor->AuraCooldown = held.casterCooldown;
	}

	currentTurnBasedActor = nullptr;
	currentTurnBasedList = held.list;
	currentTurnBasedSlot = 0;
	// The phase does not end before a spell that the Time Stop held reaches its target
	uint32_t timeLeft = held.environment ? std::max<uint32_t>(held.timeLeft, 1) : held.timeLeft;
	timeTurnBasedNeed = timeLeft ? timeTurnBased + timeLeft : 0;

	displaymsg->DisplayString(Translate(1064), GUIColors::GOLD, 0);
	game->SelectActor(nullptr, false, SELECT_REPLACE);
	if (held.environment) {
		return;
	}

	const auto& slots = initiatives[currentTurnBasedList];
	auto next = std::find_if(slots.begin(), slots.end(), [&held](const InitiativeSlot& slot) {
		return std::find(held.waiting.begin(), held.waiting.end(), slot.actor->GetGlobalID()) != held.waiting.end();
	});
	currentTurnBasedSlot = static_cast<int>(next - slots.begin());
	NextTurn();
}

void TurnBasedCombatManager::HoldStopped(uint32_t ticks)
{
	const Game* game = core->GetGame();
	for (size_t i = 0; i < game->GetLoadedMapCount(); i++) {
		const Map* area = game->GetMap(static_cast<unsigned int>(i));
		if (!area) continue;
		for (Actor* actor : area->GetAllActors()) {
			if (game->TimeStoppedFor(actor)) {
				actor->HoldTime(ticks);
			}
		}
		proIterator iter;
		size_t count = area->GetProjectileCount(iter);
		while (count--) {
			Projectile* pro = area->GetNextProjectile(iter++);
			if (pro) pro->HoldTime(ticks);
		}
	}
}

bool TurnBasedCombatManager::HasParty(const Map* area)
{
	Game* game = core->GetGame();
	if (!area || !game) {
		return false;
	}
	const auto& pcs = game->GetPCs();
	return std::any_of(pcs.begin(), pcs.end(), [area](const Actor* pc) {
		return pc->GetCurrentArea() == area && !IsDead(pc);
	});
}

bool TurnBasedCombatManager::IsFightArea(const Map* area) const
{
	const Game* game = core->GetGame();
	// The rolls stay when turn-based mode goes off and on in a fight (B522)
	bool fight = roundTurnBased || !initiativeRolls.empty();
	return area && game && (area == game->GetCurrentArea() || (fight && HasParty(area)));
}

bool TurnBasedCombatManager::HasFoe(const Map* area) const
{
	return area && std::any_of(initiatives[0].begin(), initiatives[0].end(), [area](const InitiativeSlot& slot) {
		       const Actor* actor = slot.actor;
		       return actor && actor->GetCurrentArea() == area && !IsDead(actor) && actor->Modified[IE_EA] >= EA_EVILCUTOFF;
	       });
}

bool TurnBasedCombatManager::WalksOutsideFight(const Actor* actor) const
{
	return actor->InParty && !actor->InInitiativeList() && !HasFoe(actor->GetCurrentArea());
}

const Actor* TurnBasedCombatManager::ActorInOtherArea() const
{
	const Actor* actor = currentTurnBasedActor;
	const Game* game = core->GetGame();
	if (!game || !actor || !IsTurnBased() || actor->IsInExtendedParty() || IsHidden(actor)) {
		return nullptr;
	}
	const Map* area = actor->GetCurrentArea();
	return area != game->GetCurrentArea() && IsFightArea(area) && area->IsVisible(actor->Pos) ? actor : nullptr;
}

void TurnBasedCombatManager::AddVisibleEnemies() const
{
	Game* game = core->GetGame();
	const GameControl* gc = core->GetGameControl();
	if (!game || !core->IsTurnBasedEnabled() || (gc && gc->InDialog())) {
		return;
	}

	std::set<const Map*> areas { game->GetCurrentArea() };
	for (const Actor* pc : game->GetPCs()) {
		Map* area = pc->GetCurrentArea();
		// The game updates the fog only in the area in view
		if (IsFightArea(area) && areas.insert(area).second) {
			area->UpdateFog();
		}
	}
	auto addEnemies = [this, &areas](int flags) {
		for (const Map* area : areas) {
			if (area) AddVisibleEnemies(area, flags);
		}
	};
	addEnemies(GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED);

	auto inView = [this](const InitiativeSlot& slot) { return EnemyInView(slot.actor); };
	bool fight = roundTurnBased > 0 || std::any_of(initiatives[0].begin(), initiatives[0].end(), inView);
	if (fight) {
		addEnemies(GA_NO_DEAD | GA_NO_UNSCHEDULED);
	}
}

void TurnBasedCombatManager::AddVisibleEnemies(const Map* area, int flags) const
{
	for (Actor* actor : area->GetAllActors()) {
		if (actor->InInitiativeList() || actor->Modified[IE_EA] < EA_EVILCUTOFF || IsDead(actor)) {
			continue;
		}
		if (!actor->ValidTarget(flags) || !area->IsVisible(actor->Pos)) {
			continue;
		}
		actor->MoveToInitiativeList();
	}
}

bool TurnBasedCombatManager::FightStarts() const
{
	const Game* game = core->GetGame();
	const Map* area = game ? game->GetCurrentArea() : nullptr;
	if (!area || !core->IsTurnBasedEnabled()) {
		return false;
	}
	const auto& actors = area->GetAllActors();
	return std::any_of(actors.begin(), actors.end(), [this](const Actor* actor) {
		return actor->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED) && EnemyInView(actor);
	});
}

bool TurnBasedCombatManager::IsHidden(const Actor* actor)
{
	return actor && !actor->InParty && actor->Modified[IE_EA] > EA_GOODCUTOFF && actor->IsInvisibleTo(nullptr, 1);
}

// A spell or an item stops the creature for a limited time (docs/RULES.md, B142 and B419).
// When the last effect ends, the state stays until the next refresh.
static bool StoppedForTime(const Actor* actor)
{
	constexpr ieDword stopStates = STATE_HELPLESS | STATE_STUNNED | STATE_SLEEP;
	bool stopped = actor->Modified[IE_HELD] || (actor->Modified[IE_STATE_ID] & stopStates);
	if (!stopped || actor->GetBase(IE_HELD) || (actor->GetBase(IE_STATE_ID) & stopStates)) {
		return false;
	}
	static EffectRef stopEffects[] = {
		{ "State:Hold", -1 }, { "State:Hold2", -1 }, { "State:HoldNoIcon", -1 }, { "State:Helpless", -1 }, { "State:Stun", -1 }
	};
	return std::none_of(std::begin(stopEffects), std::end(stopEffects), [actor](EffectRef& ref) {
		const Effect* fx = actor->fxqueue.HasEffect(ref);
		return fx && (fx->TimingMode == FX_DURATION_INSTANT_PERMANENT || fx->TimingMode == FX_DURATION_INSTANT_WHILE_EQUIPPED || fx->TimingMode == FX_DURATION_PERMANENT_UNSAVED || fx->TimingMode == FX_DURATION_INSTANT_PERMANENT_AFTER_BONUSES);
	});
}

bool TurnBasedCombatManager::EnemyInView(const Actor* actor) const
{
	// A petrified enemy is not in the fight (docs/RULES.md, B364)
	if (!actor || IsDead(actor) || actor->Modified[IE_EA] < EA_EVILCUTOFF || (actor->GetBase(IE_STATE_ID) & STATE_PETRIFIED)) {
		return false;
	}
	const Map* area = actor->GetCurrentArea();
	if (!HasParty(area) || !area->IsVisible(actor->Pos)) {
		return false;
	}
	// No fight starts while no enemy can see or detect the party (ticket B267)
	if (!roundTurnBased && !Tactics::Detects(actor)) {
		return false;
	}
	// The attack of an invisible enemy starts a fight. In a fight, it must search for the party or
	// attack it (docs/RULES.md, B119). An enemy in a Resilient Sphere is also invisible, but it stays in
	// the fight (B419).
	if (roundTurnBased && IsHidden(actor) && !StoppedForTime(actor)) {
		return false;
	}
	// an unconscious enemy does not keep the fight going (docs/RULES.md, B25),
	// but an attack of a party member on it does (B64)
	return !IsIdleUnconscious(actor);
}

// A creature that walks, or that waits before it walks on.
static bool EnvironmentWalking(const Actor* actor)
{
	return actor->InMove() || actor->GetRandomBackoff();
}

static bool OutsideTurnOrder(Actor* actor)
{
	return !actor->InInitiativeList() && !(actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP));
}

void TurnBasedCombatManager::UpdateEnvironmentPhase()
{
	const Game* game = core->GetGame();
	const Map* area = game ? game->GetCurrentArea() : nullptr;
	if (!area || !InEnvironmentPhase()) {
		envWalkers.clear();
		envWalkDone.clear();
		return;
	}

	for (Actor* actor : area->GetAllActors()) {
		if (!OutsideTurnOrder(actor)) {
			continue;
		}
		ieDword id = actor->GetGlobalID();
		if (EnvironmentWalking(actor)) {
			envWalkers.insert(id);
		} else if (envWalkers.count(id)) {
			envWalkDone.insert(id);
		}
	}
}

bool TurnBasedCombatManager::EnvironmentWalks() const
{
	const Game* game = core->GetGame();
	const Map* area = game ? game->GetCurrentArea() : nullptr;
	if (!area || !InEnvironmentPhase()) {
		return false;
	}

	for (Actor* actor : area->GetAllActors()) {
		if (OutsideTurnOrder(actor) && !game->TimeStoppedFor(actor) && !EnvironmentWalkDone(actor) && EnvironmentWalking(actor) && area->IsVisible(actor->Pos)) {
			return true;
		}
	}
	return false;
}

bool TurnBasedCombatManager::ModalFlies() const
{
	for (const InitiativeSlot& slot : initiatives[0]) {
		const Actor* actor = slot.actor;
		const Map* area = actor && actor->WorksEachRound() ? actor->GetCurrentArea() : nullptr;
		if (!area) continue;

		proIterator iter;
		size_t count = area->GetProjectileCount(iter);
		while (count--) {
			const Projectile* pro = area->GetNextProjectile(iter++);
			if (pro && pro->FliesFrom(actor->GetGlobalID())) {
				return true;
			}
		}
	}
	return false;
}

bool TurnBasedCombatManager::SpellTravels() const
{
	const Game* game = core->GetGame();
	const Map* area = game ? game->GetCurrentArea() : nullptr;
	if (!area) {
		return false;
	}

	proIterator iter;
	size_t count = area->GetProjectileCount(iter);
	while (count--) {
		const Projectile* pro = area->GetNextProjectile(iter++);
		if (!pro || !pro->IsTravelling() || !pro->FliesFrom(pro->GetCaster())) continue;
		const Actor* caster = game->GetActorByGlobalID(pro->GetCaster());
		if (caster && caster->InInitiativeList()) {
			return true;
		}
	}
	return false;
}

bool TurnBasedCombatManager::EnvironmentWalkDone(const Actor* actor) const
{
	return envWalkDone.count(actor->GetGlobalID()) > 0;
}

std::vector<ResRef> TurnBasedCombatManager::PartyAreas() const
{
	std::vector<ResRef> areas;
	for (const Actor* pc : core->GetGame()->GetPCs()) {
		if (!IsDead(pc)) areas.push_back(pc->AreaName);
	}
	return areas;
}

bool TurnBasedCombatManager::PartyLeft(const std::vector<ResRef>& areas) const
{
	const std::vector<ResRef> now = PartyAreas();
	return std::none_of(now.begin(), now.end(), [&areas](const ResRef& area) {
		return std::find(areas.begin(), areas.end(), area) != areas.end();
	});
}

void TurnBasedCombatManager::EndFightOfOtherArea()
{
	// After a cutscene, EndCutscene examines the areas
	if (!roundTurnBased || cutscenePlays) {
		return;
	}
	std::vector<ResRef> areas = PartyAreas();
	if (!areas.empty() && !fightAreas.empty() && PartyLeft(fightAreas)) {
		resetTurnBased();
	} else {
		fightAreas = std::move(areas);
	}
}

void TurnBasedCombatManager::StartCutscene(const Scriptable* runner)
{
	if (cutscenePlays || !roundTurnBased) {
		return;
	}
	cutscenePlays = true;
	cutsceneAreas = PartyAreas();
	cutsceneWaiters.clear();
	for (const InitiativeSlot& slot : initiatives[0]) {
		Actor* actor = slot.actor;
		if (!actor || actor == runner) continue;
		const Holder<Action> current = actor->GetCurrentAction();
		const Holder<Action> next = actor->GetNextAction();
		if (!current) {
			// Real time does not permit the state of an old action
			actor->ReleaseCurrentAction();
		}
		// The script of a different creature can give an order for the cutscene before it starts
		if ((current && current->flags & ACF_OVERRIDE) || (next && next->flags & ACF_OVERRIDE)) continue;
		if (current || next) {
			actor->ClearPath(true);
			cutsceneWaiters.insert(actor->GetGlobalID());
		}
	}
}

void TurnBasedCombatManager::EndCutscene()
{
	cutscenePlays = false;
	cutsceneWaiters.clear();
	Game* game = core->GetGame();
	if (PartyLeft(cutsceneAreas)) {
		resetTurnBased();
		return;
	}

	for (const InitiativeSlot& slot : initiatives[0]) {
		// The fight clock does not count down the item and spell delay of real time
		if (slot.actor) slot.actor->AuraCooldown = 0;
	}
	if (currentTurnBasedActor && !IsDead(currentTurnBasedActor)) {
		currentTurnBasedActor->lastInit = game->GetGameTimeReal();
		if (currentTurnBasedActor->ObeysPlayer()) {
			game->SelectActor(currentTurnBasedActor, true, SELECT_REPLACE);
		}
	}
}

void TurnBasedCombatManager::UpdateTurnBased()
{
	Game* game = core->GetGame();

	bool cutscene = core->InCutSceneMode(false);
	if (cutscenePlays) {
		// The clock of the fight follows the game time: the effects and the scripts continue
		uint32_t realNow = game->GetGameTimeReal();
		timeTurnBased += realNow - lastRealTime;
		lastRealTime = realNow;
		if (!cutscene) EndCutscene();
	}
	// No round starts in a cutscene
	if (cutscene && (cutscenePlays || !roundTurnBased)) {
		return;
	}

	EndFightOfOtherArea();

	// A dialog that does not freeze the scripts must not move the fight on. The clock and the idle
	// limit of the turn start again after the dialog.
	if (TalkRuns()) {
		lastRealTime = game->GetGameTimeReal();
		if (currentTurnBasedActor) currentTurnBasedActor->lastInit = lastRealTime;
		return;
	}

	FollowTurnBasedOption();
	// Turn-based mode goes off when the action is complete (docs/RULES.md, B44).
	if (stopPending && !ActionPlays()) {
		ToggleTurnBased();
	}

	UpdateEnvironmentPhase();
	UpdateKeptRolls();

	if (!cutscene) Tactics::RollDetection();

	// An enemy that the party can see starts the combat. Do not wait until it attacks.
	AddVisibleEnemies();
	Tactics::UpdateAwareness();
	if (roundTurnBased > 0) {
		for (const auto& slot : initiatives[0]) {
			if (slot.actor && !(slot.actor->GetStat(IE_STATE_ID) & STATE_SLEEP)) awakeInFight.insert(slot.actor->GetGlobalID());
		}
	}

	if (initiatives[0].size()) {
		if (pause_before_fight) {
			pause_before_fight--;
		}

		// Advance timeTurnBased by the ticks that actually elapsed, not one per frame.
		// timeTurnBasedNeed is in GameTime ticks (round_sec * defaultTicksPerSec),
		// and GetGameTime() hands timeTurnBased to every tick-scheduled effect
		// (poison damage, detect evil pulses, screen shake), so a per-frame increment
		// both compressed every round and ran those effects off the frame rate.
		// The clock moves only until it reaches the deadline. While a turn waits for
		// input, there is no deadline and the clock stops: timed effects do not expire.
		uint32_t realNow = game->GetGameTimeReal();
		if (realNow != lastRealTime) {
			if (timeTurnBased < timeTurnBasedNeed) {
				// The environment phase does not end while a spell travels (B219)
				uint32_t end = InEnvironmentPhase() && SpellTravels() ? timeTurnBasedNeed - 1 : timeTurnBasedNeed;
				uint32_t before = timeTurnBased;
				timeTurnBased = std::min(timeTurnBased + (realNow - lastRealTime), end);
				if (TimeStopRuns()) HoldStopped(timeTurnBased - before);
			}
			lastRealTime = realNow;
		}

		// Experiment log: hostile actors that are not in the turn order but move or act.
		if (TBXEnabled() && roundTurnBased > 0 && realNow % 15 == 0) {
			const Map* tbxArea = game->GetCurrentArea();
			if (tbxArea) {
				for (Actor* other : tbxArea->GetAllActors()) {
					if (other->InInitiativeList() || other->Modified[IE_EA] < EA_EVILCUTOFF) continue;
					if (other->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP)) continue;
					if (!other->InMove() && !other->GetCurrentAction()) continue;
					TBXLog(fmt::format("UNSEEN {} inmove={} visible={} onturn={}", TBXActor(other), other->InMove() ? 1 : 0, tbxArea->IsVisible(other->Pos) ? 1 : 0, currentTurnBasedActor ? currentTurnBasedActor->GetScriptName().c_str() : "-"));
				}
			}
		}

		// The round is over once the clock reaches the deadline. Compare with >=, not ==:
		// the clock now moves by more than one tick per frame, so it would step over
		// an exact match and the deadline would never be released.
		if (timeTurnBased >= timeTurnBasedNeed) {
			timeTurnBasedNeed = 0;
		}

		if (currentTurnBasedActor && charmedInTurn == currentTurnBasedActor->GetGlobalID()) {
			charmedInTurn = 0;
			if (HasMainAction() && !IsDead(currentTurnBasedActor)) {
				currentTurnBasedActor->StartCharmedTurn();
			}
		}

		UpdateSurrenders();
		UpdateLeavers();
		UpdateVolley();

		// remove dead actors
		if (currentTurnBasedActor && (currentTurnBasedActor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP))) {
			EndTurn();
		}
		if (turnActorGone) {
			// A Time Stop that runs continues without a caster: NextTimeStopTurn ends it
			if (!timeStop.started) FinishTurn();
			turnActorGone = false;
		}

		UpdateDeadSlots();

		// Validate currentTurnBasedSlot after removing dead actors
		if (currentTurnBasedList < MAX_ATTACK_LISTS && currentTurnBasedSlot >= static_cast<int>(initiatives[currentTurnBasedList].size())) {
			currentTurnBasedSlot = initiatives[currentTurnBasedList].size() > 0 ? initiatives[currentTurnBasedList].size() - 1 : 0;
		}

		if (!(game->GetGameTimeReal() % 16)) {
			for (size_t idx = 0; idx < initiatives[0].size(); idx++) {
				Actor* actor = initiatives[0][idx].actor;
				if (!actor || game->TimeStoppedFor(actor)) continue;
				if (actor->GetStance() == IE_ANI_DIE ||
				    actor->GetStance() == IE_ANI_TWITCH ||
				    actor->GetStance() == IE_ANI_SLEEP ||
				    actor->GetStance() == IE_ANI_CAST) {
					actor->RemoveFromAdditionInitiativeLists();
					continue;
				}

				if (actor->Immobile() ||
				    (actor->Modified[IE_STATE_ID] & (STATE_CANTMOVE | STATE_PANIC)) ||
				    (actor->GetBase(IE_STATE_ID) & (STATE_CANTMOVE | STATE_PANIC))) {
					actor->RemoveFromAdditionInitiativeLists();
					continue;
				}
			}
		}

		// Re-find the current actor after the dead-slot erase above. If it is no longer in
		// this list, falling back to slot 0 would silently hand its action points to
		// whichever actor happens to be first, so say so and drop the current actor
		// instead of pointing the turn at the wrong slot.
		currentTurnBasedSlot = 0;
		bool foundCurrentActor = false;
		for (size_t idx = 0; idx < initiatives[currentTurnBasedList].size(); idx++) {
			if (initiatives[currentTurnBasedList][idx].actor == currentTurnBasedActor) {
				currentTurnBasedSlot = idx;
				foundCurrentActor = true;
				break;
			}
		}
		if (!foundCurrentActor && currentTurnBasedActor) {
			Log(WARNING, "TurnBasedCombatManager", "current actor is not in initiative list {} at slot {}; dropping it",
			    currentTurnBasedList, currentTurnBasedSlot);
			currentTurnBasedActor = nullptr;
		}

		if (TimeStopRuns()) {
			// A cutscene deletes the owner
			game->SetTimestopOwner(game->GetActorByGlobalID(timeStop.casterID));
			bool interrupts = currentTurnBasedActor && !FreeAttackRuns() && game->TimeStoppedFor(currentTurnBasedActor);
			if (!timeStop.started && (interrupts || !currentTurnBasedActor)) {
				InitiativeSlot* slot = interrupts ? GetCurrentTurnBasedSlot() : nullptr;
				if (slot) {
					// This turn continues after the Time Stop
					slot->movesKept = slot->movesleft;
					slot->freeActionKept = !slot->havefreeaction;
				}
				StartTimeStop();
				return;
			}
		}

		// opportunity attacks
		if (opportunity) {
			// target is dead?
			if (!game->GetActorByGlobalID(opportunity) ||
			    (game->GetActorByGlobalID(opportunity)->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP))) {
				opportunists.clear();
				opportunity = 0;
				lasOpportunityPos.Invalidate();
			} else if (!currentTurnBasedActorOld) { // no current opportunist
				Actor* opportunist = nullptr;
				while (opportunists.size()) {
					opportunist = game->GetActorByGlobalID(opportunists.back());
					opportunists.pop_back();
					if (!opportunist || opportunist->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP)) {
						continue;
					}
					int opportunistList = -1;
					int opportunistSlot = -1;
					for (size_t list = 0; list < MAX_ATTACK_LISTS; list++) {
						for (size_t idx = 0; idx < initiatives[list].size(); idx++) {
							if (initiatives[list][idx].actor == opportunist) {
								opportunistList = list;
								opportunistSlot = idx;
								break;
							}
						}
						if (opportunistSlot != -1) {
							break;
						}
					}
					if (opportunistSlot != -1) {
						if (currentTurnBasedActor->IsPC()) {
							selectedOld.clear();
							for (const Actor* selectee : game->selected) {
								selectedOld.push_back(selectee->GetGlobalID());
							}
							// A character that walks stays selected: a new order waits and replaces the walk
							// after the free attack (B156). lasOpportunityPos is set only for a walk. An order
							// must not stop a spell or a shot that waits for the free attack.
							bool walks = !lasOpportunityPos.IsInvalid();
							game->SelectActor(currentTurnBasedActor, walks, SELECT_REPLACE);
						}
						currentTurnBasedActorOld = currentTurnBasedActor;
						currentTurnBasedListOld = currentTurnBasedList;
						currentTurnBasedSlotOld = currentTurnBasedSlot;
						currentTurnBasedSaved = true;
						currentTurnBasedActor = opportunist;
						currentTurnBasedList = opportunistList;
						currentTurnBasedSlot = opportunistSlot;
						currentTurnBasedActor->lastInit = game->GetGameTimeReal();
						// The opportunity attack is free (docs/RULES.md, B33). EndTurn gives back
						// the action and the attacks of the round.
						InitiativeSlot& slot = initiatives[opportunistList][opportunistSlot];
						opportunistID = opportunist->GetGlobalID();
						opportunistHadAction = slot.haveaction;
						opportunistAttackCount = opportunist->attackcount;
						opportunistMovesLeft = slot.movesleft;
						slot.haveaction = true;
						// The free attack is an attack only (docs/RULES.md, B70)
						slot.movesleft = 0.0f;
						opportunist->attackcount = 1;
						opportunityAttacks.emplace_back(opportunistID, opportunity);
						if (currentTurnBasedActor->IsPC()) {
							game->SelectActor(currentTurnBasedActor, true, SELECT_REPLACE);
							// An order that waits must not run in the free attack. The start of the
							// own turn also removes it.
							currentTurnBasedActor->ClearPath(true);
							currentTurnBasedActor->ClearActions();
						}
						OrderOpportunityAttack(opportunist);
						break;
					}
				}
				if (currentTurnBasedActorOld) {
					return;
				} else {
					opportunity = 0;
					opportunists.clear();
					lasOpportunityPos.Invalidate();
				}
			}
		}

		// Move the party members into the initiative list, also in an area that is not in view (B522).
		// A party member in an area without an enemy of the fight does not join (docs/RULES.md, B413).
		// If it was in the fight when turn-based mode went off, it keeps its place (F218).
		for (Actor* pc : game->GetPCs()) {
			if (pc->InInitiativeList()) continue;
			bool keepsPlace = !roundTurnBased && initiativeRolls.count(pc->GetGlobalID());
			if (keepsPlace || HasFoe(pc->GetCurrentArea())) {
				pc->MoveToInitiativeList();
			}
		}

		// have enemy present?
		bool enemyPresent = false;
		bool pcPresent = false;
		for (size_t idx = 0; idx < initiatives[0].size(); idx++) {
			Actor* actor = initiatives[0][idx].actor;
			if (!actor) continue;
			Map* area = actor->GetCurrentArea();
			if (HasParty(area)) {
				if (EnemyInView(actor)) {
					enemyPresent = true;
				}
				if (actor->IsPC() == true) {
					pcPresent = true;
				}
			}
		}

		// An enemy that saw the party searches for it (docs/RULES.md, B109)
		bool searched = SearchContinues(enemyPresent);
		if (!searched && TimeStopRuns()) {
			// An enemy that the Time Stop holds does not search, but the fight continues
			searched = std::any_of(initiatives[0].begin(), initiatives[0].end(), [](const InitiativeSlot& slot) {
				return slot.actor && !IsDead(slot.actor) && slot.actor->Modified[IE_EA] >= EA_EVILCUTOFF;
			});
		}
		OrderSearch();

		if (timeTurnBased >= timeTurnBasedNeed) {
			if (TimeStopRuns() && !currentTurnBasedActor && (enemyPresent || searched) && pcPresent) {
				NextTimeStopTurn();
				return;
			}

			// first round start. Do not wait for the countdown: the actors move in real time
			// until the round starts.
			if ((enemyPresent || searched) && pcPresent && currentTurnBasedActor == nullptr) {
				pause_before_fight = 0;
				game->PartyAttack = true;
				FirstRoundStart();
			}

			// end battle if no enemy present and no enemy searches for the party
			if (!turnBasedEnable || !(enemyPresent || searched) || !pcPresent) {
				resetTurnBased();
			}
		}
	}
}

void TurnBasedCombatManager::RefreshLanePictures()
{
	for (auto& list : initiatives) {
		for (auto& slot : list) {
			if (slot.actor) {
				slot.image = slot.actor->LanePicture();
			}
		}
	}
}

void TurnBasedCombatManager::resetTurnBased()
{
	if (roundTurnBased > 0) {
		TBXLog("COMBAT-END");
		Tactics::ForgetDetection();
	}
	if (core->GetGame() && timeTurnBased) {
		core->GetGame()->RewindGameTime(timeTurnBased);
	}

	for (int i = 0; i < MAX_ATTACK_LISTS; i++) {
		initiatives[i].clear();
	}

	currentTurnBasedSlot = 0;
	currentTurnBasedSlotOld = 0;
	currentTurnBasedList = 0;
	currentTurnBasedListOld = 0;
	currentTurnBasedActor = nullptr;
	turnActorGone = false;
	currentTurnBasedActorOld = nullptr;
	equipmentPaidBy = nullptr;
	lootPaidBy = nullptr;
	groundActionPaidBy = nullptr;
	groundFreePaidBy = nullptr;
	givePaidBy = nullptr;
	castOrderID = 0;
	currentTurnBasedSaved = false;
	opportunity = 0;
	opportunists.clear();
	opportunityAttacks.clear();
	ReleaseOpportunityAttack();
	opportunistID = 0;
	unconsciousAttacked.clear();
	charmedInTurn = 0;
	summonedInRound.clear();
	leavers.clear();
	foes.clear();
	joinedInRound.clear();
	timeStop = TimeStopState();
	initiativeRolls.clear();
	criedInFight.clear();
	ReleaseSearch();
	Tactics::Reset();
	if (GameControl* control = core->GetGameControl()) control->ReleaseTurnCamera();
	searchOrdered = false;
	partySeen.clear();
	roundPartyLost = 0;
	// Must be invalidated too: Movable::DoStep only re-checks for opportunity attacks
	// when lasOpportunityPos != Pos, so a leftover value from a previous fight would
	// suppress the check for that tile forever.
	lasOpportunityPos.Invalidate();
	cutscenePlays = false;
	cutsceneAreas.clear();
	cutsceneWaiters.clear();
	fightAreas.clear();
	roundTurnBased = 0;
	timeTurnBased = 0;
	timeTurnBasedNeed = 0;
	lastRealTime = 0;
	pause_before_fight = 10;
}

bool TurnBasedCombatManager::IsDead(const Actor* actor)
{
	return actor && (actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP));
}

bool TurnBasedCombatManager::KeepsDeadSlot(const Actor* actor)
{
	return IsDead(actor) && actor->InParty > 0;
}

void TurnBasedCombatManager::UpdateDeadSlots()
{
	for (size_t list = 0; list < MAX_ATTACK_LISTS; list++) {
		for (auto it = initiatives[list].begin(); it != initiatives[list].end();) {
			if (it->actor && !IsDead(it->actor)) {
				++it;
				continue;
			}
			if (list == 0 && KeepsDeadSlot(it->actor)) {
				++it;
				continue;
			}
			ShiftSavedSlot(list, it - initiatives[list].begin());
			it = initiatives[list].erase(it);
		}
	}
}

// A slot before the saved slot is erased: the saved slot moves up by one (B59).
void TurnBasedCombatManager::ShiftSavedSlot(size_t list, ptrdiff_t idx)
{
	if (currentTurnBasedSaved && static_cast<int>(list) == currentTurnBasedListOld && idx < currentTurnBasedSlotOld) {
		currentTurnBasedSlotOld--;
	}
}

void TurnBasedCombatManager::NoteCharm(const Actor* actor)
{
	if (!currentTurnBasedActor || (actor != currentTurnBasedActor && actor != currentTurnBasedActorOld)) {
		return;
	}
	charmedInTurn = actor->GetGlobalID();
	// The turn does not end before the order starts
	currentTurnBasedActor->lastInit = core->GetGame()->GetGameTimeReal();
}

void TurnBasedCombatManager::NoteSummon(const Actor* actor)
{
	if (IsTurnBased()) {
		summonedInRound.insert(actor->GetGlobalID());
	}
}

int TurnBasedCombatManager::GetInitiative(const Actor* actor)
{
	auto found = initiativeRolls.find(actor->GetGlobalID());
	if (found == initiativeRolls.end()) {
		InitiativeRoll roll;
		roll.number = actor->RollInitiative();
		roll.order = initiativeRolls.size();
		found = initiativeRolls.emplace(actor->GetGlobalID(), roll).first;
	}
	return found->second.number + actor->GetHasteInitiativeModifier();
}

void TurnBasedCombatManager::UpdateKeptRolls()
{
	Game* game = core->GetGame();
	if (initiativeRolls.empty() || !initiatives[0].empty() || !game) {
		return;
	}
	uint32_t now = game->GetGameTimeReal();
	std::set<const Map*> areas;
	for (const Actor* pc : game->GetPCs()) {
		const Map* area = pc->GetCurrentArea();
		if (!area || !areas.insert(area).second) {
			continue;
		}
		const auto& actors = area->GetAllActors();
		if (std::any_of(actors.begin(), actors.end(), [this](const Actor* actor) { return EnemyInView(actor); })) {
			enemySeenTime = now;
			return;
		}
	}
	// An enemy of the fight can go out of view for less than one round
	bool enemyLives = std::any_of(initiativeRolls.begin(), initiativeRolls.end(), [game](const std::pair<const ieDword, InitiativeRoll>& roll) {
		const Actor* actor = game->GetActorByGlobalID(roll.first);
		return actor && !IsDead(actor) && actor->Modified[IE_EA] >= EA_EVILCUTOFF;
	});
	uint32_t roundTicks = core->Time.defaultTicksPerSec * core->Time.round_sec;
	if (!enemyLives || now - enemySeenTime >= roundTicks) {
		initiativeRolls.clear();
		criedInFight.clear();
	}
}

void TurnBasedCombatManager::Join(const InitiativeSlot& slot)
{
	if (roundTurnBased) {
		joinedInRound.insert(slot.actor->GetGlobalID());
	}
	auto& slots = initiatives[0];
	auto pos = std::find_if(slots.begin(), slots.end(), [&slot](const InitiativeSlot& other) {
		return other.initiative > slot.initiative;
	});
	int idx = static_cast<int>(pos - slots.begin());
	slots.insert(pos, slot);
	// The current slot and the saved slot keep their creatures
	if ((currentTurnBasedActor || turnActorGone) && currentTurnBasedList == 0 && idx <= currentTurnBasedSlot) {
		currentTurnBasedSlot++;
	}
	if (currentTurnBasedSaved && currentTurnBasedListOld == 0 && idx <= currentTurnBasedSlotOld) {
		currentTurnBasedSlotOld++;
	}
}

bool TurnBasedCombatManager::IsAlly(const Actor* actor) const
{
	Game* game = core->GetGame();
	// IsPC() is also true for a summoned, familiar or charmed creature of the party
	return !game->GetPCs().empty() && !actor->InParty && !IsDead(actor) && EARelation(actor, game->GetPCs()[0]) == EAR_FRIEND;
}

bool TurnBasedCombatManager::AllyJoins(const Actor* actor) const
{
	if (!IsAlly(actor)) {
		return false;
	}
	const Map* area = actor->GetCurrentArea();
	if (HasFoe(area)) {
		return true;
	}
	// A creature that is summoned in the fight joins its summoner (docs/RULES.md, B108)
	const Actor* summoner = summonedInRound.count(actor->GetGlobalID()) ? core->GetGame()->GetActorByGlobalID(actor->objects.LastSummoner) : nullptr;
	return summoner && summoner->GetCurrentArea() == area && summoner->InInitiativeList();
}

void TurnBasedCombatManager::AddAllies() const
{
	Game* game = core->GetGame();
	std::vector<const Map*> areas { game->GetCurrentArea() };
	for (const Actor* pc : game->GetPCs()) {
		const Map* area = pc->GetCurrentArea();
		if (IsFightArea(area) && std::find(areas.begin(), areas.end(), area) == areas.end()) {
			areas.push_back(area);
		}
	}
	for (const Map* area : areas) {
		if (!area) continue;
		for (Actor* actor : area->GetAllActors()) {
			// The same creatures as in Map::UpdateScripts: only a creature that runs its scripts takes part
			if (!IsDead(actor) && (actor->GetInternalFlag() & IF_ACTIVE) && actor->Schedule(game->GetGameTimeReal(), false) && AllyJoins(actor)) {
				actor->MoveToInitiativeList();
			}
		}
	}
}

void TurnBasedCombatManager::NoteLeave(const Actor* actor)
{
	if (!initiatives[0].empty()) {
		leavers.insert(actor->GetGlobalID());
	}
}

// An enemy that stops being hostile has no turn any more. A neutral creature that the party attacks
// was not hostile before: it keeps its slot.
void TurnBasedCombatManager::UpdateSurrenders()
{
	for (const InitiativeSlot& slot : initiatives[0]) {
		if (!slot.actor) continue;
		const ieDword ea = slot.actor->Modified[IE_EA];
		const ieDword id = slot.actor->GetGlobalID();
		if (ea >= EA_EVILCUTOFF) {
			foes.insert(id);
		} else if (ea > EA_GOODCUTOFF && foes.erase(id)) {
			leavers.insert(id);
		}
	}
}

// A creature that left the party has no slot (B167). It can also be in a different area, where its turn
// cannot end.
void TurnBasedCombatManager::UpdateLeavers()
{
	// A familiar that goes into the pack stays in the game, but it is in no area. It is not dead (B512).
	for (const InitiativeSlot& slot : initiatives[0]) {
		if (slot.actor && !slot.actor->InParty && !slot.actor->GetCurrentArea()) {
			leavers.insert(slot.actor->GetGlobalID());
		}
	}

	for (auto it = leavers.begin(); it != leavers.end();) {
		ieDword id = *it;
		auto slot = std::find_if(initiatives[0].begin(), initiatives[0].end(), [id](const InitiativeSlot& other) {
			return other.actor && other.actor->GetGlobalID() == id;
		});
		// The dialog can bring the character back into the party. UpdateDeadSlots removes the dead.
		if (slot == initiatives[0].end() || slot->actor->InParty || IsDead(slot->actor)) {
			it = leavers.erase(it);
			continue;
		}

		Actor* actor = slot->actor;
		slot->laterPhases = 0;

		if (opportunity == id) {
			opportunists.clear();
			opportunity = 0;
			lasOpportunityPos.Invalidate();
		}

		if (currentTurnBasedActor == actor) {
			// The animation of an attack does not end in an area without the party
			if (!IsFightArea(actor->GetCurrentArea())) {
				actor->SetStance(IE_ANI_READY);
			}
			EndTurn();
			if (currentTurnBasedActor == actor && IsFightArea(actor->GetCurrentArea())) {
				// An attack plays. Try again after it.
				++it;
				continue;
			}
		}

		RemoveActor(actor);
		it = leavers.erase(it);
	}
}

void TurnBasedCombatManager::NoteAlert(const Actor* enemy, const Point& place)
{
	partySeen[enemy->GetGlobalID()].pos = place;
}

void TurnBasedCombatManager::NoteAttack(const Actor* attacker, const Actor* target)
{
	if (!attacker || !target) {
		return;
	}
	Tactics::NoteAttackSeen(attacker, target);
	// An enemy that attacks a party member knows where it is (docs/RULES.md, B109)
	if (roundTurnBased && target->InParty && attacker->Modified[IE_EA] >= EA_EVILCUTOFF) {
		partySeen[attacker->GetGlobalID()].pos = target->Pos;
	}
	if (!attacker->InParty || target->Modified[IE_EA] < EA_EVILCUTOFF) {
		return;
	}
	if (target->GetStat(IE_STATE_ID) & STATE_SLEEP) {
		unconsciousAttacked[target->GetGlobalID()] = roundTurnBased;
	}
}

bool TurnBasedCombatManager::IsIdleUnconscious(const Actor* actor) const
{
	if (!(actor->GetStat(IE_STATE_ID) & STATE_SLEEP)) {
		return false;
	}
	// The party found the enemy asleep: it starts the fight, as a held enemy does (ticket B267)
	if (!awakeInFight.count(actor->GetGlobalID())) {
		return false;
	}
	// In a fight, an enemy that a spell keeps unconscious is not idle (docs/RULES.md, B142).
	// The knockout by fists has no source.
	static EffectRef fx_sleep_ref = { "State:Helpless", -1 };
	if (roundTurnBased && actor->fxqueue.HasEffectWithAnySource(fx_sleep_ref)) {
		return false;
	}
	// When the last effect ends, the state stays until the next refresh. The enemy wakes, it is not idle.
	bool permanent = actor->GetBase(IE_STATE_ID) & STATE_SLEEP;
	if (roundTurnBased && !permanent && !actor->fxqueue.HasEffect(fx_sleep_ref)) {
		return false;
	}
	auto it = unconsciousAttacked.find(actor->GetGlobalID());
	// At the end of the full round without an attack, no new round starts (B518)
	int round = roundTurnBased + (RoundComplete() && !TimeStopRuns() ? 1 : 0);
	return it == unconsciousAttacked.end() || round > it->second + 1;
}

void TurnBasedCombatManager::RemoveActor(Actor* actor)
{
	if (!actor) return;

	for (size_t i = 0; i < MAX_ATTACK_LISTS; i++) {
		for (auto it = initiatives[i].begin(); it != initiatives[i].end();) {
			if (it->actor == actor) {
				const int idx = static_cast<int>(it - initiatives[i].begin());
				ShiftSavedSlot(i, idx);
				if (static_cast<int>(i) == currentTurnBasedList) {
					if (currentTurnBasedActor == actor) {
						currentTurnBasedSlot = idx;
					} else if (turnActorGone && idx < currentTurnBasedSlot) {
						currentTurnBasedSlot--;
					}
				}
				it = initiatives[i].erase(it);
			} else {
				++it;
			}
		}
	}
	if (currentTurnBasedActor == actor) {
		currentTurnBasedActor = nullptr;
		turnActorGone = true;
	}
	// No creature can have the next turn, for example when the game loads
	if (initiatives[0].empty()) {
		turnActorGone = false;
	}
	// Keep the saved list and slot (B59): EndTurn continues after them.
	if (currentTurnBasedActorOld == actor) {
		currentTurnBasedActorOld = nullptr;
	}
	if (equipmentPaidBy == actor) {
		equipmentPaidBy = nullptr;
	}
	if (lootPaidBy == actor) {
		lootPaidBy = nullptr;
	}
	if (groundActionPaidBy == actor) {
		groundActionPaidBy = nullptr;
	}
	if (groundFreePaidBy == actor) {
		groundFreePaidBy = nullptr;
	}
	if (givePaidBy == actor) {
		givePaidBy = nullptr;
	}
	// opportunists holds global IDs, not pointers, so there is nothing to purge there.
}

bool TurnBasedCombatManager::HasFreeAction() const
{
	if (!IsTurnBased() || !currentTurnBasedActor) {
		return true;
	}
	const InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	return slot ? slot->havefreeaction : true;
}

bool TurnBasedCombatManager::HasMainAction() const
{
	if (!IsTurnBased() || !currentTurnBasedActor) {
		return true;
	}
	const InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	return slot ? slot->haveaction : true;
}

bool TurnBasedCombatManager::UseFreeAction()
{
	if (!IsTurnBased() || !currentTurnBasedActor) {
		return true;
	}
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	if (slot && slot->havefreeaction) {
		slot->havefreeaction = false;
		if (TBXEnabled()) TBXLog("USE free " + TBXActor(currentTurnBasedActor));
		return true;
	}
	return false;
}

bool TurnBasedCombatManager::UseMainAction()
{
	if (!IsTurnBased() || !currentTurnBasedActor) {
		return true;
	}
	InitiativeSlot* slot = GetCurrentTurnBasedSlot();
	if (slot && slot->haveaction) {
		slot->haveaction = false;
		if (TBXEnabled()) TBXLog("USE main " + TBXActor(currentTurnBasedActor));
		return true;
	}
	return false;
}

bool TurnBasedCombatManager::SpendMainAction(Actor* actor)
{
	if (!core->IsTurnBased()) return true;
	// No actor on turn (environment phase, or nobody has moved yet): charging is a
	// no-op anyway, so only reject when someone else's turn is really being spent.
	if (currentTurnBasedActor && actor != currentTurnBasedActor) return false;
	// A later phase is an attack only (docs/RULES.md, B63)
	if (currentTurnBasedActor && currentTurnBasedList != 0) return false;
	// A free attack is an attack only (docs/RULES.md, B70)
	if (currentTurnBasedActor && FreeAttackRuns()) return false;
	return UseMainAction();
}

bool TurnBasedCombatManager::SpendFreeAction(Actor* actor)
{
	if (!core->IsTurnBased()) return true;
	if (currentTurnBasedActor && actor != currentTurnBasedActor) return false;
	// A free attack is an attack only (docs/RULES.md, B70)
	if (currentTurnBasedActor && FreeAttackRuns()) return false;
	return UseFreeAction();
}

bool TurnBasedCombatManager::CanChangeEquipment(Actor* actor) const
{
	if (!core->IsTurnBased() || !actor->InInitiativeList()) return true;
	// A free attack and a later phase are an attack only (docs/RULES.md, B63, B70)
	if (actor != currentTurnBasedActor || FreeAttackRuns() || currentTurnBasedList != 0) return false;
	return rules.freeBackpack || equipmentPaidBy == actor || HasMainAction();
}

void TurnBasedCombatManager::PayEquipmentChange(Actor* actor)
{
	if (rules.freeBackpack || !core->IsTurnBased() || !actor->InInitiativeList() || equipmentPaidBy == actor) return;
	if (actor != currentTurnBasedActor) return;
	if (UseMainAction()) {
		equipmentPaidBy = actor;
	}
}

bool TurnBasedCombatManager::CanLoot(const Actor* actor, ieDword containerID) const
{
	if (!core->IsTurnBased() || !actor->InInitiativeList()) return true;
	// A free attack and a later phase are an attack only (docs/RULES.md, B63, B70)
	if (actor != currentTurnBasedActor || FreeAttackRuns() || currentTurnBasedList != 0) return false;
	return rules.freeBackpack || (lootPaidBy == actor && lootPaidFor == containerID) || HasMainAction();
}

void TurnBasedCombatManager::PayLoot(Actor* actor, ieDword containerID)
{
	if (rules.freeBackpack || !core->IsTurnBased() || !actor->InInitiativeList()) return;
	if (actor != currentTurnBasedActor || (lootPaidBy == actor && lootPaidFor == containerID)) return;
	UseMainAction();
	lootPaidBy = actor;
	lootPaidFor = containerID;
}

bool TurnBasedCombatManager::CanUseGround(const Actor* actor, bool freeAction) const
{
	if (!core->IsTurnBased() || !actor->InInitiativeList()) return true;
	if (actor != currentTurnBasedActor || FreeAttackRuns()) return false;
	// The free action stays usable in a later phase (docs/RULES.md, B36)
	if (freeAction) return rules.freeBackpack || groundFreePaidBy == actor || HasFreeAction();
	return currentTurnBasedList == 0 && (rules.freeBackpack || groundActionPaidBy == actor || HasMainAction());
}

void TurnBasedCombatManager::PayGround(Actor* actor, bool freeAction)
{
	if (rules.freeBackpack || !core->IsTurnBased() || !actor->InInitiativeList() || actor != currentTurnBasedActor) return;
	Actor*& paidBy = freeAction ? groundFreePaidBy : groundActionPaidBy;
	if (paidBy == actor) return;
	if (freeAction) {
		UseFreeAction();
	} else {
		UseMainAction();
	}
	paidBy = actor;
}

bool TurnBasedCombatManager::CanGive(const Actor* giver, const Actor* receiver) const
{
	if (!core->IsTurnBased() || !giver->InInitiativeList()) return true;
	// A free attack and a later phase are an attack only (docs/RULES.md, B63, B70)
	if (giver != currentTurnBasedActor || FreeAttackRuns() || currentTurnBasedList != 0) return false;
	return rules.freeBackpack || (givePaidBy == giver && givePaidFor == receiver->GetGlobalID()) || HasMainAction();
}

void TurnBasedCombatManager::PayGive(Actor* giver, const Actor* receiver)
{
	if (rules.freeBackpack || !core->IsTurnBased() || !giver->InInitiativeList() || giver != currentTurnBasedActor) return;
	if (givePaidBy == giver && givePaidFor == receiver->GetGlobalID()) return;
	UseMainAction();
	givePaidBy = giver;
	givePaidFor = receiver->GetGlobalID();
}

bool TurnBasedCombatManager::CanChangeWeapon(const Actor* actor) const
{
	return actor == currentTurnBasedActor && !FreeAttackRuns() && (HasFreeAction() || HasMainAction());
}

void TurnBasedCombatManager::PayWeaponChange(const Actor* actor)
{
	if (actor != currentTurnBasedActor) return;
	if (!UseFreeAction()) {
		UseMainAction();
	}
}

bool TurnBasedCombatManager::UseAllMainActions()
{
	if (!IsTurnBased() || !currentTurnBasedActor) {
		return true;
	}
	// Spend main action in all phases for current actor
	if (TBXEnabled()) TBXLog("USE all " + TBXActor(currentTurnBasedActor));
	for (size_t list = 0; list < 10; list++) {
		for (auto& slot : initiatives[list]) {
			if (slot.actor == currentTurnBasedActor) {
				slot.haveaction = false;
			}
		}
	}
	return true;
}

void TurnBasedCombatManager::KeepSpentActions()
{
	uint32_t now = timeTurnBased;
	if (!now && core->GetGame()) {
		now = core->GetGame()->GetGameTimeReal();
	}
	// Remove the records that are older than one round.
	uint32_t roundTicks = core->Time.defaultTicksPerSec * core->Time.round_sec;
	for (auto it = spentActions.begin(); it != spentActions.end();) {
		if (now < it->second.time || now - it->second.time >= roundTicks) {
			it = spentActions.erase(it);
		} else {
			++it;
		}
	}

	for (int list = 0; list < MAX_ATTACK_LISTS; list++) {
		for (const auto& slot : initiatives[list]) {
			if (!slot.actor) continue;
			// The free action of a list is valid only after the fight reached this list.
			bool freeUsed = list <= currentTurnBasedList && !slot.havefreeaction;
			// A later phase has no movement: only list 0 counts.
			bool walked = list == 0 && slot.movesleft < 1.0f;
			if (slot.haveaction && !freeUsed && !walked) continue;

			// An older record of the actor keeps its time: the round starts at the first action.
			auto found = spentActions.find(slot.actor->GetGlobalID());
			if (found == spentActions.end()) {
				found = spentActions.emplace(slot.actor->GetGlobalID(), SpentActions {}).first;
				found->second.time = now;
			}
			if (!slot.haveaction) {
				found->second.lists |= 1u << list;
			}
			if (freeUsed) {
				found->second.freeAction = true;
			}
			if (walked) {
				found->second.movesleft = std::min(found->second.movesleft, slot.movesleft);
			}
		}
	}

	// One opportunity attack against one opponent in each round (docs/RULES.md, B33, B46).
	// Keep the opportunity attacks of this round. The list of this round also has the attacks
	// from before an earlier restart.
	if (!roundTurnBased) {
		return;
	}
	for (auto& record : spentActions) {
		record.second.opportunityTargets.clear();
	}
	for (const auto& attack : opportunityAttacks) {
		auto found = spentActions.find(attack.first);
		if (found == spentActions.end()) {
			found = spentActions.emplace(attack.first, SpentActions {}).first;
			found->second.time = now;
		}
		found->second.opportunityTargets.push_back(attack.second);
	}
}

void TurnBasedCombatManager::RestoreSpentActions()
{
	uint32_t roundTicks = core->Time.defaultTicksPerSec * core->Time.round_sec;
	for (auto it = spentActions.begin(); it != spentActions.end();) {
		if (timeTurnBased < it->second.time || timeTurnBased - it->second.time >= roundTicks) {
			it = spentActions.erase(it);
			continue;
		}
		for (int list = 0; list < MAX_ATTACK_LISTS; list++) {
			for (auto& slot : initiatives[list]) {
				if (!slot.actor || slot.actor->GetGlobalID() != it->first) continue;
				if (it->second.lists & (1u << list)) {
					slot.haveaction = false;
				}
				if (it->second.freeAction) {
					slot.havefreeaction = false;
					slot.freeActionKept = true;
				}
				if (list == 0) {
					slot.movesleft = it->second.movesleft;
					slot.movesKept = it->second.movesleft;
				}
			}
		}
		for (ieDword target : it->second.opportunityTargets) {
			opportunityAttacks.emplace_back(it->first, target);
		}
		++it;
	}
}

void TurnBasedCombatManager::KeepPotionBeforeFight(const Actor* actor)
{
	const Game* game = core->GetGame();
	if (!game) return;
	uint32_t now = game->GetGameTimeReal();
	uint32_t roundTicks = core->Time.defaultTicksPerSec * core->Time.round_sec;
	auto found = spentActions.find(actor->GetGlobalID());
	if (found != spentActions.end() && (now < found->second.time || now - found->second.time >= roundTicks)) {
		spentActions.erase(found);
		found = spentActions.end();
	}
	if (found == spentActions.end()) {
		found = spentActions.emplace(actor->GetGlobalID(), SpentActions {}).first;
		found->second.time = now;
	}
	// No turn runs: read the option now
	if (TurnRules::Read(core->GetDictionary()).quickItems == TurnRules::QuickItems::None) {
		found->second.lists |= 1;
	} else {
		found->second.freeAction = true;
	}
}

bool TurnBasedCombatManager::FlameBurns(const Actor* actor)
{
	const Map* area = actor->GetCurrentArea();
	if (!area || actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP)) {
		return false;
	}
	proIterator iter;
	size_t count = area->GetProjectileCount(iter);
	while (count--) {
		const Projectile* pro = area->GetNextProjectile(iter++);
		if (pro && pro->IsFlameOf(actor->GetGlobalID())) {
			return true;
		}
	}
	return false;
}

bool TurnBasedCombatManager::ActionPlays() const
{
	// An opportunity attack plays while the opportunist has the order of the attack (docs/RULES.md, B44).
	if (opportunity && currentTurnBasedActorOld && currentTurnBasedActor && opportunistAction) {
		const Actor* opportunist = currentTurnBasedActor;
		if (opportunist->GetCurrentAction() == opportunistAction || opportunist->GetNextAction() == opportunistAction) {
			return true;
		}
	}
	if (currentTurnBasedActor && (currentTurnBasedActor->InAttack() || VolleyRuns(currentTurnBasedActor))) {
		return true;
	}
	for (const auto& slot : initiatives[0]) {
		Actor* actor = slot.actor;
		if (!actor) continue;
		if (actor->InAttack()) {
			return true;
		}
		// A short spell counts down in the turn of the actor. A long spell waits for the end of the round,
		// also a forced spell or an innate ability without the status "Casting": nothing plays (B200).
		// A spell that waits for a free attack also plays nothing (docs/RULES.md, B85).
		if (actor == currentTurnBasedActor && SpellCountsDownInTurn(actor)) {
			return true;
		}
		// The release of a spell. The animation of an immobile actor stands still and does not end (B120).
		if (actor->GetStance() == IE_ANI_CONJURE && !actor->Immobile() && !actor->GetCurrentStanceAnim().empty()) {
			return true;
		}
	}

	// A missile or a spell that flies or explodes the first time
	const Game* game = core->GetGame();
	const Map* area = game ? game->GetCurrentArea() : nullptr;
	if (!area) {
		return false;
	}
	proIterator iter;
	size_t count = area->GetProjectileCount(iter);
	while (count--) {
		const Projectile* pro = area->GetNextProjectile(iter++);
		// A Time Stop can hold it (B244)
		if (pro && pro->FliesFrom(pro->GetCaster())) {
			return true;
		}
	}
	return false;
}

// For a game that loads: no message, no fight runs
void TurnBasedCombatManager::SetTurnBased(bool on)
{
	turnBasedEnable = on;
	stopPending = false;
}

// The settings window changes only the variable. The mode follows as with the key: an action that plays ends first.
void TurnBasedCombatManager::FollowTurnBasedOption()
{
	if (!core->GetKeyActions()) return;
	const bool wanted = core->GetDictionary().Get("TB Fights", 1) != 0;
	if (wanted == (turnBasedEnable && !stopPending)) return;
	if (wanted && stopPending) {
		stopPending = false;
		LogTurnBased(Translate(1067));
		return;
	}
	ToggleTurnBased();
}

void TurnBasedCombatManager::ToggleTurnBased()
{
	// Enter a second time while turn-based mode waits to stop: the request is cancelled.
	if (stopPending && turnBasedEnable && ActionPlays()) {
		stopPending = false;
		LogTurnBased(Translate(1067));
		return;
	}
	if (!stopPending && turnBasedEnable && ActionPlays()) {
		stopPending = true;
		LogTurnBased(Translate(1068));
		return;
	}
	stopPending = false;

	turnBasedEnable = !turnBasedEnable;
	if (!turnBasedEnable) {
		// An opportunity attack is free: record the actions of the opportunist before it.
		RestoreOpportunist();
		KeepSpentActions();
		// The fight can go on: keep the turn order (docs/RULES.md, F218)
		auto rolls = std::move(initiativeRolls);
		auto cried = std::move(criedInFight);
		const TimeStopState stopped = std::move(timeStop);
		int turns = stopped.turnsLeft + (stopped.started && currentTurnBasedActor ? 1 : 0);
		resetTurnBased();
		initiativeRolls = std::move(rolls);
		criedInFight = std::move(cried);
		if (stopped.casterID) {
			// The turns that are left continue in real time (B244)
			Game* game = core->GetGame();
			uint32_t ticks = stopped.length * turns / TIME_STOP_TURNS;
			game->TimeStop(game->GetActorByGlobalID(stopped.casterID), game->GetGameTimeReal() + ticks);
		}
		enemySeenTime = core->GetGame()->GetGameTimeReal();
	}

	LogTurnBased(turnBasedEnable ? Translate(1065) : Translate(1066));
}

// =============================================================================
// Routes
// =============================================================================

float TurnBasedCombatManager::EnemyWalkSpeed() const
{
	const Actor* actor = currentTurnBasedActor;
	if (!actor || !core->IsTurnBased() || WaitsForFreeAttack()) return 1.0f;
	if (actor->IsPC() || actor->GetStat(IE_EA) < EA_EVILCUTOFF || !actor->InMove()) return 1.0f;
	// it waits for its way or for a different creature
	if (actor->GetStance() != IE_ANI_WALK && actor->GetStance() != IE_ANI_RUN) return 1.0f;
	return Clamp<int>(core->GetDictionary().Get("TB Enemy Movement Speed", 100), 100, 400) / 100.0f;
}

float TurnBasedCombatManager::StepCost(const Actor* actor, float_t dx, float_t dy)
{
	float dist = std::hypot(dx, dy);
	float speed = actor->GetSpeed() ? static_cast<float>(gamedata->GetStepTime()) / actor->GetSpeed() : 0.0f;
	if (speed <= 0) return 0.0f;
	return dist / (speed * core->Time.defaultTicksPerSec * core->Time.round_sec);
}

Path TurnBasedCombatManager::FindRoute(Actor* actor, const Point& dest, int distance, const GoalRange& range)
{
	Map* area = actor->GetCurrentArea();
	if (!area) return {};
	// The own circle of the actor must not block the route. WalkTo also removes it.
	bool blocks = actor->BlocksSearchMap();
	if (blocks) area->ClearSearchMapFor(actor);
	Path path = area->FindPathInRange(actor->Pos, dest, actor->circleSize, distance, PF_SIGHT | PF_ACTORS_ARE_BLOCKING | PF_PRECISE, actor, range);
	if (blocks) area->BlockSearchMapFor(actor);
	if (range && path && actor->IsPC() && !area->IsInGoalRange(path.nodes.back().point, dest, range, actor)) return {};
	return path;
}

TurnBasedRoute TurnBasedCombatManager::MeasureRoute(const Actor* actor, const Path& path) const
{
	TurnBasedRoute route;
	route.points.push_back(actor->Pos);
	for (const PathNode& node : path.nodes) {
		route.points.push_back(node.point);
	}
	route.stop = actor->Pos;

	const InitiativeSlot* slot = actor == currentTurnBasedActor ? GetCurrentTurnBasedSlot() : nullptr;
	int walkScale = actor->GetSpeed();
	if (!slot || !walkScale) return route;

	// The same steps as Movable::DoStep: an actor stops when the movement left is not more than the cost of the next step.
	float movesleft = slot->movesleft;
	float_t factor = float_t(gamedata->GetStepTime()) / float_t(walkScale);
	Point pos = actor->Pos;
	for (size_t i = 1; i < route.points.size(); ++i) {
		const Point& node = route.points[i];
		route.stopSegment = i - 1;
		// the part of a pixel that the actor carries to its next step
		float_t fractionX = 0;
		float_t fractionY = 0;
		while (pos != node) {
			float_t dx = node.x - (pos.x + fractionX);
			float_t dy = node.y - (pos.y + fractionY);
			PathFinder::ScaleDeltas(dx, dy, factor);
			if (dx == 0 && dy == 0) {
				route.stop = pos;
				return route;
			}
			const float_t exactX = pos.x + fractionX + dx;
			const float_t exactY = pos.y + fractionY + dy;
			const Point next(std::floor(exactX), std::floor(exactY));
			fractionX = exactX - next.x;
			fractionY = exactY - next.y;
			float cost = StepCost(actor, dx, dy);
			if (movesleft <= cost) {
				route.stop = pos;
				return route;
			}
			movesleft -= cost;
			pos = next;
		}
	}
	route.stop = pos;
	route.complete = true;
	return route;
}

Point TurnBasedCombatManager::FindFleePoint(Actor* actor, const Point& source) const
{
	const InitiativeSlot* slot = actor == currentTurnBasedActor ? GetCurrentTurnBasedSlot() : nullptr;
	const Map* area = actor->GetCurrentArea();
	if (!slot || !area || slot->movesleft <= 0 || !actor->GetSpeed()) return actor->Pos;

	constexpr int directions = 16;
	const Point& pos = actor->Pos;
	const Size mapSize = area->tileProps.GetSize();
	const Point corner((mapSize.w - 1) * 16, (mapSize.h - 1) * 12);
	float_t reach = slot->movesleft * gamedata->GetStepTime() / actor->GetSpeed() * core->Time.defaultTicksPerSec * core->Time.round_sec;
	float_t away = pos == source ? 0 : std::atan2(pos.y - source.y, pos.x - source.x);
	float_t start = Distance(pos, source);

	// Straight away from the source first, then more and more to the sides
	Point best = pos;
	float_t bestGain = 16; // a shorter way is not a flight
	for (int i = 0; i < directions; i++) {
		int side = i % 2 ? (i + 1) / 2 : -i / 2;
		float_t angle = away + side * 2 * M_PI / directions;
		Point dest(pos.x + std::lround(reach * std::cos(angle)), pos.y + std::lround(reach * std::sin(angle)));
		dest = Clamp(dest, Point(1, 1), corner);
		Path path = FindRoute(actor, dest, 0);
		if (!path) continue;
		Point stop = MeasureRoute(actor, path).stop;
		float_t gain = Distance(stop, source) - start;
		if (gain <= bestGain) continue;
		best = path.nodes.back().point;
		bestGain = gain;
		if (gain > reach * 0.9) break;
	}
	return best;
}

} // namespace GemRB
