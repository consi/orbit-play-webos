// SPDX-License-Identifier: AGPL-3.0-only
// What the TV remembers: saved PS5s, this TV's home key for each, the pairing of
// each PS5 profile, and playback settings. One JSON file, mode 0600.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MAX_CONSOLES 8
#define MAX_REGS 6

typedef struct
{
	char identity[65];      // profile identity (see helper_identity)
	char nickname[33];      // the PS5's own name
	uint8_t regist_key[16]; // rp_regist_key
	uint8_t morning[16];    // rp_key
	uint32_t key_type;
} Registration;

typedef struct
{
	char host[48];
	char name[48];      // the user's name for it (or empty)
	char token[65];     // this TV's home key there
	char identity[65];  // the profile last seen
	char game[16];      // title id streams start in, or ""
	Registration regs[MAX_REGS];
	int nregs;
} Console;

typedef enum { CODEC_H264 = 0, CODEC_HEVC = 1 } Codec;
typedef enum { RUMBLE_OFF = 0, RUMBLE_WEAK, RUMBLE_NORMAL, RUMBLE_STRONG } RumbleLevel;

typedef struct
{
	int resolution; // 360, 540, 720, 1080
	int fps;        // 30, 60
	int bitrate;    // kbps, 1000..50000
	Codec codec;
	RumbleLevel rumble;
	bool reconnect;
	bool power_off;   // turn the PS5 off when the stream ends
	bool haptics;     // haptics as rumble
	bool motion;      // send the controller's motion sensors
	bool stats;       // show the statistics bar while playing
	bool game_picture; // select the TV's Game picture mode while playing
} Settings;

typedef struct
{
	Console consoles[MAX_CONSOLES];
	int nconsoles;
	int selected; // index or -1
	Settings settings;
	int manager_port, loader_port;
} Store;

void store_defaults(Store *s);
void store_init_path(void);
const char *store_dir(void);
bool store_load(Store *s);
bool store_save(const Store *s);

Console *store_console(Store *s, const char *host);
Console *store_add_console(Store *s, const char *host);
void store_remove_console(Store *s, const char *host);
Registration *console_registration(Console *c, const char *identity);
Registration *console_add_registration(Console *c, const char *identity);
