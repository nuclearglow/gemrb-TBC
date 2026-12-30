/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "TurnRules.h"

namespace GemRB {

template<typename T>
static void ReadRule(const variables_t& options, const StringView& name, T last, T& rule)
{
	const int32_t value = options.Get(name, static_cast<int32_t>(rule));
	if (value >= 0 && value <= static_cast<int32_t>(last)) {
		rule = static_cast<T>(value);
	}
}

TurnRules TurnRules::Read(const variables_t& options)
{
	TurnRules rules;
	ReadRule(options, "TB Opportunity Attacks", FreeAttacks::All, rules.freeAttacks);
	ReadRule(options, "TB Turn Order", Order::EachRound, rules.order);
	ReadRule(options, "TB Spell Hit", SpellHit::Roll, rules.spellHit);
	ReadRule(options, "TB Quick Items", QuickItems::All, rules.quickItems);
	ReadRule(options, "TB Free Backpack", true, rules.freeBackpack);
	ReadRule(options, "TB Enemy Skill", EnemySkill::Ruthless, rules.enemySkill);
	return rules;
}

}
