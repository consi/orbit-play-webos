// SPDX-License-Identifier: AGPL-3.0-only
// Playing: a 45 s lease on the helper (renewed every 10 s) around one Remote
// Play stream, with reconnects after a network interruption.
#include "app/flow_internal.h"
#include "core/log.h"
#include "media/stream.h"

#include <chiaki/session.h>
#include <string.h>
#include <unistd.h>

#define LEASE_RENEW_MS 10000
#define CONNECT_TIMEOUT_MS 25000
#define MAX_ATTEMPTS 6
#define STATS_LOG_MS 10000

void flow_close_lease(void)
{
	if(!F.session_proof[0])
		return;
	FlowErr ignored;
	Helper quick = F.helper;
	quick.timeout_ms = 3000;
	json_free(helper_request(&quick, "POST", "/v1/session/end", NULL, F.session_proof, 0, &ignored));
	F.session_proof[0] = 0;
}

static bool open_lease(const char *identity, FlowErr *err)
{
	flow_close_lease(); // one left by a lost connection would answer "busy"
	char proof[65];
	if(!flow_session_review(identity, proof, err))
		return false;
	// Kept before the POST: if its answer is lost, the lease can still be released.
	STRSET(F.session_proof, proof);
	JVal *res = flow_req("POST", "/v1/session", NULL, proof, 0, err);
	bool ok = flow_json_is(res, "state", "active");
	if(res && !ok)
		flow_err_set(err, "protocol", "The helper did not confirm the live connection.");
	json_free(res);
	F.renew_at = now_ms() + LEASE_RENEW_MS;
	return ok;
}

// False only when the helper refuses the lease; a network blip is retried.
static bool renew_lease(FlowErr *err)
{
	if(now_ms() < F.renew_at)
		return true;
	Helper quick = F.helper;
	quick.timeout_ms = 3000;
	JVal *res = helper_request(&quick, "POST", "/v1/session", NULL, F.session_proof, 0, err);
	bool active = flow_json_is(res, "state", "active");
	bool blip = !res && flow_err_is(err, "unreachable");
	json_free(res);
	F.renew_at = now_ms() + (active ? LEASE_RENEW_MS : 2000);
	if(active || blip)
		return true;
	flow_err_set(err, "session_expired", "The PS5 connection ended. Find the console again.");
	return false;
}

static void quit_error(int reason, const char *text, bool connected, FlowErr *err)
{
	switch(reason)
	{
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE:
			flow_err_set(err, "rp_in_use", "Remote Play is already in use on this PS5. Wait a few seconds and try again.");
			break;
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_CONNECTION_REFUSED:
		case CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED:
			flow_err_set(err, "refused", "The PS5 refused the stream. Make sure the selected user is logged in with Remote Play enabled.");
			break;
		default:
		{
			char msg[256];
			snprintf(msg, sizeof(msg), "The connection to the PS5 was lost (%s). Check the network, then start playing again.", text[0] ? text : "network");
			flow_err_set(err, connected ? "disconnected" : "connect_failed", msg);
		}
	}
}

// One stream from open to end. True when it ended normally.
static bool stream_once(const Registration *reg, const unsigned char account[8], const Settings *settings,
                        const char *game, bool *connected_once, FlowErr *err)
{
	if(!stream_start(F.helper.host, reg, account, settings, err))
		return false;
	uint64_t deadline = now_ms() + CONNECT_TIMEOUT_MS, stats_at = 0;
	bool connected = false, ok = true;
	int reason = 0;
	char reason_text[128] = "";
	while(!stream_has_quit(&reason, reason_text, sizeof(reason_text)))
	{
		if(flow_cancelled(err))
		{
			ok = false;
			break;
		}
		bool pin_incorrect, pin = stream_login_pin_requested(&pin_incorrect);
		if(pin != F.st.login_pin)
		{
			FlowState *st = flow_edit();
			st->login_pin = pin;
			st->login_pin_incorrect = pin_incorrect;
			flow_commit();
		}
		if(!connected && stream_is_connected())
		{
			connected = *connected_once = true;
			flow_set_state(ST_PLAYING, "");
			char path[64];
			snprintf(path, sizeof(path), "/v1/games/%s/launch", game);
			if(game[0] && !flow_call("POST", path, F.session_proof, NULL))
				flow_set_message("Your stream is open, but the PS5 could not start the chosen game. Start it from the PS5's home screen.");
		}
		if(!connected && !pin && now_ms() > deadline)
		{
			flow_err_set(err, "connect_timeout", "The PS5 did not start streaming. Keep the selected user logged in and try again.");
			ok = false;
			break;
		}
		if(!renew_lease(err))
		{
			ok = false;
			break;
		}
		if(connected && now_ms() >= stats_at)
		{
			// A line every ten seconds tells a slow network from a slow decoder afterwards.
			StreamStats st;
			stream_stats(&st);
			if(stats_at)
				log_msg("stream: %.0f fps, %.2f Mbps, in app %.1f ms (worst %.1f), loss %.1f%%, lost %u, keyframes asked %u, decoder queue %d",
				        st.fps, st.mbps, st.held_ms, st.held_max_ms, st.loss * 100.0f, st.frames_lost, st.idr_requests, st.ndl_queue);
			stats_at = now_ms() + STATS_LOG_MS;
		}
		usleep(100000);
	}
	stream_stop();
	flow_edit()->login_pin = false;
	flow_commit();
	if(!ok)
		return false;
	if(reason == CHIAKI_QUIT_REASON_STOPPED || reason == CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN)
		return true;
	quit_error(reason, reason_text, connected, err);
	return false;
}

bool flow_act_play(FlowErr *err)
{
	Registration reg;
	Settings settings;
	char game[16];
	Store *s = flow_store_lock();
	Console *c = store_console(s, F.helper.host);
	Registration *r = c ? console_registration(c, F.identity) : NULL;
	if(r)
		reg = *r;
	settings = s->settings;
	STRSET(game, c ? c->game : "");
	flow_store_unlock(false);
	if(!r)
	{
		flow_err_set(err, "state", "Pair this console first.");
		return false;
	}
	char before[65];
	STRSET(before, F.identity);
	bool connected_once = false, ended = false;
	for(int attempt = 0; attempt < MAX_ATTEMPTS && !flow_cancelled(err); attempt++)
	{
		unsigned char account[8];
		if(!flow_refresh(err))
			break;
		if(strcmp(F.identity, before) || !helper_account_id(F.status, account))
		{
			flow_err_set(err, "user_changed", "The active user changed. Check the user shown before playing.");
			break;
		}
		char msg[64];
		snprintf(msg, sizeof(msg), "Reconnecting (%d)…", attempt);
		flow_set_state(attempt ? ST_RECONNECTING : ST_CONNECTING, attempt ? msg : "Connecting to your PS5…");
		// Only the first stream starts the chosen game.
		ended = open_lease(before, err) && stream_once(&reg, account, &settings, connected_once ? "" : game, &connected_once, err);
		flow_close_lease();
		if(ended)
			break;
		// The PS5 refuses a new session for a few seconds after one ends.
		bool busy = flow_err_is(err, "rp_in_use") && !connected_once;
		bool dropped = flow_err_is(err, "disconnected") && settings.reconnect && attempt < 3;
		if(!busy && !dropped)
			break;
		log_msg("flow: retrying after %s", err->code);
		flow_nap(busy ? 2000 : 1000 << attempt);
	}
	bool stopped = connected_once && flow_err_is(err, "cancelled");
	bool power_off = (settings.power_off || F.power_off_once) && connected_once && (ended || stopped);
	F.power_off_once = false;
	if(power_off)
	{
		bool off = flow_call("POST", "/v1/power/off", NULL, NULL);
		flow_set_state(ST_READY, off ? "Stream ended. Your PS5 is turning off."
		                             : "Stream ended. The PS5 could not be turned off from here: turn it off with its controller.");
		return true;
	}
	if(ended || stopped)
	{
		flow_set_state(ST_READY, "Stream ended. Ready when you are.");
		return true;
	}
	return false;
}
