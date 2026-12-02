// SPDX-License-Identifier: AGPL-3.0-only
// The flow's worker thread, its snapshot for the UI, and the helpers every
// action uses. The actions are in flow_setup.c, flow_pair.c and flow_play.c.
#include "app/flow_internal.h"
#include "app/app.h"
#include "core/log.h"
#include "media/stream.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

FlowCtx F;

// ---------------------------------------------------------------- snapshot

FlowState *flow_edit(void)
{
	pthread_mutex_lock(&F.lock);
	return &F.st;
}

void flow_commit(void)
{
	F.st.serial++;
	pthread_mutex_unlock(&F.lock);
	app_wake();
}

void flow_set_state(Stage stage, const char *message)
{
	FlowState *st = flow_edit();
	st->stage = stage;
	if(message)
		STRSET(st->message, message);
	flow_commit();
}

void flow_set_message(const char *message)
{
	STRSET(flow_edit()->message, message);
	flow_commit();
}

bool flow_cancelled(FlowErr *err)
{
	if(!F.cancel)
		return false;
	flow_err_set(err, "cancelled", "Stopped. Ready to try again.");
	return true;
}

void flow_nap(int ms)
{
	for(int t = 0; t < ms && !F.cancel; t += 50)
		usleep(50000);
}

// ---------------------------------------------------------------- helper calls

JVal *flow_req(const char *method, const char *path, const char *code, const char *proof, size_t limit, FlowErr *err)
{
	return helper_request(&F.helper, method, path, code, proof, limit, err);
}

bool flow_call(const char *method, const char *path, const char *proof, FlowErr *err)
{
	FlowErr ignored;
	JVal *res = flow_req(method, path, NULL, proof, 0, err ? err : &ignored);
	json_free(res);
	return res != NULL;
}

bool flow_json_is(const JVal *obj, const char *key, const char *value)
{
	const char *s = json_str(obj, key);
	return s && !strcmp(s, value);
}

bool flow_same_profile(const JVal *obj, const char *expected, const char *changed, FlowErr *err)
{
	char id[65];
	if(!obj || !helper_identity(obj, id, err))
		return false;
	if(strcmp(id, expected))
	{
		flow_err_set(err, "user_changed", changed);
		return false;
	}
	return true;
}

bool flow_use_host(const char *host_arg, FlowErr *err)
{
	char host[48];
	if(!lan_address(host_arg, host, sizeof(host), err))
		return false;
	memset(&F.helper, 0, sizeof(F.helper));
	STRSET(F.helper.host, host);
	Store *s = flow_store_lock();
	Console *c = store_console(s, host);
	if(c)
		STRSET(F.helper.token, c->token);
	flow_store_unlock(false);
	STRSET(flow_edit()->host, host);
	flow_commit();
	return true;
}

static bool check_helper(FlowErr *err)
{
	JVal *health = flow_req("GET", "/v1/health", NULL, NULL, 0, err);
	if(!health)
		return false;
	long long protocol = 0;
	if(!flow_json_is(health, "app", "orbit-play") || !json_int(health, "protocol", &protocol) || protocol != HELPER_PROTOCOL)
	{
		json_free(health);
		flow_err_set(err, "protocol", "This is not a compatible Orbit Play helper (protocol 3 is needed).");
		return false;
	}
	const char *version = json_str(health, "version");
	FlowState *st = flow_edit();
	STRSET(st->helper_version, version && strlen(version) < sizeof(st->helper_version) ? version : "unknown");
	st->version_mismatch = strcmp(st->helper_version, ORBIT_VERSION) != 0;
	flow_commit();
	json_free(health);
	F.have_helper = true;
	return true;
}

static int by_name(const void *a, const void *b) { return strcasecmp(((const Game *)a)->name, ((const Game *)b)->name); }

static void load_games(void)
{
	static Game list[MAX_GAMES]; // worker thread only
	FlowErr err;
	JVal *res = flow_req("GET", "/v1/games", NULL, NULL, 400000, &err);
	JVal *games = json_get(res, "games");
	int n = 0;
	for(JVal *g = games && games->type == J_ARR ? games->child : NULL; g && n < MAX_GAMES; g = g->next)
	{
		const char *id = json_str(g, "id"), *name = json_str(g, "name");
		if(!id || strlen(id) != 9)
			continue;
		Game *game = &list[n++];
		STRSET(game->id, id);
		STRSET(game->name, name && *name ? name : id);
		game->ps5 = flow_json_is(g, "platform", "ps5");
	}
	json_free(res);
	qsort(list, (size_t)n, sizeof(Game), by_name);
	flow_edit();
	memcpy(F.games, list, sizeof(Game) * (size_t)n);
	F.ngames = n;
	F.games_loaded = true;
	flow_commit();
}

bool flow_refresh(FlowErr *err)
{
	if(!check_helper(err))
		return false;
	JVal *status = flow_req("GET", "/v1/status", NULL, NULL, 0, err);
	char identity[65];
	if(!status || !helper_identity(status, identity, err))
	{
		json_free(status);
		return false;
	}
	json_free(F.status);
	F.status = status;
	STRSET(F.identity, identity);

	// Only a helper that answered as trusted becomes the selected PS5.
	Store *s = flow_store_lock();
	Console *c = store_add_console(s, F.helper.host);
	s->selected = (int)(c - s->consoles);
	STRSET(c->token, F.helper.token);
	STRSET(c->identity, identity);
	Registration *reg = console_registration(c, identity);
	char nickname[48];
	STRSET(nickname, reg ? reg->nickname : "");
	flow_store_unlock(true);

	const char *user = json_str(status, "user"), *firmware = json_str(status, "firmware");
	FlowState *st = flow_edit();
	STRSET(st->user, user ? user : "Local user");
	STRSET(st->firmware, firmware && strlen(firmware) < sizeof(st->firmware) ? firmware : "");
	STRSET(st->console_name, nickname);
	st->stage = reg ? ST_READY : ST_PAIR;
	flow_commit();

	if(!F.games_loaded)
		load_games();

	bool rp_enabled = true;
	json_bool(status, "remote_play_enabled", &rp_enabled);
	if(json_is_true(status, "preparation_pending"))
		flow_err_set(err, "recovery_required", "Restore the saved account settings before trying setup again. Your account ID will stay the same.");
	else if(!json_is_true(status, "activated"))
		flow_err_set(err, "activation_required", "This PS5 profile has no local account ID yet. Set up Remote Play for it before pairing.");
	else if(!rp_enabled)
		flow_err_set(err, "remote_play_disabled", "Remote Play is off for this profile. Set it up using its existing account ID.");
	else
		return true;
	return false;
}

bool flow_session_review(const char *expected, char proof[65], FlowErr *err)
{
	// The helper answers "busy" while a pairing worker releases its state.
	uint64_t deadline = now_ms() + 4000;
	JVal *review;
	for(;;)
	{
		if(flow_cancelled(err))
			return false;
		review = flow_req("GET", "/v1/session", NULL, NULL, 0, err);
		if(review || !flow_err_is(err, "busy") || now_ms() >= deadline)
			break;
		flow_nap(200);
	}
	bool ok = flow_same_profile(review, expected, "The PS5 profile changed. Check the user shown before continuing.", err);
	const char *p = json_str(review, "proof");
	if(ok && !is_hex64(p))
	{
		flow_err_set(err, "protocol", "The helper returned an invalid connection review.");
		ok = false;
	}
	if(ok)
		str_set(proof, 65, p);
	json_free(review);
	return ok;
}

// ---------------------------------------------------------------- worker

// Where an error leaves the flow, so the screen offers the next useful step.
static Stage stage_after(const FlowErr *err, Stage s)
{
	if(flow_err_is(err, "locked"))
		return ST_TRUST;
	if(flow_err_is(err, "recovery_required"))
		return ST_RECOVERY;
	if(flow_err_is(err, "remote_play_disabled") || flow_err_is(err, "activation_required"))
		return ST_SETUP;
	if(flow_err_is(err, "unreachable") || flow_err_is(err, "loader_unavailable") || flow_err_is(err, "launch_timeout"))
		return ST_NO_HELPER;
	if(s == ST_CONNECTING || s == ST_PLAYING || s == ST_RECONNECTING)
		return ST_READY;
	if(s == ST_PAIRING)
		return ST_PAIR;
	if(s == ST_FIND)
		return ST_NO_HELPER;
	return s;
}

static bool run(Action action, const char *arg, FlowErr *err)
{
	switch(action)
	{
		case ACT_FIND: return flow_act_find(arg, err);
		case ACT_LAUNCH: return flow_act_launch(arg, err);
		case ACT_REPLACE: return flow_act_replace(arg, err);
		case ACT_TRUST: return flow_act_trust(arg, err);
		case ACT_REVIEW: return flow_act_review(arg, err);
		case ACT_APPLY: return flow_act_apply(arg, err);
		case ACT_PAIR: return flow_act_pair(err);
		case ACT_PLAY: return flow_act_play(err);
		case ACT_FORGET: return flow_act_forget(arg, err);
		case ACT_POWER_OFF: return flow_act_power_off(err);
	}
	return false;
}

static void *worker(void *unused)
{
	(void)unused;
	pthread_mutex_lock(&F.lock);
	while(F.running)
	{
		if(!F.pending)
		{
			pthread_cond_wait(&F.cond, &F.lock);
			continue;
		}
		Action action = F.action;
		char arg[sizeof(F.arg)];
		STRSET(arg, F.arg);
		F.pending = false;
		F.st.busy = true;
		F.st.cancellable = action == ACT_PAIR || action == ACT_PLAY || action == ACT_LAUNCH || action == ACT_REPLACE;
		F.st.error[0] = F.st.message[0] = 0;
		flow_commit();

		FlowErr err;
		memset(&err, 0, sizeof(err));
		bool ok = run(action, arg, &err);
		if(!ok)
			log_msg("flow: %s (%s)", err.code, err.msg);

		FlowState *st = flow_edit();
		if(!ok)
		{
			STRSET(st->error, flow_err_is(&err, "cancelled") ? "" : err.code);
			STRSET(st->message, err.msg);
			st->stage = stage_after(&err, st->stage);
		}
		st->busy = st->cancellable = false;
		F.cancel = false;
		flow_commit();
		pthread_mutex_lock(&F.lock);
	}
	pthread_mutex_unlock(&F.lock);
	return NULL;
}

// ---------------------------------------------------------------- public

void flow_init(void)
{
	pthread_mutex_init(&F.lock, NULL);
	pthread_mutex_init(&F.store_lock, NULL);
	pthread_cond_init(&F.cond, NULL);
	store_init_path();
	store_load(&F.store);
	Store *s = &F.store;
	if(s->selected >= 0 && s->selected < s->nconsoles)
	{
		Console *c = &s->consoles[s->selected];
		Registration *r = console_registration(c, c->identity);
		STRSET(F.st.host, c->host);
		STRSET(F.st.console_name, r ? r->nickname : "");
	}
	F.running = true;
	pthread_create(&F.thread, NULL, worker, NULL);
}

void flow_shutdown(void)
{
	F.cancel = true;
	pthread_mutex_lock(&F.lock);
	F.running = false;
	pthread_cond_broadcast(&F.cond);
	pthread_mutex_unlock(&F.lock);
	pthread_join(F.thread, NULL);
	stream_stop();
	flow_close_lease();
}

bool flow_start(Action action, const char *arg)
{
	pthread_mutex_lock(&F.lock);
	bool ok = !F.st.busy && !F.pending;
	if(ok)
	{
		F.action = action;
		STRSET(F.arg, arg);
		F.pending = true;
		F.cancel = false;
		pthread_cond_broadcast(&F.cond);
	}
	pthread_mutex_unlock(&F.lock);
	return ok;
}

void flow_cancel(void)
{
	FlowState *st = flow_edit();
	if(st->busy && st->cancellable && !F.cancel)
	{
		F.cancel = true;
		STRSET(st->message, "Stopping…");
	}
	flow_commit();
}

void flow_stop_and_power_off(void)
{
	F.power_off_once = true;
	flow_cancel();
}

void flow_snapshot(FlowState *out)
{
	pthread_mutex_lock(&F.lock);
	*out = F.st;
	pthread_mutex_unlock(&F.lock);
}

// The saved record of the PS5 the screens show; the store must be locked.
static Console *selected_console(Store *s)
{
	char host[48];
	pthread_mutex_lock(&F.lock);
	STRSET(host, F.st.host);
	pthread_mutex_unlock(&F.lock);
	return store_console(s, host);
}

int flow_games(Game *out, int max)
{
	pthread_mutex_lock(&F.lock);
	int n = F.ngames < max ? F.ngames : max;
	if(out)
		memcpy(out, F.games, sizeof(Game) * (size_t)n);
	pthread_mutex_unlock(&F.lock);
	return n;
}

void flow_game(char id[16], char *name, size_t name_size)
{
	Store *s = flow_store_lock();
	Console *c = selected_console(s);
	str_set(id, 16, c ? c->game : "");
	flow_store_unlock(false);
	if(!name)
		return;
	str_set(name, name_size, "");
	pthread_mutex_lock(&F.lock);
	for(int i = 0; i < F.ngames; i++)
		if(!strcmp(F.games[i].id, id))
			str_set(name, name_size, F.games[i].name);
	pthread_mutex_unlock(&F.lock);
}

void flow_set_game(const char *id)
{
	Store *s = flow_store_lock();
	Console *c = selected_console(s);
	if(c)
		STRSET(c->game, id);
	flow_store_unlock(c != NULL);
	flow_edit();
	flow_commit();
}

Store *flow_store_lock(void)
{
	pthread_mutex_lock(&F.store_lock);
	return &F.store;
}

bool flow_store_unlock(bool save)
{
	bool ok = !save || store_save(&F.store);
	pthread_mutex_unlock(&F.store_lock);
	return ok;
}

void flow_select(const char *host)
{
	Store *s = flow_store_lock();
	Console *c = store_console(s, host);
	if(c)
		s->selected = (int)(c - s->consoles);
	flow_store_unlock(c != NULL);
	STRSET(flow_edit()->host, host);
	flow_commit();
}

void flow_answer_login_pin(const char *pin)
{
	stream_set_login_pin(pin);
	flow_edit()->login_pin = false;
	flow_commit();
}
