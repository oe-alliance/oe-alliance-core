/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Boot menu of the first WeTek Play and WeTek Core, a program of the initramfs
 * in kernel.img (slot-init.sh). It looks like that of the WeTek Play2 (wetek-bootmenu), which
 * runs under its U-Boot: the wheel of oe-alliance/gtx-bootmenu with the drawing
 * and the font of oe-alliance/dreambox-bootmenu, here for a frame buffer of
 * 1280x720 with 32 bits.
 *
 *   bootmenu [-d <id>] [-t <seconds>] <list>
 *
 * Each line of the list is an entry: its id, a tab, its title. The id of the
 * choice goes to the standard output. With -d a countdown starts that entry,
 * the arrows stop it for a while. Exit code 1: no choice, start the default.
 * The images have numbers for their ids. Two presses of a key of a remote that
 * the IR receiver does not know choose the entry "teach", if there is one.
 *
 *   bootmenu -w <seconds>
 *
 * A line on the boot logo offers the menu for that time. Exit code 0: a key.
 *
 *   bootmenu -l <file>
 *
 * Teaches a remote control and writes its key table for remoteload to the
 * file. The keys of the table that is there stay, but for those taught anew.
 * Exit code 1: nothing taught.
 */
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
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

#ifndef RECEIVER_NAME
#define RECEIVER_NAME	"WeTek Play"
#endif

#define WIDTH		1280
#define HEIGHT		720
#define MAX_ENTRIES	32
#define MAX_TITLE	100
#define MAX_INPUTS	16
/* the countdown goes on after so long without a key */
#define IDLE_MS		3000
/* the time for the second press on an unknown remote */
#define UNKNOWN_MS	8000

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

static void draw_timer(int seconds, int total, const char *text)
{
	char label[32];

	fill(WIDTH / 2 - 200, 556, 400, 60, 0);
	if (seconds < 0) {
		ring(WIDTH / 2, 586, 21, 3, RGB(64, 56, 49), ACCENT, 1000);
		centered(&menu_hint, 586, "OK", ACTIVE);
		return;
	}
	snprintf(label, sizeof(label), "%s in %d s", text, seconds);
	ring(WIDTH / 2 - 120, 586, 20, 3, RGB(64, 56, 49), ACCENT,
	     seconds * 1000 / total);
	centered(&menu_near, 586, label, ACTIVE);
}

static int is_image(int i)
{
	return entries[i].id[0] >= '0' && entries[i].id[0] <= '9';
}

/* the line in the middle, between its rules */
static void draw_title(const char *title)
{
	const struct font *f = &menu_active;
	int w, edge, rule;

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

static void draw_wheel(int selected)
{
	static const int offset[] = { -2, -1, 1, 2 };
	static const int y[] = { 289, 337, 460, 510 };
	char label[32];
	int i, images = 0;

	fill(0, 218, WIDTH, 330, 0);
	for (i = 0; i < entry_count; i++)
		images += is_image(i);
	if (is_image(selected))
		snprintf(label, sizeof(label), "Image %d / %d", selected + 1, images);
	else
		snprintf(label, sizeof(label), "Remote control");
	centered(&menu_near, 239, label, RGB(190, 188, 184));
	for (i = 0; i < 4; i++) {
		int n = selected + offset[i];
		int far = offset[i] == -2 || offset[i] == 2;

		if (n >= 0 && n < entry_count)
			centered(far ? &menu_far : &menu_near, y[i],
				 entries[n].title, far ? FAR : NEAR);
	}
	draw_title(entries[selected].title);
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

/* any key was pressed, one of the menu or not */
static int any_key;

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
			if (ev.value == 1)
				any_key = 1;
			if (ev.value == 1 || a == PREVIOUS || a == NEXT)
				return a;
		}
	}
	return NONE;
}

/*
 * The frames of the IR receiver that are no keys (am_remote.c): custom code in
 * the low half, key code above it, on top the inverse of the key code
 */

#define REMOTE		"/sys/devices/platform/meson-remote*/"
#define FRAME_CODE(f)	((f) & 0xffff)
#define FRAME_KEY(f)	((f) >> 16 & 0xff)
#define FRAME_VALID(f)	((((f) >> 24 ^ (f) >> 16) & 0xff) == 0xff)
/* the frames of a held key follow each other faster */
#define PRESS_MS	350

static char frames_path[128], learn_path[128];

static void find_remote(void)
{
	glob_t found;

	if (!glob(REMOTE "frames", 0, NULL, &found)) {
		snprintf(frames_path, sizeof(frames_path), "%s", found.gl_pathv[0]);
		globfree(&found);
	}
	if (!glob(REMOTE "learn", 0, NULL, &found)) {
		snprintf(learn_path, sizeof(learn_path), "%s", found.gl_pathv[0]);
		globfree(&found);
	}
}

static void set_learn(int on)
{
	int fd = open(learn_path, O_WRONLY | O_CLOEXEC);

	if (fd < 0)
		return;
	if (write(fd, on ? "1" : "0", 1) != 1)
		perror(learn_path);
	close(fd);
}

/* A key pressed on a remote, 0 for none. The frames that a held key sends again
 * and again count once.
 */
static u32 next_frame(void)
{
	static char text[512];
	static char *at = text;
	static u32 last;
	static int64_t seen;

	for (;;) {
		u32 frame;
		char *end;

		if (!*at) {
			int fd = open(frames_path, O_RDONLY | O_CLOEXEC);
			ssize_t size;

			if (fd < 0)
				return 0;
			size = read(fd, text, sizeof(text) - 1);
			close(fd);
			text[size > 0 ? size : 0] = 0;
			at = text;
			if (size <= 0)
				return 0;
		}
		frame = strtoul(at, &end, 16);
		if (end == at) {
			at = strchr(at, 0);
			continue;
		}
		at = *end ? end + 1 : end;
		if (frame == last && now_ms() - seen < PRESS_MS) {
			seen = now_ms();
			continue;
		}
		last = frame;
		seen = now_ms();
		if (frame)
			return frame;
	}
}

/* What to teach, as on the other boxes: the keys of the menus first, so a few
 * will do. The key codes are those of Enigma2.
 */
static const struct {
	u16 key;
	const char *label;
} teach_keys[] = {
	{ KEY_POWER, "POWER" }, { KEY_UP, "UP" }, { KEY_DOWN, "DOWN" },
	{ KEY_LEFT, "LEFT" }, { KEY_RIGHT, "RIGHT" }, { KEY_OK, "OK" },
	{ KEY_EXIT, "EXIT" }, { KEY_MENU, "MENU" },
	{ KEY_1, "1" }, { KEY_2, "2" }, { KEY_3, "3" }, { KEY_4, "4" },
	{ KEY_5, "5" }, { KEY_6, "6" }, { KEY_7, "7" }, { KEY_8, "8" },
	{ KEY_9, "9" }, { KEY_0, "0" },
	{ KEY_RED, "RED" }, { KEY_GREEN, "GREEN" }, { KEY_YELLOW, "YELLOW" },
	{ KEY_BLUE, "BLUE" },
	{ KEY_CHANNELUP, "CHANNEL + / BOUQUET +" },
	{ KEY_CHANNELDOWN, "CHANNEL - / BOUQUET -" },
	{ KEY_VOLUMEUP, "VOLUME +" }, { KEY_VOLUMEDOWN, "VOLUME -" },
	{ KEY_MUTE, "MUTE" }, { KEY_INFO, "INFO" }, { KEY_EPG, "EPG" },
	{ KEY_BACK, "BACK / RECALL" }, { KEY_TEXT, "TEXT" },
	{ KEY_AUDIO, "AUDIO" }, { KEY_SUBTITLE, "SUBTITLE" },
	{ KEY_TV2, "TV / RADIO (one key)" }, { KEY_TV, "TV (own key)" },
	{ KEY_RADIO, "RADIO (own key)" }, { KEY_FAVORITES, "FAVORITES" },
	{ KEY_PVR, "PVR / RECORDINGS" },
	{ KEY_PLAYPAUSE, "PLAY / PAUSE (one key)" },
	{ KEY_PLAY, "PLAY (own key)" }, { KEY_PAUSE, "PAUSE (own key)" },
	{ KEY_STOP, "STOP" }, { KEY_REWIND, "REWIND" },
	{ KEY_FASTFORWARD, "FAST FORWARD" }, { KEY_RECORD, "RECORD" },
	{ KEY_PREVIOUS, "PREVIOUS" }, { KEY_NEXT, "NEXT" }, { KEY_HELP, "HELP" },
	{ KEY_F10, "MAGIC" }, { KEY_F1, "F1" }, { KEY_F2, "F2" },
	{ KEY_F3, "F3" }, { KEY_F4, "F4" }, { KEY_OPTION, "OPTION" },
	{ KEY_SAT, "SAT" }, { KEY_MODE, "MODE" },
	{ KEY_SWITCHVIDEOMODE, "VMODE / ASPECT" }, { KEY_VIDEO, "VIDEO / VOD" },
	{ KEY_VOD, "WEBTV" }, { KEY_MP3, "YOUTUBE" }, { KEY_PLAYER, "KODI" },
	{ KEY_PAGEUP, "PAGE UP" }, { KEY_PAGEDOWN, "PAGE DOWN" },
	{ KEY_HOME, "HOME" }, { KEY_LIST, "LIST" },
	{ KEY_CONTEXT_MENU, "CONTEXT" }, { KEY_MEDIA, "MEDIA" },
	{ KEY_FILE, "FILE" }, { KEY_TIME, "TIMESHIFT / TIME" },
	{ KEY_PROGRAM, "TIMER" }, { KEY_SLEEP, "SLEEP" }, { KEY_ZOOM, "ZOOM" },
	{ KEY_SCREEN, "PIP" }, { KEY_BOOKMARKS, "BOOKMARKS / PORTAL" },
};
#define TEACH_KEYS	((int)(sizeof(teach_keys) / sizeof(teach_keys[0])))

#define TEACH_WAIT	10	/* seconds a key */
#define TEACH_SKIPS	8	/* skipped keys in a row that end it */
#define TEACH_FINISH_MS	3000	/* the two presses of EXIT */

#define TEACH_OK	5	/* in teach_keys */
#define TEACH_EXIT	6

static u32 taught[TEACH_KEYS];
/* from the last time */
static u32 former[TEACH_KEYS];

static int same_key(u32 a, u32 b)
{
	return a && b && !((a ^ b) & 0xffffff);
}

static void read_table(const char *path)
{
	unsigned int code = 0, scan, key;
	char line[128];
	FILE *file = fopen(path, "r");
	int i;

	if (!file)
		return;
	while (fgets(line, sizeof(line), file)) {
		if (sscanf(line, " factory_code = %x", &scan) == 1) {
			code = scan >> 16;
			continue;
		}
		if (sscanf(line, " 0x%x %u", &scan, &key) != 2 || scan > 0xff)
			continue;
		for (i = 0; i < TEACH_KEYS; i++)
			if (teach_keys[i].key == key && !former[i])
				former[i] = (~scan & 0xff) << 24 | scan << 16 | code;
	}
	fclose(file);
}

/* the former keys that nothing new has taken */
static void keep_former(void)
{
	int i, n;

	for (i = 0; i < TEACH_KEYS; i++) {
		if (taught[i] || !former[i])
			continue;
		for (n = 0; n < TEACH_KEYS && !same_key(taught[n], former[i]); n++)
			;
		if (n == TEACH_KEYS)
			taught[i] = former[i];
	}
}

static void draw_teach(int number, const char *note, int left)
{
	char line[96];
	int i, count = 0;

	fill(0, 180, WIDTH, HEIGHT - 180, 0);
	for (i = 0; i < TEACH_KEYS; i++)
		count += taught[i] != 0;
	snprintf(line, sizeof(line), "Key %d / %d     %d taught", number + 1,
		 TEACH_KEYS, count);
	centered(&menu_near, 239, line, RGB(190, 188, 184));
	centered(&menu_near, 310, former[number] ?
		 "Known already. OK or wait keeps it, or press the new key:" :
		 "Press this key on the remote control:", NEAR);
	draw_title(teach_keys[number].label);
	centered(&menu_near, 490, note, NEAR);
	draw_timer(left, TEACH_WAIT, "Next key");
	centered(&menu_hint, 634,
		 (taught[TEACH_EXIT] || former[TEACH_EXIT]) &&
		 (taught[TEACH_OK] || former[TEACH_OK]) ?
		 "A key that is missing: OK or wait     EXIT twice to finish" :
		 "A key that is missing: wait     To finish skip some keys",
		 RGB(150, 151, 149));
}

static int write_table(const char *path)
{
	FILE *file = fopen(path, "w");
	int done[TEACH_KEYS] = { 0 }, i, n;

	if (!file)
		return -1;
	fputs("# Taught on the box: boot menu, Teach the remote control\n", file);
	for (i = 0; i < TEACH_KEYS; i++) {
		if (!taught[i] || done[i])
			continue;
		fprintf(file, "\nfactory_code = 0x%04x0001\nkey_begin\n",
			FRAME_CODE(taught[i]));
		for (n = i; n < TEACH_KEYS; n++) {
			if (!taught[n] || FRAME_CODE(taught[n]) != FRAME_CODE(taught[i]))
				continue;
			fprintf(file, "    0x%02x %-4u ;    %s\n",
				FRAME_KEY(taught[n]), teach_keys[n].key,
				teach_keys[n].label);
			done[n] = 1;
		}
		fputs("key_end\n", file);
	}
	return fclose(file);
}

static void teach_result(int count, int saved)
{
	static const int needed[] = { 1, 2, 5, 6 };	/* UP DOWN OK EXIT */
	char line[96] = "Missing for the menus:";
	int64_t end = now_ms() + 12000;
	unsigned int i;
	int missing = 0, digit;

	for (i = 0; i < sizeof(needed) / sizeof(needed[0]); i++)
		if (!taught[needed[i]]) {
			strcat(line, " ");
			strcat(line, teach_keys[needed[i]].label);
			missing = 1;
		}
	fill(0, 180, WIDTH, HEIGHT - 180, 0);
	if (!count) {
		draw_title("Nothing taught");
		centered(&menu_near, 490,
			 "No key was received. Only remote controls with the NEC code can be taught.",
			 NEAR);
	} else {
		char title[48];

		snprintf(title, sizeof(title), "%d key%s %s", count,
			 count == 1 ? "" : "s",
			 saved ? "taught" : "received, but not saved");
		draw_title(title);
		centered(&menu_near, 490, missing ? line :
			 "The menu and Enigma2 in every slot know them now.", NEAR);
		if (taught[0])
			centered(&menu_near, 530, "POWER switches the box on as well.",
				 NEAR);
	}
	centered(&menu_hint, 634, "Any key goes on", RGB(150, 151, 149));
	show(picture);
	while (!quit && now_ms() < end)
		if (wait_key(100, &digit) != NONE || any_key || next_frame())
			break;
}

static int teach(const char *path)
{
	int number, skipped = 0, count = 0, digit, i;
	int64_t finish = 0, looked = 0;
	const char *note = "Point the remote control at the box, press each key once.";
	char text[96];
	u32 odd = 0;

	if (!*learn_path)
		return 1;
	read_table(path);
	fill(0, 0, WIDTH, HEIGHT, 0);
	centered(&menu_active, 123, "Teach the remote control", ACTIVE);
	set_learn(1);
	while (next_frame())
		;
	for (number = 0; number < TEACH_KEYS && skipped < TEACH_SKIPS && !quit; number++) {
		int64_t deadline = now_ms() + TEACH_WAIT * 1000;
		int left = TEACH_WAIT, draw = 1;

		while (!quit) {
			u32 frame;

			if (now_ms() - looked >= 500) {
				find_inputs();
				looked = now_ms();
			}
			i = (deadline - now_ms() + 999) / 1000;
			if (i <= 0) {
				skipped++;
				snprintf(text, sizeof(text), "%s: skipped",
					 teach_keys[number].label);
				note = text;
				break;
			}
			if (draw || i != left) {
				left = i;
				draw_teach(number, note, left);
				show(picture);
				draw = 0;
			}
			/* a keyboard */
			switch (wait_key(50, &digit)) {
			case CONFIRM:
				deadline = 0;
				continue;
			case BACK:
				goto finished;
			default:
				break;
			}
			frame = next_frame();
			if (!frame)
				continue;
			draw = 1;
			/* no check of the key code: only what comes twice */
			if (!FRAME_VALID(frame) && frame != odd) {
				odd = frame;
				note = "Not received well. Press the key again.";
				deadline = now_ms() + TEACH_WAIT * 1000;
				continue;
			}
			odd = 0;
			for (i = 0; i < number; i++)
				if (same_key(taught[i], frame))
					break;
			/* those of the last time work until they are taught */
			if (i == number && number != TEACH_OK &&
			    same_key(former[TEACH_OK], frame) && !taught[TEACH_OK])
				i = TEACH_OK;
			else if (i == number && number != TEACH_EXIT &&
				 same_key(former[TEACH_EXIT], frame) && !taught[TEACH_EXIT])
				i = TEACH_EXIT;
			if (i == number) {
				taught[number] = frame;
				count++;
				skipped = 0;
				snprintf(text, sizeof(text), "%s: taught",
					 teach_keys[number].label);
				note = text;
				break;
			}
			if (teach_keys[i].key == KEY_OK) {
				snprintf(text, sizeof(text), "%s: skipped with OK",
					 teach_keys[number].label);
				note = text;
				skipped = 0;
				break;
			}
			if (teach_keys[i].key == KEY_EXIT) {
				if (now_ms() < finish)
					goto finished;
				finish = now_ms() + TEACH_FINISH_MS;
				note = "Press EXIT again to finish.";
				continue;
			}
			snprintf(text, sizeof(text), "That key is %s already.",
				 teach_keys[i].label);
			note = text;
			deadline = now_ms() + TEACH_WAIT * 1000;
		}
	}
finished:
	keep_former();
	i = count && !quit ? write_table(path) : -1;
	any_key = 0;
	if (!quit)
		teach_result(count, !i);
	set_learn(0);
	while (next_frame())
		;
	if (before)
		show(before);
	return i ? 1 : 0;
}

/* for one image only: the boot logo stays, with a line on it */
static int offer_menu(int seconds)
{
	int64_t end = now_ms() + seconds * 1000, looked = 0;
	int digit, x, y;
	u32 frame;

	if (!before)
		return 1;
	memcpy(picture, before, sizeof(picture));
	for (y = 672; y < 712; y++)
		for (x = 0; x < WIDTH; x++)
			blend(x, y, 0, 160);
	centered(&menu_hint, 692, "Menu: any key of a remote control", ACTIVE);
	show(picture);
	while (!quit && now_ms() < end && !any_key) {
		if (now_ms() - looked >= 200) {
			find_inputs();
			looked = now_ms();
		}
		wait_key(50, &digit);
		/* once: the macro takes its argument twice */
		frame = next_frame();
		if (FRAME_VALID(frame))
			any_key = 1;
	}
	show(before);
	return any_key ? 0 : 1;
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

/* the line for a remote control that the box does not know, or what it does */
static void draw_other(const char *text)
{
	fill(0, 650, WIDTH, 40, 0);
	if (text)
		centered(&menu_hint, 668, text, ACCENT);
	else if (find_entry("teach") >= 0)
		centered(&menu_hint, 668,
			 "Another remote control: press any of its keys twice to teach it",
			 RGB(110, 110, 109));
}

int main(int argc, char **argv)
{
	int64_t deadline, resume = 0, looked = 0, now;
	int selected = 0, total = 5, shown, chosen = -1, preset = -1, opt, digit = 0;
	const char *preferred = NULL, *table = NULL;
	int offer = 0;
	int64_t unknown_until = 0;
	u32 unknown = 0, frame;
	char id[4];

	while ((opt = getopt(argc, argv, "d:t:w:l:")) != -1) {
		if (opt == 'd')
			preferred = optarg;
		else if (opt == 't')
			total = atoi(optarg);
		else if (opt == 'w')
			offer = atoi(optarg);
		else if (opt == 'l')
			table = optarg;
		else
			return 1;
	}
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	find_remote();
	if (table)
		return open_screen() ? 1 : teach(table);
	if (offer > 0)
		return open_screen() ? 1 : offer_menu(offer);
	if (optind >= argc || read_list(argv[optind]) || open_screen())
		return 1;
	if (total < 1 || total > 60)
		total = 5;
	if (preferred)
		preset = find_entry(preferred);
	if (preset >= 0)
		selected = preset;

	fill(0, 0, WIDTH, HEIGHT, 0);
	centered(&menu_active, 123, RECEIVER_NAME, ACTIVE);
	centered(&menu_hint, 634, "Arrows to select     OK to start     EXIT for the default",
		 RGB(150, 151, 149));
	draw_wheel(selected);
	shown = preset >= 0 ? total : -1;
	draw_timer(shown, total, "Starting");
	draw_other(NULL);
	show(picture);
	while (next_frame())
		;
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
			draw_timer(left, total, "Starting");
			show(picture);
			shown = left;
		}
		frame = next_frame();
		if (frame && FRAME_VALID(frame) && find_entry("teach") >= 0) {
			if (frame == unknown && now_ms() < unknown_until) {
				chosen = find_entry("teach");
				break;
			}
			unknown = frame;
			unknown_until = now_ms() + UNKNOWN_MS;
			draw_other("Unknown remote control: press the same key again to teach it");
			resume = unknown_until;
			deadline = resume + total * 1000;
			draw_timer(-1, total, NULL);
			shown = -1;
			show(picture);
		} else if (unknown && now_ms() >= unknown_until) {
			unknown = 0;
			draw_other(NULL);
			show(picture);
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
		draw_timer(-1, total, NULL);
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
