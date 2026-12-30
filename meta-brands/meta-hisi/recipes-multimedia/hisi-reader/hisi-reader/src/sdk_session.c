/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include "hi_error_mpi.h"
#include "hi_unf_demux.h"
#include "hi_unf_vo.h"
#include "HA.AUDIO.MP2.decode.h"
#include "HA.AUDIO.AAC.decode.h"
#include "sdk_display.h"
#include "sdk_session.h"
#include "sdk_encoder.h"
#include "sdk_volume.h"
#include "sdk_settings.h"
#include "frame-snapshot.h"
#include "session-contract.h"
#include "vc1.h"
#define TRY(call) do { int result = reader_sdk_result(#call, (call)); if (result) return result; } while (0)
#include "chroma.h"
#include "ha-pcm.h"
#define CLEAN(call) (void)reader_sdk_result(#call, (call))

static unsigned channel(unsigned stream)
{
	return stream == HIDVB_STREAM_VIDEO ? HI_UNF_AVPLAY_MEDIA_CHAN_VID : HI_UNF_AVPLAY_MEDIA_CHAN_AUD;
}

static unsigned linear_volume(unsigned attenuation)
{
	/* OEM reader_audio_set_mixer: 0..63 attenuation -> 100..0 percent. */
	return attenuation >= 63 ? 0 : (6300U - 100U * attenuation) / 63U;
}

static HI_UNF_TRACK_MODE_E audio_channel(unsigned selection)
{
	/* Original reader .rodata 0x725ec: {2,3,1,4} for Linux DVB 1..4. */
	switch (selection) {
	case 1: return HI_UNF_TRACK_MODE_DOUBLE_LEFT;
	case 2: return HI_UNF_TRACK_MODE_DOUBLE_RIGHT;
	case 3: return HI_UNF_TRACK_MODE_DOUBLE_MONO;
	case 4: return HI_UNF_TRACK_MODE_EXCHANGE;
	default: return HI_UNF_TRACK_MODE_STEREO;
	}
}

static int active(const struct hidvb_stream_state *s)
{
	return s->play_state != HIDVB_PLAY_STOPPED &&
		(s->source == HIDVB_SOURCE_MEMORY || (s->pid < HIDVB_PID_NONE && s->demux_id != HIDVB_DEMUX_NONE));
}

static int encoder_session(const struct reader_session *s)
{
	return s->encoder;
}

/* Quad PiP takes the decoders of the encoders for its windows. */
static unsigned wants_encoder(const struct hidvb_decoder_state *state)
{
	return (state->decoder == 2 || state->decoder == 3) && !state->window_enabled;
}

static int destroy_playback(struct reader_session *s, unsigned preserve_window)
{
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	preserve_window = preserve_window && !s->decoder && s->window_created && !s->window_virtual && s->state.window_enabled;
	memset(&stop, 0, sizeof(stop));
	stop.enMode = preserve_window ? reader_settings_stop_mode() : HI_UNF_AVPLAY_STOP_MODE_BLACK;
	if (preserve_window && !s->window_frozen) {
		/* SDK WIN_SetSdrSource(INVALID) preserves the displayed frame only for
		 * an ENABLED window (DEATTACHMODE_LAST); do not disable before detach. */
		TRY(HI_UNF_VO_FreezeWindow(s->window, HI_TRUE,
			stop.enMode == HI_UNF_AVPLAY_STOP_MODE_STILL ? HI_UNF_WINDOW_FREEZE_MODE_LAST : HI_UNF_WINDOW_FREEZE_MODE_BLACK));
		s->window_frozen = 1;
		s->window_error = 0;
	}
	if (s->created) {
		if (s->started[0]) CLEAN(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, &stop));
		if (s->started[1]) CLEAN(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD, &stop));
	}
	if (s->window_created && !preserve_window) CLEAN(HI_UNF_VO_SetWindowEnable(s->window, HI_FALSE));
	if (s->window_attached) {
		TRY(HI_UNF_VO_DetachWindow(s->window, s->avplay));
		s->window_attached = 0;
	}
	if (s->track_attached) CLEAN(HI_UNF_SND_Detach(s->track, s->avplay));
	reader_encoder_detach(s);
	if (s->track_created) CLEAN(HI_UNF_SND_DestroyTrack(s->track));
	if (s->window_created && !preserve_window) {
		CLEAN(HI_UNF_VO_DestroyWindow(s->window)); s->window_created = s->window_frozen = s->window_virtual = 0;
	}
	if (s->video_open) CLEAN(HI_UNF_AVPLAY_ChnClose(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID));
	if (s->audio_open) CLEAN(HI_UNF_AVPLAY_ChnClose(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD));
	if (s->created) CLEAN(HI_UNF_AVPLAY_Destroy(s->avplay));
	s->created = s->track_created = s->window_attached = s->track_attached = 0;
	s->track_virtual = 0;
	s->video_open = s->audio_open = s->started[0] = s->started[1] = s->paused = 0;
	s->audio_error = 0;
	return 0;
}

static struct reader_session runtime;
int reader_runtime_init(void)
{
	struct reader_session *s = &runtime;
	HI_UNF_SND_ATTR_S attr;
	static const char *const codecs[] = {
		"libHA.AUDIO.FFMPEG_MPEG.decode.so", "libHA.AUDIO.FFMPEG_AAC.decode.so",
		"libHA.AUDIO.FFMPEG_EAC3.decode.so", "libHA.AUDIO.FFMPEG_DTS.decode.so",
		"libHA.AUDIO.FFMPEG_TRUEHD.decode.so", "libHA.AUDIO.FFMPEG_PCM.decode.so"
	};
	size_t i;
	memset(s, 0, sizeof(*s));
	TRY(HI_UNF_VO_Init(HI_UNF_VO_DEV_MODE_NORMAL)); s->vo = 1;
	TRY(HI_UNF_SND_Init()); s->snd = 1;
	TRY(HI_UNF_SND_GetDefaultOpenAttr(HI_UNF_SND_0, &attr));
	TRY(HI_UNF_SND_Open(HI_UNF_SND_0, &attr)); s->snd_open = 1;
	TRY(reader_volume_init());
	TRY(HI_UNF_DMX_Init()); s->dmx_init = 1;
	for (i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++)
		reader_sdk_result(codecs[i], HI_UNF_AVPLAY_RegisterAcodecLib(codecs[i]));
	TRY(HI_UNF_AVPLAY_Init()); s->av_init = 1;
	/* optional: without it only the formats of the hardware can be played */
	reader_sdk_result("video decoders of FFmpeg", HI_UNF_AVPLAY_RegisterVcodecLib("libHV.VIDEO.FFMPEG.decode.so"));
	return 0;
}

void reader_runtime_close(void)
{
	struct reader_session *s = &runtime;
	if (s->av_init) CLEAN(HI_UNF_AVPLAY_DeInit());
	if (s->dmx_init) CLEAN(HI_UNF_DMX_DeInit());
	if (s->snd_open) CLEAN(HI_UNF_SND_Close(HI_UNF_SND_0));
	if (s->snd) CLEAN(HI_UNF_SND_DeInit());
	if (s->vo) CLEAN(HI_UNF_VO_DeInit());
	memset(s, 0, sizeof(*s));
}

int reader_session_init(struct reader_session *s, unsigned decoder)
{
	if (decoder >= HIDVB_DECODER_COUNT) return -EINVAL;
	memset(s, 0, sizeof(*s)); s->decoder = decoder; return 0;
}
void reader_session_close(struct reader_session *s)
{
	CLEAN(destroy_playback(s, 0));
	free(s->codec_data); s->codec_data = NULL; s->codec_data_length = s->vc1_header_length = 0;
}
int reader_session_codec_data(struct reader_session *s, unsigned codec,
	unsigned generation, const unsigned char *data, size_t length)
{
	unsigned char header[24] = {0}, *copy = NULL;
	size_t header_length = 0;
	if (length > HIDVB_CODEC_DATA_MAX || (length && !data)) return -EINVAL;
	if (length) {
		if (codec == 5) { int result = reader_vc1_sm_header(data, length, header, &header_length); if (result) return result; }
		else if (codec == READER_CODEC_SOFTWARE) { if (length < READER_SOFTWARE_HEADER || data[15]) return -EINVAL; }
		else if (codec != 3 || length < 8) return -EINVAL;
		copy = malloc(length); if (!copy) return -ENOMEM; memcpy(copy, data, length);
	}
	free(s->codec_data); s->codec_data = copy; s->codec_data_length = length;
	s->codec_data_generation = generation; s->codec_data_pending = !!length;
	memcpy(s->vc1_header, header, sizeof(header)); s->vc1_header_length = header_length;
	return 0;
}
int reader_session_get_avplay(const struct reader_session *s, HI_HANDLE *handle)
{
	if (!s || !handle || !s->created || !s->video_open) return -ENODEV;
	*handle = s->avplay; return 0;
}
int reader_session_fetch_codec_data(struct reader_session *s, int fd,
	const struct hidvb_decoder_state *state)
{
	struct hidvb_codec_data_chunk chunk;
	unsigned char *data = NULL;
	size_t total = 0, offset = 0;
	int result;
	unsigned generation = state->stream[0].codec_data_generation;
	if (generation == s->codec_data_generation) return 0;
	do {
		memset(&chunk, 0, sizeof(chunk)); chunk.version = HIDVB_ABI_VERSION; chunk.size = sizeof(chunk);
		chunk.decoder = s->decoder; chunk.generation = generation; chunk.offset = offset;
		if (ioctl(fd, HIDVB_READER_GET_CODEC_DATA, &chunk) < 0) { result = -errno; goto done; }
		if (chunk.total > HIDVB_CODEC_DATA_MAX || chunk.total < offset || chunk.length > HIDVB_CODEC_DATA_CHUNK ||
		    chunk.version != HIDVB_ABI_VERSION || chunk.size != sizeof(chunk) || chunk.decoder != s->decoder ||
		    chunk.offset != offset || chunk.generation != generation || chunk.length > chunk.total - offset ||
		    (offset && chunk.total != total) || (chunk.total > offset && !chunk.length)) { result = -EPROTO; goto done; }
		if (!offset) {
			total = chunk.total;
			if (total) { data = malloc(total); if (!data) { result = -ENOMEM; goto done; } }
		}
		if (chunk.length) memcpy(data + offset, chunk.data, chunk.length);
		offset += chunk.length;
	} while (offset < total);
	result = reader_session_codec_data(s, state->stream[0].codec, generation, data, total);
done:
	free(data); return result;
}
int reader_session_geometry(struct reader_session *s)
{
	HI_UNF_WINDOW_ATTR_S attr;
	HI_U32 width, height;
	struct hidvb_rect pixels = {0};
	const struct hidvb_rect *rect = &s->state.window;
	if (!s->window_created || s->window_virtual) return 0;
	TRY(HI_UNF_VO_GetWindowAttr(s->window, &attr));
	TRY(HI_UNF_DISP_GetVirtualScreen(HI_UNF_DISPLAY1, &width, &height));
	TRY(reader_window_pixels(rect, width, height, &pixels));
	/* GetWindowAttr gives the values of the last picture shown, not the last ones set: write all that we own. */
	attr.stWinAspectAttr.enAspectCvrs = (HI_UNF_VO_ASPECT_CVRS_E)s->aspect;
	attr.stOutputRect.s32X = pixels.left; attr.stOutputRect.s32Y = pixels.top;
	attr.stOutputRect.s32Width = pixels.width; attr.stOutputRect.s32Height = pixels.height;
	TRY(HI_UNF_VO_SetWindowAttr(s->window, &attr));
	TRY(HI_UNF_VO_SetWindowZorder(s->window, s->state.window_zorder ? HI_LAYER_ZORDER_MOVETOP : HI_LAYER_ZORDER_MOVEBOTTOM));
	/* The SDK refuses a window that covers too many others. It gets another try when one of them changes. */
	s->window_refused = 1;
	TRY(HI_UNF_VO_SetWindowEnable(s->window, s->state.window_enabled ? HI_TRUE : HI_FALSE));
	s->window_refused = 0;
	return 0;
}

/* stream types of Enigma2 with a decoder in FFmpeg */
static const struct { unsigned codec; const char *name; unsigned parse; } software_codecs[] = {
	{0, "mpeg2video", 1}, {1, "h264", 1}, {7, "hevc", 1},
};

static int software_codec(struct reader_session *s, unsigned codec)
{
	HI_UNF_VCODEC_ATTR_S attr;
	unsigned generation = s->software.generation + 1;
	size_t i;
	memset(&s->software, 0, sizeof(s->software)); s->software.generation = generation; s->software.speed = 1000;
	if (codec == READER_CODEC_SOFTWARE) {
		const unsigned char *d = s->codec_data;
		if (!d) return -ENODATA;
		memcpy(s->software.name, d, sizeof(s->software.name) - 1);
		s->software.width = (unsigned)d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19];
		s->software.height = (unsigned)d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23];
		s->software.rate = (unsigned)d[24] << 24 | d[25] << 16 | d[26] << 8 | d[27];
		if (s->software.width > 16384 || s->software.height > 16384) return -EINVAL;
		s->software.extradata = d + READER_SOFTWARE_HEADER;
		s->software.extradata_length = s->codec_data_length - READER_SOFTWARE_HEADER;
	} else {
		for (i = 0; i < sizeof(software_codecs) / sizeof(software_codecs[0]) && software_codecs[i].codec != codec; i++) ;
		if (i == sizeof(software_codecs) / sizeof(software_codecs[0])) return -ENOTSUP;
		snprintf(s->software.name, sizeof(s->software.name), "%s", software_codecs[i].name);
		s->software.parse = software_codecs[i].parse;
	}
	TRY(HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_VDEC, &attr));
	attr.enType = HI_UNF_VCODEC_TYPE_INDEO5; attr.pCodecContext = &s->software;
	attr.enMode = HI_UNF_VCODEC_MODE_NORMAL; attr.u32ErrCover = 100; attr.u32Priority = 3;
	TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_VDEC, &attr));
	s->software_active = 1;
	return 0;
}

static struct reader_session *event_session[HIDVB_DECODER_COUNT];

static int play_speed(struct reader_session *s, int signed_speed)
{
	HI_UNF_AVPLAY_TPLAY_OPT_S trick;
	unsigned speed = signed_speed < 0 ? -signed_speed : signed_speed;
	memset(&trick, 0, sizeof(trick));
	trick.enTplayDirect = signed_speed < 0 ? HI_UNF_AVPLAY_TPLAY_DIRECT_BACKWARD : HI_UNF_AVPLAY_TPLAY_DIRECT_FORWARD;
	trick.u32SpeedInteger = speed / 1000; trick.u32SpeedDecimal = speed % 1000;
	/* FFmpeg decides on its own what it leaves out, it gets the speed together with the mode */
	s->software.speed = (int)speed;
	TRY(HI_UNF_AVPLAY_SetDecodeMode(s->avplay, speed > 1000 && !s->software_active ? HI_UNF_VCODEC_MODE_I : HI_UNF_VCODEC_MODE_NORMAL));
	if (signed_speed != 1000) TRY(HI_UNF_AVPLAY_Tplay(s->avplay, &trick));
	else TRY(HI_UNF_AVPLAY_Resume(s->avplay, NULL));
	return 0;
}

/* The headers tell that the hardware cannot decode this stream. */
static int change_to_software(struct reader_session *s)
{
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	memset(&stop, 0, sizeof(stop)); stop.enMode = HI_UNF_AVPLAY_STOP_MODE_BLACK;
	TRY(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, &stop)); s->started[0] = 0;
	TRY(software_codec(s, s->state.stream[0].codec));
	TRY(HI_UNF_AVPLAY_Start(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, NULL)); s->started[0] = 1;
	fprintf(stderr, "reader video format without hardware decoder: FFmpeg %s\n", s->software.name);
	/* the stop has set the speed back */
	if (s->state.speed != 1000 && !s->paused) TRY(play_speed(s, s->state.speed));
	return 0;
}

static int video_codec(HI_HANDLE avplay, unsigned codec);

static int back_to_hardware(struct reader_session *s)
{
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	memset(&stop, 0, sizeof(stop)); stop.enMode = HI_UNF_AVPLAY_STOP_MODE_BLACK;
	TRY(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, &stop)); s->started[0] = 0;
	TRY(video_codec(s->avplay, s->state.stream[0].codec)); s->software_active = 0;
	TRY(HI_UNF_AVPLAY_Start(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, NULL)); s->started[0] = 1;
	fprintf(stderr, "reader video format is fine for the hardware, the stream is damaged\n");
	return 0;
}

static HI_S32 video_unsupported(HI_HANDLE avplay, HI_UNF_AVPLAY_EVENT_E event, HI_U32 value)
{
	unsigned i;
	(void)event; (void)value;
	for (i = 0; i < HIDVB_DECODER_COUNT; i++) if (event_session[i] && event_session[i]->avplay == avplay) event_session[i]->unsupported = 1;
	return HI_SUCCESS;
}

/* Live TV goes from the demultiplexer straight to the decoder, nobody here sees the headers. The driver tells if it
 * finds a format that the hardware cannot decode. A damaged header may look like that as well, so the first picture
 * of FFmpeg decides. */
static int check_hardware(struct reader_session *s)
{
	unsigned codec = s->state.stream[0].codec;
	if (s->memory || s->chroma_known || !s->started[0] || s->paused || s->state.speed != 1000 ||
	    (codec != 0 && codec != 1 && codec != 7)) return 0;
	if (s->software_active) {
		if (!s->software.format) return 0;
		s->chroma_known = 1;
		return s->software.format == 1 ? back_to_hardware(s) : 0;
	}
	return s->unsupported && !s->decoder ? change_to_software(s) : 0;
}

static int video_codec(HI_HANDLE avplay, unsigned codec)
{
	HI_UNF_VCODEC_ATTR_S attr;
	TRY(HI_UNF_AVPLAY_GetAttr(avplay, HI_UNF_AVPLAY_ATTR_ID_VDEC, &attr));
	switch (codec) {
	case 0: case 6: attr.enType = HI_UNF_VCODEC_TYPE_MPEG2; break;
	case 1: attr.enType = HI_UNF_VCODEC_TYPE_H264; break;
	case 2: attr.enType = HI_UNF_VCODEC_TYPE_H263; break;
	case 3: case 5:
		attr.enType = HI_UNF_VCODEC_TYPE_VC1;
		attr.unExtAttr.stVC1Attr.bAdvancedProfile = codec == 3 ? HI_TRUE : HI_FALSE;
		attr.unExtAttr.stVC1Attr.u32CodecVersion = codec == 3 ? 8 : 5;
		break;
	case 4: case 10: case 14: case 15: /* MPEG-4 part 2, XviD, DivX 4, DivX 5 */
		attr.enType = HI_UNF_VCODEC_TYPE_MPEG4; break;
	case 7: attr.enType = HI_UNF_VCODEC_TYPE_HEVC; break;
	case 8: attr.enType = HI_UNF_VCODEC_TYPE_VP8; break;
	case 9: attr.enType = HI_UNF_VCODEC_TYPE_VP9; break;
	case 16: attr.enType = HI_UNF_VCODEC_TYPE_AVS; break;
	case 18: /* VP6 of Flash files; the SDK turns the picture upside down without bReversed */
		attr.enType = HI_UNF_VCODEC_TYPE_VP6F;
		memset(&attr.unExtAttr.stVP6Attr, 0, sizeof(attr.unExtAttr.stVP6Attr));
		attr.unExtAttr.stVP6Attr.bReversed = HI_TRUE;
		break;
	default: return -ENOTSUP;
	}
	attr.enMode = HI_UNF_VCODEC_MODE_NORMAL; attr.u32ErrCover = 100; attr.u32Priority = 3;
	TRY(HI_UNF_AVPLAY_SetAttr(avplay, HI_UNF_AVPLAY_ATTR_ID_VDEC, &attr));
	return 0;
}

static int audio_codec(struct reader_session *s, const struct hidvb_stream_state *stream)
{
	HI_UNF_ACODEC_ATTR_S attr;
	unsigned codec = stream->codec;
	fprintf(stderr, "reader audio codec=%u flags=0x%x\n", codec, stream->flags);
	/* SET_STREAMTYPE is MPEG system stream_type; BYPASS is the E2 sink ABI. */
	if (!(stream->flags & HIDVB_STREAM_CODEC_BYPASS)) {
		switch (codec) {
		case 3: case 4: codec = 1; break;
		case 0x0f: codec = 8; break;
		case 0x11: codec = 9; break;
		case 0x81: codec = 0; break;
		case 0x87: codec = 0x22; break;
		default: return -ENOTSUP;
		}
	}
	memset(&attr, 0, sizeof(attr));
	switch (codec) {
	case 1: case 0x0a: /* MPEG layer 1, 2 and 3 */
		attr.enType = HA_AUDIO_ID_MP2; HA_MP2_DecGetDefalutOpenParam(&attr.stDecodeParam); break;
	case 8: case 9: case 0x0b:
		attr.enType = HA_AUDIO_ID_AAC; HA_AAC_DecGetDefalutOpenParam(&attr.stDecodeParam); break;
	case 0: case 0x22:
		/* SF8008 OEM reader 0x47184: CUSTOM_0/1, RAWPCM, 2ch S16 48k,
		 * interleaved, no private data. See rea-oem-adec-config.json. */
		attr.enType = HA_AUDIO_ID_CUSTOM_0;
		HA_MP2_DecGetDefalutOpenParam(&attr.stDecodeParam);
		break;
	case 2: case 0x10:
		attr.enType = HA_AUDIO_ID_CUSTOM_1; HA_MP2_DecGetDefalutOpenParam(&attr.stDecodeParam); break;
	case 0x12:
		attr.enType = HA_AUDIO_ID_READER_TRUEHD; HA_MP2_DecGetDefalutOpenParam(&attr.stDecodeParam); break;
	case 0x20: case 0x21: case 0x30: /* WMA, WMA Pro and PCM, the format is in front of each packet */
		attr.enType = HA_AUDIO_ID_READER_PCM; HA_MP2_DecGetDefalutOpenParam(&attr.stDecodeParam); break;
	default: return -ENOTSUP;
	}
	s->bitstream = s->decoder ? 0 : reader_settings_bitstream(attr.enType);
	reader_settings_codec(&attr, s->bitstream);
	TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_ADEC, &attr));
	if (!s->decoder) TRY(reader_settings_output(s->bitstream));
	return 0;
}

static int create_audio(struct reader_session *s, const struct hidvb_decoder_state *state, unsigned memory)
{
	HI_UNF_AUDIOTRACK_ATTR_S track;
	HI_U32 pid;
	HI_UNF_SND_TRACK_TYPE_E type = encoder_session(s) ? HI_UNF_SND_TRACK_TYPE_VIRTUAL :
		(s->decoder ? HI_UNF_SND_TRACK_TYPE_SLAVE : HI_UNF_SND_TRACK_TYPE_MASTER);
	TRY(HI_UNF_AVPLAY_ChnOpen(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD, NULL)); s->audio_open = 1;
	TRY(audio_codec(s, &state->stream[1]));
	TRY(HI_UNF_SND_GetDefaultTrackAttr(type, &track));
	if (encoder_session(s)) track.u32OutputBufSize = 0x40000;
	TRY(HI_UNF_SND_CreateTrack(HI_UNF_SND_0, &track, &s->track)); s->track_created = 1;
	s->track_virtual = encoder_session(s);
	TRY(HI_UNF_SND_Attach(s->track, s->avplay)); s->track_attached = 1;
	if (!memory) { pid = state->stream[1].pid; TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_AUD_PID, &pid)); }
	return 0;
}

static void disable_audio(struct reader_session *s)
{
	HI_UNF_SYNC_ATTR_S sync;
	if (s->track_attached) CLEAN(HI_UNF_SND_Detach(s->track, s->avplay));
	if (s->track_created) CLEAN(HI_UNF_SND_DestroyTrack(s->track));
	if (s->audio_open) CLEAN(HI_UNF_AVPLAY_ChnClose(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD));
	s->track_attached = s->track_created = s->audio_open = s->started[1] = 0;
	s->track_virtual = 0;
	if (!HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync) && sync.enSyncRef == HI_UNF_SYNC_REF_AUDIO) {
		sync.enSyncRef = HI_UNF_SYNC_REF_NONE;
		CLEAN(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync));
	}
}

/* Broadcasters send the sound just in time: AC3 frames are complete at their presentation time or up to 110 ms later.
 * Picture and sound run this much (ms) behind the clock of the channel, or the sound would never catch up. */
#define PCR_DELAY 300

static int configure_sync(struct reader_session *s, const struct hidvb_decoder_state *state, unsigned memory, unsigned demux, unsigned new_playback)
{
	HI_UNF_SYNC_ATTR_S sync;
	HI_U32 pid;
	unsigned use_pcr = state->av_sync && !memory && state->pcr_pid < HIDVB_PID_NONE && state->pcr_demux_id == demux;
	/* PCR changes rebuild AVPLAY. An audio-only switch retains that clock.
	 * SDK050 rejects even the same PCR PID while video is running. */
	if (use_pcr && !new_playback) return 0;
	TRY(HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync));
	sync.enSyncRef = HI_UNF_SYNC_REF_NONE;
	if (state->av_sync && s->audio_open) sync.enSyncRef = HI_UNF_SYNC_REF_AUDIO;
	if (use_pcr) {
		pid = state->pcr_pid; TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_PCR_PID, &pid));
		sync.enSyncRef = HI_UNF_SYNC_REF_PCR;
	}
	reader_settings_sync(&sync, use_pcr ? PCR_DELAY : 0, s->bitstream != 0);
	sync.stSyncStartRegion.s32VidPlusTime = 60; sync.stSyncStartRegion.s32VidNegativeTime = -20;
	sync.u32PreSyncTimeoutMs = 1000; sync.bQuickOutput = HI_FALSE;
	TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_SYNC, &sync));
	return 0;
}

/* SDK050 ChnClose(AUD) requires stopped audio and a detached track, but
 * permits an active VID channel. Do not Reset(AVPLAY): that resets both. */
static int replace_audio(struct reader_session *s, const struct hidvb_decoder_state *state, unsigned memory, unsigned demux)
{
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	if (encoder_session(s)) {
		reader_encoder_detach(s);
		if (s->window_created && !s->window_attached) { TRY(HI_UNF_VO_AttachWindow(s->window, s->avplay)); s->window_attached = 1; }
	}
	memset(&stop, 0, sizeof(stop)); stop.enMode = HI_UNF_AVPLAY_STOP_MODE_BLACK;
	if (s->started[1]) { TRY(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD, &stop)); s->started[1] = 0; }
	if (s->track_attached) { TRY(HI_UNF_SND_Detach(s->track, s->avplay)); s->track_attached = 0; }
	if (s->track_created) { TRY(HI_UNF_SND_DestroyTrack(s->track)); s->track_created = s->track_virtual = 0; }
	if (s->audio_open) { TRY(HI_UNF_AVPLAY_ChnClose(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_AUD)); s->audio_open = 0; }
	s->audio_error = 0;
	if (active(&state->stream[1])) {
		s->audio_error = create_audio(s, state, memory);
		if (s->audio_error) disable_audio(s);
	}
	return configure_sync(s, state, memory, demux, 0);
}

static int create_playback(struct reader_session *s, const struct hidvb_decoder_state *state, unsigned memory, unsigned demux)
{
	HI_UNF_AVPLAY_ATTR_S attr;
	HI_UNF_AVPLAY_OPEN_OPT_S open;
	HI_UNF_WINDOW_ATTR_S window;
	HI_U32 pid;
	s->memory = memory;
	TRY(HI_UNF_AVPLAY_GetDefaultConfig(&attr, memory ? HI_UNF_AVPLAY_STREAM_TYPE_ES : HI_UNF_AVPLAY_STREAM_TYPE_TS));
	attr.u32DemuxId = memory ? 0 : demux;
	attr.stStreamAttr.u32VidBufSize = 8U * 1024U * 1024U;
	attr.stStreamAttr.u32AudBufSize = 2U * 1024U * 1024U;
	TRY(HI_UNF_AVPLAY_Create(&attr, &s->avplay)); s->created = 1;
	s->unsupported = 0; event_session[s->decoder] = s;
	CLEAN(HI_UNF_AVPLAY_RegisterEvent(s->avplay, HI_UNF_AVPLAY_EVENT_VID_UNSUPPORT, video_unsupported));
	if (active(&state->stream[0])) {
		memset(&open, 0, sizeof(open));
		open.enDecType = HI_UNF_VCODEC_DEC_TYPE_NORMAL;
		open.enCapLevel = HI_UNF_VCODEC_CAP_LEVEL_4096x2160;
		open.enProtocolLevel = HI_UNF_VCODEC_PRTCL_LEVEL_H264;
		TRY(HI_UNF_AVPLAY_ChnOpen(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, &open)); s->video_open = 1;
		s->software_active = s->chroma_known = 0;
		if (state->stream[0].codec == READER_CODEC_SOFTWARE) TRY(software_codec(s, READER_CODEC_SOFTWARE));
		else TRY(video_codec(s->avplay, state->stream[0].codec));
		if (s->decoder < 4) {
		memset(&window, 0, sizeof(window));
		window.enDisp = encoder_session(s) ? HI_UNF_DISPLAY0 : HI_UNF_DISPLAY1;
		window.bVirtual = encoder_session(s) ? HI_TRUE : HI_FALSE;
		if (encoder_session(s)) window.enVideoFormat = HI_UNF_FORMAT_YUV_SEMIPLANAR_420;
		window.stWinAspectAttr.enAspectCvrs = (HI_UNF_VO_ASPECT_CVRS_E)s->aspect;
		if (!s->window_created) {
			TRY(HI_UNF_VO_CreateWindow(&window, &s->window)); s->window_created = 1;
			s->window_virtual = encoder_session(s);
			if (!s->window_virtual) TRY(HI_UNF_VO_SetWindowEnable(s->window, HI_FALSE));
		}
		TRY(HI_UNF_VO_AttachWindow(s->window, s->avplay)); s->window_attached = 1;
		/* AVPLAY requires its video consumer before Start, including encoder
		 * decoders. The encoder borrows this window after the decoder starts. */
		if (s->window_virtual) TRY(HI_UNF_VO_SetWindowEnable(s->window, HI_TRUE));
		}
		if (!memory && !(state->stream[0].flags & HIDVB_STREAM_STILL)) { pid = state->stream[0].pid; TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_VID_PID, &pid)); }
	}
	if (active(&state->stream[1])) {
		s->audio_error = create_audio(s, state, memory);
		if (s->audio_error) disable_audio(s);
	}
	TRY(configure_sync(s, state, memory, demux, 1));
	return 0;
}

int reader_session_apply(struct reader_session *s, const struct hidvb_decoder_state *state)
{
	unsigned i, memory = 0, demux = HIDVB_DEMUX_NONE, any = 0, rebuild = !s->created, paused = 0;
	unsigned was_paused = s->paused, audio_changed = 0;
	HI_UNF_SND_ABSGAIN_ATTR_S track_gain;
	if (state->decoder != s->decoder || state->version != HIDVB_ABI_VERSION || state->size != sizeof(*state) ||
	    !state->speed || state->speed < -64000 || state->speed > 64000) return -EINVAL;
	for (i = 0; i < 2; i++) {
		const struct hidvb_stream_state *n = &state->stream[i], *old = &s->state.stream[i];
		if (n->epoch != old->epoch || active(n) != active(old)) {
			if (i) audio_changed = 1; else rebuild = 1;
		}
		if (!active(n)) continue;
		if (!i && (n->flags & HIDVB_STREAM_STILL) && active(&state->stream[1])) continue;
		if (any && (memory != (n->source == HIDVB_SOURCE_MEMORY) || (!memory && demux != n->demux_id))) return -EXDEV;
		memory = n->source == HIDVB_SOURCE_MEMORY; demux = n->demux_id; any = 1;
		if (n->play_state == HIDVB_PLAY_PAUSED) paused = 1;
	}
	if (state->pcr_pid != s->state.pcr_pid || state->pcr_demux_id != s->state.pcr_demux_id || state->av_sync != s->state.av_sync) rebuild = 1;
	if (audio_changed && (!s->created || !s->video_open || !active(&state->stream[0]) || !active(&s->state.stream[0]))) rebuild = 1;
	if (wants_encoder(state) != s->encoder) rebuild = 1;
	if (rebuild || !any) {
		unsigned preserve_window = reader_settings_zap_mode() != 0;
		TRY(destroy_playback(s, preserve_window));
		s->encoder = wants_encoder(state);
		s->codec_data_pending = !!s->codec_data_length;
		if (any) { int result = create_playback(s, state, memory, demux); if (result) { CLEAN(destroy_playback(s, preserve_window)); return result; } }
	}
	else if (audio_changed) {
		TRY(replace_audio(s, state, memory, demux));
	}
	if (!s->decoder) {
	TRY(reader_volume_set((state->volume_left + state->volume_right) / 2, state->mute));
	fprintf(stderr, "reader mixer attenuation=%u,%u mute=%u channel=%u\n", state->volume_left, state->volume_right, state->mute, state->channel_select);
	}
	if (s->track_created && !s->track_virtual) {
		/* Output volume above is applied once; avoid additional track attenuation. */
		track_gain.bLinearMode = HI_TRUE;
		track_gain.s32GainL = s->decoder ? linear_volume(state->volume_left) : 100;
		track_gain.s32GainR = s->decoder ? linear_volume(state->volume_right) : 100;
		/* the first decoder is muted at the mixer, a bitstream at the outputs */
		TRY(HI_UNF_SND_SetTrackMute(s->track, s->decoder && state->mute ? HI_TRUE : HI_FALSE));
		TRY(HI_UNF_SND_SetTrackAbsWeight(s->track, &track_gain));
		TRY(HI_UNF_SND_SetTrackChannelMode(s->track, audio_channel(state->channel_select)));
	}
	for (i = 0; i < 2; i++)
		if (active(&state->stream[i]) && !s->started[i] && (!i || s->audio_open) &&
		    (i || !(state->stream[0].flags & HIDVB_STREAM_STILL))) {
			int result = reader_sdk_result("AVPLAY_Start", HI_UNF_AVPLAY_Start(s->avplay, channel(i), NULL));
			if (result && !i) return result;
			if (result) { s->audio_error = result; disable_audio(s); }
			else s->started[i] = 1;
		}
	if (s->created && paused != s->paused) {
		if (paused) { TRY(HI_UNF_AVPLAY_Pause(s->avplay, NULL)); }
		else { TRY(HI_UNF_AVPLAY_Resume(s->avplay, NULL)); }
		s->paused = paused;
	}
	if (s->created && s->video_open && !(state->stream[0].flags & HIDVB_STREAM_STILL)) {
		HI_UNF_AVPLAY_FRMRATE_PARAM_S rate;
		if (!paused && (rebuild || state->speed != s->state.speed || was_paused != paused)) TRY(play_speed(s, state->speed));
		if (rebuild || state->fallback_framerate != s->state.fallback_framerate) {
			memset(&rate, 0, sizeof(rate));
			rate.enFrmRateType = state->fallback_framerate ? HI_UNF_AVPLAY_FRMRATE_TYPE_USER_PTS : HI_UNF_AVPLAY_FRMRATE_TYPE_PTS;
			rate.stSetFrmRate.u32fpsInteger = state->fallback_framerate / 1000;
			rate.stSetFrmRate.u32fpsDecimal = state->fallback_framerate % 1000;
			TRY(HI_UNF_AVPLAY_SetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_FRMRATE_PARAM, &rate));
		}
	}
	s->state = *state;
	TRY(reader_session_geometry(s));
	fprintf(stderr, "reader state sequence=%llu vepoch=%u aepoch=%u source=%s sdk_demux=%u active=%u\n", (unsigned long long)state->sequence, state->stream[0].epoch, state->stream[1].epoch, memory ? "memory" : "demux", demux, any);
	return s->audio_error;
}

/* VIDEO_STILLPICTURE is a complete bounded transaction. Strip complete MPEG2
 * PES envelopes in place; raw elementary I-frames remain byte-exact. */
int reader_session_still(struct reader_session *s, unsigned char *data, size_t length)
{
	HI_UNF_AVPLAY_I_FRAME_S frame;
	HI_UNF_VCODEC_ATTR_S codec;
	HI_UNF_AVPLAY_STOP_OPT_S stop;
	int result;
	if (!s->created || !s->video_open || !(s->state.stream[0].flags & HIDVB_STREAM_STILL) || length > HIDVB_QUEUE_BYTES) return -EINVAL;
	result = still_payload(data, &length); if (result) return result;
	memset(&stop, 0, sizeof(stop)); stop.enMode = HI_UNF_AVPLAY_STOP_MODE_STILL;
	TRY(HI_UNF_AVPLAY_Stop(s->avplay, HI_UNF_AVPLAY_MEDIA_CHAN_VID, &stop)); s->started[0] = 0;
	TRY(HI_UNF_AVPLAY_GetAttr(s->avplay, HI_UNF_AVPLAY_ATTR_ID_VDEC, &codec));
	memset(&frame, 0, sizeof(frame)); frame.pu8Addr = data; frame.u32BufSize = length; frame.enType = codec.enType;
	TRY(HI_UNF_AVPLAY_DecodeIFrame(s->avplay, &frame, NULL));
	if (s->window_frozen) {
		TRY(HI_UNF_VO_FreezeWindow(s->window, HI_FALSE, HI_UNF_WINDOW_FREEZE_MODE_LAST));
		s->window_frozen = 0;
	}
	return 0;
}

int reader_session_feed(void *opaque, const unsigned char *data, size_t length, uint64_t pts)
{
	struct reader_feed *feed = opaque;
	struct reader_session *s = feed->session;
	HI_UNF_STREAM_BUF_S buffer;
	HI_UNF_AVPLAY_BUFID_E id = feed->stream == 0 ? HI_UNF_AVPLAY_BUF_ID_ES_VID : HI_UNF_AVPLAY_BUF_ID_ES_AUD;
	int result;
	size_t prefix = 0;
	if (!s->created || !s->memory || !s->started[feed->stream]) return -EPIPE;
	if (!feed->stream && !s->chroma_known) {
		int chroma = reader_chroma(s->state.stream[0].codec, data, length);
		if (chroma != READER_CHROMA_UNKNOWN) s->chroma_known = 1;
		if (chroma == READER_CHROMA_SOFTWARE) { result = change_to_software(s); if (result) return result; }
	}
	if (!feed->stream && s->state.stream[0].codec == 3 && s->codec_data_pending) {
		result = HI_UNF_AVPLAY_GetBuf(s->avplay, id, s->codec_data_length, &buffer, 0);
		if (result == HI_ERR_VDEC_BUFFER_FULL) return -EAGAIN;
		if (result) return reader_sdk_result("VC1_GetHeaderBuf", result);
		memcpy(buffer.pu8Data, s->codec_data, s->codec_data_length);
		result = HI_UNF_AVPLAY_PutBuf(s->avplay, id, s->codec_data_length, 0);
		if (result) return reader_sdk_result("VC1_PutHeaderBuf", result);
		s->codec_data_pending = 0;
	}
	if (!feed->stream && s->state.stream[0].codec == 5) {
		if (!s->vc1_header_length) return -ENODATA;
		if (length < 4 || memcmp(data, "\0\0\1\x0d", 4)) return -EPROTO;
		prefix = s->vc1_header_length; data += 4; length -= 4;
	}
	if (length > HIDVB_QUEUE_BYTES) return -EMSGSIZE;
	result = HI_UNF_AVPLAY_GetBuf(s->avplay, id, (HI_U32)(length + prefix), &buffer, 0);
	if (result) {
		if (result == HI_ERR_VDEC_BUFFER_FULL || result == HI_ERR_ADEC_IN_BUF_FULL || result == HI_ERR_ADEC_IN_PTSBUF_FULL) return -EAGAIN;
		return reader_sdk_result("AVPLAY_GetBuf", result);
	}
	if (prefix) memcpy(buffer.pu8Data, s->vc1_header, prefix);
	memcpy(buffer.pu8Data + prefix, data, length);
	result = HI_UNF_AVPLAY_PutBuf(s->avplay, id, (HI_U32)(length + prefix), pts == READER_NO_PTS ? 0xffffffffU : (HI_U32)(pts / 90));
	return result ? reader_sdk_result("AVPLAY_PutBuf", result) : 0;
}

/* The position alone, with every picture: players take a position that stands still for a paused clock. */
int reader_session_position(struct reader_session *s, int fd)
{
	HI_UNF_AVPLAY_STATUS_INFO_S info;
	unsigned i;

	if (!s->created || (!s->started[0] && !s->started[1]))
		return 0;
	if (HI_UNF_AVPLAY_GetStatusInfo(s->avplay, &info))
		return 1;
	for (i = 0; i < 2; i++) {
		HI_U32 pts = i ? info.stSyncStatus.u32LastAudPts : info.stSyncStatus.u32LastVidPts;
		struct hidvb_reader_status report = {
			.version = HIDVB_ABI_VERSION,
			.size = sizeof(report),
			.decoder = s->decoder,
			.stream = i,
			.epoch = s->state.stream[i].epoch,
			.valid = HIDVB_STATUS_PTS,
			.pts90k = (uint64_t)pts * 90,
		};

		if (s->started[i] && pts != 0xffffffffU &&
		    ioctl(fd, HIDVB_READER_REPORT_STATUS, &report) < 0 && errno != ESTALE)
			perror("REPORT_POSITION");
	}
	return 1;
}

void reader_session_status(struct reader_session *s, int fd)
{
	HI_UNF_AVPLAY_STATUS_INFO_S info;
	HI_UNF_AVPLAY_STREAM_INFO_S stream;
	struct reader_frame_snapshot frame;
	unsigned i;
	int have_stream, have_frame = 0;
	if (!s->created || HI_UNF_AVPLAY_GetStatusInfo(s->avplay, &info)) return;
	(void)check_hardware(s);
	/* the clock for FFmpeg, which leaves out pictures if it is too slow */
	if (s->software_active) {
		struct timespec now;
		int valid = s->started[1] && !s->paused && info.u32VidFrameCount && info.stSyncStatus.u32LastVidPts != 0xffffffffU &&
			info.stSyncStatus.u32LastAudPts != 0xffffffffU;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (valid) s->software.clock = info.stSyncStatus.u32LastVidPts - (HI_U32)info.stSyncStatus.s32DiffAvPlayTime -
			((HI_U32)now.tv_sec * 1000U + (HI_U32)(now.tv_nsec / 1000000));
		s->software.clock_valid = valid;
	}
	if (s->started[HIDVB_STREAM_VIDEO] && info.u32VidFrameCount) {
		struct hidvb_gamma_report gamma;
		int result;
		memset(&frame, 0, sizeof(frame));
		result = HI_UNF_AVPLAY_GetVideoFrame(s->avplay, &frame);
		if (result) {
			if (s->gamma_error != result) reader_sdk_result("AVPLAY_GetVideoFrame", result);
			s->gamma_error = result;
		} else {
			have_frame = 1;
			s->gamma_error = 0;
			memset(&gamma, 0, sizeof(gamma)); gamma.version = HIDVB_ABI_VERSION; gamma.size = sizeof(gamma);
			gamma.decoder = s->decoder; gamma.epoch = s->state.stream[HIDVB_STREAM_VIDEO].epoch;
			gamma.gamma = reader_frame_gamma(frame.source_type); gamma.source_frame_type = frame.source_type;
			if (!s->gamma_reported || s->gamma_epoch != gamma.epoch || s->gamma != gamma.gamma) {
				if (!ioctl(fd, HIDVB_READER_REPORT_GAMMA, &gamma)) {
					s->gamma_reported = 1; s->gamma_epoch = gamma.epoch; s->gamma = gamma.gamma;
					fprintf(stderr, "reader gamma decoder=%u epoch=%u source_type=%u gamma=%u\n", gamma.decoder, gamma.epoch, gamma.source_frame_type, gamma.gamma);
				} else if (errno != ESTALE) perror("REPORT_GAMMA");
			}
		}
	}
	if (s->window_frozen && s->window_attached && s->started[HIDVB_STREAM_VIDEO] && info.u32VidFrameCount) {
		int result = HI_UNF_VO_FreezeWindow(s->window, HI_FALSE, HI_UNF_WINDOW_FREEZE_MODE_LAST);
		if (!result) { s->window_frozen = 0; s->window_error = 0; }
		else if (s->window_error != result) {
			reader_sdk_result("VO_UnfreezeWindow", result); s->window_error = result;
		}
	}
	memset(&stream, 0, sizeof(stream));
	/* a still picture has no channel, the SDK would log an error each time */
	have_stream = s->started[HIDVB_STREAM_VIDEO] && !HI_UNF_AVPLAY_GetStreamInfo(s->avplay, &stream);
	for (i = 0; i < 2; i++) {
		struct hidvb_reader_status report;
		HI_U32 pts = i ? info.stSyncStatus.u32LastAudPts : info.stSyncStatus.u32LastVidPts;
		if (!s->started[i]) continue;
		memset(&report, 0, sizeof(report));
		report.version = HIDVB_ABI_VERSION; report.size = sizeof(report); report.decoder = s->decoder; report.stream = i; report.epoch = s->state.stream[i].epoch;
		if (pts != 0xffffffffU) { report.valid |= HIDVB_STATUS_PTS; report.pts90k = (uint64_t)pts * 90; }
		if (!i && info.u32VidFrameCount && have_stream && stream.stVidStreamInfo.u32Width && stream.stVidStreamInfo.u32Height) {
			const HI_UNF_VCODEC_STREAMINFO_S *v = &stream.stVidStreamInfo;
			report.valid |= HIDVB_STATUS_VIDEO_SIZE | HIDVB_STATUS_FRAME_RATE | HIDVB_STATUS_PROGRESSIVE | HIDVB_STATUS_FRAME_COUNT;
			report.width = v->u32Width; report.height = v->u32Height;
			report.aspect = v->u32AspectWidth * 3 == v->u32AspectHeight * 4 ? 0 : 1;
			report.frame_rate = v->u32fpsInteger * 1000 + v->u32fpsDecimal;
			report.progressive = v->bProgressive;
			if (have_frame && frame.width == report.width && frame.height == report.height &&
			    frame.progressive <= 1)
				report.progressive = frame.progressive;
			report.frame_count = info.u32VidFrameCount;
		}
		if (report.valid && ioctl(fd, HIDVB_READER_REPORT_STATUS, &report) < 0 && errno != ESTALE) perror("REPORT_STATUS");
	}
}
