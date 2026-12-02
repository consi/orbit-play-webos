// SPDX-License-Identifier: AGPL-3.0-only
// Small helpers shared by every module.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

// Bounded copy into a char array; a NULL source gives "".
static inline void str_set(char *dst, size_t cap, const char *src)
{
	snprintf(dst, cap, "%s", src ? src : "");
}
#define STRSET(dst, src) str_set((dst), sizeof(dst), (src))

// An error for the screen: a fixed name and a sentence.
typedef struct
{
	char code[32];
	char msg[320];
} FlowErr;

void flow_err_set(FlowErr *err, const char *code, const char *msg);
static inline bool flow_err_is(const FlowErr *err, const char *code)
{
	return strcmp(err->code, code) == 0;
}

bool is_hex64(const char *s);
void hex_encode(char *out, const uint8_t *bytes, size_t n); // writes 2n+1 chars
bool hex_decode(uint8_t *out, const char *s, size_t n);
// A private IPv4 address in normal form; false with err set otherwise.
bool lan_address(const char *value, char *out, size_t out_size, FlowErr *err);

// Raise (or restore) the calling thread's scheduling priority. Threads it then
// creates inherit it. Returns false when the system refuses.
bool thread_priority(int nice_value);
