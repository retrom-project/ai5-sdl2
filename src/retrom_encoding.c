/* Copyright (C) 2026 Retrom Project
 *
 * Dual Shift-JIS / GBK text encoding & auto-detection for AI5WIN scripts.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <strings.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"
#include "nulib/string.h"
#include "nulib/utfsjis.h"
#include "nulib/vector.h"
#include "ai5/arc.h"

#include "g2utbl.h"
#include "retrom_encoding.h"

static enum ai5_text_encoding requested_encoding = AI5_ENC_AUTO;
static enum ai5_text_encoding active_encoding = AI5_ENC_SJIS;
static bool codepage_loaded = false;
static uint16_t codepage_table[AI5_TEXT_CODEPAGE_ENTRIES];

bool ai5_text_load_codepage_bytes(const uint8_t *data, size_t size)
{
	if (!data || size != AI5_TEXT_CODEPAGE_BYTES)
		return false;
	for (unsigned i = 0; i < AI5_TEXT_CODEPAGE_ENTRIES; i++) {
		uint16_t cp = le_get16(data, i * 2);
		if (i < 128u && cp != (uint16_t)i)
			return false;
		if (cp >= 0xD800u && cp <= 0xDFFFu)
			return false;
	}
	for (unsigned i = 0; i < AI5_TEXT_CODEPAGE_ENTRIES; i++) {
		codepage_table[i] = le_get16(data, i * 2);
	}
	codepage_loaded = true;
	return true;
}

bool ai5_text_load_codepage_file(const char *path)
{
	if (!path || !*path)
		return false;
	size_t size = 0;
	uint8_t *data = file_read(path, &size);
	if (!data)
		return false;
	bool ok = ai5_text_load_codepage_bytes(data, size);
	free(data);
	return ok;
}

void ai5_text_clear_codepage(void)
{
	codepage_loaded = false;
}

bool ai5_text_has_codepage(void)
{
	return codepage_loaded;
}

void ai5_text_set_encoding(const char *name)
{
	if (!name || !strcasecmp(name, "auto")) {
		requested_encoding = AI5_ENC_AUTO;
		active_encoding = AI5_ENC_SJIS;
	} else if (!strcasecmp(name, "gbk") || !strcasecmp(name, "gb2312") || !strcasecmp(name, "cp936")) {
		requested_encoding = AI5_ENC_GBK;
		active_encoding = AI5_ENC_GBK;
	} else {
		requested_encoding = AI5_ENC_SJIS;
		active_encoding = AI5_ENC_SJIS;
	}
}

enum ai5_text_encoding ai5_text_get_encoding(void)
{
	return active_encoding;
}

bool ai5_text_is_gbk(void)
{
	return active_encoding == AI5_ENC_GBK;
}

bool ai5_text_is_zenkaku(uint8_t b)
{
	if (active_encoding == AI5_ENC_GBK) {
		return b >= 0x81 && b <= 0xFE;
	}
	return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC);
}

bool ai5_text_is_hankaku(uint8_t b)
{
	if (active_encoding == AI5_ENC_GBK) {
		return b >= 0x20 && b <= 0x7E;
	}
	return (b >= 0x20 && b <= 0x7E) || (b >= 0xA1 && b <= 0xDF);
}

const char *ai5_text_char2unicode(const char *str, int *ch)
{
	if (!str || !*str) {
		*ch = 0;
		return str;
	}
	if (codepage_loaded) {
		uint8_t b0 = (uint8_t)str[0];
		if (b0 < 0x80) {
			*ch = (int)codepage_table[b0];
			return str + 1;
		}
		if (ai5_text_is_zenkaku(b0)) {
			uint8_t b1 = (uint8_t)str[1];
			if (b1 == 0) {
				*ch = 0xFFFD;
				return str + 1;
			}
			uint16_t mapped = codepage_table[((uint32_t)b0 << 8) | b1];
			if (mapped != 0) {
				*ch = (int)mapped;
				return str + 2;
			}
		} else {
			uint16_t mapped = codepage_table[b0];
			if (mapped != 0) {
				*ch = (int)mapped;
				return str + 1;
			}
		}
	}
	if (active_encoding != AI5_ENC_GBK) {
		return sjis_char2unicode(str, ch);
	}

	uint8_t b0 = (uint8_t)str[0];
	if (b0 < 0x80) {
		*ch = b0;
		return str + 1;
	}
	uint8_t b1 = (uint8_t)str[1];
	if (b0 >= 0x81 && b0 <= 0xFE && b1 >= 0x40 && b1 <= 0xFE && b1 != 0x7F) {
		uint16_t u = ai5_gbk_to_unicode[b0 - 0x81][b1 - 0x40];
		*ch = u ? (int)u : 0xFFFD;
		return str + 2;
	}
	*ch = 0xFFFD;
	return str + 1;
}

static void append_utf8(char *dst, size_t *pos, size_t cap, int cp)
{
	if (cp < 0x80) {
		if (*pos + 1 < cap) dst[(*pos)++] = (char)cp;
	} else if (cp < 0x800) {
		if (*pos + 2 < cap) {
			dst[(*pos)++] = (char)(0xC0 | (cp >> 6));
			dst[(*pos)++] = (char)(0x80 | (cp & 0x3F));
		}
	} else {
		if (*pos + 3 < cap) {
			dst[(*pos)++] = (char)(0xE0 | ((cp >> 12) & 0x0F));
			dst[(*pos)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			dst[(*pos)++] = (char)(0x80 | (cp & 0x3F));
		}
	}
}

string ai5_text_to_utf8(const char *str, size_t len)
{
	if (active_encoding != AI5_ENC_GBK && !codepage_loaded) {
		return sjis_cstring_to_utf8(str, len);
	}
	size_t cap = len * 3 + 4;
	char *buf = xmalloc(cap);
	size_t pos = 0;
	const char *p = str;
	const char *end = str + len;
	while (p < end && *p) {
		int cp = 0;
		const char *next = ai5_text_char2unicode(p, &cp);
		if (next <= p) break;
		p = next;
		append_utf8(buf, &pos, cap, cp);
	}
	buf[pos] = '\0';
	string out = string_new_len(buf, pos);
	free(buf);
	return out;
}

static bool unicode_to_gbk_zenkaku(uint32_t cp, uint8_t *b0, uint8_t *b1)
{
	if (cp == 0x20 || cp == 0x3000) {
		*b0 = 0xA1;
		*b1 = 0xA1;
		return true;
	}
	if (cp >= 0x21 && cp <= 0x7E) {
		*b0 = 0xA3;
		*b1 = (uint8_t)(0x80 + cp);
		return true;
	}
	if (cp > 0xFFFF)
		return false;
	for (unsigned i = 0; i < 0x7E; i++) {
		for (unsigned j = 0; j < 0xBF; j++) {
			if (j == 0x3F)
				continue;
			if (ai5_gbk_to_unicode[i][j] == (uint16_t)cp) {
				*b0 = (uint8_t)(0x81 + i);
				*b1 = (uint8_t)(0x40 + j);
				return true;
			}
		}
	}
	return false;
}

static bool unicode_to_sjis_zenkaku(uint32_t cp, uint8_t *b0, uint8_t *b1)
{
	if (cp == 0x20 || cp == 0x3000) {
		*b0 = 0x81;
		*b1 = 0x40;
		return true;
	}
	if (cp >= 0x21 && cp <= 0x7E) {
		cp = 0xFF00u + (cp - 0x20u);
	}
	unsigned code = unicode_to_sjis(cp);
	if (code >= 0x8140u && code <= 0xFCFCu) {
		*b0 = (uint8_t)(code >> 8);
		*b1 = (uint8_t)(code & 0xFFu);
		return true;
	}
	return false;
}

static bool unicode_to_codepage_zenkaku(uint32_t cp, uint8_t *b0, uint8_t *b1)
{
	if (!codepage_loaded)
		return false;
	if (cp == 0x20)
		cp = 0x3000;
	else if (cp >= 0x21 && cp <= 0x7E)
		cp = 0xFF00u + (cp - 0x20u);
	if (cp == 0 || cp > 0xFFFFu)
		return false;

	unsigned max_trail = (active_encoding == AI5_ENC_GBK) ? 0xFEu : 0xFCu;
	for (unsigned lead = 0x81u; lead <= 0xFEu; lead++) {
		if (!ai5_text_is_zenkaku((uint8_t)lead))
			continue;
		for (unsigned trail = 0x40u; trail <= max_trail; trail++) {
			if (trail == 0x7Fu)
				continue;
			if (codepage_table[(lead << 8) | trail] == (uint16_t)cp) {
				*b0 = (uint8_t)lead;
				*b1 = (uint8_t)trail;
				return true;
			}
		}
	}
	return false;
}

size_t ai5_text_from_utf8_zenkaku(const char *utf8, uint8_t *dst, size_t max_chars)
{
	if (!dst)
		return 0;
	if (!utf8 || max_chars == 0) {
		dst[0] = 0;
		dst[1] = 0;
		return 0;
	}

	const uint8_t *p = (const uint8_t *)utf8;
	size_t written = 0;
	while (*p && written < max_chars) {
		uint32_t cp = 0;
		if (*p < 0x80) {
			cp = *p++;
		} else if ((*p & 0xE0) == 0xC0 && p[1]) {
			cp = ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
			p += 2;
		} else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
			cp = ((uint32_t)(p[0] & 0x0F) << 12) |
			     ((uint32_t)(p[1] & 0x3F) << 6) |
			     (uint32_t)(p[2] & 0x3F);
			p += 3;
		} else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
			cp = ((uint32_t)(p[0] & 0x07) << 18) |
			     ((uint32_t)(p[1] & 0x3F) << 12) |
			     ((uint32_t)(p[2] & 0x3F) << 6) |
			     (uint32_t)(p[3] & 0x3F);
			p += 4;
		} else {
			p++;
			continue;
		}

		if (cp < 0x20)
			continue;

		uint8_t b0 = 0, b1 = 0;
		bool ok = unicode_to_codepage_zenkaku(cp, &b0, &b1);
		if (!ok) {
			ok = (active_encoding == AI5_ENC_GBK)
				? unicode_to_gbk_zenkaku(cp, &b0, &b1)
				: unicode_to_sjis_zenkaku(cp, &b0, &b1);
		}
		if (ok) {
			dst[written * 2] = b0;
			dst[written * 2 + 1] = b1;
			written++;
		}
	}
	dst[written * 2] = 0;
	dst[written * 2 + 1] = 0;
	return written;
}

const char *ai5_utf8_next_cp(const char *str, uint32_t *out_cp)
{
	if (!str || !*str) {
		*out_cp = 0;
		return str;
	}
	const uint8_t *p = (const uint8_t *)str;
	uint8_t b0 = p[0];
	if (b0 < 0x80u) {
		*out_cp = b0;
		return str + 1;
	}
	if (b0 >= 0xC2u && b0 <= 0xDFu && (p[1] & 0xC0u) == 0x80u) {
		*out_cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
		return str + 2;
	}
	if ((b0 == 0xE0u && p[1] >= 0xA0u && p[1] <= 0xBFu && (p[2] & 0xC0u) == 0x80u) ||
	    (((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) &&
	     (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) ||
	    (b0 == 0xEDu && p[1] >= 0x80u && p[1] <= 0x9Fu && (p[2] & 0xC0u) == 0x80u)) {
		*out_cp = ((uint32_t)(b0 & 0x0Fu) << 12) |
		          ((uint32_t)(p[1] & 0x3Fu) << 6) |
		          (uint32_t)(p[2] & 0x3Fu);
		return str + 3;
	}
	if ((b0 == 0xF0u && p[1] >= 0x90u && p[1] <= 0xBFu &&
	     (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) ||
	    ((b0 >= 0xF1u && b0 <= 0xF3u) &&
	     (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) ||
	    (b0 == 0xF4u && p[1] >= 0x80u && p[1] <= 0x8Fu &&
	     (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u)) {
		*out_cp = ((uint32_t)(b0 & 0x07u) << 18) |
		          ((uint32_t)(p[1] & 0x3Fu) << 12) |
		          ((uint32_t)(p[2] & 0x3Fu) << 6) |
		          (uint32_t)(p[3] & 0x3Fu);
		return str + 4;
	}
	*out_cp = 0xFFFDu;
	return str + 1;
}

bool ai5_unicode_is_zenkaku(uint32_t cp)
{
	if (cp < 0x80u)
		return false;
	/* Halfwidth Katakana / Hangul / Symbols */
	if ((cp >= 0xFF61u && cp <= 0xFFDCu) || (cp >= 0xFFE8u && cp <= 0xFFEEu))
		return false;
	return true;
}

bool ai5_unicode_is_opener(uint32_t cp)
{
	switch (cp) {
	case 0x2018: /* ‘ */
	case 0x201C: /* “ */
	case 0x3008: /* 〈 */
	case 0x300A: /* 《 */
	case 0x300C: /* 「 */
	case 0x300E: /* 『 */
	case 0x3010: /* 【 */
	case 0x3014: /* 〔 */
	case 0xFF08: /* （ */
	case 0xFF3B: /* ［ */
	case 0xFF5B: /* ｛ */
		return true;
	default:
		return false;
	}
}

bool ai5_unicode_is_closer(uint32_t cp)
{
	switch (cp) {
	case 0x00B7: /* · */
	case 0x2019: /* ’ */
	case 0x201D: /* ” */
	case 0x3001: /* 、 */
	case 0x3002: /* 。 */
	case 0x3009: /* 〉 */
	case 0x300B: /* 》 */
	case 0x300D: /* 」 */
	case 0x300F: /* 』 */
	case 0x3011: /* 】 */
	case 0x3015: /* 〕 */
	case 0x30FB: /* ・ */
	case 0xFF01: /* ！ */
	case 0xFF09: /* ） */
	case 0xFF0C: /* ， */
	case 0xFF1A: /* ： */
	case 0xFF1B: /* ； */
	case 0xFF1F: /* ？ */
	case 0xFF3D: /* ］ */
	case 0xFF5D: /* ｝ */
		return true;
	default:
		return false;
	}
}

bool ai5_text_is_opener(const char *s)
{
	if (codepage_loaded) {
		int cp = 0;
		ai5_text_char2unicode(s, &cp);
		return cp > 0 && ai5_unicode_is_opener((uint32_t)cp);
	}
	const uint8_t *ch = (const uint8_t *)s;
	if (active_encoding == AI5_ENC_GBK) {
		/* GBK: （ 【 《 〈 「 『 “ ‘ */
		if (ch[0] == 0xA1 && (ch[1] == 0xAE || ch[1] == 0xB0 || ch[1] == 0xB2 ||
				ch[1] == 0xB4 || ch[1] == 0xB6 || ch[1] == 0xB8 ||
				ch[1] == 0xBA || ch[1] == 0xBC || ch[1] == 0xBE))
			return true;
		if (ch[0] == 0xA3 && (ch[1] == 0xA8 || ch[1] == 0xDB))
			return true;
		return false;
	}
	static const uint8_t sjis_opener[] = { 0x65, 0x67, 0x69, 0x6b, 0x6d, 0x6f, 0x71, 0x73, 0x75, 0x77, 0x79 };
	if (ch[0] != 0x81 || ch[1] < 0x65 || ch[1] > 0x79)
		return false;
	for (unsigned i = 0; i < ARRAY_SIZE(sjis_opener); i++) {
		if (sjis_opener[i] == ch[1])
			return true;
	}
	return false;
}

bool ai5_text_is_closer(const char *s)
{
	if (codepage_loaded) {
		int cp = 0;
		ai5_text_char2unicode(s, &cp);
		return cp > 0 && ai5_unicode_is_closer((uint32_t)cp);
	}
	const uint8_t *ch = (const uint8_t *)s;
	if (active_encoding == AI5_ENC_GBK) {
		/* GBK: 、 。 ” ’ ） 】 》 〉 」 』 ， ！ ？ ： ； */
		if (ch[0] == 0xA1 && (ch[1] == 0xA2 || ch[1] == 0xA3 || ch[1] == 0xAF ||
				ch[1] == 0xB1 || ch[1] == 0xB3 || ch[1] == 0xB5 ||
				ch[1] == 0xB7 || ch[1] == 0xB9 || ch[1] == 0xBB ||
				ch[1] == 0xBD || ch[1] == 0xBF))
			return true;
		if (ch[0] == 0xA3 && (ch[1] == 0xA1 || ch[1] == 0xA9 || ch[1] == 0xAC ||
				ch[1] == 0xBA || ch[1] == 0xBB || ch[1] == 0xBF || ch[1] == 0xDD))
			return true;
		return false;
	}
	static const uint8_t sjis_closer[] = { 0x41, 0x42, 0x43, 0x44, 0x45, 0x48, 0x49, 0x66, 0x68, 0x6a, 0x6c, 0x6e, 0x70, 0x72, 0x74, 0x76, 0x78, 0x7a };
	if (ch[0] != 0x81 || ch[1] < 0x41 || ch[1] > 0x7a)
		return false;
	for (unsigned i = 0; i < ARRAY_SIZE(sjis_closer); i++) {
		if (sjis_closer[i] == ch[1])
			return true;
	}
	return false;
}

struct encoding_score {
	int sjis_score;
	int gbk_score;
};

static void score_mes_buffer(const uint8_t *data, size_t size, struct encoding_score *sc)
{
	/* Scan NUL-terminated high-byte text runs of >= 2 fullwidth characters (4+ bytes). */
	size_t i = 0;
	while (i + 4 < size) {
		if (data[i] < 0x81 || data[i] > 0xFE) {
			i++;
			continue;
		}
		size_t start = i;
		while (i < size && data[i] >= 0x81 && data[i] <= 0xFE && i + 1 < size &&
		       data[i + 1] >= 0x40 && data[i + 1] <= 0xFE && data[i + 1] != 0x7F) {
			i += 2;
		}
		size_t run_bytes = i - start;
		if (run_bytes < 4 || (i < size && data[i] != 0x00)) {
			if (i == start) i++;
			continue;
		}

		bool all_valid_sjis = true;
		bool all_valid_gbk = true;
		int sjis_hits = 0;
		int gbk_hits = 0;
		for (size_t j = start; j < i; j += 2) {
			uint8_t b0 = data[j];
			uint8_t b1 = data[j + 1];

			bool sjis_ok = ((b0 >= 0x81 && b0 <= 0x9F) || (b0 >= 0xE0 && b0 <= 0xEF)) &&
				       ((b1 >= 0x40 && b1 <= 0x7E) || (b1 >= 0x80 && b1 <= 0xFC));
			if (!sjis_ok) {
				all_valid_sjis = false;
			} else {
				/* Hiragana (82 9F..F1), Katakana (83 40..96), SJIS punctuation (81 40..9F). */
				if ((b0 == 0x82 && b1 >= 0x9F && b1 <= 0xF1) ||
				    (b0 == 0x83 && b1 >= 0x40 && b1 <= 0x96) ||
				    (b0 == 0x81 && b1 >= 0x40 && b1 <= 0x9F)) {
					sjis_hits += 3;
				} else if (b1 >= 0x40 && b1 <= 0x7E) {
					sjis_hits += 1;
				}
			}

			bool gbk_ok = ai5_gbk_to_unicode[b0 - 0x81][b1 - 0x40] != 0;
			if (!gbk_ok) {
				all_valid_gbk = false;
			} else {
				/* GB2312 Level-1 Hanzi (B0..D7, A1..FE) and GB2312 punctuation (A1..A3, A1..FE). */
				if (b0 >= 0xB0 && b0 <= 0xD7 && b1 >= 0xA1 && b1 <= 0xFE) {
					gbk_hits += 3;
				} else if (b0 >= 0xA1 && b0 <= 0xA9 && b1 >= 0xA1 && b1 <= 0xFE) {
					gbk_hits += 2;
				} else if (b0 >= 0xD8 && b0 <= 0xF7 && b1 >= 0xA1 && b1 <= 0xFE) {
					gbk_hits += 2;
				}
			}
		}

		if (all_valid_sjis && !all_valid_gbk) {
			sc->sjis_score += (int)run_bytes + sjis_hits;
		} else if (all_valid_gbk && !all_valid_sjis) {
			sc->gbk_score += (int)run_bytes + gbk_hits;
		} else if (all_valid_sjis && all_valid_gbk) {
			sc->sjis_score += sjis_hits;
			sc->gbk_score += gbk_hits;
		}
	}
}

void ai5_text_detect_from_bytes(const uint8_t *data, size_t size)
{
	if (requested_encoding != AI5_ENC_AUTO || codepage_loaded || !data || size == 0)
		return;
	struct encoding_score sc = {0, 0};
	score_mes_buffer(data, size, &sc);
	if (sc.gbk_score > sc.sjis_score && sc.gbk_score >= 16) {
		active_encoding = AI5_ENC_GBK;
	} else if (sc.sjis_score >= sc.gbk_score && sc.sjis_score >= 16) {
		active_encoding = AI5_ENC_SJIS;
	}
}

void ai5_text_detect_from_archive(struct archive *arc)
{
	if (requested_encoding != AI5_ENC_AUTO || codepage_loaded || !arc)
		return;

	struct encoding_score sc = {0, 0};
	unsigned nr = vector_length(arc->files);
	unsigned sampled = 0;
	for (unsigned i = 0; i < nr && sampled < 12; i++) {
		struct archive_data *entry = &vector_A(arc->files, i);
		if (!entry->name || entry->raw_size < 64)
			continue;
		size_t nlen = strlen(entry->name);
		if (nlen < 4 || strcasecmp(entry->name + nlen - 4, ".mes"))
			continue;
		struct archive_data *loaded = archive_get_by_index(arc, i);
		if (!loaded)
			continue;
		score_mes_buffer(loaded->data, loaded->size, &sc);
		archive_data_release(loaded);
		sampled++;
		if (sc.sjis_score >= 400 || sc.gbk_score >= 400)
			break;
	}

	if (sc.gbk_score > sc.sjis_score && sc.gbk_score >= 16) {
		active_encoding = AI5_ENC_GBK;
		NOTICE("Auto-detected MES text encoding: GBK (gbk=%d, sjis=%d)", sc.gbk_score, sc.sjis_score);
	} else {
		active_encoding = AI5_ENC_SJIS;
		NOTICE("Auto-detected MES text encoding: SJIS (sjis=%d, gbk=%d)", sc.sjis_score, sc.gbk_score);
	}
}
