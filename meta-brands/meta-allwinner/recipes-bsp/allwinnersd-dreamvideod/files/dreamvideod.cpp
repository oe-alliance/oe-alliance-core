/*
 * dreamvideod - video decoding service for the allwinnersd image
 *
 * The kernel offers the video decoder of the DVB API as
 * /dev/dvb/adapter0/video0 (sun4i-dreamvideo): Enigma2 and dvbmediasink
 * drive it like any video decoder, the demux filters deliver the transport
 * stream there and players write PES. This service reads the stream,
 * decodes it with the stateless V4L2 decoders of the SoC (Cedrus, Hantro,
 * through the v4l2-request hwaccel of FFmpeg) and queues each picture back
 * to the kernel as dma-bufs with its PTS. The kernel puts it on the video
 * layer at the vsync it is due at by the DVB system time clock, which also
 * paces the audio output (lip sync). The service also reports size,
 * aspect, frame rate and scan type, which the player gets as video events.
 *
 * Codecs no V4L2 decoder of the SoC offers (on the H6 MPEG-1, MPEG-4 Part
 * 2: Xvid, DivX, Sorenson Spark, VC-1, and VP9 without the Hantro module)
 * go through the software decoder of FFmpeg; the service copies each
 * picture to a contiguous dma-buf as NV12 and queues it the same way.
 *
 * A copy of the dreamvideod of the WeTek Play2 (meta-wetek): the AVS
 * decoder and the deinterlacer of Amlogic find no device here and stay
 * off. Interlaced pictures go through the deinterlacer of the H6
 * (sun50i-di) instead.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <syslog.h>
#include <unistd.h>
#include <vector>

#include <drm_fourcc.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/dvb/video.h>
#include <linux/videodev2.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

#include "dreamvideo.h"

#define TS_SIZE 188
#define NOPTS AV_NOPTS_VALUE
#define PTS_MASK ((1LL << 33) - 1)

/*
 * Pictures in the kernel, the two on the screen included. The H.264
 * decoder of amvdec addresses 32 CAPTURE buffers, and FFmpeg holds the
 * DPB, the reorder delay and the requests in flight besides. Without a
 * hard limit (waitRoom) bursts of small pictures took all 32: FFmpeg then
 * drops a picture and the ones that refer to it, which shows as grey
 * blocks or a picture that stops.
 */
static size_t MAX_INFLIGHT = 8;

/*
 * Catching up, 0: off. A decoder slower than the stream (VP9 in 4K at 50 or
 * 60 pictures a second on the Hantro G2) put the pictures up later and
 * later. At 5 s the late picture restarted the clock of the file, which
 * paces the audio as well: the sound broke off for seconds while the
 * picture went on. While the pictures go up more than this late, VP8 and
 * VP9 decode key frames only and the other codecs drop the pictures no
 * other one refers to. At 0.5 s the picture of such a stream stood still
 * most of the time (key frames 5 s apart); at 2 s it runs for seconds and
 * jumps to the next key frame, below the 5 s of the restart.
 */
static int g_catchUpUs = 2000000;

/*
 * Pictures wider than 4096 (HEVC on the A523): the engine makes 19 to 22 of
 * them a second, a stream has 24. More than WIDE_LATE_US late, one picture no
 * other one refers to is left out, then none for the next WIDE_GAP pictures:
 * what it brings shows only some pictures later, and dropping until then
 * cost four times as many as needed. More than WIDE_VERY_LATE_US late, all of
 * them are left out.
 */
static const int WIDE_LATE_US = 40000;
static const int WIDE_VERY_LATE_US = 300000;
static const unsigned int WIDE_GAP = 3;

/*
 * Decoder threads on the hardware path, DREAMVIDEOD_HWTHREADS. With one the
 * decoder waited for each picture before it parsed the next one, and the
 * G2 stood idle meanwhile: 4K VP9 went from 39 to 47 pictures a second
 * with two. Three gain nothing and hold more 4K buffers than CMA has.
 */
static int g_hwThreads = 2;

/* the stream types of VIDEO_SET_STREAMTYPE (Enigma2, dvbmediasink) */
enum {
	STREAMTYPE_MPEG2 = 0,
	STREAMTYPE_H264 = 1,
	STREAMTYPE_VC1 = 3,
	STREAMTYPE_MPEG4_PART2 = 4,
	STREAMTYPE_VC1_SM = 5,
	STREAMTYPE_MPEG1 = 6,
	STREAMTYPE_H265 = 7,
	/* dvbmediasink: Xvid, DivX 4 and DivX 5/6; 4 also for 3ivx and
	 * Sorenson Spark (FLV), which flv2mpeg4 turns into MPEG-4 */
	STREAMTYPE_XVID = 10,
	STREAMTYPE_DIVX4 = 14,
	STREAMTYPE_DIVX5 = 15,
	/* dvbmediasink: pictures behind a BCMV header; 8 and 9 in its
	 * default table (this build), 20 and 23 in the Dreambox one */
	STREAMTYPE_VP8 = 8,
	STREAMTYPE_VP9 = 9,
	/* Enigma2: AVS and AVS+ (stream type 0x42) */
	STREAMTYPE_AVS = 16,
	STREAMTYPE_VP8_DREAM = 20,
	STREAMTYPE_H265_DREAM = 22,
	STREAMTYPE_VP9_DREAM = 23,
};

static bool g_debug;
/* DREAMVIDEOD_DUMP=<file>: write the 100th picture there as raw NV12 */
static const char *g_dumpPath;
/* DREAMVIDEOD_ESDUMP: every byte given to the AVS decoder, for debugging */
static FILE *g_esDump;
static volatile sig_atomic_t g_quit;
/* marks the fields of the H6 deinterlacer, NV12 pictures (AVFrame.opaque) */
static char g_fieldMark;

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

/* av_err2str() is a C compound literal */
static std::string avErr(int err)
{
	char buf[AV_ERROR_MAX_STRING_SIZE];
	av_strerror(err, buf, sizeof(buf));
	return buf;
}

static AVCodecID streamCodec(unsigned int type)
{
	switch (type) {
	case STREAMTYPE_MPEG2:
		return AV_CODEC_ID_MPEG2VIDEO;
	case STREAMTYPE_MPEG1:
		return AV_CODEC_ID_MPEG1VIDEO;
	case STREAMTYPE_H264:
		return AV_CODEC_ID_H264;
	case STREAMTYPE_H265:
	case STREAMTYPE_H265_DREAM:
		return AV_CODEC_ID_HEVC;
	case STREAMTYPE_VC1:
	case STREAMTYPE_VC1_SM:
		return AV_CODEC_ID_VC1;
	case STREAMTYPE_VP8:
	case STREAMTYPE_VP8_DREAM:
		return AV_CODEC_ID_VP8;
	case STREAMTYPE_VP9:
	case STREAMTYPE_VP9_DREAM:
		return AV_CODEC_ID_VP9;
	case STREAMTYPE_MPEG4_PART2:
	case STREAMTYPE_XVID:
	case STREAMTYPE_DIVX4:
	case STREAMTYPE_DIVX5:
		return AV_CODEC_ID_MPEG4;
	case STREAMTYPE_AVS:
		return AV_CODEC_ID_CAVS;
	default:
		return AV_CODEC_ID_NONE;
	}
}

/*
 * The codecs of the stateless V4L2 decoders, from the OUTPUT formats of
 * the video devices: on the H6 Cedrus takes MPEG-2, H.264, HEVC and VP8,
 * the Hantro G2 VP9.
 */
static std::set<AVCodecID> hardwareCodecs()
{
	std::set<AVCodecID> codecs;
	for (int i = 0; i < 64; i++) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/video%d", i);
		int fd = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		for (uint32_t type : {V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE,
				      V4L2_BUF_TYPE_VIDEO_OUTPUT}) {
			struct v4l2_fmtdesc d = {};
			d.type = type;
			for (d.index = 0; ioctl(fd, VIDIOC_ENUM_FMT, &d) == 0; d.index++) {
				switch (d.pixelformat) {
				case V4L2_PIX_FMT_MPEG2_SLICE:
					codecs.insert(AV_CODEC_ID_MPEG2VIDEO);
					break;
				case V4L2_PIX_FMT_H264_SLICE:
					codecs.insert(AV_CODEC_ID_H264);
					break;
				case V4L2_PIX_FMT_HEVC_SLICE:
					codecs.insert(AV_CODEC_ID_HEVC);
					break;
				case V4L2_PIX_FMT_VP8_FRAME:
					codecs.insert(AV_CODEC_ID_VP8);
					break;
				case V4L2_PIX_FMT_VP9_FRAME:
					codecs.insert(AV_CODEC_ID_VP9);
					break;
				}
			}
		}
		::close(fd);
	}
	return codecs;
}

/*
 * codecs without a decoder in the SoC. The devices are read again while a
 * codec is missing: the boot logo asked before the Hantro module was in,
 * and VP9 went to the software decoder until the service restarted.
 */
static bool softwareCodec(AVCodecID codec)
{
	static std::set<AVCodecID> hw;
	if (!hw.count(codec))
		hw = hardwareCodecs();
	return !hw.count(codec);
}

/* codecs whose pictures come behind a BCMV header, without start codes
 * for a parser */
static bool bcmvCodec(AVCodecID codec)
{
	return codec == AV_CODEC_ID_VP8 || codec == AV_CODEC_ID_VP9;
}

/* a VP8 or VP9 picture that refers to no other: a key frame */
static bool keyFrame(AVCodecID codec, const uint8_t *p, int size)
{
	if (size < 1)
		return false;
	/* VP8 frame tag: bit 0 clear for a key frame */
	if (codec == AV_CODEC_ID_VP8)
		return !(p[0] & 1);
	/*
	 * VP9 uncompressed header, from the top bit: frame_marker (2),
	 * profile_low_bit, profile_high_bit, in profile 3 a reserved bit,
	 * show_existing_frame, frame_type (0: key frame). A superframe
	 * starts with the header of its first frame.
	 */
	uint8_t b = p[0];
	if ((b >> 6) != 2)
		return false;
	int profile = ((b >> 5) & 1) | (((b >> 4) & 1) << 1);
	int bit = profile == 3 ? 2 : 3;
	return !((b >> bit) & 1) && !((b >> (bit - 1)) & 1);
}

/* the type of the first slice of an H.265 access unit, -1: no slice */
static int hevcSliceType(const uint8_t *p, int size)
{
	for (int i = 0; i + 3 < size; i++) {
		if (p[i] || p[i + 1] || p[i + 2] != 1)
			continue;
		int type = (p[i + 3] >> 1) & 0x3f;
		if (type < 32)
			return type;
		i += 3;
	}
	return -1;
}

/*
 * Pictures of the software decoder as NV12 in contiguous buffers of the
 * CMA heap, which the video layer can scan out. Each goes out as a
 * DRM_PRIME frame like those of the hardware decoder; the reference of
 * the kernel (Device) gives the buffer back to the pool.
 */
class SoftwarePool
{
	struct Buffer {
		int fd = -1;
		uint8_t *map = nullptr;
		size_t size = 0;
		bool busy = false;
		/* the pool went away while the kernel still held it */
		bool orphan = false;
		AVDRMFrameDescriptor desc = {};

		~Buffer()
		{
			if (map)
				munmap(map, size);
			if (fd >= 0)
				::close(fd);
		}
	};

	static const size_t MAX_BUFFERS = 16;

	int m_heap = -1;
	int m_width = 0, m_height = 0;
	std::vector<Buffer *> m_bufs;

	static void release(void *opaque, uint8_t *)
	{
		Buffer *b = static_cast<Buffer *>(opaque);
		if (b->orphan)
			delete b;
		else
			b->busy = false;
	}

	void drop()
	{
		for (Buffer *b : m_bufs) {
			if (b->busy)
				b->orphan = true;
			else
				delete b;
		}
		m_bufs.clear();
	}

	Buffer *allocate(size_t size)
	{
		if (m_heap < 0) {
			m_heap = ::open("/dev/dma_heap/default_cma_region", O_RDONLY | O_CLOEXEC);
			if (m_heap < 0) {
				LOG("no CMA heap for decoded pictures: %m");
				return nullptr;
			}
		}
		struct dma_heap_allocation_data alloc = {};
		alloc.len = size;
		alloc.fd_flags = O_RDWR | O_CLOEXEC;
		if (ioctl(m_heap, DMA_HEAP_IOCTL_ALLOC, &alloc) < 0) {
			LOG("picture buffer of %zu bytes: %m", size);
			return nullptr;
		}
		Buffer *b = new Buffer;
		b->fd = alloc.fd;
		b->size = size;
		void *map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
		if (map == MAP_FAILED) {
			LOG("mmap of a picture buffer: %m");
			delete b;
			return nullptr;
		}
		b->map = static_cast<uint8_t *>(map);
		return b;
	}

public:
	~SoftwarePool()
	{
		drop();
		if (m_heap >= 0)
			::close(m_heap);
	}

	/* @src as a DRM_PRIME frame with the timing of @src; nullptr if no
	 * buffer is free */
	AVFrame *convert(const AVFrame *src)
	{
		/* VP9 profile 2: 10 bit, the video layer shows 8 */
		bool deep = src->format == AV_PIX_FMT_YUV420P10LE;
		if (!deep && src->format != AV_PIX_FMT_YUV420P && src->format != AV_PIX_FMT_YUVJ420P) {
			DBG("software picture format %s not supported",
			    av_get_pix_fmt_name((AVPixelFormat)src->format));
			return nullptr;
		}
		int w = src->width & ~1, h = src->height & ~1;
		if (w <= 0 || h <= 0)
			return nullptr;
		if (w != m_width || h != m_height) {
			drop();
			m_width = w;
			m_height = h;
		}
		/* the canvas of the video layer takes 64 byte lines */
		uint32_t pitch = FFALIGN(w, 64);
		size_t lumaSize = (size_t)pitch * h;
		Buffer *b = nullptr;
		for (Buffer *c : m_bufs)
			if (!c->busy) {
				b = c;
				break;
			}
		if (!b) {
			if (m_bufs.size() >= MAX_BUFFERS)
				return nullptr;
			b = allocate(lumaSize + lumaSize / 2);
			if (!b)
				return nullptr;
			m_bufs.push_back(b);
		}

		struct dma_buf_sync sync = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE };
		ioctl(b->fd, DMA_BUF_IOCTL_SYNC, &sync);
		uint8_t *uv = b->map + lumaSize;
		if (deep) {
			for (int y = 0; y < h; y++) {
				const uint16_t *l = reinterpret_cast<const uint16_t *>(src->data[0] + (ptrdiff_t)y * src->linesize[0]);
				uint8_t *d = b->map + (size_t)y * pitch;
				for (int x = 0; x < w; x++)
					d[x] = l[x] >> 2;
			}
			for (int y = 0; y < h / 2; y++) {
				const uint16_t *u = reinterpret_cast<const uint16_t *>(src->data[1] + (ptrdiff_t)y * src->linesize[1]);
				const uint16_t *v = reinterpret_cast<const uint16_t *>(src->data[2] + (ptrdiff_t)y * src->linesize[2]);
				uint8_t *d = uv + (size_t)y * pitch;
				for (int x = 0; x < w / 2; x++) {
					d[2 * x] = u[x] >> 2;
					d[2 * x + 1] = v[x] >> 2;
				}
			}
		} else {
			for (int y = 0; y < h; y++)
				memcpy(b->map + (size_t)y * pitch, src->data[0] + (ptrdiff_t)y * src->linesize[0], w);
			for (int y = 0; y < h / 2; y++) {
				const uint8_t *u = src->data[1] + (ptrdiff_t)y * src->linesize[1];
				const uint8_t *v = src->data[2] + (ptrdiff_t)y * src->linesize[2];
				uint8_t *d = uv + (size_t)y * pitch;
				for (int x = 0; x < w / 2; x++) {
					d[2 * x] = u[x];
					d[2 * x + 1] = v[x];
				}
			}
		}
		sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;
		ioctl(b->fd, DMA_BUF_IOCTL_SYNC, &sync);

		AVDRMFrameDescriptor &d = b->desc;
		d = {};
		d.nb_objects = 1;
		d.objects[0].fd = b->fd;
		d.objects[0].size = b->size;
		d.nb_layers = 1;
		d.layers[0].format = DRM_FORMAT_NV12;
		d.layers[0].nb_planes = 2;
		d.layers[0].planes[0] = { 0, 0, (ptrdiff_t)pitch };
		d.layers[0].planes[1] = { 0, (ptrdiff_t)lumaSize, (ptrdiff_t)pitch };

		AVFrame *out = av_frame_alloc();
		if (!out)
			return nullptr;
		out->buf[0] = av_buffer_create(reinterpret_cast<uint8_t *>(&d), sizeof(d),
					       release, b, 0);
		if (!out->buf[0]) {
			av_frame_free(&out);
			return nullptr;
		}
		b->busy = true;
		av_frame_copy_props(out, src);
		out->format = AV_PIX_FMT_DRM_PRIME;
		out->width = w;
		out->height = h;
		out->data[0] = reinterpret_cast<uint8_t *>(&d);
		return out;
	}
};

/* the kernel side: pictures queued and handed back */
class Device
{
	int m_fd;
	uint64_t m_nextCookie = 1;
	bool m_modifierLogged = false;
	bool m_afbcLogged = false;
	unsigned int m_dumpCount = 0;
	std::map<uint64_t, AVFrame *> m_frames;
	/* of them deinterlaced fields: two make one picture of the limit */
	size_t m_fields = 0;

	/* YUYV from the meson deinterlacer, marked NV12 from the H6 one */
	static bool isField(const AVFrame *f)
	{
		if (f->opaque == &g_fieldMark)
			return true;
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(f->data[0]);
		return desc && desc->nb_layers >= 1 &&
		       desc->layers[0].format == DRM_FORMAT_YUYV;
	}

public:
	explicit Device(int fd) : m_fd(fd) {}

	~Device()
	{
		for (auto &f : m_frames)
			av_frame_free(&f.second);
	}

	int fd() const { return m_fd; }
	size_t inflight() const
	{
		return m_frames.size() - m_fields + (m_fields + 1) / 2;
	}

	/* pictures the kernel is done with */
	void reclaim()
	{
		uint64_t cookie;
		while (ioctl(m_fd, DREAMVIDEO_DEQUEUE, &cookie) == 0) {
			auto it = m_frames.find(cookie);
			if (it == m_frames.end())
				continue;
			if (isField(it->second))
				m_fields--;
			av_frame_free(&it->second);
			m_frames.erase(it);
		}
	}

	/*
	 * One read can carry several pictures: hold the decoder until the
	 * kernel gave pictures back, for at most two seconds and not past a
	 * change of the state (a pause shows nothing new)
	 */
	void waitRoom()
	{
		for (int i = 0; i < 100 && inflight() >= MAX_INFLIGHT && !g_quit; i++) {
			struct pollfd p = {m_fd, POLLOUT | POLLPRI, 0};
			int ret = poll(&p, 1, 20);
			if (ret > 0 && (p.revents & POLLPRI))
				break;
			reclaim();
		}
	}

	bool queue(const AVFrame *frame, int64_t pts, uint32_t duration,
		   uint32_t clearSeq)
	{
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(frame->data[0]);
		/* YUYV: a field from the deinterlacer, one packed plane */
		bool packed = desc && desc->nb_layers >= 1 &&
			      desc->layers[0].format == DRM_FORMAT_YUYV;
		/*
		 * AFBC (H616): Cedrus writes H.265 and VP9 so, the AFBC
		 * decoder of the video layer reads it; one buffer of header
		 * and body. Saves the memory traffic 4K at 50 Hz needs.
		 */
		bool afbc = false;
#ifdef DREAMVIDEO_FRAME_AFBC
		afbc = desc && desc->nb_layers >= 1 && desc->layers[0].nb_planes >= 1 &&
		       (desc->layers[0].format == DRM_FORMAT_YUV420_8BIT ||
			desc->layers[0].format == DRM_FORMAT_YUV420_10BIT) &&
		       desc->objects[desc->layers[0].planes[0].object_index].format_modifier ==
			       DRM_FORMAT_MOD_ARM_AFBC(AFBC_FORMAT_MOD_BLOCK_SIZE_16x16 |
						       AFBC_FORMAT_MOD_SPARSE |
						       AFBC_FORMAT_MOD_SPLIT);
#endif
		int planes = packed || afbc ? 1 : 2;
		if (!desc || desc->nb_layers < 1 || desc->layers[0].nb_planes < planes) {
			DBG("picture without its planes");
			return false;
		}
		const AVDRMLayerDescriptor &layer = desc->layers[0];
		/* P010: what Cedrus writes for 10-bit H.265 */
		if (!packed && !afbc && layer.format != DRM_FORMAT_NV12 &&
		    layer.format != DRM_FORMAT_NV21 &&
		    layer.format != DRM_FORMAT_P010) {
			DBG("picture format %08x not supported", layer.format);
			return false;
		}
		if (afbc && !m_afbcLogged) {
			LOG("AFBC pictures, %d bit", layer.format == DRM_FORMAT_YUV420_10BIT ? 10 : 8);
			m_afbcLogged = true;
		}
		/* the video layer scans out linear pictures only, not the
		 * tiled ones Cedrus can also write */
		uint64_t modifier = desc->objects[layer.planes[0].object_index].format_modifier;
		if (!afbc && modifier != DRM_FORMAT_MOD_LINEAR && modifier != DRM_FORMAT_MOD_INVALID) {
			if (!m_modifierLogged)
				LOG("picture modifier %016llx not supported",
				    (unsigned long long)modifier);
			m_modifierLogged = true;
			return false;
		}

		dreamvideo_frame q = {};
		q.cookie = m_nextCookie++;
		q.pts = pts == NOPTS ? DREAMVIDEO_NO_PTS : (uint64_t)(pts & PTS_MASK);
		q.duration = duration;
		q.fourcc = layer.format;
		/* hwaccel frames keep the left and top crop, the right and
		 * bottom one is cut off the size */
		q.width = frame->width & ~1;
		q.height = frame->height & ~1;
		q.fd[1] = -1;
		for (int i = 0; i < planes; i++) {
			const AVDRMPlaneDescriptor &p = layer.planes[i];
			q.offset[i] = p.offset;
			q.pitch[i] = p.pitch;
			q.fd[i] = desc->objects[p.object_index].fd;
		}
		if (!packed && !afbc &&
		    layer.planes[1].object_index == layer.planes[0].object_index)
			q.fd[1] = -1;
#ifdef DREAMVIDEO_FRAME_AFBC
		if (afbc)
			q.flags |= DREAMVIDEO_FRAME_AFBC;
#endif
		if (frame->crop_left || frame->crop_top) {
			q.crop_left = frame->crop_left & ~1;
			q.crop_top = frame->crop_top & ~1;
			q.crop_width = (q.width - q.crop_left) & ~1;
			q.crop_height = (q.height - q.crop_top) & ~1;
		}
		if ((frame->flags & AV_FRAME_FLAG_INTERLACED) && !afbc) {
			q.flags |= DREAMVIDEO_FRAME_INTERLACED;
			if (frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST)
				q.flags |= DREAMVIDEO_FRAME_TOP_FIRST;
		}
#ifdef DREAMVIDEO_FRAME_MATRIX_MASK
		/* the YCbCr matrix the stream signals; the kernel goes by the
		 * size without one (BT.601 for SD, BT.709 above) */
		switch (frame->colorspace) {
		case AVCOL_SPC_BT2020_NCL:
		case AVCOL_SPC_BT2020_CL:
			q.flags |= DREAMVIDEO_FRAME_MATRIX_BT2020;
			break;
		case AVCOL_SPC_BT709:
			q.flags |= DREAMVIDEO_FRAME_MATRIX_BT709;
			break;
		case AVCOL_SPC_BT470BG:
		case AVCOL_SPC_SMPTE170M:
			q.flags |= DREAMVIDEO_FRAME_MATRIX_BT601;
			break;
		default:
			break;
		}
		if (frame->color_range == AVCOL_RANGE_JPEG)
			q.flags |= DREAMVIDEO_FRAME_FULL_RANGE;
#endif
		q.clear_seq = clearSeq;

		if (g_dumpPath && !afbc && ++m_dumpCount == 100)
			dump(q);

		AVFrame *ref = av_frame_clone(frame);
		if (!ref)
			return false;
		if (ioctl(m_fd, DREAMVIDEO_QUEUE, &q) < 0) {
			DBG("DREAMVIDEO_QUEUE: %m");
			av_frame_free(&ref);
			return false;
		}
		m_frames[q.cookie] = ref;
		if (isField(ref))
			m_fields++;
		return true;
	}

	/* the planes as the decoder wrote them, for debugging */
	void dump(const dreamvideo_frame &q)
	{
		FILE *out = fopen(g_dumpPath, "wb");
		if (!out)
			return;
		int planes = q.fourcc == DRM_FORMAT_YUYV ? 1 : 2;
		for (int i = 0; i < planes; i++) {
			int fd = q.fd[i] < 0 ? q.fd[0] : q.fd[i];
			off_t size = lseek(fd, 0, SEEK_END);
			void *map = mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, 0);
			if (map == MAP_FAILED) {
				logMsg(LOG_ERR, "dump: mmap: %m");
				break;
			}
			struct dma_buf_sync sync = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
			ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
			size_t len = (size_t)q.pitch[i] * (i ? q.height / 2 : q.height);
			if (q.offset[i] + len <= (size_t)size)
				fwrite((const char *)map + q.offset[i], 1, len, out);
			sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
			ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
			munmap(map, size);
		}
		fclose(out);
		logMsg(LOG_INFO, "dump: %ux%u pitch %u/%u offset %u/%u to %s",
		       q.width, q.height, q.pitch[0], q.pitch[1],
		       q.offset[0], q.offset[1], g_dumpPath);
	}

	void flush(bool blank)
	{
		ioctl(m_fd, DREAMVIDEO_FLUSH, blank ? 1 : 0);
		reclaim();
	}

	void setInfo(const dreamvideo_info &info)
	{
		if (ioctl(m_fd, DREAMVIDEO_SET_INFO, &info) < 0)
			DBG("DREAMVIDEO_SET_INFO: %m");
	}
};

#ifndef V4L2_PIX_FMT_AVS
#define V4L2_PIX_FMT_AVS v4l2_fourcc('A', 'V', 'S', 'P')
#endif

/*
 * AVS and AVS+ (the Chinese broadcast codec). FFmpeg has no hardware path
 * for them: amvdec decodes the elementary stream itself, over plain V4L2
 * without requests (V4L2_PIX_FMT_AVS). Each PES goes in as one OUTPUT
 * buffer with its PTS. The decoder owns all CAPTURE buffers, which are
 * queued before STREAMON; a picture comes back in display order with the
 * PTS of the PES that holds it, and its buffer goes back to the decoder
 * once the kernel no longer shows it.
 */
class AvsDecoder
{
public:
	/* a decoded picture: a DRM_PRIME frame, its PTS (NOPTS if none) */
	using Sink = std::function<void(AVFrame *, int64_t)>;
	/* the kernel gives shown pictures back: called while waiting */
	using Service = std::function<void()>;

private:
	static const unsigned int OUTPUT_BUFFERS = 4;
	static const size_t OUTPUT_SIZE = 1 << 20;
	/* the fixed picture pool of the firmware */
	static const unsigned int CAPTURE_BUFFERS = 8;

	struct Session;
	/* what a frame reference needs to give its buffer back */
	struct Ref {
		std::shared_ptr<Session> session;
		unsigned int index;
		AVDRMFrameDescriptor desc;
	};

	struct Session {
		int fd = -1;
		bool streaming = false;
		unsigned int width = 0, height = 0;
		std::vector<std::pair<void *, size_t>> out;
		std::vector<bool> outBusy;
		struct Cap {
			int fd[2] = {-1, -1};
			uint32_t pitch = 0;
			uint32_t size[2] = {0, 0};
		};
		std::vector<Cap> cap;

		~Session()
		{
			stop();
			for (auto &o : out)
				if (o.first && o.first != MAP_FAILED)
					munmap(o.first, o.second);
			for (auto &c : cap)
				for (int f : c.fd)
					if (f >= 0)
						::close(f);
			if (fd >= 0)
				::close(fd);
		}

		/* frees the decoder for the next session; frames stay valid */
		void stop()
		{
			if (!streaming)
				return;
			int type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			ioctl(fd, VIDIOC_STREAMOFF, &type);
			type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			ioctl(fd, VIDIOC_STREAMOFF, &type);
			streaming = false;
		}

		bool queueCapture(unsigned int i)
		{
			struct v4l2_plane planes[2] = {};
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = i;
			b.m.planes = planes;
			b.length = 2;
			if (ioctl(fd, VIDIOC_QBUF, &b) < 0) {
				DBG("AVS: QBUF capture %u: %m", i);
				return false;
			}
			return true;
		}
	};

	std::shared_ptr<Session> m_s;
	Sink m_sink;
	Service m_service;
	std::vector<uint8_t> m_pes;
	int64_t m_pesPts = NOPTS;
	bool m_haveSeq = false;
	unsigned int m_seqWidth = 0, m_seqHeight = 0;
	bool m_failed = false;

	static void release(void *opaque, uint8_t *)
	{
		Ref *r = static_cast<Ref *>(opaque);
		if (r->session->streaming)
			r->session->queueCapture(r->index);
		delete r;
	}

	static int findDevice()
	{
		for (int i = 0; i < 16; i++) {
			char path[32];
			snprintf(path, sizeof(path), "/dev/video%d", i);
			int fd = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (fd < 0)
				continue;
			struct v4l2_capability cap = {};
			if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 &&
			    !strcmp((const char *)cap.driver, "meson-amvdec"))
				return fd;
			::close(fd);
		}
		return -1;
	}

	bool open(unsigned int width, unsigned int height)
	{
		auto s = std::make_shared<Session>();
		s->fd = findDevice();
		if (s->fd < 0) {
			LOG("AVS: no amvdec device");
			return false;
		}
		struct v4l2_format f = {};
		f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_AVS;
		f.fmt.pix_mp.width = width;
		f.fmt.pix_mp.height = height;
		f.fmt.pix_mp.num_planes = 1;
		f.fmt.pix_mp.plane_fmt[0].sizeimage = OUTPUT_SIZE;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_AVS) {
			LOG("AVS: the decoder does not take AVS");
			return false;
		}
		memset(&f, 0, sizeof(f));
		f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12M;
		/* amvdec takes the picture size of the session from either queue */
		f.fmt.pix_mp.width = width;
		f.fmt.pix_mp.height = height;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_NV12M ||
		    f.fmt.pix_mp.num_planes != 2) {
			LOG("AVS: no NV12M output: %m");
			return false;
		}
		uint32_t pitch = f.fmt.pix_mp.plane_fmt[0].bytesperline;

		struct v4l2_requestbuffers rb = {};
		rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		rb.memory = V4L2_MEMORY_MMAP;
		rb.count = OUTPUT_BUFFERS;
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || !rb.count) {
			LOG("AVS: OUTPUT buffers: %m");
			return false;
		}
		for (unsigned int i = 0; i < rb.count; i++) {
			struct v4l2_plane plane = {};
			struct v4l2_buffer b = {};
			b.type = rb.type;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = i;
			b.m.planes = &plane;
			b.length = 1;
			if (ioctl(s->fd, VIDIOC_QUERYBUF, &b) < 0)
				return false;
			void *map = mmap(nullptr, plane.length, PROT_READ | PROT_WRITE,
					 MAP_SHARED, s->fd, plane.m.mem_offset);
			s->out.emplace_back(map, plane.length);
			if (map == MAP_FAILED) {
				LOG("AVS: mmap: %m");
				return false;
			}
		}
		s->outBusy.assign(s->out.size(), false);

		memset(&rb, 0, sizeof(rb));
		rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		rb.memory = V4L2_MEMORY_MMAP;
		rb.count = CAPTURE_BUFFERS;
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 2) {
			LOG("AVS: CAPTURE buffers: %m");
			return false;
		}
		s->cap.resize(rb.count);
		for (unsigned int i = 0; i < rb.count; i++) {
			struct v4l2_plane planes[2] = {};
			struct v4l2_buffer b = {};
			b.type = rb.type;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = i;
			b.m.planes = planes;
			b.length = 2;
			if (ioctl(s->fd, VIDIOC_QUERYBUF, &b) < 0)
				return false;
			s->cap[i].pitch = pitch;
			for (unsigned int p = 0; p < 2; p++) {
				struct v4l2_exportbuffer e = {};
				e.type = rb.type;
				e.index = i;
				e.plane = p;
				e.flags = O_RDWR | O_CLOEXEC;
				if (ioctl(s->fd, VIDIOC_EXPBUF, &e) < 0) {
					LOG("AVS: EXPBUF: %m");
					return false;
				}
				s->cap[i].fd[p] = e.fd;
				s->cap[i].size[p] = planes[p].length;
			}
			/* the decoder owns every buffer from the start */
			if (!s->queueCapture(i))
				return false;
		}

		int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("AVS: STREAMON: %m");
			return false;
		}
		s->streaming = true;
		type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("AVS: STREAMON: %m");
			return false;
		}
		s->width = width;
		s->height = height;
		LOG("decoding AVS %ux%u, %zu pictures", width, height, s->cap.size());
		m_s = s;
		return true;
	}

	/* OUTPUT buffers the decoder took in */
	void reclaimOutput()
	{
		for (;;) {
			struct v4l2_plane plane = {};
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.m.planes = &plane;
			b.length = 1;
			if (ioctl(m_s->fd, VIDIOC_DQBUF, &b) < 0)
				break;
			if (b.index < m_s->outBusy.size())
				m_s->outBusy[b.index] = false;
		}
	}

	/* the timestamp carries PTS + 1 in microseconds, 0 for none */
	static void setPts(struct v4l2_buffer &b, int64_t pts)
	{
		uint64_t v = pts == NOPTS ? 0 : (uint64_t)(pts & PTS_MASK) + 1;
		b.timestamp.tv_sec = v / 1000000;
		b.timestamp.tv_usec = v % 1000000;
	}

	static int64_t getPts(const struct v4l2_buffer &b)
	{
		uint64_t v = (uint64_t)b.timestamp.tv_sec * 1000000 + b.timestamp.tv_usec;
		return v ? (int64_t)(v - 1) : NOPTS;
	}

	bool submit(const uint8_t *data, size_t len, int64_t pts)
	{
		int slot = -1;
		/*
		 * The decoder takes data as pictures leave the screen: wait
		 * for them rather than drop a PES, which breaks the pictures
		 * after it. Ten seconds without room is a stuck decoder.
		 */
		for (int tries = 0; tries < 500 && !g_quit; tries++) {
			m_service();
			reclaimOutput();
			for (size_t i = 0; i < m_s->outBusy.size(); i++)
				if (!m_s->outBusy[i] && m_s->out[i].second >= len) {
					slot = (int)i;
					break;
				}
			if (slot >= 0)
				break;
			/* the FIFO is full: the pictures have to move on */
			receive();
			struct pollfd p = {m_s->fd, POLLOUT, 0};
			::poll(&p, 1, 20);
		}
		if (slot < 0) {
			LOG("AVS: no room for %zu bytes, the decoder is stuck", len);
			m_failed = true;
			return false;
		}
		memcpy(m_s->out[slot].first, data, len);
		if (g_esDump)
			fwrite(data, 1, len, g_esDump);
		struct v4l2_plane plane = {};
		struct v4l2_buffer b = {};
		b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		b.memory = V4L2_MEMORY_MMAP;
		b.index = slot;
		b.m.planes = &plane;
		b.length = 1;
		plane.bytesused = len;
		setPts(b, pts);
		if (ioctl(m_s->fd, VIDIOC_QBUF, &b) < 0) {
			DBG("AVS: QBUF output: %m");
			return false;
		}
		m_s->outBusy[slot] = true;
		return true;
	}

	/* the size in the sequence header ahead of the data, if any */
	bool sequenceSize(const uint8_t *p, size_t len, unsigned int &w, unsigned int &h,
			  bool &progressive, unsigned int &aspect, unsigned int &rate)
	{
		for (size_t i = 0; i + 12 <= len; i++) {
			if (p[i] || p[i + 1] || p[i + 2] != 1 || p[i + 3] != 0xb0)
				continue;
			const uint8_t *q = p + i + 4;
			/* profile 8, level 8, progressive 1, width 14, height 14,
			 * chroma 2, precision 3, aspect 4, frame rate 4 */
			uint64_t v = 0;
			for (int k = 0; k < 6; k++)
				v = (v << 8) | q[k];
			progressive = (v >> 31) & 1;
			w = (v >> 17) & 0x3fff;
			h = (v >> 3) & 0x3fff;
			uint32_t t = ((uint32_t)q[5] << 16) | (q[6] << 8) | q[7];
			/* after height: chroma 2, precision 3, aspect 4, rate 4 */
			aspect = (t >> 10) & 0xf;
			rate = (t >> 6) & 0xf;
			return w >= 16 && h >= 16;
		}
		return false;
	}

	void receive()
	{
		/* a failed session waits for reset() */
		if (!m_s || m_failed)
			return;
		for (;;) {
			struct v4l2_plane planes[2] = {};
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.m.planes = planes;
			b.length = 2;
			if (ioctl(m_s->fd, VIDIOC_DQBUF, &b) < 0) {
				if (errno == EPIPE || errno == EIO) {
					LOG("AVS: the decoder failed, it starts again");
					m_failed = true;
				}
				break;
			}
			m_sincePicture = 0;
			if (b.index >= m_s->cap.size())
				continue;
			if (b.flags & V4L2_BUF_FLAG_ERROR) {
				m_s->queueCapture(b.index);
				continue;
			}
			output(b);
		}
	}

	void output(const struct v4l2_buffer &b)
	{
		const Session::Cap &c = m_s->cap[b.index];
		Ref *r = new Ref{m_s, b.index, {}};
		AVDRMFrameDescriptor &d = r->desc;
		d.nb_objects = 2;
		for (int i = 0; i < 2; i++) {
			d.objects[i].fd = c.fd[i];
			d.objects[i].size = c.size[i];
			d.objects[i].format_modifier = DRM_FORMAT_MOD_LINEAR;
		}
		d.nb_layers = 1;
		d.layers[0].format = DRM_FORMAT_NV12;
		d.layers[0].nb_planes = 2;
		for (int i = 0; i < 2; i++) {
			d.layers[0].planes[i].object_index = i;
			d.layers[0].planes[i].offset = 0;
			d.layers[0].planes[i].pitch = c.pitch;
		}
		AVFrame *f = av_frame_alloc();
		AVBufferRef *buf = f ? av_buffer_create(reinterpret_cast<uint8_t *>(&d),
						    sizeof(d), release, r, 0) : nullptr;
		if (!buf) {
			delete r;
			av_frame_free(&f);
			m_s->queueCapture(b.index);
			return;
		}
		f->buf[0] = buf;
		f->data[0] = reinterpret_cast<uint8_t *>(&d);
		f->format = AV_PIX_FMT_DRM_PRIME;
		f->width = m_s->width;
		f->height = m_s->height;
		f->sample_aspect_ratio = m_sar;
		if (b.field == V4L2_FIELD_INTERLACED_TB || b.field == V4L2_FIELD_INTERLACED_BT) {
			f->flags |= AV_FRAME_FLAG_INTERLACED;
			if (b.field == V4L2_FIELD_INTERLACED_TB)
				f->flags |= AV_FRAME_FLAG_TOP_FIELD_FIRST;
		}
		m_sink(f, getPts(b));
		/* the sink took its own reference */
		av_frame_free(&f);
	}

	AVRational m_sar{1, 1};

public:
	/* PES since the last picture, for the stall check */
	unsigned int m_sincePicture = 0;
	AVRational m_rate{0, 1};

	AvsDecoder(Sink sink, Service service) :
		m_sink(std::move(sink)), m_service(std::move(service)) {}

	bool failed() const { return m_failed; }

	/* the stream starts over: the decoder waits for a sequence header */
	void reset()
	{
		if (m_s)
			m_s->stop();
		m_s.reset();
		m_pes.clear();
		m_pesPts = NOPTS;
		m_haveSeq = false;
		m_failed = false;
		m_sincePicture = 0;
	}

	void payload(const uint8_t *p, size_t len, int64_t pts, bool start)
	{
		if (start)
			flush();
		if (m_pes.empty())
			m_pesPts = pts;
		if (m_pes.size() + len > OUTPUT_SIZE)
			flush();
		m_pes.insert(m_pes.end(), p, p + len);
	}

	/* one PES to the decoder */
	void flush()
	{
		if (m_pes.empty())
			return;
		unsigned int w, h, aspect, rate;
		bool progressive;
		if (sequenceSize(m_pes.data(), m_pes.size(), w, h, progressive, aspect, rate)) {
			static const AVRational rates[] = {
				{0, 1}, {24000, 1001}, {24, 1}, {25, 1}, {30000, 1001},
				{30, 1}, {50, 1}, {60000, 1001}, {60, 1},
			};
			m_rate = rate < 9 ? rates[rate] : AVRational{0, 1};
			/* aspect: 1 square samples, 2 4:3, 3 16:9, 4 2.21:1 */
			static const AVRational dars[] = {
				{1, 1}, {1, 1}, {4, 3}, {16, 9}, {221, 100},
			};
			if (aspect >= 2 && aspect <= 4)
				av_reduce(&m_sar.num, &m_sar.den, (int64_t)dars[aspect].num * h,
					  (int64_t)dars[aspect].den * w, 1 << 16);
			else
				m_sar = AVRational{1, 1};
			if (m_s && (w != m_s->width || h != m_s->height)) {
				LOG("AVS: size changes to %ux%u", w, h);
				reset();
			}
			m_seqWidth = w;
			m_seqHeight = h;
			m_haveSeq = true;
		}
		if (m_haveSeq && !m_s && !m_failed && !open(m_seqWidth, m_seqHeight))
			m_failed = true;
		if (m_s && !m_failed) {
			submit(m_pes.data(), m_pes.size(), m_pesPts);
			m_sincePicture++;
			receive();
		}
		m_pes.clear();
		m_pesPts = NOPTS;
	}

	void poll() { receive(); }
};

/*
 * Access units without a picture after which the decoder counts as stuck.
 * The kernel decoder ends a session on a decoding error it cannot recover
 * from (vb2_queue_error), and the session stays dead until it is opened
 * again. Three seconds at 50 units per second, longer than any GOP.
 */
static const unsigned int STALL_UNITS = 150;
/* an aborted session of amvdec fails every request with EIO */
static const unsigned int IO_ERRORS = 3;

/*
 * The hardware deinterlacer of GXBB and GXL (meson-di, a V4L2 mem2mem
 * device). An interlaced picture goes in as NV12M on the dma-buf of the
 * decoder, two progressive pictures come out as packed YUYV, one per field,
 * for twice the picture rate. Its output is one field late: the first is
 * the second field of the picture before, the second the first field of
 * this one. Its post stage reads through VD1, so the video plane has to
 * scan out through VD2 (meson_drm.overlay_vd2=1). Without that, or without
 * the device, the pictures go out as they are and the kernel shows them
 * field by field (bob).
 *
 * DREAMVIDEOD_DEINTERLACE=0 turns it off.
 */
class Deinterlacer
{
public:
	/* the kernel gives shown pictures back: called while waiting */
	using Service = std::function<void()>;

private:
	/* the format limits of the GXBB/GXL deinterlacer */
	static const unsigned int MIN_SIZE = 64;
	static const unsigned int MAX_WIDTH = 1920;
	static const unsigned int MAX_HEIGHT = 1088;
	static const unsigned int MAX_PITCH = 8192;
	/* a picture in, two out: a field of each ready in time */
	static const int TIMEOUT_MS = 300;
	/* failed pictures in a row after which it stays off */
	static const unsigned int MAX_FAILURES = 3;

	struct Session;
	/* what a frame reference needs to give its buffer back */
	struct Ref {
		std::shared_ptr<Session> session;
		unsigned int index;
		AVDRMFrameDescriptor desc;
	};

	struct Session {
		int fd = -1;
		bool streaming = false;
		/* the next picture starts the field sequence */
		bool first = true;
		unsigned int width = 0, height = 0, pitch = 0;
		uint32_t capPitch = 0, capSize = 0;
		std::vector<int> capFd;
		std::vector<bool> capQueued;

		~Session()
		{
			stop();
			for (int f : capFd)
				if (f >= 0)
					::close(f);
			if (fd >= 0)
				::close(fd);
		}

		void stop()
		{
			if (!streaming)
				return;
			int type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			ioctl(fd, VIDIOC_STREAMOFF, &type);
			type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			ioctl(fd, VIDIOC_STREAMOFF, &type);
			streaming = false;
			capQueued.assign(capQueued.size(), false);
		}

		bool queueCapture(unsigned int i)
		{
			struct v4l2_plane plane = {};
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = i;
			b.m.planes = &plane;
			b.length = 1;
			if (ioctl(fd, VIDIOC_QBUF, &b) < 0) {
				DBG("deinterlacer: QBUF capture %u: %m", i);
				return false;
			}
			capQueued[i] = true;
			return true;
		}

		unsigned int queuedCaptures() const
		{
			return std::count(capQueued.begin(), capQueued.end(), true);
		}
	};

	std::shared_ptr<Session> m_s;
	Service m_service;
	bool m_off = false;
	bool m_noDevice = false;
	unsigned int m_failures = 0;

	/* fields still on their way keep the session; their buffers stay out */
	void dropSession()
	{
		if (m_s)
			m_s->stop();
		m_s.reset();
	}

	static void release(void *opaque, uint8_t *)
	{
		Ref *r = static_cast<Ref *>(opaque);
		if (r->session->streaming)
			r->session->queueCapture(r->index);
		delete r;
	}

	static int findDevice()
	{
		for (int i = 0; i < 16; i++) {
			char path[32];
			snprintf(path, sizeof(path), "/dev/video%d", i);
			int fd = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (fd < 0)
				continue;
			struct v4l2_capability cap = {};
			if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 &&
			    !strcmp((const char *)cap.driver, "meson-di"))
				return fd;
			::close(fd);
		}
		return -1;
	}

	/* a session for pictures of this size and pitch */
	bool open(unsigned int width, unsigned int height, unsigned int pitch)
	{
		auto s = std::make_shared<Session>();
		s->fd = findDevice();
		if (s->fd < 0) {
			if (!m_noDevice)
				LOG("no deinterlacer: interlaced pictures go out field by field");
			m_noDevice = true;
			return false;
		}
		struct v4l2_format f = {};
		f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12M;
		f.fmt.pix_mp.width = width;
		f.fmt.pix_mp.height = height;
		f.fmt.pix_mp.field = V4L2_FIELD_INTERLACED_TB;
		f.fmt.pix_mp.num_planes = 2;
		f.fmt.pix_mp.plane_fmt[0].bytesperline = pitch;
		f.fmt.pix_mp.plane_fmt[1].bytesperline = pitch;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_NV12M ||
		    f.fmt.pix_mp.width != width || f.fmt.pix_mp.height != height ||
		    f.fmt.pix_mp.plane_fmt[0].bytesperline != pitch) {
			LOG("deinterlacer: no input of %ux%u pitch %u", width, height, pitch);
			return false;
		}
		memset(&f, 0, sizeof(f));
		f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_YUYV;
		f.fmt.pix_mp.width = width;
		f.fmt.pix_mp.height = height;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_YUYV) {
			LOG("deinterlacer: no YUYV output: %m");
			return false;
		}
		s->capPitch = f.fmt.pix_mp.plane_fmt[0].bytesperline;
		s->capSize = f.fmt.pix_mp.plane_fmt[0].sizeimage;

		struct v4l2_requestbuffers rb = {};
		rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		rb.memory = V4L2_MEMORY_DMABUF;
		rb.count = 1;
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || !rb.count) {
			LOG("deinterlacer: OUTPUT buffers: %m");
			return false;
		}
		/* the fields queued in the kernel and two in the works */
		memset(&rb, 0, sizeof(rb));
		rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		rb.memory = V4L2_MEMORY_MMAP;
		rb.count = std::min<size_t>(2 * MAX_INFLIGHT + 4, 32);
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 4) {
			LOG("deinterlacer: CAPTURE buffers: %m");
			return false;
		}
		s->capFd.assign(rb.count, -1);
		s->capQueued.assign(rb.count, false);
		for (unsigned int i = 0; i < rb.count; i++) {
			struct v4l2_exportbuffer e = {};
			e.type = rb.type;
			e.index = i;
			e.plane = 0;
			e.flags = O_RDWR | O_CLOEXEC;
			if (ioctl(s->fd, VIDIOC_EXPBUF, &e) < 0) {
				LOG("deinterlacer: EXPBUF: %m");
				return false;
			}
			s->capFd[i] = e.fd;
			if (!s->queueCapture(i))
				return false;
		}
		int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("deinterlacer: STREAMON: %m");
			return false;
		}
		s->streaming = true;
		type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("deinterlacer: STREAMON: %m");
			return false;
		}
		s->width = width;
		s->height = height;
		s->pitch = pitch;
		LOG("deinterlacing %ux%u, %zu fields", width, height, s->capFd.size());
		m_s = s;
		return true;
	}

	/* a field sequence starts: the hardware forgets the fields before */
	void restartOutput()
	{
		int type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		ioctl(m_s->fd, VIDIOC_STREAMOFF, &type);
		ioctl(m_s->fd, VIDIOC_STREAMON, &type);
	}

	/* the picture to the hardware: false if it does not fit */
	bool submit(const AVFrame *src)
	{
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(src->data[0]);
		const AVDRMLayerDescriptor &layer = desc->layers[0];
		struct v4l2_plane planes[2] = {};
		for (int i = 0; i < 2; i++) {
			const AVDRMPlaneDescriptor &p = layer.planes[i];
			const AVDRMObjectDescriptor &o = desc->objects[p.object_index];
			size_t size = o.size;
			if (!size) {
				off_t end = lseek(o.fd, 0, SEEK_END);
				size = end > 0 ? (size_t)end : 0;
			}
			if (size <= (size_t)p.offset)
				return false;
			planes[i].m.fd = o.fd;
			planes[i].length = size;
			planes[i].bytesused = size;
			planes[i].data_offset = p.offset;
		}
		struct v4l2_buffer b = {};
		b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		b.memory = V4L2_MEMORY_DMABUF;
		b.index = 0;
		b.m.planes = planes;
		b.length = 2;
		b.field = (src->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST) ?
			V4L2_FIELD_INTERLACED_TB : V4L2_FIELD_INTERLACED_BT;
		if (ioctl(m_s->fd, VIDIOC_QBUF, &b) < 0) {
			DBG("deinterlacer: QBUF: %m");
			return false;
		}
		return true;
	}

	/*
	 * The two fields of the picture in @idx, the input back; false on a
	 * timeout or an error of the hardware
	 */
	bool collect(unsigned int idx[2])
	{
		unsigned int got = 0;
		bool in = false, error = false;
		struct timespec t0;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		while (got < 2 || !in) {
			struct v4l2_plane plane[2] = {};
			struct v4l2_buffer b = {};
			b.m.planes = plane;
			if (got < 2) {
				b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
				b.memory = V4L2_MEMORY_MMAP;
				b.length = 1;
				if (ioctl(m_s->fd, VIDIOC_DQBUF, &b) == 0) {
					if (b.index < m_s->capQueued.size()) {
						m_s->capQueued[b.index] = false;
						idx[got++] = b.index;
					}
					if (b.flags & V4L2_BUF_FLAG_ERROR)
						error = true;
					continue;
				}
			} else {
				b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
				b.memory = V4L2_MEMORY_DMABUF;
				b.length = 2;
				if (ioctl(m_s->fd, VIDIOC_DQBUF, &b) == 0) {
					in = true;
					if (b.flags & V4L2_BUF_FLAG_ERROR)
						error = true;
					continue;
				}
			}
			if (errno != EAGAIN)
				break;
			struct timespec t;
			clock_gettime(CLOCK_MONOTONIC, &t);
			int left = TIMEOUT_MS - (int)((t.tv_sec - t0.tv_sec) * 1000 +
						      (t.tv_nsec - t0.tv_nsec) / 1000000);
			if (left <= 0)
				break;
			struct pollfd p = {m_s->fd, POLLIN | POLLOUT, 0};
			poll(&p, 1, left);
		}
		if (got == 2 && in && !error)
			return true;
		/* the buffers go back, a hung job ends with the session */
		for (unsigned int i = 0; i < got; i++)
			m_s->queueCapture(idx[i]);
		if (!in)
			dropSession();
		return false;
	}

	/* field @idx of the session as a DRM_PRIME frame with the look of @src */
	AVFrame *field(unsigned int idx, const AVFrame *src)
	{
		Ref *r = new Ref{m_s, idx, {}};
		AVDRMFrameDescriptor &d = r->desc;
		d.nb_objects = 1;
		d.objects[0].fd = m_s->capFd[idx];
		d.objects[0].size = m_s->capSize;
		d.objects[0].format_modifier = DRM_FORMAT_MOD_LINEAR;
		d.nb_layers = 1;
		d.layers[0].format = DRM_FORMAT_YUYV;
		d.layers[0].nb_planes = 1;
		d.layers[0].planes[0].object_index = 0;
		d.layers[0].planes[0].offset = 0;
		d.layers[0].planes[0].pitch = m_s->capPitch;
		AVFrame *f = av_frame_alloc();
		AVBufferRef *buf = f ? av_buffer_create(reinterpret_cast<uint8_t *>(&d),
						    sizeof(d), release, r, 0) : nullptr;
		if (!buf) {
			delete r;
			av_frame_free(&f);
			m_s->queueCapture(idx);
			return nullptr;
		}
		f->buf[0] = buf;
		f->data[0] = reinterpret_cast<uint8_t *>(&d);
		f->format = AV_PIX_FMT_DRM_PRIME;
		f->width = src->width;
		f->height = src->height;
		f->crop_left = src->crop_left;
		f->crop_top = src->crop_top;
		f->crop_right = src->crop_right;
		f->crop_bottom = src->crop_bottom;
		f->sample_aspect_ratio = src->sample_aspect_ratio;
		return f;
	}

	/* whether the hardware takes this picture */
	static bool fits(const AVFrame *f)
	{
		if (f->format != AV_PIX_FMT_DRM_PRIME || !f->data[0])
			return false;
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(f->data[0]);
		if (desc->nb_layers < 1)
			return false;
		const AVDRMLayerDescriptor &layer = desc->layers[0];
		/* NV12 only: NV21 would come out with the colours swapped */
		if (layer.format != DRM_FORMAT_NV12 || layer.nb_planes < 2)
			return false;
		unsigned int w = f->width, h = f->height;
		unsigned int pitch = layer.planes[0].pitch;
		return w >= MIN_SIZE && w <= MAX_WIDTH && !(w & 1) &&
		       h >= MIN_SIZE && h <= MAX_HEIGHT && !(h & 3) &&
		       pitch >= w && pitch <= MAX_PITCH && !(pitch & 31) &&
		       layer.planes[1].pitch == pitch;
	}

public:
	explicit Deinterlacer(Service service) : m_service(std::move(service))
	{
		const char *v = getenv("DREAMVIDEOD_DEINTERLACE");
		m_off = v && !strcmp(v, "0");
	}

	/* the stream starts over: the next picture has no field before it */
	void reset()
	{
		if (m_s)
			m_s->first = true;
		m_failures = 0;
	}

	/*
	 * The two fields of interlaced picture @src in @out, the first of
	 * them nullptr for the first picture of a sequence; false: show @src
	 * as it is
	 */
	bool run(const AVFrame *src, AVFrame *out[2])
	{
		out[0] = out[1] = nullptr;
		if (m_off || m_noDevice || !fits(src))
			return false;
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(src->data[0]);
		unsigned int pitch = desc->layers[0].planes[0].pitch;
		if (m_s && (m_s->width != (unsigned int)src->width ||
			    m_s->height != (unsigned int)src->height || m_s->pitch != pitch))
			dropSession();
		if (!m_s && !open(src->width, src->height, pitch))
			return false;
		/* fields the kernel still shows come back first */
		for (int i = 0; i < 100 && m_s->queuedCaptures() < 2 && !g_quit; i++) {
			m_service();
			if (m_s->queuedCaptures() < 2)
				usleep(5000);
		}
		if (m_s->queuedCaptures() < 2) {
			DBG("deinterlacer: no free field buffer");
			return false;
		}
		bool first = m_s->first;
		if (first)
			restartOutput();
		unsigned int idx[2];
		if (!submit(src) || !collect(idx)) {
			if (++m_failures >= MAX_FAILURES) {
				LOG("deinterlacer failed %u times (is meson_drm.overlay_vd2 set?), "
				    "interlaced pictures go out field by field", m_failures);
				m_off = true;
				dropSession();
			}
			return false;
		}
		m_failures = 0;
		m_s->first = false;
		if (first)
			m_s->queueCapture(idx[0]);
		else
			out[0] = field(idx[0], src);
		out[1] = field(idx[1], src);
		if (!out[1]) {
			av_frame_free(&out[0]);
			return false;
		}
		return true;
	}
};

/*
 * The deinterlacer of the H6 (sun50i-di) and the H616 (sun50i-di300), V4L2
 * mem2mem devices that work the same way. An
 * interlaced picture goes in as NV12 on the dma-buf of the decoder, two
 * progressive NV12 pictures come out, one per field, for twice the picture
 * rate. The hardware interpolates the fields of a picture from the pictures
 * before and after it (motion adaptive): it keeps the last two pictures it
 * got and works on the one before the newest. So the fields out of a
 * submission belong to the picture submitted before and go out with its
 * PTS. Only the first picture of a sequence comes out at once (in field
 * mode, a still picture shows); the second submission gives the fields of
 * the first again, they are dropped. A picture the hardware keeps stays
 * referenced until it gives it back, then its buffer returns to the
 * decoder.
 *
 * Without the device the meson deinterlacer is asked; without both the
 * pictures go out as they are and the kernel shows them field by field
 * (bob). DREAMVIDEOD_DEINTERLACE=0 turns it off.
 */
class SunxiDeinterlacer
{
public:
	/* the kernel gives shown pictures back: called while waiting */
	using Service = std::function<void()>;

	struct Field {
		AVFrame *frame = nullptr;
		int64_t pts = NOPTS;
		uint32_t duration = 0;
	};

private:
	/* the format limits of the H6 deinterlacer */
	static const unsigned int MIN_SIZE = 64;
	static const unsigned int MAX_WIDTH = 2048;
	static const unsigned int MAX_HEIGHT = 1100;
	/* two fields of a picture ready in time */
	static const int TIMEOUT_MS = 300;
	/* failed pictures in a row after which it stays off */
	static const unsigned int MAX_FAILURES = 3;
	/* the picture in the works and the two the hardware keeps, one spare */
	static const unsigned int INPUTS = 4;

	/* what the fields of the picture submitted last look like */
	struct Meta {
		int width = 0, height = 0;
		size_t crop_left = 0, crop_top = 0, crop_right = 0, crop_bottom = 0;
		AVRational sar = {0, 1};
		int64_t pts = NOPTS;
		int64_t duration = 0;
	};

	struct Session;
	/* what a field reference needs to give its buffer back */
	struct Ref {
		std::shared_ptr<Session> session;
		unsigned int index;
		AVDRMFrameDescriptor desc;
	};

	/* where a field sequence is */
	enum Stage {
		/* the next picture starts it: its fields come out */
		START,
		/* the fields of the first picture come out again */
		REPEAT,
		/* the fields of the picture before come out */
		RUN,
	};

	struct Session {
		int fd = -1;
		bool streaming = false;
		Stage stage = START;
		bool topFirst = true;
		unsigned int width = 0, height = 0, pitch = 0;
		uint32_t capSize = 0;
		std::vector<int> capFd;
		std::vector<bool> capQueued;
		/* the pictures of the decoder the hardware holds, by OUTPUT index */
		AVFrame *in[INPUTS] = {};
		Meta last;

		~Session()
		{
			stop();
			for (int f : capFd)
				if (f >= 0)
					::close(f);
			if (fd >= 0)
				::close(fd);
		}

		void releaseInputs()
		{
			for (AVFrame *&f : in)
				av_frame_free(&f);
		}

		void stop()
		{
			if (streaming) {
				int type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
				ioctl(fd, VIDIOC_STREAMOFF, &type);
				type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
				ioctl(fd, VIDIOC_STREAMOFF, &type);
				streaming = false;
				capQueued.assign(capQueued.size(), false);
			}
			releaseInputs();
		}

		bool queueCapture(unsigned int i)
		{
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = i;
			if (ioctl(fd, VIDIOC_QBUF, &b) < 0) {
				DBG("deinterlacer: QBUF capture %u: %m", i);
				return false;
			}
			capQueued[i] = true;
			return true;
		}

		unsigned int queuedCaptures() const
		{
			return std::count(capQueued.begin(), capQueued.end(), true);
		}

		/* pictures the hardware gave back go back to the decoder */
		void reclaimInputs()
		{
			for (;;) {
				struct v4l2_buffer b = {};
				b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
				b.memory = V4L2_MEMORY_DMABUF;
				if (ioctl(fd, VIDIOC_DQBUF, &b) < 0)
					break;
				if (b.index < INPUTS)
					av_frame_free(&in[b.index]);
			}
		}

		int freeInput() const
		{
			for (unsigned int i = 0; i < INPUTS; i++)
				if (!in[i])
					return i;
			return -1;
		}
	};

	std::shared_ptr<Session> m_s;
	Service m_service;
	bool m_off = false;
	bool m_noDevice = false;
	unsigned int m_failures = 0;

	/* fields still on their way keep the session; their buffers stay out */
	void dropSession()
	{
		if (m_s)
			m_s->stop();
		m_s.reset();
	}

	static void release(void *opaque, uint8_t *)
	{
		Ref *r = static_cast<Ref *>(opaque);
		if (r->session->streaming)
			r->session->queueCapture(r->index);
		delete r;
	}

	static int findDevice()
	{
		for (int i = 0; i < 16; i++) {
			char path[32];
			snprintf(path, sizeof(path), "/dev/video%d", i);
			int fd = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (fd < 0)
				continue;
			struct v4l2_capability cap = {};
			if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 &&
			    (!strcmp((const char *)cap.driver, "sun50i-di") ||
			     !strcmp((const char *)cap.driver, "sun50i-di300")))
				return fd;
			::close(fd);
		}
		return -1;
	}

	/*
	 * A session for pictures of this size, pitch and field order. @height
	 * is the one of the buffer, the chroma plane follows the luma plane.
	 * The field order is fixed while the OUTPUT queue streams.
	 */
	bool open(unsigned int width, unsigned int height, unsigned int pitch, bool topFirst)
	{
		auto s = std::make_shared<Session>();
		s->fd = findDevice();
		if (s->fd < 0) {
			m_noDevice = true;
			return false;
		}
		struct v4l2_format f = {};
		f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
		f.fmt.pix.pixelformat = V4L2_PIX_FMT_NV12;
		f.fmt.pix.width = width;
		f.fmt.pix.height = height;
		f.fmt.pix.bytesperline = pitch;
		f.fmt.pix.field = topFirst ? V4L2_FIELD_INTERLACED_TB : V4L2_FIELD_INTERLACED_BT;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix.pixelformat != V4L2_PIX_FMT_NV12 ||
		    f.fmt.pix.width != width || f.fmt.pix.height != height ||
		    f.fmt.pix.bytesperline != pitch) {
			LOG("deinterlacer: no input of %ux%u pitch %u", width, height, pitch);
			return false;
		}
		/* the output has the layout of the input */
		memset(&f, 0, sizeof(f));
		f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		f.fmt.pix.pixelformat = V4L2_PIX_FMT_NV12;
		f.fmt.pix.width = width;
		f.fmt.pix.height = height;
		f.fmt.pix.bytesperline = pitch;
		if (ioctl(s->fd, VIDIOC_S_FMT, &f) < 0 ||
		    f.fmt.pix.pixelformat != V4L2_PIX_FMT_NV12 ||
		    f.fmt.pix.bytesperline != pitch) {
			LOG("deinterlacer: no NV12 output of pitch %u: %m", pitch);
			return false;
		}
		s->capSize = f.fmt.pix.sizeimage;

		struct v4l2_requestbuffers rb = {};
		rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
		rb.memory = V4L2_MEMORY_DMABUF;
		rb.count = INPUTS;
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 3) {
			LOG("deinterlacer: OUTPUT buffers: %m");
			return false;
		}
		/* the fields queued in the kernel and two in the works */
		memset(&rb, 0, sizeof(rb));
		rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		rb.memory = V4L2_MEMORY_MMAP;
		rb.count = std::min<size_t>(2 * MAX_INFLIGHT + 4, 32);
		if (ioctl(s->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 4) {
			LOG("deinterlacer: CAPTURE buffers: %m");
			return false;
		}
		s->capFd.assign(rb.count, -1);
		s->capQueued.assign(rb.count, false);
		for (unsigned int i = 0; i < rb.count; i++) {
			struct v4l2_exportbuffer e = {};
			e.type = rb.type;
			e.index = i;
			e.flags = O_RDWR | O_CLOEXEC;
			if (ioctl(s->fd, VIDIOC_EXPBUF, &e) < 0) {
				LOG("deinterlacer: EXPBUF: %m");
				return false;
			}
			s->capFd[i] = e.fd;
			if (!s->queueCapture(i))
				return false;
		}
		int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("deinterlacer: STREAMON: %m");
			return false;
		}
		s->streaming = true;
		type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
		if (ioctl(s->fd, VIDIOC_STREAMON, &type) < 0) {
			LOG("deinterlacer: STREAMON: %m");
			return false;
		}
		s->width = width;
		s->height = height;
		s->pitch = pitch;
		s->topFirst = topFirst;
		LOG("deinterlacing %ux%u (%s field first), %zu fields", width, height,
		    topFirst ? "top" : "bottom", s->capFd.size());
		m_s = s;
		return true;
	}

	/* a field sequence starts: the hardware lets go of the pictures before */
	void restartOutput()
	{
		int type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
		ioctl(m_s->fd, VIDIOC_STREAMOFF, &type);
		m_s->releaseInputs();
		ioctl(m_s->fd, VIDIOC_STREAMON, &type);
	}

	/* the picture to the hardware: false if it does not take it */
	bool submit(const AVFrame *src)
	{
		m_s->reclaimInputs();
		int idx = m_s->freeInput();
		if (idx < 0) {
			DBG("deinterlacer: no free input");
			return false;
		}
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(src->data[0]);
		const AVDRMObjectDescriptor &o =
			desc->objects[desc->layers[0].planes[0].object_index];
		size_t size = o.size;
		if (!size) {
			off_t end = lseek(o.fd, 0, SEEK_END);
			size = end > 0 ? (size_t)end : 0;
		}
		if (!size)
			return false;
		AVFrame *ref = av_frame_clone(src);
		if (!ref)
			return false;
		struct v4l2_buffer b = {};
		b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
		b.memory = V4L2_MEMORY_DMABUF;
		b.index = idx;
		b.m.fd = o.fd;
		b.length = size;
		b.bytesused = size;
		b.field = m_s->topFirst ? V4L2_FIELD_INTERLACED_TB : V4L2_FIELD_INTERLACED_BT;
		if (ioctl(m_s->fd, VIDIOC_QBUF, &b) < 0) {
			DBG("deinterlacer: QBUF: %m");
			av_frame_free(&ref);
			return false;
		}
		m_s->in[idx] = ref;
		return true;
	}

	/* the two fields in @idx, in their order; false on a timeout or an error */
	bool collect(unsigned int idx[2])
	{
		unsigned int got = 0;
		bool error = false;
		struct timespec t0;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		while (got < 2) {
			struct v4l2_buffer b = {};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
			b.memory = V4L2_MEMORY_MMAP;
			if (ioctl(m_s->fd, VIDIOC_DQBUF, &b) == 0) {
				if (b.index < m_s->capQueued.size()) {
					m_s->capQueued[b.index] = false;
					idx[got++] = b.index;
				}
				if (b.flags & V4L2_BUF_FLAG_ERROR)
					error = true;
				continue;
			}
			if (errno != EAGAIN)
				break;
			struct timespec t;
			clock_gettime(CLOCK_MONOTONIC, &t);
			int left = TIMEOUT_MS - (int)((t.tv_sec - t0.tv_sec) * 1000 +
						      (t.tv_nsec - t0.tv_nsec) / 1000000);
			if (left <= 0)
				break;
			struct pollfd p = {m_s->fd, POLLIN, 0};
			poll(&p, 1, left);
		}
		m_s->reclaimInputs();
		if (got == 2 && !error)
			return true;
		for (unsigned int i = 0; i < got; i++)
			m_s->queueCapture(idx[i]);
		/* a hung job ends with the session */
		if (got < 2)
			dropSession();
		return false;
	}

	/* field @idx of the session as a progressive DRM_PRIME frame */
	AVFrame *field(unsigned int idx, const Meta &m)
	{
		Ref *r = new Ref{m_s, idx, {}};
		AVDRMFrameDescriptor &d = r->desc;
		d.nb_objects = 1;
		d.objects[0].fd = m_s->capFd[idx];
		d.objects[0].size = m_s->capSize;
		d.objects[0].format_modifier = DRM_FORMAT_MOD_LINEAR;
		d.nb_layers = 1;
		d.layers[0].format = DRM_FORMAT_NV12;
		d.layers[0].nb_planes = 2;
		d.layers[0].planes[0].object_index = 0;
		d.layers[0].planes[0].offset = 0;
		d.layers[0].planes[0].pitch = m_s->pitch;
		d.layers[0].planes[1].object_index = 0;
		d.layers[0].planes[1].offset = (ptrdiff_t)m_s->pitch * m_s->height;
		d.layers[0].planes[1].pitch = m_s->pitch;
		AVFrame *f = av_frame_alloc();
		AVBufferRef *buf = f ? av_buffer_create(reinterpret_cast<uint8_t *>(&d),
						    sizeof(d), release, r, 0) : nullptr;
		if (!buf) {
			delete r;
			av_frame_free(&f);
			m_s->queueCapture(idx);
			return nullptr;
		}
		f->buf[0] = buf;
		f->data[0] = reinterpret_cast<uint8_t *>(&d);
		f->format = AV_PIX_FMT_DRM_PRIME;
		f->width = m.width;
		f->height = m.height;
		f->crop_left = m.crop_left;
		f->crop_top = m.crop_top;
		f->crop_right = m.crop_right;
		f->crop_bottom = m.crop_bottom;
		f->sample_aspect_ratio = m.sar;
		f->opaque = &g_fieldMark;
		return f;
	}

	/*
	 * Whether the hardware takes this picture: NV12 in one buffer, the
	 * chroma plane right after the luma plane of the buffer height
	 */
	static bool fits(const AVFrame *f, unsigned int &height)
	{
		if (f->format != AV_PIX_FMT_DRM_PRIME || !f->data[0])
			return false;
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(f->data[0]);
		if (desc->nb_layers < 1)
			return false;
		const AVDRMLayerDescriptor &layer = desc->layers[0];
		/* NV12 only: NV21 would come out with the colours swapped */
		if (layer.format != DRM_FORMAT_NV12 || layer.nb_planes < 2)
			return false;
		const AVDRMPlaneDescriptor &y = layer.planes[0], &uv = layer.planes[1];
		uint64_t modifier = desc->objects[y.object_index].format_modifier;
		if (modifier != DRM_FORMAT_MOD_LINEAR && modifier != DRM_FORMAT_MOD_INVALID)
			return false;
		unsigned int w = f->width, pitch = y.pitch;
		if (y.offset || uv.object_index != y.object_index || uv.pitch != y.pitch ||
		    !pitch || uv.offset % pitch)
			return false;
		height = uv.offset / pitch;
		return w >= MIN_SIZE && w <= MAX_WIDTH && !(w & 1) && pitch >= w &&
		       f->height >= (int)MIN_SIZE && (unsigned int)f->height <= height &&
		       height <= MAX_HEIGHT && !(height & 1);
	}

public:
	explicit SunxiDeinterlacer(Service service) : m_service(std::move(service))
	{
		const char *v = getenv("DREAMVIDEOD_DEINTERLACE");
		m_off = v && !strcmp(v, "0");
	}

	/*
	 * The stream starts over (a zap, a seek, a stop): the next picture has
	 * no picture before it. The session goes with it. Its field buffers
	 * and the pictures of the decoder it holds, and with them the picture
	 * pool of the decoder, stayed while progressive services followed:
	 * 85 MB after a 1080i service, which a UHD one needs on a box with
	 * 1 GB. Fields on the screen keep their buffers until the kernel gives
	 * them back; the next interlaced picture opens a new session.
	 */
	void reset()
	{
		dropSession();
		m_failures = 0;
	}

	/*
	 * Interlaced picture @src with @pts and @duration to the hardware, the
	 * fields that are ready in @out: those of the picture before, of @src
	 * for the first picture of a sequence, none for the second; false:
	 * show @src as it is
	 */
	bool run(const AVFrame *src, int64_t pts, int64_t duration, Field out[2])
	{
		out[0] = out[1] = Field();
		unsigned int height;
		if (m_off || m_noDevice || !fits(src, height))
			return false;
		const AVDRMFrameDescriptor *desc =
			reinterpret_cast<const AVDRMFrameDescriptor *>(src->data[0]);
		unsigned int pitch = desc->layers[0].planes[0].pitch;
		bool topFirst = src->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST;
		if (m_s && (m_s->width != (unsigned int)src->width || m_s->height != height ||
			    m_s->pitch != pitch || m_s->topFirst != topFirst))
			dropSession();
		if (!m_s && !open(src->width, height, pitch, topFirst)) {
			dropSession();
			if (!m_noDevice && ++m_failures >= MAX_FAILURES) {
				LOG("deinterlacer (H6) failed %u times, off", m_failures);
				m_off = true;
			}
			return false;
		}
		/* fields the kernel still shows come back first */
		for (int i = 0; i < 100 && m_s->queuedCaptures() < 2 && !g_quit; i++) {
			m_service();
			if (m_s->queuedCaptures() < 2)
				usleep(5000);
		}
		if (m_s->queuedCaptures() < 2) {
			DBG("deinterlacer: no free field buffer");
			return false;
		}
		Stage stage = m_s->stage;
		if (stage == START)
			restartOutput();
		unsigned int idx[2];
		if (!submit(src) || !collect(idx)) {
			if (++m_failures >= MAX_FAILURES) {
				LOG("deinterlacer (H6) failed %u times, "
				    "interlaced pictures go out field by field", m_failures);
				m_off = true;
				dropSession();
			} else if (m_s) {
				m_s->stage = START;
			}
			return false;
		}
		m_failures = 0;
		Meta &cur = m_s->last;
		/* whose fields came out: of @src at the start, else of the one before */
		Meta shown = cur;
		cur.width = src->width;
		cur.height = src->height;
		cur.crop_left = src->crop_left;
		cur.crop_top = src->crop_top;
		cur.crop_right = src->crop_right;
		cur.crop_bottom = src->crop_bottom;
		cur.sar = src->sample_aspect_ratio;
		cur.pts = pts;
		cur.duration = duration;
		m_s->stage = stage == START ? REPEAT : RUN;
		if (stage == START)
			shown = cur;
		if (stage == REPEAT) {
			m_s->queueCapture(idx[0]);
			m_s->queueCapture(idx[1]);
			return true;
		}
		int64_t half = shown.duration / 2;
		out[0].frame = field(idx[0], shown);
		out[1].frame = field(idx[1], shown);
		if (!out[0].frame || !out[1].frame) {
			av_frame_free(&out[0].frame);
			av_frame_free(&out[1].frame);
			return true;
		}
		out[0].pts = shown.pts;
		out[0].duration = (uint32_t)half;
		out[1].pts = shown.pts == NOPTS ? NOPTS : (shown.pts + half) & PTS_MASK;
		out[1].duration = (uint32_t)(shown.duration - half);
		return true;
	}
};

class Decoder
{
	Device &m_dev;

	AVCodecID m_codec = AV_CODEC_ID_NONE;
	bool m_failed = false;
	/* dreamvideo_state.transfer: what the player knows from the container */
	unsigned int m_transfer = 0;
	/* AVS: amvdec over plain V4L2, without FFmpeg */
	bool m_avs = false;
	AvsDecoder m_avsDec{[this](AVFrame *f, int64_t pts) { outputAvs(f, pts); },
			    [this]() { m_dev.reclaim(); }};
	/* interlaced pictures: two progressive ones of the fields, on the H6
	 * deinterlacer or else on the one of GXBB/GXL */
	SunxiDeinterlacer m_sunxiDi{[this]() { m_dev.reclaim(); }};
	Deinterlacer m_di{[this]() { m_dev.reclaim(); }};
	/* FFmpeg decodes on the CPU, pictures go out through the pool */
	bool m_software = false;
	SoftwarePool m_pool;
	/* a picture of dvbmediasink behind its BCMV header, its size and PTS */
	std::vector<uint8_t> m_unit;
	size_t m_unitSize = 0;
	int64_t m_unitPts = NOPTS;
	bool m_unitStart = false;
	AVBufferRef *m_hw = nullptr;
	AVCodecParserContext *m_parser = nullptr;
	AVCodecContext *m_ctx = nullptr;
	AVPacket *m_pkt = nullptr;
	AVFrame *m_frame = nullptr;

	/* PES reassembly */
	bool m_inPes = false;
	int m_cc = -1;
	int64_t m_pesPts = NOPTS;

	/* timing of the output */
	int64_t m_lastPts = NOPTS;
	/* the picture period seen in the PTS, for streams without a usable rate */
	int64_t m_ptsPeriod = 0;
	unsigned int m_noPts = 0;
	unsigned int m_measuredRate = 0, m_rateCandidate = 0;
	/* pictures over a second of PTS, for the rate */
	int64_t m_windowStart = NOPTS;
	unsigned int m_windowCount = 0;
	uint32_t m_clearSeq = 0;

	/* access units sent since the last picture came out */
	unsigned int m_sinceFrame = 0;
	/* catching up (g_catchUpUs): VP8/VP9 wait for a key frame */
	bool m_catchUp = false;
	/* the error of the kernel counts from this picture shown on: the
	 * first of a new stream, or the key frame that ended a catch up */
	uint32_t m_lateFrom = 0;
	/* pictures decoded since the last one left out, 8K */
	unsigned int m_sinceSkip = 0;
	unsigned int m_ioErrors = 0;

	/* what the player was told */
	bool m_infoSent = false;
	dreamvideo_info m_info = {};

	/* MPEG-1/2 sequence end: a still picture comes out at once */
	uint32_t m_startCode = 0xffffffff;

	static enum AVPixelFormat getFormat(AVCodecContext *, const enum AVPixelFormat *fmts)
	{
		for (const enum AVPixelFormat *p = fmts; *p != AV_PIX_FMT_NONE; p++)
			if (*p == AV_PIX_FMT_DRM_PRIME)
				return *p;
		LOG("no hardware decoding for this stream");
		return AV_PIX_FMT_NONE;
	}

	bool open()
	{
		if (m_ctx)
			return true;
		if (m_failed || m_codec == AV_CODEC_ID_NONE)
			return false;
		const AVCodec *codec = avcodec_find_decoder(m_codec);
		if (!codec) {
			LOG("no decoder for %s", avcodec_get_name(m_codec));
			m_failed = true;
			return false;
		}
		if (m_software) {
			m_ctx = avcodec_alloc_context3(codec);
			if (!m_ctx) {
				m_failed = true;
				return false;
			}
			m_ctx->thread_count = 4;
			m_ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
			m_ctx->pkt_timebase = AVRational{1, 90000};
			/* MPEG-4 Part 2 is a plain elementary stream */
			if (!bcmvCodec(m_codec)) {
				m_parser = av_parser_init(m_codec);
				if (!m_parser) {
					LOG("no parser for %s", codec->name);
					close();
					m_failed = true;
					return false;
				}
			}
			int ret = avcodec_open2(m_ctx, codec, nullptr);
			if (ret < 0) {
				LOG("cannot open %s: %s", codec->name, avErr(ret).c_str());
				close();
				m_failed = true;
				return false;
			}
			LOG("decoding %s in software", codec->name);
			return true;
		}
		if (!m_hw) {
			int ret = av_hwdevice_ctx_create(&m_hw, AV_HWDEVICE_TYPE_V4L2REQUEST,
							 nullptr, nullptr, 0);
			if (ret < 0) {
				LOG("no V4L2 request decoder: %s", avErr(ret).c_str());
				m_failed = true;
				return false;
			}
		}
		/* VP8 and VP9 come picture by picture behind a BCMV header */
		if (!bcmvCodec(m_codec))
			m_parser = av_parser_init(m_codec);
		m_ctx = avcodec_alloc_context3(codec);
		if ((!m_parser && !bcmvCodec(m_codec)) || !m_ctx) {
			close();
			m_failed = true;
			return false;
		}
		m_ctx->hw_device_ctx = av_buffer_ref(m_hw);
		m_ctx->get_format = getFormat;
		m_ctx->thread_count = g_hwThreads;
		if (g_hwThreads > 1)
			m_ctx->thread_type = FF_THREAD_FRAME;
		m_ctx->pkt_timebase = AVRational{1, 90000};
		int ret = avcodec_open2(m_ctx, codec, nullptr);
		if (ret < 0) {
			LOG("cannot open %s: %s", codec->name, avErr(ret).c_str());
			close();
			m_failed = true;
			return false;
		}
		LOG("decoding %s", codec->name);
		return true;
	}

	void close()
	{
		if (m_parser)
			av_parser_close(m_parser);
		m_parser = nullptr;
		avcodec_free_context(&m_ctx);
		m_sinceFrame = 0;
		m_ioErrors = 0;
	}

	/*
	 * The rate the stream signals, if it is one a video can have: x264 in
	 * MP4 with a variable rate writes a VUI tick of 1/180000 s (90000 fps).
	 */
	static bool usableRate(AVRational rate)
	{
		return rate.num > 0 && rate.den > 0 &&
		       av_cmp_q(rate, AVRational{1, 1}) >= 0 &&
		       av_cmp_q(rate, AVRational{240, 1}) <= 0;
	}

	AVRational frameRate() const
	{
		return m_ctx ? m_ctx->framerate : m_avsDec.m_rate;
	}

	/* the picture period in 90 kHz ticks, 0 if not known yet */
	int64_t period() const
	{
		AVRational rate = frameRate();
		if (usableRate(rate))
			return av_rescale(90000, rate.den, rate.num);
		return m_ptsPeriod;
	}

	int64_t frameDuration(const AVFrame *f) const
	{
		int64_t d = period();
		/* 3:2 pulldown and field repeats */
		return d + d * f->repeat_pict / 2;
	}

	/* the rate in millihertz for the player and the refresh rate switch */
	unsigned int reportRate() const
	{
		AVRational rate = frameRate();
		if (usableRate(rate))
			return av_rescale(1000, rate.num, rate.den);
		return m_measuredRate;
	}

	/* a period in 90 kHz ticks as one of the broadcast and film rates */
	static unsigned int snapRate(unsigned int mhz)
	{
		static const unsigned int rates[] = {
			23976, 24000, 25000, 29970, 30000, 48000, 50000, 59940, 60000,
		};
		/* the nearest within 0.5 %: 30 and 29.97 fps are both that close */
		unsigned int best = 0, bestDiff = 0;
		for (unsigned int r : rates) {
			unsigned int diff = mhz > r ? mhz - r : r - mhz;
			if (diff * 200 < r && (!best || diff < bestDiff)) {
				best = r;
				bestDiff = diff;
			}
		}
		return best;
	}

	/*
	 * Pictures come out in display order: the PTS steps give the period
	 * of pictures without a PTS. The rate counts the pictures over a
	 * second of PTS: the millisecond stamps of Matroska (33, 33, 34 ms at
	 * 30 fps) average out there, a moving average of the steps wavers
	 * between 29.97 and 30. A variable rate (a slow title card ahead of
	 * the film) moves it, so the rate reported is a standard rate that
	 * two seconds in a row gave.
	 */
	void measurePeriod(int64_t pts)
	{
		if (pts == NOPTS || m_lastPts == NOPTS) {
			m_windowStart = pts;
			m_windowCount = 0;
			return;
		}
		int64_t d = (pts - m_lastPts) & PTS_MASK;
		/* 240 Hz to 4 Hz; a jump or a reordered stamp is no period */
		if (d < 375 || d > 22500) {
			m_windowStart = pts;
			m_windowCount = 0;
			return;
		}
		m_ptsPeriod = m_ptsPeriod ? (m_ptsPeriod * 7 + d + 4) / 8 : d;
		if (m_windowStart == NOPTS) {
			m_windowStart = m_lastPts;
			m_windowCount = 0;
		}
		m_windowCount++;
		int64_t span = (pts - m_windowStart) & PTS_MASK;
		if (span < 90000)
			return;
		unsigned int rate = snapRate((unsigned int)(90000000LL * m_windowCount / span));
		m_windowStart = pts;
		m_windowCount = 0;
		if (rate && rate == m_rateCandidate)
			m_measuredRate = rate;
		m_rateCandidate = rate;
	}

	void report(const AVFrame *f)
	{
		dreamvideo_info info = {};
		int w = f->width - (int)f->crop_left;
		int h = f->height - (int)f->crop_top;
		info.width = w;
		info.height = h;
		AVRational sar = f->sample_aspect_ratio;
		if (sar.num <= 0 || sar.den <= 0)
			sar = AVRational{1, 1};
		AVRational dar;
		av_reduce(&dar.num, &dar.den, (int64_t)w * sar.num, (int64_t)h * sar.den, 1 << 16);
		info.aspect_num = dar.num;
		info.aspect_den = dar.den;
		/* video_format_t: 4:3 or 16:9 for the player */
		info.aspect = (int64_t)dar.num * 100 < (int64_t)dar.den * 155 ?
			VIDEO_FORMAT_4_3 : VIDEO_FORMAT_16_9;
		info.frame_rate = reportRate();
		info.progressive = !(f->flags & AV_FRAME_FLAG_INTERLACED);
		int trc = f->color_trc;
#ifdef DREAMVIDEO_TRANSFER_UNKNOWN
		/*
		 * VP9 does not signal it: HDR10 and HLG then by the container,
		 * as the player (dvbmediasink) knows it
		 */
		if (trc == AVCOL_TRC_UNSPECIFIED) {
			if (m_transfer == DREAMVIDEO_TRANSFER_PQ)
				trc = AVCOL_TRC_SMPTE2084;
			else if (m_transfer == DREAMVIDEO_TRANSFER_HLG)
				trc = AVCOL_TRC_ARIB_STD_B67;
		}
#endif
		switch (trc) {
		case AVCOL_TRC_SMPTE2084:
			info.gamma = 2;
			break;
		case AVCOL_TRC_ARIB_STD_B67:
			info.gamma = 3;
			break;
		default:
			info.gamma = 0;
		}
		if (m_infoSent && !memcmp(&info, &m_info, sizeof(info)))
			return;
		LOG("%dx%d aspect %d:%d %u.%03u fps %s%s", w, h, dar.num, dar.den,
		    info.frame_rate / 1000, info.frame_rate % 1000,
		    info.progressive ? "progressive" : "interlaced",
		    info.gamma == 3 ? " HLG" : info.gamma == 2 ? " PQ" : "");
		m_info = info;
		m_infoSent = true;
		m_dev.setInfo(info);
	}

	void output(AVFrame *f)
	{
		int64_t pts = f->best_effort_timestamp;
		if (pts == NOPTS)
			pts = f->pts;
		measurePeriod(pts);
		int64_t dur = frameDuration(f);
		/* pictures without a PTS follow the previous one */
		if (pts == NOPTS && m_lastPts != NOPTS && dur) {
			pts = (m_lastPts + dur) & PTS_MASK;
			if (!m_noPts++)
				DBG("pictures without a PTS, %lld ticks apart", (long long)dur);
		}
		if (pts != NOPTS)
			m_lastPts = pts;
		report(f);
		m_sinceFrame = 0;
		m_dev.waitRoom();
		if (f->flags & AV_FRAME_FLAG_INTERLACED) {
			SunxiDeinterlacer::Field out[2];
			if (m_sunxiDi.run(f, pts, dur, out)) {
				for (SunxiDeinterlacer::Field &o : out) {
					if (!o.frame)
						continue;
					m_dev.queue(o.frame, o.pts, o.duration, m_clearSeq);
					/* the kernel holds its own reference */
					av_frame_free(&o.frame);
				}
				return;
			}
			AVFrame *field[2];
			if (m_di.run(f, field)) {
				/* the first is the second field of the picture before */
				int64_t half = dur / 2;
				if (field[0])
					m_dev.queue(field[0], pts == NOPTS ? NOPTS :
						    (pts - half) & PTS_MASK, (uint32_t)half,
						    m_clearSeq);
				m_dev.queue(field[1], pts, (uint32_t)(dur - half), m_clearSeq);
				/* the kernel holds its own references */
				av_frame_free(&field[0]);
				av_frame_free(&field[1]);
				return;
			}
		}
		m_dev.queue(f, pts, (uint32_t)dur, m_clearSeq);
	}

	/* an AVS picture, PTS as the decoder returned it */
	void outputAvs(AVFrame *f, int64_t pts)
	{
		f->pts = pts;
		f->best_effort_timestamp = pts;
		output(f);
	}

	void receive()
	{
		for (;;) {
			int ret = avcodec_receive_frame(m_ctx, m_frame);
			if (ret < 0)
				break;
			if ((m_frame->flags & AV_FRAME_FLAG_CORRUPT) ||
			    m_frame->decode_error_flags)
				m_corrupt++;
			if (m_frame->format == AV_PIX_FMT_DRM_PRIME) {
				fitFrame(m_frame);
				output(m_frame);
			} else if (m_software) {
				AVFrame *out = softwareFrame();
				if (out)
					output(out);
				av_frame_free(&out);
			}
			av_frame_unref(m_frame);
		}
	}

	/*
	 * The decoder of the A523 gives 8K at half the size: the frame has the
	 * size of the stream then, the buffer the one of the frames context.
	 */
	void fitFrame(AVFrame *f)
	{
		if (!f->hw_frames_ctx)
			return;
		const AVHWFramesContext *hw =
			reinterpret_cast<const AVHWFramesContext *>(f->hw_frames_ctx->data);
		if (hw->width <= 0 || f->width <= hw->width)
			return;
		int div = (f->width + hw->width - 1) / hw->width;
		if (!m_scaledLogged)
			LOG("%dx%d, shown from %dx%d", f->width, f->height, hw->width, hw->height);
		m_scaledLogged = true;
		f->width /= div;
		f->height /= div;
		f->crop_left /= div;
		f->crop_top /= div;
	}

	/* the picture in a pool buffer, once the kernel gave one back */
	AVFrame *softwareFrame()
	{
		for (int i = 0; i < 100 && !g_quit; i++) {
			AVFrame *out = m_pool.convert(m_frame);
			if (out)
				return out;
			m_dev.waitRoom();
			m_dev.reclaim();
			if (m_dev.inflight() == 0)
				return nullptr;
		}
		return nullptr;
	}

	/*
	 * dvbmediasink writes each VP8 and VP9 picture behind a header:
	 * "BCMV", the size of the picture plus 10 (32 bit, big endian), two
	 * bytes, the picture. VP8 comes as one PES, VP9 in PES of 32 KiB, each
	 * VP9 picture followed by a PES of padding with a BRCM tag in its
	 * header. Data outside a picture goes.
	 */
	void onUnit(const uint8_t *p, size_t len, int64_t pts, bool start)
	{
		if (start && len >= 10 && !memcmp(p, "BCMV", 4)) {
			uint32_t size = ((uint32_t)p[4] << 24) | (p[5] << 16) | (p[6] << 8) | p[7];
			if (!m_unit.empty())
				DBG("picture cut short at %zu of %zu bytes", m_unit.size(), m_unitSize);
			m_unit.clear();
			m_unitSize = size > 10 ? size - 10 : 0;
			m_unitPts = pts;
			p += 10;
			len -= 10;
		}
		if (!m_unitSize)
			return;
		if (m_unitPts == NOPTS)
			m_unitPts = pts;
		size_t take = std::min(len, m_unitSize - m_unit.size());
		m_unit.insert(m_unit.end(), p, p + take);
		if (m_unit.size() >= m_unitSize) {
			decode(m_unit.data(), (int)m_unitSize, m_unitPts);
			m_unit.clear();
			m_unitSize = 0;
			m_unitPts = NOPTS;
		}
	}

	/* the pictures go up more than @us late */
	bool late(int us)
	{
		dreamvideo_status s;

		if (!g_catchUpUs || ioctl(m_dev.fd(), DREAMVIDEO_GET_STATUS, &s) < 0 ||
		    !s.sync || (int32_t)(s.shown - m_lateFrom) < 0)
			return false;
		return s.last_error_us < -us;
	}

	/* the next picture to come out is the first one that counts */
	void lateFromNext()
	{
		dreamvideo_status s;

		if (ioctl(m_dev.fd(), DREAMVIDEO_GET_STATUS, &s) == 0)
			m_lateFrom = s.shown + s.queued + 1;
	}

	/* false: the access unit goes undecoded, to catch up */
	bool catchUp(const uint8_t *data, int size)
	{
		if (!m_ctx)
			return true;
		if (bcmvCodec(m_codec)) {
			if (keyFrame(m_codec, data, size)) {
				if (m_catchUp) {
					m_catchUp = false;
					lateFromNext();
				}
				return true;
			}
			if (!m_catchUp && late(g_catchUpUs)) {
				m_catchUp = true;
				DBG("late, decoding key frames only");
			}
			if (m_catchUp)
				m_skipped++;
			return !m_catchUp;
		}
		if (m_codec == AV_CODEC_ID_HEVC && m_ctx->width > 4096) {
			int type = hevcSliceType(data, size);

			m_sinceSkip++;
			/* below 16 the even ones: no picture refers to it */
			if (type < 0 || type >= 16 || (type & 1) || !late(WIDE_LATE_US) ||
			    (m_sinceSkip <= WIDE_GAP && !late(WIDE_VERY_LATE_US)))
				return true;
			m_sinceSkip = 0;
			m_skipped++;
			return false;
		}
		AVDiscard skip = late(g_catchUpUs) ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
		if (skip != m_ctx->skip_frame)
			DBG("late: %s", skip == AVDISCARD_NONREF ?
			    "dropping pictures no other one refers to" : "caught up");
		m_ctx->skip_frame = skip;
		return true;
	}

	void decode(const uint8_t *data, int size, int64_t pts)
	{
		if (!catchUp(data, size))
			return;
		m_pkt->data = const_cast<uint8_t *>(data);
		m_pkt->size = size;
		m_pkt->pts = pts;
		m_pkt->dts = NOPTS;
		int ret;
		do {
			ret = avcodec_send_packet(m_ctx, m_pkt);
			if (ret == AVERROR(EAGAIN))
				receive();
		} while (ret == AVERROR(EAGAIN) && !g_quit);
		if (ret < 0 && ret != AVERROR(EAGAIN))
			DBG("decode: %s", avErr(ret).c_str());
		if (ret == AVERROR(EIO))
			m_ioErrors++;
		else if (ret >= 0)
			m_ioErrors = 0;
		m_sinceFrame++;
		receive();
		av_packet_unref(m_pkt);
	}

	/* elementary stream data, @pts for its first byte */
	void parse(const uint8_t *data, size_t len, int64_t pts)
	{
		while (len > 0 || !data) {
			uint8_t *out = nullptr;
			int outSize = 0;
			int used = av_parser_parse2(m_parser, m_ctx, &out, &outSize, data,
						    data ? (int)len : 0, pts, NOPTS, 0);
			if (used < 0)
				break;
			if (data) {
				data += used;
				len -= used;
				pts = NOPTS;
			}
			if (outSize > 0)
				decode(out, outSize, m_parser->pts);
			if (!data || (used == 0 && outSize == 0))
				break;
		}
	}

	/* everything decoded comes out, then the decoder takes new data */
	void drain()
	{
		if (!m_parser)
			return;
		parse(nullptr, 0, NOPTS);
		avcodec_send_packet(m_ctx, nullptr);
		receive();
		avcodec_flush_buffers(m_ctx);
		av_parser_close(m_parser);
		m_parser = av_parser_init(m_codec);
	}

	void onPayload(const uint8_t *p, size_t len, int64_t pts, bool start = false)
	{
		if (m_avs) {
			m_avsDec.payload(p, len, pts, start);
			if (m_avsDec.failed() || m_avsDec.m_sincePicture > STALL_UNITS) {
				LOG("AVS: no picture from %u PES, the decoder starts again",
				    m_avsDec.m_sincePicture);
				m_avsDec.reset();
			}
			return;
		}
		if (!open())
			return;
		if (bcmvCodec(m_codec)) {
			onUnit(p, len, pts, start);
			checkStall();
			return;
		}
		bool seqEnd = false;
		if (m_codec == AV_CODEC_ID_MPEG2VIDEO || m_codec == AV_CODEC_ID_MPEG1VIDEO) {
			for (size_t i = 0; i < len; i++) {
				m_startCode = (m_startCode << 8) | p[i];
				if (m_startCode == 0x000001b7)
					seqEnd = true;
			}
		}
		parse(p, len, pts);
		if (seqEnd)
			drain();
		checkStall();
	}

	void checkStall()
	{
		if (m_ioErrors >= IO_ERRORS) {
			LOG("the decoder failed %u times, it starts again", m_ioErrors);
		} else if (m_sinceFrame > STALL_UNITS) {
			LOG("no picture from %u access units, the decoder starts again",
			    m_sinceFrame);
		}
		if (m_ioErrors >= IO_ERRORS || m_sinceFrame > STALL_UNITS) {
			/* not from inside parse(), which still uses the parser */
			close();
			av_buffer_unref(&m_hw);
			reset();
		}
	}

	/* a PES starts in this packet */
	bool onPes(const uint8_t *p, size_t len)
	{
		if (len < 9 || p[0] || p[1] || p[2] != 1)
			return false;
		size_t hlen = 9 + p[8];
		if (hlen > len)
			return false;
		m_pesPts = NOPTS;
		if ((p[7] & 0x80) && p[8] >= 5)
			m_pesPts = ((int64_t)(p[9] & 0x0e) << 29) | (p[10] << 22) |
				   ((p[11] & 0xfe) << 14) | (p[12] << 7) | (p[13] >> 1);
		if (len > hlen) {
			onPayload(p + hlen, len - hlen, m_pesPts, true);
			m_pesPts = NOPTS;
		} else if (m_avs) {
			/* the PES starts with the next packet: send the last one */
			m_avsDec.flush();
		} else if (bcmvCodec(m_codec)) {
			/* the next packet starts the picture */
			m_unitStart = true;
		}
		return true;
	}

public:
	/* with -d: breaks in the continuity counter, pictures the decoder
	 * flagged as damaged
	 */
	unsigned int m_ccBreaks = 0, m_corrupt = 0;
	bool m_scaledLogged = false;
	/* VP8/VP9 pictures left out to catch up */
	unsigned int m_skipped = 0;

	explicit Decoder(Device &dev) : m_dev(dev)
	{
		m_pkt = av_packet_alloc();
		m_frame = av_frame_alloc();
	}

	~Decoder()
	{
		close();
		av_buffer_unref(&m_hw);
		av_packet_free(&m_pkt);
		av_frame_free(&m_frame);
	}

	void setStreamType(unsigned int type)
	{
		AVCodecID codec = streamCodec(type);
		if (codec == m_codec)
			return;
		close();
		m_avsDec.reset();
		m_codec = codec;
		m_software = softwareCodec(codec);
		m_avs = codec == AV_CODEC_ID_CAVS;
		m_failed = false;
		if (codec == AV_CODEC_ID_NONE)
			LOG("stream type %u not supported", type);
		reset();
	}

	/* the transfer the player knows, for a stream without one (VP9) */
	void setTransfer(unsigned int transfer)
	{
		m_transfer = transfer;
	}

	/* AVS pictures come out while no data goes in */
	void poll()
	{
		if (m_avs)
			m_avsDec.poll();
	}

	/* the stream starts over: a zap, a seek, a stop */
	void reset()
	{
		m_avsDec.reset();
		m_sunxiDi.reset();
		m_di.reset();
		if (m_ctx) {
			avcodec_flush_buffers(m_ctx);
			m_ctx->skip_frame = AVDISCARD_DEFAULT;
		}
		m_catchUp = false;
		lateFromNext();
		if (m_parser) {
			av_parser_close(m_parser);
			m_parser = av_parser_init(m_codec);
		}
		m_inPes = false;
		m_cc = -1;
		m_pesPts = NOPTS;
		m_lastPts = NOPTS;
		m_ptsPeriod = 0;
		m_noPts = 0;
		m_measuredRate = m_rateCandidate = 0;
		m_windowStart = NOPTS;
		m_windowCount = 0;
		m_startCode = 0xffffffff;
		m_infoSent = false;
		m_sinceFrame = 0;
		m_unit.clear();
		m_unitSize = 0;
		m_unitPts = NOPTS;
		m_unitStart = false;
	}

	void setClearSeq(uint32_t seq) { m_clearSeq = seq; }

	void feed(const uint8_t *data, size_t n)
	{
		for (; n >= TS_SIZE; data += TS_SIZE, n -= TS_SIZE) {
			const uint8_t *ts = data;
			if (ts[0] != 0x47 || (ts[1] & 0x80))
				continue;
			int afc = (ts[3] >> 4) & 3;
			if (!(afc & 1))
				continue;
			int cc = ts[3] & 0x0f;
			if (m_cc >= 0 && cc != ((m_cc + 1) & 0x0f) && cc != m_cc) {
				m_inPes = false;
				m_ccBreaks++;
			}
			m_cc = cc;
			size_t off = 4;
			if (afc & 2)
				off += 1 + ts[4];
			if (off >= TS_SIZE)
				continue;
			const uint8_t *p = ts + off;
			size_t len = TS_SIZE - off;
			if (ts[1] & 0x40) {
				m_inPes = onPes(p, len);
			} else if (m_inPes) {
				/* a PES header alone in its packet leaves the PTS
				 * to the payload that follows */
				onPayload(p, len, m_pesPts, m_unitStart);
				m_unitStart = false;
				m_pesPts = NOPTS;
			}
		}
	}
};

static void onSignal(int)
{
	g_quit = 1;
}

int main(int argc, char **argv)
{
	const char *path = "/dev/dvb/adapter0/video0";
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-d"))
			g_debug = true;
		else
			path = argv[i];
	}
	openlog("dreamvideod", LOG_PID, LOG_DAEMON);
	g_dumpPath = getenv("DREAMVIDEOD_DUMP");
	if (const char *v = getenv("DREAMVIDEOD_CATCHUP_MS"))
		g_catchUpUs = (int)strtol(v, nullptr, 10) * 1000;
	if (const char *v = getenv("DREAMVIDEOD_HWTHREADS"))
		g_hwThreads = std::max(1, (int)strtol(v, nullptr, 10));
	if (const char *v = getenv("DREAMVIDEOD_ESDUMP"))
		g_esDump = fopen(v, "wb");
	if (const char *v = getenv("DREAMVIDEOD_INFLIGHT"))
		MAX_INFLIGHT = strtoul(v, nullptr, 10);
	signal(SIGTERM, onSignal);
	signal(SIGINT, onSignal);
	av_log_set_level(g_debug ? AV_LOG_WARNING : AV_LOG_QUIET);
	if (const char *v = getenv("DREAMVIDEOD_AVLOG"))
		av_log_set_level(atoi(v));

	int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		LOG("open %s: %m", path);
		return 1;
	}
	/* the display may come up after the service starts */
	for (int tries = 0; ioctl(fd, DREAMVIDEO_SERVICE) < 0; tries++) {
		if (errno != ENODEV || tries >= 30 || g_quit) {
			LOG("%s: cannot serve: %m", path);
			return 1;
		}
		sleep(1);
	}
	LOG("serving %s", path);

	Device dev(fd);
	Decoder dec(dev);
	dreamvideo_state state = {};
	bool playing = false;
	uint32_t clearSeq = 0;
	/*
	 * Small reads: the queue limit is checked before each read, and one
	 * read of many packets can carry several pictures past it.
	 */
	size_t readPackets = 32;
	if (const char *v = getenv("DREAMVIDEOD_READ"))
		readPackets = strtoul(v, nullptr, 10);
	/*
	 * The parser reads up to 8 bytes past the payload it is given (its
	 * start code search): zero padding behind the last packet
	 */
	size_t readSize = TS_SIZE * (readPackets ? readPackets : 32);
	std::vector<uint8_t> buf(readSize + AV_INPUT_BUFFER_PADDING_SIZE);
	/* a restarted service joins a stream that already plays */
	bool changed = true;
	time_t statusAt = time(nullptr);

	while (!g_quit) {
		/* with -d: the presentation counters of the kernel every 2 s */
		if (g_debug && time(nullptr) - statusAt >= 2) {
			dreamvideo_status s;
			statusAt = time(nullptr);
			if (ioctl(fd, DREAMVIDEO_GET_STATUS, &s) == 0)
				DBG("status queued %u inflight %zu shown %u late %u resyncs %u error %d us sync %u",
				    s.queued, dev.inflight(), s.shown, s.late, s.resyncs,
				    s.last_error_us, s.sync);
			/* packets the kernel FIFO lost; a new state is handled below */
			dreamvideo_state st;
			if (ioctl(fd, DREAMVIDEO_GET_STATE, &st) == 0) {
				if (st.seq != state.seq)
					changed = true;
				DBG("loss overflows %u ccbreaks %u corrupt %u skipped %u",
				    st.overflows, dec.m_ccBreaks, dec.m_corrupt, dec.m_skipped);
			}
		}
		/* in a freeze and with enough pictures queued the data waits */
		bool room = dev.inflight() < MAX_INFLIGHT;
		short events = POLLPRI | POLLOUT;
		if (room && state.play_state == VIDEO_PLAYING)
			events |= POLLIN;
		struct pollfd pfd = {fd, events, 0};
		if (!changed && poll(&pfd, 1, 1000) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (pfd.revents & POLLOUT)
			dev.reclaim();
		dec.poll();
		if (changed || (pfd.revents & POLLPRI)) {
			changed = false;
			dreamvideo_state st;
			if (ioctl(fd, DREAMVIDEO_GET_STATE, &st) == 0) {
				DBG("state seq %u play %u source %u type %u clear %u ff %d slow %d",
				    st.seq, st.play_state, st.source, st.stream_type,
				    st.clear_seq, st.fast_forward, st.slow_motion);
				if (!state.seq)
					clearSeq = st.clear_seq - 1;
				dec.setStreamType(st.stream_type);
#ifdef DREAMVIDEO_TRANSFER_UNKNOWN
				dec.setTransfer(st.transfer);
#endif
				if (st.clear_seq != clearSeq) {
					clearSeq = st.clear_seq;
					dec.reset();
					dec.setClearSeq(clearSeq);
					dev.reclaim();
				}
				if (st.play_state == VIDEO_STOPPED && playing)
					dec.reset();
				playing = st.play_state == VIDEO_PLAYING;
				state = st;
			}
		}
		if ((pfd.revents & POLLIN) && playing && room) {
			ssize_t n = read(fd, buf.data(), readSize);
			if (n > 0)
				dec.feed(buf.data(), n);
			dev.reclaim();
		}
	}
	LOG("stopped");
	close(fd);
	return 0;
}
