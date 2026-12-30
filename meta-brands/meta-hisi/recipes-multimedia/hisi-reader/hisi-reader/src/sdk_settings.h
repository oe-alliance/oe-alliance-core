/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SDK_SETTINGS_H
#define READER_SDK_SETTINGS_H
#include "settings-abi.h"
#include "sdk_session.h"
#include "sdk_display.h"
/* The SF8008 OEM MSP inserts an HDR enum before Dolby. Public SDK050 does not.
 * Override to 0 when linking/running the independently built SDK050 MSP pair. */
#ifndef READER_HDR_ABI_SF8008
#define READER_HDR_ABI_SF8008 1
#endif
struct reader_settings {
	struct hidvb_settings previous;
	struct hidvb_settings_report report;
	unsigned avplay[HIDVB_DECODER_COUNT], window[HIDVB_DECODER_COUNT], track[HIDVB_DECODER_COUNT];
	unsigned epoch[HIDVB_DECODER_COUNT], video_epoch[HIDVB_DECODER_COUNT], connected, mode, pq;
	int fb;
};
void reader_settings_init(struct reader_settings *settings);
int reader_settings_poll(struct reader_settings *settings, int reader_fd,
	struct reader_display *display, struct reader_session *sessions, unsigned count);
void reader_settings_close(struct reader_settings *settings);
HI_UNF_AVPLAY_STOP_MODE_E reader_settings_stop_mode(void);
unsigned reader_settings_zap_mode(void);
/* flags of ha-bitstream.h for a type of sound, 0 = PCM */
unsigned reader_settings_bitstream(HI_U32 type);
void reader_settings_codec(HI_UNF_ACODEC_ATTR_S *attr, unsigned bitstream);
int reader_settings_output(unsigned bitstream);
void reader_settings_sync(HI_UNF_SYNC_ATTR_S *sync, int base, int bitstream);
#endif
