// SPDX-License-Identifier: AGPL-3.0-only
// "Start in": the game the PS5 starts when a stream opens.
#include "ui/screens.h"

#include <string.h>

enum { ID_ROW = 200 };
#define VISIBLE 7

static Game g_games[MAX_GAMES];
static int g_count;
static int g_scroll;

static void enter(void)
{
	g_count = flow_games(g_games, MAX_GAMES);
	g_scroll = 0;
}

static void draw(uint64_t t)
{
	(void)t;
	scr_frame("Start in");
	gfx_text(F_BODY, "When a stream opens, the PS5 starts this game for you.", 206, 140, C_MUTED, ALIGN_LEFT);
	int total = g_count + 1, rh = 96, gap = 12, x = 210, y = 210, w = 1500;
	int index = ui_focus() - ID_ROW;
	int page = ui_take(NAV_NEXT) ? VISIBLE : ui_take(NAV_PREV) ? -VISIBLE : 0;
	if(page && index >= 0)
	{
		index += page;
		index = index < 0 ? 0 : index >= total ? total - 1 : index;
		ui_set_focus(ID_ROW + index);
	}
	g_scroll -= ui_take_wheel();
	int first = scr_list_scroll(&g_scroll, index, total, VISIBLE);
	char current[16];
	flow_game(current, NULL, 0);
	for(int i = first; i < total && i < first + VISIBLE; i++)
	{
		// Row 0 is the PS5's home screen; game i - 1 follows.
		const Game *g = i ? &g_games[i - 1] : NULL;
		const char *id = g ? g->id : "";
		bool chosen = !strcmp(current, id);
		if(ui_row(ID_ROW + i, (Rect){ x, y + (i - first) * (rh + gap), w, rh }, g ? g->name : "PS5 home screen",
		          g ? id : "No game: open the PS5's home screen", chosen ? "CHOSEN" : !g ? "" : g->ps5 ? "PS5" : "PS4", chosen))
		{
			flow_set_game(id);
			app_pop();
			return;
		}
	}
	scr_back();
	scr_footer((Hint[]){ { "X", "Choose" }, { "L1", "Page up" }, { "R1", "Page down" }, { "O", "Back" } }, 4);
}

const Screen screen_games = { .enter = enter, .draw = draw };
