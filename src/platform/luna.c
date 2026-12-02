// SPDX-License-Identifier: AGPL-3.0-only
#include "platform/luna.h"
#include "core/log.h"
#include "core/util.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

// libhelpers.so.2 (webos-helpers/libhelpers.h), opened at runtime so a TV
// without it only loses the features built on it.
typedef struct LSHandle LSHandle;
typedef struct LSMessage LSMessage;
typedef struct
{
	bool (*callback)(LSHandle *sh, LSMessage *reply, void *ctx);
	void *userdata;
	void *unknown;
	int multiple; // a subscription, not one answer
	int pub;
	unsigned long ret_token;
} HContext;

typedef struct
{
	HContext context; // first: the library hands this address back
	LunaReply on_reply;
	void *user;
} Call;

// The library keeps a call's context while it waits for the answer, so calls
// take slots from a small ring; nothing here makes more than a few at a time.
#define CALLS 16
static Call g_calls[CALLS];
static int g_next;
static int (*h_call)(const char *uri, const char *payload, HContext *context);
static const char *(*h_message)(LSMessage *msg);

static bool on_message(LSHandle *sh, LSMessage *reply, void *ctx)
{
	(void)sh;
	Call *call = ctx;
	const char *text = h_message(reply);
	JVal *msg = text ? json_parse(text, strlen(text)) : NULL;
	if(call->on_reply)
		call->on_reply(msg, call->user);
	json_free(msg);
	return true;
}

static bool load(void)
{
	static bool tried;
	if(!tried)
	{
		tried = true;
		void *lib = dlopen("libhelpers.so.2", RTLD_NOW | RTLD_LOCAL);
		if(lib)
		{
			*(void **)&h_call = dlsym(lib, "HLunaServiceCall");
			*(void **)&h_message = dlsym(lib, "HLunaServiceMessage");
		}
		if(!h_call || !h_message)
		{
			h_call = NULL;
			log_msg("luna: the TV's helper library is not available");
		}
	}
	return h_call != NULL;
}

bool luna_call(const char *uri, const char *payload, LunaReply on_reply, void *user, bool subscribe)
{
	if(!load())
		return false;
	Call *call = &g_calls[g_next];
	g_next = (g_next + 1) % CALLS;
	*call = (Call){ .context = { .callback = on_message, .multiple = subscribe, .pub = 1 }, .on_reply = on_reply, .user = user };
	call->context.userdata = call;
	return h_call(uri, payload, &call->context) == 0;
}

const char *luna_app_id(void)
{
	const char *id = getenv("APPID");
	return id && *id ? id : ORBIT_APP_ID;
}
