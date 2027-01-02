// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TTFFont.h"

#include "Interface.h"
#include "Sprite2D.h"
#include "TTFFontManager.h"

#include "Logging/Logging.h"
#include "Video/Video.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace GemRB {

// The text has Unicode letters, but a game without an encoding file has the letters of a code page.
// Western games have dashes, quotes and three dots at 0x80 to 0x9f.
static ieWord UnicodeLetter(ieWord chr)
{
	constexpr ieWord FIRST = 0x80;
	constexpr ieWord HALF = 0xbd; // the number of attacks has this sign. No language uses the letter of this code often
	constexpr ieWord UPPER_FF = 0x178; // the capital letter of 0xff, if a control shows its text in capital letters
	using Letters = EncodingStruct::Letters;
	const Letters page = core->TLKEncoding.letters;
	if (page == Letters::Cyrillic && chr == UPPER_FF) return 0x42f;
	if (chr < FIRST || chr > 0xff || chr == HALF) return chr;

	static const String letters = [page] {
		// the codes that a code page does not use
		static const struct {
			const char* name;
			StringView unused;
		} pages[] = { { "CP1252", "\x81\x8d\x8f\x90\x9d" }, { "CP1250", "\x81\x83\x88\x90\x98" }, { "CP1251", "\x98" }, { "CP1254", "\x81\x8d\x8e\x8f\x90\x9d\x9e" } };
		const auto& own = pages[static_cast<int>(page)];
		const std::string unused(own.unused.c_str(), own.unused.length());
		EncodingStruct encoding;
		encoding.encoding = own.name;
		String all;
		for (int i = FIRST; i <= 0xff; ++i) {
			const char letter = static_cast<char>(i);
			all += unused.find(letter) == std::string::npos ? StringFromEncodedView(StringView(&letter, 1), encoding) : String(1, char16_t(i));
		}
		return all;
	}();
	return size_t(chr - FIRST) < letters.length() ? letters[chr - FIRST] : chr;
}

// alias to the basic space character instead, so we get sane data
// avoids crashes on UTF-8 version of the japanese translation, where
// typical fonts lack several glyphs, including U+3000 (ideographic space)
const Glyph& TTFFont::AliasBlank(ieWord chr) const
{
	const_cast<TTFFont*>(this)->CreateAliasForChar(32, chr);
	return Font::GetGlyph(chr);
}

// The small glyph gives the size for the layout. The display shows the glyph with the pixels of the GUI.
const Glyph& TTFFont::CreateEnlargedGlyph(FT_Face face, ieWord chr, FT_UInt index, const Holder<Sprite2D>& spr)
{
	const float density = VideoDriver->GuiDensity();
	float advance = FT_CEIL(face->glyph->advance.x);
	const int left = face->glyph->bitmap_left;
	FT_Set_Pixel_Sizes(face, 0, pxSize * VideoDriver->GuiDensity());
	if (FT_Load_Glyph(face, index, FT_LOAD_NO_HINTING) || FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL)) {
		return CreateGlyphForCharSprite(chr, spr, advance, left);
	}

	const FT_GlyphSlot glyph = face->glyph;
	const FT_Bitmap& bitmap = glyph->bitmap;
	advance = static_cast<float>(glyph->linearHoriAdvance) / 65536.0F / density;
	// the text color changes the white of the letter, but not the black of the edge
	const int pad = edge && bitmap.width ? VideoDriver->GuiDensity() : 0;
	const int width = bitmap.width + 2 * pad;
	const int height = bitmap.rows + 2 * pad;
	const auto cover = [&bitmap](int x, int y) {
		const bool inside = x >= 0 && y >= 0 && x < int(bitmap.width) && y < int(bitmap.rows);
		return inside ? int(bitmap.buffer[ptrdiff_t(y) * bitmap.pitch + x]) : 0;
	};
	auto* pixels = static_cast<uint8_t*>(malloc(size_t(width) * height * 4));
	uint8_t* dest = pixels;
	for (int y = -pad; y < height - pad; ++y) {
		for (int x = -pad; x < width - pad; ++x) {
			const int letter = cover(x, y);
			int black = 0;
			for (int dy = -pad; dy <= pad; ++dy) {
				for (int dx = -pad; dx <= pad; ++dx) {
					if (dx * dx + dy * dy <= pad * pad) black = std::max(black, cover(x + dx, y + dy));
				}
			}
			const int alpha = letter + black * (255 - letter) / 255;
			const uint8_t light = pad && alpha ? letter * 255 / alpha : 0xff;
			*dest++ = light;
			*dest++ = light;
			*dest++ = light;
			*dest++ = alpha;
		}
	}
	static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
	Glyph::EnlargedGlyph enlarged;
	enlarged.picture = VideoDriver->CreateSprite(Region(0, 0, width, height), pixels, fmt);
	enlarged.x = (glyph->bitmap_left - pad) / density;
	enlarged.y = Baseline - (glyph->bitmap_top + pad) / density;
	enlarged.w = width / density;
	enlarged.h = height / density;
	const Glyph& result = CreateGlyphForCharSprite(chr, spr, advance, left);
	SetEnlarged(chr, enlarged);
	return result;
}

const Glyph& TTFFont::GetGlyph(ieWord chr) const
{
	// first check if the glyph already exists
	const Glyph* g = FindGlyph(chr);
	if (g) {
		return *g;
	}

	// attempt to generate glyph

	// TODO: fix the font styles!
	/*
	// currently gemrb has exclusive styles...
	// TODO: make styles ORable
	style = NORMAL;
	if ( face->style_flags & FT_STYLE_FLAG_ITALIC ) {
		style = ITALIC;
	}
	if ( face->style_flags & FT_STYLE_FLAG_BOLD ) {
		// bold overrides italic
		// TODO: allow bold and italic together
		style = BOLD;
	}

	glyph_overhang = face->size->metrics.y_ppem / 10;
	// x offset = cos(((90.0-12)/360)*2*M_PI), or 12 degree angle
	glyph_italics = 0.207f;
	glyph_italics *= height;
	*/
	FT_Error error = 0;
	const ieWord letter = UnicodeLetter(chr);
	FT_Face face = this->face;
	FT_UInt index = FT_Get_Char_Index(face, letter);
	for (size_t i = 0; !index && i < FallbackFaces().size(); ++i) {
		face = FallbackFaces()[i];
		index = FT_Get_Char_Index(face, letter);
	}
	if (!index) {
		return AliasBlank(chr);
	}

	const int density = VideoDriver->GuiDensity();
	if (density > 1 || face != this->face) FT_Set_Pixel_Sizes(face, 0, pxSize);
	error = FT_Load_Glyph(face, index, FT_LOAD_DEFAULT | FT_LOAD_TARGET_MONO);
	if (error) {
		LogFTError(error);
		return AliasBlank(chr);
	}

	FT_GlyphSlot glyph = face->glyph;
	/*
	FT_Glyph_Metrics* metrics = &glyph->metrics;
	//int maxx, yoffset;
	if ( FT_IS_SCALABLE( face ) ) {
		// Get the bounding box
		maxx = FT_FLOOR(metrics->horiBearingX) + FT_CEIL(metrics->width);
		yoffset = ascent - FT_FLOOR(metrics->horiBearingY);
	} else {
		// Get the bounding box for non-scalable format.
		// Again, freetype2 fills in many of the font metrics
		// with the value of 0, so some of the values we
		// need must be calculated differently with certain
		// assumptions about non-scalable formats.

		maxx = FT_FLOOR(metrics->horiBearingX) + FT_CEIL(metrics->horiAdvance);
		yoffset = 0;
	}

	// TODO: handle styles for fonts that dont do it themselves

	 FIXME: maxx is currently unused.
	 glyph spacing is non-existent right now
	 font styles are non functional too
	 */

	const FT_Bitmap* bitmap;
	uint8_t* pixels = NULL;

	/* Render the glyph */
	error = FT_Render_Glyph(glyph, FT_RENDER_MODE_NORMAL);
	if (error) {
		LogFTError(error);
		return AliasBlank(chr);
	}

	bitmap = &glyph->bitmap;

	Size sprSize(bitmap->width, bitmap->rows);

	/* Ensure the width of the pixmap is correct. On some cases,
	 * freetype may report a larger pixmap than possible.*/
	/*
	if (sprSize.w > maxx) {
		sprSize.w = maxx;
	}*/

	if (sprSize.IsInvalid()) {
		return AliasBlank(chr);
	}

	pixels = (uint8_t*) malloc(sprSize.w * sprSize.h);
	uint8_t* dest = pixels;
	const uint8_t* src = bitmap->buffer;

	for (int row = 0; row < sprSize.h; row++) {
		// TODO: handle italics. we will need to offset the row by font->glyph_italics * row i think.
		memcpy(dest, src, sprSize.w);
		dest += sprSize.w;
		src += bitmap->pitch;
	}
	// assert that we fill the buffer exactly
	assert((dest - pixels) == (sprSize.w * sprSize.h));

	// TODO: do an underline if requested

	Region r(glyph->bitmap_left, glyph->bitmap_top, sprSize.w, sprSize.h);
	PixelFormat fmt = PixelFormat::Paletted8Bit(palette, true, 0);
	Holder<Sprite2D> spr = VideoDriver->CreateSprite(r, pixels, fmt);
	// the rendered bitmap is only the ink; the pen has to move by the advance and
	// the ink has to sit at the left side bearing, or the glyphs run into each other
	// FIXME: casting away const
	if (density > 1) return const_cast<TTFFont*>(this)->CreateEnlargedGlyph(face, chr, index, spr);
	const Glyph& ret = const_cast<TTFFont*>(this)->CreateGlyphForCharSprite(chr, spr, FT_CEIL(glyph->advance.x), glyph->bitmap_left);
	return ret;
}

float TTFFont::GetKerningOffset(ieWord leftChr, ieWord rightChr) const
{
	if (!FT_HAS_KERNING(face)) return 0;
	const int density = VideoDriver->GuiDensity();
	if (density > 1) FT_Set_Pixel_Sizes(face, 0, pxSize * density);
	FT_UInt leftIndex = FT_Get_Char_Index(face, UnicodeLetter(leftChr));
	FT_UInt rightIndex = FT_Get_Char_Index(face, UnicodeLetter(rightChr));
	if (!leftIndex || !rightIndex) return 0; // a letter of a fallback font
	FT_Vector kerning = { 0, 0 };
	FT_Error error = FT_Get_Kerning(face, leftIndex, rightIndex, FT_KERNING_UNFITTED, &kerning);
	if (error) {
		LogFTError(error);
		return 0;
	}
	// kerning is in 26.6 format. basically divide by 64 to get the number of pixels.
	return -kerning.x / 64.0F / density;
}

ieWord TTFFont::CapitalLetter(ieWord chr) const
{
	// a letter of the text file has the code of its code page
	const ieWord letter = UnicodeLetter(chr);
	const ieWord upper = Font::CapitalLetter(letter);
	return upper == letter ? chr : upper;
}

TTFFont::TTFFont(Holder<Palette> pal, FT_Face face, int pxSize, int lineheight, int baseline, const FontLook& look)
	: Font(std::move(pal), lineheight, baseline, false), face(face), pxSize(pxSize), edge(look.edge)
{
	plainColor = look.color;
	capital = look.capital;
	FT_Reference_Face(face); // retain the face or the font manager will destroy it
	// ttf fonts dont produce glyphs for whitespace
	PixelFormat fmt = PixelFormat::Paletted8Bit(palette);
	Holder<Sprite2D> blank = VideoDriver->CreateSprite(Region(), nullptr, fmt);
	// blank for returning when there is an error
	// TODO: ttf fonts have a "box" glyph they use for this
	CreateGlyphForCharSprite(0, blank);

	// the space glyph has no ink, so its width has to come from the face's advance
	int spaceWidth = LineHeight * 0.25;
	FT_UInt spaceIndex = FT_Get_Char_Index(face, ' ');
	if (spaceIndex && !FT_Load_Glyph(face, spaceIndex, FT_LOAD_DEFAULT | FT_LOAD_TARGET_MONO)) {
		spaceWidth = FT_CEIL(face->glyph->advance.x);
	}
	if (core->TLKEncoding.zerospace) wordSpace = spaceWidth;
	blank->Frame.w = core->TLKEncoding.zerospace ? 1 : spaceWidth;
	CreateGlyphForCharSprite(' ', blank);
	blank->Frame.w *= 4;
	CreateGlyphForCharSprite('\t', blank);
}

TTFFont::~TTFFont()
{
	FT_Done_Face(face);
}

}
