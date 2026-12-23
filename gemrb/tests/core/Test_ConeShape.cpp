/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the direction and the limits of a cone.
 */

#include "../../core/Orientation.h"
#include "../../core/Projectile.h"

#include <cmath>
#include <gtest/gtest.h>

namespace GemRB {

static Point At(const Point& apex, double angle, double distance)
{
	return Point(apex.x + int(std::lround(distance * std::cos(angle))), apex.y + int(std::lround(distance * std::sin(angle))));
}

TEST(ConeShapeTest, Normalize)
{
	for (int i = -20; i <= 20; ++i) {
		double angle = i * 0.7;
		double normal = ConeShape::Normalize(angle);
		EXPECT_LE(std::abs(normal), M_PI + 1e-5);
		EXPECT_NEAR(std::cos(normal), std::cos(angle), 1e-4);
		EXPECT_NEAR(std::sin(normal), std::sin(angle), 1e-4);
	}
}

// the face angle and GetOrient use the same directions
TEST(ConeShapeTest, FaceAngle)
{
	const Point feet(1000, 1000);
	for (int face = 0; face < MAX_ORIENT; ++face) {
		Point p = At(feet, ConeShape::FaceAngle(orient_t(face)), 500);
		EXPECT_EQ(GetOrient(feet, p), orient_t(face));
	}
}

TEST(ConeShapeTest, ContainsAllDirections)
{
	ConeShape cone;
	cone.apex = Point(1000, 1000);
	for (int width : { 45, 60, 90, 180, 360 }) {
		cone.halfWidth = width * M_PI / 360;
		for (int degrees = 0; degrees < 360; degrees += 7) {
			cone.axis = ConeShape::Normalize(degrees * M_PI / 180);
			for (int off = -180; off < 180; off += 3) {
				// not exactly at the limit: the pixels of a map have no fractions
				if (std::abs(std::abs(off) - width / 2.0) < 1) continue;
				Point p = At(cone.apex, cone.axis + off * M_PI / 180, 400);
				EXPECT_EQ(cone.Contains(p), std::abs(off) < width / 2.0) << width << " " << degrees << " " << off;
			}
		}
	}
	EXPECT_TRUE(cone.Contains(cone.apex));
}

}
