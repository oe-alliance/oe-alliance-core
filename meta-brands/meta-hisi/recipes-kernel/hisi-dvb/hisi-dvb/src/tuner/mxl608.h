/* SPDX-License-Identifier: GPL-2.0-or-later */
/* MaxLinear MxL608 tuner for DVB-T/T2/C */
#ifndef MXL608_H
#define MXL608_H

#include <linux/types.h>

struct dvb_frontend;
struct i2c_adapter;

/* values of the register field for the intermediate frequency */
#define MXL608_IF_36MHZ		13

struct mxl608_config {
	u8 i2c_address;
	bool xtal_24mhz;
	u8 xtal_cap;
	bool clk_out;
	bool supply_3v3;
	u8 if_select;		/* MXL608_IF_..., only frequencies above 35 MHz */
	u8 if_gain;
	u8 agc_set_point;	/* the AGC comes from the demodulator */
};

struct dvb_frontend *mxl608_attach(struct dvb_frontend *fe, const struct mxl608_config *config,
				   struct i2c_adapter *i2c);

#endif
