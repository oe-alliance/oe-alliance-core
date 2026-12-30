// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Silicon Labs Si2166 DVB-S/S2 demodulator
 *
 * Satellite part of the Si2183 driver by Luis Alves <ljalvs@gmail.com> (TBS linux_media). Changes:
 * Linux 4.4 and dvb_attach, chip revision Si2166-D60, LNB supply at the GPIOs of the demodulator,
 * bus locked for a complete command, transport stream settings of the board.
 */
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/i2c.h>
#include <linux/i2c-mux.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <asm/unaligned.h>

#include "dvb_frontend.h"
#include "si2166.h"

#define SI2166_PROP_SCAN_SAT_CONFIG	0x0302
#define SI2166_PROP_SCAN_FMIN	0x0303
#define SI2166_PROP_SCAN_FMAX	0x0304
#define SI2166_PROP_SCAN_SR_MIN	0x0305
#define SI2166_PROP_SCAN_SR_MAX	0x0306
#define SI2166_PROP_SCAN_INT_SENSE	0x0307
#define SI2166_PROP_SCAN_IEN	0x0308
#define SI2166_PROP_TS_MODE	0x1001
#define SI2166_PROP_IEN		0x1006
#define SI2166_PROP_INT_SENSE	0x1007
#define SI2166_PROP_TS_SERIAL	0x1008
#define SI2166_PROP_MODE	0x100a
#define SI2166_PROP_FER_RESOL	0x100c
#define SI2166_PROP_SQI		0x100f
#define SI2166_PROP_DVBS2_SR	0x1401
#define SI2166_PROP_DVBS_SR	0x1501

#define SI2166_TIMEOUT_MS	500
#define SI2166_ARGLEN		30
/* line of the firmware file: number of valid bytes, 16 bytes */
#define SI2166_FW_LINE		17

#define SI2166_SCAN_CARRIERS	512
/* between two carriers, as in the Android system of the box */
#define SI2166_SCAN_TIMEOUT_MS	20000

enum { SI2166_SCAN_START = 1, SI2166_SCAN_RESUME, SI2166_SCAN_ABORT };
enum { SI2166_SCAN_SEARCHING = 1, SI2166_SCAN_ENDED, SI2166_SCAN_ERROR, SI2166_SCAN_TUNE, SI2166_SCAN_FOUND };

struct si2166_cmd {
	u8 args[SI2166_ARGLEN];
	unsigned int wlen;
	unsigned int rlen;
};

struct si2166_scan {
	struct mutex lock;		/* start and stop */
	struct task_struct *thread;	/* until it is stopped, also when done */
	struct si2166_scan_range range;
	struct si2166_carrier *carriers;
	unsigned int count;
	unsigned int progress;
	bool running;
};

struct si2166_dev {
	struct dvb_frontend fe;
	const struct si2166_config *config;
	struct i2c_adapter *i2c;
	struct i2c_adapter *tuner_i2c;
	enum fe_delivery_system delivery_system;
	enum fe_status fe_status;
	u8 stat_resp;
	bool fw_loaded;
	bool active;
	struct si2166_scan scan;
};

static int si2166_transfer(struct si2166_dev *dev, u16 flags, u8 *buf, unsigned int len)
{
	struct i2c_msg msg = {
		.addr = dev->config->i2c_address,
		.flags = flags,
		.len = len,
		.buf = buf,
	};
	int ret = __i2c_transfer(dev->i2c, &msg, 1);

	if (ret < 0)
		return ret;
	return ret == 1 ? 0 : -EREMOTEIO;
}

/* The caller holds the lock of the adapter. */
static int si2166_execute_locked(struct si2166_dev *dev, struct si2166_cmd *cmd)
{
	unsigned long timeout;
	int ret;

	if (cmd->wlen) {
		ret = si2166_transfer(dev, 0, cmd->args, cmd->wlen);
		if (ret)
			return ret;
	}
	if (!cmd->rlen)
		return 0;

	timeout = jiffies + msecs_to_jiffies(SI2166_TIMEOUT_MS);
	for (;;) {
		bool last = time_after(jiffies, timeout);

		ret = si2166_transfer(dev, I2C_M_RD, cmd->args, cmd->rlen);
		if (ret)
			return ret;
		if (cmd->args[0] & 0x80)
			break;
		if (last)
			return -ETIMEDOUT;
		usleep_range(500, 1000);
	}
	/* error bit */
	return cmd->args[0] & 0x40 ? -EREMOTEIO : 0;
}

/* A command and its reply belong together, the gate for the tuner is a command as well. */
static int si2166_execute(struct si2166_dev *dev, struct si2166_cmd *cmd)
{
	int ret;

	i2c_lock_adapter(dev->i2c);
	ret = si2166_execute_locked(dev, cmd);
	i2c_unlock_adapter(dev->i2c);
	return ret;
}

static int si2166_command(struct si2166_dev *dev, struct si2166_cmd *cmd, const char *args,
			  unsigned int wlen, unsigned int rlen)
{
	memset(cmd->args, 0, sizeof(cmd->args));
	memcpy(cmd->args, args, wlen);
	cmd->wlen = wlen;
	cmd->rlen = rlen;
	return si2166_execute(dev, cmd);
}

static int si2166_set_prop(struct si2166_dev *dev, u16 prop, u16 value)
{
	const char args[] = { 0x14, 0x00, prop, prop >> 8, value, value >> 8 };
	struct si2166_cmd cmd;
	int ret = si2166_command(dev, &cmd, args, sizeof(args), 4);

	if (ret)
		dev_err(&dev->i2c->dev, "si2166: property %04x failed (%d)\n", prop, ret);
	return ret;
}

static enum fe_modulation si2166_modulation(u8 code)
{
	switch (code & 0x3f) {
	case 0x0e:
		return PSK_8;
	case 0x14:
		return APSK_16;
	case 0x15:
		return APSK_32;
	default:
		return QPSK;
	}
}

static enum fe_code_rate si2166_code_rate(u8 code)
{
	switch (code & 0x1f) {
	case 0x01:
		return FEC_1_2;
	case 0x02:
		return FEC_2_3;
	case 0x03:
		return FEC_3_4;
	case 0x04:
		return FEC_4_5;
	case 0x05:
		return FEC_5_6;
	case 0x06:
		return FEC_6_7;
	case 0x07:
		return FEC_7_8;
	case 0x08:
		return FEC_8_9;
	case 0x09:
		return FEC_9_10;
	case 0x0c:
		return FEC_2_5;
	case 0x0d:
		return FEC_3_5;
	default:
		return FEC_AUTO;
	}
}

static enum fe_rolloff si2166_rolloff(u8 code)
{
	switch (code & 0x07) {
	case 0x00:
		return ROLLOFF_35;
	case 0x01:
		return ROLLOFF_25;
	case 0x02:
		return ROLLOFF_20;
	default:
		return ROLLOFF_AUTO;
	}
}

static int si2166_read_status(struct dvb_frontend *fe, enum fe_status *status)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	bool s2 = dev->delivery_system == SYS_DVBS2;
	struct si2166_cmd cmd;
	u16 agc;
	int ret;

	*status = 0;
	if (!dev->active)
		return -EAGAIN;
	if (READ_ONCE(dev->scan.running))
		return 0;
	/* not tuned yet */
	if (dev->delivery_system == SYS_UNDEFINED || dev->delivery_system != c->delivery_system)
		return 0;

	ret = si2166_command(dev, &cmd, s2 ? "\x70\x01" : "\x60\x01", 2, s2 ? 13 : 10);
	if (ret) {
		dev_err(&dev->i2c->dev, "si2166: status failed (%d)\n", ret);
		return ret;
	}

	dev->stat_resp = cmd.args[2];
	c->cnr.len = 1;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	switch ((dev->stat_resp >> 1) & 0x03) {
	case 0x01:
		*status = FE_HAS_SIGNAL | FE_HAS_CARRIER;
		break;
	case 0x03:
		*status = FE_HAS_SIGNAL | FE_HAS_CARRIER | FE_HAS_VITERBI | FE_HAS_SYNC |
			  FE_HAS_LOCK;
		/* quarter dB; relative: 100 % = 16 dB as in Enigma2 */
		c->cnr.len = 2;
		c->cnr.stat[0].scale = FE_SCALE_DECIBEL;
		c->cnr.stat[0].svalue = (s64)cmd.args[3] * 250;
		c->cnr.stat[1].scale = FE_SCALE_RELATIVE;
		c->cnr.stat[1].uvalue = min_t(u32, cmd.args[3] * 1024, 0xffff);

		c->fec_inner = si2166_code_rate(cmd.args[9]);
		if (s2) {
			c->modulation = si2166_modulation(cmd.args[8]);
			c->rolloff = si2166_rolloff(cmd.args[10]);
			c->pilot = cmd.args[8] & 0x80 ? PILOT_ON : PILOT_OFF;
		} else {
			c->modulation = QPSK;
			c->rolloff = ROLLOFF_35;
			c->pilot = PILOT_AUTO;
		}
		break;
	}
	dev->fe_status = *status;

	if (fe->ops.tuner_ops.get_rf_strength &&
	    !si2166_command(dev, &cmd, "\x8a\x00\x00\x00\x00\x00", 6, 3)) {
		agc = cmd.args[1];
		fe->ops.tuner_ops.get_rf_strength(fe, &agc);
	}
	return 0;
}

static int si2166_read_snr(struct dvb_frontend *fe, u16 *snr)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	*snr = c->cnr.len > 1 ? (u16)c->cnr.stat[1].uvalue : 0;
	return 0;
}

static int si2166_read_signal_strength(struct dvb_frontend *fe, u16 *strength)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	*strength = c->strength.len > 1 ? (u16)c->strength.stat[1].uvalue : 0;
	return 0;
}

static int si2166_read_ber(struct dvb_frontend *fe, u32 *ber)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct si2166_cmd cmd;
	int ret;

	*ber = 0;
	if (!dev->active || !(dev->fe_status & FE_HAS_LOCK))
		return 0;
	ret = si2166_command(dev, &cmd, "\x82\x00", 2, 3);
	/* mantissa * 10^-exponent; the unit of the DVB API is 1e-7 here */
	if (!ret && (cmd.args[1] & 0x0f) <= 8) {
		u32 value = cmd.args[2] & 0x0f;
		int exponent;

		for (exponent = cmd.args[1] & 0x0f; exponent < 8; exponent++)
			value *= 10;
		*ber = value / 10;
	}
	return ret;
}

static int si2166_read_ucblocks(struct dvb_frontend *fe, u32 *ucblocks)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct si2166_cmd cmd;
	int ret;

	*ucblocks = 0;
	if (!dev->active || !(dev->stat_resp & 0x10))
		return 0;
	ret = si2166_command(dev, &cmd, "\x84\x00", 2, 3);
	if (!ret)
		*ucblocks = (cmd.args[2] << 8) | cmd.args[1];
	return ret;
}

/* The scrambling code of the PLS root sequence number of the DVB-S2 standard. */
static u32 si2166_root_code(u32 gold)
{
	u32 state = 1;

	while (gold--)
		state = (state >> 1) | (((state ^ (state >> 7)) & 1) << 17);
	return state;
}

static int si2166_set_frontend(struct dvb_frontend *fe)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	u16 mode = 0x08, symbol_rate = c->symbol_rate / 1000;
	bool mis = c->stream_id != NO_STREAM_ID_FILTER;
	struct si2166_cmd cmd;
	int ret;

	if (!dev->active)
		return -EAGAIN;
	switch (c->delivery_system) {
	case SYS_DVBS:
		mode |= 0x80;
		break;
	case SYS_DVBS2:
		mode |= 0x90;
		break;
	default:
		return -EINVAL;
	}
	if (c->inversion == INVERSION_ON)
		mode |= 0x100;

	dev->delivery_system = SYS_UNDEFINED;
	dev->fe_status = 0;
	if (fe->ops.tuner_ops.set_params) {
		ret = fe->ops.tuner_ops.set_params(fe);
		if (ret) {
			dev_err(&dev->i2c->dev, "si2166: tuner failed (%d)\n", ret);
			return ret;
		}
	}

	/* AGC of the tuner at MP_D, inverted; the second AGC output is not used */
	ret = si2166_command(dev, &cmd, "\x8a\x1d\x12\x00\x00\x00", 6, 3);
	if (ret)
		return ret;
	ret = si2166_set_prop(dev, SI2166_PROP_MODE, mode);
	if (ret)
		return ret;
	if (c->delivery_system == SYS_DVBS) {
		ret = si2166_set_prop(dev, SI2166_PROP_DVBS_SR, symbol_rate);
	} else {
		char stream[] = { 0x71, c->stream_id, mis };
		char pls[8] = { 0x73 };
		u32 code = 0;

		ret = si2166_set_prop(dev, SI2166_PROP_DVBS2_SR, symbol_rate);
		if (ret)
			return ret;
		if (!mis)
			stream[1] = 0;
		ret = si2166_command(dev, &cmd, stream, sizeof(stream), 1);
		if (ret)
			return ret;
		/* bits 26-27: number is a gold code, bits 8-25: number */
		if (mis) {
			code = (c->stream_id >> 8) & 0x3ffff;
			if ((c->stream_id >> 26) & 3)
				code = si2166_root_code(code);
		}
		pls[1] = code > 0;
		pls[4] = code;
		pls[5] = code >> 8;
		pls[6] = code >> 16;
		ret = si2166_command(dev, &cmd, pls, sizeof(pls), 1);
	}
	if (ret)
		return ret;

	/* restart the demodulator */
	ret = si2166_command(dev, &cmd, "\x85", 1, 1);
	if (!ret)
		dev->delivery_system = c->delivery_system;
	return ret;
}

static struct si2166_dev *si2166_dev(struct dvb_frontend *fe)
{
	return fe->demodulator_priv;
}

static int si2166_scan_status(struct si2166_dev *dev, struct si2166_cmd *cmd, bool acknowledge)
{
	const char args[] = { 0x30, acknowledge };

	return si2166_command(dev, cmd, args, sizeof(args), 11);
}

/* The status, once the demodulator is ready for the next command of the scan. */
static int si2166_scan_ready(struct si2166_dev *dev, struct si2166_cmd *cmd, bool acknowledge)
{
	unsigned int i;
	int ret = si2166_scan_status(dev, cmd, acknowledge);

	for (i = 0; !ret && (cmd->args[2] & 0x01) && i < 50; i++) {
		usleep_range(2000, 2500);
		ret = si2166_scan_status(dev, cmd, false);
	}
	return ret;
}

static int si2166_scan_control(struct si2166_dev *dev, u8 action, u32 frequency)
{
	const char args[] = { 0x31, action, 0, 0, frequency, frequency >> 8, frequency >> 16,
			      frequency >> 24 };
	struct si2166_cmd cmd;

	return si2166_command(dev, &cmd, args, sizeof(args), 1);
}

static int si2166_scan_wait(struct si2166_dev *dev, struct si2166_cmd *cmd)
{
	unsigned long timeout = jiffies + msecs_to_jiffies(SI2166_SCAN_TIMEOUT_MS);
	u8 status;
	int ret;

	for (;;) {
		i2c_lock_adapter(dev->i2c);
		ret = si2166_transfer(dev, I2C_M_RD, &status, 1);
		i2c_unlock_adapter(dev->i2c);
		if (ret)
			return ret;
		/* interrupt of the scan */
		if (status & 0x02)
			return si2166_scan_ready(dev, cmd, true);
		if (kthread_should_stop())
			return -EINTR;
		if (time_after(jiffies, timeout))
			return -ETIMEDOUT;
		msleep(10);
	}
}

/* Order and values as in the Android system of the box. */
static int si2166_scan_setup(struct si2166_dev *dev, const struct si2166_scan_range *range)
{
	const struct {
		u16 prop, value;
	} props[] = {
		/* bandwidth 8, modulation automatic, DVB-S and DVB-S2 */
		{ SI2166_PROP_MODE, 0x04f8 },
		{ SI2166_PROP_SCAN_FMIN, (u64)range->start * 1000 >> 16 },
		{ SI2166_PROP_SCAN_FMAX, (u64)range->stop * 1000 >> 16 },
		{ SI2166_PROP_SCAN_SR_MIN, range->symbol_rate_min / 1000 },
		{ SI2166_PROP_SCAN_SR_MAX, range->symbol_rate_max / 1000 },
		{ SI2166_PROP_SCAN_IEN, 0x0003 },
		{ SI2166_PROP_SCAN_INT_SENSE, 0x0201 },
		{ SI2166_PROP_SCAN_SAT_CONFIG, 0x0301 },
	};
	struct si2166_cmd cmd;
	unsigned int i;
	int ret;

	ret = si2166_scan_control(dev, SI2166_SCAN_ABORT, 0);
	/* AGC of the tuner as for the reception, no filter for a stream, no scrambling code */
	if (!ret)
		ret = si2166_command(dev, &cmd, "\x8a\x1d\x12\x00\x00\x00", 6, 3);
	if (!ret)
		ret = si2166_command(dev, &cmd, "\x71\x00\x00", 3, 1);
	if (!ret)
		ret = si2166_command(dev, &cmd, "\x73\x00\x00\x00\x00\x00\x00\x00", 8, 1);
	for (i = 0; !ret && i < ARRAY_SIZE(props); i++)
		ret = si2166_set_prop(dev, props[i].prop, props[i].value);
	/* restart the demodulator */
	if (!ret)
		ret = si2166_command(dev, &cmd, "\x85", 1, 1);
	return ret;
}

static void si2166_scan_add(struct si2166_scan *scan, const struct si2166_carrier *carrier)
{
	unsigned int i;

	/* neighbouring windows overlap */
	for (i = 0; i < scan->count; i++) {
		const struct si2166_carrier *known = &scan->carriers[i];

		if (known->stream_id == carrier->stream_id &&
		    abs((int)(known->frequency - carrier->frequency)) <
		    min(known->symbol_rate, carrier->symbol_rate) / 2000)
			return;
	}
	if (scan->count == SI2166_SCAN_CARRIERS)
		return;
	scan->carriers[scan->count] = *carrier;
	/* readers take no lock: first the carrier, then the number */
	smp_store_release(&scan->count, scan->count + 1);
}

/* The demodulator has locked on the carrier it has found. */
static void si2166_scan_found(struct si2166_dev *dev, const struct si2166_cmd *found)
{
	struct si2166_carrier carrier = {
		.frequency = get_unaligned_le32(&found->args[4]),
		.symbol_rate = get_unaligned_le16(&found->args[8]) * 1000,
		.delivery_system = (found->args[10] & 0x0f) == 9 ? SYS_DVBS2 : SYS_DVBS,
		.inversion = INVERSION_AUTO,
		.pilot = PILOT_AUTO,
		.fec = FEC_AUTO,
		.modulation = QPSK,
		.rolloff = ROLLOFF_35,
		.stream_id = -1,
	};
	bool s2 = carrier.delivery_system == SYS_DVBS2;
	unsigned int streams = 0, i;
	struct si2166_cmd cmd;

	if (!si2166_command(dev, &cmd, s2 ? "\x70\x01" : "\x60\x01", 2, s2 ? 13 : 10)) {
		carrier.fec = si2166_code_rate(cmd.args[9]);
		if (s2) {
			carrier.modulation = si2166_modulation(cmd.args[8]);
			carrier.pilot = cmd.args[8] & 0x80 ? PILOT_ON : PILOT_OFF;
			carrier.rolloff = si2166_rolloff(cmd.args[10]);
			streams = cmd.args[11];
		}
	}
	dev_dbg(&dev->i2c->dev, "si2166: %u kHz, %u symbols/s, %s, %u streams\n",
		carrier.frequency, carrier.symbol_rate, s2 ? "DVB-S2" : "DVB-S", streams);
	if (streams < 2) {
		si2166_scan_add(&dev->scan, &carrier);
		return;
	}
	for (i = 0; i < streams; i++) {
		const char args[] = { 0x72, i };

		if (si2166_command(dev, &cmd, args, sizeof(args), 4))
			break;
		carrier.stream_id = cmd.args[1];
		carrier.modulation = si2166_modulation(cmd.args[2]);
		carrier.fec = si2166_code_rate(cmd.args[3]);
		si2166_scan_add(&dev->scan, &carrier);
	}
}

/* The demodulator walks through the band and asks for the tuner to follow. */
static int si2166_scan_band(struct si2166_dev *dev)
{
	const struct si2166_scan_range *range = &dev->scan.range;
	u32 frequency = range->start;
	u8 action = SI2166_SCAN_START;
	struct si2166_cmd cmd;
	int ret = si2166_scan_setup(dev, range);

	while (!ret) {
		ret = si2166_scan_ready(dev, &cmd, false);
		if (!ret)
			ret = si2166_scan_control(dev, action, frequency);
		/* it also reports that the search has begun and takes no command then */
		do {
			if (!ret)
				ret = si2166_scan_wait(dev, &cmd);
		} while (!ret && (cmd.args[3] & 0x3f) == SI2166_SCAN_SEARCHING);
		if (ret)
			break;
		action = SI2166_SCAN_RESUME;
		switch (cmd.args[3] & 0x3f) {
		case SI2166_SCAN_TUNE:
			frequency = get_unaligned_le32(&cmd.args[4]);
			ret = dev->fe.ops.tuner_ops.set_frequency(&dev->fe, frequency);
			if (frequency > range->start && frequency < range->stop)
				WRITE_ONCE(dev->scan.progress, (frequency - range->start) * 100 /
					   (range->stop - range->start));
			break;
		case SI2166_SCAN_FOUND:
			si2166_scan_found(dev, &cmd);
			break;
		case SI2166_SCAN_ENDED:
			return 0;
		case SI2166_SCAN_ERROR:
			ret = -EIO;
			break;
		}
	}
	return ret;
}

static int si2166_scan_thread(void *data)
{
	struct si2166_dev *dev = data;
	int ret = si2166_scan_band(dev);

	if (ret && ret != -EINTR)
		dev_err(&dev->i2c->dev, "si2166: blind scan failed (%d)\n", ret);
	si2166_scan_control(dev, SI2166_SCAN_ABORT, 0);
	si2166_set_prop(dev, SI2166_PROP_SCAN_IEN, 0);
	WRITE_ONCE(dev->scan.progress, 100);
	WRITE_ONCE(dev->scan.running, false);

	/* wait for kthread_stop */
	set_current_state(TASK_INTERRUPTIBLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_INTERRUPTIBLE);
	}
	__set_current_state(TASK_RUNNING);
	return ret;
}

/* The caller holds the lock of the scan. */
static void si2166_scan_end(struct si2166_dev *dev)
{
	if (dev->scan.thread)
		kthread_stop(dev->scan.thread);
	dev->scan.thread = NULL;
}

static void si2166_scan_stop(struct dvb_frontend *fe)
{
	struct si2166_dev *dev = si2166_dev(fe);

	mutex_lock(&dev->scan.lock);
	si2166_scan_end(dev);
	mutex_unlock(&dev->scan.lock);
}

static int si2166_scan_start(struct dvb_frontend *fe, const struct si2166_scan_range *range)
{
	const struct dvb_frontend_info *info = &fe->ops.info;
	struct si2166_dev *dev = si2166_dev(fe);
	struct si2166_scan *scan = &dev->scan;
	struct task_struct *thread;
	int ret = 0;

	if (range->start < info->frequency_min || range->stop > info->frequency_max ||
	    range->start >= range->stop || range->symbol_rate_min < info->symbol_rate_min ||
	    range->symbol_rate_min >= range->symbol_rate_max)
		return -EINVAL;

	mutex_lock(&scan->lock);
	if (scan->running) {
		ret = -EBUSY;
		goto out;
	}
	if (!dev->active) {
		ret = -EAGAIN;
		goto out;
	}
	si2166_scan_end(dev);
	if (!scan->carriers)
		scan->carriers = kcalloc(SI2166_SCAN_CARRIERS, sizeof(*scan->carriers), GFP_KERNEL);
	if (!scan->carriers) {
		ret = -ENOMEM;
		goto out;
	}
	scan->range = *range;
	scan->range.symbol_rate_max = min(range->symbol_rate_max, info->symbol_rate_max);
	scan->count = 0;
	scan->progress = 0;
	/* no status until the frontend is tuned again */
	dev->delivery_system = SYS_UNDEFINED;
	dev->fe_status = 0;
	WRITE_ONCE(scan->running, true);
	thread = kthread_run(si2166_scan_thread, dev, "si2166-scan");
	if (IS_ERR(thread)) {
		WRITE_ONCE(scan->running, false);
		ret = PTR_ERR(thread);
	} else {
		scan->thread = thread;
	}
out:
	mutex_unlock(&scan->lock);
	return ret;
}

static unsigned int si2166_scan_state(struct dvb_frontend *fe, bool *running,
				      unsigned int *progress)
{
	struct si2166_scan *scan = &si2166_dev(fe)->scan;

	*running = READ_ONCE(scan->running);
	*progress = READ_ONCE(scan->progress);
	return smp_load_acquire(&scan->count);
}

static int si2166_scan_carrier(struct dvb_frontend *fe, unsigned int index,
			       struct si2166_carrier *carrier)
{
	struct si2166_scan *scan = &si2166_dev(fe)->scan;

	if (index >= smp_load_acquire(&scan->count))
		return -EINVAL;
	*carrier = scan->carriers[index];
	return 0;
}

static const struct si2166_scan_ops si2166_scan_ops = {
	.start = si2166_scan_start,
	.stop = si2166_scan_stop,
	.state = si2166_scan_state,
	.carrier = si2166_scan_carrier,
};

static int si2166_load_firmware(struct si2166_dev *dev)
{
	const struct firmware *fw;
	struct si2166_cmd cmd;
	size_t pos;
	int ret;

	ret = request_firmware(&fw, dev->config->firmware, &dev->i2c->dev);
	if (ret) {
		dev_err(&dev->i2c->dev, "si2166: firmware %s not found\n", dev->config->firmware);
		return ret;
	}
	if (!fw->size || fw->size % SI2166_FW_LINE)
		ret = -EINVAL;
	for (pos = 0; !ret && pos < fw->size; pos += SI2166_FW_LINE) {
		unsigned int len = fw->data[pos];

		if (!len || len >= SI2166_FW_LINE) {
			ret = -EINVAL;
			break;
		}
		ret = si2166_command(dev, &cmd, fw->data + pos + 1, len, 1);
	}
	release_firmware(fw);
	if (ret)
		dev_err(&dev->i2c->dev, "si2166: firmware line %zu failed (%d)\n",
			pos / SI2166_FW_LINE, ret);
	return ret;
}

static int si2166_boot(struct si2166_dev *dev)
{
	struct si2166_cmd cmd;
	int ret;

	/* power up from reset */
	ret = si2166_command(dev, &cmd, "\xc0\x06\x01\x0f\x00\x20\x30\x01", 8, 1);
	if (ret)
		return ret;
	usleep_range(10000, 12000);
	ret = si2166_command(dev, &cmd, "\x02", 1, 13);
	if (ret)
		return ret;
	dev_info(&dev->i2c->dev, "si2166: found Si21%u-%c%c%c build %u rom %u\n", cmd.args[2],
		 (cmd.args[1] & 0x0f) + 0x40, cmd.args[3], cmd.args[4], cmd.args[5], cmd.args[12]);
	/* the firmware belongs to this ROM: same check as in the Android system of the box */
	if (cmd.args[2] != 66 || (cmd.args[1] & 0x0f) != 4 || cmd.args[3] != 0x36 ||
	    cmd.args[4] != 0x30 || cmd.args[5] != 1 || cmd.args[12] != 2)
		return -ENODEV;

	ret = si2166_load_firmware(dev);
	if (ret)
		return ret;
	ret = si2166_command(dev, &cmd, "\x01\x01", 2, 1);
	if (ret)
		return ret;
	ret = si2166_command(dev, &cmd, "\x11", 1, 10);
	if (ret)
		return ret;
	dev_info(&dev->i2c->dev, "si2166: firmware %c.%c.%u\n", cmd.args[6], cmd.args[7],
		 cmd.args[8]);

	ret = si2166_set_prop(dev, SI2166_PROP_TS_MODE, dev->config->ts_mode);
	if (!ret)
		ret = si2166_set_prop(dev, SI2166_PROP_TS_SERIAL, dev->config->ts_serial);
	if (!ret)
		ret = si2166_set_prop(dev, SI2166_PROP_FER_RESOL, 0x12);
	if (!ret)
		ret = si2166_set_prop(dev, SI2166_PROP_IEN, 0);
	if (!ret)
		ret = si2166_set_prop(dev, SI2166_PROP_INT_SENSE, 0x2000);
	if (!ret)
		ret = si2166_set_prop(dev, SI2166_PROP_SQI, 0x1e);
	if (!ret)
		dev->fw_loaded = true;
	return ret;
}

/* start the clock: crystal of 27 MHz at the demodulator */
static int si2166_start_clock(struct si2166_dev *dev)
{
	struct si2166_cmd cmd;

	return si2166_command(dev, &cmd, "\xc0\x12\x00\x00\x00\x06\x16\x00\x00\x00\x00\x00\x00",
			      13, 0);
}

static int si2166_wake_up(struct si2166_dev *dev)
{
	struct si2166_cmd cmd;
	int ret = si2166_start_clock(dev);

	if (!ret)
		ret = si2166_command(dev, &cmd, "\xc0\x06\x08\x0f\x00\x20\x31\x01", 8, 0);
	if (ret)
		return ret;
	/* It hangs if it is asked for the reply to this command. */
	usleep_range(10000, 12000);
	/* any answer will do, here the version of the firmware */
	return si2166_command(dev, &cmd, "\x11", 1, 10);
}

static int si2166_init(struct dvb_frontend *fe)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	int ret = -ENODEV;

	if (dev->active)
		return 0;
	c->cnr.len = 1;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	c->strength.len = 1;
	c->strength.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	dev->delivery_system = SYS_UNDEFINED;
	dev->fe_status = 0;
	dev->stat_resp = 0;

	if (dev->fw_loaded) {
		ret = si2166_wake_up(dev);
		if (ret) {
			dev_warn(&dev->i2c->dev, "si2166: no wake-up (%d), starting again\n", ret);
			dev->fw_loaded = false;
		}
	}
	if (ret) {
		ret = si2166_start_clock(dev);
		if (!ret)
			ret = si2166_boot(dev);
	}
	if (ret)
		dev_err(&dev->i2c->dev, "si2166: init failed (%d)\n", ret);
	else
		dev->active = true;
	return ret;
}

static int si2166_sleep(struct dvb_frontend *fe)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	struct si2166_cmd cmd;

	if (!dev->active)
		return 0;
	mutex_lock(&dev->scan.lock);
	si2166_scan_end(dev);
	dev->active = false;
	mutex_unlock(&dev->scan.lock);
	return si2166_command(dev, &cmd, "\x13", 1, 0);
}

static int si2166_tune(struct dvb_frontend *fe, bool re_tune, unsigned int mode_flags,
		       unsigned int *delay, enum fe_status *status)
{
	*delay = HZ / 5;
	if (re_tune && !READ_ONCE(si2166_dev(fe)->scan.running)) {
		int ret = si2166_set_frontend(fe);

		if (ret)
			return ret;
	}
	return si2166_read_status(fe, status);
}

static enum dvbfe_algo si2166_get_algo(struct dvb_frontend *fe)
{
	return DVBFE_ALGO_HW;
}

/* GPIO1 switches the LNB supply on, GPIO0 selects 18 V. 2: low, 3: high, 0: no change */
static int si2166_set_voltage(struct dvb_frontend *fe, enum fe_sec_voltage voltage)
{
	struct si2166_dev *dev = fe->demodulator_priv;
	char args[] = { 0x12, 2, 3 };
	struct si2166_cmd cmd;
	int ret;

	switch (voltage) {
	case SEC_VOLTAGE_13:
		break;
	case SEC_VOLTAGE_18:
		args[1] = 3;
		break;
	case SEC_VOLTAGE_OFF:
		args[2] = 2;
		break;
	default:
		return -EINVAL;
	}
	/* The supply was switched off before standby. */
	if (!dev->active)
		return voltage == SEC_VOLTAGE_OFF ? 0 : -EAGAIN;
	ret = si2166_command(dev, &cmd, args, sizeof(args), 3);
	if (ret)
		dev_err(&dev->i2c->dev, "si2166: LNB voltage failed (%d)\n", ret);
	return ret;
}

static int si2166_send_diseqc(struct si2166_dev *dev, u8 flags, const u8 *msg, u8 len)
{
	char args[8] = { 0x8c };
	struct si2166_cmd cmd;
	int ret;

	if (!dev->active)
		return -EAGAIN;
	/* bit 0: enable, 1: continuous tone, 2: burst, 3: burst B, 4: end of sequence */
	args[1] = 0x01 | flags | len << 5;
	if (len)
		memcpy(&args[2], msg, len);
	ret = si2166_command(dev, &cmd, args, sizeof(args), 1);
	if (ret)
		dev_err(&dev->i2c->dev, "si2166: DiSEqC failed (%d)\n", ret);
	return ret;
}

static int si2166_set_tone(struct dvb_frontend *fe, enum fe_sec_tone_mode tone)
{
	return si2166_send_diseqc(fe->demodulator_priv, 0x10 | (tone == SEC_TONE_ON ? 0x02 : 0),
				  NULL, 0);
}

static int si2166_send_burst(struct dvb_frontend *fe, enum fe_sec_mini_cmd burst)
{
	return si2166_send_diseqc(fe->demodulator_priv, 0x14 | (burst == SEC_MINI_B ? 0x08 : 0),
				  NULL, 0);
}

static int si2166_send_master_cmd(struct dvb_frontend *fe, struct dvb_diseqc_master_cmd *d)
{
	unsigned int pos = 0;

	if (!d->msg_len || d->msg_len > sizeof(d->msg))
		return -EINVAL;
	while (pos < d->msg_len) {
		u8 len = min_t(unsigned int, d->msg_len - pos, 6);
		int ret = si2166_send_diseqc(fe->demodulator_priv,
					     pos + len == d->msg_len ? 0x10 : 0, d->msg + pos, len);

		if (ret)
			return ret;
		pos += len;
		/* 13.5 ms per byte */
		msleep(14 * len + 1);
	}
	return 0;
}

static int si2166_select(struct i2c_adapter *adapter, void *priv, u32 channel)
{
	struct si2166_cmd cmd = { .args = { 0xc0, 0x0d, 0x01 }, .wlen = 3 };

	return si2166_execute_locked(priv, &cmd);
}

static int si2166_deselect(struct i2c_adapter *adapter, void *priv, u32 channel)
{
	struct si2166_cmd cmd = { .args = { 0xc0, 0x0d, 0x00 }, .wlen = 3 };

	return si2166_execute_locked(priv, &cmd);
}

static void si2166_release(struct dvb_frontend *fe)
{
	struct si2166_dev *dev = fe->demodulator_priv;

	si2166_scan_stop(fe);
	i2c_del_mux_adapter(dev->tuner_i2c);
	kfree(dev->scan.carriers);
	kfree(dev);
}

static const struct dvb_frontend_ops si2166_ops = {
	.delsys = { SYS_DVBS, SYS_DVBS2 },
	.info = {
		.name = "Silicon Labs Si2166",
		.frequency_min = 950000,
		.frequency_max = 2150000,
		.symbol_rate_min = 1000000,
		.symbol_rate_max = 45000000,
		.caps = FE_CAN_INVERSION_AUTO | FE_CAN_FEC_1_2 | FE_CAN_FEC_2_3 | FE_CAN_FEC_3_4 |
			FE_CAN_FEC_4_5 | FE_CAN_FEC_5_6 | FE_CAN_FEC_6_7 | FE_CAN_FEC_7_8 |
			FE_CAN_FEC_8_9 | FE_CAN_FEC_AUTO | FE_CAN_QPSK | FE_CAN_2G_MODULATION |
			FE_CAN_MULTISTREAM,
	},
	.release = si2166_release,
	.init = si2166_init,
	.sleep = si2166_sleep,
	.tune = si2166_tune,
	.get_frontend_algo = si2166_get_algo,
	.read_status = si2166_read_status,
	.read_signal_strength = si2166_read_signal_strength,
	.read_snr = si2166_read_snr,
	.read_ber = si2166_read_ber,
	.read_ucblocks = si2166_read_ucblocks,
	.set_voltage = si2166_set_voltage,
	.set_tone = si2166_set_tone,
	.diseqc_send_burst = si2166_send_burst,
	.diseqc_send_master_cmd = si2166_send_master_cmd,
};

struct dvb_frontend *si2166_attach(const struct si2166_config *config, struct i2c_adapter *i2c,
				   struct i2c_adapter **tuner_i2c,
				   const struct si2166_scan_ops **scan)
{
	struct si2166_dev *dev;
	u8 status;
	int ret;

	dev = kzalloc(sizeof(*dev), GFP_KERNEL);
	if (!dev)
		return NULL;
	dev->config = config;
	dev->i2c = i2c;
	mutex_init(&dev->scan.lock);

	i2c_lock_adapter(i2c);
	ret = si2166_transfer(dev, I2C_M_RD, &status, 1);
	i2c_unlock_adapter(i2c);
	if (ret) {
		dev_err(&i2c->dev, "si2166: no answer at address 0x%02x (%d)\n",
			config->i2c_address, ret);
		goto fail;
	}
	dev->tuner_i2c = i2c_add_mux_adapter(i2c, &i2c->dev, dev, 0, 0, 0, si2166_select,
					     si2166_deselect);
	if (!dev->tuner_i2c)
		goto fail;

	dev->fe.ops = si2166_ops;
	dev->fe.demodulator_priv = dev;
	*tuner_i2c = dev->tuner_i2c;
	*scan = &si2166_scan_ops;
	return &dev->fe;
fail:
	kfree(dev);
	return NULL;
}
EXPORT_SYMBOL_GPL(si2166_attach);

MODULE_AUTHOR("Luis Alves <ljalvs@gmail.com>");
MODULE_DESCRIPTION("Silicon Labs Si2166 DVB-S/S2 demodulator");
MODULE_LICENSE("GPL");
