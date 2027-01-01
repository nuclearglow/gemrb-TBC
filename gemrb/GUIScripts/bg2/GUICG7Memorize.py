# GemRB - Infinity Engine Emulator
# Copyright (C) 2003-2004 The GemRB Project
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
# character generation, mage spells (GUICG7)# character generation, select the spells to memorize (after GUICG7)

import GemRB
import CharGenCommon
import GameCheck
import GUICommon
import Spellbook
from GUIDefines import *
from ie_stats import IE_WIS

BUTTON_COUNT = 24
BUTTONS_IN_ROW = 6
FIRST_BUTTON = 2
SCROLLBAR_ID = 1000

MyChar = 0
SpellsWindow = None
Books = []		# (spell type, level) of the pages that the player must fill
Selected = []		# the indices of the selected known spells

def OnLoad ():
	global MyChar, SpellsWindow, Books

	MyChar = GemRB.GetVar ("Slot")
	SpellsWindow = None
	Books = []
	# a sorcerer does not memorize spells
	newGame = GameCheck.IsBGT ("bg1") or GameCheck.IsBGT ("soa") or GameCheck.IsBGT ("tob")
	if newGame and not Spellbook.HasSorcererBook (MyChar):
		for spellType, levels in (IE_SPELL_TYPE_WIZARD, 9), (IE_SPELL_TYPE_PRIEST, 7):
			Books += [(spellType, level) for level in range (levels) if SpellsToSelect (spellType, level) > 0]

	if not Books:
		GemRB.SetNextScript ("GUICG6")
		return

	SpellsWindow = GemRB.LoadWindow (7, "GUICG")
	CharGenCommon.PositionCharGenWin (SpellsWindow)

	DoneButton = SpellsWindow.GetControl (0)
	DoneButton.SetText (11973)
	DoneButton.MakeDefault ()
	DoneButton.OnPress (DonePress)

	CancelButton = SpellsWindow.GetControl (29)
	CancelButton.SetText (13727)
	CancelButton.MakeEscape ()
	CancelButton.OnPress (CancelPress)

	PickButton = SpellsWindow.GetControl (30)
	PickButton.SetText (34210)
	PickButton.SetState (IE_GUI_BUTTON_DISABLED)

	SpellsWindow.CreateScrollBar (SCROLLBAR_ID, {'x' : 325, 'y' : 42, 'w' : 16, 'h' : 252})

	OpenBook ()
	SpellsWindow.Focus ()
	return

def CountSlots (spellType, level):
	"""Returns the number of spell slots at the start of the game."""

	slots = GemRB.GetMemorizableSpellsCount (MyChar, spellType, level, 0)
	# paladins and rangers get no bonus spells for wisdom (B254)
	noBonus = GUICommon.GetClassRowName (MyChar) in ("PALADIN", "RANGER")
	if slots > 0 and spellType == IE_SPELL_TYPE_PRIEST and not noBonus:
		# the core adds the bonus for wisdom after the character generation
		BonusTable = GemRB.LoadTable ("mxsplwis")
		slots += BonusTable.GetValue (str(GemRB.GetPlayerStat (MyChar, IE_WIS)), str(level + 1), GTV_INT)
	return slots

def SpellsToSelect (spellType, level):
	return min (CountSlots (spellType, level), GemRB.GetKnownSpellsCount (MyChar, spellType, level))

def OpenBook ():
	"""Shows the first page of Books."""

	global Selected

	Selected = []
	spellType, level = Books[0]

	Title = SpellsWindow.GetControl (0x10000000)
	if Title:
		Title.SetText (17189 if spellType == IE_SPELL_TYPE_WIZARD else 17224)
	GemRB.SetToken ("number", str(SpellsToSelect (spellType, level)))
	SpellsWindow.GetControl (27).SetText (17253)

	extraCount = GemRB.GetKnownSpellsCount (MyChar, spellType, level) - BUTTON_COUNT
	extraRows = max (0, GUICommon.ceildiv (extraCount, BUTTONS_IN_ROW))
	GemRB.SetVar ("SpellTopIndex", 0)
	ScrollBar = SpellsWindow.GetControl (SCROLLBAR_ID)
	ScrollBar.OnChange (ShowSpells)
	ScrollBar.SetVarAssoc ("SpellTopIndex", 0, 0, extraRows)
	ScrollBar.SetVisible (extraRows > 0)

	ShowSpells ()
	return

def ShowSpells ():
	spellType, level = Books[0]
	known = GemRB.GetKnownSpellsCount (MyChar, spellType, level)
	top = GemRB.GetVar ("SpellTopIndex") * BUTTONS_IN_ROW

	for i in range (BUTTON_COUNT):
		SpellButton = SpellsWindow.GetControl (i + FIRST_BUTTON)
		index = top + i
		if index >= known:
			SpellButton.SetState (IE_GUI_BUTTON_DISABLED)
			SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_SET)
			SpellButton.SetTooltip ("")
			SpellButton.OnPress (None)
			continue

		resRef = GemRB.GetKnownSpell (MyChar, spellType, level, index)["SpellResRef"]
		SpellButton.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)
		SpellButton.SetFlags (IE_GUI_BUTTON_PICTURE, OP_OR)
		SpellButton.SetSprites ("GUIBTBUT", 0, 0,1,2,3)
		SpellButton.SetSpellIcon (resRef, 1)
		SpellButton.SetTooltip (GemRB.GetSpell (resRef, 1)["SpellName"])
		SpellButton.SetValue (index)
		SpellButton.OnPress (SpellPress)
		SpellButton.SetState (IE_GUI_BUTTON_SELECTED if index in Selected else IE_GUI_BUTTON_ENABLED)

	pointsLeft = SpellsToSelect (spellType, level) - len (Selected)
	SpellsWindow.GetControl (0x1000001b).SetText (str(pointsLeft))
	SpellsWindow.GetControl (0).SetDisabled (pointsLeft > 0)
	return

def SpellPress (btn):
	"""Selects a spell or removes the selection."""

	spellType, level = Books[0]
	index = btn.Value
	resRef = GemRB.GetKnownSpell (MyChar, spellType, level, index)["SpellResRef"]
	SpellsWindow.GetControl (27).SetText (GemRB.GetSpell (resRef, 1)["SpellDesc"])

	if index in Selected:
		Selected.remove (index)
	elif len (Selected) < SpellsToSelect (spellType, level):
		Selected.append (index)
	ShowSpells ()
	return

def DonePress ():
	spellType, level = Books.pop (0)
	# the core refuses a spell without a slot: add the bonus slots for a moment
	slots = GemRB.GetMemorizableSpellsCount (MyChar, spellType, level, 0)
	GemRB.SetMemorizableSpellsCount (MyChar, CountSlots (spellType, level), spellType, level)
	for index in Selected:
		GemRB.MemorizeSpell (MyChar, spellType, level, index, 1)
	GemRB.SetMemorizableSpellsCount (MyChar, slots, spellType, level)

	if Books:
		OpenBook ()
		return
	SpellsWindow.Close ()
	GemRB.SetNextScript ("GUICG6")
	return

def CancelPress ():
	Books.clear ()
	SpellsWindow.Close ()
	# this script also removes the known and the memorized spells
	GemRB.SetNextScript ("CharGen6")
	return
