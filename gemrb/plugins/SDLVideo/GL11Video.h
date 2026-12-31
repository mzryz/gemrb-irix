// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Draws with plain OpenGL 1.1, for old graphics hardware: no shaders, no drawing
// into textures, one texture at a time, only power of two sizes. Choose it with
// VideoDriver=gl.
//
// The game view and the layer with the cursor and tooltips are lists of drawing
// commands (see Video::RestartDrawingBuffer). All other buffers are pictures drawn
// by SDL12VideoDriver, whose changed parts are copied into textures.

#ifndef GL11VIDEODRIVER_H
#define GL11VIDEODRIVER_H

#include "SDL12Video.h"

#include <SDL_opengl.h>
#include <memory>
#include <unordered_map>
#include <vector>

namespace GemRB {

class GL11VideoDriver;

enum class GLBlend : uint8_t {
	Opaque,
	Alpha,
	Add,
	Mod,
	OneMinusDst,
	Dst,
	Src // the squares are already in the texture
};

struct GLQuad {
	GLuint texture = 0; // 0: just the color
	GLBlend blend = GLBlend::Opaque;
	Color color;
	float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

class GLVideoBuffer : public SDLSurfaceVideoBuffer {
public:
	struct Tile {
		Region area;
		::GemRB::Size texSize;
		GLuint texture = 0;
		Region changed;
	};

	GL11VideoDriver& driver;
	const bool hasAlpha;
	bool isLayer = false; // drawing commands instead of a picture
	std::vector<GLQuad> quads;
	std::vector<Tile> tiles;

	GLVideoBuffer(GL11VideoDriver& driver, SDL_Surface* surf, const Point& p, bool alpha);
	~GLVideoBuffer() override;

	void Changed(const Region& rgn);

	using VideoBuffer::Clear;
	void Clear(const Region& rgn) override;
	bool RenderOnDisplay(void* display) const override;
	bool IsOpaque() const override { return !isLayer && SDLSurfaceVideoBuffer::IsOpaque(); }
	void CopyPixels(const Region& bufDest, const void* pixelBuf, const int* pitch = nullptr, ...) override;
};

class GL11VideoDriver : public SDL12VideoDriver {
	friend class GLVideoBuffer;

private:
	static constexpr int PAGE = 512;

	// a texture shared by many sprites
	struct Page {
		struct Row {
			int y;
			int h;
			int used;
		};
		GLuint texture = 0;
		uint32_t lastFrame = 0;
		int bottom = 0;
		std::vector<Row> rows;
		std::vector<uint64_t> keys;
	};

	struct Place {
		Page* page = nullptr;
		int x = 0;
		int y = 0;
	};

	// a prepared sprite, cut into pieces if it's larger than a page
	struct Entry {
		int columns = 1;
		std::vector<Place> pieces;
	};

	SDL_Surface* format = nullptr; // an example for the pixel format
	std::vector<std::unique_ptr<Page>> pages; // sprites
	std::vector<std::unique_ptr<Page>> tempPages; // sprites partly behind walls
	Page* tempPage = nullptr;
	size_t maxPages = 40;
	std::unordered_map<uint64_t, std::unique_ptr<Entry>> cache;
	uint32_t frame = 2;
	Region touched; // what the software driver is about to draw
	std::vector<Color> scratch;

	uint32_t statQuads = 0, statBinds = 0, statSprites = 0, statTemp = 0, statPixels = 0, statFrames = 0;
	double timeDrawing = 0, timeSwapping = 0, timeWaiting = 0, timeAll = 0;
	bool stats = false;

public:
	GL11VideoDriver() noexcept = default;
	~GL11VideoDriver() noexcept override;

	bool SetFullscreenMode(bool set) override;
	void RestartDrawingBuffer() override;
	Holder<Sprite2D> GetScreenshot(Region r, const VideoBufferPtr& buf = nullptr) override;
	Holder<Sprite2D> CreateSprite(const Region& rgn, void* pixels, const PixelFormat& fmt) override;
	void BlitVideoBuffer(const VideoBufferPtr& buf, const Point& p, BlitFlags flags, Color tint = Color()) override;
	void BlitVideoBufferFully(const VideoBufferPtr& buf, BlitFlags flags, Color tint = Color()) override;

protected:
	int CreateSDLDisplay(const char* title, bool vsync) override;
	VideoBuffer* NewVideoBuffer(const Region& rgn, BufferFormat fmt) override;
	// the monitor sets the pace, where swapping waits for it
	int GetDisplayRefreshRate() const override { return 60; }
	int GetVirtualRefreshCap() const override { return vsyncRequest ? 60 : 0; }
	void SwapBuffers(VideoBuffers&) override;
	void Wait(uint32_t) override;
	vid_buf_t* CurrentRenderBuffer() const override;

	void BlitSpriteNativeClipped(const sprite_t* spr, const Region& src, const Region& dst,
				     BlitFlags flags = BlitFlags::NONE, const SDL_Color* tint = nullptr) override;

	void DrawSDLPoints(const std::vector<SDL_Point>& points, const SDL_Color& color, BlitFlags flags) override;
	void DrawLineImp(const BasePoint& start, const BasePoint& end, const Color& color, BlitFlags flags) override;
	void DrawLinesImp(const std::vector<Point>& points, const Color& color, BlitFlags flags) override;
	void DrawRectImp(const Region& rgn, const Color& color, bool fill, BlitFlags flags) override;
	void DrawPointImp(const BasePoint& p, const Color& color, BlitFlags flags) override;
	void DrawPointsImp(const std::vector<BasePoint>& points, const Color& color, BlitFlags flags) override;
	void DrawPolygonImp(const Gem_Polygon* poly, const Point& origin, const Color& color, bool fill, BlitFlags flags) override;

private:
	bool SetVideoMode(bool full);
	void SetupContext();
	void ForgetTextures();

	GLVideoBuffer* Target() const { return static_cast<GLVideoBuffer*>(drawingBuffer); }
	GLVideoBuffer* Layer() const { return Target()->isLayer ? Target() : nullptr; }

	Page* NewPage();
	static bool FindRoom(Page& page, int w, int h, Place& place);
	Place FindPlace(int w, int h, uint64_t key);
	Place FindTempPlace(int w, int h);
	void Upload(const Place& place, int w, int h, const Color* px);

	void AddSolid(GLVideoBuffer& buf, int x, int y, int w, int h, const Color& color, GLBlend blend) const;
	void AddHLine(GLVideoBuffer& buf, Point p, int x2, const Region& clip, const Color& color, GLBlend blend) const;
	void AddVLine(GLVideoBuffer& buf, Point p, int y2, const Region& clip, const Color& color, GLBlend blend) const;
	void AddLine(GLVideoBuffer& buf, const BasePoint& start, const BasePoint& end, const Region& clip, const Color& color, GLBlend blend) const;
	void AddBuffer(GLVideoBuffer& dst, GLVideoBuffer& src, const Region& area, BlitFlags flags, const Color& tint);

	void UpdateTextures(GLVideoBuffer& buf);
	void DrawQuads(const std::vector<GLQuad>& quads, const Point& origin);
	void RenderBuffer(GLVideoBuffer& buf, const Point& origin);
};

}

#endif
