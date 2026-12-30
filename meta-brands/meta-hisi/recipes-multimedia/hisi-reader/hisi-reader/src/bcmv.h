/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_BCMV_H
#define READER_BCMV_H
#include "vc1.h"

/* The VP6, VP8 and VP9 decoders and the ones of FFmpeg (64) take one SDK buffer as one picture. GStreamer writes a PES
 * header, then "BCMV", the length of this envelope and the picture (32 bit, big endian) and
 * two bytes, three for VP6. The length of the PES packet is 0 for large pictures and a start
 * code can be part of the picture, so only the length of the envelope counts.
 */
static inline int reader_bcmv_codec(unsigned codec) { return codec == 8 || codec == 9 || codec == 18 || codec == 64; }

/* A large VP9 picture comes in several PES packets: the first one with the envelope, the others with
 * a plain header of 9 bytes. Returns 1 when the picture is complete and in one piece, 0 for "wait".
 */
static inline int reader_bcmv_join(struct reader_vc1_frames *p, size_t header, size_t length)
{
	unsigned char *d = p->data;
	size_t packet = ((size_t)d[4] << 8) | d[5], end, have, next, from;
	/* no length: the picture was not split */
	if (!packet) return p->used >= header + length;
	if (packet + 6 <= header) return -EPROTO;
	for (end = packet + 6, have = end - header; have < length; end += packet + 6, have += packet + 6 - next) {
		const unsigned char *e = d + end;
		if (p->used < end + 9) return 0;
		packet = ((size_t)e[4] << 8) | e[5]; next = 9U + e[8];
		if (!reader_vc1_pes_prefix(e) || (e[6] & 0xc0) != 0x80 || packet + 6 <= next) return -EPROTO;
	}
	if (have != length) return -EPROTO;
	if (p->used < end) return 0;
	for (packet = (((size_t)d[4] << 8) | d[5]) + 6, from = packet, have = packet; from < end; from += packet) {
		const unsigned char *e = d + from;
		packet = (((size_t)e[4] << 8) | e[5]) + 6; next = 9U + e[8];
		memmove(d + have, e + next, packet - next); have += packet - next;
	}
	memmove(d + have, d + end, p->used - end); p->used -= end - have;
	/* in one piece from now on, the decoder may refuse it several times */
	d[4] = d[5] = 0;
	return 1;
}

static inline int reader_bcmv_drain(struct reader_vc1_frames *p, unsigned codec, reader_es_sink sink, void *opaque)
{
	const size_t envelope = codec == 18 ? 11 : 10;
	while (p->used >= 9) {
		const unsigned char *d = p->data, *t = d + 9, *e;
		size_t header = 9U + d[8], length;
		uint64_t pts = READER_NO_PTS;
		int result;
		if (reader_vc1_pes_prefix(d) && p->used < header + envelope) return 0;
		e = d + header;
		if (!reader_vc1_pes_prefix(d) || (d[6] & 0xc0) != 0x80 || memcmp(e, "BCMV", 4)) {
			/* rest of a picture that was cut off by a flush */
			for (length = 1; length + 4 <= p->used && !reader_vc1_pes_prefix(d + length); length++) ;
			p->used -= length; memmove(p->data, p->data + length, p->used);
			continue;
		}
		length = ((size_t)e[4] << 24) | ((size_t)e[5] << 16) | ((size_t)e[6] << 8) | e[7];
		if (length < envelope || length > HIDVB_QUEUE_BYTES) return -EMSGSIZE;
		result = reader_bcmv_join(p, header, length);
		if (result <= 0) return result;
		if ((d[7] & 0x80) && d[8] >= 5 && (t[0] & 1) && (t[2] & 1) && (t[4] & 1))
			pts = ((uint64_t)(t[0] & 14) << 29) | ((uint64_t)t[1] << 22) |
				((uint64_t)(t[2] & 254) << 14) | ((uint64_t)t[3] << 7) | (t[4] >> 1);
		if (length > envelope) {
			result = sink(opaque, e + envelope, length - envelope, pts);
			if (result) return result;
		}
		p->used -= header + length; memmove(p->data, p->data + header + length, p->used);
	}
	return 0;
}
#endif
