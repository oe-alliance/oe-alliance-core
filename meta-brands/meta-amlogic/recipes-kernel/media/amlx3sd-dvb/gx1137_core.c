// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * NationalChip GX1137 DVB-S/S2/S2X demodulator
 *
 * Copyright (C) 2026 atvcaptain <openatv@gmail.com>
 *
 * A relative of the GX1133: the DVB registers and their use are those of the driver
 *	gx1133.c, Copyright (C) 2014 Luis Alves <ljalvs@gmail.com> and Davin Zhang
 * New are the 32-bit addresses, clocks, pins and memory of the chip, the DiSEqC unit with
 * its own registers, the finer noise values and the switch of the LNB supply at a pin of
 * the chip. These parts are written after a recording of the I2C traffic by FARES3NZI and,
 * for what is not in it (DiSEqC, LNB, small symbol rates, scale of the noise values), after
 * the use of the registers in the driver of the maker. No code of that driver is in here.
 */

#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <asm/unaligned.h>
#include <media/dvb_math.h>

#include "gx1137.h"

/* ---- register addresses: 0x8000pprr, a page and a register of 8 bits ---- */
#define GX_BASE			0x80000000
#define GX_32BIT		0x00000001	/* four bytes at once */

#define GX_ID			0x8100003c
#define GX_ID_GX1137		0x0131		/* upper half, "Pavo131" */
#define GX_CLOCK		0x81000004

#define GX_GPIO_OUT		0x84000004	/* a set bit: pin is an output */
#define GX_GPIO_HIGH		0x84000014
#define GX_GPIO_LOW		0x84000018
#define GX_PIN_LNB		BIT(11)		/* LNB supply */

#define GX_I2C_MODE		0xff90
#define   GX_TS_OFF		BIT(7)
#define GX_TS_PIN(n)		(0xffc8 + (n))	/* two pins each */
#define GX_CHIP_ID		0xfff0
#define GX_MEM_RESULT		0xfffd
#define   GX_MEM_OK		0x77
#define GX_MEM_CTRL		0xfffe

#define GX_DISEQC_MODE		0xff70
#define   GX_DISEQC_CMD		GENMASK(2, 0)	/* 1 tone, 2/3 burst A/B, 4 message */
#define   GX_DISEQC_LEN		GENMASK(5, 3)
#define   GX_DISEQC_18V		BIT(6)
#define GX_DISEQC_INT		0xff76
#define   GX_DISEQC_DONE	BIT(4)
#define GX_DISEQC_DATA		0xff80

/* written by the program in the chip, they stay as they are if its memory test failed */
#define GX_SNR_S		0x0fe5		/* DVB-S: 16 bits, 1/512 dB */
#define GX_NOISE_S2		0x0fe7		/* DVB-S2: 16 bits, 32768 = 0 dB */

#define GX_RST			0xf230
#define GX_ALL_OK		0xf231
#define   GX_OK_AGC		0x01
#define   GX_OK_CARRIER		0x15
#define   GX_OK_FEC		0x75
#define GX_MODULE_RST		0xf234
#define   GX_RST_DISEQC		BIT(6)
#define GX_AUTO_RST		0xf236
#define GX_AGC_SPEED		0xf240
#define GX_AGC_OUT		0xf242
#define GX_AGC_MODE		0xf246
#define GX_BCS_BND4		0xf254
#define GX_BCS_RST		0xf256
#define GX_BCS_OUT_ADDR		0xf258
#define GX_BCS_FS		0xf25c
#define GX_BCS_FS_FILT		0xf261
#define GX_BCS_FS_THD		0xf26c
#define GX_SYMBOL_L		0xf273
#define GX_SYMBOL_H		0xf274
#define GX_FC_OFFSET_L		0xf275
#define GX_FC_OFFSET_H		0xf276
#define GX_TIM_LOOP_BW		0xf279
#define GX_BW_CTRL2		0xf287
#define GX_NOISE		0xf292		/* 12 bits, 2048 = 0 dB; also in the GX1133 */
#define GX_PLS_H		0xf296
#define   GX_PLS_AUTO		(BIT(6) | BIT(5))	/* while it looks for the signal */
#define GX_PLS_M		0xf29b
#define GX_PLS_L		0xf29c
#define GX_ISI			0xf2a5
#define GX_ISI_CTRL		0xf2a7
#define GX_RS_CTRL		0xf2d0
#define GX_RS_ERRORS		0xf2d1
#define GX_PKT_LEN		0xf2e3
#define GX_CRC_ERRORS		0xf2ec
#define GX_MODU_MODE		0xf2ee
#define GX_S2_MODE_CODE		0xf21f	/* PLS code: MODCOD, short frames, pilots; bit 7 S2X */
#define GX_CA_CTRL		0xf2fa

#define GX_LOW_RATE		5000	/* kS/s: up to here the tuner is set beside the signal */
#define GX_LOW_OFFSET		3000	/* kHz */
#define GX_TIMEOUT		(5 * HZ)

enum gx1137_op {
	GX_OP_WRITE,
	GX_OP_CHANGE,		/* read, then write */
	GX_OP_READ,
	GX_OP_WAIT,
};

struct gx1137_step {
	u32 reg;		/* from 0x80000000: one of the 32-bit registers */
	u32 val;		/* GX_OP_WAIT: ms */
	u8 op;
	u8 count;
};

#include "gx1137_init.h"

/* serial: data, clock, valid and sync; the other pins low */
static const u8 gx1137_ts_on[] = { 0x90, 0xff, 0xff, 0xff, 0xf8, 0xfa };

struct gx1137 {
	struct dvb_frontend fe;
	struct i2c_adapter *i2c;
	u8 addr;
	bool started;
	bool program;		/* the one in the chip runs: memory test passed */
	bool locked;		/* set up for the signal it found */
	unsigned long since;	/* start of the search */
	int cnr;		/* DVB-S: mean of the last values, 1/1000 dB */
};

/* AGC value and signal strength (0xffff = 100 %), those of the GX1133 */
static const struct {
	u16 raw;
	u16 level;
} gx1137_agc[] = {
	{ 0xfff, 0x3333 }, { 0x778, 0x4ccc }, { 0x621, 0x6666 }, { 0x55c, 0x7fff },
	{ 0x40e, 0x9999 }, { 0x343, 0xb332 }, { 0x2b7, 0xcccc }, { 0x231, 0xe665 },
	{ 0x1a1, 0xffff },
};

/* ---- access ---- */

static int gx1137_send(struct gx1137 *priv, u32 reg, const u8 *data, int len)
{
	u8 buf[12];
	struct i2c_msg msg = { .addr = priv->addr, .buf = buf, .len = 4 + len };
	int ret;

	if (WARN_ON(len > 8))
		return -EINVAL;
	put_unaligned_be32(reg, buf);
	memcpy(buf + 4, data, len);
	ret = i2c_transfer(priv->i2c, &msg, 1);
	if (ret == 1)
		return 0;
	dev_warn(&priv->i2c->dev, "gx1137: writing 0x%08x failed: %d\n", reg, ret);
	return ret < 0 ? ret : -EIO;
}

/* Address and data in two transfers, as the chip gets them from its maker's driver. */
static int gx1137_receive(struct gx1137 *priv, u32 reg, u8 *data, int len)
{
	u8 buf[4];
	struct i2c_msg wr = { .addr = priv->addr, .buf = buf, .len = 4 };
	struct i2c_msg rd = { .addr = priv->addr, .flags = I2C_M_RD, .buf = data, .len = len };
	int ret;

	put_unaligned_be32(reg, buf);
	ret = i2c_transfer(priv->i2c, &wr, 1);
	if (ret == 1)
		ret = i2c_transfer(priv->i2c, &rd, 1);
	if (ret == 1)
		return 0;
	dev_warn(&priv->i2c->dev, "gx1137: reading 0x%08x failed: %d\n", reg, ret);
	return ret < 0 ? ret : -EIO;
}

static int gx1137_wr32(struct gx1137 *priv, u32 reg, u32 val)
{
	u8 buf[4];

	put_unaligned_le32(val, buf);
	return gx1137_send(priv, reg | GX_32BIT, buf, 4);
}

static int gx1137_rd32(struct gx1137 *priv, u32 reg, u32 *val)
{
	u8 buf[4];
	int ret = gx1137_receive(priv, reg | GX_32BIT, buf, 4);

	if (!ret)
		*val = get_unaligned_le32(buf);
	return ret;
}

static int gx1137_wr(struct gx1137 *priv, u16 reg, u8 val)
{
	return gx1137_send(priv, GX_BASE | reg, &val, 1);
}

static int gx1137_rd(struct gx1137 *priv, u16 reg)
{
	u8 val;
	int ret = gx1137_receive(priv, GX_BASE | reg, &val, 1);

	return ret ? ret : val;
}

/* two registers, the lower half first */
static int gx1137_rd16(struct gx1137 *priv, u16 reg)
{
	int lo = gx1137_rd(priv, reg), hi;

	if (lo < 0)
		return lo;
	hi = gx1137_rd(priv, reg + 1);
	return hi < 0 ? hi : hi << 8 | lo;
}

static int gx1137_set(struct gx1137 *priv, u16 reg, u8 mask, u8 val)
{
	int old = gx1137_rd(priv, reg);

	return old < 0 ? old : gx1137_wr(priv, reg, (old & ~mask) | val);
}

static int gx1137_steps(struct gx1137 *priv, const struct gx1137_step *step, int count)
{
	int i, ret = 0;
	bool wide;
	u32 old;

	for (; count && ret >= 0; count--, step++) {
		if (step->op == GX_OP_WAIT) {
			usleep_range(step->val * 1000, step->val * 1000 + 1000);
			continue;
		}
		wide = step->reg >= GX_BASE;
		for (i = 0; i < step->count && ret >= 0; i++) {
			if (step->op != GX_OP_WRITE)
				ret = wide ? gx1137_rd32(priv, step->reg, &old) :
					gx1137_rd(priv, step->reg);
			if (step->op != GX_OP_READ && ret >= 0)
				ret = wide ? gx1137_wr32(priv, step->reg, step->val) :
					gx1137_wr(priv, step->reg, step->val);
		}
	}
	return min(ret, 0);
}

/* ---- start ---- */

static int gx1137_ts(struct gx1137 *priv, bool on)
{
	int i, ret = 0;

	for (i = 0; i < ARRAY_SIZE(gx1137_ts_on) && !ret; i++)
		ret = gx1137_wr(priv, GX_TS_PIN(i), on ? gx1137_ts_on[i] : 0xee);
	return ret ? ret : gx1137_set(priv, GX_I2C_MODE, GX_TS_OFF, on ? 0 : GX_TS_OFF);
}

/* read, write the value */
static int gx1137_change(struct gx1137 *priv, u16 reg, u8 val)
{
	int old = gx1137_rd(priv, reg);

	return old < 0 ? old : gx1137_wr(priv, reg, val);
}

static int gx1137_write_index(struct gx1137 *priv, u8 index, bool last)
{
	int i, val, ret = gx1137_wr(priv, 0xf224, index);

	if (!ret)
		ret = gx1137_change(priv, 0xf225, 0x5f);
	if (!ret)
		ret = gx1137_wr(priv, 0xf225, 0x4f);
	if (ret || last)
		return ret;
	for (i = 0; i < 10; i++) {
		val = gx1137_rd(priv, 0xf225);
		if (val < 0)
			return val;
		if (val & BIT(7))
			break;
	}
	ret = gx1137_wr(priv, 0xf225, val);
	return ret ? ret : gx1137_change(priv, 0xf225, val);
}

/* the chip tests its memory and then starts a program, which also measures the noise */
static int gx1137_memory(struct gx1137 *priv)
{
	int i, ret, val;

	ret = gx1137_change(priv, GX_MEM_CTRL, 0x40);
	if (!ret)
		ret = gx1137_change(priv, GX_MEM_CTRL, 0x42);
	if (ret)
		return ret;
	msleep(284);
	for (i = 0; i < 10; i++) {
		val = gx1137_rd(priv, GX_MEM_RESULT);
		if (val < 0)
			return val;
		if (val == GX_MEM_OK)
			break;
		msleep(20);
	}
	priv->program = val == GX_MEM_OK;
	if (!priv->program)
		dev_warn(&priv->i2c->dev, "gx1137: memory test gives 0x%02x, not 0x%02x\n",
			 val, GX_MEM_OK);
	ret = gx1137_change(priv, GX_MEM_CTRL, 0x40);
	return ret ? ret : gx1137_wr(priv, GX_MEM_CTRL, 0x41);
}

/*
 * To be called right after a reset of the chip: the tuner gives the clock and comes first.
 * Returns 1 if the chip receives, but has failed its memory test.
 */
int gx1137_start(struct dvb_frontend *fe)
{
	struct gx1137 *priv = fe->demodulator_priv;
	u32 clock, id;
	int i, ret;
	u8 val;

	if (fe->ops.tuner_ops.init) {
		ret = fe->ops.tuner_ops.init(fe);
		if (ret)
			return ret;
	}
	usleep_range(18000, 19000);
	/* without the base, as the maker's driver looks for an older chip */
	ret = gx1137_receive(priv, GX_CHIP_ID + 2, &val, 1);
	if (!ret)
		ret = gx1137_rd32(priv, GX_CLOCK, &clock);
	if (!ret)
		ret = gx1137_wr32(priv, GX_CLOCK, 0x14);
	for (i = 0; i < 2 && !ret; i++)
		ret = gx1137_rd32(priv, GX_ID, &id);
	if (!ret)
		ret = gx1137_steps(priv, gx1137_init_1, ARRAY_SIZE(gx1137_init_1));
	for (i = 0; i < ARRAY_SIZE(gx1137_index) && !ret; i++)
		ret = gx1137_write_index(priv, gx1137_index[i], i == ARRAY_SIZE(gx1137_index) - 1);
	if (!ret)
		ret = gx1137_steps(priv, gx1137_init_2, ARRAY_SIZE(gx1137_init_2));
	if (!ret)
		ret = gx1137_memory(priv);
	if (!ret)
		ret = gx1137_change(priv, 0xfd1f, 0x88);
	if (!ret)
		ret = gx1137_wr(priv, 0x0f66, 0x01);
	/* AGC once by hand, from zero */
	if (!ret)
		ret = gx1137_change(priv, GX_AGC_MODE, 0xfc);
	if (!ret)
		ret = gx1137_wr(priv, GX_AGC_MODE - 1, 0x00);
	if (ret)
		return ret;
	usleep_range(10000, 11000);
	ret = gx1137_change(priv, GX_AGC_MODE, 0xdc);
	if (!ret)
		ret = gx1137_change(priv, GX_AUTO_RST, 0x47);
	if (ret)
		return ret;
	priv->started = true;
	dev_info(&priv->i2c->dev, "gx1137: chip %02x%02x, version %02x started\n",
		 gx1137_rd(priv, GX_CHIP_ID) & 0xff, gx1137_rd(priv, GX_CHIP_ID + 1) & 0xff,
		 gx1137_rd(priv, GX_CHIP_ID + 2) & 0xff);
	return !priv->program;
}
EXPORT_SYMBOL_GPL(gx1137_start);

static int gx1137_init(struct dvb_frontend *fe)
{
	struct gx1137 *priv = fe->demodulator_priv;

	return priv->started ? 0 : min(gx1137_start(fe), 0);
}

/* The LNB keeps its supply: other boxes may be behind the same cable. */
static int gx1137_sleep(struct dvb_frontend *fe)
{
	struct gx1137 *priv = fe->demodulator_priv;

	priv->locked = false;
	return priv->started ? gx1137_ts(priv, false) : 0;
}

/* ---- LNB ---- */

static int gx1137_set_voltage(struct dvb_frontend *fe, enum fe_sec_voltage voltage)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int ret;

	ret = gx1137_wr32(priv, GX_GPIO_OUT, GX_PIN_LNB);
	if (ret)
		return ret;
	if (voltage != SEC_VOLTAGE_13 && voltage != SEC_VOLTAGE_18)
		return gx1137_wr32(priv, GX_GPIO_LOW, GX_PIN_LNB);
	ret = gx1137_set(priv, GX_DISEQC_MODE, BIT(7) | GX_DISEQC_18V,
			 voltage == SEC_VOLTAGE_18 ? GX_DISEQC_18V : 0);
	return ret ? ret : gx1137_wr32(priv, GX_GPIO_HIGH, GX_PIN_LNB);
}

static int gx1137_diseqc_reset(struct gx1137 *priv)
{
	int ret = gx1137_set(priv, GX_MODULE_RST, 0, GX_RST_DISEQC);

	return ret ? ret : gx1137_set(priv, GX_MODULE_RST, GX_RST_DISEQC, 0);
}

static int gx1137_set_tone(struct dvb_frontend *fe, enum fe_sec_tone_mode tone)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int ret = gx1137_diseqc_reset(priv);

	return ret ? ret : gx1137_set(priv, GX_DISEQC_MODE, GX_DISEQC_CMD, tone == SEC_TONE_ON);
}

/* starts what is in the mode register and waits for its end; the tone returns afterwards */
static int gx1137_diseqc_run(struct gx1137 *priv, u8 cmd, int wait)
{
	int i, ret, val, old = gx1137_rd(priv, GX_DISEQC_MODE);

	if (old < 0)
		return old;
	ret = gx1137_wr(priv, GX_DISEQC_MODE, old & ~GX_DISEQC_CMD);
	if (ret)
		return ret;
	usleep_range(10000, 12000);
	ret = gx1137_wr(priv, GX_DISEQC_MODE, (old & ~(GX_DISEQC_CMD | GX_DISEQC_LEN)) | cmd);
	if (ret)
		return ret;
	msleep(wait);
	for (i = 0; i < 50; i++) {
		val = gx1137_rd(priv, GX_DISEQC_INT);
		if (val < 0 || val & GX_DISEQC_DONE)
			break;
		usleep_range(5000, 6000);
	}
	if (i == 50) {
		dev_warn(&priv->i2c->dev, "gx1137: DiSEqC does not end\n");
		val = -ETIMEDOUT;
	}
	ret = gx1137_wr(priv, GX_DISEQC_MODE, old);
	return val < 0 ? val : ret;
}

static int gx1137_send_master_cmd(struct dvb_frontend *fe, struct dvb_diseqc_master_cmd *cmd)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int i, ret;

	if (cmd->msg_len < 3 || cmd->msg_len > sizeof(cmd->msg))
		return -EINVAL;
	ret = gx1137_diseqc_reset(priv);
	if (ret)
		return ret;
	/* reading clears it */
	ret = gx1137_rd(priv, GX_DISEQC_INT);
	if (ret < 0)
		return ret;
	for (i = 0; i < cmd->msg_len; i++) {
		ret = gx1137_wr(priv, GX_DISEQC_DATA + i, cmd->msg[i]);
		if (ret)
			return ret;
	}
	/* 13.5 ms per byte */
	return gx1137_diseqc_run(priv, 4 | (cmd->msg_len - 1) << 3, cmd->msg_len * 27 / 2);
}

static int gx1137_send_burst(struct dvb_frontend *fe, enum fe_sec_mini_cmd burst)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int ret = gx1137_diseqc_reset(priv);

	if (ret)
		return ret;
	ret = gx1137_rd(priv, GX_DISEQC_INT);
	return ret < 0 ? ret : gx1137_diseqc_run(priv, burst == SEC_MINI_A ? 2 : 3, 12);
}

/* ---- channel ---- */

static int gx1137_set_pls(struct gx1137 *priv, u32 code)
{
	int ret = gx1137_set(priv, GX_PLS_H, 0x03, code >> 16);

	if (!ret)
		ret = gx1137_wr(priv, GX_PLS_M, code >> 8);
	return ret ? ret : gx1137_wr(priv, GX_PLS_L, code);
}

/* DVB-S2 physical layer scrambling: 1 (the root of gold code 0) unless the channel names one */
static u32 gx1137_pls(const struct dtv_frontend_properties *c)
{
	u32 id = c->stream_id, gold, root = 1;

	if (c->scrambling_sequence_index) {
		gold = c->scrambling_sequence_index;
	} else {
		if (id == NO_STREAM_ID_FILTER || !(id >> 8 & 0x3ffff))
			return 1;
		gold = id >> 8 & 0x3ffff;
		if (!(id >> 26 & 3))
			return gold;	/* it is a root code */
	}
	for (; gold; gold--)
		root = root >> 1 | ((root ^ root >> 7) & 1) << 17;
	return root;
}

static int gx1137_set_frontend(struct dvb_frontend *fe)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	struct gx1137 *priv = fe->demodulator_priv;
	u32 rate = c->symbol_rate / 1000, freq = c->frequency;
	u32 offset = rate <= GX_LOW_RATE ? GX_LOW_OFFSET : 0;
	int ret;

	if (c->delivery_system != SYS_DVBS && c->delivery_system != SYS_DVBS2)
		return -EINVAL;
	if (!rate)
		return -EINVAL;
	priv->locked = false;
	priv->cnr = 0;

	ret = gx1137_set_pls(priv, gx1137_pls(c));
	if (!ret)
		ret = gx1137_set(priv, GX_PLS_H, 0, BIT(6));
	if (!ret)
		ret = gx1137_set(priv, GX_PLS_H, 0, BIT(5));
	if (!ret)
		ret = gx1137_set(priv, GX_AGC_SPEED, 0, 0x01);
	if (!ret)
		ret = gx1137_set(priv, GX_BW_CTRL2, 0x0f, 0x0e);
	if (!ret)
		ret = gx1137_ts(priv, false);
	if (!ret)
		ret = gx1137_set(priv, GX_AUTO_RST, 0, 0x01);
	if (!ret)
		ret = gx1137_set(priv, GX_BCS_FS_FILT, 0, 0x08);
	if (!ret)
		ret = gx1137_wr(priv, GX_BCS_FS_THD, 0x64);
	if (!ret)
		ret = gx1137_set(priv, GX_TIM_LOOP_BW, 0x70, 0x10);
	/* it finds frequency and symbol rate near the given ones by itself */
	if (!ret)
		ret = gx1137_set(priv, GX_BCS_RST, 0x80, 0x01);
	if (!ret)
		ret = gx1137_set(priv, GX_AUTO_RST, 0, 0x60);
	if (!ret)
		ret = gx1137_set(priv, GX_BCS_OUT_ADDR, 0x1f, 0);
	if (!ret)
		ret = gx1137_wr(priv, GX_SYMBOL_H, rate >> 8);
	if (!ret)
		ret = gx1137_wr(priv, GX_SYMBOL_L, rate);
	if (!ret)
		ret = gx1137_wr(priv, GX_BCS_BND4, offset ? 0x42 : 0x58);
	if (!ret)
		ret = gx1137_wr(priv, GX_FC_OFFSET_H, offset >> 8);
	if (!ret)
		ret = gx1137_wr(priv, GX_FC_OFFSET_L, offset);
	if (ret)
		return ret;

	if (fe->ops.tuner_ops.set_params) {
		c->frequency = freq + offset;
		c->bandwidth_hz = (rate + offset) * 1000;
		ret = fe->ops.tuner_ops.set_params(fe);
		c->frequency = freq;
		if (ret)
			return ret;
	}

	/* start, for the signal and for a single stream */
	ret = gx1137_set(priv, GX_RST, 0, 0x01);
	if (!ret)
		ret = gx1137_set(priv, GX_CA_CTRL, 0, 0x01);
	if (!ret)
		ret = gx1137_set(priv, GX_ISI_CTRL, 0x01, 0);
	priv->since = jiffies;
	return ret;
}

/* once after the search: what helps to find a signal goes, the stream comes */
static int gx1137_found(struct gx1137 *priv)
{
	struct dtv_frontend_properties *c = &priv->fe.dtv_property_cache;
	int ret;

	ret = gx1137_set_pls(priv, gx1137_pls(c));
	if (!ret)
		ret = gx1137_set(priv, GX_PLS_H, BIT(5), 0);
	if (!ret)
		ret = gx1137_set(priv, GX_PLS_H, BIT(6), 0);
	if (!ret)
		ret = gx1137_set(priv, GX_AGC_SPEED, 0x01, 0);
	if (!ret && c->stream_id != NO_STREAM_ID_FILTER) {
		ret = gx1137_wr(priv, GX_ISI, c->stream_id);
		if (!ret)
			ret = gx1137_set(priv, GX_ISI_CTRL, 0, 0x01);
	}
	return ret ? ret : gx1137_ts(priv, true);
}

static int gx1137_read_status(struct dvb_frontend *fe, enum fe_status *status)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int val = gx1137_rd(priv, GX_ALL_OK), ret;

	*status = 0;
	if (val < 0)
		return val;
	if (val & GX_OK_AGC)
		*status |= FE_HAS_SIGNAL;
	if ((val & GX_OK_CARRIER) == GX_OK_CARRIER)
		*status |= FE_HAS_CARRIER;
	if ((val & GX_OK_FEC) != GX_OK_FEC) {
		if (!priv->locked && time_after(jiffies, priv->since + GX_TIMEOUT))
			*status |= FE_TIMEDOUT;
		return 0;
	}
	if (!priv->locked) {
		ret = gx1137_found(priv);
		if (ret)
			return ret;
		priv->locked = true;
	}
	*status |= FE_HAS_VITERBI | FE_HAS_SYNC | FE_HAS_LOCK;
	return 0;
}

static int gx1137_tune(struct dvb_frontend *fe, bool re_tune, unsigned int mode_flags,
		       unsigned int *delay, enum fe_status *status)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int ret;

	*delay = HZ / 20;
	if (re_tune) {
		ret = gx1137_set_frontend(fe);
		if (ret) {
			*status = 0;
			return ret;
		}
	}
	ret = gx1137_read_status(fe, status);
	if (priv->locked)
		*delay = HZ / 5;
	return ret;
}

static enum dvbfe_algo gx1137_algo(struct dvb_frontend *fe)
{
	return DVBFE_ALGO_HW;
}

/* ---- values of the signal ---- */

/* 1/1000 dB */
static int gx1137_cnr(struct gx1137 *priv)
{
	int val = gx1137_rd(priv, GX_MODU_MODE);

	if (val < 0)
		return val;
	if (!priv->program) {
		/* without the program: the coarse value of the demodulator itself */
		val = gx1137_rd16(priv, GX_NOISE);
		if (val < 0)
			return val;
		val &= 0xfff;
		if (!val || val >= 2048)
			return 0;
		val = (u64)(intlog10(2048) - intlog10(val)) * 10000 >> 24;
		goto mean;
	}
	if (val & BIT(7)) {
		val = gx1137_rd16(priv, GX_NOISE_S2);
		if (val < 0)
			return val;
		if (!val || val >= 32768)
			return 0;
		return (u64)(intlog10(32768) - intlog10(val)) * 10000 >> 24;
	}
	val = gx1137_rd16(priv, GX_SNR_S);
	if (val < 0)
		return val;
	val = max_t(s16, val, 0) * 1000 / 512;
mean:
	/* it varies by 1 dB */
	priv->cnr = priv->cnr ? (7 * priv->cnr + val) / 8 : val;
	return priv->cnr;
}

static int gx1137_strength(struct gx1137 *priv)
{
	int i, raw, lo = gx1137_rd(priv, GX_AGC_OUT), hi;

	if (lo < 0)
		return lo;
	hi = gx1137_rd(priv, GX_AGC_OUT + 1);
	if (hi < 0)
		return hi;
	raw = (hi & 0xf0) << 4 | lo;
	for (i = 1; i < ARRAY_SIZE(gx1137_agc); i++)
		if (raw >= gx1137_agc[i].raw)
			return gx1137_agc[i].level - (raw - gx1137_agc[i].raw) *
				(gx1137_agc[i].level - gx1137_agc[i - 1].level) /
				(gx1137_agc[i - 1].raw - gx1137_agc[i].raw);
	return 0xffff;
}

/* 16 dB = 100 %, the scale of Enigma2 for satellite tuners */
static u16 gx1137_quality(int cnr)
{
	return min(cnr, 16000) * 65535 / 16000;
}

static int gx1137_read_snr(struct dvb_frontend *fe, u16 *snr)
{
	int cnr = gx1137_cnr(fe->demodulator_priv);

	*snr = cnr < 0 ? 0 : gx1137_quality(cnr);
	return min(cnr, 0);
}

static int gx1137_read_signal_strength(struct dvb_frontend *fe, u16 *strength)
{
	int val = gx1137_strength(fe->demodulator_priv);

	*strength = max(val, 0);
	return min(val, 0);
}

/* wrong packets of the last 2048 to 131072, for DVB-S wrong bits; in 1/10^7 */
static int gx1137_read_ber(struct dvb_frontend *fe, u32 *ber)
{
	struct gx1137 *priv = fe->demodulator_priv;
	int val = gx1137_rd(priv, GX_MODU_MODE), i, len;
	u32 err = 0;

	*ber = 0;
	if (val < 0)
		return val;
	if (val >> 6) {
		len = gx1137_rd(priv, GX_PKT_LEN);
		val = gx1137_rd16(priv, GX_CRC_ERRORS);
		if (len < 0 || val < 0)
			return min(len, val);
		*ber = div_u64(val * 10000000ULL, 2048 << 2 * (len & 3));
		return 0;
	}
	/* errors behind the Reed-Solomon decoder */
	val = gx1137_set(priv, GX_RS_CTRL, 0x71, 0x30);
	len = val ? val : gx1137_rd(priv, GX_RS_CTRL);
	if (len < 0)
		return len;
	for (i = 0; i < 4; i++) {
		val = gx1137_rd(priv, GX_RS_ERRORS + i);
		if (val < 0)
			return val;
		err |= (i == 3 ? val & 0x03 : val) << 8 * i;
	}
	*ber = div_u64(err * 10000000ULL, (32 << (len & 0x0e)) * 204 * 8);
	return 0;
}

static int gx1137_read_ucblocks(struct dvb_frontend *fe, u32 *ucblocks)
{
	*ucblocks = 0;
	return 0;
}

static void gx1137_s2_mode(struct dtv_frontend_properties *c, u8 pls)
{
	static const struct {
		u8 modulation;
		u8 fec;
	} mode[] = {
		{ QPSK, FEC_AUTO }, { QPSK, FEC_AUTO }, { QPSK, FEC_AUTO }, { QPSK, FEC_2_5 },
		{ QPSK, FEC_1_2 }, { QPSK, FEC_3_5 }, { QPSK, FEC_2_3 }, { QPSK, FEC_3_4 },
		{ QPSK, FEC_4_5 }, { QPSK, FEC_5_6 }, { QPSK, FEC_8_9 }, { QPSK, FEC_9_10 },
		{ PSK_8, FEC_3_5 }, { PSK_8, FEC_2_3 }, { PSK_8, FEC_3_4 }, { PSK_8, FEC_5_6 },
		{ PSK_8, FEC_8_9 }, { PSK_8, FEC_9_10 }, { APSK_16, FEC_2_3 },
		{ APSK_16, FEC_3_4 }, { APSK_16, FEC_4_5 }, { APSK_16, FEC_5_6 },
		{ APSK_16, FEC_8_9 }, { APSK_16, FEC_9_10 }, { APSK_32, FEC_3_4 },
		{ APSK_32, FEC_4_5 }, { APSK_32, FEC_5_6 }, { APSK_32, FEC_8_9 },
		{ APSK_32, FEC_9_10 },
	};
	u8 modcod = pls >> 2;

	/* the modes of DVB-S2X have no names in this interface */
	if (pls & BIT(7) || modcod >= ARRAY_SIZE(mode))
		modcod = 0;
	c->modulation = mode[modcod].modulation;
	c->fec_inner = mode[modcod].fec;
	c->pilot = pls & BIT(7) ? PILOT_AUTO : pls & BIT(0) ? PILOT_ON : PILOT_OFF;
}

static int gx1137_get_frontend(struct dvb_frontend *fe, struct dtv_frontend_properties *c)
{
	static const u8 fec[] = {
		FEC_AUTO, FEC_1_2, FEC_2_3, FEC_3_4, FEC_4_5, FEC_5_6, FEC_6_7, FEC_7_8
	};
	struct gx1137 *priv = fe->demodulator_priv;
	int val;

	c->cnr.len = 2;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	c->cnr.stat[1].scale = FE_SCALE_NOT_AVAILABLE;
	c->strength.len = 1;
	c->strength.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	if (!priv->locked)
		return 0;

	val = gx1137_rd(priv, GX_MODU_MODE);
	if (val < 0)
		return val;
	if (val >> 6) {
		val = gx1137_rd(priv, GX_S2_MODE_CODE);
		if (val < 0)
			return val;
		c->delivery_system = SYS_DVBS2;
		gx1137_s2_mode(c, val);
	} else {
		c->delivery_system = SYS_DVBS;
		c->modulation = QPSK;
		c->fec_inner = fec[val & 7];
	}
	c->inversion = INVERSION_AUTO;
	val = gx1137_rd16(priv, GX_BCS_FS);
	if (val > 0)
		c->symbol_rate = val * 1000;

	val = gx1137_cnr(priv);
	if (val >= 0) {
		c->cnr.stat[0].scale = FE_SCALE_DECIBEL;
		c->cnr.stat[0].svalue = val;
		c->cnr.stat[1].scale = FE_SCALE_RELATIVE;
		c->cnr.stat[1].uvalue = gx1137_quality(val);
	}
	val = gx1137_strength(priv);
	if (val >= 0) {
		c->strength.stat[0].scale = FE_SCALE_RELATIVE;
		c->strength.stat[0].uvalue = val;
	}
	return 0;
}

static void gx1137_release(struct dvb_frontend *fe)
{
	kfree(fe->demodulator_priv);
}

static const struct dvb_frontend_ops gx1137_ops = {
	.delsys = { SYS_DVBS, SYS_DVBS2 },
	.info = {
		.name = "GX1137",
		.frequency_min_hz = 950 * MHz,
		.frequency_max_hz = 2150 * MHz,
		.symbol_rate_min = 1000000,
		.symbol_rate_max = 45000000,
		.caps = FE_CAN_INVERSION_AUTO | FE_CAN_FEC_1_2 | FE_CAN_FEC_2_3 |
			FE_CAN_FEC_3_4 | FE_CAN_FEC_4_5 | FE_CAN_FEC_5_6 | FE_CAN_FEC_6_7 |
			FE_CAN_FEC_7_8 | FE_CAN_FEC_AUTO | FE_CAN_QPSK | FE_CAN_RECOVER |
			FE_CAN_2G_MODULATION | FE_CAN_MULTISTREAM,
	},
	.release = gx1137_release,
	.init = gx1137_init,
	.sleep = gx1137_sleep,
	.tune = gx1137_tune,
	.get_frontend_algo = gx1137_algo,
	.set_frontend = gx1137_set_frontend,
	.get_frontend = gx1137_get_frontend,
	.read_status = gx1137_read_status,
	.read_ber = gx1137_read_ber,
	.read_signal_strength = gx1137_read_signal_strength,
	.read_snr = gx1137_read_snr,
	.read_ucblocks = gx1137_read_ucblocks,
	.set_voltage = gx1137_set_voltage,
	.set_tone = gx1137_set_tone,
	.diseqc_send_master_cmd = gx1137_send_master_cmd,
	.diseqc_send_burst = gx1137_send_burst,
};

struct dvb_frontend *gx1137_attach(const struct gx1137_config *cfg, struct i2c_adapter *i2c)
{
	struct gx1137 *priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	u32 id = 0;

	if (!priv)
		return NULL;
	priv->i2c = i2c;
	priv->addr = cfg->i2c_address;
	/* the clock first, then the chip can tell what it is */
	if (gx1137_wr32(priv, GX_CLOCK, 0x14) || gx1137_rd32(priv, GX_ID, &id) ||
	    id >> 16 != GX_ID_GX1137) {
		dev_info(&i2c->dev, "gx1137: no GX1137 at 0x%02x (%08x)\n", priv->addr, id);
		kfree(priv);
		return NULL;
	}
	priv->fe.ops = gx1137_ops;
	priv->fe.demodulator_priv = priv;
	return &priv->fe;
}
EXPORT_SYMBOL_GPL(gx1137_attach);

MODULE_DESCRIPTION("NationalChip GX1137 DVB-S/S2/S2X demodulator with the A3500C tuner");
MODULE_AUTHOR("atvcaptain <openatv@gmail.com>");
MODULE_LICENSE("GPL");
