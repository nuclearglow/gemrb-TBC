# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

#character generation - alignment; next abilities (GUICG 0)
import GemRB
import CharGenCommon
import CommonTables
from ie_stats import IE_STREXTRA

def OnLoad():
	MyChar = GemRB.GetVar ("Slot")
	AbilityCount = CommonTables.Ability.GetRowCount ()
	
	# set all our abilities to zero, GUICG4 keeps the roll
	GemRB.SetPlayerStat (MyChar, IE_STREXTRA, 0)
	for i in range(AbilityCount):
		StatID = CommonTables.Ability.GetValue (i, 3, GTV_INT)
		GemRB.SetPlayerStat (MyChar, StatID, 0)

	CharGenCommon.DisplayOverview (5)

	return
