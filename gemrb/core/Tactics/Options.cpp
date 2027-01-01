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
#include "Geometry.h"
#include "Interface.h"
#include "Item.h"
#include "Knowledge.h"
#include "Map.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GSUtils.h"
#include "Scriptable/Actor.h"

#include <algorithm>

namespace GemRB::Tactics {

namespace {

	Mind MindOf(const Actor* actor)
	{
		const int intelligence = actor->GetStat(IE_INT);
		if (intelligence <= 3) return Mind::Animal;
		if (intelligence <= 7) return Mind::Low;
		if (intelligence <= 11) return Mind::Average;
		return Mind::High;
	}
	// The chance to hit as a player can estimate it: own THAC0 and the armour that shows
	float HitChance(const Actor* actor, const Actor* target)
	{
		static constexpr int ARMOUR_CLASS[] = { 10, 8, 5, 3 };
		const ITMExtHeader* weapon = actor->weaponInfo[0].extHeader;
		int thac0 = actor->GetStat(IE_TOHIT);
		if (weapon) thac0 -= weapon->THAC0Bonus + actor->weaponInfo[0].launcherTHAC0Bonus;
		const int needed = thac0 - ARMOUR_CLASS[Armour(target)];
		return std::min(0.95f, std::max(0.05f, (21 - needed) / 20.0f));
	}

	// The damage that the weapon does in a turn, on average
	float ExpectedDamage(const Actor* actor, const Actor* target)
	{
		const WeaponInfo& info = actor->weaponInfo[0];
		float damage = 3; // bare hands and natural weapons without data
		if (info.extHeader) {
			damage = info.extHeader->DiceThrown * (info.extHeader->DiceSides + 1) / 2.0f + info.extHeader->DamageBonus + info.launcherDmgBonus;
		}
		const float attacks = std::max(1.0f, actor->GetStat(IE_NUMBEROFATTACKS) / 2.0f);
		return HitChance(actor, target) * damage * attacks;
	}
}

const Skill& SkillOf(Mind mind)
{
	// Simple hits the nearest target. Normal is the game without the option.
	static const Skill skills[] = {
		{ 20, 100, 100, 100, 40, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
		{ 5, 80, 88, 92, 0, 8, 15, 50, 30, 120, 40, 20, 40, 30 },
		{ 0, 92, 96, 99, 0, 8, 30, 120, 70, 240, 90, 50, 60, 30 },
	};
	const auto skill = mind == Mind::Animal ? TurnRules::EnemySkill::Normal : core->tbcManager.rules.enemySkill;
	return skills[static_cast<int>(skill)];
}

Context MakeContext(Actor* actor)
{
	Context context;
	context.actor = actor;
	context.area = actor->GetCurrentArea();
	context.round = core->tbcManager.roundTurnBased;
	context.mind = MindOf(actor);
	context.skill = &SkillOf(context.mind);
	if (!context.area) return context;

	const InitiativeSlot* slot = core->tbcManager.GetCurrentTurnBasedSlot();
	const float cost = core->tbcManager.StepCost(actor, 100, 0);
	if (slot && cost > 0) context.movement = slot->movesleft * 100 / cost;

	std::vector<Actor*> hostiles;
	for (Actor* other : context.area->GetAllActors()) {
		if (other != actor && EARelation(actor, other) == EAR_HOSTILE) {
			if (other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED, actor)) hostiles.push_back(other);
		} else if ((other == actor || EARelation(actor, other) == EAR_FRIEND) && other->ValidTarget(GA_NO_DEAD | GA_NO_UNSCHEDULED)) {
			context.allies.push_back(other);
		}
	}
	// the side shares what each member sees
	for (Actor* foe : hostiles) {
		const bool seen = std::any_of(context.allies.begin(), context.allies.end(), [foe](const Actor* ally) { return Sees(ally, foe); });
		if (!seen) continue;
		context.foes.push_back(foe);
		RememberPlace(foe, context.round);
	}
	return context;
}

bool CanStrike(Actor* actor, const Actor* target, bool walk)
{
	bool leftOrRight = false;
	if (!actor->GetWeapon(leftOrRight)) return false;
	const unsigned int range = actor->GetWeaponRange(leftOrRight, target);
	if (WithinPersonalRange(actor, target, range)) return true;
	if (!walk) return false;
	const float_t angle = AngleFromPoints(actor->Pos, target->Pos);
	const Path path = TurnBasedCombatManager::FindRoute(actor, target->Pos, Feet2Pixels(range, angle), GetAttackGoalRange(range, actor, target));
	return path && core->tbcManager.MeasureRoute(actor, path).complete;
}

void AddAttackOptions(const Context& context, std::vector<Option>& options)
{
	Actor* actor = context.actor;
	const bool animal = context.mind == Mind::Animal;
	const bool ranged = Shoots(actor);
	const Skill& skill = *context.skill;

	// A melee attacker takes a foe that it can get to in this turn
	std::vector<const Actor*> reach;
	if (!ranged) {
		for (const Actor* other : context.foes) {
			if (CanStrike(actor, other, context.movement > 0)) reach.push_back(other);
		}
	}

	for (Actor* other : context.foes) {
		// a clever actor does not hit again with a weapon that did nothing
		if (context.mind == Mind::High && WeaponIsUseless(actor, other)) continue;
		const int distance = static_cast<int>(Distance(actor->Pos, other->Pos));
		int score = 100 - distance / 20;
		if (!animal) {
			const float damage = ExpectedDamage(actor, other);
			score += skill.flat;
			score += static_cast<int>(damage * skill.damage);
			score += Wounds(other) * skill.wound; // wounded targets first
			if (Wounds(other) == 3 && damage >= 3) score += skill.kill; // a chance to kill
			if (LooksLikeCaster(other)) score += skill.caster; // casters first
			// a hit stops the spell of a target with the status "Casting" (docs/RULES.md, B19)
			if (context.mind >= Mind::Average && other->CastingSpell && other->CurrentActionState) score += static_cast<int>(HitChance(actor, other) * skill.stopSpell);
			if (other->GetGlobalID() == context.focus) score += skill.focus; // the group shares one target
			// a helpless target can wait while another one still fights
			if (other->Immobile() && context.foes.size() > 1) score -= skill.helpless;
		}
		const bool strikes = ranged ? CanStrike(actor, other, context.movement > 0) : std::find(reach.begin(), reach.end(), other) != reach.end();
		if (!ranged && !strikes) {
			score -= 40; // not this turn
			if (!reach.empty()) score /= 3;
		}
		Step step;
		step.kind = StepKind::Attack;
		step.target = other->GetGlobalID();
		options.push_back({ { step }, std::max(1, score), fmt::format("attack {}#{}", other->GetScriptName().c_str(), other->GetGlobalID()), false, false, Point(), 0, false, strikes });
	}
}

}
