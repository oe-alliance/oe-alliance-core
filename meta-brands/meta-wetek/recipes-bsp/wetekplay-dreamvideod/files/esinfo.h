/*
 * esinfo.h - size, aspect, frame rate and scan type out of an MPEG-1/2 or
 * H.264 or HEVC elementary stream
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#ifndef ESINFO_H
#define ESINFO_H

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

struct StreamInfo
{
	unsigned int width = 0;
	unsigned int height = 0;
	/* display aspect ratio, 0:0 if the stream does not say */
	unsigned int darNum = 0;
	unsigned int darDen = 0;
	/* frames per 1000 s, 0 if unknown */
	unsigned int rate = 0;
	/* 1, 0, -1 if unknown */
	int progressive = -1;
	/* bits of a sample */
	unsigned int depth = 8;
	/* the pictures of the decoder are fields, half as high (HEVC) */
	bool fields = false;

	bool valid() const { return width && height; }
	bool operator==(const StreamInfo &o) const
	{
		return width == o.width && height == o.height &&
			darNum == o.darNum && darDen == o.darDen &&
			rate == o.rate && progressive == o.progressive &&
			depth == o.depth && fields == o.fields;
	}
	void setDar(uint64_t n, uint64_t d)
	{
		uint64_t g = n && d ? std::gcd(n, d) : 1;
		darNum = n / g;
		darDen = d / g;
	}
};

class BitReader
{
	const uint8_t *m_p;
	size_t m_bits, m_pos = 0;

public:
	BitReader(const uint8_t *p, size_t bytes) : m_p(p), m_bits(bytes * 8) {}
	bool ok() const { return m_pos <= m_bits; }
	unsigned int bit()
	{
		unsigned int v = m_pos < m_bits ? m_p[m_pos >> 3] >> (7 - (m_pos & 7)) & 1 : 0;
		m_pos++;
		return v;
	}
	uint32_t bits(unsigned int n)
	{
		uint32_t v = 0;
		while (n--)
			v = v << 1 | bit();
		return v;
	}
	void skip(size_t n) { m_pos += n; }
	uint32_t ue()
	{
		unsigned int zeros = 0;
		while (!bit()) {
			if (++zeros > 32 || !ok())
				return 0;
		}
		return zeros ? (1u << zeros) - 1 + bits(zeros) : 0;
	}
	int32_t se()
	{
		uint32_t v = ue();
		return v & 1 ? (int32_t)((v + 1) >> 1) : -(int32_t)(v >> 1);
	}
};

/* sample aspect ratios in the VUI of H.264 and HEVC */
static const uint16_t vuiSar[17][2] = {
	{ 0, 0 }, { 1, 1 }, { 12, 11 }, { 10, 11 }, { 16, 11 },
	{ 40, 33 }, { 24, 11 }, { 20, 11 }, { 32, 11 },
	{ 80, 33 }, { 18, 11 }, { 15, 11 }, { 64, 33 },
	{ 160, 99 }, { 4, 3 }, { 3, 2 }, { 2, 1 },
};

/* sequence parameter set of H.264, from the NAL header on */
inline bool parseH264Sps(const uint8_t *nal, size_t len, StreamInfo &info)
{
	/* without the emulation prevention bytes */
	std::vector<uint8_t> rbsp;
	rbsp.reserve(len);
	for (size_t i = 1; i < len; i++) {
		if (i + 1 < len && i >= 3 && nal[i] == 3 && !nal[i - 1] && !nal[i - 2])
			continue;
		rbsp.push_back(nal[i]);
	}
	BitReader r(rbsp.data(), rbsp.size());
	unsigned int profile = r.bits(8);
	r.skip(16);
	r.ue(); /* seq_parameter_set_id */
	unsigned int chroma = 1;
	bool separate = false;
	switch (profile) {
	case 100: case 110: case 122: case 244: case 44: case 83: case 86:
	case 118: case 128: case 138: case 139: case 134: case 135:
		chroma = r.ue();
		if (chroma == 3)
			separate = r.bit();
		r.ue();
		r.ue();
		r.bit();
		if (r.bit()) {
			for (int i = 0; i < (chroma != 3 ? 8 : 12); i++) {
				if (!r.bit())
					continue;
				int last = 8, next = 8;
				for (int j = 0; j < (i < 6 ? 16 : 64); j++) {
					if (next)
						next = (last + r.se() + 256) % 256;
					last = next ? next : last;
				}
			}
		}
	}
	r.ue(); /* log2_max_frame_num */
	unsigned int poc = r.ue();
	if (poc == 0) {
		r.ue();
	} else if (poc == 1) {
		r.bit();
		r.se();
		r.se();
		unsigned int n = r.ue();
		for (unsigned int i = 0; i < n && i < 256; i++)
			r.se();
	}
	r.ue(); /* max_num_ref_frames */
	r.bit();
	unsigned int mbw = r.ue() + 1, mbh = r.ue() + 1;
	bool frameMbsOnly = r.bit();
	if (!frameMbsOnly)
		r.bit();
	r.bit();
	unsigned int w = mbw * 16, h = mbh * 16 * (frameMbsOnly ? 1 : 2);
	if (r.bit()) {
		unsigned int cl = r.ue(), cr = r.ue(), ct = r.ue(), cb = r.ue();
		unsigned int ux = chroma == 1 || chroma == 2 ? 2 : 1;
		unsigned int uy = (chroma == 1 ? 2 : 1) * (frameMbsOnly ? 1 : 2);
		if (separate)
			uy = frameMbsOnly ? 1 : 2;
		if ((cl + cr) * ux < w && (ct + cb) * uy < h) {
			w -= (cl + cr) * ux;
			h -= (ct + cb) * uy;
		}
	}
	if (!r.ok() || w < 16 || h < 16 || w > 8192 || h > 8192)
		return false;

	StreamInfo i;
	i.width = w;
	i.height = h;
	i.progressive = frameMbsOnly;
	if (r.bit()) {
		unsigned int sn = 0, sd = 0;
		if (r.bit()) {
			unsigned int idc = r.bits(8);
			if (idc == 255) {
				sn = r.bits(16);
				sd = r.bits(16);
			} else if (idc < 17) {
				sn = vuiSar[idc][0];
				sd = vuiSar[idc][1];
			}
		}
		if (sn && sd)
			i.setDar((uint64_t)w * sn, (uint64_t)h * sd);
		if (r.bit())
			r.bit();
		if (r.bit()) {
			r.skip(4);
			if (r.bit())
				r.skip(24);
		}
		if (r.bit()) {
			r.ue();
			r.ue();
		}
		if (r.bit()) {
			uint32_t tick = r.bits(32), scale = r.bits(32);
			if (r.ok() && tick && scale) {
				/* a tick is a field */
				uint64_t rate = (uint64_t)scale * 1000 / (2 * (uint64_t)tick);
				if (rate >= 1000 && rate <= 120000)
					i.rate = rate;
			}
		}
	}
	info = i;
	return true;
}

/* st_ref_pic_set() of HEVC, 7.3.7: only to get behind it */
inline bool skipHevcRefPicSet(BitReader &r, unsigned int idx, std::vector<unsigned int> &counts)
{
	if (idx && r.bit()) {
		/* from the set before */
		unsigned int from = counts[idx - 1], n = 0;
		r.bit();
		r.ue();
		for (unsigned int i = 0; i <= from; i++) {
			if (r.bit() || r.bit())
				n++;
		}
		counts.push_back(n);
		return r.ok() && n <= 16;
	}
	unsigned int neg = r.ue(), pos = r.ue();
	if (neg > 16 || pos > 16)
		return false;
	for (unsigned int i = 0; i < neg + pos; i++) {
		r.ue();
		r.bit();
	}
	counts.push_back(neg + pos);
	return r.ok();
}

/* sequence parameter set of HEVC, from the NAL header on */
inline bool parseHevcSps(const uint8_t *nal, size_t len, StreamInfo &info)
{
	/* without the emulation prevention bytes */
	std::vector<uint8_t> rbsp;
	rbsp.reserve(len);
	for (size_t i = 2; i < len; i++) {
		if (i + 1 < len && i >= 4 && nal[i] == 3 && !nal[i - 1] && !nal[i - 2])
			continue;
		rbsp.push_back(nal[i]);
	}
	BitReader r(rbsp.data(), rbsp.size());
	r.skip(4);
	unsigned int sub = r.bits(3);
	r.bit();
	/* profile_tier_level() */
	r.skip(96);
	bool subProfile[8] = {}, subLevel[8] = {};
	for (unsigned int i = 0; i < sub; i++) {
		subProfile[i] = r.bit();
		subLevel[i] = r.bit();
	}
	if (sub)
		r.skip(2 * (8 - sub));
	for (unsigned int i = 0; i < sub; i++)
		r.skip((subProfile[i] ? 88 : 0) + (subLevel[i] ? 8 : 0));
	r.ue(); /* sps_seq_parameter_set_id */
	unsigned int chroma = r.ue();
	if (chroma == 3)
		r.bit();
	unsigned int w = r.ue(), h = r.ue();
	if (r.bit()) {
		unsigned int cl = r.ue(), cr = r.ue(), ct = r.ue(), cb = r.ue();
		unsigned int ux = chroma == 1 || chroma == 2 ? 2 : 1;
		unsigned int uy = chroma == 1 ? 2 : 1;
		if ((cl + cr) * ux < w && (ct + cb) * uy < h) {
			w -= (cl + cr) * ux;
			h -= (ct + cb) * uy;
		}
	}
	unsigned int depth = r.ue() + 8;
	r.ue();
	if (!r.ok() || w < 16 || h < 16 || w > 8192 || h > 8192 || depth > 16)
		return false;

	StreamInfo i;
	i.width = w;
	i.height = h;
	i.depth = depth;
	i.progressive = 1;
	info = i;

	/* the rest is only for the aspect ratio and the frame rate */
	unsigned int pocBits = r.ue() + 4;
	for (unsigned int k = r.bit() ? 0 : sub; k <= sub; k++) {
		r.ue();
		r.ue();
		r.ue();
	}
	for (int k = 0; k < 6; k++)
		r.ue();
	if (r.bit() && r.bit()) {
		/* scaling_list_data() */
		for (int size = 0; size < 4; size++) {
			for (int m = 0; m < 6; m += size == 3 ? 3 : 1) {
				if (!r.bit()) {
					r.ue();
					continue;
				}
				if (size > 1)
					r.se();
				for (int c = 0; c < (size ? 64 : 16); c++)
					r.se();
			}
		}
	}
	r.skip(2);
	if (r.bit()) {
		r.skip(8);
		r.ue();
		r.ue();
		r.bit();
	}
	unsigned int sets = r.ue();
	if (sets > 64)
		return true;
	std::vector<unsigned int> counts;
	for (unsigned int k = 0; k < sets; k++) {
		if (!skipHevcRefPicSet(r, k, counts))
			return true;
	}
	if (r.bit()) {
		unsigned int lt = r.ue();
		if (lt > 32)
			return true;
		r.skip(lt * (pocBits + 1));
	}
	r.skip(2);
	if (!r.ok() || !r.bit())
		return true;
	if (r.bit()) {
		unsigned int sn = 0, sd = 0, idc = r.bits(8);
		if (idc == 255) {
			sn = r.bits(16);
			sd = r.bits(16);
		} else if (idc < 17) {
			sn = vuiSar[idc][0];
			sd = vuiSar[idc][1];
		}
		if (sn && sd)
			i.setDar((uint64_t)w * sn, (uint64_t)h * sd);
	}
	if (r.bit())
		r.bit();
	if (r.bit()) {
		r.skip(4);
		if (r.bit())
			r.skip(24);
	}
	if (r.bit()) {
		r.ue();
		r.ue();
	}
	r.bit();
	/* field_seq_flag */
	i.fields = r.bit();
	r.bit();
	if (r.bit()) {
		for (int k = 0; k < 4; k++)
			r.ue();
	}
	if (r.bit()) {
		uint32_t tick = r.bits(32), scale = r.bits(32);
		if (tick && scale) {
			uint64_t rate = (uint64_t)scale * 1000 / tick;
			if (rate >= 1000 && rate <= 120000)
				i.rate = rate;
		}
	}
	if (!r.ok())
		return true;
	if (i.fields) {
		i.height *= 2;
		i.rate /= 2;
		i.progressive = 0;
		if (i.darDen)
			i.setDar(i.darNum, (uint64_t)i.darDen * 2);
	}
	info = i;
	return true;
}

/* finds the headers in the stream as it comes, in pieces of any size */
class EsScanner
{
public:
	enum Codec { NONE, MPEG12, H264, HEVC };

private:
	/* a sequence header with both matrices and its extensions, or an SPS */
	enum { UNIT_MAX = 512 };
	Codec m_codec = NONE;
	std::vector<uint8_t> m_unit;
	bool m_inUnit = false;
	uint32_t m_last = 0xffffffff;
	StreamInfo m_info, m_seq;
	bool m_mpeg2 = false, m_seqSeen = false;
	bool m_changed = false;

	void take(const StreamInfo &i)
	{
		if (!i.valid() || i == m_info)
			return;
		m_info = i;
		m_changed = true;
	}

	/* a sequence header counts once it is clear what follows it */
	void mpegSequenceDone()
	{
		if (!m_seqSeen)
			return;
		m_seqSeen = false;
		if (!m_mpeg2)
			m_seq.progressive = 1;
		take(m_seq);
	}

	void unit()
	{
		if (m_unit.empty())
			return;
		const uint8_t *p = m_unit.data();
		size_t n = m_unit.size();
		if (m_codec == H264) {
			StreamInfo i;
			if ((p[0] & 0x1f) == 7 && n > 4 && parseH264Sps(p, n, i))
				take(i);
			return;
		}
		if (m_codec == HEVC) {
			StreamInfo i;
			if (n > 16 && parseHevcSps(p, n, i))
				take(i);
			return;
		}
		if (p[0] == 0xb3 && n >= 8) {
			static const unsigned int rates[16] = {
				0, 23976, 24000, 25000, 29970, 30000, 50000, 59940, 60000,
			};
			m_seq = StreamInfo();
			m_seq.width = p[1] << 4 | p[2] >> 4;
			m_seq.height = (p[2] & 15) << 8 | p[3];
			m_seq.rate = rates[p[4] & 15];
			switch (p[4] >> 4) {
			case 2: m_seq.setDar(4, 3); break;
			case 3: m_seq.setDar(16, 9); break;
			case 4: m_seq.setDar(221, 100); break;
			}
			m_mpeg2 = false;
			m_seqSeen = true;
		} else if (p[0] == 0xb5 && n >= 7 && p[1] >> 4 == 1 && m_seqSeen) {
			m_mpeg2 = true;
			m_seq.progressive = p[2] >> 3 & 1;
			m_seq.width |= ((p[2] & 1) << 1 | p[3] >> 7) << 12;
			m_seq.height |= (p[3] >> 5 & 3) << 12;
			m_seq.rate = m_seq.rate * ((p[6] >> 5 & 3) + 1) / ((p[6] & 31) + 1);
		} else if (p[0] == 0xb8 || p[0] == 0x00) {
			mpegSequenceDone();
		}
	}

	bool wanted(uint8_t code) const
	{
		if (m_codec == H264)
			return (code & 0x9f) == 7;
		if (m_codec == HEVC)
			return code == 33 << 1;
		return code == 0xb3 || code == 0xb5 || code == 0xb8 || code == 0x00;
	}

public:
	void reset(Codec codec)
	{
		*this = EsScanner();
		m_codec = codec;
	}

	const StreamInfo &info() const { return m_info; }
	/* a new header since the last call */
	bool changed()
	{
		bool c = m_changed;
		m_changed = false;
		return c;
	}

	void feed(const uint8_t *p, size_t n)
	{
		if (m_codec == NONE)
			return;
		for (size_t i = 0; i < n; i++) {
			uint8_t b = p[i];
			if ((m_last & 0xffffff) == 1) {
				/* b is the first byte of a new unit, the start code
				 * before it no part of the last one */
				if (m_inUnit) {
					size_t cut = m_unit.size() < 3 ? m_unit.size() : 3;
					m_unit.resize(m_unit.size() - cut);
					unit();
				}
				m_unit.clear();
				m_inUnit = wanted(b);
			} else if (!m_inUnit) {
				/* on to the next possible start code: a byte above 1
				 * is not part of one */
				while (i + 1 < n && p[i] > 1 && p[i + 1] > 1)
					i++;
				b = p[i];
			}
			if (m_inUnit) {
				m_unit.push_back(b);
				if (m_unit.size() == UNIT_MAX) {
					unit();
					m_inUnit = false;
				}
			}
			m_last = m_last << 8 | b;
		}
	}
};

#endif
