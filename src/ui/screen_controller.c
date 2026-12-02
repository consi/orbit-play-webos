// SPDX-License-Identifier: AGPL-3.0-only
// Controller check: every control lights up as it is used. The pad does not
// navigate here; Create + Options (or the remote's BACK) leaves.
#include "ui/screens.h"

#include <stdio.h>
#include <string.h>

enum { ID_RUMBLE = 80 };
#define LIVE_FRAME_MS 33 // the tilt view follows the motion sensors at 30 fps

static uint64_t g_test_until; // the Test rumble button's burst
static bool g_trigger_rumble;

static float clamp1(float v) { return v > 1 ? 1 : v < -1 ? -1 : v; }

static void stick(int x, int y, int size, int16_t sx, int16_t sy, bool pressed, const char *label)
{
	gfx_fill(x, y, size, size, C_FIELD);
	gfx_box(x, y, size, size, 2, pressed ? C_YELLOW : C_LINE);
	gfx_fill(x + size / 2, y + 8, 1, size - 16, C_LINE);
	gfx_fill(x + 8, y + size / 2, size - 16, 1, C_LINE);
	int reach = size / 2 - 14;
	gfx_fill(x + size / 2 + sx * reach / 32768 - 10, y + size / 2 + sy * reach / 32768 - 10, 20, 20, C_YELLOW);
	gfx_text(F_SMALL, label, x + size / 2, y + size + 6, C_MUTED, ALIGN_CENTER);
}

// L2 drives the strong motor and R2 the weak one, so the pad alone can test them.
static void drive_rumble(uint64_t t)
{
	const ChiakiControllerState *s = &scr_pad.state;
	if(g_test_until)
	{
		if(t < g_test_until)
			return;
		g_test_until = 0;
		pad_rumble(0, 0);
	}
	bool squeezed = scr_pad.connected && (s->l2_state > 8 || s->r2_state > 8);
	if(squeezed || g_trigger_rumble)
	{
		pad_set_rumble_scale(1.0f);
		pad_rumble(squeezed ? s->l2_state : 0, squeezed ? s->r2_state : 0);
	}
	g_trigger_rumble = squeezed;
}

static void draw_about(Rect p, uint64_t t)
{
	int x = p.x + 40, y = p.y + 40, w = p.w - 80;
	if(!scr_pad.connected)
	{
		gfx_text(F_HEAD, "No controller", x, y, C_CREAM, ALIGN_LEFT);
		gfx_wrap(F_BODY, "Pair your DualSense with the TV: hold Create and the PS button until the light bar flashes, then add it in the TV's Settings › General › Devices › External Devices › Bluetooth Controllers. It shows here as soon as it connects.",
		         x, y + 70, w, C_CREAM, ALIGN_LEFT);
		return;
	}
	gfx_text_fit(F_HEAD, scr_pad.name, x, y, w, C_CREAM, ALIGN_LEFT);
	y += 70;
	if(scr_pad.battery >= 0)
	{
		char percent[16];
		snprintf(percent, sizeof(percent), "%d%%", scr_pad.battery);
		gfx_box(x, y, 300, 40, 2, C_CREAM);
		gfx_fill(x + 300, y + 10, 8, 20, C_CREAM);
		gfx_fill(x + 6, y + 6, 288 * scr_pad.battery / 100, 28, scr_pad.battery > 20 ? C_YELLOW : C_ERROR);
		gfx_text(F_NUM, percent, x + 330, y - 2, C_CREAM, ALIGN_LEFT);
		y += 70;
	}
	const struct { const char *name; bool present; } parts[] = {
		{ "Touchpad", scr_pad.touchpad }, { "Motion sensors", scr_pad.motion }, { "Rumble", scr_pad.rumble } };
	for(size_t i = 0; i < ARRAY_LEN(parts); i++, y += 52)
	{
		gfx_text(F_LABEL, parts[i].name, x, y, C_MUTED, ALIGN_LEFT);
		gfx_text(F_LABEL, parts[i].present ? "yes" : "no", x + w, y, parts[i].present ? C_YELLOW : C_LINE, ALIGN_RIGHT);
	}
	gfx_wrap(F_SMALL, "Every button only lights up here. Squeeze L2 or R2 to run the motors. Tilt the controller to move the dot. Press Create + Options together, or BACK on the remote, to leave.",
	         x, y + 20, w, C_MUTED, ALIGN_LEFT);
	if(scr_pad.rumble && ui_button(ID_RUMBLE, (Rect){ x, p.y + p.h - 120, w, 80 }, "Test rumble", true))
	{
		pad_set_rumble_scale(1.0f);
		pad_rumble(200, 200);
		g_test_until = t + 700;
	}
}

static void draw_live(Rect p)
{
	static const struct { uint32_t bit; const char *name; } BUTTONS[16] = {
		{ CHIAKI_CONTROLLER_BUTTON_CROSS, "X" },       { CHIAKI_CONTROLLER_BUTTON_MOON, "O" },
		{ CHIAKI_CONTROLLER_BUTTON_PYRAMID, "T" },     { CHIAKI_CONTROLLER_BUTTON_BOX, "S" },
		{ CHIAKI_CONTROLLER_BUTTON_DPAD_UP, "Up" },    { CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN, "Down" },
		{ CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT, "Left" }, { CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT, "Right" },
		{ CHIAKI_CONTROLLER_BUTTON_L1, "L1" },         { CHIAKI_CONTROLLER_BUTTON_R1, "R1" },
		{ CHIAKI_CONTROLLER_BUTTON_L3, "L3" },         { CHIAKI_CONTROLLER_BUTTON_R3, "R3" },
		{ CHIAKI_CONTROLLER_BUTTON_SHARE, "Create" },  { CHIAKI_CONTROLLER_BUTTON_OPTIONS, "Options" },
		{ CHIAKI_CONTROLLER_BUTTON_PS, "PS" },         { CHIAKI_CONTROLLER_BUTTON_TOUCHPAD, "Pad" },
	};
	const ChiakiControllerState *s = &scr_pad.state;
	int x = p.x + 50, y = p.y + 30;

	// Sticks and triggers
	int size = 190;
	stick(x, y, size, s->left_x, s->left_y, s->buttons & CHIAKI_CONTROLLER_BUTTON_L3, "Left stick");
	stick(x + 250, y, size, s->right_x, s->right_y, s->buttons & CHIAKI_CONTROLLER_BUTTON_R3, "Right stick");
	for(int i = 0; i < 2; i++)
	{
		int v = i ? s->r2_state : s->l2_state, tx = x + 540 + i * 130, fill = (size - 8) * v / 255;
		gfx_box(tx, y, 70, size, 2, C_LINE);
		gfx_fill(tx + 4, y + size - 4 - fill, 62, fill, C_YELLOW);
		gfx_text(F_SMALL, i ? "R2" : "L2", tx + 35, y + size + 6, C_MUTED, ALIGN_CENTER);
	}
	y += size + 50;

	// Buttons
	int cw = 190, ch = 54, gap = 10;
	for(int i = 0; i < 16; i++)
	{
		int cx = x + (i % 4) * (cw + 14), cy = y + (i / 4) * (ch + gap);
		bool on = s->buttons & BUTTONS[i].bit;
		gfx_fill(cx, cy, cw, ch, on ? C_YELLOW : C_FIELD);
		gfx_box(cx, cy, cw, ch, 2, on ? C_YELLOW : C_LINE);
		if(BUTTONS[i].name[1] == 0)
			scr_glyph(BUTTONS[i].name[0], cx + cw / 2, cy + ch / 2, 24, on ? C_INK : C_CREAM);
		else
			gfx_text(F_LABEL, BUTTONS[i].name, cx + cw / 2, cy + (ch - gfx_font_h(F_LABEL)) / 2, on ? C_INK : C_CREAM, ALIGN_CENTER);
	}
	y += 4 * (ch + gap) + 14;

	// Sensors: each has its name above it, so everything stays inside the panel.
	int label_h = 32, box_h = 150;
	int by = y + label_h;
	int pw = 300;
	gfx_text(F_SMALL, "Touchpad", x, y, C_MUTED, ALIGN_LEFT);
	gfx_box(x, by, pw, box_h, 2, scr_pad.touchpad ? C_LINE : C_FIELD);
	for(int i = 0; i < CHIAKI_CONTROLLER_TOUCHES_MAX; i++)
		if(s->touches[i].id >= 0)
			gfx_fill(x + s->touches[i].x * pw / 1920 - 8, by + s->touches[i].y * box_h / 1080 - 8, 16, 16, C_YELLOW);

	int lx = x + pw + 50;
	gfx_text(F_SMALL, "Tilt", lx, y, C_MUTED, ALIGN_LEFT);
	gfx_fill(lx, by, box_h, box_h, C_FIELD);
	gfx_box(lx, by, box_h, box_h, 2, C_LINE);
	gfx_fill(lx + box_h / 2, by + 6, 1, box_h - 12, C_LINE);
	gfx_fill(lx + 6, by + box_h / 2, box_h - 12, 1, C_LINE);
	if(scr_pad.motion)
	{
		int reach = box_h / 2 - 12;
		gfx_fill(lx + box_h / 2 + (int)(clamp1(s->accel_x) * reach) - 9, by + box_h / 2 + (int)(clamp1(s->accel_z) * reach) - 9, 18, 18, C_YELLOW);
	}

	int gx = lx + box_h + 50;
	gfx_text(F_SMALL, "Gyro", gx, y, C_MUTED, ALIGN_LEFT);
	const float gyro[3] = { s->gyro_x, s->gyro_y, s->gyro_z };
	for(int i = 0; i < 3; i++)
	{
		int bx = gx + i * 56, mid = by + box_h / 2;
		int len = (int)(clamp1(gyro[i] / 6.0f) * (box_h / 2 - 4)); // ±6 rad/s is a fast turn
		gfx_box(bx, by, 40, box_h, 2, C_LINE);
		gfx_fill(bx + 4, len > 0 ? mid - len : mid, 32, len > 0 ? len : -len, C_YELLOW);
	}
}

static void draw(uint64_t t)
{
	scr_frame("Controller");
	Rect about = { 110, 170, 720, 790 }, live = { 900, 170, 910, 790 };
	ui_panel(about);
	ui_panel(live);
	draw_about(about, t);
	draw_live(live);
	drive_rumble(t);
	if(ui_take(NAV_BACK) || ui_take(NAV_CHORD))
	{
		pad_rumble(0, 0);
		g_test_until = 0;
		app_pop();
	}
	scr_footer((Hint[]){ { "Create + Options", "Back" }, { "BACK", "Back (remote)" } }, 2);
}

// Pad events already wake a frame; only the motion view and a running rumble test need a clock.
static int next_frame(uint64_t t)
{
	(void)t;
	return scr_pad.motion || g_test_until ? LIVE_FRAME_MS : -1;
}

const Screen screen_controller = { .draw = draw, .next_frame = next_frame };
