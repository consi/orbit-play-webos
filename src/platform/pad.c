// SPDX-License-Identifier: AGPL-3.0-only
#include "platform/pad.h"
#include "core/log.h"
#include "core/util.h"

#include <SDL.h>
#include <chiaki/orientation.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

// The SDK's kernel headers predate some codes the TV's kernel (5.4) reports.
#ifndef BTN_SOUTH
#define BTN_SOUTH 0x130
#endif
#ifndef BTN_EAST
#define BTN_EAST 0x131
#endif
#ifndef BTN_NORTH
#define BTN_NORTH 0x133
#endif
#ifndef BTN_WEST
#define BTN_WEST 0x134
#endif
#ifndef BTN_DPAD_UP
#define BTN_DPAD_UP 0x220
#define BTN_DPAD_DOWN 0x221
#define BTN_DPAD_LEFT 0x222
#define BTN_DPAD_RIGHT 0x223
#endif
#ifndef INPUT_PROP_ACCELEROMETER
#define INPUT_PROP_ACCELEROMETER 0x06
#endif
#ifndef EVIOCGPROP
#define EVIOCGPROP(len) _IOC(_IOC_READ, 'E', 0x09, len)
#endif
#ifndef MSC_TIMESTAMP
#define MSC_TIMESTAMP 0x05
#endif
#ifndef ABS_MT_SLOT
#define ABS_MT_SLOT 0x2f
#endif
#ifndef ABS_MT_POSITION_X
#define ABS_MT_POSITION_X 0x35
#define ABS_MT_POSITION_Y 0x36
#endif
#ifndef ABS_MT_TRACKING_ID
#define ABS_MT_TRACKING_ID 0x39
#endif

#define BIT(arr, n) ((arr[(n) / 8] >> ((n) % 8)) & 1)
#define STICK_NAV 18000      // stick deflection that counts as a direction
#define REPEAT_FIRST_MS 380
#define REPEAT_MS 110
#define CHORD_WINDOW_MS 120 // Create or Options alone reaches the PS5 after this long

uint32_t pad_wake_event;

typedef enum { LAYOUT_STANDARD, LAYOUT_HID } Layout;

typedef struct
{
	int fd;
	char path[32];
	struct input_absinfo abs[ABS_CNT > 0x40 ? 0x40 : ABS_CNT];
} Node;

static struct
{
	pthread_t thread;
	bool running;
	int wake_pipe[2];
	pthread_mutex_t lock;
	pthread_mutex_t cb_lock; // held while the stream callback runs

	Node pad, touch, motion;
	char name[64], uniq[32];
	Layout layout;
	bool grabbed, want_grab;
	int ff_id;
	bool ff;

	ChiakiControllerState state;
	ChiakiOrientationTracker orient;
	ChiakiAccelNewZero accel_zero;
	float gyro[3], accel[3];
	uint32_t motion_ts;
	int touch_slot;
	int touch_ids[2];      // chiaki touch id per slot, -1 none
	int touch_x[2], touch_y[2];

	PadStateCb cb;
	void *cb_user;
	bool send_motion;
	bool paused;         // a menu is over the stream
	uint32_t held_over;  // buttons held when forwarding resumed
	uint64_t chord_key_at; // when Create or Options went down alone; 0 = not waiting
	bool chord_latched;  // the chord was made: both stay ours until both are released

	// navigation
	Nav queue[32];
	int qhead, qtail;
	Nav held_dir;
	uint64_t repeat_at;
	bool chord_down;
	bool test_mode;
	bool motion_fresh; // new sensor data not yet sent
	bool reported;     // a state went out in this round of reads

	float rumble_scale;
	uint8_t rumble_strong, rumble_weak;
	bool rumble_dirty;
	int battery;
	uint64_t battery_at;
} P = { .pad.fd = -1, .touch.fd = -1, .motion.fd = -1, .ff_id = -1, .rumble_scale = 1.0f, .battery = -1 };

static void push_nav(Nav n)
{
	pthread_mutex_lock(&P.lock);
	int next = (P.qtail + 1) % 32;
	if(next != P.qhead)
	{
		P.queue[P.qtail] = n;
		P.qtail = next;
	}
	pthread_mutex_unlock(&P.lock);
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = pad_wake_event;
	SDL_PushEvent(&e);
}

bool pad_next_nav(Nav *out)
{
	pthread_mutex_lock(&P.lock);
	bool any = P.qhead != P.qtail;
	if(any)
	{
		*out = P.queue[P.qhead];
		P.qhead = (P.qhead + 1) % 32;
	}
	pthread_mutex_unlock(&P.lock);
	return any;
}

static void close_node(Node *n)
{
	if(n->fd >= 0)
		close(n->fd);
	n->fd = -1;
	n->path[0] = 0;
}

static void read_abs(Node *n)
{
	for(int a = 0; a < (int)(sizeof(n->abs) / sizeof(n->abs[0])); a++)
		if(ioctl(n->fd, EVIOCGABS(a), &n->abs[a]) < 0)
			memset(&n->abs[a], 0, sizeof(n->abs[a]));
}

static bool ends_with(const char *s, const char *suffix)
{
	size_t a = strlen(s), b = strlen(suffix);
	return a >= b && !strcmp(s + a - b, suffix);
}

static void reset_state(void)
{
	chiaki_controller_state_set_idle(&P.state);
	chiaki_orientation_tracker_init(&P.orient);
	chiaki_accel_new_zero_set_inactive(&P.accel_zero, true);
	P.touch_ids[0] = P.touch_ids[1] = -1;
	P.touch_slot = 0;
	P.held_dir = NAV_NONE;
	P.chord_down = false;
}

// A candidate node: classify it and keep it if it belongs to a controller.
static void consider(const char *path)
{
	int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if(fd < 0)
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if(fd < 0)
		return;
	char name[64] = "", uniq[32] = "";
	ioctl(fd, EVIOCGNAME(sizeof(name)), name);
	ioctl(fd, EVIOCGUNIQ(sizeof(uniq)), uniq);
	unsigned char keys[(KEY_CNT + 7) / 8] = { 0 }, abs[(ABS_CNT + 7) / 8] = { 0 }, props[8] = { 0 };
	ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
	ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
	ioctl(fd, EVIOCGPROP(sizeof(props)), props);

	bool lg = !strncmp(name, "LGE ", 4) || strstr(name, "RCU") || !strcmp(name, "ClickableMouse") ||
	          !strcmp(name, "IoT keypad") || !strcmp(name, "CHECK INPUT") || strstr(name, "audio-source");
	bool is_motion = BIT(props, INPUT_PROP_ACCELEROMETER) || ends_with(name, "Motion Sensors");
	bool is_touch = ends_with(name, "Touchpad") && BIT(abs, ABS_MT_POSITION_X);
	bool is_pad = !lg && !is_motion && !is_touch && BIT(abs, ABS_X) && BIT(abs, ABS_Y) &&
	              (BIT(keys, BTN_SOUTH) || BIT(keys, BTN_GAMEPAD) || BIT(keys, BTN_TRIGGER));

	bool same_device = P.pad.fd >= 0 && ((uniq[0] && !strcmp(uniq, P.uniq)) || !strncmp(name, P.name, strlen(P.name)));
	if(is_pad && P.pad.fd < 0)
	{
		P.pad.fd = fd;
		STRSET(P.pad.path, path);
		STRSET(P.name, name);
		STRSET(P.uniq, uniq);
		read_abs(&P.pad);
		// The TV's hid-playstation driver reports the standard Linux layout (BTN_THUMBR, no BTN_C/BTN_Z);
		// LG's uhid path reports buttons in the controller's HID order instead.
		P.layout = BIT(keys, BTN_THUMBR) && !BIT(keys, BTN_C) && !BIT(keys, BTN_Z) ? LAYOUT_STANDARD : LAYOUT_HID;
		unsigned char ff[(FF_CNT + 7) / 8] = { 0 };
		P.ff = ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff)), ff) >= 0 && BIT(ff, FF_RUMBLE);
		P.ff_id = -1;
		reset_state();
		P.battery_at = 0;
		if(P.want_grab)
			P.grabbed = ioctl(fd, EVIOCGRAB, 1) == 0;
		log_msg("pad: %s at %s (%s layout, rumble %s)", name, path, P.layout == LAYOUT_STANDARD ? "standard" : "HID",
		        P.ff ? "yes" : "no");
		push_nav(NAV_NONE); // wake the UI to show it
		return;
	}
	if(is_touch && P.touch.fd < 0 && same_device)
	{
		P.touch.fd = fd;
		STRSET(P.touch.path, path);
		read_abs(&P.touch);
		if(P.want_grab)
			ioctl(fd, EVIOCGRAB, 1);
		log_msg("pad: touchpad at %s", path);
		return;
	}
	if(is_motion && P.motion.fd < 0 && same_device)
	{
		P.motion.fd = fd;
		STRSET(P.motion.path, path);
		read_abs(&P.motion);
		log_msg("pad: motion sensors at %s", path);
		return;
	}
	close(fd);
}

static void scan(void)
{
	DIR *d = opendir("/dev/input");
	if(!d)
		return;
	// Two passes: the pad first, then its touchpad and motion nodes.
	for(int pass = 0; pass < 2; pass++)
	{
		rewinddir(d);
		struct dirent *e;
		while((e = readdir(d)))
		{
			if(strncmp(e->d_name, "event", 5))
				continue;
			char path[32];
			snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
			if(!strcmp(path, P.pad.path) || !strcmp(path, P.touch.path) || !strcmp(path, P.motion.path))
				continue;
			if(pass == 0 && P.pad.fd >= 0)
				break;
			if(pass == 1 && P.pad.fd < 0)
				break;
			consider(path);
		}
	}
	closedir(d);
}

static void drop_pad(void)
{
	log_msg("pad: %s disconnected", P.name);
	close_node(&P.pad);
	close_node(&P.touch);
	close_node(&P.motion);
	P.name[0] = P.uniq[0] = 0;
	P.battery = -1;
	reset_state();
	pthread_mutex_lock(&P.cb_lock);
	if(P.cb)
		P.cb(&P.state, P.cb_user); // release everything held
	pthread_mutex_unlock(&P.cb_lock);
	push_nav(NAV_NONE); // wake the UI to show it
}

static int16_t stick(const struct input_absinfo *ai, int value)
{
	int lo = ai->minimum, hi = ai->maximum;
	if(hi <= lo)
		return 0;
	float v = ((float)(value - lo) / (float)(hi - lo)) * 2.0f - 1.0f;
	if(fabsf(v) < 0.04f) // small dead zone around the centre
		v = 0;
	int r = (int)(v * 32767.0f);
	return (int16_t)(r < -32768 ? -32768 : r > 32767 ? 32767 : r);
}

static uint8_t trigger(const struct input_absinfo *ai, int value)
{
	int lo = ai->minimum, hi = ai->maximum;
	if(hi <= lo)
		return 0;
	int v = (value - lo) * 255 / (hi - lo);
	return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

typedef struct
{
	uint16_t code;
	uint32_t button;
} ButtonMap;

// hid-playstation: the standard Linux gamepad layout.
static const ButtonMap MAP_STANDARD[] = {
	{ BTN_SOUTH, CHIAKI_CONTROLLER_BUTTON_CROSS },      { BTN_EAST, CHIAKI_CONTROLLER_BUTTON_MOON },
	{ BTN_NORTH, CHIAKI_CONTROLLER_BUTTON_PYRAMID },    { BTN_WEST, CHIAKI_CONTROLLER_BUTTON_BOX },
	{ BTN_TL, CHIAKI_CONTROLLER_BUTTON_L1 },            { BTN_TR, CHIAKI_CONTROLLER_BUTTON_R1 },
	{ BTN_SELECT, CHIAKI_CONTROLLER_BUTTON_SHARE },     { BTN_START, CHIAKI_CONTROLLER_BUTTON_OPTIONS },
	{ BTN_MODE, CHIAKI_CONTROLLER_BUTTON_PS },          { BTN_THUMBL, CHIAKI_CONTROLLER_BUTTON_L3 },
	{ BTN_THUMBR, CHIAKI_CONTROLLER_BUTTON_R3 },        { BTN_DPAD_UP, CHIAKI_CONTROLLER_BUTTON_DPAD_UP },
	{ BTN_DPAD_DOWN, CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN }, { BTN_DPAD_LEFT, CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT },
	{ BTN_DPAD_RIGHT, CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT },
};

// LG's uhid path: buttons in the controller's own HID order from 0x130.
static const ButtonMap MAP_HID[] = {
	{ 0x130, CHIAKI_CONTROLLER_BUTTON_BOX },   { 0x131, CHIAKI_CONTROLLER_BUTTON_CROSS },
	{ 0x132, CHIAKI_CONTROLLER_BUTTON_MOON },  { 0x133, CHIAKI_CONTROLLER_BUTTON_PYRAMID },
	{ 0x134, CHIAKI_CONTROLLER_BUTTON_L1 },    { 0x135, CHIAKI_CONTROLLER_BUTTON_R1 },
	{ 0x138, CHIAKI_CONTROLLER_BUTTON_SHARE }, { 0x139, CHIAKI_CONTROLLER_BUTTON_OPTIONS },
	{ 0x13a, CHIAKI_CONTROLLER_BUTTON_L3 },    { 0x13b, CHIAKI_CONTROLLER_BUTTON_R3 },
	{ 0x13c, CHIAKI_CONTROLLER_BUTTON_PS },    { 0x13d, CHIAKI_CONTROLLER_BUTTON_TOUCHPAD },
};

// Trigger clicks (L2/R2) are in neither table: their analog value carries them.
static uint32_t map_button(int code)
{
	const ButtonMap *map = P.layout == LAYOUT_STANDARD ? MAP_STANDARD : MAP_HID;
	size_t n = P.layout == LAYOUT_STANDARD ? ARRAY_LEN(MAP_STANDARD) : ARRAY_LEN(MAP_HID);
	for(size_t i = 0; i < n; i++)
		if(map[i].code == code)
			return map[i].button;
	return 0;
}

static Nav button_nav(uint32_t b)
{
	switch(b)
	{
		case CHIAKI_CONTROLLER_BUTTON_CROSS: return NAV_OK;
		case CHIAKI_CONTROLLER_BUTTON_MOON: return NAV_BACK;
		case CHIAKI_CONTROLLER_BUTTON_PYRAMID: return NAV_ALT;
		case CHIAKI_CONTROLLER_BUTTON_BOX: return NAV_ALT2;
		case CHIAKI_CONTROLLER_BUTTON_L1: return NAV_PREV;
		case CHIAKI_CONTROLLER_BUTTON_R1: return NAV_NEXT;
		default: return NAV_NONE;
	}
}

static Nav current_dir(void)
{
	uint32_t b = P.state.buttons;
	if(b & CHIAKI_CONTROLLER_BUTTON_DPAD_UP || P.state.left_y < -STICK_NAV) return NAV_UP;
	if(b & CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN || P.state.left_y > STICK_NAV) return NAV_DOWN;
	if(b & CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT || P.state.left_x < -STICK_NAV) return NAV_LEFT;
	if(b & CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT || P.state.left_x > STICK_NAV) return NAV_RIGHT;
	return NAV_NONE;
}

static void set_button(uint32_t bit, bool down)
{
	if(down)
		P.state.buttons |= bit;
	else
		P.state.buttons &= ~bit;
}

// After each report: navigation edges, the chord, and the state for the stream.
static void report(uint32_t old_buttons)
{
	// Create + Options together open the stream menu. So that the PS5 never sees
	// half of it (Create alone opens its own menu), either button is held back
	// for a moment when it goes down; pad_thread sends it once the window passes.
	uint32_t chord = CHIAKI_CONTROLLER_BUTTON_SHARE | CHIAKI_CONTROLLER_BUTTON_OPTIONS;
	uint32_t held = P.state.buttons & chord;
	bool chord_now = held == chord;
	if(chord_now && !P.chord_down)
		push_nav(NAV_CHORD);
	P.chord_down = chord_now;
	if(chord_now)
		P.chord_latched = true;
	else if(!held)
		P.chord_latched = false;
	if(held & ~old_buttons & chord)
		P.chord_key_at = now_ms(); // a new press starts the window
	if(!held || chord_now)
		P.chord_key_at = 0;
	bool withhold = P.chord_latched || (P.chord_key_at && now_ms() - P.chord_key_at < CHORD_WINDOW_MS);
	if(P.chord_key_at && !withhold)
		P.chord_key_at = 0; // the window passed: it was a plain press

	pthread_mutex_lock(&P.cb_lock);
	if(P.cb && !P.paused)
	{
		ChiakiControllerState s = P.state;
		P.held_over &= s.buttons; // forget each one as it is released
		s.buttons &= ~P.held_over;
		if(withhold)
			s.buttons &= ~chord;
		if(P.send_motion)
			chiaki_orientation_tracker_apply_to_controller_state(&P.orient, &s);
		else
			s.gyro_x = s.gyro_y = s.gyro_z = 0, s.accel_x = 0, s.accel_y = 1, s.accel_z = 0;
		P.cb(&s, P.cb_user);
		pthread_mutex_unlock(&P.cb_lock);
		return;
	}
	pthread_mutex_unlock(&P.cb_lock);
	if(P.test_mode)
	{
		push_nav(NAV_NONE); // redraw the live view
		return;
	}
	uint32_t pressed = P.state.buttons & ~old_buttons;
	for(uint32_t bit = 1; bit; bit <<= 1)
		if(pressed & bit)
		{
			Nav n = button_nav(bit);
			if(n != NAV_NONE && !(chord_now && (bit & chord)))
				push_nav(n);
		}
	Nav dir = current_dir();
	if(dir != P.held_dir)
	{
		P.held_dir = dir;
		if(dir != NAV_NONE)
		{
			push_nav(dir);
			P.repeat_at = now_ms() + REPEAT_FIRST_MS;
		}
	}
}

static void handle_pad_event(const struct input_event *ev)
{
	if(ev->type == EV_KEY)
	{
		uint32_t bit = map_button(ev->code);
		if(bit)
			set_button(bit, ev->value != 0);
	}
	else if(ev->type == EV_ABS && ev->code < 0x40)
	{
		const struct input_absinfo *ai = &P.pad.abs[ev->code];
		bool std = P.layout == LAYOUT_STANDARD;
		switch(ev->code)
		{
			case ABS_X: P.state.left_x = stick(ai, ev->value); break;
			case ABS_Y: P.state.left_y = stick(ai, ev->value); break;
			case ABS_RX:
				if(std) P.state.right_x = stick(ai, ev->value);
				else P.state.l2_state = trigger(ai, ev->value);
				break;
			case ABS_RY:
				if(std) P.state.right_y = stick(ai, ev->value);
				else P.state.r2_state = trigger(ai, ev->value);
				break;
			case ABS_Z:
				if(std) P.state.l2_state = trigger(ai, ev->value);
				else P.state.right_x = stick(ai, ev->value);
				break;
			case ABS_RZ:
				if(std) P.state.r2_state = trigger(ai, ev->value);
				else P.state.right_y = stick(ai, ev->value);
				break;
			case ABS_HAT0X:
				set_button(CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT, ev->value < 0);
				set_button(CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT, ev->value > 0);
				break;
			case ABS_HAT0Y:
				set_button(CHIAKI_CONTROLLER_BUTTON_DPAD_UP, ev->value < 0);
				set_button(CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN, ev->value > 0);
				break;
		}
	}
}

static void handle_touch_event(const struct input_event *ev)
{
	if(ev->type == EV_KEY && ev->code == BTN_LEFT)
		set_button(CHIAKI_CONTROLLER_BUTTON_TOUCHPAD, ev->value != 0);
	if(ev->type != EV_ABS)
		return;
	int s = P.touch_slot;
	switch(ev->code)
	{
		case ABS_MT_SLOT:
			P.touch_slot = ev->value >= 0 && ev->value < 2 ? ev->value : 0;
			break;
		case ABS_MT_TRACKING_ID:
			if(ev->value < 0 && P.touch_ids[s] >= 0)
			{
				chiaki_controller_state_stop_touch(&P.state, (uint8_t)P.touch_ids[s]);
				P.touch_ids[s] = -1;
			}
			else if(ev->value >= 0 && P.touch_ids[s] < 0)
				P.touch_ids[s] = chiaki_controller_state_start_touch(&P.state, (uint16_t)P.touch_x[s], (uint16_t)P.touch_y[s]);
			break;
		case ABS_MT_POSITION_X:
		case ABS_MT_POSITION_Y:
		{
			const struct input_absinfo *ai = &P.touch.abs[ev->code < 0x40 ? ev->code : 0];
			int span = ai->maximum > ai->minimum ? ai->maximum - ai->minimum : 1;
			if(ev->code == ABS_MT_POSITION_X)
				P.touch_x[s] = (ev->value - ai->minimum) * 1919 / span;
			else
				P.touch_y[s] = (ev->value - ai->minimum) * 1079 / span;
			if(P.touch_ids[s] >= 0)
				chiaki_controller_state_set_touch_pos(&P.state, (uint8_t)P.touch_ids[s], (uint16_t)P.touch_x[s],
				                                      (uint16_t)P.touch_y[s]);
			break;
		}
	}
}

static void handle_motion_event(const struct input_event *ev)
{
	if(ev->type == EV_MSC && ev->code == MSC_TIMESTAMP)
		P.motion_ts = (uint32_t)ev->value;
	if(ev->type == EV_ABS && ev->code <= ABS_RZ)
	{
		const struct input_absinfo *ai = &P.motion.abs[ev->code];
		float res = ai->resolution > 0 ? (float)ai->resolution : 1.0f;
		if(ev->code <= ABS_Z)
			P.accel[ev->code - ABS_X] = (float)ev->value / res; // g
		else
			P.gyro[ev->code - ABS_RX] = (float)ev->value / res * (float)(M_PI / 180.0); // rad/s
	}
	if(ev->type == EV_SYN && ev->code == SYN_REPORT)
	{
		chiaki_orientation_tracker_update(&P.orient, P.gyro[0], P.gyro[1], P.gyro[2], P.accel[0], P.accel[1],
		                                  P.accel[2], &P.accel_zero, false, P.motion_ts);
		P.state.gyro_x = P.gyro[0];
		P.state.gyro_y = P.gyro[1];
		P.state.gyro_z = P.gyro[2];
		P.state.accel_x = P.accel[0];
		P.state.accel_y = P.accel[1];
		P.state.accel_z = P.accel[2];
		P.motion_fresh = true;
	}
}

static bool read_node(Node *n, void (*handle)(const struct input_event *), bool reports)
{
	struct input_event evs[64];
	for(;;)
	{
		ssize_t r = read(n->fd, evs, sizeof(evs));
		if(r < 0 && errno == EAGAIN)
			return true;
		if(r <= 0)
			return false; // ENODEV: unplugged
		pthread_mutex_lock(&P.lock);
		uint32_t old = P.state.buttons;
		for(size_t i = 0; i < (size_t)r / sizeof(evs[0]); i++)
		{
			handle(&evs[i]);
			if(evs[i].type == EV_SYN && evs[i].code == SYN_REPORT && reports)
			{
				pthread_mutex_unlock(&P.lock);
				P.reported = true;
				report(old);
				pthread_mutex_lock(&P.lock);
				old = P.state.buttons;
			}
		}
		pthread_mutex_unlock(&P.lock);
	}
}

static void apply_rumble(void)
{
	if(P.pad.fd < 0 || !P.ff)
		return;
	struct ff_effect fx;
	memset(&fx, 0, sizeof(fx));
	fx.type = FF_RUMBLE;
	fx.id = (int16_t)P.ff_id;
	fx.replay.length = 5000; // renewed on every change; a lost stop still ends
	float s = P.rumble_scale;
	int strong = (int)(P.rumble_strong * 257 * s), weak = (int)(P.rumble_weak * 257 * s);
	fx.u.rumble.strong_magnitude = (uint16_t)(strong > 65535 ? 65535 : strong);
	fx.u.rumble.weak_magnitude = (uint16_t)(weak > 65535 ? 65535 : weak);
	if(ioctl(P.pad.fd, EVIOCSFF, &fx) < 0)
	{
		if(P.ff_id >= 0)
			log_msg("pad: rumble upload failed (%s)", strerror(errno));
		P.ff_id = -1;
		return;
	}
	P.ff_id = fx.id;
	struct input_event play;
	memset(&play, 0, sizeof(play));
	play.type = EV_FF;
	play.code = (uint16_t)P.ff_id;
	play.value = (strong || weak) ? 1 : 0;
	if(write(P.pad.fd, &play, sizeof(play)) < 0)
		log_msg("pad: rumble play failed (%s)", strerror(errno));
}

static void read_battery(void)
{
	char path[128];
	// hid-playstation: ps-controller-battery-<mac>
	snprintf(path, sizeof(path), "/sys/class/power_supply/ps-controller-battery-%s/capacity", P.uniq);
	FILE *f = fopen(path, "r");
	if(!f)
	{
		snprintf(path, sizeof(path), "/sys/class/power_supply/sony_controller_battery_%s/capacity", P.uniq);
		f = fopen(path, "r");
	}
	int v = -1;
	if(f)
	{
		if(fscanf(f, "%d", &v) != 1)
			v = -1;
		fclose(f);
	}
	P.battery = v;
}

static void *pad_thread(void *arg)
{
	(void)arg;
	// Input goes out before anything else runs.
	log_msg("pad: thread priority %s", thread_priority(-10) ? "raised" : "not raised (refused)");
	int ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if(ino >= 0)
		inotify_add_watch(ino, "/dev/input", IN_CREATE | IN_ATTRIB);
	scan();
	uint64_t rescan_at = 0;
	while(P.running)
	{
		struct pollfd fds[5];
		int n = 0;
		fds[n++] = (struct pollfd){ P.wake_pipe[0], POLLIN, 0 };
		if(ino >= 0)
			fds[n++] = (struct pollfd){ ino, POLLIN, 0 };
		int ipad = -1, itouch = -1, imotion = -1;
		if(P.pad.fd >= 0) { ipad = n; fds[n++] = (struct pollfd){ P.pad.fd, POLLIN, 0 }; }
		if(P.touch.fd >= 0) { itouch = n; fds[n++] = (struct pollfd){ P.touch.fd, POLLIN, 0 }; }
		if(P.motion.fd >= 0) { imotion = n; fds[n++] = (struct pollfd){ P.motion.fd, POLLIN, 0 }; }

		int timeout = 1000;
		if(P.held_dir != NAV_NONE && (!P.cb || P.paused))
		{
			int64_t wait = (int64_t)P.repeat_at - (int64_t)now_ms();
			timeout = wait < 0 ? 0 : (int)wait;
		}
		if(P.chord_key_at)
		{
			int64_t wait = (int64_t)(P.chord_key_at + CHORD_WINDOW_MS) - (int64_t)now_ms();
			timeout = wait < 0 ? 0 : wait < timeout ? (int)wait : timeout;
		}
		poll(fds, (nfds_t)n, timeout);
		if(P.chord_key_at && now_ms() - P.chord_key_at >= CHORD_WINDOW_MS)
			report(P.state.buttons); // the held-back press goes out now
		if(fds[0].revents & POLLIN)
		{
			char buf[16];
			while(read(P.wake_pipe[0], buf, sizeof(buf)) > 0)
				;
		}
		uint64_t now = now_ms();
		if(ino >= 0 && n > 1 && (fds[1].revents & POLLIN))
		{
			char buf[1024];
			while(read(ino, buf, sizeof(buf)) > 0)
				;
			rescan_at = now + 300; // let udev set permissions first
		}
		if(rescan_at && now >= rescan_at)
		{
			rescan_at = 0;
			scan();
		}
		// One controller report reaches us on up to three nodes. Read the sensors
		// first, without sending: the pad's own report then carries them, so the
		// PS5 gets one packet for it, not two or three.
		P.reported = false;
		if(imotion >= 0 && (fds[imotion].revents & POLLIN) && !read_node(&P.motion, handle_motion_event, false))
			close_node(&P.motion);
		if(itouch >= 0 && (fds[itouch].revents & POLLIN) && !read_node(&P.touch, handle_touch_event, true))
			close_node(&P.touch);
		if(ipad >= 0 && (fds[ipad].revents & (POLLIN | POLLERR | POLLHUP)) && !read_node(&P.pad, handle_pad_event, true))
		{
			drop_pad();
			continue;
		}
		if(P.motion_fresh && !P.reported && P.cb && !P.paused && P.send_motion)
			report(P.state.buttons); // sensors moved, nothing else did
		P.motion_fresh = false;

		pthread_mutex_lock(&P.lock);
		if(P.want_grab != P.grabbed && P.pad.fd >= 0)
		{
			P.grabbed = ioctl(P.pad.fd, EVIOCGRAB, P.want_grab ? 1 : 0) == 0 ? P.want_grab : P.grabbed;
			if(P.touch.fd >= 0)
				ioctl(P.touch.fd, EVIOCGRAB, P.want_grab ? 1 : 0);
		}
		if(P.rumble_dirty)
		{
			P.rumble_dirty = false;
			apply_rumble();
		}
		if(P.pad.fd >= 0 && now >= P.battery_at)
		{
			P.battery_at = now + 30000;
			read_battery();
		}
		if(P.held_dir != NAV_NONE && (!P.cb || P.paused) && now >= P.repeat_at)
		{
			P.repeat_at = now + REPEAT_MS;
			Nav d = P.held_dir;
			pthread_mutex_unlock(&P.lock);
			push_nav(d);
			pthread_mutex_lock(&P.lock);
		}
		pthread_mutex_unlock(&P.lock);
	}
	if(ino >= 0)
		close(ino);
	return NULL;
}

static void wake(void)
{
	char c = 1;
	if(write(P.wake_pipe[1], &c, 1) < 0)
		return;
}

void pad_init(void)
{
	pad_wake_event = SDL_RegisterEvents(1);
	pthread_mutex_init(&P.lock, NULL);
	pthread_mutex_init(&P.cb_lock, NULL);
	if(pipe2(P.wake_pipe, O_NONBLOCK | O_CLOEXEC) != 0)
		return;
	reset_state();
	P.want_grab = true;
	P.running = true;
	pthread_create(&P.thread, NULL, pad_thread, NULL);
}

void pad_shutdown(void)
{
	if(!P.running)
		return;
	pthread_mutex_lock(&P.lock);
	P.rumble_strong = P.rumble_weak = 0;
	apply_rumble();
	P.running = false;
	pthread_mutex_unlock(&P.lock);
	wake();
	pthread_join(P.thread, NULL);
	if(P.pad.fd >= 0 && P.grabbed)
		ioctl(P.pad.fd, EVIOCGRAB, 0);
	close_node(&P.pad);
	close_node(&P.touch);
	close_node(&P.motion);
}

void pad_set_stream_cb(PadStateCb cb, void *user, bool motion)
{
	pthread_mutex_lock(&P.cb_lock);
	pthread_mutex_lock(&P.lock);
	P.cb = cb;
	P.cb_user = user;
	P.send_motion = motion;
	P.paused = false;
	P.held_over = 0;
	P.held_dir = NAV_NONE;
	if(!cb)
		P.rumble_strong = P.rumble_weak = 0, P.rumble_dirty = true;
	pthread_mutex_unlock(&P.lock);
	pthread_mutex_unlock(&P.cb_lock);
	wake();
}

void pad_grab(bool grab)
{
	pthread_mutex_lock(&P.lock);
	P.want_grab = grab;
	pthread_mutex_unlock(&P.lock);
	wake();
}

void pad_rumble(uint8_t strong, uint8_t weak)
{
	pthread_mutex_lock(&P.lock);
	if(strong != P.rumble_strong || weak != P.rumble_weak)
	{
		P.rumble_strong = strong;
		P.rumble_weak = weak;
		P.rumble_dirty = true;
	}
	pthread_mutex_unlock(&P.lock);
	if(P.rumble_dirty)
		wake();
}

void pad_set_rumble_scale(float scale)
{
	pthread_mutex_lock(&P.lock);
	P.rumble_scale = scale;
	pthread_mutex_unlock(&P.lock);
}

void pad_info(PadInfo *out)
{
	pthread_mutex_lock(&P.lock);
	memset(out, 0, sizeof(*out));
	out->connected = P.pad.fd >= 0;
	STRSET(out->name, P.name);
	out->battery = P.battery;
	out->touchpad = P.touch.fd >= 0;
	out->motion = P.motion.fd >= 0;
	out->rumble = P.ff;
	out->state = P.state;
	pthread_mutex_unlock(&P.lock);
}

void pad_set_test_mode(bool on)
{
	pthread_mutex_lock(&P.lock);
	P.test_mode = on;
	P.held_dir = NAV_NONE;
	pthread_mutex_unlock(&P.lock);
}

void pad_pause_stream(bool paused)
{
	pthread_mutex_lock(&P.cb_lock);
	pthread_mutex_lock(&P.lock);
	if(P.cb && paused != P.paused)
	{
		P.paused = paused;
		P.held_dir = NAV_NONE;
		if(paused)
		{
			ChiakiControllerState idle;
			chiaki_controller_state_set_idle(&idle);
			P.cb(&idle, P.cb_user); // release everything on the PS5
		}
		else
			P.held_over = P.state.buttons;
	}
	pthread_mutex_unlock(&P.lock);
	pthread_mutex_unlock(&P.cb_lock);
	wake();
}
