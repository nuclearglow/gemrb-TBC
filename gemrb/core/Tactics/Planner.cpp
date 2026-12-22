/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "Planner.h"

#include "ie_stats.h"

#include "Game.h"
#include "Geometry.h"
#include "Interface.h"
#include "Map.h"
#include "Narrator.h"
#include "RNG.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GameScript.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <vector>

namespace GemRB::Tactics {

namespace {

	// Chance in percent that an enemy picks one of the three best targets and not the best one.
	constexpr int MISTAKE_PERCENT = 5;
	// Chance in percent that a panicked enemy runs away and does not stand still.
	constexpr int FLEE_PERCENT = 80;
	// Game ticks. A backoff after a collision takes at most 16 ticks.
	constexpr int STALL_TICKS = 60; // no step and no attack: the actor cannot get to its target
	constexpr int DONE_TICKS = 20; // the action is used and nothing runs
	constexpr int NO_PLAN_TICKS = 60; // the script of the actor did not run
	// An enemy at or below this Intelligence is an animal. It attacks the nearest target.
	constexpr int ANIMAL_INT = 3;

	struct Plan {
		uint64_t turnKey = 0;
		bool planned = false;
		bool flee = false;
		ScriptID threat = 0; // of a fleeing actor
		std::vector<ScriptID> targets; // best first
		size_t target = 0;
		Point lastPos;
		Point startPos;
		Point orderPos; // place of the actor at the last attack order
		uint32_t progress = 0; // game time of the last step or attack
	};

	std::map<ScriptID, Plan> plans;
	// The focus target of the enemy side in a round: round -> global ID
	std::map<int, ScriptID> focusOfRound;

	uint64_t TurnKey(const Actor* actor)
	{
		const TurnBasedCombatManager& tbc = core->tbcManager;
		return (static_cast<uint64_t>(tbc.roundTurnBased) << 40) | (static_cast<uint64_t>(tbc.currentTurnBasedList) << 32) | actor->GetGlobalID();
	}

	bool IsCaster(const Actor* target)
	{
		// mage, cleric, bard, druid, sorcerer
		switch (target->GetStat(IE_CLASS)) {
			case 1:
			case 3:
			case 5:
			case 11:
			case 19:
				return true;
			default:
				return false;
		}
	}

	struct Candidate {
		Actor* actor = nullptr;
		int score = 0;
	};

	uint32_t Now()
	{
		return core->GetGame()->GetGameTimeReal();
	}

	void OrderAttack(Actor* actor, Actor* target)
	{
		actor->AddAction(GenerateActionDirect("Attack([-1])", target));
	}

	// Order a walk away from the threat: straight away first, then to the sides. False: there is no way.
	bool OrderFlee(Actor* actor, const Actor* threat)
	{
		Map* area = actor->GetCurrentArea();
		if (!area) return false;
		// The actor blocks its own place. A path search must not see this.
		area->ClearSearchMapFor(actor);
		const double away = std::atan2(actor->Pos.y - threat->Pos.y, actor->Pos.x - threat->Pos.x);
		for (int distance : { 350, 200, 100 }) {
			for (int turn : { 0, 40, -40, 80, -80, 120, -120 }) {
				const double angle = away + turn * M_PI / 180;
				const Point goal(actor->Pos.x + static_cast<int>(distance * std::cos(angle)), actor->Pos.y + static_cast<int>(distance * std::sin(angle)));
				if (goal.x < 0 || goal.y < 0 || !(area->GetBlockedInRadius(goal, actor->circleSize) & PathMapFlags::PASSABLE)) continue;
				if (!area->FindPath(actor->Pos, goal, actor->circleSize, 0, 0, actor)) continue;
				area->BlockSearchMapFor(actor);
				actor->AddAction(GenerateAction(fmt::format("MoveToPoint([{}.{}])", goal.x, goal.y)));
				return true;
			}
		}
		area->BlockSearchMapFor(actor);
		return false;
	}

	void Finish(const Actor* actor, const char* reason)
	{
		if (TBXEnabled()) TBXLog(fmt::format("PLAN-END {} {}#{}", reason, actor->GetScriptName().c_str(), actor->GetGlobalID()));
		core->EndTurn();
	}
}

bool Enabled()
{
	static const bool enabled = [] {
		const char* value = std::getenv("GEMRB_PLANNER");
		return value && *value == '1';
	}();
	return enabled;
}

bool Handles(const Actor* actor)
{
	if (!Enabled() || !core->IsTurnBased() || core->tbcManager.roundTurnBased <= 0) return false;
	if (actor->IsPC() || actor->GetStat(IE_EA) < EA_EVILCUTOFF) return false;
	// A confused or berserk creature is not under control. The engine decides for it.
	if (actor->GetStat(IE_STATE_ID) & (STATE_CONFUSED | STATE_BERSERK)) return false;
	return const_cast<Actor*>(actor)->InInitiativeList();
}

void Update(Actor* actor)
{
	TurnBasedCombatManager& tbc = core->tbcManager;
	// Only the actor on turn acts. The engine gives an opportunity attack as a queued action.
	if (tbc.currentTurnBasedActor != actor || tbc.opportunity) return;

	Plan& plan = plans[actor->GetGlobalID()];
	const uint64_t key = TurnKey(actor);
	if (plan.turnKey != key) {
		plan.turnKey = key;
		plan.planned = false;
	}

	if (plan.planned) return; // Watch ends the turn
	plan.planned = true;
	plan.flee = false;
	plan.targets.clear();
	plan.target = 0;
	plan.lastPos = actor->Pos;
	plan.startPos = actor->Pos;
	plan.orderPos = actor->Pos;
	plan.progress = Now();

	Map* area = actor->GetCurrentArea();
	if (!area) {
		core->EndTurn();
		return;
	}

	if (actor->GetStat(IE_STATE_ID) & STATE_PANIC) {
		Actor* threat = nullptr;
		for (Actor* other : area->GetAllActors()) {
			if (other == actor || EARelation(actor, other) != EAR_HOSTILE || !other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN, actor)) continue;
			if (!threat || Distance(actor->Pos, other->Pos) < Distance(actor->Pos, threat->Pos)) threat = other;
		}
		const bool flee = threat && RAND(1, 100) <= FLEE_PERCENT;
		if (TBXEnabled()) TBXLog(fmt::format("PLAN {} {}", TBXActor(actor), flee ? "flee" : "cower"));
		if (!flee || !OrderFlee(actor, threat)) {
			Say(actor, u"cowers in fear.");
			core->EndTurn();
			return;
		}
		Say(actor, u"runs away in panic.");
		plan.flee = true;
		plan.threat = threat->GetGlobalID();
		return;
	}

	const int intelligence = actor->GetStat(IE_INT);
	const bool animal = intelligence <= ANIMAL_INT;
	const int round = tbc.roundTurnBased;
	const auto focus = focusOfRound.find(round);
	const ScriptID focusID = focus != focusOfRound.end() ? focus->second : 0;

	std::vector<Candidate> candidates;
	for (Actor* other : area->GetAllActors()) {
		if (other == actor || EARelation(actor, other) != EAR_HOSTILE) continue;
		if (!other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED, actor)) continue;

		const int distance = static_cast<int>(Distance(actor->Pos, other->Pos));
		int score = 1000 - distance / 2;
		if (!animal) {
			const int hp = other->GetStat(IE_HITPOINTS);
			const int maxHP = std::max<int>(1, other->GetStat(IE_MAXHITPOINTS));
			score += (100 - 100 * hp / maxHP) * 3; // wounded targets first
			if (IsCaster(other)) score += 150; // casters first
			if (other->GetStat(IE_ARMORCLASS) > 5) score += 40; // weak armour: easy hit
			if (other->GetGlobalID() == focusID) score += 250; // the group shares one target
		}
		candidates.push_back({ other, score });
	}

	if (candidates.empty()) {
		if (TBXEnabled()) TBXLog("PLAN none " + TBXActor(actor));
		core->EndTurn();
		return;
	}

	std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

	size_t pick = 0;
	if (!animal && candidates.size() > 1 && RAND(1, 100) <= MISTAKE_PERCENT) {
		pick = RAND<size_t>(1, std::min<size_t>(2, candidates.size() - 1));
	}
	Actor* target = candidates[pick].actor;
	if (!animal) focusOfRound[round] = target->GetGlobalID();

	if (TBXEnabled()) {
		TBXLog(fmt::format("PLAN {} attack {}#{} score={} mistake={} candidates={}", TBXActor(actor), target->GetScriptName().c_str(), target->GetGlobalID(), candidates[pick].score, pick ? 1 : 0, candidates.size()));
	}
	plan.targets.push_back(target->GetGlobalID());
	for (const Candidate& candidate : candidates) {
		if (candidate.actor != target) plan.targets.push_back(candidate.actor->GetGlobalID());
	}
	OrderAttack(actor, target);
}

void Watch(Actor* actor)
{
	TurnBasedCombatManager& tbc = core->tbcManager;
	const uint32_t now = Now();
	const auto found = plans.find(actor->GetGlobalID());
	if (found == plans.end() || !found->second.planned || found->second.turnKey != TurnKey(actor)) {
		if (actor->lastInit && now - actor->lastInit > NO_PLAN_TICKS) Finish(actor, "noplan");
		return;
	}
	Plan& plan = found->second;

	if (actor->InAttack() || actor->Pos != plan.lastPos) {
		plan.lastPos = actor->Pos;
		plan.progress = now;
		return;
	}
	const bool busy = actor->GetCurrentAction() || actor->GetNextAction() || actor->InMove() || actor->GetRandomBackoff();
	const uint32_t idle = now - plan.progress;
	if (!tbc.HasMainAction()) {
		if (idle > DONE_TICKS && now - actor->lastInit > DONE_TICKS) Finish(actor, "used");
		return;
	}
	// The engine drops an attack order when the way is full. A busy actor can also stand and not get there.
	if (idle <= (busy ? STALL_TICKS : DONE_TICKS)) return;

	// The actor does not get to its target. With movement left, it takes the order again or the next target.
	const InitiativeSlot* slot = tbc.GetCurrentTurnBasedSlot();
	const Map* area = actor->GetCurrentArea();
	if (plan.flee && area && slot && slot->movesleft > 0.05f && actor->Pos != plan.orderPos) {
		const Actor* threat = area->GetActorByGlobalID(plan.threat);
		plan.orderPos = actor->Pos;
		plan.progress = now;
		if (threat && OrderFlee(actor, threat)) return;
	}
	if (!plan.flee && area && slot && slot->movesleft > 0.05f) {
		// After some steps, the same target can have a way now.
		if (actor->Pos == plan.orderPos) plan.target++;
		for (; plan.target < plan.targets.size(); plan.target++) {
			Actor* next = area->GetActorByGlobalID(plan.targets[plan.target]);
			if (!next || !next->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN, actor)) continue;
			if (TBXEnabled()) TBXLog(fmt::format("PLAN {} retarget {}#{}", TBXActor(actor), next->GetScriptName().c_str(), next->GetGlobalID()));
			plan.progress = now;
			plan.orderPos = actor->Pos;
			OrderAttack(actor, next);
			return;
		}
	}
	if (!plan.flee) Say(actor, actor->Pos == plan.startPos ? u"cannot reach anyone." : u"moves, but cannot reach anyone.");
	Finish(actor, busy ? "stall" : "done");
}
}
