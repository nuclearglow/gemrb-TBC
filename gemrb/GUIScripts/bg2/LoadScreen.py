# SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# LoadScreen.py - display Loading screen

###################################################

import re

import GemRB
import GameCheck
import KeyActions
from GUIDefines import *

# "Press the 'Q' key to Quick Save the game."
QUICK_SAVE_HINT = 60843

# The key in the hint. Each language has its own text: 'Q', "q", Q with Chinese or Japanese text next to it,
# or a different letter between quotation marks.
LATIN = "A-Za-z\u00c0-\u024f"
QUOTES = "'\"`\u00ab\u00bb\u2018-\u201f\u2039\u203a\u300c-\u300f"
LETTER = r"[^\W\d_]"
HINT_KEY = re.compile ("|".join ((
	"(?<![%s])[Qq\uff31\uff51](?![%s])" % (LATIN, LATIN),
	"(?<=[%s])%s(?=[%s])" % (QUOTES, LETTER, QUOTES),
	"(?<=\u00ab\\s)%s(?=\\s\u00bb)" % LETTER)))

def SetLoadScreen ():
	return

def GetHint (Table, Row):
	"""The text of a hint. The quick save hint names the key of the player.
	The player has no key, or the text has no key: the next hint of the table."""
	HintStr = Table.GetValue (Row, 0)
	if HintStr != QUICK_SAVE_HINT or not KeyActions.Active:
		return GemRB.GetString (HintStr)
	Key = next ((KeyActions.KeyName (key) for key in KeyActions.Keys["QUICK_SAVE"] if key), None)
	Found = 0
	if Key:
		Hint, Found = HINT_KEY.subn (lambda match: Key, GemRB.GetString (HintStr))
	if not Found:
		return GemRB.GetString (Table.GetValue (Row + 1, 0))
	return Hint

def StartLoadScreen ():
	LoadScreen = GemRB.LoadWindow (0, "guils")
	LoadScreen.AddAlias("LOADWIN")

	if GameCheck.HasTOB():
		Table = GemRB.LoadTable ("loadh25")
	else:
		Table = GemRB.LoadTable ("loadhint")
	tmp = Table.GetRowCount ()
	tmp = GemRB.Roll (1, tmp-1, 0)
	HintStr = GetHint (Table, tmp)

	Bar = LoadScreen.GetControl (0)
	Bar.AddAlias("LOAD_PROG")
	Bar.SetVarAssoc ("Progress", 0)
	Bar.OnEndReached (lambda: EndLoadScreen(HintStr))

	# original has no load screen, just use own simple one instead
	if GameCheck.IsBGEE():
		return

	Middle = LoadScreen.GetControl (3)
	Progress = GemRB.GetVar ("Progress")

	if not GameCheck.IsBG2Demo () and not GameCheck.IsBG2EE ():
		LoadPic = GemRB.GetGameString (STR_LOADMOS)
		if LoadPic == "":
			#the addition of 1 is not an error, bg2 loadpic resrefs are GTRSK002-GTRSK006
			LoadPic = "GTRSK00"+str(GemRB.Roll(1,5,1) )
		Middle.SetPicture (LoadPic)
	elif not GameCheck.IsBG2EE ():
		# During loading, this fn is called at 0% and 70%, so take advantage of that
		#   and display the "quiet" frame first and the "flaming" frame the second time.
		#   It would be even better to display the phases inbetween as well; however,
		#   the bg2demo does not either, even though the frames are there.
		if Progress:
			Middle.SetBAM ("COADCNTR", 1, 0)
		else:
			Middle.SetBAM ("COADCNTR", 0, 0)

	Label = LoadScreen.GetControl (2)
	Label.SetText(HintStr)

	LoadScreen.ShowModal(MODAL_SHADOW_NONE)

def EndLoadScreen (HintStr):
	TMessageTA = GemRB.GetView("MsgSys", 0)
	TMessageTA.Append("[p][color=f1f28d]" + HintStr + "[/color][/p]\n")

	LoadScreen = GemRB.GetView ("LOADWIN")
	if GameCheck.IsBG2Demo():
		Middle = LoadScreen.GetControl (3)
		Middle.SetBAM ("COADCNTR", 1, 0)

	LoadScreen.OnClose (lambda win: GemRB.GamePause(0, 0))
	GemRB.SetTimer(LoadScreen.Close, 500, 0)
	return


