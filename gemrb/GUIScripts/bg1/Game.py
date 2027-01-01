# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

###################################################

import GemRB
import GameCheck
import GUICommon
import MessageWindow
from ie_restype import RES_2DA

def EnterGame():
	GemRB.GameSetPartySize (GameCheck.MAX_PARTY_SIZE)
	GemRB.GameSetProtagonistMode(1)
	GUICommon.SetSaveDir ()

	MessageWindow.OnLoad()

	# only a new game shows the message, a load does not
	if GemRB.GetVar ("NewGame"):
		GemRB.SetVar ("NewGame", 0)
		GemRB.SetTimedEvent (ShowStartingGold, 1)

# the party has the starting gold already: reset it, so that the second call adds it with a message
def ShowStartingGold():
	Gold = GemRB.GameGetPartyGold ()
	GemRB.GameSetPartyGold (0)
	GemRB.GameSetPartyGold (Gold, 1)

#upgrade savegame to next version
#this is not necessary if TotSC was already installed before starting the game
def GameExpansion():
	if GameCheck.HasTOTSC ():
		#reload world map if it doesn't have AR1000
		GemRB.UpdateWorldMap("WORLDMAP", "AR1000")
