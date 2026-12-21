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
#include "RNG.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GameScript.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

namespace GemRB::Tactics {

namespace {

	// Chance in percent that an enemy picks one of the three best targets and not the best one.
	constexpr int MISTAKE_PERCENT = 15;
	// An enemy at or below this Intelligence is an animal. It attacks the nearest target.
	constexpr int ANIMAL_INT = 3;

	struct Plan {
		uint64_t turnKey = 0;
		bool planned = false;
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

	if (plan.planned) {
		// The turn ends when the action is used and nothing runs any more.
		const bool busy = actor->GetCurrentAction() || actor->GetNextAction() || actor->InMove() || actor->InAttack();
		if (!busy) {
			if (TBXEnabled()) TBXLog("PLAN-END " + TBXActor(actor));
			core->EndTurn();
		}
		return;
	}
	plan.planned = true;

	Map* area = actor->GetCurrentArea();
	if (!area) {
		core->EndTurn();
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
	// An action of the old script must not run before the plan.
	actor->Stop();
	actor->AddAction(GenerateActionDirect("Attack([-1])", target));
}

}
