/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SDK_DISPLAY_H
#define READER_SDK_DISPLAY_H
#include <stdint.h>
#include "hi_unf_disp.h"
#include "decoder-abi.h"

#define READER_GAMMA_HDR10 2	/* as Enigma2 counts it, see reader_frame_gamma() */

struct reader_display {
	unsigned sys, disp, intf, attached, hd_open, sd_open, hdmi, hdmi_open;
	unsigned hdmi_started, connected, current_mode, sink_valid;
	unsigned output_enabled;
	int colorspace;
	int hdr;		/* setting, HI_UNF_DISP_HDR_TYPE_E */
	int hdr_output;		/* what the driver was asked for, -1: nothing yet */
	unsigned hdr_source;	/* gamma of the picture as Enigma2 counts it, 0: SDR */
	unsigned hdr10_sink;
	unsigned windows;	/* on the screen, 2 and more: PiP */
	int fb;			/* /dev/fb0 for the size of the OSD, -1: not open */
	uint64_t supported_modes;
	HI_UNF_DISP_INTF_S interface;
};
int reader_sdk_result(const char *operation, int result);
int reader_display_init(struct reader_display *display, unsigned mode);
int reader_display_mode(struct reader_display *display, unsigned mode);
int reader_display_poll(struct reader_display *display);
int reader_display_hdr(struct reader_display *display);
int reader_display_osd(struct reader_display *display);
void reader_display_close(struct reader_display *display);
unsigned reader_display_parse_mode(const char *name);
const char *reader_display_mode_name(unsigned mode);
#endif
