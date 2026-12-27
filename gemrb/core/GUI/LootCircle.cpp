/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "GUI/LootCircle.h"

#include "Animation.h"
#include "DisplayMessage.h"
#include "Game.h"
#include "Interface.h"
#include "Map.h"
#include "ScriptEngine.h"
#include "SpritePainter.h"
#include "TileMap.h"

#include "GUI/GameControl.h"
#include "Scriptable/Actor.h"
#include "Scriptable/Container.h"
#include "Video/Perf.h"
#include "Video/Video.h"

#include <algorithm>

namespace GemRB {

constexpr int EDGE = 3; // pixels
constexpr int HOVER_FEET = 15; // a large body is over a point that is this far from its pile
constexpr size_t MAX_EDGES = 200;
constexpr float USUAL_TRANSPARENCY = 73.3F; // percent, the average of the fill of a spell area without the moving waves

static const Color colorCircle(255, 200, 60, 255);

// 50 to 100 percent in steps of 5. 100: only the border. A value of the old slider gives the default value.
static float GetClear(int percent)
{
	if (percent < 50 || percent > 100 || percent % 5) percent = 80;
	if (percent <= USUAL_TRANSPARENCY) return percent / USUAL_TRANSPARENCY;
	return 1 + (percent - USUAL_TRANSPARENCY) / (100 - USUAL_TRANSPARENCY);
}

// for each LootRow::Side
static const Color sideColors[] = {
	Color(255, 204, 104, 255), Color(255, 120, 90, 255), Color(110, 230, 150, 255), Color(120, 220, 235, 255)
};

bool LootCircle::IsPossible(const GameControl& gc)
{
	return core->GetGame() && !gc.InDialog() && !gc.GetScreenFlags().Test(ScreenFlags::Cutscene) &&
		gc.GetTargetMode() == TargetMode::None && !core->IsTurnBasedFight() && gc.IsReceivingEvents();
}

bool LootCircle::KeyDown(const GameControl& gc)
{
	if (!IsPossible(gc)) return false;
	held = true;
	return true;
}

bool LootCircle::KeyUp()
{
	const bool used = held;
	held = false;
	return used;
}

void LootCircle::Clear()
{
	active = false;
	single = nullptr;
	rows.clear();
	circle.Hide();
}

void LootCircle::Update(const GameControl& gc, const Point& mouse, bool onMap, bool canHover, Container* over)
{
	const Map* area = core->GetGame()->GetCurrentArea();
	Clear();
	if (area != map) {
		edges.clear();
		map = area;
	}
	if (!area) return;
	ContinueWalk(gc);
	if (!IsPossible(gc)) {
		held = false;
		return;
	}
	const auto& vars = core->GetDictionary();
	const bool always = vars.Get("Always Enhanced Loot", 0) != 0;
	if (!onMap || (!held && !(always && canHover))) return;

	feet = Clamp<int>(vars.Get("Loot Circle Radius", 10), 5, 20);
	if (held) {
		centre = mouse;
		active = true;
		rows = CollectLoot(area, centre, feet);
	} else {
		HoverLoot(mouse, over);
	}
	if (!active) return;
	AreaPreview::CircleLook look;
	look.clear = GetClear(vars.Get("Loot Circle Transparency", 80));
	// not thinner on the screen when the map is small
	look.width = 1 / std::min(1.0, gc.Zoom());
	look.turning = vars.Get("Animated Loot Circle", 1) != 0;
	circle.ShowCircle(area, centre, feet, colorCircle, rows.empty(), look);
}

// The option "Always use Enhanced Loot": the mouse is on a body or on a pile
void LootCircle::HoverLoot(const Point& mouse, Container* over)
{
	Container* pile = nullptr;
	for (const LootRow& row : CollectLoot(map, mouse, HOVER_FEET)) {
		if (row.pile == over) {
			pile = over;
			break;
		}
		if (!pile && row.body && row.body->IsOverSprite(mouse, false)) pile = row.pile;
	}
	if (!pile) return;

	centre = pile->Pos;
	rows = CollectLoot(map, centre, feet);
	int count = 0;
	for (const LootRow& row : rows) {
		count += row.side == LootRow::Side::Items ? 1 : row.bodies[1] + row.bodies[2] + row.bodies[3];
	}
	if (count > 1) {
		active = true;
		return;
	}
	rows.clear();
	single = pile;
}

static void OpenWindow(const Point& p)
{
	const ScriptEngine::FunctionParameters params { ScriptEngine::Parameter(p.x), ScriptEngine::Parameter(p.y) };
	core->GetGUIScriptEngine()->RunFunction("LootWindow", "OpenLootWindow", params);
}

void LootCircle::Click(const GameControl& gc)
{
	if (rows.empty()) return;
	walk = Walk();

	Actor* walker = nullptr;
	int best = 0;
	const Game* game = core->GetGame();
	for (int i = 0; i < game->GetPartySize(false); ++i) {
		Actor* pc = game->GetPC(i, false);
		const LootState state = GetLootState(pc, map, centre);
		if (state == LootState::Ready) {
			held = false;
			OpenWindow(centre);
			return;
		}
		if (state == LootState::NoCondition || pc->GetCurrentArea() != map) continue;
		// a selected character walks before the others
		const int way = SquaredDistance(pc->Pos, centre) / 16 + (pc->IsSelected() ? 0 : 1 << 24);
		if (!walker || way < best) {
			walker = pc;
			best = way;
		}
	}
	if (!walker) {
		displaymsg->DisplayString(u"No character is in a condition to loot.", GUIColors::WHITE, nullptr);
		return;
	}
	gc.CreateMovement(walker, centre, false);
	walk.actor = walker->GetGlobalID();
	walk.time = game->GetGameTime();
	walk.centre = centre;
	walk.map = map;
}

void LootCircle::ContinueWalk(const GameControl& gc)
{
	if (!walk.actor) return;
	const Actor* actor = map->GetActorByGlobalID(walk.actor);
	if (!actor || map != walk.map || core->IsTurnBasedFight()) {
		walk = Walk();
		return;
	}
	if (!IsPossible(gc)) return;
	if (GetLootState(actor, map, walk.centre) == LootState::Ready) {
		const Point place = walk.centre;
		walk = Walk();
		if (!CollectLoot(map, place, feet).empty()) OpenWindow(place);
		return;
	}
	// the walk starts some moments after the order
	const ieDword time = core->GetGame()->GetGameTime();
	if (time < walk.time + core->Time.defaultTicksPerSec) return;
	if (walk.target.IsZero()) walk.target = actor->Destination;
	// a new order, or something is in the way
	if (!actor->InMove() || actor->Destination != walk.target) walk = Walk();
}

// The pictures of a row and their place on the map
struct Look {
	std::vector<std::pair<Holder<Sprite2D>, Holder<Palette>>> pictures;
	Point base;
	bool ground = false; // pictures of items
};

static Look GetLook(const LootRow& row)
{
	Look look;
	if (row.body) {
		for (const auto& part : row.body->GetCurrentStanceAnim()) {
			Holder<Sprite2D> frame = part.first ? part.first->CurrentFrame() : nullptr;
			if (frame) look.pictures.emplace_back(frame, part.second);
		}
		look.base = row.body->Pos - Point(0, row.body->GetElevation());
		if (!look.pictures.empty()) return look;
	}
	look.base = row.pile->Pos;
	look.ground = true;
	for (const auto& icon : row.pile->groundicons) {
		if (icon) look.pictures.emplace_back(icon, nullptr);
	}
	return look;
}

static SpritePainter Paint(const Look& look, int border, Point& origin)
{
	Region box;
	for (const auto& picture : look.pictures) {
		const Region place(Point() - picture.first->Frame.origin, picture.first->Frame.size);
		if (box.size.IsInvalid()) {
			box = place;
		} else {
			box.ExpandToRegion(place);
		}
	}
	box.ExpandAllSides(border);
	SpritePainter painter(box.size);
	for (const auto& picture : look.pictures) {
		Holder<Palette> palette = picture.second;
		if (look.ground && picture.first->GetPalette()) {
			// the color 1 of a ground picture is its edge
			palette = MakeHolder<Palette>(*picture.first->GetPalette());
			palette->SetColor(1, Color(0, 0, 0, 0));
		}
		painter.Blit(picture.first, Point() - picture.first->Frame.origin - box.origin, palette);
	}
	origin = Point() - box.origin;
	return painter;
}

Holder<Sprite2D> LootCircle::Compose(const LootRow& row)
{
	const Look look = GetLook(row);
	if (look.pictures.empty()) return nullptr;
	Point origin;
	return Paint(look, 0, origin).Make(origin);
}

const LootCircle::Edge& LootCircle::GetEdge(const LootRow& row) const
{
	const Look look = GetLook(row);
	std::vector<Holder<Sprite2D>> frames;
	for (const auto& picture : look.pictures) frames.push_back(picture.first);

	if (edges.size() > MAX_EDGES) edges.clear();
	Edge& edge = edges[row.pile->GetGlobalID()];
	edge.base = look.base;
	if (edge.frames == frames && edge.side == row.side) return edge;
	edge.frames = frames;
	edge.side = row.side;
	edge.sprite = nullptr;
	if (frames.empty()) return edge;

	Perf::Zone zone("lootedge.make");
	Point origin;
	const SpritePainter body = Paint(look, EDGE + 1, origin);
	const Size size = body.Dimensions();
	SpritePainter painter(size);
	static const uint8_t alpha[EDGE] = { 255, 130, 70 };
	Color color = sideColors[UnderType(row.side)];
	for (int y = 0; y < size.h; ++y) {
		for (int x = 0; x < size.w; ++x) {
			if (body.Get(x, y).a) continue;
			int ring = EDGE;
			for (int v = -EDGE; v <= EDGE; ++v) {
				for (int u = -EDGE; u <= EDGE; ++u) {
					if (x + u < 0 || y + v < 0 || x + u >= size.w || y + v >= size.h || !body.Get(x + u, y + v).a) continue;
					const int way = u * u + v * v;
					for (int r = 0; r < ring; ++r) {
						if (way <= (r + 1) * (r + 1) + 1) ring = r;
					}
				}
			}
			if (ring == EDGE) continue;
			color.a = alpha[ring];
			painter.Put(x, y, color);
		}
	}
	edge.sprite = painter.Make(origin);
	return edge;
}

void LootCircle::Draw(const Point& viewport) const
{
	if (!active) return;
	circle.Draw(viewport);
	Perf::Zone zone("lootedge");
	for (const LootRow& row : rows) {
		const Edge& edge = GetEdge(row);
		if (edge.sprite) VideoDriver->BlitGameSprite(edge.sprite, edge.base - viewport, BlitFlags::BLENDED);
	}
}

void LootCircle::DrawText(const GameControl& gc) const
{
	if (!active || rows.empty()) return;
	int count[4] = {};
	for (const LootRow& row : rows) {
		for (int side = 1; side < 4; ++side) count[side] += row.bodies[side];
		if (row.side == LootRow::Side::Items) count[0] += static_cast<int>(row.slots.size());
	}
	AreaPreview::Lines lines { { u"Loot", Color(222, 222, 222, 255) } };
	auto add = [&](int side, const String& one, const String& more) {
		if (count[side]) lines.emplace_back(fmt::format(u"{} {}", count[side], count[side] == 1 ? one : more), sideColors[side]);
	};
	add(1, u"Enemy", u"Enemies");
	add(2, u"Friend", u"Friends");
	add(3, u"Neutral", u"Neutrals");
	add(0, u"Item on the ground", u"Items on the ground");

	const Point side(feet * 16, 0);
	const Point right = gc.ConvertPointFromMap(centre + side) + Point(12, -40);
	const Point left = gc.ConvertPointFromMap(centre - side) - Point(12, 0);
	AreaPreview::DrawLines(lines, Point(right.x, std::max(4, right.y)), left);
}

}
