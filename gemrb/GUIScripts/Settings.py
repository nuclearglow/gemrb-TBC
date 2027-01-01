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

# Settings.py - bgturn: all settings of the settings window, and their sections.
# GUIOPTSettings.py shows them. A new setting needs an entry here and a line in defaults.ini.

import GemRB
import KeyActions
from GUIDefines import *
from ie_sounds import GEM_SND_VOL_MUSIC, GEM_SND_VOL_AMBIENTS

BOX, SLIDER, CHOICE = range (3)

class Setting:
	def __init__ (self, kind, label, variable, help, default, **more):
		self.kind = kind
		self.label = label
		self.variable = variable
		self.help = help
		self.default = default
		self.group = None # the heading above the setting in the list
		self.bit = None # a box for one bit of a variable with flags
		self.low, self.high, self.step = 0, 1, 1 # slider
		self.show = None # the text of the value of a slider
		self.values = () # choice: (value, text)
		self.shows = () # choice: the values that only show, a click does not select them
		self.apply = None # makes a new value work at once
		self.available = None # the setting shows only if this gives True
		self.hidden = None # the setting does not show while this gives True. A different setting can change it.
		self.locked = None # the player cannot change it if this gives True
		for name, value in more.items ():
			setattr (self, name, value)

	def Get (self):
		value = GemRB.GetVar (self.variable)
		if value is None:
			value = self.default if self.bit is None else 0
		if self.bit is not None:
			return 1 if value & self.bit else 0
		return value

	def Next (self, step):
		"""The next value of a choice."""
		values = [value for value, text in self.values if value not in self.shows]
		value = self.Get ()
		if value in self.shows:
			return values[0 if step > 0 else -1]
		return values[((values.index (value) if value in values else 0) + step) % len (values)]

	def Set (self, value):
		if self.bit is not None:
			flags = GemRB.GetVar (self.variable) or 0
			value = flags | self.bit if value else flags & ~self.bit
		SetRaw (self, value)

	def Reset (self):
		if not (self.locked and self.locked ()):
			self.Set (self.default)

class RuleSet (Setting):
	"""Sets the values of other settings. It has no variable: the values of the others tell which set is on."""
	def __init__ (self, label, help, settings, sets, custom):
		Setting.__init__ (self, CHOICE, label, None, help, None)
		self.settings = settings
		self.sets = [values for name, values in sets]
		self.values = tuple (enumerate ([name for name, values in sets] + [custom]))
		self.shows = (len (sets),)

	def Get (self):
		values = tuple (setting.Get () for setting in self.settings)
		return self.sets.index (values) if values in self.sets else len (self.sets)

	def Set (self, value):
		for setting, one in zip (self.settings, self.sets[value]):
			setting.Set (one)

def SetRaw (setting, value):
	"""Writes the whole variable and makes it work."""
	if value == GemRB.GetVar (setting.variable):
		return
	if setting.variable == "Always Run" and GemRB.GetView ("GC"):
		# the game view keeps its own copy: the function changes both
		GemRB.GameControlToggleAlwaysRun ()
		return
	GemRB.SetVar (setting.variable, value)
	if setting.apply:
		setting.apply ()

def Box (label, variable, help, default = 0, **more):
	return Setting (BOX, label, variable, help, default, **more)

def Bit (label, variable, bit, help, default = 0, **more):
	return Setting (BOX, label, variable, help, default, bit = bit, **more)

def Slider (label, variable, help, default, low, high, step, **more):
	return Setting (SLIDER, label, variable, help, default, low = low, high = high, step = step, **more)

def Choice (label, variable, help, default, values, **more):
	return Setting (CHOICE, label, variable, help, default, values = values, **more)

def _Group (name, settings):
	"""The settings of one heading."""
	for setting in settings:
		setting.group = name
	return settings

def _Gamma ():
	GemRB.SetGamma (min (40, max (0, GemRB.GetVar ("Brightness Correction") or 0)), min (5, max (0, GemRB.GetVar ("Gamma Correction") or 0)))

def _Ambient ():
	GemRB.UpdateVolume (GEM_SND_VOL_AMBIENTS)

def _Music ():
	GemRB.UpdateVolume (GEM_SND_VOL_MUSIC)

def _Volume (label, variable, help, apply = None):
	return Slider (label, variable, help, 100, 0, 100, 10, apply = apply)

def _Portraits ():
	if GemRB.GetView ("GC"):
		GemRB.RefreshLanePictures ()

def _LogFont ():
	if GemRB.GetView ("GC"):
		import MessageWindow
		MessageWindow.SetLogFont ()

def _Has (variable):
	return lambda: bool (GemRB.GetVar (variable))

def _ModeMessages (mode, when, actions):
	"""The messages that real time ("RT") and turn-based mode ("TB") set separately. Interface::GetModeSetting reads them."""
	return [
		Choice ("Attack rolls", mode + " Attack Roll Log", "The attack rolls %s in the log. THAC0: the classic numbers. D20: the roll and the bonus against the armor class, as in D&D 3rd and 5th edition." % when, 1,
			ATTACK_ROLLS),
		Box ("Combat information", mode + " Combat Log", "The log shows critical hits, saving throws and other combat data %s." % when, 1),
		Box ("Enemy actions", mode + " Enemy Action Log", "The log tells what an enemy does %s, for example %s. This does not change the lines of damage and conditions." % (when, actions), 1),
	]

def _Loot (label, variable, help, default, low, high, step, unit):
	return Slider (label, variable, help, default, low, high, step, show = lambda value: "%d %s" % (value, unit))

DIFFICULTIES = ("Easy", "Normal", "Core rules", "Hard", "Insane")
ATTACK_ROLLS = ((1, "THAC0"), (2, "D20"), (0, "Off"))
SOUND_FREQUENCY = ((3, "Always"), (2, "Seldom"), (1, "Never"))

def Sections ():
	"""The sections of the window: (name, settings). The help texts have the present keys."""
	zoom = KeyActions.TextOf (("ZOOM_IN", "Page Up"), ("ZOOM_OUT", "Page Down"))
	loot = KeyActions.TextOf (("LOOT", "V"))
	ap = "Auto Pause State"
	log = "Effect Text Level"
	gui = "GUIEnhancements"
	noThreat = lambda: GemRB.GetVar ("TB Opportunity Attacks") == 0

	general = [
		Slider ("Difficulty", "Difficulty Level", "Strength of enemies and damage to the party.", 2, 0, 4, 1,
			show = lambda value: DIFFICULTIES[min (4, max (0, value))], locked = lambda: GemRB.GetVar ("Nightmare Mode") == 1),
		Box ("Rest until healed", "Heal Party on Rest", "A rest continues until the party is healed."),
		Slider ("Tooltip delay", "Tooltips", "Time before a tooltip shows. At the right end, no tooltip shows.", 50, 0, 100, 10,
			apply = lambda: GemRB.UpdateTooltipDelay ()),
		Box ("Keys on tooltips", "Hotkeys On Tooltips", "A tooltip also shows the key of the button.", 1),
	]
	view = [
		Slider ("Mouse scroll speed", "Mouse Scroll Speed", "Speed of the map at the edge of the screen.", 15, 0, 50, 5,
			apply = lambda: GemRB.SetMouseScrollSpeed (GemRB.GetVar ("Mouse Scroll Speed"))),
		Slider ("Key scroll speed", "Keyboard Scroll Speed", "Speed of the map with the scroll keys.", 64, 0, 64, 4),
		Bit ("Stop scroll on focus loss", gui, GE_UNFOCUS_STOPS_SCROLLING, "The map stops when the mouse leaves the game window.", 1),
		Box ("Smooth zooming", "Smooth Zooming", "The mouse wheel and the keys %s and %s change the size of the map." % zoom, 1),
		Slider ("Circle markers", "GUI Feedback Level", "How many creatures have a coloured circle at their feet.", 5, 1, 6, 1),
		Box ("Group infravision", "Infravision", "One character with infravision is enough for the red night view.", 1),
		Box ("Dither always", "Always Dither", "A creature behind a wall always shows through the wall."),
		Box ("Weather", "Weather", "Rain, snow and lightning show on the map.", 1),
	]
	party = [
		Bit ("Identify on transfer", gui, GE_TRY_IDENTIFY_ON_TRANSFER, "The game tries to identify an item when you move it.", 1),
		Bit ("Remember identified", gui, GE_PERSISTENT_IDENTIFICATION, "An item of a known kind is identified at once.", 1),
		Bit ("Open bags directly", gui, GE_ALWAYS_OPEN_CONTAINER_ITEMS, "A bag opens its item list at once.", 1),
		Bit ("Grey empty containers", gui, GE_CONTAINERS, "An empty chest has a grey outline.", 1),
		Bit ("Mark new scrolls", gui, GE_MARK_SCROLLS, "A scroll that you can learn has an outline.", 1),
		Box ("Always run", "Always Run", "Characters run and do not walk."),
	]
	lootSection = _Group ("Loot", [
		Box ("Enhanced Loot", "Always Enhanced Loot", "The golden loot circle shows with the mouse on a body or an item. The key %s shows it also without this." % loot),
		_Loot ("Loot circle radius", "Loot Circle Radius", "Size of the loot circle, 5 to 20 feet.", 10, 5, 20, 1, "feet"),
		_Loot ("Circle transparency", "Loot Circle Transparency", "How clearly the ground shows through the circle.", 80, 50, 100, 5, "%"),
		Box ("Animated loot circle", "Animated Loot Circle", "The border of the circle turns slowly.", 1),
		_Loot ("Valuables from", "Loot Valuables Ratio", "Take Valuables takes items with this value for each pound, or more.", 5, 1, 50, 1, "gp/lb"),
		Box ("Loot preview", "Loot Distribution Preview", "Faint pictures show which backpack slots get the items.", 1),
	]) + _Group ("Trading", [
		Box ("Enhanced trading", "Enhanced Trading", "The trade window shows the goods of the merchant and the backpacks of the full party.", 1),
		_Loot ("Trade Highlight Opacity", "Trade Highlight Opacity", "How strong the highlight of an item for purchase or sale shows.", 25, 10, 50, 5, "%"),
	])
	rules = [
		Choice ("Opportunity attacks", "TB Opportunity Attacks", "A free attack of an enemy in reach. Walking: only if you walk away. All: also if you cast, shoot or use a wand or a scroll. For both sides.", 2,
			((0, "Off"), (1, "Walking"), (2, "All"))),
		Choice ("Turn order", "TB Turn Order", "One roll: the order stays for the full fight. Each round: all creatures roll again at the start of a round.", 0,
			((0, "One roll"), (1, "Each round"))),
		Choice ("Quick items", "TB Quick Items", "Items that cost only the quick action. Potions: a scroll or a wand costs the action, as a spell. None: all items cost the action.", 1,
			((0, "None"), (1, "Potions"), (2, "All"))),
		Choice ("A hit stops a spell", "TB Spell Hit", "A creature that is hit while it casts loses the spell. By a roll: more damage and a higher spell level make this more likely.", 0,
			((0, "Always"), (1, "By a roll"))),
		Choice ("Backpack and loot", "TB Free Backpack", "Costs action: in a fight, equipment, loot and gifts to a friend use the action. Free: they cost nothing in your own turn.", 0,
			((0, "Costs action"), (1, "Free"))),
	]
	# the values in the order of the rules
	ruleSet = RuleSet ("Rule set", "Sets the five rules below. Standard: the rules of bgturn. Custom: you changed a rule yourself.", rules,
		(("Standard", (2, 0, 1, 0, 0)), ("Strict AD&D", (1, 1, 0, 0, 0)), ("Relaxed", (1, 0, 2, 1, 1))), "Custom")
	mode = Box ("Turn-based fights", "TB Fights", "Fights use turns. Off: fights run in real time. The key %s also changes this." % KeyActions.TextOf (("TB_MODE", "Enter")), 1)
	fight = _Group ("Rules", [mode, ruleSet] + rules) + _Group ("Enemies", [
		Choice ("Enemy skill", "TB Enemy Skill", "How well enemies fight. They get no extra strength and no extra knowledge. A stupid monster stays stupid.", 1,
			((0, "Simple"), (1, "Normal"), (2, "Ruthless"))),
		Slider ("Movement speed", "TB Enemy Movement Speed", "How fast enemies walk in their turns. They do not walk farther.", 100, 100, 400, 50,
			show = lambda value: "%gx" % (value / 100.0)),
	]) + _Group ("View", [
		Choice ("Camera follows turn", "Camera Follows Turn", "The camera moves to the creature that has the turn. Enemies: only for the turns of enemies.", 1,
			((0, "Off"), (2, "Enemies"), (1, "All"))),
		Choice ("Camera speed", "TB Camera Speed", "How fast the camera moves to the next creature.", 1,
			((0, "Slow"), (1, "Normal"), (2, "Fast"), (3, "At once"))),
		Box ("Show spell areas", "Show Spell Areas", "The area of a spell or a weapon shows while you select the target. Clouds have a border.", 1),
		Box ("Fancy spell areas", "Fancy Spell Area Effect", "Slow waves of colour fill the area of a spell."),
		Box ("Full lightning path", "Show Lightning Bolt full path", "The full way of a lightning bolt shows, with each bounce."),
		Choice ("Threat range", "TB Threat Range", "A red circle shows how far a creature can make opportunity attacks. On hover: only with the mouse on the creature or on its portrait.", 2,
			((2, "On"), (1, "On hover"), (0, "Off")), hidden = noThreat),
		Slider ("Threat range opacity", "TB Threat Range Opacity", "How strong the red colour of the circle and of its border is.", 20, 5, 50, 5,
			show = lambda value: "%d %%" % max (5, value), hidden = noThreat),
	]) + _Group ("Messages", _ModeMessages ("TB", "in a turn-based fight", "an attack, a spell or a retreat") + [
		Choice ("Saving throws", "TB Saving Throw Log", "The saving throws of a turn-based fight in the log. Result: only saved or failed. Numbers: also the roll and the necessary number.", 2,
			((0, "Off"), (1, "Result"), (2, "Numbers"))),
		Box ("Round messages", "TB Round Log", "The log shows the start of each round, who has the first turn, and the environment phase.", 1),
	])
	pause = [
		Box ("Centre on character", "Auto Pause Center", "The view moves to the character that caused the pause.", 1),
	] + [Bit (label, ap, bit, "Pause when %s." % text) for label, bit, text in (
		("Character hit", 4, "a character is hit"), ("Character injured", 8, "a character is badly injured"),
		("Character dies", 16, "a character dies"), ("Character attacked", 2, "a character is attacked"),
		("Weapon unusable", 1, "a weapon cannot be used"), ("Target gone", 32, "the target of a character is destroyed"),
		("End of round", 64, "a round ends"), ("Enemy sighted", 128, "the party sees an enemy"),
		("Spell cast", 512, "a spell is cast"), ("Trap found", 256, "a trap is found"))]
	talk = [
		Slider ("Log text size", "Log Font Size", "Size of the text in the log and in dialogues. Smaller text shows more lines.", 13, 10, 16, 1,
			show = str, available = _Has ("Sharp Fonts Set"), apply = _LogFont),
		Box ("Subtitles", "Subtitles", "Spoken lines of characters also show as text."),
		Bit ("State changes", log, 8, "The log shows conditions, for example asleep or poisoned.", 1),
		Bit ("Selection text", log, 16, "The text of a selected character shows.", 1),
		Bit ("Other messages", log, 32, "Experience points, gold and other messages.", 1),
		Box ("Hit points over heads", "HP Over Head", "The hit points of party members show above them."),
	] + _Group ("Real time with pause", _ModeMessages ("RT", "in real time", "an attack or a spell"))
	graphics = [
		Box ("Full screen", "Full Screen", "The game uses the full screen.", None,
			apply = lambda: GemRB.SetFullScreen (GemRB.GetVar ("Full Screen"))),
		Slider ("Brightness", "Brightness Correction", "Makes the picture lighter or darker.", 0, 0, 40, 4, apply = _Gamma),
		Slider ("Contrast", "Gamma Correction", "Changes the contrast of the picture.", 0, 0, 5, 1, apply = _Gamma),
		Box ("High Resolution GUI", "High Resolution GUI", "Sharp pictures and texts for a large screen. Off: the classic GUI. A change works after a restart of the game.", 1,
			available = _Has ("High Resolution GUI Set")),
		Box ("Enhanced graphics", "Enhanced Graphics", "Painted night scenes with lit windows, lamps and candles.", 1,
			available = _Has ("Enhanced Graphics Set"), apply = lambda: GemRB.SelectAreaGraphics (GemRB.GetVar ("Enhanced Graphics"))),
		Box ("Improved icons", "Improved Icons", "Improved icons for spells, scrolls and items.", 1,
			available = _Has ("Improved Icons Set"), apply = lambda: GemRB.SelectIconSet (GemRB.GetVar ("Improved Icons"))),
		Choice ("AI portraits", "Monster Portraits", "Painted portraits (made with AI) for creatures without a portrait.", 0,
			((0, "Off"), (1, "Natural"), (2, "Vivid")), available = _Has ("Monster Portraits Set"), apply = _Portraits),
		Box ("Transparent shadows", "Translucent Shadows", "Creatures have soft, transparent shadows."),
		Box ("Gore", "Gore", "Creatures can burst into pieces."),
		Box ("Screen shake", "Critical Hit Screen Shake", "The screen shakes on a critical hit.", 1),
	]
	sound = [
		_Volume ("Ambient volume", "Volume Ambients", "Wind, water, birds and other sounds of a place.", _Ambient),
		_Volume ("Effects volume", "Volume SFX", "Weapons, spells, doors."),
		_Volume ("Voice volume", "Volume Voices", "Spoken lines."),
		_Volume ("Music volume", "Volume Music", "Music.", _Music),
		_Volume ("Movie volume", "Volume Movie", "Sound of the movies."),
		Box ("Environmental audio", "Environmental Audio", "Sound effects of the room, for example an echo in a cave.", 1),
		Box ("Battle cries", "Attack Sounds", "Characters shout when they attack.", 1),
		Box ("Footsteps", "Footsteps", "Characters make sounds when they walk.", 1),
		Choice ("Command sounds", "Command Sounds Frequency", "How often a character answers an order.", 2, SOUND_FREQUENCY),
		Choice ("Selection sounds", "Selection Sounds Frequency", "How often a character speaks when you select it.", 2, SOUND_FREQUENCY),
	]

	sections = (("General", general), ("View & Map", view), ("Party & Items", party), ("Loot & Trading", lootSection),
		("Turn Based Combat", fight), ("Real time with pause", pause), ("Dialogue & Messages", talk),
		("Graphics", graphics), ("Sound", sound))
	return [(name, [setting for setting in settings if not setting.available or setting.available ()]) for name, settings in sections]
