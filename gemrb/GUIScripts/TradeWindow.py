# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# TradeWindow.py - bgturn: the store window with all goods and the backpacks of the full party.
# It opens over the window "buy and sell" of GUISTORE.py. The other parts of a store stay in GUISTORE.py.
# Left: the goods, You buy and You sell. Right: the party with the open bags. No item changes its owner before Trade.

import functools
import itertools

import GemRB
import GameCheck
import GUISTORE
import InventoryCommon
import LootWindow as Loot
from GUIClasses import Scrollable
from GUIDefines import *
from ie_stats import *
from ie_slots import SLOT_INVENTORY, SLOT_ALL
from ie_sounds import DEF_SOLD

SLOT = Loot.SLOT
ROW = 43 # one line of the goods
Fill, Border, Frame = Loot.Fill, Loot.Border, Loot.Frame
CENTER = IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE
LEFT = IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE
RIGHT = IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE
WHITE = Loot.RGBA (255, 255, 255)
GREEN = Loot.RGBA (120, 235, 120)
MOST = 99 # of goods without a limit

T = GemRB.Translate

# each kind of goods with the number of its text
TABS = { "All": 6500, "Melee": 6501, "Ranged": 6502, "Armor": 6503, "Clothing": 6504, "Jewelry": 6505, "Potions": 6506, "Scrolls": 6507, "Wands": 6508, "Other": 6509 }
# item types of the ITM files
TAB_TYPES = {
	"Armor": (2, 7, 12, 41, 47, 49, 53),
	"Clothing": (3, 4, 6, 32),
	"Jewelry": (1, 10, 34),
	"Potions": (9,),
	"Scrolls": (11,),
	"Wands": (35,),
	"Ranged": (5, 14, 15, 18, 24, 27, 31),
}
WEAPONS = (16, 17, 19, 20, 21, 22, 23, 25, 26, 28, 29, 30, 44, 57)
STRIP_TIPS = 7 # the actions of a store
MESSAGE = 76 # the smallest width of the message left of the gold: "You lack 1234 gold" in two lines

Window = None # the open TradeWindow or IdentifyWindow
# What a screen had when a different part of the store opened, by its action. Done removes it.
Saved = {}
# Numbers of the controls. They never repeat: the scroll bar keeps its number after the window closes.
IDS = itertools.count (0x200000)

def Active ():
	"""Tells if the setting and the screen allow this window"""
	import GUIOPTSettings
	if not GUIOPTSettings.Active () or GemRB.GetVar ("Enhanced Trading") == 0:
		return False
	return GemRB.GetSystemVariable (SV_WIDTH) >= 1024 and GemRB.GetSystemVariable (SV_HEIGHT) >= 720

def Open (action = 0):
	"""action: 0 buy and sell, 1 identify"""
	global Window
	if Window or not Active () or GUISTORE.Inventory or GUISTORE.Store["StoreType"] > 3:
		return
	Window = SCREENS[action] ()

def Close ():
	"""The store closes: nothing stays, a trade that was not confirmed does not occur"""
	Saved.clear ()
	if Window:
		Window.Close ()

def IsSaved ():
	"""Tells if an item is marked on a screen that is not open"""
	return any (buy or sell for _, buy, sell, *_ in Saved.values ())

def Done ():
	"""Done on a classic part of the store. Marks are lost then: the player must confirm this"""
	if IsSaved ():
		CloseWindow ()
	else:
		GUISTORE.CloseStoreWindow ()

def Taken (index, count):
	"""A theft or a purchase in the classic window, from the goods at this index. count: the number of goods before it.
	The marks stay on their goods."""
	if TradeWindow.ACTION not in Saved:
		return
	buy = Saved[TradeWindow.ACTION][1]
	if GemRB.GetStore ()["StoreItemCount"] < count:
		# sold out: the goods after it have a new index
		marks = { i - (i > index) : number for i, number in buy.items () if i != index }
		buy.clear ()
		buy.update (marks)
	elif index in buy:
		amount = GemRB.GetStoreItem (index)["Amount"]
		if amount != -1:
			buy[index] = min (buy[index], amount)

def Opacity ():
	return min (50, max (10, GemRB.GetVar ("Trade Highlight Opacity") or 25))

def TabOf (item):
	if item["Type"] in WEAPONS:
		# a weapon that the character throws is a ranged weapon
		attacks = item["AttackTypes"]
		return "Ranged" if attacks and attacks[0] in (2, 4) else "Melee"
	return next ((tab for tab, types in TAB_TYPES.items () if item["Type"] in types), "Other")

def IsKnown (slot, item):
	return not Loot.IsUnknown (slot, item) and item["ItemNameIdentified"] != -1

def NameOf (slot, item):
	return GemRB.GetString (item["ItemNameIdentified"] if IsKnown (slot, item) else item["ItemName"]).strip ()

def IsStack (item):
	return item["MaxStackAmount"] > 1

def Most (item):
	"""How many of the items in a slot the party can sell. Each mark in a bag is for "Lot" items."""
	if "Lot" in item:
		return item["Amount"]
	return item["Usages0"] if IsStack (GemRB.GetItem (item["ItemResRef"])) else 1

def OnGlow ():
	"""The color of a text on the highlight. Yellow is not clear on a strong highlight."""
	return WHITE if Opacity () > 30 else Loot.YELLOW

def Edge (x, y, w, h, opacity, *color):
	"""The edge of a highlight. Its strength follows the setting"""
	parts = []
	for i, alpha in enumerate ((255, 170, 90)):
		parts += Border (x + i, y + i, w - 2 * i, h - 2 * i, *color, int (alpha * min (1.0, opacity / 25)))
	return parts

def GlowFill (x, y, w, h, opacity):
	return Fill ((x, y, w, h), 255, 192, 40, opacity * 255 // 100)

def Glow (x, y, w, h, opacity):
	"""The highlight of one of the goods and of the gold. opacity: percent, 0: no highlight"""
	return [GlowFill (x, y, w, h, opacity)] + Edge (x, y, w, h, opacity, 255, 214, 96) if opacity else []

@Loot.Kept
def EdgePicture (opacity, blocked):
	"""The edge of a slot: golden for a chosen item, red for an item that the store does not buy"""
	if blocked == "shade":
		return GemRB.ComposeSprite (SLOT, SLOT, [Fill ((1, 1, SLOT - 2, SLOT - 2), 0, 0, 0, 170)])
	return GemRB.ComposeSprite (SLOT, SLOT, Edge (1, 1, SLOT - 2, SLOT - 2, opacity, *((235, 50, 30) if blocked else (255, 214, 96))))

@functools.lru_cache (maxsize = 1)
def BackPicture (w, h, *panels):
	"""The background of the window. It is large: keep only the last one."""
	left, right, by = panels
	x, y, rw, ph = right
	parts = Loot.WindowParts (w, h) + [Loot.Panel (*left), Loot.Panel (*right)] + Loot.PartyParts (x + 9, y + 9, rw - 18, ph - 18)
	parts.append (Frame ("GUISTBBB", (14, 8, 344, 70), (14, by + 6, w - 28, 70), (20, 10, 20, 10)))
	return GemRB.ComposeSprite (w, h, parts)

@Loot.Kept
def SlotPicture (opacity, dim = False):
	"""The background of a slot. The highlight is below the picture of the item."""
	parts = [Frame (GemRB.GetSprite ("STONSLOT", -1, 0, 0), None, (0, 0, SLOT, SLOT), None, 0.55 if dim else 1.0)]
	if opacity:
		parts.append (GlowFill (1, 1, SLOT - 2, SLOT - 2, opacity))
	return GemRB.ComposeSprite (SLOT, SLOT, parts)

@Loot.Kept
def RowPicture (w, opacity):
	"""The background of one of the goods. The part below the slot is not visible, but it takes the clicks."""
	x, h = SLOT + 2, ROW - 3
	parts = [Fill ((0, 0, x, SLOT), 0, 0, 0, 1), Fill ((x, 0, w - x, 1), 0, 0, 0, 1), Fill ((x, h + 1, w - x, 1), 0, 0, 0, 1)]
	parts += [Fill ((x, 1, w - x, h), 12, 10, 8, 200)] + Border (x, 1, w - x, h, 74, 64, 48)
	return GemRB.ComposeSprite (w, SLOT, parts + Glow (x, 1, w - x, h, opacity))

@Loot.Kept
def CoinPicture (opacity, poor = False):
	"""The coins and the box of the number. poor: not enough gold, this warning is always red"""
	parts = Loot.GoldParts (0, 28)
	x, y, w, h = Loot.GoldBox (0, 28)
	if poor:
		parts.append (Fill ((x, y, w, h), 200, 30, 20, 120))
		for i, alpha in enumerate ((235, 140, 80)):
			parts += Border (x + i, y + i, w - 2 * i, h - 2 * i, 255, 80, 60, alpha)
	else:
		parts += Glow (x, y, w, h, opacity)
	return GemRB.ComposeSprite (138, 28, parts)

@Loot.Kept
def ArrowPicture (chosen):
	parts = [Frame (Loot.ButtonPicture (24, 16, 1.35 if chosen else 1.0), None, (0, 0, 24, 16), None)]
	color = (255, 204, 70, 255) if chosen else (236, 214, 160, 255)
	parts += [Fill ((12 - i, 5 + i, 2 * i + 1, 1), *color) for i in range (6)]
	return GemRB.ComposeSprite (24, 16, parts)

@Loot.Kept
def StepPicture (plus, enabled):
	"""The button that adds or removes one item"""
	parts = [Frame (Loot.ButtonPicture (24, 16, 1.0 if enabled else 0.6), None, (0, 0, 24, 16), None)]
	color = (236, 214, 160, 255) if enabled else (120, 108, 88, 255)
	parts.append (Fill ((8, 7, 8, 2), *color))
	if plus:
		parts.append (Fill ((11, 4, 2, 8), *color))
	return GemRB.ComposeSprite (24, 16, parts)

class Cell:
	"""A slot: the background and, above it, the button with the picture of the item and the badge"""
	def __init__ (self, trade, parent, events = True):
		self.back = trade.AddButton (parent, (0, 0, SLOT, SLOT))
		self.back.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		self.button = trade.AddButton (parent, (0, 0, SLOT, SLOT))
		# the tints of an item that is not identified or not usable show only with this
		self.button.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)
		if not events:
			self.button.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		# the number for sale, with the font of the number of the stack, which is at the lower right
		self.badge = trade.AddButton (parent, (0, 0, SLOT, SLOT))
		self.badge.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS | IE_GUI_BUTTON_ALIGN_LEFT | IE_GUI_BUTTON_ALIGN_TOP, OP_OR)
		self.badge.SetFont ("NUMBER")
		self.badge.SetColor (Loot.YELLOW)
		self.badge.SetVisible (False)
		self.trade = trade
		self.parent = parent
		self.edge = None
		self.edged = None # (opacity, blocked) of the edge, None: no edge
		self.place = None
		self.visible = True
		self.content = None
		self.look = None

	def Place (self, x, y):
		if self.place == (x, y):
			return
		self.place = (x, y)
		for view in (self.back, self.button):
			view.SetPos (x, y)
		self.badge.SetPos (x, y)
		if self.edge:
			self.edge.SetPos (x, y)

	def Show (self, slot, pc, marked = False, badge = "", dim = False, blocked = False):
		"""Changes only what is different. blocked: the store does not buy this item"""
		look = (Opacity () if marked else 0, dim)
		if look != self.look:
			self.look = look
			self.back.SetBackground (SlotPicture (*look))
		self.ShowEdge ((Opacity (), not marked) if marked or blocked else (0, "shade") if dim and slot else None)
		content = (slot and (slot["ItemResRef"], slot["Usages0"], slot["Flags"]), pc, badge)
		if content != self.content:
			self.content = content
			InventoryCommon.UpdateInventorySlot (pc, self.button, slot, "container")
			if not slot:
				self.button.SetTooltip ("")
			self.badge.SetText (badge)
			self.badge.SetVisible (self.visible and bool (badge))
		self.SetVisible (True)

	def ShowEdge (self, edged):
		"""The edge is above the button: the tint of an item that is not identified does not cover it"""
		if edged == self.edged:
			return
		self.edged = edged
		if edged:
			if not self.edge:
				self.edge = self.trade.AddButton (self.parent, self.place + (SLOT, SLOT))
				self.edge.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
				self.trade.InFront (self.parent, self.badge)
			self.edge.SetBackground (EdgePicture (*edged))
		self.edge.SetVisible (self.visible and bool (edged))

	def SetVisible (self, visible):
		if visible == self.visible:
			return
		self.visible = visible
		if self.edge:
			self.edge.SetVisible (visible and bool (self.edged))
		self.back.SetVisible (visible)
		self.button.SetVisible (visible)
		self.badge.SetVisible (visible and bool (self.content and self.content[2]))

class GoodsRow:
	"""One of the goods: a row with the item, the name, the price and the number in stock"""
	def __init__ (self, trade, parent, w):
		self.back = trade.AddButton (parent, (0, 0, w - 6, SLOT))
		self.back.OnPress (lambda: trade.Buy (self.index))
		self.back.OnDoublePress (lambda: trade.BuyMany (self.index))
		self.back.OnRightPress (lambda: trade.ShowInfo (self.slot))
		self.back.SetAction (lambda: trade.PutBack (), IE_ACT_DRAG_DROP_DST)
		self.cell = Cell (trade, parent, False)
		self.labels = [trade.AddLabel (parent, (0, 0, w - 66, 15), "NORMAL", align) for align in (LEFT, LEFT, RIGHT)]
		for label in self.labels:
			label.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		self.labels[1].SetColor (Loot.HELP)
		self.w = w
		self.index = None
		self.slot = None
		self.picture = None
		self.place = None
		self.visible = True
		self.texts = None
		self.opacity = None

	def Show (self, x, y, goods, pc, count):
		"""Changes only what is different. count: how many are on You buy"""
		marked = count > 0
		self.index = goods["Index"]
		self.slot = goods["Slot"]
		name, price, amount = self.labels
		if self.place != (x, y):
			self.place = (x, y)
			self.back.SetPos (x, y)
			name.SetPos (x + 52, y + 6)
			price.SetPos (x + 52, y + 23)
			amount.SetPos (x + 52, y + 23)
			self.cell.Place (x, y)
		texts = (goods["Name"], goods["Price"], goods["Amount"], goods.get ("Note"), count if count > 1 else 1)
		if self.texts != texts:
			self.texts = texts
			name.SetText (GemRB.FitText (goods["Name"], "NORMAL", self.w - 66, 1))
			each = goods["Price"]
			price.SetText (T (6516, each, count, each * count) if count > 1 else T (6517, each) if each is not None else "")
			amount.SetText ("(%d)" % goods["Amount"] if goods["Amount"] != -1 else goods.get ("Note", ""))
		opacity = Opacity () if marked else 0
		if self.opacity != opacity:
			self.opacity = opacity
			self.back.SetBackground (RowPicture (self.w - 6, opacity))
			name.SetColor (OnGlow () if marked else Loot.LIGHT)
			amount.SetColor (WHITE if marked else Loot.DIM)
		self.picture = (self.slot, pc, marked)
		self.SetVisible (True)

	def ShowPicture (self):
		self.cell.Show (*self.picture)

	def SetVisible (self, visible):
		if visible == self.visible:
			return
		self.visible = visible
		for view in [self.back, self.cell] + self.labels:
			view.SetVisible (visible)

class PartyRow:
	def __init__ (self, trade, pc, y):
		self.pc = pc
		self.y = y
		view = trade.Party
		self.name = GemRB.GetPlayerName (pc, 0)
		self.back = trade.AddButton (view, (0, y - 2, 486, Loot.PC_ROW))
		self.face = trade.AddButton (view, (3, y + 10, Loot.FACE[0] + 4, Loot.FACE[1] + 4))
		label = trade.AddLabel (view, (48, y, 98, 26), "NORMAL", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
		label.SetText (GemRB.FitText (self.name, "NORMAL", 94, 2))
		self.label = label
		self.bag = trade.AddButton (view, (68, y + 23, 58, 61))
		self.bag.SetPicture (GemRB.GetSprite ("CONTBACK", -1, 0, 0))
		for button in (self.back, self.face, self.bag):
			button.OnPress (lambda: trade.Select (pc))
			button.SetAction (lambda: trade.PutInBackpack (pc), IE_ACT_DRAG_DROP_DST)
		if pc < 10:
			key = trade.AddButton (trade.Window, (0, 0, 1, 1))
			key.OnPress (lambda: trade.Select (pc))
			key.SetKey ("MEMBER_%d" % pc, chr (ord ('0') + pc))
		self.load = trade.AddLabel (view, (52, y + 27, 60, 10), "NUMBER", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.limit = trade.AddLabel (view, (85, y + 73, 56, 10), "NUMBER", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.cells = []
		for i in range (16):
			cell = Cell (trade, view)
			cell.Place (147 + i % 8 * SLOT, y + i // 8 * SLOT)
			cell.number = None
			cell.item = None
			cell.stack = False
			cell.blocked = False
			cell.button.OnPress (lambda _, i = i: trade.PressSlot (self, i))
			cell.button.OnDoublePress (lambda _, i = i: trade.DoubleSlot (self, i))
			cell.button.OnRightPress (lambda _, i = i: trade.ShowInfo (self.Item (i)))
			cell.button.SetAction (lambda _, i = i: trade.PickUp (self, i), IE_ACT_DRAG_DROP_CRT)
			cell.button.SetAction (lambda _, i = i: trade.PutDown (self, i), IE_ACT_DRAG_DROP_DST)
			self.cells.append (cell)
		# as in LootWindow.py: the row of a character who is too far away is blocked
		self.far = False
		self.why = trade.AddButton (view, (151, y + 27, 328, 30))
		self.why.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		self.why.SetFont ("NORMAL")
		self.why.SetColor (Loot.HELP)
		self.why.SetBackground (Loot.NotePicture (328, 30, 215))
		self.why.SetText (T (Loot.FAR, self.name))
		self.why.SetVisible (False)
		portrait = GemRB.GetPlayerPortrait (pc, 1)["Sprite"] or GemRB.GetSprite ("NOPORTSM")
		place = (2, 2) + Loot.FACE
		part, dark = [[(portrait, None, place, None, light)] if portrait else [] for light in (1.0, 0.4)]
		self.faces = [Loot.FacePicture (part, (120, 100, 66)), Loot.FacePicture (part, (40, 255, 40)), Loot.FacePicture (dark, (70, 64, 54))]

	def Place (self, y):
		move, self.y = y - self.y, y
		if move:
			for view in (self.back, self.face, self.label, self.bag, self.load, self.limit, self.why):
				left, top = view.GetPos ()
				view.SetPos (left, top + move)
			for cell in self.cells:
				cell.Place (cell.place[0], cell.place[1] + move)

	def Alive (self):
		return not GemRB.GetPlayerStat (self.pc, IE_STATE_ID) & STATE_DEAD

	def Able (self):
		"""The character can take part in the trade"""
		return self.Alive () and not self.far

	def Item (self, i):
		number = self.cells[i].number
		return GemRB.GetSlotItem (self.pc, number) if number is not None else None

	def Read (self, trade):
		"""Shows the character and reads the backpack"""
		able = self.Able ()
		selected = trade.pc == self.pc
		state = 1 if selected else 0 if able else 2
		self.back.SetBackground (trade.backs[state])
		self.face.SetPicture (self.faces[state])
		self.label.SetColor (Loot.DIM if not able else Loot.YELLOW if selected else Loot.LIGHT)
		load = GemRB.GetPlayerStat (self.pc, IE_ENCUMBRANCE)
		limit = GemRB.GetMaxEncumbrance (self.pc)
		self.load.SetText (InventoryCommon.WeightText (load))
		self.load.SetFont ("NUMBER3" if load > limit else "NUMBER2" if load > limit * 0.8 else "NUMBER")
		self.limit.SetText (InventoryCommon.WeightText (limit))
		identify = GemRB.GetVar ("GUIEnhancements") & GE_TRY_IDENTIFY_ON_TRANSFER
		slots = GemRB.GetSlots (self.pc, SLOT_INVENTORY, 0)
		for i, cell in enumerate (self.cells):
			cell.number = slots[i] if i < len (slots) else None
			cell.item = item = self.Item (i)
			if item:
				data = GemRB.GetItem (item["ItemResRef"])
				cell.stack = IsStack (data)
				InventoryCommon.TryAutoIdentification (self.pc, data, cell.number, item, identify)
			cell.blocked = bool (item) and trade.Blocked ((self.pc, cell.number), item)

	def Show (self, trade):
		"""Shows the backpack with the items for sale"""
		for cell in self.cells:
			cell.Show (cell.item, self.pc, *trade.Look (self, cell))
		if self.far:
			# the edges of the slots can be newer
			trade.InFront (trade.Party, self.why)
		self.why.SetVisible (self.far)

@Loot.Kept
def BagPicture (w, h):
	"""The background of an open bag. It is darker than the row of its owner."""
	return GemRB.ComposeSprite (w, h, [Fill ((0, 0, w, h - 2), 12, 10, 8, 130)] + Border (0, 0, w, h - 2, 120, 100, 66))

class BagRow:
	"""A bag. If it is open, its items show below its owner. Two bags of one kind have the same items in this game."""
	def __init__ (self, trade, ref, pc, slot, opened):
		self.ref = ref
		self.pc = pc
		self.slot = slot
		self.open = opened
		self.back = None
		self.cells = []
		self.Read (trade)

	def Read (self, trade):
		"""Reads the items. The engine has only one open bag, and it changes what the party can buy: close it at once."""
		self.items = []
		GemRB.LoadRighthandStore (self.ref)
		bag = GemRB.GetStore (GUISTORE.STORE_BAG)
		for i in range (bag["StoreItemCount"] if bag else 0):
			item = GemRB.GetStoreItem (i, GUISTORE.STORE_BAG)
			if not item:
				# a mod removed it: the indices of the others stay
				self.items.append (None)
				continue
			stack = IsStack (GemRB.GetItem (item["ItemResRef"]))
			amount = max (1, item["Amount"])
			lot = max (1, item["Usages0"]) if stack else 1
			# the number of a stack is at the same place as in a backpack
			self.items.append (dict (item, Amount = amount, Lot = lot, Stack = stack, Usages0 = lot * amount if stack else item["Usages0"],
				Valid = GemRB.IsValidStoreItem (self.pc, i, GUISTORE.ITEM_BAG)))
		GemRB.CloseRighthandStore ()
		self.blocked = [bool (item) and trade.BagValue (item, 1) <= 0 for item in self.items]
		self.height = max (1, -(-len (self.items) // 8)) * SLOT + 4

	def Find (self, trade):
		"""The bag can have a new place. Gives False if nobody has it."""
		places = [(self.pc, self.slot)] + [(person.pc, slot) for person in trade.people for slot in GemRB.GetSlots (person.pc, SLOT_INVENTORY, 1)]
		if GemRB.IsDraggingItem ():
			held = GemRB.GetSlotItem (0, 0)
			if held and held["ItemResRef"].upper () == self.ref:
				return True
		for place in places:
			item = GemRB.GetSlotItem (*place)
			if item and item["ItemResRef"].upper () == self.ref:
				self.pc, self.slot = place
				return True
		return False

	def Make (self, trade):
		view = trade.Party
		self.back = trade.AddButton (view, (0, 0, 486, self.height))
		self.back.OnPress (lambda: trade.Select (self.pc))
		self.back.SetAction (lambda: trade.PutBack (), IE_ACT_DRAG_DROP_DST)
		self.name = trade.AddLabel (view, (48, 0, 96, SLOT), "NORMAL", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
		self.name.SetColor (Loot.LIGHT)
		# the bag itself: a click puts it on You sell
		self.bag = self.MakeCell (trade, lambda: trade.PressBag (self), lambda: GemRB.GetSlotItem (self.pc, self.slot))

	def MakeCell (self, trade, press, item, double = None):
		cell = Cell (trade, trade.Party)
		cell.button.OnPress (press)
		cell.button.OnDoublePress (double or press)
		cell.button.OnRightPress (lambda: trade.ShowInfo (item ()))
		cell.button.SetAction (lambda: trade.PutBack (), IE_ACT_DRAG_DROP_DST)
		return cell

	def Item (self, i):
		return self.items[i] if i < len (self.items) else None

	def Place (self, trade, y):
		if not self.back:
			self.Make (trade)
		self.back.SetFrame ({ 'x' : 0, 'y' : y - 2, 'w' : 486, 'h' : self.height })
		self.back.SetBackground (BagPicture (486, self.height))
		self.name.SetPos (48, y)
		self.bag.Place (3, y)
		while len (self.cells) < self.height // SLOT * 8:
			i = len (self.cells)
			self.cells.append (self.MakeCell (trade, lambda _, i = i: trade.PressBagItem (self, i), lambda i = i: self.Item (i),
				lambda _, i = i: trade.DoubleBagItem (self, i)))
		for i, cell in enumerate (self.cells):
			cell.Place (147 + i % 8 * SLOT, y + i // 8 * SLOT)

	def Show (self, trade):
		item = GemRB.GetSlotItem (self.pc, self.slot)
		if not item or item["ItemResRef"].upper () != self.ref:
			item = None # it is on the pointer
		self.back.SetVisible (True)
		self.name.SetVisible (True)
		if item:
			self.name.SetText (GemRB.FitText (NameOf (item, GemRB.GetItem (self.ref)), "NORMAL", 94, 3))
		self.bag.Show (item, self.pc, (self.pc, self.slot) in trade.sell)
		for i, cell in enumerate (self.cells):
			item = self.Item (i)
			if i >= self.height // SLOT * 8:
				cell.SetVisible (False)
				continue
			number = trade.sell.get ((self.ref, i), 0)
			badge = ""
			if item and 0 < number < item["Amount"]:
				badge = "-%d" % (number * item["Lot"])
			elif item and item["Amount"] > 1 and not item["Stack"]:
				badge = "x%d" % item["Amount"]
			cell.Show (item, self.pc, number > 0, badge, False, item is not None and self.blocked[i])

	def Hide (self):
		"""The hidden row is at the top: it does not make the list longer"""
		if not self.back:
			return
		self.back.SetVisible (False)
		self.back.SetPos (0, 0)
		self.name.SetVisible (False)
		self.name.SetPos (48, 0)
		for cell in [self.bag] + self.cells:
			cell.SetVisible (False)
			cell.Place (0, 0)

class TradeWindow:
	ACTION = 0
	TITLE = 6510
	BUTTONS = ((6511, 136),) # the text buttons left of Done and their widths

	def Look (self, person, cell):
		"""(marked, the number on the slot, dim, red outline)"""
		item = cell.item
		number = self.sell.get ((person.pc, cell.number), 0) if item else 0
		badge = "-%d" % number if number and number < item["Usages0"] and cell.stack else ""
		return bool (number), badge, person.far, cell.blocked and not person.far

	def __init__ (self):
		self.front = {}
		self.store = GUISTORE.Store
		self.tab = "All"
		self.buy = {} # index in the store: number of lots
		self.sell = {} # (character, slot) or (bag, index in the bag): number of items
		self.bags = {} # the name of a bag: BagRow
		self.placed = [] # the open bags and their heights, as they show now
		self.partyEnd = None
		self.signs = {} # (character, slot): the content at the time of the mark
		self.before = None # the mark before the last click, for a double click
		self.origin = None # the slot of the item on the pointer
		self.held = 0 # how many items of it are on You sell: a drag does not change this
		self.note = ""
		self.shownTab = None
		self.shown = 0 # the rows of the shelves that a scroll shows
		self.popup = None
		self.backs = [Loot.RowPicture (486, Loot.PC_ROW, state) for state in range (3)]

		party = range (1, GemRB.GetPartySize () + 1)
		self.pc = GemRB.GameGetSelectedPCSingle ()
		saved = Saved.pop (self.ACTION, None)
		if saved:
			self.tab, self.buy, self.sell, self.signs, self.pc, bags = saved
			GemRB.GameSelectPCSingle (self.pc)
			for bag in bags:
				self.bags[bag[0]] = BagRow (self, *bag)
		# the character who talks to the merchant. The distance of the others is from here.
		self.trader = GemRB.GetVar ("BARTER_PC") or self.pc
		if self.IsFar (self.pc):
			self.pc = self.trader
			GemRB.GameSelectPCSingle (self.pc)

		W = GemRB.GetSystemVariable (SV_WIDTH)
		H = GemRB.GetSystemVariable (SV_HEIGHT)
		h = H - 4
		ph = h - 170
		rw = 504 + 16 # an open bag can make the list longer: keep the place of the scroll bar
		lw = min (760, W - 128 - 542) if W >= 1152 else W - 38 - rw
		w = 14 + lw + 10 + rw + 14
		self.lw, self.top, self.ph, self.size = lw, 80, ph, (w, h)
		self.lx, rx = 14, 14 + lw + 10
		lx, top = self.lx, self.top

		self.Window = Window = GemRB.CreateView (900, IE_GUI_WINDOW, { 'x' : (W - w) // 2, 'y' : (H - h) // 2, 'w' : w, 'h' : h })
		Window.AddAlias ("WIN_TRADE")
		Window.SetFlags (WF_BORDERLESS | WF_ALPHA_CHANNEL, OP_OR)
		Window.OnClose (lambda: self.Closed ())
		by = top + ph
		Window.SetBackground (BackPicture (w, h, (lx, top, lw, ph), (rx, top, rw, ph), by))

		title = self.AddLabel (Window, (0, 7, w, 28), "REALMS", CENTER)
		title.SetColor (Loot.TITLE)
		title.SetText (T (self.TITLE))
		if self.store["StoreName"] != -1:
			subtitle = self.AddLabel (Window, (90, 45, w - 180, 20), "STONESML", CENTER)
			subtitle.SetColor (Loot.LIGHT)
			subtitle.SetText (GemRB.GetString (self.store["StoreName"]))

		self.MakeLeft ()

		# the party
		self.Party = self.AddView (Window, IE_GUI_SCROLLVIEW, { 'x' : rx + 9, 'y' : top + 9, 'w' : rw - 18, 'h' : ph - 18 }, (Loot.PC_ROW,))
		self.people = [PartyRow (self, pc, 2 + i * Loot.PC_ROW) for i, pc in enumerate (party)]

		self.MakeStrip (by, rx)
		self.Update ()
		Window.ShowModal (MODAL_SHADOW_GRAY)

	def MakeLeft (self):
		"""The tabs, the goods and the shelves"""
		lx, top, lw, ph = self.lx, self.top, self.lw, self.ph
		Window = self.Window
		tabsHeight = self.MakeTabs (lx + 10, top + 10, lw - 20)
		self.listTop = top + 10 + tabsHeight

		# the goods
		self.ReadGoods ()
		longest = max ([GemRB.GetTextWidth (goods["Name"], "NORMAL") for goods in self.goods] or [0])
		self.cols = 2 if (lw - 36) // 2 - 66 >= longest else 1
		self.cw = (lw - 36) // self.cols
		self.MakeList ()

		# the shelves: the wheel on them shows more rows
		self.shelfCols = (lw - 212) // SLOT # the number of hidden items must not be on the scroll bar
		GemRB.SetVar ("TradeShelves", 0)
		self.shelfArea = self.AddButton (Window, (lx + 9, top + ph - 100, lw - 18, 94))
		self.shelfArea.SetAction (lambda: self.PutBack (), IE_ACT_DRAG_DROP_DST)
		self.shelfBar = Window.CreateScrollBar (self.NewID (), { 'x' : lx + lw - 23, 'y' : top + ph - 100, 'w' : 15, 'h' : 94 })
		self.shelfBar.OnChange (lambda: self.ScrollShelves ())
		self.shelfArea.SetEventProxy (self.shelfBar)
		self.shelves = [self.MakeShelf (title, color) for title, color in ((T (6514), Loot.RED), (T (6515), GREEN))]

	def MakeList (self):
		self.List = self.AddView (self.Window, IE_GUI_SCROLLVIEW, { 'x' : self.lx + 9, 'y' : self.listTop, 'w' : self.lw - 18, 'h' : 100 }, (ROW,))
		self.listBack = self.AddButton (self.List, (0, 0, self.lw - 18, 40))
		self.listBack.SetAction (lambda: self.PutBack (), IE_ACT_DRAG_DROP_DST)
		self.rows = []
		self.later = {} # the rows with no picture of the item
		self.filling = False
		self.end = None
		self.EndView = None

	# --- controls, as in LootWindow.py ---

	def NewID (self):
		return next (IDS)

	AddView = Loot.LootWindow.AddView
	InFront = Loot.LootWindow.InFront
	AddButton = Loot.LootWindow.AddButton
	AddLabel = Loot.LootWindow.AddLabel

	def TextButton (self, parent, place, text, press):
		"""A stone button. Gives a function that sets it: chosen, enabled"""
		button = self.AddButton (parent, place)
		pictures = [Loot.ButtonPicture (place[2], place[3], light) for light in (1.0, 1.35, 0.6)]
		button.SetFont ("STONESML")
		button.SetText (text)
		button.OnPress (press)
		def Set (chosen = False, enabled = True):
			button.SetBackground (pictures[2 if not enabled else 1 if chosen else 0])
			button.SetColor (Loot.DIM if not enabled else Loot.YELLOW if chosen else Loot.LIGHT)
			button.SetDisabled (not enabled)
		Set ()
		return button, Set

	def MakeTabs (self, x, y, width):
		rows, used = [[]], 0
		for tab in TABS:
			w = GemRB.GetTextWidth (T (TABS[tab]), "STONESML") + 16
			if used + w > width and rows[-1]:
				rows.append ([])
				used = 0
			rows[-1].append ((tab, w))
			used += w + 3
		if len (rows) > 1:
			flat = [one for row in rows for one in row]
			half = (len (flat) + len (rows) - 1) // len (rows)
			rows = [flat[i:i + half] for i in range (0, len (flat), half)]
		self.tabs = {}
		for r, row in enumerate (rows):
			spare = (width - sum (w for _, w in row) - 3 * (len (row) - 1)) // len (row)
			left = x
			for tab, w in row:
				self.tabs[tab] = self.TextButton (self.Window, (left, y + r * 27, w + spare, 24), T (TABS[tab]), lambda _, tab = tab: self.SetTab (tab))[1]
				left += w + spare + 3
		return len (rows) * 27 + 3

	def Fixed (self, place, picture = None):
		"""A picture that takes no clicks"""
		view = self.AddButton (self.Window, place)
		view.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		if picture:
			view.SetBackground (picture)
		return view

	def Text (self, place, font = "NORMAL", align = CENTER, color = None):
		label = self.AddLabel (self.Window, place, font, align)
		label.SetFlags (IE_GUI_VIEW_IGNORE_EVENTS, OP_OR)
		label.SetColor (color or Loot.LIGHT)
		return label

	def MakeShelf (self, title, color):
		line = self.Fixed ((self.lx + 9, 0, self.lw - 18, 2), GemRB.ComposeSprite (self.lw - 18, 2, [Fill ((0, 0, self.lw - 18, 2), 190, 160, 110, 110)]))
		name = self.Text ((self.lx + 12, 0, 138, 14), "STONESML", CENTER, color)
		name.SetText (title)
		coins = self.Fixed ((self.lx + 12, 0, 138, 28), CoinPicture (0))
		box = Loot.GoldBox (self.lx + 12, 28)
		value = self.Text ((box[0], 0, box[2], box[3]), "NORMAL", CENTER, color)
		more = self.Text ((self.lx + 158 + self.shelfCols * SLOT, 0, 30, 14))
		return { "line" : line, "name" : name, "coins" : coins, "value" : value, "more" : more, "cells" : [] }

	def MakeStrip (self, by, rx):
		mid = by + 41
		x = self.lx + 12
		sign = GemRB.GetSprite (GUISTORE.storebams[self.store["StoreType"]], -1, 0, 0)
		self.Fixed ((x, mid - 26, 52, 52), GemRB.ComposeSprite (52, 52, [Frame (sign, None, (0, 0, 52, 52), None)] if sign else []))
		x += 62
		for i, action in enumerate (self.store["StoreButtons"][:STRIP_TIPS]):
			if action is None:
				continue
			chosen = action == self.ACTION
			art = GemRB.GetSprite ("GUISTBBC", -1, action, 2 if chosen else 0)
			button = self.AddButton (self.Window, (x, mid - 26, 58, 52))
			button.SetBackground (GemRB.ComposeSprite (58, 52, [Frame (art, None, (0, 0, 58, 52), None)]))
			button.SetTooltip (GUISTORE.storetips[action])
			button.OnPress (lambda _, i = i, action = action: self.Leave (i, action))
			x += 66

		widths = self.ButtonWidths (rx + 492 - x)
		right = rx + 492 - widths[-1]
		done = self.TextButton (self.Window, (right, mid - 18, widths[-1], 36), T (202), lambda: self.Done ())[0]
		done.MakeEscape ()
		self.done = done
		gx = self.MakeActions (mid, right, widths) - 154
		self.coins = self.Fixed ((gx, mid - 14, 138, 28))
		box = Loot.GoldBox (gx, mid + 14)
		self.gold = self.Text (box)
		self.change = self.Text ((box[0], mid - 30, box[2], 14))
		self.message = self.Text ((x + 4, mid - 14, gx - x - 12, 28), "NORMAL", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_MIDDLE, Loot.WARNING)

	def ButtonWidths (self, room):
		"""The widths of BUTTONS and Done. room: from the last part of the store to the right edge.
		If there is no place for the gold and the message, each button is only as wide as its text."""
		buttons = self.BUTTONS + ((202, 120),)
		widths = [w for _, w in buttons]
		if sum (widths) + 8 * len (self.BUTTONS) + 154 + 12 + MESSAGE > room:
			widths = [min (w, GemRB.GetTextWidth (T (text), "STONESML") + 18) for text, w in buttons]
		return widths

	def MakeActions (self, mid, right, widths):
		"""The buttons left of Done. Gives the left edge of them."""
		left = right - 8 - widths[0]
		self.trade, self.tradeState = self.TextButton (self.Window, (left, mid - 18, widths[0], 36), T (6511), lambda: self.Trade ())
		return left

	# --- the goods and the prices ---

	def Price (self, mode, slot, number = None):
		"""mode "sell": the store sells one lot. "buy": the store buys this number of items"""
		item = GemRB.GetItem (slot["ItemResRef"])
		if number is not None and IsStack (item):
			slot = dict (slot, Usages0 = number)
		return GUISTORE.GetRealPrice (self.pc, mode, item, slot)

	def ReadGoods (self):
		self.store = GUISTORE.Store = GemRB.GetStore ()
		self.goods = []
		self.byIndex = {}
		for i in range (self.store["StoreItemCount"]):
			slot = GemRB.GetStoreItem (i)
			if not slot:
				continue
			item = GemRB.GetItem (slot["ItemResRef"])
			self.goods.append ({ "Index" : i, "Slot" : slot, "Name" : NameOf (slot, item), "Tab" : TabOf (item),
				"Price" : max (1, self.Price ("sell", slot)), "Amount" : slot["Amount"], "Stack" : IsStack (item),
				"Buyable" : bool (GemRB.IsValidStoreItem (self.pc, i, GUISTORE.ITEM_STORE) & SHOP_BUY) })
			self.byIndex[i] = self.goods[-1]

	def Goods (self, index):
		return self.byIndex[index]

	def BagValue (self, item, number):
		"""The gold for a number of lots from a bag, 0: the store does not buy them"""
		if self.store["StoreType"] == 3 or not item["Valid"] & SHOP_SELL:
			return 0
		pieces = 1 if item["Stack"] else number
		price = self.Price ("buy", item, number * item["Lot"]) * pieces
		return pieces if item["Valid"] & SHOP_ID and price > 0 else price

	def ItemAt (self, key):
		"""The item of a mark, from a backpack or from a bag"""
		if key[0] in self.bags:
			return self.bags[key[0]].Item (key[1])
		return GemRB.GetSlotItem (*key)

	def Owner (self, key):
		return self.bags[key[0]].pc if key[0] in self.bags else key[0]

	def SellValue (self, key, number = None):
		"""The gold for the items of a backpack slot, 0: the store does not buy them"""
		if key[0] in self.bags:
			return self.BagValue (self.ItemAt (key), number if number is not None else self.sell.get (key, 1))
		pc, slot = key
		item = GemRB.GetSlotItem (pc, slot)
		if not item or self.store["StoreType"] == 3: # temples buy nothing
			return 0
		flags = GemRB.IsValidStoreItem (pc, slot, GUISTORE.ITEM_PC)
		if not flags & SHOP_SELL:
			return 0
		price = self.Price ("buy", item, number if number is not None else self.sell.get (key))
		# the store pays 1 gold for an item that is not identified
		return 1 if flags & SHOP_ID and price > 0 else price

	def Blocked (self, key, item):
		"""The store does not buy the item, or the character cannot take it off"""
		return self.SellValue (key, max (1, item["Usages0"])) <= 0

	def Totals (self, without = None):
		"""(gold for the goods, gold for the sold items). without: a mark that does not count"""
		buy = sum (self.Goods (index)["Price"] * number for index, number in self.buy.items () if without != index)
		sell = sum (self.SellValue (key) for key in self.sell if without != key)
		return buy, sell

	# --- show ---

	def Mark (self, key, number):
		item = self.ItemAt (key)
		if number:
			self.sell[key] = number
			self.signs[key] = (item["ItemResRef"], item["Usages0"])
		else:
			self.sell.pop (key, None)

	def IsFar (self, pc):
		"""The distance is the same as for a gift in the inventory"""
		return GemRB.IsTooFarToPass (self.trader, pc)

	def Check (self):
		"""Finds the characters who are too far away. Removes their marks and the marks of slots with a different content."""
		for person in self.people:
			person.far = person.Alive () and self.IsFar (person.pc)
		for ref, bag in list (self.bags.items ()):
			if not bag.Find (self):
				bag.Hide ()
				del self.bags[ref]
				self.sell = { key : number for key, number in self.sell.items () if key[0] != ref }
			elif self.people[bag.pc - 1].far:
				bag.open = False
		for key in list (self.sell):
			item = self.ItemAt (key)
			if not item or self.people[self.Owner (key) - 1].far or (item["ItemResRef"], item["Usages0"]) != self.signs[key]:
				del self.sell[key]

	def Update (self):
		"""Reads the backpacks again and shows all"""
		self.Check ()
		for person in self.people:
			person.Read (self)
		self.Refresh ()

	def Refresh (self):
		"""Shows the goods, the backpacks and the gold after a change of the marks or of the tab"""
		if self.shownTab != self.tab:
			for tab in (self.shownTab, self.tab):
				if tab:
					self.tabs[tab] (tab == self.tab)
			self.shownTab = self.tab
		buy, sell = self.Totals ()
		self.UpdateShelves (buy, sell)
		self.UpdateGoods ()
		self.PlaceBags ()
		for row in self.people + [bag for bag in self.bags.values () if bag.open]:
			row.Show (self)

		changed = bool (self.buy or self.sell)
		poor = self.ShowGold (sell - buy, changed)
		self.tradeState (False, changed and not poor)

	def ShowGold (self, difference, changed):
		"""The gold of the party and, above it, the change of the action. Gives True if the party does not have enough."""
		after = GemRB.GameGetPartyGold () + difference
		poor = after < 0
		self.coins.SetBackground (CoinPicture (Opacity () if changed else 0, poor))
		self.gold.SetText (str (GemRB.GameGetPartyGold ()))
		self.gold.SetColor (WHITE if poor else OnGlow () if changed else Loot.YELLOW)
		self.change.SetText ("%+d" % difference if difference else "")
		self.change.SetColor (GREEN if difference > 0 else Loot.RED)
		self.message.SetText (GemRB.FitText (T (6518, -after) if poor else self.note, "NORMAL", self.message.GetFrame ()["w"], 2))
		return poor

	def PlaceBags (self):
		"""Each open bag is below its owner. The rows below it move down."""
		bags = sorted ((bag for bag in self.bags.values () if bag.open), key = lambda bag: (bag.pc, bag.slot))
		placed = [(bag, bag.pc, bag.height) for bag in bags]
		if placed == self.placed:
			return
		self.placed = placed
		for bag in self.bags.values ():
			if not bag.open:
				bag.Hide ()
		y = 2
		for person in self.people:
			person.Place (y)
			y += Loot.PC_ROW
			for bag in bags:
				if bag.pc == person.pc:
					bag.Place (self, y)
					y += bag.height
		# the last view gives the height of the list
		old = self.partyEnd
		self.partyEnd = self.AddView (self.Party, IE_GUI_VIEW, { 'x' : 0, 'y' : y - 3, 'w' : 1, 'h' : 1 })
		if old:
			GemRB.RemoveView (old, True)
		Scrollable.Scroll (self.Party, 0, 0, True)

	def Reveal (self, bag):
		"""Scrolls down to the end of an open bag"""
		if self.Window and bag.open:
			below = bag.back.GetWindowPos ()[1] + bag.height - self.Party.GetWindowPos ()[1] - self.Party.GetFrame ()["h"]
			if below > 0:
				Scrollable.Scroll (self.Party, 0, -below, True)

	def SetListHeight (self, height):
		"""The goods stay where they are: the engine moves them by the change of the height"""
		before = self.ListPosition ()
		self.List.SetSize (self.lw - 18, height)
		Scrollable.Scroll (self.List, 0, before - self.ListPosition (), True)

	def ListPosition (self):
		return self.listBack.GetWindowPos ()[1] - self.List.GetWindowPos ()[1]

	def UpdateShelves (self, buyValue, sellValue):
		cols = self.shelfCols
		buy = [(index, number) for index, number in self.buy.items ()]
		sell = list (self.sell.items ())
		lines = [max (1, -(-len (entries) // cols)) for entries in (buy, sell)]
		extra = lines[0] + lines[1] - 2
		bottom = self.top + self.ph - 6
		# the goods keep two lines
		most = max (0, (bottom - self.listTop - 2 * ROW - 2 * 8) // SLOT - 2)
		self.shown = min (GemRB.GetVar ("TradeShelves") or 0, extra)
		revealed = min (self.shown, most)
		buyLines = 1 + min (revealed, lines[0] - 1)
		sellLines = 1 + min (revealed - (buyLines - 1), lines[1] - 1)
		# the rest of a very long list scrolls inside the shelf
		offset = min (self.shown - revealed, lines[1] - sellLines)
		heights = [8 + SLOT * buyLines, 8 + SLOT * sellLines]
		y = bottom - heights[0] - heights[1]
		total = bottom - y
		self.SetListHeight (max (ROW, y - self.listTop - 2))
		self.shelfArea.SetFrame ({ 'x' : self.lx + 9, 'y' : y, 'w' : self.lw - 18, 'h' : total })
		self.shelfBar.SetFrame ({ 'x' : self.lx + self.lw - 23, 'y' : y + 2, 'w' : 15, 'h' : total - 4 })
		self.shelfBar.SetVisible (extra > 0)
		self.shelfBar.SetVarAssoc ("TradeShelves", self.shown, 0, extra)

		for i, (shelf, entries, height, first) in enumerate (zip (self.shelves, (buy, sell), heights, (0, offset))):
			shelf["line"].SetPos (self.lx + 9, y)
			shelf["name"].SetPos (self.lx + 12, y + 5)
			shelf["coins"].SetPos (self.lx + 12, y + 20)
			shelf["value"].SetPos (Loot.GoldBox (self.lx + 12, 28)[0], y + 20 + 3)
			shelf["value"].SetText ("" if not entries else "-%d" % buyValue if i == 0 else "+%d" % sellValue)
			places = (height - 8) // SLOT * cols
			while len (shelf["cells"]) < places:
				shelf["cells"].append (self.MakeShelfCell (i, len (shelf["cells"])))
			visible = entries[first * cols:][:places]
			for k, cell in enumerate (shelf["cells"]):
				if k >= places:
					cell.entry = None
					cell.SetVisible (False)
					continue
				cell.Place (self.lx + 158 + k % cols * SLOT, y + 6 + k // cols * SLOT)
				cell.entry = visible[k][0] if k < len (visible) else None
				if cell.entry is None:
					cell.Show (None, self.pc, dim = True)
					continue
				key, number = visible[k]
				slot = self.Goods (key)["Slot"] if i == 0 else self.ItemAt (key)
				pc = self.pc if i == 0 else self.Owner (key)
				count = number
				if i == 1 and IsStack (GemRB.GetItem (slot["ItemResRef"])):
					slot = dict (slot, Usages0 = number * slot.get ("Lot", 1))
					count = 1
				cell.Show (slot, pc, False, "x%d" % count if count > 1 else "")
			hidden = len (entries) - len (visible)
			shelf["more"].SetPos (self.lx + 158 + cols * SLOT, y + 20)
			shelf["more"].SetText ("+%d" % hidden if hidden else "")
			y += height

	def MakeShelfCell (self, shelf, k):
		cell = Cell (self, self.Window)
		cell.entry = None
		if shelf == 0:
			cell.button.OnPress (lambda: self.Unbuy (cell.entry))
			cell.button.OnRightPress (lambda: cell.entry is not None and self.ShowInfo (self.Goods (cell.entry)["Slot"]))
		else:
			cell.button.OnPress (lambda: self.Unsell (cell.entry))
			cell.button.OnRightPress (lambda: cell.entry is not None and self.ShowInfo (self.ItemAt (cell.entry)))
		cell.button.SetAction (lambda: self.PutBack (), IE_ACT_DRAG_DROP_DST)
		return cell

	def ScrollShelves (self):
		if (GemRB.GetVar ("TradeShelves") or 0) != self.shown:
			self.Refresh ()

	def UpdateGoods (self):
		while len (self.rows) < len (self.goods):
			self.rows.append (GoodsRow (self, self.List, self.cw))
		# each row keeps its goods: a different tab only moves the rows
		i = 0
		height = self.List.GetFrame ()["h"]
		self.later = {}
		for goods, row in itertools.zip_longest (self.goods, self.rows):
			if goods and self.tab in ("All", goods["Tab"]):
				row.Show (1 + i % self.cols * self.cw, i // self.cols * ROW, goods, goods.get ("PC", self.pc), self.buy.get (goods["Index"], 0))
				if row.cell.content or i // self.cols * ROW < height:
					row.ShowPicture ()
				else:
					self.later[row] = True
				i += 1
			else:
				row.SetVisible (False)
		if self.later and not self.filling:
			self.filling = True
			GemRB.SetTimer (self.FillRows, 0, 0)
		end = -(-i // self.cols) * ROW
		if (end, height) != self.end:
			self.end = (end, height)
			# the last view gives the height of the list
			old = self.EndView
			self.EndView = self.AddView (self.List, IE_GUI_VIEW, { 'x' : 0, 'y' : end, 'w' : 1, 'h' : 1 })
			if old:
				GemRB.RemoveView (old, True)
			self.listBack.SetSize (self.lw - 18, max (end, height))
			Scrollable.Scroll (self.List, 0, 0, True)

	def FillRows (self):
		"""The first load of a picture is slow. The goods below the visible part get them in the next frames."""
		self.filling = False
		if not self.Window:
			return
		for row in list (self.later)[:8]:
			del self.later[row]
			row.ShowPicture ()
		if self.later:
			self.filling = True
			GemRB.SetTimer (self.FillRows, 0, 0)

	# --- actions ---

	def SetTab (self, tab):
		self.tab = tab
		self.end = None
		Scrollable.Scroll (self.List, 0, 100000, True)
		self.Refresh ()

	def Select (self, pc):
		if not self.people[pc - 1].Able ():
			return
		self.pc = pc
		GemRB.GameSelectPCSingle (pc)
		self.ReadGoods ()
		self.Update ()

	def Buy (self, index):
		"""A click on one of the goods: it is on You buy, or not"""
		if GemRB.IsDraggingItem ():
			self.PutBack ()
			return
		self.note = ""
		self.before = (index, self.buy.get (index, 0))
		if index in self.buy:
			del self.buy[index]
		elif self.Goods (index)["Buyable"]:
			self.buy[index] = 1
		else:
			self.note = T (6519)
		self.Refresh ()

	def BuyMany (self, index):
		goods = self.Goods (index)
		most = goods["Amount"] if goods["Amount"] != -1 else MOST
		if most < 2 or not goods["Buyable"] or GemRB.IsDraggingItem ():
			# no number to choose: this is only the second of two fast clicks
			self.Buy (index)
			return
		number = 1
		if self.before and self.before[0] == index:
			number = self.before[1] or 1
			if self.before[1]:
				self.buy[index] = self.before[1]
			else:
				self.buy.pop (index, None)
			self.Refresh ()
		def Confirm (value):
			if value:
				self.buy[index] = value
			else:
				self.buy.pop (index, None)
			self.Refresh ()
		buy, sell = self.Totals (index)
		base = GemRB.GameGetPartyGold () + sell - buy
		self.popup = AmountWindow (self, goods["Slot"], goods["Name"],
			number, most, lambda value: -goods["Price"] * value, base, True, Confirm)

	def Unbuy (self, index):
		if GemRB.IsDraggingItem ():
			self.PutBack ()
		elif index is not None:
			self.buy.pop (index, None)
			self.note = ""
			self.Refresh ()

	def Unsell (self, key):
		if GemRB.IsDraggingItem ():
			self.PutBack ()
		elif key is not None:
			self.sell.pop (key, None)
			self.note = ""
			self.Refresh ()

	def PressSlot (self, person, i):
		"""A click on a backpack slot with no item on the pointer: the item is on You sell, or not"""
		if GemRB.IsDraggingItem ():
			self.PutDown (person, i)
			return
		if person.far:
			return
		item = person.Item (i)
		if item:
			self.PressItem (person, person.cells[i].number, item)
		else:
			self.note = ""
			self.before = None
			self.Select (person.pc)

	def PressItem (self, person, slot, item):
		"""The item of a character is on You sell, or not. A bag opens or closes."""
		if GemRB.GetItem (item["ItemResRef"])["Function"] & ITM_F_CONTAINER:
			self.ToggleBag (person.pc, slot, item)
		else:
			self.PressKey ((person.pc, slot), item)

	def PressKey (self, key, item):
		self.note = ""
		self.before = (key, self.sell.get (key, 0))
		person = self.people[self.Owner (key) - 1]
		if key in self.sell:
			del self.sell[key]
		elif not person.Alive ():
			self.note = T (6520, person.name)
		elif self.SellValue (key, Most (item)) > 0:
			self.Mark (key, Most (item))
		else:
			self.note = T (6521)
		self.Refresh ()

	def ToggleBag (self, pc, slot, item):
		self.note = ""
		self.before = None
		ref = item["ItemResRef"].upper ()
		bag = self.bags.get (ref)
		if not bag:
			bag = self.bags[ref] = BagRow (self, ref, pc, slot, True)
		else:
			bag.open = not bag.open or (bag.pc, bag.slot) != (pc, slot)
			bag.pc, bag.slot = pc, slot
		self.Refresh ()
		if bag.open:
			# The second of two fast clicks must not go to a different item. The engine waits 250 ms for it.
			GemRB.SetTimer (lambda: self.Reveal (bag), 300, 0)

	def PressBag (self, bag):
		"""A click on the bag in its own row: the bag itself is on You sell, or not"""
		item = GemRB.GetSlotItem (bag.pc, bag.slot)
		if GemRB.IsDraggingItem ():
			self.PutBack ()
		elif item:
			self.PressKey ((bag.pc, bag.slot), item)

	def PressBagItem (self, bag, i):
		if GemRB.IsDraggingItem ():
			self.PutBack ()
		elif bag.Item (i):
			self.PressKey ((bag.ref, i), bag.Item (i))
		else:
			self.note = ""
			self.before = None
			self.Select (bag.pc)

	def DoubleBagItem (self, bag, i):
		if not bag.Item (i) or GemRB.IsDraggingItem () or not self.people[bag.pc - 1].Able ():
			self.PressBagItem (bag, i)
		else:
			self.ChooseNumber ((bag.ref, i), bag.Item (i))

	def DoubleSlot (self, person, i):
		item = person.Item (i)
		if not item or GemRB.IsDraggingItem () or not person.Able ():
			self.PressSlot (person, i)
			return
		self.DoubleItem (person, person.cells[i].number, item)

	def DoubleItem (self, person, slot, item):
		# the first of the two clicks opened or closed a bag
		if not GemRB.GetItem (item["ItemResRef"])["Function"] & ITM_F_CONTAINER:
			self.ChooseNumber ((person.pc, slot), item)

	def ChooseNumber (self, key, item):
		most = Most (item)
		if most < 2:
			# no number to choose: this is only the second of two fast clicks
			self.PressKey (key, item)
			return
		number = self.before[1] if self.before and self.before[0] == key else self.sell.get (key, 0)
		self.Mark (key, number)
		self.Refresh ()
		if self.SellValue (key, most) <= 0:
			return
		def Confirm (value):
			self.Mark (key, value)
			self.Refresh ()
		buy, sell = self.Totals (key)
		base = GemRB.GameGetPartyGold () + sell - buy
		self.popup = AmountWindow (self, item, NameOf (item, GemRB.GetItem (item["ItemResRef"])),
			number or most, most, lambda value: self.SellValue (key, value) if value else 0, base, False, Confirm)

	def PickUp (self, person, i):
		"""The player drags an item out of a backpack slot: it comes to the pointer"""
		item = person.Item (i)
		if not item or GemRB.IsDraggingItem () or not person.Able ():
			return
		key = (person.pc, person.cells[i].number)
		GemRB.DragItem (key[0], key[1], item["ItemResRef"], 0)
		self.note = ""
		if GemRB.IsDraggingItem ():
			self.origin = key
			self.held = self.sell.pop (key, 0)
		else:
			self.note = T (6522)
		self.Update ()

	def Refuse (self, person):
		"""A dead character or one who is too far away gets no item: it goes back to its owner. Gives True then."""
		if person.far:
			self.note = T (Loot.FAR, person.name)
			self.PutBack ()
			return True
		# the dead state comes only after the death animation
		if person.Alive () and GemRB.GetPlayerStat (person.pc, IE_HITPOINTS) > 0:
			return False
		self.note = T (6523, person.name)
		self.PutBack ()
		return True

	def PutDown (self, person, i):
		"""A click on a backpack slot with an item on the pointer"""
		if not GemRB.IsDraggingItem () or self.Refuse (person):
			return
		number = person.cells[i].number
		if number is None:
			return
		held = GemRB.GetSlotItem (0, 0)
		item = person.Item (i)
		data = GemRB.GetItem (held["ItemResRef"])
		stack = item and IsStack (data) and item["ItemResRef"].upper () == held["ItemResRef"].upper ()
		count = held["Usages0"]
		if stack:
			count = min (count, data["MaxStackAmount"] - item["Usages0"])
			if count <= 0:
				self.note = T (6028)
				self.Update ()
				return
		if self.origin and person.pc != self.origin[0]:
			load = GemRB.GetPlayerStat (person.pc, IE_ENCUMBRANCE) + Loot.GetWeight (held, count)
			if item and not stack:
				load -= Loot.GetWeight (item)
			if load > GemRB.GetMaxEncumbrance (person.pc):
				self.note = T (6029, person.name)
				self.Update ()
				return
		self.note = ""
		key = (person.pc, number)
		result = GemRB.DropDraggedItem (*key, 1)
		if result:
			# the items on You sell stay there in their new slots
			there = self.sell.get (key, 0)
			mine = min (self.held, count) if stack else self.held
			self.held = self.held - mine if stack else there
			if person.Alive ():
				self.Mark (key, there + mine if stack else mine)
		if not GemRB.IsDraggingItem ():
			self.origin = None
			self.held = 0
		self.Update ()

	def PutInBackpack (self, pc):
		"""A click on a character with an item on the pointer: the first free slot"""
		if not GemRB.IsDraggingItem ():
			return
		person = self.people[pc - 1]
		if self.Refuse (person):
			return
		free = GemRB.GetSlots (pc, SLOT_INVENTORY, -1)
		if not free:
			self.note = T (6524, person.name)
			self.Update ()
			return
		for i, cell in enumerate (person.cells):
			if cell.number == free[0]:
				self.PutDown (person, i)
				return

	def PutBack (self):
		"""The item on the pointer goes back to its slot"""
		if not GemRB.IsDraggingItem () or not self.origin:
			return
		pc, slot = self.origin
		GemRB.DropDraggedItem (pc, slot, 1)
		if GemRB.IsDraggingItem ():
			GemRB.DropDraggedItem (pc, -3, 1)
		else:
			self.Mark (self.origin, self.held)
		if not GemRB.IsDraggingItem ():
			self.origin = None
			self.held = 0
		self.Update ()

	def ShowInfo (self, slot):
		if not slot or GemRB.IsDraggingItem ():
			return
		InventoryCommon.DisplayItem (slot, True)
		# nobody has the item in the hand: no button Identify
		window = GemRB.GetView ("GUIINV", 5)
		button = window.GetControl (8) if window else None
		if button:
			button.SetText ("")
			button.SetState (IE_GUI_BUTTON_LOCKED)
			button.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_SET)
			button.OnPress (None)

	def Trade (self):
		buy, sell = self.Totals ()
		gold = GemRB.GameGetPartyGold ()
		if GemRB.IsDraggingItem () or gold + sell < buy:
			return
		# all prices are from before the trade
		sales = [(key, number, self.SellValue (key)) for key, number in self.sell.items ()]
		purchases = [(index, number, self.Goods (index)) for index, number in self.buy.items ()]

		# Sell first: the slots get free. New goods go to the end, so the indices of the others stay.
		# The bags come before the backpacks: a bag can be on You sell too. From the end: an item that is sold out leaves the bag.
		for (ref, i), number, value in sorted ((sale for sale in sales if sale[0][0] in self.bags), key = lambda sale: sale[0], reverse = True):
			GemRB.LoadRighthandStore (ref)
			GemRB.SetPurchasedAmount (i, number, GUISTORE.STORE_BAG)
			if GemRB.ChangeStoreItem (self.bags[ref].pc, i, SHOP_SELL):
				gold += value
			else:
				GemRB.SetPurchasedAmount (i, 0, GUISTORE.STORE_BAG)
		GemRB.CloseRighthandStore ()
		for (pc, slot), number, value in sales:
			if pc in self.bags:
				continue
			item = GemRB.GetSlotItem (pc, slot)
			part = number if IsStack (GemRB.GetItem (item["ItemResRef"])) and number < item["Usages0"] else 0
			if GemRB.ChangeStoreItem (pc, slot, SHOP_SELL, part):
				gold += value
		self.sell = {}

		buyers = [self.pc] + [person.pc for person in self.people if person.pc != self.pc and person.Able ()]
		left = []
		# from the end: goods that are sold out leave the list
		for index, number, goods in sorted (purchases, key = lambda purchase: -purchase[0]):
			rest = number
			for pc in buyers:
				GemRB.SetPurchasedAmount (index, rest)
				if GemRB.ChangeStoreItem (pc, index, SHOP_BUY):
					gold -= goods["Price"] * rest
					rest = 0
					break
				still = GemRB.GetStoreItem (index)["Purchased"]
				gold -= goods["Price"] * (rest - still)
				rest = still
			if rest:
				GemRB.SetPurchasedAmount (index, 0)
				left.append ((goods, rest))
		GemRB.GameSetPartyGold (max (0, gold))
		GemRB.PlaySound (DEF_SOLD)

		self.ReadGoods ()
		for bag in self.bags.values ():
			bag.Read (self)
		self.buy = {}
		for old, number in left:
			# the goods can have a new index now
			same = [goods for goods in self.goods if all (goods["Slot"][key] == old["Slot"][key] for key in ("ItemResRef", "Usages0", "Flags"))]
			if same:
				self.buy[same[0]["Index"]] = number
		self.note = T (6526) if left else ""
		self.Update ()

	def Keep (self):
		"""This screen opens again as it is now"""
		bags = [(bag.ref, bag.pc, bag.slot, bag.open) for bag in self.bags.values ()]
		Saved[self.ACTION] = (self.tab, self.buy, self.sell, self.signs, self.pc, bags)

	def Leave (self, index, action):
		"""A different part of the store. Buy, sell and identify are screens of this window, the others are classic."""
		global Window
		if GemRB.IsDraggingItem () or action == self.ACTION:
			return
		self.Keep ()
		self.Close ()
		if action in SCREENS:
			Window = SCREENS[action] ()
			return
		GemRB.SetVar ("Action", index)
		# SetVarAssoc also sets the variable: in a loop, the last button becomes the selected one
		for i, button in enumerate (GUISTORE.Buttons):
			if self.store["StoreButtons"][i] is not None:
				button.SetState (IE_GUI_BUTTON_SELECTED if i == index else IE_GUI_BUTTON_ENABLED)
		GUISTORE.store_funcs[action] ()

	def IsMarked (self):
		"""Tells if an item is marked, here or on the other screen"""
		return bool (self.buy or self.sell or IsSaved ())

	def Done (self):
		"""Ends the visit. Marks are lost then: the player must confirm this"""
		self.PutBack ()
		if self.IsMarked ():
			self.popup = CloseWindow (self)
		else:
			self.End ()

	def End (self):
		self.Close ()
		GUISTORE.CloseStoreWindow ()

	def Close (self):
		if self.popup:
			self.popup.Close ()
		if self.Window:
			window = self.Window
			self.PutBack ()
			self.Window = None
			window.Close ()
		self.Forget ()

	def Forget (self):
		global Window
		if Window is self:
			Window = None

	def Closed (self):
		if self.Window:
			self.PutBack ()
			self.Window = None
		self.Forget ()

class IdentifyWindow (TradeWindow):
	"""Identify: the left side is the shelf of the items to identify, the backpacks give the items.
	With no item on the shelf, it lists the items of the last Identify with their new names."""
	ACTION = 1
	TITLE = 6512
	BUTTONS = ((6513, 192), (6512, 136))

	def MakeLeft (self):
		self.unknown = set ()
		self.found = [] # the items of the last Identify: (character, slot), the content of the slot
		self.hover = False
		self.shelfTitle = self.Text ((self.lx + 12, self.top + 10, self.lw - 24, 24), "STONESML", CENTER, Loot.LIGHT)
		self.listTop = self.top + 40
		self.cols = 2 if self.lw >= 600 else 1
		self.cw = (self.lw - 36) // self.cols
		self.goods = []
		self.MakeList ()
		self.List.SetSize (self.lw - 18, self.top + self.ph - 8 - self.listTop)

	def MakeActions (self, mid, right, widths):
		left = right - 8 - widths[1]
		self.identify, self.identifyState = self.TextButton (self.Window, (left, mid - 18, widths[1], 36), T (6512), lambda: self.Identify ())
		left -= 8 + widths[0]
		self.add, self.addState = self.TextButton (self.Window, (left, mid - 18, widths[0], 36), T (6513), lambda: self.AddAll ())
		self.add.SetAction (lambda: self.Hover (True), IE_ACT_MOUSE_ENTER)
		self.add.SetAction (lambda: self.Hover (False), IE_ACT_MOUSE_LEAVE)
		return left

	def ReadGoods (self):
		"""The rows of the shelf"""
		self.store = GUISTORE.Store = GemRB.GetStore ()
		self.goods = []
		self.byIndex = {}
		for key in self.sell:
			slot = GemRB.GetSlotItem (*key)
			if not slot:
				continue
			item = GemRB.GetItem (slot["ItemResRef"])
			self.goods.append ({ "Index" : key, "PC" : key[0], "Slot" : slot, "Name" : NameOf (slot, item), "Tab" : "All",
				"Price" : self.store["IDPrice"], "Amount" : -1, "Note" : GemRB.GetPlayerName (key[0], 0) })
			self.byIndex[key] = self.goods[-1]
		if self.goods:
			return
		for key, slot in self.found:
			# the item can have a different owner now
			now = GemRB.GetSlotItem (*key)
			there = now and now["ItemResRef"] == slot["ItemResRef"]
			self.goods.append ({ "Index" : key, "PC" : key[0], "Slot" : slot, "Name" : NameOf (slot, GemRB.GetItem (slot["ItemResRef"])), "Tab" : "All",
				"Price" : None, "Amount" : -1, "Note" : GemRB.GetPlayerName (key[0], 0) if there else "" })
			self.byIndex[key] = self.goods[-1]

	def Blocked (self, key, item):
		return False

	def Look (self, person, cell):
		key = (person.pc, cell.number)
		unknown = key in self.unknown
		if person.far:
			return False, "", True, False
		return unknown and (self.hover or key in self.sell), "", bool (cell.item) and not unknown, False

	def Update (self):
		self.Check ()
		self.unknown = set ()
		for person in self.people:
			person.Read (self)
			self.unknown.update ((person.pc, cell.number) for cell in person.cells
				if cell.item and not person.far and GemRB.IsValidStoreItem (person.pc, cell.number, GUISTORE.ITEM_PC) & SHOP_ID)
		self.Refresh ()

	def Cost (self):
		return self.store["IDPrice"] * len (self.sell)

	def Refresh (self):
		self.ReadGoods ()
		self.UpdateGoods ()
		for person in self.people:
			person.Show (self)
		if self.sell:
			title = T (6527, len (self.sell))
		elif self.found:
			title = T (6531, len (self.found))
		else:
			title = T (6528)
		self.shelfTitle.SetText (title)
		poor = self.ShowGold (-self.Cost (), bool (self.sell))
		self.identifyState (False, bool (self.sell) and not poor)
		self.addState (False, bool (self.unknown.difference (self.sell)))

	def Hover (self, on):
		"""The mouse on Add Unidentified shows all the items that it adds"""
		if self.Window and on != self.hover:
			self.hover = on
			for person in self.people:
				person.Show (self)

	def AddAll (self):
		if GemRB.IsDraggingItem ():
			return
		for key in sorted (self.unknown.difference (self.sell)):
			self.Mark (key, 1)
		self.note = ""
		self.Refresh ()

	def PressItem (self, person, slot, item):
		key = (person.pc, slot)
		self.note = ""
		if key in self.sell:
			del self.sell[key]
		elif key in self.unknown:
			self.Mark (key, 1)
		else:
			self.note = T (6525)
		self.Refresh ()

	def DoubleItem (self, person, slot, item):
		pass # the first click of the two did it

	def Buy (self, key):
		"""A click on a row of the shelf takes the item off. A click on an identified item shows its description."""
		if GemRB.IsDraggingItem ():
			self.PutBack ()
			return
		if key not in self.sell:
			self.ShowInfo (self.Goods (key)["Slot"])
			return
		self.sell.pop (key, None)
		self.note = ""
		self.Refresh ()

	def BuyMany (self, key):
		pass

	def Identify (self):
		cost = self.Cost ()
		gold = GemRB.GameGetPartyGold ()
		if GemRB.IsDraggingItem () or not self.sell or gold < cost:
			return
		for key in self.sell:
			GemRB.ChangeStoreItem (*key, SHOP_ID)
		self.found = [(key, GemRB.GetSlotItem (*key)) for key in self.sell]
		GemRB.GameSetPartyGold (gold - cost)
		GemRB.PlaySound (DEF_SOLD)
		self.sell.clear ()
		self.note = ""
		self.Update ()

SCREENS = { 0 : TradeWindow, 1 : IdentifyWindow }

def MakePopup (number, alias, w, h):
	"""An empty window above the trade window, with a dark panel and a strip for buttons"""
	W = GemRB.GetSystemVariable (SV_WIDTH)
	H = GemRB.GetSystemVariable (SV_HEIGHT)
	window = GemRB.CreateView (number, IE_GUI_WINDOW, { 'x' : (W - w) // 2, 'y' : (H - h) // 2, 'w' : w, 'h' : h })
	window.AddAlias (alias)
	window.SetFlags (WF_BORDERLESS | WF_ALPHA_CHANNEL, OP_OR)
	parts = [Frame ("GMPWMSG8", (300, 12, 190, 70), (0, 0, w, h), (40, 20, 40, 20))]
	for i, alpha in enumerate ((255, 160, 80)):
		parts += Border (i, i, w - 2 * i, h - 2 * i, 170, 140, 90, alpha)
	parts.append (Loot.Panel (12, 12, w - 24, h - 68))
	window.SetBackground (GemRB.ComposeSprite (w, h, parts))
	return window

class CloseWindow:
	"""The question before the store closes and the marks are lost. trade: the window below it, None for a classic part of the store"""
	TITLE, TEXT, BUTTON = 6532, 6533, 204
	def __init__ (self, trade = None):
		self.trade = trade
		self.front = {}
		w, h = 340, 172
		self.Window = Window = MakePopup (902, "WIN_TRADE_CLOSE", w, h)
		title = self.AddLabel (Window, (0, 27, w, 22), "STONESML", CENTER)
		title.SetColor (Loot.YELLOW)
		title.SetText (T (self.TITLE))
		text = self.AddLabel (Window, (28, 53, w - 56, 48), "NORMAL", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
		text.SetColor (Loot.LIGHT)
		text.SetText (T (self.TEXT))
		self.TextButton (Window, (w // 2 - 124, h - 48, 116, 36), T (self.BUTTON), lambda: self.Confirm ())[0].MakeDefault ()
		self.TextButton (Window, (w // 2 + 8, h - 48, 116, 36), T (203), lambda: self.Close ())[0].MakeEscape ()
		Window.ShowModal (MODAL_SHADOW_GRAY)

	NewID = TradeWindow.NewID
	InFront = Loot.LootWindow.InFront
	AddButton = Loot.LootWindow.AddButton
	AddLabel = Loot.LootWindow.AddLabel
	TextButton = TradeWindow.TextButton

	def Confirm (self):
		self.Close ()
		GUISTORE.CloseStoreWindow ()

	def Close (self):
		if self.Window:
			window = self.Window
			self.Window = None
			if self.trade:
				self.trade.popup = None
			window.Close ()

class StealWindow (CloseWindow):
	"""The question before a theft that can close the store. steal: does the theft"""
	TITLE, TEXT, BUTTON = 6534, 6535, 6536
	def __init__ (self, steal):
		self.steal = steal
		super ().__init__ ()

	def Confirm (self):
		self.Close ()
		self.steal ()

class AmountWindow:
	"""How many of a stack: a slider, a button for one step on each side, three arrows (none, half, all)
	and a field for the number"""
	def __init__ (self, trade, slot, name, number, most, change, base, buying, confirm):
		self.trade = trade
		self.most = most
		self.change = change
		self.base = base
		self.buying = buying
		self.confirm = confirm
		self.value = min (most, max (0, number))
		self.front = {}

		w, h = 256, 267 # the same space on all sides of the content
		self.Window = Window = MakePopup (901, "WIN_AMOUNT", w, h)

		title = self.AddLabel (Window, (0, 27, w, 22), "STONESML", CENTER)
		title.SetColor (Loot.YELLOW)
		title.SetText (T (6529))
		cell = Cell (self, Window, False)
		cell.Place ((w - SLOT) // 2, 53)
		cell.Show (slot, trade.pc, True)
		label = self.AddLabel (Window, (16, 57 + SLOT, w - 32, 16), "NORMAL", CENTER)
		label.SetColor (Loot.LIGHT)
		label.SetText (GemRB.FitText (name, "NORMAL", w - 32, 1))

		# The slider of the settings: the picture becomes higher to the right, so its size cannot change.
		# The knob moves over 100 pixels and stops at the numbers.
		self.positions = 101
		x = (w - 130) // 2
		GemRB.SetVar ("TradeCount", self.Position ())
		self.slider = Window.CreateSlider (self.NewID (), x, 117, 130, 25, "GUISLDR", "SLDRSTAR", 14, 6, 1, self.positions)
		self.slider.SetVarAssoc ("TradeCount", 1)
		self.slider.OnChange (lambda: self.Slide ())

		self.arrows = []
		for value in (0, (most + 1) // 2, most):
			cx = x + 14 + 8 + 100 * value // most # 8: the half of the knob
			button = self.AddButton (Window, (cx - 12, 144, 24, 16))
			button.OnPress (lambda _, value = value: self.Set (value))
			label = self.AddLabel (Window, (cx - 20, 161, 40, 14), "NORMAL", CENTER)
			label.SetColor (Loot.LIGHT)
			label.SetText (str (value))
			self.arrows.append ((value, button))

		self.steps = []
		for step, bx in ((-1, x - 30), (1, x + 130 + 6)):
			button = self.AddButton (Window, (bx, 121, 24, 16))
			button.OnPress (lambda _, step = step: self.Step (step))
			self.steps.append ((step, button))
		self.MakeField (w, 177)

		self.ok, self.okState = self.TextButton (Window, (22, h - 48, 100, 36), T (208), lambda: self.Confirm ())
		self.ok.MakeDefault ()
		cancel = self.TextButton (Window, (w - 122, h - 48, 100, 36), T (203), lambda: self.Close ())[0]
		cancel.MakeEscape ()
		self.Update ()
		Window.ShowModal (MODAL_SHADOW_GRAY)
		self.field.Focus ()

	NewID = TradeWindow.NewID
	InFront = Loot.LootWindow.InFront
	AddButton = Loot.LootWindow.AddButton
	AddLabel = Loot.LootWindow.AddLabel
	TextButton = TradeWindow.TextButton

	def MakeField (self, w, y):
		"""The number in a field and the text around it"""
		before, after = T (6530, "\n", self.most).split ("\n")
		widths = [GemRB.GetTextWidth (text, "STONESML") for text in (before, "0" * len (str (self.most)), after)]
		widths[1] += 20
		x = (w - sum (widths)) // 2
		self.texts = []
		for text, left, width in ((before, x, widths[0]), (after, x + widths[0] + widths[1], widths[2])):
			label = self.AddLabel (self.Window, (left, y, width + 4, 22), "STONESML", LEFT)
			label.SetText (text)
			self.texts.append (label)
		x += widths[0]
		box = self.AddButton (self.Window, (x, y, widths[1], 22))
		box.SetBackground (Loot.NotePicture (widths[1], 22, 200))
		# twice the digits: the first digit that the player types comes behind the old number and replaces it
		self.field = self.InFront (self.Window, self.Window.CreateTextEdit (self.NewID (), x, y, widths[1], 22, "STONESML", 2 * len (str (self.most)), 7, 3))
		self.field.SetFlags (IE_GUI_TEXTEDIT_NUMERIC | IE_GUI_TEXTEDIT_KEEP_FOCUS | IE_GUI_TEXTEDIT_CURSOR_AT_END, OP_SET)
		self.field.OnChange (lambda: self.Type ())
		self.field.OnCursor (lambda: self.Restart ())
		self.shown = None # the number and the color of the field

	def Restart (self):
		"""The next digit starts a new number"""
		self.fresh = True

	def Type (self):
		"""The player changed the text of the field"""
		text = self.field.QueryText ()
		digits = "".join (c for c in text if c in "0123456789")
		old = self.shown[0]
		if digits == old: # a letter or a space has no effect
			if text != digits:
				self.field.SetText (digits)
			return
		if self.fresh and len (digits) > len (old):
			digits = digits[len (old):]
		self.fresh = False
		self.value = min (self.most, int (digits or 0))
		self.ShowPosition ()
		self.Update (digits)

	def Position (self):
		return round (self.value * (self.positions - 1) / self.most)

	def Slide (self):
		position = GemRB.GetVar ("TradeCount") or 0
		self.Set (round (position * self.most / (self.positions - 1)))

	def Step (self, step):
		self.Set (min (self.most, max (0, self.value + step)))

	def Set (self, value):
		self.value = value
		self.ShowPosition ()
		self.Update ()

	def ShowPosition (self):
		GemRB.SetVar ("TradeCount", self.Position ())
		self.slider.SetVarAssoc ("TradeCount", 1)

	def Update (self, typed = None):
		"""typed: the digits that the player typed. None: the next digit starts a new number"""
		# the gold does not show: a red number tells that the party cannot pay
		poor = self.buying and self.base + self.change (self.value) < 0
		for value, button in self.arrows:
			button.SetBackground (ArrowPicture (value == self.value))
		for step, button in self.steps:
			enabled = self.value > 0 if step < 0 else self.value < self.most
			button.SetBackground (StepPicture (step > 0, enabled))
			button.SetDisabled (not enabled)
		if typed is None:
			self.Restart ()
		color = Loot.RED if poor else Loot.YELLOW
		for label in self.texts:
			label.SetColor (color)
		# an empty field stays empty
		text = "" if typed == "" else str (self.value)
		if (text, poor) != self.shown or text != self.field.QueryText ():
			self.shown = (text, poor)
			self.field.SetColor (color)
			self.field.SetText (text)
		self.okState (False, not poor)

	def Confirm (self):
		if self.buying and self.base + self.change (self.value) < 0:
			return
		self.Close ()
		self.confirm (self.value)

	def Close (self):
		if self.Window:
			window = self.Window
			self.Window = None
			self.trade.popup = None
			window.Close ()
