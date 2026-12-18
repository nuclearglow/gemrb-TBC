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

#include "TBCPanelControl.h"

#include "ie_stats.h"

#include "Game.h"
#include "GameControl.h"
#include "GameData.h"
#include "ImageMgr.h"
#include "Interface.h"
#include "ScriptEngine.h"
#include "Sprite2D.h"
#include "TurnBasedCombatManager.h"

#include "GUI/TextSystem/Font.h"
#include "Scriptable/Actor.h"
#include "Strings/StringConversion.h"
#include "Video/Video.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace GemRB {

namespace {
	// Slot dimensions
	constexpr int SLOT_WIDTH = 42; // Width of each actor slot
	constexpr int SLOT_HEIGHT = 60; // Height of each actor slot
	constexpr int PORTRAIT_WIDTH = 38; // Width of actor portrait area

	// Panel layout
	constexpr int PANEL_TOP = 40; // Y position of panel top
	constexpr int PANEL_PADDING = 5; // Padding around panel
	constexpr int LIST_SEPARATOR = 15; // Gap between initiative lists

	// Active actor offset
	constexpr int ACTIVE_ACTOR_OFFSET = 15; // Y offset for current actor highlight

	// Status indicators
	constexpr int STATUS_INDICATOR_SIZE = 10; // Size of action/move indicators
	constexpr int STATUS_INDICATOR_OFFSET = 15; // Y offset above slot

	// Screen margins (fraction of screen width)
	constexpr int SCREEN_MARGIN_DIVISOR = 8; // 1/8 of screen width

	// Colors
	const Color COLOR_PANEL_BORDER(128, 128, 128, 255);
	const Color COLOR_WHITE(255, 255, 255, 255);
	const Color COLOR_BLACK(0, 0, 0, 255);
	const Color COLOR_SLOT_BG(64, 64, 64, 255);
	const Color COLOR_ACTION_AVAILABLE(128, 192, 128, 255);
	const Color COLOR_FREE_ACTION(255, 220, 64, 255);
	const Color COLOR_MOVEMENT(128, 128, 255, 255);
	const Color COLOR_HP_DAMAGE(128, 0, 0, 128);

	size_t InitiativeListCount()
	{
		size_t count = 0;
		for (size_t list = 0; list < TurnBasedCombatManager::MAX_ATTACK_LISTS; list++) {
			if (core->tbcManager.initiatives[list].empty()) break;
			count = list + 1;
		}
		return count;
	}

	// The box of the visible pixels of the rest stances of each actor and orientation. In an attack,
	// the top of this box keeps the head at the same height.
	std::unordered_map<uint64_t, Region> restBoxes;

	bool IsRestStance(unsigned char stance)
	{
		return stance == IE_ANI_AWAKE || stance == IE_ANI_READY || stance == IE_ANI_HEAD_TURN || stance == IE_ANI_WALK;
	}

	// Adds the box of the visible pixels of a frame to box. The box is relative to the anchor point.
	// The palette is the palette of the animation part (the colours of the actor). Transparent pixels,
	// the shadow (palette index 1) and dark pixels (outline) are not visible.
	bool AddVisibleBox(const Holder<Sprite2D>& sprite, const Holder<Palette>& partPalette, Region& box, bool hasBox)
	{
		const Region& frame = sprite->Frame;
		const PixelFormat& format = sprite->Format();
		Holder<Palette> palette = partPalette ? partPalette : format.palette;
		bool indexed = format.Bpp == 1 && palette;
		int x0 = frame.w;
		int y0 = frame.h;
		int x1 = -1;
		int y1 = -1;
		Sprite2D::Iterator it = sprite->GetIterator();
		for (int i = 0; i < frame.w * frame.h; ++i, ++it) {
			Color c;
			if (indexed) {
				uint8_t index = *it;
				if ((format.HasColorKey && index == format.ColorKey) || index == 1) {
					continue;
				}
				c = palette->GetColorAt(index);
			} else {
				c = it.ReadRGBA();
			}
			if (c.a < 128 || c.r + c.g + c.b < 48) {
				continue;
			}
			const Point& pos = it.Position();
			x0 = std::min(x0, pos.x);
			x1 = std::max(x1, pos.x);
			y0 = std::min(y0, pos.y);
			y1 = std::max(y1, pos.y);
		}
		if (x1 < 0) {
			return hasBox;
		}
		if (sprite->renderFlags & BlitFlags::MIRRORX) {
			int left = frame.w - 1 - x1;
			x1 = frame.w - 1 - x0;
			x0 = left;
		}
		if (sprite->renderFlags & BlitFlags::MIRRORY) {
			int upper = frame.h - 1 - y1;
			y1 = frame.h - 1 - y0;
			y0 = upper;
		}
		Region visible(x0 - frame.x, y0 - frame.y, x1 - x0 + 1, y1 - y0 + 1);
		if (hasBox) {
			box.ExpandToRegion(visible);
		} else {
			box = visible;
		}
		return true;
	}

	// Draws the animation of an actor that has no portrait.
	// Rest stances (stand, walk): the box of all the rest frames is in the horizontal middle of the
	// picture, and its top is 4 pixels below the top edge. A box that is lower than the picture is in
	// the vertical middle. The picture does not move between the frames.
	// Other stances (attack, damage, spell): the visible pixels of the current frame are in the
	// horizontal middle of the picture. Their top is not lower than the top of the rest box.
	void DrawLaneAnimation(Actor* actor, const Point& pic)
	{
		std::vector<std::pair<Animation*, Holder<Palette>>> anim = actor->GetCurrentStanceAnim();
		if (anim.empty() || !anim[0].first || !anim[0].first->GetFrameCount()) {
			return;
		}
		Region frame;
		bool hasFrame = false;
		for (const auto& part : anim) {
			Holder<Sprite2D> sprite = part.first ? part.first->CurrentFrame() : nullptr;
			if (sprite) {
				hasFrame = AddVisibleBox(sprite, part.second, frame, hasFrame);
			}
		}
		if (!hasFrame) {
			for (const auto& part : anim) {
				if (part.first) {
					frame.ExpandToRegion(part.first->animArea);
				}
			}
		}

		bool rest = IsRestStance(actor->GetStance());
		uint64_t key = (static_cast<uint64_t>(actor->GetGlobalID()) << 8) | actor->GetOrientation();
		auto cached = restBoxes.find(key);
		Region box = frame;
		if (cached != restBoxes.end()) {
			if (rest) {
				cached->second.ExpandToRegion(frame);
			}
			box = cached->second;
		} else if (rest) {
			restBoxes[key] = frame;
		}

		int top = (SLOT_HEIGHT > box.h ? (SLOT_HEIGHT - box.h) / 2 : 0) + 4;
		Point anchor(pic.x + (PORTRAIT_WIDTH - box.w) / 2 - box.x, pic.y + top - box.y);
		if (!rest) {
			anchor.x = pic.x + (PORTRAIT_WIDTH - frame.w) / 2 - frame.x;
			anchor.y = pic.y + top - std::max(box.y, frame.y);
		}
		actor->Draw(Region(anchor, Size(PORTRAIT_WIDTH, SLOT_HEIGHT)), COLOR_WHITE, COLOR_WHITE, BlitFlags::BLENDED, true);
	}

	// Steps 1-2: total width and the (current-actor-aware) centered offset,
	// without any scroll applied yet.
	void ComputeBaseLayout(int screenWidth, int& totalWidth, int& xOffset)
	{
		totalWidth = 0;
		for (size_t list = 0; list < TurnBasedCombatManager::MAX_ATTACK_LISTS; list++) {
			if (core->tbcManager.initiatives[list].empty()) break;
			totalWidth += static_cast<int>(core->tbcManager.initiatives[list].size()) * SLOT_WIDTH + LIST_SEPARATOR;
		}

		int screenMargin = screenWidth / SCREEN_MARGIN_DIVISOR;
		xOffset = screenWidth / 2 - totalWidth / 2;

		int testOffset = xOffset;
		for (size_t list = 0; list < TurnBasedCombatManager::MAX_ATTACK_LISTS; list++) {
			if (core->tbcManager.initiatives[list].empty()) break;

			for (size_t idx = 0; idx < core->tbcManager.initiatives[list].size(); idx++) {
				Actor* actor = core->tbcManager.initiatives[list][idx].actor;
				if (!actor) continue;

				bool isCurrentActor = (actor == core->tbcManager.currentTurnBasedActor &&
						       core->tbcManager.currentTurnBasedList == static_cast<int>(list));
				if (isCurrentActor) {
					int actorPosX = testOffset + static_cast<int>(idx) * SLOT_WIDTH;
					if (actorPosX < screenMargin) {
						xOffset += screenMargin - actorPosX;
					} else if (actorPosX + SLOT_WIDTH + 10 > screenWidth - screenMargin) {
						xOffset -= (actorPosX + SLOT_WIDTH + 10) - (screenWidth - screenMargin);
					}
					break;
				}
			}
			testOffset += static_cast<int>(core->tbcManager.initiatives[list].size()) * SLOT_WIDTH + LIST_SEPARATOR;
		}
	}

	// Pure: the scroll offset delta that keeps the panel within the screen margins.
	int ClampedScrollOffset(int screenWidth, int totalWidth, int xOffset)
	{
		int screenMargin = screenWidth / SCREEN_MARGIN_DIVISOR;
		// maxOff puts the left edge on the left margin, minOff puts the right edge on the right margin.
		int maxOff = screenMargin - xOffset;
		int minOff = (screenWidth - screenMargin) - totalWidth - xOffset;
		// A panel that fits between the margins does not scroll. Without this check,
		// the panel moves between the two margins in each frame.
		if (minOff > maxOff) {
			return 0;
		}
		return std::max(minOff, std::min(core->tbcManager.offsetPanelTurnBased, maxOff));
	}

	// Clamps the cached scroll offset AND persists it.
	// The persist matters: TBCPanel.py does a read-modify-write on
	// offsetPanelTurnBased, so if the clamp is only projected and never stored the
	// accumulator grows without bound and every wheel tick lands back on the edge,
	// which reads as a panel stuck in place.
	int ClampScrollOffset(int screenWidth, int totalWidth, int xOffset)
	{
		core->tbcManager.offsetPanelTurnBased = ClampedScrollOffset(screenWidth, totalWidth, xOffset);
		return core->tbcManager.offsetPanelTurnBased;
	}

	// Applies the cached scroll offset (read-only) and clamps it to keep the panel
	// within the screen margins. Used for hit-testing where no wheel is consumed.
	int ApplyScrollOffset(int screenWidth, int totalWidth, int xOffset)
	{
		return xOffset + ClampedScrollOffset(screenWidth, totalWidth, xOffset);
	}

	// True when the given actor occupies the slot at (list, idx) for the current turn.
	bool IsCurrentActorSlot(Actor* actor, size_t list)
	{
		return actor == core->tbcManager.currentTurnBasedActor &&
			core->tbcManager.currentTurnBasedList == static_cast<int>(list);
	}

	// Geometry helpers shared by DrawSelf and OnMouseDown so the two can't drift.
	int SlotX(int xOffset, size_t idx)
	{
		return xOffset + static_cast<int>(idx) * SLOT_WIDTH;
	}

	int SlotY(bool isCurrent)
	{
		return PANEL_TOP + (isCurrent ? ACTIVE_ACTOR_OFFSET : 0);
	}

	// Clamps the cached scroll offset to keep the panel within the screen margins,
	// and resets it to 0 when the panel overflows the screen but the cursor is not
	// over it. Pure (no input consumption) - safe to call from DrawSelf.
	int ApplyScrollAndReset(int screenWidth, int totalWidth, int xOffset, GameControl* gc)
	{
		int screenMargin = screenWidth / SCREEN_MARGIN_DIVISOR;
		Region panelBounds(Point(xOffset - PANEL_PADDING, PANEL_TOP - PANEL_PADDING),
				   Size(totalWidth, SLOT_HEIGHT + PANEL_PADDING * 2));
		bool panelExceedsScreen = !(panelBounds.x > screenMargin &&
					    panelBounds.x + panelBounds.w < screenWidth - screenMargin);
		if (panelExceedsScreen && !panelBounds.PointInside(gc->ScreenMousePos())) {
			core->tbcManager.offsetPanelTurnBased = 0;
		}
		ClampScrollOffset(screenWidth, totalWidth, xOffset);
		return xOffset + core->tbcManager.offsetPanelTurnBased;
	}

	// ---- BG2 style (F48). All pictures and fonts come from the game data at run time.
	// The bar is the message window GUIWDMB8 without its rows 44 to 60. The posts are the rod of
	// the side bars GUIWLSP8 and GUIOLSP8. The slot frame is the portrait frame GUIRSPOR.
	constexpr int BAR_HEIGHT = 92;
	constexpr int BAR_CAP = 64; // width of each end piece
	constexpr int BAR_CAP_IN = 43; // the dark recess starts this far inside an end piece
	constexpr int BAR_MID = 600; // width of the middle piece that repeats
	constexpr int RECESS_TOP = 5;
	constexpr int RECESS_BOTTOM = 80;
	constexpr int SKIN_PITCH = 48; // slot frame and a gap of 2
	constexpr int SKIN_PIC_IN = 5; // the picture starts 5 pixels inside its pitch
	constexpr int SKIN_SLOT_TOP = 12;
	constexpr int SKIN_CURRENT_DROP = 8;
	constexpr int FRAME_IN = 4; // the slot frame is 4 pixels around the picture
	constexpr int FRAME_W = 46;
	constexpr int FRAME_H = 68;
	constexpr int POST_W = 20;
	constexpr int POST_PITCH = POST_W + 4;
	constexpr int ROUND_MIN_W = 120;
	constexpr int ROUND_PAD = 16; // the least space at each side of the round text
	constexpr int ROUND_GAP = 11; // the space between "ROUND" and the number
	constexpr int ROUND_DROP = 2;
	constexpr int PLATE_TOP = 84;
	constexpr int PLATE_H = 34;
	constexpr int PLATE_CUT = 6;

	const Color COLOR_GOLD(224, 176, 64, 255);
	const Color COLOR_GOLD_LIGHT(255, 244, 192, 255);
	const Color COLOR_GOLD_DARK(138, 98, 24, 255);
	const Color COLOR_EDGE(12, 9, 6, 255);
	const Color COLOR_ACTED(0, 0, 0, 140);
	const Color COLOR_TAG_GROUND(12, 10, 8, 255);
	const Color COLOR_HOURGLASS(232, 200, 96, 255);
	const Color COLOR_RIM(140, 118, 80, 180);
	const Color COLOR_GROOVE(14, 11, 8, 255);
	const Color COLOR_MOVE(72, 120, 232, 255);
	const Color COLOR_MOVE_LIGHT(192, 216, 255, 255);
	const Color COLOR_SOCKET(42, 34, 24, 255);
	const Color COLOR_JEWEL_ACTION(48, 208, 64, 255);
	const Color COLOR_JEWEL_FREE(240, 192, 32, 255);
	const Color COLOR_JEWEL_USED(58, 48, 38, 255);

	struct LaneArt {
		bool loaded = false;
		bool ok = false;
		Holder<Sprite2D> bar; // GUIWDMB8
		Holder<Sprite2D> rodLeft; // GUIWLSP8
		Holder<Sprite2D> rodRight; // GUIOLSP8
		Holder<Sprite2D> frame; // GUIRSPOR cycle 0 frame 0
		Holder<Font> big; // REALMS
		Holder<Font> small; // STONSML
	};

	Holder<Sprite2D> LoadImage(const char* name)
	{
		ResourceHolder<ImageMgr> img = gamedata->GetResourceHolder<ImageMgr>(ResRef(name), true);
		return img ? img->GetSprite2D() : nullptr;
	}

	bool HasSize(const Holder<Sprite2D>& spr, int w, int h)
	{
		return spr && spr->Frame.w >= w && spr->Frame.h >= h;
	}

	// The art is loaded one time. It is never freed: sprites must not live longer than the video driver.
	LaneArt& Art()
	{
		static LaneArt* art = new LaneArt();
		if (!art->loaded) {
			art->loaded = true;
			art->bar = LoadImage("GUIWDMB8");
			art->rodLeft = LoadImage("GUIWLSP8");
			art->rodRight = LoadImage("GUIOLSP8");
			art->frame = gamedata->GetBAMSprite(ResRef("GUIRSPOR"), 0, 0, true);
			art->big = core->GetFont(ResRef("REALMS"));
			art->small = core->GetFont(ResRef("STONSML"));
			art->ok = HasSize(art->bar, 800, 109) && HasSize(art->rodLeft, 64, 600) &&
				HasSize(art->rodRight, 64, 600) && HasSize(art->frame, 51, 73) && art->big && art->small;
		}
		return *art;
	}

	void Blit(const Holder<Sprite2D>& spr, const Region& src, const Point& dst)
	{
		Region dest(dst + spr->Frame.origin, src.size);
		VideoDriver->BlitSprite(spr, src, dest, BlitFlags::BLENDED);
	}

	// A round disc with smooth edges. The center is the middle of the pixel c plus the offset.
	// Each pixel gets the part of its 4 x 4 samples that are in the disc as alpha.
	void FillDisc(const Point& c, float r, const Color& color, float offX = 0.0f, float offY = 0.0f)
	{
		float cx = c.x + 0.5f + offX;
		float cy = c.y + 0.5f + offY;
		int x0 = static_cast<int>(std::floor(cx - r));
		int x1 = static_cast<int>(std::ceil(cx + r));
		int y0 = static_cast<int>(std::floor(cy - r));
		int y1 = static_cast<int>(std::ceil(cy + r));
		float r2 = r * r;
		for (int y = y0; y < y1; y++) {
			for (int x = x0; x < x1; x++) {
				int inside = 0;
				for (int sy = 0; sy < 4; sy++) {
					float dy = y + (sy + 0.5f) / 4.0f - cy;
					for (int sx = 0; sx < 4; sx++) {
						float dx = x + (sx + 0.5f) / 4.0f - cx;
						if (dx * dx + dy * dy <= r2) inside++;
					}
				}
				if (inside == 0) continue;
				Color px = color;
				px.a = static_cast<uint8_t>(color.a * inside / 16);
				VideoDriver->DrawPoint(Point(x, y), px, BlitFlags::BLENDED);
			}
		}
	}

	String RoundNumber()
	{
		std::string number = std::to_string(core->tbcManager.roundTurnBased);
		return StringFromASCII(StringView(number));
	}

	// The width of "ROUND", the gap and the number
	int RoundTextWidth(const LaneArt& art)
	{
		return art.big->StringSize(u"ROUND").w + ROUND_GAP + art.big->StringSize(RoundNumber()).w;
	}

	void DrawRound(const LaneArt& art, const Region& cell)
	{
		String word = u"ROUND";
		String number = RoundNumber();
		int wordW = art.big->StringSize(word).w;
		int numberW = art.big->StringSize(number).w;
		int x = cell.x + (cell.w - RoundTextWidth(art)) / 2;
		// the letters are in the upper part of the font line: move them down to the middle of the cell
		int y = cell.y + ROUND_DROP;
		ieByte align = IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE;
		art.big->Print(Region(x, y, wordW + 4, cell.h), word, align);
		art.big->Print(Region(x + wordW + ROUND_GAP, y, numberW + 4, cell.h), number, align);
	}

	const char* AttackLabel(size_t list)
	{
		static const char* labels[] = { "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X" };
		return list < sizeof(labels) / sizeof(labels[0]) ? labels[list] : "";
	}

	bool SlotActed(size_t list, size_t idx)
	{
		int cur = core->tbcManager.currentTurnBasedList;
		return static_cast<int>(list) < cur ||
			(static_cast<int>(list) == cur && static_cast<int>(idx) < core->tbcManager.currentTurnBasedSlot);
	}

	void TranslateLayout(TBCLaneLayout& layout, int dx)
	{
		layout.bar.x += dx;
		layout.roundCell.x += dx;
		for (auto& slot : layout.slots) {
			slot.picture.x += dx;
		}
		for (auto& post : layout.posts) {
			post.x += dx;
		}
		if (!layout.plate.size.IsInvalid()) {
			layout.plate.x += dx;
		}
	}

	// The layout with the current actor between the screen margins, with no scroll.
	TBCLaneLayout BuildSkinLayout(int screenWidth)
	{
		const LaneArt& art = Art();
		TBCLaneLayout layout;
		layout.skin = true;

		int roundW = std::max(ROUND_MIN_W, RoundTextWidth(art) + 2 * ROUND_PAD);
		int width = 2 * BAR_CAP_IN + 8 + roundW + POST_PITCH;
		size_t lists = InitiativeListCount();
		for (size_t list = 0; list < lists; list++) {
			if (list > 0) width += POST_PITCH;
			width += static_cast<int>(core->tbcManager.initiatives[list].size()) * SKIN_PITCH;
		}

		int x0 = screenWidth / 2 - width / 2;
		layout.bar = Region(x0, 0, width, BAR_HEIGHT);
		int x = x0 + BAR_CAP_IN + 4;
		layout.roundCell = Region(x, RECESS_TOP, roundW, RECESS_BOTTOM - RECESS_TOP);
		x += roundW;
		layout.posts.emplace_back(x, 0, POST_W, BAR_HEIGHT);
		x += POST_PITCH;

		int current = -1;
		for (size_t list = 0; list < lists; list++) {
			if (list > 0) {
				layout.posts.emplace_back(x, 0, POST_W, BAR_HEIGHT);
				x += POST_PITCH;
			}
			const auto& slots = core->tbcManager.initiatives[list];
			for (size_t idx = 0; idx < slots.size(); idx++, x += SKIN_PITCH) {
				Actor* actor = slots[idx].actor;
				if (!actor) continue;

				TBCLaneSlot slot;
				slot.list = static_cast<int>(list);
				slot.index = static_cast<int>(idx);
				slot.id = actor->GetGlobalID();
				slot.current = IsCurrentActorSlot(actor, list);
				slot.acted = !slot.current && SlotActed(list, idx);
				slot.delayed = slots[idx].delayCount > 0;
				int y = SKIN_SLOT_TOP + (slot.current ? SKIN_CURRENT_DROP : 0);
				slot.picture = Region(x + SKIN_PIC_IN, y, PORTRAIT_WIDTH, SLOT_HEIGHT);
				layout.slots.push_back(slot);
				if (slot.current) {
					current = static_cast<int>(layout.slots.size()) - 1;
					if (actor->IsPC()) {
						layout.plate = Region(slot.picture.x - 6, PLATE_TOP, PORTRAIT_WIDTH + 12, PLATE_H);
					}
				}
			}
		}

		// The current actor stays between the margins, as in the plain lane.
		if (current >= 0) {
			int margin = screenWidth / SCREEN_MARGIN_DIVISOR;
			int left = layout.slots[current].picture.x - FRAME_IN;
			int right = left + FRAME_W + 10;
			int dx = 0;
			if (left < margin) {
				dx = margin - left;
			} else if (right > screenWidth - margin) {
				dx = (screenWidth - margin) - right;
			}
			TranslateLayout(layout, dx);
		}
		return layout;
	}

	void DrawBar(const LaneArt& art, const Region& bar)
	{
		// The bar is two bands of the message window: rows 0-43 and rows 61-108.
		auto piece = [&art, &bar](int srcX, int w, int dstX) {
			Blit(art.bar, Region(srcX, 0, w, 44), Point(dstX, bar.y));
			Blit(art.bar, Region(srcX, 61, w, 48), Point(dstX, bar.y + 44));
		};
		int x1 = bar.x + bar.w;
		for (int x = bar.x + BAR_CAP; x < x1 - BAR_CAP; x += BAR_MID) {
			piece(100, std::min(BAR_MID, x1 - BAR_CAP - x), x);
		}
		piece(0, 8, bar.x);
		piece(44, 56, bar.x + 8);
		piece(700, 60, x1 - BAR_CAP);
		piece(796, 4, x1 - 4);
		// a soft shadow below the bar
		for (int i = 0; i < 4; i++) {
			Color shade(0, 0, 0, static_cast<uint8_t>(120 - 28 * i));
			VideoDriver->DrawRect(Region(bar.x + 2, bar.y + bar.h + i, bar.w - 4, 1), shade, true, BlitFlags::BLENDED);
		}
	}

	// A small tag of 16 x 18 or wider, made from the corners and the edges of the portrait frame.
	void DrawTag(const LaneArt& art, const Point& p, int w)
	{
		for (int x = 8; x < w - 8; x++) {
			Blit(art.frame, Region(20, 0, 1, 9), p + Point(x, 0));
			Blit(art.frame, Region(20, 64, 1, 9), p + Point(x, 9));
		}
		Blit(art.frame, Region(0, 0, 8, 9), p);
		Blit(art.frame, Region(43, 0, 8, 9), p + Point(w - 8, 0));
		Blit(art.frame, Region(0, 64, 8, 9), p + Point(0, 9));
		Blit(art.frame, Region(43, 64, 8, 9), p + Point(w - 8, 9));
	}

	void DrawPost(const LaneArt& art, const Region& post, const char* label)
	{
		Blit(art.rodLeft, Region(54, 88, 10, BAR_HEIGHT), post.origin);
		Blit(art.rodRight, Region(0, 88, 10, BAR_HEIGHT), post.origin + Point(10, 0));
		VideoDriver->DrawRect(Region(post.x + post.w, post.y + 2, 2, post.h - 4), Color(0, 0, 0, 100), true, BlitFlags::BLENDED);
		if (!label || !*label) return;

		String text = StringFromASCII(StringView(label));
		int tagW = std::max(16, art.small->StringSize(text).w + 8);
		int cx = post.x + post.w / 2;
		Point tag(cx - tagW / 2, post.y + 36);
		DrawTag(art, tag, tagW);
		Region ground(tag.x + 3, tag.y + 3, tagW - 6, 12);
		VideoDriver->DrawRect(ground, COLOR_TAG_GROUND, true, BlitFlags::BLENDED);
		art.small->Print(ground, text, IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE);
	}

	void DrawSlotFrame(const LaneArt& art, const Point& p)
	{
		Blit(art.frame, Region(0, 0, 23, 34), p);
		Blit(art.frame, Region(28, 0, 23, 34), p + Point(23, 0));
		Blit(art.frame, Region(0, 39, 23, 34), p + Point(0, 34));
		Blit(art.frame, Region(28, 39, 23, 34), p + Point(23, 34));
	}

	void DrawGoldFrame(const Region& pic)
	{
		Region gold(pic.x - 7, pic.y - 7, PORTRAIT_WIDTH + 14, SLOT_HEIGHT + 14);
		for (int i = 4; i >= 1; i--) {
			Region glow = gold;
			glow.ExpandAllSides(i);
			VideoDriver->DrawRect(glow, Color(255, 216, 96, static_cast<uint8_t>(110 - 22 * i)), false, BlitFlags::BLENDED);
		}
		Region edge = gold;
		edge.ExpandAllSides(1);
		VideoDriver->DrawRect(edge, COLOR_EDGE, false, BlitFlags::BLENDED);
		VideoDriver->DrawRect(gold, COLOR_GOLD, true, BlitFlags::BLENDED);
		int x1 = gold.x + gold.w - 1;
		int y1 = gold.y + gold.h - 1;
		VideoDriver->DrawLine(Point(gold.x, gold.y), Point(x1, gold.y), COLOR_GOLD_LIGHT, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(gold.x, gold.y), Point(gold.x, y1), COLOR_GOLD_LIGHT, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(gold.x, y1), Point(x1, y1), COLOR_GOLD_DARK, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(x1, gold.y), Point(x1, y1), COLOR_GOLD_DARK, BlitFlags::BLENDED);
	}

	void DrawHourglass(const LaneArt& art, const Region& pic)
	{
		Point tag(pic.x + 24, pic.y - 2);
		DrawTag(art, tag, 16);
		VideoDriver->DrawRect(Region(tag.x + 3, tag.y + 3, 10, 12), COLOR_TAG_GROUND, true, BlitFlags::BLENDED);
		int cx = tag.x + 8;
		int top = tag.y + 5;
		VideoDriver->DrawLine(Point(cx - 3, top), Point(cx + 3, top), COLOR_HOURGLASS, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(cx - 3, top + 8), Point(cx + 3, top + 8), COLOR_HOURGLASS, BlitFlags::BLENDED);
		for (int r = 1; r < 8; r++) {
			int hw = std::max(0, r < 4 ? 3 - r : r - 4);
			VideoDriver->DrawLine(Point(cx - hw, top + r), Point(cx + hw, top + r), COLOR_HOURGLASS, BlitFlags::BLENDED);
		}
	}

	void DrawJewel(const Point& c, const Color& color, bool lit)
	{
		FillDisc(c, 6.5f, COLOR_SOCKET);
		FillDisc(c, 4.5f, lit ? color : COLOR_JEWEL_USED);
		if (lit) {
			FillDisc(c, 1.6f, Color(255, 255, 255, 200), -1.6f, -1.6f);
		}
	}

	void DrawPlate(const LaneArt& art, const Region& plate, const InitiativeSlot& slot)
	{
		int x0 = plate.x;
		int x1 = plate.x + plate.w - 1;
		int y1 = plate.y + plate.h - 1;
		int body = plate.h - PLATE_CUT;
		// shadow, then the stone of the right side bar with cut corners at the bottom
		VideoDriver->DrawRect(Region(x0 + 3, plate.y + 3, plate.w, body), Color(0, 0, 0, 90), true, BlitFlags::BLENDED);
		Blit(art.rodRight, Region(10, 414, plate.w, body), Point(x0, plate.y));
		for (int r = 0; r < PLATE_CUT; r++) {
			int in = r + 1;
			Blit(art.rodRight, Region(10 + in, 414 + body + r, plate.w - 2 * in, 1), Point(x0 + in, plate.y + body + r));
		}
		std::vector<Point> outline = {
			Point(x0, plate.y), Point(x1, plate.y), Point(x1, plate.y + body), Point(x1 - PLATE_CUT, y1),
			Point(x0 + PLATE_CUT, y1), Point(x0, plate.y + body), Point(x0, plate.y)
		};
		VideoDriver->DrawLines(outline, COLOR_EDGE, BlitFlags::BLENDED);
		std::vector<Point> rim = {
			Point(x0 + 1, plate.y + 1), Point(x1 - 1, plate.y + 1), Point(x1 - 1, plate.y + body), Point(x1 - PLATE_CUT, y1 - 1),
			Point(x0 + PLATE_CUT, y1 - 1), Point(x0 + 1, plate.y + body), Point(x0 + 1, plate.y + 1)
		};
		VideoDriver->DrawLines(rim, COLOR_RIM, BlitFlags::BLENDED);

		// movement groove
		int gx = x0 + 6;
		int gy = plate.y + 8;
		VideoDriver->DrawRect(Region(gx, gy, PORTRAIT_WIDTH, 6), COLOR_GROOVE, true, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(gx, gy + 6), Point(gx + PORTRAIT_WIDTH - 1, gy + 6), COLOR_RIM, BlitFlags::BLENDED);
		float moves = std::min(1.0f, std::max(0.0f, slot.movesleft));
		int fill = static_cast<int>((PORTRAIT_WIDTH - 2) * moves + 0.5f);
		if (fill > 0) {
			VideoDriver->DrawRect(Region(gx + 1, gy + 1, fill, 4), COLOR_MOVE, true, BlitFlags::BLENDED);
			VideoDriver->DrawLine(Point(gx + 1, gy + 1), Point(gx + fill, gy + 1), COLOR_MOVE_LIGHT, BlitFlags::BLENDED);
		}

		// two jewels: action and free action. A dark jewel is used.
		int cy = gy + 14;
		int cx = gx + PORTRAIT_WIDTH / 2;
		DrawJewel(Point(cx - 8, cy), COLOR_JEWEL_ACTION, core->tbcManager.HasMainAction());
		DrawJewel(Point(cx + 8, cy), COLOR_JEWEL_FREE, slot.havefreeaction);
	}

	void DrawPicture(Actor* actor, const InitiativeSlot& initSlot, const Region& pic)
	{
		Region oldClip = VideoDriver->GetScreenClip();
		Region clip = pic.Intersect(oldClip);
		VideoDriver->SetScreenClip(&clip);
		if (initSlot.image) {
			Point imgPos = pic.origin;
			imgPos.x += (PORTRAIT_WIDTH - initSlot.image->Frame.w) / 2;
			imgPos.y += (SLOT_HEIGHT - initSlot.image->Frame.h) / 2;
			VideoDriver->BlitSprite(initSlot.image, imgPos);
		} else if (!(actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP))) {
			DrawLaneAnimation(actor, pic.origin);
		}
		VideoDriver->SetScreenClip(&oldClip);
	}

	void DrawSkinSlot(const LaneArt& art, const TBCLaneSlot& slot)
	{
		const InitiativeSlot& initSlot = core->tbcManager.initiatives[slot.list][slot.index];
		Actor* actor = initSlot.actor;
		const Region& pic = slot.picture;
		if (slot.current) {
			DrawGoldFrame(pic);
		}
		DrawSlotFrame(art, pic.origin - Point(FRAME_IN, FRAME_IN));
		DrawPicture(actor, initSlot, pic);

		Color team = actor->GetCircleColor();
		team.a = 217;
		VideoDriver->DrawRect(pic, team, false, BlitFlags::BLENDED);

		// damage: the same dark red part as in the plain lane
		int maxHP = actor->Modified[IE_MAXHITPOINTS];
		int currentHP = std::max(0, static_cast<int>(actor->Modified[IE_HITPOINTS]));
		if (maxHP > 0) {
			float hpPercent = static_cast<float>(currentHP) / static_cast<float>(maxHP);
			int damageHeight = static_cast<int>((SLOT_HEIGHT - 2) * (1.0f - hpPercent));
			if (damageHeight > 0) {
				Region damage(pic.x + 1, pic.y + 1 + static_cast<int>((SLOT_HEIGHT - 2) * hpPercent), pic.w - 2, damageHeight);
				VideoDriver->DrawRect(damage, COLOR_HP_DAMAGE, true, BlitFlags::BLENDED);
			}
		}

		if (slot.acted) {
			VideoDriver->DrawRect(Region(pic.x - FRAME_IN, pic.y - FRAME_IN, FRAME_W, FRAME_H), COLOR_ACTED, true, BlitFlags::BLENDED);
		}
		if (slot.delayed) {
			DrawHourglass(art, pic);
		}
	}

	bool SkinExceedsScreen(int screenWidth, const Region& bar)
	{
		int margin = screenWidth / SCREEN_MARGIN_DIVISOR;
		return !(bar.x > margin && bar.x + bar.w < screenWidth - margin);
	}

	void DrawSkin(GameControl* gc)
	{
		const LaneArt& art = Art();
		int screenWidth = core->config.Width;
		TBCLaneLayout layout = BuildSkinLayout(screenWidth);
		if (SkinExceedsScreen(screenWidth, layout.bar) && !layout.bar.PointInside(gc->ScreenMousePos())) {
			core->tbcManager.offsetPanelTurnBased = 0;
		}
		TranslateLayout(layout, ClampScrollOffset(screenWidth, layout.bar.w, layout.bar.x));

		DrawBar(art, layout.bar);
		DrawRound(art, layout.roundCell);
		for (size_t i = 0; i < layout.posts.size(); i++) {
			DrawPost(art, layout.posts[i], i == 0 ? nullptr : AttackLabel(i));
		}

		// F26: the lane draws no line between the slots. A route shows only in the turn of a party member.
		const TBCLaneSlot* current = nullptr;
		for (const auto& slot : layout.slots) {
			if (slot.current) {
				current = &slot;
				continue;
			}
			DrawSkinSlot(art, slot);
		}
		if (current) {
			const InitiativeSlot* curSlot = core->GetCurrentTurnBasedSlot();
			if (curSlot && !layout.plate.size.IsInvalid()) {
				DrawPlate(art, layout.plate, *curSlot);
			}
			DrawSkinSlot(art, *current);
		}
	}
}

TBCLaneLayout TBCPanelControl::CurrentLayout()
{
	if (!Art().ok) {
		return TBCLaneLayout();
	}
	int screenWidth = core->config.Width;
	TBCLaneLayout layout = BuildSkinLayout(screenWidth);
	TranslateLayout(layout, ClampedScrollOffset(screenWidth, layout.bar.w, layout.bar.x));
	return layout;
}

TBCPanelControl::TBCPanelControl(const Region& frame)
	: Control(frame)
{
	ControlType = IE_GUI_TBCPANEL;
}

void TBCPanelControl::DrawSelf(const Region& /*drawFrame*/, const Region& /*clip*/)
{
	if (!core->IsTurnBased() || core->tbcManager.pause_before_fight) {
		return;
	}

	GameControl* gc = core->GetGameControl();
	if (!gc) return;

	if (Art().ok) {
		DrawSkin(gc);
		return;
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollAndReset(screenWidth, totalWidth, xOffset, gc);

	for (size_t list = 0; list < InitiativeListCount(); list++) {
		int listSize = static_cast<int>(core->tbcManager.initiatives[list].size());

		if (list > 0) {
			Region separator(Point(xOffset - PANEL_PADDING - 6, PANEL_TOP - PANEL_PADDING + 15),
					 Size(2, 40));
			VideoDriver->DrawRect(separator, COLOR_PANEL_BORDER, true, BlitFlags::BLENDED);
		}

		Region listBorder(Point(xOffset - PANEL_PADDING, PANEL_TOP - PANEL_PADDING),
				  Size(listSize * SLOT_WIDTH + PANEL_PADDING, SLOT_HEIGHT + PANEL_PADDING * 2));
		VideoDriver->DrawRect(listBorder, COLOR_PANEL_BORDER, false, BlitFlags::BLENDED);

		for (size_t idx = 0; idx < core->tbcManager.initiatives[list].size(); idx++) {
			Actor* actor = core->tbcManager.initiatives[list][idx].actor;
			if (!actor) continue;

			bool isCurrentActor = IsCurrentActorSlot(actor, list);
			bool isAlive = !(actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP));

			int slotX = SlotX(xOffset, idx);
			int slotY = SlotY(isCurrentActor);
			Point slotPos(slotX, slotY);
			Region slotRegion(slotPos, Size(PORTRAIT_WIDTH, SLOT_HEIGHT));

			Region oldClip = VideoDriver->GetScreenClip();
			VideoDriver->SetScreenClip(&slotRegion);

			const auto& initSlot = core->tbcManager.initiatives[list][idx];

			if (initSlot.image) {
				int imgWidth = initSlot.image->Frame.w;
				int imgHeight = initSlot.image->Frame.h;

				Point imgPos = slotPos;
				imgPos.x += (PORTRAIT_WIDTH - imgWidth) / 2;
				imgPos.y += (SLOT_HEIGHT - imgHeight) / 2;

				VideoDriver->DrawRect(slotRegion, COLOR_BLACK, true, BlitFlags::BLENDED);
				VideoDriver->BlitSprite(initSlot.image, imgPos);
			} else if (isAlive && !actor->GetCurrentStanceAnim().empty()) {
				VideoDriver->DrawRect(slotRegion, COLOR_SLOT_BG, true, BlitFlags::BLENDED);
				DrawLaneAnimation(actor, slotPos);
			}

			VideoDriver->SetScreenClip(&oldClip);

			Color borderColor = actor->GetCircleColor();
			VideoDriver->DrawRect(slotRegion, borderColor, false, BlitFlags::BLENDED);

			if (isCurrentActor && actor->IsPC()) {
				// currentTurnBasedActor is a cached pointer; the slot it names can still be
				// gone after a dead-slot erase, so resolve it once and tolerate null.
				const InitiativeSlot* curSlot = core->GetCurrentTurnBasedSlot();
				if (!curSlot) {
					continue;
				}
				float movesLeft = std::min(1.0f, std::max(0.0f, curSlot->movesleft));
				int moveBarWidth = static_cast<int>(PORTRAIT_WIDTH * movesLeft);
				Region moveRect(slotX, slotY - STATUS_INDICATOR_OFFSET, moveBarWidth, STATUS_INDICATOR_SIZE);
				VideoDriver->DrawRect(moveRect, COLOR_MOVEMENT, true, BlitFlags::BLENDED);

				int totalSquaresWidth = STATUS_INDICATOR_SIZE * 2 + 2;
				int squaresStartX = slotX + (SLOT_WIDTH - totalSquaresWidth) / 2;
				int squaresY = slotY + SLOT_HEIGHT + STATUS_INDICATOR_OFFSET - STATUS_INDICATOR_SIZE;

				bool hasAction = core->tbcManager.HasMainAction();
				Region actionRect(squaresStartX - 1, squaresY, STATUS_INDICATOR_SIZE, STATUS_INDICATOR_SIZE);
				VideoDriver->DrawRect(actionRect, COLOR_ACTION_AVAILABLE, hasAction, BlitFlags::BLENDED);

				bool hasFreeAction = curSlot->havefreeaction;
				Region freeActionRect(squaresStartX + STATUS_INDICATOR_SIZE + 2, squaresY,
						      STATUS_INDICATOR_SIZE, STATUS_INDICATOR_SIZE);
				VideoDriver->DrawRect(freeActionRect, COLOR_FREE_ACTION, hasFreeAction, BlitFlags::BLENDED);
			}

			int maxHP = actor->Modified[IE_MAXHITPOINTS];
			int currentHP = std::max(0, static_cast<int>(actor->Modified[IE_HITPOINTS]));

			if (maxHP > 0) {
				float hpPercent = static_cast<float>(currentHP) / static_cast<float>(maxHP);
				float damagePercent = 1.0f - hpPercent;

				int damageHeight = static_cast<int>((SLOT_HEIGHT - 2) * damagePercent);
				// At full health the overlay has zero height; a zero-height Region trips
				// an assert() in the SDL 1.2 backend, so never hand one to the driver.
				if (damageHeight > 0) {
					Region damageOverlay(slotRegion.x + 1,
							     slotRegion.y + 1 + static_cast<int>((SLOT_HEIGHT - 2) * hpPercent),
							     slotRegion.w - 2,
							     damageHeight);
					VideoDriver->DrawRect(damageOverlay, COLOR_HP_DAMAGE, true, BlitFlags::BLENDED);
				}
			}
		}

		xOffset += listSize * SLOT_WIDTH + LIST_SEPARATOR;
	}
}

// A click on a slot moves the view to the actor of the slot.
static void MoveViewToActor(const Actor* actor)
{
	GameControl* gc = core->GetGameControl();
	const Game* game = core->GetGame();
	if (!gc || !game || !actor || actor->GetCurrentArea() != game->GetCurrentArea()) return;
	gc->MoveViewportTo(actor->Pos, true);
}

bool TBCPanelControl::OnMouseDown(const MouseEvent& me, unsigned short /*mod*/)
{
	mouseDownConsumed = false;

	if (!core->IsTurnBased() || core->tbcManager.pause_before_fight) {
		return false;
	}

	GameControl* gc = core->GetGameControl();
	if (!gc) return false;

	if (Art().ok) {
		TBCLaneLayout layout = CurrentLayout();
		// A click on the bar or on the plate does not go to the map below.
		bool onLane = layout.bar.PointInside(me.Pos()) ||
			(!layout.plate.size.IsInvalid() && layout.plate.PointInside(me.Pos()));
		if (me.button != GEM_MB_ACTION) {
			mouseDownConsumed = onLane;
			return onLane;
		}
		for (const auto& slot : layout.slots) {
			Region frame = slot.picture;
			frame.ExpandAllSides(FRAME_IN);
			if (!frame.PointInside(me.Pos())) continue;

			Actor* actor = core->tbcManager.initiatives[slot.list][slot.index].actor;
			ScriptEngine::FunctionParameters params;
			params.push_back(ScriptEngine::Parameter((long) actor->GetGlobalID()));
			params.push_back(ScriptEngine::Parameter(slot.current));
			params.push_back(ScriptEngine::Parameter(actor->InParty));
			core->GetGUIScriptEngine()->RunFunction("TBCPanel", "OnPanelClick", params);
			MoveViewToActor(actor);
			mouseDownConsumed = true;
			return true;
		}
		mouseDownConsumed = onLane;
		return onLane;
	}

	if (me.button != GEM_MB_ACTION) {
		return false;
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollOffset(screenWidth, totalWidth, xOffset);

	for (size_t list = 0; list < InitiativeListCount(); list++) {
		for (size_t idx = 0; idx < core->tbcManager.initiatives[list].size(); idx++) {
			Actor* actor = core->tbcManager.initiatives[list][idx].actor;
			if (!actor) continue;

			int slotX = SlotX(xOffset, idx);
			int slotY = SlotY(IsCurrentActorSlot(actor, list));
			Region slotRegion(Point(slotX, slotY), Size(PORTRAIT_WIDTH, SLOT_HEIGHT));

			if (slotRegion.PointInside(me.Pos())) {
				// Dispatch actor click to Python handler (action/target logic).
				ScriptEngine::FunctionParameters params;
				params.push_back(ScriptEngine::Parameter((long) actor->GetGlobalID()));
				params.push_back(ScriptEngine::Parameter(IsCurrentActorSlot(actor, list)));
				params.push_back(ScriptEngine::Parameter(actor->InParty));
				core->GetGUIScriptEngine()->RunFunction("TBCPanel", "OnPanelClick", params);
				MoveViewToActor(actor);
				mouseDownConsumed = true;
				return true; // consume the click so GameControl doesn't also act on the map
			}
		}
		xOffset += static_cast<int>(core->tbcManager.initiatives[list].size()) * SLOT_WIDTH + LIST_SEPARATOR;
	}

	// Click outside any slot: let GameControl handle it (normal map interaction).
	return false;
}

bool TBCPanelControl::OnMouseUp(const MouseEvent& /*me*/, unsigned short /*mod*/)
{
	const bool consumed = mouseDownConsumed;
	mouseDownConsumed = false;
	return consumed && core->IsTurnBased() && !core->tbcManager.pause_before_fight;
}

bool TBCPanelControl::OnTouchDown(const TouchEvent& /*te*/, unsigned short /*mod*/)
{
	return false;
}

bool TBCPanelControl::OnTouchUp(const TouchEvent& /*te*/, unsigned short /*mod*/)
{
	return false;
}

bool TBCPanelControl::OnMouseWheelScroll(const Point& delta)
{
	if (!core->IsTurnBased() || core->tbcManager.pause_before_fight) {
		return false;
	}

	GameControl* gc = core->GetGameControl();
	if (!gc) return false;

	int screenWidth = core->config.Width;
	if (Art().ok) {
		Region bar = BuildSkinLayout(screenWidth).bar;
		if (!SkinExceedsScreen(screenWidth, bar) || !bar.PointInside(gc->ScreenMousePos())) {
			return false;
		}
		core->GetGUIScriptEngine()->RunFunction("TBCPanel", "OnPanelMouseWheelScroll", delta);
		return true;
	}

	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);

	int screenMargin = screenWidth / SCREEN_MARGIN_DIVISOR;
	Region panelBounds(Point(xOffset - PANEL_PADDING, PANEL_TOP - PANEL_PADDING),
			   Size(totalWidth, SLOT_HEIGHT + PANEL_PADDING * 2));
	bool panelExceedsScreen = !(panelBounds.x > screenMargin &&
				    panelBounds.x + panelBounds.w < screenWidth - screenMargin);
	if (!panelExceedsScreen || !panelBounds.PointInside(gc->ScreenMousePos())) {
		return false;
	}

	// Dispatch scroll to Python handler (offset adjustment).
	core->GetGUIScriptEngine()->RunFunction("TBCPanel", "OnPanelMouseWheelScroll", delta);
	return true;
}

bool TBCPanelControl::IsAnimated() const
{
	return core->IsTurnBased() && !core->tbcManager.pause_before_fight;
}

bool TBCPanelControl::CanLockFocus() const
{
	return false;
}

bool TBCPanelControl::HitTest(const Point& p) const
{
	if (!Control::HitTest(p) || !core->IsTurnBased() || core->tbcManager.pause_before_fight) {
		return false;
	}

	// The frame covers the full width of the top of the screen. Outside the lane, the map must
	// get the mouse: the cursor and the tooltip of a creature come from the map.
	Point pos = ConvertPointToScreen(p);
	if (Art().ok) {
		TBCLaneLayout layout = CurrentLayout();
		if (layout.bar.PointInside(pos)) return true;
		if (!layout.plate.size.IsInvalid() && layout.plate.PointInside(pos)) return true;
		for (const auto& slot : layout.slots) {
			Region frame = slot.picture;
			frame.ExpandAllSides(FRAME_IN);
			if (frame.PointInside(pos)) return true;
		}
		return false;
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollOffset(screenWidth, totalWidth, xOffset);
	int top = PANEL_TOP - PANEL_PADDING;
	int bottom = SlotY(true) + SLOT_HEIGHT + STATUS_INDICATOR_OFFSET + PANEL_PADDING;
	Region lane(Point(xOffset - PANEL_PADDING, top), Size(totalWidth + PANEL_PADDING, bottom - top));
	return lane.PointInside(pos);
}

String TBCPanelControl::TooltipText() const
{
	GameControl* gc = core->GetGameControl();
	if (!gc) return View::TooltipText();
	if (!core->IsTurnBased() || core->tbcManager.pause_before_fight) {
		return gc->TooltipText();
	}

	Point pos = gc->ScreenMousePos();
	if (Art().ok) {
		TBCLaneLayout layout = CurrentLayout();
		for (const auto& slot : layout.slots) {
			Region frame = slot.picture;
			frame.ExpandAllSides(FRAME_IN);
			if (frame.PointInside(pos)) {
				return GameControl::ActorTooltipText(core->tbcManager.initiatives[slot.list][slot.index].actor);
			}
		}
		// The bar and the plate cover the map: no map tooltip there.
		if (layout.bar.PointInside(pos) || (!layout.plate.size.IsInvalid() && layout.plate.PointInside(pos))) {
			return String();
		}
		return gc->TooltipText();
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollOffset(screenWidth, totalWidth, xOffset);
	for (size_t list = 0; list < InitiativeListCount(); list++) {
		for (size_t idx = 0; idx < core->tbcManager.initiatives[list].size(); idx++) {
			Actor* actor = core->tbcManager.initiatives[list][idx].actor;
			if (!actor) continue;
			Region slotRegion(Point(SlotX(xOffset, idx), SlotY(IsCurrentActorSlot(actor, list))), Size(PORTRAIT_WIDTH, SLOT_HEIGHT));
			if (slotRegion.PointInside(pos)) {
				return GameControl::ActorTooltipText(actor);
			}
		}
		xOffset += static_cast<int>(core->tbcManager.initiatives[list].size()) * SLOT_WIDTH + LIST_SEPARATOR;
	}
	return gc->TooltipText();
}
}
