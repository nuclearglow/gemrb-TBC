// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GemRB_FontManager_h
#define GemRB_FontManager_h

#include "exports.h"

#include "Resource.h"
#include "TypeID.h"

#include "GUI/TextSystem/Font.h"

namespace GemRB {

/** More properties of a TTF font. A BAM font uses them only if it has a scale. */
struct FontLook {
	ieWord lineHeight = 0; // 0: the line height of the font file
	Color color = ColorWhite; // of a text that has no color
	bool edge = false; // a black edge, for a text on a map
	bool capital = false; // a text starts with a capital letter
	int scale = 0; // BAM font, GUI with more pixels: the size in percent. 0: the size of the pictures
};

class GEM_EXPORT FontManager : public Resource {
public:
	// Public data members
	static const TypeID ID;

public:
	virtual Holder<Font> GetFont(ieWord pxSize, FontStyle style, bool background, const FontLook& look) = 0;
};

}

#endif
