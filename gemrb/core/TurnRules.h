/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// The rules of a turn-based fight that the player can select.
// TurnBasedCombatManager keeps one copy and reads it at the start of each turn: a change in the options
// does not change the turn that runs. The rules apply to the party and to its enemies.

#ifndef TURNRULES_H
#define TURNRULES_H

#include "exports.h"

#include "InterfaceConfig.h"

namespace GemRB {

struct GEM_EXPORT TurnRules {
	// The numbers are in the settings file of the player: do not change them.
	enum class FreeAttacks {
		Off = 0,
		Walking = 1, // only against a creature that walks away
		All = 2 // also against a creature that casts, shoots or uses a wand or a scroll
	};
	enum class Order {
		OneRoll = 0, // the order stays for the full fight
		EachRound = 1
	};
	enum class SpellHit {
		Stops = 0, // a hit always stops the spell
		Roll = 1 // d20 below the damage and the spell level
	};
	// The items that cost only the quick action. A different item in a quick slot costs it also with Potions and All.
	enum class QuickItems {
		None = 0,
		Potions = 1,
		All = 2 // also scrolls and wands
	};
	// How well the enemies fight. It gives them no strength and no knowledge.
	enum class EnemySkill {
		Simple = 0,
		Normal = 1,
		Ruthless = 2
	};

	// The default values are the game without options.
	FreeAttacks freeAttacks = FreeAttacks::All;
	Order order = Order::OneRoll;
	SpellHit spellHit = SpellHit::Stops;
	QuickItems quickItems = QuickItems::Potions;
	bool freeBackpack = false; // equipment, loot, gifts and the ground cost nothing in the own turn
	EnemySkill enemySkill = EnemySkill::Normal;

	// An unknown number gives the default.
	static TurnRules Read(const variables_t& options);
};

}

#endif
