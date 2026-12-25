/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Boot menu of the first WeTek Play, a program of the initramfs in kernel.img
 * (slot-init.sh). It looks like that of the WeTek Play2 (wetek-bootmenu), which
 * runs under its U-Boot: the wheel of oe-alliance/gtx-bootmenu with the drawing
 * and the font of oe-alliance/dreambox-bootmenu, here for a frame buffer of
 * 1280x720 with 32 bits.
 *
 *   bootmenu [-d <id>] [-t <seconds>] <list>
 *
 * Each line of the list is an entry: its id, a tab, its title. The id of the
 * choice goes to the standard output. With -d a countdown starts that entry,
 * the arrows stop it for a while. Exit code 1: no choice, start the default.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <linux/fb.h>
#include <linux/input.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t s16;

#define WIDTH		1280
#define HEIGHT		720
#define MAX_ENTRIES	32
#define MAX_TITLE	100
#define MAX_INPUTS	16
/* the countdown goes on after so long without a key */
#define IDLE_MS		3000

#define RGB(r, g, b)	((u32)(r) << 16 | (u32)(g) << 8 | (u32)(b))
#define ACCENT		RGB(255, 123, 37)
#define ACTIVE		RGB(250, 246, 239)
#define NEAR		RGB(165, 165, 163)
#define FAR		RGB(110, 110, 109)
#define RULE		RGB(77, 65, 53)

/* glyphs of mkfont.py: 4 bits a pixel, rows of full bytes */
struct glyph {
	u8 w, h;
	s16 xoff, yoff;
	u8 adv;
	u32 off;
};

struct font {
	const struct glyph *g;
	const u8 *bits;
	const u16 *codes;
	int ascent, height, count;
};

#include "bootmenu-fonts.h"

struct entry {
	char id[16];
	char title[MAX_TITLE];
};

static struct entry entries[MAX_ENTRIES];
static int entry_count;

static u32 picture[WIDTH * HEIGHT];
static u32 *before;
static u8 *screen;
static size_t screen_size;
static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;
static int fb = -1;
static volatile sig_atomic_t quit;

static void on_signal(int sig)
{
	(void)sig;
	quit = 1;
}

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* drawing, into the picture */

static void blend(int x, int y, u32 rgb, u32 a)
{
	u32 *p, d, out = 0;
	int shift;

	if (!a || x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT)
		return;
	p = &picture[y * WIDTH + x];
	d = *p;
	for (shift = 0; shift < 24; shift += 8) {
		int from = d >> shift & 0xff, to = rgb >> shift & 0xff;

		out |= (u32)(from + (to - from) * (int)a / 255) << shift;
	}
	*p = 0xff000000 | out;
}

static void fill(int x, int y, int w, int h, u32 rgb)
{
	int row, col;

	for (row = y < 0 ? 0 : y; row < y + h && row < HEIGHT; row++)
		for (col = x < 0 ? 0 : x; col < x + w && col < WIDTH; col++)
			picture[row * WIDTH + col] = 0xff000000 | rgb;
}

static const struct glyph *glyph_of(const struct font *f, unsigned int c)
{
	int lo = 0, hi = f->count - 1;

	while (lo <= hi) {
		int mid = (lo + hi) / 2;

		if (f->codes[mid] == c)
			return &f->g[mid];
		if (f->codes[mid] < c)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return c == '?' ? &f->g[0] : glyph_of(f, '?');
}

/* the next character of a UTF-8 string, '?' for a broken one */
static unsigned int next_char(const char **s)
{
	const u8 *p = (const u8 *)*s;
	unsigned int c = *p++;
	int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;

	if (c >= 0x80 && !more)
		c = '?';
	else if (more)
		c &= 0x3f >> more;
	while (more--) {
		if ((*p & 0xc0) != 0x80) {
			c = '?';
			break;
		}
		c = c << 6 | (*p++ & 0x3f);
	}
	*s = (const char *)p;
	return c;
}

static int text_width(const struct font *f, const char *t)
{
	int w = 0;

	while (*t)
		w += glyph_of(f, next_char(&t))->adv;
	return w;
}

/* centred on the line cy; what does not fit is left out */
static void centered(const struct font *f, int cy, const char *t, u32 rgb)
{
	int x = (WIDTH - text_width(f, t)) / 2, y = cy - f->height / 2;

	if (x < 40)
		x = 40;
	while (*t) {
		const struct glyph *g = glyph_of(f, next_char(&t));
		const u8 *bits = f->bits + g->off;
		int stride = (g->w + 1) / 2, gx, gy;

		if (x + g->xoff + g->w > WIDTH - 40)
			break;
		for (gy = 0; gy < g->h; gy++)
			for (gx = 0; gx < g->w; gx++) {
				u32 v = bits[gy * stride + gx / 2];

				blend(x + g->xoff + gx, y + g->yoff + gy, rgb,
				      (gx & 1 ? v & 15 : v >> 4) * 17);
			}
		x += g->adv;
	}
}

static u32 isqrt(u32 v)
{
	u32 r = 0, bit = 1u << 30;

	while (bit > v)
		bit >>= 2;
	for (; bit; bit >>= 2) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
	}
	return r;
}

/* how much of a pixel is inside, for an edge at r16 and a distance of d16, in
 * 1/16 pixel
 */
static u32 edge_alpha(int d16, int r16)
{
	int c = r16 - d16 + 8;

	return c <= 0 ? 0 : c >= 16 ? 255 : (u32)c * 255 / 16;
}

static void dot(int cx, int cy, int r, u32 rgb)
{
	int x, y;

	for (y = -r - 1; y <= r + 1; y++)
		for (x = -r - 1; x <= r + 1; x++)
			blend(cx + x, cy + y, rgb,
			      edge_alpha(isqrt((x * x + y * y) * 256), r * 16));
}

/* 1/10 degree, clockwise from twelve o'clock */
static int angle10(int dx, int dy)
{
	int ax = abs(dx), ay = abs(dy), t, a;

	if (!ax && !ay)
		return 0;
	/* atan(t) ~ 45 t - t (t - 1) (14.0 + 3.83 t), t in 1/1000 */
	t = ax < ay ? ax * 1000 / ay : ay * 1000 / ax;
	a = 450 * t / 1000 - t * (t - 1000) / 1000 * (140 + 38 * t / 1000) / 1000;
	if (ax > ay)
		a = 900 - a;
	if (dx >= 0)
		return dy < 0 ? a : 1800 - a;
	return dy >= 0 ? 1800 + a : 3600 - a;
}

static void ring(int cx, int cy, int r, int width, u32 track, u32 done,
		 int permille)
{
	int x, y;

	for (y = -r - width; y <= r + width; y++)
		for (x = -r - width; x <= r + width; x++) {
			int d16 = isqrt((x * x + y * y) * 256);
			u32 out = edge_alpha(d16, r * 16 + width * 8);
			u32 in = edge_alpha(d16, r * 16 - width * 8);

			if (out > in)
				blend(cx + x, cy + y,
				      angle10(x, y) < permille * 36 / 10 ? done : track,
				      out - in);
		}
}

static void draw_timer(int seconds, int total)
{
	char label[32];

	fill(WIDTH / 2 - 200, 556, 400, 60, 0);
	if (seconds < 0) {
		ring(WIDTH / 2, 586, 21, 3, RGB(64, 56, 49), ACCENT, 1000);
		centered(&menu_hint, 586, "OK", ACTIVE);
		return;
	}
	snprintf(label, sizeof(label), "Starting in %d s", seconds);
	ring(WIDTH / 2 - 120, 586, 20, 3, RGB(64, 56, 49), ACCENT,
	     seconds * 1000 / total);
	centered(&menu_near, 586, label, ACTIVE);
}

static void draw_wheel(int selected)
{
	static const int offset[] = { -2, -1, 1, 2 };
	static const int y[] = { 289, 337, 460, 510 };
	const struct font *f = &menu_active;
	const char *title = entries[selected].title;
	char label[32];
	int i, w, edge, rule;

	fill(0, 218, WIDTH, 330, 0);
	snprintf(label, sizeof(label), "Image %d / %d", selected + 1, entry_count);
	centered(&menu_near, 239, label, RGB(190, 188, 184));
	for (i = 0; i < 4; i++) {
		int n = selected + offset[i];
		int far = offset[i] == -2 || offset[i] == 2;

		if (n >= 0 && n < entry_count)
			centered(far ? &menu_far : &menu_near, y[i],
				 entries[n].title, far ? FAR : NEAR);
	}
	w = text_width(f, title);
	if (w > WIDTH - 110) {
		f = &menu_near;
		w = text_width(f, title);
	}
	edge = w / 2 + 25;
	if (edge > WIDTH / 2 - 21)
		edge = WIDTH / 2 - 21;
	rule = edge + 29 < 293 ? 293 : edge + 29;
	if (rule > WIDTH / 2 - 21)
		rule = WIDTH / 2 - 21;
	fill(WIDTH / 2 - rule, 361, 2 * rule, 1, RULE);
	fill(WIDTH / 2 - rule, 435, 2 * rule, 1, RULE);
	dot(WIDTH / 2 - edge, 398, 5, ACCENT);
	dot(WIDTH / 2 + edge, 398, 5, ACCENT);
	centered(f, 398, title, ACTIVE);
}

/* the screen */

static u8 *line_of(int page, int y)
{
	return screen + (size_t)(page * HEIGHT + y) * fix.line_length;
}

/* to each page there is: the menu shows whichever the display reads */
static void show(const u32 *from)
{
	int pages = screen_size / (HEIGHT * fix.line_length), page, y;

	for (page = 0; page < pages && page < 2; page++)
		for (y = 0; y < HEIGHT; y++)
			memcpy(line_of(page, y), from + y * WIDTH, WIDTH * 4);
	ioctl(fb, FBIOPAN_DISPLAY, &var);
}

static int open_screen(void)
{
	int y;

	fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &var) ||
	    ioctl(fb, FBIOGET_FSCREENINFO, &fix))
		return -1;
	if (var.xres != WIDTH || var.yres != HEIGHT || var.bits_per_pixel != 32) {
		fprintf(stderr, "bootmenu: no screen of %dx%d with 32 bits\n",
			WIDTH, HEIGHT);
		return -1;
	}
	screen_size = (size_t)var.yres_virtual * fix.line_length;
	if (screen_size > fix.smem_len)
		screen_size = fix.smem_len;
	screen = mmap(NULL, screen_size, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
	if (screen == MAP_FAILED)
		return -1;
	/* the boot logo comes back afterwards */
	before = malloc(sizeof(picture));
	if (before)
		for (y = 0; y < HEIGHT; y++)
			memcpy(before + y * WIDTH,
			       line_of((int)var.yoffset / HEIGHT, y), WIDTH * 4);
	return 0;
}

/* the keys, of whatever has some: the remote or a USB keyboard */

static struct pollfd inputs[MAX_INPUTS];
static int input_number[MAX_INPUTS];
static int input_count;

static void find_inputs(void)
{
	char path[32];
	int i, n, fd;

	for (n = 0; n < 32 && input_count < MAX_INPUTS; n++) {
		for (i = 0; i < input_count && input_number[i] != n; i++)
			;
		if (i < input_count)
			continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", n);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		inputs[input_count].fd = fd;
		inputs[input_count].events = POLLIN;
		input_number[input_count++] = n;
	}
}

enum action { NONE, PREVIOUS, NEXT, CONFIRM, BACK, DIGIT };

static enum action action_of(int code, int *digit)
{
	if (code >= KEY_1 && code <= KEY_9) {
		*digit = code - KEY_1 + 1;
		return DIGIT;
	}
	switch (code) {
	case KEY_UP: case KEY_LEFT: case KEY_CHANNELUP: case KEY_PAGEUP:
		return PREVIOUS;
	case KEY_DOWN: case KEY_RIGHT: case KEY_CHANNELDOWN: case KEY_PAGEDOWN:
		return NEXT;
	case KEY_ENTER: case KEY_KPENTER: case KEY_OK: case KEY_SELECT:
		return CONFIRM;
	case KEY_ESC: case KEY_EXIT: case KEY_BACK:
		return BACK;
	}
	return NONE;
}

/* the next key within ms */
static enum action wait_key(int ms, int *digit)
{
	struct input_event ev;
	int i, ready = poll(inputs, input_count, ms);

	if (ready <= 0)
		return NONE;
	for (i = 0; i < input_count; i++) {
		if (!inputs[i].revents)
			continue;
		if (read(inputs[i].fd, &ev, sizeof(ev)) != sizeof(ev)) {
			if (errno == EAGAIN)
				continue;
			/* unplugged */
			close(inputs[i].fd);
			input_count--;
			inputs[i] = inputs[input_count];
			input_number[i] = input_number[input_count];
			return NONE;
		}
		if (ev.type == EV_KEY && ev.value) {
			enum action a = action_of(ev.code, digit);

			/* a held key moves, it does not start */
			if (ev.value == 1 || a == PREVIOUS || a == NEXT)
				return a;
		}
	}
	return NONE;
}

static int read_list(const char *path)
{
	char line[256];
	FILE *file = fopen(path, "r");

	if (!file)
		return -1;
	while (entry_count < MAX_ENTRIES && fgets(line, sizeof(line), file)) {
		struct entry *e = &entries[entry_count];
		char *tab = strchr(line, '\t');

		line[strcspn(line, "\r\n")] = 0;
		if (!tab || tab == line || !tab[1])
			continue;
		*tab = 0;
		snprintf(e->id, sizeof(e->id), "%.15s", line);
		snprintf(e->title, sizeof(e->title), "%.99s", tab + 1);
		entry_count++;
	}
	fclose(file);
	return entry_count ? 0 : -1;
}

static int find_entry(const char *id)
{
	int i;

	for (i = 0; i < entry_count; i++)
		if (!strcmp(entries[i].id, id))
			return i;
	return -1;
}

int main(int argc, char **argv)
{
	int64_t deadline, resume = 0, looked = 0, now;
	int selected = 0, total = 5, shown, chosen = -1, preset = -1, opt, digit = 0;
	const char *preferred = NULL;
	char id[4];

	while ((opt = getopt(argc, argv, "d:t:")) != -1) {
		if (opt == 'd')
			preferred = optarg;
		else if (opt == 't')
			total = atoi(optarg);
		else
			return 1;
	}
	if (optind >= argc || read_list(argv[optind]) || open_screen())
		return 1;
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	if (total < 1 || total > 60)
		total = 5;
	if (preferred)
		preset = find_entry(preferred);
	if (preset >= 0)
		selected = preset;

	fill(0, 0, WIDTH, HEIGHT, 0);
	centered(&menu_active, 123, "WeTek Play", ACTIVE);
	centered(&menu_hint, 634, "Arrows to select     OK to start     EXIT for the default",
		 RGB(150, 151, 149));
	draw_wheel(selected);
	shown = preset >= 0 ? total : -1;
	draw_timer(shown, total);
	show(picture);
	deadline = now_ms() + total * 1000;

	while (!quit) {
		int left = -1;

		now = now_ms();
		if (now - looked >= 500) {
			/* a USB receiver may take a while */
			find_inputs();
			looked = now;
		}
		if (preset >= 0 && now >= resume) {
			if (now >= deadline) {
				chosen = selected;
				break;
			}
			left = (deadline - now + 999) / 1000;
		}
		if (left != shown) {
			draw_timer(left, total);
			show(picture);
			shown = left;
		}
		switch (wait_key(100, &digit)) {
		case PREVIOUS:
			selected = (selected + entry_count - 1) % entry_count;
			break;
		case NEXT:
			selected = (selected + 1) % entry_count;
			break;
		case CONFIRM:
			chosen = selected;
			goto done;
		case BACK:
			goto done;
		case DIGIT:
			snprintf(id, sizeof(id), "%d", digit);
			if (find_entry(id) < 0)
				continue;
			chosen = selected = find_entry(id);
			goto done;
		default:
			continue;
		}
		resume = now_ms() + IDLE_MS;
		deadline = resume + total * 1000;
		draw_wheel(selected);
		draw_timer(-1, total);
		shown = -1;
		show(picture);
	}
done:
	if (before)
		show(before);
	if (chosen < 0)
		return 1;
	puts(entries[chosen].id);
	return 0;
}
