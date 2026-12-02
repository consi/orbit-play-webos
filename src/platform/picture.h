// SPDX-License-Identifier: AGPL-3.0-only
// The TV's picture mode. Every mode but Game runs picture processing that
// delays what is shown; a stream is a game, so the app selects Game while one
// plays and puts the user's own mode back when it ends.
#pragma once
#include <stdbool.h>

// state_dir holds a note of the mode to put back, so a mode left on Game by a
// crash or a power cut is restored at the next start.
void picture_init(const char *state_dir);
void picture_game_mode(bool on);
