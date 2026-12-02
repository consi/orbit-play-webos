// SPDX-License-Identifier: AGPL-3.0-only
// Getting to a trusted helper: find it, start or replace it on the PS5, trust
// this TV, review and apply account setup, forget a PS5, turn it off.
#include "app/flow_internal.h"
#include "app/app.h"
#include "core/log.h"
#include "net/loader.h"

#include <stdlib.h>
#include <string.h>

bool flow_act_find(const char *host, FlowErr *err)
{
	if(!flow_use_host(host, err))
		return false;
	F.games_loaded = false;
	F.ngames = 0;
	F.have_helper = false;
	json_free(F.status);
	F.status = NULL;
	FlowState *st = flow_edit();
	st->user[0] = st->console_name[0] = st->firmware[0] = st->helper_version[0] = 0;
	st->review_ready = false;
	flow_commit();
	flow_set_state(ST_FIND, "Looking for the Orbit Play helper…");
	log_msg("flow: find %s", F.helper.host);
	if(flow_refresh(err))
		return true;
	if(flow_err_is(err, "unreachable"))
		flow_err_set(err, "unreachable",
		             "No Orbit Play helper answered at this address. Choose Start helper on PS5, or run orbit-play.elf with your payload loader.");
	return false;
}

// The helper ELF shipped in the app (a PS5 helper is a 64-bit x86-64 ELF).
// The caller frees it: 6 MB are not kept for the app's whole life.
static uint8_t *bundled_helper(size_t *len)
{
	char path[512];
	snprintf(path, sizeof(path), "%s/assets/orbit-play.elf", app_dir());
	FILE *f = fopen(path, "rb");
	if(!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *buf = n >= 64 && n <= 64 << 20 ? malloc((size_t)n) : NULL;
	bool ok = buf && fread(buf, 1, (size_t)n, f) == (size_t)n && !memcmp(buf, "\x7f" "ELF\x02\x01", 6) && buf[18] == 62;
	fclose(f);
	if(!ok)
	{
		free(buf);
		return NULL;
	}
	*len = (size_t)n;
	return buf;
}

static void loader_ports(int *manager_port, int *loader_port)
{
	Store *s = flow_store_lock();
	*manager_port = s->manager_port;
	*loader_port = s->loader_port;
	flow_store_unlock(false);
}

// Wait until the helper answers (want_up) or stops answering.
static bool wait_health(int ms, bool want_up, FlowErr *err)
{
	uint64_t deadline = now_ms() + (uint64_t)ms;
	Helper probe = F.helper;
	probe.timeout_ms = 2000;
	for(;;)
	{
		if(flow_cancelled(err))
			return false;
		FlowErr e;
		JVal *h = helper_request(&probe, "GET", "/v1/health", NULL, NULL, 0, &e);
		bool up = h != NULL || !flow_err_is(&e, "unreachable");
		json_free(h);
		if(up == want_up)
			return true;
		if(now_ms() >= deadline)
			return false;
		flow_nap(500);
	}
}

bool flow_act_launch(const char *host, FlowErr *err)
{
	if(!flow_use_host(host, err))
		return false;
	if(wait_health(0, true, err))
		return flow_act_find(host, err); // already running
	if(flow_cancelled(err))
		return false;
	size_t len = 0;
	uint8_t *elf = bundled_helper(&len);
	if(!elf)
	{
		flow_err_set(err, "helper_missing", "This app's copy of the PS5 helper is missing. Install Orbit Play again.");
		return false;
	}
	flow_set_state(ST_FIND, "Sending the Orbit Play helper to your PS5…");
	int manager_port, loader_port;
	loader_ports(&manager_port, &loader_port);
	const char *method = "";
	bool sent = loader_start_helper(F.helper.host, elf, len, manager_port, loader_port, &method, err);
	free(elf);
	if(!sent)
		return false;
	log_msg("flow: helper sent (%s)", method);
	flow_set_message("Waiting for the helper to start…");
	if(!wait_health(20000, true, err))
	{
		if(!flow_err_is(err, "cancelled"))
			flow_err_set(err, "launch_timeout", "The helper was sent but has not answered yet. Check the PS5 for a message, then choose Find again.");
		return false;
	}
	return flow_act_find(host, err);
}

bool flow_act_replace(const char *host, FlowErr *err)
{
	static const char *MANUAL = "The running helper could not be stopped from here. Stop it in Payload Manager on the PS5, or restart the PS5.";
	if(!flow_use_host(host, err))
		return false;
	flow_set_state(ST_FIND, "Stopping the helper on your PS5…");
	FlowErr e;
	JVal *health = flow_req("GET", "/v1/health", NULL, NULL, 0, &e);
	if(health)
	{
		long long pid = 0;
		json_int(health, "pid", &pid);
		json_free(health);
		// Helpers since 0.6.0 stop themselves for a TV they trust; older ones need Payload Manager.
		bool stopped = F.helper.token[0] && flow_call("POST", "/v1/quit", NULL, &e);
		if(!stopped && flow_err_is(&e, "streaming"))
		{
			*err = e;
			return false;
		}
		if(!stopped)
		{
			int manager_port, loader_port;
			loader_ports(&manager_port, &loader_port);
			if(pid <= 1 || !loader_manager_stop(F.helper.host, manager_port, pid, err))
			{
				flow_err_set(err, "replace_manual", MANUAL);
				return false;
			}
		}
		if(!wait_health(10000, false, err))
		{
			if(!flow_err_is(err, "cancelled"))
				flow_err_set(err, "replace_manual", MANUAL);
			return false;
		}
	}
	return flow_act_launch(host, err);
}

bool flow_act_trust(const char *code, FlowErr *err)
{
	if(!F.helper.host[0])
	{
		flow_err_set(err, "state", "Find the console first.");
		return false;
	}
	F.helper.token[0] = 0;
	JVal *res = flow_req("POST", "/v1/unlock", code, NULL, 0, err);
	if(!res)
		return false;
	const char *token = json_str(res, "token");
	bool valid = is_hex64(token);
	if(valid)
		STRSET(F.helper.token, token);
	else
		flow_err_set(err, "protocol", "The helper returned an invalid device token.");
	json_free(res);
	if(!valid)
		return false;
	// A home key outlives helper restarts; the code's own token does not.
	FlowErr kerr;
	JVal *key = flow_req("POST", "/v1/trust/key", NULL, NULL, 0, &kerr);
	const char *k = json_str(key, "key");
	bool remembered = is_hex64(k);
	if(remembered)
		STRSET(F.helper.token, k);
	json_free(key);
	bool ok = flow_refresh(err);
	if(!remembered)
		flow_set_message("This PS5 could not save this TV, so it will ask for its code again after its helper restarts.");
	return ok;
}

// The helper's route for account setup: kind is "prepare" or "restore".
static const char *setup_path(const char *kind) { return !strcmp(kind, "prepare") ? "/v1/prepare" : "/v1/restore"; }

bool flow_act_review(const char *kind, FlowErr *err)
{
	if(!F.have_helper || (strcmp(kind, "prepare") && strcmp(kind, "restore")))
	{
		flow_err_set(err, "state", "Find the console first.");
		return false;
	}
	FlowState *st = flow_edit();
	bool mismatch = st->version_mismatch;
	st->review_ready = false;
	flow_commit();
	if(mismatch)
	{
		flow_err_set(err, "version_mismatch", "Account setup needs the Orbit Play " ORBIT_VERSION " helper. Choose Replace helper first.");
		return false;
	}
	JVal *status = flow_req("GET", "/v1/status", NULL, NULL, 0, err);
	JVal *res = status ? flow_req("GET", setup_path(kind), NULL, NULL, 0, err) : NULL;
	char identity[65];
	bool ok = res && helper_identity(status, identity, err) &&
	          flow_same_profile(res, identity, "The PS5 profile changed. Review setup again.", err);
	if(ok && !is_hex64(json_str(res, "proof")))
	{
		flow_err_set(err, "protocol", "The setup review is invalid. Find the console again.");
		ok = false;
	}
	if(ok)
	{
		STRSET(F.review_proof, json_str(res, "proof"));
		STRSET(F.review_identity, identity);
		const char *user = json_str(status, "user");
		st = flow_edit();
		st->review_ready = true;
		STRSET(st->review_kind, kind);
		st->review_new_identity = json_is_true(res, "new_identity");
		STRSET(st->user, user ? user : "Local user");
		flow_commit();
	}
	json_free(res);
	json_free(status);
	return ok;
}

bool flow_act_apply(const char *kind, FlowErr *err)
{
	FlowState *st = flow_edit();
	bool ready = st->review_ready && !strcmp(st->review_kind, kind);
	st->review_ready = false;
	flow_commit();
	if(!ready || !is_hex64(F.review_proof))
	{
		flow_err_set(err, "review_required", "Review the selected user and confirm before making changes.");
		return false;
	}
	JVal *status = flow_req("GET", "/v1/status", NULL, NULL, 0, err);
	bool same = flow_same_profile(status, F.review_identity, "The PS5 profile changed. Review setup again.", err);
	json_free(status);
	if(!same)
		return false;
	bool applied = flow_call("POST", setup_path(kind), F.review_proof, err);
	F.review_proof[0] = 0; // single use
	if(!applied)
		return false;
	FlowErr after;
	flow_refresh(&after); // the stage now shows what is still needed, if anything
	bool tested = !strcmp(F.st.firmware, "13.60");
	if(!strcmp(kind, "prepare"))
		flow_set_message(tested ? "Local setup saved. Choose Pair with PS5."
		                        : "Local setup saved. Restart your PS5, run the helper again, then pair.");
	else
		flow_set_message("Backup restored. Restart your PS5 and run the helper again. Any assigned account ID was kept to protect newer saves.");
	return true;
}

bool flow_act_forget(const char *host, FlowErr *err)
{
	Helper h;
	memset(&h, 0, sizeof(h));
	Store *s = flow_store_lock();
	Console *c = store_console(s, host);
	if(c)
	{
		STRSET(h.host, c->host);
		STRSET(h.token, c->token);
	}
	flow_store_unlock(false);
	if(!c)
	{
		flow_err_set(err, "console", "That PS5 is not saved on this TV.");
		return false;
	}
	if(h.token[0])
	{
		// Ask the PS5 to drop this TV's key; it only can while its helper runs.
		h.timeout_ms = 2000;
		FlowErr ignored;
		json_free(helper_request(&h, "POST", "/v1/trust/forget", NULL, NULL, 0, &ignored));
	}
	s = flow_store_lock();
	store_remove_console(s, host);
	flow_store_unlock(true);
	if(!strcmp(F.helper.host, host))
	{
		memset(&F.helper, 0, sizeof(F.helper));
		json_free(F.status);
		F.status = NULL;
		F.have_helper = false;
		FlowState *st = flow_edit();
		st->host[0] = st->user[0] = st->console_name[0] = st->firmware[0] = st->helper_version[0] = 0;
		flow_commit();
	}
	flow_set_state(ST_NONE, "This TV forgot that PS5.");
	return true;
}

bool flow_act_power_off(FlowErr *err)
{
	if(!flow_call("POST", "/v1/power/off", NULL, err))
		return false;
	flow_set_message("Your PS5 is turning off.");
	return true;
}
