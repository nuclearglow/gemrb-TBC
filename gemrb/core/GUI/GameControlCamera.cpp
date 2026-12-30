/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

// The camera of a turn-based fight, with the option "Camera Follows Turn". It shows what the actor on
// turn does, and it zooms out when this is necessary. The player always comes first.

#include "ie_stats.h"

#include "Game.h"
#include "GameControl.h"
#include "GlobalTimer.h"
#include "Interface.h"
#include "Map.h"
#include "TBCPanelControl.h"

#include "GUI/GUIScriptInterface.h"
#include "Scriptable/Actor.h"
#include "Tactics/Planner.h"

#include <algorithm>
#include <cmath>

namespace GemRB {

// The camera waits this long after the last move of the player
static constexpr tick_t PLAYER_IDLE = 1000;
// Space around the things to show, in pixels of the screen
static constexpr int SPACE = 48;

// The button at the turn order goes back to this value. The settings file keeps it for the next start.
static GameControl::TurnCamera LastTurnCamera()
{
	const auto value = core->GetDictionary().Get("TB Last Camera", 1);
	return value == 2 ? GameControl::TurnCamera::Enemies : GameControl::TurnCamera::All;
}

GameControl::TurnCamera GameControl::TurnCameraMode()
{
	const auto value = core->GetDictionary().Get("Camera Follows Turn", 1);
	if (!value) return TurnCamera::Off;
	const TurnCamera mode = value == 2 ? TurnCamera::Enemies : TurnCamera::All;
	if (mode != LastTurnCamera()) core->GetDictionary().Set("TB Last Camera", static_cast<int>(mode));
	return mode;
}

// The option "Camera speed": the time of a glide in percent
static int GlidePercent()
{
	switch (core->GetDictionary().Get("TB Camera Speed", 1)) {
		case 0:
			return 200;
		case 2:
			return 50;
		case 3:
			return 0;
		default:
			return 100;
	}
}

Region GameControl::UncoveredScreen() const
{
	int left = 0;
	int top = 0;
	int right = frame.w;
	int bottom = frame.h;
	for (const ScriptingGroup_t alias : { ScriptingGroup_t("OPTWIN"), ScriptingGroup_t("PORTWIN"), ScriptingGroup_t("MSGWIN"), ScriptingGroup_t("ACTWIN") }) {
		const Window* win = GemRB::GetWindow(0, alias);
		if (!win || !win->IsVisible()) continue;
		const Region& r = win->Frame();
		if (r.h > r.w) {
			if (r.x + r.w / 2 < frame.w / 2) {
				left = std::max(left, r.x + r.w);
			} else {
				right = std::min(right, r.x);
			}
		} else if (r.y + r.h / 2 > frame.h / 2) {
			bottom = std::min(bottom, r.y);
		}
	}
	// the turn order lane, with the slot on turn that hangs below it
	const TBCLaneLayout lane = TBCPanelControl::CurrentLayout();
	if (lane.skin) top = lane.bar.y + lane.bar.h + 20;
	return Region(left, top, std::max(1, right - left), std::max(1, bottom - top));
}

double GameControl::PlayerZoom(const Map* area) const
{
	return CanZoom() ? Clamp(zoomWish, FarthestZoom(area), NearestZoom()) : zoomView.Base();
}

void GameControl::NewCameraTurn(const Actor* actor)
{
	turnBox = Region();
	enemyTurn = actor->GetStat(IE_EA) >= EA_EVILCUTOFF;
	// the turn of an enemy starts: the camera follows again
	if (enemyTurn) playerCameraTime = 0;
	const Map* area = actor->GetCurrentArea();
	if (!CameraFollows() || !area || area != CurrentArea()) return;
	// the planner tells what to show when it has its plan
	if (Tactics::Handles(actor)) return;

	const Region view = Viewport();
	Point center = view.origin + view.size.Center();
	const bool shows = enemyTurn || TurnCameraMode() == TurnCamera::All;
	if (shows && area->IsVisible(actor->Pos) && !TurnBasedCombatManager::IsHidden(actor)) {
		center = actor->Pos;
	} else if (!cameraZoomed) {
		return;
	}
	GlideCamera(center, PlayerZoom(area));
}

void GameControl::FrameTurn(const Region& box)
{
	turnBox = box;
	ApplyTurnFrame();
}

void GameControl::GlideCamera(const Point& center, double zoom)
{
	const Map* area = CurrentArea();
	if (!area) return;
	const Region view = Viewport();
	const Point from = view.origin + view.size.Center();
	const tick_t distance = static_cast<tick_t>(Distance(from, center) * Zoom()); // on the screen
	const bool zooms = std::fabs(zoom - Zoom()) > 0.001;
	tick_t length = distance > 16 ? std::min<tick_t>(450, 180 + distance / 5) : 0;
	if (zooms) length = std::max<tick_t>(length, 350);
	cameraZoomed = std::fabs(zoom - PlayerZoom(area)) > 0.001;
	core->timer.GlideViewport(center, length * GlidePercent() / 100, zooms ? zoom : 0.0);
}

// True if the player moved the camera a moment ago
bool GameControl::CameraWaits() const
{
	return playerCameraTime && GetMilliseconds() - playerCameraTime < PLAYER_IDLE;
}

void GameControl::ApplyTurnFrame()
{
	const Map* area = CurrentArea();
	if (!CameraFollows() || !area) return;
	if (CameraWaits()) {
		framePending = true;
		return;
	}
	framePending = false;

	const double wish = PlayerZoom(area);
	const Region view = Viewport();
	const Point current = view.origin + view.size.Center();
	if (turnBox.w <= 0 || turnBox.h <= 0) {
		// nothing that the party can see: only the zoom of the player comes back
		if (cameraZoomed) GlideCamera(current, wish);
		return;
	}

	const Region free = UncoveredScreen();
	double zoom = wish;
	if (CanZoom()) {
		const double fit = std::min(double(free.w - 2 * SPACE) / turnBox.w, double(free.h - 2 * SPACE) / turnBox.h);
		if (fit < zoom) zoom = std::max(fit, FarthestZoom(area));
	}

	// all things show already: the camera stays
	if (std::fabs(zoom - Zoom()) < 0.001) {
		const Point first = ConvertPointFromMap(turnBox.origin);
		const Point last = ConvertPointFromMap(Point(turnBox.x + turnBox.w, turnBox.y + turnBox.h));
		if (first.x >= free.x && first.y >= free.y && last.x <= free.x + free.w && last.y <= free.y + free.h) return;
	}

	// the middle of the box goes to the middle of the uncovered screen
	const Point shift(free.x + free.w / 2 - frame.w / 2, free.y + free.h / 2 - frame.h / 2);
	Point center(turnBox.x + turnBox.w / 2, turnBox.y + turnBox.h / 2);
	center.x -= static_cast<int>(shift.x / zoom);
	center.y -= static_cast<int>(shift.y / zoom);
	GlideCamera(center, zoom);
}

void GameControl::GlideZoom(double zoom)
{
	const Map* area = CurrentArea();
	if (!area) return;
	zoomView.SetZoom(zoom);
	zoomView.ClampOrigin(area->GetSize(), MessageWindowHeight(), core->IsTurnBased());
	CameraChanged();
	core->timer.ViewportResized();
}

void GameControl::PlayerMovedCamera()
{
	if (!core->IsTurnBased()) return;
	playerCameraTime = GetMilliseconds();
	core->timer.StopGlide();
	if (enemyTurn) framePending = true;
}

void GameControl::UpdateTurnCamera()
{
	if (!core->IsTurnBased() || !enemyTurn || !CameraFollows() || CameraWaits()) return;
	if (framePending) {
		ApplyTurnFrame();
		return;
	}
	// the enemy walks out of the screen, for example on a long way around a wall
	const Actor* actor = core->tbcManager.currentTurnBasedActor;
	const Map* area = CurrentArea();
	if (!actor || !area || actor->GetCurrentArea() != area || !actor->InMove() || core->timer.ViewportIsMoving()) return;
	if (!area->IsVisible(actor->Pos) || TurnBasedCombatManager::IsHidden(actor)) return;
	if (UncoveredScreen().PointInside(ConvertPointFromMap(actor->Pos))) return;
	const Region body(actor->Pos.x - 160, actor->Pos.y - 160, 320, 240);
	if (turnBox.w > 0) {
		const int right = std::max(turnBox.x + turnBox.w, body.x + body.w);
		const int bottom = std::max(turnBox.y + turnBox.h, body.y + body.h);
		turnBox.x = std::min(turnBox.x, body.x);
		turnBox.y = std::min(turnBox.y, body.y);
		turnBox.w = right - turnBox.x;
		turnBox.h = bottom - turnBox.y;
	} else {
		turnBox = body;
	}
	ApplyTurnFrame();
}

void GameControl::ReleaseTurnCamera()
{
	framePending = false;
	enemyTurn = false;
	turnBox = Region();
	const Map* area = CurrentArea();
	if (!cameraZoomed || !area) return;
	cameraZoomed = false;
	core->timer.StopGlide();
	zoomView.ZoomTo(PlayerZoom(area), frame.size.Center());
}

void GameControl::ToggleCameraFollows()
{
	const bool follows = !CameraFollows();
	core->GetDictionary().Set("Camera Follows Turn", static_cast<int>(follows ? LastTurnCamera() : TurnCamera::Off));
	core->SaveConfig();
	if (!follows) {
		ReleaseTurnCamera();
		core->timer.StopGlide();
		return;
	}
	playerCameraTime = 0;
	const Actor* actor = core->tbcManager.currentTurnBasedActor;
	const Map* area = CurrentArea();
	if (actor && area && actor->GetCurrentArea() == area && area->IsVisible(actor->Pos) && !TurnBasedCombatManager::IsHidden(actor)) {
		enemyTurn = actor->GetStat(IE_EA) >= EA_EVILCUTOFF;
		if (enemyTurn || LastTurnCamera() == TurnCamera::All) GlideCamera(actor->Pos, PlayerZoom(area));
	}
}

}
