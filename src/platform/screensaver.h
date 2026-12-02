// SPDX-License-Identifier: AGPL-3.0-only
// The TV asks its apps before it starts the screen saver. While a stream shows
// (a controller is not "activity" to the TV) the app answers no; in the menus it
// does not answer, so the screen saver still protects the panel.
#pragma once
#include <stdbool.h>

void screensaver_init(void);
void screensaver_block(bool block);
