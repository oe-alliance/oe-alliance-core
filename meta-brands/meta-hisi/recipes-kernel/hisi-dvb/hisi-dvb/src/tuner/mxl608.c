// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * MaxLinear MxL608 tuner for DVB-T/T2/C
 *
 * Copyright (C) 2014 Sasa Savic <sasa.savic.sr@gmail.com>
 * Copyright (C) 2018 McMCC <mcmcc@mail.ru>
 *
 * Changes: Linux 4.4, start values of the chip, registers 0xb6 and 0xea are modified instead of
 * overwritten, received level.
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>

#include "dvb_frontend.h"
#include "mxl608.h"

#define MXL608_CHIP_ID		0x02

struct mxl608_reg {
	u8 reg;
	u8 value;
};

struct mxl608_priv {
	const struct mxl608_config *config;
	struct i2c_adapter *i2c;
	u32 frequency;
	u32 bandwidth;
};

static const struct mxl608_reg mxl608_defaults[] = {
	{ 0x14, 0x13 }, { 0x6d, 0x8a }, { 0x6d, 0x0a }, { 0xdf, 0x19 }, { 0x45, 0x1b }, { 0xa9, 0x59 },
	{ 0xaa, 0x6a }, { 0xbe, 0x4c }, { 0xcf, 0x25 }, { 0xd0, 0x34 }, { 0x77, 0xe7 }, { 0x78, 0xe3 },
	{ 0x6f, 0x51 }, { 0x7b, 0x84 }, { 0x7c, 0x9f }, { 0x56, 0x41 }, { 0xcd, 0x64 }, { 0xc3, 0x2c },
	{ 0x9d, 0x61 }, { 0xf7, 0x52 }, { 0x58, 0x81 }, { 0x00, 0x01 }, { 0x62, 0x02 }, { 0x00, 0x00 },
};

static const struct mxl608_reg mxl608_cable[] = {
	{ 0x0c, 0x00 }, { 0x13, 0x04 }, { 0x53, 0x7e }, { 0x57, 0x91 }, { 0x5c, 0xb1 }, { 0x62, 0xf2 },
	{ 0x6e, 0x03 }, { 0x6f, 0xd1 }, { 0x87, 0x77 }, { 0x88, 0x55 }, { 0x93, 0x33 }, { 0x97, 0x03 },
	{ 0xba, 0x40 }, { 0x98, 0xaf }, { 0x9b, 0x20 }, { 0x9c, 0x1e }, { 0xa0, 0x18 }, { 0xa5, 0x09 },
	{ 0xc2, 0xa9 }, { 0xc5, 0x7c }, { 0xcd, 0x64 }, { 0xce, 0x7c }, { 0xd5, 0x04 }, { 0xd9, 0x00 },
	{ 0xea, 0x00 }, { 0xdc, 0x1c },
	/* intermediate frequency above 35 MHz */
	{ 0x5a, 0xd9 }, { 0x5b, 0x16 }, { 0x8a, 0x00 },
};

static const struct mxl608_reg mxl608_terrestrial[] = {
	{ 0x0c, 0x00 }, { 0x13, 0x04 }, { 0x53, 0xfe }, { 0x57, 0x91 }, { 0x62, 0xc2 }, { 0x6e, 0x01 },
	{ 0x6f, 0x51 }, { 0x87, 0x77 }, { 0x88, 0x55 }, { 0x93, 0x22 }, { 0x97, 0x02 }, { 0xba, 0x30 },
	{ 0x98, 0xaf }, { 0x9b, 0x20 }, { 0x9c, 0x1e }, { 0xa0, 0x18 }, { 0xa5, 0x09 }, { 0xc2, 0xa9 },
	{ 0xc5, 0x7c }, { 0xcd, 0x64 }, { 0xce, 0x7c }, { 0xd5, 0x03 }, { 0xd9, 0x04 },
	/* intermediate frequency above 35 MHz */
	{ 0x5a, 0xd9 }, { 0x5b, 0x16 }, { 0x5c, 0xb1 }, { 0x8a, 0x00 }, { 0xdc, 0x00 },
};

static int mxl608_write(struct mxl608_priv *priv, u8 reg, u8 value)
{
	u8 buf[] = { reg, value };
	struct i2c_msg msg = {
		.addr = priv->config->i2c_address, .buf = buf, .len = sizeof(buf),
	};
	int ret = i2c_transfer(priv->i2c, &msg, 1);

	if (ret == 1)
		return 0;
	dev_err(&priv->i2c->dev, "mxl608: write to register %02x failed (%d)\n", reg, ret);
	return ret < 0 ? ret : -EREMOTEIO;
}

static int mxl608_read(struct mxl608_priv *priv, u8 reg, u8 *value)
{
	u8 buf[] = { 0xfb, reg };
	struct i2c_msg msg[] = {
		{ .addr = priv->config->i2c_address, .buf = buf, .len = sizeof(buf) },
		{ .addr = priv->config->i2c_address, .flags = I2C_M_RD, .buf = value, .len = 1 },
	};
	int ret = i2c_transfer(priv->i2c, msg, 2);

	if (ret == 2)
		return 0;
	dev_err(&priv->i2c->dev, "mxl608: read of register %02x failed (%d)\n", reg, ret);
	return ret < 0 ? ret : -EREMOTEIO;
}

static int mxl608_modify(struct mxl608_priv *priv, u8 reg, u8 mask, u8 value)
{
	u8 old;
	int ret = mxl608_read(priv, reg, &old);

	return ret ? ret : mxl608_write(priv, reg, (old & ~mask) | value);
}

static int mxl608_write_table(struct mxl608_priv *priv, const struct mxl608_reg *regs,
			      unsigned int count)
{
	int ret = 0;

	for (; !ret && count; count--, regs++)
		ret = mxl608_write(priv, regs->reg, regs->value);
	return ret;
}

/* The core opens the gate of the demodulator for init and sleep. */
static int mxl608_init(struct dvb_frontend *fe)
{
	struct mxl608_priv *priv = fe->tuner_priv;
	const struct mxl608_config *config = priv->config;
	const struct mxl608_reg start[] = {
		/* crystal, no divider for the clock output, not shared */
		{ 0x01, (config->clk_out ? 0x80 : 0) | (config->xtal_24mhz ? 0x20 : 0) |
			(config->xtal_cap & 0x1f) },
		{ 0x02, 0x00 }, { 0x6d, 0x0a },
	};
	int ret;

	/* soft reset */
	ret = mxl608_write(priv, 0xff, 0x00);
	if (!ret)
		ret = mxl608_write_table(priv, mxl608_defaults, ARRAY_SIZE(mxl608_defaults));
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x01);
	if (!ret)
		ret = mxl608_modify(priv, 0x31, 0xd0, 0xd0);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x00);
	if (!ret && config->supply_3v3)
		ret = mxl608_write(priv, 0x0e, 0x04);
	usleep_range(1000, 1500);
	if (!ret)
		ret = mxl608_write_table(priv, start, ARRAY_SIZE(start));
	if (!ret && config->supply_3v3)
		ret = mxl608_write(priv, 0x0e, 0x14);

	/* out of standby, loop through off */
	if (!ret)
		ret = mxl608_write(priv, 0x0b, 0x01);
	if (!ret)
		ret = mxl608_write(priv, 0x12, 0x01);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x01);
	if (!ret)
		ret = mxl608_write(priv, 0x60, 0x37);
	if (!ret)
		ret = mxl608_modify(priv, 0x96, 0x10, 0x00);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x00);

	/* output, not inverted */
	if (!ret)
		ret = mxl608_modify(priv, 0x04, 0x3f, config->if_select & 0x1f);
	if (!ret)
		ret = mxl608_write(priv, 0x05, 0x20 | (config->if_gain & 0x0f));

	/* external AGC, not inverted */
	if (!ret)
		ret = mxl608_modify(priv, 0x08, 0x0d, 0x05);
	if (!ret)
		ret = mxl608_modify(priv, 0x09, 0x7f, config->agc_set_point & 0x7f);
	if (!ret)
		ret = mxl608_modify(priv, 0x5e, 0x10, 0x00);
	return ret;
}

static int mxl608_sleep(struct dvb_frontend *fe)
{
	struct mxl608_priv *priv = fe->tuner_priv;
	int ret = mxl608_write(priv, 0x12, 0x00);

	return ret ? ret : mxl608_write(priv, 0x0b, 0x00);
}

static int mxl608_set_mode(struct mxl608_priv *priv, bool cable)
{
	int ret;

	if (cable)
		ret = mxl608_write_table(priv, mxl608_cable, ARRAY_SIZE(mxl608_cable));
	else
		ret = mxl608_write_table(priv, mxl608_terrestrial, ARRAY_SIZE(mxl608_terrestrial));
	if (!ret)
		ret = mxl608_write(priv, 0xea, priv->config->xtal_24mhz ? 0x0e : 0x0d);
	if (!ret)
		ret = mxl608_write(priv, 0x03, 0x00);
	if (!ret)
		ret = mxl608_write(priv, 0x03, 0x01);
	msleep(50);
	return ret;
}

static int mxl608_set_frequency(struct mxl608_priv *priv, u32 frequency, bool cable, u8 bandwidth)
{
	bool high = frequency >= 700000000;
	/* 10.6 fixed point, MHz */
	u32 khz = frequency / 1000, value = (khz * 64 + 500) / 1000;
	u8 loop, vco, lna, lna2;
	int ret;

	ret = mxl608_write(priv, 0x12, 0x00);
	if (!ret)
		ret = mxl608_write(priv, 0x7c, high ? 0x9f : 0x1f);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x01);
	if (!ret)
		ret = mxl608_write(priv, 0x31, (cable ? 0xc1 : 0x81) | (high ? 0x10 : 0));
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x00);
	if (!ret)
		ret = mxl608_modify(priv, 0xea, 0x20, 0x00);
	if (!ret)
		ret = mxl608_write(priv, 0xeb, 0xd8);
	if (!ret)
		ret = mxl608_write(priv, 0x0f, bandwidth);
	if (!ret)
		ret = mxl608_write(priv, 0x10, value);
	if (!ret)
		ret = mxl608_write(priv, 0x11, value >> 8);
	if (!ret)
		ret = mxl608_write(priv, 0x0b, 0x01);

	/* settings of the input depend on the loop through */
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x01);
	if (!ret)
		ret = mxl608_read(priv, 0x96, &loop);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x00);
	if (!ret)
		ret = mxl608_read(priv, 0xb6, &vco);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x01);
	if (!ret)
		ret = mxl608_read(priv, 0x60, &lna);
	if (!ret)
		ret = mxl608_read(priv, 0x5f, &lna2);
	if (ret)
		return ret;
	if (loop & 0x10) {
		vco = (vco & ~0x40) | 0x0e;
		lna = (lna & ~0x3f) | 0x0e;
		lna2 = (lna2 & ~0x3f) | 0x0e;
	} else {
		vco = (vco & ~0x3f) | 0x40;
		lna = (lna & ~0x3f) | 0x37;
		lna2 = (lna2 & ~0x3f) | 0x37;
	}
	ret = mxl608_write(priv, 0x60, lna);
	if (!ret)
		ret = mxl608_write(priv, 0x5f, lna2);
	if (!ret)
		ret = mxl608_write(priv, 0x00, 0x00);
	if (!ret)
		ret = mxl608_write(priv, 0xb6, vco);
	if (!ret)
		ret = mxl608_write(priv, 0x12, 0x01);
	msleep(15);
	if (!ret)
		ret = mxl608_write(priv, 0xb6, vco | 0x40);
	msleep(20);
	return ret;
}

static int mxl608_set_params(struct dvb_frontend *fe)
{
	struct mxl608_priv *priv = fe->tuner_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	bool cable = false;
	u32 bandwidth;
	int ret;
	u8 filter;

	switch (c->delivery_system) {
	case SYS_DVBC_ANNEX_A:
		cable = true;
		/* roll-off 0.15 */
		bandwidth = c->symbol_rate / 20 * 23;
		break;
	case SYS_DVBT:
	case SYS_DVBT2:
		bandwidth = c->bandwidth_hz ? c->bandwidth_hz : 8000000;
		break;
	default:
		return -EINVAL;
	}
	/* 0: 6 MHz, 1: 7 MHz, 2: 8 MHz */
	filter = bandwidth <= 6000000 ? 0 : bandwidth <= 7000000 ? 1 : 2;
	if (!cable)
		filter |= 0x20;

	ret = mxl608_set_mode(priv, cable);
	if (!ret)
		ret = mxl608_set_frequency(priv, c->frequency, cable, filter);
	if (!ret) {
		priv->frequency = c->frequency;
		priv->bandwidth = bandwidth;
	}
	return ret;
}

static int mxl608_get_status(struct dvb_frontend *fe, u32 *status)
{
	u8 value;
	int ret = mxl608_read(fe->tuner_priv, 0x2b, &value);

	*status = !ret && (value & 0x03) == 0x03 ? TUNER_STATUS_LOCKED : 0;
	return ret;
}

/* The gate is open. */
static int mxl608_get_rf_strength(struct dvb_frontend *fe, u16 *strength)
{
	struct mxl608_priv *priv = fe->tuner_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	u8 low, high;
	int level, ret;

	*strength = 0;
	ret = mxl608_read(priv, 0x1d, &low);
	if (!ret)
		ret = mxl608_read(priv, 0x1e, &high);
	if (ret)
		return ret;
	/* 10 bits with sign, 0.25 dBm */
	level = (high & 0x03) << 8 | low;
	if (level & 0x200)
		level -= 0x400;
	/* 0 %: -100 dBm, 100 %: -20 dBm */
	*strength = clamp(level + 400, 0, 320) * 65535 / 320;

	c->strength.len = 2;
	c->strength.stat[0].scale = FE_SCALE_DECIBEL;
	c->strength.stat[0].svalue = level * 250;
	c->strength.stat[1].scale = FE_SCALE_RELATIVE;
	c->strength.stat[1].uvalue = *strength;
	return 0;
}

static int mxl608_get_frequency(struct dvb_frontend *fe, u32 *frequency)
{
	struct mxl608_priv *priv = fe->tuner_priv;

	*frequency = priv->frequency;
	return 0;
}

static int mxl608_get_bandwidth(struct dvb_frontend *fe, u32 *bandwidth)
{
	struct mxl608_priv *priv = fe->tuner_priv;

	*bandwidth = priv->bandwidth;
	return 0;
}

static int mxl608_release(struct dvb_frontend *fe)
{
	kfree(fe->tuner_priv);
	fe->tuner_priv = NULL;
	return 0;
}

static const struct dvb_tuner_ops mxl608_ops = {
	.info = {
		.name = "MaxLinear MxL608",
		.frequency_min = 44000000,
		.frequency_max = 1002000000,
		.frequency_step = 15625,
	},
	.release = mxl608_release,
	.init = mxl608_init,
	.sleep = mxl608_sleep,
	.set_params = mxl608_set_params,
	.get_status = mxl608_get_status,
	.get_rf_strength = mxl608_get_rf_strength,
	.get_frequency = mxl608_get_frequency,
	.get_bandwidth = mxl608_get_bandwidth,
};

struct dvb_frontend *mxl608_attach(struct dvb_frontend *fe, const struct mxl608_config *config,
				   struct i2c_adapter *i2c)
{
	struct mxl608_priv *priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	u8 id = 0;
	int ret;

	if (!priv)
		return NULL;
	priv->config = config;
	priv->i2c = i2c;

	if (fe->ops.i2c_gate_ctrl)
		fe->ops.i2c_gate_ctrl(fe, 1);
	ret = mxl608_read(priv, 0x18, &id);
	if (fe->ops.i2c_gate_ctrl)
		fe->ops.i2c_gate_ctrl(fe, 0);
	if (ret || id != MXL608_CHIP_ID) {
		dev_err(&i2c->dev, "mxl608: unknown chip %02x (%d)\n", id, ret);
		kfree(priv);
		return NULL;
	}
	fe->ops.tuner_ops = mxl608_ops;
	fe->tuner_priv = priv;
	return fe;
}
EXPORT_SYMBOL_GPL(mxl608_attach);

MODULE_AUTHOR("Sasa Savic <sasa.savic.sr@gmail.com>, McMCC <mcmcc@mail.ru>");
MODULE_DESCRIPTION("MaxLinear MxL608 tuner");
MODULE_LICENSE("GPL");
