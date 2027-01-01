# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# ShapeText.py - bgturn: the descriptions of the shape change abilities of a druid, of the spells Polymorph Self and Shapechange, and of Slayer Change.
# The game data has the text of a different spell or no text for these abilities.

import GameCheck

NO_SPELLS = "The druid cannot cast spells in this shape. To change back, use the special ability Shapeshifts Natural Form."
NATURAL = "The character changes back to the natural form. All effects of the shape end."

NO_MAGE_SPELLS = "The character cannot cast spells in this shape. To change back, use the special ability Shapeshifts Natural Form."
MAGIC_WEAPON = "Only weapons with an enchantment of +%d or higher can hurt the character."

def Describe (who, shape, strength, dexterity, constitution, lines, end):
	stats = ["Strength: " + strength, "Dexterity: %d" % dexterity, "Constitution: %d" % constitution]
	return "\n".join (["%s changes into %s." % (who, shape), ""] + stats + list (lines) + ["", end])

def Shape (animal, strength, dexterity, constitution, *lines):
	return Describe ("The druid", "a " + animal, strength, dexterity, constitution, lines, NO_SPELLS)

def MageShape (creature, strength, dexterity, constitution, *lines):
	return Describe ("The character", creature, strength, dexterity, constitution, lines, NO_MAGE_SPELLS)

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
	# Polymorph Self, and the cloak CLCK27. The weapons of these shapes give Haste.
	"SPWI490": NATURAL,
	"SPWI491": NATURAL,
	"SPWI493": MageShape ("a flind", "17", 17, 12, "Attacks per round without Haste: 2", "Damage: 1D10+1 and 1 fire damage", "The flind is hasted. It holds a halberd with an enchantment of +3."),
	"SPWI494": MageShape ("an ogre", "18/00", 9, 18, "Attacks per round without Haste: 1", "Damage: 4D6", "The ogre is hasted."),
	"SPWI495": MageShape ("a giant spider", "16", 16, 9, "Attacks per round without Haste: 4", "Damage: 1D4 and poison", "The spider is hasted. Webs do not stop it."),
	"SPWI496": MageShape ("a mustard jelly", "14", 9, 9, "Attacks per round without Haste: 1", "Damage: 1D6. A hit slows a target that fails a saving throw.",
		"Magic resistance: 100%", "Cold resistance: 50%", "Electrical resistance: 100%", "Slashing resistance: 30%", "Crushing resistance: 60%",
		"Piercing resistance: 100%", "Missile resistance: 85%", "The jelly is hasted."),
	"SPWI497": MageShape ("a brown bear", "18/00", 12, 18, "Attacks per round without Haste: 3", "Damage: 1D6", "The bear is hasted."),
	"SPWI498": MageShape ("a black bear", "18/00", 12, 18, "Attacks per round without Haste: 3", "Damage: 1D6", "The bear is hasted."),
	"SPWI499": MageShape ("a wolf", "15", 18, 13, "Attacks per round without Haste: 3", "Damage: 1D8", "Cold resistance: 100%", "Electrical resistance: 50%", "The wolf is hasted."),
	# Shapechange
	"SPIN151": NATURAL,
	"SPIN152": MageShape ("a mind flayer", "10", 10, 9, "Attacks per round: 4", "Damage: 1D2. Each hit decreases the Intelligence of the target by 5 for 5 rounds.",
		"The character also gets the special ability Psionic Blast."),
	"SPIN153": MageShape ("an iron golem", "24", 9, 9, "Attacks per round: 1", "Damage: 4D10", "Magic resistance: 100%", "Fire resistance: 125%", "Cold resistance: 100%",
		"Electrical resistance: 100%", "Acid resistance: 100%", "Slashing resistance: 20%", "Crushing resistance: 20%", "Piercing resistance: 20%", "Missile resistance: 20%"),
	"SPIN154": MageShape ("a giant troll", "18", 20, 9, "Attacks per round: 3", "Damage: 2D6", "The troll regenerates hit points. Hold, sleep and stun effects do not work on it."),
	"SPIN155": MageShape ("a greater wolfwere", "19", 19, 16, "Attacks per round: 3", "Damage: 1D12", "Fire resistance: 50%", "Cold resistance: 50%",
		"Electrical resistance: 50%", "Acid resistance: 50%", "The wolfwere regenerates hit points quickly.", MAGIC_WEAPON % 2),
	"SPIN156": MageShape ("a fire elemental", "9", 9, 9, "Attacks per round: 1", "Damage: 3D8 and 1D6 fire damage", "Fire resistance: 100%", MAGIC_WEAPON % 3),
	"SPIN157": MageShape ("an earth elemental", "19", 9, 9, "Attacks per round: 1", "Damage: 4D8", MAGIC_WEAPON % 3),
	"SPIN974": "The mind flayer stuns the target and the enemies near it for 10 rounds. A successful saving throw against spells prevents this.",
	# Slayer Change: a dialog asks the player, then the experience of the character selects the form.
	"SPIN822": Describe ("The character", "the Slayer", "25", 25, 18, ["Attacks per round: 4", "Damage: 1D8 and 2 cold damage", "Magic resistance: 40%", "Hit points: 100 more",
		"Charm, confusion, fear, sleep, stun, level drain and imprisonment do not work on the Slayer."],
		"A character with 2000000 experience points or more becomes a stronger Slayer.\n\n"
		"The change decreases the reputation of the party. The character cannot cast spells in this shape.\n\n"
		"The character can go berserk. The chance increases with each round.\n\n"
		"After 4 rounds or more, the shape starts to hurt the character. After 8 rounds or more, it kills the character. To change back before that, use the special ability End Slayer Change."),
	"SPIN718": "The character changes back from the Slayer to the natural form. All effects of the Slayer end.",
}

def GetDescription (spell):
	"""The description of a spell: a text, or the number of a text of the game. The classic games keep their texts."""
	if GameCheck.HasBGT ():
		return Texts.get (spell["SpellResRef"].upper (), spell["SpellDesc"])
	return spell["SpellDesc"]
