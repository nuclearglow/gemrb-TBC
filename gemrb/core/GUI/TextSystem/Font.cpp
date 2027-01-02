// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Font.h"

#include "Debug.h"
#include "Palette.h"

#include "Logging/Logging.h"
#include "Strings/StringConversion.h"
#include "Video/Video.h"

#include <cmath>
#include <cwctype>
#include <utility>


namespace GemRB {

static void BlitGlyphToCanvas(const Glyph& glyph, const Point& p,
			      ieByte* canvas, const Size& size)
{
	const ieByte* src = glyph.pixels;
	if (canvas == NULL || src == NULL) {
		return; // need both a src and dst
	}

	// find the origin and clip to it.
	// only worry about origin < 0.
	Point blitPoint = p + glyph.pos;
	Size srcSize = glyph.size;
	if (blitPoint.y < 0) {
		int offset = -blitPoint.y * glyph.size.w;
		src += offset * glyph.bytesPerPx;
		srcSize.h -= offset;
		blitPoint.y = 0;
	}
	if (blitPoint.x < 0) {
		int offset = -blitPoint.x;
		src += offset * glyph.bytesPerPx;
		srcSize.w -= offset;
		blitPoint.x = 0;
	}
	ieByte* dest = canvas + ((size.w * blitPoint.y) + blitPoint.x) * glyph.bytesPerPx;
	assert(src >= glyph.pixels);
	assert(dest >= canvas);
	// copy the glyph to the canvas
	for (int row = 0; row < srcSize.h; row++) {
		if (dest + srcSize.w * glyph.bytesPerPx > canvas + (size.w * size.h * glyph.bytesPerPx)) {
			break;
		}

		memcpy(dest, src, size_t(srcSize.w) * glyph.bytesPerPx);
		dest += size.w * glyph.bytesPerPx;
		src += glyph.pitch * glyph.bytesPerPx;
	}
}

Font::GlyphAtlasPage::GlyphAtlasPage(Size pageSize, Font* font)
	: SpriteSheet<ieWord>(), font(font)
{
	SheetRegion.w = pageSize.w;
	SheetRegion.h = pageSize.h;

	pageData = (ieByte*) calloc(pageSize.h, pageSize.w * (font->palette ? 1 : 4));
}

bool Font::GlyphAtlasPage::AddGlyph(ieWord chr, const Glyph& g)
{
	assert(glyphs.find(chr) == glyphs.end());
	int newX = pageXPos + g.size.w;
	if (newX > SheetRegion.w) {
		return false;
	}

	int glyphH = g.size.h + std::abs(g.pos.y);
	if (glyphH > SheetRegion.h) {
		// must grow to accommodate this glyph. The glyphs of this page get their place in the new memory
		ieByte* newData = (ieByte*) calloc(SheetRegion.w, size_t(glyphH) * g.bytesPerPx);
		assert(newData);
		const size_t length = size_t(SheetRegion.w) * SheetRegion.h * g.bytesPerPx;
		if (Sheet) {
			const ieByte* pixels = static_cast<const ieByte*>(Sheet->LockSprite());
			std::copy(pixels, pixels + length, newData);
			Sheet->UnlockSprite();
		} else {
			std::copy(pageData, pageData + length, newData);
		}
		for (auto& entry : glyphs) {
			entry.second.pixels = newData + (entry.second.pixels - pageData);
		}
		if (Sheet) {
			// if we already have a sheet we need to destroy it before we can add more glyphs
			Sheet = nullptr;
		} else {
			free(pageData);
		}
		pageData = newData;
		SheetRegion.h = glyphH;
	} else if (Sheet) {
		// we need to lock/unlock the sprite because we are updating its pixels
		const void* pixels = Sheet->LockSprite();
		assert(pixels == pageData);
	}

	// have to adjust the x because BlitGlyphToCanvas will use g.pos.x, but we dont want that here.
	BlitGlyphToCanvas(g, Point(pageXPos - g.pos.x, (g.pos.y < 0) ? -g.pos.y : 0), pageData, SheetRegion.size);
	MapSheetSegment(chr, Region(pageXPos, (g.pos.y < 0) ? 0 : g.pos.y, g.size.w, g.size.h));
	// make the non-temporary glyph from our own data
	const ieByte* pageLoc = pageData + pageXPos;
	glyphs.emplace(chr, Glyph(g.size, g.pos, g.advance, pageLoc, SheetRegion.w, g.bytesPerPx));

	pageXPos = newX;

	if (Sheet) {
		Sheet->UnlockSprite();
	}

	return true;
}

const Glyph& Font::GlyphAtlasPage::GlyphForChr(ieWord chr) const
{
	GlyphMap::const_iterator it = glyphs.find(chr);
	if (it != glyphs.end()) {
		return it->second;
	}
	const static Glyph blank(Size(0, 0), Point(0, 0), 0, NULL, 0, 1);
	return blank;
}

void Font::GlyphAtlasPage::Draw(ieWord chr, const Region& dest, const PrintColors* colors)
{
	// ensure that we have a sprite!
	if (Sheet == NULL) {
		PixelFormat fmt = PixelFormat::ARGB32Bit();
		if (font->palette) {
			fmt = PixelFormat::Paletted8Bit(font->palette, true, 0);
		}

		Sheet = VideoDriver->CreateSprite(SheetRegion, pageData, fmt);
		// FIXME: allow inverting non-paletted fonts (see #2224)
		if (font->background && font->palette) {
			invertedSheet = Sheet->copy();
			auto invertedPalette = MakeHolder<Palette>(*font->palette);

			Palette::Colors buffer;
			for (size_t i = 0; i < buffer.size(); ++i) {
				auto c = invertedPalette->GetColorAt(i);
				c.r = 255 - c.r;
				c.g = 255 - c.g;
				c.b = 255 - c.b;
				buffer[i] = c;
			}
			invertedPalette->CopyColors(buffer);
			invertedSheet->SetPalette(invertedPalette);
		}
	}

	if (colors) {
		if (font->background) {
			SpriteSheet<ieWord>::Draw(chr, dest, BlitFlags::BLENDED | BlitFlags::COLOR_MOD, colors->bg);
			// no point in BlitFlags::ADD with black so let's optimize away some blits
			if (colors->fg != ColorBlack && font->palette) {
				std::swap(Sheet, invertedSheet);
				SpriteSheet<ieWord>::Draw(chr, dest, BlitFlags::ADD | BlitFlags::COLOR_MOD, colors->fg);
				std::swap(Sheet, invertedSheet);
			}
		} else {
			SpriteSheet<ieWord>::Draw(chr, dest, BlitFlags::BLENDED | BlitFlags::COLOR_MOD, colors->fg);
		}
	} else {
		SpriteSheet<ieWord>::Draw(chr, dest, BlitFlags::BLENDED, ColorWhite);
	}
}

void Font::GlyphAtlasPage::DumpToScreen(const Region& r) const
{
	VideoDriver->SetScreenClip(NULL);
	Region drawRgn = Region(0, 0, 1024, Sheet->Frame.h);
	VideoDriver->DrawRect(drawRgn, ColorBlack, true);
	VideoDriver->DrawRect(Sheet->Frame.Intersect(r), ColorWhite, false);
	VideoDriver->BlitSprite(Sheet, Sheet->Frame.Intersect(r), drawRgn, BlitFlags::BLENDED);
}

Font::Font(Holder<Palette> pal, ieWord lineheight, ieWord baseline, bool bg)
	: palette(std::move(pal)), background(bg), LineHeight(lineheight), Baseline(baseline)
{}

void Font::Follow(Holder<Font> font)
{
	LineHeight = font->LineHeight;
	Baseline = font->Baseline;
	source = std::move(font);
}

static constexpr ieWord WIDE_SPACE = 0xa0;

void Font::SetSpare(Holder<Font> font)
{
	constexpr ieWord FIRST = '!';
	constexpr ieWord UNUSED = 0x7f; // no code page has a letter here: the picture of this code shows that a letter is missing
	constexpr int DOT = 1; // some fonts have one pixel for a code that they do not use
	spare = std::move(font);
	spare->Baseline = Baseline;
	const Glyph* digit = FindGlyph('0');
	if (!Baseline && digit) { // a font of numbers. The last row of a digit is its edge
		const auto& sharp = digit->enlarged;
		const float scale = sharp.picture ? sharp.h / digit->size.h : 1;
		spare->Baseline = std::lround((digit->pos.y + digit->size.h - 1) * scale);
	}

	const auto inkOf = [](const Glyph* g) {
		ptrdiff_t ink = 0;
		for (int y = 0; g && g->pixels && y < g->size.h; ++y) {
			// the glyph is at the row pos.y of its page
			const ieByte* row = g->pixels + ptrdiff_t(std::max(0, g->pos.y) + y) * g->pitch * g->bytesPerPx;
			ink += std::count_if(row, row + ptrdiff_t(g->size.w) * g->bytesPerPx, [](ieByte pixel) { return pixel != 0; });
		}
		return ink;
	};
	const Glyph* unused = FindGlyph(UNUSED);
	const auto unusedInk = inkOf(unused);
	missing.reset();
	for (ieWord chr = FIRST; chr < missing.size(); ++chr) {
		const Glyph* g = FindGlyph(chr);
		const auto ink = inkOf(g);
		// the colors and the empty rows of this picture can be different
		const bool same = chr >= UNUSED && g && unused && ink == unusedInk && g->size.w == unused->size.w && g->pos == unused->pos;
		missing[chr] = ink <= DOT || chr == WIDE_SPACE || same;
	}
}

void Font::CreateGlyphIndex(ieWord chr, ieWord pageIdx, const Glyph* g)
{
	if (chr >= AtlasIndex.size()) {
		// potentially wasteful I guess, but much faster than a map.
		AtlasIndex.resize(chr + 1);
	} else {
		assert(AtlasIndex[chr].pageIdx == static_cast<ieWord>(-1));
	}
	AtlasIndex[chr] = GlyphIndexEntry(chr, pageIdx, g);
}

const Glyph& Font::CreateGlyphForCharSprite(ieWord chr, const Holder<Sprite2D>& spr, float advance, int bearingX)
{
	assert(AtlasIndex.size() <= chr || AtlasIndex[chr].pageIdx == static_cast<ieWord>(-1));
	assert(spr);

	Size size(spr->Frame.w, spr->Frame.h);
	Point pos(bearingX, Baseline - spr->Frame.y);
	if (advance < 0) {
		advance = spr->Frame.w;
	}

	Glyph tmp = Glyph(size, pos, advance, (ieByte*) spr->LockSprite(), spr->Frame.w, spr->GetPalette() ? 1 : 4);
	spr->UnlockSprite(); // FIXME: this is assuming it is ok to hang onto to pixel buffer returned from LockSprite()
	// adjust the location for the glyph
	if (!CurrentAtlasPage || !CurrentAtlasPage->AddGlyph(chr, tmp)) {
		// page is full, make a new one
		CurrentAtlasPage = MakeHolder<GlyphAtlasPage>(Size(1024, LineHeight), this);
		Atlas.push_back(CurrentAtlasPage);
		bool ok = CurrentAtlasPage->AddGlyph(chr, tmp);
		assert(ok);
	}
	assert(CurrentAtlasPage);
	const Glyph& g = CurrentAtlasPage->GlyphForChr(chr);
	CreateGlyphIndex(chr, Atlas.size() - 1, &g);
	if (spr->Enlarged() && !background) {
		SetEnlarged(chr, { spr->EnlargedHolder(), float(pos.x), float(pos.y), float(size.w), float(size.h) });
	}
	return g;
}

void Font::GlyphAtlasPage::SetEnlarged(ieWord chr, const Glyph::EnlargedGlyph& enlarged)
{
	auto it = glyphs.find(chr);
	if (it != glyphs.end()) it->second.enlarged = enlarged;
}

void Font::SetEnlarged(ieWord chr, const Glyph::EnlargedGlyph& enlarged)
{
	Atlas[AtlasIndex[chr].pageIdx]->SetEnlarged(chr, enlarged);
}

void Font::CreateAliasForChar(ieWord chr, ieWord alias)
{
	// we cannot create an alias for a character that doesn't exist
	assert(AtlasIndex.size() > chr && AtlasIndex[chr].pageIdx != static_cast<ieWord>(-1));

	// we need to now find the page for the existing character and add this new one to that page
	const GlyphIndexEntry& idx = AtlasIndex[chr]; // this reference may become invalid after call to CreateGlyphIndex!
	ieWord pageIdx = idx.pageIdx;
	CreateGlyphIndex(alias, pageIdx, idx.glyph);
	Atlas[pageIdx]->MapSheetSegment(alias, (*Atlas[pageIdx])[chr]);
}

const Glyph* Font::FindGlyph(ieWord chr) const
{
	return chr < AtlasIndex.size() ? AtlasIndex[chr].glyph : nullptr;
}

float Font::GetKerningOffset(ieWord leftChr, ieWord rightChr) const
{
	return source ? source->GetKerningOffset(leftChr, rightChr) : 0;
}

const Glyph& Font::GetGlyph(ieWord chr) const
{
	if (source) return source->GetGlyph(chr);
	const Glyph* g = FindGlyph(chr);
	if (spare && (!g || (chr < missing.size() && missing[chr]))) {
		const Glyph& letter = spare->GetGlyph(chr);
		const Glyph* space = FindGlyph(' ');
		return space && (chr == WIDE_SPACE || !letter.enlarged.picture) ? *space : letter;
	}

	// potentially fall back to first usable glyph
	for (size_t i = 0; !g; i++) {
		g = AtlasIndex[i].glyph;
	}
	return *g;
}

size_t Font::RenderText(const String& string, Region& rgn, ieByte alignment, const PrintColors* colors,
			Point* point, ieByte** canvas, bool grow) const
{
	// NOTE: vertical alignment is not handled here.
	// it should have been calculated previously and passed in via the "point" parameter

	bool singleLine = (alignment & IE_FONT_SINGLE_LINE);
	Point dp = point ? *point : Point();
	const Region& sclip = VideoDriver->GetScreenClip();

	size_t charCount = 0;
	bool lineBreak = false;
	size_t stringPos = 0;
	String line;
	while (lineBreak || stringPos < string.length()) {
		if (lineBreak) {
			lineBreak = false;
		} else {
			size_t eolpos = string.find_first_of(u'\n', stringPos);
			if (eolpos == String::npos) {
				eolpos = string.length();
			} else {
				eolpos++; // convert from index
			}
			line = string.substr(stringPos, eolpos - stringPos);
			stringPos = eolpos;
		}

		// check if we need to extend the canvas
		if (canvas && grow && rgn.h < dp.y) {
			size_t pos = (stringPos < string.length()) ? stringPos : string.length() - 1;
			pos -= line.length();
			Size textSize = StringSize(string.substr(pos));
			ieWord numNewPixels = textSize.Area();
			ieWord lineArea = rgn.w * LineHeight;
			// round up
			ieWord numLines = 1 + ((numNewPixels - 1) / lineArea);
			// extend the region and canvas both
			size_t curpos = rgn.h * rgn.w;
			int vGrow = (numLines * LineHeight);
			rgn.h += vGrow;

			if (InDebugMode(DebugMode::FONTS)) {
				Log(MESSAGE, "Font", "Resizing canvas from {}x{} to {}x{}",
				    rgn.w, rgn.h - vGrow, rgn.w, rgn.h);
			}

			*canvas = (ieByte*) realloc(*canvas, rgn.w * rgn.h);
			assert(canvas);
			// fill the buffer with the color key, or the new area or we will get garbage in the areas we dont blit to
			memset(*canvas + curpos, 0, vGrow * rgn.w);
		}

		dp.x = 0;
		size_t lineLen = line.length();
		if (lineLen) {
			const Region lineRgn(dp + rgn.origin, Size(rgn.w, LineHeight));
			StringSizeMetrics metrics = { lineRgn.size, 0, 0, true };
			const Size lineSize = StringSize(line, &metrics);
			size_t linePos = metrics.numChars;
			Point linePoint;

			// check to see if the line is on screen
			// TODO: technically we could be *even more* optimized by passing lineRgn, but this breaks dropcaps
			// this isn't a big deal ATM, because the big text containers do line-by-line layout
			if (!sclip.IntersectsRegion(rgn)) {
				// offscreen, optimize by bypassing RenderLine, we pre-calculated linePos above
				// alignment is completely irrelevant here since the width is the same for all alignments
				linePoint.x = lineSize.w;
			} else {
				// on screen
				if (alignment & (IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_RIGHT)) {
					linePoint.x += (rgn.w - lineSize.w); // this is right aligned, but we can adjust for center later on
					if (linePoint.x < 0) {
						linePos = String::npos;
						size_t prevPos = linePos;
						String word;
						while (linePoint.x < 0) {
							// yuck, this is not optimal. not sure of a better way.
							// we have to rewind, word by word, until X >= 0
							linePos = line.find_last_of(u' ', prevPos);
							if (linePos == String::npos) {
								if (InDebugMode(DebugMode::FONTS)) {
									Log(MESSAGE, "Font", "Horizontal alignment invalidated for '{}' due to insufficient width {}", fmt::WideToChar { line }, lineSize.w);
								}
								linePoint.x = 0;
								break;
							}
							// word should be the space + word for calculation purposes
							word = line.substr(linePos, (prevPos - linePos) + 1);
							linePoint.x += StringSize(word).w;
							prevPos = linePos - 1;
						}
					}
					if (alignment & IE_FONT_ALIGN_CENTER) {
						linePoint.x /= 2;
					}
				}
				if (InDebugMode(DebugMode::FONTS)) {
					VideoDriver->DrawRect(lineRgn, ColorGreen, false);
					VideoDriver->DrawRect(Region(linePoint + lineRgn.origin,
								     Size(lineSize.w, LineHeight)),
							      ColorWhite, false);
				}
				// the tail of a letter can go below its line: a line out of view must not show it in the next line.
				// a large initial is higher than its line. The last pixel of the view is only for the tails of the last line
				const bool visible = string.length() == 1 || (sclip.IntersectsRegion(lineRgn) && lineRgn.y < sclip.y + sclip.h - 1);
				linePos = RenderLine(line, lineRgn, linePoint, colors, canvas, visible);
			}
			if (linePos == 0) {
				break; // if linePos == 0 then we would loop till we are out of bounds so just stop here
			}

			dp = dp + linePoint;
			// the last character can be a newline. A different last character needs a new line too.
			if (linePos < line.length() - 1 || (linePos == line.length() - 1 && line[linePos] != u'\n')) {
				// ignore whitespace between current pos and next word, if any (we are wrapping... maybe)
				linePos = line.find_first_not_of(WHITESPACE_STRING_W, linePos);
				if (linePos == String::npos) {
					linePos = line.length() - 1; // newline char accounted for later
				} else {
					lineBreak = true;
					if (!singleLine) {
						// dont bother getting the next line if we arent going to print it
						line = line.substr(linePos);
					}
				}
			}
			charCount += linePos;
		}
		dp.y += LineHeight;

		if (singleLine || dp.y >= rgn.h) {
			break;
		}
	}

	// free the unused canvas area (if any)
	if (canvas) {
		int usedh = dp.y;
		if (usedh < rgn.h) {
			// this is more than just saving memory
			// vertical alignment will be off if we have extra space
			*canvas = (ieByte*) realloc(*canvas, rgn.w * usedh);
			rgn.h = usedh;
		}
	}

	if (point) {
		// deal with possible trailing newline
		if (charCount > 0 && string[charCount - 1] == u'\n') {
			dp.y += LineHeight;
		}
		*point = Point(dp.x, dp.y - LineHeight);
	}

	assert(charCount <= string.length());
	return charCount;
}

// The width of a letter. An Asian text can have a space after each letter: these spaces have no width.
float Font::Advance(const String& string, size_t pos) const
{
	if (wordSpace > 0 && string[pos] == u' ') {
		const auto asian = [](char16_t chr) { return chr >= 0x2e80; };
		const bool before = pos > 0 && asian(string[pos - 1]);
		const bool after = pos + 1 < string.length() && asian(string[pos + 1]);
		if (!before && !after) return wordSpace;
	}
	return GetGlyph(string[pos]).advance;
}

// The width of a text without spaces
float Font::WordWidth(const String& word) const
{
	float width = 0;
	for (size_t i = 0; i < word.length(); ++i) {
		if (word[i] == u'\r' || word[i] == u'\n') continue;
		if (i > 0) width -= GetKerningOffset(word[i - 1], word[i]);
		width += GetGlyph(word[i]).advance;
	}
	return width;
}

size_t Font::RenderLine(const String& line, const Region& lineRgn,
			Point& dp, const PrintColors* colors, ieByte** canvas, bool visible) const
{
	assert(lineRgn.h == LineHeight);

	// NOTE: alignment is not handled here.
	// it should have been calculated previously and passed in via the "point" parameter

	size_t linePos = 0, wordBreak = 0;
	float pen = dp.x; // dp.x is this value, rounded up

	// FIXME: I'm not sure how to handle Asian text
	// should a "word" be a single Asian glyph? that way we wouldnt clip off text (we were doing this before the rewrite too).
	// we could check the core encoding for the 'zerospace' attribute and treat single characters as words
	// that would looks funny with partial translations, however. we would need to handle both simultaneously.

	// TODO: word breaks should probably happen on other characters such as '-' too.
	// not as simple as adding it to find_first_of
	bool done = false;
	do {
		wordBreak = line.find_first_of(u' ', linePos);
		String word;
		if (wordBreak == linePos) {
			word = u' ';
		} else {
			word = line.substr(linePos, wordBreak - linePos);
		}

		StringSizeMetrics metrics = { lineRgn.size, 0, 0, true };
		StringSize(word, &metrics);
		if ((dp.x == 0 || linePos == 0) && metrics.forceBreak) {
			done = true;
			word.resize(metrics.numChars);
			assert(metrics.size.w <= lineRgn.w);
		} else if (std::ceil(pen + WordWidth(word) - 0.01F) > lineRgn.w) {
			// overflow with no wrap allowed; abort.
			break;
		}

		// print the word
		char16_t currChar = u'\0';
		size_t i = 0;
		for (; i < word.length(); i++) {
			// process glyphs in word
			currChar = word[i];
			// for now, silently skip chars we cannot serve
			if (!spare && currChar > AtlasIndex.size()) {
				continue;
			}
			if (currChar == u'\r' || currChar == u'\n') {
				continue;
			}
			if (i > 0) { // kerning
				pen -= GetKerningOffset(word[i - 1], currChar);
				dp.x = static_cast<int>(std::ceil(pen));
			}

			const Glyph& curGlyph = GetGlyph(currChar);
			if (!curGlyph.pixels) {
				continue;
			}

			Point blitPoint = dp + lineRgn.origin + curGlyph.pos;
			const bool own = FindGlyph(currChar) == &curGlyph;
			Region place(blitPoint, curGlyph.size);
			if (!own || curGlyph.enlarged.picture) { // a letter with more pixels can be higher or lower than this line
				place.y = lineRgn.y;
				place.h = lineRgn.h;
			}
			// use intersection because some rare glyphs can sometimes overlap lines
			if (!lineRgn.IntersectsRegion(place)) {
				if (InDebugMode(DebugMode::FONTS)) {
					VideoDriver->DrawRect(lineRgn, ColorRed, false);
				}
				assert(metrics.forceBreak == false || dp.x > 0);
				done = true;
				break;
			}

			const auto& enlarged = curGlyph.enlarged;
			if (enlarged.picture && !canvas) {
				Color color = colors ? colors->fg : own || !spare ? plainColor :
										    spare->plainColor;
				if (color.a == 0) color.a = 255; // the color table of the game has no alpha
				if (visible) VideoDriver->BlitGlyph(enlarged.picture, pen + lineRgn.x + enlarged.x, dp.y + lineRgn.y + enlarged.y, enlarged.w, enlarged.h, color);
			} else if (canvas) {
				BlitGlyphToCanvas(curGlyph, blitPoint, *canvas, lineRgn.size);
			} else if (own) { // not a space in place of a missing letter
				size_t pageIdx = AtlasIndex[currChar].pageIdx;
				if (pageIdx < Atlas.size()) {
					Holder<GlyphAtlasPage> page = Atlas[pageIdx];
					page->Draw(currChar, Region(blitPoint, curGlyph.size), colors);
				}
			}
			pen += Advance(line, linePos + i);
			dp.x = static_cast<int>(std::ceil(pen));
		}
		linePos += i;
		if (done) break;
	} while (linePos < line.length());
	assert(linePos <= line.length());
	return linePos;
}

ieWord Font::CapitalLetter(ieWord chr) const
{
	return static_cast<ieWord>(std::towupper(chr));
}

bool Font::NeedsCapital(const String& string) const
{
	return capital && !string.empty() && CapitalLetter(string[0]) != string[0];
}

String Font::WithCapital(String string) const
{
	string[0] = CapitalLetter(string[0]);
	return string;
}

size_t Font::Print(const Region& rgn, const String& string, ieByte alignment, Point* point) const
{
	return Print(rgn, string, alignment, nullptr, point);
}

size_t Font::Print(const Region& rgn, const String& string, ieByte alignment, const PrintColors& colors, Point* point) const
{
	return Print(rgn, string, alignment, &colors, point);
}

// A word that is a little too wide for its control gets narrower letters. Only letters with more pixels can do this.
bool Font::PrintNarrow(const String& word, const Region& rgn, ieByte alignment, const PrintColors* colors) const
{
	constexpr float NARROWEST = 0.75F;
	if (VideoDriver->GuiDensity() == 1 || !(alignment & (IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_RIGHT))) return false;
	if (word.find_first_of(WHITESPACE_STRING_W) != String::npos) return false;
	// with room for two lines, the word breaks after the sign
	const bool room = rgn.h >= 2 * LineHeight && !(alignment & IE_FONT_SINGLE_LINE);
	if (room && word.find_first_of(u"/-") != String::npos) return false;
	const float width = WordWidth(word);
	const float scale = rgn.w / width;
	if (width <= rgn.w || scale < NARROWEST) return false;
	for (const char16_t letter : word) {
		if (!GetGlyph(letter).enlarged.picture) return false;
	}

	int y = rgn.y;
	if (alignment & IE_FONT_ALIGN_MIDDLE) {
		y += (rgn.h - LineHeight) / 2;
	} else if (alignment & IE_FONT_ALIGN_BOTTOM) {
		y += rgn.h - LineHeight;
	}
	float pen = 0;
	for (size_t i = 0; i < word.length(); ++i) {
		const Glyph& glyph = GetGlyph(word[i]);
		const auto& letter = glyph.enlarged;
		if (i > 0) pen -= GetKerningOffset(word[i - 1], word[i]);
		const Font& owner = spare && FindGlyph(word[i]) != &glyph ? *spare : *this;
		Color color = colors ? colors->fg : owner.plainColor;
		if (color.a == 0) color.a = 255;
		VideoDriver->BlitGlyph(letter.picture, rgn.x + (pen + letter.x) * scale, y + letter.y, letter.w * scale, letter.h, color);
		pen += glyph.advance;
	}
	return true;
}

size_t Font::Print(Region rgn, const String& string, ieByte alignment, const PrintColors* colors, Point* point) const
{
	if (source) return source->Print(rgn, string, alignment, colors, point);
	if (NeedsCapital(string)) return Print(rgn, WithCapital(string), alignment, colors, point);
	if (rgn.size.IsInvalid()) return 0;

	Point p = point ? *point : Point();
	if (rgn.h < LineHeight && VideoDriver->GuiDensity() > 1) {
		// the lines of the sharp fonts can be higher than a control: put the letters in the middle of it
		alignment = (alignment & ~(IE_FONT_ALIGN_TOP | IE_FONT_ALIGN_BOTTOM)) | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE;
	}
	if (alignment & (IE_FONT_ALIGN_MIDDLE | IE_FONT_ALIGN_BOTTOM)) {
		// we assume that point will be an offset from midde/bottom position
		Size stringSize;
		if (alignment & IE_FONT_SINGLE_LINE) {
			// we can optimize single lines without StringSize()
			stringSize.h = LineHeight;
		} else {
			stringSize = rgn.size;
			StringSizeMetrics metrics = { stringSize, 0, 0, true };
			stringSize = StringSize(string, &metrics);
			if (alignment & IE_FONT_NO_CALC && metrics.numChars < string.length()) {
				// PST GUISTORE, not sure what else
				stringSize.h = rgn.h;
			}
		}

		// important: we must do this adjustment even if it leads to -p.y!
		// some labels depend on this behavior (BG2 GUIINV) :/
		if (alignment & IE_FONT_ALIGN_MIDDLE) {
			p.y += (rgn.h - stringSize.h) / 2;
		} else { // bottom alignment
			p.y += rgn.h - stringSize.h;
		}
	}

	size_t ret = PrintNarrow(string, rgn, alignment, colors) ? string.length() : RenderText(string, rgn, alignment, colors, &p);

	if (point) {
		*point = p;
	}
	return ret;
}

size_t Font::StringSizeWidth(const String& string, size_t width, size_t* numChars) const
{
	if (source) return source->StringSizeWidth(string, width, numChars);
	if (NeedsCapital(string)) return StringSizeWidth(WithCapital(string), width, numChars);
	float size = 0;
	size_t i = 0;
	size_t length = string.length();
	for (; i < length; ++i) {
		wchar_t c = string[i];
		if (c == u'\n') {
			break;
		}

		float chrW = Advance(string, i);
		if (i > 0) {
			chrW -= GetKerningOffset(string[i - 1], string[i]);
		}

		if (width > 0 && size + chrW >= width) {
			break;
		}

		size += chrW;
	}

	if (numChars) {
		*numChars = i;
	}
	return static_cast<size_t>(std::ceil(size));
}

Size Font::StringSize(const String& string, StringSizeMetrics* metrics) const
{
	if (source) return source->StringSize(string, metrics);
	if (NeedsCapital(string)) return StringSize(WithCapital(string), metrics);
	if (!string.length()) return Size();
#define WILL_WRAP(val) \
	(stop && stop->w && lineW + (val) > stop->w)

#define APPEND_TO_LINE(val) \
	lineW += val; \
	charCount = i + 1; \
	val = 0

	ieWord lines = 1;
	float w = 0, lineW = 0, wordW = 0, spaceW = 0;
	bool newline = false, eos = false, ws = false, forceBreak = false;
	size_t i = 0, charCount = 0;
	// with the sharp fonts, a word that is too long for a line breaks after a slash or a hyphen, if it has one
	size_t sign = 0;
	float signW = 0;
	const Size* stop = metrics ? &metrics->size : nullptr;
	for (; i < string.length(); i++) {
		const float advance = Advance(string, i);
		eos = (i == string.length() - 1);
		ws = std::iswspace(string[i]);
		if (!ws) {
			float chrW = advance;
			if (lineW > 0) { // kerning
				chrW -= GetKerningOffset(string[i - 1], string[i]);
			}
			if (lineW == 0 && wordW > 0 && WILL_WRAP(wordW + chrW) && metrics->forceBreak && wordW <= stop->w) {
				// the word is longer than the line allows, but we allow a break mid-word
				forceBreak = true;
				newline = true;
				if (signW > 0) {
					// continue after the sign
					i = sign;
					wordW = signW;
					chrW = 0;
					eos = false;
				}
				APPEND_TO_LINE(wordW);
				if (signW > 0) ++charCount; // the count includes the next letter, see below
				signW = 0;
			}
			wordW += chrW;
			// spaceW is the *cumulative* whitespace between the 2 words
			wordW += spaceW;
			spaceW = 0;
			if (!newline && (string[i] == u'/' || string[i] == u'-') && GetGlyph(string[i]).enlarged.picture) {
				sign = i;
				signW = wordW;
			}
		} // no else
		if (ws || eos) {
			signW = 0;
			if (WILL_WRAP(spaceW + wordW)) {
				newline = true;
			} else {
				if (string[i] == u'\n') {
					// always append *everything* if there is \n
					lineW += spaceW; // everything else appended later
					newline = true;
				} else if (ws && string[i] != u'\r') {
					spaceW += advance;
				}
				APPEND_TO_LINE(wordW);
			}
		}

		if (newline || eos) {
			w = std::max(w, lineW);
			if (stop) {
				if (stop->h && (LineHeight * (lines + 1)) > stop->h) {
					break;
				}
				if (eos && stop->w && wordW < stop->w) {
					// its possible the last word of string is longer than any of the previous lines
					w = std::max(w, wordW);
				}
			} else {
				w = std::max(w, wordW);
			}

			if (metrics && metrics->numLines > 0 && metrics->numLines <= lines) {
				break;
			}

			if (newline) {
				newline = false;
				lines++;
				lineW = 0;
				spaceW = 0;
			}
		}
	}
#undef WILL_WRAP
#undef APPEND_TO_LINE

	w += ((w == 0 && wordW == 0) || !newline) ? spaceW : 0;

	if (metrics) {
		if (forceBreak) charCount--;
		metrics->forceBreak = forceBreak;
		metrics->numChars = charCount;
		metrics->size = Size(static_cast<int>(std::ceil(w)), (LineHeight * lines));
		metrics->numLines = lines;
		if (InDebugMode(DebugMode::FONTS)) {
			assert(metrics->numChars <= string.length());
			assert(w <= stop->w);
		}
		return metrics->size;
	}

	return Size(static_cast<int>(std::ceil(w)), (LineHeight * lines));
}

}
