/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* HiSilicon HA encoder ABI: AAC LC by FFmpeg, for the sound of a transcoded stream. The library of
 * the SDK is not built for hard float. One call takes the samples of one frame. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include "HA.AUDIO.AAC.encode.h"
#include "hi_audio_codec.h"

/* 6144 bits for each of two channels are the limit of the format */
#define MAX_FRAME_BYTES (2 * 6144 / 8 + 64)

struct encoder {
	AVCodecContext *codec;
	AVFrame *frame;
	AVPacket *packet;
};

static HI_HA_ERRORTYPE_E close_encoder(HI_VOID *handle)
{
	struct encoder *e = handle;
	if (e) {
		av_packet_free(&e->packet);
		av_frame_free(&e->frame);
		avcodec_free_context(&e->codec);
		free(e);
	}
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E open_encoder(HI_VOID **result, const HI_HAENCODE_OPENPARAM_S *attr)
{
	const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
	const AAC_ENC_CONFIG *config;
	struct encoder *e;
	av_log_set_level(AV_LOG_ERROR);
	if (!result || !attr || !attr->pCodecPrivateData || attr->u32CodecPrivateDataSize < sizeof(*config))
		return HA_ErrorInvalidParameter;
	*result = NULL;
	config = attr->pCodecPrivateData;
	if (config->coderFormat != AAC_FORMAT_LC || attr->s32BitPerSample != 16 || !attr->bInterleaved ||
	    attr->u32DesiredOutChannels < 1 || attr->u32DesiredOutChannels > 2) return HA_ErrorInvalidParameter;
	if (!codec) return HA_ErrorNotSupportCodec;
	e = calloc(1, sizeof(*e));
	if (!e) return HA_ErrorInsufficientResources;
	e->codec = avcodec_alloc_context3(codec);
	e->frame = av_frame_alloc();
	e->packet = av_packet_alloc();
	if (!e->codec || !e->frame || !e->packet) goto fail;
	e->codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
	e->codec->sample_rate = attr->u32DesiredSampleRate;
	e->codec->bit_rate = config->bitRate;
	av_channel_layout_default(&e->codec->ch_layout, attr->u32DesiredOutChannels);
	if (avcodec_open2(e->codec, codec, NULL) < 0 || (unsigned)e->codec->frame_size != attr->u32SamplePerFrame) goto fail;
	e->frame->format = e->codec->sample_fmt;
	e->frame->sample_rate = e->codec->sample_rate;
	e->frame->nb_samples = e->codec->frame_size;
	if (av_channel_layout_copy(&e->frame->ch_layout, &e->codec->ch_layout) < 0 ||
	    av_frame_get_buffer(e->frame, 0) < 0) goto fail;
	*result = e;
	return HA_ErrorNone;
fail:
	close_encoder(e);
	return HA_ErrorInsufficientResources;
}

static HI_HA_ERRORTYPE_E configure(HI_VOID *handle, HI_VOID *arg)
{
	(void)handle; (void)arg;
	return HA_ErrorNone;
}

static HI_HA_ERRORTYPE_E max_output(HI_VOID *handle, HI_U32 *size)
{
	if (!handle || !size) return HA_ErrorInvalidParameter;
	*size = MAX_FRAME_BYTES;
	return HA_ErrorNone;
}

/* The encoder is one frame behind: the first call has no output, which the caller skips. */
static HI_HA_ERRORTYPE_E encode(HI_VOID *handle, HI_HAENCODE_INPACKET_S *in, HI_HAENCODE_OUTPUT_S *out)
{
	struct encoder *e = handle;
	const int16_t *samples;
	unsigned bytes;
	int channels, c, i, result;
	if (!e || !in || !out || !in->pu8Data || !out->ps32BitsOutBuf) return HA_ErrorInvalidParameter;
	channels = e->codec->ch_layout.nb_channels;
	bytes = e->frame->nb_samples * channels * sizeof(*samples);
	if (in->u32Size < bytes) return HA_ErrorNotEnoughData;
	out->u32BitsOutBytesPerFrame = 0;
	out->u32BitRate = e->codec->bit_rate;
	if (av_frame_make_writable(e->frame) < 0) return HA_ErrorInsufficientResources;
	samples = (const int16_t *)in->pu8Data;
	for (c = 0; c < channels; c++) {
		float *plane = (float *)e->frame->data[c];
		for (i = 0; i < e->frame->nb_samples; i++) plane[i] = samples[i * channels + c] / 32768.0f;
	}
	in->pu8Data += bytes;
	in->u32Size -= bytes;
	if (avcodec_send_frame(e->codec, e->frame) < 0) return HA_ErrorStreamCorrupt;
	result = avcodec_receive_packet(e->codec, e->packet);
	if (result == AVERROR(EAGAIN)) return HA_ErrorNone;
	if (result < 0) return HA_ErrorStreamCorrupt;
	if ((unsigned)e->packet->size <= out->u32BitsOutBufSize) {
		memcpy(out->ps32BitsOutBuf, e->packet->data, e->packet->size);
		out->u32BitsOutBytesPerFrame = e->packet->size;
	}
	av_packet_unref(e->packet);
	return HA_ErrorNone;
}

__attribute__((visibility("default"))) HI_HA_ENCODE_S ha_audio_encode_entry = {
	.szName = (HI_PCHAR)"FFmpeg AAC",
	.enCodecID = HA_AUDIO_ID_AAC,
	.pszDescription = (HI_PCHAR)"AAC LC encoder of FFmpeg",
	.EncodeInit = open_encoder,
	.EncodeDeInit = close_encoder,
	.EncodeSetConfig = configure,
	.EncodeGetMaxBitsOutSize = max_output,
	.EncodeFrame = encode,
};
