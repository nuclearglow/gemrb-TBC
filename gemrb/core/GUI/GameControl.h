// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * @file GameControl.h
 * Declares GameControl widget which is responsible for displaying areas,
 * interacting with PCs, NPCs and the rest of the game world.
 * @author The GemRB Project
 */

#ifndef GAMECONTROL_H
#define GAMECONTROL_H

#include "exports.h"
#include "strrefs.h"

#include "EnumIndex.h"
#include "Sprite2D.h"
#include "TurnBasedCombatManager.h"
#include "View.h"

#include "GUI/AreaPreview.h"
#include "GUI/EventMgr.h"
#include "GUI/GameControlDefs.h"
#include "GUI/LootCircle.h"
#include "GUI/ThreatRange.h"
#include "GUI/ZoomView.h"
#include "Video/Video.h"

#include <vector>

namespace GemRB {

class Container;
class DialogHandler;
class Door;
class InfoPoint;
class Map;
class Movable;

/**
 * @class GameControl
 * Widget displaying areas, where most of the game 'happens'.
 * It allows for interacting with PCs, NPCs and the rest of the world.
 * It's also a very core part of GemRB, as some processes are driven from it.
 * It's always assigned Control index 0.
 */

class GEM_EXPORT GameControl : public View {
private:
	ieDword lastActorID = 0;
	ieDword trackerID = 0;
	ieDword distance = 0; //tracking distance
	std::vector<Actor*> highlighted;

	bool isSelectionRect = false;
	bool isFormationRotation = false;

	// mouse coordinates represented in game coordinates
	Point gameClickPoint;
	Point screenMousePos;
	Point touchDownPos;
	ZoomView zoomView; // the camera
	Region viewport; // the part of the map to draw. At 100% it is the part on the screen.
	bool updateVPTimer = true;
	int dialogHeight = 0; // the message window in the last frame of a dialogue
	bool cameraMoved = false; // the last actor is possibly not below the mouse now
	float_t formationBaseAngle = 0.0;

	// currently selected targeting type, such as talk, attack, cast, ...
	// private to enforce proper cursor changes
	TargetMode targetMode = TargetMode::None;
	int lastCursor = 0;
	Point vpVector;
	int numScrollCursor = 0;
	EnumBitset<ScreenFlags> screenFlags { ScreenFlags::CenterOnActor };
	// Scroll direction bits: LEFT=1, RIGHT=2, UP=4, DOWN=8
	// Pairs: LEFT<->RIGHT (bits 0,1) and UP<->DOWN (bits 2,3)
	static constexpr unsigned int SCROLL_LEFT  = 1 << 0;
	static constexpr unsigned int SCROLL_RIGHT = 1 << 1;
	static constexpr unsigned int SCROLL_UP    = 1 << 2;
	static constexpr unsigned int SCROLL_DOWN  = 1 << 3;
	unsigned int scrollKeysActive = 0;
	unsigned int scrollKeysDown = 0;
	// This view got the key press of Enter. A key release alone does not toggle turn-based mode.
	bool returnKeyDown = false;
	// This view got the key press of Escape. A key release alone does not stop the action.
	bool escapeKeyDown = false;
	// This view got a key press of Space in a dialog. Its key release does not end the turn.
	bool spaceInDialog = false;
	// the key of the action SHOW_CONTAINERS is down (KeyActions)
	bool showContainers = false;
	unsigned int DialogueFlags = DF_FREEZE_SCRIPTS;
	String DisplayText;
	unsigned int DisplayTextTime = 0;
	bool AlwaysRun = false;
	Actor* user = nullptr; //the user of item or spell

	Scriptable* overMe = nullptr;

	// TBC: the route that the game shows before the click
	struct TurnBasedRouteKey {
		ieDword actor = 0;
		Point pos;
		Point dest;
		int distance = -1;
		float movesleft = -1.0f;
		bool operator==(const TurnBasedRouteKey& other) const noexcept
		{
			return actor == other.actor && pos == other.pos && dest == other.dest && distance == other.distance && movesleft == other.movesleft;
		}
	};
	TurnBasedRouteKey tbcRouteKey;
	TurnBasedRoute tbcRoute;

	// the area of the selected spell or item at the mouse, and of the button below the mouse
	AreaPreview areaPreview;
	AreaPreview buttonPreview;
	AreaPreview attackPreview; // the weapon or the ammunition, with the mouse on an enemy
	ieDword buttonCaster = 0;
	CloudBorders cloudBorders;
	LootCircle lootCircle;
	ThreatRange threatRange;
	// outside turn-based mode: the walk to the place of the cast
	TurnBasedRouteKey castRouteKey;
	TurnBasedRoute castRoute;
	std::vector<Point> castRoutePoints;
	std::vector<int> warnedPortraits;

	EventMgr::TapMonitorId eventMonitors[2];

	// The zoom that the player selected. It stays when a different game loads. A small map can limit it.
	static double zoomWish;
	KeyboardKey zoomInKey = 0;
	KeyboardKey zoomOutKey = 0;
	KeyboardKey zoomResetKey = 0;
	EventMgr::TapMonitorId zoomKeyFilter;
	VideoBuffer::Placement::Filter zoomFilter = VideoBuffer::Placement::Filter::Sharp;
	VideoBufferPtr worldBuffer; // the drawing of the map when its scale is not the scale of the GUI
	ResRef zoomArea; // the area of the last frame
	tick_t zoomTime = 0; // the time of the last frame

public:
	static uint32_t DebugFlags;
	static uint8_t DebugPropVal;

	std::unique_ptr<DialogHandler> dialoghandler;
	//the name of the spell to cast
	ResRef spellName;
	//using spell or item
	int spellOrItem = 0; // -1 = item, otherwise the spell type
	int spellSlot = 0; // or inventorySlot/itemHeader
	int spellIndex = 0;
	int spellCount = 0; //multiple targeting
	// the memorized spell that pays for a spell from its list (fx_select_spell), or empty
	ResRef listSpell;
	// allow targeting allies, enemies and/or neutrals (bitmask)
	int targetTypes = 0;

private:
	using FormationPoints = std::vector<Point>;
	Map* CurrentArea() const;

	Region SelectionRect() const;
	/** Draws an arrow on the edge of the screen based on the point (points at offscreen actors) */
	void DrawArrowMarker(const Point& p, const Color& color) const;
	void DrawFormation(const std::vector<Actor*>& actors, const Point& formationPoint, float_t angle) const;

	Point GetFormationPoint(const Point& origin, size_t pos, float_t angle, const FormationPoints& exclude = FormationPoints()) const;
	FormationPoints GetFormationPoints(const Point& origin, const std::vector<Actor*>& actors, float_t angle) const;

	void ApplyKeyScrolling();
	void Scroll(const Point& amt);

	void HandleContainer(Container* container, Actor* actor);
	void HandleDoor(Door* door, Actor* actor);

	void HoverAtTouch(const TouchEvent& te);
	bool IsDisabledCursor() const override;

	void PerformSelectedAction(const Point& p);
	void CommandSelectedMovement(const Point& p, bool formation = true, bool append = false, bool tryToRun = false) const;

	bool OnGlobalMouseMove(const Event&);
	bool OnCheatKeyRelease(const KeyboardEvent& key, unsigned short mod);

	/** Draws the Control on the Output Display */
	void DrawSelf(const Region& drawFrame, const Region& clip) override;
	void WillDraw(const Region& /*drawFrame*/, const Region& /*clip*/) override;
	void OutlineInfoPoints() const;
	void OutlineDoors() const;
	void OutlineContainers() const;
	void DrawTrackingArrows();
	/** A panel or the turn order lane is between the mouse and the map. */
	bool IsMapCoveredAtMouse();
	/** A portrait is also a target. */
	bool IsMouseOnTargetPortrait() const;
	void UpdateTurnBasedRoute();
	void DrawTurnBasedRoute() const;
	/** The target of a cast at the mouse. Shift: the exact point, not the creature. */
	Actor* GetCastTarget() const;
	/** True if the caster must walk before the cast. walk: the distance to the target where the walk ends. */
	bool CasterMustWalk(Actor* caster, const Actor* target, const Point& dest, int& walk, GoalRange& goal) const;
	/** True if the attacker must walk before the attack. walk: the distance to the target where the walk ends. */
	bool AttackerMustWalk(Actor* attacker, const Actor* target, int& walk, GoalRange& goal) const;
	/** The caster or the attacker walks first: the place where the walk ends. */
	void PlaceAfterWalk(AreaPreview::Place& place, const Actor* target, int walk, const GoalRange& goal);
	void StartAreaPreview();
	void UpdateAreaPreview();
	void UpdateLootCircle();
	void UpdateThreatRange();
	void UpdateAttackPreview();
	void WarnPortraits();
	void DrawZoomedMap(Map* area, uint32_t debugFlags, const Region& clip);
	/** True if the game option is on and no script locks the zoom. */
	bool CanZoom() const;
	bool HasWorldBuffer() const;
	/** The smallest and the largest zoom on this map. */
	double FarthestZoom(const Map* area) const;
	double NearestZoom() const;
	/** Zoom one step in or out. */
	void ZoomStep(int direction, const Point& anchor);
	bool ZoomByWheel(const Point& delta, const Point& anchor);
	void ResetZoom();
	/** Continue the zoom. It uses the real time, thus the speed is not the frame rate. */
	void UpdateZoom();
	/** Use the zoom of the player on a new map, with no animation. */
	void ApplyZoom(const Map* area);
	/** The camera moved. */
	void CameraChanged();
	/** The selected spell or item needs a creature: the ground is not a target. */
	bool TargetsOnlyCreature() const;
	/** The creature at this point of the map. The target mode decides if a body is a target. */
	Actor* FindActorAt(const Map* area, const Point& p) const;
	/** Find the creature at this point of the screen. */
	void UpdateLastActor(const Point& screenPos);
	/** The camera moved below a mouse that did not move: find the creature that is now below the mouse. */
	void UpdateLastActorAfterMove();
	bool OnZoomKey(const Event& event);
	bool ZoomStepByKey(int direction);

	void PressArrowKey(KeyboardKey keycode);
	void ReleaseArrowKey(KeyboardKey keycode);
	bool HoldArrowKey(KeyboardKey keycode, bool down);
	void SelectFirstHalf();
	void SelectSecondHalf();
	void SelectPair(int pair);
	/** TBC: stop the action of the character with the turn, for example a long walk */
	static void StopTurnBasedAction();
	/** The height of the map below the message window. */
	int MessageWindowHeight() const;
	void UpdateDialogCamera();
	/** Move the camera, in pixels of the screen. */
	bool MoveViewportBy(const Point& distance);
	bool MoveViewportTo(double x, double y, bool center);

	// The camera of a turn-based fight (GameControlCamera.cpp)
	/** The option "Camera Follows Turn". The numbers are in the settings file of the player. */
	enum class TurnCamera {
		Off = 0,
		All = 1,
		Enemies = 2
	};
	static TurnCamera TurnCameraMode();
	/** True if the option "Camera Follows Turn" is not off. */
	static bool CameraFollows() { return TurnCameraMode() != TurnCamera::Off; }
	/** The player changed the option during a fight: it works at once. */
	void TurnCameraChanged(TurnCamera old);
	TurnCamera turnCamera = TurnCamera::All; // the option at the last frame
	Region turnBox; // the part of the map that the turn of an enemy must show
	tick_t playerCameraTime = 0; // the last time that the player moved the camera
	bool framePending = false; // show turnBox when the player does not move the camera
	bool enemyTurn = false;
	bool cameraZoomed = false; // the camera changed the zoom, the player did not
	/** The part of the screen with no window over the map. */
	Region UncoveredScreen() const;
	double PlayerZoom(const Map* area) const;
	bool CameraWaits() const;
	void ApplyTurnFrame();
	void GlideCamera(const Point& center, double zoom);

	bool CanLockFocus() const override { return true; };
	void FlagsChanged(unsigned int /*oldflags*/) override;

	void DebugPaint(const Point& p, bool sample) const noexcept;

	enum class ActorDump { Anims,
			       Stats };
	void DumpActorInfo(ActorDump, const Map*) const noexcept;

public:
	explicit GameControl(const Region& frame);
	~GameControl(void) override;

	// GameControl always needs to redraw unless we arent in a game (disabled)
	bool IsAnimated() const override { return !IsDisabled(); }
	void DrawTargetReticles() const;
	const AreaPreview& GetAreaPreview() const
	{
		if (buttonPreview.IsActive()) return buttonPreview;
		return attackPreview.IsVisible() ? attackPreview : areaPreview;
	}
	const CloudBorders& GetCloudBorders() const { return cloudBorders; }
	const LootCircle& GetLootCircle() const { return lootCircle; }
	const ThreatRange& GetThreatRange() const { return threatRange; }
	/** A script removed the object below the mouse. */
	void ForgetHoverObject() { overMe = nullptr; }
	/** Shows the area of a spell or an item that starts at once: the mouse is on its button. */
	void ShowButtonArea(Actor* caster, const ResRef& name, int itemHeader);
	void HideButtonArea() { buttonPreview.Stop(); }
	/** TBC: the route of the current party member to the target under the pointer. No points: no route. */
	const TurnBasedRoute& GetTurnBasedRoute() const { return tbcRoute; }
	void DrawTargetReticle(uint16_t size, const Color& color, const Point& p, int offset = 0) const;
	/** Draws the target reticle for Actor movement. */
	void DrawTargetReticle(const Movable* target, const Point& point, int offset = 0) const;
	/** Sets multiple quicksaves flag*/
	//static void MultipleQuickSaves(int arg);
	void SetTracker(const Actor* actor, ieDword dist);

	String TooltipText() const override;
	// The tooltip of a creature on the map: what the party knows. Empty if the creature has no tooltip.
	static String ActorTooltipText(const Actor* actor);

	void SetTargetMode(TargetMode mode);
	TargetMode GetTargetMode() const { return targetMode; }
	bool SetScreenFlags(ScreenFlags value, BitOp mode);
	void SetDialogueFlags(unsigned int value, BitOp mode);
	EnumBitset<ScreenFlags> GetScreenFlags() const { return screenFlags; }
	int GetDialogueFlags() const { return DialogueFlags; }
	bool InDialog() const { return DialogueFlags & DF_IN_DIALOG; }
	void SetDisplayText(const String& text, unsigned int time);
	void SetDisplayText(HCStrings text, unsigned int time);
	void ClearMouseState();
	Point ScreenMousePos() { return screenMousePos; }
	Point GameMousePos() const;

	/** Conversions between a point of the screen and a point of the map. */
	Point ConvertPointToMap(const Point& p) const { return zoomView.ScreenToMap(ConvertPointFromScreen(p)); }
	Point ConvertPointFromMap(const Point& p) const { return zoomView.MapToScreen(p); }
	void UpdateCursor();

	/** A turn starts in a turn-based fight. */
	void NewCameraTurn(const Actor* actor);
	/** The enemy on turn has a plan. box: the part of the map that shows what it does. */
	void FrameTurn(const Region& box);
	/** The player moved the camera or changed the zoom: the camera does not follow for a moment. */
	void PlayerMovedCamera();
	void UpdateTurnCamera();
	/** The fight ends: the zoom of the player comes back. */
	void ReleaseTurnCamera();
	/** A step of a glide that also zooms. */
	void GlideZoom(double zoom);

	void MoveViewportUnlockedTo(Point, bool center);
	bool MoveViewportTo(Point, bool center, int speed = 0);
	/** The part of the map on the screen. */
	Region Viewport() const { return zoomView.Viewport(); }
	/** The part of the map for the game rules: the zoom does not change its size. */
	Region RulesViewport() const { return zoomView.RulesViewport(); }
	/** 1.0 is 100%. */
	double Zoom() const { return zoomView.Zoom(); }
	/** The camera has a new center: a zoom that continues must keep it. */
	void KeepZoomCenter(const ZoomView::Position& p);
	/** The nearest position of the view that shows the map. */
	Point CorrectOrigin(const Point& p) const;
	/** The wheel in a dialogue: the map ignores all other events. */
	bool ZoomInDialog(const Point& screenPos, const Point& delta);
	/** The wheel or a key on the area map: the center stays. False if the game does not zoom now. */
	bool ZoomByWheel(const Point& delta);
	bool ZoomByKey(const Event& event);
	/** Run an action of the key files (KeyActions). begin: false at the end of a key that the player holds.
	 * Returns false if it is not an action of the map, or if it is not possible now. */
	bool RunKeyAction(const std::string& name, bool begin);

	/** Selects one or all PC */
	void SelectActor(int whom, int type = -1);
	void SetCutSceneMode(bool active);
	void TryToAttack(Actor* source, const Actor* target) const;
	/** TBC: show a message and give true if the actor cannot cast because it does not have the turn */
	static bool RefuseSpellOutOfTurn(Actor* source);
	/** TBC: show a message and give true if the actor makes a free attack: it cannot use a spell or an item */
	static bool RefuseInFreeAttack(const Actor* source);
	/** TBC: show a message and give true if the actor cannot pay the action of the turn for a conversation */
	static bool RefuseTalk(const Actor* source);
	/** TBC: show a message and give true if the actor cannot pay the action of the turn for a thief skill */
	static bool RefuseThieving(const Actor* source);
	/** TBC: show a message and give true if the actor is feebleminded. use: what it cannot do */
	static bool RefuseFeebleminded(const Actor* source, int text);
	/** TBC: show a message and give true if the actor has no action left in its turn for an attack */
	static bool RefuseAttack(const Actor* source);
	/** TBC: show a message and give true if the actor casts a spell: a new order stops the spell */
	static bool RefuseWhileCasting(const Actor* source);
	/** Show a message and give true if a thief cannot steal from this creature */
	bool RefuseStealFrom(const Actor* target);
	/** Show a message and give true if a thief cannot steal from the creature at this point */
	bool RefuseStealAt(const Point& p);
	/** TBC: show a message and give true if a fight runs: no character can cast Identify or use a scroll of Identify */
	static bool RefuseIdentifyInFight(const Actor* source, bool useItem = false);
	void TryToCast(Actor* source, const Point& p);
	void TryToCast(Actor* source, const Actor* target);
	void TryToDefend(Actor* source, const Actor* target) const;
	void TryToTalk(Actor* source, const Actor* target) const;
	void TryToPick(Actor* source, const Scriptable* tgt) const;
	void TryToDisarm(Actor* source, const InfoPoint* tgt) const;
	void PerformActionOn(Actor* actor);
	void ResetTargetMode();
	void UpdateTargetMode();

	Holder<Sprite2D> Cursor() const override;

	bool HandleActiveRegion(InfoPoint* trap, Actor* actor, const Point& p);

	void MakeSelection(bool extend = false);
	void InitFormation(const Point&, bool rotating);
	Point GetFormationOffset(size_t formation, uint8_t pos) const;
	/** calls MoveToPoint or RunToPoint */
	void CreateMovement(Actor* actor, const Point& p, bool append = true, bool tryToRun = false) const;
	bool ShouldTriggerWorldMap(const Actor* pc) const;
	/** checks if the actor should be running instead of walking */
	bool CanRun(const Actor* actor) const;
	bool ShouldRun(const Actor* actor) const;
	/** Displays a string over an object */
	void DisplayString(Scriptable* target) const;
	/** Displays a string on screen */
	void DisplayString(const Point& p, const char* Text);
	Actor* GetLastActor() const;
	void SetLastActor(Actor* lastActor);
	bool IsOverLastActor(const Point& pos) const;
	/** Gets the Scriptable currently under the cursor */
	Scriptable* GetHoverObject() const;
	/** changes map to the current PC */
	void ChangeMap(const Actor* pc, bool forced);
	/** Sets up targeting with spells or items */
	void SetupItemUse(int slot, size_t header, int targettype, int cnt);
	/** Page is the spell type + spell level info */
	void SetupCasting(const ResRef& spellname, int type, int level, int slot, int targettype, int cnt, const ResRef& payingSpell = ResRef());
	void ToggleAlwaysRun();
	int GetOverheadOffset() const;
	void TryDefaultTalk() const;
	/** The scale of the enhanced editions: the size of the view on the map. Less than 100 is zoomed in. */
	void SetScalePercent(unsigned int percent);
	unsigned int GetScalePercent() const;

protected:
	//Events
	/** Key Press Event */
	bool OnKeyPress(const KeyboardEvent& Key, unsigned short Mod) override;
	/** Key Release Event */
	bool OnKeyRelease(const KeyboardEvent& Key, unsigned short Mod) override;
	/** Mouse Over Event */
	bool OnMouseOver(const MouseEvent&) override;
	bool OnMouseDrag(const MouseEvent& /*me*/) override;

	bool OnTouchDown(const TouchEvent& /*te*/, unsigned short /*Mod*/) override;
	bool OnTouchUp(const TouchEvent& /*te*/, unsigned short /*Mod*/) override;
	bool OnTouchGesture(const GestureEvent& gesture) override;

	/** Currently only deals with the GEM_TAB exception */
	bool DispatchEvent(const Event& event) const;

	/** Mouse Button Down */
	bool OnMouseDown(const MouseEvent& /*me*/, unsigned short Mod) override;
	/** Mouse Button Up */
	bool OnMouseUp(const MouseEvent& /*me*/, unsigned short Mod) override;
	bool OnMouseWheelScroll(const Point& delta) override;

	bool OnControllerButtonDown(const ControllerEvent& ce) override;

	// returns the default cursor fitting the targeting mode
	static Holder<Sprite2D> GetTargetActionCursor(TargetMode mode);
};

}

#endif
