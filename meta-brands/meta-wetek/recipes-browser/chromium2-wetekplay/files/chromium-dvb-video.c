/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Hardware video for the HTML player of Chromium, on the DVB video device.
 *
 * Chromium hands over the compressed pictures (H.264, Annex B) with their
 * times and draws a transparent hole where the video goes. This library writes
 * them to /dev/dvb/adapter0/video0 as a player does. The pictures come on the
 * video plane below the browser by the system time clock of the box, which is
 * kept at the media time of Chromium, the time of its sound:
 *
 *  - the first picture starts the clock and is held until Chromium plays;
 *    after a seek that is the one at the new position, those from the key
 *    frame up to it go by as fast as the decoder is
 *  - what little the two clocks drift apart goes into the times of the
 *    pictures to come, a few ms at a time
 *  - a clock far ahead of the sound is stopped for the difference
 *  - one far behind it is let go, the next picture starts it again
 *
 * Enigma2 owns the decoder for live TV. Its HbbTV plugin listens on a socket:
 * it stops the service for a video and sees at the end of the connection that
 * the video is over, also when the browser is gone.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <linux/dvb/dmx.h>
#include <linux/dvb/video.h>

#include "chromium_bcm_media_bridge.h"

#define VIDEO_DEVICE	"/dev/dvb/adapter0/video0"
#define DEMUX_DEVICE	"/dev/dvb/adapter0/demux0"
#define WINDOW_PROC	"/proc/stb/vmpeg/0/dst_"
#define LOCK_FILE	"/tmp/chromium2-video.lock"
#define E2_SOCKET	"/tmp/chromium2-video.sock"

#ifndef DMX_GET_STC
struct dmx_stc {
	unsigned int num;
	unsigned int base;
	uint64_t stc;
};
#define DMX_GET_STC	_IOWR('o', 50, struct dmx_stc)
#endif
#define GET_FRAME_COUNT	_IOR('o', 58, uint64_t)

#define STREAMTYPE_H264	1

/* the times of a stream start here: pictures before the first one in the
 * stream come after it, and 0 is no time to the decoder
 */
#define BASE_US		10000000LL
#define PTS_MASK	((1LL << 33) - 1)

/* Enigma2 has to stop its service within this time */
#define E2_WAIT_MS	4000
/* no picture for this long after the first data: the decoder is stuck */
#define FIRST_PICTURE_MS 6000

/* Chromium knows the time of its sound this long after the start at the latest */
#define CLOCK_WAIT_MS	1000

/* the pictures ahead of the start of Chromium share the last ms before it, in
 * their order: all of them are due at once
 */
#define LEAD_SHIFT	8
#define START_NEAR	(3700 >> LEAD_SHIFT)

/* the pictures may be this far from the sound, 90 kHz */
#define AHEAD_MAX	(90 * 30)
#define BEHIND_MAX	(90 * 40)
/* a smaller difference: this much of it at once, less than a picture */
#define DRIFT_MIN	(90 * 2)
#define DRIFT_STEP	(90 * 5)
#define DRIFT_US	1000000
/* so many restarts of the clock have to help, or it is the decoder */
#define JUMPS_MAX	50
/* more than this is no difference between the two but a jump */
#define ERROR_MAX	(90000 * 8)

struct packet {
	struct packet *next;
	size_t size, done;
	int64_t pts;		/* 90 kHz, -1: none */
	uint8_t data[];
};

struct ChromiumBcmMediaSession {
	pthread_t thread;
	pthread_mutex_t lock;
	int wake;		/* eventfd */

	/* under lock */
	struct packet *head, **tail;
	bool quit;
	bool clear;		/* a seek: drop what the device has */
	bool playing;
	bool ready;		/* the first picture is on the screen */
	bool failed;
	int64_t play_since;	/* us */
	bool clock_valid;
	int64_t clock_media;	/* us */
	int64_t clock_wall;	/* us, CLOCK_MONOTONIC */
	bool base_valid;
	int64_t base;		/* us */
	int64_t shift;		/* 90 kHz, new pictures come earlier by this */
	bool start_valid;
	int64_t start;		/* us, Chromium starts here */

	/* the thread's own */
	struct packet *cur;	/* on its way to the device */
	int fd, demux, lock_fd, e2;
	bool held;
	uint64_t count0;
	int64_t first_data;
	int64_t checked;
	int64_t jumped;
	int64_t shifted;
	unsigned int jump_row;
	bool clock_stopped;
	unsigned int holds, jumps;
	char window[4][16];
};

static int g_debug = -1;

static int64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static void say(bool always, const char *fmt, ...)
{
	va_list ap;
	char line[256];
	int n;

	if (g_debug < 0)
		g_debug = getenv("CHROMIUM_DVB_VIDEO_DEBUG") != NULL ||
			access("/tmp/chromium2-video-debug", F_OK) == 0;
	if (!always && !g_debug)
		return;
	n = snprintf(line, sizeof(line), "[dvb-video] %lld.%03lld ",
		     (long long)(now_us() / 1000000),
		     (long long)(now_us() / 1000 % 1000));
	va_start(ap, fmt);
	vsnprintf(line + n, sizeof(line) - n, fmt, ap);
	va_end(ap);
	fprintf(stderr, "%s\n", line);
}

#define LOG(...) say(true, __VA_ARGS__)
#define DBG(...) say(false, __VA_ARGS__)

static void wake(ChromiumBcmMediaSession *s)
{
	uint64_t one = 1;

	if (write(s->wake, &one, sizeof(one)) < 0)
		return;
}

/*
 * Waits for a call from Chromium, at most ms. False if Enigma2 wants the
 * decoder back: the user leaves the page or changes the channel.
 */
static bool nap(ChromiumBcmMediaSession *s, int ms)
{
	struct pollfd p[2] = { { s->wake, POLLIN, 0 }, { s->e2, POLLIN, 0 } };
	char buf[16];
	uint64_t n;

	if (poll(p, 2, ms) <= 0)
		return true;
	if (p[0].revents && read(s->wake, &n, sizeof(n)) < 0)
		n = 0;
	if (p[1].revents) {
		ssize_t r = read(s->e2, buf, sizeof(buf));

		if (r >= 4 && !memcmp(buf, "stop", 4)) {
			DBG("Enigma2 takes the decoder back");
			return false;
		}
		if (!r || (r < 0 && errno != EAGAIN && errno != EINTR)) {
			/* Enigma2 has gone, not the video */
			close(s->e2);
			s->e2 = -1;
		}
	}
	return true;
}

static bool wants_quit(ChromiumBcmMediaSession *s)
{
	bool quit;

	pthread_mutex_lock(&s->lock);
	quit = s->quit;
	pthread_mutex_unlock(&s->lock);
	return quit;
}

/* under lock */
static void drop_packets(ChromiumBcmMediaSession *s)
{
	struct packet *p;

	while ((p = s->head)) {
		s->head = p->next;
		free(p);
	}
	s->tail = &s->head;
}

/* 0: Enigma2 has let the decoder go or is not there to ask */
static int ask_enigma2(ChromiumBcmMediaSession *s)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	int64_t until = now_us() + E2_WAIT_MS * 1000LL;
	char answer[8];

	s->e2 = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (s->e2 < 0)
		return 0;
	strcpy(a.sun_path, E2_SOCKET);
	if (connect(s->e2, (struct sockaddr *)&a, sizeof(a)) < 0 ||
	    send(s->e2, "video\n", 6, MSG_NOSIGNAL) != 6) {
		DBG("no Enigma2 to ask: %s", strerror(errno));
		close(s->e2);
		s->e2 = -1;
		return 0;
	}
	while (now_us() < until && !wants_quit(s)) {
		struct pollfd p = { s->e2, POLLIN, 0 };

		if (poll(&p, 1, 50) <= 0)
			continue;
		if (read(s->e2, answer, sizeof(answer)) >= 2 &&
		    !memcmp(answer, "ok", 2)) {
			DBG("Enigma2 has let the decoder go");
			return 0;
		}
		break;
	}
	LOG("Enigma2 keeps the decoder");
	return -1;
}

static void window_file(int i, char *path, size_t size)
{
	static const char *const names[] = { "left", "top", "width", "height" };

	snprintf(path, size, WINDOW_PROC "%s", names[i]);
}

/* the browser places the window while it plays; put it back afterwards */
static void save_window(ChromiumBcmMediaSession *s)
{
	char path[64];
	int i;

	for (i = 0; i < 4; i++) {
		FILE *f;

		s->window[i][0] = 0;
		window_file(i, path, sizeof(path));
		f = fopen(path, "r");
		if (!f)
			continue;
		if (!fgets(s->window[i], sizeof(s->window[i]), f))
			s->window[i][0] = 0;
		fclose(f);
	}
}

static void restore_window(ChromiumBcmMediaSession *s)
{
	char path[64];
	FILE *f;
	int i;

	for (i = 0; i < 4; i++) {
		if (!s->window[i][0])
			continue;
		window_file(i, path, sizeof(path));
		f = fopen(path, "w");
		if (!f)
			continue;
		fputs(s->window[i], f);
		fclose(f);
	}
	f = fopen(WINDOW_PROC "apply", "w");
	if (f) {
		fputs("1", f);
		fclose(f);
	}
}

static uint64_t frame_count(ChromiumBcmMediaSession *s)
{
	uint64_t n = 0;

	if (ioctl(s->fd, GET_FRAME_COUNT, &n) < 0)
		return 0;
	return n;
}

/* the next picture is the first one again */
static void start_over(ChromiumBcmMediaSession *s)
{
	ioctl(s->fd, VIDEO_PLAY);
	ioctl(s->fd, VIDEO_CLEAR_BUFFER);
	s->held = false;
	s->count0 = frame_count(s);
	s->first_data = 0;
	s->jumped = 0;
	s->jump_row = 0;
	s->shifted = 0;
	s->clock_stopped = false;
}

static bool screen_pts(ChromiumBcmMediaSession *s, int64_t *pts)
{
	uint64_t v;

	if (ioctl(s->fd, VIDEO_GET_PTS, &v) < 0)
		return false;
	*pts = v;
	return true;
}

/* a - b of two times with 33 bits */
static int64_t pts_diff(int64_t a, int64_t b)
{
	int64_t d = (a - b) & PTS_MASK;

	return d > PTS_MASK / 2 ? d - (PTS_MASK + 1) : d;
}

/*
 * The picture Chromium starts with is on the screen. Those ahead of it have
 * times just below its own, see pts_of().
 */
static bool start_reached(ChromiumBcmMediaSession *s)
{
	int64_t start, pts;
	bool valid;

	if (frame_count(s) == s->count0)
		return false;
	pthread_mutex_lock(&s->lock);
	valid = s->start_valid && s->base_valid;
	start = (s->start - s->base) * 9 / 100;
	pthread_mutex_unlock(&s->lock);
	if (!valid || !screen_pts(s, &pts))
		return true;
	return pts_diff(pts, start & PTS_MASK) >= -START_NEAR;
}

static bool open_device(ChromiumBcmMediaSession *s)
{
	int i;

	s->lock_fd = open(LOCK_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	for (i = 0; s->lock_fd >= 0; i++) {
		if (!flock(s->lock_fd, LOCK_EX | LOCK_NB))
			break;
		if (i == 40 || wants_quit(s)) {
			LOG("another video has the decoder");
			return false;
		}
		usleep(50000);
	}
	if (ask_enigma2(s) || wants_quit(s))
		return false;

	s->fd = open(VIDEO_DEVICE, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (s->fd < 0) {
		LOG("open " VIDEO_DEVICE ": %s", strerror(errno));
		return false;
	}
	s->demux = open(DEMUX_DEVICE, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	save_window(s);
	if (ioctl(s->fd, VIDEO_SELECT_SOURCE, VIDEO_SOURCE_MEMORY) < 0 ||
	    ioctl(s->fd, VIDEO_SET_STREAMTYPE, STREAMTYPE_H264) < 0) {
		LOG("player on " VIDEO_DEVICE ": %s", strerror(errno));
		return false;
	}
	start_over(s);
	return true;
}

static void close_device(ChromiumBcmMediaSession *s)
{
	if (s->fd >= 0) {
		/* without a picture: the browser fills its hole again */
		ioctl(s->fd, VIDEO_STOP, 1);
		ioctl(s->fd, VIDEO_SELECT_SOURCE, VIDEO_SOURCE_DEMUX);
		restore_window(s);
		close(s->fd);
	}
	if (s->demux >= 0)
		close(s->demux);
	if (s->lock_fd >= 0)
		close(s->lock_fd);
	if (s->e2 >= 0)
		close(s->e2);
	s->fd = s->demux = s->lock_fd = s->e2 = -1;
}

static bool read_stc(ChromiumBcmMediaSession *s, int64_t *stc)
{
	struct dmx_stc d = { 0 };

	if (s->demux < 0 || ioctl(s->demux, DMX_GET_STC, &d) < 0)
		return false;
	*stc = d.stc / (d.base ? d.base : 1);
	return true;
}

/* the device takes what fits; false on an error */
static bool feed(ChromiumBcmMediaSession *s, bool *full)
{
	struct packet *p;
	bool stop;
	ssize_t n;

	*full = false;
	for (;;) {
		pthread_mutex_lock(&s->lock);
		stop = s->clear || s->quit;
		if (!stop && !s->cur && s->head) {
			s->cur = s->head;
			s->head = s->cur->next;
			if (!s->head)
				s->tail = &s->head;
		}
		pthread_mutex_unlock(&s->lock);
		p = s->cur;
		if (stop || !p)
			return true;
		n = write(s->fd, p->data + p->done, p->size - p->done);
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR) {
				*full = true;
				return true;
			}
			LOG("write: %s", strerror(errno));
			return false;
		}
		if (!s->first_data)
			s->first_data = now_us();
		p->done += n;
		if (p->done < p->size) {
			*full = true;
			return true;
		}
		free(p);
		s->cur = NULL;
	}
}

static void hold(ChromiumBcmMediaSession *s, bool on)
{
	if (s->held == on)
		return;
	ioctl(s->fd, on ? VIDEO_FREEZE : VIDEO_CONTINUE);
	s->held = on;
}

/*
 * Keeps the clock of the pictures at the time of the sound. Returns after
 * how many ms to look again.
 */
static int regulate(ChromiumBcmMediaSession *s)
{
	bool playing, valid;
	int64_t media, wall, base, since, now, stc, want, err, shift;

	pthread_mutex_lock(&s->lock);
	playing = s->playing;
	valid = s->clock_valid && s->base_valid;
	media = s->clock_media;
	wall = s->clock_wall;
	base = s->base;
	since = s->play_since;
	shift = s->shift;
	pthread_mutex_unlock(&s->lock);

	if (!playing) {
		hold(s, true);
		return 500;
	}
	now = now_us();
	/* the time of the sound comes with the first of it */
	if (!valid && s->held && now - since < CLOCK_WAIT_MS * 1000LL)
		return 10;
	if (s->clock_stopped && s->held && valid) {
		/* the next picture starts the clock */
		want = (media + (now - wall) - base) * 9 / 100;
		if (screen_pts(s, &stc)) {
			err = pts_diff(stc, want & PTS_MASK);
			if (err > 90 * 2 && err < ERROR_MAX)
				return err / 90 > 100 ? 100 : (int)(err / 90);
			DBG("goes on, %lld us from the sound",
			    (long long)(err * 100 / 9));
		}
		s->clock_stopped = false;
		s->checked = now;
		hold(s, false);
		return 100;
	}
	if (!valid || !read_stc(s, &stc)) {
		hold(s, false);
		return 100;
	}
	want = (media + (now - wall) - base) * 9 / 100;
	err = pts_diff(stc, want & PTS_MASK);
	/* where the pictures are, not the clock */
	err += shift;

	if (s->held) {
		if (err > 90 * 2 && err < ERROR_MAX)
			return err / 90 > 100 ? 100 : (int)(err / 90);
		DBG("clock runs, %lld us from the sound", (long long)(err * 100 / 9));
		hold(s, false);
		s->checked = now;
		return 100;
	}
	if (now - s->checked >= 10000000) {
		s->checked = now;
		DBG("%lld us from the sound, clock %lld us, %u holds %u jumps, %llu pictures",
		    (long long)(err * 100 / 9),
		    (long long)((err - shift) * 100 / 9), s->holds, s->jumps,
		    (unsigned long long)(frame_count(s) - s->count0));
	}
	if (err > AHEAD_MAX && err < ERROR_MAX) {
		s->holds++;
		DBG("clock %lld us ahead", (long long)(err * 100 / 9));
		hold(s, true);
		return err / 90 > 100 ? 100 : (int)(err / 90);
	}
	if (err > -BEHIND_MAX)
		s->jump_row = 0;
	if (err < -BEHIND_MAX && err > -ERROR_MAX &&
	    s->jump_row < JUMPS_MAX && now - s->jumped > 15000) {
		/* stops the clock without a loss of data, the next picture
		 * starts it at its own time
		 */
		s->jumps++;
		s->jump_row++;
		s->jumped = now;
		if (s->jumps % 25 == 1)
			DBG("clock %lld us behind", (long long)(err * 100 / 9));
		ioctl(s->fd, VIDEO_SELECT_SOURCE, VIDEO_SOURCE_MEMORY);
		return 5;
	}
	if ((err > DRIFT_MIN || err < -DRIFT_MIN) && err > -ERROR_MAX &&
	    err < ERROR_MAX && now - s->shifted > DRIFT_US) {
		if (err > DRIFT_STEP)
			err = DRIFT_STEP;
		else if (err < -DRIFT_STEP)
			err = -DRIFT_STEP;
		s->shifted = now;
		pthread_mutex_lock(&s->lock);
		if (!s->clear)
			s->shift -= err;
		pthread_mutex_unlock(&s->lock);
	}
	return 250;
}

static void *session_thread(void *arg)
{
	ChromiumBcmMediaSession *s = arg;
	bool ok, full, ready = false;
	int wait;

	pthread_setname_np(pthread_self(), "dvb-video");
	ok = open_device(s);
	while (ok) {
		bool quit, clear;

		pthread_mutex_lock(&s->lock);
		quit = s->quit;
		clear = s->clear;
		if (clear) {
			s->clear = false;
			s->ready = false;
			ready = false;
		}
		pthread_mutex_unlock(&s->lock);
		if (quit)
			break;
		if (clear) {
			free(s->cur);
			s->cur = NULL;
			start_over(s);
		}

		if (!feed(s, &full)) {
			ok = false;
			break;
		}
		if (!ready) {
			int64_t now = now_us();

			if (start_reached(s)) {
				int64_t stc, pts;

				ready = true;
				hold(s, true);
				/* it ran on while the pictures before went by */
				if (screen_pts(s, &pts) && read_stc(s, &stc) &&
				    pts_diff(stc, pts) > AHEAD_MAX) {
					ioctl(s->fd, VIDEO_SELECT_SOURCE,
					      VIDEO_SOURCE_MEMORY);
					s->clock_stopped = true;
				}
				DBG("first picture after %lld ms",
				    (long long)(now - s->first_data) / 1000);
				pthread_mutex_lock(&s->lock);
				s->ready = !s->clear;
				pthread_mutex_unlock(&s->lock);
				s->checked = now;
				continue;
			}
			if (s->first_data &&
			    now - s->first_data > FIRST_PICTURE_MS * 1000LL) {
				/* let Chromium go on, the picture may come */
				LOG("no picture yet");
				ready = true;
				pthread_mutex_lock(&s->lock);
				s->ready = true;
				pthread_mutex_unlock(&s->lock);
				continue;
			}
			ok = nap(s, s->first_data ? 4 : 200);
			continue;
		}
		wait = regulate(s);
		if (full && wait > 20)
			wait = 20;
		ok = nap(s, wait);
	}
	if (s->fd >= 0)
		DBG("%llu pictures shown", (unsigned long long)
		    (frame_count(s) - s->count0));
	close_device(s);
	if (!ok && !wants_quit(s)) {
		pthread_mutex_lock(&s->lock);
		s->failed = true;
		pthread_mutex_unlock(&s->lock);
	}
	DBG("end, %u holds %u jumps, %lld us of drift", s->holds, s->jumps,
	    (long long)(s->shift * 100 / 9));
	return NULL;
}

/* PES with the time of the picture, as players write it */
static struct packet *make_packet(const uint8_t *data, size_t size, int64_t pts)
{
	struct packet *p = malloc(sizeof(*p) + 14 + size);
	uint8_t *h;
	size_t n = 0;

	if (!p)
		return NULL;
	h = p->data;
	h[n++] = 0;
	h[n++] = 0;
	h[n++] = 1;
	h[n++] = 0xe0;
	h[n++] = 0;
	h[n++] = 0;
	h[n++] = 0x80;
	if (pts >= 0) {
		h[n++] = 0x80;
		h[n++] = 5;
		h[n++] = 0x21 | ((pts >> 29) & 0x0e);
		h[n++] = pts >> 22;
		h[n++] = 0x01 | ((pts >> 14) & 0xfe);
		h[n++] = pts >> 7;
		h[n++] = 0x01 | ((pts << 1) & 0xfe);
	} else {
		h[n++] = 0;
		h[n++] = 0;
	}
	memcpy(h + n, data, size);
	p->next = NULL;
	p->size = n + size;
	p->done = 0;
	p->pts = pts;
	return p;
}

static void queue(ChromiumBcmMediaSession *s, struct packet *p)
{
	*s->tail = p;
	s->tail = &p->next;
}

static ChromiumBcmMediaResult create_session(
	const ChromiumBcmMediaVideoConfig *c, ChromiumBcmMediaSession **out)
{
	ChromiumBcmMediaSession *s;

	if (!c || !out)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	*out = NULL;
	if (c->codec != CHROMIUM_BCM_MEDIA_CODEC_H264 || c->encrypted ||
	    c->coded_width > 1920 || c->coded_height > 1088)
		return CHROMIUM_BCM_MEDIA_UNSUPPORTED;
	s = calloc(1, sizeof(*s));
	if (!s)
		return CHROMIUM_BCM_MEDIA_ERROR;
	s->fd = s->demux = s->lock_fd = s->e2 = -1;
	s->tail = &s->head;
	pthread_mutex_init(&s->lock, NULL);
	s->wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (s->wake < 0 || pthread_create(&s->thread, NULL, session_thread, s)) {
		if (s->wake >= 0)
			close(s->wake);
		free(s);
		return CHROMIUM_BCM_MEDIA_ERROR;
	}
	DBG("video %ux%u", c->coded_width, c->coded_height);
	*out = s;
	return CHROMIUM_BCM_MEDIA_OK;
}

/* under lock: the time of a picture for the device, 90 kHz */
static int64_t pts_of(ChromiumBcmMediaSession *s, int64_t us)
{
	int64_t pts = (us - s->base) * 9 / 100;
	int64_t start = (s->start - s->base) * 9 / 100;

	if (s->start_valid && pts < start)
		return start - ((start - pts) >> LEAD_SHIFT);
	return pts - s->shift;
}

static ChromiumBcmMediaResult push_packet(ChromiumBcmMediaSession *s,
					  const ChromiumBcmMediaPacket *in)
{
	struct packet *p;
	int64_t pts = -1;
	bool failed;

	if (!s || !in || !in->data || !in->data_size)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	failed = s->failed;
	if (in->pts_microseconds != INT64_MIN) {
		if (!s->base_valid) {
			s->base = in->pts_microseconds - BASE_US;
			s->base_valid = true;
			s->shift = 0;
		}
		pts = pts_of(s, in->pts_microseconds) & PTS_MASK;
	}
	pthread_mutex_unlock(&s->lock);
	if (failed)
		return CHROMIUM_BCM_MEDIA_ERROR;
	p = make_packet(in->data, in->data_size, pts);
	if (!p)
		return CHROMIUM_BCM_MEDIA_ERROR;
	pthread_mutex_lock(&s->lock);
	queue(s, p);
	pthread_mutex_unlock(&s->lock);
	wake(s);
	return CHROMIUM_BCM_MEDIA_OK;
}

/* the end of the stream: the decoder gives its last pictures out */
static ChromiumBcmMediaResult flush_session(ChromiumBcmMediaSession *s)
{
	uint8_t end[4096] = { 0, 0, 0, 1, 0x0a, 0, 0, 0, 1, 0x0b,
			      0, 0, 0, 1, 0x0c };
	struct packet *p;

	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	memset(end + 15, 0xff, sizeof(end) - 16);
	end[sizeof(end) - 1] = 0x80;
	p = make_packet(end, sizeof(end), -1);
	if (!p)
		return CHROMIUM_BCM_MEDIA_ERROR;
	pthread_mutex_lock(&s->lock);
	queue(s, p);
	pthread_mutex_unlock(&s->lock);
	wake(s);
	return CHROMIUM_BCM_MEDIA_OK;
}

/* a seek: what is queued goes, the thread clears the device */
static ChromiumBcmMediaResult reset_session(ChromiumBcmMediaSession *s)
{
	bool failed;

	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	failed = s->failed;
	drop_packets(s);
	s->clear = true;
	s->ready = false;
	s->clock_valid = false;
	s->base_valid = false;
	s->start_valid = false;
	pthread_mutex_unlock(&s->lock);
	wake(s);
	return failed ? CHROMIUM_BCM_MEDIA_ERROR : CHROMIUM_BCM_MEDIA_OK;
}

static ChromiumBcmMediaResult set_rect(ChromiumBcmMediaSession *s, int32_t x,
				       int32_t y, uint32_t w, uint32_t h)
{
	/* the compositor of the browser places the window itself */
	return CHROMIUM_BCM_MEDIA_OK;
}

static void destroy_session(ChromiumBcmMediaSession *s)
{
	if (!s)
		return;
	pthread_mutex_lock(&s->lock);
	s->quit = true;
	pthread_mutex_unlock(&s->lock);
	wake(s);
	pthread_join(s->thread, NULL);
	free(s->cur);
	drop_packets(s);
	close(s->wake);
	pthread_mutex_destroy(&s->lock);
	free(s);
}

static ChromiumBcmMediaResult set_playing(ChromiumBcmMediaSession *s,
					  uint32_t playing)
{
	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	if (playing && !s->playing)
		s->play_since = now_us();
	s->playing = playing != 0;
	if (!playing)
		s->clock_valid = false;
	pthread_mutex_unlock(&s->lock);
	wake(s);
	DBG(playing ? "plays" : "pauses");
	return CHROMIUM_BCM_MEDIA_OK;
}

static int32_t session_ready(ChromiumBcmMediaSession *s)
{
	int32_t r;

	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	r = s->failed ? CHROMIUM_BCM_MEDIA_ERROR : s->ready;
	pthread_mutex_unlock(&s->lock);
	return r;
}

static ChromiumBcmMediaResult set_clock(ChromiumBcmMediaSession *s,
					int64_t media_us, int64_t wall_us)
{
	bool first;

	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	first = !s->clock_valid;
	s->clock_media = media_us;
	s->clock_wall = wall_us;
	s->clock_valid = true;
	pthread_mutex_unlock(&s->lock);
	if (first)
		wake(s);
	return CHROMIUM_BCM_MEDIA_OK;
}

static ChromiumBcmMediaResult set_start(ChromiumBcmMediaSession *s,
					int64_t media_us)
{
	if (!s)
		return CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT;
	pthread_mutex_lock(&s->lock);
	s->start = media_us;
	s->start_valid = true;
	pthread_mutex_unlock(&s->lock);
	DBG("starts at %lld ms", (long long)media_us / 1000);
	return CHROMIUM_BCM_MEDIA_OK;
}

static const ChromiumBcmMediaApi api = {
	.struct_size = sizeof(api),
	.abi_version = CHROMIUM_BCM_MEDIA_ABI_VERSION,
	.capabilities = CHROMIUM_BCM_MEDIA_CAP_H264 |
			CHROMIUM_BCM_MEDIA_CAP_SEAMLESS_H264_RECONFIG,
	.create_video_session = create_session,
	.push_video_packet = push_packet,
	.flush_video_session = flush_session,
	.reset_video_session = reset_session,
	.set_video_rect = set_rect,
	.destroy_video_session = destroy_session,
	.set_video_playing = set_playing,
	.is_video_ready = session_ready,
	.set_video_clock = set_clock,
	.set_video_start = set_start,
};

CHROMIUM_BCM_MEDIA_EXPORT const ChromiumBcmMediaApi *
ChromiumBcmMediaGetApi(uint32_t version)
{
	if (version != CHROMIUM_BCM_MEDIA_ABI_VERSION ||
	    access(VIDEO_DEVICE, R_OK | W_OK))
		return NULL;
	return &api;
}
