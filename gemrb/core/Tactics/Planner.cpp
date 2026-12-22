/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "Planner.h"

#include "ie_stats.h"

#include "Context.h"
#include "Game.h"
#include "Interface.h"
#include "Knowledge.h"
#include "Map.h"
#include "Narrator.h"
#include "Projectile.h"
#include "RNG.h"
#include "ScriptFilter.h"
#include "TurnBasedCombatManager.h"

#include "GameScript/GameScript.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace GemRB::Tactics {

namespace {

	// Chance in percent that an enemy picks one of the three best options and not the best one.
	constexpr int MISTAKE_PERCENT = 5;
	// Chance in percent that a panicked enemy runs away and does not stand still.
	constexpr int FLEE_PERCENT = 80;
	// Game ticks. A backoff after a collision takes at most 16 ticks.
	constexpr int STALL_TICKS = 60; // no step and no attack: the actor cannot get to its target
	constexpr int DONE_TICKS = 20; // nothing runs
	constexpr int NO_PLAN_TICKS = 60; // the script of the actor did not run
	constexpr int TURN_TICKS = 900; // a turn does not take longer
	constexpr int MISSILE_TICKS = 200; // the longest wait for a missile

	struct Plan {
		uint64_t turnKey = 0;
		bool planned = false;
		std::vector<Step> steps;
		size_t step = 0;
		bool issued = false; // the action of the step is in the queue
		std::vector<ScriptID> targets; // other targets for an attack, best first
		size_t target = 0;
		Point lastPos;
		Point startPos;
		Point orderPos; // place of the actor at the last order
		uint32_t progress = 0; // game time of the last movement or action
	};

	std::map<ScriptID, Plan> plans;

	uint64_t TurnKey(const Actor* actor)
	{
		const TurnBasedCombatManager& tbc = core->tbcManager;
		return (static_cast<uint64_t>(tbc.roundTurnBased) << 40) | (static_cast<uint64_t>(tbc.currentTurnBasedList) << 32) | actor->GetGlobalID();
	}

	uint32_t Now()
	{
		return core->GetGame()->GetGameTimeReal();
	}

	void Order(Actor* actor, Action* action)
	{
		actor->AddAction(action);
	}

	// Order a walk away from the threat: straight away first, then to the sides. False: there is no way.
	bool OrderFlee(Actor* actor, const Actor* threat)
	{
		Map* area = actor->GetCurrentArea();
		if (!area) return false;
		// The actor blocks its own place. A path search must not see this.
		area->ClearSearchMapFor(actor);
		const double away = std::atan2(actor->Pos.y - threat->Pos.y, actor->Pos.x - threat->Pos.x);
		for (int distance : { 350, 200, 100 }) {
			for (int turn : { 0, 40, -40, 80, -80, 120, -120 }) {
				const double angle = away + turn * M_PI / 180;
				const Point goal(actor->Pos.x + static_cast<int>(distance * std::cos(angle)), actor->Pos.y + static_cast<int>(distance * std::sin(angle)));
				if (goal.x < 0 || goal.y < 0 || !(area->GetBlockedInRadius(goal, actor->circleSize) & PathMapFlags::PASSABLE)) continue;
				if (!area->FindPath(actor->Pos, goal, actor->circleSize, 0, 0, actor)) continue;
				area->BlockSearchMapFor(actor);
				Order(actor, GenerateAction(fmt::format("MoveToPoint([{}.{}])", goal.x, goal.y)));
				return true;
			}
		}
		area->BlockSearchMapFor(actor);
		return false;
	}

	// Put the action of a step into the queue. False: the step is not possible.
	bool Issue(Actor* actor, const Step& step)
	{
		const Map* area = actor->GetCurrentArea();
		if (!area) return false;
		const Actor* target = step.target ? area->GetActorByGlobalID(step.target) : nullptr;
		if (step.target && !target) return false;
		if (TBXEnabled()) TBXLog(fmt::format("PLAN-STEP kind={} {}", static_cast<int>(step.kind), TBXActor(actor)));

		Action* action = nullptr;
		switch (step.kind) {
			case StepKind::Attack:
				if (!target->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN, actor)) return false;
				action = GenerateActionDirect("Attack([-1])", target);
				break;
			case StepKind::Cast:
				action = GenerateActionDirect("NIDSpecial6()", target);
				action->resref0Parameter = step.resref;
				break;
			case StepKind::CastPoint:
				action = GenerateAction("SpellPoint(\"\",[0.0])");
				action->pointParameter = step.point;
				action->resref0Parameter = step.resref;
				break;
			case StepKind::Item:
				action = GenerateActionDirect("NIDSpecial5()", target);
				break;
			case StepKind::ItemPoint:
				action = GenerateAction("UseItemPoint(\"\",[0,0],0)");
				action->pointParameter = step.point;
				break;
			case StepKind::Move:
				action = GenerateAction(fmt::format("MoveToPoint([{}.{}])", step.point.x, step.point.y));
				break;
			case StepKind::Flee:
				return OrderFlee(actor, target);
		}
		if (step.kind == StepKind::Item || step.kind == StepKind::ItemPoint) {
			action->int0Parameter = step.slot;
			action->int1Parameter = step.header;
			action->int2Parameter = UI_SILENT;
		}
		Order(actor, action);
		return true;
	}

	// A step that needs the action of the turn
	bool UsesMainAction(const Step& step)
	{
		return step.kind != StepKind::Move && step.kind != StepKind::Flee && !step.quick;
	}

	void Finish(Actor* actor, const char* reason)
	{
		// An attack that did not land must not go on at the start of the next turn: it runs before the
		// planner decides. A long spell keeps its action.
		if (!(actor->CurrentActionState && actor->CastingSpell)) actor->Stop();
		if (TBXEnabled()) TBXLog(fmt::format("PLAN-END {} {}#{}", reason, actor->GetScriptName().c_str(), actor->GetGlobalID()));
		core->EndTurn();
	}

	void Start(Plan& plan, const Option& option)
	{
		plan.steps = option.steps;
		plan.step = 0;
		plan.issued = false;
	}

	// The option that the actor takes, out of a list with the best one first. Options near the best
	// score are all good: the actor takes one of them, so fights go different ways. A clever actor
	// takes only options that are very near. A mistake takes the second or third option.
	size_t Choose(const std::vector<Option>& options, Mind mind)
	{
		if (options.size() < 2) return 0;
		if (RAND(1, 100) <= MISTAKE_PERCENT) return RAND<size_t>(1, std::min<size_t>(2, options.size() - 1));
		if (mind == Mind::Animal) return 0;
		const int share = mind == Mind::High ? 92 : mind == Mind::Average ? 88 :
										    80;
		size_t near = 1;
		while (near < options.size() && options[near].score * 100 >= options[0].score * share) near++;
		return RAND<size_t>(0, near - 1);
	}

	// A panicked actor runs away or stands still.
	void PlanPanic(Actor* actor, Plan& plan)
	{
		const Context context = MakeContext(actor);
		const Actor* threat = nullptr;
		for (const Actor* other : context.foes) {
			if (!threat || Distance(actor->Pos, other->Pos) < Distance(actor->Pos, threat->Pos)) threat = other;
		}
		const bool flee = threat && RAND(1, 100) <= FLEE_PERCENT;
		if (TBXEnabled()) TBXLog(fmt::format("PLAN {} {}", TBXActor(actor), flee ? "flee" : "cower"));
		if (flee) {
			Step step;
			step.kind = StepKind::Flee;
			step.target = threat->GetGlobalID();
			plan.steps = { step };
			Say(actor, u"runs away in panic.");
		} else {
			Say(actor, u"cowers in fear.");
		}
	}

	// Nothing to do to a foe: walk to the place where one was last seen. Without such a place, walk
	// to the noise of the fight.
	void PlanSearch(const Context& context, Plan& plan)
	{
		Actor* actor = context.actor;
		Step step;
		step.kind = StepKind::Move;
		if (!context.foes.empty() || !LastSeenPlace(actor, context.round, step.point)) {
			const Actor* nearest = nullptr;
			for (const Actor* other : context.area->GetAllActors()) {
				if (EARelation(actor, other) != EAR_HOSTILE || !other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN, actor)) continue;
				if (!nearest || Distance(actor->Pos, other->Pos) < Distance(actor->Pos, nearest->Pos)) nearest = other;
			}
			if (!nearest) return;
			step.point = nearest->Pos;
		}
		plan.steps = { step };
		Say(actor, u"looks for the enemy.");
		if (TBXEnabled()) TBXLog("PLAN search " + TBXActor(actor));
	}

	void MakePlan(Actor* actor, Plan& plan)
	{
		actor->Stop();
		if (actor->GetStat(IE_STATE_ID) & STATE_PANIC) {
			PlanPanic(actor, plan);
			return;
		}
		Context context = MakeContext(actor);
		if (!context.area) return;
		context.focus = FocusTarget(context);

		ChooseWeapon(context);
		std::vector<Option> options;
		AddAttackOptions(context, options);
		AddSpellOptions(context, options);
		AddItemOptions(context, options);
		AdjustForMovement(context, options);
		AdjustForGroup(context, options);
		if (options.empty()) {
			PlanSearch(context, plan);
			return;
		}
		std::stable_sort(options.begin(), options.end(), [](const Option& a, const Option& b) { return a.score > b.score; });

		// A badly hurt actor gets out: it walks away and then does only what it can from there.
		Step retreat;
		if (FindRetreat(context, retreat)) {
			plan.steps = { retreat };
			const auto far = std::find_if(options.begin(), options.end(), [](const Option& option) { return option.steps.back().kind != StepKind::Attack; });
			if (far != options.end()) plan.steps.push_back(far->steps.back());
			Say(actor, u"retreats.");
			if (TBXEnabled()) TBXLog("PLAN retreat " + TBXActor(actor));
			Step potion;
			if (FindQuickStep(context, potion)) plan.steps.insert(plan.steps.begin(), potion);
			return;
		}

		const size_t pick = Choose(options, context.mind);
		const Option& option = options[pick];
		Start(plan, option);
		Step quick;
		if (FindQuickStep(context, quick)) {
			plan.steps.insert(plan.steps.begin(), quick);
			Say(actor, u"drinks a potion.");
			if (TBXEnabled()) TBXLog(fmt::format("PLAN {} potion slot={}", TBXActor(actor), quick.slot));
		}
		if (TBXEnabled()) {
			TBXLog(fmt::format("PLAN {} {} score={} pick={} mind={} options={}", TBXActor(actor), option.label, option.score, pick, static_cast<int>(context.mind), options.size()));
		}
		// other targets if the actor cannot get to the first one
		for (const Option& other : options) {
			if (other.steps[0].kind == StepKind::Attack) plan.targets.push_back(other.steps[0].target);
		}
	}

	// The attack does not get to its target: take the order again or the next target.
	bool Retarget(Actor* actor, Plan& plan)
	{
		const InitiativeSlot* slot = core->tbcManager.GetCurrentTurnBasedSlot();
		const Map* area = actor->GetCurrentArea();
		if (!area || !slot || slot->movesleft <= 0.05f || !core->tbcManager.HasMainAction()) return false;
		// After some steps, the same target can have a way now.
		if (actor->Pos == plan.orderPos) plan.target++;
		for (; plan.target < plan.targets.size(); plan.target++) {
			Step step;
			step.target = plan.targets[plan.target];
			actor->Stop();
			if (!Issue(actor, step)) continue;
			if (TBXEnabled()) TBXLog(fmt::format("PLAN {} retarget #{}", TBXActor(actor), step.target));
			plan.orderPos = actor->Pos;
			plan.progress = Now();
			return true;
		}
		return false;
	}

	// An attack or the spell of the actor on turn plays, or a missile flies. The engine also waits for
	// the spells of all others. A caster that was stunned or killed keeps that state for all time.
	bool Plays(Actor* actor)
	{
		// Some missiles stay in their first flight (Agannazar's Scorcher): wait for a missile only for
		// a limited time.
		const bool waitForMissiles = actor->lastInit && Now() - actor->lastInit <= MISSILE_TICKS;
		if (actor->InAttack()) return true;
		if (actor->CurrentActionState > 0 && !actor->CastingSpell && !actor->SpellResRef.IsEmpty() && !actor->Immobile()) return true;
		if (actor->GetStance() == IE_ANI_CONJURE && !actor->GetCurrentStanceAnim().empty()) return true;
		const Map* area = actor->GetCurrentArea();
		if (!area || !waitForMissiles) return false;
		proIterator iter;
		size_t count = area->GetProjectileCount(iter);
		while (count--) {
			const Projectile* pro = area->GetNextProjectile(iter++);
			if (pro && pro->InFirstFlight()) return true;
		}
		return false;
	}

	// The long spell of an actor runs: the status "Casting" (docs/RULES.md, B19).
	bool IsPreparing(const Actor* actor)
	{
		return actor->CurrentActionState && actor->CastingSpell;
	}
}

bool Enabled()
{
	static const bool enabled = [] {
		const char* value = std::getenv("GEMRB_PLANNER");
		return value && *value == '1';
	}();
	return enabled;
}

void Reset()
{
	plans.clear();
	ForgetScripts();
	ForgetKnowledge();
	ForgetFocus();
	ForgetConditions();
}

bool Handles(const Actor* actor)
{
	if (!Enabled() || !core->IsTurnBased() || core->tbcManager.roundTurnBased <= 0) return false;
	if (actor->IsPC() || actor->GetStat(IE_EA) < EA_EVILCUTOFF) return false;
	// A confused or berserk creature is not under control. The engine decides for it.
	if (actor->GetStat(IE_STATE_ID) & (STATE_CONFUSED | STATE_BERSERK)) return false;
	return const_cast<Actor*>(actor)->InInitiativeList();
}

void Update(Actor* actor)
{
	const TurnBasedCombatManager& tbc = core->tbcManager;
	// Only the actor on turn acts. The engine gives an opportunity attack as a queued action.
	if (tbc.currentTurnBasedActor != actor || tbc.opportunity) return;

	Plan& plan = plans[actor->GetGlobalID()];
	const uint64_t key = TurnKey(actor);
	if (plan.turnKey != key) {
		plan = Plan();
		plan.turnKey = key;
	}

	if (plan.planned) return; // Watch does the steps and ends the turn
	plan.planned = true;
	plan.lastPos = actor->Pos;
	plan.startPos = actor->Pos;
	plan.orderPos = actor->Pos;
	plan.progress = Now();
	// a spell that is not complete keeps its action
	if (!IsPreparing(actor)) MakePlan(actor, plan);
}

void Watch(Actor* actor)
{
	TurnBasedCombatManager& tbc = core->tbcManager;
	const uint32_t now = Now();
	const auto found = plans.find(actor->GetGlobalID());
	if (found == plans.end() || !found->second.planned || found->second.turnKey != TurnKey(actor)) {
		if (actor->lastInit && now - actor->lastInit > NO_PLAN_TICKS) Finish(actor, "noplan");
		return;
	}
	Plan& plan = found->second;

	const bool late = actor->lastInit && now - actor->lastInit > TURN_TICKS;
	// an attack, a spell or a missile plays
	const bool plays = Plays(actor);
	if (!late && (plays || actor->Pos != plan.lastPos)) {
		plan.lastPos = actor->Pos;
		plan.progress = now;
		return;
	}
	// The limit is for a state that does not end. The turn must end also then.
	if (late) {
		if (TBXEnabled()) TBXLog(fmt::format("PLAN-LATE plays={} {}", plays ? 1 : 0, TBXActor(actor)));
		Finish(actor, "late");
		return;
	}
	const uint32_t idle = now - plan.progress;
	const bool queued = actor->GetCurrentAction() || actor->GetNextAction();
	const bool busy = queued || actor->InMove() || actor->GetRandomBackoff();

	if (plan.step < plan.steps.size() && !plan.issued) {
		// a story action of the script runs first
		if (busy && idle <= STALL_TICKS) return;
		plan.issued = true;
		plan.orderPos = actor->Pos;
		plan.progress = now;
		const Step& step = plan.steps[plan.step];
		if (UsesMainAction(step) && !tbc.HasMainAction()) return;
		Issue(actor, step);
		return;
	}

	if (idle <= (busy ? STALL_TICKS : DONE_TICKS)) return;

	if (plan.step < plan.steps.size()) {
		const Step& step = plan.steps[plan.step];
		if (step.kind == StepKind::Attack && tbc.HasMainAction() && Retarget(actor, plan)) return;
		if (step.kind == StepKind::Flee && actor->Pos != plan.orderPos) {
			// more movement left: run on
			const InitiativeSlot* slot = tbc.GetCurrentTurnBasedSlot();
			if (slot && slot->movesleft > 0.05f) {
				actor->Stop();
				plan.orderPos = actor->Pos;
				plan.progress = now;
				if (Issue(actor, step)) return;
			}
		}
		plan.step++;
		plan.issued = false;
		plan.progress = now;
		if (plan.step < plan.steps.size()) {
			if (!IsPreparing(actor)) actor->Stop();
			return;
		}
		if (step.kind == StepKind::Attack && tbc.HasMainAction()) {
			Say(actor, actor->Pos == plan.startPos ? u"cannot reach anyone." : u"moves, but cannot reach anyone.");
		}
	}
	Finish(actor, "done");
}
}
