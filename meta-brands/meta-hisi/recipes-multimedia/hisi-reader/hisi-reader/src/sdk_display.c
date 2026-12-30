/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "hi_unf_common.h"
#include "hi_unf_hdmi.h"
#include "sdk_display.h"

static const struct {
	const char *name;
	HI_UNF_ENC_FMT_E format;
} modes[HIDVB_MODE_COUNT] = {
	[HIDVB_MODE_UNSET] = {"unset", HI_UNF_ENC_FMT_BUTT},
	[HIDVB_MODE_576I50] = {"576i50", HI_UNF_ENC_FMT_PAL},
	[HIDVB_MODE_576P50] = {"576p50", HI_UNF_ENC_FMT_576P_50},
	[HIDVB_MODE_720P50] = {"720p50", HI_UNF_ENC_FMT_720P_50},
	[HIDVB_MODE_720P60] = {"720p60", HI_UNF_ENC_FMT_720P_60},
	[HIDVB_MODE_1080I50] = {"1080i50", HI_UNF_ENC_FMT_1080i_50},
	[HIDVB_MODE_1080I60] = {"1080i60", HI_UNF_ENC_FMT_1080i_60},
	[HIDVB_MODE_1080P24] = {"1080p24", HI_UNF_ENC_FMT_1080P_24},
	[HIDVB_MODE_1080P25] = {"1080p25", HI_UNF_ENC_FMT_1080P_25},
	[HIDVB_MODE_1080P30] = {"1080p30", HI_UNF_ENC_FMT_1080P_30},
	[HIDVB_MODE_1080P50] = {"1080p50", HI_UNF_ENC_FMT_1080P_50},
	[HIDVB_MODE_1080P60] = {"1080p60", HI_UNF_ENC_FMT_1080P_60},
	[HIDVB_MODE_2160P24] = {"2160p24", HI_UNF_ENC_FMT_3840X2160_24},
	[HIDVB_MODE_2160P25] = {"2160p25", HI_UNF_ENC_FMT_3840X2160_25},
	[HIDVB_MODE_2160P30] = {"2160p30", HI_UNF_ENC_FMT_3840X2160_30},
	[HIDVB_MODE_2160P50] = {"2160p50", HI_UNF_ENC_FMT_3840X2160_50},
	[HIDVB_MODE_2160P60] = {"2160p60", HI_UNF_ENC_FMT_3840X2160_60},
	[HIDVB_MODE_PAL] = {"pal", HI_UNF_ENC_FMT_PAL},
	[HIDVB_MODE_NTSC] = {"ntsc", HI_UNF_ENC_FMT_NTSC},
	[HIDVB_MODE_480I60] = {"480i", HI_UNF_ENC_FMT_NTSC},
	[HIDVB_MODE_480P60] = {"480p", HI_UNF_ENC_FMT_480P_60},
	[HIDVB_MODE_720P24] = {"720p24", HI_UNF_ENC_FMT_BUTT},
	[HIDVB_MODE_640X480P60] = {"640X480", HI_UNF_ENC_FMT_861D_640X480_60},
};

int reader_sdk_result(const char *operation, int result)
{
	fprintf(stderr, "reader sdk %s result=0x%08x\n", operation, (unsigned)result);
	return result;
}
#define TRY(call) do { int result = reader_sdk_result(#call, (call)); if (result) return result; } while (0)
#define CLEAN(call) (void)reader_sdk_result(#call, (call))

unsigned reader_display_parse_mode(const char *name)
{
	unsigned i;
	for (i = 1; i < HIDVB_MODE_COUNT; i++)
		if (!strcmp(name, modes[i].name)) return i;
	return HIDVB_MODE_UNSET;
}

const char *reader_display_mode_name(unsigned mode)
{
	return mode < HIDVB_MODE_COUNT ? modes[mode].name : "invalid";
}

/* The driver of the CV200 has no automatic mode. It converts what differs from the output: HLG to
 * HDR10, which it cannot send itself, and everything to SDR for a screen without HDR.
 * With a second window it converts nothing. HLG then leaves the box as it is, and a screen shows that
 * right as SDR but not as HDR10. Only a picture in HDR10 still needs HDR10. */
int reader_display_hdr(struct reader_display *d)
{
	int type = d->hdr;
	if (type == HI_UNF_DISP_HDR_TYPE_AUTO)
		type = d->hdr_source && d->hdr10_sink ? HI_UNF_DISP_HDR_TYPE_HDR10 : HI_UNF_DISP_HDR_TYPE_NONE;
	if (type == HI_UNF_DISP_HDR_TYPE_HDR10 && d->windows > 1 && d->hdr_source != READER_GAMMA_HDR10)
		type = HI_UNF_DISP_HDR_TYPE_NONE;
	if (type == d->hdr_output) return 0;
	d->hdr_output = type;
	fprintf(stderr, "reader display hdr setting=%d source=%u windows=%u output=%d\n", d->hdr, d->hdr_source, d->windows, type);
	return reader_sdk_result("DISP_SetHDRType", HI_UNF_DISP_SetHDRType(HI_UNF_DISPLAY1, (HI_UNF_DISP_HDR_TYPE_E)type));
}

/* The OSD covers its own number of pixels in the coordinates of the display. Let these follow the
 * framebuffer, then a skin or a program with 1920x1080 fills the screen like one with 1280x720.
 * Returns 1 when they have changed: the video windows must be set again. */
int reader_display_osd(struct reader_display *d)
{
	struct fb_var_screeninfo var;
	HI_U32 width, height;
	if (d->fb < 0) d->fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (d->fb < 0 || ioctl(d->fb, FBIOGET_VSCREENINFO, &var) || var.xres < 640 || var.yres < 480) return 0;
	if (HI_UNF_DISP_GetVirtualScreen(HI_UNF_DISPLAY1, &width, &height)) return 0;	/* four times a second: no log */
	if (width == var.xres && height == var.yres) return 0;
	fprintf(stderr, "reader display osd %ux%u -> %ux%u\n", width, height, var.xres, var.yres);
	TRY(HI_UNF_DISP_SetVirtualScreen(HI_UNF_DISPLAY1, var.xres, var.yres));
	return 1;
}

int reader_display_poll(struct reader_display *d)
{
	HI_UNF_HDMI_STATUS_S status;
	HI_UNF_EDID_BASE_INFO_S sink;
	HI_UNF_HDMI_ATTR_S attr;
	unsigned i;
	int result;
	memset(&status, 0, sizeof(status));
	result = HI_UNF_HDMI_GetStatus(HI_UNF_HDMI_ID_0, &status);
	if (result) return reader_sdk_result("HDMI_GetStatus", result);
	if (!status.bConnected) {
		if (d->hdmi_started) {
			TRY(HI_UNF_HDMI_Stop(HI_UNF_HDMI_ID_0));
			d->hdmi_started = 0;
		}
		if (d->connected) fprintf(stderr, "reader hdmi disconnected\n");
		d->connected = 0;
		d->supported_modes = 0;
		d->sink_valid = 0;
		return 0;
	}
	if (d->hdmi_started && d->connected && d->sink_valid) return 0;
	if (!d->output_enabled) { d->connected = 1; return 0; }
	d->connected = 1;
	memset(&sink, 0, sizeof(sink));
	result = HI_UNF_HDMI_GetSinkCapability(HI_UNF_HDMI_ID_0, &sink);
	if (d->hdmi_started && result) return 0;
	reader_sdk_result("HDMI_GetSinkCapability", result);
	d->sink_valid = !result;
	d->hdr10_sink = !result && sink.bHdrSupport && sink.stHdr.stEotf.bEotfSmpteSt2084;
	/* range of the screen for the conversion */
	if (!result) reader_sdk_result("DISP_SetSinkCapability", HI_UNF_DISP_SetSinkCapability(HI_UNF_DISPLAY1, &sink));
	d->supported_modes = 0;
	if (!result)
		for (i = 1; i < HIDVB_MODE_COUNT; i++)
			if (modes[i].format < HI_UNF_ENC_FMT_BUTT && sink.bSupportFormat[modes[i].format]) d->supported_modes |= UINT64_C(1) << i;
	TRY(HI_UNF_HDMI_GetAttr(HI_UNF_HDMI_ID_0, &attr));
	attr.bEnableHdmi = result ? HI_TRUE : sink.bSupportHdmi;
	attr.bEnableVideo = HI_TRUE;
	attr.enVidOutMode = d->colorspace < 0 ? HI_UNF_HDMI_VIDEO_MODE_RGB444 : (HI_UNF_HDMI_VIDEO_MODE_E)d->colorspace;
	attr.bEnableAudio = attr.bEnableHdmi;
	attr.bEnableAviInfoFrame = attr.bEnableHdmi;
	attr.bEnableAudInfoFrame = attr.bEnableHdmi;
	attr.bEnableSpdInfoFrame = HI_FALSE;
	attr.bEnableMpegInfoFrame = HI_FALSE;
	TRY(HI_UNF_HDMI_SetAttr(HI_UNF_HDMI_ID_0, &attr));
	if (!d->hdmi_started) {
		TRY(HI_UNF_HDMI_Start(HI_UNF_HDMI_ID_0));
		d->hdmi_started = 1;
	}
	fprintf(stderr, "reader hdmi connected edid_modes=0x%llx\n", (unsigned long long)d->supported_modes);
	return 0;
}

int reader_display_mode(struct reader_display *d, unsigned mode)
{
	HI_UNF_ENC_FMT_E actual;
	unsigned i;
	if (!mode || mode >= HIDVB_MODE_COUNT) return -EINVAL;
	if (modes[mode].format == HI_UNF_ENC_FMT_BUTT) return -ENOTSUP;
	if (d->hdmi_started) {
		TRY(HI_UNF_HDMI_Stop(HI_UNF_HDMI_ID_0));
		d->hdmi_started = 0;
	}
	TRY(HI_UNF_DISP_SetFormat(HI_UNF_DISPLAY1, modes[mode].format));
	/* Match the OEM HD/SD clock-family selection, without persisting SDK bytes. */
	TRY(HI_UNF_DISP_SetFormat(HI_UNF_DISPLAY0,
		(mode == HIDVB_MODE_NTSC || mode == HIDVB_MODE_480I60 || mode == HIDVB_MODE_480P60 ||
		 mode == HIDVB_MODE_720P60 || mode == HIDVB_MODE_1080I60 || mode == HIDVB_MODE_1080P60 ||
		 mode == HIDVB_MODE_1080P30 || mode == HIDVB_MODE_2160P24 || mode == HIDVB_MODE_2160P30 ||
		 mode == HIDVB_MODE_2160P60) ? HI_UNF_ENC_FMT_NTSC : HI_UNF_ENC_FMT_PAL));
	TRY(HI_UNF_DISP_GetFormat(HI_UNF_DISPLAY1, &actual));
	d->current_mode = HIDVB_MODE_UNSET;
	for (i = 1; i < HIDVB_MODE_COUNT; i++)
		if (modes[i].format == actual) d->current_mode = i;
	if (actual == modes[mode].format) d->current_mode = mode;
	fprintf(stderr, "reader display requested=%s readback=%s sdk_format=%u\n", modes[mode].name, reader_display_mode_name(d->current_mode), actual);
	if (actual != modes[mode].format) return -EIO;
	return d->hdmi_open ? reader_display_poll(d) : 0;
}

int reader_display_init(struct reader_display *d, unsigned mode)
{
	HI_UNF_HDMI_OPEN_PARA_S open;
	HI_UNF_DISP_BG_COLOR_S black;
	HI_UNF_DISP_OFFSET_S offset;
	memset(d, 0, sizeof(*d));
	d->output_enabled = 1; d->colorspace = -1; d->fb = -1;
	d->hdr = HI_UNF_DISP_HDR_TYPE_AUTO; d->hdr_output = -1;
	TRY(HI_SYS_Init()); d->sys = 1;
	TRY(HI_UNF_DISP_Init()); d->disp = 1;
	d->interface.enIntfType = HI_UNF_DISP_INTF_TYPE_HDMI;
	d->interface.unIntf.enHdmi = HI_UNF_HDMI_ID_0;
	TRY(HI_UNF_DISP_AttachIntf(HI_UNF_DISPLAY1, &d->interface, 1)); d->intf = 1;
	TRY(HI_UNF_DISP_Attach(HI_UNF_DISPLAY0, HI_UNF_DISPLAY1)); d->attached = 1;
	TRY(reader_display_mode(d, mode));
	/* The size of E2's OSD until reader_display_osd() knows the real one. */
	TRY(HI_UNF_DISP_SetVirtualScreen(HI_UNF_DISPLAY1, 1280, 720));
	memset(&offset, 0, sizeof(offset));
	TRY(HI_UNF_DISP_SetScreenOffset(HI_UNF_DISPLAY1, &offset));
	memset(&black, 0, sizeof(black));
	TRY(HI_UNF_DISP_SetBgColor(HI_UNF_DISPLAY1, &black));
	TRY(HI_UNF_DISP_Open(HI_UNF_DISPLAY1)); d->hd_open = 1;
	TRY(HI_UNF_DISP_Open(HI_UNF_DISPLAY0)); d->sd_open = 1;
	TRY(HI_UNF_HDMI_Init()); d->hdmi = 1;
	memset(&open, 0, sizeof(open));
	open.enDefaultMode = HI_UNF_HDMI_DEFAULT_ACTION_HDMI;
	TRY(HI_UNF_HDMI_Open(HI_UNF_HDMI_ID_0, &open)); d->hdmi_open = 1;
	return reader_display_poll(d);
}

void reader_display_close(struct reader_display *d)
{
	if (d->fb >= 0) close(d->fb);
	if (d->hdmi_started) CLEAN(HI_UNF_HDMI_Stop(HI_UNF_HDMI_ID_0));
	if (d->hdmi_open) CLEAN(HI_UNF_HDMI_Close(HI_UNF_HDMI_ID_0));
	if (d->hdmi) CLEAN(HI_UNF_HDMI_DeInit());
	if (d->sd_open) CLEAN(HI_UNF_DISP_Close(HI_UNF_DISPLAY0));
	if (d->hd_open) CLEAN(HI_UNF_DISP_Close(HI_UNF_DISPLAY1));
	if (d->attached) CLEAN(HI_UNF_DISP_Detach(HI_UNF_DISPLAY0, HI_UNF_DISPLAY1));
	if (d->intf) CLEAN(HI_UNF_DISP_DetachIntf(HI_UNF_DISPLAY1, &d->interface, 1));
	if (d->disp) CLEAN(HI_UNF_DISP_DeInit());
	if (d->sys) CLEAN(HI_SYS_DeInit());
	memset(d, 0, sizeof(*d));
}
