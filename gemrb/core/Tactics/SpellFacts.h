/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// What the planner knows about a spell. It reads this from the spell file.

#ifndef TACTICS_SPELLFACTS_H
#define TACTICS_SPELLFACTS_H

#include "ie_types.h"

#include "Resource.h"

namespace GemRB {

class Actor;
class ITMExtHeader;

namespace Tactics {

	enum class Purpose {
		Unknown,
		Damage,
		Disable, // the target loses turns or control
		Debuff,
		Heal,
		Buff,
		Summon
	};

	struct SpellFacts {
		Purpose purpose = Purpose::Unknown;
		int level = 1;
		int damage = 0; // average damage or healing, 0: no dice
		unsigned int damageType = 0;
		bool onSelf = false; // the target is the caster
		bool onPoint = false; // the target is a point
		int radius = 0; // of an area spell, in pixels
		bool sparesAllies = false; // an area spell that hits only enemies
		bool alliesOnly = false; // an area spell that hits only allies
		bool cone = false; // the area starts at the caster and goes to the target
		bool dispels = false; // it only takes effects away
		bool slow = false; // a wizard or priest spell with a casting time of one round or more
	};

	SpellFacts ReadSpell(Actor* caster, const ResRef& resref);

	// Facts from one use of an item. A potion has its effects on the drinker.
	SpellFacts ReadItemUse(const ITMExtHeader& header, bool potion);
}

}

#endif
