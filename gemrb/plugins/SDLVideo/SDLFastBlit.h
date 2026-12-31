// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Direct versions of the software blitters for the common pixel formats.
//
// The general code in SDLPixelIterator.h does several virtual calls and integer
// divisions for each pixel. Here all decisions are made once per blit. Every
// function returns false if it can't handle the formats, then the general code
// has to be used. The results are the same.

#ifndef SDL_FAST_BLIT_H
#define SDL_FAST_BLIT_H

#include "SDLPixelIterator.h"

#include <vector>

namespace GemRB {

// only tests change this, to compare with the general code
static bool useFastBlit = true;

inline bool IsPlain32(const SDL_PixelFormat* fmt)
{
	return fmt->BytesPerPixel == 4 && fmt->Rloss == 0 && fmt->Gloss == 0 && fmt->Bloss == 0 && (fmt->Amask == 0 || fmt->Aloss == 0);
}

#ifdef __GNUC__
inline void FastPrefetchRead(const void* p)
{
	__builtin_prefetch(p, 0);
}
inline void FastPrefetchWrite(const void* p)
{
	__builtin_prefetch(p, 1);
}
#else
inline void FastPrefetchRead(const void*) {}
inline void FastPrefetchWrite(const void*) {}
#endif

inline unsigned FastDiv255(unsigned x)
{
	return (x + 1 + (x >> 8)) >> 8;
}

// walks over a clipped, possibly mirrored part of a surface
template<typename PIXEL>
struct RawCursor {
	uint8_t* p;
	int x = 0;
	int y = 0;
	int w;
	int h;
	int step; // in bytes
	int rowStep;
	bool mirrorX;
	bool mirrorY;

	RawCursor(const SDL_Surface* surf, const Region& clip, bool mx, bool my)
		: p(static_cast<uint8_t*>(surf->pixels) + clip.y * surf->pitch + clip.x * int(sizeof(PIXEL))),
		  w(clip.w),
		  h(clip.h),
		  step(mx ? -int(sizeof(PIXEL)) : int(sizeof(PIXEL))),
		  rowStep(my ? -int(surf->pitch) : int(surf->pitch)),
		  mirrorX(mx),
		  mirrorY(my)
	{
		if (mx) p += (clip.w - 1) * int(sizeof(PIXEL));
		if (my) p += (clip.h - 1) * int(surf->pitch);
	}

	static RawCursor end(const RawCursor& beg)
	{
		RawCursor it(beg);
		it.p += it.h * it.rowStep;
		it.y = it.h;
		return it;
	}

	bool operator!=(const RawCursor& rhs) const { return p != rhs.p; }
	PIXEL& operator*() const { return *reinterpret_cast<PIXEL*>(p); }

	void Advance(int count)
	{
		x += count;
		p += count * step;
		while (x >= w) {
			x -= w;
			++y;
			p += rowStep - w * step;
		}
	}

	Point Position() const
	{
		return Point(mirrorX ? w - 1 - x : x, mirrorY ? h - 1 + y : y);
	}
};

struct NoCover {
	uint8_t operator*() const { return 0; }
	void Advance(int) const {}
};

template<typename PIXEL>
struct RawCover : RawCursor<PIXEL> {
	uint32_t mask;
	uint8_t shift;

	RawCover(const SDL_Surface* surf, const Region& clip, bool mx, bool my, uint32_t mask, uint8_t shift)
		: RawCursor<PIXEL>(surf, clip, mx, my), mask(mask), shift(shift) {}

	uint8_t operator*() const { return (*reinterpret_cast<const PIXEL*>(this->p) & mask) >> shift; }
};

// where the stencil for a blit is
struct StencilInfo {
	SDL_Surface* surf = nullptr;
	Region clip;
	uint32_t mask = 0;
	uint8_t shift = 0;
};

// the stencil for the general code
inline IAlphaIterator* NewStencilIterator(BlitFlags flags, const StencilInfo& stencil)
{
	struct SurfaceAlphaIterator : RGBAChannelIterator {
		SDLPixelIteratorWrapper wrap;

		SurfaceAlphaIterator(SDL_Surface* surface, const Region& clip, Uint32 mask, Uint8 shift,
				     IPixelIterator::Direction x, IPixelIterator::Direction y)
			: RGBAChannelIterator(wrap.it, mask, shift), wrap(MakeSDLPixelIterator(surface, x, y, clip)) {}
	};

	if (!stencil.surf) return nullptr;

	IPixelIterator::Direction xdir = (flags & BlitFlags::MIRRORX) ? IPixelIterator::Reverse : IPixelIterator::Forward;
	IPixelIterator::Direction ydir = (flags & BlitFlags::MIRRORY) ? IPixelIterator::Reverse : IPixelIterator::Forward;
	return new SurfaceAlphaIterator(stencil.surf, stencil.clip, stencil.mask, stencil.shift, xdir, ydir);
}

using BlendFunc = void (*)(const Color& src, Color& dst);

struct FastBlitJob {
	const SDL_Surface* src;
	Region srect;
	SDL_Surface* dst;
	Region drect;
	bool mirrorX;
	bool mirrorY;
	StencilInfo stencil;
	Color tint;
	unsigned int shift;
	BlendFunc blend;
};

template<SHADER SHADE>
inline void FastShade(Color& c, const Color tint, unsigned int shift)
{
	if (SHADE == SHADER::NONE) return;

	c.r = (tint.r * c.r) >> shift;
	c.g = (tint.g * c.g) >> shift;
	c.b = (tint.b * c.b) >> shift;
	if (SHADE == SHADER::GREYSCALE) {
		c.r = c.g = c.b = uint8_t(c.r + c.g + c.b);
	} else if (SHADE == SHADER::SEPIA) {
		uint8_t avg = c.r + c.g + c.b;
		c.r = avg + 21;
		c.g = avg;
		c.b = avg < 32 ? 0 : avg - 32;
	}
}

// NORMAL: ordinary alpha blending, otherwise job.blend is called
template<typename SRC, typename MASK, SHADER SHADE, bool NORMAL>
void FastBlitLoop(const FastBlitJob& job)
{
	const SDL_PixelFormat* sf = job.src->format;
	const SDL_PixelFormat* df = job.dst->format;
	const unsigned rs = df->Rshift;
	const unsigned gs = df->Gshift;
	const unsigned bs = df->Bshift;
	const unsigned as = df->Ashift;
	const uint32_t amask = df->Amask;
	const unsigned srs = sf->Rshift;
	const unsigned sgs = sf->Gshift;
	const unsigned sbs = sf->Bshift;
	const unsigned sas = sf->Ashift;
	const uint32_t samask = sf->Amask;
	const bool hasKey = job.src->flags & SDL_SRCCOLORKEY;
	const uint32_t key = sf->colorkey;
	const Color tint = job.tint;
	const unsigned int shift = job.shift;
	const BlendFunc blend = job.blend;
	const bool paletted = sizeof(SRC) == 1;
	const bool masked = !std::is_void<MASK>::value;
	using MASKPX = std::conditional_t<std::is_void<MASK>::value, uint8_t, MASK>;

	// shaded palette, in the form of colors and of finished opaque pixels
	Color colors[paletted ? 256 : 1];
	uint32_t pixels[paletted ? 256 : 1];
	if (paletted) {
		const SDL_Palette* pal = sf->palette;
		int used = pal->ncolors < 256 ? pal->ncolors : 256;
		const Color* pc = reinterpret_cast<const Color*>(pal->colors);
		for (int i = 0; i < 256; ++i) {
			Color c = i < used ? pc[i] : Color(0, 0, 0, 0);
			if (hasKey && uint32_t(i) == key) c.a = 0;
			FastShade<SHADE>(c, tint, shift);
			colors[i] = c;
			pixels[i] = (uint32_t(c.r) << rs) | (uint32_t(c.g) << gs) | (uint32_t(c.b) << bs) | ((uint32_t(0xff) << as) & amask);
		}
	}

	const uint8_t* srow = static_cast<const uint8_t*>(job.src->pixels) + job.srect.y * job.src->pitch;
	const int spitch = job.mirrorY ? -int(job.src->pitch) : int(job.src->pitch);
	if (job.mirrorY) srow += (job.srect.h - 1) * int(job.src->pitch);
	const int sstep = job.mirrorX ? -1 : 1;
	const int sx = job.mirrorX ? job.srect.x + job.srect.w - 1 : job.srect.x;

	uint8_t* drow = static_cast<uint8_t*>(job.dst->pixels) + job.drect.y * job.dst->pitch;

	const uint8_t* mrow = nullptr;
	int mpitch = 0;
	int mx = 0;
	const uint32_t mmask = job.stencil.mask;
	const unsigned mshift = job.stencil.shift;
	if (masked) {
		const Region& clip = job.stencil.clip;
		mrow = static_cast<const uint8_t*>(job.stencil.surf->pixels) + clip.y * job.stencil.surf->pitch;
		mpitch = job.mirrorY ? -int(job.stencil.surf->pitch) : int(job.stencil.surf->pitch);
		if (job.mirrorY) mrow += (clip.h - 1) * int(job.stencil.surf->pitch);
		mx = job.mirrorX ? clip.x + clip.w - 1 : clip.x;
	}

	const bool blocks = NORMAL && SHADE == SHADER::NONE && !paletted && !masked && samask && sstep == 1;
	const bool sameOrder = sf->Rmask == df->Rmask && sf->Gmask == df->Gmask && sf->Bmask == df->Bmask;
	const uint32_t rgb = df->Rmask | df->Gmask | df->Bmask;

	const int w = job.drect.w;
	for (int y = job.drect.h; y > 0; --y) {
		const SRC* s = reinterpret_cast<const SRC*>(srow) + sx;
		uint32_t* d = reinterpret_cast<uint32_t*>(drow) + job.drect.x;
		uint32_t* const dend = d + w;
		const MASKPX* m = reinterpret_cast<const MASKPX*>(mrow) + mx;

		for (; d != dend; ++d, s += sstep, m += masked ? sstep : 0) {
			// plain windows and texts: skip empty stretches, copy opaque ones
			while (blocks && dend - d >= 8) {
				const uint32_t p0 = s[0], p1 = s[1], p2 = s[2], p3 = s[3], p4 = s[4], p5 = s[5], p6 = s[6], p7 = s[7];
				FastPrefetchRead(s + 64);
				if ((p0 | p1 | p2 | p3 | p4 | p5 | p6 | p7) & samask) {
					if ((p0 & p1 & p2 & p3 & p4 & p5 & p6 & p7 & samask) != samask) break;
					if (!sameOrder) break;
					FastPrefetchWrite(d + 64);
					d[0] = (p0 & rgb) | amask;
					d[1] = (p1 & rgb) | amask;
					d[2] = (p2 & rgb) | amask;
					d[3] = (p3 & rgb) | amask;
					d[4] = (p4 & rgb) | amask;
					d[5] = (p5 & rgb) | amask;
					d[6] = (p6 & rgb) | amask;
					d[7] = (p7 & rgb) | amask;
				}
				s += 8;
				d += 8;
			}
			if (blocks && d == dend) break;
			const uint32_t sp = *s;
			Color c;
			if (paletted) {
				c.a = colors[sp & 0xff].a;
			} else if (samask) {
				c.a = (sp & samask) >> sas;
			} else {
				c.a = (hasKey && sp == key) ? 0 : 255;
			}
			if (c.a == 0) continue;

			if (masked) {
				const unsigned mv = uint8_t((*m & mmask) >> mshift);
				if (mv) {
					c.a = c.a * (255 - mv) / 255;
					if (c.a == 0) continue;
				}
			}

			if (paletted) {
				if (NORMAL && c.a == 255) {
					*d = pixels[sp & 0xff];
					continue;
				}
				c.r = colors[sp & 0xff].r;
				c.g = colors[sp & 0xff].g;
				c.b = colors[sp & 0xff].b;
			} else {
				c.r = sp >> srs;
				c.g = sp >> sgs;
				c.b = sp >> sbs;
				FastShade<SHADE>(c, tint, shift);
				if (NORMAL && c.a == 255) {
					*d = (uint32_t(c.r) << rs) | (uint32_t(c.g) << gs) | (uint32_t(c.b) << bs) | ((uint32_t(0xff) << as) & amask);
					continue;
				}
			}

			const uint32_t dp = *d;
			if (NORMAL) {
				const unsigned a = c.a;
				const unsigned ia = 255 - a;
				const uint8_t r = FastDiv255(a * c.r) + FastDiv255(ia * ((dp >> rs) & 0xff));
				const uint8_t g = FastDiv255(a * c.g) + FastDiv255(ia * ((dp >> gs) & 0xff));
				const uint8_t b = FastDiv255(a * c.b) + FastDiv255(ia * ((dp >> bs) & 0xff));
				uint32_t out = (uint32_t(r) << rs) | (uint32_t(g) << gs) | (uint32_t(b) << bs);
				if (amask) out |= uint32_t(uint8_t(a + FastDiv255(ia * ((dp >> as) & 0xff)))) << as;
				*d = out;
			} else {
				Color dc(uint8_t(dp >> rs), uint8_t(dp >> gs), uint8_t(dp >> bs), amask ? uint8_t(dp >> as) : 255);
				blend(c, dc);
				*d = (uint32_t(dc.r) << rs) | (uint32_t(dc.g) << gs) | (uint32_t(dc.b) << bs) | ((uint32_t(dc.a) << as) & amask);
			}
		}
		srow += spitch;
		drow += job.dst->pitch;
		if (masked) mrow += mpitch;
	}
}

template<SHADER SHADE, bool NORMAL>
void FastBlitFormat(const FastBlitJob& job)
{
	const bool pal = job.src->format->BytesPerPixel == 1;
	if (!job.stencil.surf) {
		pal ? FastBlitLoop<uint8_t, void, SHADE, NORMAL>(job) : FastBlitLoop<uint32_t, void, SHADE, NORMAL>(job);
	} else if (job.stencil.surf->format->BytesPerPixel == 1) {
		pal ? FastBlitLoop<uint8_t, uint8_t, SHADE, NORMAL>(job) : FastBlitLoop<uint32_t, uint8_t, SHADE, NORMAL>(job);
	} else {
		pal ? FastBlitLoop<uint8_t, uint32_t, SHADE, NORMAL>(job) : FastBlitLoop<uint32_t, uint32_t, SHADE, NORMAL>(job);
	}
}

// stands in for BlitWithPipeline; tint must already include the halftrans alpha
inline bool FastBlit(FastBlitJob& job, SHADER shade, bool tinted)
{
	if (!useFastBlit) return false;
	if (job.srect.size != job.drect.size || !IsPlain32(job.dst->format)) return false;
	const SDL_PixelFormat* sf = job.src->format;
	if (sf->BytesPerPixel == 1 ? sf->palette == nullptr : !IsPlain32(sf)) return false;
	if (job.stencil.surf) {
		const int bpp = job.stencil.surf->format->BytesPerPixel;
		if ((bpp != 1 && bpp != 4) || job.stencil.clip.size != job.drect.size) return false;
	}
	if (job.drect.w <= 0 || job.drect.h <= 0) return true;

	const bool normal = job.blend == static_cast<BlendFunc>(ShaderBlend<true>);
	job.shift = tinted ? 8 : 0;
	if (!tinted) job.tint = Color(1, 1, 1, 0xff);
	switch (shade) {
		case SHADER::GREYSCALE:
			job.shift += 2;
			normal ? FastBlitFormat<SHADER::GREYSCALE, true>(job) : FastBlitFormat<SHADER::GREYSCALE, false>(job);
			break;
		case SHADER::SEPIA:
			job.shift += 2;
			normal ? FastBlitFormat<SHADER::SEPIA, true>(job) : FastBlitFormat<SHADER::SEPIA, false>(job);
			break;
		default:
			if (tinted) {
				normal ? FastBlitFormat<SHADER::TINT, true>(job) : FastBlitFormat<SHADER::TINT, false>(job);
			} else {
				normal ? FastBlitFormat<SHADER::NONE, true>(job) : FastBlitFormat<SHADER::NONE, false>(job);
			}
			break;
	}
	return true;
}

// stands in for ColorFill with OneMinusSrcA<false, false> (BLEND), TintDst<false>
// (TINT) or SrcRGBA<false> (NONE)
template<SHADER SHADE>
bool FastFill(SDL_Surface* dst, const Region& r, const Color& color)
{
	const SDL_PixelFormat* df = dst->format;
	if (!useFastBlit || !IsPlain32(df)) return false;

	const unsigned rs = df->Rshift;
	const unsigned gs = df->Gshift;
	const unsigned bs = df->Bshift;
	const uint32_t amask = df->Amask;
	const Color c = color;
	const uint32_t solid = (uint32_t(c.r) << rs) | (uint32_t(c.g) << gs) | (uint32_t(c.b) << bs) | ((uint32_t(c.a) << df->Ashift) & amask);
	const unsigned ia = 255 - c.a;
	const unsigned pr = FastDiv255(c.a * c.r);
	const unsigned pg = FastDiv255(c.a * c.g);
	const unsigned pb = FastDiv255(c.a * c.b);

	// for large areas each channel's results come from a table
	const bool table = SHADE != SHADER::NONE && r.w * r.h > 2000;
	uint32_t tr[256], tg[256], tb[256];
	for (unsigned i = 0; table && i < 256; ++i) {
		if (SHADE == SHADER::TINT) {
			tr[i] = uint32_t(uint8_t((c.r * i) >> 8)) << rs;
			tg[i] = uint32_t(uint8_t((c.g * i) >> 8)) << gs;
			tb[i] = uint32_t(uint8_t((c.b * i) >> 8)) << bs;
		} else {
			tr[i] = uint32_t(uint8_t(pr + FastDiv255(ia * i))) << rs;
			tg[i] = uint32_t(uint8_t(pg + FastDiv255(ia * i))) << gs;
			tb[i] = uint32_t(uint8_t(pb + FastDiv255(ia * i))) << bs;
		}
	}

	// neighbouring pixels are often the same, especially in empty buffers
	uint32_t last = 0;
	uint32_t lastOut = 0;
	bool haveLast = false;

	uint8_t* row = static_cast<uint8_t*>(dst->pixels) + r.y * dst->pitch;
	for (int y = 0; y < r.h; ++y, row += dst->pitch) {
		uint32_t* d = reinterpret_cast<uint32_t*>(row) + r.x;
		uint32_t* const end = d + (r.w > 0 ? r.w : 0);
		for (; table && end - d >= 4; d += 4) {
			FastPrefetchWrite(d + 64);
			for (int i = 0; i < 4; ++i) {
				const uint32_t dp = d[i];
				if (dp != last || !haveLast) {
					last = dp;
					haveLast = true;
					lastOut = tr[(dp >> rs) & 0xff] | tg[(dp >> gs) & 0xff] | tb[(dp >> bs) & 0xff] | (dp & amask);
				}
				d[i] = lastOut;
			}
		}
		for (; d != end; ++d) {
			if (SHADE == SHADER::NONE) {
				*d = solid;
				continue;
			}
			const uint32_t dp = *d;
			if (dp == last && haveLast) {
				*d = lastOut;
				continue;
			}
			uint8_t nr, ng, nb;
			if (SHADE == SHADER::TINT) {
				nr = (c.r * ((dp >> rs) & 0xff)) >> 8;
				ng = (c.g * ((dp >> gs) & 0xff)) >> 8;
				nb = (c.b * ((dp >> bs) & 0xff)) >> 8;
			} else {
				nr = pr + FastDiv255(ia * ((dp >> rs) & 0xff));
				ng = pg + FastDiv255(ia * ((dp >> gs) & 0xff));
				nb = pb + FastDiv255(ia * ((dp >> bs) & 0xff));
			}
			last = dp;
			lastOut = (uint32_t(nr) << rs) | (uint32_t(ng) << gs) | (uint32_t(nb) << bs) | (dp & amask);
			haveLast = true;
			*d = lastOut;
		}
	}
	return true;
}

// Copies a paletted surface without any effects (map tiles mostly).
inline bool FastCopyPaletted(const SDL_Surface* src, const SDL_Rect& sr, SDL_Surface* dst, const SDL_Rect& dr)
{
	const SDL_PixelFormat* sf = src->format;
	const SDL_PixelFormat* df = dst->format;
	if (!useFastBlit || sf->BytesPerPixel != 1 || !sf->palette || !IsPlain32(df) || df->Amask || (src->flags & SDL_SRCCOLORKEY)) return false;
	if (sr.w != dr.w || sr.h != dr.h || sr.w * sr.h < 1024) return false;

	uint32_t map[256];
	const SDL_Color* colors = sf->palette->colors;
	const int used = sf->palette->ncolors < 256 ? sf->palette->ncolors : 256;
	const unsigned rs = df->Rshift;
	const unsigned gs = df->Gshift;
	const unsigned bs = df->Bshift;
	for (int i = 0; i < used; ++i) map[i] = (uint32_t(colors[i].r) << rs) | (uint32_t(colors[i].g) << gs) | (uint32_t(colors[i].b) << bs);
	for (int i = used; i < 256; ++i) map[i] = 0;

	for (int y = 0; y < sr.h; ++y) {
		const uint8_t* s = static_cast<const uint8_t*>(src->pixels) + (sr.y + y) * src->pitch + sr.x;
		uint32_t* d = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(dst->pixels) + (dr.y + y) * dst->pitch) + dr.x;
		int n = sr.w;
		for (; n >= 16; n -= 16, s += 16, d += 16) {
			FastPrefetchWrite(d + 64);
			d[0] = map[s[0]];
			d[1] = map[s[1]];
			d[2] = map[s[2]];
			d[3] = map[s[3]];
			d[4] = map[s[4]];
			d[5] = map[s[5]];
			d[6] = map[s[6]];
			d[7] = map[s[7]];
			d[8] = map[s[8]];
			d[9] = map[s[9]];
			d[10] = map[s[10]];
			d[11] = map[s[11]];
			d[12] = map[s[12]];
			d[13] = map[s[13]];
			d[14] = map[s[14]];
			d[15] = map[s[15]];
		}
		while (n-- > 0) *d++ = map[*s++];
	}
	return true;
}

// Copies between 32 bit surfaces with or without a colour key, when the source has
// no alpha. Converts the colour order if necessary.
inline bool FastCopy32(const SDL_Surface* src, const SDL_Rect& sr, SDL_Surface* dst, const SDL_Rect& dr)
{
	const SDL_PixelFormat* sf = src->format;
	const SDL_PixelFormat* df = dst->format;
	if (!useFastBlit || src == dst || !IsPlain32(sf) || !IsPlain32(df) || sf->Amask) return false;
	if (sr.w != dr.w || sr.h != dr.h) return false;

	const bool sameOrder = sf->Rmask == df->Rmask && sf->Gmask == df->Gmask && sf->Bmask == df->Bmask;
	const unsigned srs = sf->Rshift, sgs = sf->Gshift, sbs = sf->Bshift;
	const unsigned rs = df->Rshift, gs = df->Gshift, bs = df->Bshift;
	const uint32_t rgb = sf->Rmask | sf->Gmask | sf->Bmask;
	const uint32_t opaque = df->Amask;
	const bool hasKey = src->flags & SDL_SRCCOLORKEY;
	const uint32_t key = sf->colorkey & rgb;
	for (int y = 0; y < sr.h; ++y) {
		const uint32_t* s = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(src->pixels) + (sr.y + y) * src->pitch) + sr.x;
		uint32_t* d = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(dst->pixels) + (dr.y + y) * dst->pitch) + dr.x;
		int n = sr.w;
		if (!sameOrder) {
			for (; n > 0; --n, ++s, ++d) {
				const uint32_t p = *s;
				if ((n & 15) == 0) {
					FastPrefetchRead(s + 64);
					FastPrefetchWrite(d + 64);
				}
				if (hasKey && (p & rgb) == key) continue;
				*d = (((p >> srs) & 0xff) << rs) | (((p >> sgs) & 0xff) << gs) | (((p >> sbs) & 0xff) << bs) | opaque;
			}
			continue;
		}
		for (; n >= 8; n -= 8, s += 8, d += 8) {
			FastPrefetchRead(s + 64);
			FastPrefetchWrite(d + 64);
			for (int i = 0; i < 8; i += 2) {
				const uint32_t p0 = s[i] & rgb;
				const uint32_t p1 = s[i + 1] & rgb;
				if (!hasKey || p0 != key) d[i] = p0 | opaque;
				if (!hasKey || p1 != key) d[i + 1] = p1 | opaque;
			}
		}
		for (; n > 0; --n, ++s, ++d) {
			const uint32_t p0 = *s & rgb;
			if (!hasKey || p0 != key) *d = p0 | opaque;
		}
	}
	return true;
}

// Rearranges pixels without alpha to the display's colour order and adapts fmt.
// The shifts in fmt can't be relied on, often only the masks are set.
inline bool FastToDisplayOrder(uint32_t* px, int count, PixelFormat& fmt, const SDL_PixelFormat* df)
{
	if (!IsPlain32(df) || fmt.Bpp != 4 || fmt.RLE || fmt.Amask || fmt.Rmask == df->Rmask) return false;
	const auto shiftOf = [](uint32_t mask) {
		unsigned shift = 0;
		while (shift < 24 && (mask >> shift) != 0xff) shift += 8;
		return shift;
	};
	const unsigned srs = shiftOf(fmt.Rmask), sgs = shiftOf(fmt.Gmask), sbs = shiftOf(fmt.Bmask);
	if ((fmt.Rmask >> srs) != 0xff || (fmt.Gmask >> sgs) != 0xff || (fmt.Bmask >> sbs) != 0xff) return false;

	const unsigned rs = df->Rshift, gs = df->Gshift, bs = df->Bshift;
	const auto convert = [=](uint32_t p) {
		return (((p >> srs) & 0xff) << rs) | (((p >> sgs) & 0xff) << gs) | (((p >> sbs) & 0xff) << bs);
	};
	for (; count > 0; --count, ++px) *px = convert(*px);
	if (fmt.HasColorKey) fmt.ColorKey = convert(fmt.ColorKey);
	fmt.Rmask = df->Rmask;
	fmt.Gmask = df->Gmask;
	fmt.Bmask = df->Bmask;
	fmt.Rshift = rs;
	fmt.Gshift = gs;
	fmt.Bshift = bs;
	return true;
}

inline bool FastIsOpaque(const SDL_Surface* surf)
{
	const SDL_PixelFormat* sf = surf->format;
	if (!IsPlain32(sf)) return false;
	const uint32_t amask = sf->Amask;
	const uint32_t rgb = sf->Rmask | sf->Gmask | sf->Bmask;
	const bool hasKey = surf->flags & SDL_SRCCOLORKEY;
	const uint32_t key = sf->colorkey & rgb;
	if (!amask && !hasKey) return true;

	for (int y = 0; y < surf->h; ++y) {
		const uint32_t* s = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(surf->pixels) + y * surf->pitch);
		int n = surf->w;
		for (; amask && n >= 16; n -= 16, s += 16) {
			FastPrefetchRead(s + 128);
			if ((s[0] & s[1] & s[2] & s[3] & s[4] & s[5] & s[6] & s[7] & s[8] & s[9] & s[10] & s[11] & s[12] & s[13] & s[14] & s[15] & amask) != amask) return false;
		}
		for (; n > 0; --n, ++s) {
			if (amask ? (*s & amask) != amask : (*s & rgb) == key) return false;
		}
	}
	return true;
}

// Puts a buffer with alpha that is mostly empty (the HUD) over the display and
// notes in rows which lines had anything in them.
inline bool FastOverlay(const SDL_Surface* src, SDL_Surface* dst, const Point& pos, std::vector<uint8_t>& rows)
{
	const SDL_PixelFormat* sf = src->format;
	const SDL_PixelFormat* df = dst->format;
	if (!useFastBlit || !IsPlain32(sf) || !IsPlain32(df) || !sf->Amask || df->Amask || !(src->flags & SDL_SRCALPHA) || sf->alpha != 255) return false;
	if (sf->Rmask != df->Rmask || sf->Gmask != df->Gmask || sf->Bmask != df->Bmask) return false;
	if (src->pitch % 8 || (reinterpret_cast<uintptr_t>(src->pixels) & 7)) return false;
	if (pos.x < 0 || pos.y < 0 || pos.x + src->w > dst->w || pos.y + src->h > dst->h) return false;

	const uint32_t amask = sf->Amask;
	const uint64_t amask2 = (uint64_t(amask) << 32) | amask;
	const unsigned as = sf->Ashift;
	const uint32_t rgb = df->Rmask | df->Gmask | df->Bmask;
	const unsigned rs = df->Rshift;
	const unsigned gs = df->Gshift;
	const unsigned bs = df->Bshift;
	rows.assign(src->h, 0);
	for (int y = 0; y < src->h; ++y) {
		const uint32_t* s = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(src->pixels) + y * src->pitch);
		uint32_t* d = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(dst->pixels) + (pos.y + y) * dst->pitch) + pos.x;
		bool used = false;
		for (int x = 0; x < src->w; x += 2) {
			// skip empty stretches a cache line at a time
			while (x % 32 == 0 && x + 32 <= src->w) {
				const uint64_t* q = reinterpret_cast<const uint64_t*>(s + x);
				FastPrefetchRead(q + 64);
				if (q[0] | q[1] | q[2] | q[3] | q[4] | q[5] | q[6] | q[7] | q[8] | q[9] | q[10] | q[11] | q[12] | q[13] | q[14] | q[15]) {
					// or copy completely opaque ones
					const uint64_t all = q[0] & q[1] & q[2] & q[3] & q[4] & q[5] & q[6] & q[7] & q[8] & q[9] & q[10] & q[11] & q[12] & q[13] & q[14] & q[15];
					if ((all & amask2) != amask2) break;
					used = true;
					FastPrefetchWrite(d + x + 128);
					for (int i = x; i < x + 32; i += 4) {
						const uint32_t p0 = s[i], p1 = s[i + 1], p2 = s[i + 2], p3 = s[i + 3];
						d[i] = p0 & rgb;
						d[i + 1] = p1 & rgb;
						d[i + 2] = p2 & rgb;
						d[i + 3] = p3 & rgb;
					}
				}
				x += 32;
			}
			if (x >= src->w) break;
			if (*reinterpret_cast<const uint64_t*>(s + x) == 0) continue;
			used = true;
			for (int i = x; i < x + 2 && i < src->w; ++i) {
				const uint32_t sp = s[i];
				const unsigned a = (sp & amask) >> as;
				if (a == 0) continue;
				if (a == 255) {
					d[i] = sp & rgb;
					continue;
				}
				const uint32_t dp = d[i];
				const uint8_t r = ((((sp >> rs) & 0xff) - ((dp >> rs) & 0xff)) * a >> 8) + (dp >> rs);
				const uint8_t g = ((((sp >> gs) & 0xff) - ((dp >> gs) & 0xff)) * a >> 8) + (dp >> gs);
				const uint8_t b = ((((sp >> bs) & 0xff) - ((dp >> bs) & 0xff)) * a >> 8) + (dp >> bs);
				d[i] = (uint32_t(r) << rs) | (uint32_t(g) << gs) | (uint32_t(b) << bs);
			}
		}
		rows[y] = used;
	}
	return true;
}

}

#endif // SDL_FAST_BLIT_H
