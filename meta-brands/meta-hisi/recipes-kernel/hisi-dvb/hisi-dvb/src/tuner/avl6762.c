// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Availink AVL6762 DVB-T/T2/C demodulator
 *
 * Terrestrial and cable part of the AVL6862 driver, Copyright (C) 2015 Luis Alves <ljalvs@gmail.com>.
 * Changes: Linux 4.4, firmware from files with checked bounds, intermediate frequency of the board,
 * the firmware stays loaded while the frontend is closed.
 */
#include <asm/unaligned.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>

#include "dvb_frontend.h"
#include "avl6762.h"

#define AVL_FAMILY_ID		0x68624955
#define AVL_CHIP_AVL6762	0x0e
#define AVL_CORE_READY		0x5aa57ff7

/* registers of the hardware */
#define AVL_REG_FAMILY		0x040000
#define AVL_REG_RESET		0x100000
#define AVL_REG_DLL_INIT	0x100008
#define AVL_REG_DEGLITCH	0x100010
#define AVL_REG_DLL_OUT_PHASE	0x000100
#define AVL_REG_DLL_RD_PHASE	0x000104
#define AVL_REG_CHIP		0x108000
#define AVL_REG_CPU_HALT	0x110010
#define AVL_REG_DMA_STATUS	0x110048
#define AVL_REG_DMA_START	0x110050
#define AVL_REG_CPU_RESET	0x110840
#define AVL_REG_TUNER_RESET	0x118000
#define AVL_REG_TUNER_CONTROL	0x118004
#define AVL_REG_TUNER_CLOCK	0x118018
#define AVL_REG_TUNER_REPEATER	0x11801c
#define AVL_REG_AGC		0x120000
#define AVL_REG_TS_OUTPUT_OFF	0x130420
#define AVL_REG_STAT		0x132050
#define AVL_REG_STAT_CONTROL	(AVL_REG_STAT + 0x04)
#define AVL_REG_STAT_CLEAR	(AVL_REG_STAT + 0x88)
#define AVL_REG_STAT_TICK_TYPE	(AVL_REG_STAT + 0x8c)
#define AVL_REG_STAT_TIME_LOW	(AVL_REG_STAT + 0x90)
#define AVL_REG_STAT_TIME_HIGH	(AVL_REG_STAT + 0x94)
#define AVL_REG_STAT_BYTE_LOW	(AVL_REG_STAT + 0x98)
#define AVL_REG_STAT_BYTE_HIGH	(AVL_REG_STAT + 0x9c)
#define AVL_REG_STAT_MODE	(AVL_REG_STAT + 0xc0)

/* variables of the firmware */
#define AVL_CORE_STATUS		0x0a0
#define AVL_PATCH_VERSION	0x0a8
#define AVL_COMMAND		0x200
#define AVL_ACTIVE_MODE		0x224
#define AVL_TS_PACKET_LEN	0x239
#define AVL_TS_CONTINUOUS	0x23a
#define AVL_TS_CLOCK_EDGE	0x23b
#define AVL_TS_SERIAL		0x23c
#define AVL_TS_MSB_FIRST	0x23e
#define AVL_TS_SERIAL_PIN	0x23f
#define AVL_TS_VALID_POL	0x240
#define AVL_TS_ERROR_POL	0x241
#define AVL_COMMAND_ARGS	0x258
#define AVL_TS_CLOCK_PHASE	0x296
#define AVL_TS_SYNC_PULSE	0x297

#define AVL_C_STATUS		0x400
#define AVL_C_STATUS_MODE	(AVL_C_STATUS + 0x04)
#define AVL_C_STATUS_SNR	(AVL_C_STATUS + 0x0e)
#define AVL_C_STATUS_BER	(AVL_C_STATUS + 0x4c)
#define AVL_C_LOCKED		0x15
#define AVL_C_SYMBOL_RATE	0x600
#define AVL_C_SAMPLE_RATE	0x604
#define AVL_C_DEMOD_CLOCK	0x608
#define AVL_C_ANNEX_B		0x617
#define AVL_C_TUNER_TYPE	0x624
#define AVL_C_INPUT_FORMAT	0x625
#define AVL_C_INPUT_SELECT	0x627
#define AVL_C_IF		0x628
#define AVL_C_AGC_POL		0x649
#define AVL_C_FEC_CLOCK		0x650
#define AVL_C_SCAN		0x690
#define AVL_C_ADC_PLL_CLOCK	0x7ee
#define AVL_C_ADC_SELECT	0x7ef

#define AVL_T_STATUS_LOCK	0x8d2
#define AVL_T_STATUS_SNR	0x8d6
#define AVL_T_STATUS_BER	0x914
#define AVL_T_STATUS_BER_T2	0x918
#define AVL_T_BANDWIDTH		0xa04
#define AVL_T_SAMPLE_RATE	0xa08
#define AVL_T_AGC_POL		0xa0f
#define AVL_T_TUNER_TYPE	0xa40
#define AVL_T_INPUT_FORMAT	0xa41
#define AVL_T_SPECTRUM		0xa42
#define AVL_T_INPUT_SELECT	0xa43
#define AVL_T_IF		0xa44
#define AVL_T_L1_ONLY		0xa54
#define AVL_T_COMMON_PLP	0xa55
#define AVL_T_COMMON_PLP_ID	0xa56
#define AVL_T_DATA_PLP_ID	0xa57
#define AVL_T_LAYER		0xa6a
#define AVL_T_LOCK_MODE		0xa6b
#define AVL_T_MPEG_CLOCK	0xa6c
#define AVL_T_ADC_PLL_CLOCK	0xa76
#define AVL_T_ADC_SELECT	0xa77

enum avl_mode {
	AVL_MODE_C = 0,
	AVL_MODE_S = 1,
	AVL_MODE_T = 2,
	AVL_MODE_NONE = 0xff,
};

enum avl_command {
	AVL_CMD_LOAD_DEFAULT = 1,
	AVL_CMD_ACQUIRE = 2,
	AVL_CMD_INIT_SDRAM = 17,
	AVL_CMD_INIT_ADC = 18,
	AVL_CMD_DMA = 21,
	AVL_CMD_CALC_CRC = 22,
	AVL_CMD_PING = 23,
	AVL_CMD_DECOMPRESS = 24,
};

/* script in the firmware file */
enum avl_patch_command {
	AVL_PATCH_VALIDATE_CRC,
	AVL_PATCH_PING,
	AVL_PATCH_LOAD,
	AVL_PATCH_DMA,
	AVL_PATCH_DECOMPRESS,
	AVL_PATCH_CPU_RESET,
	AVL_PATCH_CPU_RUN,
	AVL_PATCH_LOAD_VALUE,
	AVL_PATCH_READ,
	AVL_PATCH_DMA_HW,
	AVL_PATCH_SET_CONDITION,
};

#define AVL_PATCH_VARIABLES	32
#define AVL_MAX_TRANSFER	64
#define AVL_ADC_HZ		30000000
#define AVL_CORE_HZ		250000000
#define AVL_MPEG_HZ		270000000
#define AVL_STATISTICS_MS	3000

struct avl6762_priv {
	struct dvb_frontend fe;
	const struct avl6762_config *config;
	struct i2c_adapter *i2c;
	enum avl_mode mode;
	enum fe_delivery_system delivery_system;
};

struct avl_reg {
	u32 address;
	u8 size;
	u32 value;
};

static int avl_transfer(struct avl6762_priv *priv, u16 flags, u8 *buf, unsigned int len)
{
	struct i2c_msg msg = {
		.addr = priv->config->i2c_address,
		.flags = flags,
		.len = len,
		.buf = buf,
	};
	int ret = i2c_transfer(priv->i2c, &msg, 1);

	if (ret == 1)
		return 0;
	dev_err(&priv->i2c->dev, "avl6762: %s failed (%d)\n", flags & I2C_M_RD ? "read" : "write",
		ret);
	return ret < 0 ? ret : -EREMOTEIO;
}

static void avl_put_address(u8 *buf, u32 address)
{
	buf[0] = address >> 16;
	buf[1] = address >> 8;
	buf[2] = address;
}

static int avl_write(struct avl6762_priv *priv, u32 address, u32 value, unsigned int size)
{
	u8 buf[3 + 4];
	unsigned int i;

	if (size != 1 && size != 2 && size != 4)
		return -EINVAL;
	avl_put_address(buf, address);
	for (i = 0; i < size; i++)
		buf[3 + i] = value >> (8 * (size - 1 - i));
	return avl_transfer(priv, 0, buf, 3 + size);
}

static int avl_read(struct avl6762_priv *priv, u32 address, u32 *value, unsigned int size)
{
	u8 buf[4];
	unsigned int i;
	int ret;

	*value = 0;
	if (size != 1 && size != 2 && size != 4)
		return -EINVAL;
	avl_put_address(buf, address);
	ret = avl_transfer(priv, 0, buf, 3);
	if (!ret)
		ret = avl_transfer(priv, I2C_M_RD, buf, size);
	for (i = 0; !ret && i < size; i++)
		*value = *value << 8 | buf[i];
	return ret;
}

static int avl_write_table(struct avl6762_priv *priv, const struct avl_reg *regs, unsigned int count)
{
	int ret = 0;

	for (; !ret && count; count--, regs++)
		ret = avl_write(priv, regs->address, regs->value, regs->size);
	return ret;
}

/* data: big endian words of the firmware file */
static int avl_write_block(struct avl6762_priv *priv, u32 address, const u8 *data, size_t len)
{
	u8 buf[AVL_MAX_TRANSFER];

	while (len) {
		size_t part = min_t(size_t, len, (sizeof(buf) - 3) & ~3);
		int ret;

		avl_put_address(buf, address);
		memcpy(&buf[3], data, part);
		ret = avl_transfer(priv, 0, buf, 3 + part);
		if (ret)
			return ret;
		address += part;
		data += part;
		len -= part;
	}
	return 0;
}

static int avl_command(struct avl6762_priv *priv, enum avl_command command)
{
	unsigned int retry;
	u32 value;
	int ret = avl_write(priv, AVL_COMMAND, command, 2);

	for (retry = 0; !ret && retry < 200; retry++) {
		usleep_range(10000, 11000);
		ret = avl_read(priv, AVL_COMMAND, &value, 2);
		if (!ret && !value)
			return 0;
	}
	if (ret)
		return ret;
	dev_err(&priv->i2c->dev, "avl6762: command %d not finished\n", command);
	return -ETIMEDOUT;
}

/* The PLL values belong to a crystal of 30 MHz: core 250 MHz, transport stream 270 MHz. */
static int avl_setup_pll(struct avl6762_priv *priv)
{
	static const struct avl_reg pll[] = {
		/* system: divr, divf, divq, range, divq2, divq3, enable2, enable3 */
		{ 0x100048, 4, 2 }, { 0x10004c, 4, 99 }, { 0x100050, 4, 7 }, { 0x100054, 4, 1 },
		{ 0x1000bc, 4, 11 }, { 0x1000c0, 4, 13 }, { 0x1000b4, 4, 0 }, { 0x1000b8, 4, 0 },
		/* transport stream */
		{ 0x100064, 4, 0 }, { 0x100068, 4, 35 }, { 0x10006c, 4, 7 }, { 0x100070, 4, 3 },
		{ 0x1000cc, 4, 11 }, { 0x1000d0, 4, 13 }, { 0x1000c4, 4, 0 }, { 0x1000c8, 4, 0 },
		/* ADC */
		{ 0x100080, 4, 2 }, { 0x100084, 4, 99 }, { 0x100088, 4, 7 }, { 0x10008c, 4, 1 },
		{ 0x1000dc, 4, 11 }, { 0x1000e0, 4, 13 }, { 0x1000d4, 4, 1 }, { 0x1000d8, 4, 1 },
		{ AVL_REG_RESET, 4, 0 }, { AVL_REG_RESET, 4, 1 },
	};
	static const struct avl_reg dll[] = {
		{ AVL_REG_DLL_OUT_PHASE, 4, 96 }, { AVL_REG_DLL_RD_PHASE, 4, 0 },
		{ AVL_REG_DEGLITCH, 4, 1 }, { AVL_REG_DLL_INIT, 4, 1 }, { AVL_REG_DLL_INIT, 4, 0 },
	};
	int ret = avl_write_table(priv, pll, ARRAY_SIZE(pll));

	msleep(20);
	return ret ? ret : avl_write_table(priv, dll, ARRAY_SIZE(dll));
}

/* reader for the words of the firmware file; an access behind the end sets the error */
struct avl_patch {
	const u8 *data;
	size_t words;
	size_t pos;
	bool error;
	u32 variables[AVL_PATCH_VARIABLES];
};

static u32 avl_patch_word(struct avl_patch *patch)
{
	if (patch->pos >= patch->words) {
		patch->error = true;
		return 0;
	}
	return get_unaligned_be32(patch->data + 4 * patch->pos++);
}

static const u8 *avl_patch_data(struct avl_patch *patch, size_t pos, size_t words)
{
	if (pos > patch->words || words > patch->words - pos) {
		patch->error = true;
		return NULL;
	}
	return patch->data + 4 * pos;
}

static u32 *avl_patch_variable(struct avl_patch *patch, u32 index)
{
	if (index >= AVL_PATCH_VARIABLES) {
		patch->error = true;
		index = 0;
	}
	return &patch->variables[index];
}

/* Condition of a command: a list of operations with one value each. */
static bool avl_patch_condition(struct avl_patch *patch)
{
	u32 count = avl_patch_word(patch), condition = 0;

	if (!count)
		return true;
	while (count-- && !patch->error) {
		u32 operation = avl_patch_word(patch), value = avl_patch_word(patch);
		unsigned int binary = operation & 0xff;

		if (!((operation >> 16) & 3) && binary != 6)
			value = *avl_patch_variable(patch, value);
		switch ((operation >> 8) & 0xff) {
		case 1:
			value = !value;
			break;
		case 2:
			value = ~value;
			break;
		}
		switch (binary) {
		case 0:
			condition = value;
			break;
		case 1:
			condition = condition && value;
			break;
		case 2:
			condition = condition || value;
			break;
		case 3:
			condition &= value;
			break;
		case 4:
			condition |= value;
			break;
		case 5:
			condition = condition == value;
			break;
		case 6:
			*avl_patch_variable(patch, value) = condition;
			break;
		case 7:
			condition = condition != value;
			break;
		}
	}
	return condition;
}

static int avl_patch_dma_hw(struct avl6762_priv *priv, u32 address)
{
	unsigned int retry;
	u32 value;
	int ret;

	for (retry = 0; retry < 20; retry++) {
		ret = avl_read(priv, AVL_REG_DMA_STATUS, &value, 4);
		if (ret)
			return ret;
		if (value & 1)
			return avl_write(priv, AVL_REG_DMA_START, address, 4);
		usleep_range(1000, 2000);
	}
	return -ETIMEDOUT;
}

static int avl_patch_run(struct avl6762_priv *priv, struct avl_patch *patch)
{
	u32 args, data_start, end, value;
	int ret = 0;

	/* header: version, length, standard, arguments, start of the data, reserved words */
	if ((avl_patch_word(patch) & 0xf00000ff) != 0x10000001)
		return -EINVAL;
	patch->pos = 3;
	args = avl_patch_word(patch);
	data_start = avl_patch_word(patch);
	value = avl_patch_word(patch);
	if (value > patch->words)
		return -EINVAL;
	patch->pos += value;
	end = avl_patch_word(patch);
	end += patch->pos;

	while (!ret && !patch->error && patch->pos < end) {
		u32 next = avl_patch_word(patch), address, length, results;
		u32 result = 0;
		bool has_result = false;
		const u8 *data;

		/* number of words including the length */
		if (!next || next > patch->words)
			return -EINVAL;
		next += patch->pos - 1;
		if (!avl_patch_condition(patch)) {
			patch->pos = next;
			continue;
		}
		switch (avl_patch_word(patch)) {
		case AVL_PATCH_PING:
			result = !avl_command(priv, AVL_CMD_PING);
			has_result = true;
			break;
		case AVL_PATCH_VALIDATE_CRC:
			value = avl_patch_word(patch);
			address = avl_patch_word(patch);
			length = avl_patch_word(patch);
			ret = avl_write(priv, AVL_COMMAND_ARGS, args, 4);
			if (!ret)
				ret = avl_write(priv, args, address, 4);
			if (!ret)
				ret = avl_write(priv, args + 4, length, 4);
			if (!ret)
				ret = avl_command(priv, AVL_CMD_CALC_CRC);
			if (!ret)
				ret = avl_read(priv, args + 8, &result, 4);
			result = result == value;
			has_result = true;
			break;
		case AVL_PATCH_LOAD:
			length = avl_patch_word(patch);
			address = avl_patch_word(patch);
			value = avl_patch_word(patch);
			data = avl_patch_data(patch, (size_t)data_start + value, length);
			if (data)
				ret = avl_write_block(priv, address, data, 4 * length);
			break;
		case AVL_PATCH_LOAD_VALUE:
			length = avl_patch_word(patch);
			address = avl_patch_word(patch);
			value = avl_patch_word(patch);
			if (!patch->error)
				ret = avl_write(priv, address, value, length);
			break;
		case AVL_PATCH_READ:
			length = avl_patch_word(patch);
			address = avl_patch_word(patch);
			if (!patch->error)
				ret = avl_read(priv, address, &result, length);
			has_result = true;
			break;
		case AVL_PATCH_DMA:
		case AVL_PATCH_DMA_HW:
			/* descriptors of three words */
			value = get_unaligned_be32(patch->data + 4 * (patch->pos - 1));
			address = avl_patch_word(patch);
			length = avl_patch_word(patch);
			if (length > patch->words) {
				patch->error = true;
				break;
			}
			data = avl_patch_data(patch, patch->pos, 3 * length);
			if (!data)
				break;
			patch->pos += 3 * length;
			ret = avl_write_block(priv, address, data, 12 * length);
			if (!ret && value == AVL_PATCH_DMA_HW) {
				ret = avl_patch_dma_hw(priv, address);
			} else if (!ret) {
				ret = avl_write(priv, AVL_COMMAND_ARGS, address, 4);
				if (!ret)
					ret = avl_command(priv, AVL_CMD_DMA);
			}
			break;
		case AVL_PATCH_DECOMPRESS:
			value = avl_patch_word(patch);
			ret = avl_write(priv, AVL_COMMAND_ARGS, args, 4);
			if (!ret)
				ret = avl_write(priv, args, value, 4);
			/* source, destination; type 0 (zlib) also has a dictionary and its size */
			for (length = 1; !ret && length <= (value ? 2 : 4); length++)
				ret = avl_write(priv, args + 4 * length, avl_patch_word(patch), 4);
			if (!ret)
				ret = avl_command(priv, AVL_CMD_DECOMPRESS);
			break;
		case AVL_PATCH_CPU_RESET:
			ret = avl_write(priv, AVL_REG_CPU_RESET, 1, 4);
			break;
		case AVL_PATCH_CPU_RUN:
			ret = avl_write(priv, AVL_REG_CPU_RESET, 0, 4);
			break;
		case AVL_PATCH_SET_CONDITION:
			result = avl_patch_word(patch);
			has_result = true;
			break;
		default:
			return -EINVAL;
		}
		/* number of results and the variables for them */
		results = avl_patch_word(patch);
		if (has_result && results)
			*avl_patch_variable(patch, avl_patch_word(patch)) = result;
		patch->pos = next;
	}
	return patch->error ? -EINVAL : ret;
}

static int avl_load_firmware(struct avl6762_priv *priv, const char *name)
{
	const struct firmware *fw;
	struct avl_patch *patch;
	unsigned int retry;
	u32 value, ready;
	int ret;

	ret = request_firmware(&fw, name, &priv->i2c->dev);
	if (ret) {
		dev_err(&priv->i2c->dev, "avl6762: firmware %s not found\n", name);
		return ret;
	}
	patch = kzalloc(sizeof(*patch), GFP_KERNEL);
	if (!patch) {
		release_firmware(fw);
		return -ENOMEM;
	}
	patch->data = fw->data;
	patch->words = fw->size / 4;

	ret = avl_write(priv, AVL_REG_CPU_HALT, 1, 4);
	if (!ret)
		ret = avl_setup_pll(priv);
	if (!ret)
		ret = avl_write(priv, 0x0a4 + AVL_CORE_STATUS, 0, 4);
	if (!ret)
		ret = avl_write(priv, AVL_REG_CPU_HALT, 0, 4);
	if (!ret)
		ret = avl_patch_run(priv, patch);
	if (ret)
		dev_err(&priv->i2c->dev, "avl6762: firmware failed at word %zu (%d)\n", patch->pos,
			ret);
	kfree(patch);
	release_firmware(fw);

	for (retry = 0; !ret; retry++) {
		ret = avl_read(priv, AVL_REG_CPU_RESET, &value, 4);
		if (!ret)
			ret = avl_read(priv, AVL_CORE_STATUS, &ready, 4);
		if (!ret && !value && ready == AVL_CORE_READY)
			break;
		if (!ret && retry >= 10)
			ret = -ETIMEDOUT;
		msleep(20);
	}
	if (!ret)
		ret = avl_read(priv, AVL_PATCH_VERSION, &value, 4);
	if (!ret)
		dev_info(&priv->i2c->dev, "avl6762: firmware %s %u.%u.%u\n", name, value >> 24,
			 (value >> 16) & 0xff, value & 0xffff);
	return ret;
}

static int avl_init_t(struct avl6762_priv *priv)
{
	const struct avl_reg regs[] = {
		{ AVL_T_SAMPLE_RATE, 4, AVL_ADC_HZ }, { AVL_T_MPEG_CLOCK, 4, AVL_MPEG_HZ },
		{ AVL_T_INPUT_FORMAT, 1, 1 }, { AVL_T_INPUT_SELECT, 1, 1 },
		{ AVL_T_TUNER_TYPE, 1, 0 }, { AVL_T_AGC_POL, 1, 0 },
		{ AVL_T_IF, 4, priv->config->if_hz },
		{ AVL_T_ADC_SELECT, 1, 1 }, { AVL_T_ADC_PLL_CLOCK, 1, 0 },
		{ AVL_REG_AGC, 4, 6 },
	};

	return avl_write_table(priv, regs, ARRAY_SIZE(regs));
}

static int avl_init_c(struct avl6762_priv *priv)
{
	const struct avl_reg regs[] = {
		{ AVL_C_DEMOD_CLOCK, 4, AVL_CORE_HZ }, { AVL_C_FEC_CLOCK, 4, AVL_CORE_HZ },
		{ AVL_C_AGC_POL, 1, 0 }, { AVL_C_IF, 4, priv->config->if_hz },
		{ AVL_C_ADC_SELECT, 1, 1 }, { AVL_C_SYMBOL_RATE, 4, 6875000 },
		{ AVL_C_ANNEX_B, 1, 0 }, { AVL_C_INPUT_FORMAT, 1, 1 }, { AVL_C_INPUT_SELECT, 1, 1 },
		{ AVL_C_TUNER_TYPE, 1, 0 }, { AVL_C_ADC_PLL_CLOCK, 1, 0 },
		{ AVL_C_SAMPLE_RATE, 4, AVL_ADC_HZ }, { AVL_REG_AGC, 4, 6 },
	};

	return avl_write_table(priv, regs, ARRAY_SIZE(regs));
}

static int avl_init_output(struct avl6762_priv *priv)
{
	static const struct avl_reg ts[] = {
		{ AVL_TS_SERIAL, 1, 1 }, { AVL_TS_CLOCK_EDGE, 1, 1 }, { AVL_TS_CONTINUOUS, 1, 0 },
		{ AVL_TS_SERIAL_PIN, 1, 0 }, { AVL_TS_MSB_FIRST, 1, 1 }, { AVL_TS_SYNC_PULSE, 1, 1 },
		{ AVL_TS_ERROR_POL, 1, 0 }, { AVL_TS_VALID_POL, 1, 0 }, { AVL_TS_PACKET_LEN, 1, 0 },
		{ AVL_TS_CLOCK_PHASE, 1, 0 }, { AVL_REG_TS_OUTPUT_OFF, 4, 0 },
		/* bus of the tuner: reset, gate closed */
		{ AVL_REG_TUNER_RESET, 4, 1 }, { AVL_REG_TUNER_REPEATER, 4, 6 },
	};
	const u64 ticks = (u64)(AVL_MPEG_HZ / 1000) * AVL_STATISTICS_MS;
	const struct avl_reg statistics[] = {
		/* bit clock of the tuner bus, out of reset */
		{ AVL_REG_TUNER_CLOCK, 4, 0x2a * (AVL_CORE_HZ / 1000) / 240000 },
		{ AVL_REG_TUNER_RESET, 4, 0 },
		/* automatic error statistics per time */
		{ AVL_REG_STAT_MODE, 4, 1 }, { AVL_REG_STAT_TICK_TYPE, 4, 1 },
		{ AVL_REG_STAT_TIME_LOW, 4, (u32)ticks }, { AVL_REG_STAT_TIME_HIGH, 4, ticks >> 32 },
		{ AVL_REG_STAT_BYTE_LOW, 4, AVL_STATISTICS_MS }, { AVL_REG_STAT_BYTE_HIGH, 4, 0 },
		{ AVL_REG_STAT_CLEAR, 4, 0 }, { AVL_REG_STAT_CLEAR, 4, 1 },
		{ AVL_REG_STAT_CLEAR, 4, 0 },
	};
	u32 value;
	int ret = avl_write_table(priv, ts, ARRAY_SIZE(ts));

	if (!ret)
		ret = avl_read(priv, AVL_REG_TUNER_CONTROL, &value, 4);
	if (!ret)
		ret = avl_write(priv, AVL_REG_TUNER_CONTROL, value & ~1, 4);
	if (!ret)
		ret = avl_write_table(priv, statistics, ARRAY_SIZE(statistics));
	if (!ret)
		ret = avl_read(priv, AVL_REG_STAT_CONTROL, &value, 4);
	/* clear the packet error counters */
	if (!ret)
		ret = avl_write(priv, AVL_REG_STAT_CONTROL, value | 0x09, 4);
	if (!ret)
		ret = avl_write(priv, AVL_REG_STAT_CONTROL, (value | 0x08) & ~1, 4);
	return ret;
}

/* Cable and terrestrial reception have separate firmware. Loading takes about two seconds. */
static int avl_set_mode(struct avl6762_priv *priv, enum avl_mode mode)
{
	bool cable = mode == AVL_MODE_C;
	u32 active;
	int ret;

	if (priv->mode == mode)
		return 0;
	priv->mode = AVL_MODE_NONE;
	ret = avl_load_firmware(priv, cable ? priv->config->firmware_c : priv->config->firmware_t);
	if (!ret)
		ret = avl_command(priv, AVL_CMD_LOAD_DEFAULT);
	if (!ret)
		ret = avl_command(priv, AVL_CMD_INIT_SDRAM);
	if (!ret)
		ret = avl_command(priv, AVL_CMD_INIT_ADC);
	if (!ret)
		ret = cable ? avl_init_c(priv) : avl_init_t(priv);
	if (!ret)
		ret = avl_init_output(priv);
	if (!ret)
		ret = avl_read(priv, AVL_ACTIVE_MODE, &active, 4);
	if (!ret && active != mode)
		ret = -EIO;
	if (ret)
		dev_err(&priv->i2c->dev, "avl6762: DVB-%c failed (%d)\n", cable ? 'C' : 'T', ret);
	else
		priv->mode = mode;
	return ret;
}

static int avl6762_i2c_gate_ctrl(struct dvb_frontend *fe, int enable)
{
	struct avl6762_priv *priv = fe->demodulator_priv;
	int ret = avl_write(priv, AVL_REG_TUNER_REPEATER, enable ? 7 : 6, 4);

	/* the gate opens reliably only with the second access */
	if (!ret && enable)
		ret = avl_write(priv, AVL_REG_TUNER_REPEATER, 7, 4);
	return ret;
}

static int avl_acquire_c(struct avl6762_priv *priv, struct dtv_frontend_properties *c)
{
	const struct avl_reg regs[] = {
		{ AVL_C_SCAN, 4, 0x0101 }, { AVL_C_SYMBOL_RATE, 4, c->symbol_rate },
		{ AVL_C_ANNEX_B, 1, 0 },
	};

	return avl_write_table(priv, regs, ARRAY_SIZE(regs));
}

static int avl_acquire_t(struct avl6762_priv *priv, struct dtv_frontend_properties *c)
{
	bool t2 = c->delivery_system == SYS_DVBT2;
	struct avl_reg regs[] = {
		{ AVL_T_BANDWIDTH, 4, 9142857 }, { AVL_T_L1_ONLY, 1, 0 },
		/* detect the inversion */
		{ AVL_T_SPECTRUM, 1, 2 }, { AVL_T_LAYER, 1, 0 },
		/* 4: DVB-T only, 5: all */
		{ AVL_T_LOCK_MODE, 1, t2 ? 5 : 4 },
		{ AVL_T_DATA_PLP_ID, 1, t2 && c->stream_id < 256 ? c->stream_id : 0 },
		{ AVL_T_COMMON_PLP_ID, 1, 0 },
		/* 2: detect the common PLP */
		{ AVL_T_COMMON_PLP, 1, t2 ? 2 : 0 },
	};

	/* 8/7 of the bandwidth */
	if (c->bandwidth_hz && c->bandwidth_hz <= 1712000)
		regs[0].value = 1845070;
	else if (c->bandwidth_hz && c->bandwidth_hz <= 7000000)
		regs[0].value = c->bandwidth_hz / 7 * 8;
	return avl_write_table(priv, regs, ARRAY_SIZE(regs));
}

static int avl6762_set_frontend(struct dvb_frontend *fe)
{
	struct avl6762_priv *priv = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	bool cable = c->delivery_system == SYS_DVBC_ANNEX_A;
	int ret;

	if (!cable && c->delivery_system != SYS_DVBT && c->delivery_system != SYS_DVBT2)
		return -EINVAL;
	priv->delivery_system = SYS_UNDEFINED;
	ret = avl_set_mode(priv, cable ? AVL_MODE_C : AVL_MODE_T);
	if (ret)
		return ret;
	if (fe->ops.tuner_ops.set_params) {
		avl6762_i2c_gate_ctrl(fe, 1);
		ret = fe->ops.tuner_ops.set_params(fe);
		avl6762_i2c_gate_ctrl(fe, 0);
		if (ret)
			return ret;
	}
	ret = cable ? avl_acquire_c(priv, c) : avl_acquire_t(priv, c);
	if (!ret)
		ret = avl_command(priv, AVL_CMD_ACQUIRE);
	if (!ret)
		priv->delivery_system = c->delivery_system;
	return ret;
}

static int avl6762_read_status(struct dvb_frontend *fe, enum fe_status *status)
{
	struct avl6762_priv *priv = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;
	bool cable = priv->mode == AVL_MODE_C;
	u32 lock, snr;
	u16 strength;
	int ret;

	*status = 0;
	if (priv->delivery_system == SYS_UNDEFINED)
		return 0;
	if (cable) {
		ret = avl_read(priv, AVL_C_STATUS_MODE, &lock, 4);
		lock = (lock & 0xff) == AVL_C_LOCKED;
	} else {
		ret = avl_read(priv, AVL_T_STATUS_LOCK, &lock, 1);
	}
	if (ret)
		return ret;

	c->cnr.len = 1;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	*status = FE_HAS_SIGNAL;
	if (lock) {
		*status |= FE_HAS_CARRIER | FE_HAS_VITERBI | FE_HAS_SYNC | FE_HAS_LOCK;
		/* 0.01 dB; relative: 100 % = 29 dB, cable 42 dB, as in Enigma2 */
		if (!avl_read(priv, cable ? AVL_C_STATUS_SNR : AVL_T_STATUS_SNR, &snr, 2)) {
			c->cnr.len = 2;
			c->cnr.stat[0].scale = FE_SCALE_DECIBEL;
			c->cnr.stat[0].svalue = snr * 10;
			c->cnr.stat[1].scale = FE_SCALE_RELATIVE;
			c->cnr.stat[1].uvalue = min_t(u32, snr * 0xffff / (cable ? 4200 : 2900), 0xffff);
		}
	}
	/* fills the properties */
	if (fe->ops.tuner_ops.get_rf_strength) {
		avl6762_i2c_gate_ctrl(fe, 1);
		fe->ops.tuner_ops.get_rf_strength(fe, &strength);
		avl6762_i2c_gate_ctrl(fe, 0);
	}
	return 0;
}

static int avl6762_read_signal_strength(struct dvb_frontend *fe, u16 *strength)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	*strength = c->strength.len > 1 ? (u16)c->strength.stat[1].uvalue : 0;
	return 0;
}

static int avl6762_read_snr(struct dvb_frontend *fe, u16 *snr)
{
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	*snr = c->cnr.len > 1 ? (u16)c->cnr.stat[1].uvalue : 0;
	return 0;
}

/* unit 1e-7 */
static int avl6762_read_ber(struct dvb_frontend *fe, u32 *ber)
{
	struct avl6762_priv *priv = fe->demodulator_priv;
	int ret;

	*ber = 0;
	switch (priv->delivery_system) {
	case SYS_DVBC_ANNEX_A:
		return avl_read(priv, AVL_C_STATUS_BER, ber, 4);
	case SYS_DVBT:
		return avl_read(priv, AVL_T_STATUS_BER, ber, 4);
	case SYS_DVBT2:
		ret = avl_read(priv, AVL_T_STATUS_BER_T2, ber, 4);
		/* all bits set: nothing measured yet */
		*ber = *ber >= 0xffffff ? 0 : *ber / 100;
		return ret;
	default:
		return 0;
	}
}

static int avl6762_read_ucblocks(struct dvb_frontend *fe, u32 *ucblocks)
{
	*ucblocks = 0;
	return 0;
}

static enum dvbfe_algo avl6762_get_algo(struct dvb_frontend *fe)
{
	return DVBFE_ALGO_HW;
}

static int avl6762_tune(struct dvb_frontend *fe, bool re_tune, unsigned int mode_flags,
			unsigned int *delay, enum fe_status *status)
{
	*delay = HZ / 5;
	if (re_tune) {
		int ret = avl6762_set_frontend(fe);

		if (ret)
			return ret;
	}
	return avl6762_read_status(fe, status);
}

static int avl6762_init(struct dvb_frontend *fe)
{
	struct avl6762_priv *priv = fe->demodulator_priv;
	struct dtv_frontend_properties *c = &fe->dtv_property_cache;

	c->cnr.len = 1;
	c->cnr.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	c->strength.len = 1;
	c->strength.stat[0].scale = FE_SCALE_NOT_AVAILABLE;
	/* The core initialises the tuner next, its bus needs the firmware settings. */
	return priv->mode == AVL_MODE_NONE ? avl_set_mode(priv, AVL_MODE_T) : 0;
}

static int avl6762_sleep(struct dvb_frontend *fe)
{
	struct avl6762_priv *priv = fe->demodulator_priv;

	priv->delivery_system = SYS_UNDEFINED;
	return 0;
}

static void avl6762_release(struct dvb_frontend *fe)
{
	kfree(fe->demodulator_priv);
}

static const struct dvb_frontend_ops avl6762_ops = {
	.delsys = { SYS_DVBT, SYS_DVBT2, SYS_DVBC_ANNEX_A },
	.info = {
		.name = "Availink AVL6762",
		.frequency_min = 47000000,
		.frequency_max = 862000000,
		.symbol_rate_min = 1000000,
		.symbol_rate_max = 7200000,
		.caps = FE_CAN_INVERSION_AUTO | FE_CAN_FEC_1_2 | FE_CAN_FEC_2_3 | FE_CAN_FEC_3_4 |
			FE_CAN_FEC_4_5 | FE_CAN_FEC_5_6 | FE_CAN_FEC_6_7 | FE_CAN_FEC_7_8 |
			FE_CAN_FEC_AUTO | FE_CAN_QPSK | FE_CAN_QAM_16 | FE_CAN_QAM_32 |
			FE_CAN_QAM_64 | FE_CAN_QAM_128 | FE_CAN_QAM_256 | FE_CAN_QAM_AUTO |
			FE_CAN_TRANSMISSION_MODE_AUTO | FE_CAN_GUARD_INTERVAL_AUTO |
			FE_CAN_HIERARCHY_AUTO | FE_CAN_BANDWIDTH_AUTO | FE_CAN_2G_MODULATION |
			FE_CAN_MULTISTREAM,
	},
	.release = avl6762_release,
	.init = avl6762_init,
	.sleep = avl6762_sleep,
	.i2c_gate_ctrl = avl6762_i2c_gate_ctrl,
	.tune = avl6762_tune,
	.get_frontend_algo = avl6762_get_algo,
	.read_status = avl6762_read_status,
	.read_signal_strength = avl6762_read_signal_strength,
	.read_snr = avl6762_read_snr,
	.read_ber = avl6762_read_ber,
	.read_ucblocks = avl6762_read_ucblocks,
};

struct dvb_frontend *avl6762_attach(const struct avl6762_config *config, struct i2c_adapter *i2c)
{
	struct avl6762_priv *priv;
	u32 chip, family;

	priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return NULL;
	priv->config = config;
	priv->i2c = i2c;
	priv->mode = AVL_MODE_NONE;
	priv->delivery_system = SYS_UNDEFINED;

	if (avl_read(priv, AVL_REG_CHIP, &chip, 4) || avl_read(priv, AVL_REG_FAMILY, &family, 4))
		goto fail;
	if (family != AVL_FAMILY_ID || chip != AVL_CHIP_AVL6762) {
		dev_err(&i2c->dev, "avl6762: unknown chip %x, family %08x\n", chip, family);
		goto fail;
	}
	/* the tuner is behind the demodulator */
	if (avl_set_mode(priv, AVL_MODE_T))
		goto fail;

	priv->fe.ops = avl6762_ops;
	priv->fe.demodulator_priv = priv;
	return &priv->fe;
fail:
	kfree(priv);
	return NULL;
}
EXPORT_SYMBOL_GPL(avl6762_attach);

MODULE_AUTHOR("Luis Alves <ljalvs@gmail.com>");
MODULE_DESCRIPTION("Availink AVL6762 DVB-T/T2/C demodulator");
MODULE_LICENSE("GPL");
