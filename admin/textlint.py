#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2027 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Find fixed English text for the player in the code. Such a text cannot be translated.

textlint.py            fail and name each line with a new fixed text
textlint.py --shrink   remove the texts that the code does not have now from the list of old texts
textlint.py --init     write the list, only if there is none (after a merge of a GemRB release:
                       delete the list, run this, and read the difference)

admin/textlint.tsv lists the old texts. Each line is "file<TAB>text". No command adds a line to it.
C++: each u"..." with a word, except in a comparison.
Python: a text with two words, and each text with a word that a display function gets directly.
A text that the player does not read: put the comment "no-text" on its line.
"""

import argparse
import ast
import os
import re
import sys
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIST = os.path.join("admin", "textlint.tsv")
CPP = ("gemrb/core", "gemrb/plugins")
PYTHON = ("gemrb/GUIScripts",)

MARKER = re.compile(r"(//|/\*|#).*\bno-text\b")
# parts of a text that are not words: markup, tokens of the game, fields of a format
NO_WORDS = re.compile(r"\[/?(?:color|p|cap|int)\b[^\]]*(?:\]|$)|<[A-Z0-9_]+>|\{[^{}]*\}|%\([^)]*\)[a-z]|%[-+ 0-9.*]*[a-zA-Z]")
WORD = re.compile(r"[^\W\d_]{2,}")
WORDS = re.compile(r"[^\W\d_]{2,}[,;:.!?)]* [(]?[^\W\d_]{2,}")

CPP_TOKEN = re.compile(r'''
	(?P<comment>//[^\n]*|/\*.*?\*/)
	|(?P<raw>\b(?P<rawprefix>u8|[uUL])?R"(?P<mark>[^\s()\\]{0,16})\((?P<rawtext>.*?)\)(?P=mark)")
	|(?P<prefix>\b(?:u8|[uUL]))?"(?P<text>(?:[^"\\\n]|\\.)*)"
	|(?<![0-9A-Za-z])(?:u8|[uUL])?'(?:[^'\\\n]|\\.)+'
''', re.S | re.X)
CPP_ESCAPE = re.compile(r"\\(?:x[0-9a-fA-F]+|u[0-9a-fA-F]{4}|.)", re.S)

# Python functions that show their arguments
SHOW = {"SetText", "SetTooltip", "DisplayString", "ShowTurnBasedMessage", "OpenErrorWindow", "SetMessage", "FitText",
        "Append", "SetOptions", "CreateLabel", "AddLabel"}
# these functions show only the first argument
SHOW_FIRST = {"SetOptions"}
# functions whose text arguments are names of variables
HIDE = {"GetVar", "SetVar", "SetVarAssoc", "GetToken", "SetToken", "get", "OptSlider", "OptRadio", "OptCheckbox"}
# functions of the window Settings with the name of a variable at this place
VARIABLE = {"Box": 1, "Choice": 1, "Slider": 1, "_Loot": 1, "_Volume": 1, "_Has": 0}
# functions with output for a developer
OUTPUT = {"print", "Log", "exec", "compile", "ExecuteString"}
# functions that give back a changed form of their text
PASS = {"format", "join", "replace", "upper", "lower", "capitalize", "title", "strip"}


def has_word(text):
	return WORD.search(NO_WORDS.sub(" ", text)) is not None


def has_words(text):
	return WORDS.search(NO_WORDS.sub("", text)) is not None


def cpp_texts(source):
	"""(line, text) of each u"..." with a word."""
	for match in CPP_TOKEN.finditer(source):
		raw = match.group("raw") is not None
		if (match.group("rawprefix") if raw else match.group("prefix")) != "u":
			continue
		if re.search(r"[=!]=\s*$", source[max(0, match.start() - 20):match.start()]) or re.match(r"\s*[=!]=", source[match.end():match.end() + 20]):
			continue
		text = match.group("rawtext") if raw else match.group("text")
		if has_word(text if raw else CPP_ESCAPE.sub(" ", text)):
			yield source.count("\n", 0, match.start()) + 1, text


def name_of(call):
	function = call.func
	return function.attr if isinstance(function, ast.Attribute) else getattr(function, "id", "")


class PythonTexts (ast.NodeVisitor):
	def __init__(self):
		self.found = {}

	def add(self, node, text):
		self.found[(node.lineno, node.col_offset, text)] = None

	def visit_Expr(self, node):
		# a text alone is a description of the code
		if not isinstance(node.value, ast.Constant):
			self.generic_visit(node)

	def visit_Compare(self, node):
		for part in [node.left] + node.comparators:
			if not isinstance(part, ast.Constant):
				self.visit(part)

	def visit_Raise(self, node):
		pass

	def visit_Subscript(self, node):
		self.visit(node.value)
		if not isinstance(node.slice, ast.Constant):
			self.visit(node.slice)

	def visit_Dict(self, node):
		# a key is a name in the code
		for part in [key for key in node.keys if key and not isinstance(key, ast.Constant)] + node.values:
			self.visit(part)

	def visit_Constant(self, node):
		if isinstance(node.value, str) and has_words(node.value):
			self.add(node, node.value)

	def visit_JoinedStr(self, node):
		text = "".join(part.value if isinstance(part, ast.Constant) else "{}" for part in node.values)
		if has_words(text):
			self.add(node, text)
		for part in node.values:
			if isinstance(part, ast.FormattedValue):
				self.visit(part.value)

	def visit_Call(self, node):
		name = name_of(node)
		if name in OUTPUT:
			return
		arguments = node.args + [keyword.value for keyword in node.keywords]
		if name in SHOW:
			for argument in arguments[:1] if name in SHOW_FIRST else arguments:
				self.shown(argument)
		self.visit(node.func)
		for place, argument in enumerate(arguments):
			hidden = name in HIDE or VARIABLE.get(name) == place
			if not hidden or not isinstance(argument, (ast.Constant, ast.JoinedStr)):
				self.visit(argument)

	def shown(self, node):
		"""Each text that can be the value of this expression needs only one word."""
		if isinstance(node, ast.Constant):
			# a font or a resource has only capital letters
			if isinstance(node.value, str) and has_word(node.value) and not re.fullmatch(r"[A-Z0-9_]+", node.value):
				self.add(node, node.value)
		elif isinstance(node, ast.JoinedStr):
			text = "".join(part.value if isinstance(part, ast.Constant) else "{}" for part in node.values)
			if has_word(text):
				self.add(node, text)
		elif isinstance(node, ast.BinOp):
			self.shown(node.left)
			self.shown(node.right)
		elif isinstance(node, ast.BoolOp):
			for part in node.values:
				self.shown(part)
		elif isinstance(node, ast.IfExp):
			self.shown(node.body)
			self.shown(node.orelse)
		elif isinstance(node, (ast.List, ast.Tuple)):
			for part in node.elts:
				self.shown(part)
		elif isinstance(node, ast.Call) and name_of(node) in PASS and isinstance(node.func, ast.Attribute):
			self.shown(node.func.value)
			for part in node.args:
				self.shown(part)


def python_texts(source):
	visitor = PythonTexts()
	visitor.visit(ast.parse(source))
	return sorted((line, text) for line, _, text in visitor.found)


def scan(root):
	"""(file, line, text) of each fixed text in the code."""
	found = []
	for folders, endings, texts in ((CPP, (".cpp", ".h"), cpp_texts), (PYTHON, (".py",), python_texts)):
		for folder in folders:
			for place, _, names in os.walk(os.path.join(root, folder)):
				for name in names:
					if not name.endswith(endings):
						continue
					path = os.path.join(place, name)
					with open(path, encoding="utf-8", errors="replace") as handle:
						source = handle.read()
					lines = source.split("\n")
					for line, text in texts(source):
						if not MARKER.search(lines[line - 1]):
							found.append((os.path.relpath(path, root), line, one_line(text)))
	return sorted(found)


def one_line(text):
	return text.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")


def read_list(root):
	with open(os.path.join(root, LIST), encoding="utf-8") as handle:
		return Counter(tuple(line.rstrip("\n").split("\t", 1)) for line in handle if line.strip())


def write_list(root, entries):
	with open(os.path.join(root, LIST), "w", encoding="utf-8") as handle:
		handle.writelines("%s\t%s\n" % entry for entry in sorted(entries.elements()))


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--root", default=ROOT, help="the source folder of the engine")
	group = parser.add_mutually_exclusive_group()
	group.add_argument("--shrink", action="store_true")
	group.add_argument("--init", action="store_true")
	args = parser.parse_args()
	found = scan(args.root)
	now = Counter((path, text) for path, _, text in found)
	if args.init:
		if os.path.exists(os.path.join(args.root, LIST)):
			sys.exit("textlint: %s is there. The list can only become shorter." % LIST)
		write_list(args.root, now)
		return
	old = read_list(args.root)
	gone = old - now
	if args.shrink:
		write_list(args.root, old & now)
		print("textlint: removed %d old texts, %d stay" % (sum(gone.values()), sum((old & now).values())))
		gone = Counter()
	new = now - old
	if new:
		for path, line, text in found:
			if new[(path, text)]:
				# the same text can be there more than one time: name each line with it
				print("%s:%d: error: fixed text for the player: \"%s\"" % (path, line, text))
		sys.exit("textlint: %d new texts cannot be translated. Put each one into the text file of bgturn.\n"
		         "A text that the player does not read needs the comment \"no-text\" on its line." % sum(new.values()))
	if gone:
		print("textlint: %d old texts are gone. Make the list shorter: admin/textlint.py --shrink" % sum(gone.values()))


if __name__ == "__main__":
	main()
