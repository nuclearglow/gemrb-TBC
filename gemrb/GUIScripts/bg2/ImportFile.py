# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

#character generation, import (GUICG24)
import GemRB
import CharGenCommon
import GameCheck
import GUICommon
import LevelUp
import LUCommon
from ie_stats import *

# New BG2 Game of BGT starts with this experience, as bg2. With no xp, the script of the dungeon
# waits for a level up.
START_XP = 89000

#import from a character sheet
ImportWindow = 0
TextAreaControl = 0

def OnLoad():
	global ImportWindow, TextAreaControl

	ImportWindow = GemRB.LoadWindow(20, "GUICG")
	CharGenCommon.PositionCharGenWin(ImportWindow)

	TextAreaControl = ImportWindow.GetControl(4)
	TextAreaControl.SetText(10963)

	TextAreaControl = ImportWindow.GetControl(2)
	TextAreaControl.ListResources(CHR_EXPORTS)
 
	DoneButton = ImportWindow.GetControl(0)
	DoneButton.SetText(2610)
	DoneButton.SetDisabled(True)
	DoneButton.MakeDefault()

	CancelButton = ImportWindow.GetControl(1)
	CancelButton.SetText(15416)
	CancelButton.MakeEscape()

	DoneButton.OnPress (DonePress)
	CancelButton.OnPress (CancelPress)
	TextAreaControl.OnSelect (SelectPress)
	ImportWindow.Focus()
	return

def SelectPress():
	DoneButton = ImportWindow.GetControl(0)
	DoneButton.SetDisabled(False)
	return

def DonePress():
	FileName = TextAreaControl.QueryText()
	Slot = GemRB.GetVar("Slot")
	GemRB.CreatePlayer(FileName, Slot| 0x8000, 1, 11) # 11 = force bg2
	if ImportWindow:
		ImportWindow.Close ()
	ShowImported (Slot, GemRB.GetCharacterBiography (FileName))
	return

# continue with the imported character in the slot
def ShowImported (Slot, Bio):
	GemRB.SetToken ("CHARNAME", GemRB.GetPlayerName (Slot))
	if Bio == GemRB.GetString (33347): # the default biography
		Bio = ""
	GemRB.SetToken ("BIO", Bio)
	# the medium portrait isn't available, so we copy the original hack
	SmallPortrait = GemRB.GetPlayerPortrait (Slot, 1)["ResRef"]
	MediumPortrait = SmallPortrait[0:-1] + "M"
	GemRB.SetToken ("SmallPortrait", SmallPortrait)
	GemRB.SetToken ("LargePortrait", MediumPortrait)
	GemRB.SetVar ("ImportedChar", 1)
	if GameCheck.IsBGT ("soa") and SetStartXP (Slot):
		LevelUp.OpenStartLevelWindow (Slot, ShowOverview, StartOver)
	else:
		ShowOverview ()
	return

def ShowOverview ():
	GemRB.SetNextScript ("CharGen7")
	return

def StartOver ():
	GemRB.SetNextScript ("CharGen")
	return

# returns true if the character has the experience for a new level
def SetStartXP (Slot):
	XP = START_XP
	Dual = GUICommon.IsDualClassedDetailed (Slot)
	if Dual[0] > 0:
		# the xp stat has only the experience of the new class
		OldLevel = GemRB.GetPlayerStat (Slot, IE_LEVEL if GUICommon.IsDualSwap (Slot) else IE_LEVEL2)
		XP -= LUCommon.GetNextLevelExp (OldLevel - 1, Dual[1])
	if GemRB.GetPlayerStat (Slot, IE_XP) < XP:
		GemRB.SetPlayerStat (Slot, IE_XP, XP, 0)
	return LUCommon.CanLevelUp (Slot)
	
def CancelPress():
	if ImportWindow:
		ImportWindow.Close ()
	# keep the character and the step
	CharGenCommon.DisplayOverview (GemRB.GetVar ("Step"))
	return 
