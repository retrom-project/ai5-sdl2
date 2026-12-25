#ifndef AI5_TEST_STUB_SDL_H
#define AI5_TEST_STUB_SDL_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

typedef uint8_t Uint8;
typedef uint32_t Uint32;

typedef struct SDL_Color {
	uint8_t r;
	uint8_t g;
	uint8_t b;
	uint8_t a;
} SDL_Color;

typedef struct SDL_Palette {
	int ncolors;
	SDL_Color *colors;
} SDL_Palette;

typedef struct SDL_PixelFormat {
	uint32_t format;
	SDL_Palette *palette;
	uint8_t BytesPerPixel;
} SDL_PixelFormat;

typedef struct SDL_Rect {
	int x;
	int y;
	int w;
	int h;
} SDL_Rect;

typedef struct SDL_Point {
	int x;
	int y;
} SDL_Point;

typedef struct SDL_Surface {
	SDL_PixelFormat *format;
	int w;
	int h;
	int pitch;
	void *pixels;
} SDL_Surface;

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;

typedef struct SDL_MouseButtonEvent {
	uint32_t type;
	uint32_t windowID;
	uint8_t button;
	uint8_t state;
} SDL_MouseButtonEvent;

typedef struct SDL_TextInputEvent {
	uint32_t type;
	char text[32];
} SDL_TextInputEvent;

typedef struct SDL_TextEditingEvent {
	uint32_t type;
	char text[32];
	int32_t start;
	int32_t length;
} SDL_TextEditingEvent;

typedef struct SDL_Keysym {
	int32_t sym;
} SDL_Keysym;

typedef struct SDL_KeyboardEvent {
	uint32_t type;
	SDL_Keysym keysym;
} SDL_KeyboardEvent;

typedef union SDL_Event {
	uint32_t type;
	SDL_MouseButtonEvent button;
	SDL_TextInputEvent text;
	SDL_TextEditingEvent edit;
	SDL_KeyboardEvent key;
} SDL_Event;

#define SDL_FALSE 0
#define SDL_TRUE 1
#define SDL_PIXELFORMAT_RGBA32 0x16462004u
#define SDL_PIXELFORMAT_RGB24 0x17101803u
#define SDL_TEXTUREACCESS_STATIC 0
#define SDL_BLENDMODE_BLEND 1
#define SDL_ALPHA_OPAQUE 255
#define SDL_PRESSED 1
#define SDL_KEYDOWN 0x300u
#define SDL_TEXTEDITING 0x302u
#define SDL_TEXTINPUT 0x303u
#define SDL_MOUSEBUTTONDOWN 0x401u
#define SDL_MOUSEBUTTONUP 0x402u
#define SDLK_SPACE ' '
#define SDLK_F1 0x4000003au
#define SDL_BUTTON_LEFT 1
#define SDL_BUTTON_RIGHT 3
#define SDL_CONTROLLER_BUTTON_BACK 4
#define SDL_CONTROLLER_BUTTON_START 6
#define SDL_MUSTLOCK(s) (0)

static inline const char *SDL_GetError(void) { return "stub"; }
static inline int SDL_LockSurface(SDL_Surface *s) { (void)s; return 0; }
static inline void SDL_UnlockSurface(SDL_Surface *s) { (void)s; }
static inline int SDL_SetColorKey(SDL_Surface *s, int flag, uint32_t key) { (void)s;(void)flag;(void)key; return 0; }
static inline void SDL_GetWindowPosition(SDL_Window *w, int *x, int *y) { (void)w; if (x) *x = 0; if (y) *y = 0; }
static inline uint32_t SDL_GetMouseState(int *x, int *y) { if (x) *x = 0; if (y) *y = 0; return 0; }
static inline void SDL_StartTextInput(void) {}
static inline void SDL_StopTextInput(void) {}
static inline SDL_Surface *SDL_CreateRGBSurfaceWithFormat(uint32_t flags, int w, int h, int depth, uint32_t format)
{
	(void)flags; (void)w; (void)h; (void)depth; (void)format;
	return NULL;
}
static inline void SDL_FreeSurface(SDL_Surface *s) { (void)s; }
static inline int SDL_SetPaletteColors(SDL_Palette *p, const SDL_Color *c, int first, int n)
{
	(void)p; (void)c; (void)first; (void)n;
	return 0;
}
static inline int SDL_BlitScaled(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr)
{
	(void)src; (void)sr; (void)dst; (void)dr;
	return 0;
}
static inline int SDL_RenderClear(SDL_Renderer *r) { (void)r; return 0; }
static inline int SDL_SetRenderDrawColor(SDL_Renderer *r, uint8_t red, uint8_t g, uint8_t b, uint8_t a)
{
	(void)r; (void)red; (void)g; (void)b; (void)a;
	return 0;
}
static inline int SDL_RenderDrawRect(SDL_Renderer *r, const SDL_Rect *rect) { (void)r; (void)rect; return 0; }

static inline uint32_t SDL_MapRGB(const SDL_PixelFormat *fmt, uint8_t r, uint8_t g, uint8_t b)
{
	(void)fmt;
	return 0xff000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static inline uint32_t SDL_MapRGBA(const SDL_PixelFormat *fmt, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	(void)fmt;
	return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static inline int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rect, uint32_t color)
{
	if (!dst || !dst->pixels)
		return 0;
	int x0 = rect ? rect->x : 0;
	int y0 = rect ? rect->y : 0;
	int w = rect ? rect->w : dst->w;
	int h = rect ? rect->h : dst->h;
	if (x0 < 0) { w += x0; x0 = 0; }
	if (y0 < 0) { h += y0; y0 = 0; }
	if (x0 + w > dst->w) w = dst->w - x0;
	if (y0 + h > dst->h) h = dst->h - y0;
	for (int y = y0; y < y0 + h; y++) {
		uint32_t *row = (uint32_t*)((uint8_t*)dst->pixels + y * dst->pitch);
		for (int x = x0; x < x0 + w; x++)
			row[x] = color;
	}
	return 0;
}

static inline int SDL_BlitSurface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr)
{
	(void)src; (void)sr; (void)dst; (void)dr;
	return 0;
}

static inline SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, uint32_t f, int a, int w, int h)
{
	(void)r; (void)f; (void)a; (void)w; (void)h;
	return (SDL_Texture*)1;
}
static inline void SDL_DestroyTexture(SDL_Texture *t) { (void)t; }
static inline int SDL_SetTextureBlendMode(SDL_Texture *t, int m) { (void)t; (void)m; return 0; }
static inline int SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *r, const void *p, int pitch)
{
	(void)t; (void)r; (void)p; (void)pitch;
	return 0;
}
static inline int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d)
{
	(void)r; (void)t; (void)s; (void)d;
	return 0;
}
static inline void SDL_RenderPresent(SDL_Renderer *r) { (void)r; }

#endif
