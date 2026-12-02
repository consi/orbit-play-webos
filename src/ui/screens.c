// SPDX-License-Identifier: AGPL-3.0-only
#include "ui/screens.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

FlowState scr_flow;
PadInfo scr_pad;

static const Screen *const SCREENS[SCR_COUNT] = {
	[SCR_HOME] = &screen_home,         [SCR_CONSOLES] = &screen_consoles,     [SCR_ADDRESS] = &screen_address,
	[SCR_CODE] = &screen_code,         [SCR_REVIEW] = &screen_review,         [SCR_PLAYBACK] = &screen_playback,
	[SCR_CONTROLLER] = &screen_controller, [SCR_GAMES] = &screen_games,       [SCR_CONFIRM] = &screen_confirm,
	[SCR_STREAM] = &screen_stream,
};

void screen_enter(ScreenId id)
{
	if(SCREENS[id]->enter)
		SCREENS[id]->enter();
}

static void draw_notice(uint64_t t)
{
	bool error;
	const char *text = app_toast_text(t, &error);
	if(!text)
		return;
	int pad = 30, max_w = 1400;
	int w = gfx_text_w(F_SMALL, text);
	w = (w > max_w ? max_w : w) + pad * 2;
	int h = gfx_wrap_h(F_SMALL, text, w - pad * 2) + pad;
	int x = 960 - w / 2, y = 968 - h; // grows upwards from just above the key hints
	gfx_fill(x + 6, y + 6, w, h, C_SHADOW);
	gfx_fill(x, y, w, h, error ? C_ERROR_BG : C_SURFACE);
	gfx_box(x, y, w, h, 2, error ? C_ERROR : C_YELLOW);
	gfx_wrap(F_SMALL, text, x + pad, y + pad / 2 + 2, w - pad * 2, error ? C_ERROR : C_CREAM, ALIGN_CENTER);
}

// What the flow has to say (a result, or an error and its next step) shows once,
// as a notice. The stream screen places its own.
static void flow_notice(ScreenId id)
{
	static char told[sizeof(scr_flow.message)];
	if(id == SCR_STREAM || scr_flow.busy || !strcmp(told, scr_flow.message))
		return; // how a stream ended is told on the screen it returns to
	STRSET(told, scr_flow.message);
	if(told[0])
		app_notice(told, scr_flow.error[0] != 0);
}

void screen_draw(ScreenId id, uint64_t t)
{
	// On the Controller screen the pad's buttons only light up.
	static ScreenId last = SCR_COUNT;
	if(id != last)
	{
		pad_set_test_mode(id == SCR_CONTROLLER);
		last = id;
	}
	flow_snapshot(&scr_flow);
	pad_info(&scr_pad);
	flow_notice(id);
	SCREENS[id]->draw(t);
	draw_notice(t);
}

int screen_next_frame(ScreenId id, uint64_t t)
{
	if(SCREENS[id]->next_frame)
		return SCREENS[id]->next_frame(t);
	return scr_flow.busy ? SPINNER_STEP_MS : -1;
}

// ---------------------------------------------------------------- shared pieces

void scr_frame(const char *title)
{
	gfx_image(IMG_BACKGROUND, 0, 0, 1920, 1080);
	if(!title)
		return;
	gfx_image(IMG_MARK, 104, 64, 76, 76);
	gfx_text(F_TITLE, title, 206, 70, C_CREAM, ALIGN_LEFT);
}

static void line(int x1, int y1, int x2, int y2, Color c)
{
	SDL_Renderer *r = gfx_renderer();
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(r, c.r, c.g, c.b, 255);
	bool steep = abs(y2 - y1) > abs(x2 - x1);
	for(int i = -1; i <= 1; i++) // three pixels thick
		SDL_RenderDrawLine(r, x1 + (steep ? i : 0), y1 + (steep ? 0 : i), x2 + (steep ? i : 0), y2 + (steep ? 0 : i));
}

void scr_glyph(char kind, int cx, int cy, int size, Color c)
{
	int h = size / 2;
	switch(kind)
	{
		case 'X':
			line(cx - h, cy - h, cx + h, cy + h, c);
			line(cx - h, cy + h, cx + h, cy - h, c);
			break;
		case 'O':
			for(int k = 0; k < 24; k++)
			{
				double a0 = k * M_PI / 12, a1 = (k + 1) * M_PI / 12;
				line(cx + (int)(cos(a0) * h), cy + (int)(sin(a0) * h), cx + (int)(cos(a1) * h), cy + (int)(sin(a1) * h), c);
			}
			break;
		case 'T':
			line(cx, cy - h, cx + h, cy + h * 3 / 4, c);
			line(cx + h, cy + h * 3 / 4, cx - h, cy + h * 3 / 4, c);
			line(cx - h, cy + h * 3 / 4, cx, cy - h, c);
			break;
		case 'S':
			gfx_box(cx - h, cy - h, size, size, 3, c);
			break;
	}
}

static bool is_symbol(const char *key) { return key[1] == 0 && strchr("XOTS", key[0]); }

static int draw_hint(int x, int y, const Hint *hint)
{
	int cap_h = 44, text_y = y + (cap_h - gfx_font_h(F_SMALL)) / 2;
	int cap_w = is_symbol(hint->key) ? 48 : gfx_text_w(F_SMALL, hint->key) + 24;
	gfx_box(x, y, cap_w, cap_h, 2, C_CREAM);
	gfx_fill(x + 2, y + cap_h, cap_w - 2, 3, (Color){ 0x8a, 0x7e, 0x6c, 0xff });
	if(is_symbol(hint->key))
		scr_glyph(hint->key[0], x + cap_w / 2, y + cap_h / 2, 22, C_CREAM);
	else
		gfx_text(F_SMALL, hint->key, x + cap_w / 2, text_y, C_CREAM, ALIGN_CENTER);
	return cap_w + 12 + gfx_text(F_SMALL, hint->label, x + cap_w + 12, text_y, C_CREAM, ALIGN_LEFT) + 34;
}

void scr_footer(const Hint *hints, int count)
{
	int x = 110;
	for(int i = 0; i < count; i++)
		x += draw_hint(x, FOOTER_Y, &hints[i]);

	char s[128];
	if(!scr_pad.connected)
		STRSET(s, "No controller · use the TV remote");
	else if(scr_pad.battery >= 0)
		snprintf(s, sizeof(s), "%s · %d%%", scr_pad.name, scr_pad.battery);
	else
		STRSET(s, scr_pad.name);
	int max_w = 1810 - x - 60, w = gfx_text_w(F_SMALL, s);
	if(w > max_w)
		w = max_w;
	gfx_fill(1810 - w - 34, FOOTER_Y + 15, 14, 14, scr_pad.connected ? C_YELLOW : C_LINE);
	gfx_text_fit(F_SMALL, s, 1810, FOOTER_Y + 8, max_w, scr_pad.connected ? C_CREAM : C_MUTED, ALIGN_RIGHT);
}

void scr_console_title(char *out, size_t n)
{
	if(scr_flow.console_name[0])
		str_set(out, n, scr_flow.console_name);
	else if(scr_flow.host[0])
		snprintf(out, n, "PS5 at %s", scr_flow.host);
	else
		str_set(out, n, "No PS5 yet");
}

void scr_footer_back(void) { scr_footer((Hint[]){ { "X", "Select" }, { "O", "Back" } }, 2); }

void scr_start(Action a, const char *arg)
{
	if(!flow_start(a, arg))
		app_toast("One moment: the last step is still running.");
}

bool scr_back(void)
{
	if(!ui_take(NAV_BACK))
		return false;
	app_pop();
	return true;
}

int scr_list_scroll(int *scroll, int focused_index, int total, int visible)
{
	if(focused_index >= 0 && focused_index < *scroll)
		*scroll = focused_index;
	if(focused_index >= *scroll + visible)
		*scroll = focused_index - visible + 1;
	int max = total > visible ? total - visible : 0;
	if(*scroll > max)
		*scroll = max;
	if(*scroll < 0)
		*scroll = 0;
	return *scroll;
}

int scr_caret_wait(uint64_t t) { return (int)(CARET_BLINK_MS - t % CARET_BLINK_MS); }
