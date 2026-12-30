/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_ENCODER_TS_H
#define HIDVB_ENCODER_TS_H
#include <stdint.h>
#include <stddef.h>
struct encoder_ts {
	int fd;
	unsigned hevc, audio;
	unsigned char continuity[4];
	uint64_t last_tables;
	int have_tables;
};
#define ENCODER_TS_NO_PTS UINT64_MAX
/* key: a player can start with this picture. The HLS and RTSP server cuts the stream at these. */
int encoder_ts_frame(struct encoder_ts *mux, int audio, int key, const unsigned char *data,
		size_t length, uint64_t pts90k);
#endif
