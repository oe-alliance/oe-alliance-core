// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * A3500C satellite tuner, 950 - 2150 MHz, 27 MHz crystal
 *
 * Copyright (C) 2026 atvcaptain <openatv@gmail.com>
 *
 * Written after a recording of the I2C traffic of the tuner (by FARES3NZI); the values of
 * the filter for other symbol rates are those of the driver of the maker. The signal goes
 * to the demodulator as I and Q around zero.
 */

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/slab.h>

#include "a3500c.h"

#define A3500C_XTAL_KHZ		27000
#define A3500C_TRIES		30	/* readings of the level per setting */
#define A3500C_LEVEL_MAX	0x76

struct a3500c {
	struct i2c_adapter *i2c;
	u8 addr;
	bool ready;
};

struct a3500c_reg {
	u8 reg;
	u8 val;
};

static const struct a3500c_reg a3500c_init_regs[] = {
	{ 0x0a, 0x3a }, { 0x0c, 0x3f }, { 0x0e, 0x31 }, { 0x09, 0x07 },
	{ 0x23, 0x00 }, { 0x29, 0xd7 }, { 0x2a, 0xc0 }, { 0x2c, 0x70 },
	{ 0x2d, 0x47 }, { 0x30, 0xfc }, { 0x33, 0x00 }, { 0x39, 0x14 },
	{ 0x48, 0x05 }, { 0x1a, 0x24 }, { 0x72, 0x04 }, { 0x7b, 0x0b },
	{ 0x52, 0x3a }, { 0x54, 0x49 }, { 0x55, 0x47 }, { 0x56, 0x49 },
	{ 0x57, 0x20 }, { 0x58, 0x0c }, { 0x62, 0x0c }, { 0x66, 0x0c },
	{ 0x63, 0x01 }, { 0x67, 0x01 }, { 0x70, 0x3a }, { 0x71, 0x0f },
	/* calibration */
	{ 0x04, 0x01 }, { 0x0c, 0x20 }, { 0x09, 0x05 }, { 0x39, 0x34 },
};

/* setting of the low-pass filter for half a bandwidth of 4, 5, 6 ... 40 MHz */
static const u8 a3500c_filter[] = {
	0xf4, 0xdc, 0xc4, 0xb4, 0x9c, 0x94, 0x8c, 0x84, 0x84, 0x7c, 0x7c, 0x74, 0x6c,
	0x6c, 0x64, 0x5c, 0x5c, 0x54, 0x4c, 0x4c, 0x44, 0x3c, 0x3c, 0x34, 0x34, 0x2c,
	0x2c, 0x2c, 0x2c, 0x24, 0x24, 0x1c, 0x14, 0x14, 0x0c, 0x0c, 0x0c
};

static int a3500c_wr(struct a3500c *priv, u8 reg, u8 val)
{
	u8 buf[2] = { reg, val };
	struct i2c_msg msg = { .addr = priv->addr, .buf = buf, .len = 2 };
	int ret = i2c_transfer(priv->i2c, &msg, 1);

	if (ret == 1)
		return 0;
	dev_warn(&priv->i2c->dev, "a3500c: writing 0x%02x failed: %d\n", reg, ret);
	return ret < 0 ? ret : -EIO;
}

static int a3500c_rd(struct a3500c *priv, u8 reg)
{
	u8 val;
	struct i2c_msg wr = { .addr = priv->addr, .buf = &reg, .len = 1 };
	struct i2c_msg rd = { .addr = priv->addr, .flags = I2C_M_RD, .buf = &val, .len = 1 };
	int ret = i2c_transfer(priv->i2c, &wr, 1);

	if (ret == 1)
		ret = i2c_transfer(priv->i2c, &rd, 1);
	if (ret == 1)
		return val;
	dev_warn(&priv->i2c->dev, "a3500c: reading 0x%02x failed: %d\n", reg, ret);
	return ret < 0 ? ret : -EIO;
}

/* the highest of a number of readings */
static int a3500c_level(struct a3500c *priv)
{
	int i, val, max = 0;

	for (i = 0; i < A3500C_TRIES; i++) {
		val = a3500c_rd(priv, 0x6d);
		if (val < 0)
			return val;
		max = max(max, val);
	}
	return max;
}

/*
 * The tuner measures itself. Where the level is too high with the value it found, the four
 * next to it are tried and the one with the lowest level is kept.
 */
static int a3500c_calibrate(struct a3500c *priv)
{
	static const s8 step[] = { -1, 1, -2, 2 };
	int i, ret, level, found, best, low, tries;

	msleep(25);
	ret = a3500c_wr(priv, 0x21, 0x39);
	if (ret)
		return ret;
	low = a3500c_level(priv);
	if (low < 0)
		return low;
	found = a3500c_rd(priv, 0x3b);
	if (found < 0)
		return found;
	ret = a3500c_wr(priv, 0x39, 0x15);
	if (ret)
		return ret;
	best = found;
	tries = low >= A3500C_LEVEL_MAX ? ARRAY_SIZE(step) : 0;
	for (i = 0; i < tries; i++) {
		ret = a3500c_wr(priv, 0x3a, found + step[i]);
		if (ret)
			return ret;
		msleep(5);
		level = a3500c_level(priv);
		if (level < 0)
			return level;
		if (level < low) {
			low = level;
			best = found + step[i];
		}
	}
	return a3500c_wr(priv, 0x3a, best);
}

static int a3500c_init(struct dvb_frontend *fe)
{
	static const struct a3500c_reg done[] = {
		{ 0x21, 0x07 }, { 0x04, 0x00 }, { 0x0c, 0x00 }, { 0x09, 0x07 },
	};
	struct a3500c *priv = fe->tuner_priv;
	int i, ret;

	if (priv->ready)
		return 0;
	for (i = 0; i < ARRAY_SIZE(a3500c_init_regs); i++) {
		ret = a3500c_wr(priv, a3500c_init_regs[i].reg, a3500c_init_regs[i].val);
		if (ret)
			return ret;
	}
	ret = a3500c_calibrate(priv);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(done); i++) {
		ret = a3500c_wr(priv, done[i].reg, done[i].val);
		if (ret)
			return ret;
	}
	priv->ready = true;
	return 0;
}

/* the demodulator gives frequency (kHz) and bandwidth (Hz, symbol rate and offset) */
static int a3500c_set_params(struct dvb_frontend *fe)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	struct a3500c *priv = fe->tuner_priv;
	u32 khz = c->frequency, rate = c->bandwidth_hz / 1000, div, half;
	int ret;

	if (khz < 925000 || khz > 2180000)
		return -EINVAL;
	/* 2^23 / 27 per MHz */
	div = div_u64((u64)khz * 310689, 1000);
	/* half the bandwidth with a roll-off of 0.35, 2 MHz more for the small ones */
	half = rate * 27 / 40;
	if (rate < 20000)
		half += 2000;
	half = clamp(half / 1000, 4U, 40U) - 4;

	ret = a3500c_wr(priv, 0x04, 0x00);
	if (!ret)
		ret = a3500c_wr(priv, 0x40, div >> 24);
	if (!ret)
		ret = a3500c_wr(priv, 0x41, div >> 16);
	if (!ret)
		ret = a3500c_wr(priv, 0x42, div >> 8);
	if (!ret)
		ret = a3500c_wr(priv, 0x43, div);
	if (!ret)
		ret = a3500c_wr(priv, 0x11, a3500c_filter[half]);
	if (!ret)
		ret = a3500c_wr(priv, 0x04, 0x01);
	msleep(5);
	return ret;
}

static void a3500c_release(struct dvb_frontend *fe)
{
	kfree(fe->tuner_priv);
	fe->tuner_priv = NULL;
}

static const struct dvb_tuner_ops a3500c_ops = {
	.info = {
		.name = "A3500C",
		.frequency_min_hz = 950 * MHz,
		.frequency_max_hz = 2150 * MHz,
	},
	.init = a3500c_init,
	.set_params = a3500c_set_params,
	.release = a3500c_release,
};

struct dvb_frontend *a3500c_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c, u8 addr)
{
	struct a3500c *priv = kzalloc(sizeof(*priv), GFP_KERNEL);

	if (!priv)
		return NULL;
	priv->i2c = i2c;
	priv->addr = addr;
	fe->tuner_priv = priv;
	fe->ops.tuner_ops = a3500c_ops;
	/* it answers at its address, or the box has another tuner */
	if (a3500c_rd(priv, 0x3b) < 0) {
		a3500c_release(fe);
		memset(&fe->ops.tuner_ops, 0, sizeof(fe->ops.tuner_ops));
		return NULL;
	}
	return fe;
}
