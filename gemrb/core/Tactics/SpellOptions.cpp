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
#include "GameData.h"
#include "Interface.h"
#include "Inventory.h"
#include "Item.h"
#include "Knowledge.h"
#include "Map.h"
#include "Projectile.h"
#include "Spell.h"
#include "SpellFacts.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GSUtils.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace GemRB::Tactics {

namespace {

	bool HasStatus(const Actor* actor)
	{
		return actor->Immobile() || (actor->GetStat(IE_STATE_ID) & (STATE_CANTMOVE | STATE_FEEBLE | STATE_HELPLESS | STATE_SLEEP | STATE_STUNNED | STATE_PANIC | STATE_CONFUSED)) || actor->GetStat(IE_HELD);
	}

	// A magic effect that everybody can see on a creature
	bool ShowsMagic(const Actor* actor)
	{
		return actor->GetStat(IE_STATE_ID) & (STATE_HASTED | STATE_BLUR | STATE_MIRROR | STATE_INVISIBLE | STATE_BLESS);
	}

	// The distance on the ground, as in WithinRange
	bool Within(const Point& a, const Point& b, int feet)
	{
		return Distance(a, b) <= Feet2Pixels(feet, AngleFromPoints(a, b));
	}

	// True if the area of the spell on the point includes the creature
	bool InArea(const SpellFacts& facts, const Point& caster, const Point& center, const Point& pos)
	{
		const int feet = facts.radius / 16;
		if (!facts.cone) return Within(pos, center, feet);
		if (pos == caster || !Within(pos, caster, feet)) return false;
		const double aim = std::atan2(center.y - caster.y, center.x - caster.x);
		const double at = std::atan2(pos.y - caster.y, pos.x - caster.x);
		return std::fabs(std::remainder(at - aim, 2 * M_PI)) <= facts.degrees * M_PI / 360;
	}

	// True if the harmful area does nothing to this creature of the own side, for example a web to a spider
	bool IsSafe(const SpellFacts& facts, const Context& context, const Actor* ally)
	{
		static EffectRef opcodeImmunity = { "Protection:Opcode", -1 };
		static EffectRef spellImmunity = { "Protection:Spell", -1 };
		if (ally == context.actor && facts.sparesCaster) return true;
		if (ally->ImmuneToProjectile(facts.projectile)) return true;
		if (!facts.source.IsEmpty() && ally->fxqueue.HasEffectWithResource(spellImmunity, facts.source)) return true;
		return !facts.harms.empty() && std::all_of(facts.harms.begin(), facts.harms.end(), [ally](ieDword opcode) {
			return ally->fxqueue.HasEffectWithParam(opcodeImmunity, opcode);
		});
	}

	// The distance from the center at which the caster is out of its own area, in feet. 0: each place is safe.
	int KeepOut(const SpellFacts& facts, const Context& context)
	{
		const bool harms = facts.purpose == Purpose::Damage || facts.purpose == Purpose::Disable || facts.purpose == Purpose::Debuff;
		if (!harms || !facts.radius || facts.onSelf || facts.sparesAllies || facts.alliesOnly || IsSafe(facts, context, context.actor)) return 0;
		return facts.radius / 16 + 1;
	}

	// The center of the area for a target. The caster must not stand in its own area when it casts.
	// range: of the spell, in pixels. False: there is no such place.
	bool FindCenter(const Context& context, const SpellFacts& facts, int keepOut, float range, const Actor* target, Point& center)
	{
		Actor* caster = context.actor;
		const Point& pos = caster->Pos;
		center = target->Pos;
		if (!keepOut) return true;
		if (PersonalDistance(center, caster) > range || !context.area->IsVisibleLOS(pos, center)) {
			// The caster walks first, up to the range of the spell. The end of the route can be before this place.
			if (range < Feet2Pixels(keepOut + 1, AngleFromPoints(pos, center))) return false;
			const Path path = TurnBasedCombatManager::FindRoute(caster, center, static_cast<int>(range));
			return path && !Within(path.nodes.back().point, center, keepOut);
		}
		if (!Within(pos, center, keepOut)) return true;
		const double distance = Distance(pos, center);
		if (!facts.onPoint || distance < 1) return false;
		// a place behind the target, so that the edge of the area is in front of the caster
		const double part = Feet2Pixels(keepOut + 1, AngleFromPoints(pos, center)) / distance;
		center = Point(pos.x + static_cast<int>((center.x - pos.x) * part), pos.y + static_cast<int>((center.y - pos.y) * part));
		return InArea(facts, pos, center, target->Pos) && PersonalDistance(center, caster) <= range && context.area->IsVisibleLOS(pos, center);
	}

	// What the spell is worth on one creature of the other side
	int HarmValue(const SpellFacts& facts, const ResRef& resref, const Context& context, const Actor* foe)
	{
		int value = 0;
		if (foe->fxqueue.HasSource(resref)) return 0; // the spell is on the target
		switch (facts.purpose) {
			case Purpose::Damage:
				value = facts.damage ? 40 + facts.damage * 10 : 40 + facts.level * 30;
				break;
			case Purpose::Disable:
				if (HasStatus(foe)) return 0;
				value = 110 + facts.level * 15;
				break;
			case Purpose::Debuff:
				if (facts.dispels && !ShowsMagic(foe)) return 0;
				value = 50 + facts.level * 15;
				break;
			default:
				return 0;
		}
		if (foe->GetGlobalID() == context.focus) value += context.skill->focusSpell;
		if (context.mind == Mind::High) {
			// the caster learns from the spells that did not work
			if (facts.purpose == Purpose::Damage && DamageIsUseless(foe, facts.damageType)) return 0;
			value /= 1 + TimesResisted(foe);
		}
		return value;
	}

	// What the spell is worth on one creature of the own side
	int HelpValue(const SpellFacts& facts, const ResRef& resref, const Context& context, const Actor* ally)
	{
		if (facts.purpose == Purpose::Heal) {
			const int hp = ally->GetStat(IE_HITPOINTS);
			const int maxHP = ally->GetStat(IE_MAXHITPOINTS);
			if (hp * 2 > maxHP) return 0;
			const int healed = std::min(maxHP - hp, facts.damage ? facts.damage : 8 * facts.level);
			return 60 + healed * 12;
		}
		if (facts.purpose != Purpose::Buff || ally->fxqueue.HasSource(resref)) return 0;
		const int value = 50 + facts.level * 15;
		// a protection has more worth at the start of a fight
		return context.round <= 2 ? value + 30 : value / 2;
	}

	// The value of an area spell on a point: enemies gain, allies cost twice (docs/RULES.md, rule of the module)
	int AreaValue(const SpellFacts& facts, const ResRef& resref, const Context& context, const Point& center)
	{
		int gain = 0;
		int loss = 0;
		const bool helps = facts.purpose == Purpose::Buff || facts.purpose == Purpose::Heal;
		for (const Actor* foe : context.foes) {
			if (helps || facts.alliesOnly || !InArea(facts, context.actor->Pos, center, foe->Pos)) continue;
			gain += HarmValue(facts, resref, context, foe);
		}
		for (const Actor* ally : context.allies) {
			if (!InArea(facts, context.actor->Pos, center, ally->Pos)) continue;
			if (!helps && IsSafe(facts, context, ally)) continue;
			if (helps) {
				if (!facts.sparesAllies) gain += HelpValue(facts, resref, context, ally);
			} else if (!facts.sparesAllies && !facts.alliesOnly) {
				loss += HarmValue(facts, resref, context, ally) + 40;
			}
		}
		// only a clever caster counts the harm to its friends in full
		return gain - (context.mind == Mind::High ? 2 * loss : loss);
	}

	// True if the caster can cast at the place in this turn
	bool Reaches(const Context& context, const ResRef& resref, const Point& place)
	{
		Actor* caster = context.actor;
		if (Distance(caster->Pos, place) < 1) return true;
		const float range = static_cast<float>(GetSpellDistance(resref, caster, place));
		// a spell of a full round does not follow a walk (the rule for the party)
		if (SpellTakesRound(resref, caster)) return PersonalDistance(place, caster) <= range;
		// the way around obstacles is longer than the straight line
		return PersonalDistance(place, caster) <= range + context.movement * 0.7f;
	}

	// One line in the fight log for each spell: what the planner knows about it
	void LogSpell(const ResRef& resref, const SpellFacts& facts)
	{
		static std::set<ResRef> logged;
		if (!TBXEnabled() || !logged.insert(resref).second) return;
		const Spell* spl = gamedata->GetSpell(resref, true);
		if (!spl) return;
		std::string opcodes;
		for (const SPLExtHeader& header : spl->ext_headers) {
			opcodes += fmt::format(" [{} {}:", header.Target, header.ProjectileAnimation);
			for (const Effect& fx : header.features) opcodes += fmt::format(" {}>{}", fx.Opcode, fx.Target);
			opcodes += "]";
			break;
		}
		TBXLog(fmt::format("SPELL {} '{}' purpose={} damage={} radius={} spares={} allies={}{}", resref, fmt::WideToChar { core->GetString(spl->SpellName) }, static_cast<int>(facts.purpose), facts.damage, facts.radius, facts.sparesAllies, facts.alliesOnly, opcodes));
		gamedata->FreeSpell(spl, resref, false);
	}

	void AddSpell(const Context& context, const ResRef& resref, std::vector<Option>& options)
	{
		Actor* caster = context.actor;
		const Spell* spl = gamedata->GetSpell(resref, true);
		if (!spl) return;
		const bool silenced = caster->IsSilencedFor(spl);
		const bool provokes = spl->SpellType == IE_SPL_WIZARD || spl->SpellType == IE_SPL_PRIEST;
		gamedata->FreeSpell(spl, resref, false);
		if (silenced) return;

		const SpellFacts facts = ReadSpell(caster, resref);
		LogSpell(resref, facts);
		if (facts.purpose == Purpose::Unknown) {
			if (TBXEnabled()) TBXLog(fmt::format("SPELL-UNKNOWN {}", resref));
			return;
		}
		// a clever caster does not use a strong spell for a small gain
		const int cost = context.mind >= Mind::Average ? facts.level * 3 : 0;
		const int keepOut = KeepOut(facts, context);
		const bool helps = facts.purpose == Purpose::Buff || facts.purpose == Purpose::Heal;
		const bool harms = !helps && facts.purpose != Purpose::Summon;
		Point center;
		auto add = [&](StepKind kind, const Actor* target, const Point& point, int value) {
			if (value <= cost) return;
			Step step;
			step.kind = kind;
			step.resref = resref;
			if (kind == StepKind::Cast) step.target = target->GetGlobalID();
			step.point = point;
			options.push_back({ { step }, value - cost, fmt::format("cast {} on {}", resref, target ? target->GetScriptName().c_str() : "a place"), provokes, facts.slow, center, keepOut, false, harms });
		};

		if (facts.purpose == Purpose::Summon) {
			const int value = (context.round <= 3 ? 150 : 90) + facts.level * 30;
			if (facts.onPoint) {
				add(StepKind::CastPoint, nullptr, caster->Pos, value);
			} else {
				add(StepKind::Cast, caster, Point(), value);
			}
			return;
		}
		if (facts.onSelf) {
			const int value = facts.radius ? AreaValue(facts, resref, context, caster->Pos) : HelpValue(facts, resref, context, caster);
			add(StepKind::Cast, caster, Point(), value);
			return;
		}
		const std::vector<Actor*>& targets = helps ? context.allies : context.foes;
		for (const Actor* target : targets) {
			if (!Reaches(context, resref, target->Pos)) continue;
			if (target != caster && target->Untargetable(resref, caster)) continue;
			if (!FindCenter(context, facts, keepOut, static_cast<float>(GetSpellDistance(resref, caster, target->Pos)), target, center)) continue;
			const int value = facts.radius ? AreaValue(facts, resref, context, center) : (helps ? HelpValue(facts, resref, context, target) : HarmValue(facts, resref, context, target));
			if (facts.onPoint) {
				add(StepKind::CastPoint, nullptr, center, value);
			} else {
				add(StepKind::Cast, target, Point(), value);
			}
		}
	}

}

namespace {

	constexpr ieWord POTION = 9; // item type
	constexpr ieWord SCROLL = 11;
	constexpr ieWord WAND = 35;

	// Calls use for each ability of an item that has a charge: items in the bag and worn items
	template<typename F>
	void ForEachItemUse(const Actor* actor, F use)
	{
		const Inventory& inventory = actor->inventory;
		for (int slot = 0; slot < inventory.GetSlotCount(); slot++) {
			const CREItem* item = inventory.GetSlotItem(slot);
			if (!item) continue;
			const Item* itm = gamedata->GetItem(item->ItemResRef, true);
			if (!itm) continue;
			for (size_t index = 0; index < itm->extHeaders.size(); index++) {
				const ITMExtHeader& header = itm->extHeaders[index];
				if (header.Location != ITEM_LOC_EQUIPMENT) continue;
				if (header.Charges && index < CHARGE_COUNTERS && !item->Usages[index]) continue;
				use(item->ItemResRef, slot, static_cast<int>(index), header, itm->ItemType);
			}
			gamedata->FreeItem(itm, item->ItemResRef, false);
		}
	}

	// An animal does not drink potions. A feebleminded creature can (docs/RULES.md, B548).
	bool CanDrink(const Context& context)
	{
		return context.mind != Mind::Animal || context.actor->IsFeebleminded();
	}

	// What a potion is worth to the actor now
	int PotionValue(const Context& context, const ResRef& resref, const ITMExtHeader& header)
	{
		const Actor* actor = context.actor;
		const SpellFacts facts = ReadItemUse(header, true);
		const int hp = actor->GetStat(IE_HITPOINTS);
		const int maxHP = actor->GetStat(IE_MAXHITPOINTS);
		if (facts.purpose == Purpose::Heal && hp * 2 <= maxHP) return (hp * 4 <= maxHP ? 280 : 200) + facts.damage;
		if (facts.purpose == Purpose::Buff && context.round <= 2 && !context.foes.empty() && !actor->fxqueue.HasSource(resref)) return 100;
		return 0;
	}
}

void AddItemOptions(const Context& context, std::vector<Option>& options)
{
	Actor* actor = context.actor;
	const auto quickItems = core->tbcManager.rules.quickItems;
	const bool quickAll = quickItems == TurnRules::QuickItems::All;
	ForEachItemUse(actor, [&](const ResRef& resref, int slot, int index, const ITMExtHeader& header, ieWord type) {
		if (type == POTION) {
			if (quickItems != TurnRules::QuickItems::None || !CanDrink(context)) return; // a potion is a quick action
			const int value = PotionValue(context, resref, header);
			if (!value) return;
			Step step;
			step.kind = StepKind::Item;
			step.target = actor->GetGlobalID();
			step.slot = slot;
			step.header = index;
			options.push_back({ { step }, value, fmt::format("drink {}", resref), false, false, Point(), 0, true });
			return;
		}
		if (actor->IsFeebleminded()) return;
		const bool quick = quickAll && (type == WAND || type == SCROLL);
		if (quick && !core->tbcManager.HasFreeAction()) return;
		const bool provokes = type == WAND || type == SCROLL;
		const SpellFacts facts = ReadItemUse(header, false);
		const bool helps = facts.purpose == Purpose::Buff || facts.purpose == Purpose::Heal;
		const bool harms = !helps && facts.purpose != Purpose::Summon;
		const int keepOut = KeepOut(facts, context);
		Point center;
		auto add = [&](StepKind kind, const Actor* target, const Point& point, int value) {
			if (value <= 10) return; // keep the charge
			Step step;
			step.kind = kind;
			step.slot = slot;
			step.header = index;
			step.quick = quick;
			if (target) step.target = target->GetGlobalID();
			step.point = point;
			options.push_back({ { step }, value - 10, fmt::format("use {} on {}", resref, target ? target->GetScriptName().c_str() : "a place"), provokes, facts.slow, center, keepOut, false, harms });
		};
		if (facts.purpose == Purpose::Unknown) return;
		if (facts.purpose == Purpose::Summon) {
			add(facts.onPoint ? StepKind::ItemPoint : StepKind::Item, facts.onPoint ? nullptr : actor, actor->Pos, context.round <= 3 ? 240 : 180);
			return;
		}
		if (facts.onSelf) {
			add(StepKind::Item, actor, Point(), facts.radius ? AreaValue(facts, resref, context, actor->Pos) : HelpValue(facts, resref, context, actor));
			return;
		}
		for (const Actor* target : helps ? context.allies : context.foes) {
			const float range = static_cast<float>(GetItemDistance(resref, index, AngleFromPoints(actor->Pos, target->Pos)));
			if (PersonalDistance(target->Pos, actor) > range + context.movement * 0.7f) continue;
			if (!FindCenter(context, facts, keepOut, range, target, center)) continue;
			const int value = facts.radius ? AreaValue(facts, resref, context, center) : (helps ? HelpValue(facts, resref, context, target) : HarmValue(facts, resref, context, target));
			add(facts.onPoint ? StepKind::ItemPoint : StepKind::Item, facts.onPoint ? nullptr : target, center, value);
		}
	});
}

bool InOwnArea(const Option& option, const Point& pos)
{
	return option.keepOut && Within(pos, option.center, option.keepOut);
}

void FindOwnClouds(Context& context)
{
	context.clouds.clear();
	if (!context.area) return;
	proIterator iter;
	size_t count = context.area->GetProjectileCount(iter);
	while (count--) {
		const Projectile* pro = context.area->GetNextProjectile(iter++);
		if (!pro || pro->GetCaster() != context.actor->GetGlobalID() || !pro->IsCloud()) continue;
		const int keepOut = KeepOut(ReadCloud(*pro), context);
		if (keepOut) context.clouds.push_back({ pro->GetPos(), keepOut });
	}
}

bool InOwnCloud(const Context& context, const Point& pos)
{
	return std::any_of(context.clouds.begin(), context.clouds.end(), [&pos](const Cloud& cloud) { return Within(pos, cloud.center, cloud.keepOut); });
}

namespace {

	// The place where the actor stands after the walk of a step. The same routes as the orders of the engine.
	// arrives: the step is possible from this place
	Point StopPlace(const Context& context, const Step& step, bool& arrives)
	{
		arrives = false;
		Actor* actor = context.actor;
		const Actor* target = step.target ? context.area->GetActorByGlobalID(step.target) : nullptr;
		arrives = target == actor;
		if (arrives || (step.target && !target)) return actor->Pos;
		const Point goal = target ? target->Pos : step.point;
		const float_t angle = AngleFromPoints(actor->Pos, goal);
		float distance = 0; // from which the step is possible, in pixels
		GoalRange range;
		switch (step.kind) {
			case StepKind::Attack:
				{
					bool leftOrRight = false;
					if (!target || !actor->GetWeapon(leftOrRight)) return actor->Pos;
					const unsigned int feet = actor->GetWeaponRange(leftOrRight, target);
					distance = Feet2Pixels(feet, angle);
					range = GetAttackGoalRange(feet, actor, target);
					break;
				}
			case StepKind::Cast:
			case StepKind::CastPoint:
				distance = GetSpellDistance(step.resref, actor, goal);
				if (target) range = GetSpellGoalRange(step.resref, actor, target);
				break;
			case StepKind::Item:
			case StepKind::ItemPoint:
				{
					const CREItem* item = actor->inventory.GetSlotItem(step.slot);
					if (!item) return actor->Pos;
					distance = GetItemDistance(item->ItemResRef, step.header, angle);
					if (target) range = GetItemGoalRange(item->ItemResRef, step.header, actor, target);
					break;
				}
			case StepKind::Move:
				break;
		}
		const float apart = target ? PersonalDistance(target, actor) : PersonalDistance(goal, actor);
		arrives = step.kind != StepKind::Move && apart <= distance && context.area->IsVisibleLOS(actor->Pos, goal);
		if (arrives) return actor->Pos;
		const Path path = TurnBasedCombatManager::FindRoute(actor, goal, static_cast<int>(distance), range);
		if (!path) return actor->Pos;
		const auto route = core->tbcManager.MeasureRoute(actor, path);
		arrives = route.complete;
		return route.stop;
	}

	Point StopPlace(const Context& context, const Step& step)
	{
		bool arrives = false;
		return StopPlace(context, step, arrives);
	}
}

bool EndsInOwnCloud(const Context& context, const Step& step)
{
	if (context.clouds.empty()) return false;
	const Point place = StopPlace(context, step);
	// an actor that does not walk stays where it is
	return place != context.actor->Pos && InOwnCloud(context, place);
}

bool StaysInPlace(const Context& context, const Step& step)
{
	return StopPlace(context, step) == context.actor->Pos;
}

namespace {

	constexpr ieDword MAGE = 1; // class numbers (class.ids)
	constexpr ieDword SORCERER = 19;

	// True if the spell or the item harms a foe in this turn
	bool HarmsNow(const Context& context, const Option& option)
	{
		const Step& main = option.steps.back();
		if (!option.strikes || main.kind == StepKind::Attack) return false;
		bool arrives = false;
		const Point place = StopPlace(context, main, arrives);
		// a spell of a full round does not follow a walk
		return arrives && (!option.slow || place == context.actor->Pos);
	}
}

void AdjustForReach(const Context& context, std::vector<Option>& options)
{
	int best = 0;
	for (const Option& option : options) {
		if (!option.strikes || option.score <= best) continue;
		if (option.steps.back().kind != StepKind::Attack && !HarmsNow(context, option)) continue;
		best = option.score;
	}
	if (!best) return;
	for (Option& option : options) {
		// half: too low for the choice between options that are near the best score
		if (option.steps.back().kind == StepKind::Attack && !option.strikes) option.score = std::min(option.score, best / 2);
	}
}

void PreferSpells(const Context& context, std::vector<Option>& options)
{
	const ieDword active = context.actor->GetActiveClass();
	if (active != MAGE && active != SORCERER) return;
	// a quick item leaves the action of the turn for the weapon
	const bool harms = std::any_of(options.begin(), options.end(), [&context](const Option& option) { return !option.steps.back().quick && HarmsNow(context, option); });
	if (!harms) return;
	options.erase(std::remove_if(options.begin(), options.end(), [](const Option& option) { return option.steps.back().kind == StepKind::Attack; }), options.end());
}

bool FindQuickStep(const Context& context, Step& step)
{
	Actor* actor = context.actor;
	if (!CanDrink(context) || !core->tbcManager.HasFreeAction()) return false;
	if (core->tbcManager.rules.quickItems == TurnRules::QuickItems::None) return false;
	int best = 0;
	ForEachItemUse(actor, [&](const ResRef& resref, int slot, int index, const ITMExtHeader& header, ieWord type) {
		if (type != POTION) return;
		const int value = PotionValue(context, resref, header);
		if (value <= best) return;
		best = value;
		step = Step();
		step.kind = StepKind::Item;
		step.target = actor->GetGlobalID();
		step.slot = slot;
		step.header = index;
		step.quick = true;
	});
	return best > 0;
}

void AddSpellOptions(const Context& context, std::vector<Option>& options)
{
	const Actor* caster = context.actor;
	if (caster->GetStat(IE_CASTERHOLD) || (caster->GetStat(IE_STATE_ID) & STATE_PANIC)) return;
	if (caster->IsFeebleminded()) return;

	std::set<ResRef> seen;
	const Spellbook& book = caster->spellbook;
	for (int type = 0; type < NUM_SPELLTYPES; type++) {
		for (unsigned int level = 0; level < book.GetSpellLevelCount(type); level++) {
			const unsigned int count = book.GetMemorizedSpellsCount(type, level, false);
			for (unsigned int index = 0; index < count; index++) {
				const CREMemorizedSpell* spell = book.GetMemorizedSpell(type, level, index);
				// flags 0: the spell is used
				if (!spell || !spell->Flags || !seen.insert(spell->SpellResRef).second) continue;
				AddSpell(context, spell->SpellResRef, options);
			}
		}
	}
}

}
