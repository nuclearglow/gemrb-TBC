// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TTFFont.h"

#include "Interface.h"
#include "Sprite2D.h"

#include "Logging/Logging.h"
#include "Strings/Iconv.h"
#include "Video/Video.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <utility>

namespace GemRB {

// alias to the basic space character instead, so we get sane data
// avoids crashes on UTF-8 version of the japanese translation, where
// typical fonts lack several glyphs, including U+3000 (ideographic space)
const Glyph& TTFFont::AliasBlank(ieWord chr) const
{
	const_cast<TTFFont*>(this)->CreateAliasForChar(32, chr);
	return Font::GetGlyph(chr);
}

// The small glyph gives the size for the layout. The display shows the glyph with the pixels of the GUI.
const Glyph& TTFFont::CreateEnlargedGlyph(ieWord chr, FT_UInt index, const Holder<Sprite2D>& spr)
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
	if (!core->TLKEncoding.multibyte) {
		char* oldchar = (char*) &chr;
		ieWord unicodeChr = 0;
		char* newchar = (char*) &unicodeChr;
		size_t in = (core->TLKEncoding.widechar) ? 2 : 1;
		size_t out = 2;

		// TODO: make this work on BE systems
		// TODO: maybe we want to work with non-unicode fonts?
		iconv_t cd = iconv_open("UTF-16LE", core->TLKEncoding.encoding.c_str());
		size_t ret = portableIconv(cd, &oldchar, &in, &newchar, &out);

		if (ret != GEM_OK) {
			Log(ERROR, "FONT", "iconv error: {}", errno);
		}
		iconv_close(cd);
		chr = unicodeChr;
	}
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
	FT_UInt index = FT_Get_Char_Index(face, chr);
	if (!index) {
		return AliasBlank(chr);
	}

	const int density = VideoDriver->GuiDensity();
	if (density > 1) FT_Set_Pixel_Sizes(face, 0, pxSize);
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
	if (density > 1) return const_cast<TTFFont*>(this)->CreateEnlargedGlyph(chr, index, spr);
	const Glyph& ret = const_cast<TTFFont*>(this)->CreateGlyphForCharSprite(chr, spr, FT_CEIL(glyph->advance.x), glyph->bitmap_left);
	return ret;
}

float TTFFont::GetKerningOffset(ieWord leftChr, ieWord rightChr) const
{
	if (!FT_HAS_KERNING(face)) return 0;
	const int density = VideoDriver->GuiDensity();
	if (density > 1) FT_Set_Pixel_Sizes(face, 0, pxSize * density);
	FT_UInt leftIndex = FT_Get_Char_Index(face, leftChr);
	FT_UInt rightIndex = FT_Get_Char_Index(face, rightChr);
	FT_Vector kerning = { 0, 0 };
	// FT_KERNING_DEFAULT is "grid fitted". we will end up with a scaled multiple of 64
	FT_Error error = FT_Get_Kerning(face, leftIndex, rightIndex, FT_KERNING_DEFAULT, &kerning);
	if (error) {
		LogFTError(error);
		return 0;
	}
	// kerning is in 26.6 format. basically divide by 64 to get the number of pixels.
	return static_cast<float>(-kerning.x / 64) / density;
}

TTFFont::TTFFont(Holder<Palette> pal, FT_Face face, int pxSize, int lineheight, int baseline, const FontLook& look)
	: Font(std::move(pal), lineheight, baseline, false), face(face), pxSize(pxSize), edge(look.edge)
{
	plainColor = look.color;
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
