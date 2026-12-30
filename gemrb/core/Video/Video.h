// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * @file Video.h
 * Declares Video, base class for video output plugins.
 * @author The GemRB Project
 */

#ifndef VIDEO_H
#define VIDEO_H

#include "globals.h"

#include "Plugin.h"
#include "Sprite2D.h"

#include <deque>

namespace GemRB {

class EventMgr;
class Gem_Polygon;
class Palette;

class GEM_EXPORT VideoBuffer {
public:
	/** Where the buffer shows on the display. An empty source: the whole buffer at its origin. */
	struct Placement {
		enum class Filter {
			Nearest, // hard pixels, not equal in size
			Linear, // smooth
			Sharp // hard pixels, equal in size
		};
		Region source;
		// the destination, in pixels of the screen
		float x = 0;
		float y = 0;
		float scale = 1;
		Filter filter = Filter::Linear;
	};

protected:
	Region rect;
	Placement placement;
	bool overlay = false;
	int density = 1; // pixels of the buffer for each pixel of its size, in each direction

public:
	explicit VideoBuffer(const Region& r, int density = 1)
		: rect(r), density(density) {}
	virtual ~VideoBuffer() noexcept = default;

	::GemRB::Size Size() const { return rect.size; }
	Point Origin() const { return rect.origin; }
	Region Rect() const { return rect; }
	int Density() const { return density; }

	void SetOrigin(const Point& p) { rect.origin = p; }
	void SetPlacement(const Placement& p) { placement = p; }
	/** The buffer has transparent parts and shows in front of another buffer. */
	void SetOverlay(bool set) { overlay = set; }

	virtual void Clear() { Clear({ 0, 0, rect.w, rect.h }); };
	virtual void Clear(const Region& rgn) = 0;
	// CopyPixels takes at least one void* buffer with implied pitch of Region.w, otherwise alternating pairs of buffers and their corresponding pitches
	virtual void CopyPixels(const Region& bufDest, const void* pixelBuf, const int* pitch = NULL, ...) = 0;

	/** Work before the first buffer shows on the display. */
	virtual void PrepareForDisplay(void* /*display*/) {}
	virtual bool RenderOnDisplay(void* display) const = 0;
};

using VideoBufferPtr = std::shared_ptr<VideoBuffer>;

/**
 * @class Video
 * Base class for video output plugins.
 */

class GEM_EXPORT Video : public Plugin {
public:
	static const TypeID ID;

	enum class BufferFormat {
		DISPLAY, // whatever format the video driver thinks is best for the display
		DISPLAY_ALPHA, // the same RGB format as DISPLAY, but forces an alpha if DISPLAY doesn't provide one
		RGBPAL8, // 8 bit palettized
		RGB555, // 16 bit RGB (truecolor)
		RGBA8888, // Standard 8 bits per channel with alpha
		YV12 // YUV format for BIK videos
	};

protected:
	tick_t lastTime = 0;
	EventMgr* EvntManager = nullptr;
	Region screenClip;
	Size screenSize;
	int bpp = 0;
	int guiDensity = 1;
	bool fullscreen = false;

	unsigned char Gamma10toGamma22[256];
	unsigned char Gamma22toGamma10[256];

	using VideoBuffers = std::deque<VideoBuffer*>;

	// collection of all existing video buffers
	VideoBuffers buffers;
	// collection built by calls to PushDrawingBuffer() and cleared after SwapBuffers()
	// the collection is iterated and drawn in order during SwapBuffers()
	// Note: we can add the same buffer more than once to drawingBuffers!
	VideoBuffers drawingBuffers;
	// the current top of drawingBuffers that draw operations occur on
	VideoBuffer* drawingBuffer = nullptr;
	VideoBufferPtr stencilBuffer = nullptr;

	Region ClippedDrawingRect(const Region& target, const Region* clip = NULL) const;
	virtual void Wait(uint32_t) = 0;
	void DestroyBuffer(VideoBuffer*);
	void DestroyBuffers();

private:
	virtual VideoBuffer* NewVideoBuffer(const Region&, BufferFormat, int density) = 0;
	virtual void SwapBuffers(VideoBuffers&) = 0;
	virtual int PollEvents() = 0;
	virtual int CreateDriverDisplay(const char* title, bool vsync) = 0;

	// the actual drawing implementations
	virtual void DrawRectImp(const Region& rgn, const Color& color, bool fill, BlitFlags flags) = 0;
	virtual void DrawPointImp(const BasePoint&, const Color& color, BlitFlags flags) = 0;
	virtual void DrawPointsImp(const std::vector<BasePoint>& points, const Color& color, BlitFlags flags) = 0;
	virtual void DrawCircleImp(const Point& origin, uint16_t r, const Color& color, BlitFlags flags) = 0;
	virtual void DrawEllipseImp(const Region& rect, const Color& color, BlitFlags flags) = 0;
	virtual void DrawPolygonImp(const Gem_Polygon* poly, const Point& origin, const Color& color, bool fill, BlitFlags flags) = 0;
	virtual void DrawLineImp(const BasePoint& start, const BasePoint& end, const Color& color, BlitFlags flags) = 0;
	virtual void DrawLinesImp(const std::vector<Point>& points, const Color& color, BlitFlags flags) = 0;

public:
	Video() noexcept;
	~Video() noexcept override;

	virtual int Init(void) = 0;

	int CreateDisplay(const Size&, int bpp, bool fullscreen, const char* title, bool vsync);
	virtual void SetWindowTitle(const char* title) = 0;

	/** Toggles GemRB between fullscreen and windowed mode. */
	bool ToggleFullscreenMode();
	virtual bool SetFullscreenMode(bool set) = 0;
	bool GetFullscreenMode() const;
	/** Swaps displayed and back buffers */
	int SwapBuffers(int fpscap = 30);
	VideoBufferPtr CreateBuffer(const Region&, BufferFormat = BufferFormat::DISPLAY, int density = 1);
	void PushDrawingBuffer(const VideoBufferPtr&);
	void PopDrawingBuffer();
	void SetStencilBuffer(const VideoBufferPtr&);
	/** Grabs and releases mouse cursor within GemRB window */
	virtual bool ToggleGrabInput() = 0;
	/** Saves the next frame to a BMP file */
	virtual void RequestScreenshot(const std::string& /*file*/) {}
	virtual void CaptureMouse(bool enabled) = 0;
	const Size& GetScreenSize() const { return screenSize; }
	/** The pixels of the GUI buffers for each pixel of the screen size, in each direction.
	 * All positions and sizes use the screen size. Set it before the display. */
	int GuiDensity() const { return guiDensity; }
	void SetGuiDensity(int density) { guiDensity = CanPlaceBuffers() ? density : 1; }
	virtual int GetDisplayRefreshRate() const = 0;
	virtual int GetVirtualRefreshCap() const = 0;

	/** Where the text being edited is on the screen, so an on-screen keyboard can keep clear of it */
	virtual void SetTextInputRegion(const Region& /*screenRgn*/) {}
	virtual void StartTextInput() = 0;
	virtual void StopTextInput() = 0;
	virtual bool InTextInput() = 0;
	/** True if the keyboard has a key with this code. The layout of the keyboard has an effect on the characters. */
	virtual bool HasKey(unsigned short /*key*/) const { return true; }

	virtual bool TouchInputEnabled() = 0;
	virtual bool CanDrawRawGeometry() const { return false; }
	virtual void ConfigurePointer(int pointerSpeed, int pointerAccel, int deadZoneL, int deadZoneR) = 0;

	virtual Holder<Sprite2D> CreateSprite(const Region&, void* pixels, const PixelFormat&) = 0;

	void BlitSprite(const Holder<Sprite2D>& spr, Point p,
			const Region* clip = nullptr, BlitFlags = BlitFlags::NONE);

	virtual void BlitSprite(const Holder<Sprite2D>& spr, const Region& src, Region dst,
				BlitFlags flags, Color tint = Color()) = 0;

	virtual void BlitGameSprite(const Holder<Sprite2D>& spr, const Point& p,
				    BlitFlags flags, Color tint = Color()) = 0;

	void BlitGameSpriteWithPalette(const Holder<Sprite2D>& spr, const Holder<Palette>& pal, const Point& p,
				       BlitFlags flags, Color tint);

	/** Draws a glyph with more pixels. The place can be between two pixels of the screen size. */
	virtual void BlitGlyph(const Holder<Sprite2D>& /*glyph*/, float /*x*/, float /*y*/, float /*w*/, float /*h*/, const Color& /*tint*/) {}

	virtual void BlitVideoBuffer(const VideoBufferPtr& buf, const Point& p, BlitFlags flags,
				     Color tint = Color()) = 0;
	/** True if the driver can show a buffer with a Placement. */
	virtual bool CanPlaceBuffers() const { return false; }
	/** Draws a buffer on the drawing buffer, at its Placement. */
	virtual void ComposeBuffer(const VideoBufferPtr& /*buf*/) {}
	virtual void BlitVideoBufferFully(const VideoBufferPtr& buf, BlitFlags flags,
					  Color tint = Color()) = 0;

	/** Return GemRB window screenshot.
	 * It's generated from the momentary back buffer */
	virtual Holder<Sprite2D> GetScreenshot(Region r, const VideoBufferPtr& buf = nullptr) = 0;
	/** This function Draws the Border of a Rectangle as described by the Region parameter. The Color used to draw the rectangle is passes via the Color parameter. */
	void DrawRect(const Region& rgn, const Color& color, bool fill = true, BlitFlags flags = BlitFlags::NONE);

	void DrawPoint(const BasePoint&, const Color& color, BlitFlags flags = BlitFlags::NONE);
	void DrawPoints(const std::vector<BasePoint>& points, const Color& color, BlitFlags flags = BlitFlags::NONE);

	// draw a circle at origin with radius r
	void DrawCircle(const Point& origin, uint16_t r, const Color& color, BlitFlags flags = BlitFlags::NONE);
	// Draw an ellipse bounded by rect
	void DrawEllipse(const Region& rect, const Color& color, BlitFlags flags = BlitFlags::NONE);
	/** Draws a polygon on the screen */
	void DrawPolygon(const Gem_Polygon* poly, const Point& origin, const Color& color, bool fill = false, BlitFlags flags = BlitFlags::NONE);
	/** Draws a line segment */
	void DrawLine(const BasePoint& p1, const BasePoint& p2, const Color& color, BlitFlags flags = BlitFlags::NONE);
	void DrawLines(const std::vector<Point>& points, const Color& color, BlitFlags flags = BlitFlags::NONE);
	virtual void DrawRawGeometry(
		const std::vector<float>& /*vertices*/,
		const std::vector<Color>& /*colors*/,
		BlitFlags /*blitFlags*/
	) {};
	/** Sets Event Manager */
	void SetEventMgr(EventMgr* evnt);

	/** Sets Clip Rectangle */
	void SetScreenClip(const Region* clip, bool toScreen = true);
	/** Gets Clip Rectangle */
	const Region& GetScreenClip() const { return screenClip; }

	virtual void SetGamma(int brightness, int contrast) = 0;

	/** Scales down a sprite by a ratio */
	Holder<Sprite2D> SpriteScaleDown(const Holder<Sprite2D>& sprite, unsigned int ratio);

	Color SpriteGetPixelSum(const Holder<Sprite2D>& sprite, unsigned short xbase, unsigned short ybase, unsigned int ratio) const;
};

extern GEM_EXPORT PluginHolder<Video> VideoDriver;

}

#endif
