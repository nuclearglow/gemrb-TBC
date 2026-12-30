// SPDX-FileCopyrightText: 2013 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SDLSurfaceSprite2D.h"

#include "SDLPixelIterator.h"
#include "SDLVideo.h"

#include "Logging/Logging.h"
#include "Video/Perf.h"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace GemRB {

SDLSurfaceSprite2D::SDLSurfaceSprite2D(const Region& rgn, void* px, const PixelFormat& fmt) noexcept
	: Sprite2D(rgn, px, fmt)
{
	if (px) {
		surface = SDL_CreateRGBSurfaceFrom(px, Frame.w, Frame.h, fmt.Depth, Frame.w * fmt.Bpp,
						   fmt.Rmask, fmt.Gmask, fmt.Bmask, fmt.Amask);
	} else {
		assert(fmt.Depth >= 8);
		surface = SDL_CreateRGBSurface(0, Frame.w, Frame.h, fmt.Depth, fmt.Rmask, fmt.Gmask, fmt.Bmask, fmt.Amask);
		SDL_FillRect(surface, nullptr, 0);
		pixels = surface->pixels;
	}

	assert(surface);
	pitch = surface->pitch;

	UpdateColorKey();
	format = PixelFormatForSurface(surface, format.palette);

	if (format.palette) {
		UpdatePalette();
	}
}

SDLSurfaceSprite2D::SDLSurfaceSprite2D(const Region& rgn, const PixelFormat& fmt) noexcept
	: SDLSurfaceSprite2D(rgn, nullptr, fmt)
{}

SDLSurfaceSprite2D::SDLSurfaceSprite2D(const SDLSurfaceSprite2D& obj) noexcept
	: SDLSurfaceSprite2D(obj.Frame, nullptr, obj.format)
{
	renderFlags = obj.renderFlags;
	appliedBlitFlags = obj.appliedBlitFlags;
	appliedTint = obj.appliedTint;
	surfaceInvalidated = obj.surfaceInvalidated;
	enlarged = obj.enlarged;
	enlargedColors = obj.enlargedColors;

	if (obj.shadedPalette) {
		shadedPalette = MakeHolder<Palette>(*obj.shadedPalette);
	}
	if (!format.palette) {
		// no palette and no blending: copy the pixels
		const size_t length = size_t(Frame.w) * surface->format->BytesPerPixel;
		for (int y = 0; y < Frame.h; ++y) {
			std::memcpy(static_cast<uint8_t*>(surface->pixels) + y * surface->pitch, static_cast<const uint8_t*>(obj.surface->pixels) + y * obj.surface->pitch, length);
		}
		return;
	}
	UpdatePalettesState(true, true);

	// note: make sure that src & dest have the same palette applied before this
	// everything else will end up in SDL color transformation magic
	SDL_BlitSurface(obj.surface, nullptr, surface, nullptr);
}

SDLSurfaceSprite2D::~SDLSurfaceSprite2D() noexcept
{
	SDL_FreeSurface(surface);
}

Holder<Sprite2D> SDLSurfaceSprite2D::copy() const
{
	return MakeHolder<SDLSurfaceSprite2D>(*this);
}

const void* SDLSurfaceSprite2D::LockSprite() const
{
	SDL_LockSurface(surface);
	return surface->pixels;
}

void* SDLSurfaceSprite2D::LockSprite()
{
	SDL_LockSurface(surface);
	return surface->pixels;
}

void SDLSurfaceSprite2D::UnlockSprite()
{
	SDL_UnlockSurface(surface);
	Invalidate();
}

void SDLSurfaceSprite2D::Invalidate() noexcept
{
	surfaceInvalidated = true;
}

void SDLSurfaceSprite2D::UpdateColorKey() noexcept
{
#if SDL_VERSION_ATLEAST(1, 3, 0)
	SDL_SetColorKey(surface, SDL_bool(format.HasColorKey), format.ColorKey);
	// don't RLE with SDL 2
	// this only benefits SDL_BlitSurface which we don't use. its a slowdown for us.
#else
	Uint32 flag = format.HasColorKey ? SDL_SRCCOLORKEY : 0;
	SDL_SetColorKey(surface, flag | SDL_RLEACCEL, format.ColorKey);
#endif
}

bool SDLSurfaceSprite2D::HasTransparency() const noexcept
{
	const SDL_PixelFormat* fmt = surface->format;
#if SDL_VERSION_ATLEAST(1, 3, 0)
	return SDL_ISPIXELFORMAT_ALPHA(fmt->format) || format.HasColorKey;
#else
	return fmt->Amask > 0 || ((surface)->flags & SDL_SRCCOLORKEY);
#endif
}

bool SDLSurfaceSprite2D::ConvertFormatTo(const PixelFormat& tofmt) noexcept
{
	if (tofmt.Bpp == 0) {
		return false;
	}

#if SDL_VERSION_ATLEAST(1, 3, 0)
	Uint32 fmt = SDL_MasksToPixelFormatEnum(tofmt.Bpp * 8, tofmt.Rmask, tofmt.Gmask, tofmt.Bmask, tofmt.Amask);
	if (fmt != SDL_PIXELFORMAT_UNKNOWN) {
		SDL_Surface* ns = SDL_ConvertSurfaceFormat(surface, fmt, 0);
#else
	SDL_Surface* tmp = SDL_CreateRGBSurface(SDL_SWSURFACE, Frame.w, Frame.h, tofmt.Depth, tofmt.Rmask, tofmt.Gmask, tofmt.Bmask, tofmt.Amask);
	if (tmp) {
		SDL_Surface* ns = SDL_ConvertSurface(surface, tmp->format, 0);
		SDL_FreeSurface(tmp);
#endif
		if (ns) {
			if (freePixels) {
				free(pixels);
			}
			freePixels = false;
			surface = ns;
			format = PixelFormatForSurface(ns);
			if (ns->format->palette) {
				UpdatePaletteForSurface(*format.palette);
				palVersion = format.palette->GetVersion();
			}
			return true;
		} else {
			Log(MESSAGE, "SDLSurfaceSprite2D",
#if SDL_VERSION_ATLEAST(1, 3, 0)
			    "Cannot convert sprite to format: %s\nError: %s", SDL_GetPixelFormatName(fmt),
#else
			    "Cannot convert sprite to format: %s",
#endif
			    SDL_GetError());
		}
	}
	return false;
}

void SDLSurfaceSprite2D::EnsureShadedPalette() const noexcept
{
	if (!shadedPalette) {
		shadedPalette = MakeHolder<Palette>();
	}
}

void SDLSurfaceSprite2D::ShadePalette(BlitFlags renderflags, const Color* tint) const noexcept
{
	Palette::Colors buffer;
	buffer[0] = format.palette->GetColorAt(0);

	size_t startIndex = format.HasColorKey ? 1 : 0;
	for (size_t i = startIndex; i < 256; ++i) {
		buffer[i] = format.palette->GetColorAt(i);

		if (renderflags & BlitFlags::COLOR_MOD && tint) {
			ShaderTint(*tint, buffer[i]);
		}

		if (renderflags & BlitFlags::ALPHA_MOD && tint) {
			buffer[i].a = tint->a;
		}

		if (renderflags & BlitFlags::GREY) {
			ShaderGreyscale(buffer[i]);
		} else if (renderflags & BlitFlags::SEPIA) {
			ShaderSepia(buffer[i]);
		}
	}

	shadedPalette->CopyColors(buffer);
}

bool SDLSurfaceSprite2D::NeedToUpdatePalette() const noexcept
{
	return format.palette && palVersion != format.palette->GetVersion();
}

bool SDLSurfaceSprite2D::NeedToReshade(const Color* tint, BlitFlags flags) const noexcept
{
	return flags != appliedBlitFlags || surfaceInvalidated || NeedToUpdatePalette() || ((flags & BlitFlags::COLOR_MOD) && tint && (appliedTint.Packed() & 0xFFFFFF00) != (tint->Packed() & 0xFFFFFF00)) || ((flags & BlitFlags::ALPHA_MOD) && tint && (appliedTint.Packed() & 0xFF) != (tint->Packed() & 0xFF));
}

BlitFlags SDLSurfaceSprite2D::PrepareForRendering(BlitFlags renderflags, const Color* tint) const noexcept
{
	// Non-paletted surfaces can only have their pixels changed: refresh texture
	if (format.Bpp > 1) {
		if (surfaceInvalidated) {
			OnSurfaceUpdate();
			surfaceInvalidated = false;
		}

		// All surface operations to be done by SDL
		return BlitFlags::NONE;
	}

	auto blitFlags = (BlitFlags::GREY | BlitFlags::SEPIA) & renderflags;
	if (tint) {
		blitFlags |= (BlitFlags::COLOR_MOD | BlitFlags::ALPHA_MOD) & renderflags;
	}

	// Something has changed/is new?
	if (NeedToReshade(tint, blitFlags)) {
		// modifiers for shaded version of palette/surface?
		if (blitFlags) {
			EnsureShadedPalette();
			ShadePalette(blitFlags, tint);
		}

		bool flagsChanged = blitFlags != appliedBlitFlags;
		surfaceInvalidated = false;
		appliedBlitFlags = blitFlags;
		if (tint) {
			appliedTint = *tint;
		}

		UpdatePalettesState(flagsChanged, false);
	}

	return appliedBlitFlags;
}

void SDLSurfaceSprite2D::UpdatePalette() noexcept
{
	PrepareForRendering(appliedBlitFlags, &appliedTint);
}

void SDLSurfaceSprite2D::UpdatePaletteForSurface(const Palette& pal) const noexcept
{
	SDLVideoDriver::SetSurfacePalette(surface, reinterpret_cast<const SDL_Color*>(pal.ColorData()), 0x01 << format.Depth);
#if SDL_VERSION_ATLEAST(1, 3, 0)
	// must reset the color key or SDL 2 won't render properly
	SDL_SetColorKey(surface, SDL_bool(format.HasColorKey), GetColorKey());
#endif
}

void SDLSurfaceSprite2D::UpdatePalettesState(bool flagsChanged, bool skipUpdate) const noexcept
{
	// effects modified?
	if (appliedBlitFlags && shadedPaletteVersion != shadedPalette->GetVersion()) {
		UpdatePaletteForSurface(*shadedPalette);
		shadedPaletteVersion = shadedPalette->GetVersion();
		// main palette modified or all effects lost?
	} else if (!appliedBlitFlags && (flagsChanged || NeedToUpdatePalette())) {
		UpdatePaletteForSurface(*format.palette);
	}
	// version has been applied in either case
	palVersion = format.palette->GetVersion();

	if (!appliedBlitFlags && shadedPalette) {
		shadedPalette.reset();
		shadedPaletteVersion = 0;
	}

	if (!skipUpdate) OnSurfaceUpdate();
}

SDL_Surface* SDLSurfaceSprite2D::GetSurface() const
{
	return surface;
}

#if SDL_VERSION_ATLEAST(1, 3, 0)
SDLTextureSprite2D::SDLTextureSprite2D(const Region& rgn, void* pixels, const PixelFormat& fmt) noexcept
	: SDLSurfaceSprite2D(rgn, pixels, fmt)
{}

SDLTextureSprite2D::SDLTextureSprite2D(const Region& rgn, const PixelFormat& fmt) noexcept
	: SDLSurfaceSprite2D(rgn, fmt)
{}

SDLTextureSprite2D::~SDLTextureSprite2D() noexcept
{
	SDL_DestroyTexture(texture);
}

SDLTextureSprite2D::SDLTextureSprite2D(const SDLTextureSprite2D& other) noexcept
	: SDLSurfaceSprite2D(other), texFormat(other.texFormat), staleTexture(other.staleTexture)
{}

Holder<Sprite2D> SDLTextureSprite2D::copy() const
{
	return MakeHolder<SDLTextureSprite2D>(*this);
}

const SDLTextureSprite2D& SDLTextureSprite2D::Shaded(BlitFlags flags) const
{
	const bool grey = flags & BlitFlags::GREY;
	if ((!grey && !(flags & BlitFlags::SEPIA)) || GetSurface()->format->BytesPerPixel != 4) return *this;
	auto& result = shaded[grey ? 0 : 1];
	if (!result) {
		result = MakeHolder<SDLTextureSprite2D>(*this);
		auto it = static_cast<Sprite2D&>(*result).GetIterator();
		const auto end = Iterator::end(it);
		for (; it != end; ++it) {
			Color c = it.ReadRGBA();
			if (grey) {
				ShaderGreyscale(c);
			} else {
				ShaderSepia(c);
			}
			it.WriteRGBA(c.r, c.g, c.b, c.a);
		}
		result->UnlockSprite();
	}
	return *result;
}

// A linear filter also uses the color of the transparent pixels, and the key color is green.
// Give the pixels at an edge the color of the visible pixels near them.
static void FillEdgeColors(const SDL_Surface* surface)
{
	assert(surface->format->format == SDL_PIXELFORMAT_ARGB8888);
	const auto pixel = [surface](int x, int y) -> Uint32& {
		return reinterpret_cast<Uint32*>(static_cast<Uint8*>(surface->pixels) + y * surface->pitch)[x];
	};
	for (int y = 0; y < surface->h; ++y) {
		for (int x = 0; x < surface->w; ++x) {
			if (pixel(x, y) >> 24) continue;
			Uint32 r = 0;
			Uint32 g = 0;
			Uint32 b = 0;
			Uint32 count = 0;
			for (int ny = std::max(0, y - 1); ny <= std::min(surface->h - 1, y + 1); ++ny) {
				for (int nx = std::max(0, x - 1); nx <= std::min(surface->w - 1, x + 1); ++nx) {
					const Uint32 other = pixel(nx, ny);
					if (!(other >> 24)) continue;
					r += (other >> 16) & 0xff;
					g += (other >> 8) & 0xff;
					b += other & 0xff;
					++count;
				}
			}
			pixel(x, y) = count ? ((r / count) << 16) | ((g / count) << 8) | (b / count) : 0;
		}
	}
}

SDL_Texture* SDLTextureSprite2D::GetTexture(SDL_Renderer* renderer, bool smooth) const
{
	if (smooth && !softEdges && format.HasColorKey) {
		softEdges = true;
		staleTexture = true;
		if (texture && texFormat != SDL_PIXELFORMAT_ARGB8888) {
			SDL_DestroyTexture(texture);
			texture = nullptr;
		}
	}
	if (texture == nullptr) {
		Perf::Add("texture.new");
		auto surface = GetSurface();
		// For sdl2-compat, it ends up in SDL3's native indexed texture path, losing our render quirks
		if (softEdges || SDL_ISPIXELFORMAT_INDEXED(surface->format->format)) {
			texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, surface->w, surface->h);
			staleTexture = true;
		} else {
			texture = SDL_CreateTextureFromSurface(renderer, surface);
		}
		SDL_QueryTexture(texture, &texFormat, nullptr, nullptr, nullptr);
	}

	if (staleTexture) {
		SDL_Surface* surface = GetSurface();
		Perf::Add("texture.update");
		Perf::Add("texture.update.pixels", surface->w * surface->h);
		if (texFormat == surface->format->format && !softEdges) {
			SDL_UpdateTexture(texture, nullptr, surface->pixels, surface->pitch);
		} else {
			SDL_Surface* temp = SDL_ConvertSurfaceFormat(surface, texFormat, 0);
			assert(temp);
			if (softEdges) FillEdgeColors(temp);
			SDL_UpdateTexture(texture, nullptr, temp->pixels, temp->pitch);
			SDL_FreeSurface(temp);
		}
		staleTexture = false;
	}
	return texture;
}

void SDLTextureSprite2D::OnSurfaceUpdate() const noexcept
{
	staleTexture = true;
}
#endif

}
