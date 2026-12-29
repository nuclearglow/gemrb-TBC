# GemRB - Infinity Engine Emulator
# Copyright (C) 2026 The GemRB Project
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
#

# KeyActions.py - the actions that have keys, and the keys that the player can change
# Only a game with key files uses it (configuration: KeymapFile). The engine part is core/KeyActions.cpp.
# The window of the player is GUIOPTKeys.py.

import importlib
import json
import os

import GemRB
from collections import namedtuple
from GUIDefines import *

# When an action runs. The numbers are the same as in core/KeyActions.h.
PRESS, REPEAT, RELEASE, HOLD = range (4)
# Who runs it: the button with this action, the engine, or a function of the scripts.
BUTTON, ENGINE, SCRIPT = range (3)

# The player cannot change it. FIXED1: only the first key is fixed.
FIXED, FIXED1 = 1, 2
# It must have a key, because no button on the screen does the same.
NEEDED = 4
# The game does not have the function yet. It gets a free key when it comes: D and S scroll the map.
LATER = 8

# places: where the key works. R: map in real time, F: map in a turn-based fight, D: dialogue, S: window,
#         A: area map, L: long list on the action bar (goes before R and F), C: cutscene, E: always
# target: "button", "engine", "slot" (ActionsWindow.PressSlot), "messages" (a button of the message window) or Module.Function
# help: the text in the window, after the name
Action = namedtuple ("Action", "name places type target label help keys flags", defaults = (0,))

SECTIONS = (
	("General", (
		Action ("INVENTORY", "RFSA", PRESS, "GUIINV.ToggleInventoryWindow", "Inventory", "the inventory opens or closes.", ["I"]),
		Action ("RECORD", "RFSA", PRESS, "GUIREC.ToggleRecordsWindow", "Record", "the record of the character opens or closes.", ["C"]),
		Action ("JOURNAL", "RFSA", PRESS, "GUIJRNL.ToggleJournalWindow", "Journal", "the journal opens or closes.", ["J"]),
		Action ("AREA_MAP", "RFSA", PRESS, "GUIMA.ToggleMapWindow", "Area map", "the map of the area opens or closes.", ["M"]),
		Action ("MAGE_BOOK", "RFSA", PRESS, "KeyActions.ToggleMageBook", "Mage book", "the mage book opens or closes.", ["K"]),
		Action ("PRIEST_SCROLL", "RFSA", PRESS, "GUIPR.TogglePriestWindow", "Priest scroll", "the priest scroll opens or closes.", ["P"]),
		Action ("OPTIONS", "RFSA", PRESS, "GUIOPT.ToggleOptionsWindow", "Settings", "the settings menu opens or closes.", ["O"]),
		Action ("RETURN_TO_GAME", "SA", PRESS, "GUICommonWindows.CloseTopWindow", "Return to game", "the open window closes.", ["G"]),
		Action ("QUICK_SAVE", "RF", PRESS, "GUISAVE.QuickSavePressed", "Quick save", "the game saves at once.", ["F5"]),
		Action ("QUICK_LOAD", "RF", PRESS, "KeyActions.QuickLoad", "Quick load", "the game loads the last quick save at once.", ["F9"]),
		Action ("SCREENSHOT", "E", PRESS, "engine", "Screenshot", "the game saves a picture of the screen.", ["Scroll Lock"]),
		Action ("FULL_SCREEN", "E", PRESS, "engine", "Full screen on, off", "the game changes between full screen and a window.", ["Ctrl+F"]),
	)),
	("Party", tuple (
		Action ("MEMBER_%d" % i, "RFSA", PRESS, "button", "Select character %d" % i, "you select the character with portrait %d." % i, [str (i), "Num %d" % i])
		for i in range (1, 7)
	) + tuple (
		Action ("PAIR_%d" % i, "RF", PRESS, "engine", "Select characters %d, %d" % (2 * i - 1, 2 * i), "you select only these two characters.", [str (6 + i), "Num %d" % (6 + i)])
		for i in range (1, 4)
	) + (
		Action ("FIRST_HALF", "RF", PRESS, "engine", "Select the first half", "you select the first half of the party.", ["0", "Num 0"]),
		Action ("SECOND_HALF", "RF", PRESS, "engine", "Select the second half", "you select the second half of the party.", ["Minus"]),
		Action ("SELECT_ALL", "RF", PRESS, "engine", "Select all", "you select all characters.", ["Ctrl+A", "Plus"]),
	)),
	("View & Map", (
		Action ("SCROLL_UP", "RFA", HOLD, "engine", "Scroll up", "the map moves while you hold the key.", ["Up", "W"]),
		Action ("SCROLL_DOWN", "RFA", HOLD, "engine", "Scroll down", "the map moves while you hold the key.", ["Down", "S"]),
		Action ("SCROLL_LEFT", "RFA", HOLD, "engine", "Scroll left", "the map moves while you hold the key.", ["Left", "A"]),
		Action ("SCROLL_RIGHT", "RFA", HOLD, "engine", "Scroll right", "the map moves while you hold the key.", ["Right", "D"]),
		Action ("ZOOM_IN", "RFDA", REPEAT, "engine", "Zoom in", "the map becomes larger. Hold the key to continue.", ["Page Up", "Num Plus"]),
		Action ("ZOOM_OUT", "RFDA", REPEAT, "engine", "Zoom out", "the map becomes smaller. Hold the key to continue.", ["Page Down", "Num Minus"]),
		Action ("ZOOM_RESET", "RFDA", PRESS, "engine", "Zoom 100 %", "the map gets its normal size.", ["Home"]),
		Action ("SHOW_HIT_POINTS", "E", HOLD, "engine", "Show hit points", "you see the hit points of the party, and a tooltip shows at once.", ["Tab"]),
		Action ("SHOW_CONTAINERS", "RFD", HOLD, "engine", "Show containers, doors", "you see them while you hold the key.", ["Alt"]),
		Action ("LOOT", "R", HOLD, "engine", "Loot many bodies", "while you hold the key, a golden circle shows the loot. A click opens it.", ["V"]),
		Action ("MESSAGES_LARGER", "RF", PRESS, "messages", "Message window larger", "the message window grows by one step.", ["Shift+Page Up"]),
		Action ("MESSAGES_SMALLER", "RF", PRESS, "messages", "Message window smaller", "the message window shrinks by one step.", ["Shift+Page Down"]),
		Action ("HIDE_INTERFACE", "RF", PRESS, "CommonWindow.ToggleGUIHidden", "Hide the interface", "all panels hide. The same key shows them again.", ["H"]),
		Action ("LEFT_PANEL", "RF", PRESS, "MessageWindow.ToggleOptionsPanel", "Hide the left panel", "the panel hides. The same key shows it again.", ["Y"]),
		Action ("RIGHT_PANEL", "RF", PRESS, "MessageWindow.TogglePortraitPanel", "Hide the right panel", "the panel hides. The same key shows it again.", ["U"]),
		Action ("LOCATION", "RF", PRESS, "GUICommon.LocationPressed", "Show the location", "the message window shows the position of the pointer.", ["X", "L"]),
	)),
	("Actions & Slots", tuple (
		# the keys that the user of bgturn selected
		Action ("BAR_%d" % i, "RF", PRESS, "button", "Action bar button %d" % i, "the same as a click on button %d of the action bar." % i, [("Shift+%d" if i in (1, 2, 3, 4, 6) else "Shift+F%d") % i])
		for i in range (1, 13)
	) + (
		Action ("ATTACK", "RF", PRESS, "slot", "Attack", "then you click on the target.", []),
		Action ("STOP", "RF", PRESS, "slot", "Stop", "the selected characters stop their action.", []),
		Action ("TALK", "RF", PRESS, "slot", "Talk", "then you click on a person.", []),
		Action ("GUARD", "RF", PRESS, "slot", "Guard", "then you click on the person to guard.", []),
		Action ("CAST_SPELL", "RF", PRESS, "slot", "Cast a spell", "the action bar shows the spells.", []),
		Action ("USE_ITEM", "RF", PRESS, "slot", "Use an item", "the action bar shows the items that have a use.", []),
		Action ("SPECIAL_ABILITY", "RF", PRESS, "slot", "Special abilities", "the action bar shows the special abilities.", []),
		Action ("STEALTH", "RF", PRESS, "slot", "Stealth", "the character tries to hide.", []),
		Action ("FIND_TRAPS", "RF", PRESS, "slot", "Find traps", "the character looks for traps.", []),
		Action ("THIEVING", "RF", PRESS, "slot", "Thieving", "then you click on a lock, a trap or a person.", []),
		Action ("TURN_UNDEAD", "RF", PRESS, "slot", "Turn undead", "the character turns undead.", []),
		Action ("BATTLE_SONG", "RF", PRESS, "slot", "Battle song", "the bard sings.", []),
		Action ("MELEE_WEAPON", "RF", PRESS, "slot", "Melee weapon", "the character takes the first melee weapon of the quick weapons.", []),
		Action ("RANGED_WEAPON", "RF", PRESS, "slot", "Ranged weapon", "the character takes the first ranged weapon of the quick weapons.", []),
	) + tuple (
		Action ("QUICK_WEAPON_%d" % i, "RF", PRESS, "slot", "Quick weapon %d" % i, "the character takes this weapon.", [])
		for i in range (1, 5)
	) + tuple (
		Action ("QUICK_SPELL_%d" % i, "RF", PRESS, "slot", "Quick spell %d" % i, "the character casts this spell.", [])
		for i in range (1, 4)
	) + tuple (
		Action ("QUICK_ITEM_%d" % i, "RF", PRESS, "slot", "Quick item %d" % i, "the character uses this item.", [])
		for i in range (1, 4)
	) + tuple (
		Action ("FORMATION_%d" % i, "RF", PRESS, "slot", "Formation %d" % i, "the group walks in this formation.", [])
		for i in range (1, 6)
	)),
	("Real time with pause", (
		Action ("PAUSE", "R", PRESS, "engine", "Pause, continue", "the game stops or continues.", ["Space"]),
		Action ("PARTY_AI", "R", PRESS, "GUICommonWindows.AIPress", "Party AI on, off", "with the AI, the characters also act without an order.", []),
		Action ("REST", "R", PRESS, "GUICommonWindows.RestPress", "Rest", "the party rests.", ["R"]),
	)),
	("Turn Based Combat", (
		Action ("TB_MODE", "RF", RELEASE, "engine", "Turn based mode on, off", "fights run in turns or in real time.", ["Enter"], NEEDED),
		Action ("END_TURN", "F", RELEASE, "engine", "End the turn", "the turn of the active character ends.", ["Space"], NEEDED),
		Action ("STOP_ACTION", "F", RELEASE, "engine", "Stop the action", "the active character stops, for example on a long way.", ["Escape"], FIXED1),
		Action ("DELAY_TURN", "F", RELEASE, "engine", "Delay the turn", "", [], LATER),
		Action ("SKIP_ENEMIES", "F", RELEASE, "engine", "Skip the enemy turns", "", [], LATER),
		Action ("TURN_DETAILS", "F", PRESS, "engine", "Details of the turn order", "", ["T"], LATER),
	)),
	("Dialogue & Windows", tuple (
		Action ("REPLY_%d" % i, "D", PRESS, "engine", "Reply %d" % i, "you give reply %d of the list." % i, [str (i), "Num %d" % i])
		for i in range (1, 10)
	) + (
		Action ("CONTINUE", "D", PRESS, "button", "Continue", "the dialogue continues or ends.", ["Enter"]),
		Action ("TEXT_UP", "D", REPEAT, "engine", "Scroll the text up", "hold the key to continue.", ["Up"]),
		Action ("TEXT_DOWN", "D", REPEAT, "engine", "Scroll the text down", "hold the key to continue.", ["Down"]),
		Action ("PAGE_BACK", "SL", PRESS, "button", "Previous page", "one page back in the journal, the books or a long list.", ["Left"]),
		Action ("PAGE_NEXT", "SL", PRESS, "button", "Next page", "one page on in the journal, the books or a long list.", ["Right"]),
		Action ("CONFIRM", "S", PRESS, "button", "Confirm (OK, Done)", "the same as a click on OK or Done.", ["Enter"], FIXED),
		Action ("CANCEL", "E", PRESS, "button", "Cancel, close", "the front window closes.", ["Escape"], FIXED),
	)),
)

# The test functions. They have keys only if the game starts with a file for them (configuration: CheatKeysFile).
CHEATS = tuple (Action ("CHEAT_" + name, "RFDC", RELEASE, "engine", label, "", [key]) for name, label, key in (
	("HEAL", "heal the character below the pointer", "Ctrl+R"),
	("KILL", "kill the creature below the pointer", "Ctrl+Y"),
	("KILL_ENEMIES", "kill all enemies of the area", "Ctrl+Shift+Y"),
	("TELEPORT", "move the selected characters to the pointer", "Ctrl+J"),
	("EXPLORE", "show the full area", "Ctrl+V"),
	("ADD_HOUR", "move the time by one hour", "Ctrl+T"),
	("FIND_TRAP", "find the trap below the pointer", "Ctrl+D"),
	("CAST_TEST_SPELL", "start the test spell", "Ctrl+C"),
	("COLLECT_ITEMS", "put all items of the ground together", "Ctrl+W"),
	("JOIN_PARTY", "the creature below the pointer joins the party", "Ctrl+Q"),
	("LEAVE_PARTY", "the creature below the pointer leaves the party", "Ctrl+K"),
	("REVERSE_PARTY", "reverse the sequence of the party", "Ctrl+E"),
	("BANTER", "start the banter of the party", "Ctrl+I"),
	("CENTER", "move the camera to the character", "Ctrl+P"),
	("NEXT_ANIMATION", "next animation of the creature", "Ctrl+Shift+A"),
	("PREVIOUS_ANIMATION", "previous animation of the creature", "Ctrl+Z"),
	("NEXT_STANCE", "next stance of the creature", "Ctrl+S"),
	("PLAY_EFFECT", "show the next spell effect", "Ctrl+L"),
	("ARMOR_LOOK", "next armor of the creature", "Ctrl+1"),
	("SHOW_TRAPS", "show the traps", "Ctrl+4"),
	("SHOW_WALLS", "show the wall groups", "Ctrl+5"),
	("SHOW_MAPS", "show the search map, the next map", "Ctrl+6"),
	("SHOW_FOG", "fog on, off", "Ctrl+7"),
	("LOG_GAME", "write the data of the game to the log", "Ctrl+G"),
	("LOG_OBJECT", "write the data of the object to the log", "Ctrl+M"),
	("LOG_ANIMATION", "write the data of the animation to the log", "Ctrl+Shift+M"),
	("LOG_CREATURES", "write the list of the creatures to the log", "Ctrl+N"),
	("LOG_LOCALS", "write the local variables to the log", "Ctrl+U"),
	("LOG_DEATHS", "write the death variables to the log", "Ctrl+Shift+U"),
	("LOG_VARIABLES", "write the global variables to the log", "Ctrl+Shift+V"),
	("LOG_PLACE", "write the area and the position to the log", "Ctrl+X"),
)) + (
	Action ("CHEAT_CONSOLE", "E", PRESS, "Console.ToggleConsole", "console", "", ["Ctrl+Space"]),
	Action ("CHEAT_BEST_ABILITIES", "E", PRESS, "button", "all abilities 18 for a new character", "", ["Ctrl+8"]),
)

ACTIONS = { action.name: action for section, actions in SECTIONS for action in actions }
SECTION_OF = { action.name: section for section, actions in SECTIONS for action in actions }

# the places of the keys in the help line of the window
PLACE_TEXTS = {
	"RFSA": "It works on the map and in windows.",
	"SA": "It works in windows.",
	"RF": "It works on the map, in real time and in turn based combat.",
	"RFA": "It works on the map and on the area map.",
	"RFDA": "It works on the map, on the area map and in a dialogue.",
	"RFD": "It works on the map and in a dialogue.",
	"R": "It works only in real time.",
	"F": "It works only in turn based combat.",
	"D": "It works only in a dialogue.",
	"SL": "It works in windows and in a long list on the action bar.",
	"S": "It works in windows.",
	"E": "It always works.",
}

# The travel map shows. Only these actions work there, and the actions for each place (E).
TRAVEL = ("RETURN_TO_GAME", "AREA_MAP")

###############################################
# The names of the keys. A key is a tuple: (code of the engine, modifiers).

def _Scancode (number):
	"""The code of a key with no character: ScancodeKey in core/KeyActions.h."""
	return 0xe000 + number

CODES = {
	"Enter": 0x86, "Space": 0x20, "Tab": 0x88, "Backspace": 0x87, "Escape": 0x8c,
	"Insert": _Scancode (73), "Delete": 0x85, "Home": 0x8a, "End": 0x8b, "Page Up": 0x8d, "Page Down": 0x8e,
	"Left": 0x81, "Right": 0x82, "Up": 0x83, "Down": 0x84,
	"Scroll Lock": 0x8f, "Pause": _Scancode (72),
	# these characters are not easy to read in the window
	"Plus": ord ("+"), "Minus": ord ("-"), "Equals": ord ("="), "Comma": ord (","), "Period": ord ("."), "Semicolon": ord (";"),
	# these characters have a function in the texts of the window and in the key files
	"Left Bracket": ord ("["), "Right Bracket": ord ("]"), "Backslash": ord ("\\"),
	"Num 0": _Scancode (98), "Num Period": _Scancode (99),
	"Num Slash": _Scancode (84), "Num Star": _Scancode (85), "Num Minus": _Scancode (86), "Num Plus": _Scancode (87),
	"Alt": 0x89, "Ctrl": _Scancode (224), "Shift": _Scancode (225),
}
CODES.update (("F%d" % i, 0x8f + i) for i in range (1, 13))
CODES.update (("Num %d" % i, _Scancode (88 + i)) for i in range (1, 10))
NAMES = { code: name for name, code in CODES.items () }
_LOWER = { name.lower (): code for name, code in CODES.items () }

ENTER = CODES["Enter"]
ESCAPE = CODES["Escape"]
# In this sequence: Ctrl+Shift+Alt+
MODIFIERS = (("Ctrl", GEM_MOD_CTRL), ("Shift", GEM_MOD_SHIFT), ("Alt", GEM_MOD_ALT))
MODIFIER_KEYS = tuple (CODES[name] for name, bit in MODIFIERS)
# Caps Lock, Print, Num Lock, the Windows keys, the menu key, AltGr
COMPUTER_KEYS = tuple (_Scancode (number) for number in (57, 70, 83, 101, 227, 231, 257))

def _IsCharacter (code):
	return 0x20 < code < 0x7f or 0xa0 < code < 0xe000

def IsKnownKey (code):
	"""Tells if a key of the keyboard can be the key of an action."""
	return code in NAMES or _IsCharacter (code)

def ParseKey (text):
	"""The key for a name such as "Ctrl+F5". Returns None if there is no such key."""
	text = text.strip ()
	if len (text) > 60: # longer than each name
		return None
	bits = { name.lower (): bit for name, bit in MODIFIERS }
	mod = 0
	while True:
		first, plus, rest = text.partition ("+")
		first = first.strip ().lower ()
		if first not in bits or not rest.strip ():
			break
		mod |= bits[first]
		text = rest.strip ()

	code = _LOWER.get (text.lower ())
	if code is None and len (text) == 1 and len (text.lower ()) == 1 and _IsCharacter (ord (text.lower ())):
		code = ord (text.lower ())
	if code is None or mod & bits.get (text.lower (), 0): # Ctrl+Ctrl is no key
		return None
	return (code, mod)

def KeyName (key):
	"""The name of a key for the files, the window and the tooltips."""
	code, mod = key
	name = NAMES.get (code)
	if not name:
		name = chr (code)
		if len (name.upper ()) == 1: # not for the German sharp s
			name = name.upper ()
	return "".join (modifier + "+" for modifier, bit in MODIFIERS if mod & bit) + name

def IsOnKeyboard (key):
	"""Tells if the keyboard of the player has this key."""
	return GemRB.HasKey (key[0])

def RefuseKey (action, key):
	"""Why this action cannot have this key. Returns None if it can."""
	code, mod = key
	if code in COMPUTER_KEYS:
		return "This key is for the computer. The game cannot use it."
	if not IsKnownKey (code):
		return "The game does not know this key."
	if code == ESCAPE:
		return "Escape is fixed: it closes a window or stops an action."
	if code == ENTER and ("S" in action.places or "E" in action.places):
		return "Enter is fixed in windows: it presses OK."
	if code in MODIFIER_KEYS and action.type != HOLD:
		return "%s works alone only for an action that lasts while you hold the key." % KeyName (key)
	return None

###############################################
# A keymap is a dictionary: name of the action: [key 1, key 2]. No key: None.

def SamePlace (a, b):
	"""Two actions with the same key are in conflict if they work at the same place."""
	return "E" in a.places + b.places or bool (set (a.places) & set (b.places))

def Users (keymap, key):
	"""All actions with this key: a list of (action, field)."""
	if not key:
		return []
	return [(ACTIONS[name], field) for name in ACTIONS if not ACTIONS[name].flags & LATER
		for field in range (2) if keymap[name][field] == key]

def Conflicts (keymap, name, key):
	"""The other actions with this key that work at the same place."""
	if key and key[0] == ESCAPE: # fixed: it closes a window, or it stops an action
		return []
	return [(other, field) for other, field in Users (keymap, key) if other.name != name and SamePlace (ACTIONS[name], other)]

def IsLastKey (keymap, name, field):
	"""True if the action would have no key without this field."""
	return bool (keymap[name][field]) and not keymap[name][1 - field]

def Copy (keymap):
	return { name: list (keys) for name, keys in keymap.items () }

def UseHere (keymap, name, field, key):
	"""The keymap with the new key. The other actions at the same place lose the key.
	Returns (keymap, None), or (None, the reason) if that is not possible."""
	new = Copy (keymap)
	new[name][field] = key
	for other, otherField in Conflicts (keymap, name, key):
		if other.flags & NEEDED and IsLastKey (keymap, other.name, otherField):
			return None, "%s needs a key" % other.label
		new[other.name][otherField] = None
	return new, None

def Swap (keymap, name, field, key):
	"""The keymap with the new key. The other action gets the old key of this field.
	Returns (keymap, None), or (None, the reason) if that is not possible."""
	old = keymap[name][field]
	users = Conflicts (keymap, name, key)
	if not old:
		return None, "this field had no key"
	if len (users) != 1:
		return None, "two actions have it"
	other, otherField = users[0]
	new = Copy (keymap)
	new[name][field] = key
	new[other.name][otherField] = old
	if RefuseKey (other, old) or new[other.name][0] == new[other.name][1] or Conflicts (new, other.name, old):
		return None, "%s has a different use there" % KeyName (old)
	return new, None

def Differences (keymap, other):
	"""The fields that are different: a list of (action, field)."""
	return [(action, field) for action in ACTIONS.values () if not action.flags & LATER
		for field in range (2) if keymap[action.name][field] != other[action.name][field]]

def ResetKeymap (keymap, section = None):
	"""The keymap after a reset of all sections or of one section. The defaults of the section go first."""
	if section is None:
		return Copy (Defaults)

	new = Copy (keymap)
	names = [name for name in ACTIONS if SECTION_OF[name] == section]
	for name in names:
		new[name] = list (Defaults[name])
	for name in names:
		for key in Defaults[name]:
			for other, field in Conflicts (new, name, key) if key else ():
				if SECTION_OF[other.name] == section:
					continue
				new[other.name][field] = None
				own = Defaults[other.name][field]
				if own and own not in new[other.name] and not Conflicts (new, other.name, own):
					new[other.name][field] = own
	return new

###############################################
# The files

VERSION = 1
ABOUT_KEYS = (
	"Each action has a list with up to two keys: [\"I\"] or [\"X\", \"L\"]. [] means: no key. [null, \"L\"] means: only key 2.",
	"Names of keys: a character (A, 7, #), F1 to F12, Num 0 to Num 9, Num Plus, Num Minus, Num Star, Num Slash, Num Period,",
	"Enter, Space, Tab, Backspace, Insert, Delete, Home, End, Page Up, Page Down, Up, Down, Left, Right, Pause, Scroll Lock,",
	"Plus, Minus, Equals, Comma, Period, Semicolon, Left Bracket, Right Bracket, Backslash.",
	"In front of a key: Ctrl+, Shift+, Alt+. Example: Ctrl+Shift+F5.",
	"The game reads this file when it starts and when the window Assign Keys opens. A wrong entry does not stop the game:",
	"the action keeps its default key, and the log names the action.",
)
ABOUT_USER = (
	"Your keys. This file has only the actions with keys that are different from the default keys.",
	"The names of all actions are in the file with the default keys: config/keys/default.json.",
) + ABOUT_KEYS

Active = False # the game has key files
Defaults = {} # the keymap without the keys of the player
Keys = {} # the keymap of the game
_CheatKeys = {}
_UserEntries = {} # the entries of the file of the player that are not correct
_Files = ("", "", "")

MAX_SIZE = 1000000 # characters. A key file has fewer than 10000.

def Warn (text):
	# the log cannot show each character of a file that is not correct
	GemRB.Log (LOG_WARNING, "KeyActions", "".join (c if c.isprintable () else "?" for c in text[:500]))

def _Json (value):
	"""The text of a value, also of a value that is not correct."""
	try:
		text = json.dumps (value, ensure_ascii = False)
	except RecursionError:
		return "null"
	return text if text.isprintable () else json.dumps (value)

def _ReadFile (path):
	"""Reads the actions of a key file: a dictionary of name: value. Returns None if the file is not correct."""

	def Pairs (pairs):
		result = {}
		for name, value in pairs:
			if name in result:
				Warn ("%s: %s is there two times. The game uses the last one." % (path, name))
			result[name] = value
		return result

	try:
		with open (path, encoding = "utf-8-sig") as stream:
			data = json.loads (stream.read (MAX_SIZE), object_pairs_hook = Pairs)
	except (OSError, ValueError, RecursionError) as error:
		Warn ("Cannot read %s: %s" % (path, error))
		return None
	keys = data.get ("keys") if isinstance (data, dict) else None
	if not isinstance (keys, dict):
		Warn ("%s has no list \"keys\"." % path)
		return None
	if data.get ("version") != VERSION:
		Warn ("%s has version %r, but this game knows version %d." % (path, data.get ("version"), VERSION))

	entries = {}
	for name, value in keys.items ():
		# the sections are only for the reader
		for key, keyValue in value.items () if isinstance (value, dict) else ((name, value),):
			if key in entries:
				Warn ("%s: %s is in two sections. The game uses the last one." % (path, key))
			entries[key] = keyValue
	return entries

def _ReadKeys (path, action, value):
	"""The two keys of one entry of a file. Returns None if the entry is not correct."""

	def Bad (reason):
		Warn ("%s: %s: %s" % (path, action.name, reason))

	if isinstance (value, str):
		value = [value]
	if not isinstance (value, list) or len (value) > 2 or not all (key is None or isinstance (key, str) for key in value):
		return Bad ("%s is not a list with up to two keys." % _Json (value))

	keys = []
	for text in value:
		key = ParseKey (text) if text else None
		if text and not key:
			return Bad ("the key %s is not known." % text)
		keys.append (key)
	keys += [None] * (2 - len (keys))
	if keys[0] and keys[0] == keys[1]:
		keys[1] = None

	fixed = [ParseKey (text) for text in action.keys]
	if action.flags & FIXED or action.flags & FIXED1 and keys[0] != fixed[0]:
		return Bad ("the key %s is fixed." % action.keys[0])
	for key in keys[1:] if action.flags & FIXED1 else keys:
		refused = RefuseKey (action, key) if key else None
		if refused:
			return Bad (refused)
	if action.flags & NEEDED and not any (keys):
		return Bad ("this action needs a key.")
	return keys

def _BuiltIn (actions):
	keymap = {}
	for action in actions:
		keys = [ParseKey (text) for text in action.keys]
		keymap[action.name] = keys + [None] * (2 - len (keys))
	return keymap

def _ReadDefaults (path):
	"""The default keys. An action that is not correct in the file has the key of the program."""
	defaults = _BuiltIn (ACTIONS.values ())
	entries = _ReadFile (path)
	if entries is None:
		return defaults
	for name, value in entries.items ():
		if name not in ACTIONS:
			Warn ("%s: there is no action %s." % (path, name))
			continue
		keys = _ReadKeys (path, ACTIONS[name], value)
		if keys:
			defaults[name] = keys
	for name, action in ACTIONS.items ():
		if name not in entries and not action.flags & (FIXED | LATER):
			Warn ("%s: the action %s is not there." % (path, name))
	return defaults

def _ReadUserKeys (path):
	"""The keys of the player, and the entries that are not correct. These stay in the file."""
	own = {}
	unknown = {}
	for name, value in (_ReadFile (path) or {}).items ():
		if name not in ACTIONS:
			Warn ("%s: there is no action %s." % (path, name))
		keys = _ReadKeys (path, ACTIONS[name], value) if name in ACTIONS else None
		if keys:
			own[name] = keys
		else:
			unknown[name] = value
	return own, unknown

def _Merge (defaults, own):
	"""The keys of the game. A key of the player goes before a default key at the same place."""
	keymap = Copy (defaults)
	for name, keys in own.items ():
		keymap[name] = list (keys)
	for name, action in ACTIONS.items ():
		if name in own or action.flags & LATER:
			continue
		for field in range (2):
			key = keymap[name][field]
			users = [(other, otherField) for other, otherField in Conflicts (keymap, name, key) if other.name in own] if key else []
			if not users:
				continue
			if action.flags & (FIXED | FIXED1) or action.flags & NEEDED and IsLastKey (keymap, name, field):
				for other, otherField in users:
					keymap[other.name][otherField] = None
					Warn ("%s cannot have the key %s: %s needs it." % (other.name, KeyName (key), name))
				continue
			keymap[name][field] = None
			Warn ("%s has no key %s: you gave it to %s." % (name, KeyName (key), users[0][0].name))
	return keymap

def _WarnConflicts (path, keymap):
	names = list (ACTIONS)
	for name in names:
		for key in keymap[name]:
			for other, field in Conflicts (keymap, name, key) if key else ():
				if names.index (other.name) > names.index (name):
					Warn ("%s: %s and %s have the key %s. Only %s gets it." % (path, name, other.name, KeyName (key), name))

def _Format (keymap, about, unknown = None):
	"""The text of a key file: one line for each action."""

	def Line (name, value):
		return "\t\t\t%s: %s" % (json.dumps (name), _Json (value))

	def Value (keys):
		value = [KeyName (key) if key else None for key in keys]
		while value and value[-1] is None:
			value.pop ()
		return value

	sections = [(section, [Line (action.name, Value (keymap[action.name])) for action in actions if action.name in keymap])
		for section, actions in SECTIONS]
	if unknown:
		sections.append (("Unknown", [Line (name, value) for name, value in unknown.items ()]))
	texts = ["\t\t%s: {\n%s\n\t\t}" % (json.dumps (section), ",\n".join (lines)) for section, lines in sections if lines]
	return "{\n\t\"version\": %d,\n\t\"about\": [\n%s\n\t],\n\t\"keys\": {%s}\n}\n" % (
		VERSION,
		",\n".join ("\t\t" + json.dumps (line) for line in about),
		"\n%s\n\t" % ",\n".join (texts) if texts else "",
	)

def _WriteFile (path, text):
	"""Writes a new file and then replaces the old one, thus a crash does not destroy the keys."""
	temporary = path + ".new"
	with open (temporary, "w", encoding = "utf-8", newline = "\n") as stream:
		stream.write (text)
		stream.flush ()
		os.fsync (stream.fileno ())
	os.replace (temporary, path)

def Save (keymap):
	"""Uses the keymap and writes the keys that are different from the defaults. Returns the error or None."""
	path = _Files[1]
	changed = { action.name for action, field in Differences (keymap, Defaults) }
	try:
		if os.path.exists (path) and _ReadFile (path) is None:
			# the player wrote it by hand
			os.replace (path, path + ".bad")
		unknown = { name: value for name, value in _UserEntries.items () if name not in changed }
		_WriteFile (path, _Format ({ name: keymap[name] for name in changed }, ABOUT_USER, unknown))
	except OSError as error:
		Warn ("Cannot write %s: %s" % (path, error))
		return str (error)
	Keys.clear ()
	Keys.update (Copy (keymap))
	_Apply ()
	return None

###############################################
# The engine calls these functions

def Load (defaults, user, cheats):
	"""Reads the key files. A file that is not correct never stops the game."""
	global Active, Defaults, Keys, _CheatKeys, _UserEntries, _Files

	_Files = (defaults, user, cheats)
	Active = True
	Defaults = _ReadDefaults (defaults)
	_WarnConflicts (defaults, Defaults)
	own, _UserEntries = {}, {}
	if os.path.exists (user):
		own, _UserEntries = _ReadUserKeys (user)
	else:
		try:
			_WriteFile (user, _Format ({}, ABOUT_USER))
		except OSError as error:
			Warn ("Cannot write %s: %s" % (user, error))
	Keys = _Merge (Defaults, own)
	_WarnConflicts (user, Keys)

	_CheatKeys = {}
	if cheats:
		_CheatKeys = _BuiltIn (CHEATS)
		for name, value in (_ReadFile (cheats) or {}).items ():
			action = next ((cheat for cheat in CHEATS if cheat.name == name), None)
			if not action:
				Warn ("%s: there is no action %s." % (cheats, name))
				continue
			keys = _ReadKeys (cheats, action, value)
			if keys:
				_CheatKeys[name] = keys
	_Apply ()

def Reload ():
	"""Reads the files again: the player can change them while the game runs."""
	Load (*_Files)

def _Apply ():
	"""Gives the keys to the engine."""
	rows = []
	for action in list (ACTIONS.values ()) + list (CHEATS):
		if action.flags & (LATER | FIXED):
			continue
		cheat = action.name in _CheatKeys
		keys = [key for key in (_CheatKeys if cheat else Keys).get (action.name, ()) if key]
		if cheat:
			# the keys of the player go first
			keys = [key for key in keys if not any (SamePlace (action, user) for user, field in Users (Keys, key))]
		runner = { "button": BUTTON, "engine": ENGINE }.get (action.target, SCRIPT)
		text = " / ".join (KeyName (key) for key in keys if IsOnKeyboard (key))
		# the engine starts the action for Escape itself
		keys = [key for key in keys if key[0] != ESCAPE]
		places = action.places + ("T" if action.name in TRAVEL else "")
		rows.append ((action.name, places, action.type, runner, keys, text))
	GemRB.SetKeyActions (rows)

def KeyboardChanged ():
	"""A tooltip shows only the keys that are on the keyboard."""
	_Apply ()

def GetFunction (name):
	"""The function of the scripts for an action."""
	action = ACTIONS.get (name) or next (cheat for cheat in CHEATS if cheat.name == name)
	module, dot, function = action.target.rpartition (".")
	return getattr (importlib.import_module (module), function)

def Run (name):
	"""A key of an action with a function. Returns False if the action is not possible now."""
	target = ACTIONS[name].target if name in ACTIONS else ""
	if target == "messages":
		# the window hides, for example behind a container
		return GemRB.GetView ("MSGWIN").IsVisible () and GemRB.PressKeyButton (name)
	# the button has the state of the window, for example it shows that the inventory is open
	if GemRB.PressKeyButton (name):
		return True
	if target == "slot":
		import ActionsWindow
		return ActionsWindow.PressSlot (name)
	# as GUICommonWindows.ToggleWindow: only its own buttons close a store
	if name == "RETURN_TO_GAME" and GemRB.GetView ("WIN_STORE"):
		return False
	GetFunction (name) ()
	return True

def ToggleMageBook (btn = None):
	import GUIMG
	GUIMG.ToggleSpellWindow (btn)

def QuickLoad ():
	import Container
	import GUILOAD
	if GUILOAD.GetQuickLoadSlot () != None and Container.ContainerWindow:
		# else no container opens after the load
		GemRB.LeaveContainer ()
		Container.CloseContainerWindow ()
	GUILOAD.QuickLoadPressed ()

def TextOf (*actions):
	"""The keys of the actions for a text. actions: (name, the key in a game without key files)."""
	if not Active:
		return tuple (key for name, key in actions)
	return tuple (" / ".join (KeyName (key) for key in Keys[name] if key) or "(no key)" for name, key in actions)

def CheatKeys (name):
	"""The keys of a test function. Without the start option for test functions, there are none."""
	return [key for key in _CheatKeys.get (name, ()) if key]

Listener = None

def Listen (function):
	"""The function gets each key: function (code, modifiers, down, repeat). None: the keys work again."""
	global Listener
	Listener = function
	GemRB.ListenKeys (function is not None)

def KeyEvent (code, mod, down, repeat):
	"""A key while the window is open. Code 0: the game lost the keyboard. Returns False if the window does not use the key."""
	return Listener is not None and Listener (code, mod, down, repeat)
