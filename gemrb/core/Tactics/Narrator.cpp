/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "Narrator.h"

#include "ie_stats.h"

#include "DisplayMessage.h"
#include "Game.h"
#include "Interface.h"
#include "Knowledge.h"
#include "Map.h"
#include "Planner.h"
#include "TurnBasedCombatManager.h"

#include "Scriptable/Actor.h"

#include <map>

namespace GemRB::Tactics {

namespace {

	struct Condition {
		const char16_t* now = nullptr; // line when it starts
		const char16_t* turn = nullptr; // line for a lost turn
		const char16_t* over = nullptr; // line when it ends
	};

	// The most important condition first: only one is told.
	const Condition SLEEPS { u"falls asleep.", u"is asleep and loses the turn.", u"wakes up." };
	const Condition STUNNED { u"is stunned.", u"is stunned and loses the turn.", u"is no longer stunned." };
	const Condition HELD { u"is held.", u"is held and loses the turn.", u"can move again." };
	const Condition PANIC { u"panics.", nullptr, u"is calm again." };
	const Condition CONFUSED { u"is confused.", nullptr, u"is no longer confused." };
	const Condition BERSERK { u"goes berserk.", nullptr, u"is calm again." };

	struct Seen {
		const Condition* condition = nullptr;
		int round = 0;
	};
	std::map<ScriptID, Seen> seen;

	// The dead state starts only after the death animation. Until then, death itself changes the other states.
	bool Dead(const Actor* actor)
	{
		return (actor->GetInternalFlag() & IF_REALLYDIED) || (actor->GetStat(IE_STATE_ID) & STATE_DEAD);
	}

	const Condition* Current(const Actor* actor)
	{
		if (Dead(actor)) return nullptr;
		const ieDword state = actor->GetStat(IE_STATE_ID);
		if (state & STATE_SLEEP) return &SLEEPS;
		if (state & STATE_STUNNED) return &STUNNED;
		if (actor->GetStat(IE_HELD) || (state & STATE_HELPLESS)) return &HELD;
		if (state & STATE_PANIC) return &PANIC;
		if (state & STATE_CONFUSED) return &CONFUSED;
		if (state & STATE_BERSERK) return &BERSERK;
		return nullptr;
	}

}

void ForgetConditions()
{
	seen.clear();
}

bool Narrates()
{
	return Enabled() && core->IsTurnBased() && core->tbcManager.roundTurnBased > 0;
}

void Say(Actor* actor, const String& text)
{
	const Map* area = actor->GetCurrentArea();
	if (!actor->IsPC() && !(area && area->IsVisible(actor->Pos))) return;
	if (TBXEnabled()) TBXLog(fmt::format("SAY {}#{} {}", actor->GetScriptName().c_str(), actor->GetGlobalID(), fmt::WideToChar { text }));
	if (!core->HasFeedback(FT_STATES)) return;
	displaymsg->DisplayStringName(String(text), GUIColors::WHITE, actor);
}

bool HidesAction(const Scriptable* actor)
{
	if (!core->GetKeyActions() || !actor || actor->Type != ST_ACTOR) return false;
	const Actor* enemy = static_cast<const Actor*>(actor);
	if (enemy->IsPC() || enemy->GetStat(IE_EA) < EA_EVILCUTOFF) return false;
	return !core->HasFeedback(FT_ACTIONS);
}

void SayAction(Actor* actor, const String& text)
{
	if (!HidesAction(actor)) Say(actor, text);
}

SaveLog SaveLogLevel()
{
	switch (core->GetDictionary().Get("TB Saving Throw Log", 2)) {
		case 0:
			return SaveLog::Off;
		case 1:
			return SaveLog::Result;
		default:
			return SaveLog::Numbers;
	}
}

void Observe(Actor* actor)
{
	if (!Narrates()) return;
	const unsigned char stance = actor->GetStance();
	if (stance == IE_ANI_CONJURE || stance == IE_ANI_CAST) NoteCasting(actor);
	const int round = core->tbcManager.roundTurnBased;
	Seen& last = seen[actor->GetGlobalID()];
	if (last.round > round) last = Seen(); // a new fight
	last.round = round;
	const Condition* condition = Current(actor);
	if (condition == last.condition) return;
	if (condition) {
		Say(actor, condition->now);
	} else if (!Dead(actor)) {
		Say(actor, last.condition->over);
	}
	last.condition = condition;
}

void TurnStart(Actor* actor)
{
	const ieDword state = actor->GetStat(IE_STATE_ID);
	if (!Narrates() || state & STATE_DEAD) return;
	const Condition* condition = Current(actor);
	if (condition && condition->turn) {
		Say(actor, condition->turn);
	} else if (actor->InParty && state & STATE_FEEBLE) {
		// Panic and confusion give no action to a feebleminded member. Other feebleminded creatures can act.
		Say(actor, u"is feebleminded and loses the turn.");
	} else if (actor->LosesTurnToCharm()) {
		Say(actor, u"is charmed and loses the turn.");
	}
}

void SavingThrow(Actor* actor, const String& name, int roll, int needed)
{
	const char16_t* result = roll >= needed ? u"saved" : u"failed";
	const SaveLog level = SaveLogLevel();
	if (level == SaveLog::Numbers) {
		Say(actor, fmt::format(u"{} {}, needs {}: {}", name, roll, needed, result));
	} else if (level == SaveLog::Result) {
		Say(actor, fmt::format(u"{}: {}", name, result));
	}
}

}
