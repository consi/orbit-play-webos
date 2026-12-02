// SPDX-License-Identifier: AGPL-3.0-only
// An immediate-mode toolkit for a TV: every focusable thing registers its
// rectangle while it is drawn; the D-pad moves focus to the nearest one in that
// direction, the Magic Remote's pointer focuses what it is over, OK activates.
#pragma once
#include "ui/gfx.h"
#include "platform/pad.h"

#include <stdbool.h>

typedef struct
{
	int x, y, w, h;
} Rect;

// Input, fed by the app's event loop.
void ui_input_nav(Nav n);
void ui_input_digit(char d);
void ui_input_pointer(int x, int y, bool click);
void ui_input_wheel(int dy);

// Per screen: its focus survives while the screen is shown.
typedef struct
{
	int focus;     // focused id, -1 none
	bool entered;  // set after the first frame
} UiScreenState;

void ui_begin(UiScreenState *st, uint64_t t);
void ui_end(void);
bool ui_dirty(void);       // input arrived that needs a frame

// Things the focused widget did not use: Back, Menu, Triangle, digits.
bool ui_take(Nav n);
int ui_take_digit(void);   // '0'..'9' or -1
int ui_take_wheel(void);

int ui_focus(void);
void ui_set_focus(int id);
bool ui_focusable(int id, Rect r, bool adjustable);
bool ui_activated(int id);

// Widgets
bool ui_menu_item(int id, int cx, int y, const char *label, bool enabled);
bool ui_button(int id, Rect r, const char *label, bool primary);
int ui_choice(int id, Rect r, const char *label, const char *const *options, int count, int current);
bool ui_row(int id, Rect r, const char *title, const char *detail, const char *badge, bool selected);
void ui_toggle_draw(int x, int y, bool on);
void ui_panel(Rect r);
