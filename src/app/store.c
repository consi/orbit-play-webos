// SPDX-License-Identifier: AGPL-3.0-only
#include "app/store.h"
#include "core/json.h"
#include "net/loader.h"
#include "core/util.h"
#include "core/log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define JSON_BOOL(v) ((v) ? "true" : "false")

static char g_dir[256];
static char g_path[300];

void store_defaults(Store *s)
{
	memset(s, 0, sizeof(*s));
	s->selected = -1;
	s->settings = (Settings){ .resolution = 1080, .fps = 60, .bitrate = 15000, .codec = CODEC_H264,
	                          .rumble = RUMBLE_NORMAL, .reconnect = true, .power_off = false, .haptics = true,
	                          .motion = true, .stats = false, .game_picture = true };
	s->manager_port = LOADER_MANAGER_PORT;
	s->loader_port = LOADER_ELF_PORT;
}

const char *store_dir(void) { return g_dir; }

static bool writable_dir(const char *dir)
{
	// mkdir -p: parents shared with other apps stay open, ours is private
	char path[256];
	STRSET(path, dir);
	for(char *p = path + 1; *p; p++)
		if(*p == '/')
		{
			*p = 0;
			// A folder this app makes for all apps (palm/data) stays open to the
			// others, whatever the umask: each app runs as its own user.
			if(mkdir(path, 0777) == 0)
				chmod(path, 01777);
			*p = '/';
		}
	mkdir(dir, 0700);
	char probe[300];
	snprintf(probe, sizeof(probe), "%s/.probe", dir);
	int fd = open(probe, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if(fd < 0)
		return false;
	close(fd);
	unlink(probe);
	return true;
}

void store_init_path(void)
{
	// A jailed native app runs as its own user; its install directory (HOME) belongs to
	// root and is replaced on update. Developer-mode storage is persistent and writable,
	// so keep the state beside the installed apps, where an update leaves it alone.
	const char *home = getenv("HOME");
	const char *appid = getenv("APPID");
	char dev_dir[256], home_dir[256];
	snprintf(dev_dir, sizeof(dev_dir), "/media/developer/apps/usr/palm/data/%s", appid && *appid ? appid : ORBIT_APP_ID);
	snprintf(home_dir, sizeof(home_dir), "%s/data", home && *home ? home : "/nonexistent");
	const char *candidates[4] = { getenv("ORBIT_DATA"), dev_dir, home_dir, "/tmp/orbitplay" };
	for(int i = 0; i < 4; i++)
		if(candidates[i] && writable_dir(candidates[i]))
		{
			STRSET(g_dir, candidates[i]);
			break;
		}
	snprintf(g_path, sizeof(g_path), "%s/state.json", g_dir);
	log_msg("store: %s", g_path);
}

static int int_or(const JVal *o, const char *k, int def, int lo, int hi)
{
	long long v;
	return json_int(o, k, &v) && v >= lo && v <= hi ? (int)v : def;
}

static bool bool_or(const JVal *o, const char *k, bool def)
{
	bool b;
	return json_bool(o, k, &b) ? b : def;
}

bool store_load(Store *s)
{
	store_defaults(s);
	FILE *f = fopen(g_path, "rb");
	if(!f)
		return false;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	if(len <= 0 || len > 1 << 20)
	{
		fclose(f);
		return false;
	}
	char *buf = malloc((size_t)len);
	size_t got = buf ? fread(buf, 1, (size_t)len, f) : 0;
	fclose(f);
	JVal *root = json_parse(buf, got);
	free(buf);
	if(!root)
	{
		// Keep the damaged file for recovery; never overwrite it silently.
		char bad[320];
		snprintf(bad, sizeof(bad), "%s.bad", g_path);
		rename(g_path, bad);
		log_msg("store: state file unreadable, kept as %s; starting fresh", bad);
		return false;
	}
	JVal *st = json_get(root, "settings");
	Settings *t = &s->settings;
	t->resolution = int_or(st, "resolution", t->resolution, 360, 1080);
	if(t->resolution != 360 && t->resolution != 540 && t->resolution != 720 && t->resolution != 1080)
		t->resolution = 1080;
	t->fps = int_or(st, "fps", t->fps, 30, 60) == 30 ? 30 : 60;
	t->bitrate = int_or(st, "bitrate", t->bitrate, 1000, 50000);
	t->codec = int_or(st, "codec", t->codec, 0, 1);
	t->rumble = int_or(st, "rumble", t->rumble, 0, 3);
	t->reconnect = bool_or(st, "reconnect", t->reconnect);
	t->power_off = bool_or(st, "power_off", t->power_off);
	t->haptics = bool_or(st, "haptics", t->haptics);
	t->motion = bool_or(st, "motion", t->motion);
	t->stats = bool_or(st, "stats", t->stats);
	t->game_picture = bool_or(st, "game_picture", t->game_picture);
	s->manager_port = int_or(root, "manager_port", s->manager_port, 1, 65535);
	s->loader_port = int_or(root, "loader_port", s->loader_port, 1, 65535);

	JVal *consoles = json_get(root, "consoles");
	for(JVal *c = consoles && consoles->type == J_ARR ? consoles->child : NULL; c && s->nconsoles < MAX_CONSOLES; c = c->next)
	{
		char host[48];
		if(!lan_address(json_str(c, "host"), host, sizeof(host), NULL))
			continue;
		Console *con = &s->consoles[s->nconsoles++];
		memset(con, 0, sizeof(*con));
		STRSET(con->host, host);
		STRSET(con->name, json_str(c, "name"));
		if(is_hex64(json_str(c, "token")))
			STRSET(con->token, json_str(c, "token"));
		if(is_hex64(json_str(c, "identity")))
			STRSET(con->identity, json_str(c, "identity"));
		const char *game = json_str(c, "game");
		if(game && strlen(game) == 9)
			STRSET(con->game, game);
		JVal *regs = json_get(c, "registrations");
		for(JVal *r = regs && regs->type == J_ARR ? regs->child : NULL; r && con->nregs < MAX_REGS; r = r->next)
		{
			Registration *reg = &con->regs[con->nregs];
			memset(reg, 0, sizeof(*reg));
			long long kt = 0;
			if(!is_hex64(json_str(r, "identity")) || !hex_decode(reg->regist_key, json_str(r, "regist_key"), 16) ||
			   !hex_decode(reg->morning, json_str(r, "morning"), 16))
				continue;
			STRSET(reg->identity, json_str(r, "identity"));
			STRSET(reg->nickname, json_str(r, "nickname"));
			json_int(r, "key_type", &kt);
			reg->key_type = (uint32_t)kt;
			con->nregs++;
		}
	}
	long long sel;
	if(json_int(root, "selected", &sel) && sel >= 0 && sel < s->nconsoles)
		s->selected = (int)sel;
	json_free(root);
	log_msg("store: loaded %d console(s)", s->nconsoles);
	return true;
}

bool store_save(const Store *s)
{
	SBuf sb;
	sb_init(&sb);
	const Settings *t = &s->settings;
	sb_printf(&sb, "{\"version\":1,\"selected\":%d,\"manager_port\":%d,\"loader_port\":%d,", s->selected,
	          s->manager_port, s->loader_port);
	sb_printf(&sb, "\"settings\":{\"resolution\":%d,\"fps\":%d,\"bitrate\":%d,\"codec\":%d,\"rumble\":%d,"
	               "\"reconnect\":%s,\"power_off\":%s,\"haptics\":%s,\"motion\":%s,\"stats\":%s,\"game_picture\":%s},",
	          t->resolution, t->fps, t->bitrate, t->codec, t->rumble, JSON_BOOL(t->reconnect),
	          JSON_BOOL(t->power_off), JSON_BOOL(t->haptics), JSON_BOOL(t->motion),
	          JSON_BOOL(t->stats), JSON_BOOL(t->game_picture));
	sb_puts(&sb, "\"consoles\":[");
	for(int i = 0; i < s->nconsoles; i++)
	{
		const Console *c = &s->consoles[i];
		if(i)
			sb_putc(&sb, ',');
		sb_puts(&sb, "{\"host\":");
		sb_json_str(&sb, c->host);
		sb_puts(&sb, ",\"name\":");
		sb_json_str(&sb, c->name);
		sb_puts(&sb, ",\"token\":");
		sb_json_str(&sb, c->token);
		sb_puts(&sb, ",\"identity\":");
		sb_json_str(&sb, c->identity);
		sb_puts(&sb, ",\"game\":");
		sb_json_str(&sb, c->game);
		sb_puts(&sb, ",\"registrations\":[");
		for(int k = 0; k < c->nregs; k++)
		{
			const Registration *r = &c->regs[k];
			char rk[33], mo[33];
			hex_encode(rk, r->regist_key, 16);
			hex_encode(mo, r->morning, 16);
			if(k)
				sb_putc(&sb, ',');
			sb_puts(&sb, "{\"identity\":");
			sb_json_str(&sb, r->identity);
			sb_puts(&sb, ",\"nickname\":");
			sb_json_str(&sb, r->nickname);
			sb_printf(&sb, ",\"regist_key\":\"%s\",\"morning\":\"%s\",\"key_type\":%u}", rk, mo, r->key_type);
		}
		sb_puts(&sb, "]}");
	}
	sb_puts(&sb, "]}\n");

	// Flash storage wears with every write: write only what differs from the file.
	static char *written;
	if(!written)
	{
		// First save of this run: what the file holds counts as written.
		FILE *f = fopen(g_path, "rb");
		char *have = f ? calloc(1, sb.len + 2) : NULL;
		if(have && fread(have, 1, sb.len + 1, f) == sb.len)
			written = have;
		else
			free(have);
		if(f)
			fclose(f);
	}
	if(written && !strcmp(written, sb.buf))
	{
		sb_free(&sb);
		return true;
	}
	// Write atomically: a crash or power cut never leaves half a file.
	char tmp[320];
	snprintf(tmp, sizeof(tmp), "%s.tmp", g_path);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	bool ok = fd >= 0 && write(fd, sb.buf, sb.len) == (ssize_t)sb.len;
	if(fd >= 0)
	{
		fsync(fd);
		close(fd);
	}
	ok = ok && rename(tmp, g_path) == 0;
	if(ok)
	{
		free(written);
		written = sb.buf; // kept to compare the next save with
	}
	else
	{
		log_msg("store: save failed (%s)", strerror(errno));
		sb_free(&sb);
	}
	return ok;
}

Console *store_console(Store *s, const char *host)
{
	for(int i = 0; i < s->nconsoles; i++)
		if(!strcmp(s->consoles[i].host, host))
			return &s->consoles[i];
	return NULL;
}

Console *store_add_console(Store *s, const char *host)
{
	Console *c = store_console(s, host);
	if(c)
		return c;
	if(s->nconsoles == MAX_CONSOLES)
	{
		// Drop the oldest unselected one.
		int drop = s->selected == 0 ? 1 : 0;
		memmove(&s->consoles[drop], &s->consoles[drop + 1], sizeof(Console) * (size_t)(s->nconsoles - drop - 1));
		s->nconsoles--;
		if(s->selected > drop)
			s->selected--;
	}
	c = &s->consoles[s->nconsoles++];
	memset(c, 0, sizeof(*c));
	STRSET(c->host, host);
	return c;
}

void store_remove_console(Store *s, const char *host)
{
	for(int i = 0; i < s->nconsoles; i++)
		if(!strcmp(s->consoles[i].host, host))
		{
			memmove(&s->consoles[i], &s->consoles[i + 1], sizeof(Console) * (size_t)(s->nconsoles - i - 1));
			s->nconsoles--;
			if(s->selected == i)
				s->selected = s->nconsoles ? 0 : -1;
			else if(s->selected > i)
				s->selected--;
			return;
		}
}

Registration *console_registration(Console *c, const char *identity)
{
	for(int i = 0; c && identity && i < c->nregs; i++)
		if(!strcmp(c->regs[i].identity, identity))
			return &c->regs[i];
	return NULL;
}

Registration *console_add_registration(Console *c, const char *identity)
{
	Registration *r = console_registration(c, identity);
	if(r)
		return r;
	if(c->nregs == MAX_REGS)
	{
		memmove(&c->regs[0], &c->regs[1], sizeof(Registration) * (MAX_REGS - 1));
		c->nregs--;
	}
	r = &c->regs[c->nregs++];
	memset(r, 0, sizeof(*r));
	STRSET(r->identity, identity);
	return r;
}
