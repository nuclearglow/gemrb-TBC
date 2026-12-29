/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the rules of a turn-based fight that the player can select.
 */

#include "../../core/TurnRules.h"

#include <gtest/gtest.h>

namespace GemRB {

static void ExpectDefaults(const TurnRules& rules)
{
	EXPECT_EQ(rules.freeAttacks, TurnRules::FreeAttacks::All);
	EXPECT_EQ(rules.order, TurnRules::Order::OneRoll);
	EXPECT_EQ(rules.spellHit, TurnRules::SpellHit::Stops);
	EXPECT_EQ(rules.quickItems, TurnRules::QuickItems::Potions);
	EXPECT_FALSE(rules.freeBackpack);
	EXPECT_EQ(rules.enemySkill, TurnRules::EnemySkill::Normal);
}

static const StringView names[] = { "TB Opportunity Attacks", "TB Turn Order", "TB Spell Hit", "TB Quick Items", "TB Free Backpack", "TB Enemy Skill" };

TEST(TurnRulesTest, NoOptions)
{
	ExpectDefaults(TurnRules::Read(variables_t()));
}

TEST(TurnRulesTest, UnknownNumbers)
{
	for (int32_t value : { -1, 9, 1000 }) {
		variables_t options;
		for (const StringView& name : names) options.Set(name, value);
		ExpectDefaults(TurnRules::Read(options));
	}
}

TEST(TurnRulesTest, EachRule)
{
	variables_t options;
	options.Set("TB Opportunity Attacks", 1);
	options.Set("TB Turn Order", 1);
	options.Set("TB Spell Hit", 1);
	options.Set("TB Quick Items", 2);
	options.Set("TB Free Backpack", 1);
	options.Set("TB Enemy Skill", 2);
	const TurnRules rules = TurnRules::Read(options);
	EXPECT_EQ(rules.freeAttacks, TurnRules::FreeAttacks::Walking);
	EXPECT_EQ(rules.order, TurnRules::Order::EachRound);
	EXPECT_EQ(rules.spellHit, TurnRules::SpellHit::Roll);
	EXPECT_EQ(rules.quickItems, TurnRules::QuickItems::All);
	EXPECT_TRUE(rules.freeBackpack);
	EXPECT_EQ(rules.enemySkill, TurnRules::EnemySkill::Ruthless);

	options.Set("TB Opportunity Attacks", 0);
	EXPECT_EQ(TurnRules::Read(options).freeAttacks, TurnRules::FreeAttacks::Off);
}

}
