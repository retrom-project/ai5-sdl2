/* Copyright (C) 2026 Retrom Project
 *
 * Unified RTXTTHK1 binary translation table parser and zero-latency lookup
 * for AI5WIN / AIWIN scripts.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <stdlib.h>
#include <string.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"
#include "nulib/string.h"

#include "retrom_encoding.h"
#include "retrom_text_hook.h"

#define UTF8_FW_SPACE      "\xE3\x80\x80" /* 　 U+3000 */
#define UTF8_FW_SPACE_LEN  3u
#define UTF8_LBRACKET      "\xE3\x80\x90" /* 【 U+3010 */
#define UTF8_RBRACKET      "\xE3\x80\x91" /* 】 U+3011 */
#define UTF8_BRACKET_LEN   3u
#define UTF8_LSQUARE       "\xEF\xBC\xBB" /* ［ U+FF3B */
#define UTF8_RSQUARE       "\xEF\xBC\xBD" /* ］ U+FF3D */
#define UTF8_FW_COLON      "\xEF\xBC\x9A" /* ： U+FF1A */
#define UTF8_FW_PERCENT    "\xEF\xBC\x85" /* ％ U+FF05 (Shuusaku inline newline) */

struct rth_entry {
	char *key;
	size_t key_len;
	char *val;
	size_t val_len;
	uint64_t hash;
};

struct rth_map {
	struct rth_entry *buckets;
	size_t capacity;
	size_t count;
};

static bool g_active = false;
static bool g_font_priority = false;
static struct rth_map g_speakers = {0};
static struct rth_map g_by_id = {0};
static struct rth_map g_by_text = {0};

static uint64_t fnv1a_64(const char *data, size_t len)
{
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < len; i++) {
		h ^= (uint8_t)data[i];
		h *= 1099511628211ULL;
	}
	return h ? h : 1ULL;
}

static void rth_map_free(struct rth_map *m)
{
	if (m->buckets) {
		for (size_t i = 0; i < m->capacity; i++) {
			free(m->buckets[i].key);
			free(m->buckets[i].val);
		}
		free(m->buckets);
	}
	m->buckets = NULL;
	m->capacity = 0;
	m->count = 0;
}

static bool rth_map_init(struct rth_map *m, size_t expected_count)
{
	m->buckets = NULL;
	m->capacity = 0;
	m->count = 0;
	if (expected_count == 0)
		return true;

	size_t cap = 16;
	size_t need = expected_count > (SIZE_MAX / 2) ? SIZE_MAX : expected_count * 2;
	while (cap < need) {
		if (cap > SIZE_MAX / 2)
			return false;
		cap *= 2;
	}
	m->buckets = calloc(cap, sizeof(struct rth_entry));
	if (!m->buckets)
		return false;
	m->capacity = cap;
	return true;
}

static bool rth_map_put(struct rth_map *m, const char *key, size_t key_len,
                        const char *val, size_t val_len)
{
	if (!m->buckets || m->capacity == 0)
		return false;

	uint64_t h = fnv1a_64(key, key_len);
	size_t mask = m->capacity - 1;
	size_t idx = (size_t)h & mask;

	for (size_t probe = 0; probe < m->capacity; probe++) {
		struct rth_entry *e = &m->buckets[idx];
		if (!e->key) {
			char *kcopy = malloc(key_len + 1);
			char *vcopy = malloc(val_len + 1);
			if (!kcopy || !vcopy) {
				free(kcopy);
				free(vcopy);
				return false;
			}
			if (key_len) memcpy(kcopy, key, key_len);
			kcopy[key_len] = '\0';
			if (val_len) memcpy(vcopy, val, val_len);
			vcopy[val_len] = '\0';
			e->key = kcopy;
			e->key_len = key_len;
			e->val = vcopy;
			e->val_len = val_len;
			e->hash = h;
			m->count++;
			return true;
		}
		if (e->hash == h && e->key_len == key_len &&
		    (key_len == 0 || memcmp(e->key, key, key_len) == 0)) {
			char *vcopy = malloc(val_len + 1);
			if (!vcopy)
				return false;
			if (val_len) memcpy(vcopy, val, val_len);
			vcopy[val_len] = '\0';
			free(e->val);
			e->val = vcopy;
			e->val_len = val_len;
			return true;
		}
		idx = (idx + 1) & mask;
	}
	return false;
}

static const struct rth_entry *rth_map_get(const struct rth_map *m, const char *key, size_t key_len)
{
	if (!m->buckets || m->count == 0 || !key)
		return NULL;

	uint64_t h = fnv1a_64(key, key_len);
	size_t mask = m->capacity - 1;
	size_t idx = (size_t)h & mask;

	for (size_t probe = 0; probe < m->capacity; probe++) {
		const struct rth_entry *e = &m->buckets[idx];
		if (!e->key)
			return NULL;
		if (e->hash == h && e->key_len == key_len &&
		    (key_len == 0 || memcmp(e->key, key, key_len) == 0)) {
			return e;
		}
		idx = (idx + 1) & mask;
	}
	return NULL;
}

bool retrom_text_hook_is_valid_utf8(const uint8_t *data, size_t len)
{
	size_t i = 0;
	while (i < len) {
		uint8_t b0 = data[i];
		if (b0 < 0x80u) {
			i += 1;
		} else if (b0 >= 0xC2u && b0 <= 0xDFu) {
			if (i + 1 >= len) return false;
			uint8_t b1 = data[i + 1];
			if ((b1 & 0xC0u) != 0x80u) return false;
			i += 2;
		} else if (b0 == 0xE0u) {
			if (i + 2 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2];
			if (b1 < 0xA0u || b1 > 0xBFu || (b2 & 0xC0u) != 0x80u) return false;
			i += 3;
		} else if ((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) {
			if (i + 2 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2];
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
			i += 3;
		} else if (b0 == 0xEDu) {
			if (i + 2 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2];
			if (b1 < 0x80u || b1 > 0x9Fu || (b2 & 0xC0u) != 0x80u) return false;
			i += 3;
		} else if (b0 == 0xF0u) {
			if (i + 3 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2], b3 = data[i + 3];
			if (b1 < 0x90u || b1 > 0xBFu || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u)
				return false;
			i += 4;
		} else if (b0 >= 0xF1u && b0 <= 0xF3u) {
			if (i + 3 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2], b3 = data[i + 3];
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u)
				return false;
			i += 4;
		} else if (b0 == 0xF4u) {
			if (i + 3 >= len) return false;
			uint8_t b1 = data[i + 1], b2 = data[i + 2], b3 = data[i + 3];
			if (b1 < 0x80u || b1 > 0x8Fu || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u)
				return false;
			i += 4;
		} else {
			return false;
		}
	}
	return true;
}

static bool parse_section(const uint8_t *data, size_t size, size_t *pos, struct rth_map *out)
{
	if (size - *pos < 4u)
		return false;
	uint32_t count = le_get32(data, *pos);
	*pos += 4u;
	if (count > RETROM_TEXT_HOOK_MAX_ENTRIES)
		return false;
	if ((size_t)count > (size - *pos) / 8u)
		return false;

	if (!rth_map_init(out, count))
		return false;

	for (uint32_t i = 0; i < count; i++) {
		if (size - *pos < 4u)
			return false;
		uint32_t key_len = le_get32(data, *pos);
		*pos += 4u;
		if (key_len > RETROM_TEXT_HOOK_MAX_STRING_BYTES || size - *pos < key_len)
			return false;
		const uint8_t *key_ptr = data + *pos;
		*pos += key_len;
		if (!retrom_text_hook_is_valid_utf8(key_ptr, key_len))
			return false;

		if (size - *pos < 4u)
			return false;
		uint32_t val_len = le_get32(data, *pos);
		*pos += 4u;
		if (val_len > RETROM_TEXT_HOOK_MAX_STRING_BYTES || size - *pos < val_len)
			return false;
		const uint8_t *val_ptr = data + *pos;
		*pos += val_len;
		if (!retrom_text_hook_is_valid_utf8(val_ptr, val_len))
			return false;

		if (key_len > 0) {
			if (!rth_map_put(out, (const char *)key_ptr, key_len,
			                 (const char *)val_ptr, val_len))
				return false;
		}
	}
	return true;
}

void retrom_text_hook_clear(void)
{
	g_active = false;
	g_font_priority = false;
	rth_map_free(&g_speakers);
	rth_map_free(&g_by_id);
	rth_map_free(&g_by_text);
}

bool retrom_text_hook_load_bytes(const uint8_t *data, size_t size)
{
	retrom_text_hook_clear();
	if (!data || size < 28u || size > RETROM_TEXT_HOOK_MAX_BYTES)
		return false;
	if (memcmp(data, RETROM_TEXT_HOOK_MAGIC, RETROM_TEXT_HOOK_MAGIC_LEN) != 0)
		return false;

	uint32_t version = le_get32(data, 8);
	uint32_t flags = le_get32(data, 12);
	if (version != RETROM_TEXT_HOOK_VERSION)
		return false;

	struct rth_map speakers = {0};
	struct rth_map by_id = {0};
	struct rth_map by_text = {0};
	size_t pos = 16u;

	if (!parse_section(data, size, &pos, &speakers) ||
	    !parse_section(data, size, &pos, &by_id) ||
	    !parse_section(data, size, &pos, &by_text) ||
	    pos != size) {
		rth_map_free(&speakers);
		rth_map_free(&by_id);
		rth_map_free(&by_text);
		return false;
	}

	g_speakers = speakers;
	g_by_id = by_id;
	g_by_text = by_text;
	g_font_priority = (flags & RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY) != 0u;
	g_active = g_font_priority || g_speakers.count > 0 || g_by_id.count > 0 || g_by_text.count > 0;
	return true;
}

bool retrom_text_hook_load_file(const char *path)
{
	if (!path || !path[0])
		return false;
	size_t size = 0;
	uint8_t *data = file_read(path, &size);
	if (!data)
		return false;
	bool ok = retrom_text_hook_load_bytes(data, size);
	free(data);
	return ok;
}

bool retrom_text_hook_is_active(void)
{
	return g_active;
}

bool retrom_text_hook_font_priority(void)
{
	return g_active && g_font_priority;
}

bool retrom_text_hook_has_mappings(void)
{
	return g_active && (g_speakers.count > 0 || g_by_text.count > 0 || g_by_id.count > 0);
}

size_t retrom_text_hook_speaker_count(void)
{
	return g_speakers.count;
}

size_t retrom_text_hook_by_id_count(void)
{
	return g_by_id.count;
}

size_t retrom_text_hook_by_text_count(void)
{
	return g_by_text.count;
}

const char *retrom_text_hook_lookup_by_id(const char *id, size_t id_len)
{
	if (!g_active || !id || id_len == 0)
		return NULL;
	const struct rth_entry *e = rth_map_get(&g_by_id, id, id_len);
	return (e && e->val_len > 0) ? e->val : NULL;
}

const char *retrom_text_hook_lookup_speaker(const char *utf8, size_t len)
{
	if (!g_active || !utf8 || len == 0)
		return NULL;
	const struct rth_entry *e = rth_map_get(&g_speakers, utf8, len);
	return (e && e->val_len > 0) ? e->val : NULL;
}

const char *retrom_text_hook_lookup_text_exact(const char *utf8, size_t len)
{
	if (!g_active || !utf8 || len == 0)
		return NULL;
	const struct rth_entry *e = rth_map_get(&g_by_text, utf8, len);
	return (e && e->val_len > 0) ? e->val : NULL;
}

static char *dup_slice(const char *s, size_t len)
{
	char *out = malloc(len + 1);
	if (!out)
		return NULL;
	if (len) memcpy(out, s, len);
	out[len] = '\0';
	return out;
}

static char *concat3(const char *a, size_t a_len, const char *b, size_t b_len,
                     const char *c, size_t c_len)
{
	size_t total = a_len + b_len + c_len;
	char *out = malloc(total + 1);
	if (!out)
		return NULL;
	char *p = out;
	if (a_len) { memcpy(p, a, a_len); p += a_len; }
	if (b_len) { memcpy(p, b, b_len); p += b_len; }
	if (c_len) { memcpy(p, c, c_len); p += c_len; }
	*p = '\0';
	return out;
}

static bool is_ascii_ws(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static void split_trim_ws(const char *s, size_t len,
                          size_t *core_start, size_t *core_len)
{
	size_t start = 0;
	while (start < len) {
		if (is_ascii_ws(s[start])) {
			start++;
		} else if (len - start >= UTF8_FW_SPACE_LEN &&
		           memcmp(s + start, UTF8_FW_SPACE, UTF8_FW_SPACE_LEN) == 0) {
			start += UTF8_FW_SPACE_LEN;
		} else {
			break;
		}
	}
	size_t end = len;
	while (end > start) {
		if (is_ascii_ws(s[end - 1])) {
			end--;
		} else if (end - start >= UTF8_FW_SPACE_LEN &&
		           memcmp(s + end - UTF8_FW_SPACE_LEN, UTF8_FW_SPACE, UTF8_FW_SPACE_LEN) == 0) {
			end -= UTF8_FW_SPACE_LEN;
		} else {
			break;
		}
	}
	*core_start = start;
	*core_len = end - start;
}

static bool unwrap_brackets(const char *s, size_t len,
                            const char *open_b, const char *close_b, size_t blen,
                            const char **inner, size_t *inner_len)
{
	if (len <= blen * 2)
		return false;
	if (memcmp(s, open_b, blen) != 0 || memcmp(s + len - blen, close_b, blen) != 0)
		return false;
	const char *cand = s + blen;
	size_t cand_len = len - blen * 2;
	if (cand_len == 0)
		return false;
	/* Reject nested/multiple bracket pairs inside the same span */
	for (size_t i = 0; i + blen <= cand_len; i++) {
		if (memcmp(cand + i, close_b, blen) == 0)
			return false;
	}
	*inner = cand;
	*inner_len = cand_len;
	return true;
}

static char *resolve_speaker_bare(const char *name, size_t len)
{
	if (len == 0)
		return NULL;
	const struct rth_entry *e = rth_map_get(&g_speakers, name, len);
	if (e && e->val_len > 0) {
		const char *inner = NULL;
		size_t inner_len = 0;
		if (unwrap_brackets(e->val, e->val_len, UTF8_LBRACKET, UTF8_RBRACKET,
		                    UTF8_BRACKET_LEN, &inner, &inner_len)) {
			return dup_slice(inner, inner_len);
		}
		return dup_slice(e->val, e->val_len);
	}
	/* Also try 【name】 key in speakers */
	char *wrapped = concat3(UTF8_LBRACKET, UTF8_BRACKET_LEN, name, len,
	                        UTF8_RBRACKET, UTF8_BRACKET_LEN);
	if (!wrapped)
		return NULL;
	e = rth_map_get(&g_speakers, wrapped, len + UTF8_BRACKET_LEN * 2);
	free(wrapped);
	if (e && e->val_len > 0) {
		const char *inner = NULL;
		size_t inner_len = 0;
		if (unwrap_brackets(e->val, e->val_len, UTF8_LBRACKET, UTF8_RBRACKET,
		                    UTF8_BRACKET_LEN, &inner, &inner_len)) {
			return dup_slice(inner, inner_len);
		}
		return dup_slice(e->val, e->val_len);
	}
	return NULL;
}

static char *resolve_exact_or_speaker(const char *s, size_t len)
{
	if (len == 0)
		return NULL;

	const struct rth_entry *e = rth_map_get(&g_by_text, s, len);
	if (e && e->val_len > 0)
		return dup_slice(e->val, e->val_len);

	e = rth_map_get(&g_speakers, s, len);
	if (e && e->val_len > 0)
		return dup_slice(e->val, e->val_len);

	const char *inner = NULL;
	size_t inner_len = 0;
	if (unwrap_brackets(s, len, UTF8_LBRACKET, UTF8_RBRACKET, UTF8_BRACKET_LEN,
	                    &inner, &inner_len)) {
		char *tr = resolve_speaker_bare(inner, inner_len);
		if (!tr) {
			e = rth_map_get(&g_by_text, inner, inner_len);
			if (e && e->val_len > 0)
				tr = dup_slice(e->val, e->val_len);
		}
		if (tr) {
			const char *chk = NULL;
			size_t chk_len = 0;
			size_t tr_len = strlen(tr);
			if (unwrap_brackets(tr, tr_len, UTF8_LBRACKET, UTF8_RBRACKET,
			                    UTF8_BRACKET_LEN, &chk, &chk_len)) {
				return tr;
			}
			char *wrapped = concat3(UTF8_LBRACKET, UTF8_BRACKET_LEN,
			                        tr, tr_len,
			                        UTF8_RBRACKET, UTF8_BRACKET_LEN);
			free(tr);
			return wrapped;
		}
	} else if (g_speakers.count > 0) {
		char *tr = resolve_speaker_bare(s, len);
		if (tr)
			return tr;
	}
	return NULL;
}

static char *resolve_with_ws_trim(const char *s, size_t len)
{
	char *exact = resolve_exact_or_speaker(s, len);
	if (exact)
		return exact;

	size_t cstart = 0, clen = 0;
	split_trim_ws(s, len, &cstart, &clen);
	if (clen == 0 || (cstart == 0 && clen == len))
		return NULL;

	char *tr = resolve_exact_or_speaker(s + cstart, clen);
	if (!tr)
		return NULL;

	size_t suffix_start = cstart + clen;
	char *out = concat3(s, cstart, tr, strlen(tr), s + suffix_start, len - suffix_start);
	free(tr);
	return out;
}

/*
 * Decompose inline speaker + dialogue patterns common across AI5WIN scripts:
 *   - 【speaker】body        (YU-NO, Doukyuusei, Doushuusei)
 *   - ［speaker］：body      (Isaku)
 *   - ［speaker］body
 */
static char *resolve_inline_speaker_body(const char *s, size_t len,
                                         const char *open_b, const char *close_b,
                                         size_t blen, bool allow_colon)
{
	if (len <= blen * 2 || memcmp(s, open_b, blen) != 0)
		return NULL;

	/* Find first closing bracket within reasonable speaker length (<= 120 bytes) */
	size_t max_search = len < blen + 120u ? len : blen + 120u;
	size_t close_pos = 0;
	for (size_t i = blen; i + blen <= max_search; i++) {
		if (memcmp(s + i, close_b, blen) == 0) {
			close_pos = i;
			break;
		}
	}
	if (close_pos <= blen)
		return NULL;

	const char *speaker = s + blen;
	size_t speaker_len = close_pos - blen;
	size_t delim_start = close_pos;
	size_t body_start = close_pos + blen;

	if (allow_colon) {
		if (len - body_start >= 3u && memcmp(s + body_start, UTF8_FW_COLON, 3u) == 0) {
			body_start += 3u;
		} else if (body_start < len && s[body_start] == ':') {
			body_start += 1u;
		}
	}
	if (body_start >= len)
		return NULL;

	const char *delim = s + delim_start;
	size_t delim_len = body_start - delim_start;
	const char *body = s + body_start;
	size_t body_len = len - body_start;

	char *tr_speaker = resolve_speaker_bare(speaker, speaker_len);
	char *tr_body = resolve_with_ws_trim(body, body_len);
	if (!tr_speaker && !tr_body)
		return NULL;

	const char *final_sp = tr_speaker ? tr_speaker : speaker;
	size_t final_sp_len = tr_speaker ? strlen(tr_speaker) : speaker_len;
	const char *final_bd = tr_body ? tr_body : body;
	size_t final_bd_len = tr_body ? strlen(tr_body) : body_len;

	size_t total = blen + final_sp_len + delim_len + final_bd_len;
	char *out = malloc(total + 1);
	if (out) {
		char *p = out;
		memcpy(p, open_b, blen); p += blen;
		memcpy(p, final_sp, final_sp_len); p += final_sp_len;
		memcpy(p, delim, delim_len); p += delim_len;
		memcpy(p, final_bd, final_bd_len); p += final_bd_len;
		*p = '\0';
	}
	free(tr_speaker);
	free(tr_body);
	return out;
}

static char *resolve_pipeline(const char *s, size_t len)
{
	char *tr = resolve_with_ws_trim(s, len);
	if (tr)
		return tr;

	size_t cstart = 0, clen = 0;
	split_trim_ws(s, len, &cstart, &clen);
	if (clen == 0)
		return NULL;

	const char *core = s + cstart;
	tr = resolve_inline_speaker_body(core, clen, UTF8_LBRACKET, UTF8_RBRACKET,
	                                 UTF8_BRACKET_LEN, false);
	if (!tr) {
		tr = resolve_inline_speaker_body(core, clen, UTF8_LSQUARE, UTF8_RSQUARE,
		                                 UTF8_BRACKET_LEN, true);
	}
	if (!tr)
		return NULL;

	if (cstart == 0 && clen == len)
		return tr;

	size_t suffix_start = cstart + clen;
	char *out = concat3(s, cstart, tr, strlen(tr), s + suffix_start, len - suffix_start);
	free(tr);
	return out;
}

char *retrom_text_hook_translate_utf8(const char *utf8)
{
	if (!g_active || !utf8 || !utf8[0])
		return NULL;
	if (g_by_text.count == 0 && g_speakers.count == 0)
		return NULL;

	size_t len = strlen(utf8);
	char *tr = resolve_pipeline(utf8, len);
	if (tr)
		return tr;

	/* Normalize \r\n / \r -> \n if present */
	if (memchr(utf8, '\r', len) != NULL) {
		char *norm = malloc(len + 1);
		if (norm) {
			size_t out_i = 0;
			for (size_t i = 0; i < len; i++) {
				if (utf8[i] == '\r') {
					if (i + 1 < len && utf8[i + 1] == '\n')
						continue;
					norm[out_i++] = '\n';
				} else {
					norm[out_i++] = utf8[i];
				}
			}
			norm[out_i] = '\0';
			tr = resolve_pipeline(norm, out_i);
			free(norm);
			if (tr)
				return tr;
		}
	}

	/* Shuusaku inline newline marker '％' (U+FF05) -> '\n' lookup fallback */
	if (len >= 3u && strstr(utf8, UTF8_FW_PERCENT) != NULL) {
		char *norm = malloc(len + 1);
		if (norm) {
			size_t out_i = 0;
			for (size_t i = 0; i < len; ) {
				if (i + 3u <= len && memcmp(utf8 + i, UTF8_FW_PERCENT, 3u) == 0) {
					norm[out_i++] = '\n';
					i += 3u;
				} else {
					norm[out_i++] = utf8[i++];
				}
			}
			norm[out_i] = '\0';
			tr = resolve_pipeline(norm, out_i);
			free(norm);
			if (tr)
				return tr;
		}
	}

	return NULL;
}

char *retrom_text_hook_translate_encoded(const char *encoded_text)
{
	if (!g_active || !encoded_text || !encoded_text[0])
		return NULL;
	if (g_by_text.count == 0 && g_speakers.count == 0)
		return NULL;

	string utf8 = ai5_text_to_utf8(encoded_text, strlen(encoded_text));
	if (!utf8)
		return NULL;
	char *tr = retrom_text_hook_translate_utf8(utf8);
	string_free(utf8);
	return tr;
}

size_t retrom_text_hook_utf8_display_cells(const char *utf8)
{
	if (!utf8)
		return 0;
	size_t cells = 0;
	const char *p = utf8;
	while (*p) {
		uint32_t cp = 0;
		const char *next = ai5_utf8_next_cp(p, &cp);
		if (next <= p)
			break;
		p = next;
		if (cp == '\r' || cp == '\n')
			continue;
		cells += ai5_unicode_is_zenkaku(cp) ? 2u : 1u;
	}
	return cells;
}
