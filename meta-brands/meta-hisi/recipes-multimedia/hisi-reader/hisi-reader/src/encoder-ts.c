/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include "encoder-ts.h"

enum { PAT, PMT, VIDEO, AUDIO };
static const unsigned pids[] = {0, 0x1000, 0x100, 0x101};
/* the clock is behind the time stamps, a player has this long for the data of a picture */
#define PCR_LEAD (200 * 90)

static int send_bytes(int fd, const unsigned char *data, size_t count)
{
	while (count) {
		ssize_t n = write(fd, data, count);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0) return n ? -errno : -EIO;
		data += n;
		count -= n;
	}
	return 0;
}
static void ts_header(struct encoder_ts *m, unsigned char *p, unsigned stream, int first)
{
	p[0] = 0x47;
	p[1] = (first ? 0x40 : 0) | (pids[stream] >> 8);
	p[2] = pids[stream];
	p[3] = 0x10 | (m->continuity[stream]++ & 15);
}
static int send_section(struct encoder_ts *m, unsigned stream, const unsigned char *s, size_t len)
{
	unsigned char p[188];
	uint32_t crc = 0xffffffff;
	size_t i;
	unsigned bit;
	memset(p, 0xff, sizeof(p));
	ts_header(m, p, stream, 1);
	p[4] = 0;
	memcpy(p + 5, s, len);
	for (i = 0; i < len; i++) {
		crc ^= (uint32_t)s[i] << 24;
		for (bit = 0; bit < 8; bit++)
			crc = (crc << 1) ^ ((crc & 0x80000000) ? 0x04c11db7 : 0);
	}
	for (i = 0; i < 4; i++) p[5 + len + i] = crc >> (24 - 8 * i);
	return send_bytes(m->fd, p, sizeof(p));
}
static int tables(struct encoder_ts *m)
{
	const unsigned char pat[] = {0,0xb0,13,0,1,0xc1,0,0,0,1,0xf0,0};
	unsigned char pmt[] = {2,0xb0,23,0,1,0xc1,0,0,0xe1,0,0xf0,0,
		0x1b,0xe1,0,0xf0,0,0x0f,0xe1,1,0xf0,0};
	int ret = send_section(m, PAT, pat, sizeof(pat));
	if (ret) return ret;
	if (m->hevc) pmt[12] = 0x24;
	if (!m->audio) pmt[2] -= 5;
	return send_section(m, PMT, pmt, m->audio ? sizeof(pmt) : sizeof(pmt) - 5);
}
int encoder_ts_frame(struct encoder_ts *m, int audio, int key, const unsigned char *data,
		size_t length, uint64_t pts)
{
	unsigned char batch[188 * 32], h[14] = {0,0,1,0,0,0,0x80,0,0};
	size_t used = 0, header = 9;
	uint64_t clock = pts - PCR_LEAD;
	int first = 1, ret;
	if (!length || !data) return -EINVAL;
	if (!m->have_tables || key || (!audio && pts != ENCODER_TS_NO_PTS && pts - m->last_tables >= 9000)) {
		ret = tables(m);
		if (ret) return ret;
		m->have_tables = 1;
		m->last_tables = pts;
	}
	h[3] = audio ? 0xc0 : 0xe0;
	if (pts != ENCODER_TS_NO_PTS) {
		h[7] = 0x80; h[8] = 5;
		h[9] = 0x21 | ((pts >> 29) & 14);
		h[10] = pts >> 22; h[11] = 1 | ((pts >> 14) & 0xfe);
		h[12] = pts >> 7; h[13] = 1 | ((pts << 1) & 0xfe);
		header = sizeof(h);
	}
	if (audio) {
		size_t plen = length + header - 6;
		if (plen > 65535) return -EMSGSIZE;
		h[4] = plen >> 8; h[5] = plen;
	}
	while (length) {
		unsigned char *p = batch + used, *out;
		int pcr = first && !audio && pts != ENCODER_TS_NO_PTS;
		int access = first && key;
		size_t room = pcr ? 176 : access ? 182 : 184;
		size_t take = length < room - header ? length : room - header;
		size_t stuffing = 184 - header - take;
		ts_header(m, p, audio ? AUDIO : VIDEO, first);
		if (stuffing) {
			p[3] |= 0x20;
			p[4] = stuffing - 1;
			if (stuffing > 1) {
				p[5] = (pcr ? 0x10 : 0) | (access ? 0x40 : 0);
				memset(p + 6, 0xff, stuffing - 2);
			}
			if (pcr) {
				p[6] = clock >> 25; p[7] = clock >> 17; p[8] = clock >> 9;
				p[9] = clock >> 1; p[10] = ((clock & 1) << 7) | 0x7e; p[11] = 0;
			}
		}
		out = p + 4 + stuffing;
		if (header) memcpy(out, h, header);
		memcpy(out + header, data, take);
		data += take; length -= take; header = 0; first = 0; used += 188;
		if (!length || used == sizeof(batch)) {
			ret = send_bytes(m->fd, batch, used);
			if (ret) return ret;
			used = 0;
		}
	}
	return 0;
}
