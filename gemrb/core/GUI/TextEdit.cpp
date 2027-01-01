// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later


#include "GUI/TextEdit.h"

#include "GameData.h"
#include "Interface.h"
#include "Sprite2D.h"

#include "GUI/EventMgr.h"

namespace GemRB {

TextEdit::TextEdit(const Region& frame, unsigned short maxLength, Point p)
	: Control(frame), textContainer(Region(Point(), Dimensions()), core->GetTextFont())
{
	ControlType = IE_GUI_EDIT;

	textContainer.SetAlignment(IE_FONT_ALIGN_MIDDLE | IE_FONT_ALIGN_LEFT | IE_FONT_SINGLE_LINE);
	textContainer.SetColors(ColorWhite, ColorBlack);
	View::AddSubviewInFrontOfView(&textContainer);
	textContainer.SetAutoResizeFlags(ResizeAll, BitOp::SET);

	textContainer.callback = METHOD_CALLBACK(&TextEdit::TextChanged, this);

	max = maxLength;
	textContainer.SetMargin(p.y, p.x);

	SetFlags(Alpha | Numeric, BitOp::OR);

	textContainer.SetEventProxy(this);
}

TextEdit::~TextEdit()
{
	RemoveSubview(&textContainer);
}

void TextEdit::SetAlignment(unsigned char align)
{
	textContainer.SetAlignment(align);
}

/** Set Font */
void TextEdit::SetFont(Holder<Font> f)
{
	textContainer.SetFont(std::move(f));
}

void TextEdit::SetColor(const Color& color)
{
	textContainer.SetColors(color, ColorBlack);
}

/** Key Press Event */
bool TextEdit::OnKeyPress(const KeyboardEvent& key, unsigned short mod)
{
	if (key.keycode == GEM_RETURN) {
		PerformAction(Action::Done);
		return true;
	}

	if (Flags() & CursorAtEnd) {
		switch (key.keycode) {
			case GEM_HOME:
			case GEM_END:
			case GEM_LEFT:
			case GEM_RIGHT:
			case GEM_UP:
			case GEM_DOWN:
				PerformAction(Action::Cursor);
				return true;
			default:
				break;
		}
	}

	// textContainer.OnKeyPress only handles deletion and navigation
	// text is handled in TextEdit::OnTextInput
	if (textContainer.OnKeyPress(key, mod)) {
		PerformAction(Action::Change);
		return true;
	}

	return false;
}

bool TextEdit::OnMouseDown(const MouseEvent& me, unsigned short mod)
{
	const bool handled = textContainer.OnMouseDown(me, mod);
	if (Flags() & CursorAtEnd) {
		textContainer.CursorEnd();
		PerformAction(Action::Cursor);
	}
	return handled;
}

void TextEdit::OnTextInput(const TextEvent& te)
{
	size_t allowedChars = std::min(max - QueryText().length(), te.text.length());
	size_t i = (Flags() & (Alpha | Numeric)) ? 0 : allowedChars;
	for (; i < allowedChars; ++i) {
		wchar_t chr = te.text[i];
		if ((isalpha(chr) || ispunct(chr)) && (Flags() & Alpha) == 0) {
			break;
		} else if (isdigit(chr) && (Flags() & Numeric) == 0) {
			break;
		}
	}

	const String text = QueryText();
	const size_t cursor = textContainer.CursorPosition();
	while (i > 0 && !Fits(String(text).insert(cursor, te.text, 0, i))) {
		--i;
	}

	textContainer.InsertText(te.text.substr(0, i));
}

bool TextEdit::Fits(const String& text) const
{
	if (maxWidth <= 0) return true;

	const auto font = textContainer.TextFont();
	const int width = std::min(maxWidth, frame.w - core->GetCursorSprite()->Frame.w);
	// StringSize gives the width of a label, StringSizeWidth also counts the spaces at the end
	return font->StringSize(text).w <= width && int(font->StringSizeWidth(text, 0)) <= width;
}

/** Sets the Text of the current control */
void TextEdit::SetText(String string)
{
	Region rect(Point(), Dimensions());
	textContainer.DeleteContentsInRect(rect);

	if (string.length() > max) {
		string.resize(max);
	}
	while (!string.empty() && !Fits(string)) {
		string.pop_back();
	}
	textContainer.AppendText(std::move(string));
	textContainer.CursorEnd();
}

void TextEdit::SetMaxWidth(int width)
{
	maxWidth = width;
	const String text = QueryText();
	if (!Fits(text)) {
		SetText(text);
	}
}

void TextEdit::SetBufferLength(size_t buflen)
{
	const String& text = QueryText();
	if (buflen < text.length()) {
		max = buflen;
		SetText(textContainer.Text());
	} else {
		max = buflen;
	}
}

void TextEdit::TextChanged(const TextContainer& /*tc*/)
{
	PerformAction(Action::Change);
}

/** Simply returns the pointer to the text, don't modify it! */
String TextEdit::QueryText() const
{
	return textContainer.Text();
}

void TextEdit::SetBackground(const ResRef& bg, TextEditBG type)
{
	bgMos[type] = bg;
}

void TextEdit::SetBackground(TextEditBG type)
{
	auto mos = gamedata->GetResourceHolder<ImageMgr>(bgMos[type]);
	if (mos) {
		Holder<Sprite2D> img = mos->GetSprite2D();
		View::SetBackground(std::move(img));
	}
}

}
