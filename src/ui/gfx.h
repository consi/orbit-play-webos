// SPDX-License-Identifier: AGPL-3.0-only
// Drawing on a 1920x1080 logical canvas with SDL's GPU renderer: cached text
// textures, flat pixel-style shapes and the Orbit Play brand images.
#pragma once
#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct
{
	uint8_t r, g, b, a;
} Color;

// Orbit Play's "Bit Press" palette
#define C_INK     ((Color){ 0x35, 0x23, 0x34, 0xff })
#define C_SURFACE ((Color){ 0x30, 0x21, 0x2f, 0xff })
#define C_CREAM   ((Color){ 0xf4, 0xeb, 0xd4, 0xff })
#define C_YELLOW  ((Color){ 0xf0, 0xef, 0x64, 0xff })
#define C_MUTED   ((Color){ 0xd1, 0xbe, 0xcd, 0xff })
#define C_LINE    ((Color){ 0x77, 0x62, 0x75, 0xff })
#define C_ERROR   ((Color){ 0xff, 0xb4, 0x9a, 0xff })
#define C_FIELD   ((Color){ 0x24, 0x19, 0x23, 0xff })
#define C_SHADOW  ((Color){ 0x17, 0x10, 0x18, 0xff })
#define C_DIM     ((Color){ 0x16, 0x0f, 0x19, 0xd9 })
#define C_ERROR_BG ((Color){ 0x3d, 0x22, 0x26, 0xff })
#define C_FOCUS   ((Color){ 0x45, 0x30, 0x43, 0xff }) // fill of the focused row
#define C_ROW     ((Color){ 0x24, 0x19, 0x23, 0xe6 }) // tint of a row at rest: readable over the artwork
#define C_GLASS   ((Color){ 0x16, 0x0f, 0x19, 0xc8 }) // behind text over the game

typedef enum
{
	F_HERO,   // Pixelify 64: title menu
	F_TITLE,  // Pixelify 52: screen titles
	F_HEAD,   // Pixelify 36: section heads, buttons
	F_LABEL,  // Pixelify 30
	F_BODY,   // LG Smart UI 30: explanations
	F_SMALL,  // LG Smart UI 24
	F_NUM,    // LG Smart UI SemiBold 36: addresses, numbers
	F_VALUE,  // LG Smart UI SemiBold 28: numeric values in rows
	F_DIGIT,  // LG Smart UI SemiBold 72: code entry
	F_COUNT
} FontId;

typedef enum { IMG_BACKGROUND, IMG_WORDMARK, IMG_MARK, IMG_COUNT } ImageId;

enum { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };

bool gfx_init(SDL_Renderer *r, const char *asset_dir);
void gfx_shutdown(void);
void gfx_frame_end(void);
SDL_Renderer *gfx_renderer(void);

int gfx_text(FontId f, const char *s, int x, int y, Color c, int align);
int gfx_text_w(FontId f, const char *s);
int gfx_font_h(FontId f);
// Word-wrapped text; returns the height used.
int gfx_wrap(FontId f, const char *s, int x, int y, int w, Color c, int align);
int gfx_wrap_h(FontId f, const char *s, int w); // the height gfx_wrap would use
// Text cut with an ellipsis to fit max_w.
int gfx_text_fit(FontId f, const char *s, int x, int y, int max_w, Color c, int align);

void gfx_fill(int x, int y, int w, int h, Color c);
void gfx_box(int x, int y, int w, int h, int t, Color c);
void gfx_image(ImageId id, int x, int y, int w, int h);
void gfx_wordmark(int cx, int y, int w);
void gfx_spinner(int x, int y, int cell, uint64_t t);
