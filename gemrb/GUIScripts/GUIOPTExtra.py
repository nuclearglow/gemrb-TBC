# SPDX-FileCopyrightText: 2025 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# GUIOPTExtra.py - script to control some GemRB options at runtime
# it reuses the GUIOPT autopause window

import configparser

import GemRB
import GameCheck
import GUIOPTControls
import KeyActions
from GUIDefines import *

ScreenW = GemRB.GetSystemVariable (SV_WIDTH)
ScreenH = GemRB.GetSystemVariable (SV_HEIGHT)

# mapped controls of the GUIOPT window we reuse
controlIDs = { 'win' : 10, 'help' : 15, 'done' : 11, 'cancel' : 14,
							'1' : 1, '2' : 2, '3' : 3, '4' : 4,  '5' : 5, '6' : 13, '7' : 25, '8' : 26,
							'1t' : 17, '2t' : 18, '3t' : 19, '4t' : 20,  '5t' : 21, '6t' : 22, '7t' : 24, '8t' : 27
							}
labelsToRemove = [5, 6, 7, 8, 9, 11, 22, 28, 31]
if GameCheck.IsPST ():
	controlIDs = { 'win' : 9, 'help' : 1, 'done' : 16, 'cancel' : 17,
							'1' : 2, '2' : 3, '3' : 4, '4' : 5,  '5' : 6, '6' : 7, '7' : 8, '8' : 18, '9' : 20,
							'1t' : 9, '2t' : 10, '3t' : 11, '4t' : 12,  '5t' : 13, '6t' : 14, '7t' : 15, '8t' : 19, '9t' : 21
							}
	labelsToRemove = []
elif GameCheck.IsIWD1 () or GameCheck.IsIWD2 ():
	controlIDs["8"] = 30
	controlIDs["8t"] = 31
	controlIDs["9"] = 36
	controlIDs["9t"] = 37
	controlIDs["10"] = 26
	controlIDs["10t"] = 28
	controlIDs["11"] = 33
	controlIDs["11t"] = 34
	labelsToRemove += [34, 26]
else:
	labelsToRemove += [27]

def OpenGemRBOptionsWindow ():
	# TODO: add hotkey config here for games that don't have windows for it (pst, iwd2, bg2 have GUIKEYS; bg1, iwd1 nothing; ees something else)
	#       or simplify and link those buttons to the same constructed window as well
	# if we ever need more than 3 buttons, switch to GUICONN 1 with 4/7/8 buttons (iwd2/bg1+iwd1/bg2) or add them manually (pst)
	Window = GemRB.LoadWindow (4 if GameCheck.IsPST () else 5, "GUIOPT")
	Button1 = Window.GetControl (0)
	Button1.OnPress (OpenGUIEnhancementsWindow)
	Button1.SetText ("Enhancements")
	Button1.MakeDefault ()

	Button2 = Window.GetControl (1)
	Button2.OnPress (OpenINIConfigWindow)
	Button2.SetText ("Hidden options")

	Back = Window.GetControl (2)
	Back.OnPress (Window.Close)
	Back.SetText ("Back")

	TextArea = Window.GetControl (3)
	TextArea.SetText ("Extra configuration windows and GemRB-only option setting.")

	Window.ShowModal (MODAL_SHADOW_GRAY)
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

def PrepareBlankWindow (title, introText, usedControls, usedPSTcontrols):
	Window = GemRB.LoadWindow (controlIDs["win"], "GUIOPT")
	Window.SetBackground ({'r' : 0, 'g' : 0, 'b' : 0, 'a' : 180})
	Window.SetFrame ({ 'x': 0, 'y': 0, 'h': ScreenH, 'w': ScreenW })
	Window.SetFlags (WF_BORDERLESS, OP_OR)
	Window.AddAlias ("SUB_WIN", 1)

	Title = Window.GetControl (-1 + 0x10000000)
	Title.SetFrame ({ 'x': 0, 'y': 10, 'h': 20, 'w': ScreenW })
	Title.SetText (title)
	GUIOPTControls.OptHelpText (controlIDs["help"], introText)
	GUIOPTControls.OptDone (CloseConfigWindow, controlIDs["done"])
	GUIOPTControls.OptCancel (Window.Close, controlIDs["cancel"])

	# delete all the unused controls
	for cid in range(1, 40):
		used = GameCheck.IsPST () and cid in usedPSTcontrols
		used = used or (not GameCheck.IsPST () and cid in usedControls)
		if used:
			if Window.GetControl (cid + 0x10000000):
				Window.DeleteControl (cid + 0x10000000)
			continue
		if Window.GetControl (cid + 0x10000000):
			Window.DeleteControl (cid + 0x10000000)
		if Window.GetControl (cid):
			Window.DeleteControl (cid)

	return Window

def PrepareINIKeyList ():
	iniMeta = GemRB.LoadTable ("inimeta", False, True)
	coolKeys = []
	for ri in range(iniMeta.GetRowCount ()):
		key = iniMeta.GetRowName (ri)
		controlType = iniMeta.GetValue (key, "CONTROL")
		cleanKey = key.replace("_", " ")
		coolKeys.append([cleanKey, controlType, -1, ""])

	# load ini
	config = configparser.ConfigParser (inline_comment_prefixes=(';'))
	config.optionxform = str # disable lowercasing
	GemRB.SaveConfig () # to ensure the files already exist
	GamePath = GemRB.GetSystemVariable (SV_GAMEPATH)
	iniFile = GemRB.GetSystemVariable (SV_INICONF)
	config.read (GamePath + "/gem-" + iniFile)

	defaultControlType = "" # deliberately invalid value

	# construct a manually ordered list by combining our table and what's in the ini
	# cycle through, save values of interesting keys, add all other keys
	coolKeysKeys = [k[0] for k in coolKeys]
	ignoredSections = ["Movies", "Multiplayer"]
	for section in config.sections():
		if section in ignoredSections:
			continue

		for key in config[section]:
			if key in coolKeysKeys:
				coolKeys[coolKeysKeys.index(key)][2] = config[section][key]
			else:
				coolKeys.append([key, defaultControlType, config[section][key], ""])

	# add descriptions to interesting keys
	descs = {
		"Maximum Frame Rate" : "Important: this is not drawing FPS! This setting determines how quickly the game ticks its own clock. The default of 30 means 15 ticks per second. This influences effect application, script action execution, walking and in general speeds up or slows down the gameplay.",
		"Zoom Lock" : "Set to 0 to enable zooming in and out with the mouse wheel. Middle button click resets the zoom level.",
		"Cheats" : "Toggle the availability of the debug console accessible with ctrl-space and cheat keys.",
		"Suppress Extra Difficulty Damage" : "Scale up enemy damage at higher difficulty levels?",
		"Maximum HP" : "Roll HP on level up or use the maximum the dice allow?",
		"Heal Party on Rest" : "When resting outside, do you want to rest until fully healed? Healing spells will be cast every 8 hours, but this can still make you sleep for hundreds of days. You can fail quests that rely on timers.",
		"Infravision" : "Color actors detected by infravision differently?",
		"3E Thief Sneak Attack" : "Use sneak attack damage calculations instead of the backstab multiplier?",
		"Display Movie Subtitles" : "Display subtitles in movies? Same as Display Subtitles.",
		"Display Subtitles" : "Same as Display Movie Subtitles.",
		"Duplicate Floating Text" : "Duplicate any floating text to the message window?",
		"Subtitles" : "Print character quotes (from their voice set) to the message window? Otherwise only the audio will play. Can also be used to override the two movie subtitle settings if they are disabled.",
		"Bored Timeout" : "How often do pcs get bored and comment on it or area specifics.",
		"Hotkeys On Tooltips" : "Should button tooltips show their associated hotkey?",
		"HP Over Head" : "Always display PC hitpoints over their heads, not just when pressing TAB?",
		"EnableRollFeedback" : "IWD2: the optional detailed feedback on combat and action rolls.",
		"Strref On" : "Debug option to prefix every string with its string reference from dialog.tlk.",
		"DefaultCharGenPointsPool" : "IWD2: the starting points to distribute when creating characters.",
		}

	coolKeysKeys = [k[0] for k in coolKeys]
	for desc in descs:
		if not desc in coolKeysKeys:
			continue
		coolKeys[coolKeysKeys.index(desc)][3] = descs[desc]
	return coolKeys

def GuessControlType (keyData):
	key, controlType, value, _ = keyData
	if controlType != "":
		return controlType

	# special cases, since the value could get set to 0
	special = [ "Bored Timeout", "GUIEnhancements", "Mouse Scroll Speed", "Keyboard Scroll Speed",
						"Command Sound Frequency", "Selection Sound Frequency", "Auto Pause State", "Gamma Correction" ]
	if key in special or "Volume" in key or "Level" in key:
		return "textedit"
	if value == "0" or value == "1":
		return "checkbox"
	return "textedit"

# create a line of controls for a given ini key
# a button to host the label and a control to adjust the value
def AddKeyControls (window, keyData, position, offset, introText):
	# return
	key, controlType, value, desc = keyData
	controlType = GuessControlType (keyData)
	firstID = offset["c"] * 1000 + offset["r"]
	secondID = offset["c"] * 10000 + offset["r"]

	# create button to display key name and help on click
	desc = introText if desc == "" else desc
	labelW = 200 if offset["c"] == 2 else 250
	labelBtn = window.CreateButton (firstID, position["x"], position["y"], labelW, 20)
	GUIOPTControls.OptBuddyLabel (firstID, None, desc, introText)
	labelBtn.SetFlags (IE_GUI_BUTTON_ALIGN_RIGHT, OP_OR)
	labelBtn.SetText (key)
	btnFrame = labelBtn.GetFrame ()

	if controlType == "none":
		# just a spacer, a label is enough
		if key == "Spacer":
			labelBtn.SetText (None)
		labelBtn.SetState (IE_GUI_BUTTON_DISABLED) # tooltip fix
		return
	elif controlType == "checkbox":
		secondCtrl = window.CreateButton (secondID, btnFrame["x"] + btnFrame["w"] + 10, position["y"], 40, 25)
		secondCtrl = GUIOPTControls.OptCheckbox (desc, secondID, None, None, key)
	elif controlType == "textedit":
		# fake a TextEdit; replace with a GUIOPTControls method if it ever gets added
		secondCtrl = window.CreateTextArea (secondID, btnFrame["x"] + btnFrame["w"] + 10, position["y"] + 5, 50, 20, "NORMAL")
		secondCtrl.SetFlags (IE_GUI_TEXTAREA_EDITABLE, OP_OR)
		secondCtrl.SetColor (ColorWhitish, TA_COLOR_NORMAL)
		secondCtrl.SetText (value)
		secondCtrl.OnChange (lambda: GemRB.SetVar (key, int(secondCtrl.QueryText())))
	else:
		print("Unhandled inimeta.2da control type: " + controlType)
		return

	return

# window for configuring ini keys, mainly for those that are not covered by the original GUIs
def OpenINIConfigWindow ():
	# curate a partially sorted and grouped list of interesting config keys, so
	# we can present them first. All the others follow afterwards
	iniKeys = PrepareINIKeyList ()

	# prepare a blank full-screen window
	# make sure not to delete the scrollbar attached to the textarea!
	iniFile = GemRB.GetSystemVariable (SV_INICONF)
	title = "Detailed configuration from gem-" + iniFile
	introText = "Here you can change various settings that may otherwise not be exposed in the options window. It's the same as editing the [color=0xff0000]gem-%s[/color] file directly.\n\nFirst some of the more interesting options are listed, then every other that appears in the file, except for the list of already seen movies. Some may require a restart to truly take effect." %(iniFile)
	# keep the done and cancel buttons, title label, textarea and associated scrollbar (non-pst)
	Window = PrepareBlankWindow (title, introText, [11, 14, 15, 16], [1, 16, 17])

	# move help textarea to the top and widen, the rest of the screen will be for the main controls
	# NOTE: if the window is small enough, the user could scroll this textarea out of view — consider
	# nesting the main controls in another textarea to contain it within the window instead
	HelpTA = GemRB.GetView ("OPTHELP")
	if ScreenW > 800:
		HelpTA.SetFrame ({ 'x': (ScreenW - 800) // 2, 'y': 50, 'h': 80, 'w': 800 })
	else:
		HelpTA.SetFrame ({ 'x': 10, 'y': 50, 'h': 80, 'w': ScreenW - 20 })
	HelpTA.Scroll (0, 0)

	# construct a set of controls for each ini key
	newRowH = 25
	newRowW = 250 + 10 + 50
	topStart = 150 # title + help + gaps
	if ScreenW >= 800:
		xSingleRowOffset = ScreenW // 2 - newRowW - 30
	else:
		xSingleRowOffset = ScreenW // 2 - 2 * newRowW // 3
	i = 0
	keyCount = len(iniKeys)
	deepestPosition =  0
	for keyData in iniKeys:
		# add controls to up to two columns
		if i > keyCount // 2 and ScreenW >= 800:
			offset = { "c": 2, "r": i - keyCount // 2 }
			position = { "x": ScreenW // 2, "y": topStart + newRowH * offset["r"] }
		else:
			offset = { "c": 1, "r": i }
			position = { "x": xSingleRowOffset, "y": topStart + newRowH * offset["r"] }
		if position["y"] > deepestPosition:
			deepestPosition = position["y"]

		AddKeyControls(Window, keyData, position, offset, introText)
		i += 1

	# reposition done and cancel at the bottom center
	yDone = deepestPosition + newRowH + 30
	button = Window.GetControl (16 if GameCheck.IsPST () else 11)
	btnFrame = button.GetFrame ()
	button.SetPos (ScreenW // 2 + 10, yDone)
	button = Window.GetControl (17 if GameCheck.IsPST () else 14)
	button.SetPos (ScreenW // 2 - btnFrame["w"] - 10, yDone)
	# HACK: create another control below to force a resize of the scrollview
	# a move is not enough and resizing the window itself would remove the scrollbar
	# we need some margin  any way
	Window.CreateButton (123, 0, yDone + btnFrame["h"] + 30, 5, 5)

	Window.ShowModal (MODAL_SHADOW_GRAY)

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

def AddSlot9 (Window, controlIDs):
	"""The window of BG1 has eight rows of one slot. Make the rows closer and add a row for the slot 9."""

	rows = [("1", 5), ("2", 6), ("3", 7), ("4", 8), ("5", 9), ("6", 11), ("7", 22), ("8", 27)]
	pitch = 26
	top = Window.GetControl (rows[0][1] + 0x10000000).GetFrame ()["y"] - 2
	for row, (slot, label) in enumerate (rows):
		for cid in (controlIDs[slot], controlIDs[slot + "t"], label + 0x10000000):
			control = Window.GetControl (cid)
			frame = control.GetFrame ()
			height = min (frame["h"], pitch)
			control.SetFrame ({ 'x' : frame["x"], 'y' : top + row * pitch + (pitch - height) // 2, 'w' : frame["w"], 'h' : height })
	box = Window.GetControl (controlIDs["8"]).GetFrame ()
	text = Window.GetControl (controlIDs["8t"]).GetFrame ()
	Window.CreateButton (controlIDs["9"], box["x"], box["y"] + pitch, box["w"], box["h"]).SetSprites ("GMPPARBC", 3, 1, 2, 0, 0)
	Window.CreateButton (controlIDs["9t"], text["x"], text["y"] + pitch, text["w"], text["h"])
	Window.CreateLabel (28 + 0x10000000, text["x"], text["y"] + pitch, text["w"], text["h"], "STONESML", "", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE)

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
	if GemRB.GetVar ("High Resolution GUI Set"):
		guiText = "Show sharp pictures and texts on a large screen. Clear the box to show the classic GUI. A change works after a restart of the game."
		optional.append (("High Resolution GUI", guiText, 'High Resolution GUI', None))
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
	if GameCheck.IsBG1 () and optional:
		AddSlot9 (Window, controlIDs)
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
