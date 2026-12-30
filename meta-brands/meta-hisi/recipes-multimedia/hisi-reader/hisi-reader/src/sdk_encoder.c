/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "hi_unf_aenc.h"
#include "hi_unf_otp.h"
#include "hi_unf_venc.h"
#include "hi_unf_vo.h"
#include "HA.AUDIO.AAC.encode.h"
#include "board-abi.h"
#include "encoder-ts.h"
#include "sdk_encoder.h"
#include "sdk_session.h"

void reader_board_identity(int fd)
{
	struct hidvb_board_serial serial;
	HI_U8 b[6];
	unsigned int i;
	if (HI_UNF_OTP_Init() != HI_SUCCESS) return;
	for (i = 0; i < sizeof(b); i++)
		if (HI_UNF_OTP_GetStbPrivData(i, &b[i]) != HI_SUCCESS) break;
	HI_UNF_OTP_DeInit();
	if (i != sizeof(b)) return;
	/* OEM reader 0x49c70, DEVICE_SET_SN payload bytes 4..9. */
	serial = (struct hidvb_board_serial){{b[1], b[2], 0, b[3], b[4], b[5]}};
	if (ioctl(fd, HIDVB_READER_SET_SERIAL, &serial) < 0) perror("SET_SERIAL");
}

/* The sound comes up to a second after the picture of the same time. */
#define AUDIO_WAIT 3000
/* The SDK gives the sound from a virtual track a time that is too early by this (ms). Measured, the same for MP2, AC3 and AAC. */
#define AUDIO_EARLY 90
/* Nothing slows a recording down on its way through the encoder. Stop it when it is this far (ms) ahead of the time. */
#define AHEAD_STOP 2000
#define AHEAD_GO 1000
#define AAC_FRAME (1024 * 90000 / 48000)

/* a picture that waits for its sound */
struct picture {
	int key;
	struct picture *next;
	uint64_t queued;
	uint32_t pts;
	size_t length, room;
	unsigned char data[];
};

struct encoder {
	struct encoder_ts mux;
	struct picture *first, *last, *open;
	uint64_t audio_pts;
	int audio_known, output_started;
	uint32_t video_pts, start_pts;	/* for the speed */
	uint64_t start_time;
	int have_video, held;
	HI_HANDLE avplay, win, track, video, audio;
	int has_video, has_audio, video_attached, audio_attached;
	int video_started, audio_started;
	int running, stop, failed;
	unsigned video_header_seen;
	pthread_t thread;
	AAC_ENC_CONFIG codec;
	uint32_t generation;
	uint64_t next_check;
};
static struct encoder contexts[2] = {{.mux = {.fd = -1}}, {.mux = {.fd = -1}}};
static int encoder_users;

static uint64_t milliseconds(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int append(struct picture **picture, const unsigned char *data, size_t length)
{
	struct picture *p = *picture;
	size_t used = p ? p->length : 0;
	if (!p || used + length > p->room) {
		size_t room = 2 * (used + length) + 4096;
		p = realloc(p, sizeof(*p) + room);
		if (!p) return -ENOMEM;
		if (!*picture) memset(p, 0, sizeof(*p));
		p->room = room;
		*picture = p;
	}
	memcpy(p->data + used, data, length);
	p->length += length;
	return 0;
}

/* The encoder gives headers and slices one by one, a picture is one PES packet. */
static int video_unit(struct encoder *e, const HI_UNF_VENC_STREAM_S *buf)
{
	static const unsigned char delimiter[] = {0,0,0,1,9,0xf0};
	int ret;
	/* OEM reader_encoder_thread waits for SPS (H264) or VPS (HEVC) before
	 * handing the bitstream to its MPEGTS mux. Never begin with a P-slice. */
	if (!e->video_header_seen) {
		if (e->mux.hevc ? buf->enDataType.enHEVCEType != HI_UNF_HEVCE_NALU_VPS :
		    buf->enDataType.enH264EType != HI_UNF_H264E_NALU_SPS) return 0;
		e->video_header_seen = 1;
	}
	if (!e->open) {
		ret = append(&e->open, delimiter, e->mux.hevc ? 0 : sizeof(delimiter));
		if (ret) return ret;
		e->open->pts = buf->u32PtsMs;
	}
	if (e->mux.hevc ? buf->enDataType.enHEVCEType == HI_UNF_HEVCE_NALU_VPS :
	    buf->enDataType.enH264EType == HI_UNF_H264E_NALU_SPS) e->open->key = 1;
	ret = append(&e->open, buf->pu8Addr, buf->u32SlcLen);
	if (ret || !buf->bFrameEnd) return ret;
	e->open->queued = milliseconds();
	if (e->first) e->last->next = e->open; else e->first = e->open;
	e->last = e->open;
	if (e->open->pts != UINT32_MAX) {
		__atomic_store_n(&e->video_pts, e->open->pts, __ATOMIC_RELAXED);
		__atomic_store_n(&e->have_video, 1, __ATOMIC_RELEASE);
	}
	e->open = NULL;
	return 0;
}

static int send_pictures(struct encoder *e)
{
	uint64_t now = milliseconds();
	int ret = 0;
	while (e->first && !ret) {
		struct picture *p = e->first;
		if (e->mux.audio && now - p->queued < AUDIO_WAIT &&
		    (!e->audio_known || (int32_t)(p->pts - (uint32_t)(e->audio_pts / 90)) > 0)) break;
		e->output_started = 1;
		ret = encoder_ts_frame(&e->mux, 0, p->key, p->data, p->length,
			p->pts == UINT32_MAX ? ENCODER_TS_NO_PTS : (uint64_t)p->pts * 90);
		e->first = p->next;
		free(p);
	}
	return ret;
}

static int audio_frame(struct encoder *e, const HI_UNF_ES_BUF_S *buf)
{
	unsigned char bytes[8192];
	size_t n = buf->u32BufLen + 7;
	/* The time stamp is that of a packet of the source. FFmpeg gives out what came in two frames before. */
	uint64_t next = e->audio_pts + AAC_FRAME, pts = ((uint64_t)buf->u32PtsMs + AUDIO_EARLY) * 90 - 2 * AAC_FRAME;
	int64_t difference = pts - next;
	if (n >= sizeof(bytes)) return -EMSGSIZE;
	if (buf->u32PtsMs == UINT32_MAX) { if (!e->audio_known) return 0; pts = next; }
	else if (e->audio_known && difference > -9000 && difference < 9000) pts = next + difference / 32;
	e->audio_pts = pts; e->audio_known = 1;
	/* sound from before the first picture */
	if (!e->output_started && (!e->first || (int32_t)(e->first->pts - (uint32_t)(pts / 90)) > 0)) return 0;
	bytes[0] = 0xff; bytes[1] = 0xf1; bytes[2] = 0x4c; /* AAC LC, 48 kHz, stereo */
	bytes[3] = 0x80 | (n >> 11); bytes[4] = n >> 3;
	bytes[5] = (n << 5) | 0x1f; bytes[6] = 0xfc;
	memcpy(bytes + 7, buf->pu8Buf, buf->u32BufLen);
	return encoder_ts_frame(&e->mux, 1, 0, bytes, n, pts);
}
static void *encode_frames(void *arg)
{
	struct encoder *e = arg;
	const struct timespec delay = {0,5000000};
	while (!__atomic_load_n(&e->stop, __ATOMIC_ACQUIRE)) {
		HI_UNF_VENC_STREAM_S v;
		HI_UNF_ES_BUF_S a;
		int got = 0, ret = 0;
		if (HI_UNF_VENC_AcquireStream(e->video, &v, 0) == HI_SUCCESS) {
			if (v.u32SlcLen) ret = video_unit(e, &v);
			HI_UNF_VENC_ReleaseStream(e->video, &v);
			got = 1;
		}
		if (!ret && e->audio_started && HI_UNF_AENC_AcquireStream(e->audio, &a, 0) == HI_SUCCESS) {
			if (a.u32BufLen) ret = audio_frame(e, &a);
			HI_UNF_AENC_ReleaseStream(e->audio, &a);
			got = 1;
		}
		if (!ret) ret = send_pictures(e);
		if (ret) {
			fprintf(stderr, "encoder TS output failed: %d\n", ret);
			__atomic_store_n(&e->failed, 1, __ATOMIC_RELEASE);
			break;
		}
		if (!got) nanosleep(&delay, NULL);
	}
	return NULL;
}
static void close_encoder(struct encoder *e)
{
	if (e->running) {
		__atomic_store_n(&e->stop, 1, __ATOMIC_RELEASE);
		pthread_join(e->thread, NULL);
	}
	while (e->first) {
		struct picture *p = e->first;
		e->first = p->next;
		free(p);
	}
	free(e->open);
	if (e->audio_started) HI_UNF_AENC_Stop(e->audio);
	if (e->video_started) HI_UNF_VENC_Stop(e->video);
	if (e->audio_attached) HI_UNF_AENC_DetachInput(e->audio);
	if (e->has_audio) HI_UNF_AENC_Destroy(e->audio);
	if (e->video_attached) HI_UNF_VENC_DetachInput(e->video);
	if (e->has_video) HI_UNF_VENC_Destroy(e->video);
	if (e->mux.fd >= 0) {
		close(e->mux.fd);
		if (!--encoder_users) {
			HI_UNF_AENC_DeInit();
			HI_UNF_VENC_DeInit();
		}
	}
	memset(e, 0, sizeof(*e));
	e->mux.fd = -1;
}
/* A virtual window lets its encoder go only without a decoder. */
void reader_encoder_detach(struct reader_session *s)
{
	struct encoder *e;
	if (s->decoder != 2 && s->decoder != 3) return;
	e = &contexts[s->decoder - 2];
	if (e->mux.fd < 0) return;
	if (e->held) HI_UNF_AVPLAY_Resume(s->avplay, NULL);
	if (s->window_attached && HI_UNF_VO_DetachWindow(s->window, s->avplay) == HI_SUCCESS) s->window_attached = 0;
	close_encoder(e);
}
static void stop_encoder(struct reader_session *s)
{
	unsigned attached = s->window_attached;
	reader_encoder_detach(s);
	if (attached && !s->window_attached && HI_UNF_VO_AttachWindow(s->window, s->avplay) == HI_SUCCESS)
		s->window_attached = 1;
}
static void pace(struct encoder *e, uint64_t now)
{
	uint32_t pts;
	int64_t ahead;
	if (!__atomic_load_n(&e->have_video, __ATOMIC_ACQUIRE)) return;
	pts = __atomic_load_n(&e->video_pts, __ATOMIC_RELAXED);
	ahead = (int64_t)(int32_t)(pts - e->start_pts) - (int64_t)(now - e->start_time);
	if (!e->start_time || ahead < 0 || ahead > 60000) {
		e->start_pts = pts; e->start_time = now; ahead = 0;
	}
	if (!e->held && ahead > AHEAD_STOP) e->held = HI_UNF_AVPLAY_Pause(e->avplay, NULL) == HI_SUCCESS;
	else if (e->held && ahead < AHEAD_GO) e->held = HI_UNF_AVPLAY_Resume(e->avplay, NULL) != HI_SUCCESS;
}

#define SETUP(op) do { int err = (op); if (err) { \
	fprintf(stderr, "encoder %s: %#x\n", #op, (unsigned)err); return -EIO; } } while (0)
static int encoder_video_config(const struct hidvb_encoder_config *c, HI_UNF_VENC_CHN_ATTR_S *v)
{
	static const unsigned areas[] = {25344,101376,414720,921600,2073600};
	static const unsigned buffers[] = {0x1ef00,0x63000,0x12fc00,0x1c2000,0x3f4800};
	static const HI_UNF_VCODEC_CAP_LEVEL_E levels[] = {
		HI_UNF_VCODEC_CAP_LEVEL_QCIF, HI_UNF_VCODEC_CAP_LEVEL_CIF,
		HI_UNF_VCODEC_CAP_LEVEL_D1, HI_UNF_VCODEC_CAP_LEVEL_720P, HI_UNF_VCODEC_CAP_LEVEL_FULLHD
	};
	uint64_t area = (uint64_t)c->width * c->height;
	unsigned level;
	if (!area || area > areas[4] || c->hevc > 1 || !c->bitrate || c->framerate < 1000 || c->framerate > 60000) return -EINVAL;
	for (level = 0; area > areas[level]; level++) {}
	SETUP(HI_UNF_VENC_GetDefaultAttr(v));
	/* Match reader_proc_encoder_enable@0x2cf84, retaining SDK defaults for
	 * profile/quantization. Buffer is sized for the selected cap level,
	 * not just the requested image: D1 needs0x12fc00 even for smaller images. */
	v->enVencType = c->hevc ? HI_UNF_VCODEC_TYPE_HEVC : HI_UNF_VCODEC_TYPE_H264;
	v->enCapLevel = levels[level]; v->u32StrmBufSize = buffers[level];
	v->u32Width = c->width; v->u32Height = c->height; v->u32TargetBitRate = c->bitrate;
	/* the driver measures the real rate and leaves out pictures, this is where it starts */
	v->u32TargetFrmRate = c->framerate / 1000;
	v->u32InputFrmRate = v->u32TargetFrmRate > 50 ? v->u32TargetFrmRate : 50;
	/* a key picture every 2 seconds, the length of an HLS segment */
	v->u32Gop = 2 * v->u32TargetFrmRate;
	/* OEM logs aspect/interlaced but neither assigns a VENC/VO field nor
	 * rewrites the coded SPS/VUI. Preserve that compatibility state. */
	return 0;
}
static int open_encoder(struct encoder *e, const struct reader_session *s,
		const struct hidvb_encoder_config *c)
{
	HI_UNF_VENC_CHN_ATTR_S v;
	HI_UNF_AENC_ATTR_S a = {0};
	int fd = open(c->index ? "/dev/encoder1" : "/dev/encoder0", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) return -errno;
	if (!encoder_users) {
		if (HI_UNF_VENC_Init() != HI_SUCCESS) { close(fd); return -EIO; }
		if (HI_UNF_AENC_Init() != HI_SUCCESS) {
			HI_UNF_VENC_DeInit(); close(fd); return -EIO;
		}
	}
	encoder_users++;
	e->mux.fd = fd;
	e->mux.hevc = c->hevc;
	e->avplay = s->avplay;
	e->win = s->window;
	e->track = s->track;
	e->mux.audio = s->track_attached;
	if (encoder_users == 1) SETUP(HI_UNF_AENC_RegisterEncoder("libHA.AUDIO.FFMPEG_AAC.encode.so"));
	SETUP(encoder_video_config(c, &v));
	SETUP(HI_UNF_VENC_Create(&e->video, &v)); e->has_video = 1;
	SETUP(HI_UNF_VENC_AttachInput(e->video, e->win)); e->video_attached = 1;
	if (s->track_attached) {
		HA_AAC_GetDefaultConfig(&e->codec);
		a.enAencType = HA_AUDIO_ID_AAC;
		HA_AAC_GetEncDefaultOpenParam(&a.sOpenParam, &e->codec);
		SETUP(HI_UNF_AENC_Create(&a, &e->audio)); e->has_audio = 1;
		SETUP(HI_UNF_AENC_AttachInput(e->audio, e->track)); e->audio_attached = 1;
		SETUP(HI_UNF_AENC_Start(e->audio)); e->audio_started = 1;
	}
	SETUP(HI_UNF_VENC_Start(e->video)); e->video_started = 1;
	SETUP(pthread_create(&e->thread, NULL, encode_frames, e)); e->running = 1;
	return 0;
}
void reader_encoder_poll(unsigned int decoder, int fd, struct reader_session *s)
{
	struct hidvb_encoder_config c = {0};
	struct encoder *e;
	uint64_t ms = milliseconds();
	HI_HANDLE avplay;
	int ret;
	if (decoder < 2 || decoder > 3) return;
	e = &contexts[decoder - 2];
	if (ms < e->next_check) return;
	e->next_check = ms + 200;
	c.index = decoder - 2;
	if (ioctl(fd, HIDVB_READER_GET_ENCODER, &c) < 0) return;
	if (!c.enabled || !s->encoder || reader_session_get_avplay(s, &avplay) < 0 || !s->window_attached) {
		if (e->running) stop_encoder(s);
		return;
	}
	if (e->running && !__atomic_load_n(&e->failed, __ATOMIC_ACQUIRE) &&
	    e->avplay == avplay && e->generation == c.generation) {
		pace(e, ms);
		return;
	}
	stop_encoder(s);
	ret = open_encoder(e, s, &c);
	if (ret) {
		fprintf(stderr, "encoder%u setup failed: %d\n", c.index, ret);
		stop_encoder(s);
		e->next_check = ms + 2000;
	} else {
		e->generation = c.generation;
		e->next_check = ms + 200;
	}
}
