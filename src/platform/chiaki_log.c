// SPDX-License-Identifier: AGPL-3.0-only
// libchiaki's log, forwarded to the app log: warnings and errors only. Its info
// level prints the session id and packet dumps, which do not belong in a log.
#include "core/log.h"

#include <chiaki/log.h>
#include <pthread.h>

static ChiakiLog g_log;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void forward(ChiakiLogLevel level, const char *msg, void *user)
{
	(void)user;
	log_msg("chiaki %c: %s", chiaki_log_level_char(level), msg);
}

static void init(void) { chiaki_log_init(&g_log, CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING, forward, NULL); }

struct chiaki_log_t *log_chiaki(void)
{
	pthread_once(&g_once, init);
	return &g_log;
}
