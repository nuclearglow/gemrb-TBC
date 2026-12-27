/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the golden circle that shows the loot on the ground. A click opens the loot window.
 */

#ifndef LOOTCIRCLE_H
#define LOOTCIRCLE_H

#include "exports.h"
#include "ie_types.h"

#include "LootArea.h"
#include "Sprite2D.h"

#include "GUI/AreaPreview.h"
#include "GUI/EventMgr.h"

#include <map>
#include <vector>

namespace GemRB {

class Actor;
class Container;
class GameControl;
class Map;

class GEM_EXPORT LootCircle {
public:
	// The key in a game without key settings. With key settings, the action LOOT has the keys.
	static constexpr KeyboardKey KEY = 'v';

	/** The loot key. False: the circle does not use the key now. */
	bool KeyDown(const GameControl& gc);
	bool KeyUp();
	/** For each frame. onMap: the mouse is on the map. canHover: no creature is below the mouse. over: the pile below the mouse, or null */
	void Update(const GameControl& gc, const Point& mouse, bool onMap, bool canHover, Container* over);
	/** The circle shows. A click is for the circle. */
	bool IsActive() const { return active; }
	bool HasLoot() const { return !rows.empty(); }
	/** Only one body or pile is there: the pile of the body below the mouse, or null */
	Container* SinglePile() const { return single; }
	/** Opens the loot window, or a character walks to the loot. */
	void Click(const GameControl& gc);

	/** Below the creatures */
	void Draw(const Point& viewport) const;
	void DrawText(const GameControl& gc) const;

	const std::vector<LootRow>& GetRows() const { return rows; }

	/** The pictures of a body or a pile as one picture */
	static Holder<Sprite2D> Compose(const LootRow& row);

private:
	struct Edge {
		std::vector<Holder<Sprite2D>> frames;
		LootRow::Side side = LootRow::Side::Items;
		Point base;
		Holder<Sprite2D> sprite;
	};
	// a character walks to the loot
	struct Walk {
		ieDword actor = 0;
		ieDword time = 0; // game time of the order
		Point target;
		Point centre;
		const Map* map = nullptr;
	};

	AreaPreview circle;
	std::vector<LootRow> rows;
	const Map* map = nullptr;
	Point centre;
	int feet = 10;
	bool held = false;
	bool active = false;
	Container* single = nullptr;
	Walk walk;
	mutable std::map<ieDword, Edge> edges;

	static bool IsPossible(const GameControl& gc);
	void Clear();
	void HoverLoot(const Point& mouse, Container* over);
	void ContinueWalk(const GameControl& gc);
	const Edge& GetEdge(const LootRow& row) const;
};

}

#endif
