// SPDX-License-Identifier: AGPL-3.0-only
// Pairing: the helper makes the PS5 show a Remote Play PIN to itself, hands it
// over, and Chiaki's PS5 registration runs straight against the console.
#include "app/flow_internal.h"
#include "core/log.h"

#include <chiaki/regist.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct
{
	pthread_mutex_t lock;
	bool done, success;
	ChiakiRegisteredHost host;
} RegistWait;

static void regist_cb(ChiakiRegistEvent *event, void *user)
{
	RegistWait *w = user;
	pthread_mutex_lock(&w->lock);
	w->done = true;
	w->success = event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS && event->registered_host;
	if(w->success)
		w->host = *event->registered_host;
	pthread_mutex_unlock(&w->lock);
}

// Wait until the helper has the PIN. Returns the /v1/pair answer or NULL.
static JVal *wait_for_pin(FlowErr *err)
{
	uint64_t deadline = now_ms() + 20000;
	for(;;)
	{
		if(flow_cancelled(err))
			return NULL;
		JVal *pair = flow_req("GET", "/v1/pair", NULL, NULL, 0, err);
		if(!pair || flow_json_is(pair, "state", "ready"))
			return pair;
		bool preparing = flow_json_is(pair, "state", "preparing");
		json_free(pair);
		if(!preparing)
		{
			flow_err_set(err, "expired", "The console pairing request ended before registration. Start a new pairing request.");
			return NULL;
		}
		if(now_ms() >= deadline)
		{
			flow_err_set(err, "native_timeout", "The PS5 pairing API did not respond. Restart the helper before retrying.");
			return NULL;
		}
		flow_nap(250);
	}
}

static bool regist(const char *pin, const unsigned char account[8], ChiakiRegisteredHost *out, FlowErr *err)
{
	RegistWait w;
	memset(&w, 0, sizeof(w));
	pthread_mutex_init(&w.lock, NULL);
	ChiakiRegistInfo info;
	memset(&info, 0, sizeof(info));
	info.target = CHIAKI_TARGET_PS5_1;
	info.host = F.helper.host;
	memcpy(info.psn_account_id, account, sizeof(info.psn_account_id));
	info.pin = (uint32_t)strtoul(pin, NULL, 10);
	ChiakiRegist reg;
	if(chiaki_regist_start(&reg, log_chiaki(), &info, regist_cb, &w) != CHIAKI_ERR_SUCCESS)
	{
		pthread_mutex_destroy(&w.lock);
		flow_err_set(err, "engine", "The pairing engine could not start.");
		return false;
	}
	uint64_t deadline = now_ms() + 35000;
	bool done = false;
	while(!done && !F.cancel && now_ms() < deadline)
	{
		usleep(100000);
		pthread_mutex_lock(&w.lock);
		done = w.done;
		pthread_mutex_unlock(&w.lock);
	}
	if(!done)
		chiaki_regist_stop(&reg);
	chiaki_regist_fini(&reg); // joins: the callback cannot run after this
	pthread_mutex_destroy(&w.lock);
	if(w.done && w.success)
	{
		*out = w.host;
		return true;
	}
	if(!flow_cancelled(err))
		flow_err_set(err, done ? "pair_failed" : "pair_timeout",
		             done ? "The PS5 did not accept pairing. Keep the selected profile logged in, turn on Settings > System > Remote Play > Enable Remote Play, then try again."
		                  : "Registration timed out. Keep the same user logged in, then try again.");
	return false;
}

bool flow_act_pair(FlowErr *err)
{
	if(!F.status)
	{
		flow_err_set(err, "state", "Find and trust the console first.");
		return false;
	}
	char before[65];
	STRSET(before, F.identity);
	if(!flow_refresh(err))
		return false;
	if(strcmp(F.identity, before))
	{
		flow_err_set(err, "user_changed", "The active PS5 user changed. Check the user shown, then pair again.");
		return false;
	}
	flow_set_state(ST_PAIRING, "Pairing with your PS5…");
	char proof[65];
	if(!flow_session_review(before, proof, err) || !flow_call("POST", "/v1/pair", proof, err))
		return false;

	bool ok = false;
	ChiakiRegisteredHost host;
	JVal *pair = wait_for_pin(err);
	const char *pin = json_str(pair, "pin");
	unsigned char account[8];
	if(!pair)
		goto done;
	if(!flow_same_profile(pair, before, "The active PS5 user changed during pairing. Find the console again.", err))
		goto done;
	if(!pin || strlen(pin) != 8 || strspn(pin, "0123456789") != 8 || !helper_account_id(pair, account))
	{
		flow_err_set(err, "protocol", "The helper returned an invalid pairing response.");
		goto done;
	}
	if(!regist(pin, account, &host, err))
		goto done;
	JVal *after = flow_req("GET", "/v1/status", NULL, NULL, 0, err);
	bool same = flow_same_profile(after, before, "The active user changed. Pair again with the intended user.", err);
	json_free(after);
	if(!same)
		goto done;

	Store *s = flow_store_lock();
	Registration *reg = console_add_registration(store_add_console(s, F.helper.host), before);
	memcpy(reg->regist_key, host.rp_regist_key, sizeof(reg->regist_key));
	memcpy(reg->morning, host.rp_key, sizeof(reg->morning));
	reg->key_type = host.rp_key_type;
	STRSET(reg->nickname, host.server_nickname);
	bool saved = flow_store_unlock(true);
	STRSET(flow_edit()->console_name, host.server_nickname);
	flow_commit();
	flow_set_state(ST_READY, saved ? "Paired. Your PS5 is ready."
	                               : "Paired, but the pairing could not be saved on this TV. It lasts until the app closes.");
	log_msg("flow: paired");
	ok = true;
done:
	json_free(pair);
	flow_call("POST", "/v1/cancel", NULL, NULL); // releases the helper's pairing state either way
	return ok;
}
