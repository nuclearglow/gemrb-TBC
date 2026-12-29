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

# GUIOPTKeys.py - the window where the player changes the keys (options, game play)
# The actions, the rules of the keys and the key files are in KeyActions.py.
# The window has no CHU file. It uses the pictures and the fonts of BG2.

import GemRB
import KeyActions
from GUIDefines import *
from KeyActions import ACTIONS, CODES, FIXED, FIXED1, HOLD, LATER, MODIFIERS, MODIFIER_KEYS, NEEDED, SECTIONS, SECTION_OF, KeyName

# what the window waits for: nothing, a new key, the answer about a key of two actions, a key to find,
# the answer about the reset, the answer about the changes
NORMAL, WAIT, ASK, FIND, RESET, LEAVE = range (6)

WINDOW_ID = 990
ROWS = 9
PITCH = 26 # from one row to the next
TOP = 115
KEY_COLUMNS = (374, 480)
TOOLS = 4 # the fields for buttons below the text

# BAM, cycle, frames: normal, pressed, selected, disabled; size
SECTION_PLATE = ("GUIGENC4", 0, 0, 1, 2, 3, 146, 21)
KEY_PLATE = ("GUIGENC8", 0, 0, 1, 1, 2, 104, 24)
DONE_PLATE = ("GUBOTC", 0, 0, 1, 1, 1, 144, 36)
CANCEL_PLATE = ("GUBOTC", 2, 0, 1, 1, 1, 147, 36)
# bgturn: a tab of the windows Settings and Assign Keys. The highlighted tab has one picture for all states.
TAB_PLATE = ("TBTAB", 0, 0, 1, 1, 1, 150, 28)
OPEN_TAB_PLATE = ("TBTAB", 0, 2, 2, 2, 2, 150, 28)

def _Color (r, g, b, a = 255):
	return { "r": r, "g": g, "b": b, "a": a }

GOLD = _Color (255, 214, 140)
LIGHT = _Color (236, 230, 216)
TEXT = _Color (214, 204, 184)
GREY = _Color (140, 133, 120)
RED = _Color (255, 128, 96)
# frames and shades
GLOW = _Color (255, 138, 30)
ALARM = _Color (232, 48, 24)
CURSOR = _Color (232, 206, 150)
SHADE = _Color (0, 0, 0, 130)
BAND = _Color (120, 88, 40, 70)

NO_KEY = "--"
HINT = "Click or Enter: change the key. Right click or Delete: remove the key."
# some scripts of the game use these keys in real time
SCRIPT_KEYS = "defgs"

def _Gold (text):
	return "[color=ffd68c]%s[/color]" % text

def _Keys (keys):
	return " and ".join (KeyName (key) for key in keys if key) or "no key"

# for a name that is too long for the field
SHORT_NAMES = (
	("Page Up", "PgUp"), ("Page Down", "PgDn"), ("Scroll Lock", "ScrLk"), ("Backspace", "Bksp"),
	("Left Bracket", "["), ("Right Bracket", "]"), ("Backslash", chr (92)), ("Semicolon", ";"),
	("Num Period", "Num ."), ("Num Slash", "Num /"), ("Num Star", "Num *"), ("Num Minus", "Num -"), ("Num Plus", "Num +"),
	("Ctrl+Shift+Alt+", "C+S+A+"), ("Shift+", "Sh+")
)

def _Short (key):
	"""The name of a key for the field."""
	text = KeyName (key) if key else NO_KEY
	for name, short in SHORT_NAMES:
		if len (text) > 14:
			text = text.replace (name, short)
	return text

def CreateTabs (window, plate, selected):
	"""The tabs stand on the lower edge of the title band. plate: a function that makes a button.
	Returns the buttons."""
	tabs = []
	for i, text in enumerate (("Settings", "Assign Keys")):
		tab = plate (230 + i, 167 + i * 156, 11, OPEN_TAB_PLATE if i == selected else TAB_PLATE, "STONEBIG", text)
		tab.SetColor (LIGHT if i == selected else TEXT)
		tabs.append (tab)
	return tabs

class KeyWindow:
	def __init__ (self, openSettings = None):
		self.openSettings = openSettings
		# the player can change the files while the game runs
		KeyActions.Reload ()
		self.keys = KeyActions.Copy (KeyActions.Keys)
		self.state = NORMAL
		self.section = 0
		self.first = 0 # the first action in the list
		self.row = 0 # the selected action
		self.field = 0
		self.pointer = None # the row below the mouse pointer
		self.button = None # the selected button. None: the list has the keyboard.
		self.message = None # this text shows until the player selects a different action
		self.newKey = None # the key in the question
		self.modifier = None # Ctrl, Shift or Alt is down, and no other key
		self.handlers = [None] * TOOLS

		width, height = GemRB.GetSystemVariable (SV_WIDTH), GemRB.GetSystemVariable (SV_HEIGHT)
		self.window = GemRB.CreateView (WINDOW_ID, IE_GUI_WINDOW, { "x": (width - 640) // 2, "y": (height - 480) // 2, "w": 640, "h": 480 })
		self.window.AddAlias ("KEYWIN")
		self.window.SetFlags (WF_BORDERLESS, OP_OR)
		self.Create ()
		self.window.OnClose (lambda: KeyActions.Listen (None))
		KeyActions.Listen (self.OnKey)
		self.Update ()
		self.window.ShowModal (MODAL_SHADOW_GRAY)

	# --- the views ---

	def Plate (self, control, x, y, plate, font, text = ""):
		bam, cycle, normal, pressed, selected, disabled, width, height = plate
		button = self.window.CreateButton (control, x, y, width, height)
		button.SetSprites (bam, cycle, normal, pressed, selected, disabled)
		button.SetFont (font)
		button.SetColor (LIGHT)
		button.SetText (text)
		return button

	def Star (self, control, x, y):
		star = self.window.CreateButton (control, x, y, 16, 16)
		star.SetFlags (IE_GUI_BUTTON_NO_IMAGE | IE_GUI_BUTTON_PICTURE | IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		star.SetPicture (GemRB.GetSprite ("GUIDCPFC", -1, 0, 0))
		return star

	def Create (self):
		"""A new view goes behind the others."""
		window = self.window
		window.SetBackground ("GMPCARBD")
		self.title = window.CreateLabel (5, 44, 9, 552, 28, "REALMS", "", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)

		self.sectionStars = []
		self.sectionButtons = []
		for i, (section, actions) in enumerate (SECTIONS):
			self.sectionStars.append (self.Star (30 + i, 21, 103 + i * 24))
			button = self.Plate (10 + i, 20, 101 + i * 24, SECTION_PLATE, "NORMAL", section)
			# the space for the star
			button.SetFlags (IE_GUI_BUTTON_ALIGN_ANCHOR, OP_OR)
			button.SetAnchor (12, 0)
			button.OnPress (lambda button, i = i: self.GoTo (i))
			self.sectionButtons.append (button)

		self.heads = [window.CreateLabel (20 + i, x, 95, width, 18, "STONESML", "", align | IE_FONT_ALIGN_MIDDLE)
			for i, (x, width, align) in enumerate (((191, 150, IE_FONT_ALIGN_LEFT), (KEY_COLUMNS[0], 104, IE_FONT_ALIGN_CENTER), (KEY_COLUMNS[1], 104, IE_FONT_ALIGN_CENTER)))]

		self.rows = []
		for i in range (ROWS):
			y = TOP + i * PITCH
			star = self.Star (100 + i, 171, y + 4)
			fields = []
			for field, x in enumerate (KEY_COLUMNS):
				button = self.Plate (140 + 20 * field + i, x, y, KEY_PLATE, "NORMAL")
				button.OnPress (lambda button, i = i, field = field: self.OnClick (i, field))
				button.OnRightPress (lambda button, i = i, field = field: self.OnClick (i, field, True))
				button.OnMouseEnter (lambda button, i = i, field = field: self.OnPointer (i, field))
				button.OnMouseLeave (lambda button: self.OnPointer (None))
				fields.append (button)
			name = window.CreateButton (120 + i, 171, y, KEY_COLUMNS[0] - 173, 24)
			name.SetFont ("NORMAL")
			name.SetFlags (IE_GUI_BUTTON_ALIGN_LEFT | IE_GUI_BUTTON_ALIGN_ANCHOR, OP_OR)
			name.SetAnchor (20, 0)
			name.OnPress (lambda button, i = i: self.OnClick (i))
			name.OnMouseEnter (lambda button, i = i: self.OnPointer (i))
			name.OnMouseLeave (lambda button: self.OnPointer (None))
			self.rows.append ((star, name, fields))

		self.bar = window.CreateScrollBar (200, { "x": 592, "y": 113, "w": 12, "h": 231 })
		self.bar.OnChange (lambda bar: self.OnScroll ())
		window.SetEventProxy (self.bar)

		self.help = window.CreateTextArea (201, 34, 362, 566, 48, "NORMAL")
		self.help.SetColor (TEXT) # before the first text with a color

		self.tools = []
		for i in range (TOOLS):
			button = self.Plate (210 + i, 113 + i * 103, 413, KEY_PLATE, "STONESML")
			button.OnPress (lambda button, i = i: self.OnTool (i))
			self.tools.append (button)
		self.done = self.Plate (220, 164, 441, DONE_PLATE, "STONEBIG", "Done")
		self.done.OnPress (lambda: self.Done ())
		self.cancel = self.Plate (221, 331, 441, CANCEL_PLATE, "STONEBIG", "Cancel")
		self.cancel.OnPress (lambda: self.Cancel ())
		self.tabs = []
		if self.openSettings:
			self.tabs = CreateTabs (window, self.Plate, 1)
			self.tabs[0].OnPress (lambda: self.ToSettings ())
			self.tabs[1].OnPress (lambda: self.Stop ())

		# a click on an empty place
		window.CreateButton (1, 0, 0, 640, 480).OnPress (lambda: self.Stop ())

	# --- what shows ---

	def Rows (self):
		"""The actions of the section. For the reset: all keys of the player."""
		if self.state == RESET:
			return KeyActions.Differences (self.keys, KeyActions.Defaults)
		return [action for action in SECTIONS[self.section][1] if not action.flags & LATER]

	def Action (self):
		return self.Rows ()[self.row]

	def Changes (self):
		return KeyActions.Differences (self.keys, KeyActions.Keys)

	def Update (self):
		"""Shows the state of the window."""
		reset = self.state == RESET
		self.title.SetText ("reset the keys" if reset else "assign keys")
		# the question about the reset has the title in place of the tabs
		self.title.SetVisible (reset or not self.tabs)
		for tab in self.tabs:
			tab.SetVisible (not reset)
		for head, text in zip (self.heads, ("Action", "Your key", "Default") if reset else ("Action", "Key 1", "Key 2")):
			head.SetText (text)
			head.SetColor (GOLD)

		own = { SECTION_OF[action.name] for action, field in KeyActions.Differences (self.keys, KeyActions.Defaults) }
		for i, (section, actions) in enumerate (SECTIONS):
			self.sectionStars[i].SetVisible (section in own)
			self.sectionButtons[i].SetState (IE_GUI_BUTTON_SELECTED if i == self.section else IE_GUI_BUTTON_UNPRESSED)

		rows = self.Rows ()
		last = max (0, len (rows) - ROWS)
		self.first = min (self.first, last)
		GemRB.SetVar ("KeysTop", self.first)
		self.bar.SetVarAssoc ("KeysTop", self.first, 0, last)
		self.bar.SetVisible (last > 0)
		for i in range (ROWS):
			index = self.first + i
			row = rows[index] if index < len (rows) else None
			for view in (self.rows[i][1], *self.rows[i][2]):
				view.SetVisible (row is not None)
			if row is None:
				self.rows[i][0].SetVisible (False)
			elif reset:
				self.ShowDifference (i, *row)
			else:
				self.ShowAction (i, index, row)

		self.ShowText ()
		self.ShowButtons ()

	def ShowAction (self, i, index, action):
		star, name, fields = self.rows[i]
		selected = index == self.row
		asks = self.state in (WAIT, ASK)
		dark = asks and not selected or self.state in (FIND, LEAVE)
		star.SetVisible (self.keys[action.name] != KeyActions.Defaults[action.name])
		name.SetText (action.label)
		name.SetColor (GREY if dark else LIGHT if selected else TEXT)
		name.SetBorder (0, BAND, selected and not dark, 1)
		for field, button in enumerate (fields):
			key = self.keys[action.name][field]
			here = selected and field == self.field
			fixed = action.flags & FIXED or action.flags & FIXED1 and field == 0
			color = LIGHT if key else GREY
			frame = CURSOR if here and self.button is None and self.state == NORMAL else None
			text = _Short (key)
			if fixed or dark or key and not KeyActions.IsOnKeyboard (key):
				color = GREY
			elif key and KeyActions.Conflicts (self.keys, action.name, key):
				color = RED # the player wrote it in the file
			if here and self.state == WAIT:
				color, frame, text = GOLD, GLOW, self.waitText
			elif here and self.state == ASK:
				color, frame, text = RED, ALARM, _Short (self.newKey)
			button.SetState (IE_GUI_BUTTON_FAKEDISABLED if fixed else IE_GUI_BUTTON_UNPRESSED)
			button.SetText (text)
			button.SetColor (color)
			button.SetBorder (0, frame or CURSOR, frame is not None, 0)
			button.SetBorder (1, SHADE, bool (dark), 1)

	def ShowDifference (self, i, action, field):
		star, name, fields = self.rows[i]
		star.SetVisible (True)
		name.SetText ("%s, key %d" % (action.label, field + 1))
		name.SetColor (TEXT)
		name.SetBorder (0, BAND, 0, 1)
		for button, keymap, color in zip (fields, (self.keys, KeyActions.Defaults), (RED, GOLD)):
			key = keymap[action.name][field]
			button.SetState (IE_GUI_BUTTON_UNPRESSED)
			button.SetText (_Short (key))
			button.SetColor (color)
			button.SetBorder (0, CURSOR, 0, 0)
			button.SetBorder (1, SHADE, 0, 1)

	def ShowText (self):
		text = self.message
		if text is None:
			text = self.Explain (self.Action ())
		self.help.SetText (text)

	def Explain (self, action):
		"""The text for the selected action."""
		lines = [_Gold (action.label + ": ") + action.help, "%s Default: %s." % (KeyActions.PLACE_TEXTS[action.places], _Keys (KeyActions.Defaults[action.name])), HINT]
		if action.flags & FIXED:
			lines[1:] = ["%s You cannot change this key." % KeyActions.PLACE_TEXTS[action.places]]
		elif action.flags & FIXED1:
			lines[2] = "Key 1 is always %s. You can change key 2." % action.keys[0]
		for key in self.keys[action.name]:
			others = KeyActions.Conflicts (self.keys, action.name, key) if key else []
			if others:
				lines[2] = _Gold ("%s is also a key of %s. Only one of them works." % (KeyName (key), others[0][0].label))
			elif key and not KeyActions.IsOnKeyboard (key):
				lines[2] = "%s is not on your keyboard. %s" % (KeyName (key), HINT.split (". ")[0] + ".")
		return "\n".join (lines)

	def ShowButtons (self):
		"""The buttons below the text: a list of (text, function). No function: the button is grey."""
		old = self.OldKey ()
		tools = {
			NORMAL: [("Find a key", self.Find), None, None, ("Reset...", self.Reset if KeyActions.Differences (self.keys, KeyActions.Defaults) else None)],
			WAIT: [None, None, None, (old, self.Stop)],
			FIND: [None, None, None, ("Stop", self.Stop)],
			ASK: [("Swap", self.canSwap and self.Swap), ("Use here", self.canUse and self.UseHere), None, (old, self.Stop)],
			RESET: [("All keys", self.ResetAll), ("This section", self.ResetSection if self.sectionChanges else None), None, ("Keep mine", self.Stop)],
			LEAVE: [("Save", self.Done), ("Do not save", self.Close), None, ("Back", self.Stop)],
		}[self.state]
		self.handlers = [tool and tool[1] or None for tool in tools]
		for i, (button, tool) in enumerate (zip (self.tools, tools)):
			button.SetVisible (tool is not None)
			button.SetText (tool[0] if tool else "")
			button.SetState (IE_GUI_BUTTON_UNPRESSED if self.handlers[i] else IE_GUI_BUTTON_DISABLED)
		for button in (self.done, self.cancel):
			button.SetState (IE_GUI_BUTTON_UNPRESSED if self.state == NORMAL else IE_GUI_BUTTON_DISABLED)
		for button in (*self.tools, *self.tabs, self.done, self.cancel):
			button.SetBorder (0, CURSOR, button == self.button, 0)

	canSwap = canUse = None
	sectionChanges = 0
	waitText = ""

	def OldKey (self):
		"""The text of the button that changes nothing."""
		key = self.keys[self.Action ().name][self.field] if self.state in (WAIT, ASK) else None
		text = "Keep " + KeyName (key) if key else "Stop"
		return text if len (text) < 13 else "Keep it"

	# --- the mouse ---

	def OnPointer (self, i, field = None):
		self.pointer = i
		if i is not None and self.state == NORMAL:
			self.Select (self.first + i, self.field if field is None else field)

	def OnClick (self, i, field = None, remove = False):
		if self.state in (RESET, LEAVE):
			return
		self.state = NORMAL
		self.Select (self.first + i, self.field if field is None else field)
		if remove:
			self.Remove ()
		elif field is not None:
			self.Change ()

	def OnScroll (self):
		first = GemRB.GetVar ("KeysTop") or 0
		if first == self.first:
			return
		self.first = first
		if self.state in (NORMAL, RESET):
			# the pointer is now above a different action
			row = first + self.pointer if self.pointer is not None else min (max (self.row, first), first + ROWS - 1)
			if row != self.row and self.state == NORMAL:
				self.Select (row, self.field)
				return
		self.Update ()

	def OnTool (self, i):
		if self.handlers[i]:
			self.handlers[i] ()

	# --- the keyboard ---

	def OnKey (self, code, mod, down, repeat):
		"""Each key comes here first. Returns False if the window does not use it."""
		waits = self.state in (WAIT, FIND)
		if not code:
			# the game lost the keyboard
			if waits:
				self.Stop ()
			return True
		if waits:
			self.TakeKey (code, mod, down, repeat)
			return True
		if not down:
			return False

		steps = { CODES["Up"]: (-1, 0), CODES["Down"]: (1, 0), CODES["Left"]: (0, -1), CODES["Right"]: (0, 1) }
		if code in steps:
			self.Step (*steps[code])
		elif repeat:
			pass # one key press does one thing
		elif code == CODES["Page Up"] or code == CODES["Page Down"]:
			if self.state in (NORMAL, RESET):
				self.GoTo ((self.section + (1 if code == CODES["Page Down"] else -1)) % len (SECTIONS))
		elif code == CODES["Tab"]:
			self.NextButton (-1 if mod & GEM_MOD_SHIFT else 1)
		elif code == CODES["Enter"]:
			self.Enter ()
		elif code == CODES["Escape"]:
			if self.state == NORMAL:
				self.Cancel ()
			else:
				self.Stop ()
		elif code in (CODES["Delete"], CODES["Backspace"]):
			if self.state == NORMAL and self.button is None:
				self.Remove ()
		else:
			return False
		return True

	def Step (self, rows, fields):
		"""An arrow key: the next action, field or button."""
		if self.state == RESET and rows:
			self.first = max (0, min (self.first + rows, len (self.Rows ()) - ROWS))
			self.Update ()
		elif self.button is not None:
			if fields:
				self.NextButton (fields)
			elif self.state == NORMAL:
				self.button = None
				self.Update ()
		elif self.state == NORMAL:
			row = max (0, min (self.row + rows, len (self.Rows ()) - 1))
			self.first = max (row - ROWS + 1, min (self.first, row))
			self.Select (row, max (0, min (self.field + fields, 1)))

	def Buttons (self):
		"""The buttons that the player can press now. None is the list."""
		buttons = [button for button, handler in zip (self.tools, self.handlers) if handler]
		return [None] + buttons + self.tabs[:1] + [self.done, self.cancel] if self.state == NORMAL else buttons

	def NextButton (self, step):
		buttons = self.Buttons ()
		index = buttons.index (self.button) if self.button in buttons else 0
		self.button = buttons[(index + step) % len (buttons)]
		self.Update ()

	def Enter (self):
		if self.button is None:
			if self.state == NORMAL:
				self.Change ()
		elif self.button in self.tools:
			self.OnTool (self.tools.index (self.button))
		elif self.button == self.done:
			self.Done ()
		elif self.button == self.cancel:
			self.Cancel ()
		else:
			self.ToSettings ()

	def TakeKey (self, code, mod, down, repeat):
		"""A key while the window waits for a new key, or for a key to find."""
		if code in MODIFIER_KEYS:
			own = MODIFIERS[MODIFIER_KEYS.index (code)][1]
			alone = self.modifier == code and not down
			self.modifier = code if down and not mod else None
			if alone and (self.state == FIND or self.Action ().type == HOLD):
				self.NewKey ((code, 0))
				return
			mod = mod | own if down else mod
			self.waitText = "".join (name + "+" for name, bit in MODIFIERS if mod & bit) + "..." if mod else "press a key"
			self.Update ()
		elif down and not repeat:
			self.modifier = None
			if code == CODES["Escape"]:
				self.Stop ()
			else:
				self.NewKey ((code, mod))

	# --- the functions ---

	def Answer (self, state, text, safe = None):
		"""Shows a question, or the list again. safe: this button is selected, it changes nothing."""
		self.state = state
		self.message = text
		self.button = self.tools[safe] if safe is not None else None
		self.Update ()

	def Select (self, row, field):
		self.row = max (0, min (row, len (self.Rows ()) - 1))
		self.field = field
		self.Answer (self.state, None)

	def GoTo (self, section):
		"""Shows a section."""
		self.section = section
		self.first = 0
		if self.state == RESET:
			self.Reset ()
			return
		self.state = NORMAL
		self.Select (0, 0)

	def Stop (self):
		"""Escape, a click on a different place, and the button on the right: nothing changes."""
		if self.state == NORMAL:
			return
		if self.state == RESET:
			self.first = 0
		self.state = NORMAL
		self.Select (self.row, self.field)

	def Change (self):
		"""The field waits for a new key."""
		action, field = self.Action (), self.field
		if action.flags & FIXED or action.flags & FIXED1 and field == 0:
			self.Answer (NORMAL, _Gold (action.label + ": ") + "you cannot change this key.")
			return
		self.modifier = None
		self.waitText = "press a key"
		old = self.keys[action.name][field]
		alone = "Ctrl, Shift or Alt works also alone." if action.type == HOLD else "Ctrl, Shift or Alt with a key is possible."
		self.Answer (WAIT, "%spress the new key now. %s\n%s" % (_Gold ("%s, key %d: " % (action.label, field + 1)), alone,
			"The old key is %s. It stays if you press Escape or click on a different place." % _Gold (KeyName (old)) if old
			else "Escape or a click on a different place stops this."))

	def NewKey (self, key):
		if self.state == FIND:
			self.Found (key)
			return
		action, field = self.Action (), self.field
		name = action.name
		old = self.keys[name][field]
		refused = KeyActions.RefuseKey (action, key)
		if key in KeyActions.CheatKeys ("CHEAT_CONSOLE"):
			refused = "%s is fixed: it opens the console." % KeyName (key)
		if refused:
			self.waitText = "press a key"
			self.Answer (WAIT, _Gold (refused) + "\nPress a different key. Escape stops this%s." % (", and %s stays" % KeyName (old) if old else ""))
		elif key == old:
			self.Answer (NORMAL, "%s is already this key." % _Gold (KeyName (key)))
		elif key == self.keys[name][1 - field]:
			self.Answer (NORMAL, "%s is already key %d of this action." % (_Gold (KeyName (key)), 2 - field))
		elif KeyActions.Conflicts (self.keys, name, key):
			self.newKey = key
			self.AskConflict ()
		else:
			self.keys[name][field] = key
			self.Answer (NORMAL, self.Report (old))

	def AskConflict (self):
		action, field, key = self.Action (), self.field, self.newKey
		old = self.keys[action.name][field]
		others = KeyActions.Conflicts (self.keys, action.name, key)
		self.canSwap, noSwap = KeyActions.Swap (self.keys, action.name, field, key)
		self.canUse, noUse = KeyActions.UseHere (self.keys, action.name, field, key)

		other, otherField = others[0]
		if len (others) == 1:
			names = "%s (%s)" % (_Gold (other.label), SECTION_OF[other.name])
			rest = self.keys[other.name][1 - otherField]
			use = "%s has %s then." % (other.label, "only " + KeyName (rest) if rest else "no key")
		else:
			names = " and ".join (_Gold (other.label) for other, otherField in others[:2])
			use = "they lose it."
		swap = "%s gets %s." % (other.label, KeyName (old)) if self.canSwap else "not possible, %s." % noSwap
		if not self.canUse:
			use = "not possible, %s." % noUse
		self.Answer (ASK, "%s is already a key of %s.\n%s%s %s%s" % (_Gold (KeyName (key)), names, _Gold ("Swap: "), swap, _Gold ("Use here: "), use), TOOLS - 1)

	def Report (self, old, more = ""):
		"""The text after a change of the selected field."""
		action = self.Action ()
		key = self.keys[action.name][self.field]
		lines = ["%s has %s now.%s" % (_Gold (action.label), _Gold ("the key " + KeyName (key)) if key else "no key %d" % (self.field + 1), " Before: %s." % KeyName (old) if old else ""), more]
		others = [other for other, field in KeyActions.Users (self.keys, key) if other.name != action.name] if key else []
		if key and not key[1] and "R" in action.places and chr (key[0]) in SCRIPT_KEYS:
			lines.append ("Some scripts of the game use this key. Your key goes first.")
		elif key and any (key in KeyActions.CheatKeys (cheat.name) for cheat in KeyActions.CHEATS):
			lines.append ("%s also starts a test function. Your key goes first." % KeyName (key))
		elif others:
			lines.append ("%s also is a key of %s (%s)." % (KeyName (key), others[0].label, SECTION_OF[others[0].name]))
		lines.append ("Done saves your changes.")
		return "\n".join (line for line in lines if line)

	def Swap (self):
		action, field = self.Action (), self.field
		old = self.keys[action.name][field]
		other = KeyActions.Conflicts (self.keys, action.name, self.newKey)[0][0]
		self.keys = self.canSwap
		self.Answer (NORMAL, self.Report (old, "%s has the key %s now." % (_Gold (other.label), KeyName (old))))

	def UseHere (self):
		action, field = self.Action (), self.field
		old = self.keys[action.name][field]
		others = [other for other, otherField in KeyActions.Conflicts (self.keys, action.name, self.newKey)]
		self.keys = self.canUse
		self.Answer (NORMAL, self.Report (old, " ".join ("%s has %s now." % (_Gold (other.label), _Keys (self.keys[other.name])) for other in others[:2])))

	def Remove (self):
		action, field = self.Action (), self.field
		old = self.keys[action.name][field]
		if action.flags & FIXED or action.flags & FIXED1 and field == 0:
			self.Answer (NORMAL, _Gold (action.label + ": ") + "you cannot remove this key.")
		elif not old:
			self.Answer (NORMAL, "This field has no key.")
		elif action.flags & NEEDED and KeyActions.IsLastKey (self.keys, action.name, field):
			self.Answer (NORMAL, "%sthis action needs a key, because the game has no button for it.\nSet a different key first." % _Gold (action.label + ": "))
		else:
			self.keys[action.name][field] = None
			self.Answer (NORMAL, self.Report (old))

	def Find (self):
		self.modifier = None
		self.waitText = ""
		self.Answer (FIND, "%spress a key now. The window shows the actions of the key.\nEscape or a click on a different place stops this." % _Gold ("Find a key: "))

	def Found (self, key):
		"""Shows the action of a key. The same key again shows the next action."""
		uses = KeyActions.Users (self.keys, key)
		text = KeyName (key)
		if not uses and key[1] and not key[1] & GEM_MOD_CTRL:
			# Shift and Alt do not change a key that has no action with them
			key = (key[0], 0)
			uses = KeyActions.Users (self.keys, key)
			text = "%s works as %s" % (text, KeyName (key))
		cheat = next ((cheat for cheat in KeyActions.CHEATS if key in KeyActions.CheatKeys (cheat.name)), None)
		if not uses:
			self.Answer (NORMAL, "%s starts a test function: %s." % (_Gold (text), cheat.label) if cheat else "%s has no action." % _Gold (text))
			return
		here = (self.Action (), self.field)
		action, field = uses[(uses.index (here) + 1) % len (uses) if here in uses else 0]
		self.section = [section for section, actions in SECTIONS].index (SECTION_OF[action.name])
		self.row = [row.name for row in SECTIONS[self.section][1] if not row.flags & LATER].index (action.name)
		self.field = field
		self.first = max (0, self.row - ROWS // 2)
		self.Answer (NORMAL, "%s: %s." % (_Gold (text), ", ".join ("%s (%s)" % (use.label, SECTION_OF[use.name]) for use, useField in uses)))

	def Reset (self):
		"""The question before the reset, with the list of the keys of the player."""
		section = SECTIONS[self.section][0]
		everything = len (KeyActions.Differences (self.keys, KeyActions.Defaults))
		self.sectionKeys = KeyActions.ResetKeymap (self.keys, section)
		changes = KeyActions.Differences (self.keys, self.sectionKeys)
		self.sectionChanges = len (changes)
		others = [action.label for action, field in changes if SECTION_OF[action.name] != section]
		if self.state != RESET:
			self.first = 0
		self.Answer (RESET, "%s You lose the keys in the column \"Your key\". %s\n%s%s%s\nUntil you click on Done, you can go back with Cancel." % (
			_Gold ("Reset the keys?"), _Gold ("All keys: ") + _Count (everything) + ".", _Gold ("This section (%s): " % section), _Count (len (changes)) + ".",
			" It also changes %s." % others[0] if others else ""), TOOLS - 1)

	def ResetAll (self):
		self.EndReset (KeyActions.ResetKeymap (self.keys), "All actions have their default keys now.")

	def ResetSection (self):
		self.EndReset (self.sectionKeys, "%s: the actions have their default keys now." % SECTIONS[self.section][0])

	def EndReset (self, keys, text):
		self.keys = keys
		self.first = self.row = self.field = 0
		self.Answer (NORMAL, _Gold (text) + "\nDone saves this. Cancel brings your keys back.")

	def Save (self):
		"""Saves the keys. They work at once. Returns False if that is not possible."""
		error = KeyActions.Save (self.keys) if self.Changes () else None
		if error:
			self.Answer (NORMAL, _Gold ("The game cannot write the file with your keys.") + "\n%s\nYour changes are still in this window." % error)
		return not error

	def Done (self):
		if self.Save ():
			self.Close ()

	def ToSettings (self):
		"""The other tab. It keeps the changes, as "Done"."""
		if self.Save ():
			self.Close ()
			self.openSettings ()

	def Cancel (self):
		changes = len (self.Changes ())
		if changes:
			self.Answer (LEAVE, _Gold ("You changed %s. Save %s?" % (_Count (changes), "it" if changes == 1 else "them")) + "\nBack: the window stays open.", TOOLS - 1)
		else:
			self.Close ()

	def Close (self):
		self.window.Close ()

def _Count (number):
	return "1 key" if number == 1 else "%d keys" % number

Window = None

def OpenKeyWindow (openSettings = None):
	"""openSettings: a function for the tab "Settings". Without it, the window has no tabs."""
	global Window
	Window = KeyWindow (openSettings)
