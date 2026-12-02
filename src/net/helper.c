// SPDX-License-Identifier: AGPL-3.0-only
#include "net/helper.h"
#include "core/http.h"
#include "core/log.h"

#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>

static const struct
{
	const char *code, *msg;
} MESSAGES[] = {
	{ "setup_unavailable", "This PS5 helper does not offer account setup. No setup changes were made." },
	{ "review_required", "The review expired or console settings changed. Review setup again." },
	{ "snapshot_failed", "The helper could not read all account settings. Nothing was written." },
	{ "configuration_unsupported", "This profile's settings format is not supported. Nothing was changed." },
	{ "backup_failed", "The helper could not back up the account settings. Check console storage before retrying setup." },
	{ "backup_invalid", "The account-settings backup could not be verified. It was left untouched." },
	{ "no_backup", "There is no Orbit Play account-settings backup for this profile." },
	{ "already_prepared", "This profile already has a setup backup. Restart the PS5, or choose Restore account settings." },
	{ "recovery_required", "Setup was interrupted. Choose Restore account settings before continuing." },
	{ "restore_conflict", "Account settings changed after setup. Restore stopped to preserve those changes." },
	{ "locked", "Enter the code from the PS5 notification to trust this TV." },
	{ "code", "That code did not match. Check the PS5 notification." },
	{ "rate_limit", "Too many code attempts. Wait one minute before trying again." },
	{ "inactive", "Log into the user you want to play as on your PS5." },
	{ "activation_required", "Set up Remote Play to create a local account ID for this PS5 profile." },
	{ "busy", "The PS5 is already preparing a pairing request. Wait for it to finish." },
	{ "user_changed", "The active PS5 user changed. Find the console again before pairing." },
	{ "native_error", "The PS5 Remote Play API returned an error. Restart the helper and try again." },
	{ "expired", "Pairing expired. Try pairing again." },
	{ "remote_play_disabled", "Enable Remote Play for this profile using its existing account ID." },
	{ "session_expired", "The PS5 profile or connection changed. Find the console again before playing." },
	{ "live_failed", "The helper could not prepare the live connection. Restart the helper before retrying." },
	{ "live_recovery", "The helper could not restore its temporary connection settings. Restart the helper." },
	{ "link_home", "Play away from home is not available in the TV version." },
	{ "route", "This PS5 helper is too old for this request. Update the helper on your PS5." },
	{ "streaming", "Someone is streaming from this PS5 or pairing with it. Stop that first, or wait a minute." },
	{ "game", "That game is no longer installed on the PS5." },
	{ "game_failed", "The PS5 could not start that game." },
	{ "power_failed", "The PS5 could not be turned off from here." },
};

JVal *helper_request(const Helper *h, const char *method, const char *path, const char *code, const char *proof,
                     size_t limit, FlowErr *err)
{
	char headers[512];
	int n = snprintf(headers, sizeof(headers), "X-Orbit-Play-Client: 1\r\n");
	if(proof)
	{
		if(!is_hex64(proof))
		{
			flow_err_set(err, "review_required", "Review again before confirming.");
			return NULL;
		}
		n += snprintf(headers + n, sizeof(headers) - (size_t)n, "X-Orbit-Play-Review: %s\r\n", proof);
	}
	if(h->token[0])
		n += snprintf(headers + n, sizeof(headers) - (size_t)n, "Authorization: Bearer %s\r\n", h->token);
	if(code)
	{
		bool ok = strlen(code) == 6;
		for(const char *c = code; *c; c++)
			ok = ok && *c >= '0' && *c <= '9';
		if(!ok)
		{
			flow_err_set(err, "code", "Enter the six-digit Orbit Play code from your PS5 notification.");
			return NULL;
		}
		snprintf(headers + n, sizeof(headers) - (size_t)n, "X-Orbit-Play-Code: %s\r\n", code);
	}
	HttpResponse res;
	HttpResult r = http_request(h->host, HELPER_PORT, method, path, headers, NULL, 0,
	                            h->timeout_ms > 0 ? h->timeout_ms : 6000, limit ? limit : 8192, &res);
	if(r == HTTP_REFUSED || r == HTTP_NETWORK)
	{
		flow_err_set(err, "unreachable",
		             "The helper is not responding. Keep the PS5 on the same network with the Orbit Play helper running.");
		return NULL;
	}
	JVal *data = r == HTTP_OK ? json_parse(res.body, res.body_len) : NULL;
	int status = res.status;
	http_response_free(&res);
	if(!data || data->type != J_OBJ)
	{
		json_free(data);
		flow_err_set(err, "protocol", "This address did not return a valid Orbit Play helper response.");
		return NULL;
	}
	if(status >= 400)
	{
		const char *c = json_str(data, "code");
		const char *msg = "The PS5 helper could not complete that request.";
		const char *name = "helper";
		for(size_t i = 0; c && i < sizeof(MESSAGES) / sizeof(MESSAGES[0]); i++)
			if(!strcmp(c, MESSAGES[i].code))
			{
				msg = MESSAGES[i].msg;
				name = MESSAGES[i].code;
			}
		flow_err_set(err, name, msg);
		json_free(data);
		log_msg("helper: %s %s -> %d %s", method, path, status, name);
		return NULL;
	}
	return data;
}

static int b64val(char c)
{
	if(c >= 'A' && c <= 'Z') return c - 'A';
	if(c >= 'a' && c <= 'z') return c - 'a' + 26;
	if(c >= '0' && c <= '9') return c - '0' + 52;
	if(c == '+') return 62;
	if(c == '/') return 63;
	return -1;
}

bool helper_account_id(const JVal *status, unsigned char out[8])
{
	const char *s = json_str(status, "account_id");
	if(!s || strlen(s) != 12 || s[11] != '=')
		return false;
	unsigned char buf[9];
	int o = 0;
	for(int i = 0; i < 12; i += 4)
	{
		int v[4];
		for(int k = 0; k < 4; k++)
			v[k] = s[i + k] == '=' ? 0 : b64val(s[i + k]);
		if(v[0] < 0 || v[1] < 0 || v[2] < 0 || v[3] < 0)
			return false;
		unsigned x = ((unsigned)v[0] << 18) | ((unsigned)v[1] << 12) | ((unsigned)v[2] << 6) | (unsigned)v[3];
		buf[o++] = (unsigned char)(x >> 16);
		if(o < 9) buf[o++] = (unsigned char)(x >> 8);
		if(o < 9) buf[o++] = (unsigned char)x;
	}
	memcpy(out, buf, 8);
	return true;
}

bool helper_identity(const JVal *status, char out[65], FlowErr *err)
{
	unsigned char raw[8];
	long long user_id;
	if(!helper_account_id(status, raw) || !json_int(status, "user_id", &user_id))
	{
		flow_err_set(err, "protocol", "The helper returned invalid user information.");
		return false;
	}
	unsigned char msg[8 + 24];
	memcpy(msg, raw, 8);
	int n = snprintf((char *)msg + 8, 24, "%lld", user_id);
	unsigned char digest[SHA256_DIGEST_LENGTH];
	SHA256(msg, 8 + (size_t)n, digest);
	for(int i = 0; i < 32; i++)
		sprintf(out + i * 2, "%02x", digest[i]);
	out[64] = 0;
	return true;
}
