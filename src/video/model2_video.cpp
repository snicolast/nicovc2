// license:BSD-3-Clause
// copyright-holders:R. Belmont, Olivier Galibert, ElSemi, Angelo Salese, Matthew Daniels
/* Port of MAME src/mame/sega/model2_v.cpp and model2rd.ipp (see MAME's file for the long notes
 * on the geometry engine, the Z-sort and the renderer). Changes from MAME:
 *  - model2_state / model2_renderer become one struct, Model2Video, with pointers to the
 *    machine's RAM instead of device members;
 *  - MAME's poly_manager is replaced by raster_polygon() below, a single-threaded convex
 *    polygon scan converter with the same pixel-centre and rounding rules (poly.h, BSD-3);
 *  - fatalerror()/logerror() count in `errors`; save states, the debugger command and the
 *    test-mode frame buffer are left out;
 *  - clip_polygon is a static member, for MOTION SMOOTH (frame_motion.cpp), which keeps what it
 *    needs of each object and polygon through calls marked MOTION SMOOTH.
 * Everything between the "MAME code" markers is otherwise unchanged. */
#include "model2_video.h"
#include "../world/world.h"
#include "../world/view.h"
#include "../world/weld.h"
#include "frame_motion.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using s32 = int32_t; using s16 = int16_t; using u64 = uint64_t;
using poly_vertex = Model2Video::poly_vertex;

static inline float u2f(u32 v) { float f; std::memcpy(&f, &v, 4); return f; }
static inline u32 f2u(float f) { u32 v; std::memcpy(&v, &f, 4); return v; }
namespace util { static inline s32 sext(u32 v, int bits) { return s32(v << (32 - bits)) >> (32 - bits); } }
static inline u32 rgb_t(u32 r, u32 g, u32 b) { return 0xff000000u | (r << 16) | (g << 8) | b; }
#define fatalerror(...) do { errors++; } while (0)
#define logerror(...) do { errors++; } while (0)
#define UNEXPECTED(x) (x)
#define ATTR_FORCE_INLINE

#define pz      p[0]
#define pu      p[1]
#define pv      p[2]

/* ======================================= MAME code: model2rd.ipp ======================================= */

inline u16 Model2Video::get_texel(u32 base_x, u32 base_y, int x, int y, const u32 *sheet)
{
	int x2 = base_x + x;
	int y2 = base_y + y;
	if (x2 >= 1024)
	{
		// texture sheets are mapped as 2048x1024 but stored in RAM as 1024x2048
		x2 -= 1024;
		y2 ^= 1024;
	}
	u32  offset = ((y2 / 2) * 512) + (x2 / 2);
	u32  texel = sheet[offset>>1];

	if (offset & 1)
		texel >>= 16;

	if ((y & 1) == 0)
		texel >>= 8;

	if ((x & 1) == 0)
		texel >>= 4;

	return texel & 0x0f;
}


// non-textured render path
template <bool Translucent>
void Model2Video::draw_scanline_solid(int32_t scanline, const extent_t& extent, const m2_poly_extra_data& object, int threadid)
{
	Model2Video *state = object.state;
	u32 *const p = &m_destmap[scanline * 512];
	u8 *const fill = &m_fillmap[scanline * 512];
	u8  *gamma_value = &state->m_gamma_table[0];

	// extract color information
	const u16 *colortable_r = &state->m_colorxlat[0x0000/2];
	const u16 *colortable_g = &state->m_colorxlat[0x4000/2];
	const u16 *colortable_b = &state->m_colorxlat[0x8000/2];
	u32  color = object.colorbase;
	u8   checker = object.checker;
	u8   luma;
	u32  tr, tg, tb;

	// if it's translucent, there's nothing to render
	if (Translucent)
		return;

	luma = object.luma >> 2;

	color = state->m_palram[(color + 0x1000)] & 0xffff;

	colortable_r += ((color >>  0) & 0x1f) << 8;
	colortable_g += ((color >>  5) & 0x1f) << 8;
	colortable_b += ((color >> 10) & 0x1f) << 8;

	/* we have the 6 bits of luma information along with 5 bits per color component */
	/* now build and index into the master color lookup table and extract the raw RGB values */

	tr = colortable_r[(luma)] & 0xff;
	tg = colortable_g[(luma)] & 0xff;
	tb = colortable_b[(luma)] & 0xff;
	tr = gamma_value[tr];
	tg = gamma_value[tg];
	tb = gamma_value[tb];

	// build the final color
	color = rgb_t(tr, tg, tb);

	int x = extent.startx;
	int dx = checker ? 2 : 1;
	if (checker && !((x ^ scanline) & 1))
		x++;

	for ( ; x < extent.stopx; x += dx)
	{
		if (fill[x] == 0)
		{
			p[x] = color;
			fill[x] = 0xff;
		}
	}
}

constexpr u32 LERP(u32 x, u32 y, unsigned a)
{
	return (x + (((y - x) * a) >> 8)) & 0x00ff00ff;
}

template <bool Translucent>
u32 Model2Video::fetch_bilinear_texel(const m2_poly_extra_data& object, s32 miplevel, s32 u, s32 v)
{
	u32 tex_wrap_x = object.texwrapx;
	u32 tex_wrap_y = object.texwrapy;
	u32 tex_mirr_x = object.texmirrorx;
	u32 tex_mirr_y = object.texmirrory;
	u32 tex_width, tex_height;
	u32 tex_x, tex_y;
	u32* sheet;

	if (miplevel == -1)
	{
		// microtexture
		tex_width = 128;
		tex_height = 128;
		tex_x = object.utexx;
		tex_y = object.utexy;
		sheet = object.texsheet[1];
		u <<= 1 << object.utexminlod;
		v <<= 1 << object.utexminlod;
	}
	else
	{
		// regular texture
		tex_width = object.texwidth >> miplevel;
		tex_height = object.texheight >> miplevel;
		tex_x = ((object.texx - 2048) >> miplevel) & 2047;
		tex_y = ((object.texy - 1024) >> miplevel) & 1023;
		sheet = object.texsheet[miplevel & 1];
		u >>= miplevel;
		v >>= miplevel;
	}

	if (tex_mirr_x && (u & (tex_width << 8)))
		u = ~u;

	if (tex_mirr_y && (v & (tex_height << 8)))
		v = ~v;

	// subtract 1/2 texel
	u -= 0x80;
	v -= 0x80;

	// extract the fractions to use as blending factors
	u32 ufrac = u & 0xff;
	u32 vfrac = v & 0xff;

	// get the four texel locations and confine to texture dimensions
	u32 u0 = (u >> 8) & (tex_width - 1);
	u32 u1 = (u0 + 1) & (tex_width - 1);
	u32 v0 = (v >> 8) & (tex_height - 1);
	u32 v1 = (v0 + 1) & (tex_height - 1);

	// clamp the texture coordinates if smooth wrapping is not enabled
	if (!tex_wrap_x && u1 == 0)
	{
		if (ufrac >= 0x80)
			u0 = u1, u1++, ufrac = 0;     // left edge of texture
		else
			u1 = u0, u0--, ufrac = 0x100; // right edge of texture
	}

	if (!tex_wrap_y && v1 == 0)
	{
		if (vfrac >= 0x80)
			v0 = 0, v1++, vfrac = 0;      // top edge of texture
		else
			v1 = v0, v0--, vfrac = 0x100; // bottom edge of texture
	}

	// read the four texels from the texture sheet
	u32 tex00 = get_texel(tex_x, tex_y, u0, v0, sheet) << 4;
	u32 tex01 = get_texel(tex_x, tex_y, u1, v0, sheet) << 4;
	u32 tex10 = get_texel(tex_x, tex_y, u0, v1, sheet) << 4;
	u32 tex11 = get_texel(tex_x, tex_y, u1, v1, sheet) << 4;

	if (Translucent)
	{
		// pack the alpha components into the upper 16 bits
		if (tex00 != 0xf0) tex00 |= 0x00800000;
		if (tex01 != 0xf0) tex01 |= 0x00800000;
		if (tex10 != 0xf0) tex10 |= 0x00800000;
		if (tex11 != 0xf0) tex11 |= 0x00800000;

		// if a texel is transparent, it takes the luma value of the neighboring texel
		if (tex00 == 0x000000f0) tex00 = tex01 & 0xff;
		if (tex01 == 0x000000f0) tex01 = tex00 & 0xff;
		if (tex10 == 0x000000f0) tex10 = tex11 & 0xff;
		if (tex11 == 0x000000f0) tex11 = tex10 & 0xff;
	}

	// linearly interpolate between left and right texels
	u32 tex0x = LERP(tex00, tex01, ufrac);
	u32 tex1x = LERP(tex10, tex11, ufrac);

	if (Translucent)
	{
		if (tex0x == 0x000000f0) tex0x = tex1x & 0xff;
		if (tex1x == 0x000000f0) tex1x = tex0x & 0xff;
	}

	// calculate the final bilinear filtered texel
	return LERP(tex0x, tex1x, vfrac);
}

// mostly copied from video/voodoo_render.cpp
inline s32 ATTR_FORCE_INLINE fast_log2(float value)
{
	// return 0 for negative values; should never happen
	if (UNEXPECTED(value < 0.0F))
		return 0;

	// we only need the exponent and highest 7 bits of mantissa
	u32 ival = f2u(value) >> 16;

	// extract exponent
	s32 exp = (ival >> 7) - 127;

	// use top 7 bits of mantissa to look up fractional log2
	static u8 const s_log2_table[128] =
	{
		  0,   2,   5,   8,  11,  14,  16,  19,  22,  25,  27,  30,  33,  35,  38,  40,
		 43,  46,  48,  51,  53,  56,  58,  61,  63,  65,  68,  70,  73,  75,  77,  80,
		 82,  84,  87,  89,  91,  93,  96,  98, 100, 102, 104, 106, 109, 111, 113, 115,
		117, 119, 121, 123, 125, 127, 129, 132, 134, 136, 138, 140, 141, 143, 145, 147,
		149, 151, 153, 155, 157, 159, 161, 162, 164, 166, 168, 170, 172, 173, 175, 177,
		179, 181, 182, 184, 186, 188, 189, 191, 193, 194, 196, 198, 200, 201, 203, 205,
		206, 208, 209, 211, 213, 214, 216, 218, 219, 221, 222, 224, 225, 227, 229, 230,
		232, 233, 235, 236, 238, 239, 241, 242, 244, 245, 247, 248, 250, 251, 253, 254
	};

	// combine and return result
	return (exp << 8) | s_log2_table[ival & 127];
}

// textured render path
template <bool Translucent>
void Model2Video::draw_scanline_tex(int32_t scanline, const extent_t &extent, const m2_poly_extra_data& object, int threadid)
{
	Model2Video *state = object.state;
	u32 *const p = &m_destmap[scanline * 512];
	u8 *const fill = &m_fillmap[scanline * 512];

	/* extract color information */
	const u16 *colortable_r = &state->m_colorxlat[0x0000/2];
	const u16 *colortable_g = &state->m_colorxlat[0x4000/2];
	const u16 *colortable_b = &state->m_colorxlat[0x8000/2];
	const u8 *lumaram = &state->m_lumaram[0];
	u32  colorbase = object.colorbase;
	u32  lumabase = object.lumabase;
	u8   checker = object.checker;
	u8  *gamma_value = &state->m_gamma_table[0];
	float ooz = extent.param[0].start;
	float uoz = extent.param[1].start;
	float voz = extent.param[2].start;
	float dooz = extent.param[0].dpdx;
	float duoz = extent.param[1].dpdx;
	float dvoz = extent.param[2].dpdx;

	// calculate maximum mipmap level from texture dimensions; we go down to 2x2
	s32 max_level = 30 - std::countl_zero(std::min(object.texwidth, object.texheight));

	colorbase = state->m_palram[(colorbase + 0x1000)] & 0x7fff;

	colortable_r += ((colorbase >>  0) & 0x1f) << 8;
	colortable_g += ((colorbase >>  5) & 0x1f) << 8;
	colortable_b += ((colorbase >> 10) & 0x1f) << 8;

	int x = extent.startx;
	int dx = 1;
	if (checker)
	{
		// if the first pixel is transparent, skip to the next one
		if (!((x ^ scanline) & 1))
		{
			x++;
			ooz += dooz;
			uoz += duoz;
			voz += dvoz;
		}

		// increment by 2 pixels each time, skipping every other pixel
		dx = 2;
		dooz *= 2.0F;
		duoz *= 2.0F;
		dvoz *= 2.0F;
	}

	for ( ; x < extent.stopx; x += dx, ooz += dooz, uoz += duoz, voz += dvoz)
	{
		if (fill[x] > 0)
			continue;

		float const z = 1.0F / ooz;

		s32 const mml = -object.texlod + fast_log2(z);    // equivalent to log2(z^2)
		s32 const level = std::clamp(mml >> 7, 0, max_level);

		// we give texture coordinates 8 fractional bits
		s32 const u = s32(uoz * z * 256.0F);
		s32 const v = s32(voz * z * 256.0F);

		u32 t = fetch_bilinear_texel<Translucent>(object, level, u, v);

		if (mml > 0 && level < max_level)
		{
			u32 const t2 = fetch_bilinear_texel<Translucent>(object, level + 1, u, v);
			s32 const frac = (mml & 127) << 1;
			t = LERP(t, t2, frac);
		}
		else if (object.utex && mml < 0)
		{
			// microtexture; blend up to almost 50%
			u32 const t2 = fetch_bilinear_texel<Translucent>(object, -1, u, v);
			s32 const frac = std::min(-mml >> object.utexminlod, 127);
			t = LERP(t, t2, frac);
		}

		if (Translucent)
		{
			// if alpha is less than 50%, discard
			if (t < 0x00400000)
				continue;

			// remove the alpha value; no longer needed
			t &= 0xff;
		}

		// filtered texel has 8 bits of precision but translator map has 128 (7-bit) entries; need to shift right by 1
		u8 luma = u32(lumaram[lumabase + (t >> 1)]) * object.luma / 256;

		// Virtua Striker sets up a luma of 0x40 for national flags on bleachers, fix here.
		luma = std::min(luma, u8(0x3f));

		// we have the 6 bits of luma information along with 5 bits per color component
		// now build and index into the master color lookup table and extract the raw RGB values
		u32 tr = colortable_r[luma] & 0xff;
		u32 tg = colortable_g[luma] & 0xff;
		u32 tb = colortable_b[luma] & 0xff;
		tr = gamma_value[tr];
		tg = gamma_value[tg];
		tb = gamma_value[tb];

		p[x] = rgb_t(tr, tg, tb);
		fill[x] = 0xff;
	}
}

/* ======================================= MAME code: model2_v.cpp ======================================= */
static inline void transform_point(poly_vertex *point, float *matrix)
{
	float tx = (point->x * matrix[0]) + (point->y * matrix[3]) + (point->pz * matrix[6]) + (matrix[9]);
	float ty = (point->x * matrix[1]) + (point->y * matrix[4]) + (point->pz * matrix[7]) + (matrix[10]);
	float tz = (point->x * matrix[2]) + (point->y * matrix[5]) + (point->pz * matrix[8]) + (matrix[11]);

	point->x = tx;
	point->y = ty;
	point->pz = tz;
}

static inline void transform_vector(poly_vertex *vector, float *matrix)
{
	float tx = (vector->x * matrix[0]) + (vector->y * matrix[3]) + (vector->pz * matrix[6]);
	float ty = (vector->x * matrix[1]) + (vector->y * matrix[4]) + (vector->pz * matrix[7]);
	float tz = (vector->x * matrix[2]) + (vector->y * matrix[5]) + (vector->pz * matrix[8]);

	vector->x = tx;
	vector->y = ty;
	vector->pz = tz;
}

static inline void normalize_vector(poly_vertex *vector)
{
	const float n = sqrt((vector->x * vector->x) + (vector->y * vector->y) + (vector->pz * vector->pz));

	if (n)
	{
		float oon = 1.0f / n;
		vector->x *= oon;
		vector->y *= oon;
		vector->pz *= oon;
	}
}

static inline float dot_product(const poly_vertex &v1, const poly_vertex &v2)
{
	return (v1.x * v2.x) + (v1.y * v2.y) + (v1.pz * v2.pz);
}

/* STEADY LIGHT: a polygon's luminance in the explosion's light (m_flash_light), as the world's */
float Model2Video::flash_luminance(const poly_vertex &normal, float dotp, const texture_parameter &tp) const
{
	const float dotl = dot_product(normal, m_flash_light);
	return std::clamp((dotl * dotp < 0 ? 0.f : std::fabs(dotl)) * tp.diffuse + tp.ambient, 0.f, 255.f);
}

/* SUN indoors: a polygon's luminance in the game's own light (the world's light, the ambient
 * as the game gave it), and its luminance and shade in the sun's drawn towards it as much as the
 * sun's share is short of 1 (its light past the board's white too): none of the sun's light
 * left in it, nor its shadows */
void Model2Video::sun_fade(float &luminance, const poly_vertex &normal, float dotp, const texture_parameter &tp, int tp_index, bool with_specular)
{
	poly_vertex world;
	world.x = 0.5774f, world.y = -0.5774f, world.pz = 0.5774f;
	const float dotl = dot_product(normal, world);
	float game = (dotl * dotp < 0 ? 0.f : std::fabs(dotl)) * tp.diffuse + m_game_ambient[tp_index & 31];
	if (with_specular && tp.specular_control != 0)
	{
		float specular = std::max(0.f, (2 * dotl) * normal.pz - world.pz);
		if ((tp.specular_control >> 1) != 0) specular *= specular;
		if ((tp.specular_control >> 2) != 0) specular *= specular;
		if (((tp.specular_control + 1) >> 3) != 0) specular *= specular;
		game += specular * tp.specular_scale;
	}
	game *= INDOOR_LIGHT;   /* (the PC look's HDR and filtering show a room brighter than the board did) */
	const float game_light = std::max(game, 0.f);   /* (HDR LIGHTING: past the board's white too) */
	game = std::clamp(game, 0.f, 255.f);
	if (m_flash_on) game = std::max(game, flash_luminance(normal, dotp, tp));
	/* the sun's part e: its share, eased to nothing between SUN_SHADOWS_WHOLE and LAMPS_BELOW, its
	 * shadows with it (a shaded place goes from the sun's shade to the game's light and a lit one
	 * from the sun's light, neither past it: with the shadows gone before the sun's light, a wall in
	 * the sun's shade flared up, then settled); under LAMPS_BELOW the ceiling's lamps'
	 * (sun_shadow_direction), which leave LAMP_SHADE of the game's light (the game lights a room's
	 * floor with its ambient alone: that is the lamps' light) */
	const float s = m_sun_share, sun_lum = luminance;
	const float k = std::clamp((s - LAMPS_BELOW) / (SUN_SHADOWS_WHOLE - LAMPS_BELOW), 0.f, 1.f), e = s * k * k * (3.f - 2.f * k);
	luminance = game + e * (luminance - game);
	if (m_shade_next >= 0)
	{
		const float *up = m_cam.axis + 3;
		const float nl = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.pz * normal.pz);
		const float flat = nl > 0.f ? std::fabs(normal.x * up[0] + normal.y * up[1] + normal.pz * up[2]) / nl : 0.f;
		const float floor = std::clamp((flat - (LAMP_FLOOR - 0.15f)) / 0.15f, 0.f, 1.f);
		const float depth = s >= LAMPS_BELOW ? e * (sun_lum - float(m_shade_next))
		                                     : (1.f - s / LAMPS_BELOW) * floor * (1.f - LAMP_SHADE) * game;
		m_shade_next = int(std::clamp(luminance - depth, 0.f, 255.f));
	}
	if (m_light_next >= 0)
	{
		const float light = std::max(game_light, game);
		m_light_next = int(std::clamp(light + e * (float(m_light_next) - light), 0.f, 4095.f));
	}
}

static inline void vector_cross3(poly_vertex *dst, const poly_vertex *v0, const poly_vertex *v1, const poly_vertex *v2)
{
	poly_vertex p1, p2;

	p1.x = v1->x - v0->x;   p1.y = v1->y - v0->y;   p1.pz = v1->pz - v0->pz;
	p2.x = v2->x - v0->x;   p2.y = v2->y - v0->y;   p2.pz = v2->pz - v0->pz;

	dst->x = (p1.y * p2.pz) - (p1.pz * p2.y);
	dst->y = (p1.pz * p2.x) - (p1.x * p2.pz);
	dst->pz = (p1.x * p2.y) - (p1.y * p2.x);
}

static inline void apply_focus(Model2Video::geo_state &geo, poly_vertex *p0)
{
	p0->x *= geo.focus.x;
	p0->y *= geo.focus.y;
}

/* 1.8.23 float to 4.12 float converter, courtesy of Aaron Giles */
inline u16 Model2Video::float_to_zval(float floatval, s32 z_adjust)
{
	s32 fpint = f2u(floatval);
	s32 exponent = ((fpint >> 23) & 0xff) - ((z_adjust >> 23) & 0xff);
	u32 mantissa = fpint & 0x7fffff;

	/* round the low bits and reduce to 12 */
	mantissa += 0x400;
	if (mantissa > 0x7fffff)
	{
		exponent++;
		mantissa = (mantissa & 0x7fffff) >> 1;
	}
	mantissa >>= 11;

	// if negative, clamp to 0
	if (fpint < 0)
		return 0x0000;

	// the rest depends on the exponent
	if (exponent < -12)
		return 0x0000; // less than -12 is too small, return 0
	else if (exponent < 0)
		return (mantissa | 0x1000) >> -exponent; // between -12 and 0 create a denormal with exponent of 0
	else if (exponent < 15)
		return ((exponent + 1) << 12) | mantissa; // between 0 and 14 create a FP value with exponent + 1
	else
		return 0xffff; // above 14 is too large
}

int32_t Model2Video::clip_polygon(poly_vertex *v, int32_t num_vertices, poly_vertex *vout, plane clip_plane)
{
	int32_t outcount = 0;

	const poly_vertex *cur = v;
	poly_vertex *out = vout;

	float curdot = dot_product(*cur, clip_plane.normal);
	int32_t curin = (curdot >= clip_plane.distance) ? 1 : 0;

	for (int32_t i = 0; i < num_vertices; i++)
	{
		const int32_t nextvert = (i + 1) % num_vertices;

		/* if the current point is inside the plane, add it */
		if (curin)
			out[outcount++] = *cur;

		const float nextdot = dot_product(v[nextvert], clip_plane.normal);
		const int32_t nextin = (nextdot >= clip_plane.distance) ? 1 : 0;

		/* Add a clipped vertex if one end of the current edge is inside the plane and the other is outside */
		if ((curin != nextin) && !std::isnan(curdot) && !std::isnan(nextdot))
		{
			const float scale = (clip_plane.distance - curdot) / (nextdot - curdot);

			out[outcount].x = cur->x + ((v[nextvert].x - cur->x) * scale);
			out[outcount].y = cur->y + ((v[nextvert].y - cur->y) * scale);
			out[outcount].pz = cur->pz + ((v[nextvert].pz - cur->pz) * scale);
			out[outcount].pu = cur->pu + ((v[nextvert].pu - cur->pu) * scale);
			out[outcount].pv = cur->pv + ((v[nextvert].pv - cur->pv) * scale);
			outcount++;
		}

		curdot = nextdot;
		curin = nextin;
		cur++;
	}

	return outcount;
}

inline bool Model2Video::check_culling(raster_state *raster, u32 attr, float min_z, float max_z)
{
	/* if doubleside is disabled */
	if (((attr >> 17) & 1) == 0)
	{
		/* if it's the backface, cull it */
		if (raster->command_buffer[9] & 0x00800000)
			return true;
	}

	/* if the linktype is 0, then we can also cull it */
	if (((attr >> 8) & 3) == 0)
		return true;

	/* if the minimum z value is bigger than the master z clip value, don't render */
	if (raster->master_z_clip != 0xff && (int32_t)(1.0 / min_z) > raster->master_z_clip)
		return true;

	/* if the maximum z value is < 0 then we can safely clip the entire polygon */
	if (max_z < 0)
		return true;

	return false;
}


/*******************************************
 *
 *  Hardware 3D Rasterizer Z-Clip selection
 *
 *******************************************/

void Model2Video::model2_3d_zclip_w(u32 data)
{
	// setting this register to 0xff disables z-clip
	m_raster->master_z_clip = data;
}

/*******************************************
 *
 *  Hardware 3D Rasterizer Processing
 *
 *******************************************/

template <unsigned NumVerts>
void Model2Video::model2_3d_process_polygon(raster_state *raster, u32 attr)
{
	quad_m2 object;

	static_assert(NumVerts == 3 || NumVerts == 4, "Polygon must have 3 or 4 vertices");

	/* extract P0(n-1) */
	object.v[1].x = u2f(raster->command_buffer[2] << 8);
	object.v[1].y = u2f(raster->command_buffer[3] << 8);
	object.v[1].pz = u2f(raster->command_buffer[4] << 8);

	/* extract P1(n-1) */
	object.v[0].x = u2f(raster->command_buffer[5] << 8);
	object.v[0].y = u2f(raster->command_buffer[6] << 8);
	object.v[0].pz = u2f(raster->command_buffer[7] << 8);

	/* extract P0(n) */
	object.v[2].x = u2f(raster->command_buffer[11] << 8);
	object.v[2].y = u2f(raster->command_buffer[12] << 8);
	object.v[2].pz = u2f(raster->command_buffer[13] << 8);

	if (NumVerts == 4)
	{
		/* extract P1(n) */
		object.v[3].x = u2f(raster->command_buffer[14] << 8);
		object.v[3].y = u2f(raster->command_buffer[15] << 8);
		object.v[3].pz = u2f(raster->command_buffer[16] << 8);
	}
	else
	{
		/* for triangles, the rope of P1(n) is achieved by P0(n-1) (linktype 3) */
		raster->command_buffer[14] = raster->command_buffer[11];
		raster->command_buffer[15] = raster->command_buffer[12];
		raster->command_buffer[16] = raster->command_buffer[13];
	}

	/* always calculate the min z and max z value */
	float min_z = object.v[0].pz;
	if (object.v[1].pz < min_z) min_z = object.v[1].pz;
	if (object.v[2].pz < min_z) min_z = object.v[2].pz;
	if (NumVerts == 4 && object.v[3].pz < min_z) min_z = object.v[3].pz;

	float max_z = object.v[0].pz;
	if (object.v[1].pz > max_z) max_z = object.v[1].pz;
	if (object.v[2].pz > max_z) max_z = object.v[2].pz;
	if (NumVerts == 4 && object.v[3].pz > max_z) max_z = object.v[3].pz;

	/* read in the texture information */

	/* texture point data */
	u16 const *tp;
	if (raster->command_buffer[0] & 0x800000)
		tp = &raster->texture_ram[raster->command_buffer[0] & 0xffff];
	else
		tp = &raster->texture_rom[raster->command_buffer[0] & raster->texture_rom_mask];

	object.v[0].pv = *tp++;
	object.v[0].pu = *tp++;
	object.v[1].pv = *tp++;
	object.v[1].pu = *tp++;
	object.v[2].pv = *tp++;
	object.v[2].pu = *tp++;
	if (NumVerts == 4)
	{
		object.v[3].pv = *tp++;
		object.v[3].pu = *tp++;
	}

	/* update the address */
	raster->command_buffer[0] += NumVerts * 2;

	/* texture header data */
	u16 const *th;
	if (raster->command_buffer[1] & 0x800000)
		th = &raster->texture_ram[raster->command_buffer[1] & 0xffff];
	else
		th = &raster->texture_rom[raster->command_buffer[1] & raster->texture_rom_mask];

	object.texheader[0] = *th++;
	object.texheader[1] = *th++;
	object.texheader[2] = *th++;
	object.texheader[3] = *th++;

	/* extract the texture header offset */
	s32 const tho = util::sext(attr >> 12, 5);

	/* update the address */
	raster->command_buffer[1] += tho * 4;

	/* set the luma value of this polygon */
	object.luma = (raster->command_buffer[9] >> 15) & 0xff;

	/* set the texture LOD of this polygon */
	object.texlod = ((raster->command_buffer[10] >> 8) & 0x7f80) - 0x3f80;
	object.texlod += raster->log_ram[raster->command_buffer[10] & 0x7fff];

	/* determine whether we can cull this polygon */
	bool const cull = check_culling(raster,attr,min_z,max_z);
	const u32 part = m_motion->next_part();   /* MOTION SMOOTH */

	/* SUN shadows: what casts a shadow, in the picture or not (m_casters); of the wide screen's
	 * scenery of the stretches before and after only what the game's own list had (as it left
	 * them behind, keep_casters_aside): the rest may be another dressing of what the picture
	 * shows (a building where the game's list has none) */
	if (m_keep_casters && m_shade_next >= 0 && ((attr >> 8) & 3) != 0 && (object.texheader[0] & 0xa000) == 0 && m_casters.size() < MAX_CASTERS)
	{
		const float fx = m_geo->focus.x, fy = m_geo->focus.y;
		if (fx != 0.f && fy != 0.f)
		{
			Caster &c = m_casters.emplace_back();
			c.key = 0, c.object = m_motion->object(), c.part = part, c.window = u8(raster->cur_window), c.corners = u8(NumVerts);
			for (unsigned i = 0; i < NumVerts; i++) c.c[i][0] = object.v[i].x / fx, c.c[i][1] = object.v[i].y / fy, c.c[i][2] = object.v[i].pz;
		}
	}

	/* set the object's z value */
	float zvalue;
	switch ((attr >> 10) & 3)
	{
		case 0: // old value
			zvalue = raster->polygon_z;
			break;
		case 1: // min z
			zvalue = min_z;
			break;
		case 2: // max z
			zvalue = max_z;
			break;
		case 3: // error
		default:
			zvalue = 1e10;
			break;
	}

	raster->polygon_z = zvalue;

	if (!cull)
	{
		/* the object's information, the viewport, the center and the window */
		const auto describe = [&](polygon &poly) {
			/* copy the object information */
			poly.z = object.z;
			poly.texheader[0] = object.texheader[0];
			poly.texheader[1] = object.texheader[1];
			poly.texheader[2] = object.texheader[2];
			poly.texheader[3] = object.texheader[3];
			poly.luma = object.luma;
			poly.texlod = object.texlod;
			poly.sunlit = m_shade_next >= 0;   /* SUN shadows */
			poly.light = int16_t(m_light_next);   /* HDR LIGHTING, BLOOM */
			poly.shade = poly.sunlit ? u8(std::min(m_shade_next, int(object.luma))) : object.luma;

			/* set the viewport */
			poly.viewport[0] = raster->viewport[0];
			poly.viewport[1] = raster->viewport[1];
			poly.viewport[2] = raster->viewport[2];
			poly.viewport[3] = raster->viewport[3];

			/* set the center */
			poly.center[0] = raster->center[raster->center_sel][0];
			poly.center[1] = raster->center[raster->center_sel][1];

			/* set the window */
			poly.window = raster->cur_window;
		};

		int32_t clipped_verts;
		poly_vertex verts_in[8], verts_out[8];

		for (int i = 0; i < NumVerts; i++)
			verts_in[i] = object.v[i];

		clipped_verts = NumVerts;

		/* do clipping */
		for (int i = 0; i < 4; i++)
		{
			clipped_verts = clip_polygon(verts_in, clipped_verts, verts_out, raster->clip_plane[raster->center_sel][i]);
			for (int j = 0; j < clipped_verts; j++)
				verts_in[j] = verts_out[j];
		}

		if (clipped_verts > 2)
		{
			/* adjust and set the object z-sort value */
			object.z = float_to_zval(zvalue, raster->z_adjust);

			/* get our list read to add the polygons */
			polygon *const zpoly = raster->poly_sorted_list[object.z];

			/* VC2: MAME's fatalerror() stops the machine when the list is full; here the polygon is
			 * left out instead of written past the end of the list */
			if (raster->poly_list_index >= MAX_POLYGONS - 1)
			{
				fatalerror("SEGA 3D: Max polygon limit exceeded\n");
				goto list_full;
			}

			/* go through the clipped vertex list, adding polygons */
			polygon &poly = raster->poly_list[raster->poly_list_index++];

			describe(poly);

			poly.num_vertices = clipped_verts;

			for (int i = 0; i < clipped_verts; i++)
				poly.v[i] = verts_out[i];

			/* MOTION SMOOTH: what it takes to place it again between two frames */
			m_motion->keep(poly, part, NumVerts, object.v, raster->clip_plane[raster->center_sel]);

			/* add to our sorted list */
			raster->poly_sorted_list[object.z] = &poly;
			poly.next = zpoly;

			/* keep around the min and max z values for this frame */
			if (object.z < raster->min_z) raster->min_z = object.z;
			if (object.z > raster->max_z) raster->max_z = object.z;
		}
		else
		{
			/* MOTION SMOOTH: outside the window, kept for the pictures between two frames (it may
			 * be leaving it: the car's roof going out at the top as the camera dips, cut off at
			 * once and the windscreen's pillar left alone) */
			polygon poly;
			object.z = float_to_zval(zvalue, raster->z_adjust);
			describe(poly);
			poly.num_vertices = 0;
			m_motion->keep(poly, part, NumVerts, object.v, raster->clip_plane[raster->center_sel]);
			m_motion->keep_outside(poly);
		}
	}
list_full:

	/* update linking */
	switch ((attr >> 8) & 3)
	{
		case 0:
		case 2:
			/* reuse P0(n) and P1(n) */
			for (u32 i = 0; i < 6; i++)                                        /* P0(n) -> P0(n-1) */
				raster->command_buffer[2+i] = raster->command_buffer[11+i]; /* P1(n) -> P1(n-1) */
			break;

		case 1:
			/* reuse P0(n-1) and P0(n) */
			for (u32 i = 0; i < 3; i++)
				raster->command_buffer[5+i] = raster->command_buffer[11+i]; /* P0(n) -> P1(n-1) */
			break;

		case 3:
			/* reuse P1(n-1) and P1(n) */
			for (u32 i = 0; i < 3; i++)
				raster->command_buffer[2+i] = raster->command_buffer[14+i]; /* P1(n) -> P1(n-1) */
			break;
	}
}

/***********************************************************************************************/

/***********************************************************************************************/
void Model2Video::model2_3d_render(polygon *poly, const rectangle &cliprect)
{
	m2_poly_extra_data& extra = m_extra;

	/* select renderer based on attributes (bit14 = textured, bit13 = transparent) */
	u8 renderer = (poly->texheader[0] >> 13) & 3;

	/* calculate and clip to viewport */
	rectangle vp(poly->viewport[0] + m_xoffs, poly->viewport[2] + m_xoffs, (384-poly->viewport[3]) + m_yoffs, (384-poly->viewport[1]) + m_yoffs);
	vp &= cliprect;

	extra.state = this;
	extra.checker = (poly->texheader[0] >> 15) & 1;
	extra.lumabase = (poly->texheader[1] & 0xff) << 7;
	extra.colorbase = (poly->texheader[3] >> 6) & 0x3ff;
	extra.luma = poly->luma;
	extra.texlod = poly->texlod;

	if (renderer & 2)
	{
		extra.texmirrorx = (poly->texheader[0] >> 8) & 1;
		extra.texmirrory = (poly->texheader[0] >> 9) & 1;

		// disable smooth wrapping if mirroring is enabled
		extra.texwrapx = (poly->texheader[0] >> 6) & 1 & ~extra.texmirrorx;
		extra.texwrapy = (poly->texheader[0] >> 7) & 1 & ~extra.texmirrory;

		extra.texsheet[0] = (poly->texheader[2] & 0x1000) ? m_textureram1 : m_textureram0;
		extra.texsheet[1] = (poly->texheader[2] & 0x1000) ? m_textureram0 : m_textureram1;
		extra.texwidth = 32 << ((poly->texheader[0] >> 0) & 0x7);
		extra.texheight = 32 << ((poly->texheader[0] >> 3) & 0x7);
		extra.texx = 32 * ((poly->texheader[2] >> 0) & 0x3f);
		extra.texy = 32 * ((poly->texheader[2] >> 6) & 0x1f);

		// microtexture parameters
		extra.utex = (poly->texheader[0] >> 12) & 1;
		extra.utexminlod = (poly->texheader[0] >> 10) & 3;
		extra.utexx = ((poly->texheader[2] >> 13) & 1) * 128;
		extra.utexy = ((poly->texheader[2] >> 14) & 3) * 128;

		for (int i = 0; i < poly->num_vertices; i++)
		{
			poly->v[i].pz = 1.0f / (poly->v[i].pz + std::numeric_limits<float>::min());
			poly->v[i].pu = poly->v[i].pu * poly->v[i].pz * (1.0f / 8.0f);
			poly->v[i].pv = poly->v[i].pv * poly->v[i].pz * (1.0f / 8.0f);
		}
	}

	switch (poly->num_vertices)
	{
	default: raster_polygon(vp, m_render_callbacks[renderer], poly->v, poly->num_vertices); break;
	}
}

/*
    Projection:

    According to the 2B Manual the screen coordinates are:

    (8,474)                         (504,474)
       +--------------------------------+
       |                                |
       |                                |
       |                                |
       |                                |
       |                                |
       |                                |
       |                                |
       |                                |
       +--------------------------------+
    (8,90)                          (504,90)
*/

void Model2Video::horizontal_sync_w(u16 data)
{
	m_crtc_xoffset = 84 + (int16_t)data;
//  printf("H %04x %d %d\n",data,(int16_t)data,m_crtc_xoffset);
	m_xoffs = m_crtc_xoffset;
}

void Model2Video::vertical_sync_w(u16 data)
{
	/* MAME's 130 put the 3D one line too high: the game's full-screen viewport (y 128..512, sync
	 * -3) then ran from line -1 to 383 and left the bottom line to the back planes (a thin blue
	 * line, issue #60). With 131 it fills lines 0..383 exactly, as its x does 0..495. */
	m_crtc_yoffset = 131 + (int16_t)data;
//  printf("V %04x %d %d\n",data,(int16_t)data,m_crtc_yoffset);
	m_yoffs = m_crtc_yoffset;
}

/* 3D Rasterizer projection: projects a polygon into screen coordinates */
inline void Model2Video::model2_3d_project(polygon *poly)
{
	for (int i = 0; i < poly->num_vertices; i++)
	{
		/* project the vertices */
		poly->v[i].x = m_crtc_xoffset + poly->center[0] + (poly->v[i].x / (poly->v[i].pz + std::numeric_limits<float>::min()));
		poly->v[i].y = ((384 - poly->center[1])+m_crtc_yoffset) - (poly->v[i].y / (poly->v[i].pz + std::numeric_limits<float>::min()));
	}
}

/* 3D Rasterizer frame start: Resets frame variables */
void Model2Video::render_frame_start()
{
	raster_state *raster = m_raster.get();

	/* reset the polygon list index */
	raster->poly_list_index = 0;

	/* reset the sorted z list */
	std::fill(std::begin(raster->poly_sorted_list), std::end(raster->poly_sorted_list), nullptr);

	/* reset the min-max sortable Z values */
	raster->min_z = 0xffff;
	raster->max_z = 0;

	/* reset the polygon z value */
	// Zero Gunner sets backgrounds with "previous z value" mode at the start of the display list,
	// needs this to be this big in order to work properly
	raster->polygon_z = 1e10;

	raster->cur_window = 0;

	m_render_done = false;
}

/* 3D Rasterizer main data input port */
void Model2Video::model2_3d_push(raster_state *raster, u32 input)
{
	if (m_push_log) m_push_log->push_back(input);   /* SCENE: VC2_SCENE=check */
	/* see if we have a command in progress */
	if (raster->cur_command != 0)
	{
		raster->command_buffer[raster->command_index++] = input;

		switch (raster->cur_command)
		{
			case 0x00:  /* NOP */
			break;

			case 0x01:  /* Polygon Data */
			{
				u32  attr;

				/* start by looking if we have the basic input data */
				if (raster->command_index < 9)
					return;

				/* get the attributes */
				attr = raster->command_buffer[8];

				/* see if we're done */
				if ((attr & 3) == 0)
				{
					raster->cur_command = 0;
					return;
				}

				/* see if it's a quad or a triangle */
				if (attr & 1)
				{
					/* it's a quad, wait for the rest of the points */
					if (raster->command_index < 17)
						return;

					/* we have a full polygon info, fill up our polygon structure */
					model2_3d_process_polygon<4>(raster, attr);

					/* back up and wait for more data */
					raster->command_index = 8;
				}
				else
				{
					/* it's a triangle, wait for the rest of the point */
					if (raster->command_index < 14)
						return;

					/* we have a full polygon info, fill up our polygon structure */
					model2_3d_process_polygon<3>(raster, attr);

					/* back up and wait for more data */
					raster->command_index = 8;
				}
			}
			break;

			case 0x03:  /* Window Data */
			{
				u32  i;

				/* make sure we have all the data */
				if (raster->command_index < 6)
					return;

				/* coordinates are 12 bit signed */

				/* extract the viewport start x */
				raster->viewport[0] = (raster->command_buffer[0] >> 12) & 0xfff;

				if (raster->viewport[0] & 0x800)
					raster->viewport[0] = -(0x800 - (raster->viewport[0] & 0x7ff));

				/* extract the viewport start y */
				raster->viewport[1] = raster->command_buffer[0] & 0xfff;

				if (raster->viewport[1] & 0x800)
					raster->viewport[1] = -(0x800 - (raster->viewport[1] & 0x7ff));

				/* extract the viewport end x */
				raster->viewport[2] = (raster->command_buffer[1] >> 12) & 0xfff;

				if (raster->viewport[2] & 0x800)
					raster->viewport[2] = -(0x800 - (raster->viewport[2] & 0x7ff));

				/* extract the viewport end y */
				raster->viewport[3] = raster->command_buffer[1] & 0xfff;

				if (raster->viewport[3] & 0x800)
					raster->viewport[3] = -(0x800 - (raster->viewport[3] & 0x7ff));

				/* wide screen: a viewport from edge to edge of the screen takes the sides too */
				if (m_wide > 0 && raster->viewport[0] + m_xoffs <= 0 && raster->viewport[2] + m_xoffs >= WIDTH - 1)
				{
					raster->viewport[0] -= m_wide;
					raster->viewport[2] += m_wide;
				}

				/* extract the centers */
				for (i = 0; i < 4; i++)
				{
					/* center x */
					raster->center[i][0] = (raster->command_buffer[2+i] >> 12) & 0xfff;

					if (raster->center[i][0] & 0x800)
						raster->center[i][0] = -(0x800 - (raster->center[i][0] & 0x7ff));

					/* center y */
					raster->center[i][1] = raster->command_buffer[2+i] & 0xfff;

					if (raster->center[i][1] & 0x800)
						raster->center[i][1] = -(0x800 - (raster->center[i][1] & 0x7ff));

					// calculate clipping planes
					float left_plane = float(raster->center[i][0] - raster->viewport[0]);
					float right_plane = float(raster->viewport[2] - raster->center[i][0]);
					float top_plane = float(raster->viewport[3] - raster->center[i][1]);
					float bottom_plane = float(raster->center[i][1] - raster->viewport[1]);

					raster->clip_plane[i][0].normal.x = 1.0f / std::hypot(1.0f, left_plane);
					raster->clip_plane[i][0].normal.y = 0.0f;
					raster->clip_plane[i][0].normal.pz = left_plane / std::hypot(1.0f, left_plane);

					raster->clip_plane[i][1].normal.x = -1.0f / std::hypot(-1.0f, right_plane);
					raster->clip_plane[i][1].normal.y = 0.0f;
					raster->clip_plane[i][1].normal.pz = right_plane / std::hypot(-1.0f, right_plane);

					raster->clip_plane[i][2].normal.x = 0.0f;
					raster->clip_plane[i][2].normal.y = -1.0f / std::hypot(-1.0f, top_plane);
					raster->clip_plane[i][2].normal.pz = top_plane / std::hypot(-1.0f, top_plane);

					raster->clip_plane[i][3].normal.x = 0.0f;
					raster->clip_plane[i][3].normal.y = 1.0f / std::hypot(1.0f, bottom_plane);
					raster->clip_plane[i][3].normal.pz = bottom_plane / std::hypot(1.0f, bottom_plane);
				}

				/* done with this command */
				raster->cur_command = 0;
			}
			break;

			case 0x04:  /* Texture/Log Data write */
			{
				/* make sure we have enough data */
				if (raster->command_index < 2)
					return;

				/* see if the count is non-zero */
				if (raster->command_buffer[1] > 0)
				{
					/* see if we have data available */
					if (raster->command_index >= 3)
					{
						/* get the address */
						u32  address = raster->command_buffer[0];

						/* do the write */
						if (address & 0x800000)
							raster->texture_ram[address & 0xffff] = raster->command_buffer[2];
						else
							raster->log_ram[address & 0x7fff] = raster->command_buffer[2];

						/* increment the address and decrease the count */
						raster->command_buffer[0]++;
						raster->command_buffer[1]--;

						/* decrease the index, so we keep placing data in the same slot */
						raster->command_index--;
					}
				}

				/* see if we're done with this command */
				if (raster->command_buffer[1] == 0)
					raster->cur_command = 0;
			}
			break;

			case 0x08:  /* ZSort mode */
			{
				/* save the zsort mode value */
				raster->z_adjust = raster->command_buffer[0] << 8;

				/* done with this command */
				raster->cur_command = 0;
			}
			break;

			default:
			{
				fatalerror("SEGA 3D: Unknown rasterizer command %08x\n", raster->cur_command);
			}
		}
	}
	else
	{
		/* new command */
		raster->cur_command = input & 0x0f;
		raster->command_index = 0;

		/* see if it's object data */
		if (raster->cur_command == 1)
		{
			/* extract reverse bit */
			raster->reverse = (input >> 4) & 1;

			/* extract center select */
			raster->center_sel = (input >> 6) & 3;
		}
	}
}

/***********************************************************************************************/

/*******************************************
 *
 *  Geometry Engine Polygon Parsers
 *
 *******************************************/

/* Parse Polygons: Normals Present, No Specular case */
void Model2Video::geo_parse_np_ns(geo_state &geo, const u32 *input, u32 count)
{
	raster_state *raster = geo.raster;
	poly_vertex point, normal;
	u32  attr, i;

	/* read the 1st point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* read the 2nd point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* loop through the following links */
	for (i = 0; i < count; i++)
	{
		/* read in the attributes */
		attr = *input++;

		/* push to the 3d rasterizer */
		model2_3d_push(raster, attr & 0x0003ffff);

		/* read in the normal */
		normal.x = u2f(*input++);
		normal.y = u2f(*input++);
		normal.pz = u2f(*input++);

		/* transform with the current matrix */
		transform_vector(&normal, geo.matrix);
		if (m_normal_scale != 1.f) normal.x *= m_normal_scale, normal.y *= m_normal_scale, normal.pz *= m_normal_scale;   /* HELICOPTER IN FRONT */

		if ((attr & 3) != 0) /* quad or triangle */
		{
			float               dotl, dotp, luminance, distance;
			float               coef, face;
			int32_t               luma;
			texture_parameter * texparam;

			/* read in the next point */
			point.x = u2f(*input++);
			point.y = u2f(*input++);
			point.pz = u2f(*input++);

			/* transform with the current matrix */
			transform_point(&point, geo.matrix);

			/* calculate the dot product of the normal and the light vector */
			dotl = dot_product(normal, geo.light);

			/* calculate the dot product of the normal and the point */
			dotp = dot_product(normal, point);

			/* apply focus */
			apply_focus(geo, &point);

			/* determine whether this is the front or the back of the polygon */
			face = 0x100; /* rear */
			if (dotp >= 0) face = 0; /* front */

			/* get the texture parameters */
			texparam = &geo.texture_parameters[(attr>>18) & 0x1f];

			/* calculate luminance */
			if ((dotl * dotp) < 0) luminance = 0;
			else luminance = fabs(dotl);

			luminance = (luminance * texparam->diffuse) + texparam->ambient;
			const float unclamped = luminance;   /* HDR LIGHTING: the light past the board's white */
			luminance = std::clamp(luminance, 0.0f, 255.0f);
			if (m_flash_on) luminance = std::max(luminance, flash_luminance(normal, dotp, *texparam));   /* STEADY LIGHT */
			m_light_next = texparam->diffuse > 0 ? int(std::clamp(std::max(unclamped, luminance), 0.0f, 4095.0f)) : LIGHT_UNLIT;
			if (m_sun_shading) m_shade_next = int(texparam->diffuse > 0 ? std::clamp(texparam->ambient, 0.0f, 255.0f) : luminance * (m_test_unlit_shade ? 0.45f : 1.f));   /* SUN shadows (Sun: none on the unlit; TEMP F8 test) */
			if (m_sun_shading && m_sun_share < 1.f && (texparam->diffuse > 0 || m_test_unlit_shade)) sun_fade(luminance, normal, dotp, *texparam, (attr >> 18) & 0x1f, false);   /* SUN indoors (not the unlit: Sun; TEMP F8 test) */

			luma = (int32_t)luminance;

			/* add the face bit to the luma */
			luma += face;

			/* extract distance coefficient */
			coef = geo.coef_table[attr>>27];

			/* calculate texture level of detail */
			distance = coef * fabs(dotp) * geo.lod;

			/* push to the 3d rasterizer */
			model2_3d_push(raster, luma << 15);
			model2_3d_push(raster, f2u(distance) >> 8);
			model2_3d_push(raster, f2u(point.x) >> 8);
			model2_3d_push(raster, f2u(point.y) >> 8);
			model2_3d_push(raster, f2u(point.pz) >> 8);

			/* if it's a quad, push one more point */
			if (attr & 1)
			{
				/* read in the next point */
				point.x = u2f(*input++);
				point.y = u2f(*input++);
				point.pz = u2f(*input++);

				/* transform with the current matrix */
				transform_point(&point, geo.matrix);

				/* apply focus */
				apply_focus(geo, &point);

				/* push to the 3d rasterizer */
				model2_3d_push(raster, f2u(point.x) >> 8);
				model2_3d_push(raster, f2u(point.y) >> 8);
				model2_3d_push(raster, f2u(point.pz) >> 8);
			}
			else /* triangle */
			{
				/* skip the next 3 points */
				input += 3;
			}
		}
		else /* we're done */
		{
			break;
		}
	}

	/* notify the 3d rasterizer we're done */
	model2_3d_push(raster, 0);
}

/* Parse Polygons: Normals Present, Specular case */
void Model2Video::geo_parse_np_s(geo_state &geo, const u32 *input, u32 count)
{
	raster_state *raster = geo.raster;
	poly_vertex point, normal;
	u32  attr, i;

	/* read the 1st point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* read the 2nd point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* loop through the following links */
	for (i = 0; i < count; i++)
	{
		/* read in the attributes */
		attr = *input++;

		/* push to the 3d rasterizer */
		model2_3d_push(raster, attr & 0x0003ffff);

		/* read in the normal */
		normal.x = u2f(*input++);
		normal.y = u2f(*input++);
		normal.pz = u2f(*input++);

		/* transform with the current matrix */
		transform_vector(&normal, geo.matrix);
		if (m_normal_scale != 1.f) normal.x *= m_normal_scale, normal.y *= m_normal_scale, normal.pz *= m_normal_scale;   /* HELICOPTER IN FRONT */

		if ((attr & 3) != 0) /* quad or triangle */
		{
			float               dotl, dotp, luminance, distance, specular;
			float               coef, face;
			int32_t             luma;
			texture_parameter * texparam;

			/* read in the next point */
			point.x = u2f(*input++);
			point.y = u2f(*input++);
			point.pz = u2f(*input++);

			/* transform with the current matrix */
			transform_point(&point, geo.matrix);

			/* calculate the dot product of the normal and the light vector */
			dotl = dot_product(normal, geo.light);

			/* calculate the dot product of the normal and the point */
			dotp = dot_product(normal, point);

			/* apply focus */
			apply_focus(geo, &point);

			/* determine whether this is the front or the back of the polygon */
			face = 0x100; /* rear */
			if (dotp >= 0) face = 0; /* front */

			/* get the texture parameters */
			texparam = &geo.texture_parameters[(attr>>18) & 0x1f];

			/* calculate luminance and specular */
			if ((dotl * dotp) < 0) luminance = 0;
			else luminance = fabs(dotl);

			specular = ((2*dotl) * normal.pz) - geo.light.pz;
			if (specular < 0) specular = 0;
			if (texparam->specular_control == 0) specular = 0;
			if ((texparam->specular_control >> 1) != 0) specular *= specular;
			if ((texparam->specular_control >> 2) != 0) specular *= specular;
			if (((texparam->specular_control+1) >> 3) != 0) specular *= specular;

			specular *= texparam->specular_scale;

			luminance = (luminance * texparam->diffuse) + texparam->ambient + specular;
			const float unclamped = luminance;   /* HDR LIGHTING: the light past the board's white */
			luminance = std::clamp(luminance, 0.0f, 255.0f);
			if (m_flash_on) luminance = std::max(luminance, flash_luminance(normal, dotp, *texparam));   /* STEADY LIGHT */
			m_light_next = texparam->diffuse > 0 ? int(std::clamp(std::max(unclamped, luminance), 0.0f, 4095.0f)) : LIGHT_UNLIT;
			if (m_sun_shading) m_shade_next = int(texparam->diffuse > 0 ? std::clamp(texparam->ambient, 0.0f, 255.0f) : luminance * (m_test_unlit_shade ? 0.45f : 1.f));   /* SUN shadows (Sun: none on the unlit; TEMP F8 test) */
			if (m_sun_shading && m_sun_share < 1.f && (texparam->diffuse > 0 || m_test_unlit_shade)) sun_fade(luminance, normal, dotp, *texparam, (attr >> 18) & 0x1f, true);   /* SUN indoors (not the unlit: Sun; TEMP F8 test) */

			luma = (int32_t)luminance;

			/* add the face bit to the luma */
			luma += face;

			/* extract distance coefficient */
			coef = geo.coef_table[attr>>27];

			/* calculate texture level of detail */
			distance = coef * fabs(dotp) * geo.lod;

			/* push to the 3d rasterizer */
			model2_3d_push(raster, luma << 15);
			model2_3d_push(raster, f2u(distance) >> 8);
			model2_3d_push(raster, f2u(point.x) >> 8);
			model2_3d_push(raster, f2u(point.y) >> 8);
			model2_3d_push(raster, f2u(point.pz) >> 8);

			/* if it's a quad, push one more point */
			if (attr & 1)
			{
				/* read in the next point */
				point.x = u2f(*input++);
				point.y = u2f(*input++);
				point.pz = u2f(*input++);

				/* transform with the current matrix */
				transform_point(&point, geo.matrix);

				/* apply focus */
				apply_focus(geo, &point);

				/* push to the 3d rasterizer */
				model2_3d_push(raster, f2u(point.x) >> 8);
				model2_3d_push(raster, f2u(point.y) >> 8);
				model2_3d_push(raster, f2u(point.pz) >> 8);
			}
			else /* triangle */
			{
				/* skip the next 3 points */
				input += 3;
			}
		}
		else /* we're done */
		{
			break;
		}
	}

	/* notify the 3d rasterizer we're done */
	model2_3d_push(raster, 0);
}

/* Parse Polygons: No Normals, No Specular case */
void Model2Video::geo_parse_nn_ns(geo_state &geo, const u32 *input, u32 count)
{
	raster_state *raster = geo.raster;
	poly_vertex point, normal, p0, p1, p2, p3;
	u32  attr, i;

	/* read the 1st point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* save for normal calculation */
	p0.x = point.x; p0.y = point.y; p0.pz = point.pz;

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* read the 2nd point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* save for normal calculation */
	p1.x = point.x; p1.y = point.y; p1.pz = point.pz;

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* loop through the following links */
	for (i = 0; i < count; i++)
	{
		/* read in the attributes */
		attr = *input++;

		/* push to the 3d rasterizer */
		model2_3d_push(raster, attr & 0x0003ffff);

		if ((attr & 3) != 0) /* quad or triangle */
		{
			float               dotl, dotp, luminance, distance;
			float               coef, face;
			int32_t             luma;
			texture_parameter * texparam;

			/* Skip normal */
			input += 3;

			/* read in the next point */
			point.x = u2f(*input++);
			point.y = u2f(*input++);
			point.pz = u2f(*input++);

			/* transform with the current matrix */
			transform_point(&point, geo.matrix);

			/* save for normal calculation */
			p2.x = point.x; p2.y = point.y; p2.pz = point.pz;

			/* compute the normal */
			vector_cross3(&normal, &p0, &p1, &p2);

			/* normalize it */
			normalize_vector(&normal);

			/* calculate the dot product of the normal and the light vector */
			dotl = dot_product(normal, geo.light);

			/* calculate the dot product of the normal and the point */
			dotp = dot_product(normal, point);

			/* apply focus */
			apply_focus(geo, &point);

			/* determine whether this is the front or the back of the polygon */
			face = 0x100; /* rear */
			if (dotp >= 0) face = 0; /* front */

			/* get the texture parameters */
			texparam = &geo.texture_parameters[(attr>>18) & 0x1f];

			/* calculate luminance */
			if ((dotl * dotp) < 0) luminance = 0;
			else luminance = fabs(dotl);

			luminance = (luminance * texparam->diffuse) + texparam->ambient;
			const float unclamped = luminance;   /* HDR LIGHTING: the light past the board's white */
			luminance = std::clamp(luminance, 0.0f, 255.0f);
			if (m_flash_on) luminance = std::max(luminance, flash_luminance(normal, dotp, *texparam));   /* STEADY LIGHT */
			m_light_next = texparam->diffuse > 0 ? int(std::clamp(std::max(unclamped, luminance), 0.0f, 4095.0f)) : LIGHT_UNLIT;
			if (m_sun_shading) m_shade_next = int(texparam->diffuse > 0 ? std::clamp(texparam->ambient, 0.0f, 255.0f) : luminance * (m_test_unlit_shade ? 0.45f : 1.f));   /* SUN shadows (Sun: none on the unlit; TEMP F8 test) */
			if (m_sun_shading && m_sun_share < 1.f && (texparam->diffuse > 0 || m_test_unlit_shade)) sun_fade(luminance, normal, dotp, *texparam, (attr >> 18) & 0x1f, false);   /* SUN indoors (not the unlit: Sun; TEMP F8 test) */

			luma = (int32_t)luminance;

			/* add the face bit to the luma */
			luma += face;

			/* extract distance coefficient */
			coef = geo.coef_table[attr>>27];

			/* calculate texture level of detail */
			distance = coef * fabs(dotp) * geo.lod;

			/* push to the 3d rasterizer */
			model2_3d_push(raster, luma << 15);
			model2_3d_push(raster, f2u(distance) >> 8);
			model2_3d_push(raster, f2u(point.x) >> 8);
			model2_3d_push(raster, f2u(point.y) >> 8);
			model2_3d_push(raster, f2u(point.pz) >> 8);

			/* if it's a quad, push one more point */
			if (attr & 1)
			{
				/* read in the next point */
				point.x = u2f(*input++);
				point.y = u2f(*input++);
				point.pz = u2f(*input++);

				/* transform with the current matrix */
				transform_point(&point, geo.matrix);

				/* save for normal calculation */
				p3.x = point.x; p3.y = point.y; p3.pz = point.pz;

				/* apply focus */
				apply_focus(geo, &point);

				/* push to the 3d rasterizer */
				model2_3d_push(raster, f2u(point.x) >> 8);
				model2_3d_push(raster, f2u(point.y) >> 8);
				model2_3d_push(raster, f2u(point.pz) >> 8);
			}
			else
			{
				/* skip the next 3 points */
				input += 3;

				/* for triangles, the rope of P1(n) is achieved by P0(n-1) (linktype 3) */
				p3.x = p2.x; p3.y = p2.y; p3.pz = p2.pz;
			}
		}
		else /* we're done */
		{
			break;
		}

		/* link type */
		switch ((attr>>8) & 3)
		{
			case 0:
			case 2:
			{
				/* reuse P0(n) and P1(n) */
				p0.x = p2.x; p0.y = p2.y; p0.pz = p2.pz;
				p1.x = p3.x; p1.y = p3.y; p1.pz = p3.pz;
			}
			break;

			case 1:
			{
				/* reuse P0(n-1) and P0(n) */
				p1.x = p2.x; p1.y = p2.y; p1.pz = p2.pz;
			}
			break;

			case 3:
			{
				/* reuse P1(n-1) and P1(n) */
				p0.x = p3.x; p0.y = p3.y; p0.pz = p3.pz;
			}
			break;
		}
	}

	/* notify the 3d rasterizer we're done */
	model2_3d_push(raster, 0);
}

/* Parse Polygons: No Normals, Specular case */
void Model2Video::geo_parse_nn_s(geo_state &geo, const u32 *input, u32 count)
{
	raster_state *raster = geo.raster;
	poly_vertex point, normal, p0, p1, p2, p3;
	u32  attr, i;

	/* read the 1st point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* save for normal calculation */
	p0.x = point.x; p0.y = point.y; p0.pz = point.pz;

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* read the 2nd point */
	point.x = u2f(*input++);
	point.y = u2f(*input++);
	point.pz = u2f(*input++);

	/* transform with the current matrix */
	transform_point(&point, geo.matrix);

	/* save for normal calculation */
	p1.x = point.x; p1.y = point.y; p1.pz = point.pz;

	/* apply focus */
	apply_focus(geo, &point);

	/* push it to the 3d rasterizer */
	model2_3d_push(raster, f2u(point.x) >> 8);
	model2_3d_push(raster, f2u(point.y) >> 8);
	model2_3d_push(raster, f2u(point.pz) >> 8);

	/* loop through the following links */
	for (i = 0; i < count; i++)
	{
		/* read in the attributes */
		attr = *input++;

		/* push to the 3d rasterizer */
		model2_3d_push(raster, attr & 0x0003ffff);

		if ((attr & 3) != 0) /* quad or triangle */
		{
			float               dotl, dotp, luminance, distance, specular;
			float               coef, face;
			int32_t             luma;
			texture_parameter * texparam;

			/* Skip normal */
			input += 3;

			/* read in the next point */
			point.x = u2f(*input++);
			point.y = u2f(*input++);
			point.pz = u2f(*input++);

			/* transform with the current matrix */
			transform_point(&point, geo.matrix);

			/* save for normal calculation */
			p2.x = point.x; p2.y = point.y; p2.pz = point.pz;

			/* compute the normal */
			vector_cross3(&normal, &p0, &p1, &p2);

			/* normalize it */
			normalize_vector(&normal);

			/* calculate the dot product of the normal and the light vector */
			dotl = dot_product(normal, geo.light);

			/* calculate the dot product of the normal and the point */
			dotp = dot_product(normal, point);

			/* apply focus */
			apply_focus(geo, &point);

			/* determine whether this is the front or the back of the polygon */
			face = 0x100; /* rear */
			if (dotp >= 0) face = 0; /* front */

			/* get the texture parameters */
			texparam = &geo.texture_parameters[(attr>>18) & 0x1f];

			/* calculate luminance and specular */
			if ((dotl * dotp) < 0) luminance = 0;
			else luminance = fabs(dotl);

			specular = ((2*dotl) * normal.pz) - geo.light.pz;
			if (specular < 0) specular = 0;
			if (texparam->specular_control == 0) specular = 0;
			if ((texparam->specular_control >> 1) != 0) specular *= specular;
			if ((texparam->specular_control >> 2) != 0) specular *= specular;
			if (((texparam->specular_control+1) >> 3) != 0) specular *= specular;

			specular *= texparam->specular_scale;

			luminance = (luminance * texparam->diffuse) + texparam->ambient + specular;
			const float unclamped = luminance;   /* HDR LIGHTING: the light past the board's white */
			luminance = std::clamp(luminance, 0.0f, 255.0f);
			if (m_flash_on) luminance = std::max(luminance, flash_luminance(normal, dotp, *texparam));   /* STEADY LIGHT */
			m_light_next = texparam->diffuse > 0 ? int(std::clamp(std::max(unclamped, luminance), 0.0f, 4095.0f)) : LIGHT_UNLIT;
			if (m_sun_shading) m_shade_next = int(texparam->diffuse > 0 ? std::clamp(texparam->ambient, 0.0f, 255.0f) : luminance * (m_test_unlit_shade ? 0.45f : 1.f));   /* SUN shadows (Sun: none on the unlit; TEMP F8 test) */
			if (m_sun_shading && m_sun_share < 1.f && (texparam->diffuse > 0 || m_test_unlit_shade)) sun_fade(luminance, normal, dotp, *texparam, (attr >> 18) & 0x1f, true);   /* SUN indoors (not the unlit: Sun; TEMP F8 test) */

			luma = (int32_t)luminance;

			/* add the face bit to the luma */
			luma += face;

			/* extract distance coefficient */
			coef = geo.coef_table[attr>>27];

			/* calculate texture level of detail */
			distance = coef * fabs(dotp) * geo.lod;

			/* push to the 3d rasterizer */
			model2_3d_push(raster, luma << 15);
			model2_3d_push(raster, f2u(distance) >> 8);
			model2_3d_push(raster, f2u(point.x) >> 8);
			model2_3d_push(raster, f2u(point.y) >> 8);
			model2_3d_push(raster, f2u(point.pz) >> 8);

			/* if it's a quad, push one more point */
			if (attr & 1)
			{
				/* read in the next point */
				point.x = u2f(*input++);
				point.y = u2f(*input++);
				point.pz = u2f(*input++);

				/* transform with the current matrix */
				transform_point(&point, geo.matrix);

				/* save for normal calculation */
				p3.x = point.x; p3.y = point.y; p3.pz = point.pz;

				/* apply focus */
				apply_focus(geo, &point);

				/* push to the 3d rasterizer */
				model2_3d_push(raster, f2u(point.x) >> 8);
				model2_3d_push(raster, f2u(point.y) >> 8);
				model2_3d_push(raster, f2u(point.pz) >> 8);
			}
			else
			{
				/* skip the next 3 points */
				input += 3;

				/* for triangles, the rope of P1(n) is achieved by P0(n-1) (linktype 3) */
				p3.x = p2.x; p3.y = p2.y; p3.pz = p2.pz;
			}
		}
		else /* we're done */
		{
			break;
		}

		/* link type */
		switch ((attr>>8) & 3)
		{
			case 0:
			case 2:
			{
				/* reuse P0(n) and P1(n) */
				p0.x = p2.x; p0.y = p2.y; p0.pz = p2.pz;
				p1.x = p3.x; p1.y = p3.y; p1.pz = p3.pz;
			}
			break;

			case 1:
			{
				/* reuse P0(n-1) and P0(n) */
				p1.x = p2.x; p1.y = p2.y; p1.pz = p2.pz;
			}
			break;

			case 3:
			{
				/* reuse P1(n-1) and P1(n) */
				p0.x = p3.x; p0.y = p3.y; p0.pz = p3.pz;
			}
			break;
		}
	}

	/* notify the 3d rasterizer we're done */
	model2_3d_push(raster, 0);
}

/*******************************************
 *
 *  Geometry Engine Commands
 *
 *******************************************/

/* Command 00: NOP */
const u32 *Model2Video::geo_nop(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* VC2 wide screen: the scenery for the sides begins or ends. After it, the geometrizer is as
	 * the game's own last object left it (a polygon can take the z of the one before); the
	 * frame's z range keeps what the side scenery added */
	SideSceneryKeep &k = m_side_keep;
	if (m_side_scenery && (opcode & 0xfffff & ~(screen::EXTRA_ID_MASK | screen::EXTRA_WAS_OWN)) == screen::EXTRA_ID)
	{
		m_extra_id = screen::EXTRA_ID | (opcode & screen::EXTRA_ID_MASK);
		m_extra_was_own = (opcode & screen::EXTRA_WAS_OWN) != 0;
	}
	else if ((opcode & 0xfffff) == screen::EXTRA_BEGIN && !m_side_scenery)
	{
		m_side_scenery = true;
		m_extra_id = 0;
		k.polygon_z = raster->polygon_z; k.center_sel = raster->center_sel;
		k.reverse = raster->reverse; k.window = raster->cur_window; std::copy(geo.matrix, geo.matrix + 12, k.matrix);
		k.focus = geo.focus; k.light = geo.light; k.lod = geo.lod; k.mode = geo.mode;
	}
	else if ((opcode & 0xfffff) == screen::EXTRA_END && m_side_scenery)
	{
		m_side_scenery = false;
		raster->polygon_z = k.polygon_z; raster->center_sel = k.center_sel;
		raster->reverse = k.reverse; raster->cur_window = k.window; std::copy(k.matrix, k.matrix + 12, geo.matrix);
		geo.focus = k.focus; geo.light = k.light; geo.lod = k.lod; geo.mode = k.mode;
	}
	else if ((opcode & 0xfffff & ~screen::WORLD_SIDE_KEY) == screen::WORLD_SIDE && !m_side_scenery)
		add_world_side(geo, int(opcode & screen::WORLD_SIDE_KEY));   /* WORLD MAP: the sides' scenery is ours to add */

	/* push the opcode to the 3d rasterizer */
	model2_3d_push(raster, opcode >> 23);

	return input;
}

/* HELICOPTER IN FRONT. In FILE 1's car chase (stage 0, area 3 of the stage select's count: 2
 * from 0 at 0x502014; route 0x5060ec 0, the one taken when no sign is shot) the game flies its
 * helicopter beside the players' car, about 106 units from the camera, and as the road bends to
 * the left (the camera's ride, 0x5060c8, from about 8000 to 8055) the white office block's corner
 * comes in front of it, up to 13 units nearer: the helicopter flies through the building. The
 * board's sort hid it (one depth a polygon) only now and then; with REAL DEPTH it goes inside the
 * building and comes out of it. Over that stretch it is drawn at PULL of its distance and as much
 * smaller, so it is on the screen where the game puts it, as big, and in front of the building
 * (each pixel of it the building hid needs at most 0.885 of its distance; snap_16686 and a
 * --debug-jump 1 3 8 ride measured), easing in and out over RAMP. Nothing
 * else of the scene lies between the two depths then (checked over the whole chase: the
 * helicopter goes behind lamp posts, the overpass's railing and the truck's door elsewhere, and
 * stays behind them). */
static float helicopter_pull(const u8 *work)
{
	constexpr float PULL = 0.85f;
	constexpr int32_t FIRST = 7995, LAST = 8065, RAMP = 20;   /* the camera's ride */
	if (!work) return 1.f;
	int32_t stage, area, route, ride;
	std::memcpy(&stage, work + 0x2010, 4);     /* 0x502010: FILE 1 */
	std::memcpy(&area, work + 0x2014, 4);      /* 0x502014 */
	std::memcpy(&route, work + 0x60ec, 4);     /* 0x5060ec */
	std::memcpy(&ride, work + 0x60c8, 4);      /* 0x5060c8 */
	if (stage != 0 || area != 2 || route != 0) return 1.f;
	const float in = std::clamp(float(ride - (FIRST - RAMP)) / RAMP, 0.f, 1.f);
	const float out = std::clamp(float((LAST + RAMP) - ride) / RAMP, 0.f, 1.f);
	return 1.f - (1.f - PULL) * std::min(in, out);
}

/* its objects (polygon ROM): six models, one of them twice */
static bool helicopter_part(u32 oba)
{
	switch (oba)
	{
	case 0x0086be36: case 0x0086bc7c: case 0x0086bd6d: case 0x0086bc35: case 0x0086bb2f: case 0x0086bbb2: return true;
	default: return false;
	}
}

/* SCENE: an object as an instance of the list being parsed, with the geometrizer as it is now
 * (light, lens, texture parameters, window): the game's own (geo_object_data), or one of the
 * world's that we add (add_world_side) */
scene::Instance &Model2Video::scene_instance(geo_state &geo, u32 command, u32 tpa, u32 tha, u32 oba, u32 links, const float *matrix, float scale, float lod, u32 tag)
{
	raster_state *raster = geo.raster;
	scene::Setup now;
	for (int i = 0; i < 32; i++)
	{
		const texture_parameter &tp = geo.texture_parameters[i];
		now.shade[i].diffuse = tp.diffuse, now.shade[i].ambient = tp.ambient, now.shade[i].specular_control = tp.specular_control, now.shade[i].specular_scale = tp.specular_scale;
		now.lod[i] = geo.coef_table[i];
	}
	if (m_scene.setups.empty() || std::memcmp(&m_scene.setups.back(), &now, sizeof now) != 0) m_scene.setups.push_back(now);
	scene::Instance &in = m_scene.instances.emplace_back();
	in.model = oba, in.links = links, in.texture_points = tpa, in.texture_headers = tha, in.command = command;
	std::copy(matrix, matrix + 12, in.matrix);
	in.scale = scale;
	in.light[0] = geo.light.x, in.light[1] = geo.light.y, in.light[2] = geo.light.pz;
	in.focus[0] = geo.focus.x, in.focus[1] = geo.focus.y;
	in.lod = lod;
	in.setup = u32(m_scene.setups.size() - 1);
	in.mode = u8(geo.mode & 3), in.window = u8(raster->cur_window), in.center = u8(raster->center_sel), in.reverse = raster->reverse != 0;
	in.depth_adjust = raster->z_adjust;
	in.depth_before = raster->polygon_z;
	in.tag = tag;
	in.first_polygon = raster->poly_list_index;
	SceneMore &more = m_scene_more.emplace_back();
	if (m_scene_draw) scene_faces_for(in, more);
	return in;
}

/* Command 01: Object Data */
const u32 *Model2Video::geo_object_data(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;
	u32  tpa = *input++;     /* Texture Point Address */
	u32  tha = *input++;     /* Texture Header Address */
	u32  oba = *input++;     /* Object Address */
	u32  obc = *input++;     /* Object Count */

	u32 const *obp;          /* Object Pointer */

	/* HELICOPTER IN FRONT: its parts nearer the camera and as much smaller (the whole matrix
	 * scaled: on the screen each corner is where it was); the normals keep the game's length and
	 * the texture's level of detail its distance, so its light and look are the game's too */
	float game_matrix[12];
	const float game_lod = geo.lod;
	const bool pulled = m_heli_pull < 1.f && helicopter_part(oba);
	if (pulled)
	{
		std::copy(geo.matrix, geo.matrix + 12, game_matrix);
		for (float &m : geo.matrix) m *= m_heli_pull;
		geo.lod /= m_heli_pull;
		m_normal_scale = 1.f / m_heli_pull;
	}

	/* SCENE: the object as the game gave it, before the board's path makes its polygons */
	const size_t scene_at = m_scene.instances.size();
	scene_instance(geo, opcode >> 23, tpa, tha, oba, obc ? obc : 0xfffff, pulled ? game_matrix : geo.matrix, pulled ? m_heli_pull : 1.f, game_lod,
	               m_side_scenery ? (m_extra_id ? m_extra_id : screen::EXTRA_ID) : 0);
	if (m_scene_check.on) m_scene_check.words.clear(), m_push_log = &m_scene_check.words;

	/* SCENE DRAWN on its own (m_scene_only): the object goes to the picture as an instance, with
	 * its faces as they are in m_gpu_faces, and nothing reads its polygons: the board's path is
	 * left out for it, all but the sort depth it would leave behind */
	const bool whole = m_scene_only && m_scene_draw && m_scene_more[scene_at].faces && !m_scene_check.on && !m_side_scenery;

	/* push the initial set of data to the 3d rasterizer */
	m_motion->begin_object(uint64_t(oba) << 24 ^ uint64_t(tha) << 4 ^ tpa, oba, true, m_geo->matrix, m_geo->focus);   /* MOTION SMOOTH */
	m_scene_more.back().object = m_motion->object();
	m_motion->whole(m_motion->object(), m_scene_more.back().faces, m_scene_more.back().box);
	if (!whole)
	{
		model2_3d_push(raster, opcode >> 23);
		model2_3d_push(raster, tpa);
		model2_3d_push(raster, tha);
	}

	/* select where we're reading polygon information from */
	if (oba & 0x01000000)
	{
		/* Fast polygon RAM */
		obp = &geo.polygon_ram1[oba & 0x7fff];
	}
	else if (oba & 0x00800000)
	{
		/* Polygon ROM */
		obp = &geo.polygon_rom[oba & geo.polygon_rom_mask];
	}
	else
	{
		/* Slow Polygon RAM */
		obp = &geo.polygon_ram0[oba & 0x7fff];
	}

	// if count == 0 then rolls over to max size
	// Virtual On & Gunblade NY
	if (obc == 0)
		obc = 0xfffff;

	const u32 first = raster->poly_list_index;   /* VC2 wide screen */
	m_extra_casters = m_casters.size();          /* (SUN shadows) */
	/* STEADY LIGHT: an explosion's light (another, up to 15 times as strong, towards the blast)
	 * only adds to the world's: the faces turned away from the blast lost the world's light and
	 * the scenery behind went dark until the blast was over */
	const poly_vertex game_light = geo.light;
	const bool world = std::fabs(geo.light.x - 0.5774f) < 0.01f && std::fabs(geo.light.y + 0.5774f) < 0.01f && std::fabs(geo.light.pz - 0.5774f) < 0.01f;
	m_flash_on = m_steady_light && !world && (geo.light.x != 0.f || geo.light.y != 0.f || geo.light.pz != 0.f);
	if (m_flash_on) m_flash_light = geo.light, geo.light.x = 0.5774f, geo.light.y = -0.5774f, geo.light.pz = 0.5774f;
	if (m_flash_on) { float *f = m_scene_more[scene_at].flash; f[0] = m_flash_light.x, f[1] = m_flash_light.y, f[2] = m_flash_light.pz, f[3] = 1.f; }   /* SCENE DRAWN */
	/* SUN: the world's light (the game's, the same in every stage) replaced by the sun's */
	float (&ambient)[32] = m_game_ambient;
	const bool sun = m_sun_ready && (world || m_flash_on);
	/* the window's lens, to take the corners back into the camera's space: SUN shadows, and REAL
	 * DEPTH's what lies flat and which way a face looks, so with SUN off too (kept only under the
	 * sun's light, every face of ARCADE ORIGINAL looked at the camera: its floors and ceilings
	 * stood, and a jewellery's ceiling hid the lamps set into it in FILE 1) */
	if (geo.focus.x != 0.f && geo.focus.y != 0.f) m_sun_focus[m_raster->cur_window & 0xff][0] = geo.focus.x, m_sun_focus[m_raster->cur_window & 0xff][1] = geo.focus.y;
	if (sun)
	{
		geo.light = m_sun_light;
		m_sun_shading = true;
		m_scene_more[scene_at].casts = true;   /* SCENE DRAWN */
		for (int i = 0; i < 32; i++)   /* the ambient of the lit ones: the unlit (diffuse 0) shine as they are */
			{
				ambient[i] = geo.texture_parameters[i].ambient;
				if (geo.texture_parameters[i].diffuse > 0) geo.texture_parameters[i].ambient = geo.texture_parameters[i].ambient * m_sun.ambient + geo.texture_parameters[i].diffuse * m_sun.fill;
			}
	}
	if (whole)
	{
		raster->polygon_z = scene::depth_after(m_gpu_faces.data() + m_scene_more[scene_at].first_face, m_scene_more[scene_at].faces, geo.matrix, raster->polygon_z);
		m_scene_left += m_scene_more[scene_at].faces;
	}
	else switch (geo.mode & 3)
	{
		/* Normals present, No Specular */
		case 0: geo_parse_np_ns(geo, obp, obc); break;

		/* Normals present, Specular */
		case 1: geo_parse_np_s(geo, obp, obc); break;

		/* No Normals present, No Specular */
		case 2: geo_parse_nn_ns(geo, obp, obc); break;

		/* No Normals present, Specular */
		case 3: geo_parse_nn_s(geo, obp, obc); break;
	}
	geo.light = game_light;
	m_push_log = nullptr;
	m_scene.instances[scene_at].polygons = raster->poly_list_index - m_scene.instances[scene_at].first_polygon;   /* SCENE */
	if (m_scene_check.on) scene_check(m_scene.instances[scene_at], m_flash_on || sun);
	m_flash_on = false;
	m_light_next = LIGHT_GIVEN;   /* HDR LIGHTING: the polygons from now on given their luma as it is */
	if (sun)
	{
		m_sun_shading = false, m_shade_next = -1;
		for (int i = 0; i < 32; i++) geo.texture_parameters[i].ambient = ambient[i];
	}
	if (m_side_scenery) keep_if_aside(first);
	if (whole) inside_to_come(geo, oba, sun);
	if (pulled)
	{
		std::copy(game_matrix, game_matrix + 12, geo.matrix);
		geo.lod = game_lod;
		m_normal_scale = 1.f;
	}

	/* move by 4 parameters */
	return input;
}

/* INSIDES TO COME (SCENE DRAWN on its own): what the game shows from outside only, whose inside
 * it makes at the very list the camera goes in. FILE 3's train: from the platform its car is a
 * shell with the far wall's inner side and no ceiling (a roof seen from above only), so through
 * the open door the station showed where the ceiling is, until the camera was inside. The inside
 * model stands in the same place as the shell (the game puts it there with the same matrix the
 * list after the shell's last), so it is drawn along with the shell from the first, after it,
 * and its shadow with it */
void Model2Video::inside_to_come(geo_state &geo, u32 oba, bool sun)
{
	static constexpr struct { u32 outside, inside; } INSIDES[] = {{0x980, 0x97f}};   /* FILE 3: the subway car */
	for (const auto &[outside, inside] : INSIDES)
	{
		if (MODELS + 16 * size_t(std::max(outside, inside)) + 16 > m_data_rom_size) continue;
		u32 shell[4], words[4];
		std::memcpy(shell, m_data_rom + MODELS + 16 * size_t(outside), 16);
		if (shell[3] != oba) continue;
		std::memcpy(words, m_data_rom + MODELS + 16 * size_t(inside), 16);
		const size_t at = m_scene.instances.size();
		scene_instance(geo, 1, words[1], words[2], words[3], 0xfffff, geo.matrix, 1.f, geo.lod, 0);
		SceneMore &more = m_scene_more[at];
		if (!more.faces) continue;
		more.casts = sun;
		m_motion->begin_object(uint64_t(words[3]) << 24 ^ uint64_t(words[2]) << 4 ^ words[1], words[3], true, geo.matrix, geo.focus);   /* MOTION SMOOTH */
		more.object = m_motion->object();
		m_motion->whole(more.object, more.faces, more.box);
		geo.raster->polygon_z = scene::depth_after(m_gpu_faces.data() + more.first_face, more.faces, geo.matrix, geo.raster->polygon_z);
		m_scene_left += more.faces;
	}
}

/* VC2 wide screen: an object of the extra scenery (screen::EXTRA_BEGIN) whose polygons, from
 * `first` on, reach the board's 4:3 screen is taken out again: there the picture stays the one
 * the game made (the lists of other stretches hold things the game swaps, such as a door shut
 * and open). Each of its polygons went in at the head of its z's list, so they come out last
 * first.
 *
 * Unless it showed beside the 4:3 screen in one of the last lists (EXTRA_SHOWN): then it goes on
 * showing there, and only there (each polygon's viewport cut to the side it is at, a copy for the other side when
 * it is at both). Such a thing (a wall, a ceiling) reaches the 4:3 screen as the camera turns to
 * it, and the game's own list has it a few frames later, when its stretch begins: taken out, it
 * would go from the side for those frames and come back. The same for one the game's own list
 * had the frame before and left to the extra scenery as its stretch ended, still reaching a
 * little into the 4:3 screen as it goes out of sight at the side.
 *
 * Any other one is cut to the sides too, but only for now: once the list is whole, judge_aside
 * leaves it there if the game's own scenery hides what of it reaches the 4:3 screen, and takes
 * it out if that part would be seen. One that judge_aside found where the game shows nothing on
 * the 4:3 screen (the sky) is refused: left out from then on, at the sides too, until the game's
 * own list has it or it is not sent for EXTRA_FORGOTTEN lists. One the game left behind is never
 * refused, and judge_aside may give it back the 4:3 screen's edge too (the gap the game left). */
void Model2Video::keep_if_aside(u32 first)
{
	/* how far into the 4:3 screen one that the game's own list had the frame before may reach
	 * (board pixels): one going out of sight at the side as its stretch ends. Further in, the
	 * game took it away where it was seen (dressed again, swapped): it goes */
	constexpr float WAS_OWN_REACH = 48.f;
	raster_state *raster = m_raster.get();
	const u32 id = m_extra_id;
	const bool was_own = m_extra_was_own;
	m_extra_id = 0, m_extra_was_own = false;
	m_casters_id = id, m_casters_was_own = was_own;
	const auto leave_out = [&] {
		m_extra_left++;
		if (!m_scene_more.empty()) m_scene_more.back().aside = SceneMore::LEFT_OUT;   /* SCENE DRAWN */
		keep_casters_aside(false);
		for (u32 i = raster->poly_list_index; i-- > first;)
		{
			polygon &p = raster->poly_list[i];
			raster->poly_sorted_list[p.z] = (polygon *)p.next;
		}
		raster->poly_list_index = first;
	};
	if (id && was_own) m_extra_refused.erase(id);
	else if (const auto r = id ? m_extra_refused.find(id) : m_extra_refused.end(); r != m_extra_refused.end())
	{
		r->second = m_extra_list;
		leave_out();
		return;
	}
	if (id && !was_own && m_dressing && m_extra_dressed_out.count(id))
	{
		leave_out();
		return;
	}
	const auto span = [&](const polygon &p, float &x0, float &x1) {
		x0 = 1e30f, x1 = -1e30f;
		for (int k = 0; k < p.num_vertices; k++)
		{
			const float x = p.center[0] + p.v[k].x / (p.v[k].pz + std::numeric_limits<float>::min());
			x0 = std::min(x0, x); x1 = std::max(x1, x);
		}
	};
	bool inside = m_wide <= 0;
	float in0 = 1e30f, in1 = -1e30f;   /* how much of the 4:3 screen it takes, across */
	for (u32 i = first; i < raster->poly_list_index; i++)
	{
		const polygon &p = raster->poly_list[i];
		float x0, x1;
		span(p, x0, x1);
		/* the 4:3 screen in the polygon's viewport, which was widened by m_wide at each side */
		const float left = p.viewport[0] + m_wide, right = p.viewport[2] - m_wide;
		if (x1 > left && x0 < right)
		{
			inside = true;
			in0 = std::min(in0, std::max(x0, left)), in1 = std::max(in1, std::min(x1, right));
		}
	}
	if (!inside)
	{
		m_extra_kept++;
		if (id && raster->poly_list_index > first) m_extra_shown[id] = m_extra_list;
		keep_casters_aside(true);
		return;
	}
	const auto shown = m_extra_shown.find(id);
	const bool aside = was_own ? in1 - in0 <= WAS_OWN_REACH : shown != m_extra_shown.end();
	if (m_wide > 0 && id && (aside || !was_own))
	{
		if (aside) m_extra_sides++, m_extra_shown[id] = m_extra_list;
		m_extra_judged.push_back({id, first, 0, float(raster->poly_list[first].viewport[0] + m_wide), float(raster->poly_list[first].viewport[2] - m_wide), aside, was_own});
		m_extra_judged.back().instance = m_scene_more.size() - 1;   /* SCENE DRAWN: no pixel of it on the 4:3 screen */
		if (!m_scene_more.empty()) m_scene_more.back().aside = SceneMore::ITS_SIDES;
		const u32 last = raster->poly_list_index;
		m_extra_judged.back().last = last, m_extra_judged.back().saved = u32(m_extra_saved.size());
		for (u32 i = first; i < last; i++)
		{
			polygon &p = raster->poly_list[i];
			m_extra_saved.push_back({p.viewport[0], p.viewport[2]});
			float x0, x1;
			span(p, x0, x1);
			const int16_t left = int16_t(p.viewport[0] + m_wide - 1), right = int16_t(p.viewport[2] - m_wide + 1);
			const bool at_left = x0 < p.viewport[0] + m_wide, at_right = x1 > p.viewport[2] - m_wide;
			if (at_left && at_right && raster->poly_list_index < MAX_POLYGONS - 1)
			{
				polygon &copy = raster->poly_list[raster->poly_list_index++];
				copy = p;
				copy.viewport[0] = right;
				copy.next = raster->poly_sorted_list[copy.z];
				raster->poly_sorted_list[copy.z] = &copy;
			}
			if (at_left) p.viewport[2] = left;
			else if (at_right) p.viewport[0] = right;
			else p.viewport[2] = int16_t(p.viewport[0] - 1);   /* all of it on the 4:3 screen: nothing */
		}
		m_extra_judged.back().end = raster->poly_list_index;
		keep_casters_aside(aside);
		return;
	}
	leave_out();
}

/* VC2 wide screen: the extra objects keep_if_aside cut to the sides for now, judged with the list
 * whole. What of one reaches the 4:3 screen is looked at in a grid of points (6 x 6 a polygon): one where the
 * game's own scenery is nearer (its polygons in the same window that hide what is behind them:
 * not checkered ones such as glass, seen through) is hidden. One hidden there all over stays at
 * the sides and counts as shown (EXTRA_SHOWN): at the sides it only fills what the game leaves
 * out beyond its own 4:3 screen, and is the same whatever the camera does. One seen there is
 * taken out (its polygons' viewports emptied): the game shows something else at that place.
 *
 * One the game's own list did not have, judged now or already shown at the sides, that is seen
 * there where the game draws nothing at all (the back planes show: the sky) is refused
 * (keep_if_aside): the game shows the sky through that window, and at the side it was cut at
 * the 4:3 screen's edge, a wipe as the camera zoomed.
 *
 * snap_3384 (FILE 2's hall, the upper floor at the left of a 16:9 picture): the walls of another
 * stretch far behind the upper floor's back wall, which the game's wall hides on the 4:3 screen,
 * were left out until a zoom took them wholly beside the 4:3 screen and kept after: the windows
 * at the side went from the sky to those walls and back as the camera zoomed and turned. And
 * where its windows came onto the 4:3 screen (snap_3095), the sky there met the walls at the
 * side along the screen's edge */
void Model2Video::judge_aside()
{
	raster_state *raster = m_raster.get();
	const u32 n = raster->poly_list_index;
	struct Flat { float x[8], y[8], iz[8]; int k; float x0, x1, y0, y1; };
	/* a polygon on the screen (board pixels across, rows down) and 1/z at its corners */
	const auto flat = [this](const polygon &p, Flat &f) {
		f.k = std::min<int>(p.num_vertices, 8);
		f.x0 = f.y0 = 1e30f, f.x1 = f.y1 = -1e30f;
		for (int k = 0; k < f.k; k++)
		{
			const float depth = std::max(p.v[k].pz, 1e-6f);
			f.x[k] = p.center[0] + p.v[k].x / depth, f.y[k] = float(HEIGHT - p.center[1] + m_crtc_yoffset) - p.v[k].y / depth, f.iz[k] = 1.f / depth;
			f.x0 = std::min(f.x0, f.x[k]), f.x1 = std::max(f.x1, f.x[k]), f.y0 = std::min(f.y0, f.y[k]), f.y1 = std::max(f.y1, f.y[k]);
		}
	};
	/* 1/z at (x, y) if the point is inside it (a fan of triangles from corner 0), else -1 */
	const auto depth_at = [](const Flat &f, float x, float y) {
		if (x < f.x0 || x > f.x1 || y < f.y0 || y > f.y1) return -1.f;
		for (int k = 1; k + 1 < f.k; k++)
		{
			const float ax = f.x[0], ay = f.y[0], bx = f.x[k], by = f.y[k], cx = f.x[k + 1], cy = f.y[k + 1];
			const float d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
			if (std::fabs(d) < 1e-9f) continue;
			const float a = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d, b = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d, c = 1.f - a - b;
			if (a >= 0.f && b >= 0.f && c >= 0.f) return a * f.iz[0] + b * f.iz[k] + c * f.iz[k + 1];
		}
		return -1.f;
	};
	std::vector<char> theirs(n, 1);
	for (const Judged &j : m_extra_judged) std::fill(theirs.begin() + std::min(j.first, n), theirs.begin() + std::min(j.end, n), 0);
	/* those on the 4:3 screen, by the CELL x CELL squares of it they cover */
	constexpr int CELL = 16;
	float left = 1e30f, right = -1e30f;
	for (const Judged &j : m_extra_judged) left = std::min(left, j.left43), right = std::max(right, j.right43);
	const int cols = std::max(1, int(std::ceil((right - left) / CELL))), rows = (HEIGHT + CELL - 1) / CELL;
	std::vector<Flat> near;
	std::vector<u8> near_window;
	std::vector<std::vector<u32>> cells(size_t(cols) * rows);
	for (u32 i = 0; i < n; i++)
	{
		const polygon &p = raster->poly_list[i];
		if (!theirs[i] || (p.texheader[0] & 0x8000) || p.viewport[2] < p.viewport[0]) continue;
		Flat f;
		flat(p, f);
		const int c0 = std::max(0, int(std::floor((f.x0 - left) / CELL))), c1 = std::min(cols - 1, int(std::floor((f.x1 - left) / CELL)));
		const int r0 = std::max(0, int(std::floor(f.y0 / CELL))), r1 = std::min(rows - 1, int(std::floor(f.y1 / CELL)));
		if (c0 > c1 || r0 > r1) continue;
		for (int r = r0; r <= r1; r++)
			for (int c = c0; c <= c1; c++) cells[size_t(r) * cols + c].push_back(u32(near.size()));
		near.push_back(f);
		near_window.push_back(p.window);
	}
	constexpr int GRID = 48, SKY_SEEN = 6;
	constexpr float TWIN_DEPTH = 0.005f;   /* as near as it: 1/z within 0.5% */
	for (const Judged &j : m_extra_judged)
	{
		/* one the game's own list had and left behind as its stretch ended (m_left_behind: the
		 * frame before, or kept at the sides since) */
		const auto behind_it = m_left_behind.find(j.id);
		const bool left_behind = behind_it != m_left_behind.end() && behind_it->second == m_extra_list;
		if (j.own && !left_behind) continue;   /* (only kept out of the game's own scenery above) */
		/* each point of a grid over its polygons' part on the 4:3 screen: n x n of them, or one
		 * every `step` board pixels (at most GRID x GRID); counted when the game draws nothing
		 * nearer there (`seen`), and when it draws nothing there at all (`sky`) */
		int looked = 0;   /* the points look() found on its polygons */
		const auto look = [&](int fixed, float step, int &seen, int &sky) {
			seen = sky = looked = 0;
			for (u32 i = j.first; i < std::min(j.end, n) && sky < SKY_SEEN; i++)
			{
				const polygon &p = raster->poly_list[i];
				Flat f;
				flat(p, f);
				const float x0 = std::max(f.x0, j.left43), x1 = std::min(f.x1, j.right43);
				const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));   /* on the screen */
				if (x0 >= x1 || y0 >= y1) continue;
				const int nx = fixed ? fixed : std::clamp(int(std::ceil((x1 - x0) / step)), 1, GRID);
				const int ny = fixed ? fixed : std::clamp(int(std::ceil((y1 - y0) / step)), 1, GRID);
				for (int g = 0; g < nx * ny && sky < SKY_SEEN; g++)
				{
					const float x = x0 + (x1 - x0) * (g % nx + 0.5f) / nx, y = y0 + (y1 - y0) * (g / nx + 0.5f) / ny;
					const float iz = depth_at(f, x, y);
					if (iz < 0.f) continue;
					looked++;
					bool hidden = false, behind = false;   /* the game's own nearer, or farther */
					const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
					for (const u32 o : cells[size_t(r) * cols + c])
						if (!hidden && near_window[o] == p.window)
						{
							const float d = depth_at(near[o], x, y);
							hidden = d > iz * 1.001f, behind = behind || d >= 0.f;
						}
					seen += !hidden, sky += !hidden && !behind;
				}
			}
		};
		/* one left behind is no window onto the sky, whatever shows through on the 4:3 screen:
		 * the game took it away there itself as its stretch ended, though the camera still sees
		 * it, and on the 4:3 screen's edge its picture shows what is behind instead (FILE 3, the
		 * wall at the left as the camera turns into the corridor after the stairs: on the 4:3
		 * screen a strip at the edge saw the platform, and the side, where it was refused, a hole
		 * as wide as itself). It stays, and fills that gap too, drawn whole as the game drew it
		 * the frame before, unless the game's own scenery has something as near where it is on
		 * the 4:3 screen, at half its points or more: another dressing of that place (a door shut
		 * where it was open). (Fewer: where the game's walls meet it, a corner, as there.) */
		if (left_behind)
		{
			int points = 0, twins = 0;
			for (u32 i = j.first; i < std::min(j.last, n); i++)
			{
				const polygon &p = raster->poly_list[i];
				Flat f;
				flat(p, f);
				const float x0 = std::max(f.x0, j.left43), x1 = std::min(f.x1, j.right43);
				const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));
				if (x0 >= x1 || y0 >= y1) continue;
				for (int g = 0; g < 36; g++)
				{
					const float x = x0 + (x1 - x0) * (g % 6 + 0.5f) / 6, y = y0 + (y1 - y0) * (g / 6 + 0.5f) / 6;
					const float iz = depth_at(f, x, y);
					if (iz < 0.f) continue;
					points++;
					const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
					for (const u32 o : cells[size_t(r) * cols + c])
						if (near_window[o] == p.window)
							if (const float d = depth_at(near[o], x, y); d >= 0.f && std::fabs(d - iz) <= TWIN_DEPTH * iz) { twins++; break; }
				}
			}
			if (points && twins * 2 < points)
			{
				m_extra_filled++;
				if (j.instance < m_scene_more.size()) m_scene_more[j.instance].aside = SceneMore::WHOLE;   /* SCENE DRAWN */
				for (u32 i = j.first; i < std::min(j.last, n); i++)
				{
					polygon &p = raster->poly_list[i];
					const auto &v = m_extra_saved[j.saved + (i - j.first)];
					p.viewport[0] = v[0], p.viewport[2] = v[1];
				}
				for (u32 i = j.last; i < std::min(j.end, n); i++)   /* (the copies for the other side) */
				{
					polygon &p = raster->poly_list[i];
					p.viewport[2] = int16_t(p.viewport[0] - 1);
				}
			}
			continue;
		}
		/* seen: 6 x 6 points a polygon; the sky: a point every 2 board pixels (a window's pane is
		 * a few wide; a few points: not a crack between two of the game's polygons) */
		int seen = 0, sky = 0, unused = 0;
		look(0, 2.f, unused, sky);
		if (!j.kept && sky < SKY_SEEN) look(6, 0.f, seen, unused);
		const bool refuse = sky >= SKY_SEEN;
		if (refuse)
		{
			m_extra_refused[j.id] = m_extra_list;
			m_extra_shown.erase(j.id);
		}
		else if (j.kept)
		{
			/* one shown at the sides that now reaches across the whole 4:3 screen (a polygon of
			 * it at both sides) and would be seen at more than half its points there: it stands in
			 * front of what the game shows, another dressing of that place (FILE 2's right-hand
			 * route, the monitor room: a wall of another stretch just before the camera, at
			 * the sides only, hid the room there and left the 4:3 screen framed in it). It goes */
			if (j.end <= j.last) continue;
			int across = 0;
			look(6, 0.f, across, unused);
			if (across * 2 <= looked) continue;
			m_extra_shown.erase(j.id);
		}
		else if (!seen)
		{
			m_extra_sides++;
			m_extra_shown[j.id] = m_extra_list;
			continue;
		}
		m_extra_left++;
		if (!refuse && m_dressing) m_extra_dressed_out[j.id] = m_dressing;
		if (j.instance < m_scene_more.size()) m_scene_more[j.instance].aside = SceneMore::LEFT_OUT;   /* SCENE DRAWN */
		for (u32 i = j.first; i < std::min(j.end, n); i++)
		{
			polygon &p = raster->poly_list[i];
			p.viewport[2] = int16_t(p.viewport[0] - 1);
		}
	}
}

/* SUN shadows: the casters of an extra object (keep_if_aside; `kept`: it is drawn, at the sides
 * or out of sight). Only one the game's own list had stays one: as a stretch ends, the game
 * leaves the things behind or beside the camera to the stretch's list, while they still cast
 * their shadows on what is seen (snap_3906: the ground on the right of FILE 2's pier went from
 * shade to sun at once). One the game took away where it is seen (dressed again) casts none,
 * nor does one of a stretch to come */
void Model2Video::keep_casters_aside(bool kept)
{
	const u32 id = m_casters_id;
	bool cast = false;
	if (kept && id)
	{
		const auto it = m_left_behind.find(id);
		if (m_casters_was_own || (it != m_left_behind.end() && m_extra_list - it->second <= LEFT_BEHIND_GONE))
		{
			m_left_behind[id] = m_extra_list;
			cast = true;
		}
	}
	if (!cast && m_extra_casters < m_casters.size()) m_casters.resize(m_extra_casters);
	if (!cast && !m_scene_more.empty()) m_scene_more.back().casts = false;   /* SCENE DRAWN */
}

/* Command 02: Direct Data */
const u32 *Model2Video::geo_direct_data(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;
	u32  tpa = *input++;     /* Texture Point Address */
	u32  tha = *input++;     /* Texture Header Address */

	/* push the initial set of data to the 3d rasterizer */
	m_motion->begin_object(uint64_t(0xd1) << 56 ^ uint64_t(tha) << 4 ^ tpa, 0, false, m_geo->matrix, m_geo->focus);   /* MOTION SMOOTH: its points given as they are */
	model2_3d_push(raster, (opcode >> 23) - 1);
	model2_3d_push(raster, tpa);
	model2_3d_push(raster, tha);

	/* push the initial points */
	model2_3d_push(raster, (*input++) >> 8); /* x */
	model2_3d_push(raster, (*input++) >> 8); /* y */
	model2_3d_push(raster, (*input++) >> 8); /* z */

	model2_3d_push(raster, (*input++) >> 8); /* x */
	model2_3d_push(raster, (*input++) >> 8); /* y */
	model2_3d_push(raster, (*input++) >> 8); /* z */

	/* read in the attributes */
	u32  attr;
	while (((attr = *input++) & 3) != 0)
	{
		m_scene.loose_polygons++;   /* SCENE: no model, no matrix */
		/* push attributes */
		model2_3d_push(raster, attr & 0x00ffffff);

		/* push luma */
		model2_3d_push(raster, (*input++) >> 8);

		/* push distance */
		model2_3d_push(raster, (*input++) >> 8);

		/* push the next point */
		model2_3d_push(raster, (*input++) >> 8); /* x */
		model2_3d_push(raster, (*input++) >> 8); /* y */
		model2_3d_push(raster, (*input++) >> 8); /* z */

		/* if it's a quad, output another point */
		if (attr & 1)
		{
			model2_3d_push(raster, (*input++) >> 8); /* x */
			model2_3d_push(raster, (*input++) >> 8); /* y */
			model2_3d_push(raster, (*input++) >> 8); /* z */
		}
	}

	/* we're done */
	model2_3d_push(raster, 0);

	return input;
}

/* Command 03: Window Data */
const u32 *Model2Video::geo_window_data(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* start by pushing the opcode */
	model2_3d_push(raster, opcode >> 23);

	raster->cur_window++;

	/*
	    we're going to move 6 coordinates to the 3d rasterizer:
	    - starting coordinate
	    - completion coordinate
	    - vanishing point 0 (eye mode 0)
	    - vanishing point 1 (eye mode 1)
	    - vanishing point 2 (eye mode 2)
	    - vanishing point 3 (eye mode 3)
	*/

	for (u32 i = 0; i < 6; i++)
	{
		/* read in the coordinate */
		u32 y = *input++;

		/* convert to the 3d rasterizer format (00XXXYYY) */
		u32 x = (y & 0x0fff0000) >> 4 ;
		y &= 0xfff;

		/* push it */
		model2_3d_push(raster, x | y);
	}
	scene_window();   /* SCENE */

	return input;
}

/* Command 04: Texture Data Write */
const u32 *Model2Video::geo_texture_data(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* start by pushing the opcode */
	model2_3d_push(raster, opcode >> 23);

	/* push the starting address/dsp id */
	model2_3d_push(raster, *input++);

	/* get the count */
	u32 count = *input++;

	/* push the count */
	model2_3d_push(raster, count);

	/* loop and send the data */
	for (u32 i = 0; i < count; i++)
		model2_3d_push(raster, *input++);

	return input;
}

/* Command 05: Polygon Data */
const u32 *Model2Video::geo_polygon_data(geo_state &geo, u32 opcode, const u32 *input)
{
	u32  address, count, i;
	u32 *p;

	/* read in the address */
	address = *input++;

	/* prepare the pointer */
	if (address & 0x01000000)
	{
		/* Fast polygon RAM */
		p = &geo.polygon_ram1[address & 0x7fff];
	}
	else
	{
		/* Slow Polygon RAM */
		p = &geo.polygon_ram0[address & 0x7fff];
	}

	/* read the count */
	count = *input++;

	/* move the data */
	for (i = 0; i < count; i++)
		*p++ = *input++;

	return input;
}

/* Command 06: Texture Parameters */
const u32 *Model2Video::geo_texture_parameters(geo_state &geo, u32 opcode, const u32 *input)
{
	u32  index;

	/* read in the index */
	index = (*input++) >> 2;

	/* read in the conut */
	u32 const count = *input++;

	for (u32 i = 0; i < count; i++)
	{
		/* read in the texture parameters */
		u32 const param = *input++;

		geo.texture_parameters[index].diffuse = float(param & 0xff);
		geo.texture_parameters[index].ambient = float((param >> 8) & 0xff);
		geo.texture_parameters[index].specular_control = (param >> 24) & 0xff;
		geo.texture_parameters[index].specular_scale = float((param >> 16) & 0xff);

		/* read in the distance coefficient */
		geo.coef_table[index] = u2f(*input++);

		index = (index + 1) & 0x1f;
	}

	return input;
}

/* Command 07: Geo Mode */
const u32 *Model2Video::geo_mode(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read in the mode */
	geo.mode = *input++;

	return input;
}

/* Command 08: ZSort Mode */
const u32 *Model2Video::geo_zsort_mode(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* push the opcode */
	model2_3d_push(raster, opcode >> 23);

	/* push the mode */
	model2_3d_push(raster, (*input++) >> 8);

	return input;
}

/* Command 09: Focal Distance */
const u32 *Model2Video::geo_focal_distance(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read the x focus value */
	geo.focus.x = u2f(*input++);

	/* read the y focus value */
	geo.focus.y = u2f(*input++);

	return input;
}

/* Command 0A: Light Source Vector Write */
const u32 *Model2Video::geo_light_source(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read the x light value */
	geo.light.x = u2f(*input++);

	/* read the y light value */
	geo.light.y = u2f(*input++);

	/* read the z light value */
	geo.light.pz = u2f(*input++);

	return input;
}

/* Command 0B: Transformation Matrix Write */
const u32 *Model2Video::geo_matrix_write(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read in the transformation matrix */
	for (u32 i = 0; i < 12; i++)
		geo.matrix[i] = u2f(*input++);

	return input;
}

// SHARC Geometrizer environment-coordinate commands, recovered from the
// uploaded handlers at 0x20c36, 0x20c6c and 0x20c4b respectively.
const u32 *Model2Video::geo_mesh_mode(geo_state &geo, u32 opcode, const u32 *input)
{
	u32 const previous = geo.mesh_mode;
	geo.mesh_mode = *input++;
	if (!geo.mesh_mode)
	{
		geo.mesh_begin = 0x30100;
		geo.mesh_texture_begin = geo.mesh_texture_start;
	}
	else if (!previous)
		geo.mesh_texture_end = geo.mesh_texture_next;
	return input;
}

const u32 *Model2Video::geo_mesh_draw(geo_state &geo, u32 opcode, const u32 *input)
{
	u32 address = *input++;
	u32 const header = *input++;
	u32 const object = *input++;
	u32 const count = *input++;
	auto read =
			[&geo] (u32 address) -> u32
			{
				if (address & 0x01000000)
					return geo.polygon_ram1[address & 0x7fff];
				else if (address & 0x00800000)
					return geo.polygon_rom[address & geo.polygon_rom_mask];
				else
					return geo.polygon_ram0[address & 0x7fff];
			};
	auto coordinates =
			[&geo, &read, &address] () -> u32
			{
				float const x = u2f(read(address++));
				float const y = u2f(read(address++));
				float const z = u2f(read(address++));
				// FIX BY 9 with MODE1.TRUNC set: scale both transformed axes by 512.
				float u = 1.0f - x * geo.matrix[0];
				float v = 1.0f + x * geo.matrix[1];
				u -= y * geo.matrix[3];
				v += y * geo.matrix[4];
				u -= z * geo.matrix[6];
				v += z * geo.matrix[7];
				return (u32(s32(u * 512.0f)) << 16) | (u32(s32(v * 512.0f)) & 0xffff);
			};
	auto store =
			[&geo] (u32 uv)
			{
				// The SHARC's 2-Mbit configuration mirrors this data bank at 0x30000.
				geo.mesh_uv[geo.mesh_current++ & 0x7fff] = uv;
			};

	u32 const polygons = count ? count : 0xfffff;
	if (geo.mesh_mode)
	{
		address += 6;
		for (u32 i = 0; i < polygons; ++i, address += 10)
		{
			u32 const attr = read(address);
			if (!(attr & 3))
				break;
			geo.mesh_current += (attr & 1) ? 4 : 3;
		}
	}
	else
	{
		u32 first = coordinates();
		u32 second = coordinates();
		for (u32 i = 0; i < polygons; ++i)
		{
			u32 const attr = read(address++);
			if (!(attr & 3))
				break;
			address += 3; // Per-face normal is not used for environment mapping.
			u32 const third = coordinates();
			store(second);
			store(first);
			store(third);
			if (attr & 1)
			{
				u32 const fourth = coordinates();
				store(fourth);
				if (!(attr & 0x100))
				{
					first = third;
					second = fourth;
				}
				else if (!(attr & 0x200))
					second = third;
				else
					first = fourth;
			}
			else
			{
				address += 3; // Unused fourth vertex remains padded in this format.
				if ((attr & 0x300) == 0x300)
					first = third;
				else
					second = third;
			}
		}
	}

	u32 packet[] = { geo.mesh_texture_next, header, object, count };
	geo.mesh_texture_next = geo.mesh_texture_start + 2 * (geo.mesh_current - 0x30100);
	geo_object_data(geo, 0x00800000, packet);
	return input;
}

const u32 *Model2Video::geo_mesh_flush(geo_state &geo, u32 opcode, const u32 *input)
{
	u32 const count = (geo.mesh_texture_end - geo.mesh_texture_begin) & ~u32(1);
	if (count)
	{
		model2_3d_push(geo.raster, 4);
		model2_3d_push(geo.raster, geo.mesh_texture_begin);
		model2_3d_push(geo.raster, count);
		for (u32 i = 0; i < count; ++i)
		{
			u32 const word = geo.mesh_uv[(geo.mesh_begin + i / 2) & 0x7fff];
			model2_3d_push(geo.raster, s32(s16(word >> (16 * (i & 1)))));
		}
	}
	geo.mesh_begin = geo.mesh_current = 0x30100;
	geo.mesh_texture_start = geo.mesh_texture_begin = *input++;
	geo.mesh_texture_next = geo.mesh_texture_end = geo.mesh_texture_start;
	geo.mesh_mode = 0;
	return input;
}

/* Command 0C: Parallel Transfer Vector Write */
const u32 *Model2Video::geo_translate_write(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read in the translation vector */
	for (u32 i = 0; i < 3; i++)
		geo.matrix[i+9] = u2f(*input++);

	return input;
}

/* Command 0D: Geo Data Memory Push (undocumented, unsupported) */
const u32 *Model2Video::geo_data_mem_push(geo_state &geo, u32 opcode, const u32 *input)
{
	/*
	    This command pushes data stored in the Geometry DSP's RAM
	    to the hardware 3D rasterizer. Since we don't emulate the
	    DSP, we don't know what the RAM contents are.

	    Eventually, we could check for the address, and if it
	    happens to point to a polygon ROM, we could potentially
	    emulate it partially.

	    No games are known to use this command yet.
	*/


	/* read in the address */
	u32 const address = *input++;

	/* read in the count */
	u32 const count = *input++;

	logerror("SEGA GEO: Executing unsupported geo_data_mem_push (address = %08x, count = %08x)\n", address, count);

/*
    for (u32 i = 0; i < count; i++)
        model2_3d_push(0);
*/

	return input;
}

/* Command 0E: Geo Test */
const u32 *Model2Video::geo_test(geo_state &geo, u32 opcode, const u32 *input)
{
	u32      data;

	/* fifo test */
	data = 1;

	for (u32 i = 0; i < 32; i++)
	{
		if (*input++ != data)
		{
			/* TODO: Set Red LED on */
			logerror("SEGA GEO: FIFO Test failed\n");
		}

		data <<= 1;
	}

	/* get the number of checksums we have to run */
	u32 const blocks = *input++;

	for (u32 i = 0; i < blocks; i++)
	{
		/* read in the address */
		u32 address = (*input++) & 0x7fffff;

		/* read in the count */
		u32 const count = *input++;

		/* read in the checksum */
		u32 const checksum = *input++;

		/* reset the checksum counters */
		u32 sum_even = 0;
		u32 sum_odd = 0;

		for (u32 j = 0; j < count; j++)
		{
			address &= geo.polygon_rom_mask;
			data = geo.polygon_rom[address++];

			sum_even += data >> 16;
			sum_odd += data & 0xffff;
		}

		sum_even += checksum >> 16;
		sum_even &= 0xffff;

		sum_odd += checksum & 0xffff;
		sum_odd &= 0xffff;

		if (sum_even != 0 || sum_odd != 0)
		{
			/* TODO: Set Green LED on */
			logerror("SEGA GEO: Polygon ROM Test failed\n");
		}
	}

	return input;
}

/* Command 0F: End */
const u32 *Model2Video::geo_end(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* signal the end of this data block the rasterizer */
	model2_3d_push(raster, 0xff000000);

	/* signal end by returning nullptr */
	return nullptr;
}

/* Command 10: Dummy */
const u32 *Model2Video::geo_dummy(geo_state &geo, u32 opcode, const u32 *input)
{
//  u32  data;

	/* do the dummy read cycle */
//  data = *input++;
	input++;

	return input;
}

/* Command 14: Log Data Write */
const u32 *Model2Video::geo_log_data(geo_state &geo, u32 opcode, const u32 *input)
{
	raster_state *raster = geo.raster;

	/* start by pushing the opcode */
	model2_3d_push(raster, opcode >> 23);

	/* push the starting address/dsp id */
	model2_3d_push(raster, *input++);

	/* get the count */
	u32 const count = *input++;

	/* push the count */
	model2_3d_push(raster, count << 2);

	/* loop and send the data */
	for (u32 i = 0; i < count; i++)
	{
		u32 const data = *input++;

		model2_3d_push(raster, data & 0xff);
		model2_3d_push(raster, (data >> 8) & 0xff);
		model2_3d_push(raster, (data >> 16) & 0xff);
		model2_3d_push(raster, (data >> 24) & 0xff);
	}

	return input;
}

/* Command 16: LOD */
const u32 *Model2Video::geo_lod(geo_state &geo, u32 opcode, const u32 *input)
{
	/* read in the LOD */
	geo.lod = u2f(*input++);

	return input;
}

/* Command 1D: Code Upload  (undocumented, unsupported) */
const u32 *Model2Video::geo_code_upload(geo_state &geo, u32 opcode, const u32 *input)
{
	/*
	    This command uploads code to program memory and
	    optionally runs it. Probably used for debugging.

	    No games are known to use this command yet.
	*/

	logerror("SEGA GEO: Uploading debug code (unimplemented)\n");

	/* read in the flags */
//  flags = *input++;
	input++;

	/* read in the count */
	u32 const count = *input++;

	for (u32 i = 0; i < count; i++)
	{
		[[maybe_unused]] u64  code;

		/* read the top part of the opcode */
		code = *input++;

		code <<= 32;

		/* the bottom part comes in two pieces */
		code |= *input++;
		code |= (*input++) << 16;
	}

	/*
	    Bit 10 of flags indicate whether to run iummediately after upload
	*/

/*
    if (flags & 0x400)
        code_jump();
*/

	return input;
}

/* Command 1E: Code Jump (undocumented, unsupported) */
const u32 *Model2Video::geo_code_jump(geo_state &geo, u32 opcode, const u32 *input)
{
//  u32  address;

	/*
	    This command jumps to a specified address in program
	    memory. Code can be uploaded with function 1D.
	    Probably used for debugging.

	    No games are known to use this command yet.
	*/

	logerror("SEGA GEO: Jumping to debug code (unimplemented)\n");

//  address = *input++ & 0x3ff;
	input++;

/*
    code_jump(address)
*/
	return input;
}

const u32 *Model2Video::geo_process_command(geo_state &geo, u32 opcode, const u32 *input, bool *end_code)
{
	switch ((opcode >> 23) & 0x1f)
	{
		case 0x00: input = geo_nop(geo, opcode, input);                   break;
		case 0x01: input = geo_object_data(geo, opcode, input);           break;
		case 0x02: input = geo_direct_data(geo, opcode, input);           break;
		case 0x03: input = geo_window_data(geo, opcode, input);           break;
		case 0x04: input = geo_texture_data(geo, opcode, input);          break;
		case 0x05: input = geo_polygon_data(geo, opcode, input);          break;
		case 0x06: input = geo_texture_parameters(geo, opcode, input);    break;
		case 0x07: input = geo_mode(geo, opcode, input);                  break;
		case 0x08: input = geo_zsort_mode(geo, opcode, input);            break;
		case 0x09: input = geo_focal_distance(geo, opcode, input);        break;
		case 0x0a: input = geo_light_source(geo, opcode, input);          break;
		case 0x0b: input = geo_matrix_write(geo, opcode, input);          break;
		case 0x0c: input = geo_translate_write(geo, opcode, input);       break;
		case 0x0d: input = geo_data_mem_push(geo, opcode, input);         break;
		case 0x0e: input = geo_test(geo, opcode, input);                  break;
		case 0x0f: input = geo_end(geo, opcode, input); *end_code = true; break;
		case 0x10: input = geo_dummy(geo, opcode, input);                 break;
		case 0x11: input = geo_object_data(geo, opcode, input);           break;
		case 0x12: input = geo_direct_data(geo, opcode, input);           break;
		case 0x13: input = geo_window_data(geo, opcode, input);           break;
		case 0x14: input = geo_log_data(geo, opcode, input);              break;
		case 0x15: input = geo_polygon_data(geo, opcode, input);          break;
		case 0x16: input = geo_lod(geo, opcode, input);                   break;
		case 0x17: input = geo_mode(geo, opcode, input);                  break;
		case 0x18: input = geo_zsort_mode(geo, opcode, input);            break;
		case 0x19: input = geo_focal_distance(geo, opcode, input);        break;
		case 0x1a:
			input = m_geo_mesh ? geo_mesh_mode(geo, opcode, input) : geo_light_source(geo, opcode, input);
			break;
		case 0x1b:
			input = m_geo_mesh ? geo_mesh_draw(geo, opcode, input) : geo_matrix_write(geo, opcode, input);
			break;
		case 0x1c:
			input = m_geo_mesh ? geo_mesh_flush(geo, opcode, input) : geo_translate_write(geo, opcode, input);
			break;
		case 0x1d: input = geo_code_upload(geo, opcode, input);           break;
		case 0x1e: input = geo_code_jump(geo, opcode, input);             break;
		case 0x1f: input = geo_end(geo, opcode, input); *end_code = true; break;
	}

	return input;
}

void Model2Video::geo_parse()
{
	u32 address = (m_geo_read_start_address & 0x1ffff)/4;
	u32 const *input = &m_bufferram[address];
	u32 opcode;
	u32 op_count = 0;
	bool end_code = false;

	// reset raster frame variables
	m_motion->keep_previous(m_raster->poly_list, m_raster->poly_list_index);   /* MOTION SMOOTH */
	render_frame_start();
	m_side_scenery = false;   /* VC2 wide screen */
	m_extra_list++;
	m_extra_judged.clear();
	m_extra_saved.clear();
	m_world_sides.clear();
	for (auto i = m_extra_refused.begin(); i != m_extra_refused.end();)
		i = m_extra_list - i->second > EXTRA_FORGOTTEN ? m_extra_refused.erase(i) : std::next(i);
	m_dressing = 0;
	if (m_workram)
	{
		uint32_t stage, route, stretch;
		std::memcpy(&stage, m_workram + 0x2010, 4);     /* 0x502010 */
		std::memcpy(&route, m_workram + 0x60ec, 4);     /* 0x5060ec */
		std::memcpy(&stretch, m_workram + 0xa06c, 4);   /* 0x50a06c */
		if (stage < 256 && route < 256 && stretch < 0x10000) m_dressing = (stage << 24 | route << 16 | stretch) + 1;
	}
	for (auto i = m_extra_dressed_out.begin(); i != m_extra_dressed_out.end();)
		i = i->second != m_dressing ? m_extra_dressed_out.erase(i) : std::next(i);
	m_scene.clear(), m_scene_more.clear();   /* SCENE */
	m_scene_listed = m_scene_draw;
	m_scene_left = 0;
	m_motion->by_objects = m_scene_draw;   /* (its turns and weights from the objects as wholes) */
	m_scene_sun.ready = m_sun_ready, m_scene_sun.share = m_sun_share;
	m_scene_sun.light[0] = m_sun_light.x, m_scene_sun.light[1] = m_sun_light.y, m_scene_sun.light[2] = m_sun_light.pz;
	std::copy(m_cam.axis + 3, m_cam.axis + 6, m_scene_sun.up);
	scene_window();
	std::memcpy(m_sun_focus_was, m_sun_focus, sizeof m_sun_focus);   /* SUN shadows: the previous list's focus, for the pictures between */
	/* SUN shadows: the previous list's casters, for the pictures between */
	m_casters_was.clear();
	for (const Caster &c : m_casters) m_casters_was.emplace(c.key, c);
	m_casters.clear();
	m_keep_casters = m_sun.on;   /* (SUN indoors without the shadows too: roof_over) */
	m_heli_pull = m_heli_front ? helicopter_pull(m_workram) : 1.f;   /* HELICOPTER IN FRONT */
	for (auto i = m_extra_shown.begin(); i != m_extra_shown.end();)
		i = m_extra_list - i->second > EXTRA_SHOWN ? m_extra_shown.erase(i) : std::next(i);
	for (auto i = m_left_behind.begin(); i != m_left_behind.end();)
		i = m_extra_list - i->second > LEFT_BEHIND_GONE ? m_left_behind.erase(i) : std::next(i);

	while (end_code == false && (input - m_bufferram) < 0x20000/4 && op_count++ < 0x8000)
	{
		/* read in the opcode */
		opcode = *input++;

		/* if it's a jump opcode, do the jump */
		if (opcode & 0x80000000)
		{
			/* get the address */
			address = (opcode & 0x1ffff) / 4;

			/* update our pointer */
			input = &m_bufferram[address];

			/* go again */
			continue;
		}

		/* process it */
		input = geo_process_command(*m_geo, opcode, input, &end_code);
	}
	if (m_scene_check.on)   /* SCENE */
	{
		SceneCheck &c = m_scene_check;
		c.lists++, c.most = std::max<uint64_t>(c.most, m_scene.instances.size()), c.loose += m_scene.loose_polygons, c.setups += m_scene.setups.size();
	}
	if (!m_extra_judged.empty()) judge_aside();   /* VC2 wide screen */
	if (!m_world_sides.empty()) judge_world_side();   /* (the pieces of the WORLD MAP we added) */
	tag_scene();   /* WORLD MAP */
	m_motion->steady_cockpit = m_steady_cockpit;   /* STEADY COCKPIT */
	/* SCENE DRAWN, MOTION SMOOTH: with no piece of the world in the list (an intro, the attract's
	 * scenes), FrameMotion votes the camera's turn among its objects, each weighing as its polygons
	 * did: by the faces of it that are seen. By all its faces the players' car, all around the
	 * camera, outweighed the street outside, and the camera was taken to turn with the car */
	if (m_scene_listed)
	{
		bool world = false;
		for (const SceneMore &more : m_scene_more) world = world || m_motion->world(more.object);
		for (size_t i = 0; !world && i < m_scene.instances.size() && i < m_scene_more.size(); i++)
		{
			const scene::Instance &in = m_scene.instances[i];
			const SceneMore &more = m_scene_more[i];
			const bool known = more.faces && in.window < m_scene.windows.size();
			m_motion->weigh(more.object, known ? scene::faces_seen(in, m_scene.windows[in.window], m_gpu_faces.data() + more.first_face, more.faces, m_raster->master_z_clip) : 0);
		}
	}
	m_motion->finish(m_raster->poly_list, m_raster->poly_list_index);   /* MOTION SMOOTH */
	if (m_sun.on)
	{
		if (m_scene_listed) m_sun_window = faces_window();   /* SCENE DRAWN */
		else
		{
			u32 count[256] = {};
			for (u32 i = 0; i < m_raster->poly_list_index; i++) count[m_raster->poly_list[i].window]++;
			m_sun_window = int(std::max_element(count, count + 256) - count);
		}
		sun_follow_camera();
		for (Caster &c : m_casters) c.key = m_motion->object_key(c.object) * 0x100000001b3ull + c.part;   /* (as FrameMotion::finish keys the polygons) */
		follow_indoors();
		fade_casters();
		fade_objects();
	}
	else
	{
		m_object_cast.clear(), m_objects_gone.clear();
		m_sun_ready = m_sun_known = m_sun_now_ok = m_sun_was_ok = false;   /* SUN off: the game's light, and found again when on */
		m_sun_share = m_sun_walk = 1.f, m_under_roof = false, m_inside_lists = 0;
	}
}


/* ======================================= end of MAME code ======================================= */

/* SCENE: the window the rasterizer has now, for the objects from here on */
void Model2Video::scene_window()
{
  scene::Window &w = m_scene.windows.emplace_back();
  std::memcpy(w.viewport, m_raster->viewport, sizeof w.viewport);
  std::memcpy(w.center, m_raster->center, sizeof w.center);
}

/* SCENE, VC2_SCENE=check: the object just parsed against what its mesh and its instance give */
void Model2Video::scene_check(const scene::Instance &in, bool relit)
{
  SceneCheck &c = m_scene_check;
  c.objects++;
  c.points_ram += (in.texture_points & 0x800000) != 0, c.headers_ram += (in.texture_headers & 0x800000) != 0;
  c.scaled += in.scale != 1.f, c.aside += in.tag != 0;
  const uint64_t look = uint64_t(in.texture_points) << 32 | in.texture_headers;
  const auto found = c.looks.emplace(in.model, look);
  if (!found.second && found.first->second != look) c.other_looks++;
  if (!in.in_rom()) { c.not_rom++; return; }
  if (in.window >= m_scene.windows.size() || m_raster->cur_window != m_scene.windows.size() - 1 ||
      std::memcmp(m_scene.windows[in.window].viewport, m_raster->viewport, sizeof m_raster->viewport) != 0 ||
      std::memcmp(m_scene.windows[in.window].center, m_raster->center, sizeof m_raster->center) != 0) c.windows_off++;

  const scene::Mesh &mesh = m_meshes.get(in.model & m_geo->polygon_rom_mask);
  scene::board_words(mesh, in, m_scene.setups[in.setup], c.again);
  c.faces += std::min<size_t>(in.links, mesh.faces.size());
  std::vector<u32> &ours = c.again.words;
  const std::vector<u32> &boards = c.words;
  if (relit)   /* the light's bits as the board's path has them: a PC option's, not the game's */
    for (u32 at : c.again.lights)
      if (at < ours.size() && at < boards.size()) ours[at] = (ours[at] & ~0x007f8000u) | (boards[at] & 0x007f8000u);
  if (ours == boards) { (relit ? c.same_relit : c.same)++; return; }
  if (c.differ++ < 10)
  {
    size_t at = 0;
    while (at < ours.size() && at < boards.size() && ours[at] == boards[at]) at++;
    printf("scene check: list %llu, model %08x, mode %u: %zu words, the board's %zu; word %zu is %08x, the board's %08x\n",
           (unsigned long long)c.lists, in.model, in.mode, ours.size(), boards.size(), at, at < ours.size() ? ours[at] : 0u, at < boards.size() ? boards[at] : 0u);
  }
}

void Model2Video::scene_report() const
{
  const SceneCheck &c = m_scene_check;
  if (!c.on || !c.lists) return;
  const double lists = double(c.lists);
  printf("scene: %llu lists, %.1f objects a list (most %llu; %llu in all with a scale, %llu the wide screen's side scenery), %.1f polygons of their models, %.2f light setups; %llu objects with a model in RAM, %llu polygons with no model\n",
         (unsigned long long)c.lists, c.objects / lists, (unsigned long long)c.most, (unsigned long long)c.scaled, (unsigned long long)c.aside, c.faces / lists, c.setups / lists,
         (unsigned long long)c.not_rom, (unsigned long long)c.loose);
  printf("scene: %zu meshes (%llu faces, %llu points); texture corners in RAM for %llu objects, texture headers in RAM for %llu; %llu objects of a model with other textures than its first\n",
         m_meshes.size(), (unsigned long long)m_meshes.faces(), (unsigned long long)m_meshes.points(), (unsigned long long)c.points_ram, (unsigned long long)c.headers_ram, (unsigned long long)c.other_looks);
  printf("scene check: %llu objects the board's words bit for bit, %llu more but for the light a PC option changed, %llu differ; %llu in a window other than the board's\n",
         (unsigned long long)c.same, (unsigned long long)c.same_relit, (unsigned long long)c.differ, (unsigned long long)c.windows_off);
}

/* SUN: the world's axes as the camera sees them. Up is the scenery's (the axis most of its
 * objects stand on). The heading follows the camera's turn since the previous list, kept on the
 * scenery's grid: its buildings and streets are square to each other, so one of the 4 square
 * turns of their x axis is the world's x, the one nearest to where the turn took it. A turn that
 * does not keep the scenery upright is another object's (a door, a falling enemy), not the
 * camera's, and is left out; after a cut the heading starts again from the grid. The next list
 * will most likely have turned as much again, and the sun's light is placed for that */
void Model2Video::to_world(const Camera &cam, const float *c, float *w)
{
  for (int j = 0; j < 3; j++) w[j] = cam.eye[j] + c[0] * cam.axis[3 * j] + c[1] * cam.axis[3 * j + 1] + c[2] * cam.axis[3 * j + 2];
}

void Model2Video::to_camera(const Camera &cam, const float *w, float *c)
{
  const float d[3] = {w[0] - cam.eye[0], w[1] - cam.eye[1], w[2] - cam.eye[2]};
  for (int i = 0; i < 3; i++) c[i] = d[0] * cam.axis[i] + d[1] * cam.axis[3 + i] + d[2] * cam.axis[6 + i];
}

bool Model2Video::scenery_camera(Camera &out, int window) const
{
  if (window < 0) window = m_sun_window;
  /* WORLD MAP drawn by the renderer: the matrix the game placed this list's scenery with, as
   * add_world_side had it (in every list with the sides' mark, not only those with two pieces
   * that have no turn of their own) */
  if (m_side_cam_list == m_extra_list && m_side_cam_window == window) { out = m_side_cam; return out.ok; }
  if (!m_peek32 || !m_workram || !m_data_rom) return false;
  const auto in_rom = [](uint32_t a) { return a >= 0x10000 && a < 0x200000 && !(a & 3); };
  uint32_t stage, route, stretch;
  std::memcpy(&stage, m_workram + 0x2010, 4);     /* 0x502010 */
  std::memcpy(&route, m_workram + 0x60ec, 4);     /* 0x5060ec */
  std::memcpy(&stretch, m_workram + 0xa06c, 4);   /* 0x50a06c */
  if (stage > 5 || route > 7 || stretch > 255) return false;
  uint32_t a = m_peek32(SCENERY_LISTS + 4 * stage);
  if (!in_rom(a) || !in_rom(a = m_peek32(a + 4 * route)) || !in_rom(a = m_peek32(a + 4 * stretch))) return false;
  /* each piece with no turn of its own (24 bytes: model, angles, angle, x y z; -1 ends the list)
   * and each of the scene's objects of its model (the models' table: 16 bytes each, the last 3
   * words the object's addresses as the geometrizer gets them): the camera each pair gives */
  struct Cand { float m[12]; };
  std::vector<Cand> cand;
  for (int n = 0; n < 1024 && in_rom(a) && m_peek32(a) != 0xffffffffu && cand.size() < 256; n++, a += 24)
  {
    if (m_peek32(a + 4) != 0 || m_peek32(a + 8) != 0) continue;
    const uint32_t model = m_peek32(a);
    const size_t at = MODELS + 16 * size_t(model);
    if (model > LAST_MODEL || at + 16 > m_data_rom_size) continue;
    u32 words[4];
    std::memcpy(words, m_data_rom + at, 16);
    float p[3];
    for (int k = 0; k < 3; k++) { const uint32_t b = m_peek32(a + 12 + 4 * k); std::memcpy(&p[k], &b, 4); }
    for (const scene::Instance &in : m_scene.instances)   /* the game's own list's (not the wide screen's side scenery) */
    {
      if (in.tag != 0 || int(in.window) != window || in.texture_points != words[1] || in.texture_headers != words[2] || in.model != words[3]) continue;
      float o[12];
      for (int i = 0; i < 12; i++) o[i] = in.scale != 1.f ? in.matrix[i] * in.scale : in.matrix[i];
      Cand &c = cand.emplace_back();
      std::copy(o, o + 9, c.m);
      for (int i = 0; i < 3; i++) c.m[9 + i] = o[9 + i] - (o[i] * p[0] + o[3 + i] * p[1] + o[6 + i] * p[2]);
    }
  }
  /* the camera most pairs agree on (a model used for several pieces pairs each of its objects with
   * each of them: one pair of each is right) */
  size_t best = 0, most = 0;
  for (size_t i = 0; i < cand.size(); i++)
  {
    size_t agree = 0;
    for (size_t j = 0; j < cand.size(); j++)
    {
      bool same = true;
      for (int k = 0; k < 9 && same; k++) same = std::fabs(cand[i].m[k] - cand[j].m[k]) < 0.002f;
      for (int k = 9; k < 12 && same; k++) same = std::fabs(cand[i].m[k] - cand[j].m[k]) < 0.05f + 0.001f * std::fabs(cand[i].m[k]);
      agree += same;
    }
    if (agree > most) most = agree, best = i;
  }
  if (most < 2) return false;
  const float *m = cand[best].m;
  std::copy(m, m + 9, out.axis);
  for (int j = 0; j < 3; j++) out.eye[j] = -(m[3 * j] * m[9] + m[3 * j + 1] * m[10] + m[3 * j + 2] * m[11]);
  out.ok = std::isfinite(out.eye[0]) && std::isfinite(out.eye[1]) && std::isfinite(out.eye[2]);
  return out.ok;
}

/* SUN shadows: whether a piece of the stretch to come casts before the game has it
 * (add_world_side, judge_world_side) */
static bool to_come_casts()
{
  static const bool casts = getenv("VC2_WORLD_NO_CAST") == nullptr;   /* (tests: the old way) */
  return casts;
}

/* WORLD MAP drawn by the renderer (SCENE DRAWN; screen::WORLD_SIDE, `stretch`: the one the game's
 * own list is of). The game has just sent its own scenery; here the wide screen's sides get the
 * rest of the world: each piece within m_world_reach stretches that the camera sees, but those
 * the game made props of. None of them
 * goes through the board's path: each is an instance of this list, the camera's matrix times its
 * place in the world, with the geometrizer as the game's own scenery left it. What of each the
 * picture shows is settled once the list is whole (judge_world_side): on the 4:3 screen the
 * picture is the game's */
void Model2Video::add_world_side(geo_state &geo, int stretch)
{
  raster_state *raster = geo.raster;
  const world::World *w = m_world;
  if (!w || w->instances.empty() || !m_scene_draw || m_wide <= 0 || !m_data_rom) return;
  const int window = raster->cur_window;
  if (size_t(window) >= m_scene.windows.size() || geo.focus.x == 0.f || geo.focus.y == 0.f) return;
  /* the camera: the matrix the game's TGP had as it sent its scenery, written into the list just
   * before the mark (rt_wide_scenery): the world into the camera's space, exactly as the game's
   * own objects were placed with it */
  float m[12];
  std::copy(geo.matrix, geo.matrix + 12, m);
  Camera cam;
  std::copy(m, m + 9, cam.axis);
  for (int j = 0; j < 3; j++) cam.eye[j] = -(m[3 * j] * m[9] + m[3 * j + 1] * m[10] + m[3 * j + 2] * m[11]);
  cam.ok = std::isfinite(cam.eye[0]) && std::isfinite(cam.eye[1]) && std::isfinite(cam.eye[2]);
  if (!cam.ok) return;
  m_side_cam = cam, m_side_cam_list = m_extra_list, m_side_cam_window = window;   /* (tag_scene) */
  world::Camera view;
  for (int i = 0; i < 3; i++)
  {
    for (int j = 0; j < 3; j++) view.to_camera.r[i][j] = m[3 * j + i];
    (i == 0 ? view.to_camera.t.x : i == 1 ? view.to_camera.t.y : view.to_camera.t.z) = m[9 + i];
  }
  {   /* how wide its window sees (widened for the sides already), and a little more: a piece
       * coming into sight has its place of the list before to move from (MOTION SMOOTH) */
    constexpr float MARGIN = 1.15f;
    const scene::Window &win = m_scene.windows[window];
    const int16_t *c = win.center[raster->center_sel & 3];
    view.tan_x = MARGIN * float(std::max(c[0] - win.viewport[0], win.viewport[2] - c[0])) / std::fabs(geo.focus.x);
    view.tan_y = MARGIN * float(std::max(c[1] - win.viewport[1], win.viewport[3] - c[1])) / std::fabs(geo.focus.y);
  }
  const bool world_light = std::fabs(geo.light.x - 0.5774f) < 0.01f && std::fabs(geo.light.y + 0.5774f) < 0.01f && std::fabs(geo.light.pz - 0.5774f) < 0.01f;
  const bool flash = m_steady_light && !world_light && (geo.light.x != 0.f || geo.light.y != 0.f || geo.light.pz != 0.f);
  const bool sun = m_sun_ready && (world_light || flash);
  if (m_side_stretch_list != m_extra_list)   /* what the game's own list had the last time, when that was another stretch's */
  {
    const uint32_t ride = m_dressing ? (m_dressing - 1) >> 16 : ~0u;   /* (the stage and the route) */
    m_side_before = m_side_ride == ride && m_side_stretch != stretch ? m_side_stretch : -1;
    m_side_ride = ride, m_side_stretch = stretch, m_side_stretch_list = m_extra_list;
  }
  /* all of them, another dressing of what the game's list has too (such a one may have the wider
   * piece for the sides, and what of it would show on the 4:3 screen is judged), in the order the
   * usual wide picture's extra scenery comes in: the lists of the stretches before and after, the
   * nearest first, each in its own order. The board sorts by depth and, in one depth, by that
   * order; a piece that two of those lists have comes twice there, so its place is the last one
   * (two dressings of one wall, FILE 3's corridor: the one both lists have is the one in front) */
  std::vector<int> order;
  std::vector<size_t> last(w->instances.size(), 0);
  {
    const auto take = [&](int key) {
      if (key < 0 || size_t(key) >= w->lists.size()) return;
      for (int i : w->lists[size_t(key)])
        if (size_t(i) < last.size()) last[size_t(i)] = order.size(), order.push_back(i);
    };
    for (int d = 1; d <= m_world_reach; d++) take(stretch - d), take(stretch + d);
  }
  /* the sort depth the board would be left with after each piece's last polygon: the next one's
   * polygons "as the polygon before" take it (scene::Instance::depth_before) */
  float depth = raster->polygon_z;
  for (size_t at_order = 0; at_order < order.size(); at_order++)
  {
    const int i = order[at_order];
    const world::Instance &piece = w->instances[size_t(i)];
    if (piece.at(stretch)) continue;   /* the game's own list has it */
    if (m_world_props && size_t(i) < m_world_props->size() && (*m_world_props)[size_t(i)]) continue;
    const world::Placement &place = piece.place;
    const size_t at = MODELS + 16 * size_t(place.model);
    if (place.model > LAST_MODEL || at + 16 > m_data_rom_size) continue;
    u32 words[4];
    std::memcpy(words, m_data_rom + at, 16);
    float to[12];
    {
      const float t[3] = {place.pose.t.x, place.pose.t.y, place.pose.t.z};
      for (int k = 0; k < 3; k++)
      {
        for (int c = 0; c < 3; c++) to[3 * c + k] = m[k] * place.pose.r[0][c] + m[3 + k] * place.pose.r[1][c] + m[6 + k] * place.pose.r[2][c];
        to[9 + k] = m[9 + k] + m[k] * t[0] + m[3 + k] * t[1] + m[6 + k] * t[2];
      }
    }
    const float depth_before = depth;
    {
      scene::Instance probe;
      probe.model = words[3], probe.texture_points = words[1], probe.texture_headers = words[2], probe.links = 0xfffff;
      SceneMore look;
      scene_faces_for(probe, look);
      /* (before m_gpu_faces is asked where it is: a world's first welded() makes the faces of
       * the whole stage and moves them all; read after the old place was freed, the game closed
       * as its first list of a stage came, whenever that memory was no longer there) */
      const u32 first_face = welded(i, look.first_face);
      depth = scene::depth_after(m_gpu_faces.data() + first_face, look.faces, to, depth);
    }
    if (last[size_t(i)] != at_order) continue;   /* (it comes again) */
    /* as keep_if_aside begins: one refused or dressed out stays out, but one the game's own list
     * has just had */
    const u32 key = WORLD_PIECE | u32(i + 1);
    /* (near: of a stretch next to this one, as the usual wide picture's extra scenery; only such
     * a one is left behind by the game's list) */
    const bool near = piece.distance(stretch) <= m_world_near;
    const bool was_own = near && m_side_before >= 0 && piece.at(m_side_before);
    /* (to come: a stretch next to this one and ahead has it) */
    const bool to_come = near && std::any_of(piece.keys.begin(), piece.keys.end(), [&](int k) { return k > stretch && k - stretch <= m_world_near; });
    /* SUN shadows: one the game's own list had and left behind goes on casting, out of the
     * camera's sight too (keep_casters_aside: the ground went from shade to sun at once as a
     * stretch ended); and so does one of the stretch to come, in the picture or not (FILE 1's
     * last yard: the ground went from sun to shade at once as the warehouse's stretch began, its
     * roof seen from below), for the game has the whole stretch cast from its first list on. Not
     * one of another room at the same place (the world's clashes), which would shade what it
     * never does in the game. Those in sight: judge_world_side. */
    const bool coming = to_come && sun && m_keep_casters && to_come_casts() && !w->clashes_at(i, stretch);
    bool refused = false;
    if (was_own) m_extra_refused.erase(key);
    else if (const auto r = m_extra_refused.find(key); r != m_extra_refused.end())
    {
      r->second = m_extra_list;
      m_world_side_out++;
      if (!coming) continue;
      refused = true;   /* (its shadow only) */
    }
    if (!was_own && m_dressing && m_extra_dressed_out.count(key)) { if (!refused) m_world_side_out++; continue; }
    const bool seen = !refused && view.sees(piece.box);
    if (!seen && !refused)
    {
      const auto behind = m_left_behind.find(key);
      const bool left = near && (was_own || (behind != m_left_behind.end() && m_extra_list - behind->second <= LEFT_BEHIND_GONE));
      if (left) m_left_behind[key] = m_extra_list;
      if (!((left && sun && m_keep_casters) || coming)) continue;
    }
    scene_instance(geo, 1, words[1], words[2], words[3], 0xfffff, to, 1.f, geo.lod, screen::EXTRA_ID | (u32(i + 1) & screen::EXTRA_ID_MASK)).depth_before = depth_before;
    SceneMore &more = m_scene_more.back();
    if (const u32 joined = welded(i, more.first_face); joined != more.first_face) more.first_face = joined, m_world_welded++;   /* SEAMS */
    more.aside = seen ? SceneMore::WHOLE : SceneMore::LEFT_OUT;
    more.casts = sun;
    if (flash) more.flash[0] = geo.light.x, more.flash[1] = geo.light.y, more.flash[2] = geo.light.pz, more.flash[3] = 1.f;
    m_motion->begin_object(uint64_t(words[3]) << 24 ^ uint64_t(words[2]) << 4 ^ words[1], words[3], true, to, geo.focus);   /* MOTION SMOOTH */
    more.object = m_motion->object();
    m_motion->whole(more.object, more.faces, more.box);
    m_motion->mark_world(more.object);
    if (seen) m_world_sides.push_back({m_scene_more.size() - 1, i, was_own, near, false, to_come});
    else m_world_side_cast++;
  }
  /* PROPS TO COME (rt_props_to_come): what the game is about to make where the camera may already
   * see its place, each as a piece more after the scenery's, whole wherever it is on the screen:
   * it stands there, only the game has no slot for it yet. Its shadow too. Once the game draws it
   * by itself the world's is left out (judge_world_side) */
  if (!m_props_to_come || !m_props_to_come_shown) return;
  for (size_t i = 0; i < m_props_to_come->size() && i < m_props_to_come_shown->size(); i++)
  {
    if (!(*m_props_to_come_shown)[i]) continue;
    const world::Prop &prop = (*m_props_to_come)[i];
    const world::Placement &place = prop.place;
    const size_t at = MODELS + 16 * size_t(place.model);
    if (place.model > LAST_MODEL || at + 16 > m_data_rom_size) continue;
    u32 words[4];
    std::memcpy(words, m_data_rom + at, 16);
    float to[12];
    {
      const float t[3] = {place.pose.t.x, place.pose.t.y, place.pose.t.z};
      for (int k = 0; k < 3; k++)
      {
        for (int c = 0; c < 3; c++) to[3 * c + k] = m[k] * place.pose.r[0][c] + m[3 + k] * place.pose.r[1][c] + m[6 + k] * place.pose.r[2][c];
        to[9 + k] = m[9 + k] + m[k] * t[0] + m[3 + k] * t[1] + m[6 + k] * t[2];
      }
    }
    const float depth_before = depth;
    {
      scene::Instance probe;
      probe.model = words[3], probe.texture_points = words[1], probe.texture_headers = words[2], probe.links = 0xfffff;
      SceneMore look;
      scene_faces_for(probe, look);
      depth = scene::depth_after(m_gpu_faces.data() + look.first_face, look.faces, to, depth);
    }
    if (!view.sees(prop.box)) continue;
    scene_instance(geo, 1, words[1], words[2], words[3], 0xfffff, to, 1.f, geo.lod, screen::EXTRA_ID | (u32(w->instances.size() + i + 1) & screen::EXTRA_ID_MASK)).depth_before = depth_before;
    SceneMore &more = m_scene_more.back();
    more.aside = SceneMore::WHOLE;
    more.casts = sun;
    if (flash) more.flash[0] = geo.light.x, more.flash[1] = geo.light.y, more.flash[2] = geo.light.pz, more.flash[3] = 1.f;
    m_motion->begin_object(uint64_t(words[3]) << 24 ^ uint64_t(words[2]) << 4 ^ words[1], words[3], true, to, geo.focus);   /* MOTION SMOOTH */
    more.object = m_motion->object();
    m_motion->whole(more.object, more.faces, more.box);
    m_motion->mark_world(more.object);
    m_world_sides.push_back({m_scene_more.size() - 1, int(i), false, true, true, true});
  }
}

/* WORLD MAP drawn by the renderer: the pieces add_world_side put in this list, judged with the
 * list whole as the usual path judges the scenery the game sends for the sides (keep_if_aside,
 * judge_aside, keep_casters_aside: the same rules and the same memory of them, m_extra_shown and
 * the others), but from the pieces' faces, placed here for it: none of them went through the
 * board's path. What hides them on the 4:3 screen is the game's own objects' faces, placed the
 * same way */
void Model2Video::judge_world_side()
{
  constexpr float WAS_OWN_REACH = 48.f, TWIN_DEPTH = 0.005f;
  constexpr int CELL = 16, GRID = 48, SKY_SEEN = 6;
  raster_state *raster = m_raster.get();
  struct Flat { float x[8], y[8], iz[8]; int k; float x0, x1, y0, y1; };
  const auto bounds = [](Flat &f) {
    f.x0 = f.y0 = 1e30f, f.x1 = f.y1 = -1e30f;
    for (int k = 0; k < f.k; k++) f.x0 = std::min(f.x0, f.x[k]), f.x1 = std::max(f.x1, f.x[k]), f.y0 = std::min(f.y0, f.y[k]), f.y1 = std::max(f.y1, f.y[k]);
  };
  const auto depth_at = [](const Flat &f, float x, float y) {
    if (x < f.x0 || x > f.x1 || y < f.y0 || y > f.y1) return -1.f;
    for (int k = 1; k + 1 < f.k; k++)
    {
      const float ax = f.x[0], ay = f.y[0], bx = f.x[k], by = f.y[k], cx = f.x[k + 1], cy = f.y[k + 1];
      const float d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
      if (std::fabs(d) < 1e-9f) continue;
      const float a = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d, b = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d, c = 1.f - a - b;
      if (a >= 0.f && b >= 0.f && c >= 0.f) return a * f.iz[0] + b * f.iz[k] + c * f.iz[k + 1];
    }
    return -1.f;
  };
  /* a piece's faces on the screen as the board would have them: the ones it draws (not a link
   * only, not seen from behind, not too far), cut by its window's four sides */
  std::vector<Flat> flats;
  const auto place = [&](const scene::Instance &in, const SceneMore &more, bool hiding = false) {
    flats.clear();
    const scene::Window &w = m_scene.windows[in.window];
    const int16_t *c = w.center[in.center & 3];
    const float planes[4][3] = {{1.f, 0.f, float(c[0] - w.viewport[0])}, {-1.f, 0.f, float(w.viewport[2] - c[0])}, {0.f, -1.f, float(w.viewport[3] - c[1])}, {0.f, 1.f, float(c[1] - w.viewport[1])}};
    const float cx = float(c[0]), cy = float(HEIGHT - c[1] + m_crtc_yoffset);
    float m[12];
    for (int k = 0; k < 12; k++) m[k] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];   /* (as export_scene) */
    for (u32 fi = 0; fi < more.faces; fi++)
    {
      const scene::GpuFace &face = m_gpu_faces[more.first_face + fi];
      if (hiding && (face.header[0] & 0x8000)) continue;   /* (checkered: glass and the like hide nothing) */
      int n = face.attr & 1 ? 4 : 3;
      float P[4][3], S[8][3], T[8][3];
      /* (those of a texture kind never drawn count too, as the board's path has them) */
      if (!scene::face_placed(in, m, face, raster->master_z_clip, P)) continue;
      for (int j = 0; j < n; j++) S[j][0] = P[j][0] * in.focus[0], S[j][1] = P[j][1] * in.focus[1], S[j][2] = P[j][2];
      for (int side = 0; side < 4 && n > 2; side++)
      {
        const float *pl = planes[side];
        int out = 0;
        for (int j = 0; j < n && out < 8; j++)
        {
          const float *a = S[j], *b = S[(j + 1) % n];
          const float da = a[0] * pl[0] + a[1] * pl[1] + a[2] * pl[2], db = b[0] * pl[0] + b[1] * pl[1] + b[2] * pl[2];
          if (da >= 0.f) std::copy(a, a + 3, T[out++]);
          if ((da >= 0.f) != (db >= 0.f) && out < 8)
          {
            const float s = da / (da - db);
            for (int k = 0; k < 3; k++) T[out][k] = a[k] + (b[k] - a[k]) * s;
            out++;
          }
        }
        n = out;
        std::memcpy(S, T, sizeof(float) * 3 * size_t(n));
      }
      if (n < 3) continue;
      Flat &f = flats.emplace_back();
      f.k = n;
      for (int j = 0; j < n; j++)
      {
        const float depth = std::max(S[j][2], 1e-6f);
        f.x[j] = cx + S[j][0] / depth, f.y[j] = cy - S[j][1] / depth, f.iz[j] = 1.f / depth;
      }
      bounds(f);
    }
  };
  /* the game's polygons on the 4:3 screen that hide what is behind them (not checkered ones such
   * as glass), by the CELL x CELL squares of it they cover */
  float left = 1e30f, right = -1e30f;
  for (const WorldSide &j : m_world_sides)
  {
    const scene::Window &w = m_scene.windows[m_scene.instances[j.instance].window];
    left = std::min(left, float(w.viewport[0] + m_wide)), right = std::max(right, float(w.viewport[2] - m_wide));
  }
  const int cols = std::max(1, int(std::ceil((right - left) / CELL))), rows = (HEIGHT + CELL - 1) / CELL;
  std::vector<Flat> near;
  std::vector<u8> near_window;
  std::vector<u32> near_model;   /* (the model of the object each is of) */
  std::vector<std::vector<u32>> cells(size_t(cols) * rows);
  const auto hides = [&](const Flat &f, u8 window, u32 model) {
    const int c0 = std::max(0, int(std::floor((f.x0 - left) / CELL))), c1 = std::min(cols - 1, int(std::floor((f.x1 - left) / CELL)));
    const int r0 = std::max(0, int(std::floor(f.y0 / CELL))), r1 = std::min(rows - 1, int(std::floor(f.y1 / CELL)));
    if (c0 > c1 || r0 > r1) return;
    for (int r = r0; r <= r1; r++)
      for (int c = c0; c <= c1; c++) cells[size_t(r) * cols + c].push_back(u32(near.size()));
    near.push_back(f);
    near_window.push_back(window);
    near_model.push_back(model);
  };
  /* the game's own objects' faces, placed as the pieces' are */
  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
  {
    const scene::Instance &in = m_scene.instances[i];
    if (in.tag != 0 || !in.in_rom() || !m_scene_more[i].faces || in.window >= m_scene.windows.size()) continue;
    place(in, m_scene_more[i], true);
    for (const Flat &f : flats) hides(f, in.window, in.model);
  }
  for (const WorldSide &j : m_world_sides)
  {
    const scene::Instance &in = m_scene.instances[j.instance];
    SceneMore &more = m_scene_more[j.instance];
    const scene::Window &w = m_scene.windows[in.window];
    const float left43 = float(w.viewport[0] + m_wide), right43 = float(w.viewport[2] - m_wide);
    if (j.prop)
    {
      /* A PROP TO COME: the game has made it when an object of its own of that model stands at
       * its very place in this list; that one goes on from here, with the shadow this one cast
       * (fade_objects) */
      constexpr float SAME = 0.05f;
      bool made = false;
      for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size() && !made; i++)
      {
        const scene::Instance &own = m_scene.instances[i];
        if (own.tag != 0 || own.model != in.model || own.texture_points != in.texture_points || own.texture_headers != in.texture_headers || own.window != in.window) continue;
        made = true;
        for (int k = 9; k < 12 && made; k++) made = std::fabs((own.scale != 1.f ? own.matrix[k] * own.scale : own.matrix[k]) - in.matrix[k]) < SAME;
        if (made) m_props_made.push_back({more.object, m_scene_more[i].object});
      }
      if (made) more.aside = SceneMore::LEFT_OUT, more.casts = false;
      else m_props_to_come_drawn++;
      continue;
    }
    const u32 key = WORLD_PIECE | u32(j.piece + 1);
    place(in, more);
    /* SUN shadows (keep_casters_aside): one the game's own list had, kept; and one of the stretch
     * to come, whatever the picture shows of it (add_world_side) */
    const bool coming = j.to_come && m_keep_casters && to_come_casts() && !m_world->clashes_at(j.piece, m_side_stretch);
    const auto casters = [&](bool kept) {
      bool cast = false;
      if (kept)
      {
        const auto it = m_left_behind.find(key);
        if (j.was_own || (j.beside && it != m_left_behind.end() && m_extra_list - it->second <= LEFT_BEHIND_GONE)) m_left_behind[key] = m_extra_list, cast = true;
      }
      if (!cast && !coming) more.casts = false;
    };
    bool inside = false, across = false;   /* on the 4:3 screen; a face of it at both sides */
    float in0 = 1e30f, in1 = -1e30f;
    for (const Flat &f : flats)
      if (f.x1 > left43 && f.x0 < right43)
      {
        inside = true;
        in0 = std::min(in0, std::max(f.x0, left43)), in1 = std::max(in1, std::min(f.x1, right43));
        across = across || (f.x0 < left43 && f.x1 > right43);
      }
    if (!inside)
    {
      if (!flats.empty()) m_extra_shown[key] = m_extra_list;
      casters(true);
      m_world_side++;
      continue;
    }
    const bool aside = j.was_own ? in1 - in0 <= WAS_OWN_REACH : m_extra_shown.count(key) != 0;
    if (!aside && j.was_own)   /* the game took it away where it was seen */
    {
      more.aside = SceneMore::LEFT_OUT, more.casts = false;
      m_world_side_out++;
      continue;
    }
    if (aside) m_extra_shown[key] = m_extra_list;
    more.aside = SceneMore::ITS_SIDES;
    casters(aside);
    const auto behind_it = m_left_behind.find(key);
    const bool left_behind = behind_it != m_left_behind.end() && behind_it->second == m_extra_list;
    if (j.was_own && !left_behind) { m_world_side++; continue; }
    /* each point of a grid over its faces' part on the 4:3 screen (judge_aside's look; a face at
     * both sides twice, as its copy there) */
    int looked = 0;
    const auto look = [&](int fixed, float step, int &seen, int &sky) {
      seen = sky = looked = 0;
      for (int pass = 0; pass < 2; pass++)
        for (const Flat &f : flats)
        {
          if (sky >= SKY_SEEN) return;
          if (pass && !(f.x0 < left43 && f.x1 > right43)) continue;
          const float x0 = std::max(f.x0, left43), x1 = std::min(f.x1, right43);
          const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));
          if (x0 >= x1 || y0 >= y1) continue;
          const int nx = fixed ? fixed : std::clamp(int(std::ceil((x1 - x0) / step)), 1, GRID);
          const int ny = fixed ? fixed : std::clamp(int(std::ceil((y1 - y0) / step)), 1, GRID);
          for (int g = 0; g < nx * ny && sky < SKY_SEEN; g++)
          {
            const float x = x0 + (x1 - x0) * (g % nx + 0.5f) / nx, y = y0 + (y1 - y0) * (g / nx + 0.5f) / ny;
            const float iz = depth_at(f, x, y);
            if (iz < 0.f) continue;
            looked++;
            bool hidden = false, behind = false;
            const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
            for (const u32 o : cells[size_t(r) * cols + c])
              if (!hidden && near_window[o] == in.window)
              {
                const float d = depth_at(near[o], x, y);
                hidden = d > iz * 1.001f, behind = behind || d >= 0.f;
              }
            seen += !hidden, sky += !hidden && !behind;
          }
        }
    };
    /* whether the game has another dressing of it there: most of its part on the 4:3 screen at the
     * very depth of one of the game's own faces */
    const auto twin = [&]() {
      int points = 0, twins = 0;
      for (const Flat &f : flats)
      {
        const float x0 = std::max(f.x0, left43), x1 = std::min(f.x1, right43);
        const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));
        if (x0 >= x1 || y0 >= y1) continue;
        for (int g = 0; g < 36; g++)
        {
          const float x = x0 + (x1 - x0) * (g % 6 + 0.5f) / 6, y = y0 + (y1 - y0) * (g / 6 + 0.5f) / 6;
          const float iz = depth_at(f, x, y);
          if (iz < 0.f) continue;
          points++;
          const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
          for (const u32 o : cells[size_t(r) * cols + c])
            if (near_window[o] == in.window)
              if (const float d = depth_at(near[o], x, y); d >= 0.f && std::fabs(d - iz) <= TWIN_DEPTH * iz) { twins++; break; }
        }
      }
      return !points || twins * 2 >= points;
    };
    /* whether the game draws that very thing by itself there, a little away (a thing to shoot:
     * the world has it where a scenery list had it): a good part of it on the 4:3 screen over or
     * under an object of the game's own of its model */
    const auto doubled = [&]() {
      int points = 0, twice = 0;
      for (const Flat &f : flats)
      {
        const float x0 = std::max(f.x0, left43), x1 = std::min(f.x1, right43);
        const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));
        if (x0 >= x1 || y0 >= y1) continue;
        for (int g = 0; g < 36; g++)
        {
          const float x = x0 + (x1 - x0) * (g % 6 + 0.5f) / 6, y = y0 + (y1 - y0) * (g / 6 + 0.5f) / 6;
          if (depth_at(f, x, y) < 0.f) continue;
          points++;
          const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
          for (const u32 o : cells[size_t(r) * cols + c])
            if (near_window[o] == in.window && near_model[o] == in.model && depth_at(near[o], x, y) >= 0.f) { twice++; break; }
        }
      }
      return points && twice * 4 >= points;
    };
    /* whether it goes through one of the game's own faces there: before that face at some of its
     * points on the 4:3 screen and behind it at others (the wall of the room to come, through
     * this room's wall) */
    const auto through = [&]() {
      constexpr float APART = 0.005f;
      constexpr int EACH = 2, PART = 10;   /* (set against a wall it is a little in it: a tenth at least) */
      std::unordered_map<u32, std::pair<int, int>> sides;   /* a face of the game's: points before it, behind it */
      for (const Flat &f : flats)
      {
        const float x0 = std::max(f.x0, left43), x1 = std::min(f.x1, right43);
        const float y0 = std::max(f.y0, 0.f), y1 = std::min(f.y1, float(HEIGHT));
        if (x0 >= x1 || y0 >= y1) continue;
        for (int g = 0; g < 36; g++)
        {
          const float x = x0 + (x1 - x0) * (g % 6 + 0.5f) / 6, y = y0 + (y1 - y0) * (g / 6 + 0.5f) / 6;
          const float iz = depth_at(f, x, y);
          if (iz < 0.f) continue;
          const int c = std::clamp(int((x - left) / CELL), 0, cols - 1), r = std::clamp(int(y / CELL), 0, rows - 1);
          for (const u32 o : cells[size_t(r) * cols + c])
            if (near_window[o] == in.window)
              if (const float d = depth_at(near[o], x, y); d >= 0.f)
              {
                if (d < iz * (1.f - APART)) sides[o].first++;
                else if (d > iz * (1.f + APART)) sides[o].second++;
              }
        }
      }
      for (const auto &side : sides)
        if (const int less = std::min(side.second.first, side.second.second); less >= EACH && less * PART >= side.second.first + side.second.second) return true;
      return false;
    };
    if (left_behind)   /* it fills the gap the game left, unless the game has another dressing there */
    {
      if (!twin()) more.aside = SceneMore::WHOLE, m_world_side_whole++;
      m_world_side++;
      continue;
    }
    int seen = 0, sky = 0, unused = 0;
    look(0, 2.f, unused, sky);
    if (!aside && sky < SKY_SEEN) look(6, 0.f, seen, unused);
    const bool refuse = sky >= SKY_SEEN;
    if (refuse)
    {
      m_extra_refused[key] = m_extra_list;
      m_extra_shown.erase(key);
    }
    else if (aside)
    {
      int over = 0;
      if (across) look(6, 0.f, over, unused);
      if (!across || over * 2 <= looked)
      {
        /* A piece of the stretch to come, seen at the side, now coming onto the 4:3 screen where
         * the game does not draw it yet (FILE 2's shop: a white cabinet behind the counter, the
         * game's from the next stretch on): cut at the 4:3 screen's edge it was wiped away as the
         * camera turned towards it. It is where the game is about to put it, so it is drawn
         * whole, each pixel by its own depth. Not when the game has another dressing of it there
         * (the world's clashes; one at its very depth; or an object of the game's own of its
         * model over it: FILE 2's lifebuoys were seen twice), nor
         * when it goes through a wall of the game's (the corridor to come, through this room's) */
        static const bool cut = getenv("VC2_WORLD_CUT") != nullptr;   /* (tests: the old way) */
        if (!cut && j.beside && !doubled() && !m_world->clashes_at(j.piece, m_side_stretch) && !twin() && !through()) more.aside = SceneMore::WHOLE, m_world_side_whole++;
        m_world_side++;
        continue;
      }
      m_extra_shown.erase(key);
    }
    else if (!seen)
    {
      m_extra_shown[key] = m_extra_list;
      m_world_side++;
      continue;
    }
    if (!refuse && m_dressing) m_extra_dressed_out[key] = m_dressing;
    more.aside = SceneMore::LEFT_OUT;
    m_world_side_out++;
  }
}

/* WORLD MAP: each scene object of this list as a piece of the world (m_world): its model (the
 * models' table, by the object's addresses) standing where it stands in the world, with the
 * camera exactly as the scenery gives it (scenery_camera: the object's matrix is the camera's
 * times its place, so its move taken back to the world is its place) */
void Model2Video::tag_scene()
{
  m_scene_tags.assign(m_scene.instances.size(), -1);
  const world::World *w = m_world;
  if (!w || w->instances.empty() || !m_data_rom || m_scene.instances.empty()) return;
  const auto key = [](u32 tpa, u32 tha, u32 oba) { return (uint64_t(oba) << 40) ^ (uint64_t(tha) << 20) ^ tpa; };
  if (m_shape_models.empty())
    for (uint32_t model = 0; model <= LAST_MODEL && MODELS + 16 * size_t(model) + 16 <= m_data_rom_size; model++)
    {
      u32 words[4];
      std::memcpy(words, m_data_rom + MODELS + 16 * size_t(model), 16);
      m_shape_models.emplace(key(words[1], words[2], words[3]), model);
    }
  /* the scene's window: the one with the most of the game's own objects */
  u32 count[256] = {};
  for (const scene::Instance &in : m_scene.instances) count[in.window] += in.tag == 0;
  const int window = int(std::max_element(count, count + 256) - count);
  Camera cam;
  if (!scenery_camera(cam, window)) return;   /* (add_world_side's for this list, when it has it) */
  m_world_lists++;
  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
  {
    const scene::Instance &in = m_scene.instances[i];
    if (int(in.window) != window) continue;
    if (in.tag != 0)   /* (VC2 wide screen: our extras are the world's) */
    {
      if (in.tag != screen::EXTRA_ID) m_motion->mark_world(m_scene_more[i].object);
      continue;
    }
    float t[3], p[3];
    for (int k = 0; k < 3; k++) t[k] = in.scale != 1.f ? in.matrix[9 + k] * in.scale : in.matrix[9 + k];
    to_world(cam, t, p);
    const auto range = m_shape_models.equal_range(key(in.texture_points, in.texture_headers, in.model));
    for (auto it = range.first; it != range.second && m_scene_tags[i] < 0; ++it) m_scene_tags[i] = w->find(it->second, {p[0], p[1], p[2]});
    (m_scene_tags[i] >= 0 ? m_world_tagged : m_world_untagged)++;
    if (m_scene_tags[i] < 0) continue;
    m_motion->mark_world(m_scene_more[i].object);   /* STEADY COCKPIT: never the car */
    SceneMore &more = m_scene_more[i];
    if (const u32 joined = welded(m_scene_tags[i], more.first_face); joined != more.first_face) more.first_face = joined, m_world_welded++;   /* SEAMS */
  }
}

/* SEAMS: every piece of the world with its faces' corners in the world, joined where they nearly
 * meet (world::weld, SEAM_GAP as the usual path's close_cracks), and back in the piece's own
 * space as faces of its own. Once for each world: the whole stage's models are made here, at its
 * first list */
const Model2Video::WorldWeld &Model2Video::world_weld()
{
  const world::World &w = *m_world;
  const auto found = m_world_welds.try_emplace(w.id);
  WorldWeld &weld = found.first->second;
  if (!found.second) return weld;
  const auto began = std::chrono::steady_clock::now();
  const size_t n = w.instances.size();
  weld.from.assign(n, ~0u), weld.to.assign(n, ~0u);
  std::vector<u32> count(n, 0);
  for (size_t i = 0; i < n; i++)
  {
    const uint32_t model = w.instances[i].place.model;
    const size_t at = MODELS + 16 * size_t(model);
    if (model > LAST_MODEL || at + 16 > m_data_rom_size) continue;
    u32 words[4];
    std::memcpy(words, m_data_rom + at, 16);
    if ((words[1] | words[2]) & 0x800000) continue;   /* (its texture words in the RAM: another look each time) */
    scene::Instance probe;
    probe.model = words[3], probe.texture_points = words[1], probe.texture_headers = words[2], probe.links = 0xfffff;
    SceneMore look;
    scene_faces_for(probe, look);
    if (look.faces) weld.from[i] = look.first_face, count[i] = look.faces;
  }
  std::vector<world::Vec3> points;
  std::vector<uint32_t> shape;
  /* (each piece a shape: its own corners are as its model has them, a poster's dark edge is a
   * face a few millimetres bigger behind it; what is joined is one piece to the next, and not
   * to another dressing of itself, which the game never shows with it) */
  for (size_t i = 0; i < n; i++)
    for (u32 f = 0; f < count[i]; f++)
    {
      const scene::GpuFace &face = m_gpu_faces[weld.from[i] + f];
      for (int j = 0; j < (face.attr & 1 ? 4 : 3); j++)
        points.push_back(w.instances[i].place.pose.apply({face.corner[j][0], face.corner[j][1], face.corner[j][2]})), shape.push_back(uint32_t(i));
    }
  const auto dressings = [&](uint32_t a, uint32_t b) {
    const std::vector<int> &c = w.instances[a].clashes;
    return std::find(c.begin(), c.end(), int(b)) != c.end();
  };
  const std::vector<world::Vec3> was = points;
  weld.corners = points.size();
  weld.moved = world::weld(points, SEAM_GAP, &shape, dressings);
  if (!weld.moved) return weld;
  size_t at = 0;
  for (size_t i = 0; i < n; i++)
  {
    const size_t first = at;
    bool moved = false;
    for (u32 f = 0; f < count[i]; f++)
      for (int j = 0; j < (m_gpu_faces[weld.from[i] + f].attr & 1 ? 4 : 3); j++, at++) moved |= std::memcmp(&points[at], &was[at], sizeof points[at]) != 0;
    if (!moved) continue;
    /* back from the world: the pose's turn the other way round (a pose that is not a turn and a
     * move, which would not bring a corner back to where it was: the piece as it is) */
    const world::Pose &pose = w.instances[i].place.pose;
    const auto back = [&](const world::Vec3 &p, float *c) {
      const float d[3] = {p.x - pose.t.x, p.y - pose.t.y, p.z - pose.t.z};
      for (int k = 0; k < 3; k++) c[k] = pose.r[0][k] * d[0] + pose.r[1][k] * d[1] + pose.r[2][k] * d[2];
    };
    std::vector<scene::GpuFace> joined(m_gpu_faces.begin() + weld.from[i], m_gpu_faces.begin() + weld.from[i] + count[i]);
    bool ok = true;
    size_t k = first;
    for (scene::GpuFace &face : joined)
    {
      const int corners = face.attr & 1 ? 4 : 3;
      for (int j = 0; j < corners && ok; j++, k++)
      {
        float c[3];
        back(was[k], c);
        ok = std::fabs(c[0] - face.corner[j][0]) < 0.1f * SEAM_GAP && std::fabs(c[1] - face.corner[j][1]) < 0.1f * SEAM_GAP && std::fabs(c[2] - face.corner[j][2]) < 0.1f * SEAM_GAP;
        if (ok && std::memcmp(&points[k], &was[k], sizeof points[k]) != 0) back(points[k], face.corner[j]);
      }
      if (corners == 3) std::copy(face.corner[2], face.corner[2] + 3, face.corner[3]);   /* (a triangle's fourth is its third) */
    }
    if (!ok) continue;
    weld.to[i] = u32(m_gpu_faces.size()), weld.pieces++;
    m_gpu_faces.insert(m_gpu_faces.end(), joined.begin(), joined.end());
  }
  static const bool tell = getenv("VC2_WORLD_STATS") != nullptr;
  if (tell)
    printf("world weld: %zu pieces, %llu corners, %llu moved in %llu pieces, %zu faces in all, %.1f ms\n", n, (unsigned long long)weld.corners,
           (unsigned long long)weld.moved, (unsigned long long)weld.pieces, m_gpu_faces.size(),
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
  return weld;
}

/* the faces a piece of the world is drawn with: its joined ones when it has them and
 * `first_face` are its model's own */
u32 Model2Video::welded(int piece, u32 first_face)
{
  if (!m_weld_world || !m_world || piece < 0 || !m_data_rom) return first_face;
  const WorldWeld &weld = world_weld();
  if (size_t(piece) >= weld.to.size() || weld.from[size_t(piece)] != first_face || weld.to[size_t(piece)] == ~0u) return first_face;
  return weld.to[size_t(piece)];
}

/* SUN indoors: where the camera rides inside. The game cuts each stage and route (0x502010,
 * 0x5060ec) in stretches of the camera's ride (0x50a06c; wide_scenery.cpp), and its buildings,
 * stations and trains are stretches of their own, found riding the stages (vcop2_headless
 * --debug-jump) with the sky of its back planes nowhere in the picture. FILE 1 is stage 0,
 * FILE 2 stage 2, FILE 3 stage 1; route 0 only (the way taken when no sign is shot) */
static bool camera_inside(uint32_t stage, uint32_t route, uint32_t stretch)
{
  static const struct { uint32_t stage, first, last; } INSIDE[] = {
    {0, 1, 1},     /* FILE 1: the jewelry shop */
    {2, 8, 12},    /* FILE 2: the terminal (its areas 2 and 3 not ridden: the headless stops there) */
    {1, 0, 9},     /* FILE 3: the station and the train */
    {1, 15, 36},   /* the train again, the stations and tunnels, the base */
  };
  if (route != 0) return false;
  for (const auto &r : INSIDE)
    if (stage == r.stage && stretch >= r.first && stretch <= r.last) return true;
  return false;
}

/* m_sun_share goes to 0 inside (over a second, as the camera goes through the door), to 1 out
 * (over one), eased at both ends; at once at a cut */
void Model2Video::follow_indoors()
{
  bool inside = false;
  if (m_workram)
  {
    uint32_t stage, route, stretch;
    std::memcpy(&stage, m_workram + 0x2010, 4);
    std::memcpy(&route, m_workram + 0x60ec, 4);
    std::memcpy(&stretch, m_workram + 0xa06c, 4);
    inside = camera_inside(stage, route, stretch);
  }
  /* the game counts a building as entered while the camera still walks the street to its door
   * (the jewelry shop: 180 lists before): the light changes only once a roof is over the ground
   * ROOF_AHEAD in front of the camera, or the shot started inside, or after INSIDE_LATE lists
   * (a hall too high to find its roof) */
  if (!inside) m_inside_lists = 0, m_under_roof = false;
  else if (!m_under_roof)
  {
    const float roof = roof_over(ROOF_AHEAD);
    m_under_roof = m_cam_cut || (roof > 0.f && roof < ROOF_HIGH) || ++m_inside_lists > INSIDE_LATE;
  }
  if (static const char *log = getenv("VC2_ROOFLOG"); log)
  {
    static FILE *f = fopen(log, "w");
    uint32_t stretch = 0;
    if (m_workram) std::memcpy(&stretch, m_workram + 0xa06c, 4);
    fprintf(f, "%u st %u in %d roofed %d share %.3f roof %.2f cut %d\n", m_extra_list, stretch, inside, m_under_roof, m_sun_share, roof_over(ROOF_AHEAD), m_cam_cut);
    fflush(f);
  }
  const float target = inside && m_under_roof ? 0.f : 1.f;
  if (m_cam_cut) m_sun_walk = target;   /* another shot: at once */
  else m_sun_walk += std::clamp(target - m_sun_walk, -1.f / FADE_IN, 1.f / FADE_OUT);
  m_sun_share = m_sun_walk * m_sun_walk * (3.f - 2.f * m_sun_walk);
}

float Model2Video::roof_over(float ahead) const
{
  if (!m_cam.ok) return -1.f;
  const float *up = m_cam.axis + 3;
  const auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  float fwd[3] = {-up[2] * up[0], -up[2] * up[1], 1.f - up[2] * up[2]};   /* (0, 0, 1) on the ground's plane */
  const float fl = std::sqrt(dot(fwd, fwd));
  if (!(fl > 0.1f)) return -1.f;
  for (float &f : fwd) f /= fl;
  const float side[3] = {up[1] * fwd[2] - up[2] * fwd[1], up[2] * fwd[0] - up[0] * fwd[2], up[0] * fwd[1] - up[1] * fwd[0]};
  float best = -1.f;
  const auto over = [&](const float (*c)[3], int corners) {
    float q[4][2], h[4];
    for (int i = 0; i < corners; i++)
    {
      const float d[3] = {c[i][0] - fwd[0] * ahead, c[i][1] - fwd[1] * ahead, c[i][2] - fwd[2] * ahead};
      h[i] = dot(d, up), q[i][0] = dot(d, fwd), q[i][1] = dot(d, side);
    }
    /* the straight line up through the polygon, seen from above */
    int pos = 0, neg = 0;
    for (int i = 0; i < corners; i++)
    {
      const float *a = q[i], *b = q[(i + 1) % corners];
      const float cr = a[0] * b[1] - a[1] * b[0];
      pos += cr > 0.f, neg += cr < 0.f;
    }
    if (pos && neg) return;
    if (!pos && !neg) return;   /* (seen edge on: a wall) */
    /* the height there: the plane of its first three corners */
    const float e1[3] = {q[1][0] - q[0][0], q[1][1] - q[0][1], h[1] - h[0]}, e2[3] = {q[2][0] - q[0][0], q[2][1] - q[0][1], h[2] - h[0]};
    const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    if (std::fabs(n[2]) < 1e-6f) return;
    const float height = h[0] + (n[0] * q[0][0] + n[1] * q[0][1]) / n[2];
    if (height > ROOF_LOW && (best < 0.f || height < best)) best = height;
  };
  if (m_scene_listed)   /* SCENE DRAWN: the faces of the list's objects, each placed by its matrix */
  {
    for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
    {
      const scene::Instance &in = m_scene.instances[i];
      const SceneMore &more = m_scene_more[i];
      if (!more.casts || !more.faces || int(in.window) != m_sun_window || in.focus[0] == 0.f || in.focus[1] == 0.f) continue;
      float m[12];
      for (int k = 0; k < 12; k++) m[k] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];
      for (u32 f = 0; f < more.faces; f++)
      {
        const scene::GpuFace &face = m_gpu_faces[more.first_face + f];
        if (((face.attr >> 8) & 3) == 0 || (face.header[0] & 0xa000) != 0) continue;   /* (casts none) */
        const int corners = face.attr & 1 ? 4 : 3;
        float c[4][3];
        for (int j = 0; j < corners; j++)
          for (int k = 0; k < 3; k++)
            c[j][k] = face.corner[j][0] * m[k] + face.corner[j][1] * m[3 + k] + face.corner[j][2] * m[6 + k] + m[9 + k];
        over(c, corners);
      }
    }
    return best;
  }
  for (const Caster &c : m_casters)
    if (c.window == m_sun_window && c.corners >= 3) over(c.c, c.corners);
  return best;
}

float Model2Video::lamp_cast(const float (*c)[3], int corners) const
{
  if (!m_cam.ok) return 1.f;
  const float *up = m_cam.axis + 3;
  float low = 1e30f;
  for (int i = 0; i < corners; i++) low = std::min(low, c[i][0] * up[0] + c[i][1] * up[1] + c[i][2] * up[2]);
  const float k = std::clamp((low - LAMP_CEILING_LOW) / (LAMP_CEILING - LAMP_CEILING_LOW), 0.f, 1.f);
  return 1.f - k * k * (3.f - 2.f * k);
}

void Model2Video::fade_casters()
{
  const float step = 1.f / CASTER_FADE;
  std::unordered_map<uint64_t, float> was, lamp_was;
  was.swap(m_caster_in);
  lamp_was.swap(m_lamp_in);
  const bool at_once = m_cam_cut || !m_cam.ok || !m_cam_was.ok || was.empty();
  for (const Caster &c : m_casters)
  {
    const auto it = was.find(c.key);
    m_caster_in[c.key] = at_once ? 1.f : it == was.end() ? step : std::min(1.f, it->second + step);
    const float lamp = lamp_cast(c.c, c.corners);
    const auto l = lamp_was.find(c.key);
    m_lamp_in[c.key] = at_once || l == lamp_was.end() ? lamp : l->second + std::clamp(lamp - l->second, -1.f / LAMP_FADE, 1.f / LAMP_FADE);
  }
  /* the gone ones, kept where they were in the world; none across a cut */
  for (GoneCaster &g : m_casters_gone) g.in -= step;
  if (at_once) m_casters_gone.clear();
  else
  {
    m_casters_gone.erase(std::remove_if(m_casters_gone.begin(), m_casters_gone.end(), [](const GoneCaster &g) { return g.in <= 0.f; }), m_casters_gone.end());
    for (const auto &[key, in] : was)
    {
      if (m_caster_in.count(key) || in - step <= 0.f) continue;
      const auto it = m_casters_was.find(key);
      if (it == m_casters_was.end()) continue;
      const Caster &c = it->second;
      GoneCaster g;
      const auto l = lamp_was.find(key);
      g.window = c.window, g.corners = c.corners, g.in = in - step, g.lamp = l == lamp_was.end() ? 1.f : l->second;
      for (int i = 0; i < c.corners; i++) to_world(m_cam_was, c.c[i], g.w[i]);
      m_casters_gone.push_back(g);
    }
    if (m_casters_gone.size() > MAX_CASTERS) m_casters_gone.clear();
  }
}

/* SCENE DRAWN: fade_casters for whole objects. One that joins the list casts more with each list,
 * one that leaves it goes on casting where it was in the world, less with each list */
void Model2Video::fade_objects()
{
  const float step = 1.f / CASTER_FADE;
  std::unordered_map<uint64_t, ObjectCast> was;
  was.swap(m_object_cast);
  if (!m_scene_listed) { m_objects_gone.clear(); m_props_made.clear(); return; }
  const bool at_once = m_cam_cut || !m_cam.ok || !m_cam_was.ok || was.empty();
  /* (a PROP TO COME the game has just made: the game's own goes on with the shadow the world's cast) */
  for (const auto &[ours, own] : m_props_made)
  {
    const uint64_t from = m_motion->object_key(ours), to = m_motion->object_key(own);
    const auto it = was.find(from);
    if (it == was.end() || from == to || was.count(to)) continue;
    ObjectCast cast = std::move(it->second);
    was.erase(it);
    was.emplace(to, std::move(cast));
  }
  m_props_made.clear();
  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
  {
    const scene::Instance &in = m_scene.instances[i];
    const SceneMore &more = m_scene_more[i];
    /* (in whatever window, as fade_casters: the sun's window is another one for a few lists
     * when a flash covers the screen, and the shadows go on from where they were after it; one
     * judge_aside took out of the picture still casts, as its polygons in m_casters) */
    if (!more.casts || !more.faces) continue;
    const uint64_t key = m_motion->object_key(more.object);
    const auto it = was.find(key);
    ObjectCast &o = m_object_cast[key];
    o.in = at_once ? 1.f : it == was.end() ? step : std::min(1.f, it->second.in + step);
    o.first_face = more.first_face, o.faces = more.faces, o.window = u8(in.window);
    for (int k = 0; k < 12; k++) o.matrix[k] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];
    std::copy(more.box, more.box + 6, o.box);
    /* SUN indoors: how much each of its faces is not the ceiling (lamp_cast), going from none to
     * all over LAMP_FADE lists at the most (m_lamp_in); followed out of doors too, ready when the
     * lamps come */
    const bool follows = !at_once && it != was.end() && it->second.first_face == o.first_face && it->second.lamp.size() == o.faces;
    if (follows) o.lamp = std::move(it->second.lamp);
    else o.lamp.assign(o.faces, 1.f);
    for (u32 f = 0; f < o.faces; f++)
    {
      const scene::GpuFace &face = m_gpu_faces[o.first_face + f];
      if (((face.attr >> 8) & 3) == 0 || (face.header[0] & 0xa000) != 0) continue;   /* (casts none) */
      const int corners = face.attr & 1 ? 4 : 3;
      float c[4][3];
      for (int i = 0; i < corners; i++)
        for (int k = 0; k < 3; k++)
          c[i][k] = face.corner[i][0] * o.matrix[k] + face.corner[i][1] * o.matrix[3 + k] + face.corner[i][2] * o.matrix[6 + k] + o.matrix[9 + k];
      const float lamp = lamp_cast(c, corners);
      o.lamp[f] = follows ? o.lamp[f] + std::clamp(lamp - o.lamp[f], -1.f / LAMP_FADE, 1.f / LAMP_FADE) : lamp;
    }
  }
  for (GoneObject &g : m_objects_gone) g.in -= step;
  if (at_once) { m_objects_gone.clear(); return; }
  m_objects_gone.erase(std::remove_if(m_objects_gone.begin(), m_objects_gone.end(), [](const GoneObject &g) { return g.in <= 0.f; }), m_objects_gone.end());
  for (const auto &[key, o] : was)
  {
    if (m_object_cast.count(key) || o.in - step <= 0.f) continue;
    GoneObject g;
    g.first_face = o.first_face, g.faces = o.faces, g.in = o.in - step, g.window = o.window;
    g.lamp = o.lamp;
    std::copy(o.box, o.box + 6, g.box);
    /* its axes turned and its origin moved to the world, from the camera it was last seen by */
    const float none[3] = {0.f, 0.f, 0.f};
    float origin[3];
    to_world(m_cam_was, none, origin);
    for (int a = 0; a < 4; a++)
    {
      to_world(m_cam_was, o.matrix + 3 * a, g.world + 3 * a);
      if (a < 3) for (int k = 0; k < 3; k++) g.world[3 * a + k] -= origin[k];
    }
    m_objects_gone.push_back(g);
  }
  if (m_objects_gone.size() > 4096) m_objects_gone.clear();
}

void Model2Video::export_casters(std::vector<GpuVertex> &out, float t) const
{
  /* between two lists (MOTION SMOOTH) each corner that far from where it was in the previous
   * list, as the polygons it shades are placed; not across a cut, nor for a polygon that jumped
   * (more than a quarter of its distance and 4 units: its key went to another one, an enemy
   * thrown back by a shot), which a caster stretched from there to here would shade all along */
  const bool blend = t < 1.f && !m_cam_cut && !m_casters_was.empty();
  /* SUN indoors: the ceiling and what hangs from it is where the lamps are, and casts nothing
   * (m_lamp_in): it would shade the whole room */
  const bool lamps = m_sun_share < LAMPS_BELOW && m_cam.ok;
  GpuVertex d{};
  d.sun = 0x200;
  for (const Caster &c : m_casters)
  {
    if (c.window != m_sun_window) continue;
    float lamp = 1.f;
    if (lamps)
    {
      const auto l = m_lamp_in.find(c.key);
      if (l != m_lamp_in.end()) lamp = l->second;
      if (lamp <= 0.f) continue;
    }
    const Caster *was = nullptr;
    if (blend)
    {
      const auto it = m_casters_was.find(c.key);
      if (it != m_casters_was.end() && it->second.corners == c.corners)
      {
        was = &it->second;
        for (int i = 0; i < c.corners && was; i++)
        {
          const float *a = c.c[i], *b = was->c[i];
          const float moved = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
          const float far = std::max(std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
          if (moved > 0.25f * far + 4.f) was = nullptr;
        }
      }
    }
    const auto in = m_caster_in.find(c.key);
    d.sun = 0x200 | int32_t(std::clamp((in == m_caster_in.end() ? 1.f : in->second) * lamp, 0.f, 1.f) * 255.f + 0.5f) << 12;
    for (int k = 2; k < c.corners; k++)
      for (int i : {0, k - 1, k})
      {
        for (int j = 0; j < 3; j++) d.view[j] = was ? was->c[i][j] + (c.c[i][j] - was->c[i][j]) * t : c.c[i][j];
        out.push_back(d);
      }
  }
  /* the gone ones, where they were in the world, seen from where the camera is (between two
   * lists, where it is at t) */
  if (!m_cam.ok) return;
  for (const GoneCaster &g : m_casters_gone)
  {
    if (g.window != m_sun_window || (lamps && g.lamp <= 0.f)) continue;
    float cam[4][3];
    for (int i = 0; i < g.corners; i++)
    {
      to_camera(m_cam, g.w[i], cam[i]);
      if (t < 1.f && m_cam_was.ok && !m_cam_cut)
      {
        float b[3];
        to_camera(m_cam_was, g.w[i], b);
        for (int j = 0; j < 3; j++) cam[i][j] = b[j] + (cam[i][j] - b[j]) * t;
      }
    }
    d.sun = 0x200 | int32_t(std::clamp(g.in * (lamps ? g.lamp : 1.f), 0.f, 1.f) * 255.f + 0.5f) << 12;
    for (int k = 2; k < g.corners; k++)
      for (int i : {0, k - 1, k})
      {
        for (int j = 0; j < 3; j++) d.view[j] = cam[i][j];
        out.push_back(d);
      }
  }
}

bool Model2Video::sun_shadow_world(float up[3], float origin[3], float t) const
{
  if (!m_cam.ok) return false;
  const float zero[3] = {0, 0, 0};
  to_camera(m_cam, zero, origin);
  for (int k = 0; k < 3; k++) up[k] = m_cam.axis[3 + k];
  if (t < 1.f && m_cam_was.ok && !m_cam_cut)
  {
    float was[3];
    to_camera(m_cam_was, zero, was);
    for (int k = 0; k < 3; k++)
      origin[k] = was[k] + (origin[k] - was[k]) * t, up[k] = m_cam_was.axis[3 + k] + (up[k] - m_cam_was.axis[3 + k]) * t;
  }
  return true;
}

bool Model2Video::sun_shadow_direction(float out[3], float t) const
{
  if (!m_sun.on || !m_sun_now_ok) return false;
  const bool lamps = m_sun_share < LAMPS_BELOW;   /* SUN indoors: the ceiling's lamps */
  const float *now = lamps ? m_lamp_now : m_sun_now;
  out[0] = now[0], out[1] = now[1], out[2] = now[2];
  const float *w = lamps ? m_lamp_was : m_sun_was;
  if (t < 1.f && m_sun_was_ok && w[0] * out[0] + w[1] * out[1] + w[2] * out[2] > 0.9f)   /* (not across a cut) */
    for (int k = 0; k < 3; k++) out[k] = w[k] + (out[k] - w[k]) * t;
  const float l = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
  if (!(l > 0.f)) return false;
  for (int k = 0; k < 3; k++) out[k] /= l;
  return true;
}

void Model2Video::sun_follow_camera()
{
  const auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  const auto norm = [](float *v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.f) v[0] /= l, v[1] /= l, v[2] /= l;
    return l > 0.f;
  };
  const auto cross = [](const float *a, const float *b, float *out) {
    out[0] = a[1] * b[2] - a[2] * b[1], out[1] = a[2] * b[0] - a[0] * b[2], out[2] = a[0] * b[1] - a[1] * b[0];
  };
  const auto turn = [](const float *m, const float *v, float *out) {   /* row major */
    for (int i = 0; i < 3; i++) out[i] = m[3 * i] * v[0] + m[3 * i + 1] * v[1] + m[3 * i + 2] * v[2];
  };
  const FrameMotion::Turns turns = m_motion->turns(m_raster->poly_list, m_raster->poly_list_index);
  float up[3], x[3];
  std::copy(m_sun_now, m_sun_now + 3, m_sun_was);   /* the previous list's, for the pictures between */
  std::copy(m_lamp_now, m_lamp_now + 3, m_lamp_was);
  m_sun_was_ok = m_sun_now_ok;
  m_sun_now_ok = false;
  m_cam_was = m_cam;
  m_cam.ok = false;
  /* up: the scenery's. With the game's camera in the RAM, the one near where its pitch puts it
   * (within a quarter of a degree of it everywhere but where the scenery is not upright: in the
   * jewelry shop the lamps and showcases lying on their side are more polygons than what stands
   * and their axis took up 70 degrees away now and then); with no scenery up near it, the RAM's */
  if (m_workram)
  {
    int16_t pitch;
    std::memcpy(&pitch, m_workram + CAMERA_PITCH, 2);
    const float p = float(pitch) * (2.f * 3.14159265f / 65536.f);
    const float ram_up[3] = {0.f, std::cos(p), std::sin(p)};
    if (!m_motion->scenery_axes(m_raster->poly_list, m_raster->poly_list_index, up, x, ram_up))
      std::copy(ram_up, ram_up + 3, up), x[0] = 1.f, x[1] = x[2] = 0.f;
  }
  else if (!m_motion->scenery_axes(m_raster->poly_list, m_raster->poly_list_index, up, x)) { m_sun_ready = m_sun_known = false; return; }
  norm(up);
  float *wx = m_sun_world, *wy = m_sun_world + 3, *wz = m_sun_world + 6;
  /* the scenery's x, square to up, and its 3 other square turns */
  float gx[3], gz[3];
  const float d = dot(x, up);
  for (int k = 0; k < 3; k++) gx[k] = x[k] - d * up[k];
  if (!norm(gx)) { m_sun_ready = m_sun_known = false; return; }
  cross(gx, up, gz);
  bool steady = false;   /* the camera's turn is known */
  if (m_sun_known)
  {
    float was_up[3];
    turn(turns.camera, wy, was_up);
    steady = turns.found && dot(was_up, up) > 0.9986f;   /* 3 degrees */
  }
  /* the world's x: at the game's own camera heading (its yaw in the work RAM: the scenery's axes
   * are square to it in every stage), at yaw from the camera's x towards its z, both laid flat.
   * The same street has its sun on the same side whatever way the camera came to it. The
   * picture's shake is not in the RAM: while the camera's turn since the previous list is known,
   * the previous list's x turned with it, and drawn a tenth of the way to the RAM's heading */
  if (m_workram)
  {
    std::memcpy(&m_cam.yaw, m_workram + CAMERA_YAW, 4);
    const float yaw = float(double(m_cam.yaw & ~0xffff) * (2.0 * 3.14159265358979 / 4294967296.0));   /* (the pitch out) */
    float e1[3] = {1.f - up[0] * up[0], -up[0] * up[1], -up[0] * up[2]}, e3[3], heading[3];
    norm(e1);
    cross(e1, up, e3);
    for (int k = 0; k < 3; k++) heading[k] = std::cos(yaw) * e1[k] + std::sin(yaw) * e3[k];
    std::copy(heading, heading + 3, wx);
    if (m_sun_known && steady)
    {
      float t[3];
      turn(turns.camera, m_cam_was.ok ? m_cam_was.axis : m_sun_world, t);
      const float e = dot(t, up);
      for (int k = 0; k < 3; k++) t[k] -= e * up[k];
      if (norm(t) && dot(t, heading) > 0.9848f)   /* within 10 degrees: else a cut the turn did not see */
      {
        for (int k = 0; k < 3; k++) wx[k] = t[k] + 0.1f * (heading[k] - t[k]);
        norm(wx);
      }
    }
    m_sun_known = true;
  }
  else if (m_sun_known)
  {
    float t[3];
    if (steady) turn(turns.camera, wx, t), std::copy(t, t + 3, wx);
    const float e = dot(wx, up);
    for (int k = 0; k < 3; k++) wx[k] -= e * up[k];
    norm(wx);
    const float c = dot(wx, gx), s = dot(wx, gz);
    float cand[3];
    if (std::fabs(c) >= std::fabs(s)) for (int k = 0; k < 3; k++) cand[k] = c > 0 ? gx[k] : -gx[k];
    else for (int k = 0; k < 3; k++) cand[k] = s > 0 ? gz[k] : -gz[k];
    if (dot(cand, wx) > 0.9903f) std::copy(cand, cand + 3, wx);   /* within 8 degrees: the grid */
  }
  else
  {
    std::copy(gx, gx + 3, wx);
    m_sun_known = true;
  }
  std::copy(up, up + 3, wy);
  cross(wx, wy, wz);
  /* the camera exactly, from the scenery, when it can be had (else the RAM's, which has no shake) */
  Camera exact;
  const bool scenery = scenery_camera(exact);
  if (scenery) std::copy(exact.axis, exact.axis + 9, m_sun_world);
  /* the camera, when its place is in the RAM: a jump of more than 20 (a few steps) or a turn of
   * more than 30 degrees from the previous list's is another shot */
  if (m_workram)
  {
    std::copy(m_sun_world, m_sun_world + 9, m_cam.axis);
    if (scenery) std::copy(exact.eye, exact.eye + 3, m_cam.eye);
    else std::memcpy(m_cam.eye, m_workram + CAMERA_EYE, sizeof m_cam.eye);
    m_cam.ok = std::isfinite(m_cam.eye[0]) && std::isfinite(m_cam.eye[1]) && std::isfinite(m_cam.eye[2]);
    const float j[3] = {m_cam.eye[0] - m_cam_was.eye[0], m_cam.eye[1] - m_cam_was.eye[1], m_cam.eye[2] - m_cam_was.eye[2]};
    const uint32_t turned = uint32_t(m_cam.yaw - m_cam_was.yaw);
    m_cam_cut = !m_cam_was.ok || dot(j, j) > 20.f * 20.f || std::min(turned, 0u - turned) > 0x15555555u;
  }
  /* the light travels from the sun: azimuth from the world's z towards its x */
  const float az = m_sun.azimuth * 3.14159265f / 180.f, el = m_sun.elevation * 3.14159265f / 180.f;
  const float sv[3] = {-std::cos(el) * std::sin(az), -std::sin(el), -std::cos(el) * std::cos(az)};
  std::copy(sv, sv + 3, m_sun_sv);
  float now[3], next[3];
  for (int k = 0; k < 3; k++) now[k] = wx[k] * sv[0] + wy[k] * sv[1] + wz[k] * sv[2];
  if (steady) turn(turns.camera, now, next);
  else std::copy(now, now + 3, next);
  m_sun_light.x = next[0] * m_sun.gain, m_sun_light.y = next[1] * m_sun.gain, m_sun_light.pz = next[2] * m_sun.gain;
  m_sun_ready = true;
  std::copy(now, now + 3, m_sun_now);
  /* SUN indoors: the ceiling's lamps, nearly overhead, from the sun's side of the world (a light
   * fixed in the world as the sun is: the shadows stay put as the camera turns) */
  const float lel = LAMP_ELEVATION * 3.14159265f / 180.f;
  const float lv[3] = {-std::cos(lel) * std::sin(az), -std::sin(lel), -std::cos(lel) * std::cos(az)};
  for (int k = 0; k < 3; k++) m_lamp_now[k] = wx[k] * lv[0] + wy[k] * lv[1] + wz[k] * lv[2];
  m_sun_now_ok = true;
}

Model2Video::Model2Video(const u16 *texture_rom, size_t texture_words, const u32 *polygon_rom, size_t polygon_words)
  : m_raster(std::make_unique<raster_state>()), m_geo(std::make_unique<geo_state>()),
    m_destmap(512 * 512, 0), m_fillmap(512 * 512, 0),
    m_render_callbacks{&Model2Video::draw_scanline_solid<false>, &Model2Video::draw_scanline_solid<true>,
                       &Model2Video::draw_scanline_tex<false>, &Model2Video::draw_scanline_tex<true>},
    m_motion(std::make_unique<FrameMotion>()), m_meshes(polygon_rom, polygon_words)
{
  if (const char *mode = getenv("VC2_SCENE")) m_scene_check.on = std::strcmp(mode, "check") == 0;
  m_raster->texture_rom = texture_rom;                   /* raster_init */
  m_raster->texture_rom_mask = u32(texture_words - 1);
  m_geo->state = this;                                   /* geo_init */
  m_geo->raster = m_raster.get();
  m_geo->polygon_rom = polygon_rom;
  m_geo->polygon_rom_mask = u32(polygon_words - 1);
  for (int i = 0; i < 256; i++)                          /* video_start: colour space conversion */
    m_gamma_table[i] = u8(std::max((double(i) - 64.0) * 255.0 / 191.0, 0.0));
}

Model2Video::~Model2Video() = default;

/* MAME poly.h round_coordinate: rounds to the nearest integer, halves down */
static inline s32 round_coordinate(float value)
{
  s32 result = s32(std::floor(value));
  if (value > 0 && result < 0) return INT_MAX - 1;
  return result + (value - float(result) > 0.5f);
}

/* Convex polygon, pixel centres at +0.5, parameters interpolated linearly in screen space
 * (poly.h render_polygon); the scanline callbacks get [startx, stopx) and each parameter's
 * value at the first pixel centre plus its step per pixel. */
void Model2Video::raster_polygon(const rectangle &clip, scanline_fn fn, const poly_vertex *v, int n)
{
  int minv = 0, maxv = 0;
  for (int i = 1; i < n; i++)
  {
    if (v[i].y < v[minv].y) minv = i;
    if (v[i].y > v[maxv].y) maxv = i;
  }
  s32 miny = round_coordinate(v[minv].y), maxy = round_coordinate(v[maxv].y);
  if (miny < clip.min_y) miny = clip.min_y;
  if (maxy > clip.max_y + 1) maxy = clip.max_y + 1;
  if (maxy <= miny) return;

  /* walk forward (one side) and backward (the other) from the top vertex */
  int e[2][2] = {{minv, (minv + 1) % n}, {minv, (minv + n - 1) % n}};
  for (s32 y = miny; y < maxy; y++)
  {
    const float fully = float(y) + 0.5f;
    float sx[2], sp[2][3];
    for (int s = 0; s < 2; s++)
    {
      int steps = 0;
      while (v[e[s][1]].y < fully && e[s][1] != maxv && steps++ < n)
      {
        e[s][0] = e[s][1];
        e[s][1] = s == 0 ? (e[s][1] + 1) % n : (e[s][1] + n - 1) % n;
      }
      const poly_vertex &a = v[e[s][0]], &b = v[e[s][1]];
      const float dy = b.y - a.y;
      const float t = dy != 0.0f ? (fully - a.y) / dy : 0.0f;
      sx[s] = a.x + (b.x - a.x) * t;
      for (int k = 0; k < 3; k++) sp[s][k] = a.p[k] + (b.p[k] - a.p[k]) * t;
    }
    const int l = sx[0] <= sx[1] ? 0 : 1, r = 1 - l;
    s32 istartx = round_coordinate(sx[l]), istopx = round_coordinate(sx[r]);
    extent_t ext;
    const float width = sx[r] - sx[l];
    const float oow = width != 0.0f ? 1.0f / width : 0.0f;
    const float pre = float(istartx) + 0.5f - sx[l];
    for (int k = 0; k < 3; k++)
    {
      ext.param[k].dpdx = (sp[r][k] - sp[l][k]) * oow;
      ext.param[k].start = sp[l][k] + pre * ext.param[k].dpdx;
    }
    if (istartx < clip.min_x)
    {
      for (int k = 0; k < 3; k++) ext.param[k].start += float(clip.min_x - istartx) * ext.param[k].dpdx;
      istartx = clip.min_x;
    }
    if (istopx > clip.max_x + 1) istopx = clip.max_x + 1;
    if (istopx <= istartx) continue;
    ext.startx = istartx;
    ext.stopx = istopx;
    (this->*fn)(y, ext, m_extra, 0);
  }
}

/* MAME render_polygons: windows from last to first, Z buckets from near to far, front to back
 * with a fill buffer; 3D pixels then replace what `bitmap` had (copybitmap_trans). */
void Model2Video::rasterize()
{
  raster_state *raster = m_raster.get();
  const rectangle cliprect(0, WIDTH - 1, 0, HEIGHT - 1);
  if (m_render_done) return;
  m_render_done = true;
  m_render_empty = raster->poly_list_index == 0;
  if (m_render_empty) return;
  std::fill(m_destmap.begin(), m_destmap.end(), 0);
  std::fill(m_fillmap.begin(), m_fillmap.end(), 0);
  for (int window = raster->cur_window; window >= 0; window--)
    for (s32 z = raster->min_z; z <= raster->max_z; z++)
      for (polygon *poly = raster->poly_sorted_list[z]; poly != nullptr; poly = (polygon *)poly->next)
        if (poly->window == window)
        {
          model2_3d_project(poly);
          model2_3d_render(poly, cliprect);
        }
}

/* F9 snapshots: every field the next geo_parse() starts from, in one walk for both ways */
template <class Visit> static void state_fields(Model2Video::raster_state &r, Model2Video::geo_state &g, Visit &&visit)
{
  visit(r.viewport); visit(r.center); visit(r.center_sel); visit(r.reverse); visit(r.z_adjust);
  visit(r.polygon_z); visit(r.master_z_clip); visit(r.cur_command); visit(r.command_buffer);
  visit(r.command_index); visit(r.min_z); visit(r.max_z); visit(r.texture_ram); visit(r.log_ram);
  visit(r.cur_window); visit(r.clip_plane);
  visit(g.mode); visit(g.mesh_begin); visit(g.mesh_current); visit(g.mesh_texture_start);
  visit(g.mesh_texture_begin); visit(g.mesh_texture_next); visit(g.mesh_texture_end); visit(g.mesh_mode);
  visit(g.mesh_uv); visit(g.matrix); visit(g.focus); visit(g.light); visit(g.lod); visit(g.coef_table);
  visit(g.texture_parameters); visit(g.polygon_ram0); visit(g.polygon_ram1);
}

void Model2Video::save_state(std::vector<u8> &out) const
{
  out.clear();
  state_fields(*m_raster, *m_geo, [&](const auto &field) {
    static_assert(std::is_trivially_copyable_v<std::remove_cvref_t<decltype(field)>>);
    const u8 *p = reinterpret_cast<const u8 *>(&field);
    out.insert(out.end(), p, p + sizeof field);
  });
}

bool Model2Video::load_state(const std::vector<u8> &in)
{
  size_t need = 0;
  state_fields(*m_raster, *m_geo, [&](auto &field) { need += sizeof field; });
  if (in.size() != need) return false;
  size_t at = 0;
  state_fields(*m_raster, *m_geo, [&](auto &field) { memcpy(&field, in.data() + at, sizeof field); at += sizeof field; });
  return true;
}

void Model2Video::dump_polygons(FILE *f) const
{
  const raster_state *raster = m_raster.get();
  fprintf(f, "objects %zu, polygons %u\n", m_motion->objects(), raster->poly_list_index);
  m_motion->dump_objects(f);
  for (u32 i = 0; i < raster->poly_list_index; i++)
  {
    const polygon &p = raster->poly_list[i];
    fprintf(f, "p %u ob %u key %016llx win %u z %u th %04x %04x %04x %04x luma %u lod %d sun %d light %d at", i, p.object,
            (unsigned long long)p.key, p.window, p.z, p.texheader[0], p.texheader[1], p.texheader[2], p.texheader[3],
            p.luma, p.texlod, p.sunlit, p.light);
    for (int k = 0; k < std::min<int>(p.num_vertices, 8); k++)
    {
      const float ooz = 1.0f / (p.v[k].pz + std::numeric_limits<float>::min());
      fprintf(f, " %.1f,%.1f", float(m_crtc_xoffset + p.center[0]) + p.v[k].x * ooz,
              float((HEIGHT - p.center[1]) + m_crtc_yoffset) - p.v[k].y * ooz);
    }
    fprintf(f, " pz %.3f\n", p.v[0].pz);
  }
}

/* Same walk as rasterize(), same arithmetic as model2_3d_project() and model2_3d_render(),
 * without touching the list. Translucent untextured polygons draw nothing and are left out. */
/* the HUD's window, and around the polygons with m_hud_texture on each side of the middle
 * (the revolvers) the box whose polygons move: the shots' marks in the same window stay
 * where the guns hit. HDR LIGHTING and BLOOM: the scene's window, the one with most polygons
 * (the lock-on sights and the revolvers have their own) */
/* SCENE DRAWN: the window with the most faces of this list's objects. The scene's: its models'
 * faces, seen or not, are many times the HUD's and the sights' (the board's polygons, once those
 * out of sight are left out, can be fewer: the players' car before a wall, FILE 3) */
int Model2Video::faces_window() const
{
  u32 count[256] = {};
  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++) count[m_scene.instances[i].window] += m_scene_more[i].faces;
  return int(std::max_element(count, count + 256) - count);
}

/* SCENE DRAWN: picture_windows' HUD window and boxes from the objects' faces with m_hud_texture,
 * placed as the board's path does (those it draws: scene::face_placed), each one's box no further
 * than its window lets it through (a revolver coming in from outside the screen) */
void Model2Video::hud_from_faces(int &hud_window, float box[2][4]) const
{
  hud_window = -1;
  for (int s = 0; s < 2; s++) box[s][0] = box[s][1] = 1e9f, box[s][2] = box[s][3] = -1e9f;
  if (!(m_hud_shift > 0 && m_wide > 0)) return;
  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
  {
    const scene::Instance &in = m_scene.instances[i];
    const SceneMore &more = m_scene_more[i];
    if (!more.faces || in.window >= m_scene.windows.size() || (hud_window >= 0 && int(in.window) != hud_window)) continue;
    const scene::Window &w = m_scene.windows[in.window];
    const int16_t *c = w.center[in.center & 3];
    const float through[4] = {float(w.viewport[0] + m_crtc_xoffset), float((HEIGHT - w.viewport[3]) + m_crtc_yoffset),
                              float(w.viewport[2] + m_crtc_xoffset), float((HEIGHT - w.viewport[1]) + m_crtc_yoffset)};
    float m[12];
    for (int k = 0; k < 12; k++) m[k] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];
    for (u32 fi = 0; fi < more.faces; fi++)
    {
      const scene::GpuFace &face = m_gpu_faces[more.first_face + fi];
      float P[4][3];
      if (face.header[2] != m_hud_texture || !scene::face_placed(in, m, face, m_raster->master_z_clip, P)) continue;
      float b[4] = {1e9f, 1e9f, -1e9f, -1e9f};
      for (int j = 0; j < (face.attr & 1 ? 4 : 3); j++)
      {
        const float ooz = 1.0f / (P[j][2] + std::numeric_limits<float>::min());
        const float x = float(m_crtc_xoffset + c[0]) + P[j][0] * in.focus[0] * ooz, y = float((HEIGHT - c[1]) + m_crtc_yoffset) - P[j][1] * in.focus[1] * ooz;
        b[0] = std::min(b[0], x); b[1] = std::min(b[1], y); b[2] = std::max(b[2], x); b[3] = std::max(b[3], y);
      }
      b[0] = std::max(b[0], through[0]), b[1] = std::max(b[1], through[1]), b[2] = std::min(b[2], through[2]), b[3] = std::min(b[3], through[3]);
      if (b[2] < b[0] || b[3] < b[1]) continue;   /* (out of its window) */
      hud_window = in.window;
      float *to = box[b[0] + b[2] < float(WIDTH) ? 0 : 1];
      to[0] = std::min(to[0], b[0] - 16); to[1] = std::min(to[1], b[1] - 16);
      to[2] = std::max(to[2], b[2] + 16); to[3] = std::max(to[3], b[3] + 16);
    }
  }
}

void Model2Video::picture_windows(int &scene_window, int &hud_window, float box[2][4]) const
{
  const raster_state *raster = m_raster.get();
  if (m_scene_listed)   /* SCENE DRAWN: from the list's objects */
  {
    scene_window = faces_window();
    hud_from_faces(hud_window, box);
    return;
  }
  {
    u32 count[256] = {};
    for (u32 i = 0; i < raster->poly_list_index; i++) count[raster->poly_list[i].window]++;
    scene_window = int(std::max_element(count, count + 256) - count);
  }
  /* WORLD MAP drawn by the renderer: the sides' pieces have no polygons to count, and with little
   * of the game's own in sight (the players' car before a wall, FILE 3) the HUD's window had the
   * most: the scene's is the one the game sent its scenery in (add_world_side) */
  if (m_side_cam_list == m_extra_list && m_side_cam_window >= 0) scene_window = m_side_cam_window;
  hud_window = -1;
  for (int s = 0; s < 2; s++) box[s][0] = box[s][1] = 1e9f, box[s][2] = box[s][3] = -1e9f;   /* x0 y0 x1 y1, board pixels */
  if (m_hud_shift > 0 && m_wide > 0)
    for (u32 i = 0; i < raster->poly_list_index; i++)
    {
      const polygon &p = raster->poly_list[i];
      if (s32(p.texheader[2]) != m_hud_texture || (hud_window >= 0 && p.window != hud_window)) continue;
      hud_window = p.window;
      float b[4] = {1e9f, 1e9f, -1e9f, -1e9f};
      for (int k = 0; k < std::min<int>(p.num_vertices, 8); k++)
      {
        const float ooz = 1.0f / (p.v[k].pz + std::numeric_limits<float>::min());
        const float x = float(m_crtc_xoffset + p.center[0]) + p.v[k].x * ooz, y = float((HEIGHT - p.center[1]) + m_crtc_yoffset) - p.v[k].y * ooz;
        b[0] = std::min(b[0], x); b[1] = std::min(b[1], y); b[2] = std::max(b[2], x); b[3] = std::max(b[3], y);
      }
      float *to = box[b[0] + b[2] < float(WIDTH) ? 0 : 1];
      to[0] = std::min(to[0], b[0] - 16); to[1] = std::min(to[1], b[1] - 16);
      to[2] = std::max(to[2], b[2] + 16); to[3] = std::max(to[3], b[3] + 16);
    }
}

/* SCENE DRAWN: the object's faces for the GPU, made the first time a model is painted from these
 * two addresses (most are in the texture ROM: once and for all; with one in the rasterizer's
 * RAM, once for each set of words found there) */
void Model2Video::scene_faces_for(const scene::Instance &in, SceneMore &more)
{
  if (!in.in_rom()) return;
  const raster_state *raster = m_raster.get();
  const scene::Mesh &mesh = m_meshes.get(in.model & m_geo->polygon_rom_mask);
  scene::TextureWords words;
  words.rom = raster->texture_rom, words.rom_mask = raster->texture_rom_mask, words.ram = raster->texture_ram;
  const bool in_ram = ((in.texture_points | in.texture_headers) & 0x800000) != 0;
  const uint64_t hash = in_ram ? scene::texture_words_hash(mesh, in.links, in.texture_points, in.texture_headers, words) : 0;
  const auto found = m_gpu_looks.try_emplace(std::make_tuple(in.model, in.texture_points, in.texture_headers, hash));
  if (found.second)
  {
    const size_t first = m_gpu_faces.size();
    scene::gpu_faces(mesh, in.links, in.texture_points, in.texture_headers, words, m_gpu_faces);
    Look &look = found.first->second;
    look.first_face = u32(first), look.faces = u32(m_gpu_faces.size() - first);
    for (int k = 0; k < 3; k++) look.box[k] = 1e30f, look.box[3 + k] = -1e30f;
    for (size_t f = first; f < m_gpu_faces.size(); f++)
    {
      const scene::GpuFace &face = m_gpu_faces[f];
      if ((face.header[0] & 0xe000) == 0x6000) look.cutouts = true;   /* (as vk_renderer's draw_3d picks them: see-through, not checkered) */
      for (const float *c : face.corner)
        for (int k = 0; k < 3; k++) look.box[k] = std::min(look.box[k], c[k]), look.box[3 + k] = std::max(look.box[3 + k], c[k]);
    }
  }
  const Look &look = found.first->second;
  more.first_face = look.first_face, more.faces = look.faces, more.cutouts = look.cutouts;
  std::copy(look.box, look.box + 6, more.box);
}

void Model2Video::export_scene(ScenePicture &out, bool between) const
{
  using scene::GpuInstance;
  const raster_state *raster = m_raster.get();
  out.instances.clear(), out.faces = 0, out.left_out = 0, out.between = between, out.moving = 0, out.cutouts = 0;
  out.boxes.clear();
  std::vector<uint32_t> models;   /* (STACKED, below: each instance's model) */
  /* MOTION SMOOTH: how the camera and each object turned since the previous list (once a list: the
   * pictures between two lists are this one's objects again, another part of the way) */
  const FrameMotion::Turns turns = between ? m_motion->turns(raster->poly_list, raster->poly_list_index) : FrameMotion::Turns();
  int scene_window = 0, hud_window = -1;
  float box[2][4];
  picture_windows(scene_window, hud_window, box);
  const int wide = m_wide, across = WIDTH + 2 * wide;

  /* the picture's own numbers, then the light setups */
  out.frame.assign((ScenePicture::FRAME_HEAD + ScenePicture::SETUP * m_scene.setups.size()) * 4, 0.f);
  float *head = out.frame.data();
  head[0] = float(WIDTH) / float(across), head[1] = float(wide), head[2] = m_hud_shift > 0 && wide > 0 ? float(m_hud_shift) : 0.f;
  head[3] = float(raster->master_z_clip);
  head[4] = 0.f, head[5] = 1.f, head[6] = 0.f, head[7] = COCKPIT;   /* REAL DEPTH: the world's up as the camera sees it */
  if (m_workram)
  {
    const float a = float(m_pitch_kept) * (2.f * 3.14159265f / 65536.f);
    head[5] = std::cos(a), head[6] = std::sin(a);
  }
  std::copy(box[0], box[0] + 4, head + 8), std::copy(box[1], box[1] + 4, head + 12);
  head[17] = float(m_crtc_xoffset), head[18] = float(HEIGHT + m_crtc_yoffset);
  /* SUN (geo_object_data, sun_fade): the light the world's was replaced by for this list, what
   * it does to a texture's ambient, how much of the light is the sun's (SUN indoors) and the
   * world's up for the lamps' floors; [31]: the game's own dotted shadows left out (shown()) */
  if (m_scene_sun.ready)
  {
    std::copy(m_scene_sun.light, m_scene_sun.light + 3, head + 20), head[23] = 1.f;
    head[24] = m_scene_sun.share, head[25] = m_sun.ambient, head[26] = m_sun.fill, head[27] = m_test_unlit_shade ? 0.45f : 1.f;   /* (TEMP issue 93 F8 test) */
    std::copy(m_scene_sun.up, m_scene_sun.up + 3, head + 28);
    head[31] = m_sun_shadows && m_sun_share >= LAMPS_BELOW ? 1.f : 0.f;
  }
  for (size_t i = 0; i < m_scene.setups.size(); i++)
  {
    const scene::Setup &setup = m_scene.setups[i];
    float *to = out.frame.data() + (ScenePicture::FRAME_HEAD + ScenePicture::SETUP * i) * 4;
    for (int k = 0; k < 32; k++, to += 4)
      to[0] = setup.shade[k].diffuse, to[1] = setup.shade[k].ambient, to[2] = setup.shade[k].specular_scale, to[3] = float(setup.shade[k].specular_control);
    std::copy(setup.lod, setup.lod + 32, to);
  }

  out.tables.assign(ScenePicture::COLORS + ScenePicture::DETAIL, 0u);
  for (size_t i = 0; i < ScenePicture::COLORS; i++) out.tables[i] = m_palram[0x1000 + i];
  std::memcpy(out.tables.data() + ScenePicture::COLORS, raster->log_ram, sizeof raster->log_ram);
  const size_t hud_at = out.tables.size();
  u32 in_window = 0;
  int32_t last_group = 0;
  out.most_in_window = 0;
  const bool lamps = m_sun_shadows && m_sun_share < LAMPS_BELOW && m_cam.ok;   /* SUN indoors: the ceiling's lamps (fade_objects) */

  for (size_t i = 0; i < m_scene.instances.size() && i < m_scene_more.size(); i++)
  {
    const scene::Instance &in = m_scene.instances[i];
    const SceneMore &more = m_scene_more[i];
    if (!in.in_rom()) { out.left_out++; continue; }
    if (!more.faces || in.window >= m_scene.windows.size()) continue;
    /* SUN shadows: one taken out of the picture once the list was whole (judge_aside) goes on
     * casting, as its polygons stay in m_casters: only its shadow */
    const bool shadow_only = more.aside == SceneMore::LEFT_OUT;
    if (shadow_only && !(m_sun_shadows && more.casts && int(in.window) == m_sun_window)) continue;
    const scene::Window &w = m_scene.windows[in.window];
    GpuInstance &g = out.instances.emplace_back();
    float lod = in.lod, normal_scale = 1.f;
    for (int k = 0; k < 12; k++) g.matrix[k / 3][k % 3] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];
    if (in.scale != 1.f) lod /= in.scale, normal_scale = 1.f / in.scale;
    g.matrix[0][3] = in.focus[0], g.matrix[1][3] = in.focus[1], g.matrix[2][3] = lod, g.matrix[3][3] = normal_scale;
    g.light[0] = in.light[0], g.light[1] = in.light[1], g.light[2] = in.light[2], g.light[3] = in.depth_before;
    std::copy(more.flash, more.flash + 4, g.flash);
    g.first_face = int32_t(more.first_face), g.faces = int32_t(more.faces), g.setup = int32_t(in.setup), g.mode = in.mode;
    g.window = in.window;
    if (out.instances.size() > 1 && out.instances[out.instances.size() - 2].window != g.window) in_window = 0;
    g.faces_before = int32_t(in_window);
    if (!shadow_only) in_window += more.faces;
    out.most_in_window = std::max(out.most_in_window, in_window);
    g.flags = (int(in.window) == scene_window ? GpuInstance::SCENE_WINDOW : 0) | (int(in.window) == hud_window ? GpuInstance::HUD_WINDOW : 0) |
              (m_sun.on && int(in.window) == m_sun_window ? GpuInstance::SUN_WINDOW : 0) |
              (more.cutouts && int(in.window) == scene_window && !shadow_only ? GpuInstance::CUTOUTS : 0) |
              (shadow_only ? GpuInstance::GONE : 0);
    out.cutouts += (g.flags & GpuInstance::CUTOUTS) != 0;
    g.depth_adjust = in.depth_adjust;
    /* its window on the picture: the pixels whose centres the board's clipping keeps */
    g.viewport[0] = std::max(w.viewport[0] + m_xoffs + wide, 0), g.viewport[1] = std::min(w.viewport[2] + m_xoffs + wide - 1, across - 1);
    g.viewport[2] = std::max((HEIGHT - w.viewport[3]) + m_yoffs, 0), g.viewport[3] = std::min((HEIGHT - w.viewport[1]) + m_yoffs - 1, HEIGHT - 1);
    g.centre[0] = float(wide + m_crtc_xoffset + w.center[in.center & 3][0]), g.centre[1] = float((HEIGHT - w.center[in.center & 3][1]) + m_crtc_yoffset);
    const float *vf = sun_focus(in.window);
    g.view_focus[0] = vf[0], g.view_focus[1] = vf[1];
    g.band[0] = 0, g.band[1] = -1;
    if (more.aside == SceneMore::ITS_SIDES) g.band[0] = w.viewport[0] + m_xoffs + 2 * wide, g.band[1] = w.viewport[2] + m_xoffs;
    g.face_cast = 0;
    /* REAL DEPTH between pieces: the group its first faces are in if they have the depth of the
     * polygon before; then the group of its own last face, for the next object */
    g.group_before = last_group;
    if (!shadow_only)
      if (const int32_t from = m_gpu_faces[more.first_face + more.faces - 1].depth_from; from >= 0)
        last_group = int32_t(out.instances.size()) * GpuInstance::GROUPS + std::min(from + 1, GpuInstance::GROUPS - 1);
    bool shadow_was_own = false;
    {   /* its motion since the previous list (FrameMotion::between) */
      const FrameMotion::Between m = m_motion->between(more.object, turns);
      const bool moves = m.kind == FrameMotion::Between::STEADY || (between && m.kind == FrameMotion::Between::BETWEEN);
      g.motion = float(!moves ? GpuInstance::NOW : m.kind == FrameMotion::Between::STEADY ? GpuInstance::STEADY : GpuInstance::BETWEEN);
      std::memcpy(g.was, m.was, sizeof g.was), std::memcpy(g.to, m.to, sizeof g.to);
      const float *was_focus = m_sun_focus_was[in.window & 0xff];
      g.view_focus_was[0] = was_focus[0], g.view_focus_was[1] = was_focus[1];
      out.moving += moves;
      shadow_was_own = m.was_own;
    }
    /* SUN shadows: how much of one it casts (fade_objects) */
    g.cast = 0.f;
    if (m_sun_shadows && more.casts && int(in.window) == m_sun_window)
    {
      const auto cast = m_object_cast.find(m_motion->object_key(more.object));
      g.cast = cast == m_object_cast.end() ? 1.f : cast->second.in;
      /* between two lists its shadow comes from between where it was and where it is, as the
       * faces it falls on are placed (export_casters): also that of one the picture leaves where
       * it is, out of sight or passing near; but one that jumped (more than a quarter of its
       * distance and 4 units: another object took its key), whose shadow would lie in between */
      if (between && !m_cam_cut && int(g.motion) == GpuInstance::NOW && shadow_was_own && g.view_focus_was[0] != 0.f && g.view_focus_was[1] != 0.f)
      {
        bool jumped = false;
        for (int c = 0; c < 8 && !jumped; c++)
        {
          const float p[3] = {more.box[c & 1 ? 3 : 0], more.box[c & 2 ? 4 : 1], more.box[c & 4 ? 5 : 2]};
          float a[3], b[3];
          for (int k = 0; k < 3; k++)
          {
            a[k] = p[0] * g.matrix[0][k] + p[1] * g.matrix[1][k] + p[2] * g.matrix[2][k] + g.matrix[3][k];
            b[k] = (p[0] * g.was[k][0] + p[1] * g.was[k][1] + p[2] * g.was[k][2] + g.was[k][3]) / (k < 2 ? g.view_focus_was[k] : 1.f);
          }
          const float moved = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
          const float far = std::max(std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
          jumped = moved > 0.25f * far + 4.f;
        }
        if (!jumped) g.motion = float(GpuInstance::SHADOW_BETWEEN);
      }
      /* SUN indoors: each face's share of it under the lamps, after the frame's other numbers */
      if (lamps && cast != m_object_cast.end() && cast->second.lamp.size() == more.faces && cast->second.first_face == more.first_face)
      {
        g.face_cast = int32_t(out.frame.size()) + 1;
        out.frame.insert(out.frame.end(), cast->second.lamp.begin(), cast->second.lamp.end());
      }
    }
    out.boxes.emplace_back();
    std::copy(more.box, more.box + 6, out.boxes.back().begin());
    models.push_back(in.model);
    {   /* the planes its polygons are cut by, as the rasterizer makes them from its window (model2_3d_push) */
      const int16_t *c = w.center[in.center & 3];
      const float left = float(c[0] - w.viewport[0]), right = float(w.viewport[2] - c[0]);
      const float top = float(w.viewport[3] - c[1]), bottom = float(c[1] - w.viewport[1]);
      g.side[0] = 1.0f / std::hypot(1.0f, left), g.side_z[0] = left / std::hypot(1.0f, left);
      g.side[1] = -1.0f / std::hypot(-1.0f, right), g.side_z[1] = right / std::hypot(-1.0f, right);
      g.side[2] = -1.0f / std::hypot(-1.0f, top), g.side_z[2] = top / std::hypot(-1.0f, top);
      g.side[3] = 1.0f / std::hypot(1.0f, bottom), g.side_z[3] = bottom / std::hypot(1.0f, bottom);
    }
    if (shadow_only) continue;
    out.faces += more.faces;
    /* HD HUD: the textures of its faces the pack replaces */
    if (m_hud_pack)
      for (u32 f = more.first_face; f < more.first_face + more.faces; f++)
      {
        const scene::GpuFace &face = m_gpu_faces[f];
        if (!(face.header[0] & 0x4000)) continue;
        const u32 entry = m_hud_pack->texture(u16(face.header[0]), u16(face.header[2]));
        if (!entry) continue;
        const u32 key = u32(face.header[0]) | u32(face.header[2]) << 16;
        bool known = false;
        for (size_t k = hud_at; k < out.tables.size() && !known; k += 2) known = out.tables[k] == key;
        if (!known) out.tables.push_back(key), out.tables.push_back(entry);
      }
  }
  /* STACKED: copies of one model that meet, one on the other (a fire escape's flights, FILE 1):
   * where one's faces touch the other's they are a hair apart, and the board's 16 bits of sort
   * depth put them in one depth in some frames and not in others (scene.vert gives them more).
   * One above the other: not those one after another along the ground (FILE 3's train cars, whose
   * ceilings' order the 16 bits hold better) */
  if (m_workram)
  {
    const float pitch = float(m_pitch_kept) * (2.f * 3.14159265f / 65536.f);
    const float up[3] = {0.f, std::cos(pitch), std::sin(pitch)};   /* (export_polygons') */
    const size_t n = std::min(out.instances.size(), models.size());
    std::vector<std::array<float, 6>> seen(n);
    for (size_t i = 0; i < n; i++)
    {
      const GpuInstance &g = out.instances[i];
      const std::array<float, 6> &b = out.boxes[i];
      std::array<float, 6> &c = seen[i];
      c = {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
      for (int k = 0; k < 8; k++)
      {
        const float x = b[(k & 1) ? 3 : 0], y = b[(k & 2) ? 4 : 1], z = b[(k & 4) ? 5 : 2];
        for (int r = 0; r < 3; r++)
        {
          const float v = x * g.matrix[0][r] + y * g.matrix[1][r] + z * g.matrix[2][r] + g.matrix[3][r];
          c[r] = std::min(c[r], v), c[3 + r] = std::max(c[3 + r], v);
        }
      }
    }
    for (size_t i = n; i-- > 0;)   /* (from the last: a copy's place in its stack counts the copies after it) */
    {
      GpuInstance &a = out.instances[i];
      if (!(a.flags & GpuInstance::SCENE_WINDOW)) continue;
      for (size_t j = i + 1; j < n; j++)
      {
        GpuInstance &b = out.instances[j];
        if (models[j] != models[i] || b.window != a.window) continue;
        float d[3], along = 0.f, all = 0.f;
        for (int r = 0; r < 3; r++) d[r] = b.matrix[3][r] - a.matrix[3][r], along += d[r] * up[r], all += d[r] * d[r];
        if (along * along < 0.64f * all) continue;
        float tall = 0.f;   /* (one on top of the other: not two in nearly one place, FILE 2's vases) */
        for (int r = 0; r < 3; r++) tall += std::fabs(up[r]) * std::min(seen[i][3 + r] - seen[i][r], seen[j][3 + r] - seen[j][r]);
        if (std::fabs(along) < 0.4f * tall || all <= 0.f) continue;
        bool meet = true;
        for (int r = 0; r < 3 && meet; r++)
        {
          const float hair = 0.01f * std::max(seen[i][3 + r] - seen[i][r], seen[j][3 + r] - seen[j][r]);
          meet = seen[i][r] <= seen[j][3 + r] + hair && seen[j][r] <= seen[i][3 + r] + hair;
        }
        if (!meet) continue;
        a.flags |= GpuInstance::STACKED, b.flags |= GpuInstance::STACKED;
        const int32_t after = std::min((b.flags >> GpuInstance::STACK_SHIFT & 15) + 1, 15);
        if ((a.flags >> GpuInstance::STACK_SHIFT & 15) < after)
          a.flags = (a.flags & ~(15 << GpuInstance::STACK_SHIFT)) | after << GpuInstance::STACK_SHIFT;
      }
    }
  }
  /* SUN shadows: the objects gone from the list, each where it was in the world as this list's
   * camera sees it (between two lists: from where the previous one's saw it) */
  out.gone_from = out.instances.size();
  if (m_sun_shadows && m_cam.ok)
    for (const GoneObject &gone : m_objects_gone)
    {
      if (int(gone.window) != m_sun_window) continue;
      GpuInstance g{};
      const auto seen_by = [&](const Camera &cam, float m[12]) {
        for (int a = 0; a < 4; a++)
        {
          float w[3] = {gone.world[3 * a], gone.world[3 * a + 1], gone.world[3 * a + 2]};
          if (a < 3) for (int k = 0; k < 3; k++) w[k] += cam.eye[k];   /* an axis: turned, not moved */
          to_camera(cam, w, m + 3 * a);
        }
      };
      float now[12];
      seen_by(m_cam, now);
      for (int k = 0; k < 12; k++) g.matrix[k / 3][k % 3] = now[k];
      g.matrix[0][3] = g.matrix[1][3] = 1.f, g.matrix[2][3] = 0.f, g.matrix[3][3] = 1.f;
      g.light[0] = 0.5774f, g.light[1] = -0.5774f, g.light[2] = 0.5774f;
      g.first_face = int32_t(gone.first_face), g.faces = int32_t(gone.faces);
      g.window = m_sun_window;
      g.flags = GpuInstance::SUN_WINDOW | GpuInstance::GONE;
      g.view_focus[0] = g.view_focus[1] = 1.f;
      g.band[1] = -1;
      g.cast = gone.in;
      if (lamps && gone.lamp.size() == gone.faces)
      {
        g.face_cast = int32_t(out.frame.size()) + 1;
        out.frame.insert(out.frame.end(), gone.lamp.begin(), gone.lamp.end());
      }
      if (between && m_cam_was.ok && !m_cam_cut)
      {
        float was[12];
        seen_by(m_cam_was, was);
        for (int k = 0; k < 3; k++)
          for (int j = 0; j < 4; j++) g.was[k][j] = was[3 * j + k];
        g.view_focus_was[0] = g.view_focus_was[1] = 1.f;
        g.motion = float(GpuInstance::BETWEEN);
      }
      out.instances.push_back(g);
      out.boxes.emplace_back();
      std::copy(gone.box, gone.box + 6, out.boxes.back().begin());
    }
  out.frame[16] = float((out.tables.size() - hud_at) / 2);
  /* the board's order as one number a face, depth first (65536 of them), then the later face
   * first: as many faces a depth as fit under ORDER_KEYS (more in a window: the last ones share) */
  out.frame[19] = float(std::clamp<u32>(out.most_in_window, 1, ScenePicture::ORDER_KEYS / 65536));
}

void Model2Video::export_polygons(std::vector<GpuVertex> &out, float t) const
{
  out.clear();
  const_cast<Model2Video *>(this)->interpolated = 0;
  const raster_state *raster = m_raster.get();
  if (raster->poly_list_index == 0) return;
  /* the scene's window and the HUD's, with the boxes whose polygons move (picture_windows) */
  int scene_window = 0, hud_window = -1;
  float box[2][4];
  picture_windows(scene_window, hud_window, box);
  /* MOTION SMOOTH: the camera's turn since the previous list, and the objects that turned on their own */
  const FrameMotion::Turns turns = t < 1.f ? m_motion->turns(raster->poly_list, raster->poly_list_index) : FrameMotion::Turns();
  /* REAL DEPTH: the world's up as the camera sees it (its pitch in the RAM) */
  float up[3] = {0.f, 1.f, 0.f};
  if (m_workram)
  {
    const float a = float(m_pitch_kept) * (2.f * 3.14159265f / 65536.f);
    up[1] = std::cos(a), up[2] = std::sin(a);
  }
  int32_t n = 0;
  bool between_lists = false;   /* the polygon drawn next is placed between two lists */
  /* one polygon drawn, its corners at src */
  const auto draw = [&](const polygon *poly, const poly_vertex *src, int count) {
    const u8 renderer = (poly->texheader[0] >> 13) & 3;
    GpuVertex v[8];
    const float order = (float(n++) + 0.5f) / float(MAX_POLYGONS);
    const int wide = m_wide, across = WIDTH + 2 * wide;      /* the picture with its sides */
    const float fit = float(WIDTH) / float(across);
    const int16_t vp[4] = {int16_t(std::max(poly->viewport[0] + m_xoffs + wide, 0)), int16_t(std::min(poly->viewport[2] + m_xoffs + wide, across - 1)),
                           int16_t(std::max((HEIGHT - poly->viewport[3]) + m_yoffs, 0)), int16_t(std::min((HEIGHT - poly->viewport[1]) + m_yoffs, HEIGHT - 1))};
    const int32_t hud = m_hud_pack && (renderer & 2) ? int32_t(m_hud_pack->texture(poly->texheader[0], poly->texheader[2])) : 0;
    /* SUN shadows: the corners back in the camera's space, without the focus. One placed between
     * two lists was blended from corners each scaled by its own list's focus: while the camera
     * zooms (the focus grows from one list to the next) the focus of that moment, else it lands
     * off its own face, which then shades itself (the side of a building gone dark) */
    const float *f_now = sun_focus(poly->window);
    float focus[2] = {f_now[0], f_now[1]};
    if (between_lists)
    {
      const float *f_was = m_sun_focus_was[poly->window & 0xff];
      if (f_was[0] != 0.f && f_was[1] != 0.f)
        for (int k = 0; k < 2; k++) focus[k] = f_was[k] + (f_now[k] - f_was[k]) * t;
    }
    for (int i = 0; i < count; i++)
    {
      const poly_vertex &s = src[i];
      GpuVertex &d = v[i];
      d.x = (wide + m_crtc_xoffset + poly->center[0] + (s.x / (s.pz + std::numeric_limits<float>::min()))) * fit;
      d.y = ((HEIGHT - poly->center[1]) + m_crtc_yoffset) - (s.y / (s.pz + std::numeric_limits<float>::min()));
      d.ooz = 1.0f / (s.pz + std::numeric_limits<float>::min());
      d.uoz = s.pu * d.ooz * (1.0f / 8.0f);
      d.voz = s.pv * d.ooz * (1.0f / 8.0f);
      d.order = order;
      d.header = poly->texheader[0] | (s32(poly->luma) << 16);
      d.texture = poly->texheader[2] | (s32(poly->texheader[1] & 0xff) << 16);
      d.color = m_palram[((poly->texheader[3] >> 6) & 0x3ff) + 0x1000];
      d.texlod = poly->texlod;
      for (int k = 0; k < 4; k++) d.viewport[k] = vp[k];
      d.hud = hud;
      d.view[0] = s.x / focus[0], d.view[1] = s.y / focus[1], d.view[2] = s.pz;
      d.sun = poly->sunlit && poly->window == m_sun_window ? int32_t(poly->shade) | 0x100 : 0;   /* (the casters: export_casters) */
    }
    /* REAL DEPTH: the scene's polygons but its sprites (textured with see-through texels, all
     * their corners at one depth), its checkered ones (the game's dotted shadows on the ground
     * under cars and people, its dotted smoke) and what lies flat (within 25 degrees: the
     * ground, the pavements, the roads' pieces that overlap where one street meets the next,
     * which the game lays over each other by the board's order) */
    if (poly->window == scene_window && !((poly->texheader[0] >> 15) & 1))
    {
      bool sprite = (renderer & 3) == 3;
      for (int i = 1; sprite && i < count; i++) sprite = std::fabs(src[i].pz - src[0].pz) <= src[0].pz * 1e-4f;
      float normal[3] = {0.f, 0.f, 0.f};          /* the corners' fan, in the camera's space */
      for (int i = 2; i < count; i++)
      {
        const float a[3] = {v[i - 1].view[0] - v[0].view[0], v[i - 1].view[1] - v[0].view[1], v[i - 1].view[2] - v[0].view[2]};
        const float b[3] = {v[i].view[0] - v[0].view[0], v[i].view[1] - v[0].view[1], v[i].view[2] - v[0].view[2]};
        normal[0] += a[1] * b[2] - a[2] * b[1], normal[1] += a[2] * b[0] - a[0] * b[2], normal[2] += a[0] * b[1] - a[1] * b[0];
      }
      const float along = normal[0] * up[0] + normal[1] * up[1] + normal[2] * up[2];
      const float size2 = normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2];
      const bool flat = size2 > 0.f && along * along > 0.82f * size2;   /* cos 25 degrees, squared */
      if (!sprite && !flat)
        for (int i = 0; i < count; i++) v[i].sun |= GpuVertex::REAL;
    }
    /* EVEN TEXTURE (GpuVertex::U_EVEN, V_EVEN) */
    if ((poly->texheader[0] >> 14) & 1)
    {
      bool even_u = true, even_v = true;
      for (int i = 1; i < count; i++) even_u = even_u && src[i].pu == src[0].pu, even_v = even_v && src[i].pv == src[0].pv;
      if (even_u || even_v)
        for (int i = 0; i < count; i++) v[i].sun |= (even_u ? GpuVertex::U_EVEN : 0) | (even_v ? GpuVertex::V_EVEN : 0);
    }
    /* HDR LIGHTING, BLOOM (GpuVertex::sun): the scene's, but not what rides with the camera right
     * in front of it (the dashboard of the car the players ride in, with the HUD's panels on it) */
    float farthest = 0.f;
    for (int i = 0; i < count; i++) farthest = std::max(farthest, src[i].pz);
    if (poly->window == scene_window && farthest > COCKPIT)
      for (int i = 0; i < count; i++)
        v[i].sun |= GpuVertex::SCENE | (poly->light == LIGHT_UNLIT ? GpuVertex::UNLIT : 0) | (poly->light > 255 ? int32_t(poly->light) << 12 : 0) |
                    (m_motion->world(poly->object) ? GpuVertex::WORLD : 0);
    if (wide > 0)
    {
      /* a flat piece that goes exactly from one side of the board's screen to the other is a
       * band or a shade laid over the scene (the bars of the demonstration, the dimming
       * behind a message): it goes on to the sides of the wide picture */
      float x0 = v[0].x, x1 = v[0].x;
      bool flat = true;
      for (int i = 1; i < count; i++) { x0 = std::min(x0, v[i].x); x1 = std::max(x1, v[i].x); flat = flat && v[i].ooz == v[0].ooz; }
      const float left = float(wide) * fit, right = float(wide + WIDTH) * fit;
      if (flat && std::fabs(x0 - left) < 0.5f && std::fabs(x1 - right) < 0.5f)
        for (int i = 0; i < count; i++)
        {
          if (std::fabs(v[i].x - left) < 0.5f) v[i].x = 0.f;
          else if (std::fabs(v[i].x - right) < 0.5f) v[i].x = float(WIDTH);
        }
    }
    if (poly->window == hud_window)
    {
      float x0 = v[0].x / fit - float(wide), x1 = x0, y0 = v[0].y, y1 = y0;
      for (int i = 1; i < count; i++)
      {
        const float x = v[i].x / fit - float(wide);
        x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, v[i].y); y1 = std::max(y1, v[i].y);
      }
      for (int s = 0; s < 2; s++)
        if (x0 >= box[s][0] && y0 >= box[s][1] && x1 <= box[s][2] && y1 <= box[s][3])
        {
          for (int i = 0; i < count; i++) v[i].x += float(s ? m_hud_shift : -m_hud_shift) * fit;
          break;
        }
    }
    for (int i = 2; i < count; i++) { out.push_back(v[0]); out.push_back(v[i - 1]); out.push_back(v[i]); }
  };
  /* a picture laid over the whole board's screen (the red of a hit: corners on the 4:3 screen's
   * corners, all at one depth) stays where it is between two lists: MOTION SMOOTH moved it with
   * the camera's turn, a fraction of a pixel off the edges, and then the rule in draw() that
   * takes it to the wide picture's sides no longer saw it, so it showed 4:3 */
  const auto covers_screen = [&](const polygon *poly) {
    if (m_wide <= 0 || poly->num_vertices < 3) return false;
    const float left = float(poly->viewport[0] + m_wide), right = float(poly->viewport[2] - m_wide);
    const float bottom = float(poly->viewport[1]), top = float(poly->viewport[3]);
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < std::min<int>(poly->num_vertices, 8); i++)
    {
      const poly_vertex &c = poly->v[i];
      if (!(c.pz > 0.f) || c.pz != poly->v[0].pz) return false;
      const float x = float(poly->center[0]) + c.x / c.pz, y = float(poly->center[1]) + c.y / c.pz;
      x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    return std::fabs(x0 - left) < 0.5f && std::fabs(x1 - right) < 0.5f && std::fabs(y0 - bottom) < 0.5f && std::fabs(y1 - top) < 0.5f;
  };
  const auto shown = [&](const polygon *poly) {
    /* SUN shadows: the game's own shadows under the cars and the people (dots, 0xc000) left out
     * where the sun casts them; only the scene's: the red over the whole screen when the player
     * is hit is dotted 0xc000 too, in a window of its own */
    return ((poly->texheader[0] >> 13) & 3) != 1 &&
           !(m_sun_shadows && m_sun_share >= LAMPS_BELOW && poly->sunlit && poly->texheader[0] == 0xc000 && int(poly->window) == scene_window);
  };
  /* MOTION SMOOTH: the polygons outside the window in this list that are still in it part of
   * the way from the previous one (leaving it), by window and depth, drawn among the others */
  struct Leaving { const polygon *poly; int count; poly_vertex v[8]; };
  std::vector<Leaving> leaving;
  if (t < 1.f)
    for (const polygon &p : m_motion->outside())
    {
      if (!shown(&p)) continue;
      Leaving l;
      l.poly = &p;
      l.count = m_motion->place(p, t, turns, l.v);
      if (l.count > 0) leaving.push_back(l);
    }
  std::stable_sort(leaving.begin(), leaving.end(), [](const Leaving &a, const Leaving &b) { return a.poly->window != b.poly->window ? a.poly->window > b.poly->window : a.poly->z < b.poly->z; });
  size_t next = 0;
  const auto draw_leaving = [&](int window, s32 upto) {
    for (; next < leaving.size() && leaving[next].poly->window >= window && (leaving[next].poly->window > window || s32(leaving[next].poly->z) <= upto); next++)
    {
      between_lists = true;
      draw(leaving[next].poly, leaving[next].v, leaving[next].count);
      const_cast<Model2Video *>(this)->interpolated++;
    }
  };
  for (int window = raster->cur_window; window >= 0; window--)
  {
    for (s32 z = raster->min_z; z <= raster->max_z; z++)
    {
      draw_leaving(window, z);
      for (const polygon *poly = raster->poly_sorted_list[z]; poly != nullptr; poly = (const polygon *)poly->next)
      {
        if (poly->window != window || !shown(poly)) continue;
        int count = std::min<int>(poly->num_vertices, 8);
        const poly_vertex *src = poly->v;
        poly_vertex between[8];
        between_lists = false;
        /* STEADY COCKPIT (frame_motion.h): the car the players ride in, at the average of its last two places */
        const int steady = m_steady_cockpit ? m_motion->place_steady(*poly, t, between) : -1;
        if (steady == 0) continue;
        if (steady > 0) { src = between; count = steady; }
        else if (t < 1.f && !covers_screen(poly))
        {
          const int placed = m_motion->place(*poly, t, turns, between);
          if (placed == 0) continue;                    /* out of the window at this moment */
          if (placed > 0) { src = between; count = placed; between_lists = true; const_cast<Model2Video *>(this)->interpolated++; }
        }
        draw(poly, src, count);
      }
    }
    draw_leaving(window, 0x7fffffff);
  }
  draw_leaving(-1, 0x7fffffff);
  close_cracks(out);
}

/* SEAMS: the game's scenery is made of pieces placed one by one, and where two meet (a wall's
 * corner and the next wall's) their corners are not always the same point: a few millimetres
 * apart, a fifth of a board pixel on the screen (snap_7595, FILE 2's right-hand route: the
 * corner of the corridor, two walls whose edges stand at x 164.4 and 164.6; the board's own
 * picture has it too). On the board's 496 pixels such a crack shows only where a pixel's centre
 * falls into it; on a bigger picture it is a line of what is behind, from top to bottom.
 * Corners of the scene's polygons nearer to each other than SEAM_GAP in the camera's space (the
 * world's units) are one point: they meet at their middle, and their triangles' 1/z, u/z and v/z
 * follow, so that the texture stays where it was. Corners at the very same place (the triangles
 * of one polygon, pieces already joined) are left as they are; one made where the window's edge
 * cut the polygon keeps to that edge */
void Model2Video::close_cracks(std::vector<GpuVertex> &out) const
{
  if (!m_close_cracks) return;
  /* the corners in cells of SEAM_GAP (the camera's space), and the groups of corners nearer than
   * that to each other (a union: each corner's root, the first of its group). Done for every
   * picture MOTION SMOOTH shows, so the cells are a flat table and each pair of cells that touch
   * is looked at once: a cell with itself and with the 13 after it of the 26 around it */
  const auto at = [](float c) { return int(std::floor(c / SEAM_GAP)); };
  const auto counts = [](const GpuVertex &v) { return (v.sun & GpuVertex::SCENE) && v.view[2] > SEAM_NEAREST; };
  Seams &s = m_seams;
  const uint32_t none = 0xffffffffu;
  s.corner.clear();
  for (uint32_t i = 0; i < out.size(); i++)
    if (counts(out[i])) s.corner.push_back({{at(out[i].view[0]), at(out[i].view[1]), at(out[i].view[2])}, i, none});
  if (s.corner.size() < 2) return;
  uint32_t bits = 4;
  while ((size_t(1) << bits) < s.corner.size() * 2) bits++;
  const uint32_t mask = (uint32_t(1) << bits) - 1;
  s.slot.assign(size_t(1) << bits, none);
  s.cell.clear();
  const auto slot_of = [&](const int32_t *c) {   /* the cell's place in the table, or the empty one it would take */
    uint32_t h = uint32_t((uint64_t(uint32_t(c[0])) * 0x9e3779b97f4a7c15ull ^ uint64_t(uint32_t(c[1])) * 0xc2b2ae3d27d4eb4full ^ uint64_t(uint32_t(c[2])) * 0x165667b19e3779f9ull) >> 40) & mask;
    for (;; h = (h + 1) & mask)
    {
      const uint32_t k = s.slot[h];
      if (k == none) return h;
      const Seams::Corner &first = s.corner[s.cell[k]];
      if (first.c[0] == c[0] && first.c[1] == c[1] && first.c[2] == c[2]) return h;
    }
  };
  for (uint32_t k = uint32_t(s.corner.size()); k-- > 0;)   /* (from the last: each cell's corners in their order) */
  {
    const uint32_t h = slot_of(s.corner[k].c);
    if (s.slot[h] == none) s.slot[h] = uint32_t(s.cell.size()), s.cell.push_back(k);
    else s.corner[k].next = s.cell[s.slot[h]], s.cell[s.slot[h]] = k;
  }
  s.root.resize(out.size());
  for (uint32_t i = 0; i < s.root.size(); i++) s.root[i] = i;
  std::vector<uint32_t> &root = s.root;
  const auto find = [&](uint32_t i) { while (root[i] != i) i = root[i] = root[root[i]]; return i; };
  uint32_t joined = 0;
  const auto join = [&](uint32_t i, uint32_t j) {
    const GpuVertex &a = out[i], &b = out[j];
    const float d[3] = {a.view[0] - b.view[0], a.view[1] - b.view[1], a.view[2] - b.view[2]};
    const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (dd >= SEAM_GAP * SEAM_GAP || (a.x == b.x && a.y == b.y)) return;   /* (the same place: joined already) */
    if (std::memcmp(a.viewport, b.viewport, sizeof a.viewport)) return;
    const uint32_t ra = find(i), rb = find(j);
    if (ra != rb) root[std::max(ra, rb)] = std::min(ra, rb), joined++;
  };
  for (const uint32_t head : s.cell)
  {
    for (uint32_t a = head; a != none; a = s.corner[a].next)
      for (uint32_t b = s.corner[a].next; b != none; b = s.corner[b].next) join(s.corner[a].i, s.corner[b].i);
    const int32_t *c = s.corner[head].c;
    for (int n = 14; n < 27; n++)
    {
      const int32_t beside[3] = {c[0] + n % 3 - 1, c[1] + n / 3 % 3 - 1, c[2] + n / 9 - 1};
      const uint32_t k = s.slot[slot_of(beside)];
      if (k == none) continue;
      for (uint32_t a = head; a != none; a = s.corner[a].next)
        for (uint32_t b = s.cell[k]; b != none; b = s.corner[b].next) join(s.corner[a].i, s.corner[b].i);
    }
  }
  if (!joined) return;
  /* each group at its corners' middle on the screen (so near, the middle in space lands there),
   * when they are all that near each other (not a chain of them along a thin thing) */
  s.group_of.assign(out.size(), none);
  s.group.clear();
  for (const Seams::Corner &corner : s.corner)
  {
    const uint32_t i = corner.i, r = find(i);
    if (s.group_of[r] == none) s.group_of[r] = uint32_t(s.group.size()), s.group.emplace_back();
    Seams::Group &g = s.group[s.group_of[r]];
    g.x += out[i].x, g.y += out[i].y, g.n += 1.f;
    for (int k = 0; k < 3; k++) g.lo[k] = std::min(g.lo[k], out[i].view[k]), g.hi[k] = std::max(g.hi[k], out[i].view[k]);
  }
  std::vector<std::array<float, 2>> &to = s.to;   /* each corner's move on the screen */
  to.assign(out.size(), std::array<float, 2>{0.f, 0.f});
  const float fit = float(WIDTH) / float(WIDTH + 2 * m_wide);   /* (GpuVertex::x of the viewport's pixels) */
  const auto on_edge_x = [&](const GpuVertex &v) { return v.x <= (v.viewport[0] + 1.5f) * fit || v.x >= (v.viewport[1] - 0.5f) * fit; };
  const auto on_edge_y = [&](const GpuVertex &v) { return v.y <= v.viewport[2] + 1.5f || v.y >= v.viewport[3] - 0.5f; };
  for (const Seams::Corner &corner : s.corner)
  {
    const uint32_t i = corner.i;
    const Seams::Group &g = s.group[s.group_of[find(i)]];
    if (g.n < 2.f || g.hi[0] - g.lo[0] >= SEAM_GAP || g.hi[1] - g.lo[1] >= SEAM_GAP || g.hi[2] - g.lo[2] >= SEAM_GAP) continue;
    to[i] = {g.x / g.n - out[i].x, g.y / g.n - out[i].y};
    /* one the window's edge cut (a corner made there) stays on that edge */
    const GpuVertex &v = out[i];
    if (on_edge_x(v)) to[i][0] = 0.f;
    if (on_edge_y(v)) to[i][1] = 0.f;
  }
  /* a corner moved takes its triangle's 1/z, u/z and v/z there too (linear on the screen): the
   * texture stays where it was on the polygon */
  const std::array<float, 2> still{0.f, 0.f};
  for (size_t t = 0; t + 2 < out.size(); t += 3)
  {
    GpuVertex *v = &out[t];
    if (to[t] == still && to[t + 1] == still && to[t + 2] == still) continue;
    const float x1 = v[1].x - v[0].x, y1 = v[1].y - v[0].y, x2 = v[2].x - v[0].x, y2 = v[2].y - v[0].y;
    const float d = x1 * y2 - x2 * y1;
    float gx[3] = {}, gy[3] = {};   /* d/dx and d/dy of 1/z, u/z and v/z */
    if (std::fabs(d) > 1e-4f)
      for (int a = 0; a < 3; a++)
      {
        const auto attr = [&](const GpuVertex &q) { return a == 0 ? q.ooz : a == 1 ? q.uoz : q.voz; };
        const float a1 = attr(v[1]) - attr(v[0]), a2 = attr(v[2]) - attr(v[0]);
        gx[a] = (a1 * y2 - a2 * y1) / d, gy[a] = (a2 * x1 - a1 * x2) / d;
      }
    for (int k = 0; k < 3; k++)
    {
      const std::array<float, 2> &m = to[t + k];
      v[k].x += m[0], v[k].y += m[1];
      v[k].ooz += gx[0] * m[0] + gy[0] * m[1], v[k].uoz += gx[1] * m[0] + gy[1] * m[1], v[k].voz += gx[2] * m[0] + gy[2] * m[1];
    }
  }
  m_cracks_closed += joined;
}

void Model2Video::hud_textures(std::vector<hud_pack::TextureUse> &out) const
{
  out.clear();
  const raster_state *raster = m_raster.get();
  if (m_hud_texture < 0 || !m_palram || !m_colorxlat || !m_lumaram) return;
  int hud_window = -1;
  for (u32 i = 0; i < raster->poly_list_index && hud_window < 0; i++)
    if (s32(raster->poly_list[i].texheader[2]) == m_hud_texture) hud_window = raster->poly_list[i].window;
  for (u32 i = 0; i < raster->poly_list_index; i++)
  {
    const polygon &p = raster->poly_list[i];
    if (!(p.texheader[0] & 0x4000)) continue;
    if (!(hud_window >= 0 && p.window == hud_window) && !(m_sight_texture >= 0 && s32(p.texheader[2]) == m_sight_texture)) continue;
    hud_pack::TextureUse use;
    use.th0 = p.texheader[0]; use.th2 = p.texheader[2];
    /* draw_scanline_tex with the texel value alone, unfiltered */
    const u32 colorbase = m_palram[((p.texheader[3] >> 6) & 0x3ff) + 0x1000] & 0x7fff;
    const u16 *cr = &m_colorxlat[0x0000 / 2] + (((colorbase >> 0) & 0x1f) << 8);
    const u16 *cg = &m_colorxlat[0x4000 / 2] + (((colorbase >> 5) & 0x1f) << 8);
    const u16 *cb = &m_colorxlat[0x8000 / 2] + (((colorbase >> 10) & 0x1f) << 8);
    const u32 lumabase = (p.texheader[1] & 0xff) << 7;
    for (u32 v = 0; v < 16; v++)
    {
      const u8 luma = std::min(u8(u32(m_lumaram[lumabase + ((v << 4) >> 1)]) * p.luma / 256), u8(0x3f));
      use.colors[v] = 0xff000000u | u32(m_gamma_table[cr[luma] & 0xff]) << 16 | u32(m_gamma_table[cg[luma] & 0xff]) << 8 |
                      m_gamma_table[cb[luma] & 0xff];
    }
    out.push_back(use);
  }
}

void Model2Video::render_polygons(u32 *bitmap)
{
  rasterize();
  if (m_render_empty) return;
  for (int y = 0; y < HEIGHT; y++)
    for (int x = 0; x < WIDTH; x++)
      if (u32 c = m_destmap[y * 512 + x]) bitmap[y * WIDTH + x] = c & 0x00ffffff;
}
