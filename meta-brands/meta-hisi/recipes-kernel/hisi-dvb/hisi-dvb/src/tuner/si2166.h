/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Silicon Labs Si2166 DVB-S/S2 demodulator */
#ifndef SI2166_H
#define SI2166_H

#include <linux/dvb/frontend.h>
#include <linux/types.h>

struct dvb_frontend;
struct i2c_adapter;

struct si2166_config {
	u8 i2c_address;
	const char *firmware;
	/*
	 * Property 0x1001: transport stream mode, and 0x1008: polarity, strength and shape of the
	 * serial transport stream. Both depend on the board.
	 */
	u16 ts_mode;
	u16 ts_serial;
};

struct si2166_scan_range {
	u32 start, stop;				/* kHz at the input of the tuner */
	u32 symbol_rate_min, symbol_rate_max;		/* symbols/s */
};

/* A carrier with several streams is listed once for each of them. */
struct si2166_carrier {
	u32 frequency;		/* kHz at the input of the tuner */
	u32 symbol_rate;	/* symbols/s */
	enum fe_delivery_system delivery_system;
	enum fe_spectral_inversion inversion;
	enum fe_pilot pilot;
	enum fe_code_rate fec;
	enum fe_modulation modulation;
	enum fe_rolloff rolloff;
	int stream_id;		/* -1: one stream only */
};

/*
 * Blind scan. The frontend has to be open, voltage and tone of the LNB are up to the caller. The
 * scan ends by itself, with stop or when the frontend goes to sleep; the carriers stay until the
 * next one. While it runs, the frontend does not tune and reports no signal.
 */
struct si2166_scan_ops {
	int (*start)(struct dvb_frontend *fe, const struct si2166_scan_range *range);
	void (*stop)(struct dvb_frontend *fe);
	/* returns the number of carriers so far; *progress in percent */
	unsigned int (*state)(struct dvb_frontend *fe, bool *running, unsigned int *progress);
	int (*carrier)(struct dvb_frontend *fe, unsigned int index, struct si2166_carrier *carrier);
};

/*
 * Tuner bus behind the I2C gate of the demodulator, returned in *tuner_i2c. It exists until the
 * frontend is released. *scan is for the frontend returned.
 */
struct dvb_frontend *si2166_attach(const struct si2166_config *config, struct i2c_adapter *i2c,
				   struct i2c_adapter **tuner_i2c,
				   const struct si2166_scan_ops **scan);

#endif
