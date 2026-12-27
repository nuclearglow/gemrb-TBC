/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2003 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 *
 *
 */
#ifndef GLOBALTIMER_H
#define GLOBALTIMER_H

#include "exports.h"
#include "globals.h"

#include "Region.h"

namespace GemRB {

class GEM_EXPORT GlobalTimer {
private:
	tick_t startTime = 0; //forcing an update;
	tick_t lastFadeDuration = 0;

	tick_t fadeToCounter = 0;
	tick_t fadeToMax = 0;
	tick_t fadeOutFallback = 0;
	tick_t fadeFromCounter = 0;
	tick_t fadeFromMax = 0;
	unsigned short fadeToFactor = 1; // divisor to limit maximum target opacity by
	unsigned short fadeFromFactor = 1; // divisor to limit starting opacity by
	int shakeCounter = 0;
	Point shakeVec;

	//move viewport to this coordinate
	Point goal = Point(-1, -1);
	Point goalCenter; // the center of the view at the goal
	int speed = 0;
	Region currentVP;
	// a smooth move of the viewport in a given time
	Point glideFrom;
	Point glideTo;
	tick_t glideStart = 0;
	tick_t glideLength = 0;
	double glideZoomFrom = 0.0;
	double glideZoomTo = 0.0; // 0: the glide does not zoom

	void DoFadeStep(ieDword count);
	bool UpdateViewport(tick_t time);

public:
	GlobalTimer() noexcept = default;

	GlobalTimer(GlobalTimer&&) noexcept = default;
	GlobalTimer& operator=(GlobalTimer&&) noexcept = default;

	void Freeze();
	bool Update();
	bool IsFading() const;
	bool ViewportIsMoving() const;
	void DoStep(int count);
	void SetMoveViewPort(Point p, int spd, bool center);
	/** Moves the center of the view to target in the time length. 0 is at once. */
	void GlideViewport(const Point& target, tick_t length, double zoom = 0.0);
	void StopGlide() { glideLength = 0; }
	void DoGlide();
	/** The view got a different size: a scripted movement keeps its center. */
	void ViewportResized();
	void SetFadeToColor(tick_t Count, unsigned short factor = 1);
	void SetFadeFromColor(tick_t Count, unsigned short factor = 1);
	void SetScreenShake(const Point&, int Count);
};

}

#endif
