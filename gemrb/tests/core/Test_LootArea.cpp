/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the size of the loot circle. One foot is 16 x 12 pixels.
 */

#include "../../core/LootArea.h"

#include <gtest/gtest.h>

namespace GemRB {

TEST(LootAreaTest, Circle)
{
	const Point centre(1000, 1000);
	for (int feet : { 5, 10, 20 }) {
		EXPECT_TRUE(InLootCircle(centre, centre, feet));
		EXPECT_TRUE(InLootCircle(Point(1000 + feet * 16, 1000), centre, feet));
		EXPECT_FALSE(InLootCircle(Point(1000 + feet * 16 + 1, 1000), centre, feet));
		EXPECT_TRUE(InLootCircle(Point(1000, 1000 - feet * 12), centre, feet));
		EXPECT_FALSE(InLootCircle(Point(1000, 1000 - feet * 12 - 1), centre, feet));
		// the corner of the box is not in the ellipse
		EXPECT_FALSE(InLootCircle(Point(1000 + feet * 15, 1000 + feet * 11), centre, feet));
	}
}

// a character at 39 feet can loot, a character at 41 feet cannot
TEST(LootAreaTest, Distance)
{
	const Point centre(1000, 1000);
	EXPECT_TRUE(InLootCircle(Point(1000 - 39 * 16, 1000), centre, LOOT_DISTANCE));
	EXPECT_TRUE(InLootCircle(Point(1000 - 40 * 16, 1000), centre, LOOT_DISTANCE));
	EXPECT_FALSE(InLootCircle(Point(1000 - 41 * 16, 1000), centre, LOOT_DISTANCE));
}

}
