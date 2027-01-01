# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# ShapeText.py - bgturn: the descriptions of the shape change abilities of a druid, and of the natural form ability of Polymorph Self.
# The game data has the text of Barkskin or no text for these abilities.

import GameCheck

NO_SPELLS = "The druid cannot cast spells in this shape. To change back, use the special ability Shapeshifts Natural Form."
NATURAL = "The character changes back to the natural form. All effects of the shape end."

def Shape (animal, strength, dexterity, constitution, *lines):
	stats = ["Strength: " + strength, "Dexterity: %d" % dexterity, "Constitution: %d" % constitution]
	return "\n".join (["The druid changes into a %s." % animal, ""] + stats + list (lines) + ["", NO_SPELLS])

Texts = {
	"SPCL611": Shape ("brown bear", "18/00", 12, 18, "Attacks per round: 3", "Damage: 1D6"),
	"SPCL612": Shape ("wolf", "18", 17, 17, "Attacks per round: 2", "Damage: 1D8", "Cold resistance: 100%", "Electrical resistance: 50%"),
	"SPCL613": Shape ("black bear", "18/00", 12, 18, "Attacks per round: 3", "Damage: 1D4"),
	"SPCL632": Shape ("giant spider", "16", 16, 9, "Damage: 1D4 and poison", "The spider is hasted. Webs do not stop it."),
	"SPCL633": Shape ("baby wyvern", "16", 17, 16, "Attacks per round: 2", "Damage: 1D8 and poison"),
	"SPCL634": Shape ("fire salamander", "18/75", 19, 15, "Attacks per round: 1", "Damage: 1D8", "Fire resistance: 50%"),
	"SPCL643": Shape ("werewolf", "19", 16, 15, "Attacks per round: 2", "Damage: 1D6", "Magic resistance: 20%"),
	"SPCL644": Shape ("greater werewolf", "21", 20, 25, "Attacks per round: 3", "Damage: 1D6", "Magic resistance: 40%",
		"Resistance to fire, cold, electricity and acid: 50%"),
	"SPIN122": NATURAL,
	"SPIN123": NATURAL,
	"SPIN124": NATURAL,
	"SPINHUM": NATURAL,
	# Polymorph Self, and the cloak CLCK27
	"SPWI490": NATURAL,
	"SPWI491": NATURAL,
}

def GetDescription (spell):
	"""The description of a spell: a text, or the number of a text of the game. The classic games keep their texts."""
	if GameCheck.HasBGT ():
		return Texts.get (spell["SpellResRef"].upper (), spell["SpellDesc"])
	return spell["SpellDesc"]
