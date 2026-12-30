/* SPDX-License-Identifier: GPL-2.0-or-later WITH Linux-syscall-note */
#ifndef HIDVB_DECODER_ABI_H
#define HIDVB_DECODER_ABI_H
#include <linux/types.h>
#include <linux/ioctl.h>

#define HIDVB_ABI_VERSION 2U
#define HIDVB_DECODER_COUNT 5U
#define HIDVB_RECORD_MAGIC 0x48564442U
#define HIDVB_MAX_PAYLOAD 16384U
#define HIDVB_QUEUE_BYTES (2U * 1024U * 1024U)
#define HIDVB_PID_NONE 0x1fffU
#define HIDVB_DEMUX_NONE 0xffffffffU
#define HIDVB_PTS_NONE (~(__u64)0)
#define HIDVB_STREAM_VIDEO 0U
#define HIDVB_STREAM_AUDIO 1U
#define HIDVB_STREAM_PCR 2U
#define HIDVB_STREAM_ALL 0xffffffffU
#define HIDVB_SOURCE_DEMUX 0U
#define HIDVB_SOURCE_MEMORY 1U
#define HIDVB_PLAY_STOPPED 0U
#define HIDVB_PLAY_PLAYING 1U
#define HIDVB_PLAY_PAUSED 2U
#define HIDVB_RECORD_STATE 1U
#define HIDVB_RECORD_DATA 2U
#define HIDVB_DATA_PES_CHUNK 1U
#define HIDVB_DATA_PTS_VALID 2U
#define HIDVB_STREAM_CODEC_BYPASS 1U
#define HIDVB_STREAM_STILL 2U
#define HIDVB_DATA_STILL 4U
#define HIDVB_DATA_END 8U
#define HIDVB_CODEC_DATA_MAX (256U * 1024U)
#define HIDVB_CODEC_DATA_CHUNK 1024U

/* codec is SET_STREAMTYPE, or AUDIO_SET_BYPASS_MODE when CODEC_BYPASS is set;
 * these are E2 integers, not SDK codec enums. */
struct hidvb_stream_state {
	__u32 source, play_state, codec, demux_id;
	__u32 pid, epoch, flags, codec_data_generation;
	__aligned_u64 pts90k;
};

enum hidvb_display_mode {
	HIDVB_MODE_UNSET = 0,
	HIDVB_MODE_576I50, HIDVB_MODE_576P50,
	HIDVB_MODE_720P50, HIDVB_MODE_720P60,
	HIDVB_MODE_1080I50, HIDVB_MODE_1080I60,
	HIDVB_MODE_1080P24, HIDVB_MODE_1080P25, HIDVB_MODE_1080P30,
	HIDVB_MODE_1080P50, HIDVB_MODE_1080P60,
	HIDVB_MODE_2160P24, HIDVB_MODE_2160P25, HIDVB_MODE_2160P30,
	HIDVB_MODE_2160P50, HIDVB_MODE_2160P60,
	HIDVB_MODE_PAL, HIDVB_MODE_NTSC, HIDVB_MODE_480I60, HIDVB_MODE_480P60,
	HIDVB_MODE_720P24, HIDVB_MODE_640X480P60,
	HIDVB_MODE_COUNT
};

struct hidvb_rect { __u32 left, top, width, height; };

struct hidvb_decoder_state {
	__u32 version, size;
	__aligned_u64 sequence;
	struct hidvb_stream_state stream[2];
	/* E2 mixer attenuation 0..63 (0 loudest); aspect uses DVB enum0/1/2. */
	__u32 pcr_demux_id, pcr_pid, mute, volume_left;
	__u32 volume_right, av_sync, channel_select, audio_bypass;
	__u32 video_blank, display_format, video_format, width;
	__u32 height, aspect, frame_rate, progressive;
	__s32 last_error;
	__u32 reader_online;
	__aligned_u64 frame_count;
	__u32 display_mode_request, display_mode_current, hdmi_connected, decoder;
	__aligned_u64 supported_modes;
	struct hidvb_rect window; /* E2 720x576 destination coordinates */
	__s32 speed; /* signed permille; 1000 normal */
	__u32 fast_forward, slow_motion, window_enabled, window_zorder;
	__u32 fallback_framerate, gamma;
};

/* One read = one complete record. Insufficient count returns EMSGSIZE without
 * consuming. STATE payload is hidvb_decoder_state; DATA payload is an arbitrary
 * chunk of the original audio/video write byte stream (PES/ES header boundaries
 * may cross records). Reader must parse PES and propagate its 90-kHz PTS.
 * Record sequence is monotonic within each kind, not an ACK token. A changed
 * stream epoch invalidates previously read/queued data for that stream.
 * State notifications are coalesced snapshots and have priority over data.
 */
struct hidvb_reader_record {
	__u32 magic;
	__u16 version, kind;
	__u32 header_size, payload_size, stream, epoch;
	__aligned_u64 sequence;
	__aligned_u64 pts90k;
	__u32 flags, decoder;
};

#define HIDVB_STATUS_PTS          (1U << 0)
#define HIDVB_STATUS_VIDEO_SIZE   (1U << 1)
#define HIDVB_STATUS_FRAME_RATE   (1U << 2)
#define HIDVB_STATUS_PROGRESSIVE  (1U << 3)
#define HIDVB_STATUS_ERROR        (1U << 4)
#define HIDVB_STATUS_FRAME_COUNT  (1U << 5)
#define HIDVB_STATUS_DISPLAY      (1U << 6)
struct hidvb_reader_status {
	__u32 version, size, valid, stream, epoch, decoder;
	__aligned_u64 pts90k;
	__u32 width, height, aspect, frame_rate, progressive;
	__s32 error;
	__aligned_u64 frame_count;
	__u32 display_mode_current, hdmi_connected;
	__aligned_u64 supported_modes;
};

#define HIDVB_READER_GET_STATE _IOWR('H', 0x40, struct hidvb_decoder_state)
#define HIDVB_READER_REPORT_STATUS _IOW('H', 0x41, struct hidvb_reader_status)
/* Additive ABI2 extension: the existing STATUS size/number remains unchanged.
 * gamma: E2 0 SDR, 1 HDR category, 2 ST2084/HDR10, 3 HLG; ~0U unknown.
 * source_frame_type retains the SDK source category for diagnostics. */
struct hidvb_gamma_report {
	__u32 version, size, decoder, epoch, gamma, source_frame_type;
};
#define HIDVB_READER_REPORT_GAMMA _IOW('H', 0x44, struct hidvb_gamma_report)
/* Snapshot extension: no userspace pointers and identical 32/64-bit layout.
 * GET_STATE supplies generation. Every chunk must match it, otherwise ESTALE.
 * offset is input; total/length/data are output. offset==total returns length0.
 * Seek/STOP retain metadata; changing codec/source or closing video clears it. */
struct hidvb_codec_data_chunk {
	__u32 version, size, decoder, generation, offset, total, length, reserved;
	__u8 data[HIDVB_CODEC_DATA_CHUNK];
};
#define HIDVB_READER_GET_CODEC_DATA _IOWR('H', 0x45, struct hidvb_codec_data_chunk)
/* GET_STATE requires decoder as input (0..4). STATE/DATA/STATUS carry it.
 * Exactly one reader open at a time. Report uses the stream epoch from STATE;
 * stale PTS/format reports fail ESTALE. DISPLAY-only reports use stream=ALL.
 * poll/read: POLLIN for a new STATE or DATA, EAGAIN for nonblocking empty reads.
 * Full memory queue blocks DVB writers or returns EAGAIN for O_NONBLOCK.
 * Reader must retain a read DATA until SDK accepts it; don't drain into an
 * unbounded second queue. Closing reader clears queued data and bumps epochs.
 */
#endif
