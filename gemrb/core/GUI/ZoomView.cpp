/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ZoomView.h"

#include <algorithm>
#include <cmath>

namespace GemRB {

// the map can go this far from the border of the screen
static constexpr int MARGIN_X = 64;
static constexpr int MARGIN_Y = 50;

void ZoomView::SetOrigin(double x, double y)
{
	// a camera movement during the zoom also moves the anchor
	anchorMap.x += x - origin.x;
	anchorMap.y += y - origin.y;
	origin.x = x;
	origin.y = y;
	RoundOrigin();
}

void ZoomView::RoundOrigin()
{
	if (zoom != base) return;
	origin.x = std::round(origin.x);
	origin.y = std::round(origin.y);
}

Region ZoomView::Viewport() const
{
	return Region(static_cast<int>(std::floor(origin.x)), static_cast<int>(std::floor(origin.y)),
		      static_cast<int>(std::lround(screen.w / zoom)), static_cast<int>(std::lround(screen.h / zoom)));
}

Region ZoomView::DrawingViewport() const
{
	if (zoom == 1.0) return Viewport();
	// one more pixel at each side: the filter reads the adjacent pixels
	const int left = static_cast<int>(std::floor(origin.x)) - 1;
	const int top = static_cast<int>(std::floor(origin.y)) - 1;
	const int right = static_cast<int>(std::ceil(origin.x + screen.w / zoom)) + 1;
	const int bottom = static_cast<int>(std::ceil(origin.y + screen.h / zoom)) + 1;
	return Region(left, top, right - left, bottom - top);
}

Region ZoomView::RulesViewport() const
{
	if (zoom == base) return Viewport();
	const double width = screen.w / base;
	const double height = screen.h / base;
	const double x = origin.x + (screen.w / zoom - width) / 2;
	const double y = origin.y + (screen.h / zoom - height) / 2;
	return Region(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), static_cast<int>(std::lround(width)), static_cast<int>(std::lround(height)));
}

ZoomView::Position ZoomView::ExactMap(const Point& p) const
{
	return { origin.x + p.x / zoom, origin.y + p.y / zoom };
}

Point ZoomView::ScreenToMap(const Point& p) const
{
	const Position map = ExactMap(p);
	return Point(static_cast<int>(std::floor(map.x)), static_cast<int>(std::floor(map.y)));
}

Point ZoomView::MapToScreen(const Point& p) const
{
	return Point(static_cast<int>(std::lround((p.x - origin.x) * zoom)), static_cast<int>(std::lround((p.y - origin.y) * zoom)));
}

void ZoomView::MoveToAnchor()
{
	origin.x = anchorMap.x - anchorScreen.x / zoom;
	origin.y = anchorMap.y - anchorScreen.y / zoom;
	RoundOrigin();
}

void ZoomView::SetZoom(double newZoom)
{
	ZoomTo(newZoom, screen.Center());
	zoom = target;
	MoveToAnchor();
}

void ZoomView::ZoomTo(double newTarget, const Point& anchor)
{
	anchorScreen = anchor;
	anchorMap = ExactMap(anchor);
	target = newTarget;
}

void ZoomView::KeepCenter(double x, double y)
{
	anchorScreen = screen.Center();
	anchorMap = { x, y };
}

void ZoomView::Step(uint32_t elapsed, uint32_t duration)
{
	if (!IsAnimating()) return;

	// each step has the same visible size: the calculation uses the logarithm of the zoom
	const double rest = std::log(target / zoom);
	// 95% of the way after the duration
	const double part = duration ? 1.0 - std::exp(-3.0 * elapsed / duration) : 1.0;
	if (std::abs(rest) * (1.0 - part) < 0.001) {
		zoom = target;
	} else {
		zoom *= std::exp(rest * part);
	}
	MoveToAnchor();
}

bool ZoomView::Clamp(double& x, double& y, const Size& map, int messageHeight, bool freeTop) const
{
	const double width = screen.w / zoom;
	const double height = screen.h / zoom;
	const double marginX = MARGIN_X / zoom;
	const double marginY = MARGIN_Y / zoom;
	const double message = messageHeight / zoom;
	const auto half = [this](double value) {
		return zoom == 1.0 ? std::trunc(value / 2) : value / 2;
	};
	bool correct = true;

	// TODO: make the overflow more dynamic
	if (width >= map.w + marginX) {
		x = half(map.w - width);
		correct = false;
	} else if (x + width >= map.w + marginX) {
		x = map.w - width + marginX;
		correct = false;
	} else if (x < -marginX) {
		x = -marginX;
		correct = false;
	}

	const double top = freeTop ? -message - marginY : 0;
	if (height >= map.h + message + marginY) {
		// a large message window does not cover the lower end of the map
		y = std::max(half(map.h - height) + marginY, map.h - height + message);
		correct = false;
	} else if (y + height >= map.h + message + marginY) {
		y = map.h - height + message + marginY;
		correct = false;
	} else if (y < top) {
		y = top;
		correct = false;
	}
	return correct;
}

void ZoomView::ClampOrigin(const Size& map, int messageHeight, bool freeTop)
{
	Clamp(origin.x, origin.y, map, messageHeight, freeTop);
	RoundOrigin();
}

double ZoomView::Farthest(const Size& map, double min, MapLimit limit) const
{
	if (limit == MapLimit::None || map.IsInvalid()) return min;

	const double fitX = static_cast<double>(screen.w) / map.w;
	const double fitY = static_cast<double>(screen.h) / map.h;
	double farthest = base;
	if (limit == MapLimit::Whole) {
		farthest = std::min(fitX, fitY);
	} else {
		// a direction with a black border at the base does not count
		const bool largeX = map.w > (screen.w + 2 * MARGIN_X) / base;
		const bool largeY = map.h > (screen.h + 2 * MARGIN_X) / base;
		if (largeX && largeY) {
			farthest = std::max(fitX, fitY);
		} else if (largeX) {
			farthest = fitX;
		} else if (largeY) {
			farthest = fitY;
		}
	}
	return std::min(base, std::max(min, farthest));
}

double ZoomView::NextLevel(double from, int direction, double step, double min, double max)
{
	// a limit can be near a level: do not make a very small step
	constexpr double tolerance = 0.34;
	const double base = std::log1p(step);
	const double level = std::log(from) / base;
	const double next = direction > 0 ? std::floor(level + 1 + tolerance) : std::ceil(level - 1 - tolerance);
	const double value = next == 0 ? 1.0 : std::exp(next * base);
	return std::min(max, std::max(min, value));
}

}
