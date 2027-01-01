// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BAMFontManager.h"

#include "BAMImporter.h"
#include "Palette.h"
#include "Sprite2D.h"

#include "Video/Video.h"

using namespace GemRB;

// bgturn: own portrait icon for the status "Casting" (PI_CASTING in Actor.cpp).
// The states font shows the icon n as the character n + 66.
static const ieWord castingIconChr = 180 + 66;
static const int castingIconSize = 13;
static const char* const castingIconArt[castingIconSize] = {
	"......w......",
	"...y..y..y...",
	"....yyWyy....",
	"..ywyWWWywy..",
	"....yyWyy....",
	"..k.kyky.k...",
	".khkhkhkhk...",
	".khkhkhkhk.k.",
	".khhhhhhhkkhk",
	".khhhhhhhhhk.",
	".kdhhhhhhhk..",
	"..kdhhhhhk...",
	"..kddhhhdk...",
};

// Make the icon with the nearest colors of the font palette, because the palettes of the games are different.
static Holder<Sprite2D> MakeCastingIcon(const Holder<Palette>& pal)
{
	struct ArtColor {
		char key;
		Color color;
	};
	static const ArtColor artColors[] = {
		{ 'k', Color(90, 57, 24, 255) }, // outline
		{ 'h', Color(247, 214, 156, 255) }, // hand
		{ 'd', Color(206, 156, 90, 255) }, // hand, shadow
		{ 'y', Color(255, 222, 49, 255) }, // spark
		{ 'w', Color(255, 255, 198, 255) }, // spark, light
		{ 'W', Color(255, 255, 255, 255) }, // spark, center
	};

	uint8_t* pixels = static_cast<uint8_t*>(calloc(castingIconSize * castingIconSize, 1));
	for (int y = 0; y < castingIconSize; ++y) {
		for (int x = 0; x < castingIconSize; ++x) {
			const ArtColor* art = nullptr;
			for (const auto& ac : artColors) {
				if (ac.key == castingIconArt[y][x]) art = &ac;
			}
			if (!art) continue; // index 0 is transparent
			int best = 1;
			int bestDist = -1;
			for (int i = 1; i < 256; ++i) {
				const Color& c = pal->GetColorAt(i);
				int dr = c.r - art->color.r;
				int dg = c.g - art->color.g;
				int db = c.b - art->color.b;
				int dist = dr * dr + dg * dg + db * db;
				if (bestDist < 0 || dist < bestDist) {
					best = i;
					bestDist = dist;
				}
			}
			pixels[y * castingIconSize + x] = static_cast<uint8_t>(best);
		}
	}
	PixelFormat fmt = PixelFormat::Paletted8Bit(pal, true, 0);
	Holder<Sprite2D> spr = VideoDriver->CreateSprite(Region(0, 0, castingIconSize, castingIconSize), pixels, fmt);
	// same position as the icons of the game
	spr->Frame.y = castingIconSize;
	return spr;
}

// A font of the game in a different size. Each pixel of a letter is a square, as in the game.
class ScaledFont : public Font {
	const float scale;

public:
	ScaledFont(Holder<Palette> pal, ieWord lineHeight, ieWord baseline, bool background, const FontLook& look)
		: Font(std::move(pal), lineHeight, baseline, background), scale(look.scale / 100.0F)
	{
		plainColor = look.color;
	}

	void CreateGlyph(ieWord chr, const Holder<Sprite2D>& spr)
	{
		const int width = spr->Frame.w;
		const int height = spr->Frame.h;
		CreateGlyphForCharSprite(chr, spr, width * scale);

		const int density = VideoDriver->GuiDensity();
		const auto* src = static_cast<const uint8_t*>(spr->LockSprite());
		auto* pixels = static_cast<uint8_t*>(malloc(size_t(width) * height * density * density * 4));
		uint8_t* dest = pixels;
		for (int y = 0; y < height * density; ++y) {
			for (int x = 0; x < width * density; ++x) {
				const uint8_t index = src[y / density * width + x / density];
				// a font with a background has the cover of the pixel in the index, the other fonts have a color
				// index 0 is transparent: its color must not show at the edge of a letter
				const Color c = background ? ColorWhite : index ? palette->GetColorAt(index) :
										  ColorBlack;
				*dest++ = c.r;
				*dest++ = c.g;
				*dest++ = c.b;
				*dest++ = background ? index : (index ? 0xff : 0);
			}
		}
		spr->UnlockSprite();
		static const PixelFormat fmt(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
		Glyph::EnlargedGlyph enlarged;
		enlarged.picture = VideoDriver->CreateSprite(Region(0, 0, width * density, height * density), pixels, fmt);
		enlarged.y = Baseline - spr->Frame.y * scale;
		enlarged.w = width * scale;
		enlarged.h = height * scale;
		SetEnlarged(chr, enlarged);
	}
};

BAMFontManager::~BAMFontManager(void)
{
	delete bamImp;
}

BAMFontManager::BAMFontManager(void)
{
	bamImp = new BAMImporter();
}

bool BAMFontManager::Import(DataStream* stream)
{
	resRef = stream->filename;
	// compare only first 6 chars so we can match states2 or others
	if (resRef.BeginsWith("STATES")) {
		isStateFont = true;
	}

	str = nullptr; // hand ownership over to bamImp
	return bamImp->Open(stream);
}

Holder<Font> BAMFontManager::GetFont(unsigned short /*ptSize*/, FontStyle /*style*/, bool background, const FontLook& look)
{
	auto af = bamImp->GetAnimationFactory(resRef, false); // released by BAMFont
	// FIXME: this test only exists to let the minimal test pass
	// we should maybe instead use a *valid* font for such a "test"
	if (af->GetFrame(0) == nullptr) {
		return nullptr;
	}

	if (af->GetFrameCount() == 0) return NULL; // the minimal test will explode without this...
	bool isNumeric = (af->GetCycleCount() <= 1);


	if (isStateFont) {
		// Hack to work around original data where the "top row icons" have inverted x and y positions (ie level up icon)
		// isStateFont is set in Open() and simply compares the first 6 characters of the file with "STATES"
		// since state icons should all be the same size/position we can just take the position of the first one
		static const ieWord topIconCycles[] = { 254 /* level up icon */, 153 /* dialog icon */, 154 /* store icon */, 37 /* separator glyph (like '-')*/ };
		for (size_t i = 0; i < 3; i++) {
			Holder<Sprite2D> spr = af->GetFrame(0, topIconCycles[i]);
			if (spr->Frame.x > 0) // not all datasets are messed up here
				spr->Frame.y = spr->Frame.x;
		}
	}

	// Cycles 0 and 1 of a BAM appear to be "magic" glyphs
	// I think cycle 1 is for determining line height (it appears to be a cursor)
	// this is important because iterating the initials font would give an incorrect LineHeight
	// initials should still have 13 for the line height because they have a descent that covers
	// multiple lines (2 in BG2). Numeric and state fonts don't possess these magic glyphs,
	// but it is harmless to use them the same way
	ieWord baseLine = 0;
	ieWord lineHeight = 0;
	if (isNumeric) {
		baseLine = 0;
		lineHeight = af->GetFrame(0)->Frame.h;
	} else {
		baseLine = af->GetFrame(0, 0)->Frame.h;
		lineHeight = af->GetFrame(0, 1)->Frame.h;
	}

	auto pal = af->GetFrameWithoutCycle(0)->GetPalette();
	Holder<Font> fnt;
	Holder<ScaledFont> scaled;
	if (look.scale) {
		const int line = look.lineHeight ? look.lineHeight : lineHeight * look.scale / 100;
		const int base = std::min(line, (baseLine * look.scale + 50) / 100);
		scaled = MakeHolder<ScaledFont>(pal, line, base, background, look);
		fnt = scaled;
	} else {
		fnt = MakeHolder<Font>(pal, lineHeight, baseLine, background);
	}

	std::map<Sprite2D*, ieWord> tmp;
	for (ieWord cycle = 0; cycle < af->GetCycleCount(); cycle++) {
		for (ieWord frame = 0; frame < af->GetCycleSize(cycle); frame++) {
			Holder<Sprite2D> spr = af->GetFrame(frame, cycle);
			assert(spr);

			ieWord chr = '\0';
			if (isNumeric) {
				chr = frame + '0';
			} else {
				chr = ((frame << 8) | (cycle & 0x00ff)) + 1;
			}
			Sprite2D* key = spr.get();
			auto i = tmp.find(key);
			// the game has no own icon at this place, only a copy of another glyph
			if (isStateFont && chr == castingIconChr && i != tmp.end()) {
				fnt->CreateGlyphForCharSprite(chr, MakeCastingIcon(pal));
				continue;
			}
			if (i != tmp.end()) {
				// optimization for when glyphs are shared between cycles
				// just alias the existing character
				// this is very useful for chopping out huge chunks of unused character ranges
				fnt->CreateAliasForChar(i->second, chr);
			} else {
				if (scaled) {
					scaled->CreateGlyph(chr, spr);
				} else {
					fnt->CreateGlyphForCharSprite(chr, spr);
				}
				tmp[key] = chr;
			}
		}
	}

	return fnt;
}
