/* Copyright (C) 2026 Retrom Project
 *
 * Unified Simplified Chinese font coverage probing (24-char SC_COVERAGE_PROBE),
 * font_priority resolution, and variable-font wght=400.0 pinning via FreeType.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TAGS_H

#include "retrom_font.h"

const uint32_t retrom_sc_coverage_probe[RETROM_SC_COVERAGE_PROBE_LEN] = {
	0x8FD9, /* 这 */ 0x4EEC, /* 们 */ 0x8BF4, /* 说 */ 0x6CA1, /* 没 */
	0x5BF9, /* 对 */ 0x8BA9, /* 让 */ 0x8FD8, /* 还 */ 0x8FDB, /* 进 */
	0x7ED9, /* 给 */ 0x8FC7, /* 过 */ 0x4F1A, /* 会 */ 0x6765, /* 来 */
	0x7740, /* 着 */ 0x91CC, /* 里 */ 0x4E48, /* 么 */ 0x4E3A, /* 为 */
	0x79CD, /* 种 */ 0x6837, /* 样 */ 0x70B9, /* 点 */ 0x5934, /* 头 */
	0x9CB7, /* 鲷 */ 0x908B, /* 邋 */ 0x9062, /* 遢 */ 0x9AA4, /* 骤 */
};

static const FT_ULong kTagWght = FT_MAKE_TAG('w', 'g', 'h', 't');
static const FT_Fixed kTargetWghtFixed = (FT_Fixed)(400L << 16);

static bool ensure_unicode_charmap(FT_Face face)
{
	if (!face)
		return false;
	if (face->charmap && face->charmap->encoding == FT_ENCODING_UNICODE)
		return true;
	return FT_Select_Charmap(face, FT_ENCODING_UNICODE) == 0;
}

bool retrom_font_face_covers_sc(FT_Face face)
{
	if (!face || !FT_IS_SCALABLE(face))
		return false;
	if (!ensure_unicode_charmap(face))
		return false;
	for (size_t i = 0; i < RETROM_SC_COVERAGE_PROBE_LEN; i++) {
		if (FT_Get_Char_Index(face, (FT_ULong)retrom_sc_coverage_probe[i]) == 0)
			return false;
	}
	return true;
}

bool retrom_font_pin_face_weight(FT_Face face)
{
	if (!face || !FT_HAS_MULTIPLE_MASTERS(face))
		return false;

	FT_MM_Var *mm = NULL;
	if (FT_Get_MM_Var(face, &mm) != 0 || !mm)
		return false;

	bool pinned = false;
	FT_UInt num_axes = mm->num_axis;
	if (num_axes > 0 && num_axes <= 64u) {
		FT_Fixed coords[64];
		bool needs_pin = false;
		for (FT_UInt a = 0; a < num_axes; a++) {
			coords[a] = mm->axis[a].def;
			if (mm->axis[a].tag == kTagWght &&
			    mm->axis[a].def < kTargetWghtFixed &&
			    mm->axis[a].maximum >= kTargetWghtFixed) {
				coords[a] = kTargetWghtFixed;
				needs_pin = true;
			}
		}
		if (needs_pin) {
			if (FT_Set_Var_Design_Coordinates(face, num_axes, coords) == 0) {
				pinned = true;
			}
		}
	}

	FT_Done_MM_Var(face->glyph ? face->glyph->library : NULL, mm);
	return pinned;
}

static void inspect_face(FT_Library lib, FT_Face face, int base_face_index,
                         struct retrom_font_probe *out)
{
	memset(out, 0, sizeof(*out));
	long norm_index = base_face_index < 0 ? 0L : (long)(base_face_index & 0xFFFF);
	out->pinned_face_index = norm_index;

	if (!face)
		return;

	out->valid = true;
	out->scalable = FT_IS_SCALABLE(face) != 0;
	out->covers_sc = retrom_font_face_covers_sc(face);

	if (FT_HAS_MULTIPLE_MASTERS(face)) {
		FT_MM_Var *mm = NULL;
		if (FT_Get_MM_Var(face, &mm) == 0 && mm) {
			int wght_axis = -1;
			for (FT_UInt a = 0; a < mm->num_axis; a++) {
				if (mm->axis[a].tag == kTagWght) {
					wght_axis = (int)a;
					out->has_wght_axis = true;
					out->min_wght = (double)mm->axis[a].minimum / 65536.0;
					out->default_wght = (double)mm->axis[a].def / 65536.0;
					out->max_wght = (double)mm->axis[a].maximum / 65536.0;
					if (mm->axis[a].def < kTargetWghtFixed &&
					    mm->axis[a].maximum >= kTargetWghtFixed) {
						out->needs_wght_pin = true;
					}
					break;
				}
			}

			if (out->needs_wght_pin && wght_axis >= 0) {
				for (FT_UInt s = 0; s < mm->num_namedstyles; s++) {
					const FT_Var_Named_Style *ns = &mm->namedstyle[s];
					if (!ns->coords)
						continue;
					bool match = true;
					for (FT_UInt a = 0; a < mm->num_axis; a++) {
						FT_Fixed expected = ((int)a == wght_axis)
							? kTargetWghtFixed
							: mm->axis[a].def;
						FT_Fixed diff = ns->coords[a] - expected;
						if (diff < 0) diff = -diff;
						if (diff > 0x8000L) { /* > 0.5 tolerance */
							match = false;
							break;
						}
					}
					if (match) {
						out->has_named_wght400 = true;
						out->pinned_face_index = (((long)s + 1L) << 16) | norm_index;
						break;
					}
				}
			}

			FT_Done_MM_Var(lib, mm);
		}
	}
}

bool retrom_font_probe_file(const char *path, int face_index, struct retrom_font_probe *out)
{
	if (!out)
		return false;
	memset(out, 0, sizeof(*out));
	long norm_index = face_index < 0 ? 0L : (long)(face_index & 0xFFFF);
	out->pinned_face_index = norm_index;

	if (!path || !path[0])
		return false;

	FT_Library lib = NULL;
	if (FT_Init_FreeType(&lib) != 0)
		return false;

	FT_Face face = NULL;
	bool ok = false;
	if (FT_New_Face(lib, path, norm_index, &face) == 0 && face) {
		inspect_face(lib, face, (int)norm_index, out);
		FT_Done_Face(face);
		ok = out->valid;
	}
	FT_Done_FreeType(lib);
	return ok;
}

bool retrom_font_probe_mem(const uint8_t *data, size_t len, int face_index, struct retrom_font_probe *out)
{
	if (!out)
		return false;
	memset(out, 0, sizeof(*out));
	long norm_index = face_index < 0 ? 0L : (long)(face_index & 0xFFFF);
	out->pinned_face_index = norm_index;

	if (!data || len == 0)
		return false;

	FT_Library lib = NULL;
	if (FT_Init_FreeType(&lib) != 0)
		return false;

	FT_Face face = NULL;
	bool ok = false;
	if (FT_New_Memory_Face(lib, (const FT_Byte *)data, (FT_Long)len, norm_index, &face) == 0 && face) {
		inspect_face(lib, face, (int)norm_index, out);
		FT_Done_Face(face);
		ok = out->valid;
	}
	FT_Done_FreeType(lib);
	return ok;
}

enum retrom_font_choice retrom_font_resolve_choice(bool font_priority,
                                                   bool primary_covers_sc,
                                                   bool cjk_available)
{
	if (font_priority) {
		if (primary_covers_sc) {
			return cjk_available
				? RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK
				: RETROM_FONT_KEEP_PRIMARY;
		}
		if (cjk_available) {
			return RETROM_FONT_SWITCH_TO_CJK;
		}
		return RETROM_FONT_KEEP_PRIMARY;
	}
	return cjk_available
		? RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK
		: RETROM_FONT_KEEP_PRIMARY;
}

struct retrom_var_font {
	FT_Library lib;
	FT_Face face;
	int pixel_size;
	int ascent;
};

static struct retrom_var_font *finish_var_font(FT_Library lib, FT_Face face, int pixel_size)
{
	if (!ensure_unicode_charmap(face)) {
		FT_Done_Face(face);
		FT_Done_FreeType(lib);
		return NULL;
	}
	retrom_font_pin_face_weight(face);
	if (pixel_size <= 0)
		pixel_size = 16;
	if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)pixel_size) != 0) {
		FT_Done_Face(face);
		FT_Done_FreeType(lib);
		return NULL;
	}

	struct retrom_var_font *vf = calloc(1, sizeof(*vf));
	if (!vf) {
		FT_Done_Face(face);
		FT_Done_FreeType(lib);
		return NULL;
	}
	vf->lib = lib;
	vf->face = face;
	vf->pixel_size = pixel_size;
	vf->ascent = (int)(face->size->metrics.ascender >> 6);
	return vf;
}

struct retrom_var_font *retrom_var_font_open_file(const char *path, int face_index, int pixel_size)
{
	if (!path || !path[0])
		return NULL;
	FT_Library lib = NULL;
	if (FT_Init_FreeType(&lib) != 0)
		return NULL;
	FT_Face face = NULL;
	long idx = face_index < 0 ? 0L : (long)(face_index & 0xFFFF);
	if (FT_New_Face(lib, path, idx, &face) != 0 || !face) {
		FT_Done_FreeType(lib);
		return NULL;
	}
	return finish_var_font(lib, face, pixel_size);
}

struct retrom_var_font *retrom_var_font_open_mem(const uint8_t *data, size_t len, int face_index, int pixel_size)
{
	if (!data || len == 0)
		return NULL;
	FT_Library lib = NULL;
	if (FT_Init_FreeType(&lib) != 0)
		return NULL;
	FT_Face face = NULL;
	long idx = face_index < 0 ? 0L : (long)(face_index & 0xFFFF);
	if (FT_New_Memory_Face(lib, (const FT_Byte *)data, (FT_Long)len, idx, &face) != 0 || !face) {
		FT_Done_FreeType(lib);
		return NULL;
	}
	return finish_var_font(lib, face, pixel_size);
}

void retrom_var_font_close(struct retrom_var_font *vf)
{
	if (!vf)
		return;
	if (vf->face)
		FT_Done_Face(vf->face);
	if (vf->lib)
		FT_Done_FreeType(vf->lib);
	free(vf);
}

bool retrom_var_font_has_glyph(struct retrom_var_font *vf, uint32_t cp)
{
	if (!vf || !vf->face)
		return false;
	return FT_Get_Char_Index(vf->face, (FT_ULong)cp) != 0;
}

int retrom_var_font_ascent(struct retrom_var_font *vf)
{
	return vf ? vf->ascent : 0;
}

int retrom_var_font_advance(struct retrom_var_font *vf, uint32_t cp)
{
	if (!vf || !vf->face)
		return 0;
	FT_UInt g = FT_Get_Char_Index(vf->face, (FT_ULong)cp);
	if (g == 0)
		return 0;
	if (FT_Load_Glyph(vf->face, g, FT_LOAD_DEFAULT) != 0)
		return 0;
	const FT_Glyph_Metrics *m = &vf->face->glyph->metrics;
	int adv = (int)((vf->face->glyph->advance.x + 63) >> 6);
	int minx = (int)(m->horiBearingX >> 6);
	int w = (int)((m->width + 63) >> 6);
	int bbox = (minx < 0 ? 0 : minx) + w;
	return bbox > adv ? bbox : adv;
}

bool retrom_var_font_render(struct retrom_var_font *vf, uint32_t cp, bool bold,
                            struct retrom_var_glyph *out)
{
	if (!vf || !vf->face || !out)
		return false;
	FT_UInt g = FT_Get_Char_Index(vf->face, (FT_ULong)cp);
	if (g == 0)
		return false;
	if (FT_Load_Glyph(vf->face, g, FT_LOAD_DEFAULT) != 0)
		return false;
	if (bold && vf->face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
		FT_Outline_Embolden(&vf->face->glyph->outline, 1 << 5);
	}
	if (FT_Render_Glyph(vf->face->glyph, FT_RENDER_MODE_NORMAL) != 0)
		return false;
	FT_GlyphSlot slot = vf->face->glyph;
	out->width = (int)slot->bitmap.width;
	out->rows = (int)slot->bitmap.rows;
	out->pitch = slot->bitmap.pitch;
	out->bitmap_left = slot->bitmap_left;
	out->bitmap_top = slot->bitmap_top;
	out->advance_x = (int)((slot->advance.x + 32) >> 6);
	out->buffer = slot->bitmap.buffer;
	return true;
}
