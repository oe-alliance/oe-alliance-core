/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_CHROMA_H
#define READER_CHROMA_H
#include <stddef.h>
#include <stdint.h>

/* The hardware decodes 4:2:0 with 8 bit, HEVC also with 10 bit. Professional feeds use 4:2:2: find that out from
 * the headers of the stream before the first picture. */
enum { READER_CHROMA_UNKNOWN = -1, READER_CHROMA_HARDWARE, READER_CHROMA_SOFTWARE };

struct reader_bits { const uint8_t *data; size_t length, byte; unsigned bit, zeros; int error; };

static inline unsigned reader_bit(struct reader_bits *b)
{
	unsigned value;
	if (!b->bit && b->zeros >= 2 && b->byte < b->length && b->data[b->byte] == 3) { b->byte++; b->zeros = 0; }
	if (b->byte >= b->length) { b->error = 1; return 0; }
	value = (b->data[b->byte] >> (7 - b->bit)) & 1;
	if (++b->bit == 8) { b->bit = 0; b->zeros = b->data[b->byte] ? 0 : b->zeros + 1; b->byte++; }
	return value;
}
static inline uint32_t reader_bits(struct reader_bits *b, unsigned count)
{ uint32_t value = 0; while (count--) value = value << 1 | reader_bit(b); return value; }
static inline uint32_t reader_golomb(struct reader_bits *b)
{
	unsigned zeros = 0;
	while (!reader_bit(b)) if (b->error || ++zeros > 31) { b->error = 1; return 0; }
	return (1U << zeros) - 1 + reader_bits(b, zeros);
}

static inline int reader_chroma_h264(const uint8_t *data, size_t length)
{
	struct reader_bits b = {data, length, 0, 0, 0, 0};
	unsigned profile = reader_bits(&b, 8), chroma, luma_bits, chroma_bits;
	reader_bits(&b, 16); reader_golomb(&b);
	if (b.error) return READER_CHROMA_UNKNOWN;
	switch (profile) {
	case 100: case 110: case 122: case 244: case 44: case 83: case 86: case 118: case 128: case 138: case 139: case 134: case 135: break;
	default: return READER_CHROMA_HARDWARE;
	}
	chroma = reader_golomb(&b); if (chroma == 3) reader_bit(&b);
	luma_bits = reader_golomb(&b); chroma_bits = reader_golomb(&b);
	if (b.error || chroma > 3 || luma_bits > 6 || chroma_bits > 6) return READER_CHROMA_UNKNOWN;
	return chroma > 1 || luma_bits || chroma_bits ? READER_CHROMA_SOFTWARE : READER_CHROMA_HARDWARE;
}

static inline int reader_chroma_hevc(const uint8_t *data, size_t length)
{
	struct reader_bits b = {data, length, 0, 0, 0, 0};
	unsigned layers, i, profile[8], level[8], chroma, luma_bits, chroma_bits;
	reader_bits(&b, 4); layers = reader_bits(&b, 3); reader_bits(&b, 1);
	for (i = 0; i < 12; i++) reader_bits(&b, 8); /* general profile, tier and level */
	for (i = 0; i < layers; i++) { profile[i] = reader_bit(&b); level[i] = reader_bit(&b); }
	if (layers) for (i = layers; i < 8; i++) reader_bits(&b, 2);
	for (i = 0; i < layers; i++) {
		unsigned n = (profile[i] ? 11 : 0) + (level[i] ? 1 : 0);
		while (n--) reader_bits(&b, 8);
	}
	reader_golomb(&b); chroma = reader_golomb(&b); if (chroma == 3) reader_bit(&b);
	reader_golomb(&b); reader_golomb(&b);
	if (reader_bit(&b)) for (i = 0; i < 4; i++) reader_golomb(&b);
	luma_bits = reader_golomb(&b); chroma_bits = reader_golomb(&b);
	if (b.error || chroma > 3 || luma_bits > 8 || chroma_bits > 8) return READER_CHROMA_UNKNOWN;
	return chroma > 1 || luma_bits > 2 || chroma_bits > 2 ? READER_CHROMA_SOFTWARE : READER_CHROMA_HARDWARE;
}

/* codec: stream type of Enigma2. The last header in the data counts. */
static inline int reader_chroma(unsigned codec, const uint8_t *data, size_t length)
{
	int result = READER_CHROMA_UNKNOWN, found;
	size_t i;
	for (i = 0; i + 8 < length; i++) {
		const uint8_t *p = data + i;
		size_t rest = length - i;
		if (p[2] > 1) { i += 2; continue; }
		if (p[0] || p[1] || p[2] != 1) continue;
		found = READER_CHROMA_UNKNOWN;
		if (codec == 1 && (p[3] & 0x9f) == 7) found = reader_chroma_h264(p + 4, rest - 4);
		else if (codec == 7 && (p[3] & 0xfe) == 0x42) found = reader_chroma_hevc(p + 5, rest - 5);
		/* sequence extension; MPEG-1 has none and is always 4:2:0 */
		else if (!codec && p[3] == 0xb5 && (p[4] >> 4) == 1)
			found = ((p[5] >> 1) & 3) > 1 ? READER_CHROMA_SOFTWARE : READER_CHROMA_HARDWARE;
		if (found != READER_CHROMA_UNKNOWN) result = found;
	}
	return result;
}
#endif
