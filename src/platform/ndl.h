// SPDX-License-Identifier: AGPL-3.0-only
// Hardware video decode + audio output through LG's NDL DirectMedia (v2, webOS 5+).
// The library is opened at runtime so a TV without it reports that instead of aborting.
#pragma once
#include "app/store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool ndl_available(void);
bool ndl_open(int width, int height, Codec codec);
void ndl_close(void);
bool ndl_video(const uint8_t *data, size_t len);
bool ndl_audio(const int16_t *pcm, size_t bytes); // 48 kHz stereo S16LE; blocks for pacing
int ndl_video_queue(void);                        // frames waiting to render, or -1
void ndl_set_app_state(bool foreground);
