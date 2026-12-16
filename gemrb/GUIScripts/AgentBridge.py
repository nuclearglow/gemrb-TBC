# Helpers for the control pipe command "py". Only tests use this module.
import json
import os

import GemRB
from ie_stats import IE_HITPOINTS, IE_MAXHITPOINTS

_names = {}

def run(ident, code, folder):
	"""Run code. Write the result, or the error, to folder/ident.json."""
	_names.setdefault("GemRB", GemRB)
	_names.setdefault("bridge", __import__("AgentBridge"))
	try:
		try:
			value = eval(compile(code, "<py>", "eval"), _names)
		except SyntaxError:
			exec(compile(code, "<py>", "exec"), _names)
			value = None
		result = {"ok": True, "value": value}
	except Exception as error:
		result = {"ok": False, "error": repr(error)}

	path = os.path.join(folder, ident + ".json")
	with open(path + ".tmp", "w") as out:
		json.dump(result, out, default=repr)
	os.replace(path + ".tmp", path)

def state():
	"""The area and the party."""
	if not GemRB.GetView("GC"):
		return {"ingame": False}
	party = []
	for pc in range(1, GemRB.GetPartySize() + 1):
		party.append({
			"name": GemRB.GetPlayerName(pc),
			"hp": GemRB.GetPlayerStat(pc, IE_HITPOINTS),
			"maxhp": GemRB.GetPlayerStat(pc, IE_MAXHITPOINTS),
		})
	return {"ingame": True, "area": GemRB.GetCurrentArea().lower(), "party": party}

def tbc():
	"""The state of turn-based mode: enabled, active, round, countdown, actor, order."""
	return GemRB.GetTurnBasedState()

def next_rolls(rolls, actor=0):
	"""Set the next attack rolls (d20). actor: the party position or the global ID, 0 for each actor.
	An empty list removes the rolls. The game of the user has no control pipe, so it cannot use this."""
	GemRB.SetTestAttackRolls(actor, list(rolls))

def ui():
	"""The visible views as text, one line for each view. x y is the center: use it to click."""
	lines = []
	for view in GemRB.DumpViews():
		text = " ".join(view["text"].split())
		if view["type"] == "View" and not text:
			continue
		line = "%s%s %s:%d %d,%d %dx%d" % ("  " * view["depth"], view["type"], view["group"] or "-", view["id"] & 0xffffffff,
			view["x"] + view["w"] // 2, view["y"] + view["h"] // 2, view["w"], view["h"])
		if not view["enabled"]:
			line += " disabled"
		if len(text) > 200:
			# keep the end: the newest message is there
			text = text[:80] + " ... " + text[-120:]
		if text:
			line += ' "%s"' % text
		lines.append(line)
	return "\n".join(lines)

def at(x, y):
	"""True if the front window at x y has an enabled control there."""
	front = False
	found = False
	for view in GemRB.DumpViews():
		inside = 0 <= x - view["x"] < view["w"] and 0 <= y - view["y"] < view["h"]
		if view["depth"] == 0:
			if front:
				break
			front = inside
		elif front and inside and view["enabled"] and view["type"] not in ("View", "Text"):
			found = True
	return found

def goto(area, x, y):
	"""Move the first character to an area. Do not use GemRB.MoveToArea here:
	it stops the game when a script calls it from the control pipe."""
	GemRB.ExecuteString('LeaveAreaLUA("%s","",[%d.%d],0)' % (area, x, y), 1)

def saves():
	return [game.GetName() for game in GemRB.GetSaveGames()]

def load(name, tob=False):
	"""Load a saved game from the start menu.
	Set the campaign first, as the menu does (Start.RunStart2, Start2.LoadSingle).
	Without this, the expansion check after the load changes a SoA or BGT game to ToB.
	tob: load a Throne of Bhaal save."""
	import GameCheck
	import LoadScreen
	if GameCheck.HasTOB():
		if tob:
			GemRB.SetMasterScript("BALDUR25", "WORLDM25")
		else:
			GemRB.SetMasterScript("BALDUR", "WORLDMAP")
		GemRB.SetVar("oldgame", 0 if tob else 1)
		GemRB.SetVar("PlayMode", 2 if tob else 0)
	for game in GemRB.GetSaveGames():
		if game.GetName() == name:
			GemRB.LoadGame(game)
			LoadScreen.StartLoadScreen()
			GemRB.EnterGame()
			return True
	raise ValueError("no save with the name " + name)
