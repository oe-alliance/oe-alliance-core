/* SPDX-License-Identifier: GPL-3.0-only */
/* The wheel of oe-alliance/gtx-bootmenu, a title line in place of the logo */
#include "wetek-fonts.h"

static void centered(struct screen *s, const struct font *f, int cy, const char *label, u32 rgb)
{
	int x = (s->width - text_width(f, label)) / 2;
	text(s, f, x < 60 ? 60 : x, cy - f->height / 2, label, rgb, s->width - 60);
}

static char *slot_number(char *p, int value)
{
	if (value >= 10)
		*p++ = '0' + value / 10;
	*p++ = '0' + value % 10;
	return p;
}

static void draw_timer(struct screen *s, int seconds)
{
	const u32 accent = RGB(255, 123, 37);
	char label[20];
	append(label, "Starting in 5 s");
	fill(s, s->width / 2 - 238, 835, 476, 88, 0);
	label[12] = (char)('0' + (seconds >= 0 ? seconds : 0));
	ring(s, seconds < 0 ? s->width / 2 : s->width / 2 - 180, 879, 30, 5, RGB(64, 56, 49), accent,
	     seconds < 0 ? 1000 : seconds * 1000 / COUNTDOWN_SECONDS);
	centered(s, seconds < 0 ? &wheel_hint : &wheel_near, 879, seconds < 0 ? "OK" : label, RGB(250, 246, 239));
}

static void draw_wheel(struct screen *s, int selected, int count,
		       const char *const labels[], int first)
{
	const u32 accent = RGB(255, 123, 37), active = RGB(250, 246, 239);
	const int cx = s->width / 2, cy = 596;
	const struct font *f = &wheel_active;
	char slot[16] = "Slot ";
	char *p = slot_number(slot + 5, selected + 1);
	*p++ = ' '; *p++ = '/'; *p++ = ' ';
	*slot_number(p, count) = 0;
	if (first) {
		fill(s, 0, 0, s->width, s->height, 0);
		centered(s, &wheel_active, 184, "WeTek Play2", active);
		draw_timer(s, -1);
		centered(s, &wheel_hint, 951, "Arrows to select     OK to start     EXIT to return", RGB(150, 151, 149));
	}
	fill(s, 40, 328, s->width - 80, 494, 0);
	centered(s, &wheel_near, 358, slot, RGB(190, 188, 184));
	static const int offset[] = { -2, -1, 1, 2 };
	static const int y[] = { 433, 505, 690, 765 };
	for (int i = 0; i < 4; i++) {
		int n = selected + offset[i];
		if (n < 0 || n >= count)
			continue;
		int far = offset[i] == -2 || offset[i] == 2;
		centered(s, far ? &wheel_far : &wheel_near, y[i], labels[n],
			 far ? RGB(110, 110, 109) : RGB(165, 165, 163));
	}
	int w = text_width(f, labels[selected]);
	if (w > s->width - 164) {
		f = &wheel_near;
		w = text_width(f, labels[selected]);
	}
	int edge = w / 2 + 38;
	if (edge > cx - 32)
		edge = cx - 32;
	int rule = edge + 44 < 440 ? 440 : edge + 44;
	if (rule > cx - 32)
		rule = cx - 32;
	hline(s, cx - rule, cx + rule, 542, RGB(77, 65, 53));
	hline(s, cx - rule, cx + rule, 652, RGB(77, 65, 53));
	dot(s, cx - edge, cy, 7, accent);
	dot(s, cx + edge, cy, 7, accent);
	centered(s, f, cy, labels[selected], active);
}
