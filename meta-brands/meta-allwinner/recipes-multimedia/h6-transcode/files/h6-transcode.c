/*
 * h6-transcode - transcoding worker of the Enigma2 stream server on the
 * Allwinner H6 and H616
 *
 * Usage: h6-transcode <service reference> h264 <width> <height>
 *                     <frames per 1000 s> <bits per second>
 *
 * Same contract as gtx-transcode: the worker takes the plain stream of the
 * service from the stream server (http://127.0.0.1:8001/<sref>) and writes
 * an MPEG transport stream with H.264 and AAC to stdout. Messages go to
 * stderr. Enigma2 holds the other end of stdin; end of file there ends the
 * worker, and with it the raw stream and its tuner.
 *
 * The work is done by a private ffmpeg: the Cedrus decoder (V4L2 request
 * API), the deinterlacer of the SoC for interlaced pictures and the Cedrus
 * encoder (V4L2 M2M), whose input stage scales. The pictures go from one
 * to the next as DMA-BUFs, the processor copies none of them.
 *
 * Services with pictures above 1080p are not transcoded. The video engine
 * of the H6 takes about 21 ms to decode a UHD picture and about as long to
 * encode from one: decoding 50 UHD pictures a second leaves it no time to
 * encode, and the decoder buffers do not fit into the memory of a box with
 * 1 GB beside those of the TV picture. The H616 has not been measured yet
 * and keeps the limit. The decoder refuses such pictures, and the worker
 * ends at its message, before it has taken much memory.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef H6_TRANSCODE_FFMPEG
#define H6_TRANSCODE_FFMPEG "/usr/libexec/h6-transcode/ffmpeg"
#endif

#define LOG(fmt, ...) fprintf(stderr, "h6-transcode: " fmt "\n", ##__VA_ARGS__)

/* the largest picture taken: 1920 x 1088 */
#define MAX_PIXELS "2088960"
/* the message of libavutil when a picture is larger than that */
#define TOO_LARGE "exceeds specified max pixel count"

static int sigpipe_fds[2] = { -1, -1 };

static char errline[1024];
static size_t errlen;

static void on_signal(int sig)
{
	int saved = errno;
	unsigned char c = (unsigned char)sig;

	if (write(sigpipe_fds[1], &c, 1) < 0) {
		/* the pipe is full: a signal is pending anyway */
	}
	errno = saved;
}

static long number(const char *s, long min, long max)
{
	char *end;
	long v;

	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end || v < min || v > max)
		return -1;
	return v;
}

/* percent-encode all but unreserved characters and ':' */
static char *escape_ref(const char *ref)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t len = strlen(ref);
	char *out = malloc(len * 3 + 1), *p = out;

	if (!out)
		return NULL;
	for (; *ref; ref++) {
		unsigned char c = (unsigned char)*ref;

		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || strchr(":-._~", c)) {
			*p++ = (char)c;
		} else {
			*p++ = '%';
			*p++ = hex[c >> 4];
			*p++ = hex[c & 15];
		}
	}
	*p = 0;
	return out;
}

static void set_cloexec(int fd)
{
	fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
}

static void write_all(int fd, const char *buf, size_t len)
{
	while (len) {
		ssize_t n = write(fd, buf, len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return;
		buf += n;
		len -= (size_t)n;
	}
}

/* 1 when the line is the message that a picture is too large */
static int too_large(const char *line)
{
	const char *p = strstr(line, "Picture size ");
	static int told;
	unsigned int w, h;

	if (!p || !strstr(p, TOO_LARGE) ||
	    sscanf(p, "Picture size %ux%u", &w, &h) != 2)
		return 0;
	if (!told++)
		LOG("the pictures of the service are %ux%u: only services up "
		    "to 1080p are transcoded", w, h);
	return 1;
}

/*
 * Pass the messages of ffmpeg on to Enigma2 and watch them. Returns -1 at
 * the end of them, 1 when ffmpeg refused the size of the picture and 0
 * otherwise.
 */
static int pass_messages(int fd)
{
	char buf[512];
	ssize_t n, i;

	n = read(fd, buf, sizeof(buf));
	if (n < 0)
		return errno == EINTR ? 0 : -1;
	if (!n)
		return -1;
	write_all(STDERR_FILENO, buf, (size_t)n);

	for (i = 0; i < n; i++) {
		if (buf[i] != '\n' && errlen < sizeof(errline) - 1) {
			errline[errlen++] = buf[i];
			continue;
		}
		errline[errlen] = 0;
		errlen = 0;
		if (too_large(errline))
			return 1;
	}
	return 0;
}

static int wait_child(pid_t pid, int timeout_ms, int *status)
{
	struct timespec ts = { 0, 20 * 1000 * 1000 };
	int waited;

	for (waited = 0; waited <= timeout_ms; waited += 20) {
		pid_t r = waitpid(pid, status, WNOHANG);

		if (r == pid || (r < 0 && errno == ECHILD))
			return 1;
		nanosleep(&ts, NULL);
	}
	return 0;
}

int main(int argc, char **argv)
{
	char url[PATH_MAX], vf[256], fps[32], gop[24], bps[24], ow[8], oh[8];
	long width, height, rate, bitrate;
	int status = 0, devnull, fd, ret, refused = 0;
	int errpipe[2];
	struct sigaction sa;
	char *ref;
	pid_t pid;

	if (argc != 7 || strncmp(argv[1], "1:", 2) || strcmp(argv[2], "h264")) {
		LOG("usage: %s <1:...> h264 <width> <height> <fps*1000> <bit/s>",
		    argv[0]);
		return 2;
	}
	width = number(argv[3], 64, 1920);
	height = number(argv[4], 64, 1080);
	rate = number(argv[5], 1000, 60000);
	bitrate = number(argv[6], 64000, 20000000);
	if (width < 0 || height < 0 || rate < 0 || bitrate < 0 ||
	    (width & 1) || (height & 1)) {
		LOG("bad arguments");
		return 2;
	}

	ref = escape_ref(argv[1]);
	if (!ref)
		return 1;
	snprintf(url, sizeof(url), "http://127.0.0.1:8001/%s", ref);
	free(ref);

	snprintf(fps, sizeof(fps), "%ld/1000", rate);
	/* an IDR picture with SPS and PPS every two seconds */
	snprintf(gop, sizeof(gop), "%ld", (rate * 2 + 999) / 1000);
	snprintf(bps, sizeof(bps), "%ld", bitrate);
	/*
	 * Interlaced pictures go through the deinterlacer, a picture
	 * per field. The encoder scales the picture to the size asked for; the
	 * display aspect ratio of the service stays, as the pixel aspect ratio
	 * in the stream.
	 */
	snprintf(vf, sizeof(vf), "deinterlace_v4l2m2m=deint=interlaced,fps=%s",
		 fps);
	snprintf(ow, sizeof(ow), "%ld", width);
	snprintf(oh, sizeof(oh), "%ld", height);

	const char *args[] = {
		H6_TRANSCODE_FFMPEG,
		"-nostdin", "-hide_banner", "-nostats", "-loglevel", "warning",
		"-probesize", "2000000", "-analyzeduration", "2000000",
		"-fflags", "+discardcorrupt+genpts",
		"-max_pixels", MAX_PIXELS,
		"-hwaccel", "v4l2request", "-hwaccel_output_format", "drm_prime",
		"-i", url,
		"-map", "0:v:0", "-map", "0:a:0?",
		"-vf", vf,
		"-c:v", "h264_v4l2m2m", "-out_width", ow, "-out_height", oh,
		"-b:v", bps, "-g", gop,
		"-qmin", "10", "-qmax", "45",
		"-c:a", "aac", "-b:a", "128k", "-ac", "2", "-ar", "48000",
		"-max_muxing_queue_size", "1024",
		"-f", "mpegts", "-muxdelay", "0.1", "pipe:1",
		NULL
	};

	if (pipe(sigpipe_fds) < 0 || pipe(errpipe) < 0)
		return 1;
	set_cloexec(sigpipe_fds[0]);
	set_cloexec(sigpipe_fds[1]);
	fcntl(sigpipe_fds[1], F_SETFL, O_NONBLOCK);
	set_cloexec(errpipe[0]);
	set_cloexec(errpipe[1]);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
	sigaction(SIGCHLD, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	devnull = open("/dev/null", O_RDWR | O_CLOEXEC);
	if (devnull < 0)
		return 1;

	/*
	 * Enigma2 shields itself from the OOM killer and its children inherit
	 * that. When memory runs out, end the transcode, not the TV picture.
	 * ffmpeg inherits the value.
	 */
	fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		if (write(fd, "800", 3) != 3)
			LOG("oom_score_adj: %s", strerror(errno));
		close(fd);
	}

	pid = fork();
	if (pid < 0) {
		LOG("fork: %s", strerror(errno));
		return 1;
	}
	if (!pid) {
		/*
		 * stdin of ffmpeg is /dev/null, stdout carries the stream and
		 * the messages go through the worker
		 */
		signal(SIGPIPE, SIG_DFL);
		dup2(devnull, STDIN_FILENO);
		dup2(errpipe[1], STDERR_FILENO);
		execv(args[0], (char **)args);
		LOG("%s: %s", args[0], strerror(errno));
		_exit(127);
	}
	close(errpipe[1]);

	/* only ffmpeg holds the stream: its end is the end of the stream */
	dup2(devnull, STDOUT_FILENO);

	for (;;) {
		struct pollfd pfd[3] = {
			{ .fd = STDIN_FILENO, .events = POLLIN },
			{ .fd = sigpipe_fds[0], .events = POLLIN },
			{ .fd = errpipe[0], .events = POLLIN },
		};
		unsigned char sig;
		char buf[256];

		ret = poll(pfd, errpipe[0] < 0 ? 2 : 3, -1);
		if (ret < 0 && errno == EINTR)
			continue;
		if (ret < 0)
			break;

		if (errpipe[0] >= 0 &&
		    (pfd[2].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) {
			ret = pass_messages(errpipe[0]);
			if (ret > 0) {
				refused = 1;
				break;
			}
			if (ret < 0) {
				close(errpipe[0]);
				errpipe[0] = -1;
			}
		}
		if (pfd[1].revents & POLLIN) {
			if (read(sigpipe_fds[0], &sig, 1) == 1 && sig != SIGCHLD)
				break;
			if (waitpid(pid, &status, WNOHANG) == pid)
				goto done;
		}
		if (pfd[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
			ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));

			if (n <= 0 && !(n < 0 && errno == EINTR))
				break;
		}
	}

	/* Enigma2 has let go of the stream, or the service is too large */
	kill(pid, SIGTERM);
	if (!wait_child(pid, 3000, &status)) {
		LOG("ffmpeg does not stop, killing it");
		kill(pid, SIGKILL);
		waitpid(pid, &status, 0);
	}
	while (errpipe[0] >= 0 && pass_messages(errpipe[0]) >= 0)
		;
	return refused;

done:
	/* the last messages of ffmpeg */
	while (errpipe[0] >= 0 && pass_messages(errpipe[0]) >= 0)
		;
	if (WIFEXITED(status)) {
		if (WEXITSTATUS(status))
			LOG("ffmpeg exited with status %d", WEXITSTATUS(status));
		return WEXITSTATUS(status);
	}
	if (WIFSIGNALED(status))
		LOG("ffmpeg died of signal %d", WTERMSIG(status));
	return 1;
}
