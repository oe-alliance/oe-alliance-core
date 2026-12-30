/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Plays a transport stream file through the DVB devices in the way Enigma2 plays a recording:
 * file -> dvr0 -> demux0 (video and audio PID) -> video0, audio0. No PCR: the file is read faster
 * than real time, the sound is the clock.
 * For boxes without a tuner driver and for tests without Enigma2. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <linux/dvb/audio.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/video.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef DMX_SET_SOURCE
#define DMX_SET_SOURCE _IOW('o', 49, int)
#endif
#define SOURCE_DVR0 16
#ifndef VIDEO_SET_STREAMTYPE /* missing in the headers of newer kernels */
#define VIDEO_SET_STREAMTYPE _IO('o', 36)
#endif

static volatile sig_atomic_t running = 1;
static void stop(int number) { (void)number; running = 0; }

struct stream { int video_pid, video_type, audio_pid, audio_type; };

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* PAT and the first PMT, one packet per section is enough for normal services */
static int find_streams(int file, struct stream *s)
{
	static unsigned char buffer[188 * 20000];
	ssize_t size = read(file, buffer, sizeof(buffer));
	int pmt = -1, i;
	const unsigned char *p;

	memset(s, 0xff, sizeof(*s));
	for (p = buffer; p + 188 <= buffer + size; p += 188) {
		int pid = (p[1] & 0x1f) << 8 | p[2], length, end;
		const unsigned char *t = p + 4;
		if (p[0] != 0x47) return -EPROTO;
		if (!(p[1] & 0x40) || !(p[3] & 0x10)) continue;
		if (p[3] & 0x20) t += t[0] + 1;
		if (t >= p + 180) continue;
		t += t[0] + 1;
		if (t >= p + 176) continue;
		length = (t[1] & 0x0f) << 8 | t[2];
		end = 3 + length - 4;
		if (t + end > p + 188) continue;
		if (pid == 0 && t[0] == 0) {
			for (i = 8; i + 4 <= end; i += 4)
				if (t[i] << 8 | t[i + 1]) { pmt = (t[i + 2] & 0x1f) << 8 | t[i + 3]; break; }
		} else if (pid == pmt && t[0] == 2) {
			for (i = 12 + ((t[10] & 0x0f) << 8 | t[11]); i + 5 <= end;) {
				int type = t[i], es = (t[i + 1] & 0x1f) << 8 | t[i + 2], info = (t[i + 3] & 0x0f) << 8 | t[i + 4], j;
				int video = type == 1 ? 6 : type == 2 ? 0 : type == 0x1b ? 1 : type == 0x24 ? 7 : -1;
				int audio = type == 3 || type == 4 ? 1 : type == 0x0f ? 8 : type == 0x11 ? 9 : type == 0x81 ? 0 : type == 0x82 ? 2 : type == 0x87 ? 0x22 : -1;
				for (j = i + 5; type == 6 && j + 2 <= i + 5 + info && j + 2 <= end; j += 2 + t[j + 1])
					audio = t[j] == 0x6a ? 0 : t[j] == 0x7a ? 0x22 : t[j] == 0x7b ? 2 : t[j] == 0x7c ? 9 : audio;
				if (video >= 0 && s->video_pid < 0) { s->video_pid = es; s->video_type = video; }
				if (audio >= 0 && s->audio_pid < 0) { s->audio_pid = es; s->audio_type = audio; }
				i += 5 + info;
			}
			return s->video_pid < 0 && s->audio_pid < 0 ? -ENOENT : 0;
		}
	}
	return -ENOENT;
}

static int check(int result, const char *what)
{
	if (result < 0) fprintf(stderr, "%s: %s\n", what, strerror(errno));
	return result;
}

static int filter(int pid, dmx_pes_type_t type)
{
	struct dmx_pes_filter_params pes;
	int source = SOURCE_DVR0, fd = check(open("/dev/dvb/adapter0/demux0", O_RDWR | O_CLOEXEC), "demux0");
	if (fd < 0) return fd;
	memset(&pes, 0, sizeof(pes));
	pes.pid = pid; pes.input = DMX_IN_FRONTEND; pes.output = DMX_OUT_DECODER; pes.pes_type = type;
	if (check(ioctl(fd, DMX_SET_SOURCE, &source), "DMX_SET_SOURCE") < 0 ||
	    check(ioctl(fd, DMX_SET_PES_FILTER, &pes), "DMX_SET_PES_FILTER") < 0 || check(ioctl(fd, DMX_START), "DMX_START") < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/* Until somebody opens the framebuffer the logo of the boot loader covers the video. */
static void clear_framebuffer(void)
{
	static unsigned char zero[65536];
	int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fb < 0) return;
	while (write(fb, zero, sizeof(zero)) > 0);
	/* stays open until the end, the picture would be covered again */
}

int main(int argc, char **argv)
{
	static unsigned char data[188 * 256];
	struct stream s;
	struct sigaction action;
	int seconds = argc > 2 ? atoi(argv[2]) : 0, file, dvr, video = -1, audio = -1, filters[2] = {-1, -1}, result, i, frames = 0, end = 0, idle = 0;
	size_t used = 0, sent = 0;
	uint64_t start, report, bytes = 0, first_video = 0, first_audio = 0, video_pts = 0, audio_pts = 0;

	if (argc < 2) { fprintf(stderr, "usage: %s FILE.ts [SECONDS]\n", argv[0]); return 2; }
	memset(&action, 0, sizeof(action)); action.sa_handler = stop;
	sigaction(SIGINT, &action, NULL); sigaction(SIGTERM, &action, NULL);
	file = check(open(argv[1], O_RDONLY | O_CLOEXEC), argv[1]);
	if (file < 0) return 1;
	result = find_streams(file, &s);
	if (result) { fprintf(stderr, "no streams found: %s\n", strerror(-result)); return 1; }
	printf("video pid %d type %d, audio pid %d type %d\n", s.video_pid, s.video_type, s.audio_pid, s.audio_type);
	lseek(file, 0, SEEK_SET);

	clear_framebuffer();
	dvr = check(open("/dev/dvb/adapter0/dvr0", O_WRONLY | O_NONBLOCK | O_CLOEXEC), "dvr0");
	if (dvr < 0) return 1;
	if (s.video_pid >= 0) {
		video = check(open("/dev/dvb/adapter0/video0", O_RDWR | O_NONBLOCK | O_CLOEXEC), "video0");
		if (video < 0 || (filters[0] = filter(s.video_pid, DMX_PES_VIDEO0)) < 0) return 1;
		check(ioctl(video, VIDEO_SELECT_SOURCE, VIDEO_SOURCE_DEMUX), "VIDEO_SELECT_SOURCE");
		check(ioctl(video, VIDEO_SET_STREAMTYPE, s.video_type), "VIDEO_SET_STREAMTYPE");
		check(ioctl(video, VIDEO_PLAY), "VIDEO_PLAY");
	}
	if (s.audio_pid >= 0) {
		audio = check(open("/dev/dvb/adapter0/audio0", O_RDWR | O_NONBLOCK | O_CLOEXEC), "audio0");
		if (audio < 0 || (filters[1] = filter(s.audio_pid, DMX_PES_AUDIO0)) < 0) return 1;
		check(ioctl(audio, AUDIO_SELECT_SOURCE, AUDIO_SOURCE_DEMUX), "AUDIO_SELECT_SOURCE");
		check(ioctl(audio, AUDIO_SET_BYPASS_MODE, s.audio_type), "AUDIO_SET_BYPASS_MODE");
		check(ioctl(audio, AUDIO_PLAY), "AUDIO_PLAY");
		/* attenuation, silent until somebody sets it */
		check(ioctl(audio, AUDIO_SET_MIXER, &(audio_mixer_t){0, 0}), "AUDIO_SET_MIXER");
	}
	if (video >= 0) check(ioctl(video, VIDEO_CONTINUE), "VIDEO_CONTINUE");
	if (audio >= 0) check(ioctl(audio, AUDIO_CONTINUE), "AUDIO_CONTINUE");

	start = report = now_ms();
	while (running && (!seconds || now_ms() - start < (uint64_t)seconds * 1000)) {
		struct pollfd wait = {dvr, POLLOUT, 0};
		if (sent == used && !end) {
			ssize_t n = read(file, data, sizeof(data));
			end = n <= 0;
			used = end ? 0 : n; sent = 0;
		}
		/* after the end of the file until the buffers are empty */
		poll(&wait, end ? 0 : 1, 100);
		if (!end && wait.revents & POLLOUT) {
			ssize_t n = write(dvr, data + sent, used - sent);
			if (n < 0 && errno != EAGAIN && errno != EINTR) { perror("write dvr0"); break; }
			if (n > 0) { sent += n; bytes += n; }
		}
		if (now_ms() - report >= 1000) {
			video_size_t size = {0, 0, 0};
			uint64_t old_video = video_pts, old_audio = audio_pts;
			report = now_ms();
			if (video >= 0) {
				ioctl(video, VIDEO_GET_PTS, &video_pts); ioctl(video, VIDEO_GET_SIZE, &size);
				if (!first_video) first_video = video_pts;
				frames += size.w > 0;
			}
			if (audio >= 0) { ioctl(audio, AUDIO_GET_PTS, &audio_pts); if (!first_audio) first_audio = audio_pts; }
			printf("%5.1f s  %6llu KiB  video %dx%d pts %.3f  audio pts %.3f\n", (report - start) / 1000.0,
				(unsigned long long)bytes / 1024, size.w, size.h, video_pts / 90000.0, audio_pts / 90000.0);
			fflush(stdout);
			idle = old_video == video_pts && old_audio == audio_pts ? idle + 1 : 0;
			if (end && idle >= 2) break;
		}
	}
	printf("%.1f s, played: video %.1f s, audio %.1f s\n", (now_ms() - start) / 1000.0, (video_pts - first_video) / 90000.0, (audio_pts - first_audio) / 90000.0);
	if (audio >= 0) ioctl(audio, AUDIO_STOP);
	if (video >= 0) ioctl(video, VIDEO_STOP, 0);
	for (i = 0; i < 2; i++) if (filters[i] >= 0) { ioctl(filters[i], DMX_STOP); close(filters[i]); }
	return (video < 0 || (frames && video_pts > first_video)) && (audio < 0 || audio_pts > first_audio) ? 0 : 1;
}
