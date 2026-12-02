// SPDX-License-Identifier: AGPL-3.0-only
// Console setup: the PS5s this TV knows or sees on the left, the selected one
// and its next step on the right.
#include "ui/screens.h"
#include "net/discover.h"

#include <stdio.h>
#include <string.h>

enum { ID_CANCEL = 20, ID_HELPER, ID_FORGET, ID_POWER, ID_REPAIR, ID_PRIMARY, ID_ROW = 100 };
#define VISIBLE 6

typedef struct
{
	char host[48], title[64], detail[112], badge[16];
	bool saved;
} Entry;

static int collect(Entry *out, int max)
{
	int n = 0;
	Store *s = flow_store_lock();
	for(int i = 0; i < s->nconsoles && n < max; i++)
	{
		Console *c = &s->consoles[i];
		Registration *r = console_registration(c, c->identity);
		Entry *e = &out[n++];
		*e = (Entry){ .saved = true };
		STRSET(e->host, c->host);
		STRSET(e->title, c->name[0] ? c->name : r && r->nickname[0] ? r->nickname : "PS5");
		snprintf(e->detail, sizeof(e->detail), "%s · saved on this TV", c->host);
		STRSET(e->badge, r ? "PAIRED" : "");
	}
	flow_store_unlock(false);

	Discovered found[DISCOVER_MAX];
	int nfound = discover_list(found, DISCOVER_MAX);
	for(int i = 0; i < nfound; i++)
	{
		const Discovered *d = &found[i];
		Entry *known = NULL;
		for(int k = 0; k < n; k++)
			if(!strcmp(out[k].host, d->host))
				known = &out[k];
		if(known) // a saved PS5 that answers: say how it is
			snprintf(known->detail, sizeof(known->detail), "%s · %s", d->host, d->ready ? "on" : "in rest mode");
		else if(d->ps5 && n < max)
		{
			Entry *e = &out[n++];
			*e = (Entry){ .saved = false };
			STRSET(e->host, d->host);
			STRSET(e->title, d->name);
			snprintf(e->detail, sizeof(e->detail), "%s · found on this network%s", d->host, d->ready ? "" : " · in rest mode");
			STRSET(e->badge, "NEW");
		}
	}
	return n;
}

static void draw_list(void)
{
	static int scroll;
	Entry entries[MAX_CONSOLES + DISCOVER_MAX];
	int n = collect(entries, (int)ARRAY_LEN(entries)), total = n + 1;
	int x = 110, y = 200, w = 770, rh = 108, gap = 16;
	gfx_text(F_SMALL, "YOUR PS5s", x, y - 40, C_MUTED, ALIGN_LEFT);
	int focus = ui_focus();
	int first = scr_list_scroll(&scroll, focus >= ID_ROW ? focus - ID_ROW : -1, total, VISIBLE);
	for(int i = first; i < total && i < first + VISIBLE; i++)
	{
		Rect r = { x, y + (i - first) * (rh + gap), w, rh };
		if(i == n)
		{
			if(ui_row(ID_ROW + i, r, "Enter an address…", "Type your PS5's IP address", "", false))
				app_push(SCR_ADDRESS);
			continue;
		}
		const Entry *e = &entries[i];
		if(ui_row(ID_ROW + i, r, e->title, e->detail, e->badge, !strcmp(e->host, scr_flow.host)))
		{
			if(e->saved)
				flow_select(e->host);
			scr_start(ACT_FIND, e->host);
		}
	}
	if(first > 0)
		gfx_text(F_SMALL, "more above", x + w, y - 40, C_MUTED, ALIGN_RIGHT);
	if(first + VISIBLE < total)
		gfx_text(F_SMALL, "more below", x + w, y + VISIBLE * (rh + gap) - 6, C_MUTED, ALIGN_RIGHT);
	if(n == 0) // nothing saved, nothing found: say what is happening and what to do
		gfx_wrap(F_SMALL, "Searching this network for PS5s… Turn the PS5 on and connect it to the same network as this TV, or enter its address.",
		         x, y + rh + gap + 14, w, C_MUTED, ALIGN_LEFT);
}

static void steps(int x, int y)
{
	static const char *const NAMES[] = { "Helper", "Trust", "Pair", "Play" };
	Stage s = scr_flow.stage;
	int current = s <= ST_NO_HELPER ? 0 : s == ST_TRUST ? 1 : s == ST_SETUP || s == ST_RECOVERY || s == ST_PAIR || s == ST_PAIRING ? 2 : 3;
	for(int i = 0; i < 4; i++)
	{
		Color c = i < current ? C_CREAM : i == current ? C_YELLOW : C_LINE;
		int w = gfx_text(F_LABEL, NAMES[i], x, y, c, ALIGN_LEFT);
		if(i < current)
			gfx_fill(x + w + 8, y + 12, 12, 12, C_CREAM); // done
		x += w + 56;
	}
}

// What each stage asks of the user, and the button that does it.
static const struct
{
	const char *explain, *button;
} STAGES[] = {
	[ST_NONE] = { "Choose your PS5 on the left. PS5s on this network appear by themselves; you can also enter an address.", NULL },
	[ST_FIND] = { "Looking for the Orbit Play helper on this PS5.", NULL },
	[ST_NO_HELPER] = { "Load the jailbreak on your PS5 and open Payload Manager (or enable an ELF loader). Then start the Orbit Play helper from here.", "Start helper on PS5" },
	[ST_TRUST] = { "Your PS5 shows a six-digit trust code in a notification and on its Orbit Play page. Enter it to trust this TV.", "Enter trust code" },
	[ST_SETUP] = { "This profile needs Remote Play set up before it can pair. Review what changes first.", "Review Remote Play setup" },
	[ST_RECOVERY] = { "An earlier setup was interrupted. Restore the saved account settings before continuing.", "Review restore" },
	[ST_PAIR] = { "Pair this TV with the profile shown. The helper handles the Remote Play PIN for you.", "Pair with PS5" },
	[ST_READY] = { "Paired and ready. Start playing whenever you like.", "Start playing" },
	[ST_PAIRING] = { "", NULL }, [ST_CONNECTING] = { "", NULL }, [ST_PLAYING] = { "", NULL }, [ST_RECONNECTING] = { "", NULL },
};

static void primary_action(void)
{
	switch(scr_flow.stage)
	{
		case ST_NO_HELPER: scr_start(ACT_LAUNCH, scr_flow.host); break;
		case ST_TRUST: app_push(SCR_CODE); break;
		case ST_SETUP: scr_review("prepare"); break;
		case ST_RECOVERY: scr_review("restore"); break;
		case ST_PAIR: scr_start(ACT_PAIR, NULL); break;
		case ST_READY: scr_start(ACT_PLAY, NULL); break;
		default: break;
	}
}

static void forget(const char *host) { scr_start(ACT_FORGET, host); }
static void power_off(const char *unused) { (void)unused; scr_start(ACT_POWER_OFF, NULL); }
static void replace(const char *host) { scr_start(ACT_REPLACE, host); }

static void draw_buttons(Rect panel, int x, int w)
{
	const FlowState *fs = &scr_flow;
	int bh = 76, gap = 16, half = (w - gap) / 2;
	int y = panel.y + panel.h - 34 - bh;
	if(fs->busy)
	{
		if(fs->cancellable && ui_button(ID_CANCEL, (Rect){ x, y, w, bh }, "Cancel", true))
			flow_cancel();
		return;
	}
	if(!fs->host[0])
		return;
	Store *s = flow_store_lock();
	bool saved = store_console(s, fs->host) != NULL;
	flow_store_unlock(false);
	bool trusted = fs->stage >= ST_SETUP && fs->stage <= ST_READY;

	// Bottom row: the helper and this TV's memory of the PS5.
	if(fs->stage == ST_NO_HELPER)
	{
		if(ui_button(ID_HELPER, (Rect){ x, y, half, bh }, "Find again", false))
			scr_start(ACT_FIND, fs->host);
	}
	else if(ui_button(ID_HELPER, (Rect){ x, y, half, bh }, "Replace helper", false))
		scr_confirm("Replace the helper?", "The helper on the PS5 stops and this app's copy starts in its place. A stream from another device ends.",
		            "Replace", replace, fs->host);
	if(saved && ui_button(ID_FORGET, (Rect){ x + half + gap, y, half, bh }, "Forget this PS5", false))
		scr_confirm("Forget this PS5?", "This TV deletes its trust key and pairings for this PS5. To play again you must enter a trust code and pair again.",
		            "Forget", forget, fs->host);
	y -= bh + gap;
	if(trusted)
	{
		if(ui_button(ID_POWER, (Rect){ x, y, half, bh }, "Turn PS5 off", false))
			scr_confirm("Turn the PS5 off?", "The PS5 shuts down. You cannot start it again from this TV.", "Turn off", power_off, NULL);
		if(fs->stage == ST_READY && ui_button(ID_REPAIR, (Rect){ x + half + gap, y, half, bh }, "Pair again", false))
			scr_start(ACT_PAIR, NULL);
		y -= bh + gap;
	}
	const char *label = STAGES[fs->stage].button;
	if(label && ui_button(ID_PRIMARY, (Rect){ x, y, w, bh }, label, true))
		primary_action();

	// When the stage moves on, put the focus on its new next step.
	static Stage last = ST_NONE;
	if(label && fs->stage != last && ui_focus() < ID_ROW)
		ui_set_focus(ID_PRIMARY);
	last = fs->stage;
}

static void draw(uint64_t t)
{
	const FlowState *fs = &scr_flow;
	scr_frame("Console setup");
	draw_list();

	Rect panel = { 960, 160, 850, 800 };
	ui_panel(panel);
	int x = panel.x + 40, y = panel.y + 34, w = panel.w - 80;
	char name[64], detail[160];
	scr_console_title(name, sizeof(name));
	gfx_text_fit(F_HEAD, name, x, y, w, C_CREAM, ALIGN_LEFT);
	y += 56;
	if(fs->host[0])
	{
		int o = snprintf(detail, sizeof(detail), "%s", fs->host);
		if(fs->helper_version[0])
			o += snprintf(detail + o, sizeof(detail) - (size_t)o, "  ·  helper %s", fs->helper_version);
		if(fs->firmware[0])
			snprintf(detail + o, sizeof(detail) - (size_t)o, "  ·  firmware %s", fs->firmware);
		gfx_text(F_SMALL, detail, x, y, C_MUTED, ALIGN_LEFT);
		y += 42;
		if(fs->user[0])
		{
			char profile[96];
			snprintf(profile, sizeof(profile), "Profile: %s", fs->user);
			gfx_text_fit(F_LABEL, profile, x, y, w, C_YELLOW, ALIGN_LEFT);
			y += 50;
		}
		steps(x, y);
		y += 62;
	}
	if(fs->busy)
	{
		gfx_spinner(x, y + 6, 10, t);
		gfx_wrap(F_BODY, fs->message[0] ? fs->message : "Working…", x + 64, y, w - 64, C_CREAM, ALIGN_LEFT);
	}
	else
	{
		y += gfx_wrap(F_BODY, STAGES[fs->stage].explain, x, y, w, C_CREAM, ALIGN_LEFT) + 16;
		if(fs->version_mismatch && fs->helper_version[0])
		{
			char v[200];
			snprintf(v, sizeof(v), "The PS5 runs helper %s; this app has %s. Replace the helper before account setup.", fs->helper_version, ORBIT_VERSION);
			gfx_wrap(F_SMALL, v, x, y, w, C_ERROR, ALIGN_LEFT);
		}
	}
	draw_buttons(panel, x, w);

	if(ui_take(NAV_BACK))
	{
		if(fs->busy && fs->cancellable)
			flow_cancel();
		else
			app_pop();
	}
	scr_footer_back();
}

const Screen screen_consoles = { .draw = draw };
