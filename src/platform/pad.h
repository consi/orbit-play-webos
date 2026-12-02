// SPDX-License-Identifier: AGPL-3.0-only
// Game controllers read straight from evdev on their own thread: a DualSense
// paired with the TV over Bluetooth appears as up to three nodes (pad, touchpad,
// motion sensors). The pad is grabbed so the TV's own UI ignores it.
#pragma once
#include <chiaki/controller.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
	NAV_NONE,
	NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT,
	NAV_OK,    // Cross
	NAV_BACK,  // Circle
	NAV_ALT,   // Triangle
	NAV_ALT2,  // Square
	NAV_PREV,  // L1
	NAV_NEXT,  // R1
	NAV_CHORD, // Create + Options held together: the stream menu
} Nav;

typedef void (*PadStateCb)(const ChiakiControllerState *state, void *user);

void pad_init(void);
void pad_shutdown(void);

// While streaming, every state change goes to the callback (from the pad thread)
// and only the chord is reported as navigation.
void pad_set_stream_cb(PadStateCb cb, void *user, bool motion);
// Pause forwarding while a menu shows over the stream: the PS5 sees every control
// released and the pad navigates. A button still held on resume stays released
// for the PS5 until it is let go.
void pad_pause_stream(bool paused);
bool pad_next_nav(Nav *out);
void pad_grab(bool grab); // grab while the app is in front
// Test mode (Controller screen): buttons only light up; Create + Options still reports NAV_CHORD.
void pad_set_test_mode(bool on);

void pad_rumble(uint8_t strong, uint8_t weak); // thread safe
void pad_set_rumble_scale(float scale);

typedef struct
{
	bool connected;
	char name[64];
	int battery; // percent or -1
	bool touchpad, motion, rumble;
	ChiakiControllerState state;
} PadInfo;
void pad_info(PadInfo *out);

// The main loop's SDL user event that pad_thread posts to wake it.
extern uint32_t pad_wake_event;
