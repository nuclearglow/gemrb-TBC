/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the red circles that show the reach of the free attacks in a turn-based fight.
 */

#ifndef THREATRANGE_H
#define THREATRANGE_H

#include "exports.h"
#include "ie_types.h"

#include "Region.h"

#include "GUI/AreaPreview.h"

#include <vector>

namespace GemRB {

class Actor;
class Map;

class GEM_EXPORT ThreatRange {
public:
	// The numbers are in the settings file of the player: do not change them.
	enum class Show {
		Off = 0,
		Hover = 1, // only with the mouse on the creature or on its portrait
		Always = 2
	};

	struct Circle {
		ieDword id = 0;
		Point centre;
		Size half; // half of the width and of the height, pixels of the map
		std::vector<ieDword> marks; // the enemies in the reach of a selected character
		AreaPreview area;
	};

	static Show GetShow();
	/** For each frame. Null: no circle shows. hovered: the creature below the mouse, or null */
	void Update(const Map* map, const Actor* hovered, double zoom);
	/** Below the creatures */
	void Draw(const Point& viewport) const;

	const std::vector<Circle>& GetCircles() const { return circles; }

private:
	std::vector<Circle> circles;
	const Map* map = nullptr;
};

}

#endif
