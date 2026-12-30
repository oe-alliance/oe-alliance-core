// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Airoha AV2017 satellite tuner
 *
 * Based on the AV201x driver by Luis Alves <ljalvs@gmail.com> (TBS linux_media). Changes: Linux 4.4,
 * register values and sequence for the AV2017, exact fraction of the PLL.
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "dvb_frontend.h"
#include "av2017.h"

#define AV2017_XTAL_KHZ		27000
#define AV2017_REG_PLL		0x00
#define AV2017_REG_FILTER	0x05
#define AV2017_REG_CONTROL	0x0c
#define AV2017_REG_FINE_GAIN	0x25
#define AV2017_CONTROL_ON	0x96
#define AV2017_CONTROL_SLEEP	0x20
/* fine tuning of the gain on, loop active */
#define AV2017_FINE_GAIN_ON	0x06
/* low pass filter: 211 kHz per 1.27 steps */
#define AV2017_FILTER_MIN_KHZ	4000
#define AV2017_FILTER_MAX_KHZ	34000

struct av2017_priv {
	struct i2c_adapter *i2c;
	u8 address;
};

static const u8 av2017_regs_00[] = {
	0x38, 0x00, 0x00, 0x50, 0x1f, 0xa3, 0xfd, 0x58, 0x3f, 0x82, 0x88, 0xb4,
};
static const u8 av2017_regs_0d[] = {
	0x40, 0x94, 0x4a, 0x66, 0x40, 0x80, 0x2b, 0x6a, 0x50, 0x91, 0x27, 0x8f,
};
static const u8 av2017_regs_19[] = {
	0xcc, 0x21, 0x10, 0x80, 0x02, 0xf5, 0x7f, 0x4a, 0x9b, 0xe0, 0xe0,
};
static const u8 av2017_regs_24[] = {
	0x36, 0x00, 0xab, 0x97, 0xc5, 0xa8,
};

static int av2017_write(struct av2017_priv *priv, u8 reg, const u8 *data, unsigned int len)
{
	u8 buf[1 + sizeof(av2017_regs_00)];
	struct i2c_msg msg = { .addr = priv->address, .len = len + 1, .buf = buf };
	int ret;

	if (len >= sizeof(buf))
		return -EINVAL;
	buf[0] = reg;
	memcpy(&buf[1], data, len);
	ret = i2c_transfer(priv->i2c, &msg, 1);
	if (ret == 1)
		return 0;
	dev_err(&priv->i2c->dev, "av2017: write to register %02x failed (%d)\n", reg, ret);
	return ret < 0 ? ret : -EREMOTEIO;
}

static int av2017_write_reg(struct av2017_priv *priv, u8 reg, u8 value)
{
	return av2017_write(priv, reg, &value, 1);
}

static int av2017_release(struct dvb_frontend *fe)
{
	kfree(fe->tuner_priv);
	fe->tuner_priv = NULL;
	return 0;
}

static int av2017_init(struct dvb_frontend *fe)
{
	struct av2017_priv *priv = fe->tuner_priv;
	int pass, ret = 0;

	/* the chip needs the complete sequence twice after power on */
	for (pass = 0; !ret && pass < 2; pass++) {
		ret = av2017_write(priv, 0x00, av2017_regs_00, sizeof(av2017_regs_00));
		usleep_range(1000, 1500);
		if (!ret)
			ret = av2017_write(priv, 0x0d, av2017_regs_0d, sizeof(av2017_regs_0d));
		if (!ret)
			ret = av2017_write(priv, 0x19, av2017_regs_19, sizeof(av2017_regs_19));
		if (!ret)
			ret = av2017_write(priv, 0x24, av2017_regs_24, sizeof(av2017_regs_24));
		usleep_range(1000, 1500);
		if (!ret)
			ret = av2017_write_reg(priv, AV2017_REG_CONTROL, AV2017_CONTROL_ON);
		usleep_range(10000, 11000);
	}
	return ret;
}

static int av2017_sleep(struct dvb_frontend *fe)
{
	return av2017_write_reg(fe->tuner_priv, AV2017_REG_CONTROL,
				AV2017_CONTROL_ON | AV2017_CONTROL_SLEEP);
}

static int av2017_tune(struct av2017_priv *priv, u32 frequency, u32 filter)
{
	u32 fraction;
	u8 pll[4];
	int pass, ret;

	/* The fraction above one half counts from the next integer. */
	pll[0] = (frequency + AV2017_XTAL_KHZ / 2) / AV2017_XTAL_KHZ;
	fraction = ((frequency % AV2017_XTAL_KHZ) << 17) / AV2017_XTAL_KHZ;
	pll[1] = fraction >> 9;
	pll[2] = fraction >> 1;
	pll[3] = ((fraction << 7) & 0x80) | 0x50;
	for (pass = 0; pass < 2; pass++) {
		ret = av2017_write(priv, AV2017_REG_PLL, pll, sizeof(pll));
		if (ret)
			return ret;
		usleep_range(5000, 5500);
	}

	filter = clamp_t(u32, filter, AV2017_FILTER_MIN_KHZ, AV2017_FILTER_MAX_KHZ);
	ret = av2017_write_reg(priv, AV2017_REG_FILTER, (filter * 127 + 10550) / 21100);
	if (!ret)
		ret = av2017_write_reg(priv, AV2017_REG_FINE_GAIN, AV2017_FINE_GAIN_ON);
	if (!ret)
		ret = av2017_write_reg(priv, AV2017_REG_PLL + 3, pll[3]);
	usleep_range(4000, 4500);
	return ret;
}

static int av2017_set_params(struct dvb_frontend *fe)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	u32 symbol_rate = c->symbol_rate / 1000;
	/* half of the bandwidth with roll-off 0.35, offset of the LNB, 8 % reserve */
	u32 filter = symbol_rate * 135 / 200 + 2000;

	if (symbol_rate < 6500)
		filter += 6000;
	return av2017_tune(fe->tuner_priv, c->frequency, filter * 108 / 100);
}

/* for the blind scan: as wide as possible */
static int av2017_set_frequency(struct dvb_frontend *fe, u32 frequency)
{
	return av2017_tune(fe->tuner_priv, frequency, AV2017_FILTER_MAX_KHZ);
}

/* *st: AGC value of the demodulator. The result goes to the properties. */
static int av2017_get_rf_strength(struct dvb_frontend *fe, u16 *st)
{
	static const struct {
		s16 agc;
		s16 level;	/* 0.1 dBm */
	} curve[] = {
		{ 0, 90 }, { 82, -50 }, { 100, -263 }, { 116, -361 }, { 140, -463 }, { 162, -563 },
		{ 173, -661 }, { 187, -761 }, { 210, -861 }, { 223, -891 }, { 254, -904 },
		{ 255, -910 },
	};
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	int agc = min_t(int, *st, 255), level;
	unsigned int i = 1;

	while (i < ARRAY_SIZE(curve) - 1 && curve[i].agc < agc)
		i++;
	level = curve[i - 1].level + (agc - curve[i - 1].agc) *
		(curve[i].level - curve[i - 1].level) / (curve[i].agc - curve[i - 1].agc);
	*st = clamp(1000 + level, 0, 1000) * 65535 / 1000;

	c->strength.len = 2;
	c->strength.stat[0].scale = FE_SCALE_DECIBEL;
	c->strength.stat[0].svalue = level * 100;
	c->strength.stat[1].scale = FE_SCALE_RELATIVE;
	c->strength.stat[1].uvalue = *st;
	return 0;
}

static const struct dvb_tuner_ops av2017_ops = {
	.info = {
		.name = "Airoha AV2017",
		.frequency_min = 950000,
		.frequency_max = 2150000,
	},
	.release = av2017_release,
	.init = av2017_init,
	.sleep = av2017_sleep,
	.set_params = av2017_set_params,
	.set_frequency = av2017_set_frequency,
	.get_rf_strength = av2017_get_rf_strength,
};

struct dvb_frontend *av2017_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c, u8 address)
{
	struct av2017_priv *priv = kzalloc(sizeof(*priv), GFP_KERNEL);

	if (!priv)
		return NULL;
	priv->i2c = i2c;
	priv->address = address;
	fe->ops.tuner_ops = av2017_ops;
	fe->tuner_priv = priv;
	return fe;
}
EXPORT_SYMBOL_GPL(av2017_attach);

MODULE_AUTHOR("Luis Alves <ljalvs@gmail.com>");
MODULE_DESCRIPTION("Airoha AV2017 satellite tuner");
MODULE_LICENSE("GPL");
