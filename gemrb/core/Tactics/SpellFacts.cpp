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
#include <memory>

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

	void ReadArea(const Projectile& pro, const ResRef& source, SpellFacts& facts)
	{
		if (!pro.Extension || !pro.Extension->ExplosionRadius) return;
		facts.radius = pro.Extension->ExplosionRadius;
		const ieDword side = pro.Extension->AFlags & PAF_TARGET;
		facts.sparesAllies = side == PAF_ENEMY;
		facts.alliesOnly = side && side != PAF_ENEMY;
		facts.cone = pro.IsCone();
		facts.degrees = pro.Extension->ConeWidth;
		// the same test as in Projectile::FindAreaTargets
		facts.sparesCaster = facts.cone || ((pro.SFlags & PSF_IGNORE_CENTER) && !(pro.Extension->AFlags & PAF_INANIMATE));
		facts.projectile = pro.GetType();
		facts.source = source;
	}

	// spell: its description can give the size. The cast uses the same size (docs/RULES.md, B217).
	void ReadArea(ieWord projectile, const ResRef& spell, int level, SpellFacts& facts)
	{
		Projectile* pro = core->GetProjectileServer()->GetProjectileByIndex(projectile);
		if (!pro) return;
		if (!spell.IsEmpty()) pro->SetSize(SpellSize::Get(spell, level));
		ReadArea(*pro, spell, facts);
		delete pro;
	}

	// True if the effect summons a creature that fights, also with an effect file (EFF)
	bool Summons(const Effect& fx)
	{
		if (fx.Opcode == 177) {
			if (fx.Resource.IsEmpty()) return false;
			const std::unique_ptr<Effect> inner(gamedata->GetEffect(fx.Resource));
			return inner && inner->Opcode != 177 && Summons(*inner);
		}
		// Wizard Eye, the genie of Wish and a rabbit are no help in a fight
		if (fx.Resource == "wizeye" || fx.Resource == "wish01" || fx.Resource == "rabbitsu") return false;
		return PurposeOfEffect(fx) == Purpose::Summon;
	}

	// True if the effect harms its target immediately, also with an effect file (EFF).
	// Damage at the end of a protection (Spirit Armor) does not count.
	bool Harms(const Effect& fx)
	{
		if (fx.TimingMode == FX_DURATION_DELAY_LIMITED || fx.TimingMode == FX_DURATION_DELAY_PERMANENT) return false;
		if (fx.Opcode == 58) return false; // dispel
		if (fx.Opcode == 177) {
			if (fx.Resource.IsEmpty()) return false;
			const std::unique_ptr<Effect> inner(gamedata->GetEffect(fx.Resource));
			return inner && inner->Opcode != 177 && Harms(*inner);
		}
		const Purpose purpose = PurposeOfEffect(fx);
		return purpose == Purpose::Damage || purpose == Purpose::Disable || purpose == Purpose::Debuff;
	}

	void ReadEffect(const Effect& fx, bool forSelf, int level, SpellFacts& facts, int depth)
	{
		// the target of a summoning effect is usually the caster, also in a spell for a point
		if (Summons(fx)) {
			facts.summons = true;
			return;
		}
		// an effect on the caster in a spell for others is a side effect
		if (!forSelf && fx.Target == FX_TARGET_SELF) return;
		const Purpose purpose = PurposeOfEffect(fx);
		if (purpose == Purpose::Damage || purpose == Purpose::Heal) {
			const int dice = fx.DiceThrown * (fx.DiceSides + 1) / 2 + static_cast<int>(fx.Parameter1);
			facts.damage = std::max(facts.damage, dice);
			if (purpose == Purpose::Damage) facts.damageType |= fx.Parameter2 >> 16;
		}
		if (purpose != Purpose::Summon && Rank(purpose) > Rank(facts.purpose)) facts.purpose = purpose;
		if (purpose == Purpose::Damage || purpose == Purpose::Disable || purpose == Purpose::Debuff) facts.harms.push_back(fx.Opcode);
		if (Harms(fx)) facts.harmsTarget = true;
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
			const int subLevel = !fx.Parameter2 && fx.Parameter1 ? fx.Parameter1 : level;
			for (const Effect& other : header.features) ReadEffect(other, self, subLevel, facts, depth + 1);
			if (!facts.radius) ReadArea(header.ProjectileAnimation, fx.Resource, subLevel, facts);
		}
		gamedata->FreeSpell(sub, fx.Resource, false);
	}

	void SetPurpose(SpellFacts& facts)
	{
		if (facts.alliesOnly) facts.purpose = Purpose::Buff;
		// a harmful spell stays harmful: Earthquake also summons an elemental
		if (facts.summons && (facts.purpose == Purpose::Unknown || facts.purpose == Purpose::Buff)) facts.purpose = Purpose::Summon;
	}
}

SpellFacts ReadItemUse(const ITMExtHeader& header, bool potion)
{
	SpellFacts facts;
	facts.onSelf = potion || header.Target == TARGET_SELF || header.Target == TARGET_NONE;
	facts.onPoint = header.Target == TARGET_AREA;
	facts.level = 3; // an item has no level
	for (const Effect* fx : header.features) ReadEffect(*fx, facts.onSelf, 1, facts, 0);
	ReadArea(header.ProjectileAnimation, ResRef(), 1, facts);
	SetPurpose(facts);
	return facts;
}

SpellFacts ReadCloud(const Projectile& cloud)
{
	SpellFacts facts;
	ResRef source;
	const EffectQueue& effects = cloud.GetEffects();
	auto next = effects.GetFirstEffect();
	while (const Effect* fx = effects.GetNextEffect(next)) {
		if (source.IsEmpty()) source = fx->SourceRef;
		ReadEffect(*fx, false, 1, facts, 0);
	}
	ReadArea(cloud, source, facts);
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
		for (const Effect& fx : header->features) ReadEffect(fx, facts.onSelf, casterLevel, facts, 0);
		ReadArea(header->ProjectileAnimation, resref, casterLevel, facts);
		SetPurpose(facts);
	}
	gamedata->FreeSpell(spl, resref, false);
	return facts;
}

bool IsHarmful(Actor* caster, const ResRef& resref)
{
	const Spell* spl = gamedata->GetSpell(resref, true);
	if (!spl) return false;
	const bool hostile = spl->Flags & SF_HOSTILE;
	gamedata->FreeSpell(spl, resref, false);

	const SpellFacts facts = ReadSpell(caster, resref);
	// the data marks most summoning spells as hostile
	if (facts.purpose == Purpose::Summon || facts.alliesOnly) return false;
	return hostile || facts.harmsTarget;
}
}
