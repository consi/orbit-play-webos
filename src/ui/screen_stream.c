// SPDX-License-Identifier: AGPL-3.0-only
// While a stream connects and plays. The video is on the TV's plane behind
// this transparent screen, which holds only the menu, a notice or the statistics.
#include "ui/screens.h"
#include "media/stream.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>

enum { ID_RESUME = 40, ID_CANCEL, ID_PS, ID_STATS, ID_STOP, ID_STOP_OFF };
#define HINT_MS 6000
#define STATS_MS 1000

static struct
{
	bool menu;
	bool stats;              // the Playback setting, read when a frame is drawn
	uint32_t remote_buttons; // TV remote keys held, as controller buttons
	uint64_t hint_until;
	Stage last_stage;
} V;

static void enter(void)
{
	memset(&V, 0, sizeof(V));
	scr_entry[0] = 0;
}

static void set_menu(bool open)
{
	V.menu = open;
	V.remote_buttons = 0;
	stream_remote_buttons(0);
	ui_set_focus(ID_RESUME);
}

static bool playing_freely(void) { return scr_flow.stage == ST_PLAYING && !V.menu && !scr_flow.login_pin; }

// Without a controller the remote's arrows and OK act as the D-pad and Cross.
bool screen_stream_key(int scancode, bool down)
{
	static const struct { int scancode; uint32_t button; } MAP[] = {
		{ SDL_SCANCODE_UP, CHIAKI_CONTROLLER_BUTTON_DPAD_UP },     { SDL_SCANCODE_DOWN, CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN },
		{ SDL_SCANCODE_LEFT, CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT }, { SDL_SCANCODE_RIGHT, CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT },
		{ SDL_SCANCODE_RETURN, CHIAKI_CONTROLLER_BUTTON_CROSS },
	};
	if(!playing_freely())
		return false;
	for(size_t i = 0; i < ARRAY_LEN(MAP); i++)
		if(MAP[i].scancode == scancode)
		{
			V.remote_buttons = down ? V.remote_buttons | MAP[i].button : V.remote_buttons & ~MAP[i].button;
			stream_remote_buttons(V.remote_buttons);
			return true;
		}
	return false;
}

static void notice(const char *text, int y, Color border)
{
	int w = gfx_text_w(F_SMALL, text) + 60;
	gfx_fill(960 - w / 2, y, w, 56, C_GLASS);
	gfx_box(960 - w / 2, y, w, 56, 2, border);
	gfx_text(F_SMALL, text, 960, y + 12, C_CREAM, ALIGN_CENTER);
}

static void draw_connecting(uint64_t t)
{
	char name[64];
	scr_console_title(name, sizeof(name));
	scr_frame(NULL);
	gfx_wordmark(960, 200, 700);
	gfx_spinner(960 - 33, 470, 18, t);
	gfx_text(F_HEAD, scr_flow.message[0] ? scr_flow.message : "Connecting to your PS5…", 960, 580, C_CREAM, ALIGN_CENTER);
	gfx_text(F_BODY, name, 960, 640, C_MUTED, ALIGN_CENTER);
	if(ui_button(ID_CANCEL, (Rect){ 960 - 200, 760, 400, 84 }, "Cancel", false) || ui_take(NAV_BACK))
		flow_cancel();
}

static void draw_passcode(uint64_t t)
{
	bool wrong = scr_flow.login_pin_incorrect;
	gfx_fill(0, 0, 1920, 1080, C_DIM);
	gfx_text(F_TITLE, "PS5 login passcode", 960, 150, C_CREAM, ALIGN_CENTER);
	gfx_text(F_BODY, wrong ? "That passcode was not right. Try again." : "This profile has a passcode. Enter it to continue.", 960, 230,
	         wrong ? C_ERROR : C_MUTED, ALIGN_CENTER);
	scr_code_boxes(960, 300, 4, t);
	KeyKind k = scr_keypad(960, 500, 4, false);
	if(strlen(scr_entry) == 4 && (k == KEY_CHAR || k == KEY_OK))
	{
		flow_answer_login_pin(scr_entry);
		scr_entry[0] = 0;
	}
	if(ui_take(NAV_BACK))
		flow_cancel();
}

static void draw_stats(void)
{
	StreamStats s;
	stream_stats(&s);
	char text[200];
	snprintf(text, sizeof(text), "%dp %s  ·  %.0f fps  ·  %.1f Mbps  ·  in app %.1f ms  ·  loss %.1f%%  ·  lost %u  ·  queue %d", s.height,
	         s.hevc ? "HEVC" : "H.264", s.fps, s.mbps, s.held_ms, s.loss * 100.0f, s.frames_lost, s.ndl_queue);
	int w = gfx_text_w(F_SMALL, text) + 40;
	gfx_fill(1880 - w, 30, w, 50, C_GLASS);
	gfx_text(F_SMALL, text, 1860, 40, C_CREAM, ALIGN_RIGHT);
}

static void draw_menu(void)
{
	gfx_fill(0, 0, 1920, 1080, (Color){ 0x16, 0x0f, 0x19, 0xa8 });
	Rect p = { 560, 220, 800, 640 };
	ui_panel(p);
	gfx_text(F_TITLE, "Stream menu", 960, p.y + 36, C_CREAM, ALIGN_CENTER);
	int x = p.x + 60, w = p.w - 120, y = p.y + 130, h = 76, step = h + 16;
	if(ui_button(ID_RESUME, (Rect){ x, y, w, h }, "Resume", true) || ui_take(NAV_BACK))
		set_menu(false);
	if(ui_button(ID_PS, (Rect){ x, y + step, w, h }, "PS button", false))
	{
		set_menu(false);
		stream_press_ps();
	}
	if(ui_button(ID_STATS, (Rect){ x, y + step * 2, w, h }, V.stats ? "Hide statistics" : "Show statistics", false))
	{
		flow_store_lock()->settings.stats ^= true;
		flow_store_unlock(true);
	}
	if(ui_button(ID_STOP, (Rect){ x, y + step * 3, w, h }, "Stop playing", false))
		flow_cancel();
	if(ui_button(ID_STOP_OFF, (Rect){ x, y + step * 4, w, h }, "Stop and turn PS5 off", false))
		flow_stop_and_power_off();
}

static void draw(uint64_t t)
{
	const FlowState *fs = &scr_flow;
	if(fs->stage != V.last_stage)
	{
		if(fs->stage == ST_PLAYING)
			V.hint_until = t + HINT_MS;
		V.last_stage = fs->stage;
	}
	if(fs->stage == ST_CONNECTING || fs->stage == ST_RECONNECTING)
		draw_connecting(t);
	// The pad plays the game only while nothing of ours is in front of it.
	pad_pause_stream(!playing_freely());
	if(fs->stage != ST_PLAYING)
		return;
	if(fs->login_pin)
	{
		draw_passcode(t);
		return;
	}
	if(ui_take(NAV_CHORD) || (!V.menu && ui_take(NAV_BACK)))
		set_menu(!V.menu);
	V.stats = flow_store_lock()->settings.stats;
	flow_store_unlock(false);
	if(V.stats)
		draw_stats();
	if(V.menu)
	{
		draw_menu();
		return;
	}
	// A controller that drops out mid-game is said at once, and for as long as it is gone.
	if(!scr_pad.connected)
		notice("Controller disconnected. Turn it on again, or use the TV remote (BACK: menu).", 40, C_ERROR);
	if(fs->message[0])
		notice(fs->message, 960, C_ERROR);
	else if(t < V.hint_until)
		notice("Create + Options or BACK: menu", 960, C_LINE);
}

// Nothing moves on this screen while the game plays, unless the statistics show.
static int next_frame(uint64_t t)
{
	if(scr_flow.stage != ST_PLAYING)
		return SPINNER_STEP_MS;
	if(scr_flow.login_pin)
		return scr_caret_wait(t);
	if(V.stats)
		return STATS_MS;
	if(!V.menu && t < V.hint_until)
		return (int)(V.hint_until - t) + 1; // one frame to take the hint away
	return -1;
}

const Screen screen_stream = { .enter = enter, .draw = draw, .next_frame = next_frame };
