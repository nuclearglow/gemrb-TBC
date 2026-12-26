# GemRB - Infinity Engine Emulator
# SPDX-License-Identifier: GPL-2.0-or-later

# LootWindow.py - bgturn: one window for all loot in a circle on the ground.
# LootCircle.cpp opens it. Left: the bodies and the items. Right: the party.

import GemRB
import GameCheck
import InventoryCommon
from GUIClasses import Scrollable
from GUIDefines import *
from ie_stats import *
from ie_slots import SLOT_INVENTORY

COLUMNS = 10 # the most slots in one line of the loot
SLOT = 42 # pixels
PC_ROW = 88
FACE = (38, 60)
STEP = 66 # pixels for one step of the mouse wheel, the height of a row with one line
GOLD = "MISC07"

def RGBA (r, g, b, a = 255):
	return { 'r' : r, 'g' : g, 'b' : b, 'a' : a }

LIGHT = RGBA (222, 222, 222)
YELLOW = RGBA (255, 204, 104)
DIM = RGBA (140, 132, 120)
HELP = RGBA (248, 220, 196)
RED = RGBA (255, 120, 90)
TITLE = RGBA (200, 210, 225)
BLACK = RGBA (0, 0, 0)
NONE = RGBA (0, 0, 0, 0)
SELECTED = RGBA (18, 46, 24)
SIDES = (YELLOW, RED, RGBA (110, 230, 150), RGBA (120, 220, 235)) # items, enemy, friend, neutral
SIDE_NAMES = (("Enemy", "Enemies"), ("Friend", "Friends"), ("Neutral", "Neutrals"))

FAR = "%s is too far away"
ILL = "%s is in no condition to loot"

Loot = None # the open window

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

def Panel (x, y, w, h):
	if GameCheck.IsBG1 ():
		return Frame ("GOPSNDSB", (10, 255, 332, 86), (x, y, w, h), (4, 4, 4, 4))
	return Frame ("GUISTROB", (16, 104, 164, 123), (x, y, w, h), (9, 9, 9, 9))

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

def IsValuable (slot):
	"""Gold, quest items, items that are not identified, and items of the set value in gold for each pound"""
	item = GemRB.GetItem (slot["ItemResRef"])
	if slot["ItemResRef"].upper () == GOLD or slot["Flags"] & IE_INV_ITEM_CRITICAL or IsUnknown (slot, item):
		return True
	price = item["Price"]
	weight = item["Weight"]
	return price > 0 and (weight <= 0 or price >= weight * GetRatio ())

def GetRatio ():
	return min (50, max (1, GemRB.GetVar ("Loot Valuables Ratio") or 5))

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

	def Show (self, y, row):
		"""Shows the loot of a body at this height. Gives the height of the row."""
		loot = self.loot
		items = row["Items"]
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
			self.slots.append (ItemSlot (loot, loot.List, True))
		for i, slot in enumerate (self.slots):
			if i < lines * cols:
				self.Place (slot.button, 51 + i % cols * SLOT, y + 18 + i // cols * SLOT)
				slot.Show (items[i] if i < len (items) else None, loot.pc)
			else:
				self.Hide (slot.button)
		return 24 + SLOT * lines

class ItemSlot:
	def __init__ (self, loot, parent, take, pos = (0, 0)):
		self.loot = loot
		self.item = None
		self.shown = 0
		self.take = take
		self.button = button = loot.AddButton (parent, pos + (SLOT, SLOT))
		button.SetSprites ("STONSLOT", 0, 0, 0, 0, 0)
		button.SetFlags (IE_GUI_BUTTON_NO_IMAGE, OP_NAND)
		button.OnMouseEnter (lambda: loot.ShowTip (self))
		button.OnMouseLeave (lambda: loot.HideTip (self))
		button.OnRightPress (lambda: loot.ShowInfo (self.item))
		if take:
			button.OnPress (lambda: loot.TakeOne (self.item))

	def Show (self, item, pc):
		shown = (pc, item["ItemResRef"], item["Usages0"], item["Flags"]) if item else None
		self.item = item
		if shown == self.shown:
			return
		self.shown = shown
		InventoryCommon.UpdateInventorySlot (pc, self.button, item, "container")
		self.button.SetTooltip ("")

class PartyRow:
	def __init__ (self, loot, pc, y):
		self.loot = loot
		self.pc = pc
		self.name = GemRB.GetPlayerName (pc, 0)
		view = loot.Party
		press = lambda: loot.Select (pc)
		self.back = loot.AddButton (view, (0, y - 2, 488, 87))
		self.back.OnPress (press)
		self.face = loot.AddButton (view, (3, y + 10, FACE[0] + 4, FACE[1] + 4))
		self.face.OnPress (press)
		self.label = loot.AddLabel (view, (48, y, 98, 26), "NORMAL", IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
		self.label.SetText (GemRB.FitText (self.name, "NORMAL", 94, 2))
		self.bag = loot.AddButton (view, (68, y + 25, 58, 61))
		self.bag.SetPicture (GemRB.GetSprite ("CONTBACK", -1, 0, 0))
		self.bag.OnPress (press)
		self.load = loot.AddLabel (view, (52, y + 29, 60, 10), "NUMBER", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.limit = loot.AddLabel (view, (85, y + 76, 56, 10), "NUMBER", IE_FONT_ALIGN_RIGHT | IE_FONT_ALIGN_TOP | IE_FONT_SINGLE_LINE)
		self.slots = [ItemSlot (loot, view, False, (147 + i % 8 * SLOT, y + i // 8 * SLOT)) for i in range (16)]
		for slot in self.slots:
			slot.button.OnPress (press)
		self.why = loot.AddButton (view, (151, y + 27, 328, 30))
		self.why.SetFont ("NORMAL")
		self.why.SetColor (HELP)
		picture = GemRB.ComposeSprite (328, 30, [Fill ((0, 0, 328, 30), 12, 10, 8, 215)] + Border (0, 0, 328, 30, 140, 120, 80))
		self.why.SetBackground (picture)
		portrait = GemRB.GetPlayerPortrait (pc, 1)["Sprite"] or GemRB.GetSprite ("NOPORTSM")
		place = (2, 2) + FACE
		part, dark = [[(portrait, None, place, None, light)] if portrait else [] for light in (1.0, 0.4)]
		self.faces = [FacePicture (part, (120, 100, 66)), FacePicture (part, (40, 255, 40)), FacePicture (dark, (70, 64, 54))]
		self.Update ()

	def Update (self):
		loot = self.loot
		state = GemRB.GetLootState (self.pc, *loot.centre)
		self.able = state == 0
		selected = self.able and loot.pc == self.pc
		self.back.SetBackground (SELECTED if selected else NONE)
		self.face.SetPicture (self.faces[1 if selected else 0 if self.able else 2])
		self.label.SetColor (DIM if not self.able else YELLOW if selected else LIGHT)
		load = GemRB.GetPlayerStat (self.pc, IE_ENCUMBRANCE)
		limit = GemRB.GetMaxEncumbrance (self.pc)
		self.load.SetText ("%d:" % load)
		self.load.SetFont ("NUMBER3" if load > limit else "NUMBER2" if load > limit * 0.8 else "NUMBER")
		self.limit.SetText ("%d:" % limit)

		identify = GemRB.GetVar ("GUIEnhancements") & GE_TRY_IDENTIFY_ON_TRANSFER
		slots = GemRB.GetSlots (self.pc, SLOT_INVENTORY, 0)
		for i, slot in enumerate (self.slots):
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
		self.busy = False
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
		parts = WindowParts (w, h) + [Panel (x, 80, lw, panel), Panel (rx, 80, rw, panel)]
		bw = 168 if w >= 1000 else 150
		bx = w - x - 3 * bw - 12 # the first button
		if GameCheck.IsBG1 ():
			# text is hard to read on the stone
			parts += [Panel ((w - 680) // 2, 59, 680, 20), Panel (x, h - 59, bx - x - 8, 48)]
		Window.SetBackground (GemRB.ComposeSprite (w, h, parts))

		center = IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE
		label = self.AddLabel (Window, (0, 14 if GameCheck.IsBG1 () else 7, w, 28), "REALMS", center)
		label.SetColor (TITLE)
		label.SetText ("LOOT" if GameCheck.IsBG1 () else "Loot")
		self.Subtitle = self.AddLabel (Window, (90, 58 if GameCheck.IsBG1 () else 45, w - 180, 20), "STONESML", center)
		self.Subtitle.SetColor (LIGHT)

		self.List = self.AddView (Window, IE_GUI_SCROLLVIEW, { 'x' : x + 9, 'y' : 89, 'w' : lw - 18, 'h' : panel - 18 }, (STEP,))
		self.Party = self.AddView (Window, IE_GUI_SCROLLVIEW, { 'x' : rx + 9, 'y' : 89, 'w' : rw - 18, 'h' : panel - 18 }, (PC_ROW,))
		self.people = [PartyRow (self, pc, 2 + i * PC_ROW) for i, pc in enumerate (party)]

		self.pictures = [ButtonPicture (bw, 36, light) for light in (1.0, 1.35, 0.6)]
		for i, (text, press) in enumerate ((("Take All", lambda: self.TakeAll ()), ("Take Valuables", lambda: self.TakeValuables ()), ("Close", lambda: self.Close ()))):
			button = self.AddButton (Window, (bx + i * (bw + 6), h - 53, bw, 36))
			self.SetUpButton (button, text)
			button.OnPress (press)
		button.MakeEscape ()

		self.Message = self.AddLabel (Window, (x + 6, h - 56, bx - x - 16, 44), "NORMAL", IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE)
		self.messageWidth = bx - x - 16
		self.ShowHelp ()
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

	def SetUpButton (self, button, text):
		def Show (hot):
			button.SetBackground (self.pictures[1 if hot else 0])
			button.SetColor (YELLOW if hot else LIGHT)
		button.SetFont ("STONESML")
		button.SetText (text)
		button.OnMouseEnter (lambda: Show (True))
		button.OnMouseLeave (lambda: Show (False))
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
		return rows

	def Update (self):
		"""Shows the loot and the party after a change. Closes the window if there is no loot."""
		self.HideTip (None)
		rows = self.GetRows ()
		if not rows:
			self.Close ()
			return False
		self.Subtitle.SetText (Summary (rows))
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
			Scrollable.Scroll (self.List, 0, 0, True)
		for person in self.people:
			person.Update ()
		return True

	def SetMessage (self, text, color = HELP):
		self.Message.SetColor (color)
		self.Message.SetText (GemRB.FitText (text, "NORMAL", self.messageWidth, 3) if "\n" not in text else text)

	def GetName (self, pc = None):
		return self.people[(pc or self.pc) - 1].name

	def ShowHelp (self):
		if any (person.able for person in self.people):
			self.SetMessage ("Click an item: %s takes it.\nRight click: information about the item." % self.GetName ())

	def Select (self, pc):
		if self.people[pc - 1].able:
			self.pc = pc
			self.Update ()
			self.ShowHelp ()

	def ShowSelected (self):
		"""Scrolls the party to the selected character"""
		y = self.people[self.pc - 1].back.GetWindowPos ()[1]
		top = 87
		bottom = 71 + self.panel
		if y < top:
			Scrollable.Scroll (self.Party, 0, top - y, True)
		elif y + PC_ROW > bottom:
			Scrollable.Scroll (self.Party, 0, bottom - y - PC_ROW, True)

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
		if slot.take and self.people[self.pc - 1].able:
			lines.append (("Click: %s takes it" % self.GetName (), YELLOW))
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

	def TakeOne (self, item):
		if not item or not self.people[self.pc - 1].able:
			return
		gold = item["ItemResRef"].upper () == GOLD
		result = GemRB.TakeLoot (self.pc, item["Pile"], item["Slot"])
		if not self.Update ():
			return
		if result <= 0:
			self.SetMessage ("The backpack of %s is full." % self.GetName (), RED)
		elif result == 1:
			self.SetMessage ("%s has no space for the rest." % self.GetName (), RED)
		elif gold:
			self.SetMessage ("The party has %d gold." % GemRB.GameGetPartyGold ())
		else:
			self.ShowHelp ()

	def TakeAll (self):
		self.TakeMany (lambda item: True, "There is no loot.")

	def TakeValuables (self):
		self.TakeMany (IsValuable, "There are no valuables here.")

	def TakeMany (self, wanted, nothing):
		people = [person.pc for person in self.people if person.able]
		if not people:
			return
		if self.pc in people:
			start = people.index (self.pc)
			people = people[start:] + people[:start]
		last = None
		taken = left = 0
		for row in GemRB.GetLoot (*self.centre, GetRadius ()):
			gone = 0 # the next slots move up after each item that goes away
			total = row["Count"]
			for item in row["Items"]:
				if not wanted (item):
					continue
				slot = item["Slot"] - gone
				rest = False
				gold = item["ItemResRef"].upper () == GOLD
				result = 0
				for pc in list (people):
					result = GemRB.TakeLoot (pc, row["Pile"], slot, True, taken > 0)
					if result > 0:
						taken += 1
						if not gold:
							last = pc
							# this character gets the next item
							start = people.index (pc)
							people = people[start:] + people[:start]
						if not rest:
							gone += 1
					if result == 1:
						# the rest is in the last slot
						rest = True
						slot = total - 1
					elif result == 2:
						total -= 1
						break
				if result != 2:
					left += 1
		if last:
			self.pc = last
		if not self.Update ():
			return
		self.ShowSelected ()
		if left:
			text = "There is not enough space for %s." % Count (left, "item", "items")
			if last:
				text += "\n%s is the last one that got an item." % self.GetName (last)
			self.SetMessage (text, RED)
		elif not taken:
			self.SetMessage (nothing)
		else:
			self.ShowHelp ()

	def Close (self):
		if self.Window:
			window = self.Window
			self.Window = None
			window.Close ()

	def Closed (self):
		global Loot
		self.Window = None
		Loot = None
		GemRB.GamePause (self.pause, 3)

def OpenLootWindow (x, y):
	"""Opens the window for the loot around this point of the map."""
	global Loot
	if Loot:
		return
	Loot = LootWindow ((x, y))
