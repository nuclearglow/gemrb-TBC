// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GlobalTimer.h"

#include "Game.h"
#include "Interface.h"
#include "Map.h"
#include "RNG.h"

#include "GUI/GameControl.h"
#include "GUI/WindowManager.h"

namespace GemRB {

void GlobalTimer::Freeze()
{
	tick_t thisTime = GetMilliseconds();

	if (UpdateViewport(thisTime) == false) {
		return;
	}

	startTime = thisTime;
	Game* game = core->GetGame();
	if (!game) {
		return;
	}
	game->RealTime++;
}

bool GlobalTimer::IsFading() const
{
	return fadeToCounter || fadeFromCounter != fadeFromMax; // add fadeOutFallback if needed, doesn't seem outright right
}

bool GlobalTimer::ViewportIsMoving() const
{
	return glideLength || shakeCounter || (!goal.IsInvalid() && goal != currentVP.origin);
}

void GlobalTimer::GlideViewport(const Point& target, tick_t length, double zoom)
{
	GameControl* gc = core->GetGameControl();
	goal.Invalidate();
	glideLength = length;
	glideZoomFrom = gc->Zoom();
	glideZoomTo = zoom;
	if (!length) {
		if (zoom) gc->GlideZoom(zoom);
		gc->MoveViewportTo(target, true);
		currentVP = gc->Viewport();
		return;
	}
	const Region view = gc->Viewport();
	// The move goes from center to center, thus a change of the zoom does not change the path
	glideFrom = view.origin + view.size.Center();
	glideTo = target;
	glideStart = GetMilliseconds();
}

// GameControl calls this in each frame: a step in each tick is not smooth
void GlobalTimer::DoGlide()
{
	GameControl* gc = core->GetGameControl();
	if (!glideLength || !gc) return;
	const float t = std::min(1.0f, float(GetMilliseconds() - glideStart) / glideLength);
	const float part = t * t * (3 - 2 * t); // slow at the start and at the end
	// the same factor in each step, thus the zoom looks smooth
	if (glideZoomTo) gc->GlideZoom(t >= 1.0f ? glideZoomTo : glideZoomFrom * std::pow(glideZoomTo / glideZoomFrom, part));
	// The end is the nearest place to the target that shows the map at this zoom
	const Point half = gc->Viewport().size.Center();
	const Point end = gc->CorrectOrigin(glideTo - half) + half;
	const Point p(glideFrom.x + std::lround((end.x - glideFrom.x) * part), glideFrom.y + std::lround((end.y - glideFrom.y) * part));
	gc->MoveViewportTo(p, true);
	currentVP = gc->Viewport();
	if (t >= 1.0f) glideLength = 0;
}

void GlobalTimer::SetMoveViewPort(Point p, int spd, bool center)
{
	GameControl* gc = core->GetGameControl();
	currentVP = gc->Viewport();
	glideLength = 0;

	if (center) {
		p.x -= currentVP.w / 2;
		p.y -= currentVP.h / 2;
	}
	if (goal == p) return;
	goal = p;
	goalCenter = goal + currentVP.size.Center();

	speed = spd;
	if (speed == 0) {
		// do this instantly, even if paused
		gc->MoveViewportTo(goal, false);
		if (center) gc->KeepZoomCenter({ double(goalCenter.x), double(goalCenter.y) });
		currentVP = gc->Viewport();
	}
}

void GlobalTimer::ViewportResized()
{
	currentVP = core->GetGameControl()->Viewport();
	if (!goal.IsInvalid()) goal = goalCenter - currentVP.size.Center();
}

void GlobalTimer::DoStep(int count)
{
	if (!ViewportIsMoving()) {
		goal.Invalidate();
		return;
	}

	GameControl* gc = core->GetGameControl();

	Point p = currentVP.origin;
	// Many goals are near the edge of the map, and a map that is narrower than the screen is always at
	// its edge. A move that stops at the first edge does not come near the goal: go to the nearest correct place.
	const bool moves = !goal.IsInvalid();
	const Point end = moves ? gc->CorrectOrigin(goal) : goal;
	// after a dialogue the view can be past the edge: come back without a jump
	const bool outside = moves && gc->CorrectOrigin(p) != p;
	if (p != end && moves) {
		int d = Distance(end, p);
		int magnitude = count * speed;

		if (d <= magnitude) {
			p = end;
		} else {
			float r = magnitude / float(d);
			p.x = (1 - r) * p.x + r * end.x;
			p.y = (1 - r) * p.y + r * end.y;
		}
	}

	const bool arrived = p == end && moves;
	bool correct = true;
	if (outside) {
		gc->MoveViewportUnlockedTo(p, false);
	} else {
		correct = gc->MoveViewportTo(p, false);
	}
	if (arrived) gc->KeepZoomCenter({ double(goalCenter.x), double(goalCenter.y) });
	if (!shakeCounter) {
		if (arrived) goal.Invalidate();
	} else if (!correct) {
		// we have moved as close to the goal as possible
		// something must have set a goal beyond the map
		// update the goal just in case we are in a shake
		goal = gc->Viewport().origin;
		goalCenter = goal + gc->Viewport().size.Center();
	}

	// do a possible shake in addition to the standard pan
	// this is separate because it is unbounded by the map boundaries
	// and we assume it is possible to get a shake and pan simultaneously
	if (shakeCounter > 0) {
		shakeCounter = std::max(0, shakeCounter - count);
		if (shakeCounter) {
			Point shakeP = gc->Viewport().origin;
			shakeP += RandomPoint(-shakeVec.x, shakeVec.x, -shakeVec.y, shakeVec.y);
			gc->MoveViewportUnlockedTo(shakeP, false);
		}
	}

	currentVP = gc->Viewport();
}

bool GlobalTimer::UpdateViewport(tick_t thisTime)
{
	tick_t advance = thisTime - startTime;
	tick_t interval = 1000 / core->Time.ticksPerSec; // length of a tick in ms
	if (advance < interval) {
		return false;
	}

	ieDword count = ieDword(advance / interval);
	DoStep(count);
	DoFadeStep(count);
	return true;
}

bool GlobalTimer::Update()
{
	Map* map;
	Game* game;
	const GameControl* gc;
	tick_t thisTime = GetMilliseconds();
	bool extraUpdate = false;
	bool fastWalk = false;

	if (!startTime) {
		goto end;
	}

	gc = core->GetGameControl();
	if (!gc) {
		goto end;
	}

	// init fallback duration here, since it's not known in the ctor
	if (lastFadeDuration == 0) {
		lastFadeDuration = core->Time.fade_default;
	}

	DoGlide();

	// An enemy walks faster (the option "Movement speed"): Interface::Main does more game updates.
	// The viewport, the fades and the animation clock keep their speed.
	fastWalk = core->tbcManager.EnemyWalkSpeed() > 1.0f;
	if (UpdateViewport(thisTime) == false) {
		// In the environment phase, Interface::Main does more game updates in one frame.
		// These updates do not move the viewport and do not change startTime.
		const bool environment = core->IsTurnBased() && core->tbcManager.InEnvironmentPhase();
		if (!environment && (!fastWalk || IsFading() || shakeCounter)) {
			return false;
		}
		extraUpdate = true;
	}

	game = core->GetGame();
	if (!game) {
		goto end;
	}
	map = game->GetCurrentArea();
	if (!map) {
		goto end;
	}

	// don't update scripts if we're fading in or out or shaking the screen
	if (IsFading() || shakeCounter) {
		if (!fadeToCounter) map->UpdateFog(); // needed eg. when meeting Yoshimo for the first time
		if (shakeCounter) map->UpdateProjectiles(); // needed when Lothar is destroying the wall
		if (thisTime) {
			game->RealTime++;
		}
		startTime = thisTime;
		return false;
	}

	//do spell effects expire in dialogs?
	//if yes, then we should remove this condition
	if (!gc->InDialog() || !(gc->GetDialogueFlags() & DF_FREEZE_SCRIPTS)) {
		map->UpdateFog();
		map->UpdateEffects();
		map->UpdateProjectiles();

		if (thisTime) {
			//this measures in-world time (affected by effects, actions, etc)
			game->AdvanceTime(1);
			if (extraUpdate && fastWalk) game->SkipAnimationTick();
			// drop an area comment, party oneliner or initiate party banter (with Interact)
			// party comments have a priority, but they happen half of the time, at most
			if (!game->CheckPartyBanter()) {
				game->CheckAreaComment();
			}
			game->CheckBored();
		}
	}
	//this measures time spent in the game (including pauses)
	if (thisTime) {
		game->RealTime++;
	}
end:
	if (!extraUpdate) {
		// The updates of a fast walk are not a multiple of a tick: keep the rest of the time
		const tick_t interval = 1000 / core->Time.ticksPerSec;
		startTime = fastWalk ? thisTime - (thisTime - startTime) % interval : thisTime;
	}
	return true;
}

// there is no window manager when the engine runs as a library (UseAsLibrary)
static void SetFadeAlpha(uint8_t alpha)
{
	WindowManager* wm = core->GetWindowManager();
	if (wm) {
		wm->FadeColor.a = alpha;
	}
}

void GlobalTimer::DoFadeStep(ieDword count)
{
	if (fadeOutFallback > 0) {
		--fadeOutFallback;
		// activate fallback if no fade out was scheduled
		if (fadeOutFallback == 0) {
			SetFadeAlpha(0);
			return;
		}
	}

	if (fadeToCounter) {
		if (fadeOutFallback > 0) ++fadeOutFallback;

		if (count > fadeToCounter) {
			fadeToCounter = 0;
			fadeToFactor = 1;
		} else {
			fadeToCounter -= count;
		}

		SetFadeAlpha(255 * (double(fadeToMax - fadeToCounter) / fadeToMax / fadeToFactor));
	}
	//i think this 'else' is needed now because of the 'goto' cut above
	else if (fadeFromCounter < fadeFromMax) {
		if (count >= fadeFromMax - fadeFromCounter) {
			fadeFromCounter = fadeFromMax;
			fadeFromFactor = 1;
		} else {
			fadeFromCounter += count;
		}
		SetFadeAlpha(255 * (double(fadeFromMax - fadeFromCounter) / fadeFromMax / fadeFromFactor));
	}
}

void GlobalTimer::SetFadeToColor(tick_t Count, unsigned short factor)
{
	// oddly, if a 0 is passed, the last used duration is used (first time the engine default)
	if (Count) {
		lastFadeDuration = Count;
	} else {
		Count = lastFadeDuration;
	}
	fadeToCounter = Count;
	fadeToMax = fadeToCounter;
	// set up a fallback in case FadeFromColor was not called
	fadeOutFallback = core->Time.fade_reset;
	fadeFromCounter = 0;
	fadeFromMax = 0;
	fadeToFactor = factor;
}

void GlobalTimer::SetFadeFromColor(tick_t Count, unsigned short factor)
{
	if (Count) {
		lastFadeDuration = Count;
	} else {
		Count = lastFadeDuration;
	}
	fadeOutFallback = 0;
	fadeFromCounter = 0;
	fadeFromMax = Count;
	fadeFromFactor = factor;
}

void GlobalTimer::SetScreenShake(const Point& shake, int count)
{
	shakeVec.x = std::abs(shake.x);
	shakeVec.y = std::abs(shake.y);
	shakeCounter = std::max(0, count + 1);

	if (goal.IsInvalid()) {
		const GameControl* gc = core->GetGameControl();
		currentVP = gc->Viewport();
		goal = currentVP.origin;
		goalCenter = goal + currentVP.size.Center();
		speed = 1000;
	}
}

}
