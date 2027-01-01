# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later


# GUIJRNL.py - scripts to control journal/diary windows from GUIJRNL winpack

import GemRB
from GUIDefines import *
import GameCheck
import GUICommonWindows

###################################################

global Section
Section = 1
Chapter = 0
Order = 0
StartTime = 0
StartYear = 0

###################################################

def InitJournalWindow (JournalWindow):
	global StartTime, StartYear, Chapter
	
	JournalWindow.AddAlias("WIN_JRNL")
		
	Table = GemRB.LoadTable("YEARS")
	StartTime = Table.GetValue("STARTTIME", "VALUE") // 4500
	StartYear = Table.GetValue("STARTYEAR", "VALUE")

	# prev. chapter
	Button = JournalWindow.GetControl (3)
	Button.OnPress (PrevChapterPress)
	Button.SetKey ("PAGE_BACK", GEM_LEFT, 0, True)

	# next chapter
	Button = JournalWindow.GetControl (4)
	Button.OnPress (NextChapterPress)
	Button.SetKey ("PAGE_NEXT", GEM_RIGHT, 0, True)

	def Update():
		UpdateLogWindow(JournalWindow)

	GemRB.SetVar ("Section", Section)

	# Quests completed
	Button = JournalWindow.GetControl (7)
	Button.SetFlags (IE_GUI_BUTTON_RADIOBUTTON, OP_OR)
	Button.SetVarAssoc ("Section", 2)
	Button.SetText (45486)
	Button.OnPress (Update)

	# Journal
	Button = JournalWindow.GetControl (8)
	Button.SetFlags (IE_GUI_BUTTON_RADIOBUTTON, OP_OR)
	Button.SetVarAssoc ("Section", 4)
	Button.SetText (15333)
	Button.OnPress (Update)

	# User
	Button = JournalWindow.GetControl (9)
	Button.SetFlags (IE_GUI_BUTTON_RADIOBUTTON, OP_OR)
	Button.SetVarAssoc ("Section", 0)
	Button.SetText (45487)
	Button.OnPress (Update)

	# Quests
	Button = JournalWindow.GetControl (6)
	Button.SetFlags (IE_GUI_BUTTON_RADIOBUTTON, OP_OR)
	Button.SetVarAssoc ("Section", 1)
	Button.SetText (45485)
	Button.OnPress (Update)

	# Order
	Button = JournalWindow.GetControl (10)
	Button.SetText (4627)
	Button.OnPress (ToggleOrderWindow)
	# this button is taller than its neighbors: move its label to their line
	frame = Button.GetFrame ()
	neighbor = JournalWindow.GetControl (8).GetFrame ()
	Button.SetFlags (IE_GUI_BUTTON_ALIGN_ANCHOR, OP_OR)
	# the label is in the center of the area below the anchor, so it moves by half of the anchor
	Button.SetAnchor (0, 2 * neighbor["y"] + neighbor["h"] - 2 * frame["y"] - frame["h"])
	Chapter = GemRB.GetGameVar("chapter")
	if Chapter > 65535:
		Chapter = 0

	UpdateLogWindow (JournalWindow)
	return

def ToggleOrderWindow ():
	global Order
	JournalWindow = GemRB.GetView("WIN_JRNL")
	Button = JournalWindow.GetControl (10)
	if Order:
		Order = 0
		Button.SetText (4627)
	else:
		Order = 1
		Button.SetText (4628)
	UpdateLogWindow (None)
	return

def SortByName (entry):
	je2 = GemRB.GetString(entry['Text']).split("\n",1)
	return je2[0]

def SortByDate (entry):
	return entry["GameTime"]

def GetGameTime (time):
	hours = time // 4500
	days = int(hours / 24)
	year = str (StartYear + int(days / 365))
	dayandmonth = int(StartTime + days % 365)
	GemRB.SetToken ("GAMEDAYS", str(days)) # Other IE games use "GAMEDAY"
	GemRB.SetToken ("HOUR", str(hours % 24))
	GemRB.SetVar ("DAYANDMONTH", dayandmonth)
	GemRB.SetToken ("YEAR", year)
	return GemRB.GetString (15980)

def SaveEntry (Window, text, note):
	if text and note:
		strref = GemRB.CreateString (note["Text"], text)
		if strref != note["Text"]:
			# a text of the game does not change, the note gets its own text
			GemRB.SetJournalEntry (note["Text"])
			GemRB.SetJournalEntry (strref, Section, Chapter, 61434)
	elif text:
		GemRB.SetJournalEntry (text, Section, Chapter, 61434)
	Window.Close ()

def DeleteEntry (Window, note):
	Window.Close ()
	Window = GemRB.LoadWindow (8, "GUIJRNL")

	def ConfirmDeleteEntry ():
		if note:
			GemRB.SetJournalEntry (note["Text"])
			UpdateLogWindow (None)
		Window.Close ()

	Button = Window.GetControl (0)
	Button.SetText (11973)
	Button.OnPress (ConfirmDeleteEntry)

	Button = Window.GetControl (1)
	Button.SetText (13727)
	Button.OnPress (Window.Close)

	TextArea = Window.GetControl (3)
	TextArea.SetText (57669)

	Window.ShowModal (MODAL_SHADOW_GRAY)

def AddUserEntry (note = None):
	# used a separate, stripped down, window
	Window = GemRB.LoadWindow (9, "GUIJRNL")

	Window.DeleteControl (5)

	Text = Window.ReplaceSubview (0, IE_GUI_TEXTAREA, "LONGTEXT")
	Text.SetFlags (IE_GUI_TEXTAREA_EDITABLE, OP_OR)
	Text.SetColor (ColorBlackish, TA_COLOR_NORMAL)
	Text.SetColor ({'r' : 0xf0, 'g' : 0xb0, 'b' : 0x80, 'a' : 255}, TA_COLOR_BACKGROUND)
	if note:
		Text.SetText (GemRB.GetString (note["Text"]))
	Text.Focus ()

	# title
	Label = Window.GetControl (0x10000005)
	# GemRB.GetGameTime gives seconds, a journal entry has ticks: 15 for each second
	Label.SetText (GetGameTime (GemRB.GetGameTime () * 15))

	Button = Window.GetControl (1)
	Button.SetText (11973)
	Button.OnPress (lambda: SaveEntry (Window, Text.QueryText (), note))

	Button = Window.GetControl (2)
	Button.SetText (13727)
	Button.OnPress (Window.Close)

	# revert
	Button = Window.GetControl (3)
	Button.SetText (2240)
	Button.SetDisabled (not note)
	if note:
		Label.SetText (GetGameTime (note["GameTime"]))
		Button.OnPress (lambda: Text.SetText (GemRB.GetString (note["Text"])))

	Button = Window.GetControl (4)
	Button.SetText (13957)
	Button.OnPress (lambda: DeleteEntry (Window, note))

	# a new list also clears the selection: the next click opens the same note again
	Window.OnClose (lambda: UpdateLogWindow (None))

	Window.ShowModal (MODAL_SHADOW_GRAY)

def GetTextStart (Text, before, options):
	"""Returns the start of an entry in a text with a scrollbar. The text area is empty after this.

	before: the texts of the entries before it"""

	# the scrollbar changes the line breaks: this text is longer than the page and always shows it
	filler = "\n" * 99
	heights = []
	for texts in ([filler], [filler] + before):
		if options:
			Text.SetOptions (texts)
		else:
			Text.Clear ()
			for text in texts:
				Text.Append (text)
		heights.append (Text.GetContentHeight ())
	Text.SetOptions ([])
	Text.Clear ()
	return heights[1] - heights[0]

def UpdateLogWindow (JournalWindow):
	global Order, Section

	if JournalWindow == None:
		JournalWindow = GemRB.GetView("WIN_JRNL")

	Section = GemRB.GetVar("Section")
	GemRB.SetToken ("CurrentChapter", str(Chapter))
	# CurrentChapter
	Label = JournalWindow.GetControl (5)
	Label.SetFont ("TOOLFONT") # a label, not a long text
	Label.SetText (15873)
	Label.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR) # needed to prevent scrollbar appearing
	Label.SetColor (ColorWhitish, TA_COLOR_INITIALS)
	print ("Chapter", Chapter, "Section", Section)

	Text = JournalWindow.GetControl (1)
	JournalWindow.SetEventProxy (Text)

	Text.SetOptions ([])
	Text.Clear ()
	EntryList = []
	Newest = None
	for i in range (GemRB.GetJournalSize (Chapter, Section)):
		je = GemRB.GetJournalEntry (Chapter, i, Section)
		if je == None:
			continue
		EntryList.append(je)
		if Newest is None or je["GameTime"] >= Newest["GameTime"]:
			Newest = je
	#sorting method
	Label = JournalWindow.GetControl (0x1000000a)
	if Order:
		Label.SetText (45228)
		EntryList.sort(key = SortByName)
	else:
		Label.SetText (45202)
		EntryList.sort(key = SortByDate)

	Button = JournalWindow.GetControl (10)
	if Section == 0:
		Label.SetText (None)
		# "Add" button instead of sorting
		Button.SetText (45488)
		Button.OnPress (lambda: AddUserEntry ())
		# NOTE: not implemented: clicking on empty area added new entry
	else:
		Button.SetText (4628 if Order else 4627)
		Button.OnPress (ToggleOrderWindow)

	Color = "800000"
	# only the personal and player journal sections used a different title color
	if Section == 4:
		Color = "003d00"
	Texts = []
	NewestIndex = 0
	for i in range(len(EntryList)):
		je = EntryList[i]
		if je is Newest:
			NewestIndex = i
		entryTime = GetGameTime (je['GameTime'])

		# user notes use date as the title
		if Section == 0:
			JournalTitle = "\n[color=003d00]" + entryTime + "[/color]\n"
			# a bracket that the player typed does not start a tag
			JournalText = GemRB.GetString (je['Text']).rstrip().replace ("[", "\\[") + "\n"
		else:
			# each journal entry consists of the title and description
			# but the game displays the entry date between the two
			je2 = GemRB.GetString(je['Text']).split("\n",1)
			JournalTitle = "\n[color=" + Color + "]" + je2[0] + "[/color]\n" + entryTime
			if len(je2) == 1:
				# broken entry, bg1 style (no title)
				JournalText = ""
			else:
				JournalText = "\n" + je2[1].rstrip() + "\n"

		Texts.append (JournalTitle + JournalText)

	Start = GetTextStart (Text, Texts[:NewestIndex], Section == 0)
	if Section != 0:
		for entry in Texts:
			Text.Append (entry)
	elif Texts:
		# a click on a note opens it
		Text.SetColor (ColorBlackish, TA_COLOR_OPTIONS)
		Text.SetColor (ColorBlackish, TA_COLOR_SELECTED)
		Text.SetColor ({'r' : 0x80, 'g' : 0, 'b' : 0, 'a' : 255}, TA_COLOR_HOVER)
		Text.SetOptions (Texts, "JournalNote", -1)
		Text.OnSelect (lambda: AddUserEntry (EntryList[GemRB.GetVar ("JournalNote")]))
	# show the start of the newest entry
	Text.ScrollTo (0, -Start)
	return

ToggleJournalWindow = GUICommonWindows.CreateTopWinLoader(2, "GUIJRNL", GUICommonWindows.ToggleWindow, InitJournalWindow, None, True)
OpenJournalWindow = GUICommonWindows.CreateTopWinLoader(2, "GUIJRNL", GUICommonWindows.OpenWindowOnce, InitJournalWindow, None, True)

###################################################
def PrevChapterPress ():
	global Chapter 
	if GameCheck.IsTOB():
		firstChapter = 0
	else:
		firstChapter = 1

	if Chapter > firstChapter:
		Chapter = Chapter - 1
		UpdateLogWindow (None)
	return

###################################################
def NextChapterPress ():
	global Chapter

	if Chapter < GemRB.GetGameVar("chapter"):
		Chapter = Chapter + 1
		UpdateLogWindow (None)
	return

###################################################
# End of file GUIJRNL.py
