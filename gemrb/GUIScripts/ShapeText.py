# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# ShapeText.py - bgturn: the descriptions of the shape change abilities of a druid, of the spells Polymorph Self and Shapechange, and of Slayer Change.
# The game data has the text of a different spell or no text for these abilities.

import GameCheck
import GemRB

T = GemRB.Translate

NO_SPELLS = T (5016)
NATURAL = T (5017)

NO_MAGE_SPELLS = T (5018)
MAGIC_WEAPON = 5019

def Describe (change, strength, dexterity, constitution, lines, end):
	stats = [T (5000, strength), T (5001, dexterity), T (5002, constitution)]
	return "\n".join ([change, ""] + stats + list (lines) + ["", end])

def Shape (change, strength, dexterity, constitution, *lines):
	return Describe (change, strength, dexterity, constitution, lines, NO_SPELLS)

def MageShape (change, strength, dexterity, constitution, *lines):
	return Describe (change, strength, dexterity, constitution, lines, NO_MAGE_SPELLS)

Texts = {
	"SPCL611": Shape (T (5020), "18/00", 12, 18, T (5003, 3), T (5004, "1D6")),
	"SPCL612": Shape (T (5021), "18", 17, 17, T (5003, 2), T (5004, "1D8"), T (5005, 100), T (5006, 50)),
	"SPCL613": Shape (T (5022), "18/00", 12, 18, T (5003, 3), T (5004, "1D4")),
	"SPCL632": Shape (T (5023), "16", 16, 9, T (5024), T (5025)),
	"SPCL633": Shape (T (5026), "16", 17, 16, T (5003, 2), T (5027)),
	"SPCL634": Shape (T (5028), "18/75", 19, 15, T (5003, 1), T (5004, "1D8"), T (5007, 50)),
	"SPCL643": Shape (T (5029), "19", 16, 15, T (5003, 2), T (5004, "1D6"), T (5008, 20)),
	"SPCL644": Shape (T (5030), "21", 20, 25, T (5003, 3), T (5004, "1D6"), T (5008, 40),
		T (5009, 50)),
	"SPIN122": NATURAL,
	"SPIN123": NATURAL,
	"SPIN124": NATURAL,
	"SPINHUM": NATURAL,
	# Polymorph Self, and the cloak CLCK27. The weapons of these shapes give Haste.
	"SPWI490": NATURAL,
	"SPWI491": NATURAL,
	"SPWI493": MageShape (T (5031), "17", 17, 12, T (5010, 2), T (5032), T (5033)),
	"SPWI494": MageShape (T (5034), "18/00", 9, 18, T (5010, 1), T (5004, "4D6"), T (5035)),
	"SPWI495": MageShape (T (5036), "16", 16, 9, T (5010, 4), T (5024), T (5025)),
	"SPWI496": MageShape (T (5037), "14", 9, 9, T (5010, 1), T (5038),
		T (5008, 100), T (5005, 50), T (5006, 100), T (5011, 30), T (5012, 60),
		T (5013, 100), T (5014, 85), T (5039)),
	"SPWI497": MageShape (T (5040), "18/00", 12, 18, T (5010, 3), T (5004, "1D6"), T (5041)),
	"SPWI498": MageShape (T (5042), "18/00", 12, 18, T (5010, 3), T (5004, "1D6"), T (5041)),
	"SPWI499": MageShape (T (5043), "15", 18, 13, T (5010, 3), T (5004, "1D8"), T (5005, 100), T (5006, 50), T (5044)),
	# Shapechange
	"SPIN151": NATURAL,
	"SPIN152": MageShape (T (5045), "10", 10, 9, T (5003, 4), T (5046),
		T (5047)),
	"SPIN153": MageShape (T (5048), "24", 9, 9, T (5003, 1), T (5004, "4D10"), T (5008, 100), T (5007, 125), T (5005, 100),
		T (5006, 100), T (5015, 100), T (5011, 20), T (5012, 20), T (5013, 20), T (5014, 20)),
	"SPIN154": MageShape (T (5049), "18", 20, 9, T (5003, 3), T (5004, "2D6"), T (5050)),
	"SPIN155": MageShape (T (5051), "19", 19, 16, T (5003, 3), T (5004, "1D12"), T (5007, 50), T (5005, 50),
		T (5006, 50), T (5015, 50), T (5052), T (MAGIC_WEAPON, 2)),
	"SPIN156": MageShape (T (5053), "9", 9, 9, T (5003, 1), T (5054), T (5007, 100), T (MAGIC_WEAPON, 3)),
	"SPIN157": MageShape (T (5055), "19", 9, 9, T (5003, 1), T (5004, "4D8"), T (MAGIC_WEAPON, 3)),
	"SPIN974": T (5056),
	# Slayer Change: a dialog asks the player, then the experience of the character selects the form.
	"SPIN822": Describe (T (5057), "25", 25, 18, [T (5003, 4), T (5058), T (5008, 40), T (5059),
		T (5060)],
		T (5061)),
	"SPIN718": T (5062),
}

def GetDescription (spell):
	"""The description of a spell: a text, or the number of a text of the game. The classic games keep their texts."""
	if GameCheck.HasBGT ():
		return Texts.get (spell["SpellResRef"].upper (), spell["SpellDesc"])
	return spell["SpellDesc"]
