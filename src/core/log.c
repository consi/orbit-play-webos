// SPDX-License-Identifier: AGPL-3.0-only
#include "core/log.h"
#include "core/util.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG_MAX_BYTES (256 * 1024)

static FILE *g_file;
static char g_path[128];
static size_t g_bytes;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_start;
static int g_tty = -1;

uint64_t now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

uint64_t now_ms(void) { return now_us() / 1000u; }

// The file being written and the one before it: at most LOG_MAX_BYTES each.
static void rotate(void)
{
	char old[sizeof(g_path) + 4];
	snprintf(old, sizeof(old), "%s.1", g_path);
	if(g_file)
		fclose(g_file);
	rename(g_path, old);
	g_file = fopen(g_path, "w");
	g_bytes = 0;
	if(g_file)
		chmod(g_path, 0644);
}

void log_init(const char *path)
{
	g_start = now_ms();
	STRSET(g_path, path);
	rotate(); // the previous run's log is kept for diagnostics
}

void log_msg(const char *fmt, ...)
{
	char line[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if(g_tty < 0)
		g_tty = isatty(2);
	uint64_t t = now_ms() - g_start;
	pthread_mutex_lock(&g_lock);
	if(g_file)
	{
		int n = fprintf(g_file, "[%6llu.%03llu] %s\n", (unsigned long long)(t / 1000), (unsigned long long)(t % 1000), line);
		fflush(g_file);
		g_bytes += n > 0 ? (size_t)n : 0;
		if(g_bytes > LOG_MAX_BYTES)
			rotate(); // the log is in RAM (/tmp): it must not grow with play time
	}
	if(g_tty) // on the TV stderr is a pipe to the system log: never wait on it
		fprintf(stderr, "%s\n", line);
	pthread_mutex_unlock(&g_lock);
}
