// SPDX-FileCopyrightText: 2011 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef __GemRB__TTFFont__
#define __GemRB__TTFFont__

#include "FontManager.h"
#include "Freetype.h"
#include "Holder.h"

#include "GUI/TextSystem/Font.h"

namespace GemRB {

class TTFFont : public Font {
private:
	FT_Face face = nullptr;
	int pxSize = 0;
	bool edge = false;

	const Glyph& AliasBlank(ieWord chr) const;
	const Glyph& CreateEnlargedGlyph(FT_Face face, ieWord chr, FT_UInt index, const Holder<Sprite2D>& spr);

public:
	TTFFont(Holder<Palette> pal, FT_Face face, int pxSize, int lineheight, int baseline, const FontLook& look);
	~TTFFont(void) override;

	const Glyph& GetGlyph(ieWord chr) const override;
	float GetKerningOffset(ieWord leftChr, ieWord rightChr) const override;

protected:
	ieWord CapitalLetter(ieWord chr) const override;
};

}

#endif /* defined(__GemRB__TTFFont__) */
