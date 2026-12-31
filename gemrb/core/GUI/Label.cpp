// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GUI/Label.h"

#include "RGBAColor.h"

#include "Interface.h"

#include "Strings/String.h"

namespace GemRB {

Label::Label(const Region& frame, Holder<Font> fnt, const String& string)
	: Control(frame)
{
	ControlType = IE_GUI_LABEL;
	font = std::move(fnt);

	SetAlignment(IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE);
	SetFlags(IgnoreEvents, BitOp::OR);
	SetText(string);
}

/** Draws the Control on the Output Display */
void Label::DrawSelf(const Region& rgn, const Region& /*clip*/)
{
	if (font && Text.length()) {
		const String& text = (flags & FullLines) ? FittingText(rgn.size) : Text;
		if (flags & UseColor) {
			font->Print(rgn, text, Alignment, colors);
		} else {
			font->Print(rgn, text, Alignment);
		}
	}
}

String Label::FittingText(const Size& size) const
{
	const String dots = u"...";
	const int maxLines = std::max(1, size.h / font->LineHeight);
	String fitting;
	size_t pos = 0;
	for (int i = 1; pos < Text.length(); ++i) {
		String line = Text.substr(pos, Text.find(u'\n', pos) - pos);
		Font::StringSizeMetrics metrics = { Size(size.w, font->LineHeight), 0, 0, true };
		font->StringSize(line, &metrics);
		if (metrics.numChars < line.length()) {
			line.resize(metrics.numChars);
		}
		pos = Text.find_first_not_of(WHITESPACE_STRING_W, pos + line.length());
		RTrim(line);

		if (pos == String::npos) {
			return fitting + line;
		}
		if (i == maxLines) {
			// make room for the dots: remove words, or letters if there is only one word
			while (!line.empty() && font->StringSize(line + dots).w > size.w) {
				const size_t space = line.find_last_of(u' ');
				line.resize(space == String::npos ? line.length() - 1 : space);
				RTrim(line);
			}
			return fitting + line + dots;
		}
		fitting += line + u'\n';
	}
	return fitting;
}

/** This function sets the actual Label Text */
void Label::SetText(String string)
{
	Text = std::move(string);
	if (Alignment == IE_FONT_ALIGN_CENTER && core->HasFeature(GFFlags::LOWER_LABEL_TEXT)) {
		StringToLower(Text);
	}
	MarkDirty();
}

void Label::SetColors(const Color& col, const Color& bg)
{
	colors.fg = col;
	colors.bg = bg;
	MarkDirty();
}

void Label::SetAlignment(unsigned char newAlignment)
{
	if (!font || frame.h <= font->LineHeight) {
		// FIXME: is this a poor way of determinine if we are single line?
		newAlignment |= IE_FONT_SINGLE_LINE;
	} else if (frame.h < font->LineHeight * 2) {
		newAlignment |= IE_FONT_NO_CALC;
	}
	Alignment = newAlignment;
	if (newAlignment == IE_FONT_ALIGN_CENTER && core->HasFeature(GFFlags::LOWER_LABEL_TEXT)) {
		StringToLower(Text);
	}
	MarkDirty();
}

String Label::QueryText() const
{
	return Text;
}

}
