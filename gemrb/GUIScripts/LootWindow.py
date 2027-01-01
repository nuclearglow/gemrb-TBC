# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# LootWindow.py - bgturn: one window for all loot in a circle on the ground.
# LootCircle.cpp opens it. Left: the bodies and the items. Right: the party.

import functools

import GemRB
import GameCheck
import InventoryCommon
from GUIClasses import Scrollable
from GUIDefines import *
from ie_stats import *
from ie_slots import SLOT_INVENTORY, SLOT_QUIVER

COLUMNS = 10 # the most slots in one line of the loot
SLOT = 42 # pixels
PC_ROW = 88
FACE = (38, 60)
STEP = 66 # pixels for one step of the mouse wheel, the height of a row with one line
GOLD = "MISC07"
GHOST = 0.45 # the strength of an item that is only a preview

def RGBA (r, g, b, a = 255):
	return { 'r' : r, 'g' : g, 'b' : b, 'a' : a }

LIGHT = RGBA (222, 222, 222)
YELLOW = RGBA (255, 204, 104)
DIM = RGBA (140, 132, 120)
HELP = RGBA (248, 220, 196)
RED = RGBA (255, 120, 90)
TITLE = RGBA (200, 210, 225)
BLACK = RGBA (0, 0, 0)
PLUS = RGBA (150, 255, 120)
WARNING = RGBA (255, 150, 120)
SIDES = (YELLOW, RED, RGBA (110, 230, 150), RGBA (120, 220, 235)) # items, enemy, friend, neutral
SIDE_NAMES = (("Enemy", "Enemies"), ("Friend", "Friends"), ("Neutral", "Neutrals"))

FAR = "%s is too far away"
ILL = "%s is in no condition to loot"

Loot = None # the open window

# Keeps the pictures: to make one takes much longer than to show it.
Kept = functools.lru_cache (maxsize = None)

# --- the look of the window ---

def Frame (source, part, place, edges, light = 1.0):
	return (source, part, place, edges, light)

def Fill (place, r, g, b, a = 255):
	return ((r, g, b, a), None, place, None, 1.0)

def Border (x, y, w, h, *color):
	return [Fill ((x, y, w, 1), *color), Fill ((x, y + h - 1, w, 1), *color), Fill ((x, y + 1, 1, h - 2), *color), Fill ((x + w - 1, y + 1, 1, h - 2), *color)]

def WindowParts (w, h):
	if GameCheck.IsBG1 ():
		# grey stone, with the plate of the title
		plate = min (w - 40, 420)
		return [
			Frame ("GOPSNDB", (0, 0, 350, 250), (0, 0, w, h - 8), (8, 8, 8, 0)),
			Frame ("GOPSNDB", (0, 392, 350, 8), (0, h - 8, w, 8), (8, 0, 8, 8)),
			Frame ("INVENTOR", (12, 12, 252, 58), ((w - plate) // 2, 2, plate, 58), (50, 10, 50, 10)),
		]
	return [
		Frame ("GMPWMSG8", (300, 12, 190, 70), (6, 74, w - 12, h - 80), (40, 20, 40, 20)),
		Frame ("INVENTOR", (0, 0, 512, 76), (0, 0, w, 76), (135, 40, 135, 30)),
		Frame ("INVENTOR", (0, 400, 8, 80), (0, 76, 8, h - 76), (0, 10, 0, 7)),
		Frame ("INVENTOR", (502, 260, 10, 220), (w - 10, 76, 10, h - 76), (0, 10, 0, 7)),
		Frame ("INVENTOR", (100, 473, 60, 7), (8, h - 7, w - 18, 7), (10, 3, 10, 3)),
	]

def PartyParts (x, y, w, h):
	"""The background of the party: the background of the backpack without a seam, for each size. The edges are darker."""
	shade = []
	for i in range (28):
		alpha = int (110 * (1 - i / 28) ** 3) + 1
		for place in ((x, y + i, w, 1), (x, y + h - 1 - i, w, 1), (x + i, y, 1, h), (x + w - 1 - i, y, 1, h)):
			shade.append (Fill (place, 0, 0, 0, alpha))
	if GameCheck.IsBG1 ():
		return [Frame ("INVENTOR", (75, 386, 135, 78), (x, y, w, h), (20, 96, 52))] + shade
	# the plain leather everywhere, and the lower edge with the cracks one time, as in the inventory
	return [Frame ("INVENTOR", (300, 398, 192, 73), (x, y, w, h), (18, 110, 48)), Frame ("INVENTOR", (10, 396, 486, 77), (x, y + h - 77, 486, 77), (10,))] + shade

@Kept
def RowPicture (w, h, state):
	"""The background of one character. A groove divides it from the next one. state: 0 usual, 1 selected, 2 can not loot"""
	parts = []
	if state == 1:
		parts = [Fill ((0, 0, w, h), 60, 200, 80, 46)] + Border (0, 0, w, h, 90, 230, 110, 190) + Border (1, 1, w - 2, h - 2, 60, 200, 80, 80)
		return GemRB.ComposeSprite (w, h, parts)
	if state == 2:
		parts = [Fill ((0, 0, w, h - 2), 0, 0, 0, 120)]
	return GemRB.ComposeSprite (w, h, parts + [Fill ((0, h - 2, w, 1), 0, 0, 0, 150), Fill ((0, h - 1, w, 1), 190, 160, 110, 60)])

@Kept
def GlowPicture (w, h, stays = False, taken = True):
	"""Golden and transparent, for a slot or for the gold. stays: the red edge of an item that does not fit"""
	parts = []
	if taken:
		parts = [Fill ((0, 0, w, h), 255, 192, 40, 66)]
		for i, alpha in enumerate ((235, 140, 80, 44, 20)):
			parts += Border (i, i, w - 2 * i, h - 2 * i, 255, 214, 96, alpha)
	if stays:
		for i, alpha in enumerate ((255, 200)):
			parts += Border (i, i, w - 2 * i, h - 2 * i, 235, 50, 30, alpha)
	return GemRB.ComposeSprite (w, h, parts)

def GoldBox (x, bottom):
	"""The rectangle of the number in GoldParts"""
	return (x + 66, bottom - 26, 72, 26) if GameCheck.IsBG1 () else (x + 68, bottom - 25, 70, 25)

# The outline of the coin pile of GMPWMSG8 at (502, 34): (x, y, width) of each row. Without it, the stone around
# the coins shows as a box on the window.
COINS = (
	(45, 5, 1), (41, 6, 9), (40, 7, 11), (39, 8, 11), (39, 9, 11), (39, 10, 10), (28, 11, 7), (37, 11, 11),
	(26, 12, 22), (53, 12, 1), (20, 13, 2), (25, 13, 23), (49, 13, 6), (17, 14, 41), (14, 15, 44), (11, 16, 47),
	(9, 17, 48), (9, 18, 48), (10, 19, 48), (11, 20, 46), (12, 21, 30), (47, 21, 11), (17, 22, 4), (25, 22, 17),
	(48, 22, 10), (27, 23, 14), (48, 23, 9), (31, 24, 9), (49, 24, 8), (51, 25, 6),
)

@Kept
def GoldPicture ():
	"""The gold as in the inventory window: the coins, and the number at the right. 138 x 28 pixels"""
	if GameCheck.IsBG1 ():
		parts = [Frame ("INVENTOR", (357, 78, 62, 28), (0, 0, 62, 28), (4,)), Frame ("INVENTOR", (425, 80, 72, 26), GoldBox (0, 28), (3, 3, 3, 3))]
	else:
		parts = [Frame ("GMPWMSG8", (502 + x, 34 + y, w, 1), (x, y, w, 1), None) for x, y, w in COINS]
		parts.append (Frame ("GMPWMSG8", (502, 63, 70, 25), GoldBox (0, 28), (3, 3, 3, 3)))
	return GemRB.ComposeSprite (138, 28, parts)

def GoldParts (x, bottom):
	return [Frame (GoldPicture (), None, (x, bottom - 28, 138, 28), ())]

@Kept
def GhostPicture (ref):
	"""A faint item for a slot of a backpack. None: only the edge"""
	size = SLOT - 2
	parts = []
	# GetSprite gives the large picture of the mouse pointer for many items
	icon = ref and GemRB.GetItemPicture (ref, SLOT)
	if icon:
		parts = [Frame (icon, None, (0, 0, size, size), ())]
	return GemRB.ComposeSprite (size, size, parts + Border (0, 0, size, size, 255, 214, 96, 130), GHOST)

def Panel (x, y, w, h):
	if GameCheck.IsBG1 ():
		return Frame ("GOPSNDSB", (10, 255, 332, 86), (x, y, w, h), (4, 4, 4, 4))
	return Frame ("GUISTROB", (16, 104, 164, 123), (x, y, w, h), (9, 9, 9, 9))

@Kept
def ButtonPicture (w, h, light = 1.0):
	if GameCheck.IsBG1 ():
		source = GemRB.GetSprite ("GUIOPTC", -1, 0, 0)
		return GemRB.ComposeSprite (w, h, [Frame (source, None, (0, 0, w, h), (10, 8, 10, 8), light)])
	source = GemRB.GetSprite ("GUBOTC", -1, 1, 0)
	return GemRB.ComposeSprite (w, h, [Frame (source, None, (0, 0, w, h), (14, 8, 14, 8), light)])

def SackPicture ():
	"""The sign of the row Items"""
	source = GemRB.GetSprite ("CONTSACK", -1, 0, 0)
	part = (12, 0, 56, 70) if GameCheck.IsBG1 () else (18, 2, 47, 62)
	h = 34 * part[3] // part[2]
	return [Fill ((2, 2) + FACE, 30, 25, 18), (source, part, (4, 2 + (FACE[1] - h) // 2, 34, h), None, 1.0)]

def FacePicture (parts, edge):
	"""A small portrait with its edge"""
	w, h = FACE
	return GemRB.ComposeSprite (w + 4, h + 4, [Fill ((0, 0, w + 4, h + 4), 20, 16, 10)] + parts + Border (1, 1, w + 2, h + 2, *edge))

@Kept
def PersonFaces (ref, pc):
	"""The portrait of a character: usual, selected, not able to loot. ref: the name of the portrait"""
	portrait = GemRB.GetPlayerPortrait (pc, 1)["Sprite"] or GemRB.GetSprite ("NOPORTSM")
	place = (2, 2) + FACE
	part, dark = [[(portrait, None, place, None, light)] if portrait else [] for light in (1.0, 0.4)]
	return [FacePicture (part, (120, 100, 66)), FacePicture (part, (40, 255, 40)), FacePicture (dark, (70, 64, 54))]

@Kept
def NotePicture (w, h, alpha):
	"""A dark plate for a text"""
	return GemRB.ComposeSprite (w, h, [Fill ((0, 0, w, h), 12, 10, 8, alpha)] + Border (0, 0, w, h, 140, 120, 80))

@functools.lru_cache (maxsize = 1)
def BackPicture (w, h, panels, party, gold):
	"""The window without its controls. panels, party: places, gold: the place of GoldParts"""
	parts = WindowParts (w, h) + [Panel (*place) for place in panels[:2]] + PartyParts (*party) + [Panel (*place) for place in panels[2:]]
	return GemRB.ComposeSprite (w, h, parts + GoldParts (*gold))

def Layout (W, H, people):
	"""The size of the window for this screen"""
	h = min (694, H)
	panel = h - 148
	bar = 16 if 18 + people * PC_ROW > panel else 0 # the party needs a scroll bar
	cols = min (COLUMNS, (W - 128 - 632 - bar) // SLOT)
	margin = 14
	if cols < 4:
		cols = 4
		margin = 14 - bar // 2
	w = 2 * margin + 10 + 90 + SLOT * cols + 504 + bar
	return { 'w' : w, 'h' : h, 'x' : (W - w) // 2, 'y' : (H - h) // 2, 'panel' : panel, 'bar' : bar, 'cols' : cols, 'margin' : margin }

# --- items ---

def IsUnknown (slot, item):
	return not slot["Flags"] & IE_INV_ITEM_IDENTIFIED and item["LoreToID"] > 0

def GetWeight (slot, number = None):
	"""The weight of the stack in a slot, or of a number of its items. The same as Inventory::CalculateWeight"""
	item = GemRB.GetItem (slot["ItemResRef"])
	if number is None:
		number = slot["Usages0"]
	return item["Weight"] * (number if item["MaxStackAmount"] and number else 1)

def IsAmmunition (slot):
	"""Arrows, bolts and bullets: all that itemtype.2da allows in a quiver slot. Thrown weapons are weapons there"""
	return GemRB.CanUseItemType (SLOT_QUIVER, slot["ItemResRef"]) != 0

def IsValuable (slot):
	"""Gold, ammunition, quest items, items that are not identified, and items of the set value in gold for each pound"""
	item = GemRB.GetItem (slot["ItemResRef"])
	if slot["ItemResRef"].upper () == GOLD or slot["Flags"] & IE_INV_ITEM_CRITICAL or IsUnknown (slot, item) or IsAmmunition (slot):
		return True
	price = item["Price"]
	weight = item["Weight"]
	return price > 0 and (weight <= 0 or price >= weight * GetRatio ())

def IsLoot (slot):
	return True

NOTHING = { IsLoot: "There is no loot.", IsValuable: "There are no valuables here." }

def GetRatio ():
	return min (50, max (1, GemRB.GetVar ("Loot Valuables Ratio") or 5))

STAYS = (("too heavy", "%d too heavy"), ("no free slot", "%d without a free slot"), ("only a part fits", "%d only in part"))

def StayText (results):
	"""Tells how many items stay on the ground and why"""
	left = [result for result in results if result[0] < 2]
	if not left:
		return ""
	part = sum (state for state, _ in left)
	heavy = sum (state == 0 and reason == 2 for state, reason in left)
	reasons = [(n, one, more) for n, (one, more) in zip ((heavy, len (left) - part - heavy, part), STAYS) if n]
	why = reasons[0][1] if len (reasons) == 1 else ", ".join ([more % n for n, _, more in reasons])
	return "%s here: %s." % (Count (len (left), "item stays", "items stay"), why)

def GetRadius ():
	return min (20, max (5, GemRB.GetVar ("Loot Circle Radius") or 10))

def Count (n, one, more):
	return "%d %s" % (n, one if n == 1 else more)

def Summary (rows):
	"""6 Enemies, 1 Friend, 1 Neutral have 36 Items, 13 Items on the ground"""
	bodies = [sum (row["Bodies"][i] for row in rows) for i in range (3)]
	have = sum (len (row["Items"]) for row in rows if row["Side"])
	ground = sum (len (row["Items"]) for row in rows if not row["Side"])
	onGround = Count (ground, "Item", "Items") + " on the ground"
	who = [Count (n, *names) for n, names in zip (bodies, SIDE_NAMES) if n]
	if not who:
		return onGround
	text = "%s %s %s" % (", ".join (who), "has" if sum (bodies) == 1 else "have", Count (have, "Item", "Items"))
	return text + (", " + onGround if ground else "")

# --- the window ---

class LootRow:
	"""The controls of one row on the left. They stay, and show a different body when a row goes away."""

	def __init__ (self, loot):
		self.loot = loot
		self.face = loot.AddButton (loot.List, (0, 0, FACE[0] + 4, FACE[1] + 4))
		self.face.SetAction (lambda: loot.PutOnGround (), IE_ACT_DRAG_DROP_DST)
		self.name = loot.AddLabel (loot.List, (0, 0, SLOT * loot.cols, 16), "STONESML", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE)
		self.slots = []
		self.shown = {}
		self.pile = None

	def Place (self, view, x, y):
		if self.shown.get (view.ID) != (x, y):
			view.SetPos (x, y)
			view.SetVisible (True)
			self.shown[view.ID] = (x, y)

	def Hide (self, view):
		if self.shown.get (view.ID, 0) is not None:
			view.SetVisible (False)
			view.SetPos (0, 0)
			self.shown[view.ID] = None

	def Clear (self):
		for view in [self.face, self.name] + [slot.button for slot in self.slots]:
			self.Hide (view)
		for slot in self.slots:
			slot.item = None

	def Show (self, y, row):
		"""Shows the loot of a body at this height. Gives the height of the row."""
		loot = self.loot
		items = row["Items"]
		if "Hole" in row:
			items = items[:row["Hole"]] + [None] + items[row["Hole"]:]
		cols = loot.cols
		lines = max (1, -(-len (items) // cols))
		self.Place (self.face, 3, y - 2)
		self.Place (self.name, 51, y)
		if self.pile != (row["Pile"], row["Side"]):
			self.pile = (row["Pile"], row["Side"])
			self.face.SetPicture (loot.GetFace (row))
			self.name.SetColor (SIDES[row["Side"]])
		more = sum (row["Bodies"]) - 1
		text = row["Name"] + (" +%d" % more if more > 0 else "")
		self.name.SetText (GemRB.FitText (text, "STONESML", SLOT * loot.cols, 1))
		while len (self.slots) < lines * cols:
			self.slots.append (ItemSlot (loot, loot.List))
		for i, slot in enumerate (self.slots):
			if i < lines * cols:
				self.Place (slot.button, 51 + i % cols * SLOT, y + 18 + i // cols * SLOT)
				slot.Show (items[i] if i < len (items) else None, loot.pc)
			else:
				self.Hide (slot.button)
				slot.item = None
		return 24 + SLOT * lines

class ItemSlot:
	def __init__ (self, loot, parent, pc = 0, pos = (0, 0)):
		"""pc: the character with this backpack, 0: a slot of the loot"""
		self.loot = loot
		self.pc = pc
		self.number = None # the slot of the backpack
		self.item = None
		self.shown = 0
		self.glow = None
		self.ghost = None
		self.place = None
		self.button = button = loot.AddButton (parent, pos + (SLOT, SLOT))
		button.SetSprites ("STONSLOT", 0, 0, 0, 0, 0)
		button.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)
		button.OnMouseEnter (lambda: loot.ShowTip (self))
		button.OnMouseLeave (lambda: loot.HideTip (self))
		button.OnRightPress (lambda: loot.ShowInfo (self.item))
		button.OnPress (lambda: loot.PickUp (self))
		button.SetAction (lambda: loot.PutDown (self), IE_ACT_DRAG_DROP_DST)

	def Show (self, item, pc):
		shown = (pc, item["ItemResRef"], item["Usages0"], item["Flags"]) if item else None
		self.item = item
		if shown == self.shown:
			return
		self.shown = shown
		InventoryCommon.UpdateInventorySlot (pc, self.button, item, "container")
		self.button.SetTooltip ("")

	def Mark (self, result):
		"""The preview of a button: golden if the button takes the item, a red edge if the item or a part of it stays. None: no mark"""
		if not result:
			if self.glow:
				self.glow.SetVisible (False)
			return
		loot = self.loot
		if not self.glow:
			self.glow = loot.AddView (loot.List, IE_GUI_VIEW, { 'x' : 0, 'y' : 0, 'w' : SLOT - 2, 'h' : SLOT - 2 })
			self.glow.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		x, y = self.button.GetPos ()
		self.glow.SetPos (x + 1, y + 1)
		self.glow.SetBackground (loot.glows[result[0]])
		self.glow.SetVisible (True)

	def Ghost (self, place):
		"""A faint item that a click puts here. place: (item, number in the stack, added). None: no ghost"""
		if place == self.place:
			return
		self.place = place
		if self.ghost:
			GemRB.RemoveView (self.ghost, True)
			self.ghost = None
		if not place:
			return
		loot = self.loot
		ref, number, added = place
		x, y = self.button.GetPos ()
		self.ghost = ghost = loot.AddView (loot.Party, IE_GUI_VIEW, { 'x' : x + 1, 'y' : y + 1, 'w' : SLOT - 2, 'h' : SLOT - 2 })
		ghost.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		# a stack that is there now gets more: only the edge and the new part
		ghost.SetBackground (GhostPicture (None if self.item else ref))
		if self.item:
			label = ghost.CreateLabel (loot.NewID (), 2, 1, SLOT - 6, 12, "NORMAL", "+%d" % added, IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
			label.SetColor (PLUS)
		elif GemRB.GetItem (ref)["MaxStackAmount"] > 1:
			label = ghost.CreateLabel (loot.NewID (), 2, SLOT - 14, SLOT - 6, 12, "NUMBER", str (number), IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_BOTTOM | IE_FONT_SINGLE_LINE)

class PartyRow:
	def __init__ (self, loot, pc, y):
		self.loot = loot
		self.pc = pc
		self.name = GemRB.GetPlayerName (pc, 0)
		view = loot.Party
		press = lambda: loot.Select (pc)
		self.back = loot.AddButton (view, (0, y - 2, 486, PC_ROW))
		self.back.OnPress (press)
		if pc < 10:
			# the global keys of the portraits do nothing while this window is open
			self.back.SetKey ("MEMBER_%d" % pc, chr (ord ('0') + pc))
		self.face = loot.AddButton (view, (3, y + 10, FACE[0] + 4, FACE[1] + 4))
		self.face.OnPress (press)
		self.label = loot.AddLabel (view, (48, y, 98, 26), "NORMAL", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
		self.label.SetText (GemRB.FitText (self.name, "NORMAL", 94, 2))
		self.bag = loot.AddButton (view, (68, y + 23, 58, 61))
		self.bag.SetPicture (GemRB.GetSprite ("CONTBACK", -1, 0, 0))
		self.bag.OnPress (press)
		self.load = loot.AddLabel (view, (52, y + 27, 60, 10), "NUMBER", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.limit = loot.AddLabel (view, (85, y + 73, 56, 10), "NUMBER", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.loadPlus = loot.AddLabel (view, (47, y + 38, 60, 14), "NORMAL", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.loadPlus.SetColor (PLUS)
		self.slots = [ItemSlot (loot, view, pc, (147 + i % 8 * SLOT, y + i // 8 * SLOT)) for i in range (16)]
		self.why = loot.AddButton (view, (151, y + 27, 328, 30))
		self.why.SetFont ("NORMAL")
		self.why.SetColor (HELP)
		self.why.SetBackground (NotePicture (328, 30, 215))
		self.faces = PersonFaces (GemRB.GetPlayerPortrait (pc, 1)["ResRef"], pc)
		self.Update ()

	def Update (self):
		loot = self.loot
		state = GemRB.GetLootState (self.pc, *loot.centre)
		self.able = state == 0
		selected = self.able and loot.pc == self.pc
		self.back.SetBackground (loot.backs[1 if selected else 0 if self.able else 2])
		self.face.SetPicture (self.faces[1 if selected else 0 if self.able else 2])
		self.label.SetColor (DIM if not self.able else YELLOW if selected else LIGHT)
		self.ShowLoad ()

		identify = GemRB.GetVar ("GUIEnhancements") & GE_TRY_IDENTIFY_ON_TRANSFER
		slots = GemRB.GetSlots (self.pc, SLOT_INVENTORY, 0)
		self.places = dict (zip (slots, self.slots))
		for i, slot in enumerate (self.slots):
			slot.number = slots[i] if i < len (slots) else None
			item = GemRB.GetSlotItem (self.pc, slots[i]) if i < len (slots) else None
			if item:
				InventoryCommon.TryAutoIdentification (self.pc, GemRB.GetItem (item["ItemResRef"]), slots[i], item, identify)
			slot.Show (item, self.pc)
			slot.button.SetDisabled (not self.able)
		for view in (self.face, self.bag, self.back):
			view.SetDisabled (not self.able)
		self.why.SetVisible (not self.able)
		if not self.able:
			self.why.SetText ((FAR if state == 1 else ILL) % self.name)

	def ShowLoad (self, new = None):
		"""Shows the weight with the colours of the inventory window. new: the weight after a click"""
		now = GemRB.GetPlayerStat (self.pc, IE_ENCUMBRANCE)
		load = now if new is None else new
		limit = GemRB.GetMaxEncumbrance (self.pc)
		self.load.SetText (InventoryCommon.WeightText (load))
		self.load.SetFont ("NUMBER3" if load > limit else "NUMBER2" if load > limit * 0.8 else "NUMBER")
		self.limit.SetText (InventoryCommon.WeightText (limit))
		self.loadPlus.SetText ("+%d" % (load - now) if load > now else "")

class LootWindow:
	def __init__ (self, centre):
		self.centre = centre
		self.nextID = 0
		self.front = {}
		self.faces = {}
		self.rows = []
		self.end = None
		self.tip = None
		self.tipSlot = None
		self.hover = None # the button below the mouse: the function that tells if it takes an item
		# the item on the pointer
		self.origin = None # the slot that it left empty: (character or 0, pile, slot)
		self.gap = None # the same slot in the list: (row, position in the row, content of the row)
		self.swaps = [] # the slots where it changed places with a different item
		self.loads = {} # the weights before
		self.glows = [GlowPicture (SLOT - 2, SLOT - 2, state < 2, state > 0) for state in range (3)]
		self.backs = [RowPicture (486, PC_ROW, state) for state in range (3)]
		party = range (1, GemRB.GetPartySize () + 1)
		able = [pc for pc in party if GemRB.GetLootState (pc, *centre) == 0]
		chosen = [pc for pc in able if GemRB.GameIsPCSelected (pc)]
		self.pc = (chosen or able or [1])[0]

		self.pause = GemRB.GamePause (3, 1)
		GemRB.GamePause (1, 3)
		size = Layout (GemRB.GetSystemVariable (SV_WIDTH), GemRB.GetSystemVariable (SV_HEIGHT), len (party))
		self.cols = cols = size["cols"]
		w = size["w"]
		h = size["h"]
		self.size = (w, h)
		self.panel = panel = size["panel"]
		self.Window = Window = GemRB.CreateView (900, IE_GUI_WINDOW, { 'x' : size["x"], 'y' : size["y"], 'w' : w, 'h' : h })
		Window.AddAlias ("WIN_LOOT")
		Window.SetFlags (WF_BORDERLESS | WF_ALPHA_CHANNEL, OP_OR)
		Window.OnClose (lambda: self.Closed ())
		x = size["margin"]
		lw = 90 + SLOT * cols
		rx = x + lw + 10
		rw = 504 + size["bar"]
		panels = [(x, 80, lw, panel), (rx, 80, rw, panel)]
		bw = 168 if w >= 1000 else 132
		bx = w - x - 3 * bw - 12 # the first button
		gx = bx - 148 # the gold
		if GameCheck.IsBG1 ():
			# text is hard to read on the stone
			panels += [((w - 680) // 2, 59, 680, 20), (x, h - 62, gx - x - 4, 55)]
		Window.SetBackground (BackPicture (w, h, tuple (panels), (rx + 9, 89, rw - 18, panel - 18), (gx, h - 17)))

		center = IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE
		label = self.AddLabel (Window, (0, 14 if GameCheck.IsBG1 () else 7, w, 28), "REALMS", center)
		label.SetColor (TITLE)
		label.SetText ("LOOT" if GameCheck.IsBG1 () else "Loot")
		self.Subtitle = self.AddLabel (Window, (90, 58 if GameCheck.IsBG1 () else 45, w - 180, 20), "STONESML", center)
		self.Subtitle.SetColor (LIGHT)

		self.List = self.AddView (Window, IE_GUI_SCROLLVIEW, { 'x' : x + 9, 'y' : 89, 'w' : lw - 18, 'h' : panel - 18 }, (STEP,))
		# behind the rows
		self.Ground = self.AddButton (self.List, (0, 0, lw - 18, panel - 18))
		self.Ground.SetAction (lambda: self.PutOnGround (), IE_ACT_DRAG_DROP_DST)
		self.Party = self.AddView (Window, IE_GUI_SCROLLVIEW, { 'x' : rx + 9, 'y' : 89, 'w' : rw - 18, 'h' : panel - 18 }, (PC_ROW,))
		self.people = [PartyRow (self, pc, 2 + i * PC_ROW) for i, pc in enumerate (party)]

		self.pictures = [ButtonPicture (bw, 36, light) for light in (1.0, 1.35, 0.6)]
		buttons = (("Take All", IsLoot, lambda: self.TakeMany (IsLoot)), ("Take Valuables", IsValuable, lambda: self.TakeMany (IsValuable)), ("Close", None, lambda: self.Close ()))
		for i, (text, wanted, press) in enumerate (buttons):
			button = self.AddButton (Window, (bx + i * (bw + 6), h - 53, bw, 36))
			self.SetUpButton (button, text, wanted)
			button.OnPress (press)
		button.SetAction (lambda: self.Close (), IE_ACT_DRAG_DROP_DST)
		button.MakeEscape ()

		box = GoldBox (gx, h - 17)
		self.goldGlow = self.AddView (Window, IE_GUI_VIEW, dict (zip ("xywh", box)))
		self.goldGlow.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		self.goldGlow.SetBackground (GlowPicture (box[2], box[3]))
		self.Gold = self.AddLabel (Window, box, "NORMAL", center)
		self.GoldPlus = self.AddLabel (Window, (box[0], h - 63, box[2], 14), "NORMAL", center)
		self.GoldPlus.SetColor (PLUS)

		# tells who gets items if the party list does not show them
		self.hidden = [self.AddView (Window, IE_GUI_VIEW, { 'x' : rx + 9, 'y' : y, 'w' : 486, 'h' : 18 }) for y in (74, 67 + panel)]
		self.hiddenText = []
		for view in self.hidden:
			view.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
			view.SetBackground (NotePicture (486, 18, 225))
			view.SetVisible (False)
			label = view.CreateLabel (self.NewID (), 4, 1, 478, 16, "NORMAL", "", center)
			label.SetColor (YELLOW)
			self.hiddenText.append (label)

		self.message = (x + 6, h - 61, gx - x - 14, 54)
		align = IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP
		self.Message = self.AddLabel (Window, self.message, "NORMAL", align)
		self.Message.SetColor (HELP)
		self.Warning = self.AddLabel (Window, self.message, "NORMAL", align)
		self.Warning.SetColor (WARNING)
		self.Update ()
		self.ShowSelected ()
		Window.ShowModal (MODAL_SHADOW_GRAY)

	# --- controls ---

	def NewID (self):
		self.nextID += 1
		return self.nextID

	def AddView (self, parent, kind, frame, *args):
		# not CreateSubview: it removes the reference of a view that is not a control
		view = GemRB.CreateView (0x4c000000 + self.NewID (), kind, frame, *args)
		parent.AddSubview (view, self.front.get (parent.ID))
		if kind == IE_GUI_SCROLLVIEW:
			self.front[parent.ID] = view
		return view

	def InFront (self, parent, control):
		"""A new control is behind the other controls. Puts it in front."""
		parent.AddSubview (control, self.front.get (parent.ID))
		self.front[parent.ID] = control
		return control

	def AddButton (self, parent, place):
		button = self.InFront (parent, parent.CreateButton (self.NewID (), *place))
		button.SetFlags (IE_GUI_BUTTON_NO_IMAGE | IE_GUI_BUTTON_PICTURE, OP_SET)
		return button

	def AddLabel (self, parent, place, font, align):
		return self.InFront (parent, parent.CreateLabel (self.NewID (), *place, font, "", align))

	def SetUpButton (self, button, text, wanted):
		def Show (hot):
			button.SetBackground (self.pictures[1 if hot else 0])
			button.SetColor (YELLOW if hot else LIGHT)
		def Hover (hot):
			Show (hot)
			if wanted:
				self.hover = wanted if hot else None
				self.ShowPreview ()
		button.SetFont ("STONESML")
		button.SetText (text)
		button.OnMouseEnter (lambda: Hover (True))
		button.OnMouseLeave (lambda: Hover (False))
		Show (False)

	def GetFace (self, row):
		key = row["Pile"] if row["Side"] else 0
		if key not in self.faces:
			if key:
				picture = GemRB.GetLootPicture (row["Pile"], *FACE)
				parts = [(picture, None, (2, 2) + FACE, None, 1.0)] if picture else SackPicture ()
			else:
				parts = SackPicture ()
			self.faces[key] = FacePicture (parts, (120, 100, 66))
		return self.faces[key]

	# --- content ---

	def GetRows (self):
		"""The rows of the list. All items without a body are in the first row."""
		rows = []
		ground = None
		for row in GemRB.GetLoot (*self.centre, GetRadius ()):
			for item in row["Items"]:
				item["Pile"] = row["Pile"]
			if row["Side"]:
				rows.append (row)
			elif ground:
				ground["Items"] += row["Items"]
			else:
				ground = row
				ground["Name"] = "Items"
				rows.append (row)
		if self.gap:
			# the slot of the item on the pointer stays, also if the row has no more items
			at, position, old = self.gap
			row = next ((row for row in rows if row["Side"] == old["Side"] and (row["Pile"] == old["Pile"] or not row["Side"])), None)
			if not row:
				row = dict (old, Items = [])
				rows.insert (at, row)
			row["Hole"] = position
		return rows

	def Update (self):
		"""Shows the loot and the party after a change. Closes the window if there is no loot."""
		self.HideTip (None)
		rows = self.GetRows ()
		if not rows:
			self.Close ()
			return False
		self.content = rows
		self.Subtitle.SetText (Summary (rows))
		self.count = sum (len (row["Items"]) for row in rows)
		y = 3
		for i, row in enumerate (rows):
			if i == len (self.rows):
				self.rows.append (LootRow (self))
			y += self.rows[i].Show (y, row)
		for row in self.rows[len (rows):]:
			row.Clear ()
		# the last view gives the height of the list
		if self.end != y:
			self.end = y
			old = getattr (self, "EndView", None)
			self.EndView = self.AddView (self.List, IE_GUI_VIEW, { 'x' : 0, 'y' : y, 'w' : 1, 'h' : 1 })
			if old:
				GemRB.RemoveView (old, True)
			self.Ground.SetSize (self.List.GetFrame ()["w"], max (y, self.panel - 18))
			Scrollable.Scroll (self.List, 0, 0, True)
		for person in self.people:
			person.Update ()
		self.ShowPreview ()
		return True

	def SetMessage (self, text, warning = "", more = ()):
		"""The text and below it the red warning. There is space for four lines. more: sentences that show only if they fit"""
		x, y, w, h = self.message
		fit = lambda text, lines: GemRB.FitText (text, "NORMAL", w, lines).split ("\n") if text else []
		red = fit (warning, 3)
		lines = fit (text, 4 - len (red))
		for sentence in more:
			longer = fit (text + " " + sentence, 0)
			if len (longer) + len (red) <= 4:
				text += " " + sentence
				lines = longer
		y += (h - 13 * (len (lines) + len (red))) // 2
		self.Message.SetFrame ({ 'x' : x, 'y' : y, 'w' : w, 'h' : 13 * len (lines) + 2 })
		self.Message.SetText ("\n".join (lines))
		self.Warning.SetFrame ({ 'x' : x, 'y' : y + 13 * len (lines), 'w' : w, 'h' : 13 * len (red) + 2 })
		self.Warning.SetText ("\n".join (red))

	def ShowPreview (self):
		"""Shows what a click on the button below the mouse takes, or nothing"""
		marks = {}
		places = []
		gold = 0
		text = warning = ""
		more = []
		weights = {}
		if self.hover and not GemRB.IsDraggingItem ():
			items, plan = self.Take (self.hover, True)
			marks = dict (zip (items, plan["Results"]))
			gold = plan["Gold"]
			if GemRB.GetVar ("Loot Distribution Preview"):
				places = plan["Places"]
			full = sum (state == 2 for state, _ in plan["Results"])
			warning = StayText (plan["Results"])
			weights = plan["Weights"]
			if not items:
				text = NOTHING[self.hover]
			elif full == self.count:
				text = "Takes all items (%d)." % full
			else:
				text = "Takes %d of %s." % (full, Count (self.count, "item", "items"))
			if plan["Passed"]:
				more.append (("%d is too heavy for %s: another one takes it." if plan["Passed"] == 1 else "%d are too heavy for %s: others take them.") % (plan["Passed"], self.GetName ()))
			if self.hover == IsValuable:
				text += " Limit: %d gold per lb." % GetRatio ()
				more.append ("Always gold, ammunition, quest items and unidentified items.")
		for row in self.rows:
			for slot in row.slots:
				slot.Mark (slot.item and marks.get ((slot.item["Pile"], slot.item["Slot"])))
		self.goldGlow.SetVisible (gold > 0)
		self.Gold.SetText (str (GemRB.GameGetPartyGold () + gold))
		self.Gold.SetColor (PLUS if gold else YELLOW)
		self.ShowGhosts (places)
		for person in self.people:
			person.ShowLoad (weights.get (person.pc))
		self.GoldPlus.SetText ("+%d" % gold if gold else "")
		self.SetMessage (text, warning, more)

	def ShowGhosts (self, places):
		"""Shows the items in the slots of the backpacks that will get them"""
		places = { (pc, slot): place for pc, slot, *place in places }
		hidden = ([], [])
		for person in self.people:
			count = [0, 0]
			for number, slot in person.places.items ():
				place = places.get ((person.pc, number))
				slot.Ghost (place)
				y = slot.button.GetWindowPos ()[1] + SLOT // 2
				if place and y < 89:
					count[0] += 1
				elif place and y > 71 + self.panel:
					count[1] += 1
			for i in (0, 1):
				if count[i]:
					hidden[i].append ("%s (%s)" % (person.name, Count (count[i], "slot", "slots")))
		for view, label, names, where in zip (self.hidden, self.hiddenText, hidden, ("Above", "Below")):
			view.SetVisible (len (names) > 0)
			if names:
				label.SetText (GemRB.FitText ("%s: %s" % (where, ", ".join (names)), "NORMAL", 470, 1))

	def GetName (self, pc = None):
		return self.people[(pc or self.pc) - 1].name

	def Select (self, pc):
		if self.people[pc - 1].able:
			self.pc = pc
			if self.Update ():
				self.ShowSelected ()

	def ShowSelected (self):
		"""Scrolls the party to the selected character"""
		y = self.people[self.pc - 1].back.GetWindowPos ()[1]
		top = 87
		bottom = 71 + self.panel
		if y < top:
			Scrollable.Scroll (self.Party, 0, top - y, True)
		elif y + PC_ROW > bottom:
			Scrollable.Scroll (self.Party, 0, bottom - y - PC_ROW, True)
		# other slots are visible now
		self.ShowPreview ()

	def ShowTip (self, slot):
		item = slot.item
		if not item:
			self.HideTip (None)
			return
		self.tipSlot = slot
		data = GemRB.GetItem (item["ItemResRef"])
		known = not IsUnknown (item, data)
		name = data["ItemNameIdentified"] if known and data["ItemNameIdentified"] != -1 else data["ItemName"]
		number = max (1, item["Usages0"]) if data["MaxStackAmount"] > 1 else 1
		weight = data["Weight"] * number
		if item["ItemResRef"].upper () == GOLD:
			value = "%d gold for the party" % number
		else:
			value = ("%d gold, " % (data["Price"] * number) if known else "Not identified, ") + "%d lb" % weight
		lines = [(GemRB.GetString (name), LIGHT), (value, HELP)]
		width = max (GemRB.GetTextWidth (text, "NORMAL") for text, _ in lines) + 18
		height = 13 * len (lines) + 10
		x, y = slot.button.GetWindowPos ()
		# above the slot: the mouse covers the place below it
		x = max (4, min (x + 4, self.size[0] - width - 4))
		y = y - height - 2 if y > height + 4 else y + 46
		picture = GemRB.ComposeSprite (width, height, [Fill ((0, 0, width, height), 12, 10, 8, 225)] + Border (0, 0, width, height, 140, 120, 80))
		if self.tip:
			GemRB.RemoveView (self.tip, True)
		self.tip = tip = self.AddView (self.Window, IE_GUI_VIEW, { 'x' : x, 'y' : y, 'w' : width, 'h' : height })
		tip.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		tip.SetBackground (picture)
		for i, (text, color) in enumerate (lines):
			label = tip.CreateLabel (self.NewID (), 9, 5 + i * 13, width - 10, 13, "NORMAL", text, IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE)
			label.SetColor (color)

	def HideTip (self, slot):
		if slot and slot != self.tipSlot:
			return
		self.tipSlot = None
		if self.tip:
			GemRB.RemoveView (self.tip, True)
			self.tip = None

	def ShowInfo (self, item):
		if not item:
			return
		self.HideTip (None)
		InventoryCommon.DisplayItem (item, True)
		# nobody has the item in the hand: no button Identify
		window = GemRB.GetView ("GUIINV", 5)
		button = window.GetControl (8) if window else None
		if button:
			button.SetText ("")
			button.SetState (IE_GUI_BUTTON_LOCKED)
			button.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_SET)
			button.OnPress (None)

	# --- take ---

	def PickUp (self, slot):
		"""A click on a slot with no item on the pointer. Gold goes to the party at once."""
		item = slot.item
		if GemRB.IsDraggingItem ():
			return
		if not item:
			if slot.pc:
				self.Select (slot.pc)
			return
		if not self.people[(slot.pc or self.pc) - 1].able:
			return
		self.Forget ()
		self.loads = { person.pc: GemRB.GetPlayerStat (person.pc, IE_ENCUMBRANCE) for person in self.people }
		if slot.pc:
			self.origin = (slot.pc, 0, slot.number)
			GemRB.DragItem (slot.pc, slot.number, item["ItemResRef"])
		else:
			self.origin = (0, item["Pile"], item["Slot"])
			self.gap = next ((n, i, row) for n, row in enumerate (self.content) for i, other in enumerate (row["Items"]) if other is item)
			GemRB.DragLoot (item["Pile"], item["Slot"])
		if not GemRB.IsDraggingItem ():
			self.Forget ()
		if self.Update () and slot.pc and not self.origin:
			self.SetMessage ("", "This item cannot leave the backpack of %s." % self.GetName (slot.pc))

	def PutDown (self, slot):
		"""A click on a slot with an item on the pointer"""
		item = slot.item
		if not slot.pc and not item:
			self.PutOnGround ()
			return
		if slot.pc and slot.number is None:
			return
		held = GemRB.GetSlotItem (0, 0)
		most = GemRB.GetItem (held["ItemResRef"])["MaxStackAmount"]
		number = held["Usages0"]
		stack = item and most > 1 and held["Flags"] & IE_INV_ITEM_STACKED and item["ItemResRef"].upper () == held["ItemResRef"].upper ()
		if stack:
			number = min (number, most - item["Usages0"])
			if number <= 0:
				self.SetMessage ("", "This stack is full.")
				return
		if slot.pc:
			load = GemRB.GetPlayerStat (slot.pc, IE_ENCUMBRANCE) + GetWeight (held, number)
			if item and not stack:
				load -= GetWeight (item)
			# a character with too much weight can move the own items
			if load > max (GemRB.GetMaxEncumbrance (slot.pc), self.loads.get (slot.pc, 0)):
				self.SetMessage ("", "This item is too heavy for %s." % self.GetName (slot.pc))
				return
		place = (slot.pc, 0, slot.number) if slot.pc else (0, item["Pile"], item["Slot"])
		result = self.Exchange (place)
		if not GemRB.IsDraggingItem ():
			self.Forget ()
		elif result == 3:
			self.swaps.append (place)
		if self.Update () and not result:
			self.SetMessage ("", "These items cannot change places.")

	def PutOnGround (self):
		"""A click on the loot with an item on the pointer"""
		if GemRB.IsDraggingItem ():
			self.DropOnGround ()
			self.Forget ()
			self.Update ()

	def DropOnGround (self):
		GemRB.DropLoot (GemRB.GetLootGround (*self.centre, GetRadius ()), 0xffff, 0)

	def Exchange (self, place):
		"""Puts the item from the pointer into a slot. An item of the slot goes to the pointer. Gives the result of DropDraggedItem"""
		pc, pile, slot = place
		if pc:
			return GemRB.DropDraggedItem (pc, slot, 1)
		return GemRB.DropLoot (pile, slot, 1)

	def PutBack (self):
		"""The item on the pointer goes back to its last place. Each item that has this place now also goes one step back."""
		for place in reversed (self.swaps):
			if self.Exchange (place) != 3:
				break
		pc, pile, slot = self.origin
		if pc:
			GemRB.DropDraggedItem (pc, slot, 1)
		else:
			GemRB.DropLoot (pile, slot, 0)
		if GemRB.IsDraggingItem ():
			self.DropOnGround ()
		self.Forget ()

	def Forget (self):
		"""There is no item on the pointer"""
		if self.origin and self.origin[1]:
			GemRB.CleanLoot (self.origin[1])
		self.origin = None
		self.gap = None
		self.swaps = []

	def Take (self, wanted, preview):
		"""Takes the items for a button. Each item goes to the first character who has space. The order starts with the selected one.
		preview: only tell what a click does"""
		people = [person.pc for person in self.people if person.able]
		if self.pc in people:
			start = people.index (self.pc)
			people = people[start:] + people[:start]
		items = [(row["Pile"], item["Slot"]) for row in GemRB.GetLoot (*self.centre, GetRadius ()) for item in row["Items"] if wanted (item)]
		return items, GemRB.TakeLoots (people, items, preview)

	def TakeMany (self, wanted):
		if GemRB.IsDraggingItem ():
			return
		items, result = self.Take (wanted, False)
		last = result["Last"]
		if last:
			self.pc = last
		if not self.Update ():
			return
		self.ShowSelected ()
		warning = StayText (result["Results"])
		if warning:
			self.SetMessage ("%s is the last one that got an item." % self.GetName () if last else "", warning)
		elif not items:
			self.SetMessage (NOTHING[wanted])

	def Close (self):
		if self.Window:
			window = self.Window
			self.Window = None
			window.Close ()

	def Closed (self):
		global Loot
		self.Window = None
		Loot = None
		if GemRB.IsDraggingItem () and self.origin:
			self.PutBack ()
		GemRB.GamePause (self.pause, 3)

def OpenLootWindow (x, y):
	"""Opens the window for the loot around this point of the map."""
	global Loot
	if Loot:
		return
	Loot = LootWindow ((x, y))
