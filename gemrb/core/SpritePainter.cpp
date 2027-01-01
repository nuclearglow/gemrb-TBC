/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "SpritePainter.h"

#include "Interface.h"

#include "Video/Video.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace GemRB {

// The pixels of a sprite, or of its picture with more pixels
struct SpritePainter::Source {
	Size size;
	int factor = 1; // pixels for each pixel of the sprite
	std::vector<Color> pixels;

	explicit Source(const Sprite2D& sprite, int factor = 1)
		: size(sprite.Frame.size), factor(factor), pixels(size_t(size.w) * size.h)
	{
		if (pixels.empty()) return;
		auto it = sprite.GetIterator();
		for (Color& c : pixels) {
			c = it.ReadRGBA();
			++it;
		}
	}

	Region Whole() const { return Region(Point(), size); }

	// The picture with the most pixels
	static Source Best(const Sprite2D& sprite)
	{
		const Sprite2D* enlarged = sprite.Enlarged();
		return enlarged ? Source(*enlarged, enlarged->Frame.w / std::max(1, sprite.Frame.w)) : Source(sprite);
	}

	// The picture with this number of pixels
	static Source Exact(const Sprite2D& sprite, int factor)
	{
		Source best = Best(sprite);
		if (best.factor == factor || best.pixels.empty()) return best;
		SpritePainter painter(Size(sprite.Frame.w * factor, sprite.Frame.h * factor), 1);
		painter.DrawScaled(best, best.Whole(), Region(Point(), painter.size), 1.0F);
		best.size = painter.size;
		best.factor = factor;
		best.pixels = std::move(painter.pixels);
		return best;
	}
};

struct SpritePainter::SourceCache {
	Holder<Sprite2D> sprite;
	std::unique_ptr<Source> normal;
	std::unique_ptr<Source> best;
	std::unique_ptr<Source> exact;

	const Source& Normal()
	{
		if (!normal) normal = std::make_unique<Source>(*sprite);
		return *normal;
	}

	const Source& Best()
	{
		if (!best) best = std::make_unique<Source>(Source::Best(*sprite));
		return *best;
	}

	const Source& Exact(int factor)
	{
		if (!exact) exact = std::make_unique<Source>(Source::Exact(*sprite, factor));
		return *exact;
	}
};

SpritePainter::SourceCache& SpritePainter::Cached(const Holder<Sprite2D>& sprite)
{
	for (const auto& source : sources) {
		if (source->sprite == sprite) return *source;
	}
	sources.push_back(std::make_shared<SourceCache>());
	sources.back()->sprite = sprite;
	return *sources.back();
}

static Region operator*(const Region& r, int factor)
{
	return Region(r.x * factor, r.y * factor, r.w * factor, r.h * factor);
}

SpritePainter::SpritePainter(const Size& s, int factor)
	: size(std::max(s.w, 1), std::max(s.h, 1)), pixels(size_t(size.w) * size.h, Color(0, 0, 0, 0)), factor(factor)
{
	if (factor > 1) big.reset(new SpritePainter(Size(size.w * factor, size.h * factor), 1));
}

SpritePainter::SpritePainter(const Size& s)
	: SpritePainter(s, VideoDriver ? VideoDriver->GuiDensity() : 1)
{}

void SpritePainter::Enlarge(const Holder<Sprite2D>& sprite, const Holder<Sprite2D>& source, const Region& part)
{
	const int factor = VideoDriver->GuiDensity();
	if (factor < 2) return;
	SpritePainter painter(Size(sprite->Frame.w * factor, sprite->Frame.h * factor), 1);
	const Source from = Source::Best(*source);
	painter.DrawScaled(from, part * from.factor, Region(Point(), painter.size), 1.0F);
	sprite->SetEnlarged(painter.Make());
}

static Color Light(Color c, float light)
{
	if (light == 1.0F) return c;
	c.r = static_cast<uint8_t>(std::min(255.0F, c.r * light));
	c.g = static_cast<uint8_t>(std::min(255.0F, c.g * light));
	c.b = static_cast<uint8_t>(std::min(255.0F, c.b * light));
	return c;
}

void SpritePainter::Put(int x, int y, Color c)
{
	Mix(x, y, c);
	if (big) big->Fill(Region(x, y, 1, 1) * factor, c);
}

void SpritePainter::Mix(int x, int y, Color c)
{
	if (x < 0 || y < 0 || x >= size.w || y >= size.h || !c.a) return;
	Color& old = pixels[size_t(y) * size.w + x];
	if (c.a == 255 || !old.a) {
		old = c;
		return;
	}
	const float top = c.a / 255.0F;
	const float below = old.a / 255.0F * (1 - top);
	const float all = top + below;
	auto mix = [&](uint8_t a, uint8_t b) { return static_cast<uint8_t>((a * top + b * below) / all + 0.5F); };
	old = Color(mix(c.r, old.r), mix(c.g, old.g), mix(c.b, old.b), static_cast<uint8_t>(all * 255 + 0.5F));
}

void SpritePainter::Fill(const Region& place, const Color& color)
{
	for (int y = place.y; y < place.y + place.h; ++y) {
		for (int x = place.x; x < place.x + place.w; ++x) Mix(x, y, color);
	}
	if (big) big->Fill(place * factor, color);
}

void SpritePainter::Blit(const Holder<Sprite2D>& sprite, const Point& p, const Holder<Palette>& palette)
{
	Holder<Sprite2D> source = sprite;
	if (palette && sprite->GetPalette()) {
		source = sprite->copy();
		source->SetPalette(palette);
	}
	const Source from(*source);
	const int w = from.size.w;
	for (int y = 0; y < from.size.h; ++y) {
		for (int x = 0; x < w; ++x) Mix(p.x + x, p.y + y, from.pixels[size_t(y) * w + x]);
	}
	if (big) {
		const Source best = Source::Best(*source);
		big->DrawScaled(best, best.Whole(), Region(p, from.size) * factor, 1.0F);
	}
}

void SpritePainter::Scale(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, float light)
{
	SourceCache& source = Cached(sprite);
	DrawScaled(source.Normal(), part, place, light);
	if (big) {
		const Source& best = source.Best();
		big->DrawScaled(best, part * best.factor, place * factor, light);
	}
}

void SpritePainter::DrawScaled(const Source& from, const Region& part, const Region& place, float light)
{
	if (part.w < 1 || part.h < 1 || place.w < 1 || place.h < 1) return;
	const float stepX = float(part.w) / place.w;
	const float stepY = float(part.h) / place.h;
	constexpr int SAMPLES = 4;
	for (int y = 0; y < place.h; ++y) {
		for (int x = 0; x < place.w; ++x) {
			float sum[4] = {};
			for (int k = 0; k < SAMPLES * SAMPLES; ++k) {
				const int sx = part.x + static_cast<int>((x + (k % SAMPLES + 0.5F) / SAMPLES) * stepX);
				const int sy = part.y + static_cast<int>((y + (k / SAMPLES + 0.5F) / SAMPLES) * stepY);
				if (sx < 0 || sy < 0 || sx >= from.size.w || sy >= from.size.h) continue;
				const Color& c = from.pixels[size_t(sy) * from.size.w + sx];
				sum[0] += c.r * c.a;
				sum[1] += c.g * c.a;
				sum[2] += c.b * c.a;
				sum[3] += c.a;
			}
			if (sum[3] < 1) continue;
			auto channel = [&sum](int i) { return static_cast<uint8_t>(sum[i] / sum[3] + 0.5F); };
			const Color c(channel(0), channel(1), channel(2), static_cast<uint8_t>(sum[3] / (SAMPLES * SAMPLES) + 0.5F));
			Mix(place.x + x, place.y + y, Light(c, light));
		}
	}
}

// The places in the source for each pixel of the target: the first and the last edge stay, the middle repeats as in a mirror
static std::vector<int> Spread(int target, int source, int first, int last)
{
	std::vector<int> result(target);
	const int middle = std::max(1, source - first - last);
	for (int i = 0; i < target; ++i) {
		if (i < first) {
			result[i] = i;
		} else if (target - i <= last) {
			result[i] = source - (target - i);
		} else {
			const int k = (i - first) % (2 * middle);
			result[i] = first + (k < middle ? k : 2 * middle - 1 - k);
		}
		result[i] = Clamp(result[i], 0, source - 1);
	}
	return result;
}

void SpritePainter::Frame(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, const Edges& edges, float light)
{
	SourceCache& source = Cached(sprite);
	DrawFrame(source.Normal(), part, place, edges, light);
	if (big) {
		const Edges wide = { edges.left * factor, edges.top * factor, edges.right * factor, edges.bottom * factor };
		big->DrawFrame(source.Exact(factor), part * factor, place * factor, wide, light);
	}
}

void SpritePainter::DrawFrame(const Source& from, const Region& part, const Region& place, const Edges& edges, float light)
{
	const Region source = from.Whole().Intersect(part);
	if (source.w < 1 || source.h < 1 || place.w < 1 || place.h < 1) return;
	const std::vector<int> xs = Spread(place.w, source.w, edges.left, edges.right);
	const std::vector<int> ys = Spread(place.h, source.h, edges.top, edges.bottom);
	for (int y = 0; y < place.h; ++y) {
		const Color* row = &from.pixels[size_t(source.y + ys[y]) * from.size.w + source.x];
		for (int x = 0; x < place.w; ++x) Mix(place.x + x, place.y + y, Light(row[xs[x]], light));
	}
}

// 0 at the edge, 1 behind the soft pixels
static float Ramp(int way, int soft)
{
	return soft < 1 ? 1.0F : Clamp((way + 1.0F) / (soft + 1.0F), 0.0F, 1.0F);
}

void SpritePainter::Stamp(const Holder<Sprite2D>& sprite, const Region& part, const Point& p, int soft, float light)
{
	SourceCache& source = Cached(sprite);
	DrawStamp(source.Normal(), part, p, soft, light);
	if (big) big->DrawStamp(source.Exact(factor), part * factor, Point(p.x * factor, p.y * factor), soft * factor, light);
}

void SpritePainter::DrawStamp(const Source& from, const Region& part, const Point& p, int soft, float light)
{
	const Region source = from.Whole().Intersect(part);
	for (int y = 0; y < source.h; ++y) {
		for (int x = 0; x < source.w; ++x) {
			Color c = Light(from.pixels[size_t(source.y + y) * from.size.w + source.x + x], light);
			const int way = std::min({ x, y, source.w - 1 - x, source.h - 1 - y });
			c.a = static_cast<uint8_t>(c.a * Ramp(way, soft));
			Mix(p.x + x, p.y + y, c);
		}
	}
}

void SpritePainter::Texture(const Holder<Sprite2D>& sprite, const Region& part, const Region& place, const Size& piece, int soft, float light)
{
	SourceCache& source = Cached(sprite);
	DrawTexture(source.Normal(), part, place, piece, soft, light);
	if (big) {
		const Size wide(piece.w * factor, piece.h * factor);
		big->DrawTexture(source.Exact(factor), part * factor, place * factor, wide, soft * factor, light);
	}
}

void SpritePainter::DrawTexture(const Source& from, const Region& part, const Region& place, const Size& piece, int soft, float light)
{
	const Region source = from.Whole().Intersect(part);
	const Size full(std::min(piece.w, source.w), std::min(piece.h, source.h));
	if (full.w <= soft || full.h <= soft) return;
	// always the same picture for the same place
	uint32_t seed = 7;
	auto random = [&seed](int count) {
		seed = seed * 1103515245 + 12345;
		return static_cast<int>((seed >> 16) % std::max(1, count));
	};
	for (int top = -soft; top < place.h; top += full.h - soft) {
		for (int left = -soft; left < place.w; left += full.w - soft) {
			const Point start(source.x + random(source.w - full.w + 1), source.y + random(source.h - full.h + 1));
			for (int y = std::max(0, -top); y < std::min(full.h, place.h - top); ++y) {
				for (int x = std::max(0, -left); x < std::min(full.w, place.w - left); ++x) {
					Color c = Light(from.pixels[size_t(start.y + y) * from.size.w + start.x + x], light);
					// the next pieces cover the right and the lower edge
					c.a = static_cast<uint8_t>(c.a * std::min(Ramp(x, soft), Ramp(y, soft)));
					Mix(place.x + left + x, place.y + top + y, c);
				}
			}
		}
	}
}

void SpritePainter::Fade(float strength)
{
	for (Color& c : pixels) c.a = static_cast<uint8_t>(c.a * Clamp(strength, 0.0F, 1.0F));
	if (big) big->Fade(strength);
}

Holder<Sprite2D> SpritePainter::Make(const Point& origin) const
{
	static const PixelFormat format(4, 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
	auto* data = static_cast<uint32_t*>(malloc(pixels.size() * 4));
	for (size_t i = 0; i < pixels.size(); ++i) {
		const Color& c = pixels[i];
		data[i] = c.r | (uint32_t(c.g) << 8) | (uint32_t(c.b) << 16) | (uint32_t(c.a) << 24);
	}
	Holder<Sprite2D> sprite = VideoDriver->CreateSprite(Region(origin, size), data, format);
	if (big) sprite->SetEnlarged(big->Make());
	return sprite;
}

}
