/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ZOOMVIEW_H
#define ZOOMVIEW_H

#include "exports.h"

#include "Region.h"

#include <cstdint>

namespace GemRB {

/**
 * @class ZoomView
 * The camera of the area: which part of the map the screen shows, and how large.
 * It has only the calculations. A zoom of 1.0 shows one pixel of the map on one pixel of the screen.
 * The base is the zoom that the player knows as 100%. It is 1.0 if the GUI and the map have the same scale.
 * At the base all positions are whole pixels of the map.
 */
class GEM_EXPORT ZoomView {
public:
	struct Position {
		double x = 0;
		double y = 0;
	};

	enum class MapLimit {
		None, // zoom out to the limit of the settings
		Axis, // stop when the map fits in one more direction
		Whole // stop when the whole map shows
	};

	explicit ZoomView(const Size& screen, double base = 1.0)
		: screen(screen), base(base), zoom(base), target(base) {}

	double Base() const { return base; }
	double Zoom() const { return zoom; }
	double Target() const { return target; }
	bool IsAnimating() const { return zoom != target; }

	/** The place on the map at the top left corner of the screen. */
	const Position& Origin() const { return origin; }
	void SetOrigin(double x, double y);

	/** The part of the map on the screen. */
	Region Viewport() const;
	/** The part of the map to draw: whole pixels that cover the screen. */
	Region DrawingViewport() const;
	/** The part of the map that shows at the base, around the same center. The game rules use it. */
	Region RulesViewport() const;

	Point ScreenToMap(const Point& p) const;
	Point MapToScreen(const Point& p) const;

	/** Zoom at once. The center stays. */
	void SetZoom(double newZoom);
	/** Start to zoom. The place on the map below the anchor stays below the anchor. */
	void ZoomTo(double newTarget, const Point& anchor);
	/** A zoom that continues ends with this place of the map at the center of the screen. */
	void KeepCenter(double x, double y);
	/** Continue to zoom. duration: the time for a zoom step, 0 is at once. */
	void Step(uint32_t elapsed, uint32_t duration);

	/** Move a position to the nearest one that shows the map. False if it was not a correct position.
	 * messageHeight: the height of the message window. freeTop: the map can go below the top of the screen. */
	bool Clamp(double& x, double& y, const Size& map, int messageHeight, bool freeTop) const;
	/** Clamp the current position. An anchor stays the same. */
	void ClampOrigin(const Size& map, int messageHeight, bool freeTop);

	/** The smallest zoom for a map. */
	double Farthest(const Size& map, double min, MapLimit limit) const;
	/** The next zoom step in a direction, as a part of the base. The steps are 100% multiplied or divided by (1 + step). */
	static double NextLevel(double from, int direction, double step, double min, double max);

private:
	Position ExactMap(const Point& p) const;
	void MoveToAnchor();
	void RoundOrigin();

	Size screen;
	Position origin;
	double base;
	double zoom;
	double target;
	Point anchorScreen;
	Position anchorMap;
};

}

#endif
