// SPDX-License-Identifier: AGPL-3.0-only
// The Orbit Play PS5 helper's local protocol (revision 3): HTTP/1.1 on TCP 34179.
#pragma once
#include "core/json.h"
#include "core/util.h"

#include <stdbool.h>

#define HELPER_PORT 34179
#define HELPER_PROTOCOL 3

typedef struct
{
	char host[48];
	char token[65]; // bearer token or home key, may be empty
	int timeout_ms;
} Helper;

// One request. Returns the parsed JSON object (caller frees), or NULL with err set.
// `code` is the six-digit trust code (X-Orbit-Play-Code), `proof` a 64-hex review proof.
JVal *helper_request(const Helper *h, const char *method, const char *path, const char *code, const char *proof,
                     size_t limit, FlowErr *err);

// SHA-256 of the raw account id bytes and the decimal user id, like the desktop app:
// identifies the PS5 profile a pairing belongs to. False on an invalid status.
bool helper_identity(const JVal *status, char out[65], FlowErr *err);
// The 8 account-id bytes from the status' Base64 field.
bool helper_account_id(const JVal *status, unsigned char out[8]);
