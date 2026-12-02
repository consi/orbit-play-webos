// SPDX-License-Identifier: AGPL-3.0-only
// Number entry: the PS5's address and the trust code, with a keypad that also
// takes the remote's number keys.
#include "ui/screens.h"

#include <arpa/inet.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum { ID_CONNECT = 40, ID_KEY = 500 };

char scr_entry[24];

static void entry_add(char c, int max_len)
{
	size_t n = strlen(scr_entry);
	if((int)n < max_len)
	{
		scr_entry[n] = c;
		scr_entry[n + 1] = 0;
	}
}

KeyKind scr_keypad(int cx, int y0, int max_len, bool with_dot)
{
	static const char *const WITH_DOT[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "DEL" };
	static const char *const WITH_OK[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "0", "OK" };
	const char *const *labels = with_dot ? WITH_DOT : WITH_OK;
	int kw = 196, kh = 92, gap = 14, x0 = cx - (3 * kw + 2 * gap) / 2;
	KeyKind result = KEY_NONE;
	for(int i = 0; i < 12; i++)
	{
		Rect r = { x0 + (i % 3) * (kw + gap), y0 + (i / 3) * (kh + gap), kw, kh };
		if(!ui_button(ID_KEY + i, r, labels[i], false))
			continue;
		if(!strcmp(labels[i], "DEL"))
			result = KEY_DEL;
		else if(!strcmp(labels[i], "OK"))
			result = KEY_OK;
		else
		{
			entry_add(labels[i][0], max_len);
			result = KEY_CHAR;
		}
	}
	for(int d; (d = ui_take_digit()) >= 0;) // the remote's number keys
		if(d != '.' || with_dot)
		{
			entry_add((char)d, max_len);
			result = KEY_CHAR;
		}
	if(ui_take(NAV_ALT) || ui_take(NAV_ALT2))
		result = KEY_DEL;
	if(result == KEY_DEL && scr_entry[0])
		scr_entry[strlen(scr_entry) - 1] = 0;
	return result;
}

void scr_code_boxes(int cx, int y, int len, uint64_t t)
{
	int bw = 120, bh = 150, gap = 24;
	int x0 = cx - (len * bw + (len - 1) * gap) / 2, filled = (int)strlen(scr_entry);
	for(int i = 0; i < len; i++)
	{
		int x = x0 + i * (bw + gap);
		bool current = i == filled;
		gfx_fill(x, y, bw, bh, C_FIELD);
		gfx_box(x, y, bw, bh, current ? 4 : 2, current ? C_YELLOW : C_LINE);
		char c[2] = { i < filled ? scr_entry[i] : 0, 0 };
		gfx_text(F_DIGIT, c, x + bw / 2, y + (bh - gfx_font_h(F_DIGIT)) / 2, C_CREAM, ALIGN_CENTER);
		if(current && (t / CARET_BLINK_MS) % 2 == 0)
			gfx_fill(x + bw / 2 - 18, y + bh - 34, 36, 6, C_YELLOW);
	}
}

static const Hint ENTRY_HINTS[] = { { "X", "Select" }, { "T", "Delete" }, { "O", "Back" } };

// ---------------------------------------------------------------- address

// Start with the network of the interface the TV's traffic leaves by (wired or
// Wi-Fi, whichever is active): the PS5 is almost always on it. Connecting a UDP
// socket sends nothing; it only asks the kernel which interface it would use.
static void address_enter(void)
{
	scr_entry[0] = 0;
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if(fd < 0)
		return;
	struct sockaddr_in peer = { .sin_family = AF_INET, .sin_port = htons(9) }, own;
	inet_pton(AF_INET, "192.0.2.1", &peer.sin_addr);
	socklen_t len = sizeof(own);
	char ip[INET_ADDRSTRLEN], normal[48];
	if(connect(fd, (struct sockaddr *)&peer, sizeof(peer)) == 0 && getsockname(fd, (struct sockaddr *)&own, &len) == 0 &&
	   inet_ntop(AF_INET, &own.sin_addr, ip, sizeof(ip)) && lan_address(ip, normal, sizeof(normal), NULL))
	{
		*(strrchr(normal, '.') + 1) = 0; // keep "a.b.c."
		STRSET(scr_entry, normal);
	}
	close(fd);
}

static void address_draw(uint64_t t)
{
	scr_frame("Your PS5's address");
	gfx_wrap(F_BODY, "On the PS5: Settings › Network › Connection status › View connection status. Type it with the remote's number keys or the keypad.",
	         360, 180, 1200, C_MUTED, ALIGN_CENTER);
	Rect field = { 560, 290, 800, 130 };
	gfx_fill(field.x, field.y, field.w, field.h, C_FIELD);
	gfx_box(field.x, field.y, field.w, field.h, 3, C_YELLOW);
	int tw = gfx_text(F_DIGIT, scr_entry, 960, field.y + (field.h - gfx_font_h(F_DIGIT)) / 2, C_CREAM, ALIGN_CENTER);
	if((t / CARET_BLINK_MS) % 2 == 0)
		gfx_fill(960 + tw / 2 + 8, field.y + 28, 6, field.h - 56, C_YELLOW);
	scr_keypad(960, 456, 15, true);
	if(ui_button(ID_CONNECT, (Rect){ 960 - 315, 886, 630, 84 }, "Connect", true))
	{
		char host[48];
		FlowErr err;
		if(lan_address(scr_entry, host, sizeof(host), &err))
		{
			scr_start(ACT_FIND, host);
			app_pop();
		}
		else
			app_toast(err.msg); // what is typed stays, to correct it
	}
	scr_back();
	scr_footer(ENTRY_HINTS, ARRAY_LEN(ENTRY_HINTS));
}

// ---------------------------------------------------------------- trust code

static void code_enter(void) { scr_entry[0] = 0; }

static void code_draw(uint64_t t)
{
	scr_frame("Trust this TV");
	gfx_wrap(F_BODY, "Enter the six-digit code your PS5 shows in its Orbit Play notification. It authorizes this TV; it is not the Remote Play PIN.",
	         360, 180, 1200, C_MUTED, ALIGN_CENTER);
	scr_code_boxes(960, 300, 6, t);
	KeyKind k = scr_keypad(960, 500, 6, false);
	if(k == KEY_OK && strlen(scr_entry) < 6)
		app_toast("The code has six digits.");
	else if(strlen(scr_entry) == 6 && (k == KEY_CHAR || k == KEY_OK))
	{
		scr_start(ACT_TRUST, scr_entry);
		app_pop();
	}
	scr_back();
	scr_footer(ENTRY_HINTS, ARRAY_LEN(ENTRY_HINTS));
}

static int caret(uint64_t t) { return scr_caret_wait(t); }

const Screen screen_address = { .enter = address_enter, .draw = address_draw, .next_frame = caret };
const Screen screen_code = { .enter = code_enter, .draw = code_draw, .next_frame = caret };
