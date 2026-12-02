// SPDX-License-Identifier: AGPL-3.0-only
// A question before an action that cannot be undone. Focus starts on Cancel.
#include "ui/screens.h"

enum { ID_CANCEL = 1, ID_YES };

static struct
{
	char title[96], body[320], yes[48], arg[128];
	void (*run)(const char *arg);
} Q;

void scr_confirm(const char *title, const char *body, const char *yes, void (*run)(const char *arg), const char *arg)
{
	STRSET(Q.title, title);
	STRSET(Q.body, body);
	STRSET(Q.yes, yes);
	STRSET(Q.arg, arg);
	Q.run = run;
	app_push(SCR_CONFIRM);
}

static void draw(uint64_t t)
{
	(void)t;
	scr_frame(NULL);
	Rect p = { 460, 300, 1000, 440 };
	ui_panel(p);
	int x = p.x + 60, w = p.w - 120;
	gfx_text_fit(F_TITLE, Q.title, x, p.y + 44, w, C_CREAM, ALIGN_LEFT);
	gfx_wrap(F_BODY, Q.body, x, p.y + 140, w, C_MUTED, ALIGN_LEFT);
	int by = p.y + p.h - 124, bw = (w - 30) / 2;
	bool cancel = ui_button(ID_CANCEL, (Rect){ x, by, bw, 80 }, "Cancel", false);
	bool yes = ui_button(ID_YES, (Rect){ x + bw + 30, by, bw, 80 }, Q.yes, true);
	if(cancel || yes || ui_take(NAV_BACK))
	{
		app_pop();
		if(yes && Q.run)
			Q.run(Q.arg);
	}
	scr_footer((Hint[]){ { "X", "Select" }, { "O", "Cancel" } }, 2);
}

const Screen screen_confirm = { .draw = draw };
