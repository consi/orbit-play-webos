// SPDX-License-Identifier: AGPL-3.0-only
// One Remote Play session: libchiaki for the protocol, NDL for picture and
// sound, the controller from pad.c. Video and audio are handed to NDL on their
// own threads so chiaki's receive thread never blocks.
#pragma once
#include "net/helper.h"
#include "app/store.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
	float fps;
	float mbps;
	float loss;          // packet loss fraction reported by chiaki
	int ndl_queue;       // frames waiting in the TV's render queue
	uint32_t frames_lost;
	uint32_t idr_requests;
	float held_ms, held_max_ms; // a frame's time in the app, network to decoder: mean and worst
	int width, height;
	bool hevc;
} StreamStats;

bool stream_start(const char *host, const Registration *reg, const uint8_t account_id[8], const Settings *s, FlowErr *err);
bool stream_is_connected(void);
// True once the session ended; *reason is a ChiakiQuitReason.
bool stream_has_quit(int *reason, char *text, size_t text_size);
bool stream_login_pin_requested(bool *incorrect);
void stream_set_login_pin(const char *pin); // 4 digits
void stream_stop(void);                    // stop, join and free; safe to call twice
void stream_stats(StreamStats *out);
void stream_press_ps(void);                // tap the PS button (for the TV remote)
// Buttons held on the TV remote, added to the controller's (ChiakiControllerButton bits).
void stream_remote_buttons(uint32_t buttons);
