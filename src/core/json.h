// SPDX-License-Identifier: AGPL-3.0-only
// A small JSON reader (DOM) and writer, enough for the helper protocol and the
// settings file.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct JVal
{
	JType type;
	bool b;
	double n;
	char *s;            // J_STR value
	char *key;          // member name when inside an object
	struct JVal *child; // first element/member
	struct JVal *next;
} JVal;

JVal *json_parse(const char *text, size_t len);
void json_free(JVal *v);

JVal *json_get(const JVal *obj, const char *key);
// Typed member access; each returns false (leaving *out alone) on a missing or mistyped member.
const char *json_str(const JVal *obj, const char *key);
bool json_bool(const JVal *obj, const char *key, bool *out);
bool json_int(const JVal *obj, const char *key, long long *out);
bool json_is_true(const JVal *obj, const char *key);

// Growable string buffer, also used to write JSON.
typedef struct
{
	char *buf;
	size_t len, cap;
} SBuf;

void sb_init(SBuf *sb);
void sb_free(SBuf *sb);
void sb_putc(SBuf *sb, char c);
void sb_puts(SBuf *sb, const char *s);
void sb_printf(SBuf *sb, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_json_str(SBuf *sb, const char *s); // quoted, escaped
