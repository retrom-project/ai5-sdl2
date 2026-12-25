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

#ifndef AI5_RETROM_FONT_H
#define AI5_RETROM_FONT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#ifdef __cplusplus
extern "C" {
#endif

#define RETROM_SC_COVERAGE_PROBE_LEN 24u
extern const uint32_t retrom_sc_coverage_probe[RETROM_SC_COVERAGE_PROBE_LEN];

struct retrom_font_probe {
	bool valid;
	bool scalable;
	bool covers_sc;
	bool has_wght_axis;
	bool needs_wght_pin;
	bool has_named_wght400;
	long pinned_face_index;
	double default_wght;
	double min_wght;
	double max_wght;
};

enum retrom_font_choice {
	RETROM_FONT_KEEP_PRIMARY = 0,
	RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK = 1,
	RETROM_FONT_SWITCH_TO_CJK = 2,
};

/* Direct FreeType face helpers */
bool retrom_font_face_covers_sc(FT_Face face);
bool retrom_font_pin_face_weight(FT_Face face);

/* Probe TTF/OTF/TTC files or memory buffers for SC coverage and variable wght=400.0 */
bool retrom_font_probe_file(const char *path, int face_index, struct retrom_font_probe *out);
bool retrom_font_probe_mem(const uint8_t *data, size_t len, int face_index, struct retrom_font_probe *out);

/* Pure font_priority decision policy */
enum retrom_font_choice retrom_font_resolve_choice(bool font_priority,
                                                   bool primary_covers_sc,
                                                   bool cjk_available);

/* Optional FreeType rasterizer handle for variable fonts lacking a named wght=400 instance */
struct retrom_var_font;

struct retrom_var_glyph {
	int width;
	int rows;
	int pitch;
	int bitmap_left;
	int bitmap_top;
	int advance_x;
	const uint8_t *buffer; /* owned by retrom_var_font until next render */
};

struct retrom_var_font *retrom_var_font_open_file(const char *path, int face_index, int pixel_size);
struct retrom_var_font *retrom_var_font_open_mem(const uint8_t *data, size_t len, int face_index, int pixel_size);
void retrom_var_font_close(struct retrom_var_font *vf);
bool retrom_var_font_has_glyph(struct retrom_var_font *vf, uint32_t cp);
int retrom_var_font_ascent(struct retrom_var_font *vf);
int retrom_var_font_advance(struct retrom_var_font *vf, uint32_t cp);
bool retrom_var_font_render(struct retrom_var_font *vf, uint32_t cp, bool bold,
                            struct retrom_var_glyph *out);

#ifdef __cplusplus
}
#endif

#endif /* AI5_RETROM_FONT_H */
