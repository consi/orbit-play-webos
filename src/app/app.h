// SPDX-License-Identifier: AGPL-3.0-only
// The application: window, event loop, screen stack.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
	SCR_HOME,
	SCR_CONSOLES,
	SCR_ADDRESS,
	SCR_CODE,
	SCR_REVIEW,
	SCR_PLAYBACK,
	SCR_CONTROLLER,
	SCR_GAMES,
	SCR_CONFIRM,
	SCR_STREAM,
	SCR_COUNT
} ScreenId;

int app_run(int argc, char **argv);
void app_wake(void);       // thread safe: draw a frame soon
const char *app_dir(void); // the installed app's directory
void app_push(ScreenId s);
void app_pop(void);
ScreenId app_top(void);
void app_quit(void);
// A notice box over the current screen (UI thread only). Every message for the
// user appears this way; an error has its own colour.
void app_notice(const char *text, bool error);
static inline void app_toast(const char *text) { app_notice(text, false); }
const char *app_toast_text(uint64_t t, bool *error);
