// SPDX-License-Identifier: AGPL-3.0-only
// Unit tests for the platform-independent modules. They run on the build machine.
#include "app/store.h"
#include "core/json.h"
#include "core/util.h"
#include "media/hevc.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_failed;

#define CHECK(cond)                                                                                                    \
	do                                                                                                                 \
	{                                                                                                                  \
		if(!(cond))                                                                                                    \
		{                                                                                                              \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
			g_failed++;                                                                                                \
		}                                                                                                              \
	} while(0)

static void test_json(void)
{
	const char *text = "{\"app\":\"orbit-play\",\"protocol\":3,\"link\":true,\"name\":\"caf\\u00e9 \\\"x\\\"\","
	                   "\"games\":[{\"id\":\"PPSA01234\"},{\"id\":\"CUSA00001\"}],\"none\":null}";
	JVal *v = json_parse(text, strlen(text));
	CHECK(v && v->type == J_OBJ);
	long long protocol = 0;
	CHECK(json_int(v, "protocol", &protocol) && protocol == 3);
	CHECK(json_is_true(v, "link"));
	CHECK(!json_is_true(v, "protocol"));
	CHECK(!strcmp(json_str(v, "name"), "caf\xc3\xa9 \"x\""));
	CHECK(json_str(v, "protocol") == NULL); // a number is not a string
	JVal *games = json_get(v, "games");
	CHECK(games && games->type == J_ARR && games->child && games->child->next && !games->child->next->next);
	json_free(v);

	// Malformed or hostile input is refused, never half-read.
	const char *bad[] = { "", "{", "{\"a\":}", "[1,2", "{\"a\":1} x", "\"unterminated", "{\"a\":01e}" };
	for(size_t i = 0; i < ARRAY_LEN(bad); i++)
		CHECK(json_parse(bad[i], strlen(bad[i])) == NULL);
	char deep[200];
	memset(deep, '[', sizeof(deep));
	CHECK(json_parse(deep, sizeof(deep)) == NULL);

	SBuf sb;
	sb_init(&sb);
	sb_json_str(&sb, "a\"b\\c\n");
	CHECK(!strcmp(sb.buf, "\"a\\\"b\\\\c\\u000a\""));
	sb_free(&sb);
}

static void test_util(void)
{
	char out[48];
	FlowErr err;
	CHECK(lan_address("192.168.1.20", out, sizeof(out), &err) && !strcmp(out, "192.168.1.20"));
	CHECK(lan_address("10.0.0.7", out, sizeof(out), &err));
	CHECK(lan_address("172.16.0.9", out, sizeof(out), &err));
	CHECK(!lan_address("8.8.8.8", out, sizeof(out), &err) && flow_err_is(&err, "address"));
	CHECK(!lan_address("172.32.0.1", out, sizeof(out), &err));
	CHECK(!lan_address("192.168.1.", out, sizeof(out), &err));
	CHECK(!lan_address("ps5.local", out, sizeof(out), &err));
	CHECK(!lan_address(NULL, out, sizeof(out), NULL));

	char key[65];
	memset(key, 'a', 64);
	key[64] = 0;
	CHECK(is_hex64(key));
	key[10] = 'G';
	CHECK(!is_hex64(key));
	CHECK(!is_hex64("abc") && !is_hex64(NULL));

	uint8_t bytes[4] = { 0x00, 0x7f, 0xa5, 0xff }, back[4];
	char hex[9];
	hex_encode(hex, bytes, 4);
	CHECK(!strcmp(hex, "007fa5ff"));
	CHECK(hex_decode(back, hex, 4) && !memcmp(bytes, back, 4));
	CHECK(!hex_decode(back, "007fa5", 4) && !hex_decode(back, "zz7fa5ff", 4));

	char small[4];
	STRSET(small, "truncated");
	CHECK(!strcmp(small, "tru"));
	STRSET(small, NULL);
	CHECK(small[0] == 0);
}

static void test_store(void)
{
	char dir[] = "/tmp/orbit-test-XXXXXX";
	CHECK(mkdtemp(dir) != NULL);
	setenv("ORBIT_DATA", dir, 1);
	store_init_path();

	Store a;
	store_defaults(&a);
	CHECK(!store_load(&a) && a.nconsoles == 0 && a.selected == -1); // first run: defaults
	a.settings.bitrate = 30000;
	a.settings.codec = CODEC_HEVC;
	a.settings.stats = true;
	a.settings.game_picture = false;
	Console *c = store_add_console(&a, "192.168.1.20");
	memset(c->token, 'b', 64);
	memset(c->identity, 'c', 64);
	STRSET(c->game, "PPSA01234");
	Registration *r = console_add_registration(c, c->identity);
	STRSET(r->nickname, "Living \"room\" PS5");
	for(int i = 0; i < 16; i++)
		r->regist_key[i] = (uint8_t)i, r->morning[i] = (uint8_t)(255 - i);
	a.selected = 0;
	CHECK(store_save(&a));

	Store b;
	CHECK(store_load(&b));
	CHECK(b.nconsoles == 1 && b.selected == 0);
	CHECK(b.settings.bitrate == 30000 && b.settings.codec == CODEC_HEVC && b.settings.stats && !b.settings.game_picture);
	Console *d = store_console(&b, "192.168.1.20");
	CHECK(d && !strcmp(d->token, c->token) && !strcmp(d->game, "PPSA01234"));
	Registration *q = console_registration(d, d->identity);
	CHECK(q && !strcmp(q->nickname, "Living \"room\" PS5") && !memcmp(q->regist_key, r->regist_key, 16) &&
	      !memcmp(q->morning, r->morning, 16));

	// A damaged file never takes the app down, and is kept aside.
	char path[300], bad[320];
	snprintf(path, sizeof(path), "%s/state.json", dir);
	snprintf(bad, sizeof(bad), "%s.bad", path);
	FILE *f = fopen(path, "w");
	fputs("{\"consoles\":[{\"host\":", f);
	fclose(f);
	CHECK(!store_load(&b) && b.nconsoles == 0 && b.settings.resolution == 1080);
	CHECK(access(bad, F_OK) == 0);

	// Out-of-range values fall back to defaults; a public address is dropped.
	f = fopen(path, "w");
	fputs("{\"settings\":{\"resolution\":999,\"bitrate\":9999999,\"fps\":45},\"consoles\":[{\"host\":\"8.8.8.8\"}],\"selected\":5}", f);
	fclose(f);
	CHECK(store_load(&b));
	CHECK(b.settings.resolution == 1080 && b.settings.bitrate == 15000 && b.settings.fps == 60);
	CHECK(b.nconsoles == 0 && b.selected == -1);

	store_remove_console(&a, "192.168.1.20");
	CHECK(a.nconsoles == 0 && a.selected == -1);
	for(int i = 0; i < MAX_CONSOLES + 2; i++) // the oldest is dropped when full
	{
		char host[32];
		snprintf(host, sizeof(host), "10.0.0.%d", i + 1);
		store_add_console(&a, host);
	}
	CHECK(a.nconsoles == MAX_CONSOLES && store_console(&a, "10.0.0.1") == NULL && store_console(&a, "10.0.0.10") != NULL);

	unlink(path);
	unlink(bad);
	rmdir(dir);
}

// The parameter sets a PS5 sends for 1080p HEVC (VPS, SPS, PPS).
static const uint8_t PS5_HEVC_HEADER[] = {
	0x00, 0x00, 0x00, 0x01, 0x40, 0x01, 0x0c, 0x01, 0xff, 0xff, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0xb0, 0x00, 0x00, 0x03,
	0x00, 0x00, 0x03, 0x00, 0x96, 0x0a, 0xc0, 0x90, 0x00, 0x00, 0x00, 0x01, 0x42, 0x01, 0x01, 0x01, 0x60, 0x00, 0x00, 0x03,
	0x00, 0xb0, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x96, 0xa0, 0x03, 0xc0, 0x80, 0x11, 0x07, 0xcb, 0xc2, 0xb9, 0x24,
	0x29, 0x52, 0x70, 0x16, 0xa0, 0x20, 0x20, 0x20, 0x80, 0x00, 0x07, 0xd2, 0x00, 0x01, 0xd4, 0xc0, 0x20, 0xe5, 0xa1, 0xe3,
	0xd0, 0x00, 0x00, 0x00, 0x01, 0x44, 0x01, 0xc0, 0xf3, 0xc0, 0x4c, 0x90,
};

// The first bytes of a P frame from a PS5: nine pictures listed, the newest one used.
static const uint8_t PS5_HEVC_FRAME[] = { 0x00, 0x00, 0x00, 0x01, 0x02, 0x01, 0xd1, 0x85, 0x7a, 0xaa, 0xa6, 0x17, 0x80, 0x8f, 0x93, 0x03, 0x45, 0x09, 0xc8, 0x0a };

static void test_hevc(void)
{
	HevcStream hs;
	hevc_stream_init(&hs, PS5_HEVC_HEADER, sizeof(PS5_HEVC_HEADER));
	CHECK(hs.ok && hs.poc_bits == 4 && hs.cabac_init && !hs.sao);
	uint8_t out[256];
	bool missing = true;
	size_t n = hevc_trim_refs(&hs, PS5_HEVC_FRAME, sizeof(PS5_HEVC_FRAME), out, sizeof(out), 2, &missing);
	// The list shrinks, so the header does; what follows it is copied as it is.
	CHECK(n > 8 && n < sizeof(PS5_HEVC_FRAME) && !missing);
	CHECK(!memcmp(out + n - 6, PS5_HEVC_FRAME + sizeof(PS5_HEVC_FRAME) - 6, 6));
	// Cut already: nothing to do. A keyframe, garbage or an unknown stream: left alone.
	uint8_t again[256];
	CHECK(hevc_trim_refs(&hs, out, n, again, sizeof(again), 2, &missing) == 0);
	CHECK(hevc_trim_refs(&hs, (const uint8_t *)"\0\0\0\1\x28\x01\xac\x64\x94", 9, out, sizeof(out), 2, &missing) == 0);
	CHECK(hevc_trim_refs(&hs, (const uint8_t *)"not a frame", 11, out, sizeof(out), 2, &missing) == 0);
	HevcStream unknown = { 0 };
	CHECK(hevc_trim_refs(&unknown, PS5_HEVC_FRAME, sizeof(PS5_HEVC_FRAME), out, sizeof(out), 2, &missing) == 0);
	hevc_stream_init(&hs, PS5_HEVC_HEADER, 40); // cut short: not understood
	CHECK(!hs.ok);
}

int main(void)
{
	test_json();
	test_util();
	test_store();
	test_hevc();
	printf(g_failed ? "%d check(s) failed\n" : "all checks passed\n", g_failed);
	return g_failed ? 1 : 0;
}
