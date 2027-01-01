/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// What an actor works with when it plans its turn.

#ifndef TACTICS_CONTEXT_H
#define TACTICS_CONTEXT_H

#include "exports.h"

#include "Option.h"

#include <vector>

namespace GemRB {

class Actor;
class Map;

namespace Tactics {

	// What an actor can think about. It comes from its Intelligence.
	enum class Mind {
		Animal, // attacks what is near
		Low, // also: shares a target, finishes a wounded foe, drinks potions
		Average, // also: stops spells, avoids free attacks, saves strong spells
		High // also: spares its friends, learns what does not work
	};

	// How well the enemies fight (option "Enemy skill"). Points are for the score of an option.
	struct Skill {
		int mistakes; // chance in percent to take the second or third option
		int shareLow; // the actor takes one of the options with this part of the best score, in percent
		int shareAverage;
		int shareHigh;
		int flat; // points for each attack, in place of the points for the target
		int damage; // for each point of the expected damage
		int wound; // for each level of the wounds
		int kill; // the attack can kill
		int caster;
		int stopSpell; // the target has the status "Casting"
		int focus; // the shared target of the group, for an attack
		int focusSpell; // the same for a spell
		int guard; // the target stands next to a caster of the group
		int helpless; // points less for a helpless target while another one still fights
	};

	// An animal always has the normal numbers.
	const Skill& SkillOf(Mind mind);

	// An area that stays and harms its own caster
	struct Cloud {
		Point center;
		int keepOut = 0; // the caster is out of the area at a larger distance from the center, in feet
	};

	struct Context {
		Actor* actor = nullptr;
		Map* area = nullptr;
		std::vector<Actor*> foes; // hostile creatures that can be a target
		std::vector<Actor*> allies; // the side of the actor, with the actor
		int round = 0;
		float movement = 0; // movement left of the turn, in pixels
		ScriptID focus = 0; // the shared target of the side
		Mind mind = Mind::Average;
		std::vector<Cloud> clouds; // of the actor
		const Skill* skill = nullptr;
	};

	Context MakeContext(Actor* actor);

	// True if the weapon reaches the target now, or after a walk in this turn
	bool CanStrike(Actor* actor, const Actor* target, bool walk);

	// Each function adds the options of one kind.
	void AddAttackOptions(const Context& context, std::vector<Option>& options);
	void AddSpellOptions(const Context& context, std::vector<Option>& options);
	void AddItemOptions(const Context& context, std::vector<Option>& options);
	// True if the area of the option hits its own caster at this place
	bool InOwnArea(const Option& option, const Point& pos);
	// The clouds of the actor that harm it
	void FindOwnClouds(Context& context);
	// True if the place is in a cloud of the actor
	bool InOwnCloud(const Context& context, const Point& pos);
	// True if the actor walks into its own cloud for this step and stops there
	bool EndsInOwnCloud(const Context& context, const Step& step);
	// Protect the casters of the side and keep one shared target
	void AdjustForGroup(const Context& context, std::vector<Option>& options);
	// The shared target of the side. It stays until it is down or out of sight.
	ScriptID FocusTarget(const Context& context);
	// A new fight has no shared target
	void ForgetFocus();
	// Change between melee and ranged weapon when the other one is better
	void ChooseWeapon(const Context& context);
	// Step away before a shot or a spell, and count the free attacks of the foes
	void AdjustForMovement(const Context& context, std::vector<Option>& options);
	// A walk away for a badly hurt actor
	bool FindRetreat(const Context& context, Step& step);
	// True if the actor can do the step from the place where it stands
	bool StaysInPlace(const Context& context, const Step& step);
	// A foe out of reach is worse than each foe that the actor can hit or harm in this turn (docs/RULES.md, B552)
	void AdjustForReach(const Context& context, std::vector<Option>& options);
	// A mage or a sorcerer does not attack with a weapon while it can harm a foe with a spell in this turn (docs/RULES.md, B597)
	void PreferSpells(const Context& context, std::vector<Option>& options);
	// True if an enemy in reach gets a free attack when the actor casts, shoots or uses a wand
	bool Provoked(const Context& context);
	// A potion for the quick action of the turn
	bool FindQuickStep(const Context& context, Step& step);
}

}

#endif
