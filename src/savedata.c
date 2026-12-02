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

#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"

#include "game.h"
#include "memory.h"
#include "savedata.h"
#include "vm.h"
#ifdef __EMSCRIPTEN__
#include "retrom_wasmfs.h"
#endif

static char *custom_save_dir = NULL;

void savedata_set_dir(const char *dir)
{
	free(custom_save_dir);
	custom_save_dir = (dir && *dir) ? xstrdup(dir) : NULL;
}

static const char *get_save_dir(void)
{
	if (custom_save_dir)
		return custom_save_dir;
#ifdef __EMSCRIPTEN__
	return "/save";
#else
	return NULL;
#endif
}

static void build_save_path(char *out, size_t cap, const char *dir, const char *save_name)
{
	char lowered[256];
	size_t i = 0;
	for (; save_name[i] && i + 1 < sizeof(lowered); i++) {
		unsigned char c = (unsigned char)save_name[i];
		lowered[i] = (char)((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c);
	}
	lowered[i] = '\0';
	snprintf(out, cap, "%s/%s", dir, lowered);
}

static void close_save(FILE *f)
{
	if (fclose(f))
		WARNING("fclose: %s", strerror(errno));
}

// XXX: Save files should be shipped with the game, but if not we create them.
static void create_save(const char *path)
{
	FILE *f = file_open_utf8(path, "wb");
	if (!f) {
		WARNING("fopen: %s", strerror(errno));
		return;
	}
	uint8_t buf[MEMORY_MEM16_MAX_SIZE];
	memset(buf, 0, game->mem16_size);
	if (fwrite(buf, game->mem16_size, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
	close_save(f);
}

static bool copy_baseline_save(const char *src_path, const char *dst_path)
{
	FILE *in = file_open_utf8(src_path, "rb");
	if (!in)
		return false;
	FILE *out = file_open_utf8(dst_path, "wb");
	if (!out) {
		fclose(in);
		return false;
	}
	uint8_t buf[MEMORY_MEM16_MAX_SIZE];
	size_t n = fread(buf, 1, sizeof(buf), in);
	if (n < game->mem16_size) {
		memset(buf + n, 0, game->mem16_size - n);
		n = game->mem16_size;
	}
	bool ok = fwrite(buf, 1, n, out) == n;
	fclose(in);
	close_save(out);
	return ok;
}

static FILE *open_save(const char *save_name, const char *mode)
{
	const char *dir = get_save_dir();
	if (dir) {
		char save_path[1024];
		build_save_path(save_path, sizeof(save_path), dir, save_name);
		bool is_read_only = (mode[0] == 'r' && mode[1] != '+');
		if (is_read_only) {
			FILE *f = file_open_utf8(save_path, "rb");
			if (f)
				return f;
			char *game_path = path_get_icase(save_name);
			if (!game_path)
				return NULL;
			f = file_open_utf8(game_path, "rb");
			free(game_path);
			return f;
		}
		if (!file_exists(save_path)) {
			char *game_path = path_get_icase(save_name);
			if (game_path) {
				if (!copy_baseline_save(game_path, save_path)) {
					create_save(save_path);
				}
				free(game_path);
			} else {
				create_save(save_path);
			}
		}
		return file_open_utf8(save_path, mode);
	}

	char *path = path_get_icase(save_name);
	if (!path) {
		create_save(save_name);
		path = strdup(save_name);
		WARNING("Save file \"%s\" doesn't exist", save_name);
	}
	FILE *f = file_open_utf8(path, mode);
	free(path);
	return f;
}

void savedata_read(const char *save_name, uint8_t *buf, uint32_t off, size_t size)
{
	FILE *f = open_save(save_name, "rb");
	if (!f) {
		memset(buf + off, 0, size);
		return;
	}
	if (off && fseek(f, off, SEEK_SET) < 0)
		WARNING("fseek: %s", strerror(errno));
	if (fread(buf + off, size, 1, f) != 1)
		memset(buf + off, 0, size);
	close_save(f);
}

void savedata_write(const char *save_name, const uint8_t *buf, uint32_t off, size_t size)
{
	// XXX: we open r+b (O_RDWR) because it's the only write mode that doesn't
	//      truncate or append
	FILE *f = open_save(save_name, "r+b");
	if (!f) {
		WARNING("Failed to open save file \"%s\": %s", save_name, strerror(errno));
		return;
	}
	if (off && fseek(f, off, SEEK_SET) < 0)
		WARNING("fseek: %s", strerror(errno));
	if (fwrite(buf + off, size, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
	close_save(f);
#ifdef __EMSCRIPTEN__
	retrom_save_flush_all();
#endif
}

void savedata_resume_load(const char *save_name)
{
	savedata_read(save_name, memory_raw, 0, game->mem16_size);
	game->mem_restore();
	vm_load_mes(mem_mes_name());
	vm_flag_on(FLAG_RETURN);
}

void savedata_resume_save(const char *save_name)
{
	savedata_write(save_name, memory_raw, 0, game->mem16_size);
}

void savedata_load(const char *save_name, unsigned start)
{
	// load except mes name
	savedata_read(save_name, memory_raw, start, game->mem16_size - start);
	game->mem_restore();
}

void savedata_save(const char *save_name, unsigned start)
{
	// save except mes name
	savedata_write(save_name, memory_raw, start, game->mem16_size - start);
}

void savedata_load_var4(const char *save_name)
{
	savedata_read(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
}

void savedata_load_var4_restore(const char *save_name)
{
	savedata_read(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
	game->mem_restore();
}

void savedata_save_var4(const char *save_name)
{
	savedata_write(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
}

void savedata_save_union_var4(const char *save_name)
{
	uint8_t buf[MEMORY_VAR4_MAX_SIZE];
	const size_t var4_off = memory_ptr.var4 - memory_raw;
	FILE *f = open_save(save_name, "r+b");
	if (!f) {
		WARNING("Failed to open save file \"%s\": %s", save_name, strerror(errno));
		return;
	}
	if (fseek(f, var4_off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		goto end;
	}
	if (fread(buf, game->var4_size, 1, f) != 1) {
		WARNING("fread: %s", strerror(errno));
		goto end;
	}

	uint8_t *var4 = memory_ptr.var4;
	for (unsigned i = 0; i < game->var4_size; i++) {
		buf[i] |= var4[i];
	}

	if (fseek(f, var4_off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		goto end;
	}
	if (fwrite(buf, game->var4_size, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
end:
	close_save(f);
#ifdef __EMSCRIPTEN__
	retrom_save_flush_all();
#endif
}

void savedata_load_var4_slice(const char *save_name, unsigned from, unsigned to)
{
	if (from > to)
		return;
	savedata_read(save_name, memory_raw, (memory_ptr.var4 - memory_raw) + from,
			(to + 1) - from);
}

void savedata_save_var4_slice(const char *save_name, unsigned from, unsigned to)
{
	if (from > to)
		return;
	savedata_write(save_name, memory_raw, (memory_ptr.var4 - memory_raw) + from,
			(to + 1) - from);
}

void savedata_copy(const char *src_save, const char *dst_save)
{
	uint8_t buf[MEMORY_MEM16_MAX_SIZE];
	savedata_read(src_save, buf, 0, game->mem16_size);
	savedata_write(dst_save, buf, 0, game->mem16_size);
}

void savedata_set_mes_name(const char *save_name, const char *mes_name)
{
	savedata_write(save_name, (const uint8_t*)mes_name, 0, strlen(mes_name) + 1);
}

void savedata_load_variables(const char *save_name, const char *vars)
{
	unsigned var16_off = memory_ptr.var16 - memory_raw;
	uint8_t save[MEMORY_MEM16_MAX_SIZE];
	savedata_read(save_name, save, var16_off, 26 * 2);

	for (const char *str = vars; *str; str++) {
		if (*str < 'A' || *str > 'Z') {
			WARNING("Invalid variable name: %c", *str);
			return;
		}
		unsigned varno = *str - 'A';
		mem_set_var16(varno, le_get16(save, var16_off + varno * 2));
	}
}
