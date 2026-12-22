/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "SpellFacts.h"

#include "GameData.h"
#include "Interface.h"
#include "Item.h"
#include "Projectile.h"
#include "ProjectileServer.h"
#include "Spell.h"

#include "Scriptable/Actor.h"

#include <algorithm>

namespace GemRB::Tactics {

namespace {

	// Numbers of the effects in the spell files (opcodes of the original games)
	Purpose PurposeOfEffect(const Effect& fx)
	{
		switch (fx.Opcode) {
			case 12: // damage
			case 13: // death
				return Purpose::Damage;
			case 17: // change of the hit points
				return Purpose::Heal;
			case 5: // charm
			case 24: // panic
			case 39: // sleep
			case 45: // stun
			case 76: // feeblemind
			case 109: // hold
			case 128: // confusion
			case 134: // petrification
			case 154: // entangle
			case 157: // web
			case 158: // grease
			case 175: // hold
			case 185: // hold
			case 217: // sleep
				return Purpose::Disable;
			case 25: // poison
			case 38: // silence
			case 40: // slow
			case 58: // dispel
			case 74: // blindness
			case 80: // deafness
				return Purpose::Debuff;
			case 67: // create a creature
			case 127: // summon monsters
			case 410:
				return Purpose::Summon;
			case 0: // armour class
			case 10: // constitution
			case 119: // mirror images
			case 132: // abilities
			case 23: // morale
			case 27: // resistance to fire, cold and so on
			case 28:
			case 29:
			case 30:
			case 31:
			case 83: // immunity to a missile
			case 84: // resistance to magic fire and cold
			case 85:
			case 106: // morale
			case 206: // immunity to a spell
			case 16: // haste
			case 20: // invisibility
			case 22: // luck
			case 44: // strength
			case 65: // blur
			case 98: // regeneration
			case 101: // immunity to an effect
			case 102: // immunity to a spell level
			case 111: // create a magic weapon
			case 120: // immunity to weapons
			case 166: // magic resistance
			case 218: // stoneskin
				return Purpose::Buff;
			case 33: // saving throws
			case 34:
			case 35:
			case 36:
			case 37:
			case 54: // to hit
				return static_cast<int>(fx.Parameter1) < 0 ? Purpose::Debuff : Purpose::Buff;
			case 15: // dexterity
			case 73: // damage bonus
				return Purpose::Buff;
			default:
				return Purpose::Unknown;
		}
	}

	// The purpose of a spell with more than one effect: the first of these that it has
	int Rank(Purpose purpose)
	{
		switch (purpose) {
			case Purpose::Summon:
				return 6;
			case Purpose::Disable:
				return 5;
			case Purpose::Damage:
				return 4;
			case Purpose::Heal:
				return 3;
			case Purpose::Debuff:
				return 2;
			case Purpose::Buff:
				return 1;
			default:
				return 0;
		}
	}

}

namespace {

	// docs/RULES.md, B19: casting time 9 or more
	bool IsSlow(const Spell* spl, const SPLExtHeader& header)
	{
		return (spl->SpellType == IE_SPL_WIZARD || spl->SpellType == IE_SPL_PRIEST) && header.CastingTime >= 9;
	}

	void ReadArea(ieWord projectile, SpellFacts& facts)
	{
		Projectile* pro = core->GetProjectileServer()->GetProjectileByIndex(projectile);
		if (!pro) return;
		if (pro->Extension && pro->Extension->ExplosionRadius) {
			facts.radius = pro->Extension->ExplosionRadius;
			const ieDword side = pro->Extension->AFlags & PAF_TARGET;
			facts.sparesAllies = side == PAF_ENEMY;
			facts.alliesOnly = side && side != PAF_ENEMY;
			facts.cone = pro->Extension->AFlags & PAF_CONE;
		}
		delete pro;
	}

	void ReadEffect(const Effect& fx, bool forSelf, SpellFacts& facts, int depth)
	{
		// an effect on the caster in a spell for others is a side effect
		if (!forSelf && fx.Target == FX_TARGET_SELF) return;
		const Purpose purpose = PurposeOfEffect(fx);
		if (purpose == Purpose::Damage || purpose == Purpose::Heal) {
			const int dice = fx.DiceThrown * (fx.DiceSides + 1) / 2 + static_cast<int>(fx.Parameter1);
			facts.damage = std::max(facts.damage, dice);
			if (purpose == Purpose::Damage) facts.damageType |= fx.Parameter2 >> 16;
		}
		if (Rank(purpose) > Rank(facts.purpose)) facts.purpose = purpose;
		if (fx.Opcode == 58) facts.dispels = true;
		// a spell that casts another spell
		if ((fx.Opcode != 146 && fx.Opcode != 148) || depth >= 2 || fx.Resource.IsEmpty()) return;
		const Spell* sub = gamedata->GetSpell(fx.Resource, true);
		if (!sub) return;
		if (!sub->ext_headers.empty()) {
			const SPLExtHeader& header = sub->ext_headers[0];
			const bool self = header.Target == TARGET_SELF || header.Target == TARGET_NONE;
			// parameter 2 = 0: the spell has its casting time
			if (fx.Opcode == 146 && fx.Parameter2 == 0 && IsSlow(sub, header)) facts.slow = true;
			for (const Effect& other : header.features) ReadEffect(other, self, facts, depth + 1);
			if (!facts.radius) ReadArea(header.ProjectileAnimation, facts);
		}
		gamedata->FreeSpell(sub, fx.Resource, false);
	}

}

SpellFacts ReadItemUse(const ITMExtHeader& header, bool potion)
{
	SpellFacts facts;
	facts.onSelf = potion || header.Target == TARGET_SELF || header.Target == TARGET_NONE;
	facts.onPoint = header.Target == TARGET_AREA;
	facts.level = 3; // an item has no level
	for (const Effect* fx : header.features) ReadEffect(*fx, facts.onSelf, facts, 0);
	ReadArea(header.ProjectileAnimation, facts);
	if (facts.alliesOnly) facts.purpose = Purpose::Buff;
	return facts;
}

SpellFacts ReadSpell(Actor* caster, const ResRef& resref)
{
	SpellFacts facts;
	const Spell* spl = gamedata->GetSpell(resref, true);
	if (!spl) return facts;
	const int casterLevel = std::max<int>(1, caster->GetCasterLevel(spl->SpellType));
	const SPLExtHeader* header = spl->GetExtHeader(spl->GetHeaderIndexFromLevel(casterLevel));
	if (header) {
		facts.level = std::max<int>(1, spl->SpellLevel);
		facts.slow = IsSlow(spl, *header);
		facts.onSelf = header->Target == TARGET_SELF || header->Target == TARGET_NONE;
		facts.onPoint = header->Target == TARGET_AREA;
		for (const Effect& fx : header->features) ReadEffect(fx, facts.onSelf, facts, 0);
		ReadArea(header->ProjectileAnimation, facts);
		if (facts.alliesOnly) facts.purpose = Purpose::Buff;
	}
	gamedata->FreeSpell(spl, resref, false);
	return facts;
}

}
