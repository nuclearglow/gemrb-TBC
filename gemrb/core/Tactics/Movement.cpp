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
#include "Inventory.h"
#include "Knowledge.h"
#include "Map.h"
#include "TurnBasedCombatManager.h"

#include "Scriptable/Actor.h"

#include <algorithm>
#include <cmath>

namespace GemRB::Tactics {

namespace {

	constexpr int REACH = 32; // melee reach between two creatures, in pixels
	constexpr int STEP_BACK = 140;
	constexpr int RETREAT = 260;

	// The foes with a melee weapon next to the actor
	std::vector<const Actor*> Threats(const Context& context)
	{
		std::vector<const Actor*> threats;
		for (const Actor* foe : context.foes) {
			if (!Shoots(foe) && !foe->Immobile() && PersonalDistance(context.actor, foe) <= REACH) threats.push_back(foe);
		}
		return threats;
	}

	// True if a threat gets a free attack when the actor steps away (docs/RULES.md, B33)
	bool Punished(const Context& context, const std::vector<const Actor*>& threats)
	{
		return std::any_of(threats.begin(), threats.end(), [&](const Actor* foe) { return core->tbcManager.CanMakeOpportunityAttack(foe, context.actor); });
	}

	// True if a shot or a spell gives a free attack (docs/RULES.md, B85, B115). The test of the engine.
	bool Provoked(const Context& context)
	{
		return core->tbcManager.ActionsProvoke() && std::any_of(context.foes.begin(), context.foes.end(), [&](Actor* foe) {
			       return core->tbcManager.ReadyForOpportunityAttack(foe, context.actor) && WithinPersonalRange(foe, context.actor, foe->GetWeaponRange(false));
		       });
	}

	bool HasMeleeWeapon(const Actor* actor)
	{
		const int first = Inventory::GetWeaponSlot();
		for (int slot = first; slot < first + 4; slot++) {
			const CREItem* item = actor->inventory.GetSlotItem(slot);
			if (item && !(item->Flags & IE_INV_ITEM_BOW)) return true;
		}
		return false;
	}

	// A free place at the distance from the actor, away from the nearest foe
	bool PlaceAway(const Context& context, int distance, Point& place)
	{
		Actor* actor = context.actor;
		const Actor* threat = nullptr;
		for (const Actor* foe : context.foes) {
			if (!threat || Distance(actor->Pos, foe->Pos) < Distance(actor->Pos, threat->Pos)) threat = foe;
		}
		if (!threat || context.movement < distance) return false;
		Map* area = context.area;
		area->ClearSearchMapFor(actor);
		bool found = false;
		const double away = std::atan2(actor->Pos.y - threat->Pos.y, actor->Pos.x - threat->Pos.x);
		for (int turn : { 0, 45, -45, 90, -90 }) {
			const double angle = away + turn * M_PI / 180;
			const Point goal(actor->Pos.x + static_cast<int>(distance * std::cos(angle)), actor->Pos.y + static_cast<int>(distance * std::sin(angle)));
			if (goal.x < 0 || goal.y < 0 || InOwnCloud(context, goal) || !(area->GetBlockedInRadius(goal, actor->circleSize) & PathMapFlags::PASSABLE)) continue;
			if (!area->FindPath(actor->Pos, goal, actor->circleSize, 0, 0, actor)) continue;
			place = goal;
			found = true;
			break;
		}
		area->BlockSearchMapFor(actor);
		return found;
	}

}

void ChooseWeapon(const Context& context)
{
	Actor* actor = context.actor;
	if (context.mind == Mind::Animal || context.foes.empty() || !core->tbcManager.HasFreeAction()) return;
	int nearest = -1;
	for (const Actor* foe : context.foes) {
		const int distance = static_cast<int>(PersonalDistance(actor, foe));
		if (nearest < 0 || distance < nearest) nearest = distance;
	}
	int wanted = 0;
	// without a melee weapon the change gives only the fists
	if (Shoots(actor) && (Provoked(context) || !Threats(context).empty()) && HasMeleeWeapon(actor)) wanted = EQUIP_MELEE;
	if (!Shoots(actor) && nearest > context.movement + REACH) wanted = EQUIP_RANGED;
	if (!wanted) return;
	const int before = actor->inventory.GetEquippedSlot();
	actor->inventory.EquipBestWeapon(wanted);
	if (actor->inventory.GetEquippedSlot() == before) return;
	// a change of the weapon is a quick action (docs/RULES.md, B29)
	core->tbcManager.SpendFreeAction(actor);
	if (TBXEnabled()) TBXLog(fmt::format("PLAN {} weapon {}", TBXActor(actor), wanted == EQUIP_MELEE ? "melee" : "ranged"));
}

void AdjustForMovement(const Context& context, std::vector<Option>& options)
{
	if (context.mind < Mind::Average) return;
	const std::vector<const Actor*> threats = Threats(context);
	const bool provoked = Provoked(context);
	const bool danger = provoked || !threats.empty();
	// a slow spell is lost when a hit comes before the end of the round
	for (Option& option : options) {
		if (option.slow) option.score = option.score * (danger ? 3 : 7) / 10;
	}
	if (!danger) return;

	const bool punished = Punished(context, threats);
	Step back;
	back.kind = StepKind::Move;
	const bool placed = PlaceAway(context, STEP_BACK, back.point);
	// out of the reach of all foes
	const bool safe = placed && std::none_of(context.foes.begin(), context.foes.end(), [&](const Actor* foe) { return Distance(foe->Pos, back.point) < REACH * 2; });
	const bool shoots = Shoots(context.actor);

	for (Option& option : options) {
		const Step& main = option.steps.back();
		const bool casts = main.kind == StepKind::Cast || main.kind == StepKind::CastPoint;
		const bool shot = main.kind == StepKind::Attack && shoots;
		const bool away = placed && !InOwnArea(option, back.point);
		const bool distant = (casts || main.kind == StepKind::ItemPoint || shot) && main.target != context.actor->GetGlobalID();
		if (option.spell && provoked) {
			// A hit of a free attack stops the spell, a hit during a walk does not: walk first.
			if (safe && away && !option.slow) {
				option.steps.insert(option.steps.begin(), back);
				option.score = option.score * 9 / 10;
			} else {
				option.score /= 2;
			}
		} else if (shot && provoked) {
			// the shot costs a free attack: something else is better
			option.score = option.score * 6 / 10;
		} else if (distant && away && !punished && !option.slow) {
			option.steps.insert(option.steps.begin(), back);
			option.score += 15;
		} else if (main.kind == StepKind::Attack && !shoots && punished) {
			// a walk to another target gives the threat a free attack
			const bool stays = std::any_of(threats.begin(), threats.end(), [&](const Actor* foe) { return foe->GetGlobalID() == main.target; });
			if (!stays) option.score -= 30;
		}
	}
}

bool FindRetreat(const Context& context, Step& step)
{
	const Actor* actor = context.actor;
	const int hp = actor->GetStat(IE_HITPOINTS);
	const int maxHP = actor->GetStat(IE_MAXHITPOINTS);
	// Only a creature that is badly hurt and has friends to run to. An animal runs also alone.
	if (hp * 4 > maxHP || (context.mind != Mind::Animal && context.allies.size() < 3)) return false;
	const std::vector<const Actor*> threats = Threats(context);
	if (threats.empty() && (context.mind == Mind::Animal || !Shoots(actor))) return false;
	step = Step();
	step.kind = StepKind::Move;
	return PlaceAway(context, RETREAT, step.point) || PlaceAway(context, STEP_BACK, step.point);
}

}
