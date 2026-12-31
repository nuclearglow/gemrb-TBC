/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2024 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 *
 *
 */

#ifndef TBCPANELCONTROL_H
#define TBCPANELCONTROL_H

#include "Control.h"

#include <vector>

namespace GemRB {

class Actor;

/**
 * @class TBCPanelControl
 *
 * HUD overlay that renders the turn-based combat initiative tracker.
 */
// One slot of the turn order lane in the BG2 style. Tests read this.
struct TBCLaneSlot {
	int list = 0;
	int index = 0;
	ieDword id = 0;
	Region picture; // the portrait or the creature picture, 38 x 60
	bool current = false;
	bool acted = false;
	bool delayed = false;
	bool dead = false; // a dead party member: gray, no turn (B59)
	bool freeAttack = false; // the slot that marks a free attack (attack of opportunity)
};

// The positions of the parts of the lane in screen coordinates.
struct TBCLaneLayout {
	bool skin = false; // false: the game has no BG2 interface art, the plain lane shows
	Region bar; // the stone bar, from the centre of the ring to the right end
	Region roundCell; // the square of the round ring, 4 pixels higher than the bar
	std::vector<TBCLaneSlot> slots;
	std::vector<Region> posts; // the first post is after the round cell
	std::vector<int> postLabels; // the attack group after each post
	Region plate; // the plate below a party member on turn, empty if none
	// A lane that is wider than 3/4 of the window shows only a part of the slots.
	// Then an arrow button is at each end, with the number of hidden slots below it.
	bool arrows = false;
	Region arrowLeft;
	Region arrowRight;
	int hiddenLeft = 0;
	int hiddenRight = 0;
};

class GEM_EXPORT TBCPanelControl : public Control {
public:
	// The layout of the lane as the next frame draws it.
	static TBCLaneLayout CurrentLayout();
	// The small icon of the spell that an actor with the status "Casting" casts, else nullptr.
	static Holder<Sprite2D> CastingSpellIcon(const Actor* actor);
	// The actor of the slot at this point of the screen, else nullptr
	static const Actor* ActorAt(const Point& pos);
	// Move a lane with arrows by a number of slots. Negative: show the slots at the left.
	static void ScrollLane(int steps);

	TBCPanelControl(const Region& frame);
	~TBCPanelControl() override = default;

	void DrawSelf(const Region& drawFrame, const Region& clip) override;
	bool OnMouseDown(const MouseEvent& me, unsigned short mod) override;
	bool OnMouseUp(const MouseEvent& me, unsigned short mod) override;
	bool OnTouchDown(const TouchEvent& te, unsigned short mod) override;
	bool OnTouchUp(const TouchEvent& te, unsigned short mod) override;
	bool OnMouseWheelScroll(const Point& delta) override;
	bool IsAnimated() const override;
	bool CanLockFocus() const override;
	// Only the parts of the lane take the mouse. The map gets the mouse at all other places.
	bool HitTest(const Point& p) const override;
	// On a slot: the map tooltip of its actor. Beside the lane: the map tooltip.
	String TooltipText() const override;

private:
	bool mouseDownConsumed = false;
};

}

#endif
