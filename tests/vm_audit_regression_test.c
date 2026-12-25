/* Synthetic asset-free regression tests for AI5WIN bytecode/VM audit fixes.
 * Links real production units (vm.c, classics.c, anim.c, audio.c, menu.c,
 * yuno.c, doukyuusei.c, isaku.c, libai5 anim.c) against lightweight test mocks.
 */

#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nulib.h"
#include "nulib/little_endian.h"
#include "ai5/anim.h"
#include "ai5/arc.h"
#include "ai5/cg.h"
#include "ai5/game.h"

#include "a6_nav.h"
#include "ai5.h"
#include "anim.h"
#include "asset.h"
#include "audio.h"
#include "backlog.h"
#include "char.h"
#include "classics.h"
#include "cursor.h"
#include "debug.h"
#include "dungeon.h"
#include "game.h"
#include "gfx.h"
#include "gfx_private.h"
#include "input.h"
#include "map.h"
#include "memory.h"
#include "menu.h"
#include "mixer.h"
#include "movie.h"
#include "popup_menu.h"
#include "retrom_encoding.h"
#include "savedata.h"
#include "sys.h"
#include "texthook.h"
#include "vm.h"
#include "vm_private.h"
#include "../src/isaku/isaku.h"

/* ---- Error/warning interception ---- */
static jmp_buf g_err_jmp;
static bool g_expect_err = false;
static char g_last_err[512];
static int g_warning_count = 0;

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

void sys_vwarning(const char *fmt, va_list ap)
{
	(void)fmt; (void)ap;
	g_warning_count++;
}

void sys_warning(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sys_vwarning(fmt, ap);
	va_end(ap);
}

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

char *_xstrdup(const char *s, const char *func)
{
	(void)func;
	size_t n = strlen(s) + 1;
	char *p = malloc(n);
	assert(p != NULL);
	memcpy(p, s, n);
	return p;
}

/* ---- Global state & mock instrumentation ---- */
struct config config = {0};
struct gfx gfx = {0};
struct gfx_view gfx_view = { 640, 400 };
enum ai5_game_id ai5_target_game = GAME_YUNO;
enum map_version map_version = 0;
bool yuno_eng = false;
bool asset_effect_is_bgm = false;
char *asset_cg_name = NULL;
char *asset_data_name = NULL;
bool debug_on_error = false;
bool debug_on_F12 = false;
uint32_t g_mock_ticks = 0;

/* Track gfx / audio / mixer / item_window calls */
static uint8_t g_last_palette[256 * 4];
static int g_palette_set_calls = 0;
static uint8_t g_last_fade_r, g_last_fade_g, g_last_fade_b;
static int g_palette_crossfade_to_calls = 0;
static int g_palette_crossfade_calls = 0;
static uint8_t g_last_crossfade_pal[256 * 4];

static int g_gfx_copy_calls = 0;
static int g_gfx_compose_calls = 0;
static unsigned g_last_compose_bg = 0;
static uint32_t g_last_compose_mask = 0;
static bool g_overlay_enabled[GFX_NR_OVERLAYS] = {0};

static uint32_t g_overlay_pixels[640 * 400];
static SDL_PixelFormat g_overlay_fmt = { .format = SDL_PIXELFORMAT_RGBA32, .palette = NULL };
static SDL_Surface g_overlay_surface = {
	.format = &g_overlay_fmt, .w = 640, .h = 400, .pitch = 640 * 4, .pixels = g_overlay_pixels
};
static uint8_t g_surf4_pixels[128 * 128];
static SDL_Surface g_surf4 = {
	.format = NULL, .w = 128, .h = 128, .pitch = 128, .pixels = g_surf4_pixels
};

static int g_mixer_fade_calls = 0;
static int g_mixer_last_vol = -1;
static bool g_mixer_last_stop = false;
static int g_mixer_cur_vol = 100;
static bool g_mixer_fading = false;
static int g_mixer_stop_calls = 0;
static bool g_stream_playing = false;
static bool g_stream_fading = false;

static bool g_iw_open = false;
static int g_iw_x = 0, g_iw_y = 0, g_iw_r = 0, g_iw_b = 0;
static int g_iw_toggle_calls = 0;
static int g_dungeon_pos_calls = 0;

/* ---- Minimal stubs for symbols referenced by linked production units ---- */
uint32_t vm_get_ticks(void) { return g_mock_ticks; }
void vm_delay(int ms) { g_mock_ticks += (uint32_t)ms; }
void handle_events(void) { g_mock_ticks += 16; }

void gfx_update(void) {}
void gfx_flush(void) {}
bool gfx_is_dirty(unsigned surface) { (void)surface; return false; }
void gfx_clean(unsigned surface) { (void)surface; }
void gfx_error_message(const char *message) { (void)message; }
bool gfx_confirm_quit(void) { return false; }
void gfx_screen_dirty(void) {}
void gfx_dirty(unsigned surface, int x, int y, int w, int h) { (void)surface;(void)x;(void)y;(void)w;(void)h; }
void gfx_whole_surface_dirty(unsigned surface) { (void)surface; }
unsigned gfx_current_surface(void) { return 0; }
void gfx_set_screen_surface(unsigned i) { (void)i; }
void gfx_display_freeze(void) {}
void gfx_display_unfreeze(void) {}
void gfx_display_fade_out(uint32_t c, unsigned ms) { (void)c;(void)ms; }
void gfx_display_fade_in(unsigned ms) { (void)ms; }
void _gfx_display_fade_out(uint32_t c, unsigned ms, bool(*cb)(void)) { (void)c;(void)ms;(void)cb; }
void _gfx_display_fade_in(unsigned ms, bool(*cb)(void)) { (void)ms;(void)cb; }
void gfx_display_hide(uint32_t color) { (void)color; }
void gfx_display_unhide(void) {}
void gfx_overlay_enable(int n) { g_overlay_enabled[n] = true; }
void gfx_overlay_disable(int n) { g_overlay_enabled[n] = false; }
SDL_Surface *gfx_get_overlay(int n) { (void)n; return &g_overlay_surface; }
SDL_Surface *gfx_get_surface(unsigned i) { if (i == 4) return &g_surf4; return &g_overlay_surface; }
void gfx_update_palette(int s, int n) { (void)s;(void)n; }
void _gfx_palette_set(const uint8_t *data, unsigned start, unsigned n)
{
	memcpy(g_last_palette + start * 4, data, n * 4);
}
void gfx_palette_set(const uint8_t *data, unsigned start, unsigned n)
{
	memcpy(g_last_palette + start * 4, data, n * 4);
	g_palette_set_calls++;
}
void gfx_palette_set_color(uint8_t c, uint8_t r, uint8_t g, uint8_t b)
{
	gfx.palette[c] = (SDL_Color){ r, g, b, 255 };
}
void gfx_palette_crossfade(const uint8_t *data, unsigned start, unsigned n, unsigned ms)
{
	(void)ms;
	memcpy(g_last_crossfade_pal + start * 4, data, n * 4);
	g_palette_crossfade_calls++;
}
void gfx_palette_crossfade_to(uint8_t r, uint8_t g, uint8_t b, unsigned start, unsigned n, unsigned ms)
{
	(void)start;(void)n;(void)ms;
	g_last_fade_r = r; g_last_fade_g = g; g_last_fade_b = b;
	g_palette_crossfade_to_calls++;
}
void gfx_copy(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;
	g_gfx_copy_calls++;
}
void gfx_copy_masked(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint32_t m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_copy_swap(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;
}
void gfx_compose(int fx, int fy, int w, int h, unsigned fi, int bx, int by, unsigned bi,
		int dx, int dy, unsigned di, uint16_t m)
{
	(void)fx;(void)fy;(void)w;(void)h;(void)fi;(void)bx;(void)by;(void)dx;(void)dy;(void)di;
	g_gfx_compose_calls++;
	g_last_compose_bg = bi;
	g_last_compose_mask = m;
}
void gfx_blend(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t a)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)a;
}
void gfx_blend_masked(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t *m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_blend_with_alpha_map(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t *m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_blend_fill(int x, int y, int w, int h, unsigned di, uint32_t c, uint8_t a)
{
	(void)x;(void)y;(void)w;(void)h;(void)di;(void)c;(void)a;
}
void gfx_invert_colors(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_fill(int x, int y, int w, int h, unsigned i, uint32_t c) { (void)x;(void)y;(void)w;(void)h;(void)i;(void)c; }
void gfx_text_fill(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_text_swap_colors(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_text_get_colors(uint32_t *bg, uint32_t *fg) { *bg = 0; *fg = 7; }
void gfx_text_set_colors(uint32_t bg, uint32_t fg) { (void)bg;(void)fg; }
void gfx_text_set_size(int size, int weight) { (void)size;(void)weight; }
void gfx_text_set_weight(int weight) { (void)weight; }
void gfx_pixel_crossfade(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di,
		unsigned ft, bool(*u)(float, void*), void *d)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)ft;(void)u;(void)d;
}
void gfx_pixel_crossfade_masked(int sx, int sy, int w, int h, unsigned si, int dx, int dy,
		unsigned di, uint32_t m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
unsigned gfx_text_size_char(uint32_t ch) { (void)ch; return 8; }
unsigned gfx_text_draw_glyph(int x, int y, unsigned i, uint32_t ch) { (void)x;(void)y;(void)i;(void)ch; return 8; }
void gfx_blink_fade(int x, int y, int w, int h, unsigned di) { (void)x;(void)y;(void)w;(void)h;(void)di; }
void gfx_scale_h(unsigned i, int mag) { (void)i;(void)mag; }
void gfx_fade_down(int x, int y, int w, int h, unsigned di, int si) { (void)x;(void)y;(void)w;(void)h;(void)di;(void)si; }
void gfx_fade_right(int x, int y, int w, int h, unsigned di, int si) { (void)x;(void)y;(void)w;(void)h;(void)di;(void)si; }
void gfx_pixelate(int x, int y, int w, int h, unsigned di, unsigned mag) { (void)x;(void)y;(void)w;(void)h;(void)di;(void)mag; }
void gfx_copy_progressive(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;
}
void gfx_fade_progressive(int x, int y, int w, int h, unsigned di) { (void)x;(void)y;(void)w;(void)h;(void)di; }
void gfx_copy_stretch(int sx, int sy, int sw, int sh, unsigned si, int dx, int dy, int dw, int dh, unsigned di)
{
	(void)sx;(void)sy;(void)sw;(void)sh;(void)si;(void)dx;(void)dy;(void)dw;(void)dh;(void)di;
}
void gfx_draw_cg(unsigned i, struct cg *cg) { (void)i;(void)cg; }
void gfx_window_toggle_fullscreen(void) {}
void gfx_save_screenshot(void) {}
void gfx_set_view(unsigned w, unsigned h) { (void)w;(void)h; }
void gfx_set_view_offset(int x, int y) { (void)x;(void)y; }
void gfx_surface_set_display_size(unsigned i, int w, int h) { (void)i;(void)w;(void)h; }

/* Mixer stubs for real src/audio.c */
struct mixer_stream { int dummy; };
static struct mixer_stream g_mock_stream;
void mixer_init(void) {}
struct mixer_stream *mixer_stream_open(struct archive_data *d, enum mix_channel m) { (void)d;(void)m; return &g_mock_stream; }
void mixer_stream_close(struct mixer_stream *s) { (void)s; }
int mixer_stream_play(struct mixer_stream *s) { (void)s; g_stream_playing = true; return 1; }
int mixer_stream_stop(struct mixer_stream *s) { (void)s; g_stream_playing = false; g_mixer_stop_calls++; return 1; }
int mixer_stream_is_playing(struct mixer_stream *s) { (void)s; return g_stream_playing; }
int mixer_stream_set_volume(struct mixer_stream *s, int v) { (void)s;(void)v; return 1; }
int mixer_stream_get_volume(struct mixer_stream *s) { (void)s; return g_mixer_cur_vol; }
int mixer_stream_fade(struct mixer_stream *s, int t, int v, bool stop)
{
	(void)s;(void)t;
	g_mixer_fade_calls++;
	g_mixer_last_vol = v;
	g_mixer_last_stop = stop;
	return 1;
}
int mixer_stream_is_fading(struct mixer_stream *s) { (void)s; return g_stream_fading; }
int mixer_set_volume(int n, int v) { (void)n; g_mixer_cur_vol = v; return 1; }
int mixer_get_volume(int n, int *v) { (void)n; *v = g_mixer_cur_vol; return 1; }
int mixer_fade(int n, int t, int v, bool stop)
{
	(void)n;(void)t;
	g_mixer_fade_calls++;
	g_mixer_last_vol = v;
	g_mixer_last_stop = stop;
	if (stop)
		g_mixer_stop_calls++;
	return 1;
}
int mixer_is_fading(int n) { (void)n; return g_mixer_fading; }

/* Asset / File / Savedata / Input / Cursor / Sys / Map / Dungeon / ItemWindow stubs */
struct archive_data *asset_load(enum asset_type t, const char *n) { (void)t;(void)n; return NULL; }
bool asset_set_voice_archive(const char *n) { (void)n; return true; }
struct archive_data *asset_voicesub_load(const char *n) { (void)n; return NULL; }
static struct archive_data g_mock_bgm_data = { .name = "synth", .data = NULL, .size = 0 };
struct archive_data *asset_bgm_load(const char *n) { (void)n; return &g_mock_bgm_data; }
struct archive_data *asset_effect_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_voice_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_mes_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_data_load(const char *n) { (void)n; return NULL; }
struct archive_data *_asset_cg_load(const char *n) { (void)n; return NULL; }
struct cg *asset_cg_load(const char *n) { (void)n; return NULL; }
struct cg *asset_cg_decode(struct archive_data *d) { (void)d; return NULL; }
void archive_data_release(struct archive_data *d) { (void)d; }
void cg_free(struct cg *cg) { (void)cg; }
uint8_t *file_read(const char *path, size_t *size_out) { (void)path; *size_out = 0; return NULL; }
FILE *file_open_utf8(const char *p, const char *m) { (void)p;(void)m; return NULL; }
bool file_exists(const char *p) { (void)p; return false; }

void cursor_reload(void) {}
void cursor_unload(void) {}
void cursor_set_pos(unsigned x, unsigned y) { (void)x;(void)y; }
void cursor_get_pos(unsigned *x, unsigned *y) { *x = 0; *y = 0; }
void cursor_load(unsigned no, unsigned nr, unsigned *frame_time) { (void)no;(void)nr;(void)frame_time; }
void cursor_show(void) {}
void cursor_hide(void) {}
void cursor_swap(void) {}

bool input_down(enum input_event_type e) { (void)e; return false; }
void input_wait_until_up(enum input_event_type e) { (void)e; }
void _input_wait_until_up(enum input_event_type e) { (void)e; }
void input_handle_events(void) {}
void map_controller_button_implicitly(int btn, enum input_event_type e) { (void)btn;(void)e; }

void texthook_commit(void) {}
void texthook_set_buffered(bool b) { (void)b; }
void texthook_push(const char *s) { (void)s; }
void backlog_prepare(void) {}
void backlog_prepare_old(void) {}
void backlog_commit(void) {}
void backlog_push_byte(uint8_t b) { (void)b; }
void backlog_set_has_voice(void) {}
void backlog_clear(void) {}
unsigned backlog_count(void) { return 0; }
uint32_t backlog_get_pointer(unsigned no) { (void)no; return 0; }
void backlog_view(void) {}
bool debug_handle_key(int k) { (void)k; return false; }
void dbg_repl(void) {}
void dbg_invalidate(uint32_t a, size_t s) { (void)a;(void)s; }
void dbg_load_file(const char *n, uint32_t a, size_t s) { (void)n;(void)a;(void)s; }
uint8_t dbg_handle_breakpoint(uint32_t a) { (void)a; return 0; }
struct menu *popup_menu_new(void) { return NULL; }
void popup_menu_free(struct menu *m) { (void)m; }
int popup_menu_append_entry(struct menu *m, int i, const char *l, const char *h, void(*cb)(void*), void *d)
{
	(void)m;(void)i;(void)l;(void)h;(void)cb;(void)d; return 0;
}
int popup_menu_append_radio_group(struct menu *m, const char **l, int n, int df, void(*cb)(int,void*), void *d)
{
	(void)m;(void)l;(void)n;(void)df;(void)cb;(void)d; return 0;
}
int popup_menu_append_separator(struct menu *m) { (void)m; return 0; }
int popup_menu_append_submenu(struct menu *m, int i, const char *l, struct menu *s)
{
	(void)m;(void)i;(void)l;(void)s; return 0;
}
void popup_menu_set_active(struct menu *m, int id, bool a) { (void)m;(void)id;(void)a; }
void popup_menu_run(struct menu *m, int x, int y) { (void)m;(void)x;(void)y; }
bool ai5_text_is_zenkaku(uint8_t b) { (void)b; return false; }
bool ai5_text_is_hankaku(uint8_t b) { (void)b; return true; }
bool ai5_text_is_opener(const char *c) { (void)c; return false; }
bool ai5_text_is_closer(const char *c) { (void)c; return false; }
const char *ai5_utf8_next_cp(const char *s, uint32_t *cp) { *cp = (unsigned char)*s; return *s ? s + 1 : s; }
bool ai5_unicode_is_zenkaku(uint32_t cp) { return cp >= 0x80u; }
bool ai5_unicode_is_opener(uint32_t cp) { (void)cp; return false; }
bool ai5_unicode_is_closer(uint32_t cp) { (void)cp; return false; }
bool retrom_text_hook_is_active(void) { return false; }
bool retrom_text_hook_font_priority(void) { return false; }
char *retrom_text_hook_translate_encoded(const char *s) { (void)s; return NULL; }
size_t retrom_text_hook_utf8_display_cells(const char *s) { return s ? strlen(s) : 0; }
string ai5_text_to_utf8(const char *s, size_t n) { (void)n; return string_new(s ? s : ""); }
struct movie_context *movie_load(const char *p, const char *a, int w, int h) { (void)p;(void)a;(void)w;(void)h; return NULL; }
void movie_free(struct movie_context *m) { (void)m; }
bool movie_play(struct movie_context *m) { (void)m; return false; }
int movie_draw(struct movie_context *m) { (void)m; return 0; }
bool movie_is_end(struct movie_context *m) { (void)m; return true; }
const char *ai5_text_char2unicode(const char *s, int *ch) { *ch = (unsigned char)*s; return *s ? s + 1 : s; }
void ai5_text_convert_to_utf8(const char *s, char *d, size_t n) { (void)s; if (n) d[0] = 0; }
char *sjis_cstring_to_utf8(const char *s, size_t n) { (void)n; return xstrdup(s); }
const char *sjis_char2unicode(const char *s, int *ch) { *ch = (unsigned char)*s; return *s ? s + 1 : s; }
uint16_t sjis_code(const char *s) { (void)s; return 0; }
bool ai5_text_is_lead_byte(uint8_t b) { (void)b; return false; }
bool ai5_text_is_valid_multibyte(uint8_t a, uint8_t b) { (void)a;(void)b; return false; }
bool ai5_text_is_zenkaku_space(uint8_t a, uint8_t b) { (void)a;(void)b; return false; }
void char_load(uint8_t *d, unsigned n) { (void)d;(void)n; }
void char_draw(unsigned x, unsigned y, unsigned s, uint16_t c) { (void)x;(void)y;(void)s;(void)c; }

void savedata_read(const char *n, uint8_t *b, uint32_t o, size_t s) { (void)n;(void)o; memset(b, 0, s); }
void savedata_write(const char *n, const uint8_t *b, uint32_t o, size_t s) { (void)n;(void)b;(void)o;(void)s; }
void savedata_resume_load(const char *n) { (void)n; }
void savedata_resume_save(const char *n) { (void)n; }
void savedata_load(const char *n, unsigned s) { (void)n;(void)s; }
void savedata_save(const char *n, unsigned s) { (void)n;(void)s; }
void savedata_save_var4(const char *n) { (void)n; }
void savedata_save_union_var4(const char *n) { (void)n; }
void savedata_load_var4_slice(const char *n, unsigned s, unsigned c) { (void)n;(void)s;(void)c; }
void savedata_save_var4_slice(const char *n, unsigned s, unsigned c) { (void)n;(void)s;(void)c; }
void savedata_copy(const char *a, const char *b) { (void)a;(void)b; }
void savedata_set_mes_name(const char *a, const char *b) { (void)a;(void)b; }
void savedata_load_var4(const char *n) { (void)n; }
void savedata_load_var4_restore(const char *n) { (void)n; }
void savedata_load_variables(const char *n, const char *v) { (void)n;(void)v; }
void savedata_clear_var4(const char *n) { (void)n; }
void savedata_load_slice(const char *n, uint32_t o, size_t s) { (void)n;(void)o;(void)s; }
void savedata_save_slice(const char *n, uint32_t o, size_t s) { (void)n;(void)o;(void)s; }

void sys_set_font_size(struct param_list *p) { (void)p; }
void sys_display_number(struct param_list *p) { (void)p; }
void sys_cursor_save_pos(struct param_list *p) { (void)p; }
void sys_file(struct param_list *p) { (void)p; }
void sys_load_file(struct param_list *p) { (void)p; }
void _sys_load_image(const char *n, unsigned i, unsigned xm) { (void)n;(void)i;(void)xm; }
void sys_load_image(struct param_list *p) { (void)p; }
void sys_graphics_copy(struct param_list *p) { (void)p; }
void sys_graphics_copy_masked(struct param_list *p) { (void)p; }
void sys_graphics_copy_masked24(struct param_list *p) { (void)p; }
void sys_graphics_fill_bg(struct param_list *p) { (void)p; }
void sys_graphics_copy_swap(struct param_list *p) { (void)p; }
void sys_graphics_swap_bg_fg(struct param_list *p) { (void)p; }
void sys_graphics_compose(struct param_list *p) { (void)p; }
void sys_graphics_blend(struct param_list *p) { (void)p; }
void sys_graphics_blend_masked(struct param_list *p) { (void)p; }
void sys_graphics_invert_colors(struct param_list *p) { (void)p; }
void sys_graphics_copy_progressive(struct param_list *p) { (void)p; }
void sys_wait(struct param_list *p) { (void)p; }
void sys_set_text_colors_indexed(struct param_list *p) { (void)p; }
void sys_set_text_colors_direct(struct param_list *p) { (void)p; }
void sys_farcall(struct param_list *p) { (void)p; }
void _sys_get_cursor_segment(unsigned x, unsigned y, unsigned off) { (void)x;(void)y;(void)off; }
void sys_get_cursor_segment(struct param_list *p) { (void)p; }
void sys_menu_get_no(struct param_list *p) { (void)p; }
void sys_get_time(struct param_list *p) { (void)p; }
void sys_check_input(struct param_list *p) { (void)p; }
void sys_strlen(struct param_list *p) { (void)p; }
void sys_noop(struct param_list *p) { (void)p; }
void sys_warn_unimplemented(struct param_list *p) { (void)p; }
void util_noop(struct param_list *p) { (void)p; }
void util_warn_unimplemented(struct param_list *p) { (void)p; g_warning_count++; }
void util_check_flag_word(struct param_list *p) { (void)p; }
void util_get_text_colors(struct param_list *p) { (void)p; }
void util_set_monochrome(struct param_list *p);
const char *_sys_save_name(unsigned no) { (void)no; return "flag00"; }
const char *sys_save_name(struct param_list *p) { (void)p; return "flag00"; }

void map_load_tilemap(void) {}
void map_spawn_sprite(unsigned a, unsigned b, uint8_t c) { (void)a;(void)b;(void)c; }
void map_load_tiles(void) {}
void map_load_sprite_scripts(void) {}
void map_set_sprite_script(unsigned a, unsigned b) { (void)a;(void)b; }
void map_place_sprites(void) {}
void map_set_sprite_state(unsigned a, uint8_t b) { (void)a;(void)b; }
void map_set_sprite_anim(unsigned a, uint8_t b) { (void)a;(void)b; }
void map_exec_sprites(void) {}
void map_exec_sprites_and_redraw(void) {}
void map_draw_tiles(void) {}
void map_set_location_mode(enum map_location_mode m) { (void)m; }
void map_get_location(void) {}
void map_move_sprite(unsigned a, enum map_direction b) { (void)a;(void)b; }
void map_path_sprite(unsigned a, unsigned b, unsigned c) { (void)a;(void)b;(void)c; }
void map_stop_pathing(void) {}
void map_get_pathing(void) {}
void map_rewind_sprite_pos(unsigned a, unsigned b) { (void)a;(void)b; }
void map_load_palette(const char *n, unsigned a) { (void)n;(void)a; }
void map_load_bitmap(const char *n, unsigned a, unsigned b, unsigned c) { (void)n;(void)a;(void)b;(void)c; }

void dungeon_load(uint8_t *a, uint8_t *b, uint8_t *c, uint8_t *d, uint8_t *e, uint8_t *f)
{
	(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;
}
void dungeon_set_pos(unsigned x, unsigned y, enum dungeon_direction d) { (void)x;(void)y;(void)d; }
void dungeon_get_pos(uint16_t *x, uint16_t *y, uint16_t *d)
{
	g_dungeon_pos_calls++;
	*x = 7; *y = 9; *d = 2;
}
void dungeon_draw(void) {}
uint16_t dungeon_move(enum dungeon_move_command d) { (void)d; return 0; }
void dungeon_set_move_speed(enum dungeon_speed s) { (void)s; }
enum dungeon_speed dungeon_get_move_speed(void) { return 0; }

void isaku_item_window_create(void) {}
void isaku_item_window_update(void) {}
void isaku_item_window_toggle(void) { g_iw_toggle_calls++; g_iw_open = !g_iw_open; }
void isaku_item_window_tick(void) {}
bool isaku_item_window_event(SDL_Event *e) { (void)e; return false; }
bool isaku_item_window_is_enabled(void) { return true; }
bool isaku_item_window_is_open(void) { return g_iw_open; }
void isaku_item_window_get_pos(int *x, int *y, int *w, int *h) { *x = g_iw_x; *y = g_iw_y; *w = g_iw_r; *h = g_iw_b; }
void isaku_item_window_get_cursor_pos(int *x, int *y) { *x = 0; *y = 0; }
void isaku_item_window_enable(void) {}
void isaku_item_window_disable(void) {}
void isaku_item_window_get_mouse_state(bool *l, bool *r) { *l = false; *r = false; }
void isaku_item_window_use_overlay(void) {}
void mes_qname_free(mes_qname qname) { (void)qname; }

/* Helper to construct expression param lists */
static struct param_list make_expr_params(unsigned n, ...)
{
	struct param_list pl = {0};
	pl.nr_params = n;
	va_list ap;
	va_start(ap, n);
	for (unsigned i = 0; i < n; i++) {
		pl.params[i].type = MES_PARAM_EXPRESSION;
		pl.params[i].val = va_arg(ap, uint32_t);
	}
	va_end(ap);
	return pl;
}

static void put_a6_rec(uint8_t *buf, size_t idx, uint16_t id, uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
	size_t off = idx * 10;
	le_put16(buf, off + 0, id);
	le_put16(buf, off + 2, x0);
	le_put16(buf, off + 4, y0);
	le_put16(buf, off + 6, x1);
	le_put16(buf, off + 8, y1);
}

/* ==================== TESTS ==================== */

static void test_palette_set_and_monochrome(void)
{
	game = &game_yuno;
	mes_set_game(GAME_YUNO);
	game->mem_init();
	classics_palette_set_monochrome(false);

	/* 1. Verify palette_set fills ALL 256 RGBA entries (entries 64..255 were uninitialized!) */
	memset(g_last_palette, 0xaa, sizeof(g_last_palette));
	/* RGB 0x48c => g=4*17=68, r=8*17=136, b=12*17=204 */
	struct param_list p = make_expr_params(2, 0u, 0x48cu);
	classics_palette(&p);
	for (unsigned i = 0; i < 256; i++) {
		assert(g_last_palette[i * 4 + 0] == 204);
		assert(g_last_palette[i * 4 + 1] == 68);
		assert(g_last_palette[i * 4 + 2] == 136);
		assert(g_last_palette[i * 4 + 3] == 0);
	}

	/* 2. Verify Util[100](1) monochrome mode replicates G channel to B, G, R */
	struct param_list u100_on = make_expr_params(2, 100u, 1u);
	game_yuno.util[100](&u100_on);
	assert(classics_palette_is_monochrome());

	classics_palette(&p);
	for (unsigned i = 0; i < 256; i++) {
		assert(g_last_palette[i * 4 + 0] == 68);
		assert(g_last_palette[i * 4 + 1] == 68);
		assert(g_last_palette[i * 4 + 2] == 68);
		assert(g_last_palette[i * 4 + 3] == 0);
	}

	/* 3. Verify memory.palette monochrome conversion in palette_set & crossfade */
	for (unsigned i = 0; i < 256; i++) {
		memory.palette[i * 4 + 0] = 10;
		memory.palette[i * 4 + 1] = (uint8_t)i;
		memory.palette[i * 4 + 2] = 240;
		memory.palette[i * 4 + 3] = 0;
	}
	struct param_list p_mem = make_expr_params(1, 0u);
	classics_palette(&p_mem);
	for (unsigned i = 0; i < 256; i++) {
		assert(g_last_palette[i * 4 + 0] == (uint8_t)i);
		assert(g_last_palette[i * 4 + 1] == (uint8_t)i);
		assert(g_last_palette[i * 4 + 2] == (uint8_t)i);
	}
	struct param_list p_fade = make_expr_params(2, 1u, 0x48cu);
	classics_palette(&p_fade);
	assert(g_last_fade_r == 68 && g_last_fade_g == 68 && g_last_fade_b == 68);

	/* 4. Turn monochrome off via Util[100](0) */
	struct param_list u100_off = make_expr_params(2, 100u, 0u);
	game_yuno.util[100](&u100_off);
	assert(!classics_palette_is_monochrome());
	classics_palette(&p_fade);
	assert(g_last_fade_r == 136 && g_last_fade_g == 68 && g_last_fade_b == 204);
	printf("[PASS] test_palette_set_and_monochrome\n");
}

static void test_vm_and_memory_bounds(void)
{
	/* 1. mem_get_cstring must return NULL for out-of-bounds or unterminated buffers */
	size_t mem_sz = (size_t)(memory_end - memory_raw);
	assert(mem_get_cstring((uint32_t)mem_sz) == NULL);
	assert(mem_get_cstring((uint32_t)(mem_sz + 100)) == NULL);
	memory_raw[mem_sz - 3] = 'A';
	memory_raw[mem_sz - 2] = 'B';
	memory_raw[mem_sz - 1] = 'C';
	assert(mem_get_cstring((uint32_t)(mem_sz - 3)) == NULL);
	memory_raw[mem_sz - 1] = '\0';
	assert(strcmp(mem_get_cstring((uint32_t)(mem_sz - 3)), "AB") == 0);

	/* 2. vm_string_param must reject i == nr_params (off-by-one bug) and i < 0 */
	struct param_list pl = {0};
	pl.nr_params = 1;
	pl.params[0].type = MES_PARAM_STRING;
	strcpy(pl.params[0].str, "hello");
	assert(strcmp(vm_string_param(&pl, 0), "hello") == 0);

	g_expect_err = true;
	int caught = 0;
	if (setjmp(g_err_jmp) == 0) {
		(void)vm_string_param(&pl, 1);
	} else {
		caught = 1;
	}
	assert(caught == 1);

	caught = 0;
	if (setjmp(g_err_jmp) == 0) {
		(void)vm_string_param(&pl, -1);
	} else {
		caught = 1;
	}
	assert(caught == 1);
	g_expect_err = false;

	/* 3. menu_define must reject menu_no >= MEMORY_MENU_ENTRY_MAX */
	game = &game_yuno;
	game->mem_init();
	vm.ip.code = memory.file_data;
	vm.ip.ptr = 0;
	g_expect_err = true;
	caught = 0;
	if (setjmp(g_err_jmp) == 0) {
		menu_define(MEMORY_MENU_ENTRY_MAX, false);
	} else {
		caught = 1;
	}
	g_expect_err = false;
	assert(caught == 1);
	printf("[PASS] test_vm_and_memory_bounds\n");
}

static void test_classics_audio_and_mixer_fading(void)
{
	/* Verify case 9 uses params[2] as target volume (not params[1] fade speed) */
	g_mixer_fade_calls = 0;
	g_mixer_cur_vol = 100;
	g_mixer_fading = false;
	g_stream_fading = false;

	/* Start a mock BGM stream so channel_stop exercises mixer_stream_stop */
	audio_bgm_play("synth", false);
	assert(audio_is_playing(AUDIO_CH_BGM) == true);

	/* Set volume to 31 first */
	struct param_list p5 = make_expr_params(2, 5u, 31u);
	classics_audio(&p5);

	/* case 9: (sub=9, speed=10, target_vol=0) -> linear_volume(-5000) == 0, stop=true */
	struct param_list p9 = make_expr_params(3, 9u, 10u, 0u);
	classics_audio(&p9);
	assert(g_mixer_fade_calls == 1);
	assert(g_mixer_last_vol == 0);
	assert(g_mixer_last_stop == true);

	/* Verify audio_is_fading reflects mixer_is_fading even when stream fade is false */
	g_stream_fading = false;
	g_mixer_fading = true;
	assert(audio_is_fading(AUDIO_CH_BGM) == true);
	g_mixer_fading = false;
	assert(audio_is_fading(AUDIO_CH_BGM) == false);

	/* Verify equal-volume fade with stop=true still stops the channel */
	g_mixer_stop_calls = 0;
	g_mixer_cur_vol = 0;
	struct param_list p4 = make_expr_params(4, 4u, 2u, 0u, 1u);
	classics_audio(&p4);
	assert(g_mixer_stop_calls >= 1);
	assert(audio_is_playing(AUDIO_CH_BGM) == false);
	printf("[PASS] test_classics_audio_and_mixer_fading\n");
}

static void test_anim_wait_pause_and_yuno_utils(void)
{
	game = &game_yuno;
	ai5_target_game = GAME_YUNO;
	mes_set_game(GAME_YUNO);
	anim_set_game(GAME_YUNO);
	game->mem_init();
	vm_flag_on(FLAG_ANIM_ENABLE);

	/* 1. anim_wait on uninitialized stream returns cleanly without NULL deref or hang */
	anim_halt_all();
	anim_wait(0);
	assert(anim_get_state(0) == ANIM_STATE_HALTED);

	/* 2. Build synthetic S4 animation with 1 stream: COPY draw call (0x12) -> CHECK_STOP -> HALT */
	uint32_t data_off = 0x1000;
	mem_set_sysvar32(mes_sysvar32_data_offset, data_off);
	uint8_t *s4 = memory.file_data + data_off;
	memset(s4, 0, 256);
	s4[0] = 1; /* 1 stream */
	uint16_t stream0_off = 1 + 2 + 33; /* header(1) + offset(2) + 1 draw_call(33) */
	le_put16(s4, 1, stream0_off);
	/* draw call 20 @ s4 + 3: op 0x12 (COPY src=1 -> dst=0), (0,0)-(1,15) -> (0,0) */
	uint8_t *dc = s4 + 3;
	dc[0] = 0x12;
	dc[1] = 0; le_put16(dc, 2, 0);
	dc[4] = 1; le_put16(dc, 5, 15);
	dc[7] = 0; le_put16(dc, 8, 0);
	/* stream 0 bytecode: draw(20), CHECK_STOP(1), HALT(4) */
	s4[stream0_off + 0] = 20;
	s4[stream0_off + 1] = ANIM_OP_CHECK_STOP;
	s4[stream0_off + 2] = ANIM_OP_HALT;

	/* 3. Test anim_pause_sync (previously had inverted !streams[slot].initialized!) */
	anim_init_stream(0, 0);
	anim_start(0);
	g_gfx_copy_calls = 0;
	anim_pause_sync(0);
	assert(anim_get_state(0) == ANIM_STATE_PAUSED);
	assert(g_gfx_copy_calls == 1);

	/* 4. Test YU-NO Util[28] (compose bg=2, mask=8 + anim_wait(0)) & Util[29] (reset) */
	anim_init_stream(0, 0);
	g_gfx_compose_calls = 0;
	g_gfx_copy_calls = 0;
	struct param_list u28 = make_expr_params(1, 28u);
	game_yuno.util[28](&u28);
	assert(anim_get_state(0) == ANIM_STATE_HALTED);
	assert(g_gfx_compose_calls == 1);
	assert(g_last_compose_bg == 2);
	assert(g_last_compose_mask == 8);

	struct param_list u29 = make_expr_params(1, 29u);
	game_yuno.util[29](&u29);
	anim_init_stream(0, 0);
	/* Test System.Anim[4] (anim_wait) after Util[29] restores normal copy */
	struct param_list a4 = make_expr_params(2, 4u, 0u);
	game_yuno.sys[3](&a4);
	assert(anim_get_state(0) == ANIM_STATE_HALTED);
	assert(g_gfx_copy_calls == 1);

	/* 5. Test YU-NO Util[0], Util[27], Util[213], Util[26] (missing exe), Sys[22] + Util[101] */
	int warn_before = g_warning_count;
	struct param_list u0 = make_expr_params(1, 0u);
	game_yuno.util[0](&u0);

	mem_set_var16(18, 0x1234);
	struct param_list u27 = make_expr_params(1, 27u);
	game_yuno.util[27](&u27);
	assert(mem_get_var16(18) == 0);

	struct param_list u213 = make_expr_params(2, 213u, 1u);
	game_yuno.util[213](&u213);

	/* util_yume with missing exe must not crash */
	config.exe_path = NULL;
	struct param_list u26 = make_expr_params(1, 26u);
	game_yuno.util[26](&u26);

	/* Sys[22] + Util[101] demo cursor overlay */
	memset(g_surf4_pixels, 8, sizeof(g_surf4_pixels));
	g_surf4_pixels[0] = 5; /* non-masked pixel at (0,0) */
	gfx.palette[5] = (SDL_Color){ 0x11, 0x22, 0x33, 255 };
	mem_set_sysvar32(mes_sysvar32_a6_offset, 0x2000);
	le_put16(memory.file_data, 0x2000, 0xffff);

	struct param_list s22_init = make_expr_params(3, 0u, 0u, 0u);
	game_yuno.sys[22](&s22_init);
	struct param_list u101 = make_expr_params(4, 101u, 40u, 50u, 0u);
	game_yuno.util[101](&u101);
	assert(g_overlay_enabled[0] == true);
	assert(g_overlay_pixels[50 * 640 + 40] == SDL_MapRGBA(&g_overlay_fmt, 0x11, 0x22, 0x33, 255));
	assert(g_overlay_pixels[50 * 640 + 41] == 0); /* mask color 8 left transparent */

	struct param_list s22_hide = make_expr_params(6, 2u, 0u, 40u, 50u, 32u, 32u);
	game_yuno.sys[22](&s22_hide);
	assert(g_overlay_enabled[0] == false);
	assert(g_warning_count == warn_before);
	printf("[PASS] test_anim_wait_pause_and_yuno_utils\n");
}

static void test_doukyuusei_sys26_and_anim_bounds(void)
{
	game = &game_doukyuusei;
	mes_set_game(GAME_DOUKYUUSEI);
	game->mem_init();

	/* Synthetic A6 map with 5 regions (including multi-rect ID 10 and overlapping ID 30) */
	uint32_t a6_off = 0x3000;
	mem_set_sysvar32(mes_sysvar32_a6_offset, a6_off);
	uint8_t *a6 = memory.file_data + a6_off;
	/* ID 10 split into two rects -> merged bbox (180, 180)-(240, 240) */
	put_a6_rec(a6, 0, 10, 180, 180, 210, 240);
	put_a6_rec(a6, 1, 10, 200, 180, 240, 240);
	/* ID 11 UP of ID 10: (180, 80)-(240, 140), center (210, 110) */
	put_a6_rec(a6, 2, 11, 180, 80, 240, 140);
	/* ID 12 DOWN of ID 10: (180, 280)-(240, 340), center (210, 310) */
	put_a6_rec(a6, 3, 12, 180, 280, 240, 340);
	/* ID 13 LEFT of ID 10: (60, 180)-(120, 240), center (90, 210) */
	put_a6_rec(a6, 4, 13, 60, 180, 120, 240);
	/* ID 14 RIGHT of ID 10: (300, 180)-(360, 240), center (330, 210) */
	put_a6_rec(a6, 5, 14, 300, 180, 360, 240);
	/* Terminator */
	put_a6_rec(a6, 6, 0xffff, 0, 0, 0, 0);

	/* UP from (210, 210) -> ID 11 */
	struct param_list p_up = make_expr_params(4, 0u, 0u, 210u, 210u);
	game_doukyuusei.sys[26](&p_up);
	assert(mem_get_var16(18) == 11);
	assert(mem_get_var16(23) == 210 && mem_get_var16(24) == 110);

	/* DOWN from (210, 210) -> ID 12 */
	struct param_list p_dn = make_expr_params(4, 0u, 1u, 210u, 210u);
	game_doukyuusei.sys[26](&p_dn);
	assert(mem_get_var16(18) == 12);
	assert(mem_get_var16(23) == 210 && mem_get_var16(24) == 310);

	/* LEFT from (210, 210) -> ID 13 */
	struct param_list p_lt = make_expr_params(4, 0u, 2u, 210u, 210u);
	game_doukyuusei.sys[26](&p_lt);
	assert(mem_get_var16(18) == 13);
	assert(mem_get_var16(23) == 90 && mem_get_var16(24) == 210);

	/* RIGHT from (210, 210) -> ID 14 */
	struct param_list p_rt = make_expr_params(4, 0u, 3u, 210u, 210u);
	game_doukyuusei.sys[26](&p_rt);
	assert(mem_get_var16(18) == 14);
	assert(mem_get_var16(23) == 330 && mem_get_var16(24) == 210);

	/* UP from ID 11 (210, 110) -> no neighbor (0xffff) */
	struct param_list p_none = make_expr_params(4, 0u, 0u, 210u, 110u);
	game_doukyuusei.sys[26](&p_none);
	assert(mem_get_var16(18) == 0xffff);

	/* Overlap adjustment test: earlier ID 99 covers center of ID 20 -> Y bumped to y0 + 8 */
	put_a6_rec(a6, 0, 99, 195, 295, 225, 325);
	put_a6_rec(a6, 1, 10, 180, 180, 240, 240);
	put_a6_rec(a6, 2, 20, 180, 280, 240, 340);
	put_a6_rec(a6, 3, 0xffff, 0, 0, 0, 0);
	game_doukyuusei.sys[26](&p_dn);
	assert(mem_get_var16(18) == 20);
	assert(mem_get_var16(23) == 210);
	assert(mem_get_var16(24) == 288);

	/* vm_anim_param bounds check: a=10, b=0 => stream=100 >= ANIM_MAX_STREAMS must VM_ERROR */
	g_expect_err = true;
	int caught = 0;
	if (setjmp(g_err_jmp) == 0) {
		struct param_list bad_anim = make_expr_params(3, 1u, 10u, 0u);
		game_doukyuusei.sys[3](&bad_anim);
	} else {
		caught = 1;
	}
	g_expect_err = false;
	assert(caught == 1);
	printf("[PASS] test_doukyuusei_sys26_and_anim_bounds\n");
}

static void test_isaku_itemwindow10_dungeon8_and_anim_bounds(void)
{
	game = &game_isaku;
	mes_set_game(GAME_ISAKU);
	game->mem_init();

	/* 1. ItemWindow[10] when closed -> no toggle, var4[2008] remains 0 */
	int warn_before = g_warning_count;
	g_iw_open = false;
	g_iw_toggle_calls = 0;
	mem_set_var4(2008, 0);
	g_iw_x = 160; g_iw_y = 400; g_iw_r = 479; g_iw_b = 431;
	struct param_list iw10 = make_expr_params(1, 10u);
	game_isaku.sys[22](&iw10);
	assert(g_iw_toggle_calls == 0);
	assert(mem_get_var4(2008) == 0);

	/* 2. ItemWindow[10] open but outside text box (overlay y=348..379 <= 388) -> no toggle */
	g_iw_open = true;
	g_iw_x = 160; g_iw_y = 348; g_iw_r = 479; g_iw_b = 379;
	game_isaku.sys[22](&iw10);
	assert(g_iw_toggle_calls == 0);
	assert(mem_get_var4(2008) == 0);

	/* 3. ItemWindow[10] open and overlapping text box (50..590, 388..452) -> sets var4[2008]=1 & toggles */
	g_iw_open = true;
	g_iw_x = 160; g_iw_y = 400; g_iw_r = 479; g_iw_b = 431;
	game_isaku.sys[22](&iw10);
	assert(g_iw_toggle_calls == 1);
	assert(g_iw_open == false);
	assert(mem_get_var4(2008) == 1);

	/* 4. Dungeon[8] accepts param without warning and updates var16[23,24,3] */
	g_dungeon_pos_calls = 0;
	struct param_list d8 = make_expr_params(2, 8u, 1u);
	game_isaku.sys[20](&d8);
	assert(g_dungeon_pos_calls == 1);
	assert(mem_get_var16(23) == 7 && mem_get_var16(24) == 9 && mem_get_var16(3) == 2);
	assert(g_warning_count == warn_before);

	/* 5. Isaku vm_anim_param bounds check: a=10, b=0 => stream=100 >= ANIM_MAX_STREAMS */
	g_expect_err = true;
	int caught = 0;
	if (setjmp(g_err_jmp) == 0) {
		struct param_list bad_anim = make_expr_params(3, 1u, 10u, 0u);
		game_isaku.sys[3](&bad_anim);
	} else {
		caught = 1;
	}
	g_expect_err = false;
	assert(caught == 1);
	printf("[PASS] test_isaku_itemwindow10_dungeon8_and_anim_bounds\n");
}

int main(void)
{
	test_palette_set_and_monochrome();
	test_vm_and_memory_bounds();
	test_classics_audio_and_mixer_fading();
	test_anim_wait_pause_and_yuno_utils();
	test_doukyuusei_sys26_and_anim_bounds();
	test_isaku_itemwindow10_dungeon8_and_anim_bounds();
	printf("ALL AI5WIN VM AUDIT REGRESSION TESTS PASSED\n");
	return 0;
}
