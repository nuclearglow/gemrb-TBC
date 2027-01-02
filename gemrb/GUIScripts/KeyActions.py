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

T = GemRB.Translate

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
		Action ("INVENTORY", "RFSA", PRESS, "GUIINV.ToggleInventoryWindow", T (3000), T (3001), ["I"]),
		Action ("RECORD", "RFSA", PRESS, "GUIREC.ToggleRecordsWindow", T (3002), T (3003), ["C"]),
		Action ("JOURNAL", "RFSA", PRESS, "GUIJRNL.ToggleJournalWindow", T (3004), T (3005), ["J"]),
		Action ("AREA_MAP", "RFSA", PRESS, "GUIMA.ToggleMapWindow", T (3006), T (3007), ["M"]),
		Action ("MAGE_BOOK", "RFSA", PRESS, "KeyActions.ToggleMageBook", T (3008), T (3009), ["K"]),
		Action ("PRIEST_SCROLL", "RFSA", PRESS, "GUIPR.TogglePriestWindow", T (3010), T (3011), ["P"]),
		Action ("OPTIONS", "RFSA", PRESS, "GUIOPT.ToggleOptionsWindow", T (3012), T (3013), ["O"]),
		Action ("RETURN_TO_GAME", "SA", PRESS, "GUICommonWindows.CloseTopWindow", T (3014), T (3015), ["G"]),
		Action ("REST", "RF", PRESS, "MenuWindow.RestPress", T (3108), T (3109), ["R"]),
		Action ("QUICK_SAVE", "RF", PRESS, "GUISAVE.QuickSavePressed", T (3016), T (3017), ["F5"]),
		Action ("QUICK_LOAD", "RF", PRESS, "KeyActions.QuickLoad", T (3018), T (3019), ["F9"]),
		Action ("SCREENSHOT", "E", PRESS, "engine", T (3020), T (3021), ["Scroll Lock"]),
		Action ("FULL_SCREEN", "E", PRESS, "engine", T (3022), T (3023), ["Ctrl+F"]),
	)),
	("Party", tuple (
		Action ("MEMBER_%d" % i, "RFSA", PRESS, "button", T (3024, i), T (3025, i), [str (i), "Num %d" % i])
		for i in range (1, 7)
	) + tuple (
		Action ("PAIR_%d" % i, "RF", PRESS, "engine", T (3026, 2 * i - 1, 2 * i), T (3027), [str (6 + i), "Num %d" % (6 + i)])
		for i in range (1, 4)
	) + (
		Action ("FIRST_HALF", "RF", PRESS, "engine", T (3028), T (3029), ["0", "Num 0"]),
		Action ("SECOND_HALF", "RF", PRESS, "engine", T (3030), T (3031), ["Minus"]),
		Action ("SELECT_ALL", "RF", PRESS, "engine", T (3032), T (3033), ["Ctrl+A", "Plus"]),
	)),
	("View & Map", (
		Action ("SCROLL_UP", "RFA", HOLD, "engine", T (3034), T (3035), ["Up", "W"]),
		Action ("SCROLL_DOWN", "RFA", HOLD, "engine", T (3036), T (3037), ["Down", "S"]),
		Action ("SCROLL_LEFT", "RFA", HOLD, "engine", T (3038), T (3039), ["Left", "A"]),
		Action ("SCROLL_RIGHT", "RFA", HOLD, "engine", T (3040), T (3041), ["Right", "D"]),
		Action ("ZOOM_IN", "RFDA", REPEAT, "engine", T (3042), T (3043), ["Page Up", "Num Plus"]),
		Action ("ZOOM_OUT", "RFDA", REPEAT, "engine", T (3044), T (3045), ["Page Down", "Num Minus"]),
		Action ("ZOOM_RESET", "RFDA", PRESS, "engine", T (3046), T (3047), ["Home"]),
		Action ("SHOW_HIT_POINTS", "E", HOLD, "engine", T (3048), T (3049), ["Tab"]),
		Action ("SHOW_CONTAINERS", "RFD", HOLD, "engine", T (3050), T (3051), ["Alt"]),
		Action ("LOOT", "R", HOLD, "engine", T (3052), T (3053), ["V"]),
		Action ("MESSAGES_LARGER", "RF", PRESS, "messages", T (3054), T (3055), ["Shift+Page Up"]),
		Action ("MESSAGES_SMALLER", "RF", PRESS, "messages", T (3056), T (3057), ["Shift+Page Down"]),
		Action ("HIDE_INTERFACE", "RF", PRESS, "CommonWindow.ToggleGUIHidden", T (3058), T (3059), ["H"]),
		Action ("LEFT_PANEL", "RF", PRESS, "MessageWindow.ToggleOptionsPanel", T (3060), T (3061), ["Y"]),
		Action ("RIGHT_PANEL", "RF", PRESS, "MessageWindow.TogglePortraitPanel", T (3062), T (3063), ["U"]),
		Action ("LOCATION", "RF", PRESS, "GUICommon.LocationPressed", T (3064), T (3065), ["X", "L"]),
	)),
	("Actions & Slots", tuple (
		# the keys that the user of bgturn selected
		Action ("BAR_%d" % i, "RF", PRESS, "button", T (3066, i), T (3067, i), [("Shift+%d" if i in (1, 2, 3, 4, 6) else "Shift+F%d") % i])
		for i in range (1, 13)
	) + (
		Action ("ATTACK", "RF", PRESS, "slot", T (3068), T (3069), []),
		Action ("STOP", "RF", PRESS, "slot", T (3070), T (3071), []),
		Action ("TALK", "RF", PRESS, "slot", T (3072), T (3073), []),
		Action ("GUARD", "RF", PRESS, "slot", T (3074), T (3075), []),
		Action ("CAST_SPELL", "RF", PRESS, "slot", T (3076), T (3077), []),
		Action ("USE_ITEM", "RF", PRESS, "slot", T (3078), T (3079), []),
		Action ("SPECIAL_ABILITY", "RF", PRESS, "slot", T (3080), T (3081), []),
		Action ("STEALTH", "RF", PRESS, "slot", T (3082), T (3083), []),
		Action ("FIND_TRAPS", "RF", PRESS, "slot", T (3084), T (3085), []),
		Action ("THIEVING", "RF", PRESS, "slot", T (3086), T (3087), []),
		Action ("TURN_UNDEAD", "RF", PRESS, "slot", T (3088), T (3089), []),
		Action ("BATTLE_SONG", "RF", PRESS, "slot", T (3090), T (3091), []),
		Action ("MELEE_WEAPON", "RF", PRESS, "slot", T (3092), T (3093), []),
		Action ("RANGED_WEAPON", "RF", PRESS, "slot", T (3094), T (3095), []),
	) + tuple (
		Action ("QUICK_WEAPON_%d" % i, "RF", PRESS, "slot", T (3096, i), T (3097), [])
		for i in range (1, 5)
	) + tuple (
		Action ("QUICK_SPELL_%d" % i, "RF", PRESS, "slot", T (3098, i), T (3099), [])
		for i in range (1, 4)
	) + tuple (
		Action ("QUICK_ITEM_%d" % i, "RF", PRESS, "slot", T (3100, i), T (3101), [])
		for i in range (1, 4)
	) + tuple (
		Action ("FORMATION_%d" % i, "RF", PRESS, "slot", T (3102, i), T (3103), [])
		for i in range (1, 6)
	)),
	("Real time with pause", (
		Action ("PAUSE", "R", PRESS, "engine", T (3104), T (3105), ["Space"]),
		Action ("PARTY_AI", "R", PRESS, "MenuWindow.AIPress", T (3106), T (3107), []),
	)),
	("Turn Based Combat", (
		Action ("TB_MODE", "RF", RELEASE, "engine", T (3110), T (3111), ["Enter"], NEEDED),
		Action ("END_TURN", "F", RELEASE, "engine", T (3112), T (3113), ["Space"], NEEDED),
		Action ("STOP_ACTION", "F", RELEASE, "engine", T (3114), T (3115), ["Escape"], FIXED1),
		Action ("DELAY_TURN", "F", RELEASE, "engine", T (3116), "", [], LATER),
		Action ("SKIP_ENEMIES", "F", RELEASE, "engine", T (3117), "", [], LATER),
		Action ("TURN_DETAILS", "F", PRESS, "engine", T (3118), "", ["T"], LATER),
	)),
	("Dialogue & Windows", tuple (
		Action ("REPLY_%d" % i, "D", PRESS, "engine", T (3119, i), T (3120, i), [str (i), "Num %d" % i])
		for i in range (1, 10)
	) + (
		Action ("CONTINUE", "D", PRESS, "button", T (3121), T (3122), ["Enter"]),
		Action ("TEXT_UP", "D", REPEAT, "engine", T (3123), T (3124), ["Up"]),
		Action ("TEXT_DOWN", "D", REPEAT, "engine", T (3125), T (3126), ["Down"]),
		Action ("PAGE_BACK", "SL", PRESS, "button", T (3127), T (3128), ["Left"]),
		Action ("PAGE_NEXT", "SL", PRESS, "button", T (3129), T (3130), ["Right"]),
		Action ("CONFIRM", "S", PRESS, "button", T (3131), T (3132), ["Enter"], FIXED),
		Action ("CANCEL", "E", PRESS, "button", T (3133), T (3134), ["Escape"], FIXED),
	)),
)

# The test functions. They have keys only if the game starts with a file for them (configuration: CheatKeysFile).
CHEATS = tuple (Action ("CHEAT_" + name, "RFDC", RELEASE, "engine", label, "", [key]) for name, label, key in (
	("HEAL", T (3137), "Ctrl+R"),
	("KILL", T (3138), "Ctrl+Y"),
	("KILL_ENEMIES", T (3139), "Ctrl+Shift+Y"),
	("TELEPORT", T (3140), "Ctrl+J"),
	("EXPLORE", T (3141), "Ctrl+V"),
	("ADD_HOUR", T (3142), "Ctrl+T"),
	("FIND_TRAP", T (3143), "Ctrl+D"),
	("CAST_TEST_SPELL", T (3144), "Ctrl+C"),
	("COLLECT_ITEMS", T (3145), "Ctrl+W"),
	("JOIN_PARTY", T (3146), "Ctrl+Q"),
	("LEAVE_PARTY", T (3147), "Ctrl+K"),
	("REVERSE_PARTY", T (3148), "Ctrl+E"),
	("BANTER", T (3149), "Ctrl+I"),
	("CENTER", T (3150), "Ctrl+P"),
	("NEXT_ANIMATION", T (3151), "Ctrl+Shift+A"),
	("PREVIOUS_ANIMATION", T (3152), "Ctrl+Z"),
	("NEXT_STANCE", T (3153), "Ctrl+S"),
	("PLAY_EFFECT", T (3154), "Ctrl+L"),
	("ARMOR_LOOK", T (3155), "Ctrl+1"),
	("SHOW_TRAPS", T (3156), "Ctrl+4"),
	("SHOW_WALLS", T (3157), "Ctrl+5"),
	("SHOW_MAPS", T (3158), "Ctrl+6"),
	("SHOW_FOG", T (3159), "Ctrl+7"),
	("LOG_GAME", T (3160), "Ctrl+G"),
	("LOG_OBJECT", T (3161), "Ctrl+M"),
	("LOG_ANIMATION", T (3162), "Ctrl+Shift+M"),
	("LOG_CREATURES", T (3163), "Ctrl+N"),
	("LOG_LOCALS", T (3164), "Ctrl+U"),
	("LOG_DEATHS", T (3165), "Ctrl+Shift+U"),
	("LOG_VARIABLES", T (3166), "Ctrl+Shift+V"),
	("LOG_PLACE", T (3167), "Ctrl+X"),
)) + (
	Action ("CHEAT_CONSOLE", "E", PRESS, "Console.ToggleConsole", T (3135), "", ["Ctrl+Space"]),
	Action ("CHEAT_BEST_ABILITIES", "E", PRESS, "button", T (3136), "", ["Ctrl+8"]),
)

ACTIONS = { action.name: action for section, actions in SECTIONS for action in actions }
# the key files have the English names of the sections
SECTION_TEXTS = {
	"General": T (3168),
	"Party": T (3169),
	"View & Map": T (3170),
	"Actions & Slots": T (3171),
	"Real time with pause": T (3172),
	"Turn Based Combat": T (3173),
	"Dialogue & Windows": T (3174),
}
SECTION_OF = { action.name: section for section, actions in SECTIONS for action in actions }

# the places of the keys in the help line of the window
PLACE_TEXTS = {
	"RFSA": T (3175),
	"SA": T (3176),
	"RF": T (3177),
	"RFA": T (3178),
	"RFDA": T (3179),
	"RFD": T (3180),
	"R": T (3181),
	"F": T (3182),
	"D": T (3183),
	"SL": T (3184),
	"S": T (3185),
	"E": T (3186),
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
# the names in the language of the player. The key files have the English names.
KEY_TEXTS = {
	"Enter": T (3187),
	"Space": T (3188),
	"Tab": T (3189),
	"Backspace": T (3190),
	"Escape": T (3191),
	"Insert": T (3192),
	"Delete": T (3193),
	"Home": T (3194),
	"End": T (3195),
	"Page Up": T (3196),
	"Page Down": T (3197),
	"Left": T (3198),
	"Right": T (3199),
	"Up": T (3200),
	"Down": T (3201),
	"Scroll Lock": T (3202),
	"Pause": T (3203),
	"Plus": T (3204),
	"Minus": T (3205),
	"Equals": T (3206),
	"Comma": T (3207),
	"Period": T (3208),
	"Semicolon": T (3209),
	"Left Bracket": T (3210),
	"Right Bracket": T (3211),
	"Backslash": T (3212),
	"Num Period": T (3213),
	"Num Slash": T (3214),
	"Num Star": T (3215),
	"Num Minus": T (3216),
	"Num Plus": T (3217),
	"Alt": T (3218),
	"Ctrl": T (3219),
	"Shift": T (3220),
}
KEY_TEXTS.update (("Num %d" % i, T (3221, i)) for i in range (10))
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

def KeyName (key, texts = {}):
	"""The name of a key for the files. texts: other names, see KeyText."""
	code, mod = key
	name = NAMES.get (code)
	name = texts.get (name, name)
	if not name:
		name = chr (code)
		if len (name.upper ()) == 1: # not for the German sharp s
			name = name.upper ()
	return "".join (texts.get (modifier, modifier) + "+" for modifier, bit in MODIFIERS if mod & bit) + name

def KeyText (key):
	"""The name of a key for the window and the tooltips."""
	return KeyName (key, KEY_TEXTS)

def IsOnKeyboard (key):
	"""Tells if the keyboard of the player has this key."""
	return GemRB.HasKey (key[0])

def RefuseKey (action, key):
	"""Why this action cannot have this key. Returns None if it can."""
	code, mod = key
	if code in COMPUTER_KEYS:
		return T (3222)
	if not IsKnownKey (code):
		return T (3223)
	if code == ESCAPE:
		return T (3224)
	if code == ENTER and ("S" in action.places or "E" in action.places):
		return T (3225)
	if code in MODIFIER_KEYS and action.type != HOLD:
		return T (3226, KeyText (key))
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
			return None, T (3227, other.label)
		new[other.name][otherField] = None
	return new, None

def Swap (keymap, name, field, key):
	"""The keymap with the new key. The other action gets the old key of this field.
	Returns (keymap, None), or (None, the reason) if that is not possible."""
	old = keymap[name][field]
	users = Conflicts (keymap, name, key)
	if not old:
		return None, T (3228)
	if len (users) != 1:
		return None, T (3229)
	other, otherField = users[0]
	new = Copy (keymap)
	new[name][field] = key
	new[other.name][otherField] = old
	if RefuseKey (other, old) or new[other.name][0] == new[other.name][1] or Conflicts (new, other.name, old):
		return None, T (3230, KeyText (old))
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
		text = " / ".join (KeyText (key) for key in keys if IsOnKeyboard (key))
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
		return tuple (KeyText (ParseKey (key)) for name, key in actions)
	return tuple (" / ".join (KeyText (key) for key in Keys[name] if key) or T (3231) for name, key in actions)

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
