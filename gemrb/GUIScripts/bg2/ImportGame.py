# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

#character generation, import  (GUICG24)
import GemRB
import CharGenCommon
import GUICommon
import ImportFile

#import from a game
ImportWindow = 0
Games = ()
SelectedGame = None

def OnLoad():
	global ImportWindow, Games

	ImportWindow = GemRB.LoadWindow(20, "GUICG")
	CharGenCommon.PositionCharGenWin(ImportWindow)

	GUICommon.SetSaveDir ()
	# a new game of ToB also takes characters from the saved games of SoA (B443)
	GemRB.SetVar ("Earlier Saves", 1)
	Games = GemRB.GetSaveGames ()
	GemRB.SetVar ("Earlier Saves", 0)
	ImportWindow.GetControl (0).MakeDefault ()
	ImportWindow.GetControl (1).SetText (15416)
	ImportWindow.GetControl (1).MakeEscape ()
	ShowGames ()
	ImportWindow.Focus()
	return

# the two steps use the same list
def ShowList (HelpText, Rows, DoneText, DonePress, BackPress):
	ImportWindow.GetControl (4).SetText (HelpText)

	DoneButton = ImportWindow.GetControl (0)
	DoneButton.SetText (DoneText)
	DoneButton.SetDisabled (True)
	DoneButton.OnPress (DonePress)
	ImportWindow.GetControl (1).OnPress (BackPress)

	TextAreaControl = ImportWindow.GetControl (2)
	TextAreaControl.SetText ("")
	TextAreaControl.SetOptions (Rows, "ImportIndex", -1)
	TextAreaControl.OnSelect (lambda: DoneButton.SetDisabled (False))
	return

def ShowGames ():
	ShowList (53774, [game.GetName () for game in Games], 2610, GamePress, CancelPress)
	return

def GamePress ():
	global SelectedGame

	SelectedGame = Games[GemRB.GetVar ("ImportIndex")]
	ShowList (53775, SelectedGame.GetCharacters (), 11973, CharacterPress, ShowGames)
	return

def CharacterPress ():
	Slot = GemRB.GetVar ("Slot")
	Index = GemRB.GetVar ("ImportIndex")
	SelectedGame.ImportCharacter (Index, Slot, 11) # 11 = force bg2
	ImportWindow.Close ()
	ImportFile.ShowImported (Slot, SelectedGame.GetBiography (Index))
	return

def CancelPress():
	ImportWindow.Close ()
	GemRB.SetNextScript("CharGen")
	return
