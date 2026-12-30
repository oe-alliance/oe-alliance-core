/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_DECODER_PES_H
#define HIDVB_DECODER_PES_H
/* Optional hint only. Full fragmented PES assembly belongs to the reader. */
static bool hidvb_pes_pts(const unsigned char *data, size_t length, u64 *pts)
{
	const unsigned char *p;
	if (length < 14 || data[0] || data[1] || data[2] != 1 ||
	    (data[6] & 0xc0) != 0x80 || !(data[7] & 0x80) || data[8] < 5)
		return false;
	p = data + 9;
	if (!(p[0] & 1) || !(p[2] & 1) || !(p[4] & 1) ||
	    ((p[0] >> 4) != 2 && (p[0] >> 4) != 3))
		return false;
	*pts = ((u64)(p[0] & 0x0e) << 29) | ((u64)p[1] << 22) |
		((u64)(p[2] & 0xfe) << 14) | ((u64)p[3] << 7) | (p[4] >> 1);
	return true;
}
#endif
