// SPDX-License-Identifier: AGPL-3.0-only
// Home: the title menu.
#include "ui/screens.h"

#include <stdio.h>

enum { ID_PLAY, ID_START_IN, ID_CONSOLES, ID_PLAYBACK, ID_CONTROLLER, ID_EXIT };

static void quit(const char *unused)
{
	(void)unused;
	app_quit();
}

static void ask_exit(void) { scr_confirm("Exit Orbit Play?", "", "Exit", quit, NULL); }

static void draw(uint64_t t)
{
	(void)t;
	const FlowState *fs = &scr_flow;
	bool ready = fs->stage == ST_READY;
	scr_frame(NULL);
	gfx_wordmark(960, 104, 920);

	int y = 468, step = 86;
	const char *first = ready ? "Start playing" : fs->host[0] ? "Continue setup" : "Set up your PS5";
	if(ui_menu_item(ID_PLAY, 960, y, first, true))
	{
		if(ready)
			scr_start(ACT_PLAY, NULL);
		else
			app_push(SCR_CONSOLES);
	}
	char game_id[16], game_name[80], start_in[128];
	flow_game(game_id, game_name, sizeof(game_name));
	snprintf(start_in, sizeof(start_in), "Start in: %.60s", game_name[0] ? game_name : "Home screen");
	bool have_games = flow_games(NULL, MAX_GAMES) > 0;
	if(ui_menu_item(ID_START_IN, 960, y + step, start_in, ready && have_games))
	{
		if(!ready)
			app_toast("Pair a PS5 first. Then you can choose the game it starts in.");
		else if(!have_games)
			app_toast("This PS5 lists no installed games.");
		else
			app_push(SCR_GAMES);
	}
	if(ui_menu_item(ID_CONSOLES, 960, y + step * 2, "Console setup", true))
		app_push(SCR_CONSOLES);
	if(ui_menu_item(ID_PLAYBACK, 960, y + step * 3, "Playback", true))
		app_push(SCR_PLAYBACK);
	if(ui_menu_item(ID_CONTROLLER, 960, y + step * 4, "Controller", true))
		app_push(SCR_CONTROLLER);
	if(ui_menu_item(ID_EXIT, 960, y + step * 5, "Exit", true))
		ask_exit();
	if(ui_take(NAV_BACK))
	{
		if(fs->busy && fs->cancellable)
			flow_cancel();
		else
			ask_exit();
	}
	scr_footer((Hint[]){ { "X", "Select" } }, 1);
}

const Screen screen_home = { .draw = draw };
