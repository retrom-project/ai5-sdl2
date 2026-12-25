/* Synthetic C regression tests for:
 * 1. Generic 131072-byte BMP codepage substitution table (UIF character_substitution)
 *    in src/retrom_encoding.c (validation, char2unicode, to_utf8, from_utf8_zenkaku,
 *    opener/closer, GBK auto-detect bypass).
 * 2. INI discovery ([CONFIG], [Common], [Common]/[ARC]), structural game detection,
 *    and fail-fast unsupported engine/game diagnostics in src/main.c + src/ini.c +
 *    subprojects/libai5/src/arc/open.c.
 */

#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"
#include "nulib/string.h"
#include "ai5/arc.h"
#include "ai5/game.h"
#include "ai5/mes.h"

#include "retrom_encoding.h"

/* Extra SDL controller button constants needed by src/main.c when using stub_sdl/SDL.h */
#define SDL_CONTROLLER_BUTTON_A 0
#define SDL_CONTROLLER_BUTTON_B 1
#define SDL_CONTROLLER_BUTTON_X 2
#define SDL_CONTROLLER_BUTTON_Y 3
#define SDL_CONTROLLER_BUTTON_GUIDE 5
#define SDL_CONTROLLER_BUTTON_LEFTSTICK 7
#define SDL_CONTROLLER_BUTTON_RIGHTSTICK 8
#define SDL_CONTROLLER_BUTTON_LEFTSHOULDER 9
#define SDL_CONTROLLER_BUTTON_RIGHTSHOULDER 10
#define SDL_CONTROLLER_BUTTON_DPAD_UP 11
#define SDL_CONTROLLER_BUTTON_DPAD_DOWN 12
#define SDL_CONTROLLER_BUTTON_DPAD_LEFT 13
#define SDL_CONTROLLER_BUTTON_DPAD_RIGHT 14
#define SDL_CONTROLLER_BUTTON_MISC1 15
#define SDL_CONTROLLER_BUTTON_PADDLE1 16
#define SDL_CONTROLLER_BUTTON_PADDLE2 17
#define SDL_CONTROLLER_BUTTON_PADDLE3 18
#define SDL_CONTROLLER_BUTTON_PADDLE4 19
#define SDL_CONTROLLER_BUTTON_TOUCHPAD 20

/* ---- Error interception ---- */
static jmp_buf g_err_jmp;
static bool g_expect_err = false;
static char g_last_err[512];

bool sys_silent = true;
void (*sys_error_handler)(const char *msg) = NULL;

_Noreturn void sys_verror(const char *fmt, va_list ap)
{
	vsnprintf(g_last_err, sizeof(g_last_err), fmt, ap);
	if (g_expect_err)
		longjmp(g_err_jmp, 1);
	fprintf(stderr, "UNEXPECTED ERROR: %s\n", g_last_err);
	abort();
}

_Noreturn void sys_error(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sys_verror(fmt, ap);
}

void sys_vwarning(const char *fmt, va_list ap) { (void)fmt; (void)ap; }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_vmessage(const char *fmt, va_list ap) { (void)fmt; (void)ap; }
void sys_message(const char *fmt, ...) { (void)fmt; }
_Noreturn void sys_exit(int code)
{
	if (g_expect_err)
		longjmp(g_err_jmp, 1);
	exit(code);
}

void *_xmalloc(size_t size, const char *func)
{
	(void)func;
	void *p = malloc(size ? size : 1);
	assert(p != NULL);
	return p;
}
void *_xcalloc(size_t nmemb, size_t size, const char *func)
{
	(void)func;
	void *p = calloc(nmemb ? nmemb : 1, size ? size : 1);
	assert(p != NULL);
	return p;
}
void *_xrealloc(void *ptr, size_t size, const char *func)
{
	(void)func;
	void *p = realloc(ptr, size ? size : 1);
	assert(p != NULL);
	return p;
}
char *_xstrdup(const char *in, const char *func)
{
	(void)func;
	char *p = strdup(in);
	assert(p != NULL);
	return p;
}

/* ---- Stubs for symbols referenced by src/main.c ---- */
#include "asset.h"
#include "game.h"
#include "input.h"

struct game *game = NULL;
struct game game_ai_shimai = { .id = GAME_AI_SHIMAI };
struct game game_isaku = { .id = GAME_ISAKU };
struct game game_shuusaku = { .id = GAME_SHUUSAKU };
struct game game_shangrlia = { .id = GAME_SHANGRLIA };
struct game game_beyond = { .id = GAME_BEYOND };
struct game game_kakyuusei = { .id = GAME_KAKYUUSEI };
struct game game_doukyuusei = { .id = GAME_DOUKYUUSEI };
struct game game_doukyuusei2 = { .id = GAME_DOUKYUUSEI2 };
struct game game_yuno = { .id = GAME_YUNO };

bool debug_on_error = false;
bool debug_on_F12 = false;
void dbg_repl(void) {}

void asset_init(void) {}
struct archive *asset_get_archive(enum asset_type t) { (void)t; return NULL; }
void audio_init(void) {}
void cursor_init(const char *exe_path) { (void)exe_path; }
void gfx_init(const char *name) { (void)name; }
void gfx_set_icon(void) {}
void gfx_text_set_cjk_fallback(const char *path) { (void)path; }
void gfx_text_init(const char *font_path, int face) { (void)font_path; (void)face; }
void input_init(void) {}
enum input_event_type parse_input_event_type(const char *str) { (void)str; return 0; }
void map_controller_button(int button, enum input_event_type ev) { (void)button; (void)ev; }
void savedata_set_dir(const char *dir) { (void)dir; }
void vm_init(void) {}
void vm_load_mes(char *name) { (void)name; }
void mes_qname_free(mes_qname qname) { (void)qname; }

/* Include production src/main.c with main renamed so we test the exact helpers. */
#define main ai5_real_main
#include "../src/main.c"
#undef main

/* ---- Helper: write a valid typical XOR AI5WIN .arc archive ---- */
static void write_synthetic_arc(const char *path, const char *const *names, unsigned count)
{
	/* arc_get_metadata reads 0x318 bytes upfront and checks off_next2 + size_next2 < arc_size */
	assert(count >= 3);
	const unsigned nlen = 20;
	const uint8_t nkey = 0x55;
	const uint32_t okey = 0x12345678u;
	const uint32_t skey = 0x87654321u;
	const uint32_t data_start = 4 + count * (nlen + 8);
	const uint32_t item_sz = 300;

	FILE *fp = fopen(path, "wb");
	assert(fp != NULL);
	uint8_t hdr[4];
	le_put32(hdr, 0, count);
	assert(fwrite(hdr, 4, 1, fp) == 1);

	for (unsigned i = 0; i < count; i++) {
		uint8_t ent[28];
		memset(ent, nkey, nlen);
		size_t l = strlen(names[i]);
		assert(l < nlen);
		for (size_t j = 0; j < l; j++) {
			ent[j] = (uint8_t)names[i][j] ^ nkey;
		}
		le_put32(ent, nlen, item_sz ^ skey);
		le_put32(ent, nlen + 4, (data_start + i * item_sz) ^ okey);
		assert(fwrite(ent, sizeof(ent), 1, fp) == 1);
	}
	uint8_t payload[300] = {0};
	for (unsigned i = 0; i < count; i++) {
		assert(fwrite(payload, sizeof(payload), 1, fp) == 1);
	}
	/* Trailing padding byte so off_next2 + size_next2 < arc_size holds for 3-entry archives */
	uint8_t pad = 0;
	assert(fwrite(&pad, 1, 1, fp) == 1);
	fclose(fp);
}

static void write_text_file(const char *path, const char *content)
{
	FILE *fp = fopen(path, "wb");
	assert(fp != NULL);
	assert(fwrite(content, 1, strlen(content), fp) == strlen(content));
	fclose(fp);
}

static void reset_config_state(void)
{
	memset(&config, 0, sizeof(config));
	config.mes.mes_type = 1;
	config.font_face = -1;
	cfg_has_itemwin = false;
	cfg_has_shuusaku_env = false;
	ai5_target_game = -1;
	game = NULL;
	yuno_eng = false;
}

static uint8_t *make_valid_codepage(void)
{
	uint8_t *buf = calloc(1, AI5_TEXT_CODEPAGE_BYTES);
	assert(buf != NULL);
	for (unsigned i = 0; i < 128; i++) {
		le_put16(buf, i * 2, (uint16_t)i);
	}
	/* Standard SJIS punctuation + UIF surrogate kanji substitutions:
	 * 0x8175 ('「') -> U+300C, 0x8176 ('」') -> U+300D
	 * 0x889F ('亜') -> U+8FD9 ('这'), 0x88A0 ('唖') -> U+6837 ('样')
	 * 0x8141 ('、') -> U+3001
	 */
	le_put16(buf, 0x8175 * 2, 0x300C);
	le_put16(buf, 0x8176 * 2, 0x300D);
	le_put16(buf, 0x8141 * 2, 0x3001);
	le_put16(buf, 0x889F * 2, 0x8FD9); /* 这 */
	le_put16(buf, 0x88A0 * 2, 0x6837); /* 样 */
	/* Halfwidth katakana single-byte entry 0xB1 -> U+FF71 ('ｱ') */
	le_put16(buf, 0x00B1 * 2, 0xFF71);
	return buf;
}

static void test_codepage_validation_and_decoding(void)
{
	ai5_text_clear_codepage();
	ai5_text_set_encoding("auto");
	assert(!ai5_text_has_codepage());

	uint8_t *cp = make_valid_codepage();

	/* Reject wrong size */
	assert(!ai5_text_load_codepage_bytes(cp, AI5_TEXT_CODEPAGE_BYTES - 2));
	assert(!ai5_text_has_codepage());

	/* Reject non-identity ASCII */
	le_put16(cp, 'A' * 2, 'B');
	assert(!ai5_text_load_codepage_bytes(cp, AI5_TEXT_CODEPAGE_BYTES));
	assert(!ai5_text_has_codepage());
	le_put16(cp, 'A' * 2, 'A');

	/* Reject UTF-16 surrogate */
	le_put16(cp, 0x88A1 * 2, 0xD800);
	assert(!ai5_text_load_codepage_bytes(cp, AI5_TEXT_CODEPAGE_BYTES));
	assert(!ai5_text_has_codepage());
	le_put16(cp, 0x88A1 * 2, 0);

	/* Load valid table */
	assert(ai5_text_load_codepage_bytes(cp, AI5_TEXT_CODEPAGE_BYTES));
	assert(ai5_text_has_codepage());

	/* Decode substituted SJIS bytes -> Chinese UTF-8 */
	const char sample[] = "\x81\x75\x88\x9F\x88\xA0\x81\x76";
	int ch = 0;
	const char *p = ai5_text_char2unicode(sample, &ch);
	assert(ch == 0x300C && p == sample + 2);
	p = ai5_text_char2unicode(p, &ch);
	assert(ch == 0x8FD9 && p == sample + 4);
	p = ai5_text_char2unicode(p, &ch);
	assert(ch == 0x6837 && p == sample + 6);
	p = ai5_text_char2unicode(p, &ch);
	assert(ch == 0x300D && p == sample + 8);

	/* Opener & closer detection via decoded Unicode */
	assert(ai5_text_is_opener("\x81\x75"));
	assert(!ai5_text_is_opener("\x88\x9F"));
	assert(ai5_text_is_closer("\x81\x76"));
	assert(ai5_text_is_closer("\x81\x41"));

	/* Full UTF-8 conversion */
	string utf8 = ai5_text_to_utf8(sample, strlen(sample));
	assert(strcmp(utf8, "「这样」") == 0);
	string_free(utf8);

	/* Reverse encoding UTF-8 -> substituted zenkaku bytes */
	uint8_t enc[16] = {0};
	size_t nchars = ai5_text_from_utf8_zenkaku("这样", enc, 4);
	assert(nchars == 2);
	assert(enc[0] == 0x88 && enc[1] == 0x9F && enc[2] == 0x88 && enc[3] == 0xA0);

	/* Single-byte high char mapping */
	const char hw[] = "\xB1";
	p = ai5_text_char2unicode(hw, &ch);
	assert(ch == 0xFF71 && p == hw + 1);

	/* Auto-detect must NOT switch to GBK while codepage is active */
	const uint8_t gbk_heavy[] = {
		0xB0, 0xA1, 0xB0, 0xA2, 0xB0, 0xA3, 0xB0, 0xA4, 0xB0, 0xA5, 0xB0, 0xA6, 0x00,
		0xB1, 0xA1, 0xB1, 0xA2, 0xB1, 0xA3, 0xB1, 0xA4, 0xB1, 0xA5, 0xB1, 0xA6, 0x00,
	};
	ai5_text_detect_from_bytes(gbk_heavy, sizeof(gbk_heavy));
	assert(!ai5_text_is_gbk());

	/* After clearing codepage, GBK auto-detect works normally */
	ai5_text_clear_codepage();
	ai5_text_detect_from_bytes(gbk_heavy, sizeof(gbk_heavy));
	assert(ai5_text_is_gbk());

	free(cp);
}

static void test_ini_and_game_detection(const char *root)
{
	char orig_cwd[PATH_MAX];
	assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);

	/* 1. [Common] without [ARC] (愛のカタチ layout): must find AI5WIN.INI and fail fast on .GCC/.LIB */
	char dir1[PATH_MAX];
	snprintf(dir1, sizeof(dir1), "%s/ainokatachi", root);
	assert(mkdir(dir1, 0755) == 0);
	assert(chdir(dir1) == 0);
	write_text_file("AI5WIN.INI", "[Common]\r\nStartMes=start.mes\r\n[FILE]\r\nStdCDDrive=NOCDDRV\r\n");
	const char *gcc_files[] = { "BLACK.GCC", "CAT00.GCC", "CAT01.GCC" };
	const char *lib_files[] = { "START.MES", "LIBLARY.LIB", "MAIN.MES" };
	write_synthetic_arc("bg.arc", gcc_files, 3);
	write_synthetic_arc("mes.arc", lib_files, 3);

	reset_config_state();
	char *ini = discover_game_ini();
	assert(ini != NULL && strcasecmp(ini, "AI5WIN.INI") == 0);
	assert(ini_parse(ini, cfg_handler, &config) >= 0);
	if (!config.title) config.title = string_new("");
	assert(config.start_mes && strcmp(config.start_mes, "start.mes") == 0);
	assert(!set_game_from_config());
	g_expect_err = true;
	g_last_err[0] = '\0';
	if (setjmp(g_err_jmp) == 0) {
		detect_game_structurally(ini);
		assert(false && "expected unsupported .GCC/.LIB error");
	}
	g_expect_err = false;
	assert(strstr(g_last_err, "Unsupported AI5WIN (.GCC/.LIB)") != NULL);
	free(ini);

	/* 2. [Common]/[ARC] with ArcBgName=gcc.Arc (らいむいろ流奇譚X / 花と蛇 layout) */
	char dir2[PATH_MAX];
	snprintf(dir2, sizeof(dir2), "%s/hanahebi", root);
	assert(mkdir(dir2, 0755) == 0);
	assert(chdir(dir2) == 0);
	write_text_file("AI5WIN.INI",
		"[Common]\r\nStartMes=start.mes\r\nMesType=1\r\nDataType=1\r\nBgType=1\r\n"
		"[ARC]\r\nIsArcMes=1\r\nArcMesName=Mes.Arc\r\nIsArcBg=1\r\nArcBgName=gcc.Arc\r\n");
	write_text_file("ID.ini", "[CDINFO]\r\nIDNO=4\r\nNAME=test\r\n");
	write_synthetic_arc("gcc.arc", gcc_files, 3);
	write_synthetic_arc("mes.arc", lib_files, 3);

	reset_config_state();
	ini = discover_game_ini();
	assert(ini != NULL && strcasecmp(ini, "AI5WIN.INI") == 0);
	assert(ini_parse(ini, cfg_handler, &config) >= 0);
	assert(config.file.bg.name && strcasecmp(config.file.bg.name, "gcc.Arc") == 0);
	g_expect_err = true;
	g_last_err[0] = '\0';
	if (setjmp(g_err_jmp) == 0) {
		detect_game_structurally(ini);
		assert(false && "expected unsupported .GCC/.LIB error");
	}
	g_expect_err = false;
	assert(strstr(g_last_err, "Unsupported AI5WIN (.GCC/.LIB)") != NULL);
	free(ini);

	/* 3. Yukinojou (あしたの雪之丞): TITLE matches unsupported GAME_YUKINOJOU, AND structural
	 * .G24 + FONT01.TBL must NOT misclassify as aishimai! */
	char dir3[PATH_MAX];
	snprintf(dir3, sizeof(dir3), "%s/yukinojou", root);
	assert(mkdir(dir3, 0755) == 0);
	assert(chdir(dir3) == 0);
	/* SJIS bytes for あしたの雪之丞: 82A0 82B5 82BD 82CC 90E1 9456 8FE5 */
	write_text_file("Ai5win.ini",
		"[CONFIG]\r\nTITLE=\x82\xa0\x82\xb5\x82\xbd\x82\xcc\x90\xe1\x94\x56\x8f\xe5\r\n"
		"STARTMES=start.mes\r\n[FILE]\r\nARCBGNAME=BG.ARC\r\nARCDATANAME=DATA.ARC\r\n");
	const char *g24_files[] = { "00.G24", "01.G24", "02.G24" };
	const char *yuki_data[] = { "FONT01.TBL", "FONT01.FNT", "FONT01.MSK" };
	write_synthetic_arc("Bg.arc", g24_files, 3);
	write_synthetic_arc("Data.arc", yuki_data, 3);

	reset_config_state();
	ini = discover_game_ini();
	assert(ini != NULL && strcasecmp(ini, "Ai5win.ini") == 0);
	assert(ini_parse(ini, cfg_handler, &config) >= 0);
	g_expect_err = true;
	g_last_err[0] = '\0';
	if (setjmp(g_err_jmp) == 0) {
		set_game_from_config();
		assert(false && "expected unsupported yukinojou error");
	}
	g_expect_err = false;
	assert(strstr(g_last_err, "yukinojou") != NULL);

	/* Also verify structural detection rejects .G24 + FONT01.TBL when TITLE is localized */
	g_expect_err = true;
	g_last_err[0] = '\0';
	if (setjmp(g_err_jmp) == 0) {
		detect_game_structurally(ini);
		assert(false && "expected unsupported .G24/.G32 error");
	}
	g_expect_err = false;
	assert(strstr(g_last_err, "Unsupported AI5WIN (.G24/.G32)") != NULL);
	free(ini);

	/* 4. Classic Aishimai (.G24 + FONT.TBL): must STILL structurally detect aishimai! */
	char dir4[PATH_MAX];
	snprintf(dir4, sizeof(dir4), "%s/aishimai", root);
	assert(mkdir(dir4, 0755) == 0);
	assert(chdir(dir4) == 0);
	write_text_file("AI5WIN.INI",
		"[CONFIG]\r\nTITLE=LocalizedTitle\r\nSTARTMES=start.mes\r\n"
		"[FILE]\r\nARCBGNAME=BG.ARC\r\nARCDATANAME=DATA.ARC\r\n");
	const char *aishimai_data[] = { "FONT.TBL", "FONT.FNT", "FONT.MSK" };
	write_synthetic_arc("BG.ARC", g24_files, 3);
	write_synthetic_arc("DATA.ARC", aishimai_data, 3);

	reset_config_state();
	ini = discover_game_ini();
	assert(ini != NULL);
	assert(ini_parse(ini, cfg_handler, &config) >= 0);
	assert(!set_game_from_config());
	assert(detect_game_structurally(ini));
	assert(ai5_target_game == GAME_AI_SHIMAI);
	free(ini);

	/* 5. Non-AI5WIN mahjong.ini must NOT match discover_game_ini() */
	char dir5[PATH_MAX];
	snprintf(dir5, sizeof(dir5), "%s/mahjong", root);
	assert(mkdir(dir5, 0755) == 0);
	assert(chdir(dir5) == 0);
	write_text_file("mahjong.ini", "[SYSTEM]\r\nCPUID=1\r\n[LIMEMJ]\r\nFACEWN0=1\r\n");
	reset_config_state();
	assert(discover_game_ini() == NULL);

	assert(chdir(orig_cwd) == 0);
}

int main(int argc, char **argv)
{
	assert(argc >= 2 && argv[1] && argv[1][0] != '\0');
	test_codepage_validation_and_decoding();
	test_ini_and_game_detection(argv[1]);
	puts("ALL AI5WIN RETROM ENCODING & DETECTION TESTS PASSED");
	return 0;
}
