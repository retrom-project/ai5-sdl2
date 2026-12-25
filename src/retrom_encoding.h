/* Copyright (C) 2026 Retrom Project
 *
 * Dual Shift-JIS / GBK text encoding & auto-detection for AI5WIN scripts.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef AI5_RETROM_ENCODING_H
#define AI5_RETROM_ENCODING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nulib/string.h"

struct archive;

enum ai5_text_encoding {
	AI5_ENC_AUTO = 0,
	AI5_ENC_SJIS = 1,
	AI5_ENC_GBK = 2,
};

#define AI5_TEXT_CODEPAGE_ENTRIES 65536u
#define AI5_TEXT_CODEPAGE_BYTES (AI5_TEXT_CODEPAGE_ENTRIES * 2u)

void ai5_text_set_encoding(const char *name);
enum ai5_text_encoding ai5_text_get_encoding(void);
bool ai5_text_is_gbk(void);

/* Optional 65536 x LE uint16 BMP codepage substitution table (131072 bytes). */
bool ai5_text_load_codepage_bytes(const uint8_t *data, size_t size);
bool ai5_text_load_codepage_file(const char *path);
void ai5_text_clear_codepage(void);
bool ai5_text_has_codepage(void);

bool ai5_text_is_zenkaku(uint8_t b);
bool ai5_text_is_hankaku(uint8_t b);
const char *ai5_text_char2unicode(const char *str, int *ch);
string ai5_text_to_utf8(const char *str, size_t len);
size_t ai5_text_from_utf8_zenkaku(const char *utf8, uint8_t *dst, size_t max_chars);
bool ai5_text_is_opener(const char *ch);
bool ai5_text_is_closer(const char *ch);

/* UTF-8 decoding and Unicode character classification for translated text rendering. */
const char *ai5_utf8_next_cp(const char *str, uint32_t *out_cp);
bool ai5_unicode_is_zenkaku(uint32_t cp);
bool ai5_unicode_is_opener(uint32_t cp);
bool ai5_unicode_is_closer(uint32_t cp);

static inline bool ai5_utf8_next_is_halfwidth(const char *p)
{
	if (!p || !*p)
		return false;
	uint32_t next_cp = 0;
	const char *next = ai5_utf8_next_cp(p, &next_cp);
	if (next <= p || next_cp == 0 || next_cp == '\n' || next_cp == '\r')
		return false;
	return !ai5_unicode_is_zenkaku(next_cp);
}

/* Auto-detect SJIS vs GBK from MES archive samples when mode == AI5_ENC_AUTO. */
void ai5_text_detect_from_archive(struct archive *arc);
void ai5_text_detect_from_bytes(const uint8_t *data, size_t size);

#endif /* AI5_RETROM_ENCODING_H */
