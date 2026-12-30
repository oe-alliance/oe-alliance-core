/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Bitstream for an AV receiver (IEC 61937) next to the PCM of a decoder library. */
#ifndef READER_HA_BITSTREAM_H
#define READER_HA_BITSTREAM_H
#include <stdint.h>

/* private data of the open parameters with HD_DEC_MODE_SIMUL */
#define HA_BITSTREAM_MAGIC 0x36313933u
#define HA_BITSTREAM_CORE 1	/* AC3 or DTS, also for S/PDIF. Other formats are encoded as AC3. */
#define HA_BITSTREAM_HD 2	/* AC3+, DTS-HD and TrueHD, HDMI only */
#define HA_BITSTREAM_PCM 4	/* 5.1 and 7.1 as PCM on HDMI, instead of HA_BITSTREAM_HD */
struct ha_bitstream_config { uint32_t magic, flags; };

#ifdef HA_BITSTREAM_CODEC
#include <libavcodec/avcodec.h>
#include "hi_audio_codec.h"
struct bitstream;
struct bitstream *bitstream_open(enum AVCodecID id, unsigned flags);
void bitstream_close(struct bitstream *b);
unsigned bitstream_capacity(const struct bitstream *b);
/* size of the PCM, 0 = stereo with 16 bits */
unsigned bitstream_pcm_capacity(const struct bitstream *b);
/* a packet before and its frame behind the decoder */
void bitstream_packet(struct bitstream *b, const uint8_t *data, int size);
int bitstream_frame(struct bitstream *b, const AVFrame *frame);
int bitstream_ready(struct bitstream *b);
HI_HA_ERRORTYPE_E bitstream_take(struct bitstream *b, HI_HADECODE_OUTPUT_S *out);
#endif
#endif
