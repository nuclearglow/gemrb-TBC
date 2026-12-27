/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// The script of an enemy keeps its story actions. The planner decides the combat actions.

#ifndef TACTICS_SCRIPTFILTER_H
#define TACTICS_SCRIPTFILTER_H

#include "exports.h"

namespace GemRB {

class Action;
class Actor;
class Scriptable;

namespace Tactics {

	// True one time in each turn: the script of the actor runs now and its combat actions are dropped.
	GEM_EXPORT bool StartScript(Actor* actor);
	GEM_EXPORT void EndScript();

	// True if this action must not go into the queue.
	GEM_EXPORT bool DropsAction(const Scriptable* sender, const Action* action);

	// Stops the actor, but keeps a story action that still runs or waits
	void StopCombatOrder(Actor* actor);

	// A new fight: the scripts run again from round 1
	void ForgetScripts();
}

}

#endif
