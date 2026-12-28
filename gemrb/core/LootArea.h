/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the loot on the ground in a circle, for the loot window.
 */

#ifndef LOOTAREA_H
#define LOOTAREA_H

#include "exports.h"

#include "Region.h"

#include "Strings/String.h"

#include <array>
#include <vector>

namespace GemRB {

class Actor;
class Container;
class Map;

/** A pile on the ground: the loot of a body, or only items */
struct GEM_EXPORT LootRow {
	enum class Side { Items,
			  Enemy,
			  Friend,
			  Neutral };

	Container* pile = nullptr;
	Actor* body = nullptr; // null: only items, or the body is gone
	Side side = Side::Items;
	String name; // of the last body
	std::array<int, 4> bodies {}; // for each side
	std::vector<int> slots; // the items that the player can take
};

enum class LootState { Ready,
		       TooFar,
		       NoCondition };

constexpr int LOOT_DISTANCE = 40; // feet, from the centre of the circle to the character

/** The piles that the party can see in the circle. The items without a body come first, then enemies, friends and neutrals. */
GEM_EXPORT std::vector<LootRow> CollectLoot(const Map* map, const Point& centre, int feet);
/** The loot of one pile */
GEM_EXPORT LootRow GetLootRow(const Map* map, Container* pile);
/** The pile without a body that is the nearest to the centre of the circle. Makes an empty pile if there is none. */
GEM_EXPORT Container* GetGroundPile(Map* map, const Point& centre, int feet);
/** Tells if the character can take loot from this circle */
GEM_EXPORT LootState GetLootState(const Actor* actor, const Map* map, const Point& centre);
/** The distance of the ellipse on the ground: 1 foot is 16 pixels wide and 12 pixels high. */
GEM_EXPORT bool InLootCircle(const Point& p, const Point& centre, int feet);
/** The body leaves its items in a pile: the pile keeps the name and the picture. The body can vanish. */
void KeepLootOwner(const Actor* body, bool pieces);

}

#endif
