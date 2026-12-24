/* GemRB - Engine Made with preRendered Background
 * Copyright (C) 2020 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 *
 *
 */

// This file implements the pathfinding logic for actors
// The main logic is in Map::FindPath, which is an
// implementation of the Theta* algorithm, see Daniel et al., 2010
// GemRB uses two overlaid representation of the world: the searchmap and the navmap.
// Pathfinding is done on the searchmap and movement is done on the navmap.
// The navmap is bigger than the searchmap by a factor of (16, 12) on the (x, y) axes.
// Traditional, A* based pathfinding done on the searchmap would constrain movement
// to 45-degree angles and not take advantage of the navmap's higher resolution.
// Compared to A*, Theta* relaxes the constraint that two subsequent nodes in a
// path should be adjacent, only requiring them to be visible and for a straight-line
// path to exist. This allows for actors to move at any angle instead of being constrained
// by the searchmap grid. This also means that some paths are shorter than those found
// by A*.
// Moving to each node in the path thus becomes an automatic regulation problem
// which is solved with a P regulator, see Scriptable.cpp

#include "PathFinder.h"

#include "globals.h"

#include "BucketPriorityQueue.h"
#include "Debug.h"
#include "GameData.h"
#include "Interface.h"
#include "Map.h"
#include "RNG.h"

#include "Logging/Logging.h"
#include "Scriptable/Actor.h"

#include <array>
#include <limits>

namespace GemRB {

constexpr size_t DEGREES_OF_FREEDOM = 4;
constexpr size_t RAND_DEGREES_OF_FREEDOM = 16;
constexpr unsigned int SEARCHMAP_SQUARE_DIAGONAL = 20; // sqrt(16 * 16 + 12 * 12)
constexpr std::array<char, DEGREES_OF_FREEDOM> dxAdjacent { { 1, 0, -1, 0 } };
constexpr std::array<char, DEGREES_OF_FREEDOM> dyAdjacent { { 0, 1, 0, -1 } };

// Cosines
constexpr std::array<float_t, RAND_DEGREES_OF_FREEDOM> dxRand { { 0.000, -0.383, -0.707, -0.924, -1.000, -0.924, -0.707, -0.383, 0.000, 0.383, 0.707, 0.924, 1.000, 0.924, 0.707, 0.383 } };
// Sines
constexpr std::array<float_t, RAND_DEGREES_OF_FREEDOM> dyRand { { 1.000, 0.924, 0.707, 0.383, 0.000, -0.383, -0.707, -0.924, -1.000, -0.924, -0.707, -0.383, 0.000, 0.383, 0.707, 0.924 } };

// Find the best path of limited length that brings us the farthest from d
Path Map::RunAway(const Point& s, const Point& d, int maxPathLength, bool backAway, const Actor* caller)
{
	if (!caller || !caller->GetSpeed()) return {};
	Point p = s;
	float_t dx = s.x - d.x;
	float_t dy = s.y - d.y;
	char xSign = 1, ySign = 1;
	size_t tries = 0;
	NormalizeDeltas(dx, dy, float_t(gamedata->GetStepTime()) / caller->GetSpeed());
	if (std::abs(dx) <= 0.333 && std::abs(dy) <= 0.333) return {};
	while (SquaredDistance(p, s) < unsigned(maxPathLength * maxPathLength * SEARCHMAP_SQUARE_DIAGONAL * SEARCHMAP_SQUARE_DIAGONAL)) {
		Point rad(std::lround(p.x + 3 * xSign * dx), std::lround(p.y + 3 * ySign * dy));
		if (!(GetBlockedInRadius(rad, caller->circleSize) & PathMapFlags::PASSABLE)) {
			tries++;
			// Give up and call the pathfinder if backed into a corner
			// should we return nullptr instead, so we don't accidentally get closer to d?
			// it matches more closely the iwd beetles in ar1015, but is too restrictive — then they can't move at all
			if (tries > RAND_DEGREES_OF_FREEDOM) break;
			// Random rotation
			xSign = RandomFlip() ? -1 : 1;
			ySign = RandomFlip() ? -1 : 1;
			continue;
		}
		p = rad;
	}
	int flags = PF_SIGHT;
	if (backAway) flags |= PF_BACKAWAY;
	return FindPath(s, p, caller->circleSize, caller->circleSize, flags, caller);
}

PathNode Map::RandomWalk(const Point& s, int size, int radius, const Actor* caller) const
{
	if (!caller || !caller->GetSpeed()) return {};
	NavmapPoint p = s;
	size_t i = RAND<size_t>(0, RAND_DEGREES_OF_FREEDOM - 1);
	float_t dx = 3 * dxRand[i];
	float_t dy = 3 * dyRand[i];

	NormalizeDeltas(dx, dy, float_t(gamedata->GetStepTime()) / caller->GetSpeed());
	size_t tries = 0;
	while (SquaredDistance(p, s) < unsigned(radius * radius * SEARCHMAP_SQUARE_DIAGONAL * SEARCHMAP_SQUARE_DIAGONAL)) {
		if (!(GetBlockedInRadius(p + Point(dx, dy), size) & PathMapFlags::PASSABLE)) {
			tries++;
			// Give up if backed into a corner
			if (tries > RAND_DEGREES_OF_FREEDOM) {
				return {};
			}
			// Random rotation
			i = RAND<size_t>(0, RAND_DEGREES_OF_FREEDOM - 1);
			dx = 3 * dxRand[i];
			dy = 3 * dyRand[i];
			NormalizeDeltas(dx, dy, float_t(gamedata->GetStepTime()) / caller->GetSpeed());
			p = s;
		} else {
			p.x += dx;
			p.y += dy;
		}
	}
	while (!(GetBlockedInRadius(p + Point(dx, dy), size) & (PathMapFlags::PASSABLE | PathMapFlags::ACTOR))) {
		p.x -= dx;
		p.y -= dy;
	}
	PathNode randomStep;
	const Size& mapSize = PropsSize();
	randomStep.point = Clamp(p, Point(1, 1), Point((mapSize.w - 1) * 16, (mapSize.h - 1) * 12));
	randomStep.orient = GetOrient(s, p);
	return randomStep;
}

Path Map::GetLinePath(const Point& start, int Steps, orient_t Orientation, int flags) const
{
	Point dest = start;

	float_t xoff, yoff, mult;
	if (Orientation <= 4) {
		xoff = -Orientation / 4.0;
	} else if (Orientation <= 12) {
		xoff = -1.0 + (Orientation - 4) / 4.0;
	} else {
		xoff = 1.0 - (Orientation - 12) / 4.0;
	}

	if (Orientation <= 8) {
		yoff = 1.0 - Orientation / 4.0;
	} else {
		yoff = -1.0 + (Orientation - 8) / 4.0;
	}

	mult = 1.0 / std::max(std::fabs(xoff), std::fabs(yoff));

	dest.x += Steps * mult * xoff + 0.5;
	dest.y += Steps * mult * yoff + 0.5;

	return GetLinePath(start, dest, 2, Orientation, flags);
}

Path Map::GetLinePath(const Point& start, const Point& dest, int Speed, orient_t Orientation, int flags) const
{
	int Count = 0;
	int Max = Distance(start, dest);
	Point diff = dest - start;
	Path path;
	path.nodes.reserve(Max);
	path.AppendStep(PathNode { start, Orientation });
	auto StartNode = path.begin();
	for (int Steps = 0; Steps < Max; Steps++) {
		Point p;
		p.x = start.x + (diff.x * Steps / Max);
		p.y = start.y + (diff.y * Steps / Max);

		//the path ends here as it would go off the screen, causing problems
		//maybe there is a better way, but i needed a quick hack to fix
		//the crash in projectiles
		if (p.x < 0 || p.y < 0) {
			return path;
		}

		const Size& mapSize = PropsSize();
		if (p.x > mapSize.w * 16 || p.y > mapSize.h * 12) {
			return path;
		}

		if (!Count) {
			StartNode = path.AppendStep({ p, Orientation });
			Count = Speed;
		} else {
			Count--;
			StartNode->point = p;
			StartNode->orient = Orientation;
		}

		bool wall = bool(GetBlocked(p) & (PathMapFlags::DOOR_IMPASSABLE | PathMapFlags::SIDEWALL));
		// premature end
		if (wall && flags != GL_PASS) return path;
	}

	return path;
}

// A direction on the ground, in feet. The screen shows the ground from the side: 1 foot is 16 x 12 pixels.
struct GroundVector {
	float_t x;
	float_t y;

	float_t Dot(const GroundVector& other) const { return x * other.x + y * other.y; }
	Point ToPixels() const { return Point(static_cast<int>(std::lround(x * 16)), static_cast<int>(std::lround(y * 12))); }
};

static bool IsWall(const Map* map, const SearchmapPoint& p)
{
	return bool(map->GetBlockedTile(p) & (PathMapFlags::DOOR_IMPASSABLE | PathMapFlags::SIDEWALL));
}

static bool IsWall(const Map* map, const Point& p)
{
	return IsWall(map, SearchmapPoint(p));
}

// The direction from the wall to the open side, not normalized. The cells of the search map make steps along a wall:
// use the middle of the open cells around the hit cell. Only the cells that connect with the last open cell count.
static GroundVector GetWallNormal(const Map* map, const SearchmapPoint& open, const SearchmapPoint& hit)
{
	// a straight wall along the cells: exact
	for (const Point& side : { Point(1, 0), Point(0, 1) }) {
		const GroundVector normal { float_t(side.y ? open.x - hit.x : 0), float_t(side.x ? open.y - hit.y : 0) };
		bool straight = normal.x != 0 || normal.y != 0;
		for (int i = -2; i <= 2 && straight; ++i) {
			const SearchmapPoint wall(hit.x + side.x * i, hit.y + side.y * i);
			const SearchmapPoint front(wall.x + int(normal.x), wall.y + int(normal.y));
			straight = IsWall(map, wall) && !IsWall(map, front);
		}
		if (straight) return normal;
	}

	constexpr int RADIUS = 4;
	constexpr int SIZE = 2 * RADIUS + 1;
	bool seen[SIZE][SIZE] = {};
	std::vector<SearchmapPoint> todo { open };
	seen[open.y - hit.y + RADIUS][open.x - hit.x + RADIUS] = true;
	GroundVector normal { 0, 0 };
	while (!todo.empty()) {
		const SearchmapPoint cell = todo.back();
		todo.pop_back();
		normal.x += cell.x - hit.x;
		normal.y += cell.y - hit.y;
		for (const Point& side : { Point(1, 0), Point(-1, 0), Point(0, 1), Point(0, -1) }) {
			const SearchmapPoint next(cell.x + side.x, cell.y + side.y);
			const int dx = next.x - hit.x;
			const int dy = next.y - hit.y;
			if (dx * dx + dy * dy > RADIUS * RADIUS || seen[dy + RADIUS][dx + RADIUS]) continue;
			seen[dy + RADIUS][dx + RADIUS] = true;
			if (!IsWall(map, next)) todo.push_back(next);
		}
	}
	return normal;
}

// The direction after a hit. open: the last point before the wall, hit: the first point in the wall
static GroundVector ReflectFromWall(const Map* map, const Point& open, const Point& hit, const GroundVector& way)
{
	// the next pixels in this direction are open
	auto isFree = [&](const GroundVector& v) {
		constexpr int PIXELS = 6;
		const float_t length = std::hypot(v.x * 16, v.y * 12);
		for (int i = 1; i <= PIXELS; ++i) {
			const Point step(static_cast<int>(std::lround(v.x * 16 * i / length)), static_cast<int>(std::lround(v.y * 12 * i / length)));
			if (IsWall(map, open + step)) return false;
		}
		return true;
	};

	const SearchmapPoint a(open);
	const SearchmapPoint b(hit);
	const GroundVector normal = GetWallNormal(map, a, b);
	const float_t into = way.Dot(normal);
	if (into < 0) {
		const float_t factor = 2 * into / normal.Dot(normal);
		const GroundVector mirrored { way.x - factor * normal.x, way.y - factor * normal.y };
		if (isFree(mirrored)) return mirrored;
	}

	// a narrow place: use the side of the cell
	const bool sideX = a.x != b.x && IsWall(map, SearchmapPoint(b.x, a.y));
	const bool sideY = a.y != b.y && IsWall(map, SearchmapPoint(a.x, b.y));
	if (sideX != sideY) {
		const GroundVector mirrored { sideX ? -way.x : way.x, sideY ? -way.y : way.y };
		if (isFree(mirrored)) return mirrored;
	}
	return { -way.x, -way.y };
}

Path Map::GetBouncePath(const Point& origin, const Point& start, const Point& dest, std::vector<size_t>& bounces) const
{
	constexpr size_t MAX_BOUNCES = 100;
	const Size& mapSize = PropsSize();
	bounces.clear();
	Path path;

	Point from = start;
	bool inWall = IsWall(this, origin);
	if (inWall) {
		// a trap or a door: the path starts in the wall and leaves it
		inWall = IsWall(this, start);
	} else {
		// a caster next to a wall: do not start in the wall or behind it
		const Point diff = start - origin;
		const int length = Distance(origin, start);
		Point open = origin;
		for (int step = 1; step <= length; ++step) {
			const Point p(origin.x + diff.x * step / length, origin.y + diff.y * step / length);
			if (IsWall(this, p)) {
				from = open;
				break;
			}
			open = p;
		}
	}

	GroundVector way { (dest.x - from.x) / float_t(16), (dest.y - from.y) / float_t(12) };
	path.AppendStep(PathNode { from, GetOrient(from, dest) });
	while (true) {
		const Point diff = way.ToPixels();
		const int length = Distance(from, from + diff);
		const orient_t orient = GetOrient(from, from + diff);
		Point open = from;
		Point hit;
		int step = 0;
		for (; step < length; ++step) {
			const Point p(from.x + diff.x * step / length, from.y + diff.y * step / length);
			// the path ends at the border of the area
			if (p.x < 0 || p.y < 0 || p.x > mapSize.w * 16 || p.y > mapSize.h * 12) return path;
			const bool wall = IsWall(this, p);
			if (wall && !inWall) {
				hit = p;
				break;
			}
			inWall = wall;
			// one node for two pixels, as GetLinePath
			if (step % 2) {
				path.nodes.back().point = p;
			} else {
				path.AppendStep(PathNode { p, orient });
			}
			open = p;
		}
		if (step >= length || bounces.size() == MAX_BOUNCES) return path;

		const float_t rest = 1 - float_t(std::max(0, step - 1)) / length;
		way = ReflectFromWall(this, open, hit, { way.x * rest, way.y * rest });
		from = open;
		bounces.push_back(path.Size());
	}
}

PathNode Map::GetLineEnd(const Point& p, int steps, orient_t orient) const
{
	PathNode lineEnd;
	lineEnd.point.x = p.x + steps * SEARCHMAP_SQUARE_DIAGONAL * dxRand[orient];
	lineEnd.point.y = p.y + steps * SEARCHMAP_SQUARE_DIAGONAL * dyRand[orient];
	const Size& mapSize = PropsSize();
	lineEnd.point = Clamp(lineEnd.point, Point(1, 1), Point((mapSize.w - 1) * 16, (mapSize.h - 1) * 12));
	lineEnd.orient = GetOrient(p, lineEnd.point);
	return lineEnd;
}

// The same conditions as in SpellCore, for a caster at the point p
bool Map::IsInGoalRange(const Point& p, const Point& d, const GoalRange& range, const Actor* caller) const
{
	auto distance = std::max<float_t>(0, std::hypot(p.x - d.x, p.y - d.y) - range.circles);
	if (static_cast<unsigned int>(distance) > static_cast<unsigned int>(Feet2Pixels(range.feet, AngleFromPoints(p, d)))) return false;
	return !range.sight || IsVisibleLOS(SearchmapPoint(p), SearchmapPoint(d), caller);
}

Path Map::FindPathInRange(const Point& s, const Point& d, unsigned int size, unsigned int minDistance, int flags, const Actor* caller, const GoalRange& range)
{
	Path path = FindPath(s, d, size, minDistance, flags, caller);
	if (!range || (path && IsInGoalRange(path.nodes.back().point, d, range, caller))) return path;

	Path inRange = FindPath(s, d, size, minDistance, flags, caller, range);
	// not in turn-based mode: walk to a point that a bumpable actor blocks
	if (!inRange && !core->IsTurnBased() && caller && caller->ValidTarget(GA_CAN_BUMP)) {
		inRange = FindPath(s, d, size, minDistance, flags & ~PF_ACTORS_ARE_BLOCKING, caller, range);
	}
	if (inRange) return inRange;

	// No point is in range. Go as near as possible, but do not walk again and again in the same place.
	if (path && SearchmapPoint(path.nodes.back().point) == SearchmapPoint(s)) return {};
	return path;
}

// Find a path from start to goal, ending at the specified distance from the
// target (the goal must be in sight of the end, if PF_SIGHT is specified)
// With a range, the path ends only at a point in this range of the target.
Path Map::FindPath(const Point& s, const Point& d, const unsigned int size, unsigned int minDistance, int flags, const Actor* caller, const GoalRange& range)
{
	TRACY(ZoneScoped);

	traversabilityCache.Update();

	if (InDebugMode(DebugMode::PATHFINDER))
		Log(DEBUG, "FindPath", "s = {}, d = {}, caller = {}, dist = {}, size = {}",
		    s, d,
		    fmt::WideToChar { caller ? caller->GetShortName() : u"nullptr" },
		    minDistance, size);
	const bool actorsAreBlocking = flags & PF_ACTORS_ARE_BLOCKING;
	const auto blockingTraversabilityValue = actorsAreBlocking ? TraversabilityCache::TraversabilityCellValueActor : TraversabilityCache::TraversabilityCellValueActorNonTraversable;

	// TODO: we could optimize this function further by doing everything in SearchmapPoint and converting at the end
	SearchmapPoint smptDest0 { d };
	NavmapPoint nmptDest = d;
	NavmapPoint nmptSource = s;
	if (!range && !(GetBlockedInRadiusTile(smptDest0, size) & PathMapFlags::PASSABLE)) {
		// If the desired target is blocked, find the path
		// to the nearest reachable point.
		// Also avoid bumping a still actor out of its position,
		// but stop just before it
		orient_t direction = GetOrient(nmptDest, nmptSource);
		AdjustPositionDirected(nmptDest, direction, size, minDistance);
	}

	if (nmptDest == nmptSource) return {};

	SearchmapPoint smptSource { nmptSource };
	SearchmapPoint smptDest { nmptDest };

	if (!range && minDistance < size && !(GetBlockedInRadiusTile(smptDest, size) & (PathMapFlags::PASSABLE | PathMapFlags::ACTOR))) {
		Log(DEBUG, "FindPath", "{} can't fit in destination", fmt::WideToChar { caller ? caller->GetShortName() : u"nullptr" });
		return {};
	}

	const Size& mapSize = PropsSize();
	if (!mapSize.PointInside(smptSource)) return {};

	const auto getChildBlockedStatusFn = size > 2 ? &Map::GetChildBlockedStatusForBigSize : &Map::GetChildBlockedStatusForSmallSize;

	// Initialize data structures
	const size_t mapCellsCount = mapSize.Area();

	// make most data storage for this algorithm static, to avoid memory allocations;
	// each run we just clear the storage, which is keeping the underlying allocated memory at hand
	static BucketPriorityQueue open;
	static std::vector<bool> isClosed;
	static std::vector<NavmapPoint> parents;
	static std::vector<unsigned short> distFromStart;

	// resize if needed (in case of a map change; probably can be done once, when new map is loaded)
	if (isClosed.size() != mapCellsCount) {
		parents.resize(mapCellsCount);
		distFromStart.resize(mapCellsCount);
	}

	// cleanup
	open.Clear();
	isClosed.clear();
	isClosed.resize(mapCellsCount, false);
	// `.clear() + .resize()` is generally more performant than `memset` in cases where we have relatively small
	// number of elements, while memset performs better for large vectors
	memset(static_cast<void*>(parents.data()), 0, sizeof(decltype(parents)::value_type) * mapCellsCount);
	memset(static_cast<void*>(distFromStart.data()), 255, sizeof(decltype(distFromStart)::value_type) * mapCellsCount);

	// begin algo init
	distFromStart[smptSource.y * mapSize.w + smptSource.x] = 0;
	parents[smptSource.y * mapSize.w + smptSource.x] = nmptSource;

	open.Push(nmptSource, 0);

	bool foundPath = false;
	unsigned int squaredMinDist = minDistance * minDistance;

	// Weighted heuristic. Finds sub-optimal paths but should be quite a bit faster
	// In TBC mode with PF_PRECISE, use weight 1.0 for optimal paths
	const float_t HEURISTIC_WEIGHT = (flags & PF_PRECISE) ? 1.0f : 1.5f;
	auto getHeuristic = [&](const SearchmapPoint& smptChild, const int& smptChildIdx) {
		// Calculate heuristic
		const int xDist = smptChild.x - smptDest.x;
		const int yDist = smptChild.y - smptDest.y;
		// Tie-breaking used to smooth out the path
		const int dxCross = smptDest.x - smptSource.x;
		const int dyCross = smptDest.y - smptSource.y;
		const int crossProduct = std::abs(xDist * dyCross - yDist * dxCross) >> 3;
		const float distance = std::hypotf(xDist, yDist);
		const float heuristic = HEURISTIC_WEIGHT * (distance + crossProduct);
		const float estDist = distFromStart[smptChildIdx] + heuristic;
		return estDist;
	};

	while (!open.IsEmpty()) {
		const NavmapPoint nmptCurrent = open.Pop();

		const SearchmapPoint smptCurrent { nmptCurrent };
		const int smptCurrentIdx = smptCurrent.y * mapSize.w + smptCurrent.x;
		if (parents[smptCurrentIdx].IsZero()) {
			continue;
		}

		if (range) {
			if (parents[smptCurrentIdx] != nmptCurrent && IsInGoalRange(nmptCurrent, d, range, caller)) {
				smptDest = smptCurrent;
				nmptDest = nmptCurrent;
				foundPath = true;
				break;
			}
		} else if (smptCurrent == smptDest) {
			nmptDest = nmptCurrent;
			foundPath = true;
			break;
		}

		if (!range && minDistance &&
		    parents[smptCurrentIdx] != nmptCurrent &&
		    SquaredDistance(nmptCurrent, nmptDest) < squaredMinDist &&
		    (!(flags & PF_SIGHT) || IsVisibleLOS(smptCurrent, smptDest0, caller))) { // FIXME: should probably be smptDest
			smptDest = smptCurrent;
			nmptDest = nmptCurrent;
			foundPath = true;
			break;
		}

		isClosed[smptCurrentIdx] = true;

		for (size_t i = 0; i < DEGREES_OF_FREEDOM; i++) {
			const NavmapPoint nmptChild(nmptCurrent.x + 16 * dxAdjacent[i], nmptCurrent.y + 12 * dyAdjacent[i]);
			const SearchmapPoint smptChild { nmptChild };
			// Outside map
			if (smptChild.x < 0 || smptChild.y < 0 || smptChild.x >= mapSize.w || smptChild.y >= mapSize.h) continue;
			// Already visited
			int smptChildIdx = smptChild.y * mapSize.w + smptChild.x;
			if (isClosed[smptChildIdx]) continue;

			const PathMapFlags childBlockStatus = (this->*getChildBlockedStatusFn)(smptChild, size);
			// In TBC mode the actors block the coarse path, the route goes around them; in real-time keep 0.9.5 behaviour
			const PathMapFlags blockMask = core->IsTurnBased() ? PathMapFlags::PASSABLE : (PathMapFlags::PASSABLE | PathMapFlags::ACTOR);
			bool childBlocked = !(childBlockStatus & blockMask);
			if (childBlocked) continue;

			// If there's an actor, check it can be bumped away
			const auto navmapCellTraversability = traversabilityCache.GetCellData(nmptChild.y * mapSize.w * 16 + nmptChild.x);
			bool childIsUnbumpable = navmapCellTraversability.occupyingActor != caller && navmapCellTraversability.state >= blockingTraversabilityValue;
			if (childIsUnbumpable) continue;

			SearchmapPoint smptCurrent2 { nmptCurrent };
			NavmapPoint nmptParent = parents[smptCurrent2.y * mapSize.w + smptCurrent2.x];
			SearchmapPoint smptParent { nmptParent };
			unsigned short oldDist = distFromStart[smptChildIdx];

			// Lazy Theta star*
			unsigned short newDist = distFromStart[smptParent.y * mapSize.w + smptParent.x] + Distance(smptParent, smptChild);
			if (newDist < oldDist) {
				parents[smptChildIdx] = nmptParent;
				distFromStart[smptChildIdx] = newDist;
			}

			if (distFromStart[smptChildIdx] < oldDist) {
				// Theta-star path if there is LOS
				// so far the searchmap grid appears too coarse to play on, see #2261
				//if (!IsWalkableTo(smptParent, smptChild, actorsAreBlocking, caller)) {
				if (!IsWalkableTo(nmptParent, nmptChild, actorsAreBlocking, caller)) {
					// Fall back to A-star path
					distFromStart[smptChildIdx] = std::numeric_limits<unsigned short>::max();
					// Find already visited neighbour with shortest: path from start + path to child
					for (size_t j = 0; j < DEGREES_OF_FREEDOM; j++) {
						NavmapPoint nmptVis(nmptChild.x + 16 * dxAdjacent[j], nmptChild.y + 12 * dyAdjacent[j]);
						SearchmapPoint smptVis { nmptVis };
						// Outside map
						if (smptVis.x < 0 || smptVis.y < 0 || smptVis.x >= mapSize.w || smptVis.y >= mapSize.h) continue;
						// Only consider already visited
						if (!isClosed[smptVis.y * mapSize.w + smptVis.x]) continue;

						unsigned short oldVisDist = distFromStart[smptChildIdx];
						newDist = distFromStart[smptVis.y * mapSize.w + smptVis.x] + Distance(smptVis, smptChild);
						if (newDist < oldVisDist) {
							parents[smptChildIdx] = nmptVis;
							distFromStart[smptChildIdx] = newDist;
						}
					}
					if (distFromStart[smptChildIdx] >= oldDist) continue;
				}

				const float newCost = getHeuristic(smptChild, smptChildIdx);
				open.Push(nmptChild, newCost);
			}
		}
	}

	if (foundPath) {
		Path resultPath;
		NavmapPoint nmptCurrent = nmptDest;
		NavmapPoint nmptParent;
		SearchmapPoint smptCurrent { nmptCurrent };
		while (!resultPath || nmptCurrent != parents[smptCurrent.y * mapSize.w + smptCurrent.x]) {
			nmptParent = parents[smptCurrent.y * mapSize.w + smptCurrent.x];
			PathNode newStep { nmptCurrent, S };
			// movement in general allows characters to walk backwards given that
			// the destination is behind the character (within a threshold), and
			// that the distance isn't too far away
			// we approximate that with a relaxed collinearity check and intentionally
			// skip the first step, otherwise it doesn't help with iwd beetles in ar1015
			if (flags & PF_BACKAWAY && resultPath && std::abs(area2(nmptCurrent, resultPath.GetStep(0).point, nmptParent)) < 300) {
				newStep.orient = GetOrient(nmptCurrent, nmptParent);
			} else {
				newStep.orient = GetOrient(nmptParent, nmptCurrent);
			}

			resultPath.PrependStep(std::move(newStep));
			nmptCurrent = nmptParent;

			smptCurrent = SearchmapPoint(nmptCurrent);
		}
		return resultPath;
	} else if (InDebugMode(DebugMode::PATHFINDER)) {
		if (caller) {
			Log(DEBUG, "FindPath", "Pathing failed for {}", fmt::WideToChar { caller->GetShortName() });
		} else {
			Log(DEBUG, "FindPath", "Pathing failed");
		}
	}

	return {};
}

void Map::NormalizeDeltas(float_t& dx, float_t& dy, const float_t factor)
{
	constexpr float_t STEP_RADIUS = 2.0;

	const float_t ySign = std::copysign(1.0f, dy);
	const float_t xSign = std::copysign(1.0f, dx);
	dx = std::fabs(dx);
	dy = std::fabs(dy);
	const float_t dxOrig = dx;
	const float_t dyOrig = dy;
	if (dx == 0.0) {
		dy = STEP_RADIUS * 0.75f;
	} else if (dy == 0.0) {
		dx = STEP_RADIUS;
	} else {
		const float_t q = STEP_RADIUS / std::hypotf(dx, dy);
		dx = dx * q;
		dy = dy * q * 0.75f;
	}
	dx = std::min(dx * factor, dxOrig);
	dy = std::min(dy * factor, dyOrig);
	dx = std::ceil(dx) * xSign;
	dy = std::ceil(dy) * ySign;
}

}
