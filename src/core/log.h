// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <stdint.h>

// Logs go to /tmp/orbitplay.log: RAM on the TV, never its flash storage. The file
// and the one before it are limited to 256 KiB each.
// Never pass addresses' secrets, PINs, keys or tokens to these.
void log_init(const char *path);
void log_msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
uint64_t now_ms(void);
uint64_t now_us(void);

struct chiaki_log_t;
// A ChiakiLog that forwards warnings and errors (never debug dumps, which can hold keys).
struct chiaki_log_t *log_chiaki(void);
