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

#include "CharAnimations.h"
#include "Game.h"
#include "GameControl.h"
#include "GameData.h"
#include "ImageMgr.h"
#include "Interface.h"
#include "Palette.h"
#include "ScriptEngine.h"
#include "Spell.h"
#include "Sprite2D.h"
#include "SpritePainter.h"
#include "TurnBasedCombatManager.h"

#include "GUI/TextSystem/Font.h"
#include "Scriptable/Actor.h"
#include "Strings/StringConversion.h"
#include "Strings/Translation.h"
#include "Tactics/Awareness.h"
#include "Video/Video.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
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
	// A dead party member: the same tint as its portrait at the side of the screen (B59)
	const Color COLOR_DEAD_TINT(64, 64, 64, 255);
	// The middle of the picture behind an animation (B511)
	const Color COLOR_ANIMATION_GROUND(100, 112, 124, 230);
	// Each damage shows: the red part has at least this part of the picture height (1/8)
	constexpr int MIN_DAMAGE_DIVISOR = 8;

	// The height of the red part of a picture with this height. 0 if the actor has no damage.
	int DamageHeight(const Actor* actor, int height)
	{
		int maxHP = actor->Modified[IE_MAXHITPOINTS];
		int currentHP = std::max(0, static_cast<int>(actor->Modified[IE_HITPOINTS]));
		if (maxHP <= 0 || currentHP >= maxHP) {
			return 0;
		}
		float damagePercent = 1.0f - static_cast<float>(currentHP) / static_cast<float>(maxHP);
		int damageHeight = static_cast<int>(height * damagePercent);
		return std::max(damageHeight, height / MIN_DAMAGE_DIVISOR);
	}

	// F88: the icon of the spell has the size of the icons of the states font.
	constexpr int STATE_ICON_SIZE = 13;
	constexpr int STATE_ICON_COLUMNS = 3;
	constexpr int STATE_ICON_ROWS = 5; // the rows that a portrait at the side of the screen can show
	const Color COLOR_SPELL_ICON_GROUND(36, 28, 20, 255);
	// the character of the status "Casting" in the states font (PI_CASTING in Actor.cpp)
	constexpr char16_t CASTING_ICON_CHR = 180 + 66;

	// Makes the icon of a spell smaller, on a dark ground. The empty edges of the picture do not show.
	Holder<Sprite2D> MakeSpellIcon(const Sprite2D* sprite, const int size)
	{
		constexpr int samples = 8; // in each direction, for each pixel
		int w = sprite->Frame.w;
		int h = sprite->Frame.h;
		std::vector<Color> src;
		src.reserve(w * h);
		int x0 = w;
		int y0 = h;
		int x1 = -1;
		int y1 = -1;
		Sprite2D::Iterator it = sprite->GetIterator();
		for (int i = 0; i < w * h; ++i, ++it) {
			Color c = it.ReadRGBA();
			src.push_back(c);
			if (c.a < 128) continue;
			x0 = std::min(x0, i % w);
			x1 = std::max(x1, i % w);
			y0 = std::min(y0, i / w);
			y1 = std::max(y1, i / w);
		}
		if (x1 < 0) return nullptr;

		// the visible part is in the middle of the icon and keeps its proportions
		float scale = static_cast<float>(std::max(x1 - x0, y1 - y0) + 1) / size;
		float left = (x0 + x1 + 1 - size * scale) / 2.0f;
		float top = (y0 + y1 + 1 - size * scale) / 2.0f;
		uint32_t* pixels = static_cast<uint32_t*>(malloc(size * size * 4));
		for (int y = 0; y < size; y++) {
			for (int x = 0; x < size; x++) {
				uint32_t r = 0;
				uint32_t g = 0;
				uint32_t b = 0;
				for (int s = 0; s < samples * samples; s++) {
					int sx = static_cast<int>(std::floor(left + (x + (s % samples + 0.5f) / samples) * scale));
					int sy = static_cast<int>(std::floor(top + (y + (s / samples + 0.5f) / samples) * scale));
					bool inside = sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1;
					Color c = inside ? src[sy * w + sx] : COLOR_SPELL_ICON_GROUND;
					if (c.a < 128) c = COLOR_SPELL_ICON_GROUND;
					r += c.r;
					g += c.g;
					b += c.b;
				}
				constexpr uint32_t count = samples * samples;
				pixels[y * size + x] = (r / count) | ((g / count) << 8) | ((b / count) << 16) | 0xff000000;
			}
		}
		static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
		return VideoDriver->CreateSprite(Region(0, 0, size, size), pixels, fmt);
	}

	// B138: the status icons at the lower left corner of a lane picture. The rows are the same as on the
	// portrait at the side of the screen (SetIcons in PortraitWindow.py).
	// F181: a creature that is not in the party has only the icons of the effects that the party knows.
	void DrawStatusIcons(const Actor* actor, const Region& pic)
	{
		if (!actor) return;
		Holder<Font> states = core->GetFont(ResRef("STATES2"));
		if (!states) return;

		String icons;
		for (char icon : actor->GetStateString()) {
			icons.push_back(static_cast<unsigned char>(icon));
		}
		if (icons.empty()) return;

		size_t count = icons.length();
		// F88: the icon of the spell is the last icon, next to the casting icon
		Holder<Sprite2D> spellIcon;
		size_t casting = icons.find(CASTING_ICON_CHR);
		// the party does not know which spell another creature casts (B359)
		if (actor->InParty && casting != String::npos) {
			spellIcon = TBCPanelControl::CastingSpellIcon(actor);
		}
		if (spellIcon) {
			icons.erase(casting, 1);
			icons.push_back(CASTING_ICON_CHR);
			count++;
		}

		// only the top row can have fewer icons
		size_t topRow = count % STATE_ICON_COLUMNS;
		String text;
		for (size_t i = 0; i < icons.length(); i++) {
			if (i > 0 && i % STATE_ICON_COLUMNS == topRow) {
				text.push_back(u'\n');
			}
			text.push_back(icons[i]);
		}
		// Three icons are 1 pixel wider than the picture.
		Size area(STATE_ICON_COLUMNS * STATE_ICON_SIZE, STATE_ICON_ROWS * STATE_ICON_SIZE);
		int bottom = pic.y + pic.h;
		states->Print(Region(Point(pic.x, bottom - area.h), area), text, IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_BOTTOM);
		if (spellIcon) {
			int column = static_cast<int>(std::min<size_t>(count, STATE_ICON_COLUMNS)) - 1;
			VideoDriver->BlitSprite(spellIcon, Point(pic.x + column * STATE_ICON_SIZE, bottom - STATE_ICON_SIZE));
		}
	}

	// The slots of a list that the lane shows. An invisible enemy has no picture (docs/RULES.md, B119).
	std::vector<size_t> ShownSlots(size_t list)
	{
		std::vector<size_t> shown;
		const auto& slots = core->tbcManager.initiatives[list];
		for (size_t idx = 0; idx < slots.size(); idx++) {
			// An enemy that the party did not see yet takes its turns, but the lane does not show it
			if (slots[idx].actor && !TurnBasedCombatManager::IsHidden(slots[idx].actor) && Tactics::SeenByParty(slots[idx].actor)) {
				shown.push_back(idx);
			}
		}
		return shown;
	}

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

	constexpr int MAX_MARK_PIXELS = 4; // a mark on the ground has at most this number of pixels
	constexpr int MIN_MARK_GAP = 16; // the body is more than this number of rows above the mark

	// Adds the box of the visible pixels of a frame to box. The box is relative to the anchor point.
	// The palette is the palette of the animation part (the colours of the actor). Transparent pixels,
	// the shadow (palette index 1) and dark pixels (outline) are not visible.
	// A few pixels far below the body are also not visible: the Wizard Eye has a mark on the ground (B469).
	bool AddVisibleBox(const Holder<Sprite2D>& sprite, const Holder<Palette>& partPalette, Region& box, bool hasBox)
	{
		const Region& frame = sprite->Frame;
		const PixelFormat& format = sprite->Format();
		Holder<Palette> palette = partPalette ? partPalette : format.palette;
		bool indexed = format.Bpp == 1 && palette;
		struct Row {
			int count = 0;
			int x0 = 0;
			int x1 = 0;
		};
		std::vector<Row> rows(frame.h);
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
			Row& row = rows[pos.y];
			row.x0 = row.count ? std::min(row.x0, pos.x) : pos.x;
			row.x1 = row.count ? std::max(row.x1, pos.x) : pos.x;
			row.count++;
		}

		int x0 = frame.w;
		int y0 = frame.h;
		int x1 = -1;
		int y1 = -1;
		int marks = 0; // the number of visible pixels below row y
		for (int y = frame.h - 1; y >= 0; --y) {
			const Row& row = rows[y];
			if (!row.count) continue;
			if (y1 >= 0 && marks <= MAX_MARK_PIXELS && y0 - y > MIN_MARK_GAP) {
				x0 = frame.w;
				x1 = -1;
				y1 = -1;
			}
			x0 = std::min(x0, row.x0);
			x1 = std::max(x1, row.x1);
			y0 = y;
			y1 = std::max(y1, y);
			marks += row.count;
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

	// The ground behind an animation. It is light in the middle, so a dark creature shows clearly (B511).
	const Holder<Sprite2D>& AnimationGround()
	{
		static auto* ground = new Holder<Sprite2D>();
		if (*ground) return *ground;

		const Color& color = COLOR_ANIMATION_GROUND;
		auto* pixels = static_cast<uint32_t*>(malloc(size_t(PORTRAIT_WIDTH) * SLOT_HEIGHT * 4));
		for (int y = 0; y < SLOT_HEIGHT; y++) {
			for (int x = 0; x < PORTRAIT_WIDTH; x++) {
				// from -1 to 1
				const float dx = (2 * x + 1) / static_cast<float>(PORTRAIT_WIDTH) - 1.0f;
				const float dy = (2 * y + 1) / static_cast<float>(SLOT_HEIGHT) - 1.0f;
				const float light = 1.0f - 0.7f * std::min(1.0f, dx * dx * dx * dx + dy * dy);
				const uint32_t alpha = static_cast<uint32_t>(color.a * light);
				pixels[y * PORTRAIT_WIDTH + x] = color.r | (uint32_t(color.g) << 8) | (uint32_t(color.b) << 16) | (alpha << 24);
			}
		}
		static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
		*ground = VideoDriver->CreateSprite(Region(0, 0, PORTRAIT_WIDTH, SLOT_HEIGHT), pixels, fmt);
		return *ground;
	}

	// The share of the visible pixels of a frame that the picture shows, in percent. box: the visible box of the frame
	int ShownShare(const CharAnimations::PartAnim& parts, const Region& box)
	{
		const int left = (PORTRAIT_WIDTH - box.w) / 2 - box.x;
		const int top = std::max(4, (SLOT_HEIGHT - box.h) / 2) - box.y;
		int shown = 0;
		int all = 0;
		for (const auto& part : parts) {
			Holder<Sprite2D> sprite = part && part->GetFrameCount() ? part->GetFrame(0) : nullptr;
			if (!sprite) continue;
			const Region& frame = sprite->Frame;
			const bool indexed = sprite->GetPalette() != nullptr;
			Sprite2D::Iterator it = static_cast<const Sprite2D&>(*sprite).GetIterator();
			for (int i = 0; i < frame.w * frame.h; ++i, ++it) {
				const Color c = it.ReadRGBA();
				if (c.a < 128 || c.r + c.g + c.b < 48 || (indexed && *it == 1)) continue;
				const Point p(i % frame.w - frame.x + left, i / frame.w - frame.y + top);
				all++;
				if (p.x >= 0 && p.y >= 0 && p.x < PORTRAIT_WIDTH && p.y < SLOT_HEIGHT) shown++;
			}
		}
		return all ? shown * 100 / all : 100;
	}

	// B680: the picture cannot show the head of a long animal, or of a dragon, in the size of the area.
	// The head of an upright creature is at the top of its box, in the middle: the picture shows it.
	bool IsLargeAnimal(unsigned int animID)
	{
		static std::unordered_map<unsigned int, bool> known;
		auto it = known.find(animID);
		if (it != known.end()) return it->second;

		constexpr int LONG_SHARE = 70;
		constexpr int HUGE_SHARE = 20;
		int share = 100;
		bool isLong = false;
		CharAnimations anims(animID, 0);
		for (int face = 0; face < MAX_ORIENT; face += 2) {
			const auto* parts = anims.GetAnimation(IE_ANI_AWAKE, static_cast<orient_t>(face));
			if (!parts) break;
			Region box;
			bool hasBox = false;
			for (const auto& part : *parts) {
				Holder<Sprite2D> sprite = part && part->GetFrameCount() ? part->GetFrame(0) : nullptr;
				if (sprite) hasBox = AddVisibleBox(sprite, nullptr, box, hasBox);
			}
			if (!hasBox) continue;
			share = std::min(share, ShownShare(*parts, box));
			isLong = isLong || box.w * 10 >= box.h * 11;
		}
		return known[animID] = share < HUGE_SHARE || (isLong && share < LONG_SHARE);
	}

	using AnimationParts = std::vector<std::pair<Holder<Animation>, Holder<Palette>>>;

	// The box of the visible pixels of all the frames of a large animal. Each stance and orientation has its own animation.
	// The size and the place of its picture stay the same in a stance.
	Region LargeBox(const AnimationParts& anim, const Region& frame)
	{
		constexpr size_t MAX_BOXES = 64;
		// never freed: the video driver stops first
		static auto& boxes = *new std::unordered_map<const Animation*, std::pair<Holder<Animation>, Region>>();
		auto it = boxes.find(anim[0].first.get());
		if (it == boxes.end()) {
			Region box = frame;
			for (const auto& part : anim) {
				if (!part.first) continue;
				for (size_t i = 0; i < part.first->GetFrameCount(); ++i) {
					Holder<Sprite2D> sprite = part.first->GetFrame(static_cast<Animation::index_t>(i));
					if (sprite) AddVisibleBox(sprite, part.second, box, true);
				}
			}
			if (boxes.size() >= MAX_BOXES) boxes.clear();
			it = boxes.emplace(anim[0].first.get(), std::make_pair(anim[0].first, box)).first;
		}
		it->second.second.ExpandToRegion(frame);
		return it->second.second;
	}

	// The current frame of a large animal, in the size of the picture. box: the part of the frame that the picture shows
	const Holder<Sprite2D>& SmallAnimation(const Actor* actor, const AnimationParts& anim, const Region& box, const Size& size)
	{
		struct Small {
			std::vector<std::pair<Holder<Sprite2D>, Hash>> frames; // with the version of the palette
			Region box;
			Holder<Sprite2D> picture;
		};
		// never freed: the video driver stops first
		static auto& cache = *new std::unordered_map<ieDword, Small>();

		std::vector<std::pair<Holder<Sprite2D>, Hash>> frames;
		for (const auto& part : anim) {
			Holder<Sprite2D> sprite = part.first ? part.first->CurrentFrame() : nullptr;
			if (sprite) frames.emplace_back(sprite, part.second ? part.second->GetVersion() : 0);
		}
		Small& small = cache[actor->GetGlobalID()];
		if (small.picture && small.box == box && small.frames == frames) return small.picture;

		// one picture of all the parts
		std::vector<Color> pixels(size_t(box.w) * box.h, Color(0, 0, 0, 0));
		for (const auto& part : anim) {
			Holder<Sprite2D> sprite = part.first ? part.first->CurrentFrame() : nullptr;
			if (!sprite) continue;
			if (part.second && sprite->GetPalette()) {
				sprite = sprite->copy();
				sprite->SetPalette(part.second);
			}
			const Region& frame = sprite->Frame;
			Sprite2D::Iterator it = static_cast<const Sprite2D&>(*sprite).GetIterator();
			for (int i = 0; i < frame.w * frame.h; ++i, ++it) {
				const Point p(i % frame.w - frame.x - box.x, i / frame.w - frame.y - box.y);
				if (p.x < 0 || p.y < 0 || p.x >= box.w || p.y >= box.h) continue;
				const Color c = it.ReadRGBA();
				Color& old = pixels[size_t(p.y) * box.w + p.x];
				if (c.a > old.a) old = c; // the body hides the shadow
			}
		}
		auto* data = static_cast<uint32_t*>(malloc(pixels.size() * 4));
		for (size_t i = 0; i < pixels.size(); ++i) {
			const Color& c = pixels[i];
			data[i] = c.r | (uint32_t(c.g) << 8) | (uint32_t(c.b) << 16) | (uint32_t(c.a) << 24);
		}
		static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
		Holder<Sprite2D> full = VideoDriver->CreateSprite(Region(Point(), box.size), data, fmt);

		SpritePainter painter(size);
		painter.Scale(full, full->Frame, Region(Point(), size));
		small.frames = std::move(frames);
		small.box = box;
		small.picture = painter.Make();
		return small.picture;
	}

	// Draws the animation of an actor that has no portrait.
	// Rest stances (stand, walk): the box of all the rest frames is in the horizontal middle of the
	// picture, and its top is 4 pixels below the top edge. A box that is lower than the picture is in
	// the vertical middle. The picture does not move between the frames.
	// Other stances (attack, damage, spell): the visible pixels of the current frame are in the
	// horizontal middle of the picture. Their top is not lower than the top of the rest box.
	// A large animal is smaller than in the area, so that the picture shows all of it, with the head (B680).
	void DrawLaneAnimation(Actor* actor, const Point& pic)
	{
		const auto anim = actor->GetCurrentStanceAnim();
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

		const unsigned int animID = actor->GetAnims() ? actor->GetAnims()->GetAnimationID() : 0;
		if (animID && !frame.size.IsInvalid() && IsLargeAnimal(animID)) {
			const Region whole = LargeBox(anim, frame);
			// The frame of the slot covers 3 pixels at the left and right. 1 more pixel stays free there.
			const float scale = std::min({ 1.0F, (PORTRAIT_WIDTH - 8.0F) / whole.w, (SLOT_HEIGHT - 8.0F) / whole.h });
			const Size size(std::max(1, static_cast<int>(whole.w * scale)), std::max(1, static_cast<int>(whole.h * scale)));
			const Point corner(pic.x + (PORTRAIT_WIDTH - size.w) / 2, pic.y + (SLOT_HEIGHT - size.h) / 2);
			VideoDriver->BlitSprite(AnimationGround(), pic);
			actor->Draw(Region(corner, size), COLOR_WHITE, COLOR_WHITE, BlitFlags::BLENDED, true, SmallAnimation(actor, anim, whole, size));
			return;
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

		int top = std::max(4, (SLOT_HEIGHT - box.h) / 2);
		Point anchor(pic.x + (PORTRAIT_WIDTH - box.w) / 2 - box.x, pic.y + top - box.y);
		if (!rest) {
			anchor.x = pic.x + (PORTRAIT_WIDTH - frame.w) / 2 - frame.x;
			anchor.y = pic.y + top - std::max(box.y, frame.y);
		}
		VideoDriver->BlitSprite(AnimationGround(), pic);
		actor->Draw(Region(anchor, Size(PORTRAIT_WIDTH, SLOT_HEIGHT)), COLOR_WHITE, COLOR_WHITE, BlitFlags::BLENDED, true);
	}

	// Steps 1-2: total width and the (current-actor-aware) centered offset,
	// without any scroll applied yet.
	void ComputeBaseLayout(int screenWidth, int& totalWidth, int& xOffset)
	{
		totalWidth = 0;
		for (size_t list = 0; list < TurnBasedCombatManager::MAX_ATTACK_LISTS; list++) {
			if (core->tbcManager.initiatives[list].empty()) break;
			totalWidth += static_cast<int>(ShownSlots(list).size()) * SLOT_WIDTH + LIST_SEPARATOR;
		}

		int screenMargin = screenWidth / SCREEN_MARGIN_DIVISOR;
		xOffset = screenWidth / 2 - totalWidth / 2;

		int testOffset = xOffset;
		for (size_t list = 0; list < TurnBasedCombatManager::MAX_ATTACK_LISTS; list++) {
			if (core->tbcManager.initiatives[list].empty()) break;

			const auto shown = ShownSlots(list);
			for (size_t pos = 0; pos < shown.size(); pos++) {
				const Actor* actor = core->tbcManager.initiatives[list][shown[pos]].actor;
				bool isCurrentActor = (actor == core->tbcManager.currentTurnBasedActor &&
						       core->tbcManager.currentTurnBasedList == static_cast<int>(list));
				if (isCurrentActor) {
					int actorPosX = testOffset + static_cast<int>(pos) * SLOT_WIDTH;
					if (actorPosX < screenMargin) {
						xOffset += screenMargin - actorPosX;
					} else if (actorPosX + SLOT_WIDTH + 10 > screenWidth - screenMargin) {
						xOffset -= (actorPosX + SLOT_WIDTH + 10) - (screenWidth - screenMargin);
					}
					break;
				}
			}
			testOffset += static_cast<int>(ShownSlots(list).size()) * SLOT_WIDTH + LIST_SEPARATOR;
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
	constexpr int SKIN_PITCH = 48; // slot frame and a gap of 2
	constexpr int SKIN_PIC_IN = 5; // the picture starts 5 pixels inside its pitch
	constexpr int SKIN_SLOT_TOP = 12;
	constexpr int SKIN_CURRENT_DROP = 8;
	constexpr int FRAME_IN = 4; // the slot frame is 4 pixels around the picture
	constexpr int FRAME_W = 46;
	constexpr int FRAME_H = 68;
	constexpr int POST_W = 20;
	constexpr int POST_PITCH = POST_W + 4;
	// F62: the round ring at the left end of the lane. The stone bar starts at the centre of the ring.
	constexpr int RING_D = 96; // the stone circle, 4 pixels lower than the bar
	constexpr int RING_R = RING_D / 2;
	constexpr float RING_GROUND_R = 38.0f; // the dark ground
	constexpr float RING_ROD_R = 46.0f; // the rod is from 38 to 46, then 2 pixels of stone
	constexpr int RING_PAD = 6; // space around the circle for the outline and the shadow
	constexpr int RING_SLOT_GAP = 6; // from the ring to the pitch of the first slot
	constexpr int RING_TEXT_GAP = 2; // the empty rows between "ROUND" and the number
	constexpr int RING_ROD_LEN = 264; // the length of the rod strip around the ring
	constexpr int PLATE_TOP = 84;
	constexpr int PLATE_H = 34;
	constexpr int PLATE_CUT = 6;
	// F51: the lane is not wider than 3/4 of the window. A wider lane gets arrow buttons.
	constexpr int MAX_WIDTH_NUM = 3;
	constexpr int MAX_WIDTH_DEN = 4;
	constexpr int ARROW_W = 30; // the column of an arrow button
	constexpr int ARROW_BTN_W = 24;
	constexpr int ARROW_BTN_H = 38;
	constexpr int RECESS_TOP = 5; // the dark recess of the bar
	constexpr int RECESS_BOTTOM = 80;
	constexpr int ARROW_TOP = 16;
	constexpr int HIDDEN_TOP = 58; // the number of hidden slots below an arrow
	constexpr int HIDDEN_H = 14;

	const Color COLOR_GOLD(224, 176, 64, 255);
	const Color COLOR_GOLD_LIGHT(255, 244, 192, 255);
	const Color COLOR_GOLD_DARK(138, 98, 24, 255);
	const Color COLOR_EDGE(12, 9, 6, 255);
	// the frame of a free attack (attack of opportunity), B70
	const Color COLOR_RED(200, 40, 32, 255);
	const Color COLOR_RED_LIGHT(255, 150, 120, 255);
	const Color COLOR_RED_DARK(110, 16, 12, 255);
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
	const Color COLOR_ARROW_OFF(0, 0, 0, 170);

	struct LaneArt {
		bool loaded = false;
		bool ok = false;
		Holder<Sprite2D> bar; // GUIWDMB8
		Holder<Sprite2D> rodLeft; // GUIWLSP8
		Holder<Sprite2D> rodRight; // GUIOLSP8
		Holder<Sprite2D> frame; // GUIRSPOR cycle 0 frame 0
		Holder<Sprite2D> arrows; // GUILSOP cycle 7 frame 0: the button "Save" with two arrows
		Holder<Font> big; // REALMS
		Holder<Font> small; // STONSML
		Holder<Font> round; // LANE, only in fontshd.2da
		Holder<Sprite2D> stone; // GUWBTP38, can be missing
		Holder<Palette> bigPalette; // the palette of REALMS
		Holder<Sprite2D> ring;
		Holder<Sprite2D> word;
		Region wordInk;
		Holder<Sprite2D> number;
		Region numberInk;
		int numberRound = -1;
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
			art->arrows = gamedata->GetBAMSprite(ResRef("GUILSOP"), 7, 0, true);
			art->big = core->GetFont(ResRef("REALMS"));
			art->small = core->GetFont(ResRef("STONSML"));
			art->round = core->GetFont(ResRef("LANE"));
			art->stone = LoadImage("GUWBTP38");
			if (!HasSize(art->stone, 67, 228)) {
				art->stone = nullptr;
			}
			Holder<Sprite2D> glyph = gamedata->GetBAMSprite(ResRef("REALMS"), 'R' - 1, 0, true);
			art->bigPalette = glyph ? glyph->GetPalette() : nullptr;
			art->ok = HasSize(art->bar, 800, 109) && HasSize(art->rodLeft, 64, 600) &&
				HasSize(art->rodRight, 64, 600) && HasSize(art->frame, 51, 73) &&
				HasSize(art->arrows, 57, ARROW_BTN_H) && art->big && art->small;
		}
		return *art;
	}

	void Blit(const Holder<Sprite2D>& spr, const Region& src, const Point& dst)
	{
		Region dest(dst + spr->Frame.origin, src.size);
		VideoDriver->BlitSprite(spr, src, dest, BlitFlags::BLENDED);
	}

	// The same disc as a picture with the pixels of the GUI. There are few colors and sizes.
	void FillSharpDisc(const Point& c, float r, const Color& color, float offX, float offY)
	{
		static auto* discs = new std::map<std::pair<int, uint32_t>, Holder<Sprite2D>>();
		const int density = VideoDriver->GuiDensity();
		const int half = static_cast<int>(std::ceil(r)) + 1;
		auto& disc = (*discs)[{ static_cast<int>(r * 100), color.Packed() }];
		if (!disc) {
			auto draw = [&](int scale) {
				constexpr int SAMPLES = 4;
				const int size = 2 * half * scale;
				auto* pixels = static_cast<uint32_t*>(malloc(size_t(size) * size * 4));
				for (int i = 0; i < size * size; ++i) {
					int inside = 0;
					for (int k = 0; k < SAMPLES * SAMPLES; ++k) {
						const float dx = (i % size + (k % SAMPLES + 0.5F) / SAMPLES) / scale - half;
						const float dy = (i / size + (k / SAMPLES + 0.5F) / SAMPLES) / scale - half;
						if (dx * dx + dy * dy <= r * r) inside++;
					}
					const uint32_t alpha = color.a * inside / (SAMPLES * SAMPLES);
					pixels[i] = color.r | (uint32_t(color.g) << 8) | (uint32_t(color.b) << 16) | (alpha << 24);
				}
				static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
				return VideoDriver->CreateSprite(Region(0, 0, size, size), pixels, fmt);
			};
			disc = draw(1);
			disc->SetEnlarged(draw(density));
		}
		// the center is in the middle of the pixel c
		VideoDriver->BlitGlyph(disc->EnlargedHolder(), c.x + 0.5F + offX - half, c.y + 0.5F + offY - half, 2 * half, 2 * half, ColorWhite);
	}

	// A round disc with smooth edges. The center is the middle of the pixel c plus the offset.
	// Each pixel gets the part of its 4 x 4 samples that are in the disc as alpha.
	void FillDisc(const Point& c, float r, const Color& color, float offX = 0.0f, float offY = 0.0f)
	{
		if (VideoDriver->GuiDensity() > 1) return FillSharpDisc(c, r, color, offX, offY);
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

	// ---- F62: the ring and its text. The engine makes them one time from the game art.

	// A colour with premultiplied alpha, 0 to 1.
	struct RGBAf {
		float r = 0.0f;
		float g = 0.0f;
		float b = 0.0f;
		float a = 0.0f;
	};

	struct Canvas {
		int w = 0;
		int h = 0;
		std::vector<RGBAf> px;

		Canvas(int width, int height)
			: w(width), h(height), px(static_cast<size_t>(width * height)) {}
		RGBAf& At(int x, int y) { return px[y * w + x]; }
		const RGBAf& At(int x, int y) const { return px[y * w + x]; }
	};

	// A part of a picture of the game, read one time. It can have more pixels.
	struct Texture {
		int factor = 1;
		int w = 0;
		int h = 0;
		std::vector<Color> px;

		Texture(const Holder<Sprite2D>& small, const Region& part)
		{
			const Sprite2D* spr = small->Enlarged();
			if (spr) {
				factor = spr->Frame.w / small->Frame.w;
			} else {
				spr = small.get();
			}
			const Region src(part.x * factor, part.y * factor, part.w * factor, part.h * factor);
			w = src.w;
			h = src.h;
			px.resize(static_cast<size_t>(w * h));
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					px[y * w + x] = spr->GetPixel(Point(src.x + x, src.y + y));
				}
			}
		}
		// a point in pixels of the small picture
		const Color& At(float px1, float py1) const
		{
			const int x = std::max(0, std::min(w - 1, static_cast<int>(std::floor(px1 * factor))));
			const int y = std::max(0, std::min(h - 1, static_cast<int>(std::floor(py1 * factor))));
			return px[y * w + x];
		}
	};

	float Clamp01(float v)
	{
		return std::max(0.0f, std::min(1.0f, v));
	}

	float SmoothStep(float e0, float e1, float v)
	{
		float t = Clamp01((v - e0) / (e1 - e0));
		return t * t * (3.0f - 2.0f * t);
	}

	// The blend mode "soft light": a is the picture, b the light.
	float SoftLight(float a, float b)
	{
		if (b <= 0.5f) {
			return a - (1.0f - 2.0f * b) * a * (1.0f - a);
		}
		float d = a <= 0.25f ? ((16.0f * a - 12.0f) * a + 4.0f) * a : std::sqrt(a);
		return a + (2.0f * b - 1.0f) * (d - a);
	}

	struct RGBf {
		float r;
		float g;
		float b;
	};

	RGBf ToRGB(const Color& c)
	{
		return { c.r / 255.0f, c.g / 255.0f, c.b / 255.0f };
	}

	// Puts the colour c with the alpha a over the colour dst.
	void Over(RGBAf& dst, const RGBf& c, float a)
	{
		dst.r = c.r * a + dst.r * (1.0f - a);
		dst.g = c.g * a + dst.g * (1.0f - a);
		dst.b = c.b * a + dst.b * (1.0f - a);
		dst.a = a + dst.a * (1.0f - a);
	}

	RGBf Scale(const RGBf& c, float f)
	{
		return { c.r * f, c.g * f, c.b * f };
	}

	// The ring of the round, as the draft "round 4 stronger": a disc of mottled stone (GUWBTP38), the rod
	// of the bar frame (GUIWDMB8 rows 97 to 104) bent into a ring with its bands at the diagonals, light
	// from the upper left, and the dark ground of the message window in the middle.
	class RingPainter {
	public:
		explicit RingPainter(const LaneArt& art)
			: rod(art.bar, Region(200, 97, 400, 8)), band(art.bar, Region(156, 97, 20, 8)), upper(art.bar, Region(200, 6, 102, 51)), lower(art.bar, Region(420, 6, 102, 51))
		{
			if (art.stone) {
				stoneLeft.reset(new Texture(art.stone, Region(7, 8, 60, 120)));
				stoneRight.reset(new Texture(art.stone, Region(7, 108, 60, 120)));
			}
		}

		// The colour at the point x, y. The centre of the ring is at 0, 0.
		RGBAf Sample(float x, float y) const
		{
			RGBAf out;
			const float r = static_cast<float>(RING_R);
			// the drop shadow of the stone (light from the upper left)
			float shadow = Clamp01((r + 2.0f - std::hypot(x - 1.5f, y - 2.6f)) / 4.0f);
			Over(out, { 0.0f, 0.0f, 0.0f }, 0.8f * shadow);
			float d = std::hypot(x, y);
			if (d >= r + 1.0f) return out;
			if (d >= r) {
				Over(out, ToRGB(Color(12, 9, 6, 255)), 1.0f); // the outline
				return out;
			}
			float nx = d > 0.0f ? x / d : 0.0f;
			float ny = d > 0.0f ? y / d : 0.0f;
			RGBf c;
			if (d >= RING_ROD_R) {
				c = Stone(x, y);
				// the bevel at the edge of the stone
				float edge = Clamp01(1.0f - (r - d) / 2.0f);
				float lit = -0.5f * nx - 0.866f * ny;
				if (lit > 0.0f) {
					float a = 0.45f * lit * edge;
					RGBf hi = ToRGB(Color(232, 216, 176, 255));
					c = { c.r + a * hi.r * (1.0f - c.r), c.g + a * hi.g * (1.0f - c.g), c.b + a * hi.b * (1.0f - c.b) };
				} else {
					c = Scale(c, 1.0f - 0.75f * -lit * edge);
				}
				// the shadow of the rod on the stone
				float rd = std::hypot(x - 0.5f, y - 0.87f);
				c = Scale(c, 1.0f - 0.7f * Clamp01((RING_ROD_R + 1.0f - rd) / 2.0f));
			} else {
				c = Rod(x, y, d);
			}
			// soft light: light at the upper left, dark at the lower right
			float t = 0.5f - (x + y) * 0.70711f / (RING_D * 1.41421f);
			c = { c.r + 0.8f * (SoftLight(c.r, t) - c.r), c.g + 0.8f * (SoftLight(c.g, t) - c.g),
			      c.b + 0.8f * (SoftLight(c.b, t) - c.b) };
			if (d < RING_GROUND_R) {
				c = Ground(x, y);
				// the inner shadow at the upper left edge
				float gd = std::hypot(x - 1.5f, y - 2.6f);
				c = Scale(c, 1.0f - 0.95f * SmoothStep(RING_GROUND_R - 2.5f, RING_GROUND_R + 2.5f, gd));
			}
			Over(out, c, 1.0f);
			return out;
		}

	private:
		Texture rod;
		Texture band;
		Texture upper;
		Texture lower;
		std::unique_ptr<Texture> stoneLeft;
		std::unique_ptr<Texture> stoneRight;

		RGBf Stone(float x, float y) const
		{
			if (!stoneLeft) return ToRGB(Color(90, 74, 52, 255));
			const float tx = x + 60.0f;
			const float ty = y + 60.0f;
			if (tx < 60.0f) return ToRGB(stoneLeft->At(tx, ty));
			return ToRGB(stoneRight->At(120.0f - tx, ty)); // mirrored
		}

		RGBf Rod(float x, float y, float d) const
		{
			// x = 0 of the strip is at the top, the strip goes counterclockwise
			float angle = std::atan2(-x, -y);
			if (angle < 0.0f) angle += 6.2831853f;
			const float sx = std::fmod(angle / 6.2831853f * RING_ROD_LEN, static_cast<float>(RING_ROD_LEN));
			const float row = d - RING_GROUND_R;
			for (int q = 0; q < 4; q++) {
				int start = (2 * q + 1) * RING_ROD_LEN / 8 - 10;
				if (sx >= start && sx < start + 20) {
					return ToRGB(band.At(sx - start, row));
				}
			}
			return ToRGB(rod.At(sx, row));
		}

		RGBf Ground(float x, float y) const
		{
			const float tx = x + 51.0f;
			const float ty = y + 51.0f;
			return ty < 51.0f ? ToRGB(upper.At(tx, ty)) : ToRGB(lower.At(tx, ty - 51.0f));
		}
	};

	Holder<Sprite2D> MakeSprite(const Canvas& canvas)
	{
		uint32_t* pixels = static_cast<uint32_t*>(malloc(canvas.w * canvas.h * 4));
		for (int i = 0; i < canvas.w * canvas.h; i++) {
			const RGBAf& p = canvas.px[i];
			float a = Clamp01(p.a);
			auto channel = [a](float v) {
				return static_cast<uint32_t>(a > 0.0f ? Clamp01(v / a) * 255.0f + 0.5f : 0.0f);
			};
			uint32_t alpha = static_cast<uint32_t>(a * 255.0f + 0.5f);
			pixels[i] = channel(p.r) | (channel(p.g) << 8) | (channel(p.b) << 16) | (alpha << 24);
		}
		static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
		return VideoDriver->CreateSprite(Region(0, 0, canvas.w, canvas.h), pixels, fmt);
	}

	// The ring with 4 x 4 samples for each pixel. The sprite has RING_PAD pixels around the circle.
	Holder<Sprite2D> MakeRing(const LaneArt& art, int scale)
	{
		RingPainter painter(art);
		int size = (RING_D + 2 * RING_PAD) * scale;
		Canvas canvas(size, size);
		for (int y = 0; y < size; y++) {
			for (int x = 0; x < size; x++) {
				RGBAf sum;
				for (int sy = 0; sy < 4; sy++) {
					for (int sx = 0; sx < 4; sx++) {
						RGBAf s = painter.Sample((x + (sx + 0.5f) / 4.0f) / scale - RING_PAD - RING_R,
									 (y + (sy + 0.5f) / 4.0f) / scale - RING_PAD - RING_R);
						sum.r += s.r / 16.0f;
						sum.g += s.g / 16.0f;
						sum.b += s.b / 16.0f;
						sum.a += s.a / 16.0f;
					}
				}
				canvas.At(x, y) = sum;
			}
		}
		return MakeSprite(canvas);
	}

	// One line of text as the font prints it, with 3 empty pixels at each side.
	Canvas LineCanvas(const LaneArt& art, const String& text)
	{
		constexpr int pad = 3;
		int w = 0;
		int top = INT_MAX;
		int bottom = INT_MIN;
		for (char16_t chr : text) {
			const Glyph& g = art.big->GetGlyph(chr);
			w += g.size.w;
			top = std::min(top, g.pos.y);
			bottom = std::max(bottom, g.pos.y + g.size.h);
		}
		if (w == 0 || bottom <= top) return Canvas(0, 0);
		Canvas canvas(w + 2 * pad, bottom - top + 2 * pad);
		int x = pad;
		for (char16_t chr : text) {
			const Glyph& g = art.big->GetGlyph(chr);
			for (int gy = 0; g.bytesPerPx == 1 && gy < g.size.h; gy++) {
				for (int gx = 0; gx < g.size.w; gx++) {
					// the glyph is at the row pos.y of its page
					ieByte index = g.pixels[(std::max(0, g.pos.y) + gy) * g.pitch + gx];
					if (index == 0) continue; // the colour key of the font
					RGBf c = ToRGB(art.bigPalette->GetColorAt(index));
					canvas.At(x + gx, g.pos.y - top + pad + gy) = { c.r, c.g, c.b, 1.0f };
				}
			}
			x += g.size.w;
		}
		return canvas;
	}

	// The filter Catmull-Rom
	float CatmullRom(float x)
	{
		x = std::fabs(x);
		if (x < 1.0f) return (1.5f * x - 2.5f) * x * x + 1.0f;
		if (x < 2.0f) return ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f;
		return 0.0f;
	}

	// Makes the canvas smaller in one direction. The filter is wider by the same factor.
	Canvas Resample(const Canvas& src, int size, bool horizontal)
	{
		int srcSize = horizontal ? src.w : src.h;
		Canvas dst(horizontal ? size : src.w, horizontal ? src.h : size);
		float factor = static_cast<float>(size) / srcSize;
		float support = 2.0f / factor;
		int lines = horizontal ? src.h : src.w;
		for (int i = 0; i < size; i++) {
			float centre = (i + 0.5f) / factor;
			int j0 = std::max(0, static_cast<int>(std::floor(centre - support)));
			int j1 = std::min(srcSize - 1, static_cast<int>(std::ceil(centre + support)));
			float total = 0.0f;
			for (int j = j0; j <= j1; j++) {
				total += CatmullRom((j + 0.5f - centre) * factor);
			}
			for (int line = 0; line < lines; line++) {
				RGBAf sum;
				for (int j = j0; j <= j1; j++) {
					float w = CatmullRom((j + 0.5f - centre) * factor) / total;
					const RGBAf& p = horizontal ? src.At(j, line) : src.At(line, j);
					sum.r += w * p.r;
					sum.g += w * p.g;
					sum.b += w * p.b;
					sum.a += w * p.a;
				}
				sum.a = Clamp01(sum.a);
				sum.r = std::max(0.0f, std::min(sum.a, sum.r));
				sum.g = std::max(0.0f, std::min(sum.a, sum.g));
				sum.b = std::max(0.0f, std::min(sum.a, sum.b));
				(horizontal ? dst.At(i, line) : dst.At(line, i)) = sum;
			}
		}
		return dst;
	}

	// The text of the font at 75 %, and the box of its visible pixels (alpha 12 % or more).
	Holder<Sprite2D> MakeText(const LaneArt& art, const String& text, Region& ink)
	{
		ink = Region();
		if (!art.bigPalette) return nullptr;
		Canvas line = LineCanvas(art, text);
		if (line.w == 0) return nullptr;
		Canvas wide = Resample(line, (line.w * 3 + 2) / 4, true);
		Canvas small = Resample(wide, (line.h * 3 + 2) / 4, false);
		int x0 = INT_MAX;
		int y0 = INT_MAX;
		int x1 = -1;
		int y1 = -1;
		for (int y = 0; y < small.h; y++) {
			for (int x = 0; x < small.w; x++) {
				if (small.At(x, y).a < 0.12f) continue;
				x0 = std::min(x0, x);
				y0 = std::min(y0, y);
				x1 = std::max(x1, x);
				y1 = std::max(y1, y);
			}
		}
		if (x1 < 0) return nullptr;
		ink = Region(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
		return MakeSprite(small);
	}

	bool OnRing(const Region& cell, const Point& p)
	{
		float dx = p.x + 0.5f - (cell.x + RING_R);
		float dy = p.y + 0.5f - (cell.y + RING_R);
		return dx * dx + dy * dy <= (RING_R + 1.0f) * (RING_R + 1.0f);
	}

	// The ring, then "ROUND" above the number. The box of the visible pixels of the two lines is in the
	// middle of the ring.
	void DrawRound(LaneArt& art, const Region& cell)
	{
		if (!art.ring) {
			art.ring = MakeRing(art, 1);
			const int density = VideoDriver->GuiDensity();
			if (density > 1) art.ring->SetEnlarged(MakeRing(art, density));
			art.word = MakeText(art, Translate(1175), art.wordInk);
		}
		if (art.numberRound != core->tbcManager.roundTurnBased) {
			art.numberRound = core->tbcManager.roundTurnBased;
			art.number = MakeText(art, RoundNumber(), art.numberInk);
		}
		if (art.ring) {
			Blit(art.ring, Region(0, 0, art.ring->Frame.w, art.ring->Frame.h), cell.origin - Point(RING_PAD, RING_PAD));
		}
		int cx = cell.x + RING_R;
		int cy = cell.y + RING_R;
		if (art.round) {
			// a font with more pixels
			const int height = art.round->LineHeight;
			constexpr ieByte align = IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE;
			art.round->Print(Region(cell.x, cy - height - 1, RING_D, height), Translate(1175), align);
			art.round->Print(Region(cell.x, cy + 1, RING_D, height), RoundNumber(), align);
			return;
		}
		if (!art.word || !art.number) {
			// no palette for the small text: the font at its size
			ieByte align = IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE;
			int lineH = art.big->LineHeight;
			art.big->Print(Region(cell.x, cy - lineH, cell.w, lineH), Translate(1175), align);
			art.big->Print(Region(cell.x, cy, cell.w, lineH), RoundNumber(), align);
			return;
		}
		const Region& w = art.wordInk;
		const Region& n = art.numberInk;
		int top = cy - (w.h + RING_TEXT_GAP + n.h) / 2;
		Blit(art.word, Region(0, 0, art.word->Frame.w, art.word->Frame.h), Point(cx - (w.w + 1) / 2 - w.x, top - w.y));
		Blit(art.number, Region(0, 0, art.number->Frame.w, art.number->Frame.h),
		     Point(cx - (n.w + 1) / 2 - n.x, top + w.h + RING_TEXT_GAP - n.y));
	}

	const char* AttackLabel(size_t list)
	{
		static const char* labels[] = { "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X" };
		return list < sizeof(labels) / sizeof(labels[0]) ? labels[list] : "";
	}

	bool SlotActed(size_t list, size_t idx)
	{
		const TurnBasedCombatManager& tbc = core->tbcManager;
		// In a free attack, the turn of the actor that moves is the turn of the round (B70)
		int cur = tbc.FreeAttackRuns() ? tbc.currentTurnBasedListOld : tbc.currentTurnBasedList;
		int curSlot = tbc.FreeAttackRuns() ? tbc.currentTurnBasedSlotOld : tbc.currentTurnBasedSlot;
		return static_cast<int>(list) < cur || (static_cast<int>(list) == cur && static_cast<int>(idx) < curSlot);
	}

	// One part of the lane after the first post: a slot or a post before an attack group.
	struct LaneItem {
		bool post = false;
		bool freeAttack = false; // one more slot of the opportunist for a free attack (B70)
		size_t list = 0;
		size_t idx = 0;

		int Width() const { return post ? POST_PITCH : SKIN_PITCH; }
	};

	// The first item that shows when "hidden" slots are hidden at the left: the slot, or the post in front of it.
	size_t FirstItem(const std::vector<LaneItem>& items, const std::vector<size_t>& slotItems, int hidden)
	{
		size_t first = slotItems[hidden];
		if (first > 0 && items[first - 1].post) first--;
		return first;
	}

	// The number of items from "first" on that fit in "room" pixels.
	size_t ItemsThatFit(const std::vector<LaneItem>& items, size_t first, int room)
	{
		size_t count = 0;
		int used = 0;
		for (size_t i = first; i < items.size() && used + items[i].Width() <= room; i++, count++) {
			used += items[i].Width();
		}
		return count;
	}

	int SlotsIn(const std::vector<LaneItem>& items, size_t first, size_t count)
	{
		int slots = 0;
		for (size_t i = first; i < first + count; i++) {
			if (!items[i].post) slots++;
		}
		return slots;
	}

	// The scroll of a lane with arrows, in slots, goes back to 0 when a new turn starts.
	void ResetScrollOnNewTurn()
	{
		static const Actor* lastActor = nullptr;
		static int lastList = -1;
		static int lastSlot = -1;
		static int lastRound = -1;
		const TurnBasedCombatManager& tbc = core->tbcManager;
		if (tbc.currentTurnBasedActor != lastActor || tbc.currentTurnBasedList != lastList ||
		    tbc.currentTurnBasedSlot != lastSlot || tbc.roundTurnBased != lastRound) {
			lastActor = tbc.currentTurnBasedActor;
			lastList = tbc.currentTurnBasedList;
			lastSlot = tbc.currentTurnBasedSlot;
			lastRound = tbc.roundTurnBased;
			core->tbcManager.offsetPanelTurnBased = 0;
		}
	}

	// The layout of the lane. The lane is centred and not wider than 3/4 of the window.
	// A wider lane shows only the slots that fit, with the current actor near the middle.
	// scroll: the number of slots that the user moved the lane. scrollOut: the scroll after the limits.
	TBCLaneLayout BuildSkinLayout(int screenWidth, int scroll, int* scrollOut)
	{
		TBCLaneLayout layout;
		layout.skin = true;

		// the ring, the gap before the first slot and the right end of the bar
		int fixed = RING_D + RING_SLOT_GAP + BAR_CAP_IN + 4;
		std::vector<LaneItem> items;
		std::vector<size_t> slotItems;
		int currentSlot = -1;
		// A free attack shows as one more slot of the opportunist, after the slot of the actor that
		// moves. The other slots of the opportunist are not on turn (B70).
		const TurnBasedCombatManager& tbc = core->tbcManager;
		const InitiativeSlot* opportunistSlot = core->GetCurrentTurnBasedSlot();
		bool freeAttack = tbc.FreeAttackRuns() && opportunistSlot && opportunistSlot->actor == tbc.currentTurnBasedActor && !TurnBasedCombatManager::IsHidden(opportunistSlot->actor);
		bool freeShown = false;
		auto addFreeAttack = [&]() {
			LaneItem item;
			item.list = static_cast<size_t>(tbc.currentTurnBasedList);
			item.idx = static_cast<size_t>(tbc.currentTurnBasedSlot);
			item.freeAttack = true;
			items.push_back(item);
			slotItems.push_back(items.size() - 1);
			currentSlot = static_cast<int>(slotItems.size()) - 1;
			freeShown = true;
		};
		size_t lists = InitiativeListCount();
		for (size_t list = 0; list < lists; list++) {
			if (list > 0) {
				LaneItem post;
				post.post = true;
				post.list = list;
				items.push_back(post);
			}
			const auto& slots = core->tbcManager.initiatives[list];
			bool moverList = freeAttack && static_cast<int>(list) == tbc.currentTurnBasedListOld;
			for (size_t idx : ShownSlots(list)) {
				bool mover = slots[idx].actor == tbc.currentTurnBasedActorOld;
				// The actor that moves is gone: the free attack is before the next slot.
				if (moverList && !freeShown && !mover && static_cast<int>(idx) >= tbc.currentTurnBasedSlotOld) {
					addFreeAttack();
				}
				LaneItem item;
				item.list = list;
				item.idx = idx;
				items.push_back(item);
				slotItems.push_back(items.size() - 1);
				if (!freeAttack && IsCurrentActorSlot(slots[idx].actor, list)) {
					currentSlot = static_cast<int>(slotItems.size()) - 1;
				}
				if (moverList && !freeShown && mover && static_cast<int>(idx) == tbc.currentTurnBasedSlotOld) {
					addFreeAttack();
				}
			}
			if (moverList && !freeShown) {
				addFreeAttack();
			}
		}

		int width = fixed;
		for (const auto& item : items) {
			width += item.Width();
		}
		size_t first = 0;
		size_t count = items.size();
		int maxWidth = screenWidth * MAX_WIDTH_NUM / MAX_WIDTH_DEN;
		if (scrollOut) *scrollOut = 0;
		if (width > maxWidth && !slotItems.empty()) {
			layout.arrows = true;
			width = maxWidth;
			int room = maxWidth - fixed - 2 * ARROW_W;
			int slotCount = static_cast<int>(slotItems.size());
			// the most slots that can be hidden at the left: then the last slot shows
			int maxHidden = 0;
			while (maxHidden < slotCount - 1) {
				size_t from = FirstItem(items, slotItems, maxHidden);
				if (maxHidden + SlotsIn(items, from, ItemsThatFit(items, from, room)) >= slotCount) break;
				maxHidden++;
			}
			// the current actor near the middle
			int autoHidden = 0;
			if (currentSlot >= 0) {
				autoHidden = currentSlot;
				size_t cur = slotItems[currentSlot];
				while (autoHidden > 0) {
					int before = 0;
					for (size_t i = FirstItem(items, slotItems, autoHidden - 1); i < cur; i++) {
						before += items[i].Width();
					}
					if (before > (room - SKIN_PITCH) / 2) break;
					autoHidden--;
				}
				autoHidden = std::min(autoHidden, maxHidden);
			}
			int hidden = std::max(0, std::min(autoHidden + scroll, maxHidden));
			if (scrollOut) *scrollOut = hidden - autoHidden;
			first = FirstItem(items, slotItems, hidden);
			count = ItemsThatFit(items, first, room);
			layout.hiddenLeft = hidden;
			layout.hiddenRight = slotCount - hidden - SlotsIn(items, first, count);
		}

		int x0 = screenWidth / 2 - width / 2;
		layout.roundCell = Region(x0, 0, RING_D, RING_D);
		layout.bar = Region(x0 + RING_R, 0, width - RING_R, BAR_HEIGHT);
		int x = x0 + RING_D + RING_SLOT_GAP;
		if (layout.arrows) {
			int inset = (ARROW_W - ARROW_BTN_W) / 2;
			layout.arrowLeft = Region(x + inset, ARROW_TOP, ARROW_BTN_W, ARROW_BTN_H);
			int right = x0 + width - BAR_CAP_IN - 4 - ARROW_W;
			layout.arrowRight = Region(right + inset, ARROW_TOP, ARROW_BTN_W, ARROW_BTN_H);
			x += ARROW_W;
			// the slots that show are in the middle between the two arrows
			int used = 0;
			for (size_t i = first; i < first + count; i++) {
				used += items[i].Width();
			}
			x += (width - fixed - 2 * ARROW_W - used) / 2;
		}

		for (size_t i = first; i < first + count; x += items[i].Width(), i++) {
			const LaneItem& item = items[i];
			if (item.post) {
				layout.posts.emplace_back(x, 0, POST_W, BAR_HEIGHT);
				layout.postLabels.push_back(static_cast<int>(item.list));
				continue;
			}
			const InitiativeSlot& initSlot = core->tbcManager.initiatives[item.list][item.idx];
			Actor* actor = initSlot.actor;
			TBCLaneSlot slot;
			slot.list = static_cast<int>(item.list);
			slot.index = static_cast<int>(item.idx);
			slot.id = actor->GetGlobalID();
			slot.freeAttack = item.freeAttack;
			slot.current = item.freeAttack || (!freeAttack && IsCurrentActorSlot(actor, item.list));
			slot.dead = TurnBasedCombatManager::IsDead(actor);
			slot.acted = !slot.current && !slot.dead && SlotActed(item.list, item.idx);
			slot.delayed = initSlot.delayCount > 0;
			int y = SKIN_SLOT_TOP + (slot.current ? SKIN_CURRENT_DROP : 0);
			slot.picture = Region(x + SKIN_PIC_IN, y, PORTRAIT_WIDTH, SLOT_HEIGHT);
			layout.slots.push_back(slot);
			if (slot.current && actor->IsPC()) {
				layout.plate = Region(slot.picture.x - 6, PLATE_TOP, PORTRAIT_WIDTH + 12, PLATE_H);
			}
		}
		return layout;
	}

	// The layout as the next frame draws it, with the scroll of the user.
	TBCLaneLayout ScrolledLayout()
	{
		ResetScrollOnNewTurn();
		int scroll = 0;
		TBCLaneLayout layout = BuildSkinLayout(core->config.Width, core->tbcManager.offsetPanelTurnBased, &scroll);
		core->tbcManager.offsetPanelTurnBased = scroll;
		return layout;
	}

	// The area that a click on an arrow button uses: the column of the button, with the number below it.
	Region ArrowHitArea(const Region& button)
	{
		return Region(button.x - (ARROW_W - ARROW_BTN_W) / 2, RECESS_TOP, ARROW_W, RECESS_BOTTOM - RECESS_TOP);
	}

	void DrawBar(const LaneArt& art, const Region& bar)
	{
		// The bar is two bands of the message window: rows 0-43 and rows 61-108.
		auto piece = [&art, &bar](int srcX, int w, int dstX) {
			Blit(art.bar, Region(srcX, 0, w, 44), Point(dstX, bar.y));
			Blit(art.bar, Region(srcX, 61, w, 48), Point(dstX, bar.y + 44));
		};
		// No left end: the bar starts below the ring.
		int x1 = bar.x + bar.w;
		for (int x = bar.x; x < x1 - BAR_CAP; x += BAR_MID) {
			piece(100, std::min(BAR_MID, x1 - BAR_CAP - x), x);
		}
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

	// The frame of the slot on turn: gold, or red for a free attack (B70)
	void DrawGoldFrame(const Region& pic, bool red)
	{
		const Color& fill = red ? COLOR_RED : COLOR_GOLD;
		const Color& light = red ? COLOR_RED_LIGHT : COLOR_GOLD_LIGHT;
		const Color& dark = red ? COLOR_RED_DARK : COLOR_GOLD_DARK;
		Color glowColor = red ? Color(255, 72, 48, 0) : Color(255, 216, 96, 0);
		Region gold(pic.x - 7, pic.y - 7, PORTRAIT_WIDTH + 14, SLOT_HEIGHT + 14);
		for (int i = 4; i >= 1; i--) {
			Region glow = gold;
			glow.ExpandAllSides(i);
			glowColor.a = static_cast<uint8_t>(110 - 22 * i);
			VideoDriver->DrawRect(glow, glowColor, false, BlitFlags::BLENDED);
		}
		Region edge = gold;
		edge.ExpandAllSides(1);
		VideoDriver->DrawRect(edge, COLOR_EDGE, false, BlitFlags::BLENDED);
		VideoDriver->DrawRect(gold, fill, true, BlitFlags::BLENDED);
		int x1 = gold.x + gold.w - 1;
		int y1 = gold.y + gold.h - 1;
		VideoDriver->DrawLine(Point(gold.x, gold.y), Point(x1, gold.y), light, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(gold.x, gold.y), Point(gold.x, y1), light, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(gold.x, y1), Point(x1, y1), dark, BlitFlags::BLENDED);
		VideoDriver->DrawLine(Point(x1, gold.y), Point(x1, y1), dark, BlitFlags::BLENDED);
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
			if (TurnBasedCombatManager::IsDead(actor)) {
				VideoDriver->BlitGameSprite(initSlot.image, imgPos, BlitFlags::COLOR_MOD, COLOR_DEAD_TINT);
			} else {
				VideoDriver->BlitSprite(initSlot.image, imgPos);
			}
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
			DrawGoldFrame(pic, slot.freeAttack);
		}
		DrawSlotFrame(art, pic.origin - Point(FRAME_IN, FRAME_IN));
		DrawPicture(actor, initSlot, pic);

		Color team = actor->GetCircleColor();
		team.a = 217;
		VideoDriver->DrawRect(pic, team, false, BlitFlags::BLENDED);

		// damage: the same dark red part as in the plain lane
		int damageHeight = slot.dead ? 0 : DamageHeight(actor, SLOT_HEIGHT - 2);
		if (damageHeight > 0) {
			Region damage(pic.x + 1, pic.y + SLOT_HEIGHT - 1 - damageHeight, pic.w - 2, damageHeight);
			VideoDriver->DrawRect(damage, COLOR_HP_DAMAGE, true, BlitFlags::BLENDED);
		}

		if (slot.acted) {
			VideoDriver->DrawRect(Region(pic.x - FRAME_IN, pic.y - FRAME_IN, FRAME_W, FRAME_H), COLOR_ACTED, true, BlitFlags::BLENDED);
		}
	}

	// The icons and the hourglass of a slot. The gold frame of the next slot must not cover them (B138).
	void DrawSlotMarks(const LaneArt& art, const TBCLaneSlot& slot)
	{
		DrawStatusIcons(core->tbcManager.initiatives[slot.list][slot.index].actor, slot.picture);
		if (slot.delayed) {
			DrawHourglass(art, slot.picture);
		}
	}

	// An arrow button: the frame and one arrow of the button "Save" of the left side bar.
	// A dark button: no slot is hidden on its side. The number of hidden slots is below the button.
	void DrawArrow(const LaneArt& art, const Region& button, bool left, int hidden)
	{
		VideoDriver->DrawRect(Region(button.origin + Point(2, 2), button.size), Color(0, 0, 0, 90), true, BlitFlags::BLENDED);
		if (left) {
			Blit(art.arrows, Region(0, 0, 17, ARROW_BTN_H), button.origin);
			Blit(art.arrows, Region(50, 0, 7, ARROW_BTN_H), button.origin + Point(17, 0));
		} else {
			Blit(art.arrows, Region(0, 0, 7, ARROW_BTN_H), button.origin);
			Blit(art.arrows, Region(40, 0, 17, ARROW_BTN_H), button.origin + Point(7, 0));
		}
		if (hidden <= 0) {
			VideoDriver->DrawRect(button, COLOR_ARROW_OFF, true, BlitFlags::BLENDED);
			return;
		}
		std::string number = std::to_string(hidden);
		int cx = button.x + button.w / 2;
		art.small->Print(Region(cx - ARROW_W, HIDDEN_TOP, 2 * ARROW_W, HIDDEN_H), StringFromASCII(StringView(number)),
				 IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE);
	}

	void DrawSkin()
	{
		LaneArt& art = Art();
		TBCLaneLayout layout = ScrolledLayout();

		DrawBar(art, layout.bar);
		DrawRound(art, layout.roundCell);
		// a post is before each group of extra attacks
		for (size_t i = 0; i < layout.posts.size(); i++) {
			DrawPost(art, layout.posts[i], AttackLabel(layout.postLabels[i]));
		}
		if (layout.arrows) {
			DrawArrow(art, layout.arrowLeft, true, layout.hiddenLeft);
			DrawArrow(art, layout.arrowRight, false, layout.hiddenRight);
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
		for (const auto& slot : layout.slots) {
			DrawSlotMarks(art, slot);
		}
	}
}

TBCLaneLayout TBCPanelControl::CurrentLayout()
{
	if (!Art().ok) {
		return TBCLaneLayout();
	}
	ResetScrollOnNewTurn();
	return BuildSkinLayout(core->config.Width, core->tbcManager.offsetPanelTurnBased, nullptr);
}

Holder<Sprite2D> TBCPanelControl::CastingSpellIcon(const Actor* actor)
{
	if (!actor || !actor->CastingSpell || actor->SpellResRef.IsEmpty()) {
		return nullptr;
	}
	// Never freed: sprites must not live longer than the video driver.
	static auto* icons = new ResRefMap<Holder<Sprite2D>>();
	auto cached = icons->find(actor->SpellResRef);
	if (cached != icons->end()) {
		return cached->second;
	}

	Holder<Sprite2D> icon;
	const Spell* spell = gamedata->GetSpell(actor->SpellResRef, true);
	if (spell) {
		// the icon of the spell book. Some spells have only the icon of the action bar.
		Holder<Sprite2D> picture = gamedata->GetBAMSprite(spell->SpellbookIcon, 0, 0, true);
		if (!picture && !spell->ext_headers.empty()) {
			picture = gamedata->GetBAMSprite(spell->ext_headers[0].memorisedIcon, 0, 0, true);
		}
		if (picture) {
			icon = MakeSpellIcon(picture.get(), STATE_ICON_SIZE);
			const int density = VideoDriver->GuiDensity();
			if (icon && density > 1) {
				const Sprite2D* enlarged = picture->Enlarged();
				icon->SetEnlarged(MakeSpellIcon(enlarged ? enlarged : picture.get(), STATE_ICON_SIZE * density));
			}
		}
		gamedata->FreeSpell(spell, actor->SpellResRef, false);
	}
	(*icons)[actor->SpellResRef] = icon;
	return icon;
}

void TBCPanelControl::ScrollLane(int steps)
{
	if (!Art().ok) return;
	ResetScrollOnNewTurn();
	int scroll = 0;
	BuildSkinLayout(core->config.Width, core->tbcManager.offsetPanelTurnBased + steps, &scroll);
	core->tbcManager.offsetPanelTurnBased = scroll;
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
		DrawSkin();
		return;
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollAndReset(screenWidth, totalWidth, xOffset, gc);

	for (size_t list = 0; list < InitiativeListCount(); list++) {
		const auto shown = ShownSlots(list);
		int listSize = static_cast<int>(shown.size());

		if (list > 0) {
			Region separator(Point(xOffset - PANEL_PADDING - 6, PANEL_TOP - PANEL_PADDING + 15),
					 Size(2, 40));
			VideoDriver->DrawRect(separator, COLOR_PANEL_BORDER, true, BlitFlags::BLENDED);
		}

		Region listBorder(Point(xOffset - PANEL_PADDING, PANEL_TOP - PANEL_PADDING),
				  Size(listSize * SLOT_WIDTH + PANEL_PADDING, SLOT_HEIGHT + PANEL_PADDING * 2));
		VideoDriver->DrawRect(listBorder, COLOR_PANEL_BORDER, false, BlitFlags::BLENDED);

		for (size_t pos = 0; pos < shown.size(); pos++) {
			size_t idx = shown[pos];
			Actor* actor = core->tbcManager.initiatives[list][idx].actor;

			bool isCurrentActor = IsCurrentActorSlot(actor, list);
			bool isAlive = !(actor->GetInternalFlag() & (IF_JUSTDIED | IF_REALLYDIED | IF_CLEANUP));

			int slotX = SlotX(xOffset, pos);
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
				if (isAlive) {
					VideoDriver->BlitSprite(initSlot.image, imgPos);
				} else {
					VideoDriver->BlitGameSprite(initSlot.image, imgPos, BlitFlags::COLOR_MOD, COLOR_DEAD_TINT);
				}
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

			int damageHeight = isAlive ? DamageHeight(actor, SLOT_HEIGHT - 2) : 0;
			// At full health the overlay has zero height; a zero-height Region trips
			// an assert() in the SDL 1.2 backend, so never hand one to the driver.
			if (damageHeight > 0) {
				Region damageOverlay(slotRegion.x + 1,
						     slotRegion.y + SLOT_HEIGHT - 1 - damageHeight,
						     slotRegion.w - 2,
						     damageHeight);
				VideoDriver->DrawRect(damageOverlay, COLOR_HP_DAMAGE, true, BlitFlags::BLENDED);
			}
			DrawStatusIcons(actor, slotRegion);
		}

		xOffset += listSize * SLOT_WIDTH + LIST_SEPARATOR;
	}
}

// A click on a slot moves the view to the actor of the slot.
static void MoveViewToActor(const Actor* actor)
{
	GameControl* gc = core->GetGameControl();
	Game* game = core->GetGame();
	if (!gc || !game || !actor) return;
	const Map* area = actor->GetCurrentArea();
	if (area != game->GetCurrentArea()) {
		if (!core->tbcManager.IsFightArea(area) || gc->InDialog() || core->InCutSceneMode()) return;
		// The view follows the selected character (Interface::GameLoop). Without a selection it stays
		// in the other area, and a click there gives no order. The next turn or a click on a
		// character selects again.
		if (!actor->IsSelected()) {
			game->SelectActor(nullptr, false, SELECT_REPLACE);
		}
		gc->ChangeMap(actor, false);
	}
	gc->PlayerMovedCamera();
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
		// A click on the bar, on the ring or on the plate does not go to the map below.
		bool onLane = layout.bar.PointInside(me.Pos()) || OnRing(layout.roundCell, me.Pos()) ||
			(!layout.plate.size.IsInvalid() && layout.plate.PointInside(me.Pos()));
		if (me.button != GEM_MB_ACTION) {
			mouseDownConsumed = onLane;
			return onLane;
		}
		if (layout.arrows) {
			int steps = 0;
			if (ArrowHitArea(layout.arrowLeft).PointInside(me.Pos())) {
				steps = -1;
			} else if (ArrowHitArea(layout.arrowRight).PointInside(me.Pos())) {
				steps = 1;
			}
			if (steps) {
				ScrollLane(steps);
				mouseDownConsumed = true;
				return true;
			}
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
		const auto shown = ShownSlots(list);
		for (size_t slot = 0; slot < shown.size(); slot++) {
			Actor* actor = core->tbcManager.initiatives[list][shown[slot]].actor;

			int slotX = SlotX(xOffset, slot);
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
		xOffset += static_cast<int>(ShownSlots(list).size()) * SLOT_WIDTH + LIST_SEPARATOR;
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
		TBCLaneLayout layout = CurrentLayout();
		// The wheel on the lane never zooms the map below it.
		if (!layout.arrows || !layout.bar.PointInside(gc->ScreenMousePos())) {
			return true;
		}
		// One slot for each turn of the wheel. Up or left shows the slots at the left.
		int dir = delta.y != 0 ? delta.y : delta.x;
		if (dir) {
			ScrollLane(dir > 0 ? -1 : 1);
		}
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
		return true;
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
		if (layout.bar.PointInside(pos) || OnRing(layout.roundCell, pos)) return true;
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

const Actor* TBCPanelControl::ActorAt(const Point& pos)
{
	if (!core->IsTurnBased() || core->tbcManager.pause_before_fight) return nullptr;

	if (Art().ok) {
		for (const auto& slot : CurrentLayout().slots) {
			Region frame = slot.picture;
			frame.ExpandAllSides(FRAME_IN);
			if (frame.PointInside(pos)) return core->tbcManager.initiatives[slot.list][slot.index].actor;
		}
		return nullptr;
	}

	int screenWidth = core->config.Width;
	int totalWidth = 0;
	int xOffset = 0;
	ComputeBaseLayout(screenWidth, totalWidth, xOffset);
	xOffset = ApplyScrollOffset(screenWidth, totalWidth, xOffset);
	for (size_t list = 0; list < InitiativeListCount(); list++) {
		const auto shown = ShownSlots(list);
		for (size_t slot = 0; slot < shown.size(); slot++) {
			Actor* actor = core->tbcManager.initiatives[list][shown[slot]].actor;
			Region slotRegion(Point(SlotX(xOffset, slot), SlotY(IsCurrentActorSlot(actor, list))), Size(PORTRAIT_WIDTH, SLOT_HEIGHT));
			if (slotRegion.PointInside(pos)) return actor;
		}
		xOffset += static_cast<int>(shown.size()) * SLOT_WIDTH + LIST_SEPARATOR;
	}
	return nullptr;
}

String TBCPanelControl::TooltipText() const
{
	GameControl* gc = core->GetGameControl();
	if (!gc) return View::TooltipText();

	const Point pos = gc->ScreenMousePos();
	if (const Actor* actor = ActorAt(pos)) return GameControl::ActorTooltipText(actor);
	// The bar and the plate cover the map: no map tooltip there.
	if (core->IsTurnBased() && !core->tbcManager.pause_before_fight && Art().ok) {
		TBCLaneLayout layout = CurrentLayout();
		if (layout.bar.PointInside(pos) || (!layout.plate.size.IsInvalid() && layout.plate.PointInside(pos))) {
			return String();
		}
	}
	return gc->TooltipText();
}
}
