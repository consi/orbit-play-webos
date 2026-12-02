// SPDX-License-Identifier: AGPL-3.0-only
#include "ui/gfx.h"
#include "core/log.h"

#include <SDL_image.h>
#include <SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CACHE_SIZE 384

typedef struct
{
	bool used;
	uint32_t hash;
	FontId font;
	Color color;
	char *text;
	SDL_Texture *tex;
	int w, h;
	uint32_t last;
} CacheEntry;

static SDL_Renderer *g_r;
static TTF_Font *g_fonts[F_COUNT];
static SDL_Texture *g_images[IMG_COUNT];
static int g_img_w[IMG_COUNT], g_img_h[IMG_COUNT];
static CacheEntry g_cache[CACHE_SIZE];
static uint32_t g_frame;

static TTF_Font *open_font(const char *const *paths, int size)
{
	for(int i = 0; paths[i]; i++)
	{
		TTF_Font *f = TTF_OpenFont(paths[i], size);
		if(f)
			return f;
	}
	log_msg("gfx: no font for size %d (%s)", size, TTF_GetError());
	return NULL;
}

bool gfx_init(SDL_Renderer *r, const char *asset_dir)
{
	g_r = r;
	if(TTF_Init() != 0)
	{
		log_msg("gfx: TTF_Init: %s", TTF_GetError());
		return false;
	}
	IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);
	char pixel[512];
	snprintf(pixel, sizeof(pixel), "%s/PixelifySans.ttf", asset_dir);
	const char *pix[] = { pixel, "/usr/share/fonts/LG_Smart_UI-SemiBold.ttf", NULL };
	const char *body[] = { "/usr/share/fonts/LG_Smart_UI-Regular.ttf", "/usr/share/fonts/DroidSans.ttf", pixel, NULL };
	const char *semi[] = { "/usr/share/fonts/LG_Smart_UI-SemiBold.ttf", "/usr/share/fonts/LG_Smart_UI-Bold.ttf",
	                       "/usr/share/fonts/DroidSans.ttf", pixel, NULL };
	g_fonts[F_HERO] = open_font(pix, 64);
	g_fonts[F_TITLE] = open_font(pix, 52);
	g_fonts[F_HEAD] = open_font(pix, 36);
	g_fonts[F_LABEL] = open_font(pix, 30);
	g_fonts[F_BODY] = open_font(body, 30);
	g_fonts[F_SMALL] = open_font(body, 24);
	g_fonts[F_NUM] = open_font(semi, 36);
	g_fonts[F_VALUE] = open_font(semi, 28);
	g_fonts[F_DIGIT] = open_font(semi, 72);
	for(int i = 0; i < F_COUNT; i++)
		if(!g_fonts[i])
			return false;

	const char *names[IMG_COUNT] = { "background.jpg", "wordmark.png", "mark.png" };
	for(int i = 0; i < IMG_COUNT; i++)
	{
		char path[512];
		snprintf(path, sizeof(path), "%s/%s", asset_dir, names[i]);
		SDL_Surface *s = IMG_Load(path);
		if(!s)
		{
			log_msg("gfx: %s: %s", path, IMG_GetError());
			continue;
		}
		g_images[i] = SDL_CreateTextureFromSurface(r, s);
		g_img_w[i] = s->w;
		g_img_h[i] = s->h;
		SDL_FreeSurface(s);
	}
	return true;
}

void gfx_shutdown(void)
{
	for(int i = 0; i < CACHE_SIZE; i++)
		if(g_cache[i].used)
		{
			SDL_DestroyTexture(g_cache[i].tex);
			free(g_cache[i].text);
		}
	memset(g_cache, 0, sizeof(g_cache));
	for(int i = 0; i < IMG_COUNT; i++)
		if(g_images[i])
			SDL_DestroyTexture(g_images[i]);
	for(int i = 0; i < F_COUNT; i++)
		if(g_fonts[i])
			TTF_CloseFont(g_fonts[i]);
	TTF_Quit();
	IMG_Quit();
}

SDL_Renderer *gfx_renderer(void) { return g_r; }

void gfx_frame_end(void) { g_frame++; }

static uint32_t hash_key(FontId f, Color c, const char *s)
{
	uint32_t h = 2166136261u ^ (uint32_t)f ^ ((uint32_t)c.r << 8) ^ ((uint32_t)c.g << 16) ^ ((uint32_t)c.b << 24) ^ c.a;
	for(; *s; s++)
		h = (h ^ (uint8_t)*s) * 16777619u;
	return h;
}

static CacheEntry *cached(FontId f, const char *s, Color c)
{
	if(!s || !*s || !g_fonts[f])
		return NULL;
	uint32_t h = hash_key(f, c, s);
	uint32_t slot = h % CACHE_SIZE;
	CacheEntry *victim = NULL;
	for(int probe = 0; probe < 8; probe++)
	{
		CacheEntry *e = &g_cache[(slot + (uint32_t)probe) % CACHE_SIZE];
		if(e->used && e->hash == h && e->font == f && !memcmp(&e->color, &c, sizeof(c)) && !strcmp(e->text, s))
		{
			e->last = g_frame;
			return e;
		}
		if(!e->used)
		{
			if(!victim || victim->used)
				victim = e;
		}
		else if(!victim || (victim->used && e->last < victim->last))
			victim = e;
	}
	if(victim->used)
	{
		SDL_DestroyTexture(victim->tex);
		free(victim->text);
		victim->used = false;
	}
	SDL_Color sc = { c.r, c.g, c.b, 255 };
	SDL_Surface *surf = TTF_RenderUTF8_Blended(g_fonts[f], s, sc);
	if(!surf)
		return NULL;
	SDL_Texture *tex = SDL_CreateTextureFromSurface(g_r, surf);
	int w = surf->w, h2 = surf->h;
	SDL_FreeSurface(surf);
	if(!tex)
		return NULL;
	SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
	if(c.a != 255)
		SDL_SetTextureAlphaMod(tex, c.a);
	*victim = (CacheEntry){ .used = true, .hash = h, .font = f, .color = c, .text = strdup(s), .tex = tex, .w = w,
	                        .h = h2, .last = g_frame };
	return victim;
}

int gfx_text_w(FontId f, const char *s)
{
	int w = 0, h = 0;
	if(s && *s && g_fonts[f])
		TTF_SizeUTF8(g_fonts[f], s, &w, &h);
	return w;
}

int gfx_font_h(FontId f) { return g_fonts[f] ? TTF_FontHeight(g_fonts[f]) : 0; }

int gfx_text(FontId f, const char *s, int x, int y, Color c, int align)
{
	CacheEntry *e = cached(f, s, c);
	if(!e)
		return 0;
	if(align == ALIGN_CENTER)
		x -= e->w / 2;
	else if(align == ALIGN_RIGHT)
		x -= e->w;
	SDL_Rect dst = { x, y, e->w, e->h };
	SDL_RenderCopy(g_r, e->tex, NULL, &dst);
	return e->w;
}

int gfx_text_fit(FontId f, const char *s, int x, int y, int max_w, Color c, int align)
{
	if(gfx_text_w(f, s) <= max_w)
		return gfx_text(f, s, x, y, c, align);
	char buf[512];
	size_t n = strlen(s);
	if(n >= sizeof(buf) - 4)
		n = sizeof(buf) - 4;
	while(n > 0)
	{
		// back up to a UTF-8 boundary
		do
			n--;
		while(n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80);
		memcpy(buf, s, n);
		strcpy(buf + n, "…");
		if(gfx_text_w(f, buf) <= max_w)
			break;
	}
	return gfx_text(f, buf, x, y, c, align);
}

static int wrap(FontId f, const char *s, int x, int y, int w, Color c, int align, bool draw)
{
	if(!s || !*s)
		return 0;
	int lh = gfx_font_h(f) + gfx_font_h(f) / 4;
	int used = 0;
	char line[512];
	const char *p = s;
	while(*p)
	{
		// take words while they fit
		size_t best = 0;
		size_t i = 0;
		for(;;)
		{
			while(p[i] && p[i] != ' ' && p[i] != '\n')
				i++;
			if(i >= sizeof(line))
				break;
			memcpy(line, p, i);
			line[i] = 0;
			if(gfx_text_w(f, line) > w && best)
				break;
			best = i;
			if(!p[i] || p[i] == '\n')
				break;
			i++;
		}
		if(!best)
			best = i < sizeof(line) ? i : sizeof(line) - 1;
		memcpy(line, p, best);
		line[best] = 0;
		int lx = align == ALIGN_CENTER ? x + w / 2 : align == ALIGN_RIGHT ? x + w : x;
		if(draw)
			gfx_text(f, line, lx, y + used, c, align);
		used += lh;
		p += best;
		if(*p == ' ' || *p == '\n')
			p++;
	}
	return used;
}

int gfx_wrap(FontId f, const char *s, int x, int y, int w, Color c, int align) { return wrap(f, s, x, y, w, c, align, true); }

int gfx_wrap_h(FontId f, const char *s, int w) { return wrap(f, s, 0, 0, w, C_INK, ALIGN_LEFT, false); }

void gfx_fill(int x, int y, int w, int h, Color c)
{
	SDL_SetRenderDrawBlendMode(g_r, c.a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
	SDL_SetRenderDrawColor(g_r, c.r, c.g, c.b, c.a);
	SDL_Rect rc = { x, y, w, h };
	SDL_RenderFillRect(g_r, &rc);
}

void gfx_box(int x, int y, int w, int h, int t, Color c)
{
	gfx_fill(x, y, w, t, c);
	gfx_fill(x, y + h - t, w, t, c);
	gfx_fill(x, y + t, t, h - 2 * t, c);
	gfx_fill(x + w - t, y + t, t, h - 2 * t, c);
}

void gfx_image(ImageId id, int x, int y, int w, int h)
{
	if(!g_images[id])
		return;
	SDL_Rect dst = { x, y, w, h };
	SDL_RenderCopy(g_r, g_images[id], NULL, &dst);
}

void gfx_wordmark(int cx, int y, int w)
{
	if(!g_images[IMG_WORDMARK])
	{
		gfx_text(F_HERO, "ORBIT PLAY", cx, y, C_CREAM, ALIGN_CENTER);
		return;
	}
	// The artwork has transparent margins; show its lettering band (as the desktop app does).
	int iw = g_img_w[IMG_WORDMARK], ih = g_img_h[IMG_WORDMARK];
	SDL_Rect src = { 0, ih * 18785 / 100000, iw, ih * 452 / 724 };
	int h = w * src.h / iw;
	SDL_Rect dst = { cx - w / 2, y, w, h };
	SDL_RenderCopy(g_r, g_images[IMG_WORDMARK], &src, &dst);
}

// The Orbit "O" as a ring of pixels chasing each other.
void gfx_spinner(int x, int y, int cell, uint64_t t)
{
	static const int ring[8][2] = { { 1, 0 }, { 2, 0 }, { 2, 1 }, { 2, 2 }, { 1, 2 }, { 0, 2 }, { 0, 1 }, { 0, 0 } };
	int head = (int)((t / 110) % 8);
	for(int i = 0; i < 8; i++)
	{
		int age = (head - i + 8) % 8;
		Color c = age == 0 ? C_YELLOW : age < 3 ? C_CREAM : C_LINE;
		gfx_fill(x + ring[i][0] * (cell + 3), y + ring[i][1] * (cell + 3), cell, cell, c);
	}
}
