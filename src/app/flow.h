// SPDX-License-Identifier: AGPL-3.0-only
// The connection flow, run one action at a time on a worker thread: find the
// helper, trust this TV, pair the PS5 profile, play. The UI reads a snapshot.
#pragma once
#include "core/util.h"
#include "app/store.h"

#include <stdbool.h>

#define MAX_GAMES 300

typedef enum
{
	ST_NONE,        // nothing selected yet
	ST_FIND,        // looking for the helper
	ST_NO_HELPER,   // nothing answered: start the helper on the PS5
	ST_TRUST,       // enter the six-digit trust code
	ST_SETUP,       // the profile needs Remote Play set up (review)
	ST_RECOVERY,    // an interrupted setup needs restoring (review)
	ST_PAIR,        // trusted; this profile is not paired yet
	ST_READY,       // paired: ready to play
	ST_PAIRING,
	ST_CONNECTING,
	ST_PLAYING,
	ST_RECONNECTING,
} Stage;

typedef enum
{
	ACT_FIND, ACT_LAUNCH, ACT_REPLACE, ACT_TRUST, ACT_REVIEW, ACT_APPLY, ACT_PAIR, ACT_PLAY, ACT_FORGET,
	ACT_POWER_OFF,
} Action;

typedef struct
{
	char id[16];
	char name[128];
	bool ps5;
} Game;

typedef struct
{
	Stage stage;
	bool busy;
	bool cancellable;
	char host[48];
	char user[65];
	char console_name[48];
	char firmware[8];
	char helper_version[24];
	bool version_mismatch;
	char message[320];
	char error[32];
	unsigned serial; // increases with every change, so the UI knows to redraw

	// account setup review
	bool review_ready;
	char review_kind[8]; // "prepare" or "restore"
	bool review_new_identity;

	// playing
	bool login_pin;
	bool login_pin_incorrect;
} FlowState;

void flow_init(void);
void flow_shutdown(void);
// Starts an action; false (with a message) when another one is running.
bool flow_start(Action action, const char *arg);
void flow_cancel(void);
// Stop the stream, then ask the PS5 to turn itself off.
void flow_stop_and_power_off(void);
void flow_snapshot(FlowState *out);

// The installed games, sorted by name; out may be NULL to count them.
int flow_games(Game *out, int max);
void flow_set_game(const char *id); // "" for the PS5's home screen
// The game streams start in: its id ("" for the home screen) and, if wanted, its name.
void flow_game(char id[16], char *name, size_t name_size);

// The store: lock it before reading or changing it from the UI thread.
// Unlocking with save returns false when the file could not be written.
Store *flow_store_lock(void);
bool flow_store_unlock(bool save);
void flow_select(const char *host);
void flow_answer_login_pin(const char *pin);
