// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GUI/GameControl.h"

#include "damages.h"
#include "ie_cursors.h"
#include "ie_stats.h"

#include "CharAnimations.h"
#include "DialogHandler.h"
#include "DisplayMessage.h"
#include "GUIScriptInterface.h"
#include "Game.h"
#include "GameData.h"
#include "GlobalTimer.h"
#include "Interface.h"
#include "KeyActions.h"
#include "KeyMap.h"
#include "Map.h"
#include "PathFinder.h"
#include "RNG.h"
#include "ScriptEngine.h"
#include "Spell.h"
#include "TileMap.h"

#include "GUI/Button.h"
#include "GUI/EventMgr.h"
#include "GUI/TBCPanelControl.h"
#include "GUI/TextArea.h"
#include "GUI/WindowManager.h"
#include "GameScript/GSUtils.h"
#include "Scriptable/Container.h"
#include "Scriptable/Door.h"
#include "Scriptable/InfoPoint.h"
#include "Strings/Translation.h"
#include "Video/Perf.h"
#include "Video/Video.h"
#include "fmt/ranges.h"

#include <array>

namespace GemRB {

constexpr uint8_t FORMATIONSIZE = 10;
using formation_t = std::array<Point, FORMATIONSIZE>;

class Formations {
	std::vector<formation_t> formations;

	Formations() noexcept
	{
		//TODO:
		//There could be a custom formation which is saved in the save game
		//alternatively, all formations could be saved in some compatible way
		//so it doesn't cause problems with the original engine
		AutoTable tab = gamedata->LoadTable("formatio");
		if (!tab) {
			// fallback
			formations.emplace_back();
			return;
		}
		auto formationcount = tab->GetRowCount();
		formations.resize(formationcount);
		for (unsigned int i = 0; i < formationcount; i++) {
			for (uint8_t j = 0; j < FORMATIONSIZE; j++) {
				Point p(tab->QueryFieldSigned<int>(i, j * 2), tab->QueryFieldSigned<int>(i, j * 2 + 1));
				formations[i][j] = p;
			}
		}
	}

public:
	static const formation_t& GetFormation(size_t formation) noexcept
	{
		static const Formations formations;
		formation = std::min(formation, formations.formations.size() - 1);
		return formations.formations[formation];
	}
};

static const ResRef TestSpell = "SPWI207";

uint32_t GameControl::DebugFlags = 0;
uint8_t GameControl::DebugPropVal = 0;
double GameControl::zoomWish = 0;

// The name of a key in the configuration. 0: no key.
static KeyboardKey ZoomKey(const std::string& option, const std::string& name)
{
	static const std::map<std::string, KeyboardKey> names {
		{ "pageup", GEM_PGUP }, { "pagedown", GEM_PGDOWN }, { "home", GEM_HOME }, { "end", GEM_END }, { "delete", GEM_DELETE }
	};
	std::string lower;
	for (char c : name) {
		if (c != ' ') lower += static_cast<char>(tolower(static_cast<unsigned char>(c)));
	}
	if (lower.empty() || lower == "none") return 0;
	const auto it = names.find(lower);
	if (it != names.end()) return it->second;
	if (lower.length() == 1 && lower[0] > ' ' && lower[0] < 0x7f) return static_cast<KeyboardKey>(lower[0]);
	if (lower[0] == 'f') {
		const int number = atoi(lower.c_str() + 1);
		if (number >= 1 && number <= 16 && lower == fmt::format("f{}", number)) return GEM_FUNCTIONX(number);
	}
	Log(WARNING, "GameControl", "{}={} is not a key: use PageUp, PageDown, Home, End, Delete, F1 to F16, one character, or none.", option, name);
	return 0;
}

static Actor* GetMainSelectedActor()
{
	// in turn-based mode, an order is for the actor with the turn, also when it is not a party member
	auto actor = core->GetSelectedTurnBasedActor();
	if (actor) return actor;
	actor = core->GetFirstSelectedPC(false);
	if (actor) return actor;
	return core->GetFirstSelectedActor();
}

//If one of the actors has tracking on, the gamecontrol needs to display
//arrow markers on the edges to point at detected monsters
//tracterID is the tracker actor's global ID
//distance is the detection distance
void GameControl::SetTracker(const Actor* actor, ieDword dist)
{
	trackerID = actor->GetGlobalID();
	distance = dist;
}

// The pixels of the screen for one pixel of the map at 100%, as a part of the scale of the GUI
static double MapBase()
{
	const int density = VideoDriver->GuiDensity();
	const int scale = core->config.MapScale;
	return density > 1 && scale > 0 ? double(scale) / density : 1.0;
}

GameControl::GameControl(const Region& frame)
	: View(frame), zoomView(frame.size, MapBase()), viewport(Point { 0, 0 }, frame.size)
{
	this->AlwaysRun = core->GetDictionary().Get("Always Run", 0);

	ResetTargetMode();
	SetCursor(nullptr);

	int lookup = core->GetDictionary().Get("Center", 0);
	if (lookup) {
		screenFlags.Set(ScreenFlags::AlwaysCenter);
	}
	// the game always starts paused so nothing happens till we are ready
	dialoghandler = std::make_unique<DialogHandler>();

	EventMgr::EventCallback cb = METHOD_CALLBACK(&GameControl::OnGlobalMouseMove, this);
	eventMonitors[0] = EventMgr::RegisterEventMonitor(cb, Event::MouseMoveMask);
	EventMgr::EventCallback cb2 = METHOD_CALLBACK(&GameControl::DispatchEvent, this);
	eventMonitors[1] = EventMgr::RegisterEventMonitor(cb2, Event::KeyDownMask);

	const auto& config = core->config;
	if (zoomWish == 0) zoomWish = zoomView.Base() * config.ZoomDefault / 100.0;
	zoomInKey = ZoomKey("ZoomInKey", config.ZoomInKey);
	zoomOutKey = ZoomKey("ZoomOutKey", config.ZoomOutKey);
	zoomResetKey = ZoomKey("ZoomResetKey", config.ZoomResetKey);
	using Filter = VideoBuffer::Placement::Filter;
	if (config.ZoomFilter == "linear") {
		zoomFilter = Filter::Linear;
	} else if (config.ZoomFilter == "nearest") {
		zoomFilter = Filter::Nearest;
	} else if (config.ZoomFilter != "sharp") {
		Log(WARNING, "GameControl", "ZoomFilter={} is not correct: use sharp, linear or nearest. The value is sharp.", config.ZoomFilter);
	}
	zoomKeyFilter = EventMgr::RegisterKeyFilter(METHOD_CALLBACK(&GameControl::OnZoomKey, this));
}

GameControl::~GameControl()
{
	for (unsigned long eventMonitor : eventMonitors) {
		EventMgr::UnRegisterEventMonitor(eventMonitor);
	}
	EventMgr::UnRegisterKeyFilter(zoomKeyFilter);
}

//returns a single point offset for a formation
//formation: the formation type
//pos: the actor's slot ID
Point GameControl::GetFormationOffset(size_t formation, uint8_t pos) const
{
	pos = std::min<uint8_t>(pos, FORMATIONSIZE - 1);
	return Formations::GetFormation(formation)[pos];
}

Point GameControl::GetFormationPoint(const Point& origin, size_t pos, float_t angle, const std::vector<Point>& exclude) const
{
	Point vec;

	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();
	assert(area);

	static constexpr int radius = 36 / 2; // 36 diameter is copied from make_formation.py
	const auto& formationid = game->GetFormation();
	const auto& formation = Formations::GetFormation(formationid);

	Point stepVec;
	int direction = (pos % 2 == 0) ? 1 : -1;

	/* Correct for the innate orientation of the points.  */
	angle += M_PI_2;

	if (pos < FORMATIONSIZE) {
		// calculate new coordinates by rotating formation around (0,0)
		vec = RotatePoint(formation[pos], angle);
		stepVec.y = radius;
	} else {
		// create a line formation perpendicular to the formation start point and beginning at the last point
		// of the formation table. Alternate between +90 degrees and -90 degrees to keep it balanced
		// the formation table is created along the x axis starting at (0,0)
		Point p = formation[FORMATIONSIZE - 1];
		vec = RotatePoint(p, angle);
		stepVec.x = radius * direction;
	}

	vec.y *= 0.75f; // isometric projection
	Point dest = vec + origin;
	int step = 0;
	constexpr int maxStep = 4;
	float_t stepAngle = 0.0;
	const Point& start = vec;

	auto NextDest = [&]() {
		// adjust the point if the actor cant get to `dest`
		// we do this by sweeping an M_PI arc a `radius` (stepVec) away from the point
		// and oriented according to `direction`
		// if nothing is found, reset to `start` and increase the `stepVec` and sweep again
		// each incremental sweep step the `stepAngle` increment shrinks because we have more area to fit
		// if nothing is found after `maxStep` sweeps we just give up and leave it to the path finder to work out

		// FIXME: we should precalculate these into a table and use step as an index
		// there is a precission/rounding problem here with comparing against M_PI
		// and we may not use one of the arc end points
		stepAngle += (M_PI_4 / (step + 1)) * direction;
		if (stepAngle > M_PI || stepAngle < -M_PI) {
			++step;
			stepAngle = 0.0;
			if (stepVec.y != 0) {
				stepVec.y += radius;
			} else {
				stepVec.x += radius * direction;
			}
		}

		Point rotated = RotatePoint(stepVec, angle + stepAngle);
		rotated.y *= 0.75f; // isometric projection
		return origin + start + rotated;
	};

	while (step < maxStep) {
		auto it = std::find_if(exclude.begin(), exclude.end(), [&](const Point& p) {
			// look for points within some radius
			return p.IsWithinRadius(radius, dest);
		});

		if (it != exclude.end()) {
			dest = NextDest();
			continue;
		}

		if (area->IsExplored(dest) && !(area->GetBlocked(dest) & (PathMapFlags::PASSABLE | PathMapFlags::ACTOR))) {
			dest = NextDest();
			continue;
		}

		break;
	}

	if (step == maxStep) {
		// we never found a suitable point
		// to garauntee a point that is reachable just fall back to origin
		// let the pathfinder sort it out
		return origin;
	}

	return dest;
}

GameControl::FormationPoints GameControl::GetFormationPoints(const Point& origin, const std::vector<Actor*>& actors,
							     float_t angle) const
{
	FormationPoints formation;
	for (size_t i = 0; i < actors.size(); ++i) {
		formation.emplace_back(GetFormationPoint(origin, i, angle, formation));
	}
	return formation;
}

void GameControl::DrawFormation(const std::vector<Actor*>& actors, const Point& formationPoint, float_t angle) const
{
	std::vector<Point> formationPoints = GetFormationPoints(formationPoint, actors, angle);
	for (size_t i = 0; i < actors.size(); ++i) {
		DrawTargetReticle(actors[i], formationPoints[i] - viewport.origin);
	}
}

void GameControl::ClearMouseState()
{
	isSelectionRect = false;
	isFormationRotation = false;

	SetCursor(nullptr);
}

// generate an action to do the actual movement
// only PST supports RunToPoint
void GameControl::CreateMovement(Actor* actor, const Point& p, bool append, bool tryToRun) const
{
	Holder<Action> action;
	tryToRun = tryToRun || AlwaysRun;

	if (append) {
		action = GenerateAction(fmt::format("AddWayPoint([{}.{}])", p.x, p.y));
		assert(action);
	} else {
		//try running (in PST) only if not encumbered
		if (tryToRun && CanRun(actor)) {
			action = GenerateAction(fmt::format("RunToPoint([{}.{}])", p.x, p.y));
		}

		// check again because GenerateAction can fail (non PST)
		if (!action) {
			action = GenerateAction(fmt::format("MoveToPoint([{}.{}])", p.x, p.y));
			if (overMe && overMe->Type == ST_TRAVEL) {
				// gemrb extension to make travel through nearly blocked regions less painful
				action->int0Parameter = MAX_TRAVELING_DISTANCE / 10; // empirical
			}
		}
	}

	actor->CommandActor(std::move(action), !append);
	actor->Destination = p; // just to force target reticle drawing if paused
}

// can we handle it (no movement impairments)?
bool GameControl::CanRun(const Actor* actor) const
{
	if (!actor) return false;
	// only a test: a game without this action must not log an error
	static bool hasRun = GenerateAction("RunToPoint([0.0])", true) != nullptr;
	if (!hasRun) return false;
	return actor->GetEncumbranceFactor(true) == 1;
}

bool GameControl::ShouldRun(const Actor* actor) const
{
	return CanRun(actor) && AlwaysRun;
}

// Draws arrow markers along the edge of the game window
void GameControl::DrawArrowMarker(const Point& p, const Color& color) const
{
	const WindowManager* wm = core->GetWindowManager();
	auto lock = wm->DrawHUD();

	const Region& bounds = Viewport();
	if (bounds.PointInside(p)) return;

	orient_t dir = GetOrient(bounds.Center(), p);
	Holder<Sprite2D> arrow = core->GetScrollCursorSprite(dir, 0);

	const Point& dp = ConvertPointFromMap(bounds.Intercept(p));
	VideoDriver->BlitGameSprite(arrow, dp, BlitFlags::COLOR_MOD | BlitFlags::BLENDED, color);
}

void GameControl::DrawTargetReticle(uint16_t size, const Color& color, const Point& p, int radialOffset) const
{
	uint8_t offset = GlobalColorCycle.Step() >> 1;
	BasePoint offsetH = BasePoint(offset, 0);
	BasePoint offsetV = BasePoint(0, offset);

	/* segments should not go outside selection radius */
	uint16_t xradius = (size * 4) - 5 + radialOffset;
	uint16_t yradius = (size * 3) - 5 + radialOffset;
	const Size s(xradius * 2, yradius * 2);
	const Region r(p - s.Center(), s);

	std::vector<BasePoint> points = PlotEllipse(r);
	assert(points.size() % 4 == 0);

	// a line bisecting the ellipse diagonally
	const Point adj(size + 1, 0);
	BasePoint b1 = r.origin - adj;
	BasePoint b2 = r.Maximum() + adj;

	size_t i = 0;
	// points are ordered per quadrant, so we can process 4 each iteration
	// at first, 2 points will be the left segment and 2 will be the right segment
	for (; i < points.size(); i += 4) {
		// each point is in a different quadrant
		const BasePoint& q1 = points[i];
		const BasePoint& q2 = points[i + 1];
		const BasePoint& q3 = points[i + 2];
		const BasePoint& q4 = points[i + 3];

		if (left(b1, b2, q1)) {
			// remaining points are top and bottom segments
			break;
		}

		VideoDriver->DrawPoint(q1 + offsetH, color);
		VideoDriver->DrawPoint(q2 - offsetH, color);
		VideoDriver->DrawPoint(q3 - offsetH, color);
		VideoDriver->DrawPoint(q4 + offsetH, color);
	}

	assert(i < points.size() - 4);

	// the current points are the ends of the side segments
	BasePoint p2(p);
	VideoDriver->DrawLine(points[i++] + offsetH, p2 + offsetH, color); // begin right segment
	VideoDriver->DrawLine(points[i++] - offsetH, p2 - offsetH, color); // begin left segment
	VideoDriver->DrawLine(points[i++] - offsetH, p2 - offsetH, color); // end left segment
	VideoDriver->DrawLine(points[i++] + offsetH, p2 + offsetH, color); // end right segment

	b1 = r.origin + adj;
	b2 = r.Maximum() - adj;

	// skip the void between segments
	for (; i < points.size(); i += 4) {
		if (left(b1, b2, points[i])) {
			break;
		}
	}

	// the current points are the ends of the top/bottom segments
	VideoDriver->DrawLine(points[i++] + offsetV, p2 + offsetV, color); // begin top segment
	VideoDriver->DrawLine(points[i++] + offsetV, p2 + offsetV, color); // end top segment
	VideoDriver->DrawLine(points[i++] - offsetV, p2 - offsetV, color); // begin bottom segment
	VideoDriver->DrawLine(points[i++] - offsetV, p2 - offsetV, color); // end bottom segment

	// remaining points are top/bottom segments
	for (; i < points.size(); i += 4) {
		const BasePoint& q1 = points[i];
		const BasePoint& q2 = points[i + 1];
		const BasePoint& q3 = points[i + 2];
		const BasePoint& q4 = points[i + 3];

		VideoDriver->DrawPoint(q1 + offsetV, color);
		VideoDriver->DrawPoint(q2 + offsetV, color);
		VideoDriver->DrawPoint(q3 - offsetV, color);
		VideoDriver->DrawPoint(q4 - offsetV, color);
	}
}

void GameControl::DrawTargetReticle(const Movable* target, const Point& p, int offset) const
{
	int size = target->CircleSize2Radius();
	const Color& green = target->selectedColor;
	const Color& color = (target->Over) ? GlobalColorCycle.Blend(target->overColor, green) : green;

	DrawTargetReticle(size, color, p, offset);
}

void GameControl::WillDraw(const Region& /*drawFrame*/, const Region& /*clip*/)
{
	{
		Perf::Zone zone("zoom");
		UpdateTurnCamera();
		UpdateZoom();
		UpdateDialogCamera();
	}
	// after the zoom: the move of the turn gives the center of the view
	core->timer.DoGlide();
	{
		Perf::Zone zone("cursor");
		UpdateLastActorAfterMove();
		UpdateCursor();
	}
	{
		Perf::Zone zone("route");
		UpdateTurnBasedRoute();
	}
	{
		Perf::Zone zone("areapreview");
		UpdateAreaPreview();
	}
	{
		Perf::Zone zone("lootcircle");
		UpdateLootCircle();
	}
	{
		Perf::Zone zone("threatrange");
		UpdateThreatRange();
	}

	bool update_scripts = !(DialogueFlags & DF_FREEZE_SCRIPTS);

	// handle keeping the actor in the spotlight, but only when unpaused
	if (screenFlags.Test(ScreenFlags::AlwaysCenter) && update_scripts) {
		const Actor* star = core->GetFirstSelectedActor();
		if (star) {
			vpVector = ConvertPointFromMap(star->Pos) - Point(frame.w / 2, frame.h / 2);
		}
	}

	// Prevent key scrolling from continuing when another window opens
	// with key files, the scroll keys also work on the area map
	const KeyActions* keyActions = core->GetKeyActions();
	const bool onAreaMap = keyActions && keyActions->Place() == KeyActions::AreaMap;
	if (scrollKeysActive && !IsReceivingEvents() && !onAreaMap) {
		scrollKeysDown = scrollKeysActive = 0;
		vpVector.reset();
	}

	const bool playerScrolls = !vpVector.IsZero() && !screenFlags.Test(ScreenFlags::AlwaysCenter);
	if (playerScrolls) PlayerMovedCamera();
	if (!vpVector.IsZero() && MoveViewportBy(vpVector)) {
		if ((Flags() & IgnoreEvents) == 0 && !scrollKeysActive && core->GetMouseScrollSpeed() && !screenFlags.Test(ScreenFlags::AlwaysCenter)) {
			orient_t orient = GetOrient(Point(), vpVector);
			// set these cursors on game window so they are universal
			window->SetCursor(core->GetScrollCursorSprite(orient, numScrollCursor));

			numScrollCursor = (numScrollCursor + 1) % 15;
		}
	} else if (!window->IsDisabled()) {
		// an item on the pointer stays: the loot window is open over the map
		const ItemDragOp* item = core->GetDraggedItem();
		window->SetCursor(item ? item->cursor : nullptr);
	}

	const Map* area = CurrentArea();
	if (!area) return;

	if (HasWorldBuffer() && worldBuffer && !NeedsDraw()) {
		// the map does not change: show the last frame again
		window->LayerOver(worldBuffer, false);
	}

	int flags = GA_NO_DEAD | GA_NO_UNSCHEDULED | GA_SELECT | GA_NO_ENEMY | GA_NO_NEUTRAL;
	auto ab = area->GetActorsInRect(SelectionRect(), flags);

	for (Actor* act : highlighted) {
		act->SetOver(false);
	}

	highlighted.clear();
	for (Actor* actor : ab) {
		if (actor->GetStat(IE_EA) > EA_CONTROLLABLE) continue;
		actor->SetOver(true);
		highlighted.push_back(actor);
	}
}

// FIXME: some of this should happen during mouse events
void GameControl::OutlineInfoPoints() const
{
	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();

	for (const auto& infoPoint : area->TMap->GetInfoPoints()) {
		infoPoint->Highlight = false;

		if (infoPoint->VisibleTrap(0)) {
			if (overMe == infoPoint.get() && targetMode != TargetMode::None) {
				infoPoint->outlineColor = displaymsg->GetColor(GUIColors::HOVERTARGETABLE);
			} else {
				infoPoint->outlineColor = displaymsg->GetColor(GUIColors::TRAPCOLOR);
			}
			infoPoint->Highlight = true;
			continue;
		}
	}
}

// FIXME: some of this should happen during mouse events
void GameControl::OutlineDoors() const
{
	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();

	for (const auto& door : area->TMap->GetDoors()) {
		door->Highlight = false;
		if (door->Flags & DOOR_HIDDEN) {
			continue;
		}

		if (door->Flags & DOOR_SECRET) {
			if (door->Flags & DOOR_FOUND) {
				door->Highlight = true;
				door->outlineColor = displaymsg->GetColor(GUIColors::HIDDENDOOR);
			} else {
				continue;
			}
		}

		// traps always take precedence
		if (door->VisibleTrap(0)) {
			door->Highlight = true;
			door->outlineColor = displaymsg->GetColor(GUIColors::TRAPCOLOR);
			continue;
		}

		if (overMe != door.get()) continue;

		door->Highlight = true;
		if (targetMode != TargetMode::None) {
			if (door->Visible() && door->IsLocked()) {
				// only highlight targetable doors
				door->outlineColor = displaymsg->GetColor(GUIColors::HOVERTARGETABLE);
			}
		} else if (!(door->Flags & DOOR_SECRET)) {
			// mouse over, not in target mode, no secret door
			door->outlineColor = displaymsg->GetColor(GUIColors::HOVERDOOR);
		}
	}
}

// FIXME: some of this should happen during mouse events
void GameControl::OutlineContainers() const
{
	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();

	for (const auto& container : area->TMap->GetContainers()) {
		// a trap that is gone must not keep its frame (B610)
		container->Highlight = false;
		if (container->Flags & CONT_DISABLED) {
			continue;
		}

		if (overMe == container.get()) {
			container->Highlight = true;
			if (targetMode == TargetMode::None) {
				container->outlineColor = displaymsg->GetColor(GUIColors::HOVERCONTAINER);
			} else if (container->IsLocked()) {
				container->outlineColor = displaymsg->GetColor(GUIColors::HOVERTARGETABLE);
			}
		}

		// traps always take precedence
		if (container->VisibleTrap(0)) {
			container->Highlight = true;
			container->outlineColor = displaymsg->GetColor(GUIColors::TRAPCOLOR);
		}
	}
}

void GameControl::DrawTrackingArrows()
{
	if (!trackerID) return;

	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();
	const Actor* actor = area->GetActorByGlobalID(trackerID);
	if (actor) {
		std::vector<Actor*> monsters = area->GetAllActorsInRadius(actor->Pos, GA_NO_DEAD | GA_NO_LOS | GA_NO_UNSCHEDULED, distance);
		for (const auto& monster : monsters) {
			if (monster->IsInExtendedParty()) continue;
			if (monster->GetStat(IE_NOTRACKING)) continue;
			DrawArrowMarker(monster->Pos, ColorBlack);
		}
	} else {
		trackerID = 0;
	}
}

/** Draws the Control on the Output Display */
void GameControl::DrawSelf(const Region& screen, const Region& clip)
{
	const Game* game = core->GetGame();
	Map* area = game->GetCurrentArea();
	if (!area) return;

	OutlineInfoPoints();
	OutlineDoors();
	OutlineContainers();

	uint32_t tmpflags = DebugFlags;
	// with key files, the player can select a different key than Alt
	if (core->GetKeyActions() ? showContainers || EventMgr::GamepadModState(GEM_MOD_ALT) : EventMgr::ModState(GEM_MOD_ALT)) {
		tmpflags |= DEBUG_SHOW_CONTAINERS | DEBUG_SHOW_DOORS;
	}
	//drawmap should be here so it updates fog of war
	{
		Perf::Zone zone("map");
		if (!HasWorldBuffer()) {
			window->DropLayers();
			area->DrawMap(viewport, core->GetFogRenderer(), tmpflags);
		} else {
			DrawZoomedMap(area, tmpflags, clip);
		}
	}

	// The texts, the arrows and all things below are not on the map. The zoom does not change their size.
	area->DrawOverheadText();
	DrawTrackingArrows();
	GetAreaPreview().DrawText(ConvertPointFromScreen(screenMousePos));
	lootCircle.DrawText(*this);

	if (lastActorID && !(DialogueFlags & DF_FREEZE_SCRIPTS)) {
		const Actor* actor = GetLastActor();
		if (actor) {
			DrawArrowMarker(actor->Pos, ColorGreen);
		}
	}

	// Draw selection rect
	if (isSelectionRect) {
		const Region map = SelectionRect();
		const Point corner = ConvertPointFromMap(map.origin);
		const Point opposite = ConvertPointFromMap(map.Maximum());
		VideoDriver->DrawRect(Region(corner, Size(opposite.x - corner.x, opposite.y - corner.y)), ColorGreen, false);
	}

	if (core->HasFeature(GFFlags::ONSCREEN_TEXT) && !DisplayText.empty()) {
		Font::PrintColors colors = { displaymsg->GetColor(GUIColors::FLOAT_TXT_INFO), ColorBlack };
		core->GetTextFont()->Print(screen, DisplayText, IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE, colors);
		if (!(DialogueFlags & DF_FREEZE_SCRIPTS)) {
			// just replicating original engine behaviour
			if (DisplayTextTime == 0) {
				SetDisplayText(u"", 0);
			} else {
				DisplayTextTime--;
			}
		}
	}
}

bool GameControl::IsMapCoveredAtMouse()
{
	return core->GetWindowManager()->IsPanelAt(screenMousePos) || SubviewAt(ConvertPointFromScreen(screenMousePos));
}

bool GameControl::IsMouseOnTargetPortrait() const
{
	return lastActorID && core->GetWindowManager()->GetHoverWindow() == GemRB::GetWindow(0, "PORTWIN");
}

// A click on this creature starts a conversation (see UpdateCursor)
static bool IsPerson(const Actor* actor)
{
	const ieDword type = actor->GetStat(IE_EA);
	return type > EA_CHARMED && type < EA_EVILCUTOFF && type != EA_GOODBUTRED &&
		actor->GetStat(IE_DONOTJUMP) != DNJ_BIRD && !actor->GetStat(IE_NOCIRCLE);
}

// A click on this creature starts an attack (see UpdateCursor)
static bool IsEnemy(const Actor* actor)
{
	const ieDword type = actor->GetStat(IE_EA);
	return (type >= EA_EVILCUTOFF || type == EA_GOODBUTRED) &&
		actor->GetStat(IE_DONOTJUMP) != DNJ_BIRD && !actor->GetStat(IE_NOCIRCLE);
}

bool GameControl::TargetsOnlyCreature() const
{
	return targetMode == TargetMode::Cast && !(targetTypes & GA_POINT);
}

// The creature at this point of the map. Party members also if they are invisible.
Actor* GameControl::FindActorAt(const Map* area, const Point& p) const
{
	const int flags = GA_NO_DEAD | GA_NO_UNSCHEDULED;
	Actor* actor = area->GetActor(p, flags);
	if (actor) return actor;
	// In turn-based mode, the body of a creature is also a target, not only the circle at its feet
	if (core->IsTurnBased()) return area->GetActorBySprite(p, flags);
	// Outside a fight, the body of a person is a target for a conversation or an attack.
	// The body of an enemy is a target for an attack, and for a spell or an item that needs a creature.
	// All other bodies are ground.
	const bool isCast = TargetsOnlyCreature();
	if (targetMode != TargetMode::None && targetMode != TargetMode::Talk && targetMode != TargetMode::Attack && !isCast) return nullptr;
	actor = area->GetActorBySprite(p, flags | GA_NO_HIDDEN);
	if (!actor) return nullptr;
	if (isCast) return IsEnemy(actor) ? actor : nullptr;
	return IsPerson(actor) || (targetMode != TargetMode::Talk && IsEnemy(actor)) ? actor : nullptr;
}

// TBC: only in the turn of a party member: not in the turn of an enemy, not in an opportunity attack
static bool WaitsForOrder(const Actor* actor, const Map* area)
{
	return area && core->IsTurnBased() && actor && actor->IsPC() && actor->IsSelected() && !core->tbcManager.currentTurnBasedActorOld &&
		actor->GetCurrentArea() == area && !actor->InMove() && !actor->GetCurrentAction() && !actor->CastingSpell;
}

// TBC: find the route of the current party member to the target under the pointer
void GameControl::UpdateTurnBasedRoute()
{
	// In a zoom animation the place below the pointer changes in each frame.
	// A search for a route in each frame makes the animation slow. Search when the zoom stops.
	if (zoomView.IsAnimating()) return;

	Map* area = CurrentArea();
	Actor* actor = core->tbcManager.currentTurnBasedActor;
	bool show = WaitsForOrder(actor, area) &&
		!InDialog() && !isSelectionRect && !isFormationRotation &&
		lastCursor != IE_CURSOR_BLOCKED && !(lastCursor & IE_CURSOR_GRAY);
	// panels and the turn order lane cover the map: a pointer on them is not on the ground behind them
	show = show && (!IsMapCoveredAtMouse() || IsMouseOnTargetPortrait());
	// a different window is in front: the pointer of the map keeps its last place (OnGlobalMouseMove)
	show = show && !window->IsDisabled();
	Point dest;
	Point keyDest;
	int distance = 0;
	GoalRange goalRange;
	if (show) {
		const Actor* target = lastActorID ? area->GetActorByGlobalID(lastActorID) : nullptr;
		if (targetMode == TargetMode::Cast) {
			target = GetCastTarget();
			show = target || (targetTypes & GA_POINT);
			if (show) {
				dest = target ? target->Pos : GameMousePos();
				show = CasterMustWalk(actor, target, dest, distance, goalRange);
			}
		} else if (target && (lastCursor & ~IE_CURSOR_GRAY) == IE_CURSOR_ATTACK && (targetMode == TargetMode::None || targetMode == TargetMode::Attack)) {
			show = actor->GetWeapon(false) && AttackerMustWalk(actor, target, distance, goalRange);
			dest = target->Pos;
		} else if (target && (lastCursor & ~IE_CURSOR_GRAY) == IE_CURSOR_TALK && (targetMode == TargetMode::None || targetMode == TargetMode::Talk)) {
			// the distance of BeginDialog
			unsigned int range = MAX_OPERATING_DISTANCE + actor->GetBase(IE_DIALOGRANGE);
			show = PersonalDistance(actor, target) > range;
			dest = target->Pos;
			distance = static_cast<int>(MAX_OPERATING_DISTANCE);
		} else if (targetMode == TargetMode::None && !target && overMe && overMe->Type == ST_CONTAINER) {
			// the distance of UseContainer
			const Container* container = Scriptable::As<Container>(overMe);
			show = !(container->Flags & CONT_DISABLED) && PersonalDistance(actor, container) > MAX_OPERATING_DISTANCE;
			dest = container->Pos;
			distance = static_cast<int>(MAX_OPERATING_DISTANCE) + actor->CircleSize2Radius() * 3;
		} else if (targetMode == TargetMode::None && !target && overMe && overMe->Type == ST_DOOR) {
			// the distance of ToggleDoor
			unsigned int doorDistance = 0;
			const Point* approach = Scriptable::As<Door>(overMe)->GetClosestApproach(actor, doorDistance);
			show = approach && doorDistance > MAX_OPERATING_DISTANCE;
			if (show) dest = *approach;
			distance = static_cast<int>(MAX_OPERATING_DISTANCE);
		} else if (targetMode == TargetMode::None && !target && (lastCursor == IE_CURSOR_WALK || lastCursor == IE_CURSOR_TRAVEL)) {
			dest = GameMousePos();
			show = SearchmapPoint(dest) != SearchmapPoint(actor->Pos);
		} else {
			show = false;
		}
		// a new route for each search map cell, not for each pixel
		keyDest = target ? dest : Point(SearchmapPoint(dest).x, SearchmapPoint(dest).y);
	}
	if (!show) {
		tbcRoute = TurnBasedRoute();
		tbcRouteKey = TurnBasedRouteKey();
		return;
	}

	const InitiativeSlot* slot = core->GetCurrentTurnBasedSlot();
	TurnBasedRouteKey key { actor->GetGlobalID(), actor->Pos, keyDest, distance, slot ? slot->movesleft : 0.0f };
	if (key == tbcRouteKey) return;
	tbcRouteKey = key;

	Path path = TurnBasedCombatManager::FindRoute(actor, dest, distance, goalRange);
	tbcRoute = path ? core->tbcManager.MeasureRoute(actor, path) : TurnBasedRoute();
}

Actor* GameControl::GetCastTarget() const
{
	const Map* area = CurrentArea();
	if (!area || !lastActorID) return nullptr;
	if (targetTypes & GA_POINT && EventMgr::ModState(GEM_MOD_SHIFT)) return nullptr;
	return area->GetActorByGlobalID(lastActorID);
}

// the distances of SpellCore, SpellPointCore, UseItem and UseItemPoint
bool GameControl::CasterMustWalk(Actor* caster, const Actor* target, const Point& dest, int& walk, GoalRange& goal) const
{
	unsigned int range = 0;
	bool needsSight = false;
	if (spellOrItem < 0) {
		ResRef item;
		if (!ResolveItemName(item, caster, spellSlot)) return false;
		range = GetItemDistance(item, spellIndex, AngleFromPoints(caster->Pos, dest));
	} else {
		if (spellName.IsEmpty()) return false;
		range = GetSpellDistance(spellName, caster, dest);
		const Spell* spell = gamedata->GetSpell(spellName, true);
		if (!spell) return false;
		needsSight = !(spell->Flags & SF_NO_LOS);
		gamedata->FreeSpell(spell, spellName, false);
	}
	if (range == 0x7fffffff || target == caster) return false;
	walk = static_cast<int>(range);
	if (spellOrItem < 0 && target) {
		walk += caster->CircleSize2Radius() * 3 + target->CircleSize2Radius() * 3;
		ResRef item;
		if (ResolveItemName(item, caster, spellSlot)) goal = GetItemGoalRange(item, spellIndex, caster, target);
	}
	if (target && spellOrItem >= 0) goal = GetSpellGoalRange(spellName, caster, target);
	unsigned int now = target ? PersonalDistance(target, caster) : PersonalDistance(dest, caster);
	return now > range || (needsSight && !CurrentArea()->IsVisibleLOS(caster->SMPos, SearchmapPoint(dest)));
}

// the distance of AttackCore and MoveNearerTo
bool GameControl::AttackerMustWalk(Actor* attacker, const Actor* target, int& walk, GoalRange& goal) const
{
	// a character does not walk for a shot (docs/RULES.md, B183)
	if (attacker->ShootsInFight()) return false;
	unsigned int weaponRange = attacker->GetWeaponRange(false);
	walk = static_cast<int>(Feet2Pixels(weaponRange, AngleFromPoints(attacker->Pos, target->Pos)));
	walk += attacker->CircleSize2Radius() * 3 + target->CircleSize2Radius() * 3;
	goal = GetAttackGoalRange(weaponRange, attacker, target);
	return !WithinPersonalRange(attacker, target, weaponRange) || !CurrentArea()->IsVisibleLOS(attacker->Pos, target->Pos);
}

void GameControl::ShowButtonArea(Actor* caster, const ResRef& name, int itemHeader)
{
	buttonCaster = caster->GetGlobalID();
	if (itemHeader < 0) {
		buttonPreview.StartSpell(name, caster);
	} else {
		buttonPreview.StartItem(name, itemHeader, caster);
	}
}

void GameControl::PlaceAfterWalk(AreaPreview::Place& place, const Actor* target, int walk, const GoalRange& goal)
{
	Actor* walker = place.caster;
	const TurnBasedRoute* route = &tbcRoute;
	if (!core->IsTurnBased()) {
		TurnBasedRouteKey key { walker->GetGlobalID(), walker->Pos, target ? place.at : Point(SearchmapPoint(place.at).x, SearchmapPoint(place.at).y), walk, 0 };
		if (!(key == castRouteKey)) {
			castRouteKey = key;
			Path path = TurnBasedCombatManager::FindRoute(walker, place.at, walk, goal);
			castRoute = path ? core->tbcManager.MeasureRoute(walker, path) : TurnBasedRoute();
		} else {
			castRoute.points = castRoutePoints;
		}
		castRoutePoints = castRoute.points;
		castRoute.complete = true;
		route = &castRoute;
	}
	if (route->points.size() > 1) {
		place.from = route->points.back();
		place.walks = route->stop != walker->Pos;
		place.later = !route->complete;
	} else {
		place.later = true;
	}
}

// TBC: the shot of AttackCore. Without it, the character stays.
static bool HasClearShot(const Actor* shooter, const Actor* target)
{
	return WithinPersonalRange(shooter, target, shooter->GetWeaponRange(false, target)) &&
		shooter->GetCurrentArea()->IsVisibleLOS(shooter->Pos, target->Pos) &&
		CanSee(shooter, target, !shooter->HasLongShot(target), 0);
}

// the area of the equipped weapon or ammunition, with the mouse on a creature to attack
void GameControl::UpdateAttackPreview()
{
	if ((targetMode != TargetMode::None && targetMode != TargetMode::Attack) || lastCursor != IE_CURSOR_ATTACK || isSelectionRect || isFormationRotation) return;
	Map* area = CurrentArea();
	const Actor* target = lastActorID ? area->GetActorByGlobalID(lastActorID) : nullptr;
	if (!target) return;

	Actor* attacker = nullptr;
	if (core->IsTurnBased()) {
		Actor* actor = core->tbcManager.currentTurnBasedActor;
		const InitiativeSlot* slot = core->GetCurrentTurnBasedSlot();
		if (WaitsForOrder(actor, area) && slot && slot->haveaction && attackPreview.StartWeapon(actor)) attacker = actor;
	} else {
		// all selected characters attack: show the first area
		for (Actor* actor : core->GetGame()->selected) {
			if (actor->GetCurrentArea() != area || !attackPreview.StartWeapon(actor)) continue;
			attacker = actor;
			break;
		}
	}
	if (!attacker || attacker == target) return;

	AreaPreview::Place place;
	place.map = area;
	place.caster = attacker;
	place.from = attacker->Pos;
	place.at = target->Pos;
	place.atCreature = true;
	int walk = 0;
	GoalRange goal;
	if (AttackerMustWalk(attacker, target, walk, goal)) {
		PlaceAfterWalk(place, target, walk, goal);
		// outside turn-based mode, no line shows the walk to an attack
		castRoute.points.clear();
	} else if (attacker->ShootsInFight()) {
		place.blocked = !HasClearShot(attacker, target);
	}
	attackPreview.Update(place);
}

// The circle uses the mouse before the other things on the map
void GameControl::UpdateLootCircle()
{
	const Window* hoverWindow = core->GetWindowManager()->GetHoverWindow();
	const bool onMap = hoverWindow == GetWindow() && !SubviewAt(ConvertPointFromScreen(screenMousePos));
	Container* over = Scriptable::As<Container>(overMe);
	const bool otherObject = overMe && (overMe->Type == ST_DOOR || (over && over->containerType != IE_CONTAINER_PILE));
	lootCircle.Update(*this, GameMousePos(), onMap, !lastActorID && !otherObject && !isSelectionRect && !isFormationRotation, over);
	if (lootCircle.IsActive()) {
		lastCursor = lootCircle.HasLoot() ? IE_CURSOR_TAKE : IE_CURSOR_NORMAL;
	} else if (Container* pile = lootCircle.SinglePile()) {
		// a click on the body opens its pile
		overMe = pile;
		lastCursor = IE_CURSOR_TAKE;
	}
}

// The red circles in a turn-based fight. The mouse can be on the creature, on its portrait in the turn order lane,
// or on its portrait in the right bar.
void GameControl::UpdateThreatRange()
{
	const Map* area = CurrentArea();
	if (!area || InDialog() || screenFlags.Test(ScreenFlags::Cutscene)) {
		threatRange.Update(nullptr, nullptr, 1);
		return;
	}
	const Actor* hovered = nullptr;
	if (ThreatRange::GetShow() == ThreatRange::Show::Hover) {
		if (IsMouseOnTargetPortrait()) {
			hovered = GetLastActor();
		} else if (core->GetWindowManager()->GetHoverWindow() == GetWindow()) {
			const View* panel = SubviewAt(ConvertPointFromScreen(screenMousePos));
			hovered = panel ? (dynamic_cast<const TBCPanelControl*>(panel) ? TBCPanelControl::ActorAt(screenMousePos) : nullptr) : FindActorAt(area, GameMousePos());
		}
	}
	threatRange.Update(area, hovered, Zoom());
}

void GameControl::UpdateAreaPreview()
{
	Map* area = CurrentArea();
	bool hidden = !area || InDialog() || screenFlags.Test(ScreenFlags::Cutscene);
	cloudBorders.Update(hidden ? nullptr : area);
	areaPreview.Hide();
	buttonPreview.Hide();
	attackPreview.Hide();
	castRoute.points.clear();
	// false: the mouse is on a panel or on the turn order lane
	const Window* hoverWindow = core->GetWindowManager()->GetHoverWindow();
	bool mouseInside = hoverWindow == GetWindow() && !SubviewAt(ConvertPointFromScreen(screenMousePos));
	bool overPortrait = IsMouseOnTargetPortrait();
	if (mouseInside) HideButtonArea();

	Actor* starter = area && buttonPreview.IsActive() ? area->GetActorByGlobalID(buttonCaster) : nullptr;
	if (starter && !hidden) {
		AreaPreview::Place place;
		place.map = area;
		place.caster = starter;
		place.from = starter->Pos;
		place.at = starter->Pos;
		place.atCreature = true;
		place.walked = place.later = buttonPreview.TakesRound() && HasWalkedInTurn(starter);
		buttonPreview.Update(place);
	}

	// the caster of PerformActionOn
	const Game* game = core->GetGame();
	Actor* caster = game->selected.size() == 1 ? core->GetFirstSelectedActor() : game->GetSelectedPCSingle(true);
	if (!hidden && !buttonPreview.IsVisible() && targetMode == TargetMode::Cast && areaPreview.IsActive() &&
	    caster && caster->GetCurrentArea() == area && (mouseInside || overPortrait)) {
		const Actor* target = GetCastTarget();
		AreaPreview::Place place;
		place.map = area;
		place.caster = caster;
		place.from = caster->Pos;
		place.at = target ? target->Pos : GameMousePos();
		// a spell for a creature: a cone or a line shows the direction, the other shapes need the creature
		bool noTarget = !target && !(targetTypes & GA_POINT);
		place.atCreature = target || noTarget;
		place.blocked = noTarget || (!target && (lastCursor == IE_CURSOR_BLOCKED || lastCursor & IE_CURSOR_GRAY));
		int walk = 0;
		GoalRange goal;
		if (!place.blocked && CasterMustWalk(caster, target, place.at, walk, goal)) {
			PlaceAfterWalk(place, target, walk, goal);
			place.later = place.later || (core->IsTurnBased() && spellOrItem >= 0 && SpellTakesRound(spellName, caster));
		} else if (!place.blocked && areaPreview.TakesRound() && HasWalkedInTurn(caster)) {
			place.walked = place.later = true;
		}
		if (!noTarget || areaPreview.StartsAtCaster()) areaPreview.Update(place);
	}
	if (!hidden && !buttonPreview.IsVisible() && mouseInside) UpdateAttackPreview();
	WarnPortraits();
}

// the portraits of the party members in the area of a harmful spell blink
void GameControl::WarnPortraits()
{
	constexpr int WARNING_BORDER = 2; // PortraitWindow.py uses 0 and 1
	const AreaPreview& preview = GetAreaPreview();
	std::vector<int> warned;
	if (preview.IsVisible() && GetMilliseconds() % 800 < 500) {
		for (const auto& mark : preview.GetMarks()) {
			if (!mark.danger) continue;
			const Actor* actor = core->GetGame()->GetActorByGlobalID(mark.id);
			if (actor && actor->InParty) warned.push_back(actor->InParty);
		}
		std::sort(warned.begin(), warned.end());
	}
	if (warned == warnedPortraits) return;
	const Window* win = GemRB::GetWindow(0, "PORTWIN");
	if (win) {
		for (int pc = 1; pc <= core->GetGame()->GetPartySize(false); ++pc) {
			Button* btn = GetControl<Button>(pc - 1, win);
			if (!btn) continue;
			bool on = std::find(warned.begin(), warned.end(), pc) != warned.end();
			Size size = btn->Dimensions();
			btn->SetBorder(WARNING_BORDER, Region(1, 1, size.w - 2, size.h - 2), Color(255, 32, 24, 120), on, true);
		}
	}
	warnedPortraits = warned;
}

// TBC: green for the part of the route in the movement of this turn, red for the part after it
void GameControl::DrawTurnBasedRoute() const
{
	const TurnBasedRoute& tbcRoute = castRoute.points.empty() ? this->tbcRoute : castRoute;
	const std::vector<Point>& points = tbcRoute.points;
	if (points.size() < 2 || buttonPreview.IsVisible()) return;

	static const Color routeGreen(40, 224, 40, 255);
	static const Color routeRed(224, 40, 40, 255);
	auto line = [this](const Point& a, const Point& b, const Color& color) {
		for (const Point& offset : { Point(0, 0), Point(1, 0), Point(0, 1), Point(1, 1) }) {
			VideoDriver->DrawLine(a - viewport.origin + offset, b - viewport.origin + offset, color);
		}
	};
	for (size_t i = 0; i + 1 < points.size(); ++i) {
		if (tbcRoute.complete || i < tbcRoute.stopSegment) {
			line(points[i], points[i + 1], routeGreen);
		} else if (i == tbcRoute.stopSegment) {
			line(points[i], tbcRoute.stop, routeGreen);
			line(tbcRoute.stop, points[i + 1], routeRed);
		} else {
			line(points[i], points[i + 1], routeRed);
		}
	}
}

void GameControl::DrawTargetReticles() const
{
	threatRange.Draw(viewport.origin);
	cloudBorders.Draw(viewport.origin);
	GetAreaPreview().Draw(viewport.origin);
	lootCircle.Draw(viewport.origin);
	DrawTurnBasedRoute();

	const Point& gameMousePos = GameMousePos();
	const Game* game = core->GetGame();
	if (isFormationRotation) {
		float_t angle = AngleFromPoints(gameMousePos, gameClickPoint);
		// in turn-based mode, only the actor with the turn moves (see CommandSelectedMovement)
		Actor* current = core->GetSelectedTurnBasedActor();
		DrawFormation(current ? std::vector<Actor*> { current } : game->selected, gameClickPoint, angle);
		return;
	}

	for (const auto& selectee : game->selected) {
		assert(selectee);
		if (!selectee->ShouldDrawReticle()) continue;

		// any waypoints to draw?
		const Path& path = selectee->GetPath();
		for (size_t i = 0; i < path.Size(); i++) {
			const PathNode& step = path.GetStep(i);
			if (!step.waypoint) continue;
			Point wp = step.point - viewport.origin;
			DrawTargetReticle(selectee, wp);
		}
		DrawTargetReticle(selectee, selectee->Destination - viewport.origin); // always draw last step
	}
}

// show partymember hp/maxhp as overhead text
// the ees do that plus show the names of every visible actor
static void DisplayHeadHPNames(bool enable, const Region& vp)
{
	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();
	if (!area) return;

	if (!enable) {
		auto actors = area->GetActorsInRect(vp, GA_NO_UNSCHEDULED);
		for (Actor* actor : actors) {
			actor->overHead.Display(false, 0);
		}
		return;
	}

	if (core->HasFeature(GFFlags::NAME_EVERYONE_ON_TAB)) {
		auto actors = area->GetActorsInRect(vp, GA_NO_UNSCHEDULED);
		for (Actor* actor : actors) {
			if (actor->InParty) {
				actor->DisplayHeadHPRatio(true);
			} else {
				actor->overHead.SetText(fmt::format(u"{}", actor->GetName()), true, false);
			}
		}
	} else {
		for (int pm = 0; pm < game->GetPartySize(false); pm++) {
			Actor* pc = game->GetPC(pm, false);
			if (!pc) continue;
			pc->DisplayHeadHPRatio();
		}
	}
}

// this existly only so tab can be handled
// it's used both for tooltips everywhere and hp display on game control
bool GameControl::DispatchEvent(const Event& event) const
{
	if (!window || window->IsDisabled() || (Flags() & IgnoreEvents)) {
		return false;
	}

	if (event.keyboard.keycode == GEM_TAB) {
		DisplayHeadHPNames(true, viewport);
		return true;
	} else if (event.keyboard.keycode == GEM_ESCAPE) {
		core->ResetActionBar();
		core->SetEventFlag(EF_RESETTARGET);
	}
	return false;
}

// An arrow key scrolls the map or, in a dialogue, its text.
void GameControl::PressArrowKey(KeyboardKey keycode)
{
	if (InDialog()) {
		// work around the fact that the MessageWindow is ignoring events
		TextArea* ta = core->GetMessageTextArea();
		int delta = ta->LineHeight() * (keycode == GEM_UP ? 1 : -1);
		ta->ScrollDelta(Point(0, delta));
		return;
	}
	if (Flags() & IgnoreEvents) {
		return;
	}
	unsigned int arrowKey = 1 << (keycode - GEM_LEFT);

	// You only get repeating OnKeyPress events for the last key pressed.
	// More than one direction can be held down for diagonal scrolling, so we have
	// to track which keys are pressed/released instead of relying on continuous events.
	// don't reprocess repeating keystrokes
	if (scrollKeysDown & arrowKey) {
		return;
	}

	scrollKeysDown |= arrowKey;
	scrollKeysActive |= arrowKey;

	// If the opposite arrow key is held down, the new key press overrides it:
	// Each pair shares adjacent bits: LEFT|RIGHT = bits 0,1 and UP|DOWN = bits 2,3
	unsigned int oppositeKey = (arrowKey & (SCROLL_LEFT | SCROLL_UP)) ? arrowKey << 1 : arrowKey >> 1;
	scrollKeysActive &= ~oppositeKey;

	// Update the vector to start scrolling in the direction that was pressed:
	ApplyKeyScrolling();
}

void GameControl::ReleaseArrowKey(KeyboardKey keycode)
{
	const unsigned int releasedKey = 1 << (keycode - GEM_LEFT);
	scrollKeysDown &= ~releasedKey;
	scrollKeysActive &= ~releasedKey;

	// If the opposite arrow key is still held down, switch to that direction:
	const unsigned int oppositeKey = (releasedKey & (SCROLL_LEFT | SCROLL_UP)) ? releasedKey << 1 : releasedKey >> 1;
	if (scrollKeysDown & oppositeKey) {
		scrollKeysActive |= oppositeKey;
	}

	// Update the vector to stop scrolling in the direction that was released:
	ApplyKeyScrolling();
}

void GameControl::SelectFirstHalf()
{
	Game* game = core->GetGame();
	game->SelectActor(nullptr, false, SELECT_NORMAL);
	int i = game->GetPartySize(false) / 2 + 1;
	while (i--) {
		SelectActor(i, true);
	}
}

void GameControl::SelectSecondHalf()
{
	Game* game = core->GetGame();
	game->SelectActor(nullptr, true, SELECT_NORMAL);
	int i = game->GetPartySize(false) / 2 + 1;
	while (i--) {
		SelectActor(i, false);
	}
}

// pair 1: the first two party members, pair 2: the next two, ...
void GameControl::SelectPair(int pair)
{
	Game* game = core->GetGame();
	game->SelectActor(nullptr, false, SELECT_NORMAL);
	const int i = game->GetPartySize(false);
	const int pc = 2 * pair - 1;
	if (pc >= i) {
		SelectActor(i, true);
		return;
	}
	SelectActor(pc, true);
	SelectActor(pc + 1, true);
}

// Escape does not stop a spell with the status "Casting" (docs/RULES.md, B194) or the missiles of the round (B235).
// currentTurnBasedActor is null during the environment phase, when IsTurnBased()
// is still true (timeTurnBased < timeTurnBasedNeed with no current actor).
void GameControl::StopTurnBasedAction()
{
	TurnBasedCombatManager& tbc = core->tbcManager;
	Actor* actor = tbc.currentTurnBasedActor;
	if (actor && actor->IsPC() && !actor->CastingSpell && !tbc.FreeAttackRuns() && !tbc.VolleyRuns(actor)) {
		actor->ReleaseCurrentAction();
		// the character stops its walk, too
		if (core->GetKeyActions()) actor->ClearPath(true);
	}
}

bool GameControl::RunKeyAction(const std::string& name, bool begin)
{
	using Function = bool (*)(GameControl&, bool);
	static const std::map<std::string, Function> actions {
		{ "SCROLL_UP", [](GameControl& gc, bool down) { return gc.HoldArrowKey(GEM_UP, down); } },
		{ "SCROLL_DOWN", [](GameControl& gc, bool down) { return gc.HoldArrowKey(GEM_DOWN, down); } },
		{ "SCROLL_LEFT", [](GameControl& gc, bool down) { return gc.HoldArrowKey(GEM_LEFT, down); } },
		{ "SCROLL_RIGHT", [](GameControl& gc, bool down) { return gc.HoldArrowKey(GEM_RIGHT, down); } },
		{ "ZOOM_IN", [](GameControl& gc, bool) { return gc.ZoomStepByKey(1); } },
		{ "ZOOM_OUT", [](GameControl& gc, bool) { return gc.ZoomStepByKey(-1); } },
		{ "ZOOM_RESET", [](GameControl& gc, bool) { return gc.ZoomStepByKey(0); } },
		{ "SHOW_HIT_POINTS", [](GameControl& gc, bool down) {
			 if (down && (!gc.window || gc.window->IsDisabled() || (gc.Flags() & IgnoreEvents))) return false;
			 DisplayHeadHPNames(down, gc.viewport);
			 return true;
		 } },
		{ "SHOW_CONTAINERS", [](GameControl& gc, bool down) {
			 gc.showContainers = down;
			 return true;
		 } },
		{ "LOOT", [](GameControl& gc, bool down) { return down ? gc.lootCircle.KeyDown(gc) : gc.lootCircle.KeyUp(); } },
		{ "PAIR_1", [](GameControl& gc, bool) { return gc.SelectPair(1), true; } },
		{ "PAIR_2", [](GameControl& gc, bool) { return gc.SelectPair(2), true; } },
		{ "PAIR_3", [](GameControl& gc, bool) { return gc.SelectPair(3), true; } },
		{ "FIRST_HALF", [](GameControl& gc, bool) { return gc.SelectFirstHalf(), true; } },
		{ "SECOND_HALF", [](GameControl& gc, bool) { return gc.SelectSecondHalf(), true; } },
		{ "SELECT_ALL", [](GameControl& gc, bool) { return gc.SelectActor(-1), true; } },
		{ "PAUSE", [](GameControl&, bool) { return core->TogglePause(), true; } },
		{ "END_TURN", [](GameControl&, bool) { return core->TogglePause(), true; } },
		{ "TB_MODE", [](GameControl&, bool) {
			 // Examine only the feature switch. IsTurnBased() and IsTurnBasedEnabled() include
			 // the runtime toggle, so the key could set turn-based mode off but not on again.
			 if (core->config.EnableTurnBased) core->ToggleTurnBased();
			 return core->config.EnableTurnBased;
		 } },
		{ "STOP_ACTION", [](GameControl& gc, bool) {
			 // the same as Escape
			 core->ResetActionBar();
			 core->SetEventFlag(EF_RESETTARGET);
			 gc.StopTurnBasedAction();
			 return true;
		 } },
		{ "TEXT_UP", [](GameControl& gc, bool) { return gc.PressArrowKey(GEM_UP), true; } },
		{ "TEXT_DOWN", [](GameControl& gc, bool) { return gc.PressArrowKey(GEM_DOWN), true; } },
	};
	const auto it = actions.find(name);
	if (it != actions.end()) return it->second(*this, begin);

	// the answers of a dialogue
	if (name.length() == 7 && name.rfind("REPLY_", 0) == 0) {
		TextArea* ta = core->GetMessageTextArea();
		const size_t reply = name[6] - '1';
		if (!InDialog() || !ta || reply >= ta->OptionCount()) return false;
		ta->SelectAvailableOption(reply);
		return true;
	}

	// the test functions, with the keys of a game without key files
	static const std::map<std::string, KeyboardKey> cheats {
		{ "CHEAT_HEAL", 'r' }, { "CHEAT_KILL", 'y' }, { "CHEAT_KILL_ENEMIES", 'Y' }, { "CHEAT_TELEPORT", 'j' }, { "CHEAT_EXPLORE", 'v' }, { "CHEAT_ADD_HOUR", 't' }, { "CHEAT_FIND_TRAP", 'd' }, { "CHEAT_CAST_TEST_SPELL", 'c' }, { "CHEAT_COLLECT_ITEMS", 'w' }, { "CHEAT_JOIN_PARTY", 'q' }, { "CHEAT_LEAVE_PARTY", 'k' }, { "CHEAT_REVERSE_PARTY", 'e' }, { "CHEAT_BANTER", 'i' }, { "CHEAT_CENTER", 'p' }, { "CHEAT_NEXT_ANIMATION", 'a' }, { "CHEAT_PREVIOUS_ANIMATION", 'z' }, { "CHEAT_NEXT_STANCE", 's' }, { "CHEAT_PLAY_EFFECT", 'l' }, { "CHEAT_ARMOR_LOOK", '1' }, { "CHEAT_SHOW_TRAPS", '4' }, { "CHEAT_SHOW_WALLS", '5' }, { "CHEAT_SHOW_MAPS", '6' }, { "CHEAT_SHOW_FOG", '7' }, { "CHEAT_LOG_GAME", 'g' }, { "CHEAT_LOG_OBJECT", 'm' }, { "CHEAT_LOG_ANIMATION", 'M' }, { "CHEAT_LOG_CREATURES", 'n' }, { "CHEAT_LOG_LOCALS", 'u' }, { "CHEAT_LOG_DEATHS", 'U' }, { "CHEAT_LOG_VARIABLES", 'V' }, { "CHEAT_LOG_PLACE", 'x' }
	};
	const auto cheat = cheats.find(name);
	if (cheat == cheats.end()) return false;
	KeyboardEvent key {};
	key.character = cheat->second;
	return OnCheatKeyRelease(key, GEM_MOD_CTRL);
}

bool GameControl::HoldArrowKey(KeyboardKey keycode, bool down)
{
	if (down) {
		PressArrowKey(keycode);
	} else {
		ReleaseArrowKey(keycode);
	}
	return true;
}

// direction 0: the zoom of 100%. With the option off, the key does nothing.
bool GameControl::ZoomStepByKey(int direction)
{
	if (!CanZoom()) return false;
	if (direction) {
		ZoomStep(direction, frame.size.Center());
	} else {
		ResetZoom();
	}
	return true;
}

/** Key Press Event */
bool GameControl::OnKeyPress(const KeyboardEvent& Key, unsigned short mod)
{
	Game* game = core->GetGame();

	KeyboardKey keycode = Key.keycode;
	if (core->GetKeyActions()) {
		// KeyActions has the other keys. The arrow keys come from a gamepad.
		if (keycode == GEM_ESCAPE) escapeKeyDown = true;
		if (keycode >= GEM_LEFT && keycode <= GEM_DOWN) PressArrowKey(keycode);
		return true;
	}

	if (keycode == GEM_RETURN) {
		returnKeyDown = !InDialog();
	} else if (keycode == GEM_ESCAPE) {
		escapeKeyDown = true;
	} else if (keycode == ' ' && InDialog()) {
		spaceInDialog = true;
	}
	if (keycode == LootCircle::KEY && !mod && lootCircle.KeyDown(*this)) return true;
	if (mod) {
		// the random bitshift is to skip checking hotkeys with mods
		// eg. ctrl-j should be ignored for keymap.ini handling and
		// passed straight on
		if (InDialog()) {
			return View::OnKeyPress(Key, mod);
		}
		if (!core->GetKeyMap()->ResolveKey(Key.keycode, mod << 20)) {
			game->SendHotKey(towupper(Key.character));
			return View::OnKeyPress(Key, mod);
		}
		return true;
	}

	switch (keycode) {
		case GEM_UP:
		case GEM_DOWN:
		case GEM_LEFT:
		case GEM_RIGHT:
			PressArrowKey(keycode);
			break;
		case GEM_TAB: // show partymember hp/maxhp as overhead text
		// fallthrough
		case GEM_ESCAPE: // redraw actionbar
			// do nothing; these are handled in DispatchEvent due to tab having two functions
			break;
		case '0':
			SelectFirstHalf();
			break;
		case '-':
			SelectSecondHalf();
			break;
		case ' ': //soft pause
			if (!core->IsTurnBased()) {
				core->TogglePause();
			}
			break;
		case '=':
			SelectActor(-1);
			break;
		case '7': // 1 & 2
		case '8': // 3 & 4
		case '9': // 5 & 6
			// We do not handle the range 1..6, these are handled as hotkeys
			// for the portrait buttons, so that they remain working when the
			// inventory screen is open.
			SelectPair(keycode - '6');
			break;
		default:
			// no menus over a dialog
			if (InDialog()) {
				return View::OnKeyPress(Key, 0);
			}
			if (!core->GetKeyMap()->ResolveKey(Key.keycode, 0)) {
				game->SendHotKey(towupper(Key.character));
				return View::OnKeyPress(Key, 0);
			}
			break;
	}
	return true;
}

//Select (or deselect) a new actor (or actors)
void GameControl::SelectActor(int whom, int type)
{
	Game* game = core->GetGame();
	if (whom == -1) {
		game->SelectActor(nullptr, true, SELECT_NORMAL);
		return;
	}

	/* doesn't fall through here */
	Actor* actor = game->FindPC(whom);
	if (!actor)
		return;

	if (type == 0) {
		game->SelectActor(actor, false, SELECT_NORMAL);
		return;
	}
	if (type == 1) {
		game->SelectActor(actor, true, SELECT_NORMAL);
		return;
	}

	bool was_selected = actor->IsSelected();
	if (game->SelectActor(actor, true, SELECT_REPLACE)) {
		if (was_selected || screenFlags.Test(ScreenFlags::AlwaysCenter)) {
			screenFlags.Set(ScreenFlags::CenterOnActor);
		}
	}
}

void GameControl::DumpActorInfo(ActorDump dump, const Map* area) const noexcept
{
	const Point gameMousePos = GameMousePos();
	const Actor* act = area->GetActorByGlobalID(lastActorID);
	if (!act) {
		act = area->GetActor(gameMousePos, GA_DEFAULT);
	}
	if (!act) {
		// ValidTarget never returns immobile targets, making debugging a nightmare
		// so if we don't have an actor, we make really really sure by checking manually
		unsigned int count = area->GetActorCount(true);
		while (count--) {
			const Actor* actor = area->GetActor(count, true);
			if (actor->IsOver(gameMousePos, actor->Pos)) {
				act = actor;
				break;
			}
		}
	}

	if (act) {
		if (dump == ActorDump::Stats) {
			fmt::println("{}", act->dump());
		} else if (dump == ActorDump::Anims) {
			constexpr int width = 10;
			const CharAnimations* anims = act->GetAnims();
			fmt::println("{1:<{0}}: {2:#x}", width, "Anim ID", anims->GetAnimationID());
			fmt::println("{1:<{0}}: {2}", width, "BloodColor", anims->GetBloodColor());
			fmt::println("{1:<{0}}: {2:#x}", width, "Flags", anims->GetFlags());
		}
	}
}

template<typename CONTAIN>
static void PrintCollection(const char* name, const CONTAIN& container)
{
	fmt::println("{} ({}):\n{}", name, container.size(), fmt::join(container, "\n"));
}

//Effect for the ctrl-r cheatkey (resurrect)
static EffectRef heal_ref = { "CurrentHPModifier", -1 };
static EffectRef damage_ref = { "Damage", -1 };
static EffectRef puppet_ref = { "PuppetMarker", -1 };

bool GameControl::OnCheatKeyRelease(const KeyboardEvent& key, unsigned short /*mod*/)
{
	if (!core->CheatEnabled()) return false;

	Game* game = core->GetGame();
	Map* area = game->GetCurrentArea();
	if (!area) return false;

	static std::array<uint32_t, 4> fogFlags {
		0,
		DEBUG_SHOW_FOG_ALL,
		DEBUG_SHOW_FOG_INVISIBLE,
		DEBUG_SHOW_FOG_UNEXPLORED
	};
	static uint32_t fogFlagIdx = 0;
	static std::array<uint32_t, 6> wallFlags {
		0,
		DEBUG_SHOW_WALLS_ALL,
		DEBUG_SHOW_DOORS_SECRET,
		DEBUG_SHOW_DOORS_DISABLED,
		DEBUG_SHOW_WALLS,
		DEBUG_SHOW_WALLS_ANIM_COVER
	};
	static uint32_t wallFlagIdx = 0;
	static std::array<uint32_t, 5> flags {
		0,
		DEBUG_SHOW_SEARCHMAP,
		DEBUG_SHOW_MATERIALMAP,
		DEBUG_SHOW_HEIGHTMAP,
		DEBUG_SHOW_LIGHTMAP,
	};
	static uint32_t flagIdx = 0;

	Point gameMousePos = GameMousePos();
	Highlightable* over = Scriptable::As<Highlightable>(overMe);
	Actor* lastActor = area->GetActorByGlobalID(lastActorID);

	switch (key.character) {
		case 'a': // switches through the avatar animations
			if (lastActor) {
				lastActor->GetNextAnimation();
			}
			break;
		// b
		case 'c': // force cast a hardcoded spell
			// caster is the last selected actor
			// target is the door/actor currently under the pointer
			if (game->selected.empty()) break;

			if (GetHoverObject()) {
				Actor* src = game->selected[0];
				src->SetSpellResRef(TestSpell);
				src->CastSpell(GetHoverObject(), false);
				if (src->objects.LastSpellTarget) {
					src->CastSpellEnd(0, false);
				} else {
					src->CastSpellPointEnd(0, false);
				}
			}
			break;
		case 'd': // detect a trap or door
			if (over) {
				if (overMe->Type == ST_DOOR) {
					Scriptable::As<Door>(overMe)->TryDetectSecret(256, lastActorID);
				}
				over->DetectTrap(256, lastActorID);
			}
			break;
		case 'e': // reverses pc order (useful for parties bigger than 6)
			game->ReversePCs();
			break;
		// f
		case 'g': // shows loaded areas and other game information
			Log(DEBUG, "Game", "{}", game->dump());
			break;
		// h
		case 'i': // interact trigger (from the original game)
			if (!lastActor) {
				lastActor = area->GetActor(gameMousePos, GA_DEFAULT);
				if (!lastActor) break;
			}
			if (lastActor->GetStat(IE_MC_FLAGS) & MC_EXPORTABLE || lastActor->GetCurrentArea() != area) {
				break;
			}
			int size;
			size = game->GetPartySize(true);
			if (size < 2) break;
			for (int i = core->Roll(1, size, 0); i < 2 * size; i++) {
				const Actor* target = game->GetPC(i % size, true);
				if (target == lastActor) continue;
				if (target->GetStat(IE_MC_FLAGS) & MC_EXPORTABLE) continue; // user generated pc
				lastActor->HandleInteractV1(target);
				break;
			}
			break;
		case 'j': // teleports the selected actors
			for (Actor* selectee : game->selected) {
				selectee->ClearActions();
				MoveBetweenAreasCore(selectee, core->GetGame()->CurrentArea, gameMousePos, -1, true);
			}
			break;
		case 'k': // kicks out actor
			if (lastActor && lastActor->InParty) {
				lastActor->Stop();
				lastActor->AddAction("LeaveParty()");
			}
			break;
		case 'l': // play an animation (vvc/bam) over an actor
			// the original engine was able to swap through all animations
			if (lastActor) {
				lastActor->AddAnimation(ResRef("S056ICBL"), 0, 0, 0);
			}
			break;
		case 'M':
			DumpActorInfo(ActorDump::Anims, area);
			FlushLogs();
			break;
		case 'm': // prints a debug dump (ctrl-m in the original game too)
			if (overMe && overMe->Type != ST_ACTOR) {
				fmt::println("{}", overMe->dump());
			} else if (lastActor) {
				DumpActorInfo(ActorDump::Stats, area);
			} else {
				area->dump(false);
			}
			FlushLogs();
			break;
		case 'n': // prints a list of all the live actors in the area
			area->dump(true);
			FlushLogs();
			break;
		case 'o': // dump Scriptable's local vars (for Game see below)
			if (lastActor) {
				PrintCollection("locals", lastActor->locals);
			} else if (overMe) {
				PrintCollection("locals", overMe->locals);
			} else {
				PrintCollection("locals", area->locals);
			}
			break;
		case 'p': // center on actor
			screenFlags.Flip(ScreenFlags::CenterOnActor);
			screenFlags.Flip(ScreenFlags::AlwaysCenter);
			break;
		case 'q': // joins actor to the party
			if (lastActor && !lastActor->InParty) {
				lastActor->Stop();
				lastActor->AddAction("JoinParty()");
			}
			break;
		case 'r': // resurrects actor
			if (!lastActor) {
				lastActor = area->GetActor(gameMousePos, GA_DEFAULT);
			}
			if (lastActor) {
				auto fx = EffectQueue::CreateEffect(heal_ref, lastActor->GetStat(IE_MAXHITPOINTS), 0x30001, FX_DURATION_INSTANT_PERMANENT);
				if (fx) {
					core->ApplyEffect(std::move(fx), lastActor, lastActor);
				}
			}
			break;
		case 's': // switches through the stance animations
			if (lastActor) {
				lastActor->GetNextStance();
			}
			break;
		case 't': // advances time by 1 hour
			game->AdvanceTime(core->Time.hour_size);
			break;
		case 'u': // dump GameScript GLOBAL vars
			PrintCollection("locals", core->GetGame()->locals);
			break;
		case 'U': // dump death vars
			PrintCollection("kaputz", core->GetGame()->kaputz);
			break;
		case 'V': // dump GemRB vars like the game ini settings
			PrintCollection("variables", core->GetDictionary());
			break;
		case 'v': // marks some of the map visited (random vision distance)
			area->ExploreMapChunk(SearchmapPoint(gameMousePos), RAND(0, 29), 1);
			break;
		case 'w': // consolidates found ground piles under the pointed pc
			area->MoveVisibleGroundPiles(gameMousePos);
			break;
		case 'x': // shows coordinates on the map
			fmt::println("{}: {}", area->GetScriptName(), gameMousePos);
			break;
		case 'Y': // damages all enemies by 300 (resistances apply)
			// mwahaha!
			int i;
			i = area->GetActorCount(false);
			while (i--) {
				Actor* victim = area->GetActor(i, false);
				if (victim->Modified[IE_EA] == EA_ENEMY) {
					auto newfx = EffectQueue::CreateEffect(damage_ref, 300, DAMAGE_MAGIC << 16, FX_DURATION_INSTANT_PERMANENT);
					core->ApplyEffect(std::move(newfx), victim, victim);
				}
			}
			// fallthrough
		case 'y': // kills actor
			if (lastActor) {
				// using action so the actor is killed
				// correctly (synchronisation)
				lastActor->Stop();

				auto newfx = EffectQueue::CreateEffect(damage_ref, 300, DAMAGE_MAGIC << 16, FX_DURATION_INSTANT_PERMANENT);
				core->ApplyEffect(std::move(newfx), lastActor, lastActor);
				if (!(lastActor->GetInternalFlag() & IF_REALLYDIED)) {
					newfx = EffectQueue::CreateEffect(damage_ref, 300, DAMAGE_ACID << 16, FX_DURATION_INSTANT_PERMANENT);
					core->ApplyEffect(std::move(newfx), lastActor, lastActor);
					newfx = EffectQueue::CreateEffect(damage_ref, 300, DAMAGE_CRUSHING << 16, FX_DURATION_INSTANT_PERMANENT);
					core->ApplyEffect(std::move(newfx), lastActor, lastActor);
				}
			} else if (!overMe) {
				break;
			} else if (overMe->Type == ST_CONTAINER) {
				Scriptable::As<Container>(overMe)->SetContainerLocked(false);
			} else if (overMe->Type == ST_DOOR) {
				Scriptable::As<Door>(overMe)->SetDoorLocked(0, 0);
			}
			break;
		case 'z': // shift through the avatar animations backward
			if (lastActor) {
				lastActor->GetPrevAnimation();
			}
			break;
		case '1': // change paperdoll armour level
			if (!lastActor) break;
			lastActor->NewStat(IE_ARMOR_TYPE, 1, MOD_ADDITIVE);
			break;
		case '4': // show all traps and infopoints
			DebugFlags ^= DEBUG_SHOW_INFOPOINTS;
			Log(MESSAGE, "GameControl", "Show traps and infopoints {}", DebugFlags & DEBUG_SHOW_INFOPOINTS ? "ON" : "OFF");
			break;
		case '5':
			DebugFlags &= ~DEBUG_SHOW_WALLS_ALL;
			DebugFlags |= wallFlags[wallFlagIdx];
			wallFlagIdx = (wallFlagIdx + 1) % wallFlags.size();
			break;
		case '6': // toggle between lightmap/heightmap/material/search
			DebugFlags &= ~DEBUG_SHOW_MAPS_ALL;
			DebugFlags |= flags[flagIdx];
			flagIdx = (flagIdx + 1) % flags.size();

			if (DebugFlags & DEBUG_SHOW_MAPS_ALL) {
				// fog interferese with debugging the map
				// you can manually reenable with ctrl+7
				DebugFlags |= DEBUG_SHOW_FOG_ALL;
			} else {
				DebugFlags &= ~DEBUG_SHOW_FOG_ALL;
				DebugPropVal = 0;
			}
			break;
		case '7': // toggles fog of war
			DebugFlags &= ~DEBUG_SHOW_FOG_ALL;
			DebugFlags |= fogFlags[fogFlagIdx];
			fogFlagIdx = (fogFlagIdx + 1) % fogFlags.size();
			break;
		default:
			break;
	}

	// always consume the event regardless if a key matched or not
	return true;
}

/** Key Release Event */
bool GameControl::OnKeyRelease(const KeyboardEvent& key, unsigned short mod)
{
	// Another window can get the key press of Enter and close, for example the save name box.
	// Then only the key release comes here. It must not toggle turn-based mode.
	// Enter in a dialog must also not toggle it.
	bool returnPressed = returnKeyDown && !InDialog();
	if (key.keycode == GEM_RETURN) {
		returnKeyDown = false;
	}
	// The key press of Escape can close a window, for example the inventory. Its key release must not
	// stop the action of the character, for example a long spell (B172).
	bool escapePressed = escapeKeyDown;
	if (key.keycode == GEM_ESCAPE) {
		escapeKeyDown = false;
	}
	// Space in a dialog must not end the turn, also if the dialog closes before the key release (B224).
	bool spaceIgnored = spaceInDialog || InDialog();
	if (key.keycode == ' ') {
		spaceInDialog = false;
	}

	if (core->GetKeyActions()) {
		// KeyActions has the other keys. The arrow keys come from a gamepad.
		if (escapePressed && key.keycode == GEM_ESCAPE) StopTurnBasedAction();
		if (key.keycode >= GEM_LEFT && key.keycode <= GEM_DOWN) ReleaseArrowKey(key.keycode);
		return true;
	}

	if (key.keycode == LootCircle::KEY && lootCircle.KeyUp()) return true;
	if (mod & GEM_MOD_CTRL) {
		return OnCheatKeyRelease(key, mod);
	}

	switch (key.keycode) {
		//FIXME: move these to guiscript
		case GEM_ESCAPE:
			if (escapePressed) StopTurnBasedAction();
			break;
		case GEM_RETURN:
			// Examine only the feature switch. IsTurnBased() and IsTurnBasedEnabled() include
			// the runtime toggle, so Enter could set turn-based mode off but not on again.
			if (returnPressed && core->config.EnableTurnBased) {
				core->ToggleTurnBased();
			}
			break;
		case ' ': //soft pause
			if (!spaceIgnored && core->IsTurnBased()) {
				core->TogglePause();
			}
			break;
		case GEM_TAB: // remove overhead partymember hp/maxhp / names
			DisplayHeadHPNames(false, viewport);
			break;
		case GEM_UP:
		case GEM_DOWN:
		case GEM_LEFT:
		case GEM_RIGHT:
			ReleaseArrowKey(key.keycode);
			break;
		default:
			return false;
	}
	return true;
}

String GameControl::TooltipText() const
{
	const Map* area = CurrentArea();
	if (!area) {
		return View::TooltipText();
	}

	const Point& gameMousePos = GameMousePos();
	const Actor* actor = nullptr;
	if (core->IsTurnBased()) {
		if (!area->IsVisible(gameMousePos) && !lastActorID) {
			return View::TooltipText();
		}
		actor = area->GetActorByGlobalID(lastActorID);
	} else {
		actor = FindActorAt(area, gameMousePos);
		// the body can be in the fog when the feet are visible
		if (!area->IsVisible(gameMousePos) && (!actor || !area->IsVisible(actor->Pos))) {
			return View::TooltipText();
		}
	}

	String tip = ActorTooltipText(actor);
	if (tip.empty()) {
		return View::TooltipText();
	}
	return tip;
}

String GameControl::ActorTooltipText(const Actor* actor)
{
	if (!actor || actor->GetStat(IE_MC_FLAGS) & MC_NO_TOOLTIPS || (!actor->InParty && actor->IsInvisibleTo(nullptr))) {
		return String();
	}

	String tip;
	// pst ignores TalkCount
	if (core->HasFeature(GFFlags::PST_STATE_FLAGS)) {
		tip = actor->GetName();
	} else {
		tip = actor->GetDefaultName();
	}

	int hp = actor->GetStat(IE_HITPOINTS);
	int maxhp = actor->GetStat(IE_MAXHITPOINTS);

	if (actor->InParty) {
		if (core->HasFeature(GFFlags::ONSCREEN_TEXT)) {
			tip += u": ";
		} else {
			tip += u"\n";
		}

		if (actor->HasVisibleHP()) {
			tip += fmt::format(u"{}/{}", hp, maxhp);
		} else {
			tip += u"?";
		}
	} else {
		// a guess at a neutral check
		bool enemy = actor->GetStat(IE_EA) != EA_NEUTRAL;
		// test for an injured string being present for this game
		ieStrRef strref = DisplayMessage::GetStringReference(HCStrings::Uninjured);
		if (enemy && strref != ieStrRef::INVALID) {
			// non-neutral, not in party: display injured string
			// these boundaries are just a guess
			HCStrings strIdx = HCStrings::Injured4;
			if (hp == maxhp) {
				strIdx = HCStrings::Uninjured;
			} else if (hp > (maxhp * 3) / 4) {
				strIdx = HCStrings::Injured1;
			} else if (hp > maxhp / 2) {
				strIdx = HCStrings::Injured2;
			} else if (hp > maxhp / 3) {
				strIdx = HCStrings::Injured3;
			}
			strref = DisplayMessage::GetStringReference(strIdx);
			String injuredstring = core->GetString(strref, STRING_FLAGS::NONE);
			tip += u"\n" + injuredstring;
		}
	}

	return tip;
}

Holder<Sprite2D> GameControl::GetTargetActionCursor(TargetMode mode)
{
	int curIdx = -1;
	switch (mode) {
		case TargetMode::Talk:
			curIdx = IE_CURSOR_TALK;
			break;
		case TargetMode::Attack:
			curIdx = IE_CURSOR_ATTACK;
			break;
		case TargetMode::Cast:
			curIdx = IE_CURSOR_CAST;
			break;
		case TargetMode::Defend:
			curIdx = IE_CURSOR_DEFEND;
			break;
		case TargetMode::Pick:
			curIdx = IE_CURSOR_PICK;
			break;
		default:
			break;
	}
	if (curIdx != -1) {
		return core->Cursors[curIdx];
	}
	return nullptr;
}

Holder<Sprite2D> GameControl::Cursor() const
{
	Holder<Sprite2D> cursor = View::Cursor();
	if (!cursor && lastCursor != IE_CURSOR_INVALID) {
		int idx = lastCursor & ~IE_CURSOR_GRAY;
		if (EventMgr::MouseDown()) {
			++idx;
		}
		cursor = core->Cursors[idx];
	}
	return cursor;
}

/** Mouse Over Event */
bool GameControl::OnMouseOver(const MouseEvent& me)
{
	if (!CurrentArea()) {
		return false;
	}

	UpdateLastActor(me.Pos());
	return true;
}

void GameControl::UpdateLastActorAfterMove()
{
	const Map* area = CurrentArea();
	if (!area || !IsReceivingEvents()) return;
	if (!cameraMoved) {
		// outside a fight, a creature can walk away from the pointer or die below it
		if (!lastActorID || core->IsTurnBased()) return;
		const Actor* actor = area->GetActorByGlobalID(lastActorID);
		if (actor && !actor->InMove() && actor->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN)) return;
	}
	// a click or a drag keeps its target until the button goes up
	if (EventMgr::MouseDown() || EventMgr::FingerDown()) return;

	// a panel and the turn order lane have their own labels, and a portrait sets the last actor
	const Point mousePos = EventMgr::MousePos();
	if (core->GetWindowManager()->IsPanelAt(mousePos) || SubviewAt(ConvertPointFromScreen(mousePos))) return;

	cameraMoved = false;
	const ieDword oldActorID = lastActorID;
	UpdateLastActor(mousePos);
	if (lastActorID != oldActorID) WindowManager::RestartTooltip();
}

void GameControl::UpdateLastActor(const Point& screenPos)
{
	const Map* area = CurrentArea();
	if (!area) return;

	Actor* lastActor = area->GetActorByGlobalID(lastActorID);

	// (un)highlight portrait border for pcs
	auto PulsateBorder = [&lastActor](bool enable) {
		if (!lastActor || !lastActor->InParty) return;

		const Window* win = GemRB::GetWindow(0, "PORTWIN");
		if (!win) return;

		Button* btn = GetControl<Button>(lastActor->InParty - 1, win);
		if (!btn) return;
		bool selected = lastActor->IsSelected();
		if (!selected) btn->EnableBorder(0, enable);
		btn->EnablePulsating(enable);
	};

	if (lastActor) {
		lastActor->SetOver(false);
		PulsateBorder(false);
	}

	// GameMousePos() can have the position of the previous event here: OnGlobalMouseMove runs after OnMouseOver
	Point gameMousePos = ConvertPointToMap(screenPos);
	lastActor = FindActorAt(area, gameMousePos);
	if (lastActor && lastActor->Modified[IE_EA] >= EA_CONTROLLED) {
		// A creature is visible when its feet are visible (see Map::DrawMap). The point under the mouse can be in the fog.
		if (!lastActor->ValidTarget(targetTypes) || !area->IsVisible(lastActor->Pos)) {
			lastActor = nullptr;
		}
	}

	if ((targetTypes & GA_NO_SELF) && lastActor == core->GetFirstSelectedActor()) {
		lastActor = nullptr;
	}

	if (lastActor && lastActor->GetStat(IE_NOCIRCLE)) {
		lastActor = nullptr;
	}

	SetLastActor(lastActor);
	PulsateBorder(true);
}

void GameControl::UpdateCursor()
{
	const Map* area = CurrentArea();
	if (!area) {
		lastCursor = IE_CURSOR_BLOCKED;
		return;
	}

	Point gameMousePos = GameMousePos();
	int nextCursor = area->GetCursor(gameMousePos);
	//make the invisible area really invisible
	if (nextCursor == IE_CURSOR_INVALID && !lastActorID) {
		lastCursor = IE_CURSOR_BLOCKED;
		return;
	}
	if (nextCursor == IE_CURSOR_BLOCKED) {
		// don't leak that an enemy is invisible and treat its space as passable
		// it's not necessarily lastActor, so we have to search again
		const Actor* actor = area->GetActor(gameMousePos, GA_NO_DEAD | GA_NO_UNSCHEDULED | GA_NO_ALLY);
		if (actor && actor->IsInvisibleTo(nullptr)) {
			lastCursor = IE_CURSOR_WALK;
			return;
		}
	}

	Door* overDoor = Scriptable::As<Door>(overMe);
	if (overDoor) {
		overDoor->Highlight = false;
	}
	Container* overContainer = Scriptable::As<Container>(overMe);
	if (overContainer) {
		overContainer->Highlight = false;
	}

	overMe = overDoor = area->TMap->GetDoor(gameMousePos);
	// ignore infopoints and containers beneath doors
	// pst mortuary door right above the starting position is a good test
	if (overDoor) {
		if (overDoor->Visible()) {
			nextCursor = overDoor->GetCursor(targetMode, lastCursor);
		} else {
			overMe = nullptr;
		}
	} else {
		if (core->IsTurnBased()) {
			overMe = overContainer = area->TMap->GetContainer(gameMousePos);
		}

		if (!overMe) {
			InfoPoint* overInfoPoint = area->TMap->GetInfoPoint(gameMousePos, false);
			overMe = overInfoPoint;
			if (overInfoPoint) {
				nextCursor = overInfoPoint->GetCursor(targetMode);
			}
		}

		// recheck in case the position was different, resulting in a new isVisible check
		if (nextCursor == IE_CURSOR_INVALID && !lastActorID) {
			lastCursor = IE_CURSOR_BLOCKED;
			return;
		}

		// don't allow summons to try travelling (alone), since it causes tons of loading
		if (nextCursor == IE_CURSOR_TRAVEL && core->GetGame()->OnlyNPCsSelected()) {
			lastCursor = IE_CURSOR_BLOCKED;
			return;
		}

		// let containers override infopoints if at the same location
		// needed in bg2 ar0809 or you can't get the loot on the altar
		// how ar3201 and a bunch in the pst mortuary (eg. near Ei-vene) show it as a usability win as well
		overContainer = area->TMap->GetContainer(gameMousePos);
		if (overContainer) {
			overMe = overContainer;
		}
	}

	if (overContainer) {
		nextCursor = overContainer->GetCursor(targetMode, lastCursor);
	}
	// recheck in case the position was different, resulting in a new isVisible check
	// fixes bg2 long block door in ar0801 above vamp beds, crashing on mouseover (too big)
	if (nextCursor == IE_CURSOR_INVALID && !lastActorID) {
		lastCursor = IE_CURSOR_BLOCKED;
		return;
	}

	const Actor* lastActor = area->GetActorByGlobalID(lastActorID);
	if (lastActor) {
		// don't change the cursor for birds
		if (lastActor->GetStat(IE_DONOTJUMP) == DNJ_BIRD) return;

		ieDword type = lastActor->GetStat(IE_EA);
		if (type >= EA_EVILCUTOFF || type == EA_GOODBUTRED) {
			nextCursor = IE_CURSOR_ATTACK;
		} else if (type > EA_CHARMED) {
			if (lastActor->GetStat(IE_NOCIRCLE)) return;
			nextCursor = IE_CURSOR_TALK;
			//don't let the pc to talk to frozen/stoned creatures
			ieDword state = lastActor->GetStat(IE_STATE_ID);
			if (state & ((STATE_CANTMOVE | STATE_FEEBLE) ^ STATE_SLEEP)) {
				nextCursor |= IE_CURSOR_GRAY;
			}
		} else {
			nextCursor = IE_CURSOR_NORMAL;
		}
	}

	if (targetMode == TargetMode::Talk) {
		nextCursor = IE_CURSOR_TALK;
		if (!lastActor) {
			nextCursor |= IE_CURSOR_GRAY;
		} else {
			//don't let the pc to talk to frozen/stoned creatures
			ieDword state = lastActor->GetStat(IE_STATE_ID);
			if (state & ((STATE_CANTMOVE | STATE_FEEBLE) ^ STATE_SLEEP)) {
				nextCursor |= IE_CURSOR_GRAY;
			}
		}
	} else if (targetMode == TargetMode::Attack) {
		nextCursor = IE_CURSOR_ATTACK;
		if (!lastActor && (!overMe || overMe->Type <= ST_TRIGGER)) {
			nextCursor |= IE_CURSOR_GRAY;
		}
	} else if (targetMode == TargetMode::Cast) {
		nextCursor = IE_CURSOR_CAST;
		// point is always valid if accessible
		// knock ignores that
		bool blocked = bool(area->GetBlocked(gameMousePos) & (PathMapFlags::PASSABLE | PathMapFlags::TRAVEL | PathMapFlags::ACTOR));
		bool ignoreSM = gamedata->GetSpecialSpell(spellName) & SpecialSpell::AreaTarget;
		// the ground behind the body of a creature does not matter
		if (!ignoreSM && (TargetsOnlyCreature() ? !lastActor : !blocked)) {
			nextCursor |= IE_CURSOR_GRAY;
		}
	} else if (targetMode == TargetMode::Defend) {
		nextCursor = IE_CURSOR_DEFEND;
		if (!lastActor) {
			nextCursor |= IE_CURSOR_GRAY;
		}
	} else if (targetMode == TargetMode::Pick) {
		if (lastActor) {
			nextCursor = IE_CURSOR_PICK;
		} else if (!overMe) {
			nextCursor = IE_CURSOR_STEALTH | IE_CURSOR_GRAY;
		}
	}

	if (nextCursor >= 0) {
		lastCursor = nextCursor;
	}
}

bool GameControl::IsDisabledCursor() const
{
	bool isDisabled = View::IsDisabledCursor();
	if (lastCursor != IE_CURSOR_INVALID)
		isDisabled |= bool(lastCursor & IE_CURSOR_GRAY);

	return isDisabled;
}

void GameControl::DebugPaint(const Point& p, bool sample) const noexcept
{
	if (DebugFlags & (DEBUG_SHOW_SEARCHMAP | DEBUG_SHOW_MATERIALMAP | DEBUG_SHOW_HEIGHTMAP | DEBUG_SHOW_LIGHTMAP)) {
		Map* map = CurrentArea();
		SearchmapPoint tile { p };
		TileProps::Property prop = TileProps::Property::SEARCH_MAP;
		if (DebugFlags & DEBUG_SHOW_MATERIALMAP) {
			prop = TileProps::Property::MATERIAL;
		} else if (DebugFlags & DEBUG_SHOW_HEIGHTMAP) {
			prop = TileProps::Property::ELEVATION;
		} else if (DebugFlags & DEBUG_SHOW_LIGHTMAP) {
			prop = TileProps::Property::LIGHTING;
		}

		if (sample) {
			DebugPropVal = map->tileProps.QueryTileProp(tile, prop);
		} else {
			map->tileProps.SetTileProp(tile, prop, DebugPropVal);
		}
	}
}

bool GameControl::OnMouseDrag(const MouseEvent& me)
{
	if (EventMgr::ModState(GEM_MOD_CTRL)) {
		DebugPaint(ConvertPointToMap(me.Pos()), false);
		return true;
	}

	if (me.ButtonState(GEM_MB_MIDDLE)) {
		Scroll(me.Delta());
		return true;
	}

	if (me.ButtonState(GEM_MB_MENU)) {
		InitFormation(gameClickPoint, true);
		return true;
	}

	if (targetMode != TargetMode::None || lootCircle.IsActive()) {
		// we are in a target mode; nothing here applies
		return true;
	}

	if (overMe) {
		return true;
	}

	if (me.ButtonState(GEM_MB_ACTION) && !isFormationRotation) {
		isSelectionRect = true;
		SetCursor(core->Cursors[IE_CURSOR_PRESSED]);
	}

	return true;
}

bool GameControl::OnTouchDown(const TouchEvent& te, unsigned short mod)
{
	if (EventMgr::NumFingersDown() == 2) {
		// container highlights
		DebugFlags |= DEBUG_SHOW_CONTAINERS | DEBUG_SHOW_DOORS;
	}

	if (te.numFingers == 1) {
		HoverAtTouch(te);
		touchDownPos = te.Pos();
	}

	// TODO: check pressure to distinguish between tooltip and HP modes
	if (View::OnTouchDown(te, mod)) {
		if (te.numFingers == 1) {
			// if an actor is being touched show HP
			Actor* actor = GetLastActor();
			if (actor) {
				actor->DisplayHeadHPRatio();
			}
		}
		return true;
	}
	return false;
}

bool GameControl::OnTouchUp(const TouchEvent& te, unsigned short mod)
{
	if (EventMgr::ModState(GEM_MOD_ALT) == false) {
		DebugFlags &= ~(DEBUG_SHOW_CONTAINERS | DEBUG_SHOW_DOORS);
	}

	if (te.numFingers == 1) {
		HoverAtTouch(te);
	}
	return View::OnTouchUp(te, mod);
}

// A touch has no hover, and the cursor is only refreshed when a frame is drawn, so a quick tap would
// otherwise be judged by whatever the pointer was last over (often "blocked" by a screen edge).
void GameControl::HoverAtTouch(const TouchEvent& te)
{
	screenMousePos = te.Pos();
	OnMouseOver(MouseEventFromTouch(te, false));
	UpdateCursor();
}

bool GameControl::OnTouchGesture(const GestureEvent& gesture)
{
	if (gesture.numFingers == 1) {
		if (targetMode != TargetMode::None) {
			// we are in a target mode; nothing here applies
			return true;
		}

		// a finger always wobbles a little during a tap; like the mouse, only a real drag selects
		Point moved = gesture.Pos() - touchDownPos;
		if (!isSelectionRect && std::abs(moved.x) <= EventMgr::mouseDragRadius && std::abs(moved.y) <= EventMgr::mouseDragRadius) {
			return true;
		}

		screenMousePos = gesture.Pos();
		isSelectionRect = true;
	} else if (gesture.numFingers == 2) {
		if (gesture.dTheta < -0.2 || gesture.dTheta > 0.2) { // TODO: actually figure out a good number
			if (EventMgr::ModState(GEM_MOD_ALT) == false) {
				DebugFlags &= ~(DEBUG_SHOW_CONTAINERS | DEBUG_SHOW_DOORS);
			}

			isSelectionRect = false;

			if (core->GetGame()->selected.size() <= 1) {
				isFormationRotation = false;
			} else {
				screenMousePos = gesture.fingers[1].Pos();
				InitFormation(screenMousePos, true);
			}
		} else { // scroll viewport
			PlayerMovedCamera();
			MoveViewportBy(Point() - gesture.Delta());
		}
	} else if (gesture.numFingers == 3) { // keyboard/console
		enum class SWIPE { DOWN = -1,
				   NONE = 0,
				   UP = 1 };
		SWIPE swipe = SWIPE::NONE;
		if (gesture.deltaY < -EventMgr::mouseDragRadius) {
			swipe = SWIPE::UP;
		} else if (gesture.deltaY > EventMgr::mouseDragRadius) {
			swipe = SWIPE::DOWN;
		}

		Window* consoleWin = GemRB::GetWindow(0, "WIN_CON");
		assert(consoleWin);

		// swipe up to show the keyboard
		// if the kwyboard is showing swipe up to access console
		// swipe down to hide both keyboard and console
		switch (swipe) {
			case SWIPE::DOWN:
				consoleWin->Close();
				VideoDriver->StopTextInput();
				consoleWin->Close();
				break;
			case SWIPE::UP:
				if (VideoDriver->InTextInput()) {
					consoleWin->Focus();
				}
				VideoDriver->StartTextInput();
				break;
			case SWIPE::NONE:
				break;
		}
	}
	return true;
}

Point GameControl::GameMousePos() const
{
	return ConvertPointToMap(screenMousePos);
}

bool GameControl::OnGlobalMouseMove(const Event& e)
{
	// we are using the window->IsDisabled on purpose
	// to avoid bugs, we are disabling the window when we open one of the "top window"s
	// GC->IsDisabled is for other uses
	if (!window || window->IsDisabled() || (Flags() & IgnoreEvents) || scrollKeysActive) {
		return false;
	}

	if (e.mouse.ButtonState(GEM_MB_MIDDLE)) {
		// if we are panning the map don't scroll from being at the edge
		vpVector.reset();
		return false;
	}

	Region mask = frame;
	mask.ExpandAllSides(-1 * core->config.EdgeScrollOffset);

	screenMousePos = e.mouse.Pos();
	Point mp = ConvertPointFromScreen(e.mouse.Pos());
	int mousescrollspd = core->GetMouseScrollSpeed();
	// a touch screen has no hovering pointer: it rests where the last finger lifted, often by an edge,
	// so edge scrolling would never stop; panning is done with the two finger gesture instead
	if (EventMgr::TouchInputEnabled) {
		mousescrollspd = 0;
	}

	if (mp.x < mask.x) {
		vpVector.x = -mousescrollspd;
	} else if (mp.x > mask.x + mask.w) {
		vpVector.x = mousescrollspd;
	} else {
		vpVector.x = 0;
	}

	if (mp.y < mask.y) {
		vpVector.y = -mousescrollspd;
	} else if (mp.y > mask.y + mask.h) {
		vpVector.y = mousescrollspd;
	} else {
		vpVector.y = 0;
	}

	if (!vpVector.IsZero()) {
		// cancel any scripted moves
		// we are not in dialog or cutscene mode anymore
		// and the user is attempting to move the viewport
		core->timer.SetMoveViewPort(Viewport().origin, 0, false);
	}

	return true;
}

void GameControl::MoveViewportUnlockedTo(Point p, bool center)
{
	if (center) {
		p -= Viewport().size.Center();
	}

	updateVPTimer = true;
	zoomView.SetOrigin(p.x, p.y);
	CameraChanged();
}

void GameControl::CameraChanged()
{
	cameraMoved = true;
	viewport = zoomView.DrawingViewport();
	const Region view = Viewport();
	core->GetAudioDrv()->SetListenerPosition(view.origin + view.size.Center());
}

int GameControl::MessageWindowHeight() const
{
	const TextArea* mta = core->GetMessageTextArea();
	if (!mta) return 0;
	const Region& window = mta->GetWindow()->Frame();
	if (!InDialog()) return window.h;
	// the button to continue is below the message window. The circle of a person does not go behind the window.
	constexpr int CIRCLE = 20;
	return std::max(window.h, frame.h - window.y) + CIRCLE;
}

// The message window grows after the start of a dialogue, and the player can change its size:
// keep the person who speaks above it.
void GameControl::UpdateDialogCamera()
{
	const int height = InDialog() ? MessageWindowHeight() : 0;
	if (height == dialogHeight) return;
	dialogHeight = height;
	const Scriptable* target = height ? dialoghandler->GetTarget() : nullptr;
	if (!target) return;
	Point p = target->Pos;
	p.y += static_cast<int>(height / zoomView.Target()) / 2;
	core->timer.SetMoveViewPort(p, DIALOG_MOVE_SPEED, true);
}

bool GameControl::MoveViewportTo(Point p, bool center, int speed)
{
	if (updateVPTimer && speed) {
		updateVPTimer = false;
		if (center) {
			// also account for message window height, since it can cover the center of the
			// window at lowest resolutions and we want to center in the visible map space
			// GlobalTimer does its own centering, so we only offset
			p.y += static_cast<int>(MessageWindowHeight() / zoomView.Target()) / 2;
		}
		core->timer.SetMoveViewPort(p, speed, center);
		return CurrentArea() != nullptr;
	}
	return MoveViewportTo(p.x, p.y, center);
}

bool GameControl::MoveViewportTo(double x, double y, bool center)
{
	updateVPTimer = true;
	const auto& origin = zoomView.Origin();
	if (x == origin.x && y == origin.y) return false;
	const Map* area = CurrentArea();
	if (!area) return true;

	const ZoomView::Position middle { x, y };
	if (center) {
		// should we account for the message window height here too?
		const Point half = Viewport().size.Center();
		x -= half.x;
		y -= half.y;
	}
	const bool canMove = zoomView.Clamp(x, y, area->GetSize(), MessageWindowHeight(), core->IsTurnBased());
	zoomView.SetOrigin(x, y);
	if (center) KeepZoomCenter(middle);
	CameraChanged();
	if (canMove) {
		core->GetAudioSpatialMonitor().UpdateSoundEffects();
	}
	return canMove;
}

void GameControl::KeepZoomCenter(const ZoomView::Position& p)
{
	// a zoom to the mouse pointer must not move the camera away from its new center
	if (zoomView.IsAnimating()) zoomView.KeepCenter(p.x, p.y);
}

Point GameControl::CorrectOrigin(const Point& p) const
{
	const Map* area = CurrentArea();
	if (!area) return p;
	double x = p.x;
	double y = p.y;
	zoomView.Clamp(x, y, area->GetSize(), MessageWindowHeight(), core->IsTurnBased());
	return Point(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
}

bool GameControl::MoveViewportBy(const Point& distance)
{
	const auto& origin = zoomView.Origin();
	return MoveViewportTo(origin.x + distance.x / zoomView.Zoom(), origin.y + distance.y / zoomView.Zoom(), false);
}

//generate action code for source actor to try to attack a target
void GameControl::TryToAttack(Actor* source, const Actor* tgt) const
{
	if (source->GetStat(IE_SEX) == SEX_ILLUSION) return;
	if (RefuseAttack(source)) return;
	source->CommandActor(GenerateActionDirect("NIDSpecial3()", tgt));
}

//generate action code for source actor to try to defend a target
void GameControl::TryToDefend(Actor* source, const Actor* tgt) const
{
	source->SetModal(Modal::None);
	source->CommandActor(GenerateActionDirect("NIDSpecial4()", tgt));
}

// generate action code for source actor to try to pick pockets of a target (if an actor)
// else if door/container try to pick a lock/disable trap
// The -1 flag is a placeholder for dynamic target IDs
void GameControl::TryToPick(Actor* source, const Scriptable* tgt) const
{
	source->SetModal(Modal::None);
	std::string cmdString;
	cmdString.reserve(20);
	switch (tgt->Type) {
		case ST_ACTOR:
			cmdString = "PickPockets([-1])";
			break;
		case ST_DOOR:
		case ST_CONTAINER:
			if (((const Highlightable*) tgt)->Trapped && ((const Highlightable*) tgt)->TrapDetected) {
				cmdString = "RemoveTraps([-1])";
			} else {
				cmdString = "PickLock([-1])";
			}
			break;
		default:
			Log(ERROR, "GameControl", "Invalid pick target of type {}", tgt->Type);
			return;
	}
	source->CommandActor(GenerateActionDirect(std::move(cmdString), tgt));
}

// In turn-based mode a caster with the status "Casting" keeps the spell to the end of the round (B19).
// A short spell counts down while its cast animation plays (B174, B185). An order stops each of them.
static bool KeepsSpell(const Actor* actor)
{
	return core->IsTurnBased() && (actor->CastingSpell || actor->waitingItemSpell || (actor->SpellCountdown && actor->CurrentActionState > 0));
}

// A quick item casts its own spell, for example a scroll with the option "Quick items: All". The spell takes
// effect at the end of the round, and the action of the turn stays: a different spell can start before it (B418).
static bool ItemSpellCanWait(const Actor* actor, const ResRef& nextSpell)
{
	const Holder<Action> action = actor->GetCurrentAction();
	const TurnBasedCombatManager& tbc = core->tbcManager;
	if (!core->IsTurnBased() || !action || !(action->flags & ACF_EFFECT_CAST) || actor->CastingSpell || !SpellWaitsForRound(actor)) return false;
	if (actor != tbc.currentTurnBasedActor || tbc.currentTurnBasedList != 0) return false;
	return tbc.HasMainAction() || SpellNeedsNoAction(nextSpell, actor);
}

// Refuse a new order for a caster and tell the player why. Without this, the order stops the spell
// (B80, B168, B172, B174, B185).
bool GameControl::RefuseWhileCasting(const Actor* source)
{
	if (!KeepsSpell(source)) {
		return false;
	}
	String msg = Translate(1005, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// In a turn-based fight a character casts only in its own turn. Refuse the spell order of a character
// that does not have the turn and tell the player why. Without this, the spell action waits in the
// queue and the start of its turn clears it (B107).
// A character with the status "Casting" gets the message of RefuseWhileCasting.
bool GameControl::RefuseSpellOutOfTurn(Actor* source)
{
	if (!core->IsTurnBased() || !source->InInitiativeList() || source->CastingSpell || source == core->tbcManager.currentTurnBasedActor) {
		return false;
	}
	String msg = Translate(1006, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// In a turn-based fight a character acts only in its own turn. Refuse an order when no
// selected actor has the turn and tell the player why. Without this, the order waits in the queue and
// the start of the next turn clears it (B145).
// A character that casts a spell also gets no order (see RefuseWhileCasting).
static bool RefuseOrder()
{
	if (!core->IsTurnBased()) {
		return false;
	}
	const Actor* current = core->GetSelectedTurnBasedActor();
	if (current && GameControl::RefuseWhileCasting(current)) {
		return true;
	}
	const TurnBasedCombatManager& tbc = core->tbcManager;
	const std::vector<Actor*>& selected = core->GetGame()->selected;
	if (selected.empty()) {
		return false;
	}
	for (Actor* actor : selected) {
		if (KeepsSpell(actor)) continue;
		// An opportunity attack interrupts the turn of currentTurnBasedActorOld. An actor out of the fight has no turns.
		if (actor == tbc.currentTurnBasedActor || actor == tbc.currentTurnBasedActorOld || !actor->InInitiativeList()) {
			return false;
		}
	}
	const Actor* mainActor = GetMainSelectedActor();
	if (GameControl::RefuseWhileCasting(mainActor)) {
		return true;
	}
	String msg = Translate(1000, mainActor->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// The button Thieving excludes enemies and creatures with STATE_CANTSTEAL (for example feebleminded) from the targets.
// Tell the player why. Without this, the click has no effect and the target mode stays: each click on the ground also
// has no effect (B317, B320, B324).
bool GameControl::RefuseStealFrom(const Actor* target)
{
	Actor* thief = GetMainSelectedActor();
	if (targetMode != TargetMode::Pick || !thief) return false;

	if (!target->ValidTarget(targetTypes & GA_NO_ENEMY)) {
		displaymsg->DisplayMsgAtLocation(HCStrings::PickpocketEvil, FT_ANY, thief, thief, GUIColors::WHITE);
	} else if (!target->ValidTarget(targetTypes & GA_ACTION)) {
		String msg = Translate(1021, thief->GetShortName());
		displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	} else {
		return false;
	}
	ResetTargetMode();
	return true;
}

// The same for the creature at a point of the map.
bool GameControl::RefuseStealAt(const Point& p)
{
	if (targetMode != TargetMode::Pick) return false;
	const Map* area = CurrentArea();
	if (!area) return false;

	// UpdateLastActor ignores an excluded creature, but not a party member
	const Actor* target = GetLastActor();
	if (!target) {
		const int flags = (targetTypes & ~(GA_ACTION | GA_NO_ENEMY)) | GA_NO_UNSCHEDULED;
		target = area->GetActor(p, flags);
		if (!target && core->IsTurnBased()) {
			target = area->GetActorBySprite(p, flags);
		}
		if (!target || target->GetStat(IE_NOCIRCLE) || !area->IsVisible(target->Pos)) return false;
	}
	return RefuseStealFrom(target);
}

// The spell Identify takes too long for a fight, also from a scroll. Refuse it for each character,
// also in its own turn, and tell the player why (docs/RULES.md, B177, B184).
// IsTurnBased() is false for a moment between two rounds, so examine the turn order.
bool GameControl::RefuseIdentifyInFight(const Actor* source, bool useItem)
{
	if (!core->IsTurnBasedEnabled() || core->tbcManager.initiatives[0].empty()) {
		return false;
	}
	String name = source->GetShortName();
	String msg = useItem ? Translate(1011, name) : Translate(1012, name);
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// A free attack is an attack only (docs/RULES.md, B70). Refuse a spell or an item and tell the player why.
bool GameControl::RefuseInFreeAttack(const Actor* source)
{
	if (!core->tbcManager.MakesFreeAttack(source)) {
		return false;
	}
	String msg = Translate(1001, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// A conversation costs the main action of the turn (docs/RULES.md, B247). Refuse it if the character
// cannot pay for it now, and tell the player why.
bool GameControl::RefuseTalk(const Actor* source)
{
	if (!core->IsTurnBased() || !source->InInitiativeList()) {
		return false;
	}
	const TurnBasedCombatManager& tbc = core->tbcManager;
	String msg;
	if (source != tbc.currentTurnBasedActor) {
		msg = Translate(1018, source->GetShortName());
	} else if (tbc.FreeAttackRuns() || tbc.currentTurnBasedList != 0) {
		msg = Translate(1001, source->GetShortName());
	} else if (!tbc.HasMainAction()) {
		msg = Translate(1019, source->GetShortName());
	} else {
		return false;
	}
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// In turn-based mode a feebleminded character can only move, attack and drink potions (docs/RULES.md, B548).
// Refuse other orders and tell the player why. text: the number of the message.
bool GameControl::RefuseFeebleminded(const Actor* source, int text)
{
	if (!source->IsFeebleminded()) {
		return false;
	}
	String msg = Translate(text, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// The button Thieving costs the main action of the turn. Refuse the order if the character cannot pay for it
// now, and tell the player why. Without this, nothing happens (B327).
bool GameControl::RefuseThieving(const Actor* source)
{
	if (RefuseFeebleminded(source, 1030)) {
		return true;
	}
	const TurnBasedCombatManager& tbc = core->tbcManager;
	// RefuseOrder has the message for a character that does not have the turn
	if (!core->IsTurnBased() || !source->InInitiativeList() || source != tbc.currentTurnBasedActor) {
		return false;
	}
	String msg;
	if (tbc.FreeAttackRuns() || tbc.currentTurnBasedList != 0) {
		msg = Translate(1001, source->GetShortName());
	} else if (!tbc.HasMainAction()) {
		msg = Translate(1020, source->GetShortName());
	} else {
		return false;
	}
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// An attack costs the main action of the turn. Refuse the order if the character has no action left, and tell the
// player why. Without this, nothing happens next to the enemy, and a far enemy gives a wrong message (B360).
bool GameControl::RefuseAttack(const Actor* source)
{
	const TurnBasedCombatManager& tbc = core->tbcManager;
	// RefuseOrder has the message for a character that does not have the turn
	if (!core->IsTurnBased() || !source->InInitiativeList() || source != tbc.currentTurnBasedActor) {
		return false;
	}
	// An order does not change a free attack or the missiles of the round (see CommandActor)
	if (tbc.HasMainAction() || tbc.FreeAttackRuns() || tbc.VolleyRuns(source)) {
		return false;
	}
	String msg = Translate(1017, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

//generate action code for source actor to try to disable trap (only trap type active regions)
void GameControl::TryToDisarm(Actor* source, const InfoPoint* tgt) const
{
	if (tgt->Type != ST_PROXIMITY || RefuseOrder() || RefuseThieving(source)) return;

	source->SetModal(Modal::None);
	source->CommandActor(GenerateActionDirect("RemoveTraps([-1])", tgt));
}

// In turn-based mode an extra turn (initiative list 1 or higher) gives only an attack (B30).
// A spell also needs the main action of the turn (B73). Refuse a spell in these turns and
// tell the player why. Without this, the spell action waits in the queue and nothing happens.
// The same rule applies to an item (B90, B91). A quick item needs the free action.
// itemSlot: -1 for a spell. spellType: the spell book. A special ability has its own message (B287).
static bool RefuseCastInTurn(Actor* source, int itemSlot, int spellType, const ResRef& spellRes, bool onPoint)
{
	if (!core->IsTurnBased() || !source->InInitiativeList()) {
		return false;
	}
	const TurnBasedCombatManager& tbc = core->tbcManager;
	if (source != tbc.currentTurnBasedActor) {
		return itemSlot < 0 && GameControl::RefuseSpellOutOfTurn(source);
	}
	if (GameControl::RefuseInFreeAttack(source)) {
		return true;
	}
	if (tbc.VolleyRuns(source)) {
		displaymsg->DisplayString(Translate(1016, source->GetShortName()), GUIColors::WHITE, nullptr);
		return true;
	}
	bool freeAction = false;
	bool potion = false;
	if (itemSlot >= 0) {
		ResRef itemRef;
		const Item* item = ResolveItemName(itemRef, source, itemSlot) ? gamedata->GetItem(itemRef, true) : nullptr;
		if (!item) {
			return false;
		}
		freeAction = ItemUsesFreeAction(source, itemSlot, item->ItemType);
		potion = freeAction && item->ItemType == 9; // 9 = IT_POTION
		gamedata->FreeItem(item, itemRef, false);
	}
	const bool needsNoAction = itemSlot < 0 && SpellNeedsNoAction(spellRes, source);
	String msg;
	// A character can drink a potion in an extra turn (B36), but not throw one.
	if (tbc.currentTurnBasedList != 0 && (!potion || onPoint)) {
		msg = Translate(1001, source->GetShortName());
	} else if (freeAction && !tbc.HasFreeAction()) {
		msg = Translate(1003, source->GetShortName());
	} else if (!freeAction && !needsNoAction && !tbc.HasMainAction()) {
		int text = 1007;
		if (itemSlot >= 0) {
			text = 1008;
		} else if (spellType == IE_SPELL_TYPE_INNATE) {
			text = 1009;
		}
		msg = Translate(text, source->GetShortName());
	} else {
		return false;
	}
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// In turn-based mode a silenced character cannot start a spell. Refuse the spell order and tell the
// player why. Without this, the order uses the spell and the action and nothing happens (B166).
static bool RefuseSpellInSilence(const Actor* source, const ResRef& spellRes)
{
	if (!core->IsTurnBased()) {
		return false;
	}
	const Spell* spl = gamedata->GetSpell(spellRes, true);
	if (!spl) {
		return false;
	}
	bool silenced = source->IsSilencedFor(spl);
	gamedata->FreeSpell(spl, spellRes, false);
	if (!silenced) {
		return false;
	}
	String msg = Translate(1013, source->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// The portrait of a party member is also a target when the character is in a different area. Refuse the
// spell or the item and tell the player why. Without this, the caster walks to that area (B314).
static bool RefuseTargetInOtherArea(const Actor* source, const Actor* tgt)
{
	if (source->GetCurrentArea() == tgt->GetCurrentArea()) {
		return false;
	}
	String msg = Translate(1014, tgt->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// A spell for a dead character, for example Raise Dead, does nothing useful on a living one. Refuse the target and tell
// the player why. Without this, the order uses the spell and the action (B471).
static bool RefuseLivingTarget(Actor* source, const Actor* tgt, const ResRef& spellRes)
{
	if (!tgt->ValidTarget(GA_NO_DEAD)) {
		return false;
	}
	const Spell* spl = gamedata->GetSpell(spellRes, true);
	if (!spl) {
		return false;
	}
	const int level = std::max<int>(1, source->GetCasterLevel(spl->SpellType));
	const SPLExtHeader* header = spl->GetExtHeader(spl->GetHeaderIndexFromLevel(level));
	const bool needsDead = header && header->Target == TARGET_DEAD;
	gamedata->FreeSpell(spl, spellRes, false);
	if (!needsDead) {
		return false;
	}
	String msg = Translate(1015, tgt->GetShortName());
	displaymsg->DisplayString(std::move(msg), GUIColors::WHITE, nullptr);
	return true;
}

// In turn-based mode one use of an item gives one shot, also if the item has more targets (B96).
// The other shots have no action, so the last shot, the one that uses the charge, never comes.
static bool ItemGivesOneShot(Actor* source)
{
	return core->IsTurnBased() && source->InInitiativeList();
}

//generate action code for source actor to use item/cast spell on a point
void GameControl::TryToCast(Actor* source, const Point& tgt)
{
	if ((targetTypes & GA_POINT) == false) {
		return; // not allowed to target point
	}
	const bool itemSpellWaits = spellOrItem >= 0 && ItemSpellCanWait(source, spellName);
	if (spellOrItem >= 0 && !itemSpellWaits && RefuseWhileCasting(source)) {
		ResetTargetMode();
		return;
	}

	if (!spellCount) {
		ResetTargetMode();
		return; // not casting or using an own item
	}
	if (RefuseCastInTurn(source, spellOrItem < 0 ? spellSlot : -1, spellOrItem, spellName, true)) {
		ResetTargetMode();
		return;
	}
	if (spellOrItem >= 0 && RefuseSpellInSilence(source, spellName)) {
		ResetTargetMode();
		return;
	}
	if (itemSpellWaits) {
		source->HoldItemSpell();
	} else {
		source->Stop();
	}

	spellCount--;
	if (spellOrItem < 0 && ItemGivesOneShot(source)) {
		spellCount = 0;
	}
	std::string tmp;
	tmp.reserve(30);
	if (spellOrItem >= 0) {
		if (spellIndex < 0) {
			tmp = "SpellPointNoDec(\"\",[0.0])";
		} else {
			tmp = "SpellPoint(\"\",[0.0])";
		}
	} else {
		//using item on target
		tmp = "UseItemPoint(\"\",[0,0],0)";
	}
	Holder<Action> action = GenerateAction(std::move(tmp));
	action->pointParameter = tgt;
	if (spellOrItem >= 0) {
		if (spellIndex < 0) {
			action->resref0Parameter = spellName;
			action->resref1Parameter = listSpell;
			listSpell.Reset();
		} else {
			const CREMemorizedSpell* si;
			//spell casting at target
			si = source->spellbook.GetMemorizedSpell(spellOrItem, spellSlot, spellIndex);
			if (!si) {
				ResetTargetMode();
				return;
			}
			action->resref0Parameter = si->SpellResRef;
		}
	} else {
		action->int0Parameter = spellSlot;
		action->int1Parameter = spellIndex;
		action->int2Parameter = UI_SILENT;
		//for multi-shot items like BG wand of lightning
		if (spellCount) {
			action->int2Parameter |= UI_NOAURA | UI_NOCHARGE;
		}
	}
	action->flags |= ACF_PLAYER;
	source->AddAction(std::move(action));
	core->tbcManager.NoteCastOrder(source);
	if (!spellCount) {
		ResetTargetMode();
	}
}

//generate action code for source actor to use item/cast spell on another actor
void GameControl::TryToCast(Actor* source, const Actor* tgt)
{
	const bool itemSpellWaits = spellOrItem >= 0 && ItemSpellCanWait(source, spellName);
	if (spellOrItem >= 0 && !itemSpellWaits && RefuseWhileCasting(source)) {
		ResetTargetMode();
		return;
	}
	// pst has no aura pollution
	bool aural = true;
	if (spellCount >= 1000) {
		spellCount -= 1000;
		aural = false;
	}

	if (!spellCount) {
		ResetTargetMode();
		return; //not casting or using an own item
	}
	if (RefuseCastInTurn(source, spellOrItem < 0 ? spellSlot : -1, spellOrItem, spellName, false)) {
		ResetTargetMode();
		return;
	}
	if (spellOrItem >= 0 && RefuseSpellInSilence(source, spellName)) {
		ResetTargetMode();
		return;
	}
	if (RefuseTargetInOtherArea(source, tgt)) {
		ResetTargetMode();
		return;
	}
	if (spellOrItem >= 0 && RefuseLivingTarget(source, tgt, spellName)) {
		ResetTargetMode();
		return;
	}
	if (itemSpellWaits) {
		source->HoldItemSpell();
	} else {
		source->Stop();
	}

	// cannot target spells on invisible or sanctuaried creatures
	// invisible actors are invisible, so this is usually impossible by itself, but improved invisibility changes that
	if (source != tgt && tgt->Untargetable(spellName, source)) {
		displaymsg->DisplayConstantStringName(HCStrings::NoSeeNoCast, GUIColors::RED, source);
		ResetTargetMode();
		return;
	}

	spellCount--;
	if (spellOrItem < 0 && ItemGivesOneShot(source)) {
		spellCount = 0;
	}
	std::string tmp;
	tmp.reserve(20);
	if (spellOrItem >= 0) {
		if (spellIndex < 0) {
			tmp = "NIDSpecial7()";
		} else {
			tmp = "NIDSpecial6()";
		}
	} else {
		//using item on target
		tmp = "NIDSpecial5()";
	}
	Holder<Action> action = GenerateActionDirect(std::move(tmp), tgt);
	if (spellOrItem >= 0) {
		if (spellIndex < 0) {
			action->resref0Parameter = spellName;
			action->resref1Parameter = listSpell;
			listSpell.Reset();
		} else {
			const CREMemorizedSpell* si;
			//spell casting at target
			si = source->spellbook.GetMemorizedSpell(spellOrItem, spellSlot, spellIndex);
			if (!si) {
				ResetTargetMode();
				return;
			}
			action->resref0Parameter = si->SpellResRef;
		}
	} else {
		action->int0Parameter = spellSlot;
		action->int1Parameter = spellIndex;
		action->int2Parameter = UI_SILENT;
		if (!aural) {
			action->int2Parameter |= UI_NOAURA;
		}
		//for multi-shot items like BG wand of lightning
		if (spellCount) {
			action->int2Parameter |= UI_NOAURA | UI_NOCHARGE;
		}
	}
	action->flags |= ACF_PLAYER;
	source->AddAction(std::move(action));
	core->tbcManager.NoteCastOrder(source);
	if (!spellCount) {
		ResetTargetMode();
	}
}

//generate action code for source actor to use talk to target actor
void GameControl::TryToTalk(Actor* source, const Actor* tgt) const
{
	if (source->GetStat(IE_SEX) == SEX_ILLUSION || source->fxqueue.HasEffectWithParam(puppet_ref, 3)) {
		return;
	}
	if (RefuseTalk(source)) {
		return;
	}
	//Nidspecial1 is just an unused action existing in all games
	//(non interactive demo)
	//i found no fitting action which would emulate this kind of
	// dialog initiation
	source->SetModal(Modal::None);
	dialoghandler->SetTarget(tgt); //this is a hack, but not so deadly
	source->CommandActor(GenerateActionDirect("NIDSpecial1()", tgt));
}

//generate action code for actor appropriate for the target mode when the target is a container
void GameControl::HandleContainer(Container* container, Actor* actor)
{
	if (actor->GetStat(IE_SEX) == SEX_ILLUSION || actor->fxqueue.HasEffectWithParam(puppet_ref, 3)) {
		return;
	}
	//container is disabled, it should not react
	if (container->Flags & CONT_DISABLED) {
		return;
	}

	if ((targetMode == TargetMode::Cast) && spellCount) {
		//we'll get the container back from the coordinates
		targetTypes |= GA_POINT;
		TryToCast(actor, container->Pos);
		//Do not reset target_mode, TryToCast does it for us!!
		return;
	}

	core->SetEventFlag(EF_RESETTARGET);

	if (targetMode == TargetMode::Attack) {
		std::string Tmp = fmt::format("BashDoor(\"{}\")", container->GetScriptName());
		actor->CommandActor(GenerateAction(std::move(Tmp)));
		return;
	}

	if (targetMode == TargetMode::Pick) {
		TryToPick(actor, container);
		return;
	}

	// familiars can not pick up items
	if (actor->GetBase(IE_EA) == EA_FAMILIAR) {
		displaymsg->DisplayConstantString(HCStrings::FamiliarNoHands, GUIColors::WHITE, actor);
		return;
	}

	container->AddTrigger(TriggerEntry(trigger_clicked, actor->GetGlobalID()));
	core->SetCurrentContainer(actor, container);
	actor->CommandActor(GenerateAction("UseContainer()"));
}

//generate action code for actor appropriate for the target mode when the target is a door
void GameControl::HandleDoor(Door* door, Actor* actor)
{
	if (actor->GetStat(IE_SEX) == SEX_ILLUSION) return;
	if ((targetMode == TargetMode::Cast) && spellCount) {
		//we'll get the door back from the coordinates
		unsigned int dist;
		const Point* p = door->GetClosestApproach(actor, dist);
		TryToCast(actor, *p);
		return;
	}

	core->SetEventFlag(EF_RESETTARGET);

	if (targetMode == TargetMode::Attack) {
		std::string Tmp = fmt::format("BashDoor(\"{}\")", door->GetScriptName());
		actor->CommandActor(GenerateAction(std::move(Tmp)));
		return;
	}

	if (targetMode == TargetMode::Pick) {
		TryToPick(actor, door);
		return;
	}

	door->AddTrigger(TriggerEntry(trigger_clicked, actor->GetGlobalID()));
	// internal gemrb toggle door action hack - should we use UseDoor instead?
	auto toggle = GenerateAction("NIDSpecial9()");
	toggle->int0Parameter = door->GetGlobalID();
	actor->CommandActor(std::move(toggle));
}

//generate action code for actor appropriate for the target mode when the target is an active region (infopoint, trap or travel)
bool GameControl::HandleActiveRegion(InfoPoint* trap, Actor* actor, const Point& p)
{
	if (actor->GetStat(IE_SEX) == SEX_ILLUSION) return false;
	if ((targetMode == TargetMode::Cast) && spellCount) {
		//we'll get the active region from the coordinates (if needed)
		TryToCast(actor, p);
		//don't bother with this region further
		return true;
	}
	if (targetMode == TargetMode::Pick) {
		TryToDisarm(actor, trap);
		return true;
	}
	if (actor->fxqueue.HasEffectWithParam(puppet_ref, 3)) return false;

	switch (trap->Type) {
		case ST_TRAVEL:
			trap->AddTrigger(TriggerEntry(trigger_clicked, actor->GetGlobalID()));
			actor->objects.LastMarked = trap->GetGlobalID();
			//clear the go closer flag
			trap->GetCurrentArea()->LastGoCloser = 0;
			return false;
		case ST_TRIGGER:
			// pst, eg. ar1500
			if (!trap->GetDialog().IsEmpty()) {
				trap->AddAction("Dialogue([PC])");
				return true;
			}

			// always display overhead text; totsc's ar0511 library relies on it
			DisplayString(trap);

			//the importer shouldn't load the script
			//if it is unallowed anyway (though
			//deactivated scripts could be reactivated)
			//only the 'trapped' flag should be honoured
			//there. Here we have to check on the
			//reset trap and deactivated flags
			if (trap->Scripts[0]) {
				if (!(trap->Flags & TRAP_DEACTIVATED) && !(GetDialogueFlags() & DF_FREEZE_SCRIPTS)) {
					trap->AddTrigger(TriggerEntry(trigger_clicked, actor->GetGlobalID()));
					actor->objects.LastMarked = trap->GetGlobalID();
					//directly feeding the event, even if there are actions in the queue
					//trap->Scripts[0]->Update();
					// FIXME
					trap->ExecuteScript(1);
					trap->ProcessActions();
				}
			}

			// bleh, pst has this infopoint that needs to trigger, but covers two others that also do
			if (trap->Flags & TRAP_SILENT) {
				// recheck if there are other infopoints at this position
				const Map* map = trap->GetCurrentArea();
				InfoPoint* ip2 = map->TMap->GetInfoPoint(p, true);
				DisplayString(ip2);
			}

			if (trap->GetUsePoint()) {
				if (RefuseWhileCasting(actor)) return true;
				std::string Tmp = fmt::format("TriggerWalkTo(\"{}\")", trap->GetScriptName());
				actor->CommandActor(GenerateAction(std::move(Tmp)));
				return true;
			}
			return true;
		default:;
	}
	return false;
}

// Calculate the angle between a clicked point and the first selected character,
// so that we can set a sensible orientation for the formation.
void GameControl::InitFormation(const Point& clickPoint, bool rotating)
{
	// Of course single actors don't get rotated, but we need to ensure
	// isFormationRotation is set in all cases where we initiate movement,
	// since OnMouseUp tests for it.
	if (isFormationRotation || core->GetGame()->selected.empty()) {
		return;
	}

	const Actor* selectedActor = GetMainSelectedActor();

	isFormationRotation = rotating;
	formationBaseAngle = AngleFromPoints(clickPoint, selectedActor->Pos);
	SetCursor(core->Cursors[IE_CURSOR_USE]);
}

void GameControl::TryDefaultTalk() const
{
	Actor* targetActor = GetLastActor();
	if (targetActor) {
		targetActor->PlaySelectionSound(true);
	}
}

/** Mouse Button Down */
bool GameControl::OnMouseDown(const MouseEvent& me, unsigned short Mod)
{
	// the loot key can have Ctrl
	const bool onLoot = me.button == GEM_MB_ACTION && lootCircle.IsActive();
	if (Mod & GEM_MOD_CTRL && !onLoot) { // debug paint mode
		return true;
	}

	Point p = ConvertPointFromScreen(me.Pos());
	gameClickPoint = ConvertPointToMap(me.Pos());
	if (onLoot) return true;

	switch (me.button) {
		case GEM_MB_MENU: //right click.
			if (core->HasFeature(GFFlags::HAS_FLOAT_MENU) && !Mod) {
				core->GetGUIScriptEngine()->RunFunction("GUICommon", "OpenFloatMenuWindow", p, false);
			} else {
				TryDefaultTalk();
			}
			break;
		case GEM_MB_ACTION:
			// PST uses alt + left click for formation rotation
			// is there any harm in this being true in all games?
			if (me.repeats != 2 && EventMgr::ModState(GEM_MOD_ALT)) {
				InitFormation(gameClickPoint, true);
			}

			break;
	}
	return true;
}

// list of allowed area and exit combinations in pst that trigger worldmap travel
static const ResRefMap<std::vector<ResRef>> pstWMapExits {
	{ "ar0100", { "to0300", "to0200", "to0101" } },
	{ "ar0101", { "to0100" } },
	{ "ar0200", { "to0100", "to0301", "to0400" } },
	{ "ar0300", { "to0100", "to0301", "to0400" } },
	{ "ar0301", { "to0200", "to0300" } },
	{ "ar0400", { "to0200", "to0300" } },
	{ "ar0500", { "to0405", "to0600" } },
	{ "ar0600", { "to0500" } }
};

// pst: determine if we need to trigger worldmap travel, since it had it's own system
// eg. it doesn't use the searchmap for this in ar0500 when travelling globally
// has to be a plain travel region and on the whitelist
bool GameControl::ShouldTriggerWorldMap(const Actor* pc) const
{
	if (!core->HasFeature(GFFlags::TEAM_MOVEMENT)) return false;

	bool keyAreaVisited = CheckVariable(pc, "AR0500_Visited", "GLOBAL") == 1;
	if (!keyAreaVisited) return false;

	bool teamMoved = (pc->GetInternalFlag() & IF_USEEXIT) && overMe && overMe->Type == ST_TRAVEL;
	if (!teamMoved) return false;

	teamMoved = false;
	auto wmapExits = pstWMapExits.find(pc->GetCurrentArea()->GetScriptRef());
	if (wmapExits != pstWMapExits.end()) {
		for (const auto& exit : wmapExits->second) {
			if (exit == overMe->GetScriptName()) {
				teamMoved = true;
				break;
			}
		}
	}

	return teamMoved;
}

/** Mouse Button Up */
bool GameControl::OnMouseUp(const MouseEvent& me, unsigned short Mod)
{
	const bool onLoot = me.button == GEM_MB_ACTION && lootCircle.IsActive();
	if (Mod & GEM_MOD_CTRL && !onLoot) {
		DebugPaint(ConvertPointToMap(me.Pos()), me.button == GEM_MB_MENU);
		return true;
	}

	//heh, i found no better place
	core->CloseCurrentContainer();

	if (onLoot) {
		ClearMouseState();
		lootCircle.Click(*this);
		return true;
	}

	Point p = ConvertPointToMap(me.Pos());
	bool isDoubleClick = me.repeats == 2;
	bool tryToRun = isDoubleClick;
	if (core->HasFeature(GFFlags::HAS_FLOAT_MENU)) {
		tryToRun = tryToRun || (Mod & GEM_MOD_SHIFT);
	}

	// right click
	if (me.button == GEM_MB_MENU) {
		ieDword actionLevel = core->GetDictionary().Get("ActionLevel", 0);

		if (targetMode != TargetMode::None || actionLevel) {
			if (!core->HasFeature(GFFlags::HAS_FLOAT_MENU)) {
				SetTargetMode(TargetMode::None);
			}
			// update the action bar
			core->ResetActionBar();
			ClearMouseState();
			return true;
		} else {
			p = gameClickPoint;
		}
	} else if (me.button == GEM_MB_MIDDLE) {
		// do nothing, so middle button panning doesn't trigger a move
		// except reset zoom if there's no panning
		if (me.Pos() == screenMousePos) {
			ResetZoom();
		}
		return true;
	} else {
		// any other button behaves as left click (scrollwhell buttons are mouse wheel events now)
		if (isDoubleClick) {
			PlayerMovedCamera();
			MoveViewportTo(p, true);
		}

		// A selection box can start on a person. Outside a fight, it is a click only if it also ends there.
		const bool isBox = isSelectionRect && !core->IsTurnBased() && FindActorAt(CurrentArea(), p) != GetLastActor();

		// A click without a target mode uses the creature of the cursor. An enemy can move below the pointer.
		const bool isPlainClick = targetMode == TargetMode::None;

		// handle actions
		if (targetMode == TargetMode::None && lastActorID && !isBox) {
			switch (lastCursor & ~IE_CURSOR_GRAY) {
				case IE_CURSOR_TALK:
					SetTargetMode(TargetMode::Talk);
					break;
				case IE_CURSOR_ATTACK:
					SetTargetMode(TargetMode::Attack);
					break;
				case IE_CURSOR_CAST:
					SetTargetMode(TargetMode::Cast);
					break;
				case IE_CURSOR_DEFEND:
					SetTargetMode(TargetMode::Defend);
					break;
				case IE_CURSOR_PICK:
					SetTargetMode(TargetMode::Pick);
					break;
				default:
					break;
			}
		}

		if (targetMode == TargetMode::None && (isSelectionRect || lastActorID)) {
			// Only take over the plain single-actor click. A drag rectangle or a
			// shift-click is orthogonal to turn-based targeting, and replacing the
			// whole branch removed box selection and shift-selection outright.
			if (core->IsTurnBased() && !isSelectionRect && !(Mod & GEM_MOD_SHIFT) && GetLastActor()) {
				ieDword type = GetLastActor()->GetStat(IE_EA);
				if (type >= EA_EVILCUTOFF || type == EA_GOODBUTRED) {
					PerformSelectedAction(GetLastActor()->Pos);
				} else {
					if (GetLastActor()->IsSelected()) {
						PlayerMovedCamera();
						MoveViewportTo(GetLastActor()->Pos, true);
					} else {
						core->GetGame()->SelectActor(NULL, false, SELECT_NORMAL);
						core->GetGame()->SelectActor(GetLastActor(), true, SELECT_NORMAL);
					}
				}
			} else {
				MakeSelection(Mod & GEM_MOD_SHIFT);
			}
			ClearMouseState();
			return true;
		}

		// The point can be on the body, not in the circle: PerformSelectedAction does not find the person
		if (targetMode == TargetMode::Talk && !core->IsTurnBased() && GetLastActor()) {
			PerformActionOn(GetLastActor());
			ClearMouseState();
			return true;
		}

		// The same for an attack. After a click on the weapon, a button that goes up at a different place gives no attack.
		if (targetMode == TargetMode::Attack && !core->IsTurnBased() && GetLastActor() &&
		    (isPlainClick || FindActorAt(CurrentArea(), p) == GetLastActor())) {
			PerformActionOn(GetLastActor());
			ClearMouseState();
			return true;
		}

		// The same for a spell or an item that needs a creature
		if (TargetsOnlyCreature() && !core->IsTurnBased() && GetLastActor() && FindActorAt(CurrentArea(), p) == GetLastActor()) {
			PerformActionOn(GetLastActor());
			ClearMouseState();
			return true;
		}

		if (RefuseStealAt(p)) {
			ClearMouseState();
			return true;
		}

		if (lastCursor == IE_CURSOR_BLOCKED) {
			// don't allow travel if the destination is actually blocked
			return false;
		}

		bool alreadyActed = false;
		if (overMe && (overMe->Type == ST_DOOR || overMe->Type == ST_CONTAINER || (overMe->Type == ST_TRAVEL && targetMode == TargetMode::None))) {
			// move to the object before trying to interact with it
			// except for pst worldmapping purposes, where we need Actor::UsedExit to be called sooner
			// a spell or an item has its own message (see RefuseCastInTurn)
			if (targetMode != TargetMode::Cast && RefuseOrder()) {
				ResetTargetMode();
				ClearMouseState();
				return true;
			}
			Actor* mainActor = GetMainSelectedActor();
			if (mainActor && targetMode == TargetMode::Pick && RefuseThieving(mainActor)) {
				ResetTargetMode();
				ClearMouseState();
				return true;
			}
			if (mainActor && overMe->Type != ST_TRAVEL) {
				CreateMovement(mainActor, p, false, tryToRun); // let one actor handle doors, loot and containers
			} else if (core->HasFeature(GFFlags::TEAM_MOVEMENT) && overMe->Type == ST_TRAVEL) {
				PerformSelectedAction(p);
				alreadyActed = true;
				CommandSelectedMovement(p, overMe->Type != ST_TRAVEL, false, tryToRun);
			} else {
				CommandSelectedMovement(p, overMe->Type != ST_TRAVEL, false, tryToRun);
			}
		}

		// Shift: the exact point, not the creature
		if (targetMode == TargetMode::Cast && Mod & GEM_MOD_SHIFT && targetTypes & GA_POINT && !(lastCursor & IE_CURSOR_GRAY)) {
			Actor* caster = GetMainSelectedActor();
			if (caster) TryToCast(caster, p);
			ClearMouseState();
			return true;
		}

		if (targetMode != TargetMode::None || (overMe && overMe->Type != ST_ACTOR)) {
			if (core->IsTurnBased() && GetLastActor()) {
				PerformSelectedAction(GetLastActor()->Pos);
			} else {
				if (!alreadyActed) PerformSelectedAction(p);
			}
			ClearMouseState();
			return true;
		}

		// Ensure that left-click movement also orients the formation
		// in the direction of movement.
		InitFormation(p, false);
	}

	// handle movement/travel, but not if we just opened the float window
	// or if it doesn't make sense due to the location
	bool saneCursor = lastCursor != IE_CURSOR_BLOCKED && lastCursor != IE_CURSOR_NORMAL && lastCursor != IE_CURSOR_TALK;
	if ((!core->HasFeature(GFFlags::HAS_FLOAT_MENU) || me.button != GEM_MB_MENU) && saneCursor) {
		// pst has different mod keys
		int modKey = GEM_MOD_SHIFT;
		if (core->HasFeature(GFFlags::HAS_FLOAT_MENU)) modKey = GEM_MOD_CTRL;
		CommandSelectedMovement(p, lastCursor != IE_CURSOR_TRAVEL, Mod & modKey, tryToRun);
	}
	ClearMouseState();
	return true;
}

void GameControl::PerformSelectedAction(const Point& p)
{
	const Game* game = core->GetGame();
	const Map* area = game->GetCurrentArea();
	Actor* targetActor = area->GetActor(p, targetTypes & ~GA_NO_HIDDEN);
	if (targetActor && targetActor->GetStat(IE_NOCIRCLE) == 0) {
		PerformActionOn(targetActor);
		return;
	}

	Actor* selectedActor = GetMainSelectedActor();
	if (!selectedActor) {
		return;
	}
	// an order does not change a free attack (TryToCast refuses a spell or an item with a message)
	if (targetMode != TargetMode::Cast && core->tbcManager.MakesFreeAttack(selectedActor)) {
		return;
	}

	//add a check if you don't want some random monster handle doors and such
	if (targetMode == TargetMode::Cast && !(gamedata->GetSpecialSpell(spellName) & SpecialSpell::AreaTarget)) {
		//the player is using an item or spell on the ground
		// An item for a creature can target a door or a container (fx_cast_spell).
		// A spell or an item for a creature does not target the ground: nothing happens and the cast cursor stays.
		if (spellOrItem < 0 && overMe && (overMe->Type == ST_DOOR || overMe->Type == ST_CONTAINER)) {
			targetTypes |= GA_POINT;
		}
		TryToCast(selectedActor, p);
	} else if (!overMe) {
		return;
	} else if (overMe->Type == ST_DOOR) {
		HandleDoor(Scriptable::As<Door>(overMe), selectedActor);
	} else if (overMe->Type == ST_CONTAINER) {
		HandleContainer(Scriptable::As<Container>(overMe), selectedActor);
	} else if (overMe->Type == ST_TRAVEL && targetMode == TargetMode::None) {
		ieDword exitID = overMe->GetGlobalID();
		if (core->HasFeature(GFFlags::TEAM_MOVEMENT)) {
			// pst forces everyone to travel (eg. ar0201 outside_portal)
			int i = game->GetPartySize(false);
			while (i--) {
				game->GetPC(i, false)->UseExit(exitID);
			}
		} else {
			size_t i = game->selected.size();
			while (i--) {
				game->selected[i]->UseExit(exitID);
			}
		}
		if (HandleActiveRegion(Scriptable::As<InfoPoint>(overMe), selectedActor, p)) {
			core->SetEventFlag(EF_RESETTARGET);
		}
	} else if (overMe->Type == ST_TRAVEL || overMe->Type == ST_PROXIMITY || overMe->Type == ST_TRIGGER) {
		if (HandleActiveRegion(Scriptable::As<InfoPoint>(overMe), selectedActor, p)) {
			core->SetEventFlag(EF_RESETTARGET);
		}
	}
}

void GameControl::CommandSelectedMovement(const Point& p, bool formation, bool append, bool tryToRun) const
{
	const Game* game = core->GetGame();

	// construct a sorted party
	std::vector<Actor*> party;
	// first, from the actual party
	int max = game->GetPartySize(false);
	for (int idx = 1; idx <= max; idx++) {
		Actor* act = game->FindPC(idx);
		assert(act);
		if (act->IsSelected()) {
			party.push_back(act);
		}
	}
	// then summons etc.
	for (Actor* selected : game->selected) {
		if (!selected->InParty) {
			party.push_back(selected);
		}
	}

	if (party.empty())
		return;

	if (RefuseOrder()) {
		return;
	}

	// in turn-based mode, a move order is only for the actor with the turn: it goes to the point, not to a place in the formation
	Actor* current = core->GetSelectedTurnBasedActor();
	if (current) {
		party.assign(1, current);
	}

	float_t angle = isFormationRotation ? AngleFromPoints(GameMousePos(), p) : formationBaseAngle;
	bool doWorldMap = ShouldTriggerWorldMap(party[0]);

	std::vector<Point> formationPoints = GetFormationPoints(p, party, angle);
	for (size_t i = 0; i < party.size(); i++) {
		Actor* actor = party[i];
		// in turn-based mode, a character that casts a spell does not move
		if (KeepsSpell(actor)) {
			continue;
		}
		// an order does not change a free attack or the missiles of the round
		if (core->tbcManager.MakesFreeAttack(actor) || core->tbcManager.VolleyRuns(actor)) {
			continue;
		}
		// in turn-based mode, tell the player why a character does not walk (B258, B345, see RefuseWalk)
		const String noWalk = core->IsTurnBased() ? GetNoWalkReason(actor) : String();
		if (!noWalk.empty()) {
			displaymsg->DisplayStringName(noWalk, GUIColors::WHITE, actor);
			continue;
		}
		// don't stop the party if we're just trying to add a waypoint
		if (!append) {
			actor->Stop();
		}

		if (formation && party.size() > 1) {
			CreateMovement(actor, formationPoints[i], append, tryToRun);
		} else {
			CreateMovement(actor, p, append, tryToRun);
		}

		// don't trigger the travel region, so everyone can bunch up there and NIDSpecial2 can take over
		if (doWorldMap) actor->SetInternalFlag(IF_PST_WMAPPING, BitOp::OR);
	}

	// p is a searchmap travel region or a plain travel region in pst (matching several other criteria)
	if (party[0]->GetCurrentArea()->GetCursor(p) == IE_CURSOR_TRAVEL || doWorldMap) {
		party[0]->AddAction("NIDSpecial2()");
	}
}

bool GameControl::OnMouseWheelScroll(const Point& delta)
{
	// The turn order lane uses the wheel itself (see TBCPanelControl::OnMouseWheelScroll).
	const Point anchor = core->config.ZoomToPointer ? ConvertPointFromScreen(EventMgr::MousePos()) : frame.size.Center();
	return ZoomByWheel(delta, anchor) || core->IsTurnBased();
}

bool GameControl::ZoomByWheel(const Point& delta)
{
	return ZoomByWheel(delta, frame.size.Center());
}

bool GameControl::ZoomByWheel(const Point& delta, const Point& anchor)
{
	if (!CanZoom()) return false;

	if (delta.y != 0) {
		ZoomStep((delta.y > 0) != (core->config.ZoomInvert != 0) ? 1 : -1, anchor);
	}
	return true;
}

bool GameControl::ZoomInDialog(const Point& screenPos, const Point& delta)
{
	if (!InDialog() || screenFlags.Test(ScreenFlags::Cutscene) || !CanZoom()) return false;
	// the turn order lane covers the map
	if (!SubviewAt(ConvertPointFromScreen(screenPos))) OnMouseWheelScroll(delta);
	return true;
}

bool GameControl::OnZoomKey(const Event& event)
{
	// with a different window in front, the key keeps its other function
	if (!window || !window->IsVisible() || window->IsDisabled()) return false;
	return ZoomByKey(event);
}

bool GameControl::ZoomByKey(const Event& event)
{
	// with key files, the zoom keys are actions (RunKeyAction)
	if (core->GetKeyActions()) return false;
	const KeyboardKey key = event.keyboard.keycode;
	if (event.mod || !key || (key != zoomInKey && key != zoomOutKey && key != zoomResetKey)) return false;
	// with the option off or in a cutscene, the key keeps its other function
	if (screenFlags.Test(ScreenFlags::Cutscene) || !CanZoom()) return false;
	if (VideoDriver->InTextInput()) return false;

	if (event.type == Event::KeyDown) {
		if (key == zoomResetKey) {
			ResetZoom();
		} else {
			ZoomStep(key == zoomInKey ? 1 : -1, frame.size.Center());
		}
	}
	return true;
}

bool GameControl::CanZoom() const
{
	const auto& vars = core->GetDictionary();
	// the scripts of the enhanced editions set "Zoom Lock"
	return vars.Get("Smooth Zooming", 1) && vars.Get("Zoom Lock", 0) != 1 && VideoDriver->CanPlaceBuffers();
}

// The GUI can have more pixels than the map: then the map always has its own buffer.
bool GameControl::HasWorldBuffer() const
{
	return zoomView.Zoom() != 1.0 || VideoDriver->GuiDensity() > 1;
}

double GameControl::FarthestZoom(const Map* area) const
{
	return zoomView.Farthest(area->GetSize(), zoomView.Base() * core->config.ZoomMin / 100.0, static_cast<ZoomView::MapLimit>(core->config.ZoomMapLimit));
}

double GameControl::NearestZoom() const
{
	return zoomView.Base() * core->config.ZoomMax / 100.0;
}

void GameControl::ZoomStep(int direction, const Point& anchor)
{
	const Map* area = CurrentArea();
	if (!area) return;
	const double farthest = FarthestZoom(area);
	const double nearest = NearestZoom();
	// a small map can show the area larger than the player selected before
	// after a zoom of the camera, the step starts at what the player sees
	const double from = Clamp(cameraZoomed ? zoomView.Zoom() : zoomWish, farthest, nearest);
	PlayerMovedCamera();
	const double base = zoomView.Base();
	const double next = base * ZoomView::NextLevel(from / base, direction, core->config.ZoomStep / 100.0, farthest / base, nearest / base);
	if (next == from) return;
	cameraZoomed = false;
	zoomWish = next;
	zoomView.ZoomTo(next, anchor);
}

void GameControl::ResetZoom()
{
	if (!CanZoom()) return;
	PlayerMovedCamera();
	cameraZoomed = false;
	zoomWish = zoomView.Base();
	zoomView.ZoomTo(zoomWish, frame.size.Center());
}

void GameControl::ApplyZoom(const Map* area)
{
	zoomArea = area->GetScriptRef();
	const double zoom = CanZoom() ? Clamp(zoomWish, FarthestZoom(area), NearestZoom()) : zoomView.Base();
	if (zoom == zoomView.Zoom() && !zoomView.IsAnimating()) return;
	zoomView.SetZoom(zoom);
	zoomView.ClampOrigin(area->GetSize(), MessageWindowHeight(), core->IsTurnBased());
	CameraChanged();
	core->timer.ViewportResized();
}

void GameControl::UpdateZoom()
{
	const tick_t now = GetMilliseconds();
	const auto elapsed = static_cast<uint32_t>(std::min<tick_t>(now - zoomTime, 100));
	zoomTime = now;

	const Map* area = CurrentArea();
	if (!area) return;
	if (!CanZoom()) {
		// the option is off: the zoom is always 100%
		zoomWish = zoomView.Base();
		ApplyZoom(area);
		return;
	}
	if (zoomArea != area->GetScriptRef()) {
		ApplyZoom(area);
		return;
	}
	if (!zoomView.IsAnimating()) return;

	Perf::Add("zoom.frame");
	zoomView.Step(elapsed, core->config.ZoomTime);
	zoomView.ClampOrigin(area->GetSize(), MessageWindowHeight(), core->IsTurnBased());
	CameraChanged();
	core->timer.ViewportResized();
}

// The map goes to a buffer of its own size. The display shows this buffer larger or smaller.
// The texts, the turn order lane and the other parts of the screen go to a buffer in front of it.
void GameControl::DrawZoomedMap(Map* area, uint32_t debugFlags, const Region& clip)
{
	const Size size = worldBuffer ? worldBuffer->Size() : Size();
	if (size.w < viewport.w || size.h < viewport.h) {
		// some room, so that a zoom does not make a buffer in each frame
		const Region rect(0, 0, std::max(size.w, viewport.w + 256), std::max(size.h, viewport.h + 256));
		worldBuffer = VideoDriver->CreateBuffer(rect, Video::BufferFormat::DISPLAY);
	}

	const Region mapClip(Point(), viewport.size);
	VideoDriver->PushDrawingBuffer(worldBuffer);
	worldBuffer->Clear();
	VideoDriver->SetScreenClip(&mapClip, false);
	area->DrawMap(viewport, core->GetFogRenderer(), debugFlags);
	VideoDriver->PopDrawingBuffer();
	VideoDriver->SetScreenClip(&clip);

	const auto& origin = zoomView.Origin();
	const double zoom = zoomView.Zoom();
	VideoBuffer::Placement placement;
	placement.source = mapClip;
	placement.x = static_cast<float>((viewport.x - origin.x) * zoom);
	placement.y = static_cast<float>((viewport.y - origin.y) * zoom);
	placement.scale = static_cast<float>(zoom);
	placement.filter = zoomFilter;
	worldBuffer->SetPlacement(placement);
	window->LayerOver(worldBuffer, true);
}

bool GameControl::OnControllerButtonDown(const ControllerEvent& ce)
{
	switch (ce.button) {
		case CONTROLLER_BUTTON_Y:
			return !core->GetGUIScriptEngine()->RunFunction("GUIINV", "ToggleInventoryWindow", false).IsNull();
		case CONTROLLER_BUTTON_X:
			return !core->GetGUIScriptEngine()->RunFunction("GUIMA", "ToggleMapWindow", false).IsNull();
		case CONTROLLER_BUTTON_BACK:
			core->SetEventFlag(EF_ACTION | EF_RESETTARGET);
			return true;
		default:
			return View::OnControllerButtonDown(ce);
	}
}

void GameControl::ApplyKeyScrolling()
{
	// Use the scrollKeysActive flags to set the vector values.
	// This vector is then used in WillDraw to perform scrolling.
	vpVector.reset();
	// the slider of the options sets 0 at its left end: keep a minimum speed, so that the keys scroll
	int keyScrollSpd = std::max<int>(core->GetDictionary().Get("Keyboard Scroll Speed", 64), 5);

	if (scrollKeysActive & SK_LEFT) {
		vpVector.x = -1 * keyScrollSpd;
	} else if (scrollKeysActive & SK_RIGHT) {
		vpVector.x = keyScrollSpd;
	}
	if (scrollKeysActive & SK_UP) {
		vpVector.y = -1 * keyScrollSpd;
	} else if (scrollKeysActive & SK_DOWN) {
		vpVector.y = keyScrollSpd;
	}
}

void GameControl::Scroll(const Point& amt)
{
	PlayerMovedCamera();
	MoveViewportBy(amt);
}

// only party members and familiars can start conversations from the GUI
static Actor* GetTalkInitiator()
{
	const Game* game = core->GetGame();
	Actor* source;
	if (core->HasFeature(GFFlags::PROTAGONIST_TALKS)) {
		source = game->GetPC(0, false); // protagonist
	} else {
		source = core->GetFirstSelectedPC(false);
		if (!source) {
			// check also for familiars
			for (auto& npc : game->selected) {
				if (npc->GetBase(IE_EA) == EA_FAMILIAR) {
					source = npc;
					break;
				}
			}
		}
	}
	return source;
}

void GameControl::PerformActionOn(Actor* actor)
{
	const Game* game = core->GetGame();

	//determining the type of the clicked actor
	ieDword type = actor->GetStat(IE_EA);
	if (type >= EA_EVILCUTOFF || type == EA_GOODBUTRED) {
		type = ACT_ATTACK; //hostile
	} else if (type > EA_CHARMED) {
		type = ACT_TALK; //neutral
	} else {
		type = ACT_NONE; //party
	}

	if (targetMode == TargetMode::Attack) {
		type = ACT_ATTACK;
	} else if (targetMode == TargetMode::Talk) {
		type = ACT_TALK;
	} else if (targetMode == TargetMode::Cast) {
		type = ACT_CAST;
	} else if (targetMode == TargetMode::Defend) {
		type = ACT_DEFEND;
	} else if (targetMode == TargetMode::Pick) {
		type = ACT_THIEVING;
	}

	if (type != ACT_NONE && !actor->ValidTarget(targetTypes)) {
		// the portrait of a party member
		RefuseStealFrom(actor);
		return;
	}

	//we shouldn't zero this for two reasons in case of spell or item
	//1. there could be multiple targets
	//2. the target mode is important
	if (targetMode != TargetMode::Cast || !spellCount) {
		ResetTargetMode();
	}

	// an order does not change a free attack (TryToCast refuses a spell or an item with a message)
	if (type != ACT_NONE && type != ACT_CAST && core->tbcManager.MakesFreeAttack(core->GetSelectedTurnBasedActor())) {
		return;
	}

	Actor* source = nullptr;
	switch (type) {
		case ACT_NONE: //none
			if (!actor->ValidTarget(GA_SELECT)) {
				return;
			}

			if (actor->InParty)
				SelectActor(actor->InParty);
			else if (actor->GetStat(IE_EA) <= EA_CHARMED) {
				/*let's select charmed/summoned creatures
				EA_CHARMED is the maximum value known atm*/
				core->GetGame()->SelectActor(actor, true, SELECT_REPLACE);
			}
			break;
		case ACT_TALK:
			if (!actor->ValidTarget(GA_TALK)) {
				return;
			}

			if (RefuseOrder()) {
				break;
			}
			// talk (first selected talks)
			if (!game->selected.empty()) {
				source = GetTalkInitiator();
				if (source) {
					TryToTalk(source, actor);
				}
			}
			break;
		case ACT_ATTACK:
			if (RefuseOrder()) {
				break;
			}
			//all of them attacks the red circled actor
			for (Actor* selectee : game->selected) {
				if (KeepsSpell(selectee)) continue;
				TryToAttack(selectee, actor);
			}
			break;
		case ACT_CAST: //cast on target or use item on target
			if (game->selected.size() == 1) {
				source = core->GetFirstSelectedActor();
			} else {
				source = game->GetSelectedPCSingle(true);
			}
			if (source) {
				TryToCast(source, actor);
			}
			break;
		case ACT_DEFEND:
			if (RefuseOrder()) {
				break;
			}
			for (Actor* selectee : game->selected) {
				if (KeepsSpell(selectee)) continue;
				TryToDefend(selectee, actor);
			}
			break;
		case ACT_THIEVING:
			if (RefuseOrder()) {
				break;
			}
			if (game->selected.size() == 1) {
				source = core->GetFirstSelectedActor();
			} else {
				source = game->GetSelectedPCSingle(true);
			}
			if (source && !RefuseThieving(source)) {
				TryToPick(source, actor);
			}
			break;
	}
}

//sets target mode, and resets the cursor
void GameControl::SetTargetMode(TargetMode mode)
{
	// the mode decides if the body of a person is a target (see FindActorAt)
	// a different spell can have different targets
	if (mode != targetMode || mode == TargetMode::Cast) cameraMoved = true;
	targetMode = mode;
	if (mode != TargetMode::Cast) areaPreview.Stop();
	Window* win = GemRB::GetWindow(0, "PORTWIN");
	if (win) {
		win->SetCursor(GetTargetActionCursor(mode));
	}
}

void GameControl::ResetTargetMode()
{
	targetTypes = GA_NO_DEAD | GA_NO_HIDDEN | GA_NO_UNSCHEDULED;
	SetTargetMode(TargetMode::None);
}

void GameControl::UpdateTargetMode()
{
	SetTargetMode(targetMode);
}

Region GameControl::SelectionRect() const
{
	Point pos = GameMousePos();
	if (isSelectionRect) {
		return Region::RegionFromPoints(pos, gameClickPoint);
	}
	return Region(pos.x, pos.y, 1, 1);
}

void GameControl::MakeSelection(bool extend)
{
	Game* game = core->GetGame();

	if (!extend && !highlighted.empty()) {
		game->SelectActor(nullptr, false, SELECT_NORMAL);
	}

	for (Actor* act : highlighted) {
		act->SetOver(false);
		game->SelectActor(act, true, SELECT_NORMAL);
	}
}

void GameControl::SetCutSceneMode(bool active)
{
	WindowManager* wm = core->GetWindowManager();
	if (active) {
		screenFlags.Set(ScreenFlags::Cutscene);
		vpVector.reset();
		wm->SetCursorFeedback(WindowManager::MOUSE_NONE);
	} else {
		screenFlags.Clear(ScreenFlags::Cutscene);
		wm->SetCursorFeedback(WindowManager::CursorFeedback(core->config.MouseFeedback));
	}
	SetFlags(IgnoreEvents, (active || InDialog()) ? BitOp::OR : BitOp::NAND);
}

//Create an overhead text over a scriptable target
//Multiple texts are possible, as this code copies the text to a new object
void GameControl::DisplayString(Scriptable* target) const
{
	if (!target || target->overHead.Empty() || target->overHead.IsDisplaying()) {
		return;
	}

	// add as a "subtitle" to the main message window
	auto lookup = core->GetDictionary().Get("Duplicate Floating Text", 0);
	if (lookup) {
		displaymsg->DisplayString(target->overHead.GetText());
	}
	target->overHead.Display(true, 0);
}

/** changes displayed map to the currently selected PC */
void GameControl::ChangeMap(const Actor* pc, bool forced)
{
	//swap in the area of the actor
	Game* game = core->GetGame();
	if (forced || (pc && pc->AreaName != game->CurrentArea)) {
		// disable so that drawing and events dispatched doesn't happen while there is not an area
		// we are single threaded, but game loading runs its own event loop which will cause events/drawing to come in
		SetDisabled(true);
		ClearMouseState();

		dialoghandler->EndDialog();
		overMe = nullptr;
		/*this is loadmap, because we need the index, not the pointer*/
		if (pc) {
			game->GetMap(pc->AreaName, true);
		} else {
			ResRef oldMaster = game->LastMasterArea; // only update it for party travel
			game->GetMap(game->CurrentArea, true);
			game->LastMasterArea = oldMaster;
		}

		if (!core->InCutSceneMode()) {
			// don't interfere with any scripted moves of the viewport
			// checking core->timer->ViewportIsMoving() is not enough
			screenFlags.Set(ScreenFlags::CenterOnActor);
		}

		SetDisabled(false);

		const Map* area = game->GetCurrentArea();
		if (area) ApplyZoom(area);

		if (window) {
			window->Focus();
		}
	}
	//center on first selected actor
	if (pc && screenFlags.Test(ScreenFlags::CenterOnActor)) {
		MoveViewportTo(pc->Pos, true);
		screenFlags.Clear(ScreenFlags::CenterOnActor);
	}
}

void GameControl::FlagsChanged(unsigned int oldflags)
{
	if (Flags() & IgnoreEvents) {
		ClearMouseState();
		vpVector.reset();
		scrollKeysDown = scrollKeysActive = 0;
	} else if ((oldflags & IgnoreEvents) && window) {
		// A click on the map in a dialog or a cutscene gives the focus to the window, because the
		// map ignores the click. Then the keys do not come to the map. Get the focus back.
		const View* focus = window->FocusedView();
		if (!focus || focus == window) {
			window->SetFocused(this);
		}
	}
}

bool GameControl::SetScreenFlags(ScreenFlags value, BitOp mode)
{
	auto bits = screenFlags.to_ulong();
	bool toggled = SetBits(bits, (unsigned long) (1 << UnderType(value)), mode);
	screenFlags = EnumBitset<ScreenFlags>(bits);
	return toggled;
}

void GameControl::SetDialogueFlags(unsigned int value, BitOp mode)
{
	SetBits(DialogueFlags, value, mode);
	SetFlags(IgnoreEvents, (DialogueFlags & DF_IN_DIALOG || screenFlags.Test(ScreenFlags::Cutscene)) ? BitOp::OR : BitOp::NAND);
}

Map* GameControl::CurrentArea() const
{
	const Game* game = core->GetGame();
	if (game) {
		return game->GetCurrentArea();
	}
	return nullptr;
}

Actor* GameControl::GetLastActor() const
{
	Actor* actor = nullptr;
	const Map* area = CurrentArea();
	if (area) {
		actor = area->GetActorByGlobalID(lastActorID);
	}
	return actor;
}

void GameControl::SetLastActor(Actor* lastActor)
{
	if (lastActorID) {
		const Map* area = CurrentArea();
		if (!area) {
			return;
		}

		Actor* current = area->GetActorByGlobalID(lastActorID);
		if (current)
			current->SetOver(false);
		lastActorID = 0;
	}

	if (lastActor) {
		lastActorID = lastActor->GetGlobalID();
		lastActor->SetOver(true);
	}
}

bool GameControl::IsOverLastActor(const Point& pos) const
{
	const Actor* lastActor = lastActorID != 0 ? GetLastActor() : nullptr;
	return lastActor && lastActor->IsOver(zoomView.ScreenToMap(pos), lastActor->Pos);
}

Scriptable* GameControl::GetHoverObject() const
{
	Scriptable* const lastActor = lastActorID != 0 ? GetLastActor() : nullptr;
	return lastActor != nullptr ? lastActor : overMe;
}

//Set up an item use which needs targeting
//Slot is an inventory slot
//header is the used item extended header
//u is the user
//target type is a bunch of GetActor flags that alter valid targets
//cnt is the number of different targets (usually 1)
void GameControl::SetupItemUse(int slot, size_t header, int targettype, int cnt)
{
	spellName.Reset();
	spellOrItem = -1;
	spellSlot = slot;
	spellIndex = static_cast<int>(header);
	//item use also uses the casting icon, this might be changed in some custom game?
	SetTargetMode(TargetMode::Cast);
	targetTypes = targettype;
	spellCount = cnt;
	StartAreaPreview();
}

// the area of the item or the spell that now needs a target
void GameControl::StartAreaPreview()
{
	areaPreview.Stop();
	const Game* game = core->GetGame();
	Actor* caster = game->selected.size() == 1 ? core->GetFirstSelectedActor() : game->GetSelectedPCSingle(true);
	if (!caster) return;
	if (spellOrItem >= 0) {
		areaPreview.StartSpell(spellName, caster);
		return;
	}
	ResRef item;
	if (ResolveItemName(item, caster, spellSlot)) areaPreview.StartItem(item, spellIndex, caster);
}

//Set up spell casting which needs targeting
//type is the spell's type
//level is the caster level
//idx is the spell's number
//u is the caster
//target type is a bunch of GetActor flags that alter valid targets
//cnt is the number of different targets (usually 1)
void GameControl::SetupCasting(const ResRef& spellname, int type, int level, int idx, int targettype, int cnt, const ResRef& payingSpell)
{
	spellName = spellname;
	listSpell = payingSpell;
	spellOrItem = type;
	spellSlot = level;
	spellIndex = idx;
	SetTargetMode(TargetMode::Cast);
	targetTypes = targettype;
	spellCount = cnt;
	StartAreaPreview();
}

void GameControl::SetDisplayText(const String& text, unsigned int time)
{
	DisplayTextTime = time;
	DisplayText = text;
}

void GameControl::SetDisplayText(HCStrings text, unsigned int time)
{
	SetDisplayText(core->GetString(text, STRING_FLAGS::NONE), time);
}

void GameControl::ToggleAlwaysRun()
{
	AlwaysRun = !AlwaysRun;
	core->GetDictionary().Set("Always Run", AlwaysRun);
}

int GameControl::GetOverheadOffset() const
{
	const Actor* actor = GetLastActor();
	if (actor) {
		return actor->overHead.GetHeightOffset();
	}
	return 0;
}

void GameControl::SetScalePercent(unsigned int percent)
{
	zoomWish = zoomView.Base() * 100.0 / Clamp(percent, 25u, 400u);
	const Map* area = CurrentArea();
	if (area) ApplyZoom(area);
}

unsigned int GameControl::GetScalePercent() const
{
	return static_cast<unsigned int>(std::lround(100.0 * zoomView.Base() / zoomView.Target()));
}

}
