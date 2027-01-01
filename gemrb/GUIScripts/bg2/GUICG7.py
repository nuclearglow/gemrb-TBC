# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# character generation, mage spells (GUICG7)

import GemRB
import GameCheck
import GUICommon
import CommonTables
import LUSpellSelection
import Spellbook
from GUIDefines import *
from ie_stats import *

def GetSchool (Slot):
	"""Returns the kit value of the mage school, 0x4000 for a character with no school."""

	KitTable = GemRB.LoadTable ("magesch")
	KitIndex = GUICommon.GetKitIndex (Slot)
	if not KitIndex:
		return 0x4000

	if GameCheck.IsAnyEE ():
		KitRowName = CommonTables.KitList.GetRowName (KitIndex)
		KitValue = CommonTables.KitList.GetValue (KitRowName, "KITIDS")
	else:
		KitValue = KitTable.GetValue (KitIndex - 21, 3)

	# bards have kits too
	if KitValue == -1:
		KitValue = 0x4000 # we only need it for the spells, so this is ok
	return KitValue

def OnLoad():
	Slot = GemRB.GetVar ("Slot")
	Class = GemRB.GetPlayerStat (Slot, IE_CLASS)
	ClassName = GUICommon.GetClassRowName (Class, "class")
	TableName = CommonTables.ClassSkills.GetValue(ClassName, "MAGESPELL")

	# make sure we have a correct table
	if TableName == "*":
		GemRB.SetNextScript("GUICG7Memorize")
		return

	KitValue = GetSchool (Slot)

	# dragon disciples have their own table for the -1 spells per level penalty
	# however as kits they're treated as specialists, so get +1, therefore the table has -2
	# currently all such kits get treated the same way, since the table is not in kitlist.2da
	if Spellbook.IsSorcererKit (Slot):
		TableName = "MXSPLDD"

	# open up the spell selection window
	# remember, it is pc, table, level, diff, kit, chargen
	IsMulti = GUICommon.IsMultiClassed (Slot, 1)
	Level = GemRB.GetPlayerStat (Slot, IE_LEVEL)
	if IsMulti[0]>1:
		# the classes can have different levels: use the level of the mage class
		LevelStats = [IE_LEVEL, IE_LEVEL2, IE_LEVEL3]
		for i in range (IsMulti[0]):
			ClassName = GUICommon.GetClassRowName (IsMulti[i + 1], "class")
			if CommonTables.ClassSkills.GetValue (ClassName, "MAGESPELL", GTV_STR) != "*":
				Level = GemRB.GetPlayerStat (Slot, LevelStats[i])
				break

	LUSpellSelection.OpenSpellsWindow (Slot, TableName, Level, Level, KitValue, 1)

	return
