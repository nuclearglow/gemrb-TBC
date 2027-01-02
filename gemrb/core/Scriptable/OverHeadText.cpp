// SPDX-FileCopyrightText: 2023 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "OverHeadText.h"

#include "Game.h"
#include "Interface.h"
#include "Selectable.h"

#include "GUI/GameControl.h"

#include <algorithm>

namespace GemRB {

const String& OverHeadText::GetText(size_t idx) const
{
	return messages[idx].text;
}

static constexpr int maxScrollOffset = 100;
void OverHeadText::SetText(String newText, bool display, bool append, const Color& newColor)
{
	size_t idx = 0;
	if (newText.empty()) {
		messages[idx].pos.Invalidate();
		Display(false, idx);
		return;
	}

	// always append for actors and areas ... unless it's the head hp ratio
	bool spaceOut = false;
	if (append && (core->HasFeature(GFFlags::ONSCREEN_TEXT) || core->IsTurnBased()) && (owner->Type == ST_ACTOR || owner->Type == ST_AREA)) {
		idx = messages.size();
		messages.emplace_back();
		if (owner->Type == ST_ACTOR) {
			messages[idx].scrollOffset = Point(0, maxScrollOffset);
		}
		spaceOut = true;
	} else {
		messages[idx].scrollOffset.Invalidate();
	}
	messages[idx].pos.Invalidate();
	messages[idx].text = std::move(newText);
	messages[idx].color = newColor;
	Display(display, idx);

	// ensure a minimum time gap to avoid overlap
	if (spaceOut && messages.size() > 2) {
		const OverHeadMsg& msg = messages[idx - 1];
		size_t lines = Count(msg.text, '\n');
		tick_t minGap = (150 + 30 * lines) * core->Time.ticksPerSec / core->Time.defaultTicksPerSec; // empirical
		if (msg.timeStartDisplaying > messages[idx].timeStartDisplaying) {
			// previous message was already bumped forward
			messages[idx].timeStartDisplaying = msg.timeStartDisplaying + minGap;
		} else {
			tick_t delta = messages[idx].timeStartDisplaying - msg.timeStartDisplaying;
			if (delta < minGap) {
				messages[idx].timeStartDisplaying += minGap - delta;
			}
		}
	}
}

bool OverHeadText::Display(bool show, size_t idx)
{
	if (show) {
		isDisplaying = true;
		messages[idx].timeStartDisplaying = core->Time.Ticks2Ms(core->GetGame()->GetAnimationTime());
		return true;
	} else if (isDisplaying) {
		// is this the last displaying message?
		if (messages.size() == 1) {
			isDisplaying = false;
			messages[idx].timeStartDisplaying = 0;
		} else {
			messages.erase(messages.begin() + idx);
			bool showing = false;
			for (const auto& msg : messages) {
				showing = showing || msg.timeStartDisplaying != 0;
			}
			if (!showing) isDisplaying = false;
		}
		return true;
	}
	return false;
}

// 'fix' the current overhead text - follow owner's position
void OverHeadText::FixPos(const Point& pos, size_t idx)
{
	messages[idx].pos = pos;
}

int OverHeadText::GetHeightOffset() const
{
	int offset = 100;
	if (owner->Type == ST_ACTOR) {
		offset = static_cast<const Selectable*>(owner)->circleSize * 50;
	}

	return offset;
}

void OverHeadText::Draw()
{
	if (!isDisplaying) {
		return;
	}

	int height = GetHeightOffset();
	bool show = false;
	for (auto msgIter = messages.begin(); msgIter != messages.end(); ++msgIter) {
		auto& msg = *msgIter;
		if (msg.timeStartDisplaying == 0) continue;
		// Stacking several floating messages is a TBC affordance; 0.9.5 drew them all
		// at owner->Pos, so only offset when turn-based combat is actually running.
		Point msgPos = owner->Pos;
		if (core->IsTurnBased()) {
			msgPos.y += (messages.size() - (msgIter - messages.begin())) * -10;
		}
		if (msg.Draw(height, msgPos, owner->Type)) {
			show = true;
		} else if (msgIter != messages.begin()) { // always keep the one reserved slot
			msgIter = messages.erase(msgIter);
			--msgIter;
		}
	}

	// if all messages are done, mark as done
	if (!show) {
		isDisplaying = false;
	}
}

// *******************************************************************
// OverHeadMsg methods
bool OverHeadMsg::Draw(int heightOffset, const Point& fallbackPos, int ownerType)
{
	static constexpr tick_t minDelay = 6000;
	static constexpr tick_t delayPerLetter = 60; // time to read a long text
	static constexpr tick_t maxFade = 1000;
	tick_t delay = std::max<tick_t>(minDelay, text.length() * delayPerLetter);
	const bool scrolls = (core->HasFeature(GFFlags::ONSCREEN_TEXT) || core->IsTurnBased()) && !scrollOffset.IsInvalid();
	if (scrolls) {
		// empirically determined estimate to get the right speed and distance and 2px/tick
		delay = 1800 * core->Time.ticksPerSec / core->Time.defaultTicksPerSec;
	}

	tick_t time = core->Time.Ticks2Ms(core->GetGame()->GetAnimationTime());
	Color& textColor = color;
	if (color == ColorBlack) {
		// use defaults
		if (ownerType == ST_ACTOR) {
			textColor = displaymsg->GetColor(GUIColors::FLOAT_TXT_ACTOR);
		} else if (ownerType == ST_TRIGGER) {
			textColor = displaymsg->GetColor(GUIColors::FLOAT_TXT_INFO);
		} else {
			textColor = displaymsg->GetColor(GUIColors::FLOAT_TXT_OTHER);
		}
	}
	Font::PrintColors fontColor = { textColor, ColorBlack };

	if (time < timeStartDisplaying) {
		return true; // too early, was rescheduled for the future
	}
	time -= timeStartDisplaying;
	if (time >= delay) {
		timeStartDisplaying = 0;
		return false;
	} else {
		time = delay - time;
		// rapid fade-out at the end
		const tick_t fade = std::min(maxFade, delay / 3);
		if (time < fade) {
			fontColor.fg.a = static_cast<unsigned char>(255 * time / fade);
		}
	}

	Point p = pos.IsInvalid() ? fallbackPos : pos;
	const GameControl* gc = core->GetGameControl();
	// NOTE: in case we just printed a message, should we reduce the offset, so we can draw immediately without interference?
	// the position is on the map, the text has always the same size
	Region rgn(gc->ConvertPointFromMap(p - Point(0, heightOffset)) - Point(100, 0), Size(200, 400));
	if (scrolls) {
		rgn.y -= maxScrollOffset - scrollOffset.y;
		// rgn.h will be adjusted automatically, we don't need to worry about accidentally hiding other msgs
		// 0.9.5 advanced 2px per tick; the time-derived position is the TBC behaviour and
		// must not leak into games that only have ONSCREEN_TEXT.
		if (core->IsTurnBased()) {
			scrollOffset.y = maxScrollOffset + time / 40;
		} else {
			scrollOffset.y -= 2;
		}
	}

	if (core->HasFeature(GFFlags::RULES_3ED) || core->HasFeature(GFFlags::HAS_EE_EFFECTS)) {
		// first draw a background layer for better contrast
		Region rgnBG(rgn);

		// how big will be the laid out text?
		// make it a Font::Print flag bit in the future?
		Font::StringSizeMetrics metrics { rgnBG.size, 0, 0, true };
		Size stringSize = core->GetTextFont()->StringSize(text, &metrics);
		rgnBG.size = stringSize;
		rgnBG.ExpandAllSides(3);
		// recenter if we shrunk
		rgnBG.x += (200 - rgnBG.w) / 2 + 3;
		static constexpr Color TranslucentBlack { 0x00, 0x00, 0x00, 0x9f };
		VideoDriver->DrawRect(rgnBG, TranslucentBlack, true, BlitFlags::BLENDED);
	}
	core->GetTextFont()->Print(rgn, text, IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_TOP, fontColor);

	return true;
}

}
