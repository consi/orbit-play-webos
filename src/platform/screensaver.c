// SPDX-License-Identifier: AGPL-3.0-only
#include "platform/screensaver.h"
#include "core/log.h"
#include "platform/luna.h"

#include <stdio.h>
#include <string.h>

#define REGISTER_URI "luna://com.webos.service.tvpower/power/registerScreenSaverRequest"
#define RESPONSE_URI "luna://com.webos.service.tvpower/power/responseScreenSaverRequest"

static bool g_block, g_logged;

// The TV wants to start the screen saver and waits a moment for objections.
static void on_request(const JVal *msg, void *user)
{
	(void)user;
	const char *timestamp = json_str(msg, "timestamp");
	if(!timestamp || !g_block || strlen(timestamp) >= 64 || strpbrk(timestamp, "\"\\"))
		return;
	char payload[256];
	snprintf(payload, sizeof(payload), "{\"clientName\":\"%s\",\"ack\":false,\"timestamp\":\"%s\"}", luna_app_id(), timestamp);
	luna_call(RESPONSE_URI, payload, NULL, NULL, false);
	if(!g_logged)
		log_msg("screensaver: held off while playing");
	g_logged = true;
}

void screensaver_init(void)
{
	char payload[160];
	snprintf(payload, sizeof(payload), "{\"subscribe\":true,\"clientName\":\"%s\"}", luna_app_id());
	if(!luna_call(REGISTER_URI, payload, on_request, NULL, true))
		log_msg("screensaver: could not register with the TV; the screen saver cannot be held off");
}

void screensaver_block(bool block)
{
	g_block = block;
	if(!block)
		g_logged = false;
}
