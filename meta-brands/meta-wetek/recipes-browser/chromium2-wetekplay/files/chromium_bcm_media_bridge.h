// Copyright 2026 OpenATV
// Stable C ABI between Chromium 92 and the separately built BCM/Trellis player.

#ifndef MEDIA_FILTERS_CHROMIUM_BCM_MEDIA_BRIDGE_H_
#define MEDIA_FILTERS_CHROMIUM_BCM_MEDIA_BRIDGE_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CHROMIUM_BCM_MEDIA_ABI_VERSION 1u
#define CHROMIUM_BCM_MEDIA_GET_API_SYMBOL "ChromiumBcmMediaGetApi"

#if defined(__GNUC__)
#define CHROMIUM_BCM_MEDIA_EXPORT __attribute__((visibility("default")))
#else
#define CHROMIUM_BCM_MEDIA_EXPORT
#endif

typedef struct ChromiumBcmMediaSession ChromiumBcmMediaSession;

typedef enum ChromiumBcmMediaResult {
  CHROMIUM_BCM_MEDIA_OK = 0,
  CHROMIUM_BCM_MEDIA_ERROR = -1,
  CHROMIUM_BCM_MEDIA_UNSUPPORTED = -2,
  CHROMIUM_BCM_MEDIA_INVALID_ARGUMENT = -3
} ChromiumBcmMediaResult;

typedef enum ChromiumBcmMediaCodec {
  CHROMIUM_BCM_MEDIA_CODEC_UNKNOWN = 0,
  CHROMIUM_BCM_MEDIA_CODEC_H264 = 1,
  CHROMIUM_BCM_MEDIA_CODEC_HEVC = 2,
  CHROMIUM_BCM_MEDIA_CODEC_VP9 = 3
} ChromiumBcmMediaCodec;

typedef enum ChromiumBcmMediaPacketization {
  CHROMIUM_BCM_MEDIA_PACKETIZATION_UNKNOWN = 0,
  CHROMIUM_BCM_MEDIA_PACKETIZATION_ANNEX_B = 1,
  CHROMIUM_BCM_MEDIA_PACKETIZATION_RAW_FRAMES = 2
} ChromiumBcmMediaPacketization;

enum {
  CHROMIUM_BCM_MEDIA_CAP_H264 = 1u << 0,
  CHROMIUM_BCM_MEDIA_CAP_HEVC = 1u << 1,
  CHROMIUM_BCM_MEDIA_CAP_VP9 = 1u << 2,
  CHROMIUM_BCM_MEDIA_CAP_VIDEO_RECT = 1u << 3,
  CHROMIUM_BCM_MEDIA_CAP_SECURE_PLAYREADY = 1u << 4,
  CHROMIUM_BCM_MEDIA_CAP_SEAMLESS_H264_RECONFIG = 1u << 5
};

enum {
  CHROMIUM_BCM_MEDIA_PACKET_KEY_FRAME = 1u << 0,
  CHROMIUM_BCM_MEDIA_PACKET_END_OF_STREAM = 1u << 1,
  CHROMIUM_BCM_MEDIA_PACKET_ENCRYPTED = 1u << 2
};

typedef struct ChromiumBcmMediaVideoConfig {
  uint32_t struct_size;
  ChromiumBcmMediaCodec codec;
  uint32_t codec_profile;
  ChromiumBcmMediaPacketization packetization;
  uint32_t coded_width;
  uint32_t coded_height;
  uint32_t visible_x;
  uint32_t visible_y;
  uint32_t visible_width;
  uint32_t visible_height;
  uint32_t natural_width;
  uint32_t natural_height;
  uint32_t display_width;
  uint32_t display_height;
  const uint8_t* extra_data;
  size_t extra_data_size;
  uint32_t encrypted;
} ChromiumBcmMediaVideoConfig;

typedef struct ChromiumBcmMediaPacket {
  uint32_t struct_size;
  const uint8_t* data;
  size_t data_size;
  int64_t pts_microseconds;
  int64_t duration_microseconds;
  uint32_t flags;
} ChromiumBcmMediaPacket;

typedef struct ChromiumBcmMediaApi {
  uint32_t struct_size;
  uint32_t abi_version;
  uint32_t capabilities;

  ChromiumBcmMediaResult (*create_video_session)(
      const ChromiumBcmMediaVideoConfig* config,
      ChromiumBcmMediaSession** session);
  ChromiumBcmMediaResult (*push_video_packet)(
      ChromiumBcmMediaSession* session,
      const ChromiumBcmMediaPacket* packet);
  ChromiumBcmMediaResult (*flush_video_session)(
      ChromiumBcmMediaSession* session);
  ChromiumBcmMediaResult (*reset_video_session)(
      ChromiumBcmMediaSession* session);
  ChromiumBcmMediaResult (*set_video_rect)(ChromiumBcmMediaSession* session,
                                            int32_t x,
                                            int32_t y,
                                            uint32_t width,
                                            uint32_t height);
  void (*destroy_video_session)(ChromiumBcmMediaSession* session);
  // Optional ABI v1 tail: stop/start the independent hardware media clock.
  ChromiumBcmMediaResult (*set_video_playing)(ChromiumBcmMediaSession* session,
                                             uint32_t playing);
  // Optional ABI v1 tail: 1 once the first picture is on the screen, 0 before,
  // negative after an error. The decoder keeps its frames back until then.
  int32_t (*is_video_ready)(ChromiumBcmMediaSession* session);
  // Optional ABI v1 tail: this media time is due at this CLOCK_MONOTONIC time.
  ChromiumBcmMediaResult (*set_video_clock)(ChromiumBcmMediaSession* session,
                                            int64_t media_microseconds,
                                            int64_t monotonic_microseconds);
  // Optional ABI v1 tail: what comes before this media time is decoded, not
  // shown: a seek starts at the key frame ahead of its position.
  ChromiumBcmMediaResult (*set_video_start)(ChromiumBcmMediaSession* session,
                                            int64_t media_microseconds);
} ChromiumBcmMediaApi;

typedef const ChromiumBcmMediaApi* (*ChromiumBcmMediaGetApiFunction)(
    uint32_t requested_abi_version);

CHROMIUM_BCM_MEDIA_EXPORT const ChromiumBcmMediaApi* ChromiumBcmMediaGetApi(
    uint32_t requested_abi_version);

#ifdef __cplusplus
}
#endif

#endif  // MEDIA_FILTERS_CHROMIUM_BCM_MEDIA_BRIDGE_H_
