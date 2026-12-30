/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_VC1_H
#define READER_VC1_H
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "decoder-abi.h"
#include "pes.h"

/* GStreamer HISILICON WMV3 envelope. The OEM sequence parser consumes 32 bits
 * for normal WMV3, another16 for !RES_FASTTX, or63 for the sprite header.
 * Its leading 22 envelope bytes and trailing padding are not decoder bytes.
 * These checks/counts follow libreader FUN_000279cc / FUN_000347ec. */
static inline int reader_vc1_sm_header(const unsigned char *data, size_t length,
		unsigned char header[24], size_t *header_length)
{
	const unsigned char *extra;
	unsigned width, height, profile, sprite, bytes;
	if (!data || length != 33) return -EINVAL;
	width = (unsigned)data[18] * 256 + data[19];
	height = (unsigned)data[20] * 256 + data[21];
	if (!width || !height || width > 8192 || height > 8192) return -EINVAL;
	extra = data + 22; profile = extra[0] >> 6; sprite = (extra[0] >> 4) & 1;
	if (profile == 3 || (extra[0] & 0x20) || (extra[2] & 4) ||
	    (!profile && (!(extra[2] & 0x80) || (extra[2] & 0x40))) ||
	    (sprite && (extra[7] & 0x10))) return -ENOTSUP;
	bytes = ((sprite ? 63U : 32U) + ((extra[1] & 1) ? 0U : 16U) + 7U) / 8U;
	memset(header, 0, 24);
	header[0] = width; header[1] = width >> 8;
	header[4] = height; header[5] = height >> 8;
	memcpy(header + 8, extra, bytes); *header_length = bytes + 12;
	return 0;
}

/* SM needs one SDK Get/PutBuf transaction per PES picture, unlike normal ES
 * streaming. Retain a bounded incomplete frame and retry the same picture on
 * SDK backpressure. No assumption that write() or reader-record == picture. */
#define READER_VC1_FRAME_CAPACITY (HIDVB_QUEUE_BYTES + HIDVB_MAX_PAYLOAD + 264U)
struct reader_vc1_frames { unsigned char *data; size_t used, scan; };
static inline void reader_vc1_reset(struct reader_vc1_frames *p)
{ free(p->data); p->data = NULL; p->used = p->scan = 0; }
static inline int reader_vc1_append(struct reader_vc1_frames *p, const void *data, size_t length)
{
	if (length > READER_VC1_FRAME_CAPACITY - p->used) return -EMSGSIZE;
	if (!p->data) { p->data = malloc(READER_VC1_FRAME_CAPACITY); if (!p->data) return -ENOMEM; }
	memcpy(p->data + p->used, data, length); p->used += length; return 0;
}
static inline int reader_vc1_pes_prefix(const unsigned char *p)
{ return !p[0] && !p[1] && p[2] == 1 && p[3] >= 0xe0 && p[3] <= 0xef; }
static inline int reader_vc1_drain(struct reader_vc1_frames *p, reader_es_sink sink, void *opaque)
{
	while (p->used >= 9) {
		const unsigned char *d = p->data;
		size_t header = 9U + d[8], packet = (size_t)d[4] * 256 + d[5], end;
		uint64_t pts = READER_NO_PTS;
		int result;
		if (!reader_vc1_pes_prefix(d) || (d[6] & 0xc0) != 0x80) return -EPROTO;
		if (packet && packet + 6 < header) return -EPROTO;
		if (p->used < header) return 0;
		if (packet) end = packet + 6;
		else {
			for (end = p->scan > header ? p->scan : header; end + 4 <= p->used; end++)
				if (reader_vc1_pes_prefix(d + end)) break;
			if (end + 4 > p->used) {
				p->scan = p->used > 3 ? p->used - 3 : 0;
				return p->used > HIDVB_QUEUE_BYTES + header ? -EMSGSIZE : 0;
			}
		}
		if (end - header > HIDVB_QUEUE_BYTES) return -EMSGSIZE;
		if (p->used < end) return 0;
		if (d[7] & 0x80) {
			const unsigned char *t = d + 9;
			if (d[8] < 5 || !(t[0] & 1) || !(t[2] & 1) || !(t[4] & 1)) return -EPROTO;
			pts = ((uint64_t)(t[0] & 14) << 29) | ((uint64_t)t[1] << 22) |
				((uint64_t)(t[2] & 254) << 14) | ((uint64_t)t[3] << 7) | (t[4] >> 1);
		}
		result = sink(opaque, d + header, end - header, pts);
		if (result) return result;
		p->used -= end; p->scan = 0; memmove(p->data, p->data + end, p->used);
	}
	return 0;
}
#endif
