// SPDX-License-Identifier: AGPL-3.0-only
#include "app/app.h"
#include "app/flow.h"
#include "core/log.h"
#include "net/discover.h"
#include "platform/ndl.h"
#include "platform/pad.h"
#include "platform/picture.h"
#include "platform/screensaver.h"
#include "ui/gfx.h"
#include "ui/screens.h"
#include "ui/ui.h"

#include <SDL.h>
#include <SDL_webOS.h>
#include <chiaki/common.h>
#include <libgen.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#define STACK 8
#define IDLE_WAIT_MS 500

static struct
{
	SDL_Window *win;
	SDL_Renderer *ren;
	uint32_t wake_event;
	bool running, foreground, dirty;
	char dir[256];
	ScreenId stack[STACK];
	int depth;
	UiScreenState states[SCR_COUNT];
	unsigned last_serial;
	uint64_t frame_due; // when the screen next wants a frame; 0 = only on input
	char toast[320];
	bool toast_error;
	uint64_t toast_until;
} A;

const char *app_dir(void) { return A.dir; }

void app_wake(void)
{
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = A.wake_event;
	SDL_PushEvent(&e);
}

void app_push(ScreenId s)
{
	if(A.depth == STACK)
		return;
	A.stack[A.depth++] = s;
	A.states[s] = (UiScreenState){ .focus = -1 };
	screen_enter(s);
	A.dirty = true;
}

void app_pop(void)
{
	if(A.depth > 1)
		A.depth--;
	A.states[app_top()].entered = false; // its rectangles are registered again
	A.dirty = true;
}

ScreenId app_top(void) { return A.stack[A.depth - 1]; }

void app_quit(void) { A.running = false; }

void app_notice(const char *text, bool error)
{
	STRSET(A.toast, text);
	A.toast_error = error;
	// Long enough to read: about 15 characters a second, at least 4 s.
	A.toast_until = now_ms() + 4000 + strlen(text) * 1000 / 15;
	A.dirty = true;
}

const char *app_toast_text(uint64_t t, bool *error)
{
	*error = A.toast_error;
	return t < A.toast_until ? A.toast : NULL;
}

// ---------------------------------------------------------------- input

static const struct
{
	SDL_Keycode key;
	Nav nav;
} KEYS[] = {
	{ SDLK_UP, NAV_UP },         { SDLK_DOWN, NAV_DOWN },     { SDLK_LEFT, NAV_LEFT },    { SDLK_RIGHT, NAV_RIGHT },
	{ SDLK_RETURN, NAV_OK },     { SDLK_KP_ENTER, NAV_OK },   { SDLK_ESCAPE, NAV_BACK },  { SDLK_AC_BACK, NAV_BACK },
	{ SDLK_BACKSPACE, NAV_BACK },
};

static const struct
{
	int scancode;
	Nav nav;
} REMOTE[] = {
	{ SDL_WEBOS_SCANCODE_BACK, NAV_BACK },   { SDL_WEBOS_SCANCODE_RED, NAV_ALT },
	{ SDL_WEBOS_SCANCODE_YELLOW, NAV_ALT2 }, { SDL_WEBOS_SCANCODE_CH_UP, NAV_PREV },   { SDL_WEBOS_SCANCODE_CH_DOWN, NAV_NEXT },
};

static void on_key(const SDL_KeyboardEvent *k)
{
	bool down = k->type == SDL_KEYDOWN;
	if(app_top() == SCR_STREAM && screen_stream_key(k->keysym.scancode, down))
		return;
	if(!down)
		return;
	SDL_Keycode key = k->keysym.sym;
	if(key >= SDLK_0 && key <= SDLK_9)
		ui_input_digit((char)('0' + (key - SDLK_0)));
	else if(key >= SDLK_KP_1 && key <= SDLK_KP_0)
		ui_input_digit(key == SDLK_KP_0 ? '0' : (char)('1' + (key - SDLK_KP_1)));
	else if(key == SDLK_PERIOD || key == SDLK_KP_PERIOD)
		ui_input_digit('.');
	else
	{
		for(size_t i = 0; i < ARRAY_LEN(KEYS); i++)
			if(KEYS[i].key == key)
			{
				ui_input_nav(KEYS[i].nav);
				return;
			}
		for(size_t i = 0; i < ARRAY_LEN(REMOTE); i++)
			if(REMOTE[i].scancode == (int)k->keysym.scancode)
				ui_input_nav(REMOTE[i].nav);
	}
}

static void set_foreground(bool fg)
{
	if(A.foreground == fg)
		return;
	A.foreground = fg;
	log_msg("app: %s", fg ? "foreground" : "background");
	pad_grab(fg);
	ndl_set_app_state(fg);
	if(!fg)
		flow_cancel(); // a stream cannot play behind another app
	A.dirty = true;
}

static void on_event(const SDL_Event *e)
{
	if(e->type == A.wake_event)
	{
		A.dirty = true;
		return;
	}
	if(e->type == pad_wake_event)
	{
		Nav n;
		while(pad_next_nav(&n))
		{
			if(n == NAV_NONE)
				A.dirty = true; // controller state to show
			else
				ui_input_nav(n);
		}
		return;
	}
	switch(e->type)
	{
		case SDL_QUIT: A.running = false; break;
		case SDL_KEYDOWN:
		case SDL_KEYUP: on_key(&e->key); break;
		case SDL_MOUSEMOTION: ui_input_pointer(e->motion.x, e->motion.y, false); break;
		case SDL_MOUSEBUTTONDOWN:
			if(e->button.button == SDL_BUTTON_LEFT)
				ui_input_pointer(e->button.x, e->button.y, true);
			break;
		case SDL_MOUSEWHEEL: ui_input_wheel(e->wheel.y); break;
		case SDL_APP_WILLENTERBACKGROUND:
		case SDL_APP_DIDENTERBACKGROUND: set_foreground(false); break;
		case SDL_APP_WILLENTERFOREGROUND:
		case SDL_APP_DIDENTERFOREGROUND: set_foreground(true); break;
		case SDL_WINDOWEVENT:
			switch(e->window.event)
			{
				case SDL_WINDOWEVENT_FOCUS_LOST:
				case SDL_WINDOWEVENT_HIDDEN:
				case SDL_WINDOWEVENT_MINIMIZED: set_foreground(false); break;
				case SDL_WINDOWEVENT_FOCUS_GAINED:
				case SDL_WINDOWEVENT_SHOWN:
				case SDL_WINDOWEVENT_RESTORED: set_foreground(true); break;
			}
			A.dirty = true;
			break;
	}
}

// Show the stream screen while a stream is connecting or playing.
static void follow_flow(void)
{
	FlowState st;
	flow_snapshot(&st);
	if(st.serial != A.last_serial)
	{
		A.last_serial = st.serial;
		A.dirty = true;
	}
	bool streaming = st.stage == ST_CONNECTING || st.stage == ST_PLAYING || st.stage == ST_RECONNECTING;
	screensaver_block(streaming);
	bool game_picture = flow_store_lock()->settings.game_picture;
	flow_store_unlock(false);
	picture_game_mode(streaming && game_picture);
	if(streaming && app_top() != SCR_STREAM)
		app_push(SCR_STREAM);
	else if(!streaming && app_top() == SCR_STREAM)
		app_pop(); // why it ended stays on the screen below, in the flow's message
}

// ---------------------------------------------------------------- frames

static void draw(uint64_t t)
{
	ScreenId top = app_top();
	SDL_SetRenderDrawBlendMode(A.ren, SDL_BLENDMODE_NONE);
	// The stream screen is transparent: the TV shows the video plane behind it.
	SDL_SetRenderDrawColor(A.ren, 0, 0, 0, top == SCR_STREAM ? 0 : 255);
	SDL_RenderClear(A.ren);
	ui_begin(&A.states[top], t);
	screen_draw(top, t);
	ui_end();
	gfx_frame_end();
	SDL_RenderPresent(A.ren);

	int next = screen_next_frame(top, t);
	A.frame_due = next < 0 ? 0 : t + (uint64_t)next;
	if(A.toast_until)
	{
		if(t >= A.toast_until)
			A.toast_until = 0;
		else if(!A.frame_due || A.toast_until < A.frame_due)
			A.frame_due = A.toast_until; // one more frame takes the toast away
	}
}

static bool init_window(void)
{
	// Without this the TV keeps the remote's Back key for itself.
	SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
	SDL_SetHint(SDL_HINT_WEBOS_CURSOR_SLEEP_TIME, "4000");
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	if(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0)
		return false;
	SDL_DisplayMode mode;
	int w = 1920, h = 1080;
	if(SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.w > 0)
		w = mode.w, h = mode.h;
	A.win = SDL_CreateWindow("Orbit Play", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h,
	                         SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL);
	if(!A.win)
		return false;
	A.ren = SDL_CreateRenderer(A.win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if(!A.ren)
		A.ren = SDL_CreateRenderer(A.win, -1, 0);
	if(!A.ren)
		return false;
	SDL_RenderSetLogicalSize(A.ren, 1920, 1080);
	SDL_RendererInfo info;
	SDL_GetRendererInfo(A.ren, &info);
	log_msg("app: SDL video %s, renderer %s, display %dx%d", SDL_GetCurrentVideoDriver(), info.name, w, h);
	return true;
}

int app_run(int argc, char **argv)
{
	(void)argc;
	signal(SIGPIPE, SIG_IGN);
	log_init("/tmp/orbitplay.log");
	char exe[256] = "";
	ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if(n > 0)
		exe[n] = 0;
	else
		STRSET(exe, argv[0]);
	STRSET(A.dir, dirname(exe));
	log_msg("Orbit Play LG %s (helper protocol 3) in %s", ORBIT_VERSION, A.dir);

	if(chiaki_lib_init() != CHIAKI_ERR_SUCCESS)
		log_msg("app: chiaki_lib_init failed");
	char assets[300];
	snprintf(assets, sizeof(assets), "%s/assets", A.dir);
	if(!init_window() || !gfx_init(A.ren, assets))
	{
		log_msg("app: cannot start graphics: %s", SDL_GetError());
		return 1;
	}
	A.wake_event = SDL_RegisterEvents(1);
	pad_init();
	screensaver_init();
	flow_init();
	discover_start();
	picture_init(store_dir());
	A.running = A.foreground = A.dirty = true;
	app_push(SCR_HOME);

	// Reconnect to the PS5 used last time.
	FlowState st;
	flow_snapshot(&st);
	if(st.host[0])
		flow_start(ACT_FIND, st.host);

	while(A.running)
	{
		// Sleep until input, a wake-up, or the time the screen asked for its next frame.
		uint64_t t = now_ms();
		int wait = !A.foreground ? IDLE_WAIT_MS
		           : A.dirty || ui_dirty() ? 0
		           : !A.frame_due ? IDLE_WAIT_MS
		           : A.frame_due <= t ? 0 : (int)(A.frame_due - t);
		SDL_Event e;
		if(wait ? SDL_WaitEventTimeout(&e, wait) : SDL_PollEvent(&e))
		{
			on_event(&e);
			while(SDL_PollEvent(&e))
				on_event(&e);
		}
		follow_flow();
		t = now_ms();
		if(A.foreground && (A.dirty || ui_dirty() || (A.frame_due && t >= A.frame_due)))
		{
			A.dirty = false;
			draw(t);
		}
	}
	log_msg("app: exiting");
	picture_game_mode(false);
	discover_stop();
	flow_shutdown();
	pad_shutdown();
	gfx_shutdown();
	SDL_DestroyRenderer(A.ren);
	SDL_DestroyWindow(A.win);
	SDL_Quit();
	return 0;
}
