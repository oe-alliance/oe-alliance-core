/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Availink AVL6762 DVB-T/T2/C demodulator */
#ifndef AVL6762_H
#define AVL6762_H

#include <linux/types.h>

struct dvb_frontend;
struct i2c_adapter;

/* Crystal of 30 MHz, serial transport stream at DATA0. */
struct avl6762_config {
	u8 i2c_address;
	/* centre frequency behind the ADC; the ADC samples with 30 MHz */
	u32 if_hz;
	const char *firmware_t;
	const char *firmware_c;
};

struct dvb_frontend *avl6762_attach(const struct avl6762_config *config, struct i2c_adapter *i2c);

#endif
