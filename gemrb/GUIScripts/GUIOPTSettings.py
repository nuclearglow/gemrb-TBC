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

# GUIOPTSettings.py - bgturn: the window with all settings (options, "Settings").
# The settings and their sections are in Settings.py. The window has no CHU file, as the key window.
# The game shows each change at once. "Cancel" brings back the values from the time the window opened.

import GameCheck
import GemRB
import GUIOPTKeys
import KeyActions
import Settings
from GUIDefines import *
from GUIOPTKeys import BAND, CANCEL_PLATE, CURSOR, DONE_PLATE, GOLD, GREY, KEY_PLATE, LIGHT, SECTION_PLATE, TEXT
from KeyActions import CODES
from Settings import BOX, SLIDER, CHOICE

WINDOW_ID, QUESTION_ID = 991, 992
ROWS = 9
PITCH = 26
TOP = 117
NAME_X = 191
CONTROL_X = 420
# the longest value, "Core rules", has 64 pixels in the high resolution font. The dark field ends at 625.
VALUE_WIDTH = 68
# the grid for a section of many boxes: two columns
GRID_ROWS = 6
GRID_SIZE = 12
# the slider of the game: picture of the track, picture of the knob, place of the knob, its way in pixels
SLIDER_ART = ("GUISLDR", "SLDRSTAR", 14, 6)
SLIDER_WAY = 100
HEADING_LINE = { 'r' : 200, 'g' : 148, 'b' : 74, 'a' : 128 }

Window = None

def Active ():
	"""The modded game has this window. Other games keep their options windows."""
	return KeyActions.Active and GameCheck.IsBG2 () and not GameCheck.IsBG2EE ()

def OpenSettingsWindow ():
	global Window
	Window = SettingsWindow ()

def _State (button, on, locked = False):
	if locked:
		button.SetState (IE_GUI_BUTTON_DISABLED)
	else:
		button.SetState (IE_GUI_BUTTON_SELECTED if on else IE_GUI_BUTTON_UNPRESSED)

class SettingsWindow:
	def __init__ (self, section = 0):
		self.sections = Settings.Sections ()
		# the values for "Cancel": one for each variable
		self.old = {}
		for name, settings in self.sections:
			for setting in settings:
				if setting.variable:
					self.old[setting.variable] = (setting, GemRB.GetVar (setting.variable))
		self.section = section
		self.lines = () # the list: (heading, None) or (None, place of the setting in the section)
		self.first = 0 # the first line that shows
		self.row = 0 # the selected setting
		self.question = None
		self.shown = {} # row: the position of its slider

		width, height = GemRB.GetSystemVariable (SV_WIDTH), GemRB.GetSystemVariable (SV_HEIGHT)
		self.window = GemRB.CreateView (WINDOW_ID, IE_GUI_WINDOW, { "x": (width - 640) // 2, "y": (height - 480) // 2, "w": 640, "h": 480 })
		self.window.AddAlias ("SETWIN")
		self.window.SetFlags (WF_BORDERLESS, OP_OR)
		self.Create ()
		self.window.OnClose (lambda: KeyActions.Listen (None))
		KeyActions.Listen (self.OnKey)
		self.Update ()
		self.window.ShowModal (MODAL_SHADOW_GRAY)

	# --- the views ---

	def Plate (self, window, control, x, y, plate, font, text):
		bam, cycle, normal, pressed, selected, disabled, width, height = plate
		button = window.CreateButton (control, x, y, width, height)
		button.SetSprites (bam, cycle, normal, pressed, selected, disabled)
		button.SetFont (font)
		button.SetColor (LIGHT)
		button.SetText (text)
		return button

	def CheckBox (self, control, x, y, action):
		box = self.window.CreateButton (control, x, y, 21, 21)
		box.SetSprites ("ROUNDBUT", 0, 0, 1, 2, 3)
		box.OnPress (action)
		return box

	def Name (self, control, x, y, width):
		name = self.window.CreateButton (control, x, y, width, 22)
		name.SetFont ("NORMAL")
		name.SetFlags (IE_GUI_BUTTON_ALIGN_LEFT | IE_GUI_BUTTON_ALIGN_ANCHOR, OP_OR)
		name.SetAnchor (4, 0)
		return name

	def Create (self):
		"""A new view goes behind the others."""
		window = self.window
		window.SetBackground ("GMPCARBD")
		tabs = GUIOPTKeys.CreateTabs (window, lambda *plate: self.Plate (window, *plate), 0)
		tabs[1].OnPress (lambda: self.OpenKeys ())

		self.sectionButtons = []
		for i, (section, settings) in enumerate (self.sections):
			button = self.Plate (window, 10 + i, 20, 101 + i * 24, SECTION_PLATE, "NORMAL", section)
			button.OnPress (lambda button, i = i: self.GoTo (i))
			self.sectionButtons.append (button)

		self.head = window.CreateLabel (20, NAME_X, 95, 390, 18, "STONESML", "", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE)
		self.info = window.CreateLabel (21, NAME_X, 116, 430, 20, "NORMAL", "Pause the game automatically. A turn-based fight does not pause.", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE)

		self.rows = []
		for i in range (ROWS):
			y = TOP + i * PITCH
			box = self.CheckBox (120 + i, CONTROL_X, y, lambda button, i = i: self.OnBox (i))
			slider = window.CreateSlider (140 + i, CONTROL_X, y - 2, 130, 25, *SLIDER_ART, 10, 11)
			slider.OnChange (lambda slider, i = i: self.OnSlide (i))
			choice = self.Plate (window, 160 + i, CONTROL_X, y - 1, KEY_PLATE, "NORMAL", "")
			choice.OnPress (lambda button, i = i: self.OnChoice (i, 1))
			value = window.CreateLabel (180 + i, CONTROL_X + 134, y, VALUE_WIDTH, 22, "FLOATTXT", "", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE)
			value.SetColor (GOLD)
			name = self.Name (100 + i, NAME_X - 4, y, CONTROL_X - NAME_X - 2)
			name.OnPress (lambda button, i = i: self.OnName (i))
			for view in (box, slider, choice, name):
				view.OnMouseEnter (lambda view, i = i: self.OnPointer (self.At (i)))
			self.rows.append ((name, box, slider, choice, value))

		self.headings = []
		for i in range (ROWS):
			y = TOP + i * PITCH
			heading = window.CreateLabel (340 + i, NAME_X, y, 385, 20, "STONESML", "", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE)
			heading.SetColor (GOLD)
			line = window.CreateButton (360 + i, NAME_X, y + 20, 385, 1)
			line.SetBorder (0, HEADING_LINE, 1, 1)
			self.headings.append ((heading, line))

		self.grid = []
		for i in range (GRID_SIZE):
			x = NAME_X + (i // GRID_ROWS) * 201
			y = 144 + (i % GRID_ROWS) * 31
			box = self.CheckBox (300 + i, x, y, lambda button, i = i: self.OnBox (i))
			name = self.Name (320 + i, x + 26, y, 170)
			name.OnPress (lambda button, i = i: self.OnBox (i))
			for view in (box, name):
				view.OnMouseEnter (lambda view, i = i: self.OnPointer (i))
			self.grid.append ((name, box))

		self.bar = window.CreateScrollBar (1200, { "x": 592, "y": 113, "w": 12, "h": 231 })
		self.bar.OnChange (lambda bar: self.OnScroll ())
		window.SetEventProxy (self.bar)

		self.help = window.CreateTextArea (201, 34, 362, 566, 48, "NORMAL")
		self.help.SetColor (TEXT) # before the first text with a color

		defaults = self.Plate (window, 211, 422, 413, KEY_PLATE, "STONESML", "Defaults")
		defaults.OnPress (lambda: self.AskDefaults ())
		save = self.Plate (window, 220, 164, 441, DONE_PLATE, "STONESML", "Save & Close")
		save.OnPress (lambda: self.Save ())
		cancel = self.Plate (window, 221, 331, 441, CANCEL_PLATE, "STONEBIG", "Cancel")
		cancel.OnPress (lambda: self.Cancel ())

	# --- what shows ---

	def Settings (self):
		"""The settings of the section that show now."""
		return [setting for setting in self.sections[self.section][1] if not (setting.hidden and setting.hidden ())]

	def IsGrid (self):
		"""A section of boxes with more settings than rows shows two columns."""
		settings = self.Settings ()
		return ROWS < len (settings) <= GRID_SIZE and all (setting.kind == BOX for setting in settings)

	def Lines (self):
		"""The settings of the section, with a heading above each group."""
		lines = []
		group = None
		for i, setting in enumerate (self.Settings ()):
			if setting.group != group:
				group = setting.group
				lines.append ((group, None))
			lines.append ((None, i))
		return lines

	def Update (self):
		settings = self.Settings ()
		self.lines = self.Lines ()
		grid = self.IsGrid ()
		self.row = max (0, min (self.row, len (settings) - 1))
		self.head.SetText (self.sections[self.section][0])
		self.head.SetColor (GOLD)
		self.info.SetVisible (grid)
		self.info.SetColor (GREY)
		for i, button in enumerate (self.sectionButtons):
			button.SetState (IE_GUI_BUTTON_SELECTED if i == self.section else IE_GUI_BUTTON_UNPRESSED)

		last = 0 if grid else max (0, len (self.lines) - ROWS)
		self.first = min (self.first, last)
		GemRB.SetVar ("SetsTop", self.first)
		self.bar.SetVarAssoc ("SetsTop", self.first, 0, last)
		self.bar.SetVisible (last > 0)

		for i, views in enumerate (self.rows):
			heading, index = self.lines[self.first + i] if not grid and self.first + i < len (self.lines) else (None, None)
			self.ShowRow (i, settings[index] if index is not None else None)
			label, line = self.headings[i]
			label.SetText (heading or "")
			label.SetVisible (heading is not None)
			line.SetVisible (heading is not None)
		for i, (name, box) in enumerate (self.grid):
			setting = settings[i] if grid and i < len (settings) else None
			name.SetVisible (setting is not None)
			box.SetVisible (setting is not None)
			if setting:
				name.SetText (setting.label)
				_State (box, setting.Get ())
		self.ShowSelection ()

	def ShowRow (self, i, setting):
		name, box, slider, choice, value = self.rows[i]
		kind = setting and setting.kind
		name.SetVisible (setting is not None)
		box.SetVisible (kind == BOX)
		slider.SetVisible (kind == SLIDER)
		choice.SetVisible (kind == CHOICE)
		value.SetVisible (kind == SLIDER and setting.show is not None)
		if not setting:
			return
		name.SetText (setting.label)
		locked = bool (setting.locked and setting.locked ())
		if kind == BOX:
			_State (box, setting.Get (), locked)
		elif kind == CHOICE:
			choice.SetText (dict (setting.values).get (setting.Get (), setting.values[0][1]))
			choice.SetColor (GOLD)
		else:
			count = (setting.high - setting.low) // setting.step + 1
			position = min (count - 1, max (0, (setting.Get () - setting.low + setting.step // 2) // setting.step))
			variable = "Settings Row %d" % i
			slider.SetSteps (count, max (1, SLIDER_WAY // (count - 1)))
			GemRB.SetVar (variable, position)
			self.shown[i] = position
			slider.SetVarAssoc (variable, 1)
			slider.SetDisabled (locked)
			if setting.show:
				value.SetText (setting.show (setting.Get ()))

	def ShowSelection (self):
		grid = self.IsGrid ()
		for i, views in enumerate (self.rows):
			self.Mark (views[0], not grid and self.At (i) == self.row)
		for i, views in enumerate (self.grid):
			self.Mark (views[0], grid and i == self.row)
		setting = self.Settings ()[self.row]
		lines = "[color=ffd68c]%s:[/color] %s" % (setting.label, setting.help)
		if setting.locked and setting.locked ():
			lines += "\nYou cannot change this now."
		self.help.SetText (lines)

	def Mark (self, name, selected):
		name.SetColor (LIGHT if selected else TEXT)
		name.SetBorder (0, BAND, selected, 1)

	# --- the mouse ---

	def OnPointer (self, row):
		if row is not None and row < len (self.Settings ()) and row != self.row:
			self.row = row
			self.ShowSelection ()

	def GoTo (self, section):
		self.section = section % len (self.sections)
		self.first = self.row = 0
		self.Update ()

	def OnScroll (self):
		first = GemRB.GetVar ("SetsTop") or 0
		if first != self.first:
			self.first = first
			shown = [index for heading, index in self.lines[first:first + ROWS] if index is not None]
			self.row = min (max (self.row, shown[0]), shown[-1])
			self.Update ()

	def At (self, i):
		"""The setting of the row or the grid place i. None: the row shows no setting."""
		if self.IsGrid ():
			return i
		line = self.first + i
		return self.lines[line][1] if line < len (self.lines) else None

	def Toggle (self, index):
		setting = self.Settings ()[index]
		self.row = index
		if not (setting.locked and setting.locked ()):
			setting.Set (0 if setting.Get () else 1)
		self.Update ()

	def OnBox (self, i):
		self.Toggle (self.At (i))

	def OnName (self, i):
		index = self.At (i)
		kind = self.Settings ()[index].kind
		if kind == BOX:
			self.Toggle (index)
		elif kind == CHOICE:
			self.OnChoice (i, 1)

	def OnChoice (self, i, step):
		index = self.At (i)
		setting = self.Settings ()[index]
		self.row = index
		setting.Set (setting.Next (step))
		self.Update ()

	def OnSlide (self, i):
		position = GemRB.GetVar ("Settings Row %d" % i) or 0
		# the slider also reports the position that the window gives it: that is not a change,
		# and the value of the setting can be between two positions
		if position == self.shown.get (i):
			return
		self.shown[i] = position
		index = self.At (i)
		setting = self.Settings ()[index]
		setting.Set (setting.low + setting.step * position)
		self.row = index
		if setting.show:
			self.rows[i][4].SetText (setting.show (setting.Get ()))
		self.ShowSelection ()

	# --- the keyboard ---

	def OnKey (self, code, mod, down, repeat):
		"""Each key comes here first. Returns False if the window does not use it."""
		if not down:
			# the key can be the one for full screen: the box shows the new mode
			self.Update ()
			return False
		if not code:
			return False
		if self.question:
			if code == CODES["Escape"]:
				self.Answer ()
			return True
		if code == CODES["Up"] or code == CODES["Down"]:
			self.row = max (0, min (self.row + (1 if code == CODES["Down"] else -1), len (self.Settings ()) - 1))
			if not self.IsGrid ():
				line = self.lines.index ((None, self.row))
				# the heading above the setting also shows
				top = line - 1 if line and self.lines[line - 1][0] else line
				self.first = max (line - ROWS + 1, min (self.first, top))
			self.Update ()
		elif code == CODES["Left"] or code == CODES["Right"]:
			self.Change (1 if code == CODES["Right"] else -1)
		elif code == CODES["Page Up"] or code == CODES["Page Down"]:
			if not repeat:
				self.GoTo (self.section + (1 if code == CODES["Page Down"] else -1))
		elif code == CODES["Enter"] or code == CODES["Space"]:
			setting = self.Settings ()[self.row]
			if not repeat and setting.kind != SLIDER:
				self.Change (1)
		elif code == CODES["Escape"]:
			self.Cancel ()
		else:
			return False
		return True

	def Change (self, step):
		"""The arrow keys change the selected setting."""
		setting = self.Settings ()[self.row]
		if setting.locked and setting.locked ():
			return
		if setting.kind == BOX:
			setting.Set (0 if setting.Get () else 1)
		elif setting.kind == CHOICE:
			setting.Set (setting.Next (step))
		else:
			setting.Set (min (setting.high, max (setting.low, setting.Get () + step * setting.step)))
		self.Update ()

	# --- the buttons ---

	def AskDefaults (self):
		width, height = GemRB.GetSystemVariable (SV_WIDTH), GemRB.GetSystemVariable (SV_HEIGHT)
		window = GemRB.CreateView (QUESTION_ID, IE_GUI_WINDOW, { "x": (width - 360) // 2, "y": (height - 360) // 2, "w": 360, "h": 360 })
		window.SetFlags (WF_BORDERLESS, OP_OR)
		window.SetBackground ("GUIERR2")
		text = window.CreateTextArea (1, 86, 72, 208, 110, "NORMAL")
		# The high resolution font NORMAL has higher lines: the text needs 120 pixels. The classic GUI does not have this font.
		text.SetFont ("MSGLOG14", 0)
		text.SetColor (TEXT)
		text.SetText ("[color=ffd68c]Set the defaults again?[/color]\n\nThis section: %s.\nAll settings: each section. The keys do not change.\n\nCancel in the settings window undoes this." % self.sections[self.section][0])
		answers = (("This section", lambda: self.Answer ([self.sections[self.section][1]])),
			("All settings", lambda: self.Answer ([settings for name, settings in self.sections])),
			("Keep mine", lambda: self.Answer ()))
		for i, ((x, y, w), (label, action)) in enumerate (zip (((44, 190, 270), (48, 221, 263), (67, 252, 228)), answers)):
			button = window.CreateButton (10 + i, x, y, w, 32)
			button.SetSprites ("GUIERRB", i, 0, 1, 0, 1)
			button.SetFont ("STONESML")
			button.SetText (label)
			button.OnPress (action)
		self.question = window
		window.ShowModal (MODAL_SHADOW_GRAY)

	def Answer (self, sections = ()):
		self.question.Close ()
		self.question = None
		for settings in sections:
			for setting in settings:
				if setting.default is not None:
					setting.Reset ()
		self.Update ()

	def OpenKeys (self):
		"""The other tab. It keeps the changes, as "Save & Close"."""
		self.Save ()
		GUIOPTKeys.OpenKeyWindow (self.Reopen)

	def Reopen (self):
		"""The tab "Settings" of the key window. A new window: the help texts can have new keys."""
		global Window
		Window = SettingsWindow (self.section)

	def Save (self):
		if not GemRB.SaveConfig ():
			print ("ARGH, could not write config to disk!!")
		self.window.Close ()

	def Cancel (self):
		for variable, (setting, value) in self.old.items ():
			if value is not None:
				Settings.SetRaw (setting, value)
		self.window.Close ()
