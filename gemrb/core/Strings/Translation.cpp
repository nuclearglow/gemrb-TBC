/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Translation.h"

#include "StringConversion.h"

#include "Logging/Logging.h"
#include "Streams/FileStream.h"

#include <algorithm>
#include <cstdlib>

namespace GemRB {

// the number of the text that selects the plural rule
static constexpr int PLURAL_RULE = 1;

static TextTable texts;
static int pluralRule = 1;

TextTable ParseTexts(const std::string& data)
{
	TextTable table;
	const size_t size = data.size();
	auto skipSpace = [&](size_t pos) {
		while (pos < size && isspace(static_cast<unsigned char>(data[pos]))) ++pos;
		return pos;
	};

	size_t pos = 0;
	while (pos < size) {
		if (data.compare(pos, 2, "//") == 0) {
			pos = std::min(size, data.find('\n', pos));
			continue;
		}
		if (data.compare(pos, 2, "/*") == 0) {
			const size_t end = data.find("*/", pos + 2);
			pos = end == std::string::npos ? size : end + 2;
			continue;
		}
		if (data[pos] != '@') {
			++pos;
			continue;
		}

		char* next = nullptr;
		const int id = static_cast<int>(strtol(data.c_str() + pos + 1, &next, 10));
		const size_t start = pos;
		pos = skipSpace(next - data.c_str());
		if (pos >= size || data[pos] != '=') {
			Log(ERROR, "Translation", "The text @{} at the position {} has no \"=\".", id, start);
			pos = std::max(pos, start + 1);
			continue;
		}
		pos = skipSpace(pos + 1);
		// the marks of WeiDU around a text
		std::string mark = data.compare(pos, 5, "~~~~~") == 0 ? "~~~~~" : data.substr(pos, 1);
		if (mark != "~~~~~" && mark != "~" && mark != "\"" && mark != "%") {
			Log(ERROR, "Translation", "The text @{} does not start with ~.", id);
			continue;
		}
		pos += mark.size();
		const size_t end = data.find(mark, pos);
		if (end == std::string::npos) {
			Log(ERROR, "Translation", "The text @{} has no end.", id);
			break;
		}
		std::string text = data.substr(pos, end - pos);
		text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
		pos = end + mark.size();
		if (!text.empty()) table[id] = StringFromUtf8(text);
	}
	return table;
}

static size_t PluralForm(unsigned long n, int rule)
{
	const bool few = n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14);
	switch (rule) {
		case 0: // Chinese, Japanese, Korean
			return 0;
		case 2: // French, Portuguese of Brazil
			return n > 1;
		case 3: // Russian, Ukrainian
			return n % 10 == 1 && n % 100 != 11 ? 0 : (few ? 1 : 2);
		case 4: // Polish
			return n == 1 ? 0 : (few ? 1 : 2);
		case 5: // Czech, Slovak
			return n == 1 ? 0 : (n >= 2 && n <= 4 ? 1 : 2);
		default: // English, German, Italian, Spanish
			return n != 1;
	}
}

String FillText(const String& text, const std::vector<TextArg>& args, int rule)
{
	String result;
	size_t pos = 0;
	while (pos < text.size()) {
		const size_t open = text.find(u'{', pos);
		const size_t close = open == String::npos ? open : text.find(u'}', open);
		if (close == String::npos) break;

		result.append(text, pos, open - pos);
		pos = close + 1;
		std::vector<String> parts(1);
		for (size_t i = open + 1; i < close; ++i) {
			if (text[i] == u'|') {
				parts.emplace_back();
			} else {
				parts.back() += text[i];
			}
		}
		const String& number = parts[0];
		const size_t index = number.size() == 1 && number[0] >= u'0' && number[0] <= u'9' ? number[0] - u'0' : args.size();
		if (index >= args.size()) {
			result.append(text, open, pos - open);
		} else if (parts.size() == 1) {
			result += args[index].text;
		} else {
			unsigned long value = 0;
			for (char16_t c : args[index].text) {
				if (c >= u'0' && c <= u'9') value = value * 10 + (c - u'0');
			}
			result += parts[1 + std::min(PluralForm(value, rule), parts.size() - 2)];
		}
	}
	return result.append(text, pos, String::npos);
}

static bool ReadTexts(const path_t& path)
{
	FileStream stream;
	if (!stream.Open(path)) return false;
	std::string data(stream.Size(), '\0');
	stream.Read(&data[0], data.size());
	for (auto& text : ParseTexts(data)) {
		texts[text.first] = std::move(text.second);
	}
	return true;
}

void LoadTexts(const path_t& folder, const std::string& language)
{
	texts.clear();
	if (!ReadTexts(PathJoin(folder, "en.tra"))) {
		Log(ERROR, "Translation", "Cannot read the text file en.tra in {}.", folder);
	}
	if (language != "en" && !ReadTexts(PathJoin(folder, language + ".tra"))) {
		Log(ERROR, "Translation", "There is no text file {}.tra in {}. The text of bgturn is English.", language, folder);
	}
	const auto rule = texts.find(PLURAL_RULE);
	pluralRule = rule == texts.end() ? 1 : rule->second[0] - u'0';
}

String TranslateArgs(int id, const std::vector<TextArg>& args)
{
	const auto text = texts.find(id);
	if (text == texts.end()) {
		Log(ERROR, "Translation", "There is no text @{}.", id);
		return fmt::format(u"@{}", id);
	}
	return FillText(text->second, args, pluralRule);
}

}
