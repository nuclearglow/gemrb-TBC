/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "LootArea.h"

#include "damages.h"
#include "ie_stats.h"

#include "Game.h"
#include "Interface.h"
#include "Map.h"
#include "TileMap.h"

#include "Scriptable/Actor.h"
#include "Scriptable/Container.h"

#include <algorithm>
#include <tuple>

namespace GemRB {

bool InLootCircle(const Point& p, const Point& centre, int feet)
{
	const float x = (p.x - centre.x) / 16.0F;
	const float y = (p.y - centre.y) / 12.0F;
	return x * x + y * y <= float(feet * feet);
}

static LootRow::Side SideOf(const Actor* actor)
{
	const ieDword ea = actor->GetStat(IE_EA);
	if (actor->InParty || ea <= EA_GOODCUTOFF) return LootRow::Side::Friend;
	return ea >= EA_EVILCUTOFF ? LootRow::Side::Enemy : LootRow::Side::Neutral;
}

// The body goes away in a moment, or it is already away.
static bool InPieces(const Actor* actor)
{
	return actor->LastDamageType & (DAMAGE_CHUNKING | DAMAGE_DISINTEGRATE);
}

static LootRow MakeRow(Container* pile, const std::vector<Actor*>& dead)
{
	LootRow row;
	row.pile = pile;
	for (int i = 0; i < pile->inventory.GetSlotCount(); ++i) {
		const CREItem* item = pile->inventory.GetSlotItem(i);
		if (item && core->CanMoveItem(item)) row.slots.push_back(i);
	}

	for (Actor* actor : dead) {
		if (!pile->BBox.PointInside(actor->Pos)) continue;
		if (pile->owner && pile->owner->pieces && InPieces(actor)) continue; // the pile has it
		// the body on top is the last one
		row.body = actor;
		row.side = SideOf(actor);
		row.name = actor->GetDefaultName();
		row.bodies[UnderType(row.side)]++;
	}
	if (pile->owner && (!row.body || pile->owner->pieces)) {
		const LootOwner& owner = *pile->owner;
		const auto side = static_cast<LootRow::Side>(owner.side);
		row.bodies[UnderType(side)]++;
		if (!row.body) {
			row.side = side;
			row.name = owner.name;
		}
	}
	return row;
}

static std::vector<Actor*> GetDead(const Map* map)
{
	std::vector<Actor*> dead;
	for (Actor* actor : map->GetAllActors()) {
		if (actor->GetStat(IE_STATE_ID) & STATE_DEAD) dead.push_back(actor);
	}
	return dead;
}

LootRow GetLootRow(const Map* map, Container* pile)
{
	return MakeRow(pile, GetDead(map));
}

std::vector<LootRow> CollectLoot(const Map* map, const Point& centre, int feet)
{
	std::vector<LootRow> rows;
	const std::vector<Actor*> dead = GetDead(map);

	// a circle around a point in a wall has no line of sight
	const bool walls = !bool(map->GetBlocked(centre) & PathMapFlags::SIDEWALL);
	for (Container* pile : map->TMap->GetContainers()) {
		if (pile->containerType != IE_CONTAINER_PILE) continue;
		if (!pile->inventory.GetSlotCount() || pile->Flags & CONT_DISABLED) continue;
		if (!InLootCircle(pile->Pos, centre, feet) || !map->IsExplored(pile->Pos)) continue; // the map shows piles in the fog
		if (walls && !map->IsVisibleLOS(centre, pile->Pos, nullptr)) continue;
		LootRow row = MakeRow(pile, dead);
		if (!row.slots.empty()) rows.push_back(std::move(row));
	}

	auto key = [&centre](const LootRow& row) {
		const Point way = row.pile->Pos - centre;
		return std::make_tuple(row.side, way.x * way.x * 9 + way.y * way.y * 16, row.pile->GetGlobalID());
	};
	std::sort(rows.begin(), rows.end(), [&key](const LootRow& a, const LootRow& b) { return key(a) < key(b); });
	return rows;
}

LootState GetLootState(const Actor* actor, const Map* map, const Point& centre)
{
	if (!actor->ValidTarget(GA_SELECT | GA_NO_DEAD)) return LootState::NoCondition;
	// Maze and Imprisonment
	if (actor->GetStat(IE_AVATARREMOVAL)) return LootState::NoCondition;
	if (actor->GetCurrentArea() != map || !InLootCircle(actor->Pos, centre, LOOT_DISTANCE)) return LootState::TooFar;
	return LootState::Ready;
}

void KeepLootOwner(const Actor* body, bool pieces)
{
	const Map* map = body->GetCurrentArea();
	if (!map) return;
	// a raised party member leaves only items
	if (body->InParty && !pieces) return;
	Container* pile = map->TMap->GetContainer(body->Pos, IE_CONTAINER_PILE);
	if (!pile || !pile->inventory.GetSlotCount()) return;

	auto owner = std::make_unique<LootOwner>();
	owner->name = body->GetDefaultName();
	owner->strref = body->GetDefaultNameRef();
	owner->picture = body->LanePictureName(false);
	if (owner->picture.IsEmpty()) {
		owner->picture = body->LanePictureName(true);
		owner->monster = true;
	}
	owner->side = static_cast<uint8_t>(SideOf(body));
	owner->pieces = pieces;
	pile->owner = std::move(owner);
}

}
