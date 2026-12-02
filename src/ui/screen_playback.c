// SPDX-License-Identifier: AGPL-3.0-only
// Playback settings. One column: Up/Down moves, Left/Right (or OK) changes.
#include "ui/screens.h"

#include <stdlib.h>
#include <string.h>

enum { ID_ROW = 60 };

static const char *const ON_OFF[] = { "Off", "On" };
static const char *const RESOLUTIONS[] = { "360p", "540p", "720p", "1080p" };
static const int RESOLUTION_VALUES[] = { 360, 540, 720, 1080 };
static const char *const FRAME_RATES[] = { "30", "60" };
static const int FRAME_RATE_VALUES[] = { 30, 60 };
static const char *const BITRATES[] = { "5", "10", "15", "20", "30", "40", "50" };
static const int BITRATE_VALUES[] = { 5000, 10000, 15000, 20000, 30000, 40000, 50000 };
static const char *const CODECS[] = { "H.264", "HEVC" };
static const char *const RUMBLE[] = { "Off", "Weak", "Normal", "Strong" };

typedef enum { SET_RESOLUTION, SET_FPS, SET_BITRATE, SET_CODEC, SET_RECONNECT, SET_RUMBLE, SET_HAPTICS, SET_MOTION,
	           SET_GAME_PICTURE, SET_STATS, SET_POWER_OFF, SET_COUNT } SettingId;

static const struct
{
	const char *label;
	const char *const *options;
	int count;
	const int *values; // NULL: the value is the option's index
	const char *about;
} ROWS[SET_COUNT] = {
	[SET_RESOLUTION] = { "Resolution", RESOLUTIONS, 4, RESOLUTION_VALUES, "1080p looks best on a TV. Use a lower resolution if the picture stutters." },
	[SET_FPS] = { "Frame rate", FRAME_RATES, 2, FRAME_RATE_VALUES, "60 fps for action games. 30 fps needs half the bandwidth." },
	[SET_BITRATE] = { "Bitrate (Mbps)", BITRATES, 7, BITRATE_VALUES, "15 Mbps suits most homes. On Ethernet, 30 Mbps or more gives a cleaner picture. On Wi-Fi, try 10." },
	[SET_CODEC] = { "Video codec", CODECS, 2, NULL, "HEVC gives a better picture for the same bitrate. The TV decodes both in hardware." },
	[SET_RECONNECT] = { "Reconnect if dropped", ON_OFF, 2, NULL, "Try again up to three times after a network interruption." },
	[SET_RUMBLE] = { "Rumble", RUMBLE, 4, NULL, "How strongly the controller's motors play the game's rumble." },
	[SET_HAPTICS] = { "Haptics as rumble", ON_OFF, 2, NULL, "Play the PS5's DualSense haptics as rumble." },
	[SET_MOTION] = { "Motion controls", ON_OFF, 2, NULL, "Send the controller's gyro and accelerometer to the PS5 for motion aiming." },
	[SET_GAME_PICTURE] = { "Game picture mode", ON_OFF, 2, NULL, "Select the TV's Game picture mode while you play. It has the shortest delay. Your own picture mode comes back when you stop." },
	[SET_STATS] = { "Statistics while playing", ON_OFF, 2, NULL, "Show frame rate, bitrate and packet loss in a corner while you play." },
	[SET_POWER_OFF] = { "Turn PS5 off afterwards", ON_OFF, 2, NULL, "When you stop playing, the PS5 turns itself off." },
};

static int get(const Settings *s, SettingId id)
{
	switch(id)
	{
		case SET_RESOLUTION: return s->resolution;
		case SET_FPS: return s->fps;
		case SET_BITRATE: return s->bitrate;
		case SET_CODEC: return s->codec;
		case SET_RECONNECT: return s->reconnect;
		case SET_RUMBLE: return s->rumble;
		case SET_HAPTICS: return s->haptics;
		case SET_MOTION: return s->motion;
		case SET_GAME_PICTURE: return s->game_picture;
		case SET_STATS: return s->stats;
		default: return s->power_off;
	}
}

static void set(Settings *s, SettingId id, int v)
{
	switch(id)
	{
		case SET_RESOLUTION: s->resolution = v; break;
		case SET_FPS: s->fps = v; break;
		case SET_BITRATE: s->bitrate = v; break;
		case SET_CODEC: s->codec = v; break;
		case SET_RECONNECT: s->reconnect = v; break;
		case SET_RUMBLE: s->rumble = v; break;
		case SET_HAPTICS: s->haptics = v; break;
		case SET_MOTION: s->motion = v; break;
		case SET_GAME_PICTURE: s->game_picture = v; break;
		case SET_STATS: s->stats = v; break;
		default: s->power_off = v; break;
	}
}

static int nearest(const int *values, int n, int v)
{
	int best = 0;
	for(int i = 1; i < n; i++)
		if(abs(values[i] - v) < abs(values[best] - v))
			best = i;
	return best;
}

static void draw(uint64_t t)
{
	(void)t;
	scr_frame("Playback");
	Store *store = flow_store_lock();
	Settings before = store->settings, *s = &store->settings;
	int x = 110, w = 1060, h = 66, gap = 6, y = 170;
	for(int i = 0; i < SET_COUNT; i++, y += h + gap)
	{
		int value = get(s, i);
		int index = ROWS[i].values ? nearest(ROWS[i].values, ROWS[i].count, value) : value;
		index = ui_choice(ID_ROW + i, (Rect){ x, y, w, h }, ROWS[i].label, ROWS[i].options, ROWS[i].count, index);
		set(s, i, ROWS[i].values ? ROWS[i].values[index] : index);
	}
	bool changed = memcmp(&before, s, sizeof(before)) != 0;
	if(!flow_store_unlock(changed))
		app_toast("This setting could not be saved on the TV. It applies until the app closes.");

	Rect panel = { 1250, 170, 560, 790 };
	ui_panel(panel);
	int focus = ui_focus() - ID_ROW;
	gfx_text(F_HEAD, "About this", panel.x + 36, panel.y + 32, C_YELLOW, ALIGN_LEFT);
	if(focus >= 0 && focus < SET_COUNT)
		gfx_wrap(F_BODY, ROWS[focus].about, panel.x + 36, panel.y + 100, panel.w - 72, C_CREAM, ALIGN_LEFT);
	gfx_wrap(F_SMALL, "Left / Right changes the setting. Changes are saved for your next stream.", panel.x + 36,
	         panel.y + panel.h - 120, panel.w - 72, C_MUTED, ALIGN_LEFT);
	scr_back();
	scr_footer((Hint[]){ { "X", "Change" }, { "O", "Back" } }, 2);
}

const Screen screen_playback = { .draw = draw };
