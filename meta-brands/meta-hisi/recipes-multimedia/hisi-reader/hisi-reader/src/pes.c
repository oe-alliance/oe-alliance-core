/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <errno.h>
#include <string.h>
#include "pes.h"
enum { HEADER, FIXED, UNBOUNDED, RAW };

void reader_pes_reset(struct reader_pes *p)
{
	memset(p, 0, sizeof(*p));
	p->pts = READER_NO_PTS;
}

int reader_pes_append(struct reader_pes *p, const void *data, size_t length, uint64_t pts)
{
	if (length > sizeof(p->data) - p->used) return -ENOBUFS;
	memcpy(p->data + p->used, data, length);
	p->used += length;
	if (pts != READER_NO_PTS) p->pts = pts;
	return 0;
}

static int prefix(const unsigned char *p)
{
	return !p[0] && !p[1] && p[2] == 1 && (p[3] == 0xbd || (p[3] >= 0xc0 && p[3] <= 0xef));
}

static void consume(struct reader_pes *p, size_t length)
{
	p->used -= length;
	memmove(p->data, p->data + length, p->used);
}

int reader_pes_drain(struct reader_pes *p, reader_es_sink sink, void *opaque)
{
	for (;;) {
		size_t length;
		int result;
		if (!p->used) return 0;
		if (!p->detected) {
			if (p->used < 4) return 0;
			p->detected = 1;
			p->mode = prefix(p->data) ? HEADER : RAW;
		}
		if (p->mode == HEADER) {
			size_t packet, header;
			const unsigned char *t;
			if (p->used < 9) return 0;
			if (!prefix(p->data) || (p->data[6] & 0xc0) != 0x80) return -EPROTO;
			packet = ((size_t)p->data[4] << 8) | p->data[5];
			header = 9 + p->data[8];
			if (packet && packet + 6 < header) return -EPROTO;
			if (p->used < header) return 0;
			if (p->data[7] & 0x80) {
				if (p->data[8] < 5) return -EPROTO;
				t = p->data + 9;
				if (!(t[0] & 1) || !(t[2] & 1) || !(t[4] & 1)) return -EPROTO;
				p->pts = ((uint64_t)(t[0] & 0x0e) << 29) | ((uint64_t)t[1] << 22) |
					((uint64_t)(t[2] & 0xfe) << 14) | ((uint64_t)t[3] << 7) | (t[4] >> 1);
			}
			p->remaining = packet ? packet + 6 - header : 0;
			p->mode = packet ? FIXED : UNBOUNDED;
			consume(p, header);
			if (packet && !p->remaining) p->mode = HEADER;
			continue;
		}
		length = p->used;
		if (p->mode == FIXED && length > p->remaining) length = p->remaining;
		if (p->mode == UNBOUNDED) {
			/* Keep three bytes so a start code split across writes is recognized.
			 * Elementary-stream start codes (H264/MPEG2) aren't PES stream IDs. */
			for (length = 0; length + 4 <= p->used; length++)
				if (prefix(p->data + length)) break;
			if (!length && p->used >= 4 && prefix(p->data)) { p->mode = HEADER; continue; }
			if (length + 4 > p->used) length = p->used > 3 ? p->used - 3 : 0;
		}
		if (!length) return 0;
		result = sink(opaque, p->data, length, p->pts);
		if (result) return result;
		p->pts = READER_NO_PTS;
		consume(p, length);
		if (p->mode == FIXED) {
			p->remaining -= length;
			if (!p->remaining) p->mode = HEADER;
		}
	}
}
