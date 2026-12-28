/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * MaxLinear MxL248 DVB-C tuner and demodulator
 */

#ifndef MXL248_H
#define MXL248_H

#include <linux/i2c.h>
#include <media/dvb_frontend.h>

#define MXL248_FIRMWARE "dvb-demod-mxl248.fw"

struct mxl248_config {
	u8 i2c_address;
	bool ts_parallel;
};

struct dvb_frontend *mxl248_attach(const struct mxl248_config *cfg, struct i2c_adapter *i2c);

#endif
