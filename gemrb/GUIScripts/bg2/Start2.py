# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

#this is essentially Start.py from the SoA game, except for a very small change
import GemRB
import BgturnVersion
import GameCheck
import Start

def OnLoad():
	trilogy = GameCheck.HasBGTMenu ()
	# the window for the saved games also shows the saves of Throne of Bhaal
	GemRB.SetVar ("All Campaigns", int (trilogy))
	GemRB.SetVar ("Import Game", 0)
	if trilogy:
		OpenTrilogyMenu ()
		return

	StartWindow = GemRB.LoadWindow (0, "START")
	StartWindow.AddAlias("START2")
	
	if GameCheck.HasTOB() and GemRB.GetVar("oldgame") == 1 and not GameCheck.IsBG2EE ():
		StartWindow.SetBackground("STARTOLD")

	SinglePlayerButton = StartWindow.GetControl (0)
	ExitButton = StartWindow.GetControl (3)
	OptionsButton = StartWindow.GetControl (4)
	MultiPlayerButton = StartWindow.GetControl (1)
	MoviesButton = StartWindow.GetControl (2)
	BackButton = StartWindow.GetControl (5)

	Title = StartWindow.GetControl (6)
	Logo = StartWindow.GetControl (7)
	if Logo:
		# should be 2 for bp
		frame = 0 if GemRB.GetVar ("oldgame") else 1
		Title.SetSprites ("title", 0, frame, frame, 0, 0)
		Logo.SetSprites ("biglogo", 0, frame, frame, 0, 0)
		if frame == 1: # both tob and bp logos are shorter and not centered bams
			btnFrame = Logo.GetFrame ()
			Logo.SetPos (btnFrame["x"], btnFrame["y"] + 70)

	if GameCheck.IsAnyEE ():
		y = GemRB.GetSystemVariable (SV_HEIGHT) - (100 if GameCheck.IsBG2EE () else 55)
		w = GemRB.GetSystemVariable (SV_WIDTH)
		Label = StartWindow.CreateLabel(0x0fff0000, 0, y, w, 30, "REALMS", "", IE_FONT_SINGLE_LINE | IE_FONT_ALIGN_CENTER)
		BgturnVersion.Show (Label)
	else:
		BgturnVersion.AddToMenu (StartWindow)

	if GameCheck.HasTOB():
		BackButton.SetState (IE_GUI_BUTTON_ENABLED)
		BackButton.SetText (15416)
	else:
		BackButton.SetState (IE_GUI_BUTTON_DISABLED)
		BackButton.SetText ("")
	SinglePlayerButton.SetState (IE_GUI_BUTTON_ENABLED)
	ExitButton.SetState (IE_GUI_BUTTON_ENABLED)
	OptionsButton.SetState (IE_GUI_BUTTON_ENABLED)

	MultiPlayerButton.SetState (IE_GUI_BUTTON_DISABLED)
	if GameCheck.IsBG2Demo():
		MoviesButton.SetState (IE_GUI_BUTTON_DISABLED)
	else:
		MultiPlayerButton.SetText (15414)
		MultiPlayerButton.OnPress (MultiPlayerPress)

		MoviesButton.SetState (IE_GUI_BUTTON_ENABLED)
		MoviesButton.SetText (15415)
		MoviesButton.OnPress (MoviesPress)
	SinglePlayerButton.SetText (15413)
	ExitButton.SetText (15417)
	import GUIOPTSettings
	OptionsButton.SetText (GemRB.Translate (200) if GUIOPTSettings.Active () else 13905)
	SinglePlayerButton.OnPress (SinglePlayerPress)
	ExitButton.OnPress (ExitPress)
	OptionsButton.OnPress (OptionsPress)
	BackButton.OnPress (StartWindow.Close)
	ExitButton.MakeEscape()
	StartWindow.Focus ()
	
	GemRB.SetToken ("SaveDir", "save")
	return

def MenuFile ():
	return "BGTSTART" if GameCheck.HasBGTMenu () else "START"

def TrilogyPicture (top):
	"""bgturn: the menu of Baldur's Gate from the line `top` to its lower edge, as parts for ComposeSprite. The frame is
	from BGT, the painting in it is our own."""
	hidden = max (top - 12, 0)
	return [
		("BGTMENU", (0, top, 640, 480 - top), (0, 0, 640, 480 - top), None, 1.0),
		("TBTITLE", (0, hidden, 620, 344 - hidden), (10, 12 + hidden - top, 620, 344 - hidden), None, 1.0)]

def ForCampaign (isTOB, action):
	"""bgturn: the action of a button that selects the campaign first. The last button can have selected another one."""
	def Press ():
		Start.SetCampaign (isTOB)
		action ()
	return Press

def OpenTrilogyMenu ():
	"""bgturn: the main screen of BGT, the only start screen. It has the buttons of all campaigns."""
	import GUIOPTSettings
	StartWindow = GemRB.LoadWindow (0, MenuFile ())
	StartWindow.AddAlias ("START2")
	StartWindow.SetBackground (GemRB.ComposeSprite (640, 480, TrilogyPicture (0)))
	BgturnVersion.AddToMenu (StartWindow, 365)

	# the controls 0, 3 and 2 are the first row, 1, 5 and 4 the second row
	for control, text, action in (
		(0, 13728, ForCampaign (False, NewSingle)),
		(3, 33093, ForCampaign (False, PlayPress)),
		(2, GemRB.Translate (7004), ForCampaign (True, NewSingle)),
		(1, 13729, ForCampaign (False, LoadSingle)),
		(5, GemRB.Translate (200) if GUIOPTSettings.Active () else 13905, OptionsPress),
		(4, 15417, ExitPress)):
		Button = StartWindow.GetControl (control)
		Button.SetState (IE_GUI_BUTTON_ENABLED)
		if control == 2:
			# keep the small letter of ToB
			Button.SetFlags (IE_GUI_BUTTON_CAPS, OP_NAND)
		Button.SetText (text)
		Button.OnPress (action)
	StartWindow.GetControl (4).MakeEscape ()
	StartWindow.Focus ()

	GemRB.SetToken ("SaveDir", "save")

def SinglePlayerPress():
	StartWindow = GemRB.GetView("START2")
	
	SinglePlayerButton = StartWindow.GetControl (0)
	SinglePlayerButton.SetText (13728)
	SinglePlayerButton.OnPress (NewSingle)
	
	MultiPlayerButton = StartWindow.GetControl (1)
	MultiPlayerButton.SetText (13729)
	MultiPlayerButton.OnPress (LoadSingle)
	MultiPlayerButton.SetState (IE_GUI_BUTTON_ENABLED)

	if not GameCheck.IsBG2Demo():
		Button = StartWindow.GetControl (2)
		if GemRB.GetVar("oldgame")==1:
			Button.OnPress (Tutorial)
			Button.SetText (33093)
		else:
			Button.OnPress (ImportGame)
			Button.SetText (71175)

	ExitButton = StartWindow.GetControl (3)
	ExitButton.SetText (15416)
	ExitButton.OnPress (Restart)
	
	OptionsButton = StartWindow.GetControl (4)
	OptionsButton.SetText ("")
	OptionsButton.SetState (IE_GUI_BUTTON_DISABLED)
	
	BackButton = StartWindow.GetControl (5)
	BackButton.SetText ("")
	BackButton.SetState (IE_GUI_BUTTON_DISABLED)
	return

def MultiPlayerPress():
	return

def SetImport (active):
	"""Select the saved games: SoA for Import Game of ToB, else ToB (B443)."""
	GemRB.SetVar ("Import Game", int (active))
	if active:
		GemRB.SetVar ("ImportedChar", 0)
		GemRB.SetMasterScript ("BALDUR", "WORLDMAP")
	else:
		GemRB.SetMasterScript ("BALDUR25", "WORLDM25")

def LoadSingle():
	if GemRB.GetVar ("oldgame") == 0:
		SetImport (False)
		GemRB.SetVar ("PlayMode", 2)
	else:
		GemRB.SetVar ("PlayMode", 0)

	GemRB.SetNextScript ("GUILOAD")
	return

def NewSingle():
	if GemRB.GetVar ("oldgame") == 0:
		SetImport (False)
		GemRB.SetVar ("PlayMode", 2)
	else:
		GemRB.SetVar ("PlayMode", 0)
	GemRB.SetVar("Slot",1)
	GemRB.LoadGame(None)
	GemRB.SetNextScript ("CharGen")
	return

def ImportGame():
	#now this is tricky, we need to load old games, but set up the expansion
	SetImport (True)
	GemRB.SetVar ("PlayMode", 0)
	GemRB.SetNextScript ("GUILOAD")
	return
	
def Tutorial():
	#tutorial subwindow
	TutorialWindow = GemRB.LoadWindow (5, "START")
	TutorialWindow.ShowModal()
	TextAreaControl = TutorialWindow.GetControl (1)
	CancelButton = TutorialWindow.GetControl (11)
	PlayButton = TutorialWindow.GetControl (10)
	TextAreaControl.SetText (44200)
	CancelButton.SetText (13727)
	PlayButton.SetText (33093)
	PlayButton.OnPress (PlayPress)
	CancelButton.OnPress (TutorialWindow.Close)
	PlayButton.MakeDefault()
	CancelButton.MakeEscape()		

	return

def PlayPress():
	GemRB.SetVar("PlayMode",1) #tutorial
	GemRB.SetVar("Slot",1)
	GemRB.LoadGame(None)
	GemRB.SetNextScript ("CharGen")
	return

def PlaceTrilogyQuestion (QuitWindow):
	"""bgturn: the question covers the buttons of the menu. The field of BGTQUIT is higher than the menu,
	thus the window shows the menu without its buttons and a field with the frame of a button."""
	Pos = GemRB.GetView ("START2").GetPos ()
	QuitWindow.SetPos (Pos[0], Pos[1] + 309)
	QuitWindow.SetBackground (GemRB.ComposeSprite (640, 171, TrilogyPicture (309) + [
		(GemRB.GetSprite ("BGTBTN", -1, 1, 0), None, (218, 67, 206, 66), (20, 10, 20, 10), 1.0)]))
	QuitWindow.GetControl (0).SetFrame ({ "x": 240, "y": 85, "w": 162, "h": 40 })

def ExitPress():
	#quit subwindow
	QuitWindow = GemRB.LoadWindow (3, MenuFile ())
	if GameCheck.HasBGTMenu ():
		PlaceTrilogyQuestion (QuitWindow)
	else:
		Pos = QuitWindow.GetPos ()
		QuitWindow.SetPos (Pos[0] - 3, Pos[1] + 12)
	QuitTextArea = QuitWindow.GetControl (0)
	CancelButton = QuitWindow.GetControl (2)
	ConfirmButton = QuitWindow.GetControl (1)
	QuitTextArea.SetText (19532)
	CancelButton.SetText (13727)
	ConfirmButton.SetText (15417)
	ConfirmButton.OnPress (lambda: GemRB.Quit())
	CancelButton.OnPress (QuitWindow.Close)
	ConfirmButton.MakeDefault()
	CancelButton.MakeEscape()
	# a click on the menu must not put it in front of the question
	QuitWindow.ShowModal (MODAL_SHADOW_NONE)
	return

def OptionsPress():
	# bgturn: the settings window opens directly, without a menu
	import GUIOPTSettings
	if GUIOPTSettings.Active ():
		GUIOPTSettings.OpenSettingsWindow ()
	else:
		GemRB.SetNextScript ("StartOpt")
	return

def MoviesPress():
	GemRB.SetNextScript ("GUIMOVIE")
	return

def Restart():
	StartWindow = GemRB.GetView("START2")
	StartWindow.Close()
	GemRB.SetNextScript ("Start2") # can't just call OnLoad because that won't destroy the existing variables
	return
