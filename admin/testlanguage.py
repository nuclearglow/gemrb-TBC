#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2027 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Make the test language from the English text file of bgturn.

testlanguage.py <english.tra> <test.tra>

Each text gets marks and accents and is 40 % longer: "Take All" becomes "«Tåké Åll xxxx»".
A text in the game without marks is not in the text file. A text that is cut needs more space.
The letters are in the western code page: the fonts of the game also have them.
"""

import math
import os
import re
import sys

from textlint import NO_WORDS

LONGER = 0.4
ACCENTS = str.maketrans("aceinouyACEINOUY", "åçéïñöüýÅÇÉÏÑÖÜÝ")
# a comment, or one text with its number. Only the inner part of a text changes.
TRA_TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/
	|(?P<head>@(?P<id>\d+)\s*=\s*)(?P<mark>~~~~~|[~"%])(?P<text>.*?)(?P=mark)""", re.S | re.X)
# the word for a number: {0|enemy|enemies}
PLURAL = re.compile(r"\{(\d)\|([^{}]*)\}")
# this text is the number of the plural rule
PLURAL_RULE = 1


def accents(text):
	return text.translate(ACCENTS)


def test_text(text):
	"""Fields, tokens of the game and markup stay. The words of a plural change."""
	if not text.strip():
		return text
	parts, place = [], 0
	for field in NO_WORDS.finditer(text):
		plural = PLURAL.fullmatch(field.group())
		kept = "{%s|%s}" % (plural.group(1), accents(plural.group(2))) if plural else field.group()
		parts += [accents(text[place:field.start()]), kept]
		place = field.end()
	parts.append(accents(text[place:]))
	read = NO_WORDS.sub("", PLURAL.sub(lambda plural: plural.group(2).split("|")[-1], text))
	size = math.ceil(len(read) * LONGER)
	# short words, so that a long text can use a new line
	filler = ("xxxx " * (size // 5 + 1))[:size].rstrip() or "x"
	return "«%s %s»" % ("".join(parts), filler)


def test_file(source):
	def change(match):
		if match.group("id") is None or int(match.group("id")) == PLURAL_RULE:
			return match.group()
		return match.group("head") + match.group("mark") + test_text(match.group("text")) + match.group("mark")
	return TRA_TOKEN.sub(change, source)


def main():
	if len(sys.argv) != 3:
		sys.exit(__doc__)
	with open(sys.argv[1], encoding="utf-8-sig") as handle:
		text = test_file(handle.read())
	os.makedirs(os.path.dirname(os.path.abspath(sys.argv[2])), exist_ok=True)
	with open(sys.argv[2], "w", encoding="utf-8") as handle:
		handle.write("// Made by admin/testlanguage.py. Do not change it.\n" + text)


if __name__ == "__main__":
	main()
