/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SDK_SESSION_H
#define READER_SDK_SESSION_H
#include "hi_unf_avplay.h"
#include "hi_unf_sound.h"
#include "decoder-abi.h"
#include "pes.h"
#include "hv-ffmpeg.h"
struct reader_session {
	HI_HANDLE avplay, window, track;
	unsigned decoder;
	unsigned encoder;	/* the picture goes to an encoder, not to the screen */
	unsigned vo, snd, snd_open, av_init, dmx_init;
	unsigned created, window_created, track_created, window_attached, track_attached;
	unsigned window_virtual, track_virtual;
	unsigned video_open, audio_open, started[2], paused, memory;
	unsigned window_frozen, window_refused;
	unsigned aspect;	/* HI_UNF_VO_ASPECT_CVRS_E */
	int window_error;
	unsigned gamma_reported, gamma_epoch, gamma;
	int gamma_error;
	int audio_error;
	unsigned char *codec_data;
	size_t codec_data_length;
	unsigned codec_data_generation, codec_data_pending;
	unsigned char vc1_header[24];
	size_t vc1_header_length;
	struct hv_ffmpeg_attr software; /* decoder without hardware */
	unsigned software_active, chroma_known;
	volatile int unsupported;	/* set by a thread of the SDK */
	unsigned bitstream;	/* flags of ha-bitstream.h, 0 = PCM */
	struct hidvb_decoder_state state;
};
struct reader_feed { struct reader_session *session; unsigned stream; };
int reader_runtime_init(void);
void reader_runtime_close(void);
int reader_session_init(struct reader_session *session, unsigned decoder);
int reader_session_get_avplay(const struct reader_session *session, HI_HANDLE *handle);
int reader_session_still(struct reader_session *session, unsigned char *data, size_t length);
int reader_session_geometry(struct reader_session *session);
void reader_session_close(struct reader_session *session);
int reader_session_apply(struct reader_session *session, const struct hidvb_decoder_state *state);
int reader_session_codec_data(struct reader_session *session, unsigned codec,
	unsigned generation, const unsigned char *data, size_t length);
int reader_session_fetch_codec_data(struct reader_session *session, int fd,
	const struct hidvb_decoder_state *state);
int reader_session_feed(void *opaque, const unsigned char *data, size_t length, uint64_t pts90k);
int reader_session_position(struct reader_session *session, int fd);
void reader_session_status(struct reader_session *session, int reader_fd);
#endif
