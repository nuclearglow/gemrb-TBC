/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "GUI/ThreatRange.h"

#include "Interface.h"
#include "Map.h"
#include "TurnBasedCombatManager.h"

#include "Scriptable/Actor.h"

#include <algorithm>

namespace GemRB {

constexpr int DEFAULT_OPACITY = 20; // percent
constexpr int MIN_OPACITY = 5;
constexpr int MAX_OPACITY = 50;

static const Color colorThreat(232, 40, 32, 255);

ThreatRange::Show ThreatRange::GetShow()
{
	const auto& vars = core->GetDictionary();
	// the rules of the turn that runs can be older than the option
	if (!vars.Get("TB Opportunity Attacks", 2)) return Show::Off;
	const int value = vars.Get("TB Threat Range", int(Show::Always));
	return value < int(Show::Off) || value > int(Show::Always) ? Show::Always : Show(value);
}

// The reach is not a full number of feet: the feet circle of the creature is a part of it (see WithinPersonalRange).
// The feet circle of an enemy in reach touches the red circle.
static Size GetReach(const Actor* actor)
{
	const int feet = static_cast<int>(actor->GetWeaponRange(false));
	const int body = actor->CircleSize2Radius() * 4;
	return Size(feet * 16 + body, feet * 12 + body);
}

void ThreatRange::Update(const Map* area, const Actor* hovered, double zoom)
{
	map = area;
	const Show show = GetShow();
	// not IsTurnBased: it is false for a moment between two rounds
	if (!map || show == Show::Off || !core->IsTurnBasedFight()) {
		circles.clear();
		return;
	}

	const TurnBasedCombatManager& tbc = core->tbcManager;
	const int opacity = Clamp<int>(core->GetDictionary().Get("TB Threat Range Opacity", DEFAULT_OPACITY), MIN_OPACITY, MAX_OPACITY);
	AreaPreview::CircleLook look;
	look.clear = AreaPreview::GetClear(100 - opacity);
	// the circle is only a hint: the border is as faint as the fill
	look.line = opacity * 2.55F;
	// not thinner on the screen when the map is small
	look.width = 1 / std::min(1.0, zoom);
	look.light = 0.1F;

	size_t count = 0;
	for (const InitiativeSlot& slot : tbc.initiatives[0]) {
		const Actor* actor = slot.actor;
		if (!actor || (show == Show::Hover && actor != hovered)) continue;
		if (actor->GetCurrentArea() != map || !AreaPreview::IsKnown(map, actor) || !tbc.HasThreatRange(actor)) continue;

		// the circles of the last frame keep their memory
		if (count == circles.size()) circles.emplace_back();
		Circle& circle = circles[count++];
		circle.id = actor->GetGlobalID();
		circle.centre = actor->Pos;
		circle.half = GetReach(actor);
		circle.marks.clear();
		circle.area.ShowCircle(map, circle.centre, circle.half, colorThreat, false, look);
		if (!actor->IsSelected()) continue;
		for (const InitiativeSlot& other : tbc.initiatives[0]) {
			if (other.actor && AreaPreview::IsKnown(map, other.actor) && tbc.IsInThreatRange(actor, other.actor)) {
				circle.marks.push_back(other.actor->GetGlobalID());
			}
		}
	}
	circles.resize(count);
}

void ThreatRange::Draw(const Point& viewport) const
{
	for (const Circle& circle : circles) circle.area.Draw(viewport);

	std::vector<ieDword> marked;
	for (const Circle& circle : circles) {
		for (ieDword id : circle.marks) {
			if (std::find(marked.begin(), marked.end(), id) != marked.end()) continue;
			marked.push_back(id);
			const Actor* actor = map->GetActorByGlobalID(id);
			if (actor) AreaPreview::DrawFaintMark(actor->Pos - viewport, actor->CircleSize2Radius(), colorThreat);
		}
	}
}

}
