// SPDX-License-Identifier: AGPL-3.0-only
// The screens. Each is one file (screen_*.c) that exports a Screen; screens.c
// holds what they share and dispatches to them.
#pragma once
#include "app/app.h"
#include "app/flow.h"
#include "platform/pad.h"
#include "ui/gfx.h"
#include "ui/ui.h"

typedef struct
{
	void (*enter)(void);            // may be NULL
	void (*draw)(uint64_t t);
	// Milliseconds until the screen wants another frame without input:
	// 0 = every frame, -1 = none. NULL = a spinner's pace while the flow is busy.
	int (*next_frame)(uint64_t t);
} Screen;

extern const Screen screen_home, screen_consoles, screen_address, screen_code, screen_review, screen_playback,
	screen_controller, screen_games, screen_confirm, screen_stream;

// Called by the app
void screen_enter(ScreenId id);
void screen_draw(ScreenId id, uint64_t t);
int screen_next_frame(ScreenId id, uint64_t t);
// The TV remote while a stream shows: true when the key went to the PS5.
bool screen_stream_key(int scancode, bool down);

// ---- shared by the screens (screens.c)

#define SPINNER_STEP_MS 110
#define CARET_BLINK_MS 500
#define FOOTER_Y 994

extern FlowState scr_flow; // snapshots taken once per frame
extern PadInfo scr_pad;

typedef struct
{
	const char *key;   // "X", "O", "T", "S" draw the PlayStation symbol; anything else is text
	const char *label;
} Hint;

void scr_frame(const char *title);                 // background and title bar
void scr_footer(const Hint *hints, int count);     // key hints and controller status
void scr_footer_back(void);                        // the usual hints: Select, Back
void scr_glyph(char kind, int cx, int cy, int size, Color c);
void scr_console_title(char *out, size_t n);
void scr_start(Action a, const char *arg);         // start a flow action, or say why not
bool scr_back(void);                               // Back pressed: pops the screen
// Keeps the focused row of a list in view; returns the first visible index.
int scr_list_scroll(int *scroll, int focused_index, int total, int visible);
int scr_caret_wait(uint64_t t);                    // next_frame for a blinking caret

// Ask before something that cannot be undone, then run it (screen_confirm.c).
void scr_confirm(const char *title, const char *body, const char *yes, void (*run)(const char *arg), const char *arg);

// Open the account setup review for "prepare" or "restore" (screen_review.c).
void scr_review(const char *kind);

// Number entry (screen_entry.c): the text typed so far and a 3x4 keypad.
typedef enum { KEY_NONE, KEY_CHAR, KEY_DEL, KEY_OK } KeyKind;
extern char scr_entry[24];
KeyKind scr_keypad(int cx, int y0, int max_len, bool with_dot);
void scr_code_boxes(int cx, int y, int len, uint64_t t);
