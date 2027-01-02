/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "GUI/AreaPreview.h"

#include "damages.h"
#include "ie_stats.h"

#include "GameData.h"
#include "Interface.h"
#include "Inventory.h"
#include "Item.h"
#include "Map.h"
#include "ProjectileServer.h"
#include "Spell.h"
#include "TableMgr.h"

#include "GUI/TextSystem/Font.h"
#include "GameScript/GSUtils.h"
#include "Scriptable/Actor.h"
#include "Strings/Translation.h"
#include "Video/Video.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace GemRB {

constexpr int RAYS = 144;
constexpr int BANDS = 6;
constexpr int SCREEN_FEET = 100; // a larger circle has no fill: it covers the full screen
constexpr float LINE_HALF = 9; // pixels
constexpr float USUAL_TRANSPARENCY = 73.3F; // percent, the average of the fill of a spell area without the moving waves
// The long parts of a border that turns, in rays: the length with the gap, the length of the line, the speed for each second
constexpr int DASH = 12;
constexpr int DASH_LINE = 9;
constexpr int DASH_SPEED = 6;

// The speed of the moving fill. Seconds() is real time: the frame rate and the game speed do not change it.
constexpr float FANCY_SPEED = 0.5F;

// effects.ids
constexpr ieDword OP_DAMAGE = 12;
constexpr ieDword OP_CAST = 146;
constexpr ieDword OP_CAST_POINT = 148;
constexpr ieDword OP_APPLY_EFFECT = 177;
constexpr ieDword OP_CONDITION = 232;
constexpr ieDword OP_TRAP = 252;
constexpr ieDword OP_APPLY_REPEAT = 272;
constexpr ieDword OP_APPLY_CURSE = 283;

static const Color colorHarm(208, 96, 232, 255);
static const Color colorHelp(88, 232, 176, 255);
static const Color colorFriend(255, 48, 40, 255);
static const Color colorEnemy(255, 240, 200, 255);
static const Color colorLater(190, 190, 190, 255);

static bool ElementColor(ieDword damageType, Color& color)
{
	switch (damageType) {
		case DAMAGE_FIRE:
		case DAMAGE_MAGICFIRE:
			color = Color(255, 128, 32, 255);
			return true;
		case DAMAGE_COLD:
		case DAMAGE_MAGICCOLD:
			color = Color(128, 208, 255, 255);
			return true;
		case DAMAGE_ELECTRICITY:
			color = Color(112, 136, 255, 255);
			return true;
		case DAMAGE_ACID:
			color = Color(184, 232, 40, 255);
			return true;
		case DAMAGE_POISON:
			color = Color(72, 184, 72, 255);
			return true;
		default:
			return false;
	}
}

static Color Mix(const Color& a, const Color& b, float part)
{
	auto mix = [part](uint8_t x, uint8_t y) { return static_cast<uint8_t>(x + (y - x) * part); };
	return Color(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a));
}

// a bit grey: the color of the element stays visible
static Color Grayish(const Color& c)
{
	const uint8_t grey = static_cast<uint8_t>(c.r * 0.3F + c.g * 0.59F + c.b * 0.11F);
	return Mix(c, Color(grey, grey, grey, c.a), 0.35F);
}

static Color WithAlpha(Color c, float alpha)
{
	c.a = static_cast<uint8_t>(Clamp<float>(alpha, 0, 255));
	return c;
}

static const Effect& AsEffect(const Effect& fx)
{
	return fx;
}
static const Effect& AsEffect(const std::unique_ptr<Effect>& fx)
{
	return *fx;
}

// calls work for each effect, and for each effect that an EFF file adds
static void ForEachEffect(const Effect& fx, const std::function<void(const Effect&)>& work, int depth = 0)
{
	work(fx);
	if (depth > 3 || fx.Resource.IsEmpty()) return;
	if (fx.Opcode != OP_APPLY_EFFECT && fx.Opcode != OP_APPLY_REPEAT && fx.Opcode != OP_APPLY_CURSE) return;
	const std::unique_ptr<Effect> inner(gamedata->GetEffect(fx.Resource));
	if (!inner) return;
	Effect copy = *inner;
	if (copy.Target == FX_TARGET_UNKNOWN || copy.Target == FX_TARGET_PRESET) copy.Target = fx.Target;
	ForEachEffect(copy, work, depth + 1);
}

// the random value of an effect is 0 to 99
static int EffectChance(const Effect& fx)
{
	return Clamp<int>(std::min<int>(fx.ProbabilityRangeMax, 99) - fx.ProbabilityRangeMin + 1, 1, 100);
}

AreaPreview::AreaPreview() = default;

bool AreaPreview::Start(const ResRef& name)
{
	Stop();
	if (!core->GetDictionary().Get("Show Spell Areas", 1)) return false;

	const AutoTable table = gamedata->LoadTable("areaprev", true);
	if (table) {
		const std::string& show = table->QueryField(TableMgr::key_t(name.c_str()), TableMgr::key_t("SHOW"));
		if (show == "NONE") return false;
		unknown = show == "UNKNOWN";
	}
	return true;
}

static void Correct(const ResRef& name, AreaPreview::Area& area)
{
	const AutoTable table = gamedata->LoadTable("areaprev", true);
	if (!table || table->QueryField(TableMgr::key_t(name.c_str()), TableMgr::key_t("KIND")) != "HELP") return;
	area.help = true;
	area.color = colorHelp;
}

static bool HitsTarget(const Effect& fx)
{
	return fx.Target == FX_TARGET_PRESET || fx.Target == FX_TARGET_ORIGINAL;
}

bool AreaPreview::StartSpell(const ResRef& name, Actor* caster)
{
	if (!Start(name) || unknown) return unknown;
	CollectSpell(name, caster, 0, false, false, 0);
	for (Area& area : areas) Correct(name, area);
	slow = SpellTakesRound(name, caster);
	return IsActive();
}

bool AreaPreview::StartItem(const ResRef& name, int header, Actor* caster)
{
	if (!Start(name) || unknown) return unknown;
	const Item* item = gamedata->GetItem(name, true);
	if (!item) return false;
	const ITMExtHeader* head = item->GetExtHeader(header);
	if (head) {
		bool self = head->Target == TARGET_SELF || head->Target == TARGET_NONE;
		Collect(head->ProjectileAnimation, head->features, head->Range, 10, caster, self, false, 0);
	}
	gamedata->FreeItem(item, name, false);
	for (Area& area : areas) Correct(name, area);
	return IsActive();
}

bool AreaPreview::StartWeapon(Actor* attacker)
{
	const int show = core->GetDictionary().Get("Show Spell Areas", 1);
	const int hands = attacker->IsDualWielding() ? 2 : 1;
	std::string key = fmt::format("{} {}", attacker->GetGlobalID(), show);
	const CREItem* weapons[2] {};
	for (int hand = 0; hand < hands; ++hand) {
		const WeaponInfo& info = attacker->weaponInfo[hand];
		if (!info.extHeader) continue;
		weapons[hand] = attacker->inventory.GetSlotItem(info.slot);
		if (weapons[hand]) AppendFormat(key, " {} {} {}", weapons[hand]->ItemResRef, weapons[hand]->Flags & IE_INV_ITEM_IDENTIFIED, info.wflags & WEAPON_RANGED);
	}
	if (key == weaponKey) return IsActive();

	Stop();
	weaponKey = std::move(key);
	if (!show) return false;
	static const int level = gamedata->GetMiscRule("ITEM_CASTERLEVEL");
	for (int hand = 0; hand < hands; ++hand) {
		if (!weapons[hand]) continue;
		const ResRef name = weapons[hand]->ItemResRef;
		const Item* item = gamedata->GetItem(name, true);
		if (!item) continue;
		// the ability that UseItem takes for an attack
		const ITMExtHeader* head = item->GetWeaponHeader(attacker->weaponInfo[hand].wflags & WEAPON_RANGED);
		const size_t first = causes.size();
		if (head) Collect(head->ProjectileAnimation, head->features, head->Range, level, attacker, false, false, 0, true);
		const bool known = weapons[hand]->Flags & IE_INV_ITEM_IDENTIFIED || !item->LoreToID;
		for (size_t i = first; i < causes.size(); ++i) {
			if (causes[i].name.empty()) causes[i].name = core->GetString(item->GetItemName(known));
			TrimString(causes[i].name);
			if (!known && causes[i].chance < 100) causes[i].chance = 0;
		}
		gamedata->FreeItem(item, name, false);
	}
	return IsActive();
}

void AreaPreview::Stop()
{
	areas.clear();
	marks.clear();
	causes.clear();
	weaponKey.clear();
	visible = false;
	unknown = false;
	slow = false;
}

// true if the spell has an area
bool AreaPreview::CollectSpell(const ResRef& name, Actor* caster, int level, bool aroundCaster, bool aura, int depth)
{
	const Spell* spell = gamedata->GetSpell(name, true);
	if (!spell) return false;
	bool found = false;
	if (!level) level = std::max<int>(1, caster->GetCasterLevel(spell->SpellType));
	const SPLExtHeader* head = spell->GetExtHeader(spell->GetHeaderIndexFromLevel(level));
	if (head) {
		if (depth == 0) aroundCaster = head->Target == TARGET_SELF || head->Target == TARGET_NONE;
		unsigned int range = std::min<unsigned int>(head->Range, caster->GetVisualRange());
		found = Collect(head->ProjectileAnimation, head->features, range, level, caster, aroundCaster, aura, depth, false, name);
	}
	gamedata->FreeSpell(spell, name, false);
	return found;
}

void AreaPreview::Classify(Area& area, const Projectile& pro, const Color* element)
{
	const auto& ext = pro.Extension;
	area.radius = ext ? ext->ExplosionRadius / 16 : 0;
	if (pro.ExtFlags & PEF_WALL) {
		area.kind = Kind::Wall;
	} else if (pro.IsCone()) {
		area.kind = Kind::Cone;
	} else if (pro.ExtFlags & (PEF_CONTINUE | (ext ? PEF_LINE : 0))) {
		area.kind = Kind::Line;
	} else if (ext->AFlags & PAF_TRIGGER) {
		area.kind = Kind::Trap;
		area.trigger = ext->TriggerRadius / 16;
	}
	area.help = ext && (ext->AFlags & PAF_TARGET) == PAF_TARGET && !(ext->APFlags & APF_INVERT_TARGET);
	area.color = element ? *element : (area.help ? colorHelp : colorHarm);
}

// attack: the projectile of a weapon. It always has the damage of the weapon. spell: its description can give the size
template<typename Effects>
bool AreaPreview::Collect(int index, const Effects& effects, unsigned int range, int level, Actor* caster, bool aroundCaster, bool aura, int depth, bool attack, const ResRef& spell)
{
	bool found = false;
	bool hitsTarget = attack;
	Color element;
	bool elemental = false;
	struct SubSpell {
		ResRef name;
		int level;
		bool aroundCaster;
		bool aura;
		int chance;
	};
	std::vector<SubSpell> subSpells;
	for (const auto& entry : effects) {
		ForEachEffect(AsEffect(entry), [&](const Effect& fx) {
			bool onTarget = HitsTarget(fx);
			hitsTarget = hitsTarget || onTarget;
			if (fx.Opcode == OP_DAMAGE && onTarget && !elemental) {
				elemental = ElementColor(fx.Parameter2 >> 16, element);
			}
			bool casts = fx.Opcode == OP_CAST || fx.Opcode == OP_CAST_POINT;
			if ((!casts && fx.Opcode != OP_CONDITION && fx.Opcode != OP_TRAP) || fx.Resource.IsEmpty()) return;
			for (const auto& sub : subSpells) {
				if (sub.name == fx.Resource) return;
			}
			bool self = aroundCaster || ((fx.Opcode == OP_CAST || fx.Opcode == OP_CONDITION) && (fx.Target == FX_TARGET_SELF || fx.Target == FX_TARGET_ORIGINAL));
			int subLevel = casts && !fx.Parameter2 && fx.Parameter1 ? fx.Parameter1 : level;
			// an effect of an EFF file has its own roll
			int chance = EffectChance(AsEffect(entry));
			if (&fx != &AsEffect(entry)) chance = std::max(1, chance * EffectChance(fx) / 100);
			subSpells.push_back({ fx.Resource, subLevel, self, aura || fx.Opcode == OP_CONDITION, chance });
		});
	}

	std::shared_ptr<Projectile> pro(core->GetProjectileServer()->GetProjectileByIndex(index));
	if (!spell.IsEmpty()) pro->SetSize(SpellSize::Get(spell, level));
	const auto& ext = pro->Extension;
	bool line = pro->ExtFlags & (PEF_CONTINUE | (ext ? PEF_LINE : 0));
	if (hitsTarget && (line || (ext && (ext->ExplosionRadius >= 16 || pro->ExtFlags & PEF_WALL)))) {
		Area area;
		area.projectile = pro;
		area.aroundCaster = aroundCaster;
		area.aura = aura;
		pro->SetCaster(caster->GetGlobalID(), level);
		pro->Range = range;
		Classify(area, *pro, elemental ? &element : nullptr);

		// one circle for the allies and the same circle for the enemies is one area
		auto same = std::find_if(areas.begin(), areas.end(), [&area](const Area& other) {
			return other.kind == area.kind && other.radius == area.radius && other.aroundCaster == area.aroundCaster && other.help == area.help;
		});
		if (same == areas.end()) areas.push_back(std::move(area));
		found = true;
		if (attack) causes.emplace_back();
	}

	if (depth > 4) return found;
	for (const auto& sub : subSpells) {
		if (!CollectSpell(sub.name, caster, sub.level, sub.aroundCaster, sub.aura, depth + 1)) continue;
		found = true;
		if (!attack) continue;
		Cause cause;
		cause.chance = sub.chance;
		const Spell* subSpell = gamedata->GetSpell(sub.name, true);
		if (subSpell) {
			cause.name = core->GetString(subSpell->SpellName);
			gamedata->FreeSpell(subSpell, sub.name, false);
		}
		causes.push_back(std::move(cause));
	}
	return found;
}

bool AreaPreview::StartsAtCaster() const
{
	return std::any_of(areas.begin(), areas.end(), [](const Area& area) {
		return area.kind == Kind::Cone || area.kind == Kind::Line;
	});
}

void AreaPreview::Update(const Place& newPlace)
{
	bool moved = !visible || place.map != newPlace.map || place.from != newPlace.from || place.at != newPlace.at || place.atCreature != newPlace.atCreature;
	place = newPlace;
	visible = true;
	fancy = core->GetDictionary().Get("Fancy Spell Area Effect", 0) != 0;
	const bool showFull = core->GetDictionary().Get("Show Lightning Bolt full path", 0) != 0;
	moved = moved || showFull != fullPath;
	fullPath = showFull;
	for (Area& area : areas) {
		// also when nothing moved: a door can open. The shape needs new rays only sometimes.
		const Point& target = area.aroundCaster ? place.from : place.at;
		if (moved) {
			area.projectile->PlaceForPreview(place.map, place.from, target, place.atCreature);
			area.rounds = area.projectile->PreviewRounds();
			BuildShape(area, *area.projectile, place.map, fullPath);
		}
	}
	FindMarks();
}

// the first point on the way to p that a wall hides from the start
static Point StopAtWall(const Map* map, const Point& from, const Point& p)
{
	float dx = p.x - from.x;
	float dy = p.y - from.y;
	int steps = std::max(1, static_cast<int>(std::hypot(dx, dy) / 4));
	Point last = from;
	for (int i = 1; i <= steps; ++i) {
		Point next(from.x + dx * i / steps, from.y + dy * i / steps);
		if (bool(map->GetBlocked(next) & PathMapFlags::SIDEWALL)) return last;
		last = next;
	}
	return p;
}

void AreaPreview::BuildShape(Area& area, const Projectile& pro, const Map* map, bool fullPath)
{
	area.border.clear();
	area.fill.clear();
	area.centre = pro.GetPos();
	const Point centre = area.centre;
	bool walls = !pro.Extension || !(pro.Extension->AFlags & PAF_NO_WALL);
	auto add = [&](const Point& start, const Point& p) {
		area.border.push_back(p);
		area.fill.push_back(walls ? StopAtWall(map, start, p) : p);
	};

	if (area.kind == Kind::Circle || area.kind == Kind::Trap) {
		for (int i = 0; i < RAYS; ++i) {
			float angle = 2 * M_PI * i / RAYS;
			add(centre, Point(centre.x + std::lround(area.radius * 16 * std::cos(angle)), centre.y + std::lround(area.radius * 12 * std::sin(angle))));
		}
	} else if (area.kind == Kind::Cone) {
		const ConeShape& cone = pro.GetCone();
		// the edges come from the feet of the caster, the far border is a part of the ellipse around the start of the cone
		area.centre = cone.apex;
		float ox = (cone.apex.x - centre.x) / 16.0F;
		float oy = (cone.apex.y - centre.y) / 12.0F;
		int rays = std::max(24, static_cast<int>(cone.halfWidth * 2 * RAYS / (2 * M_PI)));
		for (int i = 0; i <= rays; ++i) {
			float angle = cone.axis + cone.halfWidth * (2.0F * i / rays - 1);
			float dx = std::cos(angle) / 16;
			float dy = std::sin(angle) / 12;
			float a = dx * dx + dy * dy;
			float b = ox * dx + oy * dy;
			float c = ox * ox + oy * oy - area.radius * area.radius;
			float root = b * b - a * c;
			float length = root > 0 ? (std::sqrt(root) - b) / a : 0;
			add(cone.apex, Point(cone.apex.x + std::lround(length * std::cos(angle)), cone.apex.y + std::lround(length * std::sin(angle))));
		}
	} else if (area.kind == Kind::Wall) {
		area.border = pro.Extension->wall.vertices;
		area.fill = area.border;
	} else {
		// the same way as the projectile: a bolt bounces from walls, the other lines go through them
		area.border = pro.GetPathCorners(!fullPath);
		area.fill = area.border;
	}
}

float AreaPreview::GetClear(int opacity)
{
	const int percent = 100 - opacity;
	if (percent <= USUAL_TRANSPARENCY) return percent / USUAL_TRANSPARENCY;
	return 1 + (percent - USUAL_TRANSPARENCY) / (100 - USUAL_TRANSPARENCY);
}

void AreaPreview::ShowCircle(const Map* map, const Point& at, int radius, const Color& color, bool empty, const CircleLook& newLook)
{
	ShowCircle(map, at, Size(radius * 16, radius * 12), color, empty, newLook);
}

void AreaPreview::ShowCircle(const Map* map, const Point& at, const Size& half, const Color& color, bool empty, const CircleLook& newLook)
{
	alone = true;
	look = newLook;
	place = Place();
	place.at = at;
	place.blocked = empty;
	visible = true;
	fancy = core->GetDictionary().Get("Fancy Spell Area Effect", 0) != 0;
	areas.resize(1);
	Area& area = areas[0];
	area.radius = half.w / 16;
	area.color = color;
	area.centre = at;
	circleHalf = half;
	area.border.clear();
	area.fill.clear();
	const bool walls = !bool(map->GetBlocked(at) & PathMapFlags::SIDEWALL);
	for (int i = 0; i < RAYS; ++i) {
		const float angle = 2 * M_PI * i / RAYS;
		const Point p(at.x + std::lround(half.w * std::cos(angle)), at.y + std::lround(half.h * std::sin(angle)));
		area.border.push_back(p);
		area.fill.push_back(walls ? StopAtWall(map, at, p) : p);
	}
}

bool AreaPreview::IsKnown(const Map* map, const Actor* actor)
{
	if (actor->InParty) return true;
	if (actor->GetStat(IE_NOCIRCLE) || actor->GetStat(IE_AVATARREMOVAL)) return false;
	return map->IsVisible(actor->Pos) && !actor->IsInvisibleTo(nullptr);
}

void AreaPreview::FindMarks()
{
	marks.clear();
	if (place.blocked) return;
	// the caster walks first: it is not at its place of now
	const Point casterPos = place.caster->Pos;
	place.caster->Pos = place.from;
	for (const Area& area : areas) {
		for (const Actor* actor : area.projectile->PreviewTargets(!fullPath)) {
			if (!IsKnown(place.map, actor)) continue;
			ieDword id = actor->GetGlobalID();
			auto old = std::find_if(marks.begin(), marks.end(), [id](const Mark& mark) { return mark.id == id; });
			if (old != marks.end()) continue;
			Mark mark;
			mark.id = id;
			// neutral people get the warning of a friend
			mark.friendly = actor->GetStat(IE_EA) < EA_EVILCUTOFF;
			mark.danger = mark.friendly && !area.help;
			mark.color = mark.danger ? colorFriend : (mark.friendly ? colorHelp : colorEnemy);
			marks.push_back(mark);
		}
	}
	place.caster->Pos = casterPos;
}

struct Triangles {
	std::vector<float> points;
	std::vector<Color> colors;

	void Add(float x, float y, const Color& c)
	{
		points.push_back(x);
		points.push_back(y);
		colors.push_back(c);
	}
	void Quad(const float (&x)[4], const float (&y)[4], const Color (&c)[4])
	{
		for (int i : { 0, 1, 2, 0, 2, 3 }) Add(x[i], y[i], c[i]);
	}
	void Draw() const
	{
		if (!points.empty()) VideoDriver->DrawRawGeometry(points, colors, BlitFlags::BLENDED);
	}
	/** A line with soft edges. width: the solid part, soft: the edge on each side. */
	void Line(float x0, float y0, float x1, float y1, float width, float soft, const Color& c)
	{
		float dx = x1 - x0;
		float dy = y1 - y0;
		float length = std::hypot(dx, dy);
		if (length < 0.01F) return;
		float nx = -dy / length;
		float ny = dx / length;
		Color none = WithAlpha(c, 0);
		float half = width / 2;
		const float at[4] = { -half - soft, -half, half, half + soft };
		const Color color[4] = { none, c, c, none };
		for (int i = 0; i < 3; ++i) {
			Quad({ x0 + nx * at[i], x1 + nx * at[i], x1 + nx * at[i + 1], x0 + nx * at[i + 1] },
			     { y0 + ny * at[i], y1 + ny * at[i], y1 + ny * at[i + 1], y0 + ny * at[i + 1] },
			     { color[i], color[i], color[i + 1], color[i + 1] });
		}
	}
};

static Point Between(const Point& a, const Point& b, float part)
{
	return Point(a.x + std::lround((b.x - a.x) * part), a.y + std::lround((b.y - a.y) * part));
}

static float Seconds()
{
	return (GetMilliseconds() % 1000000) / 1000.0F;
}

void AreaPreview::DrawFill(const Area& area, const Point& viewport, const Color& color) const
{
	Triangles mesh;
	const float strength = place.blocked ? 0.6F : (place.later ? 0.75F : 1.0F);
	const float time = Seconds();
	const float slowTime = time * FANCY_SPEED;
	// the moving look of a strip. p: the corners, the long side is from p[0] to p[1]. before: the length before the strip
	auto liveStrip = [&](const Point(&p)[4], float before = 0) {
		const float length = std::hypot(float(p[1].x - p[0].x), float(p[1].y - p[0].y));
		const int parts = std::max(1, static_cast<int>(length / 8));
		constexpr int ROWS = 6;
		auto x = [&p](float u, float v) { return (p[0].x + (p[1].x - p[0].x) * u) * (1 - v) + (p[3].x + (p[2].x - p[3].x) * u) * v; };
		auto y = [&p](float u, float v) { return (p[0].y + (p[1].y - p[0].y) * u) * (1 - v) + (p[3].y + (p[2].y - p[3].y) * u) * v; };
		auto shade = [&](float u, float v) {
			float wave = std::sin((before + u * length) / 14 - slowTime * 5 + std::sin(v * 5 + slowTime * 2) * 0.9F);
			return WithAlpha(color, std::max(12.0F, 95 + 75 * wave) * strength);
		};
		for (int i = 0; i < parts; ++i) {
			for (int k = 0; k < ROWS; ++k) {
				float u0 = float(i) / parts;
				float u1 = float(i + 1) / parts;
				float v0 = float(k) / ROWS;
				float v1 = float(k + 1) / ROWS;
				mesh.Quad({ x(u0, v0), x(u1, v0), x(u1, v1), x(u0, v1) },
					  { y(u0, v0), y(u1, v0), y(u1, v1), y(u0, v1) },
					  { shade(u0, v0), shade(u1, v0), shade(u1, v1), shade(u0, v1) });
			}
		}
	};
	const bool closed = area.kind != Kind::Cone;
	const size_t count = area.fill.size();
	const Point c = area.centre - viewport;

	if (area.kind == Kind::Line) {
		float before = 0;
		for (size_t i = 0; i + 1 < count; ++i) {
			Point a = area.fill[i] - viewport;
			Point b = area.fill[i + 1] - viewport;
			if (fancy) {
				float length = std::max(1.0F, std::hypot(float(b.x - a.x), float(b.y - a.y)));
				Point side(std::lround(-(b.y - a.y) / length * LINE_HALF), std::lround((b.x - a.x) / length * LINE_HALF));
				liveStrip({ a + side, b + side, b - side, a - side }, before);
				before += length;
			} else {
				mesh.Line(a.x, a.y, b.x, b.y, LINE_HALF, LINE_HALF / 2, WithAlpha(color, 120 * strength));
			}
		}
		mesh.Draw();
		return;
	}
	if (area.kind == Kind::Wall) {
		if (count != 4) return;
		Color flat = WithAlpha(color, 80 * strength);
		const Point p[4] = { area.fill[0] - viewport, area.fill[1] - viewport, area.fill[2] - viewport, area.fill[3] - viewport };
		if (fancy) {
			liveStrip(p);
			mesh.Draw();
			return;
		}
		mesh.Quad({ float(p[0].x), float(p[1].x), float(p[2].x), float(p[3].x) },
			  { float(p[0].y), float(p[1].y), float(p[2].y), float(p[3].y) }, { flat, flat, flat, flat });
		mesh.Draw();
		return;
	}

	// alpha of the point at this part of the radius
	auto alphaAt = [&](size_t ray, float part) {
		float alpha = 26 + 84 * part * part;
		if (fancy) {
			// slow waves from the centre to the border
			float turn = 2 * M_PI * ray / RAYS;
			float wave = std::sin(part * 13 - slowTime * 3 + std::sin(turn * 3 + slowTime) * 0.9F) * std::sin(turn * 5 - slowTime * 0.7F + part * 4);
			alpha += 30 + 85 * wave * std::min(1.0F, part * 2);
		} else {
			alpha += 7 * std::sin(time * 2.2F) * part;
		}
		alpha = std::max(alpha, 12.0F) * strength;
		return look.clear > 1 ? alpha * (2 - look.clear) : 255 - (255 - alpha) * look.clear;
	};

	for (size_t i = 0; i < count; ++i) {
		size_t next = i + 1;
		if (next == count) {
			if (!closed) break;
			next = 0;
		}
		const size_t ray[2] = { i, next };
		float dx[2];
		float dy[2];
		float cut[2];
		for (int k = 0; k < 2; ++k) {
			const Point full = area.border[ray[k]] - area.centre;
			const Point seen = area.fill[ray[k]] - area.centre;
			dx[k] = full.x;
			dy[k] = full.y;
			float length = std::hypot(dx[k], dy[k]);
			cut[k] = length > 0 ? std::min(1.0F, std::hypot(float(seen.x), float(seen.y)) / length) : 0;
		}
		for (int band = 0; band < BANDS; ++band) {
			float inner = float(band) / BANDS;
			float outer = float(band + 1) / BANDS;
			float in0 = std::min(inner, cut[0]);
			float in1 = std::min(inner, cut[1]);
			float out0 = std::min(outer, cut[0]);
			float out1 = std::min(outer, cut[1]);
			if (in0 == out0 && in1 == out1) break;
			mesh.Quad({ c.x + dx[0] * in0, c.x + dx[0] * out0, c.x + dx[1] * out1, c.x + dx[1] * in1 },
				  { c.y + dy[0] * in0, c.y + dy[0] * out0, c.y + dy[1] * out1, c.y + dy[1] * in1 },
				  { WithAlpha(color, alphaAt(ray[0], in0)), WithAlpha(color, alphaAt(ray[0], out0)),
				    WithAlpha(color, alphaAt(ray[1], out1)), WithAlpha(color, alphaAt(ray[1], in1)) });
		}
	}
	mesh.Draw();
}

void AreaPreview::DrawBorder(const Area& area, const Point& viewport, const Color& color) const
{
	Triangles mesh;
	const size_t count = area.border.size();
	const Color bright = Mix(color, ColorWhite, place.later || place.blocked ? 0.1F : 0.35F);
	const Color thin = WithAlpha(color, 120);
	const float time = Seconds();
	auto line = [&](const Point& a, const Point& b, float width, const Color& c) {
		mesh.Line(a.x - viewport.x, a.y - viewport.y, b.x - viewport.x, b.y - viewport.y, width, 1.5F, c);
	};

	if (area.kind == Kind::Line) {
		for (size_t i = 0; i + 1 < count; ++i) {
			const Point& a = area.border[i];
			const Point& b = area.border[i + 1];
			float dx = b.x - a.x;
			float dy = b.y - a.y;
			float length = std::max(1.0F, std::hypot(dx, dy));
			Point side(std::lround(-dy / length * LINE_HALF), std::lround(dx / length * LINE_HALF));
			line(a + side, b + side, 1, WithAlpha(bright, 220));
			line(a - side, b - side, 1, WithAlpha(bright, 220));
			if (i + 2 == count) line(b + side, b - side, 1, WithAlpha(bright, 220));
		}
		mesh.Draw();
		return;
	}

	const bool closed = area.kind != Kind::Cone;
	const bool cloud = area.rounds > 1 && area.kind == Kind::Circle;
	for (size_t i = 0; i < count; ++i) {
		size_t next = i + 1;
		if (next == count) {
			if (!closed) break;
			next = 0;
		}
		bool open = area.border[i] == area.fill[i] && area.border[next] == area.fill[next];
		if (cloud) {
			// a cloud stays: the border has long parts that turn slowly, and a second line in it
			bool gap = (i + static_cast<size_t>(time * DASH_SPEED)) % DASH >= DASH_LINE;
			if (!gap) line(area.border[i], area.border[next], open ? 2.5F : 1, open ? WithAlpha(bright, 230) : thin);
			Point a = Between(area.centre, area.border[i], 0.94F);
			Point b = Between(area.centre, area.border[next], 0.94F);
			if (open) line(a, b, 1, thin);
			continue;
		}
		line(area.border[i], area.border[next], open ? 2 : 1, open ? WithAlpha(bright, 230) : thin);
	}
	if (area.kind == Kind::Cone && count) {
		// the edges start at the circle of the caster
		for (size_t i : { size_t(0), count - 1 }) {
			const Point& end = area.border[i];
			const Point& seen = area.fill[i];
			Point start = Between(area.centre, end, 1 / 12.0F);
			line(start, seen, 1.5F, WithAlpha(bright, 200));
			if (seen != end) line(seen, end, 1, thin);
		}
	}
	if (area.kind == Kind::Trap || area.aura) {
		// the trigger of a trap, or the second circle of an area that moves with the caster
		float feet = area.kind == Kind::Trap ? area.trigger : area.radius * 0.85F;
		for (int i = 0; i < RAYS; ++i) {
			if (area.kind == Kind::Trap && i % 6 >= 3) continue;
			float a = 2 * M_PI * i / RAYS;
			float b = 2 * M_PI * (i + 1) / RAYS;
			line(Point(area.centre.x + std::lround(feet * 16 * std::cos(a)), area.centre.y + std::lround(feet * 12 * std::sin(a))),
			     Point(area.centre.x + std::lround(feet * 16 * std::cos(b)), area.centre.y + std::lround(feet * 12 * std::sin(b))), 1.5F, WithAlpha(bright, 220));
		}
	}
	mesh.Draw();
}

// a thin border, without a spell
void AreaPreview::DrawCircle(const Area& area, const Point& viewport, const Color& color) const
{
	Triangles mesh;
	const Color bright = Mix(color, ColorWhite, place.blocked ? 0.1F : look.light);
	const Point c = area.centre - viewport;
	const float turned = Seconds() * DASH_SPEED;
	for (int i = 0; i < RAYS; ++i) {
		// the part of this step that has a line
		float from = 0;
		float to = 1;
		if (look.turning) {
			const float at = std::fmod(i + turned, float(DASH));
			if (at >= DASH_LINE)
				from = DASH - at;
			else
				to = std::min(1.0F, DASH_LINE - at);
			if (from >= to) continue;
		}
		const float a = 2 * M_PI * (i + from) / RAYS;
		const float b = 2 * M_PI * (i + to) / RAYS;
		const int next = (i + 1) % RAYS;
		const bool open = area.border[i] == area.fill[i] && area.border[next] == area.fill[next];
		mesh.Line(c.x + circleHalf.w * std::cos(a), c.y + circleHalf.h * std::sin(a),
			  c.x + circleHalf.w * std::cos(b), c.y + circleHalf.h * std::sin(b),
			  look.width, look.width * 0.75F, WithAlpha(open ? bright : color, open ? look.line : look.line * 120 / 230));
	}
	mesh.Draw();
}

// The ring and the fill around the feet circle. edge: the alpha of the fill at the ring, line: the alpha of the ring
static void DrawFootMark(const Point& pos, int feet, const Color& color, float edge, float line, float width)
{
	const float rx = feet * 4 + 5;
	const float ry = feet * 3 + 4;
	Triangles mesh;
	constexpr int PARTS = 32;
	for (int i = 0; i < PARTS; ++i) {
		float a = 2 * M_PI * i / PARTS;
		float b = 2 * M_PI * (i + 1) / PARTS;
		float ax = pos.x + rx * std::cos(a);
		float ay = pos.y + ry * std::sin(a);
		float bx = pos.x + rx * std::cos(b);
		float by = pos.y + ry * std::sin(b);
		mesh.Add(pos.x, pos.y, WithAlpha(color, 20));
		mesh.Add(ax, ay, WithAlpha(color, edge));
		mesh.Add(bx, by, WithAlpha(color, edge));
		mesh.Line(ax, ay, bx, by, width, 1.5F, WithAlpha(color, line));
	}
	mesh.Draw();
}

void AreaPreview::DrawFaintMark(const Point& pos, int feet, const Color& color)
{
	DrawFootMark(pos, feet, color, 90, 130, 1.5F);
}

void AreaPreview::DrawThickCircle(const Point& pos, float feet, const Color& color)
{
	constexpr int PARTS = 48;
	constexpr float WIDTH = 2;
	constexpr float SOFT = 0.75F;
	// a thin circle has 4 and 3
	const float rx = feet * 4.25F;
	const float ry = feet * 2.75F;
	Triangles mesh;
	for (int i = 0; i < PARTS; ++i) {
		const float a = 2 * M_PI * i / PARTS;
		const float b = 2 * M_PI * (i + 1) / PARTS;
		mesh.Line(pos.x + rx * std::cos(a), pos.y + ry * std::sin(a), pos.x + rx * std::cos(b), pos.y + ry * std::sin(b), WIDTH, SOFT, color);
	}
	mesh.Draw();
}

void AreaPreview::DrawMark(const Mark& mark, const Point& viewport) const
{
	const Actor* actor = place.map->GetActorByGlobalID(mark.id);
	if (!actor) return;
	// the caster stands at the end of its walk
	const Point pos = (actor == place.caster ? place.from : actor->Pos) - viewport;
	Color color = mark.color;
	float power = 1;
	if (mark.danger) power = 0.55F + 0.45F * std::sin(Seconds() * 8);
	if (place.later) color = Grayish(color);
	DrawFootMark(pos, actor->CircleSize2Radius(), color, 30 + 110 * power, mark.danger ? 90 + 165 * power : 235, mark.danger ? 2.5F : 1.5F);
}

// the caster stands here when the spell starts
void AreaPreview::DrawCastPlace(const Point& pos) const
{
	const float feet = place.caster->CircleSize2Radius();
	Color color = place.later ? colorLater : Color(40, 224, 40, 255);
	Triangles mesh;
	constexpr int PARTS = 24;
	for (int i = 0; i < PARTS; ++i) {
		float a = 2 * M_PI * i / PARTS;
		float b = 2 * M_PI * (i + 1) / PARTS;
		float ax = pos.x + feet * 4 * std::cos(a);
		float ay = pos.y + feet * 3 * std::sin(a);
		float bx = pos.x + feet * 4 * std::cos(b);
		float by = pos.y + feet * 3 * std::sin(b);
		mesh.Add(pos.x, pos.y, WithAlpha(color, 90));
		mesh.Add(ax, ay, WithAlpha(color, 90));
		mesh.Add(bx, by, WithAlpha(color, 90));
		mesh.Line(ax, ay, bx, by, 2, 1.5F, WithAlpha(color, 255));
	}
	mesh.Draw();
}

void AreaPreview::Draw(const Point& viewport) const
{
	if (!IsVisible()) return;
	for (const Area& area : areas) {
		// very large: only the marks
		if (area.radius >= SCREEN_FEET) continue;
		Color color = area.color;
		if (place.later || place.blocked) color = Grayish(color);
		// a cone or a line without a creature under the pointer shows its direction
		if (!place.blocked || area.kind == Kind::Cone || area.kind == Kind::Line) DrawFill(area, viewport, color);
		if (alone) {
			DrawCircle(area, viewport, color);
		} else {
			DrawBorder(area, viewport, color);
		}
	}
	for (const Mark& mark : marks) {
		DrawMark(mark, viewport);
	}
	if (place.caster && place.from != place.caster->Pos) DrawCastPlace(place.from - viewport);
}

void AreaPreview::DrawText(const Point& mouse) const
{
	if (!IsVisible()) return;
	Lines lines;
	for (const Cause& cause : causes) {
		String line = cause.name;
		if (cause.chance > 0 && cause.chance < 100) line += fmt::format(u" ({} %)", cause.chance);
		lines.emplace_back(std::move(line), Color(232, 212, 152, 255));
	}
	if (unknown) {
		lines.emplace_back(u"?", colorEnemy);
	} else if (!place.blocked) {
		int enemies = 0;
		int friends = 0;
		bool danger = false;
		for (const Mark& mark : marks) {
			(mark.friendly ? friends : enemies)++;
			danger = danger || mark.danger;
		}
		if (enemies) lines.emplace_back(Translate(1160, enemies), colorEnemy);
		if (friends) lines.emplace_back(Translate(1161, friends), danger ? Color(255, 110, 96, 255) : colorHelp);
		int rounds = 1;
		for (const Area& area : areas) {
			if (area.kind == Kind::Circle) rounds = std::max(rounds, area.rounds);
		}
		if (rounds > 1) lines.emplace_back(Translate(1162, rounds), Color(200, 200, 200, 255));
	}
	if (place.later) {
		const String reason = place.walked ? Translate(1163) : (place.walks ? Translate(1164) : Translate(1165));
		lines.emplace_back(reason, Color(190, 190, 190, 255));
	} else if (slow && core->IsTurnBased() && !place.blocked) {
		lines.emplace_back(Translate(1166), Color(190, 190, 190, 255));
	}
	if (lines.empty()) return;
	const bool clock = place.later || (slow && core->IsTurnBased() && !place.blocked);
	DrawLines(lines, mouse + Point(30, 22), mouse - Point(12, 12), clock);
}

void AreaPreview::DrawLines(const Lines& lines, const Point& right, const Point& left, bool clock)
{
	const auto font = core->GetTextFont();
	const int height = font->LineHeight;
	Size size(0, height * static_cast<int>(lines.size()));
	for (const auto& line : lines) {
		size.w = std::max(size.w, font->StringSize(line.first).w);
	}
	const int icon = clock ? height : 0;
	Region box(right, Size(size.w + icon + 12, size.h + 6));
	const Size screen = VideoDriver->GetScreenSize();
	if (box.x + box.w > screen.w) box.x = std::max(0, left.x - box.w);
	if (box.y + box.h > screen.h) box.y = left.y - box.h;
	VideoDriver->DrawRect(box, Color(12, 10, 8, 170), true, BlitFlags::BLENDED);
	VideoDriver->DrawRect(box, Color(140, 120, 80, 200), false, BlitFlags::BLENDED);

	Region row(box.x + 6, box.y + 3, size.w + 4, height);
	for (size_t i = 0; i < lines.size(); ++i) {
		bool timeRow = clock && i + 1 == lines.size();
		if (timeRow) {
			// a small clock
			int r = height / 3;
			Point centre(row.x + r, row.y + height / 2);
			VideoDriver->DrawCircle(centre, r, lines[i].second);
			VideoDriver->DrawLine(centre, centre - Point(0, r - 2), lines[i].second);
			VideoDriver->DrawLine(centre, centre + Point(r - 3, 0), lines[i].second);
		}
		Region text = row;
		if (timeRow) text.x += icon;
		font->Print(text, lines[i].first, IE_FONT_ALIGN_LEFT | IE_FONT_ALIGN_MIDDLE | IE_FONT_SINGLE_LINE, { lines[i].second, ColorBlack });
		row.y += height;
	}
}

void CloudBorders::Update(const Map* map)
{
	constexpr tick_t UPDATE_TIME = 100; // a door can open or close
	const tick_t now = GetMilliseconds();
	if (map && map == lastMap && now < nextUpdate) return;
	lastMap = map;
	nextUpdate = now + UPDATE_TIME;
	clouds.clear();
	if (!map || !core->GetDictionary().Get("Show Spell Areas", 1)) return;

	const AutoTable table = gamedata->LoadTable("areaprev", true);
	proIterator iter;
	map->GetProjectileCount(iter);
	while (const Projectile* pro = map->GetNextProjectile(iter)) {
		++iter;
		if (!pro->IsKnownCloud()) continue;

		bool hitsTarget = false;
		bool elemental = false;
		Color element;
		ResRef source;
		const EffectQueue& effects = pro->GetEffects();
		auto next = effects.GetFirstEffect();
		while (const Effect* effect = effects.GetNextEffect(next)) {
			if (source.IsEmpty()) source = effect->SourceRef;
			ForEachEffect(*effect, [&](const Effect& fx) {
				if (!HitsTarget(fx)) return;
				hitsTarget = true;
				if (fx.Opcode == OP_DAMAGE && !elemental) elemental = ElementColor(fx.Parameter2 >> 16, element);
			});
		}
		if (!hitsTarget) continue;
		if (table && table->QueryField(TableMgr::key_t(source.c_str()), TableMgr::key_t("SHOW")) == "NONE") continue;

		Cloud cloud;
		cloud.projectile = pro->GetName();
		AreaPreview::Area& area = cloud.area;
		AreaPreview::Classify(area, *pro, elemental ? &element : nullptr);
		// the trap is already triggered
		if (area.kind == AreaPreview::Kind::Trap) area.kind = AreaPreview::Kind::Circle;
		if (area.radius < 1 || area.radius >= SCREEN_FEET) continue;
		Correct(source, area);
		area.centre = pro->GetPos();
		// one circle for the allies and the same circle for the enemies is one cloud
		bool same = std::any_of(clouds.begin(), clouds.end(), [&area](const Cloud& other) {
			return other.area.kind == area.kind && other.area.radius == area.radius && other.area.centre == area.centre && other.area.color == area.color;
		});
		if (same) continue;
		AreaPreview::BuildShape(area, *pro, map);
		clouds.push_back(std::move(cloud));
	}
}

void CloudBorders::Draw(const Point& viewport) const
{
	// this is information: more transparent than the border of the target area (230 and 120)
	constexpr float OPEN = 95;
	constexpr float BEHIND_WALL = 45;
	Triangles mesh;
	for (const Cloud& cloud : clouds) {
		const auto& border = cloud.area.border;
		const auto& fill = cloud.area.fill;
		for (size_t i = 0; i < border.size(); ++i) {
			const size_t next = (i + 1) % border.size();
			const bool open = border[i] == fill[i] && border[next] == fill[next];
			const Point a = border[i] - viewport;
			const Point b = border[next] - viewport;
			mesh.Line(a.x, a.y, b.x, b.y, 1, 1, WithAlpha(cloud.area.color, open ? OPEN : BEHIND_WALL));
		}
	}
	mesh.Draw();
}
}
