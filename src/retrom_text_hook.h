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

#ifndef AI5_RETROM_TEXT_HOOK_H
#define AI5_RETROM_TEXT_HOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RETROM_TEXT_HOOK_MAGIC "RTXTTHK1"
#define RETROM_TEXT_HOOK_MAGIC_LEN 8u
#define RETROM_TEXT_HOOK_VERSION 1u
#define RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY (1u << 0)

#define RETROM_TEXT_HOOK_MAX_BYTES (64u * 1024u * 1024u)
#define RETROM_TEXT_HOOK_MAX_ENTRIES 2000000u
#define RETROM_TEXT_HOOK_MAX_STRING_BYTES 1048576u

bool retrom_text_hook_is_valid_utf8(const uint8_t *data, size_t len);

bool retrom_text_hook_load_bytes(const uint8_t *data, size_t size);
bool retrom_text_hook_load_file(const char *path);
void retrom_text_hook_clear(void);

bool retrom_text_hook_is_active(void);
bool retrom_text_hook_font_priority(void);
bool retrom_text_hook_has_mappings(void);

size_t retrom_text_hook_speaker_count(void);
size_t retrom_text_hook_by_id_count(void);
size_t retrom_text_hook_by_text_count(void);

/* Exact lookups returning internal NUL-terminated UTF-8 values (NULL if absent). */
const char *retrom_text_hook_lookup_by_id(const char *id, size_t id_len);
const char *retrom_text_hook_lookup_speaker(const char *utf8, size_t len);
const char *retrom_text_hook_lookup_text_exact(const char *utf8, size_t len);

/* Normalized lookups returning newly malloc()'d UTF-8 strings (NULL if no match). */
char *retrom_text_hook_translate_utf8(const char *utf8);
char *retrom_text_hook_translate_encoded(const char *encoded_text);

/* Shift-JIS-equivalent cell width (2 per wide/CJK char, 1 per ASCII/halfwidth) for FLAG_STRLEN. */
size_t retrom_text_hook_utf8_display_cells(const char *utf8);

#ifdef __cplusplus
}
#endif

#endif /* AI5_RETROM_TEXT_HOOK_H */
