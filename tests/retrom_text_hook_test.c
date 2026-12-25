/* Synthetic + FreeType regression test suite for:
 * 1. RTXTTHK1 binary translation table parser, strict validation, and zero-latency lookup
 *    (exact, speakers, byId incl. embedded NUL, whitespace preservation, inline 【speaker】/［speaker］：,
 *     Shuusaku '％' newline normalization, anomaly string '【Retrom实测】鲷鱼烧·邋遢·骤').
 * 2. Live VM text interception & UTF-8 rendering across vm_draw_text (YU-NO mult=8),
 *    FLAG_STRLEN width accounting (Doukyuusei / Isaku), Shuusaku '％'/'\n' control codes,
 *    and Aishimai JP-only bitmap font bypass under font_priority=true.
 * 3. Canonical 24-char SC_COVERAGE_PROBE + font_priority resolution + TTC face probing +
 *    variable font wght=400.0 pinning (both named-instance and FT_Set_Var_Design_Coordinates)
 *    using real libfreetype.
 */

#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"
#include "nulib/string.h"
#include "nulib/utfsjis.h"
#include "ai5/arc.h"
#include "ai5/cg.h"
#include "ai5/game.h"
#include "ai5/mes.h"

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
#include "retrom_font.h"
#include "retrom_text_hook.h"
#include "savedata.h"
#include "sys.h"
#include "texthook.h"
#include "vm.h"
#include "vm_private.h"
#include "../src/isaku/isaku.h"
#include "../src/shuusaku/shuusaku.h"

/* ---- Error interception & allocator stubs ---- */
bool sys_silent = true;
void (*sys_error_handler)(const char *msg) = NULL;

_Noreturn void sys_verror(const char *fmt, va_list ap)
{
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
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
_Noreturn void sys_exit(int code) { exit(code); }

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
	char *p = strdup(s);
	assert(p != NULL);
	return p;
}

/* ---- Captured glyph draw log ---- */
struct drawn_glyph {
	int x;
	int y;
	unsigned surface;
	uint32_t ch;
	uint32_t bg;
	uint32_t fg;
	int ink_left;
	int ink_right;
	unsigned surf_w;
};

#define MAX_DRAWN 512
static struct drawn_glyph g_drawn[MAX_DRAWN];
static unsigned g_drawn_count = 0;
static uint32_t g_cur_bg = 0;
static uint32_t g_cur_fg = 7;

/* Optional live FreeType face (or synthetic proportional metrics) for glyph sizing/overlap tests */
static FT_Face g_metric_face = NULL;
static int g_metric_bold_overhang = 0;
static bool g_use_synth_prop_metrics = false;

static unsigned synth_prop_width(uint32_t ch, int *ink_l_off, int *ink_w_out)
{
	int l = 0, w = 8, adv = 8;
	if (ch >= 0x80u) {
		l = (ch == 0xFF08u || ch == 0x3010u) ? 10 : 1;
		w = (ch == 0xFF08u || ch == 0xFF09u) ? 6 : (ch == 0x3010u || ch == 0x3011u) ? 6 : 14;
		if (ch == 0x3000u) { l = 0; w = 0; }
		adv = 16;
	} else {
		switch (ch) {
		case ' ': l = 0; w = 0; adv = 5; break;
		case 'R': l = 1; w = 9; adv = 10; break;
		case 'e': l = 0; w = 9; adv = 9; break;
		case 't': l = 0; w = 6; adv = 6; break;
		case 'r': l = 1; w = 6; adv = 6; break; /* right=7 > adv=6 */
		case 'o': l = 0; w = 9; adv = 10; break;
		case 'm': l = 1; w = 13; adv = 15; break; /* wide ASCII 'm' */
		case 'W': l = 0; w = 14; adv = 14; break;
		case 'M': l = 1; w = 11; adv = 13; break;
		case 'w': l = 0; w = 13; adv = 13; break;
		case 'Y': l = -1; w = 10; adv = 9; break; /* negative left bearing */
		default:  l = 0; w = 8; adv = 8; break;
		}
	}
	if (w > 0) w += g_metric_bold_overhang;
	adv += g_metric_bold_overhang;
	int x_shift = l < 0 ? -l : 0;
	int span = adv;
	if (l + x_shift + w > span) span = l + x_shift + w;
	if (ink_l_off) *ink_l_off = l + x_shift;
	if (ink_w_out) *ink_w_out = w;
	return (unsigned)span;
}

static unsigned measure_active_glyph(uint32_t ch, int *ink_l_off, int *ink_w_out)
{
	if (g_metric_face) {
		FT_UInt g = FT_Get_Char_Index(g_metric_face, (FT_ULong)ch);
		if (g != 0 && FT_Load_Glyph(g_metric_face, g, FT_LOAD_RENDER) == 0) {
			int minx = g_metric_face->glyph->bitmap_left;
			int bw = (int)g_metric_face->glyph->bitmap.width;
			int w = bw > 0 ? (bw + g_metric_bold_overhang) : 0;
			int adv = (int)((g_metric_face->glyph->advance.x + 63) >> 6) + g_metric_bold_overhang;
			int x_shift = minx < 0 ? -minx : 0;
			int span = adv;
			if (minx + x_shift + w > span) span = minx + x_shift + w;
			if (ink_l_off) *ink_l_off = minx + x_shift;
			if (ink_w_out) *ink_w_out = w;
			return span > 0 ? (unsigned)span : 0u;
		}
	}
	if (g_use_synth_prop_metrics) {
		return synth_prop_width(ch, ink_l_off, ink_w_out);
	}
	unsigned w = ch < 0x80u ? 8u : 16u;
	if (ink_l_off) *ink_l_off = 0;
	if (ink_w_out) *ink_w_out = (ch == ' ' || ch == 0x3000u) ? 0 : (int)w;
	return w;
}

static void reset_drawn(void)
{
	g_drawn_count = 0;
}

/* ---- Global state & lightweight stubs for linked production units ---- */
struct config config = {0};
struct gfx gfx = {0};
struct gfx_view gfx_view = { 640, 480 };
enum ai5_game_id ai5_target_game = GAME_YUNO;
enum map_version map_version = 0;
bool yuno_eng = false;
bool asset_effect_is_bgm = false;
char *asset_cg_name = NULL;
char *asset_data_name = NULL;
bool debug_on_error = false;
bool debug_on_F12 = false;
bool text_antialias = false;
enum text_shadow_type text_shadow = TEXT_SHADOW_NONE;

static uint8_t g_dummy_pixels[640 * 512 * 3];
static SDL_Surface g_dummy_surface = {
	.format = NULL, .w = 640, .h = 512, .pitch = 640 * 3, .pixels = g_dummy_pixels
};

uint32_t vm_get_ticks(void) { return 0; }
void vm_delay(int ms) { (void)ms; }
void handle_events(void) {}
void gfx_update(void) {}
void gfx_flush(void) {}
bool gfx_is_dirty(unsigned s) { (void)s; return false; }
void gfx_clean(unsigned s) { (void)s; }
void gfx_error_message(const char *m) { (void)m; }
bool gfx_confirm_quit(void) { return false; }
void gfx_screen_dirty(void) {}
void gfx_dirty(unsigned s, int x, int y, int w, int h) { (void)s;(void)x;(void)y;(void)w;(void)h; }
void gfx_whole_surface_dirty(unsigned s) { (void)s; }
unsigned gfx_current_surface(void) { return 0; }
void gfx_set_screen_surface(unsigned i) { (void)i; }
void gfx_display_freeze(void) {}
void gfx_display_unfreeze(void) {}
void gfx_display_fade_out(uint32_t c, unsigned ms) { (void)c;(void)ms; }
void gfx_display_fade_in(unsigned ms) { (void)ms; }
void _gfx_display_fade_out(uint32_t c, unsigned ms, bool(*cb)(void)) { (void)c;(void)ms;(void)cb; }
void _gfx_display_fade_in(unsigned ms, bool(*cb)(void)) { (void)ms;(void)cb; }
void gfx_display_hide(uint32_t c) { (void)c; }
void gfx_display_unhide(void) {}
void gfx_overlay_enable(int n) { (void)n; }
void gfx_overlay_disable(int n) { (void)n; }
SDL_Surface *gfx_get_overlay(int n) { (void)n; return &g_dummy_surface; }
SDL_Surface *gfx_get_surface(unsigned i) { (void)i; return &g_dummy_surface; }
void gfx_update_palette(int s, int n) { (void)s;(void)n; }
void _gfx_palette_set(const uint8_t *d, unsigned s, unsigned n) { (void)d;(void)s;(void)n; }
void gfx_palette_set(const uint8_t *d, unsigned s, unsigned n) { (void)d;(void)s;(void)n; }
void gfx_palette_set_color(uint8_t c, uint8_t r, uint8_t g, uint8_t b) { (void)c;(void)r;(void)g;(void)b; }
void gfx_palette_copy(uint8_t *d, unsigned s, unsigned n) { (void)d;(void)s;(void)n; }
void gfx_palette_crossfade(const uint8_t *d, unsigned s, unsigned n, unsigned ms) { (void)d;(void)s;(void)n;(void)ms; }
void gfx_palette_crossfade_to(uint8_t r, uint8_t g, uint8_t b, unsigned s, unsigned n, unsigned ms)
{
	(void)r;(void)g;(void)b;(void)s;(void)n;(void)ms;
}
void gfx_copy(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;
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
	(void)fx;(void)fy;(void)w;(void)h;(void)fi;(void)bx;(void)by;(void)bi;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_blend(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t a)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)a;
}
void gfx_blend_masked(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t *m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_blend_with_mask_color_to(int ax, int ay, int w, int h, unsigned ai, int bx, int by, unsigned bi,
		int dx, int dy, unsigned di, int mw, int mh, uint8_t *m)
{
	(void)ax;(void)ay;(void)w;(void)h;(void)ai;(void)bx;(void)by;(void)bi;(void)dx;(void)dy;(void)di;(void)mw;(void)mh;(void)m;
}
void gfx_blend_fill(int x, int y, int w, int h, unsigned di, uint32_t c, uint8_t a)
{
	(void)x;(void)y;(void)w;(void)h;(void)di;(void)c;(void)a;
}
void gfx_invert_colors(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_fill(int x, int y, int w, int h, unsigned i, uint32_t c) { (void)x;(void)y;(void)w;(void)h;(void)i;(void)c; }
void gfx_text_fill(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_text_swap_colors(int x, int y, int w, int h, unsigned i) { (void)x;(void)y;(void)w;(void)h;(void)i; }
void gfx_text_get_colors(uint32_t *bg, uint32_t *fg) { *bg = g_cur_bg; *fg = g_cur_fg; }
void gfx_text_set_colors(uint32_t bg, uint32_t fg) { g_cur_bg = bg; g_cur_fg = fg; }
void gfx_text_set_size(int size, int weight) { (void)weight; gfx.text.size = (unsigned)size; }
void gfx_text_set_weight(int weight) { (void)weight; }
unsigned gfx_text_size_char(uint32_t ch)
{
	return measure_active_glyph(ch, NULL, NULL);
}
unsigned gfx_text_draw_glyph(int x, int y, unsigned i, uint32_t ch)
{
	assert(g_drawn_count < MAX_DRAWN);
	int ink_l_off = 0, ink_w = 0;
	unsigned surf_w = measure_active_glyph(ch, &ink_l_off, &ink_w);
	g_drawn[g_drawn_count++] = (struct drawn_glyph){
		.x = x, .y = y, .surface = i, .ch = ch, .bg = g_cur_bg, .fg = g_cur_fg,
		.ink_left = ink_w > 0 ? (x + ink_l_off) : x,
		.ink_right = ink_w > 0 ? (x + ink_l_off + ink_w) : x,
		.surf_w = surf_w,
	};
	return surf_w;
}
void gfx_pixel_crossfade(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di,
		unsigned ft, bool(*u)(float, void*), void *d)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)ft;(void)u;(void)d;
}
void gfx_pixel_crossfade_masked(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint32_t m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_pixel_crossfade_masked_indexed(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t m)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;
}
void gfx_pixel_crossfade_masked_indexed_8x8(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t m, unsigned ms)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;(void)ms;
}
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
void gfx_zoom(int sx, int sy, int w, int h, unsigned si, unsigned di, unsigned ms)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)di;(void)ms;
}
void gfx_draw_cg(unsigned i, struct cg *cg) { (void)i;(void)cg; }
void gfx_window_toggle_fullscreen(void) {}
void gfx_save_screenshot(void) {}
void gfx_set_view(unsigned w, unsigned h) { (void)w;(void)h; }
void gfx_set_view_offset(int x, int y) { (void)x;(void)y; }
void gfx_surface_set_display_size(unsigned i, int w, int h) { (void)i;(void)w;(void)h; }
void gfx_indexed_copy_masked_dst_gt(int sx, int sy, int w, int h, unsigned si, int dx, int dy, unsigned di, uint8_t m, uint8_t t)
{
	(void)sx;(void)sy;(void)w;(void)h;(void)si;(void)dx;(void)dy;(void)di;(void)m;(void)t;
}
void gfx_crossfade_colors(uint8_t *p, uint8_t *c, unsigned n, unsigned ms, bool(*cb)(float,void*), void *d)
{
	(void)p;(void)c;(void)n;(void)ms;(void)cb;(void)d;
}

void audio_update(void) {}
void audio_bgm_play(const char *n, bool c) { (void)n;(void)c; }
void audio_se_play(const char *n, unsigned c) { (void)n;(void)c; }
void audio_sysse_play(const char *n, unsigned c) { (void)n;(void)c; }
void audio_se_stop(unsigned c) { (void)c; }
void audio_se_fade(int v, unsigned t, bool s, bool sync, unsigned c) { (void)v;(void)t;(void)s;(void)sync;(void)c; }
void audio_voice_play(const char *n, unsigned c) { (void)n;(void)c; }
void audio_voice_stop(unsigned c) { (void)c; }
void audio_voicesub_play(const char *n) { (void)n; }
void audio_stop(enum audio_channel c) { (void)c; }
void audio_fade(enum audio_channel c, int v, int t, bool s, bool sync) { (void)c;(void)v;(void)t;(void)s;(void)sync; }
bool audio_is_playing(enum audio_channel c) { (void)c; return false; }
bool audio_is_fading(enum audio_channel c) { (void)c; return false; }
void audio_set_volume(enum audio_channel c, int v) { (void)c;(void)v; }
void audio_restore_volume(enum audio_channel c) { (void)c; }
void audio_mixer_fade(enum audio_channel c, int v, int t, bool s, bool sync) { (void)c;(void)v;(void)t;(void)s;(void)sync; }

void anim_execute(void) {}
bool anim_running(void) { return false; }
bool anim_stream_running(unsigned s) { (void)s; return false; }
void anim_init_stream(unsigned a, unsigned b) { (void)a;(void)b; }
void anim_init_stream_from(unsigned a, unsigned b, uint32_t c) { (void)a;(void)b;(void)c; }
void anim_start(unsigned a) { (void)a; }
void anim_stop(unsigned a) { (void)a; }
void anim_halt(unsigned a) { (void)a; }
void anim_wait(unsigned a) { (void)a; }
void anim_stop_all(void) {}
void anim_halt_all(void) {}
void anim_reset_all(void) {}
void anim_restart_all(void) {}
void anim_wait_all(void) {}
void anim_pause(unsigned a) { (void)a; }
void anim_pause_sync(unsigned a) { (void)a; }
void anim_unpause(unsigned a) { (void)a; }
void anim_pause_all_sync(void) {}
void anim_unpause_all(void) {}
void anim_pause_range_sync(unsigned s, unsigned e) { (void)s;(void)e; }
void anim_unpause_range(unsigned s, unsigned e) { (void)s;(void)e; }
void anim_set_offset(unsigned slot, unsigned x, unsigned y) { (void)slot;(void)x;(void)y; }
void anim_exec_copy_call(unsigned stream) { (void)stream; }
void anim_decompose_draw_call(struct anim_draw_call *call, int *dx, int *dy, int *w, int *h)
{
	(void)call; if (dx) *dx = 0; if (dy) *dy = 0; if (w) *w = 0; if (h) *h = 0;
}
unsigned anim_frame_t = 0;
void (*anim_load_palette)(uint8_t *) = NULL;
void anim_set_copy_compose_bg(bool e, unsigned b, uint32_t m) { (void)e;(void)b;(void)m; }
enum anim_state anim_get_state(unsigned a) { (void)a; return ANIM_STATE_HALTED; }

struct archive_data *asset_load(enum asset_type t, const char *n) { (void)t;(void)n; return NULL; }
bool asset_set_voice_archive(const char *n) { (void)n; return true; }
struct archive_data *asset_voicesub_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_bgm_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_effect_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_voice_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_mes_load(const char *n) { (void)n; return NULL; }
struct archive_data *asset_data_load(const char *n) { (void)n; return NULL; }
struct archive_data *_asset_cg_load(const char *n) { (void)n; return NULL; }
struct cg *asset_cg_load(const char *n) { (void)n; return NULL; }
struct cg *asset_cg_decode(struct archive_data *d) { (void)d; return NULL; }
struct archive_data *archive_get_by_index(struct archive *a, unsigned i) { (void)a;(void)i; return NULL; }
void archive_data_release(struct archive_data *d) { (void)d; }
void cg_free(struct cg *cg) { (void)cg; }

void cursor_reload(void) {}
void cursor_unload(void) {}
void cursor_set_pos(unsigned x, unsigned y) { (void)x;(void)y; }
void cursor_get_pos(unsigned *x, unsigned *y) { *x = 0; *y = 0; }
void cursor_load(unsigned no, unsigned nr, unsigned *ft) { (void)no;(void)nr;(void)ft; }
void cursor_show(void) {}
void cursor_hide(void) {}
void cursor_swap(void) {}
void cursor_set_direction(enum cursor_direction d) { (void)d; }
enum cursor_direction cursor_get_direction(void) { return CURSOR_DIR_NONE; }
void restart(void) {}
bool input_down(enum input_event_type e) { (void)e; return false; }
void input_wait_until_up(enum input_event_type e) { (void)e; }
void _input_wait_until_up(enum input_event_type e) { (void)e; }
void input_handle_events(void) {}
void map_controller_button_implicitly(int b, enum input_event_type e) { (void)b;(void)e; }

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
bool backlog_has_voice(unsigned no) { (void)no; return false; }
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
int popup_menu_append_submenu(struct menu *m, int i, const char *l, struct menu *s) { (void)m;(void)i;(void)l;(void)s; return 0; }
void popup_menu_set_active(struct menu *m, int id, bool a) { (void)m;(void)id;(void)a; }
void popup_menu_run(struct menu *m, int x, int y) { (void)m;(void)x;(void)y; }
struct movie_context *movie_load(const char *p, const char *a, int w, int h) { (void)p;(void)a;(void)w;(void)h; return NULL; }
void movie_free(struct movie_context *m) { (void)m; }
bool movie_play(struct movie_context *m) { (void)m; return false; }
int movie_draw(struct movie_context *m) { (void)m; return 0; }
bool movie_is_end(struct movie_context *m) { (void)m; return true; }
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
void util_warn_unimplemented(struct param_list *p) { (void)p; }
void util_check_flag_word(struct param_list *p) { (void)p; }
void util_get_text_colors(struct param_list *p) { (void)p; }
const char *_sys_save_name(unsigned no) { (void)no; return "flag00"; }
const char *_sys_save_name_fmt(const char *fmt, unsigned no) { (void)fmt;(void)no; return "flag0"; }
const char *sys_save_name(struct param_list *p) { (void)p; return "flag00"; }
const char *_sys_number_to_string(uint32_t n, unsigned d, bool h) { (void)n;(void)d;(void)h; return "0"; }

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
void dungeon_get_pos(uint16_t *x, uint16_t *y, uint16_t *d) { *x = 0; *y = 0; *d = 0; }
void dungeon_draw(void) {}
uint16_t dungeon_move(enum dungeon_move_command d) { (void)d; return 0; }
void dungeon_set_move_speed(enum dungeon_speed s) { (void)s; }
enum dungeon_speed dungeon_get_move_speed(void) { return 0; }

void isaku_item_window_create(void) {}
void isaku_item_window_update(void) {}
void isaku_item_window_toggle(void) {}
void isaku_item_window_tick(void) {}
bool isaku_item_window_event(SDL_Event *e) { (void)e; return false; }
bool isaku_item_window_is_enabled(void) { return true; }
bool isaku_item_window_is_open(void) { return false; }
void isaku_item_window_get_pos(int *x, int *y, int *w, int *h) { *x = 0; *y = 0; *w = 0; *h = 0; }
void isaku_item_window_get_cursor_pos(int *x, int *y) { *x = 0; *y = 0; }
void isaku_item_window_enable(void) {}
void isaku_item_window_disable(void) {}
void isaku_item_window_get_mouse_state(bool *l, bool *r) { *l = false; *r = false; }
void isaku_item_window_use_overlay(void) {}
void mes_qname_free(mes_qname qname) { (void)qname; }
void menu_define(unsigned a, bool b) { (void)a;(void)b; }
void menu_exec(void) {}
void menu_get_no(unsigned a) { (void)a; }
void classics_palette_set_monochrome(bool m) { (void)m; }
bool classics_palette_is_monochrome(void) { return false; }
void classics_palette_to_monochrome(uint8_t *dst, const uint8_t *src, unsigned n)
{
	(void)dst; (void)src; (void)n;
}
void classics_palette(struct param_list *p) { (void)p; }
void classics_cursor(struct param_list *p) { (void)p; }
void classics_anim(struct param_list *p) { (void)p; }
void classics_audio(struct param_list *p) { (void)p; }
void classics_voice(struct param_list *p) { (void)p; }
void classics_graphics(struct param_list *p) { (void)p; }
void classics_wait(struct param_list *p) { (void)p; }
void classics_set_text_colors(struct param_list *p) { (void)p; }
void classics_farcall(struct param_list *p) { (void)p; }
void classics_get_cursor_segment(struct param_list *p) { (void)p; }
void classics_menu_get_no(struct param_list *p) { (void)p; }
void classics_get_time(struct param_list *p) { (void)p; }
void classics_check_input(struct param_list *p) { (void)p; }
void classics_backlog(struct param_list *p) { (void)p; }
void classics_display(struct param_list *p) { (void)p; }
void classics_savedata(struct param_list *p) { (void)p; }
void classics_get_text_colors(struct param_list *p) { (void)p; }
bool shuusaku_running_cam_event = false;
void schedule_window_init(void) {}
void shuusaku_schedule_window_toggle(void) {}
bool shuusaku_schedule_window_event(SDL_Event *e) { (void)e; return false; }
void shuusaku_schedule_tick(void) {}
void shuusaku_schedule_update(void) {}
void shuusaku_schedule_set_flag(unsigned l, unsigned d, unsigned t, uint8_t f) { (void)l;(void)d;(void)t;(void)f; }
void shuusaku_schedule_set_plan_time(unsigned d, unsigned t) { (void)d;(void)t; }
void shuusaku_schedule_clear_plan(void) {}
void shuusaku_status_init(void) {}
void shuusaku_status_window_toggle(void) {}
bool shuusaku_status_window_event(SDL_Event *e) { (void)e; return false; }
void shuusaku_status_update(void) {}
unsigned shuusaku_menuexec(struct menu_entry *e, unsigned n, unsigned m) { (void)e;(void)n;(void)m; return 0; }
void shuusaku_name_input_screen(uint8_t *a, uint8_t *b) { (void)a;(void)b; }
unsigned shuusaku_scene_viewer_char_select(void) { return 0; }
unsigned shuusaku_scene_viewer_scene_select(enum sched_character a, bool b) { (void)a;(void)b; return 0; }

/* ---- Builder for synthetic RTXTTHK1 binary payloads ---- */
struct kv {
	const char *k;
	size_t klen;
	const char *v;
	size_t vlen;
};

struct byte_buf {
	uint8_t *data;
	size_t len;
	size_t cap;
};

static void bb_push(struct byte_buf *b, const void *src, size_t n)
{
	if (b->len + n > b->cap) {
		size_t ncap = b->cap ? b->cap * 2 : 256;
		while (ncap < b->len + n) ncap *= 2;
		b->data = realloc(b->data, ncap);
		assert(b->data != NULL);
		b->cap = ncap;
	}
	if (n) memcpy(b->data + b->len, src, n);
	b->len += n;
}

static void bb_u32(struct byte_buf *b, uint32_t v)
{
	uint8_t tmp[4];
	le_put32(tmp, 0, v);
	bb_push(b, tmp, 4);
}

static void bb_section(struct byte_buf *b, const struct kv *items, size_t n)
{
	bb_u32(b, (uint32_t)n);
	for (size_t i = 0; i < n; i++) {
		size_t kl = items[i].klen ? items[i].klen : strlen(items[i].k);
		size_t vl = items[i].vlen ? items[i].vlen : strlen(items[i].v);
		bb_u32(b, (uint32_t)kl);
		bb_push(b, items[i].k, kl);
		bb_u32(b, (uint32_t)vl);
		bb_push(b, items[i].v, vl);
	}
}

static struct byte_buf build_rtxtthk1(uint32_t version, uint32_t flags,
                                      const struct kv *sp, size_t nsp,
                                      const struct kv *id, size_t nid,
                                      const struct kv *tx, size_t ntx)
{
	struct byte_buf b = {0};
	bb_push(&b, "RTXTTHK1", 8);
	bb_u32(&b, version);
	bb_u32(&b, flags);
	bb_section(&b, sp, nsp);
	bb_section(&b, id, nid);
	bb_section(&b, tx, ntx);
	return b;
}

static void test_rtxtthk1_parser_and_lookup(const char *fixture_dir)
{
	const char *anomaly = "\xE3\x80\x90Retrom\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91"
	                      "\xE9\xB2\xB7\xE9\xB1\xBC\xE7\x83\xA7\xC2\xB7"
	                      "\xE9\x82\x8B\xE9\x81\xA2\xC2\xB7\xE9\xAA\xA4";
	/* 【Retrom实测】鲷鱼烧·邋遢·骤 */

	const struct kv speakers[] = {
		{ "女性の声", 0, "女人的声音", 0 },
		{ "小暮　健太", 0, "小暮　健太", 0 },
		{ "臭作", 0, "臭作（译）", 0 },
	};
	const char multi_id_key[] = "OPEN.MES\0line_0001";
	const struct kv by_id[] = {
		{ "single_01", 0, "单文件条目", 0 },
		{ multi_id_key, sizeof(multi_id_key) - 1, "多文件条目", 0 },
	};
	const struct kv by_text[] = {
		{ "このディスプレイはカラー表示", 0, "该显示器为彩色显示", 0 },
		{ "最初から始める", 0, "从头开始", 0 },
		{ "《よしよし‥‥大丈夫よ、坊や‥‥。》", 0, anomaly, 0 },
		{ "うっぷ。", 0, "唔呕。", 0 },
		{ "一行目\n二行目", 0, "第一行\n第二行", 0 },
		{ "アーン‥‥アーン‥‥‥‥。", 0, anomaly, 0 },
	};

	struct byte_buf blob = build_rtxtthk1(
		1u, RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY,
		speakers, ARRAY_SIZE(speakers),
		by_id, ARRAY_SIZE(by_id),
		by_text, ARRAY_SIZE(by_text));

	/* 1. Valid load from bytes */
	assert(retrom_text_hook_load_bytes(blob.data, blob.len));
	assert(retrom_text_hook_is_active());
	assert(retrom_text_hook_font_priority());
	assert(retrom_text_hook_speaker_count() == 3);
	assert(retrom_text_hook_by_id_count() == 2);
	assert(retrom_text_hook_by_text_count() == 6);

	/* 2. byId exact lookup including embedded NUL key */
	const char *id1 = retrom_text_hook_lookup_by_id("single_01", 9);
	assert(id1 && strcmp(id1, "单文件条目") == 0);
	const char *id2 = retrom_text_hook_lookup_by_id(multi_id_key, sizeof(multi_id_key) - 1);
	assert(id2 && strcmp(id2, "多文件条目") == 0);
	assert(retrom_text_hook_lookup_by_id("OPEN.MES", 8) == NULL);

	/* 3. Exact + whitespace-preserving lookup (real YU-NO START.MES & MENU.MES strings!) */
	char *tr = retrom_text_hook_translate_utf8("　このディスプレイはカラー表示　");
	assert(tr && strcmp(tr, "　该显示器为彩色显示　") == 0);
	free(tr);

	tr = retrom_text_hook_translate_utf8("　最初から始める");
	assert(tr && strcmp(tr, "　从头开始") == 0);
	free(tr);

	/* 4. Inline 【speaker】body decomposition (real YU-NO OPEN.MES dialogue!) */
	tr = retrom_text_hook_translate_utf8("【女性の声】《よしよし‥‥大丈夫よ、坊や‥‥。》");
	assert(tr != NULL);
	char expected_yuno[256];
	snprintf(expected_yuno, sizeof(expected_yuno), "【女人的声音】%s", anomaly);
	assert(strcmp(tr, expected_yuno) == 0);
	free(tr);

	/* 5. Inline ［speaker］：body decomposition (real Isaku OPENIN.MES dialogue!) */
	tr = retrom_text_hook_translate_utf8("［小暮　健太］：うっぷ。");
	assert(tr && strcmp(tr, "［小暮　健太］：唔呕。") == 0);
	free(tr);

	/* 6. Speaker bracket wrapping/unwrapping */
	tr = retrom_text_hook_translate_utf8("【臭作】");
	assert(tr && strcmp(tr, "【臭作（译）】") == 0);
	free(tr);

	/* 7. CRLF and Shuusaku '％' newline normalization */
	tr = retrom_text_hook_translate_utf8("一行目\r\n二行目");
	assert(tr && strcmp(tr, "第一行\n第二行") == 0);
	free(tr);

	tr = retrom_text_hook_translate_utf8("一行目％二行目");
	assert(tr && strcmp(tr, "第一行\n第二行") == 0);
	free(tr);

	/* 8. Untranslated string returns NULL */
	assert(retrom_text_hook_translate_utf8("未翻訳の文章") == NULL);

	/* 9. Load from file on disk */
	char hook_path[512];
	snprintf(hook_path, sizeof(hook_path), "%s/sample.rtxtthk1", fixture_dir);
	FILE *fp = fopen(hook_path, "wb");
	assert(fp != NULL);
	assert(fwrite(blob.data, 1, blob.len, fp) == blob.len);
	fclose(fp);
	retrom_text_hook_clear();
	assert(!retrom_text_hook_is_active());
	assert(retrom_text_hook_load_file(hook_path));
	assert(retrom_text_hook_font_priority());

	/* 10. Strict rejection tests */
	/* fontPriority = 0 works cleanly */
	struct byte_buf no_fp = build_rtxtthk1(1u, 0u, NULL, 0, NULL, 0, by_text, 1);
	assert(retrom_text_hook_load_bytes(no_fp.data, no_fp.len));
	assert(retrom_text_hook_is_active());
	assert(!retrom_text_hook_font_priority());
	free(no_fp.data);

	/* Bad magic */
	blob.data[7] = '2';
	assert(!retrom_text_hook_load_bytes(blob.data, blob.len));
	assert(!retrom_text_hook_is_active());
	blob.data[7] = '1';

	/* Bad version */
	le_put32(blob.data, 8, 2u);
	assert(!retrom_text_hook_load_bytes(blob.data, blob.len));
	le_put32(blob.data, 8, 1u);

	/* Truncated */
	assert(!retrom_text_hook_load_bytes(blob.data, blob.len - 1));
	assert(!retrom_text_hook_load_bytes(blob.data, 16));

	/* Trailing garbage */
	bb_push(&blob, "X", 1);
	assert(!retrom_text_hook_load_bytes(blob.data, blob.len));
	blob.len -= 1;

	/* Invalid UTF-8 (UTF-16 surrogate ED A0 80) */
	const struct kv bad_utf8[] = { { "k", 1, "\xED\xA0\x80", 3 } };
	struct byte_buf bad = build_rtxtthk1(1u, 1u, NULL, 0, NULL, 0, bad_utf8, 1);
	assert(!retrom_text_hook_load_bytes(bad.data, bad.len));
	free(bad.data);

	/* Reload valid blob for VM tests */
	assert(retrom_text_hook_load_bytes(blob.data, blob.len));
	free(blob.data);
	printf("[PASS] test_rtxtthk1_parser_and_lookup\n");
}

static void test_vm_utf8_interception_and_rendering(void)
{
	const char *anomaly = "\xE3\x80\x90Retrom\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91"
	                      "\xE9\xB2\xB7\xE9\xB1\xBC\xE7\x83\xA7\xC2\xB7"
	                      "\xE9\x82\x8B\xE9\x81\xA2\xC2\xB7\xE9\xAA\xA4";
	/* Expected exact Unicode codepoints for '【Retrom实测】鲷鱼烧·邋遢·骤' */
	const uint32_t expected_cps[] = {
		0x3010, 'R', 'e', 't', 'r', 'o', 'm', 0x5B9E, 0x6D4B, 0x3011,
		0x9CB7, 0x9C7C, 0x70E7, 0x00B7, 0x908B, 0x9062, 0x00B7, 0x9AA4
	};

	/* 1. YU-NO (mult=8, han_line_breaks=true) SJIS dialogue -> UTF-8 Simplified Chinese */
	ai5_text_clear_codepage();
	ai5_text_set_encoding("sjis");
	game = &game_yuno;
	ai5_target_game = GAME_YUNO;
	mes_set_game(GAME_YUNO);
	game->mem_init();
	han_line_breaks = true;
	mem_set_sysvar16(mes_sysvar16_dst_surface, 0);
	mem_set_sysvar16(mes_sysvar16_text_start_x, 2);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 78);
	mem_set_sysvar16(mes_sysvar16_char_space, 16);
	mem_set_sysvar16(mes_sysvar16_line_space, 20);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 2);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 300);

	/* SJIS bytes for "アーン‥‥アーン‥‥‥‥。" */
	string sjis_yuno = utf8_cstring_to_sjis("アーン‥‥アーン‥‥‥‥。", 0);
	reset_drawn();
	game->draw_text_zen(sjis_yuno);
	string_free(sjis_yuno);

	assert(g_drawn_count == ARRAY_SIZE(expected_cps));
	for (unsigned i = 0; i < ARRAY_SIZE(expected_cps); i++) {
		assert(g_drawn[i].ch == expected_cps[i]);
		assert(g_drawn[i].y == 300);
	}
	/* Verify halfwidth ASCII advance (8px) vs fullwidth CJK/punct advance (16px) */
	assert(g_drawn[0].x == 16);             /* 【 at col 2 * 8 */
	assert(g_drawn[1].x == 32);             /* R at col 4 * 8 */
	assert(g_drawn[2].x == 40);             /* e at col 5 * 8 (halfwidth!) */
	assert(g_drawn[7].x == 80);             /* 实 after 6 ASCII chars (col 10 * 8) */
	assert(g_drawn[8].x == 96);             /* 测 (col 12 * 8) */
	assert(g_drawn[13].ch == 0x00B7);       /* · */
	assert(g_drawn[14].x - g_drawn[13].x == 16); /* · advances 1 fullwidth cell */

	/* 2. Line wrapping & explicit '\n' in vm_draw_text_utf8 */
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 2);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 100);
	reset_drawn();
	vm_draw_text_utf8("第一行\n第二行", 8);
	assert(g_drawn_count == 6);
	assert(g_drawn[0].y == 100 && g_drawn[2].y == 100);
	assert(g_drawn[3].x == 16 && g_drawn[3].y == 120);

	/* 3. FLAG_STRLEN in Doukyuusei & Isaku reports display cells (not UTF-8 bytes) */
	assert(retrom_text_hook_utf8_display_cells(anomaly) == 6u + 12u * 2u); /* 6 ASCII + 12 wide = 30 */

	game = &game_doukyuusei;
	ai5_target_game = GAME_DOUKYUUSEI;
	mes_set_game(GAME_DOUKYUUSEI);
	game->mem_init();
	mem_set_var32(11, 0);
	vm_flag_on(FLAG_STRLEN);
	string sjis_cry = utf8_cstring_to_sjis("アーン‥‥アーン‥‥‥‥。", 0);
	game->draw_text_zen(sjis_cry);
	vm_flag_off(FLAG_STRLEN);
	assert(mem_get_var32(11) == 30u);

	game = &game_isaku;
	ai5_target_game = GAME_ISAKU;
	mes_set_game(GAME_ISAKU);
	game->mem_init();
	mem_set_var32(18, 0);
	vm_flag_on(FLAG_STRLEN);
	game->draw_text_zen(sjis_cry);
	vm_flag_off(FLAG_STRLEN);
	assert(mem_get_var32(18) == 30u);

	/* 4. Shuusaku '％' (0x81 0x93) inline newline control code preserved through translation */
	game = &game_shuusaku;
	ai5_target_game = GAME_SHUUSAKU;
	mes_set_game(GAME_SHUUSAKU);
	game->mem_init();
	mem_set_sysvar16(mes_sysvar16_dst_surface, 0);
	mem_set_sysvar16(mes_sysvar16_text_start_x, 4);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 60);
	mem_set_sysvar16(mes_sysvar16_line_space, 24);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 4);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 200);
	string sjis_shuu = utf8_cstring_to_sjis("一行目％二行目", 0);
	reset_drawn();
	shuusaku_draw_text(sjis_shuu);
	string_free(sjis_shuu);
	assert(g_drawn_count == 6);
	assert(g_drawn[0].ch == 0x7B2C && g_drawn[0].y == 200); /* 第 */
	assert(g_drawn[3].ch == 0x7B2C && g_drawn[3].x == 32 && g_drawn[3].y == 224); /* 第 on line 2 */

	/* 5. Aishimai JP-only bitmap font bypass under font_priority=true */
	game = &game_ai_shimai;
	ai5_target_game = GAME_AI_SHIMAI;
	mes_set_game(GAME_AI_SHIMAI);
	game->mem_init();
	mem_set_var4(2002, 0); /* normal FONT.FNT bitmap mode */
	mem_set_var4(2017, 0); /* separate color + mask on surface 7 */
	mem_set_var4(2018, 0); /* greyscale */
	mem_set_sysvar16(mes_sysvar16_text_start_x, 16);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 620);
	mem_set_sysvar16(mes_sysvar16_char_space, 28);
	mem_set_sysvar16(mes_sysvar16_line_space, 32);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 16);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 20);
	gfx.text.size = 16;
	reset_drawn();
	game->draw_text_zen(sjis_cry);
	/* Each codepoint draws twice in separate mode: color at y and opaque mask at y + 256 */
	assert(g_drawn_count == ARRAY_SIZE(expected_cps) * 2);
	for (unsigned i = 0; i < ARRAY_SIZE(expected_cps); i++) {
		assert(g_drawn[i * 2].surface == 7);
		assert(g_drawn[i * 2].ch == expected_cps[i]);
		assert(g_drawn[i * 2].y == 20);
		assert(g_drawn[i * 2 + 1].surface == 7);
		assert(g_drawn[i * 2 + 1].ch == expected_cps[i]);
		assert(g_drawn[i * 2 + 1].y == 20 + 256);
		assert(g_drawn[i * 2 + 1].fg == 0xffffffu);
	}
	assert(gfx.text.size == 16); /* restored cleanly */
	string_free(sjis_cry);

	printf("[PASS] test_vm_utf8_interception_and_rendering\n");
}

static int count_lit_pixels_ft(const char *path, FT_Long face_idx, uint32_t cp, int px_size)
{
	FT_Library lib = NULL;
	assert(FT_Init_FreeType(&lib) == 0);
	FT_Face face = NULL;
	assert(FT_New_Face(lib, path, face_idx, &face) == 0);
	assert(FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px_size) == 0);
	FT_UInt g = FT_Get_Char_Index(face, (FT_ULong)cp);
	assert(g != 0);
	assert(FT_Load_Glyph(face, g, FT_LOAD_RENDER) == 0);
	int lit = 0;
	for (unsigned r = 0; r < face->glyph->bitmap.rows; r++) {
		for (unsigned c = 0; c < face->glyph->bitmap.width; c++) {
			if (face->glyph->bitmap.buffer[r * face->glyph->bitmap.pitch + c] > 64)
				lit++;
		}
	}
	FT_Done_Face(face);
	FT_Done_FreeType(lib);
	return lit;
}

static void test_sc_coverage_probe_and_var_font(const char *repo_root, const char *fixture_dir,
                                              const char *real_noto_path)
{
	/* Verify canonical 24-char SC_COVERAGE_PROBE table */
	const uint32_t expected_probe[24] = {
		0x8FD9, 0x4EEC, 0x8BF4, 0x6CA1, 0x5BF9, 0x8BA9, 0x8FD8, 0x8FDB,
		0x7ED9, 0x8FC7, 0x4F1A, 0x6765, 0x7740, 0x91CC, 0x4E48, 0x4E3A,
		0x79CD, 0x6837, 0x70B9, 0x5934, 0x9CB7, 0x908B, 0x9062, 0x9AA4,
	};
	assert(RETROM_SC_COVERAGE_PROBE_LEN == 24);
	for (unsigned i = 0; i < 24; i++) {
		assert(retrom_sc_coverage_probe[i] == expected_probe[i]);
	}

	/* 1. Embedded JP fonts in repo MUST fail SC_COVERAGE_PROBE and switch to CJK under font_priority=true */
	const char *jp_fonts[] = {
		"fonts/DotGothic16-Regular.ttf",
		"fonts/Kosugi-Regular.ttf",
		"fonts/NotoSansJP-Thin.ttf",
	};
	for (unsigned i = 0; i < ARRAY_SIZE(jp_fonts); i++) {
		char p[512];
		snprintf(p, sizeof(p), "%s/%s", repo_root, jp_fonts[i]);
		struct retrom_font_probe pr = {0};
		assert(retrom_font_probe_file(p, 0, &pr));
		assert(pr.valid && pr.scalable);
		assert(!pr.covers_sc);
		assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_SWITCH_TO_CJK);
		assert(retrom_font_resolve_choice(false, pr.covers_sc, true) == RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK);
	}

	/* 2. Synthetic Full-SC TTF -> preserved under font_priority=true (with CJK per-glyph fallback) */
	char path_buf[512];
	struct retrom_font_probe pr = {0};
	snprintf(path_buf, sizeof(path_buf), "%s/full_sc.ttf", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && pr.scalable && pr.covers_sc);
	assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK);

	/* 3. Synthetic JP-only TTF -> fails SC probe -> switch to CJK under font_priority=true */
	snprintf(path_buf, sizeof(path_buf), "%s/jp_only.ttf", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && pr.scalable && !pr.covers_sc);
	assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_SWITCH_TO_CJK);

	/* 4. Synthetic subset SC TTF missing 鲷/邋/遢 (21/24 probe chars) -> fails SC probe! */
	snprintf(path_buf, sizeof(path_buf), "%s/subset_missing_3.ttf", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && pr.scalable && !pr.covers_sc);
	assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_SWITCH_TO_CJK);
	assert(retrom_font_resolve_choice(false, pr.covers_sc, true) == RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK);

	/* 5. Synthetic TTC collection: face 0 = JP-only, face 1 = Full-SC */
	snprintf(path_buf, sizeof(path_buf), "%s/mixed.ttc", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && !pr.covers_sc);
	assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_SWITCH_TO_CJK);
	assert(retrom_font_probe_file(path_buf, 1, &pr));
	assert(pr.valid && pr.covers_sc);
	assert(retrom_font_resolve_choice(true, pr.covers_sc, true) == RETROM_FONT_KEEP_PRIMARY_WITH_CJK_FALLBACK);

	/* 6. Synthetic Variable Font (wght 100..900, default=100) WITHOUT named instance -> FT_Set_Var_Design_Coordinates */
	snprintf(path_buf, sizeof(path_buf), "%s/var_wght_nameless.ttf", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && pr.scalable && pr.covers_sc);
	assert(pr.has_wght_axis && pr.needs_wght_pin && !pr.has_named_wght400);
	int thin_lit = count_lit_pixels_ft(path_buf, 0, 0x9CB7, 32);
	struct retrom_var_font *vf = retrom_var_font_open_file(path_buf, 0, 32);
	assert(vf != NULL);
	const uint32_t anomaly_cps[] = {
		0x3010, 'R', 'e', 't', 'r', 'o', 'm', 0x5B9E, 0x6D4B, 0x3011,
		0x9CB7, 0x9C7C, 0x70E7, 0x00B7, 0x908B, 0x9062, 0x00B7, 0x9AA4
	};
	for (unsigned i = 0; i < ARRAY_SIZE(anomaly_cps); i++) {
		assert(retrom_var_font_has_glyph(vf, anomaly_cps[i]));
		struct retrom_var_glyph g = {0};
		assert(retrom_var_font_render(vf, anomaly_cps[i], false, &g));
		assert(g.width > 0 && g.rows > 0);
	}
	struct retrom_var_glyph g_pinned = {0};
	assert(retrom_var_font_render(vf, 0x9CB7, false, &g_pinned));
	int pinned_lit = 0;
	for (int r = 0; r < g_pinned.rows; r++)
		for (int c = 0; c < g_pinned.width; c++)
			if (g_pinned.buffer[r * g_pinned.pitch + c] > 64) pinned_lit++;
	assert(pinned_lit > thin_lit);
	retrom_var_font_close(vf);

	/* 7. Synthetic Variable Font WITH named instance for wght=400.0 */
	snprintf(path_buf, sizeof(path_buf), "%s/var_wght_named.ttf", fixture_dir);
	assert(retrom_font_probe_file(path_buf, 0, &pr));
	assert(pr.valid && pr.covers_sc && pr.needs_wght_pin && pr.has_named_wght400);
	assert((pr.pinned_face_index >> 16) == 2); /* 2nd named instance = 400.0 */
	int named_thin_lit = count_lit_pixels_ft(path_buf, 0, 0x9CB7, 32);
	int named_reg_lit = count_lit_pixels_ft(path_buf, pr.pinned_face_index, 0x9CB7, 32);
	assert(named_reg_lit > named_thin_lit);

	/* 8. Real NotoSansSC[wght].ttf (when available on host) */
	if (real_noto_path && real_noto_path[0] && file_exists(real_noto_path)) {
		assert(retrom_font_probe_file(real_noto_path, 0, &pr));
		assert(pr.valid && pr.scalable && pr.covers_sc);
		assert(pr.has_wght_axis && pr.needs_wght_pin && pr.has_named_wght400);
		for (unsigned i = 0; i < ARRAY_SIZE(anomaly_cps); i++) {
			int lit_thin = count_lit_pixels_ft(real_noto_path, 0, anomaly_cps[i], 24);
			int lit_reg = count_lit_pixels_ft(real_noto_path, pr.pinned_face_index, anomaly_cps[i], 24);
			assert(lit_thin > 0 && lit_reg > lit_thin);
		}
		printf("[PASS] real NotoSansSC[wght].ttf verified (named_inst=%ld, all anomaly glyphs crisp at wght=400)\n",
		       pr.pinned_face_index >> 16);
	}

	printf("[PASS] test_sc_coverage_probe_and_var_font\n");
}

static void assert_no_horizontal_overlap(const char *label, unsigned start_idx, unsigned count,
                                         bool check_cjk_pairs)
{
	int prev_y = -1;
	int prev_right = -10000;
	uint32_t prev_cp = 0;
	for (unsigned i = start_idx; i < start_idx + count; i++) {
		const struct drawn_glyph *g = &g_drawn[i];
		if (g->ink_right <= g->ink_left)
			continue; /* whitespace */
		if (g->y != prev_y) {
			prev_y = g->y;
			prev_right = g->ink_right;
			prev_cp = g->ch;
			continue;
		}
		/* Always assert zero overlap whenever either glyph is ASCII/halfwidth;
		 * in normal weight also assert zero overlap across all CJK pairs. */
		bool involves_ascii = !ai5_unicode_is_zenkaku(prev_cp) || !ai5_unicode_is_zenkaku(g->ch);
		if (involves_ascii || check_cjk_pairs) {
			if (prev_right > g->ink_left) {
				fprintf(stderr, "OVERLAP in %s: U+%04X [%d) > U+%04X [%d) at y=%d\n",
				        label, prev_cp, prev_right, g->ch, g->ink_left, g->y);
				assert(prev_right <= g->ink_left);
			}
		}
		prev_right = g->ink_right;
		prev_cp = g->ch;
	}
}

static void verify_mixed_strings_under_active_metrics(const char *mode_label, bool check_cjk_pairs)
{
	const char *menu_str = "\xE3\x80\x80\xE5\xBD\xA9\xE8\x89\xB2\xE6\x98\xBE\xE7\xA4\xBA\xE5\x99\xA8"
	                       "\xEF\xBC\x88Retrom\xEF\xBC\x89\xE3\x80\x80"; /* 　彩色显示器（Retrom）　 */
	const char *anomaly = "\xE3\x80\x90Retrom\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91"
	                      "\xE9\xB2\xB7\xE9\xB1\xBC\xE7\x83\xA7\xC2\xB7"
	                      "\xE9\x82\x8B\xE9\x81\xA2\xC2\xB7\xE9\xAA\xA4"; /* 【Retrom实测】鲷鱼烧·邋遢·骤 */
	const char *wide_ascii = "\xEF\xBC\x88WMwmKVYfjrvy/\\\xEF\xBC\x89";

	/* 1. YU-NO START.MES display menu (mult=8, 256px bar = cols 24..56) */
	game = &game_yuno;
	ai5_target_game = GAME_YUNO;
	mes_set_game(GAME_YUNO);
	game->mem_init();
	han_line_breaks = true;
	mem_set_sysvar16(mes_sysvar16_dst_surface, 0);
	mem_set_sysvar16(mes_sysvar16_text_start_x, 24);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 56); /* 32*8 = 256px menu bar */
	mem_set_sysvar16(mes_sysvar16_char_space, 16);
	mem_set_sysvar16(mes_sysvar16_line_space, 20);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 24);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 200);

	reset_drawn();
	vm_draw_text_utf8(menu_str, 8);
	assert(g_drawn_count == 15);
	for (unsigned i = 0; i < g_drawn_count; i++) {
		assert(g_drawn[i].y == 200); /* fits cleanly on one line inside 256px bar */
		assert(g_drawn[i].ink_right <= 56 * 8);
	}
	assert_no_horizontal_overlap(mode_label, 0, g_drawn_count, check_cjk_pairs);
	/* Specifically verify 'm' (idx 12) does not collide with '）' (idx 13) */
	assert(g_drawn[12].ch == 'm' && g_drawn[13].ch == 0xFF09u);
	assert(g_drawn[12].ink_right <= g_drawn[13].ink_left);

	/* 2. YU-NO OPEN.MES anomaly string '【Retrom实测】鲷鱼烧·邋遢·骤' */
	mem_set_sysvar16(mes_sysvar16_text_start_x, 4);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 76);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 4);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 300);
	reset_drawn();
	vm_draw_text_utf8(anomaly, 8);
	assert(g_drawn_count == 18);
	assert_no_horizontal_overlap(mode_label, 0, g_drawn_count, check_cjk_pairs);
	assert(g_drawn[6].ch == 'm' && g_drawn[7].ch == 0x5B9Eu);
	assert(g_drawn[6].ink_right <= g_drawn[7].ink_left);

	/* 3. Worst-case wide & overhanging ASCII glyphs */
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 4);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 320);
	reset_drawn();
	vm_draw_text_utf8(wide_ascii, 8);
	assert_no_horizontal_overlap(mode_label, 0, g_drawn_count, check_cjk_pairs);

	/* 4. Tight wrap boundary: wide 'm' near end_px wraps cleanly instead of overflowing */
	mem_set_sysvar16(mes_sysvar16_text_start_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 7); /* 56px wide -> "Retro" fits, 'm' (15px) must wrap */
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 100);
	reset_drawn();
	vm_draw_text_utf8("Retrom", 8);
	assert(g_drawn_count == 6);
	assert(g_drawn[5].ch == 'm');
	assert(g_drawn[5].y == 120 && g_drawn[5].x == 0);
	assert_no_horizontal_overlap(mode_label, 0, g_drawn_count, check_cjk_pairs);

	/* 5. Consecutive draw calls across ASCII->CJK boundary never collide due to ceiling column writeback */
	mem_set_sysvar16(mes_sysvar16_text_start_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 40);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 100);
	reset_drawn();
	vm_draw_text_utf8("Retrom", 8);
	unsigned split_idx = g_drawn_count;
	vm_draw_text_utf8("\xE5\xAE\x9E\xE6\xB5\x8B", 8); /* 实测 */
	assert(g_drawn[split_idx - 1].ch == 'm');
	assert(g_drawn[split_idx].ch == 0x5B9Eu);
	assert(g_drawn[split_idx - 1].ink_right <= g_drawn[split_idx].ink_left);

	/* 6. Untranslated halfwidth ASCII under font_priority=true also avoids overlap via vm_draw_text */
	mem_set_sysvar16(mes_sysvar16_text_start_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_end_x, 40);
	mem_set_sysvar16(mes_sysvar16_text_cursor_x, 0);
	mem_set_sysvar16(mes_sysvar16_text_cursor_y, 140);
	reset_drawn();
	vm_draw_text("Windows/Retrom", 8);
	assert(g_drawn_count == 14);
	assert_no_horizontal_overlap(mode_label, 0, g_drawn_count, check_cjk_pairs);
}

static void test_mixed_cjk_ascii_zero_overlap(const char *real_noto_path)
{
	/* Always test synthetic proportional ASCII+CJK metrics (Normal & Bold, CI-independent) */
	g_metric_face = NULL;
	g_metric_bold_overhang = 0;
	g_use_synth_prop_metrics = true;
	verify_mixed_strings_under_active_metrics("synthetic-proportional-normal", true);
	g_metric_bold_overhang = 1;
	verify_mixed_strings_under_active_metrics("synthetic-proportional-bold", false);
	g_metric_bold_overhang = 0;
	g_use_synth_prop_metrics = false;

	/* Also verify with real FreeType + real NotoSansSC[wght].ttf (wght=400.0, Normal & Bold) */
	if (real_noto_path && real_noto_path[0] && file_exists(real_noto_path)) {
		struct retrom_font_probe pr = {0};
		assert(retrom_font_probe_file(real_noto_path, 0, &pr));
		assert(pr.has_named_wght400);

		FT_Library lib = NULL;
		assert(FT_Init_FreeType(&lib) == 0);
		FT_Face face = NULL;
		assert(FT_New_Face(lib, real_noto_path, pr.pinned_face_index, &face) == 0);
		assert(FT_Set_Char_Size(face, 0, 16 * 64, 0, 0) == 0);

		g_metric_face = face;
		g_metric_bold_overhang = 0;
		verify_mixed_strings_under_active_metrics("NotoSansSC-wght400-normal", true);

		g_metric_bold_overhang = 1;
		verify_mixed_strings_under_active_metrics("NotoSansSC-wght400-bold", false);

		g_metric_face = NULL;
		g_metric_bold_overhang = 0;
		FT_Done_Face(face);
		FT_Done_FreeType(lib);
	}

	printf("[PASS] test_mixed_cjk_ascii_zero_overlap\n");
}

int main(int argc, char **argv)
{
	assert(argc >= 3);
	const char *repo_root = argv[1];
	const char *fixture_dir = argv[2];
	const char *real_noto = argc >= 4 ? argv[3] : "";
	test_rtxtthk1_parser_and_lookup(fixture_dir);
	test_vm_utf8_interception_and_rendering();
	test_mixed_cjk_ascii_zero_overlap(real_noto);
	test_sc_coverage_probe_and_var_font(repo_root, fixture_dir, real_noto);
	puts("ALL AI5WIN RETROM TEXT HOOK & FONT COVERAGE TESTS PASSED");
	return 0;
}
