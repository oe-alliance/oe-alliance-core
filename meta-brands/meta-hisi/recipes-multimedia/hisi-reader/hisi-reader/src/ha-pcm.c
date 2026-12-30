/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* PCM and WMA for the audio decoder of the HiSilicon SDK, stereo or as 5.1 and 7.1 (ha-surround.h).
 *
 * The players put a header before the data of each packet: length of the data (32 bit, big endian) and
 * WAVEFORMATEX (18 bytes, little endian) with its extra data. PCM is what GStreamer decodes itself: FLAC,
 * Vorbis, Opus, RealAudio and others. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include "hi_audio_codec.h"
#include "HA.AUDIO.MP2.decode.h"
#include "ha-bitstream.h"
#include "ha-pcm.h"
#include "ha-surround.h"

#define HEADER 22
#define ALIGN (32 - HEADER)
#define MAX_DATA 0x40000
#define MAX_EXTRA 64
#define MAX_SAMPLES 8192
#define SURROUND_SAMPLES 2048

struct decoder {
	/* PCM behind the header has to be aligned for the converter */
	_Alignas(32) uint8_t storage[ALIGN + HEADER + MAX_EXTRA + MAX_DATA + AV_INPUT_BUFFER_PADDING_SIZE];
	uint8_t *input;
	unsigned used, total;		/* total: length of the packet, 0 until its header is known */
	uint8_t format[18 + MAX_EXTRA];	/* the one of the converter */
	unsigned format_length;
	AVCodecContext *codec;		/* only WMA */
	AVPacket *packet;
	AVFrame *frame;
	SwrContext *converter;
	enum AVSampleFormat sample_format;
	unsigned channels, rate, output_rate;
	uint8_t *pcm;			/* stereo */
	bool surround_wanted, multi;	/* multi: stereo with 24 bits and the 8 channels of ha-surround.h */
	struct surround surround;
	unsigned pcm_size, pcm_count, pcm_read;	/* samples per channel */
	unsigned index;
};

static unsigned le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static unsigned le32(const uint8_t *p) { return le16(p) | (unsigned)le16(p + 2) << 16; }

/* length of the packet, 0: no header */
static unsigned packet_length(const uint8_t *p)
{
	unsigned data = (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
	unsigned tag = le16(p + 4), channels = le16(p + 6), rate = le32(p + 8), align = le16(p + 16);
	unsigned bits = le16(p + 18), extra = le16(p + 20);
	if (!data || data > MAX_DATA || !channels || channels > 8 || rate < 1000 || rate > 768000 || !align || extra > MAX_EXTRA) return 0;
	if (tag == 1) {
		if ((bits != 8 && bits != 16 && bits != 24 && bits != 32) || align != channels * bits / 8 || data % align || extra) return 0;
	} else if (tag < 0x160 || tag > 0x163) return 0;
	return HEADER + extra + data;
}

static void close_format(struct decoder *d)
{
	swr_free(&d->converter);
	avcodec_free_context(&d->codec);
	d->format_length = 0;
}

static HI_HA_ERRORTYPE_E close_decoder(void *handle)
{
	struct decoder *d = handle;
	if (d) {
		close_format(d);
		av_frame_free(&d->frame); av_packet_free(&d->packet);
		surround_close(&d->surround);
		free(d->pcm); free(d);
	}
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E open_decoder(void **result, const HI_HADECODE_OPENPARAM_S *attr)
{
	const struct ha_bitstream_config *config = attr ? attr->pCodecPrivateData : NULL;
	struct decoder *d;
	if (!result || !attr) return HA_ErrorInvalidParameter;
	*result = NULL;
	if (attr->enDecMode != HD_DEC_MODE_RAWPCM && (attr->enDecMode != HD_DEC_MODE_SIMUL || !config ||
	    attr->u32CodecPrivateDataSize != sizeof(*config) || config->magic != HA_BITSTREAM_MAGIC ||
	    config->flags != HA_BITSTREAM_PCM)) return HA_ErrorDecodeMode;
	if (posix_memalign((void **)&d, 32, sizeof(*d))) return HA_ErrorInsufficientResources;
	memset(d, 0, sizeof(*d)); d->input = d->storage + ALIGN;
	d->surround_wanted = attr->enDecMode == HD_DEC_MODE_SIMUL;
	d->packet = av_packet_alloc(); d->frame = av_frame_alloc();
	if (!d->packet || !d->frame) { close_decoder(d); return HA_ErrorInsufficientResources; }
	*result = d;
	return HA_ErrorNone;
}

static int open_converter(struct decoder *d, const AVChannelLayout *layout, enum AVSampleFormat format, unsigned rate)
{
	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	swr_free(&d->converter);
	d->sample_format = format; d->channels = layout->nb_channels; d->rate = rate;
	d->output_rate = rate < 8000 || rate > 192000 ? 48000 : rate;
	/* the buffer counts in samples, their size changes */
	if (d->multi != (d->surround_wanted && layout->nb_channels > 2)) {
		d->multi = !d->multi;
		free(d->pcm); d->pcm = NULL;
		d->pcm_size = d->pcm_count = d->pcm_read = 0;
	}
	if (d->multi) d->output_rate = surround_rate(d->output_rate);
	return swr_alloc_set_opts2(&d->converter, &stereo, d->multi ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16, d->output_rate, layout, format, rate, 0, NULL) < 0 ||
		swr_init(d->converter) < 0 ? -1 : 0;
}

/* format: WAVEFORMATEX with its extra data */
static int open_format(struct decoder *d, const uint8_t *format, unsigned length)
{
	static const enum AVCodecID ids[] = { AV_CODEC_ID_WMAV1, AV_CODEC_ID_WMAV2, AV_CODEC_ID_WMAPRO, AV_CODEC_ID_WMALOSSLESS };
	unsigned tag = le16(format), channels = le16(format + 2), rate = le32(format + 4), bits = le16(format + 14);
	AVChannelLayout layout;
	const AVCodec *codec;
	if (d->format_length == length && !memcmp(d->format, format, length)) return 0;
	close_format(d);
	fprintf(stderr, "ffmpeg audio: format 0x%x, %u channels, %u Hz, %u bits\n", tag, channels, rate, bits);
	if (tag == 1) {
		av_channel_layout_default(&layout, channels);
		if (open_converter(d, &layout, bits == 8 ? AV_SAMPLE_FMT_U8 : bits == 16 ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_S32, rate)) return -1;
	} else {
		codec = avcodec_find_decoder(ids[tag - 0x160]);
		d->codec = codec ? avcodec_alloc_context3(codec) : NULL;
		if (!d->codec) return -1;
		av_channel_layout_default(&d->codec->ch_layout, channels);
		d->codec->sample_rate = rate; d->codec->bit_rate = 8LL * le32(format + 8);
		d->codec->block_align = le16(format + 12); d->codec->bits_per_coded_sample = bits;
		d->codec->extradata = av_mallocz(length - 18 + AV_INPUT_BUFFER_PADDING_SIZE);
		if (!d->codec->extradata) return -1;
		memcpy(d->codec->extradata, format + 18, length - 18); d->codec->extradata_size = length - 18;
		if (avcodec_open2(d->codec, codec, NULL) < 0) return -1;
	}
	memcpy(d->format, format, length); d->format_length = length;
	return 0;
}

static unsigned stereo_bytes(const struct decoder *d) { return d->multi ? 2 * sizeof(int32_t) : 2 * sizeof(int16_t); }

static int convert(struct decoder *d, const uint8_t **data, unsigned samples, const AVChannelLayout *layout)
{
	uint8_t *out;
	int count = swr_get_out_samples(d->converter, samples);
	if (count < 0) return -1;
	if (d->pcm_count + count > d->pcm_size) {
		void *p = realloc(d->pcm, (d->pcm_count + count) * stereo_bytes(d));
		if (!p) return -1;
		d->pcm = p; d->pcm_size = d->pcm_count + count;
	}
	out = d->pcm + d->pcm_count * stereo_bytes(d);
	count = swr_convert(d->converter, &out, count, data, samples);
	if (count < 0) return -1;
	if (d->multi && surround_convert(&d->surround, d->pcm_count, data, samples, layout, d->sample_format, d->rate, d->output_rate) != count) return -1;
	d->pcm_count += count;
	return 0;
}

static int decode_packet(struct decoder *d)
{
	unsigned extra = le16(d->input + 20), length = d->total - HEADER - extra, i;
	uint8_t *data = d->input + HEADER + extra;
	int result;
	AVChannelLayout layout;
	d->pcm_count = d->pcm_read = 0;
	if (open_format(d, d->input + 4, 18 + extra)) { close_format(d); return -1; }
	if (!d->codec) {
		unsigned bits = le16(d->input + 18), samples = length / le16(d->input + 16);
		const uint8_t *planes[1] = { data };
		int32_t *wide = NULL;
		if (bits == 24) { /* 3 bytes per sample */
			wide = malloc(length / 3 * sizeof(*wide));
			if (!wide) return -1;
			for (i = 0; i < length / 3; i++) wide[i] = (int32_t)((uint32_t)data[3 * i] << 8 | (uint32_t)data[3 * i + 1] << 16 | (uint32_t)data[3 * i + 2] << 24);
			planes[0] = (const uint8_t *)wide;
		}
		av_channel_layout_default(&layout, d->channels);
		result = convert(d, planes, samples, &layout);
		free(wide);
		return result;
	}
	if (av_new_packet(d->packet, length) < 0) return -1;
	memcpy(d->packet->data, data, length);
	result = avcodec_send_packet(d->codec, d->packet);
	av_packet_unref(d->packet);
	if (result < 0) return -1;
	while (!avcodec_receive_frame(d->codec, d->frame)) {
		AVFrame *f = d->frame;
		if (!d->converter || d->sample_format != (enum AVSampleFormat)f->format || d->rate != (unsigned)f->sample_rate ||
		    d->channels != (unsigned)f->ch_layout.nb_channels) result = open_converter(d, &f->ch_layout, f->format, f->sample_rate);
		if (!result) result = convert(d, (const uint8_t **)f->extended_data, f->nb_samples, &f->ch_layout);
		av_frame_unref(f);
		if (result) return -1;
	}
	return 0;
}

static HI_HA_ERRORTYPE_E decode(void *handle, HI_HADECODE_INPACKET_S *input, HI_HADECODE_OUTPUT_S *out)
{
	struct decoder *d = handle;
	if (!d || !input || !out || input->s32Size < 0 || (input->s32Size && !input->pu8Data)) return HA_ErrorInvalidParameter;
	out->u32PcmOutSamplesPerFrame = 0; out->u32BitsOutBytesPerFrame = 0;
	out->stPtsInfo.unAdPts.u32SwAdDecoderBytesLeft = 0;
	for (;;) {
		unsigned need, count, stereo = stereo_bytes(d), eight = SURROUND_CHANNELS * sizeof(int32_t);
		if (d->pcm_read < d->pcm_count) {
			count = d->pcm_count - d->pcm_read;
			if (count > (d->multi ? SURROUND_SAMPLES : MAX_SAMPLES)) count = d->multi ? SURROUND_SAMPLES : MAX_SAMPLES;
			if (!out->ps32PcmOutBuf || out->u32PcmOutBufSize < count * (stereo + (d->multi ? eight : 0))) return HA_ErrorInvalidParameter;
			memcpy(out->ps32PcmOutBuf, d->pcm + d->pcm_read * stereo, count * stereo);
			if (d->multi) memcpy((uint8_t *)out->ps32PcmOutBuf + count * stereo, d->surround.data + d->pcm_read * SURROUND_CHANNELS, count * eight);
			d->pcm_read += count;
			out->u32PcmOutSamplesPerFrame = count; out->bInterleaved = HI_TRUE; out->u32BitPerSample = d->multi ? 24 : 16;
			out->u32OutChannels = d->multi ? SURROUND_OUT : 2; out->u32OutSampleRate = d->output_rate;
			out->u32OrgChannels = d->channels; out->u32OrgSampleRate = d->rate;
			out->u32BitRate = 8 * le32(d->format + 8); out->u32FrameIndex = d->index++;
			/* The SDK looks for the time stamp of the next output this many bytes back. */
			if (d->pcm_read < d->pcm_count) out->stPtsInfo.unPts.u32SwDecoderBytesLeft = d->total;
			else { out->stPtsInfo.unPts.u32SwDecoderBytesLeft = 0; d->used = d->total = 0; }
			return HA_ErrorNone;
		}
		need = (d->total ? d->total : HEADER) - d->used;
		count = (unsigned)input->s32Size < need ? (unsigned)input->s32Size : need;
		memcpy(d->input + d->used, input->pu8Data, count);
		d->used += count; input->pu8Data += count; input->s32Size -= count;
		if (count < need) {
			out->stPtsInfo.unPts.u32SwDecoderBytesLeft = d->used;
			return HA_ErrorNotEnoughData;
		}
		if (!d->total) {
			d->total = packet_length(d->input);
			if (!d->total) memmove(d->input, d->input + 1, --d->used); /* look for the next header, e.g. after a jump */
			continue;
		}
		if (decode_packet(d) || !d->pcm_count) {
			bool empty = !d->pcm_count && d->codec;
			d->used = d->total = 0; d->pcm_count = d->pcm_read = 0;
			out->stPtsInfo.unPts.u32SwDecoderBytesLeft = 0;
			if (!empty) return HA_ErrorStreamCorrupt;
		}
	}
}

static HI_HA_ERRORTYPE_E configure(void *handle, void *arg)
{
	(void)handle;
	if (!arg) return HA_ErrorInvalidParameter;
	switch (*(HI_U32 *)arg) {
	case HA_CODEC_PACKETDECODER_QUERY_CMD: ((HA_CODEC_PACKETDECODER_QUERY_PARAM_S *)arg)->bPacketDecoder = HI_FALSE; break;
	case HA_CODEC_HARDWARECODEC_QUERY_CMD: ((HA_CODEC_HARDWARECODER_QUERY_PARAM_S *)arg)->bHwCodec = HI_FALSE; break;
	case HA_CODEC_DUAL_DECODE_QUERY_CMD: ((HA_CODEC_DUALDECODE_QUERY_PARAM_S *)arg)->bDualDecSupport = HI_FALSE; break;
	case HA_CODEC_GET_DECOPENPARAM_CMD: {
		HI_HADECODE_OPENPARAM_S *attr = ((HA_CODEC_GET_DECOPENPARAM_PARAM_S *)arg)->pstDecodeParams;
		if (!attr) return HA_ErrorInvalidParameter;
		HA_MP2_DecGetDefalutOpenParam(attr);
		break;
	}
	default: return HA_ErrorNotSupportCodec;
	}
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E pcm_capacity(void *handle, HI_U32 *size)
{
	(void)handle;
	if (!size) return HA_ErrorInvalidParameter;
	*size = SURROUND_SAMPLES * SURROUND_OUT * sizeof(int32_t);	/* more than MAX_SAMPLES of stereo sound */
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E bits_capacity(void *handle, HI_U32 *size)
{
	(void)handle;
	if (!size) return HA_ErrorInvalidParameter;
	*size = 0;
	return HA_ErrorNone;
}

HI_HA_DECODE_S ha_audio_decode_entry = {
	.szName = "PCM/WMA", .enCodecID = HA_AUDIO_ID_READER_PCM, .uVersion = { .u32Version = 0x10000000 },
	.pszDescription = "PCM and WMA of the DVB players",
	.DecInit = open_decoder, .DecDeInit = close_decoder, .DecSetConfig = configure,
	.DecGetMaxPcmOutSize = pcm_capacity, .DecGetMaxBitsOutSize = bits_capacity, .DecDecodeFrame = decode
};
