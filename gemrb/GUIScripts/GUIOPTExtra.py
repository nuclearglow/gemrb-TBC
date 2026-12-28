# GemRB - Infinity Engine Emulator
# Copyright (C) 2025 The GemRB Project
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
#

# GUIOPTExtra.py - script to control some GemRB options at runtime
# it reuses the GUIOPT autopause window

import GemRB
import GameCheck
import GUIOPTControls
import KeyActions
from GUIDefines import *

def OpenGemRBOptionsWindow ():
	# if we ever need more than one subwindow open a selector window here instead
	OpenGUIEnhancementsWindow ()
	return

def AddGemRBOptionsButton (window, frame, xOff, yOff, sprite, cycle = 0):
	extraOpts = window.CreateButton (50, frame["x"] + xOff, frame["y"] + yOff, frame["w"], frame["h"])

	if GameCheck.IsBG2EE ():
		if sprite == "GUIOSTCL": # can't do this in the caller
			extraOpts = window.ReparentSubview (extraOpts, window.GetControl (12))
		extraOpts.SetFlags (IE_GUI_BUTTON_CAPS, OP_OR)
		extraOpts.SetText ("GemRB   options")
	else:
		if GameCheck.IsBG2 ():
			extraOpts.SetFlags (IE_GUI_BUTTON_CAPS, OP_OR)
		extraOpts.SetText ("GemRB options")

	if GameCheck.IsIWD1 () or GameCheck.IsIWD2 ():
		extraOpts.SetSprites (sprite, cycle, 1, 2, 0, 3)
	else: # PST, bg2ee, bg2
		extraOpts.SetSprites (sprite, cycle, 0, 1, 2, 3)

	extraOpts.OnPress (OpenGemRBOptionsWindow)
	return

def CloseConfigWindow ():
	GemRB.GetView ("SUB_WIN", 1).Close()
	GemRB.SaveConfig ()

SLOT12 = 40
def AddSlot12 (Window, controlIDs):
	"""The row of the slot 11 gets two columns, as the row below it. The slot 12 is the right column."""

	left = [controlIDs["11"], controlIDs["11t"], 34 + 0x10000000]
	below = [controlIDs["1"], controlIDs["1t"], 5 + 0x10000000]
	right = [controlIDs["2"], controlIDs["2t"], 6 + 0x10000000]
	new = [SLOT12, SLOT12 + 1, SLOT12 + 0x10000000]
	for i in range(3):
		control = Window.GetControl (left[i])
		frame = control.GetFrame ()
		frame["x"] = Window.GetControl (below[i]).GetFrame ()["x"]
		control.SetPos (frame["x"], frame["y"])
		x = Window.GetControl (right[i]).GetFrame ()["x"]
		if i == 2:
			# the text of the slot 11 is in the center: make it the same as the others
			Window.DeleteControl (left[i])
			Window.CreateLabel (left[i], frame["x"], frame["y"], frame["w"], frame["h"], "STONESML", "", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE)
			Window.CreateLabel (new[i], x, frame["y"], frame["w"], frame["h"], "STONESML", "", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE)
		else:
			Window.CreateButton (new[i], x, frame["y"], frame["w"], frame["h"])
	Window.GetControl (SLOT12).SetSprites ("ROUNDBUT", 0, 0, 1, 2, 0)
	controlIDs["12"] = SLOT12
	controlIDs["12t"] = SLOT12 + 1

SLOT13 = 42
def AddRow13 (Window, controlIDs):
	"""The window has six rows of two slots. Make the rows closer and add a row for the slot 13."""

	# the ids of the two buttons and of the label of each slot, one row of the window in each line
	rows = [
		[("11", 34), ("12", SLOT12)],
		[("1", 5), ("2", 6)],
		[("3", 7), ("4", 8)],
		[("5", 9), ("6", 11)],
		[("7", 22), ("8", 27)],
		[("9", 28), ("10", 31)],
	]
	def ids (slot, label):
		return [controlIDs[slot], controlIDs[slot + "t"], label + 0x10000000]

	pitch = 32
	top = min (Window.GetControl (cid).GetFrame ()["y"] for cid in ids (*rows[0][0]))
	template = [Window.GetControl (cid).GetFrame () for cid in ids (*rows[-1][0])]
	for row, slots in enumerate (rows):
		for slot, label in slots:
			for cid in ids (slot, label):
				control = Window.GetControl (cid)
				frame = control.GetFrame ()
				# the round box is smaller than the row: keep it in the center
				height = min (frame["h"], pitch)
				control.SetPos (frame["x"], top + row * pitch + (pitch - height) // 2)
				control.SetSize (frame["w"], height)

	new = [SLOT13, SLOT13 + 1, SLOT13 + 0x10000000]
	for i, frame in enumerate (template):
		height = min (frame["h"], pitch)
		y = top + len (rows) * pitch + (pitch - height) // 2
		if i == 2:
			Window.CreateLabel (new[i], frame["x"], y, frame["w"], height, "STONESML", "", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE)
		else:
			Window.CreateButton (new[i], frame["x"], y, frame["w"], height)
	Window.GetControl (SLOT13).SetSprites ("ROUNDBUT", 0, 0, 1, 2, 0)
	controlIDs["13"] = SLOT13
	controlIDs["13t"] = SLOT13 + 1

def OpenGUIEnhancementsWindow ():
	title = [
		"",
		"New color for empty containers",
		"Autoidentify on item transfer",
		"Open bag contents directly",
		"Stop scrolling on focus loss",
		"Outline learnable scrolls",
		"Remember already identified items",
		"",
		"",
		"",
		"",
		""
	]

	desc = [
		"Here you can toggle various little improvements over the originals.",
		"Chests, stashes and other containers will be drawn in grey when highlighted instead of the default color. This makes it easy to distinguish those you have already fully looted.",
		"When moving items between pcs or containers, plus when opening an item description, try autoidentifying the item first to save a few clicks. It's still based on lore.",
		"Skip displaying the bag/quiver/ammo belt description window and open their item list immediately instead.",
		"When the mouse leaves the GemRB window, stop any area scrolling that was triggered near the border.",
		"Lightly outline inventory slots with spell scrolls that can still be learned from.",
		"Within the same session, remember any items that were identified. This means that if another of its kind is found, it will be autoidentified. And if you already have several copies, only identifying one is needed.",
		"",
		"",
		"",
		"",
		""
	]

	controlIDs = { 'win' : 10, 'help' : 15, 'done' : 11, 'cancel' : 14,
							 '1' : 1, '2' : 2, '3' : 3, '4' : 4,  '5' : 5, '6' : 13, '7' : 25, '8' : 26,
							 '1t' : 17, '2t' : 18, '3t' : 19, '4t' : 20,  '5t' : 21, '6t' : 22, '7t' : 24, '8t' : 27,
							 '9' : 31, '9t' : 33, '10' : 34, '10t' : 30, '11' : 37, '11t' : 36
							 }
	if GameCheck.IsPST ():
		controlIDs = { 'win' : 9, 'help' : 1, 'done' : 16, 'cancel' : 17,
								'1' : 2, '2' : 3, '3' : 4, '4' : 5,  '5' : 6, '6' : 7, '7' : 8, '8' : None,
								'1t' : 9, '2t' : 10, '3t' : 11, '4t' : 12,  '5t' : 13, '6t' : 14, '7t' : 15, '8t' : None
								}

	Window = GemRB.LoadWindow (controlIDs["win"], "GUIOPT")
	Window.AddAlias("SUB_WIN", 1)
	Window.SetFlags (WF_BORDERLESS, OP_OR)

	Title = Window.GetControl (-1 + 0x10000000)
	titleText = "GemRB GUI enhancements"
	if GameCheck.IsPST () or GameCheck.IsBG1():
		titleText = titleText.upper()
	Title.SetText (titleText)

	# NOTE: since the second param is not a strref, reverting to default won't work
	GUIOPTControls.OptHelpText (controlIDs["help"], desc[0])

	GUIOPTControls.OptDone (CloseConfigWindow, controlIDs["done"])
	GUIOPTControls.OptCancel (Window.Close, controlIDs["cancel"])

	GUIOPTControls.OptCheckbox (desc[1], controlIDs["1"], controlIDs["1t"], title[1], 'GUIEnhancements', None, GE_CONTAINERS)
	GUIOPTControls.OptCheckbox (desc[2], controlIDs["2"], controlIDs["2t"], title[2], 'GUIEnhancements', None, GE_TRY_IDENTIFY_ON_TRANSFER)
	GUIOPTControls.OptCheckbox (desc[3], controlIDs["3"], controlIDs["3t"], title[3], 'GUIEnhancements', None, GE_ALWAYS_OPEN_CONTAINER_ITEMS)
	GUIOPTControls.OptCheckbox (desc[4], controlIDs["4"], controlIDs["4t"], title[4], 'GUIEnhancements', None, GE_UNFOCUS_STOPS_SCROLLING)
	GUIOPTControls.OptCheckbox (desc[5], controlIDs["5"], controlIDs["5t"], title[5], 'GUIEnhancements', None, GE_MARK_SCROLLS)
	GUIOPTControls.OptCheckbox (desc[6], controlIDs["6"], controlIDs["6t"], title[6], 'GUIEnhancements', None, GE_PERSISTENT_IDENTIFICATION)
	# bgturn: the entries of bgturn go to the slots from 7. The icons, the graphics and the portraits show only if
	# the game has their folder. The slots 9 and 10 are the fifth row of the window (BG2, BGT).
	# The slot 11 is above the first row. The slot 12 is new: it goes to the right of the slot 11.
	optional = []
	if GemRB.GetVar ("Improved Icons Set"):
		iconText = "Show the improved icons for spells, scrolls and items. Clear the box to show the original icons. The change shows at once."
		def SelectIconSet ():
			GemRB.GetView ("OPTHELP").SetText (iconText)
			GemRB.SelectIconSet (GemRB.GetVar ("Improved Icons"))
		optional.append (("Improved icons", iconText, 'Improved Icons', SelectIconSet))
	if GemRB.GetVar ("Enhanced Graphics Set"):
		graphicsText = "Show the enhanced area pictures: painted night scenes with lit windows, lamps and candles. Clear the box to show the original area pictures. The change shows at once."
		def SelectAreaGraphics ():
			GemRB.GetView ("OPTHELP").SetText (graphicsText)
			GemRB.SelectAreaGraphics (GemRB.GetVar ("Enhanced Graphics"))
		optional.append (("Enhanced graphics", graphicsText, 'Enhanced Graphics', SelectAreaGraphics))
	# the box of the portraits has three states: it has its own handler and no variable of a checkbox
	portraitSlot = None
	portraitNames = ("Off", "Natural", "Vivid")
	portraitTexts = (
		"Painted portraits (made with AI) are off: monsters show their animation. Click for the look Natural.",
		"Natural: painted portraits (made with AI) for creatures without a portrait, with soft light. Click for the look Vivid.",
		"Vivid: painted portraits (made with AI) with stronger colors and a darker background. Click to turn the portraits off.")
	def PortraitChoice ():
		value = GemRB.GetVar ("Monster Portraits") or 0
		return value if value < len (portraitNames) else 1
	def ShowPortraitChoice ():
		choice = PortraitChoice ()
		name = "AI Portraits: " + portraitNames[choice]
		button = Window.GetControl (controlIDs[portraitSlot])
		button.SetState (IE_GUI_BUTTON_SELECTED if choice else IE_GUI_BUTTON_UNPRESSED)
		label = Window.GetControl (labels[portraitSlot] + 0x10000000)
		if label:
			label.SetText (name)
		GUIOPTControls.OptBuddyLabel (controlIDs[portraitSlot + "t"], name, portraitTexts[choice], desc[0])
	def CyclePortraits ():
		GemRB.SetVar ("Monster Portraits", (PortraitChoice () + 1) % len (portraitNames))
		ShowPortraitChoice ()
		GemRB.GetView ("OPTHELP").SetText (portraitTexts[PortraitChoice ()])
		GemRB.RefreshLanePictures ()
	if GemRB.GetVar ("Monster Portraits Set"):
		optional.append (("AI Portraits: " + portraitNames[PortraitChoice ()], portraitTexts[PortraitChoice ()], None, CyclePortraits))
	if GameCheck.IsPST ():
		optional = []
	fancyText = "Fill the area of a spell with slow waves of color while you select the target. Clear the box to show a soft fill with a bright border. The change shows at once."
	free = [slot for slot in ("7", "8", "9", "10", "11") if controlIDs.get (slot) and Window.GetControl (controlIDs[slot])]
	if "11" in free:
		free += ["12", "13"]
	# these entries always show, also in a window with few slots
	optional.insert (max (len (free) - 2, 0), ("Fancy Spell Area Effect", fancyText, 'Fancy Spell Area Effect', None))
	if len (free) > 1:
		zoomText = "Zoom the area with the mouse wheel, or with the keys %s and %s. The key %s and a click with the mouse wheel show 100%%. Clear the box to show always 100%%. The change shows at once." % KeyActions.TextOf (("ZOOM_IN", "Page Up"), ("ZOOM_OUT", "Page Down"), ("ZOOM_RESET", "Home"))
		optional.insert (len (free) - 1, ("Smooth Zooming", zoomText, 'Smooth Zooming', None))
	# in BG1 the bolt has no line and does not bounce
	if not GameCheck.IsBG1 ():
		boltText = "Show the full way of a lightning bolt while you select the target, with each bounce from a wall. Clear the box to show the bolt only to the first wall. The bolt always bounces. The change shows at once."
		optional.append (("Show Lightning Bolt full path", boltText, 'Show Lightning Bolt full path', None))
	# the last entry: a window with few slots does not show it
	cameraText = "In a turn-based fight, the camera glides to the creature whose turn it is. Clear the box to keep the camera where you put it. The change shows at once."
	if not GameCheck.IsPST ():
		optional.append (("Camera Follows Turn", cameraText, 'Camera Follows Turn', None))
	slots = tuple (free[:len(optional)])
	if "12" in slots:
		AddSlot12 (Window, controlIDs)
		title += [""] * (14 - len (title))
		desc += [""] * (14 - len (desc))
	if "13" in slots:
		AddRow13 (Window, controlIDs)
	for slot, (name, text, variable, handler) in zip(slots, optional):
		title[int(slot)] = name
		desc[int(slot)] = text
		GUIOPTControls.OptCheckbox (text, controlIDs[slot], controlIDs[slot + "t"], name, variable, handler)
		if handler is CyclePortraits:
			portraitSlot = slot

	# only pst lacks the silly labels and sets the button text directly (otherwise there would be alignment issues)
	if not GameCheck.IsPST ():
		for cid in enumerate([5, 6, 7, 8, 9, 11, 22, 27, 28, 31, 34]):
			label = Window.GetControl (cid[1] + 0x10000000)
			if label and cid[0] < 11:
				label.SetText (title[cid[0] + 1])
	if "12" in slots:
		Window.GetControl (SLOT12 + 0x10000000).SetText (title[12])
	if "13" in slots:
		Window.GetControl (SLOT13 + 0x10000000).SetText (title[13])
	# remove all the other entries
	# shift the ranges when new buttons will be needed
	labels = { "7" : 22, "8" : 27, "9" : 28, "10" : 31, "11" : 34, "12" : SLOT12, "13" : SLOT13 }
	if portraitSlot:
		ShowPortraitChoice ()
	keep = [controlIDs[s] for s in slots] + [controlIDs[s + "t"] for s in slots] + [labels[s] + 0x10000000 for s in slots]
	unused = [22 + 0x10000000] + list(range(24, 40)) + [cid + 0x10000000 for cid in range(24, 40)]
	for cid in unused:
		if cid not in keep and Window.GetControl (cid):
			Window.DeleteControl (cid)

	if GameCheck.IsBG2 () or GameCheck.IsBG1 ():
		AddLootButton (Window, controlIDs["help"])

	Window.ShowModal (MODAL_SHADOW_GRAY)
	return

LOOT_BUTTON = 50
def AddLootButton (Window, helpID):
	"""The button Loot below the rows opens a page. The help text gets smaller."""

	if GameCheck.IsBG1 ():
		place = (48, 258, 253, 22)
		text = (283, 54)
		bam, cycle, frames = "GUIMCC", 0, (2, 3, 0, 1)
	else:
		Window.SetBackground ("GOPSNDB")
		place = (122, 322, 243, 22)
		text = (353, 59)
		bam, cycle, frames = "GUIGENC3", 0, (0, 1, 0, 2)
	# the help text and its scroll bar
	for control in (helpID, helpID + 1):
		view = Window.GetControl (control)
		if view:
			frame = view.GetFrame ()
			view.SetFrame ({ 'x' : frame["x"], 'y' : text[0], 'w' : frame["w"], 'h' : text[1] })
	button = Window.CreateButton (LOOT_BUTTON, *place)
	button.SetSprites (bam, cycle, *frames)
	button.SetFont ("STONESML")
	button.SetText ("LOOT")
	button.OnPress (OpenLootOptionsWindow)

PREVIEW_BOX = 51
ANIMATED_BOX = 52
def OpenLootOptionsWindow ():
	"""The page of the loot circle and the loot window. It uses the sliders and the check box of the sound page."""

	GemRB.GetView ("SUB_WIN", 1).Close ()
	names = ("Always Enhanced Loot", "Loot Circle Radius", "Loot Circle Transparency", "Animated Loot Circle", "Loot Valuables Ratio", "Loot Distribution Preview")
	old = [GemRB.GetVar (name) for name in names]
	alwaysText = "Always use Enhanced Loot: the golden circle shows when the mouse is on a body or on an item on the ground, and there is more loot in the circle. A click opens the window for all loot in the circle. The loot key shows the circle also without this option. Not in a turn-based fight.\nDefault Value: off."
	radiusText = "Loot Circle Radius: the size of the golden circle, from 5 to 20 feet. The game loots all bodies and items in this circle.\nDefault Value: 10 feet."
	clearText = "Loot Circle Transparency: how clearly the ground shows through the golden circle, from 50 to 100 percent. A small value makes the circle more solid. With 100 percent, the game shows only the border of the circle.\nDefault Value: 80 percent."
	ratioText = "Take Valuables from: the button Take Valuables takes an item with this value or more in gold for each pound, from 1 to 50. It always takes gold, ammunition (arrows, bolts and bullets), quest items and items that are not identified.\nDefault Value: 5 gold per lb."
	previewText = "Loot Distribution Preview: with the mouse on Take All or Take Valuables, faint pictures show which backpack slots get the items. The golden slots, the warning, the new gold and the new weights always show.\nDefault Value: on."
	animatedText = "Animated Loot Circle: the border of the golden circle is a dashed line that turns slowly, also while the game is paused. Clear the box to show a thin full line.\nDefault Value: on."

	Window = GemRB.LoadWindow (7, "GUIOPT")
	Window.AddAlias ("SUB_WIN", 1)
	Window.SetFlags (WF_BORDERLESS, OP_OR)
	Window.SetBackground ("GOPSNDSB")
	Window.GetControl (0x0fffffff).SetText ("LOOT" if GameCheck.IsBG1 () else "Loot")
	# control, name button, name label
	used = ((26, 28, 26), (1, 16, 10), (2, 17, 11), (ANIMATED_BOX, 20, 22), (3, 18, 12), (PREVIEW_BOX, 19, 13))
	for control in (4, 22, 13):
		Window.DeleteControl (control)
	# the window has only one check box
	for new in (PREVIEW_BOX, ANIMATED_BOX):
		box = Window.CreateButton (new, 0, 0, 21, 21)
		if not GameCheck.IsBG1 ():
			box.SetSprites ("ROUNDBUT", 0, 0, 1, 2, 3)

	if GameCheck.IsBG1 ():
		left, width, right, top, step = 6, 191, 200, 30, 37
	else:
		left, width, right, top, step = 36, 208, 250, 100, 34
		text = Window.GetControl (14)
		frame = text.GetFrame ()
		text.SetFrame ({ 'x' : frame["x"], 'y' : 328, 'w' : frame["w"], 'h' : 84 })
		bar = Window.GetControl (15)
		if bar:
			frame = bar.GetFrame ()
			bar.SetFrame ({ 'x' : frame["x"], 'y' : 328, 'w' : frame["w"], 'h' : 84 })
	for i, (control, button, label) in enumerate (used):
		y = top + i * step
		box = i in (0, 3, 5)
		Window.GetControl (control).SetPos (right + (2 if box else 0), y + (4 if box or not GameCheck.IsBG1 () else 0))
		for name in (button, label + 0x10000000):
			Window.GetControl (name).SetFrame ({ 'x' : left, 'y' : y, 'w' : width, 'h' : 30 })

	help = GUIOPTControls.OptHelpText (14, "Hold the loot key %s: a golden circle shows the loot around the mouse. A click opens the window for all of it." % KeyActions.TextOf (("LOOT", "V")))

	def Close (cancel):
		if cancel:
			for name, value in zip (names, old):
				GemRB.SetVar (name, value)
		else:
			GemRB.SaveConfig ()
		Window.Close ()
		OpenGUIEnhancementsWindow ()

	GUIOPTControls.OptDone (lambda: Close (False), 24)
	GUIOPTControls.OptCancel (lambda: Close (True), 25)
	GUIOPTControls.OptCheckbox (alwaysText, 26, 28, None, names[0])
	Window.GetControl (26 + 0x10000000).SetText ("Always use Enhanced Loot")
	GUIOPTControls.OptCheckbox (animatedText, ANIMATED_BOX, 20, None, names[3])
	Window.GetControl (22 + 0x10000000).SetText ("Animated Loot Circle")
	GUIOPTControls.OptCheckbox (previewText, PREVIEW_BOX, 19, None, names[5])
	Window.GetControl (13 + 0x10000000).SetText ("Loot Distribution Preview")

	def AddSlider (row, low, high, distance, title, unit, text, size = 1, default = None):
		control, button, label = used[row]
		name = names[row]
		position = "Loot Slider %d" % row # a name with more than 32 letters does not work
		slider = Window.GetControl (control)
		slider.SetSteps ((high - low) // size + 1, distance)
		caption = Window.GetControl (label + 0x10000000)
		value = None
		if not GameCheck.IsBG1 ():
			value = Window.CreateLabel (60 + row, 390, top + row * step, 100, 30, "NORMAL", "", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE)
			value.SetColor ({ 'r' : 255, 'g' : 204, 'b' : 104 })
		def Show ():
			number = "%d %s" % (GemRB.GetVar (name), unit)
			if value:
				caption.SetText (title)
				value.SetText (number)
			else:
				caption.SetText (title + ":\n" + number)
		def Change ():
			# a slider starts at 0
			GemRB.SetVar (name, low + size * GemRB.GetVar (position))
			Show ()
			help.SetText (text)
		number = GemRB.GetVar (name) or default or low
		if default and number not in range (low, high + 1, size):
			number = default # a value of an old slider
		GemRB.SetVar (name, min (high, max (low, number)))
		GemRB.SetVar (position, (GemRB.GetVar (name) - low) // size)
		slider.SetVarAssoc (position, 1)
		slider.OnChange (Change)
		GUIOPTControls.OptBuddyLabel (button, None, text, help.Value)
		Show ()

	AddSlider (1, 5, 20, 7, "Loot Circle Radius", "feet", radiusText)
	# the long name has no space in BG1
	AddSlider (2, 50, 100, 10, "Circle Transparency" if GameCheck.IsBG1 () else "Loot Circle Transparency", "percent", clearText, 5, 80)
	AddSlider (4, 1, 50, 2, "Take Valuables from", "gold per lb", ratioText)

	Window.ShowModal (MODAL_SHADOW_GRAY)
