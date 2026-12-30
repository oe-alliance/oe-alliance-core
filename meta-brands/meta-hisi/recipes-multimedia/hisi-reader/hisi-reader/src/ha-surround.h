/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* 5.1 and 7.1 as PCM for HDMI. The driver takes 8 channels with 24 bits in 32 behind the stereo sound of a
 * frame and announces them as 7.1 (CEA-861, 0x13): front, LFE, center, surround, back. 5.1 has no back. */
#ifndef READER_HA_SURROUND_H
#define READER_HA_SURROUND_H
#include <stdint.h>
#include <stdlib.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>

#define SURROUND_CHANNELS 8
/* number of channels for the driver: stereo and surround */
#define SURROUND_OUT (2 + SURROUND_CHANNELS)

struct surround {
	SwrContext *swr;
	AVChannelLayout layout;
	int format, rate, output_rate;
	int32_t *data;		/* interleaved */
	int size;		/* samples per channel */
};

static inline void surround_close(struct surround *s)
{
	swr_free(&s->swr);
	av_channel_layout_uninit(&s->layout);
	free(s->data);
	s->data = NULL; s->size = 0;
}

/* The receivers get 32, 44.1 or 48 kHz. */
static inline int surround_rate(int rate)
{
	while (rate > 48000) rate /= 2;
	while (rate < 32000) rate *= 2;
	return rate;
}

/* Appends to s->data behind the first "used" samples, returns the number of new ones. */
static inline int surround_convert(struct surround *s, int used, const uint8_t **data, int samples,
	const AVChannelLayout *layout, int format, int rate, int output_rate)
{
	/* place of the channels of FFmpeg: FL FR FC LFE (BL BR) SL SR */
	static const uint8_t five[] = { 0, 1, 3, 2, 4, 5 }, seven[] = { 0, 1, 3, 2, 6, 7, 4, 5 };
	const AVChannelLayout side = AV_CHANNEL_LAYOUT_5POINT1, back = AV_CHANNEL_LAYOUT_7POINT1;
	const int wide = layout->nb_channels > 6, channels = wide ? 8 : 6;
	const uint8_t *place = wide ? seven : five;
	uint8_t *planes[SURROUND_CHANNELS] = { NULL };
	int count, linesize, c, i;

	if (!s->swr || format != s->format || rate != s->rate || output_rate != s->output_rate ||
	    av_channel_layout_compare(&s->layout, layout)) {
		swr_free(&s->swr);
		av_channel_layout_uninit(&s->layout);
		if (swr_alloc_set_opts2(&s->swr, wide ? &back : &side, AV_SAMPLE_FMT_S32P, output_rate, layout, format, rate, 0, NULL) < 0 ||
		    swr_init(s->swr) < 0 || av_channel_layout_copy(&s->layout, layout) < 0) { swr_free(&s->swr); return -1; }
		s->format = format; s->rate = rate; s->output_rate = output_rate;
	}
	count = swr_get_out_samples(s->swr, samples);
	if (count <= 0 || av_samples_alloc(planes, &linesize, channels, count, AV_SAMPLE_FMT_S32P, 0) < 0) return -1;
	count = swr_convert(s->swr, planes, count, data, samples);
	if (count > 0 && used + count > s->size) {
		void *p = realloc(s->data, (size_t)(used + count) * SURROUND_CHANNELS * sizeof(int32_t));
		if (p) { s->data = p; s->size = used + count; }
		else count = -1;
	}
	if (count > 0) {
		int32_t *out = s->data + (size_t)used * SURROUND_CHANNELS;
		for (c = 0; c < SURROUND_CHANNELS; c++) {
			const int32_t *in = c < channels ? (const int32_t *)planes[c] : NULL;
			int32_t *to = out + (in ? place[c] : c);
			for (i = 0; i < count; i++, to += SURROUND_CHANNELS) *to = in ? in[i] : 0;
		}
	}
	av_freep(&planes[0]);
	return count;
}
#endif
