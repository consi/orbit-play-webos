// SPDX-License-Identifier: AGPL-3.0-only
#include "platform/picture.h"
#include "core/log.h"
#include "core/util.h"
#include "platform/luna.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SETTINGS "luna://com.webos.settingsservice/"
#define GAME "game"

static char g_note[300];  // file that holds the mode to put back
static char g_saved[32];  // the user's mode while Game is selected by the app
static bool g_on;         // what the app wants now

static void note_write(void)
{
	FILE *f = fopen(g_note, "w");
	if(f)
	{
		fputs(g_saved, f);
		fclose(f);
	}
}

static void on_set(const JVal *reply, void *user)
{
	if(!json_is_true(reply, "returnValue"))
		log_msg("picture: the TV refused to select %s mode; choose Game Optimizer in the TV's picture settings for the lowest delay", (const char *)user);
}

static void set_mode(const char *mode)
{
	// Mode names are the TV's own words: letters, digits and a few signs.
	if(!mode[0] || strspn(mode, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(mode))
		return;
	static char names[2][32]; // kept for the reply, which comes later
	static int slot;
	char *name = names[slot ^= 1];
	str_set(name, sizeof(names[0]), mode);
	char payload[128];
	snprintf(payload, sizeof(payload), "{\"category\":\"picture\",\"settings\":{\"pictureMode\":\"%s\"}}", mode);
	luna_call(SETTINGS "setSystemSettings", payload, on_set, name, false);
}

static void restore(void)
{
	if(!g_saved[0])
		return;
	log_msg("picture: back to %s mode", g_saved);
	set_mode(g_saved);
	g_saved[0] = 0;
	unlink(g_note);
}

// The answer to "which mode is selected": remember it, then select Game.
static void on_current(const JVal *reply, void *user)
{
	(void)user;
	const char *mode = json_str(json_get(reply, "settings"), "pictureMode");
	if(!mode || !g_on || g_saved[0])
		return;
	if(!strcmp(mode, GAME))
		return; // the user already has it: nothing to change or to put back
	STRSET(g_saved, mode);
	note_write();
	log_msg("picture: %s mode -> game mode while playing", mode);
	set_mode(GAME);
}

void picture_init(const char *state_dir)
{
	snprintf(g_note, sizeof(g_note), "%s/picture-mode", state_dir);
	FILE *f = fopen(g_note, "r");
	if(!f)
		return;
	// The app last ended while Game was selected for a stream.
	if(fscanf(f, "%31s", g_saved) != 1)
		g_saved[0] = 0;
	fclose(f);
	restore();
}

void picture_game_mode(bool on)
{
	if(on == g_on)
		return;
	g_on = on;
	if(on)
		luna_call(SETTINGS "getSystemSettings", "{\"category\":\"picture\",\"keys\":[\"pictureMode\"]}", on_current, NULL, false);
	else
		restore();
}
