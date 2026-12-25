/* Copyright (C) 2023 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <SDL_ttf.h>

#include "nulib.h"
#include "nulib/file.h"
#include "ai5/mes.h"

#include "ai5.h"
#include "game.h"
#include "gfx_private.h"
#include "gfx.h"
#include "memory.h"
#include "retrom_encoding.h"
#include "retrom_font.h"
#include "retrom_text_hook.h"

#ifndef AI5_DATA_DIR
#define AI5_DATA_DIR "."
#endif

#ifdef EMBED_DOTGOTHIC
extern unsigned char font_dotgothic[];
extern unsigned int  font_dotgothic_len;
#endif
#ifdef EMBED_KOSUGI
extern unsigned char font_kosugi[];
extern unsigned int  font_kosugi_len;
#endif
#ifdef EMBED_NOTO
extern unsigned char font_noto[];
extern unsigned int  font_noto_len;
#endif
#ifdef EMBED_TAHOMA
extern unsigned char font_tahoma[];
extern unsigned int  font_tahoma_len;
#endif

struct font {
	int size;
	int y_off;
	bool is_cjk_primary;
	bool bold;
	TTF_Font *id;
	TTF_Font *id_outline;
	TTF_Font *fallback;
	TTF_Font *fallback_outline;
	struct retrom_var_font *var_primary;
	struct retrom_var_font *var_fallback;
	bool fallback_tried;
};

#define MAX_FONTS 256
static struct font fonts[MAX_FONTS] = {0};
static int nr_fonts = 0;
static struct font *cur_font = NULL;

enum font_type {
	FONT_SMALL,
	FONT_LARGE,
	FONT_ENG,
	FONT_UI,
#define NR_FONT_TYPES (FONT_UI+1)
};

struct font_spec {
	bool embedded;
	bool is_cjk_fallback;
	bool needs_manual_var_wght;
	union {
		struct {
			const unsigned char *data;
			unsigned int len;
		};
		char *path;
	};
	long face;
} font_spec[NR_FONT_TYPES] = {0};

bool text_antialias = false;
enum text_shadow_type text_shadow = false;
static bool custom_primary_font = false;
static char *cjk_fallback_path = NULL;
static bool cjk_fallback_available = false;
static long cjk_fallback_pinned_face = 0;
static bool cjk_fallback_needs_manual_var = false;

void gfx_text_set_cjk_fallback(const char *path)
{
	free(cjk_fallback_path);
	cjk_fallback_path = (path && path[0]) ? strdup(path) : NULL;
}

static const char *get_cjk_fallback_path(void)
{
	return (cjk_fallback_path && cjk_fallback_path[0]) ? cjk_fallback_path : "/fonts/font.ttf";
}

static struct font *font_lookup(int size)
{
	for (int i = 0; i < nr_fonts; i++) {
		if (fonts[i].size == size)
			return &fonts[i];
	}
	return NULL;
}

static struct font *font_insert(int size, TTF_Font *id, TTF_Font *id_outline,
                                struct retrom_var_font *var_primary, bool is_cjk_primary)
{
	int min_x, max_x, min_y, max_y, adv;
	int ascent = TTF_FontAscent(id);
	TTF_GlyphMetrics32(id, 'A', &min_x, &max_x, &min_y, &max_y, &adv);

	// Calculate the y-offset for the font. This is a bit hacky, but it
	// works reasonably well for most fonts.
	int y_off = ascent - size;         // align baseline to point size
	y_off += (size - (max_y - 2)) / 2; // center based on height of 'A'
	if (game->bpp == 8)
		y_off -= 1;
	else
		y_off -= 2;

	if (nr_fonts >= MAX_FONTS)
		ERROR("Font table is full");
	fonts[nr_fonts].size = size;
	fonts[nr_fonts].y_off = y_off;
	fonts[nr_fonts].is_cjk_primary = is_cjk_primary;
	fonts[nr_fonts].bold = false;
	fonts[nr_fonts].id = id;
	fonts[nr_fonts].id_outline = id_outline;
	fonts[nr_fonts].fallback = NULL;
	fonts[nr_fonts].fallback_outline = NULL;
	fonts[nr_fonts].var_primary = var_primary;
	fonts[nr_fonts].var_fallback = NULL;
	fonts[nr_fonts].fallback_tried = false;
	return &fonts[nr_fonts++];
}

#define EMBEDDED_FONT(name) (struct font_spec) { \
	.embedded = true, \
	.data = font_##name, \
	.len = font_##name##_len, \
}

static void init_ui_font(void)
{
#ifdef EMBED_TAHOMA
	font_spec[FONT_UI] = EMBEDDED_FONT(tahoma);
#else
	font_spec[FONT_UI].path = xstrdup(AI5_DATA_DIR "/fonts/wine_tahoma.ttf");
#endif
}

static void init_fonts_standard(void)
{
#ifdef EMBED_DOTGOTHIC
	font_spec[FONT_SMALL] = EMBEDDED_FONT(dotgothic);
#else
	font_spec[FONT_SMALL].path = xstrdup(AI5_DATA_DIR "/fonts/DotGothic16-Regular.ttf");
#endif
#ifdef EMBED_KOSUGI
	font_spec[FONT_LARGE] = EMBEDDED_FONT(kosugi);
#else
	font_spec[FONT_LARGE].path = xstrdup(AI5_DATA_DIR "/fonts/Kosugi-Regular.ttf");
#endif
#ifdef EMBED_NOTO
	font_spec[FONT_ENG] = EMBEDDED_FONT(noto);
#else
	font_spec[FONT_ENG].path = xstrdup(AI5_DATA_DIR "/fonts/NotoSansJP-Thin.ttf");
#endif
}

void gfx_text_init(const char *font_path, int face)
{
	if (TTF_Init() == -1)
		ERROR("TTF_Init: %s", TTF_GetError());

	init_ui_font();
	custom_primary_font = (font_path != NULL && font_path[0] != '\0');
	if (custom_primary_font) {
		// XXX: we override the default face for msgothic on yuno-eng
		int face_eng = face;
		if (!strcasecmp(path_basename(font_path), "msgothic.ttc")) {
			if (face < 0)
				face_eng = 1; // MS PGothic
		}
		if (face < 0) face = 0;
		if (face_eng < 0) face_eng = 0;

		font_spec[FONT_SMALL].embedded = false;
		font_spec[FONT_SMALL].path = xstrdup(font_path);
		font_spec[FONT_SMALL].face = face;
		font_spec[FONT_LARGE].embedded = false;
		font_spec[FONT_LARGE].path = xstrdup(font_path);
		font_spec[FONT_LARGE].face = face;
		font_spec[FONT_ENG].embedded = false;
		font_spec[FONT_ENG].path = xstrdup(font_path);
		font_spec[FONT_ENG].face = face_eng;
	} else {
#ifdef _WIN32
		if (game->bpp == 8) {
			// XXX: We only use MS Gothic for indexed color, since direct color
			//      games render text with an outline and SDL_ttf can't render
			//      an outline on MS Gothic for some reason.
			font_spec[FONT_SMALL].path = xstrdup("C:/Windows/Fonts/msgothic.ttc");
			font_spec[FONT_LARGE].path = xstrdup(font_spec[FONT_SMALL].path);
			font_spec[FONT_ENG].path = xstrdup(font_spec[FONT_SMALL].path);
			font_spec[FONT_ENG].face = 1;
		} else {
			init_fonts_standard();
		}
#else
		init_fonts_standard();
#endif // _WIN32
	}
	/* Probe host CJK fallback font and resolve SC coverage + variable font wght=400.0 pinning. */
	const char *cjk_path = get_cjk_fallback_path();
	struct retrom_font_probe cjk_probe = {0};
	cjk_fallback_available = file_exists(cjk_path) &&
		retrom_font_probe_file(cjk_path, 0, &cjk_probe);
	cjk_fallback_pinned_face = cjk_fallback_available ? cjk_probe.pinned_face_index : 0;
	cjk_fallback_needs_manual_var = cjk_fallback_available &&
		cjk_probe.needs_wght_pin && !cjk_probe.has_named_wght400;

	const bool font_priority = retrom_text_hook_font_priority();
	const enum font_type main_types[3] = { FONT_SMALL, FONT_LARGE, FONT_ENG };
	for (unsigned i = 0; i < 3; i++) {
		struct font_spec *spec = &font_spec[main_types[i]];
		struct retrom_font_probe spec_probe = {0};
		bool probed = spec->embedded
			? retrom_font_probe_mem(spec->data, spec->len, (int)spec->face, &spec_probe)
			: retrom_font_probe_file(spec->path, (int)spec->face, &spec_probe);

		if (probed) {
			spec->face = spec_probe.pinned_face_index;
			spec->needs_manual_var_wght = spec_probe.needs_wght_pin && !spec_probe.has_named_wght400;
		}
		enum retrom_font_choice choice = retrom_font_resolve_choice(
			font_priority, probed && spec_probe.covers_sc, cjk_fallback_available);
		if (choice == RETROM_FONT_SWITCH_TO_CJK) {
			if (!spec->embedded) {
				free(spec->path);
			}
			spec->embedded = false;
			spec->path = xstrdup(cjk_path);
			spec->face = cjk_fallback_pinned_face;
			spec->is_cjk_fallback = true;
			spec->needs_manual_var_wght = cjk_fallback_needs_manual_var;
		}
	}

	gfx_text_set_size(mem_get_sysvar16(mes_sysvar16_font_height),
			mem_get_sysvar16(mes_sysvar16_font_weight));
}

void gfx_text_set_colors(uint32_t bg, uint32_t fg)
{
	gfx.text.bg = bg;
	gfx.text.fg = fg;
	if (game->bpp == 16) {
		gfx.text.bg_color = gfx_decode_bgr555(bg);
		gfx.text.fg_color = gfx_decode_bgr555(fg);
	}
	else if (game->bpp == 24) {
		gfx.text.bg_color = gfx_decode_bgr(bg);
		gfx.text.fg_color = gfx_decode_bgr(fg);
	}
}

void gfx_text_get_colors(uint32_t *bg, uint32_t *fg)
{
	*bg = gfx.text.bg;
	*fg = gfx.text.fg;
}

void gfx_text_fill(int x, int y, int w, int h, unsigned i)
{
	gfx_fill(x, y, w, h, i, gfx.text.bg);
}

void gfx_text_swap_colors(int x, int y, int w, int h, unsigned i)
{
	gfx_swap_colors(x, y, w, h, i, gfx.text.bg, gfx.text.fg);
}

// XXX: We have to blit manually so that the correct foreground index is written.
static void glyph_blit_indexed(SDL_Surface *glyph, int dst_x, int dst_y, SDL_Surface *s)
{
	int glyph_x = 0;
	int glyph_y = 0;
	int glyph_w = glyph->w;
	int glyph_h = glyph->h;
	if (unlikely(dst_x < 0)) {
		glyph_w += dst_x;
		glyph_x -= dst_x;
		dst_x = 0;
	}
	if (unlikely(dst_y < 0)) {
		glyph_h += dst_y;
		glyph_y -= dst_y;
		dst_y = 0;
	}
	if (unlikely(dst_x + glyph_w > s->w))
		glyph_w = s->w - dst_x;
	if (unlikely(dst_y + glyph_h > s->h))
		glyph_h = s->h - dst_y;
	if (unlikely(glyph_w <= 0 || glyph_h <= 0))
		return;

	// XXX: prevent text from overflowing at bottom
	glyph_h = min(cur_font->y_off + cur_font->size, glyph_h);

	if (SDL_MUSTLOCK(glyph))
		SDL_CALL(SDL_LockSurface, glyph);
	if (SDL_MUSTLOCK(s))
		SDL_CALL(SDL_LockSurface, s);

	uint8_t *src_base = glyph->pixels + glyph_y * glyph->pitch + glyph_x;
	uint8_t *dst_base = s->pixels + dst_y * s->pitch + dst_x;
	for (int row = 0; row < glyph_h; row++) {
		uint8_t *src_p = src_base + row * glyph->pitch;
		uint8_t *dst_p = dst_base + row * s->pitch;
		for (int col = 0; col < glyph_w; col++, dst_p++, src_p++) {
			if (*src_p != 0) {
				*dst_p = gfx.text.fg;
				if (text_shadow == TEXT_SHADOW_A) {
					dst_p[1] = gfx.text.bg;
					dst_p[2] = gfx.text.bg;
					*(dst_p + s->pitch + 1) = gfx.text.bg;
				} else if (text_shadow == TEXT_SHADOW_B) {
					*(dst_p + s->pitch * 2 + 2) = gfx.text.bg;
				}
			}
		}
	}

	if (SDL_MUSTLOCK(s))
		SDL_UnlockSurface(s);
	if (SDL_MUSTLOCK(glyph))
		SDL_UnlockSurface(glyph);
}

static void ensure_fallback_font(struct font *font)
{
	if (font->fallback_tried || font->is_cjk_primary)
		return;
	font->fallback_tried = true;
	const char *fb_path = get_cjk_fallback_path();
	if (!file_exists(fb_path))
		return;
	font->fallback = TTF_OpenFontIndex(fb_path, font->size, cjk_fallback_pinned_face);
	font->fallback_outline = TTF_OpenFontIndex(fb_path, font->size, cjk_fallback_pinned_face);
	if (font->fallback && font->fallback_outline) {
		TTF_SetFontOutline(font->fallback_outline, 1);
		int style = TTF_GetFontStyle(font->id);
		TTF_SetFontStyle(font->fallback, style);
		TTF_SetFontStyle(font->fallback_outline, style);
		if (cjk_fallback_needs_manual_var) {
			font->var_fallback = retrom_var_font_open_file(fb_path, 0, font->size);
		}
	} else {
		if (font->fallback) TTF_CloseFont(font->fallback);
		if (font->fallback_outline) TTF_CloseFont(font->fallback_outline);
		font->fallback = NULL;
		font->fallback_outline = NULL;
	}
}

static TTF_Font *select_glyph_font(struct font *font, uint32_t ch, bool outline,
                                   struct retrom_var_font **var_out)
{
	if (var_out)
		*var_out = font->var_primary;
	if (font->is_cjk_primary) {
		return outline ? font->id_outline : font->id;
	}
	bool use_fallback = false;
	if (custom_primary_font) {
		/* Custom / overlay font is primary; fall back per-glyph to built-in CJK font only when missing. */
		if (!TTF_GlyphIsProvided32(font->id, ch)) {
			use_fallback = true;
		}
	} else {
		/* Embedded JP fonts: prefer built-in CJK fallback for GBK or custom codepage non-ASCII glyphs,
		 * or whenever the embedded font does not provide the glyph. */
		if ((ai5_text_is_gbk() || ai5_text_has_codepage()) && ch >= 0x80) {
			use_fallback = true;
		} else if (!TTF_GlyphIsProvided32(font->id, ch)) {
			use_fallback = true;
		}
	}
	if (use_fallback) {
		ensure_fallback_font(font);
		if (font->fallback && TTF_GlyphIsProvided32(font->fallback, ch)) {
			if (var_out)
				*var_out = font->var_fallback;
			return outline ? font->fallback_outline : font->fallback;
		}
	}
	return outline ? font->id_outline : font->id;
}

static SDL_Surface *render_var_glyph_surface(struct retrom_var_font *vf, uint32_t ch,
                                             bool bold, SDL_Color fg, bool indexed, bool outline)
{
	struct retrom_var_glyph g = {0};
	if (!retrom_var_font_render(vf, ch, bold, &g))
		return NULL;

	int pad = outline ? 1 : 0;
	int dst_x = max(0, g.bitmap_left) + pad;
	int w = max(g.advance_x, max(0, g.bitmap_left) + g.width) + pad * 2;
	int ascent = retrom_var_font_ascent(vf);
	int dst_y = max(0, ascent - g.bitmap_top) + pad;
	int h = max(ascent + (ascent / 3) + 2, dst_y + g.rows + pad);
	if (w <= 0) w = 1;
	if (h <= 0) h = 1;

	if (indexed) {
		SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 8, SDL_PIXELFORMAT_INDEX8);
		if (!s) return NULL;
		memset(s->pixels, 0, (size_t)s->pitch * (size_t)h);
		for (int row = 0; row < g.rows; row++) {
			int ty = dst_y + row;
			if (ty < 0 || ty >= h) continue;
			const uint8_t *src = g.buffer + row * g.pitch;
			uint8_t *dst = (uint8_t *)s->pixels + ty * s->pitch;
			for (int col = 0; col < g.width; col++) {
				int tx = dst_x + col;
				if (tx >= 0 && tx < w && src[col] >= 96) {
					dst[tx] = 1;
				}
			}
		}
		return s;
	}

	SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s) return NULL;
	memset(s->pixels, 0, (size_t)s->pitch * (size_t)h);
	for (int row = 0; row < g.rows; row++) {
		const uint8_t *src = g.buffer + row * g.pitch;
		for (int col = 0; col < g.width; col++) {
			uint8_t a = src[col];
			if (a == 0) continue;
			if (!text_antialias) a = (a >= 96) ? 255 : 0;
			if (a == 0) continue;
			for (int oy = -pad; oy <= pad; oy++) {
				for (int ox = -pad; ox <= pad; ox++) {
					int tx = dst_x + col + ox;
					int ty = dst_y + row + oy;
					if (tx < 0 || tx >= w || ty < 0 || ty >= h) continue;
					Uint32 *px = (Uint32 *)((uint8_t *)s->pixels + ty * s->pitch) + tx;
					Uint32 cur_a = (*px >> 24) & 0xFFu;
					if (a > cur_a) {
						*px = SDL_MapRGBA(s->format, fg.r, fg.g, fg.b, a);
					}
				}
			}
		}
	}
	return s;
}

static unsigned gfx_text_draw_glyph_indexed(SDL_Surface *dst, int x, int y, uint32_t ch,
		SDL_Rect *damage_out)
{
	assert(gfx.text.fg < dst->format->palette->ncolors);
	SDL_Color fg = dst->format->palette->colors[gfx.text.fg];
	struct retrom_var_font *vf = NULL;
	TTF_Font *f = select_glyph_font(cur_font, ch, false, &vf);
	SDL_Surface *s = vf
		? render_var_glyph_surface(vf, ch, cur_font->bold, fg, true, false)
		: TTF_RenderGlyph32_Solid(f, ch, fg);
	if (!s) {
		*damage_out = (SDL_Rect) { x, y, 0, 0 };
		return 0;
	}

	y -= cur_font->y_off;
	unsigned w = s->w;
	glyph_blit_indexed(s, x, y, dst);
	*damage_out = (SDL_Rect) { x, y, s->w, s->h };
	SDL_FreeSurface(s);
	return w;
}

static unsigned gfx_text_draw_glyph_direct(SDL_Surface *dst, int x, int y, uint32_t ch,
		SDL_Rect *damage_out)
{
	struct retrom_var_font *vf = NULL;
	TTF_Font *f = select_glyph_font(cur_font, ch, false, &vf);
	TTF_Font *f_out = select_glyph_font(cur_font, ch, true, NULL);
	SDL_Surface *outline, *glyph;
	if (vf) {
		outline = render_var_glyph_surface(vf, ch, cur_font->bold, gfx.text.bg_color, false, true);
		glyph = render_var_glyph_surface(vf, ch, cur_font->bold, gfx.text.fg_color, false, false);
	} else if (!text_antialias) {
		// XXX: Antialiasing can cause issues if the text is rendered to a surface
		//      filled with the mask color and then copied to the main surface with
		//      copy_masked (e.g. Doukyuusei does this).
		outline = TTF_RenderGlyph32_Solid(f_out, ch, gfx.text.bg_color);
		glyph = TTF_RenderGlyph32_Solid(f, ch, gfx.text.fg_color);
	} else {
		outline = TTF_RenderGlyph32_Blended(f_out, ch, gfx.text.bg_color);
		glyph = TTF_RenderGlyph32_Blended(f, ch, gfx.text.fg_color);
	}
	if (!outline || !glyph) {
		if (outline) SDL_FreeSurface(outline);
		if (glyph) SDL_FreeSurface(glyph);
		*damage_out = (SDL_Rect) { x, y, 0, 0 };
		return 0;
	}

	y -= cur_font->y_off;

	SDL_Rect outline_r = { x-1, y-1, outline->w, outline->h };
	SDL_Rect glyph_r = { x, y, glyph->w, glyph->h };
	SDL_CALL(SDL_BlitSurface, outline, NULL, dst, &outline_r);
	SDL_CALL(SDL_BlitSurface, glyph, NULL, dst, &glyph_r);
	*damage_out = (SDL_Rect) { x-1, y-1, outline->w, outline->h };
	SDL_FreeSurface(glyph);
	SDL_FreeSurface(outline);
	return glyph_r.w;
}

unsigned _gfx_text_draw_glyph(SDL_Surface *dst, int x, int y, uint32_t ch)
{
	if (!cur_font)
		return 0;
	SDL_Rect damage;
	if (game->bpp == 8)
		return gfx_text_draw_glyph_indexed(dst, x, y, ch, &damage);
	return gfx_text_draw_glyph_direct(dst, x, y, ch, &damage);
}

unsigned gfx_text_draw_glyph(int x, int y, unsigned i, uint32_t ch)
{
	if (!cur_font)
		return 0;

	SDL_Surface *dst = gfx_get_surface(i);

	unsigned r;
	SDL_Rect damage;
	if (game->bpp == 8)
		r = gfx_text_draw_glyph_indexed(dst, x, y, ch, &damage);
	else
		r = gfx_text_draw_glyph_direct(dst, x, y, ch, &damage);
	gfx_dirty(i, damage.x, damage.y, damage.w, damage.h);
	return r;
}

#define UI_FONT_SIZE 12
static TTF_Font *ui_font = NULL;
int ui_ascent = 0;

static bool ui_font_init(void)
{
	if (ui_font)
		return true;
	struct font_spec *spec = &font_spec[FONT_UI];
	if (spec->embedded) {
		SDL_RWops *rw = SDL_RWFromConstMem(spec->data, (int)spec->len);
		ui_font = TTF_OpenFontIndexRW(rw, true, UI_FONT_SIZE, spec->face);
	} else {
		ui_font = TTF_OpenFontIndex(spec->path, UI_FONT_SIZE, spec->face);
	}
	if (!ui_font) {
		WARNING("TTF_OpenFont: %s", TTF_GetError());
		return false;
	}
	// calculate ASCII ascent based on height of 'A' character.
	int min_x, max_x, min_y, max_y, adv;
	TTF_GlyphMetrics32(ui_font, 'A', &min_x, &max_x, &min_y, &max_y, &adv);
	ui_ascent = max_y;
	return true;
}

void ui_draw_text(SDL_Surface *s, int x, int y, const char *text, SDL_Color color)
{
	if (!ui_font && !ui_font_init()) {
		return;
	}
	SDL_Surface *text_s = TTF_RenderUTF8_Solid(ui_font, text, color);
	if (!text_s)
		return;
	SDL_Rect text_r = { x, y - (TTF_FontAscent(ui_font) - ui_ascent) - ui_ascent / 2, text_s->w, text_s->h };
	SDL_CALL(SDL_BlitSurface, text_s, NULL, s, &text_r);
	SDL_FreeSurface(text_s);
}

int ui_measure_text(const char *text)
{
	if (!ui_font && !ui_font_init())
		return 0;

	int extent, count;
	if (TTF_MeasureUTF8(ui_font, text, 10000, &extent, &count)) {
		WARNING("TTF_MeasureUTF8: %s", TTF_GetError());
		return 0;
	}
	return extent;
}

static void open_font(struct font_spec *spec, int size, TTF_Font **out, TTF_Font **outline_out,
                      struct retrom_var_font **var_out)
{
	if (var_out)
		*var_out = NULL;
	if (spec->embedded) {
		SDL_RWops *rw1 = SDL_RWFromConstMem(spec->data, (int)spec->len);
		SDL_RWops *rw2 = SDL_RWFromConstMem(spec->data, (int)spec->len);
		*out = TTF_OpenFontIndexRW(rw1, true, size, spec->face);
		*outline_out = TTF_OpenFontIndexRW(rw2, true, size, spec->face);
		if (var_out && spec->needs_manual_var_wght) {
			*var_out = retrom_var_font_open_mem(spec->data, spec->len, (int)(spec->face & 0xFFFFL), size);
		}
	} else {
		*out = TTF_OpenFontIndex(spec->path, size, spec->face);
		*outline_out = TTF_OpenFontIndex(spec->path, size, spec->face);
		if (var_out && spec->needs_manual_var_wght) {
			*var_out = retrom_var_font_open_file(spec->path, (int)(spec->face & 0xFFFFL), size);
		}
	}
	if (!*out || !*outline_out)
		ERROR("TTF_OpenFont: %s", TTF_GetError());
	TTF_SetFontOutline(*outline_out, 1);
}

void gfx_text_set_size(int size, int weight)
{
	if (size <= 0)
		size = 16;
	struct font *font = font_lookup(size);
	if (!font) {
		TTF_Font *f;
		TTF_Font *f_outline = NULL;
		struct retrom_var_font *vf = NULL;
		enum font_type type = yuno_eng ? FONT_ENG : (size <= 18 ? FONT_SMALL : FONT_LARGE);
		open_font(&font_spec[type], size, &f, &f_outline, &vf);
		font = font_insert(size, f, f_outline, vf, font_spec[type].is_cjk_fallback);
	}
	int style = weight ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL;
	font->bold = weight != 0;
	TTF_SetFontStyle(font->id, style);
	TTF_SetFontStyle(font->id_outline, style);
	if (font->fallback && font->fallback_outline) {
		TTF_SetFontStyle(font->fallback, style);
		TTF_SetFontStyle(font->fallback_outline, style);
	}
	cur_font = font;
	gfx.text.size = size;
}

void gfx_text_set_weight(int weight)
{
	if (!cur_font)
		return;
	int style = weight ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL;
	cur_font->bold = weight != 0;
	if (TTF_GetFontStyle(cur_font->id) != style) {
		TTF_SetFontStyle(cur_font->id, style);
		TTF_SetFontStyle(cur_font->id_outline, style);
		if (cur_font->fallback && cur_font->fallback_outline) {
			TTF_SetFontStyle(cur_font->fallback, style);
			TTF_SetFontStyle(cur_font->fallback_outline, style);
		}
	}
}

unsigned gfx_text_size_char(uint32_t ch)
{
	if (!cur_font)
		return 0;
	int minx = 0, maxx = 0, miny = 0, maxy = 0, advance = 0;
	struct retrom_var_font *vf = NULL;
	TTF_Font *f = select_glyph_font(cur_font, ch, false, &vf);
	if (vf) {
		int adv = retrom_var_font_advance(vf, ch);
		if (adv > 0) return (unsigned)(adv + (cur_font->bold ? 1 : 0));
	}
	if (TTF_GlyphMetrics32(f, ch, &minx, &maxx, &miny, &maxy, &advance) != 0)
		return 0;
	int span = advance;
	int bbox = maxx - (minx < 0 ? minx : 0);
	if (bbox > span)
		span = bbox;
	return span > 0 ? (unsigned)span : 0;
}
