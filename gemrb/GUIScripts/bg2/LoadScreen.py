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

# The hints that name a key: the key in the English text, and the action of the key.
KEY_HINTS = {
	60843: ("Q", "QUICK_SAVE"), # "Press the 'Q' key to Quick Save the game."
	60844: ("H", "HIDE_INTERFACE"), # "You may use the "H" key to hide all of your interface panels."
	38700: ("Tab", "SHOW_HIT_POINTS"), # "While your cursor is over a monster, you can press tab to look at ..."
	38854: ("Tab", "SHOW_HIT_POINTS"), # "You can press tab while on the main screen and ..."
}

LATIN = "A-Za-z\u00c0-\u024f"
QUOTES = "'\"`\u00ab\u00bb\u2018-\u201f\u2039\u203a\u300c-\u300f"
ANY_LETTER = r"[^\W\d_]"
# Tab, TAB, the long name (tabulator, tabulation), the full-width form, and the Japanese name
TAB = "(?<![%s])(?i:tab(?:ula[%s]*|ul\u00e1[%s]*)?)(?![%s])|\uff34(?:\uff21\uff22|\uff41\uff42)|\u30bf\u30d6" % ((LATIN,) * 4)

def SetLoadScreen ():
	return

def HintKey (Letter):
	"""The pattern of the key in a hint. Each language has its own text: 'Q', "q", Q with Chinese or Japanese
	text next to it, or a different letter between quotation marks."""
	if Letter == "Tab":
		return TAB
	FullWidth = "".join (chr (ord (c) + 0xfee0) for c in (Letter, Letter.lower ()))
	return "|".join ((
		"(?<![%s])[%s%s%s](?![%s])" % (LATIN, Letter, Letter.lower (), FullWidth, LATIN),
		"(?<=[%s])%s(?=[%s])" % (QUOTES, ANY_LETTER, QUOTES),
		"(?<=\u00ab\\s)%s(?=\\s\u00bb)" % ANY_LETTER))

def GetHint (Table, Row):
	"""The text of a hint. A hint about a key names the key of the player.
	The player has no key, or the text has no key: the next hint of the table."""
	HintStr = Table.GetValue (Row, 0)
	if HintStr not in KEY_HINTS or not KeyActions.Active:
		return GemRB.GetString (HintStr)
	Letter, Action = KEY_HINTS[HintStr]
	Key = next ((KeyActions.KeyName (key) for key in KeyActions.Keys[Action] if key), None)
	Found = 0
	if Key:
		Hint, Found = re.subn (HintKey (Letter), lambda match: Key, GemRB.GetString (HintStr))
	if not Found:
		return GetHint (Table, Row + 1)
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


