/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Airoha AV2017 satellite tuner */
#ifndef AV2017_H
#define AV2017_H

#include <linux/types.h>

struct dvb_frontend;
struct i2c_adapter;

/* crystal of 27 MHz */
struct dvb_frontend *av2017_attach(struct dvb_frontend *fe, struct i2c_adapter *i2c, u8 address);

#endif
