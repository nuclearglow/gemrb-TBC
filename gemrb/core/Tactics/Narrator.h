/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// Lines of the message log that tell the player what happens in a turn-based fight.

#ifndef TACTICS_NARRATOR_H
#define TACTICS_NARRATOR_H

#include "exports.h"
#include "ie_types.h"

#include "Strings/String.h"

namespace GemRB {

class Actor;
class Scriptable;

namespace Tactics {

	// True if the log lines of the module are on: tactics on and a turn-based fight.
	GEM_EXPORT bool Narrates();

	// One line about the actor. Nothing for a creature that the party does not see.
	GEM_EXPORT void Say(Actor* actor, const String& text);

	// True if the option "Enemy actions" hides what this creature does.
	GEM_EXPORT bool HidesAction(const Scriptable* actor);

	// One line about an action of the actor, with the option "Enemy actions".
	void SayAction(Actor* actor, const String& text);

	// Tells when the condition of an actor changes (held, asleep, panic and so on). Call it each tick.
	GEM_EXPORT void Observe(Actor* actor);

	// Tells that the actor on turn cannot act.
	GEM_EXPORT void TurnStart(Actor* actor);

	// A new fight tells each condition again
	void ForgetConditions();

	// The option "Saving throws".
	enum class SaveLog {
		Off,
		Result,
		Numbers
	};
	SaveLog SaveLogLevel();

	// The line of a saving throw, with the option "Saving throws".
	GEM_EXPORT void SavingThrow(Actor* actor, const String& name, int roll, int needed);

}

}

#endif
