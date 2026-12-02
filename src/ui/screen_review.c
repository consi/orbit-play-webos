// SPDX-License-Identifier: AGPL-3.0-only
// Account setup review: what the helper will change on the PS5 profile, and
// the risk to accept, before anything is written.
#include "ui/screens.h"

#include <stdio.h>
#include <string.h>

enum { ID_ACCEPT = 30, ID_APPLY, ID_CANCEL };

static char g_kind[8] = "prepare";
static bool g_accepted;

void scr_review(const char *kind)
{
	STRSET(g_kind, kind);
	app_push(SCR_REVIEW);
}

static void enter(void)
{
	g_accepted = false;
	scr_start(ACT_REVIEW, g_kind);
}

static void draw(uint64_t t)
{
	const FlowState *fs = &scr_flow;
	bool prepare = !strcmp(g_kind, "prepare");
	scr_frame(prepare ? "Set up Remote Play" : "Restore account settings");
	Rect panel = { 360, 170, 1200, 780 };
	ui_panel(panel);
	int x = panel.x + 50, y = panel.y + 44, w = panel.w - 100, by = panel.y + panel.h - 120;
	if(fs->busy)
	{
		gfx_spinner(x, y + 6, 10, t);
		gfx_text(F_BODY, "Reading this profile's settings…", x + 64, y, C_CREAM, ALIGN_LEFT);
	}
	else if(!fs->review_ready)
	{
		// The review failed: the notice says why; leave a way out.
		gfx_wrap(F_BODY, "The review is not available.", x, y, w, C_CREAM, ALIGN_LEFT);
		if(ui_button(ID_CANCEL, (Rect){ x, by, 360, 80 }, "Back", true))
			app_pop();
	}
	else
	{
		char profile[96];
		snprintf(profile, sizeof(profile), "Profile: %s", fs->user);
		gfx_text_fit(F_HEAD, profile, x, y, w, C_YELLOW, ALIGN_LEFT);
		y += 70;
		bool risky = prepare && fs->review_new_identity;
		if(prepare)
			y += gfx_wrap(F_BODY, "The helper will enable Remote Play for this PS5 profile. It backs up the account settings on the PS5 first; you can restore them later from Console setup.",
			              x, y, w, C_CREAM, ALIGN_LEFT) + 24;
		else
			gfx_wrap(F_BODY, "The helper will put back the account settings saved before setup. An assigned account ID is kept to protect newer saves. Restart the PS5 afterwards and run the helper again.",
			         x, y, w, C_CREAM, ALIGN_LEFT);
		if(risky)
		{
			int h = 200;
			gfx_fill(x, y, w, h, C_ERROR_BG);
			gfx_fill(x, y, 6, h, C_ERROR);
			gfx_wrap(F_SMALL, "This profile has no account ID, so setup will create a local one. Creating an ID may make this profile's existing saves inaccessible. A separate new PS5 profile with no saves is safest.",
			         x + 30, y + 22, w - 60, C_ERROR, ALIGN_LEFT);
			y += h + 24;
			Rect check = { x, y, w, 76 };
			bool focused = ui_focusable(ID_ACCEPT, check, false);
			if(ui_activated(ID_ACCEPT))
				g_accepted = !g_accepted;
			gfx_fill(check.x, check.y, check.w, check.h, focused ? C_FOCUS : C_ROW);
			gfx_box(check.x, check.y, check.w, check.h, focused ? 3 : 1, focused ? C_YELLOW : C_LINE);
			ui_toggle_draw(check.x + 22, check.y + 21, g_accepted);
			gfx_text(F_LABEL, "I accept the risk to existing saves", check.x + 80, check.y + 20, focused ? C_CREAM : C_MUTED, ALIGN_LEFT);
		}
		if(ui_button(ID_APPLY, (Rect){ x, by, 480, 80 }, prepare ? "Apply setup" : "Restore", !risky || g_accepted))
		{
			if(risky && !g_accepted)
				app_toast("Accept the risk to existing saves first.");
			else
			{
				scr_start(ACT_APPLY, g_kind);
				app_pop();
			}
		}
		if(ui_button(ID_CANCEL, (Rect){ x + 520, by, 360, 80 }, "Cancel", false))
			app_pop();
	}
	scr_back();
	scr_footer_back();
}

const Screen screen_review = { .enter = enter, .draw = draw };
