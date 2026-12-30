/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SESSION_CONTRACT_H
#define READER_SESSION_CONTRACT_H
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "decoder-abi.h"
static int reader_window_pixels(const struct hidvb_rect *rect, unsigned width, unsigned height, struct hidvb_rect *out)
{
	if (!width || !height || width > 8192 || height > 8192 || rect->left > 720 || rect->top > 576 ||
	    rect->width > 720 || rect->height > 576 || (!rect->width != !rect->height) ||
	    (rect->width && rect->left + rect->width > 720) || (rect->height && rect->top + rect->height > 576)) return -ERANGE;
	out->left = (uint64_t)rect->left * width / 720;
	out->top = (uint64_t)rect->top * height / 576;
	out->width = (uint64_t)rect->width * width / 720;
	out->height = (uint64_t)rect->height * height / 576;
	return 0;
}
static int still_payload(unsigned char *data, size_t *length)
{
	size_t input = 0, output = 0;
	if (*length < 4) return -EINVAL;
	if (data[0] || data[1] || data[2] != 1 || data[3] < 0xe0 || data[3] > 0xef) return 0;
	while (input < *length) {
		size_t packet, header, remaining = *length - input;
		unsigned char *p = data + input;
		if (remaining < 9 || p[0] || p[1] || p[2] != 1 || p[3] < 0xe0 || p[3] > 0xef || (p[6] & 0xc0) != 0x80) return -EPROTO;
		packet = ((size_t)p[4] << 8) | p[5]; packet = packet ? packet + 6 : remaining;
		header = 9 + p[8];
		if (packet > remaining || header > packet) return -EPROTO;
		memmove(data + output, p + header, packet - header);
		output += packet - header; input += packet;
	}
	if (!output) return -EINVAL;
	*length = output; return 0;
}

#endif
