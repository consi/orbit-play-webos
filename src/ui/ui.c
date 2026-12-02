// SPDX-License-Identifier: AGPL-3.0-only
#include "ui/ui.h"

#include <stdlib.h>
#include <string.h>

#define MAX_ITEMS 160
#define QUEUE 32

typedef struct
{
	int id;
	Rect r;
	bool adjustable;
} Item;

static struct
{
	Item prev[MAX_ITEMS], cur[MAX_ITEMS];
	int nprev, ncur;
	UiScreenState *st;
	uint64_t t;

	Nav navq[QUEUE];
	int nnav;
	char digits[QUEUE];
	int ndigits;
	int wheel;
	bool pointer_moved, pointer_click;
	int px, py;
	bool dirty;

	// results for this frame
	int activate_id;
	int adjust_id, adjust_dir;
	Nav taken[QUEUE];
	int ntaken;
	uint64_t focus_changed_at;
} U = { .activate_id = -1, .adjust_id = -1 };

void ui_input_nav(Nav n)
{
	if(U.nnav < QUEUE)
		U.navq[U.nnav++] = n;
	U.dirty = true;
}

void ui_input_digit(char d)
{
	if(U.ndigits < QUEUE)
		U.digits[U.ndigits++] = d;
	U.dirty = true;
}

void ui_input_pointer(int x, int y, bool click)
{
	U.px = x;
	U.py = y;
	U.pointer_moved = true;
	U.pointer_click |= click;
	U.dirty = true;
}

void ui_input_wheel(int dy)
{
	U.wheel += dy;
	U.dirty = true;
}

bool ui_dirty(void) { return U.dirty; }

static bool inside(Rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static const Item *find_prev(int id)
{
	for(int i = 0; i < U.nprev; i++)
		if(U.prev[i].id == id)
			return &U.prev[i];
	return NULL;
}

// The nearest item in a direction, preferring ones that overlap on the other axis.
static int spatial(const Item *from, Nav dir)
{
	int fx = from->r.x + from->r.w / 2, fy = from->r.y + from->r.h / 2;
	long best = -1;
	int best_id = -1;
	for(int i = 0; i < U.nprev; i++)
	{
		const Item *c = &U.prev[i];
		if(c->id == from->id)
			continue;
		int cx = c->r.x + c->r.w / 2, cy = c->r.y + c->r.h / 2;
		long primary, secondary;
		bool overlap;
		switch(dir)
		{
			case NAV_UP:
				if(cy >= fy || c->r.y + c->r.h > from->r.y + from->r.h / 2) continue;
				primary = from->r.y - (c->r.y + c->r.h);
				overlap = c->r.x < from->r.x + from->r.w && from->r.x < c->r.x + c->r.w;
				secondary = labs((long)(cx - fx));
				break;
			case NAV_DOWN:
				if(cy <= fy || c->r.y < from->r.y + from->r.h / 2) continue;
				primary = c->r.y - (from->r.y + from->r.h);
				overlap = c->r.x < from->r.x + from->r.w && from->r.x < c->r.x + c->r.w;
				secondary = labs((long)(cx - fx));
				break;
			case NAV_LEFT:
				if(cx >= fx || c->r.x + c->r.w > from->r.x + from->r.w / 2) continue;
				primary = from->r.x - (c->r.x + c->r.w);
				overlap = c->r.y < from->r.y + from->r.h && from->r.y < c->r.y + c->r.h;
				secondary = labs((long)(cy - fy));
				break;
			case NAV_RIGHT:
				if(cx <= fx || c->r.x < from->r.x + from->r.w / 2) continue;
				primary = c->r.x - (from->r.x + from->r.w);
				overlap = c->r.y < from->r.y + from->r.h && from->r.y < c->r.y + c->r.h;
				secondary = labs((long)(cy - fy));
				break;
			default:
				continue;
		}
		if(primary < 0)
			primary = 0;
		long score = primary + (overlap ? secondary / 8 : secondary * 3 + 400);
		if(best < 0 || score < best)
		{
			best = score;
			best_id = c->id;
		}
	}
	return best_id;
}

void ui_begin(UiScreenState *st, uint64_t t)
{
	U.st = st;
	U.t = t;
	U.activate_id = U.adjust_id = -1;
	U.adjust_dir = 0;
	U.ntaken = 0;
	if(!st->entered)
	{
		// A new screen: no stale rectangles from the previous one.
		U.nprev = 0;
	}
	if(U.pointer_moved)
	{
		for(int i = U.nprev - 1; i >= 0; i--)
			if(inside(U.prev[i].r, U.px, U.py))
			{
				if(st->focus != U.prev[i].id)
					U.focus_changed_at = t;
				st->focus = U.prev[i].id;
				if(U.pointer_click)
					U.activate_id = U.prev[i].id;
				break;
			}
		U.pointer_moved = U.pointer_click = false;
	}
	for(int i = 0; i < U.nnav; i++)
	{
		Nav n = U.navq[i];
		const Item *f = find_prev(st->focus);
		if(n >= NAV_UP && n <= NAV_RIGHT)
		{
			if(f && f->adjustable && (n == NAV_LEFT || n == NAV_RIGHT))
			{
				U.adjust_id = f->id;
				U.adjust_dir += n == NAV_LEFT ? -1 : 1;
				continue;
			}
			if(!f)
			{
				if(U.nprev)
					st->focus = U.prev[0].id;
				continue;
			}
			int next = spatial(f, n);
			if(next >= 0)
			{
				st->focus = next;
				U.focus_changed_at = t;
			}
			continue;
		}
		if(n == NAV_OK && f)
		{
			U.activate_id = f->id;
			continue;
		}
		if(U.ntaken < QUEUE)
			U.taken[U.ntaken++] = n;
	}
	U.nnav = 0;
	U.ncur = 0;
	U.dirty = false;
}

void ui_end(void)
{
	memcpy(U.prev, U.cur, sizeof(Item) * (size_t)U.ncur);
	U.nprev = U.ncur;
	if(U.st)
	{
		bool present = false;
		for(int i = 0; i < U.ncur; i++)
			present |= U.cur[i].id == U.st->focus;
		if(!present && U.ncur)
		{
			U.st->focus = U.cur[0].id;
			U.dirty = true; // draw the focus where it landed
		}
		if(!U.st->entered)
		{
			U.st->entered = true;
			U.dirty = true;
		}
	}
	U.ndigits = 0;
	U.wheel = 0;
}

bool ui_take(Nav n)
{
	for(int i = 0; i < U.ntaken; i++)
		if(U.taken[i] == n)
		{
			U.taken[i] = NAV_NONE;
			return true;
		}
	return false;
}

int ui_take_digit(void)
{
	if(!U.ndigits)
		return -1;
	int d = U.digits[0];
	memmove(U.digits, U.digits + 1, (size_t)--U.ndigits);
	return d;
}

int ui_take_wheel(void)
{
	int w = U.wheel;
	U.wheel = 0;
	return w;
}

int ui_focus(void) { return U.st ? U.st->focus : -1; }

void ui_set_focus(int id)
{
	if(U.st)
		U.st->focus = id;
	U.focus_changed_at = U.t;
	U.dirty = true;
}

bool ui_focusable(int id, Rect r, bool adjustable)
{
	if(U.ncur < MAX_ITEMS)
		U.cur[U.ncur++] = (Item){ id, r, adjustable };
	return U.st && U.st->focus == id;
}

bool ui_activated(int id) { return U.activate_id == id; }

// -1 / +1 when Left/Right was pressed on this adjustable widget
static int adjusted(int id) { return U.adjust_id == id ? U.adjust_dir : 0; }

// The stepped "select-in" of the desktop app: two frames up, then home.
static int bump(void)
{
	uint64_t dt = U.t - U.focus_changed_at;
	return dt < 65 ? 3 : dt < 130 ? 1 : 0;
}

bool ui_menu_item(int id, int cx, int y, const char *label, bool enabled)
{
	int w = gfx_text_w(F_HERO, label), h = gfx_font_h(F_HERO);
	Rect r = { cx - w / 2 - 70, y, w + 140, h };
	// An unavailable item still takes focus, so choosing it can say why.
	bool focused = ui_focusable(id, r, false);
	Color c = !enabled ? (focused ? C_MUTED : C_LINE) : focused ? C_YELLOW : C_CREAM;
	gfx_text(F_HERO, label, cx, y, c, ALIGN_CENTER);
	if(focused)
	{
		int b = bump();
		gfx_text(F_HERO, "[", cx - w / 2 - 54, y - b, c, ALIGN_LEFT);
		gfx_text(F_HERO, "]", cx + w / 2 + 54, y - b, c, ALIGN_RIGHT);
	}
	return ui_activated(id);
}

// Pixelify draws 5 like S, so bare numbers (keypad keys, numeric values) use the TV's font.
static FontId value_font(const char *s, FontId pixel)
{
	return (s[0] >= '0' && s[0] <= '9') || !strcmp(s, ".") ? F_NUM : pixel;
}

bool ui_button(int id, Rect r, const char *label, bool primary)
{
	FontId font = value_font(label, F_HEAD);
	bool focused = ui_focusable(id, r, false);
	int b = focused ? bump() : 0;
	if(primary || focused)
	{
		gfx_fill(r.x + 6, r.y + 6, r.w, r.h, C_SHADOW);
		gfx_fill(r.x, r.y - b, r.w, r.h, focused ? C_YELLOW : C_CREAM);
		if(focused)
			gfx_box(r.x + 4, r.y + 4 - b, r.w - 8, r.h - 8, 3, C_INK);
		gfx_text_fit(font, label, r.x + r.w / 2, r.y - b + (r.h - gfx_font_h(font)) / 2, r.w - 24, C_INK, ALIGN_CENTER);
	}
	else
	{
		gfx_fill(r.x, r.y, r.w, r.h, C_FIELD);
		gfx_box(r.x, r.y, r.w, r.h, 2, C_LINE);
		gfx_text_fit(font, label, r.x + r.w / 2, r.y + (r.h - gfx_font_h(font)) / 2, r.w - 24, C_CREAM, ALIGN_CENTER);
	}
	return ui_activated(id);
}

int ui_choice(int id, Rect r, const char *label, const char *const *options, int count, int current)
{
	bool focused = ui_focusable(id, r, true);
	int dir = adjusted(id);
	if(ui_activated(id))
		current = (current + 1) % count; // OK cycles through the options
	else if(dir)
	{
		current += dir;
		if(current < 0) current = 0;
		if(current >= count) current = count - 1;
	}
	gfx_fill(r.x, r.y, r.w, r.h, focused ? C_FOCUS : C_ROW);
	gfx_box(r.x, r.y, r.w, r.h, focused ? 3 : 1, focused ? C_YELLOW : C_LINE);
	int ty = r.y + (r.h - gfx_font_h(F_LABEL)) / 2;
	gfx_text(F_LABEL, label, r.x + 28, ty, focused ? C_CREAM : C_MUTED, ALIGN_LEFT);

	// The options to the right, the chosen one in brackets.
	int x = r.x + r.w - 28;
	for(int i = count - 1; i >= 0; i--)
	{
		bool chosen = i == current;
		const char *o = options[i];
		FontId of = value_font(o, F_LABEL) == F_NUM ? F_VALUE : F_LABEL;
		int w = gfx_text_w(of, o);
		int y = r.y + (r.h - gfx_font_h(F_LABEL)) / 2;
		int oy = r.y + (r.h - gfx_font_h(of)) / 2;
		if(chosen)
		{
			gfx_text(F_LABEL, "]", x, y, C_YELLOW, ALIGN_RIGHT);
			x -= gfx_text_w(F_LABEL, "]") + 4;
			gfx_text(of, o, x, oy, C_YELLOW, ALIGN_RIGHT);
			x -= w + 4;
			gfx_text(F_LABEL, "[", x, y, C_YELLOW, ALIGN_RIGHT);
			x -= gfx_text_w(F_LABEL, "[") + 26;
		}
		else
		{
			gfx_text(of, o, x, oy, C_MUTED, ALIGN_RIGHT);
			x -= w + 30;
		}
	}
	if(focused)
	{
		// arrows telling Left/Right changes it
		int ay = r.y + r.h / 2;
		for(int k = 0; k < 4; k++)
		{
			gfx_fill(r.x - 22 + k * 3, ay - k * 3, 3, k * 6 + 1, current > 0 ? C_YELLOW : C_LINE);
			gfx_fill(r.x + r.w + 19 - k * 3, ay - k * 3, 3, k * 6 + 1, current < count - 1 ? C_YELLOW : C_LINE);
		}
	}
	return current;
}

bool ui_row(int id, Rect r, const char *title, const char *detail, const char *badge, bool selected)
{
	bool focused = ui_focusable(id, r, false);
	gfx_fill(r.x, r.y, r.w, r.h, focused ? C_FOCUS : C_FIELD);
	gfx_box(r.x, r.y, r.w, r.h, focused ? 3 : 2, focused ? C_YELLOW : selected ? C_CREAM : C_LINE);
	int pad = 26;
	int badge_w = 0;
	if(badge && *badge)
	{
		int bw = gfx_text_w(F_SMALL, badge) + 24;
		int bh = gfx_font_h(F_SMALL) + 8;
		int bx = r.x + r.w - pad - bw, by = r.y + (r.h - bh) / 2;
		gfx_box(bx, by, bw, bh, 2, C_YELLOW);
		gfx_text(F_SMALL, badge, bx + bw / 2, by + 4, C_YELLOW, ALIGN_CENTER);
		badge_w = bw + 20;
	}
	int th = gfx_font_h(F_LABEL), dh = detail && *detail ? gfx_font_h(F_SMALL) : 0;
	int y = r.y + (r.h - th - dh - (dh ? 4 : 0)) / 2;
	gfx_text_fit(F_LABEL, title, r.x + pad, y, r.w - pad * 2 - badge_w, focused ? C_YELLOW : C_CREAM, ALIGN_LEFT);
	if(dh)
		gfx_text_fit(F_SMALL, detail, r.x + pad, y + th + 4, r.w - pad * 2 - badge_w, C_MUTED, ALIGN_LEFT);
	return ui_activated(id);
}

void ui_toggle_draw(int x, int y, bool on)
{
	gfx_box(x, y, 34, 34, 2, on ? C_YELLOW : C_LINE);
	if(on)
		gfx_fill(x + 9, y + 9, 16, 16, C_YELLOW);
}

void ui_panel(Rect r)
{
	gfx_fill(r.x + 8, r.y + 8, r.w, r.h, C_SHADOW);
	gfx_fill(r.x, r.y, r.w, r.h, C_SURFACE);
	gfx_box(r.x, r.y, r.w, r.h, 2, C_LINE);
}
