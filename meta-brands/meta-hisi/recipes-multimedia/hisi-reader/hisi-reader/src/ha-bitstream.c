/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The outputs take PCM and bitstream of the same length together. The S/PDIF muxer of FFmpeg makes the
 * bursts, the length of a burst sets the length of the PCM.
 *
 * With HA_BITSTREAM_PCM the PCM has 24 bits. Sound with more than two channels has the 8 channels of
 * ha-surround.h behind the stereo sound, the bursts are for S/PDIF. Stereo sound has no bursts. */
#include <stdlib.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/intreadwrite.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#define HA_BITSTREAM_CODEC
#include "ha-bitstream.h"
#include "ha-surround.h"

#define CORE_MAX 8192		/* DTS with 2048 samples */
#define HD_MAX 61440		/* TrueHD, 20 ms */
#define AC3_SAMPLES 1536
#define TRUEHD_SAMPLES 960
#define IEC_TRUEHD 22
#define BURSTS (HA_BITSTREAM_CORE | HA_BITSTREAM_HD)

struct burst {
	AVFormatContext *mux;
	enum AVCodecID id;
	unsigned size, limit;
	int64_t count;
	uint8_t data[HD_MAX];
};

struct converter {
	SwrContext *swr;
	AVChannelLayout layout;
	int format, rate;
	AVAudioFifo *fifo;
};

struct bitstream {
	enum AVCodecID id;
	unsigned flags, index;
	int waiting;	/* packet without its frame */
	int encode, rate, channels, multi;
	struct burst core, hd;
	struct converter pcm, ac3;
	struct surround surround;
	AVAudioFifo *wide;	/* the 8 channels */
	AVCodecContext *encoder;
	AVPacket *in, *out;
	AVFrame *frame;
};

static int store(void *opaque, const uint8_t *data, int size)
{
	struct burst *burst = opaque;
	if (burst->size + size > burst->limit) return AVERROR(ENOSPC);
	memcpy(burst->data + burst->size, data, size);
	burst->size += size;
	return size;
}

static void close_mux(struct burst *burst)
{
	if (!burst->mux) return;
	if (burst->mux->pb) {
		av_freep(&burst->mux->pb->buffer);
		avio_context_free(&burst->mux->pb);
	}
	avformat_free_context(burst->mux);
	burst->mux = NULL;
}

static int open_mux(struct burst *burst, enum AVCodecID id, int rate, unsigned limit)
{
	AVStream *stream;
	uint8_t *buffer;
	close_mux(burst);
	burst->size = 0; burst->limit = limit;
	if (avformat_alloc_output_context2(&burst->mux, NULL, "spdif", NULL) < 0) { burst->mux = NULL; return -1; }
	stream = avformat_new_stream(burst->mux, NULL);
	buffer = av_malloc(4096);
	if (buffer) burst->mux->pb = avio_alloc_context(buffer, 4096, 1, burst, NULL, store, NULL);
	if (!stream || !burst->mux->pb) {
		if (!burst->mux->pb) av_free(buffer);
		close_mux(burst);
		return -1;
	}
	stream->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
	stream->codecpar->codec_id = id;
	stream->codecpar->sample_rate = rate;
	av_channel_layout_default(&stream->codecpar->ch_layout, 2);
	/* without a rate only the core of DTS-HD is used */
	if (id == AV_CODEC_ID_DTS && limit > CORE_MAX) av_opt_set_int(burst->mux->priv_data, "dtshd_rate", 768000, 0);
	if (avformat_write_header(burst->mux, NULL) < 0) { close_mux(burst); return -1; }
	burst->id = id;
	return 0;
}

static void pack(struct burst *burst, enum AVCodecID id, int rate, unsigned limit, AVPacket *packet)
{
	if ((!burst->mux || burst->id != id) && open_mux(burst, id, rate, limit) < 0) return;
	/* nobody took the last one, its sound was damaged */
	burst->size = 0;
	packet->pts = packet->dts = burst->count++;
	if (av_write_frame(burst->mux, packet) < 0) burst->size = 0;
	avio_flush(burst->mux->pb);
	if (burst->mux->pb->error) { burst->size = 0; close_mux(burst); }
}

static void close_converter(struct converter *c)
{
	swr_free(&c->swr);
	av_channel_layout_uninit(&c->layout);
	if (c->fifo) av_audio_fifo_free(c->fifo);
	c->fifo = NULL;
}

static int convert(struct converter *c, const AVFrame *f, const AVChannelLayout *layout, enum AVSampleFormat format, int rate)
{
	uint8_t *data[AV_NUM_DATA_POINTERS] = { NULL };
	int count, linesize;
	if (!c->swr || f->format != c->format || f->sample_rate != c->rate || av_channel_layout_compare(&c->layout, &f->ch_layout)) {
		swr_free(&c->swr);
		av_channel_layout_uninit(&c->layout);
		if (swr_alloc_set_opts2(&c->swr, layout, format, rate, &f->ch_layout, f->format, f->sample_rate, 0, NULL) < 0 ||
		    swr_init(c->swr) < 0 || av_channel_layout_copy(&c->layout, &f->ch_layout) < 0) { swr_free(&c->swr); return -1; }
		c->format = f->format; c->rate = f->sample_rate;
	}
	if (!c->fifo) c->fifo = av_audio_fifo_alloc(format, layout->nb_channels, 4 * AC3_SAMPLES);
	if (!c->fifo) return -1;
	count = swr_get_out_samples(c->swr, f->nb_samples);
	if (count <= 0 || av_samples_alloc(data, &linesize, layout->nb_channels, count, format, 0) < 0) return -1;
	count = swr_convert(c->swr, data, count, (const uint8_t **)f->extended_data, f->nb_samples);
	if (count > 0) count = av_audio_fifo_write(c->fifo, (void **)data, count);
	av_freep(&data[0]);
	return count;
}

static void close_pcm(struct bitstream *b)
{
	close_converter(&b->pcm);
	surround_close(&b->surround);
	if (b->wide) av_audio_fifo_free(b->wide);
	b->wide = NULL;
}

static int open_encoder(struct bitstream *b, const AVChannelLayout *layout)
{
	const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AC3);
	avcodec_free_context(&b->encoder);
	close_converter(&b->ac3);
	b->encoder = codec ? avcodec_alloc_context3(codec) : NULL;
	if (!b->encoder) return -1;
	b->encoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
	b->encoder->sample_rate = b->rate;
	b->encoder->bit_rate = layout->nb_channels > 2 ? 640000 : 256000;
	b->encoder->time_base = (AVRational){ 1, b->rate };
	if (av_channel_layout_copy(&b->encoder->ch_layout, layout) < 0 || avcodec_open2(b->encoder, codec, NULL) < 0) {
		avcodec_free_context(&b->encoder);
		return -1;
	}
	av_frame_unref(b->frame);
	b->frame->format = AV_SAMPLE_FMT_FLTP;
	b->frame->nb_samples = AC3_SAMPLES;
	b->frame->sample_rate = b->rate;
	return av_channel_layout_copy(&b->frame->ch_layout, layout) < 0 || av_frame_get_buffer(b->frame, 0) < 0 ? -1 : 0;
}

static void encode(struct bitstream *b)
{
	if (b->core.size || !b->encoder || !b->ac3.fifo || av_audio_fifo_size(b->ac3.fifo) < AC3_SAMPLES) return;
	if (av_frame_make_writable(b->frame) < 0 ||
	    av_audio_fifo_read(b->ac3.fifo, (void **)b->frame->extended_data, AC3_SAMPLES) != AC3_SAMPLES) return;
	b->frame->pts = AV_NOPTS_VALUE;
	if (avcodec_send_frame(b->encoder, b->frame) < 0 || avcodec_receive_packet(b->encoder, b->out) < 0) return;
	pack(&b->core, AV_CODEC_ID_AC3, b->rate, CORE_MAX, b->out);
	av_packet_unref(b->out);
}

struct bitstream *bitstream_open(enum AVCodecID id, unsigned flags)
{
	struct bitstream *b = calloc(1, sizeof(*b));
	if (!b) return NULL;
	b->id = id; b->flags = flags;
	b->in = av_packet_alloc(); b->out = av_packet_alloc(); b->frame = av_frame_alloc();
	if (!b->in || !b->out || !b->frame) { bitstream_close(b); return NULL; }
	b->rate = 48000;
	return b;
}

void bitstream_close(struct bitstream *b)
{
	if (!b) return;
	close_mux(&b->core); close_mux(&b->hd);
	close_pcm(b); close_converter(&b->ac3);
	avcodec_free_context(&b->encoder);
	av_packet_free(&b->in); av_packet_free(&b->out);
	av_frame_free(&b->frame);
	free(b);
}

unsigned bitstream_capacity(const struct bitstream *b)
{
	return !b || !(b->flags & BURSTS) ? 0 : b->flags & HA_BITSTREAM_HD ? CORE_MAX + HD_MAX : CORE_MAX;
}

unsigned bitstream_pcm_capacity(const struct bitstream *b)
{
	return b && b->flags & HA_BITSTREAM_PCM ? CORE_MAX / 4 * SURROUND_OUT * sizeof(int32_t) : 0;
}

/* size of the DTS core, 0 = none */
static int dts_core(const uint8_t *p, int size)
{
	return size > 10 && AV_RB32(p) == 0x7ffe8001 ? ((AV_RB24(p + 5) >> 4) & 0x3fff) + 1 : 0;
}

void bitstream_packet(struct bitstream *b, const uint8_t *data, int size)
{
	int hd = b->flags & HA_BITSTREAM_HD, core;
	b->waiting = 1;
	if (!(b->flags & BURSTS) || size < 8 || av_new_packet(b->in, size) < 0) return;
	memcpy(b->in->data, data, size);
	switch (b->id) {
	case AV_CODEC_ID_EAC3:
		b->encode = data[5] >> 3 > 10;
		if (!b->encode) pack(&b->core, AV_CODEC_ID_AC3, b->rate, CORE_MAX, b->in);
		/* the driver knows AC3+ with 44.1 and 48 kHz only */
		else if (hd && data[4] >> 6 < 2) pack(&b->hd, AV_CODEC_ID_EAC3, b->rate, HD_MAX, b->in);
		break;
	case AV_CODEC_ID_DTS:
		core = dts_core(data, size);
		if (core) pack(&b->core, AV_CODEC_ID_DTS, b->rate, CORE_MAX, b->in);
		core = (core + 3) & ~3;
		if (hd && size >= core + 4 && AV_RB32(data + core) == 0x64582025) pack(&b->hd, AV_CODEC_ID_DTS, b->rate, HD_MAX, b->in);
		break;
	case AV_CODEC_ID_TRUEHD:
		if (hd) pack(&b->hd, AV_CODEC_ID_TRUEHD, b->rate, HD_MAX, b->in);
		else b->encode = 1;
		break;
	default:
		b->encode = 1;
	}
	av_packet_unref(b->in);
}

int bitstream_frame(struct bitstream *b, const AVFrame *f)
{
	const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO, surround = AV_CHANNEL_LAYOUT_5POINT1_BACK;
	const int pcm = b->flags & HA_BITSTREAM_PCM, multi = pcm && f->ch_layout.nb_channels > 2;
	int rate = f->sample_rate, count;
	if (f->nb_samples <= 0 || rate <= 0 || !av_channel_layout_check(&f->ch_layout)) return -1;
	rate = surround_rate(rate);
	if (rate != b->rate || multi != b->multi) {
		b->rate = rate; b->multi = multi;
		close_pcm(b);
		avcodec_free_context(&b->encoder);
		close_mux(&b->core); close_mux(&b->hd);
	}
	b->channels = f->ch_layout.nb_channels;
	if (convert(&b->pcm, f, &stereo, pcm ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16, rate) < 0) return -1;
	if (multi) {
		if (!b->wide) b->wide = av_audio_fifo_alloc(AV_SAMPLE_FMT_S32, SURROUND_CHANNELS, 4 * AC3_SAMPLES);
		count = surround_convert(&b->surround, 0, (const uint8_t **)f->extended_data, f->nb_samples, &f->ch_layout, f->format, f->sample_rate, rate);
		if (!b->wide || count < 0 || av_audio_fifo_write(b->wide, (void **)&b->surround.data, count) < count) return -1;
	}
	if (pcm && !multi) b->core.size = 0;
	else if (b->encode) {
		const AVChannelLayout *layout = b->channels > 2 ? &surround : &stereo;
		if ((!b->encoder || av_channel_layout_compare(&b->encoder->ch_layout, layout)) && open_encoder(b, layout) < 0) return -1;
		if (convert(&b->ac3, f, layout, AV_SAMPLE_FMT_FLTP, rate) < 0) return -1;
	}
	b->waiting = 0;
	return 0;
}

int bitstream_ready(struct bitstream *b)
{
	const int pcm = b->flags & HA_BITSTREAM_PCM;
	if (b->waiting || !b->pcm.fifo) return 0;
	if (!(b->flags & BURSTS) || (pcm && !b->multi)) return av_audio_fifo_size(b->pcm.fifo) >= TRUEHD_SAMPLES;
	if (b->encode) encode(b);
	/* AC3+ in frames of less than 1536 samples: the encoder may be ahead by a part */
	if (b->id == AV_CODEC_ID_EAC3 && b->encode && b->hd.mux) return b->hd.size != 0;
	/* the PCM does not wait for a burst that never comes */
	return b->core.size || b->hd.size || (pcm && av_audio_fifo_size(b->pcm.fifo) >= 4 * AC3_SAMPLES);
}

HI_HA_ERRORTYPE_E bitstream_take(struct bitstream *b, HI_HADECODE_OUTPUT_S *out)
{
	uint8_t *pcm = (uint8_t *)out->ps32PcmOutBuf, *wide;
	uint8_t *bits = (uint8_t *)out->ps32BitsOutBuf;
	int truehd = b->hd.size && b->id == AV_CODEC_ID_TRUEHD;
	int count = b->core.size ? b->core.size / 4 : b->id == AV_CODEC_ID_EAC3 ? b->hd.size / 16 : b->hd.size / 64, read, left;
	const int stereo = b->flags & HA_BITSTREAM_PCM ? 8 : 4, eight = b->multi ? SURROUND_CHANNELS * 4 : 0;	/* bytes per sample */
	unsigned sizes = b->core.size;

	if (!count) count = TRUEHD_SAMPLES;
	if (!pcm || out->u32PcmOutBufSize < (unsigned)count * (stereo + eight) ||
	    (sizes + b->hd.size && (!bits || out->u32BitsOutBufSize < b->core.size + b->hd.size))) {
		b->core.size = b->hd.size = 0;
		return HA_ErrorInvalidParameter;
	}
	read = av_audio_fifo_read(b->pcm.fifo, (void **)&pcm, count);
	if (read < 0) read = 0;
	memset(pcm + read * stereo, 0, (count - read) * stereo);
	if (b->multi) {
		wide = pcm + count * stereo;
		read = av_audio_fifo_read(b->wide, (void **)&wide, count);
		if (read < 0) read = 0;
		memset(wide + read * eight, 0, (count - read) * eight);
	}
	/* PCM and bursts drift apart after damaged packets */
	left = av_audio_fifo_size(b->pcm.fifo);
	if (left > 3 * AC3_SAMPLES) {
		av_audio_fifo_drain(b->pcm.fifo, left - AC3_SAMPLES);
		if (b->multi && av_audio_fifo_size(b->wide) >= left - AC3_SAMPLES) av_audio_fifo_drain(b->wide, left - AC3_SAMPLES);
	}
	if (b->core.size) memcpy(bits, b->core.data, b->core.size);
	/* the driver finds the second one behind the first */
	if (b->hd.size && b->hd.size <= 0xffff) {
		memcpy(bits + b->core.size, b->hd.data, b->hd.size);
		sizes = b->core.size ? b->core.size | b->hd.size << 16 : b->hd.size;
	}
	b->core.size = b->hd.size = 0;
	out->u32PcmOutSamplesPerFrame = count | (truehd ? IEC_TRUEHD << 16 : 0);
	out->u32BitsOutBytesPerFrame = sizes;
	out->bInterleaved = HI_TRUE;
	out->u32BitPerSample = b->flags & HA_BITSTREAM_PCM ? 24 : 16;
	out->u32OutChannels = b->multi ? SURROUND_OUT : 2;
	out->u32OutSampleRate = b->rate;
	out->u32OrgChannels = b->channels;
	out->u32OrgSampleRate = b->rate;
	out->u32BitRate = 0;
	out->u32FrameIndex = b->index++;
	return HA_ErrorNone;
}
