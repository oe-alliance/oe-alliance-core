// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * RDA5815M satellite tuner alone behind a demodulator, 950 - 2150 MHz, 27 MHz crystal
 *
 * Copyright (C) 2026 atvcaptain <openatv@gmail.com>
 *
 * This module has rda5815m.c as one half of the FTM4862 only. Its start and its registers are
 * used here. The frequency is set to 1 kHz, there it is 1 MHz: too much for small symbol rates.
 */

#include <linux/math64.h>
#include <linux/slab.h>

#include "rda5815m_sat.h"
#include "tuner_ftm4862.h"

#define RDA5815M_ID		0x58
#define RDA5815M_XTAL_KHZ	27000

struct rda5815m_sat {
	struct dual_tuner_priv bus;	/* first: rda5815m.c takes tuner_priv for it */
	struct rda5815m_config cfg;
	bool ready;
};

static int rda5815m_sat_init(struct dvb_frontend *fe)
{
	struct rda5815m_sat *priv = fe->tuner_priv;
	int ret;

	if (priv->ready)
		return 0;
	ret = rda5815m_init(fe);
	priv->ready = !ret;
	return ret;
}

/* the demodulator gives frequency (kHz) and bandwidth (Hz, symbol rate and offset) */
static int rda5815m_sat_set_params(struct dvb_frontend *fe)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	struct rda5815m_sat *priv = fe->tuner_priv;
	u32 khz = c->frequency, div, half;
	int i, ret;

	if (khz < 925000 || khz > 2180000)
		return -EINVAL;
	div = div_u64((u64)khz << 21, RDA5815M_XTAL_KHZ);
	/* half the bandwidth in MHz with a roll-off of 0.35, and 4 MHz more, as in rda5815m.c */
	half = clamp(c->bandwidth_hz / 1000, 4000U, 45000U) * 27 / 40 + 4000;

	ret = rda5815m_write_reg(&priv->bus, 0x04, 0xc1);	/* receiver off */
	if (!ret)
		ret = rda5815m_write_reg(&priv->bus, 0x2b, 0x95);
	for (i = 0; !ret && i < 4; i++)
		ret = rda5815m_write_reg(&priv->bus, 0x07 + i, div >> (24 - 8 * i));
	if (!ret)
		ret = rda5815m_write_reg(&priv->bus, 0x0b, half / 1000);
	if (!ret)
		ret = rda5815m_write_reg(&priv->bus, 0x04, 0xc3);	/* and on */
	if (!ret)
		ret = rda5815m_write_reg(&priv->bus, 0x2b, 0x97);
	msleep(5);
	return ret;
}

static void rda5815m_sat_release(struct dvb_frontend *fe)
{
	kfree(fe->tuner_priv);
	fe->tuner_priv = NULL;
}

static const struct dvb_tuner_ops rda5815m_sat_ops = {
	.info = {
		.name = "RDA5815M",
		.frequency_min_hz = 950 * MHz,
		.frequency_max_hz = 2150 * MHz,
	},
	.init = rda5815m_sat_init,
	.set_params = rda5815m_sat_set_params,
	.release = rda5815m_sat_release,
};

struct dvb_frontend *rda5815m_sat_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c,
					 u8 addr)
{
	struct rda5815m_sat *priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	u8 id = 0;

	if (!priv)
		return NULL;
	priv->cfg.i2c_address = addr;
	priv->bus.cfg = &priv->cfg;
	priv->bus.i2c = i2c;
	if (rda5815m_read_reg(&priv->bus, 0x00, &id) || id != RDA5815M_ID) {
		kfree(priv);
		return NULL;
	}
	fe->tuner_priv = priv;
	fe->ops.tuner_ops = rda5815m_sat_ops;
	return fe;
}
