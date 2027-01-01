/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// An option is one way to use a turn: a list of steps with a score.

#ifndef TACTICS_OPTION_H
#define TACTICS_OPTION_H

#include "Geometry.h"
#include "Resource.h"

#include "Scriptable/Scriptable.h"

#include <string>
#include <vector>

namespace GemRB::Tactics {

enum class StepKind {
	Attack, // weapon attack on a creature
	Cast, // spell on a creature
	CastPoint, // spell on a point
	Item, // item on a creature
	ItemPoint, // item on a point
	Move // walk to a point
};

struct Step {
	StepKind kind = StepKind::Attack;
	ScriptID target = 0;
	Point point;
	ResRef resref; // spell
	int slot = 0; // item
	int header = 0; // item
	bool quick = false; // uses the quick action and not the action of the turn
};

struct Option {
	std::vector<Step> steps;
	int score = 0;
	std::string label; // for the fight log
	bool spell = false; // a wizard or priest spell: enemies in reach get a free attack first
	bool slow = false; // it takes effect at the end of the round, and a hit stops it
	Point center; // of an area spell
	int keepOut = 0; // the area also hits the caster at this distance from the center, in feet
	bool potion = false; // the actor drinks with the action of the turn (option "Quick items: None")
	bool strikes = false; // it reaches a foe in this turn
};

}

#endif
