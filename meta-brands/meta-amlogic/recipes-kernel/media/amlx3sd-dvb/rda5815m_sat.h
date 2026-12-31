/* SPDX-License-Identifier: GPL-2.0-or-later */
/* RDA5815M satellite tuner alone behind a demodulator, 950 - 2150 MHz */

#ifndef RDA5815M_SAT_H
#define RDA5815M_SAT_H

#include <linux/i2c.h>
#include <media/dvb_frontend.h>

#define RDA5815M_ADDRESS	0x0c	/* 7 bit */

struct dvb_frontend *rda5815m_sat_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c,
					 u8 addr);

#endif
