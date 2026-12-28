/*
 * dreamvideod - video decoding service of the WeTek Play (Meson6) and the
 * WeTek Core (Meson8)
 *
 * The kernel offers the DVB video decoder of Enigma2 and dvbmediasink as
 * /dev/dvb/adapter0/video0 (dreamvideo). This service reads the transport
 * stream packets of the selected programme from it, or the PES of a player
 * the kernel wraps into them, takes the elementary stream out and writes it
 * with its time stamps to the hardware decoder (/dev/amstream_vbuf, for
 * HEVC the one of its own of the Meson8, /dev/amstream_hevc). The
 * pictures go straight from the decoder through the deinterlacer to the
 * screen; the kernel puts each one up when it is due by the DVB system time
 * clock.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <syslog.h>
#include <unistd.h>
#include <vector>

#include <linux/dvb/video.h>

#include "dreamvideo.h"
#include "esinfo.h"

#define TS_SIZE		188
#define DEVICE		"/dev/dvb/adapter0/video0"
#define DECODER		"/dev/amstream_vbuf"
#define DECODER_HEVC	"/dev/amstream_hevc"
/* the data in front of the first header, kept for the start of the decoder */
#define HOLD_MAX	(2 * 1024 * 1024)

/* include/linux/amlogic/amports/{amstream,vformat}.h of the vendor kernel */
#define AMSTREAM_IOC_VFORMAT	_IOW('S', 0x04, int)
#define AMSTREAM_IOC_SYSINFO	_IOW('S', 0x0a, int)
#define AMSTREAM_IOC_TSTAMP	_IOW('S', 0x0e, unsigned long)
#define AMSTREAM_IOC_VDECSTAT	_IOR('S', 0x0f, unsigned long)
#define AMSTREAM_IOC_PORT_INIT	_IO('S', 0x11)

enum {
	VFORMAT_MPEG12, VFORMAT_MPEG4, VFORMAT_H264, VFORMAT_MJPEG,
	VFORMAT_REAL, VFORMAT_JPEG, VFORMAT_VC1, VFORMAT_AVS, VFORMAT_YUV,
	VFORMAT_H264MVC, VFORMAT_H264_4K2K, VFORMAT_HEVC
};
enum {
	VIDEO_DEC_FORMAT_UNKNOW, VIDEO_DEC_FORMAT_MPEG4_3,
	VIDEO_DEC_FORMAT_MPEG4_4, VIDEO_DEC_FORMAT_MPEG4_5,
	VIDEO_DEC_FORMAT_H264, VIDEO_DEC_FORMAT_MJPEG, VIDEO_DEC_FORMAT_MP4,
	VIDEO_DEC_FORMAT_H263, VIDEO_DEC_FORMAT_REAL_8,
	VIDEO_DEC_FORMAT_REAL_9, VIDEO_DEC_FORMAT_WMV3, VIDEO_DEC_FORMAT_WVC1
};

struct dec_sysinfo {
	unsigned int format;
	unsigned int width;
	unsigned int height;
	unsigned int rate;	/* duration of a picture in 1/96000 s */
	unsigned int extra;
	unsigned int status;
	unsigned int ratio;
	void *param;
	unsigned long long ratio64;
};

struct vdec_status {
	unsigned int width;
	unsigned int height;
	unsigned int fps;
	unsigned int error_count;
	unsigned int status;
};

/* what AMSTREAM_IOC_VDECSTAT fills in */
struct am_io_param {
	int data;
	int len;
	union {
		struct vdec_status vstatus;
		/* room for a kernel whose union is larger */
		char room[64];
	};
};

/* VIDEO_SET_STREAMTYPE of Enigma2 and dvbmediasink */
enum {
	STREAMTYPE_MPEG2 = 0, STREAMTYPE_H264 = 1, STREAMTYPE_H263 = 2,
	STREAMTYPE_VC1 = 3, STREAMTYPE_MPEG4_PART2 = 4, STREAMTYPE_VC1_SM = 5,
	STREAMTYPE_MPEG1 = 6, STREAMTYPE_H265 = 7, STREAMTYPE_XVID = 10, STREAMTYPE_DIVX3 = 13,
	STREAMTYPE_DIVX4 = 14, STREAMTYPE_DIVX5 = 15, STREAMTYPE_AVS = 16,
	STREAMTYPE_H265_DREAM = 22,
};

static bool g_debug;
static volatile sig_atomic_t g_quit;

static void logMsg(int prio, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (g_debug) {
		va_list aq;
		va_copy(aq, ap);
		fputs("dreamvideod: ", stderr);
		vfprintf(stderr, fmt, aq);
		fputc('\n', stderr);
		va_end(aq);
	}
	vsyslog(prio, fmt, ap);
	va_end(ap);
}

#define LOG(...) logMsg(LOG_INFO, __VA_ARGS__)
#define DBG(...) do { if (g_debug) logMsg(LOG_DEBUG, __VA_ARGS__); } while (0)

static void writeFile(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	if (write(fd, value, strlen(value)) < 0)
		DBG("write %s: %m", path);
	close(fd);
}

static int64_t nowMs()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* the hardware decoder: an elementary stream in, the pictures go their way */
class Decoder
{
	int m_fd = -1;
	int m_format = -1;

public:
	~Decoder() { close(); }

	bool isOpen() const { return m_fd >= 0; }

	void close()
	{
		if (m_fd < 0)
			return;
		::close(m_fd);
		m_fd = -1;
	}

	bool open(int vformat, int format, const StreamInfo &info)
	{
		const char *device = vformat == VFORMAT_HEVC ? DECODER_HEVC : DECODER;
		close();
		/* the last user may still be on its way out */
		for (int i = 0; m_fd < 0 && i < 50; i++) {
			m_fd = ::open(device, O_WRONLY | O_CLOEXEC | O_NONBLOCK);
			if (m_fd >= 0 || errno != EBUSY)
				break;
			usleep(20000);
		}
		if (m_fd < 0) {
			LOG("open %s: %m", device);
			return false;
		}
		struct dec_sysinfo si = {};
		si.format = format;
		si.width = info.width;
		si.height = info.fields ? info.height / 2 : info.height;
		si.rate = info.rate ? 96000000ULL / (info.fields ? info.rate * 2 : info.rate) : 0;
		if (ioctl(m_fd, AMSTREAM_IOC_VFORMAT, vformat) < 0 ||
		    ioctl(m_fd, AMSTREAM_IOC_SYSINFO, &si) < 0 ||
		    ioctl(m_fd, AMSTREAM_IOC_PORT_INIT, 0) < 0) {
			LOG("decoder format %d: %m", vformat);
			close();
			return false;
		}
		m_format = vformat;
		return true;
	}

	/* the data written next starts at this time, 90 kHz */
	void setPts(int64_t pts)
	{
		unsigned long v = (uint32_t)pts;
		/* 0 means no time stamp to the decoders */
		if (ioctl(m_fd, AMSTREAM_IOC_TSTAMP, v ? v : 1) < 0)
			DBG("time stamp: %m");
	}

	/* bytes taken, 0 if there is no room now, -1 on an error */
	ssize_t write(const uint8_t *p, size_t n)
	{
		ssize_t r = ::write(m_fd, p, n);
		if (r < 0)
			return errno == EAGAIN || errno == EINTR ? 0 : -1;
		return r;
	}

	bool status(struct vdec_status &st)
	{
		struct am_io_param parm = {};
		if (ioctl(m_fd, AMSTREAM_IOC_VDECSTAT, &parm) < 0)
			return false;
		st = parm.vstatus;
		return true;
	}
};

class Service
{
	int m_fd;
	struct dreamvideo_state m_state = {};
	bool m_haveState = false;

	/* the codec of the player */
	EsScanner::Codec m_scan = EsScanner::NONE;
	int m_vformat = -1;
	int m_decFormat = 0;
	/* HEVC, and H.264 up to 3840x2160 */
	const bool m_meson8 = !access(DECODER_HEVC, F_OK);

	/* PES out of the packets */
	std::vector<uint8_t> m_header;
	bool m_inPes = false;
	bool m_inHeader = false;
	int m_cc = -1;
	unsigned int m_ccBreaks = 0;

	/* elementary stream on its way to the decoder */
	struct Mark {
		size_t pos;
		int64_t pts;
	};
	std::vector<uint8_t> m_es;
	std::vector<Mark> m_marks;
	size_t m_esPos = 0;
	size_t m_mark = 0;

	EsScanner m_scanner;
	Decoder m_decoder;
	StreamInfo m_info;
	bool m_infoSent = false;
	int64_t m_statusAt = 0;
	int64_t m_blockedSince = 0;
	uint64_t m_bytes = 0;
	int64_t m_reportAt = 0;

	void setCodec(unsigned int type)
	{
		m_scan = EsScanner::NONE;
		m_decFormat = VIDEO_DEC_FORMAT_UNKNOW;
		switch (type) {
		case STREAMTYPE_MPEG2:
		case STREAMTYPE_MPEG1:
			m_vformat = VFORMAT_MPEG12;
			m_scan = EsScanner::MPEG12;
			break;
		case STREAMTYPE_H264:
			m_vformat = VFORMAT_H264;
			m_decFormat = VIDEO_DEC_FORMAT_H264;
			m_scan = EsScanner::H264;
			break;
		case STREAMTYPE_MPEG4_PART2:
		case STREAMTYPE_XVID:
		case STREAMTYPE_DIVX4:
		case STREAMTYPE_DIVX5:
			m_vformat = VFORMAT_MPEG4;
			m_decFormat = VIDEO_DEC_FORMAT_MPEG4_5;
			break;
		case STREAMTYPE_DIVX3:
			m_vformat = VFORMAT_MPEG4;
			m_decFormat = VIDEO_DEC_FORMAT_MPEG4_3;
			break;
		case STREAMTYPE_H263:
			m_vformat = VFORMAT_MPEG4;
			m_decFormat = VIDEO_DEC_FORMAT_H263;
			break;
		case STREAMTYPE_VC1:
			m_vformat = VFORMAT_VC1;
			m_decFormat = VIDEO_DEC_FORMAT_WVC1;
			break;
		case STREAMTYPE_VC1_SM:
			m_vformat = VFORMAT_VC1;
			m_decFormat = VIDEO_DEC_FORMAT_WMV3;
			break;
		case STREAMTYPE_AVS:
			m_vformat = VFORMAT_AVS;
			break;
		case STREAMTYPE_H265:
		case STREAMTYPE_H265_DREAM:
			/* the Meson6 has no decoder for it */
			m_vformat = m_meson8 ? VFORMAT_HEVC : -1;
			m_scan = EsScanner::HEVC;
			break;
		default:
			/* VP8, VP9: neither has a decoder for them */
			m_vformat = -1;
			break;
		}
	}

	void sendInfo(const StreamInfo &i)
	{
		if (m_infoSent && i == m_info)
			return;
		m_info = i;
		m_infoSent = true;

		unsigned int dn = i.darNum, dd = i.darDen;
		if (!dn || !dd) {
			dn = i.width;
			dd = i.height;
		}
		struct dreamvideo_info di = {};
		di.width = i.width;
		di.height = i.height;
		di.aspect = dn * 9 < dd * 14 ? VIDEO_FORMAT_4_3 : VIDEO_FORMAT_16_9;
		di.aspect_num = dn;
		di.aspect_den = dd;
		di.frame_rate = i.rate;
		di.progressive = i.progressive;
		di.gamma = 0;
		if (ioctl(m_fd, DREAMVIDEO_SET_INFO, &di) < 0)
			LOG("stream info: %m");
		LOG("%ux%u%s %u.%03u fps, %u:%u", i.width, i.height,
		    i.progressive == 0 ? "i" : i.progressive == 1 ? "p" : "",
		    i.rate / 1000, i.rate % 1000, dn, dd);
	}

	void clearStream()
	{
		m_header.clear();
		m_inPes = false;
		m_inHeader = false;
		m_cc = -1;
		m_es.clear();
		m_marks.clear();
		m_esPos = 0;
		m_mark = 0;
		m_blockedSince = 0;
	}

	/* a new stream or a jump in it: the decoder starts again */
	void restart()
	{
		clearStream();
		m_decoder.close();
		m_scanner.reset(m_scan);
		m_infoSent = false;
	}

	void newState(const struct dreamvideo_state &st)
	{
		bool clear = !m_haveState || st.clear_seq != m_state.clear_seq;
		bool type = !m_haveState || st.stream_type != m_state.stream_type;

		DBG("state %u: play %u source %u type %u clear %u ff %d slow %d overflows %u",
		    st.seq, st.play_state, st.source, st.stream_type,
		    st.clear_seq, st.fast_forward, st.slow_motion, st.overflows);
		m_state = st;
		m_haveState = true;
		if (type)
			setCodec(st.stream_type);
		if (clear || type)
			restart();
	}

	void payload(const uint8_t *p, size_t n)
	{
		if (!n)
			return;
		m_scanner.feed(p, n);
		m_es.insert(m_es.end(), p, p + n);
	}

	/* the PES header is complete: its time stamp, then what follows it */
	void headerDone(size_t len)
	{
		const uint8_t *h = m_header.data();
		if (len >= 14 && h[7] & 0x80) {
			int64_t pts = (int64_t)(h[9] & 0x0e) << 29 | h[10] << 22 |
				(h[11] & 0xfe) << 14 | h[12] << 7 | h[13] >> 1;
			m_marks.push_back({ m_es.size(), pts });
		}
		m_inHeader = false;
		payload(h + len, m_header.size() - len);
		m_header.clear();
	}

	void packet(const uint8_t *ts)
	{
		if (ts[0] != 0x47 || !(ts[3] & 0x10))
			return;
		size_t off = 4;
		if (ts[3] & 0x20)
			off += 1 + ts[4];
		if (off >= TS_SIZE)
			return;
		int cc = ts[3] & 15;
		if (m_cc >= 0 && cc != ((m_cc + 1) & 15)) {
			if (cc == m_cc)
				return; /* sent twice */
			m_ccBreaks++;
		}
		m_cc = cc;
		const uint8_t *p = ts + off;
		size_t n = TS_SIZE - off;

		if (ts[1] & 0x40) {
			m_inPes = true;
			m_inHeader = true;
			m_header.clear();
		}
		if (!m_inPes)
			return;
		if (!m_inHeader) {
			payload(p, n);
			return;
		}
		m_header.insert(m_header.end(), p, p + n);
		if (m_header.size() < 9)
			return;
		const uint8_t *h = m_header.data();
		if (h[0] || h[1] || h[2] != 1) {
			m_inPes = false;
			m_inHeader = false;
			m_header.clear();
			return;
		}
		size_t len = 9 + h[8];
		if (m_header.size() >= len)
			headerDone(len);
	}

	/* the decoder needs to know what comes: start it with the header */
	bool startDecoder()
	{
		if (m_decoder.isOpen())
			return true;
		if (m_vformat < 0 || m_es.empty())
			return false;
		if (m_scan != EsScanner::NONE && !m_scanner.info().valid()) {
			/* no header yet: nothing of this can be shown */
			if (m_es.size() > HOLD_MAX) {
				m_es.clear();
				m_marks.clear();
			}
			return false;
		}
		const StreamInfo &i = m_scanner.info();
		int vformat = m_vformat;
		if (vformat == VFORMAT_H264 && (i.width > 1920 || i.height > 1088)) {
			if (!m_meson8)
				LOG("%ux%u is more than the decoder can do", i.width, i.height);
			else
				vformat = VFORMAT_H264_4K2K;
		}
		if (!m_decoder.open(vformat, m_decFormat, i))
			return false;
		LOG("decoder started, format %d, %ux%u, %u bits", vformat, i.width, i.height, i.depth);
		m_esPos = 0;
		m_mark = 0;
		m_bytes = 0;
		m_statusAt = nowMs() + 500;
		return true;
	}

	void reportStatus()
	{
		int64_t now = nowMs();
		if (m_decoder.isOpen() && now >= m_statusAt) {
			struct vdec_status st;
			m_statusAt = now + 1000;
			if (m_decoder.status(st) && !m_infoSent && st.width && st.height) {
				/* codecs whose header this service does not read */
				StreamInfo i;
				i.width = st.width;
				i.height = st.height;
				i.rate = st.fps * 1000;
				i.progressive = 1;
				sendInfo(i);
			}
		}
		if (g_debug && now >= m_reportAt) {
			struct dreamvideo_status st;
			struct vdec_status vs = {};
			m_reportAt = now + 2000;
			if (m_decoder.isOpen())
				m_decoder.status(vs);
			if (ioctl(m_fd, DREAMVIDEO_GET_STATUS, &st) == 0)
				DBG("shown %u late %u resyncs %u sync %u error %d us, decoder %ux%u %u fps errors %u status %x, waiting %zu, ccbreaks %u overflows %u",
				    st.shown, st.late, st.resyncs, st.sync, st.last_error_us,
				    vs.width, vs.height, vs.fps, vs.error_count, vs.status,
				    m_es.size() - m_esPos, m_ccBreaks, m_state.overflows);
		}
	}

public:
	explicit Service(int fd) : m_fd(fd) {}

	bool pending() const { return m_esPos < m_es.size() && m_decoder.isOpen(); }

	bool readState()
	{
		struct dreamvideo_state st;
		if (ioctl(m_fd, DREAMVIDEO_GET_STATE, &st) < 0) {
			LOG("state: %m");
			return false;
		}
		newState(st);
		return true;
	}

	void readData()
	{
		static uint8_t buf[TS_SIZE * 512];
		ssize_t n = read(m_fd, buf, sizeof(buf));
		if (n <= 0)
			return;
		if (m_vformat < 0)
			return;
		for (ssize_t i = 0; i + TS_SIZE <= n; i += TS_SIZE)
			packet(buf + i);
		if (m_scanner.changed())
			sendInfo(m_scanner.info());
	}

	/* to the decoder, as much as it takes */
	void push()
	{
		if (!startDecoder())
			return;
		while (m_esPos < m_es.size()) {
			while (m_mark < m_marks.size() && m_marks[m_mark].pos <= m_esPos) {
				if (m_marks[m_mark].pos == m_esPos)
					m_decoder.setPts(m_marks[m_mark].pts);
				m_mark++;
			}
			size_t end = m_mark < m_marks.size() ? m_marks[m_mark].pos : m_es.size();
			ssize_t n = m_decoder.write(m_es.data() + m_esPos, end - m_esPos);
			if (n < 0) {
				LOG("decoder: %m, restarting it");
				m_decoder.close();
				return;
			}
			if (!n) {
				if (!m_blockedSince)
					m_blockedSince = nowMs();
				break;
			}
			m_blockedSince = 0;
			m_esPos += n;
			m_bytes += n;
		}
		/* what is written goes, the marks move along */
		if (m_esPos == m_es.size() || m_esPos > 1024 * 1024) {
			m_es.erase(m_es.begin(), m_es.begin() + m_esPos);
			m_marks.erase(m_marks.begin(), m_marks.begin() + m_mark);
			for (auto &m : m_marks)
				m.pos -= m_esPos;
			m_esPos = 0;
			m_mark = 0;
		}
	}

	void tick() { reportStatus(); }
};

static void onSignal(int)
{
	g_quit = 1;
}

/* the way of the pictures and no clock but ours */
static void setupKernel()
{
	writeFile("/sys/class/vfm/map", "rm default");
	writeFile("/sys/class/vfm/map", "add default decoder deinterlace amvideo");
	writeFile("/sys/class/tsync/enable", "0");
	writeFile("/sys/class/tsync/vpause_flag", "0");
	writeFile("/sys/class/video/disable_video", "0");
}

int main(int argc, char **argv)
{
	for (int i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-d"))
			g_debug = true;

	openlog("dreamvideod", LOG_PID, LOG_DAEMON);
	struct sigaction sa = {};
	sa.sa_handler = onSignal;
	sigaction(SIGTERM, &sa, nullptr);
	sigaction(SIGINT, &sa, nullptr);

	int fd = open(DEVICE, O_RDWR | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0) {
		LOG("open " DEVICE ": %m");
		return 1;
	}
	if (ioctl(fd, DREAMVIDEO_SERVICE, 0) < 0) {
		LOG("service: %m");
		return 1;
	}
	setupKernel();

	Service service(fd);
	if (!service.readState())
		return 1;
	LOG("ready");

	while (!g_quit) {
		bool full = service.pending();
		struct pollfd p = { fd, (short)(POLLPRI | (full ? 0 : POLLIN)), 0 };
		/* the decoder has no poll: look again soon while it is full */
		int r = poll(&p, 1, full ? 10 : 500);
		if (r < 0 && errno != EINTR) {
			LOG("poll: %m");
			return 1;
		}
		if (p.revents & POLLPRI && !service.readState())
			return 1;
		if (p.revents & POLLIN)
			service.readData();
		service.push();
		service.tick();
	}

	LOG("ends");
	return 0;
}
