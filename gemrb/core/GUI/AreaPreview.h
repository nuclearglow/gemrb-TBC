/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: shows the area of a spell or an item before the cast.
 */

#ifndef AREAPREVIEW_H
#define AREAPREVIEW_H

#include "RGBAColor.h"
#include "exports.h"
#include "ie_types.h"

#include "Projectile.h"
#include "Region.h"

#include <memory>
#include <string>
#include <vector>

namespace GemRB {

class Actor;
class Map;
class Spell;

/** The areas of one spell or item. The projectile gives the shape and the creatures: the hit uses the same functions. */
class GEM_EXPORT AreaPreview {
public:
	enum class Kind { Circle,
			  Cone,
			  Line,
			  Wall,
			  Trap };

	struct Area {
		std::shared_ptr<Projectile> projectile;
		Kind kind = Kind::Circle;
		bool aroundCaster = false; // the centre is the caster, not the target
		bool aura = false; // it stays on the caster
		bool help = false; // it hits only friends, or it does no harm
		int radius = 0; // feet
		int trigger = 0; // feet
		int rounds = 1; // more than 1: a cloud that stays
		Color color;
		// the geometry in map coordinates, for the last place
		std::vector<Point> border; // the full shape
		std::vector<Point> fill; // border, but cut at walls
		Point centre;
	};

	/** Why a weapon has an area */
	struct Cause {
		String name; // the spell, or the weapon if it has no spell
		int chance = 100; // percent, 0: the party does not know it
	};

	struct Mark {
		ieDword id = 0;
		bool friendly = false;
		bool danger = false;
		Color color;
	};

	struct Place {
		Map* map = nullptr;
		Actor* caster = nullptr;
		Point from; // the caster stands here when it casts
		Point at; // the target point
		bool atCreature = false;
		bool later = false; // the caster cannot cast in this round
		bool walks = false; // later: a click walks
		bool walked = false; // later: the caster walked, and the spell needs the full round
		bool blocked = false; // a click does nothing here
	};

	AreaPreview();
	/** False if the spell or the item has no area, or if the areas are not shown. */
	bool StartSpell(const ResRef& spell, Actor* caster);
	bool StartItem(const ResRef& item, int header, Actor* caster);
	/** The areas of an attack with the equipped weapons or ammunition. Fast when nothing changed since the last call. */
	bool StartWeapon(Actor* attacker);
	void Stop();
	bool IsActive() const { return !areas.empty() || unknown; }
	/** The place for this frame. The preview is hidden until the next call. */
	void Update(const Place& place);
	void Hide() { visible = false; }
	/** The look of a circle without a spell */
	struct CircleLook {
		float clear = 1.0F; // the fill: 1 usual, 0 solid, 2 no fill
		float width = 1.0F; // the solid part of the border, pixels of the map
		float light = 0.35F; // the part of white in the border
		float line = 230; // the alpha of the border
		bool turning = false; // the border has long parts that turn slowly, as the border of a cloud
	};
	/** A circle on the ground without a spell. empty: no fill */
	void ShowCircle(const Map* map, const Point& at, int radius, const Color& color, bool empty, const CircleLook& look);
	/** half: half of the width and of the height, pixels of the map */
	void ShowCircle(const Map* map, const Point& at, const Size& half, const Color& color, bool empty, const CircleLook& look);
	/** The value of CircleLook::clear for a fill with this opacity. 0 percent: only the border */
	static float GetClear(int opacity);
	/** The party knows that this creature is there */
	static bool IsKnown(const Map* map, const Actor* actor);
	/** A faint mark around the feet circle of a creature. pos: on the screen of the map, feet: the size of the feet circle */
	static void DrawFaintMark(const Point& pos, int feet, const Color& color);
	/** The thick, a little oval feet circle of a creature: the option "Classic Selection Circles" is off */
	static void DrawThickCircle(const Point& pos, float feet, const Color& color);
	bool IsVisible() const { return visible && IsActive(); }
	/** Below the creatures */
	void Draw(const Point& viewport) const;
	/** The number of enemies and friends, at the mouse */
	void DrawText(const Point& mouse) const;

	using Lines = std::vector<std::pair<String, Color>>;
	/** A text box. It starts at right, or it ends at left if there is no space. clock: the last line has a clock */
	static void DrawLines(const Lines& lines, const Point& right, const Point& left, bool clock = false);

	const std::vector<Area>& GetAreas() const { return areas; }
	const std::vector<Mark>& GetMarks() const { return marks; }
	const std::vector<Cause>& GetCauses() const { return causes; }
	const Place& GetPlace() const { return place; }
	bool StartsAtCaster() const;
	/** The spell takes effect at the end of the round */
	bool TakesRound() const { return slow; }
	bool IsUnknown() const { return unknown; }

	/** Sets the kind, the size and the color. element: the color of the damage, or null */
	static void Classify(Area& area, const Projectile& pro, const Color* element);
	/** Sets the border and the fill for the place of the projectile. fullPath: a bolt also after its first bounce */
	static void BuildShape(Area& area, const Projectile& pro, const Map* map, bool fullPath = false);

private:
	std::vector<Area> areas;
	std::vector<Mark> marks;
	std::vector<Cause> causes; // only for an attack
	std::string weaponKey;
	Place place;
	bool visible = false;
	bool unknown = false; // a random spell
	bool slow = false; // the spell takes effect at the end of the round
	bool fancy = false; // the moving fill, else the soft fill
	bool fullPath = false; // show a bolt also after its first bounce from a wall
	bool alone = false; // a circle without a spell, look is its look
	CircleLook look;
	Size circleHalf; // only for a circle without a spell

	bool Start(const ResRef& name);
	template<typename Effects>
	bool Collect(int projectile, const Effects& effects, unsigned int range, int level, Actor* caster, bool aroundCaster, bool aura, int depth, bool attack = false, const ResRef& spell = ResRef());
	bool CollectSpell(const ResRef& name, Actor* caster, int level, bool aroundCaster, bool aura, int depth);
	void FindMarks();
	void DrawFill(const Area& area, const Point& viewport, const Color& color) const;
	void DrawBorder(const Area& area, const Point& viewport, const Color& color) const;
	void DrawCircle(const Area& area, const Point& viewport, const Color& color) const;
	void DrawCastPlace(const Point& pos) const;
	void DrawMark(const Mark& mark, const Point& viewport) const;
};

/** A faint border around each cloud that stays on the map, if the party knows its spell. */
class GEM_EXPORT CloudBorders {
public:
	struct Cloud {
		ResRef projectile;
		AreaPreview::Area area;
	};

	/** Examines the clouds of the map. Null: no border shows. */
	void Update(const Map* map);
	/** Below the creatures */
	void Draw(const Point& viewport) const;
	const std::vector<Cloud>& GetClouds() const { return clouds; }

private:
	std::vector<Cloud> clouds;
	const Map* lastMap = nullptr;
	tick_t nextUpdate = 0;
};
}

#endif
