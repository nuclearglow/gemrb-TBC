// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * @file TextEdit.h
 * Declares TextEdit widget for displaying single line text input field
 * @author The GemRB Project
 */

#ifndef TEXTEDIT_H
#define TEXTEDIT_H

#include "EnumIndex.h"

#include "GUI/Control.h"
#include "GUI/TextSystem/TextContainer.h"

enum class TextEditBG : uint8_t {
	Normal,
	Editing,
	Over,

	count
};

namespace GemRB {

/**
 * @class TextEdit
 * Widget displaying single line text input field
 */

class GEM_EXPORT TextEdit : public Control {
private:
	TextContainer textContainer;

	/** Max Edit Text Length */
	size_t max;
	/** Max width of the text in pixels, 0: no limit */
	int maxWidth = 0;
	EnumArray<TextEditBG, ResRef> bgMos; // the second two are rarely used alternative backgrounds

private:
	void TextChanged(const TextContainer& tc);
	/** Tells if the text and the cursor fit into the max width */
	bool Fits(const String& text) const;

protected:
	// TextContainer can respond to keys by itself, but we want to interpose so we can capture return/esc
	// we simply forward all other key presses. For this to work textContainer needs View::IgnoreEvents set
	bool OnKeyPress(const KeyboardEvent& Key, unsigned short Mod) override;

	// this forwards to textContainer. only needed because we set View::IgnoreEvents on textContainer in order to interpose key events
	bool OnMouseDown(const MouseEvent& /*me*/, unsigned short /*Mod*/) override;
	void OnTextInput(const TextEvent& /*te*/) override;

public:
	struct Action {
		// !!! Keep these synchronized with GUIDefines.py !!!
		static const Control::Action Change = Control::ValueChange; // text change event (keyboard, etc)
		static const Control::Action Done = ACTION_CUSTOM(0);
		static const Control::Action Cursor = ACTION_CUSTOM(2); // a click or a cursor key, with CursorAtEnd
	};

	enum TextEditFlags {
		// !!! Keep these synchronized with GUIDefines.py !!!
		Alpha = 1, // TextEdit accepts alpha input
		Numeric = 2, // TextEdit accepts numeric input
		KeepFocus = 4, // a click on a different control does not take the keyboard away
		CursorAtEnd = 8 // a click or a cursor key does not move the cursor away from the end of the text
	};

	TextEdit(const Region& frame, unsigned short maxLength, Point p);
	TextEdit(const TextEdit&) = delete;
	~TextEdit() override;
	TextEdit& operator=(const TextEdit&) = delete;

	// these all forward to the underlying TextContainer
	void SetFont(Holder<Font> f);
	/** Sets the color of the next text, see SetText */
	void SetColor(const Color& color);

	/** Sets the Text of the current control */
	void SetText(String string) override;
	/** Gets the Text of the current control */
	String QueryText() const override;
	/** Sets the buffer length */
	void SetBufferLength(size_t buflen);
	/** Limits the text to a width in pixels and to the width of the control. Cuts the current text */
	void SetMaxWidth(int width);
	/** Sets the alignment */
	void SetAlignment(unsigned char Alignment);
	/** Sets one of the background images */
	using View::SetBackground;
	void SetBackground(const ResRef& bg, TextEditBG type);
	void SetBackground(TextEditBG type);

	bool CanUnlockFocus() const override { return (Flags() & KeepFocus) == 0; }
	void DidFocus() override { textContainer.DidFocus(); }
	void DidUnFocus() override { textContainer.DidUnFocus(); }
};

}

#endif
