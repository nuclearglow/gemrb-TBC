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
		return actor->Immobile() || (actor->GetStat(IE_STATE_ID) & (STATE_CANTMOVE | STATE_HELPLESS | STATE_SLEEP | STATE_STUNNED | STATE_PANIC | STATE_CONFUSED)) || actor->GetStat(IE_HELD);
	}

	// A magic effect that everybody can see on a creature
	bool ShowsMagic(const Actor* actor)
	{
		return actor->GetStat(IE_STATE_ID) & (STATE_HASTED | STATE_BLUR | STATE_MIRROR | STATE_INVISIBLE | STATE_BLESS);
	}

	// True if the area of the spell on the point includes the creature
	bool InArea(const SpellFacts& facts, const Point& caster, const Point& center, const Point& pos)
	{
		if (!facts.cone) return Distance(pos, center) <= facts.radius;
		if (Distance(caster, pos) > facts.radius || pos == caster) return false;
		const double aim = std::atan2(center.y - caster.y, center.x - caster.x);
		const double at = std::atan2(pos.y - caster.y, pos.x - caster.x);
		return std::fabs(std::remainder(at - aim, 2 * M_PI)) <= M_PI / 4;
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
		if (foe->GetGlobalID() == context.focus) value += 20;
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
			if (ally == context.actor && facts.cone) continue;
			if (!InArea(facts, context.actor->Pos, center, ally->Pos)) continue;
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
		auto add = [&](StepKind kind, const Actor* target, const Point& point, int value) {
			if (value <= cost) return;
			Step step;
			step.kind = kind;
			step.resref = resref;
			if (kind == StepKind::Cast) step.target = target->GetGlobalID();
			step.point = point;
			options.push_back({ { step }, value - cost, fmt::format("cast {} on {}", resref, target ? target->GetScriptName().c_str() : "a place"), provokes, facts.slow });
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
		const bool helps = facts.purpose == Purpose::Buff || facts.purpose == Purpose::Heal;
		const std::vector<Actor*>& targets = helps ? context.allies : context.foes;
		for (const Actor* target : targets) {
			if (!Reaches(context, resref, target->Pos)) continue;
			if (target != caster && target->Untargetable(resref, caster)) continue;
			const int value = facts.radius ? AreaValue(facts, resref, context, target->Pos) : (helps ? HelpValue(facts, resref, context, target) : HarmValue(facts, resref, context, target));
			if (facts.onPoint) {
				add(StepKind::CastPoint, nullptr, target->Pos, value);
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
			for (size_t index = 0; index < itm->ext_headers.size(); index++) {
				const ITMExtHeader& header = itm->ext_headers[index];
				if (header.Location != ITEM_LOC_EQUIPMENT) continue;
				if (header.Charges && index < CHARGE_COUNTERS && !item->Usages[index]) continue;
				use(item->ItemResRef, slot, static_cast<int>(index), header, itm->ItemType);
			}
			gamedata->FreeItem(itm, item->ItemResRef, false);
		}
	}

}

void AddItemOptions(const Context& context, std::vector<Option>& options)
{
	Actor* actor = context.actor;
	ForEachItemUse(actor, [&](const ResRef& resref, int slot, int index, const ITMExtHeader& header, ieWord type) {
		if (type == POTION) return; // a potion is a quick action
		const bool provokes = type == WAND || type == SCROLL;
		const SpellFacts facts = ReadItemUse(header, false);
		const bool helps = facts.purpose == Purpose::Buff || facts.purpose == Purpose::Heal;
		auto add = [&](StepKind kind, const Actor* target, const Point& point, int value) {
			if (value <= 10) return; // keep the charge
			Step step;
			step.kind = kind;
			step.slot = slot;
			step.header = index;
			if (target) step.target = target->GetGlobalID();
			step.point = point;
			options.push_back({ { step }, value - 10, fmt::format("use {} on {}", resref, target ? target->GetScriptName().c_str() : "a place"), provokes, facts.slow });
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
			const int value = facts.radius ? AreaValue(facts, resref, context, target->Pos) : (helps ? HelpValue(facts, resref, context, target) : HarmValue(facts, resref, context, target));
			add(facts.onPoint ? StepKind::ItemPoint : StepKind::Item, facts.onPoint ? nullptr : target, target->Pos, value);
		}
	});
}

bool FindQuickStep(const Context& context, Step& step)
{
	Actor* actor = context.actor;
	if (context.mind == Mind::Animal || !core->tbcManager.HasFreeAction()) return false;
	const bool hurt = actor->GetStat(IE_HITPOINTS) * 2 <= actor->GetStat(IE_MAXHITPOINTS);
	int best = 0;
	ForEachItemUse(actor, [&](const ResRef& resref, int slot, int index, const ITMExtHeader& header, ieWord type) {
		if (type != POTION) return;
		const SpellFacts facts = ReadItemUse(header, true);
		int value = 0;
		if (facts.purpose == Purpose::Heal && hurt) {
			value = 200 + facts.damage;
		} else if (facts.purpose == Purpose::Buff && context.round <= 2 && !context.foes.empty() && !actor->fxqueue.HasSource(resref)) {
			value = 100;
		}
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
