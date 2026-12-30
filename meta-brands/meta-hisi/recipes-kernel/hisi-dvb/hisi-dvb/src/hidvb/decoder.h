/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_DECODER_H
#define HIDVB_DECODER_H
#include <linux/types.h>
struct dvb_adapter;
struct hidvb_decoder_state;
struct hidvb_rect;
enum hidvb_geometry_field { HIDVB_GEOMETRY_LEFT, HIDVB_GEOMETRY_TOP, HIDVB_GEOMETRY_WIDTH, HIDVB_GEOMETRY_HEIGHT, HIDVB_GEOMETRY_APPLY };
enum hidvb_video_control { HIDVB_VIDEO_ENABLE, HIDVB_VIDEO_ZORDER, HIDVB_VIDEO_FALLBACK_FRAMERATE };
int hidvb_decoder_snapshot(unsigned int decoder, struct hidvb_decoder_state *dst);
int hidvb_decoder_geometry_get(unsigned int decoder, struct hidvb_rect *dst);
int hidvb_decoder_geometry(unsigned int decoder, unsigned int field, u32 value);
int hidvb_decoder_control(unsigned int decoder, unsigned int control, u32 value);
int hidvb_decoder_mosaic(bool on);
bool hidvb_decoder_is_mosaic(void);
int hidvb_decoder_create(struct dvb_adapter *adapter);
void hidvb_decoder_destroy(void);
int hidvb_decoder_bind(unsigned int decoder, unsigned int stream,
		unsigned int demux_id, unsigned int pid, const void *owner);
void hidvb_decoder_unbind(unsigned int decoder, unsigned int stream, const void *owner);
void hidvb_decoder_video_status(struct hidvb_decoder_state *dst);
int hidvb_display_request(u32 mode);
u32 hidvb_display_current(void);
u64 hidvb_display_supported(void);
#endif
