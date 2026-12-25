/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef TACTICS_PLANNER_H
#define TACTICS_PLANNER_H

#include "exports.h"

namespace GemRB {

class Actor;

namespace Tactics {

	// True if the planner is on. It is off unless the environment variable GEMRB_PLANNER is 1.
	GEM_EXPORT bool Enabled();

	// True if the planner controls this actor in the running turn-based fight.
	GEM_EXPORT bool Handles(const Actor* actor);

	// True if the actor is on turn and has no plan yet
	GEM_EXPORT bool Waits(const Actor* actor);

	// Plans the turn of the actor at the start of its turn. The script step of the actor calls it.
	GEM_EXPORT void Update(Actor* actor);

	// Ends the turn when nothing is left to do. Call it each tick for the actor on turn.
	GEM_EXPORT void Watch(Actor* actor);

	// Drops all memory of the fight. Call it when a fight ends.
	GEM_EXPORT void Reset();
}

}

#endif
