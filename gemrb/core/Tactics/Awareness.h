/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// Which enemies know about the fight (docs/RULES.md, "Enemies notice a fight").
// The party does not have to see an enemy: the enemy uses its own eyes and the shouts of its side.

#ifndef TACTICS_AWARENESS_H
#define TACTICS_AWARENESS_H

#include "exports.h"

#include "Geometry.h"

namespace GemRB {

class Actor;

namespace Tactics {

	// Drops the memory of the fight
	void ForgetAwareness();

	// Look for enemies that notice the fight. Call it in each update of a turn-based fight.
	// now: look also between two looks.
	GEM_EXPORT void UpdateAwareness(bool now = false);

	// Feature F268: an enemy rolls to notice an invisible creature of the party side
	void RollDetection();

	// True if the roll of the observer for this creature was successful
	GEM_EXPORT bool Detected(const Actor* observer, const Actor* target);

	// True if the enemy can see a creature of the party side, or the party attacked it, or the enemy is
	// held or asleep and the party sees it (ticket B267)
	bool Detects(const Actor* enemy);

	// Drops the results of the rolls and the attacks. Call it at the end of a fight.
	void ForgetDetection();

	// The attack of a creature on another creature
	GEM_EXPORT void NoteAttackSeen(const Actor* attacker, const Actor* target);

	// The turn of the actor starts: an enemy that knows about the fight shouts for help
	void Shout(Actor* actor);

	// True if the creature takes part in the fight. Creatures that are not enemies always do.
	GEM_EXPORT bool IsAware(const Actor* actor);

	// Where an enemy that noticed the fight expects the party. False: no place.
	bool AlertPlace(const Actor* actor, Point& place);

	// True if the party saw this creature in the fight. The turn order shows no other enemy.
	GEM_EXPORT bool SeenByParty(const Actor* actor);
}

}

#endif
