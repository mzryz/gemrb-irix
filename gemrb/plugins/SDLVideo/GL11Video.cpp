// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GL11Video.h"

#include "Palette.h"

#include "Logging/Logging.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdlib>

namespace GemRB {

// The functions come from the library SDL has loaded, so that machines without
// OpenGL can use the plugin too. All of them are in OpenGL 1.1.
#define GL11_FUNCTIONS(F) \
	F(void, AlphaFunc, (GLenum, GLclampf)) \
	F(void, Begin, (GLenum)) \
	F(void, BindTexture, (GLenum, GLuint)) \
	F(void, BlendFunc, (GLenum, GLenum)) \
	F(void, Clear, (GLbitfield)) \
	F(void, ClearColor, (GLclampf, GLclampf, GLclampf, GLclampf)) \
	F(void, Color4ub, (GLubyte, GLubyte, GLubyte, GLubyte)) \
	F(void, DeleteTextures, (GLsizei, const GLuint*) ) \
	F(void, Disable, (GLenum)) \
	F(void, Enable, (GLenum)) \
	F(void, End, (void) ) \
	F(void, GenTextures, (GLsizei, GLuint*) ) \
	F(GLenum, GetError, (void) ) \
	F(void, GetIntegerv, (GLenum, GLint*) ) \
	F(const GLubyte*, GetString, (GLenum)) \
	F(GLboolean, IsTexture, (GLuint)) \
	F(void, LoadIdentity, (void) ) \
	F(void, MatrixMode, (GLenum)) \
	F(void, Ortho, (GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble)) \
	F(void, PixelStorei, (GLenum, GLint)) \
	F(void, ReadBuffer, (GLenum)) \
	F(void, ReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, GLvoid*) ) \
	F(void, ShadeModel, (GLenum)) \
	F(void, TexCoord2f, (GLfloat, GLfloat)) \
	F(void, TexEnvi, (GLenum, GLenum, GLint)) \
	F(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid*) ) \
	F(void, TexParameteri, (GLenum, GLenum, GLint)) \
	F(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid*) ) \
	F(void, Vertex2f, (GLfloat, GLfloat)) \
	F(void, Viewport, (GLint, GLint, GLsizei, GLsizei))

#define GL11_MEMBER(ret, name, args) ret(APIENTRY* name) args;
static struct {
	GL11_FUNCTIONS(GL11_MEMBER)
} gl;

static bool LoadFunctions()
{
	bool complete = true;
#define GL11_LOAD(ret, name, args) \
	*reinterpret_cast<void**>(&gl.name) = SDL_GL_GetProcAddress("gl" #name); \
	if (!gl.name) { \
		Log(ERROR, "OpenGL Driver", "gl" #name " is missing"); \
		complete = false; \
	}
	GL11_FUNCTIONS(GL11_LOAD)
	return complete;
}

// bytes in memory are always red, green, blue, alpha, like in Color
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
constexpr uint32_t RMASK = 0xff000000, GMASK = 0x00ff0000, BMASK = 0x0000ff00, AMASK = 0x000000ff;
#else
constexpr uint32_t RMASK = 0x000000ff, GMASK = 0x0000ff00, BMASK = 0x00ff0000, AMASK = 0xff000000;
#endif

static int PowerOfTwo(int n)
{
	int size = 32;
	while (size < n) size *= 2;
	return size;
}

static GLuint NewTexture(int w, int h)
{
	GLuint tex = 0;
	gl.GenTextures(1, &tex);
	gl.BindTexture(GL_TEXTURE_2D, tex);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	return tex;
}

static Region Union(const Region& a, const Region& b)
{
	if (a.size.IsInvalid()) return b;
	if (b.size.IsInvalid()) return a;
	const int x = std::min(a.x, b.x);
	const int y = std::min(a.y, b.y);
	return Region(x, y, std::max(a.x + a.w, b.x + b.w) - x, std::max(a.y + a.h, b.y + b.h) - y);
}

// ---- buffers

GLVideoBuffer::GLVideoBuffer(GL11VideoDriver& driver, SDL_Surface* surf, const Point& p, bool alpha)
	: SDLSurfaceVideoBuffer(surf, p), driver(driver), hasAlpha(alpha)
{
	constexpr int TILE = 256;
	for (int y = 0; y < surf->h; y += TILE) {
		for (int x = 0; x < surf->w; x += TILE) {
			Tile tile;
			tile.area = Region(x, y, std::min(TILE, surf->w - x), std::min(TILE, surf->h - y));
			tile.texSize = ::GemRB::Size(PowerOfTwo(tile.area.w), PowerOfTwo(tile.area.h));
			tile.changed = tile.area;
			tiles.push_back(tile);
		}
	}
}

GLVideoBuffer::~GLVideoBuffer()
{
	for (const auto& tile : tiles) {
		if (tile.texture) gl.DeleteTextures(1, &tile.texture);
	}
}

void GLVideoBuffer::Changed(const Region& rgn)
{
	for (auto& tile : tiles) {
		const Region part = tile.area.Intersect(rgn);
		if (!part.size.IsInvalid()) tile.changed = Union(tile.changed, part);
	}
}

void GLVideoBuffer::Clear(const Region& rgn)
{
	if (isLayer) {
		if (rgn.x <= 0 && rgn.y <= 0 && rgn.w >= rect.w && rgn.h >= rect.h) quads.clear();
		return;
	}
	SDLSurfaceVideoBuffer::Clear(rgn);
	Changed(rgn);
}

void GLVideoBuffer::CopyPixels(const Region& bufDest, const void* pixelBuf, const int* pitch, ...)
{
	va_list args;
	va_start(args, pitch);
	const Palette* pal = Surface()->format->BitsPerPixel == 16 ? nullptr : va_arg(args, const Palette*);
	va_end(args);
	SDLSurfaceVideoBuffer::CopyPixels(bufDest, pixelBuf, pitch, pal);
	Changed(bufDest);
}

bool GLVideoBuffer::RenderOnDisplay(void*) const
{
	auto& self = const_cast<GLVideoBuffer&>(*this);
	driver.RenderBuffer(self, rect.origin);
	return true;
}

// the frames of BIK films; for the few games that have them
class GLFilmBuffer : public GLVideoBuffer {
public:
	using GLVideoBuffer::GLVideoBuffer;

	void CopyPixels(const Region& dest, const void* pixelBuf, const int* pitch = nullptr, ...) override
	{
		va_list args;
		va_start(args, pitch);
		const uint8_t* yp = static_cast<const uint8_t*>(pixelBuf);
		const int ys = *pitch;
		const uint8_t* up = va_arg(args, const uint8_t*);
		const int us = *va_arg(args, const int*);
		const uint8_t* vp = va_arg(args, const uint8_t*);
		const int vs = *va_arg(args, const int*);
		va_end(args);

		SDL_Surface* surf = Surface();
		const auto clamp = [](int v) { return uint8_t(v < 0 ? 0 : (v > 0xffffff ? 0xff : v >> 16)); };
		const int w = std::min<int>(dest.w, surf->w - dest.x);
		const int h = std::min<int>(dest.h, surf->h - dest.y);
		for (int y = 0; y < h; ++y) {
			Color* out = reinterpret_cast<Color*>(static_cast<uint8_t*>(surf->pixels) + (dest.y + y) * surf->pitch) + dest.x;
			for (int x = 0; x < w; ++x) {
				const int l = 76309 * (yp[y * ys + x] - 16) + 32768;
				const int u = up[y / 2 * us + x / 2] - 128;
				const int v = vp[y / 2 * vs + x / 2] - 128;
				out[x] = Color(clamp(l + 104597 * v), clamp(l - 25675 * u - 53279 * v), clamp(l + 132201 * u), 255);
			}
		}
		Changed(dest);
	}
};

VideoBuffer* GL11VideoDriver::NewVideoBuffer(const Region& r, BufferFormat fmt)
{
	const bool alpha = fmt == BufferFormat::DISPLAY_ALPHA || fmt == BufferFormat::RGBA8888;
	SDL_Surface* surf;
	if (fmt == BufferFormat::RGB555) {
		surf = SDL_CreateRGBSurface(0, r.w, r.h, 16, 0x7C00, 0x03E0, 0x001F, 0);
	} else {
		surf = SDL_CreateRGBSurface(0, r.w, r.h, 32, RMASK, GMASK, BMASK, alpha ? AMASK : 0);
	}
	if (!surf) {
		Log(ERROR, "OpenGL Driver", "{}", SDL_GetError());
		return nullptr;
	}
	if (fmt == BufferFormat::YV12) return new GLFilmBuffer(*this, surf, r.origin, false);
	return new GLVideoBuffer(*this, surf, r.origin, alpha);
}

void GL11VideoDriver::RestartDrawingBuffer()
{
	GLVideoBuffer* buf = Target();
	if (!buf->isLayer) {
		// what's outside of the clip has to stay
		const Region all(Point(), buf->Size());
		if (ClippedDrawingRect(all) != all) return;
		buf->isLayer = true;
	}
	buf->quads.clear();
}

GL11VideoDriver::vid_buf_t* GL11VideoDriver::CurrentRenderBuffer() const
{
	// only the software driver asks for this, to draw
	GLVideoBuffer* buf = Target();
	assert(!buf->isLayer);
	buf->Changed(touched.size.IsInvalid() ? Region(Point(), buf->Size()) : touched);
	return SDL12VideoDriver::CurrentRenderBuffer();
}

// ---- display

GL11VideoDriver::~GL11VideoDriver() noexcept
{
	// they need the driver and the context
	scratchBuffer.reset();
	stencilBuffer.reset();
	DestroyBuffers();
	SDL_FreeSurface(format);
}

bool GL11VideoDriver::SetVideoMode(bool full)
{
	// better colors if possible; the last one takes anything
	static const int depths[] = { 8, 5, 4, 1 };
	for (int depth : depths) {
		SDL_GL_SetAttribute(SDL_GL_RED_SIZE, depth);
		SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, depth);
		SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, depth);
		SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_SWAP_CONTROL, vsyncRequest ? 1 : 0);
		SDL_Surface* mode = SDL_SetVideoMode(screenSize.w, screenSize.h, 0, SDL_OPENGL | (full ? SDL_FULLSCREEN : 0));
		if (mode) {
			disp = mode;
			return true;
		}
	}
	Log(ERROR, "OpenGL Driver", "{}", SDL_GetError());
	return false;
}

int GL11VideoDriver::CreateSDLDisplay(const char* title, bool vsync)
{
	vsyncRequest = vsync;
	Log(MESSAGE, "OpenGL Driver", "Creating display");
	if (!SetVideoMode(false) || !LoadFunctions()) {
		Log(ERROR, "OpenGL Driver", "OpenGL can't be used here; VideoDriver=sdl in the configuration works without it");
		return GEM_ERROR;
	}
	SDL_WM_SetCaption(title, 0);
	format = SDL_CreateRGBSurface(0, 1, 1, 32, RMASK, GMASK, BMASK, 0);

	const char* limit = getenv("GEMRB_GL_PAGES");
	if (limit && atoi(limit) > 0) maxPages = atoi(limit);
	stats = getenv("GEMRB_GL_STATS") != nullptr;

	const auto text = [](GLenum name) {
		const GLubyte* s = gl.GetString(name);
		return s ? reinterpret_cast<const char*>(s) : "?";
	};
	int bits = 0;
	SDL_GL_GetAttribute(SDL_GL_RED_SIZE, &bits);
	Log(MESSAGE, "OpenGL Driver", "{}, OpenGL {}, {} bits per color, {} MB for sprites", text(GL_RENDERER), text(GL_VERSION), bits, maxPages);

	SetupContext();
	return GEM_OK;
}

void GL11VideoDriver::SetupContext()
{
	int bits = 8;
	SDL_GL_GetAttribute(SDL_GL_RED_SIZE, &bits);
	bits < 8 ? gl.Enable(GL_DITHER) : gl.Disable(GL_DITHER);
	gl.Viewport(0, 0, screenSize.w, screenSize.h);
	gl.MatrixMode(GL_PROJECTION);
	gl.LoadIdentity();
	gl.Ortho(0, screenSize.w, screenSize.h, 0, -1, 1);
	gl.MatrixMode(GL_MODELVIEW);
	gl.LoadIdentity();
	gl.Disable(GL_DEPTH_TEST);
	gl.ShadeModel(GL_FLAT);
	gl.TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	gl.AlphaFunc(GL_GREATER, 0);
	gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
	gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
	gl.ClearColor(0, 0, 0, 0);
}

void GL11VideoDriver::ForgetTextures()
{
	cache.clear();
	pages.clear();
	tempPages.clear();
	tempPage = nullptr;
	for (auto* b : buffers) {
		auto* buf = static_cast<GLVideoBuffer*>(b);
		buf->quads.clear();
		for (auto& tile : buf->tiles) {
			tile.texture = 0;
			tile.changed = tile.area;
		}
	}
}

bool GL11VideoDriver::SetFullscreenMode(bool set)
{
	if (fullscreen == set) return false;

	// SDL may have to make a new window; then the textures are gone
	const GLuint probe = NewTexture(32, 32);
	if (!SetVideoMode(set)) {
		if (!SetVideoMode(!set)) error("OpenGL Driver", "Lost the display");
		set = !set;
	}
	if (gl.IsTexture(probe)) {
		gl.DeleteTextures(1, &probe);
	} else {
		ForgetTextures();
	}
	SetupContext();
	const bool changed = fullscreen != set;
	fullscreen = set;
	return changed;
}

// ---- textures shared by sprites

GL11VideoDriver::Page* GL11VideoDriver::NewPage()
{
	auto page = std::make_unique<Page>();
	page->texture = NewTexture(PAGE, PAGE);
	pages.push_back(std::move(page));
	return pages.back().get();
}

bool GL11VideoDriver::FindRoom(Page& page, int w, int h, Place& place)
{
	const int rowHeight = std::min((h + 7) & ~7, PAGE);
	Page::Row* best = nullptr;
	for (auto& row : page.rows) {
		// not much lower ones, they would waste the row
		if (row.h >= h && row.h <= rowHeight + rowHeight / 4 + 8 && row.used + w <= PAGE && (!best || row.h < best->h)) best = &row;
	}
	if (!best) {
		if (page.bottom + rowHeight > PAGE) return false;
		page.rows.push_back({ page.bottom, rowHeight, 0 });
		page.bottom += rowHeight;
		best = &page.rows.back();
	}
	place.page = &page;
	place.x = best->used;
	place.y = best->y;
	best->used += w;
	return true;
}

GL11VideoDriver::Place GL11VideoDriver::FindPlace(int w, int h, uint64_t key)
{
	Place place;
	// the newest pages have the most room
	for (auto it = pages.rbegin(); it != pages.rend() && it != pages.rbegin() + 4; ++it) {
		if (FindRoom(**it, w, h, place)) {
			place.page->keys.push_back(key);
			return place;
		}
	}

	Page* page = nullptr;
	if (pages.size() >= maxPages) {
		// empty the one that wasn't used for the longest time; those of the last
		// two frames may still be needed
		auto oldest = std::min_element(pages.begin(), pages.end(), [](const std::unique_ptr<Page>& a, const std::unique_ptr<Page>& b) {
			return a->lastFrame < b->lastFrame;
		});
		if ((*oldest)->lastFrame + 1 < frame) {
			for (uint64_t k : (*oldest)->keys) cache.erase(k);
			(*oldest)->keys.clear();
			(*oldest)->rows.clear();
			(*oldest)->bottom = 0;
			std::rotate(oldest, oldest + 1, pages.end());
			page = pages.back().get();
		}
	}
	if (!page) page = NewPage();
	FindRoom(*page, w, h, place);
	page->keys.push_back(key);
	return place;
}

GL11VideoDriver::Place GL11VideoDriver::FindTempPlace(int w, int h)
{
	Place place;
	if (tempPage && tempPage->lastFrame == frame && FindRoom(*tempPage, w, h, place)) return place;

	tempPage = nullptr;
	for (auto& page : tempPages) {
		if (page->lastFrame + 1 < frame) tempPage = page.get();
	}
	if (!tempPage) {
		tempPages.push_back(std::make_unique<Page>());
		tempPage = tempPages.back().get();
		tempPage->texture = NewTexture(PAGE, PAGE);
	}
	tempPage->rows.clear();
	tempPage->bottom = 0;
	tempPage->lastFrame = frame;
	FindRoom(*tempPage, w, h, place);
	return place;
}

void GL11VideoDriver::Upload(const Place& place, int w, int h, const Color* px)
{
	gl.BindTexture(GL_TEXTURE_2D, place.page->texture);
	gl.TexSubImage2D(GL_TEXTURE_2D, 0, place.x, place.y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	statPixels += w * h;
}

// ---- sprites

static inline void ShadeColor(Color& c, BlitFlags shade, const Color& tint)
{
	if (c.a == 0) {
		// some ways of blending don't look at alpha
		c = Color(0, 0, 0, 0);
		return;
	}
	if (shade & (BlitFlags::GREY | BlitFlags::SEPIA)) {
		if (shade & BlitFlags::COLOR_MOD) ShaderTint(tint, c);
		if (shade & BlitFlags::GREY) {
			ShaderGreyscale(c);
		} else {
			ShaderSepia(c);
		}
	}
	if (shade & BlitFlags::SRC) {
		c.r = c.r * c.r / 255;
		c.g = c.g * c.g / 255;
		c.b = c.b * c.b / 255;
	}
}

// writes a part of the sprite as plain colors
static void GetColors(const SDLSurfaceSprite2D* spr, const Region& r, BlitFlags shade, const Color& tint, Color* out)
{
	const PixelFormat& fmt = spr->Format();
	const uint8_t* px = static_cast<const uint8_t*>(spr->LockSprite());
	const int pitch = spr->GetSurface()->pitch;

	if (fmt.Bpp == 1) {
		Color colors[256];
		const Color* pal = fmt.palette->ColorData();
		for (int i = 0; i < 256; ++i) {
			colors[i] = pal[i];
			if (fmt.HasColorKey && colorkey_t(i) == fmt.ColorKey) colors[i].a = 0;
			ShadeColor(colors[i], shade, tint);
		}
		for (int y = 0; y < r.h; ++y) {
			const uint8_t* s = px + (r.y + y) * pitch + r.x;
			for (int x = 0; x < r.w; ++x) *out++ = colors[s[x]];
		}
	} else if (IsPlain32(spr->GetSurface()->format)) {
		const SDL_PixelFormat* sf = spr->GetSurface()->format;
		const uint32_t rgb = sf->Rmask | sf->Gmask | sf->Bmask;
		for (int y = 0; y < r.h; ++y) {
			const uint32_t* s = reinterpret_cast<const uint32_t*>(px + (r.y + y) * pitch) + r.x;
			for (int x = 0; x < r.w; ++x) {
				const uint32_t p = s[x];
				Color c(uint8_t(p >> sf->Rshift), uint8_t(p >> sf->Gshift), uint8_t(p >> sf->Bshift), 255);
				if (sf->Amask) {
					c.a = uint8_t(p >> sf->Ashift);
				} else if (fmt.HasColorKey && (p & rgb) == (fmt.ColorKey & rgb)) {
					c.a = 0;
				}
				ShadeColor(c, shade, tint);
				*out++ = c;
			}
		}
	} else {
		Sprite2D::Iterator it(const_cast<uint8_t*>(px), pitch, fmt, IPixelIterator::Forward, IPixelIterator::Forward, r);
		for (int i = r.w * r.h; i > 0; --i, ++it) {
			Color c = it.ReadRGBA();
			ShadeColor(c, shade, tint);
			*out++ = c;
		}
	}
	SDL_UnlockSurface(spr->GetSurface());
}

Holder<Sprite2D> GL11VideoDriver::CreateSprite(const Region& rgn, void* pixels, const PixelFormat& fmt)
{
	// the color order of the buffers, so that the software driver can copy
	PixelFormat native = fmt;
	if (format && pixels && FastToDisplayOrder(static_cast<uint32_t*>(pixels), rgn.w * rgn.h, native, format->format)) {
		return SDLVideoDriver::CreateSprite(rgn, pixels, native);
	}
	return SDLVideoDriver::CreateSprite(rgn, pixels, fmt);
}

static GLBlend BlendFor(BlitFlags flags)
{
	if (flags & BlitFlags::ADD) return GLBlend::Add;
	if (flags & BlitFlags::MOD) return GLBlend::Mod;
	if (flags & BlitFlags::ONE_MINUS_DST) return GLBlend::OneMinusDst;
	if (flags & BlitFlags::DST) return GLBlend::Dst;
	if (flags & BlitFlags::SRC) return GLBlend::Src;
	if (flags & (BlitFlags::BLENDED | BlitFlags::HALFTRANS)) return GLBlend::Alpha;
	return GLBlend::Opaque;
}

void GL11VideoDriver::BlitSpriteNativeClipped(const sprite_t* spr, const Region& src, const Region& dst, BlitFlags flags, const SDL_Color* tintColor)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) {
		touched = dst;
		SDL12VideoDriver::BlitSpriteNativeClipped(spr, src, dst, flags, tintColor);
		touched = Region();
		return;
	}

	const Color tint = tintColor ? reinterpret_cast<const Color&>(*tintColor) : ColorWhite;
	++statSprites;

	GLQuad quad;
	quad.blend = BlendFor(flags);
	quad.color = ColorWhite;
	if (flags & BlitFlags::ALPHA_MOD) quad.color.a = tint.a;
	if (flags & BlitFlags::HALFTRANS) quad.color.a /= 2;

	// only tells which pixels are empty
	if (quad.blend == GLBlend::Mod) quad.color.a = 255;

	// what has to be done to the pixels, and what the hardware can do
	BlitFlags shade = flags & (BlitFlags::GREY | BlitFlags::SEPIA);
	if (shade & BlitFlags::GREY) shade = BlitFlags::GREY;
	if (flags & BlitFlags::COLOR_MOD) {
		if (shade) {
			shade |= BlitFlags::COLOR_MOD;
		} else {
			quad.color.r = tint.r;
			quad.color.g = tint.g;
			quad.color.b = tint.b;
		}
	}
	if (quad.blend == GLBlend::Src) {
		shade |= BlitFlags::SRC;
		quad.color.r = quad.color.r * quad.color.r / 255;
		quad.color.g = quad.color.g * quad.color.g / 255;
		quad.color.b = quad.color.b * quad.color.b / 255;
	}

	const bool mirrorX = bool(flags & BlitFlags::MIRRORX);
	const bool mirrorY = bool(flags & BlitFlags::MIRRORY);

	// behind a wall?
	const StencilInfo stencil = CurrentStencil(flags, dst);
	if (stencil.surf) {
		const uint32_t mask = stencil.mask;
		const Region inside = stencil.clip.Intersect(Region(0, 0, stencil.surf->w, stencil.surf->h));
		const auto row = [&stencil](int y) {
			return reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(stencil.surf->pixels) + y * stencil.surf->pitch);
		};
		bool any = false;
		for (int y = inside.y; y < inside.y + inside.h && !any; ++y) {
			const uint32_t* s = row(y) + inside.x;
			uint32_t all = 0;
			for (int x = 0; x < inside.w; ++x) all |= s[x];
			any = (all & mask) != 0;
		}
		if (any) {
			// put the picture together here
			if (quad.blend == GLBlend::Opaque) quad.blend = GLBlend::Alpha;
			const Color color = quad.color;
			if (quad.blend == GLBlend::Mod) quad.color = ColorWhite; // the tint has to come before the wall
			for (int top = 0; top < dst.h; top += PAGE) {
				for (int left = 0; left < dst.w; left += PAGE) {
					const int w = std::min(PAGE, dst.w - left);
					const int h = std::min(PAGE, dst.h - top);
					const Region part(mirrorX ? src.x + src.w - left - w : src.x + left, mirrorY ? src.y + src.h - top - h : src.y + top, w, h);
					scratch.resize(w * h * 2);
					Color* in = scratch.data();
					Color* out = in + w * h;
					GetColors(spr, part, shade, tint, in);
					bool visible = false;
					for (int y = 0; y < h; ++y) {
						const Color* s = in + (mirrorY ? h - 1 - y : y) * w + (mirrorX ? w - 1 : 0);
						const int sy = stencil.clip.y + top + y;
						const bool rowInside = sy >= inside.y && sy < inside.y + inside.h;
						const uint32_t* m = rowInside ? row(sy) : nullptr;
						for (int x = 0; x < w; ++x, s += mirrorX ? -1 : 1) {
							Color c = *s;
							if (quad.blend == GLBlend::Mod && c.a) {
								c.r = c.r * color.r / 255;
								c.g = c.g * color.g / 255;
								c.b = c.b * color.b / 255;
							}
							const int sx = stencil.clip.x + left + x;
							const unsigned wall = m && sx >= inside.x && sx < inside.x + inside.w ? uint8_t((m[sx] & mask) >> stencil.shift) : 0;
							if (wall && c.a) {
								if (quad.blend == GLBlend::Mod) {
									// white changes nothing
									c.r = 255 - (255 - c.r) * (255 - wall) / 255;
									c.g = 255 - (255 - c.g) * (255 - wall) / 255;
									c.b = 255 - (255 - c.b) * (255 - wall) / 255;
								} else {
									c.a = c.a * (255 - wall) / 255;
								}
								if (quad.blend != GLBlend::Alpha && quad.blend != GLBlend::Add && quad.blend != GLBlend::Mod) {
									c.r = c.r * (255 - wall) / 255;
									c.g = c.g * (255 - wall) / 255;
									c.b = c.b * (255 - wall) / 255;
								}
							}
							visible = visible || c.a;
							*out++ = c;
						}
					}
					if (!visible) continue;
					++statTemp;
					const Place place = FindTempPlace(w, h);
					Upload(place, w, h, in + w * h);
					quad.texture = place.page->texture;
					quad.x0 = dst.x + left;
					quad.y0 = dst.y + top;
					quad.x1 = quad.x0 + w;
					quad.y1 = quad.y0 + h;
					quad.u0 = place.x / float(PAGE);
					quad.v0 = place.y / float(PAGE);
					quad.u1 = (place.x + w) / float(PAGE);
					quad.v1 = (place.y + h) / float(PAGE);
					layer->quads.push_back(quad);
				}
			}
			return;
		}
	}

	// find the prepared sprite
	Hasher hasher;
	hasher.Feed(uint32_t(shade));
	if (shade & BlitFlags::COLOR_MOD) hasher.Feed(tint.Packed());
	if (spr->Format().Bpp == 1) hasher.Feed(spr->GetPalette()->GetVersion().value);
	const uint64_t key = (uint64_t(spr->ContentId()) << 32) | hasher.GetHash().value;

	const SDL_Surface* surf = spr->GetSurface();
	auto& slot = cache[key];
	if (!slot) {
		slot = std::make_unique<Entry>();
		slot->columns = (surf->w + PAGE - 1) / PAGE;
		slot->pieces.resize(slot->columns * ((surf->h + PAGE - 1) / PAGE));
	}
	Entry& entry = *slot;
	for (const auto& piece : entry.pieces) {
		if (piece.page) piece.page->lastFrame = frame;
	}

	for (size_t i = 0; i < entry.pieces.size(); ++i) {
		const int px = int(i % entry.columns) * PAGE;
		const int py = int(i / entry.columns) * PAGE;
		const Region area(px, py, std::min(PAGE, surf->w - px), std::min(PAGE, surf->h - py));
		const Region part = area.Intersect(src);
		if (part.size.IsInvalid()) continue;

		Place& piece = entry.pieces[i];
		if (!piece.page) {
			piece = FindPlace(area.w, area.h, key);
			piece.page->lastFrame = frame;
			scratch.resize(area.w * area.h);
			GetColors(spr, area, shade, tint, scratch.data());
			Upload(piece, area.w, area.h, scratch.data());
		}

		quad.texture = piece.page->texture;
		quad.x0 = dst.x + (mirrorX ? src.x + src.w - part.x - part.w : part.x - src.x);
		quad.y0 = dst.y + (mirrorY ? src.y + src.h - part.y - part.h : part.y - src.y);
		quad.x1 = quad.x0 + part.w;
		quad.y1 = quad.y0 + part.h;
		quad.u0 = (piece.x + part.x - px) / float(PAGE);
		quad.v0 = (piece.y + part.y - py) / float(PAGE);
		quad.u1 = quad.u0 + part.w / float(PAGE);
		quad.v1 = quad.v0 + part.h / float(PAGE);
		if (mirrorX) std::swap(quad.u0, quad.u1);
		if (mirrorY) std::swap(quad.v0, quad.v1);
		layer->quads.push_back(quad);
	}
}

// ---- lines and areas; the same pixels as in SDLSurfaceDrawing.h

static GLBlend BlendForColor(const GLVideoBuffer& buf, const Color& color, BlitFlags flags)
{
	if (color.a < 0xff && ((flags & BlitFlags::BLENDED) || buf.hasAlpha)) return GLBlend::Alpha;
	if (flags & BlitFlags::MOD) return GLBlend::Mod;
	return GLBlend::Opaque;
}

void GL11VideoDriver::AddSolid(GLVideoBuffer& buf, int x, int y, int w, int h, const Color& color, GLBlend blend) const
{
	if (w <= 0 || h <= 0) return;
	GLQuad quad;
	quad.blend = blend;
	quad.color = color;
	quad.x0 = x;
	quad.y0 = y;
	quad.x1 = x + w;
	quad.y1 = y + h;
	buf.quads.push_back(quad);
}

void GL11VideoDriver::AddHLine(GLVideoBuffer& buf, Point p, int x2, const Region& clip, const Color& color, GLBlend blend) const
{
	if (x2 < p.x) std::swap(x2, p.x);
	const Region r = Region(p.x, p.y, std::max(1, x2 - p.x), 1).Intersect(clip);
	AddSolid(buf, r.x, r.y, r.w, r.h, color, blend);
}

void GL11VideoDriver::AddVLine(GLVideoBuffer& buf, Point p, int y2, const Region& clip, const Color& color, GLBlend blend) const
{
	if (y2 < p.y) std::swap(y2, p.y);
	const Region r = Region(p.x, p.y, 1, std::max(1, y2 - p.y)).Intersect(clip);
	AddSolid(buf, r.x, r.y, r.w, r.h, color, blend);
}

void GL11VideoDriver::AddLine(GLVideoBuffer& buf, const BasePoint& start, const BasePoint& end, const Region& clip, const Color& color, GLBlend blend) const
{
	if (start.y == end.y) return AddHLine(buf, Point(start.x, start.y), end.x, clip, color, blend);
	if (start.x == end.x) return AddVLine(buf, Point(start.x, start.y), end.y, clip, color, blend);

	const int dx = end.x - start.x;
	const int dy = end.y - start.y;
	const bool steep = std::abs(dy) > std::abs(dx);
	const int longLen = steep ? dy : dx;
	const int shortLen = steep ? dx : dy;
	const int slope = (shortLen * 65536) / longLen;
	const int step = longLen > 0 ? 1 : -1;
	int j = 0x8000 + ((steep ? start.x : start.y) * 65536);
	for (int i = 0; i <= std::abs(longLen); ++i, j += slope * step) {
		const int along = (steep ? start.y : start.x) + i * step;
		const Point p = steep ? Point(j >> 16, along) : Point(along, j >> 16);
		if (clip.PointInside(p)) AddSolid(buf, p.x, p.y, 1, 1, color, blend);
	}
}

void GL11VideoDriver::DrawPointImp(const BasePoint& p, const Color& color, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) return SDL12VideoDriver::DrawPointImp(p, color, flags);
	if (CurrentRenderClip().PointInside(p)) AddSolid(*layer, p.x, p.y, 1, 1, color, BlendForColor(*layer, color, flags));
}

void GL11VideoDriver::DrawPointsImp(const std::vector<BasePoint>& points, const Color& color, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) return SDL12VideoDriver::DrawPointsImp(points, color, flags);
	const Region clip = CurrentRenderClip();
	const GLBlend blend = BlendForColor(*layer, color, flags);
	for (const auto& p : points) {
		if (clip.PointInside(p)) AddSolid(*layer, p.x, p.y, 1, 1, color, blend);
	}
}

void GL11VideoDriver::DrawSDLPoints(const std::vector<SDL_Point>& points, const SDL_Color& color, BlitFlags flags)
{
	DrawPointsImp(reinterpret_cast<const std::vector<BasePoint>&>(points), reinterpret_cast<const Color&>(color), flags);
}

void GL11VideoDriver::DrawLineImp(const BasePoint& start, const BasePoint& end, const Color& color, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) return SDL12VideoDriver::DrawLineImp(start, end, color, flags);
	AddLine(*layer, start, end, CurrentRenderClip(), color, BlendForColor(*layer, color, flags));
}

void GL11VideoDriver::DrawLinesImp(const std::vector<Point>& points, const Color& color, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) return SDL12VideoDriver::DrawLinesImp(points, color, flags);
	const Region clip = CurrentRenderClip();
	const GLBlend blend = BlendForColor(*layer, color, flags);
	for (size_t i = 0; i + 1 < points.size(); i += 2) {
		AddLine(*layer, points[i], points[i + 1], clip, color, blend);
	}
}

void GL11VideoDriver::DrawPolygonImp(const Gem_Polygon* poly, const Point& origin, const Color& color, bool fill, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) return SDL12VideoDriver::DrawPolygonImp(poly, origin, color, fill, flags);
	const Region clip = CurrentRenderClip();
	const GLBlend blend = BlendForColor(*layer, color, flags);
	if (fill) {
		for (const auto& lineSegments : poly->rasterData) {
			for (const auto& segment : lineSegments) {
				AddHLine(*layer, segment.first + origin, (segment.second + origin).x, clip, color, blend);
			}
		}
	} else if (poly->Count()) {
		const Point offset = origin - poly->BBox.origin;
		for (size_t i = 0; i < poly->Count(); ++i) {
			AddLine(*layer, poly->vertices[i] + offset, poly->vertices[(i + 1) % poly->Count()] + offset, clip, color, blend);
		}
	}
}

void GL11VideoDriver::DrawRectImp(const Region& rgn, const Color& color, bool fill, BlitFlags flags)
{
	GLVideoBuffer* layer = Layer();
	if (!layer) {
		touched = ClippedDrawingRect(rgn);
		if (!touched.size.IsInvalid()) SDL12VideoDriver::DrawRectImp(rgn, color, fill, flags);
		touched = Region();
		return;
	}
	const GLBlend blend = BlendForColor(*layer, color, flags);
	if (fill) {
		const Region r = ClippedDrawingRect(rgn);
		AddSolid(*layer, r.x, r.y, r.w, r.h, color, blend);
	} else {
		const Region clip = CurrentRenderClip();
		const int right = rgn.x + rgn.w - 1;
		const int bottom = rgn.y + rgn.h - 1;
		AddHLine(*layer, rgn.origin, right, clip, color, blend);
		AddVLine(*layer, rgn.origin, bottom, clip, color, blend);
		AddHLine(*layer, Point(rgn.x, bottom), right, clip, color, blend);
		AddVLine(*layer, Point(right, rgn.y), bottom, clip, color, blend);
	}
}

// ---- buffers in buffers

void GL11VideoDriver::AddBuffer(GLVideoBuffer& dst, GLVideoBuffer& src, const Region& area, BlitFlags flags, const Color& tint)
{
	const float sx = area.w / float(src.Size().w);
	const float sy = area.h / float(src.Size().h);
	const auto put = [&](GLQuad quad) {
		quad.x0 = area.x + quad.x0 * sx;
		quad.x1 = area.x + quad.x1 * sx;
		quad.y0 = area.y + quad.y0 * sy;
		quad.y1 = area.y + quad.y1 * sy;
		dst.quads.push_back(quad);
	};

	if (src.isLayer) {
		for (const auto& quad : src.quads) put(quad);
		return;
	}

	UpdateTextures(src);
	GLQuad quad;
	quad.blend = src.hasAlpha || (flags & (BlitFlags::HALFTRANS | BlitFlags::ALPHA_MOD)) ? BlendFor(flags) : GLBlend::Opaque;
	quad.color = ColorWhite;
	if (flags & BlitFlags::COLOR_MOD) quad.color = Color(tint.r, tint.g, tint.b, 255);
	if (flags & BlitFlags::ALPHA_MOD) quad.color.a = tint.a;
	if (flags & BlitFlags::HALFTRANS) quad.color.a /= 2;
	for (const auto& tile : src.tiles) {
		quad.texture = tile.texture;
		quad.x0 = tile.area.x;
		quad.y0 = tile.area.y;
		quad.x1 = tile.area.x + tile.area.w;
		quad.y1 = tile.area.y + tile.area.h;
		quad.u1 = tile.area.w / float(tile.texSize.w);
		quad.v1 = tile.area.h / float(tile.texSize.h);
		put(quad);
	}
}

void GL11VideoDriver::BlitVideoBuffer(const VideoBufferPtr& buf, const Point& p, BlitFlags flags, Color tint)
{
	auto& src = static_cast<GLVideoBuffer&>(*buf);
	if (GLVideoBuffer* layer = Layer()) {
		AddBuffer(*layer, src, Region(src.Rect().origin + p, src.Size()), flags, tint);
	} else if (!src.isLayer) {
		SDL12VideoDriver::BlitVideoBuffer(buf, p, flags, tint);
	}
}

void GL11VideoDriver::BlitVideoBufferFully(const VideoBufferPtr& buf, BlitFlags flags, Color tint)
{
	auto& src = static_cast<GLVideoBuffer&>(*buf);
	GLVideoBuffer* dst = Target();
	if (src.isLayer) {
		dst->isLayer = true;
		dst->quads.clear();
	}
	if (dst->isLayer) {
		AddBuffer(*dst, src, Region(Point(), dst->Size()), flags, tint);
	} else {
		SDL12VideoDriver::BlitVideoBufferFully(buf, flags, tint);
	}
}

// ---- onto the screen

void GL11VideoDriver::UpdateTextures(GLVideoBuffer& buf)
{
	SDL_Surface* surf = nullptr;
	for (auto& tile : buf.tiles) {
		const Region& r = tile.changed;
		if (r.size.IsInvalid()) continue;
		if (!surf) surf = buf.Surface();

		if (!tile.texture) {
			tile.texture = NewTexture(tile.texSize.w, tile.texSize.h);
		} else {
			gl.BindTexture(GL_TEXTURE_2D, tile.texture);
		}

		const int x = r.x - tile.area.x;
		const int y = r.y - tile.area.y;
		if (surf->format->BytesPerPixel == 4) {
			gl.PixelStorei(GL_UNPACK_ROW_LENGTH, surf->pitch / 4);
			gl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, static_cast<const uint8_t*>(surf->pixels) + r.y * surf->pitch + r.x * 4);
			gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		} else {
			// 16 bit pixels in films, OpenGL 1.1 doesn't know those
			scratch.resize(r.w * r.h);
			Color* out = scratch.data();
			for (int row = 0; row < r.h; ++row) {
				const uint16_t* s = reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(surf->pixels) + (r.y + row) * surf->pitch) + r.x;
				for (int i = 0; i < r.w; ++i) {
					const unsigned c = s[i];
					const unsigned cr = (c >> 10) & 31, cg = (c >> 5) & 31, cb = c & 31;
					*out++ = Color(uint8_t(cr << 3 | cr >> 2), uint8_t(cg << 3 | cg >> 2), uint8_t(cb << 3 | cb >> 2), 255);
				}
			}
			gl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, scratch.data());
		}
		statPixels += r.w * r.h;
		tile.changed = Region();
	}
}

void GL11VideoDriver::DrawQuads(const std::vector<GLQuad>& quads, const Point& origin)
{
	if (quads.empty()) return;

	GLuint texture = 0;
	GLBlend blend = GLBlend::Opaque;
	bool open = false;
	Color color;
	const float ox = origin.x;
	const float oy = origin.y;
	gl.Disable(GL_TEXTURE_2D);
	gl.Disable(GL_BLEND);
	gl.Disable(GL_ALPHA_TEST);

	for (const auto& q : quads) {
		if (!open || q.texture != texture || q.blend != blend) {
			if (open) gl.End();
			if (q.texture != texture) {
				if (!q.texture) {
					gl.Disable(GL_TEXTURE_2D);
				} else {
					if (!texture) gl.Enable(GL_TEXTURE_2D);
					gl.BindTexture(GL_TEXTURE_2D, q.texture);
					++statBinds;
				}
				texture = q.texture;
			}
			if (q.blend != blend) {
				if (blend == GLBlend::Opaque) gl.Enable(GL_BLEND);
				if (blend == GLBlend::Mod) gl.Disable(GL_ALPHA_TEST);
				switch (q.blend) {
					case GLBlend::Opaque:
						gl.Disable(GL_BLEND);
						break;
					case GLBlend::Alpha:
						gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
						break;
					case GLBlend::Add:
						gl.BlendFunc(GL_SRC_ALPHA, GL_ONE);
						break;
					case GLBlend::Mod:
						// the empty parts of sprites would turn black
						gl.Enable(GL_ALPHA_TEST);
						gl.BlendFunc(GL_DST_COLOR, GL_ZERO);
						break;
					case GLBlend::OneMinusDst:
						gl.BlendFunc(GL_ONE_MINUS_DST_COLOR, GL_ONE);
						break;
					case GLBlend::Dst:
						gl.BlendFunc(GL_DST_COLOR, GL_ONE);
						break;
					case GLBlend::Src:
						gl.BlendFunc(GL_ONE, GL_ONE);
						break;
				}
				blend = q.blend;
			}
			gl.Begin(GL_QUADS);
			gl.Color4ub(q.color.r, q.color.g, q.color.b, q.color.a);
			color = q.color;
			open = true;
		} else if (q.color != color) {
			gl.Color4ub(q.color.r, q.color.g, q.color.b, q.color.a);
			color = q.color;
		}
		if (texture) gl.TexCoord2f(q.u0, q.v0);
		gl.Vertex2f(ox + q.x0, oy + q.y0);
		if (texture) gl.TexCoord2f(q.u1, q.v0);
		gl.Vertex2f(ox + q.x1, oy + q.y0);
		if (texture) gl.TexCoord2f(q.u1, q.v1);
		gl.Vertex2f(ox + q.x1, oy + q.y1);
		if (texture) gl.TexCoord2f(q.u0, q.v1);
		gl.Vertex2f(ox + q.x0, oy + q.y1);
	}
	gl.End();
	statQuads += quads.size();

	// a list can be shown again without being made anew, then its textures have to stay
	for (auto* list : { &pages, &tempPages }) {
		for (auto& page : *list) {
			if (page->lastFrame == frame) continue;
			const GLuint tex = page->texture;
			const bool used = std::any_of(quads.begin(), quads.end(), [tex](const GLQuad& q) { return q.texture == tex; });
			if (used) page->lastFrame = frame;
		}
	}
}

void GL11VideoDriver::RenderBuffer(GLVideoBuffer& buf, const Point& origin)
{
	if (buf.isLayer) {
		DrawQuads(buf.quads, origin);
		return;
	}
	// a layer of its own that only has this buffer
	static std::vector<GLQuad> list;
	list.clear();
	UpdateTextures(buf);
	GLQuad quad;
	quad.blend = buf.hasAlpha ? GLBlend::Alpha : GLBlend::Opaque;
	quad.color = ColorWhite;
	for (const auto& tile : buf.tiles) {
		quad.texture = tile.texture;
		quad.x0 = tile.area.x;
		quad.y0 = tile.area.y;
		quad.x1 = tile.area.x + tile.area.w;
		quad.y1 = tile.area.y + tile.area.h;
		quad.u1 = tile.area.w / float(tile.texSize.w);
		quad.v1 = tile.area.h / float(tile.texSize.h);
		list.push_back(quad);
	}
	DrawQuads(list, origin);
}

static double Now()
{
	using namespace std::chrono;
	return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void GL11VideoDriver::Wait(uint32_t ms)
{
	const double start = Now();
	SDL12VideoDriver::Wait(ms);
	timeWaiting += Now() - start;
}

void GL11VideoDriver::SwapBuffers(VideoBuffers& bufs)
{
	const double start = Now();
	gl.Clear(GL_COLOR_BUFFER_BIT);
	for (const auto* buf : bufs) buf->RenderOnDisplay(disp);
	const double drawn = Now();
	SDL_GL_SwapBuffers();
	const double end = Now();
	timeDrawing += drawn - start;
	timeSwapping += end - drawn;
	++frame;

	if (stats && ++statFrames == 100) {
		const GLenum err = gl.GetError();
		Log(MESSAGE, "OpenGL Driver", "per frame: {} quads, {} texture changes, {} sprites, {} at walls, {} pixels copied; {} + {} pages, {} sprites kept, error {:#x}",
		    statQuads / 100, statBinds / 100, statSprites / 100, statTemp / 100, statPixels / 100, pages.size(), tempPages.size(), cache.size(), err);
		Log(MESSAGE, "OpenGL Driver", "ms per frame: {:.1f} in all, {:.1f} drawing, {:.1f} swapping, {:.1f} waiting, the rest is the game", (end - timeAll) / 100, timeDrawing / 100, timeSwapping / 100, timeWaiting / 100);
		statQuads = statBinds = statSprites = statTemp = statPixels = statFrames = 0;
		timeDrawing = timeSwapping = timeWaiting = 0;
		timeAll = end;
	}
}

Holder<Sprite2D> GL11VideoDriver::GetScreenshot(Region r, const VideoBufferPtr& buf)
{
	const int w = r.w ? r.w : screenSize.w;
	const int h = r.h ? r.h : screenSize.h;
	static const PixelFormat fmt(3, 0x00ff0000, 0x0000ff00, 0x000000ff, 0);
	auto* screenshot = new SDLSurfaceSprite2D(Region(0, 0, w, h), fmt);
	SDL_Surface* out = screenshot->GetSurface();

	auto* source = static_cast<GLVideoBuffer*>(buf.get());
	if (source && !source->isLayer) {
		SDL_Rect area = RectFromRegion(r);
		SDL_BlitSurface(source->Surface(), (r.w && r.h) ? &area : nullptr, out, nullptr);
		return Holder<Sprite2D>(screenshot);
	}

	if (source) {
		// the next frame starts with an empty screen anyway
		gl.Clear(GL_COLOR_BUFFER_BIT);
		RenderBuffer(*source, Point());
		gl.ReadBuffer(GL_BACK);
	} else {
		gl.ReadBuffer(GL_FRONT);
	}
	std::vector<Color> px(w * h);
	gl.ReadPixels(r.x, screenSize.h - r.y - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
	SDL_Surface* flipped = SDL_CreateRGBSurfaceFrom(px.data(), w, h, 32, w * 4, RMASK, GMASK, BMASK, 0);
	for (int y = 0; y < h; ++y) {
		SDL_Rect from = RectFromRegion(Region(0, h - 1 - y, w, 1));
		SDL_Rect to = RectFromRegion(Region(0, y, w, 1));
		SDL_BlitSurface(flipped, &from, out, &to);
	}
	SDL_FreeSurface(flipped);
	return Holder<Sprite2D>(screenshot);
}

}
