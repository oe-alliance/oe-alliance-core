/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A3500C satellite tuner, 950 - 2150 MHz */

#ifndef A3500C_H
#define A3500C_H

#include <linux/i2c.h>
#include <media/dvb_frontend.h>

#define A3500C_ADDRESS	0x0f	/* 7 bit */

struct dvb_frontend *a3500c_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c, u8 addr);

#endif
