/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "Knowledge.h"

#include "ie_stats.h"

#include "GameData.h"
#include "Inventory.h"
#include "Item.h"
#include "Map.h"
#include "Narrator.h"

#include "Scriptable/Actor.h"

#include <map>
#include <set>

namespace GemRB::Tactics {

namespace {

	// A lost creature is remembered for this number of rounds
	constexpr int MEMORY_ROUNDS = 2;

	struct Sight {
		Point place;
		int round = 0;
	};

	// Damage types that are not physical: acid, cold, electricity, fire, poison, magic, magic fire and cold
	constexpr unsigned int ELEMENTS = 0x1 | 0x2 | 0x4 | 0x8 | 0x20 | 0x40 | 0x200 | 0x400;

	// target, type of the weapon -> the highest enchantment that did nothing
	std::map<std::pair<ScriptID, ieDword>, ieDword> uselessWeapons;
	std::set<std::pair<ScriptID, unsigned int>> uselessDamage;
	std::map<ScriptID, int> resisted;
	std::map<ScriptID, Sight> lastSeen;
	std::set<ScriptID> casters;
	int newestRound = 0;

}

bool Sees(const Actor* observer, const Actor* target)
{
	const Map* area = observer->GetCurrentArea();
	if (!area || target->IsInvisibleTo(observer)) return false;
	// A fight is loud: an actor notices another one at two times its usual sight range.
	if (!WithinRange(target, observer->Pos, observer->GetVisualRange() * 2)) return false;
	return area->IsVisibleLOS(observer->SMPos, target->SMPos, observer);
}

void RememberPlace(const Actor* target, int round)
{
	if (round < newestRound) {
		lastSeen.clear();
		casters.clear();
		uselessWeapons.clear();
		uselessDamage.clear();
		resisted.clear();
	}
	newestRound = round;
	lastSeen[target->GetGlobalID()] = { target->Pos, round };
}

bool LastSeenPlace(const Actor* actor, int round, Point& place)
{
	bool found = false;
	for (const auto& entry : lastSeen) {
		if (round - entry.second.round > MEMORY_ROUNDS) continue;
		if (found && Distance(actor->Pos, entry.second.place) >= Distance(actor->Pos, place)) continue;
		place = entry.second.place;
		found = true;
	}
	return found;
}

void NoteUselessWeapon(Actor* attacker, const Actor* target)
{
	if (!attacker || !Narrates()) return;
	const WeaponInfo& weapon = attacker->weaponInfo[attacker->usedLeftHand];
	const auto added = uselessWeapons.emplace(std::make_pair(target->GetGlobalID(), weapon.itemtype), weapon.enchantment);
	if (!added.second && added.first->second >= weapon.enchantment) return;
	added.first->second = weapon.enchantment;
	if (!attacker->IsPC()) Say(attacker, fmt::format(u"sees that this weapon does nothing to {}.", target->GetShortName()));
}

void NoteUselessDamage(const Actor* target, unsigned int damageType)
{
	if (Narrates() && (damageType & ELEMENTS)) uselessDamage.insert({ target->GetGlobalID(), damageType & ELEMENTS });
}

void NoteResisted(const Actor* target)
{
	if (Narrates()) resisted[target->GetGlobalID()]++;
}

bool WeaponIsUseless(const Actor* attacker, const Actor* target)
{
	const WeaponInfo& weapon = attacker->weaponInfo[0];
	const auto found = uselessWeapons.find({ target->GetGlobalID(), weapon.itemtype });
	return found != uselessWeapons.end() && weapon.enchantment <= found->second;
}

bool DamageIsUseless(const Actor* target, unsigned int damageType)
{
	return uselessDamage.count({ target->GetGlobalID(), damageType & ELEMENTS });
}

int TimesResisted(const Actor* target)
{
	const auto found = resisted.find(target->GetGlobalID());
	return found == resisted.end() ? 0 : found->second;
}

bool Shoots(const Actor* actor)
{
	return actor->weaponInfo[0].wflags & WEAPON_RANGED;
}

int Wounds(const Actor* target)
{
	const int maxHP = std::max<int>(1, target->GetStat(IE_MAXHITPOINTS));
	const int lost = maxHP - static_cast<int>(target->GetStat(IE_HITPOINTS));
	return std::min(3, std::max(0, 4 * lost / maxHP));
}

int Armour(const Actor* target)
{
	const int slot = Inventory::GetArmorSlot();
	const CREItem* worn = slot >= 0 ? target->inventory.GetSlotItem(slot) : nullptr;
	if (!worn) return 0;
	const Item* item = gamedata->GetItem(worn->ItemResRef, true);
	if (!item) return 0;
	// the look of the armour: 2A leather, 3A mail, 4A plate
	const char kind = item->AnimationType[0];
	gamedata->FreeItem(item, worn->ItemResRef, false);
	return kind >= '2' && kind <= '4' ? kind - '1' : 0;
}

void NoteCasting(const Actor* actor)
{
	casters.insert(actor->GetGlobalID());
}

bool LooksLikeCaster(const Actor* target)
{
	if (casters.count(target->GetGlobalID())) return true;
	// only a person: a creature with a party seat or with an item in the armour slot
	return target->InParty && Armour(target) == 0;
}

}
