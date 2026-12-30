/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_BOARD_ABI_H
#define HIDVB_BOARD_ABI_H
#include <linux/types.h>
#include <linux/ioctl.h>

struct hidvb_encoder_config {
	__u32 index, generation, enabled, bitrate, framerate, width, height;
	__u32 interlaced, aspect, hevc;
};
struct hidvb_board_serial { __u8 bytes[6]; };
#define HIDVB_READER_GET_ENCODER _IOWR('H', 0x39, struct hidvb_encoder_config)
#define HIDVB_READER_SET_SERIAL _IOW('H', 0x3a, struct hidvb_board_serial)
#endif
