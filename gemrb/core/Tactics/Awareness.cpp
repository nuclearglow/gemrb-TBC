/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "Awareness.h"

#include "ie_stats.h"

#include "Game.h"
#include "Interface.h"
#include "Map.h"
#include "Narrator.h"
#include "Planner.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GSUtils.h"
#include "Scriptable/Actor.h"

#include <map>
#include <set>
#include <utility>
#include <vector>

namespace GemRB::Tactics {

namespace {

	// Updates between two looks. The game clock stands still while a turn waits for the player.
	constexpr unsigned int LOOK_UPDATES = 8;

	std::map<ScriptID, Point> aware; // the place where the enemy expects the party
	std::map<ScriptID, int> health; // the hit points at the last look
	std::set<ScriptID> fallen;
	std::set<ScriptID> seen;
	unsigned int updates = 0;

	// These stay while no fight runs: the fight state is reset in each update then
	std::set<std::pair<ScriptID, ScriptID>> detected; // observer, target
	std::map<ScriptID, uint32_t> rolled; // the round of the last roll
	std::set<ScriptID> provoked; // the party attacked it

	bool IsPartySide(const Actor* actor)
	{
		return actor->GetStat(IE_EA) <= EA_GOODCUTOFF && actor->ValidTarget(GA_NO_DEAD | GA_NO_UNSCHEDULED);
	}

	// Invisible, not hidden in shadows: a hidden thief has Move Silently (docs/RULES.md, F268)
	bool IsMagicallyInvisible(const Actor* actor)
	{
		return actor->GetStat(IE_STATE_ID) & (STATE_INVISIBLE | STATE_INVIS2) && actor->Modal.State != Modal::Stealth;
	}

	// The round of a fight. Without a fight, the game time gives the rounds.
	uint32_t RoundNow()
	{
		const int round = core->tbcManager.roundTurnBased;
		if (round > 0) return round;
		return 0x80000000u + core->GetGame()->GetGameTimeReal() / (core->Time.round_sec * core->Time.defaultTicksPerSec);
	}

	// Saving throw against spells. Only a success shows in the log.
	bool RollToNotice(Actor* observer)
	{
		const int roll = core->Roll(1, 20, 0) + static_cast<int>(observer->GetStat(IE_LUCK));
		const int needs = static_cast<int>(observer->GetStat(IE_SAVEVSSPELL));
		if (TBXEnabled()) TBXLog(fmt::format("NOTICE roll={} needs={} {}", roll, needs, TBXActor(observer)));
		if (roll < needs) return false;
		if (SaveLogLevel() == SaveLog::Numbers) {
			SayAction(observer, fmt::format(u"notices an invisible creature: Save vs Spell {}, needs {}.", roll, needs));
		} else {
			SayAction(observer, u"notices an invisible creature.");
		}
		return true;
	}

	bool IsEnemy(const Actor* actor)
	{
		return actor && !actor->IsPC() && actor->Modified[IE_EA] >= EA_EVILCUTOFF;
	}

	// A sleeping, held or blind creature notices nothing by sight
	bool CanLook(const Actor* actor)
	{
		return !TurnBasedCombatManager::IsDead(actor) && !actor->Immobile() &&
			!(actor->GetStat(IE_STATE_ID) & (STATE_CANTSEE | STATE_BLIND | STATE_SLEEP));
	}

	bool Looks(const Actor* observer, const Actor* target)
	{
		return observer != target && target->GetCurrentArea() == observer->GetCurrentArea() &&
			!target->IsInvisibleTo(observer) && CanSee(observer, target, true, 0);
	}

	// The enemy knows about the fight from now on. Its first turn is in the next round.
	bool Alert(Actor* enemy, const Point& place)
	{
		if (!IsEnemy(enemy) || TurnBasedCombatManager::IsDead(enemy)) return false;
		if (!aware.emplace(enemy->GetGlobalID(), place).second) return false;
		TurnBasedCombatManager& tbc = core->tbcManager;
		if (tbc.roundTurnBased > 0) {
			if (enemy->InInitiativeList()) {
				if (tbc.currentTurnBasedActor != enemy) tbc.joinedInRound.insert(enemy->GetGlobalID());
			} else {
				enemy->MoveToInitiativeList();
			}
		}
		tbc.NoteAlert(enemy, place);
		if (TBXEnabled()) TBXLog("AWARE " + TBXActor(enemy));
		return true;
	}

	// Something happens to a creature, or the creature does something: enemies that see it learn of it
	void Witness(const Actor* subject, const Point& place)
	{
		const Map* area = subject->GetCurrentArea();
		if (!area || !IsEnemy(subject)) return;
		for (Actor* other : area->GetAllActors()) {
			if (!IsEnemy(other) || aware.count(other->GetGlobalID()) || !CanLook(other)) continue;
			if (Looks(other, subject)) Alert(other, place);
		}
	}

	// The nearest opponent of the creature: the place of the fight for an enemy that sees it
	Point FightPlace(const Actor* actor)
	{
		Point place = actor->Pos;
		unsigned int best = 0;
		for (const Actor* pc : core->GetGame()->GetPCs()) {
			if (pc->GetCurrentArea() != actor->GetCurrentArea() || TurnBasedCombatManager::IsDead(pc)) continue;
			const unsigned int distance = SquaredDistance(actor->Pos, pc->Pos);
			if (!best || distance < best) {
				best = distance;
				place = pc->Pos;
			}
		}
		return place;
	}

	// sight: also look for opponents. This costs more, thus not in each update.
	void Look(const Map* area, bool sight)
	{
		for (Actor* actor : area->GetAllActors()) {
			if (!IsEnemy(actor) || !actor->ValidTarget(GA_NO_UNSCHEDULED)) continue;
			const ScriptID id = actor->GetGlobalID();
			const bool dead = TurnBasedCombatManager::IsDead(actor);
			if (area->IsVisible(actor->Pos) && !TurnBasedCombatManager::IsHidden(actor)) seen.insert(id);

			// hurt or fallen: the enemy itself and the friends that see it know
			const int hp = static_cast<int>(actor->GetStat(IE_HITPOINTS));
			const auto last = health.emplace(id, hp).first;
			const bool hurt = hp < last->second;
			last->second = hp;
			if (dead) {
				if (fallen.insert(id).second && core->tbcManager.roundTurnBased > 0) Witness(actor, FightPlace(actor));
				continue;
			}
			if (hurt) {
				Alert(actor, FightPlace(actor));
				Witness(actor, FightPlace(actor));
			}
			if (!sight || aware.count(id) || !CanLook(actor)) continue;
			for (const Actor* other : area->GetAllActors()) {
				if (EARelation(actor, other) != EAR_HOSTILE || !other->ValidTarget(GA_NO_DEAD | GA_NO_UNSCHEDULED)) continue;
				if (!Looks(actor, other)) continue;
				Alert(actor, other->Pos);
				break;
			}
		}
	}
}

void ForgetAwareness()
{
	aware.clear();
	health.clear();
	fallen.clear();
	seen.clear();
	updates = 0;
}

void UpdateAwareness(bool now)
{
	if (!Enabled()) return;
	Game* game = core->GetGame();
	// before a fight, there is nothing to notice
	const TurnBasedCombatManager& tbc = core->tbcManager;
	if (tbc.initiatives[0].empty()) return;
	const bool sight = now || updates++ % LOOK_UPDATES == 0;
	std::set<const Map*> areas { game->GetCurrentArea() };
	for (const Actor* pc : game->GetPCs()) {
		if (tbc.IsFightArea(pc->GetCurrentArea())) areas.insert(pc->GetCurrentArea());
	}
	for (const Map* area : areas) {
		if (area) Look(area, sight);
	}
}

void RollDetection()
{
	const Map* area = core->GetGame()->GetCurrentArea();
	if (!area) return;
	std::vector<const Actor*> invisible;
	for (const Actor* actor : area->GetAllActors()) {
		if (IsPartySide(actor) && IsMagicallyInvisible(actor)) invisible.push_back(actor);
	}
	if (invisible.empty()) {
		return;
	}

	const uint32_t round = RoundNow();
	for (Actor* enemy : area->GetAllActors()) {
		if (!IsEnemy(enemy) || !enemy->ValidTarget(GA_NO_UNSCHEDULED) || !CanLook(enemy)) continue;
		if (enemy->GetStat(IE_SEEINVISIBLE)) continue;
		// One roll in each round (feature F268). A clever and strong monster looks in its full sight range,
		// each other monster only within 10 feet.
		const ScriptID id = enemy->GetGlobalID();
		const auto last = rolled.find(id);
		if (last != rolled.end() && last->second == round) continue;
		const bool strong = enemy->GetStat(IE_INT) >= 13 && enemy->GetXPLevel(true) >= 10;
		std::vector<const Actor*> inRange;
		for (const Actor* target : invisible) {
			if (detected.count({ id, target->GetGlobalID() })) continue;
			if (!strong && !WithinPersonalRange(enemy, target, 10)) continue;
			if (CanSee(enemy, target, true, 0)) inRange.push_back(target);
		}
		if (inRange.empty()) continue;
		rolled[id] = round;
		if (!RollToNotice(enemy)) continue;
		for (const Actor* target : inRange) {
			detected.emplace(id, target->GetGlobalID());
		}
	}
}

bool Detected(const Actor* observer, const Actor* target)
{
	return !detected.empty() && detected.count({ observer->GetGlobalID(), target->GetGlobalID() });
}

bool Detects(const Actor* enemy)
{
	if (provoked.count(enemy->GetGlobalID())) return true;
	const Map* area = enemy->GetCurrentArea();
	// A held, stunned or sleeping enemy cannot look. The party that sees it starts the fight.
	const bool held = enemy->Immobile() || (enemy->GetStat(IE_STATE_ID) & STATE_SLEEP);
	if (!area || (!held && !CanLook(enemy))) return false;
	for (const Actor* other : area->GetAllActors()) {
		if (!IsPartySide(other)) continue;
		if (!held && Looks(enemy, other)) return true;
		// EnemyInView already made sure that the party sees the enemy
		if (held && !other->IsInvisibleTo(enemy)) return true;
	}
	return false;
}

void ForgetDetection()
{
	detected.clear();
	rolled.clear();
	provoked.clear();
}

void NoteAttackSeen(const Actor* attacker, const Actor* target)
{
	// the attack on an enemy starts the fight, also when the enemy cannot see the attacker
	if (attacker && target && IsEnemy(target) && attacker->GetStat(IE_EA) <= EA_GOODCUTOFF) {
		provoked.insert(target->GetGlobalID());
	}
	if (!Enabled() || !core->IsTurnBased() || !attacker || !target) return;
	if (IsEnemy(target)) {
		Alert(const_cast<Actor*>(target), attacker->Pos);
		Witness(target, attacker->Pos);
	}
	// The party knows who attacks it, also in a place that the fog covers
	if (IsEnemy(attacker) && target->InParty) seen.insert(attacker->GetGlobalID());
	if (IsEnemy(attacker)) {
		Alert(const_cast<Actor*>(attacker), target->Pos);
		Witness(attacker, target->Pos);
	}
}

void Shout(Actor* actor)
{
	if (!Enabled() || !IsEnemy(actor) || actor->Immobile()) return;
	if (actor->GetStat(IE_STATE_ID) & (STATE_SILENCED | STATE_SLEEP)) return;
	const auto found = aware.find(actor->GetGlobalID());
	const Map* area = actor->GetCurrentArea();
	if (found == aware.end() || !area) return;
	const Point place = found->second;
	bool heard = false;
	for (Actor* other : area->GetAllActors()) {
		if (other == actor || !IsEnemy(other) || EARelation(actor, other) != EAR_FRIEND) continue;
		if (!other->ValidTarget(GA_NO_DEAD | GA_NO_UNSCHEDULED)) continue;
		// a shout does not wake a sleeper
		if (other->GetStat(IE_STATE_ID) & STATE_SLEEP) continue;
		if (!WithinAudibleRange(actor, other->Pos)) continue;
		heard = Alert(other, place) || heard;
	}
	if (heard) SayAction(actor, u"shouts for help.");
}

bool IsAware(const Actor* actor)
{
	return !Enabled() || !IsEnemy(actor) || aware.count(actor->GetGlobalID());
}

bool AlertPlace(const Actor* actor, Point& place)
{
	const auto found = aware.find(actor->GetGlobalID());
	if (found == aware.end()) return false;
	place = found->second;
	return true;
}

bool SeenByParty(const Actor* actor)
{
	if (!Enabled() || !IsEnemy(actor) || seen.count(actor->GetGlobalID())) return true;
	const Map* area = actor->GetCurrentArea();
	return area && area->IsVisible(actor->Pos);
}

}
