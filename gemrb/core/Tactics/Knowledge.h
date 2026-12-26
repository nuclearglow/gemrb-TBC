/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// What a side knows about the other side. The planner reads only what a creature can see.

#ifndef TACTICS_KNOWLEDGE_H
#define TACTICS_KNOWLEDGE_H

#include "exports.h"

#include "Geometry.h"

namespace GemRB {

class Actor;

namespace Tactics {

	// Drops the places and the results of the fight
	void ForgetKnowledge();

	// True if the observer sees the target now
	bool Sees(const Actor* observer, const Actor* target);

	// Keep the place where a creature was seen
	void RememberPlace(const Actor* target, int round);
	// The nearest place where a lost creature was seen. False: no place.
	bool LastSeenPlace(const Actor* actor, int round, Point& place);

	// The results of attacks and spells. The side keeps them for the fight.
	// A weapon hit that did no damage
	GEM_EXPORT void NoteUselessWeapon(Actor* attacker, const Actor* target);
	// Damage of a type (fire, cold and so on) that did nothing
	GEM_EXPORT void NoteUselessDamage(const Actor* target, unsigned int damageType);
	// A spell that the magic resistance stopped
	GEM_EXPORT void NoteResisted(const Actor* target);

	bool WeaponIsUseless(const Actor* attacker, const Actor* target);
	bool DamageIsUseless(const Actor* target, unsigned int damageType);
	int TimesResisted(const Actor* target);

	// The actor attacks with a bow, a sling or a thrown weapon. The range of the weapon does not tell this.
	bool Shoots(const Actor* actor);

	// The health that a player can see: 0 (no damage) to 3 (near death)
	int Wounds(const Actor* target);

	// The armour that a player can see: 0 (none), 1 (leather), 2 (mail), 3 (plate)
	int Armour(const Actor* target);

	// Note a creature that casts now
	void NoteCasting(const Actor* actor);
	// True if the creature was seen to cast, or has no armour and no animal mind
	bool LooksLikeCaster(const Actor* target);

}

}

#endif
