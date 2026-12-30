/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Video decoder library for the HiSilicon SDK (HI_UNF_AVPLAY_RegisterVcodecLib). FFmpeg decodes what the
 * hardware does not support, for example 4:2:2. Output, deinterlacing and synchronisation stay in the SDK.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <arm_neon.h>
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
#include "hi_type.h"
#include "hi_unf_video.h"
#include "hi_video_codec.h"
#include "hv-ffmpeg.h"

#define INSTANCES 8
#define THREADS 4
#define STRIDE_ALIGN 64
#define MAX_WIDTH 1920
#define MAX_HEIGHT 1088
#define PICTURES 12		/* decoded in advance, for scenes that take longer */
#define PACKETS 16
#define ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))

struct entry { AVPacket *packet; struct entry *next; };

struct decoder {
	/* The thread decodes in advance. The lock is for everything it shares with the player: the queues and the flags.
	 * The codec belongs to the thread, the parser to the player. */
	pthread_mutex_t lock;
	pthread_cond_t changed;
	pthread_t thread;
	int used, configured, running, stop, flush, end, drained, copying;
	struct hv_ffmpeg_attr attr;
	struct hv_ffmpeg_attr *source;	/* of the player, for clock and format */
	uint8_t *extradata;
	AVCodecContext *codec, *parser_codec;
	AVCodecParserContext *parser;
	AVFrame *ready[PICTURES];
	unsigned ready_first, ready_count, packets;
	struct SwsContext *scaler;
	struct entry *first, **last;
	uint8_t *input;
	size_t input_size;
	int64_t next_pts;		/* in ms, AV_NOPTS_VALUE: unknown */
	unsigned rate;			/* 1/1000 Hz */
	unsigned width, height, aspect_width, aspect_height, progressive;
	int speed;			/* 1000: normal */
	int64_t last_pts;		/* of the last picture, in ms */
	/* load, see balance() */
	int level, waited;
	enum AVDiscard filter, skip;
	unsigned total, reduced, since_reset;
	int lead_full, lead_min;	/* ms before the sound: with full buffers, smallest one */
	int64_t start, start_pts, report;
};
static struct decoder decoders[INSTANCES];
static pthread_mutex_t decoders_lock = PTHREAD_MUTEX_INITIALIZER;

static void drop_packets(struct decoder *d)
{
	while (d->first) {
		struct entry *e = d->first;
		d->first = e->next; av_packet_free(&e->packet); free(e);
	}
	d->last = &d->first; d->packets = 0;
}

static AVFrame *take_picture(struct decoder *d)
{
	AVFrame *frame;
	if (!d->ready_count) return NULL;
	frame = d->ready[d->ready_first]; d->ready_first = (d->ready_first + 1) % PICTURES; d->ready_count--;
	pthread_cond_broadcast(&d->changed);
	return frame;
}

static void drop_pictures(struct decoder *d)
{
	AVFrame *frame;
	while ((frame = take_picture(d))) av_frame_free(&frame);
}

/* What the decoder leaves out if the processor is too slow */
enum { ALL, NO_FILTER, NO_B, ONLY_KEY };

static int64_t now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void set_level(struct decoder *d, int level)
{
	static const enum AVDiscard filter[] = {AVDISCARD_DEFAULT, AVDISCARD_NONREF, AVDISCARD_ALL, AVDISCARD_ALL};
	static const enum AVDiscard frame[] = {AVDISCARD_DEFAULT, AVDISCARD_DEFAULT, AVDISCARD_NONREF, AVDISCARD_NONKEY};
	d->level = level;
	d->filter = filter[level]; d->skip = frame[level];
}

/* The clock starts again: no picture is late now. */
static void on_time(struct decoder *d)
{
	d->start_pts = AV_NOPTS_VALUE;
}

/* Called for every picture. The SDK takes pictures until its buffers are full, then the decoder has to wait and the
 * clock starts again. From then on every picture that takes longer than it is shown adds to the delay. The buffers
 * hide some of it. Only as many pictures are left out as needed to stay below that. */
static void balance(struct decoder *d, int64_t pts)
{
	const int64_t now = now_us();
	int64_t late;
	int level;
	d->total++; d->reduced += d->level >= NO_B;
	if (now - d->report > 10000000) {
		if (d->reduced) fprintf(stderr, "ffmpeg video: %s: too slow, reduced for %u of %u pictures, lead %d ms of %d ms\n", d->attr.name, d->reduced, d->total, d->lead_min, d->lead_full);
		d->report = now; d->total = d->reduced = 0; d->lead_min = 5000;
	}
	if (pts == AV_NOPTS_VALUE) return;
	if (d->start_pts == AV_NOPTS_VALUE || pts < d->start_pts) { d->start = now; d->start_pts = pts; }
	late = (now - d->start) / 1000 - (pts - d->start_pts) * 1000 / (d->speed > 0 ? d->speed : 1000);
	if (late < -1000) { on_time(d); late = 0; } /* a gap in the time stamps */
	level = late < 50 ? ALL : late < 90 ? NO_FILTER : NO_B;
	/* The sound is the better clock. The player drops pictures that are late, so they have to come early. */
	if (d->speed == 1000 && d->source->clock_valid) {
		int lead = (int)((unsigned)pts - (unsigned)(now / 1000) - d->source->clock);
		int enough = d->lead_full <= 0 || d->lead_full > 600 ? 300 : d->lead_full / 2;
		if (lead > -5000 && lead < 5000) {
			if (d->waited) d->lead_full = lead;
			if (lead < d->lead_min) d->lead_min = lead;
			level = d->waited || d->since_reset < 25 || lead > enough ? ALL : lead > enough / 2 ? NO_FILTER : NO_B;
		}
	}
	d->since_reset++; d->waited = 0;
	/* without B pictures nothing is left out: only the key pictures, but this is only good for fast forward */
	if (d->speed > 1000 && (d->speed > 4000 || late > (d->level == ONLY_KEY ? 0 : 1000))) level = ONLY_KEY;
	if (level != d->level) set_level(d, level);
}

/* Decodes until PICTURES are ready. */
static void *decode_ahead(void *opaque)
{
	struct decoder *d = opaque;
	AVFrame *frame = av_frame_alloc();
	pthread_mutex_lock(&d->lock);
	while (!d->stop && frame) {
		int result;
		if (d->flush) {
			avcodec_flush_buffers(d->codec);
			d->flush = 0; pthread_cond_broadcast(&d->changed); continue;
		}
		if (d->ready_count == PICTURES) {
			on_time(d); d->waited = 1;
			pthread_cond_wait(&d->changed, &d->lock); continue;
		}
		d->codec->skip_loop_filter = d->filter; d->codec->skip_frame = d->skip;
		pthread_mutex_unlock(&d->lock);
		result = avcodec_receive_frame(d->codec, frame);
		pthread_mutex_lock(&d->lock);
		if (d->flush || d->stop) { av_frame_unref(frame); continue; }
		if (!result) {
			AVFrame *copy = av_frame_alloc();
			if (!copy) { av_frame_unref(frame); continue; }
			av_frame_move_ref(copy, frame);
			balance(d, copy->best_effort_timestamp);
			d->ready[(d->ready_first + d->ready_count++) % PICTURES] = copy;
			pthread_cond_broadcast(&d->changed);
		} else if (result == AVERROR_EOF) {
			avcodec_flush_buffers(d->codec);
			d->end = 0; d->drained = 1; pthread_cond_broadcast(&d->changed);
		} else if (result != AVERROR(EAGAIN)) {
			continue; /* a damaged picture */
		} else if (d->first) {
			struct entry *e = d->first;
			d->first = e->next; if (!d->first) d->last = &d->first;
			d->packets--; pthread_cond_broadcast(&d->changed);
			pthread_mutex_unlock(&d->lock);
			avcodec_send_packet(d->codec, e->packet);
			av_packet_free(&e->packet); free(e);
			pthread_mutex_lock(&d->lock);
		} else if (d->end == 1) {
			d->end = 2;
			pthread_mutex_unlock(&d->lock);
			avcodec_send_packet(d->codec, NULL);
			pthread_mutex_lock(&d->lock);
		} else {
			on_time(d); /* no data: not the fault of the decoder */
			pthread_cond_wait(&d->changed, &d->lock);
		}
	}
	pthread_mutex_unlock(&d->lock);
	av_frame_free(&frame);
	return NULL;
}

/* with the lock, which is open while the thread ends */
static void close_codec(struct decoder *d)
{
	if (d->running) {
		d->stop = 1; pthread_cond_broadcast(&d->changed);
		pthread_mutex_unlock(&d->lock); pthread_join(d->thread, NULL); pthread_mutex_lock(&d->lock);
		d->running = 0;
	}
	while (d->copying) pthread_cond_wait(&d->changed, &d->lock);
	drop_packets(d); drop_pictures(d);
	if (d->parser) av_parser_close(d->parser);
	d->parser = NULL;
	avcodec_free_context(&d->codec); avcodec_free_context(&d->parser_codec);
	sws_freeContext(d->scaler); d->scaler = NULL;
	d->stop = d->flush = d->end = d->drained = 0; d->next_pts = AV_NOPTS_VALUE;
}

static int open_codec(struct decoder *d)
{
	const AVCodec *codec = avcodec_find_decoder_by_name(d->attr.name);
	int result;
	close_codec(d);
	if (!codec) { fprintf(stderr, "ffmpeg video: no decoder %s\n", d->attr.name); return HI_ERR_CODEC_UNSUPPORT; }
	d->codec = avcodec_alloc_context3(codec); d->parser_codec = avcodec_alloc_context3(codec);
	if (!d->codec || !d->parser_codec) { close_codec(d); return HI_ERR_CODEC_NOENOUGHRES; }
	if (d->attr.extradata_length) {
		d->codec->extradata = av_mallocz(d->attr.extradata_length + AV_INPUT_BUFFER_PADDING_SIZE);
		if (!d->codec->extradata) { close_codec(d); return HI_ERR_CODEC_NOENOUGHRES; }
		memcpy(d->codec->extradata, d->extradata, d->attr.extradata_length);
		d->codec->extradata_size = (int)d->attr.extradata_length;
	}
	d->codec->width = d->attr.width; d->codec->height = d->attr.height;
	d->rate = d->attr.rate;
	d->codec->thread_count = THREADS;
	d->codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
	d->codec->pkt_timebase = (AVRational){1, 1000};
	d->codec->flags2 |= AV_CODEC_FLAG2_FAST;
	result = avcodec_open2(d->codec, codec, NULL);
	if (result < 0) {
		fprintf(stderr, "ffmpeg video: %s: %s\n", d->attr.name, av_err2str(result));
		close_codec(d); return HI_ERR_CODEC_OPERATEFAIL;
	}
	if (d->attr.parse) d->parser = av_parser_init(codec->id);
	d->last_pts = AV_NOPTS_VALUE; set_level(d, d->speed > 4000 ? ONLY_KEY : ALL); on_time(d);
	if (pthread_create(&d->thread, NULL, decode_ahead, d)) { close_codec(d); return HI_ERR_CODEC_NOENOUGHRES; }
	d->running = 1;
	fprintf(stderr, "ffmpeg video: decoder %s, %d threads\n", codec->name, d->codec->thread_count);
	return HI_SUCCESS;
}

static int queue_packet(struct decoder *d, const uint8_t *data, int size, int64_t pts)
{
	struct entry *e = calloc(1, sizeof(*e));
	if (!e) return -1;
	e->packet = av_packet_alloc();
	if (!e->packet || av_new_packet(e->packet, size) < 0) { av_packet_free(&e->packet); free(e); return -1; }
	memcpy(e->packet->data, data, size);
	e->packet->pts = pts;
	*d->last = e; d->last = &e->next; d->packets++;
	pthread_cond_broadcast(&d->changed);
	return 0;
}

static int add_stream(struct decoder *d, const HI_CODEC_STREAM_S *in)
{
	/* the SDK uses 32 bit, all bits set for "unknown" */
	int64_t pts = (uint64_t)in->s64PtsMs >= 0xffffffffU ? AV_NOPTS_VALUE : in->s64PtsMs;
	const uint8_t *data;
	int size = (int)in->u32Size;
	if (d->input_size < in->u32Size + AV_INPUT_BUFFER_PADDING_SIZE) {
		free(d->input); d->input_size = in->u32Size + AV_INPUT_BUFFER_PADDING_SIZE + 65536;
		d->input = malloc(d->input_size);
		if (!d->input) { d->input_size = 0; return -1; }
	}
	/* The memory of the SDK is not cached: read it once. */
	memcpy(d->input, in->pu8Addr, in->u32Size);
	memset(d->input + in->u32Size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
	if (!d->parser) return queue_packet(d, d->input, size, pts);
	for (data = d->input; size > 0; ) {
		uint8_t *out = NULL;
		int length = 0, used = av_parser_parse2(d->parser, d->parser_codec, &out, &length, data, size, pts, AV_NOPTS_VALUE, 0);
		if (used < 0) return -1;
		data += used; size -= used; pts = AV_NOPTS_VALUE;
		if (length > 0 && queue_packet(d, out, length, d->parser->pts)) return -1;
		if (!used && !length) break;
	}
	return 0;
}

static void luma_10(uint8_t *out, const uint16_t *in, unsigned width, unsigned line)
{
	static const uint16_t pattern[2][8] = {{0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1}};
	const uint16x8_t dither = vld1q_u16(pattern[line & 1]);
	unsigned x;
	for (x = 0; x + 16 <= width; x += 16) {
		uint16x8_t a = vaddq_u16(vld1q_u16(in + x), dither), b = vaddq_u16(vld1q_u16(in + x + 8), dither);
		vst1q_u8(out + x, vcombine_u8(vqshrn_n_u16(a, 2), vqshrn_n_u16(b, 2)));
	}
	for (; x < width; x++) { unsigned v = (in[x] + pattern[line & 1][x & 7]) >> 2; out[x] = v > 255 ? 255 : v; }
}

static void chroma_10(uint8_t *out, const uint16_t *a, const uint16_t *b, unsigned width, unsigned line)
{
	static const uint16_t pattern[2][8] = {{0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1}};
	const uint16x8_t dither = vld1q_u16(pattern[line & 1]);
	unsigned x;
	for (x = 0; x + 8 <= width; x += 8) {
		uint8x8x2_t v;
		v.val[0] = vqshrn_n_u16(vaddq_u16(vld1q_u16(a + x), dither), 2);
		v.val[1] = vqshrn_n_u16(vaddq_u16(vld1q_u16(b + x), dither), 2);
		vst2_u8(out + 2 * x, v);
	}
	for (; x < width; x++) {
		unsigned v = (a[x] + pattern[line & 1][x & 7]) >> 2, w = (b[x] + pattern[line & 1][x & 7]) >> 2;
		out[2 * x] = v > 255 ? 255 : v; out[2 * x + 1] = w > 255 ? 255 : w;
	}
}

static void chroma_8(uint8_t *out, const uint8_t *a, const uint8_t *b, unsigned width)
{
	unsigned x;
	for (x = 0; x + 16 <= width; x += 16) {
		uint8x16x2_t v = {{vld1q_u8(a + x), vld1q_u8(b + x)}};
		vst2q_u8(out + 2 * x, v);
	}
	for (; x < width; x++) { out[2 * x] = a[x]; out[2 * x + 1] = b[x]; }
}

/* Writes the picture as semi-planar picture with 8 bit, V before U. Returns the format or BUTT. */
static HI_CODEC_COLOR_FORMAT_E write_picture(struct decoder *d, const AVFrame *f, uint8_t *out, unsigned room, unsigned *width, unsigned *height, unsigned *stride)
{
	unsigned w = f->width, h = f->height, s, y, lines, bits = 0;
	int full = f->color_range == AVCOL_RANGE_JPEG;
	uint8_t *chroma;
	switch (f->format) {
	case AV_PIX_FMT_YUV420P: bits = 8; lines = (h + 1) / 2; break;
	case AV_PIX_FMT_YUV422P: bits = 8; lines = h; break;
	case AV_PIX_FMT_YUV420P10LE: bits = 10; lines = (h + 1) / 2; break;
	case AV_PIX_FMT_YUV422P10LE: bits = 10; lines = h; break;
	default: lines = h; break;
	}
	s = ALIGN(w, STRIDE_ALIGN);
	if (!bits || full || w > MAX_WIDTH || h > MAX_HEIGHT || (w & 1) || s * (h + lines) > room) {
		/* everything else: 4:2:0 by swscale, large pictures become smaller */
		uint8_t *planes[4] = {NULL}; int strides[4] = {0};
		const int *table = sws_getCoefficients(f->colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709 : SWS_CS_DEFAULT);
		while (w > MAX_WIDTH || h > MAX_HEIGHT) { w = w * 3 / 4; h = h * 3 / 4; }
		w &= ~1U; h &= ~1U; s = ALIGN(w, STRIDE_ALIGN);
		if (!w || !h || s * h * 3 / 2 > room) return HI_CODEC_COLOR_FORMAT_YUV_BUTT;
		d->scaler = sws_getCachedContext(d->scaler, f->width, f->height, f->format, w, h, AV_PIX_FMT_NV21, SWS_FAST_BILINEAR, NULL, NULL, NULL);
		if (!d->scaler) return HI_CODEC_COLOR_FORMAT_YUV_BUTT;
		sws_setColorspaceDetails(d->scaler, table, full, table, 0, 0, 1 << 16, 1 << 16);
		planes[0] = out; planes[1] = out + s * h; strides[0] = strides[1] = s;
		if (sws_scale(d->scaler, (const uint8_t *const *)f->data, f->linesize, 0, f->height, planes, strides) <= 0)
			return HI_CODEC_COLOR_FORMAT_YUV_BUTT;
		*width = w; *height = h; *stride = s;
		return HI_CODEC_COLOR_FORMAT_YUV_SEMIPLANAR_420;
	}
	chroma = out + s * h;
	for (y = 0; y < h; y++) {
		const uint8_t *in = f->data[0] + (ptrdiff_t)y * f->linesize[0];
		if (bits == 8) memcpy(out + s * y, in, w); else luma_10(out + s * y, (const uint16_t *)in, w, y);
	}
	for (y = 0; y < lines; y++) {
		const uint8_t *u = f->data[1] + (ptrdiff_t)y * f->linesize[1], *v = f->data[2] + (ptrdiff_t)y * f->linesize[2];
		if (bits == 8) chroma_8(chroma + s * y, v, u, w / 2);
		else chroma_10(chroma + s * y, (const uint16_t *)v, (const uint16_t *)u, w / 2, y);
	}
	*width = w; *height = h; *stride = s;
	return lines == h ? HI_CODEC_COLOR_FORMAT_YUV_SEMIPLANAR_422_2X1 : HI_CODEC_COLOR_FORMAT_YUV_SEMIPLANAR_420;
}

static void aspect_ratio(const AVFrame *f, unsigned *width, unsigned *height)
{
	AVRational sar = f->sample_aspect_ratio;
	int w, h;
	if (sar.num <= 0 || sar.den <= 0) sar = (AVRational){1, 1};
	av_reduce(&w, &h, (int64_t)f->width * sar.num, (int64_t)f->height * sar.den, 1000);
	*width = w; *height = h;
}

static HI_S32 decode(HI_HANDLE h, HI_CODEC_STREAM_S *in, HI_CODEC_FRAME_S *out)
{
	HI_CODEC_VIDEO_FRAME_S *v;
	struct decoder *d;
	HI_S32 result = HI_ERR_CODEC_NOENOUGHDATA;
	unsigned width, height, stride;
	int64_t pts;
	AVFrame *frame;
	if (h >= INSTANCES || !out) return HI_ERR_CODEC_INVALIDPARAM;
	d = &decoders[h]; v = &out->unInfo.stVideo;
	pthread_mutex_lock(&d->lock);
	if (!d->running) { result = HI_ERR_CODEC_INVALIDMODE; goto done; }
	if (in && in->u32Size && in->pu8Addr) {
		if (add_stream(d, in)) { result = HI_ERR_CODEC_INPUTCORRUPT; goto done; }
	} else if (in && !d->end) { /* end of the stream: the last pictures */
		if (d->parser) {
			uint8_t *data = NULL; int length = 0;
			av_parser_parse2(d->parser, d->parser_codec, &data, &length, NULL, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
			if (length > 0) queue_packet(d, data, length, d->parser->pts);
		}
		d->end = 1; d->drained = 0; pthread_cond_broadcast(&d->changed);
	}
	while (!d->ready_count && !d->stop && (d->packets >= PACKETS || (d->end && !d->drained)))
		pthread_cond_wait(&d->changed, &d->lock);
	frame = take_picture(d);
	if (!frame) goto done;
	if (!d->source->format)
		d->source->format = frame->format == AV_PIX_FMT_YUV420P || frame->format == AV_PIX_FMT_YUVJ420P ||
			(d->codec->codec_id == AV_CODEC_ID_HEVC && frame->format == AV_PIX_FMT_YUV420P10LE) ? 1 : 2;
	d->copying = 1;
	pthread_mutex_unlock(&d->lock);
	memset(v, 0, sizeof(*v));
	v->enColorFormat = write_picture(d, frame, out->stOutputAddr.pu8Vir, out->stOutputAddr.u32Size, &width, &height, &stride);
	pthread_mutex_lock(&d->lock);
	d->copying = 0; pthread_cond_broadcast(&d->changed);
	if (v->enColorFormat == HI_CODEC_COLOR_FORMAT_YUV_BUTT) { result = HI_ERR_CODEC_UNSUPPORT; av_frame_free(&frame); goto done; }
	if (d->codec->framerate.num > 0 && d->codec->framerate.den > 0)
		d->rate = (unsigned)(1000LL * d->codec->framerate.num / d->codec->framerate.den);
	pts = frame->best_effort_timestamp;
	if (pts == AV_NOPTS_VALUE) pts = d->next_pts;
	else if (!d->rate && d->next_pts != AV_NOPTS_VALUE && pts > d->next_pts && pts - d->next_pts < 200)
		d->rate = 1000000 / (unsigned)(pts - d->next_pts); /* next_pts is the last one without a rate */
	d->next_pts = pts == AV_NOPTS_VALUE ? pts : pts + (d->rate ? 1000000 / d->rate : 0);
	v->enFrameType = frame->pict_type == AV_PICTURE_TYPE_I ? HI_CODEC_VIDEO_FRAME_TYPE_I :
		frame->pict_type == AV_PICTURE_TYPE_B ? HI_CODEC_VIDEO_FRAME_TYPE_B : HI_CODEC_VIDEO_FRAME_TYPE_P;
	v->bProgressive = frame->flags & AV_FRAME_FLAG_INTERLACED ? HI_FALSE : HI_TRUE;
	v->bTopFieldFirst = frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST ? HI_TRUE : HI_FALSE;
	v->enFieldMode = HI_CODEC_VIDEO_FIELD_ALL;
	/* Trick modes have no clock: the display time comes from the picture rate, which is lower with gaps. */
	v->u32FrameRate = d->rate;
	if (d->speed != 1000 && d->level >= NO_B && pts != AV_NOPTS_VALUE && d->last_pts != AV_NOPTS_VALUE &&
	    pts > d->last_pts && pts - d->last_pts < 20000)
		v->u32FrameRate = 1000000 / (unsigned)(pts - d->last_pts);
	d->last_pts = pts;
	v->u32Width = width; v->u32Height = height;
	aspect_ratio(frame, &v->u32AspectWidth, &v->u32AspectHeight);
	v->u32YAddr = out->stOutputAddr.u32Phy; v->u32UAddr = v->u32YAddr + stride * height;
	v->u32YStride = v->u32UStride = stride;
	out->s64PtsMs = out->s64SrcPtsMs = pts == AV_NOPTS_VALUE ? 0xffffffffLL : pts;
	d->width = width; d->height = height; d->progressive = v->bProgressive;
	d->aspect_width = v->u32AspectWidth; d->aspect_height = v->u32AspectHeight;
	av_frame_free(&frame);
	result = HI_SUCCESS;
done:
	pthread_mutex_unlock(&d->lock);
	return result;
}

static HI_CODEC_SUPPORT_S support = { .u32Type = HI_CODEC_TYPE_DEC, .enID = HI_CODEC_ID_VIDEO_INDEO5, .pstNext = HI_NULL };

static HI_S32 capability(HI_CODEC_CAP_S *cap)
{
	if (!cap) return HI_ERR_CODEC_INVALIDPARAM;
	cap->u32CapNumber = HI_CODEC_CAP_DRIVENOUTSIDE | HI_CODEC_CAP_OUTPUT2SPECADDR;
	cap->pstSupport = &support;
	return HI_SUCCESS;
}

static HI_S32 create(HI_HANDLE *h, const HI_CODEC_OPENPARAM_S *param)
{
	unsigned i;
	(void)param;
	pthread_mutex_lock(&decoders_lock);
	for (i = 0; i < INSTANCES && decoders[i].used; i++) ;
	if (i < INSTANCES) {
		struct decoder *d = &decoders[i];
		memset(d, 0, sizeof(*d)); pthread_mutex_init(&d->lock, NULL); pthread_cond_init(&d->changed, NULL);
		d->used = 1; d->last = &d->first; d->next_pts = AV_NOPTS_VALUE; *h = i;
	}
	pthread_mutex_unlock(&decoders_lock);
	return i < INSTANCES ? HI_SUCCESS : HI_ERR_CODEC_NOENOUGHRES;
}

static HI_S32 destroy(HI_HANDLE h)
{
	struct decoder *d;
	if (h >= INSTANCES || !decoders[h].used) return HI_ERR_CODEC_INVALIDPARAM;
	d = &decoders[h];
	pthread_mutex_lock(&d->lock); close_codec(d); pthread_mutex_unlock(&d->lock);
	pthread_mutex_destroy(&d->lock); pthread_cond_destroy(&d->changed); free(d->extradata); free(d->input);
	pthread_mutex_lock(&decoders_lock); memset(d, 0, sizeof(*d)); pthread_mutex_unlock(&decoders_lock);
	return HI_SUCCESS;
}

static HI_S32 set_attr(HI_HANDLE h, const HI_CODEC_ATTR_S *attr)
{
	struct hv_ffmpeg_attr *a;
	struct decoder *d;
	HI_S32 result = HI_SUCCESS;
	if (h >= INSTANCES || !attr || !attr->unAttr.stVdec.pCodecContext) return HI_ERR_CODEC_INVALIDPARAM;
	d = &decoders[h]; a = attr->unAttr.stVdec.pCodecContext;
	pthread_mutex_lock(&d->lock);
	if (!d->configured || d->attr.generation != a->generation || strcmp(d->attr.name, a->name)) {
		free(d->extradata); d->extradata = NULL; d->attr = *a; d->attr.extradata = NULL;
		if (a->extradata_length) {
			d->extradata = malloc(a->extradata_length);
			if (d->extradata) memcpy(d->extradata, a->extradata, a->extradata_length); else d->attr.extradata_length = 0;
		}
		result = open_codec(d); d->configured = !result;
	}
	d->source = a;
	if (d->codec && a->speed != d->speed) {
		d->speed = a->speed;
		set_level(d, d->speed > 4000 ? ONLY_KEY : ALL); on_time(d);
	}
	pthread_mutex_unlock(&d->lock);
	return result;
}

static HI_S32 get_attr(HI_HANDLE h, HI_CODEC_ATTR_S *attr)
{
	if (h >= INSTANCES || !attr) return HI_ERR_CODEC_INVALIDPARAM;
	attr->enID = HI_CODEC_ID_VIDEO_INDEO5;
	return HI_SUCCESS;
}

static HI_S32 reset(HI_HANDLE h)
{
	struct decoder *d;
	if (h >= INSTANCES) return HI_ERR_CODEC_INVALIDPARAM;
	d = &decoders[h];
	pthread_mutex_lock(&d->lock);
	drop_packets(d);
	if (d->running) {
		d->flush = 1; pthread_cond_broadcast(&d->changed);
		while (d->flush && !d->stop) pthread_cond_wait(&d->changed, &d->lock);
	}
	drop_pictures(d);
	if (d->parser) { av_parser_close(d->parser); d->parser = av_parser_init(d->parser_codec->codec_id); }
	d->end = d->drained = 0; d->next_pts = d->last_pts = AV_NOPTS_VALUE; d->since_reset = 0;
	on_time(d);
	pthread_mutex_unlock(&d->lock);
	return HI_SUCCESS;
}

static HI_S32 stream_info(HI_HANDLE h, HI_CODEC_STREAMINFO_S *info)
{
	HI_CODEC_VIDEO_STREAMINFO_S *v;
	struct decoder *d;
	if (h >= INSTANCES || !info) return HI_ERR_CODEC_INVALIDPARAM;
	d = &decoders[h]; v = &info->stVideo;
	memset(info, 0, sizeof(*info));
	/* no lock: the decoder may hold it for a picture, and these are only numbers for display */
	v->enCodecID = HI_CODEC_ID_VIDEO_INDEO5; v->enSubStandard = HI_CODEC_VIDEO_SUB_STANDARD_UNKNOWN;
	v->enDisplayNorm = HI_CODEC_ENC_FMT_BUTT; v->bProgressive = d->progressive ? HI_TRUE : HI_FALSE;
	v->u32AspectWidth = d->aspect_width; v->u32AspectHeight = d->aspect_height;
	v->u32FrameRateInt = d->rate / 1000; v->u32FrameRateDec = d->rate % 1000;
	v->u32Width = v->u32DisplayWidth = d->width; v->u32Height = v->u32DisplayHeight = d->height;
	v->u32DisplayCenterX = d->width / 2; v->u32DisplayCenterY = d->height / 2;
	return HI_SUCCESS;
}

__attribute__((visibility("default"))) HI_CODEC_S hi_codec_entry = {
	.pszName = "FFMPEG",
	.unVersion = {.stVersion = {1, 0, 0, 0}},
	.pszDescription = "FFmpeg video decoders",
	.GetCap = capability,
	.Create = create,
	.Destroy = destroy,
	.Reset = reset,
	.SetAttr = set_attr,
	.GetAttr = get_attr,
	.DecodeFrame = decode,
	.GetStreamInfo = stream_info,
};
