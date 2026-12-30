// SPDX-License-Identifier: GPL-2.0-or-later
/* Tuner slots: reset, demodulator and RF tuner. The wiring comes from board-tuners.inc. */
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/slab.h>

#include "dvbdev.h"
#include "dvb_frontend.h"
#include "../tuner/av2017.h"
#include "../tuner/avl6762.h"
#include "../tuner/mxl608.h"
#include "../tuner/si2166.h"
#include "frontend-scan.h"
#include "board-profile.h"
#include "frontend-board.h"

struct hidvb_board {
	unsigned int id;
	unsigned int reset_gpio;
	struct dvb_frontend *fe;
	union {
		struct si2166_config si2166;
		struct avl6762_config avl6762;
	} demod;
	struct mxl608_config mxl608;
	struct hidvb_scan scan;
};

static int hidvb_board_reset(struct hidvb_board *board)
{
	int ret = gpio_request(board->reset_gpio, "tuner-reset");

	if (ret)
		return ret;
	ret = gpio_direction_output(board->reset_gpio, 1);
	if (ret) {
		gpio_free(board->reset_gpio);
		return ret;
	}
	gpio_set_value_cansleep(board->reset_gpio, 0);
	msleep(100);
	gpio_set_value_cansleep(board->reset_gpio, 1);
	msleep(50);
	return 0;
}

static struct dvb_frontend *hidvb_attach_satellite(struct hidvb_board *board,
						   const struct hidvb_slot_config *slot,
						   struct i2c_adapter *i2c)
{
	struct i2c_adapter *tuner_i2c;
	struct dvb_frontend *fe;

	board->demod.si2166 = (struct si2166_config) {
		.i2c_address = slot->demod_addr,
		.firmware = "dvb-demod-si2166-d60.fw",
		/* serial, clock not gapped */
		.ts_mode = 0x0003,
		/* clock inverted, strength and shape at maximum */
		.ts_serial = 0x1fff,
	};
	fe = dvb_attach(si2166_attach, &board->demod.si2166, i2c, &tuner_i2c, &board->scan.ops);
	if (fe && !dvb_attach(av2017_attach, fe, tuner_i2c, slot->rf_addr)) {
		dvb_frontend_detach(fe);
		return NULL;
	}
	return fe;
}

static struct dvb_frontend *hidvb_attach_terrestrial(struct hidvb_board *board,
						     const struct hidvb_slot_config *slot,
						     struct i2c_adapter *i2c)
{
	struct dvb_frontend *fe;

	board->demod.avl6762 = (struct avl6762_config) {
		.i2c_address = slot->demod_addr,
		/* 36 MHz sampled with 30 MHz */
		.if_hz = 6000000,
		.firmware_t = "dvb-demod-avl6762-dvbt.fw",
		.firmware_c = "dvb-demod-avl6762-dvbc.fw",
	};
	board->mxl608 = (struct mxl608_config) {
		.i2c_address = slot->rf_addr,
		.xtal_cap = 12,
		.clk_out = true,
		.supply_3v3 = true,
		.if_select = MXL608_IF_36MHZ,
		.if_gain = 11,
		.agc_set_point = 66,
	};
	fe = dvb_attach(avl6762_attach, &board->demod.avl6762, i2c);
	if (fe && !dvb_attach(mxl608_attach, fe, &board->mxl608, i2c)) {
		dvb_frontend_detach(fe);
		return NULL;
	}
	return fe;
}

int hidvb_board_attach(const struct hidvb_slot_config *slot, struct i2c_adapter *i2c,
		       struct hidvb_board **out_board, struct dvb_frontend **out_fe)
{
	struct hidvb_board *board = kzalloc(sizeof(*board), GFP_KERNEL);
	int ret;

	if (!board)
		return -ENOMEM;
	board->id = slot->id;
	board->reset_gpio = slot->reset_gpio;
	ret = hidvb_board_reset(board);
	if (ret) {
		kfree(board);
		return ret;
	}
	switch (slot->type) {
	case HIDVB_FRONTEND_SI2166_AV2017:
		board->fe = hidvb_attach_satellite(board, slot, i2c);
		break;
	case HIDVB_FRONTEND_AVL6762_MXL608:
		board->fe = hidvb_attach_terrestrial(board, slot, i2c);
		break;
	}
	if (!board->fe) {
		hidvb_board_detach(board);
		return -ENODEV;
	}
	*out_board = board;
	*out_fe = board->fe;
	return 0;
}

int hidvb_board_proc(struct hidvb_board *board, struct proc_dir_entry *root)
{
	if (!board->scan.ops)
		return 0;
	board->scan.fe = board->fe;
	return hidvb_scan_proc_create(&board->scan, root);
}

void hidvb_board_detach(struct hidvb_board *board)
{
	if (board->fe) {
		if (board->fe->ops.set_voltage)
			board->fe->ops.set_voltage(board->fe, SEC_VOLTAGE_OFF);
		dvb_frontend_detach(board->fe);
	}
	/* the reset stays released, as the Android system leaves it */
	gpio_free(board->reset_gpio);
	kfree(board);
}
