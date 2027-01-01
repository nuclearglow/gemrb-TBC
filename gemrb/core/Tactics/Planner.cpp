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

#include "Awareness.h"
#include "Context.h"
#include "Game.h"
#include "GameData.h"
#include "Interface.h"
#include "Item.h"
#include "Knowledge.h"
#include "Map.h"
#include "Narrator.h"
#include "Projectile.h"
#include "RNG.h"
#include "ScriptFilter.h"
#include "SpellFacts.h"
#include "TurnBasedCombatManager.h"

#include "GUI/GameControl.h"
#include "GameScript/GSUtils.h"
#include "GameScript/GameScript.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace GemRB::Tactics {

namespace {

	// Game ticks. A backoff after a collision takes at most 16 ticks.
	constexpr int STALL_TICKS = 20; // no step and no attack: the actor cannot get to its target
	constexpr int DONE_TICKS = 5; // nothing runs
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
		std::vector<ScriptID> noWay; // targets that the actor cannot get to from here
		Point lastPos;
		Point startPos;
		Point orderPos; // place of the actor at the last order
		uint32_t progress = 0; // game time of the last movement or action
	};

	std::map<ScriptID, Plan> plans;

	uint32_t Now()
	{
		return core->GetGame()->GetGameTimeReal();
	}

	void Order(Actor* actor, Holder<Action> action)
	{
		actor->AddAction(std::move(action));
	}

	// Put the action of a step into the queue. False: the step is not possible.
	bool Issue(Actor* actor, const Step& step)
	{
		const Map* area = actor->GetCurrentArea();
		if (!area) return false;
		const Actor* target = step.target ? area->GetActorByGlobalID(step.target) : nullptr;
		if (step.target && !target) return false;
		if (TBXEnabled()) TBXLog(fmt::format("PLAN-STEP kind={} {}", static_cast<int>(step.kind), TBXActor(actor)));

		Holder<Action> action;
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
		}
		if (step.kind == StepKind::Item || step.kind == StepKind::ItemPoint) {
			action->int0Parameter = step.slot;
			action->int1Parameter = step.header;
			action->int2Parameter = UI_SILENT;
		}
		Order(actor, std::move(action));
		return true;
	}

	// A step that needs the action of the turn
	bool UsesMainAction(const Step& step)
	{
		return step.kind != StepKind::Move && !step.quick;
	}

	void Finish(Actor* actor, const char* reason)
	{
		// An attack that did not land must not go on at the start of the next turn: it runs before the
		// planner decides. A long spell keeps its action.
		if (!SpellWaitsForRound(actor)) StopCombatOrder(actor);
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
	// takes only options that are very near. A mistake takes the second or third option. It does not take
	// a foe out of reach while the actor can reach a different one (docs/RULES.md, B531).
	size_t Choose(const std::vector<Option>& options, Mind mind, const Skill& skill)
	{
		if (options.size() < 2) return 0;
		if (RAND(1, 100) <= skill.mistakes) {
			const bool reaches = std::any_of(options.begin(), options.end(), [](const Option& option) { return option.strikes; });
			std::vector<size_t> picks;
			for (size_t i = 0; i < options.size(); i++) {
				if (!reaches || options[i].strikes || options[i].steps.back().kind != StepKind::Attack) picks.push_back(i);
			}
			return picks.size() < 2 ? picks[0] : picks[RAND<size_t>(1, std::min<size_t>(2, picks.size() - 1))];
		}
		if (mind == Mind::Animal) return 0;
		const int share = mind == Mind::High ? skill.shareHigh : mind == Mind::Average ? skill.shareAverage :
												 skill.shareLow;
		size_t near = 1;
		while (near < options.size() && options[near].score * 100 >= options[0].score * share) near++;
		return RAND<size_t>(0, near - 1);
	}

	// Nothing to do to a foe: walk to the place where one was last seen. Without such a place, walk
	// to the noise of the fight.
	void PlanSearch(const Context& context, Plan& plan)
	{
		Actor* actor = context.actor;
		Step step;
		step.kind = StepKind::Move;
		const bool remembers = context.foes.empty() && LastSeenPlace(actor, context.round, step.point);
		const bool alerted = !remembers && AlertPlace(actor, step.point) && Distance(actor->Pos, step.point) > 48;
		if (!remembers && !alerted) {
			const Actor* nearest = nullptr;
			for (const Actor* other : context.area->GetAllActors()) {
				if (EARelation(actor, other) != EAR_HOSTILE || !other->ValidTarget(GA_NO_DEAD | GA_NO_HIDDEN, actor)) continue;
				if (!nearest || Distance(actor->Pos, other->Pos) < Distance(actor->Pos, nearest->Pos)) nearest = other;
			}
			if (!nearest) return;
			step.point = nearest->Pos;
		}
		if (EndsInOwnCloud(context, step)) {
			SayAction(actor, u"waits.");
			if (TBXEnabled()) TBXLog("PLAN wait " + TBXActor(actor));
			return;
		}
		plan.steps = { step };
		SayAction(actor, u"looks for the enemy.");
		if (TBXEnabled()) TBXLog("PLAN search " + TBXActor(actor));
	}

	// The option "Quick items: All": a wand or a scroll costs only the quick action. The actor uses it and also
	// attacks or casts. options: the best one first.
	void AddSecondUse(const Context& context, const std::vector<Option>& options, const Option& option, Plan& plan)
	{
		const bool item = option.steps.back().quick;
		if (item && option.slow) return;
		for (const Option& other : options) {
			if (other.slow || other.steps.back().quick == item) continue;
			if (item) {
				plan.steps.push_back(other.steps.back());
			} else if (other.steps.size() == 1 && !(other.spell && Provoked(context)) && StaysInPlace(context, other.steps[0])) {
				plan.steps.insert(plan.steps.begin(), other.steps[0]);
			} else {
				continue;
			}
			if (TBXEnabled()) TBXLog(fmt::format("PLAN {} also {}", TBXActor(context.actor), other.label));
			return;
		}
	}

	void MakePlan(Actor* actor, Plan& plan)
	{
		Context context = MakeContext(actor);
		if (!context.area) return;
		context.focus = FocusTarget(context);
		FindOwnClouds(context);

		ChooseWeapon(context);
		std::vector<Option> options;
		AddAttackOptions(context, options);
		AddSpellOptions(context, options);
		AddItemOptions(context, options);
		Step quick;
		const bool drinks = FindQuickStep(context, quick);
		// one quick action in a turn
		if (drinks) options.erase(std::remove_if(options.begin(), options.end(), [](const Option& option) { return option.steps.back().quick; }), options.end());
		// A cloud acts one time in each round: the actor must not end its walk in its own cloud.
		options.erase(std::remove_if(options.begin(), options.end(), [&context](const Option& option) { return EndsInOwnCloud(context, option.steps.back()); }), options.end());
		AdjustForMovement(context, options);
		AdjustForGroup(context, options);
		AdjustForReach(context, options);
		PreferSpells(context, options);
		if (options.empty()) {
			PlanSearch(context, plan);
			return;
		}
		std::stable_sort(options.begin(), options.end(), [](const Option& a, const Option& b) { return a.score > b.score; });

		// A badly hurt actor gets out: it walks away and then does only what it can from there.
		Step retreat;
		if (FindRetreat(context, retreat)) {
			plan.steps = { retreat };
			const auto far = std::find_if(options.begin(), options.end(), [&](const Option& option) { return option.steps.back().kind != StepKind::Attack && !option.slow && !InOwnArea(option, retreat.point); });
			if (far != options.end()) plan.steps.push_back(far->steps.back());
			SayAction(actor, u"retreats.");
			if (TBXEnabled()) TBXLog("PLAN retreat " + TBXActor(actor));
			if (drinks) plan.steps.insert(plan.steps.begin(), quick);
			return;
		}

		const size_t pick = Choose(options, context.mind, *context.skill);
		const Option& option = options[pick];
		Start(plan, option);
		if (!drinks && core->tbcManager.rules.quickItems == TurnRules::QuickItems::All) AddSecondUse(context, options, option, plan);
		if (option.potion) SayAction(actor, u"drinks a potion.");
		if (drinks) {
			plan.steps.insert(plan.steps.begin(), quick);
			SayAction(actor, u"drinks a potion.");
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

	// An attack with no movement left and a target out of range: there is nothing to wait for
	bool CannotStrike(Actor* actor, const Plan& plan)
	{
		const InitiativeSlot* slot = core->tbcManager.GetCurrentTurnBasedSlot();
		const Map* area = actor->GetCurrentArea();
		if (plan.step >= plan.steps.size() || plan.steps[plan.step].kind != StepKind::Attack || !slot || slot->movesleft > 0.05f || !area) return false;
		const Actor* target = area->GetActorByGlobalID(plan.steps[plan.step].target);
		return target && !CanStrike(actor, target, false);
	}

	// The attack does not get to its target: take the order again or the next target.
	bool Retarget(Actor* actor, Plan& plan)
	{
		const InitiativeSlot* slot = core->tbcManager.GetCurrentTurnBasedSlot();
		const Map* area = actor->GetCurrentArea();
		if (!area || !slot || !core->tbcManager.HasMainAction() || actor->attackcount <= 0) return false;
		// Take only a target that the weapon can reach in this turn
		const bool walk = slot->movesleft > 0.05f;
		Context context = MakeContext(actor);
		FindOwnClouds(context);
		// Without a step, there is no way to the target of the order. After some steps, there can be one.
		if (actor->Pos == plan.orderPos) plan.noWay.push_back(plan.steps[plan.step].target);
		for (const ScriptID id : plan.targets) {
			if (std::find(plan.noWay.begin(), plan.noWay.end(), id) != plan.noWay.end()) continue;
			const Actor* foe = area->GetActorByGlobalID(id);
			if (!foe || !CanStrike(actor, foe, walk)) continue;
			Step step;
			step.target = id;
			if (EndsInOwnCloud(context, step)) continue;
			actor->Stop();
			if (!Issue(actor, step)) continue;
			if (TBXEnabled()) TBXLog(fmt::format("PLAN {} retarget #{}", TBXActor(actor), step.target));
			plan.steps[plan.step] = step;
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
		if (actor->InAttack() || actor->BlowIsPending()) return true;
		// A long spell takes effect after the turn: nothing plays (B260)
		if (actor->CurrentActionState > 0 && !SpellWaitsForRound(actor) && !actor->SpellResRef.IsEmpty() && !actor->Immobile()) return true;
		if (actor->GetStance() == IE_ANI_CONJURE && !actor->GetCurrentStanceAnim().empty()) return true;
		const Map* area = actor->GetCurrentArea();
		if (!area || !waitForMissiles) return false;
		proIterator iter;
		size_t count = area->GetProjectileCount(iter);
		while (count--) {
			const Projectile* pro = area->GetNextProjectile(iter++);
			// A Time Stop can hold it (B244)
			if (pro && pro->FliesFrom(pro->GetCaster())) return true;
		}
		return false;
	}

	// The camera shows the actor, the things that its plan names and the areas of its spells. It
	// shows no place that the party cannot see.
	void ShowPlan(Actor* actor, const std::vector<Step>& steps)
	{
		GameControl* gc = core->GetGameControl();
		const Map* area = actor->GetCurrentArea();
		if (!gc || !area || area != core->GetGame()->GetCurrentArea()) return;

		int left = 0;
		int top = 0;
		int right = 0;
		int bottom = 0;
		bool empty = true;
		const auto add = [&](const Point& p, int radius) {
			if (!area->IsVisible(p)) return;
			// a creature stands above its place
			const int x = std::max(radius, 48);
			const int up = std::max(radius * 3 / 4, 96);
			const int down = std::max(radius * 3 / 4, 32);
			left = empty ? p.x - x : std::min(left, p.x - x);
			top = empty ? p.y - up : std::min(top, p.y - up);
			right = empty ? p.x + x : std::max(right, p.x + x);
			bottom = empty ? p.y + down : std::max(bottom, p.y + down);
			empty = false;
		};

		add(actor->Pos, 0);
		for (const Step& step : steps) {
			const Actor* target = step.target ? area->GetActorByGlobalID(step.target) : nullptr;
			int radius = 0;
			if (step.kind == StepKind::Cast || step.kind == StepKind::CastPoint) {
				radius = ReadSpell(actor, step.resref).radius;
			} else if (step.kind == StepKind::Item || step.kind == StepKind::ItemPoint) {
				const CREItem* slot = actor->inventory.GetSlotItem(step.slot);
				const Item* item = slot ? gamedata->GetItem(slot->ItemResRef, true) : nullptr;
				if (item) {
					const ITMExtHeader* header = item->GetExtHeader(step.header);
					if (header) radius = ReadItemUse(*header, false).radius;
					gamedata->FreeItem(item, slot->ItemResRef, false);
				}
			}
			if (step.kind == StepKind::CastPoint || step.kind == StepKind::ItemPoint || step.kind == StepKind::Move) {
				add(step.point, radius);
			} else if (target) {
				add(target->Pos, radius);
			}
		}
		gc->FrameTurn(empty ? Region() : Region(left, top, right - left, bottom - top));
	}
}

bool Enabled()
{
	// The planner is always on. The tests use GEMRB_PLANNER=0 to compare with the scripts.
	static const bool enabled = [] {
		const char* value = std::getenv("GEMRB_PLANNER");
		return !value || *value != '0';
	}();
	return enabled;
}

void Reset()
{
	plans.clear();
	ForgetScripts();
	ForgetKnowledge();
	ForgetAwareness();
	ForgetFocus();
	ForgetConditions();
}

bool Handles(const Actor* actor)
{
	if (!Enabled() || !core->IsTurnBased() || core->tbcManager.roundTurnBased <= 0) return false;
	if (actor->IsPC() || actor->GetStat(IE_EA) < EA_EVILCUTOFF) return false;
	// A creature that is confused, berserk or in panic is not under control. The engine decides for it.
	if (actor->GetStat(IE_STATE_ID) & (STATE_CONFUSED | STATE_BERSERK | STATE_PANIC)) return false;
	return const_cast<Actor*>(actor)->InInitiativeList();
}

bool Waits(const Actor* actor)
{
	const TurnBasedCombatManager& tbc = core->tbcManager;
	if (tbc.WaitsForFreeAttack() || tbc.currentTurnBasedActor != actor || !Handles(actor)) return false;
	const auto found = plans.find(actor->GetGlobalID());
	return found == plans.end() || !found->second.planned || found->second.turnKey != tbc.TurnKey(actor);
}

void Update(Actor* actor)
{
	// the fight waits for a cutscene
	if (core->InCutSceneMode(false)) return;
	const TurnBasedCombatManager& tbc = core->tbcManager;
	// Only the actor on turn acts. The engine gives an opportunity attack as a queued action.
	if (tbc.WaitsForFreeAttack()) {
		// the turn of the actor waits for a free attack on it
		const auto waits = plans.find(actor->GetGlobalID());
		if (tbc.currentTurnBasedActorOld == actor && waits != plans.end()) waits->second.progress = Now();
		return;
	}
	if (tbc.currentTurnBasedActor != actor) return;

	Plan& plan = plans[actor->GetGlobalID()];
	const uint64_t key = tbc.TurnKey(actor);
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
	// A spell that is not complete keeps its action. A creature that cannot act loses the turn: a
	// plan would tell the player about actions that do not occur.
	if (!IsAware(actor)) {
		SayAction(actor, u"has not noticed the fight.");
	} else if (!SpellWaitsForRound(actor) && !actor->Immobile()) {
		MakePlan(actor, plan);
	}
	ShowPlan(actor, plan.steps);
}

void Watch(Actor* actor)
{
	// the fight waits for a cutscene
	if (core->InCutSceneMode(false)) return;
	TurnBasedCombatManager& tbc = core->tbcManager;
	const uint32_t now = Now();
	const auto found = plans.find(actor->GetGlobalID());
	if (found == plans.end() || !found->second.planned || found->second.turnKey != tbc.TurnKey(actor)) {
		if (actor->lastInit && now - actor->lastInit > NO_PLAN_TICKS) Finish(actor, "noplan");
		return;
	}
	Plan& plan = found->second;
	// The orders wait while a conversation runs, and until the camera shows the plan.
	if (tbc.TalkRuns() || (!plan.issued && !plan.step && core->timer.ViewportIsMoving())) {
		plan.progress = now;
		return;
	}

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
		// the first step can change the way of the second one
		if (plan.step) {
			Context context = MakeContext(actor);
			FindOwnClouds(context);
			if (EndsInOwnCloud(context, step)) return;
		}
		Issue(actor, step);
		return;
	}

	if (idle <= (busy && !CannotStrike(actor, plan) ? STALL_TICKS : DONE_TICKS)) return;

	if (plan.step < plan.steps.size()) {
		const Step& step = plan.steps[plan.step];
		if (step.kind == StepKind::Attack && tbc.HasMainAction() && Retarget(actor, plan)) return;
		plan.step++;
		plan.issued = false;
		plan.progress = now;
		if (plan.step < plan.steps.size()) {
			if (!SpellWaitsForRound(actor)) actor->Stop();
			return;
		}
		if (step.kind == StepKind::Attack && tbc.HasMainAction()) {
			if (actor->attackcount <= 0) {
				SayAction(actor, u"has no attack in this round.");
			} else {
				SayAction(actor, actor->Pos == plan.startPos ? u"cannot reach anyone." : u"moves, but cannot reach anyone.");
			}
		}
	}
	Finish(actor, "done");
}
}
