/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef READER_HV_FFMPEG_H
#define READER_HV_FFMPEG_H
#include <stddef.h>

/* Stream type for everything without hardware decoder. The codec data (VIDEO_SET_CODEC_DATA) starts with the
 * name of the decoder in FFmpeg (16 bytes), width, height and picture rate in 1/1000 Hz (32 bit, big endian, 0:
 * unknown), then come the data of the container. The pictures have the same envelope as VP8. */
#define READER_CODEC_SOFTWARE 64
#define READER_SOFTWARE_HEADER 28

/* Passed as pCodecContext of HI_UNF_VCODEC_ATTR_S with the type HI_UNF_VCODEC_TYPE_INDEO5, which the hardware
 * does not know. It must stay valid as long as the channel has this type. */
struct hv_ffmpeg_attr {
	char name[16];			/* name of the FFmpeg decoder */
	unsigned parse;			/* 1: byte stream, 0: one buffer is one picture */
	unsigned width, height;		/* 0: from the stream */
	unsigned rate;			/* 1/1000 Hz, 0: from the stream or the time stamps */
	int speed;			/* 1000: normal; may change without a new generation */
	/* Time stamp of the sound that is heard minus CLOCK_MONOTONIC, both in ms and modulo 2^32. May change at any time. */
	volatile unsigned clock;
	volatile int clock_valid;
	volatile int format;		/* from the decoder: 0 no picture yet, 1 the hardware can decode it, 2 it cannot */
	unsigned generation;		/* changes with any other value */
	const unsigned char *extradata;
	size_t extradata_length;
};
#endif
