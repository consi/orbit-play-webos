// SPDX-License-Identifier: AGPL-3.0-only
// Calls on the TV's Luna service bus, through webOS' helper library. Replies
// arrive on the main thread, from the event loop the TV's SDL already runs.
#pragma once
#include "core/json.h"

#include <stdbool.h>

// reply is the parsed answer (NULL when it was not JSON); it is freed after the call.
typedef void (*LunaReply)(const JVal *reply, void *user);

// False when the helper library is missing or the call could not be sent.
// With subscribe, on_reply runs for every message of the subscription.
bool luna_call(const char *uri, const char *payload, LunaReply on_reply, void *user, bool subscribe);
// The id the TV knows this app by.
const char *luna_app_id(void);
