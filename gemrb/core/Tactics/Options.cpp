/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "ie_stats.h"

#include "Context.h"
#include "Interface.h"
#include "Map.h"
#include "TurnBasedCombatManager.h"

#include "Scriptable/Actor.h"

#include <algorithm>

namespace GemRB::Tactics {

namespace {

	// An enemy at or below this Intelligence is an animal. It attacks the nearest target.
	constexpr int ANIMAL_INT = 3;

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

}

Context MakeContext(Actor* actor)
{
	Context context;
	context.actor = actor;
	context.area = actor->GetCurrentArea();
	context.round = core->tbcManager.roundTurnBased;
	if (!context.area) return context;

	const InitiativeSlot* slot = core->tbcManager.GetCurrentTurnBasedSlot();
	const float cost = core->tbcManager.StepCost(actor, Point(0, 0), Point(100, 0));
	if (slot && cost > 0) context.movement = slot->movesleft * 100 / cost;

	for (Actor* other : context.area->GetAllActors()) {
		if (other != actor && EARelation(actor, other) == EAR_HOSTILE) {
			if (other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED, actor)) context.foes.push_back(other);
		} else if ((other == actor || EARelation(actor, other) == EAR_FRIEND) && other->ValidTarget(GA_NO_DEAD | GA_NO_UNSCHEDULED)) {
			context.allies.push_back(other);
		}
	}
	return context;
}

void AddAttackOptions(const Context& context, std::vector<Option>& options)
{
	const Actor* actor = context.actor;
	const bool animal = static_cast<int>(actor->GetStat(IE_INT)) <= ANIMAL_INT;

	for (Actor* other : context.foes) {
		const int distance = static_cast<int>(Distance(actor->Pos, other->Pos));
		int score = 100 - distance / 20;
		if (distance > context.movement + 60 && actor->GetWeaponRange(false) < 100) score -= 40; // not this turn
		if (!animal) {
			const int hp = other->GetStat(IE_HITPOINTS);
			const int maxHP = std::max<int>(1, other->GetStat(IE_MAXHITPOINTS));
			score += (100 - 100 * hp / maxHP) * 6 / 10; // wounded targets first
			if (IsCaster(other)) score += 30; // casters first
			if (other->GetStat(IE_ARMORCLASS) > 5) score += 10; // weak armour: easy hit
			if (other->GetGlobalID() == context.focus) score += 50; // the group shares one target
		}
		Step step;
		step.kind = StepKind::Attack;
		step.target = other->GetGlobalID();
		options.push_back({ { step }, score, fmt::format("attack {}#{}", other->GetScriptName().c_str(), other->GetGlobalID()) });
	}
}

}
