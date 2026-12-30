/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "hifb.h"
#include "hi_unf_hdmi.h"
#include "hi_unf_pq.h"
#include "hi_unf_vo.h"
#include "ha-bitstream.h"
#include "ha-pcm.h"
#include "sdk_btaudio.h"
#include "sdk_settings.h"
#include "sdk_volume.h"

#define BIT64(n) (UINT64_C(1) << (n))
#define CHECK(call) do { int error = (call); if (error) return error; } while (0)
static HI_UNF_AVPLAY_STOP_MODE_E stop_mode = HI_UNF_AVPLAY_STOP_MODE_BLACK;
static unsigned zap_mode;
static struct hidvb_settings wanted;
HI_UNF_AVPLAY_STOP_MODE_E reader_settings_stop_mode(void) { return stop_mode; }
unsigned reader_settings_zap_mode(void) { return zap_mode; }

/* OEM has these as stored preferences or explicit no-ops. They must not be
 * presented as hardware acknowledgements. */
static int stored_only(unsigned field)
{
	return field == HSET_WSS || field == HSET_AVS_INPUT || field == HSET_AVS_COLOR ||
		field == HSET_AUDIO_SOURCE || field == HSET_POLICY2 || field == HSET_MODE24 ||
		field == HSET_MODE50 || field == HSET_MODE60 || field == HSET_PEP_APPLY;
}

static int session_setting(unsigned field)
{
	return field <= HSET_VOLUME || field == HSET_POLICY || field == HSET_ZAP;
}
static int display_setting(unsigned field)
{
	return field == HSET_ASPECT || field == HSET_COLORSPACE || field == HSET_COLORIMETRY ||
		field == HSET_HDR || field == HSET_HDMI_OUTPUT || field == HSET_EDID_BYPASS || field == HSET_FB_APPLY;
}

void reader_settings_init(struct reader_settings *s)
{
	memset(s, 0, sizeof(*s));
	s->fb = -1;
}

/* HSET_AC3PLUS, HSET_DTSHD: 0 = only the core, 1 = what the receiver lists in its EDID, 2 = always.
 * Enigma2 bypasses the check of the EDID by default, that is meant for the picture. */
static int receiver_has(unsigned field, HI_UNF_EDID_AUDIO_FORMAT_CODE_E format)
{
	HI_UNF_EDID_BASE_INFO_S sink;
	unsigned i;
	if (wanted.value[field] != 1) return wanted.value[field] == 2;
	memset(&sink, 0, sizeof(sink));
	if (HI_UNF_HDMI_GetSinkCapability(HI_UNF_HDMI_ID_0, &sink)) return 0;
	for (i = 0; i < sink.u32AudioInfoNum && i < HI_UNF_EDID_MAX_AUDIO_CAP_COUNT; i++)
		if (sink.stAudioInfo[i].enAudFmtCode == format) return 1;
	return 0;
}

/* PCM with more than two channels. All receivers know stereo, the rest is in the EDID. */
static int receiver_surround(void)
{
	HI_UNF_EDID_BASE_INFO_S sink;
	unsigned i;
	if (!wanted.value[HSET_MULTICHANNEL]) return 0;
	memset(&sink, 0, sizeof(sink));
	if (HI_UNF_HDMI_GetSinkCapability(HI_UNF_HDMI_ID_0, &sink)) return 0;
	for (i = 0; i < sink.u32AudioInfoNum && i < HI_UNF_EDID_MAX_AUDIO_CAP_COUNT; i++)
		if (sink.stAudioInfo[i].enAudFmtCode == HI_UNF_EDID_AUDIO_FORMAT_CODE_PCM && sink.stAudioInfo[i].u8AudChannel > 2) return 1;
	return 0;
}

unsigned reader_settings_bitstream(HI_U32 type)
{
	unsigned hd = 0, pcm;
	/* the sound for Bluetooth comes from the mixer, a bitstream goes past it */
	if (wanted.value[HSET_BTAUDIO]) return 0;
	pcm = receiver_surround() ? HA_BITSTREAM_PCM : 0;
	switch (type) {
	case HA_AUDIO_ID_CUSTOM_0:
		if (!wanted.value[HSET_AC3]) return 0;
		hd = receiver_has(HSET_AC3PLUS, HI_UNF_EDID_AUDIO_FORMAT_CODE_DDP);
		break;
	case HA_AUDIO_ID_READER_TRUEHD:
		if (!wanted.value[HSET_AC3]) return 0;
		hd = receiver_has(HSET_AC3PLUS, HI_UNF_EDID_AUDIO_FORMAT_CODE_MAT);
		break;
	case HA_AUDIO_ID_CUSTOM_1:
		if (!wanted.value[HSET_DTS]) return 0;
		hd = receiver_has(HSET_DTSHD, HI_UNF_EDID_AUDIO_FORMAT_CODE_DTS_HD);
		break;
	case HA_AUDIO_ID_AAC:
		if (!wanted.value[HSET_AAC_TRANSCODE]) return pcm;
		break;
	case HA_AUDIO_ID_READER_PCM:
		return pcm;
	default:
		return 0;
	}
	/* S/PDIF gets AC3 or DTS in any case */
	return HA_BITSTREAM_CORE | (pcm ? pcm : hd ? HA_BITSTREAM_HD : 0);
}

void reader_settings_codec(HI_UNF_ACODEC_ATTR_S *attr, unsigned bitstream)
{
	static struct ha_bitstream_config config[8];

	bitstream &= 7;
	config[bitstream] = (struct ha_bitstream_config){ HA_BITSTREAM_MAGIC, bitstream };
	attr->stDecodeParam.enDecMode = bitstream ? HD_DEC_MODE_SIMUL : HD_DEC_MODE_RAWPCM;
	attr->stDecodeParam.pCodecPrivateData = bitstream ? &config[bitstream] : NULL;
	attr->stDecodeParam.u32CodecPrivateDataSize = bitstream ? sizeof(config[0]) : 0;
}

int reader_settings_output(unsigned bitstream)
{
	CHECK(HI_UNF_SND_SetHdmiMode(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_HDMI0,
		bitstream ? HI_UNF_SND_HDMI_MODE_RAW : HI_UNF_SND_HDMI_MODE_LPCM));
	return HI_UNF_SND_SetSpdifMode(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_SPDIF0,
		bitstream ? HI_UNF_SND_SPDIF_MODE_RAW : HI_UNF_SND_SPDIF_MODE_LPCM);
}

static int change_bitstream(struct reader_session *s, HI_UNF_ACODEC_ATTR_S *attr, unsigned bitstream)
{
	reader_settings_codec(attr, bitstream);
	CHECK(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_ADEC, attr));
	CHECK(reader_settings_output(bitstream));
	return reader_volume_set(-1, -1);
}

/* A new playback asks for the settings itself, here they change for the running one. */
static int set_bitstream(struct reader_session *s)
{
	HI_UNF_ACODEC_ATTR_S attr;
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	unsigned bitstream, was_started;
	int result;
	if (!s->created || !s->audio_open) return 0;
	CHECK(HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_ADEC, &attr));
	bitstream = reader_settings_bitstream(attr.enType);
	if (bitstream == s->bitstream) return 0;
	was_started = s->started[HIDVB_STREAM_AUDIO];
	memset(&stop, 0, sizeof(stop));
	if (was_started) CHECK(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD, &stop));
	s->started[HIDVB_STREAM_AUDIO] = 0;
	result = change_bitstream(s, &attr, bitstream);
	if (!result) s->bitstream = bitstream;
	else reader_sdk_result("bitstream rollback", change_bitstream(s, &attr, s->bitstream));
	if (was_started) {
		int started = HI_UNF_AVPLAY_Start(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD, NULL);
		if (!started) s->started[HIDVB_STREAM_AUDIO] = 1;
		else if (!result) result = started;
	}
	fprintf(stderr, "reader bitstream flags=%u result=0x%08x\n", s->bitstream, (unsigned)result);
	return result;
}

static int set_colorspace(struct reader_display *d, int value, int bypass)
{
	HI_UNF_EDID_BASE_INFO_S sink;
	int old = d->colorspace, result;
	/* Enigma2 sends all settings at its start; a restart of HDMI makes the TV dark for seconds. */
	if (value == old && d->hdmi_started) return 0;
	if (value >= 0 && !bypass) {
		memset(&sink, 0, sizeof(sink));
		CHECK(HI_UNF_HDMI_GetSinkCapability(HI_UNF_HDMI_ID_0, &sink));
		if ((value == 0 && !sink.stColorSpace.bRGB444) || (value == 1 && !sink.stColorSpace.bYCbCr422) ||
		    (value == 2 && !sink.stColorSpace.bYCbCr444) || (value == 3 && !sink.stColorSpace.bYCbCr420)) return -ENOTSUP;
	}
	if (d->hdmi_started) CHECK(HI_UNF_HDMI_Stop(HI_UNF_HDMI_ID_0));
	d->hdmi_started = 0; d->colorspace = value;
	result = reader_display_poll(d);
	if (result) { d->colorspace = old; (void)reader_display_poll(d); }
	return result;
}

/* Time in ms from the mixer to the ear: 250 to the radio, the rest is the speaker. */
#define BLUETOOTH_DELAY 400
/* AO_MAX_DELAYMS of the driver */
#define OUTPUT_DELAY_MAX 400
#define DELAY_MAX 5000

static int bluetooth_delay(void)
{
	return wanted.value[HSET_BTAUDIO] ? BLUETOOTH_DELAY - wanted.value[HSET_BTAUDIO_DELAY] / 90 : 0;
}

/* Enigma2 counts in ticks of 90 kHz, positive = the sound is late. Sound of a channel arrives just in time
 * and cannot be earlier, the picture waits instead. */
void reader_settings_sync(HI_UNF_SYNC_ATTR_S *sync, int base, int bitstream)
{
	int value = wanted.value[bitstream ? HSET_DELAY_BITSTREAM : HSET_DELAY_PCM] / 90 - bluetooth_delay();

	if (value < -DELAY_MAX) value = -DELAY_MAX;
	if (value > DELAY_MAX) value = DELAY_MAX;
	sync->s32VidPtsAdjust = base + (value < 0 ? -value : 0);
	sync->s32AudPtsAdjust = base + (value > 0 ? value : 0);
}

static int set_delay(struct reader_session *s)
{
	HI_UNF_SYNC_ATTR_S sync;
	int output = bluetooth_delay();

	/* HDMI and S/PDIF stay with the picture */
	if (output < 0) output = 0;
	if (output > OUTPUT_DELAY_MAX) output = OUTPUT_DELAY_MAX;
	CHECK(HI_UNF_SND_SetDelayCompensationMs(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_HDMI0, output));
	CHECK(HI_UNF_SND_SetDelayCompensationMs(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_SPDIF0, output));
	/* a new playback asks for the values itself */
	if (!s->created) return 0;
	CHECK(HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync));
	reader_settings_sync(&sync, sync.s32VidPtsAdjust < sync.s32AudPtsAdjust ? sync.s32VidPtsAdjust : sync.s32AudPtsAdjust,
		s->bitstream != 0);
	return HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync);
}

static int apply_setting(struct reader_settings *s, struct reader_display *d,
	struct reader_session *sessions, unsigned count, const struct hidvb_settings *request, unsigned field)
{
	struct reader_session *primary = &sessions[0];
	int value = request->value[field];
	HI_UNF_DISP_ASPECT_RATIO_S aspect;
	HI_UNF_HDMI_INFOFRAME_S frame;
	HI_UNF_EDID_BASE_INFO_S sink;
	HI_UNF_PQ_COLOR_ENHANCE_S enhance;
	HI_UNF_DISP_OFFSET_S offset;
	HIFB_ALPHA_S alpha;
	(void)count;
	static const HI_UNF_VO_ASPECT_CVRS_E policy[] = {
		HI_UNF_VO_ASPECT_CVRS_IGNORE, HI_UNF_VO_ASPECT_CVRS_IGNORE,
		HI_UNF_VO_ASPECT_CVRS_LETTERBOX, HI_UNF_VO_ASPECT_CVRS_PAN_SCAN,
		HI_UNF_VO_ASPECT_CVRS_HORIZONTAL_FULL
	};
	if (stored_only(field)) return 0;
	switch (field) {
	case HSET_AC3: case HSET_DTS: case HSET_AC3PLUS: case HSET_DTSHD: case HSET_AAC_TRANSCODE:
	case HSET_MULTICHANNEL:
		CHECK(set_bitstream(primary));
		return set_delay(primary);
	case HSET_BTAUDIO:
		CHECK(reader_btaudio_set(value));
		CHECK(set_bitstream(primary));
		return set_delay(primary);
	case HSET_DELAY_PCM: case HSET_DELAY_BITSTREAM: case HSET_BTAUDIO_DELAY:
		return set_delay(primary);
	case HSET_AVL:
		if (!primary->track_created) return -EAGAIN;
		{
			/* without support in the driver it is always off */
			int result = HI_UNF_SND_SetTrackSmartVolume(primary->track, value ? HI_TRUE : HI_FALSE);
			return value ? result : 0;
		}
	case HSET_MUTE: return reader_volume_set(-1, value);
	case HSET_VOLUME: return reader_volume_set(value, -1);
	case HSET_ASPECT:
		memset(&aspect, 0, sizeof(aspect)); aspect.enDispAspectRatio = (HI_UNF_DISP_ASPECT_RATIO_E)value;
		CHECK(HI_UNF_DISP_SetAspectRatio(HI_UNF_DISPLAY1, &aspect));
		return HI_UNF_DISP_SetAspectRatio(HI_UNF_DISPLAY0, &aspect);
	case HSET_POLICY:
		if (!primary->window_created) return -EAGAIN;
		primary->aspect = policy[value];
		return reader_session_geometry(primary);
	case HSET_COLORSPACE: return set_colorspace(d, value, request->value[HSET_EDID_BYPASS]);
	case HSET_EDID_BYPASS:
		return set_colorspace(d, request->value[HSET_COLORSPACE], value);
	case HSET_COLORIMETRY:
		memset(&frame, 0, sizeof(frame));
		CHECK(HI_UNF_HDMI_GetInfoFrame(HI_UNF_HDMI_ID_0, HI_INFOFRAME_TYPE_AVI, &frame));
		frame.unInforUnit.stAVIInfoFrame.enColorimetry = (HI_UNF_HDMI_COLORSPACE_E)value;
		return HI_UNF_HDMI_SetInfoFrame(HI_UNF_HDMI_ID_0, &frame);
	case HSET_HDR:
	if (!READER_HDR_ABI_SF8008) {
		int old = d->hdr, result;
		d->hdr = value;
		result = reader_display_hdr(d);
		if (result) { d->hdr = old; (void)reader_display_hdr(d); }
		return result;
	} else {
		static const unsigned oem_hdr[] = {0, 1, 3, 4, 5};
		HI_UNF_DISP_HDR_TYPE_E actual;
		unsigned sdk_value = oem_hdr[value];
		memset(&sink, 0, sizeof(sink));
		CHECK(HI_UNF_HDMI_GetSinkCapability(HI_UNF_HDMI_ID_0, &sink));
		CHECK(HI_UNF_DISP_SetSinkCapability(HI_UNF_DISPLAY1, &sink));
		CHECK(HI_UNF_DISP_SetHDRType(HI_UNF_DISPLAY1, (HI_UNF_DISP_HDR_TYPE_E)sdk_value));
		CHECK(HI_UNF_DISP_GetHDRType(HI_UNF_DISPLAY1, &actual));
		return (unsigned)actual == sdk_value ? 0 : -EIO;
	}
	case HSET_HDMI_OUTPUT:
		if (!value) {
			if (d->hdmi_started) CHECK(HI_UNF_HDMI_Stop(HI_UNF_HDMI_ID_0));
			d->hdmi_started = 0; d->output_enabled = 0; return 0;
		}
		d->output_enabled = 1;
		return reader_display_poll(d);
	case HSET_ALPHA:
		if (s->fb < 0) { s->fb = open("/dev/fb0", O_RDWR | O_CLOEXEC); if (s->fb < 0) return -errno; }
		memset(&alpha, 0, sizeof(alpha)); alpha.bAlphaEnable = HI_TRUE; alpha.bAlphaChannel = HI_TRUE;
		alpha.u8Alpha0 = alpha.u8Alpha1 = 255; alpha.u8GlobalAlpha = value;
		return ioctl(s->fb, FBIOPUT_ALPHA_HIFB, &alpha) ? -errno : 0;
	case HSET_FB_APPLY:
		memset(&offset, 0, sizeof(offset));
		offset.u32Left = request->value[HSET_FB_LEFT]; offset.u32Top = request->value[HSET_FB_TOP];
		offset.u32Right = 720 - request->value[HSET_FB_LEFT] - request->value[HSET_FB_WIDTH];
		offset.u32Bottom = 576 - request->value[HSET_FB_TOP] - request->value[HSET_FB_HEIGHT];
		if (offset.u32Left > 200 || offset.u32Top > 200 || offset.u32Right > 200 || offset.u32Bottom > 200) return -ERANGE;
		CHECK(HI_UNF_DISP_SetScreenOffset(HI_UNF_DISPLAY1, &offset));
		return HI_UNF_DISP_SetScreenOffset(HI_UNF_DISPLAY0, &offset);
	case HSET_ZAP:
		/* Session owns the persistent window; release waits for new decoded frames. */
		zap_mode = value;
		stop_mode = (value == 1 || value == 3) ? HI_UNF_AVPLAY_STOP_MODE_STILL : HI_UNF_AVPLAY_STOP_MODE_BLACK;
		return 0;
	case HSET_BRIGHTNESS: return HI_UNF_DISP_SetBrightness(HI_UNF_DISPLAY1, ((unsigned)value >> 8) * 100 / 255);
	case HSET_CONTRAST: return HI_UNF_DISP_SetContrast(HI_UNF_DISPLAY1, ((unsigned)value >> 8) * 100 / 255);
	case HSET_HUE: return HI_UNF_DISP_SetHuePlus(HI_UNF_DISPLAY1, ((unsigned)value >> 8) * 100 / 255);
	case HSET_SATURATION: return HI_UNF_DISP_SetSaturation(HI_UNF_DISPLAY1, ((unsigned)value >> 8) * 100 / 255);
	default: break;
	}
	if (!s->pq) { CHECK(HI_UNF_PQ_Init()); s->pq = 1; }
	switch (field) {
	case HSET_SHARPNESS: return HI_UNF_PQ_SetSharpness(HI_UNF_DISPLAY1, (((unsigned)value >> 8) * 100) >> 8);
	case HSET_NR: return HI_UNF_PQ_SetNR(HI_UNF_DISPLAY1, value * 20);
	case HSET_DNR: return HI_UNF_PQ_SetDNR(HI_UNF_DISPLAY1, value * 20);
	case HSET_DYNAMIC_CONTRAST: return HI_UNF_PQ_SetDynamicContrast(value * 100 / 255);
	case HSET_FLESH:
		memset(&enhance, 0, sizeof(enhance)); enhance.enColorEnhanceType = HI_UNF_PQ_COLOR_ENHANCE_FLESHTONE;
		enhance.unColorGain.enFleshtone = (HI_UNF_PQ_FLESHTONE_E)value;
		return HI_UNF_PQ_SetColorEnhanceParam(enhance);
	default: return -ENOTSUP;
	}
}

int reader_settings_poll(struct reader_settings *s, int fd, struct reader_display *display,
	struct reader_session *sessions, unsigned count)
{
	struct hidvb_settings request;
	unsigned i, changed = 0, display_changed = 0, report_changed = 0;
	HI_U32 length = HIDVB_SETTINGS_EDID_MAX;
	int result;
	if (!count || count > HIDVB_DECODER_COUNT) return -EINVAL;
	if (ioctl(fd, HIDVB_GET_SETTINGS, &request)) return -errno;
	if (request.version != HIDVB_SETTINGS_VERSION || request.size != sizeof(request)) return -EPROTO;
	wanted = request;
	for (i = 0; i < count; i++) {
		/* A PiP/encoder lifecycle must never stop the primary audio track. */
		if (!i && (s->avplay[i] != sessions[i].avplay || s->window[i] != sessions[i].window || s->track[i] != sessions[i].track ||
		    s->epoch[i] != sessions[i].state.stream[HIDVB_STREAM_AUDIO].epoch ||
		    s->video_epoch[i] != sessions[i].state.stream[HIDVB_STREAM_VIDEO].epoch)) changed = 1;
		s->avplay[i] = sessions[i].avplay; s->window[i] = sessions[i].window; s->track[i] = sessions[i].track;
		s->epoch[i] = sessions[i].state.stream[HIDVB_STREAM_AUDIO].epoch;
		s->video_epoch[i] = sessions[i].state.stream[HIDVB_STREAM_VIDEO].epoch;
	}
	if (display->connected != s->connected) {
		display_changed = 1; report_changed = 1; s->connected = display->connected;
		s->report.edid_length = 0;
	}
	if (display->connected && !s->report.edid_length &&
	    !HI_UNF_HDMI_Force_GetEDID(HI_UNF_HDMI_ID_0, s->report.edid, &length) &&
	    length && length <= HIDVB_SETTINGS_EDID_MAX) {
		s->report.edid_length = length;
		report_changed = 1;
	}
	if (s->mode != display->current_mode) { display_changed = 1; s->mode = display->current_mode; }
	for (i = 0; i < HSET_COUNT; i++) if (request.active & BIT64(i)) {
		if (!(changed && session_setting(i)) && !(display_changed && display_setting(i)) &&
		    s->previous.revision[i] == request.revision[i] && s->report.result[i] != -EAGAIN &&
		    (s->report.completed & BIT64(i))) continue;
		result = apply_setting(s, display, sessions, count, &request, i);
		if (result != -EAGAIN || s->report.result[i] != result)
			fprintf(stderr, "reader setting field=%u revision=%u value=%d result=0x%08x kind=%s\n",
				i, request.revision[i], request.value[i], (unsigned)result, stored_only(i) ? "stored" : "hardware");
		s->report.result[i] = result; s->report.completed |= BIT64(i); report_changed = 1;
		s->report.hardware &= ~BIT64(i);
		if (!result && !stored_only(i) && i != HSET_ZAP) s->report.hardware |= BIT64(i);
	}
	/* another receiver may know other formats */
	if (display_changed) reader_sdk_result("bitstream", set_bitstream(&sessions[0]));
	s->previous = request;
	if (!report_changed && s->report.generation == request.generation) return 0;
	s->report.version = HIDVB_SETTINGS_VERSION; s->report.size = sizeof(s->report); s->report.generation = request.generation;
	if (ioctl(fd, HIDVB_REPORT_SETTINGS, &s->report)) return errno == ESTALE ? 0 : -errno;
	return 0;
}

void reader_settings_close(struct reader_settings *s)
{
	reader_btaudio_set(0);
	if (s->fb >= 0) close(s->fb);
	if (s->pq) (void)reader_sdk_result("PQ_DeInit", HI_UNF_PQ_DeInit());
	memset(s, 0, sizeof(*s)); s->fb = -1;
}
