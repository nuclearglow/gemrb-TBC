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
#include "Knowledge.h"

#include "Scriptable/Actor.h"

#include <algorithm>

namespace GemRB::Tactics {

namespace {

	constexpr int GUARD_RANGE = 90; // a foe this near to a friendly caster is a danger to it, in pixels

	ScriptID focus = 0;

	bool HasSpells(const Actor* actor)
	{
		const Spellbook& book = actor->spellbook;
		return book.GetMemorizedSpellsCount(IE_SPELL_TYPE_PRIEST, false) || book.GetMemorizedSpellsCount(IE_SPELL_TYPE_WIZARD, false);
	}

	// What the side gains when this foe falls: a high value for a hurt one, a caster and one that many reach
	int Worth(const Context& context, const Actor* foe)
	{
		int worth = 100 + Wounds(foe) * 40 + (3 - Armour(foe)) * 10;
		if (LooksLikeCaster(foe)) worth += 60;
		for (const Actor* ally : context.allies) {
			if (Distance(ally->Pos, foe->Pos) < 300) worth += 15;
		}
		return worth;
	}

}

void ForgetFocus()
{
	focus = 0;
}

ScriptID FocusTarget(const Context& context)
{
	const Actor* current = nullptr;
	const Actor* best = nullptr;
	int bestWorth = 0;
	for (const Actor* foe : context.foes) {
		const int worth = Worth(context, foe);
		if (foe->GetGlobalID() == focus && !foe->Immobile()) current = foe;
		if (worth > bestWorth) {
			bestWorth = worth;
			best = foe;
		}
	}
	// a new target only if it is much better
	if (current && bestWorth * 2 < Worth(context, current) * 3) return focus;
	// only a creature that can think picks the target
	if (context.mind >= Mind::Average && best) focus = best->GetGlobalID();
	return current ? current->GetGlobalID() : focus;
}

void AdjustForGroup(const Context& context, std::vector<Option>& options)
{
	if (context.mind == Mind::Animal || HasSpells(context.actor)) return;
	for (const Actor* ally : context.allies) {
		if (ally == context.actor || !HasSpells(ally)) continue;
		for (const Actor* foe : context.foes) {
			if (Distance(ally->Pos, foe->Pos) > GUARD_RANGE) continue;
			for (Option& option : options) {
				const Step& main = option.steps.back();
				if (main.kind == StepKind::Attack && main.target == foe->GetGlobalID()) option.score += context.skill->guard;
			}
		}
	}
}

}
