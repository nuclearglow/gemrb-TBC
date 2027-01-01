/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: makes a new picture from parts of other pictures.
 */

#ifndef SPRITEPAINTER_H
#define SPRITEPAINTER_H

#include "RGBAColor.h"
#include "exports.h"

#include "Region.h"
#include "Sprite2D.h"

#include <memory>
#include <vector>

namespace GemRB {

class GEM_EXPORT SpritePainter {
public:
	/** The edges of a frame that keep their size */
	struct Edges {
		int left = 0;
		int top = 0;
		int right = 0;
		int bottom = 0;
	};

	explicit SpritePainter(const Size& size);

	/** Gives the sprite a picture with the pixels of the GUI, made from a part of the source. */
	static void Enlarge(const Holder<Sprite2D>& sprite, const Holder<Sprite2D>& source, const Region& part);

	const Size& Dimensions() const { return size; }
	const Color& Get(int x, int y) const { return pixels[y * size.w + x]; }
	/** Draws one pixel over the picture */
	void Put(int x, int y, Color color);
	void Fill(const Region& place, const Color& color);
	/** Draws a sprite with its left top corner at p. With a palette: the sprite uses these colors. */
	void Blit(const Holder<Sprite2D>& sprite, const Point& p, const Holder<Palette>& palette = nullptr);
	/** Draws a part of a sprite in the place, smooth in another size. light: 1 is the same brightness */
	void Scale(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, float light = 1.0F);
	/** Draws a part of a sprite in the place. The edges stay, the middle repeats as in a mirror. */
	void Frame(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, const Edges& edges, float light = 1.0F);
	/** Draws a part of a sprite at p with soft edges */
	void Stamp(const Holder<Sprite2D>& sprite, const Region& part, const Point& p, int soft, float light = 1.0F);
	/** Covers the place with pieces from different points of the part. The edges between the pieces are soft: no seam, no repeated pattern. */
	void Texture(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, const Size& piece, int soft, float light = 1.0F);
	/** Makes the full picture more transparent. strength: 1 is no change, 0 is invisible */
	void Fade(float strength);
	/** The picture as a sprite. origin: its hot spot */
	Holder<Sprite2D> Make(const Point& origin = Point()) const;

private:
	struct Source;
	struct SourceCache;

	SpritePainter(const Size& size, int factor);
	void Mix(int x, int y, Color color);
	SourceCache& Cached(const Holder<Sprite2D>& sprite);
	void DrawScaled(const Source& from, const Region& part, const Region& place, float light);
	void DrawFrame(const Source& from, const Region& part, const Region& place, const Edges& edges, float light);
	void DrawStamp(const Source& from, const Region& part, const Point& p, int soft, float light);
	void DrawTexture(const Source& from, const Region& part, const Region& place, const Size& piece, int soft, float light);

	Size size;
	std::vector<Color> pixels;
	// the same picture with the pixels of the GUI
	int factor = 1;
	std::unique_ptr<SpritePainter> big;
	// the pixels of each sprite: a picture can have many parts of the same sprite
	std::vector<std::shared_ptr<SourceCache>> sources;
};

}

#endif
