// SPDX-FileCopyrightText: 2012 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SDL20VideoDRIVER_H
#define SDL20VideoDRIVER_H


#include "DPadSoftKeyboard.h"
#include "SDLSurfaceDrawing.h"
#include "SDLVideo.h"

#if USE_OPENGL_BACKEND
	#include "GLSLProgram.h"
#else
class GLSLProgram {};
#endif

namespace GemRB {

Uint32 SDLPixelFormatFromBufferFormat(Video::BufferFormat, SDL_Renderer*);
Uint32 SDLPixelFormatFromBufferFormat(Video::BufferFormat fmt, SDL_Renderer* renderer = NULL)
{
	switch (fmt) {
		case Video::BufferFormat::RGB555:
			return SDL_PIXELFORMAT_RGB555;
		case Video::BufferFormat::RGBA8888:
			return SDL_PIXELFORMAT_RGBA8888;
		case Video::BufferFormat::YV12:
			return SDL_PIXELFORMAT_YV12;
		case Video::BufferFormat::RGBPAL8:
			if (renderer == NULL) {
				return SDL_PIXELFORMAT_INDEX8;
			}
			// the renderer will throw an error for such a format
			// fall-through
		case Video::BufferFormat::DISPLAY:
			// fall-through
		case Video::BufferFormat::DISPLAY_ALPHA:
			if (renderer) {
				// I looked at the SDL source code to determine that the format at index 0 is the default
				SDL_RendererInfo info;
				SDL_GetRendererInfo(renderer, &info);
				return info.texture_formats[0];
			}
			// no "display" to query
			// fall-through
		default:
			return SDL_PIXELFORMAT_UNKNOWN;
	}
}

class SDLTextureVideoBuffer : public VideoBuffer {
	SDL_Texture* texture;
	SDL_Renderer* renderer;

	// the format of the pixel data the client thinks we use, we may have to convert in CopyPixels()
	Uint32 inputFormat; // the SDL pixel format equivalent of the requested Video::BufferFormat
	Uint32 nativeFormat; // the SDL pixel format of the texture

	// if the inputFormat is different than the actual texture format we will allocate a buffer to handle conversion
	// this has significant memory overhead, but is much faster than dynamic allocation every frame
	// this is also used for rendering stencils
	SDL_Surface* conversionBuffer = nullptr;

	// the source of the placement, enlarged by a whole number (Placement::Filter::Sharp)
	SDL_Texture* enlarged = nullptr;
	int enlargement = 1;

private:
	static Region TextureRegion(SDL_Texture* tex, const Point& p, int density)
	{
		int w, h;
		SDL_QueryTexture(tex, NULL, NULL, &w, &h);
		return Region(p, ::GemRB::Size(w / density, h / density));
	}

public:
	SDLTextureVideoBuffer(const Point& p, SDL_Texture* texture, Video::BufferFormat fmt, SDL_Renderer* renderer, int density = 1)
		: VideoBuffer(TextureRegion(texture, p, density), density), texture(texture), renderer(renderer), inputFormat(SDLPixelFormatFromBufferFormat(fmt, NULL))
	{
		assert(texture);
		assert(renderer);
#if SDL_VERSION_ATLEAST(2, 0, 12)
		if (density > 1) SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
#endif

		int access;
		SDL_QueryTexture(texture, &nativeFormat, &access, NULL, NULL);

		if (inputFormat != nativeFormat || access == SDL_TEXTUREACCESS_STREAMING) {
			conversionBuffer = SDL_CreateRGBSurfaceWithFormat(0, rect.w, rect.h, SDL_BITSPERPIXEL(nativeFormat), nativeFormat);
		}

		Clear();
	}

	~SDLTextureVideoBuffer() override
	{
		SDL_DestroyTexture(texture);
		if (enlarged) SDL_DestroyTexture(enlarged);
		SDL_FreeSurface(conversionBuffer);
	}

	// The drawing commands use the size of the buffer, also if it has more pixels.
	int MakeTarget() const
	{
		const int ret = SDL_SetRenderTarget(renderer, texture);
		if (ret == 0 && density > 1) SDL_RenderSetScale(renderer, float(density), float(density));
		return ret;
	}

	void Clear() override
	{
		MakeTarget();
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_TRANSPARENT);
#if SDL_COMPILEDVERSION == SDL_VERSIONNUM(2, 0, 10)
		/**
		 * See GH issue #410. In some SDL2 backends of this version, a clear
		 * runs over an outdated state of the clipping settings. This can
		 * be overcome by a harmless draw command right before.
		 */
		SDL_RenderDrawPoint(renderer, 0, 0);
#endif
		SDL_RenderClear(renderer);
	}

	void Clear(const SDL_Rect& rgn)
	{
		MakeTarget();
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_TRANSPARENT);
		SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
		SDL_RenderFillRect(renderer, &rgn);
	}

	void Clear(const Region& rgn) override
	{
		return Clear(RectFromRegion(rgn));
	}

#if SDL_VERSION_ATLEAST(2, 0, 12)
	void PrepareForDisplay(void* display) override
	{
		enlargement = 1;
		if (placement.source.size.IsInvalid() || placement.filter != Placement::Filter::Sharp) return;

		SDL_Renderer* targetRenderer = static_cast<SDL_Renderer*>(display);
		int displayW = 0;
		int displayH = 0;
		int screenW = 0;
		int screenH = 0;
		// the sizes are those of the current target
		SDL_SetRenderTarget(targetRenderer, nullptr);
		SDL_GetRendererOutputSize(targetRenderer, &displayW, &displayH);
		SDL_RenderGetLogicalSize(targetRenderer, &screenW, &screenH);
		if (screenW <= 0 || screenH <= 0) return;
		const float scale = placement.scale * std::min(float(displayW) / screenW, float(displayH) / screenH);
		// a whole scale has equal pixels without this step
		const int factor = int(std::ceil(scale - 0.001f));
		SDL_RendererInfo info;
		if (factor < 2 || SDL_GetRendererInfo(targetRenderer, &info) != 0) return;
		const int width = placement.source.w * factor;
		const int height = placement.source.h * factor;
		if ((info.max_texture_width && width > info.max_texture_width) || (info.max_texture_height && height > info.max_texture_height)) return;

		int w = 0;
		int h = 0;
		if (enlarged) SDL_QueryTexture(enlarged, nullptr, nullptr, &w, &h);
		if (w < width || h < height) {
			if (enlarged) SDL_DestroyTexture(enlarged);
			// some room, so that a zoom does not make a texture in each frame
			w = std::max(w, (width / 512 + 1) * 512);
			h = std::max(h, (height / 512 + 1) * 512);
			if (info.max_texture_width) w = std::min(w, info.max_texture_width);
			if (info.max_texture_height) h = std::min(h, info.max_texture_height);
			enlarged = SDL_CreateTexture(targetRenderer, nativeFormat, SDL_TEXTUREACCESS_TARGET, w, h);
			if (!enlarged) return;
		}

		SDL_Rect src = RectFromRegion(placement.source);
		SDL_Rect dst = { 0, 0, width, height };
		SDL_SetRenderTarget(targetRenderer, enlarged);
		SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
		SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
		if (SDL_RenderCopy(targetRenderer, texture, &src, &dst) == 0) enlargement = factor;
	}

	bool RenderPlacement(SDL_Renderer* targetRenderer) const
	{
		SDL_Texture* tex = enlargement > 1 ? enlarged : texture;
		SDL_Rect src = RectFromRegion(placement.source);
		if (enlargement > 1) src = { 0, 0, src.w * enlargement, src.h * enlargement };
		const SDL_FRect dst = { placement.x, placement.y, placement.source.w * placement.scale, placement.source.h * placement.scale };
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
		SDL_SetTextureScaleMode(tex, placement.filter == Placement::Filter::Nearest ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
		return SDL_RenderCopyF(targetRenderer, tex, &src, &dst) == 0;
	}
#endif

	bool RenderOnDisplay(void* display) const override
	{
		SDL_Renderer* targetRenderer = static_cast<SDL_Renderer*>(display);
#if SDL_VERSION_ATLEAST(2, 0, 12)
		if (!placement.source.size.IsInvalid()) {
			if (!RenderPlacement(targetRenderer)) Log(ERROR, "SDLVideo", "{}", SDL_GetError());
			return true;
		}
#endif
		SDL_Rect dst = RectFromRegion(rect);
		SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
		// the colors of a transparent buffer already include their alpha
		if (overlay) {
			blend = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
							   SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
		}
		if (SDL_SetTextureBlendMode(texture, blend) != 0) SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
		int ret = SDL_RenderCopy(targetRenderer, texture, nullptr, &dst);
		if (ret != 0) {
			Log(ERROR, "SDLVideo", "{}", SDL_GetError());
		}
		return true;
	}

	void CopyPixels(const Region& bufDest, const void* pixelBuf, const int* pitch = NULL, ...) override
	{
		int sdlpitch = bufDest.w * SDL_BYTESPERPIXEL(nativeFormat);
		SDL_Rect dest = RectFromRegion(bufDest);

		if (nativeFormat == SDL_PIXELFORMAT_YV12) {
			va_list args;
			va_start(args, pitch);

			enum Planes { Y,
				      U,
				      V };
			const ieByte* planes[3];
			unsigned int strides[3];

			planes[Y] = static_cast<const ieByte*>(pixelBuf);
			strides[Y] = *pitch;
			planes[U] = va_arg(args, ieByte*);
			strides[U] = *va_arg(args, int*);
			planes[V] = va_arg(args, ieByte*);
			strides[V] = *va_arg(args, int*);
			va_end(args);

			SDL_UpdateYUVTexture(texture, &dest, planes[Y], strides[Y], planes[V], strides[V], planes[U], strides[U]);
		} else if (nativeFormat == inputFormat) {
			SDL_UpdateTexture(texture, &dest, pixelBuf, pitch ? *pitch : sdlpitch);
		} else if (inputFormat == SDL_PIXELFORMAT_INDEX8) {
			// SDL_ConvertPixels doesn't support palettes... must do it ourselves
			va_list args;
			va_start(args, pitch);
			const Palette* pal = va_arg(args, Palette*);
			va_end(args);

			Uint32* dst = static_cast<Uint32*>(conversionBuffer->pixels);
			SDL_PixelFormat* pxfmt = SDL_AllocFormat(nativeFormat);
			bool hasalpha = SDL_ISPIXELFORMAT_ALPHA(nativeFormat);

			const Uint8* src = static_cast<const Uint8*>(pixelBuf);
			for (int xy = 0; xy < bufDest.w * bufDest.h; ++xy) {
				const Color& c = pal->GetColorAt(*src++);
				*dst++ = (c.r << pxfmt->Rshift) | (c.g << pxfmt->Gshift) | (c.b << pxfmt->Bshift) | (c.a << pxfmt->Ashift);
				if (hasalpha == false) {
					dst = (Uint32*) ((Uint8*) dst - 1);
				}
			}

			SDL_FreeFormat(pxfmt);

			int ret = SDL_UpdateTexture(texture, &dest, conversionBuffer->pixels, sdlpitch);
			if (ret != 0) {
				Log(ERROR, "SDL20Video", "{}", SDL_GetError());
			}
		} else {
			int ret = SDL_ConvertPixels(bufDest.w, bufDest.h, inputFormat, pixelBuf, pitch ? *pitch : sdlpitch, nativeFormat, conversionBuffer->pixels, sdlpitch);
			if (ret == 0) {
				ret = SDL_UpdateTexture(texture, &dest, conversionBuffer->pixels, sdlpitch);
			}

			if (ret != 0) {
				Log(ERROR, "SDL20Video", "{}", SDL_GetError());
			}
		}
	}

	SDL_Texture* GetTexture() const
	{
		return texture;
	}
};

class SDL20VideoDriver : public SDLVideoDriver {
private:
	SDL_Window* window;
	SDL_Renderer* renderer;
	int sdl2_runtime_version;

	std::string screenshotFile;
	void SaveScreenshot();

	SDL_BlendMode stencilAlphaBlender;
	SDL_BlendMode oneMinusDstBlender;
	SDL_BlendMode dstBlender;
	SDL_BlendMode srcBlender;

	SDL_GameController* gameController = nullptr;
	DPadSoftKeyboard dPadSoftKeyboard;
	Region textInputRegion;

	GLSLProgram* blitRGBAShader = nullptr;
	float brightness = 1.0;
	float contrast = 1.0;
	Size customFullscreenSize;
#ifdef _WIN32
	Size windowedSize;
#endif
#if SDL_VERSION_ATLEAST(2, 0, 18)
	Uint32 mouseWarpDeadline = 0;
	Point mouseWarpPos = Point(-1, -1);
#endif

public:
	SDL20VideoDriver() noexcept;
	~SDL20VideoDriver() noexcept override;

	int Init() override;

	void SetWindowTitle(const char* title) override { SDL_SetWindowTitle(window, title); };

	Holder<Sprite2D> GetScreenshot(Region r, const VideoBufferPtr& buf = nullptr) override;
	bool SetFullscreenMode(bool set) override;
	void SetGamma(int brightness, int contrast) override;
	bool ToggleGrabInput() override;
	void RequestScreenshot(const std::string& file) override { screenshotFile = file; }
	void CaptureMouse(bool enabled) override;

	void SetTextInputRegion(const Region& screenRgn) override;
	void StartTextInput() override;
	void StopTextInput() override;
	bool InTextInput() override;
	bool HasKey(unsigned short key) const override;

	bool TouchInputEnabled() override;
	bool CanDrawRawGeometry() const override;

	void BlitVideoBuffer(const VideoBufferPtr& buf, const Point& p, BlitFlags flags,
			     Color tint = Color()) override;
	void BlitGlyph(const Holder<Sprite2D>& glyph, float x, float y, float w, float h, const Color& tint) override;
	bool CanPlaceBuffers() const override;
	void ComposeBuffer(const VideoBufferPtr& buf) override;
	void BlitVideoBufferFully(const VideoBufferPtr& buf, BlitFlags flags,
				  Color tint = Color()) override;

	void DrawRawGeometry(const std::vector<float>& vertices, const std::vector<Color>& colors, BlitFlags blitFlags) override;

private:
	VideoBuffer* NewVideoBuffer(const Region&, BufferFormat, int density) override;

	int ProcessEvent(const SDL_Event& event) override;
	bool ProcessControllerEvent(const SDL_Event& event);

	int CreateSDLDisplay(const char* title, bool vsync) override;
	void SwapBuffers(VideoBuffers& buffers) override;

	SDLVideoDriver::vid_buf_t* ScratchBuffer() const override;
	SDLVideoDriver::vid_buf_t* CurrentRenderBuffer() const override;
	SDLVideoDriver::vid_buf_t* CurrentStencilBuffer() const override;

	void BeginCustomRendering(SDL_Texture*);
	int MakeCurrentTarget() const;
	int UpdateRenderTarget(const Color* color = NULL, BlitFlags flags = BlitFlags::NONE);

	void DrawSDLPoints(const std::vector<SDL_Point>& points, const SDL_Color& color, BlitFlags flags = BlitFlags::NONE) override;
	void DrawSDLLines(const std::vector<SDL_Point>& points, const SDL_Color& color, BlitFlags flags = BlitFlags::NONE);

	void DrawLineImp(const BasePoint& start, const BasePoint& end, const Color& color, BlitFlags flags) override;
	void DrawLinesImp(const std::vector<Point>& points, const Color& color, BlitFlags flags) override;

	void DrawRectImp(const Region& rgn, const Color& color, bool fill, BlitFlags flags) override;

	void DrawPointImp(const BasePoint& p, const Color& color, BlitFlags flags) override;
	void DrawPointsImp(const std::vector<BasePoint>& points, const Color& color, BlitFlags flags) override;

	void DrawPolygonImp(const Gem_Polygon* poly, const Point& origin, const Color& color, bool fill, BlitFlags flags) override;

	void BlitSpriteRLEClipped(const Holder<Sprite2D>& /*spr*/, const Region& /*src*/, const Region& /*dst*/,
				  BlitFlags /*flags*/ = BlitFlags::NONE, const Color* /*tint*/ = NULL) override { assert(false); } // SDL2 does not support this
	void BlitSpriteNativeClipped(const sprite_t* spr, const Region& src, const Region& dst,
				     BlitFlags flags = BlitFlags::NONE, const SDL_Color* tint = NULL) override;
	void BlitSpriteNativeClipped(SDL_Texture* spr, const Region& src, const Region& dst, BlitFlags flags = BlitFlags::NONE, const SDL_Color* tint = NULL);

	int RenderCopyShaded(SDL_Texture*, const SDL_Rect* srcrect, const SDL_Rect* dstrect, BlitFlags flags, const SDL_Color* = nullptr);
	void SetTextureBlendMode(SDL_Texture* texture, BlitFlags flags) const;

	int GetTouchFingers(TouchEvent::Finger (&fingers)[FINGER_MAX], SDL_TouchID device) const;

	void CalculateCustomFullscreen(const SDL_DisplayMode* mode);
};

}

#endif
