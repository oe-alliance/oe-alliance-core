// SPDX-License-Identifier: GPL-2.0-only
/*
 * MaxLinear MxL248 DVB-C tuner and demodulator (Beacon UCA-BI60R)
 *
 * The chip belongs to the family of the MxL691/MxL692: the bus protocol comes from
 * the kernel's mxl692.c,
 *   Copyright (C) 2020 Brad Love <brad@nextdimension.cc>
 *   Copyright (c) 2016 MaxLinear, Inc. All rights reserved, released under GPL V2
 * Differences to the MxL692 of the kernel:
 *  - The MxL248 firmware counts its commands from the crystal setup on, so every
 *    command number is one higher, and the crystal is set by command instead of by
 *    register writes.
 *  - DVB-C (ITU-T J.83 annex A, 8 MHz) instead of ATSC and annex B.
 *  - The chip is never put to sleep, as in the factory driver.
 *
 * The firmware is not free. The boot menu reads it from the box's own Android, see
 * exportVideoTee() in amlx3sd.py.
 */

#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <asm/unaligned.h>

#include "mxl248.h"

#define MXL248_SKU			2

/* the longest message the chip takes, with its two byte header */
#define MXL248_MAX_PACKET		58
#define MXL248_MEM_HEADER		6
#define MXL248_CMD_HEADER		2
#define MXL248_MSG_HEADER		8

#define MXL248_FW_HEADER		16
#define MXL248_FW_SEGMENT_HEADER	8
#define MXL248_FW_MAX_SIZE		76000

/* first byte of every message */
#define MXL248_MEM_READ			0xfb
#define MXL248_MEM_WRITE		0xfc
#define MXL248_CMD_READ			0xfd
#define MXL248_CMD_WRITE		0xfe

/* registers */
#define MXL248_REG_CPU_RESET		0x70000018
#define MXL248_REG_SKU			0x70000188
#define MXL248_REG_I2C_OVERRIDE		0x80000100
#define MXL248_REG_REGULATOR		0x90000000
#define MXL248_REG_DIGITAL_REGULATOR	0x90000018
#define MXL248_REG_LOOPTHROUGH		0x9001014c
#define MXL248_REG_PADS			0x9004000c

/* commands */
#define MXL248_CMD_XTAL_SET		0
#define MXL248_CMD_DEMOD_TYPE_SET	1
#define MXL248_CMD_MPEG_OUT_SET		2
#define MXL248_CMD_POWERMODE_SET	3
#define MXL248_CMD_VERSION_GET		8
#define MXL248_CMD_STATUS_GET		9
#define MXL248_CMD_TUNE_SET		11
#define MXL248_CMD_AGC_STATUS_GET	13
#define MXL248_CMD_QAM_PARAMS_SET	20
#define MXL248_CMD_QAM_RESTART_SET	21
#define MXL248_CMD_QAM_STATUS_GET	22
#define MXL248_CMD_QAM_ERRORS_GET	23

struct mxl248_dev {
	struct dvb_frontend fe;
	struct i2c_adapter *i2c;
	struct mutex lock;	/* one command and its answer at a time */
	u8 addr;
	u8 seqnum;
	bool ts_parallel;
	bool ready;
};

static int mxl248_xfer(struct mxl248_dev *dev, u8 *buf, u16 len, u16 flags)
{
	struct i2c_msg msg = { .addr = dev->addr, .flags = flags, .buf = buf, .len = len };
	int ret = i2c_transfer(dev->i2c, &msg, 1);

	if (ret == 1)
		return 0;
	return ret < 0 ? ret : -EREMOTEIO;
}

/* messages and firmware are big endian, the chip takes and gives whole little endian words */
static void mxl248_swap(u8 *buf, u32 len)
{
	u32 i;

	for (i = 0; i < len; i += 4)
		put_unaligned_le32(get_unaligned_be32(buf + i), buf + i);
}

static int mxl248_mem_write(struct mxl248_dev *dev, u32 addr, const u8 *data, u32 len)
{
	u8 buf[MXL248_MAX_PACKET];

	if (len > sizeof(buf) - MXL248_MEM_HEADER)
		return -EINVAL;
	buf[0] = MXL248_MEM_WRITE;
	buf[1] = len + sizeof(u32);
	put_unaligned_le32(addr, buf + 2);
	memcpy(buf + MXL248_MEM_HEADER, data, len);
	return mxl248_xfer(dev, buf, len + MXL248_MEM_HEADER, 0);
}

static int mxl248_reg_write(struct mxl248_dev *dev, u32 addr, u32 val)
{
	u8 data[4];

	put_unaligned_le32(val, data);
	return mxl248_mem_write(dev, addr, data, sizeof(data));
}

static int mxl248_reg_read(struct mxl248_dev *dev, u32 addr, u32 *val)
{
	u8 buf[MXL248_MEM_HEADER] = { MXL248_MEM_READ, sizeof(u32) };
	int ret;

	put_unaligned_le32(addr, buf + 2);
	ret = mxl248_xfer(dev, buf, sizeof(buf), 0);
	if (!ret)
		ret = mxl248_xfer(dev, buf, sizeof(u32), I2C_M_RD);
	if (!ret)
		*val = get_unaligned_le32(buf);
	return ret;
}

static int mxl248_reg_update(struct mxl248_dev *dev, u32 addr, u32 mask, u32 val)
{
	u32 old;
	int ret = mxl248_reg_read(dev, addr, &old);

	if (ret)
		return ret;
	return mxl248_reg_write(dev, addr, (old & ~mask) | val);
}

/* over the message as it is before mxl248_swap(), with the checksum field zero */
static u32 mxl248_checksum(const u8 *buf, u32 len)
{
	u32 i, sum = 0;

	for (i = 0; i < len; i += 4)
		sum += get_unaligned_be32(buf + i);
	return sum ^ 0xdeadbeef;
}

/*
 * A message: command, sequence number, payload size, status, checksum (big endian),
 * payload padded to whole words. wait_ms: before the first read of the answer.
 */
static int mxl248_command(struct mxl248_dev *dev, u8 cmd, const void *tx, u8 tx_len,
			  void *rx, u8 rx_len, unsigned int wait_ms)
{
	u8 packet[MXL248_CMD_HEADER + ALIGN(MXL248_MAX_PACKET, 4)] __aligned(4);
	u8 msg[ALIGN(MXL248_MAX_PACKET, 4)] __aligned(4) = {};
	u32 len = ALIGN(MXL248_MSG_HEADER + tx_len, 4);
	u32 answer = ALIGN(MXL248_MSG_HEADER + rx_len, 4);
	u32 checksum, i;
	int ret, tries;
	u8 seqnum;

	if (len > MXL248_MAX_PACKET - MXL248_CMD_HEADER ||
	    answer > MXL248_MAX_PACKET - MXL248_CMD_HEADER)
		return -EINVAL;

	mutex_lock(&dev->lock);

	seqnum = dev->seqnum;
	dev->seqnum = seqnum == 0xff ? 1 : seqnum + 1;	/* 0: no answer yet */

	msg[0] = cmd;
	msg[1] = seqnum;
	msg[2] = tx_len;
	if (tx_len)
		memcpy(msg + MXL248_MSG_HEADER, tx, tx_len);
	put_unaligned_be32(mxl248_checksum(msg, len), msg + 4);
	mxl248_swap(msg, len);

	packet[0] = MXL248_CMD_WRITE;
	packet[1] = len;
	memcpy(packet + MXL248_CMD_HEADER, msg, len);
	ret = mxl248_xfer(dev, packet, len + MXL248_CMD_HEADER, 0);
	if (ret)
		goto out;

	if (wait_ms)
		msleep(wait_ms);

	for (tries = 40; tries; tries--) {
		packet[0] = MXL248_CMD_READ;
		packet[1] = 0;
		ret = mxl248_xfer(dev, packet, MXL248_CMD_HEADER, 0);
		for (i = 0; !ret && i < answer; i += 4)
			ret = mxl248_xfer(dev, msg + i, 4, I2C_M_RD);
		if (ret)
			goto out;
		mxl248_swap(msg, answer);
		if (msg[1] || get_unaligned_be32(msg + 4))
			break;
		usleep_range(1000, 2000);
	}
	if (!tries) {
		ret = -ETIMEDOUT;
		goto out;
	}

	checksum = get_unaligned_be32(msg + 4);
	put_unaligned_be32(0, msg + 4);
	if (msg[3] || msg[0] != cmd || msg[1] != seqnum || msg[2] != rx_len ||
	    checksum != mxl248_checksum(msg, answer)) {
		dev_dbg(&dev->i2c->dev, "mxl248: bad answer %*ph to command %u\n", 8, msg, cmd);
		ret = -EREMOTEIO;
		goto out;
	}
	if (rx_len)
		memcpy(rx, msg + MXL248_MSG_HEADER, rx_len);
out:
	mutex_unlock(&dev->lock);
	if (ret)
		dev_dbg(&dev->i2c->dev, "mxl248: command %u: error %d\n", cmd, ret);
	return ret;
}

/* A firmware segment: 0x53, length (24 bit), address, data. Returns its end or an error. */
static int mxl248_write_segment(struct mxl248_dev *dev, const struct firmware *fw, u32 pos)
{
	const u32 chunk_max = MXL248_MAX_PACKET - MXL248_MEM_HEADER;
	u8 chunk[MXL248_MAX_PACKET] __aligned(4);
	u32 addr, len, n;
	int ret;

	if (pos + MXL248_FW_SEGMENT_HEADER > fw->size || fw->data[pos] != 0x53)
		return -EINVAL;
	len = ALIGN(get_unaligned_be32(fw->data + pos) & 0xffffff, 4);
	addr = get_unaligned_be32(fw->data + pos + 4);
	pos += MXL248_FW_SEGMENT_HEADER;

	while (len) {
		n = min(len, chunk_max);
		memset(chunk, 0, sizeof(chunk));
		if (pos >= fw->size)
			return -EINVAL;
		/* the last segment may end within a word */
		memcpy(chunk, fw->data + pos, min_t(u32, n, fw->size - pos));
		mxl248_swap(chunk, n);
		ret = mxl248_mem_write(dev, addr, chunk, n);
		if (ret)
			return ret;
		addr += n;
		pos += n;
		len -= n;
	}
	return pos;
}

static int mxl248_load_firmware(struct mxl248_dev *dev)
{
	static const u8 magic[] = { 0x4d, 0x31, 0x10, 0x02, 0x40, 0x00, 0x00, 0x80 };
	const struct firmware *fw;
	u8 sum = 0, status[4];
	u32 i;
	int ret;

	ret = request_firmware(&fw, MXL248_FIRMWARE, &dev->i2c->dev);
	if (ret) {
		dev_err(&dev->i2c->dev,
			"mxl248: no firmware %s, the boot menu copies it from Android\n",
			MXL248_FIRMWARE);
		return ret;
	}

	ret = -EINVAL;
	if (fw->size <= MXL248_FW_HEADER || fw->size > MXL248_FW_MAX_SIZE ||
	    memcmp(fw->data, magic, sizeof(magic)) ||
	    get_unaligned_be32(fw->data + 8) >> 8 != fw->size - MXL248_FW_HEADER)
		goto bad;
	for (i = MXL248_FW_HEADER; i < fw->size; i++)
		sum += fw->data[i];
	if (sum != fw->data[11])
		goto bad;

	ret = mxl248_write_segment(dev, fw, MXL248_FW_HEADER);	/* data */
	if (ret > 0)
		ret = mxl248_write_segment(dev, fw, ret);	/* code */
	if (ret < 0)
		goto bad;
	release_firmware(fw);

	ret = mxl248_reg_write(dev, MXL248_REG_CPU_RESET, 1);
	if (ret)
		return ret;
	msleep(100);
	ret = mxl248_command(dev, MXL248_CMD_STATUS_GET, NULL, 0, status, sizeof(status), 0);
	if (ret)
		dev_err(&dev->i2c->dev, "mxl248: the firmware does not start: %d\n", ret);
	return ret;
bad:
	release_firmware(fw);
	dev_err(&dev->i2c->dev, "mxl248: firmware download failed: %d\n", ret);
	return ret;
}

static int mxl248_reset(struct mxl248_dev *dev)
{
	u32 sku = 0;
	int ret;

	ret = mxl248_reg_write(dev, MXL248_REG_I2C_OVERRIDE, 2);
	if (!ret)
		ret = mxl248_reg_update(dev, MXL248_REG_PADS, 0x30600, 0x10200);
	if (!ret)
		ret = mxl248_reg_read(dev, MXL248_REG_SKU, &sku);
	if (!ret && sku != MXL248_SKU) {
		dev_err(&dev->i2c->dev, "mxl248: another chip (type %u)\n", sku);
		ret = -ENODEV;
	}
	return ret;
}

static int mxl248_start(struct mxl248_dev *dev)
{
	/* capacitance 26 pF, clock out, not divided, not shared, calibrated */
	static const u8 xtal[] = { 26, 1, 0, 0, 1 };
	static const u8 qam = 0, active = 1;
	/*
	 * parallel, most significant bit first, sync one bit wide, valid, sync and clock
	 * not inverted, no three wire mode, 54 MHz, drive strength of the four pins
	 */
	u8 mpeg_out[] = { dev->ts_parallel, 1, 0, 0, 0, 0, 0, 0, 3, 3, 3, 3 };
	u8 version[11];
	int ret;

	dev->seqnum = 1;
	ret = mxl248_reset(dev);
	/* one supply of 3.3 V, digital regulator at high current */
	if (!ret)
		ret = mxl248_reg_update(dev, MXL248_REG_REGULATOR, 0xff000000, 0x14000000);
	if (!ret)
		ret = mxl248_reg_update(dev, MXL248_REG_DIGITAL_REGULATOR, 0x800, 0x800);
	if (!ret)
		ret = mxl248_reg_update(dev, MXL248_REG_LOOPTHROUGH, 0x2000, 0);
	if (!ret)
		ret = mxl248_load_firmware(dev);
	if (!ret)
		ret = mxl248_command(dev, MXL248_CMD_XTAL_SET, xtal, sizeof(xtal), NULL, 0, 70);
	if (!ret)
		ret = mxl248_command(dev, MXL248_CMD_DEMOD_TYPE_SET, &qam, 1, NULL, 0, 0);
	if (!ret)
		ret = mxl248_command(dev, MXL248_CMD_POWERMODE_SET, &active, 1, NULL, 0, 0);
	if (!ret)
		ret = mxl248_command(dev, MXL248_CMD_MPEG_OUT_SET, mpeg_out, sizeof(mpeg_out),
				     NULL, 0, 0);
	if (ret) {
		dev_err(&dev->i2c->dev, "mxl248: start failed: %d\n", ret);
		return ret;
	}

	if (!mxl248_command(dev, MXL248_CMD_VERSION_GET, NULL, 0, version, sizeof(version), 0))
		dev_info(&dev->i2c->dev, "mxl248: firmware %u.%u.%u.%u-RC%u\n",
			 version[1], version[2], version[3], version[4], version[5]);
	dev->ready = true;
	return 0;
}

static int mxl248_init(struct dvb_frontend *fe)
{
	struct mxl248_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	c->strength.len = 1;
	c->strength.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	c->cnr.len = 1;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	return dev->ready ? 0 : mxl248_start(dev);
}

static int mxl248_set_frontend(struct dvb_frontend *fe)
{
	struct mxl248_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	/* frequency, "view" mode, 8 MHz */
	u8 tune[6] = { 0, 0, 0, 0, 0, 2 };
	/*
	 * annex A, modulation, spectrum inversion automatic, search range, spur canceller,
	 * symbol rate, symbol rate with QAM 256
	 */
	u8 qam[13] = { 1, 7, 2, 6, 1 };
	int ret;

	if (!dev->ready) {
		ret = mxl248_start(dev);
		if (ret)
			return ret;
	}

	switch (c->modulation) {
	case QAM_16:
		qam[1] = 0;
		break;
	case QAM_32:
		qam[1] = 4;
		break;
	case QAM_64:
		qam[1] = 1;
		break;
	case QAM_128:
		qam[1] = 5;
		break;
	case QAM_256:
		qam[1] = 2;
		break;
	default:	/* automatic */
		break;
	}
	put_unaligned_be32(c->frequency, tune);
	put_unaligned_be32(c->symbol_rate, qam + 5);
	put_unaligned_be32(c->symbol_rate, qam + 9);

	ret = mxl248_command(dev, MXL248_CMD_TUNE_SET, tune, sizeof(tune), NULL, 0, 0);
	if (ret)
		return ret;
	msleep(50);
	ret = mxl248_command(dev, MXL248_CMD_QAM_PARAMS_SET, qam, sizeof(qam), NULL, 0, 0);
	if (ret)
		return ret;
	return mxl248_command(dev, MXL248_CMD_QAM_RESTART_SET, NULL, 0, NULL, 0, 0);
}

static int mxl248_get_tune_settings(struct dvb_frontend *fe,
				    struct dvb_frontend_tune_settings *settings)
{
	settings->min_delay_ms = 1000;
	settings->step_size = 0;
	settings->max_drift = 0;
	return 0;
}

static int mxl248_read_signal_strength(struct dvb_frontend *fe, u16 *strength)
{
	struct mxl248_dev *dev = fe->demodulator_priv;
	u8 agc[5];	/* locked, gain, power in 1/100 dBm */
	int ret, percent;

	*strength = 0;
	if (!dev->ready)
		return 0;
	ret = mxl248_command(dev, MXL248_CMD_AGC_STATUS_GET, NULL, 0, agc, sizeof(agc), 0);
	if (ret)
		return ret;
	/* the scale of the factory driver: -110 dBm 0 %, -10 dBm 100 % */
	percent = clamp((s16)get_unaligned_be16(agc + 3) / 100 + 110, 0, 100);
	*strength = percent * 65535 / 100;
	return 0;
}

/*
 * Answer to QAM_STATUS_GET: annex, modulation, inversion, interleaver I and J, QAM, FEC
 * and MPEG locked, SNR in 1/10 dB, timing offset (16 bit each), carrier offset in Hz.
 */
static int mxl248_qam_status(struct mxl248_dev *dev, bool *locked, u16 *snr)
{
	u8 qam[16];
	int ret = mxl248_command(dev, MXL248_CMD_QAM_STATUS_GET, NULL, 0, qam, sizeof(qam), 0);

	if (ret)
		return ret;
	*locked = qam[5] && qam[6] && qam[7];
	*snr = get_unaligned_be16(qam + 8);
	return 0;
}

static int mxl248_read_status(struct dvb_frontend *fe, enum fe_status *status)
{
	struct mxl248_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	bool locked;
	u16 snr, strength;
	int ret;

	*status = 0;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	c->strength.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	if (!dev->ready)
		return 0;

	ret = mxl248_qam_status(dev, &locked, &snr);
	if (ret)
		return ret;
	if (locked) {
		*status = FE_HAS_SIGNAL | FE_HAS_CARRIER | FE_HAS_VITERBI | FE_HAS_SYNC |
			  FE_HAS_LOCK;
		c->cnr.stat[0].scale = FE_SCALE_DECIBEL;
		c->cnr.stat[0].svalue = snr * 100;
	}
	if (!mxl248_read_signal_strength(fe, &strength)) {
		c->strength.stat[0].scale = FE_SCALE_RELATIVE;
		c->strength.stat[0].uvalue = strength;
	}
	return 0;
}

static int mxl248_read_snr(struct dvb_frontend *fe, u16 *snr)
{
	struct mxl248_dev *dev = fe->demodulator_priv;
	bool locked = false;
	u16 tenths = 0;
	int ret = dev->ready ? mxl248_qam_status(dev, &locked, &tenths) : 0;

	/* 40 dB: 100 % */
	*snr = locked ? min_t(u32, tenths, 400) * 65535 / 400 : 0;
	return ret;
}

/*
 * Answer to QAM_ERRORS_GET, 32 bit each: corrected, uncorrected and all code words,
 * corrected bits, MPEG frames with errors, all MPEG frames, erasures.
 */
static int mxl248_errors(struct mxl248_dev *dev, u32 *bad, u32 *all)
{
	u8 counters[28];
	int ret;

	*bad = 0;
	*all = 0;
	if (!dev->ready)
		return 0;
	ret = mxl248_command(dev, MXL248_CMD_QAM_ERRORS_GET, NULL, 0, counters,
			     sizeof(counters), 0);
	if (!ret) {
		*bad = get_unaligned_be32(counters + 16);
		*all = get_unaligned_be32(counters + 20);
	}
	return ret;
}

static int mxl248_read_ber(struct dvb_frontend *fe, u32 *ber)
{
	u32 bad, all;
	int ret = mxl248_errors(fe->demodulator_priv, &bad, &all);

	/* percent of the MPEG frames, as in the factory driver */
	*ber = all ? div_u64((u64)bad * 100, all) : 0;
	return ret;
}

static int mxl248_read_ucblocks(struct dvb_frontend *fe, u32 *ucblocks)
{
	u32 all;

	return mxl248_errors(fe->demodulator_priv, ucblocks, &all);
}

static void mxl248_release(struct dvb_frontend *fe)
{
	kfree(fe->demodulator_priv);
}

static const struct dvb_frontend_ops mxl248_ops = {
	.delsys = { SYS_DVBC_ANNEX_A },
	.info = {
		.name			= "MaxLinear MxL248",
		.frequency_min_hz	= 44 * MHz,
		.frequency_max_hz	= 1002 * MHz,
		.frequency_stepsize_hz	= 62500,
		.symbol_rate_min	= 2000000,
		.symbol_rate_max	= 7200000,
		.caps = FE_CAN_QAM_16 | FE_CAN_QAM_32 | FE_CAN_QAM_64 | FE_CAN_QAM_128 |
			FE_CAN_QAM_256 | FE_CAN_QAM_AUTO | FE_CAN_FEC_AUTO |
			FE_CAN_INVERSION_AUTO,
	},
	.release		= mxl248_release,
	.init			= mxl248_init,
	.set_frontend		= mxl248_set_frontend,
	.get_tune_settings	= mxl248_get_tune_settings,
	.read_status		= mxl248_read_status,
	.read_signal_strength	= mxl248_read_signal_strength,
	.read_snr		= mxl248_read_snr,
	.read_ber		= mxl248_read_ber,
	.read_ucblocks		= mxl248_read_ucblocks,
};

struct dvb_frontend *mxl248_attach(const struct mxl248_config *cfg, struct i2c_adapter *i2c)
{
	struct mxl248_dev *dev;
	int ret;

	dev = kzalloc(sizeof(*dev), GFP_KERNEL);
	if (!dev)
		return NULL;
	dev->i2c = i2c;
	dev->addr = cfg->i2c_address;
	dev->ts_parallel = cfg->ts_parallel;
	mutex_init(&dev->lock);
	dev->fe.ops = mxl248_ops;
	dev->fe.demodulator_priv = dev;

	/* the firmware follows with the first use: this only looks for the chip */
	ret = mxl248_reset(dev);
	if (ret) {
		dev_info(&i2c->dev, "mxl248: no MxL248 at 0x%02x (%d)\n", dev->addr, ret);
		kfree(dev);
		return NULL;
	}
	dev_info(&i2c->dev, "mxl248: MaxLinear MxL248 at 0x%02x\n", dev->addr);
	return &dev->fe;
}
