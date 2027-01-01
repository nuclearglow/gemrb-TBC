// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TTFFontManager.h"

#include "GameData.h"
#include "Palette.h"
#include "TTFFont.h"

namespace GemRB {

struct CoreSettings;

FT_Library library = NULL;
static std::vector<FT_Face> fallbacks;

static void loadFT(const CoreSettings&)
{
	FT_Error error = FT_Init_FreeType(&library);
	if (error) {
		LogFTError(error);
	}
}

static void destroyFT()
{
	for (FT_Face face : fallbacks) FT_Done_Face(face);
	fallbacks.clear();
	if (library) {
		FT_Done_FreeType(library);
		library = NULL;
	}
}

const std::vector<FT_Face>& FallbackFaces()
{
	static bool loaded = false;
	if (loaded) return fallbacks;
	loaded = true;
	// Latin, Cyrillic and Greek, then Chinese, Japanese and Korean
	for (const char* name : { "hdtext", "hdasia" }) {
		auto manager = gamedata->GetResourceHolder<FontManager>(StringView(name), true, IE_TTF_CLASS_ID);
		const auto* ttf = dynamic_cast<const TTFFontManager*>(manager.get());
		if (!ttf || !ttf->Face()) continue;
		FT_Reference_Face(ttf->Face());
		fallbacks.push_back(ttf->Face());
	}
	return fallbacks;
}

TTFFontManager::~TTFFontManager(void)
{
	Close();
}

bool TTFFontManager::Import(DataStream* stream)
{
	Close();
	if (stream) {
		FT_Error error;
		ftStream = new std::remove_pointer_t<FT_Stream> {};
		ftStream->read = [](FT_Stream TTFStream, unsigned long offset, unsigned char* buffer, unsigned long count)
			-> unsigned long {
			DataStream* dstream = static_cast<DataStream*>(TTFStream->descriptor.pointer);
			dstream->Seek(offset, GEM_STREAM_START);
			return dstream->Read(buffer, count);
		};

		ftStream->close = [](FT_Stream TTFStream) {
			delete static_cast<DataStream*>(TTFStream->descriptor.pointer);
			delete TTFStream;
		};

		DataStream* clone = stream->Clone();
		ftStream->descriptor.pointer = clone;
		ftStream->pos = clone->GetPos();
		ftStream->size = clone->Size();

		FT_Open_Args args = FT_Open_Args();
		args.flags = FT_OPEN_STREAM;
		args.stream = ftStream;

		error = FT_Open_Face(library, &args, 0, &face);
		if (error) {
			LogFTError(error);
			Close();
			return false;
		}

		// we always convert to UTF-16
		// TODO: maybe we should allow an override encoding?
		FT_Select_Charmap(face, FT_ENCODING_UNICODE);
		return true;
	}
	return false;
}

void TTFFontManager::Close()
{
	if (face) {
		FT_Done_Face(face);
		face = nullptr;
	}
}

Holder<Font> TTFFontManager::GetFont(unsigned short pxSize, FontStyle /*style*/, bool /*background*/, const FontLook& look)
{
	Holder<Palette> pal = MakeHolder<Palette>(ColorWhite, ColorBlack);

	Palette::Colors buffer;
	// FIXME: we probably dont need to do this
	// Font already can do blending between fg and bg colors
	for (int i = 1; i < 256; ++i) {
		auto c = pal->GetColorAt(i);
		unsigned int m = (c.r + c.g + c.b) / 3;
		if (m > 2) {
			int tmp = m * 2;
			c.a = std::min(tmp, 0xff);
		} else {
			c.a = 0;
		}
		buffer[i] = c;
	}

	pal->CopyColors(1, buffer.cbegin() + 1, buffer.cend());

	FT_Error error = 0;
	ieWord lineHeight = 0, baseline = 0;
	/* Make sure that our font face is scalable (global metrics) */
	if (FT_IS_SCALABLE(face)) {
		FT_Fixed scale;
		/* Set the character size and use default DPI (72) */
		error = FT_Set_Pixel_Sizes(face, 0, pxSize);
		if (error) {
			LogFTError(error);
		} else {
			/* Get the scalable font metrics for this font */
			scale = face->size->metrics.y_scale;
			baseline = FT_CEIL(FT_MulFix(face->ascender, scale));
			int descent = FT_CEIL(FT_MulFix(face->descender, scale));
			lineHeight = baseline - descent;
			//font->lineskip = FT_CEIL(FT_MulFix(face->height, scale));
			//font->underline_offset = FT_FLOOR(FT_MulFix(face->underline_position, scale));
			//font->underline_height = FT_FLOOR(FT_MulFix(face->underline_thickness, scale));
		}
	} else {
		/* Non-scalable font case.  ptsize determines which family
		 * or series of fonts to grab from the non-scalable format.
		 * It is not the point size of the font.
		 * */
		if (pxSize >= face->num_fixed_sizes)
			pxSize = face->num_fixed_sizes - 1;

		error = FT_Set_Pixel_Sizes(face,
					   face->available_sizes[pxSize].height,
					   face->available_sizes[pxSize].width);

		if (error) {
			LogFTError(error);
		}
		/* With non-scalable fonts, Freetype2 likes to fill many of the
		 * font metrics with the value of 0.  The size of the
		 * non-scalable fonts must be determined differently
		 * or sometimes cannot be determined.
		 * */

		lineHeight = face->available_sizes[pxSize].height;
		//font->lineskip = FT_CEIL(font->ascent);
		//font->underline_offset = FT_FLOOR(face->underline_position);
		//font->underline_height = FT_FLOOR(face->underline_thickness);
	}

	if (look.lineHeight) {
		// the text stays in the middle of its line
		baseline = static_cast<ieWord>(std::max(0, baseline + (look.lineHeight - lineHeight) / 2));
		lineHeight = look.lineHeight;
		// a control can be less high than its line: the capital letters are in the middle
		if (FT_Load_Char(face, 'H', FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) == 0) {
			const int height = static_cast<int>(FT_CEIL(face->glyph->metrics.height));
			baseline = static_cast<ieWord>(std::min(int(baseline), (lineHeight + height) / 2));
		}
		// the last line of a control must show the lower part of the letters
		if (FT_Load_Char(face, 'g', FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) == 0) {
			const FT_Glyph_Metrics& metrics = face->glyph->metrics;
			const int below = static_cast<int>(metrics.height - metrics.horiBearingY) / 64;
			baseline = static_cast<ieWord>(std::min(int(baseline), lineHeight - below));
		}
	}
	return MakeHolder<TTFFont>(pal, face, pxSize, lineHeight, baseline, look);
}

}

#include "plugindef.h"

GEMRB_PLUGIN(0x3AD6427C, "TTF Font Importer")
PLUGIN_IE_RESOURCE(TTFFontManager, "ttf", (ieWord) IE_TTF_CLASS_ID)
PLUGIN_INITIALIZER(loadFT)
PLUGIN_CLEANUP(destroyFT)
END_PLUGIN()
