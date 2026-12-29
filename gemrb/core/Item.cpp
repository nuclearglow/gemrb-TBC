// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

// This class represents the .itm (item) files of the engine
// Items are all the weapons, armor, carriable quest objects, etc.

#include "Item.h"

#include "ie_stats.h"

#include "DisplayMessage.h"
#include "Interface.h"
#include "Projectile.h"
#include "ProjectileServer.h"

#include "Logging/Logging.h"
#include "Scriptable/Actor.h"

namespace GemRB {

ieStrRef Item::GetItemName(bool identified) const
{
	if (identified) {
		if (static_cast<int>(ItemNameIdentified) >= 0) return ItemNameIdentified;
		return ItemName;
	}
	if (static_cast<int>(ItemName) >= 0) {
		return ItemName;
	}
	return ItemNameIdentified;
}

ieStrRef Item::GetItemDesc(bool identified) const
{
	if (identified) {
		if (static_cast<int>(ItemDescIdentified) >= 0) return ItemDescIdentified;
		return ItemDesc;
	}
	if (static_cast<int>(ItemDesc) >= 0) {
		return ItemDesc;
	}
	return ItemDescIdentified;
}

// In a turn of turn-based mode the clock does not move. A potion starts its animation and its
// sound after a delay of one second: in turn-based mode these short delays start at once (B36).
static void StartPotionDelayNow(Effect* fx)
{
	if (fx->Duration > 1) return;
	if (fx->TimingMode == FX_DURATION_DELAY_LIMITED) {
		fx->TimingMode = FX_DURATION_INSTANT_LIMITED;
	} else if (fx->TimingMode == FX_DURATION_DELAY_PERMANENT) {
		fx->TimingMode = FX_DURATION_INSTANT_PERMANENT;
	} else if (fx->TimingMode == FX_DURATION_DELAY_UNSAVED) {
		fx->TimingMode = FX_DURATION_PERMANENT_UNSAVED;
	}
}

// Tell the player how many hit points a healing potion gives (B198).
static void ApplyPotion(EffectQueue& effects, Actor* drinker, Scriptable* caster)
{
	static EffectRef healRef = { "CurrentHPModifier", -1 };
	bool heals = effects.HasEffect(healRef) != nullptr;
	auto oldHP = static_cast<ieDwordSigned>(drinker->GetBase(IE_HITPOINTS));
	core->ApplyEffectQueue(&effects, drinker, caster);

	auto points = static_cast<ieDwordSigned>(drinker->GetBase(IE_HITPOINTS)) - oldHP;
	if (!heals || points < 0 || !core->HasFeedback(FT_STATES)) return;
	String msg = fmt::format(u"{} heals {} Hit Point{}.", drinker->GetShortName(), points, points == 1 ? u"" : u"s");
	displaymsg->DisplayString(msg, GUIColors::WHITE, nullptr);
}

// In turn-based mode the Wand of Lightning fires one bolt for each use, not six. The bolt does
// 6d6 damage, not 3d6 (B96). The saving throw stays as it is.
static bool IsStrongBolt(const Item* item, int usage, Actor* user)
{
	if (usage < 0 || !user || !core->IsTurnBased() || !user->InInitiativeList()) {
		return false;
	}
	return item->Name == "WAND07" && item->extHeaders[usage].TargetNumber > 1;
}

//-1 will return equipping feature block
//otherwise returns the n'th feature block
EffectQueue Item::GetEffectBlock(Scriptable* self, const Point& pos, int usage, ieDwordSigned invslot, ieDword pro) const
{
	auto it = equipping_features.begin();
	auto end = equipping_features.end();

	if (usage >= int(extHeaders.size())) {
		return {};
	}
	if (usage >= 0) {
		it = extHeaders[usage].features.begin();
		end = extHeaders[usage].features.end();
	}

	//collecting all self affecting effects in a single queue, so the random value is rolled only once
	EffectQueue fxqueue;
	EffectQueue selfqueue;
	Actor* target = Scriptable::As<Actor>(self);
	static int casterLevel = gamedata->GetMiscRule("ITEM_CASTERLEVEL");
	bool potion = usage >= 0 && ItemType == 9; // 9: IT_POTION
	bool potionNow = potion && core->IsTurnBased();
	bool strongBolt = IsStrongBolt(this, usage, target);
	static EffectRef damageRef = { "Damage", -1 };
	const ieDword damageOpcode = EffectQueue::ResolveEffect(damageRef);

	for (; it != end; ++it) {
		Effect& fx = *it->get();
		fx.InventorySlot = invslot;
		fx.CasterLevel = casterLevel;
		fx.CasterID = self->GetGlobalID();
		if (usage >= 0) {
			//this is not coming from the item header, but from the recharge flags
			fx.SourceFlags = extHeaders[usage].RechargeFlags;
		} else {
			fx.SourceFlags = 0;
		}

		if (fx.Target != FX_TARGET_PRESET && EffectQueue::OverrideTarget(&fx)) {
			fx.Target = FX_TARGET_PRESET;
		}

		if (fx.Target == FX_TARGET_SELF) {
			fx.Projectile = 0;
			fx.Pos = pos;
			if (target) {
				auto copy = std::make_unique<Effect>(fx);
				if (potionNow) StartPotionDelayNow(copy.get());
				selfqueue.AddEffect(std::move(copy));
			}
		} else {
			fx.Projectile = pro;
			auto copy = std::make_unique<Effect>(fx);
			if (potionNow) StartPotionDelayNow(copy.get());
			if (strongBolt && copy->Opcode == damageOpcode) copy->DiceThrown *= 2;
			fxqueue.AddEffect(std::move(copy));
		}
	}
	if (target && selfqueue.GetEffectsCount()) {
		if (potion) {
			ApplyPotion(selfqueue, target, self);
		} else {
			core->ApplyEffectQueue(&selfqueue, target, self);
		}
	}

	//adding a pulse effect for weapons (PST)
	//if it is an equipping effect block
	if (usage == -1 && WieldColor != 0xffff && Flags & IE_ITEM_PULSATING) {
		auto tmp = BuildGlowEffect(WieldColor);
		if (tmp) {
			tmp->InventorySlot = invslot;
			tmp->Projectile = pro;
			fxqueue.AddEffect(std::move(tmp));
		}
	}
	return fxqueue;
}

/** returns the average damage this weapon would cause */
// there might not be any target, so we can't consider also AltDiceThrown ...
int Item::GetDamagePotential(bool ranged, const ITMExtHeader*& header) const
{
	header = GetWeaponHeader(ranged);
	if (header) {
		return header->DiceThrown * (header->DiceSides + 1) / 2 + header->DamageBonus;
	}
	return -1;
}

int Item::GetWeaponHeaderNumber(bool ranged) const
{
	for (size_t ehc = 0; ehc < extHeaders.size(); ehc++) {
		const ITMExtHeader* extHeader = &extHeaders[ehc];
		if (extHeader->Location != ITEM_LOC_WEAPON) {
			continue;
		}
		unsigned char AType = extHeader->AttackType;
		if (ranged) {
			if ((AType != ITEM_AT_PROJECTILE) && (AType != ITEM_AT_BOW)) {
				continue;
			}
		} else {
			if (AType != ITEM_AT_MELEE) {
				continue;
			}
		}
		return int(ehc);
	}
	return 0xffff; //invalid extheader number
}

int Item::GetEquipmentHeaderNumber(int cnt) const
{
	for (size_t ehc = 0; ehc < extHeaders.size(); ehc++) {
		const ITMExtHeader* extHeader = &extHeaders[ehc];
		if (extHeader->Location != ITEM_LOC_EQUIPMENT) {
			continue;
		}
		if (extHeader->AttackType != ITEM_AT_MAGIC) {
			continue;
		}

		if (cnt) {
			cnt--;
			continue;
		}
		return int(ehc);
	}
	return 0xffff; //invalid extheader number
}

const ITMExtHeader* Item::GetWeaponHeader(bool ranged) const
{
	//start from the beginning
	return GetExtHeader(GetWeaponHeaderNumber(ranged));
}

// returns the requested extended header
// -1 will return melee weapon header, -2 the ranged one
const ITMExtHeader* Item::GetExtHeader(int which) const
{
	if (which < 0) return GetWeaponHeader(which == -2);

	if (static_cast<int>(extHeaders.size()) <= which) {
		return nullptr;
	}
	return &extHeaders[which];
}

int Item::UseCharge(std::array<ieWord, CHARGE_COUNTERS>& charges, int header, bool expend) const
{
	const ITMExtHeader* ieh = GetExtHeader(header);
	if (!ieh) return 0;
	int type = ieh->ChargeDepletion;

	int ccount;
	if (header >= CHARGE_COUNTERS || header < 0 || MaxStackAmount) {
		header = 0;
	}
	ccount = charges[header];

	//if the item started from 0 charges, then it isn't depleting
	if (ieh->Charges == 0) {
		return CHG_NONE;
	}
	if (expend) {
		charges[header] = --ccount;
	}

	if (ccount > 0) {
		return CHG_NONE;
	}
	if (type == CHG_NONE) {
		charges[header] = 0;
	}
	return type;
}

//returns a projectile loaded with the effect queue
std::unique_ptr<Projectile> Item::GetProjectile(Scriptable* self, int header, const Point& target, ieDwordSigned invslot, int miss) const
{
	const ITMExtHeader* eh = GetExtHeader(header);
	if (!eh) {
		return nullptr;
	}
	ieDword idx = eh->ProjectileAnimation;
	auto pro = core->GetProjectileServer()->GetProjectileByIndex(idx);
	int usage;
	if (header >= 0) {
		usage = header;
	} else {
		usage = GetWeaponHeaderNumber(header == -2);
	}
	if (!miss) {
		pro->SetEffects(GetEffectBlock(self, target, usage, invslot, idx));
	}
	pro->Range = eh->Range;
	pro->form = eh->AttackType;
	return pro;
}

//this is the implementation of the weapon glow effect in PST
std::unique_ptr<Effect> Item::BuildGlowEffect(int gradient) const
{
	static EffectRef glowRef = { "Color:PulseRGB", -1 };
	//this type of colour uses PAL32, a PST specific palette
	//palette entry to RGB conversion
	const auto& pal32 = core->GetPalette32(gradient);
	ieDword rgb = (pal32[16].r << 16) | (pal32[16].g << 8) | pal32[16].b;
	ieDword location = 0;
	ieDword speed = 128 << 16;
	auto fx = EffectQueue::CreateEffect(glowRef, rgb, location | speed, FX_DURATION_INSTANT_WHILE_EQUIPPED);
	return fx;
}

unsigned int Item::GetCastingDistance(int idx) const
{
	const ITMExtHeader* seh = GetExtHeader(idx);
	if (!seh) {
		Log(ERROR, "Item", "Cannot retrieve item header!!! required header: {}, maximum: {}",
		    idx, (int) extHeaders.size());
		return 0;
	}
	return (unsigned int) seh->Range;
}

// returns a vector with details about any extended headers containing fx_damage
std::vector<DMGOpcodeInfo> Item::GetDamageOpcodesDetails(const ITMExtHeader* header) const
{
	static EffectRef fx_damage_ref = { "Damage", -1 };
	ieDword damageOpcode = EffectQueue::ResolveEffect(fx_damage_ref);
	std::multimap<ieDword, DamageInfoStruct>::iterator it;
	std::vector<DMGOpcodeInfo> damage_opcodes;
	if (!header) return damage_opcodes;
	for (const auto& fx : header->features) {
		if (fx->Opcode == damageOpcode) {
			// damagetype is the same as in dmgtype.ids but GemRB uses those values
			// shifted by two bytes
			// 0-3 -> 0 (crushing)
			// 2^16+[0-3] -> 1 (acid)
			// 2^17+[0-3] -> 2 (cold)
			// 2^18+[0-3] -> 4 (electricity)
			// and so on. Should be fine up until DAMAGE_MAGICFIRE, where we may start making wrong lookups
			ieDword damagetype = fx->Parameter2 >> 16;
			it = core->DamageInfoMap.find(damagetype);
			if (it == core->DamageInfoMap.end()) {
				Log(ERROR, "Combat", "Unhandled damagetype: {}", damagetype);
				continue;
			}
			DMGOpcodeInfo damage;
			// it's lower case instead of title case, but let's see how long it takes for anyone to notice - 26.12.2012
			damage.TypeName = core->GetString(it->second.strref, STRING_FLAGS::NONE);
			damage.DiceThrown = fx->DiceThrown;
			damage.DiceSides = fx->DiceSides;
			damage.DiceBonus = fx->Parameter1;
			damage.Chance = fx->ProbabilityRangeMax - fx->ProbabilityRangeMin;
			damage_opcodes.push_back(std::move(damage));
		}
	}
	return damage_opcodes;
}


}
