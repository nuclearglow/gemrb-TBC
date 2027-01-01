# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

import GemRB
import GameCheck
import GUICommon
import Spellbook
import CommonTables
from GUIDefines import *
from ie_stats import *

# storage variables
pc = 0
chargen = 0
KitMask = 0
Class = 0

# basic spell selection
SpellsWindow = 0		# << spell selection window
DoneButton = 0			# << done/next button
SpellsTextArea = 0		# << spell description area
SpellsSelectPointsLeft = [0]*9	# << spell selections left per level
Spells = [0]*9			# << spells learnable per level
SpellBook = []			# << array containing all the spell indexes to learn
ButtonCount = 24		# number of spell slots in the window
MemoBook = [0]*ButtonCount			# array containing all the spell indexes to memorize
Memorization = 0			# marker for the memorisation part
SpellLevel = 0			# << current level of spells
SpellStart = 0			# << starting id of the spell list
SpellPointsLeftLabel = 0	# << label indicating the number of points left
EnhanceGUI = 0			# << scrollbars and extra spell slot for sorcs on LU
BonusPoints = [0]*9		# bonus learning/memo points
MemoOnlyMode = False # skip learning step — used for priest types that get all spells
PendingSpells = []		# << (pc, spell) to learn when the level up is accepted
DeferLearning = False		# << put the selected spells in PendingSpells

# chargen only
SpellsPickButton = None	# << button to select random spells
SpellsCancelButton = 0		# << cancel chargen

IWD2 = False
SpellBookType = IE_SPELL_TYPE_WIZARD
if GameCheck.IsIWD2():
	IWD2 = True

NewScrollBarID = 1000

# sorcerer types always need just the learning step
# arcane types need learning and memorization, but only during chargen
# divine types need just the memorization step, but only during chargen
# when dualclassing, only learning happens
def OpenSpellsWindow (actor, table, level, diff, kit=0, gen=0, recommend=True, booktype=0, defer=False, start=False):
	"""Opens the spells selection window. It handles spell learning,
	memorization or both, depending on class and game specifics.

	table should refer to the name of the classes MXSPLxxx.2da.
	level contains the current level of the actor.
	diff contains the difference from the old level.
	kit should always be GetKitIndex except when dualclassing.
	gen is true if this is for character generation.
	recommend is used in bg2 for spell recommendation / autopick.
	defer is true if the caller learns the spells later with LearnPendingSpells.
	start is true if an imported mage gets the start level: the number of spells is as for a new character."""

	global SpellsWindow, DoneButton, SpellsSelectPointsLeft, Spells, chargen, SpellPointsLeftLabel
	global SpellsTextArea, SpellBook, SpellLevel, pc, SpellStart, BonusPoints
	global KitMask, EnhanceGUI, Memorization, SpellBookType, SpellsPickButton, ButtonCount, Class
	global NewScrollBarID, MemoOnlyMode, MemoBook, DeferLearning

	#enhance GUI?
	if not IWD2 and not GameCheck.IsAnyEE () and not GameCheck.IsIWD1 ():
		EnhanceGUI = 1

	# save our pc
	pc = actor
	chargen = gen
	DeferLearning = defer

	# this ensures compatibility with chargen, sorc, and dual-classing
	if kit == 0:
		KitMask = 0x4000
	else: # need to implement this if converted to CharGen
		KitMask = kit

	if IWD2:
		# save the spellbook type (class) that corresponds to our table
		SpellBookType = booktype
		if not chargen:
			ButtonCount = 30
	else:
		SpellBookType = IE_SPELL_TYPE_WIZARD

	className = GUICommon.GetClassRowName (pc)
	MemoOnlyMode = NeedsOnlyMemoStep (pc, SpellBookType, chargen)
	if MemoOnlyMode:
		# force priests
		table = CommonTables.ClassSkills.GetValue (className, "CLERICSPELL")
		if table == "*":
			table = CommonTables.ClassSkills.GetValue (className, "DRUIDSPELL")
		table = Spellbook.GetPriestSpellTable (table)
		if not IWD2:
			SpellBookType = IE_SPELL_TYPE_PRIEST

	# make sure there is an entry at the given level (bard)
	SpellsToMemoTable = GemRB.LoadTable (table, True, True)
	if not SpellsToMemoTable or not SpellsToMemoTable.GetValue (str(level), str(1), GTV_INT):
		CloseAndContinue ()
		return

	# the amount of spells available for learning for free
	SpellLearnTable = Spellbook.GetSpellLearningTable (table)
	SpellLearnTable = GemRB.LoadTable (SpellLearnTable)

	# sorcerers do not learn new spells on each level
	if not chargen and not IWD2 and not start:
		NewSpells = [SpellLearnTable.GetValue (str(level), str(i + 1), GTV_INT) - \
			SpellLearnTable.GetValue (str(level - diff), str(i + 1), GTV_INT) for i in range (9)]
		if max(NewSpells) <= 0:
			return

	# load our window
	if chargen:
		SpellsWindow = GemRB.LoadWindow (7, "GUICG")

		if GameCheck.IsBG2 () or GameCheck.IsAnyEE ():
			import CharGenCommon
			CharGenCommon.PositionCharGenWin (SpellsWindow)
		elif IWD2:
			import CharOverview
			CharOverview.PositionCharGenWin (SpellsWindow)

		DoneButton = SpellsWindow.GetControl (0)
		SpellsTextArea = SpellsWindow.GetControl (41 if GameCheck.IsBG2EE() else 27)
		SpellPointsLeftLabel = SpellsWindow.GetControl (0x1000001b)
		if (EnhanceGUI):
			# the window can be open already, then it has the scrollbar
			sb = SpellsWindow.GetControl (NewScrollBarID)
			if not sb:
				sb = SpellsWindow.CreateScrollBar (NewScrollBarID, {'x' : 325, 'y' : 42, 'w' : 16, 'h' : 252})
			sb.SetVisible(False)
		SpellStart = 2

		# cancel button only applicable for chargen
		SpellsCancelButton = SpellsWindow.GetControl(29)
		if SpellsCancelButton:
			SpellsCancelButton.SetState (IE_GUI_BUTTON_ENABLED)
			SpellsCancelButton.OnPress (SpellsCancelPress)
			SpellsCancelButton.SetText (13727)
			SpellsCancelButton.MakeEscape ()

		if (recommend):
			# recommended spell picks
			SpellsPickButton = SpellsWindow.GetControl (43 if GameCheck.IsBG2EE() else 30)
			SpellsPickButton.SetState(IE_GUI_BUTTON_ENABLED)
			SpellsPickButton.OnPress (SpellsPickPress)
			SpellsPickButton.SetText(34210)
	else:
		SpellsWindow = GemRB.LoadWindow (8, "GUIREC")
		if IWD2:
			DoneButton = SpellsWindow.GetControl (33)
			SpellsTextArea = SpellsWindow.GetControl(30)
			SpellPointsLeftLabel = SpellsWindow.GetControl (0x10000022)
		elif GameCheck.IsBG2EE (): # not bgee
			NewScrollBarID = 40
			DoneButton = SpellsWindow.GetControl (42)
			SpellsTextArea = SpellsWindow.GetControl(41)
			SpellPointsLeftLabel = SpellsWindow.GetControl (0x10000018)
		else:
			DoneButton = SpellsWindow.GetControl (28)
			SpellsTextArea = SpellsWindow.GetControl(26)
			SpellPointsLeftLabel = SpellsWindow.GetControl (0x10000018)
			# disable closing by ESC, so the new spells are not lost
			# a button with no size takes the key, because the done button already has ENTER
			EscButton = SpellsWindow.CreateButton (1001, 0, 0, 0, 0)
			EscButton.MakeEscape ()
			# the help text of bg2 names this button
			PickButton = SpellsWindow.GetControl (29)
			if PickButton and recommend and GameCheck.IsBG2OrEE ():
				PickButton.SetText (34210)
				PickButton.OnPress (SpellsPickPress)
		if(EnhanceGUI):
			sb = SpellsWindow.CreateScrollBar (NewScrollBarID, {'x' : 290, 'y' : 142, 'w' : 16, 'h' : 252})
			sb.SetVisible(False)
			#25th spell button for sorcerers, some mods already add it to the window
			if not SpellsWindow.GetControl (24):
				SpellsWindow.CreateButton (24, 231, 345, 42, 42)

		SpellStart = 0

	# setup our variables - make sure to reset globals for when another pc hits this code
	GemRB.SetVar ("SpellTopIndex", 0)
	Memorization = 0
	BonusPoints = [0] * 9
	SpellBook = []
	MemoBook = [0] * ButtonCount
	SpellLevel = 0
	Class = GemRB.GetPlayerStat (pc, IE_CLASS)
	if IWD2 and not chargen:
		LUClass = GemRB.GetVar ("LUClass") or 0
		LUClassName = CommonTables.ClassText.GetRowName (LUClass)
		LUClassID = CommonTables.ClassText.GetValue (LUClassName, "CLASSID")
		Class = LUClassID

	# the done button also doubles as a next button
	DoneButton.SetDisabled(True)
	DoneButton.OnPress (SpellsDonePress)
	DoneButton.SetText(11973)
	DoneButton.MakeDefault()

	AlreadyShown = 0
	for i in range (9):
		# also make sure we don't learn too many, which is important for sorcerers
		PreviousPoints = SpellLearnTable.GetValue (str(level - diff), str(i + 1), GTV_INT)
		if start:
			# the table of a mage also has spells for the spell levels that the mage cannot cast.
			# A new character of level 1 got the numbers of level 2, see below
			PreviousPoints = 0
			if SpellsToMemoTable.GetValue (str(level - diff), str(i + 1), GTV_INT) > 0:
				PreviousPoints = SpellLearnTable.GetValue (str(max (2, level - diff)), str(i + 1), GTV_INT)
		SpellsSelectPointsLeft[i] = SpellLearnTable.GetValue (str(level), str(i + 1), GTV_INT) - PreviousPoints
		# a new character can be at level 1 here. In a table with more levels, the row of level 1 is
		# for a dual-class only: a new character gets the numbers of level 2. The table of BG1 has
		# level 1 only.
		if chargen and level == 1 and SpellLearnTable.GetRowIndex ("2") is not None:
			SpellsSelectPointsLeft[i] = SpellLearnTable.GetValue ("2", str(i + 1), GTV_INT)

		if SpellsSelectPointsLeft[i] <= 0:
			continue
		# only a sorcerer learns spells without a new spell slot of this level
		NewSlots = SpellsToMemoTable.GetValue (str(level), str(i + 1), GTV_INT) - SpellsToMemoTable.GetValue (str(level - diff), str(i + 1), GTV_INT)
		if not MemoOnlyMode and NewSlots <= 0 and not Spellbook.HasSorcererBook (pc, Class):
			SpellsSelectPointsLeft[i] = 0
			continue
		SpellsSelectPointsLeft[i] += GetBonusSlots (KitMask, SpellBookType, i, className)
		# a new mage does not learn more spells than Intelligence permits, the same as from a scroll
		if chargen and not MemoOnlyMode and not IWD2 and not Spellbook.HasSorcererBook (pc, Class):
			SpellsSelectPointsLeft[i] = min (SpellsSelectPointsLeft[i], GetMaxSpellsPerLevel (pc))
			if SpellsSelectPointsLeft[i] <= 0:
				continue

		# get all the spells of the given level
		if MemoOnlyMode:
			Spells[i] = Spellbook.GetKnownPriestSpells (pc, i, SpellBookType)
			SpellBook = Spells[i] # just to simplify later checks
		else:
			Spells[i] = Spellbook.GetMageSpells (KitMask, GemRB.GetPlayerStat (pc, IE_ALIGNMENT), i+1, Class)

		if MemoOnlyMode:
			# bump it for iwd2 casters with high stats
			SpellsSelectPointsLeft[SpellLevel] = 1 + BonusPoints[SpellLevel]
			# see other GemRB.SetMemorizableSpellsCount comment
			DoneButton.SetDisabled (True)
			Memorization = 1
			ShowKnownSpells ()
			AlreadyShown = 1
		else:
			# dump all the spells we already know
			NumDeleted = 0
			for j in range (len (Spells[i])):
				CurrentIndex = j - NumDeleted # this ensure we don't go out of range
				if Spellbook.HasSpell (pc, SpellBookType, i, Spells[i][CurrentIndex][0]) >= 0:
					del Spells[i][CurrentIndex]
					NumDeleted += 1

			if start:
				if KitMask != 0x4000 and PreviousPoints == 0:
					SpellsSelectPointsLeft[i] += 1
				# the character can know spells of this level from scrolls
				SpellsSelectPointsLeft[i] = max (0, min (SpellsSelectPointsLeft[i], \
					GetMaxSpellsPerLevel (pc) - GemRB.GetKnownSpellsCount (pc, SpellBookType, i), \
					len ([s for s in Spells[i] if s[1]])))
				if SpellsSelectPointsLeft[i] == 0:
					continue

			# display these spells if it's the first non-zero level
			if AlreadyShown == 0:
				# save the level and spellbook data
				SpellLevel = i
				SpellBook = [0]*len(Spells[i])

				ScrollBar = SpellsWindow.GetControl (NewScrollBarID)
				UpdateScrollBar (ScrollBar, len (Spells[i]))

				# show our spells
				ShowSpells ()
				AlreadyShown = 1

	# show the selection window
	if chargen:
		if recommend:
			SpellsWindow.Focus()
		else:
			SpellsWindow.ShowModal (MODAL_SHADOW_GRAY)
	else:
		SpellsWindow.ShowModal (MODAL_SHADOW_GRAY)

	# no new spells?
	if AlreadyShown == 0:
		CloseAndContinue ()
	return

def GetMaxSpellsPerLevel (pc):
	"""Returns the number of mage spells that Intelligence permits for each spell level."""

	# GemRB.GetAbilityBonus needs a selected party member, which a new party does not always have
	IntTable = GemRB.LoadTable ("intmod")
	return IntTable.GetValue (IntTable.GetRowIndex (str (GemRB.GetPlayerStat (pc, IE_INT))), 2, GTV_INT)

def GetBonusSlots (KitMask, SpellBookType, level, className):
	global BonusPoints

	if not chargen:
		return 0

	bonus = 0
	WizardBook = IE_IWD2_SPELL_WIZARD if IWD2 else IE_SPELL_TYPE_WIZARD
	if KitMask != 0x4000 and SpellBookType == WizardBook:
		# specialists get an extra mage spell per level
		bonus = 1

	# iwd2 mages also learn extra spells via mxsplbon (but only them)
	# if just memorizing in chargen, also use bonus
	stat = None
	if IWD2:
		BonusSpellTable = GemRB.LoadTable ("mxsplbon", False, True)
		if SpellBookType == IE_IWD2_SPELL_WIZARD:
			stat = GemRB.GetPlayerStat (pc, IE_INT)
		elif MemoOnlyMode:
			stat = GemRB.GetPlayerStat (pc, IE_WIS)
	elif MemoOnlyMode and ("CLERIC" in className or "DRUID" in className):
		# true priests get a wisdom bonus
		BonusSpellTable = GemRB.LoadTable ("mxsplwis", False, True)
		stat = GemRB.GetPlayerStat (pc, IE_WIS)
	if stat is not None:
		bonus += BonusSpellTable.GetValue (str(stat), str(level + 1), GTV_INT)

	BonusPoints[level] = bonus
	return bonus

# divine classes of appropriate level (level handled by table data)
# arcane ones are already handled, since they had a learning step
# iwd2 clerics need it twice, for domain spells too
def NeedsOnlyMemoStep (pc, spellType, chargen):
	if not chargen:
		return False

	if IWD2:
		# rangers and paladins don't get spellcasting at level 1
		return spellType in [IE_IWD2_SPELL_CLERIC, IE_IWD2_SPELL_DRUID, IE_IWD2_SPELL_DOMAIN]

	ClassName = GUICommon.GetClassRowName (pc)
	ClericTable = CommonTables.ClassSkills.GetValue (ClassName, "CLERICSPELL")
	DruidTable = CommonTables.ClassSkills.GetValue (ClassName, "DRUIDSPELL")
	# cleric/mages complicate matters, since we need to return true only once
	knowSpells = Spellbook.GetMemorizedSpells (pc, IE_SPELL_TYPE_PRIEST, SpellLevel)
	if knowSpells:
		return False
	if GameCheck.IsBG1 ():
		return "MXSPLPRS" in [ClericTable, DruidTable]
	elif GameCheck.IsBGEE () or GameCheck.IsIWD1 ():
		return "MXSPLPRS" == ClericTable or "MXSPLDRU" == DruidTable
	# soa and pst don't need it
	# tob could get it
	return False

def UpdateScrollBar (ScrollBar, SpellCount):
	if not ScrollBar:
		return

	# only scroll if we have more spells than buttons
	# that's 25 if the extra 25th spell slot is available in sorcerer level up
	if SpellCount > ButtonCount + ExtraSpellButtons():
		ScrollBar.SetVisible (True)
		ScrollBar.OnChange (ShowSpells)

		extraCount = SpellCount - ButtonCount
		if chargen:
			count = GUICommon.ceildiv (extraCount, 6) + 1
		else: # there are five rows of 5 spells in level up of sorcerers
			count = GUICommon.ceildiv (extraCount - 1, 5) + 1
		ScrollBar.SetVarAssoc ("SpellTopIndex", 0, 0, count)
	else:
		ScrollBar.SetVarAssoc ("SpellTopIndex", 0)
		ScrollBar.SetVisible (False)
		ScrollBar.OnChange (None)

def SpellsDonePress ():
	"""Move to the next assignable level.

	If there is not another assignable level, then save all the new spells and
	close the window."""

	global SpellBook, SpellLevel, SpellsWindow, MemoBook, Memorization
	global SpellBookType, SpellsSelectPointsLeft

	# oops, we were here before, just memorise the spells and exit
	if sum(MemoBook) > 0:
		# the core adds the wisdom bonus after the character generation and refuses a spell without
		# a slot: add the missing slots for a moment
		picks = [i - 1 for i in MemoBook if i]
		slots = GemRB.GetMemorizableSpellsCount (pc, SpellBookType, SpellLevel, 0)
		GemRB.SetMemorizableSpellsCount (pc, max (slots, len (picks)), SpellBookType, SpellLevel)
		for i in picks:
			GemRB.MemorizeSpell (pc, SpellBookType, SpellLevel, i, 1)
		GemRB.SetMemorizableSpellsCount (pc, slots, SpellBookType, SpellLevel)
		SpellBook = []
		MemoBook = [0]*ButtonCount

		# do we need another memorization step for domain spells?
		if IWD2 and MemoOnlyMode and SpellBookType == IE_IWD2_SPELL_CLERIC:
			SpellBookType = IE_IWD2_SPELL_DOMAIN
			SpellLevel = 0
			SpellsSelectPointsLeft[SpellLevel] = 1
			Spells[SpellLevel] = Spellbook.GetKnownPriestSpells (pc, SpellLevel, SpellBookType)
			SpellBook = Spells[SpellLevel] # just to simplify later checks
			DoneButton.SetDisabled (True)
			ShowKnownSpells ()
			return

	# save all the spells
	if not Memorization:
		sbt = SpellBookType if IWD2 else -1
		for i in range (len (Spells[SpellLevel])):
			if not SpellBook[i]:
				continue
			# we need to learn this spell
			if DeferLearning:
				PendingSpells.append ((pc, Spells[SpellLevel][i][0]))
			else:
				GemRB.LearnSpell (pc, Spells[SpellLevel][i][0], 0, sbt)

		# check to see if we need to update again
		for i in range (SpellLevel+1, 9):
			if SpellsSelectPointsLeft[i] > 0:
				# reset the variables
				GemRB.SetVar ("SpellTopIndex", 0)
				SpellLevel = i
				SpellBook = [0] * len(Spells[i])

				ScrollBar = SpellsWindow.GetControl (NewScrollBarID)
				UpdateScrollBar (ScrollBar, len (Spells[i]))

				# show the spells and set the done button to off
				ShowSpells ()
				DoneButton.SetDisabled(True)
				return

		# bg1 and iwd1 lets you memorize spells too
		# tob doesn't, but we could enhance it — need to add multilevel support
		# enable below if GameCheck.IsTOB () and not Spellbook.HasSorcererBook (pc)
		if chargen and sum(MemoBook) == 0 and \
		(GameCheck.IsBG1 () or GameCheck.IsIWD1 () or (IWD2 and SpellBookType == IE_IWD2_SPELL_WIZARD)):
			SpellLevel = 0
			if GameCheck.IsTOB ():
				SpellsSelectPointsLeft[SpellLevel] = GemRB.GetMemorizableSpellsCount (pc, IE_SPELL_TYPE_WIZARD, SpellLevel, 1)
			else:
				# bump it for specialists and iwd2 casters with high stats
				SpellsSelectPointsLeft[SpellLevel] = 1 + BonusPoints[SpellLevel]
			# FIXME: setting the proper count here breaks original characters, see #680
			#GemRB.SetMemorizableSpellsCount (pc, SpellsSelectPointsLeft[SpellLevel], SpellBookType, SpellLevel)
			DoneButton.SetDisabled (True)
			Memorization = 1
			ShowKnownSpells()
			return

	CloseAndContinue ()
	return

def CloseAndContinue ():
	global SpellsWindow

	# close our window and update our records
	if SpellsWindow:
		SpellsWindow.Close ()
		SpellsWindow = None

	# move to the next script if this is chargen
	if chargen:
		if GameCheck.IsBG2OrEE ():
			GemRB.SetNextScript("GUICG7Memorize")
		elif GameCheck.IsBG1():
			from CharGenCommon import next
			next()
		elif GameCheck.IsIWD1 ():
			import CharGen
			CharGen.SkillsState = 4 if MemoOnlyMode else 5
			CharGen.SkillsPress ()
		elif IWD2:
			GemRB.SetNextScript("CharGen7")
	elif IWD2:
		import GUIREC
		GUIREC.FinishLevelUp ()
	return

def LearnPendingSpells ():
	"""Learns the spells that were selected with defer."""

	for actor, spell in PendingSpells:
		GemRB.LearnSpell (actor, spell)
	PendingSpells.clear ()

def ShowKnownSpells ():
	"""Shows the viewable 24 spells."""

	j = RowIndex()

	# reset the title
	Title = SpellsWindow.GetControl (0x10000000)
	Title.SetText (17224 if MemoOnlyMode else 17189)

	# we have a grid of 24 (usually) spells
	for i in range (ButtonCount):
		# ensure we can learn this many spells
		SpellButton = SpellsWindow.GetControl (i+SpellStart)
		if i + j >= len (SpellBook) or not SpellBook[i+j]:
			SpellButton.SetState (IE_GUI_BUTTON_DISABLED)
			SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_SET)
			SpellButton.OnPress (None)
			continue
		else:
			SpellButton.SetState (IE_GUI_BUTTON_ENABLED)
			SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)

		# fill in the button with the spell data
		Spell = GemRB.GetSpell (Spells[SpellLevel][i+j][0], 1)
		SpellButton.SetTooltip(Spell['SpellName'])
		SpellButton.SetValue (i)
		SpellButton.OnPress (MemorizePress)
		if GameCheck.IsBG2OrEE ():
			SpellButton.SetSprites("GUIBTBUT",0, 0,1,2,3)
		else:
			SpellButton.SetSprites("GUIBTBUT",0, 0,1,24,25)
		SpellButton.SetBorder (0, None, 0,0)

		SpellButton.SetSpellIcon(Spells[SpellLevel][i+j][0], 1)
		SpellButton.SetFlags(IE_GUI_BUTTON_PICTURE, OP_OR)

	# show which spells are selected
	ShowSelectedSpells ()

	SpellsTextArea.SetText (Spellbook.GetMemorizeText (SpellsSelectPointsLeft[SpellLevel]))

	if SpellsPickButton == None:
		# no recommendations at all
		return

	if Memorization == 1:
		SpellsPickButton.SetState (IE_GUI_BUTTON_DISABLED)
	else:
		SpellsPickButton.SetState (IE_GUI_BUTTON_ENABLED)

	return

def MemorizePress (btn):
	"""Toggles the memorisation of the given spell."""

	global SpellsSelectPointsLeft, Spells, MemoBook

	# get our variables
	j = RowIndex()
	i = btn.Value + j

	# get the spell that's been pushed
	Spell = GemRB.GetSpell (Spells[SpellLevel][i][0], 1)
	SpellsTextArea.SetText (Spell["SpellDesc"])

	# make sure we can learn the spell
	if MemoBook[i]: # already picked -- unselecting
		SpellsSelectPointsLeft[SpellLevel] += 1
		MemoBook[i] = 0
		DoneButton.SetDisabled (True)
	else: # selecting
		# we don't have any picks left
		if SpellsSelectPointsLeft[SpellLevel] == 0:
			MarkButton (i, 0)
			return

		# select the spell and change the done state if need be
		SpellsSelectPointsLeft[SpellLevel] -= 1
		MemoBook[i] = Spellbook.HasSpell(pc, SpellBookType, SpellLevel, Spells[SpellLevel][i][0]) + 1 # so all values are above 0
		if SpellsSelectPointsLeft[SpellLevel] == 0:
			DoneButton.SetDisabled (False)

	# show selected spells
	ShowSelectedSpells ()

	return

def ShowSpells ():
	"""Shows the viewable 24 spells."""

	j = RowIndex()

	# we have a grid of 24 spells
	extraButtons = ExtraSpellButtons ()
	for i in range (ButtonCount + extraButtons):
		# ensure we can learn this many spells
		SpellButton = SpellsWindow.GetControl (i+SpellStart)
		if i + j >= len (Spells[SpellLevel]):
			SpellButton.SetState (IE_GUI_BUTTON_DISABLED)
			SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_SET)
			continue
		else:
			SpellButton.SetState (IE_GUI_BUTTON_ENABLED)
			SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)

		# fill in the button with the spell data
		Spell = GemRB.GetSpell (Spells[SpellLevel][i+j][0], 1)
		SpellButton.SetTooltip(Spell['SpellName'])
		SpellButton.SetVarAssoc("ButtonPressed", i)
		SpellButton.OnPress (SpellsSelectPress)
		if GameCheck.IsBG2OrEE ():
			SpellButton.SetSprites("GUIBTBUT",0, 0,1,2,3)
		else:
			SpellButton.SetSprites("GUIBTBUT",0, 0,1,24,25)

		SpellButton.SetSpellIcon(Spells[SpellLevel][i+j][0], 1)
		SpellButton.SetFlags(IE_GUI_BUTTON_PICTURE, OP_OR)

		# don't allow the selection of an un-learnable spell
		if Spells[SpellLevel][i+j][1] == 0:
			SpellButton.SetState(IE_GUI_BUTTON_LOCKED)
			# shade red
			color = {'r' : 200, 'g' : 0, 'b' : 0, 'a' : 100}
			SpellButton.SetBorder (0, color, 1, 1)
		elif Spells[SpellLevel][i+j][1] == 1: # learnable
			SpellButton.SetState (IE_GUI_BUTTON_ENABLED)
			# unset any borders on this button or an un-learnable from last level
			# will still shade red even though it is clickable
			SpellButton.SetBorder (0, None, 0,0)
		else: # specialist (for iwd2 which has no green frames)
			# use the green border state for matching specialist spells
			color = {'r' : 0, 'g' : 200, 'b' : 0, 'a' : 100}
			SpellButton.SetBorder (0, color, 1,0)
			SpellButton.SetState (IE_GUI_BUTTON_FAKEDISABLED)

	# show which spells are selected
	ShowSelectedSpells ()

	SpellsTextArea.SetText (Spellbook.GetLearnText (SpellsSelectPointsLeft[SpellLevel]))
	# the title of the bg2 level up window has a different ID
	LevelLabel = SpellsWindow.GetControl (0x10000017 if GameCheck.IsBG2 () and not chargen else 0x10000000)
	if LevelLabel:
		GemRB.SetToken ("SPELLLEVEL", str(SpellLevel+1))
		LevelLabel.SetText (10345)

	return

def SpellsSelectPress (btn):
	"""Toggles the selection of the given spell."""

	global SpellsSelectPointsLeft, Spells, SpellBook

	# get our variables
	j = RowIndex()
	i = btn.Value + j

	# get the spell that's been pushed
	Spell = GemRB.GetSpell (Spells[SpellLevel][i][0], 1)
	SpellsTextArea.SetText (Spell["SpellDesc"])

	# make sure we can learn the spell
	if Spells[SpellLevel][i][1]:
		if SpellBook[i]: # already picked -- unselecting
			SpellsSelectPointsLeft[SpellLevel] += 1
			SpellBook[i] = 0
			DoneButton.SetDisabled (True)
		else: # selecting
			# we don't have any picks left
			if SpellsSelectPointsLeft[SpellLevel] == 0:
				MarkButton (i, 0)
				return

			# if we have a specialist, we must make sure they pick at least
			# one spell of their school per level
			if SpellsSelectPointsLeft[SpellLevel] == 1 and not HasSpecialistSpell () \
			and Spells[SpellLevel][i][1] != 2:
				SpellsTextArea.SetText (33381)
				MarkButton (i, 0)
				return

			# select the spell and change the done state if need be
			SpellsSelectPointsLeft[SpellLevel] -= 1
			SpellBook[i] = 1
			if SpellsSelectPointsLeft[SpellLevel] == 0:
				DoneButton.SetDisabled (False)

	# show selected spells
	ShowSelectedSpells ()

	return

def MarkButton (i, select):
	"""Shows enabled, disabled, or highlighted button.

	If selected is true, the button is highlighted.
	Be sure i is sent with +SpellTopIndex!"""

	j = RowIndex()

	if select:
		state = IE_GUI_BUTTON_SELECTED
	else:
		if Spells[SpellLevel][i][1] == 1:
			state = IE_GUI_BUTTON_ENABLED
		elif Spells[SpellLevel][i][1] == 2:
			# specialist spell
			state = IE_GUI_BUTTON_FAKEDISABLED
		else: # can't learn
			state = IE_GUI_BUTTON_LOCKED

	# we have to use the index on the actual grid
	SpellButton = SpellsWindow.GetControl(i+SpellStart-j)
	SpellButton.SetState(state)
	return

def ShowSelectedSpells ():
	"""Highlights all selected spells."""

	k = RowIndex()

	# mark all of the spells picked thus far
	for j in range (ButtonCount + ExtraSpellButtons()):
		if j + k >= len (SpellBook): # make sure we don't call unavailable indexes
			break
		if (SpellBook[j+k] and not Memorization) or (Memorization and MemoBook[j+k]): # selected
			MarkButton (j+k, 1)
		else: # not selected
			MarkButton (j+k, 0)

	# show how many spell picks are left
	SpellPointsLeftLabel.SetText (str (SpellsSelectPointsLeft[SpellLevel]))
	return

def SpellsCancelPress ():
	"""Removes all known spells and close the window.

	This is only callable within character generation."""

	# remove all learned spells
	Spellbook.RemoveKnownSpells (pc, SpellBookType, 1, 9, 1)

	# unload the window and go back
	if SpellsWindow:
		SpellsWindow.Close ()

	if GameCheck.IsBG2OrEE ():
		GemRB.SetNextScript("CharGen6") #haterace
	elif GameCheck.IsBG1():
		import CharGenCommon
		CharGenCommon.back()
	elif GameCheck.IsIWD1 ():
		import CharGen
		CharGen.SkillsState = 0
	elif IWD2:
		GemRB.SetNextScript("Feats")
	else:
		print("Uh-oh in SpellsCancelPress in", GemRB.GameType)
	return

def SpellsPickPress ():
	"""Auto-picks spells for the current level based on splautop.2da.

	Used in character generation, dual-classing and the level up of sorcerers."""

	global SpellBook, SpellsSelectPointsLeft

	# load up our table
	if Spellbook.HasSorcererBook (pc) & 3 == 3:
		# priestly sorcerer like shaman
		AutoTable = GemRB.LoadTable ("splautos")
	else:
		AutoTable = GemRB.LoadTable ("splautop")

	for i in range (AutoTable.GetRowCount ()):
		if SpellsSelectPointsLeft[SpellLevel] == 0:
			break

		CurrentSpell = AutoTable.GetValue (i, SpellLevel, GTV_STR)
		for j in range (len (Spells[SpellLevel])):
			# we can learn the spell, and it's not in our book
			if Spells[SpellLevel][j][0].upper() == CurrentSpell.upper() \
			and Spells[SpellLevel][j][1] and not SpellBook[j]:
				# make sure we learn at least 1 specialist spell
				if SpellsSelectPointsLeft[SpellLevel] == 1 and not HasSpecialistSpell () \
				and Spells[SpellLevel][j][1] != 2:
					break

				# save our spell and decrement the points left
				SpellBook[j] = 1
				SpellsSelectPointsLeft[SpellLevel] -= 1
				break

	# the table does not have a spell of each school: take the first one from the list
	if SpellsSelectPointsLeft[SpellLevel] > 0 and not HasSpecialistSpell ():
		for j in range (len (Spells[SpellLevel])):
			if Spells[SpellLevel][j][1] == 2:
				SpellBook[j] = 1
				SpellsSelectPointsLeft[SpellLevel] -= 1
				break

	# the table can have too few spells
	for j in range (len (Spells[SpellLevel])):
		if SpellsSelectPointsLeft[SpellLevel] == 0:
			break
		if Spells[SpellLevel][j][1] and not SpellBook[j]:
			SpellBook[j] = 1
			SpellsSelectPointsLeft[SpellLevel] -= 1

	# show the spells and update the counts
	ShowSelectedSpells ()

	# if we don't have any points left, we can enable the done button
	if not SpellsSelectPointsLeft[SpellLevel]:
		DoneButton.SetDisabled (False)

	return

def HasSpecialistSpell ():
	"""Determines if specialist requirements have been met.

	Always returns true if the mage is not a specialist.
	Returns true only if the specialists knows at least one spell from their
	school."""

	# always return true for non-kitted classed
	if KitMask == 0x4000:
		return 1

	# return true if we've memorized a school spell of this level
	for i in range (len (Spells[SpellLevel])):
		if Spells[SpellLevel][i][1] == 2 and SpellBook[i]:
			return 1

	# return true if there are no specialist spells of this level
	SpecialistSpellCount = 0
	for i in range (len (Spells[SpellLevel])):
		if Spells[SpellLevel][i][1] == 2:
			SpecialistSpellCount = 1
			break
	if SpecialistSpellCount == 0:
		return 1

	# no luck
	return 0

def RowIndex ():
	"""Determines which factor to use in scrolling of spells

	It depends on if it is character generation where you have
	4 rows of 6 spells (24), or it is sorcs level up window where there
	is 4 rows of 5 spells and 5th row of 4 spell, but you may also use 25th slot there
	and it is 5 rows of 5 with 25 spells seen at once. """

	SpellTopIndex = GemRB.GetVar ("SpellTopIndex")
	if chargen:
		return ( SpellTopIndex + 1 ) * 6 - 6
	elif IWD2: # 30 during level-up
		return ( SpellTopIndex + 1 ) * 6 - 6
	elif EnhanceGUI or GameCheck.IsAnyEE ():
		return ( SpellTopIndex + 1 ) * 5 - 5
	else:
		return SpellTopIndex

def ExtraSpellButtons ():
	"""Determines if extra spell slots are available. """

	if (EnhanceGUI or GameCheck.IsAnyEE ()) and not chargen:
		return 1
	else:
		return 0
