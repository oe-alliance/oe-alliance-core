/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* HiSilicon HA software decoder ABI. Each AVPLAY owns one decoder and parser. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include "hi_audio_codec.h"
#include "HA.AUDIO.MP2.decode.h"
#define HA_BITSTREAM_CODEC
#include "ha-bitstream.h"
#include "ha-pcm.h"

/* One library per codec, selected by HA_BUILD_MPEG, HA_BUILD_AAC, HA_BUILD_EAC3, HA_BUILD_DTS or HA_BUILD_TRUEHD. */
#if defined(HA_BUILD_TRUEHD)
#define CODEC_ID AV_CODEC_ID_TRUEHD
#define HA_ID HA_AUDIO_ID_READER_TRUEHD
#define CODEC_NAME "FFmpeg TrueHD"
#define SUPPORTED(format) ((format) == FORMAT_TRUEHD)
#elif defined(HA_BUILD_DTS)
#define CODEC_ID AV_CODEC_ID_DTS
#define HA_ID HA_AUDIO_ID_CUSTOM_1
#define CODEC_NAME "FFmpeg DTS"
#define SUPPORTED(format) ((format) == FORMAT_DTS)
#elif defined(HA_BUILD_EAC3)
#define CODEC_ID AV_CODEC_ID_EAC3
#define HA_ID HA_AUDIO_ID_CUSTOM_0
#define CODEC_NAME "FFmpeg AC3/EAC3"
#define SUPPORTED(format) ((format) == FORMAT_AC3 || (format) == FORMAT_EAC3)
#elif defined(HA_BUILD_AAC)
#define CODEC_ID AV_CODEC_ID_AAC
#define HA_ID HA_AUDIO_ID_AAC
#define CODEC_NAME "FFmpeg AAC"
#define SUPPORTED(format) ((format) == FORMAT_AAC)
#elif defined(HA_BUILD_MPEG)
#define CODEC_ID AV_CODEC_ID_MP2
#define HA_ID HA_AUDIO_ID_MP2
#define CODEC_NAME "FFmpeg MPEG layer 1-3"
#define SUPPORTED(format) ((format) == FORMAT_MP1 || (format) == FORMAT_MP2 || (format) == FORMAT_MP3)
#else
#error "no codec selected"
#endif

#define INPUT_CHUNK 16384
#define MAX_SAMPLES 8192
#define FRAME_BYTES (MAX_SAMPLES * 2 * sizeof(int16_t))

#ifdef HA_BUILD_AAC
/* room for two frames of the largest size and the rest of a third one */
#define PROBE_SIZE 0x8000
#endif

struct decoder {
	AVCodecContext *codec;
	AVCodecParserContext *parser;
	AVPacket *packet;
	AVFrame *frame;
	SwrContext *converter;
	struct bitstream *bits;
	AVChannelLayout input_layout;
	int input_format;
	int input_rate;
	unsigned buffered;
	unsigned index;
	bool detected;
#ifdef HA_BUILD_AAC
	uint8_t probe[PROBE_SIZE];
	int probed;
#endif
	uint8_t input[INPUT_CHUNK + AV_INPUT_BUFFER_PADDING_SIZE];
};

static HI_HA_ERRORTYPE_E close_decoder(void *handle)
{
	struct decoder *d = handle;
	if (d) {
		bitstream_close(d->bits);
		swr_free(&d->converter);
		av_channel_layout_uninit(&d->input_layout);
		av_frame_free(&d->frame);
		av_packet_free(&d->packet);
		if (d->parser) av_parser_close(d->parser);
		avcodec_free_context(&d->codec);
		free(d);
	}
	return HA_ErrorNone;
}

static int start_codec(struct decoder *d, enum AVCodecID id)
{
	const AVCodec *codec = avcodec_find_decoder(id);
	if (d->parser) av_parser_close(d->parser);
	avcodec_free_context(&d->codec);
	d->parser = av_parser_init(id);
	d->codec = codec ? avcodec_alloc_context3(codec) : NULL;
	return !d->codec || !d->parser || avcodec_open2(d->codec, codec, NULL) < 0 ? -1 : 0;
}

#ifdef HA_BUILD_AAC
static int adts_length(const uint8_t *p)
{
	int length = (p[3] & 3) << 11 | p[4] << 3 | p[5] >> 5;
	return p[0] == 0xff && (p[1] & 0xf6) == 0xf0 && (p[2] >> 2 & 15) < 13 && length > 7 ? length : 0;
}

static int loas_length(const uint8_t *p)
{
	return p[0] == 0x56 && (p[1] & 0xe0) == 0xe0 ? 3 + ((p[1] & 0x1f) << 8 | p[2]) : 0;
}

/* The stream types 0x0f (ADTS) and 0x11 (LATM/LOAS) share one SDK codec ID.
 * Two frame headers at the right distance decide, otherwise the first bytes. */
static enum AVCodecID aac_transport(const uint8_t *p, int size)
{
	int i, length;
	for (i = 0; i + 6 <= size; i++) {
		length = adts_length(p + i);
		if (length && i + length + 6 <= size && adts_length(p + i + length)) return AV_CODEC_ID_AAC;
		length = loas_length(p + i);
		if (length && i + length + 6 <= size && loas_length(p + i + length)) return AV_CODEC_ID_AAC_LATM;
	}
	if (size < 6) return AV_CODEC_ID_NONE;
	return adts_length(p) ? AV_CODEC_ID_AAC : loas_length(p) ? AV_CODEC_ID_AAC_LATM : AV_CODEC_ID_NONE;
}

/* With DVB-T2 the packets do not begin with a frame and are shorter than two of them. */
static enum AVCodecID probe_transport(struct decoder *d, const uint8_t *p, int size)
{
	int keep;
	if (size > PROBE_SIZE) { p += size - PROBE_SIZE; size = PROBE_SIZE; }
	keep = d->probed < PROBE_SIZE - size ? d->probed : PROBE_SIZE - size;
	memmove(d->probe, d->probe + d->probed - keep, keep);
	memcpy(d->probe + keep, p, size);
	d->probed = keep + size;
	return aac_transport(d->probe, d->probed);
}
#endif

static HI_HA_ERRORTYPE_E open_decoder(void **result, const HI_HADECODE_OPENPARAM_S *attr)
{
	const struct ha_bitstream_config *config;
	struct decoder *d;
	unsigned flags = 0;
	if (!result || !attr) return HA_ErrorInvalidParameter;
	*result = NULL;
	if (attr->enDecMode != HD_DEC_MODE_RAWPCM) {
		config = attr->pCodecPrivateData;
		if (attr->enDecMode != HD_DEC_MODE_SIMUL || !config || attr->u32CodecPrivateDataSize != sizeof(*config) ||
		    config->magic != HA_BITSTREAM_MAGIC) return HA_ErrorDecodeMode;
		flags = config->flags;
	}
	if (!avcodec_find_decoder(CODEC_ID)) return HA_ErrorNotSupportCodec;
	d = calloc(1, sizeof(*d));
	if (!d) return HA_ErrorInsufficientResources;
	d->packet = av_packet_alloc();
	d->frame = av_frame_alloc();
	/* the 40 samples of a TrueHD packet are too few for a frame of the driver */
	if (flags || CODEC_ID == AV_CODEC_ID_TRUEHD) d->bits = bitstream_open(CODEC_ID, flags);
	if (!d->packet || !d->frame || (flags && !d->bits) || start_codec(d, CODEC_ID) < 0) {
		close_decoder(d);
		return HA_ErrorInsufficientResources;
	}
	*result = d;
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E configure(void *handle, void *arg)
{
	(void)handle;
	if (!arg) return HA_ErrorInvalidParameter;
	switch (*(HI_U32 *)arg) {
	case HA_CODEC_PACKETDECODER_QUERY_CMD:
		((HA_CODEC_PACKETDECODER_QUERY_PARAM_S *)arg)->bPacketDecoder = HI_FALSE;
		break;
	case HA_CODEC_HARDWARECODEC_QUERY_CMD:
		((HA_CODEC_HARDWARECODER_QUERY_PARAM_S *)arg)->bHwCodec = HI_FALSE;
		break;
	case HA_CODEC_DUAL_DECODE_QUERY_CMD:
		((HA_CODEC_DUALDECODE_QUERY_PARAM_S *)arg)->bDualDecSupport = HI_FALSE;
		break;
	case HA_CODEC_FORMAT_QUERY_CMD: {
		HA_FORMAT_E format = ((HA_CODEC_FORMAT_QUERY_PARAM_S *)arg)->enFormat;
		return SUPPORTED(format) ? HA_ErrorNone : HA_ErrorNotSupportCodec;
	}
	case HA_CODEC_GET_DECOPENPARAM_CMD: {
		HI_HADECODE_OPENPARAM_S *attr = ((HA_CODEC_GET_DECOPENPARAM_PARAM_S *)arg)->pstDecodeParams;
		if (!attr) return HA_ErrorInvalidParameter;
		HA_MP2_DecGetDefalutOpenParam(attr);
		break;
	}
	default:
		return HA_ErrorNotSupportCodec;
	}
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E pcm_capacity(void *handle, HI_U32 *size)
{
	struct decoder *d = handle;
	if (!size) return HA_ErrorInvalidParameter;
	*size = d ? bitstream_pcm_capacity(d->bits) : 0;
	if (!*size) *size = FRAME_BYTES;
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E bits_capacity(void *handle, HI_U32 *size)
{
	struct decoder *d = handle;
	if (!size) return HA_ErrorInvalidParameter;
	*size = d ? bitstream_capacity(d->bits) : 0;
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E write_pcm(struct decoder *d, HI_HADECODE_OUTPUT_S *out)
{
	AVFrame *f = d->frame;
	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	uint8_t *dest = (uint8_t *)out->ps32PcmOutBuf;
	int count;
	if (f->nb_samples <= 0 || f->nb_samples > MAX_SAMPLES || f->sample_rate <= 0 ||
	    !av_channel_layout_check(&f->ch_layout) || !dest || out->u32PcmOutBufSize < f->nb_samples * 2u * sizeof(int16_t))
		return HA_ErrorInvalidParameter;
	if (!d->converter || f->format != d->input_format || f->sample_rate != d->input_rate ||
	    av_channel_layout_compare(&d->input_layout, &f->ch_layout)) {
		swr_free(&d->converter);
		av_channel_layout_uninit(&d->input_layout);
		if (swr_alloc_set_opts2(&d->converter, &stereo, AV_SAMPLE_FMT_S16, f->sample_rate,
					&f->ch_layout, f->format, f->sample_rate, 0, NULL) < 0 ||
		    swr_init(d->converter) < 0 || av_channel_layout_copy(&d->input_layout, &f->ch_layout) < 0) {
			swr_free(&d->converter);
			return HA_ErrorInsufficientResources;
		}
		d->input_format = f->format;
		d->input_rate = f->sample_rate;
	}
	count = swr_convert(d->converter, &dest, f->nb_samples, (const uint8_t **)f->extended_data, f->nb_samples);
	if (count != f->nb_samples) return HA_ErrorStreamCorrupt;
	out->u32PcmOutSamplesPerFrame = count;
	out->bInterleaved = HI_TRUE;
	out->u32BitPerSample = 16;
	out->u32BitsOutBytesPerFrame = 0;
	out->u32OutChannels = 2;
	out->u32OutSampleRate = f->sample_rate;
	out->u32OrgChannels = f->ch_layout.nb_channels;
	out->u32OrgSampleRate = f->sample_rate;
	out->u32BitRate = d->codec->bit_rate > 0 ? d->codec->bit_rate : 0;
	out->u32FrameIndex = d->index++;
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E decode(void *handle, HI_HADECODE_INPACKET_S *input, HI_HADECODE_OUTPUT_S *out)
{
	struct decoder *d = handle;
	int status;
	if (!d || !input || !out || input->s32Size < 0 || (input->s32Size && !input->pu8Data))
		return HA_ErrorInvalidParameter;
	out->u32PcmOutSamplesPerFrame = 0;
	out->u32BitsOutBytesPerFrame = 0;
	out->stPtsInfo.unAdPts.u32SwAdDecoderBytesLeft = 0;
	out->stPtsInfo.unPts.u32SwDecoderBytesLeft = d->buffered;
#ifdef HA_BUILD_AAC
	if (!d->detected && input->s32Size) {
		enum AVCodecID id = probe_transport(d, input->pu8Data, input->s32Size);
		if (id == AV_CODEC_ID_NONE) {
			input->pu8Data += input->s32Size;
			input->s32Size = 0;
			return HA_ErrorNotEnoughData;
		}
		if (id != CODEC_ID && start_codec(d, id) < 0) return HA_ErrorInsufficientResources;
		d->detected = true;
	}
#endif
	for (;;) {
		uint8_t *packet;
		int size, used, bytes;
		if (d->bits && bitstream_ready(d->bits)) return bitstream_take(d->bits, out);
		status = avcodec_receive_frame(d->codec, d->frame);
		if (status == 0) {
			HI_HA_ERRORTYPE_E result = !d->bits ? write_pcm(d, out) :
				bitstream_frame(d->bits, d->frame) < 0 ? HA_ErrorStreamCorrupt : HA_ErrorNone;
			av_frame_unref(d->frame);
			if (d->bits && result == HA_ErrorNone) continue;
			return result;
		}
		if (status != AVERROR(EAGAIN)) return HA_ErrorStreamCorrupt;
		if (!input->s32Size) return HA_ErrorNotEnoughData;
		bytes = input->s32Size < INPUT_CHUNK ? input->s32Size : INPUT_CHUNK;
		memcpy(d->input, input->pu8Data, bytes);
		memset(d->input + bytes, 0, AV_INPUT_BUFFER_PADDING_SIZE);
		used = av_parser_parse2(d->parser, d->codec, &packet, &size, d->input, bytes,
					AV_NOPTS_VALUE, AV_NOPTS_VALUE, -1);
		if (used < 0 || used > bytes || (!used && !size)) return HA_ErrorStreamCorrupt;
		input->pu8Data += used;
		input->s32Size -= used;
		/* Parser offsets discount discarded sync bytes as well as emitted packets. */
		d->buffered = d->parser->cur_offset > d->parser->next_frame_offset ?
			d->parser->cur_offset - d->parser->next_frame_offset : 0;
		out->stPtsInfo.unPts.u32SwDecoderBytesLeft = d->buffered;
		if (!size) continue;
		if (d->bits) bitstream_packet(d->bits, packet, size);
		if (av_new_packet(d->packet, size) < 0) return HA_ErrorInsufficientResources;
		memcpy(d->packet->data, packet, size);
		status = avcodec_send_packet(d->codec, d->packet);
		av_packet_unref(d->packet);
		if (status < 0) return HA_ErrorStreamCorrupt;
	}
}

HI_HA_DECODE_S ha_audio_decode_entry = {
	.szName = CODEC_NAME, .enCodecID = HA_ID, .uVersion = { .u32Version = 0x10000000 },
	.pszDescription = "FFmpeg stereo PCM decoder for HiSilicon AVPLAY",
	.DecInit = open_decoder, .DecDeInit = close_decoder, .DecSetConfig = configure,
	.DecGetMaxPcmOutSize = pcm_capacity, .DecGetMaxBitsOutSize = bits_capacity, .DecDecodeFrame = decode
};
