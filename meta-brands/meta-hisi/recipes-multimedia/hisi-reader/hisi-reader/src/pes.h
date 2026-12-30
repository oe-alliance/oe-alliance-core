/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_PES_H
#define READER_PES_H
#include <stddef.h>
#include <stdint.h>
#define READER_PES_CAPACITY 32768U
#define READER_NO_PTS UINT64_MAX
typedef int (*reader_es_sink)(void *opaque, const unsigned char *data, size_t length, uint64_t pts90k);
struct reader_pes {
	unsigned char data[READER_PES_CAPACITY];
	size_t used, remaining;
	unsigned mode, detected;
	uint64_t pts;
};
void reader_pes_reset(struct reader_pes *parser);
int reader_pes_append(struct reader_pes *parser, const void *data, size_t length, uint64_t pts);
int reader_pes_drain(struct reader_pes *parser, reader_es_sink sink, void *opaque);
#endif
