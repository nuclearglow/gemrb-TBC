/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "../../core/GUI/ZoomView.h"

#include <cmath>
#include <gtest/gtest.h>

namespace GemRB {

static const Size SCREEN(1720, 720);
static const Size MAP(4800, 3840);

TEST(ZoomView_Test, FullSizeIsExact)
{
	ZoomView view(SCREEN);
	view.SetOrigin(101, 203);
	const Region expected(101, 203, 1720, 720);
	EXPECT_EQ(view.Viewport(), expected);
	EXPECT_EQ(view.DrawingViewport(), expected);
	EXPECT_EQ(view.RulesViewport(), expected);
	EXPECT_EQ(view.ScreenToMap(Point(10, 20)), Point(111, 223));
	EXPECT_EQ(view.MapToScreen(Point(111, 223)), Point(10, 20));
}

// the same calculation as before the zoom, with whole numbers
static bool OldClamp(Point& p, const Size& map, int message, bool turnBased)
{
	bool canMove = true;
	if (SCREEN.w >= map.w + 64) {
		p.x = (map.w - SCREEN.w) / 2;
		canMove = false;
	} else if (p.x + SCREEN.w >= map.w + 64) {
		p.x = map.w - SCREEN.w + 64;
		canMove = false;
	} else if (p.x < -64) {
		p.x = -64;
		canMove = false;
	}
	if (SCREEN.h >= map.h + message + 50) {
		p.y = (map.h - SCREEN.h) / 2 + 50;
		canMove = false;
	} else if (p.y + SCREEN.h >= map.h + message + 50) {
		p.y = map.h - SCREEN.h + message + 50;
		canMove = false;
	} else if (turnBased ? (p.y < 0 - message - 50) : (p.y < 0)) {
		p.y = turnBased ? -message - 50 : 0;
		canMove = false;
	}
	return canMove;
}

TEST(ZoomView_Test, ClampAtFullSizeIsTheOldClamp)
{
	const ZoomView view(SCREEN);
	for (const Size& map : { MAP, Size(1281, 961), Size(640, 480), Size(1719, 501), Size(1784, 770), Size(1657, 671) }) {
		for (int x = -400; x < map.w + 200; x += 37) {
			for (int y = -400; y < map.h + 200; y += 41) {
				for (bool turnBased : { false, true }) {
					Point old(x, y);
					const bool oldResult = OldClamp(old, map, 82, turnBased);
					double newX = x;
					double newY = y;
					EXPECT_EQ(view.Clamp(newX, newY, map, 82, turnBased), oldResult);
					EXPECT_EQ(newX, old.x);
					EXPECT_EQ(newY, old.y);
				}
			}
		}
	}
}

TEST(ZoomView_Test, LargeMessageWindowDoesNotCoverTheMap)
{
	ZoomView view(SCREEN);
	for (double zoom : { 0.5, 1.0 }) {
		view.SetZoom(zoom);
		for (const Size& map : { Size(640, 300), Size(640, 480), MAP }) {
			const int message = SCREEN.h / 2;
			double x = 0;
			double y = map.h;
			view.Clamp(x, y, map, message, false);
			// the lower end of the map is not below the top edge of the message window
			EXPECT_LE((map.h - y) * zoom, SCREEN.h - message);
		}
	}
}

TEST(ZoomView_Test, AnchorStays)
{
	ZoomView view(SCREEN);
	view.SetOrigin(1000, 1000);
	const Point pointer(300, 500);
	const Point place = view.ScreenToMap(pointer);
	view.ZoomTo(1.7, pointer);
	int steps = 0;
	while (view.IsAnimating()) {
		view.Step(16, 150);
		ASSERT_LT(++steps, 60);
		const Point now = view.ScreenToMap(pointer);
		EXPECT_LE(std::abs(now.x - place.x), 1);
		EXPECT_LE(std::abs(now.y - place.y), 1);
	}
	EXPECT_EQ(view.Zoom(), 1.7);
	// back to 100%: whole pixels
	view.ZoomTo(1.0, pointer);
	while (view.IsAnimating()) view.Step(16, 150);
	EXPECT_EQ(view.Origin().x, std::round(view.Origin().x));
	EXPECT_NEAR(view.Origin().x, 1000, 1);
	EXPECT_NEAR(view.Origin().y, 1000, 1);
}

TEST(ZoomView_Test, NewCenterStays)
{
	ZoomView view(SCREEN);
	view.SetOrigin(1000, 1000);
	view.ZoomTo(0.5, Point(10, 10));
	view.Step(16, 150);
	view.KeepCenter(2000, 1500);
	while (view.IsAnimating()) view.Step(16, 150);
	const Point center = view.MapToScreen(Point(2000, 1500));
	EXPECT_EQ(center.x, SCREEN.w / 2);
	EXPECT_EQ(center.y, SCREEN.h / 2);
}

TEST(ZoomView_Test, StepIsNotTheFrameRate)
{
	ZoomView slow(SCREEN);
	ZoomView fast(SCREEN);
	slow.ZoomTo(0.5, Point());
	fast.ZoomTo(0.5, Point());
	slow.Step(60, 150);
	for (int i = 0; i < 6; ++i) fast.Step(10, 150);
	EXPECT_NEAR(slow.Zoom(), fast.Zoom(), 1e-9);

	fast.ZoomTo(2.0, Point());
	fast.Step(1, 0);
	EXPECT_EQ(fast.Zoom(), 2.0);
}

TEST(ZoomView_Test, DrawingViewportCoversTheScreen)
{
	ZoomView view(SCREEN);
	view.SetOrigin(500, 400);
	for (double zoom : { 0.5, 0.683, 1.1, 1.61, 2.0 }) {
		view.SetZoom(zoom);
		const Region part = view.DrawingViewport();
		EXPECT_LT(part.x, view.Origin().x);
		EXPECT_LT(part.y, view.Origin().y);
		EXPECT_GT(part.x + part.w, view.Origin().x + SCREEN.w / zoom);
		EXPECT_GT(part.y + part.h, view.Origin().y + SCREEN.h / zoom);
		const Region rules = view.RulesViewport();
		EXPECT_EQ(rules.size, SCREEN);
		EXPECT_NEAR(rules.x + rules.w / 2, 500 + 860, 2);
		EXPECT_NEAR(rules.y + rules.h / 2, 400 + 360, 2);
	}
}

TEST(ZoomView_Test, MapLimit)
{
	const ZoomView view(SCREEN);
	using Limit = ZoomView::MapLimit;
	EXPECT_EQ(view.Farthest(MAP, 0.5, Limit::Axis), 0.5);
	// a house: smaller than the screen in one direction
	EXPECT_NEAR(view.Farthest(Size(1280, 960), 0.5, Limit::Axis), 0.75, 1e-9);
	// a room: no zoom out
	EXPECT_EQ(view.Farthest(Size(640, 480), 0.5, Limit::Axis), 1.0);
	EXPECT_EQ(view.Farthest(Size(640, 480), 0.5, Limit::None), 0.5);
	EXPECT_NEAR(view.Farthest(Size(2560, 900), 0.5, Limit::Whole), 1720 / 2560.0, 1e-9);
}

TEST(ZoomView_Test, Levels)
{
	double zoom = 1.0;
	for (int i = 0; i < 20; ++i) zoom = ZoomView::NextLevel(zoom, 1, 0.1, 0.5, 2.0);
	EXPECT_EQ(zoom, 2.0);
	// the level 1.95 is too near to 2.0: the first step goes to 1.77
	EXPECT_NEAR(ZoomView::NextLevel(zoom, -1, 0.1, 0.5, 2.0), std::pow(1.1, 6), 1e-9);
	for (int i = 0; i < 6; ++i) zoom = ZoomView::NextLevel(zoom, -1, 0.1, 0.5, 2.0);
	EXPECT_NEAR(zoom, 1.1, 1e-9);
	zoom = ZoomView::NextLevel(zoom, -1, 0.1, 0.5, 2.0);
	EXPECT_EQ(zoom, 1.0);
	EXPECT_NEAR(ZoomView::NextLevel(zoom, -1, 0.1, 0.5, 2.0), 1 / 1.1, 1e-9);
	EXPECT_EQ(ZoomView::NextLevel(0.52, -1, 0.1, 0.5, 2.0), 0.5);
	// from the limit of a small map, near the level 0.7513
	EXPECT_NEAR(ZoomView::NextLevel(0.75, 1, 0.1, 0.75, 2.0), 1 / 1.21, 1e-9);
}

// A GUI with 3 pixels and a map with 2 pixels: the map shows more, and each step is a part of the base.
TEST(ZoomView_Test, BaseIsTheFullSizeOfTheMap)
{
	const Size screen(1280, 720);
	ZoomView view(screen, 2.0 / 3);
	EXPECT_EQ(view.Zoom(), view.Base());
	view.SetOrigin(100, 200);
	const Region expected(100, 200, 1920, 1080);
	EXPECT_EQ(view.Viewport(), expected);
	EXPECT_EQ(view.RulesViewport(), expected);
	EXPECT_EQ(view.ScreenToMap(Point(640, 360)), Point(1060, 740));
	EXPECT_EQ(view.MapToScreen(Point(1060, 740)), Point(640, 360));

	// a move of one pixel of the GUI is not a whole number of pixels of the map: the position is rounded
	view.SetOrigin(100 + 1 / view.Zoom(), 200);
	EXPECT_EQ(view.Origin().x, 102);

	// the game rules see the same part of the map at each zoom
	view.SetZoom(view.Base() / 2);
	EXPECT_EQ(view.Viewport().size, Size(3840, 2160));
	EXPECT_EQ(view.RulesViewport().size, Size(1920, 1080));

	// the map does not get smaller than the screen, and never larger than the base
	EXPECT_DOUBLE_EQ(view.Farthest(MAP, 0.1, ZoomView::MapLimit::Axis), 1280.0 / 4800);
	EXPECT_DOUBLE_EQ(view.Farthest(Size(1900, 1000), 0.1, ZoomView::MapLimit::Axis), view.Base());
}
}
