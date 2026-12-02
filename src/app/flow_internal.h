// SPDX-License-Identifier: AGPL-3.0-only
// Shared by the flow_*.c files only: the worker's context and its helpers.
#pragma once
#include "app/flow.h"
#include "net/helper.h"

#include <pthread.h>

typedef struct
{
	pthread_mutex_t lock; // guards st, games, pending action
	pthread_cond_t cond;
	pthread_t thread;
	bool running;

	bool pending;
	Action action;
	char arg[128];
	volatile bool cancel;
	volatile bool power_off_once;

	FlowState st;
	Store store;
	pthread_mutex_t store_lock;

	// Worker-thread only below.
	Helper helper;
	JVal *status; // last /v1/status
	char identity[65];
	bool have_helper;
	char review_proof[65];
	char review_identity[65];
	char session_proof[65];
	uint64_t renew_at;

	Game games[MAX_GAMES];
	int ngames;
	bool games_loaded;
} FlowCtx;

extern FlowCtx F;

// Change the snapshot: flow_edit() locks, flow_commit() bumps the serial, unlocks and wakes the UI.
FlowState *flow_edit(void);
void flow_commit(void);
void flow_set_state(Stage stage, const char *message); // message may be NULL: unchanged
void flow_set_message(const char *message);

bool flow_cancelled(FlowErr *err);
void flow_nap(int ms); // sleeps in steps so Stop answers quickly

// A helper request with the worker's helper. NULL with err set on failure.
JVal *flow_req(const char *method, const char *path, const char *code, const char *proof, size_t limit, FlowErr *err);
// The same, when only success matters.
bool flow_call(const char *method, const char *path, const char *proof, FlowErr *err);
bool flow_json_is(const JVal *obj, const char *key, const char *value);
// True when obj describes the profile `expected`; otherwise err is user_changed with `changed`.
bool flow_same_profile(const JVal *obj, const char *expected, const char *changed, FlowErr *err);
// Point the worker's helper at host (validated), with this TV's saved key for it.
bool flow_use_host(const char *host_arg, FlowErr *err);
bool flow_refresh(FlowErr *err);
// A fresh review proof for a pairing or a stream of the profile `expected`.
bool flow_session_review(const char *expected, char proof[65], FlowErr *err);

// Actions (worker thread). Each returns false with err set.
bool flow_act_find(const char *host, FlowErr *err);
bool flow_act_launch(const char *host, FlowErr *err);
bool flow_act_replace(const char *host, FlowErr *err);
bool flow_act_trust(const char *code, FlowErr *err);
bool flow_act_review(const char *kind, FlowErr *err);
bool flow_act_apply(const char *kind, FlowErr *err);
bool flow_act_forget(const char *host, FlowErr *err);
bool flow_act_power_off(FlowErr *err);
bool flow_act_pair(FlowErr *err);
bool flow_act_play(FlowErr *err);
void flow_close_lease(void);
