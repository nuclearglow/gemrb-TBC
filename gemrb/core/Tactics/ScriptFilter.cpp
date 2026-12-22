/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "ScriptFilter.h"

#include "Interface.h"
#include "Planner.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GSUtils.h"
#include "Scriptable/Actor.h"

#include <map>
#include <string>

namespace GemRB::Tactics {

namespace {

	const Scriptable* filtered = nullptr;
	std::map<ScriptID, uint64_t> ran;

	// Start of the names of the actions that are a part of combat. All other actions are story actions.
	const char* const COMBAT[] = {
		"attack", "forceattack", "spell(", "spellres(", "spellnodec", "spellpoint", "spellwait",
		"useitem", "moveto", "runaway", "randomwalk", "randomfly", "wait", "smallwait", "equip",
		"xequip", "selectweaponability", "nidspecial", "face", "turn(", "hide(", "playbardsong"
	};

	bool IsCombat(const Action* action)
	{
		std::string name = actionsTable->GetValue(action->actionID);
		for (char& letter : name) letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
		for (const char* start : COMBAT) {
			if (name.rfind(start, 0) == 0) return true;
		}
		return false;
	}

}

void StopCombatOrder(Actor* actor)
{
	const Action* action = actor->GetCurrentAction();
	if (!action) action = actor->GetNextAction();
	if (action && !IsCombat(action)) return;
	actor->Stop();
}

void ForgetScripts()
{
	ran.clear();
}

bool StartScript(Actor* actor)
{
	const TurnBasedCombatManager& tbc = core->tbcManager;
	if (tbc.currentTurnBasedActor != actor || tbc.opportunity) return false;
	uint64_t& last = ran[actor->GetGlobalID()];
	const uint64_t key = (static_cast<uint64_t>(tbc.roundTurnBased) << 40) | (static_cast<uint64_t>(tbc.currentTurnBasedList) << 32) | actor->GetGlobalID();
	if (last == key) return false;
	last = key;
	// a spell that is not complete keeps its action
	if (actor->CurrentActionState && actor->CastingSpell) return false;
	// an old combat order must not go on before the new decision
	StopCombatOrder(actor);
	// the script runs only in the first turn of a round
	if (tbc.currentTurnBasedList != 0) return false;
	filtered = actor;
	return true;
}

void EndScript()
{
	filtered = nullptr;
}

bool DropsAction(const Scriptable* sender, const Action* action)
{
	if (!filtered || sender != filtered) return false;
	if (!IsCombat(action)) return false;
	if (TBXEnabled()) TBXLog(fmt::format("SCRIPT-DROP {}#{} {}", sender->GetScriptName().c_str(), sender->GetGlobalID(), actionsTable->GetValue(action->actionID)));
	return true;
}

}
