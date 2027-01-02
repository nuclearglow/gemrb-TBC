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

T = GemRB.Translate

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

def _LongText ():
	# the help text of the settings window shows the new size. The other windows get it when they open
	text = GemRB.GetView ("SETHELP")
	if text:
		text.SetFont ("LONGTEXT", 0)
		text.SetFont ("LONGTEXT", 1)

def _Fonts ():
	GemRB.SelectFonts ()

def _Has (variable):
	return lambda: bool (GemRB.GetVar (variable))

def _ModeMessages (mode, rolls, combat, actions):
	"""The messages that real time ("RT") and turn-based mode ("TB") set separately. Interface::GetModeSetting reads them.
	rolls, combat, actions: the help texts."""
	return [
		Choice (T (2000), mode + " Attack Roll Log", rolls, 1,
			ATTACK_ROLLS),
		Box (T (2001), mode + " Combat Log", combat, 1),
		Box (T (2002), mode + " Enemy Action Log", actions, 1),
	]

def _Loot (label, variable, help, default, low, high, step, unit):
	"""unit: the number of the text for the value"""
	return Slider (label, variable, help, default, low, high, step, show = lambda value: T (unit, value))

FEET, PERCENT, GOLD_PER_POUND, TIMES = 2227, 2228, 2229, 2230 # a number with its unit
DIFFICULTIES = (T (2003), T (2004), T (2005), T (2006), T (2007))
ATTACK_ROLLS = ((1, T (2008)), (2, "D20"), (0, T (2009)))
SOUND_FREQUENCY = ((3, T (2010)), (2, T (2011)), (1, T (2012)))

def Sections ():
	"""The sections of the window: (name, settings). The help texts have the present keys."""
	zoom = KeyActions.TextOf (("ZOOM_IN", "Page Up"), ("ZOOM_OUT", "Page Down"))
	loot = KeyActions.TextOf (("LOOT", "V"))
	ap = "Auto Pause State"
	log = "Effect Text Level"
	gui = "GUIEnhancements"
	noThreat = lambda: GemRB.GetVar ("TB Opportunity Attacks") == 0

	general = [
		Slider (T (2013), "Difficulty Level", T (2014), 2, 0, 4, 1,
			show = lambda value: DIFFICULTIES[min (4, max (0, value))], locked = lambda: GemRB.GetVar ("Nightmare Mode") == 1),
		Box (T (2015), "Heal Party on Rest", T (2016)),
		Slider (T (2017), "Tooltips", T (2018), 50, 0, 100, 10,
			apply = lambda: GemRB.UpdateTooltipDelay ()),
		Box (T (2019), "Hotkeys On Tooltips", T (2020), 1),
	]
	view = [
		Slider (T (2021), "Mouse Scroll Speed", T (2022), 15, 0, 50, 5,
			apply = lambda: GemRB.SetMouseScrollSpeed (GemRB.GetVar ("Mouse Scroll Speed"))),
		Slider (T (2023), "Keyboard Scroll Speed", T (2024), 64, 0, 64, 4),
		Bit (T (2025), gui, GE_UNFOCUS_STOPS_SCROLLING, T (2026), 1),
		Box (T (2027), "Smooth Zooming", T (2028, *zoom), 1),
		Slider (T (2029), "GUI Feedback Level", T (2030), 5, 1, 6, 1),
		Box (T (2255), "Colored Selection Circles", T (2256), 1),
		Box (T (2257), "Classic Selection Circles", T (2258), 1),
		Box (T (2031), "Infravision", T (2032), 1),
		Box (T (2033), "Always Dither", T (2034)),
		Box (T (2035), "Weather", T (2036), 1),
	]
	party = [
		Bit (T (2037), gui, GE_TRY_IDENTIFY_ON_TRANSFER, T (2038), 1),
		Bit (T (2039), gui, GE_PERSISTENT_IDENTIFICATION, T (2040), 1),
		Bit (T (2041), gui, GE_ALWAYS_OPEN_CONTAINER_ITEMS, T (2042), 1),
		Bit (T (2043), gui, GE_CONTAINERS, T (2044), 1),
		Bit (T (2045), gui, GE_MARK_SCROLLS, T (2046), 1),
		Box (T (2047), "Always Run", T (2048)),
	]
	lootSection = _Group (T (2049), [
		Box (T (2050), "Always Enhanced Loot", T (2051, *loot)),
		_Loot (T (2052), "Loot Circle Radius", T (2053), 10, 5, 20, 1, FEET),
		_Loot (T (2054), "Loot Circle Opacity", T (2055), 20, 0, 50, 5, PERCENT),
		Box (T (2056), "Animated Loot Circle", T (2057), 1),
		_Loot (T (2058), "Loot Valuables Ratio", T (2059), 5, 1, 50, 1, GOLD_PER_POUND),
		Box (T (2060), "Loot Distribution Preview", T (2061), 1),
	]) + _Group (T (2062), [
		Box (T (2063), "Enhanced Trading", T (2064), 1),
		_Loot (T (2065), "Trade Highlight Opacity", T (2066), 25, 10, 50, 5, PERCENT),
	])
	rules = [
		Choice (T (2067), "TB Opportunity Attacks", T (2068), 2,
			((0, T (2009)), (1, T (2069)), (2, T (2070)))),
		Choice (T (2071), "TB Turn Order", T (2072), 0,
			((0, T (2073)), (1, T (2074)))),
		Choice (T (2075), "TB Quick Items", T (2076), 1,
			((0, T (2077)), (1, T (2078)), (2, T (2079)))),
		Choice (T (2080), "TB Spell Hit", T (2081), 0,
			((0, T (2082)), (1, T (2083)))),
		Choice (T (2084), "TB Free Backpack", T (2085), 0,
			((0, T (2086)), (1, T (2087)))),
	]
	# the values in the order of the rules
	ruleSet = RuleSet (T (2088), T (2089), rules,
		((T (2090), (2, 0, 1, 0, 0)), (T (2091), (1, 1, 0, 0, 0)), (T (2092), (1, 0, 2, 1, 1))), T (2093))
	mode = Box (T (2094), "TB Fights", T (2095, *KeyActions.TextOf (("TB_MODE", "Enter"))), 1)
	fight = _Group (T (2096), [mode, ruleSet] + rules) + _Group (T (2097), [
		Choice (T (2098), "TB Enemy Skill", T (2099), 1,
			((0, T (2100)), (1, T (2101)), (2, T (2102)))),
		Slider (T (2103), "TB Enemy Movement Speed", T (2104), 100, 100, 400, 50,
			show = lambda value: T (TIMES, "%g" % (value / 100.0))),
	]) + _Group (T (2105), [
		Choice (T (2106), "Camera Follows Turn", T (2107), 1,
			((0, T (2009)), (2, T (2108)), (1, T (2109)))),
		Choice (T (2110), "TB Camera Speed", T (2111), 1,
			((0, T (2112)), (1, T (2113)), (2, T (2114)), (3, T (2115)))),
		Box (T (2116), "Show Spell Areas", T (2117), 1),
		Box (T (2118), "Fancy Spell Area Effect", T (2119)),
		Box (T (2120), "Show Lightning Bolt full path", T (2121)),
		Choice (T (2122), "TB Threat Range", T (2123), 2,
			((2, T (2124)), (1, T (2125)), (0, T (2009))), hidden = noThreat),
		Slider (T (2126), "TB Threat Range Opacity", T (2127), 20, 5, 50, 5,
			show = lambda value: T (PERCENT, max (5, value)), hidden = noThreat),
	]) + _Group (T (2128), _ModeMessages ("TB", T (2129),
		T (2130),
		T (2131)) + [
		Choice (T (2132), "TB Saving Throw Log", T (2133), 2,
			((0, T (2009)), (1, T (2134)), (2, T (2135)))),
		Box (T (2136), "TB Round Log", T (2137), 1),
	])
	pause = _Group (T (2254), [
		Box (T (2138), "Auto Pause Center", T (2139), 1),
	] + [Bit (label, ap, bit, text) for label, bit, text in (
		(T (2140), 4, T (2141)), (T (2142), 8, T (2143)),
		(T (2144), 16, T (2145)), (T (2146), 2, T (2147)),
		(T (2148), 1, T (2149)), (T (2150), 32, T (2151)),
		(T (2152), 64, T (2153)), (T (2154), 128, T (2155)),
		(T (2156), 512, T (2157)), (T (2158), 256, T (2159)))]) + _Group (T (2128), _ModeMessages ("RT", T (2173),
		T (2174),
		T (2175)))
	talk = [
		Slider (T (2160), "Log Font Size", T (2161), 13, 10, 16, 1,
			show = str, available = _Has ("Sharp Fonts Set"), apply = _LogFont),
		Box (T (2162), "Subtitles", T (2163)),
		Bit (T (2164), log, 8, T (2165), 1),
		Bit (T (2166), log, 16, T (2167), 1),
		Bit (T (2168), log, 32, T (2169), 1),
		Box (T (2170), "HP Over Head", T (2171)),
	]
	graphics = [
		Box (T (2176), "Full Screen", T (2177), None,
			apply = lambda: GemRB.SetFullScreen (GemRB.GetVar ("Full Screen"))),
		Slider (T (2178), "Brightness Correction", T (2179), 0, 0, 40, 4, apply = _Gamma),
		Slider (T (2180), "Gamma Correction", T (2181), 0, 0, 5, 1, apply = _Gamma),
		Choice (T (2249), "Title Font", T (2250), 0,
			((0, "BGTurn Ironbrand"), (1, "Cinzel"), (2, T (2253))), available = _Has ("Sharp Fonts Set"), apply = _Fonts),
		Choice (T (2251), "Text Font", T (2252), 0,
			((0, "BGTurn Vellum"), (1, "Alegreya"), (2, T (2253))), available = _Has ("Sharp Fonts Set"), apply = _Fonts),
		Box (T (2182), "High Resolution GUI", T (2183), 1,
			available = _Has ("High Resolution GUI Set")),
		Slider (T (2247), "Long Text Size", T (2248), 13, 10, 16, 1,
			show = str, available = _Has ("Sharp Fonts Set"), apply = _LongText),
		Box (T (2184), "Enhanced Graphics", T (2185), 1,
			available = _Has ("Enhanced Graphics Set"), apply = lambda: GemRB.SelectAreaGraphics (GemRB.GetVar ("Enhanced Graphics"))),
		Box (T (2186), "Improved Icons", T (2187), 1,
			available = _Has ("Improved Icons Set"), apply = lambda: GemRB.SelectIconSet (GemRB.GetVar ("Improved Icons"))),
		Choice (T (2188), "Monster Portraits", T (2189), 0,
			((0, T (2009)), (1, T (2190)), (2, T (2191))), available = _Has ("Monster Portraits Set"), apply = _Portraits),
		Slider (T (2192), "Shadow Opacity", T (2193), 100, 0, 100, 10,
			show = lambda value: T (PERCENT, value)),
		Box (T (2194), "Gore", T (2195)),
		Box (T (2196), "Critical Hit Screen Shake", T (2197), 1),
	]
	sound = [
		_Volume (T (2198), "Volume Ambients", T (2199), _Ambient),
		_Volume (T (2200), "Volume SFX", T (2201)),
		_Volume (T (2202), "Volume Voices", T (2203)),
		_Volume (T (2204), "Volume Music", T (2205), _Music),
		_Volume (T (2206), "Volume Movie", T (2207)),
		Box (T (2208), "Environmental Audio", T (2209), 1),
		Box (T (2210), "Attack Sounds", T (2211), 1),
		Box (T (2212), "Footsteps", T (2213), 1),
		Choice (T (2214), "Command Sounds Frequency", T (2215), 2, SOUND_FREQUENCY),
		Choice (T (2216), "Selection Sounds Frequency", T (2217), 2, SOUND_FREQUENCY),
	]

	sections = ((T (2218), general), (T (2219), view), (T (2220), party), (T (2221), lootSection),
		(T (2222), fight), (T (2223), pause), (T (2224), talk),
		(T (2225), graphics), (T (2226), sound))
	return [(name, [setting for setting in settings if not setting.available or setting.available ()]) for name, settings in sections]
