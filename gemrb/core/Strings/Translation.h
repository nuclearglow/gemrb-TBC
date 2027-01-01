/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the text of bgturn in the language of the player.
 * unhardcoded/shared/text/en.tra tells the format of a language file.
 */

#ifndef TRANSLATION_H
#define TRANSLATION_H

#include "exports.h"

#include "String.h"

#include "System/VFS.h"

#include <map>
#include <string>
#include <type_traits>
#include <vector>

namespace GemRB {

/** A name or a number for a place of a text */
struct TextArg {
	String text;

	TextArg(String s) noexcept
		: text(std::move(s)) {}
	TextArg(const char16_t* s)
		: text(s) {}
	template<typename INT, std::enable_if_t<std::is_integral<INT>::value, int> = 0>
	TextArg(INT number)
		: text(fmt::format(u"{}", number))
	{}
};

using TextTable = std::map<int, String>;

/** Reads the lines "@number = ~text~" of a language file (UTF-8). An empty text is a missing text. */
GEM_EXPORT TextTable ParseTexts(const std::string& data);

/** Puts the values into the places {0}, {1}, ... and selects the word of {0|enemy|enemies} for the number. rule: see en.tra */
GEM_EXPORT String FillText(const String& text, const std::vector<TextArg>& args, int rule);

/** Loads en.tra and then the file of the language: a text that is missing there stays English. */
GEM_EXPORT void LoadTexts(const path_t& folder, const std::string& language);

/** The text with this number in the language of the player */
GEM_EXPORT String TranslateArgs(int id, const std::vector<TextArg>& args);

template<typename... ARGS>
String Translate(int id, const ARGS&... args)
{
	return TranslateArgs(id, std::vector<TextArg> { TextArg(args)... });
}

}

#endif
