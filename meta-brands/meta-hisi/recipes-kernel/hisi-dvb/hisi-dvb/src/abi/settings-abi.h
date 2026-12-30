/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_SETTINGS_ABI_H
#define HIDVB_SETTINGS_ABI_H
#include <linux/types.h>
#include <linux/ioctl.h>
#define HIDVB_SETTINGS_VERSION 3
#define HIDVB_SETTINGS_EDID_MAX 512
enum hidvb_setting {
	HSET_AC3, HSET_DTS, HSET_DELAY_PCM, HSET_DELAY_BITSTREAM,
	HSET_AVL, HSET_MUTE, HSET_VOLUME, HSET_ASPECT, HSET_POLICY, HSET_POLICY2,
	HSET_COLORSPACE, HSET_COLORIMETRY, HSET_HDR, HSET_HDMI_OUTPUT,
	HSET_EDID_BYPASS, HSET_AUDIO_SOURCE, HSET_ALPHA, HSET_WSS,
	HSET_AVS_COLOR, HSET_AVS_INPUT, HSET_MODE24, HSET_MODE50, HSET_MODE60,
	HSET_ZAP, HSET_BRIGHTNESS, HSET_CONTRAST, HSET_HUE, HSET_SATURATION,
	HSET_SHARPNESS, HSET_NR, HSET_DNR, HSET_FLESH, HSET_DYNAMIC_CONTRAST,
	HSET_FB_LEFT, HSET_FB_TOP, HSET_FB_WIDTH, HSET_FB_HEIGHT, HSET_FB_APPLY,
	HSET_PEP_APPLY, HSET_BTAUDIO, HSET_BTAUDIO_DELAY,
	HSET_AC3PLUS, HSET_DTSHD, HSET_AAC_TRANSCODE, HSET_MULTICHANNEL, HSET_COUNT
};
/* Values are proc ABI units, never SDK structure layouts. A revision changes
 * only on a committed write. FB fields commit a coherent margin snapshot. */
struct hidvb_settings {
	__u32 version, size, generation, reserved;
	__aligned_u64 active;
	__s32 value[HSET_COUNT];
	__u32 revision[HSET_COUNT];
};
struct hidvb_settings_report {
	__u32 version, size, generation, edid_length;
	__aligned_u64 completed;
	__aligned_u64 hardware; /* successful SDK-backed fields; stored preferences excluded */
	__s32 result[HSET_COUNT];
	__u8 edid[HIDVB_SETTINGS_EDID_MAX];
};
#define HIDVB_GET_SETTINGS _IOR('H', 0x42, struct hidvb_settings)
#define HIDVB_REPORT_SETTINGS _IOW('H', 0x43, struct hidvb_settings_report)
#endif
