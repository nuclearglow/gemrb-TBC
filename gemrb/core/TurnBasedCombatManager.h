/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2003-2025 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

#ifndef TURNBASEDCOMBATMANAGER_H
#define TURNBASEDCOMBATMANAGER_H

#include "exports.h"
#include "globals.h"

#include "Holder.h"
#include "PathFinder.h"
#include "Sprite2D.h"
#include "TurnRules.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace GemRB {

class Action;
class Actor;
class Map;
class Scriptable;

// Experiment log of enemy turns. It is off unless GEMRB_TBXLOG names a file.
GEM_EXPORT bool TBXEnabled();
GEM_EXPORT void TBXLog(const std::string& line);
GEM_EXPORT std::string TBXActor(Scriptable* who);

// =============================================================================
// Initiative Slot - represents one actor's turn in the initiative order
// =============================================================================

struct InitiativeSlot {
	Actor* actor = nullptr; // The actor for this slot
	Holder<Sprite2D> image; // Cached portrait image
	int initiative = 10; // Initiative roll result (lower = faster)
	float movesleft = 1.0f; // Remaining movement (0.0 to 1.0)
	bool haveaction = true; // Has action available this turn
	bool havefreeaction = true; // Has free action available this turn
	bool delayaction = false; // Action was delayed
	int delayCount = 0;
	bool freeActionKept = false; // The free action is used before turn-based mode went off and on
	float movesKept = 1.0f; // List 0 only: the movement at the start of the turn, less than 1 after turn-based mode off and on
	bool meleeAttack = false; // The actor made a melee attack in this phase
	int laterPhases = 0; // List 0 only: the number of later phases that the attacks of the round can give
	int hasteState = 0; // List 0 only: Haste or Slow of the actor when laterPhases was counted (B348)
	bool laterPhasesLost = false; // List 0 only: the actor walked or changed the weapon and gets no later phase in this round
	bool attackAbility = false; // List 0 only: the actor used an attack ability in this turn (B245)
	bool attackAbilityEnded = false; // List 0 only: the actor used an attack ability in the last round (B245)
	ieDword volleyTarget = 0; // List 0 only: the actor shot at this target. laterPhases is the number of missiles left (B235)
	int CurrentActionStateDescrease = 0; // Timer for action state decrease
};

// The route of an actor in its turn
struct TurnBasedRoute {
	std::vector<Point> points; // the position of the actor, then the steps of the path
	Point stop; // the movement of this turn ends here
	size_t stopSegment = 0; // stop is on the line from points[stopSegment] to points[stopSegment + 1]
	bool complete = false; // the actor can walk the full route in this turn
};

// =============================================================================
// Turn-Based Combat Manager
// Manages initiative order, turn progression, and opportunity attacks
// =============================================================================

class GEM_EXPORT TurnBasedCombatManager {
public:
	// -------------------------------------------------------------------------
	// Constants
	// -------------------------------------------------------------------------

	static constexpr int MAX_ATTACK_LISTS = 10; // Maximum APR supported

	// -------------------------------------------------------------------------
	// Initiative Lists
	// Array of initiative lists for phased attack system:
	// - initiatives[0]: All actors' first attack
	// - initiatives[1]: Actors with 2+ attacks per round
	// - initiatives[N]: Actors with N+1 attacks per round
	// -------------------------------------------------------------------------

	std::vector<InitiativeSlot> initiatives[MAX_ATTACK_LISTS];

	// -------------------------------------------------------------------------
	// Current Turn State
	// -------------------------------------------------------------------------

	int currentTurnBasedSlot = 0; // Index within current list
	int currentTurnBasedSlotOld = 0; // Saved slot for opportunity attacks
	int currentTurnBasedList = 0; // Current attack list (0-9)
	int currentTurnBasedListOld = 0; // Saved list for opportunity attacks
	int roundTurnBased = 0; // Current round number
	TurnRules rules; // the options of the player for the turn that runs

	// -------------------------------------------------------------------------
	// Current Actor
	// -------------------------------------------------------------------------

	Actor* currentTurnBasedActor = nullptr; // Actor whose turn it is
	Actor* currentTurnBasedActorOld = nullptr; // Saved actor for opportunity attacks
	// The Old fields hold a turn. It stays true when the saved actor dies or is removed (B59).
	bool currentTurnBasedSaved = false;
	// The actor with the turn was deleted. The turn ends at the next update, which waits for the end of a dialog.
	// Until then currentTurnBasedSlot is the slot after the deleted one (B577).
	bool turnActorGone = false;
	// A free attack (attack of opportunity) runs: the Old fields hold the turn of the actor that moves
	bool FreeAttackRuns() const { return currentTurnBasedSaved; }
	// A free attack starts or runs. The target can be dead: then there is no opportunity (B288).
	bool WaitsForFreeAttack() const { return opportunity || FreeAttackRuns(); }
	// A conversation runs in a fight. The fight waits for its end.
	bool TalkRuns() const;
	// The actor makes a free attack now. No order of the player changes it (docs/RULES.md, B33, B70)
	bool MakesFreeAttack(const Actor* actor) const { return actor && actor == currentTurnBasedActor && FreeAttackRuns(); }

	// -------------------------------------------------------------------------
	// Opportunity Attack State
	// -------------------------------------------------------------------------

	ieDword opportunity = 0; // GlobalID of opportunity attack target
	std::vector<ieDword> opportunists; // Actors who can make opportunity attacks
	Point lasOpportunityPos; // Last position for opportunity attack check
	std::vector<std::pair<ieDword, ieDword>> opportunityAttacks; // Attacker and target GlobalIDs of this round
	// An opportunity attack is free: the state of the opportunist before the attack
	ieDword opportunistID = 0;
	bool opportunistHadAction = false;
	int opportunistAttackCount = 0;
	float opportunistMovesLeft = 0.0f; // a free attack is an attack only: no movement (B70)
	std::vector<ieDword> selectedOld; // the selected characters before the free attack
	Holder<Action> opportunistAction; // the attack order that the opportunity attack gives (B37)

	// -------------------------------------------------------------------------
	// Timing
	// -------------------------------------------------------------------------

	uint32_t timeTurnBased = 0; // Current time in TBC mode, in GameTime ticks
	uint32_t timeTurnBasedNeed = 0; // Time needed for current action, same tick units
	// Real-clock reading that timeTurnBased was last advanced from. GameTime ticks
	// elapse at defaultTicksPerSec per second, not once per frame, and timeTurnBased
	// is what GetGameTime() returns during combat - so it has to follow the real clock.
	uint32_t lastRealTime = 0;
	int lastTurnBasedTarget = 0; // Last target ID

	// The actor that used its main action for a change of its equipment in this turn.
	// Each other change of its equipment in the same turn is free.
	Actor* equipmentPaidBy = nullptr;
	// The actor that used its main action to loot in this turn, and the container that the action pays for.
	// Each other item from or into the same container is free in this turn.
	Actor* lootPaidBy = nullptr;
	ieDword lootPaidFor = 0; // global ID
	// The actor that used its main action to take an item from the ground into the backpack in this turn.
	// Each other item from the ground is free in this turn.
	Actor* groundActionPaidBy = nullptr;
	// The same for the free action: an item to the ground, or from the ground into a quick item slot.
	Actor* groundFreePaidBy = nullptr;
	// The actor that used its main action to give an item in this turn, and the global ID of the receiver.
	// Each other item for the same receiver is free in this turn.
	Actor* givePaidBy = nullptr;
	ieDword givePaidFor = 0;
	// A message for an order of an AI script showed in this turn. The script repeats the order: show no more.
	bool scriptMessageShown = false;
	// Global ID of the actor that got a cast order in this turn, and the time of the order
	ieDword castOrderID = 0;
	uint32_t castOrderTime = 0;

	// The actor or a creature of its side sees the target. A blind actor has no help (docs/RULES.md, B183)
	bool SideSees(const Actor* actor, const Scriptable* target) const;

	// -------------------------------------------------------------------------
	// UI State
	// -------------------------------------------------------------------------

	int offsetPanelTurnBased = 0; // Mouse wheel scroll offset for panel
	int pause_before_fight = 10; // Countdown before combat starts
	bool turnBasedEnable = true; // runtime user toggle (via ToggleTurnBased); gated by config.EnableTurnBased (feature switch)
	bool stopPending = false; // the user set turn-based mode off while an action plays (docs/RULES.md, B44)

	// -------------------------------------------------------------------------
	// Used actions when turn-based mode goes off
	// An actor gets no new action until one round of game time passed. Without
	// this record, turn-based mode off and on gives each actor a new round 1.
	// -------------------------------------------------------------------------

	struct SpentActions {
		uint32_t time = 0; // game time when turn-based mode went off
		uint32_t lists = 0; // bit n: the action of initiative list n is used
		bool freeAction = false; // the free action is used
		float movesleft = 1.0f; // the movement that is left (docs/RULES.md, B209)
		std::vector<ieDword> opportunityTargets; // the targets of the opportunity attacks of the actor
	};
	std::map<ieDword, SpentActions> spentActions; // key: global ID of the actor

	// -------------------------------------------------------------------------
	// Attacks on unconscious enemies (docs/RULES.md, B64)
	// An attack of a party member on an unconscious enemy starts a fight. The enemy
	// keeps the fight going until one full round passes without such an attack.
	// -------------------------------------------------------------------------

	std::map<ieDword, int> unconsciousAttacked; // key: global ID of the enemy, value: round of the last attack

	// Record the attack of a party member on an unconscious enemy
	void NoteAttack(const Actor* attacker, const Actor* target);

	// The enemy is unconscious and no party member attacked it in this round or in the round before.
	// In a fight, an enemy that a spell keeps unconscious is not idle (B142).
	bool IsIdleUnconscious(const Actor* actor) const;
	// Enemies that were awake in a fight. One of them that sleeps was knocked out (docs/RULES.md, B25).
	std::set<ieDword> awakeInFight;
	// Global IDs of the enemies that said their battle line in this fight (docs/RULES.md, B598)
	std::set<ieDword> criedInFight;

	// -------------------------------------------------------------------------
	// Search for the party (docs/RULES.md, B109)
	// An enemy that saw the party and lost it goes to the place where it last saw the party.
	// The fight stays turn-based until no enemy searches, or for SEARCH_ROUNDS full rounds.
	// -------------------------------------------------------------------------

	static constexpr int SEARCH_ROUNDS = 3;

	struct Sighting {
		Point pos; // the last known position of a party member
		bool inView = false; // the enemy sees a party member now
	};
	std::map<ieDword, Sighting> partySeen; // key: global ID of the enemy
	int roundPartyLost = 0; // the round in which the party went out of view, 0: an enemy is in view
	bool searchOrdered = false; // the current actor got its search order in this turn
	Holder<Action> searchAction; // the walk that the search order gives
	ieDword searchActorID = 0; // the enemy that got the order

	// The enemy noticed the fight. It expects the party at this place.
	void NoteAlert(const Actor* enemy, const Point& place);
	// Record which enemies see the party. Returns true if an enemy sees it now.
	bool UpdatePartySightings();
	// An enemy that saw the party can search for it or attack it
	bool PartySearched() const;
	// No creature has the turn and the environment phase is over
	bool RoundComplete() const;
	// The party is out of view, but the fight continues. enemyPresent: the party sees an enemy.
	bool SearchContinues(bool enemyPresent);
	// Let the current enemy search for the party if its script gives no order
	void OrderSearch();
	void OrderInTurn(Actor* enemy, Holder<Action> order);
	void ReleaseSearch();

	// Global IDs of the creatures that a spell summoned in this round. Their first turn is in the next round (B108).
	std::set<ieDword> summonedInRound;
	void NoteSummon(const Actor* actor);

	// A charm that starts in the turn of its target also deletes the order of the target. The next update
	// gives the order of the charm again.
	ieDword charmedInTurn = 0;
	void NoteCharm(const Actor* actor);

	// Global IDs of the creatures that left the party (B167), are imprisoned (B222), petrified (B364)
	// or in no area (B512) and still have a slot
	std::set<ieDword> leavers;
	// The hostile creatures of the turn order. One that becomes neutral leaves it.
	std::set<ieDword> foes;
	// The creature left the party, is imprisoned or petrified. UpdateLeavers takes it out of the turn order.
	void NoteLeave(const Actor* actor);
	void UpdateLeavers();
	void UpdateSurrenders();

	// -------------------------------------------------------------------------
	// Cutscene in a fight (docs/RULES.md, B228)
	// The cutscene plays in real time. The fight waits and keeps its round and turn.
	// -------------------------------------------------------------------------

	bool cutscenePlays = false;
	std::vector<ResRef> cutsceneAreas; // the areas of the party at the start of the cutscene
	// Global IDs of the creatures in the turn order whose orders of the fight wait. An order of the
	// cutscene ends the wait of the creature.
	std::set<ieDword> cutsceneWaiters;
	// runner: the scriptable that starts the cutscene. Its orders do not wait.
	void StartCutscene(const Scriptable* runner);
	void EndCutscene();

	std::vector<ResRef> fightAreas; // the areas of the living party members at the last update of the fight
	std::vector<ResRef> PartyAreas() const;
	// True if no living party member is in one of these areas
	bool PartyLeft(const std::vector<ResRef>& areas) const;
	// The fight is over when the party is in a different area, for example after a journey. An enemy that is
	// in view there starts a new fight (B642).
	void EndFightOfOtherArea();

	// -------------------------------------------------------------------------
	// Turn order (docs/RULES.md, F218)
	// Each creature rolls its initiative one time in a fight. Haste and Slow change the number from the
	// next round. The rolls stay when turn-based mode goes off and on in the same fight.
	// -------------------------------------------------------------------------

	struct InitiativeRoll {
		int number = 0; // the roll with the weapon, the dexterity and the size at this time
		size_t order = 0; // of two creatures with the same number, the lower value goes first
	};
	std::map<ieDword, InitiativeRoll> initiativeRolls; // key: global ID of the creature
	uint32_t enemySeenTime = 0; // turn-based mode is off: the last game time with an enemy in view

	// The initiative of the creature with Haste or Slow. The first call in a fight makes the roll.
	int GetInitiative(const Actor* actor);
	// Turn-based mode went off: delete the rolls when the fight ends
	void UpdateKeptRolls();

	// Global IDs of the creatures that joined the fight in this round. Their first turn is in the next round.
	std::set<ieDword> joinedInRound;
	// Put the slot into its place in list 0. The other creatures keep their order.
	void Join(const InitiativeSlot& slot);

	// -------------------------------------------------------------------------
	// Time Stop (docs/RULES.md, B244)
	// The spell interrupts the round. Its caster gets TIME_STOP_TURNS turns, each with an environment phase.
	// The clock stands still for all other creatures. Then the round continues.
	// -------------------------------------------------------------------------

	static constexpr int TIME_STOP_TURNS = 3;

	struct HeldSlot {
		ieDword actorID = 0;
		int list = 0;
		InitiativeSlot slot; // the actor pointer can be invalid: use actorID
	};
	struct TimeStopState {
		ieDword casterID = 0; // 0: no Time Stop
		int turnsLeft = 0; // the turns after the current turn
		int turn = 0; // the number of the current turn, 0 before the first one
		uint32_t length = 0; // the time in real time, in ticks
		bool started = false; // the round is interrupted
		// The interrupted round
		bool environment = false; // the environment phase of the round ran
		int list = 0;
		uint32_t timeLeft = 0; // the time to the end of the phase
		std::vector<ieDword> waiting; // the creatures of the list that had no turn yet
		std::vector<HeldSlot> laterSlots;
		HeldSlot casterSlot;
		int casterAttacks = 0;
		ieDword casterCooldown = 0;
	};
	TimeStopState timeStop;

	bool TimeStopRuns() const { return timeStop.casterID && !cutscenePlays; }
	// A different value for each turn of the actor in a fight. A Time Stop gives more than one turn in a round.
	uint64_t TurnKey(const Actor* actor) const;
	// The spell takes effect. False: no turn-based fight, or the caster is not in it.
	bool NoteTimeStop(Actor* caster, uint32_t length);
	void StartTimeStop();
	void NextTimeStopTurn();
	void EndTimeStop();
	// The time of the fight moves on, but not for the creatures and the clouds that the spell stops
	static void HoldStopped(uint32_t ticks);

	// A creature that is not a character of the party and fights for it
	bool IsAlly(const Actor* actor) const;
	// The ally takes part in the fight: an enemy of the fight is in its area (docs/RULES.md, B433)
	bool AllyJoins(const Actor* actor) const;
	// Put the allies into the initiative list before the first round
	void AddAllies() const;

	// Global IDs of the creatures outside the turn order that walk in this environment phase,
	// and of the creatures that ended their walk in this phase.
	std::set<ieDword> envWalkers;
	std::set<ieDword> envWalkDone;

	// -------------------------------------------------------------------------
	// Constructor / Destructor
	// -------------------------------------------------------------------------

	TurnBasedCombatManager() = default;
	~TurnBasedCombatManager() = default;

	// -------------------------------------------------------------------------
	// Core Methods
	// -------------------------------------------------------------------------

	// Check if turn-based mode is active.
	// The second condition keeps TBC "on" during the inter-turn time advance
	// (timeTurnBased < timeTurnBasedNeed) even when no actor currently has the turn
	// (e.g. the environment phase), so the frozen-time abstraction stays in effect.
	bool IsTurnBased() const
	{
		return turnBasedEnable && !cutscenePlays && (currentTurnBasedActor != nullptr || turnActorGone || timeTurnBased < timeTurnBasedNeed);
	}

	// The environment phase: no actor has the turn, and the clock runs to the end of the round.
	bool InEnvironmentPhase() const
	{
		return turnBasedEnable && !cutscenePlays && currentTurnBasedActor == nullptr && !turnActorGone && timeTurnBased < timeTurnBasedNeed;
	}

	// The option "Movement speed": 1 to 4 while an enemy walks in its turn, else 1.
	// The game does more updates in the same time, thus the walk has the same steps and the same length.
	float EnemyWalkSpeed() const;

	// Get current slot info
	int GetCurrentTurnBasedSlotNum() const { return currentTurnBasedSlot; }
	int GetCurrentTurnBasedListNum() const { return currentTurnBasedList; }

	// Get initiative slot for current actor (nullptr if list empty / out of range)
	InitiativeSlot* GetCurrentTurnBasedSlot();
	const InitiativeSlot* GetCurrentTurnBasedSlot() const;

	// Get initiative slot for specific actor (nullptr if not in any list)
	InitiativeSlot* GetTurnBasedSlot(Actor* actor);

	// Get next available slot with action for actor
	InitiativeSlot* GetTurnBasedSlotWithAttack(Actor* actor);

	// A phase after the first phase (list 1 or higher) needs a melee attack in the phase before
	// and an enemy in melee range
	bool ExtraPhaseAllowed(int list, const InitiativeSlot& slot) const;
	bool EnemyInMeleeRange(const Actor* actor) const;
	// Add the next phase of the actor when the phase in list ends with a melee attack
	void AddNextPhase(int list, const InitiativeSlot& slot);

	// The actor gets no later phase in this round
	void DropLaterPhases(const Actor* actor);

	// An ability for the next attacks, for example Quivering Palm, does not use the action.
	// The actor attacks with the effect in the same turn (docs/RULES.md, B245, B262, B335).
	static bool IsAttackAbility(const ResRef& spell);
	void NoteAttackAbility(Actor* actor);
	// After such an ability, count the attacks of the round again before the first attack, also in the
	// next round: the effect ends after InitRound counts the attacks
	void UpdateAttacks(Actor* actor);

	// All missiles of the round fly in the turn, at the same target (docs/RULES.md, B235)
	// The actor makes a shot in its turn
	void NoteShot(const Actor* actor, ieDword targetID);
	// The actor still has missiles for the target of its first shot
	bool VolleyRuns(const Actor* actor) const;
	// Keep the turn open between two missiles, and stop the volley when it cannot continue
	void UpdateVolley();

	// Check if attacker can make an opportunity attack against target in this round
	bool CanMakeOpportunityAttack(const Actor* attacker, const Actor* target) const;

	// Check if the actor can make an opportunity attack now, against a creature that comes into its reach
	bool HasThreatRange(const Actor* actor) const;

	// Check if target is an enemy that the actor sees in its melee reach
	bool IsInThreatRange(const Actor* actor, const Actor* target) const;

	// A spell, a shot, a wand or a scroll gives the enemies in reach a free attack (docs/RULES.md, B85, B115)
	bool ActionsProvoke() const { return rules.freeAttacks == TurnRules::FreeAttacks::All; }

	// Check if enemy is a hostile creature that can make an opportunity attack against target now.
	// This does not examine the reach.
	bool ReadyForOpportunityAttack(Actor* enemy, Actor* target) const;

	// The current actor starts a spell or a shot: each enemy with the actor in its reach gets an
	// opportunity attack (docs/RULES.md, B85, B115). Returns true if there is one. The spell or the
	// shot waits for the attacks.
	bool ProvokeByAction(Actor* actor);

	// Global IDs of the enemies that have the target in reach and can make an opportunity attack against it now
	std::vector<ieDword> EnemiesInReach(Actor* target) const;

	// The actor is in an exit and is ready to leave with the travellers (the actor is one of them).
	// The enemies in reach make their free attacks against each traveller first (docs/RULES.md, B159).
	// Returns true if nobody must leave now.
	bool ExitWaits(Actor* actor, std::vector<Actor*> travellers);

	// Give the opportunist back the attack and the action that it had before the opportunity attack
	void RestoreOpportunist();

	// Give an opportunist the order to attack the target. A party member also attacks automatically.
	void OrderOpportunityAttack(Actor* opportunist);

	// Remove the attack order of the opportunity attack, if it is still there
	void ReleaseOpportunityAttack();

	// Check if current actor has free action
	bool HasFreeAction() const;

	// Check if current actor has main action
	bool HasMainAction() const;

	// Use free action for current actor (returns true if had free action)
	bool UseFreeAction();

	// Use main action for current actor (returns true if had main action)
	bool UseMainAction();

	// Spend an action on behalf of a SPECIFIC actor. UseMainAction/UseFreeAction always
	// debit currentTurnBasedActor, so calling them straight from a script action let a
	// bystander's script drain the turn of whoever happened to be on turn. These refuse
	// when a turn is genuinely in progress and the caller is not the actor on it.
	bool SpendMainAction(Actor* actor);
	bool SpendFreeAction(Actor* actor);

	// Use all main actions in all phases for current actor (for spellcasting)
	bool UseAllMainActions();

	// A change of the equipment costs the main action of the turn. One action pays for
	// all changes of the equipment in the same turn.
	bool CanChangeEquipment(Actor* actor) const;
	void PayEquipmentChange(Actor* actor);
	bool EquipmentPaid(const Actor* actor) const { return equipmentPaidBy == actor; }

	// To take an item from a container, or to put it there, costs the main action of the turn.
	// One action pays for all items of one container in the same turn (docs/RULES.md, B182).
	bool CanLoot(const Actor* actor, ieDword containerID) const;
	void PayLoot(Actor* actor, ieDword containerID);

	// The ground is not a container (docs/RULES.md, B225).
	// freeAction true: put an item on the ground, or take it into a quick item slot.
	// freeAction false: take an item into the backpack, for the main action.
	// One action pays for all such items in the same turn.
	bool CanUseGround(const Actor* actor, bool freeAction) const;
	void PayGround(Actor* actor, bool freeAction);

	// To give an item to a different character costs the main action of the turn. One action pays for
	// all items for one receiver in the same turn (docs/RULES.md, B212).
	bool CanGive(const Actor* giver, const Actor* receiver) const;
	void PayGive(Actor* giver, const Actor* receiver);

	// A different weapon from a quick weapon slot costs the free action. If the free action is
	// used, it costs the main action (docs/RULES.md, F110). Not possible in a free attack.
	bool CanChangeWeapon(const Actor* actor) const;
	void PayWeaponChange(const Actor* actor);

	// -------------------------------------------------------------------------
	// Turn Management
	// -------------------------------------------------------------------------

	// Initialize slot at start of turn
	void InitTurnBasedSlot();

	// Start a new round
	void FirstRoundStart();

	// End current actor's turn
	void EndTurn();
	// Continue after the turn of the current actor. The actor can be deleted (turnActorGone).
	void FinishTurn();
	// Give the turn to the creature in the current slot, or to the next slot that can have a turn
	void NextTurn();

	// The player gave the order to cast a spell or to use an item
	void NoteCastOrder(const Actor* actor);
	// A short spell of this actor starts, counts down or flies. Space does not end the turn (B196).
	bool ShortSpellPlays(const Actor* caster) const;

	// Update TBC state (called each frame)
	void UpdateTurnBased();

	// Put each enemy in the view of the party into the initiative list. An invisible enemy
	// takes part in a fight, but it does not start one (docs/RULES.md, B119).
	void AddVisibleEnemies() const;
	void AddVisibleEnemies(const Map* area, int flags) const;
	// The party sees an enemy that starts a turn-based fight in the next update
	bool FightStarts() const;

	// The party can be in more than one area in a fight (docs/RULES.md, B97).
	// A living party member is in the area
	static bool HasParty(const Map* area);
	// The area in view. In a fight, also when turn-based mode goes off and on in it, each other area
	// with a living party member.
	bool IsFightArea(const Map* area) const;
	// A living enemy of the turn order is in the area
	bool HasFoe(const Map* area) const;
	// A party member that is not in the fight, in an area without an enemy of the fight. It walks at once (docs/RULES.md, B529).
	bool WalksOutsideFight(const Actor* actor) const;
	// The visible creature that has the turn in an area that is not in view. Null: no such creature.
	const Actor* ActorInOtherArea() const;

	// An invisible creature that the player must not see: no picture in the turn order (B119)
	static bool IsHidden(const Actor* actor);

	// An enemy in the view of the party that keeps the fight going
	bool EnemyInView(const Actor* actor) const;

	// The environment phase (B40). A creature outside the turn order does one walk in the phase.
	// While a creature that the party can see walks, the phase runs at the normal speed.
	void UpdateEnvironmentPhase();
	bool EnvironmentWalks() const;
	bool EnvironmentWalkDone(const Actor* actor) const;
	// The song, Turn Undead or Find Traps of a creature in the turn order flies in real time. The phase runs at the
	// normal speed until it lands, so the ability works from the start of the next round (B202, B206).
	bool ModalFlies() const;
	// A spell or a missile of a creature in the turn order travels in real time. The phase runs at the normal
	// speed and does not end until it lands (B219).
	bool SpellTravels() const;

	// Reset/clear TBC state
	void resetTurnBased();

	// bgturn: load the picture of each slot again (the option "Monster Portraits" changed)
	void RefreshLanePictures();

	// Drop every reference to an actor that is being destroyed. The initiative lists
	// hold raw Actor*, so without this a deleted actor dangles until the next
	// resetTurnBased(). Called from ~Actor.
	void RemoveActor(Actor* actor);
	void ShiftSavedSlot(size_t list, ptrdiff_t idx);

	// The actor died. A dead party member keeps its slot in list 0 and gets no turn (B59).
	static bool IsDead(const Actor* actor);
	static bool KeepsDeadSlot(const Actor* actor);
	// Remove the dead actors from the lists. A dead party member stays in its slot of list 0.
	void UpdateDeadSlots();

	// Toggle TBC mode
	void ToggleTurnBased();
	// The option "Turn-based fights" of the modded game. The key also changes it.
	void SetTurnBased(bool on);
	void FollowTurnBasedOption();

	// An attack, a spell or an opportunity attack plays
	bool ActionPlays() const;

	// A flame (agannazar's scorcher) of this actor burns. The turn of the actor does not end before it.
	static bool FlameBurns(const Actor* actor);

	// Record the used actions and the used movement of each actor in the initiative lists
	void KeepSpentActions();

	// Remove the actions and the movement that are used less than one round of game time ago
	void RestoreSpentActions();

	// Record the free action of an actor that drinks a potion out of a fight.
	// If the fight starts less than one round later, the potion is the free action of round 1.
	void KeepPotionBeforeFight(const Actor* actor);

	// -------------------------------------------------------------------------
	// Routes
	// -------------------------------------------------------------------------

	// The cost of a step in movement points (1.0 is the movement of a full turn)
	static float StepCost(const Actor* actor, float_t dx, float_t dy);

	// Find the route of an actor to a point. The other actors block the route.
	// An empty path: there is no route. With the range of a spell, a party member has a route only
	// to a point in this range.
	static Path FindRoute(Actor* actor, const Point& dest, int distance, const GoalRange& range = GoalRange());

	// Walk the path as Movable::DoStep does, and find where the movement of this turn ends.
	TurnBasedRoute MeasureRoute(const Actor* actor, const Path& path) const;

	// The current actor is in panic: find the point that is far from the source of the fear and that
	// the movement of this turn reaches. The position of the actor: there is no better point.
	Point FindFleePoint(Actor* actor, const Point& source) const;
};

} // namespace GemRB

#endif // TURNBASEDCOMBATMANAGER_H
