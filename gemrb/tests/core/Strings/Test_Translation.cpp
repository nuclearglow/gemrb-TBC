// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Strings/Translation.h"

#include <gtest/gtest.h>

namespace GemRB {

TEST(TranslationTest, Parse)
{
	const TextTable texts = ParseTexts("\xEF\xBB\xBF// @7 = ~comment~\n/* @8 = ~comment~ */\n"
					   "@1 = ~one~\r\n@2=\"f\xC3\xBCr @3 = ~\"\n@4 = ~two\r\nlines // text~ @5 = ~~\n@6 = ~~~~~a ~ b~~~~~\n@9 ~no~ @10 = ~end~");
	EXPECT_EQ(texts.size(), 5u);
	EXPECT_EQ(texts.at(1), u"one");
	EXPECT_EQ(texts.at(2), u"f\u00FCr @3 = ~");
	EXPECT_EQ(texts.at(4), u"two\nlines // text");
	EXPECT_EQ(texts.at(6), u"a ~ b");
	EXPECT_EQ(texts.at(10), u"end");
	EXPECT_TRUE(ParseTexts("@1 = ~no end").empty());
	EXPECT_TRUE(ParseTexts("@").empty());
}

TEST(TranslationTest, Fill)
{
	EXPECT_EQ(FillText(u"{0} hits {1}.", { u"Khalid", 7 }, 1), u"Khalid hits 7.");
	EXPECT_EQ(FillText(u"{1}: {0}, {1}", { u"Khalid", 7 }, 1), u"7: Khalid, 7");
	// a name is not a place
	EXPECT_EQ(FillText(u"{0} {1}", { u"{1}", u"x" }, 1), u"{1} x");
	// a wrong file does not stop the game
	EXPECT_EQ(FillText(u"{2} {} {a} { {0}", { u"x" }, 1), u"{2} {} {a} { {0}");
	EXPECT_EQ(FillText(u"{0|}{0|a}", { 3 }, 1), u"a");
	EXPECT_EQ(FillText(u"{0", { 3 }, 1), u"{0");
}

TEST(TranslationTest, Plural)
{
	auto forms = [](int rule, std::initializer_list<int> numbers) {
		String all;
		for (int n : numbers) all += FillText(u"{0|a|b|c}", { n }, rule);
		return all;
	};
	EXPECT_EQ(FillText(u"{0} {0|enemy|enemies}", { 1 }, 1), u"1 enemy");
	EXPECT_EQ(FillText(u"{0} {0|enemy|enemies}", { 2 }, 1), u"2 enemies");
	EXPECT_EQ(FillText(u"Hit Point{0||s}", { 1 }, 1), u"Hit Point");
	EXPECT_EQ(forms(0, { 0, 1, 2 }), u"aaa");
	EXPECT_EQ(forms(1, { 0, 1, 2 }), u"bab");
	EXPECT_EQ(forms(2, { 0, 1, 2 }), u"aab");
	EXPECT_EQ(forms(3, { 0, 1, 2, 5, 11, 12, 21, 22 }), u"cabccc"
							    u"ab");
	EXPECT_EQ(forms(4, { 0, 1, 2, 5, 12, 21, 22 }), u"cabcccb");
	EXPECT_EQ(forms(5, { 0, 1, 2, 5, 22 }), u"cabcc");
}

}
