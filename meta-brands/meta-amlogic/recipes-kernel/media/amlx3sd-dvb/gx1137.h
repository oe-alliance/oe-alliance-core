/* SPDX-License-Identifier: GPL-2.0-or-later */
/* NationalChip GX1137 DVB-S/S2/S2X demodulator */

#ifndef GX1137_H
#define GX1137_H

#include <linux/i2c.h>
#include <media/dvb_frontend.h>

struct gx1137_config {
	u8 i2c_address;		/* 7 bit */
};

/* The chip has to be out of its reset. The tuner is attached by the caller. */
struct dvb_frontend *gx1137_attach(const struct gx1137_config *cfg, struct i2c_adapter *i2c);
/* Start values, once the tuner is attached and right after another reset. 1: see there. */
int gx1137_start(struct dvb_frontend *fe);

#endif
